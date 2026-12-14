//
//  Copyright (C) 2011-2023  Nick Gasson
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

#ifndef _RT_STRUCTS_H
#define _RT_STRUCTS_H

#include "prim.h"
#include "array.h"
#include "mask.h"
#include "jit/jit.h"
#include "jit/jit-ffi.h"
#include "rt/mspace.h"
#include "rt/rt.h"
#include "thread.h"

typedef void *(*value_fn_t)(rt_nexus_t *);

typedef A(rt_scope_t *) scope_list_t;
typedef A(rt_prop_t *) prop_list_t;
typedef A(rt_signal_t *) signal_list_t;
typedef A(rt_proc_t *) proc_list_t;
typedef A(rt_alias_t *) alias_list_t;

// An external name an instance bound when it was elaborated (an alias of
// << signal .top.x : T >>): the object it names, in the block declaring it
typedef struct {
   tree_t name;    // The T_EXTERNAL_NAME
   tree_t decl;    // The object it names
   tree_t block;   // Where that is declared
} rt_ename_t;

typedef A(rt_ename_t) ename_list_t;

typedef enum {
   W_PROC, W_WATCH, W_IMPLICIT, W_PROPERTY, W_TRANSFER, W_TRIGGER, W_ASSIGN,
} wakeable_kind_t;

typedef uint32_t wakeup_gen_t;

typedef enum {
   FUNC_TRIGGER, OR_TRIGGER, CMP_TRIGGER, LEVEL_TRIGGER
} trigger_kind_t;

// Virtual method table for a schedulable object. The scheduler dispatches
// through this instead of switching on `kind`, so a new kind of schedulable
// is a new vtable rather than another case in the hot loop -- and an
// individual object can be given a specialized vtable (e.g. an accel chunk
// that schedules itself once per delta) without changing its kind.
typedef struct _wakeable_vtable wakeable_vtable_t;

typedef struct {
   const wakeable_vtable_t *vtable;  // FIRST: zero-offset recovery for dispatch
   wakeable_kind_t kind : 8;
   unsigned        pending : 1;
   unsigned        postponed : 1;
   unsigned        delayed : 1;
   unsigned        zombie : 1;
   unsigned        fastclk : 1;   // NVC_FAST_CLK: clk-only, dispatched by table
   unsigned        fastclk_ee : 1; // wide table: EVERY-EVENT member (also pends
                                   // on a registered companion, e.g. async rst);
                                   // cleared everywhere fastclk is cleared
   unsigned        fastclk_counted : 1; // this pend incremented fastclk_npending
                                   // (exact pairing so the atomic decrement at
                                   // resume/evict can never under/overshoot)
   unsigned        fused_cone : 1; // comb_fused_* block: force/release re-runs it
   unsigned        dep_recorded : 1; // cone's depositor map entries complete
   unsigned        wait_state : 2; // 0=first activation, 1=static (entries
                                   // persist, sched/clear no-op), 2=dynamic
   unsigned        resetting : 1;  // inside reset_process (static-wait arming)
   unsigned        dyn_wait : 1;   // armed an event wait from the process
                                   // body (a dynamic wait statement), not
                                   // only from the reset block
   unsigned        timed_wait : 1; // this activation suspended on a timeout
                                   // longer than a delta (`wait for T`)
   rt_trigger_t   *trigger;
} rt_wakeable_t;

// wake: enqueue this object to run in the current delta (what the old
// wakeup_one switch did per kind). Called with the fastclk/pending guards
// already applied.
struct _wakeable_vtable {
   void (*wake)(rt_model_t *m, rt_wakeable_t *obj);
};

typedef struct _rt_trigger {
   rt_wakeable_t   wakeable;
   jit_handle_t    handle;
   unsigned        nargs;
   uint64_t        epoch;
   void           *pending;
   rt_trigger_t   *chain;
   trigger_kind_t  kind;
   jit_scalar_t    result;
   jit_scalar_t    args[];
} rt_trigger_t;

// Virtual method table for process execution.
// Default runs via JIT. Can be replaced with compiled state machine.
typedef struct _rt_proc rt_proc_t;
typedef void (*proc_eval_fn)(rt_model_t *m, rt_proc_t *proc);

