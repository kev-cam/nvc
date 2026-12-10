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

/* The open segment's extent as svcd_store_tail(), plus the time of the
 * last step committed in it (which moves on steps that add no bytes; with
 * nothing committed yet, the end of the segment sealed before it).  The
 * bytes of every step up to t_last are within committed; committed can
 * already hold the next step's.  -1 if there is none. */
int svcd_store_tail_at(svcd_store *s, uint64_t *seq, uint64_t *committed, uint64_t *t_last);

/*----------------------------------------------------------------------
 * Control channel: pause, step, run until, seal and stop a running
 * writer from other processes on the same host (README, Control channel).
 *
 * The writer publishes a page on tmpfs (<cache key dir>/control) and names
 * it in STORE/ctl.  Controllers write commands into the page under flock;
 * the writer reads them lock-free at the end of each time step and never
 * waits on a controller.  Every time on the channel is in the writer's
 * units, time_mul x 10^time_exp seconds.
 */
#define SVCD_T_UNKNOWN UINT64_MAX

/* Commands (svcd_ctl_send) */
enum { SVCD_CTL_RUN = 1, SVCD_CTL_PAUSE = 2, SVCD_CTL_STEP = 3, SVCD_CTL_UNTIL = 4,
       SVCD_CTL_STOP = 5 };
/* Command flags: LEASE = resume when the sender exits; SEAL = seal the open
 * log at the pause the command makes (RUN: at once) */
enum { SVCD_CTL_F_LEASE = 1, SVCD_CTL_F_SEAL = 2 };
/* What a writer honours */
enum { SVCD_CTL_CAP_PAUSE = 1, SVCD_CTL_CAP_STEP = 2, SVCD_CTL_CAP_UNTIL = 4,
       SVCD_CTL_CAP_SELECT = 8, SVCD_CTL_CAP_SEAL = 16, SVCD_CTL_CAP_STOP = 32,
       SVCD_CTL_CAP_TNEXT = 64 };
/* Status: state, and the cause of a pause or of the end */
enum { SVCD_CTL_RUNNING = 1, SVCD_CTL_PAUSED = 2, SVCD_CTL_CLOSED = 3 };
enum { SVCD_CTL_C_PAUSE = 1, SVCD_CTL_C_STEPS = 2, SVCD_CTL_C_UNTIL = 3, SVCD_CTL_C_START = 4,
       SVCD_CTL_C_FINISHED = 5, SVCD_CTL_C_STOPPED = 6, SVCD_CTL_C_INTERRUPTED = 7,
       SVCD_CTL_C_FAILED = 8 };
/* Status flags: LOST = resumed because the lease holder is gone;
 * STOPPING = a stop was taken in */
enum { SVCD_CTL_SF_LOST = 1, SVCD_CTL_SF_STOPPING = 2 };
/* Page flags: every pause seals once, after 500 ms (no live tail, or
 * SVCD_INTERVAL set) */
enum { SVCD_CTL_PF_SEAL_ON_PAUSE = 1 };

/*--- Writer half ---*/
typedef struct svcd_ctl_opts {
    uint32_t time_mul;
    int32_t time_exp;
    uint32_t nunits; /* selectable variables; 0 = no SELECT */
    uint32_t caps;   /* SVCD_CTL_CAP_* this writer honours */
    uint32_t flags;  /* SVCD_CTL_OPT_* */
} svcd_ctl_opts;
/* NO_ENV: ignore SVCD_PAUSE and SVCD_RECORD (a channel opened mid-run, e.g.
 * when deferred tracing falls back to in-process: the run was started as
 * not controllable, so it must not stop and wait for a controller) */
enum { SVCD_CTL_OPT_NO_ENV = 1 };

/* After svcd_writer_put_schema, on the thread that advances time.  Creates
 * the page and STORE/ctl unless SVCD_CTL=0.  Reads SVCD_PAUSE (start, or a
 * time with a fs/ps/ns/us/ms/s suffix or in raw units) and SVCD_RECORD
 * (none or all; none needs SELECT and the channel: without either it is
 * a warning and every unit is recorded), unless o->flags has
 * SVCD_CTL_OPT_NO_ENV.  With SVCD_CTL_CAP_SELECT in caps and nunits > 0,
 * controllers may choose which of units 0..nunits-1 are recorded (see
 * "Selecting what is recorded" below); every unit starts recorded.
 * 0 = controllable, -1 = not (the run is unaffected). */
int svcd_writer_ctl_open(svcd_writer *w, const svcd_ctl_opts *o);

typedef struct svcd_ctl_poll {
    const uint32_t *gen;
    uint32_t seen;
    uint32_t armed;
} svcd_ctl_poll;
/* NULL: no control */
const svcd_ctl_poll *svcd_writer_ctl_poll(const svcd_writer *w);
/* Once per completed step, after its commit or seal: call
 * svcd_writer_ctl_hold() only when this is true */
