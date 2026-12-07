set -xe

pwd
which nvc

# Regression for the sv2vhdl resolver plugin: the net of a pin is the part
# of a signal that the pin's port is mapped to.
#
# The plugin groups the pins of a design into nets by the name nvc gives
# each pin's net.  nvc made that name from the port map's actual as it is
# written, with the indices it could evaluate without running the design: an
# index by a function, by an element of a constant array or by a generic
# that was given no literal was spelled "?" or as written, and every slice
# "(slice)".  Different elements of one signal were then ONE net (pins that
# share no wire were silently wired together), and one element written in
# two ways was two.  -1 mod 4 was taken for -1.  And a pin on a part of an
# alias, or on a block's port that is mapped to a slice or in parts, was not
# on the net of its signal.
#
# nvc now names the net by what its kernel joined the port to when the
# design was elaborated: the signal, the scalar of it and the number of
# scalars say which part of which object it is, however it was written and
# whether or not through a conversion.  Where the kernel's joint leads to
# no one part of a signal (a conversion to a record) the net is named from
# the actual as before; if that name does not say which part is meant, or
# there is none, the pin is on a net by the spelling of its actual and the
# plugin says so.  It also says where two nets share scalars of a signal,
# since nothing resolves a net by its elements.
#
# Five designs.  resolver2: wires of two ends each, resolved by their type
# ("sum": each end hears the other), each a part of a signal that the two
# ends mostly name in different ways; end k says 100 + k and must hear its
# partner alone.  resolver2_warn: what the plugin has to say.
# resolver2_tran: two switches in series per chain, the wire between them a
# part of a signal named in two ways; these go to the kernel's net solver,
# which finds the signal of a net in the same way.  resolver2_apart: two
# such chains on elements of a port without bounds, which are spelled
# alike in the port maps of the switches: the nets are those of what the
# port is mapped to, and are two.  resolver2_l3d: chains on elements of
# arrays of logic3d that are not called so; the solver has to take their
# wires for logic3d all the same.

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

package resolver2_pkg is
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
  attribute resolution_pkg of wire_t : type is "work.resolver2_pkg";
  attribute resolution_func of wire_t : type is "wire_hear";
  attribute resolution_vector of wire_t : type is "wire_vector";

  function wire_hear (i : natural; d : wire_vector) return wire_t;

  -- What the wires are parts of
  type rec_t is record
    a : std_logic;
    b : std_logic_vector(3 downto 0);
  end record;
  type rec_vec is array (natural range <>) of rec_t;
  type slv_arr is array (natural range <>) of std_logic_vector(3 downto 0);
  type mat is array (natural range <>, natural range <>) of std_logic;
  type my_vec is array (natural range <>) of std_logic;
  type rec2 is record
    a, b : std_logic;
  end record;
  type rec2_vec is array (natural range <>) of rec2;

  type slv_arr2 is array (natural range <>) of std_logic_vector;

  function to_rec2 (v : my_vec) return rec2;
  function to_slv (v : my_vec) return std_logic_vector;

  constant LO : integer := 3;
end package;

package body resolver2_pkg is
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

  function to_slv (v : my_vec) return std_logic_vector is
  begin
    return std_logic_vector(v);
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;

-- A package with a signal, to instantiate
package resolver2_gp is
  generic (n : integer := 1);
  signal s : std_logic_vector(n downto 0);
end package;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver2_pkg.all;

-- An end on one scalar
entity resolver2_end is
  generic (k : integer);
  port (pin : inout std_logic;
        heard : out integer := -1);
end entity;

architecture a of resolver2_end is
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
use work.resolver2_pkg.all;

-- An end on two scalars of a vector
entity resolver2_end2 is
  generic (k : integer);
  port (pin : inout std_logic_vector(1 downto 0);
        heard : out integer := -1);
end entity;

architecture a of resolver2_end2 is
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
use work.resolver2_pkg.all;

-- An end on a record
entity resolver2_endr is
  generic (k : integer);
  port (pin : inout rec_t;
        heard : out integer := -1);
end entity;

architecture a of resolver2_endr is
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
use work.resolver2_pkg.all;

