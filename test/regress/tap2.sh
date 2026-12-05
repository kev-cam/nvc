set -xe

pwd
which nvc

# Net taps (rt/model.h, nvc_vhpi_tap_*): a plugin listens, as a receive-only
# end of a net, to what the receivers of the net are given.  The tap is one
# more receiver, called in line at the event, costs a signal without one
# nothing, and comes and goes during the run.  tap1 has a plain signal;
# here are the two ways a net is resolved:
#
# tap2: by resolver code that the sv2vhdl plugin generates.  Two ends on a
# wire of a record type with an integer and a real field, each hearing the
# other; the plugin taps the 'other and the 'driver of an end, by field.
#
# tap3: by the kernel's net solver.  Two switches in series; the plugin
# taps the nets as a whole, by their signal and by a port that is an end of
# one, and the 'other of an end of a switch, which the solver does not
# keep up: only its value at the start.
#
# What is checked is in test/vhpi/tap1.c.

plugin=$NVC_IMP_LIB/sv2vhdl/libresolver.so
if [ ! -f "$plugin" ]; then
  echo "resolver plugin not built: nothing to test"
  exit 0
fi

taps=$(ls $NVC_IMP_LIB/vhpi_test.so* | head -1)

# What the plugin and its generator read from the environment is set here,
# not inherited
unset SV2VHDL_QUIET SV2VHDL_KERNEL_NETS SV2VHDL_KERNEL_EXCLUDE
unset SV2VHDL_KERNEL_DEBUG SV2VHDL_NO_FLATTEN SV2VHDL_FORWARD_GENERICS
unset NVC_RCMODE NVC_RESOLVER_DIR NVC_WORK NVC_PORT_NETS_CHECK
unset NVC_NO_STITCH NVC_STITCH_DEBUG

export PYTHONPATH=$TESTDIR/../lib/sv2vhdl

cat > test.vhd <<'VHDL'
package tap2_pkg is
  type wire_t is record
    v : integer;
    a : real;
  end record;
  type wire_vector is array (natural range <>) of wire_t;

  attribute resolution : string;
  attribute resolution_pkg : string;
  attribute resolution_func : string;
  attribute resolution_vector : string;
  attribute resolution of wire_t : type is "sum";
  attribute resolution_pkg of wire_t : type is "work.tap2_pkg";
  attribute resolution_func of wire_t : type is "wire_hear";
  attribute resolution_vector of wire_t : type is "wire_vector";

  function wire_hear (i : natural; d : wire_vector) return wire_t;
end package;

package body tap2_pkg is
  function wire_hear (i : natural; d : wire_vector) return wire_t is
    variable s : integer := 0;
    variable x : real := 0.0;
  begin
    for j in d'range loop
      if j /= i then
        s := s + d(j).v;
        x := x + d(j).a;
      end if;
    end loop;
    return (v => s, a => x);
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use work.tap2_pkg.all;

entity tap2_end is
  generic (k : integer);
  port (pin : inout std_logic;
        heard : out integer := -1);
end entity;

architecture a of tap2_end is
begin
  say: process
    variable w : wire_t;
  begin
    for n in 0 to 3 loop
      w.v := 100 * k + n;
      w.a := real(k) + 0.25 * real(n);
      pin'driver := w;
      wait for 1 ns;
    end loop;
    wait;
  end process;

  hear: process (pin'other)
    variable w : wire_t;
  begin
    w := pin'other;
    heard <= w.v;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity tap2 is
end entity;

architecture test of tap2 is
  signal w : std_logic;
  signal h0, h1 : integer;
begin
  e0: entity work.tap2_end generic map (k => 1)
    port map (pin => w, heard => h0);
  e1: entity work.tap2_end generic map (k => 2)
    port map (pin => w, heard => h1);

  check: process
  begin
    wait for 3500 ps;
    assert h0 = 203 and h1 = 103
      report "the ends do not hear each other" severity failure;
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity tap3 is
end entity;

architecture test of tap3 is
  signal src, mid, dst, lone : std_logic;
begin
  t1: entity sv2vhdl.sv_tran port map (a => src, b => mid);
  t2: entity sv2vhdl.sv_tran port map (a => mid, b => dst);

  lone <= '1';

  stim: process
  begin
    src <= '0';
    wait for 1 ns;
    src <= '1';
    wait for 1 ns;
    src <= 'Z';
    wait for 1 ns;
    src <= '0';
    wait for 1 ns;
    assert dst = '0' and mid = '0'
      report "the switches do not pass src" severity failure;
    wait;
  end process;
end architecture;
VHDL

nvc --std=2040 -a test.vhd

# tap2: a 1 fs run in which the plugin writes the resolver, then the design
# with its resolver and the taps
rm -rf gen
mkdir gen
nvc --std=2040 -e tap2
NVC_RESOLVER_DIR=$PWD/gen NVC_RCMODE=none SV2VHDL_FORWARD_GENERICS=1 \
  nvc --std=2040 -r --stop-time=1fs --load=$plugin tap2 >pre.txt 2>&1 \
  || { cat pre.txt; exit 1; }
[ $(grep -c -- "--- Net: " pre.txt) = 1 ]
nvc --std=2040 -a $(ls gen/*.vhd | grep -v _wrapper.vhd) gen/*_wrapper.vhd
nvc --std=2040 -e resolved_tap2
TEST_NAME=tap2 nvc --std=2040 -r --load=$taps resolved_tap2 2>&1 \
  | tee log2.txt
grep -q "PASSED taps hear what generated resolvers deliver" log2.txt

# tap3: the plugin hands both nets to the kernel's solver for the run
nvc --std=2040 -e tap3
TEST_NAME=tap3 nvc --std=2040 -r --stop-time=10ns --load=$plugin,$taps \
  tap3 >log3.txt 2>&1 || { cat log3.txt; exit 1; }
grep "kernel solver took\|PASSED" log3.txt
grep -q "PASSED taps hear the nets of the net solver" log3.txt