static inline int svcd_ctl_pending(const svcd_ctl_poll *p)
{
    return p && (p->armed | (__atomic_load_n(p->gen, __ATOMIC_RELAXED) ^ p->seen));
}

/* Mark "a thread is about to hold".  Call while holding whatever lock
 * guards svcd_writer_close (Verilator: m_mutex); single-threaded writers
 * call it right before hold.  hold clears it on every return. */
void svcd_writer_ctl_enter(svcd_writer *w);

/* How the run ended, when not through the channel (SVCD_CTL_C_INTERRUPTED:
 * Ctrl-C while running; SVCD_CTL_C_STOPPED, SVCD_CTL_C_FAILED): the cause
 * svcd_writer_close() publishes.  On the thread that advances time, before
 * svcd_writer_close().  A cause hold has already taken (a STOP, Ctrl-C while
 * paused) stays.  Without it the end is FINISHED (FAILED on a close error). */
void svcd_writer_ctl_end_cause(svcd_writer *w, int cause);

/* svcd_writer_ctl_hold() results */
enum { SVCD_HOLD_GO = 0, SVCD_HOLD_SEAL = 1, SVCD_HOLD_SELECT = 2, SVCD_HOLD_STOP = 3,
       SVCD_HOLD_GONE = 4 };
/* Once per completed step t (and again after SEAL or SELECT), only when
 * svcd_ctl_pending().  t_next: the next event time, SVCD_T_UNKNOWN if not
 * known.  May block (paused); stopped(arg) is polled on every 100 ms tick
 * while blocked.  Returns:
 *   GO     simulate on.
 *   SEAL   seal the open log if non-empty, (re-enter) and call hold again.
 *   SELECT apply svcd_writer_ctl_want(), commit through t, call
 *          svcd_writer_ctl_selected(), (re-enter) and call hold again.
 *   STOP   a controller asked to end the run: finish gracefully.
 *   GONE   the writer was closed by another thread: touch nothing of it. */
int svcd_writer_ctl_hold(svcd_writer *w, uint64_t t, uint64_t t_next, int (*stopped)(void *),
                         void *arg);

/* Selecting what is recorded (writers with SVCD_CTL_CAP_SELECT; the nvc
 * dialect's format is in svcd_nvc.h).  A unit is what the writer can
 * switch on and off as one (nvc: a dumped variable, all its aliases).
 *
 * When hold returns SVCD_HOLD_SELECT (the run may be paused or running;
 * it is at the end of step t either way):
 *   1. want = svcd_writer_ctl_want(w, &n): bit u (want[u / 8] >> (u % 8)
 *      & 1) says whether unit u (< n) is to be recorded from now on.  The
 *      bitmap is the writer's own copy: valid until the next hold.
 *   2. For each unit whose bit differs from what is recorded now:
 *      - on: record its current value at t (and its changes after t);
 *        a value record also turns an unrecorded variable back on in the
 *        log.  If its stop is still pending (step 3), cancel that instead:
 *        it was never off in the log, and its value at t is the last one.
 *      - off: stop recording its changes, and mark it "pending": its
 *        SVCD_NVC_M_OFF is written at the end of the NEXT step t' (after a
 *        TIME t' record, before that step's commit or seal), since its
 *        value is exact through t.  A run that ends before t' drops it.
 *   3. svcd_writer_commit() through t, then svcd_writer_ctl_selected(w, t),
 *      then svcd_writer_ctl_enter() and hold again.
 * Keyframes: a variable whose M_OFF is in the log (not one only pending)
 * is set in the keyframe's off-bitmap (svcd_nvc.h).  Several selections
 * at one t: the last state wins.  The selection controllers asked for is
 * applied at the end of the step under way, or at once while paused. */
const uint8_t *svcd_writer_ctl_want(const svcd_writer *w, uint32_t *nunits); /* NULL: no SELECT */
/* The selection from svcd_writer_ctl_want() is in force from step t: it
 * becomes the page's recorded set (and t its sel_t if that set changed),
 * and controllers waiting for it (SVCD_CTL_W_SELECTED) are woken by the
 * next hold's publish. */
void svcd_writer_ctl_selected(svcd_writer *w, uint64_t t);
/* What SVCD_RECORD asked for unit at the start: 1 record, 0 not (none).
 * A writer still records every unit's value at its first step (readers
 * know nothing before a unit's first M_OFF): with SVCD_RECORD=none the
 * first hold returns SVCD_HOLD_SELECT with nothing wanted, so the
 * variables are unknown from the second step on until selected. */
int svcd_writer_ctl_initially(const svcd_writer *w, uint32_t unit);

/*--- Controller half ---*/
typedef struct svcd_ctl svcd_ctl;
/* svcd_ctl_open() *why */
enum { SVCD_CTL_OK = 0, SVCD_CTL_NONE = 1, SVCD_CTL_REMOTE = 2, SVCD_CTL_GONE = 3,
       SVCD_CTL_BAD = 4 };
