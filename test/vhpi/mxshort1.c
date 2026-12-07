#include "vhpi_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// A short between two wires, put in and taken out by a plugin
// (nvc_vhpi_stitch_short, src/vhpi/vhpi-model.c): before the first cycle,
// where what is asked for has to wait, and while the simulation runs

extern int nvc_vhpi_stitch_short(const vhpiCharT *path_a,
                                 const vhpiCharT *path_b, int on);

static int stitch(const char *a, const char *b, int on)
{
   const int r = nvc_vhpi_stitch_short((const vhpiCharT *)a,
                                       (const vhpiCharT *)b, on);
   vhpi_printf("short %s %s %d: %d", a, b, on, r);
   return r;
}

static void at_4ns(const vhpiCbDataT *cb_data)
{
   // The second of the two between e and f, and then there is none
   fail_unless(stitch(":mxshort1:e", ":mxshort1:f", 0) == 1);
   fail_unless(stitch(":mxshort1:e", ":mxshort1:f", 0) == 0);
}

static void at_2ns(const vhpiCbDataT *cb_data)
{
   // Between wires that there are the answer is whole
   fail_unless(stitch(":mxshort1:a", ":mxshort1:b", 0) == 1);
   fail_unless(stitch(":mxshort1:a", ":mxshort1:b", 0) == 0);
   fail_unless(stitch(":mxshort1:e", ":mxshort1:f", 0) == 1);

   // A wire with itself: nothing to join, and no short to take out
   fail_unless(stitch(":mxshort1:a", ":mxshort1:a", 1) == 1);
   fail_unless(stitch(":mxshort1:a", ":mxshort1:a", 0) == 0);

   // c and d are no wires yet.  This callback is inside a cycle, where
   // none can be made: the request waits for the next one (and anything
   // asked after it would wait behind it)
   fail_unless(stitch(":MXSHORT1:C", ".mxshort1.d", 1) == 1);

   vhpiTimeT time_2ns = {
      .low = 2000000
   };

   vhpiCbDataT cb = {
      .reason = vhpiCbAfterDelay,
      .cb_rtn = at_4ns,
      .time   = &time_2ns
   };
   vhpi_register_cb(&cb, 0);
   check_error();
}

static void start_of_sim(const vhpiCbDataT *cb_data)
{
   // Nothing waits yet: that there is no short to take out of two signals
   // that are no wires is known at once
   fail_unless(stitch(":mxshort1:c", ":mxshort1:d", 0) == 0);

   // No net by that name; and a signal that is no logic
   fail_unless(stitch(":mxshort1:a", ":mxshort1:nosuch", 1) == 0);
   fail_unless(stitch(":mxshort1:a", ":mxshort1:i", 1) == 0);
   fail_unless(stitch(":mxshort1:a", NULL, 1) == 0);

   // Before the first cycle no wire is made (another plugin may yet
   // register the net of the same signal): the request waits, and the
   // answer says that both names are nets
   fail_unless(stitch(":mxshort1:a", ":mxshort1:b", 1) == 1);

   // What comes after it waits behind it: taken out, and put in again
   fail_unless(stitch(":mxshort1:a", ":mxshort1:b", 0) == 1);
   fail_unless(stitch(":mxshort1:b", ":mxshort1:a", 1) == 1);

   // Two between the same two wires
   fail_unless(stitch(":mxshort1:e", ":mxshort1:f", 1) == 1);
   fail_unless(stitch(":mxshort1:e", ":mxshort1:f", 1) == 1);

   vhpiTimeT time_2ns = {
      .low = 2000000
   };

   vhpiCbDataT cb = {
      .reason = vhpiCbAfterDelay,
      .cb_rtn = at_2ns,
      .time   = &time_2ns
   };
   vhpi_register_cb(&cb, 0);
   check_error();
}

void mxshort1_startup(void)
{
   vhpiCbDataT cb_data = {
      .reason = vhpiCbStartOfSimulation,
      .cb_rtn = start_of_sim,
   };
   vhpi_register_cb(&cb_data, 0);
   check_error();
}
