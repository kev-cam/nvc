set -xe

pwd
which nvc

# Regression for the sv2vhdl resolver plugin: the net of a pin is the signal
# that its port map's actual stands for, where that signal is declared.
#
# The plugin groups the pins of a design into nets by the signal each pin's
# port map names.  nvc gave it the spelling of the actual only, and the
# plugin took every name for a signal of the architecture around the
# instance.  A signal declared in a generate or a block statement then
# became ONE net for all the iterations and all the blocks that declare one
# of that name, and one with a signal of the architecture of the same name:
# pins that share no wire were silently wired together.  And a pin on an
# alias, or on a block statement's port, was on the net of its signal only
# if the two happened to have the same name.  nvc_vhpi_get_port_map_nets
# now names the net of each port: the signal, by the region that declares
# it, an alias and a block's port followed to what they stand for.
#
# The pins that an architecture's port maps leave open were one net too,
# called "open"; each is a net of its own.  And a conversion on a formal of
# an instance with such a pin took nvc down.
#
# Two designs.  resolver1: wires of two ends each, resolved by their type
# ("sum": each end hears the other), declared in the architecture, in for-,
# if- and case-generates, in nested generates, in block statements, below
# an instance and below the instances of a generate, most of them under the
# name of a wire of the architecture; some reached through a block's port
# or an alias, of the signal's name and of another; end k says 100 + k and
# must hear its partner alone, and an end left open must hear nothing.
# resolver1_tran: two switches in series per chain, the wire between them
# declared in different regions or reached through a block's port; these
# nets go to the kernel's net solver.

plugin=$NVC_IMP_LIB/sv2vhdl/libresolver.so
if [ ! -f "$plugin" ]; then
  echo "resolver plugin not built: nothing to test"
  exit 0
fi

# What the plugin and its generator read from the environment is set here,
# not inherited
unset SV2VHDL_QUIET SV2VHDL_KERNEL_NETS SV2VHDL_KERNEL_EXCLUDE
unset SV2VHDL_KERNEL_DEBUG SV2VHDL_NO_FLATTEN SV2VHDL_FORWARD_GENERICS
unset NVC_RCMODE NVC_RESOLVER_DIR NVC_WORK NVC_PORT_NETS_CHECK
unset NVC_NO_STITCH NVC_STITCH_DEBUG

export PYTHONPATH=$TESTDIR/../lib/sv2vhdl

cat > test.vhd <<'EOF'
package resolver1_pkg is
  type wire_t is record
    v : integer;
  end record;
  type wire_vector is array (natural range <>) of wire_t;
  type int_vec is array (natural range <>) of integer;
  type real_vec is array (natural range <>) of real;

  attribute resolution : string;
  attribute resolution_pkg : string;
  attribute resolution_func : string;
  attribute resolution_vector : string;
  attribute resolution of wire_t : type is "sum";
  attribute resolution_pkg of wire_t : type is "work.resolver1_pkg";
  attribute resolution_func of wire_t : type is "wire_hear";
  attribute resolution_vector of wire_t : type is "wire_vector";

  function wire_hear (i : natural; d : wire_vector) return wire_t;
end package;

package body resolver1_pkg is
  function wire_hear (i : natural; d : wire_vector) return wire_t is
    variable s : integer := 0;
  begin
    for j in d'range loop
      if j /= i then
        s := s + d(j).v;
      end if;
    end loop;
    return (v => s);
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver1_pkg.all;

entity resolver1_end is
  generic (k : integer);
  port (pin : inout std_logic;
        heard : out integer := -1);
end entity;

architecture a of resolver1_end is
begin
  say: process
    variable w : wire_t;
  begin
    w.v := 100 + k;
    pin'driver := w;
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
use work.resolver1_pkg.all;

-- A generate's wire below an instance
entity resolver1_sub is
  generic (base : integer);
  port (h : out int_vec(0 to 3) := (others => -1));
end entity;

architecture a of resolver1_sub is
begin
  g: for i in 0 to 1 generate
    signal w : std_logic;
  begin
    a: entity work.resolver1_end generic map (k => base + 2 * i)
      port map (pin => w, heard => h(2 * i));
    b: entity work.resolver1_end generic map (k => base + 2 * i + 1)
      port map (pin => w, heard => h(2 * i + 1));
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver1_pkg.all;

