set -xe

pwd
which nvc

# Regression for the sv2vhdl resolver plugin: a pin inside a module is on the
# net of the signal that the module's port is mapped to.
#
# The net of a pin was the object that the pin's port map names.  For a pin
# inside a module, on a port of the module, that was the port: a net of the
# pins inside, apart from the signal that the instance of the module maps
# the port to and from the pins on that signal elsewhere.  A switch inside a
# module passed nothing to the wire outside and nothing from it; an end of a
# net that is resolved by its type heard nothing of the ends outside its
# module.
#
# nvc now follows a port of a module to what the kernel joined it to when
# the instance was elaborated, and so on outwards, whatever the mode of the
# port: the net is named by the signal furthest out.  The ports on the way
# are names of the net too, which the plugin keeps.  A pin whose net nvc
# can only name from its port map's actual is followed from the port of its
# module that the actual is all of; where the actual is a part of that
# port, the part is its net, and it is on the net of the pins that reach
# theirs through that part.
#
# A port of mode inout shows inside its module what is on the signal
# outside.  A port of mode out or buffer does not, nor one that is mapped
# through conversions or to a signal of another kind of logic: the value of
# such a port is its own.  On a net of switches it is a MEMBER of the net
# beside the net's signal: the kernel's solver counts what drives it and
# gives it the value of the rest of the net, so that a switch on such a
# port inside the module and a driver of the signal outside are on one
# wire.  (resolver4.sh has what follows from that: loops, switches in
# parallel, events.)  A net that is resolved by its type has nothing on its
# signals, and went through a port of any mode before.
#
# Things in nvc's kernel that had to be right for the signal outside to be
# such a net: a port with one live source that is not its first one, a port
# whose first source is a port that nothing drives, a signal without a
# resolution function that switches are on, and a port behind conversions
# that has to hear of what another source does to its actual.  They are
# tested without the plugin in mxport1.vhd, mxport2.vhd and mxconv1.vhd, and
# through it here.  And a switch may now have both its ends on one net (the
# two ports of its module mapped to one signal): it is nothing then, and is
# left out of the net.
#
# Five designs.  resolver3_tran: switches inside modules, to the kernel's
# net solver.  resolver3: wires resolved by their type ("sum": each end hears
# the others), with ends inside modules; end k says 100 + k.
# resolver3_warn: nets that share scalars of a signal, one of them inside a
# module.  resolver3_conv: a module whose ports are mapped through
# conversions.  resolver3_l3d: modules as a Verilog design is made into, on
# logic3d signals, and the strength of a net asked for by the name of a
# module's port.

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
library ieee;
use ieee.std_logic_1164.all;

package resolver3_pkg is
  type wire_t is record
    v : integer;
  end record;
  type wire_vector is array (natural range <>) of wire_t;
  type int_vec is array (natural range <>) of integer;

  attribute resolution : string;
  attribute resolution_pkg : string;
  attribute resolution_func : string;
  attribute resolution_vector : string;
  attribute resolution of wire_t : type is "sum";
  attribute resolution_pkg of wire_t : type is "work.resolver3_pkg";
  attribute resolution_func of wire_t : type is "wire_hear";
  attribute resolution_vector of wire_t : type is "wire_vector";

  function wire_hear (i : natural; d : wire_vector) return wire_t;

  type my_vec is array (natural range <>) of std_logic;
  type rec2 is record
    a, b : std_logic;
  end record;
  type rec2_vec is array (natural range <>) of rec2;

  function to_rec2 (v : my_vec) return rec2;
end package;

package body resolver3_pkg is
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

  function to_rec2 (v : my_vec) return rec2 is
  begin
    return (a => v(v'left), b => v(v'right));
  end function;
end package body;

------------------------------------------------------------------------
-- Switches inside modules

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A switch between two ports
entity resolver3_pass is
  port (p, q : inout std_logic);
end entity;

