/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * The "nvc" dialect: what `nvc --wave --format=svcd` records.
 *
 * nvc taps each dumped signal (an in-line receiver, called at the event
 * in every delta cycle) and appends the signal's raw bytes; formatting is
 * left to the reader.  A log is a sequence of records, each a 32-bit tag:
 *
 *   tag < SVCD_NVC_M_BASE   variable `tag`, followed by its vsize raw bytes
 *   SVCD_NVC_M_TIME         u64 time (fs), u32 delta: the records after it
 *                           are changes in that delta cycle
 *   SVCD_NVC_M_END          u64 time: the end of the simulation
 *   SVCD_NVC_M_OFF          u32 var: from this time step on, var's value is
 *                           not recorded (selected out while the run was
 *                           live).  Always after a TIME record in the same
 *                           log.  There is no ON record: any value record
 *                           of var turns it back on.
 *
 * Every segment starts with a TIME record.  Values are in the simulator's
 * own byte order and layout (the schema says how to read them).  The
 * keyframe of a segment is u64 time, then every variable's vsize bytes in
 * index order: the values at the end of the segment's log.  When a
 * variable is not recorded at the end of the log, the keyframe is long:
 * 4 * ceil(nvars / 32) more bytes follow, a bitmap (bit i % 32 of u32
 * word i / 32 set: var i is not recorded); readers ignore such a
 * variable's value bytes.  Writers use the long form only when some
 * variable is off.
 *
 * Continuation: a segment's first TIME (and its t_first) may equal the
 * previous segment's t_last; its records then continue that time step
 * (a selection changed while paused, after a seal at that time).  The
 * replay functions below fold them into that step as a whole replay
 * does: the replay of the segment the step starts in takes them in (from
 * the next segments, saved or open), the replay of a continuation
 * segment applies them without passing anything on.
 *
 * Readers show a variable that is not recorded as the VCD unknown, from
 * the step of its M_OFF until a value record turns it back on: x (or
 * b followed by one x per bit), "rnan" for a real, an empty string for a
 * string.  Stores that never deselect anything have none of this.
 *
 * Schema blob: sections {u32 type, u32 0, u64 len, bytes[len]}:
 *   HEADER  the VCD header nvc's FST writer would give the same design
 *           (fstReaderProcessHier: scopes, $var lines with the FST
 *           handles' identifiers, $enddefinitions)
 *   VARS    u32 count, then per variable an svcd_nvc_var, u32 handle[count]
 *           and aux[auxlen] padded to 4 bytes
 *   INFO    free text
 *   FORMAT  u32 records, u32 flags (0): which records the logs and
 *           keyframes hold.  Absent: 1, everything above ("r1").
 *
 * Records 2 ("r2", in a format 2 store whose unit is 1 x 10^n s) keep
 * exact time and real signals as events: a level, or a level and a slope
 * (per second) from the time the event began.
 *
 *   SVCD_NVC_M_TIME2        uvarint dt, uvarint delta: now += dt; the
 *                           records after it are changes at now, in that
 *                           delta cycle
 *   SVCD_NVC_M_END2         uvarint dt: now += dt, the end of the simulation
 *   SVCD_NVC_M_OFF          as above
 *   tag of a variable       SVCD_NVC_F_ANALOG: u8 form, then the level (4
 *                           or 8 bytes), the slope (4 or 8, with FM_SLOPE)
 *                           and with FM_PAST the time the event began
 *                           (u64 lo, u64 hi, i32 exp).  Any other variable:
 *                           its vsize raw bytes, as above
 *
 * `now` counts ticks of the segment's unit from the segment's base
 * (svcd_view_base); every time of a log is less than 2^64 ticks after the
 * base.  A uvarint is an unsigned LEB128, at most 10 bytes (dt) or 5
 * (delta).  M_TIME and M_END do not occur.  A log starts with a TIME2, or
 * with an END2 when the end is all it holds; a TIME2 is written for a
 * step that has something to record, not for every step taken.
 *
 * A level or a slope is stored as binary32 when that loses nothing
 * (svcd_fits32), always for a variable declared low-precision
 * (SVCD_NVC_AF_LOWPREC), else as binary64.  A slope stored as +0.0 is not
 * stored: the event is a level.  The state of an analog variable
 * (svcd_nvc_astate, 40 bytes) is the event as recorded -- the level and
 * slope widened, the exact time it began with that time's own exponent --
 * and all zero but the level for a level, which has no beginning.  It is
 * never a level re-based to a later time: a reader that starts at a
 * keyframe computes the same bits as one that read the run from its start
 * (svcd_analog_eval).  A variable selected back on is recorded with its
 * event as it stands (FM_PAST if it has a slope).
 *
 * The r2 keyframe is u64 lo, u64 hi, i32 exp, u32 0 -- the time reached at
 * the seal, which can be later than the log's last time -- then every
 * variable's vsize bytes (an analog variable's state) and the optional
 * off-bitmap as above.  A continuation segment has a base equal to that
 * time and starts with TIME2 dt=0.
 */
