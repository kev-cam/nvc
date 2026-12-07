set -xe

pwd
which nvc

# Regression for the sv2vhdl resolver plugin and the kernel's net solver:
# shorts.
#
# No delay.  A short (sv_alias) is no switch: the wires on its two ends are
# one wire.  As two nets with a process between them, which is all that the
# short's architecture can be, a value took a cycle to cross each short, and
# a driver that was handed over from one side to the other in one cycle (as
# two blocking assignments do) left both sides at the value in between for
# that cycle: an event, and an edge, on a wire that did not move.  The plugin
# now takes the nets on the two ends of a short for one net.  It hands them
# to the resolver generator as one net; in the kernel's solver each stays
# the wire that it is, and the short is a thing of its own between two
# wires.  The solver's nets are made of the wires by the shorts that there
# are: what drives one wire is on the others in the same cycle.
#
# Hot plug.  Because a short is a thing of its own, it can be taken out and
# put in while the simulation runs (sv2vhdl.sv_net_pkg.sv_net_short, or
# nvc_vhpi_stitch_short from a plugin): a board plugged in, a pin routed to
# another net, an ideal wire replaced by what a back-annotation says of it
# and put back.  The short is there, or gone, in the cycle after the call,
# as a signal that a process assigns to has its value; all that changes in
# one cycle changes at once, so a pin that is moved from one net to another
# is never on neither.  A signal that is on no net (no switch, no short, no
# pin on it) becomes a wire with its first short, if it is one scalar of
# std_ulogic or of logic3d.  The groups of switches that are in parallel
# are the kernel's own now, and follow the nets: two switches from two
# wires to a third are in parallel once a short joins the two, and a switch
# across a short is nothing while the short is there.
#
# The designs, in the tops that they are run in.  resolver5_short: a chain
# of shorts, a handover across one, what a process sees when it first runs,
# wires without a resolution function.  resolver5_kinds: a short between a
# wire of std_logic and one of logic3d, and between two of logic3d.
# resolver5_topo: switches on both sides of a short, a short with an end
# left open, shorts in a ring, two switches made parallel by a short, a
# switch across a short, forty wires in a star and a chain, two vectors bit
# by bit.  resolver5_mod: a short inside a module, wires that ports of mode
# out drive, strengths.  resolver5_plug: the short of an instance taken out
# and put back, signals with no pin on them, counting, a short put in at
# the start, what is no net, scalars of a vector, the names of a wire.
# resolver5_when: the cycle in which a short is there.  resolver5_route: a
# short across a switch, switches made parallel and parted, a pin moved
# from one net to another, an ideal wire replaced by a delay, 63 shorts in
# one cycle, nets that a change elsewhere does not touch, the short of an
# instance between two switches taken out.  resolver5_port: by the
# names of ports, a net that ends at a port, such a net shorted to what its
# port is mapped to, what a port's function goes into when the net is
# deeper than the port, a force, wires that modules drive.  resolver5_more:
# a short between two switches taken out under a driver, a driver handed
# over between wires that a process drives and between a signal at the top
# and a wire three modules down, what a port's function goes into through
# a second function, a switch across a short that is taken out.
# resolver5_review, what a review found: a switch across a short is
# nothing, shorts by the names of a cell's pins, a port of mode out with
# nothing but a short on it, a field of a record and an element of a
# matrix, a wire without a driver forced and released, scalars of a vector
# of logic3d, the strength of a net by any name, a signal made a wire as
# its port changes, a net parted from what its port is mapped to, two
# shorts between the same two wires, a net that ends at a port two modules
# above its switch from the start, signals forced in the cycle in which
# what goes into them changes (resolver5_frcconv, by itself), a short
# between wires with names longer than the plugin keeps, a short by one
# scalar of a port that is mapped in parts and by an open port, the
# strength of a net by a port's name, a short put in and taken out in one
# go, a port of mode inout that is mapped through a function of the port
# only, a short by one scalar of a port that is mapped in slices.
# resolver5_parted: a short across a switch taken out as the driver
# changes, with drivers on one wire and on both; two shorts across two
# switches in a row taken out in one step; a short between the outer two
# of three wires in a row.  resolver5_chain, resolver5_beside and
# resolver5_iochain, in files of their own: how often the kernel calculates
# a bus above, and beside, a net.  And five tops of one design each:
# resolver5_swring (a ring of switches that a short closes), resolver5_decl
# (a wire that the solver does not take), resolver5_early and
# resolver5_warn (what is said of a short that is not put in),
# resolver5_osc (a ring without a delay: the run ends).  resolver5_sum, in
# a file of its own: a short between two wires of a net that is resolved by
# its type, which its generated resolver makes one net of.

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

package resolver5_pkg is
  -- What a design found: a line for each thing that is wrong, and
  -- "PASSED <name>" at the end if nothing was
  type tally is protected
    procedure check (ok : boolean; what : string);
    procedure done (name : string);
  end protected;

  -- Something that a function in a port map did, or is to do
  type flag is protected
    procedure set (v : boolean);
    impure function get return boolean;
  end protected;

  -- A value of std_logic as its character
  function chr (v : std_logic) return character;

  -- Other spellings of the name of a net: ".a.b" as "a.b", as ":a:b", and
  -- in capitals
  function nodot (s : string) return string;
  function colons (s : string) return string;
  function upper (s : string) return string;

  -- Functions of the designer's in port maps: one that leaves the value as
  -- it is, one that inverts, and two between std_logic and an integer
  function same (v : std_logic) return std_logic;
  function inv01 (v : std_logic) return std_logic;
  function to_i (v : std_logic) return integer;
  function to_sl (i : integer) return std_logic;

  type rec_t is record
    f, g : std_logic;
  end record;
  type mat_t is array (0 to 1, 0 to 2) of std_logic;
end package;

