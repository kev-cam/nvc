//
//  Copyright (C) 2013-2024  Nick Gasson
//
//  This program is free software: you can redistribute it and/or modify
//  it under the terms of the GNU General Public License as published by
//  the Free Software Foundation, either version 3 of the License, or
//  (at your option) any later version.
//
//  This program is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program.  If not, see <http://www.gnu.org/licenses/>.
//

#include "util.h"
#include "array.h"
#include "common.h"
#include "diag.h"
#include "fstapi.h"
#include "hash.h"
#include "jit/jit-layout.h"
#include "option.h"
#include "rt/model.h"
#include "rt/rt.h"
#include "rt/structs.h"
#include "rt/wave.h"
#include "thread.h"
#include "tree.h"
#include "type.h"
#include "vlog/vlog-node.h"
#include "vlog/vlog-util.h"

#include <assert.h>
#include <unistd.h>
#include <limits.h>
#include <string.h>
#include <time.h>

#ifdef __linux__
#include "svcd/svcd.h"
#include "svcd/svcd_nvc.h"
#define HAVE_SVCD 1
#endif

#if !defined __CYGWIN__ && !defined __MINGW32__
#include <libgen.h>
#endif

#define USE_FST_ENUMS 0

typedef struct {
   char  *text;
   size_t len;
} glob_t;

typedef A(glob_t) glob_array_t;

typedef struct _fst_data fst_data_t;

typedef void (*fst_fmt_fn_t)(rt_watch_t *, fst_data_t *);

typedef struct {
   int64_t  mult;
   char    *name;
} fst_unit_t;

typedef struct {
   unsigned  count;
   unsigned  size;
   char     *strings;
} fst_enum_t;

typedef struct {
   fst_fmt_fn_t                 fn;
   enum fstVarType              vartype;
   enum fstSupplementalDataType sdt;
   unsigned                     size;
   bool                         packed;   // An array of it is one bit vector
   union {
      const char    *map;
      fst_unit_t    *units;
      fst_enum_t     literals;
      fstEnumHandle  enumh;
   } u;
} fst_type_t;

typedef struct {
   char *path;      // ":tb:u1", lower case
   char *spec;      // As given, for messages
   int   levels;    // 0: every level below
   bool  matched;   // Names an instance or a signal of the design
} dump_scope_t;

typedef struct _fst_data {
   wave_dumper_t *dumper;
   fst_type_t    *type;
   rt_watch_t    *watch;
   tree_t         decl;
   rt_signal_t   *signal;
   unsigned       size;
   unsigned       count;
   unsigned       index;    // In wave_dumper_t's dumped
   unsigned       vsize;    // svcd: bytes of the signal's value
   rt_tap_t      *tap;      // svcd: the in-line receiver it is dumped by
   bool           svcd_off;      // svcd: its M_OFF is in the log, no tap
   bool           svcd_pending;  // svcd: no tap, its M_OFF is due
#ifdef HAVE_SVCD
   bool           analog;        // svcd: a scalar real, recorded as events
   uint32_t       aflags;        // svcd: its SVCD_NVC_AF_* bits
   svcd_nvc_astate ast;          // svcd: the event the log has for it
#endif
   fstHandle      handle[];
} fst_data_t;

typedef A(fst_data_t *) data_array_t;

typedef struct {
   int64_t      length;
   int64_t      msb;
   int64_t      lsb;
   range_kind_t dir;
} fst_dim_t;

typedef struct {
   FILE       *file;
   int         colour;
   text_buf_t *hier;
   bool        end_of_record;
} gtkw_writer_t;

typedef struct _wave_dumper {
   tree_t         top;
   void          *fst_ctx;
   rt_model_t    *model;
   gtkw_writer_t *gtkw;
   FILE          *vcdfile;
   char          *tmpfst;
   uint64_t       last_time;
   jit_t         *jit;
   hash_t        *typecache;
   fst_type_t    *datatypes[DT_STRING + 1];
   data_array_t   dumped;
   hash_t        *bysignal;   // rt_signal_t -> fst_data_t
   tree_t         rename_decl;   // Dumped as RENAME here: an alias of it
   ident_t        rename;
#ifdef HAVE_SVCD
   svcd_writer   *svcd;       // --format=svcd: the store, else NULL
   char          *svcd_wp;    // Write pointer in the store's log
   int            svcd_lock;  // Taps run on the thread of the change
   bool           svcd_mark;  // The next record needs a TIME before it
   uint64_t       svcd_now;
   unsigned       svcd_delta;
   uint64_t       svcd_first; // Time of the first record of the segment
   char          *svcd_hier;  // The FST file the declarations go to
   const svcd_ctl_poll *svcd_ctl;  // The control channel, NULL if none
   data_array_t   svcd_pend;  // Selected out at a step before: M_OFF due
   uint64_t       svcd_pend_t;  // The step they were selected out at
   unsigned       svcd_noff;  // How many have their M_OFF in the log
#endif
} wave_dumper_t;

static glob_array_t incl;
static glob_array_t excl;
static A(dump_scope_t) scopes;

static void fst_process_signal(wave_dumper_t *wd, rt_scope_t *scope, tree_t d,
                               type_t type, text_buf_t *tb);
static bool wave_should_dump(rt_scope_t *scope, ident_t id);
static void wave_mark_scope(const char *path);
static void wave_check_scopes(void);

// Is D an implicit signal X'DRIVER or X'OTHER (--std=2040): what a port or
// signal sends and what it is handed.  They are dumped next to X.
static bool is_driver_or_other(tree_t d)
{
   if (tree_kind(d) != T_IMPLICIT_SIGNAL)
      return false;

   const implicit_kind_t kind = tree_subkind(d);
   return kind == IMPLICIT_DRIVER || kind == IMPLICIT_OTHER;
}

// The name D is dumped under: its own, but X'DRIVER and X'OTHER (implicit
// signals named X$driver and X$other) as X'driver and X'other, next to X.
// (An external name reaches them as X.driver, but X is a variable when it
// is a scalar, and a record's scope holds its fields only.)
static ident_t wave_decl_name(tree_t d)
{
   ident_t id = tree_ident(d);
   if (!is_driver_or_other(d))
      return id;

   char *name LOCAL = xstrdup(istr(id));
   char *dollar = strchr(name, '$');
   if (dollar == NULL)
      return id;
   *dollar = '\'';
   return ident_new(name);
}

// The name D's variable or record scope is given here: an alias of an
// external name dumps the object it names under the alias's name
static ident_t wave_var_name(wave_dumper_t *wd, tree_t d)
{
   if (d == wd->rename_decl)
      return wd->rename;
   else
      return wave_decl_name(d);
}

static bool should_dump_array(tree_t where, unsigned length)
{
   const unsigned limit = opt_get_int(OPT_DUMP_ARRAYS);
   if (limit > 0 && length <= limit)
      return true;

   static bool warned = false;
   if (warned || limit > 0)
      return false;

   notef("arrays of composite types such as %s are not not dumped by default, "
         "pass $bold$--dump-arrays$$ to include these in the waveform dump",
         type_pp(tree_type(where)));

   warned = true;
   return false;
}

// A VCD file with no variables.  The FST reader refuses an FST file with
// none (fstReaderOpen fails), so the conversion below cannot make it.
static void vcd_write_empty(FILE *f, uint64_t now)
{
   const time_t t = time(NULL);
   fprintf(f, "$date\n\t%s$end\n", ctime(&t));
   fprintf(f, "$version\n\t%s\n$end\n", PACKAGE_STRING);
   fprintf(f, "$timescale\n\t1fs\n$end\n");
   fprintf(f, "$enddefinitions $end\n");
   fprintf(f, "#%"PRIu64"\n", now);
}

static void fst_close(rt_model_t *m, void *arg)
{
   wave_dumper_t *wd = arg;

   const uint64_t now = model_now(m, NULL);
   fstWriterEmitTimeChange(wd->fst_ctx, now);
   fstWriterClose(wd->fst_ctx);

   if (wd->dumped.count == 0)
      warnf("no signals were written to the waveform dump: none matched "
            "the include patterns or scopes, or none had a type that can "
            "be dumped");

   if (wd->vcdfile && wd->dumped.count == 0)
      vcd_write_empty(wd->vcdfile, now);
   else if (wd->vcdfile) {
      void *xc = fstReaderOpen(wd->tmpfst);
      if (xc == NULL)
         fatal("fstReaderOpen failed for temporary FST file");

      // A design translated from Verilog (--std=2040) gets a plain IEEE
      // 1364 VCD: no $attrbegin extensions
      fstReaderSetVcdExtensions(xc, standard() != STD_MX);
      if (!fstReaderProcessHier(xc, wd->vcdfile))
         fatal("fstReaderProcessHier failed");

      fstReaderSetFacProcessMaskAll(xc);
      fstReaderIterBlocks(xc, NULL, NULL, wd->vcdfile);

      fstReaderClose(xc);
   }

   if (wd->vcdfile) {
      fclose(wd->vcdfile);
      wd->vcdfile = NULL;

      if (unlink(wd->tmpfst) != 0)
         fatal_errno("unlink: %s", wd->tmpfst);

#if !defined __CYGWIN__ && !defined __MINGW32__
      char *tmpdir = dirname(wd->tmpfst);
      if (rmdir(tmpdir) != 0)
         fatal_errno("unlink: %s", tmpdir);
#endif

      free(wd->tmpfst);
      wd->tmpfst = NULL;
   }

   wd->fst_ctx = NULL;
   wd->model   = NULL;
}

static inline void fst_write_binary(uint64_t val, size_t size, char *buf)
{
   for (size_t j = 0; j < size; j++)
      buf[size - 1 - j] = (val & (UINT64_C(1) << j)) ? '1' : '0';
   buf[size] = '\0';
}

static void fst_fmt_int(rt_watch_t *w, fst_data_t *data)
{
   uint64_t val[data->count];
   signal_expand(data->signal, val, data->count);

   for (int i = 0; i < data->count; i++) {
      char buf[data->type->size + 1];
      fst_write_binary(val[i], data->type->size, buf);

      fstWriterEmitValueChange(data->dumper->fst_ctx, data->handle[i], buf);
   }
}

static void fst_fmt_real(rt_watch_t *w, fst_data_t *data)
{
   const void *buf = signal_value(data->signal);
   fstWriterEmitValueChange(data->dumper->fst_ctx, data->handle[0], buf);
}

