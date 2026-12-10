/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * Control channel: the page's shared helpers and the controller half
 * (svcd_ctl_*).  The writer half is in svcd_writer.c.
 *
 * A writer publishes a page on tmpfs, <key dir>/control, and names it in
 * STORE/ctl ("svcdctl1 NONCE HOST PID UID PATH").  Controllers write
 * commands under flock(LOCK_EX) with a seqlock on cmd_gen (odd while
 * written) and wake the writer's futex on it; the writer reads them
 * lock-free and publishes its status with a seqlock on st_seq, then bumps
 * st_gen and wakes the controllers waiting on it.  Futexes are shared (they
 * key on the tmpfs inode), so this works across processes.  Off Linux,
 * waits are 10 ms sleeps and wakes do nothing.
 *
 * Portable (no fork, no mremap): the Rust crate compiles it.
 */
#include "svcd.h"
#include "svcd_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/futex.h>
#include <sys/syscall.h>
#endif

/*----------------------------------------------------------------------
 * Shared helpers
 */
size_t svcd_ctl_page_size(uint32_t nunits)
{
    if (!nunits) return SVCD_CTL_HEAD;
    size_t sel = ((size_t)nunits + 63) / 64 * 8;
    return SVCD_CTL_HEAD + ((2 * sel + SVCD_CTL_HEAD - 1) & ~(size_t)(SVCD_CTL_HEAD - 1));
}

/* Field 3 (state) and field 22 (start time) of /proc/PID/stat: 0, or -1
 * when it cannot be read */
