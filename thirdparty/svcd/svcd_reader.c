/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * Reader: the files are the truth.  Segments are found by listing the
 * directory, not from the manifest.
 */
#include "svcd.h"
#include "svcd_internal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

struct svcd_store {
    char *dir;
    int dirfd;
    char *dialect;
    void *schema;
    size_t schema_len;
    svcd_seg_info *segs;
    size_t nsegs;
    svcd_cache cache; /* dirfd -1: none */
    int cache_tried;
    uint64_t map_stats[3]; /* from the cache, decompressed into it, into memory (atomic) */
};

/* A mapped (or, without a cache, loaded) segment */
struct svcd_view {
    void *map;
    size_t maplen;
    void *log_heap, *kf_heap;
};

static int svcd_seg_cmp(const void *a, const void *b)
{
    uint64_t x = ((const svcd_seg_info *)a)->seq, y = ((const svcd_seg_info *)b)->seq;
    return x < y ? -1 : x > y;
}

/* Header, footer and block table of one segment file. */
static int svcd_scan_seg(int dirfd, const char *name, svcd_seg_info *si)
{
    int fd = openat(dirfd, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    struct stat st;
    svcd_seg_head h;
    svcd_seg_foot f;
    int rc = -1;
    if (fstat(fd, &st) != 0 || (uint64_t)st.st_size < sizeof h + sizeof f) goto out;
    if (svcd_read_all(fd, &h, sizeof h, 0) || memcmp(h.magic, SVCD_SEG_MAGIC, 8)) goto out;
    if (svcd_read_all(fd, &f, sizeof f, (uint64_t)st.st_size - sizeof f)
        || memcmp(f.magic, SVCD_FOOT_MAGIC, 8) || f.total_len != (uint64_t)st.st_size)
        goto out;
    memset(si, 0, sizeof *si);
    si->seq = h.seq;
    si->t_first = h.t_first;
    si->t_last = h.t_last;
    si->file_bytes = (uint64_t)st.st_size;
    {
        uint64_t off = sizeof h;
        for (uint32_t b = 0; b < h.nblocks; ++b) {
            svcd_block_head bh;
            if (svcd_read_all(fd, &bh, sizeof bh, off)) goto out;
            if (bh.type == SVCD_BLK_LOG) {
                si->log_raw = bh.raw_len;
                si->log_stored = bh.stored_len;
            } else if (bh.type == SVCD_BLK_KEYFRAME) {
                si->kf_raw = bh.raw_len;
                si->kf_stored = bh.stored_len;
            }
            off += sizeof bh + bh.stored_len;
            if (off > (uint64_t)st.st_size - sizeof f) goto out;
        }
    }
    rc = 0;
out:
    close(fd);
    return rc;
}

svcd_store *svcd_store_open(const char *dir, char *err, size_t errlen)
{
    svcd_store *s = (svcd_store *)calloc(1, sizeof *s);
    if (!s) return NULL;
    s->dirfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (s->dirfd < 0) {
        svcd_seterr(err, errlen, "svcd: cannot open %s: %s", dir, strerror(errno));
        free(s);
        return NULL;
    }
    s->dir = strdup(dir);

    int fd = openat(s->dirfd, "schema", O_RDONLY | O_CLOEXEC);
    svcd_schema_head h;
    if (fd < 0 || svcd_read_all(fd, &h, sizeof h, 0) || memcmp(h.magic, SVCD_SCHEMA_MAGIC, 8)) {
        svcd_seterr(err, errlen, "svcd: %s/schema missing or not a schema", dir);
        if (fd >= 0) close(fd);
        svcd_store_close(s);
        return NULL;
    }
    s->dialect = (char *)calloc(1, h.dialect_len + 1);
    s->schema = malloc(h.blob_len ? h.blob_len : 1);
    s->schema_len = h.blob_len;
    if (!s->dialect || !s->schema || svcd_read_all(fd, s->dialect, h.dialect_len, sizeof h)
        || svcd_read_all(fd, s->schema, h.blob_len, sizeof h + h.dialect_len)
        || svcd_hash(s->schema, h.blob_len) != h.blob_hash) {
        svcd_seterr(err, errlen, "svcd: %s/schema is damaged", dir);
        close(fd);
        svcd_store_close(s);
        return NULL;
    }
    close(fd);

    /* Opened here, not on first use: threads of one reader share it */
    if (svcd_cache_reader_open(&s->cache, s->dirfd, s->dir) != 0) svcd_cache_close(&s->cache);
    s->cache_tried = 1;
    if (svcd_store_rescan(s) < 0) {
        svcd_seterr(err, errlen, "svcd: cannot list %s", dir);
        svcd_store_close(s);
        return NULL;
    }
    return s;
}

int svcd_store_rescan(svcd_store *s)
{
    int dfd = dup(s->dirfd);
    DIR *d = dfd >= 0 ? fdopendir(dfd) : NULL;
    if (!d) {
        if (dfd >= 0) close(dfd);
        return -1;
    }
    size_t before = s->nsegs, n = 0, cap = 0;
    svcd_seg_info *segs = NULL;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 5 || strcmp(e->d_name + l - 4, ".seg")) continue;
        svcd_seg_info si;
        uint64_t seq = strtoull(e->d_name, NULL, 10);
        /* Known segments are not read again */
        const svcd_seg_info *k = NULL;
        if (before) {
            size_t lo = 0, hi = before;
            while (lo < hi) {
                size_t mid = (lo + hi) / 2;
                if (s->segs[mid].seq < seq) lo = mid + 1;
                else hi = mid;
            }
            if (lo < before && s->segs[lo].seq == seq) k = &s->segs[lo];
        }
        if (k) si = *k;
        else if (svcd_scan_seg(s->dirfd, e->d_name, &si)) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            segs = (svcd_seg_info *)realloc(segs, cap * sizeof *segs);
        }
        segs[n++] = si;
    }
    closedir(d);
    if (n) qsort(segs, n, sizeof *segs, svcd_seg_cmp);
    free(s->segs);
    s->segs = segs;
    s->nsegs = n;
    return n > before ? (int)(n - before) : 0;
}

