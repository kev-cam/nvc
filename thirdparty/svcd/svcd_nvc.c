/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * The "nvc" dialect (svcd_nvc.h): replay, VCD export, verify, counts.
 *
 * Values are formatted as nvc's fst_fmt_* functions format them for its
 * FST writer, and written with the syntax FST's own VCD conversion uses
 * (fstReaderIterBlocks), so an export compares equal (wavediff) to what
 * `nvc --format=vcd` writes for the same run.
 */
#include "svcd.h"
#include "svcd_nvc.h"
#include "svcd_internal.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct nvc_var {
    svcd_nvc_var v;
    const uint32_t *handles; /* v.count */
    const uint8_t *aux;      /* v.auxlen */
    size_t off;              /* of its value in the state */
    char id[16];             /* VCD identifier of handles[0] */
    uint32_t aflags;         /* F_ANALOG: SVCD_NVC_AF_* */
    const char *unit;        /* F_ANALOG: the physical unit, or NULL */
    uint32_t unit_len;
} nvc_var;

typedef struct nvc_schema {
    const char *header;
    size_t header_len;
    nvc_var *vars;
    uint32_t nvars;
    size_t state_bytes;
    uint32_t records; /* 1, or what the FORMAT section declares */
    size_t kf_head;   /* bytes of a keyframe before the state: 8 (r1), 24 (r2) */
    /* r1: a record's time is that many units of 10^t1_exp s (the header's
     * $timescale: 1, 10 or 100 of s .. fs) */
    uint32_t t1_mul;
    int32_t t1_exp;
    int32_t unit_exp; /* r2: the store unit is 10^unit_exp s */
} nvc_schema;

SVCD_STATIC_ASSERT(sizeof(svcd_nvc_astate) == SVCD_NVC_ASTATE_BYTES, "svcd_nvc_astate is 40 bytes");
SVCD_STATIC_ASSERT(sizeof(svcd_nvc_event) == 56, "svcd_nvc_event is 56 bytes");
SVCD_STATIC_ASSERT(sizeof(svcd_time) == 24, "svcd_time is 24 bytes");

static int nvc_is_real(const svcd_nvc_var *v)
{
    return v->fmt == SVCD_NVC_F_REAL || v->fmt == SVCD_NVC_F_ANALOG;
}

static int nvc_fail(char *err, size_t errlen, const char *fmt, const char *arg)
{
    if (err && errlen) snprintf(err, errlen, fmt, arg ? arg : "");
    return -1;
}

/* fstVcdID */
static void nvc_vcd_id(char *buf, uint32_t value)
{
    char *p = buf;
    while (value) {
        value--;
        *p++ = (char)('!' + value % 94);
        value /= 94;
    }
    *p = 0;
}

/* The next whitespace-separated word of [*p, end): its start and length;
 * 0 at the end */