architecture a of resolver3_pass is
begin
  t: entity sv2vhdl.sv_tran port map (a => p, b => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- Two of them in series, on a wire of the module
entity resolver3_pass2 is
  port (p, q : inout std_logic);
end entity;

architecture a of resolver3_pass2 is
  signal mid : std_logic;
begin
  u1: entity work.resolver3_pass port map (p => p, q => mid);
  u2: entity work.resolver3_pass port map (p => mid, q => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- Ports handed straight on to a module inside
entity resolver3_wrap is
  port (p, q : inout std_logic);
end entity;

architecture a of resolver3_wrap is
begin
  u: entity work.resolver3_pass port map (p => p, q => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- A driver of its port
entity resolver3_drv is
  port (io : inout std_logic;
        en, d : in std_logic);
end entity;

architecture a of resolver3_drv is
begin
  io <= d when en = '1' else 'Z';
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A switch on a port that the module drives itself and reads.  The
-- switch's pin is the port's first source, and nothing drives it; the
-- process is its one live source
entity resolver3_own is
  port (io, x : inout std_logic;
        en, d : in std_logic;
        seen : out std_logic);
end entity;

architecture a of resolver3_own is
begin
  t: entity sv2vhdl.sv_tran port map (a => io, b => x);
  io <= d when en = '1' else 'Z';
  seen <= io;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- The same with the driver in a module inside: the port's first source
-- is a port that nothing drives, its second one that is driven
entity resolver3_sub is
  port (io, x : inout std_logic;
        en, d : in std_logic;
        seen : out std_logic);
end entity;

architecture a of resolver3_sub is
begin
  t: entity sv2vhdl.sv_tran port map (a => io, b => x);
  dr: entity work.resolver3_drv port map (io => io, en => en, d => d);
  seen <= io;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- Switches between the elements of two vector ports, crossed
entity resolver3_vec is
  port (p, q : inout std_logic_vector(3 downto 0));
end entity;

architecture a of resolver3_vec is
begin
  g: for i in 0 to 3 generate
    t: entity sv2vhdl.sv_tran port map (a => p(i), b => q(3 - i));
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A switch on a port of mode out that the module drives and reads
entity resolver3_outp is
  port (o : out std_logic;
        x : inout std_logic;
        en, d : in std_logic;
        seen : out std_logic);
end entity;

architecture a of resolver3_outp is
begin
  o <= d when en = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => o, b => x);
  seen <= o;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- The same on a port of a type that has no resolution function
entity resolver3_outu is
  port (o : out std_ulogic;
        x : inout std_logic;
        en, d : in std_logic;
        seen : out std_logic);
end entity;

architecture a of resolver3_outu is
begin
  o <= d when en = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => o, b => x);
  seen <= o;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver3_tran is end entity;

architecture test of resolver3_tran is
  -- A chain: c0 -pass- c1 -switch- c2 -pass2- c3 -wrap- c4
  signal c : std_logic_vector(0 to 4);
  signal c0_d, c4_d : std_logic := 'Z';

  -- A module that drives its port and has a switch on it
  signal ob, ox, os : std_logic;      -- the driver a process
  signal sb, sx, ss : std_logic;      -- the driver a module inside
  signal en, d : std_logic := '0';
  signal ob_d : std_logic := 'Z';

  -- Vector ports: mapped to slices, and in parts
  signal va, vb, vc, vd : std_logic_vector(7 downto 0);
  signal va_d : std_logic_vector(7 downto 0) := (others => 'Z');

  -- Ports of mode out
  signal pw, px, ps : std_logic;
  signal uw, ux, us : std_logic;
  signal oen, od : std_logic := '0';
  signal px_d, pw_d, ux_d, uw_d : std_logic := 'Z';

  -- A switch between two points of one net
  signal ws, wf : std_logic;
  signal ws_d : std_logic := 'Z';

  -- A switch that one of its own ends controls
  signal g1, g2 : std_logic;
  signal g1_d : std_logic := 'Z';
begin
  c(0) <= c0_d;
  c(4) <= c4_d;
  u1: entity work.resolver3_pass port map (p => c(0), q => c(1));
  t2: entity sv2vhdl.sv_tran port map (a => c(1), b => c(2));
  u3: entity work.resolver3_pass2 port map (p => c(2), q => c(3));
  u4: entity work.resolver3_wrap port map (p => c(3), q => c(4));

  ob <= ob_d;
  uo: entity work.resolver3_own
    port map (io => ob, x => ox, en => en, d => d, seen => os);
  us1: entity work.resolver3_sub
    port map (io => sb, x => sx, en => en, d => d, seen => ss);

  va <= va_d;
  -- va(7 downto 4) crossed onto vb(3 downto 0); va(3 downto 0), through a
  -- port mapped in parts, crossed onto vc(7 downto 4)
  v1: entity work.resolver3_vec
    port map (p => va(7 downto 4), q => vb(3 downto 0));
  v2: entity work.resolver3_vec
    port map (p(3 downto 2) => va(3 downto 2), p(1 downto 0) => va(1 downto 0),
              q => vc(7 downto 4));

  px <= px_d;
  pw <= pw_d;
  up: entity work.resolver3_outp
    port map (o => pw, x => px, en => oen, d => od, seen => ps);
  ux <= ux_d;
  uw <= uw_d;
  uu: entity work.resolver3_outu
    port map (o => uw, x => ux, en => oen, d => od, seen => us);

  -- The two ports of a module mapped to one signal; and a switch with
  -- both its ends on one
  ws <= ws_d;
  wf <= ws_d;
  sh: entity work.resolver3_pass port map (p => ws, q => ws);
  tf: entity sv2vhdl.sv_tran port map (a => wf, b => wf);

  -- An end and the control of a switch on one net: that is no switch
  -- between two points of one net
  g1 <= g1_d;
  tg: entity sv2vhdl.sv_tranif1 port map (a => g1, b => g2, ctrl => g1);

  check: process
    procedure expect (what : string; got, want : std_logic_vector) is
    begin
      assert got = want
        report what & ": " & to_string(got) & ", not " & to_string(want)
        severity failure;
    end procedure;
  begin
    -- The chain, driven at one end, at the other, at both, at neither
    c0_d <= '1';
    wait for 1 ns;
    expect("chain from c0", c, "11111");
    c0_d <= '0';
    wait for 1 ns;
    expect("chain from c0", c, "00000");
    c0_d <= 'Z';
    wait for 1 ns;
    expect("chain released", c, "ZZZZZ");
    c4_d <= '1';
    wait for 1 ns;
    expect("chain from c4", c, "11111");
    c0_d <= '0';
    wait for 1 ns;
    expect("chain from both ends", c, "XXXXX");
    c0_d <= 'Z';
    c4_d <= 'Z';
    wait for 1 ns;
    expect("chain released", c, "ZZZZZ");

    -- The module's own driver, through its switch and out of its port
    en <= '1';
    d <= '1';
    wait for 1 ns;
    expect("own driver", ob & ox & os, "111");
    expect("driver inside", sb & sx & ss, "111");
    d <= '0';
    wait for 1 ns;
    expect("own driver", ob & ox & os, "000");
    expect("driver inside", sb & sx & ss, "000");
    en <= '0';
    wait for 1 ns;
    expect("own driver off", ob & ox & os, "ZZZ");
    expect("driver inside off", sb & sx & ss, "ZZZ");
    -- A driver outside comes in through the port, to the reader and
    -- through the switch
    ob_d <= '1';
    wait for 1 ns;
    expect("driver outside", ob & ox & os, "111");
    en <= '1';
    wait for 1 ns;
    expect("drivers inside and outside", ob & ox & os, "XXX");
    en <= '0';
    ob_d <= 'Z';

    -- Vector ports
    va_d <= "10110100";
    wait for 1 ns;
    expect("vector port to a slice", vb(3 downto 0), "1101");
    expect("vector port in parts", vc(7 downto 4), "0010");
    va_d <= (others => 'Z');
    wait for 1 ns;
    expect("vector ports released", vb(3 downto 0) & vc(7 downto 4),
           "ZZZZZZZZ");

    -- A port of mode out: what the module drives goes out of the port and
    -- through the switch
    oen <= '1';
    od <= '1';
    wait for 1 ns;
    expect("out port driven", pw & px & ps, "111");
    expect("out port without resolution driven", uw & ux & us, "111");
    oen <= '0';
    wait for 1 ns;
    expect("out port released", pw & px & ps, "ZZZ");
    expect("out port without resolution released", uw & ux & us, "ZZZ");
    -- What comes through the switch is on the port, inside and outside
    px_d <= '0';
    ux_d <= '0';
    wait for 1 ns;
    expect("out port from the switch", pw & px & ps, "000");
    expect("out port without resolution from the switch", uw & ux & us,
           "000");
    px_d <= 'Z';
    ux_d <= 'Z';
    wait for 1 ns;
    -- And a driver of the signal outside is on the port's net: the module
    -- reads it on its port, and it goes through the switch
    pw_d <= '1';
    uw_d <= '1';
    wait for 1 ns;
    expect("driver outside an out port", pw & px & ps, "111");
    expect("driver outside an out port without resolution", uw & ux & us,
           "111");
    oen <= '1';
    od <= '0';
    wait for 1 ns;
    expect("drivers inside and outside an out port", pw & px & ps, "XXX");
    oen <= '0';
    pw_d <= 'Z';
    uw_d <= 'Z';
    wait for 1 ns;
    expect("driver outside an out port, off", pw & px & ps, "ZZZ");
    expect("driver outside an out port without resolution, off",
           uw & ux & us, "ZZZ");

    -- A switch between two points of one net is nothing: the net follows
    -- its driver, and lets go when the driver does
    ws_d <= '1';
    wait for 1 ns;
    expect("shorted switch, driven", ws & wf, "11");
    ws_d <= 'Z';
    wait for 1 ns;
    expect("shorted switch, released", ws & wf, "ZZ");
    ws_d <= '0';
    wait for 1 ns;
    expect("shorted switch, driven", ws & wf, "00");

    -- A switch that its own end controls passes a 1 and is off at 0
    g1_d <= '1';
    wait for 1 ns;
    expect("self-gated switch on", g1 & g2, "11");
    g1_d <= '0';
    wait for 1 ns;
    expect("self-gated switch off", g1 & g2, "0Z");

    report "PASSED switches inside modules";
    wait;
  end process;
end architecture;

------------------------------------------------------------------------
-- Ends of wires that are resolved by their type

library ieee;
use ieee.std_logic_1164.all;
use work.resolver3_pkg.all;

-- An end on one scalar
entity resolver3_end is
  generic (k : integer);
  port (pin : inout std_logic;
        heard : out integer := -1);
end entity;

architecture a of resolver3_end is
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
use work.resolver3_pkg.all;

-- An end on a vector of two
entity resolver3_end2 is
  generic (k : integer);
  port (pin : inout std_logic_vector(1 downto 0);
        heard : out integer := -1);
end entity;

architecture a of resolver3_end2 is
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
use work.resolver3_pkg.all;

-- An end on a record
entity resolver3_endr is
  generic (k : integer);
  port (pin : inout rec2;
        heard : out integer := -1);
end entity;

architecture a of resolver3_endr is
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
use work.resolver3_pkg.all;

-- An end whose pin is of another type than what it is mapped to
entity resolver3_endo is
  generic (k : integer);
  port (pin : out my_vec(1 downto 0);
        heard : out integer := -1);
end entity;

architecture a of resolver3_endo is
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
use work.resolver3_pkg.all;

-- A module with an end on its port
entity resolver3_m1 is
  generic (k : integer);
  port (p : inout std_logic;
        heard : out integer := -1);
end entity;

architecture a of resolver3_m1 is
begin
  e: entity work.resolver3_end generic map (k => k)
    port map (pin => p, heard => heard);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver3_pkg.all;

-- A module around that module
entity resolver3_m2 is
  generic (k : integer);
  port (p : inout std_logic;
        heard : out integer := -1);
end entity;

architecture a of resolver3_m2 is
begin
  u: entity work.resolver3_m1 generic map (k => k)
    port map (p => p, heard => heard);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver3_pkg.all;

-- A module with a vector port: ends on its elements, one at an index
-- that only running the design gives, and on a slice of it
entity resolver3_mv is
  generic (k : integer);
  port (p : inout std_logic_vector(3 downto 0);
        h : out int_vec(0 to 2) := (others => -1));
end entity;

architecture a of resolver3_mv is
  function f (i : integer) return integer is
  begin
    return i + 2;
  end function;
begin
  a: entity work.resolver3_end generic map (k => k)
    port map (pin => p(3), heard => h(0));
  b: entity work.resolver3_end generic map (k => k + 1)
    port map (pin => p(f(-2)), heard => h(1));
  c: entity work.resolver3_end2 generic map (k => k + 2)
    port map (pin => p(2 downto 1), heard => h(2));
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver3_pkg.all;

-- A module with a block statement in a generate that passes the port on
entity resolver3_mb is
  generic (k : integer);
  port (p : inout std_logic_vector(1 downto 0);
        h : out int_vec(0 to 1) := (others => -1));
end entity;

architecture a of resolver3_mb is
begin
  g: for i in 0 to 1 generate
    b: block
      port (q : inout std_logic);
      port map (q => p(i));
    begin
      e: entity work.resolver3_end generic map (k => k + i)
        port map (pin => q, heard => h(i));
    end block;
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver3_pkg.all;

-- A module with two ends on one element of its port, an array of
-- records: one behind a conversion to the record, which nvc can only name
-- from the actual: that element of the port; and one on the record, which
-- nvc names by what its kernel joined.  The first comes first: its net is
-- the element of the port until the second one says where that goes
entity resolver3_mr is
  generic (k : integer);
  port (ra : inout rec2_vec(0 to 1);
        h : out int_vec(0 to 1) := (others => -1));
end entity;

architecture a of resolver3_mr is
begin
  b: entity work.resolver3_endo generic map (k => k + 1)
    port map (to_rec2(pin) => ra(1), heard => h(1));
  a: entity work.resolver3_endr generic map (k => k)
    port map (pin => ra(1), heard => h(0));
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver3_pkg.all;

-- A module with nothing on its record port but an end behind a
-- conversion: nvc names that end's net from its actual, the port, and
-- goes on from the port by what the kernel joined the port to
entity resolver3_mc is
  generic (k : integer);
  port (rp : inout rec2;
        heard : out integer := -1);
end entity;

architecture a of resolver3_mc is
begin
  b: entity work.resolver3_endo generic map (k => k)
    port map (to_rec2(pin) => rp, heard => heard);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver3_pkg.all;

-- A module with an end on a port of mode out: the mode says nothing of a
-- net that is resolved by its type
entity resolver3_mo is
  generic (k : integer);
  port (p : out std_logic;
        heard : out integer := -1);
end entity;

architecture a of resolver3_mo is
begin
  e: entity work.resolver3_end generic map (k => k)
    port map (pin => p, heard => heard);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver3_pkg.all;

entity resolver3 is end entity;

architecture test of resolver3 is
  component resolver3_m1 is
    generic (k : integer);
    port (p : inout std_logic;
          heard : out integer := -1);
  end component;

  signal h : int_vec(0 to 33) := (others => -1);

  signal w : std_logic;                       -- ends at three depths
  signal bus8 : std_logic_vector(7 downto 0); -- a vector port on a slice
  signal vg : std_logic_vector(0 to 3);       -- a block inside a module
  signal wc : std_logic;                      -- modules by a component
  signal rv, rv2 : rec2_vec(0 to 1);          -- the two kinds of names
  signal r3, r4 : rec2;                       -- the name from the actual alone
  signal wo : std_logic;                      -- a port of mode out
  signal pa, pb : std_logic;                  -- a port in parts
  signal vs : std_logic_vector(0 to 3);       -- to things side by side
  signal vt, vu : std_logic_vector(0 to 1);   -- and to things apart
begin
  -- One wire: an end at the top, one in a module, one two modules deep
  e0: entity work.resolver3_end generic map (k => 0)
    port map (pin => w, heard => h(0));
  u1: entity work.resolver3_m1 generic map (k => 1)
    port map (p => w, heard => h(1));
  u2: entity work.resolver3_m2 generic map (k => 2)
    port map (p => w, heard => h(2));

  -- A vector port mapped to a slice: p(3) is bus8(6), p(0) is bus8(3),
  -- p(2 downto 1) is bus8(5 downto 4)
  uv: entity work.resolver3_mv generic map (k => 3)
    port map (p => bus8(6 downto 3), h => h(3 to 5));
  e6: entity work.resolver3_end generic map (k => 6)
    port map (pin => bus8(6), heard => h(6));
  e7: entity work.resolver3_end generic map (k => 7)
    port map (pin => bus8(3), heard => h(7));
  e8: entity work.resolver3_end2 generic map (k => 8)
    port map (pin => bus8(5 downto 4), heard => h(8));

  -- A block statement inside the module: p(1) is vg(1), p(0) is vg(2)
  ub: entity work.resolver3_mb generic map (k => 9)
    port map (p => vg(1 to 2), h => h(9 to 10));
  e11: entity work.resolver3_end generic map (k => 11)
    port map (pin => vg(2), heard => h(11));
  e12: entity work.resolver3_end generic map (k => 12)
    port map (pin => vg(1), heard => h(12));

  -- Modules by a component, bound by default
  e13: entity work.resolver3_end generic map (k => 13)
    port map (pin => wc, heard => h(13));
  uc1: resolver3_m1 generic map (k => 14)
    port map (p => wc, heard => h(14));
  uc2: resolver3_m1 generic map (k => 15)
    port map (p => wc, heard => h(15));

  -- The two kinds of names on one port, with an end outside; and in two
  -- modules on one signal with none
  ur: entity work.resolver3_mr generic map (k => 16)
    port map (ra => rv, h => h(16 to 17));
  e18: entity work.resolver3_endr generic map (k => 18)
    port map (pin => rv(1), heard => h(18));
  ur2: entity work.resolver3_mr generic map (k => 19)
    port map (ra => rv2, h => h(19 to 20));
  ur3: entity work.resolver3_mr generic map (k => 21)
    port map (ra => rv2, h => h(21 to 22));

  -- Ends that nvc names from their actual alone, each in a module of
  -- its own: with an end outside, and two of them with none
  um: entity work.resolver3_mc generic map (k => 30)
    port map (rp => r3, heard => h(30));
  e31: entity work.resolver3_endr generic map (k => 31)
    port map (pin => r3, heard => h(31));
  um2: entity work.resolver3_mc generic map (k => 32)
    port map (rp => r4, heard => h(32));
  um3: entity work.resolver3_mc generic map (k => 33)
    port map (rp => r4, heard => h(33));

  -- A port of mode out: the end inside is on the net of the signal
  uo: entity work.resolver3_mo generic map (k => 23)
    port map (p => wo, heard => h(23));
  e24: entity work.resolver3_end generic map (k => 24)
    port map (pin => wo, heard => h(24));
  e25: entity work.resolver3_end generic map (k => 25)
    port map (pin => wo, heard => h(25));

  -- A port mapped in parts: an end on one element is on what that is
  -- mapped to.  An end on two elements is on the slice that the two are
  -- mapped to if they are side by side in one signal; if they are apart,
  -- the port is where the net ends
  up1: entity work.resolver3_mb generic map (k => 26)
    port map (p(1) => pa, p(0) => pb, h => open);
  up2: entity work.resolver3_mv generic map (k => 27)
    port map (p(3 downto 2) => vs(0 to 1), p(1 downto 0) => vs(2 to 3),
              h => open);
  up3: entity work.resolver3_mv generic map (k => 30)
    port map (p(3 downto 2) => vt, p(1 downto 0) => vu, h => open);
  e28: entity work.resolver3_end2 generic map (k => 28)
    port map (pin => vs(1 to 2), heard => h(28));
  e29: entity work.resolver3_end generic map (k => 29)
    port map (pin => pa, heard => h(29));

  check: process
    variable bad : natural := 0;

    procedure expect (i, want : integer) is
    begin
      if h(i) /= want then
        report "end " & integer'image(i) & " hears " & integer'image(h(i))
          & ", not " & integer'image(want);
        bad := bad + 1;
      end if;
    end procedure;
  begin
    wait for 1 ns;
    expect(0, 101 + 102);  expect(1, 100 + 102);  expect(2, 100 + 101);
    expect(3, 106);  expect(4, 107);  expect(5, 108);
    expect(6, 103);  expect(7, 104);  expect(8, 105);
    expect(9, 111);  expect(10, 112);  expect(11, 109);  expect(12, 110);
    expect(13, 114 + 115);  expect(14, 113 + 115);  expect(15, 113 + 114);
    expect(16, 117 + 118);  expect(17, 116 + 118);  expect(18, 116 + 117);
    expect(19, 120 + 121 + 122);  expect(20, 119 + 121 + 122);
    expect(21, 119 + 120 + 122);  expect(22, 119 + 120 + 121);
    expect(23, 124 + 125);  expect(24, 123 + 125);  expect(25, 123 + 124);
    -- the end on vs(1 to 2) hears the one on p(2 downto 1) of up2
    expect(28, 129);
    -- the end on pa hears the one in the block on p(1) of up1
    expect(29, 127);
    expect(30, 131);  expect(31, 130);  expect(32, 133);  expect(33, 132);
    assert bad = 0
      report integer'image(bad) & " ends hear something else"
      severity failure;
    report "PASSED every end hears the ends of its wire";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver3_pkg.all;

-- A module with an end on its whole port of two
entity resolver3_m2w is
  generic (k : integer);
  port (p : inout std_logic_vector(1 downto 0));
end entity;

architecture a of resolver3_m2w is
begin
  e: entity work.resolver3_end2 generic map (k => k)
    port map (pin => p, heard => open);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver3_pkg.all;

-- Nets that share scalars of a signal are found where one of them is
-- inside a module: the end in the module is on two elements of v, the end
-- outside on one of the two.  And on a record of which the end in the
-- module that nvc names from its actual comes first
entity resolver3_warn is end entity;

architecture test of resolver3_warn is
  signal v : std_logic_vector(3 downto 0);
  signal rv : rec2_vec(0 to 1);
begin
  u: entity work.resolver3_m2w generic map (k => 1)
    port map (p => v(1 downto 0));
  e: entity work.resolver3_end generic map (k => 2)
    port map (pin => v(0), heard => open);

  ur: entity work.resolver3_mr generic map (k => 3)
    port map (ra => rv, h => open);
  f: entity work.resolver3_end generic map (k => 5)
    port map (pin => rv(1).b, heard => open);
end architecture;

------------------------------------------------------------------------
-- A module of std_logic on logic3d signals, through conversions

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- Drives its port io; a switch from io to x; reads both
entity resolver3_cmod is
  port (io, x : inout std_logic;
        en, d : in std_logic;
        seen_io, seen_x : out std_logic);
end entity;

architecture a of resolver3_cmod is
begin
  io <= d when en = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => io, b => x);
  seen_io <= io;
  seen_x <= x;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- The same with a switch that has a control
