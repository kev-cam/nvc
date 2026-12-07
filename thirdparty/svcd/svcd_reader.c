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

    int dfd = dup(s->dirfd);
    DIR *d = dfd >= 0 ? fdopendir(dfd) : NULL;
    if (!d) {
        svcd_seterr(err, errlen, "svcd: cannot list %s", dir);
        svcd_store_close(s);
        return NULL;
    }
    size_t cap = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 5 || strcmp(e->d_name + l - 4, ".seg")) continue;
        svcd_seg_info si;
        if (svcd_scan_seg(s->dirfd, e->d_name, &si)) continue;
        if (s->nsegs == cap) {
            cap = cap ? cap * 2 : 64;
            s->segs = (svcd_seg_info *)realloc(s->segs, cap * sizeof *s->segs);
        }
        s->segs[s->nsegs++] = si;
    }
    closedir(d);
    if (s->nsegs) qsort(s->segs, s->nsegs, sizeof *s->segs, svcd_seg_cmp);
    return s;
}

void svcd_store_close(svcd_store *s)
{
    if (!s) return;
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

static int svcd_load_block(int fd, const svcd_block_head *bh, uint64_t off, void **out,
                           size_t *outlen, char *err, size_t errlen, const char *name)
{
    void *raw = malloc(bh->raw_len ? bh->raw_len : 1);
    if (!raw) {
        svcd_seterr(err, errlen, "svcd: out of memory");
        return -1;
    }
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
    *out = raw;
    if (outlen) *outlen = bh->raw_len;
    return 0;
bad:
    svcd_seterr(err, errlen, "svcd: %s: block %u damaged or undecodable", name, bh->type);
    free(raw);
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