typedef struct svcd_ctl_where {
    char host[64];
    int32_t pid;
    uint32_t uid;
    uint64_t nonce;
    char page[4096];
} svcd_ctl_where;
/* STORE/ctl only: 0, or -1 (errno ENOENT: none) */
int svcd_ctl_where_of(const char *store, svcd_ctl_where *w);
/* NULL with *why and a message in err when the run cannot be controlled
 * from here.  A handle on another user's run is read-only. */
svcd_ctl *svcd_ctl_open(const char *store, int *why, char *err, size_t errlen);
/* If the command in force is this process's, leased, and the run is
 * still on: send RUN (without lease) first */
void svcd_ctl_close(svcd_ctl *c);
typedef struct svcd_ctl_status {
    uint32_t state, cause, caps, st_flags, pflags, gen, read_only, pending;
    uint32_t time_mul;
    int32_t time_exp;
    uint32_t nunits, sel_applied, sel_gen;
    uint32_t cmd_seq, cmd_acked, seal_gen, seal_acked;
    uint64_t t, t_hold, t_next, steps_left, until, seq;
    int64_t changed_ns;
    int32_t pid, by_pid;
    uint32_t by_flags;
    char host[64], dialect[16];
    uint64_t sel_t; /* the step the recorded set last changed at; SVCD_T_UNKNOWN never */
} svcd_ctl_status;
void svcd_ctl_status_get(const svcd_ctl *c, svcd_ctl_status *st); /* no system call */
uint32_t svcd_ctl_gen(const svcd_ctl *c);                         /* st_gen */
int svcd_ctl_alive(svcd_ctl *c); /* 1 alive, 0 gone (pid and its start time) */
/* 0, or -1 with errno: EROFS read-only, ENOTSUP not a cap, EINVAL bad
 * argument.  *seq (may be NULL): the command's number, for svcd_ctl_wait. */
int svcd_ctl_send(svcd_ctl *c, uint32_t cmd, uint64_t arg, uint32_t flags, uint32_t *seq);
int svcd_ctl_seal(svcd_ctl *c, uint32_t *gen);
/* Choose what is recorded (a writer with SVCD_CTL_CAP_SELECT and nunits >
 * 0, else ENOTSUP): units[0..n) on (record) or off; select_all: every
 * unit; select_masks: the bits set in on[] on and those set in off[] off
 * (bitmaps of ceil(nunits / 8) bytes, either may be NULL), as one change.
 * Bits are changed one by one under the lock, so controllers editing
 * other units do not undo each other.  *gen (may be NULL): the change's
 * number, for svcd_ctl_wait(SVCD_CTL_W_SELECTED).  EINVAL: a unit out of
 * range. */
int svcd_ctl_select(svcd_ctl *c, const uint32_t *units, size_t n, int on, uint32_t *gen);
int svcd_ctl_select_all(svcd_ctl *c, int on, uint32_t *gen);
int svcd_ctl_select_masks(svcd_ctl *c, const uint8_t *on, const uint8_t *off, uint32_t *gen);
int svcd_ctl_wanted(const svcd_ctl *c, uint32_t unit);   /* 1/0, -1 out of range */
int svcd_ctl_recorded(const svcd_ctl *c, uint32_t unit); /* the writer's applied set */
uint32_t svcd_ctl_recorded_count(const svcd_ctl *c);     /* units recorded now */
/* Wait until: ACK cmd_acked >= seq; PAUSED acked and paused; CLOSED;
 * SELECTED sel_applied >= seq; SEALED seal_acked >= seq.  0 done, 1
 * timeout, -1 closed (for CLOSED: gone) or gone, 2 (PAUSED only)
 * superseded: a newer command than seq was taken in and the run is not
 * paused (status by_pid says whose).  timeout_ms < 0: forever. */
enum { SVCD_CTL_W_ACK = 1, SVCD_CTL_W_PAUSED = 2, SVCD_CTL_W_CLOSED = 3,
       SVCD_CTL_W_SELECTED = 4, SVCD_CTL_W_SEALED = 5 };
int svcd_ctl_wait(svcd_ctl *c, int what, uint32_t seq, int timeout_ms);
/* v in units of mul x 10^exp s, in the writer's units (floor) */
uint64_t svcd_ctl_to_units(const svcd_ctl *c, uint64_t v, uint32_t mul, int32_t exp, int *exact);
/* "1.5us", "102ns", or a raw integer in units mul x 10^exp s: 0, -1 bad or
 * not a whole number of units */
int svcd_time_parse(const char *s, uint32_t mul, int32_t exp, uint64_t *out);
/* The largest unit (s .. fs), up to 3 decimals: "102 ns", "1.204 ms" */
void svcd_time_format(uint64_t t, uint32_t mul, int32_t exp, char *buf, size_t n);

/*----------------------------------------------------------------------
 * Verilator dialect ("verilator"): see svcd_vlt.h
 */

#ifdef __cplusplus
}
#endif

#endif