static void fst_fmt_physical(rt_watch_t *w, fst_data_t *data)
{
   uint64_t val;
   signal_expand(data->signal, &val, 1);

   fst_unit_t *unit = data->type->u.units;
   while ((val % unit->mult) != 0)
      ++unit;

   char buf[128];
   checked_sprintf(buf, sizeof(buf), "%"PRIi64" %s",
                   val / unit->mult, unit->name);

   fstWriterEmitVariableLengthValueChange(
      data->dumper->fst_ctx, data->handle[0], buf, strlen(buf));
}

static void fst_fmt_chars(rt_watch_t *w, fst_data_t *data)
{
   const uint8_t *p = signal_value(data->signal);
   for (int i = 0; i < data->count; i++, p += data->size) {
      if (likely(data->type->u.map != NULL)) {
         char buf[data->size];
         for (int j = 0; j < data->size; j++)
            buf[j] = data->type->u.map[p[j]];
         fstWriterEmitValueChange(data->dumper->fst_ctx, data->handle[i], buf);
      }
      else
         fstWriterEmitVariableLengthValueChange(
            data->dumper->fst_ctx, data->handle[i], p, data->size);
   }
}

#if !USE_FST_ENUMS
static void fst_fmt_enum(rt_watch_t *w, fst_data_t *data)
{
   uint64_t val;
   signal_expand(data->signal, &val, 1);

   fst_enum_t *e = &(data->type->u.literals);
   assert(val < e->count);

   const char *literal = e->strings + val * e->size;
   fstWriterEmitVariableLengthValueChange(data->dumper->fst_ctx,
                                          data->handle[0],
                                          literal,
                                          strnlen(literal, e->size));
}
#endif

// The sv2vhdl library's 3D logic (lib/sv2vhdl/logic3d_types_pkg.vhd), the
// type the Verilog translator gives every net and variable bit: an integer
// subtype 0 to 7 whose bits are value, driven and uncertain.  It is dumped
// as four-state logic, by its own name or a subtype's (RESOLVED_LOGIC3D):
//   0 L (undriven 0) and 2 (0) -> 0,  1 H (undriven 1) and 3 (1) -> 1,
//   4 Z -> z,  5 W (weak unknown), 6 X and 7 U -> x
static const char logic3d_map[8] = { '0', '1', '0', '1', 'z', 'x', 'x', 'x' };

static bool is_sv2vhdl_logic3d(type_t type)
{
   static ident_t name = NULL;
   if (name == NULL)
      name = ident_new("SV2VHDL.LOGIC3D_TYPES_PKG.LOGIC3D");

   return type_kind(type) == T_SUBTYPE && type_has_ident(type)
      && type_ident(type) == name;
}

static void fst_fmt_logic3d(rt_watch_t *w, fst_data_t *data)
{
   // data->count variables of data->size bits each, one element per bit,
   // in signal order (the leftmost element is the first character)
   const uint8_t *p = signal_value(data->signal);
   const unsigned esize = signal_size(data->signal);

   for (int i = 0; i < data->count; i++) {
      char buf[data->size];
      for (int j = 0; j < data->size; j++, p += esize) {
         uint64_t code;
         switch (esize) {
         case 1: code = *p; break;
         case 2: code = *(const uint16_t *)p; break;
         case 4: code = *(const uint32_t *)p; break;
         default: code = *(const uint64_t *)p; break;
         }
         buf[j] = code < 8 ? logic3d_map[code] : 'x';
      }
      fstWriterEmitValueChange(data->dumper->fst_ctx, data->handle[i], buf);
   }
}

static void fst_fmt_verilog(rt_watch_t *w, fst_data_t *data)
{
   static const char map[] = "01zx";
   const uint8_t *p = signal_value(data->signal);
   for (int i = 0; i < data->count; i++, p += data->size) {
      char buf[data->size];
      for (int j = 0; j < data->size; j++)
         buf[j] = map[p[j] & 3];
      fstWriterEmitValueChange(data->dumper->fst_ctx, data->handle[i], buf);
   }
}

static void fst_event_cb(uint64_t now, rt_signal_t *s, rt_watch_t *w,
                         void *user)
{
   fst_data_t *data = user;

   if (now != data->dumper->last_time) {
      fstWriterEmitTimeChange(data->dumper->fst_ctx, now);
      data->dumper->last_time = now;
   }

   if (likely(data != NULL))
      (*data->type->fn)(w, data);
}

#ifdef HAVE_SVCD
////////////////////////////////////////////////////////////////////////////////
// --format=svcd: a Super-VCD store (thirdparty/svcd, dialect "nvc")
//
// The declarations are the FST writer's, to a scratch FST file that only
// the hierarchy is taken from.  Each dumped signal has a net tap on it,
// called in line at the event in every delta cycle, which appends the
// signal's raw bytes to the store's log: no formatting, no queueing, no
// postponed callback.  The store's reader formats them (svcd_nvc.h).  At
// the end of a time step, when the log is over the segment size, it is
// sealed: the store forks and the child compresses and writes it.

static inline void svcd_lock(wave_dumper_t *wd)
{
   while (__atomic_exchange_n(&wd->svcd_lock, 1, __ATOMIC_ACQUIRE))
      spin_wait();
}

static inline void svcd_unlock(wave_dumper_t *wd)
{
   __atomic_store_n(&wd->svcd_lock, 0, __ATOMIC_RELEASE);
}

static inline char *svcd_put(char *wp, const void *p, size_t n)
{
   memcpy(wp, p, n);
   return wp + n;
}

// An exact time in the store's unit (femtoseconds)
static inline svcd_time svcd_fs(uint64_t now)
{
   const svcd_time t = { .lo = now, .hi = 0, .exp = -15, .zero = 0 };
   return t;
}

// The first record of a segment's log: the segment's time base is `now`
// (records r2: every time in the log is an offset from it)
static void svcd_seg_base(wave_dumper_t *wd, uint64_t now)
{
   const svcd_time base = svcd_fs(now);
   if (svcd_writer_seg_time(wd->svcd, &base) != 0)
      fatal_trace("cannot set the time base of a waveform store segment");
   wd->svcd_first = now;
   wd->svcd_now   = now;
}

// A TIME2 record: the records after it are in that delta cycle (at most
// 19 bytes)
static char *svcd_put_time(wave_dumper_t *wd, char *wp, uint64_t now,
                           unsigned delta)
{
   if (wd->svcd_mark)
      svcd_seg_base(wd, now);
   wp = svcd_nvc_put_time2(wp, now - wd->svcd_now, delta);
   wd->svcd_now   = now;
   wd->svcd_delta = delta;
   wd->svcd_mark  = false;
   return wp;
}

static void svcd_tap_cb(void *user, uint64_t now, unsigned delta,
                        const void *value, size_t size)
{
   fst_data_t *data = user;
   wave_dumper_t *wd = data->dumper;

   svcd_lock(wd);

   char *wp = svcd_writer_grow(wd->svcd, wd->svcd_wp, size + 48);

   if (wd->svcd_mark || now != wd->svcd_now || delta != wd->svcd_delta)
      wp = svcd_put_time(wd, wp, now, delta);

   if (data->analog) {
      // A level: the event from now on (records r2)
      double level;
      memcpy(&level, value, sizeof(double));
      const svcd_time t = svcd_fs(now);
      wp = svcd_nvc_put_analog(wp, data->index, level, 0.0, data->aflags,
                               &t, &data->ast);
   }
   else {
      const uint32_t tag = data->index;
      wp = svcd_put(wp, &tag, 4);
      wp = svcd_put(wp, value, size);
   }

   wd->svcd_wp = wp;

   svcd_unlock(wd);
}

// The values of every dumped signal now: the keyframe of a segment.
// While some are selected out (their M_OFF in the log, not only due) it
// ends with a bitmap of them, bit i % 32 of word i / 32 for signal i; the
// values of those are not read
static void *svcd_keyframe(wave_dumper_t *wd, uint64_t now, size_t *len)
{
   size_t total = SVCD_NVC_KF_HEAD2;
   for (int i = 0; i < wd->dumped.count; i++) {
      const fst_data_t *data = wd->dumped.items[i];
      total += data->analog ? SVCD_NVC_ASTATE_BYTES : data->vsize;
   }

   const size_t nwords = (wd->dumped.count + 31) / 32;
   const size_t bmlen = wd->svcd_noff > 0 ? 4 * nwords : 0;

   char *kf = xmalloc(total + bmlen), *p = kf;
   const svcd_time t = svcd_fs(now);
   p = svcd_put(p, &t.lo, 8);
   p = svcd_put(p, &t.hi, 8);
   p = svcd_put(p, &t.exp, 4);
   p = svcd_put(p, &t.zero, 4);
   for (int i = 0; i < wd->dumped.count; i++) {
      fst_data_t *data = wd->dumped.items[i];
      if (data->analog) {
         STATIC_ASSERT(sizeof(svcd_nvc_astate) == SVCD_NVC_ASTATE_BYTES);
         p = svcd_put(p, &data->ast, SVCD_NVC_ASTATE_BYTES);
      }
      else
         p = svcd_put(p, signal_value(data->signal), data->vsize);
   }

   if (bmlen > 0) {
      for (size_t w = 0; w < nwords; w++) {
         uint32_t word = 0;
         for (int b = 0; b < 32 && w * 32 + b < wd->dumped.count; b++) {
            if (wd->dumped.items[w * 32 + b]->svcd_off)
               word |= UINT32_C(1) << b;
         }
         p = svcd_put(p, &word, 4);
      }
   }

   *len = total + bmlen;
   return kf;
}

static void svcd_seal(wave_dumper_t *wd, uint64_t now)
{
   size_t kflen;
   void *kf LOCAL = svcd_keyframe(wd, now, &kflen);

   if (svcd_writer_seal(wd->svcd, wd->svcd_wp, wd->svcd_first, now,
                        kf, kflen) != 0)
      fatal("cannot seal a segment of the waveform store");

   wd->svcd_wp   = svcd_writer_log_begin(wd->svcd);
   wd->svcd_mark = true;
}

static int svcd_stopped(void *m)
{
   return model_stopped(m);
}

// The signals selected out at an earlier step stop being recorded from
// this step on: their values were exact through the step they were
// selected out at, which is when their taps were freed
static void svcd_flush_off(wave_dumper_t *wd, uint64_t now)
{
   svcd_lock(wd);

   char *wp = svcd_writer_grow(wd->svcd, wd->svcd_wp,
                               24 + 8 * wd->svcd_pend.count);

   if (wd->svcd_mark || now != wd->svcd_now)
      wp = svcd_put_time(wd, wp, now, 0);

   for (int i = 0; i < wd->svcd_pend.count; i++) {
      fst_data_t *data = wd->svcd_pend.items[i];
      const uint32_t tag = SVCD_NVC_M_OFF, var = data->index;
      wp = svcd_put(wp, &tag, 4);
      wp = svcd_put(wp, &var, 4);
      data->svcd_off     = true;
      data->svcd_pending = false;
      wd->svcd_noff++;
   }

   wd->svcd_wp = wp;
   ATRIM(wd->svcd_pend, 0);

   svcd_unlock(wd);
}