entity resolver1 is
  generic (pick : integer := 1);
end entity;

architecture test of resolver1 is
  constant N : integer := 50;         -- Ends in pairs: 2k and 2k + 1
  signal h : int_vec(0 to N + 1) := (others => -1);
  signal hr : real_vec(0 to 1) := (others => -1.0);
  signal w, s, sb, wa, wd, wc : std_logic;
begin
  -- The architecture's own wire, whose name most regions below use again
  t0: entity work.resolver1_end generic map (k => 0)
    port map (pin => w, heard => h(0));
  t1: entity work.resolver1_end generic map (k => 1)
    port map (pin => w, heard => h(1));

  -- One wire per iteration of a for-generate
  g: for i in 0 to 1 generate
    signal w : std_logic;
  begin
    a: entity work.resolver1_end generic map (k => 2 + 2 * i)
      port map (pin => w, heard => h(2 + 2 * i));
    b: entity work.resolver1_end generic map (k => 3 + 2 * i)
      port map (pin => w, heard => h(3 + 2 * i));
  end generate;

  -- The wire of the outer generate, its ends in the inner one
  go: for i in 0 to 1 generate
    signal w : std_logic;
  begin
    gi: for j in 0 to 1 generate
      e: entity work.resolver1_end generic map (k => 6 + 2 * i + j)
        port map (pin => w, heard => h(6 + 2 * i + j));
    end generate;
  end generate;

  -- If-generates
  y: if true generate
    signal w : std_logic;
  begin
    a: entity work.resolver1_end generic map (k => 10)
      port map (pin => w, heard => h(10));
    b: entity work.resolver1_end generic map (k => 11)
      port map (pin => w, heard => h(11));
  end generate;

  z: if true generate
    signal w : std_logic;
  begin
    a: entity work.resolver1_end generic map (k => 12)
      port map (pin => w, heard => h(12));
    b: entity work.resolver1_end generic map (k => 13)
      port map (pin => w, heard => h(13));
  end generate;

  -- An alternative of a case-generate
  c: case pick generate
    when one: 1 =>
      signal w : std_logic;
    begin
      a: entity work.resolver1_end generic map (k => 14)
        port map (pin => w, heard => h(14));
      b: entity work.resolver1_end generic map (k => 15)
        port map (pin => w, heard => h(15));
    when others =>
      signal w : std_logic;
    begin
      a: entity work.resolver1_end generic map (k => 14)
        port map (pin => w, heard => h(14));
      b: entity work.resolver1_end generic map (k => 15)
        port map (pin => w, heard => h(15));
  end generate;

  -- Block statements
  b0: block
    signal w : std_logic;
  begin
    a: entity work.resolver1_end generic map (k => 16)
      port map (pin => w, heard => h(16));
    b: entity work.resolver1_end generic map (k => 17)
      port map (pin => w, heard => h(17));
  end block;

  b1: block
    signal w : std_logic;
  begin
    a: entity work.resolver1_end generic map (k => 18)
      port map (pin => w, heard => h(18));
    b: entity work.resolver1_end generic map (k => 19)
      port map (pin => w, heard => h(19));
  end block;

  -- A signal and, in a block statement, the port that is mapped to it and
  -- has its name: one wire
  ps: entity work.resolver1_end generic map (k => 20)
    port map (pin => s, heard => h(20));

  bp: block
    port (s : inout std_logic);
    port map (s => s);
  begin
    b: entity work.resolver1_end generic map (k => 21)
      port map (pin => s, heard => h(21));
  end block;

  -- A signal and, in a generate, an alias of it that has its name: one wire
  pa: entity work.resolver1_end generic map (k => 22)
    port map (pin => wa, heard => h(22));

  ya: if true generate
    alias wa : std_logic is test.wa;
  begin
    b: entity work.resolver1_end generic map (k => 23)
      port map (pin => wa, heard => h(23));
  end generate;

  -- A vector of wires per iteration
  gv: for i in 0 to 1 generate
    signal wv : std_logic_vector(0 to 1);
  begin
    v: for j in 0 to 1 generate
      a: entity work.resolver1_end generic map (k => 24 + 4 * i + 2 * j)
        port map (pin => wv(j), heard => h(24 + 4 * i + 2 * j));
      b: entity work.resolver1_end generic map (k => 25 + 4 * i + 2 * j)
        port map (pin => wv(j), heard => h(25 + 4 * i + 2 * j));
    end generate;
  end generate;

  -- The same below an instance, and below the instances of a generate
  -- (which are elaborated from one copy of the entity)
  u0: entity work.resolver1_sub generic map (base => 32)
    port map (h => h(32 to 35));

  gu: for i in 0 to 1 generate
    u: entity work.resolver1_sub generic map (base => 36 + 4 * i)
      port map (h => h(36 + 4 * i to 39 + 4 * i));
  end generate;

  -- A conversion on the formal of another port of the instance
  c0: entity work.resolver1_end generic map (k => 44)
    port map (pin => wc, real(heard) => hr(0));
  c1: entity work.resolver1_end generic map (k => 45)
    port map (pin => wc, real(heard) => hr(1));
  h(44) <= integer(hr(0));
  h(45) <= integer(hr(1));

  -- A block's port under the name of the architecture's wire, mapped to
  -- another signal: that signal's net
  bw: block
    port (w : inout std_logic);
    port map (w => sb);
  begin
    a: entity work.resolver1_end generic map (k => 46)
      port map (pin => w, heard => h(46));
    b: entity work.resolver1_end generic map (k => 47)
      port map (pin => w, heard => h(47));
  end block;

  -- A signal and an alias of it under another name: one wire
  pd: entity work.resolver1_end generic map (k => 48)
    port map (pin => wd, heard => h(48));

  yd: if true generate
    alias al : std_logic is wd;
  begin
    b: entity work.resolver1_end generic map (k => 49)
      port map (pin => al, heard => h(49));
  end generate;

  -- Two pins left open share no wire: each hears nothing
  o0: entity work.resolver1_end generic map (k => N)
    port map (pin => open, heard => h(N));
  o1: entity work.resolver1_end generic map (k => N + 1)
    port map (pin => open, heard => h(N + 1));

  check: process
    variable want, bad : integer := 0;
  begin
    wait for 1 ns;
    for k in h'range loop
      if k >= N then
        want := integer'low;
      elsif k mod 2 = 0 then
        want := 100 + k + 1;
      else
        want := 100 + k - 1;
      end if;
      if h(k) /= want then
        report "end " & integer'image(k) & " hears " & integer'image(h(k))
          & ", expected " & integer'image(want);
        bad := bad + 1;
      end if;
    end loop;
    assert bad = 0
      report integer'image(bad) & " ends hear something else than their partner"
      severity failure;
    report "PASSED every end hears its partner alone";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver1_tran is end entity;

