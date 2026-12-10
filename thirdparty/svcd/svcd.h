/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * Super-VCD (libsvcd): a fragmented waveform store.
 *
 * A writer appends raw change records to an in-memory log.  When the log
 * passes the segment size, svcd_writer_seal() forks; the child compresses
 * the log into a segment file and exits, and the parent carries on in a
 * fresh buffer.  The files in a store are the truth: a schema file written
 * once at open, numbered segments, and an append-only manifest.
 *
 * The record format inside the log belongs to the writer's dialect (named
 * in the schema); this layer only moves bytes.
 */
#ifndef SVCD_H
#define SVCD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SVCD_FORMAT_VERSION 1

/*----------------------------------------------------------------------
 * Writer
 */
typedef struct svcd_writer svcd_writer;

typedef struct svcd_writer_opts {
    size_t segment_bytes; /* seal when the log reaches this; 0 = default */
    int zstd_level;       /* 0 = store raw, <0 = default (1) */
    int max_savers;       /* saver children alive at once; 0 = default (2) */
    int sync;             /* fdatasync each segment before renaming it */
    int no_fork;          /* save in-process (debugging, platforms without fork) */
    /* The index (svcd_index.h): NULL = from the environment (SVCD_INDEX,
     * SVCD_RUN, SVCD_RUN_PREFIX, SVCD_SLICE) */
    const char *index;
    const char *run;
    const char *slice;
    /* Also seal when this many milliseconds have passed since the last
     * seal and the log is not empty (svcd_writer_due), so a viewer
     * following the store is never further behind; 0 = size only */
    unsigned interval_ms;
} svcd_writer_opts;

/* Defaults, then the environment: SVCD_SEGMENT (bytes, k/M/G suffix),
 * SVCD_ZSTD (level, 0 = raw), SVCD_SAVERS, SVCD_SYNC, SVCD_NOFORK,
 * SVCD_INTERVAL (seconds, or with an `ms` suffix milliseconds). */
void svcd_writer_opts_default(svcd_writer_opts *o);

/* Create (or empty) the store directory.  NULL opts = defaults + env.
 * Writes the store's `ident` (run and slice) and, if an index is
 * configured, registers the slice there; each saved segment is announced
 * by its saver.  An index that cannot be reached costs a warning, never
 * the run. */
svcd_writer *svcd_writer_open(const char *dir, const svcd_writer_opts *opts,
                              char *err, size_t errlen);

/* Write the schema: dialect name plus an opaque blob.  Once, before the
 * first seal. */
int svcd_writer_put_schema(svcd_writer *w, const char *dialect,
                           const void *blob, size_t len);

/* The current log buffer is [begin, limit).  Callers append at their own
 * write pointer and call svcd_writer_grow() before passing limit. */
char *svcd_writer_log_begin(svcd_writer *w);
char *svcd_writer_log_limit(svcd_writer *w);
size_t svcd_writer_segment_bytes(const svcd_writer *w);

/* Should a log of `used` bytes be sealed now?  True when it has reached the
 * segment size, or when interval_ms is set, used > 0 and the interval has
 * passed since the last seal (or open).  Cheap: one coarse clock read, and
 * none unless an interval is set.  Call at a point where sealing is safe
 * (the end of a time step). */
int svcd_writer_due(svcd_writer *w, size_t used);

/* The log up to `used` bytes is complete, through time t.  A reader on
 * this host following the run (svcd_store_map_open) sees that much of the
 * open segment.  One store and no system call; call it once per time step,
 * or not at all if nobody follows runs live. */
void svcd_writer_commit(svcd_writer *w, size_t used, uint64_t t);

/* Make room for at least `need` more bytes after writep.  The buffer may
 * move; returns the new write pointer (same offset). */
char *svcd_writer_grow(svcd_writer *w, char *writep, size_t need);

/* Seal [begin, writep) as the next segment, with times t_first..t_last.
 * kf/kflen is a keyframe: the writer's state at the END of this log.  It
 * is read by the saver child after fork, so the caller may change it as
 * soon as this returns.  Afterwards the log restarts at log_begin(). */
