/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * On-disk layout.  All integers little-endian (the writer's native order;
 * readers on big-endian hosts are not supported yet).
 *
 *   <store>/schema        svcd_schema_head (format 1) or svcd_schema_head2,
 *                         dialect name, blob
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

/* Format 2 has a schema magic of its own: readers of format 1 never
 * compared `version`, the magic is what makes them refuse.  From format 2
 * on the version is compared, so later formats keep SVCDSCH2.  The other
 * magics (segment, footer, cache file, control page) do not change with
 * the format: a format 1 process deletes cache files whose magic it does
 * not know, a live format 2 writer's open segment included. */
#define SVCD_SCHEMA_MAGIC "SVCDSCH1"  /* format 1 */
#define SVCD_SCHEMA_MAGIC2 "SVCDSCH2" /* format 2 and later */
#define SVCD_SEG_MAGIC "SVCDSEG1"
#define SVCD_FOOT_MAGIC "SVCDEND1"

#ifdef __cplusplus
#define SVCD_STATIC_ASSERT(c, m) static_assert(c, m)
#else
#define SVCD_STATIC_ASSERT(c, m) _Static_assert(c, m)
#endif

/* Format 1: the dialect name follows at 32 */
typedef struct svcd_schema_head {
    char magic[8];
    uint32_t version;
    uint32_t dialect_len; /* bytes of dialect name that follow, no NUL */
    uint64_t blob_len;
    uint64_t blob_hash;
} svcd_schema_head;

/* Format 2: the first 32 bytes as format 1 */
typedef struct svcd_schema_head2 {
    char magic[8];
    uint32_t version;
    uint32_t dialect_len;
    uint64_t blob_len;
    uint64_t blob_hash;
    uint32_t head_len; /* 48 (a later format may grow it): the dialect name
                          starts here, the blob after it */
    uint32_t unit_mul; /* store unit multiplier; 0 = not declared */
    int32_t unit_exp;  /* store unit exponent, -21..2 */
    uint32_t flags;    /* 0 */
} svcd_schema_head2; /* 48 bytes */
#define SVCD_UNIT_EXP_MIN (-21)
#define SVCD_UNIT_EXP_MAX 2

typedef struct svcd_seg_head {
    char magic[8];
    uint32_t version;
    uint32_t nblocks;
    uint64_t seq;
    uint64_t t_first; /* store units */
    uint64_t t_last;
    /* Format 1: three reserved words, zero.  Format 2: the segment's time
     * base, (base_hi:base_lo) x 10^time_exp s, its log's times being
     * offsets from it in the same ticks; time_exp SVCD_EXP_NONE (and every
     * format 1 segment, whatever these bytes hold): no segment time, the
     * log carries absolute times in the dialect's own way */
    uint64_t base_lo;
    uint64_t base_hi;
    int32_t time_exp;   /* SVCD_EXP_MIN..SVCD_EXP_MAX, or SVCD_EXP_NONE */
    uint32_t seg_flags; /* 0 */
} svcd_seg_head; /* 64 bytes */

SVCD_STATIC_ASSERT(sizeof(svcd_schema_head) == 32, "svcd_schema_head is 32 bytes");
SVCD_STATIC_ASSERT(sizeof(svcd_schema_head2) == 48, "svcd_schema_head2 is 48 bytes");
SVCD_STATIC_ASSERT(offsetof(svcd_schema_head2, head_len) == 32
                       && offsetof(svcd_schema_head2, unit_exp) == 40,
                   "svcd_schema_head2 fields");
SVCD_STATIC_ASSERT(sizeof(svcd_seg_head) == 64, "svcd_seg_head is 64 bytes");
SVCD_STATIC_ASSERT(offsetof(svcd_seg_head, base_lo) == 40 && offsetof(svcd_seg_head, base_hi) == 48
                       && offsetof(svcd_seg_head, time_exp) == 56
                       && offsetof(svcd_seg_head, seg_flags) == 60,
                   "svcd_seg_head fields");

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

/*----------------------------------------------------------------------
 * Cache of decompressed segments (svcd_cache.c): SEQ.raw files on tmpfs
 */
