//
//  Net taps (rt/model.h, the nvc_vhpi_tap_* extension): a plugin listens in
//  line, as a receive-only end of a net, to what the receivers of the net
//  are given, and comes and goes during the run.
//
//    tap1  a plain signal, deposited to (":=") and assigned ("<="):
//          values, order, two deposits in one delta, a deposit that
//          changes nothing, taps added and removed while it runs
//    tap2  the 'other and the 'driver of a port joined by generated
//          resolver code, of a record type with a real field
//    tap3  a net of switches that the kernel's net solver resolves: the net
//          as a whole, by its signal and by a port, and an endpoint's view
//

#include "vhpi_test.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

typedef void (*tap_fn_t)(void *user, uint64_t now, unsigned delta,
                         const void *value, size_t size);

extern void *nvc_vhpi_tap_signal(vhpiHandleT signal, tap_fn_t fn, void *user);
extern void *nvc_vhpi_tap_implicit(const vhpiCharT *inst,
                                   const vhpiCharT *port, int which,
                                   const vhpiCharT *field, tap_fn_t fn,
                                   void *user);
extern void *nvc_vhpi_tap_net(vhpiHandleT signal, int elem,
                              const vhpiCharT *inst, const vhpiCharT *port,
                              tap_fn_t fn, void *user);
extern int nvc_vhpi_untap(void *tap);

#define NS UINT64_C(1000000)
#define MAX_SEEN 32

// What one tap was called with, and what it has to have been called with:
// the first call is the one made when the tap is attached
typedef struct {
   const char *name;
   int         count;
   size_t      size;
   uint64_t    when[MAX_SEEN];
   int64_t     ival[MAX_SEEN];
   double      rval[MAX_SEEN];
   uint8_t     raw[MAX_SEEN][4];
} seen_t;

static void record(void *user, uint64_t now, unsigned delta,
                   const void *value, size_t size)
{
   seen_t *s = user;
   fail_if(s->count == MAX_SEEN);
   fail_if(value == NULL);

   s->size = size;
   s->when[s->count] = now;

   if (size == 4) {
      int32_t i32;
      memcpy(&i32, value, 4);
      s->ival[s->count] = i32;
      memcpy(s->raw[s->count], value, 4);
   }
   else if (size == 8) {
      memcpy(&(s->ival[s->count]), value, 8);
      memcpy(&(s->rval[s->count]), value, 8);
   }
   else if (size == 1)
      s->ival[s->count] = *(const uint8_t *)value;
   else
      vhpi_assert(vhpiFailure, "%s: a value of %d bytes", s->name, (int)size);

   s->count++;
}

static void check_count(const seen_t *s, int count, size_t size)
{
   if (s->count != count) {
      for (int i = 0; i < s->count; i++)
         vhpi_printf("%s[%d] at %d fs: %d", s->name, i, (int)s->when[i],
                     (int)s->ival[i]);
      vhpi_assert(vhpiFailure, "%s was called %d times, not %d", s->name,
                  s->count, count);
   }
   else if (s->size != size)
      vhpi_assert(vhpiFailure, "%s has values of %d bytes, not %d", s->name,
                  (int)s->size, (int)size);
}

// From call 'first' on: the times in ns and the values
static void check_ints(const seen_t *s, int first, int n,
                       const int *ns, const int64_t *values)
{
   for (int i = 0; i < n; i++) {
      const int at = first + i;
      if (s->when[at] != ns[i] * NS || s->ival[at] != values[i])
         vhpi_assert(vhpiFailure, "%s call %d: %d at %d fs, expected %d "
                     "at %d ns", s->name, at, (int)s->ival[at],
                     (int)s->when[at], (int)values[i], ns[i]);
   }
}

static void check_reals(const seen_t *s, int first, int n,
                        const int *ns, const double *values)
{
   for (int i = 0; i < n; i++) {
      const int at = first + i;
      if (s->when[at] != ns[i] * NS || s->rval[at] != values[i])
         vhpi_assert(vhpiFailure, "%s call %d: %f at %d fs, expected %f "
                     "at %d ns", s->name, at, s->rval[at],
                     (int)s->when[at], values[i], ns[i]);
   }
}

static void after(uint64_t fs, void (*fn)(const vhpiCbDataT *))
{
   vhpiTimeT t = { .high = fs >> 32, .low = fs & 0xffffffff };
   vhpiCbDataT cb = {
      .reason = vhpiCbAfterDelay,
      .cb_rtn = fn,
      .time   = &t,
   };
   VHPI_CHECK(vhpi_register_cb(&cb, 0));
}

