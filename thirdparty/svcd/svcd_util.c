/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * Hash, zstd loader, I/O helpers, exact time.  Written to compile as C or
 * C++ (the Verilator runtime includes the library sources into one C++
 * file).
 */
#include "svcd.h"
#include "svcd_internal.h"

#include <dlfcn.h>
#include <pthread.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* 64-bit multiply-xor hash, 8 bytes at a time.  Not cryptographic; it
 * catches damaged files and is fast enough to run in the saver child. */
uint64_t svcd_hash(const void *p, size_t n)
{
    const unsigned char *b = (const unsigned char *)p;
    uint64_t h = 0x9e3779b97f4a7c15ull ^ (uint64_t)n;
    while (n >= 8) {
        uint64_t w;
        memcpy(&w, b, 8);
        h ^= w * 0xbf58476d1ce4e5b9ull;
        h = (h << 31 | h >> 33) * 0x94d049bb133111ebull;
        b += 8;
        n -= 8;
    }
    uint64_t t = 0;
    memcpy(&t, b, n);
    h ^= t * 0xbf58476d1ce4e5b9ull;
    h ^= h >> 29;
    h *= 0x94d049bb133111ebull;
    h ^= h >> 32;
    return h;
}

/* zstd ------------------------------------------------------------- */

#define SVCD_ZSTD_c_compressionLevel 100
#define SVCD_ZSTD_c_checksumFlag 201

static struct {
    int state; /* 0 untried, 1 loaded, -1 unavailable */
    size_t (*bound)(size_t);
    void *(*createCCtx)(void);
    size_t (*freeCCtx)(void *);
    size_t (*setParameter)(void *, int, int);
    size_t (*compress2)(void *, void *, size_t, const void *, size_t);
    size_t (*decompress)(void *, size_t, const void *, size_t);
    unsigned (*isError)(size_t);
} svcd_z;

/* Once per process, whichever thread asks first (readers replay segments
 * in parallel) */
static void svcd_zstd_load_once(void)
{
    void *h = dlopen("libzstd.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        svcd_z.state = -1;
        return;
    }
#define SVCD_SYM(f, n) (*(void **)&svcd_z.f = dlsym(h, n))
    SVCD_SYM(bound, "ZSTD_compressBound");
    SVCD_SYM(createCCtx, "ZSTD_createCCtx");
    SVCD_SYM(freeCCtx, "ZSTD_freeCCtx");
    SVCD_SYM(setParameter, "ZSTD_CCtx_setParameter");
    SVCD_SYM(compress2, "ZSTD_compress2");
    SVCD_SYM(decompress, "ZSTD_decompress");
    SVCD_SYM(isError, "ZSTD_isError");
#undef SVCD_SYM
    if (!svcd_z.bound || !svcd_z.createCCtx || !svcd_z.freeCCtx || !svcd_z.setParameter
        || !svcd_z.compress2 || !svcd_z.decompress || !svcd_z.isError) {
        svcd_z.state = -1;
        return;
    }
    svcd_z.state = 1;
}

int svcd_zstd_load(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, svcd_zstd_load_once);
    return svcd_z.state > 0 ? 0 : -1;
}

size_t svcd_zstd_bound(size_t n) { return svcd_z.state > 0 ? svcd_z.bound(n) : 0; }

size_t svcd_zstd_compress(void *dst, size_t cap, const void *src, size_t n, int level)
{
    if (svcd_z.state <= 0) return 0;
    void *cc = svcd_z.createCCtx();
    if (!cc) return 0;
    svcd_z.setParameter(cc, SVCD_ZSTD_c_compressionLevel, level);
    svcd_z.setParameter(cc, SVCD_ZSTD_c_checksumFlag, 1);
    size_t r = svcd_z.compress2(cc, dst, cap, src, n);
    svcd_z.freeCCtx(cc);
    return svcd_z.isError(r) ? 0 : r;
}

int svcd_zstd_decompress(void *dst, size_t n, const void *src, size_t stored)
{
    if (svcd_z.state <= 0 && svcd_zstd_load() != 0) return -1;
    size_t r = svcd_z.decompress(dst, n, src, stored);
    return (svcd_z.isError(r) || r != n) ? -1 : 0;
}

/* I/O ------------------------------------------------------------- */

int svcd_write_all(int fd, const void *p, size_t n)
{
    const char *c = (const char *)p;
    while (n) {
        ssize_t r = write(fd, c, n);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        c += r;
        n -= (size_t)r;
    }
    return 0;
}