architecture test of resolver1_tran is
  signal src : std_logic_vector(0 to 9);
  signal dst : std_logic_vector(0 to 8);
  signal mid, mb, mc : std_logic;
begin
  src <= "1011001101";

  -- The architecture's own middle wire
  t1: entity sv2vhdl.sv_tran port map (a => src(0), b => mid);
  t2: entity sv2vhdl.sv_tran port map (a => mid, b => dst(0));

  g: for i in 1 to 2 generate
    signal mid : std_logic;
  begin
    t1: entity sv2vhdl.sv_tran port map (a => src(i), b => mid);
    t2: entity sv2vhdl.sv_tran port map (a => mid, b => dst(i));
  end generate;

  b0: block
    signal mid : std_logic;
  begin
    t1: entity sv2vhdl.sv_tran port map (a => src(3), b => mid);
    t2: entity sv2vhdl.sv_tran port map (a => mid, b => dst(3));
  end block;

  b1: block
    signal mid : std_logic;
  begin
    t1: entity sv2vhdl.sv_tran port map (a => src(4), b => mid);
    t2: entity sv2vhdl.sv_tran port map (a => mid, b => dst(4));
  end block;

  y: if true generate
    signal mid : std_logic_vector(5 to 6);
  begin
    v: for i in 5 to 6 generate
      t1: entity sv2vhdl.sv_tran port map (a => src(i), b => mid(i));
      t2: entity sv2vhdl.sv_tran port map (a => mid(i), b => dst(i));
    end generate;
  end generate;

  -- The middle wire through a block statement's port of its name
  t3: entity sv2vhdl.sv_tran port map (a => src(7), b => mb);

  bq: block
    port (mb : inout std_logic);
    port map (mb => mb);
  begin
    t4: entity sv2vhdl.sv_tran port map (a => mb, b => dst(7));
  end block;

  -- And through one under the name of the architecture's middle wire
  t5: entity sv2vhdl.sv_tran port map (a => src(8), b => mc);

  br: block
    port (mid : inout std_logic);
    port map (mid => mc);
  begin
    t6: entity sv2vhdl.sv_tran port map (a => mid, b => dst(8));
  end block;

  -- A switch with a pin left open
  t7: entity sv2vhdl.sv_tran port map (a => src(9), b => open);

  check: process
  begin
    wait for 1 ns;
    assert dst = "101100110"
      report "the chains are not apart: dst = " & to_string(dst)
      severity failure;
    report "PASSED every chain passes its own value";
    wait;
  end process;
