/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * Writer: log buffers in shared anonymous memory, sealed by forked savers.
 *
 * The buffers are MAP_SHARED so that fork() does not make them
 * copy-on-write: the parent keeps writing into a free buffer while a child
 * reads the one being saved.  A buffer is free again when its child has
 * set its done flag (shared memory, so this works even if the program
 * ignores SIGCHLD and children are reaped behind our back).
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* mremap */
#endif
#include "svcd.h"
#include "svcd_index.h"
#include "svcd_internal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { SVCD_BUF_FREE = 0, SVCD_BUF_SAVING = 1, SVCD_BUF_DONE = 2, SVCD_BUF_FAILED = 3 };

typedef struct svcd_buf {
    char *base;
    size_t cap;
    pid_t pid;
    uint64_t seq; /* segment being saved from it */
    /* In the cache (svcd_cache.c): base = map + SVCD_RAW_HEAD */
    char *map;
    size_t maplen;
    int fd;
    uint64_t file_seq; /* the SEQ.raw it is */
} svcd_buf;

struct svcd_writer {
    char *dir;
    int dirfd;
    svcd_writer_opts o;
    svcd_buf *bufs;
    int nbufs;
    int cur;
    volatile int *state; /* shared: one per buffer */
    uint64_t seq;
    int failed;
    uint64_t failed_seq;
    int zstd_ok;
    int have_schema;
    svcd_ident id;
    svcd_index *ix; /* NULL: no index */
    uint64_t last_seal_ms; /* CLOCK_MONOTONIC_COARSE, for interval_ms */
    svcd_cache cache;      /* dirfd -1: buffers are anonymous and reused */
    uint64_t t_end;        /* time of the last seal (the END at close) */
    uint32_t unit_mul;     /* the store unit; 0: not declared */
    int32_t unit_exp;
    svcd_time seg_base;    /* of the segment being filled; exp SVCD_EXP_NONE: none */

    /* Control channel (svcd_ctl.c); ctl NULL: none */
    svcd_ctl_page *ctl;
    size_t ctl_len;
    int ctl_dirfd;          /* the key dir holding `control` */
    uint64_t ctl_ino;       /* the page's inode, so close unlinks only ours */
    uint64_t ctl_nonce;
    svcd_ctl_poll poll;
    uint32_t zero;          /* poll.gen of a disarmed (forked) copy */
    uint32_t cmd_seen, sel_seen, seal_seen, seal_ack;
    int mode;               /* SVCD_CTL_RUN, STEP or UNTIL */
    uint64_t budget, until;
    int paused, cause, fresh, have_last;
    uint64_t last_t;
    int32_t lease_pid;      /* 0: the command in force is not leased */
    uint64_t lease_start;
    int32_t by_pid;
    uint32_t by_flags;
    uint32_t st_flags;
    int sealed_this_pause, pause_published, start_said;
    uint64_t paused_ms;
    int sel_pending, seal_pending, stop_pending, close_cause;
    /* SELECT: units, bitmap bytes; want = the selection taken in (the
     * page's want[] copied under the seqlock; want_tmp the copy being
     * read), sel_applied the sel_gen svcd_writer_ctl_selected() put in
     * force, at step sel_t */
    uint32_t nunits, sel_bytes, sel_applied;
    uint8_t *want, *want_tmp;
    uint64_t sel_t;
    int record_none;
    uint32_t inhold, closing; /* only through __atomic_* */
    uint32_t fork_gen;        /* svcd_fork_gen at ctl_open */
};