#define SVCD_RAW_MAGIC "SVCDRAW1"
#define SVCD_RAW_HEAD 4096 /* header page; the log starts here */
enum { SVCD_RAW_OPEN = 1, SVCD_RAW_SAVING = 2, SVCD_RAW_DONE = 3, SVCD_RAW_FAILED = 4 };

typedef struct svcd_raw_head {
    char magic[8];
    uint32_t version;
    volatile uint32_t state;     /* SVCD_RAW_* */
    uint64_t nonce;              /* the store's, from its `cache` file */
    uint64_t seq;
    uint64_t t_first;
    volatile uint64_t t_last;    /* OPEN: time of the last committed step */
    volatile uint64_t committed; /* bytes of log that are complete */
    uint64_t log_off;            /* SVCD_RAW_HEAD */
    uint64_t kf_off, kf_len;     /* keyframe, once DONE (kf_len may be 0) */
    int32_t pid;                 /* the writer (or reader) that made it */
    uint32_t from_reader;        /* decompressed by a reader */
    /* Valid when version >= 2 (a format 1 process leaves them zero): the
     * segment's time base, as in svcd_seg_head.  The writer stores
     * base_lo, base_hi, then time_exp (release), all before the segment's
     * first `committed` store with used > 0; a reader loads committed
     * (acquire), then time_exp (acquire), then the base, each from the
     * mapped head at that moment. */
    volatile int32_t time_exp;   /* SVCD_EXP_NONE until the writer sets the segment time */
    uint32_t zero;
    volatile uint64_t base_lo;
    volatile uint64_t base_hi;
} svcd_raw_head; /* 112 bytes of the 4096-byte header page */

SVCD_STATIC_ASSERT(offsetof(svcd_raw_head, from_reader) == 84
                       && offsetof(svcd_raw_head, time_exp) == 88
                       && offsetof(svcd_raw_head, base_lo) == 96
                       && offsetof(svcd_raw_head, base_hi) == 104,
                   "svcd_raw_head fields");

typedef struct svcd_cache {
    int dirfd; /* -1: no cache */
    char dir[3800];
    uint64_t nonce;
    uint64_t limit;
} svcd_cache;

uint64_t svcd_cache_limit(void);
void svcd_cache_none(svcd_cache *c);
void svcd_cache_close(svcd_cache *c);
int svcd_cache_writer_open(svcd_cache *c, int store_dirfd, const char *store_dir);
int svcd_cache_reader_open(svcd_cache *c, int store_dirfd, const char *store_dir);
void svcd_cache_evict(svcd_cache *c, uint64_t need);
size_t svcd_cache_page_up(size_t n);
/* A new SEQ.raw with room for cap bytes after the header, mapped
 * read-write; header filled, OPEN.  With tmpname (64 bytes) the file gets
 * a unique temporary name, written there, for svcd_cache_publish. */
void *svcd_cache_create(svcd_cache *c, uint64_t seq, size_t cap, uint64_t t_last, char *tmpname,
                        int *fdp);
int svcd_cache_publish(svcd_cache *c, const char *tmpname, uint64_t seq);
int svcd_cache_rename(svcd_cache *c, uint64_t from, uint64_t to);
void svcd_cache_unlink(svcd_cache *c, uint64_t seq);
void *svcd_cache_map(svcd_cache *c, uint64_t seq, size_t *lenp);


/* The key dir of a store (ROOT/KEY), whether or not the cache is on */
int svcd_cache_key_dir(const char *store_dir, char *buf, size_t len);
/* Make ROOT and ROOT/KEY for a store if missing (0755), and require both
 * to be directories of our own (clearing group/other write on them).
 * Returns an O_DIRECTORY fd of the key dir with its path in keydir, or -1:
 * bad names the directory that is not ours ("" for other errors). */
int svcd_cache_mkdirs_owned(const char *store_dir, char *keydir, size_t keylen, char *bad,
                            size_t badlen);

/*----------------------------------------------------------------------
 * Control channel (svcd_ctl.c, writer half in svcd_writer.c)
 */