// svcd select: record from the end of this step the signals the
// controllers want and stop recording the others.  At END_TIME_STEP on
// the simulation thread no tap is running.  A signal turned off loses its
// tap now and is "pending": its M_OFF goes into the log at the end of the
// next step (svcd_flush_off), or never if the run ends at this step
// (svcd_close).  One turned
// on gets a new tap, which records its value now (in the step that is
// done: it equals the last value recorded when the M_OFF was still only
// due, and the reader drops the repeat).  Aliases share one entry.
static void svcd_apply_select(wave_dumper_t *wd, uint64_t now)
{
   uint32_t nunits = 0;
   const uint8_t *want = svcd_writer_ctl_want(wd->svcd, &nunits);
   if (want == NULL || nunits != wd->dumped.count)
      fatal_trace("svcd select without a selection");

   // Newest first: taps are freed from the head of the model's watch list
   for (int i = wd->dumped.count - 1; i >= 0; i--) {
      fst_data_t *data = wd->dumped.items[i];
      const bool on = (want[data->index / 8] >> (data->index % 8)) & 1;

      if (on && data->tap == NULL) {
         data->svcd_pending = false;   // Dropped from svcd_pend below
         if (data->svcd_off) {
            data->svcd_off = false;
            wd->svcd_noff--;
         }
         // Its first call records the value now (takes svcd_lock)
         data->tap = tap_signal(wd->model, data->signal, svcd_tap_cb, data);

         // A piecewise-linear signal in a ramp: the ramp as it began, so
         // that later values are those of an uninterrupted run
         uint64_t t0;
         double v0, slope;
         if (data->analog
             && model_pwl_ramp(wd->model, data->signal, &t0, &v0, &slope)) {
            svcd_nvc_astate st = { .flags = 0 };
            const svcd_time t = svcd_fs(t0);
            char tmp[64];
            svcd_nvc_put_analog(tmp, data->index, v0, slope, data->aflags,
                                &t, &st);   // (only for the state)
            svcd_lock(wd);
            char *wp = svcd_writer_grow(wd->svcd, wd->svcd_wp, 48);
            wp = svcd_nvc_put_analog_past(wp, data->index, &st, data->aflags);
            data->ast = st;
            wd->svcd_wp = wp;
            svcd_unlock(wd);
         }
      }
      else if (!on && data->tap != NULL) {
         tap_free(wd->model, data->tap);
         data->tap = NULL;
         data->svcd_pending = true;
         APUSH(wd->svcd_pend, data);
      }
   }

   // Those turned back on before their M_OFF was written never stopped
   int npend = 0;
   for (int i = 0; i < wd->svcd_pend.count; i++) {
      if (wd->svcd_pend.items[i]->svcd_pending)
         wd->svcd_pend.items[npend++] = wd->svcd_pend.items[i];
   }
   ATRIM(wd->svcd_pend, npend);
   wd->svcd_pend_t = now;

   const size_t used = wd->svcd_wp - svcd_writer_log_begin(wd->svcd);
   svcd_writer_commit(wd->svcd, used, now);
   svcd_writer_ctl_selected(wd->svcd, now);
}

// The store's control channel (svcd pause, step, run, seal, stop): at the
// end of a settled time step, once it is committed or sealed, so that a
// pause always holds a whole step.  Blocks while the run is paused; Ctrl-C
// and the co-simulation's interrupt stop the model (force_stop), which the
// hold sees within 100 ms and then lets the run end as without control.
static void svcd_control(wave_dumper_t *wd, rt_model_t *m, uint64_t now)
{
   const int64_t nt = model_next_time(m);
   const uint64_t next =
      (nt < 0 || nt == TIME_HIGH) ? SVCD_T_UNKNOWN : (uint64_t)nt;

   for (;;) {
      svcd_writer_ctl_enter(wd->svcd);
      switch (svcd_writer_ctl_hold(wd->svcd, now, next, svcd_stopped, m)) {
      case SVCD_HOLD_SEAL:
         if (wd->svcd_wp != svcd_writer_log_begin(wd->svcd))
            svcd_seal(wd, now);
         continue;
      case SVCD_HOLD_SELECT:
         svcd_apply_select(wd, now);
         continue;
      case SVCD_HOLD_STOP:
         model_stop(m);
         return;
      default:   // GO, GONE
         return;
      }
   }
}

// A piecewise-linear signal's ramp changed in the step that is ending: its
// level now and slope toward the next point (0.0: a level).  Not while it
// is selected out.
static void svcd_pwl_cb(rt_signal_t *s, double level, double slope,
                        void *ctx)
{
   wave_dumper_t *wd = ctx;
   fst_data_t *data = hash_get(wd->bysignal, s);
   if (data == NULL || !data->analog || data->tap == NULL)
      return;

   const uint64_t now = model_now(wd->model, NULL);

   svcd_lock(wd);

   char *wp = svcd_writer_grow(wd->svcd, wd->svcd_wp, 48);
   if (wd->svcd_mark || now != wd->svcd_now)
      wp = svcd_put_time(wd, wp, now, 0);

   const svcd_time t = svcd_fs(now);
   wp = svcd_nvc_put_analog(wp, data->index, level, slope, data->aflags,
                            &t, &data->ast);
   wd->svcd_wp = wp;

   svcd_unlock(wd);
}

static void svcd_end_step(rt_model_t *m, void *arg)
{
   wave_dumper_t *wd = arg;
   if (wd->svcd == NULL)
      return;

   const uint64_t now = model_now(m, NULL);

   model_pwl_drain(m, svcd_pwl_cb, wd);

   if (wd->svcd_pend.count > 0)
      svcd_flush_off(wd, now);

   const size_t used = wd->svcd_wp - svcd_writer_log_begin(wd->svcd);
   if (svcd_writer_due(wd->svcd, used))
      svcd_seal(wd, now);
   else
      svcd_writer_commit(wd->svcd, used, now);

   model_set_phase_cb(m, END_TIME_STEP, svcd_end_step, wd);

   // Not once the model has stopped (a STOP taken, std.env.finish, VHPI,
   // Ctrl-C during the step): the run ends now, without a pause
   if (svcd_ctl_pending(wd->svcd_ctl) && !model_stopped(m))
      svcd_control(wd, m, now);
}

static void svcd_close(rt_model_t *m, void *arg)
{
   wave_dumper_t *wd = arg;

   const uint64_t now = model_now(m, NULL);

   if (wd->svcd_pend.count > 0 && now != wd->svcd_pend_t) {
      // The run ended partway through a later step (std.env.finish in a
      // delta, a fatal error, Ctrl-C while running), whose END_TIME_STEP
      // never came: they may have changed in it with no tap to see it
      svcd_flush_off(wd, now);
   }
   else {
      // Selected out at this step, which was done: exact to the end
      for (int i = 0; i < wd->svcd_pend.count; i++)
         wd->svcd_pend.items[i]->svcd_pending = false;
      ACLEAR(wd->svcd_pend);
   }

   char *wp = svcd_writer_grow(wd->svcd, wd->svcd_wp, 32);
   if (wd->svcd_mark) {
      // After a seal the end alone: its own segment, based at the end
      svcd_seg_base(wd, now);
      wd->svcd_mark = false;
   }
   wp = svcd_nvc_put_end2(wp, now - wd->svcd_now);
   wd->svcd_wp = wp;

   svcd_seal(wd, now);

   if (wd->dumped.count == 0)
      warnf("no signals were written to the waveform dump: none matched "
            "the include patterns or scopes, or none had a type that can "
            "be dumped");

   // Ctrl-C while running ends the channel as Ctrl-C while paused does
   // (a STOP or a Ctrl-C taken in while paused keeps its own cause)
   if (model_interrupted(m))
      svcd_writer_ctl_end_cause(wd->svcd, SVCD_CTL_C_INTERRUPTED);

   char err[256];
   if (svcd_writer_close(wd->svcd, err, sizeof(err)) != 0)
      fatal("waveform store: %s", err);

   wd->svcd     = NULL;
   wd->svcd_ctl = NULL;
   wd->model    = NULL;
}

static void svcd_section(text_buf_t *tb, uint32_t type, const void *p,
                         size_t len)
{
   const uint32_t head[2] = { type, 0 };
   const uint64_t len64 = len;
   tb_catn(tb, (const char *)head, 8);
   tb_catn(tb, (const char *)&len64, 8);
   tb_catn(tb, p, len);
}

static void svcd_put_var(text_buf_t *tb, fst_data_t *data)
{
   const fst_type_t *ft = data->type;
   svcd_nvc_var v = {
      .vartype = ft->vartype,
      .esize   = data->signal->nexus.size,
      .size    = data->size,
      .count   = data->count,
      .tsize   = ft->size,
      .vsize   = data->vsize,
   };

   text_buf_t *aux = tb_new();

   if (data->analog) {
      // records r2: a real signal made of events (level, or level and
      // slope), its keyframe state the event
      v.fmt   = SVCD_NVC_F_ANALOG;
      v.esize = 8;
      v.size  = 64;
      v.tsize = 0;
      v.vsize = SVCD_NVC_ASTATE_BYTES;
      if (data->aflags != 0) {
         const uint32_t hd[2] = { data->aflags, 0 };
         tb_catn(aux, (const char *)hd, 8);
      }
   }
   else if (ft->fn == fst_fmt_int)
      v.fmt = SVCD_NVC_F_INT;
   else if (ft->fn == fst_fmt_real)
      v.fmt = SVCD_NVC_F_REAL;
   else if (ft->fn == fst_fmt_physical) {
      v.fmt = SVCD_NVC_F_PHYSICAL;
      // fst_make_unit_map: largest first, down to the primary unit
      uint32_t n = 1;
      while (ft->u.units[n - 1].mult != 1)
         n++;
      tb_catn(aux, (const char *)&n, 4);
      for (int i = 0; i < n; i++) {
         const int64_t mult = ft->u.units[i].mult;
         const uint32_t len = strlen(ft->u.units[i].name);
         tb_catn(aux, (const char *)&mult, 8);
         tb_catn(aux, (const char *)&len, 4);
         tb_catn(aux, ft->u.units[i].name, len);
         while (tb_len(aux) % 4) tb_append(aux, '\0');
      }
   }
   else if (ft->fn == fst_fmt_chars) {
      v.fmt = SVCD_NVC_F_CHARS;
      if (ft->u.map != NULL)
         tb_cat(aux, ft->u.map);
   }
#if !USE_FST_ENUMS
   else if (ft->fn == fst_fmt_enum) {
      v.fmt = SVCD_NVC_F_ENUM;
      const uint32_t hd[2] = { ft->u.literals.count, ft->u.literals.size };
      tb_catn(aux, (const char *)hd, 8);
      tb_catn(aux, ft->u.literals.strings, hd[0] * hd[1]);
   }
#endif
   else if (ft->fn == fst_fmt_logic3d) {
      v.fmt = SVCD_NVC_F_LOGIC3D;
      tb_catn(aux, logic3d_map, 8);
   }
   else if (ft->fn == fst_fmt_verilog) {
      v.fmt = SVCD_NVC_F_VERILOG;
      tb_catn(aux, "01zx", 4);
   }
   else
      fatal_trace("no svcd format for a waveform type");

   v.auxlen = tb_len(aux);
   tb_catn(tb, (const char *)&v, sizeof(v));
   for (int i = 0; i < data->count; i++) {
      const uint32_t h = data->handle[i];
      tb_catn(tb, (const char *)&h, 4);
   }
   tb_catn(tb, tb_get(aux), tb_len(aux));
   while (tb_len(tb) % 4) tb_append(tb, '\0');

   tb_free(aux);
}