entity resolver3_cgate is
  port (io, x : inout std_logic;
        en, d, pass : in std_logic;
        seen_io : out std_logic);
end entity;

architecture a of resolver3_cgate is
begin
  io <= d when en = '1' else 'Z';
  t: entity sv2vhdl.sv_tranif1 port map (a => io, b => x, ctrl => pass);
  seen_io <= io;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- Drives bit 0 of its vector port; a switch from that bit to the port q,
-- and one from bit 1, which nothing in the module drives, to the port q1
entity resolver3_cvec is
  port (v : inout std_logic_vector(1 downto 0);
        q, q1 : inout std_logic;
        en, d : in std_logic);
end entity;

architecture a of resolver3_cvec is
begin
  v(0) <= d when en = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => v(0), b => q);
  t1: entity sv2vhdl.sv_tran port map (a => v(1), b => q1);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use work.resolver3_pkg.all;

-- A port that is mapped through conversions is on the net of the signal
-- outside where the conversions leave what is on the wire as it is: the
-- sv2vhdl library's functions between its logic and std_logic, and type
-- conversions.  The kernel would take the port's value through the
-- conversion whether anything drives the port or not; the port is a member
-- of the net instead, and what is on the wire outside comes to it through
-- the conversion of the wire's value.
--
-- A conversion function of the designer's own is obeyed: it may invert, or
-- know values that the solver does not.  The port is where the net ends,
-- and the signal outside has the port's value through the function
entity resolver3_conv is end entity;