#ifndef SVCD_NVC_H
#define SVCD_NVC_H

#include "svcd.h"

#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SVCD_NVC_DIALECT "nvc"

#define SVCD_NVC_M_BASE 0xffffff00u
#define SVCD_NVC_M_TIME 0xffffff01u
#define SVCD_NVC_M_END  0xffffff02u
#define SVCD_NVC_M_OFF  0xffffff03u
#define SVCD_NVC_M_TIME2 0xffffff04u /* r2 */
#define SVCD_NVC_M_END2  0xffffff05u /* r2 */

enum {
    SVCD_NVC_S_HEADER = 1,
    SVCD_NVC_S_VARS = 2,
    SVCD_NVC_S_INFO = 3,
    SVCD_NVC_S_FORMAT = 4 /* u32 records (the layout of log and keyframe:
                             1 or 2), u32 flags (0).  Absent: 1.  Not the
                             store format (svcd_store_format): a format 2
                             store may hold records 1. */
};

/* How a variable's bytes become its VCD values, as nvc's fst_fmt_* do. */
enum {
    SVCD_NVC_F_INT = 1,      /* count elements of esize bytes, unsigned; each
                                tsize bits of binary, one per handle */
    SVCD_NVC_F_REAL = 2,     /* a double */
    SVCD_NVC_F_PHYSICAL = 3, /* esize-byte integer; aux: units, the largest
                                that divides the value is printed */
    SVCD_NVC_F_CHARS = 4,    /* count handles of size bytes, each byte through
                                aux (a map); no aux: the bytes themselves */
    SVCD_NVC_F_ENUM = 5,     /* esize-byte position; aux: literals */
    SVCD_NVC_F_LOGIC3D = 6,  /* count handles of size elements of esize
                                bytes, codes 0..7 through aux */
    SVCD_NVC_F_VERILOG = 7,  /* count handles of size bytes, (b & 3) through
                                aux */
    SVCD_NVC_F_ANALOG = 8    /* r2 only: a real signal made of events (a
                                level, or a level and a slope).  vartype
                                SVCD_NVC_VT_REAL, esize 8, size 64, count 1,
                                tsize 0, vsize 40 (its svcd_nvc_astate in a
                                keyframe); aux: nothing, or u32 aflags, u32
                                unit_len, unit[unit_len] (the physical
                                unit, "V", "A", ...: UTF-8, no NUL) */
};

/* aflags of an F_ANALOG variable */
enum { SVCD_NVC_AF_LOWPREC = 1 }; /* declared low-precision: every level and
                                     slope is stored as binary32 */
/* The form byte of an analog record */
enum {
    SVCD_NVC_FM_SLOPE = 1, /* a slope follows the level */
    SVCD_NVC_FM_L32 = 2,   /* the level is binary32 (else binary64) */
    SVCD_NVC_FM_S32 = 4,   /* the slope is binary32; needs SLOPE */
    SVCD_NVC_FM_PAST = 8   /* the event began earlier: its time follows; needs SLOPE */
};

/* What forms without a flag show for "not recorded" (wellen, Surfer); in
 * a store it is never a value: it is the M_OFF state.  The token API says
 * "rnan". */
#define SVCD_NVC_NAN_UNRECORDED UINT64_C(0x7ff8000000000002)

/* The state of an F_ANALOG variable: in keyframes, and what a record
 * leaves.  Little-endian, no padding. */
typedef struct svcd_nvc_astate {
    uint64_t level; /* bits of the double (widened if stored narrow) */
    uint64_t slope; /* bits of the double; 0 unless flags & 1 */
    uint64_t t_lo;  /* t_event: when the event began, in the unit of the segment it was */
    uint64_t t_hi;  /*   recorded in; all three zero unless flags & 1 */
    int32_t t_exp;
    uint32_t flags; /* bit 0: has a slope (SVCD_NVC_EV_SLOPE); others 0 */
} svcd_nvc_astate;
#define SVCD_NVC_ASTATE_BYTES 40
#define SVCD_NVC_KF_HEAD2 24