// The declarations are done: the store's schema is the VCD header the FST
// writer gives them, and how to format each variable
static void svcd_put_schema(wave_dumper_t *wd)
{
   // (fstReaderOpen refuses a file with declarations and no values)
   fstWriterEmitTimeChange(wd->fst_ctx, 0);
   for (int i = 0; i < wd->dumped.count; i++) {
      fst_data_t *data = wd->dumped.items[i];
      (*data->type->fn)(NULL, data);
   }
   fstWriterClose(wd->fst_ctx);
   wd->fst_ctx = NULL;

   char *header = NULL;
   size_t hlen = 0;
   FILE *f = open_memstream(&header, &hlen);
   if (f == NULL)
      fatal_errno("open_memstream");

   if (wd->dumped.count == 0)
      vcd_write_empty(f, 0);
   else {
      void *xc = fstReaderOpen(wd->svcd_hier);
      if (xc == NULL)
         fatal("fstReaderOpen failed for the waveform declarations");

      fstReaderSetVcdExtensions(xc, standard() != STD_MX);
      if (!fstReaderProcessHier(xc, f))
         fatal("fstReaderProcessHier failed");
      fstReaderClose(xc);
   }
   fclose(f);

   if (unlink(wd->svcd_hier) != 0)
      fatal_errno("unlink: %s", wd->svcd_hier);
   char *tmpdir = dirname(wd->svcd_hier);
   if (rmdir(tmpdir) != 0)
      fatal_errno("rmdir: %s", tmpdir);
   free(wd->svcd_hier);
   wd->svcd_hier = NULL;

   text_buf_t *vars = tb_new();
   const uint32_t nvars = wd->dumped.count;
   tb_catn(vars, (const char *)&nvars, 4);
   for (int i = 0; i < wd->dumped.count; i++)
      svcd_put_var(vars, wd->dumped.items[i]);

   text_buf_t *blob = tb_new();
   // records r2: TIME2/END2 offsets from a segment base, reals as events
   const uint32_t format[2] = { 2, 0 };
   svcd_section(blob, SVCD_NVC_S_FORMAT, format, sizeof(format));
   svcd_section(blob, SVCD_NVC_S_HEADER, header, hlen);
   svcd_section(blob, SVCD_NVC_S_VARS, tb_get(vars), tb_len(vars));
   const char *info = PACKAGE_STRING;
   svcd_section(blob, SVCD_NVC_S_INFO, info, strlen(info));

   if (svcd_writer_set_unit(wd->svcd, 1, -15) != 0)
      fatal_trace("cannot set the time unit of the waveform store");
   if (svcd_writer_put_schema(wd->svcd, SVCD_NVC_DIALECT, tb_get(blob),
                              tb_len(blob)) != 0)
      fatal("cannot write the schema of the waveform store");

   tb_free(blob);
   tb_free(vars);
   free(header);
}
#endif  // HAVE_SVCD

// The variable is declared: its value changes go to the dump from now on
static void wave_watch(wave_dumper_t *wd, fst_data_t *data)
{
   data->index = wd->dumped.count;
   APUSH(wd->dumped, data);
   hash_put(wd->bysignal, data->signal, data);

#ifdef HAVE_SVCD
   if (wd->svcd != NULL) {
      // The tap is called now with the value now, the initial value
      data->vsize = data->signal->shared.size;
      // A scalar real is made of events (records r2); real_vector and
      // other arrays of reals stay raw values
      data->analog = data->type->fn == fst_fmt_real && data->count == 1
         && data->vsize == sizeof(double);
      data->tap = tap_signal(wd->model, data->signal, svcd_tap_cb, data);
      return;
   }
#endif

   data->watch = watch_new(wd->model, fst_event_cb, data, WATCH_POSTPONED, 1);
   model_set_event_cb(wd->model, data->signal, data->watch);
}

static fst_unit_t *fst_make_unit_map(type_t type)
{
   type_t base = type_base_recur(type);

   const int nunits = type_units(base);

   fst_unit_t *map = xmalloc(nunits * sizeof(fst_unit_t));
   for (int i = 0; i < nunits; i++) {
      tree_t unit = type_unit(base, nunits - 1 - i);
      map[i].mult = assume_int(tree_value(unit));
      map[i].name = strdup(istr(tree_ident(unit)));
   }

   return map;
}

static fst_type_t *fst_type_for(wave_dumper_t *wd, type_t type,
                                const loc_t *loc)
{
   if (is_anonymous_subtype(type)) {
      // Do not cache anonymous subtypes
      return fst_type_for(wd, type_base(type), loc);
   }

   fst_type_t *ft = hash_get(wd->typecache, type);
   if (ft == (void *)-1)
      return NULL;   // Failed for this type earlier
   else if (ft != NULL)
      return ft;

   ft = xcalloc(sizeof(fst_type_t));

   if (is_sv2vhdl_logic3d(type)) {
      ft->sdt     = FST_SDT_NONE;
      ft->vartype = FST_VT_VCD_WIRE;
      ft->fn      = fst_fmt_logic3d;
      ft->u.map   = logic3d_map;
      ft->size    = 1;
      ft->packed  = true;

      hash_put(wd->typecache, type, ft);
      return ft;
   }

   switch (type_kind(type)) {
   case T_SUBTYPE:
      {
         fst_type_t *baseft = fst_type_for(wd, type_base(type), loc);
         if (baseft == NULL)
            goto poison;

         *ft = *baseft;

         switch (is_well_known(type_ident(type))) {
         case W_STD_NATURAL:  ft->sdt = FST_SDT_VHDL_NATURAL; break;
         case W_STD_POSITIVE: ft->sdt = FST_SDT_VHDL_POSITIVE; break;
         case W_IEEE_LOGIC:   ft->sdt = FST_SDT_VHDL_STD_LOGIC; break;
         default: break;
         }
      }
      break;

   case T_INTEGER:
      {
         int64_t low, high;
         range_bounds(range_of(type, 0), &low, &high);

         ft->vartype = FST_VT_VCD_INTEGER;
         ft->fn      = fst_fmt_int;
         ft->size    = bits_for_range(low, high);
         ft->sdt     = FST_SDT_VHDL_INTEGER;
      }
      break;

   case T_REAL:
      ft->vartype = FST_VT_VCD_REAL;
      ft->fn      = fst_fmt_real;
      ft->sdt     = FST_SDT_VHDL_REAL;
      break;

   case T_ENUM:
      {
         switch (is_well_known(type_ident(type))) {
         case W_IEEE_ULOGIC:
            ft->sdt     = FST_SDT_VHDL_STD_ULOGIC;
            ft->vartype = FST_VT_SV_LOGIC;
            ft->fn      = fst_fmt_chars;
            ft->u.map   = "UX01ZWLH-";
            ft->size    = 1;
            break;

         case W_STD_BIT:
            ft->sdt     = FST_SDT_VHDL_BIT;
            ft->vartype = FST_VT_SV_LOGIC;
            ft->fn      = fst_fmt_chars;
            ft->u.map   = "01";
            ft->size    = 1;
            break;

         case W_STD_CHAR: ft->sdt = FST_SDT_VHDL_CHARACTER; break;
         case W_STD_BOOL: ft->sdt = FST_SDT_VHDL_BOOLEAN; break;
         default:         ft->sdt = FST_SDT_NONE; break;
         }
      }

      if (ft->fn == NULL) {
         const int nlits = type_enum_literals(type);
         int maxsize = 0;
         for (int i = 0; i < nlits; i++) {
            ident_t id = tree_ident(type_enum_literal(type, i));
            maxsize = MAX(maxsize, ident_len(id) + 1);
         }

#if USE_FST_ENUMS
         const int nbits = bits_for_range(0, nlits - 1);
         char *lit_mem LOCAL = xmalloc((nbits + 1) * nlits);
         char *name_mem LOCAL = xmalloc_array(maxsize, nlits);
         const char **lits LOCAL = xmalloc_array(nlits, sizeof(char *));
         const char **names LOCAL = xmalloc_array(nlits, sizeof(char *));

         char *namep = name_mem;
         for (int i = 0; i < nlits; i++) {
            ident_t id = tree_ident(type_enum_literal(type, i));
            size_t len = ident_len(id) + 1;
            memcpy(namep, istr(id), len);
            names[i] = namep;
            namep += len;

            char *litp = lit_mem + i * (nbits + 1);
            fst_write_binary(i, nbits, litp);
            lits[i] = litp;
         }

         ft->vartype = FST_VT_SV_ENUM;
         ft->size    = nbits;
         ft->fn      = fst_fmt_int;

         ft->u.enumh = fstWriterCreateEnumTable(wd->fst_ctx, type_pp(type),
                                                nlits, nbits, names, lits);
#else
         ft->vartype = FST_VT_GEN_STRING;
         ft->size    = 0;
         ft->fn      = fst_fmt_enum;

         ft->u.literals.count = nlits;
         ft->u.literals.size  = maxsize;

         ft->u.literals.strings = xmalloc(maxsize * nlits);
         for (int i = 0; i < nlits; i++) {
            char *p = ft->u.literals.strings + i*maxsize;
            strncpy(p, istr(tree_ident(type_enum_literal(type, i))), maxsize);
            for (; *p; p++)
               *p = tolower_iso88591(*p);
         }
#endif
      }
      break;

   case T_PHYSICAL:
      ft->sdt     = FST_SDT_NONE;
      ft->vartype = FST_VT_GEN_STRING;
      ft->size    = 0;
      ft->u.units = fst_make_unit_map(type);
      ft->fn      = fst_fmt_physical;
      break;

   case T_ARRAY:
      {
         if (dimension_of(type) > 1) {
            warn_at(loc, "cannot represent multidimensional arrays "
                    "in FST format");
            goto poison;
         }

         type_t elem = type_elem(type);
         fst_type_t *elemft = fst_type_for(wd, elem, loc);
         if (elemft == NULL) {
            warn_at(loc, "cannot represent arrays of array of type %s "
                    "in FST format", type_pp(elem));
            goto poison;
         }

         *ft = *elemft;

         switch (is_well_known(type_ident(type))) {
         case W_IEEE_ULOGIC_VECTOR:
            ft->sdt = FST_SDT_VHDL_STD_ULOGIC_VECTOR;
            break;
         case W_IEEE_LOGIC_VECTOR:
            ft->sdt = FST_SDT_VHDL_STD_LOGIC_VECTOR;
            break;
         case W_IEEE_SIGNED:
            ft->sdt = FST_SDT_VHDL_SIGNED;
            break;
         case W_IEEE_UNSIGNED:
            ft->sdt = FST_SDT_VHDL_UNSIGNED;
            break;
         case W_STD_STRING:
            ft->sdt     = FST_SDT_VHDL_STRING;
            ft->vartype = FST_VT_GEN_STRING;
            ft->fn      = fst_fmt_chars;
            ft->u.map   = NULL;
            ft->size    = 1;
            break;
         default:
            break;
         }
      }
      break;

   default:
      warn_at(loc, "cannot represent type %s in FST format", type_pp(type));
      goto poison;
   }

   hash_put(wd->typecache, type, ft);
   return ft;

 poison:
   hash_put(wd->typecache, type, (void *)-1);
   free(ft);
   return NULL;
}