static uint64_t svcd_now_ms(void)
{
    struct timespec ts;
#ifdef CLOCK_MONOTONIC_COARSE
    clock_gettime(CLOCK_MONOTONIC_COARSE, &ts);
#else
    clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

/* Index trouble is reported once per process and never fails the run */
static void svcd_ix_warn(svcd_writer *w, const char *err)
{
    static int warned;
    if (warned || !err[0]) return;
    warned = 1;
    fprintf(stderr, "%s; going on without the index (svcd reindex %s fills it in)\n", err,
            w->id.path);
}

static size_t svcd_parse_size(const char *s)
{
    char *end;
    double v = strtod(s, &end);
    switch (*end) {
    case 'k': case 'K': v *= 1024.0; break;
    case 'm': case 'M': v *= 1024.0 * 1024.0; break;
    case 'g': case 'G': v *= 1024.0 * 1024.0 * 1024.0; break;
    default: break;
    }
    return v > 0 ? (size_t)v : 0;
}

void svcd_writer_opts_default(svcd_writer_opts *o)
{
    memset(o, 0, sizeof *o);
    o->segment_bytes = (size_t)128 << 20;
    o->zstd_level = 1;
    o->max_savers = 2;
    const char *e;
    if ((e = getenv("SVCD_SEGMENT")) && *e) {
        size_t v = svcd_parse_size(e);
        if (v) o->segment_bytes = v;
    }
    if ((e = getenv("SVCD_ZSTD")) && *e) o->zstd_level = atoi(e);
    if ((e = getenv("SVCD_SAVERS")) && *e && atoi(e) > 0) o->max_savers = atoi(e);
    if ((e = getenv("SVCD_SYNC")) && *e) o->sync = atoi(e);
    if ((e = getenv("SVCD_NOFORK")) && *e) o->no_fork = atoi(e);
    if ((e = getenv("SVCD_INTERVAL")) && *e) {
        char *end;
        double v = strtod(e, &end);
        if (v > 0) o->interval_ms = (unsigned)(strncmp(end, "ms", 2) == 0 ? v : v * 1000.0);
    }
}

/* Remove what a previous run left: only names this library writes. */
static void svcd_clear_dir(int dirfd)
{
    int fd = dup(dirfd);
    if (fd < 0) return;
    DIR *d = fdopendir(fd);
    if (!d) {
        close(fd);
        return;
    }
    struct dirent *e;
    while ((e = readdir(d))) {
        const char *n = e->d_name;
        size_t l = strlen(n);
        int ours = !strcmp(n, "schema") || !strcmp(n, "schema.tmp") || !strcmp(n, "manifest")
                   || !strcmp(n, "ident") || !strcmp(n, "ident.tmp")
                   || !strcmp(n, "cache") || !strcmp(n, "cache.tmp")
                   || !strcmp(n, "ctl") || !strcmp(n, "ctl.tmp")
                   || (l > 4 && !strcmp(n + l - 4, ".seg"))
                   || (l > 8 && !strcmp(n + l - 8, ".seg.tmp"));
        if (ours) unlinkat(dirfd, n, 0);
    }
    closedir(d);
}

static int svcd_mkdirs(const char *path)
{
    char *p = strdup(path);
    if (!p) return -1;
    for (char *s = p + 1; *s; ++s) {
        if (*s != '/') continue;
        *s = 0;
        if (mkdir(p, 0777) != 0 && errno != EEXIST) {
            free(p);
            return -1;
        }
        *s = '/';
    }
    int r = (mkdir(p, 0777) == 0 || errno == EEXIST) ? 0 : -1;
    free(p);
    return r;
}

static char *svcd_map(size_t cap)
{
    void *p = mmap(NULL, cap, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | MAP_NORESERVE,
                   -1, 0);
    return p == MAP_FAILED ? NULL : (char *)p;
}

/* A log buffer for segment seq: a cache file if there is a cache, else
 * anonymous shared memory.  t: the time reached so far (the last seal's
 * t_last), the raw header's t_last until the first commit, so tail_at
 * gives it with 0 bytes committed.  Returns 0 or -1. */
static int svcd_buf_new(svcd_writer *w, svcd_buf *b, uint64_t seq, uint64_t t)
{
    b->map = NULL;
    b->fd = -1;
    if (w->cache.dirfd >= 0) {
        svcd_cache_evict(&w->cache, SVCD_RAW_HEAD + b->cap);
        int fd;
        char *p = (char *)svcd_cache_create(&w->cache, seq, b->cap, t, NULL, &fd);
        if (p) {
            b->map = p;
            b->maplen = SVCD_RAW_HEAD + svcd_cache_page_up(b->cap);
            b->fd = fd;
            b->file_seq = seq;
            b->base = p + SVCD_RAW_HEAD;
            return 0;
        }
        fprintf(stderr, "svcd: cannot add to the cache in %s (%s); going on without it\n",
                w->cache.dir, strerror(errno));
        svcd_cache_close(&w->cache);
    }
    b->base = svcd_map(b->cap);
    return b->base ? 0 : -1;
}

/* Drop the parent's mapping of a sealed cache buffer: the file stays */
static void svcd_buf_release(svcd_buf *b)
{
    if (!b->map) return;
    munmap(b->map, b->maplen);
    close(b->fd);
    b->map = NULL;
    b->base = NULL;
    b->fd = -1;
}

/* In the saver, after the segment is saved: the keyframe after the log,
 * page aligned, then DONE (or FAILED: then the cache file is the only
 * copy and is kept). */
static void svcd_buf_finish(svcd_buf *b, size_t len, const void *kf, size_t kflen, int failed)
{
    if (!b->map) return;
    svcd_raw_head *h = (svcd_raw_head *)b->map;
    uint64_t kf_off = SVCD_RAW_HEAD + svcd_cache_page_up(len);
    int ok = !kflen || pwrite(b->fd, kf, kflen, (off_t)kf_off) == (ssize_t)kflen;
    if (ok && ftruncate(b->fd, (off_t)(kf_off + kflen)) != 0) ok = 0;
    h->kf_off = kf_off;
    h->kf_len = ok ? kflen : 0;
    __atomic_store_n((uint32_t *)&h->state, failed ? SVCD_RAW_FAILED : SVCD_RAW_DONE,
                     __ATOMIC_RELEASE);
}

svcd_writer *svcd_writer_open(const char *dir, const svcd_writer_opts *opts, char *err,
                              size_t errlen)
{
    svcd_writer *w = (svcd_writer *)calloc(1, sizeof *w);
    if (!w) return NULL;
    if (opts)
        w->o = *opts;
    else
        svcd_writer_opts_default(&w->o);
    if (!w->o.segment_bytes) w->o.segment_bytes = (size_t)128 << 20;
    if (w->o.max_savers <= 0) w->o.max_savers = 2;
    if (w->o.zstd_level < 0) w->o.zstd_level = 1;
    w->zstd_ok = w->o.zstd_level > 0 && svcd_zstd_load() == 0;
    w->dirfd = -1;
    svcd_cache_none(&w->cache);
    w->last_seal_ms = svcd_now_ms();
    svcd_time_set(&w->seg_base, 0, 0, SVCD_EXP_NONE);

    if (svcd_mkdirs(dir) != 0) {
        svcd_seterr(err, errlen, "svcd: cannot create %s: %s", dir, strerror(errno));
        goto fail;
    }
    w->dirfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (w->dirfd < 0) {
        svcd_seterr(err, errlen, "svcd: cannot open %s: %s", dir, strerror(errno));
        goto fail;
    }
    svcd_clear_dir(w->dirfd);
    w->dir = strdup(dir);
    if (svcd_cache_writer_open(&w->cache, w->dirfd, dir) != 0) svcd_cache_close(&w->cache);

    svcd_ident_init(&w->id, dir, w->o.run, w->o.slice);
    if (svcd_ident_write(w->dirfd, &w->id) != 0) {
        svcd_seterr(err, errlen, "svcd: cannot write %s/ident: %s", dir, strerror(errno));
        goto fail;
    }
    {
        char ierr[512] = "";
        w->ix = svcd_index_open(w->o.index, ierr, sizeof ierr);
        if (w->ix && svcd_index_register(w->ix, &w->id, ierr, sizeof ierr) != 0) {
            /* Not there: no saver waits on it for the rest of the run */
            svcd_index_close(w->ix);
            w->ix = NULL;
        }
        svcd_ix_warn(w, ierr);
    }

    w->nbufs = w->o.max_savers + 1;
    w->bufs = (svcd_buf *)calloc((size_t)w->nbufs, sizeof *w->bufs);
    w->state = (volatile int *)svcd_map(4096);
    if (!w->bufs || !w->state) {
        svcd_seterr(err, errlen, "svcd: out of memory");
        goto fail;
    }
    /* Room for one segment plus the dump that crosses the limit; grows if
     * a single dump is bigger than that. */
    for (int i = 0; i < w->nbufs; ++i) {
        w->bufs[i].cap = svcd_cache_page_up(w->o.segment_bytes + ((size_t)16 << 20));
        w->bufs[i].fd = -1;
    }
    if (svcd_buf_new(w, &w->bufs[0], 0, 0) != 0) {
        svcd_seterr(err, errlen, "svcd: cannot map %zu bytes", w->bufs[0].cap);
        goto fail;
    }
    return w;
fail:
    svcd_index_close(w->ix);
    svcd_cache_close(&w->cache);
    if (w->dirfd >= 0) close(w->dirfd);
    if (w->state) munmap((void *)w->state, 4096);
    free(w->bufs);
    free(w->dir);
    free(w);
    return NULL;
}

static int svcd_write_file_atomic(int dirfd, const char *name, const void *a, size_t alen,
                                  const void *b, size_t blen, const void *c, size_t clen,
                                  int sync)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.tmp", name);
    int fd = openat(dirfd, tmp, O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return -1;
    int ok = svcd_write_all(fd, a, alen) == 0 && svcd_write_all(fd, b, blen) == 0
             && svcd_write_all(fd, c, clen) == 0 && (!sync || fdatasync(fd) == 0);
    ok = (close(fd) == 0) && ok;
    if (!ok || renameat(dirfd, tmp, dirfd, name) != 0) {
        unlinkat(dirfd, tmp, 0);
        return -1;
    }
    return 0;
}

int svcd_writer_set_unit(svcd_writer *w, uint32_t mul, int32_t exp)
{
    if (w->have_schema || !mul || exp < SVCD_UNIT_EXP_MIN || exp > SVCD_UNIT_EXP_MAX) return -1;
    w->unit_mul = mul;
    w->unit_exp = exp;
    return 0;
}

int svcd_writer_put_schema(svcd_writer *w, const char *dialect, const void *blob, size_t len)
{
    svcd_schema_head2 h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, SVCD_SCHEMA_MAGIC2, 8);
    h.version = SVCD_FORMAT_VERSION;
    h.dialect_len = (uint32_t)strlen(dialect);
    h.blob_len = len;
    h.blob_hash = svcd_hash(blob, len);
    h.head_len = (uint32_t)sizeof h;
    h.unit_mul = w->unit_mul;
    h.unit_exp = w->unit_mul ? w->unit_exp : 0;
    if (svcd_write_file_atomic(w->dirfd, "schema", &h, sizeof h, dialect, h.dialect_len, blob,
                               len, 1)
        != 0)
        return -1;
    w->have_schema = 1;
    /* An empty manifest, so the store is one before its first segment is
     * saved (readers, and viewers watching the manifest, follow it) */
    int mfd = openat(w->dirfd, "manifest", O_CREAT | O_WRONLY | O_CLOEXEC, 0666);
    if (mfd >= 0) close(mfd);
    size_t dl = strlen(dialect) < sizeof w->id.dialect ? strlen(dialect) : sizeof w->id.dialect - 1;
    memcpy(w->id.dialect, dialect, dl);
    w->id.dialect[dl] = 0;
    svcd_ident_write(w->dirfd, &w->id);
    if (w->ix) {
        char ierr[512] = "";
        if (svcd_index_schema(w->ix, &w->id, ierr, sizeof ierr) != 0) svcd_ix_warn(w, ierr);
    }
    return 0;
}

