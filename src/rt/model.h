//
//  Copyright (C) 2022-2025  Nick Gasson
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

#ifndef _RT_MODEL_H
#define _RT_MODEL_H

#include "prim.h"
#include "rt/rt.h"

typedef enum {
   WATCH_EVENT,
   WATCH_POSTPONED,
   WATCH_INLINE,      // Called at the event itself, inside the kernel
} watch_kind_t;

typedef enum {
   END_OF_INITIALISATION,
   START_OF_SIMULATION,
   START_OF_PROCESSES,
   END_OF_PROCESSES,
   START_OF_POSTPONED,
   LAST_KNOWN_DELTA_CYCLE,
   NEXT_TIME_STEP,
   END_TIME_STEP,
   NEXT_CYCLE,
   END_OF_SIMULATION,
} model_phase_t;

rt_model_t *model_new(jit_t *jit, cover_data_t *cover);
void model_free(rt_model_t *m);
void model_reset(rt_model_t *m);
void model_run(rt_model_t *m, uint64_t stop_time);
bool model_step(rt_model_t *m);
void model_run_init(rt_model_t *m);
void model_run_fini(rt_model_t *m);
int64_t model_step_to(rt_model_t *m, uint64_t stop_time);
bool model_can_create_delta(rt_model_t *m);
int64_t model_now(rt_model_t *m, unsigned *deltas);
int64_t model_next_time(rt_model_t *m);
void model_stop(rt_model_t *m);
bool model_stopped(rt_model_t *m);
void model_interrupt(rt_model_t *m);
void model_interrupt_quiet(rt_model_t *m);
bool model_interrupted(rt_model_t *m);
void model_drop_interrupt(rt_model_t *m);
int model_exit_status(rt_model_t *m);

rt_watch_t *watch_new(rt_model_t *m, sig_event_fn_t fn, void *user,
                      watch_kind_t kind, unsigned slots);
void watch_free(rt_model_t *m, rt_watch_t *w);

void model_set_phase_cb(rt_model_t *m, model_phase_t phase, rt_event_fn_t fn,
                        void *user);
rt_watch_t *model_set_event_cb(rt_model_t *m, rt_signal_t *s, rt_watch_t *w);

// Net taps: receive-only debug ends of a net (a waveform viewer attached
// to a running simulation).  A tap contributes nothing to the net, so no
// resolution has to know about it and it can come and go during a run.
// It is one more receiver, called in line:
//
//   tap_signal  an event on the signal, as a waiter on it that is called
//               at the event (WATCH_INLINE) instead of queued: what a
//               resolver deposits to the 'other or the 'receiver of a
//               port, what the net solver hands an endpoint, or any other
//               change of the signal.  Value: the signal's.
//   tap_net     the net solver's result for the whole net that the signal
//               is the member, a 'driver or an 'other of (elem: the
//               element of a vector member, or -1).  Value: 4 bytes,
//               { std_ulogic position, l3ds value, strength, flags }.
//               NULL if the solver has no such net.
//
// The function is called once when the tap is attached, with the value
// then, and after that each time the value changes.  It runs inside the
// kernel, on the thread that made the change, and may only look: no
// signal may be driven, deposited to or forced from it, and no tap
// attached or freed.  Taps are attached and freed from the simulation
// thread between events (a callback).
typedef struct _rt_tap rt_tap_t;
typedef void (*rt_tap_fn_t)(void *user, uint64_t now, unsigned delta,
                            const void *value, size_t size);

typedef void (*model_pwl_fn_t)(rt_signal_t *s, double level, double slope,
                               void *ctx);
void model_pwl_drain(rt_model_t *m, model_pwl_fn_t fn, void *ctx);
bool model_pwl_ramp(rt_model_t *m, rt_signal_t *s, uint64_t *t0,
                    double *v0, double *slope);

rt_tap_t *tap_signal(rt_model_t *m, rt_signal_t *s, rt_tap_fn_t fn,
                     void *user);
rt_tap_t *tap_net(rt_model_t *m, rt_signal_t *s, int elem, rt_tap_fn_t fn,
                  void *user);
void tap_free(rt_model_t *m, rt_tap_t *t);