#define SVCD_CTL_MAGIC "SVCDCTL1"
#define SVCD_CTL_VERSION 1
#define SVCD_CTL_HEAD 4096

typedef struct svcd_ctl_page {
    /* identity: written before the rename, never changed (pflags may
     * gain SEAL_ON_PAUSE if the writer loses its live tail) */
    char magic[8];       /*   0 */
    uint32_t version;    /*   8 */
    uint32_t caps;       /*  12 SVCD_CTL_CAP_* */
    uint64_t nonce;      /*  16 == STORE/ctl */
    int32_t pid;         /*  24 the process that advances time */
    uint32_t uid;        /*  28 its euid */
    uint32_t time_mul;   /*  32 */
    int32_t time_exp;    /*  36 */
    uint32_t nunits;     /*  40 selectable variables; 0 = no SELECT */
    uint32_t sel_off;    /*  44 = 4096 */
    uint32_t sel_bytes;  /*  48 ceil(nunits/64)*8 */
    uint32_t pflags;     /*  52 SVCD_CTL_PF_* */
    uint64_t pid_start;  /*  56 /proc/self/stat field 22; 0 off Linux */
    int64_t created_ns;  /*  64 CLOCK_REALTIME */
    char dialect[16];    /*  72 */
    uint8_t pad0[40];    /*  88 */
    char host[64];       /* 128 gethostname, NUL padded */
    /* commands: controllers only, under flock(LOCK_EX); seqlock on cmd_gen */
    uint32_t cmd_gen;    /* 192 futex word the writer waits on; odd while written */
    uint32_t cmd_seq;    /* 196 +1 per run command */
    uint32_t cmd;        /* 200 SVCD_CTL_RUN.. */
    uint32_t cmd_flags;  /* 204 SVCD_CTL_F_* */
    uint64_t arg;        /* 208 STEP: n >= 1; UNTIL: time */
    int32_t ctl_pid;     /* 216 sender */
    uint32_t sel_gen;    /* 220 +1 per change of want[] */
    uint64_t ctl_start;  /* 224 sender's /proc start time (0 unknown) */
    uint32_t seal_gen;   /* 232 +1 per seal request */
    uint8_t pad1[84];    /* 236 */
    /* status: the writer only; seqlock on st_seq; st_gen is the
     * controllers' futex word */
    uint32_t st_gen;     /* 320 +1 after each publish */
    uint32_t st_seq;     /* 324 odd while written */
    uint32_t state;      /* 328 SVCD_CTL_RUNNING.. */
    uint32_t cause;      /* 332 SVCD_CTL_C_* */
    uint32_t cmd_acked;  /* 336 last cmd_seq taken in */
    uint32_t sel_applied;/* 340 sel_gen in force */
    uint32_t seal_acked; /* 344 */
    uint32_t st_flags;   /* 348 SVCD_CTL_SF_* */
    uint64_t t;          /* 352 */
    uint64_t t_hold;     /* 360 */
    uint64_t t_next;     /* 368 */
    uint64_t steps_left; /* 376 0 = none */
    uint64_t until;      /* 384 SVCD_T_UNKNOWN = none */
    uint64_t seq;        /* 392 open segment at publish */
    int64_t changed_ns;  /* 400 */
    int32_t by_pid;      /* 408 sender of the command in force (0 none) */
    uint32_t by_flags;   /* 412 its flags */
    uint64_t sel_t;      /* 416 the step the recorded set was last changed at
                            (SVCD_T_UNKNOWN: never; 0 from writers before it) */
    uint8_t pad2[88];    /* 424..511; the rest of the 4096-byte head is zero */
} svcd_ctl_page;
/* At sel_off: want[sel_bytes] (controllers, under the flock and the
 * cmd_gen seqlock: 1 = record), then recorded[sel_bytes] (writer: the set
 * applied, written before the publish of sel_applied).  Bit i = byte i/8,
 * bit i%8.  File size = 4096 + page_up(2*sel_bytes), or 4096 when nunits
 * == 0. */