char *svcd_writer_log_begin(svcd_writer *w) { return w->bufs[w->cur].base; }
char *svcd_writer_log_limit(svcd_writer *w) { return w->bufs[w->cur].base + w->bufs[w->cur].cap; }
size_t svcd_writer_segment_bytes(const svcd_writer *w) { return w->o.segment_bytes; }

void svcd_writer_commit(svcd_writer *w, size_t used, uint64_t t)
{
    svcd_buf *b = &w->bufs[w->cur];
    if (!b->map) return;
    svcd_raw_head *h = (svcd_raw_head *)b->map;
    /* committed before t_last, both release: a reader that sees t_last
     * (read first, acquire) has the bytes of every step up to it */
    __atomic_store_n((uint64_t *)&h->committed, (uint64_t)used, __ATOMIC_RELEASE);
    __atomic_store_n((uint64_t *)&h->t_last, t, __ATOMIC_RELEASE);
}

/* 0 if base can be a segment's: an exponent of a segment unit, and within
 * the range every time of a store is in */
static int svcd_base_ok(const svcd_time *base)
{
    svcd_time z;
    return svcd_time_rescale(base, SVCD_EXP_MIN, &z) == 0 && !(z.hi >> 63) ? 0 : -1;
}

int svcd_writer_seg_time(svcd_writer *w, const svcd_time *base)
{
    if (w->seg_base.exp != SVCD_EXP_NONE || svcd_base_ok(base) != 0) return -1;
    svcd_time_set(&w->seg_base, base->lo, base->hi, base->exp);
    svcd_buf *b = &w->bufs[w->cur];
    if (b->map) {
        /* The base, then its exponent (release): a reader that finds bytes
         * committed in this segment loads the exponent after `committed`,
         * and the base after the exponent */
        svcd_raw_head *h = (svcd_raw_head *)b->map;
        __atomic_store_n((uint64_t *)&h->base_lo, base->lo, __ATOMIC_RELAXED);
        __atomic_store_n((uint64_t *)&h->base_hi, base->hi, __ATOMIC_RELAXED);
        __atomic_store_n((int32_t *)&h->time_exp, base->exp, __ATOMIC_RELEASE);
    }
    return 0;
}

int svcd_writer_due(svcd_writer *w, size_t used)
{
    if (used >= w->o.segment_bytes) return 1;
    if (!w->o.interval_ms || !used) return 0;
    return svcd_now_ms() - w->last_seal_ms >= w->o.interval_ms;
}

char *svcd_writer_grow(svcd_writer *w, char *writep, size_t need)
{
    svcd_buf *b = &w->bufs[w->cur];
    size_t used = (size_t)(writep - b->base);
    if (used + need <= b->cap) return writep;
    size_t ncap = b->cap * 2;
    while (ncap < used + need) ncap *= 2;
    if (b->map) {
        size_t nlen = SVCD_RAW_HEAD + ncap;
        void *p = ftruncate(b->fd, (off_t)nlen) == 0
                      ? mremap(b->map, b->maplen, nlen, MREMAP_MAYMOVE)
                      : MAP_FAILED;
        if (p == MAP_FAILED) {
            fprintf(stderr, "svcd: cannot grow log to %zu bytes: %s\n", ncap, strerror(errno));
            abort();
        }
        b->map = (char *)p;
        b->maplen = nlen;
        b->base = b->map + SVCD_RAW_HEAD;
        b->cap = ncap;
        return b->base + used;
    }
    void *p = mremap(b->base, b->cap, ncap, MREMAP_MAYMOVE);
    if (p == MAP_FAILED) {
        fprintf(stderr, "svcd: cannot grow log to %zu bytes: %s\n", ncap, strerror(errno));
        abort();
    }
    b->base = (char *)p;
    b->cap = ncap;
    return b->base + used;
}

/* One block: compressed when it helps, raw otherwise. */
static int svcd_put_block(int fd, uint32_t type, const void *raw, size_t n, int level,
                          int zstd_ok, uint64_t *total)
{
    svcd_block_head bh;
    memset(&bh, 0, sizeof bh);
    bh.type = type;
    bh.raw_len = n;
    bh.raw_hash = svcd_hash(raw, n);
    void *z = NULL;
    size_t zn = 0;
    if (zstd_ok && n > 64) {
        size_t cap = svcd_zstd_bound(n);
        z = malloc(cap);
        if (z) zn = svcd_zstd_compress(z, cap, raw, n, level);
    }
    int rc;
    if (zn && zn < n) {
        bh.codec = SVCD_CODEC_ZSTD;
        bh.stored_len = zn;
        rc = svcd_write_all(fd, &bh, sizeof bh) | svcd_write_all(fd, z, zn);
    } else {
        bh.codec = SVCD_CODEC_RAW;
        bh.stored_len = n;
        rc = svcd_write_all(fd, &bh, sizeof bh) | svcd_write_all(fd, raw, n);
    }
    *total += sizeof bh + bh.stored_len;
    free(z);
    return rc;
}

static int svcd_save_segment(svcd_writer *w, uint64_t seq, const char *log, size_t loglen,
                             const void *kf, size_t kflen, uint64_t t0, uint64_t t1,
                             svcd_time base)
{
    char name[32], tmp[40], line[160];
    snprintf(name, sizeof name, "%06llu.seg", (unsigned long long)seq);
    snprintf(tmp, sizeof tmp, "%s.tmp", name);
    int fd = openat(w->dirfd, tmp, O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return -1;

    svcd_seg_head h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, SVCD_SEG_MAGIC, 8);
    h.version = SVCD_FORMAT_VERSION;
    h.nblocks = kf ? 2 : 1;
    h.seq = seq;
    h.t_first = t0;
    h.t_last = t1;
    h.time_exp = base.exp;
    if (base.exp != SVCD_EXP_NONE) {
        h.base_lo = base.lo;
        h.base_hi = base.hi;
    }
    uint64_t total = sizeof h;
    int rc = svcd_write_all(fd, &h, sizeof h);
    if (kf) rc |= svcd_put_block(fd, SVCD_BLK_KEYFRAME, kf, kflen, w->o.zstd_level, w->zstd_ok, &total);
    rc |= svcd_put_block(fd, SVCD_BLK_LOG, log, loglen, w->o.zstd_level, w->zstd_ok, &total);
    svcd_seg_foot f;
    memcpy(f.magic, SVCD_FOOT_MAGIC, 8);
    total += sizeof f;
    f.total_len = total;
    rc |= svcd_write_all(fd, &f, sizeof f);
    if (w->o.sync) rc |= fdatasync(fd);
    rc |= close(fd);
    if (rc != 0 || renameat(w->dirfd, tmp, w->dirfd, name) != 0) {
        unlinkat(w->dirfd, tmp, 0);
        return -1;
    }
    int mfd = openat(w->dirfd, "manifest", O_CREAT | O_WRONLY | O_APPEND | O_CLOEXEC, 0666);
    if (mfd >= 0) {
        int n = snprintf(line, sizeof line, "%s %llu %llu %llu %zu %llu\n", name,
                         (unsigned long long)seq, (unsigned long long)t0,
                         (unsigned long long)t1, loglen, (unsigned long long)total);
        svcd_write_all(mfd, line, (size_t)n); /* one write: lines never interleave */
        close(mfd);
    }
    if (w->ix) {
        /* In the saver: a failure here is not the segment's */
        char ierr[256];
        svcd_index_segment(w->ix, &w->id, seq, t0, t1, total, ierr, sizeof ierr);
    }
    return 0;
}