int svcd_writer_seal(svcd_writer *w, char *writep, uint64_t t_first,
                     uint64_t t_last, const void *kf, size_t kflen);

/* Write segment `seq` directly (no buffers, no fork).  For processes that
 * produce segments themselves, e.g. replay workers forked from the writer's
 * owner; they share the store but not the log buffers. */
int svcd_writer_save_segment(svcd_writer *w, uint64_t seq, const void *log, size_t loglen,
                             const void *kf, size_t kflen, uint64_t t_first, uint64_t t_last);

/* Number the next sealed segment `seq` (e.g. after segments written with
 * svcd_writer_save_segment); must be above every number used so far. */
void svcd_writer_set_seq(svcd_writer *w, uint64_t seq);

/* Wait for all saver children, free everything.  Returns 0, or -1 if any
 * segment failed to save (message in err). */
int svcd_writer_close(svcd_writer *w, char *err, size_t errlen);

/*----------------------------------------------------------------------
 * Reader
 */
typedef struct svcd_store svcd_store;

typedef struct svcd_seg_info {
    uint64_t seq;
    uint64_t t_first, t_last;
    uint64_t log_raw, log_stored;
    uint64_t kf_raw, kf_stored;
    uint64_t file_bytes;
} svcd_seg_info;

svcd_store *svcd_store_open(const char *dir, char *err, size_t errlen);
void svcd_store_close(svcd_store *s);

const char *svcd_store_dialect(const svcd_store *s);
const void *svcd_store_schema(const svcd_store *s, size_t *len);

size_t svcd_store_nsegs(const svcd_store *s);
const svcd_seg_info *svcd_store_seg(const svcd_store *s, size_t i);

/* Load segment i.  *log and *kf are malloc'ed (free() them); either out
 * pointer may be NULL to skip that block.  Returns 0 or -1 (err). */
int svcd_store_load(svcd_store *s, size_t i, void **log, size_t *loglen,
                    void **kf, size_t *kflen, char *err, size_t errlen);

/* Map segment i: *log and *kf point into the cache of decompressed
 * segments (tmpfs, see README), filled from the store if the segment is
 * not there; without a cache they are read into memory.  Valid until
 * svcd_view_release(v).  Either out pointer may be NULL.  0 or -1 (err). */
typedef struct svcd_view svcd_view;
int svcd_store_map(svcd_store *s, size_t i, const void **log, size_t *loglen,
                   const void **kf, size_t *kflen, svcd_view **v,
                   char *err, size_t errlen);
void svcd_view_release(svcd_view *v);
/* Segments mapped so far: [0] from the cache, [1] decompressed into it,
 * [2] read into memory (no cache, or no room) */
void svcd_store_map_stats(const svcd_store *s, uint64_t out[3]);

/* Pick up segments saved since the store was opened (or last rescanned).
 * Returns how many are new, or -1. */
int svcd_store_rescan(svcd_store *s);

/* The segment a writer on this host is still filling, after the last one
 * saved: *log is its log, valid up to *committed bytes (load it with
 * acquire ordering; it only grows), mapped for *log_cap bytes (if
 * *committed passes that, the writer grew the buffer: map it again).
 * *state turns from 1 (open) to 2 (saving) and 3 (saved) when the
 * writer moves on.  -1 if there is none. */
int svcd_store_map_open(svcd_store *s, uint64_t *seq, const void **log, size_t *log_cap,
                        const volatile uint64_t **committed,
                        const volatile uint32_t **state, svcd_view **v);

/* The same, for readers that want the extent only: the open segment's
 * seq and the bytes committed in it (with acquire ordering).  -1 if
 * there is none. */
int svcd_store_tail(svcd_store *s, uint64_t *seq, uint64_t *committed);

/* 0 if every segment is present, contiguous from 0, and its blocks
 * decompress and match their hashes. */
int svcd_store_check(svcd_store *s, char *err, size_t errlen);

/*----------------------------------------------------------------------
 * Verilator dialect ("verilator"): see svcd_vlt.h
 */

#ifdef __cplusplus
}
#endif

#endif