static int svcd_proc_stat(int32_t pid, char *state, uint64_t *start)
{
#ifdef __linux__
    char path[64], buf[1024];
    snprintf(path, sizeof path, "/proc/%ld/stat", (long)pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    /* comm may hold spaces and parentheses: fields count from the last ')' */
    char *p = strrchr(buf, ')');
    if (!p || p[1] != ' ' || !p[2]) return -1;
    *state = p[2];
    ++p;
    for (int field = 3; field < 22; ++field) { /* p: the space before field 3 */
        p = strchr(p + 1, ' ');
        if (!p) return -1;
    }
    *start = strtoull(p + 1, NULL, 10);
    return 0;
#else
    (void)pid;
    (void)state;
    (void)start;
    return -1;
#endif
}

uint64_t svcd_proc_start(int32_t pid)
{
    char state;
    uint64_t start;
    return svcd_proc_stat(pid, &state, &start) == 0 ? start : 0;
}

int svcd_pid_alive(int32_t pid, uint64_t start)
{
    if (pid <= 0) return 0;
    if (kill((pid_t)pid, 0) != 0 && errno == ESRCH) return 0;
    char state;
    uint64_t now;
    if (svcd_proc_stat(pid, &state, &now) == 0) {
        /* a zombie has exited: only its parent has not reaped it yet */
        if (state == 'Z' || state == 'X' || state == 'x') return 0;
        if (start && now && now != start) return 0; /* the pid was reused */
    }
    return 1;
}

void svcd_futex_wait(uint32_t *addr, uint32_t val, int ms)
{
#ifdef __linux__
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    syscall(SYS_futex, addr, FUTEX_WAIT, val, &ts, NULL, 0);
#else
    (void)addr;
    (void)val;
    int left = ms;
    while (left > 0 && __atomic_load_n(addr, __ATOMIC_ACQUIRE) == val) {
        struct timespec ts = {0, 10 * 1000000L};
        nanosleep(&ts, NULL);
        left -= 10;
    }
#endif
}

void svcd_futex_wake(uint32_t *addr)
{
#ifdef __linux__
    syscall(SYS_futex, addr, FUTEX_WAKE, INT_MAX, NULL, NULL, 0);
#else
    (void)addr;
#endif
}

int64_t svcd_realtime_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

int svcd_ctl_write_pointer(int store_dirfd, uint64_t nonce, int32_t pid, uint32_t uid,
                           const char *page)
{
    char host[64] = "";
    gethostname(host, sizeof host - 1);
    host[sizeof host - 1] = 0;
    char line[PATH_MAX + 200];
    int n = snprintf(line, sizeof line, "svcdctl1 %016llx %s %ld %lu %s\n",
                     (unsigned long long)nonce, host, (long)pid, (unsigned long)uid, page);
    if (n <= 0 || (size_t)n >= sizeof line) return -1;
    unlinkat(store_dirfd, "ctl.tmp", 0);
    int fd = openat(store_dirfd, "ctl.tmp", O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC,
                    0644);
    if (fd < 0) return -1;
    int ok = fchmod(fd, 0644) == 0 && svcd_write_all(fd, line, (size_t)n) == 0;
    ok = (close(fd) == 0) && ok;
    if (!ok || renameat(store_dirfd, "ctl.tmp", store_dirfd, "ctl") != 0) {
        unlinkat(store_dirfd, "ctl.tmp", 0);
        return -1;
    }
    return 0;
}

/*----------------------------------------------------------------------
 * Times
 */
static const struct {
    const char *name;
    int exp;
} svcd_ctl_units[] = {{"s", 0}, {"ms", -3}, {"us", -6}, {"ns", -9}, {"ps", -12}, {"fs", -15}};

#ifdef __SIZEOF_INT128__
typedef unsigned __int128 svcd_u128;
#define SVCD_POW10_MAX 38
#else
typedef unsigned long long svcd_u128; /* 32-bit targets: a smaller range */
#define SVCD_POW10_MAX 19
#endif

static int svcd_ctl_pow10(int k, svcd_u128 *out)
{
    svcd_u128 r = 1;
    if (k < 0 || k > SVCD_POW10_MAX) return -1;
    while (k--) r *= 10;
    *out = r;
    return 0;
}

/* m x 10^k / mul as an integer: 0 exact, 1 floored, -1 overflow */
static int svcd_ctl_scale(svcd_u128 m, int k, uint32_t mul, uint64_t *out)
{
    svcd_u128 p, v;
    int inexact = 0;
    if (!mul) return -1;
    if (k >= 0) {
        if (svcd_ctl_pow10(k, &p)) return m ? -1 : (*out = 0, 0);
        if (m && p > ((svcd_u128)-1) / m) return -1;
        v = m * p;
    } else {
        if (svcd_ctl_pow10(-k, &p)) {
            *out = 0;
            return m ? 1 : 0;
        }
        v = m / p;
        inexact = v * p != m;
    }
    svcd_u128 q = v / mul;
    if (q * mul != v) inexact = 1;
    if (q > UINT64_MAX) return -1;
    *out = (uint64_t)q;
    return inexact;
}

int svcd_time_parse(const char *s, uint32_t mul, int32_t exp, uint64_t *out)
{
    svcd_u128 m = 0;
    int digits = 0, frac = 0, dot = 0;
    const char *p = s;
    while (*p == ' ') ++p;
    for (; (*p >= '0' && *p <= '9') || (*p == '.' && !dot); ++p) {
        if (*p == '.') {
            dot = 1;
            continue;
        }
        if (m > ((svcd_u128)-1 - 9) / 10) return -1;
        m = m * 10 + (unsigned)(*p - '0');
        ++digits;
        frac += dot;
    }
    if (!digits) return -1;
    while (*p == ' ') ++p;
    if (!*p) {
        /* raw units: an integer */
        if (dot && frac) {
            for (int i = 0; i < frac; ++i) {
                if (m % 10) return -1;
                m /= 10;
            }
        }
        if (m > UINT64_MAX) return -1;
        *out = (uint64_t)m;
        return 0;
    }
    for (size_t u = 0; u < sizeof svcd_ctl_units / sizeof svcd_ctl_units[0]; ++u) {
        if (strcmp(p, svcd_ctl_units[u].name)) continue;
        int r = svcd_ctl_scale(m, svcd_ctl_units[u].exp - frac - exp, mul, out);
        return r == 0 ? 0 : -1;
    }
    return -1;
}

void svcd_time_format(uint64_t t, uint32_t mul, int32_t exp, char *buf, size_t n)
{
    const size_t nu = sizeof svcd_ctl_units / sizeof svcd_ctl_units[0];
    svcd_u128 v = (svcd_u128)t * (mul ? mul : 1);
    size_t u = nu - 1;
    if (v == 0) {
        /* the largest unit not above the writer's own */
        for (u = 0; u + 1 < nu && svcd_ctl_units[u].exp > exp; ++u) {}
        snprintf(buf, n, "0 %s", svcd_ctl_units[u].name);
        return;
    }
    /* the largest unit in which the value is at least 1 */
    for (size_t i = 0; i < nu; ++i) {
        int k = exp - svcd_ctl_units[i].exp;
        svcd_u128 p;
        if (k >= 0) {
            u = i;
            break;
        }
        if (svcd_ctl_pow10(-k, &p) == 0 && v >= p) {
            u = i;
            break;
        }
    }
    /* thousandths of that unit, truncated */
    int k = exp - svcd_ctl_units[u].exp + 3;
    svcd_u128 p, milli;
    if (k >= 0) {
        if (svcd_ctl_pow10(k, &p)) p = 1;
        milli = v * p;
    } else {
        if (svcd_ctl_pow10(-k, &p)) p = 1;
        milli = v / p;
    }
    unsigned long long whole = (unsigned long long)(milli / 1000);
    unsigned f = (unsigned)(milli % 1000);
    if (!f) {
        snprintf(buf, n, "%llu %s", whole, svcd_ctl_units[u].name);
    } else {
        char fr[8];
        snprintf(fr, sizeof fr, "%03u", f);
        for (int i = 2; i > 0 && fr[i] == '0'; --i) fr[i] = 0;
        snprintf(buf, n, "%llu.%s %s", whole, fr, svcd_ctl_units[u].name);
    }
}

/*----------------------------------------------------------------------
 * Controller
 */
struct svcd_ctl {
    int fd;
    svcd_ctl_page *p;
    size_t len;
    int ro;
    uint64_t pid_start;
    uint32_t alive; /* atomic: 1 until a check finds the writer gone */
    uint32_t lock;  /* atomic: serialises this handle's threads (flock does
                       not: it belongs to the open file) */
    svcd_ctl_where where;
};

static int svcd_ctl_where_fd(int fd, svcd_ctl_where *w);

int svcd_ctl_where_of(const char *store, svcd_ctl_where *w)
{
    char path[PATH_MAX];
    memset(w, 0, sizeof *w);
    if (snprintf(path, sizeof path, "%s/ctl", store) >= (int)sizeof path) {
        errno = ENAMETOOLONG;
        return -1;
    }
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    return svcd_ctl_where_fd(fd, w);
}

int svcd_ctl_where_at(int store_dirfd, svcd_ctl_where *w)
{
    memset(w, 0, sizeof *w);
    int fd = openat(store_dirfd, "ctl", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    return svcd_ctl_where_fd(fd, w);
}

/* Parse STORE/ctl from fd (closed here) */
static int svcd_ctl_where_fd(int fd, svcd_ctl_where *w)
{
    char line[PATH_MAX + 256];
    ssize_t n = read(fd, line, sizeof line - 1);
    close(fd);
    if (n <= 0) {
        errno = EINVAL;
        return -1;
    }
    line[n] = 0;
    char *nl = strchr(line, '\n');
    if (!nl) {
        errno = EINVAL;
        return -1;
    }
    *nl = 0;
    /* svcdctl1 NONCE HOST PID UID PATH: single spaces, the path last */
    char *f[5];
    char *q = line;
    for (int i = 0; i < 5; ++i) {
        f[i] = q;
        q = strchr(q, ' ');
        if (!q) {
            errno = EINVAL;
            return -1;
        }
        *q++ = 0;
    }
    if (strcmp(f[0], "svcdctl1") || strlen(f[2]) >= sizeof w->host || strlen(q) >= sizeof w->page
        || q[0] != '/') {
        errno = EINVAL;
        return -1;
    }
    char *end;
    w->nonce = strtoull(f[1], &end, 16);
    if (*end) {
        errno = EINVAL;
        return -1;
    }
    snprintf(w->host, sizeof w->host, "%s", f[2]);
    long pid = strtol(f[3], &end, 10);
    if (*end || pid <= 0 || pid > INT32_MAX) {
        errno = EINVAL;
        return -1;
    }
    w->pid = (int32_t)pid;
    unsigned long uid = strtoul(f[4], &end, 10);
    if (*end) {
        errno = EINVAL;
        return -1;
    }
    w->uid = (uint32_t)uid;
    snprintf(w->page, sizeof w->page, "%s", q);
    return 0;
}

static svcd_ctl *svcd_ctl_fail(svcd_ctl *c, int *why, int code, char *err, size_t errlen,
                               const char *msg)
{
    if (c) {
        if (c->p) munmap((void *)c->p, c->len);
        if (c->fd >= 0) close(c->fd);
        free(c);
    }
    if (why) *why = code;
    if (err && errlen) snprintf(err, errlen, "%s", msg);
    return NULL;
}

svcd_ctl *svcd_ctl_open(const char *store, int *why, char *err, size_t errlen)
{
    char msg[2 * 4096 + 256];
    svcd_ctl_where w;
    if (svcd_ctl_where_of(store, &w) != 0) {
        if (errno == ENOENT)
            return svcd_ctl_fail(NULL, why, SVCD_CTL_NONE, err, errlen,
                                 "no control channel (finished, SVCD_CTL=0, SVCD_DEFER=1, or a "
                                 "writer without control)");
        snprintf(msg, sizeof msg, "cannot read %s/ctl: %s", store,
                 errno == EINVAL ? "not a control pointer" : strerror(errno));
        return svcd_ctl_fail(NULL, why, SVCD_CTL_BAD, err, errlen, msg);
    }
    char host[64] = "";
    gethostname(host, sizeof host - 1);
    if (strcmp(host, w.host)) {
        snprintf(msg, sizeof msg, "the run is on host %s (pid %ld)", w.host, (long)w.pid);
        svcd_ctl *r = svcd_ctl_fail(NULL, why, SVCD_CTL_REMOTE, err, errlen, msg);
        return r;
    }
    snprintf(msg, sizeof msg, "the writer (pid %ld) is gone; the store was never closed",
             (long)w.pid);
    if (!svcd_pid_alive(w.pid, 0))
        return svcd_ctl_fail(NULL, why, SVCD_CTL_GONE, err, errlen, msg);

    svcd_ctl *c = (svcd_ctl *)calloc(1, sizeof *c);
    if (!c) return svcd_ctl_fail(NULL, why, SVCD_CTL_BAD, err, errlen, "out of memory");
    c->fd = -1;
    c->where = w;
    c->fd = open(w.page, O_RDWR | O_NOFOLLOW | O_CLOEXEC);
    if (c->fd < 0 && errno == EACCES) {
        c->fd = open(w.page, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        c->ro = 1;
    }
    if (c->fd < 0) {
        if (errno == ENOENT) {
            /* closed meanwhile (the page goes first), or evicted */
            if (svcd_pid_alive(w.pid, 0))
                return svcd_ctl_fail(c, why, SVCD_CTL_NONE, err, errlen,
                                     "no control channel (the run has just finished)");
            return svcd_ctl_fail(c, why, SVCD_CTL_GONE, err, errlen, msg);
        }
        snprintf(msg, sizeof msg, "cannot open %s: %s", w.page, strerror(errno));
        return svcd_ctl_fail(c, why, SVCD_CTL_BAD, err, errlen, msg);
    }
    struct stat st;
    svcd_ctl_page h;
    if (fstat(c->fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != w.uid
        || (st.st_mode & 022)) {
        snprintf(msg, sizeof msg, "%s is not a control page of user %lu with mode 0644",
                 w.page, (unsigned long)w.uid);
        return svcd_ctl_fail(c, why, SVCD_CTL_BAD, err, errlen, msg);
    }
    if ((size_t)st.st_size < sizeof h || svcd_read_all(c->fd, &h, sizeof h, 0) != 0
        || memcmp(h.magic, SVCD_CTL_MAGIC, 8)) {
        snprintf(msg, sizeof msg, "%s is not a control page", w.page);
        return svcd_ctl_fail(c, why, SVCD_CTL_BAD, err, errlen, msg);
    }
    if (h.version != SVCD_CTL_VERSION) {
        snprintf(msg, sizeof msg, "%s", h.version > SVCD_CTL_VERSION
                                            ? "newer control page; update svcd"
                                            : "unknown control page version");
        return svcd_ctl_fail(c, why, SVCD_CTL_BAD, err, errlen, msg);
    }
    if (h.sel_off != SVCD_CTL_HEAD || (uint64_t)h.sel_bytes * 8 < h.nunits
        || (size_t)st.st_size != svcd_ctl_page_size(h.nunits)) {
        snprintf(msg, sizeof msg, "%s: bad control page layout", w.page);
        return svcd_ctl_fail(c, why, SVCD_CTL_BAD, err, errlen, msg);
    }
    if (h.nonce != w.nonce || h.pid != w.pid) {
        snprintf(msg, sizeof msg, "%s belongs to another run than %s/ctl", w.page, store);
        return svcd_ctl_fail(c, why, SVCD_CTL_BAD, err, errlen, msg);
    }
    if (!svcd_pid_alive(h.pid, h.pid_start))
        return svcd_ctl_fail(c, why, SVCD_CTL_GONE, err, errlen, msg);
    c->len = (size_t)st.st_size;
    if (h.uid != geteuid()) c->ro = 1;
    void *p = mmap(NULL, c->len, PROT_READ | (c->ro ? 0 : PROT_WRITE), MAP_SHARED, c->fd, 0);
    if (p == MAP_FAILED) {
        snprintf(msg, sizeof msg, "cannot map %s: %s", w.page, strerror(errno));
        return svcd_ctl_fail(c, why, SVCD_CTL_BAD, err, errlen, msg);
    }
    c->p = (svcd_ctl_page *)p;
    c->pid_start = h.pid_start;
    c->alive = 1;
    if (why) *why = SVCD_CTL_OK;
    if (err && errlen) err[0] = 0;
    return c;
}

void svcd_ctl_status_get(const svcd_ctl *c, svcd_ctl_status *st)
{
    svcd_ctl_page *p = c->p;
    memset(st, 0, sizeof *st);
    for (int tries = 0;; ++tries) {
        uint32_t s1 = __atomic_load_n(&p->st_seq, __ATOMIC_ACQUIRE);
        if (!(s1 & 1)) {
            st->state = p->state;
            st->cause = p->cause;
            st->cmd_acked = p->cmd_acked;
            st->sel_applied = p->sel_applied;
            st->seal_acked = p->seal_acked;
            st->st_flags = p->st_flags;
            st->t = p->t;
            st->t_hold = p->t_hold;
            st->t_next = p->t_next;
            st->steps_left = p->steps_left;
            st->until = p->until;
            st->seq = p->seq;
            st->changed_ns = p->changed_ns;
            st->by_pid = p->by_pid;
            st->by_flags = p->by_flags;
            st->sel_t = p->sel_t;
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if (__atomic_load_n(&p->st_seq, __ATOMIC_RELAXED) == s1) break;
        }
        if (tries > 1000) {
            /* the writer died mid-publish: take what is there */
            struct timespec ts = {0, 0};
            nanosleep(&ts, NULL);
            if (tries > 2000) break;
        }
    }
    st->gen = __atomic_load_n(&p->st_gen, __ATOMIC_ACQUIRE);
    st->caps = p->caps;
    st->pflags = __atomic_load_n(&p->pflags, __ATOMIC_RELAXED);
    st->read_only = (uint32_t)c->ro;
    st->time_mul = p->time_mul;
    st->time_exp = p->time_exp;
    st->nunits = p->nunits;
    st->sel_gen = __atomic_load_n(&p->sel_gen, __ATOMIC_RELAXED);
    st->cmd_seq = __atomic_load_n(&p->cmd_seq, __ATOMIC_RELAXED);
    st->seal_gen = __atomic_load_n(&p->seal_gen, __ATOMIC_RELAXED);
    st->pending = st->cmd_seq != st->cmd_acked;
    st->pid = p->pid;
    memcpy(st->host, p->host, sizeof st->host);
    st->host[sizeof st->host - 1] = 0;
    memcpy(st->dialect, p->dialect, sizeof st->dialect);
    st->dialect[sizeof st->dialect - 1] = 0;
}

uint32_t svcd_ctl_gen(const svcd_ctl *c) { return __atomic_load_n(&c->p->st_gen, __ATOMIC_RELAXED); }

int svcd_ctl_alive(svcd_ctl *c)
{
    if (!__atomic_load_n(&c->alive, __ATOMIC_RELAXED)) return 0;
    if (svcd_pid_alive(c->p->pid, c->pid_start)) return 1;
    __atomic_store_n(&c->alive, 0, __ATOMIC_RELAXED);
    return 0;
}

/* Under the handle's spin lock and flock: open the command block (cmd_gen
 * odd), returning the even value it had */
static uint32_t svcd_ctl_begin(svcd_ctl *c)
{
    while (__atomic_exchange_n(&c->lock, 1, __ATOMIC_ACQUIRE)) {
        struct timespec ts = {0, 100000};
        nanosleep(&ts, NULL);
    }
    while (flock(c->fd, LOCK_EX) != 0 && errno == EINTR) {}
    uint32_t s = __atomic_load_n(&c->p->cmd_gen, __ATOMIC_RELAXED);
    if (s & 1) ++s; /* a controller died mid-write */
    __atomic_store_n(&c->p->cmd_gen, s + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    return s;
}

static void svcd_ctl_end(svcd_ctl *c, uint32_t s)
{
    __atomic_store_n(&c->p->cmd_gen, s + 2, __ATOMIC_RELEASE);
    svcd_futex_wake(&c->p->cmd_gen);
    flock(c->fd, LOCK_UN);
    __atomic_store_n(&c->lock, 0, __ATOMIC_RELEASE);
}

/* Leave the command block as it was (nothing written) */
static void svcd_ctl_end_unchanged(svcd_ctl *c, uint32_t s)
{
    __atomic_store_n(&c->p->cmd_gen, s, __ATOMIC_RELEASE);
    flock(c->fd, LOCK_UN);
    __atomic_store_n(&c->lock, 0, __ATOMIC_RELEASE);
}

static uint32_t svcd_ctl_cap_of(uint32_t cmd)
{
    switch (cmd) {
    case SVCD_CTL_RUN: return 0;
    case SVCD_CTL_PAUSE: return SVCD_CTL_CAP_PAUSE;
    case SVCD_CTL_STEP: return SVCD_CTL_CAP_STEP;
    case SVCD_CTL_UNTIL: return SVCD_CTL_CAP_UNTIL;
    case SVCD_CTL_STOP: return SVCD_CTL_CAP_STOP;
    default: return UINT32_MAX;
    }
}

int svcd_ctl_send(svcd_ctl *c, uint32_t cmd, uint64_t arg, uint32_t flags, uint32_t *seq)
{
    uint32_t cap = svcd_ctl_cap_of(cmd);
    if (c->ro) {
        errno = EROFS;
        return -1;
    }
    if (cap == UINT32_MAX || (flags & ~(uint32_t)(SVCD_CTL_F_LEASE | SVCD_CTL_F_SEAL))
        || (cmd == SVCD_CTL_STEP && arg == 0)) {
        errno = EINVAL;
        return -1;
    }
    if ((c->p->caps & cap) != cap
        || ((flags & SVCD_CTL_F_SEAL) && !(c->p->caps & SVCD_CTL_CAP_SEAL))) {
        errno = ENOTSUP;
        return -1;
    }
    /* Our own start time, read for every command (one small /proc read
     * per user action): a cached copy would be the parent's in a child */
    const int32_t me = (int32_t)getpid();
    const uint64_t ms = svcd_proc_start(me);
    uint32_t s = svcd_ctl_begin(c);
    svcd_ctl_page *p = c->p;
    uint32_t n = p->cmd_seq + 1;
    p->cmd = cmd;
    p->cmd_flags = flags;
    p->arg = cmd == SVCD_CTL_STEP || cmd == SVCD_CTL_UNTIL ? arg : 0;
    p->ctl_pid = me;
    p->ctl_start = ms;
    __atomic_store_n(&p->cmd_seq, n, __ATOMIC_RELAXED);
    svcd_ctl_end(c, s);
    if (seq) *seq = n;
    return 0;
}

int svcd_ctl_seal(svcd_ctl *c, uint32_t *gen)
{
    if (c->ro) {
        errno = EROFS;
        return -1;
    }
    if (!(c->p->caps & SVCD_CTL_CAP_SEAL)) {
        errno = ENOTSUP;
        return -1;
    }
    uint32_t s = svcd_ctl_begin(c);
    uint32_t n = c->p->seal_gen + 1;
    __atomic_store_n(&c->p->seal_gen, n, __ATOMIC_RELAXED);
    svcd_ctl_end(c, s);
    if (gen) *gen = n;
    return 0;
}

int svcd_ctl_select(svcd_ctl *c, const uint32_t *units, size_t n, int on, uint32_t *gen)
{
    svcd_ctl_page *p = c->p;
    if (c->ro) {
        errno = EROFS;
        return -1;
    }
    if (!(p->caps & SVCD_CTL_CAP_SELECT) || !p->nunits) {
        errno = ENOTSUP;
        return -1;
    }
    for (size_t i = 0; i < n; ++i)
        if (units[i] >= p->nunits) {
            errno = EINVAL;
            return -1;
        }
    uint8_t *want = (uint8_t *)p + p->sel_off;
    uint32_t s = svcd_ctl_begin(c);
    for (size_t i = 0; i < n; ++i) {
        if (on) want[units[i] / 8] |= (uint8_t)(1u << (units[i] % 8));
        else want[units[i] / 8] &= (uint8_t)~(1u << (units[i] % 8));
    }
    uint32_t g = p->sel_gen + 1;
    __atomic_store_n(&p->sel_gen, g, __ATOMIC_RELAXED);
    svcd_ctl_end(c, s);
    if (gen) *gen = g;
    return 0;
}

int svcd_ctl_select_all(svcd_ctl *c, int on, uint32_t *gen)
{
    svcd_ctl_page *p = c->p;
    if (c->ro) {
        errno = EROFS;
        return -1;
    }
    if (!(p->caps & SVCD_CTL_CAP_SELECT) || !p->nunits) {
        errno = ENOTSUP;
        return -1;
    }
    uint8_t *want = (uint8_t *)p + p->sel_off;
    uint32_t s = svcd_ctl_begin(c);
    for (uint32_t i = 0; i < p->nunits; ++i) {
        if (on) want[i / 8] |= (uint8_t)(1u << (i % 8));
        else want[i / 8] &= (uint8_t)~(1u << (i % 8));
    }
    uint32_t g = p->sel_gen + 1;
    __atomic_store_n(&p->sel_gen, g, __ATOMIC_RELAXED);
    svcd_ctl_end(c, s);
    if (gen) *gen = g;
    return 0;
}

int svcd_ctl_select_masks(svcd_ctl *c, const uint8_t *on, const uint8_t *off, uint32_t *gen)
{
    svcd_ctl_page *p = c->p;
    if (c->ro) {
        errno = EROFS;
        return -1;
    }
    if (!(p->caps & SVCD_CTL_CAP_SELECT) || !p->nunits) {
        errno = ENOTSUP;
        return -1;
    }
    const uint32_t nb = (p->nunits + 7) / 8;
    const uint8_t last = (uint8_t)(p->nunits % 8 ? (1u << (p->nunits % 8)) - 1 : 0xff);
    for (uint32_t i = 0; i < nb; ++i) {
        const uint8_t extra = (uint8_t)(i + 1 == nb ? ~last : 0);
        if ((on && (on[i] & extra)) || (off && (off[i] & extra))) {
            errno = EINVAL;
            return -1;
        }
    }
    uint8_t *want = (uint8_t *)p + p->sel_off;
    uint32_t s = svcd_ctl_begin(c);
    for (uint32_t i = 0; i < nb; ++i) {
        uint8_t b = want[i];
        if (off) b = (uint8_t)(b & ~off[i]);
        if (on) b = (uint8_t)(b | on[i]);
        want[i] = b;
    }
    uint32_t g = p->sel_gen + 1;
    __atomic_store_n(&p->sel_gen, g, __ATOMIC_RELAXED);
    svcd_ctl_end(c, s);
    if (gen) *gen = g;
    return 0;
}

uint32_t svcd_ctl_recorded_count(const svcd_ctl *c)
{
    const svcd_ctl_page *p = c->p;
    const uint8_t *rec = (const uint8_t *)p + p->sel_off + p->sel_bytes;
    uint32_t n = 0;
    for (uint32_t i = 0; i < p->nunits; ++i)
        n += (__atomic_load_n(&rec[i / 8], __ATOMIC_RELAXED) >> (i % 8)) & 1;
    return n;
}

int svcd_ctl_wanted(const svcd_ctl *c, uint32_t unit)
{
    const svcd_ctl_page *p = c->p;
    if (unit >= p->nunits) return -1;
    const uint8_t *want = (const uint8_t *)p + p->sel_off;
    return (__atomic_load_n(&want[unit / 8], __ATOMIC_RELAXED) >> (unit % 8)) & 1;
}

int svcd_ctl_recorded(const svcd_ctl *c, uint32_t unit)
{
    const svcd_ctl_page *p = c->p;
    if (unit >= p->nunits) return -1;
    const uint8_t *rec = (const uint8_t *)p + p->sel_off + p->sel_bytes;
    return (__atomic_load_n(&rec[unit / 8], __ATOMIC_RELAXED) >> (unit % 8)) & 1;
}

/* a >= b for counters that wrap */
static int svcd_ctl_reached(uint32_t a, uint32_t b) { return (int32_t)(a - b) >= 0; }

int svcd_ctl_wait(svcd_ctl *c, int what, uint32_t seq, int timeout_ms)
{
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        uint32_t g = __atomic_load_n(&c->p->st_gen, __ATOMIC_ACQUIRE);
        svcd_ctl_status st;
        svcd_ctl_status_get(c, &st);
        int done = 0;
        switch (what) {
        case SVCD_CTL_W_ACK: done = svcd_ctl_reached(st.cmd_acked, seq); break;
        case SVCD_CTL_W_PAUSED:
            done = svcd_ctl_reached(st.cmd_acked, seq) && st.state == SVCD_CTL_PAUSED;
            /* A newer command (another controller's) was taken in and the
             * run is not paused: ours is no longer in force */
            if (!done && st.state != SVCD_CTL_CLOSED && (int32_t)(st.cmd_acked - seq) > 0)
                return 2;
            break;
        case SVCD_CTL_W_CLOSED: done = st.state == SVCD_CTL_CLOSED; break;
        case SVCD_CTL_W_SELECTED: done = svcd_ctl_reached(st.sel_applied, seq); break;
        case SVCD_CTL_W_SEALED: done = svcd_ctl_reached(st.seal_acked, seq); break;
        default: errno = EINVAL; return -1;
        }
        if (done) return 0;
        if (st.state == SVCD_CTL_CLOSED || !svcd_ctl_alive(c)) return -1;
        int slice = 100;
        if (timeout_ms >= 0) {
            struct timespec t1;
            clock_gettime(CLOCK_MONOTONIC, &t1);
            long el = (long)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
            if (el >= timeout_ms) return 1;
            if (timeout_ms - el < slice) slice = (int)(timeout_ms - el);
        }
        svcd_futex_wait(&c->p->st_gen, g, slice);
    }
}

void svcd_ctl_close(svcd_ctl *c)
{
    if (!c) return;
    if (!c->ro && c->p->state != SVCD_CTL_CLOSED && svcd_ctl_alive(c)) {
        /* The command in force is ours and leased: let the run go on */
        uint32_t s = svcd_ctl_begin(c);
        svcd_ctl_page *p = c->p;
        int ours = p->ctl_pid == (int32_t)getpid() && (p->cmd_flags & SVCD_CTL_F_LEASE);
        if (ours) {
            p->cmd = SVCD_CTL_RUN;
            p->cmd_flags = 0;
            p->arg = 0;
            __atomic_store_n(&p->cmd_seq, p->cmd_seq + 1, __ATOMIC_RELAXED);
            svcd_ctl_end(c, s);
        } else {
            svcd_ctl_end_unchanged(c, s);
        }
    }
    munmap((void *)c->p, c->len);
    close(c->fd);
    free(c);
}

uint64_t svcd_ctl_to_units(const svcd_ctl *c, uint64_t v, uint32_t mul, int32_t exp, int *exact)
{
    uint64_t out = 0;
    svcd_u128 m = (svcd_u128)v * (mul ? mul : 1);
    int r = svcd_ctl_scale(m, exp - c->p->time_exp, c->p->time_mul, &out);
    if (r < 0) out = UINT64_MAX;
    if (exact) *exact = r == 0;
    return out;
}