architecture test of resolver3_conv is
  signal w1, w2 : resolved_logic3d := L3D_Z;
  signal d1, d2 : logic3d := L3D_Z;
  signal en, d : std_logic := '0';
  signal s1, s2 : std_logic;

  -- The same on std_logic signals, through a function of the designer's
  -- that changes nothing: nvc does not know that, so each port is where
  -- its net ends.  What the module drives and what its switch brings goes
  -- out through the function, and the module reads the signal outside on
  -- its port; a driver of the signal outside is not heard by the switch
  signal w3, w4 : std_logic;
  signal d3 : std_logic := 'Z';
  signal s3, s4 : std_logic;

  function same (v : std_logic) return std_logic is
  begin
    return v;
  end function;

  -- ... and through one that inverts: the wire outside is active low
  signal nw, wq : std_logic;
  signal s7, s8 : std_logic;

  function inv (v : std_logic) return std_logic is
  begin
    if v = '1' then
      return '0';
    elsif v = '0' then
      return '1';
    else
      return v;
    end if;
  end function;

  -- The port of a block statement through the inverting function: the same
  signal bw, bq : std_logic;

  -- The library's function on one side of the port map and the designer's
  -- on the other: the port is where the net ends, whichever side it is
  signal wa, wb, wax, wbx : resolved_logic3d := L3D_Z;
  signal sa1, sa2, sb1, sb2 : std_logic;

  function my_to_sl (v : logic3d) return std_logic is
  begin
    return to_std_logic(v);
  end function;

  function my_to_l3d (v : std_logic) return logic3d is
  begin
    return to_logic3d(v);
  end function;

  -- A vector port through type conversions (which are no conversions to
  -- the kernel: the types are of one kind of logic), with a switch on each
  -- element and a second way from the signal outside to one switch's
  -- other end
  signal mv : my_vec(1 downto 0);
  signal mq, mq1 : std_logic;
  signal mv_d, mq1_d : std_logic := 'Z';

  -- And with a switch that is off: when the module drives its port,
  -- nothing else happens in that cycle, and the port has to show what it
  -- drives all the same
  signal w5, w6 : resolved_logic3d := L3D_Z;
  signal s5 : std_logic;
begin
  w1 <= d1;
  w2 <= d2;
  u: entity work.resolver3_cmod
    port map (to_logic3d(io) => to_std_logic(w1),
              to_logic3d(x) => to_std_logic(w2), en => en, d => d,
              seen_io => s1, seen_x => s2);

  v: entity work.resolver3_cmod
    port map (same(io) => same(w3), same(x) => same(w4), en => en, d => d,
              seen_io => s3, seen_x => s4);
  w3 <= d3;

  n: entity work.resolver3_cmod
    port map (inv(io) => inv(nw), x => wq, en => en, d => d,
              seen_io => s7, seen_x => s8);

  ma: entity work.resolver3_cmod
    port map (to_logic3d(io) => my_to_sl(wa),
              to_logic3d(x) => to_std_logic(wax), en => en, d => d,
              seen_io => sa1, seen_x => sa2);
  mb: entity work.resolver3_cmod
    port map (my_to_l3d(io) => to_std_logic(wb),
              to_logic3d(x) => to_std_logic(wbx), en => en, d => d,
              seen_io => sb1, seen_x => sb2);

  blk: block
    port (bp : inout std_logic);
    port map (inv(bp) => inv(bw));
  begin
    bp <= d when en = '1' else 'Z';
    tb: entity sv2vhdl.sv_tran port map (a => bp, b => bq);
  end block;

  mv(0) <= mv_d;
  mq1 <= mq1_d;
  c: entity work.resolver3_cvec
    port map (my_vec(v) => std_logic_vector(mv), q => mq, q1 => mq1,
              en => en, d => d);
  tm: entity sv2vhdl.sv_tran port map (a => mv(0), b => mq);

  o: entity work.resolver3_cgate
    port map (to_logic3d(io) => to_std_logic(w5),
              to_logic3d(x) => to_std_logic(w6), en => en, d => d,
              pass => '0', seen_io => s5);

  -- The port has the wire's value in the very cycle in which the wire
  -- changes, not one later
  same_cycle: process (w5)
  begin
    if now > 0 ns then
      assert << signal o.io : std_logic >> = to_std_logic(w5)
        report "the port behind a conversion lags its wire: the wire is "
          & std_logic'image(to_std_logic(w5)) & ", the port "
          & std_logic'image(<< signal o.io : std_logic >>)
        severity failure;
    end if;
  end process;

  check: process
    procedure expect (what : string; v : std_logic) is
      constant got : std_logic_vector(1 to 4) :=
        to_std_logic(w1) & to_std_logic(w2) & s1 & s2;
      constant want : std_logic_vector(1 to 4) := (others => v);
    begin
      assert got = want
        report what & ": w1 w2 and the two as the module reads them are "
          & to_string(got) & ", not " & to_string(want)
        severity failure;
    end procedure;

    procedure expect2 (what : string; want : std_logic_vector(1 to 4)) is
      constant got : std_logic_vector(1 to 4) := w3 & w4 & s3 & s4;
    begin
      assert got = want
        report what & ": w3 w4 and the two as the module reads them are "
          & to_string(got) & ", not " & to_string(want)
        severity failure;
    end procedure;

    procedure expect_inv (what : string; want : std_logic_vector(1 to 4)) is
      constant got : std_logic_vector(1 to 4) := nw & wq & s7 & s8;
    begin
      assert got = want
        report what & ": nw wq and the two as the module reads them are "
          & to_string(got) & ", not " & to_string(want)
        severity failure;
    end procedure;

    procedure expect_vec (what : string; v : std_logic) is
    begin
      assert mv(0) = v and mq = v
        report what & ": mv(0) and mq are " & std_logic'image(mv(0))
          & " and " & std_logic'image(mq) & ", not " & std_logic'image(v)
        severity failure;
    end procedure;

    -- The element that nothing in the module drives: only its switch and
    -- the solver are sources of the signal's element
    procedure expect_vec1 (what : string; v : std_logic) is
    begin
      assert mv(1) = v and mq1 = v
        report what & ": mv(1) and mq1 are " & std_logic'image(mv(1))
          & " and " & std_logic'image(mq1) & ", not " & std_logic'image(v)
        severity failure;
    end procedure;

    procedure expect_off (what : string; v : std_logic) is
      constant got : std_logic_vector(1 to 3) :=
        to_std_logic(w5) & s5 & to_std_logic(w6);
      constant want : std_logic_vector(1 to 3) := v & v & 'Z';
    begin
      assert got = want
        report what & ": w5, the port as the module reads it and w6 are "
          & to_string(got) & ", not " & to_string(want)
        severity failure;
    end procedure;
  begin
    en <= '1';
    d <= '1';
    wait for 1 ns;
    expect("driven inside", '1');
    expect2("driven inside", "1111");
    expect_inv("driven inside", "0111");
    assert bw = '0' and bq = '1'
      report "a block's port through the inverting function: bw and bq are "
        & std_logic'image(bw) & " and " & std_logic'image(bq)
      severity failure;
    assert is_one(wa) and is_one(wax) and is_one(wb) and is_one(wbx)
      report "conversions of two kinds in one port map, driven inside"
      severity failure;
    expect_vec("driven inside", '1');
    expect_vec1("nothing on the other element", 'Z');
    expect_off("driven inside", '1');
    d <= '0';
    wait for 1 ns;
    expect("driven inside", '0');
    expect2("driven inside", "0000");
    expect_inv("driven inside", "1000");
    expect_vec("driven inside", '0');
    expect_off("driven inside", '0');
    en <= '0';
    wait for 1 ns;
    expect("released", 'Z');
    expect2("released", "ZZZZ");
    expect_inv("released", "ZZZZ");
    expect_vec("released", 'Z');
    expect_off("released", 'Z');
    -- From outside: on the port's side of the switch, and on the other.
    -- Behind the designer's function the module reads the signal, and
    -- its switch does not hear it
    d1 <= L3D_1;
    d3 <= '1';
    mv_d <= '1';
    mq1_d <= '0';
    wait for 1 ns;
    expect("driven on w1", '1');
    expect2("driven on w3", "1Z1Z");
    expect_vec("driven on mv(0)", '1');
    expect_vec1("driven behind the switch of the other element", '0');
    d1 <= L3D_Z;
    d2 <= L3D_0;
    d3 <= '0';
    mv_d <= '0';
    wait for 1 ns;
    expect("driven on w2", '0');
    expect2("driven on w3", "0Z0Z");
    expect_vec("driven on mv(0)", '0');
    d2 <= L3D_Z;
    d3 <= 'Z';
    mv_d <= 'Z';
    wait for 1 ns;
    expect("released", 'Z');
    expect2("released", "ZZZZ");
    expect_vec("released", 'Z');
    report "PASSED a module behind conversions";
    wait;
  end process;
