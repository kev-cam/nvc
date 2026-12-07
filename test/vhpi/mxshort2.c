#include "vhpi_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Shorts are of --std=2040: in another standard a plugin that asks for
// one is answered 0, at the start of simulation and while it runs
// (nvc_vhpi_stitch_short)

extern int nvc_vhpi_stitch_short(const vhpiCharT *path_a,
                                 const vhpiCharT *path_b, int on);

static void at_1ns(const vhpiCbDataT *cb_data)
{
   fail_unless(nvc_vhpi_stitch_short((const vhpiCharT *)":mxshort2:a",
                                     (const vhpiCharT *)":mxshort2:b", 1) == 0);
   fail_unless(nvc_vhpi_stitch_short((const vhpiCharT *)":mxshort2:a",
                                     (const vhpiCharT *)":mxshort2:b", 0) == 0);
}

static void start_of_sim(const vhpiCbDataT *cb_data)
{
   fail_unless(nvc_vhpi_stitch_short((const vhpiCharT *)":mxshort2:a",
                                     (const vhpiCharT *)":mxshort2:b", 1) == 0);

   vhpiTimeT time_1ns = {
      .low = 1000000
   };

   vhpiCbDataT cb = {
      .reason = vhpiCbAfterDelay,
      .cb_rtn = at_1ns,
      .time   = &time_1ns
   };
   vhpi_register_cb(&cb, 0);
   check_error();
}

void mxshort2_startup(void)
{
   vhpiCbDataT cb_data = {
      .reason = vhpiCbStartOfSimulation,
      .cb_rtn = start_of_sim,
   };
   vhpi_register_cb(&cb_data, 0);
   check_error();
}