end architecture;
EOF

nvc --std=2040 -a test.vhd

# Type-resolved nets: a 1 fs run in which the plugin writes the resolvers,
# then the design with its resolvers
check_resolved () {
  rm -rf gen
  mkdir gen
  nvc --std=2040 -e resolver1 $1
  NVC_RESOLVER_DIR=$PWD/gen NVC_RCMODE=none SV2VHDL_FORWARD_GENERICS=1 \
    nvc --std=2040 -r --stop-time=1fs --load=$plugin resolver1 >pre.txt 2>&1 \
    || { cat pre.txt; exit 1; }
  # 25 wires, each a net of its own, and a net for each of the two open pins
  grep -- "--- Net: " pre.txt
  [ $(grep -c -- "--- Net: " pre.txt) = 27 ]
  nvc --std=2040 -a $(ls gen/*.vhd | grep -v _wrapper.vhd) gen/*_wrapper.vhd
  nvc --std=2040 -e resolved_resolver1 -r 2>&1 | tee log.txt
  grep -q "PASSED every end hears its partner alone" log.txt
}

check_resolved
grep -q -- "--- Net: .resolver1.g(1).w " pre.txt
grep -q -- "--- Net: .resolver1.go(0).w " pre.txt
grep -q -- "--- Net: .resolver1.one.w " pre.txt
grep -q -- "--- Net: .resolver1.b1.w " pre.txt
grep -q -- "--- Net: .resolver1.gv(1).wv(0) " pre.txt
grep -q -- "--- Net: .resolver1.u0.g(1).w " pre.txt
grep -q -- "--- Net: .resolver1.gu(1).u.g(0).w " pre.txt
grep -q -- "--- Net: .resolver1.o1.pin.open " pre.txt
# Through a block's port or an alias: two ends and the signal itself
grep -q -- "--- Net: .resolver1.s  (3 endpoints)" pre.txt
grep -q -- "--- Net: .resolver1.sb  (3 endpoints)" pre.txt
grep -q -- "--- Net: .resolver1.wa  (3 endpoints)" pre.txt
grep -q -- "--- Net: .resolver1.wd  (3 endpoints)" pre.txt

# The other alternative of the case-generate, which has no label of its own
check_resolved -gpick=2
grep -q -- "--- Net: .resolver1.c.w " pre.txt

# Switch nets: the plugin hands them to the kernel's solver for the run.
# The net of the open pin is no signal, and the kernel declines it.
nvc --std=2040 -e resolver1_tran
nvc --std=2040 -r --stop-time=10ns --load=$plugin resolver1_tran >run.txt 2>&1 \
  || { cat run.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED" run.txt
grep -q "kernel solver took 28 net(s), 1 declined" run.txt
grep -q "kernel declined .resolver1_tran.t7.b.open " run.txt
grep -q "PASSED every chain passes its own value" run.txt