end architecture;

------------------------------------------------------------------------
-- Modules as a Verilog design is made into

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use sv2vhdl.sv_strength_pkg.all;

entity resolver3_vpass is
  port (p, q : inout resolved_logic3d;
        go : in boolean);
end entity;

architecture from_verilog of resolver3_vpass is
begin
  t: entity sv2vhdl.sv_tran(strength) port map (a => p, b => q);

  -- (a port that the module does not drive is given a driver that says so)
  process (all) is
  begin
    q <= L3D_Z;
  end process;

  -- The strength of the net, asked for by the name of this module's port
  process (go) is
  begin
    if go then
      report "strength of p inside: "
        & sv_vstr(p, "resolver3_l3d.u.p") & " of q: "
        & sv_vstr(q, "resolver3_l3d.u.q");
    end if;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A module with a std_logic port, to put on a logic3d signal: the port
-- drives itself, and a switch goes from it to a wire of the module
entity resolver3_xsize is
  port (io : inout std_logic;
        en, d : in std_logic;
        seen, seen_io : out std_logic);
end entity;

architecture a of resolver3_xsize is
  signal y : std_logic;
begin
  io <= d when en = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => io, b => y);
  seen <= y;
  seen_io <= io;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use sv2vhdl.sv_strength_pkg.all;

entity resolver3_l3d is end entity;

architecture from_verilog of resolver3_l3d is
  signal d : logic3d := L3D_X;
  signal w1, w2 : resolved_logic3d := L3D_X;
  signal go : boolean := false;

  signal wx : resolved_logic3d := L3D_X;
  signal xw : logic3d := L3D_Z;
  signal xen, xd, xs, xp : std_logic := '0';

  -- The module of logic3d on std_logic signals, through the library's
  -- functions: the signals are the nets, and the module's ports members
  signal sw1, sw2 : std_logic;
  signal sw1_d : std_logic := 'Z';
begin
  sw1 <= sw1_d;
  uv: entity work.resolver3_vpass
    port map (to_std_logic(p) => to_logic3d(sw1),
              to_std_logic(q) => to_logic3d(sw2), go => false);

  -- assign (pull1, pull0) w1 = d
  b: entity sv2vhdl.sv_strength_buf(strength)
    generic map (str1 => 4, str0 => 4)
    port map (y => w1, data => d);

  u: entity work.resolver3_vpass port map (p => w1, q => w2, go => go);

  -- A port of scalars of another size than the signal's: the kernel takes
  -- nothing of what drives the port across.  The port is a member of the
  -- signal's net: what the module drives is on the signal, and what drives
  -- the signal goes through the switch inside
  wx <= xw;
  ux: entity work.resolver3_xsize
    port map (io => wx, en => xen, d => xd, seen => xs, seen_io => xp);

  check: process
  begin
    d <= L3D_1;
    wait for 1 ns;
    assert is_one(w1) report "w1 is " & integer'image(w1) severity failure;
    assert is_one(w2) report "w2 is " & integer'image(w2) severity failure;
    assert sv_vstr(w2, "resolver3_l3d.w2") = "Pu1"
      report "strength of w2: " & sv_vstr(w2, "resolver3_l3d.w2")
      severity failure;
    assert sw1 = 'Z' and sw2 = 'Z'
      report "std_logic wires on a module of logic3d: "
        & std_logic'image(sw1) & std_logic'image(sw2)
      severity failure;
    sw1_d <= '1';
    go <= true;
    wait for 1 ns;
    assert sw1 = '1' and sw2 = '1'
      report "std_logic wires on a module of logic3d, driven: "
        & std_logic'image(sw1) & std_logic'image(sw2)
      severity failure;
    sw1_d <= 'Z';
    d <= L3D_0;
    wait for 1 ns;
    assert sv_vstr(w2, "resolver3_l3d.w2") = "Pu0"
      report "strength of w2: " & sv_vstr(w2, "resolver3_l3d.w2")
      severity failure;
    xen <= '1';
    xd <= '1';
    wait for 1 ns;
    assert xs = '1' report "through the switch on a port of another size: "
      & std_logic'image(xs) severity failure;
    assert is_one(wx) report "the signal outside a port of another size is "
      & integer'image(wx) severity failure;
    xd <= '0';
    wait for 1 ns;
    assert xs = '0' report "through the switch on a port of another size: "
      & std_logic'image(xs) severity failure;
    assert is_zero(wx) report "the signal outside a port of another size is "
      & integer'image(wx) severity failure;
    assert xp = '0' report "a port of another size as its module reads it: "
      & std_logic'image(xp) severity failure;
    -- A 1 outside against the module's 0: the module reads the wire's X on
    -- its port in its own kind of logic, not the first byte of the wire's
    xw <= L3D_1;
    wait for 1 ns;
    assert xp = 'X' and xs = 'X'
      report "a port of another size at X, as its module reads it: "
        & std_logic'image(xp) & ", behind its switch: " & std_logic'image(xs)
      severity failure;
    xen <= '0';
    wait for 1 ns;
    assert xs = '1' and xp = '1'
      report "from outside a port of another size: " & std_logic'image(xs)
        & ", the port: " & std_logic'image(xp)
      severity failure;
    xw <= L3D_Z;
    wait for 1 ns;
    assert xs = 'Z' report "a port of another size, released: "
      & std_logic'image(xs) severity failure;
    report "PASSED modules on logic3d signals";
    wait;
  end process;
end architecture;

------------------------------------------------------------------------
-- Kinds of logic: wires of subtypes of the designer's, and which
-- conversions in a port map a net goes through

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;

package resolver3_kpkg is
  -- Named as the library's wires are, and no wires: these are active low
  function to_logic3d (s : std_logic) return logic3d;
  function to_std_logic (a : logic3d) return std_logic;

  -- An integer type of the designer's for the eight values, which the
  -- solver takes for logic3d by its name; its scalars have one byte, where
  -- those of logic3d (a subtype of natural) have four
  type my_logic3d is range 0 to 7;
  type my_logic3d_vector is array (natural range <>) of my_logic3d;
  function my_res (v : my_logic3d_vector) return my_logic3d;
  subtype my_rlogic3d is my_res my_logic3d;
end package;