typedef struct _rt_proc_vtable {
   proc_eval_fn eval;     // execute one cycle
   void (*reset)(rt_proc_t *proc);  // revert to default vtable
   // Per-instance abort policy. Invoked at the scheduler's landing pad after an
   // abort unwound out of THIS process, so an instance decides what an abort
   // means for it (stop the run, record and continue, demote severity) instead
   // of one global rule baked into the unwind target. NULL => stop the run.
   void (*on_abort)(rt_model_t *m, rt_proc_t *proc);
} rt_proc_vtable_t;

struct _rt_proc {
   const rt_proc_vtable_t *vtable;
   rt_wakeable_t  wakeable;
   tree_t         where;
   ident_t        name;
   jit_handle_t   handle;
   tlab_t        *tlab;
   rt_scope_t    *scope;
   mptr_t         privdata;
   eval_arena_t  *arena;        // Claimed along with tlab (proc_claim_tlab)
   // Static-wait tracking: registered sensitivity set (built on the first
   // activation, entries then persist on the pending lists forever) and
   // the fingerprint used to verify later activations re-arm the same set.
   rt_nexus_t   **wait_set;
   unsigned       wait_count, wait_cap;   // wait_set[] registrations
   unsigned       wait_fpcount;            // fingerprint sched-call count
   // Phase D S2a partition id (PART_NONE when unpartitioned).  Placed in the
   // existing 4-byte alignment hole between wait_fpcount and wait_sig, so
   // sizeof(rt_proc_t) is unchanged at 144 bytes -- see rt/partition.h.
   uint16_t       part;
   uint64_t       wait_sig;
   unsigned       cur_count;
   uint64_t       cur_sig;
   rt_nexus_t   **cur_set;      // this activation's re-arm set (for demote)
   unsigned       cur_cap;
};

STATIC_ASSERT(sizeof(rt_proc_t) <= 184);   // +static-wait tracking

typedef struct _rt_prop {
   rt_wakeable_t  wakeable;
   psl_node_t     where;
   ident_t        name;
   jit_handle_t   handle;
   rt_scope_t    *scope;
   bit_mask_t     state;
   bit_mask_t     newstate;
   mptr_t         privdata;
   bool           strong;
} rt_prop_t;

typedef union {
   uint8_t   bytes[8];
   uint64_t  qword;
   void     *ext;
} rt_value_t;

STATIC_ASSERT(sizeof(rt_value_t) == 8);

struct waveform {
   uint64_t    when;
   waveform_t *next;
   rt_value_t  value;
};

STATIC_ASSERT(sizeof(waveform_t) <= 24);

typedef struct {
   unsigned       count;
   unsigned       max;
   rt_wakeable_t *wake[];
} rt_pending_t;

typedef enum {
   SOURCE_DRIVER,
   SOURCE_PORT,
   SOURCE_FORCING,
   SOURCE_DEPOSIT,
   SOURCE_IMPLICIT,
} source_kind_t;

typedef struct {
   rt_proc_t  *proc;
   rt_nexus_t *nexus;
   waveform_t  waveforms;
} rt_driver_t;

typedef struct {
   rt_nexus_t *nexus;
   rt_value_t  result;
} conv_input_t;

typedef struct _rt_conv_func {
   ffi_closure_t  driving;
   ffi_closure_t  effective;
   unsigned       ninputs;
   unsigned       maxinputs;
   conv_input_t  *inputs;
   rt_source_t   *outputs;
   uint64_t       when;
   unsigned       iteration;
   conv_input_t   tail[];
} rt_conv_func_t;

typedef struct {
   rt_nexus_t     *output;
   rt_nexus_t     *input;
   rt_conv_func_t *conv_func;
   rt_value_t      conv_result;
} rt_port_t;

typedef struct {
   rt_nexus_t *nexus;
   rt_value_t  value;
} rt_pseudo_t;

typedef struct _rt_source {
   rt_source_t    *chain_input;
   rt_source_t    *chain_output;
   source_kind_t   tag;
   unsigned        disconnected : 1;
   unsigned        fastqueued : 1;
   unsigned        sigqueued : 1;
   unsigned        pseudoqueued : 1;
   unsigned        was_active : 1;
   unsigned        aj_rerouted : 1;   // owning proc rerouted into accel chunk
   union {
      rt_port_t   port;
      rt_driver_t driver;
      rt_pseudo_t pseudo;
   } u;
} rt_source_t;

STATIC_ASSERT(sizeof(rt_source_t) <= 64);

typedef struct {
   ffi_closure_t closure;
   res_flags_t   flags;
   int8_t        tab2[16][16];
   int8_t        tab1[16];
} res_memo_t;