static void *fst_get_ptr(wave_dumper_t *wd, rt_scope_t *scope, tree_t where)
{
   if (scope->kind == SCOPE_RECORD) {
      type_t rtype = type_elem_recur(tree_type(scope->where));
      assert(type_is_record(rtype));
      assert(type_field(rtype, tree_pos(where)) == where);

      const jit_layout_t *l = signal_layout_of(rtype);
      assert(l->nparts == type_fields(rtype));

      const ptrdiff_t offset = l->parts[tree_pos(where)].offset;

      return fst_get_ptr(wd, scope->parent, scope->where) + offset;
   }
   else if (scope->kind == SCOPE_ARRAY) {
      // Record nested inside array
      ffi_uarray_t *u = fst_get_ptr(wd, scope->parent, scope->where);
      return u->ptr;
   }
   else {
      assert(scope->kind == SCOPE_INSTANCE);
      jit_handle_t handle = jit_lazy_compile(wd->jit, scope->name);
      return jit_get_frame_var(wd->jit, handle, tree_ident(where));
   }
}

static void fst_get_array_range(wave_dumper_t *wd, type_t type,
                                rt_scope_t *scope, tree_t where, int dim,
                                int64_t *left, int64_t *right,
                                range_kind_t *dir, int64_t *length)
{
   if (!type_is_unconstrained(type)) {
      tree_t r = range_of(type, 0);
      if (folded_length(r, length)) {
         *dir = tree_subkind(r);
         *left = assume_int(tree_left(r));
         *right = assume_int(tree_right(r));
         return;
      }
   }

   const jit_layout_t *l = signal_layout_of(type);
   assert(l->parts[l->nparts - 1].class == LC_BOUNDS);

   void *base = fst_get_ptr(wd, scope, where);
   ffi_dim_t *dims = base + l->parts[l->nparts - 1].offset;

   *left   = dims[dim].left;
   *right  = ffi_array_right(dims[dim].left, dims[dim].length);
   *dir    = ffi_array_dir(dims[dim].length);
   *length = ffi_array_length(dims[dim].length);

   assert(*length >= 0 && *length < UINT32_MAX);
}

static fstHandle fst_create_handle(wave_dumper_t *wd, fst_data_t *data,
                                   const char *name, enum fstVarDir dir,
                                   type_t type, fstHandle alias)
{
   if (data->type->vartype == FST_VT_SV_ENUM)
      fstWriterEmitEnumTableRef(wd->fst_ctx, data->type->u.enumh);

   return fstWriterCreateVar2(
      wd->fst_ctx,
      data->type->vartype,
      dir,
      data->size,
      name,
      alias,
      type_pp(type),
      FST_SVT_VHDL_SIGNAL,
      data->type->sdt);
}

static void fst_create_memory(wave_dumper_t *wd, fst_data_t *data, int *pos,
                              const fst_dim_t *dims, int ndims, int curdim,
                              enum fstVarDir vd, type_t type, text_buf_t *tb)
{
   if (curdim == ndims - 1) {
      tb_printf(tb, "[%"PRIi64":%"PRIi64"]",
                dims[curdim].msb, dims[curdim].lsb);

      data->handle[(*pos)++] = fst_create_handle(wd, data, tb_get(tb),
                                                 vd, type, 0);
   }
   else {
      const size_t pfxlen = tb_len(tb);
      type_t elem = type_elem(type);

      for (int i = 0; i < dims[curdim].length; i++) {
         tb_trim(tb, pfxlen);
         tb_printf(tb, "[%"PRIi64"]",
                   dims[curdim].msb + (dims[curdim].dir == RANGE_TO ? i : -i));
         fst_create_memory(wd, data, pos, dims, ndims, curdim + 1,
                           vd, elem, tb);
      }
   }
}

static void fst_create_array_var(wave_dumper_t *wd, tree_t d, rt_signal_t *s,
                                 type_t type, text_buf_t *tb)
{
   enum fstVarDir vd = FST_VD_IMPLICIT;
   if (tree_kind(d) == T_PORT_DECL) {
      switch (tree_subkind(d)) {
      case PORT_IN:     vd = FST_VD_INPUT; break;
      case PORT_OUT:    vd = FST_VD_OUTPUT; break;
      case PORT_INOUT:  vd = FST_VD_INOUT; break;
      case PORT_BUFFER: vd = FST_VD_BUFFER; break;
      }
   }

   int64_t left, right, length;
   range_kind_t dir;
   fst_get_array_range(wd, type, s->parent, s->where, 0, &left, &right,
                       &dir, &length);

   tb_rewind(tb);
   tb_istr(tb, wave_var_name(wd, d));
   tb_printf(tb, "[%"PRIi64":%"PRIi64"]", left, right);
   tb_downcase(tb);

   fst_data_t *data;

   type_t elem = type_elem(type);

   fst_type_t *ft = fst_type_for(wd, type, tree_loc(d));
   if (ft == NULL)
      return;

   // A vector of logic3d bits is one variable, as a std_logic_vector is
   if (type_is_enum(elem) || (ft->packed && type_is_scalar(elem))) {
      data = xcalloc(sizeof(fst_data_t) + sizeof(fstHandle));
      data->type  = ft;
      data->size  = length * ft->size;
      data->count = 1;

      data->handle[0] = fst_create_handle(wd, data, tb_get(tb), vd, type, 0);

      if (wd->gtkw != NULL)
         fprintf(wd->gtkw->file, "%s.%s\n", tb_get(wd->gtkw->hier), tb_get(tb));
   }
   else if (!should_dump_array(d, length))
      return;   // Dumping memories and nested arrays can be slow
   else if (type_is_record(elem))
      return;   // Not yet supported
   else if (type_is_array(elem)) {
      SCOPED_A(fst_dim_t) dims = AINIT;

      fst_dim_t dim0 = { length, left, right, dir };
      APUSH(dims, dim0);

      int64_t e_length = 1;
      for (type_t e = elem; type_is_array(e); e = type_elem(e)) {
         if (dims.count > 1)
            length *= dims.items[dims.count - 1].length;

         fst_dim_t dim;
         assert(dimension_of(e) == 1);
         fst_get_array_range(wd, e, s->parent, s->where, dims.count,
                             &dim.msb, &dim.lsb, &dim.dir, &dim.length);

         APUSH(dims, dim);
         e_length = dim.length;
      }

      data = xcalloc_flex(sizeof(fst_data_t), length, sizeof(fstHandle));
      data->count = length;
      data->size  = e_length * ft->size;
      data->type  = ft;

      tb_rewind(tb);
      tb_istr(tb, wave_var_name(wd, d));
      tb_downcase(tb);

      int pos = 0;
      fst_create_memory(wd, data, &pos, dims.items, dims.count, 0,
                        vd, type, tb);
      fflush(stdout);
      assert(pos == length);

      fstWriterSetAttrEnd(wd->fst_ctx);
   }
   else {
      data = xcalloc_flex(sizeof(fst_data_t), length, sizeof(fstHandle));
      data->count = length;
      data->size  = ft->size;
      data->type  = ft;

      tb_rewind(tb);
      tb_istr(tb, wave_var_name(wd, d));
      tb_downcase(tb);

      const size_t pfxlen = tb_len(tb);

      for (int i = 0; i < length; i++) {
         tb_trim(tb, pfxlen);
         tb_printf(tb, "[%"PRIi64"]", dir == RANGE_TO ? left + i : left - i);

         data->handle[i] =
            fst_create_handle(wd, data, tb_get(tb), vd, elem, 0);
      }

      fstWriterSetAttrEnd(wd->fst_ctx);
   }

   data->decl   = d;
   data->signal = s;
   data->dumper = wd;
   wave_watch(wd, data);
}

static void fst_create_scalar_var(wave_dumper_t *wd, tree_t d, rt_signal_t *s,
                                  type_t type, text_buf_t *tb)
{
   fst_type_t *ft = fst_type_for(wd, type, tree_loc(d));
   if (ft == NULL)
      return;

   fst_data_t *data = xcalloc(sizeof(fst_data_t) + sizeof(fstHandle));
   data->type   = ft;
   data->count  = 1;
   data->size   = ft->size;
   data->dumper = wd;

   enum fstVarDir dir = FST_VD_IMPLICIT;

   if (tree_kind(d) == T_PORT_DECL) {
      switch (tree_subkind(d)) {
      case PORT_IN:     dir = FST_VD_INPUT; break;
      case PORT_OUT:    dir = FST_VD_OUTPUT; break;
      case PORT_INOUT:  dir = FST_VD_INOUT; break;
      case PORT_BUFFER: dir = FST_VD_BUFFER; break;
      }
   }

   tb_rewind(tb);
   tb_istr(tb, wave_var_name(wd, d));
   tb_downcase(tb);

   data->handle[0] = fst_create_handle(wd, data, tb_get(tb), dir, type, 0);

   data->decl   = d;
   data->signal = s;
   wave_watch(wd, data);

   if (wd->gtkw != NULL)
      fprintf(wd->gtkw->file, "%s.%s\n", tb_get(wd->gtkw->hier), tb_get(tb));
}

