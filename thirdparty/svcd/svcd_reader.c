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
    /* Every segment file, by number: segs[0 .. nfiles).  The store's
     * segments are the first nsegs of them: 0, 1, ... up to the first
     * number that is missing, so that index i is segment i (savers can
     * finish out of order: a file after a gap is no segment until the gap
     * is filled) */
    svcd_seg_info *segs;
    size_t nsegs;
    size_t nfiles;
    svcd_cache cache; /* dirfd -1: none */
    int cache_tried;
    uint64_t map_stats[3]; /* from the cache, decompressed into it, into memory (atomic) */
    uint32_t format;       /* of the schema: 1 or 2 */
    uint32_t unit_mul;     /* the store unit; 0: not declared */
    int32_t unit_exp;
    /* Segment files left out by the last scan because their head does not
     * fit the schema (svcd_store_check names the first) */
    size_t nbad;
    char bad_name[32];
    uint32_t bad_version;
    int bad_why; /* SVCD_SCAN_FORMAT or SVCD_SCAN_UNIT */
};

/* A mapped (or, without a cache, loaded) segment */
struct svcd_view {
    void *map;
    size_t maplen;
    void *log_heap, *kf_heap;
    /* A saved segment's time base never changes: copied in.  The open
     * segment's is read from the writer's header at each call. */
    svcd_time base; /* exp SVCD_EXP_NONE: none */
    int open;
};

enum { SVCD_SCAN_FORMAT = 1, SVCD_SCAN_UNIT = 2 };

static int svcd_seg_cmp(const void *a, const void *b)
{
    uint64_t x = ((const svcd_seg_info *)a)->seq, y = ((const svcd_seg_info *)b)->seq;
    return x < y ? -1 : x > y;
}

/* Header, footer and block table of one segment file of a format `format`
 * store.  0, -1 (not a whole segment: a saver may still be writing it), or
 * SVCD_SCAN_*: a whole segment whose head does not fit the schema (*version:
 * the head's). */
static int svcd_scan_seg(int dirfd, const char *name, uint32_t format, svcd_seg_info *si,
                         uint32_t *version)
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
    *version = h.version;
    if (h.version != format) {
        rc = SVCD_SCAN_FORMAT;
        goto out;
    }
    memset(si, 0, sizeof *si);
    si->seq = h.seq;
    si->t_first = h.t_first;
    si->t_last = h.t_last;
    si->file_bytes = (uint64_t)st.st_size;
    si->version = h.version;
    si->time_exp = SVCD_EXP_NONE;
    if (h.version >= 2 && h.time_exp != SVCD_EXP_NONE) {
        /* Format 1 heads have reserved words here, whatever they hold */
        if (h.time_exp < SVCD_EXP_MIN || h.time_exp > SVCD_EXP_MAX) {
            rc = SVCD_SCAN_UNIT;
            goto out;
        }
        si->base_lo = h.base_lo;
        si->base_hi = h.base_hi;
        si->time_exp = h.time_exp;
    }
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
    /* The first 32 bytes are the same in every format; magic and version
     * (the first 16) say which */
    svcd_schema_head2 h;
    struct stat st;
    memset(&h, 0, sizeof h);
    if (fd < 0 || svcd_read_all(fd, &h, 16, 0)
        || (memcmp(h.magic, SVCD_SCHEMA_MAGIC, 8) && memcmp(h.magic, SVCD_SCHEMA_MAGIC2, 8))) {
        svcd_seterr(err, errlen, "svcd: %s/schema missing or not a schema", dir);
        goto fail;
    }
    {
        const int two = !memcmp(h.magic, SVCD_SCHEMA_MAGIC2, 8);
        if (two ? h.version < 2 : h.version != 1) {
            svcd_seterr(err, errlen, "svcd: %s/schema: format %d magic with version %u (damaged)",
                        dir, two ? 2 : 1, h.version);
            goto fail;
        }
        if (h.version > SVCD_FORMAT_VERSION) {
            svcd_seterr(err, errlen,
                        "svcd: %s is a format %u store; this svcd reads formats %d to %d "
                        "(update svcd)",
                        dir, h.version, SVCD_FORMAT_MIN, SVCD_FORMAT_VERSION);
            goto fail;
        }
        /* Format 2 takes the head's length from the file, so that a later
         * format can grow it */
        size_t head = two ? sizeof(svcd_schema_head2) : sizeof(svcd_schema_head);
        if (svcd_read_all(fd, &h, head, 0) || fstat(fd, &st) != 0) goto damaged;
        if (!two) {
            h.head_len = (uint32_t)sizeof(svcd_schema_head);
            h.unit_mul = 0;
            h.unit_exp = 0;
        } else if (h.head_len < sizeof(svcd_schema_head2)
                   || (h.unit_mul
                       && (h.unit_exp < SVCD_UNIT_EXP_MIN || h.unit_exp > SVCD_UNIT_EXP_MAX)))
            goto damaged;
        if ((uint64_t)h.head_len + h.dialect_len > (uint64_t)st.st_size
            || h.blob_len > (uint64_t)st.st_size - h.head_len - h.dialect_len)
            goto damaged;
    }
    s->format = h.version;
    s->unit_mul = h.unit_mul;
    s->unit_exp = h.unit_exp;
    s->dialect = (char *)calloc(1, (size_t)h.dialect_len + 1);
    s->schema = malloc(h.blob_len ? h.blob_len : 1);
    s->schema_len = h.blob_len;
    if (!s->dialect || !s->schema || svcd_read_all(fd, s->dialect, h.dialect_len, h.head_len)
        || svcd_read_all(fd, s->schema, h.blob_len, (uint64_t)h.head_len + h.dialect_len)
        || svcd_hash(s->schema, h.blob_len) != h.blob_hash)
        goto damaged;
    close(fd);
    fd = -1;

    /* Opened here, not on first use: threads of one reader share it */
    if (svcd_cache_reader_open(&s->cache, s->dirfd, s->dir) != 0) svcd_cache_close(&s->cache);
    s->cache_tried = 1;
    if (svcd_store_rescan(s) < 0) {
        svcd_seterr(err, errlen, "svcd: cannot list %s", dir);
        goto fail;
    }
    return s;
