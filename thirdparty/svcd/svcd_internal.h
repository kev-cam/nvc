/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * On-disk layout.  All integers little-endian (the writer's native order;
 * readers on big-endian hosts are not supported yet).
 *
 *   <store>/schema        svcd_schema_head, dialect name, blob
 *   <store>/NNNNNN.seg    svcd_seg_head, blocks, svcd_seg_foot
 *   <store>/manifest      one text line per segment, in completion order
 *
 * A block is svcd_block_head followed by stored_len bytes.  Readers skip
 * block types they do not know.  A segment without a valid footer is
 * ignored (a saver that died part way leaves only a .tmp file anyway).
 */
#ifndef SVCD_INTERNAL_H
#define SVCD_INTERNAL_H

#include <stdint.h>
#include <stddef.h>

#define SVCD_SCHEMA_MAGIC "SVCDSCH1"
#define SVCD_SEG_MAGIC "SVCDSEG1"
#define SVCD_FOOT_MAGIC "SVCDEND1"

typedef struct svcd_schema_head {
    char magic[8];
    uint32_t version;
    uint32_t dialect_len; /* bytes of dialect name that follow, no NUL */
    uint64_t blob_len;
    uint64_t blob_hash;
} svcd_schema_head;

typedef struct svcd_seg_head {
    char magic[8];
    uint32_t version;
    uint32_t nblocks;
    uint64_t seq;
    uint64_t t_first;
    uint64_t t_last;
    uint64_t reserved[3];
} svcd_seg_head; /* 64 bytes */

enum { SVCD_BLK_KEYFRAME = 1, SVCD_BLK_LOG = 2 };
enum { SVCD_CODEC_RAW = 0, SVCD_CODEC_ZSTD = 1 };

typedef struct svcd_block_head {
    uint32_t type;
    uint32_t codec;
    uint64_t raw_len;
    uint64_t stored_len;
    uint64_t raw_hash;
    uint64_t reserved;
} svcd_block_head; /* 40 bytes */

typedef struct svcd_seg_foot {
    char magic[8];
    uint64_t total_len; /* whole file, including this footer */
} svcd_seg_foot;

uint64_t svcd_hash(const void *p, size_t n);

/* zstd through dlopen, so programs that embed the writer need no link
 * flags.  svcd_zstd_load() is called in the parent (dlopen is not safe in
 * a child forked from a threaded process). */
int svcd_zstd_load(void);
size_t svcd_zstd_bound(size_t n);
/* Returns compressed size, or 0 on failure. */
size_t svcd_zstd_compress(void *dst, size_t cap, const void *src, size_t n, int level);
/* Returns 0 if exactly n bytes were produced. */
int svcd_zstd_decompress(void *dst, size_t n, const void *src, size_t stored);

int svcd_write_all(int fd, const void *p, size_t n);
int svcd_read_all(int fd, void *p, size_t n, uint64_t off);
void svcd_seterr(char *err, size_t errlen, const char *fmt, ...)
#ifdef __GNUC__
    __attribute__((format(printf, 3, 4)))
#endif
    ;

#endif