int svcd_read_all(int fd, void *p, size_t n, uint64_t off)
{
    char *c = (char *)p;
    while (n) {
        ssize_t r = pread(fd, c, n, (off_t)off);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) return -1;
        c += r;
        n -= (size_t)r;
        off += (uint64_t)r;
    }
    return 0;
}

void svcd_seterr(char *err, size_t errlen, const char *fmt, ...)
{
    if (!err || !errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}

/* Exact time ------------------------------------------------------ */

/* A 128-bit count in two limbs.  The primitives use the compiler's
 * 128-bit integers where it has them; -DSVCD_NO_INT128 forces the
 * portable ones (tests/eval_vectors is built both ways). */
typedef struct svcd_w128 {
    uint64_t lo, hi;
} svcd_w128;

#if defined(__SIZEOF_INT128__) && !defined(SVCD_NO_INT128)
/* a *= m; 1 if the product does not fit (a is then the low 128 bits) */
static int svcd_w_mul64(svcd_w128 *a, uint64_t m)
{
    unsigned __int128 lo = (unsigned __int128)a->lo * m;
    unsigned __int128 hi = (unsigned __int128)a->hi * m + (uint64_t)(lo >> 64);
    a->lo = (uint64_t)lo;
    a->hi = (uint64_t)hi;
    return (uint64_t)(hi >> 64) != 0;
}

/* a /= d (d != 0); returns the remainder */
static uint64_t svcd_w_div64(svcd_w128 *a, uint64_t d)
{
    unsigned __int128 v = ((unsigned __int128)a->hi << 64) | a->lo;
    unsigned __int128 q = v / d;
    uint64_t r = (uint64_t)(v % d);
    a->lo = (uint64_t)q;
    a->hi = (uint64_t)(q >> 64);
    return r;
}
#else
static void svcd_w_mul64x64(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo)
{
    uint64_t a0 = a & 0xffffffffu, a1 = a >> 32, b0 = b & 0xffffffffu, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint64_t mid = (p00 >> 32) + (p01 & 0xffffffffu) + (p10 & 0xffffffffu);
    *lo = (p00 & 0xffffffffu) | (mid << 32);
    *hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

static int svcd_w_mul64(svcd_w128 *a, uint64_t m)
{
    uint64_t h1, l1, h2, l2;
    svcd_w_mul64x64(a->lo, m, &h1, &l1);
    svcd_w_mul64x64(a->hi, m, &h2, &l2);
    uint64_t hi = l2 + h1;
    int over = h2 != 0 || hi < l2;
    a->lo = l1;
    a->hi = hi;
    return over;
}

static uint64_t svcd_w_div64(svcd_w128 *a, uint64_t d)
{
    uint64_t qhi = a->hi / d, r = a->hi % d, qlo = 0;
    for (int i = 63; i >= 0; --i) {
        /* r < d: 2r + bit can pass 2^64, and is then above d */
        int top = (int)(r >> 63);
        r = (r << 1) | ((a->lo >> i) & 1);
        if (top || r >= d) {
            r -= d;
            qlo |= (uint64_t)1 << i;
        }
    }
    a->lo = qlo;
    a->hi = qhi;
    return r;
}
#endif

static const uint64_t svcd_w_pow10[20] = {
    UINT64_C(1), UINT64_C(10), UINT64_C(100), UINT64_C(1000), UINT64_C(10000), UINT64_C(100000),
    UINT64_C(1000000), UINT64_C(10000000), UINT64_C(100000000), UINT64_C(1000000000),
    UINT64_C(10000000000), UINT64_C(100000000000), UINT64_C(1000000000000),
    UINT64_C(10000000000000), UINT64_C(100000000000000), UINT64_C(1000000000000000),
    UINT64_C(10000000000000000), UINT64_C(100000000000000000), UINT64_C(1000000000000000000),
    UINT64_C(10000000000000000000)};

static int svcd_w_zero(const svcd_w128 *a) { return !(a->lo | a->hi); }

static int svcd_w_cmp(const svcd_w128 *a, const svcd_w128 *b)
{
    if (a->hi != b->hi) return a->hi < b->hi ? -1 : 1;
    if (a->lo != b->lo) return a->lo < b->lo ? -1 : 1;
    return 0;
}

/* a += x; 1 if the sum does not fit */
static int svcd_w_add64(svcd_w128 *a, uint64_t x)
{
    uint64_t lo = a->lo + x;
    int carry = lo < x;
    a->lo = lo;
    if (!carry) return 0;
    return ++a->hi == 0;
}

/* a *= 10^k (k >= 0); 1 if the product does not fit */
static int svcd_w_up(svcd_w128 *a, int k)
{
    if (svcd_w_zero(a)) return 0;
    while (k > 0) {
        int step = k > 19 ? 19 : k;
        if (svcd_w_mul64(a, svcd_w_pow10[step])) return 1;
        k -= step;
    }
    return 0;
}

/* a = floor(a / 10^k) (k >= 0); 1 if anything was cut off */
static int svcd_w_down(svcd_w128 *a, int k)
{
    int cut = 0;
    while (k > 0 && !svcd_w_zero(a)) {
        int step = k > 19 ? 19 : k;
        if (svcd_w_div64(a, svcd_w_pow10[step])) cut = 1;
        k -= step;
    }
    return cut;
}

static int svcd_tm_exp_ok(int32_t exp) { return exp >= SVCD_EXP_MIN && exp <= SVCD_EXP_MAX; }

/* count x 10^(exp + 21) < 2^127 */
static int svcd_tm_in_range(const svcd_w128 *count, int32_t exp)
{
    if (!svcd_tm_exp_ok(exp)) return 0;
    svcd_w128 z = *count;
    return !svcd_w_up(&z, exp - SVCD_EXP_MIN) && !(z.hi >> 63);
}

void svcd_time_set(svcd_time *t, uint64_t lo, uint64_t hi, int32_t exp)
{
    t->lo = lo;
    t->hi = hi;
    t->exp = exp;
    t->zero = 0;
}

void svcd_time_canon(svcd_time *t)
{
    svcd_w128 c = {t->lo, t->hi};
    int32_t e = t->exp;
    t->zero = 0;
    if (svcd_w_zero(&c)) {
        t->exp = 0;
        return;
    }
    if (e > 0) {
        /* not a time of a store; the same instant if it fits */
        svcd_w128 z = c;
        if (e > 38 || svcd_w_up(&z, e)) return;
        c = z;
        e = 0;
    }
    while (e < 0) {
        svcd_w128 q = c;
        if (svcd_w_div64(&q, 10)) break;
        c = q;
        ++e;
    }
    t->lo = c.lo;
    t->hi = c.hi;
    t->exp = e;
}

int svcd_time_cmp(const svcd_time *a, const svcd_time *b)
{
    svcd_w128 x = {a->lo, a->hi}, y = {b->lo, b->hi};
    if (svcd_w_zero(&x) || svcd_w_zero(&y) || a->exp == b->exp) return svcd_w_cmp(&x, &y);
    /* The coarser one in the finer one's ticks; if that does not fit 128
     * bits it is the later one */
    if (a->exp > b->exp) {
        int64_t k = (int64_t)a->exp - b->exp;
        if (k > 38 || svcd_w_up(&x, (int)k)) return 1;
    } else {
        int64_t k = (int64_t)b->exp - a->exp;
        if (k > 38 || svcd_w_up(&y, (int)k)) return -1;
    }
    return svcd_w_cmp(&x, &y);
}

int svcd_time_add(svcd_time *t, uint64_t ticks)
{
    svcd_w128 c = {t->lo, t->hi};
    if (svcd_w_add64(&c, ticks) || !svcd_tm_in_range(&c, t->exp)) return -1;
    t->lo = c.lo;
    t->hi = c.hi;
    return 0;
}

int svcd_time_rescale(const svcd_time *t, int32_t exp, svcd_time *out)
{
    svcd_w128 c = {t->lo, t->hi};
    int cut = 0;
    if (!svcd_tm_exp_ok(exp) || !svcd_tm_in_range(&c, t->exp)) return -1;
    if (exp <= t->exp)
        svcd_w_up(&c, t->exp - exp); /* fits: t is in range */
    else
        cut = svcd_w_down(&c, exp - t->exp);
    svcd_time_set(out, c.lo, c.hi, exp);
    return cut;
}

uint64_t svcd_time_to_units(const svcd_time *t, uint32_t mul, int32_t exp, int *exact)
{
    svcd_w128 c = {t->lo, t->hi};
    int cut = 0, over = 0;
    int64_t d = (int64_t)t->exp - exp;
    if (exact) *exact = 0;
    if (!mul) return 0;
    if (d >= 0)
        over = d > 38 ? !svcd_w_zero(&c) : svcd_w_up(&c, (int)d);
    else if (d < -38) {
        cut = !svcd_w_zero(&c);
        c.lo = c.hi = 0;
    } else
        cut = svcd_w_down(&c, (int)-d);
    if (svcd_w_div64(&c, mul)) cut = 1;
    if (over || c.hi || c.lo == UINT64_MAX) return UINT64_MAX - 1;
    if (exact) *exact = !cut;
    return c.lo;
}

void svcd_time_from_units(svcd_time *t, uint64_t v, uint32_t mul, int32_t exp)
{
    svcd_w128 c = {v, 0};
    int over = svcd_w_mul64(&c, mul); /* 96 bits at most */
    if (exp > 0) {
        over |= exp > 38 ? !svcd_w_zero(&c) : svcd_w_up(&c, exp);
        exp = 0;
    } else if (exp < SVCD_EXP_MIN) {
        /* no such unit: the floor in zs */
        if ((int64_t)SVCD_EXP_MIN - exp > 38) c.lo = c.hi = 0;
        else svcd_w_down(&c, SVCD_EXP_MIN - exp);
        exp = SVCD_EXP_MIN;
    }
    if (over || !svcd_tm_in_range(&c, exp)) {
        /* the last whole second of the range: floor((2^127 - 1) / 10^21) */
        svcd_time_set(t, UINT64_C(170141183460469231), 0, 0);
        return;
    }
    svcd_time_set(t, c.lo, c.hi, exp);
    svcd_time_canon(t);
}

static const struct {
    const char *name;
    int exp;
} svcd_tm_units[] = {{"s", 0},    {"ms", -3},  {"us", -6},  {"ns", -9},
                     {"ps", -12}, {"fs", -15}, {"as", -18}, {"zs", -21}};
enum { SVCD_TM_NUNITS = 8 };

int svcd_time_parse_exact(const char *s, svcd_time *out)
{
    svcd_w128 c = {0, 0};
    int digits = 0, frac = 0, dot = 0;
    const char *p = s;
    while (*p == ' ') ++p;
    for (; (*p >= '0' && *p <= '9') || (*p == '.' && !dot); ++p) {
        if (*p == '.') {
            dot = 1;
            continue;
        }
        if (svcd_w_mul64(&c, 10) || svcd_w_add64(&c, (uint64_t)(*p - '0'))) return -1;
        ++digits;
        frac += dot;
        if (frac > 64) return -1;
    }
    if (!digits) return -1;
    while (*p == ' ') ++p;
    size_t ul = 0;
    while (p[ul] && p[ul] != ' ') ++ul;
    const char *q = p + ul;
    while (*q == ' ') ++q;
    if (*q) return -1;
    int32_t e = 0;
    if (!ul) {
        /* no unit: only a zero */
        if (!svcd_w_zero(&c)) return -1;
    } else {
        int u;
        for (u = 0; u < SVCD_TM_NUNITS; ++u)
            if (strlen(svcd_tm_units[u].name) == ul && !memcmp(p, svcd_tm_units[u].name, ul)) break;
        if (u == SVCD_TM_NUNITS) return -1;
        e = svcd_tm_units[u].exp - frac;
    }
    if (svcd_w_zero(&c)) {
        svcd_time_set(out, 0, 0, 0);
        return 0;
    }
    /* canonical: trailing zeros go into the exponent (1.50us is 15 x 10^-7) */
    while (e < 0) {
        svcd_w128 z = c;
        if (svcd_w_div64(&z, 10)) break;
        c = z;
        ++e;
    }
    if (!svcd_tm_in_range(&c, e)) return -1; /* below 1 zs, or past the range */
    svcd_time_set(out, c.lo, c.hi, e);
    return 0;
}

/* Decimal digits of c at the END of buf[0..n): returns the first one */
static char *svcd_tm_digits(svcd_w128 c, char *buf, size_t n)
{
    char *p = buf + n;
    do {
        *--p = (char)('0' + svcd_w_div64(&c, 10));
    } while (!svcd_w_zero(&c) && p > buf);
    return p;
}

void svcd_time_format_exact(const svcd_time *t, char *buf, size_t n)
{
    svcd_time v = *t;
    svcd_time_canon(&v);
    svcd_w128 c = {v.lo, v.hi};
    if (svcd_w_zero(&c)) {
        snprintf(buf, n, "0s");
        return;
    }
    char dig[48];
    char *d = svcd_tm_digits(c, dig, sizeof dig - 1);
    dig[sizeof dig - 1] = 0;
    int nd = (int)(dig + sizeof dig - 1 - d);
    if (v.exp > 0 || v.exp < SVCD_EXP_MIN) {
        /* not a time of a store */
        snprintf(buf, n, "%se%ds", d, (int)v.exp);
        return;
    }
    /* The largest unit in which the value is at least 1 and has at most 3
     * decimals.  With k = unit exponent - v.exp: k <= 0 is a whole number
     * (k zeros follow the count), k = 1..3 puts the point k digits from
     * the end, which needs more than k digits for a value of 1 or more. */
    int u, k = 0;
    for (u = 0; u < SVCD_TM_NUNITS; ++u) {
        k = svcd_tm_units[u].exp - v.exp;
        if (k <= 0 || (k <= 3 && nd > k)) break;
    }
    if (u == SVCD_TM_NUNITS) { /* not reached: zs has k <= 0 */
        u = SVCD_TM_NUNITS - 1;
        k = 0;
    }
    if (k <= 0)
        snprintf(buf, n, "%s%.*s%s", d, -k, "000", svcd_tm_units[u].name);
    else
        snprintf(buf, n, "%.*s.%s%s", nd - k, d, d + nd - k, svcd_tm_units[u].name);
}

/* Evaluation rule -------------------------------------------------- */

/* 10^k, exact in binary64 for k <= 22 */
static const double svcd_tm_p10[23] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,
                                       1e8,  1e9,  1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
                                       1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

/* n rounded to nearest, ties to even */
static double svcd_w_double(const svcd_w128 *n)
{
    if (!n->hi) return (double)n->lo;
    int s = 0; /* bit length of n minus 64: 1..64 */
    for (uint64_t h = n->hi; h; h >>= 1) ++s;
    /* The top 64 bits, the lowest standing for every bit shifted out: the
     * conversion of m then rounds as that of n would */
    uint64_t m, lost;
    if (s == 64) {
        m = n->hi;
        lost = n->lo;
    } else {
        m = (n->hi << (64 - s)) | (n->lo >> s);
        lost = n->lo & (((uint64_t)1 << s) - 1);
    }
    if (lost) m |= 1;
    /* x 2^s: exact */
    return (double)m * ((double)((uint64_t)1 << (s - 1)) * 2.0);
}

/* 1 and *dt = the seconds from t_event to t when t is later; else 0 */
static int svcd_tm_dt(const svcd_time *t, const svcd_time *t_event, double *dt)
{
    if (!svcd_tm_exp_ok(t->exp) || !svcd_tm_exp_ok(t_event->exp)) return 0;
    svcd_w128 a = {t->lo, t->hi}, b = {t_event->lo, t_event->hi};
    int32_t e = t->exp < t_event->exp ? t->exp : t_event->exp;
    /* Both in 10^e s ticks (fits 128 bits for times in range) */
    if (svcd_w_up(&b, t_event->exp - e)) return 0;
    if (svcd_w_up(&a, t->exp - e)) return 0;
    if (svcd_w_cmp(&a, &b) <= 0) return 0;
    svcd_w128 n;
    n.lo = a.lo - b.lo;
    n.hi = a.hi - b.hi - (a.lo < b.lo);
    /* Canonical (n, k): every reader, whatever unit it holds the times in,
     * divides the same two numbers */
    while (e < 0) {
        svcd_w128 q = n;
        if (svcd_w_div64(&q, 10)) break;
        n = q;
        ++e;
    }
    volatile double x = svcd_w_double(&n);
    volatile double r = x / svcd_tm_p10[-e];
    *dt = r;
    return 1;
}

double svcd_dt_seconds(const svcd_time *t, const svcd_time *t_event)
{
    double dt;
    return svcd_tm_dt(t, t_event, &dt) ? dt : 0.0;
}

double svcd_analog_eval(double level, double slope, int has_slope, const svcd_time *t,
                        const svcd_time *t_event)
{
    double dt;
    if (!has_slope || !svcd_tm_dt(t, t_event, &dt)) return level;
    /* Three operations, each rounded to binary64 on its own: the volatile
     * stores keep a compiler from fusing the multiply and the add (this
     * file is also built with other people's flags) */
    volatile double prod = slope * dt;
    volatile double sum = level + prod;
    return sum;
}