SVCD_STATIC_ASSERT(sizeof(svcd_ctl_page) == 512, "svcd_ctl_page is 512 bytes");
SVCD_STATIC_ASSERT(offsetof(svcd_ctl_page, host) == 128, "svcd_ctl_page.host");
SVCD_STATIC_ASSERT(offsetof(svcd_ctl_page, cmd_gen) == 192, "svcd_ctl_page.cmd_gen");
SVCD_STATIC_ASSERT(offsetof(svcd_ctl_page, ctl_start) == 224, "svcd_ctl_page.ctl_start");
SVCD_STATIC_ASSERT(offsetof(svcd_ctl_page, seal_gen) == 232, "svcd_ctl_page.seal_gen");
SVCD_STATIC_ASSERT(offsetof(svcd_ctl_page, st_gen) == 320, "svcd_ctl_page.st_gen");
SVCD_STATIC_ASSERT(offsetof(svcd_ctl_page, t) == 352, "svcd_ctl_page.t");
SVCD_STATIC_ASSERT(offsetof(svcd_ctl_page, changed_ns) == 400, "svcd_ctl_page.changed_ns");
SVCD_STATIC_ASSERT(offsetof(svcd_ctl_page, by_flags) == 412, "svcd_ctl_page.by_flags");
SVCD_STATIC_ASSERT(offsetof(svcd_ctl_page, sel_t) == 416, "svcd_ctl_page.sel_t");
SVCD_STATIC_ASSERT(offsetof(svcd_ctl_page, nunits) == 40 && offsetof(svcd_ctl_page, sel_off) == 44
                       && offsetof(svcd_ctl_page, sel_bytes) == 48
                       && offsetof(svcd_ctl_page, sel_gen) == 220
                       && offsetof(svcd_ctl_page, sel_applied) == 340,
                   "svcd_ctl_page selection fields");

/* The page's file size for nunits selectable variables */
size_t svcd_ctl_page_size(uint32_t nunits);
/* Field 22 of /proc/PID/stat (start time in clock ticks); 0 unknown */
uint64_t svcd_proc_start(int32_t pid);
/* 1 if pid is alive and (start != 0) started at start; EPERM is alive, a
 * zombie (exited, not yet reaped) is not */
int svcd_pid_alive(int32_t pid, uint64_t start);
/* Shared futex on a word of the page (no-ops / sleeps off Linux) */
void svcd_futex_wait(uint32_t *addr, uint32_t val, int ms);
void svcd_futex_wake(uint32_t *addr);
int64_t svcd_realtime_ns(void);
/* STORE/ctl: written as ctl.tmp and renamed */
int svcd_ctl_write_pointer(int store_dirfd, uint64_t nonce, int32_t pid, uint32_t uid,
                           const char *page);
/* svcd_ctl_where_of() through the store's directory fd */
struct svcd_ctl_where;
int svcd_ctl_where_at(int store_dirfd, struct svcd_ctl_where *w);


/* zstd through dlopen, so programs that embed the writer need no link
 * flags.  svcd_zstd_load() is called in the parent (dlopen is not safe in
 * a child forked from a threaded process). */
int svcd_zstd_load(void);
size_t svcd_zstd_bound(size_t n);
/* Returns compressed size, or 0 on failure. */
size_t svcd_zstd_compress(void *dst, size_t cap, const void *src, size_t n, int level);
/* Returns 0 if exactly n bytes were produced. */
int svcd_zstd_decompress(void *dst, size_t n, const void *src, size_t stored);

/* Every segment file of a store by number, also the ones after a missing
 * number, which are not segments yet (svcd_store_gap): for what lists the
 * files as they are (the index) */
struct svcd_store;
struct svcd_seg_info;
size_t svcd_store_nfiles(const struct svcd_store *s);
const struct svcd_seg_info *svcd_store_file(const struct svcd_store *s, size_t i);

int svcd_write_all(int fd, const void *p, size_t n);
int svcd_read_all(int fd, void *p, size_t n, uint64_t off);
void svcd_seterr(char *err, size_t errlen, const char *fmt, ...)
#ifdef __GNUC__
    __attribute__((format(printf, 3, 4)))
#endif
    ;

#endif