void svcd_store_close(svcd_store *s)
{
    if (!s) return;
    if (s->cache_tried) svcd_cache_close(&s->cache);
    if (s->dirfd >= 0) close(s->dirfd);
    free(s->dir);
    free(s->dialect);
    free(s->schema);
    free(s->segs);
    free(s);
}

const char *svcd_store_dialect(const svcd_store *s) { return s->dialect; }
const void *svcd_store_schema(const svcd_store *s, size_t *len)
{
    *len = s->schema_len;
    return s->schema;
}
size_t svcd_store_nsegs(const svcd_store *s) { return s->nsegs; }
const svcd_seg_info *svcd_store_seg(const svcd_store *s, size_t i)
{
    return i < s->nsegs ? &s->segs[i] : NULL;
}

static int svcd_load_block_into(int fd, const svcd_block_head *bh, uint64_t off, void *dst,
                                char *err, size_t errlen, const char *name);

static int svcd_load_block(int fd, const svcd_block_head *bh, uint64_t off, void **out,
                           size_t *outlen, char *err, size_t errlen, const char *name)
{
    void *raw = malloc(bh->raw_len ? bh->raw_len : 1);
    if (!raw) {
        svcd_seterr(err, errlen, "svcd: out of memory");
        return -1;
    }
    if (svcd_load_block_into(fd, bh, off, raw, err, errlen, name)) {
        free(raw);
        return -1;
    }
    *out = raw;
    if (outlen) *outlen = bh->raw_len;
    return 0;
}