-- An end whose pin is of another type than the signal it is mapped to
entity resolver2_endo is
  generic (k : integer);
  port (pin : out my_vec(1 downto 0);
        heard : out integer := -1);
end entity;

architecture a of resolver2_endo is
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
use work.resolver2_pkg.all;

-- A signal whose bounds are by a generic
entity resolver2_sub is
  generic (n : integer);
  port (h : out int_vec(0 to 1) := (others => -1));
end entity;

architecture a of resolver2_sub is
  signal w : std_logic_vector(n + 1 downto n - 1);

  -- An index that only running the design gives: nvc does not fold a
  -- call of a function of an architecture
  function f (i : integer) return integer is
  begin
    return i + 4;
  end function;
begin
  a: entity work.resolver2_end generic map (k => 38)
    port map (pin => w(n + 1), heard => h(0));
  b: entity work.resolver2_end generic map (k => 39)
    port map (pin => w(f(n - 3)), heard => h(1));
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- Something that reads a vector
entity resolver2_in4 is
  port (x : in std_logic_vector(3 downto 0));
end entity;

architecture a of resolver2_in4 is
begin
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver2_pkg.all;

-- A port that has its bounds from its actual: only the run time has them
entity resolver2_unc is
  port (q : inout std_logic_vector;
        h : out int_vec(0 to 3) := (others => -1));
end entity;