static size_t nvc_word(const char **p, const char *end, const char **w)
{
    const char *q = *p;
    while (q < end && (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')) ++q;
    const char *b = q;
    while (q < end && !(*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')) ++q;
    *w = b;
    *p = q;
    return (size_t)(q - b);
}

static int nvc_is(const char *w, size_t n, const char *kw)
{
    return n == strlen(kw) && !memcmp(w, kw, n);
}

/* The unit of r1 times: the header's "$timescale 1ns $end" ("1 ns" too;
 * 1, 10 or 100 of s .. fs).  None, or one this does not read: 1 fs. */
static void nvc_header_unit(nvc_schema *sc)
{
    static const struct {
        const char *name;
        int exp;
    } units[] = {{"s", 0}, {"ms", -3}, {"us", -6}, {"ns", -9}, {"ps", -12}, {"fs", -15}};
    sc->t1_mul = 1;
    sc->t1_exp = -15;
    const char *p = sc->header, *end = sc->header + sc->header_len, *w;
    size_t n;
    while ((n = nvc_word(&p, end, &w))) {
        if (nvc_is(w, n, "$enddefinitions")) return;
        if (!nvc_is(w, n, "$timescale")) continue;
        char text[16];
        size_t len = 0;
        while ((n = nvc_word(&p, end, &w)) && !nvc_is(w, n, "$end")) {
            if (len + n >= sizeof text) return;
            memcpy(text + len, w, n);
            len += n;
        }
        text[len] = 0;
        uint32_t mul = 0;
        size_t d = 0;
        while (d < len && text[d] >= '0' && text[d] <= '9' && mul <= 100) mul = mul * 10 + (uint32_t)(text[d++] - '0');
        if (mul != 1 && mul != 10 && mul != 100) return;
        for (size_t u = 0; u < sizeof units / sizeof units[0]; ++u)
            if (!strcmp(text + d, units[u].name)) {
                sc->t1_mul = mul;
                sc->t1_exp = units[u].exp;
            }
        return;
    }
}

/* The time of an r1 record */
static void nvc_time1(const nvc_schema *sc, uint64_t t, svcd_time *out)
{
    if (sc->t1_mul == 1)
        svcd_time_set(out, t, 0, sc->t1_exp);
    else if (sc->t1_exp + (sc->t1_mul == 10 ? 1 : 2) <= SVCD_EXP_MAX)
        svcd_time_set(out, t, 0, sc->t1_exp + (sc->t1_mul == 10 ? 1 : 2));
    else
        svcd_time_from_units(out, t, sc->t1_mul, sc->t1_exp); /* 10 s, 100 s */
}

static int nvc_parse(svcd_store *s, nvc_schema *sc, char *err, size_t errlen)
{
    memset(sc, 0, sizeof *sc);
    if (strcmp(svcd_store_dialect(s), SVCD_NVC_DIALECT))
        return nvc_fail(err, errlen, "store dialect is '%s', not nvc", svcd_store_dialect(s));

    size_t len;
    const uint8_t *p = (const uint8_t *)svcd_store_schema(s, &len);
    const uint8_t *end = p + len;
    const uint8_t *vars = NULL;
    size_t vars_len = 0;
    sc->records = 1;

    while (p < end) {
        if ((size_t)(end - p) < 16) return nvc_fail(err, errlen, "schema: truncated section%s", NULL);
        uint32_t type;
        uint64_t n;
        memcpy(&type, p, 4);
        memcpy(&n, p + 8, 8);
        p += 16;
        if (n > (uint64_t)(end - p)) return nvc_fail(err, errlen, "schema: section past the end%s", NULL);
        if (type == SVCD_NVC_S_HEADER) {
            sc->header = (const char *)p;
            sc->header_len = n;
        } else if (type == SVCD_NVC_S_VARS) {
            vars = p;
            vars_len = n;
        } else if (type == SVCD_NVC_S_FORMAT) {
            /* u32 records, u32 flags.  Absent: r1 */
            if (n < 8) return nvc_fail(err, errlen, "schema: bad format section%s", NULL);
            memcpy(&sc->records, p, 4);
        }
        p += n;
    }
    if (sc->records != 1) {
        /* The records are the dialect's, the store format the library's:
         * a format 2 store may hold r1 records, not the other way round */
        char num[16];
        uint32_t umul = 0;
        int32_t uexp = 0;
        snprintf(num, sizeof num, "%u", sc->records);
        if (sc->records != 2)
            return nvc_fail(err, errlen,
                            "schema: nvc records r%s; this svcd reads r1 and r2 (update svcd)", num);
        if (svcd_store_format(s) < 2)
            return nvc_fail(err, errlen, "schema: r2 records need a format 2 store%s", NULL);
        if (svcd_store_unit(s, &umul, &uexp) != 0 || umul != 1)
            return nvc_fail(err, errlen, "schema: r2 records need a store unit of 1 x 10^n s%s",
                            NULL);
        /* (a unit above 1 s has no segment unit to go with it) */
        if (uexp > SVCD_EXP_MAX)
            return nvc_fail(err, errlen, "schema: r2 records need a store unit of 1 x 10^n s%s",
                            NULL);
        sc->unit_exp = uexp;
    }
    sc->kf_head = sc->records == 2 ? SVCD_NVC_KF_HEAD2 : 8;
    if (!sc->header || !vars || vars_len < 4) return nvc_fail(err, errlen, "schema: no header or variables%s", NULL);
    nvc_header_unit(sc);

    memcpy(&sc->nvars, vars, 4);
    const uint8_t *q = vars + 4, *qend = vars + vars_len;
    if (sc->nvars > vars_len / sizeof(svcd_nvc_var)) return nvc_fail(err, errlen, "schema: bad variable count%s", NULL);
    sc->vars = (nvc_var *)calloc(sc->nvars ? sc->nvars : 1, sizeof(nvc_var));
    if (!sc->vars) return nvc_fail(err, errlen, "out of memory%s", NULL);

    for (uint32_t i = 0; i < sc->nvars; ++i) {
        nvc_var *v = &sc->vars[i];
        if ((size_t)(qend - q) < sizeof v->v) goto bad;
        memcpy(&v->v, q, sizeof v->v);
        q += sizeof v->v;
        if (v->v.count == 0 || v->v.count > (size_t)(qend - q) / 4) goto bad;
        v->handles = (const uint32_t *)q;
        q += 4 * (size_t)v->v.count;
        if (v->v.auxlen > (size_t)(qend - q)) goto bad;
        v->aux = q;
        q += (v->v.auxlen + 3) & ~3u;
        if (q > qend) goto bad;

        /* Sizes the formatter relies on */
        const svcd_nvc_var *d = &v->v;
        if (d->esize != 1 && d->esize != 2 && d->esize != 4 && d->esize != 8) goto bad;
        if (d->vsize == 0 || d->vsize > (1u << 30)) goto bad;
        switch (d->fmt) {
        case SVCD_NVC_F_INT:
            if (d->tsize > 64 || (uint64_t)d->count * d->esize > d->vsize) goto bad;
            break;
        case SVCD_NVC_F_REAL:
            if (d->vsize < 8) goto bad;
            break;
        case SVCD_NVC_F_PHYSICAL:
        case SVCD_NVC_F_ENUM:
            if (d->vsize < d->esize || d->auxlen < 8) goto bad;
            break;
        case SVCD_NVC_F_CHARS:
        case SVCD_NVC_F_VERILOG:
            if ((uint64_t)d->count * d->size > d->vsize) goto bad;
            break;
        case SVCD_NVC_F_LOGIC3D:
            if ((uint64_t)d->count * d->size * d->esize > d->vsize || d->auxlen < 8) goto bad;
            break;
        case SVCD_NVC_F_ANALOG:
            /* r2 only; its state in keyframes is an svcd_nvc_astate */
            if (sc->records != 2 || d->vartype != SVCD_NVC_VT_REAL || d->esize != 8 || d->size != 64
                || d->count != 1 || d->tsize != 0 || d->vsize != SVCD_NVC_ASTATE_BYTES
                || (d->auxlen != 0 && d->auxlen < 8))
                goto bad;
            if (d->auxlen) {
                uint32_t ulen;
                memcpy(&v->aflags, v->aux, 4);
                memcpy(&ulen, v->aux + 4, 4);
                if ((v->aflags & ~(uint32_t)SVCD_NVC_AF_LOWPREC) || ulen > d->auxlen - 8) goto bad;
                if (ulen) {
                    v->unit = (const char *)v->aux + 8;
                    v->unit_len = ulen;
                }
            }
            break;
        default:
            goto bad;
        }

        uint32_t h0;
        memcpy(&h0, v->handles, 4);
        nvc_vcd_id(v->id, h0);
        v->off = sc->state_bytes;
        sc->state_bytes += d->vsize;
    }
    return 0;

bad:
    free(sc->vars);
    sc->vars = NULL;
    return nvc_fail(err, errlen, "schema: bad variable description%s", NULL);
}

/* Handle h of a variable (the schema has no alignment) */
static uint32_t nvc_handle(const nvc_var *v, uint32_t h)
{
    uint32_t x;
    memcpy(&x, (const uint8_t *)v->handles + 4 * (size_t)h, 4);
    return x;
}

static uint64_t nvc_uint(const uint8_t *p, uint32_t esize)
{
    switch (esize) {
    case 1: return *p;
    case 2: { uint16_t x; memcpy(&x, p, 2); return x; }
    case 4: { uint32_t x; memcpy(&x, p, 4); return x; }
    default: { uint64_t x; memcpy(&x, p, 8); return x; }
    }
}

/* fstUtilityBinToEsc */
static void nvc_put_esc(FILE *f, const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        unsigned c = s[i];
        switch (c) {
        case '\a': fputs("\\a", f); break;
        case '\b': fputs("\\b", f); break;
        case '\f': fputs("\\f", f); break;
        case '\n': fputs("\\n", f); break;
        case '\r': fputs("\\r", f); break;
        case '\t': fputs("\\t", f); break;
        case '\v': fputs("\\v", f); break;
        case '\'': fputs("\\'", f); break;
        case '"': fputs("\\\"", f); break;
        case '\\': fputs("\\\\", f); break;
        case '?': fputs("\\?", f); break;
        default:
            if (c > ' ' && c <= '~')
                fputc((int)c, f);
            else
                fprintf(f, "\\%c%c%c", '0' + c / 64, '0' + (c & 63) / 8, '0' + (c & 7));
        }
    }
}

/* Where formatted values go: a VCD value token per handle ("1", "b0101",
 * "r0.5", "sabc").  FST's writer drops a value that is the handle's last
 * one, so a token is passed on when it is not the one passed on last. */
typedef struct nvc_tok {
    char *p;
    uint32_t len, cap;
} nvc_tok;

typedef struct nvc_sink {
    nvc_tok tok;        /* the token being made */
    nvc_tok **last;     /* [variable][handle] the last token passed on */
    int all;            /* pass every handle on (the first time step) */
    int oom;
    svcd_nvc_value_fn value;
    /* Real variables as events (NULL with value set: as tokens) */
    void (*event)(void *user, const svcd_nvc_event *ev);
    int reals_as_events; /* the caller's choice, also while event is muted */
    void *user;
} nvc_sink;

static int nvc_tok_room(nvc_tok *t, size_t more)
{
    if (t->len + more <= t->cap) return 0;
    size_t cap = t->cap ? t->cap : 64;
    while (cap < t->len + more) cap *= 2;
    char *p = (char *)realloc(t->p, cap);
    if (!p) return -1;
    t->p = p;
    t->cap = (uint32_t)cap;
    return 0;
}

static void nvc_tok_put(nvc_sink *k, const void *p, size_t n)
{
    if (nvc_tok_room(&k->tok, n)) {
        k->oom = 1;
        return;
    }
    memcpy(k->tok.p + k->tok.len, p, n);
    k->tok.len += (uint32_t)n;
}

static void nvc_emit(nvc_sink *k, const nvc_var *v, uint32_t vi, uint32_t h)
{
    nvc_tok *t = &k->tok, *last = &k->last[vi][h];
    if (!k->oom && (k->all || last->len != t->len || memcmp(last->p, t->p, t->len))) {
        last->len = 0;
        if (nvc_tok_room(last, t->len))
            k->oom = 1;
        else {
            memcpy(last->p, t->p, t->len);
            last->len = t->len;
            if (k->value) k->value(k->user, nvc_handle(v, h), t->p, t->len);
        }
    }
    t->len = 0;
}

/* One FST variable's value, as FST's VCD conversion writes it */
static void nvc_put(nvc_sink *k, const nvc_var *v, uint32_t vi, uint32_t h, const char *val, size_t n)
{
    if (v->v.vartype == SVCD_NVC_VT_GEN_STRING) {
        nvc_tok_put(k, "s", 1);
        nvc_tok_put(k, val, n); /* raw: the VCD writer escapes it */
    } else if (n == 1)
        nvc_tok_put(k, val, 1);
    else {
        nvc_tok_put(k, "b", 1);
        nvc_tok_put(k, val, n);
    }
    nvc_emit(k, v, vi, h);
}

/* A real variable's event: st is its state (F_ANALOG), or NULL with the
 * bits of a level; unrec: not recorded from this step */
static void nvc_emit_event(nvc_sink *k, const nvc_var *var, uint32_t vi, const svcd_nvc_astate *st,
                           uint64_t level, int unrec)
{
    svcd_nvc_event ev;
    if (!k->event) return;
    memset(&ev, 0, sizeof ev);
    ev.handle = nvc_handle(var, 0);
    ev.var = vi;
    if (unrec) {
        level = SVCD_NVC_NAN_UNRECORDED;
        ev.flags = SVCD_NVC_EV_UNRECORDED;
    } else if (st) {
        level = st->level;
        if (st->flags & 1) {
            ev.flags = SVCD_NVC_EV_SLOPE;
            memcpy(&ev.slope, &st->slope, 8);
            svcd_time_set(&ev.t_event, st->t_lo, st->t_hi, st->t_exp);
        }
    }
    memcpy(&ev.level, &level, 8);
    k->event(k->user, &ev);
}

/* fst_fmt_*: the variable's FST values from its raw bytes.  prev: the
 * bytes it was last passed on with, or NULL when it is passed on whatever
 * they were (the first step, after "not recorded") */
static void nvc_format(nvc_sink *k, const nvc_var *var, uint32_t vi, const uint8_t *raw,
                       const uint8_t *prev)
{
    const svcd_nvc_var *v = &var->v;

    if (k->reals_as_events && nvc_is_real(v)) {
        if (v->fmt == SVCD_NVC_F_ANALOG) {
            svcd_nvc_astate st;
            memcpy(&st, raw, sizeof st);
            nvc_emit_event(k, var, vi, &st, 0, 0);
        } else {
            /* a level: the record's double as it is (of a real_vector the
             * first element, the one that is shown); a repeat is dropped */
            uint64_t level;
            memcpy(&level, raw, 8);
            if (!prev || memcmp(prev, raw, 8)) nvc_emit_event(k, var, vi, NULL, level, 0);
        }
        return;
    }

    char small[128];
    size_t need = v->size + 1 > 72 ? v->size + 1 : 72;
    char *buf = need <= sizeof small ? small : (char *)malloc(need);
    if (!buf) return;

    switch (v->fmt) {
    case SVCD_NVC_F_INT:
        for (uint32_t i = 0; i < v->count; ++i) {
            uint64_t val = nvc_uint(raw + (size_t)i * v->esize, v->esize);
            for (uint32_t j = 0; j < v->tsize; ++j)
                buf[v->tsize - 1 - j] = (val & (UINT64_C(1) << j)) ? '1' : '0';
            nvc_put(k, var, vi, i, buf, v->tsize);
        }
        break;
    case SVCD_NVC_F_ANALOG: /* the level at the event's time (its state starts with it) */
    case SVCD_NVC_F_REAL: {
        double d;
        memcpy(&d, raw, 8);
        char id[16];
        nvc_vcd_id(id, nvc_handle(var, 0));
        (void)id;
        char rb[40];
        int rn = snprintf(rb, sizeof rb, "r%.16g", d);
        nvc_tok_put(k, rb, rn > 0 ? (size_t)rn : 0);
        nvc_emit(k, var, vi, 0);
        break;
    }
    case SVCD_NVC_F_PHYSICAL: {
        uint64_t val = nvc_uint(raw, v->esize);
        uint32_t nunits;
        memcpy(&nunits, var->aux, 4);
        const uint8_t *u = var->aux + 4, *uend = var->aux + v->auxlen;
        for (uint32_t ui = 0; ui < nunits && u + 12 <= uend; ++ui) {
            int64_t mult;
            uint32_t len;
            memcpy(&mult, u, 8);
            memcpy(&len, u + 8, 4);
            const char *name = (const char *)u + 12;
            if (len > (size_t)(uend - u) - 12) break;
            if (mult != 0 && ((val % (uint64_t)mult) == 0 || ui + 1 == nunits)) {
                int n = snprintf(buf, need, "%" PRIi64 " %.*s", (int64_t)(val / (uint64_t)mult), (int)len, name);
                nvc_put(k, var, vi, 0, buf, n < 0 ? 0 : (size_t)n < need ? (size_t)n : need - 1);
                break;
            }
            u += 12 + ((len + 3) & ~3u);
        }
        break;
    }
    case SVCD_NVC_F_CHARS:
        for (uint32_t i = 0; i < v->count; ++i) {
            const uint8_t *p = raw + (size_t)i * v->size;
            if (v->auxlen) {
                for (uint32_t j = 0; j < v->size; ++j)
                    buf[j] = p[j] < v->auxlen ? (char)var->aux[p[j]] : '?';
                nvc_put(k, var, vi, i, buf, v->size);
            } else
                nvc_put(k, var, vi, i, (const char *)p, v->size);
        }
        break;
    case SVCD_NVC_F_ENUM: {
        uint64_t val = nvc_uint(raw, v->esize);
        uint32_t cnt, size;
        memcpy(&cnt, var->aux, 4);
        memcpy(&size, var->aux + 4, 4);
        if (val < cnt && 8 + (uint64_t)cnt * size <= v->auxlen) {
            const char *lit = (const char *)var->aux + 8 + val * size;
            nvc_put(k, var, vi, 0, lit, strnlen(lit, size));
        }
        break;
    }
    case SVCD_NVC_F_LOGIC3D: {
        const uint8_t *p = raw;
        for (uint32_t i = 0; i < v->count; ++i) {
            for (uint32_t j = 0; j < v->size; ++j, p += v->esize) {
                uint64_t code = nvc_uint(p, v->esize);
                buf[j] = code < 8 ? (char)var->aux[code] : 'x';
            }
            nvc_put(k, var, vi, i, buf, v->size);
        }
        break;
    }
    case SVCD_NVC_F_VERILOG:
        for (uint32_t i = 0; i < v->count; ++i) {
            const uint8_t *p = raw + (size_t)i * v->size;
            for (uint32_t j = 0; j < v->size; ++j)
                buf[j] = (char)var->aux[p[j] & 3];
            nvc_put(k, var, vi, i, buf, v->size);
        }
        break;
    }

    if (buf != small) free(buf);
}

/* The handles a variable's values are passed for (as nvc_format) */
static uint32_t nvc_nhandles(const svcd_nvc_var *v)
{
    switch (v->fmt) {
    case SVCD_NVC_F_REAL:
    case SVCD_NVC_F_ANALOG:
    case SVCD_NVC_F_PHYSICAL:
    case SVCD_NVC_F_ENUM: return 1;
    default: return v->count;
    }
}

/* A variable that is not recorded: the VCD unknown for each handle */
static void nvc_format_unknown(nvc_sink *k, const nvc_var *var, uint32_t vi)
{
    const svcd_nvc_var *v = &var->v;
    const uint32_t nh = nvc_nhandles(v);
    if (k->reals_as_events && nvc_is_real(v)) {
        nvc_emit_event(k, var, vi, NULL, 0, 1);
        return;
    }
    for (uint32_t h = 0; h < nh; ++h) {
        if (nvc_is_real(v)) {
            nvc_tok_put(k, "rnan", 4);
        } else if (v->vartype == SVCD_NVC_VT_GEN_STRING) {
            nvc_tok_put(k, "s", 1);
        } else {
            const uint32_t w = v->fmt == SVCD_NVC_F_INT ? v->tsize : v->size;
            if (w <= 1)
                nvc_tok_put(k, "x", 1);
            else {
                static const char xs[] = "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
                nvc_tok_put(k, "b", 1);
                for (uint32_t left = w; left;) {
                    const uint32_t n = left < sizeof xs - 1 ? left : (uint32_t)(sizeof xs - 1);
                    nvc_tok_put(k, xs, n);
                    left -= n;
                }
            }
        }
        nvc_emit(k, var, vi, h);
    }
}

/* Keyframes: the time (8 bytes; r2: 24) + state bytes, or that plus the
 * off-bitmap */
static size_t nvc_bitmap_bytes(const nvc_schema *sc) { return 4 * (((size_t)sc->nvars + 31) / 32); }

/* 0 short, 1 with an off-bitmap, -1 neither */
static int nvc_kf_form(const nvc_schema *sc, size_t kflen)
{
    if (kflen == sc->kf_head + sc->state_bytes) return 0;
    if (kflen == sc->kf_head + sc->state_bytes + nvc_bitmap_bytes(sc)) return 1;
    return -1;
}

/* The time reached when the keyframe was made; -1 if it is not a time */
static int nvc_kf_time(const nvc_schema *sc, const uint8_t *kf, svcd_time *t)
{
    if (sc->records == 2) {
        uint32_t zero;
        memcpy(&t->lo, kf, 8);
        memcpy(&t->hi, kf + 8, 8);
        memcpy(&t->exp, kf + 16, 4);
        memcpy(&zero, kf + 20, 4);
        t->zero = 0;
        return t->exp < SVCD_EXP_MIN || t->exp > SVCD_EXP_MAX || zero ? -1 : 0;
    }
    uint64_t u;
    memcpy(&u, kf, 8);
    nvc_time1(sc, u, t);
    return 0;
}

/* Whether var i is off in a keyframe of form `form` */
static int nvc_kf_off(const nvc_schema *sc, const uint8_t *kf, int form, uint32_t i)
{
    if (form != 1) return 0;
    uint32_t word;
    memcpy(&word, kf + sc->kf_head + sc->state_bytes + 4 * (size_t)(i / 32), 4);
    return (word >> (i % 32)) & 1;
}

/* Replay: walk the records of one log.  on_time(t, delta), on_value(i),
 * on_off(i) for an M_OFF.  off[var] (if set): not recorded now.  Times
 * are exact: an r1 record's with the header's unit, an r2 log's base plus
 * the offset its TIME2 records add up to. */
typedef struct nvc_replay {
    const nvc_schema *sc;
    uint8_t *state;
    uint8_t *off;
    void *user;
    int (*on_time)(struct nvc_replay *r, const svcd_time *t, uint32_t delta);
    int (*on_value)(struct nvc_replay *r, uint32_t i);
    int (*on_off)(struct nvc_replay *r, uint32_t i);
    int (*on_end)(struct nvc_replay *r, const svcd_time *t);
    svcd_time now;
    int stop;      /* set by on_time or on_end: leave the log before that record */
    unsigned form; /* of the analog record on_value is called for */
    uint64_t values, deltas, offs;
    uint64_t events, slopes, level32, slope32, past; /* analog records */
} nvc_replay;

/* -1, 0, 1 as svcd_time_cmp; the common case (one unit) without scaling */
static int nvc_tcmp(const svcd_time *a, const svcd_time *b)
{
    if (a->exp == b->exp) {
        if (a->hi != b->hi) return a->hi < b->hi ? -1 : 1;
        return a->lo < b->lo ? -1 : a->lo > b->lo;
    }
    return svcd_time_cmp(a, b);
}

/* 1 if t is less than UINT64_MAX units of 10^unit_exp s: the times a
 * 64-bit number of store units can say (UINT64_MAX is SVCD_T_UNKNOWN,
 * and svcd_time_to_units saturates one below it) */
static int nvc_fits64(const svcd_time *t, int32_t unit_exp)
{
    svcd_time lim;
    if (t->exp == unit_exp) return !t->hi && t->lo != UINT64_MAX;
    if (unit_exp > -3) return 1; /* (2^64 units are past the range of a store) */
    svcd_time_set(&lim, UINT64_MAX, 0, unit_exp);
    return svcd_time_cmp(t, &lim) < 0;
}

/* base: the segment's (r2: NULL if it has none; r1: not used) */
static int nvc_run(nvc_replay *r, const svcd_time *base, const uint8_t *p, size_t len, char *err,
                   size_t errlen)
{
    const nvc_schema *sc = r->sc;
    const int r2 = sc->records == 2;
    const uint8_t *end = p + len;
    int timed = 0;     /* a TIME record in this log so far */
    uint64_t ticks = 0; /* r2: from the base to now */
    r->stop = 0;
    if (r2) {
        if (!len) return 0;
        if (!base) return nvc_fail(err, errlen, "log: the segment has no time base%s", NULL);
        r->now = *base;
    }
    while (p < end) {
        if (end - p < 4) return nvc_fail(err, errlen, "log: truncated record%s", NULL);
        uint32_t tag;
        memcpy(&tag, p, 4);
        p += 4;
        if (tag == SVCD_NVC_M_TIME2 || tag == SVCD_NVC_M_END2) {
            if (!r2) return nvc_fail(err, errlen, "log: bad record tag%s", NULL);
            const int is_end = tag == SVCD_NVC_M_END2;
            uint64_t dt, d = 0;
            int n = svcd_nvc_get_uvarint(p, (size_t)(end - p), &dt);
            if (n > 0 && !is_end) {
                p += n;
                n = svcd_nvc_get_uvarint(p, (size_t)(end - p), &d);
                if (n > 5 || (n > 0 && d > UINT32_MAX)) n = -1;
            }
            if (n == 0)
                return nvc_fail(err, errlen, is_end ? "log: truncated end%s" : "log: truncated time%s",
                                NULL);
            if (n < 0) return nvc_fail(err, errlen, "log: bad varint%s", NULL);
            p += n;
            svcd_time t = *base;
            if (ticks + dt < ticks)
                return nvc_fail(err, errlen, "log: time beyond the segment's span%s", NULL);
            if (svcd_time_add(&t, ticks + dt))
                return nvc_fail(err, errlen, "log: time beyond the range of a store%s", NULL);
            if (is_end) {
                if (r->on_end && r->on_end(r, &t)) return -1;
            } else {
                r->deltas++;
                timed = 1;
                if (r->on_time && r->on_time(r, &t, (uint32_t)d)) return -1;
            }
            if (r->stop) return 0;
            ticks += dt;
            r->now = t;
        } else if (tag == SVCD_NVC_M_TIME) {
            if (r2) return nvc_fail(err, errlen, "log: r1 time record in an r2 log%s", NULL);
            if (end - p < 12) return nvc_fail(err, errlen, "log: truncated time%s", NULL);
            uint64_t u;
            uint32_t d;
            svcd_time t;
            memcpy(&u, p, 8);
            memcpy(&d, p + 8, 4);
            p += 12;
            nvc_time1(sc, u, &t);
            r->deltas++;
            timed = 1;
            if (r->on_time && r->on_time(r, &t, d)) return -1;
            if (r->stop) return 0;
            r->now = t;
        } else if (tag == SVCD_NVC_M_END) {
            if (r2) return nvc_fail(err, errlen, "log: r1 time record in an r2 log%s", NULL);
            if (end - p < 8) return nvc_fail(err, errlen, "log: truncated end%s", NULL);
            uint64_t u;
            svcd_time t;
            memcpy(&u, p, 8);
            p += 8;
            nvc_time1(sc, u, &t);
            if (r->on_end && r->on_end(r, &t)) return -1;
            if (r->stop) return 0;
            r->now = t;
        } else if (tag == SVCD_NVC_M_OFF) {
            if (end - p < 4) return nvc_fail(err, errlen, "log: truncated M_OFF%s", NULL);
            uint32_t v;
            memcpy(&v, p, 4);
            p += 4;
            if (v >= sc->nvars) return nvc_fail(err, errlen, "log: M_OFF of no variable%s", NULL);
            if (!timed) return nvc_fail(err, errlen, "log: M_OFF before a time%s", NULL);
            r->offs++;
            if (r->off) r->off[v] = 1;
            if (r->on_off && r->on_off(r, v)) return -1;
        } else if (tag < sc->nvars) {
            const nvc_var *v = &sc->vars[tag];
            if (v->v.fmt == SVCD_NVC_F_ANALOG) {
                svcd_nvc_astate st;
                const int n = svcd_nvc_get_analog(p, (size_t)(end - p), &r->now, &st);
                if (n == 0) return nvc_fail(err, errlen, "log: truncated value%s", NULL);
                if (n < 0) return nvc_fail(err, errlen, "log: bad analog form%s", NULL);
                r->form = p[0];
                r->events++;
                if (r->form & SVCD_NVC_FM_SLOPE) r->slopes++;
                if (r->form & SVCD_NVC_FM_L32) r->level32++;
                if (r->form & SVCD_NVC_FM_S32) r->slope32++;
                if (r->form & SVCD_NVC_FM_PAST) r->past++;
                memcpy(r->state + v->off, &st, sizeof st);
                p += n;
            } else {
                if ((size_t)(end - p) < v->v.vsize)
                    return nvc_fail(err, errlen, "log: truncated value%s", NULL);
                memcpy(r->state + v->off, p, v->v.vsize);
                p += v->v.vsize;
            }
            r->values++;
            if (r->off) r->off[tag] = 0; /* recorded again */
            if (r->on_value && r->on_value(r, tag)) return -1;
        } else
            return nvc_fail(err, errlen, "log: bad record tag%s", NULL);
    }
    return 0;
}

/* The base nvc_run wants for a mapped log: *bp = NULL for r1 and for a
 * log with no bytes.  -1 (err) for an r2 log without one. */
static int nvc_log_base(const nvc_schema *sc, const svcd_view *v, size_t loglen, int open,
                        svcd_time *base, const svcd_time **bp, char *err, size_t errlen)
{
    *bp = NULL;
    if (sc->records != 2 || !loglen) return 0;
    if (svcd_view_base(v, base))
        return nvc_fail(err, errlen,
                        open ? "replay: the open segment has no time base%s"
                             : "replay: a segment has no time base%s",
                        NULL);
    *bp = base;
    return 0;
}

/*----------------------------------------------------------------------
 * Replay with formatting, and VCD export on it
 */
typedef struct nvc_play {
    const nvc_schema *sc;
    nvc_sink sink;
    uint8_t *out;      /* values last formatted */
    uint8_t *out_unk;  /* per variable: last formatted as not recorded */
    uint8_t *want;     /* per variable */
    uint32_t *changed; /* variables changed in this time step, in order */
    uint8_t *mark;
    uint32_t nchanged;
    int started;       /* the first time step was passed on */
    int have_step;     /* records seen for the current time step */
    svcd_time step;    /* its time */
    svcd_time passed;  /* last time passed on (or the keyframe's) */
    int have_passed;   /* passed was passed on (not only the keyframe's) */
    void (*time)(void *user, const svcd_time *t, int kind);
    int units64;       /* r2 through the token API: times are passed as 64-bit store units */
    int beyond;        /* ... and one does not fit: the replay stops there */
} nvc_play;

typedef struct nvc_last_time {
    svcd_time t;
    int any;
} nvc_last_time;

static int nvc_lt_time(nvc_replay *r, const svcd_time *t, uint32_t delta)
{
    nvc_last_time *l = (nvc_last_time *)r->user;
    (void)delta;
    l->t = *t;
    l->any = 1;
    return 0;
}

/* 1 if the log of saved segment seg has a TIME record at t (its last one:
 * times only grow), 0 if not, -1 (err) */
static int nvc_seg_has_time(svcd_store *s, const nvc_schema *sc, size_t seg, const svcd_time *t,
                            char *err, size_t errlen)
{
    const void *log = NULL;
    size_t loglen = 0;
    svcd_view *v;
    if (svcd_store_map(s, seg, &log, &loglen, NULL, NULL, &v, err, errlen)) return -1;
    nvc_last_time l;
    memset(&l, 0, sizeof l);
    nvc_replay r;
    memset(&r, 0, sizeof r);
    r.sc = sc;
    r.user = &l;
    r.on_time = nvc_lt_time;
    r.state = (uint8_t *)calloc(sc->state_bytes + 1, 1);
    int rc = -1;
    svcd_time base;
    const svcd_time *bp;
    if (!r.state)
        nvc_fail(err, errlen, "out of memory%s", NULL);
    else if (nvc_log_base(sc, v, loglen, 0, &base, &bp, err, errlen) == 0
             && nvc_run(&r, bp, (const uint8_t *)log, loglen, err, errlen) == 0)
        rc = l.any && nvc_tcmp(&l.t, t) == 0;
    free(r.state);
    svcd_view_release(v);
    return rc;
}

/* The length of the records at the start of a log that belong to time
 * step t: from a TIME t at its start to the first TIME of another time or
 * an END (0 if it does not start with a TIME t).  A truncated record ends
 * it.  These continue a step t that the segment before ended with: a
 * whole replay folds them into that step.  r2: the log's base is t and it
 * starts with TIME2 dt=0 (base NULL: it has none). */
static size_t nvc_lead_len(const nvc_schema *sc, const uint8_t *p, size_t len,
                           const svcd_time *base, const svcd_time *t)
{
    const int r2 = sc->records == 2;
    size_t at = 0;
    if (r2 && (!base || svcd_time_cmp(base, t))) return 0;
    while (len - at >= 4) {
        uint32_t tag;
        memcpy(&tag, p + at, 4);
        size_t n;
        if (r2 && tag == SVCD_NVC_M_TIME2) {
            uint64_t dt, d;
            const int a = svcd_nvc_get_uvarint(p + at + 4, len - at - 4, &dt);
            if (a <= 0 || dt != 0) break;
            const int b = svcd_nvc_get_uvarint(p + at + 4 + a, len - at - 4 - (size_t)a, &d);
            if (b <= 0 || b > 5) break;
            n = 4 + (size_t)a + (size_t)b;
        } else if (!r2 && tag == SVCD_NVC_M_TIME) {
            uint64_t tt;
            svcd_time x;
            if (len - at < 16) break;
            memcpy(&tt, p + at + 4, 8);
            nvc_time1(sc, tt, &x);
            if (nvc_tcmp(&x, t)) break;
            n = 16;
        } else if (at == 0 || tag >= SVCD_NVC_M_BASE) {
            if (at == 0 || tag != SVCD_NVC_M_OFF) break;
            n = 8;
        } else if (tag < sc->nvars) {
            if (sc->vars[tag].v.fmt == SVCD_NVC_F_ANALOG) {
                svcd_nvc_astate st;
                const int a = svcd_nvc_get_analog(p + at + 4, len - at - 4, t, &st);
                if (a <= 0) break;
                n = 4 + (size_t)a;
            } else
                n = 4 + (size_t)sc->vars[tag].v.vsize;
        } else
            break;
        if (len - at < n) break;
        at += n;
    }
    return at;
}

/* Whether a log starts with the end of the simulation */
static int nvc_starts_with_end(const nvc_schema *sc, const uint8_t *p, size_t len)
{
    uint32_t tag;
    if (len < 4) return 0;
    memcpy(&tag, p, 4);
    return tag == (sc->records == 2 ? SVCD_NVC_M_END2 : SVCD_NVC_M_END);
}

/* The log of segment seg, for a look at its start: saved, or the open one
 * (its bytes committed so far).  0, 1 if there is none (yet), -1 (err) */
static int nvc_map_next(svcd_store *s, size_t seg, const void **log, size_t *len,
                        svcd_view **v, char *err, size_t errlen)
{
    if (seg >= svcd_store_nsegs(s)) {
        uint64_t seq;
        size_t cap;
        const volatile uint64_t *committed;
        const volatile uint32_t *state;
        if (svcd_store_map_open(s, &seq, log, &cap, &committed, &state, v) == 0) {
            if (seq == seg) {
                const uint64_t c = __atomic_load_n((const uint64_t *)committed, __ATOMIC_ACQUIRE);
                *len = c < cap ? (size_t)c : cap;
                return 0;
            }
            svcd_view_release(*v);
            *v = NULL;
            if (seq < seg) return 1;
        }
        /* Saved meanwhile? */
        if (svcd_store_rescan(s) < 0 || seg >= svcd_store_nsegs(s)) return 1;
    }
    return svcd_store_map(s, seg, log, len, NULL, NULL, v, err, errlen) ? -1 : 0;
}

/* What a replay has passed on is the state now: the last values and
 * unknowns, every wanted variable (with nothing passed to the caller) */
static void nvc_resync(nvc_play *x, const nvc_replay *r)
{
    const nvc_schema *sc = r->sc;
    const svcd_nvc_value_fn value = x->sink.value;
    void (*const event)(void *, const svcd_nvc_event *) = x->sink.event;
    memcpy(x->out, r->state, sc->state_bytes);
    x->sink.value = NULL;
    x->sink.event = NULL;
    x->sink.all = 1;
    for (uint32_t i = 0; i < sc->nvars; ++i) {
        if (!x->want[i]) continue;
        x->out_unk[i] = r->off[i];
        if (r->off[i])
            nvc_format_unknown(&x->sink, &sc->vars[i], i);
        else
            nvc_format(&x->sink, &sc->vars[i], i, r->state + sc->vars[i].off, NULL);
    }
    x->sink.all = 0;
    x->sink.value = value;
    x->sink.event = event;
}

static void nvc_flush_step(nvc_replay *r)
{
    nvc_play *x = (nvc_play *)r->user;
    const nvc_schema *sc = r->sc;
    nvc_sink *k = &x->sink;
    if (!x->have_step) return;

    /* (a time is passed on once: a continuation of a step passed on by
     * the replay of the segment before is not replayed here, see
     * nvc_replay_range) */
    const int again = x->started && x->have_passed && nvc_tcmp(&x->step, &x->passed) == 0;
    if (x->time && !again)
        x->time(k->user, &x->step, x->started ? SVCD_NVC_STEP : SVCD_NVC_FIRST);
    x->passed = x->step;
    x->have_passed = 1;
    if (!x->started) {
        /* The values at the end of the first step, every variable */
        k->all = 1;
        for (uint32_t i = 0; i < sc->nvars; ++i) {
            if (!x->want[i]) continue;
            if (r->off[i]) {
                nvc_format_unknown(k, &sc->vars[i], i);
                x->out_unk[i] = 1;
            } else
                nvc_format(k, &sc->vars[i], i, r->state + sc->vars[i].off, NULL);
        }
        k->all = 0;
        memcpy(x->out, r->state, sc->state_bytes);
        x->started = 1;
    } else {
        for (uint32_t c = 0; c < x->nchanged; ++c) {
            const uint32_t vi = x->changed[c];
            const nvc_var *v = &sc->vars[vi];
            if (r->off[vi]) {
                if (!x->out_unk[vi]) nvc_format_unknown(k, v, vi);
                x->out_unk[vi] = 1;
                continue;
            }
            /* (an analog variable: its 40 state bytes, so a level given
             * again is dropped and a slope given again at a later time,
             * whose t_event differs, is not) */
            if (!x->out_unk[vi] && !memcmp(x->out + v->off, r->state + v->off, v->v.vsize))
                continue;
            nvc_format(k, v, vi, r->state + v->off, x->out_unk[vi] ? NULL : x->out + v->off);
            memcpy(x->out + v->off, r->state + v->off, v->v.vsize);
            x->out_unk[vi] = 0;
        }
    }
    for (uint32_t c = 0; c < x->nchanged; ++c) x->mark[x->changed[c]] = 0;
    x->nchanged = 0;
    x->have_step = 0;
}

static int nvc_x_time(nvc_replay *r, const svcd_time *t, uint32_t delta)
{
    nvc_play *x = (nvc_play *)r->user;
    (void)delta;
    if (x->units64 && !nvc_fits64(t, x->sc->unit_exp)) {
        x->beyond = 1; /* (nvc_replay_range says so) */
        return -1;
    }
    if (x->have_step && nvc_tcmp(t, &x->step)) nvc_flush_step(r);
    if (!x->have_step) x->step = *t; /* (a step keeps the form of its first TIME) */
    x->have_step = 1;
    return 0;
}

static int nvc_x_value(nvc_replay *r, uint32_t i)
{
    nvc_play *x = (nvc_play *)r->user;
    if (x->want[i] && !x->mark[i]) {
        x->mark[i] = 1;
        x->changed[x->nchanged++] = i;
    }
    return 0;
}

static int nvc_x_end(nvc_replay *r, const svcd_time *t)
{
    nvc_play *x = (nvc_play *)r->user;
    if (x->units64 && !nvc_fits64(t, x->sc->unit_exp)) {
        x->beyond = 1;
        return -1;
    }
    nvc_flush_step(r);
    /* As fst_close: the time the simulation ended */
    if (x->time && (!x->started || !x->have_passed || nvc_tcmp(&x->passed, t)))
        x->time(x->sink.user, t, SVCD_NVC_END);
    x->passed = *t;
    x->have_passed = 1;
    return 0;
}

/* The log of the segment after the last saved one, to len bytes.  0; -1
 * (err); 1 (err too) when the open segment is not there as asked for: the
 * writer has moved on since the caller looked (sealed it, or ended), or
 * the caller asked for what never was. */
static int nvc_map_tail(svcd_store *s, size_t seg, size_t len, const void **log, svcd_view **v,
                        int *open, char *err, size_t errlen)
{
    size_t loglen = 0;
    *open = 0;
    if (seg < svcd_store_nsegs(s)) {
        if (svcd_store_map(s, seg, log, &loglen, NULL, NULL, v, err, errlen)) return -1;
    } else {
        uint64_t seq;
        const volatile uint64_t *committed;
        const volatile uint32_t *state;
        if (svcd_store_map_open(s, &seq, log, &loglen, &committed, &state, v)) {
            nvc_fail(err, errlen, "replay: the open segment is gone%s", NULL);
            return 1;
        }
        if (seq != seg || __atomic_load_n((const uint64_t *)committed, __ATOMIC_ACQUIRE) < len) {
            svcd_view_release(*v);
            nvc_fail(err, errlen, "replay: the open segment is not the one asked for%s", NULL);
            return 1;
        }
        *open = 1;
    }
    if (loglen < len) {
        svcd_view_release(*v);
        nvc_fail(err, errlen, "replay: the open segment is shorter than asked for%s", NULL);
        return 1;
    }
    return 0;
}

/* r2: 1 if the saved segments of a store with unit 10^unit_exp s have
 * times of UINT64_MAX units or more, which no 64-bit time in store units
 * can say; 0 if not; -1 (err).  The time reached at the last seal is the
 * latest of them.  quick: look at that keyframe only if the segment's
 * t_last, which its writer made from it, is at the limit. */
static int nvc_beyond64(svcd_store *s, int32_t unit_exp, int quick, char *err, size_t errlen)
{
    const size_t n = svcd_store_nsegs(s);
    svcd_time end;
    if (!n) return 0;
    if (quick && svcd_store_seg(s, n - 1)->t_last < UINT64_MAX - 1) return 0;
    if (svcd_nvc_seg_end(s, n - 1, &end, err, errlen)) return -1;
    return !nvc_fits64(&end, unit_exp);
}

/* The token API reads r2 times in store units: possible when no segment
 * has a finer one, and the times fit 64 bits of it */
static int nvc_units_ok(svcd_store *s, const nvc_schema *sc, char *err, size_t errlen)
{
    if (sc->records != 2) return 0;
    for (size_t i = 0; i < svcd_store_nsegs(s); ++i) {
        const int32_t e = svcd_store_seg(s, i)->time_exp;
        if (e != SVCD_EXP_NONE && e < sc->unit_exp)
            return nvc_fail(err, errlen,
                            "replay: this store has steps finer than its unit (use svcd_nvc_xreplay)%s",
                            NULL);
    }
    const int b = nvc_beyond64(s, sc->unit_exp, 1, err, errlen);
    if (b > 0)
        return nvc_fail(err, errlen,
                        "replay: this store has times beyond 64 bits of its unit (use "
                        "svcd_nvc_xreplay)%s",
                        NULL);
    return b;
}

/* The token API on the same replay: times as 64-bit numbers (r1: the
 * records'; r2: store units, exact since no segment is finer and a replay
 * stops at a time that does not fit, nvc_x_time), reals as tokens */
typedef struct nvc_tok_api {
    svcd_nvc_time_fn time;
    svcd_nvc_value_fn value;
    void *user;
    uint32_t mul;
    int32_t exp;
} nvc_tok_api;

static void nvc_ta_time(void *user, const svcd_time *t, int kind)
{
    const nvc_tok_api *a = (const nvc_tok_api *)user;
    if (!a->time) return;
    /* (the common case: the time is in that unit as it stands) */
    if (a->mul == 1 && t->exp == a->exp && !t->hi)
        a->time(a->user, t->lo, kind);
    else
        a->time(a->user, svcd_time_to_units(t, a->mul, a->exp, NULL), kind);
}

static void nvc_ta_value(void *user, uint32_t handle, const char *tok, size_t len)
{
    const nvc_tok_api *a = (const nvc_tok_api *)user;
    a->value(a->user, handle, tok, len);
}

/*----------------------------------------------------------------------
 * What is not saved yet of a store that is being written
 */
/* One look (svcd_store_unsaved): the segments sealed and still being
 * saved, whole, and the open one after them as far as it is committed.
 * u[0].seq == svcd_store_nsegs(s) at the look; n 0: there is none (a
 * finished store, or a writer whose unsaved segments cannot be read from
 * here).  mine: to be freed here. */
typedef struct nvc_tail {
    svcd_unsaved *u;
    size_t n;
    int mine;
} nvc_tail;

static void nvc_tail_free(nvc_tail *tl)
{
    if (tl->mine) svcd_store_unsaved_free(tl->u, tl->n);
    tl->u = NULL;
    tl->n = 0;
}

/* 0; -1 (err); 1 (err) when the writer seals faster than the store can
 * be listed. */
static int nvc_look_tail(svcd_store *s, nvc_tail *tl, char *err, size_t errlen)
{
    memset(tl, 0, sizeof *tl);
    tl->mine = 1;
    const int rc = svcd_store_unsaved(s, &tl->u, &tl->n);
    if (rc < 0) return nvc_fail(err, errlen, "cannot list the store%s", NULL);
    if (rc > 0) {
        nvc_fail(err, errlen, "the open segment moves faster than the store can be listed%s", NULL);
        return 1;
    }
    return 0;
}

/* A look the caller took: it has to be of the store as it is listed */
static int nvc_given_tail(svcd_store *s, nvc_tail *tl, const svcd_unsaved *u, size_t n, char *err,
                          size_t errlen)
{
    memset(tl, 0, sizeof *tl);
    for (size_t i = 0; i < n; ++i)
        if (u[i].seq != svcd_store_nsegs(s) + i || !u[i].v)
            return nvc_fail(err, errlen,
                            "the look is not of the store as it is listed now (look again)%s", NULL);
    tl->u = (svcd_unsaved *)u; /* (not changed, not freed) */
    tl->n = n;
    return 0;
}

/* tok: the caller is the token API (its unit is filled in here), else NULL.
 * moved (may be NULL): set to 1 when the replay fails because the open
 * segment is not there as asked for (nvc_map_tail), before anything was
 * passed on.  tl (NULL: none; with first 0, every saved segment and no
 * tail_len): after the saved segments the unsaved ones of that look. */
static int nvc_replay_range(svcd_store *s, size_t first, size_t count, size_t tail_len,
                            const nvc_tail *tl, const uint8_t *want, size_t nwant,
                            const svcd_nvc_sink *k, nvc_tok_api *tok, int *moved, char *err,
                            size_t errlen)
{
    nvc_schema sc;
    const int tokens = tok != NULL;
    if (moved) *moved = 0;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    if (tok) {
        tok->mul = sc.records == 2 ? 1 : sc.t1_mul;
        tok->exp = sc.records == 2 ? sc.unit_exp : sc.t1_exp;
    }
    const size_t nsegs = svcd_store_nsegs(s);
    const size_t ntail = tl ? tl->n : 0;
    if (first > nsegs || count > nsegs - first || (ntail && (first || count != nsegs || tail_len))) {
        free(sc.vars);
        return nvc_fail(err, errlen, "replay: no such segments%s", NULL);
    }
    if (tokens && nvc_units_ok(s, &sc, err, errlen)) {
        free(sc.vars);
        return -1;
    }

    int rc = -1;
    /* (the segment before in the loop below was only more of a time step
     * that an earlier replay passed on.  Here, before the first goto:
     * this file is also built as C++, in the Verilator runtime) */
    int cont = 0;
    nvc_play x;
    memset(&x, 0, sizeof x);
    nvc_replay r;
    memset(&r, 0, sizeof r);

    r.sc = &sc;
    x.sc = &sc;
    x.units64 = tokens && sc.records == 2;
    x.time = k->time;
    x.sink.value = k->value;
    x.sink.event = k->event;
    x.sink.reals_as_events = k->event != NULL;
    x.sink.user = k->user;
    r.state = (uint8_t *)calloc(sc.state_bytes + 1, 1);
    r.off = (uint8_t *)calloc(sc.nvars + 1, 1);
    x.out = (uint8_t *)calloc(sc.state_bytes + 1, 1);
    x.out_unk = (uint8_t *)calloc(sc.nvars + 1, 1);
    x.want = (uint8_t *)calloc(sc.nvars + 1, 1);
    x.changed = (uint32_t *)calloc(sc.nvars + 1, 4);
    x.mark = (uint8_t *)calloc(sc.nvars + 1, 1);
    x.sink.last = (nvc_tok **)calloc(sc.nvars + 1, sizeof(nvc_tok *));
    if (!r.state || !r.off || !x.out || !x.out_unk || !x.want || !x.changed || !x.mark
        || !x.sink.last) {
        nvc_fail(err, errlen, "out of memory%s", NULL);
        goto done;
    }
    for (uint32_t i = 0; i < sc.nvars; ++i) {
        if (!(x.sink.last[i] = (nvc_tok *)calloc(sc.vars[i].v.count, sizeof(nvc_tok)))) {
            nvc_fail(err, errlen, "out of memory%s", NULL);
            goto done;
        }
        /* A variable is formatted if any of its handles is wanted */
        for (uint32_t h = 0; h < sc.vars[i].v.count; ++h) {
            uint32_t hd = nvc_handle(&sc.vars[i], h);
            if (!want || (hd < nwant && want[hd])) x.want[i] = 1;
        }
    }

    r.user = &x;
    r.on_time = nvc_x_time;
    r.on_value = nvc_x_value;
    r.on_off = nvc_x_value; /* an M_OFF changes what the variable shows */
    r.on_end = nvc_x_end;

    if (first > 0) {
        /* Start from the state at the end of the segment before: its
         * keyframe.  The last values passed on are those, so a value is
         * passed on where it changes from them, as in a whole replay.
         * (An analog variable's state there is its event as it was
         * recorded, with the time it began: nothing is re-based.) */
        const void *kf = NULL;
        size_t kflen = 0;
        svcd_view *v;
        if (svcd_store_map(s, first - 1, NULL, NULL, &kf, &kflen, &v, err, errlen)) goto done;
        const int form = nvc_kf_form(&sc, kflen);
        if (form < 0 || nvc_kf_time(&sc, (const uint8_t *)kf, &r.now)) {
            svcd_view_release(v);
            nvc_fail(err, errlen,
                     form < 0 ? "replay: a keyframe has the wrong size%s"
                              : "replay: a keyframe has no time%s",
                     NULL);
            goto done;
        }
        memcpy(r.state, (const uint8_t *)kf + sc.kf_head, sc.state_bytes);
        for (uint32_t i = 0; i < sc.nvars; ++i)
            r.off[i] = (uint8_t)nvc_kf_off(&sc, (const uint8_t *)kf, form, i);
        svcd_view_release(v);
        nvc_resync(&x, &r);
        x.started = 1;
        x.passed = r.now;
    }

    /* A time step can go on in the next segment (a continuation: its log
     * starts with a TIME of the time the segment before ended with, as
     * after a seal and a select while paused).  The step belongs wholly
     * to the replay it starts in, so that segment-wise replays pass on
     * what a whole replay does: that one takes in the records of the
     * continuation before it passes the step on (below), and the replay
     * of the continuation segment applies them to its state without
     * passing anything on (here).  A step can go on through several
     * segments (seals in a row): when the first segment of the range is
     * nothing but the rest of such a step, the next one may be more of
     * it, and so on (cont) -- none of that is passed on either. */
    for (size_t i = first; i < first + count + (tail_len ? 1 : 0) + ntail; ++i) {
        const void *log = NULL;
        size_t loglen = 0;
        svcd_view *v, *own; /* own: to be released here */
        int open = 0;
        if (i < first + count) {
            if (svcd_store_map(s, i, &log, &loglen, NULL, NULL, &v, err, errlen)) goto done;
            own = v;
        } else if (ntail) {
            /* (an unsaved segment of the look: its view is the look's) */
            const svcd_unsaved *u = &tl->u[i - first - count];
            log = u->log;
            loglen = (size_t)u->committed;
            v = u->v;
            own = NULL;
            open = 1;
        } else {
            const int m = nvc_map_tail(s, i, tail_len, &log, &v, &open, err, errlen);
            if (m) {
                if (m > 0 && moved) *moved = 1;
                goto done;
            }
            own = v;
            loglen = tail_len;
        }
        svcd_time base;
        const svcd_time *bp;
        if (nvc_log_base(&sc, v, loglen, open, &base, &bp, err, errlen)) {
            svcd_view_release(own);
            goto done;
        }
        if (tokens && bp && bp->exp < sc.unit_exp) {
            svcd_view_release(own);
            nvc_fail(err, errlen,
                     "replay: this store has steps finer than its unit (use svcd_nvc_xreplay)%s",
                     NULL);
            goto done;
        }
        size_t skip = 0;
        if (first > 0 && (i == first || cont)) {
            /* r.now is the keyframe's time: the time reached at the seal
             * (after a segment that was only the rest of a step: the time
             * of that step) */
            const size_t lead = nvc_lead_len(&sc, (const uint8_t *)log, loglen, bp, &r.now);
            /* Was a step at that time passed on by the replay before?
             * Asked when the log goes on with that step, and when it
             * starts with the end (which is passed on as a time only if
             * it is not the time of the last step).  After a segment
             * that was only the rest of such a step it was. */
            const int ask = lead || nvc_starts_with_end(&sc, (const uint8_t *)log, loglen);
            const int has = i > first ? lead != 0
                            : ask     ? nvc_seg_has_time(s, &sc, first - 1, &r.now, err, errlen)
                                      : 0;
            if (has < 0) {
                svcd_view_release(own);
                goto done;
            }
            if (has && lead) {
                nvc_replay quiet = r;
                quiet.on_time = NULL;
                quiet.on_value = NULL;
                quiet.on_off = NULL;
                quiet.on_end = NULL;
                if (nvc_run(&quiet, bp, (const uint8_t *)log, lead, err, errlen)) {
                    svcd_view_release(own);
                    goto done;
                }
                r.now = quiet.now;
                nvc_resync(&x, &r);
                skip = lead;
            }
            if (has) x.have_passed = 1; /* by the replay of the segment before */
            cont = has && lead && lead == loglen;
        }
        int bad = nvc_run(&r, bp, (const uint8_t *)log + skip, loglen - skip, err, errlen);
        svcd_view_release(own);
        if (bad) goto done;
    }
    if (!tail_len && !ntail && count > 0 && x.have_step) {
        /* The continuations of the last step (several if each is only
         * that, as with seals in a row).  t_first in store units is a
         * cheap first test only: two steps can share a tick. */
        uint64_t step_units = 0;
        if (sc.records == 2)
            step_units = svcd_time_to_units(&x.step, 1, sc.unit_exp, NULL);
        else
            step_units = svcd_time_to_units(&x.step, sc.t1_mul, sc.t1_exp, NULL);
        for (size_t j = first + count;; ++j) {
            if (j < svcd_store_nsegs(s) && svcd_store_seg(s, j)->t_first != step_units) break;
            const void *log = NULL;
            size_t loglen = 0;
            svcd_view *v = NULL;
            const int m = nvc_map_next(s, j, &log, &loglen, &v, err, errlen);
            if (m < 0) goto done;
            if (m) break;
            svcd_time base;
            const svcd_time *bp = NULL;
            if (sc.records == 2 && loglen && svcd_view_base(v, &base) == 0) bp = &base;
            const size_t lead = nvc_lead_len(&sc, (const uint8_t *)log, loglen, bp, &x.step);
            const int bad = lead ? nvc_run(&r, bp, (const uint8_t *)log, lead, err, errlen) : 0;
            const int more = lead && lead == loglen && j < svcd_store_nsegs(s);
            svcd_view_release(v);
            if (bad) goto done;
            if (!more) break;
        }
    }
    nvc_flush_step(&r);
    rc = 0;
    if (x.sink.oom) rc = nvc_fail(err, errlen, "out of memory%s", NULL);

done:
    if (x.beyond)
        nvc_fail(err, errlen,
                 "replay: this store has times beyond 64 bits of its unit (use svcd_nvc_xreplay)%s",
                 NULL);
    free(x.sink.tok.p);
    if (x.sink.last) {
        for (uint32_t i = 0; i < sc.nvars; ++i) {
            if (x.sink.last[i])
                for (uint32_t h = 0; h < sc.vars[i].v.count; ++h) free(x.sink.last[i][h].p);
            free(x.sink.last[i]);
        }
        free(x.sink.last);
    }
    free(r.state);
    free(r.off);
    free(x.out);
    free(x.out_unk);
    free(x.want);
    free(x.changed);
    free(x.mark);
    free(sc.vars);
    return rc;
}

int svcd_nvc_xreplay(svcd_store *s, const uint8_t *want, size_t nwant, const svcd_nvc_sink *k,
                     char *err, size_t errlen)
{
    return nvc_replay_range(s, 0, svcd_store_nsegs(s), 0, NULL, want, nwant, k, NULL, NULL, err,
                            errlen);
}

int svcd_nvc_xreplay_segments(svcd_store *s, size_t first, size_t count, const uint8_t *want,
                              size_t nwant, const svcd_nvc_sink *k, char *err, size_t errlen)
{
    return nvc_replay_range(s, first, count, 0, NULL, want, nwant, k, NULL, NULL, err, errlen);
}

int svcd_nvc_xreplay_tail(svcd_store *s, size_t seg, size_t len, const uint8_t *want, size_t nwant,
                          const svcd_nvc_sink *k, char *err, size_t errlen)
{
    if (seg > svcd_store_nsegs(s))
        return nvc_fail(err, errlen, "replay: no such segment%s", NULL);
    return nvc_replay_range(s, seg, 0, len, NULL, want, nwant, k, NULL, NULL, err, errlen);
}

static int nvc_tok_replay(svcd_store *s, size_t first, size_t count, size_t tail_len,
                          const uint8_t *want, size_t nwant, svcd_nvc_time_fn time,
                          svcd_nvc_value_fn value, void *user, char *err, size_t errlen)
{
    nvc_tok_api a;
    svcd_nvc_sink k;
    a.time = time;
    a.value = value;
    a.user = user;
    a.mul = 1; /* (the replay fills the unit in) */
    a.exp = 0;
    k.time = nvc_ta_time;
    k.value = value ? nvc_ta_value : NULL;
    k.event = NULL;
    k.user = &a;
    return nvc_replay_range(s, first, count, tail_len, NULL, want, nwant, &k, &a, NULL, err,
                            errlen);
}

int svcd_nvc_replay(svcd_store *s, const uint8_t *want, size_t nwant, svcd_nvc_time_fn time,
                    svcd_nvc_value_fn value, void *user, char *err, size_t errlen)
{
    return nvc_tok_replay(s, 0, svcd_store_nsegs(s), 0, want, nwant, time, value, user, err,
                          errlen);
}

int svcd_nvc_replay_segments(svcd_store *s, size_t first, size_t count, const uint8_t *want,
                             size_t nwant, svcd_nvc_time_fn time, svcd_nvc_value_fn value,
                             void *user, char *err, size_t errlen)
{
    return nvc_tok_replay(s, first, count, 0, want, nwant, time, value, user, err, errlen);
}

int svcd_nvc_replay_tail(svcd_store *s, size_t seg, size_t len, const uint8_t *want,
                         size_t nwant, svcd_nvc_time_fn time, svcd_nvc_value_fn value,
                         void *user, char *err, size_t errlen)
{
    if (seg > svcd_store_nsegs(s))
        return nvc_fail(err, errlen, "replay: no such segment%s", NULL);
    return nvc_tok_replay(s, seg, 0, len, want, nwant, time, value, user, err, errlen);
}

int svcd_nvc_vcd_header(svcd_store *s, const char **text, size_t *len, uint32_t *max_handle,
                        char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    *text = sc.header; /* points into the store's schema */
    *len = sc.header_len;
    uint32_t m = 0;
    for (uint32_t i = 0; i < sc.nvars; ++i)
        for (uint32_t h = 0; h < sc.vars[i].v.count; ++h)
            if (nvc_handle(&sc.vars[i], h) > m) m = nvc_handle(&sc.vars[i], h);
    if (max_handle) *max_handle = m;
    free(sc.vars);
    return 0;
}

/* VCD export: the tokens become "token id" lines (FST's syntax: no space
 * after a one-character scalar), the first step a $dumpvars block in
 * FST's order (its first frame has the handles from the last). */
typedef struct nvc_vcd {
    FILE *f;
    char **first;      /* [handle] lines of the first step */
    uint32_t nfirst;
    int in_first;
    int time_due;
    uint64_t time;
    uint64_t written;
    int wrote_any;
} nvc_vcd;

static char *nvc_line(uint32_t handle, const char *tok, size_t n)
{
    char id[16];
    nvc_vcd_id(id, handle);
    char *line = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&line, &len);
    if (!f) return NULL;
    if (n >= 1 && tok[0] == 's') {
        /* a string, escaped as fstUtilityBinToEsc does */
        fputc('s', f);
        nvc_put_esc(f, (const uint8_t *)tok + 1, n - 1);
        fprintf(f, " %s\n", id);
    } else if (n == 1)
        fprintf(f, "%c%s\n", tok[0], id); /* scalars: "1!" */
    else {
        fwrite(tok, 1, n, f); /* "b01 !", "r0.5 !" */
        fprintf(f, " %s\n", id);
    }
    fclose(f);
    return line;
}

static void nvc_vcd_end_first(nvc_vcd *v)
{
    if (!v->in_first) return;
    for (uint32_t h = v->nfirst; h > 0; --h)
        if (v->first[h - 1]) {
            fputs(v->first[h - 1], v->f);
            free(v->first[h - 1]);
            v->first[h - 1] = NULL;
        }
    fputs("$end\n", v->f);
    v->in_first = 0;
}

static void nvc_vcd_time(void *user, uint64_t t, int kind)
{
    nvc_vcd *v = (nvc_vcd *)user;
    nvc_vcd_end_first(v);
    if (kind == SVCD_NVC_FIRST) {
        fprintf(v->f, "#%" PRIu64 "\n$dumpvars\n", t);
        v->in_first = 1;
        v->written = t;
        v->wrote_any = 1;
    } else if (kind == SVCD_NVC_END) {
        if (!v->wrote_any || v->written != t) fprintf(v->f, "#%" PRIu64 "\n", t);
        v->written = t;
        v->wrote_any = 1;
    } else {
        v->time = t;
        v->time_due = 1;
    }
}

static void nvc_vcd_value(void *user, uint32_t handle, const char *tok, size_t n)
{
    nvc_vcd *v = (nvc_vcd *)user;
    char *line = nvc_line(handle, tok, n);
    if (!line) return;
    if (v->in_first) {
        if (handle >= 1 && handle <= v->nfirst) {
            free(v->first[handle - 1]);
            v->first[handle - 1] = line;
            return;
        }
    } else if (v->time_due) {
        fprintf(v->f, "#%" PRIu64 "\n", v->time);
        v->written = v->time;
        v->time_due = 0;
    }
    fputs(line, v->f);
    free(line);
}

int svcd_nvc_export_vcd(svcd_store *s, const char *out, char *err, size_t errlen)
{
    const char *header;
    size_t hlen;
    uint32_t maxh;
    if (svcd_nvc_vcd_header(s, &header, &hlen, &maxh, err, errlen)) return -1;
    if (!out) return nvc_fail(err, errlen, "export-vcd: an output file is needed for an nvc store (-o FILE)%s", NULL);

    /* r2: the times written are store units, which are the header's
     * $timescale; nothing is rescaled.  And a VCD has no slopes. */
    uint64_t slopes = 0;
    {
        uint32_t records = 1, umul = 0;
        int32_t uexp = 0;
        if (svcd_nvc_schema_info(s, &records, NULL, NULL, err, errlen)) return -1;
        if (records == 2) {
            svcd_nvc_counts c;
            (void)svcd_store_unit(s, &umul, &uexp);
            for (size_t i = 0; i < svcd_store_nsegs(s); ++i) {
                const int32_t e = svcd_store_seg(s, i)->time_exp;
                if (e != SVCD_EXP_NONE && e < uexp)
                    return nvc_fail(err, errlen,
                                    "export-vcd: this store has steps finer than its unit (use "
                                    "svcd export-events)%s",
                                    NULL);
            }
            if (uexp < -15)
                return nvc_fail(err, errlen,
                                "export-vcd: the store unit is below 1 fs, the finest VCD has (use "
                                "svcd export-events)%s",
                                NULL);
            /* (before the file is made: the replay would stop there) */
            const int beyond = nvc_beyond64(s, uexp, 0, err, errlen);
            if (beyond < 0) return -1;
            if (beyond)
                return nvc_fail(err, errlen,
                                "export-vcd: this store has times beyond 64 bits of its unit (use "
                                "svcd export-events)%s",
                                NULL);
            if (svcd_nvc_count(s, &c, err, errlen)) return -1;
            slopes = c.slopes;
        }
    }

    nvc_vcd v;
    memset(&v, 0, sizeof v);
    v.nfirst = maxh;
    v.first = (char **)calloc((size_t)maxh + 1, sizeof(char *));
    if (!v.first) return nvc_fail(err, errlen, "out of memory%s", NULL);
    v.f = fopen(out, "wb");
    if (!v.f) {
        free(v.first);
        return nvc_fail(err, errlen, "cannot write %s", out);
    }
    if (slopes) {
        fprintf(v.f,
                "$comment svcd: %" PRIu64 " events with a slope written as levels; svcd "
                "export-events has them $end\n",
                slopes);
        fprintf(stderr,
                "svcd: %" PRIu64 " events with a slope written as levels; svcd export-events has "
                "them\n",
                slopes);
    }
    fwrite(header, 1, hlen, v.f);

    int rc = svcd_nvc_replay(s, NULL, 0, nvc_vcd_time, nvc_vcd_value, &v, err, errlen);
    nvc_vcd_end_first(&v);
    for (uint32_t h = 0; h < v.nfirst; ++h) free(v.first[h]);
    free(v.first);
    if (fclose(v.f) != 0 && rc == 0) rc = nvc_fail(err, errlen, "cannot write %s", out);
    return rc;
}

/*----------------------------------------------------------------------
 * Verify and count
 */
typedef struct nvc_verify_ctx {
    int bad;          /* 1: a PAST time, 2: a wide record of a low-precision variable */
    uint32_t bad_var;
    uint8_t exps[SVCD_EXP_MAX - SVCD_EXP_MIN + 1]; /* units of the segments so far */
} nvc_verify_ctx;

static int nvc_v_value(nvc_replay *r, uint32_t i)
{
    nvc_verify_ctx *c = (nvc_verify_ctx *)r->user;
    const nvc_var *v = &r->sc->vars[i];
    if (v->v.fmt != SVCD_NVC_F_ANALOG || c->bad) return 0;
    if (r->form & SVCD_NVC_FM_PAST) {
        /* The event began at a time some segment up to this one has: not
         * after now, and in a unit a reader of these segments holds */
        svcd_nvc_astate st;
        svcd_time t;
        memcpy(&st, r->state + v->off, sizeof st);
        svcd_time_set(&t, st.t_lo, st.t_hi, st.t_exp);
        if (svcd_time_cmp(&t, &r->now) > 0 || !c->exps[st.t_exp - SVCD_EXP_MIN]) {
            c->bad = 1;
            c->bad_var = i;
        }
    }
    if ((v->aflags & SVCD_NVC_AF_LOWPREC)
        && (!(r->form & SVCD_NVC_FM_L32)
            || ((r->form & SVCD_NVC_FM_SLOPE) && !(r->form & SVCD_NVC_FM_S32)))) {
        c->bad = 2;
        c->bad_var = i;
    }
    return 0;
}

int svcd_nvc_verify(svcd_store *s, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    const int r2 = sc.records == 2;

    int rc = -1;
    nvc_verify_ctx c;
    memset(&c, 0, sizeof c);
    nvc_replay r;
    memset(&r, 0, sizeof r);
    svcd_time kf_before; /* the keyframe time of the segment before */
    memset(&kf_before, 0, sizeof kf_before);
    r.sc = &sc;
    r.user = &c;
    if (r2) r.on_value = nvc_v_value;
    r.state = (uint8_t *)calloc(sc.state_bytes + 1, 1);
    r.off = (uint8_t *)calloc(sc.nvars + 1, 1);
    if (!r.state || !r.off) {
        nvc_fail(err, errlen, "out of memory%s", NULL);
        goto done;
    }

    for (size_t i = 0; i < svcd_store_nsegs(s); ++i) {
        void *log = NULL, *kf = NULL;
        size_t loglen = 0, kflen = 0;
        const svcd_seg_info *si = svcd_store_seg(s, i);
        char what[64], msg[160];
        snprintf(what, sizeof what, "%zu", i);
        if (svcd_store_load(s, i, &log, &loglen, &kf, &kflen, err, errlen)) goto done;
        int bad = 0;
        svcd_time base;
        if (r2) {
            /* The segment's time base: there, its floor the segment's
             * start, and not before the end of the segment before (a
             * reader's time table would go backwards) */
            svcd_time_set(&base, si->base_lo, si->base_hi, si->time_exp);
            if (si->time_exp == SVCD_EXP_NONE) {
                nvc_fail(err, errlen, "segment %s: no time base", what);
                bad = 1;
            } else if (svcd_time_to_units(&base, 1, sc.unit_exp, NULL) != si->t_first) {
                nvc_fail(err, errlen, "segment %s: the base is not the segment's start", what);
                bad = 1;
            } else if (i > 0 && svcd_time_cmp(&base, &kf_before) < 0) {
                nvc_fail(err, errlen,
                         "segment %s: the base is before the end of the segment before", what);
                bad = 1;
            } else
                c.exps[si->time_exp - SVCD_EXP_MIN] = 1;
        }
        if (!bad) bad = nvc_run(&r, r2 ? &base : NULL, (const uint8_t *)log, loglen, err, errlen);
        free(log);
        if (!bad && c.bad) {
            snprintf(msg, sizeof msg,
                     c.bad == 1 ? "segment %zu: a PAST time is not a recorded time (variable %u)"
                                : "segment %zu: a low-precision variable is stored wide (variable %u)",
                     i, c.bad_var);
            nvc_fail(err, errlen, "%s", msg);
            bad = 1;
        }
        const int form = nvc_kf_form(&sc, kflen);
        if (!bad && form < 0) {
            nvc_fail(err, errlen, "segment %s: keyframe has the wrong size", what);
            bad = 1;
        }
        if (!bad) {
            /* The keyframe's time is the time reached at the seal: not
             * before the log's last time, and (in store units) the
             * segment's end */
            svcd_time t;
            const int no_time = nvc_kf_time(&sc, (const uint8_t *)kf, &t);
            const uint64_t units = no_time ? 0
                                   : r2 ? svcd_time_to_units(&t, 1, sc.unit_exp, NULL)
                                        : svcd_time_to_units(&t, sc.t1_mul, sc.t1_exp, NULL);
            if (no_time || units != si->t_last || svcd_time_cmp(&r.now, &t) > 0) {
                nvc_fail(err, errlen, "segment %s: keyframe time is not the segment's end", what);
                bad = 1;
            }
            kf_before = t;
        }
        /* The selection: the bitmap is what the log left off */
        for (uint32_t k = 0; !bad && k < sc.nvars; ++k) {
            if (nvc_kf_off(&sc, (const uint8_t *)kf, form, k) != r.off[k]) {
                snprintf(what, sizeof what, "%zu (variable %u)", i, k);
                nvc_fail(err, errlen, "segment %s: the selection does not reach the keyframe",
                         what);
                bad = 1;
            }
        }
        /* Values: of the variables recorded (an analog variable's state:
         * the event as recorded, so the same bytes wherever replay
         * started) */
        for (uint32_t k = 0; !bad && k < sc.nvars; ++k) {
            const nvc_var *v = &sc.vars[k];
            if (!r.off[k]
                && memcmp((const uint8_t *)kf + sc.kf_head + v->off, r.state + v->off, v->v.vsize)) {
                snprintf(what, sizeof what, "%zu (variable %u)", i, k);
                nvc_fail(err, errlen, "segment %s: replay does not reach the keyframe", what);
                bad = 1;
            }
        }
        free(kf);
        if (bad) goto done;
    }
    rc = 0;

done:
    free(r.state);
    free(r.off);
    free(sc.vars);
    return rc;
}

typedef struct nvc_count_ctx {
    uint64_t steps;
    int any;
    svcd_time last;
} nvc_count_ctx;

static int nvc_c_time(nvc_replay *r, const svcd_time *t, uint32_t delta)
{
    nvc_count_ctx *c = (nvc_count_ctx *)r->user;
    (void)delta;
    if (!c->any || nvc_tcmp(t, &c->last)) c->steps++;
    c->any = 1;
    c->last = *t;
    return 0;
}

static int nvc_lt_end(nvc_replay *r, const svcd_time *t)
{
    nvc_last_time *l = (nvc_last_time *)r->user;
    l->t = *t;
    l->any = 1;
    return 0;
}

/* The time reached, as far as the saved segments and the unsaved ones
 * (tl, from nvc_look_tail: n 0 if there are none) say: the latest of the
 * time reached at the last seal that is saved (the last keyframe's
 * time), the last step in each unsaved log, and each unsaved segment's
 * t_last -- store units, so the floor of the time reached where a step
 * that recorded nothing moved it.  *none: no time at all (nothing saved,
 * nothing committed).  0 or -1 (err). */
static int nvc_reached(svcd_store *s, const nvc_schema *sc, const nvc_tail *tl, svcd_time *out,
                       int *none, char *err, size_t errlen)
{
    const size_t n = svcd_store_nsegs(s);
    svcd_time best;
    int have = 0;
    memset(&best, 0, sizeof best);
    if (n) {
        const void *kf = NULL;
        size_t kflen = 0;
        svcd_view *v;
        if (svcd_store_map(s, n - 1, NULL, NULL, &kf, &kflen, &v, err, errlen)) return -1;
        const int bad = nvc_kf_form(sc, kflen) < 0 || nvc_kf_time(sc, (const uint8_t *)kf, &best);
        svcd_view_release(v);
        if (bad) return nvc_fail(err, errlen, "a keyframe has the wrong size or no time%s", NULL);
        have = 1;
    }
    for (size_t i = 0; i < tl->n; ++i) {
        const svcd_unsaved *u = &tl->u[i];
        if (u->committed) {
            nvc_last_time l;
            nvc_replay r;
            svcd_time base;
            const svcd_time *bp;
            memset(&l, 0, sizeof l);
            memset(&r, 0, sizeof r);
            r.sc = sc;
            r.user = &l;
            r.on_time = nvc_lt_time;
            r.on_end = nvc_lt_end;
            r.state = (uint8_t *)calloc(sc->state_bytes + 1, 1);
            if (!r.state) return nvc_fail(err, errlen, "out of memory%s", NULL);
            const int bad = nvc_log_base(sc, u->v, (size_t)u->committed, 1, &base, &bp, err, errlen)
                            || nvc_run(&r, bp, (const uint8_t *)u->log, (size_t)u->committed, err,
                                       errlen);
            free(r.state);
            if (bad) return -1;
            if (l.any && (!have || svcd_time_cmp(&l.t, &best) > 0)) best = l.t;
            have = have || l.any;
        }
        /* (a first segment's t_last is 0 until its first commit: no news) */
        if (u->t_last || have) {
            svcd_time t;
            if (sc->records == 2)
                svcd_time_from_units(&t, u->t_last, 1, sc->unit_exp);
            else
                nvc_time1(sc, u->t_last, &t);
            if (!have || svcd_time_cmp(&t, &best) > 0) best = t;
            have = 1;
        }
    }
    *none = !have;
    *out = best;
    return 0;
}

static unsigned nvc_reached_flags(const nvc_tail *tl, int none)
{
    return (tl->n ? (unsigned)SVCD_NVC_R_OPEN : 0u) | (none ? (unsigned)SVCD_NVC_R_NONE : 0u);
}

static int nvc_reached_of(svcd_store *s, nvc_tail *tl, int look, svcd_time *t, unsigned *flags,
                          char *err, size_t errlen)
{
    nvc_schema sc;
    int none = 0;
    if (nvc_parse(s, &sc, err, errlen)) {
        nvc_tail_free(tl);
        return -1;
    }
    int rc = look && nvc_look_tail(s, tl, err, errlen) ? -1 : 0;
    if (!rc) rc = nvc_reached(s, &sc, tl, t, &none, err, errlen);
    if (!rc && flags) *flags = nvc_reached_flags(tl, none);
    nvc_tail_free(tl);
    free(sc.vars);
    return rc;
}

int svcd_nvc_reached(svcd_store *s, svcd_time *t, unsigned *flags, char *err, size_t errlen)
{
    nvc_tail tl;
    memset(&tl, 0, sizeof tl);
    return nvc_reached_of(s, &tl, 1, t, flags, err, errlen);
}

int svcd_nvc_reached_at(svcd_store *s, const svcd_unsaved *u, size_t n, svcd_time *t,
                        unsigned *flags, char *err, size_t errlen)
{
    nvc_tail tl;
    if (nvc_given_tail(s, &tl, u, n, err, errlen)) return -1;
    return nvc_reached_of(s, &tl, 0, t, flags, err, errlen);
}

int svcd_nvc_xreplay_live(svcd_store *s, const uint8_t *want, size_t nwant, const svcd_nvc_sink *k,
                          svcd_time *reached, unsigned *flags, char *err, size_t errlen)
{
    nvc_tail tl;
    int rc = nvc_look_tail(s, &tl, err, errlen) ? -1 : 0;
    if (!rc && (reached || flags)) {
        nvc_schema sc;
        svcd_time t;
        int none = 0;
        rc = nvc_parse(s, &sc, err, errlen) ? -1 : 0;
        if (!rc) {
            rc = nvc_reached(s, &sc, &tl, &t, &none, err, errlen);
            free(sc.vars);
        }
        if (!rc && reached) *reached = t;
        if (!rc && flags) *flags = nvc_reached_flags(&tl, none);
    }
    /* (the look listed the store: its segments are the ones before the
     * look's) */
    if (!rc)
        rc = nvc_replay_range(s, 0, svcd_store_nsegs(s), 0, &tl, want, nwant, k, NULL, NULL, err,
                              errlen);
    nvc_tail_free(&tl);
    return rc;
}

/* tl (NULL: the saved segments only): also what is not saved yet -- the
 * logs of the segments being saved and the bytes committed in the open
 * one (*open_seq the number of the last of them, *open_len the bytes
 * read of it); returns 1 if there is any */
static int nvc_count(svcd_store *s, svcd_nvc_counts *out, const nvc_tail *tl, uint64_t *open_seq,
                     uint64_t *open_len, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    memset(out, 0, sizeof *out);

    nvc_count_ctx c;
    memset(&c, 0, sizeof c);
    nvc_replay r;
    memset(&r, 0, sizeof r);
    const size_t ntail = tl ? tl->n : 0;
    r.sc = &sc;
    r.user = &c;
    r.on_time = nvc_c_time;
    r.state = (uint8_t *)calloc(sc.state_bytes + 1, 1);
    int rc = -1;
    if (!r.state) {
        nvc_fail(err, errlen, "out of memory%s", NULL);
        goto done;
    }
    for (size_t i = 0; i < svcd_store_nsegs(s); ++i) {
        void *log = NULL;
        size_t loglen = 0;
        const svcd_seg_info *si = svcd_store_seg(s, i);
        svcd_time base;
        svcd_time_set(&base, si->base_lo, si->base_hi, si->time_exp);
        if (svcd_store_load(s, i, &log, &loglen, NULL, NULL, err, errlen)) goto done;
        out->bytes += loglen;
        if (nvc_kf_form(&sc, (size_t)si->kf_raw) == 1) out->kf_bitmaps++;
        int bad = nvc_run(&r, si->time_exp == SVCD_EXP_NONE ? NULL : &base, (const uint8_t *)log,
                          loglen, err, errlen);
        free(log);
        if (bad) goto done;
    }
    for (size_t i = 0; i < ntail; ++i) {
        const svcd_unsaved *u = &tl->u[i];
        svcd_time base;
        const svcd_time *bp;
        if (nvc_log_base(&sc, u->v, (size_t)u->committed, 1, &base, &bp, err, errlen)
            || nvc_run(&r, bp, (const uint8_t *)u->log, (size_t)u->committed, err, errlen))
            goto done;
        out->bytes += u->committed;
        if (open_seq) *open_seq = u->seq;
        if (open_len) *open_len = u->committed;
    }
    out->vars = sc.nvars;
    out->values = r.values;
    out->deltas = r.deltas;
    out->offs = r.offs;
    out->steps = c.steps;
    out->records = sc.records;
    for (uint32_t i = 0; i < sc.nvars; ++i)
        if (sc.vars[i].v.fmt == SVCD_NVC_F_ANALOG) {
            out->reals++;
            if (sc.vars[i].aflags & SVCD_NVC_AF_LOWPREC) out->lowprec++;
        }
    out->events = r.events;
    out->slopes = r.slopes;
    out->level32 = r.level32;
    out->slope32 = r.slope32;
    out->past = r.past;
    rc = ntail ? 1 : 0;

done:
    free(r.state);
    free(sc.vars);
    return rc;
}

int svcd_nvc_count(svcd_store *s, svcd_nvc_counts *out, char *err, size_t errlen)
{
    return nvc_count(s, out, NULL, NULL, NULL, err, errlen);
}

int svcd_nvc_count_live(svcd_store *s, svcd_nvc_counts *out, uint64_t *open_seq,
                        uint64_t *open_len, char *err, size_t errlen)
{
    nvc_tail tl;
    /* (before the saved ones are counted: the look lists them again if
     * the writer has saved some since) */
    if (nvc_look_tail(s, &tl, err, errlen)) {
        nvc_tail_free(&tl);
        return -1;
    }
    const int rc = nvc_count(s, out, &tl, open_seq, open_len, err, errlen);
    nvc_tail_free(&tl);
    return rc;
}

int svcd_nvc_count_at(svcd_store *s, const svcd_unsaved *u, size_t n, svcd_nvc_counts *out,
                      char *err, size_t errlen)
{
    nvc_tail tl;
    if (nvc_given_tail(s, &tl, u, n, err, errlen)) return -1;
    return nvc_count(s, out, &tl, NULL, NULL, err, errlen);
}

/*----------------------------------------------------------------------
 * The time a segment ended at, the reals in force at a time
 */
int svcd_nvc_seg_end(svcd_store *s, size_t seg, svcd_time *t, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    int rc = -1;
    const void *kf = NULL;
    size_t kflen = 0;
    svcd_view *v;
    if (seg >= svcd_store_nsegs(s))
        nvc_fail(err, errlen, "no such segment%s", NULL);
    else if (svcd_store_map(s, seg, NULL, NULL, &kf, &kflen, &v, err, errlen) == 0) {
        if (nvc_kf_form(&sc, kflen) < 0 || nvc_kf_time(&sc, (const uint8_t *)kf, t))
            nvc_fail(err, errlen, "a keyframe has the wrong size or no time%s", NULL);
        else
            rc = 0;
        svcd_view_release(v);
    }
    free(sc.vars);
    return rc;
}

typedef struct nvc_at_ctx {
    const svcd_time *t;
    int stepped; /* a step at or before t was seen */
} nvc_at_ctx;

static int nvc_at_time(nvc_replay *r, const svcd_time *t, uint32_t delta)
{
    nvc_at_ctx *c = (nvc_at_ctx *)r->user;
    (void)delta;
    if (svcd_time_cmp(t, c->t) > 0)
        r->stop = 1;
    else
        c->stepped = 1;
    return 0;
}

static int nvc_at_end(nvc_replay *r, const svcd_time *t)
{
    nvc_at_ctx *c = (nvc_at_ctx *)r->user;
    if (svcd_time_cmp(t, c->t) > 0) r->stop = 1;
    return 0;
}

typedef struct nvc_at_var {
    uint32_t handle, var;
} nvc_at_var;

static int nvc_at_by_handle(const void *a, const void *b)
{
    const nvc_at_var *x = (const nvc_at_var *)a, *y = (const nvc_at_var *)b;
    return x->handle < y->handle ? -1 : x->handle > y->handle;
}

int svcd_nvc_reals_at(svcd_store *s, const svcd_time *t, const uint8_t *want, size_t nwant,
                      void (*event)(void *user, const svcd_nvc_event *ev), void *user, char *err,
                      size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    int rc = -1;
    nvc_at_ctx c;
    nvc_replay r;
    nvc_at_var *order = NULL;
    size_t norder = 0;
    nvc_tail tl;
    memset(&r, 0, sizeof r);
    memset(&tl, 0, sizeof tl);
    c.t = t;
    c.stepped = 0;
    if (sc.records != 2) {
        nvc_fail(err, errlen, "reals_at: this store has r1 records%s", NULL);
        goto done;
    }
    /* A run still going: what is not saved yet -- the segments being
     * saved, and what is committed in the open one -- counts as the saved
     * segments do, and a time the run has not reached has no value yet */
    if (nvc_look_tail(s, &tl, err, errlen)) goto done;
    if (tl.n) {
        svcd_time reached;
        int none = 0;
        if (nvc_reached(s, &sc, &tl, &reached, &none, err, errlen)) goto done;
        if (none) {
            nvc_fail(err, errlen,
                     "reals_at: nothing is recorded yet (the run is at its start)%s", NULL);
            goto done;
        }
        if (svcd_time_cmp(t, &reached) > 0) {
            char at[64], got[64];
            svcd_time_format_exact(t, at, sizeof at);
            svcd_time_format_exact(&reached, got, sizeof got);
            if (err && errlen)
                snprintf(err, errlen,
                         "reals_at: %s is after the time the run has reached (%s): not known yet",
                         at, got);
            goto done;
        }
    }

    /* The segment holding t: the last one whose base is not after it --
     * an unsaved one that has bytes (segment n + j), else a saved one */
    {
        const size_t n = svcd_store_nsegs(s);
        size_t seg = SIZE_MAX; /* none */
        for (size_t j = tl.n; seg == SIZE_MAX && j > 0; --j) {
            svcd_time base;
            if (!tl.u[j - 1].committed) continue;
            if (svcd_view_base(tl.u[j - 1].v, &base)) {
                nvc_fail(err, errlen, "replay: the open segment has no time base%s", NULL);
                goto done;
            }
            if (svcd_time_cmp(&base, t) <= 0) seg = n + j - 1;
        }
        for (size_t i = n; seg == SIZE_MAX && i > 0; --i) {
            const svcd_seg_info *si = svcd_store_seg(s, i - 1);
            svcd_time base;
            if (si->time_exp == SVCD_EXP_NONE) {
                nvc_fail(err, errlen, "replay: a segment has no time base%s", NULL);
                goto done;
            }
            svcd_time_set(&base, si->base_lo, si->base_hi, si->time_exp);
            if (svcd_time_cmp(&base, t) <= 0) seg = i - 1;
        }
        if (seg == SIZE_MAX) { /* before the first base (or no segment) */
            rc = 0;
            goto done;
        }

        r.sc = &sc;
        r.user = &c;
        r.on_time = nvc_at_time;
        r.on_end = nvc_at_end;
        r.state = (uint8_t *)calloc(sc.state_bytes + 1, 1);
        r.off = (uint8_t *)calloc(sc.nvars + 1, 1);
        order = (nvc_at_var *)calloc(sc.nvars + 1, sizeof *order);
        if (!r.state || !r.off || !order) {
            nvc_fail(err, errlen, "out of memory%s", NULL);
            goto done;
        }
        /* The events as they were recorded, from the keyframe before:
         * the one of the segment before, or -- while that one is still
         * being saved and its keyframe is not to be had -- of the last
         * saved segment, and from there the whole logs of the segments
         * being saved */
        const size_t from = seg < n ? seg : n;
        if (from > 0) {
            const void *kf = NULL;
            size_t kflen = 0;
            svcd_view *v;
            if (svcd_store_map(s, from - 1, NULL, NULL, &kf, &kflen, &v, err, errlen)) goto done;
            const int form = nvc_kf_form(&sc, kflen);
            if (form < 0) {
                svcd_view_release(v);
                nvc_fail(err, errlen, "replay: a keyframe has the wrong size%s", NULL);
                goto done;
            }
            memcpy(r.state, (const uint8_t *)kf + sc.kf_head, sc.state_bytes);
            for (uint32_t i = 0; i < sc.nvars; ++i)
                r.off[i] = (uint8_t)nvc_kf_off(&sc, (const uint8_t *)kf, form, i);
            svcd_view_release(v);
            c.stepped = 1;
        }
        if (seg < n) {
            const void *log = NULL;
            size_t loglen = 0;
            svcd_view *v;
            if (svcd_store_map(s, seg, &log, &loglen, NULL, NULL, &v, err, errlen)) goto done;
            svcd_time base;
            const svcd_time *bp;
            int bad = nvc_log_base(&sc, v, loglen, 0, &base, &bp, err, errlen);
            if (!bad) bad = nvc_run(&r, bp, (const uint8_t *)log, loglen, err, errlen);
            svcd_view_release(v);
            if (bad) goto done;
        } else {
            /* (the unsaved logs, to the bytes of the look; a step after
             * t ends it) */
            for (size_t j = 0; j <= seg - n && !r.stop; ++j) {
                const svcd_unsaved *u = &tl.u[j];
                svcd_time base;
                const svcd_time *bp;
                if (nvc_log_base(&sc, u->v, (size_t)u->committed, 1, &base, &bp, err, errlen)
                    || nvc_run(&r, bp, (const uint8_t *)u->log, (size_t)u->committed, err, errlen))
                    goto done;
            }
        }
    }
    if (c.stepped) {
        for (uint32_t i = 0; i < sc.nvars; ++i) {
            const nvc_var *v = &sc.vars[i];
            const uint32_t h = nvc_handle(v, 0);
            if (!nvc_is_real(&v->v) || (want && !(h < nwant && want[h]))) continue;
            order[norder].handle = h;
            order[norder++].var = i;
        }
        qsort(order, norder, sizeof *order, nvc_at_by_handle);
        nvc_sink k;
        memset(&k, 0, sizeof k);
        k.event = event;
        k.reals_as_events = 1;
        k.user = user;
        for (size_t j = 0; j < norder; ++j) {
            const uint32_t i = order[j].var;
            if (r.off[i])
                nvc_format_unknown(&k, &sc.vars[i], i);
            else
                nvc_format(&k, &sc.vars[i], i, r.state + sc.vars[i].off, NULL);
        }
    }
    rc = 0;

done:
    nvc_tail_free(&tl);
    free(order);
    free(r.state);
    free(r.off);
    free(sc.vars);
    return rc;
}

/*----------------------------------------------------------------------
 * Variables of handles, and names
 */
int svcd_nvc_var_of_handles(svcd_store *s, uint32_t *out, size_t n, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    for (size_t h = 0; h < n; ++h) out[h] = UINT32_MAX;
    for (uint32_t i = 0; i < sc.nvars; ++i)
        for (uint32_t h = 0; h < sc.vars[i].v.count; ++h) {
            const uint32_t hd = nvc_handle(&sc.vars[i], h);
            if (hd < n) out[hd] = i;
        }
    free(sc.vars);
    return 0;
}

int svcd_nvc_real_handles(svcd_store *s, uint8_t *out, size_t n, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    memset(out, 0, n);
    for (uint32_t i = 0; i < sc.nvars; ++i) {
        const uint32_t h = nvc_handle(&sc.vars[i], 0);
        if (nvc_is_real(&sc.vars[i].v) && h < n) out[h] = 1;
    }
    free(sc.vars);
    return 0;
}

int svcd_nvc_schema_info(svcd_store *s, uint32_t *records,
                         void (*var)(void *user, uint32_t var, uint32_t fmt, uint32_t aflags,
                                     const char *unit, size_t unit_len),
                         void *user, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    if (records) *records = sc.records;
    if (var)
        for (uint32_t i = 0; i < sc.nvars; ++i)
            var(user, i, sc.vars[i].v.fmt, sc.vars[i].aflags, sc.vars[i].unit,
                sc.vars[i].unit_len);
    free(sc.vars);
    return 0;
}

/* The handle of a VCD identifier: the inverse of nvc_vcd_id; 0 if bad */
static uint32_t nvc_id_handle(const char *id, size_t n)
{
    uint64_t h = 0;
    if (!n || n > 5) return 0;
    for (size_t i = n; i > 0; --i) {
        const unsigned c = (unsigned char)id[i - 1];
        if (c < '!' || c > '~') return 0;
        h = h * 94 + (c - '!') + 1;
    }
    return h > UINT32_MAX ? 0 : (uint32_t)h;
}

int svcd_nvc_names(svcd_store *s,
                   void (*fn)(void *user, const char *path, uint32_t var, uint32_t handle),
                   void *user, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    uint32_t maxh = 0;
    for (uint32_t i = 0; i < sc.nvars; ++i)
        for (uint32_t h = 0; h < sc.vars[i].v.count; ++h)
            if (nvc_handle(&sc.vars[i], h) > maxh) maxh = nvc_handle(&sc.vars[i], h);
    uint32_t *var_of = (uint32_t *)malloc(((size_t)maxh + 1) * sizeof *var_of);
    size_t cap = 256, len = 0;
    size_t *depth = NULL; /* path length at each open scope */
    size_t ndepth = 0, capdepth = 0;
    char *path = (char *)malloc(cap);
    int rc = -1;
    if (!var_of || !path) {
        nvc_fail(err, errlen, "out of memory%s", NULL);
        goto done;
    }
    for (size_t h = 0; h <= maxh; ++h) var_of[h] = UINT32_MAX;
    for (uint32_t i = 0; i < sc.nvars; ++i)
        for (uint32_t h = 0; h < sc.vars[i].v.count; ++h) var_of[nvc_handle(&sc.vars[i], h)] = i;

    {
        const char *p = sc.header, *end = sc.header + sc.header_len, *w;
        size_t n;
        while ((n = nvc_word(&p, end, &w))) {
            const char *f[4];
            size_t fn_[4];
            int nf = 0;
            if (nvc_is(w, n, "$enddefinitions")) break;
            if (nvc_is(w, n, "$upscope")) {
                if (ndepth) len = depth[--ndepth];
            } else if (nvc_is(w, n, "$scope") || nvc_is(w, n, "$var")) {
                const int is_var = w[1] == 'v';
                const int want = is_var ? 4 : 2; /* var: type size id name; scope: type name */
                while ((n = nvc_word(&p, end, &w)) && !nvc_is(w, n, "$end"))
                    if (nf < want) {
                        f[nf] = w;
                        fn_[nf++] = n;
                    }
                if (nf < want) continue;
                const char *name = f[want - 1];
                const size_t nl = fn_[want - 1];
                if (len + nl + 2 > cap) {
                    while (len + nl + 2 > cap) cap *= 2;
                    char *np = (char *)realloc(path, cap);
                    if (!np) {
                        nvc_fail(err, errlen, "out of memory%s", NULL);
                        goto done;
                    }
                    path = np;
                }
                const size_t at = len;
                if (len) path[len++] = '.';
                memcpy(path + len, name, nl);
                len += nl;
                path[len] = 0;
                if (is_var) {
                    const uint32_t hd = nvc_id_handle(f[2], fn_[2]);
                    if (hd && hd <= maxh && var_of[hd] != UINT32_MAX) fn(user, path, var_of[hd], hd);
                    len = at;
                } else {
                    if (ndepth == capdepth) {
                        capdepth = capdepth ? 2 * capdepth : 16;
                        size_t *nd = (size_t *)realloc(depth, capdepth * sizeof *nd);
                        if (!nd) {
                            nvc_fail(err, errlen, "out of memory%s", NULL);
                            goto done;
                        }
                        depth = nd;
                    }
                    depth[ndepth++] = at;
                }
                continue;
            }
            /* any other $keyword ... $end */
            if (n && w[0] == '$' && !nvc_is(w, n, "$end"))
                while ((n = nvc_word(&p, end, &w)) && !nvc_is(w, n, "$end")) {}
        }
    }
    rc = 0;

done:
    free(var_of);
    free(path);
    free(depth);
    free(sc.vars);
    return rc;
}

/*----------------------------------------------------------------------
 * Lossless text (svcd export-events)
 */
typedef struct nvc_xe_name {
    char *path;
    uint32_t var, handle;
    size_t seq;
} nvc_xe_name;

typedef struct nvc_xe {
    FILE *f;
    nvc_xe_name *names;
    size_t nnames, capnames;
    int oom;
} nvc_xe;

/* A 128-bit count in decimal (svcd_time_format_exact picks a unit; this
 * is the count as it is) */
static const char *nvc_xe_count(const svcd_time *t, char *buf, size_t n)
{
    /* base 10^18 limbs: hi * 2^64 + lo */
    const uint64_t B = UINT64_C(1000000000000000000);
    uint64_t limb[3] = {0, 0, 0};
    for (int bit = 127; bit >= 0; --bit) {
        const uint64_t in = bit >= 64 ? (t->hi >> (bit - 64)) & 1 : (t->lo >> bit) & 1;
        uint64_t carry = in;
        for (int i = 0; i < 3; ++i) {
            const uint64_t x = limb[i] * 2 + carry;
            carry = x >= B;
            limb[i] = carry ? x - B : x;
        }
    }
    if (limb[2])
        snprintf(buf, n, "%" PRIu64 "%018" PRIu64 "%018" PRIu64, limb[2], limb[1], limb[0]);
    else if (limb[1])
        snprintf(buf, n, "%" PRIu64 "%018" PRIu64, limb[1], limb[0]);
    else
        snprintf(buf, n, "%" PRIu64, limb[0]);
    return buf;
}

/* %.17g, with one spelling for every NaN (its bits are in the hex) */
static const char *nvc_xe_g17(uint64_t bits, char *buf, size_t n)
{
    double d;
    memcpy(&d, &bits, 8);
    if ((bits & UINT64_C(0x7fffffffffffffff)) > UINT64_C(0x7ff0000000000000))
        snprintf(buf, n, "nan");
    else
        snprintf(buf, n, "%.17g", d);
    return buf;
}

/* Bytes outside 0x21..0x7e and the backslash as \ooo */
static void nvc_xe_text(FILE *f, const char *p, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        const unsigned c = (unsigned char)p[i];
        if (c < 0x21 || c > 0x7e || c == '\\')
            fprintf(f, "\\%c%c%c", '0' + c / 64, '0' + (c & 63) / 8, '0' + (c & 7));
        else
            fputc((int)c, f);
    }
}

static void nvc_xe_time(void *user, const svcd_time *t, int kind)
{
    nvc_xe *x = (nvc_xe *)user;
    svcd_time c = *t;
    char num[64];
    svcd_time_canon(&c);
    fprintf(x->f, "T %s %d %c\n", nvc_xe_count(&c, num, sizeof num), (int)c.exp,
            kind == SVCD_NVC_FIRST ? 'F' : kind == SVCD_NVC_END ? 'E' : 'S');
}

static void nvc_xe_value(void *user, uint32_t handle, const char *tok, size_t len)
{
    nvc_xe *x = (nvc_xe *)user;
    fprintf(x->f, "V %u ", handle);
    nvc_xe_text(x->f, tok, len);
    fputc('\n', x->f);
}

static void nvc_xe_event(void *user, const svcd_nvc_event *ev)
{
    nvc_xe *x = (nvc_xe *)user;
    uint64_t lb, sb;
    char a[40], b[40], num[64];
    memcpy(&lb, &ev->level, 8);
    memcpy(&sb, &ev->slope, 8);
    if (ev->flags & SVCD_NVC_EV_UNRECORDED)
        fprintf(x->f, "U %u\n", ev->handle);
    else if (ev->flags & SVCD_NVC_EV_SLOPE) {
        svcd_time c = ev->t_event;
        svcd_time_canon(&c);
        fprintf(x->f, "S %u %016" PRIx64 " %016" PRIx64 " %s %d # %s %s\n", ev->handle, lb, sb,
                nvc_xe_count(&c, num, sizeof num), (int)c.exp, nvc_xe_g17(lb, a, sizeof a),
                nvc_xe_g17(sb, b, sizeof b));
    } else
        fprintf(x->f, "L %u %016" PRIx64 " # %s\n", ev->handle, lb, nvc_xe_g17(lb, a, sizeof a));
}

static void nvc_xe_name_cb(void *user, const char *path, uint32_t var, uint32_t handle)
{
    nvc_xe *x = (nvc_xe *)user;
    if (x->nnames == x->capnames) {
        const size_t cap = x->capnames ? 2 * x->capnames : 64;
        nvc_xe_name *p = (nvc_xe_name *)realloc(x->names, cap * sizeof *p);
        if (!p) {
            x->oom = 1;
            return;
        }
        x->names = p;
        x->capnames = cap;
    }
    nvc_xe_name *e = &x->names[x->nnames];
    const size_t n = strlen(path);
    if (!(e->path = (char *)malloc(n + 1))) {
        x->oom = 1;
        return;
    }
    memcpy(e->path, path, n + 1);
    e->var = var;
    e->handle = handle;
    e->seq = x->nnames++;
}

static int nvc_xe_by_handle(const void *a, const void *b)
{
    const nvc_xe_name *x = (const nvc_xe_name *)a, *y = (const nvc_xe_name *)b;
    if (x->handle != y->handle) return x->handle < y->handle ? -1 : 1;
    return x->seq < y->seq ? -1 : x->seq > y->seq;
}

int svcd_nvc_export_events(svcd_store *s, FILE *f, unsigned flags, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    int rc = -1;
    nvc_xe x;
    uint8_t *want = NULL;
    size_t nwant = 0;
    memset(&x, 0, sizeof x);
    x.f = f;
    if (svcd_nvc_names(s, nvc_xe_name_cb, &x, err, errlen)) goto done;
    if (x.oom) {
        nvc_fail(err, errlen, "out of memory%s", NULL);
        goto done;
    }
    qsort(x.names, x.nnames, sizeof *x.names, nvc_xe_by_handle);

    fputs("svcd-events 1\n", f);
    {
        uint32_t mul;
        int32_t exp;
        if (svcd_store_unit(s, &mul, &exp) == 0)
            fprintf(f, "unit %ue%d\n", mul, (int)exp);
        else
            fputs("unit -\n", f);
    }
    for (size_t i = 0; i < x.nnames; ++i) {
        const nvc_xe_name *e = &x.names[i];
        const nvc_var *v = &sc.vars[e->var];
        /* (of a real_vector only the first element is a real here) */
        const int real = nvc_is_real(&v->v) && e->handle == nvc_handle(v, 0);
        if ((flags & SVCD_NVC_XE_REALS) && !real) continue;
        fprintf(f, "var %u %s %u ", e->handle, real ? "real" : "other", v->aflags);
        if (v->unit_len && !(v->unit_len == 1 && v->unit[0] == '-'))
            nvc_xe_text(f, v->unit, v->unit_len);
        else if (v->unit_len)
            fputs("\\055", f);
        else
            fputc('-', f);
        fputc(' ', f);
        nvc_xe_text(f, e->path, strlen(e->path));
        fputc('\n', f);
    }
    if (flags & SVCD_NVC_XE_REALS) {
        /* only the handles of real variables */
        uint32_t maxh = 0;
        for (uint32_t i = 0; i < sc.nvars; ++i)
            if (nvc_is_real(&sc.vars[i].v) && nvc_handle(&sc.vars[i], 0) > maxh)
                maxh = nvc_handle(&sc.vars[i], 0);
        nwant = (size_t)maxh + 1;
        if (!(want = (uint8_t *)calloc(nwant, 1))) {
            nvc_fail(err, errlen, "out of memory%s", NULL);
            goto done;
        }
        for (uint32_t i = 0; i < sc.nvars; ++i)
            if (nvc_is_real(&sc.vars[i].v)) want[nvc_handle(&sc.vars[i], 0)] = 1;
    }

    {
        svcd_nvc_sink k;
        k.time = nvc_xe_time;
        k.value = (flags & SVCD_NVC_XE_REALS) ? NULL : nvc_xe_value;
        k.event = nvc_xe_event;
        k.user = &x;
        const size_t n = svcd_store_nsegs(s);
        if (flags & SVCD_NVC_XE_PARTS) {
            for (size_t i = 0; i < n; ++i)
                if (svcd_nvc_xreplay_segments(s, i, 1, want, nwant, &k, err, errlen)) goto done;
        } else if (svcd_nvc_xreplay_segments(s, 0, n, want, nwant, &k, err, errlen))
            goto done;
        /* A run still going: the bytes committed in the segment after */
        uint64_t seq = 0, committed = 0;
        int moved = 0;
        if (!svcd_store_tail(s, &seq, &committed) && seq == n && committed > 0
            && nvc_replay_range(s, n, 0, (size_t)committed, NULL, want, nwant, &k, NULL, &moved,
                                err, errlen)) {
            /* The writer can have moved on between the two looks (sealed
             * that segment, or ended): nothing was passed then.  If the
             * segment is saved by now it is read to the same length; if
             * not, the text ends with the segments that were saved.
             * (Told by the replay's own word, not by the text of err,
             * which the caller may not have given, or given short.) */
            if (!moved) goto done;
            if (svcd_store_rescan(s) >= 0 && svcd_store_nsegs(s) > n
                && svcd_nvc_xreplay_tail(s, n, (size_t)committed, want, nwant, &k, err, errlen))
                goto done;
            if (err && errlen) err[0] = 0;
        }
    }
    rc = ferror(f) ? nvc_fail(err, errlen, "export-events: cannot write%s", NULL) : 0;

done:
    for (size_t i = 0; i < x.nnames; ++i) free(x.names[i].path);
    free(x.names);
    free(want);
    free(sc.vars);
    return rc;
}