/*----------------------------------------------------------------------
 * r2 record encoders, for a simulator's hot path: no allocation, no
 * library call but memcpy.  Each returns the new write pointer; the
 * caller has made room (svcd_writer_grow): TIME2 <= 19 bytes, END2 <= 14,
 * an analog event <= 21, with FM_PAST <= 41.
 */

/* 1 if d survives double -> float -> double bit for bit.  NaNs never do.
 * Classified by the bits, not by `d != d` or compares: the header is
 * compiled with the includer's flags, and -ffinite-math-only folds those
 * away. */
static inline int svcd_fits32(double d)
{
    uint64_t u;
    memcpy(&u, &d, 8);
    const uint64_t mag = u & UINT64_C(0x7fffffffffffffff);
    if (mag >= UINT64_C(0x7ff0000000000000))
        return mag == UINT64_C(0x7ff0000000000000);   /* inf: 1, NaN: 0 */
    if (mag > UINT64_C(0x47efffffe0000000)) return 0; /* finite, beyond FLT_MAX: no cast */
    volatile float f = (float)d; /* IEEE round to nearest; volatile: no excess precision */
    double b = (double)f;
    return memcmp(&b, &d, 8) == 0;
}

/* The binary32 a low-precision variable stores for d: (float)d, round to
 * nearest even (overflow gives the infinity of its sign); any NaN is
 * 0x7fc00000 */
static inline uint32_t svcd_nvc_narrow32(double d)
{
    uint64_t u;
    uint32_t b;
    memcpy(&u, &d, 8);
    if ((u & UINT64_C(0x7fffffffffffffff)) > UINT64_C(0x7ff0000000000000)) return 0x7fc00000u;
    volatile float f = (float)d;
    float g = f;
    memcpy(&b, &g, 4);
    return b;
}

/* The bits of the double a stored binary32 reads as: (double)f; a NaN is
 * 0x7ff8000000000000 */
static inline uint64_t svcd_nvc_widen32(uint32_t b)
{
    float f;
    double d;
    uint64_t u;
    if ((b & 0x7fffffffu) > 0x7f800000u) return UINT64_C(0x7ff8000000000000);
    memcpy(&f, &b, 4);
    d = (double)f;
    memcpy(&u, &d, 8);
    return u;
}

static inline char *svcd_nvc_put_uvarint(char *wp, uint64_t v)
{
    while (v >= 0x80) {
        *wp++ = (char)(unsigned char)(v | 0x80);
        v >>= 7;
    }
    *wp++ = (char)(unsigned char)v;
    return wp;
}

/* Bytes used; 0 if truncated; -1 if it is not a uvarint of a 64-bit value
 * (more than 10 bytes, or bits past the 64th) */
static inline int svcd_nvc_get_uvarint(const uint8_t *p, size_t avail, uint64_t *v)
{
    uint64_t x = 0;
    for (int i = 0; i < 10; ++i) {
        if ((size_t)i >= avail) return 0;
        const uint8_t b = p[i];
        if (i == 9 && b > 1) return -1;
        x |= (uint64_t)(b & 0x7f) << (7 * i);
        if (!(b & 0x80)) {
            *v = x;
            return i + 1;
        }
    }
    return -1;
}

static inline char *svcd_nvc_put_time2(char *wp, uint64_t dt, uint32_t delta)
{
    const uint32_t tag = SVCD_NVC_M_TIME2;
    memcpy(wp, &tag, 4);
    wp = svcd_nvc_put_uvarint(wp + 4, dt);
    return svcd_nvc_put_uvarint(wp, delta);
}

static inline char *svcd_nvc_put_end2(char *wp, uint64_t dt)
{
    const uint32_t tag = SVCD_NVC_M_END2;
    memcpy(wp, &tag, 4);
    return svcd_nvc_put_uvarint(wp + 4, dt);
}

/* (the two calls below: t_event non-NULL makes a PAST record of an event
 * that has a slope) */