architecture a of resolver2_unc is
begin
  a: entity work.resolver2_end generic map (k => 54)
    port map (pin => q(q'left), heard => h(0));
  b: entity work.resolver2_end generic map (k => 55)
    port map (pin => q(q'high), heard => h(1));
  c: entity work.resolver2_end generic map (k => 56)
    port map (pin => q(q'right), heard => h(2));
  d: entity work.resolver2_end generic map (k => 57)
    port map (pin => q(q'low), heard => h(3));
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver2_pkg.all;

entity resolver2 is end entity;

architecture test of resolver2 is
  constant N : integer := 74;   -- Ends in pairs: 2k, 2k + 1
  signal h : int_vec(0 to N - 1) := (others => -1);

  signal v : std_logic_vector(7 downto 0);
  alias top2 : std_logic_vector(1 downto 0) is v(7 downto 6);
  signal w : std_logic_vector(0 to 7);
  constant K : int_vec(0 to 1) := (2, 3);
  signal r : rec_t;
  signal ra : rec_vec(0 to 2);
  signal m : slv_arr(0 to 2);
  signal x : mat(0 to 1, 0 to 2);
  signal s1 : std_logic_vector(0 to 0);
  signal v2, u, vm, vq, ux, vc, vu, uy, vx, vh : std_logic_vector(3 downto 0);
  signal rq : rec_t;
  package pa is new work.resolver2_gp generic map (n => 1);
  package pb is new work.resolver2_gp generic map (n => 1);
  alias top3 : std_logic_vector(1 downto 0) is vq(3 downto 2);
  signal v8 : std_logic_vector(7 downto 0);
  alias hi : std_logic_vector(3 downto 0) is v8(7 downto 4);

  -- An index that only running the design gives: nvc does not fold a
  -- call of a function of an architecture
  function f (i : integer) return integer is
  begin
    return i + 4;
  end function;

  -- An instance of the package whose signal has a bound of that kind,
  -- and a signal of the architecture of the same name with other bounds
  signal s : std_logic_vector(8 to 11);
  package pq is new work.resolver2_gp generic map (n => f(-3));
begin

  -- Slices: as they are, through an alias, by a constant
  e0: entity work.resolver2_end2 generic map (k => 0)
    port map (pin => v(1 downto 0), heard => h(0));
  e1: entity work.resolver2_end2 generic map (k => 1)
    port map (pin => v(1 downto 0), heard => h(1));
  e2: entity work.resolver2_end2 generic map (k => 2)
    port map (pin => v(7 downto 6), heard => h(2));
  e3: entity work.resolver2_end2 generic map (k => 3)
    port map (pin => top2, heard => h(3));
  e4: entity work.resolver2_end2 generic map (k => 4)
    port map (pin => v(4 downto 3), heard => h(4));
  e5: entity work.resolver2_end2 generic map (k => 5)
    port map (pin => v(LO + 1 downto LO), heard => h(5));

  -- Elements at an index by a function, by an element of a constant
  -- array, and by mod of a negative number
  g: for i in 0 to 1 generate
    a: entity work.resolver2_end generic map (k => 6 + 2 * i)
      port map (pin => w(f(i)), heard => h(6 + 2 * i));
    b: entity work.resolver2_end generic map (k => 7 + 2 * i)
      port map (pin => w(i + 4), heard => h(7 + 2 * i));
    c: entity work.resolver2_end generic map (k => 10 + 2 * i)
      port map (pin => w(K(i)), heard => h(10 + 2 * i));
    d: entity work.resolver2_end generic map (k => 11 + 2 * i)
      port map (pin => w(i + 2), heard => h(11 + 2 * i));
    e: entity work.resolver2_end generic map (k => 14 + 2 * i)
      port map (pin => w((i - 1) mod 2), heard => h(14 + 2 * i));
    f: entity work.resolver2_end generic map (k => 15 + 2 * i)
      port map (pin => w(1 - i), heard => h(15 + 2 * i));
  end generate;

  -- A field of a record, an element of a field
  e18: entity work.resolver2_end generic map (k => 18)
    port map (pin => r.a, heard => h(18));
  e19: entity work.resolver2_end generic map (k => 19)
    port map (pin => r.a, heard => h(19));
  e20: entity work.resolver2_end generic map (k => 20)
    port map (pin => r.b(2), heard => h(20));
  e21: entity work.resolver2_end generic map (k => 21)
    port map (pin => r.b(f(-2)), heard => h(21));

  -- An element of an array of records, and an element of a field of one
  e22: entity work.resolver2_endr generic map (k => 22)
    port map (pin => ra(1), heard => h(22));
  e23: entity work.resolver2_endr generic map (k => 23)
    port map (pin => ra(f(-3)), heard => h(23));
  e24: entity work.resolver2_end generic map (k => 24)
    port map (pin => ra(0).b(3), heard => h(24));
  e25: entity work.resolver2_end generic map (k => 25)
    port map (pin => ra(f(-4)).b(f(-1)), heard => h(25));

  -- An array of vectors, an array of two dimensions, a vector of one
  e26: entity work.resolver2_end generic map (k => 26)
    port map (pin => m(1)(2), heard => h(26));
  e27: entity work.resolver2_end generic map (k => 27)
    port map (pin => m(f(-3))(f(-2)), heard => h(27));
  e28: entity work.resolver2_end generic map (k => 28)
    port map (pin => x(1, 2), heard => h(28));
  e29: entity work.resolver2_end generic map (k => 29)
    port map (pin => x(f(-3), f(-2)), heard => h(29));
  e30: entity work.resolver2_end generic map (k => 30)
    port map (pin => s1(0), heard => h(30));
  e31: entity work.resolver2_end generic map (k => 31)
    port map (pin => s1(f(-4)), heard => h(31));

  -- Through a block's port that is mapped to a slice
  bs: block
    port (bp : inout std_logic_vector(1 downto 0));
    port map (bp => v2(3 downto 2));
  begin
    a: entity work.resolver2_end generic map (k => 32)
      port map (pin => bp(0), heard => h(32));
  end block;

  e33: entity work.resolver2_end generic map (k => 33)
    port map (pin => v2(2), heard => h(33));

  -- And through one that is mapped in parts
  bq: block
    port (bp : inout std_logic_vector(1 downto 0));
    port map (bp(1) => u(3), bp(0) => u(0));
  begin
    a: entity work.resolver2_end generic map (k => 34)
      port map (pin => bp(1), heard => h(34));
  end block;

  e35: entity work.resolver2_end generic map (k => 35)
    port map (pin => u(3), heard => h(35));

  -- An element of an alias of a slice
  e36: entity work.resolver2_end generic map (k => 36)
    port map (pin => hi(1), heard => h(36));
  e37: entity work.resolver2_end generic map (k => 37)
    port map (pin => v8(5), heard => h(37));

  -- Bounds by a generic that is given by a generate's parameter
  gu: for i in 1 to 1 generate
    u: entity work.resolver2_sub generic map (n => 2 * i + 4)
      port map (h => h(38 to 39));
  end generate;

  -- Bounds by a generate's parameter
  g2: for i in 1 to 2 generate
    signal w : std_logic_vector(i to 2 * i);
  begin
    a: entity work.resolver2_end generic map (k => 38 + 2 * i)
      port map (pin => w(2 * i), heard => h(38 + 2 * i));
    b: entity work.resolver2_end generic map (k => 39 + 2 * i)
      port map (pin => w(f(2 * i - 4)), heard => h(39 + 2 * i));
  end generate;

  -- Pins behind a conversion.  -1 mod 4 is 3
  gm: for i in 0 to 0 generate
    a: entity work.resolver2_endo generic map (k => 44)
      port map (std_logic_vector(pin) => vm((i - 1) mod 4 downto 2),
                heard => h(44));
    b: entity work.resolver2_endo generic map (k => 45)
      port map (std_logic_vector(pin) => vm(3 downto 2), heard => h(45));
  end generate;

  -- A plain pin on a slice, and a pin behind a conversion on an alias of
  -- that slice
  e46: entity work.resolver2_end2 generic map (k => 46)
    port map (pin => vq(3 downto 2), heard => h(46));
  e47: entity work.resolver2_endo generic map (k => 47)
    port map (std_logic_vector(pin) => top3, heard => h(47));

  -- Pins of two scalars on a block's port that is mapped in parts to
  -- scalars apart: no part of a signal.  The block's port is their net,
  -- and the slice outside that begins where the port does is another
  bw: block
    port (bp : inout std_logic_vector(1 downto 0));
    port map (bp(1) => ux(3), bp(0) => ux(0));
  begin
    a: entity work.resolver2_end2 generic map (k => 48)
      port map (pin => bp, heard => h(48));
    b: entity work.resolver2_end2 generic map (k => 49)
      port map (pin => bp, heard => h(49));
  end block;

  e50: entity work.resolver2_end2 generic map (k => 50)
    port map (pin => ux(3 downto 2), heard => h(50));
  e51: entity work.resolver2_end2 generic map (k => 51)
    port map (pin => ux(3 downto 2), heard => h(51));

  -- A plain pin on a slice, and one behind a conversion function on the
  -- same slice with a bound that only running the design gives
  e52: entity work.resolver2_end2 generic map (k => 52)
    port map (pin => vc(1 downto 0), heard => h(52));
  e53: entity work.resolver2_endo generic map (k => 53)
    port map (to_slv(pin) => vc(f(-3) downto 0), heard => h(53));

  -- The two ends of a port without bounds of its own
  uq: entity work.resolver2_unc
    port map (q => vu, h => h(54 to 57));

  -- The signals of two instances of one package
  e58: entity work.resolver2_end generic map (k => 58)
    port map (pin => pa.s(0), heard => h(58));
  e59: entity work.resolver2_end generic map (k => 59)
    port map (pin => pa.s(0), heard => h(59));
  e60: entity work.resolver2_end generic map (k => 60)
    port map (pin => pb.s(0), heard => h(60));
  e61: entity work.resolver2_end generic map (k => 61)
    port map (pin => pb.s(0), heard => h(61));

  -- Pins of two scalars on a block's port whose first part is mapped
  -- through conversions: what that part is converted to is not what the
  -- port is
  bx: block
    port (bp : inout std_logic_vector(1 downto 0));
    port map (to_x01(bp(1)) => to_x01(uy(3)), bp(0) => uy(0));
  begin
    a: entity work.resolver2_end2 generic map (k => 62)
      port map (pin => bp, heard => h(62));
    b: entity work.resolver2_end2 generic map (k => 63)
      port map (pin => bp, heard => h(63));
  end block;

  e64: entity work.resolver2_end generic map (k => 64)
    port map (pin => uy(3), heard => h(64));
  e65: entity work.resolver2_end generic map (k => 65)
    port map (pin => uy(3), heard => h(65));

  -- A part of a field of a block's record port that is mapped field by
  -- field
  bf: block
    port (rf : inout rec_t);
    port map (rf.a => rq.a, rf.b => rq.b);
  begin
    a: entity work.resolver2_end generic map (k => 66)
      port map (pin => rf.b(2), heard => h(66));
  end block;

  e67: entity work.resolver2_end generic map (k => 67)
    port map (pin => rq.b(2), heard => h(67));

  -- All of a block's port that is mapped through conversion functions
  bv: block
    port (xp : inout std_logic_vector(1 downto 0));
    port map (to_x01(xp) => to_x01(vx(3 downto 2)));
  begin
    a: entity work.resolver2_end2 generic map (k => 68)
      port map (pin => xp, heard => h(68));
  end block;

  e69: entity work.resolver2_end2 generic map (k => 69)
    port map (pin => vx(3 downto 2), heard => h(69));

  -- The signal of the package instance whose bounds only the run time has
  e70: entity work.resolver2_end generic map (k => 70)
    port map (pin => pq.s(0), heard => h(70));
  e71: entity work.resolver2_end generic map (k => 71)
    port map (pin => pq.s(0), heard => h(71));

  -- A part of a block's port, after something in the block has read the
  -- port through a conversion function
  bh: block
    port (bp : inout std_logic_vector(3 downto 0));
    port map (bp => vh);
  begin
    c: entity work.resolver2_in4 port map (x => to_x01(bp));
    a: entity work.resolver2_end generic map (k => 72)
      port map (pin => bp(1), heard => h(72));
  end block;

  e73: entity work.resolver2_end generic map (k => 73)
    port map (pin => vh(1), heard => h(73));

  check: process
    variable want, bad : integer := 0;
  begin
    wait for 1 ns;
    for k in h'range loop
      if k mod 2 = 0 then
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
use work.resolver2_pkg.all;

entity resolver2_warn is end entity;

architecture test of resolver2_warn is
  signal v : std_logic_vector(3 downto 0);
  signal rv, rv2 : rec2_vec(0 to 1);
  alias rs : rec2_vec(0 to 0) is rv2(1 to 1);
  signal h : int_vec(0 to 7) := (others => -1);

  -- An index that only running the design gives: nvc does not fold a
  -- call of a function of an architecture
  function f (i : integer) return integer is
  begin
    return i + 4;
  end function;
begin
  -- A wire on a slice and a wire on an element of it
  a: entity work.resolver2_end2 generic map (k => 0)
    port map (pin => v(1 downto 0), heard => h(0));
  b: entity work.resolver2_end2 generic map (k => 1)
    port map (pin => v(1 downto 0), heard => h(1));
  c: entity work.resolver2_end generic map (k => 2)
    port map (pin => v(0), heard => h(2));
  d: entity work.resolver2_end generic map (k => 3)
    port map (pin => v(0), heard => h(3));

  -- Pins behind a conversion to a record: what the kernel joined them to
  -- is two signals, no part of one.  The actual as written does not say
  -- which element is meant
  e: entity work.resolver2_endo generic map (k => 4)
    port map (to_rec2(pin) => rv(f(-4)), heard => h(4));
  f1: entity work.resolver2_endo generic map (k => 5)
    port map (to_rec2(pin) => rv(f(-4)), heard => h(5));

  -- And here it leads to no name: an element of an alias of a slice
  g: entity work.resolver2_endo generic map (k => 6)
    port map (to_rec2(pin) => rs(0), heard => h(6));
  i: entity work.resolver2_endo generic map (k => 7)
    port map (to_rec2(pin) => rs(0), heard => h(7));
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver2_pkg.all;

entity resolver2_tran is end entity;

architecture test of resolver2_tran is
  signal src, dst : std_logic_vector(0 to 13);
  signal mid : std_logic_vector(0 to 7);
  signal ring : std_logic_vector(0 to 3);
  signal r : rec_vec(0 to 1);
  signal bm : std_logic_vector(3 downto 0);

  -- An index that only running the design gives: nvc does not fold a
  -- call of a function of an architecture
  function f (i : integer) return integer is
  begin
    return i + 4;
  end function;
begin
  src <= "10110011011010";

  -- The middle wire at an index by a function on one side
  g: for i in 0 to 3 generate
    t1: entity sv2vhdl.sv_tran port map (a => src(i), b => mid(f(i)));
    t2: entity sv2vhdl.sv_tran port map (a => mid(i + 4), b => dst(i));
  end generate;

  -- At an index that wraps
  gr: for i in 0 to 3 generate
    t1: entity sv2vhdl.sv_tran
      port map (a => src(4 + i), b => ring((i - 1) mod 4));
    t2: entity sv2vhdl.sv_tran
      port map (a => ring((i + 3) mod 4), b => dst(4 + i));
  end generate;

  -- A field of an element of an array of records, an element of a field
  gf: for i in 0 to 1 generate
    t1: entity sv2vhdl.sv_tran
      port map (a => src(8 + i), b => r(f(i - 4)).a);
    t2: entity sv2vhdl.sv_tran
      port map (a => r(i).a, b => dst(8 + i));
    t3: entity sv2vhdl.sv_tran
      port map (a => src(10 + i), b => r(f(i - 4)).b(f(i - 3)));
    t4: entity sv2vhdl.sv_tran
      port map (a => r(i).b(i + 1), b => dst(10 + i));
  end generate;

  -- Through a block's port that is mapped to a slice
  t5: entity sv2vhdl.sv_tran port map (a => src(12), b => bm(3));
  t6: entity sv2vhdl.sv_tran port map (a => src(13), b => bm(2));

  bs: block
    port (m : inout std_logic_vector(1 downto 0));
    port map (m => bm(3 downto 2));
  begin
    t7: entity sv2vhdl.sv_tran port map (a => m(1), b => dst(12));
    t8: entity sv2vhdl.sv_tran port map (a => m(0), b => dst(13));
  end block;

  check: process
  begin
    wait for 1 ns;
    assert dst = "10110011011010"
      report "the chains are not apart: dst = " & to_string(dst)
      severity failure;
    report "PASSED every chain passes its own value";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver2_pkg.all;

-- Switches on two elements of a port that is an array without bounds of
-- vectors without bounds: nvc has no name for either from the port map
-- of the switch, and both are spelled alike.  Their nets are those of what
-- the port is mapped to, which has bounds and a name for each element
-- (resolver3.sh: a port of any mode passes its net on)
entity resolver2_apart_sub is
  port (aa : out slv_arr2);
end entity;

architecture a of resolver2_apart_sub is
  signal sl, sr, dl, dr : std_logic;
begin
  sl <= '1';
  sr <= '0';

  l1: entity sv2vhdl.sv_tran port map (a => sl, b => aa(aa'left)(1));
  l2: entity sv2vhdl.sv_tran port map (a => aa(aa'left)(1), b => dl);
  r1: entity sv2vhdl.sv_tran port map (a => sr, b => aa(aa'right)(1));
  r2: entity sv2vhdl.sv_tran port map (a => aa(aa'right)(1), b => dr);

  check: process
  begin
    wait for 1 ns;
    assert dl /= 'X' and dr /= 'X'
      report "the two wires are shorted: dl = " & std_logic'image(dl)
        & " dr = " & std_logic'image(dr)
      severity failure;
    report "PASSED the two wires are not shorted";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver2_pkg.all;

entity resolver2_apart is end entity;

architecture test of resolver2_apart is
  signal m : slv_arr2(0 to 1)(3 downto 0);
begin
  u: entity work.resolver2_apart_sub port map (aa => m);
end architecture;

library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;

-- Arrays of logic3d under names that do not say so
package resolver2_l3 is
  type myvec is array (natural range <>) of logic3d;
  type grid is array (natural range <>, natural range <>) of logic3d;
end package;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use work.resolver2_l3.all;

entity resolver2_l3d is end entity;

architecture test of resolver2_l3d is
  signal src, dq, dx : logic3d;
  signal q : myvec(1 downto 0);
  signal x : grid(0 to 1, 0 to 1);
begin
  src <= L3D_1;

  -- The name of the net leads to its signal
  q1: entity sv2vhdl.sv_tran port map (a => src, b => q(1));
  q2: entity sv2vhdl.sv_tran port map (a => q(1), b => dq);

  -- And here it does not: what the ends are joined to does
  x1: entity sv2vhdl.sv_tran port map (a => src, b => x(1, 1));
  x2: entity sv2vhdl.sv_tran port map (a => x(1, 1), b => dx);

  check: process
  begin
    wait for 1 ns;
    assert q(1) = L3D_1 and dq = L3D_1 and x(1, 1) = L3D_1 and dx = L3D_1
      report "not the value that was sent: q(1) = " & integer'image(q(1))
        & " dq = " & integer'image(dq) & " x(1, 1) = "
        & integer'image(x(1, 1)) & " dx = " & integer'image(dx)
      severity failure;
    report "PASSED every wire is of the kind of its scalars";
    wait;
  end process;
end architecture;
EOF

nvc --std=2040 -a test.vhd

# Type-resolved nets: a 1 fs run in which the plugin writes the resolvers,
# then the design with its resolvers
rm -rf gen
mkdir gen
nvc --std=2040 -e resolver2
NVC_RESOLVER_DIR=$PWD/gen NVC_RCMODE=none \
  nvc --std=2040 -r --stop-time=1fs --load=$plugin resolver2 >pre.txt 2>&1 \
  || { cat pre.txt; exit 1; }
grep -- "--- Net: \|Warning" pre.txt
# 37 wires: each a net of two ends and the signal it is a part of
[ $(grep -c -- "--- Net: " pre.txt) = 37 ]
[ $(grep -c -- "--- Net: .*  (3 endpoints)" pre.txt) = 37 ]
grep -q -- "--- Net: .resolver2.v(7 downto 6) " pre.txt
grep -q -- "--- Net: .resolver2.v(4 downto 3) " pre.txt
grep -q -- "--- Net: .resolver2.w(5) " pre.txt
grep -q -- "--- Net: .resolver2.w(3) " pre.txt
grep -q -- "--- Net: .resolver2.w(0) " pre.txt
grep -q -- "--- Net: .resolver2.r.b(2) " pre.txt
grep -q -- "--- Net: .resolver2.ra(1) " pre.txt
grep -q -- "--- Net: .resolver2.ra(0).b(3) " pre.txt
grep -q -- "--- Net: .resolver2.m(1)(2) " pre.txt
grep -q -- "--- Net: .resolver2.x(1,2) " pre.txt
grep -q -- "--- Net: .resolver2.s1(0) " pre.txt
grep -q -- "--- Net: .resolver2.v2(2) " pre.txt
grep -q -- "--- Net: .resolver2.u(3) " pre.txt
grep -q -- "--- Net: .resolver2.v8(5) " pre.txt
grep -q -- "--- Net: .resolver2.gu(1).u.w(7) " pre.txt
grep -q -- "--- Net: .resolver2.g2(2).w(4) " pre.txt
grep -q -- "--- Net: .resolver2.vm(3 downto 2) " pre.txt
grep -q -- "--- Net: .resolver2.vq(3 downto 2) " pre.txt
grep -q -- "--- Net: .resolver2.bw.bp " pre.txt
grep -q -- "--- Net: .resolver2.ux(3 downto 2) " pre.txt
grep -q -- "--- Net: .resolver2.vc(1 downto 0) " pre.txt
# (the port of the entity is of mode inout: its net is that of the signal it
# is mapped to, which is reached through the port)
grep -q -- "--- Net: .resolver2.vu(3) " pre.txt
grep -q -- "--- Net: .resolver2.vu(0) " pre.txt
grep -q -- "  through: .resolver2.uq.q(3)" pre.txt
grep -q -- "  through: .resolver2.uq.q(0)" pre.txt
grep -q -- "--- Net: .resolver2.pa.s(0) " pre.txt
grep -q -- "--- Net: .resolver2.pb.s(0) " pre.txt
grep -q -- "--- Net: .resolver2.bx.bp " pre.txt
grep -q -- "--- Net: .resolver2.uy(3) " pre.txt
grep -q -- "--- Net: .resolver2.rq.b(2) " pre.txt
grep -q -- "--- Net: .resolver2.vx(3 downto 2) " pre.txt
grep -q -- "--- Net: .resolver2.pq.s(0) " pre.txt
grep -q -- "--- Net: .resolver2.vh(1) " pre.txt
# The actual as it is spelled: a mod in a bound evaluated, and a generic
# that the instance is given by an expression of a generate's parameter
grep -q "portmap: PIN=VM(3 downto 2);HEARD=H(44)" pre.txt
grep -q "portmap: PIN=W(7);HEARD=H(0)" pre.txt
# Nothing to warn of here
if grep -q "Warning: resolver" pre.txt; then exit 1; fi
nvc --std=2040 -a $(ls gen/*.vhd | grep -v _wrapper.vhd) gen/*_wrapper.vhd
nvc --std=2040 -e resolved_resolver2 -r 2>&1 | tee log.txt
grep -q "PASSED every end hears its partner alone" log.txt

# What the plugin has to say: of two nets that share a scalar, and of
# each pin that is on a net by the spelling of its actual, because the
# name nvc has for the net does not say which part is meant (two pins) or
# because it has none (two more)
rm -rf gen
mkdir gen
nvc --std=2040 -e resolver2_warn
NVC_RESOLVER_DIR=$PWD/gen NVC_RCMODE=none \
  nvc --std=2040 -r --stop-time=1fs --load=$plugin resolver2_warn \
  >warn.txt 2>&1 || { cat warn.txt; exit 1; }
grep "Warning: resolver" warn.txt
[ $(grep -c "Warning: resolver" warn.txt) = 5 ]
grep -q "nets .resolver2_warn.v(1 downto 0) and .resolver2_warn.v(0) share scalars of one signal" warn.txt
[ $(grep -c "the actual of .resolver2_warn.*.pin is rv(?), of which nvc cannot tell the part" warn.txt) = 2 ]
[ $(grep -c "nvc cannot tell what the actual rs(0) of .resolver2_warn.*.pin is a part of" warn.txt) = 2 ]

# Switch nets: the plugin hands them to the kernel's solver for the run
nvc --std=2040 -e resolver2_tran
nvc --std=2040 -r --stop-time=10ns --load=$plugin resolver2_tran >run.txt 2>&1 \
  || { cat run.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning" run.txt
grep -q "kernel solver took 42 net(s), 0 declined" run.txt
grep -q "PASSED every chain passes its own value" run.txt
if grep -q "Warning: resolver" run.txt; then exit 1; fi

# Two wires that are one net by their spelling in the port maps of the
# switches on them: they are the nets of two elements of the signal that
# their module's port is mapped to
nvc --std=2040 -e resolver2_apart
nvc --std=2040 -r --stop-time=10ns --load=$plugin resolver2_apart \
  >apart.txt 2>&1 || { cat apart.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning" apart.txt
if grep -q "Warning: resolver\|kernel declined" apart.txt; then exit 1; fi
grep -q "kernel solver took 6 net(s), 0 declined" apart.txt
grep -q -- "--- Net: .resolver2_apart.m(0)(1)  (3 endpoints)" apart.txt
grep -q -- "--- Net: .resolver2_apart.m(1)(1)  (3 endpoints)" apart.txt
grep -q "PASSED the two wires are not shorted" apart.txt

# Wires of logic3d in arrays that are not called so.  A switch's pins are
# std_logic ports, and an nvc that is built with its assertions on does not
# elaborate one on a logic3d signal (x_map_signal wants the scalars of the
# two of one size): there is nothing to test then
if nvc --std=2040 -e resolver2_l3d >l3d_elab.txt 2>&1; then
  nvc --std=2040 -r --stop-time=10ns --load=$plugin resolver2_l3d \
    >l3d.txt 2>&1 || { cat l3d.txt; exit 1; }
  grep "kernel solver took\|kernel declined\|PASSED\|Warning" l3d.txt
  grep -q "kernel solver took 5 net(s), 0 declined" l3d.txt
  grep -q "PASSED every wire is of the kind of its scalars" l3d.txt
elif grep -q "x_map_signal: Assertion .src_n->size == dst_n->size" l3d_elab.txt; then
  echo "switches on logic3d signals are not elaborated by this build"
else
  cat l3d_elab.txt
  exit 1
fi
