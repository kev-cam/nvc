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
 *
 * Every segment starts with a TIME record.  Values are in the simulator's
 * own byte order and layout (the schema says how to read them).  The
 * keyframe of a segment is u64 time, then every variable's vsize bytes in
 * index order: the values at the end of the segment's log.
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

/* Replay every segment's log from the previous keyframe and compare. */
int svcd_nvc_verify(svcd_store *s, char *err, size_t errlen);

typedef struct svcd_nvc_counts {
    uint64_t vars, values, steps, deltas, bytes;
} svcd_nvc_counts;
int svcd_nvc_count(svcd_store *s, svcd_nvc_counts *c, char *err, size_t errlen);

#ifdef __cplusplus
}
#endif

#endif