void svcd_writer_set_seq(svcd_writer *w, uint64_t seq)
{
    if (seq > w->seq) w->seq = seq;
}

int svcd_writer_save_segment_at(svcd_writer *w, uint64_t seq, const void *log, size_t loglen,
                                const void *kf, size_t kflen, uint64_t t_first, uint64_t t_last,
                                const svcd_time *base)
{
    svcd_time b;
    svcd_time_set(&b, 0, 0, SVCD_EXP_NONE);
    if (base) {
        if (svcd_base_ok(base) != 0) return -1;
        svcd_time_set(&b, base->lo, base->hi, base->exp);
    }
    return svcd_save_segment(w, seq, (const char *)log, loglen, kf, kflen, t_first, t_last, b);
}

int svcd_writer_save_segment(svcd_writer *w, uint64_t seq, const void *log, size_t loglen,
                             const void *kf, size_t kflen, uint64_t t_first, uint64_t t_last)
{
    return svcd_writer_save_segment_at(w, seq, log, loglen, kf, kflen, t_first, t_last, NULL);
}

/* Collect finished savers; returns how many buffers are still saving. */
static int svcd_reap(svcd_writer *w)
{
    int busy = 0;
    for (int i = 0; i < w->nbufs; ++i) {
        svcd_buf *b = &w->bufs[i];
        if (!b->pid) continue;
        int st = w->state[i];
        if (st == SVCD_BUF_SAVING) {
            int ws;
            pid_t r = waitpid(b->pid, &ws, WNOHANG);
            if (r == b->pid && !(WIFEXITED(ws) && WEXITSTATUS(ws) == 0)) st = SVCD_BUF_FAILED;
            else if (r < 0 && errno == ECHILD) st = w->state[i]; /* reaped elsewhere */
            if (st == SVCD_BUF_SAVING) {
                ++busy;
                continue;
            }
        } else {
            waitpid(b->pid, NULL, WNOHANG);
        }
        if (st == SVCD_BUF_FAILED && !w->failed) {
            w->failed = 1;
            w->failed_seq = b->seq;
        }
        b->pid = 0;
        w->state[i] = SVCD_BUF_FREE;
    }
    return busy;
}

static void svcd_wait_one(svcd_writer *w, int i)
{
    svcd_buf *b = &w->bufs[i];
    while (b->pid && w->state[i] == SVCD_BUF_SAVING) {
        int ws;
        pid_t r = waitpid(b->pid, &ws, 0);
        if (r == b->pid) {
            if (!(WIFEXITED(ws) && WEXITSTATUS(ws) == 0)) w->state[i] = SVCD_BUF_FAILED;
            break;
        }
        if (r < 0 && errno == EINTR) continue;
        /* ECHILD: someone else reaped it; the done flag is the truth. */
        struct timespec ts = {0, 200000};
        nanosleep(&ts, NULL);
    }
    svcd_reap(w);
}

int svcd_writer_seal(svcd_writer *w, char *writep, uint64_t t_first, uint64_t t_last,
                     const void *kf, size_t kflen)
{
    int i = w->cur;
    svcd_buf *b = &w->bufs[i];
    size_t len = (size_t)(writep - b->base);
    w->t_end = t_last;
    /* The segment's base is taken here, by value (the saver gets it before
     * the fork), and the next segment starts without one.  Buffers that
     * are reused (no cache) never pass through svcd_buf_new(), so this is
     * the one place the pending base is reset. */
    const svcd_time base = w->seg_base;
    svcd_time_set(&w->seg_base, 0, 0, SVCD_EXP_NONE);
    if (len == 0) {
        /* Nothing to save: the buffer stays the open segment, and its
         * writer starts over in it (a base set for a log that never got a
         * byte is dropped with it) */
        if (b->map && base.exp != SVCD_EXP_NONE)
            __atomic_store_n((int32_t *)&((svcd_raw_head *)b->map)->time_exp,
                             (int32_t)SVCD_EXP_NONE, __ATOMIC_RELEASE);
        return 0;
    }
    if (w->o.interval_ms) w->last_seal_ms = svcd_now_ms();
    uint64_t seq = w->seq++;
    svcd_reap(w);
    if (b->map) {
        if (b->file_seq != seq && svcd_cache_rename(&w->cache, b->file_seq, seq) == 0)
            b->file_seq = seq;
        svcd_raw_head *h = (svcd_raw_head *)b->map;
        h->seq = b->file_seq;
        h->t_first = t_first;
        __atomic_store_n((uint64_t *)&h->committed, (uint64_t)len, __ATOMIC_RELEASE);
        __atomic_store_n((uint64_t *)&h->t_last, t_last, __ATOMIC_RELEASE);
        __atomic_store_n((uint32_t *)&h->state, (uint32_t)SVCD_RAW_SAVING, __ATOMIC_RELEASE);
    }

    /* Next buffer: a free one, else wait for the oldest saver. */
    int next = -1;
    for (int k = 1; k <= w->nbufs; ++k) {
        int j = (i + k) % w->nbufs;
        if (j != i && !w->bufs[j].pid) {
            next = j;
            break;
        }
    }
    if (next < 0) {
        uint64_t oldest = UINT64_MAX;
        for (int j = 0; j < w->nbufs; ++j)
            if (j != i && w->bufs[j].pid && w->bufs[j].seq < oldest) {
                oldest = w->bufs[j].seq;
                next = j;
            }
        svcd_wait_one(w, next);
    }

    pid_t pid = -1;
    if (!w->o.no_fork) {
        w->state[i] = SVCD_BUF_SAVING;
        pid = fork();
        if (pid == 0) {
            /* Child: only async-signal-safe-ish work plus malloc (glibc
             * resets its locks across fork) and zstd (own context). */
            int rc = svcd_save_segment(w, seq, b->base, len, kf, kflen, t_first, t_last, base);
            svcd_buf_finish(b, len, kf, kflen, rc != 0);
            w->state[i] = rc ? SVCD_BUF_FAILED : SVCD_BUF_DONE;
            _exit(rc ? 1 : 0);
        }
    }
    if (pid < 0) {
        /* No fork (or not wanted): save here. */
        w->state[i] = SVCD_BUF_FREE;
        int rc = svcd_save_segment(w, seq, b->base, len, kf, kflen, t_first, t_last, base);
        svcd_buf_finish(b, len, kf, kflen, rc != 0);
        if (rc != 0 && !w->failed) {
            w->failed = 1;
            w->failed_seq = seq;
        }
    } else {
        b->pid = pid;
        b->seq = seq;
    }
    svcd_buf_release(b); /* a cache file: the saver has its own mapping */

    svcd_buf *nb = &w->bufs[next];
    if (!nb->base) {
        if (svcd_buf_new(w, nb, w->seq, t_last) != 0) {
            fprintf(stderr, "svcd: cannot map %zu bytes\n", nb->cap);
            abort();
        }
    }
    w->cur = next;
    return 0;
}