typedef struct _rt_pipe_fifo {
   uint32_t       capacity;    // max entries (default 1)
   uint32_t       count;       // current entries
   uint32_t       head;        // read index
   uint32_t       tail;        // write index
   uint32_t       elem_size;   // bytes per element
   rt_wakeable_t *rd_wait;     // processes blocked on empty
   rt_wakeable_t *wr_wait;     // processes blocked on full
   uint8_t        data[];      // circular buffer: capacity * elem_size
} rt_pipe_fifo_t;

// Virtual method table for nexus signal operations.
// Default entries point at the full general-case implementations.
// Can be replaced at runtime with short-circuit fast paths
// (e.g. single-driver direct store, federation bridge redirect).
typedef struct _rt_nexus_vtable {
   // Ordered hottest-first, so the hottest dispatch lands at vtable offset 0
   // (zero-displacement indirect call, first in the vtable's cache line). The
   // per-delta driving recompute and event notify are the hot pair; deposit
   // (effective-value) is colder; read_source is never dispatched through the
   // vtable (only stored) so it goes last.
   void  (*update_driving)(rt_model_t *m, rt_nexus_t *n);
   void  (*notify)(rt_model_t *m, rt_nexus_t *n);
   void  (*deposit)(rt_model_t *m, rt_nexus_t *n, const void *value);
   void *(*read_source)(rt_nexus_t *nexus, rt_source_t *src);
} rt_nexus_vtable_t;

typedef struct _rt_nexus {
   const rt_nexus_vtable_t *vtable;
   rt_nexus_t    *chain;
   rt_signal_t   *signal;
   uint32_t       offset;
   delta_cycle_t  active_delta;
   delta_cycle_t  event_delta;
   uint32_t       width;
   net_flags_t    flags;
   uint8_t        size;
   uint8_t        n_sources;
   uint8_t        rank;
   uint64_t       last_event;
   void          *pending;
   rt_source_t   *outputs;
   void          *free_value;
   rt_pipe_fifo_t *pipe_fifo;
   rt_source_t    sources;
} rt_nexus_t;

STATIC_ASSERT(sizeof(rt_nexus_t) <= 144);

// The code generator knows the layout of this struct
typedef struct _sig_shared {
   uint32_t    size;
   sig_flags_t flags;
   uint8_t     data[];
} sig_shared_t;

typedef struct {
   int         how;
   rt_nexus_t *nexus[];
} rt_index_t;

typedef struct _rt_signal {
   tree_t        where;
   rt_scope_t   *parent;
   rt_index_t   *index;
   res_memo_t   *resolution;
   nvc_lock_t    lock;
   uint32_t      offset;
   uint32_t      n_nexus;
   rt_nexus_t    nexus;
   sig_shared_t  shared;
} rt_signal_t;

STATIC_ASSERT(sizeof(rt_signal_t) + 8 <= 208);

typedef struct _rt_implicit {
   rt_wakeable_t wakeable;
   ffi_closure_t closure;
   uint64_t      delay;
   rt_signal_t   signal;   // Has a flexible member
} rt_implicit_t;

typedef struct {
   rt_wakeable_t  wakeable;
   rt_proc_t     *proc;
   rt_nexus_t    *target;
   rt_nexus_t    *source;
   int64_t        after;
   int64_t        reject;
   unsigned       count;
} rt_transfer_t;

typedef struct _rt_alias {
   rt_alias_t  *chain;
   tree_t       where;
   rt_signal_t *signal;
} rt_alias_t;

typedef enum {
   SCOPE_F_RESOLVED = (1 << 0)
} rt_scope_flags_t;

typedef struct _rt_scope {
   signal_list_t    signals;
   proc_list_t      procs;
   alias_list_t     aliases;
   ename_list_t     enames;
   prop_list_t      properties;
   rt_scope_kind_t  kind;
   rt_scope_flags_t flags;
   unsigned         size;   // For signal scopes
   unsigned         offset;
   ident_t          name;
   tree_t           where;
   mptr_t           privdata;
   rt_scope_t      *parent;
   scope_list_t     children;
   eval_arena_t    *scratch;   // per-instance transient arena (reset per eval)
} rt_scope_t;

typedef struct _rt_watch {
   rt_wakeable_t   wakeable;
   sig_event_fn_t  fn;
   rt_watch_t     *chain_all;
   void           *user_data;
   unsigned        num_slots;
   unsigned        next_slot;
   rt_signal_t    *signals[];
} rt_watch_t;

#endif  // _RT_STRUCTS_H