package body resolver5_pkg is
  type tally is protected body
    variable wrong : natural := 0;

    procedure check (ok : boolean; what : string) is
    begin
      if not ok then
        report "WRONG  " & what;
        wrong := wrong + 1;
      end if;
    end procedure;

    procedure done (name : string) is
    begin
      if wrong = 0 then
        report "PASSED " & name;
      else
        report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
      end if;
    end procedure;
  end protected body;

  type flag is protected body
    variable f : boolean := false;

    procedure set (v : boolean) is
    begin
      f := v;
    end procedure;

    impure function get return boolean is
    begin
      return f;
    end function;
  end protected body;

  function chr (v : std_logic) return character is
  begin
    return std_logic'image(v)(2);
  end function;

  function nodot (s : string) return string is
    alias a : string(1 to s'length) is s;
  begin
    if a'length > 0 and a(1) = '.' then
      return a(2 to a'length);
    end if;
    return a;
  end function;

  function colons (s : string) return string is
    variable r : string(1 to s'length) := s;
  begin
    for i in r'range loop
      if r(i) = '.' then
        r(i) := ':';
      end if;
    end loop;
    return r;
  end function;

  function upper (s : string) return string is
    variable r : string(1 to s'length) := s;
  begin
    for i in r'range loop
      if r(i) >= 'a' and r(i) <= 'z' then
        r(i) := character'val(character'pos(r(i)) - 32);
      end if;
    end loop;
    return r;
  end function;

  function same (v : std_logic) return std_logic is
  begin
    return v;
  end function;

  function inv01 (v : std_logic) return std_logic is
  begin
    if v = '0' or v = 'L' then
      return '1';
    else
      return '0';
    end if;
  end function;

  function to_i (v : std_logic) return integer is
  begin
    if v = '1' then
      return 1;
    else
      return 0;
    end if;
  end function;

  function to_sl (i : integer) return std_logic is
  begin
    if i = 1 then
      return '1';
    else
      return '0';
    end if;
  end function;
end package body;


------------------------------------------------------------------------
-- Shorts that are in the design
------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_chain is
    generic (path : string := ".resolver5_chain");
end entity;

architecture test of resolver5_chain is
    signal n0, n1, n2, n3 : std_logic;
    signal d : std_logic := 'Z';
    signal late : natural := 0;
    signal ev3 : natural := 0;
    shared variable t : tally;
begin
    n0 <= d;
    s1: entity sv2vhdl.sv_alias port map (a => n0, b => n1);
    s2: entity sv2vhdl.sv_alias port map (a => n1, b => n2);
    s3: entity sv2vhdl.sv_alias port map (a => n2, b => n3);

    -- When the near end has an event, the far end has the same value in that cycle
    mon: process (n0)
    begin
        if now > 0 ns and (n3 /= n0 or n1 /= n0 or n2 /= n0) then
            late <= late + 1;
        end if;
    end process;

    cnt: process (n3)
    begin
        if now > 0 ns then ev3 <= ev3 + 1; end if;
    end process;

    stim: process
    begin
        wait for 1 ns;
        t.check(n0 = 'Z' and n3 = 'Z', "chain: nothing drives: n0 n3 " & std_logic'image(n0) & std_logic'image(n3));
        d <= '1'; wait for 1 ns;
        t.check(n3 = '1' and n1 = '1' and n2 = '1', "chain: 1 at the far end");
        d <= '0'; wait for 1 ns;
        t.check(n3 = '0', "chain: 0 at the far end");
        d <= 'Z'; wait for 1 ns;
        t.check(n0 = 'Z' and n1 = 'Z' and n2 = 'Z' and n3 = 'Z', "chain: let go: " & std_logic'image(n0)
                & std_logic'image(n1) & std_logic'image(n2) & std_logic'image(n3));
        t.check(late = 0, "chain: the far end has the value in the cycle of the near end (late " & natural'image(late) & ")");
        t.check(ev3 = 3, "chain: three events at the far end, " & natural'image(ev3));
        t.done("a chain of shorts");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_hand is
    generic (path : string := ".resolver5_hand");
end entity;

architecture test of resolver5_hand is
    signal w, a : std_logic;
    signal wd, ad : std_logic := 'Z';
    signal armed : boolean := false;
    signal evw, eva : natural := 0;
    shared variable t : tally;
begin
    a <= ad;
    w <= wd;
    w <= 'L';
    sa: entity sv2vhdl.sv_alias port map (a => a, b => w);

    monw: process (w)
    begin
        if armed then evw <= evw + 1; end if;
    end process;

    mona: process (a)
    begin
        if armed then eva <= eva + 1; end if;
    end process;

    stim: process
    begin
        wait for 1 ns;
        t.check(w = 'L' and a = 'L', "hand: the weak 0 on both: " & std_logic'image(w) & std_logic'image(a));
        wd <= '1'; wait for 1 ns;
        t.check(w = '1' and a = '1', "hand: 1 on both");
        armed <= true; wait for 1 ns;
        for i in 1 to 2 loop
            wd <= 'Z'; ad <= '1'; wait for 1 ns;
            t.check(w = '1' and a = '1', "hand: handed to the other side");
            ad <= 'Z'; wd <= '1'; wait for 1 ns;
            t.check(w = '1' and a = '1', "hand: handed back");
        end loop;
        t.check(evw = 0 and eva = 0, "hand: no event on either side in four handovers: "
                & natural'image(evw) & " " & natural'image(eva));
        wd <= 'Z'; wait for 1 ns;
        t.check(w = 'L' and a = 'L', "hand: let go, the weak 0 again");
        t.done("a handover across a short");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_twokinds is
    generic (path : string := ".resolver5_twokinds");
end entity;

architecture test of resolver5_twokinds is
    signal s : std_logic;
    signal l : logic3d;
    signal sd : std_logic := 'Z';
    signal ld : logic3d := L3D_Z;
    shared variable t : tally;
begin
    s <= sd;
    l <= ld;
    sa: entity sv2vhdl.sv_alias port map (a => s, b => l);

    stim: process
    begin
        wait for 1 ns;
        sd <= '1'; wait for 1 ns;
        t.check(s = '1' and l = L3D_1, "kinds: std 1 on the logic3d wire: " & std_logic'image(s) & " " & integer'image(l));
        sd <= 'Z'; ld <= L3D_0; wait for 1 ns;
        t.check(s = '0' and l = L3D_0, "kinds: logic3d 0 on the std wire: " & std_logic'image(s) & " " & integer'image(l));
        sd <= '1'; wait for 1 ns;
        t.check(s = 'X' and l = L3D_X, "kinds: 1 against 0: " & std_logic'image(s) & " " & integer'image(l));
        sd <= 'Z'; ld <= L3D_Z; wait for 1 ns;
        t.check(s = 'Z' and l = L3D_Z, "kinds: let go: " & std_logic'image(s) & " " & integer'image(l));
        t.done("a short between two kinds of logic");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver5_link is
    port (p, q : inout std_logic);
end entity;

architecture a of resolver5_link is
begin
    s: entity sv2vhdl.sv_alias port map (a => p, b => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_inmod is
    generic (path : string := ".resolver5_inmod");
end entity;

architecture test of resolver5_inmod is
    signal x, y, z : std_logic;
    signal xd, yd, zd : std_logic := 'Z';
    signal armed : boolean := false;
    signal evy : natural := 0;
    shared variable t : tally;
begin
    x <= xd;
    y <= yd;
    z <= zd;
    u1: entity work.resolver5_link port map (p => x, q => y);
    -- both ports on one signal: the short joins the signal to itself
    u2: entity work.resolver5_link port map (p => z, q => z);

    mony: process (y)
    begin
        if armed then evy <= evy + 1; end if;
    end process;

    stim: process
    begin
        wait for 1 ns;
        xd <= '1'; wait for 1 ns;
        t.check(x = '1' and y = '1', "mod: through the module: " & std_logic'image(x) & std_logic'image(y));
        armed <= true; wait for 1 ns;
        xd <= 'Z'; yd <= '1'; wait for 1 ns;
        yd <= 'Z'; xd <= '1'; wait for 1 ns;
        t.check(evy = 0 and x = '1' and y = '1', "mod: handovers through the module, events " & natural'image(evy));
        xd <= 'Z'; wait for 1 ns;
        t.check(x = 'Z' and y = 'Z', "mod: let go: " & std_logic'image(x) & std_logic'image(y));
        zd <= '0'; wait for 1 ns;
        t.check(z = '0', "mod: a signal shorted to itself, 0: " & std_logic'image(z));
        zd <= 'Z'; wait for 1 ns;
        t.check(z = 'Z', "mod: ... let go: " & std_logic'image(z));
        t.done("a short inside a module");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_sws is
    generic (path : string := ".resolver5_sws");
end entity;

architecture test of resolver5_sws is
    signal a, b, c, d : std_logic;
    signal ad, dd : std_logic := 'Z';
    shared variable t : tally;
begin
    a <= ad;
    d <= dd;
    t1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    s:  entity sv2vhdl.sv_alias port map (a => b, b => c);
    t2: entity sv2vhdl.sv_tran port map (a => c, b => d);

    stim: process
    begin
        wait for 1 ns;
        ad <= '1'; wait for 1 ns;
        t.check(b = '1' and c = '1' and d = '1', "sw: 1 through switch, short, switch: "
                & std_logic'image(b) & std_logic'image(c) & std_logic'image(d));
        ad <= 'Z'; wait for 1 ns;
        t.check(a = 'Z' and b = 'Z' and c = 'Z' and d = 'Z', "sw: let go: "
                & std_logic'image(a) & std_logic'image(b) & std_logic'image(c) & std_logic'image(d));
        dd <= '0'; wait for 1 ns;
        t.check(a = '0' and b = '0' and c = '0', "sw: 0 the other way: "
                & std_logic'image(a) & std_logic'image(b) & std_logic'image(c));
        ad <= '1'; wait for 1 ns;
        t.check(b = 'X' and c = 'X', "sw: 1 against 0: " & std_logic'image(b) & std_logic'image(c));
        ad <= 'Z'; dd <= 'Z'; wait for 1 ns;
        t.check(a = 'Z' and b = 'Z' and c = 'Z' and d = 'Z', "sw: both let go: "
                & std_logic'image(a) & std_logic'image(b) & std_logic'image(c) & std_logic'image(d));
        t.done("switches on both sides of a short");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_open is
    generic (path : string := ".resolver5_open");
end entity;

architecture test of resolver5_open is
    signal a, b : std_logic;
    signal ad : std_logic := 'Z';
    shared variable t : tally;
begin
    a <= ad;
    b <= 'L';
    s1: entity sv2vhdl.sv_alias port map (a => a, b => open);
    s2: entity sv2vhdl.sv_alias port map (a => open, b => b);

    stim: process
    begin
        wait for 1 ns;
        ad <= '1'; wait for 1 ns;
        t.check(a = '1' and b = 'L', "open: nothing is joined: " & std_logic'image(a) & std_logic'image(b));
        ad <= 'Z'; wait for 1 ns;
        t.check(a = 'Z' and b = 'L', "open: let go: " & std_logic'image(a) & std_logic'image(b));
        t.done("shorts with an end left open");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_ring is
    generic (path : string := ".resolver5_ring");
end entity;

architecture test of resolver5_ring is
    signal a, b, c : std_logic;
    signal ad, cd : std_logic := 'Z';
    shared variable t : tally;
begin
    a <= ad;
    c <= cd;
    s1: entity sv2vhdl.sv_alias port map (a => a, b => b);
    s2: entity sv2vhdl.sv_alias port map (a => b, b => c);
    s3: entity sv2vhdl.sv_alias port map (a => c, b => a);
    -- twice between the same two
    s4: entity sv2vhdl.sv_alias port map (a => a, b => b);

    stim: process
    begin
        wait for 1 ns;
        ad <= '1'; wait for 1 ns;
        t.check(a = '1' and b = '1' and c = '1', "ring: 1 all round");
        ad <= 'Z'; wait for 1 ns;
        t.check(a = 'Z' and b = 'Z' and c = 'Z', "ring: nothing stays: "
                & std_logic'image(a) & std_logic'image(b) & std_logic'image(c));
        cd <= '0'; wait for 1 ns;
        t.check(a = '0' and b = '0' and c = '0', "ring: 0 all round");
        cd <= 'Z'; wait for 1 ns;
        t.check(a = 'Z' and b = 'Z' and c = 'Z', "ring: nothing stays again");
        t.done("shorts in a ring");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_par is
    generic (path : string := ".resolver5_par");
end entity;

architecture test of resolver5_par is
    signal a1, a2, b : std_logic;
    signal a1d, bd : std_logic := 'Z';
    shared variable t : tally;
begin
    a1 <= a1d;
    b <= bd;
    t1: entity sv2vhdl.sv_tran port map (a => a1, b => b);
    t2: entity sv2vhdl.sv_tran port map (a => a2, b => b);
    s:  entity sv2vhdl.sv_alias port map (a => a1, b => a2);

    stim: process
    begin
        wait for 1 ns;
        a1d <= '1'; wait for 1 ns;
        t.check(a2 = '1' and b = '1', "par: 1 from one wire: " & std_logic'image(a2) & std_logic'image(b));
        a1d <= 'Z'; wait for 1 ns;
        t.check(a1 = 'Z' and a2 = 'Z' and b = 'Z', "par: nothing goes round the two switches: "
                & std_logic'image(a1) & std_logic'image(a2) & std_logic'image(b));
        bd <= '0'; wait for 1 ns;
        t.check(a1 = '0' and a2 = '0', "par: 0 from the third net: " & std_logic'image(a1) & std_logic'image(a2));
        bd <= 'Z'; wait for 1 ns;
        t.check(a1 = 'Z' and a2 = 'Z' and b = 'Z', "par: nothing stays again: "
                & std_logic'image(a1) & std_logic'image(a2) & std_logic'image(b));
        t.done("two switches made parallel by a short");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_across is
    generic (path : string := ".resolver5_across");
end entity;

architecture test of resolver5_across is
    signal a, b : std_logic;
    signal ad, bd : std_logic := 'Z';
    shared variable t : tally;
begin
    a <= ad;
    b <= bd;
    t1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    s:  entity sv2vhdl.sv_alias port map (a => a, b => b);

    stim: process
    begin
        wait for 1 ns;
        ad <= '1'; wait for 1 ns;
        t.check(a = '1' and b = '1', "across: 1 on both");
        ad <= 'Z'; wait for 1 ns;
        t.check(a = 'Z' and b = 'Z', "across: nothing stays: " & std_logic'image(a) & std_logic'image(b));
        bd <= '0'; wait for 1 ns;
        t.check(a = '0' and b = '0', "across: 0 from the other side");
        bd <= 'Z'; wait for 1 ns;
        t.check(a = 'Z' and b = 'Z', "across: nothing stays again: " & std_logic'image(a) & std_logic'image(b));
        t.done("a switch across a short");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Shorts in the design: strengths, vectors, modules
------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use sv2vhdl.sv_strength_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_str is
    generic (path : string := ".resolver5_str");
end entity;

architecture test of resolver5_str is
    signal a, b, c : std_logic;
    signal bd, cd : std_logic := 'Z';
    signal pu : logic3d;
    shared variable t : tally;
begin
    b <= bd;
    c <= cd;
    -- a pull-up on a, the short to b, a resistive switch from c to b
    p1: entity sv2vhdl.sv_pullup port map (y => pu);
    a <= to_std_logic(pu);
    s:  entity sv2vhdl.sv_alias port map (a => a, b => b);
    r1: entity sv2vhdl.sv_rtran port map (a => c, b => b);

    stim: process
    begin
        wait for 1 ns;
        t.check(a = 'H' and b = 'H', "str: the pull-up on both wires: " & std_logic'image(a) & std_logic'image(b));
        report "SAY str: %v of a and of b with the pull-up alone: " & sv_vstr(to_logic3d(a), path & ".a")
            & " " & sv_vstr(to_logic3d(b), path & ".b");
        t.check(sv_vstr(to_logic3d(a), path & ".a") = sv_vstr(to_logic3d(b), path & ".b"),
                "str: the strength is that of the one net, by either name");
        bd <= '0'; wait for 1 ns;
        t.check(a = '0' and b = '0', "str: a strong 0 on the other wire wins: " & std_logic'image(a) & std_logic'image(b));
        t.check(sv_vstr(to_logic3d(a), path & ".a") = "St0", "str: strong 0 by the name of the first wire: "
                & sv_vstr(to_logic3d(a), path & ".a"));
        bd <= 'Z'; wait for 1 ns;
        t.check(a = 'H' and b = 'H', "str: let go, the pull-up again");
        -- a strong 0 through the resistive switch is a pull 0, which beats the weak 1 of the pull-up.
        -- The net is at that, by either name; the wire that the pull-up drives shows it through its own
        -- resolution of the weak 1 and of the rest of the net, which std_logic has one weak level for
        cd <= '0'; wait for 1 ns;
        report "SAY str: a strong 0 through the resistive switch against the pull-up: " & std_logic'image(a)
            & std_logic'image(b) & " " & sv_vstr(to_logic3d(a), path & ".a");
        t.check(sv_vstr(to_logic3d(a), path & ".a") = "Pu0" and sv_vstr(to_logic3d(b), path & ".b") = "Pu0",
                "str: the net is at a pull 0, by either name");
        t.check(b = 'L', "str: the wire without a driver of its own shows the pull 0: " & std_logic'image(b));
        cd <= 'Z'; wait for 1 ns;
        t.check(a = 'H' and b = 'H' and c = 'H',
                "str: all let go: " & std_logic'image(a) & std_logic'image(b) & std_logic'image(c));
        t.done("strengths through a short");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_bus is
    generic (path : string := ".resolver5_bus");
end entity;

architecture test of resolver5_bus is
    signal v, w : std_logic_vector(7 downto 0);
    signal vd, wd : std_logic_vector(7 downto 0) := (others => 'Z');
    shared variable t : tally;
begin
    v <= vd;
    w <= wd;
    g: for i in 0 to 7 generate
        -- bit i of the one with bit 7 - i of the other
        s: entity sv2vhdl.sv_alias port map (a => v(i), b => w(7 - i));
    end generate;

    stim: process
    begin
        wait for 1 ns;
        vd <= "11010010"; wait for 1 ns;
        t.check(w = "01001011", "bus: mirrored onto the other vector");
        vd <= "ZZZZ0010"; wd <= "ZZZZ1010"; wait for 1 ns;
        t.check(v = "01010010" and w = "01001010", "bus: half from each side");
        vd <= (others => 'Z'); wd <= (others => 'Z'); wait for 1 ns;
        t.check(v = "ZZZZZZZZ" and w = "ZZZZZZZZ", "bus: let go");
        t.done("two vectors shorted bit by bit");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_unres is
    generic (path : string := ".resolver5_unres");
end entity;

architecture test of resolver5_unres is
    signal u1, u2 : std_ulogic;         -- no resolution function
    signal ud : std_ulogic := '1';
    signal en2 : boolean := false;
    signal evu : natural := 0;
    shared variable t : tally;
begin
    u1 <= ud;
    -- (the second wire has a driver of its own from 3 ns on only)
    drv2: process
    begin
        wait until en2;
        u2 <= '0';
        wait;
    end process;
    s: entity sv2vhdl.sv_alias port map (a => u1, b => u2);

    mon: process (u1)
    begin
        if now > 0 ns then evu <= evu + 1; end if;
    end process;

    stim: process
    begin
        wait for 1 ns;
        t.check(u1 = '1' and u2 = '1', "unres: one driver, on both: " & std_ulogic'image(u1) & std_ulogic'image(u2));
        ud <= '0'; wait for 1 ns;
        t.check(u1 = '0' and u2 = '0', "unres: follows: " & std_ulogic'image(u1) & std_ulogic'image(u2));
        ud <= '1'; wait for 1 ns;
        t.check(evu = 2, "unres: the driver's wire has its driver's events, " & natural'image(evu));
        en2 <= true; wait for 1 ns;
        t.check(u1 = 'X' and u2 = 'X', "unres: a second driver on the other wire, 1 against 0: "
                & std_ulogic'image(u1) & std_ulogic'image(u2));
        t.done("wires without a resolution function");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_init is
    generic (path : string := ".resolver5_init");
end entity;

architecture test of resolver5_init is
    signal a : std_logic := '1';
    signal b, c : std_logic;
    signal first_b, first_c : std_logic := 'U';
    shared variable t : tally;
begin
    -- a driver whose value at the start is 1
    drv: process
    begin
        a <= '1';
        wait;
    end process;
    s1: entity sv2vhdl.sv_alias port map (a => a, b => b);
    s2: entity sv2vhdl.sv_alias port map (a => b, b => c);

    -- what a process sees when it runs for the first time
    look: process
    begin
        first_b <= b;
        first_c <= c;
        wait;
    end process;

    stim: process
    begin
        wait for 1 ns;
        t.check(b = '1' and c = '1', "init: shorted to a wire that is 1 from the start");
        t.check(first_b = '1' and first_c = '1', "init: so it was when the processes first ran: "
                & std_logic'image(first_b) & std_logic'image(first_c));
        t.done("what the first execution of a process sees");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A module that drives its port of mode out, with a switch on that port to a tap
entity resolver5_cell is
    port (o : out std_logic;
          tap : inout std_logic;
          d : in std_logic);
end entity;

architecture a of resolver5_cell is
begin
    o <= d;
    t: entity sv2vhdl.sv_tran port map (a => o, b => tap);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- ... and the same two levels down
entity resolver5_cell2 is
    port (o : out std_logic;
          tap : inout std_logic;
          d : in std_logic);
end entity;

architecture a of resolver5_cell2 is
begin
    u: entity work.resolver5_cell port map (o => o, tap => tap, d => d);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_up is
    generic (path : string := ".resolver5_up");
end entity;

architecture test of resolver5_up is
    signal x, y, tx, ty : std_logic;
    signal dx, dy : std_logic := 'Z';
    signal armed : boolean := false;
    signal evx, evy, evtx, evty : natural := 0;
    shared variable t : tally;
begin
    u1: entity work.resolver5_cell  port map (o => x, tap => tx, d => dx);
    u2: entity work.resolver5_cell2 port map (o => y, tap => ty, d => dy);
    s:  entity sv2vhdl.sv_alias port map (a => x, b => y);

    mon: process (x, y, tx, ty)
    begin
        if armed then
            if x'event then evx <= evx + 1; end if;
            if y'event then evy <= evy + 1; end if;
            if tx'event then evtx <= evtx + 1; end if;
            if ty'event then evty <= evty + 1; end if;
        end if;
    end process;

    stim: process
    begin
        wait for 1 ns;
        dx <= '1'; wait for 1 ns;
        t.check(x = '1' and y = '1' and tx = '1' and ty = '1', "up: from one module on all four: "
                & std_logic'image(x) & std_logic'image(y) & std_logic'image(tx) & std_logic'image(ty));
        armed <= true; wait for 1 ns;
        -- the driver handed over between the two modules, in one cycle
        dx <= 'Z'; dy <= '1'; wait for 1 ns;
        t.check(x = '1' and y = '1' and tx = '1' and ty = '1', "up: handed to the other module");
        dy <= 'Z'; dx <= '1'; wait for 1 ns;
        t.check(x = '1' and y = '1', "up: handed back");
        t.check(evx = 0 and evy = 0, "up: no event on the two wires: " & natural'image(evx) & " " & natural'image(evy));
        report "SAY up: events on the taps behind the switches (one cycle each way is what a switch costs): "
            & natural'image(evtx) & " " & natural'image(evty);
        dx <= '0'; wait for 1 ns;
        t.check(x = '0' and y = '0' and tx = '0' and ty = '0', "up: 0 on all four");
        dy <= '1'; wait for 1 ns;
        t.check(x = 'X' and y = 'X', "up: 1 against 0: " & std_logic'image(x) & std_logic'image(y));
        dx <= 'Z'; dy <= 'Z'; wait for 1 ns;
        t.check(x = 'Z' and y = 'Z' and tx = 'Z' and ty = 'Z', "up: let go: "
                & std_logic'image(x) & std_logic'image(y) & std_logic'image(tx) & std_logic'image(ty));
        t.done("a short between wires that ports of mode out drive");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_star is
    generic (path : string := ".resolver5_star");
end entity;

architecture test of resolver5_star is
    signal hub : std_logic;
    signal spoke : std_logic_vector(0 to 19);
    signal link : std_logic_vector(0 to 19);
    signal hd : std_logic := 'Z';
    signal ld : std_logic := 'Z';
    signal late : natural := 0;
    shared variable t : tally;
begin
    hub <= hd;
    link(19) <= ld;
    star: for i in 0 to 19 generate
        s: entity sv2vhdl.sv_alias port map (a => hub, b => spoke(i));
    end generate;
    -- a chain off the last spoke
    c0: entity sv2vhdl.sv_alias port map (a => spoke(19), b => link(0));
    chain: for i in 1 to 19 generate
        s: entity sv2vhdl.sv_alias port map (a => link(i - 1), b => link(i));
    end generate;

    mon: process (hub)
    begin
        if now > 0 ns and (link(19) /= hub or spoke(7) /= hub) then late <= late + 1; end if;
    end process;

    stim: process
    begin
        wait for 1 ns;
        hd <= '1'; wait for 1 ns;
        t.check(spoke = (0 to 19 => '1') and link = (0 to 19 => '1'), "many: 1 on all forty wires");
        hd <= 'Z'; ld <= '0'; wait for 1 ns;
        t.check(hub = '0' and spoke = (0 to 19 => '0'), "many: 0 from the far end of the chain");
        ld <= 'Z'; wait for 1 ns;
        t.check(hub = 'Z' and link = (0 to 19 => 'Z'), "many: let go");
        t.check(late = 0, "many: the far wires in the cycle of the hub, late " & natural'image(late));
        t.done("one net of forty wires");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_l3d is
    generic (path : string := ".resolver5_l3d");
end entity;

architecture test of resolver5_l3d is
    signal p, q : resolved_logic3d := L3D_Z;
    signal pd, qd : logic3d := L3D_Z;
    signal armed : boolean := false;
    signal evq : natural := 0;
    shared variable t : tally;
begin
    p <= pd;
    q <= qd;
    s: entity sv2vhdl.sv_alias port map (a => p, b => q);

    mon: process (q)
    begin
        if armed then evq <= evq + 1; end if;
    end process;

    stim: process
    begin
        wait for 1 ns;
        pd <= L3D_1; wait for 1 ns;
        t.check(p = L3D_1 and q = L3D_1, "l3d: 1 on both: " & integer'image(p) & " " & integer'image(q));
        armed <= true; wait for 1 ns;
        pd <= L3D_Z; qd <= L3D_1; wait for 1 ns;
        qd <= L3D_Z; pd <= L3D_1; wait for 1 ns;
        t.check(evq = 0 and q = L3D_1, "l3d: handovers, events " & natural'image(evq));
        pd <= L3D_0; wait for 1 ns;
        t.check(p = L3D_0 and q = L3D_0, "l3d: 0 on both");
        pd <= L3D_Z; wait for 1 ns;
        t.check(p = L3D_Z and q = L3D_Z, "l3d: let go: " & integer'image(p) & " " & integer'image(q));
        t.done("a short between two wires of logic3d");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Shorts that come and go while the simulation runs
------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_out is
    generic (path : string := ".resolver5_out");
end entity;

architecture test of resolver5_out is
    signal a, w : std_logic;
    signal ad, wd : std_logic := 'Z';
    shared variable t : tally;
begin
    a <= ad;
    w <= wd;
    w <= 'L';
    sa: entity sv2vhdl.sv_alias port map (a => a, b => w);

    stim: process
    begin
        wait for 1 ns;
        ad <= '1'; wait for 1 ns;
        t.check(w = '1' and a = '1', "alias: shorted, 1 on both");
        t.check(sv_net_short(path & ".a", path & ".w", false), "alias: the short is taken out");
        wait for 1 ns;
        t.check(a = '1' and w = 'L', "alias: parted: " & std_logic'image(a) & std_logic'image(w));
        ad <= '0'; wait for 1 ns;
        t.check(a = '0' and w = 'L', "alias: parted, the driver moves: " & std_logic'image(a) & std_logic'image(w));
        t.check(not sv_net_short(path & ".a", path & ".w", false), "alias: no short left to take out");
        t.check(sv_net_short(nodot(path & ".w"), colons(path & ".a")), "alias: put back, by other spellings of the names");
        wait for 1 ns;
        t.check(a = '0' and w = '0', "alias: shorted again: " & std_logic'image(a) & std_logic'image(w));
        ad <= 'Z'; wait for 1 ns;
        t.check(a = 'L' and w = 'L', "alias: let go, the weak 0 on both: " & std_logic'image(a) & std_logic'image(w));
        t.done("the short of an instance taken out and put back");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_plain is
    generic (path : string := ".resolver5_plain");
end entity;

architecture test of resolver5_plain is
    signal x, y : std_logic;          -- y has no driver at all
    signal u : std_ulogic;            -- one driver, no resolution function
    signal xd : std_logic := '0';
    signal ud : std_ulogic := '1';
    shared variable t : tally;
begin
    x <= xd;
    u <= ud;

    stim: process
    begin
        wait for 1 ns;
        t.check(x = '0' and y = 'U', "plain: before: " & std_logic'image(x) & std_logic'image(y));
        sv_net_short(path & ".x", path & ".y");
        t.check(y = 'U', "plain: not yet in the cycle of the call: " & std_logic'image(y));
        wait for 0 ns;
        t.check(y = '0', "plain: shorted in the next cycle: " & std_logic'image(y));
        xd <= '1'; wait for 1 ns;
        t.check(y = '1', "plain: follows: " & std_logic'image(y));
        sv_net_short(path & ".x", path & ".y", false);
        wait for 1 ns;
        t.check(x = '1' and y = 'Z', "plain: parted, a wire that nothing drives: " & std_logic'image(x) & std_logic'image(y));
        -- a signal without a resolution function, against a driver
        sv_net_short(path & ".u", path & ".y");
        wait for 1 ns;
        t.check(u = '1' and y = '1', "plain: std_ulogic drives the other: " & std_ulogic'image(u) & std_logic'image(y));
        sv_net_short(path & ".x", path & ".y");
        xd <= '0'; wait for 1 ns;
        t.check(u = 'X' and y = 'X' and x = 'X', "plain: three signals, 1 against 0: "
                & std_ulogic'image(u) & std_logic'image(y) & std_logic'image(x));
        sv_net_short(path & ".u", path & ".y", false);
        wait for 1 ns;
        t.check(u = '1' and y = '0' and x = '0', "plain: the std_ulogic signal off again: "
                & std_ulogic'image(u) & std_logic'image(y) & std_logic'image(x));
        t.done("signals with no pin on them shorted");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_count is
    generic (path : string := ".resolver5_count");
end entity;

architecture test of resolver5_count is
    signal a, b : std_logic;
    signal ad : std_logic := '1';
    shared variable t : tally;
begin
    a <= ad;
    b <= 'L';

    stim: process
    begin
        wait for 1 ns;
        sv_net_short(path & ".a", path & ".b");
        sv_net_short(path & ".b", path & ".a");
        wait for 1 ns;
        t.check(b = '1', "count: shorted twice");
        sv_net_short(path & ".a", path & ".b", false);
        wait for 1 ns;
        t.check(b = '1', "count: one taken out, one left: " & std_logic'image(b));
        sv_net_short(path & ".a", path & ".b", false);
        wait for 1 ns;
        t.check(b = 'L', "count: both taken out: " & std_logic'image(b));
        t.check(not sv_net_short(path & ".a", path & ".b", false), "count: a third is not there");
        -- out and in again within one cycle: nothing moves
        sv_net_short(path & ".a", path & ".b");
        wait for 1 ns;
        sv_net_short(path & ".a", path & ".b", false);
        sv_net_short(path & ".a", path & ".b");
        wait for 1 ns;
        t.check(b = '1' and b'last_event >= 1 ns, "count: out and in in one cycle, no event: " & std_logic'image(b));
        t.done("shorts between the same two nets are counted");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_xsw is
    generic (path : string := ".resolver5_xsw");
end entity;

architecture test of resolver5_xsw is
    signal a, b : std_logic;
    signal ad, bd : std_logic := 'Z';
    signal en : std_logic := '0';
    shared variable t : tally;
begin
    a <= ad;
    b <= bd;
    t1: entity sv2vhdl.sv_tranif1 port map (a => a, b => b, ctrl => en);

    stim: process
    begin
        wait for 1 ns;
        ad <= '1'; wait for 1 ns;
        t.check(a = '1' and b = 'Z', "sw: the switch is off: " & std_logic'image(a) & std_logic'image(b));
        sv_net_short(path & ".a", path & ".b");
        wait for 1 ns;
        t.check(b = '1', "sw: a short across the switch that is off: " & std_logic'image(b));
        en <= '1'; wait for 1 ns;
        t.check(a = '1' and b = '1', "sw: the switch on as well");
        ad <= 'Z'; wait for 1 ns;
        t.check(a = 'Z' and b = 'Z', "sw: nothing stays with the short and the switch: "
                & std_logic'image(a) & std_logic'image(b));
        bd <= '0'; wait for 1 ns;
        sv_net_short(path & ".a", path & ".b", false);
        wait for 1 ns;
        t.check(a = '0' and b = '0', "sw: the short out, the switch still passes: "
                & std_logic'image(a) & std_logic'image(b));
        en <= '0'; wait for 1 ns;
        t.check(a = 'Z' and b = '0', "sw: the switch off: " & std_logic'image(a) & std_logic'image(b));
        bd <= 'Z'; en <= '1'; wait for 1 ns;
        t.check(a = 'Z' and b = 'Z', "sw: nothing stays with the switch alone: "
                & std_logic'image(a) & std_logic'image(b));
        t.done("a short across a switch comes and goes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_xpar is
    generic (path : string := ".resolver5_xpar");
end entity;

architecture test of resolver5_xpar is
    signal a1, a2, b : std_logic;
    signal a1d, a2d, bd : std_logic := 'Z';
    shared variable t : tally;
begin
    a1 <= a1d;
    a2 <= a2d;
    b <= bd;
    t1: entity sv2vhdl.sv_tran port map (a => a1, b => b);
    t2: entity sv2vhdl.sv_tran port map (a => a2, b => b);

    stim: process
    begin
        wait for 1 ns;
        a1d <= '1'; wait for 1 ns;
        t.check(a2 = '1' and b = '1', "par: through the two switches: " & std_logic'image(a2) & std_logic'image(b));
        sv_net_short(path & ".a1", path & ".a2");
        wait for 1 ns;
        t.check(a1 = '1' and a2 = '1' and b = '1', "par: shorted, still 1");
        a1d <= 'Z'; wait for 1 ns;
        t.check(a1 = 'Z' and a2 = 'Z' and b = 'Z', "par: nothing goes round the switches in parallel: "
                & std_logic'image(a1) & std_logic'image(a2) & std_logic'image(b));
        bd <= '0'; wait for 1 ns;
        t.check(a1 = '0' and a2 = '0', "par: 0 from the third net");
        bd <= 'Z'; wait for 1 ns;
        t.check(a1 = 'Z' and a2 = 'Z' and b = 'Z', "par: nothing stays: "
                & std_logic'image(a1) & std_logic'image(a2) & std_logic'image(b));
        sv_net_short(path & ".a1", path & ".a2", false);
        a2d <= '1'; wait for 1 ns;
        t.check(a1 = '1' and b = '1', "par: parted, in a row again: " & std_logic'image(a1) & std_logic'image(b));
        a2d <= 'Z'; wait for 1 ns;
        t.check(a1 = 'Z' and a2 = 'Z' and b = 'Z', "par: nothing stays in a row: "
                & std_logic'image(a1) & std_logic'image(a2) & std_logic'image(b));
        t.done("two switches made parallel by a short that comes and goes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_bad is
    generic (path : string := ".resolver5_bad");
end entity;

architecture test of resolver5_bad is
    signal a, b : std_logic := '0';
    signal i : integer := 3;
    signal v : std_logic_vector(3 downto 0) := "0101";
    signal bt : bit := '1';
    shared variable t : tally;
begin
    stim: process
    begin
        wait for 1 ns;
        t.check(not sv_net_short(path & ".a", path & ".nothing"), "bad: no such signal");
        t.check(not sv_net_short(path & ".i", path & ".a"), "bad: an integer is no net");
        t.check(not sv_net_short(path & ".a", path & ".bt"), "bad: a bit is no net");
        t.check(not sv_net_short(path & ".v", path & ".a"), "bad: a vector is not one net");
        t.check(not sv_net_short(path & ".v(7)", path & ".a"), "bad: no such element");
        t.check(not sv_net_short(path & ".a", path & ".b", false), "bad: no short to take out");
        t.check(not sv_net_short("", path & ".b"), "bad: no name");
        t.check(sv_net_short(path & ".a", path & ".a"), "bad: a net with itself is nothing, and no fault");
        wait for 1 ns;
        t.check(a = '0' and b = '0' and i = 3 and v = "0101" and bt = '1', "bad: nothing was touched");
        t.done("what is no net has no short");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_vec is
    generic (path : string := ".resolver5_vec");
end entity;

architecture test of resolver5_vec is
    signal v : std_logic_vector(3 downto 0);
    signal vd : std_logic_vector(3 downto 0) := "ZZZZ";
    signal w : std_logic;
    signal wd : std_logic := 'Z';
    shared variable t : tally;
begin
    v <= vd;
    w <= wd;

    stim: process
    begin
        wait for 1 ns;
        vd <= "0110"; wait for 1 ns;
        sv_net_short(path & ".v(2)", path & ".w");
        wait for 1 ns;
        t.check(w = '1' and v = "0110", "vec: one scalar of a vector: " & std_logic'image(w));
        sv_net_short(path & ".v(2)", path & ".w", false);
        sv_net_short(path & ".v(0)", path & ".w");
        wait for 1 ns;
        t.check(w = '0' and v = "0110", "vec: moved to another scalar: " & std_logic'image(w));
        wd <= '1'; wait for 1 ns;
        t.check(w = 'X' and v = "011X", "vec: 1 against its 0: " & std_logic'image(w));
        -- two scalars of the vector with each other
        wd <= 'Z';
        sv_net_short(path & ".v(3)", path & ".v(1)");
        wait for 1 ns;
        t.check(v = "X1X0" and w = '0', "vec: two scalars of the vector shorted, 0 against 1: "
                & std_logic'image(v(3)) & std_logic'image(v(2)) & std_logic'image(v(1)) & std_logic'image(v(0)));
        t.done("scalars of a vector");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_when is
    generic (path : string := ".resolver5_when");
end entity;

architecture test of resolver5_when is
    signal a, b, c : std_logic;
    signal ad : std_logic := '1';
    signal seen : std_logic := 'U';
    shared variable t : tally;
begin
    a <= ad;
    b <= 'L';
    sa: entity sv2vhdl.sv_alias port map (a => a, b => b);

    -- another process, in the cycle of the call
    other: process
    begin
        wait for 2 ns;
        seen <= b;
        wait;
    end process;

    -- (c is driven by this process itself: its value is there a cycle after the assignment)
    stim: process
        variable t_call : time;
    begin
        c <= '1';
        wait for 2 ns;
        sv_net_short(path & ".a", path & ".b", false);
        t.check(b = '1', "time: in the cycle of the call the short is still there");
        wait for 0 ns;
        t.check(b = 'L' and b'event and b'last_value = '1',
                "time: the cycle after, parted, with an event: " & std_logic'image(b));
        t.check(seen = '1', "time: what another process saw in the cycle of the call: " & std_logic'image(seen));
        wait for 0 ns;
        t.check(b = 'L' and not b'event, "time: and no event after that");
        wait for 1 ns;
        -- a short put in at the same time as its driver changes: the wire goes from what it was
        -- to the new value, and is never at the driver's old one
        c <= '0';
        sv_net_short(path & ".c", path & ".b");
        wait for 0 ns;
        t.check(c = '0' and b = '0' and b'event and b'last_value = 'L',
                "time: short and new value in one cycle: " & std_logic'image(c) & std_logic'image(b)
                & " before " & std_logic'image(b'last_value));
        wait for 1 ns;
        t.check(b'last_event = 1 ns, "time: no event since");
        -- a short that is changed brings the cycle in which it is worked in: nothing else is due
        t_call := now;
        sv_net_short(path & ".c", path & ".b", false);
        wait on b;
        t.check(now = t_call and b = 'L', "time: the change comes in a cycle of its own, at the time of the call: "
                & time'image(now - t_call));
        t.done("a short is there in the cycle after the call");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver5_pcell is
    port (p : inout std_logic;
          o : out std_logic);
end entity;

architecture a of resolver5_pcell is
    signal i : std_logic := 'Z';
begin
    t1: entity sv2vhdl.sv_tran port map (a => p, b => i);
    o <= '1' after 3 ns;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_byport is
    generic (path : string := ".resolver5_byport");
end entity;

architecture test of resolver5_byport is
    signal x, y, z : std_logic;
    signal xd : std_logic := 'Z';
    shared variable t : tally;
begin
    x <= xd;
    u1: entity work.resolver5_pcell port map (p => x, o => open);
    u2: entity work.resolver5_pcell port map (p => y, o => z);

    stim: process
    begin
        wait for 1 ns;
        xd <= '1'; wait for 1 ns;
        t.check(y = 'Z', "mod: two cells apart: " & std_logic'image(y));
        -- by the names of the ports inside the cells
        t.check(sv_net_short(path & ".u1.p", path & ".u2.p"), "mod: by the names of ports");
        wait for 1 ns;
        t.check(y = '1', "mod: the wires outside are one net: " & std_logic'image(y));
        -- the signal inside one cell with the wire of the other
        t.check(sv_net_short(path & ".u1.i", path & ".y"), "mod: a signal inside a cell");
        wait for 1 ns;
        t.check(y = '1' and x = '1', "mod: still 1");
        xd <= 'Z'; wait for 1 ns;
        t.check(x = 'Z' and y = 'Z', "mod: nothing stays: " & std_logic'image(x) & std_logic'image(y));
        -- the port of mode out of a cell, driven inside it, with a wire
        t.check(sv_net_short(path & ".z", path & ".y"), "mod: a signal that a port of mode out drives");
        wait for 2 ns;
        t.check(z = '1' and y = '1' and x = '1', "mod: what the cell drives is on all of it: "
                & std_logic'image(z) & std_logic'image(y) & std_logic'image(x));
        t.done("shorts by the names of ports and of signals inside modules");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_move is
    generic (path : string := ".resolver5_move");
end entity;

architecture test of resolver5_move is
    -- two drivers' nets, and a gate input that is on one of them
    signal n1, n2, pin : std_logic;
    signal d1 : std_logic := '0';
    signal d2 : std_logic := '1';
    signal q : std_logic;
    signal evq, glitch : natural := 0;
    signal arm : boolean := false;
    shared variable t : tally;
begin
    n1 <= d1;
    n2 <= d2;
    q <= not pin;       -- the gate

    monq: process (q)
    begin
        if now > 1 ns then
            evq <= evq + 1;
            if is_x(q) then glitch <= glitch + 1; end if;
        end if;
    end process;

    -- d1 has its new value one cycle before n1 has it: the shorts that are changed here are
    -- changed in the cycle in which n1 and n2 change
    mover: process (d1)
    begin
        if arm then
            sv_net_short(path & ".pin", path & ".n2", false);
            sv_net_short(path & ".pin", path & ".n1");
        end if;
    end process;

    stim: process
    begin
        sv_net_short(path & ".pin", path & ".n1");
        wait for 1 ns;
        t.check(pin = '0' and q = '1', "move: routed to the first net: " & std_logic'image(pin) & std_logic'image(q));
        wait for 1 ns;
        -- ripped up and routed to the other net, in one cycle
        sv_net_short(path & ".pin", path & ".n1", false);
        sv_net_short(path & ".pin", path & ".n2");
        wait for 1 ns;
        t.check(pin = '1' and q = '0' and n1 = '0' and n2 = '1', "move: routed to the second net: "
                & std_logic'image(pin) & std_logic'image(q));
        t.check(evq = 1 and glitch = 0, "move: one event at the gate's output, " & natural'image(evq)
                & ", none unknown, " & natural'image(glitch));
        -- and back, in the cycle in which the two nets swap their values (mover)
        arm <= true; wait for 1 ns;
        d1 <= '1'; d2 <= '0';
        wait for 1 ns;
        t.check(pin = '1' and q = '0' and evq = 1 and n1 = '1' and n2 = '0',
                "move: re-routed as the two nets swap, the pin sees no change: "
                & std_logic'image(pin) & natural'image(evq));
        t.done("a wire ripped up and routed elsewhere");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Shorts that come and go: many, a back-annotation, ports
------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_lots is
    generic (path : string := ".resolver5_lots");
end entity;

architecture test of resolver5_lots is
    signal n : std_logic_vector(0 to 63);
    signal d0, d63 : std_logic := 'Z';
    shared variable t : tally;

    function wire (i : natural) return string is
    begin
        return path & ".n(" & integer'image(i) & ")";
    end function;
begin
    n(0) <= d0;
    n(63) <= d63;

    stim: process
        variable all_ok : boolean;
    begin
        d0 <= '1';
        wait for 1 ns;
        all_ok := true;
        for i in 0 to 62 loop
            all_ok := all_ok and sv_net_short(wire(i), wire(i + 1));
        end loop;
        t.check(all_ok, "many: 63 shorts put in, in one cycle");
        wait for 1 ns;
        t.check(n = (0 to 63 => '1'), "many: one net of 64 wires");
        -- cut in the middle
        sv_net_short(wire(31), wire(32), false);
        d63 <= '0';
        wait for 1 ns;
        t.check(n(0 to 31) = (0 to 31 => '1') and n(32 to 63) = (32 to 63 => '0'), "many: cut in two");
        -- joined again elsewhere: the first wire with the last
        sv_net_short(wire(0), wire(63));
        wait for 1 ns;
        t.check(n = (0 to 63 => 'X'), "many: joined at the ends, 1 against 0");
        d63 <= 'Z';
        wait for 1 ns;
        t.check(n = (0 to 63 => '1'), "many: one driver left");
        all_ok := sv_net_short(wire(0), wire(63), false);
        for i in 0 to 62 loop
            if i /= 31 then
                all_ok := all_ok and sv_net_short(wire(i), wire(i + 1), false);
            end if;
        end loop;
        t.check(all_ok, "many: all taken out");
        wait for 1 ns;
        t.check(n(0) = '1' and n(1 to 63) = (1 to 63 => 'Z'), "many: all parted");
        t.done("many shorts in one cycle");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_spef is
    generic (path : string := ".resolver5_spef");
end entity;

architecture test of resolver5_spef is
    -- a driver's wire and a receiver's wire: one net while the wire between them is ideal
    signal drv, rcv, dly : std_logic;
    signal d : std_logic := '0';
    signal annotated : boolean := false;
    signal q : std_logic;
    signal t_d, t_q : time := 0 ns;
    signal evr, nbad : natural := 0;
    shared variable t : tally;
begin
    drv <= d;
    q <= rcv;                       -- the receiving gate

    -- the wire as a back-annotation has it, 300 ps from the driver to the receiver: the model runs all
    -- the time, and drives the receiver while the annotation is on
    dly <= transport drv after 300 ps;
    rcv <= dly when annotated else 'Z';

    stamp_d: process (drv)
    begin
        t_d <= now;
    end process;

    stamp_q: process (q)
    begin
        t_q <= now;
    end process;

    count: process (rcv)
    begin
        evr <= evr + 1;
    end process;

    -- (neither wire is ever let go or at an unknown, from the first value on)
    bad: process (drv, rcv)
    begin
        if now > 1 ns and (drv = 'X' or drv = 'Z' or rcv = 'X' or rcv = 'Z') then
            nbad <= nbad + 1;
        end if;
    end process;

    stim: process
        variable n0 : natural;
    begin
        sv_net_short(path & ".drv", path & ".rcv");
        wait for 1 ns;
        d <= '1'; wait for 1 ns;
        t.check(q = '1' and t_q = t_d, "spef: the ideal wire has no delay: " & time'image(t_q - t_d));
        -- the annotation is put on: the model gets the receiver one cycle before the short is taken out
        n0 := evr;
        annotated <= true;
        wait on annotated;
        sv_net_short(path & ".drv", path & ".rcv", false);
        wait for 100 ps;
        t.check(rcv = '1' and evr = n0, "spef: annotated, the receiver was never let go: " & std_logic'image(rcv)
                & ", events " & natural'image(evr - n0));
        wait for 900 ps;
        d <= '0'; wait for 1 ns;
        t.check(q = '0' and t_q - t_d = 300 ps, "spef: the annotated wire has its delay: " & time'image(t_q - t_d));
        -- and taken off again: the model lets go one cycle before the short is put in, so that the short
        -- is there in the cycle in which the model's driver is gone
        n0 := evr;
        annotated <= false;
        wait on annotated;
        sv_net_short(path & ".drv", path & ".rcv");
        wait for 1 ns;
        t.check(rcv = '0' and evr = n0, "spef: ideal again, no event on the receiver: " & natural'image(evr - n0));
        d <= '1'; wait for 1 ns;
        t.check(q = '1' and t_q = t_d, "spef: ideal again, no delay: " & time'image(t_q - t_d));
        -- on, and off again 100 ps after an edge of the driver, within the model's delay: the receiver
        -- goes on to the driver's value, once, and neither wire is ever at X or let go
        annotated <= true;
        wait on annotated;
        sv_net_short(path & ".drv", path & ".rcv", false);
        wait for 1 ns;
        d <= '0'; wait for 100 ps;
        t.check(drv = '0' and rcv = '1', "spef: within the delay the receiver is behind: "
                & std_logic'image(drv) & std_logic'image(rcv));
        n0 := evr;
        annotated <= false;
        wait on annotated;
        sv_net_short(path & ".drv", path & ".rcv");
        wait for 100 ps;
        t.check(rcv = '0' and drv = '0' and evr = n0 + 1 and nbad = 0,
                "spef: taken off within the delay: one event on the receiver, to the driver's value: "
                & natural'image(evr - n0) & " event(s), " & natural'image(nbad) & " at X or Z");
        wait for 1 ns;
        t.check(rcv = '0' and evr = n0 + 1 and nbad = 0, "spef: and nothing after it");
        t.done("an ideal wire replaced by a delay and put back");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_start is
    generic (path : string := ".resolver5_start");
end entity;

architecture test of resolver5_start is
    signal a : std_logic := '1';
    signal b, c : std_logic;
    signal at_start : boolean := false;
    shared variable t : tally;
begin
    drv: process
    begin
        a <= '1';
        wait;
    end process;
    sc: entity sv2vhdl.sv_alias port map (a => b, b => c);

    stim: process
    begin
        -- before any time has passed
        at_start <= sv_net_short(path & ".a", path & ".b");
        wait for 1 fs;
        t.check(at_start, "start: put in when the process first ran");
        t.check(b = '1' and c = '1', "start: there after the first cycles: " & std_logic'image(b) & std_logic'image(c));
        wait for 1 ns;
        t.check(b'last_event >= 1 ns, "start: and no event since");
        t.done("a short put in at the start");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A module whose port of mode out has a switch on it inside
entity resolver5_vo is
    port (o : out std_logic;
          x : inout std_logic;
          en, d : in std_logic);
end entity;

architecture a of resolver5_vo is
begin
    o <= d when en = '1' else 'Z';
    t: entity sv2vhdl.sv_tran port map (a => o, b => x);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_endport is
    generic (path : string := ".resolver5_endport");
end entity;

architecture test of resolver5_endport is
    signal s, x, w, y : std_logic;
    signal wd : std_logic := 'Z';
    signal en, d : std_logic := '0';
    shared variable t : tally;

    function same (v : std_logic) return std_logic is
    begin
        return v;
    end function;
begin
    w <= wd;
    -- the port is mapped through a function of the designer's: the net inside ends at the port
    u: entity work.resolver5_vo port map (same(o) => s, x => x, en => en, d => d);
    ty: entity sv2vhdl.sv_tran port map (a => w, b => y);

    stim: process
    begin
        en <= '1'; d <= '1';
        wait for 1 ns;
        t.check(s = '1' and x = '1' and w = 'Z', "port: before: " & std_logic'image(s) & std_logic'image(x) & std_logic'image(w));
        -- the net that ends at the port, with another wire
        t.check(sv_net_short(path & ".u.o", path & ".w"), "port: a net that ends at a port is a wire");
        wait for 1 ns;
        t.check(w = '1' and y = '1' and s = '1', "port: shorted to another wire: "
                & std_logic'image(w) & std_logic'image(y) & std_logic'image(s));
        en <= '0'; wd <= '0';
        wait for 1 ns;
        t.check(w = '0' and x = '0' and s = '0', "port: driven from the other wire, through the port's function too: "
                & std_logic'image(w) & std_logic'image(x) & std_logic'image(s));
        wd <= 'Z';
        wait for 1 ns;
        t.check(w = 'Z' and x = 'Z' and s = 'Z', "port: let go: "
                & std_logic'image(w) & std_logic'image(x) & std_logic'image(s));
        sv_net_short(path & ".u.o", path & ".w", false);
        en <= '1'; d <= '0';
        wait for 1 ns;
        t.check(s = '0' and x = '0' and w = 'Z', "port: parted: " & std_logic'image(s) & std_logic'image(x) & std_logic'image(w));
        t.done("a net that ends at a port, shorted");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_stay is
    generic (path : string := ".resolver5_stay");
end entity;

architecture test of resolver5_stay is
    signal a, b, c, e, f, g : std_logic;
    signal ad, ed : std_logic := '1';
    signal other_events : natural := 0;
    shared variable t : tally;
begin
    a <= ad;
    e <= ed;
    -- one net of three wires that stays, with a switch to a fourth
    s1: entity sv2vhdl.sv_alias port map (a => a, b => b);
    s2: entity sv2vhdl.sv_alias port map (a => b, b => c);
    t1: entity sv2vhdl.sv_tran port map (a => c, b => g);

    mon: process (a, b, c, g)
    begin
        if now > 1 ns then other_events <= other_events + 1; end if;
    end process;

    stim: process
    begin
        wait for 2 ns;
        -- shorts between other wires come and go
        for i in 1 to 3 loop
            sv_net_short(path & ".e", path & ".f");
            wait for 1 ns;
            t.check(f = '1', "stay: the other pair shorted");
            sv_net_short(path & ".e", path & ".f", false);
            wait for 1 ns;
        end loop;
        t.check(other_events = 0 and c = '1' and g = '1', "stay: no event on the net that was not touched, "
                & natural'image(other_events));
        -- now a wire of it is taken off, and the rest stays one net
        sv_net_short(path & ".a", path & ".b", false);
        wait for 1 ns;
        t.check(a = '1' and b = 'Z' and c = 'Z' and g = 'Z', "stay: cut off from its driver: "
                & std_logic'image(b) & std_logic'image(c) & std_logic'image(g));
        sv_net_short(path & ".e", path & ".c");
        ed <= '0';
        wait for 1 ns;
        t.check(b = '0' and c = '0' and g = '0' and a = '1', "stay: on another driver: "
                & std_logic'image(b) & std_logic'image(c) & std_logic'image(g));
        t.done("nets that a change of shorts does not touch");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver5_dcell is
    port (o : out std_logic;
          tap : inout std_logic;
          d : in std_logic);
end entity;

architecture a of resolver5_dcell is
begin
    o <= d;
    t: entity sv2vhdl.sv_tran port map (a => o, b => tap);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_drv is
    generic (path : string := ".resolver5_drv");
end entity;

architecture test of resolver5_drv is
    signal x, y, z, tx, ty, tz : std_logic;
    signal dx, dy, dz : std_logic := 'Z';
    signal armed : boolean := false;
    signal evx : natural := 0;
    shared variable t : tally;
begin
    u1: entity work.resolver5_dcell port map (o => x, tap => tx, d => dx);
    u2: entity work.resolver5_dcell port map (o => y, tap => ty, d => dy);
    u3: entity work.resolver5_dcell port map (o => z, tap => tz, d => dz);

    mon: process (x)
    begin
        if armed then evx <= evx + 1; end if;
    end process;

    stim: process
    begin
        dx <= '1';
        wait for 1 ns;
        sv_net_short(path & ".x", path & ".y");
        sv_net_short(path & ".y", path & ".z");
        wait for 1 ns;
        t.check(y = '1' and z = '1' and ty = '1' and tz = '1', "drv: three modules' wires one net: "
                & std_logic'image(y) & std_logic'image(z) & std_logic'image(ty) & std_logic'image(tz));
        armed <= true; wait for 1 ns;
        -- the driver handed round the three modules
        dx <= 'Z'; dy <= '1'; wait for 1 ns;
        dy <= 'Z'; dz <= '1'; wait for 1 ns;
        dz <= 'Z'; dx <= '1'; wait for 1 ns;
        t.check(evx = 0 and x = '1' and y = '1' and z = '1', "drv: handed round, no event: " & natural'image(evx));
        -- the middle one taken out of the net while it drives 0
        dy <= '0';
        sv_net_short(path & ".x", path & ".y", false);
        sv_net_short(path & ".y", path & ".z", false);
        sv_net_short(path & ".x", path & ".z");
        wait for 1 ns;
        t.check(x = '1' and z = '1' and y = '0' and ty = '0' and evx = 0, "drv: the middle wire off, the others never saw its 0: "
                & std_logic'image(x) & std_logic'image(z) & std_logic'image(y) & " " & natural'image(evx));
        t.done("shorts between wires that modules drive");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Shorts that come and go: the corners
------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver5_vo3 is
    port (o : out std_logic;
          x : inout std_logic;
          en, d : in std_logic);
end entity;

architecture a of resolver5_vo3 is
begin
    o <= d when en = '1' else 'Z';
    t: entity sv2vhdl.sv_tran port map (a => o, b => x);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_own is
    generic (path : string := ".resolver5_own");
end entity;

architecture test of resolver5_own is
    signal s, x : std_logic;
    signal sd : std_logic := 'Z';
    signal en, d : std_logic := '0';
    shared variable t : tally;

    function same (v : std_logic) return std_logic is
    begin
        return v;
    end function;
begin
    s <= sd;
    u: entity work.resolver5_vo3 port map (same(o) => s, x => x, en => en, d => d);

    stim: process
    begin
        en <= '1'; d <= '1';
        wait for 1 ns;
        t.check(s = '1' and x = '1', "own: before: " & std_logic'image(s) & std_logic'image(x));
        -- the net inside with the signal that its port is mapped to
        t.check(sv_net_short(path & ".u.o", path & ".s"), "own: shorted to what the port is mapped to");
        wait for 1 ns;
        t.check(s = '1' and x = '1', "own: still 1: " & std_logic'image(s) & std_logic'image(x));
        en <= '0';
        wait for 1 ns;
        t.check(s = 'Z' and x = 'Z', "own: let go, nothing stays: " & std_logic'image(s) & std_logic'image(x));
        sd <= '0';
        wait for 1 ns;
        t.check(s = '0' and x = '0', "own: driven from outside, which the port of mode out alone would not pass: "
                & std_logic'image(s) & std_logic'image(x));
        sd <= 'Z';
        wait for 1 ns;
        t.check(s = 'Z' and x = 'Z', "own: let go again: " & std_logic'image(s) & std_logic'image(x));
        sv_net_short(path & ".u.o", path & ".s", false);
        en <= '1'; d <= '0';
        wait for 1 ns;
        t.check(s = '0' and x = '0', "own: parted, the port passes again: " & std_logic'image(s) & std_logic'image(x));
        t.done("a net shorted to what its port is mapped to");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- three levels with a wire handed down through ports of mode inout, a switch at the bottom
entity resolver5_l3 is
    port (w : inout std_logic; tap : inout std_logic);
end entity;
architecture a of resolver5_l3 is
begin
    t: entity sv2vhdl.sv_tran port map (a => w, b => tap);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
entity resolver5_l2 is
    port (w : inout std_logic; tap : inout std_logic);
end entity;
architecture a of resolver5_l2 is
begin
    u: entity work.resolver5_l3 port map (w => w, tap => tap);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
entity resolver5_l1 is
    port (w : inout std_logic; tap : inout std_logic);
end entity;
architecture a of resolver5_l1 is
begin
    u: entity work.resolver5_l2 port map (w => w, tap => tap);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_rank is
    generic (path : string := ".resolver5_rank");
end entity;

architecture test of resolver5_rank is
    signal s, x, w, tap : std_logic;
    signal wd, s2 : std_logic := 'Z';
    signal en, d : std_logic := '0';
    signal evs : natural := 0;
    signal bad_last : natural := 0;
    signal s_before : std_logic := 'U';
    shared variable t : tally;

    function same (v : std_logic) return std_logic is
    begin
        return v;
    end function;
begin
    w <= wd;
    s <= s2;                 -- the signal that the port's function goes into has a driver of its own
    u: entity work.resolver5_vo3 port map (same(o) => s, x => x, en => en, d => d);
    deep: entity work.resolver5_l1 port map (w => w, tap => tap);

    mon: process (s)
    begin
        if now > 1 ns then
            evs <= evs + 1;
            -- the value before an event is the value that was there the cycle before
            if s'last_value /= s_before then bad_last <= bad_last + 1; end if;
        end if;
        s_before <= s;
    end process;

    stim: process
    begin
        wait for 1 ns;
        t.check(sv_net_short(path & ".u.o", path & ".w"), "rank: the two wires shorted");
        wait for 1 ns;
        -- the top wire's driver and the other driver of s change in one cycle
        wd <= '1'; s2 <= '1';
        wait for 1 ns;
        t.check(w = '1' and x = '1' and tap = '1' and s = '1', "rank: 1 everywhere: "
                & std_logic'image(w) & std_logic'image(x) & std_logic'image(tap) & std_logic'image(s));
        wd <= '0'; s2 <= '0';
        wait for 1 ns;
        t.check(w = '0' and x = '0' and s = '0', "rank: 0 everywhere: "
                & std_logic'image(w) & std_logic'image(x) & std_logic'image(s));
        wd <= '1'; s2 <= 'Z';
        wait for 1 ns;
        t.check(w = '1' and s = '1', "rank: through the port's function alone: " & std_logic'image(s));
        report "SAY rank: events on s " & natural'image(evs) & ", of them with a value before that was never there: "
            & natural'image(bad_last);
        t.check(evs = 3, "rank: three events on what the port goes into, " & natural'image(evs));
        t.done("a net deep in the design shorted to one that ends at a port");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_force is
    generic (path : string := ".resolver5_force");
end entity;

architecture test of resolver5_force is
    signal a, b, c : std_logic;
    signal ad : std_logic := '1';
    shared variable t : tally;
begin
    a <= ad;
    s1: entity sv2vhdl.sv_alias port map (a => a, b => b);

    stim: process
    begin
        wait for 1 ns;
        sv_net_short(path & ".b", path & ".c");
        wait for 1 ns;
        t.check(a = '1' and b = '1' and c = '1', "force: three wires at 1");
        b <= force '0';
        wait for 1 ns;
        t.check(b = '0', "force: the forced wire shows what is forced: " & std_logic'image(b));
        report "SAY force: the others while one is forced: " & std_logic'image(a) & std_logic'image(c);
        t.check(a = '1' and c = '1', "force: a force is no driver of the net: " & std_logic'image(a) & std_logic'image(c));
        ad <= '0';
        wait for 1 ns;
        t.check(a = '0' and c = '0' and b = '0', "force: the net moves under the force: " & std_logic'image(a) & std_logic'image(c));
        ad <= '1';
        wait for 1 ns;
        t.check(a = '1' and c = '1' and b = '0', "force: ... and the forced wire stays: " & std_logic'image(b));
        b <= release;
        wait for 1 ns;
        t.check(a = '1' and b = '1' and c = '1', "force: released, the net's value again: "
                & std_logic'image(a) & std_logic'image(b) & std_logic'image(c));
        sv_net_short(path & ".b", path & ".c", false);
        wait for 1 ns;
        t.check(a = '1' and b = '1' and c = 'Z', "force: parted after a force: " & std_logic'image(c));
        t.done("a wire of a net of several forced and released");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver5_pad is
    port (p : inout std_logic);
end entity;
architecture a of resolver5_pad is
    signal i : std_logic := 'Z';
begin
    t: entity sv2vhdl.sv_tran port map (a => p, b => i);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_names is
    generic (path : string := ".resolver5_names");
end entity;

architecture test of resolver5_names is
    signal x, y : std_logic;
    signal xd : std_logic := '1';
    shared variable t : tally;
begin
    x <= xd;
    u1: entity work.resolver5_pad port map (p => x);
    u2: entity work.resolver5_pad port map (p => y);

    stim: process
    begin
        wait for 1 ns;
        -- a wire and a port that it is reached through are one wire already
        t.check(sv_net_short(path & ".x", path & ".u1.p"), "self: a wire with its own port: nothing to do");
        t.check(not sv_net_short(path & ".x", path & ".u1.p", false), "self: and nothing to take out");
        -- the same two wires by different names: one short, counted twice
        t.check(sv_net_short(path & ".x", path & ".y"), "self: by the signals");
        t.check(sv_net_short(upper(colons(path & ".u2.p")), nodot(path & ".u1.p")), "self: by the ports, in another spelling");
        wait for 1 ns;
        t.check(y = '1', "self: shorted");
        t.check(sv_net_short(path & ".u1.p", path & ".y", false), "self: one taken out, by mixed names");
        wait for 1 ns;
        t.check(y = '1', "self: still shorted: " & std_logic'image(y));
        t.check(sv_net_short(path & ".y", path & ".x", false), "self: the other taken out");
        wait for 1 ns;
        t.check(y = 'Z', "self: parted: " & std_logic'image(y));
        t.done("the names of a wire");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_unpar is
    generic (path : string := ".resolver5_unpar");
end entity;

architecture test of resolver5_unpar is
    signal a1, a2, b : std_logic;
    signal a1d, a2d : std_logic := 'Z';
    shared variable t : tally;
begin
    a1 <= a1d;
    a2 <= a2d;
    -- two wires that a short of the design joins, each with a switch to a third net: in parallel
    t1: entity sv2vhdl.sv_tran port map (a => a1, b => b);
    t2: entity sv2vhdl.sv_tran port map (a => a2, b => b);
    s:  entity sv2vhdl.sv_alias port map (a => a1, b => a2);

    stim: process
    begin
        wait for 1 ns;
        a1d <= '1'; wait for 1 ns;
        t.check(a2 = '1' and b = '1', "unpar: shorted, the two switches in parallel: "
                & std_logic'image(a2) & std_logic'image(b));
        a1d <= 'Z'; wait for 1 ns;
        t.check(a1 = 'Z' and a2 = 'Z' and b = 'Z', "unpar: nothing stays: "
                & std_logic'image(a1) & std_logic'image(a2) & std_logic'image(b));
        -- the short of the instance is taken out: the switches are in a row, through the third net
        t.check(sv_net_short(path & ".a2", path & ".a1", false), "unpar: the short of the instance taken out");
        a2d <= '1'; wait for 1 ns;
        t.check(a1 = '1' and b = '1', "unpar: from the one wire through the third net to the other: "
                & std_logic'image(a1) & std_logic'image(b));
        a2d <= 'Z'; wait for 1 ns;
        t.check(a1 = 'Z' and a2 = 'Z' and b = 'Z', "unpar: nothing stays in a row: "
                & std_logic'image(a1) & std_logic'image(a2) & std_logic'image(b));
        sv_net_short(path & ".a1", path & ".a2");
        a1d <= '0'; wait for 1 ns;
        t.check(a2 = '0' and b = '0', "unpar: put back, in parallel again");
        a1d <= 'Z'; wait for 1 ns;
        t.check(a1 = 'Z' and a2 = 'Z' and b = 'Z', "unpar: and nothing stays: "
                & std_logic'image(a1) & std_logic'image(a2) & std_logic'image(b));
        t.done("two switches that a short of the design made parallel, parted");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- What the mutations of the code asked for
------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_keep is
    generic (path : string := ".resolver5_keep");
end entity;

architecture test of resolver5_keep is
    signal a1, a2, b : std_logic;
    signal a2d : std_logic := 'Z';
    signal armed : boolean := false;
    signal ev1 : natural := 0;
    shared variable t : tally;
begin
    a2 <= a2d;
    t1: entity sv2vhdl.sv_tran port map (a => a1, b => b);
    t2: entity sv2vhdl.sv_tran port map (a => a2, b => b);
    s:  entity sv2vhdl.sv_alias port map (a => a1, b => a2);

    mon: process (a1)
    begin
        if armed then ev1 <= ev1 + 1; end if;
    end process;

    stim: process
    begin
        wait for 1 ns;
        a2d <= '1'; wait for 1 ns;
        t.check(a1 = '1' and b = '1', "keep: shorted, 1 on all three");
        armed <= true; wait for 1 ns;
        -- the short is taken out while the driver is on: the first wire has the 1 through the two
        -- switches in a row, and nothing else changes that would have the third net written
        t.check(sv_net_short(path & ".a1", path & ".a2", false), "keep: the short taken out");
        wait for 1 ns;
        t.check(a1 = '1' and b = '1' and a2 = '1', "keep: the 1 stays, through the switches in a row: "
                & std_logic'image(a1) & std_logic'image(b));
        a2d <= 'Z'; wait for 1 ns;
        t.check(a1 = 'Z' and b = 'Z' and a2 = 'Z', "keep: let go: " & std_logic'image(a1) & std_logic'image(b));
        t.done("a short between two switches taken out under a driver");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_proc is
    generic (path : string := ".resolver5_proc");
end entity;

architecture test of resolver5_proc is
    -- p and q are driven by the process itself: their drivers have their values in the kernel's own pass
    signal p, q, r : std_logic;
    signal armed : boolean := false;
    signal evp, evq, evr : natural := 0;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_alias port map (a => p, b => q);
    s2: entity sv2vhdl.sv_alias port map (a => q, b => r);

    mon: process (p, q, r)
    begin
        if armed then
            if p'event then evp <= evp + 1; end if;
            if q'event then evq <= evq + 1; end if;
            if r'event then evr <= evr + 1; end if;
        end if;
    end process;

    stim: process
    begin
        p <= '1'; q <= 'Z';
        wait for 1 ns;
        t.check(p = '1' and q = '1' and r = '1', "proc: 1 on the three wires");
        armed <= true; wait for 1 ns;
        for i in 1 to 3 loop
            p <= 'Z'; q <= '1'; wait for 1 ns;
            q <= 'Z'; p <= '1'; wait for 1 ns;
        end loop;
        t.check(p = '1' and q = '1' and r = '1', "proc: still 1");
        t.check(evp = 0 and evq = 0 and evr = 0, "proc: six handovers, no event on any wire: "
                & natural'image(evp) & " " & natural'image(evq) & " " & natural'image(evr));
        -- the same with a short that is put in at run time, to a wire that the process drives too
        p <= '0'; q <= 'Z'; wait for 1 ns;
        t.check(r = '0' and evr = 1, "proc: one event for the new value, " & natural'image(evr));
        p <= 'Z'; q <= 'Z'; wait for 1 ns;
        t.check(p = 'Z' and q = 'Z' and r = 'Z', "proc: let go");
        t.done("a driver handed over between wires that a process drives");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- a driver three modules down, on a port of mode out with a switch on it at each level
entity resolver5_d3 is
    port (o : out std_logic; tap : inout std_logic; d : in std_logic);
end entity;
architecture a of resolver5_d3 is
begin
    o <= d;
    t: entity sv2vhdl.sv_tran port map (a => o, b => tap);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
entity resolver5_d2 is
    port (o : out std_logic; tap : inout std_logic; d : in std_logic);
end entity;
architecture a of resolver5_d2 is
begin
    u: entity work.resolver5_d3 port map (o => o, tap => tap, d => d);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
entity resolver5_d1 is
    port (o : out std_logic; tap : inout std_logic; d : in std_logic);
end entity;
architecture a of resolver5_d1 is
begin
    u: entity work.resolver5_d2 port map (o => o, tap => tap, d => d);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_depth is
    generic (path : string := ".resolver5_depth");
end entity;

architecture test of resolver5_depth is
    -- a plain signal at the top, with a driver; a wire that a module drives three levels down; and a
    -- third signal that looks on.  The shorts are put in at run time: the signals at the top have no
    -- pin on them, so nothing but the solver gives them the net's value
    signal f, da, ta, lk : std_logic;
    signal fd, dd : std_logic := 'Z';
    signal armed : boolean := false;
    signal evf, evd, evl : natural := 0;
    shared variable t : tally;
begin
    f <= fd;
    ua: entity work.resolver5_d1 port map (o => da, tap => ta, d => dd);

    mon: process (f, da, lk)
    begin
        if armed then
            if f'event then evf <= evf + 1; end if;
            if da'event then evd <= evd + 1; end if;
            if lk'event then evl <= evl + 1; end if;
        end if;
    end process;

    stim: process
    begin
        sv_net_short(path & ".f", path & ".da");
        sv_net_short(path & ".lk", path & ".f");
        fd <= '1';
        wait for 1 ns;
        t.check(da = '1' and lk = '1' and ta = '1', "depth: from the signal at the top down to the tap: "
                & std_logic'image(da) & std_logic'image(lk) & std_logic'image(ta));
        armed <= true; wait for 1 ns;
        for i in 1 to 2 loop
            -- from the driver at the top to the one three modules down and back, in one cycle each
            fd <= 'Z'; dd <= '1'; wait for 1 ns;
            t.check(f = '1' and lk = '1' and da = '1', "depth: handed down");
            dd <= 'Z'; fd <= '1'; wait for 1 ns;
            t.check(f = '1' and lk = '1' and da = '1', "depth: handed up");
        end loop;
        t.check(evf = 0 and evd = 0 and evl = 0, "depth: no event in four handovers: "
                & natural'image(evf) & " " & natural'image(evd) & " " & natural'image(evl));
        fd <= '0'; wait for 1 ns;
        t.check(da = '0' and ta = '0' and lk = '0', "depth: 0 down to the tap");
        t.done("a signal at the top shorted to a wire three modules down");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver5_vo4 is
    port (o : out std_logic;
          x : inout std_logic;
          en, d : in std_logic);
end entity;

architecture a of resolver5_vo4 is
begin
    o <= d when en = '1' else 'Z';
    t: entity sv2vhdl.sv_tran port map (a => o, b => x);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- the module around it: what the inner port's function goes into is this module's own port of mode
-- out, which has a second driver here, and goes on through a function of its own outside
entity resolver5_mid is
    port (q : out std_logic;
          x : inout std_logic;
          en, d, d2 : in std_logic);
end entity;

architecture a of resolver5_mid is
    function same (v : std_logic) return std_logic is
    begin
        return v;
    end function;
begin
    u: entity work.resolver5_vo4 port map (same(o) => q, x => x, en => en, d => d);
    q <= d2;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_conv2 is
    generic (path : string := ".resolver5_conv2");
end entity;

architecture test of resolver5_conv2 is
    signal s, x, w, tap : std_logic;
    signal wd : std_logic := 'Z';
    signal en, d : std_logic := '0';
    signal d2 : std_logic := 'Z';
    signal evs, bad : natural := 0;
    shared variable t : tally;

    function same2 (v : std_logic) return std_logic is
    begin
        return v;
    end function;
begin
    -- (the wire's driver and the second driver inside the module are each one assignment away from
    -- the process: they change in one cycle)
    w <= wd;
    m: entity work.resolver5_mid port map (same2(q) => s, x => x, en => en, d => d, d2 => d2);
    deep: entity work.resolver5_d1 port map (o => open, tap => w, d => 'Z');

    mon: process (s)
    begin
        if now > 2 ns then
            evs <= evs + 1;
            if is_x(s) then bad <= bad + 1; end if;
        end if;
    end process;

    stim: process
    begin
        wait for 1 ns;
        t.check(sv_net_short(path & ".m.u.o", path & ".w"), "conv2: the net inside shorted to the wire at the top");
        wait for 1 ns;
        wd <= '1'; d2 <= '1';
        wait for 1 ns;
        t.check(w = '1' and x = '1' and s = '1', "conv2: 1, through both functions: "
                & std_logic'image(x) & std_logic'image(s));
        wd <= '0'; d2 <= '0';
        wait for 1 ns;
        t.check(w = '0' and x = '0' and s = '0', "conv2: 0, through both functions: "
                & std_logic'image(x) & std_logic'image(s));
        wd <= '1'; d2 <= '1';
        wait for 1 ns;
        t.check(s = '1', "conv2: 1 again: " & std_logic'image(s));
        wd <= '1'; d2 <= 'Z';
        wait for 1 ns;
        t.check(s = '1', "conv2: the wire's value alone: " & std_logic'image(s));
        t.check(evs = 2 and bad = 0, "conv2: two events on what the second function goes into, none unknown: "
                & natural'image(evs) & " " & natural'image(bad));
        wd <= '0'; d2 <= '1';
        wait for 1 ns;
        t.check(s = 'X', "conv2: against the second driver: " & std_logic'image(s));
        t.done("what a port's function goes into, through a second function");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_unacross is
    generic (path : string := ".resolver5_unacross");
end entity;

architecture test of resolver5_unacross is
    signal a, b : std_logic;
    signal ad : std_logic := 'Z';
    signal en : std_logic := '0';
    shared variable t : tally;
begin
    a <= ad;
    t1: entity sv2vhdl.sv_tranif1 port map (a => a, b => b, ctrl => en);
    s:  entity sv2vhdl.sv_alias port map (a => a, b => b);

    stim: process
    begin
        wait for 1 ns;
        ad <= '1'; wait for 1 ns;
        t.check(b = '1', "unacross: the short, with the switch off across it");
        t.check(sv_net_short(path & ".a", path & ".b", false), "unacross: the short taken out");
        wait for 1 ns;
        t.check(a = '1' and b = 'Z', "unacross: the switch is off, and is a switch again: " & std_logic'image(b));
        en <= '1'; wait for 1 ns;
        t.check(b = '1', "unacross: the switch on: " & std_logic'image(b));
        ad <= '0'; wait for 1 ns;
        t.check(b = '0', "unacross: it passes: " & std_logic'image(b));
        ad <= 'Z'; wait for 1 ns;
        t.check(a = 'Z' and b = 'Z', "unacross: nothing stays: " & std_logic'image(a) & std_logic'image(b));
        t.done("a switch across a short of the design, and the short taken out");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_proc2 is
    generic (path : string := ".resolver5_proc2");
end entity;

architecture test of resolver5_proc2 is
    -- signals with no pin on them, shorted at run time; p and q are driven by the process itself
    signal p, q, r : std_logic;
    signal armed : boolean := false;
    signal evp, evq, evr, edges : natural := 0;
    shared variable t : tally;
begin
    mon: process (p, q, r)
    begin
        if armed then
            if p'event then evp <= evp + 1; end if;
            if q'event then evq <= evq + 1; end if;
            if r'event then evr <= evr + 1; end if;
            if rising_edge(r) or falling_edge(r) then edges <= edges + 1; end if;
        end if;
    end process;

    stim: process
    begin
        p <= '1'; q <= 'Z';
        sv_net_short(path & ".p", path & ".q");
        sv_net_short(path & ".q", path & ".r");
        wait for 1 ns;
        t.check(p = '1' and q = '1' and r = '1', "proc2: 1 on the three signals: "
                & std_logic'image(p) & std_logic'image(q) & std_logic'image(r));
        armed <= true; wait for 1 ns;
        for i in 1 to 3 loop
            p <= 'Z'; q <= '1'; wait for 1 ns;
            q <= 'Z'; p <= '1'; wait for 1 ns;
        end loop;
        t.check(p = '1' and q = '1' and r = '1', "proc2: still 1");
        t.check(evp = 0 and evq = 0 and evr = 0 and edges = 0, "proc2: six handovers, no event on any of them: "
                & natural'image(evp) & " " & natural'image(evq) & " " & natural'image(evr) & " " & natural'image(edges));
        t.check(r'last_event >= 6 ns, "proc2: the third signal has not moved since: " & time'image(r'last_event));
        t.done("a driver handed over between plain signals that a process drives");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- What the review of the code found
------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_noswitch is
    generic (path : string := ".resolver5_noswitch");
end entity;

architecture test of resolver5_noswitch is
    -- a short and a switch between the same two wires; a resistive switch and a switch that is on
    -- across a short that comes at run time; and one plain signal with the same driver
    signal a, b, c, e, f, g, p : std_logic;
    signal d : std_logic := '1';
    signal en : std_logic := '1';
    signal seq_a, seq_b, seq_c, seq_e, seq_f, seq_g, seq_p : string(1 to 6) := "      ";
    signal n_a, n_b, n_c, n_e, n_f, n_g, n_p : natural := 0;
    signal late : natural := 0;
    shared variable t : tally;

    function chr (v : std_logic) return character is
    begin
        return std_logic'image(v)(2);
    end function;
begin
    a <= d;
    c <= d;
    f <= d;
    p <= d;
    s1: entity sv2vhdl.sv_alias port map (a => a, b => b);
    t1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    t2: entity sv2vhdl.sv_rtran port map (a => c, b => e);
    t3: entity sv2vhdl.sv_tranif1 port map (a => f, b => g, ctrl => en);

    -- the values of each wire at its events, from 2 ns on
    mon: process (a, b, c, e, f, g, p)
    begin
        if now >= 2 ns then
            if a'event and n_a < 6 then seq_a(n_a + 1) <= chr(a); n_a <= n_a + 1; end if;
            if b'event and n_b < 6 then seq_b(n_b + 1) <= chr(b); n_b <= n_b + 1; end if;
            if c'event and n_c < 6 then seq_c(n_c + 1) <= chr(c); n_c <= n_c + 1; end if;
            if e'event and n_e < 6 then seq_e(n_e + 1) <= chr(e); n_e <= n_e + 1; end if;
            if f'event and n_f < 6 then seq_f(n_f + 1) <= chr(f); n_f <= n_f + 1; end if;
            if g'event and n_g < 6 then seq_g(n_g + 1) <= chr(g); n_g <= n_g + 1; end if;
            if p'event and n_p < 6 then seq_p(n_p + 1) <= chr(p); n_p <= n_p + 1; end if;
            -- ... and each in the cycle in which the plain signal has its event
            if p'event and (a /= p or b /= p or c /= p or e /= p or f /= p or g /= p) then
                late <= late + 1;
            end if;
        end if;
    end process;

    stim: process
    begin
        sv_net_short(path & ".c", path & ".e");
        sv_net_short(path & ".f", path & ".g");
        wait for 2 ns;
        d <= '0'; wait for 1 ns;
        d <= 'Z'; wait for 1 ns;
        d <= '1'; wait for 1 ns;
        d <= '0'; wait for 1 ns;
        t.check(seq_p = "0Z10  ", "across: the plain signal: " & seq_p);
        t.check(seq_a = seq_p and seq_b = seq_p, "across: a switch across a short of the design: " & seq_a & "|" & seq_b);
        t.check(seq_c = seq_p and seq_e = seq_p, "across: a resistive switch across a short: " & seq_c & "|" & seq_e);
        t.check(seq_f = seq_p and seq_g = seq_p, "across: a switch that is on across a short: " & seq_f & "|" & seq_g);
        t.check(late = 0, "across: all in the cycle of the plain signal, late " & natural'image(late));
        t.done("a switch across a short is nothing");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

-- a cell with a pin that it drives and reads, one that it only drives, and one that it only reads
entity resolver5_rcell is
    port (io : inout std_logic;
          y : out std_logic;
          a : in std_logic;
          d, dy : in std_logic;
          seen : out std_logic);
end entity;

architecture a of resolver5_rcell is
begin
    io <= d;
    y <= dy;
    seen <= a;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_pins is
    generic (path : string := ".resolver5_pins");
end entity;

architecture test of resolver5_pins is
    signal v, n, m, w1, w2, w3, x, sw : std_logic;
    signal vd, d, dy, md : std_logic := 'Z';
    signal seen : std_logic;
    shared variable t : tally;
begin
    v <= vd;
    m <= md;
    u: entity work.resolver5_rcell port map (io => v, y => n, a => m, d => d, dy => dy, seen => seen);
    t1: entity sv2vhdl.sv_tran port map (a => x, b => sw);

    stim: process
    begin
        wait for 1 ns;
        -- by the names of the cell's pins: no pin of the solver's is on any of these nets
        t.check(sv_net_short(path & ".u.io", path & ".w1"), "port: by a port of mode inout");
        t.check(sv_net_short(path & ".u.y", path & ".w2"), "port: by a port of mode out");
        t.check(sv_net_short(path & ".w3", path & ".u.a"), "port: by a port of mode in");
        -- ... and by a switch's own port
        t.check(sv_net_short(path & ".t1.a", path & ".w3"), "port: by a switch's port");
        d <= '1'; dy <= '0'; wait for 1 ns;
        t.check(w1 = '1' and v = '1', "port: what the cell drives on its inout pin is on the wire: " & std_logic'image(w1));
        t.check(w2 = '0' and n = '0', "port: what it drives on its out pin: " & std_logic'image(w2));
        d <= 'Z'; vd <= '0'; wait for 1 ns;
        t.check(w1 = '0', "port: what another driver of the pin's net drives is on the wire too: " & std_logic'image(w1));
        md <= '1'; wait for 1 ns;
        t.check(w3 = '1' and x = '1' and sw = '1' and seen = '1', "port: the net of the in pin, the wire and the switch: "
                & std_logic'image(w3) & std_logic'image(x) & std_logic'image(sw));
        -- the names are names of the nets from here on: taken out by the signals' names
        t.check(sv_net_short(path & ".v", path & ".w1", false), "port: taken out by the name of the signal");
        t.check(sv_net_short(path & ".w2", path & ".n", false), "port: ... and the other");
        wait for 1 ns;
        t.check(w1 = 'Z' and w2 = 'Z' and v = '0' and n = '0', "port: parted: " & std_logic'image(w1) & std_logic'image(w2));
        t.done("shorts by the names of the ports of an instance");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- a module whose port of mode out has nothing on it but a short to a signal inside
entity resolver5_mo is
    port (o : out std_logic; sd : in std_logic; seen : out std_logic);
end entity;

architecture a of resolver5_mo is
    signal s : std_logic;
begin
    s <= sd;
    sa: entity sv2vhdl.sv_alias port map (a => s, b => o);
    seen <= o;          -- what the module sees on its own port
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;

-- a module of logic3d whose two ports are one net
entity resolver5_cv is
    port (p, q : inout logic3d);
end entity;

architecture a of resolver5_cv is
begin
    s: entity sv2vhdl.sv_alias port map (a => p, b => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_member is
    generic (path : string := ".resolver5_member");
end entity;

architecture test of resolver5_member is
    signal w : std_logic;
    signal sd, wd : std_logic := 'Z';
    signal seen : std_logic;
    shared variable t : tally;
begin
    w <= wd;
    u1: entity work.resolver5_mo port map (o => w, sd => sd, seen => seen);

    stim: process
    begin
        wait for 1 ns;
        t.check(seen = 'Z' and w = 'Z', "member: nothing drives: the port inside " & std_logic'image(seen));
        sd <= '1'; wait for 1 ns;
        t.check(w = '1' and seen = '1', "member: 1 from inside: the wire and the port inside "
                & std_logic'image(w) & std_logic'image(seen));
        sd <= 'Z'; wd <= '0'; wait for 1 ns;
        t.check(w = '0' and seen = '0', "member: 0 from outside is what the module sees on its port: "
                & std_logic'image(seen));
        wd <= 'Z'; wait for 1 ns;
        t.check(seen = 'Z', "member: let go: " & std_logic'image(seen));
        t.done("a port of mode out with nothing but a short on it");
        wait;
    end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_cvnet is
    generic (path : string := ".resolver5_cvnet");
end entity;

architecture test of resolver5_cvnet is
    signal x, y : std_logic;
    signal yd : std_logic := 'Z';
    shared variable t : tally;
begin
    y <= yd;
    u2: entity work.resolver5_cv port map (to_std_logic(p) => to_logic3d(x), to_std_logic(q) => to_logic3d(y));

    stim: process
    begin
        wait for 1 ns;
        t.check(x = 'Z' and y = 'Z', "cvnet: nothing drives: " & std_logic'image(x) & std_logic'image(y));
        yd <= 'H'; wait for 1 ns;
        t.check(x = 'H' and y = 'H', "cvnet: a weak 1 through the logic3d module: " & std_logic'image(x) & std_logic'image(y));
        yd <= '0'; wait for 1 ns;
        t.check(x = '0' and y = '0', "cvnet: 0 through it: " & std_logic'image(x) & std_logic'image(y));
        yd <= 'Z'; wait for 1 ns;
        t.check(x = 'Z' and y = 'Z', "cvnet: let go: " & std_logic'image(x) & std_logic'image(y));
        t.done("two ports of logic3d that a short joins, behind the library's conversions");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_rec is
    generic (path : string := ".resolver5_rec");
end entity;

architecture test of resolver5_rec is
    signal a, b : std_logic;
    signal r : rec_t;
    signal m : mat_t;
    signal ad, bd : std_logic := 'Z';
    shared variable t : tally;
begin
    a <= ad;
    b <= bd;
    -- nothing but the short is on the field, and on the elements of the matrix
    s1: entity sv2vhdl.sv_alias port map (a => a, b => r.f);
    s2: entity sv2vhdl.sv_alias port map (a => b, b => m(0, 1));
    s3: entity sv2vhdl.sv_alias port map (a => m(0, 1), b => m(1, 2));

    stim: process
    begin
        wait for 1 ns;
        ad <= '1'; bd <= '0'; wait for 1 ns;
        t.check(r.f = '1', "rec: the field of a record: " & std_logic'image(r.f));
        t.check(m(0, 1) = '0' and m(1, 2) = '0', "rec: two elements of a matrix: "
                & std_logic'image(m(0, 1)) & std_logic'image(m(1, 2)));
        ad <= 'Z'; bd <= 'Z'; wait for 1 ns;
        t.check(r.f = 'Z' and m(0, 1) = 'Z' and m(1, 2) = 'Z', "rec: let go");
        t.done("a short onto a field of a record and an element of a matrix");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_frc is
    generic (path : string := ".resolver5_frc");
end entity;

architecture test of resolver5_frc is
    signal n, x : std_logic;        -- n has no driver
    signal xd : std_logic := '1';
    shared variable t : tally;
begin
    x <= xd;

    stim: process
    begin
        wait for 1 ns;
        sv_net_short(path & ".n", path & ".x");
        wait for 1 ns;
        t.check(n = '1', "frc: shorted: " & std_logic'image(n));
        n <= force '0';
        wait for 1 ns;
        t.check(n = '0' and x = '1', "frc: forced: " & std_logic'image(n) & std_logic'image(x));
        n <= release;
        wait for 1 ns;
        t.check(n = '1' and x = '1', "frc: released, the net's value again: " & std_logic'image(n));
        t.done("a wire with no driver of its own forced and released");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_l3dvec is
    generic (path : string := ".resolver5_l3dvec");
end entity;

architecture test of resolver5_l3dvec is
    signal lv : resolved_logic3d_vector(0 to 7);
    signal ld : logic3d_vector(0 to 7) := (1 => L3D_1, others => L3D_0);
    signal a, b : resolved_logic3d := L3D_Z;
    shared variable t : tally;
begin
    g: for i in 0 to 7 generate
        lv(i) <= ld(i);
    end generate;

    stim: process
    begin
        wait for 1 ns;
        t.check(sv_net_short(path & ".lv(1)", path & ".a"), "l3dvec: scalar 1");
        wait for 1 ns;
        t.check(sv_net_short(path & ".lv(4)", path & ".b"), "l3dvec: scalar 4");
        wait for 1 ns;
        t.check(a = L3D_1 and b = L3D_0, "l3dvec: each on its own scalar: " & integer'image(a) & " " & integer'image(b));
        ld(1) <= L3D_0; ld(4) <= L3D_1; wait for 1 ns;
        t.check(a = L3D_0 and b = L3D_1, "l3dvec: the two swap: " & integer'image(a) & " " & integer'image(b));
        -- the same scalar by another spelling of its number is the same wire
        t.check(sv_net_short(path & ".lv(04)", path & ".b", false), "l3dvec: taken out by another spelling");
        wait for 1 ns;
        t.check(b = L3D_Z, "l3dvec: parted: " & integer'image(b));
        t.done("scalars of a vector of logic3d by their names");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use sv2vhdl.sv_strength_pkg.all;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_vnames is
    generic (path : string := ".resolver5_vnames");
end entity;

architecture test of resolver5_vnames is
    signal b, c, x, y : std_logic;
    signal cd : std_logic := '0';
    shared variable t : tally;
begin
    c <= cd;
    r1: entity sv2vhdl.sv_rtran port map (a => c, b => b);

    stim: process
    begin
        wait for 1 ns;
        t.check(sv_net_short(upper(colons(path & ".x")), upper(colons(path & ".b"))), "names: with colons, in capitals");
        t.check(sv_net_short(path & ".y", path & ".b"), "names: with dots");
        wait for 1 ns;
        t.check(x = 'L' and y = 'L' and b = 'L', "names: the pull 0 on all three");
        t.check(sv_vstr(to_logic3d(b), path & ".b") = "Pu0", "names: %v by the wire with the switch");
        t.check(sv_vstr(to_logic3d(y), path & ".y") = "Pu0", "names: %v by a wire that was named with dots");
        t.check(sv_vstr(to_logic3d(x), path & ".x") = "Pu0", "names: %v by a wire that was named with colons: "
                & sv_vstr(to_logic3d(x), path & ".x"));
        t.done("the strength of a net by any of its names");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- a module whose port of mode out has a switch on it inside: the port's own signal is a net
entity resolver5_ms is
    port (o : out std_logic; x : inout std_logic; d : in std_logic);
end entity;

architecture a of resolver5_ms is
begin
    o <= d;
    t: entity sv2vhdl.sv_tran port map (a => o, b => x);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_late is
    generic (path : string := ".resolver5_late");
end entity;

architecture test of resolver5_late is
    signal s, y, s2, y2, x, x2 : std_logic;
    signal d : std_logic := '1';
    signal d2 : std_logic := '0';
    signal go : boolean := false;
    shared variable t : tally;
begin
    u:  entity work.resolver5_ms port map (same(o) => s,  x => x,  d => d);
    u2: entity work.resolver5_ms port map (same(o) => s2, x => x2, d => d2);

    -- one cycle before the port goes from 0 to 1: the signal becomes a wire in the cycle of the change
    late: process (go)
    begin
        if go then
            sv_net_short(path & ".s2", path & ".y2");
        end if;
    end process;

    stim: process
    begin
        -- when the process first runs: the signal becomes a wire in the first cycle
        sv_net_short(path & ".s", path & ".y");
        wait for 1 ns;
        t.check(s = '1' and y = '1', "late: at the start: the signal has the 1 through the port's function: "
                & std_logic'image(s) & std_logic'image(y));
        wait for 4 ns;
        d2 <= '1'; go <= true;
        wait for 1 ns;
        t.check(s2 = '1' and y2 = '1', "late: in the cycle of a change: " & std_logic'image(s2) & std_logic'image(y2));
        wait for 5 ns;
        t.check(s = '1' and y = '1' and s2 = '1' and y2 = '1', "late: and 5 ns later");
        t.done("a signal made a wire in the cycle in which its port changes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_mp is
    port (o : out std_logic; d : in std_logic);
end entity;

architecture a of resolver5_mp is
begin
    o <= d;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_part is
    generic (path : string := ".resolver5_part");
end entity;

architecture test of resolver5_part is
    signal s, y : std_logic;
    signal d : std_logic := '1';
    shared variable t : tally;
begin
    u: entity work.resolver5_mp port map (same(o) => s, d => d);

    stim: process
    begin
        wait for 1 ns;
        -- the port's own signal with the signal that it is mapped to, and a third wire on that
        sv_net_short(path & ".u.o", path & ".s");
        sv_net_short(path & ".s", path & ".y");
        wait for 1 ns;
        d <= '0'; wait for 1 ns;
        t.check(s = '0' and y = '0', "part: one net: " & std_logic'image(s) & std_logic'image(y));
        sv_net_short(path & ".u.o", path & ".s", false);
        wait for 1 ns;
        t.check(s = '0', "part: parted, the signal has the 0 through the port's function: " & std_logic'image(s));
        t.check(y = '0', "part: and so has what is still shorted to it: " & std_logic'image(y));
        wait for 5 ns;
        t.check(s = '0' and y = '0', "part: 5 ns later");
        d <= '1'; wait for 1 ns;
        t.check(s = '1' and y = '1', "part: and follows");
        t.done("a net parted from the signal that its port is mapped to");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_two is
    generic (path : string := ".resolver5_two");
end entity;

architecture test of resolver5_two is
    signal a, b : std_logic;
    signal ad : std_logic := '1';
    shared variable t : tally;
begin
    a <= ad;
    s1: entity sv2vhdl.sv_alias port map (a => a, b => b);
    s2: entity sv2vhdl.sv_alias port map (a => b, b => a);

    stim: process
    begin
        wait for 1 ns;
        t.check(b = '1', "two: shorted twice");
        t.check(sv_net_short(path & ".a", path & ".b", false), "two: one taken out");
        wait for 1 ns;
        t.check(b = '1', "two: the other is still there: " & std_logic'image(b));
        t.check(sv_net_short(path & ".a", path & ".b", false), "two: the other taken out");
        wait for 1 ns;
        t.check(b = 'Z', "two: parted: " & std_logic'image(b));
        t.check(not sv_net_short(path & ".a", path & ".b", false), "two: there is no third");
        t.done("two shorts of the design between the same two wires");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_swring is
    generic (path : string := ".resolver5_swring");
end entity;

architecture test of resolver5_swring is
    signal a, b, c, e : std_logic;
    signal ad : std_logic := 'Z';
    shared variable t : tally;
begin
    a <= ad;
    -- three nets in a row by switches, and a short from the last wire back to the first net: a ring
    t1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    t2: entity sv2vhdl.sv_tran port map (a => b, b => c);
    t3: entity sv2vhdl.sv_tran port map (a => c, b => e);
    s:  entity sv2vhdl.sv_alias port map (a => e, b => a);

    stim: process
    begin
        wait for 1 ns;
        ad <= '1'; wait for 1 ns;
        t.check(b = '1' and c = '1' and e = '1', "ring: what is driven onto the ring is all round it");
        t.done("a ring of switches that a short closes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver5_early is
    generic (path : string := ".resolver5_early");
end entity;

architecture test of resolver5_early is
    signal a : std_logic := '1';
    signal b : std_logic;
    -- (too early: the design does not run yet)
    signal done : boolean := sv_net_short(path & ".a", path & ".b");
begin
    process
    begin
        wait for 1 ns;
        if not done then
            report "PASSED a short asked for before the design runs is refused";
        end if;
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver5_warn is
    generic (path : string := ".resolver5_warn");
end entity;

architecture test of resolver5_warn is
    signal a, b : std_logic;
    signal i : integer := 0;
begin
    process
    begin
        -- (when the process first runs, before the first cycle: that there is no short to take out is
        -- known at once)
        if sv_net_short(path & ".a", path & ".b", false) then
            report "FAILED a short was taken out of two signals that had none";
        end if;
        wait for 1 ns;
        sv_net_short(path & ".a", path & ".i");            -- an integer is no net
        sv_net_short(path & ".a", path & ".b", false);     -- there is no short
        wait for 1 ns;
        report "PASSED the procedure says what it did not do";
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver5_om is
    port (o : out std_logic; fb : inout std_logic);
end entity;

architecture a of resolver5_om is
begin
    sa: entity sv2vhdl.sv_alias port map (a => o, b => fb);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver5_pkg.all;

entity resolver5_osc is
    generic (path : string := ".resolver5_osc");
end entity;

architecture test of resolver5_osc is
    signal s1, s2 : std_logic;
begin
    -- s1 is the inverse of what is on s2, and s2 is what is on s1: no value to settle at, and no delay
    u1: entity work.resolver5_om port map (inv01(o) => s1, fb => s2);
    u2: entity work.resolver5_om port map (same(o) => s2, fb => s1);

    process
    begin
        wait for 1 ns;
        report "FAILED the run went on past a ring without a delay";
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_decl is
    generic (path : string := ".resolver5_decl");
end entity;

architecture test of resolver5_decl is
    signal zi : integer := 0;       -- a wire of a type that the solver has no values of
    signal sx, sy : std_logic;
    signal xd : std_logic := 'Z';
    shared variable t : tally;
begin
    sx <= xd;
    sa: entity sv2vhdl.sv_alias port map (to_i(a) => to_sl(zi), b => sx);
    t1: entity sv2vhdl.sv_tran port map (a => sx, b => sy);

    stim: process
    begin
        wait for 1 ns;
        xd <= '1'; wait for 1 ns;
        -- the short joins nothing (which the plugin warns of); the wire of logic is the solver's all the same
        t.check(sx = '1' and sy = '1' and zi = 0, "decl: the wire of logic and its switch: "
                & std_logic'image(sx) & std_logic'image(sy));
        t.done("a short onto a wire that the solver does not take");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

-- resolver5_ms one module further in
entity resolver5_ms2 is
    port (o : out std_logic; x : inout std_logic; d : in std_logic);
end entity;

architecture a of resolver5_ms2 is
begin
    u: entity work.resolver5_ms port map (o => o, x => x, d => d);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver5_pkg.all;

entity resolver5_portstart is
    generic (path : string := ".resolver5_portstart");
end entity;

architecture test of resolver5_portstart is
    signal s1, s2 : std_logic := 'Z';
    signal x1, x2 : std_logic;
    signal d1, d2 : std_logic := 'Z';
    shared variable t : tally;
begin
    u1: entity work.resolver5_ms  port map (same(o) => s1, x => x1, d => d1);
    u2: entity work.resolver5_ms2 port map (same(o) => s2, x => x2, d => d2);

    stim: process
    begin
        wait for 1 ns;
        -- (the drivers inside start at 'U' and are at 'Z' one cycle later)
        t.check(s1 = 'Z', "start: the port of the module with the switch: " & std_logic'image(s1));
        t.check(s2 = 'Z', "start: the port of a module around that: " & std_logic'image(s2));
        d1 <= '1'; d2 <= '1'; wait for 1 ns;
        t.check(s1 = '1' and s2 = '1' and x1 = '1' and x2 = '1', "start: driven: " & std_logic'image(s1)
                & std_logic'image(s2) & std_logic'image(x1) & std_logic'image(x2));
        t.done("a net that ends at a port, from the start, nothing assigned");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_pkg.all;

entity resolver5_frcconv is
    generic (path : string := ".resolver5_frcconv");
end entity;

architecture test of resolver5_frcconv is
    signal s, x, y : std_logic;         -- with a switch on the signal outside
    signal s2, x2, y2 : std_logic;      -- with a short on it
    signal d : std_logic := '0';
    signal armed : boolean := false;
    shared variable t : tally;
begin
    u:  entity work.resolver5_ms port map (same(o) => s,  x => x,  d => d);
    t1: entity sv2vhdl.sv_tran port map (a => s, b => y);
    u2: entity work.resolver5_ms port map (same(o) => s2, x => x2, d => d);
    s1: entity sv2vhdl.sv_alias port map (a => s2, b => y2);

    -- the signals are forced in the very cycle in which the nets inside change
    frc: process (d)
    begin
        if armed then
            s <= force 'Z';
            s2 <= force 'Z';
        end if;
    end process;

    stim: process
    begin
        wait for 1 ns;
        t.check(s = '0' and y = '0' and s2 = '0' and y2 = '0', "frcconv: before: " & std_logic'image(s)
                & std_logic'image(y) & std_logic'image(s2) & std_logic'image(y2));
        armed <= true;
        wait for 1 ns;
        d <= '1';
        wait for 1 ns;
        t.check(x = '1' and x2 = '1', "frcconv: the nets inside are at 1");
        t.check(s = 'Z' and s2 = 'Z', "frcconv: the signals show what they are forced to: "
                & std_logic'image(s) & std_logic'image(s2));
        t.check(y = '1', "frcconv: what is behind the switch has the 1 that goes into the signal: "
                & std_logic'image(y));
        t.check(y2 = '1', "frcconv: and so has the wire that is shorted to the other: " & std_logic'image(y2));
        wait for 5 ns;
        t.check(y = '1' and y2 = '1', "frcconv: 5 ns later: " & std_logic'image(y) & std_logic'image(y2));
        s <= release;
        s2 <= release;
        wait for 1 ns;
        t.check(s = '1' and y = '1' and s2 = '1' and y2 = '1', "frcconv: released: " & std_logic'image(s)
                & std_logic'image(y) & std_logic'image(s2) & std_logic'image(y2));
        t.done("signals forced in the cycle in which what goes into them changes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_long is
    generic (path : string := ".resolver5_long");
end entity;

architecture test of resolver5_long is
    signal axxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx : std_logic;
    signal bxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx : std_logic;
    signal xd, yd : std_logic := 'Z';
    shared variable t : tally;
begin
    axxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx <= xd;
    bxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx <= yd;
    s: entity sv2vhdl.sv_alias port map (a => axxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx, b => bxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx);

    stim: process
        constant na : string := path & ".axxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
        constant nb : string := path & ".bxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
    begin
        wait for 1 ns;
        xd <= '1'; wait for 1 ns;
        t.check(bxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx = '1', "long: the short of the design joins the two");
        xd <= 'Z'; yd <= '0'; wait for 1 ns;
        t.check(axxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx = '0', "long: and the other way");
        t.check(sv_net_short(na, nb, false), "long: taken out by the long names");
        wait for 1 ns;
        t.check(axxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx = 'Z' and bxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx = '0', "long: parted");
        t.check(sv_net_short(na, nb), "long: put back");
        wait for 1 ns;
        t.check(axxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx = '0', "long: one net again");
        t.done("a short between two wires with long names");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- What the second review found.
--   resolver5_tparted:  a short across a switch taken out in the cycle in which the wire's only driver changes: the
--               driven wire has its driver's events and no other (a process clocked by it sees every edge),
--               the other wire follows through the switch in the same cycle
--   resolver5_tparted2: the same with drivers on both wires: the same value, a strong one against a weak one,
--               against each other
--   resolver5_partmap: a short by one scalar of a port that is mapped in parts, and by a port that is open
--   resolver5_portv:   the strength of a net by the name of a port, after a short was asked for by that name
--   resolver5_inout:   a short put in and taken out in one go: the two signals are wires from then on
--   resolver5_oneway:  a port of mode inout with a switch on it, mapped through a function of the port only
--               (mixed mode takes that; the kernel asked for a function of the actual that is not there)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_tparted is
    generic (path : string := ".resolver5_tparted");
end entity;

architecture test of resolver5_tparted is
    signal a, b, p : std_logic;         -- p: a plain signal with the driver that a has
    signal r, q : std_logic;            -- the same through a resistive switch
    signal seq_a, seq_b, seq_p, seq_r, seq_q : string(1 to 6) := "      ";
    signal n_a, n_b, n_p, n_r, n_q : natural := 0;
    signal watch : boolean := false;
    signal rise_a, fall_a, rise_p, fall_p : natural := 0;
    shared variable t : tally;

    function chr (v : std_logic) return character is
    begin
        return std_logic'image(v)(2);
    end function;
begin
    t1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    t2: entity sv2vhdl.sv_rtran port map (a => r, b => q);

    mon: process (a, b, p, r, q, watch)
    begin
        if watch'event then
            seq_a <= "      "; seq_b <= "      "; seq_p <= "      "; seq_r <= "      "; seq_q <= "      ";
            n_a <= 0; n_b <= 0; n_p <= 0; n_r <= 0; n_q <= 0;
        else
            if a'event and n_a < 6 then seq_a(n_a + 1) <= chr(a); n_a <= n_a + 1; end if;
            if b'event and n_b < 6 then seq_b(n_b + 1) <= chr(b); n_b <= n_b + 1; end if;
            if p'event and n_p < 6 then seq_p(n_p + 1) <= chr(p); n_p <= n_p + 1; end if;
            if r'event and n_r < 6 then seq_r(n_r + 1) <= chr(r); n_r <= n_r + 1; end if;
            if q'event and n_q < 6 then seq_q(n_q + 1) <= chr(q); n_q <= n_q + 1; end if;
        end if;
    end process;

    edges_a: process (a)
    begin
        if rising_edge(a) then rise_a <= rise_a + 1; end if;
        if falling_edge(a) then fall_a <= fall_a + 1; end if;
    end process;

    edges_p: process (p)
    begin
        if rising_edge(p) then rise_p <= rise_p + 1; end if;
        if falling_edge(p) then fall_p <= fall_p + 1; end if;
    end process;

    -- (the process is the only driver of a, r and p: what it does to the short and to the drivers in one
    -- step is in one cycle)
    stim: process
    begin
        a <= '1'; r <= '1'; p <= '1';
        wait for 1 ns;
        sv_net_short(path & ".a", path & ".b");
        sv_net_short(path & ".r", path & ".q");
        wait for 1 ns;
        t.check(b = '1' and q = '1', "parted: shorted, the switches are nothing: " & std_logic'image(b)
                & std_logic'image(q));
        -- taken out while nothing changes
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".a", path & ".b", false);
        sv_net_short(path & ".r", path & ".q", false);
        wait for 1 ns;
        t.check(seq_a = "      " and seq_b = "      " and seq_r = "      ",
                "parted: taken out while nothing changes: no event: " & seq_a & "|" & seq_b & "|" & seq_r);
        t.check(q = 'H', "parted: behind the resistive switch the wire is at the weak value: "
                & std_logic'image(q));
        sv_net_short(path & ".a", path & ".b");
        sv_net_short(path & ".r", path & ".q");
        wait for 1 ns;
        -- taken out as the driver goes from 1 to 0
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".a", path & ".b", false);
        sv_net_short(path & ".r", path & ".q", false);
        a <= '0'; r <= '0'; p <= '0';
        wait for 1 ns;
        t.check(seq_p = "0     ", "parted: the plain signal: " & seq_p);
        t.check(seq_a = seq_p, "parted: the driven wire has its driver's event and no other: " & seq_a);
        t.check(seq_b = "0     ", "parted: the wire behind the switch follows: " & seq_b);
        t.check(seq_r = seq_p, "parted: the same with a resistive switch: " & seq_r);
        t.check(q = 'L', "parted: and behind that: " & std_logic'image(q));
        -- as the driver lets go
        sv_net_short(path & ".a", path & ".b");
        sv_net_short(path & ".r", path & ".q");
        wait for 1 ns;
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".a", path & ".b", false);
        sv_net_short(path & ".r", path & ".q", false);
        a <= 'Z'; r <= 'Z'; p <= 'Z';
        wait for 1 ns;
        t.check(seq_p = "Z     " and seq_a = seq_p and seq_r = seq_p,
                "parted: as the driver lets go: " & seq_a & "|" & seq_r);
        t.check(b = 'Z' and q = 'Z', "parted: nothing is left behind the switches");
        -- four pulses, the short out and in with each edge: the wire is a clock like the plain signal
        a <= '0'; p <= '0';
        wait for 1 ns;
        for k in 1 to 4 loop
            sv_net_short(path & ".a", path & ".b");
            a <= '1'; p <= '1';
            wait for 1 ns;
            sv_net_short(path & ".a", path & ".b", false);
            a <= '0'; p <= '0';
            wait for 1 ns;
        end loop;
        t.check(rise_p = 4 and fall_p >= 4, "parted: the plain signal has four pulses");
        t.check(rise_a = rise_p and fall_a = fall_p, "parted: a process on the wire sees every edge: "
                & natural'image(rise_a) & " rising, " & natural'image(fall_a) & " falling");
        t.done("a short across a switch taken out as the driver changes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_tparted2 is
    generic (path : string := ".resolver5_tparted2");
end entity;

architecture test of resolver5_tparted2 is
    signal a, b : std_logic;
    signal seq_a, seq_b : string(1 to 6) := "      ";
    signal n_a, n_b : natural := 0;
    signal watch : boolean := false;
    shared variable t : tally;

    function chr (v : std_logic) return character is
    begin
        return std_logic'image(v)(2);
    end function;
begin
    t1: entity sv2vhdl.sv_tran port map (a => a, b => b);

    mon: process (a, b, watch)
    begin
        if watch'event then
            seq_a <= "      "; seq_b <= "      ";
            n_a <= 0; n_b <= 0;
        else
            if a'event and n_a < 6 then seq_a(n_a + 1) <= chr(a); n_a <= n_a + 1; end if;
            if b'event and n_b < 6 then seq_b(n_b + 1) <= chr(b); n_b <= n_b + 1; end if;
        end if;
    end process;

    stim: process
        procedure out_and_look (what : string; exp_a, exp_b : string) is
        begin
            sv_net_short(path & ".a", path & ".b");
            wait for 1 ns;
            watch <= not watch; wait for 1 ns;
            sv_net_short(path & ".a", path & ".b", false);
            wait for 1 ns;
            t.check(seq_a = exp_a and seq_b = exp_b, "parted2: " & what & ": the events of the two wires: "
                    & seq_a & "|" & seq_b);
        end procedure;
    begin
        -- the same value on both wires: each stays where it is
        a <= '1'; b <= '1';
        wait for 1 ns;
        out_and_look("1 and 1", "      ", "      ");
        -- a strong 1 against a weak 0: the 1 is on both, through the short and through the switch
        b <= 'L';
        wait for 1 ns;
        t.check(a = '1' and b = '1', "parted2: a strong 1 against a weak 0, the switch alone: "
                & std_logic'image(a) & std_logic'image(b));
        out_and_look("1 and L", "      ", "      ");
        -- against each other: the switch passes what the short did, and the two are never apart
        b <= '0';
        wait for 1 ns;
        t.check(a = 'X' and b = 'X', "parted2: 1 against 0, the switch alone: " & std_logic'image(a)
                & std_logic'image(b));
        out_and_look("1 against 0", "      ", "      ");
        t.check(a = 'X' and b = 'X', "parted2: and are against each other again");
        t.done("a short across a switch taken out, drivers on both wires");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

-- a module with a port of two scalars, and one that may be left open
entity resolver5_pm is
    port (pv : inout std_logic_vector(1 downto 0);
          op : inout std_logic;
          d, od : in std_logic;
          seen, oseen : out std_logic);
end entity;

architecture a of resolver5_pm is
begin
    pv(1) <= d;
    seen <= pv(1);
    op <= od;
    oseen <= op;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_partmap is
    generic (path : string := ".resolver5_partmap");
end entity;

architecture test of resolver5_partmap is
    signal a, b, y, z : std_logic;
    signal d, od, bd, yd, zd : std_logic := 'Z';
    signal seen, oseen : std_logic;
    shared variable t : tally;
begin
    b <= bd;
    y <= yd;
    z <= zd;
    u: entity work.resolver5_pm port map (pv(0) => a, pv(1) => b, op => open, d => d, od => od,
                                   seen => seen, oseen => oseen);

    stim: process
    begin
        wait for 1 ns;
        t.check(sv_net_short(path & ".u.pv(1)", path & ".y"), "partmap: by one scalar of the port");
        t.check(sv_net_short(path & ".u.op", path & ".z"), "partmap: by the port that is open");
        wait for 1 ns;
        d <= '1'; od <= '0'; wait for 1 ns;
        t.check(b = '1' and y = '1', "partmap: what the module drives on the scalar: " & std_logic'image(b)
                & std_logic'image(y));
        t.check(z = '0', "partmap: what it drives on the open port: " & std_logic'image(z));
        d <= 'Z'; bd <= '0'; od <= 'Z'; zd <= '1'; wait for 1 ns;
        t.check(y = '0' and seen = '0', "partmap: a driver of what the scalar is mapped to: "
                & std_logic'image(y) & std_logic'image(seen));
        t.check(oseen = '1', "partmap: a driver of the wire on the open port, seen inside: "
                & std_logic'image(oseen));
        bd <= 'Z'; yd <= '1'; wait for 1 ns;
        t.check(b = '1' and seen = '1', "partmap: a driver of the other wire: " & std_logic'image(b)
                & std_logic'image(seen));
        -- the net is that of b: the short is taken out by b's name
        t.check(sv_net_short(path & ".b", path & ".y", false), "partmap: taken out by the signal");
        wait for 1 ns;
        t.check(b = 'Z' and y = '1', "partmap: parted: " & std_logic'image(b) & std_logic'image(y));
        t.done("shorts by a scalar of a port that is mapped in parts, and by an open port");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use sv2vhdl.sv_strength_pkg.all;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_portv is
    generic (path : string := ".resolver5_portv");
end entity;

architecture test of resolver5_portv is
    signal b, c, n, m, y, seen : std_logic;
    signal cd : std_logic := '0';
    signal zd : std_logic := 'Z';
    shared variable t : tally;
begin
    c <= cd;
    -- b is a net of the plugin's (the switch); the cell's pin is on it, and is no pin of the solver's
    r1: entity sv2vhdl.sv_rtran port map (a => c, b => b);
    u: entity work.resolver5_rcell port map (io => b, y => n, a => m, d => zd, dy => zd, seen => seen);

    stim: process
    begin
        wait for 1 ns;
        t.check(sv_net_short(path & ".u.io", path & ".y"), "portv: a short by the name of the cell's pin");
        wait for 1 ns;
        t.check(y = 'L' and b = 'L', "portv: the pull 0 on both: " & std_logic'image(y) & std_logic'image(b));
        t.check(sv_vstr(to_logic3d(y), path & ".y") = "Pu0", "portv: %v by the wire");
        t.check(sv_vstr(to_logic3d(b), path & ".u.io") = "Pu0", "portv: %v by the pin that the short was "
                & "asked for by: " & sv_vstr(to_logic3d(b), path & ".u.io"));
        t.check(sv_vstr(to_logic3d(b), upper(colons(path & ".u.io"))) = "Pu0", "portv: and in the other spelling");
        t.done("the strength of a net by the name of a port");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_inout is
    generic (path : string := ".resolver5_inout");
end entity;

architecture test of resolver5_inout is
    signal n, x : std_logic;        -- nothing drives n
    signal xd : std_logic := '1';
    shared variable t : tally;
begin
    x <= xd;

    stim: process
    begin
        wait for 1 ns;
        t.check(n = 'U', "inout: a signal that nothing drives, on no net: " & std_logic'image(n));
        -- in and out in one go: no short is left, and the two are wires
        t.check(sv_net_short(path & ".n", path & ".x"), "inout: put in");
        t.check(sv_net_short(path & ".n", path & ".x", false), "inout: and taken out in the same step");
        wait for 1 ns;
        t.check(n = 'Z' and x = '1', "inout: a wire that nothing drives is at Z: " & std_logic'image(n)
                & std_logic'image(x));
        t.check(not sv_net_short(path & ".n", path & ".x", false), "inout: there is no short left");
        t.done("a short put in and taken out in one go");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver5_io is
    port (p : inout std_logic; d : in std_logic);
end entity;

architecture a of resolver5_io is
    signal x : std_logic;
begin
    x <= d;
    t: entity sv2vhdl.sv_tran port map (a => p, b => x);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver5_pkg.all;

entity resolver5_oneway is
    generic (path : string := ".resolver5_oneway");
end entity;

architecture test of resolver5_oneway is
    signal s : std_logic;
    signal d : std_logic := 'Z';
    shared variable t : tally;
begin
    u: entity work.resolver5_io port map (same(p) => s, d => d);

    stim: process
    begin
        wait for 1 ns;
        d <= '1'; wait for 1 ns;
        t.check(s = '1', "oneway: what is behind the switch goes out through the port's function: "
                & std_logic'image(s));
        d <= '0'; wait for 1 ns;
        t.check(s = '0', "oneway: and follows: " & std_logic'image(s));
        t.done("a port of mode inout that is mapped through a function of the port only");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- What the third review found.
--   resolver5_tchain:   two shorts across two switches in a row, taken out in one step: no wire has an event, and
--               a process on the far wire (which has a weak driver of its own) sees no edge
--   resolver5_outer:   a short between the outer two of three wires that two switches join in a row, taken out
--               and put in as the driver changes: the driven wire has its driver's events and no other
--   resolver5_slice:   a short by one scalar of a port that the port map has in slices, each of which the kernel
--               has as one
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_tchain is
    generic (path : string := ".resolver5_tchain");
end entity;

architecture test of resolver5_tchain is
    signal a, b, c : std_logic;         -- a is driven
    signal e, f, g : std_logic;         -- e is driven, g has a weak driver
    signal n_a, n_b, n_c, n_e, n_f, n_g : natural := 0;
    signal rise_g, fall_g : natural := 0;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    s2: entity sv2vhdl.sv_tran port map (a => b, b => c);
    s3: entity sv2vhdl.sv_tran port map (a => e, b => f);
    s4: entity sv2vhdl.sv_tran port map (a => f, b => g);

    mon_a: process (a) begin n_a <= n_a + 1; end process;
    mon_b: process (b) begin n_b <= n_b + 1; end process;
    mon_c: process (c) begin n_c <= n_c + 1; end process;
    mon_e: process (e) begin n_e <= n_e + 1; end process;
    mon_f: process (f) begin n_f <= n_f + 1; end process;
    mon_g: process (g) begin n_g <= n_g + 1; end process;

    edges_g: process (g)
    begin
        if rising_edge(g) then rise_g <= rise_g + 1; end if;
        if falling_edge(g) then fall_g <= fall_g + 1; end if;
    end process;

    stim: process
        variable ev0, ev1 : natural;
        variable r0, f0 : natural;
    begin
        a <= '1'; e <= '0'; g <= 'H';
        wait for 1 ns;
        t.check(c = '1' and g = '0', "chain: through the two switches: " & std_logic'image(c) & std_logic'image(g));
        sv_net_short(path & ".a", path & ".b");
        sv_net_short(path & ".b", path & ".c");
        sv_net_short(path & ".e", path & ".f");
        sv_net_short(path & ".f", path & ".g");
        wait for 1 ns;
        ev0 := n_a + n_b + n_c; ev1 := n_e + n_f + n_g;
        -- the two shorts of each chain out in one step, nothing else changes
        sv_net_short(path & ".a", path & ".b", false);
        sv_net_short(path & ".b", path & ".c", false);
        sv_net_short(path & ".e", path & ".f", false);
        sv_net_short(path & ".f", path & ".g", false);
        wait for 1 ns;
        t.check(n_a + n_b + n_c = ev0 and b = '1' and c = '1',
                "chain: both shorts out in one step: no event on any of the three wires: "
                & natural'image(n_a + n_b + n_c - ev0));
        t.check(n_e + n_f + n_g = ev1 and g = '0',
                "chain: nor where the far wire has a weak driver of its own: "
                & natural'image(n_e + n_f + n_g - ev1) & ", " & std_logic'image(g));
        -- in and out four times
        r0 := rise_g; f0 := fall_g;
        for k in 1 to 4 loop
            sv_net_short(path & ".e", path & ".f");
            sv_net_short(path & ".f", path & ".g");
            wait for 1 ns;
            sv_net_short(path & ".e", path & ".f", false);
            sv_net_short(path & ".f", path & ".g", false);
            wait for 1 ns;
        end loop;
        t.check(rise_g = r0 and fall_g = f0, "chain: in and out four times: a process on the far wire sees "
                & natural'image(rise_g - r0) & " rising and " & natural'image(fall_g - f0) & " falling edges");
        t.done("two shorts across two switches in a row, taken out in one step");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_outer is
    generic (path : string := ".resolver5_outer");
end entity;

architecture test of resolver5_outer is
    signal a, b, c, p : std_logic;      -- a is driven; p is a plain signal with the same driver
    signal seq_a, seq_p : string(1 to 6) := "      ";
    signal n_a, n_p : natural := 0;
    signal watch : boolean := false;
    signal rise_a, fall_a, rise_p, fall_p, x_a : natural := 0;
    shared variable t : tally;

    function chr (v : std_logic) return character is
    begin
        return std_logic'image(v)(2);
    end function;
begin
    s1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    s2: entity sv2vhdl.sv_tran port map (a => b, b => c);

    mon: process (a, p, watch)
    begin
        if watch'event then
            seq_a <= "      "; seq_p <= "      "; n_a <= 0; n_p <= 0;
        else
            if a'event and n_a < 6 then seq_a(n_a + 1) <= chr(a); n_a <= n_a + 1; end if;
            if p'event and n_p < 6 then seq_p(n_p + 1) <= chr(p); n_p <= n_p + 1; end if;
        end if;
    end process;

    edges_a: process (a)
    begin
        if rising_edge(a) then rise_a <= rise_a + 1; end if;
        if falling_edge(a) then fall_a <= fall_a + 1; end if;
        if a = 'X' then x_a <= x_a + 1; end if;
    end process;

    edges_p: process (p)
    begin
        if rising_edge(p) then rise_p <= rise_p + 1; end if;
        if falling_edge(p) then fall_p <= fall_p + 1; end if;
    end process;

    stim: process
        variable r0, f0, rp0, fp0 : natural;
    begin
        a <= '1'; p <= '1';
        wait for 1 ns;
        -- the short between the outer two: while it is there the two switches are in parallel
        sv_net_short(path & ".a", path & ".c");
        wait for 1 ns;
        t.check(b = '1' and c = '1', "outer: shorted: " & std_logic'image(b) & std_logic'image(c));
        -- out as the driver goes 1 -> 0
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".a", path & ".c", false);
        a <= '0'; p <= '0';
        wait for 1 ns;
        t.check(seq_p = "0     " and seq_a = seq_p, "outer: the short out as the driver goes 1 -> 0: the events of "
                & "the driven wire: " & seq_a);
        t.check(b = '0' and c = '0', "outer: the others follow through the switches: " & std_logic'image(b)
                & std_logic'image(c));
        -- in as the driver goes 0 -> 1
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".a", path & ".c");
        a <= '1'; p <= '1';
        wait for 1 ns;
        t.check(seq_p = "1     " and seq_a = seq_p, "outer: the short in as the driver goes 0 -> 1: " & seq_a);
        t.check(b = '1' and c = '1', "outer: the others: " & std_logic'image(b) & std_logic'image(c));
        -- four pulses: the short out with each falling edge and in with each rising one
        r0 := rise_a; f0 := fall_a; rp0 := rise_p; fp0 := fall_p;
        for k in 1 to 4 loop
            sv_net_short(path & ".a", path & ".c", false);
            a <= '0'; p <= '0';
            wait for 1 ns;
            sv_net_short(path & ".a", path & ".c");
            a <= '1'; p <= '1';
            wait for 1 ns;
        end loop;
        t.check(rise_p - rp0 = 4 and fall_p - fp0 = 4, "outer: the plain signal has four pulses");
        t.check(rise_a - r0 = 4 and fall_a - f0 = 4 and x_a = 0, "outer: a process on the driven wire sees "
                & natural'image(rise_a - r0) & " rising and " & natural'image(fall_a - f0)
                & " falling edges, and the wire at X " & natural'image(x_a) & " times");
        t.done("a short between the outer two of three wires in a row");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_pm4 is
    port (pv : inout std_logic_vector(3 downto 0);
          seen : out std_logic_vector(3 downto 0));
end entity;

architecture a of resolver5_pm4 is
begin
    seen <= pv;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_slice is
    generic (path : string := ".resolver5_slice");
end entity;

architecture test of resolver5_slice is
    signal s, r : std_logic_vector(1 downto 0);
    signal sd, rd : std_logic_vector(1 downto 0) := "ZZ";
    signal y, z : std_logic;
    signal yd : std_logic := 'Z';
    signal seen : std_logic_vector(3 downto 0);
    shared variable t : tally;
begin
    -- (each vector has one driver: its two scalars are one for the kernel)
    s <= sd;
    r <= rd;
    y <= yd;
    u: entity work.resolver5_pm4 port map (pv(3 downto 2) => s, pv(1 downto 0) => r, seen => seen);

    stim: process
    begin
        wait for 1 ns;
        -- the second scalar of a slice first: it is inside what the kernel has as one
        t.check(sv_net_short(path & ".u.pv(2)", path & ".z"), "slice: by the second scalar of a slice");
        t.check(sv_net_short(path & ".u.pv(3)", path & ".y"), "slice: by the first");
        wait for 1 ns;
        sd <= "01"; wait for 1 ns;
        t.check(y = '0' and z = '1', "slice: what drives the vector is on the two wires: " & std_logic'image(y)
                & std_logic'image(z));
        sd <= "ZZ"; yd <= '1'; wait for 1 ns;
        t.check(s(1) = '1' and seen(3) = '1', "slice: what drives the wire is on the scalar, and the module "
                & "reads it: " & std_logic'image(s(1)) & std_logic'image(seen(3)));
        t.check(s(0) = 'Z' and z = 'Z', "slice: the other scalar is by itself: " & std_logic'image(s(0)));
        -- the net is that of the scalar of the vector
        t.check(sv_net_short(path & ".s(1)", path & ".y", false), "slice: taken out by what the scalar "
                & "is mapped to");
        wait for 1 ns;
        t.check(s(1) = 'Z' and y = '1', "slice: parted: " & std_logic'image(s(1)) & std_logic'image(y));
        t.done("a short by one scalar of a port that is mapped in slices");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- What the ends of switches say when the nets are made anew
------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_order is
    generic (path : string := ".resolver5_order");
end entity;

architecture test of resolver5_order is
    -- n -sv_tran- m -sv_tran- k: k is driven, m has a weak driver, n has none; a short n-k around both
    -- switches.  Twice, with the instances of the two switches in the one order and in the other; and
    -- the same with a weak driver on the far wire (h -sv_tran- i -sv_tran- j)
    signal n1, m1, k1, n2, m2, k2 : std_logic;
    signal h1, i1, j1, h2, i2, j2 : std_logic;
    signal s_n1, s_n2, s_h1, s_h2 : string(1 to 6) := "      ";
    signal c_n1, c_n2, c_h1, c_h2 : natural := 0;
    signal watch : boolean := false;
    shared variable t : tally;
begin
    a1: entity sv2vhdl.sv_tran port map (a => n1, b => m1);
    a2: entity sv2vhdl.sv_tran port map (a => m1, b => k1);
    b2: entity sv2vhdl.sv_tran port map (a => m2, b => k2);
    b1: entity sv2vhdl.sv_tran port map (a => n2, b => m2);
    c1: entity sv2vhdl.sv_tran port map (a => h1, b => i1);
    c2: entity sv2vhdl.sv_tran port map (a => i1, b => j1);
    d2: entity sv2vhdl.sv_tran port map (a => i2, b => j2);
    d1: entity sv2vhdl.sv_tran port map (a => h2, b => i2);

    mon: process (n1, n2, h1, h2, watch)
    begin
        if watch'event then
            s_n1 <= "      "; s_n2 <= "      "; s_h1 <= "      "; s_h2 <= "      ";
            c_n1 <= 0; c_n2 <= 0; c_h1 <= 0; c_h2 <= 0;
        else
            if n1'event and c_n1 < 6 then s_n1(c_n1 + 1) <= chr(n1); c_n1 <= c_n1 + 1; end if;
            if n2'event and c_n2 < 6 then s_n2(c_n2 + 1) <= chr(n2); c_n2 <= c_n2 + 1; end if;
            if h1'event and c_h1 < 6 then s_h1(c_h1 + 1) <= chr(h1); c_h1 <= c_h1 + 1; end if;
            if h2'event and c_h2 < 6 then s_h2(c_h2 + 1) <= chr(h2); c_h2 <= c_h2 + 1; end if;
        end if;
    end process;

    stim: process
    begin
        k1 <= '1'; m1 <= 'L'; k2 <= '1'; m2 <= 'L';
        j1 <= '1'; i1 <= 'L'; h1 <= 'H'; j2 <= '1'; i2 <= 'L'; h2 <= 'H';
        sv_net_short(path & ".n1", path & ".k1");
        sv_net_short(path & ".n2", path & ".k2");
        sv_net_short(path & ".h1", path & ".j1");
        sv_net_short(path & ".h2", path & ".j2");
        wait for 1 ns;
        t.check(n1 = '1' and m1 = '1' and n2 = '1' and m2 = '1' and h1 = '1' and h2 = '1',
                "order: shorted: " & chr(n1) & chr(m1) & chr(n2) & chr(m2) & chr(h1) & chr(h2));
        watch <= not watch; wait for 1 ns;
        -- the shorts out, nothing else changes
        sv_net_short(path & ".n1", path & ".k1", false);
        sv_net_short(path & ".n2", path & ".k2", false);
        sv_net_short(path & ".h1", path & ".j1", false);
        sv_net_short(path & ".h2", path & ".j2", false);
        wait for 1 ns;
        t.check(s_n1 = "      ", "order: the far wire has the driven wire's value through the two switches "
                & "at once, and is never at the weak 0 of the wire between: " & s_n1);
        t.check(s_n2 = s_n1, "order: the same with the instances in the other order: " & s_n2);
        t.check(s_h1 = "      " and s_h2 = s_h1, "order: nor is the far wire at its own weak driver's value, "
                & "in either order: " & s_h1 & "/" & s_h2);
        t.check(n1 = '1' and n2 = '1' and h1 = '1' and h2 = '1' and m1 = '1' and m2 = '1',
                "order: at rest: " & chr(n1) & chr(m1) & chr(n2) & chr(m2) & chr(h1) & chr(h2));
        t.done("a short around two switches in a row, the instances in either order");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_takeover is
    generic (path : string := ".resolver5_takeover");
end entity;

architecture test of resolver5_takeover is
    -- The back-annotation of the documentation, with a switch from the receiver to a wire that is the
    -- control of a switch between two driven wires
    signal drv, rcv, dly, far, p, q : std_logic;
    signal annotated : boolean := false;
    signal n_rcv, n_far, n_q, x_q : natural := 0;
    shared variable t : tally;
begin
    dly <= transport drv after 300 ps;
    rcv <= dly when annotated else 'Z';

    sw: entity sv2vhdl.sv_tran port map (a => rcv, b => far);
    g: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => far);

    mon_rcv: process (rcv) begin n_rcv <= n_rcv + 1; end process;
    mon_far: process (far) begin n_far <= n_far + 1; end process;
    mon_q: process (q)
    begin
        n_q <= n_q + 1;
        if now > 1 ns and q = 'X' then x_q <= x_q + 1; end if;
    end process;

    stim: process
        variable r0, f0, q0 : natural;
    begin
        drv <= '1'; p <= '1'; q <= '1';
        sv_net_short(path & ".drv", path & ".rcv");
        wait for 2 ns;
        t.check(rcv = '1' and far = '1' and q = '1', "takeover: at rest: " & chr(rcv) & chr(far) & chr(q));
        r0 := n_rcv; f0 := n_far; q0 := n_q;
        for i in 1 to 2 loop
            annotated <= true;                               -- on
            wait on annotated;
            sv_net_short(path & ".drv", path & ".rcv", false);
            wait for 2 ns;
            annotated <= false;                              -- off
            wait on annotated;
            sv_net_short(path & ".drv", path & ".rcv");
            wait for 2 ns;
        end loop;
        t.check(n_rcv = r0, "takeover: the annotation on and off twice, the driver stands still: the receiver "
                & "has " & natural'image(n_rcv - r0) & " events");
        t.check(n_far = f0, "takeover: the wire behind the switch on the receiver has "
                & natural'image(n_far - f0) & " events");
        t.check(n_q = q0 and x_q = 0, "takeover: a driven wire on the switch that it controls has "
                & natural'image(n_q - q0) & " events, and is at X " & natural'image(x_q) & " times");
        t.done("a driver that takes over as a short goes out");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_strength is
    generic (path : string := ".resolver5_strength");
end entity;

architecture test of resolver5_strength is
    -- x -sv_rtran- z, a short z-y, y with a weak driver of its own, two switches in parallel from y to far:
    --    with the short the three are at a pull, without it y and far at y's weak drive -- 'H' all along
    -- a -sv_rtran- b -sv_tran- c -sv_rtran- d, a short a-b across the resistive switch
    -- u driven, v with a weak driver, a short u-v, v -sv_tran- w
    signal x, z, y, far : std_logic;
    signal a, b, c, d : std_logic;
    signal u, v, w : std_logic;
    signal n_z, n_y, n_far, n_d : natural := 0;
    signal s_b, s_c, s_v, s_w : string(1 to 6) := "      ";
    signal c_b, c_c, c_v, c_w : natural := 0;
    signal watch : boolean := false;
    shared variable t : tally;
begin
    r1: entity sv2vhdl.sv_rtran port map (a => x, b => z);
    p0: entity sv2vhdl.sv_tran port map (a => y, b => far);
    p1: entity sv2vhdl.sv_tran port map (a => y, b => far);
    r2: entity sv2vhdl.sv_rtran port map (a => a, b => b);
    t2: entity sv2vhdl.sv_tran port map (a => b, b => c);
    r3: entity sv2vhdl.sv_rtran port map (a => c, b => d);
    t3: entity sv2vhdl.sv_tran port map (a => v, b => w);

    mon_z: process (z) begin n_z <= n_z + 1; end process;
    mon_y: process (y) begin n_y <= n_y + 1; end process;
    mon_far: process (far) begin n_far <= n_far + 1; end process;
    mon_d: process (d) begin n_d <= n_d + 1; end process;

    mon: process (b, c, v, w, watch)
    begin
        if watch'event then
            s_b <= "      "; s_c <= "      "; s_v <= "      "; s_w <= "      ";
            c_b <= 0; c_c <= 0; c_v <= 0; c_w <= 0;
        else
            if b'event and c_b < 6 then s_b(c_b + 1) <= chr(b); c_b <= c_b + 1; end if;
            if c'event and c_c < 6 then s_c(c_c + 1) <= chr(c); c_c <= c_c + 1; end if;
            if v'event and c_v < 6 then s_v(c_v + 1) <= chr(v); c_v <= c_v + 1; end if;
            if w'event and c_w < 6 then s_w(c_w + 1) <= chr(w); c_w <= c_w + 1; end if;
        end if;
    end process;

    stim: process
        variable z0, y0, f0, d0 : natural;
    begin
        x <= '1'; y <= 'H'; a <= '0'; u <= '1'; v <= 'H';
        sv_net_short(path & ".z", path & ".y");
        sv_net_short(path & ".a", path & ".b");
        sv_net_short(path & ".u", path & ".v");
        wait for 1 ns;
        t.check(z = 'H' and y = 'H' and far = 'H', "strength: a pull on the three: " & chr(z) & chr(y) & chr(far));
        t.check(b = '0' and c = '0' and d = 'L', "strength: across the resistive switch: " & chr(b) & chr(c) & chr(d));
        t.check(v = '1' and w = '1', "strength: the strong driver: " & chr(v) & chr(w));
        watch <= not watch; wait for 1 ns;
        z0 := n_z; y0 := n_y; f0 := n_far; d0 := n_d;
        -- the shorts out, nothing else changes
        sv_net_short(path & ".z", path & ".y", false);
        sv_net_short(path & ".a", path & ".b", false);
        sv_net_short(path & ".u", path & ".v", false);
        wait for 1 ns;
        t.check(n_z = z0 and n_y = y0 and n_far = f0 and far = 'H',
                "strength: a pull that becomes a weak drive of the same value: the wires have "
                & natural'image(n_z - z0 + n_y - y0 + n_far - f0) & " events");
        t.check(s_b = "L     " and s_c = "L     " and n_d = d0 and d = 'L',
                "strength: behind the resistive switch that is no longer shorted: " & s_b & "/" & s_c
                & ", the wire one resistive switch on has " & natural'image(n_d - d0) & " events");
        t.check(s_v = "H     " and s_w = "H     ",
                "strength: the weak driver alone: the wire behind the switch follows it, and is never "
                & "without a value: " & s_v & "/" & s_w);
        t.done("a short taken out that changes the strength on a wire and not its value");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_regroup is
    generic (path : string := ".resolver5_regroup");
end entity;

architecture test of resolver5_regroup is
    -- wa and wb are one net by a short; switches wa-n1, wa-n2, wb-n3; n3 is driven.  With the short n1-n2
    -- the first two switches are in parallel.  That short out and a short n1-n3 in, in one cycle: the first
    -- and the third are in parallel now -- a group of two as before, made of other switches
    signal wa, wb, n1, n2, n3 : std_logic;
    signal s_wa, s_wb, s_n1, s_n2, s_n3 : string(1 to 6) := "      ";
    signal c_wa, c_wb, c_n1, c_n2, c_n3 : natural := 0;
    signal watch : boolean := false;
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_tran port map (a => wa, b => n1);
    sx: entity sv2vhdl.sv_tran port map (a => wa, b => n2);
    sy: entity sv2vhdl.sv_tran port map (a => wb, b => n3);

    mon: process (wa, wb, n1, n2, n3, watch)
    begin
        if watch'event then
            s_wa <= "      "; s_wb <= "      "; s_n1 <= "      "; s_n2 <= "      "; s_n3 <= "      ";
            c_wa <= 0; c_wb <= 0; c_n1 <= 0; c_n2 <= 0; c_n3 <= 0;
        else
            if wa'event and c_wa < 6 then s_wa(c_wa + 1) <= chr(wa); c_wa <= c_wa + 1; end if;
            if wb'event and c_wb < 6 then s_wb(c_wb + 1) <= chr(wb); c_wb <= c_wb + 1; end if;
            if n1'event and c_n1 < 6 then s_n1(c_n1 + 1) <= chr(n1); c_n1 <= c_n1 + 1; end if;
            if n2'event and c_n2 < 6 then s_n2(c_n2 + 1) <= chr(n2); c_n2 <= c_n2 + 1; end if;
            if n3'event and c_n3 < 6 then s_n3(c_n3 + 1) <= chr(n3); c_n3 <= c_n3 + 1; end if;
        end if;
    end process;

    stim: process
    begin
        n3 <= '1';
        sv_net_short(path & ".wa", path & ".wb");
        sv_net_short(path & ".n1", path & ".n2");
        wait for 1 ns;
        t.check(wa = '1' and wb = '1' and n1 = '1' and n2 = '1', "regroup: at rest: " & chr(wa) & chr(wb)
                & chr(n1) & chr(n2));
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".n1", path & ".n2", false);
        sv_net_short(path & ".n1", path & ".n3");
        n3 <= '0';
        wait for 1 ns;
        t.check(s_n3 = "0     " and s_n1 = "0     ", "regroup: the driven wire has its driver's event and no "
                & "other, and so has the wire that is shorted to it now: " & s_n3 & "/" & s_n1);
        t.check(s_wa = "0     " and s_wb = "0     " and s_n2 = "0     ", "regroup: the others follow through "
                & "the switches: " & s_wa & "/" & s_wb & "/" & s_n2);
        t.done("a switch in parallel with another switch than it was");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_bothkinds is
    generic (path : string := ".resolver5_bothkinds");
end entity;

architecture test of resolver5_bothkinds is
    -- x -sv_rtran- z, a short z-y, y with a weak driver of its own; from y to f a switch of each
    -- architecture, and a short y-f across both.  The two shorts out in one cycle: what the ends on y
    -- hear goes from a pull to y's weak drive -- another strength for the switch that has strengths, the
    -- same 'H' for the one that has std_logic.  Twice: the one written first, and the other
    signal x1, z1, y1, f1 : std_logic;
    signal x2, z2, y2, f2 : std_logic;
    signal one : std_logic := '1';
    signal n_y1, n_f1, n_y2, n_f2 : natural := 0;
    shared variable t : tally;
begin
    r1: entity sv2vhdl.sv_rtran port map (a => x1, b => z1);
    s1: entity sv2vhdl.sv_tran port map (a => y1, b => f1);
    q1: entity sv2vhdl.sv_tranif1(behavioral) port map (a => y1, b => f1, ctrl => one);
    r2: entity sv2vhdl.sv_rtran port map (a => x2, b => z2);
    q2: entity sv2vhdl.sv_tranif1(behavioral) port map (a => y2, b => f2, ctrl => one);
    s2: entity sv2vhdl.sv_tran port map (a => y2, b => f2);

    mon_y1: process (y1) begin n_y1 <= n_y1 + 1; end process;
    mon_f1: process (f1) begin n_f1 <= n_f1 + 1; end process;
    mon_y2: process (y2) begin n_y2 <= n_y2 + 1; end process;
    mon_f2: process (f2) begin n_f2 <= n_f2 + 1; end process;

    stim: process
        variable a1, b1, a2, b2 : natural;
    begin
        x1 <= '1'; y1 <= 'H'; x2 <= '1'; y2 <= 'H';
        sv_net_short(path & ".z1", path & ".y1");
        sv_net_short(path & ".y1", path & ".f1");
        sv_net_short(path & ".z2", path & ".y2");
        sv_net_short(path & ".y2", path & ".f2");
        wait for 1 ns;
        t.check(y1 = 'H' and f1 = 'H' and y2 = 'H' and f2 = 'H', "kinds: a pull on all: " & chr(y1) & chr(f1)
                & chr(y2) & chr(f2));
        a1 := n_y1; b1 := n_f1; a2 := n_y2; b2 := n_f2;
        sv_net_short(path & ".z1", path & ".y1", false);
        sv_net_short(path & ".y1", path & ".f1", false);
        sv_net_short(path & ".z2", path & ".y2", false);
        sv_net_short(path & ".y2", path & ".f2", false);
        wait for 1 ns;
        t.check(n_y1 = a1 and n_f1 = b1 and f1 = 'H', "kinds: the switch with strengths written first: the "
                & "wire behind the two has " & natural'image(n_f1 - b1) & " events");
        t.check(n_y2 = a2 and n_f2 = b2 and f2 = 'H', "kinds: the switch with std_logic written first: "
                & natural'image(n_f2 - b2) & " events");
        t.done("switches of both architectures in parallel, across a short that goes out");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_behind is
    generic (path : string := ".resolver5_behind");
end entity;

architecture test of resolver5_behind is
    -- a -sv_tran- b -sv_tran- c -sv_tran- d, a is driven; a short a-c around the first two switches
    signal a, b, c, d : std_logic;
    signal trace : string(1 to 16) := (others => ' ');
    signal nt : natural := 0;
    signal watch : boolean := false;
    signal n_a, n_b : natural := 0;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    s2: entity sv2vhdl.sv_tran port map (a => b, b => c);
    s3: entity sv2vhdl.sv_tran port map (a => c, b => d);

    mon_a: process (a) begin n_a <= n_a + 1; end process;
    mon_b: process (b) begin n_b <= n_b + 1; end process;

    -- the events of c and d, in the order of the cycles (c before d in one cycle)
    mon: process (c, d, watch)
        variable k : natural;
    begin
        if watch'event then
            trace <= (others => ' '); nt <= 0;
        else
            k := nt;
            if c'event and k + 2 <= 16 then trace(k + 1) <= 'c'; trace(k + 2) <= chr(c); k := k + 2; end if;
            if d'event and k + 2 <= 16 then trace(k + 1) <= 'd'; trace(k + 2) <= chr(d); k := k + 2; end if;
            nt <= k;
        end if;
    end process;

    stim: process
        variable a0, b0 : natural;
    begin
        a <= '1';
        sv_net_short(path & ".a", path & ".c");
        wait for 1 ns;
        t.check(b = '1' and c = '1' and d = '1', "behind: at rest: " & chr(b) & chr(c) & chr(d));
        watch <= not watch; wait for 1 ns;
        a0 := n_a; b0 := n_b;
        sv_net_short(path & ".a", path & ".c", false);
        wait for 1 ns;
        t.check(trace = "                ", "behind: the short is taken out: the wire behind the second switch, "
                & "and the wire one switch further on, have their value through the switches at once: "
                & trace);
        t.check(n_a = a0 and n_b = b0 and c = '1' and d = '1', "behind: the first two wires have "
                & natural'image(n_a - a0 + n_b - b0) & " events");
        t.done("a short around two switches in a row, and a wire one switch further on");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_swap is
    generic (path : string := ".resolver5_swap");
end entity;

architecture test of resolver5_swap is
    -- A wire w with a switch to each of n1, n2, n3, n4; n3 is driven.  The shorts n1-n2 and n3-n4 make two
    -- pairs of switches in parallel.  In one cycle those are taken out, n1-n3 and n2-n4 are put in, and
    -- the driver changes: two groups of two as before, each made of other switches -- every end of every
    -- group was in a group of two
    signal w, n1, n2, n3, n4 : std_logic;
    signal s_n3, s_n1, s_w : string(1 to 6) := "      ";
    signal c_n3, c_n1, c_w : natural := 0;
    signal x_any : natural := 0;
    signal watch : boolean := false;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => w, b => n1);
    s2: entity sv2vhdl.sv_tran port map (a => w, b => n2);
    s3: entity sv2vhdl.sv_tran port map (a => w, b => n3);
    s4: entity sv2vhdl.sv_tran port map (a => w, b => n4);

    mon: process (w, n1, n2, n3, n4, watch)
    begin
        if watch'event then
            s_n3 <= "      "; s_n1 <= "      "; s_w <= "      "; c_n3 <= 0; c_n1 <= 0; c_w <= 0;
        else
            if n3'event and c_n3 < 6 then s_n3(c_n3 + 1) <= chr(n3); c_n3 <= c_n3 + 1; end if;
            if n1'event and c_n1 < 6 then s_n1(c_n1 + 1) <= chr(n1); c_n1 <= c_n1 + 1; end if;
            if w'event and c_w < 6 then s_w(c_w + 1) <= chr(w); c_w <= c_w + 1; end if;
            if now > 1 ns and ((w'event and w = 'X') or (n1'event and n1 = 'X') or (n2'event and n2 = 'X')
                               or (n3'event and n3 = 'X') or (n4'event and n4 = 'X')) then
                x_any <= x_any + 1;
            end if;
        end if;
    end process;

    stim: process
    begin
        n3 <= '1';
        sv_net_short(path & ".n1", path & ".n2");
        sv_net_short(path & ".n3", path & ".n4");
        wait for 1 ns;
        t.check(w = '1' and n1 = '1' and n2 = '1' and n4 = '1', "swap: at rest: " & chr(w) & chr(n1) & chr(n2)
                & chr(n4));
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".n1", path & ".n2", false);
        sv_net_short(path & ".n3", path & ".n4", false);
        sv_net_short(path & ".n1", path & ".n3");
        sv_net_short(path & ".n2", path & ".n4");
        n3 <= '0';
        wait for 1 ns;
        t.check(s_n3 = "0     " and s_n1 = "0     ", "swap: the driven wire has its driver's event and no "
                & "other, and so has the wire that is shorted to it now: " & s_n3 & "/" & s_n1);
        t.check(x_any = 0, "swap: no wire is at X: " & natural'image(x_any) & " times");
        t.check(w = '0' and n2 = '0' and n4 = '0', "swap: the others follow through the switches: " & chr(w)
                & chr(n2) & chr(n4) & ", the wire of the four switches by " & s_w);
        t.done("two pairs of switches in parallel that change partners");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_move is
    generic (path : string := ".resolver5_move");
end entity;

architecture test of resolver5_move is
    -- A wire that is moved to the other side of switches in one cycle (a short out, a short in), as its
    -- driver changes.  The driven wire of each is the only driver there is.
    --   1: a1 -sv_tran- b1, x1 on b1: to a1
    --   2: d2 -sv_tran- p2, a short p2-q2, q2 -sv_tran- r2: the short p2-q2 out and a short r2-d2 in --
    --      the driven wire stays, and what was cut off is joined to it
    --   3: a3 - b3 - c3 - d3 in a row, x3 on a3: to c3, two switches on
    --   4: the same, x4 from a4 to d4, three switches on
    signal x1, a1, b1 : std_logic;
    signal d2, p2, q2, r2 : std_logic;
    signal x3, a3, b3, c3, d3 : std_logic;
    signal x4, a4, b4, c4, d4 : std_logic;
    signal s_1, s_2, s_3, s_4 : string(1 to 6) := "      ";
    signal c_1, c_2, c_3, c_4 : natural := 0;
    signal watch : boolean := false;
    shared variable t : tally;
begin
    t1: entity sv2vhdl.sv_tran port map (a => a1, b => b1);
    t2a: entity sv2vhdl.sv_tran port map (a => d2, b => p2);
    t2b: entity sv2vhdl.sv_tran port map (a => q2, b => r2);
    t3a: entity sv2vhdl.sv_tran port map (a => a3, b => b3);
    t3b: entity sv2vhdl.sv_tran port map (a => b3, b => c3);
    t3c: entity sv2vhdl.sv_tran port map (a => c3, b => d3);
    t4a: entity sv2vhdl.sv_tran port map (a => a4, b => b4);
    t4b: entity sv2vhdl.sv_tran port map (a => b4, b => c4);
    t4c: entity sv2vhdl.sv_tran port map (a => c4, b => d4);

    mon: process (x1, d2, x3, x4, watch)
    begin
        if watch'event then
            s_1 <= "      "; s_2 <= "      "; s_3 <= "      "; s_4 <= "      ";
            c_1 <= 0; c_2 <= 0; c_3 <= 0; c_4 <= 0;
        else
            if x1'event and c_1 < 6 then s_1(c_1 + 1) <= chr(x1); c_1 <= c_1 + 1; end if;
            if d2'event and c_2 < 6 then s_2(c_2 + 1) <= chr(d2); c_2 <= c_2 + 1; end if;
            if x3'event and c_3 < 6 then s_3(c_3 + 1) <= chr(x3); c_3 <= c_3 + 1; end if;
            if x4'event and c_4 < 6 then s_4(c_4 + 1) <= chr(x4); c_4 <= c_4 + 1; end if;
        end if;
    end process;

    stim: process
    begin
        x1 <= '1'; d2 <= '1'; x3 <= '1'; x4 <= '1';
        sv_net_short(path & ".x1", path & ".b1");
        sv_net_short(path & ".p2", path & ".q2");
        sv_net_short(path & ".x3", path & ".a3");
        sv_net_short(path & ".x4", path & ".a4");
        wait for 1 ns;
        t.check(a1 = '1' and b1 = '1' and r2 = '1' and d3 = '1' and d4 = '1', "move: at rest: " & chr(a1)
                & chr(b1) & chr(r2) & chr(d3) & chr(d4));
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".x1", path & ".b1", false);
        sv_net_short(path & ".x1", path & ".a1");
        x1 <= '0';
        sv_net_short(path & ".p2", path & ".q2", false);
        sv_net_short(path & ".r2", path & ".d2");
        d2 <= '0';
        sv_net_short(path & ".x3", path & ".a3", false);
        sv_net_short(path & ".x3", path & ".c3");
        x3 <= '0';
        sv_net_short(path & ".x4", path & ".a4", false);
        sv_net_short(path & ".x4", path & ".d4");
        x4 <= '0';
        wait for 1 ns;
        t.check(s_1 = "0     ", "move: to the other side of one switch: the driven wire has its driver's event "
                & "and no other: " & s_1);
        t.check(s_2 = "0     ", "move: what was cut off behind two switches joined to the driven wire: " & s_2);
        t.check(s_3 = "0     ", "move: two switches on: " & s_3);
        t.check(s_4 = "0     ", "move: three switches on: " & s_4);
        t.check(a1 = '0' and b1 = '0' and p2 = '0' and q2 = '0' and r2 = '0', "move: at rest: " & chr(a1)
                & chr(b1) & chr(p2) & chr(q2) & chr(r2));
        t.check(a3 = '0' and b3 = '0' and d3 = '0' and a4 = '0' and b4 = '0' and c4 = '0', "move: at rest, "
                & "the rows: " & chr(a3) & chr(b3) & chr(d3) & chr(a4) & chr(b4) & chr(c4));
        t.done("a wire moved to the other side of switches as its driver changes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_later is
    generic (path : string := ".resolver5_later");
end entity;

architecture test of resolver5_later is
    -- a - b - c - d in a row, x on a.  The short x-a is taken out; one delta cycle later, or two, x is
    -- joined to a wire further on, and its driver changes in that cycle: what x said is still on its
    -- way through the switches.
    --   5: to c5 (two switches on), one cycle later
    --   6: to d6 (three), one cycle later
    --   7: to d7 (three), two cycles later
    --   8, 9: to c (two switches on), one cycle later, and a is joined to a plain wire z in that cycle:
    --      the wires that the cycle before moved (x, a) are in nets of two wires each, and in one of the
    --      two rows neither is the first wire of its net (x has a switch of its own to a dead end y:
    --      the first instance and declaration of row 8, the last of row 9)
    signal x8, y8, a8, b8, c8, z8 : std_logic;
    signal x5, a5, b5, c5 : std_logic;
    signal z9, a9, b9, c9, y9, x9 : std_logic;
    signal s_8, s_9 : string(1 to 6) := "      ";
    signal c_8, c_9 : natural := 0;
    signal x6, a6, b6, c6, d6 : std_logic;
    signal x7, a7, b7, c7, d7 : std_logic;
    signal s_5, s_6, s_7 : string(1 to 6) := "      ";
    signal c_5, c_6, c_7 : natural := 0;
    signal watch : boolean := false;
    signal tick : bit := '0';
    shared variable t : tally;
begin
    t8x: entity sv2vhdl.sv_tran port map (a => x8, b => y8);
    t8a: entity sv2vhdl.sv_tran port map (a => a8, b => b8);
    t8b: entity sv2vhdl.sv_tran port map (a => b8, b => c8);
    t5a: entity sv2vhdl.sv_tran port map (a => a5, b => b5);
    t5b: entity sv2vhdl.sv_tran port map (a => b5, b => c5);
    t6a: entity sv2vhdl.sv_tran port map (a => a6, b => b6);
    t6b: entity sv2vhdl.sv_tran port map (a => b6, b => c6);
    t6c: entity sv2vhdl.sv_tran port map (a => c6, b => d6);
    t7a: entity sv2vhdl.sv_tran port map (a => a7, b => b7);
    t7b: entity sv2vhdl.sv_tran port map (a => b7, b => c7);
    t7c: entity sv2vhdl.sv_tran port map (a => c7, b => d7);
    t9a: entity sv2vhdl.sv_tran port map (a => a9, b => b9);
    t9b: entity sv2vhdl.sv_tran port map (a => b9, b => c9);
    t9x: entity sv2vhdl.sv_tran port map (a => x9, b => y9);

    mon: process (x5, x6, x7, x8, x9, watch)
    begin
        if watch'event then
            s_5 <= "      "; s_6 <= "      "; s_7 <= "      "; c_5 <= 0; c_6 <= 0; c_7 <= 0;
            s_8 <= "      "; s_9 <= "      "; c_8 <= 0; c_9 <= 0;
        else
            if x8'event and c_8 < 6 then s_8(c_8 + 1) <= chr(x8); c_8 <= c_8 + 1; end if;
            if x9'event and c_9 < 6 then s_9(c_9 + 1) <= chr(x9); c_9 <= c_9 + 1; end if;
            if x5'event and c_5 < 6 then s_5(c_5 + 1) <= chr(x5); c_5 <= c_5 + 1; end if;
            if x6'event and c_6 < 6 then s_6(c_6 + 1) <= chr(x6); c_6 <= c_6 + 1; end if;
            if x7'event and c_7 < 6 then s_7(c_7 + 1) <= chr(x7); c_7 <= c_7 + 1; end if;
        end if;
    end process;

    stim: process
    begin
        x5 <= '1'; x6 <= '1'; x7 <= '1'; x8 <= '1'; x9 <= '1';
        sv_net_short(path & ".x8", path & ".a8");
        sv_net_short(path & ".x9", path & ".a9");
        sv_net_short(path & ".x5", path & ".a5");
        sv_net_short(path & ".x6", path & ".a6");
        sv_net_short(path & ".x7", path & ".a7");
        wait for 1 ns;
        t.check(c5 = '1' and d6 = '1' and d7 = '1', "later: at rest: " & chr(c5) & chr(d6) & chr(d7));
        t.check(c8 = '1' and c9 = '1' and y8 = '1' and y9 = '1', "later: at rest (8, 9): " & chr(c8) & chr(c9)
                & chr(y8) & chr(y9));
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".x8", path & ".a8", false);
        sv_net_short(path & ".x9", path & ".a9", false);
        sv_net_short(path & ".x5", path & ".a5", false);
        sv_net_short(path & ".x6", path & ".a6", false);
        sv_net_short(path & ".x7", path & ".a7", false);
        tick <= not tick; wait on tick;         -- the next delta cycle
        sv_net_short(path & ".x5", path & ".c5");
        x5 <= '0';
        sv_net_short(path & ".x6", path & ".d6");
        x6 <= '0';
        sv_net_short(path & ".x8", path & ".c8");
        sv_net_short(path & ".z8", path & ".a8");
        x8 <= '0';
        sv_net_short(path & ".x9", path & ".c9");
        sv_net_short(path & ".z9", path & ".a9");
        x9 <= '0';
        tick <= not tick; wait on tick;         -- and the one after
        sv_net_short(path & ".x7", path & ".d7");
        x7 <= '0';
        wait for 1 ns;
        t.check(s_5 = "0     ", "later: joined two switches on, one cycle after it was taken off: the driven "
                & "wire has its driver's event and no other: " & s_5);
        t.check(s_6 = "0     ", "later: three switches on, one cycle after: " & s_6);
        t.check(s_7 = "0     ", "later: three switches on, two cycles after: " & s_7);
        t.check(s_8 = "0     " and s_9 = "0     ", "later: two switches on, one cycle after, the wires that "
                & "were moved before not the first of their nets: " & s_8 & "/" & s_9);
        t.check(a8 = '0' and b8 = '0' and z8 = '0' and y8 = '0' and a9 = '0' and b9 = '0' and z9 = '0'
                and y9 = '0', "later: at rest (8, 9): " & chr(a8) & chr(b8) & chr(z8) & chr(y8) & chr(a9)
                & chr(b9) & chr(z9) & chr(y9));
        t.check(a5 = '0' and b5 = '0' and a6 = '0' and c6 = '0' and a7 = '0' and c7 = '0', "later: at rest: "
                & chr(a5) & chr(b5) & chr(a6) & chr(c6) & chr(a7) & chr(c7));
        t.done("a wire taken off a net and joined to it further on, a delta cycle or two later");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_thrice is
    generic (path : string := ".resolver5_thrice");
end entity;

architecture test of resolver5_thrice is
    -- m -sv_tran- h -sv_tran- k, none of them driven; x is driven and on no net.  x is joined to m for
    -- one delta cycle, taken off, and joined to k in the cycle after that, as its driver changes: what x
    -- said while it was at m is on its way through the two switches, and arrives at k with x
    signal x, m, h, k : std_logic;
    signal s_x : string(1 to 6) := "      ";
    signal c_x : natural := 0;
    signal watch : boolean := false;
    signal tick : bit := '0';
    shared variable t : tally;
begin
    t1: entity sv2vhdl.sv_tran port map (a => m, b => h);
    t2: entity sv2vhdl.sv_tran port map (a => h, b => k);

    mon: process (x, watch)
    begin
        if watch'event then
            s_x <= "      "; c_x <= 0;
        elsif c_x < 6 then
            s_x(c_x + 1) <= chr(x); c_x <= c_x + 1;
        end if;
    end process;

    stim: process
    begin
        x <= '1';
        wait for 1 ns;
        t.check(x = '1' and m = 'Z' and k = 'Z', "thrice: at rest: " & chr(x) & chr(m) & chr(k));
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".x", path & ".m");
        tick <= not tick; wait on tick;         -- the next delta cycle
        sv_net_short(path & ".x", path & ".m", false);
        tick <= not tick; wait on tick;         -- and the one after
        sv_net_short(path & ".x", path & ".k");
        x <= '0';
        wait for 1 ns;
        t.check(s_x = "0     ", "thrice: joined to one end of two switches for a cycle, then to the other "
                & "end as its driver changes: the driven wire has its driver's event and no other: " & s_x);
        t.check(k = '0' and h = '0' and m = '0', "thrice: at rest: " & chr(k) & chr(h) & chr(m));
        t.done("a wire that is moved a second time in one time step");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_fork is
    generic (path : string := ".resolver5_fork");
end entity;

architecture test of resolver5_fork is
    -- 1: p1 -sv_tran- r1 -sv_tran- q1, and a wire rr1 on r1 by a switch that is written first, so that r1
    --    is the first wire that the kernel has.  x1 is driven and on p1.  In one cycle x1 is moved to q1
    --    as its driver changes, and a plain signal z1 is shorted to r1: a third net is put together in
    --    the cycle of the move, between the net that the wire leaves and the one that it comes to
    -- 2: a2 - b2 - c2 in a row; x2 has a switch of its own (to xs2) that is written after them, so that
    --    c2 comes before x2 for the kernel: x2, on a2, is moved to c2 as its driver changes -- the order
    --    in which the kernel has the wires is nothing to what the ends of the switches are told
    signal r1, rr1, p1, q1, x1, z1 : std_logic;
    signal a2, b2, c2, x2, xs2 : std_logic;
    signal s_1, s_2 : string(1 to 6) := "      ";
    signal c_1, c_2 : natural := 0;
    signal watch : boolean := false;
    shared variable t : tally;
begin
    t0: entity sv2vhdl.sv_tran port map (a => r1, b => rr1);
    t1: entity sv2vhdl.sv_tran port map (a => p1, b => r1);
    t2: entity sv2vhdl.sv_tran port map (a => r1, b => q1);
    u1: entity sv2vhdl.sv_tran port map (a => a2, b => b2);
    u2: entity sv2vhdl.sv_tran port map (a => b2, b => c2);
    u3: entity sv2vhdl.sv_tran port map (a => x2, b => xs2);

    mon: process (x1, x2, watch)
    begin
        if watch'event then
            s_1 <= "      "; s_2 <= "      "; c_1 <= 0; c_2 <= 0;
        else
            if x1'event and c_1 < 6 then s_1(c_1 + 1) <= chr(x1); c_1 <= c_1 + 1; end if;
            if x2'event and c_2 < 6 then s_2(c_2 + 1) <= chr(x2); c_2 <= c_2 + 1; end if;
        end if;
    end process;

    stim: process
    begin
        x1 <= '1'; x2 <= '1';
        sv_net_short(path & ".x1", path & ".p1");
        sv_net_short(path & ".x2", path & ".a2");
        wait for 1 ns;
        t.check(q1 = '1' and rr1 = '1' and c2 = '1' and xs2 = '1', "fork: at rest: " & chr(q1) & chr(rr1)
                & chr(c2) & chr(xs2));
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".x1", path & ".p1", false);
        sv_net_short(path & ".x1", path & ".q1");
        sv_net_short(path & ".r1", path & ".z1");
        x1 <= '0';
        sv_net_short(path & ".x2", path & ".a2", false);
        sv_net_short(path & ".x2", path & ".c2");
        x2 <= '0';
        wait for 1 ns;
        t.check(s_1 = "0     ", "fork: moved to the other side of a net that is put together in the same "
                & "cycle: the driven wire has its driver's event and no other: " & s_1);
        t.check(s_2 = "0     ", "fork: with the wire that is moved after the others for the kernel: " & s_2);
        t.check(p1 = '0' and r1 = '0' and z1 = '0' and rr1 = '0' and a2 = '0' and b2 = '0' and xs2 = '0',
                "fork: at rest: " & chr(p1) & chr(r1) & chr(z1) & chr(rr1) & chr(a2) & chr(b2) & chr(xs2));
        t.done("a moved wire with another net put together beside its way, the wires in either order");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_round is
    generic (path : string := ".resolver5_round");
end entity;

architecture test of resolver5_round is
    -- a -sv_tran- b and d -sv_tran- e, two switches that nothing joins; x is driven and on a.  In one
    -- cycle x is taken off a, b and d are shorted, and x is shorted to e: the way from where x was to
    -- where it is goes through a net that this very cycle puts together.
    --   1: x1's driver changes in that cycle
    --   2: x2's driver changes one delta cycle later
    signal x1, a1, b1, d1, e1 : std_logic;
    signal x2, a2, b2, d2, e2 : std_logic;
    signal s_1, s_2 : string(1 to 6) := "      ";
    signal c_1, c_2 : natural := 0;
    signal watch : boolean := false;
    signal tick : bit := '0';
    shared variable t : tally;
begin
    t1a: entity sv2vhdl.sv_tran port map (a => a1, b => b1);
    t1b: entity sv2vhdl.sv_tran port map (a => d1, b => e1);
    t2a: entity sv2vhdl.sv_tran port map (a => a2, b => b2);
    t2b: entity sv2vhdl.sv_tran port map (a => d2, b => e2);

    mon: process (x1, x2, watch)
    begin
        if watch'event then
            s_1 <= "      "; s_2 <= "      "; c_1 <= 0; c_2 <= 0;
        else
            if x1'event and c_1 < 6 then s_1(c_1 + 1) <= chr(x1); c_1 <= c_1 + 1; end if;
            if x2'event and c_2 < 6 then s_2(c_2 + 1) <= chr(x2); c_2 <= c_2 + 1; end if;
        end if;
    end process;

    stim: process
    begin
        x1 <= '1'; x2 <= '1';
        sv_net_short(path & ".x1", path & ".a1");
        sv_net_short(path & ".x2", path & ".a2");
        wait for 1 ns;
        t.check(b1 = '1' and e1 = 'Z' and b2 = '1' and e2 = 'Z', "round: at rest: " & chr(b1) & chr(e1)
                & chr(b2) & chr(e2));
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".x1", path & ".a1", false);
        sv_net_short(path & ".b1", path & ".d1");
        sv_net_short(path & ".x1", path & ".e1");
        x1 <= '0';
        sv_net_short(path & ".x2", path & ".a2", false);
        sv_net_short(path & ".b2", path & ".d2");
        sv_net_short(path & ".x2", path & ".e2");
        tick <= not tick; wait on tick;         -- the next delta cycle
        x2 <= '0';
        wait for 1 ns;
        t.check(s_1 = "0     ", "round: the way back through a net of the same cycle: the driven wire has "
                & "its driver's event and no other: " & s_1);
        t.check(s_2 = "0     ", "round: the driver one cycle after the shorts: " & s_2);
        t.check(a1 = '0' and b1 = '0' and d1 = '0' and a2 = '0' and b2 = '0' and d2 = '0', "round: at rest: "
                & chr(a1) & chr(b1) & chr(d1) & chr(a2) & chr(b2) & chr(d2));
        t.done("a moved wire whose way back is through a net that the same cycle puts together");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_edge is
    generic (path : string := ".resolver5_edge");
end entity;

architecture test of resolver5_edge is
    -- a -sv_tran- b -sv_tran- c -sv_tran- d, a is a clock and the only driver.  One delta cycle after
    -- each edge of a, shorts change beside the row: the edge is on its way through the switches, and
    -- stays on it.
    --   1: a wire p1 that nothing drives is moved from b1 to c1, or back
    --   2: a second switch from b2 (to cx2) comes to be in parallel with the one to c2, or leaves it
    signal a1, b1, c1, d1, p1 : std_logic;
    signal a2, b2, c2, d2, cx2 : std_logic;
    signal n_c1, n_d1, rise_c1, fall_c1, rise_d1, fall_d1 : natural := 0;
    signal n_c2, n_d2, rise_c2, fall_c2, rise_d2, fall_d2 : natural := 0;
    signal go : boolean := false;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => a1, b => b1);
    s2: entity sv2vhdl.sv_tran port map (a => b1, b => c1);
    s3: entity sv2vhdl.sv_tran port map (a => c1, b => d1);
    u1: entity sv2vhdl.sv_tran port map (a => a2, b => b2);
    u2: entity sv2vhdl.sv_tran port map (a => b2, b => c2);
    u3: entity sv2vhdl.sv_tran port map (a => c2, b => d2);
    ux: entity sv2vhdl.sv_tran port map (a => b2, b => cx2);

    mover: process (a1)
        variable there : boolean := false;
    begin
        if go then
            if there then
                sv_net_short(path & ".p1", path & ".c1", false);
                sv_net_short(path & ".p1", path & ".b1");
                sv_net_short(path & ".c2", path & ".cx2", false);
            else
                sv_net_short(path & ".p1", path & ".b1", false);
                sv_net_short(path & ".p1", path & ".c1");
                sv_net_short(path & ".c2", path & ".cx2");
            end if;
            there := not there;
        end if;
    end process;

    mon_c1: process (c1)
    begin
        if go then
            n_c1 <= n_c1 + 1;
            if rising_edge(c1) then rise_c1 <= rise_c1 + 1; end if;
            if falling_edge(c1) then fall_c1 <= fall_c1 + 1; end if;
        end if;
    end process;

    mon_d1: process (d1)
    begin
        if go then
            n_d1 <= n_d1 + 1;
            if rising_edge(d1) then rise_d1 <= rise_d1 + 1; end if;
            if falling_edge(d1) then fall_d1 <= fall_d1 + 1; end if;
        end if;
    end process;

    mon_c2: process (c2)
    begin
        if go then
            n_c2 <= n_c2 + 1;
            if rising_edge(c2) then rise_c2 <= rise_c2 + 1; end if;
            if falling_edge(c2) then fall_c2 <= fall_c2 + 1; end if;
        end if;
    end process;

    mon_d2: process (d2)
    begin
        if go then
            n_d2 <= n_d2 + 1;
            if rising_edge(d2) then rise_d2 <= rise_d2 + 1; end if;
            if falling_edge(d2) then fall_d2 <= fall_d2 + 1; end if;
        end if;
    end process;

    stim: process
    begin
        a1 <= '0'; a2 <= '0';
        sv_net_short(path & ".p1", path & ".b1");
        wait for 1 ns;
        t.check(d1 = '0' and p1 = '0' and d2 = '0', "edge: at rest: " & chr(d1) & chr(p1) & chr(d2));
        go <= true;
        wait for 1 ns;
        for i in 1 to 2 loop
            a1 <= '1'; a2 <= '1'; wait for 1 ns;
            a1 <= '0'; a2 <= '0'; wait for 1 ns;
        end loop;
        t.check(n_c1 = 4 and rise_c1 = 2 and fall_c1 = 2, "edge: two switches from the clock, where the wire "
                & "comes and goes: " & natural'image(n_c1) & " events, " & natural'image(rise_c1)
                & " rising and " & natural'image(fall_c1) & " falling edges");
        t.check(n_d1 = 4 and rise_d1 = 2 and fall_d1 = 2, "edge: three switches from the clock: "
                & natural'image(n_d1) & " events, " & natural'image(rise_d1) & " rising and "
                & natural'image(fall_d1) & " falling edges");
        t.check(n_c2 = 4 and rise_c2 = 2 and fall_c2 = 2, "edge: behind the switch that a second one comes "
                & "to be in parallel with: " & natural'image(n_c2) & " events, " & natural'image(rise_c2)
                & " rising and " & natural'image(fall_c2) & " falling edges");
        t.check(n_d2 = 4 and rise_d2 = 2 and fall_d2 = 2, "edge: and one switch further on: "
                & natural'image(n_d2) & " events, " & natural'image(rise_d2) & " rising and "
                & natural'image(fall_d2) & " falling edges");
        t.done("shorts that change one delta cycle after an edge that is on its way through switches");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_offring is
    generic (path : string := ".resolver5_offring");
end entity;

architecture test of resolver5_offring is
    -- a -sv_tran- b -sv_tran- c, and a third switch between a and c that is off all the time: a ring of
    -- switches that nothing goes round.  x is driven and on a; in one cycle it is moved to c as its driver
    -- changes: what it said is on its way through the two switches that pass, not through the one that
    -- is off.  Twice, the switch that is off written last and written first: the same events on every
    -- wire
    signal x1, a1, b1, c1 : std_logic;
    signal x2, a2, b2, c2 : std_logic;
    signal off : std_logic := '0';
    signal s_x1, s_b1, s_a1, s_x2, s_b2, s_a2 : string(1 to 6) := "      ";
    signal c_x1, c_b1, c_a1, c_x2, c_b2, c_a2 : natural := 0;
    signal watch : boolean := false;
    shared variable t : tally;
begin
    p1: entity sv2vhdl.sv_tran port map (a => a1, b => b1);
    q1: entity sv2vhdl.sv_tran port map (a => b1, b => c1);
    o1: entity sv2vhdl.sv_tranif1 port map (a => a1, b => c1, ctrl => off);
    o2: entity sv2vhdl.sv_tranif1 port map (a => a2, b => c2, ctrl => off);
    p2: entity sv2vhdl.sv_tran port map (a => a2, b => b2);
    q2: entity sv2vhdl.sv_tran port map (a => b2, b => c2);

    mon: process (x1, b1, a1, x2, b2, a2, watch)
    begin
        if watch'event then
            s_x1 <= "      "; s_b1 <= "      "; s_a1 <= "      "; c_x1 <= 0; c_b1 <= 0; c_a1 <= 0;
            s_x2 <= "      "; s_b2 <= "      "; s_a2 <= "      "; c_x2 <= 0; c_b2 <= 0; c_a2 <= 0;
        else
            if x1'event and c_x1 < 6 then s_x1(c_x1 + 1) <= chr(x1); c_x1 <= c_x1 + 1; end if;
            if b1'event and c_b1 < 6 then s_b1(c_b1 + 1) <= chr(b1); c_b1 <= c_b1 + 1; end if;
            if a1'event and c_a1 < 6 then s_a1(c_a1 + 1) <= chr(a1); c_a1 <= c_a1 + 1; end if;
            if x2'event and c_x2 < 6 then s_x2(c_x2 + 1) <= chr(x2); c_x2 <= c_x2 + 1; end if;
            if b2'event and c_b2 < 6 then s_b2(c_b2 + 1) <= chr(b2); c_b2 <= c_b2 + 1; end if;
            if a2'event and c_a2 < 6 then s_a2(c_a2 + 1) <= chr(a2); c_a2 <= c_a2 + 1; end if;
        end if;
    end process;

    stim: process
    begin
        x1 <= '1'; x2 <= '1';
        sv_net_short(path & ".x1", path & ".a1");
        sv_net_short(path & ".x2", path & ".a2");
        wait for 1 ns;
        t.check(c1 = '1' and c2 = '1', "offring: at rest: " & chr(c1) & chr(c2));
        watch <= not watch; wait for 1 ns;
        sv_net_short(path & ".x1", path & ".a1", false);
        sv_net_short(path & ".x1", path & ".c1");
        x1 <= '0';
        sv_net_short(path & ".x2", path & ".a2", false);
        sv_net_short(path & ".x2", path & ".c2");
        x2 <= '0';
        wait for 1 ns;
        t.check(s_x1 = "0     ", "offring: the driven wire has its driver's event and no other: " & s_x1);
        t.check(s_x2 = s_x1 and s_b2 = s_b1 and s_a2 = s_a1, "offring: the same with the switch that is off "
                & "written first: " & s_x2 & "/" & s_b2 & "/" & s_a2 & " against " & s_x1 & "/" & s_b1 & "/"
                & s_a1);
        t.check(a1 = '0' and b1 = '0' and a2 = '0' and b2 = '0', "offring: at rest: " & chr(a1) & chr(b1)
                & chr(a2) & chr(b2));
        t.done("a wire moved along a ring that a switch that is off closes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_m4 is
    port (o : out std_logic; d : in std_logic);
end entity;

architecture a of resolver5_m4 is
begin
    o <= d;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver5_io4 is
    port (p : inout std_logic; d : in std_logic);
end entity;

architecture a of resolver5_io4 is
begin
    p <= d;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver5_rd4 is
    port (i : in std_logic_vector(1 downto 0); seen : out std_logic_vector(1 downto 0));
end entity;

architecture a of resolver5_rd4 is
begin
    seen <= i;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_twice is
    generic (path : string := ".resolver5_twice");
end entity;

architecture test of resolver5_twice is
    -- Wires a and b with a switch between them and a short a-b, a is driven: the short goes out in the
    -- cycle in which the driver changes, and the switch passes what the short did.  Beside them e and f,
    -- the same, with nothing in common: a function in a port map takes the short e-f out while the kernel
    -- calculates the driving values of that very cycle, in a cycle that has a second pass over them --
    -- the nets are made a second time in that update phase.  (By the third review.)
    signal a, b, q, e, f, s : std_logic;
    signal d : std_logic := 'Z';
    signal a2, seen : std_logic_vector(1 downto 0);
    signal d0, d1 : std_logic := '0';
    signal tick : bit := '0';
    signal s_a, s_q, s_b : string(1 to 6) := "      ";
    signal c_a, c_q, c_b : natural := 0;
    signal n_e, n_f, x_a : natural := 0;
    signal watch : boolean := false;
    shared variable t : tally;
    shared variable armed, cut_done : flag;

    impure function cut (v : std_logic) return std_logic is
        variable ok : boolean;
    begin
        if v = '1' and armed.get then
            armed.set(false);
            ok := sv_net_short(path & ".e", path & ".f", false);
            cut_done.set(ok);
        end if;
        return v;
    end function;

    function cv2 (v : std_logic_vector) return std_logic_vector is
    begin
        return v;
    end function;
begin
    sw1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    sw2: entity sv2vhdl.sv_tran port map (a => e, b => f);
    u: entity work.resolver5_m4 port map (cut(o) => s, d => d);
    a2(0) <= d0;
    uio: entity work.resolver5_io4 port map (p => a2(1), d => d1);
    urd: entity work.resolver5_rd4 port map (i => cv2(a2), seen => seen);

    mon_e: process (e) begin n_e <= n_e + 1; end process;
    mon_f: process (f) begin n_f <= n_f + 1; end process;

    mon: process (a, q, b, watch)
    begin
        if watch'event then
            s_a <= "      "; s_q <= "      "; s_b <= "      "; c_a <= 0; c_q <= 0; c_b <= 0;
        else
            if a'event and c_a < 6 then s_a(c_a + 1) <= chr(a); c_a <= c_a + 1; end if;
            if q'event and c_q < 6 then s_q(c_q + 1) <= chr(q); c_q <= c_q + 1; end if;
            if b'event and c_b < 6 then s_b(c_b + 1) <= chr(b); c_b <= c_b + 1; end if;
            if a'event and a = 'X' then x_a <= x_a + 1; end if;
        end if;
    end process;

    stim: process
        variable e0, f0 : natural;
    begin
        a <= '1'; q <= '1'; e <= '1';
        sv_net_short(path & ".a", path & ".b");
        sv_net_short(path & ".e", path & ".f");
        wait for 1 ns;
        t.check(a = '1' and b = '1' and e = '1' and f = '1', "twice: at rest: " & chr(a) & chr(b) & chr(e) & chr(f));
        watch <= not watch; wait for 1 ns;
        e0 := n_e; f0 := n_f;
        armed.set(true);
        d <= '1'; d0 <= '1'; d1 <= '1';     -- the function sees the 1 two cycles from here, in a cycle with two passes
        tick <= '1'; wait on tick;
        sv_net_short(path & ".a", path & ".b", false);     -- gone in that cycle
        a <= '0'; q <= '0';                                      -- and the driver changes in it
        wait for 1 ns;
        t.check(cut_done.get, "twice: the function took the short e-f out while the kernel calculated");
        t.check(s_q = "0     " and s_a = s_q and x_a = 0, "twice: the driven wire has the events of a plain "
                & "signal with its driver: " & s_a & ", at X " & natural'image(x_a) & " times");
        t.check(s_b = "0     ", "twice: the wire behind the switch follows: " & s_b);
        t.check(n_e = e0 and n_f = f0 and f = '1', "twice: the other two wires, whose short the function "
                & "took out, have " & natural'image(n_e - e0 + n_f - f0) & " events");
        t.done("the nets made a second time in one update phase");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- What the seventh review found.
--   resolver5_second: another driver's value on the net that a moved wire comes to, through switches: the two are
--               against each other for the cycle of the move
--   resolver5_beside4: a switch that comes off a short, or goes across one again, while an edge is on its way
--               through the switches beside it: the edge goes on
--   resolver5_left:   a net of three wires that loses one: the wire behind the switch on it has what is left of
--               the net, in the same cycle
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_second is
    generic (path : string := ".resolver5_second");
end entity;

architecture test of resolver5_second is
    -- t -sv_tran- e -sv_tran- f in a row; y is driven and on e; t has a driver of its own that says
    -- nothing at first.  In one cycle t's driver begins to drive what y drives (no wire changes), and
    --   1: nothing else happens
    --   2: a wire that nothing drives is shorted to t
    --   3: such a wire is shorted to f
    -- One cycle later y is moved from e to f as its driver changes, and in the cycle after that its
    -- driver changes back.  A switch has no delay: what t's driver says is on f, through the two
    -- switches, in the very cycle in which y comes there with another value.  The two are against each
    -- other for that cycle ('X') and at one again in the next: y has these two events and no other.
    -- (Left to their processes the switches were a delta cycle behind each, and y never met the other
    -- driver's value -- or met what was left of its own.)
    --   4: u -sv_tran- ta, ta shorted to tb, tb -sv_tran- e -sv_tran- f: tb's driver begins to drive, a
    --      wire with a weak driver is shorted to u in that cycle, and the short ta-tb goes out as y is
    --      moved
    --   5: t -sv_tran- u -sv_tran- e -sv_tran- f -sv_tran- g: y is moved from e to g, two switches on,
    --      one cycle after t's driver began to drive
    --   6: e -sv_tran- f -sv_tran- g -sv_tran- h, and v -sv_tran- f: v's driver begins to drive, and two
    --      cycles later y is moved from e to h, the far end of the row
    --   7: y, n and z are one net by two shorts, with a switch across the short n-z; n -sv_tran- f
    --      -sv_tran- g.  z has a driver of its own that begins to drive, and one cycle later y is moved
    --      to g while the short n-z goes out as well: the switch that was across it passes z's value on
    signal t1, e1, f1, y1 : std_logic;
    signal t2, e2, f2, y2, z2 : std_logic;
    signal t3, e3, f3, y3, z3 : std_logic;
    signal u4, q4, b4, ta4, tb4, e4, f4, y4 : std_logic;
    signal t5, u5, e5, f5, g5, y5 : std_logic;
    signal v6, e6, f6, g6, h6, y6 : std_logic;
    signal y7, n7, z7, f7, g7 : std_logic;
    signal s_1, s_2, s_3, s_4, s_5, s_6, s_7 : string(1 to 6) := "      ";
    signal c_1, c_2, c_3, c_4, c_5, c_6, c_7 : natural := 0;
    signal watch : boolean := false;
    signal tick : bit := '0';
    shared variable t : tally;
begin
    a1: entity sv2vhdl.sv_tran port map (a => t1, b => e1);
    b1: entity sv2vhdl.sv_tran port map (a => e1, b => f1);
    a2: entity sv2vhdl.sv_tran port map (a => t2, b => e2);
    b2: entity sv2vhdl.sv_tran port map (a => e2, b => f2);
    a3: entity sv2vhdl.sv_tran port map (a => t3, b => e3);
    b3: entity sv2vhdl.sv_tran port map (a => e3, b => f3);
    o4: entity sv2vhdl.sv_tran port map (a => u4, b => ta4);
    a4: entity sv2vhdl.sv_tran port map (a => tb4, b => e4);
    c4: entity sv2vhdl.sv_tran port map (a => e4, b => f4);
    o5: entity sv2vhdl.sv_tran port map (a => t5, b => u5);
    a5: entity sv2vhdl.sv_tran port map (a => u5, b => e5);
    c5: entity sv2vhdl.sv_tran port map (a => e5, b => f5);
    d5: entity sv2vhdl.sv_tran port map (a => f5, b => g5);
    a6: entity sv2vhdl.sv_tran port map (a => e6, b => f6);
    b6: entity sv2vhdl.sv_tran port map (a => f6, b => g6);
    c6: entity sv2vhdl.sv_tran port map (a => g6, b => h6);
    o6: entity sv2vhdl.sv_tran port map (a => v6, b => f6);
    x7: entity sv2vhdl.sv_tran port map (a => n7, b => z7);
    a7: entity sv2vhdl.sv_tran port map (a => n7, b => f7);
    b7: entity sv2vhdl.sv_tran port map (a => f7, b => g7);

    mon: process (y1, y2, y3, y4, y5, y6, y7, watch)
    begin
        if watch'event then
            s_1 <= "      "; s_2 <= "      "; s_3 <= "      "; s_4 <= "      "; s_5 <= "      ";
            c_1 <= 0; c_2 <= 0; c_3 <= 0; c_4 <= 0; c_5 <= 0;
            s_6 <= "      "; c_6 <= 0; s_7 <= "      "; c_7 <= 0;
        else
            if y7'event and c_7 < 6 then s_7(c_7 + 1) <= chr(y7); c_7 <= c_7 + 1; end if;
            if y6'event and c_6 < 6 then s_6(c_6 + 1) <= chr(y6); c_6 <= c_6 + 1; end if;
            if y1'event and c_1 < 6 then s_1(c_1 + 1) <= chr(y1); c_1 <= c_1 + 1; end if;
            if y2'event and c_2 < 6 then s_2(c_2 + 1) <= chr(y2); c_2 <= c_2 + 1; end if;
            if y3'event and c_3 < 6 then s_3(c_3 + 1) <= chr(y3); c_3 <= c_3 + 1; end if;
            if y4'event and c_4 < 6 then s_4(c_4 + 1) <= chr(y4); c_4 <= c_4 + 1; end if;
            if y5'event and c_5 < 6 then s_5(c_5 + 1) <= chr(y5); c_5 <= c_5 + 1; end if;
        end if;
    end process;

    stim: process
    begin
        y1 <= '1'; y2 <= '1'; y3 <= '1'; y4 <= '1'; y5 <= '1'; y6 <= '1'; y7 <= '1';
        t1 <= 'Z'; t2 <= 'Z'; t3 <= 'Z'; tb4 <= 'Z'; t5 <= 'Z'; v6 <= 'Z'; z7 <= 'Z';
        sv_net_short(path & ".y7", path & ".n7");
        sv_net_short(path & ".n7", path & ".z7");
        sv_net_short(path & ".e6", path & ".y6");
        q4 <= 'L'; u4 <= 'H';
        sv_net_short(path & ".e1", path & ".y1");
        sv_net_short(path & ".e2", path & ".y2");
        sv_net_short(path & ".e3", path & ".y3");
        sv_net_short(path & ".q4", path & ".b4");
        sv_net_short(path & ".ta4", path & ".tb4");
        sv_net_short(path & ".e4", path & ".y4");
        sv_net_short(path & ".e5", path & ".y5");
        wait for 1 ns;
        t.check(f1 = '1' and f2 = '1' and f3 = '1' and f4 = '1' and g5 = '1' and t5 = '1' and h6 = '1'
                and v6 = '1', "second: at rest: " & chr(f1) & chr(f2) & chr(f3) & chr(f4) & chr(g5) & chr(t5)
                & chr(h6) & chr(v6));
        watch <= not watch; wait for 1 ns;
        -- the other driver begins to drive; what else happens in that cycle
        t1 <= '1'; t2 <= '1'; t3 <= '1'; tb4 <= '1'; t5 <= '1'; v6 <= '1'; z7 <= '1';
        sv_net_short(path & ".z2", path & ".t2");
        sv_net_short(path & ".z3", path & ".f3");
        sv_net_short(path & ".q4", path & ".u4");
        tick <= not tick; wait on tick;
        -- one cycle later: the driven wire is moved as its driver changes
        sv_net_short(path & ".e1", path & ".y1", false);
        sv_net_short(path & ".f1", path & ".y1");
        sv_net_short(path & ".e2", path & ".y2", false);
        sv_net_short(path & ".f2", path & ".y2");
        sv_net_short(path & ".e3", path & ".y3", false);
        sv_net_short(path & ".f3", path & ".y3");
        sv_net_short(path & ".ta4", path & ".tb4", false);
        sv_net_short(path & ".e4", path & ".y4", false);
        sv_net_short(path & ".f4", path & ".y4");
        sv_net_short(path & ".y7", path & ".n7", false);
        sv_net_short(path & ".n7", path & ".z7", false);
        sv_net_short(path & ".g7", path & ".y7");
        y1 <= '0'; y2 <= '0'; y3 <= '0'; y4 <= '0'; y7 <= '0';
        tick <= not tick; wait on tick;
        y1 <= '1'; y2 <= '1'; y3 <= '1'; y4 <= '1'; y7 <= '1';
        -- (6: what v's driver says is on f since the cycle before)
        sv_net_short(path & ".e6", path & ".y6", false);
        sv_net_short(path & ".h6", path & ".y6");
        y6 <= '0';
        tick <= not tick; wait on tick;
        y6 <= '1';
        -- (5: what t's driver says is on e since the cycle before)
        sv_net_short(path & ".e5", path & ".y5", false);
        sv_net_short(path & ".g5", path & ".y5");
        y5 <= '0';
        tick <= not tick; wait on tick;
        y5 <= '1';
        wait for 1 ns;
        t.check(s_1 = "X1    ", "second: another driver's value is on the net that the wire comes to, through "
                & "two switches: the two are against each other for the cycle of the move: " & s_1);
        t.check(s_2 = "X1    ", "second: with a wire shorted to that driver's net in the cycle before: " & s_2);
        t.check(s_3 = "X1    ", "second: with a wire shorted to the net that the driven wire comes to: " & s_3);
        t.check(s_4 = "X1    ", "second: with a short beside the other driver taken out as the wire is moved: "
                & s_4);
        t.check(s_5 = "X1    ", "second: the wire comes to a net two switches further from the other driver: "
                & s_5);
        t.check(s_6 = "X1    ", "second: the other driver is on a branch of the row, the wire comes to its far "
                & "end: " & s_6);
        t.check(s_7 = "X1    ", "second: the other driver is behind a switch that was across a short of the "
                & "wire's net: " & s_7);
        t.check(e1 = '1' and f1 = '1' and e2 = '1' and z2 = '1' and e3 = '1' and z3 = '1' and e4 = '1'
                and tb4 = '1' and e5 = '1' and f5 = '1' and g5 = '1', "second: at rest: " & chr(e1) & chr(f1)
                & chr(e2) & chr(z2) & chr(e3) & chr(z3) & chr(e4) & chr(tb4) & chr(e5) & chr(f5) & chr(g5));
        t.done("a moved wire and another driver's value on the net that it comes to");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_beside4 is
    generic (path : string := ".resolver5_beside4");
end entity;

architecture test of resolver5_beside4 is
    -- a, b: x (a clock, the only driver) -sv_tran- b -sv_tran- c.  A wire m that nothing drives is
    --    shorted to x, and a switch is between x and m: across the short it is nothing.  After each
    --    edge of x, m is moved -- from x to b (the switch comes off the short and is beside the first
    --    switch of the row), and with the next edge back (it goes across the short again): one delta
    --    cycle after the edge (a), and two (b).  Before and after, c has x's value through two
    --    switches: one event for each edge, and rising_edge / falling_edge see it
    -- c, d: the same one switch further from the clock: x - b - c - d, the switch between b and m, m
    --    moved between b and c, two cycles after the edge (c) and three (d)
    signal xa, ba, ca, ma : std_logic;
    signal xb, bb, cb, mb : std_logic;
    signal xc, bc, cc, dc, mc : std_logic;
    signal xd, bd, cd, dd, md : std_logic;
    signal n_a, r_a, f_a, n_b, r_b, f_b, n_c, r_c, f_c, n_d, r_d, f_d : natural := 0;
    signal tick : bit := '0';
    shared variable t : tally;
begin
    a1: entity sv2vhdl.sv_tran port map (a => xa, b => ba);
    a2: entity sv2vhdl.sv_tran port map (a => ba, b => ca);
    am: entity sv2vhdl.sv_tran port map (a => xa, b => ma);
    b1: entity sv2vhdl.sv_tran port map (a => xb, b => bb);
    b2: entity sv2vhdl.sv_tran port map (a => bb, b => cb);
    bm: entity sv2vhdl.sv_tran port map (a => xb, b => mb);
    c1: entity sv2vhdl.sv_tran port map (a => xc, b => bc);
    c2: entity sv2vhdl.sv_tran port map (a => bc, b => cc);
    c3: entity sv2vhdl.sv_tran port map (a => cc, b => dc);
    cm: entity sv2vhdl.sv_tran port map (a => bc, b => mc);
    d1: entity sv2vhdl.sv_tran port map (a => xd, b => bd);
    d2: entity sv2vhdl.sv_tran port map (a => bd, b => cd);
    d3: entity sv2vhdl.sv_tran port map (a => cd, b => dd);
    dm: entity sv2vhdl.sv_tran port map (a => bd, b => md);

    mon_a: process (ca)
    begin
        if now > 1 ns then
            n_a <= n_a + 1;
            if rising_edge(ca) then r_a <= r_a + 1; end if;
            if falling_edge(ca) then f_a <= f_a + 1; end if;
        end if;
    end process;

    mon_b: process (cb)
    begin
        if now > 1 ns then
            n_b <= n_b + 1;
            if rising_edge(cb) then r_b <= r_b + 1; end if;
            if falling_edge(cb) then f_b <= f_b + 1; end if;
        end if;
    end process;

    mon_c: process (dc)
    begin
        if now > 1 ns then
            n_c <= n_c + 1;
            if rising_edge(dc) then r_c <= r_c + 1; end if;
            if falling_edge(dc) then f_c <= f_c + 1; end if;
        end if;
    end process;

    mon_d: process (dd)
    begin
        if now > 1 ns then
            n_d <= n_d + 1;
            if rising_edge(dd) then r_d <= r_d + 1; end if;
            if falling_edge(dd) then f_d <= f_d + 1; end if;
        end if;
    end process;

    stim: process
        variable v : std_logic := '0';
    begin
        xa <= '0'; xb <= '0'; xc <= '0'; xd <= '0';
        sv_net_short(path & ".xa", path & ".ma");
        sv_net_short(path & ".xb", path & ".mb");
        sv_net_short(path & ".bc", path & ".mc");
        sv_net_short(path & ".bd", path & ".md");
        wait for 2 ns;
        t.check(ca = '0' and cb = '0' and dc = '0' and dd = '0', "beside: at rest: " & chr(ca) & chr(cb)
                & chr(dc) & chr(dd));
        for i in 1 to 4 loop
            v := not v;
            xa <= v; xb <= v; xc <= v; xd <= v;
            tick <= not tick; wait on tick;
            -- (the edge is on x; the nets are made anew one cycle after it)
            if v = '1' then
                sv_net_short(path & ".xa", path & ".ma", false);
                sv_net_short(path & ".ma", path & ".ba");
            else
                sv_net_short(path & ".ma", path & ".ba", false);
                sv_net_short(path & ".xa", path & ".ma");
            end if;
            tick <= not tick; wait on tick;
            -- (two cycles after it)
            if v = '1' then
                sv_net_short(path & ".xb", path & ".mb", false);
                sv_net_short(path & ".mb", path & ".bb");
                sv_net_short(path & ".bc", path & ".mc", false);
                sv_net_short(path & ".mc", path & ".cc");
            else
                sv_net_short(path & ".mb", path & ".bb", false);
                sv_net_short(path & ".xb", path & ".mb");
                sv_net_short(path & ".mc", path & ".cc", false);
                sv_net_short(path & ".bc", path & ".mc");
            end if;
            tick <= not tick; wait on tick;
            -- (three)
            if v = '1' then
                sv_net_short(path & ".bd", path & ".md", false);
                sv_net_short(path & ".md", path & ".cd");
            else
                sv_net_short(path & ".md", path & ".cd", false);
                sv_net_short(path & ".bd", path & ".md");
            end if;
            wait for 1 ns;
        end loop;
        t.check(n_a = 4 and r_a = 2 and f_a = 2, "beside: a switch off a short and across it again, one "
                & "cycle after each edge: two switches from the clock: " & natural'image(n_a) & " events, "
                & natural'image(r_a) & " rising and " & natural'image(f_a) & " falling edges");
        t.check(n_b = 4 and r_b = 2 and f_b = 2, "beside: two cycles after each edge: " & natural'image(n_b)
                & " events, " & natural'image(r_b) & " rising and " & natural'image(f_b) & " falling edges");
        t.check(n_c = 4 and r_c = 2 and f_c = 2, "beside: one switch further from the clock, two cycles after "
                & "each edge: " & natural'image(n_c) & " events, " & natural'image(r_c) & " rising and "
                & natural'image(f_c) & " falling edges");
        t.check(n_d = 4 and r_d = 2 and f_d = 2, "beside: one switch further, three cycles after each edge: "
                & natural'image(n_d) & " events, " & natural'image(r_d) & " rising and " & natural'image(f_d)
                & " falling edges");
        t.done("a switch that comes off a short beside an edge that is on its way");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_left is
    generic (path : string := ".resolver5_left");
end entity;

architecture test of resolver5_left is
    -- c is driven and shorted to a; a wire b that nothing drives is shorted to a as well; one switch
    -- from a to d, so that d has c's value through it.  ONE short is taken out, a-c: the net of a and b
    -- is what is left of a net.
    --   1: a driver of a's own takes over with the same value in that cycle: d has no event
    --   2: the same, d being the control of an sv_tranif1 between two driven wires: no event on them
    --   3: nothing takes over: d loses the value in the cycle in which a does, as with any change of a
    signal a1, b1, c1, d1 : std_logic;
    signal a2, b2, c2, d2, p2, q2 : std_logic;
    signal a3, b3, c3, d3 : std_logic;
    signal n_1, n_p, n_q, n_3 : natural := 0;
    signal same_3 : boolean := false;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => a1, b => d1);
    s2: entity sv2vhdl.sv_tran port map (a => a2, b => d2);
    g2: entity sv2vhdl.sv_tranif1 port map (a => p2, b => q2, ctrl => d2);
    s3: entity sv2vhdl.sv_tran port map (a => a3, b => d3);

    mon_1: process (d1) begin if now > 1 ns then n_1 <= n_1 + 1; end if; end process;
    mon_p: process (p2) begin if now > 1 ns then n_p <= n_p + 1; end if; end process;
    mon_q: process (q2) begin if now > 1 ns then n_q <= n_q + 1; end if; end process;

    mon_3: process (a3, d3)
    begin
        if now > 1 ns then
            if d3'event then n_3 <= n_3 + 1; end if;
            if d3'event and a3'event then same_3 <= true; end if;
        end if;
    end process;

    stim: process
    begin
        c1 <= '1'; c2 <= '1'; c3 <= '1'; p2 <= '1'; q2 <= '1';
        a1 <= 'Z'; a2 <= 'Z';
        sv_net_short(path & ".a1", path & ".c1");
        sv_net_short(path & ".a1", path & ".b1");
        sv_net_short(path & ".a2", path & ".c2");
        sv_net_short(path & ".a2", path & ".b2");
        sv_net_short(path & ".a3", path & ".c3");
        sv_net_short(path & ".a3", path & ".b3");
        wait for 2 ns;
        t.check(d1 = '1' and d2 = '1' and d3 = '1' and b1 = '1', "left: at rest: " & chr(d1) & chr(d2)
                & chr(d3) & chr(b1));
        sv_net_short(path & ".a1", path & ".c1", false);
        a1 <= '1';
        sv_net_short(path & ".a2", path & ".c2", false);
        a2 <= '1';
        sv_net_short(path & ".a3", path & ".c3", false);
        wait for 1 ns;
        t.check(n_1 = 0 and d1 = '1', "left: a net of three wires loses one as another driver takes over: the "
                & "wire behind the switch has " & natural'image(n_1) & " events, " & chr(d1));
        t.check(n_p = 0 and n_q = 0, "left: where that wire is the control of a switch between two driven "
                & "wires, these have " & natural'image(n_p) & " and " & natural'image(n_q) & " events");
        t.check(n_3 = 1 and same_3 and d3 = 'Z' and a3 = 'Z' and b3 = 'Z', "left: nothing takes over: the "
                & "wire behind the switch loses the value in the cycle in which the net does: "
                & natural'image(n_3) & " events, in the same cycle " & boolean'image(same_3) & ", "
                & chr(d3) & chr(a3) & chr(b3));
        t.done("a net of three wires that loses one");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver5_pkg.all;

entity resolver5_seq is
    generic (path : string := ".resolver5_seq");
end entity;

architecture test of resolver5_seq is
    -- a -sv_tran- b -sv_tran- c, a is driven, and shorts a-b and b-c: each switch is across a short.
    -- The shorts are taken out one delta cycle after the other: a-b first (1), b-c first (2).  Nothing
    -- was ever passed on by a switch, and nothing changes for any wire: no event
    -- 3, 4: the same with a third switch from c to a wire d, which passes on what c has: what b and c
    --    lose with the first short they have through the switch that was across it, at once -- no event
    --    there either, in either order
    -- 5: y is driven, and a wire z that nothing drives and that has no switch is shorted to it; p (driven)
    --    -sv_tran- q -sv_tran- r.  z is taken off y, and one delta cycle later shorted to q: the row has
    --    no event
    -- 6: y and w are driven with the same value and shorted to n; n -sv_tran- p -sv_tran- q.  y is taken
    --    off (n hears the same by w): no event.  In the NEXT time step a wire that nothing drives is
    --    shorted to p: no event
    signal a1, b1, c1 : std_logic;
    signal a2, b2, c2 : std_logic;
    signal a3, b3, c3, d3 : std_logic;
    signal a4, b4, c4, d4 : std_logic;
    signal y5, z5, p5, q5, r5 : std_logic;
    signal y6, w6, n6, p6, q6, b6 : std_logic;
    signal n_1, n_2, n_3, n_4, n_5, n_6 : natural := 0;
    signal tick : bit := '0';
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => a1, b => b1);
    t1: entity sv2vhdl.sv_tran port map (a => b1, b => c1);
    s2: entity sv2vhdl.sv_tran port map (a => a2, b => b2);
    t2: entity sv2vhdl.sv_tran port map (a => b2, b => c2);
    s3: entity sv2vhdl.sv_tran port map (a => a3, b => b3);
    t3: entity sv2vhdl.sv_tran port map (a => b3, b => c3);
    u3: entity sv2vhdl.sv_tran port map (a => c3, b => d3);
    s4: entity sv2vhdl.sv_tran port map (a => a4, b => b4);
    t4: entity sv2vhdl.sv_tran port map (a => b4, b => c4);
    u4: entity sv2vhdl.sv_tran port map (a => c4, b => d4);

    mon_1: process (a1, b1, c1) begin if now > 1 ns then n_1 <= n_1 + 1; end if; end process;
    mon_2: process (a2, b2, c2) begin if now > 1 ns then n_2 <= n_2 + 1; end if; end process;
    mon_3: process (a3, b3, c3, d3) begin if now > 1 ns then n_3 <= n_3 + 1; end if; end process;
    mon_4: process (a4, b4, c4, d4) begin if now > 1 ns then n_4 <= n_4 + 1; end if; end process;
    s5: entity sv2vhdl.sv_tran port map (a => p5, b => q5);
    t5: entity sv2vhdl.sv_tran port map (a => q5, b => r5);
    s6: entity sv2vhdl.sv_tran port map (a => n6, b => p6);
    t6: entity sv2vhdl.sv_tran port map (a => p6, b => q6);
    mon_5: process (p5, q5, r5) begin if now > 1 ns then n_5 <= n_5 + 1; end if; end process;
    mon_6: process (n6, p6, q6) begin if now > 1 ns then n_6 <= n_6 + 1; end if; end process;

    stim: process
    begin
        a1 <= '1'; a2 <= '1'; a3 <= '1'; a4 <= '1';
        y5 <= '1'; p5 <= '0'; y6 <= '1'; w6 <= '1';
        wait for 1 ns;
        sv_net_short(path & ".y5", path & ".z5");
        sv_net_short(path & ".y6", path & ".n6");
        sv_net_short(path & ".w6", path & ".n6");
        sv_net_short(path & ".a3", path & ".b3");
        sv_net_short(path & ".b3", path & ".c3");
        sv_net_short(path & ".a4", path & ".b4");
        sv_net_short(path & ".b4", path & ".c4");
        sv_net_short(path & ".a1", path & ".b1");
        sv_net_short(path & ".b1", path & ".c1");
        sv_net_short(path & ".a2", path & ".b2");
        sv_net_short(path & ".b2", path & ".c2");
        wait for 1 ns;
        t.check(c1 = '1' and c2 = '1' and d3 = '1' and d4 = '1' and n_1 = 0 and n_2 = 0 and n_3 = 0
                and n_4 = 0, "seq: at rest: " & chr(c1) & chr(c2) & chr(d3) & chr(d4));
        sv_net_short(path & ".a1", path & ".b1", false);
        sv_net_short(path & ".b2", path & ".c2", false);
        sv_net_short(path & ".a3", path & ".b3", false);
        sv_net_short(path & ".b4", path & ".c4", false);
        sv_net_short(path & ".y5", path & ".z5", false);
        sv_net_short(path & ".y6", path & ".n6", false);
        tick <= not tick; wait on tick;
        sv_net_short(path & ".z5", path & ".q5");
        sv_net_short(path & ".b1", path & ".c1", false);
        sv_net_short(path & ".a2", path & ".b2", false);
        sv_net_short(path & ".b3", path & ".c3", false);
        sv_net_short(path & ".a4", path & ".b4", false);
        wait for 1 ns;
        t.check(n_1 = 0 and b1 = '1' and c1 = '1', "seq: the short at the driver out, one cycle later the "
                & "other: the wires have " & natural'image(n_1) & " events, " & chr(b1) & chr(c1));
        t.check(n_2 = 0 and b2 = '1' and c2 = '1', "seq: the far short first: " & natural'image(n_2)
                & " events, " & chr(b2) & chr(c2));
        t.check(n_3 = 0 and c3 = '1' and d3 = '1', "seq: with a third switch behind, the short at the driver "
                & "first: " & natural'image(n_3) & " events, " & chr(c3) & chr(d3));
        t.check(n_4 = 0 and c4 = '1' and d4 = '1', "seq: with a third switch behind, the far short first: "
                & natural'image(n_4) & " events, " & chr(c4) & chr(d4));
        t.check(n_5 = 0 and q5 = '0' and r5 = '0' and z5 = '0', "seq: a wire without a switch off a driven net "
                & "and onto a row one cycle later: the row has " & natural'image(n_5) & " events, "
                & chr(q5) & chr(r5) & chr(z5));
        t.check(n_6 = 0 and q6 = '1', "seq: one of two drivers of a net leaves: " & natural'image(n_6)
                & " events, " & chr(q6));
        sv_net_short(path & ".b6", path & ".p6");
        wait for 1 ns;
        t.check(n_6 = 0 and q6 = '1' and b6 = '1', "seq: and a wire is shorted to the row in the next time "
                & "step: " & natural'image(n_6) & " events, " & chr(q6) & chr(b6));
        t.done("two shorts across two switches in a row, taken out one delta cycle after the other");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_short is end entity;

architecture test of resolver5_short is
begin
    u_chain: entity work.resolver5_chain generic map (path => ".resolver5_short.u_chain");
    u_hand: entity work.resolver5_hand generic map (path => ".resolver5_short.u_hand");
    u_init: entity work.resolver5_init generic map (path => ".resolver5_short.u_init");
    u_unres: entity work.resolver5_unres generic map (path => ".resolver5_short.u_unres");
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_kinds is end entity;

architecture test of resolver5_kinds is
begin
    u_two: entity work.resolver5_twokinds generic map (path => ".resolver5_kinds.u_two");
    u_l3d: entity work.resolver5_l3d generic map (path => ".resolver5_kinds.u_l3d");
    u_cvnet: entity work.resolver5_cvnet generic map (path => ".resolver5_kinds.u_cvnet");
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_topo is end entity;

architecture test of resolver5_topo is
begin
    u_sws: entity work.resolver5_sws generic map (path => ".resolver5_topo.u_sws");
    u_open: entity work.resolver5_open generic map (path => ".resolver5_topo.u_open");
    u_ring: entity work.resolver5_ring generic map (path => ".resolver5_topo.u_ring");
    u_par: entity work.resolver5_par generic map (path => ".resolver5_topo.u_par");
    u_across: entity work.resolver5_across generic map (path => ".resolver5_topo.u_across");
    u_star: entity work.resolver5_star generic map (path => ".resolver5_topo.u_star");
    u_bus: entity work.resolver5_bus generic map (path => ".resolver5_topo.u_bus");
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_mod is end entity;

architecture test of resolver5_mod is
begin
    u_inmod: entity work.resolver5_inmod generic map (path => ".resolver5_mod.u_inmod");
    u_up: entity work.resolver5_up generic map (path => ".resolver5_mod.u_up");
    u_str: entity work.resolver5_str generic map (path => ".resolver5_mod.u_str");
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_plug is end entity;

architecture test of resolver5_plug is
begin
    u_out: entity work.resolver5_out generic map (path => ".resolver5_plug.u_out");
    u_plain: entity work.resolver5_plain generic map (path => ".resolver5_plug.u_plain");
    u_count: entity work.resolver5_count generic map (path => ".resolver5_plug.u_count");
    u_start: entity work.resolver5_start generic map (path => ".resolver5_plug.u_start");
    u_bad: entity work.resolver5_bad generic map (path => ".resolver5_plug.u_bad");
    u_vec: entity work.resolver5_vec generic map (path => ".resolver5_plug.u_vec");
    u_names: entity work.resolver5_names generic map (path => ".resolver5_plug.u_names");
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_route is end entity;

architecture test of resolver5_route is
begin
    u_xsw: entity work.resolver5_xsw generic map (path => ".resolver5_route.u_xsw");
    u_xpar: entity work.resolver5_xpar generic map (path => ".resolver5_route.u_xpar");
    u_move: entity work.resolver5_move generic map (path => ".resolver5_route.u_move");
    u_spef: entity work.resolver5_spef generic map (path => ".resolver5_route.u_spef");
    u_lots: entity work.resolver5_lots generic map (path => ".resolver5_route.u_lots");
    u_stay: entity work.resolver5_stay generic map (path => ".resolver5_route.u_stay");
    u_unpar: entity work.resolver5_unpar generic map (path => ".resolver5_route.u_unpar");
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_port is end entity;

architecture test of resolver5_port is
begin
    u_byport: entity work.resolver5_byport generic map (path => ".resolver5_port.u_byport");
    u_endport: entity work.resolver5_endport generic map (path => ".resolver5_port.u_endport");
    u_own: entity work.resolver5_own generic map (path => ".resolver5_port.u_own");
    u_rank: entity work.resolver5_rank generic map (path => ".resolver5_port.u_rank");
    u_force: entity work.resolver5_force generic map (path => ".resolver5_port.u_force");
    u_drv: entity work.resolver5_drv generic map (path => ".resolver5_port.u_drv");
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_more is end entity;

architecture test of resolver5_more is
begin
    u_keep: entity work.resolver5_keep generic map (path => ".resolver5_more.u_keep");
    u_proc: entity work.resolver5_proc generic map (path => ".resolver5_more.u_proc");
    u_depth: entity work.resolver5_depth generic map (path => ".resolver5_more.u_depth");
    u_conv2: entity work.resolver5_conv2 generic map (path => ".resolver5_more.u_conv2");
    u_unacross: entity work.resolver5_unacross generic map (path => ".resolver5_more.u_unacross");
    u_proc2: entity work.resolver5_proc2 generic map (path => ".resolver5_more.u_proc2");
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_review is end entity;

architecture test of resolver5_review is
begin
    u_noswitch: entity work.resolver5_noswitch generic map (path => ".resolver5_review.u_noswitch");
    u_pins: entity work.resolver5_pins generic map (path => ".resolver5_review.u_pins");
    u_member: entity work.resolver5_member generic map (path => ".resolver5_review.u_member");
    u_rec: entity work.resolver5_rec generic map (path => ".resolver5_review.u_rec");
    u_frc: entity work.resolver5_frc generic map (path => ".resolver5_review.u_frc");
    u_l3dvec: entity work.resolver5_l3dvec generic map (path => ".resolver5_review.u_l3dvec");
    u_vnames: entity work.resolver5_vnames generic map (path => ".resolver5_review.u_vnames");
    u_late: entity work.resolver5_late generic map (path => ".resolver5_review.u_late");
    u_part: entity work.resolver5_part generic map (path => ".resolver5_review.u_part");
    u_two: entity work.resolver5_two generic map (path => ".resolver5_review.u_two");
    u_portstart: entity work.resolver5_portstart generic map (path => ".resolver5_review.u_portstart");
    u_long: entity work.resolver5_long generic map (path => ".resolver5_review.u_long");
    u_partmap: entity work.resolver5_partmap generic map (path => ".resolver5_review.u_partmap");
    u_portv: entity work.resolver5_portv generic map (path => ".resolver5_review.u_portv");
    u_inout: entity work.resolver5_inout generic map (path => ".resolver5_review.u_inout");
    u_oneway: entity work.resolver5_oneway generic map (path => ".resolver5_review.u_oneway");
    u_slice: entity work.resolver5_slice generic map (path => ".resolver5_review.u_slice");
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_parted is end entity;

architecture test of resolver5_parted is
begin
    u_parted: entity work.resolver5_tparted generic map (path => ".resolver5_parted.u_parted");
    u_parted2: entity work.resolver5_tparted2 generic map (path => ".resolver5_parted.u_parted2");
    u_chain: entity work.resolver5_tchain generic map (path => ".resolver5_parted.u_chain");
    u_outer: entity work.resolver5_outer generic map (path => ".resolver5_parted.u_outer");
end architecture;

------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity resolver5_asked is end entity;

architecture test of resolver5_asked is
begin
    u_order: entity work.resolver5_order generic map (path => ".resolver5_asked.u_order");
    u_takeover: entity work.resolver5_takeover generic map (path => ".resolver5_asked.u_takeover");
    u_strength: entity work.resolver5_strength generic map (path => ".resolver5_asked.u_strength");
    u_regroup: entity work.resolver5_regroup generic map (path => ".resolver5_asked.u_regroup");
    u_bothkinds: entity work.resolver5_bothkinds generic map (path => ".resolver5_asked.u_bothkinds");
    u_behind: entity work.resolver5_behind generic map (path => ".resolver5_asked.u_behind");
    u_swap: entity work.resolver5_swap generic map (path => ".resolver5_asked.u_swap");
    u_move: entity work.resolver5_move generic map (path => ".resolver5_asked.u_move");
    u_later: entity work.resolver5_later generic map (path => ".resolver5_asked.u_later");
    u_thrice: entity work.resolver5_thrice generic map (path => ".resolver5_asked.u_thrice");
    u_fork: entity work.resolver5_fork generic map (path => ".resolver5_asked.u_fork");
    u_round: entity work.resolver5_round generic map (path => ".resolver5_asked.u_round");
    u_edge: entity work.resolver5_edge generic map (path => ".resolver5_asked.u_edge");
    u_second: entity work.resolver5_second generic map (path => ".resolver5_asked.u_second");
    u_beside: entity work.resolver5_beside4 generic map (path => ".resolver5_asked.u_beside");
    u_left: entity work.resolver5_left generic map (path => ".resolver5_asked.u_left");
    u_seq: entity work.resolver5_seq generic map (path => ".resolver5_asked.u_seq");
end architecture;
EOF

nvc --std=2040 -a test.vhd

# A top with the plugin: each of its designs has to say PASSED, and nothing
# may be wrong, warned of or declined
run() {
  nvc --std=2040 -e resolver5_$1
  nvc --std=2040 -r --stop-time=100ns --load=$plugin resolver5_$1 \
    >$1.txt 2>&1 || { cat $1.txt; exit 1; }
  grep "kernel solver took\|kernel declined\|PASSED\|FAILED\|WRONG\|Warning\|is a short\|of the short\|by a short:\|left open" $1.txt
  [ $(grep -c "PASSED" $1.txt) = $2 ]
  if grep -q "FAILED\|WRONG\|Warning: \|kernel declined" $1.txt; then
    exit 1
  fi
}

# Shorts in a row, a handover, the first execution, wires without a
# resolution function
run short 4
grep -q "kernel solver took 4 net(s), 0 declined" short.txt
[ $(grep -c "resolver: .resolver5_short.u_chain.s[123] is a short: " short.txt) = 3 ]
# The four wires of the chain are one net, known by the first of them
grep -q -- "--- Net: .resolver5_short.u_chain.n0  (4 endpoints)" short.txt
[ $(grep -c "  and: .resolver5_short.u_chain.n[123]  (one net with it, by a short)" short.txt) = 3 ]
if grep -q -- "--- Net: .resolver5_short.u_chain.n[123] " short.txt; then
  exit 1
fi

# Wires of two kinds of logic.  (A debug build's assertions do not
# elaborate a switch on a logic3d signal: x_map_signal wants the scalars of
# the two of one size)
if nvc --std=2040 -e resolver5_kinds 2>kinds_elab.txt; then
  nvc --std=2040 -r --stop-time=100ns --load=$plugin resolver5_kinds \
    >kinds.txt 2>&1 || { cat kinds.txt; exit 1; }
  grep "kernel solver took\|kernel declined\|PASSED\|FAILED\|WRONG\|Warning" kinds.txt
  [ $(grep -c "PASSED" kinds.txt) = 3 ]
  if grep -q "FAILED\|WRONG\|Warning: \|kernel declined" kinds.txt; then
    exit 1
  fi
  grep -q "kernel solver took 3 net(s), 0 declined" kinds.txt
elif grep -q "x_map_signal: Assertion .src_n->size == dst_n->size" kinds_elab.txt; then
  echo "switches on logic3d signals are not elaborated by this build"
else
  cat kinds_elab.txt
  exit 1
fi

# Shorts and switches together
run topo 7
# A short with an end left open joins nothing, and its pins are on no net
[ $(grep -c "resolver: the short .resolver5_topo.u_open.s[12] has an end left open: it joins nothing" topo.txt) = 2 ]
if grep -q -- "--- Net: .resolver5_topo.u_open" topo.txt; then exit 1; fi
# A switch across a short stays on its wires for the kernel, which makes
# nothing of it while the short is there
grep -q "the two ends of .resolver5_topo.u_across.t1 are on one net, .resolver5_topo.u_across.a, by a short: the switch is nothing while that is there" topo.txt
[ $(grep -c "  (a switch across a short of this net)" topo.txt) = 2 ]
# Forty-one wires, one net
grep -q -- "--- Net: .resolver5_topo.u_star.hub  (41 endpoints)" topo.txt
# Each bit of the one vector with a bit of the other
[ $(grep -c -- "--- Net: .resolver5_topo.u_bus.v([0-7])  (2 endpoints)" topo.txt) = 8 ]

# In modules, and strengths
run mod 3
# The module with both its ports on one signal: the short joins nothing
grep -q "the two ends of the short .resolver5_mod.u_inmod.u2.s are on one net, .resolver5_mod.u_inmod.z" mod.txt
# The two wires that ports of mode out drive, and the ports through which
# the net is reached
grep -q -- "--- Net: .resolver5_mod.u_up.x  (4 endpoints)" mod.txt
grep -q "  and: .resolver5_mod.u_up.y  (one net with it, by a short)" mod.txt
grep -q "  through: .resolver5_mod.u_up.u2.u.o" mod.txt

# Shorts that come and go
run plug 7
run when 1
run route 7
run port 6
# The net that ends at a port is a wire by the name of that port
grep -q -- "--- Net: .resolver5_port.u_endport.u.o  (2 endpoints)" port.txt
grep -q "  ends at a port of its module" port.txt

run more 6
# (by itself: what the two wires of a switch do in each cycle is looked at)
run parted 4
# Switches when the nets are made anew (by itself, as the last)
run asked 17
run review 17
# The switch across the short of the design is on its wires for the kernel
grep -q "the two ends of .resolver5_review.u_noswitch.t1 are on one net, .resolver5_review.u_noswitch.a, by a short" review.txt
# The two wires with long names are known by names that are short for
# theirs, and the kernel is told the short between them by the whole names
[ $(grep -c "  short for a name of 5[0-9][0-9] characters, which ends" review.txt) = 2 ]

# A top by itself: what it says is looked at below
alone() {
  nvc --std=2040 -e resolver5_$1
  nvc --std=2040 -r --stop-time=100ns --load=$plugin resolver5_$1 \
    >$1.txt 2>&1 || { cat $1.txt; exit 1; }
  grep "kernel solver took\|kernel declined\|PASSED\|FAILED\|WRONG\|Warning" $1.txt
  [ $(grep -c "PASSED" $1.txt) = 1 ]
  if grep -q "FAILED\|WRONG" $1.txt; then exit 1; fi
}

# Signals forced in the cycle in which what a port's function brings into
# them changes.  (By itself: beside a net that is written twice in that
# cycle the function is called again anyway)
alone frcconv
if grep -q "Warning: " frcconv.txt; then exit 1; fi

# The nets made a second time in one update phase: a function in a port map
# takes a short out while the kernel calculates the driving values.  (By
# itself: the cycle has to have a second pass over them)
alone twice
if grep -q "Warning: " twice.txt; then exit 1; fi

# A wire that is moved along a ring that a switch that is off closes: the
# plugin says that there is a ring (in a note: the solver has its switches,
# and solves it as a whole)
alone offring
if grep -q "Warning: " offring.txt; then exit 1; fi
grep -q "switches join nets in a ring, 2 time(s): .* solves the nets of a ring as a whole" offring.txt

# A ring of switches that a short closes is a ring, which is said
alone swring
if grep -q "Warning: " swring.txt; then exit 1; fi
grep -q "switches join nets in a ring, 1 time(s): .* solves the nets of a ring as a whole" swring.txt

# A wire that the solver does not take (an integer): the short onto it
# joins nothing, which is said, and the wire of logic is the solver's
alone decl
[ $(grep -c "Warning: " decl.txt) = 1 ]
grep -q "the kernel's net solver does not take .resolver5_decl.zi, a wire of the net of .resolver5_decl.sx: the shorts onto it join nothing" decl.txt
grep -q "kernel solver took 1 net(s), 1 declined" decl.txt

# A short that is asked for where a signal gets its initial value is
# refused, with the reason; and the procedure says what it did not do
alone early
[ $(grep -c "Warning: " early.txt) = 1 ]
grep -q "a short between .resolver5_early.a and .resolver5_early.b is not put in: the names of nets are looked up through VHPI" early.txt
alone warn
[ $(grep -c "Warning: " warn.txt) = 2 ]
grep -q "sv_net_short: no short put between .resolver5_warn.a and .resolver5_warn.i: not both are nets that can have one" warn.txt
grep -q "sv_net_short: no short between .resolver5_warn.a and .resolver5_warn.b to take out" warn.txt

# A ring without a delay has no value to settle at: the run ends, and nvc
# says which net
nvc --std=2040 -e resolver5_osc
if nvc --std=2040 -r --stop-time=100ns --load=$plugin resolver5_osc \
     >osc.txt 2>&1; then
  cat osc.txt
  exit 1
fi
grep "Fatal\|FAILED" osc.txt
grep -q "was written 10000 times in one simulation cycle: it has no value to settle at" osc.txt
if grep -q "FAILED" osc.txt; then exit 1; fi

# The names of nets are looked up through VHPI, which nvc has when it runs
# with a plugin: without one a short is not put in, and that is said
nvc --std=2040 -e resolver5_spef
nvc --std=2040 -r --stop-time=100ns resolver5_spef >noplug.txt 2>&1 || true
grep "Warning: \|PASSED\|FAILED" noplug.txt
[ $(grep -c "is not put in: the names of nets are looked up through VHPI, which nvc has while a design runs with a plugin loaded" noplug.txt) = 1 ]
grep -q "FAILED an ideal wire replaced by a delay and put back" noplug.txt

# The shorts are the kernel's solver's: with it off the wires that a short
# joins are not joined, which is said of each such net
nvc --std=2040 -e resolver5_short
NVC_RESOLVER_DIR=$PWD/gen NVC_RCMODE=none SV2VHDL_KERNEL_NETS=0 \
  nvc --std=2040 -r --stop-time=1fs --load=$plugin resolver5_short \
  >off.txt 2>&1 || { cat off.txt; exit 1; }
grep "Warning: resolver" off.txt
[ $(grep -c "which a short joins, are one net in the kernel's net solver only" off.txt) = 4 ]

# A net that is kept from the solver by the name of any of its wires
# (SV2VHDL_KERNEL_EXCLUDE) is kept from it whole
NVC_RESOLVER_DIR=$PWD/gen NVC_RCMODE=none \
  SV2VHDL_KERNEL_EXCLUDE=.resolver5_short.u_chain.n3 \
  nvc --std=2040 -r --stop-time=1fs --load=$plugin resolver5_short \
  >excl.txt 2>&1 || { cat excl.txt; exit 1; }
grep "Warning: resolver\|kernel solver took" excl.txt
grep -q "the wires of net .resolver5_short.u_chain.n0, which a short joins, are one net in the kernel's net solver only" excl.txt
[ $(grep -c "which a short joins, are one net in the kernel's net solver only" excl.txt) = 1 ]
grep -q "kernel solver took 3 net(s), 0 declined" excl.txt

# A net that is resolved by its type is not the kernel's: it has nothing on
# its signals, and a generated resolver gives each end what the others say.
# A short between two of its wires makes one net of them there -- the
# resolver is handed the ends of all the wires -- and nothing is said of
# wires that are not joined
cat > sum.vhd <<'EOF'
library ieee;
use ieee.std_logic_1164.all;

package resolver5_sum_pkg is
  -- An end says a number, and hears the sum of what the other ends say
  type wire_t is record
    v : integer;
  end record;
  type wire_vector is array (natural range <>) of wire_t;

  attribute resolution : string;
  attribute resolution_pkg : string;
  attribute resolution_func : string;
  attribute resolution_vector : string;
  attribute resolution of wire_t : type is "sum";
  attribute resolution_pkg of wire_t : type is "work.resolver5_sum_pkg";
  attribute resolution_func of wire_t : type is "wire_hear";
  attribute resolution_vector of wire_t : type is "wire_vector";

  function wire_hear (i : natural; d : wire_vector) return wire_t;
end package;

package body resolver5_sum_pkg is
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
use work.resolver5_sum_pkg.all;

entity resolver5_sum_end is
  generic (k : integer);
  port (pin : inout std_logic;
        heard : out integer := -1);
end entity;

architecture a of resolver5_sum_end is
begin
  say: process
    variable w : wire_t;
  begin
    w.v := k;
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
library sv2vhdl;

entity resolver5_sum is end entity;

architecture test of resolver5_sum is
  signal w1, w2, w3 : std_logic;
  signal h1, h2, h3, h4 : integer;
begin
  e1: entity work.resolver5_sum_end generic map (k => 1) port map (pin => w1, heard => h1);
  e2: entity work.resolver5_sum_end generic map (k => 2) port map (pin => w2, heard => h2);
  e3: entity work.resolver5_sum_end generic map (k => 4) port map (pin => w2, heard => h3);
  -- (a wire of the kind that no short is on)
  e4: entity work.resolver5_sum_end generic map (k => 8) port map (pin => w3, heard => h4);
  s:  entity sv2vhdl.sv_alias port map (a => w1, b => w2);

  check: process
  begin
    wait for 1 ns;
    -- (the end that is alone on its wire hears nothing: no number of the others)
    if h1 = 6 and h2 = 5 and h3 = 3 and h4 <= 0 then
      report "PASSED a short between two wires that are resolved by their type";
    else
      report "FAILED a short between two wires that are resolved by their type: the ends hear "
        & integer'image(h1) & ", " & integer'image(h2) & ", " & integer'image(h3) & ", " & integer'image(h4);
    end if;
    wait;
  end process;
end architecture;
EOF

nvc --std=2040 -a sum.vhd
nvc --std=2040 -e resolver5_sum
NVC_RESOLVER_DIR=$PWD/gensum NVC_RCMODE=none \
  nvc --std=2040 -r --stop-time=1fs --load=$plugin resolver5_sum \
  >sum_pre.txt 2>&1 || { cat sum_pre.txt; exit 1; }
grep "Warning\|is a short\|--- Net: \|  and: " sum_pre.txt
if grep -q "Warning: " sum_pre.txt; then exit 1; fi
grep -q "resolver: .resolver5_sum.s is a short: " sum_pre.txt
nvc --std=2040 -a $(ls gensum/*.vhd | grep -v _wrapper.vhd) gensum/*_wrapper.vhd
nvc --std=2040 -e resolved_resolver5_sum -r --stop-time=10ns >sum.txt 2>&1 \
  || { cat sum.txt; exit 1; }
grep "PASSED\|FAILED" sum.txt
grep -q "PASSED a short between two wires that are resolved by their type" sum.txt

# Above a net that ends at a port, a bus of four scalars goes up five
# modules through a function in each port map.  When the nets are
# registered, and whenever a net is written a second time in a cycle, the
# kernel calculates again what was calculated: each driving value once, not
# once for every way to it (which was four times as many with every module:
# 5460 before the first cycle here, and as many entries in the kernel's
# heap).  The kernel's trace says how many it sent for
cat > again.vhd <<'EOF'
library ieee;
use ieee.std_logic_1164.all;

package resolver5_again_pkg is
  subtype vec_t is std_logic_vector(3 downto 0);
  function fan (x : std_logic) return vec_t;
  function cv (v : vec_t) return vec_t;
  function cn (x : std_logic) return std_logic;
end package;

package body resolver5_again_pkg is
  function fan (x : std_logic) return vec_t is
  begin
    return (vec_t'range => x);
  end function;

  function cv (v : vec_t) return vec_t is
  begin
    return v;
  end function;

  function cn (x : std_logic) return std_logic is
  begin
    return x;
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;

-- A driver one module down ...
entity resolver5_src is
  port (q : out std_logic := '1'; d : in std_logic);
end entity;

architecture a of resolver5_src is
begin
  q <= d;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- ... and one two modules down
entity resolver5_src2 is
  port (q2 : out std_logic; d : in std_logic);
end entity;

architecture a of resolver5_src2 is
begin
  u: entity work.resolver5_src port map (q => q2, d => d);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver5_rd is
  port (i : in std_logic; seen : out std_logic);
end entity;

architecture a of resolver5_rd is
begin
  seen <= i;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- The bottom of a bus: a port with a driver below it, and (sw) a switch on
-- it, so that the port is a net that ends where it is mapped through a
-- function
entity resolver5_leaf is
  generic (sw : boolean);
  port (p : out std_logic; d : in std_logic);
end entity;

architecture a of resolver5_leaf is
  signal x : std_logic;
begin
  src: entity work.resolver5_src port map (q => p, d => d);
  s: if sw generate
    t: entity sv2vhdl.sv_tran port map (a => p, b => x);
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver5_again_pkg.all;

-- A bus of four scalars, each with a driver of its own, n modules above
-- that: through a function in every port map
entity resolver5_lvl is
  generic (n : natural; sw : boolean);
  port (v : out vec_t := (others => 'Z'); d : in std_logic);
end entity;

architecture a of resolver5_lvl is
begin
  up: if n > 0 generate
    u: entity work.resolver5_lvl generic map (n => n - 1, sw => sw)
      port map (cv(v) => v, d => d);
  end generate;
  bottom: if n = 0 generate
    u: entity work.resolver5_leaf generic map (sw => sw)
      port map (fan(p) => v, d => d);
  end generate;
  g: for i in vec_t'range generate
    v(i) <= 'Z';
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver5_again_pkg.all;

entity resolver5_chain is end entity;

architecture test of resolver5_chain is
  signal s : vec_t := (others => 'Z');
  signal d : std_logic := '1';
begin
  u: entity work.resolver5_lvl generic map (n => 4, sw => true)
    port map (cv(v) => s, d => d);
  g: for i in vec_t'range generate
    s(i) <= 'Z';
  end generate;

  stim: process
    variable wrong : natural := 0;
  begin
    wait for 1 ns;
    if s /= "1111" then wrong := wrong + 1; end if;
    d <= '0';
    wait for 1 ns;
    if s /= "0000" then wrong := wrong + 1; end if;
    d <= '1';
    wait for 1 ns;
    if s /= "1111" then wrong := wrong + 1; end if;
    if wrong = 0 then
      report "PASSED a bus above a net that ends at a port";
    else
      report "FAILED a bus above a net that ends at a port: " & natural'image(wrong) & " wrong";
    end if;
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver5_again_pkg.all;

entity resolver5_beside is end entity;

architecture test of resolver5_beside is
  signal s : vec_t;
  signal d, e : std_logic := '0';
  signal a, b, seen : std_logic;
begin
  -- The bus: nothing of the solver's
  u: entity work.resolver5_lvl generic map (n => 4, sw => false)
    port map (cv(v) => s, d => d);
  g: for i in vec_t'range generate
    s(i) <= 'Z';
  end generate;

  -- Beside it, two signals with one driver each, one a rank above the
  -- other; a short between them; and the lower one read through a function
  ua: entity work.resolver5_src port map (q => a, d => e);
  ub: entity work.resolver5_src2 port map (q2 => b, d => e);
  ui: entity work.resolver5_rd port map (i => cn(a), seen => seen);
  al: entity sv2vhdl.sv_alias port map (a => a, b => b);

  stim: process
    variable wrong : natural := 0;
  begin
    wait for 1 ns;
    for k in 1 to 4 loop
      d <= not d; e <= not e;
      wait for 1 ns;
      if s /= (vec_t'range => d) or a /= e or b /= e or seen /= e then
        wrong := wrong + 1;
      end if;
    end loop;
    if wrong = 0 then
      report "PASSED a bus beside a net of two wires";
    else
      report "FAILED a bus beside a net of two wires: " & natural'image(wrong) & " wrong";
    end if;
    wait;
  end process;
end architecture;
EOF

nvc --std=2040 -a again.vhd
nvc --std=2040 -e resolver5_chain
nvc --std=2040 -r --trace --stop-time=20ns --load=$plugin resolver5_chain \
  >chain.txt 2>&1 || { tail -20 chain.txt; exit 1; }
grep "PASSED\|FAILED" chain.txt
grep -q "PASSED a bus above a net that ends at a port" chain.txt
sent=$(awk '/begin cycle/{exit} /defer .* driving value update/{n++} END{print n+0}' chain.txt)
echo "sent for before the first cycle: $sent"
[ $sent -gt 0 ]
[ $sent -lt 200 ]

# The same bus with nothing of the solver's on it, beside a net of two
# wires of different rank, the lower of which is read through a function:
# that net is written where the higher wire is, and what the lower one's
# value goes into is calculated again -- that, and not every driving value
# of the design that is waiting
nvc --std=2040 -e resolver5_beside
nvc --std=2040 -r --trace --stop-time=20ns --load=$plugin resolver5_beside \
  >beside.txt 2>&1 || { tail -20 beside.txt; exit 1; }
grep "PASSED\|FAILED\|kernel solver took" beside.txt
grep -q "PASSED a bus beside a net of two wires" beside.txt
grep -q "kernel solver took 1 net(s), 0 declined" beside.txt
sent=$(grep -c "defer .* driving value update" beside.txt)
echo "sent for in the run: $sent"
[ $sent -gt 0 ]
[ $sent -lt 1000 ]

# A bus of ports of mode inout above a net, through a function each way in
# every port map: such a port waits for its effective value after its
# driving value is calculated, and while the kernel calculates again it is
# sent for again -- once until it is calculated, not once for every way to
# it
cat > again2.vhd <<'EOF'
library ieee;
use ieee.std_logic_1164.all;

package resolver5_again2_pkg is
  subtype vec_t is std_logic_vector(3 downto 0);
  function fan (x : std_logic) return vec_t;
  function pick (v : vec_t) return std_logic;
  function cv (v : vec_t) return vec_t;
end package;

package body resolver5_again2_pkg is
  function fan (x : std_logic) return vec_t is
  begin
    return (vec_t'range => x);
  end function;

  function pick (v : vec_t) return std_logic is
  begin
    return v(0);
  end function;

  function cv (v : vec_t) return vec_t is
  begin
    return v;
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- The bottom of a bus of ports of mode inout: a port with a switch on it
entity resolver5_ioleaf is
  port (p : inout std_logic; d : in std_logic);
end entity;

architecture a of resolver5_ioleaf is
  signal x : std_logic;
begin
  x <= d;
  t: entity sv2vhdl.sv_tran port map (a => p, b => x);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver5_again2_pkg.all;

-- A bus of four scalars n modules above that, through a function each way
-- in every port map
entity resolver5_iolvl is
  generic (n : natural);
  port (v : inout vec_t; d : in std_logic);
end entity;

architecture a of resolver5_iolvl is
begin
  up: if n > 0 generate
    u: entity work.resolver5_iolvl generic map (n => n - 1)
      port map (cv(v) => cv(v), d => d);
  end generate;
  bottom: if n = 0 generate
    u: entity work.resolver5_ioleaf port map (fan(p) => pick(v), d => d);
  end generate;
  g: for i in vec_t'range generate
    v(i) <= 'Z';
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.resolver5_again2_pkg.all;

entity resolver5_iochain is end entity;

architecture test of resolver5_iochain is
  signal s : vec_t;
  signal d : std_logic := '1';
begin
  u: entity work.resolver5_iolvl generic map (n => 4)
    port map (cv(v) => cv(s), d => d);
  g: for i in vec_t'range generate
    s(i) <= 'Z';
  end generate;

  stim: process
    variable wrong : natural := 0;
  begin
    wait for 1 ns;
    if s /= "1111" then wrong := wrong + 1; end if;
    d <= '0';
    wait for 1 ns;
    if s /= "0000" then wrong := wrong + 1; end if;
    d <= '1';
    wait for 1 ns;
    if s /= "1111" then wrong := wrong + 1; end if;
    if wrong = 0 then
      report "PASSED a bus of ports of mode inout above a net";
    else
      report "FAILED a bus of ports of mode inout above a net: " & natural'image(wrong) & " wrong, s is "
        & std_logic'image(s(3)) & std_logic'image(s(2)) & std_logic'image(s(1)) & std_logic'image(s(0));
    end if;
    wait;
  end process;
end architecture;
EOF

nvc --std=2040 -a again2.vhd
nvc --std=2040 -e resolver5_iochain
nvc --std=2040 -r --trace --stop-time=20ns --load=$plugin resolver5_iochain \
  >iochain.txt 2>&1 || { tail -20 iochain.txt; exit 1; }
grep "PASSED\|FAILED" iochain.txt
grep -q "PASSED a bus of ports of mode inout above a net" iochain.txt
sent=$(awk '/begin cycle/{exit} /defer .* driving value update/{n++} END{print n+0}' iochain.txt)
echo "sent for before the first cycle: $sent"
[ $sent -gt 0 ]
[ $sent -lt 300 ]