/*----------------------------------------------------------------------
 * Control channel, writer half (README, Control channel; svcd_ctl.c has
 * the page helpers and the controllers' side)
 */
/* Bumped in every child forked after a writer took a control page, so
 * hold detects a forked copy without a getpid() system call per step */
static uint32_t svcd_fork_gen, svcd_fork_hooked;
static void svcd_fork_child(void) { __atomic_add_fetch(&svcd_fork_gen, 1, __ATOMIC_RELAXED); }

static int svcd_wctl_open(svcd_writer *w, const svcd_ctl_opts *o);

int svcd_writer_ctl_open(svcd_writer *w, const svcd_ctl_opts *o)
{
    if (w->ctl) return 0;
    const int rc = svcd_wctl_open(w, o);
    /* SVCD_RECORD needs the channel: without it every variable is
     * recorded, which is not what was asked for */
    const char *e = rc < 0 && !(o->flags & SVCD_CTL_OPT_NO_ENV) ? getenv("SVCD_RECORD") : NULL;
    static int warned;
    if (e && *e && strcmp(e, "all") && !warned) {
        const char *c = getenv("SVCD_CTL");
        warned = 1;
        fprintf(stderr, "svcd: SVCD_RECORD=%s: no control channel%s; every variable is recorded\n",
                e, c && !strcmp(c, "0") ? " (SVCD_CTL=0)" : "");
    }
    return rc;
}

static int svcd_wctl_open(svcd_writer *w, const svcd_ctl_opts *o)
{
    const char *e = getenv("SVCD_CTL");
    if (e && !strcmp(e, "0")) return -1;

    char keydir[PATH_MAX], bad[PATH_MAX];
    int kfd = svcd_cache_mkdirs_owned(w->dir, keydir, sizeof keydir, bad, sizeof bad);
    if (kfd < 0) {
        static int warned;
        if (!warned) {
            warned = 1;
            if (bad[0])
                fprintf(stderr, "svcd: no control channel: %s is not a directory of your own\n",
                        bad);
            else
                fprintf(stderr, "svcd: no control channel: cannot make its directory (%s)\n",
                        strerror(errno));
        }
        return -1;
    }

    /* The pointer must name the page absolutely (a relative
     * SVCD_CACHE_DIR would make it unreadable from anywhere else) */
    if (keydir[0] != '/') {
        char absdir[PATH_MAX];
        if (!realpath(keydir, absdir) || strlen(absdir) >= sizeof keydir) {
            fprintf(stderr, "svcd: no control channel: cannot resolve %s (%s)\n", keydir,
                    strerror(errno));
            close(kfd);
            return -1;
        }
        memcpy(keydir, absdir, strlen(absdir) + 1);
    }
    if (!__atomic_exchange_n(&svcd_fork_hooked, 1, __ATOMIC_ACQ_REL))
        pthread_atfork(NULL, NULL, svcd_fork_child);

    const uint32_t nunits = (o->caps & SVCD_CTL_CAP_SELECT) ? o->nunits : 0;
    const uint32_t sel_bytes = (uint32_t)(((uint64_t)nunits + 63) / 64 * 8);
    uint8_t *want = NULL, *want_tmp = NULL;
    if (nunits) {
        want = (uint8_t *)malloc(sel_bytes);
        want_tmp = (uint8_t *)malloc(sel_bytes);
        if (!want || !want_tmp) {
            free(want);
            free(want_tmp);
            close(kfd);
            fprintf(stderr, "svcd: no control channel: out of memory\n");
            return -1;
        }
    }
    const size_t len = svcd_ctl_page_size(nunits);
    unlinkat(kfd, "control.tmp", 0);
    int fd = openat(kfd, "control.tmp", O_CREAT | O_EXCL | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0644);
    void *map = MAP_FAILED;
    struct stat st;
    if (fd >= 0 && fchmod(fd, 0644) == 0 && ftruncate(fd, (off_t)len) == 0 && fstat(fd, &st) == 0)
        map = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        fprintf(stderr, "svcd: no control channel: cannot create %s/control.tmp (%s)\n", keydir,
                strerror(errno));
        if (fd >= 0) {
            close(fd);
            unlinkat(kfd, "control.tmp", 0);
        }
        close(kfd);
        free(want);
        free(want_tmp);
        return -1;
    }
    svcd_ctl_page *p = (svcd_ctl_page *)map;

    uint64_t nonce = w->cache.dirfd >= 0 ? w->cache.nonce : 0;
    if (!nonce) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        uint64_t seed[4] = {(uint64_t)ts.tv_sec, (uint64_t)ts.tv_nsec, (uint64_t)getpid(),
                            (uint64_t)(uintptr_t)w};
        nonce = svcd_hash(seed, sizeof seed) | 1;
    }

    /* Identity */
    memcpy(p->magic, SVCD_CTL_MAGIC, 8);
    p->version = SVCD_CTL_VERSION;
    /* SELECT only with something to select */
    p->caps = o->caps
              & (uint32_t)(SVCD_CTL_CAP_PAUSE | SVCD_CTL_CAP_STEP | SVCD_CTL_CAP_UNTIL
                           | SVCD_CTL_CAP_SEAL | SVCD_CTL_CAP_STOP | SVCD_CTL_CAP_TNEXT
                           | (nunits ? SVCD_CTL_CAP_SELECT : 0));
    p->nonce = nonce;
    p->pid = (int32_t)getpid();
    p->uid = (uint32_t)geteuid();
    p->time_mul = o->time_mul ? o->time_mul : 1;
    p->time_exp = o->time_exp;
    p->nunits = nunits;
    p->sel_off = SVCD_CTL_HEAD;
    p->sel_bytes = sel_bytes;
    p->sel_t = SVCD_T_UNKNOWN;
    if (nunits) {
        /* Every unit wanted and recorded (the bits past nunits stay 0) */
        uint8_t *pw = (uint8_t *)map + SVCD_CTL_HEAD, *pr = pw + sel_bytes;
        memset(want, 0, sel_bytes);
        for (uint32_t u = 0; u < nunits; ++u) want[u / 8] |= (uint8_t)(1u << (u % 8));
        memcpy(pw, want, sel_bytes);
        memcpy(pr, want, sel_bytes);
    }
    if (!w->bufs[w->cur].map || w->o.interval_ms) p->pflags |= SVCD_CTL_PF_SEAL_ON_PAUSE;
    p->pid_start = svcd_proc_start(p->pid);
    p->created_ns = svcd_realtime_ns();
    memcpy(p->dialect, w->id.dialect, strnlen(w->id.dialect, sizeof p->dialect - 1));
    gethostname(p->host, sizeof p->host - 1);

    w->ctl = p;
    w->ctl_len = len;
    w->ctl_dirfd = kfd;
    w->ctl_ino = (uint64_t)st.st_ino;
    w->ctl_nonce = nonce;
    w->fork_gen = __atomic_load_n(&svcd_fork_gen, __ATOMIC_RELAXED);
    w->poll.gen = &p->cmd_gen;
    w->poll.seen = 0;
    w->poll.armed = 0;
    w->mode = SVCD_CTL_RUN;
    w->until = SVCD_T_UNKNOWN;
    w->nunits = nunits;
    w->sel_bytes = sel_bytes;
    w->want = want;
    w->want_tmp = want_tmp;
    w->sel_seen = w->sel_applied = 0;
    w->sel_t = SVCD_T_UNKNOWN;

    /* SVCD_PAUSE=start | TIME */
    const int env = !(o->flags & SVCD_CTL_OPT_NO_ENV);
    if (env && (e = getenv("SVCD_PAUSE")) && *e) {
        uint64_t t;
        if (!strcmp(e, "start")) {
            w->paused = 1;
            w->cause = SVCD_CTL_C_START;
            w->poll.armed = 1;
        } else if (svcd_time_parse(e, p->time_mul, p->time_exp, &t) == 0) {
            w->mode = SVCD_CTL_UNTIL;
            w->until = t;
            w->poll.armed = 1;
        } else {
            char unit[32];
            svcd_time_format(1, p->time_mul, p->time_exp, unit, sizeof unit);
            fprintf(stderr,
                    "svcd: SVCD_PAUSE=%s is neither 'start' nor a whole number of %s units; "
                    "ignored\n",
                    e, unit);
        }
    }
    if (env && (e = getenv("SVCD_RECORD")) && *e && strcmp(e, "all")) {
        if (!nunits)
            fprintf(stderr, "svcd: SVCD_RECORD=%s: this writer cannot change what it records; "
                            "ignored\n", e);
        else if (strcmp(e, "none"))
            fprintf(stderr, "svcd: SVCD_RECORD=%s is neither 'none' nor 'all'; ignored\n", e);
        else {
            /* Nothing wanted: the first hold returns SELECT, which turns
             * every unit off after the first step */
            w->record_none = 1;
            memset(want, 0, sel_bytes);
            memset((uint8_t *)map + SVCD_CTL_HEAD, 0, sel_bytes);
            w->sel_pending = 1;
            w->poll.armed = 1;
        }
    }

    /* The initial status */
    p->state = SVCD_CTL_RUNNING;
    p->t_next = SVCD_T_UNKNOWN;
    p->until = w->mode == SVCD_CTL_UNTIL ? w->until : SVCD_T_UNKNOWN;
    p->seq = w->seq;
    p->changed_ns = p->created_ns;

    int ok = renameat(kfd, "control.tmp", kfd, "control") == 0;
    close(fd);
    char page[PATH_MAX + 16];
    snprintf(page, sizeof page, "%s/control", keydir);
    if (ok) ok = svcd_ctl_write_pointer(w->dirfd, nonce, p->pid, p->uid, page) == 0;
    if (!ok) {
        fprintf(stderr, "svcd: no control channel: cannot publish %s (%s)\n", page,
                strerror(errno));
        unlinkat(kfd, "control.tmp", 0);
        unlinkat(kfd, "control", 0);
        munmap(map, len);
        close(kfd);
        w->ctl = NULL;
        free(w->want);
        free(w->want_tmp);
        w->want = w->want_tmp = NULL;
        w->nunits = w->sel_bytes = 0;
        w->sel_pending = 0;
        return -1;
    }
    return 0;
}

