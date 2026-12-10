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
} nvc_var;

typedef struct nvc_schema {
    const char *header;
    size_t header_len;
    nvc_var *vars;
    uint32_t nvars;
    size_t state_bytes;
} nvc_schema;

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
        }
        p += n;
    }
    if (!sc->header || !vars || vars_len < 4) return nvc_fail(err, errlen, "schema: no header or variables%s", NULL);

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

/* fst_fmt_*: the variable's FST values from its raw bytes */
static void nvc_format(nvc_sink *k, const nvc_var *var, uint32_t vi, const uint8_t *raw)
{
    const svcd_nvc_var *v = &var->v;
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

/* Replay: walk the records of one log.  on_time(t, delta), on_value(i). */
typedef struct nvc_replay {
    const nvc_schema *sc;
    uint8_t *state;
    void *user;
    int (*on_time)(struct nvc_replay *r, uint64_t t, uint32_t delta);
    int (*on_value)(struct nvc_replay *r, uint32_t i);
    int (*on_end)(struct nvc_replay *r, uint64_t t);
    uint64_t now;
    uint64_t values, deltas;
} nvc_replay;

static int nvc_run(nvc_replay *r, const uint8_t *p, size_t len, char *err, size_t errlen)
{
    const uint8_t *end = p + len;
    while (p < end) {
        if (end - p < 4) return nvc_fail(err, errlen, "log: truncated record%s", NULL);
        uint32_t tag;
        memcpy(&tag, p, 4);
        p += 4;
        if (tag == SVCD_NVC_M_TIME) {
            if (end - p < 12) return nvc_fail(err, errlen, "log: truncated time%s", NULL);
            uint64_t t;
            uint32_t d;
            memcpy(&t, p, 8);
            memcpy(&d, p + 8, 4);
            p += 12;
            r->deltas++;
            if (r->on_time && r->on_time(r, t, d)) return -1;
            r->now = t;
        } else if (tag == SVCD_NVC_M_END) {
            if (end - p < 8) return nvc_fail(err, errlen, "log: truncated end%s", NULL);
            uint64_t t;
            memcpy(&t, p, 8);
            p += 8;
            if (r->on_end && r->on_end(r, t)) return -1;
            r->now = t;
        } else if (tag < r->sc->nvars) {
            const nvc_var *v = &r->sc->vars[tag];
            if ((size_t)(end - p) < v->v.vsize) return nvc_fail(err, errlen, "log: truncated value%s", NULL);
            memcpy(r->state + v->off, p, v->v.vsize);
            p += v->v.vsize;
            r->values++;
            if (r->on_value && r->on_value(r, tag)) return -1;
        } else
            return nvc_fail(err, errlen, "log: bad record tag%s", NULL);
    }
    return 0;
}

/*----------------------------------------------------------------------
 * Replay with formatting, and VCD export on it
 */
typedef struct nvc_play {
    const nvc_schema *sc;
    nvc_sink sink;
    uint8_t *out;      /* values last formatted */
    uint8_t *want;     /* per variable */
    uint32_t *changed; /* variables changed in this time step, in order */
    uint8_t *mark;
    uint32_t nchanged;
    int started;       /* the first time step was passed on */
    int have_step;     /* records seen for the current time step */
    uint64_t step;     /* its time */
    uint64_t passed;   /* last time passed on */
    svcd_nvc_time_fn time;
} nvc_play;

static void nvc_flush_step(nvc_replay *r)
{
    nvc_play *x = (nvc_play *)r->user;
    const nvc_schema *sc = r->sc;
    nvc_sink *k = &x->sink;
    if (!x->have_step) return;

    if (x->time) x->time(k->user, x->step, x->started ? SVCD_NVC_STEP : SVCD_NVC_FIRST);
    x->passed = x->step;
    if (!x->started) {
        /* The values at the end of the first step, every variable */
        k->all = 1;
        for (uint32_t i = 0; i < sc->nvars; ++i)
            if (x->want[i]) nvc_format(k, &sc->vars[i], i, r->state + sc->vars[i].off);
        k->all = 0;
        memcpy(x->out, r->state, sc->state_bytes);
        x->started = 1;
    } else {
        for (uint32_t c = 0; c < x->nchanged; ++c) {
            const uint32_t vi = x->changed[c];
            const nvc_var *v = &sc->vars[vi];
            if (!memcmp(x->out + v->off, r->state + v->off, v->v.vsize)) continue;
            nvc_format(k, v, vi, r->state + v->off);
            memcpy(x->out + v->off, r->state + v->off, v->v.vsize);
        }
    }
    for (uint32_t c = 0; c < x->nchanged; ++c) x->mark[x->changed[c]] = 0;
    x->nchanged = 0;
    x->have_step = 0;
}

static int nvc_x_time(nvc_replay *r, uint64_t t, uint32_t delta)
{
    nvc_play *x = (nvc_play *)r->user;
    (void)delta;
    if (x->have_step && t != x->step) nvc_flush_step(r);
    x->step = t;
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

static int nvc_x_end(nvc_replay *r, uint64_t t)
{
    nvc_play *x = (nvc_play *)r->user;
    nvc_flush_step(r);
    /* As fst_close: the time the simulation ended */
    if (x->time && (!x->started || x->passed != t)) x->time(x->sink.user, t, SVCD_NVC_END);
    x->passed = t;
    return 0;
}

int svcd_nvc_replay(svcd_store *s, const uint8_t *want, size_t nwant, svcd_nvc_time_fn time,
                    svcd_nvc_value_fn value, void *user, char *err, size_t errlen)
{
    return svcd_nvc_replay_segments(s, 0, svcd_store_nsegs(s), want, nwant, time, value, user, err,
                                    errlen);
}

/* The log of the segment after the last saved one, to len bytes */
static int nvc_map_tail(svcd_store *s, size_t seg, size_t len, const void **log, svcd_view **v,
                        char *err, size_t errlen)
{
    size_t loglen = 0;
    if (seg < svcd_store_nsegs(s)) {
        if (svcd_store_map(s, seg, log, &loglen, NULL, NULL, v, err, errlen)) return -1;
    } else {
        uint64_t seq;
        const volatile uint64_t *committed;
        const volatile uint32_t *state;
        if (svcd_store_map_open(s, &seq, log, &loglen, &committed, &state, v))
            return nvc_fail(err, errlen, "replay: the open segment is gone%s", NULL);
        if (seq != seg || __atomic_load_n((const uint64_t *)committed, __ATOMIC_ACQUIRE) < len) {
            svcd_view_release(*v);
            return nvc_fail(err, errlen, "replay: the open segment is not the one asked for%s", NULL);
        }
    }
    if (loglen < len) {
        svcd_view_release(*v);
        return nvc_fail(err, errlen, "replay: the open segment is shorter than asked for%s", NULL);
    }
    return 0;
}

static int nvc_replay_range(svcd_store *s, size_t first, size_t count, size_t tail_len,
                            const uint8_t *want, size_t nwant, svcd_nvc_time_fn time,
                            svcd_nvc_value_fn value, void *user, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    const size_t nsegs = svcd_store_nsegs(s);
    if (first > nsegs || count > nsegs - first) {
        free(sc.vars);
        return nvc_fail(err, errlen, "replay: no such segments%s", NULL);
    }

    int rc = -1;
    nvc_play x;
    memset(&x, 0, sizeof x);
    nvc_replay r;
    memset(&r, 0, sizeof r);

    r.sc = &sc;
    x.sc = &sc;
    x.time = time;
    x.sink.value = value;
    x.sink.user = user;
    r.state = (uint8_t *)calloc(sc.state_bytes + 1, 1);
    x.out = (uint8_t *)calloc(sc.state_bytes + 1, 1);
    x.want = (uint8_t *)calloc(sc.nvars + 1, 1);
    x.changed = (uint32_t *)calloc(sc.nvars + 1, 4);
    x.mark = (uint8_t *)calloc(sc.nvars + 1, 1);
    x.sink.last = (nvc_tok **)calloc(sc.nvars + 1, sizeof(nvc_tok *));
    if (!r.state || !x.out || !x.want || !x.changed || !x.mark || !x.sink.last) {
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
    r.on_end = nvc_x_end;

    if (first > 0) {
        /* Start from the state at the end of the segment before: its
         * keyframe.  The last values passed on are those, so a value is
         * passed on where it changes from them, as in a whole replay. */
        const void *kf = NULL;
        size_t kflen = 0;
        svcd_view *v;
        if (svcd_store_map(s, first - 1, NULL, NULL, &kf, &kflen, &v, err, errlen)) goto done;
        if (kflen != 8 + sc.state_bytes) {
            svcd_view_release(v);
            nvc_fail(err, errlen, "replay: a keyframe has the wrong size%s", NULL);
            goto done;
        }
        memcpy(&r.now, kf, 8);
        memcpy(r.state, (const uint8_t *)kf + 8, sc.state_bytes);
        svcd_view_release(v);
        memcpy(x.out, r.state, sc.state_bytes);
        x.sink.value = NULL;
        x.sink.all = 1;
        for (uint32_t i = 0; i < sc.nvars; ++i)
            if (x.want[i]) nvc_format(&x.sink, &sc.vars[i], i, r.state + sc.vars[i].off);
        x.sink.all = 0;
        x.sink.value = value;
        x.started = 1;
        x.passed = r.now;
    }

    for (size_t i = first; i < first + count; ++i) {
        const void *log = NULL;
        size_t loglen = 0;
        svcd_view *v;
        if (svcd_store_map(s, i, &log, &loglen, NULL, NULL, &v, err, errlen)) goto done;
        int bad = nvc_run(&r, (const uint8_t *)log, loglen, err, errlen);
        svcd_view_release(v);
        if (bad) goto done;
    }
    if (tail_len) {
        const void *log = NULL;
        svcd_view *v;
        if (nvc_map_tail(s, first + count, tail_len, &log, &v, err, errlen)) goto done;
        int bad = nvc_run(&r, (const uint8_t *)log, tail_len, err, errlen);
        svcd_view_release(v);
        if (bad) goto done;
    }
    nvc_flush_step(&r);
    rc = 0;
    if (x.sink.oom) rc = nvc_fail(err, errlen, "out of memory%s", NULL);

done:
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
    free(x.out);
    free(x.want);
    free(x.changed);
    free(x.mark);
    free(sc.vars);
    return rc;
}

int svcd_nvc_replay_segments(svcd_store *s, size_t first, size_t count, const uint8_t *want,
                             size_t nwant, svcd_nvc_time_fn time, svcd_nvc_value_fn value,
                             void *user, char *err, size_t errlen)
{
    return nvc_replay_range(s, first, count, 0, want, nwant, time, value, user, err, errlen);
}

int svcd_nvc_replay_tail(svcd_store *s, size_t seg, size_t len, const uint8_t *want,
                         size_t nwant, svcd_nvc_time_fn time, svcd_nvc_value_fn value,
                         void *user, char *err, size_t errlen)
{
    if (seg > svcd_store_nsegs(s))
        return nvc_fail(err, errlen, "replay: no such segment%s", NULL);
    return nvc_replay_range(s, seg, 0, len, want, nwant, time, value, user, err, errlen);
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
int svcd_nvc_verify(svcd_store *s, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;

    int rc = -1;
    nvc_replay r;
    memset(&r, 0, sizeof r);
    r.sc = &sc;
    r.state = (uint8_t *)calloc(sc.state_bytes + 1, 1);
    if (!r.state) {
        nvc_fail(err, errlen, "out of memory%s", NULL);
        goto done;
    }

    for (size_t i = 0; i < svcd_store_nsegs(s); ++i) {
        void *log = NULL, *kf = NULL;
        size_t loglen = 0, kflen = 0;
        if (svcd_store_load(s, i, &log, &loglen, &kf, &kflen, err, errlen)) goto done;
        int bad = nvc_run(&r, (const uint8_t *)log, loglen, err, errlen);
        free(log);
        if (!bad && kflen != 8 + sc.state_bytes) {
            char what[64];
            snprintf(what, sizeof what, "%zu", i);
            nvc_fail(err, errlen, "segment %s: keyframe has the wrong size", what);
            bad = 1;
        }
        if (!bad) {
            uint64_t t;
            memcpy(&t, kf, 8);
            const svcd_seg_info *si = svcd_store_seg(s, i);
            if (t != si->t_last || r.now > t) {
                char what[64];
                snprintf(what, sizeof what, "%zu", i);
                nvc_fail(err, errlen, "segment %s: keyframe time is not the segment's end", what);
                bad = 1;
            }
        }
        if (!bad && memcmp((const uint8_t *)kf + 8, r.state, sc.state_bytes)) {
            for (uint32_t k = 0; k < sc.nvars; ++k) {
                const nvc_var *v = &sc.vars[k];
                if (memcmp((const uint8_t *)kf + 8 + v->off, r.state + v->off, v->v.vsize)) {
                    char what[64];
                    snprintf(what, sizeof what, "%zu (variable %u)", i, k);
                    nvc_fail(err, errlen, "segment %s: replay does not reach the keyframe", what);
                    break;
                }
            }
            bad = 1;
        }
        free(kf);
        if (bad) goto done;
    }
    rc = 0;

done:
    free(r.state);
    free(sc.vars);
    return rc;
}

typedef struct nvc_count_ctx {
    uint64_t steps;
    int any;
    uint64_t last;
} nvc_count_ctx;

static int nvc_c_time(nvc_replay *r, uint64_t t, uint32_t delta)
{
    nvc_count_ctx *c = (nvc_count_ctx *)r->user;
    (void)delta;
    if (!c->any || t != c->last) c->steps++;
    c->any = 1;
    c->last = t;
    return 0;
}

int svcd_nvc_count(svcd_store *s, svcd_nvc_counts *out, char *err, size_t errlen)
{
    nvc_schema sc;
    if (nvc_parse(s, &sc, err, errlen)) return -1;
    memset(out, 0, sizeof *out);

    nvc_count_ctx c;
    memset(&c, 0, sizeof c);
    nvc_replay r;
    memset(&r, 0, sizeof r);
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
        if (svcd_store_load(s, i, &log, &loglen, NULL, NULL, err, errlen)) goto done;
        out->bytes += loglen;
        int bad = nvc_run(&r, (const uint8_t *)log, loglen, err, errlen);
        free(log);
        if (bad) goto done;
    }
    out->vars = sc.nvars;
    out->values = r.values;
    out->deltas = r.deltas;
    out->steps = c.steps;
    rc = 0;

done:
    free(r.state);
    free(sc.vars);
    return rc;
}