static inline char *svcd_nvc_put_analog_(char *wp, uint32_t var, double level, double slope,
                                         uint32_t aflags, const svcd_time *now,
                                         const svcd_time *past, svcd_nvc_astate *st)
{
    const int low = (aflags & SVCD_NVC_AF_LOWPREC) != 0;
    uint64_t lb, sb;
    uint32_t l32 = 0, s32 = 0;
    unsigned form = 0;
    memcpy(&lb, &level, 8);
    memcpy(&sb, &slope, 8);
    if (low || svcd_fits32(level)) {
        l32 = svcd_nvc_narrow32(level);
        lb = svcd_nvc_widen32(l32);
        form |= SVCD_NVC_FM_L32;
    }
    /* The slope as it would be stored; +0.0 there: a level */
    if (low) {
        s32 = svcd_nvc_narrow32(slope);
        sb = svcd_nvc_widen32(s32);
        if (s32) form |= SVCD_NVC_FM_SLOPE | SVCD_NVC_FM_S32;
    } else if (sb) {
        form |= SVCD_NVC_FM_SLOPE;
        if (svcd_fits32(slope)) {
            s32 = svcd_nvc_narrow32(slope);
            form |= SVCD_NVC_FM_S32;
        }
    }
    if (past && (form & SVCD_NVC_FM_SLOPE)) {
        form |= SVCD_NVC_FM_PAST;
        now = past;
    }
    memcpy(wp, &var, 4);
    wp[4] = (char)form;
    wp += 5;
    if (form & SVCD_NVC_FM_L32) {
        memcpy(wp, &l32, 4);
        wp += 4;
    } else {
        memcpy(wp, &lb, 8);
        wp += 8;
    }
    if (form & SVCD_NVC_FM_S32) {
        memcpy(wp, &s32, 4);
        wp += 4;
    } else if (form & SVCD_NVC_FM_SLOPE) {
        memcpy(wp, &sb, 8);
        wp += 8;
    }
    if (form & SVCD_NVC_FM_PAST) {
        memcpy(wp, &now->lo, 8);
        memcpy(wp + 8, &now->hi, 8);
        memcpy(wp + 16, &now->exp, 4);
        wp += 20;
    }
    if (st) {
        st->level = lb;
        if (form & SVCD_NVC_FM_SLOPE) {
            st->slope = sb;
            st->t_lo = now->lo;
            st->t_hi = now->hi;
            st->t_exp = now->exp;
            st->flags = 1;
        } else {
            st->slope = 0;
            st->t_lo = st->t_hi = 0;
            st->t_exp = 0;
            st->flags = 0;
        }
    }
    return wp;
}

/* An event of analog variable var at the log's `now` (the time of the
 * last TIME2, base + offset with the segment's exponent).  slope is per
 * second; a slope stored as +0.0 makes a level.  aflags: the variable's.
 * If st != NULL it is set to the state the record leaves: what was
 * stored, widened; t_event = *now as given for a slope, zero for a level. */
static inline char *svcd_nvc_put_analog(char *wp, uint32_t var, double level, double slope,
                                        uint32_t aflags, const svcd_time *now,
                                        svcd_nvc_astate *st)
{
    return svcd_nvc_put_analog_(wp, var, level, slope, aflags, now, NULL, st);
}

/* The event in st again (a variable selected back on): with a slope, the
 * PAST form with its own t_event; else a plain level.  st is what the
 * record leaves, so it is not written to. */
static inline char *svcd_nvc_put_analog_past(char *wp, uint32_t var, const svcd_nvc_astate *st,
                                             uint32_t aflags)
{
    double level, slope = 0.0;
    svcd_time t;
    memcpy(&level, &st->level, 8);
    if (st->flags & 1) memcpy(&slope, &st->slope, 8);
    t.lo = st->t_lo;
    t.hi = st->t_hi;
    t.exp = st->t_exp;
    t.zero = 0;
    return svcd_nvc_put_analog_(wp, var, level, slope, aflags, &t, &t, NULL);
}

/* The reading side: p is at the form byte (after the tag).  Bytes used; 0
 * if truncated; -1 if the form is bad (unknown bits, S32 or PAST without
 * SLOPE, a stored slope of +0.0, a PAST time with no such exponent).  st
 * is the state the record leaves; now as svcd_nvc_put_analog. */