damaged:
    svcd_seterr(err, errlen, "svcd: %s/schema is damaged", dir);
fail:
    if (fd >= 0) close(fd);
    svcd_store_close(s);
    return NULL;
}

int svcd_store_rescan(svcd_store *s)
{
    int dfd = dup(s->dirfd);
    DIR *d = dfd >= 0 ? fdopendir(dfd) : NULL;
    if (!d) {
        if (dfd >= 0) close(dfd);
        return -1;
    }
    /* The duplicate shares the directory's offset with every earlier scan,
     * which left it at the end */
    rewinddir(d);
    const size_t before = s->nsegs, known = s->nfiles;
    size_t n = 0, cap = 0, nbad = 0, dense = 0;
    svcd_seg_info *segs = NULL;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 5 || strcmp(e->d_name + l - 4, ".seg")) continue;
        svcd_seg_info si;
        uint32_t version = 0;
        int why;
        uint64_t seq = strtoull(e->d_name, NULL, 10);
        /* Known segments are not read again */
        const svcd_seg_info *k = NULL;
        if (known) {
            size_t lo = 0, hi = known;
            while (lo < hi) {
                size_t mid = (lo + hi) / 2;
                if (s->segs[mid].seq < seq) lo = mid + 1;
                else hi = mid;
            }
            if (lo < known && s->segs[lo].seq == seq) k = &s->segs[lo];
        }
        if (k) si = *k;
        else if ((why = svcd_scan_seg(s->dirfd, e->d_name, s->format, &si, &version)) != 0) {
            /* Left out; one that is whole but does not fit the schema is
             * also counted, the lowest name kept for svcd_store_check */
            if (why > 0) {
                if (!nbad || strcmp(e->d_name, s->bad_name) < 0) {
                    snprintf(s->bad_name, sizeof s->bad_name, "%.31s", e->d_name);
                    s->bad_version = version;
                    s->bad_why = why;
                }
                ++nbad;
            }
            continue;
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            segs = (svcd_seg_info *)realloc(segs, cap * sizeof *segs);
        }
        segs[n++] = si;
    }
    closedir(d);
    if (n) qsort(segs, n, sizeof *segs, svcd_seg_cmp);
    /* The segments: as far as the numbers are 0, 1, ... with none missing */
    while (dense < n && segs[dense].seq == dense) ++dense;
    free(s->segs);
    s->segs = segs;
    s->nsegs = dense;
    s->nfiles = n;
    s->nbad = nbad;
    return dense > before ? (int)(dense - before) : 0;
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
int svcd_store_format(const svcd_store *s) { return (int)s->format; }
int svcd_store_unit(const svcd_store *s, uint32_t *mul, int32_t *exp)
{
    if (!s->unit_mul) return -1;
    if (mul) *mul = s->unit_mul;
    if (exp) *exp = s->unit_exp;
    return 0;
}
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
size_t svcd_store_gap(const svcd_store *s, uint64_t *missing)
{
    if (missing) *missing = s->nsegs;
    return s->nfiles - s->nsegs;
}
size_t svcd_store_nfiles(const svcd_store *s) { return s->nfiles; }
const svcd_seg_info *svcd_store_file(const svcd_store *s, size_t i)
{
    return i < s->nfiles ? &s->segs[i] : NULL;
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
    if (s->nbad) {
        if (s->bad_why == SVCD_SCAN_FORMAT)
            svcd_seterr(err, errlen, "svcd: %s: %s has format %u, the schema says %u", s->dir,
                        s->bad_name, s->bad_version, s->format);
        else
            svcd_seterr(err, errlen, "svcd: %s: %s is damaged (no such segment time unit)",
                        s->dir, s->bad_name);
        return -1;
    }
    /* (the segments stop at the first number that has no file) */
    if (s->nfiles > s->nsegs) {
        svcd_seterr(err, errlen, "svcd: %s: segment %zu missing", s->dir, s->nsegs);
        return -1;
    }
    for (size_t i = 0; i < s->nsegs; ++i) {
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
        /* The saved segment's time base (none for a format 1 segment,
         * whose head would read as 1 s ticks) */
        h->base_lo = si->base_lo;
        h->base_hi = si->base_hi;
        h->time_exp = si->time_exp;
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
    svcd_time_set(&v->base, si->base_lo, si->base_hi, si->time_exp);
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
                    svcd_time_set(&v->base, si->base_lo, si->base_hi, si->time_exp);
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
    svcd_time_set(&v->base, si->base_lo, si->base_hi, si->time_exp);
    *vp = v;
    __atomic_add_fetch(&s->map_stats[2], 1, __ATOMIC_RELAXED);
    return 0;
}

int svcd_view_base(const svcd_view *v, svcd_time *base)
{
    if (!v->open) {
        if (v->base.exp == SVCD_EXP_NONE) return -1;
        *base = v->base;
        return 0;
    }
    /* The open segment: from the writer's header now.  Its exponent is
     * stored (release) after the base and before the first `committed`
     * with bytes, so a caller that has loaded committed > 0 gets the base
     * of those bytes.  A format 1 writer has none. */
    const svcd_raw_head *h = (const svcd_raw_head *)v->map;
    if (h->version < 2) return -1;
    int32_t e = __atomic_load_n((const int32_t *)&h->time_exp, __ATOMIC_ACQUIRE);
    if (e < SVCD_EXP_MIN || e > SVCD_EXP_MAX) return -1; /* SVCD_EXP_NONE: not set yet */
    uint64_t lo = __atomic_load_n((const uint64_t *)&h->base_lo, __ATOMIC_RELAXED);
    uint64_t hi = __atomic_load_n((const uint64_t *)&h->base_hi, __ATOMIC_RELAXED);
    svcd_time_set(base, lo, hi, e);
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
    /* From the first number that is not a segment here.  The writer may
     * have sealed a few more since the last rescan; and where segment
     * files are listed after a gap (savers finish out of order, or save
     * without a cache file) the search goes on past them, a number with
     * no cache file skipped. */
    uint64_t next = s->nsegs;
    const uint64_t top = s->nfiles ? s->segs[s->nfiles - 1].seq + 1 : 0;
    for (int k = 0; next < top || k < 8; ++next) {
        size_t len;
        void *p = svcd_cache_map(c, next, &len);
        if (next >= top) ++k;
        if (!p) {
            if (next < top) continue;
            return -1;
        }
        const svcd_raw_head *h = (const svcd_raw_head *)p;
        if (h->state == SVCD_RAW_OPEN || h->state == SVCD_RAW_SAVING) {
            svcd_view *v = (svcd_view *)calloc(1, sizeof *v);
            if (!v) {
                munmap(p, len);
                return -1;
            }
            v->map = p;
            v->maplen = len;
            v->open = 1;
            svcd_time_set(&v->base, 0, 0, SVCD_EXP_NONE);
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

void svcd_store_unsaved_free(svcd_unsaved *segs, size_t n)
{
    for (size_t i = 0; i < n; ++i) svcd_view_release(segs[i].v);
    free(segs);
}

int svcd_store_unsaved(svcd_store *s, svcd_unsaved **segs, size_t *n)
{
    *segs = NULL;
    *n = 0;
    for (int tries = 0; tries < 16; ++tries) {
        svcd_cache *c = svcd_store_cache(s);
        svcd_unsaved *u = NULL;
        size_t nu = 0, cap = 0;
        /* open: the look ends with the open segment.  again: the writer
         * grew a buffer under the look. */
        int open = 0, again = 0, oom = 0;
        for (uint64_t k = s->nsegs; c && !open; ++k) {
            size_t len;
            void *p = svcd_cache_map(c, k, &len);
            if (!p) break;
            const svcd_raw_head *h = (const svcd_raw_head *)p;
            uint32_t st = __atomic_load_n((const uint32_t *)&h->state, __ATOMIC_ACQUIRE);
            uint64_t t = 0, cm = 0;
            if (st == SVCD_RAW_OPEN) {
                /* The writer stores committed, then t_last (both
                 * release): t_last first, so that the bytes of every
                 * step up to it are in committed.  At a seal the state
                 * is stored last: still open after the two, they are an
                 * open segment's */
                t = __atomic_load_n((const uint64_t *)&h->t_last, __ATOMIC_ACQUIRE);
                cm = __atomic_load_n((const uint64_t *)&h->committed, __ATOMIC_ACQUIRE);
                st = __atomic_load_n((const uint32_t *)&h->state, __ATOMIC_ACQUIRE);
            }
            if (st != SVCD_RAW_OPEN) {
                /* (sealed: both are as the seal left them) */
                cm = __atomic_load_n((const uint64_t *)&h->committed, __ATOMIC_ACQUIRE);
                t = __atomic_load_n((const uint64_t *)&h->t_last, __ATOMIC_ACQUIRE);
            }
            int ok = !h->from_reader && h->log_off <= len;
            if (ok && st == SVCD_RAW_DONE) {
                /* Saved.  After a number that is not, its file is in the
                 * listing behind the segments; if it is not there the
                 * listing is old (or the file is gone: then what the
                 * cache has of it is not the store's) */
                const svcd_seg_info *si = NULL;
                for (size_t i = s->nsegs; i < s->nfiles && !si; ++i)
                    if (s->segs[i].seq == k) si = &s->segs[i];
                ok = si && si->log_raw == cm;
            } else if (ok)
                ok = st == SVCD_RAW_OPEN || st == SVCD_RAW_SAVING;
            if (ok && cm > len - h->log_off) {
                /* (the writer grew the buffer: map it again) */
                ok = 0;
                again = 1;
            }
            svcd_view *v = ok ? (svcd_view *)calloc(1, sizeof *v) : NULL;
            if (ok && nu == cap) {
                const size_t ncap = cap ? cap * 2 : 4;
                svcd_unsaved *nw = (svcd_unsaved *)realloc(u, ncap * sizeof *u);
                if (nw) {
                    u = nw;
                    cap = ncap;
                }
            }
            if (ok && (!v || nu == cap)) {
                free(v);
                ok = 0;
                oom = 1;
            }
            if (!ok) {
                munmap(p, len);
                break;
            }
            v->map = p;
            v->maplen = len;
            v->open = 1; /* the base is the header's */
            svcd_time_set(&v->base, 0, 0, SVCD_EXP_NONE);
            memset(&u[nu], 0, sizeof u[nu]);
            u[nu].seq = k;
            u[nu].committed = cm;
            u[nu].t_last = t;
            u[nu].state = st;
            u[nu].log = (const char *)p + h->log_off;
            u[nu].v = v;
            ++nu;
            open = st == SVCD_RAW_OPEN;
        }
        if (oom) {
            svcd_store_unsaved_free(u, nu);
            return -1;
        }
        if (!again) {
            if (open) {
                *segs = u;
                *n = nu;
                return 0;
            }
            /* No open one after them: the writer is between two
             * segments or has ended (and may have saved these), or the
             * look stopped at a saved one that is not listed.  If the
             * listing is what it was, this is the look */
            const size_t files = s->nfiles;
            const int more = svcd_store_rescan(s);
            if (more < 0) {
                svcd_store_unsaved_free(u, nu);
                return -1;
            }
            if (more == 0 && s->nfiles == files) {
                *segs = u;
                *n = nu;
                return 0;
            }
        }
        svcd_store_unsaved_free(u, nu);
    }
    return 1;
}

void svcd_view_release(svcd_view *v)
{
    if (!v) return;
    if (v->map) munmap(v->map, v->maplen);
    free(v->log_heap);
    free(v->kf_heap);
    free(v);
}