static int svcd_load_block_into(int fd, const svcd_block_head *bh, uint64_t off, void *raw,
                                char *err, size_t errlen, const char *name)
{
    if (bh->codec == SVCD_CODEC_RAW) {
        if (bh->stored_len != bh->raw_len || svcd_read_all(fd, raw, bh->raw_len, off)) goto bad;
    } else if (bh->codec == SVCD_CODEC_ZSTD) {
        void *z = malloc(bh->stored_len ? bh->stored_len : 1);
        int r = !z || svcd_read_all(fd, z, bh->stored_len, off)
                || svcd_zstd_decompress(raw, bh->raw_len, z, bh->stored_len);
        free(z);
        if (r) goto bad;
    } else {
        goto bad;
    }
    if (svcd_hash(raw, bh->raw_len) != bh->raw_hash) goto bad;
    return 0;
bad:
    svcd_seterr(err, errlen, "svcd: %s: block %u damaged or undecodable", name, bh->type);
    return -1;
}

int svcd_store_load(svcd_store *s, size_t i, void **log, size_t *loglen, void **kf,
                    size_t *kflen, char *err, size_t errlen)
{
    if (log) *log = NULL;
    if (kf) *kf = NULL;
    if (kflen) *kflen = 0;
    if (i >= s->nsegs) {
        svcd_seterr(err, errlen, "svcd: no segment %zu", i);
        return -1;
    }
    char name[32];
    snprintf(name, sizeof name, "%06llu.seg", (unsigned long long)s->segs[i].seq);
    int fd = openat(s->dirfd, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        svcd_seterr(err, errlen, "svcd: cannot open %s/%s", s->dir, name);
        return -1;
    }
    svcd_seg_head h;
    int rc = -1;
    if (svcd_read_all(fd, &h, sizeof h, 0)) goto out;
    {
        uint64_t off = sizeof h;
        for (uint32_t b = 0; b < h.nblocks; ++b) {
            svcd_block_head bh;
            if (svcd_read_all(fd, &bh, sizeof bh, off)) goto out;
            off += sizeof bh;
            if (bh.type == SVCD_BLK_LOG && log) {
                if (svcd_load_block(fd, &bh, off, log, loglen, err, errlen, name)) goto out;
            } else if (bh.type == SVCD_BLK_KEYFRAME && kf) {
                if (svcd_load_block(fd, &bh, off, kf, kflen, err, errlen, name)) goto out;
            }
            off += bh.stored_len;
        }
    }
    rc = 0;
out:
    if (rc) {
        if (log && *log) { free(*log); *log = NULL; }
        if (kf && *kf) { free(*kf); *kf = NULL; }
        if (err && !*err) svcd_seterr(err, errlen, "svcd: cannot read %s/%s", s->dir, name);
    }
    close(fd);
    return rc;
}

int svcd_store_check(svcd_store *s, char *err, size_t errlen)
{
    for (size_t i = 0; i < s->nsegs; ++i) {
        if (s->segs[i].seq != i) {
            svcd_seterr(err, errlen, "svcd: %s: segment %zu missing", s->dir, i);
            return -1;
        }
        void *log, *kf;
        if (svcd_store_load(s, i, &log, NULL, &kf, NULL, err, errlen)) return -1;
        free(log);
        free(kf);
    }
    return 0;
}

/*----------------------------------------------------------------------
 * Mapped segments, through the cache of decompressed segments
 */
static svcd_cache *svcd_store_cache(svcd_store *s)
{
    return s->cache.dirfd >= 0 ? &s->cache : NULL;
}

static void svcd_view_out(const svcd_view *v, const svcd_raw_head *h, const void **log,
                          size_t *loglen, const void **kf, size_t *kflen)
{
    const char *base = (const char *)v->map;
    if (log) *log = base + h->log_off;
    if (loglen) *loglen = (size_t)h->committed;
    if (kf) *kf = h->kf_len ? base + h->kf_off : NULL;
    if (kflen) *kflen = (size_t)h->kf_len;
}