static inline int svcd_nvc_get_analog(const uint8_t *p, size_t avail, const svcd_time *now,
                                      svcd_nvc_astate *st)
{
    if (avail < 1) return 0;
    const unsigned form = p[0];
    if (form & ~15u) return -1;
    if ((form & (SVCD_NVC_FM_S32 | SVCD_NVC_FM_PAST)) && !(form & SVCD_NVC_FM_SLOPE)) return -1;
    const size_t ln = (form & SVCD_NVC_FM_L32) ? 4 : 8;
    const size_t sn = !(form & SVCD_NVC_FM_SLOPE) ? 0 : (form & SVCD_NVC_FM_S32) ? 4 : 8;
    const size_t n = 1 + ln + sn + ((form & SVCD_NVC_FM_PAST) ? 20 : 0);
    if (avail < n) return 0;
    const uint8_t *q = p + 1;
    if (ln == 4) {
        uint32_t b;
        memcpy(&b, q, 4);
        st->level = svcd_nvc_widen32(b);
    } else
        memcpy(&st->level, q, 8);
    q += ln;
    if (!sn) {
        st->slope = 0;
        st->t_lo = st->t_hi = 0;
        st->t_exp = 0;
        st->flags = 0;
        return (int)n;
    }
    if (sn == 4) {
        uint32_t b;
        memcpy(&b, q, 4);
        if (!b) return -1;
        st->slope = svcd_nvc_widen32(b);
    } else {
        memcpy(&st->slope, q, 8);
        if (!st->slope) return -1;
    }
    q += sn;
    if (form & SVCD_NVC_FM_PAST) {
        memcpy(&st->t_lo, q, 8);
        memcpy(&st->t_hi, q + 8, 8);
        memcpy(&st->t_exp, q + 16, 4);
        if (st->t_exp < SVCD_EXP_MIN || st->t_exp > SVCD_EXP_MAX) return -1;
    } else {
        st->t_lo = now->lo;
        st->t_hi = now->hi;
        st->t_exp = now->exp;
    }
    st->flags = 1;
    return (int)n;
}

/*----------------------------------------------------------------------
 * Reading
 */

/* FST variable types that change the VCD syntax (fstapi.h values). */
#define SVCD_NVC_VT_REAL 3        /* FST_VT_VCD_REAL: r%.16g */
#define SVCD_NVC_VT_GEN_STRING 21 /* FST_VT_GEN_STRING: s<escaped> */

typedef struct svcd_nvc_var {
    uint32_t fmt;     /* SVCD_NVC_F_* */
    uint32_t vartype; /* FST variable type */
    uint32_t esize;   /* bytes of one element of the signal */
    uint32_t size;    /* the FST variable's length (bits or characters) */
    uint32_t count;   /* handles */
    uint32_t tsize;   /* bits of the type (INT) */
    uint32_t vsize;   /* bytes of the signal's value in a record */
    uint32_t auxlen;
} svcd_nvc_var;

/* aux of ENUM: u32 count, u32 size, then count strings of size bytes (NUL
 * padded).  aux of PHYSICAL: u32 n, then n units, largest first, each
 * i64 multiple, u32 length, name bytes padded to 4. */

/* Write a VCD file equivalent to the one `nvc --format=vcd` writes: the
 * same header and, at the end of each time step, the variables whose
 * values changed (delta cycles are folded).
 *
 * A VCD cannot carry a slope: a real variable is one "r%.16g" line per
 * event whose level token differs from the last one written -- the level
 * at the event's time, nothing between events.  When the store has events
 * with a slope the file starts with "$comment svcd: N events with a slope
 * written as levels; svcd export-events has them $end" and the sentence
 * goes to stderr.  Times are store units (the header's $timescale; the
 * header is never rewritten), so a store with a segment finer than its
 * unit, or with a unit below 1 fs, is refused. */
int svcd_nvc_export_vcd(svcd_store *s, const char *out, char *err, size_t errlen);

/* Replay a store with values formatted, for readers (Surfer).  Times are
 * the records' for r1, store units for r2 (which fails with "replay: this
 * store has steps finer than its unit (use svcd_nvc_xreplay)" when a
 * segment's unit is finer); a real is "r%.16g" of its level, so a change
 * of slope alone is not seen here.  time() is
 * called for every time step in order -- kind FIRST for the first, STEP,
 * and END for the end of the simulation when it is a later time -- and
 * after it value() for each handle whose value changed in the step, as
 * the VCD token ("1", "b0101", "r0.5", "sabc"; a string's bytes are
 * raw, not escaped as in a VCD file).  In
 * the FIRST step every handle is passed.  Only handles h with
 * want[h] != 0 (h < nwant) are passed; want = NULL passes all.  Delta
 * cycles are folded into their step. */