const svcd_ctl_poll *svcd_writer_ctl_poll(const svcd_writer *w)
{
    return w->ctl ? &w->poll : NULL;
}

void svcd_writer_ctl_enter(svcd_writer *w)
{
    if (w->ctl) __atomic_store_n(&w->inhold, 1, __ATOMIC_SEQ_CST);
}

void svcd_writer_ctl_end_cause(svcd_writer *w, int cause)
{
    if (!w->close_cause) w->close_cause = cause;
}

/* hold's every return: after this store the writer may be freed */
static int svcd_wctl_ret(svcd_writer *w, int r)
{
    __atomic_store_n(&w->inhold, 0, __ATOMIC_SEQ_CST);
    return r;
}

static uint64_t svcd_wctl_until(const svcd_writer *w)
{
    if (w->mode == SVCD_CTL_UNTIL || (w->paused && w->cause == SVCD_CTL_C_UNTIL)) return w->until;
    return SVCD_T_UNKNOWN;
}

/* Publish the status if it differs from what is on the page.  While
 * running, the time alone (and steps_left) is not a change: no publish
 * per step. */
static void svcd_wctl_sync(svcd_writer *w, uint32_t state, uint32_t cause, uint64_t t,
                           uint64_t t_hold, uint64_t t_next)
{
    svcd_ctl_page *p = w->ctl;
    const uint64_t left = w->mode == SVCD_CTL_STEP ? w->budget : 0;
    const uint64_t until = svcd_wctl_until(w);
    int same = p->state == state && p->cause == cause && p->cmd_acked == w->cmd_seen
               && p->seal_acked == w->seal_ack && p->sel_applied == w->sel_applied
               && p->sel_t == w->sel_t && p->st_flags == w->st_flags && p->until == until
               && p->by_pid == w->by_pid && p->by_flags == w->by_flags;
    if (same && state != SVCD_CTL_RUNNING)
        same = p->t == t && p->t_hold == t_hold && p->t_next == t_next && p->steps_left == left
               && p->seq == w->seq;
    if (same) return;
    const int changed = p->state != state || p->cause != cause;
    const uint32_t s = p->st_seq;
    __atomic_store_n(&p->st_seq, s + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    p->state = state;
    p->cause = cause;
    p->cmd_acked = w->cmd_seen;
    p->sel_applied = w->sel_applied;
    p->sel_t = w->sel_t;
    p->seal_acked = w->seal_ack;
    p->st_flags = w->st_flags;
    p->t = t;
    p->t_hold = t_hold;
    p->t_next = t_next;
    p->steps_left = left;
    p->until = until;
    p->seq = w->seq;
    if (changed) p->changed_ns = svcd_realtime_ns();
    p->by_pid = w->by_pid;
    p->by_flags = w->by_flags;
    __atomic_store_n(&p->st_seq, s + 2, __ATOMIC_RELEASE);
    __atomic_add_fetch(&p->st_gen, 1, __ATOMIC_RELEASE);
    svcd_futex_wake(&p->st_gen);
}

/* Take in what controllers wrote since the last look (seqlock on cmd_gen) */
static void svcd_wctl_take(svcd_writer *w)
{
    svcd_ctl_page *p = w->ctl;
    uint32_t s1, cmd_seq, cmd, flags, seal_gen, sel_gen;
    uint64_t arg, ctl_start;
    int32_t ctl_pid;
    for (;;) {
        s1 = __atomic_load_n(&p->cmd_gen, __ATOMIC_ACQUIRE);
        if (s1 == w->poll.seen) return;
        if (s1 & 1) {
            /* being written, or a controller died writing: wait for it to
             * move (the next controller repairs it) */
            w->poll.seen = s1;
            return;
        }
        cmd_seq = p->cmd_seq;
        cmd = p->cmd;
        flags = p->cmd_flags;
        arg = p->arg;
        ctl_pid = p->ctl_pid;
        ctl_start = p->ctl_start;
        seal_gen = p->seal_gen;
        sel_gen = p->sel_gen;
        /* want[] under the same seqlock, only when it changed */
        if (w->nunits && sel_gen != w->sel_seen)
            memcpy(w->want_tmp, (const uint8_t *)p + SVCD_CTL_HEAD, w->sel_bytes);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&p->cmd_gen, __ATOMIC_RELAXED) == s1) break;
    }
    w->poll.seen = s1;
    if (seal_gen != w->seal_seen) {
        w->seal_seen = seal_gen;
        w->seal_pending = 1;
    }
    if (w->nunits && sel_gen != w->sel_seen) {
        uint8_t *t = w->want;
        w->want = w->want_tmp;
        w->want_tmp = t;
        w->sel_seen = sel_gen;
        w->sel_pending = 1;
    }
    if (cmd_seq == w->cmd_seen) return;
    w->cmd_seen = cmd_seq;
    w->by_pid = ctl_pid;
    w->by_flags = flags;
    w->lease_pid = (flags & SVCD_CTL_F_LEASE) ? ctl_pid : 0;
    w->lease_start = (flags & SVCD_CTL_F_LEASE) ? ctl_start : 0;
    w->st_flags &= ~(uint32_t)SVCD_CTL_SF_LOST;
    w->sealed_this_pause = 0;
    switch (cmd) {
    case SVCD_CTL_RUN:
        w->mode = SVCD_CTL_RUN;
        w->paused = 0;
        if (flags & SVCD_CTL_F_SEAL) w->seal_pending = 1;
        break;
    case SVCD_CTL_PAUSE:
        /* While paused (any cause): an acked no-op; cause, t_hold and
         * until stay as they are */
        if (!(p->caps & SVCD_CTL_CAP_PAUSE) || w->paused) break;
        w->mode = SVCD_CTL_RUN;
        w->paused = 1;
        w->cause = SVCD_CTL_C_PAUSE;
        break;
    case SVCD_CTL_STEP:
        if (!(p->caps & SVCD_CTL_CAP_STEP) || !arg) break;
        w->mode = SVCD_CTL_STEP;
        w->budget = arg;
        w->paused = 0;
        w->fresh = 1; /* the step in progress does not count */
        break;
    case SVCD_CTL_UNTIL:
        if (!(p->caps & SVCD_CTL_CAP_UNTIL)) break;
        w->mode = SVCD_CTL_UNTIL;
        w->until = arg;
        w->paused = 0;
        break;
    case SVCD_CTL_STOP:
        if (p->caps & SVCD_CTL_CAP_STOP) w->stop_pending = 1;
        break;
    default:
        break;
    }
}

