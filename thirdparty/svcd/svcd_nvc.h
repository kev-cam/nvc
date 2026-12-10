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
 */
#ifndef SVCD_NVC_H
#define SVCD_NVC_H

#include "svcd.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SVCD_NVC_DIALECT "nvc"

#define SVCD_NVC_M_BASE 0xffffff00u
#define SVCD_NVC_M_TIME 0xffffff01u
#define SVCD_NVC_M_END  0xffffff02u
#define SVCD_NVC_M_OFF  0xffffff03u

enum {
    SVCD_NVC_S_HEADER = 1,
    SVCD_NVC_S_VARS = 2,
    SVCD_NVC_S_INFO = 3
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
    SVCD_NVC_F_VERILOG = 7   /* count handles of size bytes, (b & 3) through
                                aux */
};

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
 * values changed (delta cycles are folded). */
int svcd_nvc_export_vcd(svcd_store *s, const char *out, char *err, size_t errlen);

/* Replay a store with values formatted, for readers (Surfer).  time() is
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

/* The VCD header in the schema (inside the store: valid while it is
 * open) and the largest FST handle in it. */
int svcd_nvc_vcd_header(svcd_store *s, const char **text, size_t *len, uint32_t *max_handle,
                        char *err, size_t errlen);

/* Replay every segment's log from the previous keyframe and compare: the
 * values of recorded variables, and the keyframe's off-bitmap against the
 * variables the log left unrecorded. */
int svcd_nvc_verify(svcd_store *s, char *err, size_t errlen);

typedef struct svcd_nvc_counts {
    uint64_t vars, values, steps, deltas, bytes;
    uint64_t offs;       /* M_OFF records: spans not recorded */
    uint64_t kf_bitmaps; /* segments whose keyframe has an off-bitmap */
} svcd_nvc_counts;
int svcd_nvc_count(svcd_store *s, svcd_nvc_counts *c, char *err, size_t errlen);

/* The variable (the writer's unit for SELECT) of each FST handle: out[h]
 * for h < n, UINT32_MAX for handles that are not in the store.  0 or -1. */
int svcd_nvc_var_of_handles(svcd_store *s, uint32_t *out, size_t n, char *err, size_t errlen);

/* Every $var of the schema's VCD header, as a dotted path (scopes and
 * name as the header has them, e.g. "t1.u.cnt[7:0]"), its variable and
 * its handle; aliases (one handle in several scopes) are passed once per
 * path.  0 or -1. */
int svcd_nvc_names(svcd_store *s,
                   void (*fn)(void *user, const char *path, uint32_t var, uint32_t handle),
                   void *user, char *err, size_t errlen);

#ifdef __cplusplus
}
#endif

#endif