enum { SVCD_NVC_FIRST = 0, SVCD_NVC_STEP = 1, SVCD_NVC_END = 2 };
typedef void (*svcd_nvc_time_fn)(void *user, uint64_t t, int kind);
typedef void (*svcd_nvc_value_fn)(void *user, uint32_t handle, const char *tok, size_t len);
int svcd_nvc_replay(svcd_store *s, const uint8_t *want, size_t nwant, svcd_nvc_time_fn time,
                    svcd_nvc_value_fn value, void *user, char *err, size_t errlen);

/* The same for count segments from first, starting from the keyframe
 * of the segment before: what a whole replay passes for those segments.
 * Segments can be replayed in parallel this way (each caller with its
 * own svcd_store). */
int svcd_nvc_replay_segments(svcd_store *s, size_t first, size_t count, const uint8_t *want,
                             size_t nwant, svcd_nvc_time_fn time, svcd_nvc_value_fn value,
                             void *user, char *err, size_t errlen);

/* The same for segment seg, the one after the last saved (see
 * svcd_store_tail): its first len committed bytes, from the keyframe
 * before it.  If the writer has saved it meanwhile, its saved log is
 * used, to the same length. */
int svcd_nvc_replay_tail(svcd_store *s, size_t seg, size_t len, const uint8_t *want,
                         size_t nwant, svcd_nvc_time_fn time, svcd_nvc_value_fn value,
                         void *user, char *err, size_t errlen);

/* Exact events.  The same replays with exact times and, for real
 * variables, the events themselves instead of "r%.16g" text.
 *
 * time() gets every time step in order, t in the unit of its segment (not
 * canonical; compare with svcd_time_cmp).  For r1 records t is the
 * record's time with the exponent of the schema header's $timescale (-15
 * if it has none).  value() gets the handles that are not real, as
 * svcd_nvc_value_fn.  event() gets the real variables (F_ANALOG, and
 * handle[0] of F_REAL as levels with the record's exact double); with
 * event NULL they go to value() as tokens.
 *
 * Per time step a real variable gives at most one event, its state at the
 * end of the step: none if that is the event passed last (the same level
 * again; the same level and slope with the same t_event, as a PAST record
 * restates it), one with SVCD_NVC_EV_UNRECORDED when it had an M_OFF and
 * is off.  A slope given again at a later step is passed: the line
 * starts again there.  In the first step of a whole replay every wanted
 * handle is passed. */
enum { SVCD_NVC_EV_SLOPE = 1,        /* slope is stored; else it reads +0.0 */
       SVCD_NVC_EV_UNRECORDED = 2 }; /* not recorded from this step: level
                                        has the bits SVCD_NVC_NAN_UNRECORDED */

typedef struct svcd_nvc_event {
    uint32_t handle; /* FST handle (the variable's handle[0]) */
    uint32_t var;    /* store variable */
    uint32_t flags;  /* SVCD_NVC_EV_* */
    uint32_t zero;
    double level;
    double slope;      /* per second */
    svcd_time t_event; /* with SVCD_NVC_EV_SLOPE: when the event began (the
                          step's time, or earlier: after a PAST record or a
                          start from a keyframe), as recorded.  Else all
                          zero: a level has none. */
} svcd_nvc_event;      /* 56 bytes */

typedef struct svcd_nvc_sink {
    void (*time)(void *user, const svcd_time *t, int kind); /* SVCD_NVC_FIRST/STEP/END */
    void (*value)(void *user, uint32_t handle, const char *tok, size_t len); /* NULL: not wanted */
    void (*event)(void *user, const svcd_nvc_event *ev); /* NULL: reals go to value() */
    void *user;
} svcd_nvc_sink;

/* As svcd_nvc_replay / _segments / _tail: same want, same folding */
int svcd_nvc_xreplay(svcd_store *s, const uint8_t *want, size_t nwant, const svcd_nvc_sink *k,
                     char *err, size_t errlen);
int svcd_nvc_xreplay_segments(svcd_store *s, size_t first, size_t count, const uint8_t *want,
                              size_t nwant, const svcd_nvc_sink *k, char *err, size_t errlen);
int svcd_nvc_xreplay_tail(svcd_store *s, size_t seg, size_t len, const uint8_t *want, size_t nwant,
                          const svcd_nvc_sink *k, char *err, size_t errlen);