static void at_end(void (*fn)(const vhpiCbDataT *))
{
   vhpiCbDataT cb = {
      .reason = vhpiCbEndOfSimulation,
      .cb_rtn = fn,
   };
   VHPI_CHECK(vhpi_register_cb(&cb, 0));
}

static void at_start(void (*fn)(const vhpiCbDataT *))
{
   vhpiCbDataT cb = {
      .reason = vhpiCbStartOfSimulation,
      .cb_rtn = fn,
   };
   VHPI_CHECK(vhpi_register_cb(&cb, 0));
}

////////////////////////////////////////////////////////////////////////////
// tap1

static seen_t t1_s = { "s" }, t1_s_also = { "s (second tap)" };
static seen_t t1_s_late = { "s (attached at 3.5 ns)" }, t1_r = { "r" };
static seen_t t1_q = { "q" };
static void *t1_tap_s, *t1_tap_s_also, *t1_tap_r;

static void tap1_swap(const vhpiCbDataT *cb_data)
{
   // The first of two taps on s goes, the second stays; one comes; r is
   // left with none
   fail_unless(nvc_vhpi_untap(t1_tap_s) == 0);
   fail_unless(nvc_vhpi_untap(t1_tap_r) == 0);

   vhpiHandleT root = VHPI_CHECK(vhpi_handle(vhpiRootInst, NULL));
   vhpiHandleT s = VHPI_CHECK(vhpi_handle_by_name("s", root));
   fail_if(nvc_vhpi_tap_signal(s, record, &t1_s_late) == NULL);
}

static void tap1_end(const vhpiCbDataT *cb_data)
{
   // s: 0 when attached, 1 at 1 ns, 2 at 2 ns, the same 2 at 3 ns is no
   // delivery; untapped at 3.5 ns
   static const int s_ns[] = { 0, 1, 2 };
   static const int64_t s_values[] = { 0, 1, 2 };
   check_count(&t1_s, 3, 4);
   check_ints(&t1_s, 0, 3, s_ns, s_values);

   // The second tap on s hears the same, and goes on: 7 at 4 ns, 8 and
   // then 9 in one delta at 5 ns
   static const int all_ns[] = { 0, 1, 2, 4, 5, 5 };
   static const int64_t all_values[] = { 0, 1, 2, 7, 8, 9 };
   check_count(&t1_s_also, 6, 4);
   check_ints(&t1_s_also, 0, 6, all_ns, all_values);

   // A tap that comes at 3.5 ns hears the value then, and the rest
   check_count(&t1_s_late, 4, 4);
   fail_unless(t1_s_late.when[0] == 3500000 && t1_s_late.ival[0] == 2);
   check_ints(&t1_s_late, 1, 3, all_ns + 3, all_values + 3);

   // r: 0.0, 0.5 at 1 ns, 1.25 at 3 ns; its tap has gone when it is 2.0
   static const int r_ns[] = { 0, 1, 3 };
   static const double r_values[] = { 0.0, 0.5, 1.25 };
   check_count(&t1_r, 3, 8);
   check_reals(&t1_r, 0, 3, r_ns, r_values);

   // q is assigned with "<=": a tap hears any event on its signal
   static const int q_ns[] = { 0, 1 };
   static const int64_t q_values[] = { 0, 1 };
   check_count(&t1_q, 2, 4);
   check_ints(&t1_q, 0, 2, q_ns, q_values);

   vhpi_printf("PASSED taps hear the events on a signal");
}

static void tap1_start(const vhpiCbDataT *cb_data)
{
   vhpiHandleT root = VHPI_CHECK(vhpi_handle(vhpiRootInst, NULL));
   vhpiHandleT s = VHPI_CHECK(vhpi_handle_by_name("s", root));
   vhpiHandleT r = VHPI_CHECK(vhpi_handle_by_name("r", root));
   vhpiHandleT q = VHPI_CHECK(vhpi_handle_by_name("q", root));

   fail_if((t1_tap_s = nvc_vhpi_tap_signal(s, record, &t1_s)) == NULL);
   fail_if((t1_tap_s_also = nvc_vhpi_tap_signal(s, record, &t1_s_also))
           == NULL);
   fail_if((t1_tap_r = nvc_vhpi_tap_signal(r, record, &t1_r)) == NULL);
   fail_if(nvc_vhpi_tap_signal(q, record, &t1_q) == NULL);

   // Nothing to tap
   fail_unless(nvc_vhpi_tap_signal(NULL, record, &t1_s) == NULL);
   fail_unless(nvc_vhpi_tap_signal(root, record, &t1_s) == NULL);
   fail_unless(nvc_vhpi_tap_signal(s, NULL, &t1_s) == NULL);
   fail_unless(nvc_vhpi_untap(NULL) == 1);

   // No net of the net solver's
   fail_unless(nvc_vhpi_tap_net(s, -1, NULL, NULL, record, &t1_s) == NULL);
   fail_unless(nvc_vhpi_tap_net(NULL, -1, (const vhpiCharT *)"nowhere",
                                (const vhpiCharT *)"p", record, &t1_s)
               == NULL);

   after(3500000, tap1_swap);
   at_end(tap1_end);
}

