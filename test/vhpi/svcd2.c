//
//  svcd2 (test/regress/svcd2.sh): the model is stopped from outside during
//  the first time step, as a cocotb-style finish or a Ctrl-C would: the
//  store's control channel must not pause it after that step.
//

#include "vhpi_test.h"

static void end_of_processes(const vhpiCbDataT *cb_data)
{
   vhpi_control(vhpiFinish);
}

static void start_of_sim(const vhpiCbDataT *cb_data)
{
   vhpiCbDataT cb = {
      .reason = vhpiCbEndOfProcesses,
      .cb_rtn = end_of_processes,
   };
   VHPI_CHECK(vhpi_register_cb(&cb, 0));
}

void svcd2_startup(void)
{
   vhpiCbDataT cb = {
      .reason = vhpiCbStartOfSimulation,
      .cb_rtn = start_of_sim,
   };
   VHPI_CHECK(vhpi_register_cb(&cb, 0));
}