static void gtkw_print_scope_comment(gtkw_writer_t *gtkw, rt_scope_t *scope,
                                     rt_scope_kind_t kind, text_buf_t *tb,
                                     bool leaf)
{
   if (scope->parent != NULL && scope->parent->kind == kind) {
      gtkw_print_scope_comment(gtkw, scope->parent, kind, tb, false);
      fputc(kind == SCOPE_INSTANCE ? '/' : '.', gtkw->file);
   }
   else
      fputc('-', gtkw->file);

   if (scope->kind == SCOPE_INSTANCE && scope->parent->kind == SCOPE_ROOT) {
      // Do not emit the root scope label
   }
   else if (scope->kind == kind) {
      tb_rewind(tb);
      tb_istr(tb, tree_ident(scope->where));
      tb_downcase(tb);
      fputs(tb_get(tb), gtkw->file);
   }

   if (leaf)
      fprintf(gtkw->file, "%c\n", is_signal_scope(scope) ? ':' : '/');

   gtkw->end_of_record = false;
}

static void gtkw_start_of_signal(gtkw_writer_t *gtkw)
{
   if (gtkw == NULL)
      return;

   if (gtkw->end_of_record) {
      fputs("-\n", gtkw->file);  // Blank line after record
      gtkw->end_of_record = false;
   }

   fprintf(gtkw->file, "[color] %d\n", gtkw->colour);
}

static void gtkw_end_of_signal(gtkw_writer_t *gtkw, const char *name)
{
   if (gtkw == NULL)
      return;

   fprintf(gtkw->file, "%s.%s\n", tb_get(gtkw->hier), name);
}

static void fst_create_record_var(wave_dumper_t *wd, tree_t d,
                                  rt_scope_t *scope, type_t type,
                                  const char *suffix, text_buf_t *tb)
{
   tb_rewind(tb);
   tb_istr(tb, wave_var_name(wd, d));
   tb_cat(tb, suffix);
   tb_downcase(tb);

   fstWriterSetScope(wd->fst_ctx, FST_ST_VHDL_RECORD, tb_get(tb), NULL);

   size_t hlen = 0;
   if (wd->gtkw != NULL) {
      hlen = tb_len(wd->gtkw->hier);
      tb_printf(wd->gtkw->hier, ".%s", tb_get(tb));
      gtkw_print_scope_comment(wd->gtkw, scope, scope->kind, tb, true);
   }

   const int nfields = type_fields(type);
   for (int i = 0; i < nfields; i++) {
      tree_t f = type_field(type, i);
      tree_t cons = type_constraint_for_field(type, f);
      fst_process_signal(wd, scope, f, tree_type(cons ?: f), tb);
   }

   fstWriterSetUpscope(wd->fst_ctx);

   if (wd->gtkw != NULL) {
      tb_trim(wd->gtkw->hier, hlen);
      wd->gtkw->end_of_record = true;
   }
}

static void fst_create_record_array_var(wave_dumper_t *wd, tree_t d,
                                        rt_scope_t *scope, type_t type,
                                        int dim, int start, int count,
                                        const char *prefix, text_buf_t *tb)
{
   if (dimension_of(type) > 1)
      return;   // Not supported

   int64_t left, right, length;
   range_kind_t dir;
   fst_get_array_range(wd, type, scope->parent, d, dim, &left, &right,
                       &dir, &length);

   type_t elem = type_elem(type);
   const bool nested = type_is_array(elem);

   assert(count % length == 0);
   const int stride = count / length;

   for (int i = start, index = 0; i < start + count; i += stride, index++) {
      rt_scope_t *sub = AGET(scope->children, i);

      char suffix[64];
      checked_sprintf(suffix, sizeof(suffix), "%s[%"PRIi64"]", prefix,
                      dir == RANGE_TO ? left + index : left - index);

      if (nested)
         fst_create_record_array_var(wd, d, scope, elem, dim + 1, i,
                                     stride, suffix, tb);
      else
         fst_create_record_var(wd, d, sub, elem, suffix, tb);
   }
}

static void fst_alias_var(wave_dumper_t *wd, tree_t d, rt_scope_t *scope,
                          rt_signal_t *s, text_buf_t *tb)
{
   fst_data_t *data = hash_get(wd->bysignal, s);
   if (data == NULL) {
      // The primary signal was not dumped: an --exclude pattern, or an
      // --include pattern or --dump-scope it is outside, left it out (or
      // its type cannot be dumped, which then fails here too).  This name
      // was selected, so it is dumped as the signal itself.
      type_t type = tree_type(d);
      if (type_is_array(type))
         fst_create_array_var(wd, d, s, type, tb);
      else if (type_is_scalar(type))
         fst_create_scalar_var(wd, d, s, type, tb);
      return;
   }

   if (data->count != 1)
      return;   // Cannot handle for now

   type_t type = tree_type(d);

   tb_rewind(tb);
   tb_istr(tb, wave_var_name(wd, d));
   if (type_is_array(type)) {
      int64_t left, right, length;
      range_kind_t dir;
      fst_get_array_range(wd, type, scope, d, 0,
                          &left, &right, &dir, &length);

      tb_printf(tb, "[%"PRIi64":%"PRIi64"]", left, right);
   }
   tb_downcase(tb);

   fst_create_handle(wd, data, tb_get(tb), FST_VD_INPUT, type, data->handle[0]);

   gtkw_end_of_signal(wd->gtkw, tb_get(tb));
}

static void fst_process_signal(wave_dumper_t *wd, rt_scope_t *scope, tree_t d,
                               type_t type, text_buf_t *tb)
{
   if (type_is_homogeneous(type)) {
      gtkw_start_of_signal(wd->gtkw);

      rt_signal_t *s = find_signal(scope, d);
      if (s == NULL)
         return;
      else if (s->where != d || hash_get(wd->bysignal, s) != NULL)
         fst_alias_var(wd, d, scope, s, tb);  // Collapsed with another signal
      else if (type_is_array(type))
         fst_create_array_var(wd, d, s, type, tb);
      else
         fst_create_scalar_var(wd, d, s, type, tb);
   }
   else if (type_is_record(type)) {
      rt_scope_t *sub = child_scope(scope, d);
      if (sub != NULL)   // NULL means signal was optimised out
         fst_create_record_var(wd, d, sub, type, "", tb);
   }
   else {
      rt_scope_t *sub = child_scope(scope, d);
      if (sub != NULL && should_dump_array(d, sub->children.count))
         fst_create_record_array_var(wd, d, sub, type, 0, 0,
                                     sub->children.count, "", tb);
   }
}

// The signal an alias of an external name, such as
// alias d is << signal .top.x.driver : t >>, names, and the scope of it
static bool fst_external_alias(wave_dumper_t *wd, rt_scope_t *scope, tree_t d,
                               tree_t *target, rt_scope_t **where)
{
   if (tree_kind(d) != T_ALIAS)
      return false;

   tree_t value = tree_value(d);
   if (tree_kind(value) != T_EXTERNAL_NAME || tree_class(value) != C_SIGNAL)
      return false;

   return find_external(wd->model, scope, value, target, where);
}

// The alias D is dumped as the signal it names, under its own name: as an
// alias of the signal's variables (or, when the signal is not dumped yet,
// as the signal, which is then the alias)
static void fst_process_alias(wave_dumper_t *wd, rt_scope_t *scope, tree_t d,
                              text_buf_t *tb)
{
   tree_t target;
   rt_scope_t *where;
   if (!fst_external_alias(wd, scope, d, &target, &where))
      return;

   wd->rename_decl = target;
   wd->rename      = tree_ident(d);

   fst_process_signal(wd, where, target, tree_type(target), tb);

   wd->rename_decl = NULL;
   wd->rename      = NULL;
}

static fst_type_t *fst_get_data_type(wave_dumper_t *wd, data_type_t dt)
{
   if (wd->datatypes[dt] == (void *)-1)
      return NULL;
   else if (wd->datatypes[dt] != NULL)
      return wd->datatypes[dt];

   fst_type_t *ft = xcalloc(sizeof(fst_type_t));

   switch (dt) {
   case DT_LOGIC:
   case DT_IMPLICIT:
      ft->sdt     = FST_SDT_NONE;
      ft->vartype = FST_VT_SV_LOGIC;
      ft->fn      = fst_fmt_verilog;
      ft->u.map   = "01zx";
      ft->size    = 1;
      break;
   case DT_INTEGER:
      ft->sdt     = FST_SDT_NONE;
      ft->vartype = FST_VT_VCD_INTEGER;
      ft->fn      = fst_fmt_verilog;
      ft->u.map   = "01zx";
      ft->size    = 1;
      break;
   default:
      goto poison;
   }

   return (wd->datatypes[dt] = ft);

 poison:
   wd->datatypes[dt] = (void *)-1;
   free(ft);
   return NULL;
}

static void fst_process_verilog(wave_dumper_t *wd, rt_scope_t *scope,
                                tree_t wrap, vlog_node_t v, text_buf_t *tb)
{
   gtkw_start_of_signal(wd->gtkw);

   rt_signal_t *s = find_signal(scope, wrap);
   if (s == NULL)
      return;
   else if (s->where != wrap)
      return;  // Collapsed with another signal

   vlog_node_t type = vlog_type(v);
   if (vlog_kind(type) != V_DATA_TYPE)
      return;  // Not supported

   vlog_node_t d0 = NULL;
   const int nranges = vlog_ranges(type);
   if (nranges > 1)
      return;
   else if (nranges == 1) {
      d0 = vlog_range(type, 0);
      if (vlog_subkind(d0) == V_DIM_UNPACKED)
         return;
   }

   const data_type_t dt = vlog_subkind(type);
   fst_type_t *ft = fst_get_data_type(wd, dt);
   if (ft == NULL)
      return;

   tb_rewind(tb);
   tb_istr(tb, vlog_ident(v));

   switch (dt) {
   case DT_IMPLICIT:
   case DT_LOGIC:
   case DT_BIT:
      if (d0 != NULL) {
         int64_t left, right;
         vlog_bounds(d0, &left, &right);

         tb_printf(tb, "[%"PRIi64":%"PRIi64"]", left, right);
      }
      break;
   default:
      break;
   }


   fst_data_t *data = xcalloc(sizeof(fst_data_t) + sizeof(fstHandle));
   data->type   = ft;
   data->count  = 1;
   data->size   = ft->size * vlog_size(type);
   data->dumper = wd;

   enum fstVarDir dir = FST_VD_IMPLICIT;

   data->handle[0] = fstWriterCreateVar2(
      wd->fst_ctx,
      data->type->vartype,
      dir,
      data->size,
      tb_get(tb),
      0,
      NULL,
      FST_SVT_NONE,
      data->type->sdt);

   data->decl   = wrap;
   data->signal = s;
   wave_watch(wd, data);

   gtkw_end_of_signal(wd->gtkw, tb_get(tb));
}