static void svcd_wctl_lost(svcd_writer *w)
{
    fprintf(stderr, "svcd: the viewer that set this (pid %ld) is gone; running on\n",
            (long)w->lease_pid);
    w->lease_pid = 0;
    w->mode = SVCD_CTL_RUN;
    w->paused = 0;
    w->st_flags |= SVCD_CTL_SF_LOST;
}

/* A STEP or UNTIL reached its end: pause, unless its sender held a lease
 * and is gone */
static void svcd_wctl_pause_by(svcd_writer *w, int cause)
{
    if (w->lease_pid && !svcd_pid_alive(w->lease_pid, w->lease_start)) {
        svcd_wctl_lost(w);
        return;
    }
    w->paused = 1;
    w->cause = cause;
    w->mode = SVCD_CTL_RUN;
}

int svcd_writer_ctl_hold(svcd_writer *w, uint64_t t, uint64_t t_next, int (*stopped)(void *),
                         void *arg)
{
    svcd_ctl_page *p = w->ctl;
    if (!p) return svcd_wctl_ret(w, SVCD_HOLD_GO);
    if (__atomic_load_n(&svcd_fork_gen, __ATOMIC_RELAXED) != w->fork_gen
        && (int32_t)getpid() != p->pid) {
        /* A forked copy (a saver, NVC_FORK_AT): never act on the page */
        w->poll.gen = &w->zero;
        w->poll.seen = 0;
        w->poll.armed = 0;
        return svcd_wctl_ret(w, SVCD_HOLD_GO);
    }
    for (;;) {
        if (__atomic_load_n(&w->closing, __ATOMIC_SEQ_CST))
            return svcd_wctl_ret(w, SVCD_HOLD_GONE);
        svcd_wctl_take(w);
        if (w->sel_pending) {
            /* The caller applies want[], commits through t, calls
             * svcd_writer_ctl_selected() and holds again (at the same t:
             * no step is counted twice) */
            w->sel_pending = 0;
            return svcd_wctl_ret(w, SVCD_HOLD_SELECT);
        }
        if (w->stop_pending) {
            w->close_cause = SVCD_CTL_C_STOPPED;
            w->st_flags |= SVCD_CTL_SF_STOPPING;
            w->paused = 0;
            w->poll.armed = 1; /* STOP again at every step until the run ends */
            svcd_wctl_sync(w, SVCD_CTL_RUNNING, 0, t, t, t_next);
            return svcd_wctl_ret(w, SVCD_HOLD_STOP);
        }
        if (w->seal_pending) {
            w->seal_pending = 0;
            w->seal_ack = w->seal_seen; /* published with the next status */
            return svcd_wctl_ret(w, SVCD_HOLD_SEAL);
        }

        /* Budgets: a step counts once, however often hold is called for it */
        if (!w->have_last || t != w->last_t) {
            w->last_t = t;
            w->have_last = 1;
            if (w->mode == SVCD_CTL_STEP && !w->paused && !w->fresh && --w->budget == 0)
                svcd_wctl_pause_by(w, SVCD_CTL_C_STEPS);
        }
        /* A condition, not a count: also when it is taken in at this t */
        if (w->mode == SVCD_CTL_UNTIL && !w->paused
            && (t_next != SVCD_T_UNKNOWN ? t_next > w->until : t >= w->until))
            svcd_wctl_pause_by(w, SVCD_CTL_C_UNTIL);
        w->fresh = 0;

        if (!w->paused) {
            w->poll.armed = w->mode != SVCD_CTL_RUN;
            w->sealed_this_pause = 0;
            w->pause_published = 0;
            svcd_wctl_sync(w, SVCD_CTL_RUNNING, 0, t, t, t_next);
            return svcd_wctl_ret(w, SVCD_HOLD_GO);
        }

        /* Paused at t */
        uint64_t t_hold = t;
        if (w->cause == SVCD_CTL_C_UNTIL && t <= w->until && t_next != SVCD_T_UNKNOWN
            && t_next > w->until)
            t_hold = w->until; /* nothing happens before t_next */
        if (!w->pause_published) {
            w->pause_published = 1;
            w->paused_ms = svcd_now_ms();
            if (w->cause == SVCD_CTL_C_START && !w->start_said) {
                w->start_said = 1;
                fprintf(stderr, "svcd: %s: paused at the start (svcd run %s)\n", w->id.path,
                        w->id.path);
            }
        }
        svcd_wctl_sync(w, SVCD_CTL_PAUSED, (uint32_t)w->cause, t, t_hold, t_next);

        /* Seal on pause: at once for an explicit --seal; lazily, after
         * 500 ms, for readers that see only sealed segments */
        if (!w->bufs[w->cur].map && !(p->pflags & SVCD_CTL_PF_SEAL_ON_PAUSE))
            __atomic_or_fetch(&p->pflags, (uint32_t)SVCD_CTL_PF_SEAL_ON_PAUSE, __ATOMIC_RELAXED);
        if (!w->sealed_this_pause
            && ((w->by_flags & SVCD_CTL_F_SEAL)
                || ((p->pflags & SVCD_CTL_PF_SEAL_ON_PAUSE)
                    && svcd_now_ms() - w->paused_ms >= 500))) {
            w->sealed_this_pause = 1;
            return svcd_wctl_ret(w, SVCD_HOLD_SEAL);
        }

        svcd_futex_wait(&p->cmd_gen, w->poll.seen, 100);
        if (__atomic_load_n(&w->closing, __ATOMIC_SEQ_CST))
            return svcd_wctl_ret(w, SVCD_HOLD_GONE);
        const int stop_now = stopped && stopped(arg);
        if (__atomic_load_n(&w->closing, __ATOMIC_SEQ_CST)) /* stopped() may block */
            return svcd_wctl_ret(w, SVCD_HOLD_GONE);
        if (stop_now) {
            /* The simulator's own stop path (Ctrl-C) runs from here */
            w->close_cause = SVCD_CTL_C_INTERRUPTED;
            w->paused = 0;
            w->mode = SVCD_CTL_RUN;
            w->poll.armed = 0;
            w->st_flags |= SVCD_CTL_SF_STOPPING;
            svcd_wctl_sync(w, SVCD_CTL_RUNNING, 0, t, t, t_next);
            return svcd_wctl_ret(w, SVCD_HOLD_GO);
        }
        if (w->lease_pid && !svcd_pid_alive(w->lease_pid, w->lease_start)) {
            svcd_wctl_lost(w);
            w->poll.armed = 0;
            w->sealed_this_pause = 0;
            w->pause_published = 0;
            svcd_wctl_sync(w, SVCD_CTL_RUNNING, 0, t, t, t_next);
            return svcd_wctl_ret(w, SVCD_HOLD_GO);
        }
        /* a command (or the tick): look again */
    }
}