void tap1_startup(void)
{
   at_start(tap1_start);
}

////////////////////////////////////////////////////////////////////////////
// tap2

static seen_t t2_other_v = { "e0.pin'other.v" };
static seen_t t2_other_a = { "e0.pin'other.a" };
static seen_t t2_driver_v = { "e0.pin'driver.v" };
static seen_t t2_late = { "e1.pin'other.v (attached at 1.5 ns)" };
static void *t2_tap_other_a;

static void *tap2_implicit(const char *inst, int which, const char *field,
                           seen_t *seen)
{
   return nvc_vhpi_tap_implicit((const vhpiCharT *)inst,
                                (const vhpiCharT *)"pin", which,
                                (const vhpiCharT *)field, record, seen);
}

static void tap2_swap(const vhpiCbDataT *cb_data)
{
   fail_unless(nvc_vhpi_untap(t2_tap_other_a) == 0);
   fail_if(tap2_implicit("resolved_tap2.dut.e1", 1, "v", &t2_late) == NULL);
}

static void tap2_end(const vhpiCbDataT *cb_data)
{
   // End 0 says 100 + n and 1.0 + n/4 at n ns, end 1 says 200 + n and
   // 2.0 + n/4; each hears the other.  The first call is the value when
   // the tap is attached, before anything is said
   static const int ns[] = { 0, 1, 2, 3 };
   static const int64_t said[] = { 100, 101, 102, 103 };
   static const int64_t heard[] = { 200, 201, 202, 203 };
   static const double heard_a[] = { 2.0, 2.25 };

   check_count(&t2_driver_v, 5, 4);
   check_ints(&t2_driver_v, 1, 4, ns, said);

   check_count(&t2_other_v, 5, 4);
   check_ints(&t2_other_v, 1, 4, ns, heard);

   // Untapped at 1.5 ns
   check_count(&t2_other_a, 3, 8);
   check_reals(&t2_other_a, 1, 2, ns, heard_a);

   // Attached at 1.5 ns: what end 1 hears then, and after
   check_count(&t2_late, 3, 4);
   fail_unless(t2_late.when[0] == 1500000 && t2_late.ival[0] == 101);
   check_ints(&t2_late, 1, 2, ns + 2, said + 2);

   vhpi_printf("PASSED taps hear what generated resolvers deliver");
}

static void tap2_start(const vhpiCbDataT *cb_data)
{
   const char *e0 = "resolved_tap2.dut.e0";

   fail_if(tap2_implicit(e0, 1, "v", &t2_other_v) == NULL);
   fail_if((t2_tap_other_a = tap2_implicit(e0, 1, "a", &t2_other_a))
           == NULL);
   fail_if(tap2_implicit(e0, 0, "v", &t2_driver_v) == NULL);

   // No such field, port, instance or kind; a record has no scalar signal
   fail_unless(tap2_implicit(e0, 1, "nofield", &t2_other_v) == NULL);
   fail_unless(tap2_implicit(e0, 1, NULL, &t2_other_v) == NULL);
   fail_unless(tap2_implicit(e0, 3, "v", &t2_other_v) == NULL);
   fail_unless(tap2_implicit("resolved_tap2.dut.e9", 1, "v", &t2_other_v)
               == NULL);
   fail_unless(nvc_vhpi_tap_implicit((const vhpiCharT *)e0,
                                     (const vhpiCharT *)"heard", 1,
                                     (const vhpiCharT *)"v", record,
                                     &t2_other_v) == NULL);

   after(1500000, tap2_swap);
   at_end(tap2_end);
}

void tap2_startup(void)
{
   at_start(tap2_start);
}

////////////////////////////////////////////////////////////////////////////
// tap3

static seen_t t3_mid = { "net of mid" }, t3_dst = { "net of dst" };
static seen_t t3_port = { "net of t2.b" }, t3_view = { "t2.a'other VALUE" };
static seen_t t3_late = { "net of mid (attached at 2.5 ns)" };
static void *t3_tap_mid;