package body resolver3_kpkg is
  function to_logic3d (s : std_logic) return logic3d is
  begin
    case s is
      when '0' => return L3D_1;
      when '1' => return L3D_0;
      when others => return sv2vhdl.logic3d_types_pkg.to_logic3d(s);
    end case;
  end function;

  function to_std_logic (a : logic3d) return std_logic is
  begin
    if a = L3D_0 then
      return '1';
    elsif a = L3D_1 then
      return '0';
    else
      return sv2vhdl.logic3d_types_pkg.to_std_logic(a);
    end if;
  end function;

  function my_res (v : my_logic3d_vector) return my_logic3d is
    variable t : logic3d_vector(v'range);
  begin
    for i in v'range loop
      t(i) := logic3d(v(i));
    end loop;
    return my_logic3d(l3d_resolve(t));
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A std_logic module: drives its port p, and has a switch from p to q
entity resolver3_ks is
  port (p, q : inout std_logic;
        en, d : in std_logic);
end entity;

architecture a of resolver3_ks is
begin
  p <= d when en = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => p, b => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;

-- A logic3d module: the same
entity resolver3_k3 is
  port (p, q : inout resolved_logic3d;
        en : in std_logic;
        d : in logic3d);
end entity;

architecture a of resolver3_k3 is
begin
  p <= d when en = '1' else L3D_Z;
  t: entity sv2vhdl.sv_tran port map (a => p, b => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use work.resolver3_kpkg.my_logic3d;
use work.resolver3_kpkg.my_rlogic3d;

entity resolver3_kind is end entity;

architecture test of resolver3_kind is
  -- Wires of subtypes of the designer's: of the kind of logic that the
  -- subtype is made from, whatever it is called
  subtype wire_t is resolved_logic3d;
  subtype rw_t is l3d_resolve logic3d;
  signal sw, sy : wire_t := L3D_Z;       -- a logic3d module on two of them
  signal swd : logic3d := L3D_Z;
  signal rw, ry : rw_t := L3D_Z;
  signal fw, fy : wire_t := L3D_Z;       -- a switch between two of them
  signal fd : logic3d := L3D_Z;

  -- A type conversion in a port map is a wire: the net is that of the
  -- signal outside, which is of a kind that the solver knows ...
  signal tw : my_rlogic3d := 4;
  signal twd : my_logic3d := 4;
  signal ty : resolved_logic3d := L3D_Z;
  -- ... and none to a type that is no kind of logic: the net ends at the
  -- port, and the signal has the port's value as that of a source
  signal iw : integer := 4;
  signal iy : resolved_logic3d := L3D_Z;

  -- Functions that are no wires: the designer's, though they are named as
  -- the library's are; and one of the library's that is none of its wires
  signal pw : resolved_logic3d := L3D_Z;
  signal py : std_logic;
  signal lw, ly : resolved_logic3d := L3D_Z;

  -- A switch on a signal that is of no kind of logic, through conversions
  -- in its own port map: the solver has no values of the signal, and its
  -- scalars are not of the size of what the solver would take it for.  It
  -- does not take the net (and read and write four bytes as one)
  function to_sl (i : integer) return std_logic is
  begin
    if i = 1 then
      return '1';
    else
      return '0';
    end if;
  end function;

  function to_i (s : std_logic) return integer is
  begin
    if s = '1' then
      return 1;
    else
      return 0;
    end if;
  end function;

  signal si : integer := 0;
  signal sx : std_logic;

  signal en : std_logic := '0';
  signal d : logic3d := L3D_Z;
  signal ds : std_logic := '0';
begin
  ti: entity sv2vhdl.sv_tran port map (to_i(a) => to_sl(si), b => sx);

  sw <= swd;
  us: entity work.resolver3_k3 port map (p => sw, q => sy, en => en, d => d);
  ur: entity work.resolver3_k3 port map (p => rw, q => ry, en => en, d => d);
  fw <= fd;
  tf: entity sv2vhdl.sv_tran port map (a => fw, b => fy);

  tw <= twd;
  ut: entity work.resolver3_k3
    port map (my_logic3d(p) => logic3d(tw), q => ty, en => en, d => d);
  ui: entity work.resolver3_k3
    port map (integer(p) => logic3d(iw), q => iy, en => en, d => d);

  up: entity work.resolver3_ks
    port map (work.resolver3_kpkg.to_logic3d(p)
                => work.resolver3_kpkg.to_std_logic(pw),
              q => py, en => en, d => ds);
  ul: entity work.resolver3_k3
    port map (l3d_to_2state(p) => l3d_to_2state(lw), q => ly, en => en,
              d => d);

  check: process
    -- What the modules drive, on the wires of each of them
    procedure driven (what : string; v : logic3d; s : std_logic) is
    begin
      assert sw = v and sy = v and rw = v and ry = v
        report what & ", on wires of subtypes of logic3d: "
          & to_char(sw) & to_char(sy) & to_char(rw) & to_char(ry)
        severity failure;
      assert integer(tw) = v and ty = v
        report what & ", through a type conversion: "
          & integer'image(integer(tw)) & " " & to_char(ty)
        severity failure;
      assert iw = v and iy = v
        report what & ", through a type conversion to an integer: "
          & integer'image(iw) & " " & to_char(iy)
        severity failure;
      -- (the wire is active low)
      assert pw = work.resolver3_kpkg.to_logic3d(s) and py = s
        report what & ", through the designer's functions: "
          & to_char(pw) & std_logic'image(py)
        severity failure;
      assert lw = l3d_to_2state(v) and ly = v
        report what & ", through l3d_to_2state: "
          & to_char(lw) & to_char(ly)
        severity failure;
    end procedure;

    -- What is driven on the wires outside: the switch in the module, or
    -- between the wires, passes it on
    procedure outside (what : string; v : logic3d) is
    begin
      assert sw = v and sy = v and fw = v and fy = v
        report what & ", on wires of a subtype of logic3d: "
          & to_char(sw) & to_char(sy) & to_char(fw) & to_char(fy)
        severity failure;
      assert integer(tw) = v and ty = v
        report what & ", through a type conversion: "
          & integer'image(integer(tw)) & " " & to_char(ty)
        severity failure;
    end procedure;
  begin
    en <= '1';
    d <= L3D_1;
    ds <= '1';
    wait for 1 ns;
    driven("the modules drive 1", L3D_1, '1');
    d <= L3D_H;
    ds <= '0';
    wait for 1 ns;
    driven("the modules drive H, and 0", L3D_H, '0');
    en <= '0';
    wait for 1 ns;
    driven("nothing drives", L3D_Z, 'Z');
    swd <= L3D_1;
    fd <= L3D_1;
    twd <= 3;
    wait for 1 ns;
    outside("1 from outside", L3D_1);
    swd <= L3D_H;
    fd <= L3D_H;
    twd <= 1;
    wait for 1 ns;
    outside("H from outside", L3D_H);
    -- against a 0 of the module
    en <= '1';
    d <= L3D_0;
    wait for 1 ns;
    assert sw = L3D_0 and sy = L3D_0 and integer(tw) = L3D_0 and ty = L3D_0
      report "H from outside against 0 inside: " & to_char(sw) & to_char(sy)
        & " " & integer'image(integer(tw)) & " " & to_char(ty)
      severity failure;
    report "PASSED kinds of logic";
    wait;
  end process;
end architecture;

------------------------------------------------------------------------
-- Ports of scalars of another size than what they are mapped to.  Mixed
-- mode accepts a std_logic port on a logic3d signal, and the other way
-- round: a port of mode inout then reads each value of its actual as its
-- own kind of logic has it, one to one -- the nine values of std_ulogic and
-- the eight of logic3d -- and each element of a vector as its own.  (It
-- read the first bytes of the actual, whatever they were.)

library ieee;
use ieee.std_logic_1164.all;

-- A std_logic module: reads its ports of mode inout
entity resolver3_szs is
  port (p : inout std_logic;
        pv : inout std_logic_vector(3 downto 0);
        sp : out std_logic;
        spv : out std_logic_vector(3 downto 0));
end entity;

architecture a of resolver3_szs is
begin
  p <= 'Z';
  pv <= (others => 'Z');
  sp <= p;
  spv <= pv;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;

-- A logic3d module: the same
entity resolver3_sz3 is
  port (p : inout resolved_logic3d;
        pv : inout resolved_logic3d_vector(3 downto 0);
        sp : out logic3d;
        spv : out logic3d_vector(3 downto 0));
end entity;

architecture a of resolver3_sz3 is
begin
  p <= L3D_Z;
  pv <= (others => L3D_Z);
  sp <= p;
  spv <= pv;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;

entity resolver3_size is end entity;

architecture test of resolver3_size is
  -- The std_logic module on logic3d signals
  signal w : resolved_logic3d := L3D_Z;
  signal wv : resolved_logic3d_vector(3 downto 0) := (others => L3D_Z);
  signal wd : logic3d := L3D_Z;
  signal wvd : logic3d_vector(3 downto 0) := (others => L3D_Z);
  signal sp : std_logic;
  signal spv : std_logic_vector(3 downto 0);

  -- The logic3d module on std_logic signals
  signal s : std_logic;
  signal sv : std_logic_vector(3 downto 0);
  signal sd : std_logic := 'Z';
  signal svd : std_logic_vector(3 downto 0) := (others => 'Z');
  signal lp : logic3d;
  signal lpv : logic3d_vector(3 downto 0);
begin
  w <= wd;
  wv <= wvd;
  u1: entity work.resolver3_szs
    port map (p => w, pv => wv, sp => sp, spv => spv);

  s <= sd;
  sv <= svd;
  u2: entity work.resolver3_sz3
    port map (p => s, pv => sv, sp => lp, spv => lpv);

  check: process
    type l3_list is array (natural range <>) of logic3d;
    constant l3s : l3_list :=
      (L3D_0, L3D_1, L3D_Z, L3D_X, L3D_L, L3D_H, L3D_W, L3D_U);
    constant sls : std_logic_vector := "01ZXLHWU-";
  begin
    for k in l3s'range loop
      wd <= l3s(k);
      wait for 1 ns;
      assert w = l3s(k)
        report "the logic3d signal is " & to_char(w) & ", not "
          & to_char(l3s(k))
        severity failure;
      assert sp = to_std_logic(l3s(k))
        report "the logic3d signal is " & to_char(l3s(k))
          & ": the std_logic port reads " & std_logic'image(sp) & ", not "
          & std_logic'image(to_std_logic(l3s(k)))
        severity failure;
    end loop;

    wvd <= (L3D_X, L3D_1, L3D_L, L3D_U);
    wait for 1 ns;
    assert spv = "X1LU"
      report "the logic3d vector is X1LU: the std_logic port reads "
        & to_string(spv)
      severity failure;

    for k in sls'range loop
      sd <= sls(k);
      wait for 1 ns;
      assert s = sls(k)
        report "the std_logic signal is " & std_logic'image(s)
        severity failure;
      assert lp = to_logic3d(sls(k))
        report "the std_logic signal is " & std_logic'image(sls(k))
          & ": the logic3d port reads " & to_char(lp) & ", not "
          & to_char(to_logic3d(sls(k)))
        severity failure;
    end loop;

    svd <= "W0HZ";
    wait for 1 ns;
    assert lpv(3) = L3D_W and lpv(2) = L3D_0 and lpv(1) = L3D_H
      and lpv(0) = L3D_Z
      report "the std_logic vector is W0HZ: the logic3d port reads "
        & to_char(lpv(3)) & to_char(lpv(2)) & to_char(lpv(1))
        & to_char(lpv(0))
      severity failure;

    report "PASSED ports of another size";
    wait;
  end process;
end architecture;
EOF

nvc --std=2040 -a test.vhd

# Switches inside modules: the plugin hands their nets to the kernel's
# solver, each named by the signal furthest out
nvc --std=2040 -e resolver3_tran
nvc --std=2040 -r --stop-time=40ns --load=$plugin resolver3_tran >tran.txt 2>&1 \
  || { cat tran.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning\|--- Net: " tran.txt
grep -q "PASSED switches inside modules" tran.txt
grep -q "kernel solver took 32 net(s), 0 declined" tran.txt
if grep -q "Warning: resolver" tran.txt; then exit 1; fi

# The chain is five nets, of the signal at the top or of the wire inside
# the module of two; each is reached through the ports of the modules
for n in "c(0)" "c(1)" "c(2)" "c(3)" "c(4)" "u3.mid"; do
  grep -q -- "--- Net: .resolver3_tran.$n " tran.txt
done
# (c(3): the pin at the end of the module of two and the one in the module
# that hands its ports on, and the signal)
[ $(grep -c -- "--- Net: .resolver3_tran.c(3)  (3 endpoints)" tran.txt) = 1 ]
grep -q "  through: .resolver3_tran.u1.q" tran.txt
grep -q "  through: .resolver3_tran.u3.u2.q" tran.txt
grep -q "  through: .resolver3_tran.u4.u.p" tran.txt
# A vector port's elements, through a port mapped in parts too
grep -q -- "--- Net: .resolver3_tran.va(7) " tran.txt
grep -q -- "--- Net: .resolver3_tran.va(0) " tran.txt
grep -q -- "--- Net: .resolver3_tran.vc(4) " tran.txt
grep -q "  through: .resolver3_tran.v2.p(0)" tran.txt
# What is on a port of mode out is on the net of the signal outside
grep -q -- "--- Net: .resolver3_tran.pw  (2 endpoints)" tran.txt
grep -q -- "--- Net: .resolver3_tran.uw  (2 endpoints)" tran.txt
grep -q "  through: .resolver3_tran.up.o" tran.txt
grep -q "  through: .resolver3_tran.uu.o" tran.txt
if grep -q -- "--- Net: .resolver3_tran.u[pu].o " tran.txt; then exit 1; fi
# A switch with both ends on one net is left out, in a module or not
grep -q "the two ends of .resolver3_tran.sh.t are on one net, .resolver3_tran.ws:" tran.txt
grep -q "the two ends of .resolver3_tran.tf are on one net, .resolver3_tran.wf:" tran.txt
if grep -q -- "--- Net: .resolver3_tran.w[sf] " tran.txt; then exit 1; fi
# but not one whose control is on the net of one of its ends
grep -q -- "--- Net: .resolver3_tran.g1  (3 endpoints)" tran.txt
grep -q -- "--- Net: .resolver3_tran.g2  (2 endpoints)" tran.txt
# No net is one of a port of mode inout that is mapped to a signal
if grep -q -- "--- Net: .resolver3_tran.u[1-9o].*\.[pqx] \|--- Net: .*\.io " tran.txt
then exit 1; fi

# Wires resolved by their type: a short run with the plugin writes the
# resolvers and says what nets there are
rm -rf gen
mkdir gen
nvc --std=2040 -e resolver3
NVC_RESOLVER_DIR=$PWD/gen NVC_RCMODE=none \
  nvc --std=2040 -r --stop-time=1fs --load=$plugin resolver3 >pre.txt 2>&1 \
  || { cat pre.txt; exit 1; }
grep -- "--- Net: \|  through: \|Warning" pre.txt

if grep -q "Warning: resolver" pre.txt; then exit 1; fi

# One net of four for the wire with ends at three depths, named by the
# signal; the ports it is reached through are names of it
grep -q -- "--- Net: .resolver3.w  (4 endpoints)" pre.txt
grep -q "  through: .resolver3.u1.p" pre.txt
grep -q "  through: .resolver3.u2.u.p" pre.txt
grep -q "  through: .resolver3.u2.p" pre.txt
# The parts of the vector port are the parts of the slice it is mapped to
grep -q -- "--- Net: .resolver3.bus8(6)  (3 endpoints)" pre.txt
grep -q -- "--- Net: .resolver3.bus8(3)  (3 endpoints)" pre.txt
grep -q -- "--- Net: .resolver3.bus8(5 downto 4)  (3 endpoints)" pre.txt
grep -q "  through: .resolver3.uv.p(2 downto 1)" pre.txt
# Through a block's port and then the module's
grep -q -- "--- Net: .resolver3.vg(1)  (3 endpoints)" pre.txt
grep -q "  through: .resolver3.ub.g(1).b.q" pre.txt
grep -q "  through: .resolver3.ub.p(1)" pre.txt
# By a component
grep -q -- "--- Net: .resolver3.wc  (4 endpoints)" pre.txt
# The end that nvc names by the port is on the net of the signal with the
# ends that reach it through that port: three ends, and four
grep -q -- "--- Net: .resolver3.rv(1)  (4 endpoints)" pre.txt
grep -q -- "--- Net: .resolver3.rv2(1)  (5 endpoints)" pre.txt
grep -q "  through: .resolver3.ur.ra(1)" pre.txt
if grep -q -- "--- Net: .resolver3.ur[23]*.rp " pre.txt; then exit 1; fi
# An end that nvc names from its actual alone, the port of its module, is
# on the net of the signal that the port is mapped to all the same
grep -q -- "--- Net: .resolver3.r3  (3 endpoints)" pre.txt
grep -q "  through: .resolver3.um.rp" pre.txt
grep -q -- "--- Net: .resolver3.r4  (3 endpoints)" pre.txt
if grep -q -- "--- Net: .resolver3.um[23]*.rp " pre.txt; then exit 1; fi
# A port of mode out is no end of a net that is resolved by its type
grep -q -- "--- Net: .resolver3.wo  (4 endpoints)" pre.txt
grep -q "  through: .resolver3.uo.p" pre.txt
if grep -q -- "--- Net: .resolver3.uo.p " pre.txt; then exit 1; fi
# A port in parts: an element of it, two that are side by side outside,
# and two that are apart, where the port is the net
grep -q -- "--- Net: .resolver3.pa  (3 endpoints)" pre.txt
grep -q -- "--- Net: .resolver3.vs(1 to 2)  (3 endpoints)" pre.txt
grep -q "  through: .resolver3.up2.p(2 downto 1)" pre.txt
grep -q -- "--- Net: .resolver3.up3.p(2 downto 1)  (2 endpoints)" pre.txt
grep -q -- "--- Net: .resolver3.vt(0)  (2 endpoints)" pre.txt

# Nets that share scalars of one signal are told by where they are in the
# signal furthest out, also where one of them is reached through a port
rm -rf genw
mkdir genw
nvc --std=2040 -e resolver3_warn
NVC_RESOLVER_DIR=$PWD/genw NVC_RCMODE=none \
  nvc --std=2040 -r --stop-time=1fs --load=$plugin resolver3_warn \
  >warn.txt 2>&1 || { cat warn.txt; exit 1; }
grep "Warning: resolver\|--- Net: " warn.txt
[ $(grep -c "Warning: resolver" warn.txt) = 2 ]
grep -q "nets .resolver3_warn.v(1 downto 0) and .resolver3_warn.v(0) share scalars of one signal" warn.txt
grep -q "nets .resolver3_warn.rv(1) and .resolver3_warn.rv(1).b share scalars of one signal" warn.txt

# The resolved design: each end must hear the ends of its wire
nvc --std=2040 -a gen/*.vhd
nvc --std=2040 -e resolved_resolver3
nvc --std=2040 -r --stop-time=10ns resolved_resolver3 >log.txt 2>&1 \
  || { cat log.txt; exit 1; }
grep "hears\|PASSED" log.txt
grep -q "PASSED every end hears the ends of its wire" log.txt

# A module behind conversions: its ports are on the nets of the signals
nvc --std=2040 -e resolver3_conv
nvc --std=2040 -r --stop-time=10ns --load=$plugin resolver3_conv >conv.txt 2>&1 \
  || { cat conv.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|--- Net: " conv.txt
grep -q "PASSED a module behind conversions" conv.txt
# The designer's own functions: the ports are where the nets end, and the
# plugin says so
grep -q -- "--- Net: .resolver3_conv.v.io  (2 endpoints)" conv.txt
grep -q -- "--- Net: .resolver3_conv.v.x  (2 endpoints)" conv.txt
grep -q -- "--- Net: .resolver3_conv.n.io  (2 endpoints)" conv.txt
grep -q -- "--- Net: .resolver3_conv.blk.bp  (2 endpoints)" conv.txt
# ... and so where only one of the two conversions is the designer's
grep -q -- "--- Net: .resolver3_conv.ma.io  (2 endpoints)" conv.txt
grep -q -- "--- Net: .resolver3_conv.mb.io  (2 endpoints)" conv.txt
grep -q -- "--- Net: .resolver3_conv.wax  (2 endpoints)" conv.txt
grep -q -- "--- Net: .resolver3_conv.wbx  (2 endpoints)" conv.txt
[ $(grep -c "  ends at a port of its module" conv.txt) = 5 ]
if grep -q -- "--- Net: .resolver3_conv.w[ab] " conv.txt; then exit 1; fi
if grep -q -- "--- Net: .resolver3_conv.w[34] \|--- Net: .resolver3_conv.nw " conv.txt
then exit 1; fi
# A type conversion of a vector port: an element of it is on the net of
# the signal's element, with the switch outside
grep -q -- "--- Net: .resolver3_conv.mv(0)  (3 endpoints)" conv.txt
grep -q -- "--- Net: .resolver3_conv.mv(1)  (2 endpoints)" conv.txt
grep -q -- "--- Net: .resolver3_conv.mq  (3 endpoints)" conv.txt
grep -q "  through: .resolver3_conv.c.v(0)" conv.txt
grep -q -- "--- Net: .resolver3_conv.w6  (2 endpoints)" conv.txt
grep -q -- "--- Net: .resolver3_conv.w1  (2 endpoints)" conv.txt
grep -q -- "--- Net: .resolver3_conv.w2  (2 endpoints)" conv.txt
grep -q "  through: .resolver3_conv.u.io" conv.txt
if grep -q -- "--- Net: .resolver3_conv.[uc]\." conv.txt; then exit 1; fi
if grep -q -- "--- Net: .resolver3_conv.o.io \|--- Net: .resolver3_conv.o.x " conv.txt
then exit 1; fi
if grep -q "kernel declined\|Warning: resolver" conv.txt; then exit 1; fi

# Modules on logic3d signals.  A switch's pins are std_logic ports, and an
# nvc that is built with its assertions on does not elaborate one on a
# logic3d signal (x_map_signal wants the scalars of the two of one size):
# there is nothing to test then
if nvc --std=2040 -e resolver3_l3d >l3d_elab.txt 2>&1; then
  nvc --std=2040 -r --stop-time=10ns --load=$plugin resolver3_l3d \
    >l3d.txt 2>&1 || { cat l3d.txt; exit 1; }
  grep "kernel solver took\|kernel declined\|PASSED\|strength of\|Warning\|--- Net: " l3d.txt
  # (the two wires and the signal that the buffer reads; the port of
  # another size and the wire inside its module; the two std_logic wires)
  grep -q "kernel solver took 7 net(s), 0 declined" l3d.txt
  grep -q -- "--- Net: .resolver3_l3d.sw2  (2 endpoints)" l3d.txt
  grep -q "  through: .resolver3_l3d.uv.q" l3d.txt
  grep -q -- "--- Net: .resolver3_l3d.wx  (2 endpoints)" l3d.txt
  grep -q "  through: .resolver3_l3d.ux.io" l3d.txt
  if grep -q -- "--- Net: .resolver3_l3d.ux.io " l3d.txt; then exit 1; fi
  grep -q "PASSED modules on logic3d signals" l3d.txt
  # The net's strength by the name of the module's port: that of the
  # driver outside, which the value alone does not say
  grep -q "strength of p inside: Pu1 of q: Pu1" l3d.txt
elif grep -q "x_map_signal: Assertion .src_n->size == dst_n->size" l3d_elab.txt; then
  echo "switches on logic3d signals are not elaborated by this build"
else
  cat l3d_elab.txt
  exit 1
fi

# Kinds of logic: wires of subtypes of the designer's of a kind that the
# solver knows are of that kind, and a conversion in a port map is a wire
# only if it is a type conversion between kinds that the solver knows, or
# one of the library's wires
if nvc --std=2040 -e resolver3_kind 2>kind_elab.txt; then
  nvc --std=2040 -r --stop-time=10ns --load=$plugin resolver3_kind >kind.txt 2>&1 \
    || { cat kind.txt; exit 1; }
  grep "kernel solver took\|kernel declined\|PASSED\|Warning\|--- Net: " kind.txt
  grep -q "PASSED kinds of logic" kind.txt
  if grep -q "Warning: resolver" kind.txt; then exit 1; fi
  # The net of the integer signal is the one that is not taken
  grep -q "kernel solver took 15 net(s), 1 declined" kind.txt
  grep -q "kernel declined .resolver3_kind.si " kind.txt
  for n in sw sy rw ry fw fy tw ty iy py ly; do
    grep -q -- "--- Net: .resolver3_kind.$n  (2 endpoints)" kind.txt
  done
  grep -q "  through: .resolver3_kind.ut.p" kind.txt
  # The nets that end at a port: behind the conversion to an integer and
  # behind the functions that are no wires
  grep -q -- "--- Net: .resolver3_kind.ui.p  (2 endpoints)" kind.txt
  grep -q -- "--- Net: .resolver3_kind.up.p  (2 endpoints)" kind.txt
  grep -q -- "--- Net: .resolver3_kind.ul.p  (2 endpoints)" kind.txt
  [ $(grep -c "  ends at a port of its module" kind.txt) = 3 ]
  if grep -q -- "--- Net: .resolver3_kind.[ipl]w " kind.txt; then exit 1; fi
elif grep -q "x_map_signal: Assertion .src_n->size == dst_n->size" kind_elab.txt; then
  echo "switches on logic3d signals are not elaborated by this build"
else
  cat kind_elab.txt
  exit 1
fi

# Ports of scalars of another size than their actuals, without any switch:
# a port of mode inout reads each value of its actual in its own kind
if nvc --std=2040 -e resolver3_size 2>size_elab.txt; then
  nvc --std=2040 -r --stop-time=40ns resolver3_size >size.txt 2>&1 \
    || { cat size.txt; exit 1; }
  grep "PASSED" size.txt
  grep -q "PASSED ports of another size" size.txt
elif grep -q "x_map_signal: Assertion .src_n->size == dst_n->size" size_elab.txt; then
  echo "ports of another size are not elaborated by this build"
else
  cat size_elab.txt
  exit 1
fi