/* Decompress segment i into a new cache file and map it */
static svcd_view *svcd_cache_fill(svcd_store *s, svcd_cache *c, size_t i, char *err,
                                  size_t errlen)
{
    const svcd_seg_info *si = &s->segs[i];
    char name[32];
    snprintf(name, sizeof name, "%06llu.seg", (unsigned long long)si->seq);
    int sfd = openat(s->dirfd, name, O_RDONLY | O_CLOEXEC);
    if (sfd < 0) return NULL;
    size_t kf_off = SVCD_RAW_HEAD + svcd_cache_page_up(si->log_raw);
    size_t cap = kf_off - SVCD_RAW_HEAD + si->kf_raw;
    svcd_cache_evict(c, SVCD_RAW_HEAD + cap);
    int fd;
    char tmpname[64];
    char *p = (char *)svcd_cache_create(c, si->seq, cap, 0, tmpname, &fd);
    if (!p) {
        close(sfd);
        return NULL;
    }
    size_t maplen = SVCD_RAW_HEAD + svcd_cache_page_up(cap);
    svcd_raw_head *h = (svcd_raw_head *)p;
    svcd_seg_head sh;
    int ok = svcd_read_all(sfd, &sh, sizeof sh, 0) == 0;
    uint64_t off = sizeof sh;
    for (uint32_t b = 0; ok && b < sh.nblocks; ++b) {
        svcd_block_head bh;
        if (svcd_read_all(sfd, &bh, sizeof bh, off)) {
            ok = 0;
            break;
        }
        off += sizeof bh;
        if (bh.type == SVCD_BLK_LOG && bh.raw_len == si->log_raw)
            ok = !svcd_load_block_into(sfd, &bh, off, p + SVCD_RAW_HEAD, err, errlen, name);
        else if (bh.type == SVCD_BLK_KEYFRAME && bh.raw_len == si->kf_raw)
            ok = !svcd_load_block_into(sfd, &bh, off, p + kf_off, err, errlen, name);
        off += bh.stored_len;
    }
    close(sfd);
    if (ok) {
        h->t_first = si->t_first;
        h->t_last = si->t_last;
        h->committed = si->log_raw;
        h->kf_off = kf_off;
        h->kf_len = si->kf_raw;
        h->from_reader = 1;
        h->state = SVCD_RAW_DONE;
        ok = ftruncate(fd, (off_t)(kf_off + si->kf_raw)) == 0 && svcd_cache_publish(c, tmpname, si->seq) == 0;
    }
    close(fd);
    if (!ok) {
        munmap(p, maplen);
        unlinkat(c->dirfd, tmpname, 0);
        return NULL;
    }
    svcd_view *v = (svcd_view *)calloc(1, sizeof *v);
    if (!v) {
        munmap(p, maplen);
        return NULL;
    }
    v->map = p;
    v->maplen = maplen;
    return v;
}

int svcd_store_map(svcd_store *s, size_t i, const void **log, size_t *loglen, const void **kf,
                   size_t *kflen, svcd_view **vp, char *err, size_t errlen)
{
    *vp = NULL;
    if (i >= s->nsegs) {
        svcd_seterr(err, errlen, "svcd: no segment %zu", i);
        return -1;
    }
    const svcd_seg_info *si = &s->segs[i];
    svcd_cache *c = svcd_store_cache(s);
    if (c) {
        size_t len;
        void *p = svcd_cache_map(c, si->seq, &len);
        if (p) {
            const svcd_raw_head *h = (const svcd_raw_head *)p;
            uint32_t st = __atomic_load_n((const uint32_t *)&h->state, __ATOMIC_ACQUIRE);
            /* SAVING: the log is whole but the keyframe is not there yet */
            int good = h->committed == si->log_raw
                       && (st == SVCD_RAW_DONE ? h->kf_len == si->kf_raw
                                               : st == SVCD_RAW_SAVING && !kf);
            if (good && h->log_off + h->committed <= len
                && (!h->kf_len || h->kf_off + h->kf_len <= len)) {
                svcd_view *v = (svcd_view *)calloc(1, sizeof *v);
                if (v) {
                    v->map = p;
                    v->maplen = len;
                    svcd_view_out(v, h, log, loglen, kf, kflen);
                    *vp = v;
                    __atomic_add_fetch(&s->map_stats[0], 1, __ATOMIC_RELAXED);
                    return 0;
                }
            }
            munmap(p, len);
        }
        svcd_view *v = svcd_cache_fill(s, c, i, err, errlen);
        if (v) {
            svcd_view_out(v, (const svcd_raw_head *)v->map, log, loglen, kf, kflen);
            *vp = v;
            __atomic_add_fetch(&s->map_stats[1], 1, __ATOMIC_RELAXED);
            return 0;
        }
        if (err && *err) return -1; /* damaged, not just no room */
    }
    /* No cache (or no room in it): read into memory */
    svcd_view *v = (svcd_view *)calloc(1, sizeof *v);
    if (!v) return -1;
    if (svcd_store_load(s, i, log ? &v->log_heap : NULL, loglen, kf ? &v->kf_heap : NULL, kflen,
                        err, errlen)) {
        free(v);
        return -1;
    }
    if (log) *log = v->log_heap;
    if (kf) *kf = v->kf_heap;
    *vp = v;
    __atomic_add_fetch(&s->map_stats[2], 1, __ATOMIC_RELAXED);
    return 0;
}