const uint8_t *svcd_writer_ctl_want(const svcd_writer *w, uint32_t *nunits)
{
    if (nunits) *nunits = w->ctl ? w->nunits : 0;
    return w->ctl && w->nunits ? w->want : NULL;
}

void svcd_writer_ctl_selected(svcd_writer *w, uint64_t t)
{
    svcd_ctl_page *p = w->ctl;
    if (!p || !w->nunits) return;
    if (__atomic_load_n(&svcd_fork_gen, __ATOMIC_RELAXED) != w->fork_gen
        && (int32_t)getpid() != p->pid)
        return; /* a forked copy */
    /* The recorded set goes on the page before the publish of sel_applied
     * (the next hold's), which controllers read with acquire ordering */
    uint8_t *rec = (uint8_t *)p + SVCD_CTL_HEAD + w->sel_bytes;
    int changed = 0;
    for (uint32_t i = 0; i < w->sel_bytes; ++i)
        if (__atomic_load_n(&rec[i], __ATOMIC_RELAXED) != w->want[i]) {
            __atomic_store_n(&rec[i], w->want[i], __ATOMIC_RELAXED);
            changed = 1;
        }
    /* (waiters wake either way; the time is that of the last change) */
    w->sel_applied = w->sel_seen;
    if (changed) w->sel_t = t;
}

int svcd_writer_ctl_initially(const svcd_writer *w, uint32_t unit)
{
    return !(w->ctl && w->record_none && unit < w->nunits);
}

/* At close, after the savers: CLOSED, wake and release a paused thread,
 * take the page and the pointer away.  1: a thread is still in hold after
 * 2 s; then the page and the writer stay allocated (leaked) under it. */
static int svcd_wctl_close(svcd_writer *w, int rc)
{
    svcd_ctl_page *p = w->ctl;
    if (!p) return 0;
    int leak = 0;
    if ((int32_t)getpid() == p->pid) {
        __atomic_store_n(&w->closing, 1, __ATOMIC_SEQ_CST);
        svcd_futex_wake(&p->cmd_gen);
        /* A thread paused in hold returns GONE within one wake (or its
         * 100 ms tick); only then is it safe to write the status (one
         * writer) and unmap */
        struct timespec t0, now;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        while (__atomic_load_n(&w->inhold, __ATOMIC_SEQ_CST)) {
            clock_gettime(CLOCK_MONOTONIC, &now);
            if ((now.tv_sec - t0.tv_sec) * 1000 + (now.tv_nsec - t0.tv_nsec) / 1000000 >= 2000)
                break;
            struct timespec ts = {0, 1000000};
            nanosleep(&ts, NULL);
        }
        leak = __atomic_load_n(&w->inhold, __ATOMIC_SEQ_CST) != 0;
        if (!leak) {
            const uint64_t t = w->t_end > w->last_t ? w->t_end : w->last_t;
            w->paused = 0;
            w->mode = SVCD_CTL_RUN;
            svcd_wctl_sync(w, SVCD_CTL_CLOSED,
                           (uint32_t)(w->close_cause ? w->close_cause
                                      : rc               ? SVCD_CTL_C_FAILED
                                                         : SVCD_CTL_C_FINISHED),
                           t, t, SVCD_T_UNKNOWN);
            svcd_futex_wake(&p->cmd_gen);
        }
        /* Only our own files: a newer run of the store may have replaced
         * them (the store through its fd: the process may have changed
         * directory since svcd_writer_open) */
        struct stat st;
        if (fstatat(w->ctl_dirfd, "control", &st, AT_SYMLINK_NOFOLLOW) == 0
            && (uint64_t)st.st_ino == w->ctl_ino)
            unlinkat(w->ctl_dirfd, "control", 0);
        svcd_ctl_where where;
        if (svcd_ctl_where_at(w->dirfd, &where) == 0 && where.nonce == w->ctl_nonce
            && where.pid == p->pid)
            unlinkat(w->dirfd, "ctl", 0);
        if (leak)
            fprintf(stderr, "svcd: a thread is still paused in %s; its control page and "
                            "writer stay allocated\n", w->id.path);
    }
    close(w->ctl_dirfd);
    w->ctl_dirfd = -1;
    if (leak) return 1; /* w->ctl stays: the thread in hold reads it */
    munmap((void *)p, w->ctl_len);
    w->ctl = NULL;
    return 0;
}

int svcd_writer_close(svcd_writer *w, char *err, size_t errlen)
{
    if (!w) return 0;
    for (int i = 0; i < w->nbufs; ++i) svcd_wait_one(w, i);
    int rc = 0;
    if (w->failed) {
        svcd_seterr(err, errlen, "svcd: saving segment %llu in %s failed",
                    (unsigned long long)w->failed_seq, w->dir);
        rc = -1;
    }
    w->id.end = (uint64_t)time(NULL);
    snprintf(w->id.state, sizeof w->id.state, "%s", rc ? "failed" : "done");
    svcd_ident_write(w->dirfd, &w->id);
    if (w->ix) {
        char ierr[512] = "";
        if (svcd_index_finish(w->ix, &w->id, ierr, sizeof ierr) != 0) svcd_ix_warn(w, ierr);
        svcd_index_close(w->ix);
    }
    const int leak = svcd_wctl_close(w, rc);
    for (int i = 0; i < w->nbufs; ++i) {
        svcd_buf *b = &w->bufs[i];
        if (b->map) {
            /* The open buffer: never sealed, so not a segment */
            svcd_cache_unlink(&w->cache, b->file_seq);
            svcd_buf_release(b);
        } else if (b->base) {
            munmap(b->base, b->cap);
        }
    }
    svcd_cache_close(&w->cache);
    munmap((void *)w->state, 4096);
    close(w->dirfd);
    w->dirfd = -1;
    if (leak) return rc; /* a thread still in hold reads w and w->bufs[] */
    free(w->want);
    free(w->want_tmp);
    free(w->bufs);
    free(w->dir);
    free(w);
    return rc;
}