static void fst_enter_scope(wave_dumper_t *wd, tree_t unit, rt_scope_t *scope,
                            text_buf_t *tb)
{
   // A design translated from Verilog (--std=2040) has modules and named
   // blocks, as Verilog's own VCD names them; a VHDL design its VHDL kinds
   const bool vlog = (standard() == STD_MX);

   enum fstScopeType st;
   switch (tree_kind(unit)) {
   case T_ARCH:
   case T_COMPONENT:
      st = vlog ? FST_ST_VCD_MODULE : FST_ST_VHDL_ARCHITECTURE;
      break;
   case T_BLOCK:
      st = vlog ? FST_ST_VCD_BEGIN : FST_ST_VHDL_BLOCK;
      break;
   case T_FOR_GENERATE:
      st = vlog ? FST_ST_VCD_BEGIN : FST_ST_VHDL_FOR_GENERATE;
      break;
   case T_IF_GENERATE:
      st = vlog ? FST_ST_VCD_BEGIN : FST_ST_VHDL_IF_GENERATE;
      break;
   case T_PACKAGE: st = FST_ST_VHDL_PACKAGE; break;
   case T_VERILOG: st = FST_ST_VCD_MODULE; break;
   default:
      st = FST_ST_VHDL_ARCHITECTURE;
      warn_at(tree_loc(unit), "no FST scope type for %s",
              tree_kind_str(tree_kind(unit)));
      break;
   }

   const loc_t *loc = tree_loc(unit);
   fstWriterSetSourceStem(wd->fst_ctx, loc_file_str(loc), loc->first_line, 1);

   tb_rewind(tb);
   tb_istr(tb, tree_ident(scope->where));
   tb_downcase(tb);

   // TODO: store the component name in T_HIER somehow?
   fstWriterSetScope(wd->fst_ctx, st, tb_get(tb), "");

   if (wd->gtkw != NULL) {
      if (scope->kind == SCOPE_INSTANCE && tb_len(wd->gtkw->hier) > 0)
         tb_append(wd->gtkw->hier, '.');
      tb_cat(wd->gtkw->hier, tb_get(tb));

      gtkw_print_scope_comment(wd->gtkw, scope, scope->kind, tb, true);

      wd->gtkw->colour = (wd->gtkw->colour % 7) + 1;
   }
}

static void fst_leave_scope(wave_dumper_t *wd)
{
   fstWriterSetUpscope(wd->fst_ctx);

   if (wd->gtkw != NULL) {
      const char *h = tb_get(wd->gtkw->hier);
      const char *prev = strrchr(h, '.');
      if (prev != NULL)
         tb_trim(wd->gtkw->hier, prev - h);
   }
}

// The block whose signals the walk below dumps: the implicit block statement
// created for a component instantiation, else BLOCK itself
static tree_t fst_inner_block(tree_t block)
{
   tree_t h = tree_decl(block, 0);
   assert(tree_kind(h) == T_HIER);

   if (tree_subkind(h) == T_COMPONENT && tree_stmts(block) > 0) {
      tree_t inner = tree_stmt(block, 0);
      assert(tree_kind(inner) == T_BLOCK);
      return inner;
   }

   return block;
}

// Does the walk below dump a signal of BLOCK or of a block below it.  Only
// asked with --include, --exclude or --dump-scope, which can leave a scope
// nothing to dump (vamos excludes the Verilog translator's own nets, so
// the instances it makes for gates and continuous assignments, such as
// sv_and_ivl_1, have none): such a scope is left out of the waveform, as
// its signals are.  (A signal selected here can still have a type that
// cannot be dumped; its scope is then written with nothing in it.)
static bool fst_block_dumps_any(wave_dumper_t *wd, tree_t block)
{
   block = fst_inner_block(block);

   rt_scope_t *scope = find_scope(wd->model, block);
   if (scope == NULL)
      return false;

   const int nports = tree_ports(block);
   for (int i = 0; i < nports; i++) {
      if (wave_should_dump(scope, tree_ident(tree_port(block, i))))
         return true;
   }

   const int ndecls = tree_decls(block);
   for (int i = 0; i < ndecls; i++) {
      tree_t d = tree_decl(block, i);
      switch (tree_kind(d)) {
      case T_SIGNAL_DECL:
         if (wave_should_dump(scope, tree_ident(d)))
            return true;
         break;
      case T_IMPLICIT_SIGNAL:
         if (is_driver_or_other(d)
             && wave_should_dump(scope, wave_decl_name(d)))
            return true;
         break;
      case T_ALIAS:
         {
            tree_t target;
            rt_scope_t *where;
            if (wave_should_dump(scope, tree_ident(d))
                && fst_external_alias(wd, scope, d, &target, &where))
               return true;
         }
         break;
      case T_VERILOG:
         {
            vlog_node_t v = tree_vlog(d);
            const vlog_kind_t kind = vlog_kind(v);
            if ((kind == V_NET_DECL || kind == V_VAR_DECL)
                && wave_should_dump(scope, vlog_ident(v)))
               return true;
         }
         break;
      default:
         break;
      }
   }

   const int nstmts = tree_stmts(block);
   for (int i = 0; i < nstmts; i++) {
      tree_t s = tree_stmt(block, i);
      if (tree_kind(s) == T_BLOCK && fst_block_dumps_any(wd, s))
         return true;
   }

   return false;
}

static void fst_walk_design(wave_dumper_t *wd, tree_t block)
{
   tree_t h = tree_decl(block, 0);
   assert(tree_kind(h) == T_HIER);

   rt_scope_t *scope = find_scope(wd->model, block);
   if (scope == NULL)
      fatal_trace("missing scope for %s", istr(tree_ident(block)));

   if (scopes.count > 0) {
      // A --dump-scope naming this instance names something, even when
      // the scope has nothing left to dump
      LOCAL_TEXT_BUF path = tb_new();
      get_path_name(find_scope(wd->model, fst_inner_block(block)), path);
      wave_mark_scope(tb_get(path));
   }

   if ((excl.count > 0 || incl.count > 0 || scopes.count > 0)
       && !fst_block_dumps_any(wd, block))
      return;

   LOCAL_TEXT_BUF tb = tb_new();
   fst_enter_scope(wd, tree_ref(h), scope, tb);

   if (tree_subkind(h) == T_COMPONENT && tree_stmts(block) > 0) {
      // Skip over implicit block statement created for component
      // instantiation
      block = tree_stmt(block, 0);
      assert(tree_kind(block) == T_BLOCK);

      scope = find_scope(wd->model, block);
   }

   const int nports = tree_ports(block);
   for (int i = 0; i < nports; i++) {
      tree_t p = tree_port(block, i);
      if (wave_should_dump(scope, tree_ident(p)))
         fst_process_signal(wd, scope, p, tree_type(p), tb);
   }

   const int ndecls = tree_decls(block);
   for (int i = 0; i < ndecls; i++) {
      tree_t d = tree_decl(block, i);
      switch (tree_kind(d)) {
      case T_SIGNAL_DECL:
         if (wave_should_dump(scope, tree_ident(d)))
            fst_process_signal(wd, scope, d, tree_type(d), tb);
         break;
      case T_IMPLICIT_SIGNAL:
         // What X'DRIVER sends and X'OTHER is handed, as X'driver and
         // X'other (the other implicit signals follow from X)
         if (is_driver_or_other(d)
             && wave_should_dump(scope, wave_decl_name(d)))
            fst_process_signal(wd, scope, d, tree_type(d), tb);
         break;
      case T_ALIAS:
         // An external name's signal, under the alias's name
         if (wave_should_dump(scope, tree_ident(d)))
            fst_process_alias(wd, scope, d, tb);
         break;
      case T_VERILOG:
         {
            vlog_node_t v = tree_vlog(d);
            const vlog_kind_t kind = vlog_kind(v);
            if (kind != V_NET_DECL && kind != V_VAR_DECL)
               continue;
            else if (wave_should_dump(scope, vlog_ident(v)))
               fst_process_verilog(wd, scope, d, v, tb);
         }
         break;
      default:
         break;
      }
   }

   const int nstmts = tree_stmts(block);
   for (int i = 0; i < nstmts; i++) {
      tree_t s = tree_stmt(block, i);
      switch (tree_kind(s)) {
      case T_BLOCK:
         fst_walk_design(wd, s);
         break;
      case T_PROCESS:
      case T_VERILOG:
         break;
      case T_PSL_DIRECT:
         break;   // TODO: consider emitting to FST
      default:
         fatal_trace("cannot handle tree kind %s in fst_walk_design",
                     tree_kind_str(tree_kind(s)));
      }
   }

   fst_leave_scope(wd);
}

static void fst_walk_packages(wave_dumper_t *wd)
{
   rt_scope_t *root = root_scope(wd->model);
   assert(root != NULL);
   assert(root->kind == SCOPE_ROOT);

   if (wd->gtkw != NULL)
      tb_rewind(wd->gtkw->hier);

   LOCAL_TEXT_BUF tb = tb_new();

   for (int i = 0; i < root->children.count; i++) {
      rt_scope_t *s = root->children.items[i];
      if (s->kind != SCOPE_PACKAGE)
         continue;

      fst_enter_scope(wd, s->where, s, tb);

      const int ndecls = tree_decls(s->where);
      for (int j = 0; j < ndecls; j++) {
         tree_t d = tree_decl(s->where, j);
         if (tree_kind(d) == T_SIGNAL_DECL)
            fst_process_signal(wd, s, d, tree_type(d), tb);
      }

      fst_leave_scope(wd);
   }
}