static void tap3_swap(const vhpiCbDataT *cb_data)
{
   fail_unless(nvc_vhpi_untap(t3_tap_mid) == 0);

   vhpiHandleT root = VHPI_CHECK(vhpi_handle(vhpiRootInst, NULL));
   vhpiHandleT mid = VHPI_CHECK(vhpi_handle_by_name("mid", root));
   fail_if(nvc_vhpi_tap_net(mid, -1, NULL, NULL, record, &t3_late) == NULL);
}

// A net's value is { std_ulogic position, l3ds value, strength, flags }
static void check_net(const seen_t *s, int first, int n, const int *ns,
                      const char *std)
{
   static const char std_ulogic[] = "UX01ZWLH-";

   for (int i = 0; i < n; i++) {
      const int at = first + i;
      const uint8_t pos = s->raw[at][0];
      const char got = pos < 9 ? std_ulogic[pos] : '?';
      if (s->when[at] != ns[i] * NS || got != std[i])
         vhpi_assert(vhpiFailure, "%s call %d: '%c' at %d fs, expected "
                     "'%c' at %d ns", s->name, at, got, (int)s->when[at],
                     std[i], ns[i]);

      // A driven 0 or 1 is strong and known, Z has no strength
      const uint8_t *b = s->raw[at];
      if (got == 'Z') {
         fail_unless(b[2] == 0);
      }
      else {
         fail_unless(b[1] == (got == '1' ? 255 : 0));
         fail_unless(b[2] == 8 && b[3] == 0);
      }
   }
}

static void tap3_end(const vhpiCbDataT *cb_data)
{
   // src is 0, then 1 at 1 ns, Z at 2 ns and 0 at 3 ns, and two switches
   // pass it to mid and to dst.  The first call is the net before src
   // drives it
   static const int ns[] = { 0, 1, 2, 3 };

   check_count(&t3_dst, 5, 4);
   check_net(&t3_dst, 1, 4, ns, "01Z0");

   // By a port that is one of its ends: the same net
   check_count(&t3_port, 5, 4);
   check_net(&t3_port, 1, 4, ns, "01Z0");

   // Untapped at 2.5 ns
   check_count(&t3_mid, 4, 4);
   check_net(&t3_mid, 1, 3, ns, "01Z");

   // Attached at 2.5 ns: Z then, 0 at 3 ns
   check_count(&t3_late, 2, 4);
   fail_unless(t3_late.when[0] == 2500000);
   check_net(&t3_late, 1, 1, ns + 3, "0");

   // The 'other of the a end of t2: the solver passes values through the
   // switches itself and does not keep up the implicit signals of their
   // ends (STD_MX_EXTENSIONS.md, Switches).  The tap hears the value at
   // the start and nothing after
   check_count(&t3_view, 1, 4);
   fail_unless(t3_view.ival[0] == 0);

   vhpi_printf("PASSED taps hear the nets of the net solver");
}

static void tap3_start(const vhpiCbDataT *cb_data)
{
   vhpiHandleT root = VHPI_CHECK(vhpi_handle(vhpiRootInst, NULL));
   vhpiHandleT mid = VHPI_CHECK(vhpi_handle_by_name("mid", root));
   vhpiHandleT dst = VHPI_CHECK(vhpi_handle_by_name("dst", root));
   vhpiHandleT lone = VHPI_CHECK(vhpi_handle_by_name("lone", root));

   t3_tap_mid = nvc_vhpi_tap_net(mid, -1, NULL, NULL, record, &t3_mid);
   fail_if(t3_tap_mid == NULL);
   fail_if(nvc_vhpi_tap_net(dst, -1, NULL, NULL, record, &t3_dst) == NULL);
   fail_if(nvc_vhpi_tap_net(NULL, -1, (const vhpiCharT *)"tap3.t2",
                            (const vhpiCharT *)"b", record, &t3_port)
           == NULL);
   fail_if(nvc_vhpi_tap_implicit((const vhpiCharT *)"tap3.t2",
                                 (const vhpiCharT *)"a", 1,
                                 (const vhpiCharT *)"VALUE", record,
                                 &t3_view) == NULL);

   // A signal that is on no net of switches
   fail_unless(nvc_vhpi_tap_net(lone, -1, NULL, NULL, record, &t3_mid)
               == NULL);

   after(2500000, tap3_swap);
   at_end(tap3_end);
}

void tap3_startup(void)
{
   at_start(tap3_start);
}