/* As svcd_nvc_xreplay, and after the saved segments what is not saved yet
 * of a store that is being written, as one look gives it
 * (svcd_store_unsaved): the whole logs of the segments still being saved
 * and the bytes committed in the open one.  *reached and *flags (either
 * may be NULL): what svcd_nvc_reached says of that same look, so a
 * caller can tell which times the replay has the values of.  0 or -1. */
int svcd_nvc_xreplay_live(svcd_store *s, const uint8_t *want, size_t nwant, const svcd_nvc_sink *k,
                          svcd_time *reached, unsigned *flags, char *err, size_t errlen);

/* The event in force at t for each wanted real handle, from the keyframe
 * before the segment holding t and that segment's log up to t (no earlier
 * segment is read).  The segment holding t is the last one whose base is
 * <= t, by exact compare (store-unit t_first/t_last cannot tell segments
 * within one store-unit tick apart; this choice takes in continuation
 * segments).  Handles in ascending order.  t before the first step:
 * nothing is passed, 0 is returned.  r2 only (r1: -1, "... this store has
 * r1 records").
 *
 * A store that is being written (a writer's unsaved segments can be
 * read: same host, same cache): the segments that are sealed and still
 * being saved and the bytes committed in the open one count as saved
 * segments do, and a value is defined up to the time reached
 * (svcd_nvc_reached).  While the segment before the one holding t is
 * being saved its keyframe is not to be had: the replay then starts from
 * the last saved keyframe and runs the logs between.  For a later t
 * nothing is passed and -1 is returned with "reals_at: T is after the
 * time the run has reached (R): not known yet" ("reals_at: nothing is
 * recorded yet (the run is at its start)" when there is no time at all).
 *
 * A finished store (no open segment): t beyond its end gives the last
 * events -- a slope is carried on past the end of the run. */
int svcd_nvc_reals_at(svcd_store *s, const svcd_time *t, const uint8_t *want, size_t nwant,
                      void (*event)(void *user, const svcd_nvc_event *ev), void *user,
                      char *err, size_t errlen);

/* How far the store goes, exact: the latest of the time reached at the
 * last seal that is saved (the last keyframe's time) and, of each
 * segment that is not saved yet (svcd_store_unsaved: the ones being
 * saved, and the open one after them), the last step in its log and its
 * 64-bit time of its last commit -- which is in store units, so where a
 * step that recorded nothing moved the time reached, t is its floor in
 * store units: a lower bound that is never past the time reached.  r1
 * records: with the header's exponent.
 * *flags (may be NULL): SVCD_NVC_R_OPEN when unsaved segments of a
 * writer were read (the run is not finished; without it t is the end of
 * what is saved), SVCD_NVC_R_NONE when there is no time at all (nothing
 * saved, nothing committed: *t is zero).  0 or -1. */
enum { SVCD_NVC_R_OPEN = 1, SVCD_NVC_R_NONE = 2 };
int svcd_nvc_reached(svcd_store *s, svcd_time *t, unsigned *flags, char *err, size_t errlen);
/* The same of a look the caller has taken (segs, n of
 * svcd_store_unsaved, the store not listed again since: else -1), for
 * what shows several things of one look. */
int svcd_nvc_reached_at(svcd_store *s, const svcd_unsaved *segs, size_t n, svcd_time *t,
                        unsigned *flags, char *err, size_t errlen);

/* The time reached when saved segment seg was sealed (its keyframe's
 * time), exact: for r1 records the keyframe's time with the header's
 * exponent.  0 or -1. */
int svcd_nvc_seg_end(svcd_store *s, size_t seg, svcd_time *t, char *err, size_t errlen);

/* The store as lossless text, one line per fact (times canonical, so the
 * text does not depend on how the run was cut into segments or which unit
 * a segment used; two runs of one design are equal iff their texts are):
 *
 *   svcd-events 1
 *   unit <mul>e<exp>                    the store unit; "unit -": none declared
 *   var <handle> <real|other> <aflags> <unit|-> <dotted path>
 *                                       one per path of svcd_nvc_names(), by handle
 *   T <count> <exp> <F|S|E>             a time step: first, step, end
 *   L <handle> <level:016x> # <level>   a level
 *   S <handle> <level:016x> <slope:016x> <count> <exp> # <level> <slope>
 *                                       a level and a slope; count, exp: t_event
 *   U <handle>                          not recorded from this step
 *   V <handle> <token>                  a handle that is not real; bytes
 *                                       outside 0x21..0x7e and '\' as \ooo
 *
 * Everything after " # " is a comment for people (%.17g).  REALS: no V
 * lines and only the real variables.  PARTS: replayed segment by segment,
 * each from the keyframe before it (the text is the same).  Both ways
 * take in the committed bytes of a segment still open. */