void svcd_store_map_stats(const svcd_store *s, uint64_t out[3])
{
    memcpy(out, s->map_stats, sizeof s->map_stats);
}

int svcd_store_map_open(svcd_store *s, uint64_t *seq, const void **log, size_t *log_cap,
                        const volatile uint64_t **committed, const volatile uint32_t **state,
                        svcd_view **vp)
{
    *vp = NULL;
    svcd_cache *c = svcd_store_cache(s);
    if (!c) return -1;
    uint64_t next = s->nsegs ? s->segs[s->nsegs - 1].seq + 1 : 0;
    /* The writer may have sealed a few more since the last rescan */
    for (int k = 0; k < 8; ++k, ++next) {
        size_t len;
        void *p = svcd_cache_map(c, next, &len);
        if (!p) return -1;
        const svcd_raw_head *h = (const svcd_raw_head *)p;
        if (h->state == SVCD_RAW_OPEN || h->state == SVCD_RAW_SAVING) {
            svcd_view *v = (svcd_view *)calloc(1, sizeof *v);
            if (!v) {
                munmap(p, len);
                return -1;
            }
            v->map = p;
            v->maplen = len;
            *seq = next;
            *log = (const char *)p + h->log_off;
            *log_cap = len - (size_t)h->log_off;
            *committed = &h->committed;
            *state = &h->state;
            *vp = v;
            return 0;
        }
        munmap(p, len);
    }
    return -1;
}

int svcd_store_tail(svcd_store *s, uint64_t *seq, uint64_t *committed)
{
    const void *log;
    size_t cap;
    const volatile uint64_t *c;
    const volatile uint32_t *st;
    svcd_view *v;
    if (svcd_store_map_open(s, seq, &log, &cap, &c, &st, &v)) return -1;
    *committed = __atomic_load_n((const uint64_t *)c, __ATOMIC_ACQUIRE);
    svcd_view_release(v);
    return 0;
}

int svcd_store_tail_at(svcd_store *s, uint64_t *seq, uint64_t *committed, uint64_t *t_last)
{
    const void *log;
    size_t cap;
    const volatile uint64_t *c;
    const volatile uint32_t *st;
    svcd_view *v;
    if (svcd_store_map_open(s, seq, &log, &cap, &c, &st, &v)) return -1;
    const svcd_raw_head *h = (const svcd_raw_head *)v->map;
    /* The writer stores committed, then t_last (both release): read
     * t_last first, so that the bytes of every step up to it are in
     * committed (which can be ahead of it by a step, never behind) */
    *t_last = __atomic_load_n((const uint64_t *)&h->t_last, __ATOMIC_ACQUIRE);
    *committed = __atomic_load_n((const uint64_t *)c, __ATOMIC_ACQUIRE);
    svcd_view_release(v);
    return 0;
}

void svcd_view_release(svcd_view *v)
{
    if (!v) return;
    if (v->map) munmap(v->map, v->maplen);
    free(v->log_heap);
    free(v->kf_heap);
    free(v);
}