// #75 kernel net solver registration (called via the VHPI extension).
// A net may have several members: its signal, and the ports on the way to
// it that have a value of their own.  elems[i] >= 0 selects, for the
// endpoint i that is a member, one element of a vector member signal (the
// canonical element offset, left-to-right storage order); -1 = whole.
bool x_stitch_net_register(int nep, sig_shared_t **drv_ss,
                           sig_shared_t **oth_ss,
                           const uint8_t *dtypes, const uint8_t *otypes,
                           sig_shared_t **echo_ss, const char *net_path,
                           const int32_t *elems, const int32_t *others,
                           int32_t id);
bool x_stitch_net_alias(const char *net_path, const char *alias);
bool x_stitch_short(const char *path_a, const char *path_b, bool on);
bool x_stitch_switch(sig_shared_t *drv_a, sig_shared_t *drv_b, int kind,
                     sig_shared_t *ctl_ss, rt_scope_t *inst);
bool x_stitch_is_wire(const char *path);
bool x_stitch_can_register(void);
void x_stitch_defer(void (*fn)(void));
const char *x_stitch_wire_of(sig_shared_t *ss, int32_t elem);
void model_set_timeout_cb(rt_model_t *m, uint64_t when, rt_event_fn_t fn,
                          void *user);

// Schedule hooks (arena federation): fn is called on thread 0 whenever a
// waveform is scheduled on signal s -- the first nexus written, how many
// elements, the value bytes (laid out as the nexus chain), and the absolute
// time the transaction matures -- before it is queued.
typedef void (*rt_sched_hook_fn_t)(void *ctx, rt_signal_t *s, rt_nexus_t *first,
                                   int count, const void *values,
                                   uint64_t when);
void model_add_sched_hook(rt_signal_t *s, rt_sched_hook_fn_t fn, void *ctx);

void call_with_model(rt_model_t *m, void (*cb)(void *), void *arg);

rt_model_t *get_model(void);
rt_model_t *get_model_or_null(void);
rt_proc_t *get_active_proc(void);
rt_scope_t *get_active_scope(rt_model_t *m);
cover_data_t *get_coverage(rt_model_t *m);

rt_scope_t *find_scope(rt_model_t *m, tree_t container);
rt_scope_t *root_scope(rt_model_t *m);
rt_scope_t *child_scope(rt_scope_t *scope, tree_t decl);
rt_scope_t *child_scope_at(rt_scope_t *scope, int index);
void model_note_external(rt_model_t *m, tree_t name, tree_t decl,
                         tree_t block);
bool find_external(rt_model_t *m, rt_scope_t *scope, tree_t name,
                   tree_t *decl, rt_scope_t **where);
rt_signal_t *find_signal(rt_scope_t *scope, tree_t decl);
rt_proc_t *find_proc(rt_scope_t *scope, tree_t proc);
bool is_signal_scope(rt_scope_t *scope);
rt_scope_t *create_scope(rt_model_t *m, tree_t block, rt_scope_t *parent);

void get_instance_name(rt_scope_t *s, text_buf_t *tb);
void get_path_name(rt_scope_t *s, text_buf_t *tb);

// Replace process execution vtable (for compiled state machine swap)
typedef struct _rt_proc_vtable rt_proc_vtable_t;
void proc_set_vtable(rt_proc_t *proc, const rt_proc_vtable_t *vt);
void proc_reset_vtable(rt_proc_t *proc);
void accel_auto(rt_model_t *m);
void accel_levelize(rt_model_t *m);
void accel_banked_init(rt_model_t *m);
int accel_demote(rt_model_t *m, const char *tok);
void lazy_eval_install(rt_model_t *m);

const void *signal_value(rt_signal_t *s);
const void *signal_last_value(rt_signal_t *s);
uint8_t signal_size(rt_signal_t *s);
uint32_t signal_width(rt_signal_t *s);
size_t signal_expand(rt_signal_t *s, uint64_t *buf, size_t max);
void force_signal(rt_model_t *m, rt_signal_t *s, const void *values,
                  int offset, size_t count);
void release_signal(rt_model_t *m, rt_signal_t *s, int offset, size_t count);
void deposit_signal(rt_model_t *m, rt_signal_t *s, const void *values,
                    int offset, size_t count);
void sched_deposit(rt_model_t *m, rt_signal_t *s, const void *values,
                   int offset, size_t count, int64_t after, bool nonblock);
rt_watch_t *find_watch(rt_nexus_t *n, sig_event_fn_t fn);
void get_forcing_value(rt_signal_t *s, uint8_t *value);

#endif  // _RT_MODEL_H