enum { SVCD_NVC_XE_REALS = 1, SVCD_NVC_XE_PARTS = 2 };
int svcd_nvc_export_events(svcd_store *s, FILE *f, unsigned flags, char *err, size_t errlen);

/* The VCD header in the schema (inside the store: valid while it is
 * open) and the largest FST handle in it. */
int svcd_nvc_vcd_header(svcd_store *s, const char **text, size_t *len, uint32_t *max_handle,
                        char *err, size_t errlen);

/* Replay every segment's log from the previous keyframe and compare: the
 * values of recorded variables, and the keyframe's off-bitmap against the
 * variables the log left unrecorded. */
int svcd_nvc_verify(svcd_store *s, char *err, size_t errlen);

typedef struct svcd_nvc_counts {
    uint64_t vars, values, steps, deltas, bytes; /* values counts analog records too */
    uint64_t offs;       /* M_OFF records: spans not recorded */
    uint64_t kf_bitmaps; /* segments whose keyframe has an off-bitmap */
    uint64_t reals;      /* F_ANALOG variables */
    uint64_t lowprec;    /* of them, low-precision */
    uint64_t events;     /* analog records */
    uint64_t slopes;     /* with a slope */
    uint64_t level32, slope32; /* stored narrow */
    uint64_t past;       /* PAST records */
    uint32_t records;    /* 1 or 2 */
    uint32_t zero;
} svcd_nvc_counts;
/* The saved segments */
int svcd_nvc_count(svcd_store *s, svcd_nvc_counts *c, char *err, size_t errlen);
/* The same with what is not saved yet of a store that is being written
 * (svcd_store_unsaved): the segments being saved, whole, and the bytes
 * committed in the open one.  1 when there is any (*open_seq the number
 * of the last of them -- the open one, when there is one -- and
 * *open_len the bytes counted of it; either may be NULL), 0 when not
 * (then the counts are svcd_nvc_count's), -1. */
int svcd_nvc_count_live(svcd_store *s, svcd_nvc_counts *c, uint64_t *open_seq, uint64_t *open_len,
                        char *err, size_t errlen);
/* The same of a look the caller has taken (as svcd_nvc_reached_at) */
int svcd_nvc_count_at(svcd_store *s, const svcd_unsaved *segs, size_t n, svcd_nvc_counts *c,
                      char *err, size_t errlen);

/* The variable (the writer's unit for SELECT) of each FST handle: out[h]
 * for h < n, UINT32_MAX for handles that are not in the store.  0 or -1. */
int svcd_nvc_var_of_handles(svcd_store *s, uint32_t *out, size_t n, char *err, size_t errlen);

/* The FST handles that are real variables to the event functions (an
 * F_ANALOG variable's, handle[0] of an F_REAL one): out[h] = 1 for those
 * with h < n, 0 for every other.  0 or -1. */
int svcd_nvc_real_handles(svcd_store *s, uint8_t *out, size_t n, char *err, size_t errlen);

/* Every $var of the schema's VCD header, as a dotted path (scopes and
 * name as the header has them, e.g. "t1.u.cnt[7:0]"), its variable and
 * its handle; aliases (one handle in several scopes) are passed once per
 * path.  0 or -1. */
int svcd_nvc_names(svcd_store *s,
                   void (*fn)(void *user, const char *path, uint32_t var, uint32_t handle),
                   void *user, char *err, size_t errlen);

/* The records the schema declares (1, 2), and per variable its format
 * (SVCD_NVC_F_*), its analog flags and its physical unit (not NUL
 * terminated; none: NULL, 0).  var NULL: the records only.  0 or -1. */
int svcd_nvc_schema_info(svcd_store *s, uint32_t *records,
                         void (*var)(void *user, uint32_t var, uint32_t fmt, uint32_t aflags,
                                     const char *unit, size_t unit_len),
                         void *user, char *err, size_t errlen);

#ifdef __cplusplus
}
#endif

#endif
