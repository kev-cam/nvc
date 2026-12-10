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
 * anonymous shared memory.  Returns 0 or -1. */
static int svcd_buf_new(svcd_writer *w, svcd_buf *b, uint64_t seq)
{
    b->map = NULL;
    b->fd = -1;
    if (w->cache.dirfd >= 0) {
        svcd_cache_evict(&w->cache, SVCD_RAW_HEAD + b->cap);
        int fd;
        char *p = (char *)svcd_cache_create(&w->cache, seq, b->cap, NULL, &fd);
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
    if (svcd_buf_new(w, &w->bufs[0], 0) != 0) {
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

int svcd_writer_put_schema(svcd_writer *w, const char *dialect, const void *blob, size_t len)
{
    svcd_schema_head h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, SVCD_SCHEMA_MAGIC, 8);
    h.version = SVCD_FORMAT_VERSION;
    h.dialect_len = (uint32_t)strlen(dialect);
    h.blob_len = len;
    h.blob_hash = svcd_hash(blob, len);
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
    h->t_last = t;
    __atomic_store_n((uint64_t *)&h->committed, (uint64_t)used, __ATOMIC_RELEASE);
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
                             const void *kf, size_t kflen, uint64_t t0, uint64_t t1)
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

int svcd_writer_save_segment(svcd_writer *w, uint64_t seq, const void *log, size_t loglen,
                             const void *kf, size_t kflen, uint64_t t_first, uint64_t t_last)
{
    return svcd_save_segment(w, seq, (const char *)log, loglen, kf, kflen, t_first, t_last);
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
    if (len == 0) return 0;
    if (w->o.interval_ms) w->last_seal_ms = svcd_now_ms();
    uint64_t seq = w->seq++;
    svcd_reap(w);
    if (b->map) {
        if (b->file_seq != seq && svcd_cache_rename(&w->cache, b->file_seq, seq) == 0)
            b->file_seq = seq;
        svcd_raw_head *h = (svcd_raw_head *)b->map;
        h->seq = b->file_seq;
        h->t_first = t_first;
        h->t_last = t_last;
        __atomic_store_n((uint64_t *)&h->committed, (uint64_t)len, __ATOMIC_RELEASE);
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
            int rc = svcd_save_segment(w, seq, b->base, len, kf, kflen, t_first, t_last);
            svcd_buf_finish(b, len, kf, kflen, rc != 0);
            w->state[i] = rc ? SVCD_BUF_FAILED : SVCD_BUF_DONE;
            _exit(rc ? 1 : 0);
        }
    }
    if (pid < 0) {
        /* No fork (or not wanted): save here. */
        w->state[i] = SVCD_BUF_FREE;
        int rc = svcd_save_segment(w, seq, b->base, len, kf, kflen, t_first, t_last);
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
        if (svcd_buf_new(w, nb, w->seq) != 0) {
            fprintf(stderr, "svcd: cannot map %zu bytes\n", nb->cap);
            abort();
        }
    }
    w->cur = next;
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
    free(w->bufs);
    free(w->dir);
    free(w);
    return rc;
}