void wave_dumper_restart(wave_dumper_t *wd, rt_model_t *m, jit_t *jit)
{
   wd->last_time = UINT64_MAX;
   wd->model     = m;
   wd->jit       = jit;

   fst_walk_design(wd, tree_stmt(wd->top, 0));
   fst_walk_packages(wd);
   wave_check_scopes();

   if (wd->gtkw != NULL) {
      fclose(wd->gtkw->file);
      tb_free(wd->gtkw->hier);
      free(wd->gtkw);
      wd->gtkw = NULL;
   }

#ifdef HAVE_SVCD
   if (wd->svcd != NULL) {
      // The taps gave the initial values when they were attached
      svcd_put_schema(wd);

      // Controllable from other processes unless SVCD_CTL=0 (nvc's time
      // unit is 1 fs; t_next comes from the event queue).  Each dumped
      // signal can be selected in and out: with SVCD_RECORD=none the
      // first hold selects every one out, after its value at time 0
      const svcd_ctl_opts ctl = {
         .time_mul = 1,
         .time_exp = -15,
         .nunits   = wd->dumped.count,
         .caps     = SVCD_CTL_CAP_PAUSE | SVCD_CTL_CAP_STEP
                   | SVCD_CTL_CAP_UNTIL | SVCD_CTL_CAP_SEAL
                   | SVCD_CTL_CAP_STOP | SVCD_CTL_CAP_TNEXT
                   | (wd->dumped.count > 0 ? SVCD_CTL_CAP_SELECT : 0),
      };
      svcd_writer_ctl_open(wd->svcd, &ctl);
      wd->svcd_ctl = svcd_writer_ctl_poll(wd->svcd);

      model_set_phase_cb(m, END_TIME_STEP, svcd_end_step, wd);
      model_set_phase_cb(m, END_OF_SIMULATION, svcd_close, wd);
      return;
   }
#endif

   // Emitting the initial values must happen after all FST variables
   // are created to avoid expensive mmap/munmap calls
   for (int i = 0; i < wd->dumped.count; i++) {
      fst_data_t *data = wd->dumped.items[i];
      fst_event_cb(0, data->signal, data->watch, data);
   }

   model_set_phase_cb(m, END_OF_SIMULATION, fst_close, wd);
}

wave_dumper_t *wave_dumper_new(const char *file, const char *gtkw_file,
                               tree_t top, wave_format_t format)
{
   wave_dumper_t *wd = xcalloc(sizeof(wave_dumper_t));
   wd->top       = top;
   wd->last_time = UINT64_MAX;
   wd->typecache = hash_new(128);
   wd->bysignal  = hash_new(1024);

   if (format == WAVE_FORMAT_SVCD) {
#ifdef HAVE_SVCD
      char tmpdir[PATH_MAX];
      checked_sprintf(tmpdir, PATH_MAX, "%s/svcdXXXXXX",
                      getenv("TMPDIR") ?: "/tmp");
      if (mkdtemp(tmpdir) == NULL)
         fatal_errno("mkdtemp");

      char err[256];
      wd->svcd = svcd_writer_open(file, NULL, err, sizeof(err));
      if (wd->svcd == NULL)
         fatal("%s", err);

      wd->svcd_wp   = svcd_writer_log_begin(wd->svcd);
      wd->svcd_mark = true;
      wd->svcd_hier = xasprintf("%s/hier.fst", tmpdir);
      wd->fst_ctx   = fstWriterCreate(wd->svcd_hier, 1);
#else
      fatal("this build of nvc cannot write the svcd waveform format");
#endif
   }
   else if (format == WAVE_FORMAT_VCD) {
#if defined __CYGWIN__ || defined __MINGW32__
      const char *tmpdir = ".";
#else
      char tmpdir[PATH_MAX] = "/tmp/vcdXXXXXX";
      checked_sprintf(tmpdir, PATH_MAX, "%s/vcdXXXXXX",
                      getenv("TMPDIR") ?: "/tmp");
      if (mkdtemp(tmpdir) == NULL)
         fatal_errno("mkdtemp");
#endif

      wd->vcdfile = fopen(file, "wb");
      if (wd->vcdfile == NULL)
         fatal_errno("%s", file);

      wd->tmpfst  = xasprintf("%s" DIR_SEP "temp.fst", tmpdir);
      wd->fst_ctx = fstWriterCreate(wd->tmpfst, 1);
   }
   else {
      wd->vcdfile = NULL;
      wd->tmpfst  = NULL;
      wd->fst_ctx = fstWriterCreate(file, 1);
   }

   if (wd->fst_ctx == NULL)
      fatal("fstWriterCreate failed");

   fstWriterSetFileType(wd->fst_ctx, FST_FT_VHDL);
   fstWriterSetTimescale(wd->fst_ctx, -15);
   fstWriterSetVersion(wd->fst_ctx, PACKAGE_STRING);
   fstWriterSetPackType(wd->fst_ctx, 0);
   fstWriterSetRepackOnClose(wd->fst_ctx, 1);
   fstWriterSetParallelMode(wd->fst_ctx, 0);

   if (gtkw_file != NULL) {
      wd->gtkw = xcalloc(sizeof(gtkw_writer_t));
      if ((wd->gtkw->file = fopen(gtkw_file, "w")) == NULL)
         fatal_errno("%s", gtkw_file);

      wd->gtkw->hier   = tb_new();
      wd->gtkw->colour = 3;
   }

   return wd;
}

void wave_dumper_free(wave_dumper_t *wd)
{
   for (int i = 0; i < wd->dumped.count; i++)
      free(wd->dumped.items[i]);
   ACLEAR(wd->dumped);
#ifdef HAVE_SVCD
   ACLEAR(wd->svcd_pend);
#endif

   hash_free(wd->typecache);
   hash_free(wd->bysignal);
   free(wd);
}

void wave_include_glob(const char *glob)
{
   APUSH(incl, ((glob_t){ .text = strdup(glob), .len = strlen(glob) }));
}

void wave_exclude_glob(const char *glob)
{
   APUSH(excl, ((glob_t){ .text = strdup(glob), .len = strlen(glob) }));
}

static void wave_process_file(const char *fname, bool include)
{
   FILE *f = fopen(fname, "r");
   if (f == NULL)
      return;

   notef("%s signals from %s", include ? "including" : "excluding", fname);

   char line[1024];
   while (!feof(f) && (fgets(line, sizeof(line), f) != NULL)) {
      // Erase comments
      bool comment = false;
      for (char *p = line; *p != '\0'; p++) {
         if (*p == '#')
            comment = true;
         if (comment || (*p == '\r') || (*p == '\n'))
            *p = '\0';
      }

      char glob[1024];
      if (sscanf(line, " %1023s ", glob) == 1) {
         if (include)
            wave_include_glob(glob);
         else
            wave_exclude_glob(glob);
      }
   }

   fclose(f);
}

void wave_include_file(const char *base)
{
   char *inclf LOCAL = xasprintf("%s.include", base);
   wave_process_file(inclf, true);

   char *exclf LOCAL = xasprintf("%s.exclude", base);
   wave_process_file(exclf, false);
}

void wave_include_scope(const char *spec)
{
   // PATH[,LEVELS]: the signals of the instance PATH and of LEVELS - 1
   // levels of instances below it (0, the default: every level), or the
   // single signal PATH, as Verilog's $dumpvars(LEVELS, PATH).  PATH is a
   // path name (":top:u1") or a Verilog hierarchical name ("top.u1")
   const char *comma = strrchr(spec, ',');
   int levels = 0;
   size_t len = strlen(spec);
   if (comma != NULL) {
      char *end = NULL;
      const long n = strtol(comma + 1, &end, 10);
      if (end == comma + 1 || *end != '\0' || n < 0 || n > INT_MAX)
         fatal("invalid level count in $bold$--dump-scope=%s$$: expected a "
               "path and a non-negative number of levels such as top.u1,2",
               spec);
      levels = n;
      len = comma - spec;
   }

   LOCAL_TEXT_BUF tb = tb_new();
   for (size_t i = 0; i < len; i++) {
      const char ch = spec[i];
      if (i == 0 && ch != ':' && ch != '.')
         tb_append(tb, ':');
      tb_append(tb, ch == '.' ? ':' : ch);
   }
   tb_downcase(tb);

   if (tb_len(tb) <= 1)
      fatal("$bold$--dump-scope=%s$$ names no instance", spec);

   APUSH(scopes, ((dump_scope_t){ .path = xstrdup(tb_get(tb)),
                                  .spec = xstrndup(spec, len),
                                  .levels = levels }));
}

// A --dump-scope that names nothing dumps nothing: say so, never silently
static void wave_check_scopes(void)
{
   for (int i = 0; i < scopes.count; i++) {
      if (!scopes.items[i].matched)
         warnf("waveform dump scope %s (--dump-scope) names no instance or "
               "signal of the design: nothing is dumped for it",
               scopes.items[i].spec);
   }
}

// The instance or block with path name PATH exists: the dump scopes naming it
static void wave_mark_scope(const char *path)
{
   for (int i = 0; i < scopes.count; i++) {
      if (strcmp(scopes.items[i].path, path) == 0)
         scopes.items[i].matched = true;
   }
}

// Is the signal NAME in the scope with path name SPATH below a --dump-scope
static bool wave_in_dump_scope(const char *spath, const char *name)
{
   const size_t slen = strlen(spath);

   for (int i = 0; i < scopes.count; i++) {
      dump_scope_t *d = &(scopes.items[i]);
      const size_t plen = strlen(d->path);

      if (strcmp(name, d->path) == 0)
         return (d->matched = true);   // The signal itself
      else if (slen < plen || strncmp(spath, d->path, plen) != 0)
         continue;
      else if (slen > plen && spath[plen] != ':')
         continue;   // ":tb:u10" is not below ":tb:u1"

      // Level 1 is the instance itself, 2 its children, ...
      int depth = 1;
      for (const char *p = spath + plen; *p; p++)
         depth += (*p == ':');

      if (d->levels == 0 || depth <= d->levels)
         return true;
   }

   return false;
}

static bool wave_should_dump(rt_scope_t *scope, ident_t id)
{
   if (excl.count == 0 && incl.count == 0 && scopes.count == 0)
      return true;

   LOCAL_TEXT_BUF tb = tb_new();
   get_path_name(scope, tb);
   const size_t spath_len = tb_len(tb);
   tb_append(tb, ':');
   tb_istr(tb, id);
   tb_downcase(tb);

   ident_t name = ident_new(tb_get(tb));

   wave_mark_scope(tb_get(tb));   // A --dump-scope naming this signal

   for (int i = 0; i < excl.count; i++) {
      if (ident_glob(name, excl.items[i].text, excl.items[i].len))
         return false;
   }

   for (int i = 0; i < incl.count; i++) {
      if (ident_glob(name, incl.items[i].text, incl.items[i].len))
         return true;
   }

   if (scopes.count > 0) {
      char *spath LOCAL = xstrndup(tb_get(tb), spath_len);
      if (wave_in_dump_scope(spath, tb_get(tb)))
         return true;
   }

   return (incl.count == 0 && scopes.count == 0);
}
