set -xe

pwd
which nvc

# Regression for the sv2vhdl resolver plugin and the kernel's net solver:
# switches without a delay.
#
# A switch of the library is written as a process: what each end says is
# what the switch makes of what its other end hears.  Left to the process a
# value took a delta cycle to cross a switch, the nets behind it were for
# that long at what was there before, and a ring of switches kept a value
# going round after its driver let go.  A pass switch has no delay (IEEE
# 1800, 28.8).  The plugin now tells the kernel's solver each switch of the
# library (nvc_vhpi_stitch_switch), and the solver passes the values
# through it itself, in the update phase: what is on one side is on the
# other in the same cycle, through any number of switches, and each cycle
# shows what the nets are at rest for what the drivers say in that cycle.
# The nets that switches join -- a lot -- are written together; a lot with
# a ring in it is solved from nothing each time something changes on it.
#
# The designs, each a top.  resolver6_row: a row of switches is crossed in
# the cycle in which the driver changes, and a bus bit by bit.
# resolver6_kinds: each kind of switch in each of its architectures, every
# value against every value of the control -- run a second time with the
# switches left to their processes (NVC_STITCH_PROC_SWITCHES), which has to
# come to rest at the same values.  resolver6_str: the strengths that the
# kinds of switch pass.  resolver6_ring: a triangle, two ways
# between two nets, a ring that a short closes while the simulation runs:
# nothing stays after the driver let go.  resolver6_ctl: a gated switch
# passes, and stops, in the cycle in which its control changes; a switch
# that its own net turns on.  resolver6_hand: a driver handed over across
# switches in one cycle leaves no event.
# resolver6_deep: switches inside modules, a lot whose nets are at different
# places in the kernel's order, and a signal above it with a driver of its
# own.  resolver6_long: a row of 3000 switches and a ring of 300.
#
# resolver6_inshort: a short that is put in or taken out in the cycle in
# which something of its lot changes -- the nets, and the places in the
# kernel's order, are made anew in that cycle.  resolver6_late: the control
# of a gated switch has its value of the cycle before the lot of the switch
# is written, whatever kind of signal it is (behind functions in port maps,
# with 'transaction, 'stable or 'quiet used of it, mapped to a port of mode
# inout, a port of mode inout itself).  resolver6_cross: switches that
# control each other are one lot, solved together -- they come up at what
# their drivers say, and a pair that holds itself on stays on.
# resolver6_chain: a row of a hundred lots, each controlled by the one
# before, declared from the far end; two rows that a short makes one.
# resolver6_after: the lot of a switch is written in its place when its
# control alone changes (what is above it is calculated once).
# resolver6_known: a control that was known and gets an unknown through
# its own switch.
# resolver6_mix: a lot is looked at with the values of one cycle (a ring
# that has no value to settle at for half of them).  resolver6_beside: a
# ring beside other lots is solved once in a cycle.  resolver6_across: a
# switch across a short is nothing.  resolver6_weak: the strengths behind
# resistive switches.  resolver6_selfosc: a switch that turns itself off
# has its control unknown, with a warning.  resolver6_noend: one that has
# no state at rest even so ends the run.
#
# Switches that control each other are worked out as the processes of the
# library would work them out, a delta cycle a switch, in one cycle and
# with nothing written meanwhile.  resolver6_hw1*, hb1*: a control and what
# its switch hears change together; nothing unknown is left over.
# resolver6_hg1, vd1*: the lot is written once -- one event for each wire
# that changes.  resolver6_hy1, hs1*, hc2*, hl1: shorts across and beside
# switches that hold themselves.  resolver6_ha1a, ha2, hc1*, hm1a: rings in
# such lots.  resolver6_hk1, e3, hf1*: controls of other kinds.
# resolver6_chase: controls that chase each other come to rest with the
# controls held.  resolver6_unk3: controls that go round are unknown, with
# a warning.  resolver6_order: a ring with a switch in it that makes less
# of more has one answer, whichever way round it is written;
# resolver6_mixed: one whose rounds go round comes to rest with its nets
# looked at one after the other.
# resolver6_sync: a round is made of the round before.  resolver6_again:
# a lot is written with what looking at it again leaves.
# resolver6_lastheld: the controls held with none taken for unknown.
# resolver6_big: a row of four hundred switches that control each other,
# with a ring and a switch that turns itself off in its lot.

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
unset NVC_STITCH_PROC_SWITCHES SV2VHDL_PROC_SWITCHES

export PYTHONPATH=$TESTDIR/../lib/sv2vhdl

cat > test.vhd <<'EOF'
library ieee;
use ieee.std_logic_1164.all;

package resolver6_pkg is
    type tally is protected
        procedure check (ok : boolean; what : string);
        procedure done (name : string);
    end protected;

    function chr (v : std_logic) return character;
end package;

package body resolver6_pkg is
    type tally is protected body
        variable wrong : natural := 0;
        procedure check (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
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

    function chr (v : std_logic) return character is
    begin
        return std_logic'image(v)(2);
    end function;
end package body;

------------------------------------------------------------------------
-- (a switch three modules down: the wire outside is as deep in the kernel's order as that)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_d1 is
    port (io : inout std_logic);
end entity;

architecture a of resolver6_d1 is
    signal n : std_logic;
begin
    t: entity sv2vhdl.sv_tran port map (a => io, b => n);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver6_d2 is
    port (io : inout std_logic);
end entity;

architecture a of resolver6_d2 is
begin
    u: entity work.resolver6_d1 port map (io => io);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver6_d3 is
    port (io : inout std_logic);
end entity;

architecture a of resolver6_d3 is
begin
    u: entity work.resolver6_d2 port map (io => io);
end architecture;

------------------------------------------------------------------------
-- A row of four switches: what the driver says is on every wire in the
-- cycle in which it says it.  And four wires of a bus, each through two
-- switches to a wire of another bus, bit by bit.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_row is end entity;

architecture test of resolver6_row is
    signal a, n1, n2, n3, n4 : std_logic;
    signal v, m, w : std_logic_vector(3 downto 0);
    signal armed : boolean := false;
    signal cycles, together : natural := 0;
    signal vcycles, vtogether : natural := 0;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => a, b => n1);
    s2: entity sv2vhdl.sv_tran port map (a => n1, b => n2);
    s3: entity sv2vhdl.sv_tran port map (a => n2, b => n3);
    s4: entity sv2vhdl.sv_tran port map (a => n3, b => n4);

    g: for i in 0 to 3 generate
        p: entity sv2vhdl.sv_tran port map (a => v(i), b => m(i));
        q: entity sv2vhdl.sv_tran port map (a => m(i), b => w(3 - i));
    end generate;

    mon: process (a, n1, n2, n3, n4)
    begin
        if armed then
            cycles <= cycles + 1;
            if a'event and n1'event and n2'event and n3'event and n4'event then
                together <= together + 1;
            end if;
        end if;
    end process;

    vmon: process (v, m, w)
    begin
        if armed then
            vcycles <= vcycles + 1;
            if v'event and m'event and w'event then
                vtogether <= vtogether + 1;
            end if;
        end if;
    end process;

    check: process
    begin
        a <= '1';
        v <= "0000";
        wait for 1 ns;
        t.check(n1 = '1' and n2 = '1' and n3 = '1' and n4 = '1', "row: driven: " & chr(n1) & chr(n2)
                & chr(n3) & chr(n4));
        t.check(m = "0000" and w = "0000", "row: the bus: " & to_string(m) & " " & to_string(w));
        armed <= true;
        wait for 1 ns;
        a <= '0'; v <= "1010";
        wait for 1 ns;
        t.check(n4 = '0' and w = "0101", "row: the far wire, and the far bus with its bits the other way "
                & "round: " & chr(n4) & " " & to_string(w));
        a <= '1'; v <= "0110";
        wait for 1 ns;
        a <= 'Z'; v <= "ZZ11";
        wait for 1 ns;
        t.check(cycles = 3 and together = 3, "row: three changes of the driver: " & natural'image(cycles)
                & " cycles with an event on the row, in " & natural'image(together) & " of them on all five "
                & "wires at once");
        t.check(vcycles = 3 and vtogether = 3, "row: the three changes of the bus: " & natural'image(vcycles)
                & " cycles, in " & natural'image(vtogether) & " of them the three buses at once");
        t.check(n1 = 'Z' and n4 = 'Z' and m = "ZZ11" and w = "11ZZ", "row: let go: " & chr(n1) & chr(n4)
                & " " & to_string(m) & " " & to_string(w));
        t.done("a row of switches is crossed in the cycle in which its driver changes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Each kind of switch in each architecture that the solver has it in, one
-- of each: every value on the near wire against every value of the control,
-- with nothing on the far wire (b) and with a weak 0 on it (w).  The values
-- at rest are said, step by step, for the same run with the switches left
-- to their processes to be held against.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_kinds is end entity;

architecture test of resolver6_kinds is
    constant N : positive := 10;
    signal a, b, x, w, c : std_logic_vector(1 to N);
    shared variable t : tally;
begin
    k1:  entity sv2vhdl.sv_tran(strength)      port map (a => a(1), b => b(1));
    k2:  entity sv2vhdl.sv_rtran(strength)     port map (a => a(2), b => b(2));
    k3:  entity sv2vhdl.sv_tranif0(strength)   port map (a => a(3), b => b(3), ctrl => c(3));
    k4:  entity sv2vhdl.sv_tranif1(strength)   port map (a => a(4), b => b(4), ctrl => c(4));
    k5:  entity sv2vhdl.sv_rtranif0(strength)  port map (a => a(5), b => b(5), ctrl => c(5));
    k6:  entity sv2vhdl.sv_rtranif1(strength)  port map (a => a(6), b => b(6), ctrl => c(6));
    k7:  entity sv2vhdl.sv_tranif0(behavioral) port map (a => a(7), b => b(7), ctrl => c(7));
    k8:  entity sv2vhdl.sv_tranif1(behavioral) port map (a => a(8), b => b(8), ctrl => c(8));
    k9:  entity sv2vhdl.sv_rtranif0(behavioral) port map (a => a(9), b => b(9), ctrl => c(9));
    k10: entity sv2vhdl.sv_rtranif1(behavioral) port map (a => a(10), b => b(10), ctrl => c(10));

    j1:  entity sv2vhdl.sv_tran(strength)      port map (a => x(1), b => w(1));
    j2:  entity sv2vhdl.sv_rtran(strength)     port map (a => x(2), b => w(2));
    j3:  entity sv2vhdl.sv_tranif0(strength)   port map (a => x(3), b => w(3), ctrl => c(3));
    j4:  entity sv2vhdl.sv_tranif1(strength)   port map (a => x(4), b => w(4), ctrl => c(4));
    j5:  entity sv2vhdl.sv_rtranif0(strength)  port map (a => x(5), b => w(5), ctrl => c(5));
    j6:  entity sv2vhdl.sv_rtranif1(strength)  port map (a => x(6), b => w(6), ctrl => c(6));
    j7:  entity sv2vhdl.sv_tranif0(behavioral) port map (a => x(7), b => w(7), ctrl => c(7));
    j8:  entity sv2vhdl.sv_tranif1(behavioral) port map (a => x(8), b => w(8), ctrl => c(8));
    j9:  entity sv2vhdl.sv_rtranif0(behavioral) port map (a => x(9), b => w(9), ctrl => c(9));
    j10: entity sv2vhdl.sv_rtranif1(behavioral) port map (a => x(10), b => w(10), ctrl => c(10));

    w <= (others => 'L');

    check: process
        constant data : string := "01LHZXW";
        constant ctls : string := "01LHZXWU-";
        variable va, vc : std_logic;
    begin
        for i in ctls'range loop
            for j in data'range loop
                vc := std_logic'value("'" & ctls(i) & "'");
                va := std_logic'value("'" & data(j) & "'");
                c <= (others => vc);
                a <= (others => va);
                x <= (others => va);
                wait for 1 ns;
                report "REST c " & ctls(i) & " a " & data(j) & " b " & to_string(b) & " w " & to_string(w)
                    & " x " & to_string(x);
                -- (two of the steps by hand, from what the library's processes say)
                if ctls(i) = '1' and data(j) = '1' then
                    t.check(b = "1HZ1ZHH1H1", "kinds: a 1 with the control at 1: " & to_string(b));
                    -- (a pull or a weak 1 against the wire's own weak 0 is 'W' on that wire: std_logic
                    -- has one level below a strong drive)
                    t.check(w = "1WL1LWW1W1", "kinds: the same against a weak 0: " & to_string(w));
                elsif ctls(i) = '0' and data(j) = '0' then
                    t.check(b = "0L0ZLZ0L0L", "kinds: a 0 with the control at 0: " & to_string(b));
                end if;
            end loop;
        end loop;
        t.done("each kind of switch, every value against every value of the control");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- The strengths that the kinds of switch pass, on wires of logic3d: a
-- supply through sv_tran is strong, through an sv_rtran after it a pull,
-- through a second one a weak drive; a gated switch that is on passes a
-- supply as it is.  (std_logic shows one level below a strong drive: the
-- strength of each net is asked for, as %v has it.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.logic3d_types_pkg.all;
use sv2vhdl.sv_strength_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_str is end entity;

architecture test of resolver6_str is
    signal d : logic3d := L3D_Z;
    signal s0, s1, s2, s3, g1, g2 : resolved_logic3d := L3D_Z;
    signal en : std_logic := '1';
    shared variable t : tally;
begin
    -- assign (supply1, supply0) s0 = d
    b: entity sv2vhdl.sv_strength_buf(strength)
        generic map (str1 => 16, str0 => 16)
        port map (y => s0, data => d);
    t1: entity sv2vhdl.sv_tran(strength) port map (a => s0, b => s1);
    r1: entity sv2vhdl.sv_rtran(strength) port map (a => s1, b => s2);
    r2: entity sv2vhdl.sv_rtran(strength) port map (a => s2, b => s3);
    k1: entity sv2vhdl.sv_tranif1(strength) port map (a => s0, b => g1, ctrl => en);
    k2: entity sv2vhdl.sv_rtranif1(strength) port map (a => g1, b => g2, ctrl => en);

    check: process
        impure function all6 return string is
        begin
            return sv_vstr(s0, "resolver6_str.s0") & " " & sv_vstr(s1, "resolver6_str.s1") & " "
                & sv_vstr(s2, "resolver6_str.s2") & " " & sv_vstr(s3, "resolver6_str.s3") & " "
                & sv_vstr(g1, "resolver6_str.g1") & " " & sv_vstr(g2, "resolver6_str.g2");
        end function;
    begin
        d <= L3D_1;
        wait for 1 ns;
        t.check(all6 = "Su1 St1 Pu1 We1 Su1 St1", "str: a supply 1, behind sv_tran, behind an sv_rtran, behind "
                & "a second one; behind a gated switch, behind a gated resistive one: " & all6);
        d <= L3D_0;
        wait for 1 ns;
        t.check(all6 = "Su0 St0 Pu0 We0 Su0 St0", "str: a supply 0: " & all6);
        en <= '0';
        wait for 1 ns;
        t.check(sv_vstr(s3, "resolver6_str.s3") = "We0" and sv_vstr(g1, "resolver6_str.g1") = "HiZ"
                and sv_vstr(g2, "resolver6_str.g2") = "HiZ", "str: the gated switches off: " & all6);
        t.done("the strengths that the kinds of switch pass");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Rings: a triangle of switches; two ways from one net to another, each
-- through a net of its own, gated; and a row that a short makes a ring of
-- while the simulation runs.  What is driven onto a ring is on all of it,
-- and nothing stays when the driver lets go.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_ring is end entity;

architecture test of resolver6_ring is
    signal a, b, c : std_logic;
    signal p, m1, m2, q : std_logic;
    signal s1, s2 : std_logic := '0';
    signal h1, h2, h3, h4 : std_logic;
    signal r1, r2, r3 : std_logic;
    signal nc : natural := 0;
    shared variable t : tally;
begin
    t1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    t2: entity sv2vhdl.sv_tran port map (a => b, b => c);
    t3: entity sv2vhdl.sv_tran port map (a => c, b => a);

    g1: entity sv2vhdl.sv_tranif1 port map (a => p, b => m1, ctrl => s1);
    g2: entity sv2vhdl.sv_tranif1 port map (a => m1, b => q, ctrl => s1);
    g3: entity sv2vhdl.sv_tranif1 port map (a => p, b => m2, ctrl => s2);
    g4: entity sv2vhdl.sv_tranif1 port map (a => m2, b => q, ctrl => s2);

    u1: entity sv2vhdl.sv_tran port map (a => h1, b => h2);
    u2: entity sv2vhdl.sv_tran port map (a => h2, b => h3);
    u3: entity sv2vhdl.sv_tran port map (a => h3, b => h4);

    -- a ring with a resistive switch in it: what goes the long way is weaker
    v1: entity sv2vhdl.sv_tran port map (a => r1, b => r2);
    v2: entity sv2vhdl.sv_rtran port map (a => r2, b => r3);
    v3: entity sv2vhdl.sv_tran port map (a => r3, b => r1);

    mon: process (c) begin nc <= nc + 1; end process;

    check: process
        variable n0 : natural;
    begin
        a <= '1'; b <= 'Z'; c <= 'Z';
        p <= '1'; q <= 'Z';
        h1 <= '1'; h4 <= 'Z';
        r1 <= '1'; r2 <= 'Z'; r3 <= 'Z';
        wait for 1 ns;
        t.check(a = '1' and b = '1' and c = '1', "ring: driven: " & chr(a) & chr(b) & chr(c));
        t.check(r1 = '1' and r2 = '1' and r3 = '1', "ring: with a resistive switch in it: " & chr(r1) & chr(r2)
                & chr(r3));
        n0 := nc;
        a <= 'Z'; r1 <= 'Z';
        wait for 1 ns;
        t.check(a = 'Z' and b = 'Z' and c = 'Z', "ring: its driver lets go, and nothing stays: " & chr(a)
                & chr(b) & chr(c));
        t.check(nc = n0 + 1, "ring: one event on the far wire for that: " & natural'image(nc - n0));
        t.check(r1 = 'Z' and r2 = 'Z' and r3 = 'Z', "ring: nor on the one with the resistive switch: " & chr(r1)
                & chr(r2) & chr(r3));
        b <= '0'; r3 <= 'L';
        wait for 1 ns;
        t.check(a = '0' and b = '0' and c = '0', "ring: driven elsewhere: " & chr(a) & chr(b) & chr(c));
        t.check(r1 = 'L' and r2 = 'L' and r3 = 'L', "ring: a weak 0 on the resistive one: " & chr(r1) & chr(r2)
                & chr(r3));
        c <= '1';
        wait for 1 ns;
        t.check(a = 'X' and b = 'X' and c = 'X', "ring: two drivers against each other: " & chr(a) & chr(b)
                & chr(c));
        b <= 'Z'; c <= 'H';
        wait for 1 ns;
        t.check(a = 'H' and b = 'H' and c = 'H', "ring: a weak 1 alone: " & chr(a) & chr(b) & chr(c));
        c <= 'Z';
        wait for 1 ns;
        t.check(a = 'Z' and b = 'Z' and c = 'Z', "ring: nothing again: " & chr(a) & chr(b) & chr(c));

        -- two ways from p to q
        s1 <= '1';
        wait for 1 ns;
        t.check(m1 = '1' and q = '1' and m2 = 'Z', "ways: one way on: " & chr(m1) & chr(q) & chr(m2));
        s2 <= '1';
        wait for 1 ns;
        t.check(m1 = '1' and q = '1' and m2 = '1', "ways: both on: " & chr(m1) & chr(q) & chr(m2));
        p <= '0';
        wait for 1 ns;
        t.check(p = '0' and m1 = '0' and q = '0' and m2 = '0', "ways: the driver changes: nothing of the old "
                & "value goes round: " & chr(p) & chr(m1) & chr(q) & chr(m2));
        p <= 'Z';
        wait for 1 ns;
        t.check(p = 'Z' and m1 = 'Z' and q = 'Z' and m2 = 'Z', "ways: the driver lets go: " & chr(p) & chr(m1)
                & chr(q) & chr(m2));
        p <= '1'; s1 <= '0';
        wait for 1 ns;
        t.check(m1 = 'Z' and q = '1' and m2 = '1', "ways: the other way alone: " & chr(m1) & chr(q) & chr(m2));
        s2 <= '0';
        wait for 1 ns;
        t.check(m1 = 'Z' and q = 'Z' and m2 = 'Z' and p = '1', "ways: both off: " & chr(m1) & chr(q)
                & chr(m2) & chr(p));

        -- a row that a short makes a ring of
        t.check(h2 = '1' and h3 = '1' and h4 = '1', "closed: the row: " & chr(h2) & chr(h3) & chr(h4));
        sv_net_short(".resolver6_ring.h1", ".resolver6_ring.h4");
        wait for 1 ns;
        t.check(h2 = '1' and h3 = '1' and h4 = '1', "closed: a ring by the short: " & chr(h2) & chr(h3)
                & chr(h4));
        h1 <= 'Z';
        wait for 1 ns;
        t.check(h1 = 'Z' and h2 = 'Z' and h3 = 'Z' and h4 = 'Z', "closed: its driver lets go, and nothing "
                & "stays: " & chr(h1) & chr(h2) & chr(h3) & chr(h4));
        h4 <= '0';
        wait for 1 ns;
        t.check(h1 = '0' and h2 = '0' and h3 = '0', "closed: driven on the other wire of the short: " & chr(h1)
                & chr(h2) & chr(h3));
        sv_net_short(".resolver6_ring.h1", ".resolver6_ring.h4", false);
        wait for 1 ns;
        t.check(h1 = '0' and h2 = '0' and h3 = '0' and h4 = '0', "closed: a row again: " & chr(h1) & chr(h2)
                & chr(h3) & chr(h4));
        h4 <= 'Z';
        wait for 1 ns;
        t.check(h1 = 'Z' and h2 = 'Z' and h3 = 'Z', "closed: and nothing on it: " & chr(h1) & chr(h2) & chr(h3));
        t.done("rings of switches: what is driven is on all of the ring, and nothing stays");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A gated switch passes, and stops, in the cycle in which its control
-- changes.  And a switch whose control is one of the nets that it joins.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_ctl is end entity;

architecture test of resolver6_ctl is
    signal a, b, en : std_logic;
    signal a2, m2, b2, en2 : std_logic;
    signal fa, fb : std_logic;
    signal armed : boolean := false;
    signal cycles, same, bev : natural := 0;
    signal cycles2, same2 : natural := 0;
    -- a control that is a net with a switch on it, and four switches on that control
    signal ssrc, ssel, sd, sa, sb : std_logic;
    signal st : std_logic_vector(1 to 3);
    signal nsb, badsa : natural := 0;
    signal sa_before : std_logic := 'U';
    -- (a wire with no pin on it, shorted to the driven wire behind the gated switch)
    signal sz : std_logic;
    signal nsz : natural := 0;
    -- the same with a plain signal for the control
    signal pc, pd, pa, pb, pz : std_logic;
    signal npz : natural := 0;
    -- two lots that control each other
    signal x1, x2, y1, y2 : std_logic;
    -- one control, three switches between nets that have nothing else in common -- on a plain control
    -- (la, lb) and on one that is behind a switch (ma, mb)
    signal la, lb, ma, mb : std_logic_vector(1 to 3);
    signal lsel, msrc, msel : std_logic;
    shared variable t : tally;
begin
    lg: for i in 1 to 3 generate
        l: entity sv2vhdl.sv_tranif1 port map (a => la(i), b => lb(i), ctrl => lsel);
        m: entity sv2vhdl.sv_tranif1 port map (a => ma(i), b => mb(i), ctrl => msel);
    end generate;
    mq: entity sv2vhdl.sv_tran port map (a => msrc, b => msel);

    xa: entity sv2vhdl.sv_tranif1 port map (a => x1, b => x2, ctrl => y1);
    xb: entity sv2vhdl.sv_tranif1 port map (a => y1, b => y2, ctrl => x1);

    q1: entity sv2vhdl.sv_tran port map (a => ssrc, b => ssel);
    q2: entity sv2vhdl.sv_tran port map (a => sd, b => sa);
    q3: entity sv2vhdl.sv_tranif1 port map (a => sa, b => sb, ctrl => ssel);
    q4: for i in 1 to 3 generate
        q: entity sv2vhdl.sv_tranif1 port map (a => sd, b => st(i), ctrl => ssel);
    end generate;

    szmon: process (sz) begin if armed then nsz <= nsz + 1; end if; end process;

    -- (the wire before the switch to the select line goes three modules down: the lot of the select line
    -- is as deep in the kernel's order as that)
    dd: entity work.resolver6_d3 port map (io => ssrc);

    p2: entity sv2vhdl.sv_tran port map (a => pd, b => pa);
    p3: entity sv2vhdl.sv_tranif1 port map (a => pa, b => pb, ctrl => pc);
    pzmon: process (pz) begin if armed then npz <= npz + 1; end if; end process;

    smon: process (sa, sb)
    begin
        if armed then
            if sb'event then nsb <= nsb + 1; end if;
            -- (the value before an event is the value that was there the cycle before)
            if sa'event and sa'last_value /= sa_before then badsa <= badsa + 1; end if;
        end if;
        sa_before <= sa;
    end process;

    g: entity sv2vhdl.sv_tranif1 port map (a => a, b => b, ctrl => en);
    -- (two in a row on one control, the second a resistive one)
    h1: entity sv2vhdl.sv_tranif0 port map (a => a2, b => m2, ctrl => en2);
    h2: entity sv2vhdl.sv_rtranif0 port map (a => m2, b => b2, ctrl => en2);
    f: entity sv2vhdl.sv_tranif1 port map (a => fa, b => fb, ctrl => fa);

    mon: process (a, b, en)
    begin
        if armed then
            cycles <= cycles + 1;
            if b'event then bev <= bev + 1; end if;
            if b'event and (en'event or a'event) then same <= same + 1; end if;
        end if;
    end process;

    mon2: process (m2, b2, en2)
    begin
        if armed then
            cycles2 <= cycles2 + 1;
            if m2'event and b2'event and en2'event then same2 <= same2 + 1; end if;
        end if;
    end process;

    check: process
    begin
        a <= '1'; en <= '0'; a2 <= '1'; en2 <= '1'; fa <= '0';
        ssrc <= '1'; sd <= '1'; sb <= '1';
        sv_net_short(".resolver6_ctl.sb", ".resolver6_ctl.sz");
        pc <= '1'; pd <= '1'; pb <= '1';
        sv_net_short(".resolver6_ctl.pb", ".resolver6_ctl.pz");
        x1 <= '0'; y1 <= '0';
        la <= "101"; ma <= "011"; lsel <= '0'; msrc <= '0';
        wait for 1 ns;
        t.check(lb = "ZZZ" and mb = "ZZZ", "ctl: one control, three switches, off: " & to_string(lb) & " "
                & to_string(mb));
        t.check(ssel = '1' and sa = '1' and sb = '1' and st = "111", "ctl: a control behind a switch, on: "
                & chr(ssel) & chr(sa) & chr(sb) & " " & to_string(st));
        t.check(b = 'Z' and m2 = 'Z' and b2 = 'Z', "ctl: off: " & chr(b) & chr(m2) & chr(b2));
        armed <= true;
        wait for 1 ns;
        en <= '1'; en2 <= '0';
        wait for 1 ns;
        t.check(b = '1' and m2 = '1' and b2 = 'H', "ctl: on: " & chr(b) & chr(m2) & chr(b2));
        a <= '0';
        wait for 1 ns;
        t.check(b = '0', "ctl: what is passed changes: " & chr(b));
        en <= '0'; a <= '1'; en2 <= '1';
        wait for 1 ns;
        t.check(b = 'Z' and m2 = 'Z' and b2 = 'Z', "ctl: off as the driver changes: " & chr(b) & chr(m2)
                & chr(b2));
        en <= 'X';
        wait for 1 ns;
        t.check(b = 'X', "ctl: the control unknown: " & chr(b));
        en <= '1';
        wait for 1 ns;
        t.check(b = '1', "ctl: on again: " & chr(b));
        t.check(cycles = 5 and bev = 5 and same = 5, "ctl: five steps: " & natural'image(cycles)
                & " cycles with an event, the far wire has " & natural'image(bev) & " events, "
                & natural'image(same) & " of them in the cycle of what caused them");
        t.check(cycles2 = 2 and same2 = 2, "ctl: two switches on one control: " & natural'image(cycles2)
                & " cycles, in " & natural'image(same2) & " of them both wires behind with the control");

        -- its own net turns it on
        t.check(fb = 'Z', "ctl: a switch that its own net keeps off: " & chr(fb));
        fa <= '1';
        wait for 1 ns;
        t.check(fb = '1', "ctl: ... and turns on: " & chr(fb));
        fa <= 'H';
        wait for 1 ns;
        t.check(fb = 'H', "ctl: ... with a weak 1: " & chr(fb));
        fa <= '0';
        wait for 1 ns;
        t.check(fb = 'Z', "ctl: ... and off: " & chr(fb));

        -- the control behind a switch: off as the data changes, and on as it changes back
        for i in 1 to 2 loop
            ssrc <= '0'; sd <= '0'; pc <= '0'; pd <= '0';
            wait for 1 ns;
            t.check(ssel = '0' and sa = '0' and sb = '1' and st = "ZZZ", "ctl: the control behind a switch "
                    & "goes off as the data changes: " & chr(ssel) & chr(sa) & chr(sb) & " " & to_string(st));
            ssrc <= '1'; sd <= '1'; pc <= '1'; pd <= '1';
            wait for 1 ns;
            t.check(ssel = '1' and sa = '1' and sb = '1' and st = "111", "ctl: ... and on as it changes "
                    & "back: " & chr(ssel) & chr(sa) & chr(sb) & " " & to_string(st));
        end loop;
        -- one control, three switches: only the control changes
        lsel <= '1'; msrc <= '1';
        wait for 1 ns;
        t.check(lb = "101" and mb = "011", "ctl: one control, three switches, on: " & to_string(lb) & " "
                & to_string(mb));
        lsel <= '0'; msrc <= '0';
        wait for 1 ns;
        t.check(lb = "ZZZ" and mb = "ZZZ", "ctl: ... and off: " & to_string(lb) & " " & to_string(mb));

        -- two lots that control each other
        t.check(x2 = 'Z' and y2 = 'Z', "ctl: two lots that control each other, both off: " & chr(x2) & chr(y2));
        x1 <= '1';
        wait for 1 ns;
        t.check(x2 = 'Z' and y2 = '0', "ctl: ... one turns the other's switch on: " & chr(x2) & chr(y2));
        y1 <= '1';
        wait for 1 ns;
        t.check(x2 = '1' and y2 = '1', "ctl: ... and that one this one's: " & chr(x2) & chr(y2));
        x1 <= '0'; y1 <= '0';
        wait for 1 ns;
        t.check(x2 = 'Z' and y2 = 'Z', "ctl: ... both off in one cycle: " & chr(x2) & chr(y2));
        x1 <= '1'; y1 <= '1';
        wait for 1 ns;
        t.check(x2 = '1' and y2 = '1', "ctl: ... both on in one cycle: " & chr(x2) & chr(y2));
        t.check(nsb = 0 and badsa = 0, "ctl: the driven wire behind that switch never moved: "
                & natural'image(nsb) & " events on it; the wire before it had " & natural'image(badsa)
                & " events with a value before them that was never there");
        t.check(nsz = 0 and sz = '1', "ctl: ... nor a plain wire that is shorted to it: " & natural'image(nsz)
                & " events, " & chr(sz));
        t.check(npz = 0 and pz = '1' and pa = '1', "ctl: the same with a plain signal for the control: "
                & natural'image(npz) & " events on the plain wire, " & chr(pz) & chr(pa));
        t.done("a gated switch passes and stops in the cycle in which its control changes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A driver handed over across switches in one cycle: the wires stay where
-- they are, without an event.  And a strong driver that lets go beside a
-- weak one behind a switch: both wires go to the weak value in one cycle.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_hand is end entity;

architecture test of resolver6_hand is
    signal x, y : std_logic;
    -- (a wire with no pin on it, shorted to x: the kernel gives it its value at once, so it would show a
    -- lot that is written twice in a cycle)
    signal z : std_logic;
    signal nz : natural := 0;
    signal x2, m2, y2 : std_logic;
    signal x3, y3 : std_logic;
    signal armed : boolean := false;
    signal n1, n2, n3, both3 : natural := 0;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => x, b => y);
    s2: entity sv2vhdl.sv_tran port map (a => x2, b => m2);
    s3: entity sv2vhdl.sv_rtran port map (a => m2, b => y2);
    s4: entity sv2vhdl.sv_tran port map (a => x3, b => y3);

    mon1: process (x, y) begin if armed then n1 <= n1 + 1; end if; end process;
    monz: process (z) begin if armed then nz <= nz + 1; end if; end process;
    mon2: process (x2, m2) begin if armed then n2 <= n2 + 1; end if; end process;

    mon3: process (x3, y3)
    begin
        if armed then
            n3 <= n3 + 1;
            if x3'event and y3'event then both3 <= both3 + 1; end if;
        end if;
    end process;

    check: process
    begin
        x <= '1'; y <= 'Z';
        x2 <= '1'; m2 <= 'Z'; y2 <= 'Z';
        x3 <= '1'; y3 <= 'L';
        sv_net_short(".resolver6_hand.x", ".resolver6_hand.z");
        wait for 1 ns;
        t.check(y = '1' and m2 = '1' and y3 = '1' and z = '1', "hand: driven: " & chr(y) & chr(m2) & chr(y3)
                & chr(z));
        armed <= true;
        wait for 1 ns;
        for i in 1 to 3 loop
            x <= 'Z'; y <= '1';
            x2 <= 'Z'; m2 <= '1';
            wait for 1 ns;
            x <= '1'; y <= 'Z';
            x2 <= '1'; m2 <= 'Z';
            wait for 1 ns;
        end loop;
        t.check(n1 = 0 and x = '1' and y = '1', "hand: six times from one side of a switch to the other: "
                & natural'image(n1) & " events on the two wires");
        t.check(nz = 0 and z = '1', "hand: ... and " & natural'image(nz) & " on a plain wire that is shorted "
                & "to one of them");
        t.check(n2 = 0 and x2 = '1' and m2 = '1', "hand: ... with a resistive switch behind: "
                & natural'image(n2) & " events");
        x3 <= 'Z';
        wait for 1 ns;
        t.check(x3 = 'L' and y3 = 'L' and n3 = 1 and both3 = 1, "hand: a strong driver lets go beside a weak "
                & "one behind a switch: " & chr(x3) & chr(y3) & ", " & natural'image(n3) & " cycles, "
                & natural'image(both3) & " with both wires");
        t.done("a driver handed over across switches leaves no event");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Switches inside modules, at different depths: the lot of the nets that
-- they join is as high in the kernel's order as the deepest of them.  A
-- signal above the lot -- behind a function in a port map, with a driver
-- of its own -- is calculated once in a cycle, after the lot: it has no
-- event when its own driver lets go as the lot takes over.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_cell is
    port (o : out std_logic;
          tap : inout std_logic;
          en : in std_logic);
end entity;

architecture a of resolver6_cell is
begin
    o <= '1' when en = '1' else 'Z';
    t: entity sv2vhdl.sv_tran port map (a => o, b => tap);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver6_wrap is
    port (o : out std_logic;
          tap : inout std_logic;
          en : in std_logic);
end entity;

architecture a of resolver6_wrap is
begin
    u: entity work.resolver6_cell port map (o => o, tap => tap, en => en);
end architecture;

-- (the same with a driver of its own on its port, and the cell behind a function)
library ieee;
use ieee.std_logic_1164.all;

entity resolver6_mid is
    port (m : out std_logic;
          tap : inout std_logic;
          en, em : in std_logic);
end entity;

architecture a of resolver6_mid is
    function same (s : std_logic) return std_logic is
    begin
        return s;
    end function;
begin
    m <= 'L';
    m <= '1' when em = '1' else 'Z';
    u: entity work.resolver6_cell port map (same(o) => m, tap => tap, en => en);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_deep is end entity;

architecture test of resolver6_deep is
    function same (s : std_logic) return std_logic is
    begin
        return s;
    end function;

    signal w, tp, far : std_logic;
    signal eo, ei : std_logic := '0';
    signal armed : boolean := false;
    signal ev, re, bad : natural := 0;
    signal before : std_logic := 'U';
    -- a second signal above: the cell's port goes into a signal of the module around it, which has a
    -- driver of its own, and that into a signal here, which has one too
    signal w2, tp2, far2 : std_logic;
    signal eo2, em2, ei2 : std_logic := '0';
    signal ev2 : natural := 0;
    -- a short that makes the lot deeper: the cell's tap is shorted to a wire that goes three modules down
    signal w3, tp3, hi : std_logic;
    signal eo3, ei3 : std_logic := '0';
    signal ev3 : natural := 0;
    signal tick : bit := '0';
    shared variable t : tally;
begin
    w3 <= 'L';
    w3 <= '1' when eo3 = '1' else 'Z';
    u3: entity work.resolver6_cell port map (same(o) => w3, tap => tp3, en => ei3);
    d3: entity work.resolver6_d3 port map (io => hi);

    mon3: process (w3) begin if armed then ev3 <= ev3 + 1; end if; end process;

    w2 <= 'L';
    w2 <= '1' when eo2 = '1' else 'Z';
    u2: entity work.resolver6_mid port map (same(m) => w2, tap => tp2, en => ei2, em => em2);
    s2: entity sv2vhdl.sv_tran port map (a => tp2, b => far2);

    mon2: process (w2) begin if armed then ev2 <= ev2 + 1; end if; end process;

    -- the wire has a weak 0 and a driver; the module's port drives it through a function, and the
    -- module's switch joins that port to a tap that goes on, two modules up, through another switch
    w <= 'L';
    w <= '1' when eo = '1' else 'Z';
    u: entity work.resolver6_wrap port map (same(o) => w, tap => tp, en => ei);
    s: entity sv2vhdl.sv_tran port map (a => tp, b => far);

    mon: process (w)
    begin
        if armed then
            ev <= ev + 1;
            if rising_edge(w) then re <= re + 1; end if;
            if w'last_value /= before then bad <= bad + 1; end if;
        end if;
        before <= w;
    end process;

    check: process
    begin
        eo <= '1'; eo2 <= '1'; eo3 <= '1';
        wait for 1 ns;
        t.check(w = '1' and tp = 'Z' and far = 'Z', "deep: driven from outside: " & chr(w) & chr(tp) & chr(far));
        t.check(w2 = '1' and far2 = 'Z', "deep: the second signal above: " & chr(w2) & chr(far2));
        armed <= true;
        wait for 1 ns;
        -- the driver here, the cell's, the one of the module between, and round again
        for i in 1 to 2 loop
            eo2 <= '0'; ei2 <= '1';
            wait for 1 ns;
            t.check(w2 = '1' and far2 = '1', "deep: the second signal, handed to the cell: " & chr(w2) & chr(far2));
            ei2 <= '0'; em2 <= '1';
            wait for 1 ns;
            t.check(w2 = '1' and far2 = 'Z', "deep: ... to the module between: " & chr(w2) & chr(far2));
            em2 <= '0'; eo2 <= '1';
            wait for 1 ns;
        end loop;
        t.check(ev2 = 0 and w2 = '1', "deep: the second signal above the lot, its driver handed round six "
                & "times: " & natural'image(ev2) & " events");
        -- the lot is made deeper by a short in the cycle in which the drivers change (the handover is asked
        -- for one cycle before the short: the drivers follow their enables a cycle later)
        for i in 1 to 2 loop
            eo3 <= '0'; ei3 <= '1';
            tick <= not tick; wait on tick;
            sv_net_short(".resolver6_deep.tp3", ".resolver6_deep.hi");
            wait for 1 ns;
            t.check(w3 = '1' and tp3 = '1' and hi = '1', "deep: handed to the cell as its tap is shorted to a "
                    & "wire three modules deep: " & chr(w3) & chr(tp3) & chr(hi));
            ei3 <= '0'; eo3 <= '1';
            tick <= not tick; wait on tick;
            sv_net_short(".resolver6_deep.tp3", ".resolver6_deep.hi", false);
            wait for 1 ns;
            t.check(w3 = '1' and tp3 = 'Z' and hi = 'Z', "deep: handed back as the short goes out: " & chr(w3)
                    & chr(tp3) & chr(hi));
        end loop;
        t.check(ev3 = 0, "deep: the signal above a lot that a short makes deeper in the cycle of the "
                & "handover: " & natural'image(ev3) & " events");
        for i in 1 to 3 loop
            eo <= '0'; ei <= '1';
            wait for 1 ns;
            t.check(w = '1' and tp = '1' and far = '1', "deep: handed to the module: " & chr(w) & chr(tp)
                    & chr(far));
            ei <= '0'; eo <= '1';
            wait for 1 ns;
            t.check(w = '1' and tp = 'Z' and far = 'Z', "deep: handed back: " & chr(w) & chr(tp) & chr(far));
        end loop;
        t.check(ev = 0 and re = 0 and bad = 0, "deep: the wire above the lot, its driver handed over six "
                & "times: " & natural'image(ev) & " events, " & natural'image(re) & " rising edges");
        eo <= '0';
        wait for 1 ns;
        t.check(w = 'L' and ev = 1 and bad = 0, "deep: both let go: " & chr(w) & ", " & natural'image(ev)
                & " event, " & natural'image(bad) & " with a value before it that was never there");
        t.done("a signal above a lot of nets at different depths is calculated once");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A row of 3000 switches: the far wire has the driver's value in the cycle
-- in which it changes.  And a ring of 300, which is solved as a whole.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_long is end entity;

architecture test of resolver6_long is
    constant NROW : positive := 3000;
    constant NRING : positive := 300;
    signal n : std_logic_vector(0 to NROW);
    signal r : std_logic_vector(0 to NRING - 1);
    signal armed : boolean := false;
    signal cycles, same, rcycles, rsame : natural := 0;
    shared variable t : tally;
begin
    g: for i in 1 to NROW generate
        s: entity sv2vhdl.sv_tran port map (a => n(i - 1), b => n(i));
    end generate;

    h: for i in 0 to NRING - 1 generate
        s: entity sv2vhdl.sv_tran port map (a => r(i), b => r((i + 1) mod NRING));
    end generate;

    mon: process (n(0), n(NROW))
    begin
        if armed then
            cycles <= cycles + 1;
            if n(0)'event and n(NROW)'event then same <= same + 1; end if;
        end if;
    end process;

    rmon: process (r(0), r(NRING / 2))
    begin
        if armed then
            rcycles <= rcycles + 1;
            if r(0)'event and r(NRING / 2)'event then rsame <= rsame + 1; end if;
        end if;
    end process;

    check: process
    begin
        n(0) <= '0'; r(0) <= '0';
        wait for 1 ns;
        t.check(n(NROW) = '0' and n(NROW / 2) = '0', "long: the row driven: " & chr(n(NROW / 2)) & chr(n(NROW)));
        t.check(r(NRING / 2) = '0' and r(NRING - 1) = '0', "long: the ring driven: " & chr(r(NRING / 2)) & chr(r(NRING - 1)));
        armed <= true;
        wait for 1 ns;
        for i in 1 to 10 loop
            n(0) <= '1'; r(0) <= '1';
            wait for 1 ns;
            n(0) <= '0'; r(0) <= 'Z';
            wait for 1 ns;
        end loop;
        t.check(cycles = 20 and same = 20 and n(NROW) = '0', "long: twenty changes at one end of the row: "
                & natural'image(cycles) & " cycles with an event at an end, in " & natural'image(same)
                & " of them at both");
        t.check(rcycles = 20 and rsame = 20 and r(NRING / 2) = 'Z', "long: the ring driven and let go ten times: "
                & natural'image(rcycles) & " cycles, in " & natural'image(rsame) & " of them the wire "
                & "across the ring with the driven one; " & chr(r(NRING / 2)));
        t.done("a row of 3000 switches and a ring of 300");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- (a cell that drives its port and has a resistive switch from the port to
-- a tap, and a module around it; a cell whose output follows its input, and
-- one with a function in its port map; a module that only reads a signal on
-- a port of mode inout; a gated switch inside a module, its control a port
-- of mode inout of the module)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_c1 is
    port (d : in std_logic; o : out std_logic; tap : inout std_logic);
end entity;

architecture a of resolver6_c1 is
begin
    o <= d;
    t: entity sv2vhdl.sv_rtran port map (a => o, b => tap);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver6_c2 is
    port (d : in std_logic; o : out std_logic; tap : inout std_logic);
end entity;

architecture a of resolver6_c2 is
begin
    u: entity work.resolver6_c1 port map (d => d, o => o, tap => tap);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver6_c3 is
    port (d : in std_logic; o : out std_logic);
end entity;

architecture a of resolver6_c3 is
begin
    o <= d;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver6_c4 is
    port (d : in std_logic; o : out std_logic);
end entity;

architecture a of resolver6_c4 is
    function same (s : std_logic) return std_logic is
    begin
        return s;
    end function;
begin
    u: entity work.resolver6_c3 port map (d => d, same(o) => o);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver6_rd is
    port (io : inout std_logic);
end entity;

architecture a of resolver6_rd is
    signal seen : natural := 0;
begin
    process (io) begin seen <= seen + 1; end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_swm is
    port (a, b : inout std_logic; en : inout std_logic);
end entity;

architecture a of resolver6_swm is
begin
    g: entity sv2vhdl.sv_tranif1 port map (a => a, b => b, ctrl => en);
end architecture;

------------------------------------------------------------------------
-- A short that is put in, or taken out, in the cycle in which something
-- of its lot changes.  The nets are made anew in that cycle, and with them
-- the places in the kernel's order: what waits there for its value has to
-- wait where it is now.
--
-- A cell drives its port and has a resistive switch from it; the port goes
-- into the wire w through a function, and w through another resistive
-- switch to v.  In one cycle the cell's driver changes and y is shorted to
-- v (and, later, the short is taken out): w has the port's value of that
-- cycle.
--
-- A gated switch whose control comes through a function in a port map.  In
-- one cycle the control turns the switch off, the wire before it changes,
-- and a plain wire with a weak 1 of its own is shorted to the wire behind
-- it: the plain wire stays at its weak 1, with no event.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_inshort is end entity;

architecture test of resolver6_inshort is
    function same (s : std_logic) return std_logic is
    begin
        return s;
    end function;

    signal d : std_logic := 'Z';
    signal tap, w, v, y : std_logic;
    signal ssrc : std_logic := '1';
    signal sel, a, b, z : std_logic;
    signal nz, nzr : natural := 0;
    signal armed : boolean := false;
    signal tick : bit := '0';
    shared variable t : tally;
begin
    k: entity work.resolver6_c2 port map (d => d, same(o) => w, tap => tap);
    s: entity sv2vhdl.sv_rtran port map (a => w, b => v);

    ks: entity work.resolver6_c3 port map (d => ssrc, same(o) => sel);
    g: entity sv2vhdl.sv_tranif1 port map (a => a, b => b, ctrl => sel);
    z <= 'H';

    zmon: process (z)
    begin
        if armed then
            nz <= nz + 1;
            if rising_edge(z) then nzr <= nzr + 1; end if;
        end if;
    end process;

    process
    begin
        d <= 'Z'; y <= 'X'; a <= '1';
        wait for 1 ns;
        t.check(sel = '1' and b = '1' and z = 'H', "inshort: before: " & chr(sel) & chr(b) & chr(z));

        -- (the cell's driver follows its input a cycle later: in THAT cycle
        -- y's driver changes and the short goes in)
        d <= '0';
        tick <= not tick; wait on tick;
        y <= '1';
        sv_net_short(".resolver6_inshort.v", ".resolver6_inshort.y");
        wait for 1 ns;
        t.check(w = '0' and v = '1' and y = '1' and tap = 'L',
                "inshort: a short put in in the cycle in which the port below changes: w " & chr(w) & " v "
                & chr(v) & " y " & chr(y) & " tap " & chr(tap));

        d <= '1';
        tick <= not tick; wait on tick;
        sv_net_short(".resolver6_inshort.v", ".resolver6_inshort.y", false);
        wait for 1 ns;
        t.check(w = '1' and v = 'H' and y = '1' and tap = 'H',
                "inshort: ... and taken out in the cycle in which it changes again: w " & chr(w) & " v "
                & chr(v) & " y " & chr(y) & " tap " & chr(tap));

        d <= '0';
        wait for 1 ns;
        t.check(w = '0' and v = 'L', "inshort: ... and a change with no short: w " & chr(w) & " v " & chr(v));

        -- the control behind a function, and a short onto the wire behind
        -- the switch
        armed <= true;
        wait for 1 ns;
        ssrc <= '0';
        tick <= not tick; wait on tick;
        a <= '0';
        sv_net_short(".resolver6_inshort.b", ".resolver6_inshort.z");
        wait for 1 ns;
        t.check(sel = '0' and a = '0' and b = 'H' and z = 'H',
                "inshort: the control off, the data changed and a wire shorted on in one cycle: "
                & chr(sel) & chr(a) & chr(b) & chr(z));
        t.check(nz = 0 and nzr = 0, "inshort: ... no event on the wire that was shorted on (it was 'H' and is): "
                & natural'image(nz) & " events, " & natural'image(nzr) & " rising edges");
        t.done("a short that changes in the cycle of a change");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- The control of a gated switch has its value of the cycle where the
-- kernel calculates it, whatever kind of signal it is: the lot of the
-- switch is written after it, once.  Six switches, each between a wire a
-- and a wire b with a weak 1 of its own and a plain wire z shorted to it;
-- in one cycle the control turns the switch off and a goes to 0.  b and z
-- stay at the weak 1, with no event.  The controls: (0) behind two
-- functions in port maps; (1) a signal of which 'transaction is used; (2)
-- 'stable; (3) 'quiet; (4) one that a port of mode inout of a module that
-- only reads it is mapped to; (5) the switch is in a module, its control a
-- port of mode inout of that module.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_late is end entity;

architecture test of resolver6_late is
    function same (s : std_logic) return std_logic is
    begin
        return s;
    end function;

    type counts is array (0 to 5) of natural;
    signal a, b, z, sel : std_logic_vector(0 to 5);
    signal fsrc : std_logic := '1';
    signal nz, nb : counts := (others => 0);
    signal armed : boolean := false;
    signal tick : bit := '0';
    signal uses : natural := 0;
    shared variable t : tally;
begin
    g: for i in 0 to 4 generate
        s: entity sv2vhdl.sv_tranif1 port map (a => a(i), b => b(i), ctrl => sel(i));
    end generate;
    m: entity work.resolver6_swm port map (a => a(5), b => b(5), en => sel(5));
    b <= (others => 'H');

    kf: entity work.resolver6_c4 port map (d => fsrc, same(o) => sel(0));
    tp: process begin wait on sel(1)'transaction; uses <= uses + 1; end process;
    sp: process (sel) begin if sel(2)'stable then null; end if; end process;
    qp: process (sel) begin if sel(3)'quiet then null; end if; end process;
    rd: entity work.resolver6_rd port map (io => sel(4));

    mon: for i in 0 to 5 generate
        process (z(i)) begin if armed then nz(i) <= nz(i) + 1; end if; end process;
        process (b(i)) begin if armed then nb(i) <= nb(i) + 1; end if; end process;
    end generate;

    process
        constant kinds : string := "ftsqim";
    begin
        a <= (others => 'Z');
        sel(1 to 5) <= "11111";
        for i in 0 to 5 loop
            sv_net_short(".resolver6_late.b(" & integer'image(i) & ")",
                         ".resolver6_late.z(" & integer'image(i) & ")");
        end loop;
        wait for 1 ns;
        t.check(sel = "111111" and b = "HHHHHH" and z = "HHHHHH", "late: before: the switches on, nothing driven");
        armed <= true;
        wait for 1 ns;

        -- (the control behind the functions follows its source a cycle
        -- later: the others, and the data, change in that cycle)
        fsrc <= '0';
        tick <= not tick; wait on tick;
        sel(1 to 5) <= "00000";
        a <= (others => '0');
        wait for 1 ns;
        for i in 0 to 5 loop
            t.check(sel(i) = '0' and a(i) = '0' and b(i) = 'H' and z(i) = 'H' and nz(i) = 0 and nb(i) = 0,
                    "late: control " & kinds(i + 1) & " off and the data changed in one cycle: "
                    & chr(sel(i)) & chr(a(i)) & chr(b(i)) & chr(z(i)) & ", " & natural'image(nb(i))
                    & " events behind the switch, " & natural'image(nz(i)) & " on the plain wire");
        end loop;
        t.done("controls of every kind have their value before the lot is written");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Switches that control each other.  Two gated switches, each between a
-- driven wire and the control of the other: the controls are driven to 0,
-- the switches are off, and every wire is at its driver's value -- from the
-- first cycle of the simulation, and when all four drivers come in one
-- cycle later on.  With the controls not driven the switches pass unknowns;
-- when they are driven the unknown is gone (it does not hold itself up).
-- Three switches and a short, two lots that control each other.  Two
-- switches that hold each other ON: turned on by a pulse they stay on when
-- the pulse is gone, until the data goes -- and a switch of another lot
-- that one of them controls follows.  And a lot that does not rest while
-- the switches whose control is unknown pass nothing, and does when they
-- pass what they make of that.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_cross is end entity;

architecture test of resolver6_cross is
    signal a1, x1, b1, y1 : std_logic;
    signal a2, x2, b2, y2 : std_logic;
    signal a3, x3, b3, y3 : std_logic;
    signal w0, w1, w2, w4, w5, p0 : std_logic;
    signal la, lx, lb, ly, lz : std_logic;
    signal oa, ob : std_logic;
    signal n0, n1, n2, n3 : std_logic;
    signal nlz : natural := 0;
    signal armed : boolean := false;
    shared variable t : tally;
begin
    c1: entity sv2vhdl.sv_tranif1 port map (a => a1, b => x1, ctrl => y1);
    c2: entity sv2vhdl.sv_tranif1 port map (a => b1, b => y1, ctrl => x1);
    a1 <= '1'; x1 <= '0'; b1 <= '1'; y1 <= '0';

    d1: entity sv2vhdl.sv_tranif1 port map (a => a2, b => x2, ctrl => y2);
    d2: entity sv2vhdl.sv_tranif1 port map (a => b2, b => y2, ctrl => x2);

    f1: entity sv2vhdl.sv_tranif1 port map (a => a3, b => x3, ctrl => y3);
    f2: entity sv2vhdl.sv_tranif1 port map (a => b3, b => y3, ctrl => x3);

    e0: entity sv2vhdl.sv_tranif0 port map (a => w1, b => w0, ctrl => w5);
    e1: entity sv2vhdl.sv_tranif1 port map (a => w0, b => w2, ctrl => w5);
    e2: entity sv2vhdl.sv_tranif0 port map (a => w5, b => w4, ctrl => w2);
    ea: entity sv2vhdl.sv_alias port map (a => p0, b => w1);
    w1 <= '1'; w2 <= '0'; w4 <= '0';

    l1: entity sv2vhdl.sv_tranif1 port map (a => la, b => lx, ctrl => ly);
    l2: entity sv2vhdl.sv_tranif1 port map (a => lb, b => ly, ctrl => lx);
    lx <= 'L'; ly <= 'L';
    lo: entity sv2vhdl.sv_tranif1 port map (a => oa, b => ob, ctrl => ly);
    oa <= '1';

    ns0: entity sv2vhdl.sv_rtranif1 port map (a => n1, b => n2, ctrl => n1);
    ns1: entity sv2vhdl.sv_tranif0 port map (a => n1, b => n3, ctrl => n1);
    ns2: entity sv2vhdl.sv_rtranif0 port map (a => n2, b => n0, ctrl => n3);
    na: entity sv2vhdl.sv_alias port map (a => n1, b => n0);
    n1 <= 'H'; n2 <= '0'; n0 <= 'H';

    lzmon: process (lz) begin if armed then nlz <= nlz + 1; end if; end process;

    process
    begin
        a2 <= 'Z'; x2 <= 'Z'; b2 <= 'Z'; y2 <= 'Z';
        a3 <= 'Z'; x3 <= 'Z'; b3 <= 'Z'; y3 <= 'Z';
        la <= '1'; lb <= '1'; lx <= 'Z';
        sv_net_short(".resolver6_cross.ly", ".resolver6_cross.lz");
        wait for 1 ns;
        t.check(a1 = '1' and x1 = '0' and b1 = '1' and y1 = '0',
                "cross: two switches that control each other, the controls driven to 0 from the start: "
                & chr(a1) & chr(x1) & chr(b1) & chr(y1));
        t.check(w0 = '1' and w1 = '1' and w2 = '0' and w4 = '0' and w5 = '0',
                "cross: two lots that control each other, with a short: " & chr(w0) & chr(w1) & chr(w2)
                & chr(w4) & chr(w5));
        t.check(lx = 'L' and ly = 'L' and lz = 'L' and ob = 'Z',
                "cross: two switches that can hold each other on: off: " & chr(lx) & chr(ly) & chr(ob));
        t.check(n0 = 'H' and n1 = 'H' and n2 = '0' and n3 = 'Z',
                "cross: a lot that rests on what a switch with an unknown control passes: "
                & chr(n0) & chr(n1) & chr(n2) & chr(n3));

        -- the data driven, the controls not: unknown; the controls driven: gone
        a2 <= '1'; b2 <= '1';
        a3 <= '1'; x3 <= '0'; b3 <= '1'; y3 <= '0';
        wait for 1 ns;
        t.check(a2 = '1' and x2 = 'X' and b2 = '1' and y2 = 'X',
                "cross: ... the controls not driven: the switches pass unknowns: "
                & chr(a2) & chr(x2) & chr(b2) & chr(y2));
        t.check(a3 = '1' and x3 = '0' and b3 = '1' and y3 = '0',
                "cross: ... the four drivers in one cycle, after nothing was driven: "
                & chr(a3) & chr(x3) & chr(b3) & chr(y3));
        x2 <= '0'; y2 <= '0';
        wait for 1 ns;
        t.check(a2 = '1' and x2 = '0' and b2 = '1' and y2 = '0',
                "cross: ... the controls driven: the unknown is gone: " & chr(a2) & chr(x2) & chr(b2) & chr(y2));
        a2 <= '0'; b2 <= '0';
        wait for 1 ns;
        a2 <= '1'; b2 <= '1';
        wait for 1 ns;
        t.check(a2 = '1' and x2 = '0' and b2 = '1' and y2 = '0',
                "cross: ... and when the data has changed: " & chr(a2) & chr(x2) & chr(b2) & chr(y2));

        -- the pair that holds itself on
        armed <= true;
        wait for 1 ns;
        lx <= '1';
        wait for 1 ns;
        t.check(lx = '1' and ly = '1' and lz = '1' and nlz = 1 and ob = '1',
                "cross: turned on by a pulse: " & chr(lx) & chr(ly) & chr(ob) & ", " & natural'image(nlz)
                & " event on the wire behind");
        lx <= 'Z';
        wait for 1 ns;
        t.check(lx = '1' and ly = '1' and nlz = 1 and ob = '1', "cross: ... they stay on when the pulse is gone: "
                & chr(lx) & chr(ly) & chr(ob) & ", " & natural'image(nlz) & " event");
        la <= '0';
        wait for 1 ns;
        t.check(lx = 'L' and ly = 'L' and nlz = 2 and ob = 'Z', "cross: ... and go off with the data: "
                & chr(lx) & chr(ly) & chr(ob) & ", " & natural'image(nlz) & " events");
        la <= '1';
        wait for 1 ns;
        t.check(lx = 'L' and ly = 'L' and nlz = 2 and ob = 'Z', "cross: ... and stay off: " & chr(lx) & chr(ly)
                & chr(ob));
        t.done("switches that control each other");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A row of lots, each controlled by a net of the one before: a change at
-- the head is at the far end in the same cycle, with one event there.  The
-- stages are declared from the far end.  And two such rows that a short
-- makes one while the simulation runs.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_chain is end entity;

architecture test of resolver6_chain is
    constant NSTG : natural := 100;
    constant NJOIN : natural := 80;
    constant KGAP : natural := 41;
    signal p, q : std_logic_vector(0 to NSTG);
    signal p2, q2 : std_logic_vector(0 to NJOIN);
    signal gap : std_logic;
    signal far, far2 : std_logic;
    signal nfar, nfar2 : natural := 0;
    signal armed : boolean := false;
    shared variable t : tally;
begin
    g: for j in 1 to NSTG generate
        s: entity sv2vhdl.sv_tranif1 port map (a => p(NSTG + 1 - j), b => q(NSTG + 1 - j), ctrl => q(NSTG - j));
    end generate;
    h: entity sv2vhdl.sv_tran port map (a => p(0), b => q(0));
    q <= (others => 'L');

    g2: for j in 1 to NJOIN generate
        ga: if NJOIN + 1 - j /= KGAP generate
            s: entity sv2vhdl.sv_tranif1 port map (a => p2(NJOIN + 1 - j), b => q2(NJOIN + 1 - j), ctrl => q2(NJOIN - j));
        end generate;
        gb: if NJOIN + 1 - j = KGAP generate
            s: entity sv2vhdl.sv_tranif1 port map (a => p2(KGAP), b => q2(KGAP), ctrl => gap);
        end generate;
    end generate;
    h2: entity sv2vhdl.sv_tran port map (a => p2(0), b => q2(0));
    q2 <= (others => 'L');
    gap <= 'L';

    fmon: process (far) begin if armed then nfar <= nfar + 1; end if; end process;
    fmon2: process (far2) begin if armed then nfar2 <= nfar2 + 1; end if; end process;

    process
    begin
        p <= (others => '1');
        p2 <= (others => '1');
        sv_net_short(".resolver6_chain.q(" & integer'image(NSTG) & ")", ".resolver6_chain.far");
        sv_net_short(".resolver6_chain.q2(" & integer'image(NJOIN) & ")", ".resolver6_chain.far2");
        wait for 1 ns;
        t.check(q(NSTG) = '1' and far = '1' and q(NSTG / 2) = '1', "chain: every stage on: " & chr(q(NSTG)));
        t.check(q2(KGAP - 1) = '1' and q2(KGAP) = 'L' and q2(NJOIN) = 'L' and far2 = 'L',
                "chain: two rows: " & chr(q2(KGAP - 1)) & chr(q2(KGAP)) & chr(q2(NJOIN)));
        armed <= true;
        wait for 1 ns;
        p(0) <= '0';
        wait for 1 ns;
        t.check(q(0) = '0' and q(1) = 'L' and q(NSTG) = 'L' and nfar = 1,
                "chain: the head at 0: every stage off in that cycle: " & chr(q(NSTG)) & ", "
                & natural'image(nfar) & " event at the far end");
        p(0) <= '1';
        wait for 1 ns;
        t.check(q(NSTG) = '1' and nfar = 2, "chain: ... and on again: " & chr(q(NSTG)) & ", "
                & natural'image(nfar) & " events");

        sv_net_short(".resolver6_chain.gap", ".resolver6_chain.q2(" & integer'image(KGAP - 1) & ")");
        wait for 1 ns;
        t.check(q2(KGAP) = '1' and q2(NJOIN) = '1' and far2 = '1' and nfar2 = 1,
                "chain: a short makes the two rows one: " & chr(q2(KGAP)) & chr(q2(NJOIN)) & ", "
                & natural'image(nfar2) & " event at the far end");
        p2(0) <= '0';
        wait for 1 ns;
        t.check(q2(NJOIN) = 'L' and nfar2 = 2, "chain: ... which the head turns off: " & chr(q2(NJOIN)) & ", "
                & natural'image(nfar2) & " events");
        t.done("a row of lots that control each other in turn");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A lot is looked at when what it is made of has its values of the cycle,
-- and not before.  A ring with a gated switch of the behavioral kind whose
-- control is unknown: for a weak 1 on one of its nets alone the ring has
-- no value to settle at; in the cycle in which that net goes to the weak 1
-- another goes to a strong 0, and the ring is at 0.  (The kernel comes to
-- the two drivers one after the other, and to the driver of another lot in
-- between.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_mix is end entity;

architecture test of resolver6_mix is
    signal ra, rb, rc, rx : std_logic;
    signal u, v : std_logic;
    shared variable t : tally;
begin
    r1: entity sv2vhdl.sv_tran port map (a => ra, b => rb);
    r2: entity sv2vhdl.sv_tran port map (a => rb, b => rc);
    r3: entity sv2vhdl.sv_tranif1(behavioral) port map (a => rc, b => ra, ctrl => rx);
    o1: entity sv2vhdl.sv_tran port map (a => u, b => v);

    process
    begin
        ra <= 'Z'; rb <= 'Z'; rc <= 'Z'; rx <= 'X'; u <= 'Z';
        wait for 1 ns;
        rc <= 'H';
        rb <= '0';
        u <= '1';
        wait for 1 ns;
        t.check(ra = '0' and rb = '0' and rc = '0' and v = '1', "mix: the ring at 0: " & chr(ra) & chr(rb)
                & chr(rc) & ", the other lot " & chr(v));
        u <= '0';
        rb <= 'Z';
        rc <= '1';
        wait for 1 ns;
        t.check(ra = '1' and rb = '1' and rc = '1' and v = '0', "mix: the ring at 1: " & chr(ra) & chr(rb)
                & chr(rc) & ", the other lot " & chr(v));
        t.done("a lot is looked at with the values of one cycle");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A ring of wires beside pairs of wires, a driver on every wire, all of
-- them changing in every step, the ring's and the pairs' in turn: the ring
-- is solved once in a cycle, not once for every pair that the kernel comes
-- to in between.  (The test counts the solver's trace lines.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_beside is end entity;

architecture test of resolver6_beside is
    constant NRNG : natural := 24;
    signal r : std_logic_vector(0 to NRNG - 1);
    signal pa, pb : std_logic_vector(0 to NRNG - 1);
    shared variable t : tally;
begin
    g: for i in 0 to NRNG - 1 generate
        s: entity sv2vhdl.sv_tran port map (a => r(i), b => r((i + 1) mod NRNG));
        p: entity sv2vhdl.sv_tran port map (a => pa(i), b => pb(i));
    end generate;

    process
        variable val : std_logic;
    begin
        for step in 1 to 6 loop
            if step mod 2 = 1 then val := '1'; else val := '0'; end if;
            for i in 0 to NRNG - 1 loop
                r(i) <= val;
                pa(i) <= val;
            end loop;
            wait for 1 ns;
            t.check(r(0) = val and r(NRNG / 2) = val and pb(0) = val and pb(NRNG - 1) = val,
                    "beside: step " & integer'image(step) & ": " & chr(r(0)) & chr(r(NRNG / 2)) & chr(pb(0)));
        end loop;
        t.done("a ring beside other lots");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- (a gated switch in a module, from a wire of the module's to its port)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_gcell is
    port (o : out std_logic;
          src : inout std_logic;
          en : in std_logic);
end entity;

architecture a of resolver6_gcell is
begin
    g: entity sv2vhdl.sv_tranif1 port map (a => src, b => o, ctrl => en);
end architecture;

------------------------------------------------------------------------
-- The lot of a gated switch is written where it is in the kernel's order
-- when its control alone makes it change: what the lot's value goes into
-- -- a signal above the module's port, through a function -- is calculated
-- after it, once.  The signal has a weak 0 and a driver of its own; in one
-- cycle that driver lets go and the control turns the switch on (and the
-- other way round): the signal stays at 1, with no event.  The control: a
-- plain signal; one of which 'transaction is used (the kernel gives it its
-- effective value late); a net of another lot (a select line behind a
-- switch); a net of two switches that hold each other on, which is the
-- control of one of them and of the switch in the module.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_after is end entity;

architecture test of resolver6_after is
    function same (s : std_logic) return std_logic is
    begin
        return s;
    end function;

    signal wa, sa, ea : std_logic;
    signal wb, sb, eb, ebs : std_logic;
    signal wc, sc, la, lx, lb, ly : std_logic;
    signal wd, sd, ed : std_logic;
    signal na, nb, nc, nd, uses : natural := 0;
    signal armed : boolean := false;
    shared variable t : tally;
begin
    ua: entity work.resolver6_gcell port map (same(o) => wa, src => sa, en => ea);
    wa <= 'L';
    sa <= '1';

    tb: entity sv2vhdl.sv_tran port map (a => ebs, b => eb);
    ub: entity work.resolver6_gcell port map (same(o) => wb, src => sb, en => eb);
    wb <= 'L';
    sb <= '1';

    l1: entity sv2vhdl.sv_tranif1 port map (a => la, b => lx, ctrl => ly);
    l2: entity sv2vhdl.sv_tranif1 port map (a => lb, b => ly, ctrl => lx);
    lx <= 'L'; ly <= 'L';
    uc: entity work.resolver6_gcell port map (same(o) => wc, src => sc, en => ly);
    wc <= 'L';
    sc <= '1';

    ud: entity work.resolver6_gcell port map (same(o) => wd, src => sd, en => ed);
    wd <= 'L';
    sd <= '1';
    tpd: process begin wait on ed'transaction; uses <= uses + 1; end process;

    mona: process (wa) begin if armed then na <= na + 1; end if; end process;
    mond: process (wd) begin if armed then nd <= nd + 1; end if; end process;
    monb: process (wb) begin if armed then nb <= nb + 1; end if; end process;
    monc: process (wc) begin if armed then nc <= nc + 1; end if; end process;

    process
    begin
        wa <= '1'; ea <= '0';
        wd <= '1'; ed <= '0';
        wb <= '1'; ebs <= '0';
        wc <= '1'; la <= '1'; lb <= '1'; lx <= 'Z';
        wait for 1 ns;
        t.check(wa = '1' and wb = '1' and wc = '1' and wd = '1' and eb = '0' and ly = 'L',
                "after: driven from outside, the switches off: " & chr(wa) & chr(wb) & chr(wc));
        armed <= true;
        wait for 1 ns;
        for i in 1 to 2 loop
            -- the driver lets go as the control turns the switch on
            wa <= 'Z'; ea <= '1';
            wd <= 'Z'; ed <= '1';
            wb <= 'Z'; ebs <= '1';
            wc <= 'Z'; lx <= '1';
            wait for 1 ns;
            t.check(wa = '1' and wb = '1' and wc = '1' and wd = '1' and eb = '1' and ly = '1',
                    "after: handed to the switch by its control: " & chr(wa) & chr(wb) & chr(wc) & chr(wd));
            -- ... and takes over as the control turns it off
            wa <= '1'; ea <= '0';
            wd <= '1'; ed <= '0';
            wb <= '1'; ebs <= '0';
            wc <= '1'; lx <= 'Z'; la <= '0';
            wait for 1 ns;
            t.check(wa = '1' and wb = '1' and wc = '1' and wd = '1' and eb = '0' and ly = 'L',
                    "after: handed back: " & chr(wa) & chr(wb) & chr(wc) & chr(wd));
            la <= '1';
            wait for 1 ns;
        end loop;
        t.check(na = 0, "after: a plain control: the signal above the lot had " & natural'image(na) & " events");
        t.check(nd = 0, "after: a control of which 'transaction is used: " & natural'image(nd) & " events");
        t.check(nb = 0, "after: a control that is a net of another lot: " & natural'image(nb) & " events");
        t.check(nc = 0, "after: a control of its own lot and of another: " & natural'image(nc) & " events");
        t.done("the lot of a switch is written in its place when its control changes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A switch whose control is driven, and which passes an unknown onto it:
-- the control is unknown, and so is what the switch passes, at once -- with
-- no warning, and without the solver going round and round first (the
-- test looks at its trace for that).
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_known is end entity;

architecture test of resolver6_known is
    signal ka, kb : std_logic;
    shared variable t : tally;
begin
    kq: entity sv2vhdl.sv_tranif1 port map (a => ka, b => kb, ctrl => kb);
    kb <= '1';

    process
    begin
        ka <= '1';
        wait for 1 ns;
        t.check(ka = '1' and kb = '1', "known: on, and what it passes agrees: " & chr(ka) & chr(kb));
        ka <= 'X';
        wait for 1 ns;
        t.check(ka = 'X' and kb = 'X', "known: a switch that passes an unknown onto its own control: "
                & chr(ka) & chr(kb));
        ka <= '1';
        wait for 1 ns;
        t.check(ka = '1' and kb = '1', "known: ... and a known value again: " & chr(ka) & chr(kb));
        t.done("a control that was known and is unknown");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A switch across a short is nothing while the short is there, of
-- whichever kind it is: a gated switch whose control is unknown (between
-- two nets it makes an unknown of the far one), across a short of the
-- design and across one that is put in; and a switch of the behavioral kind
-- that is off (between two nets it passes a weak value), on a net that
-- nothing drives.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_across is end entity;

architecture test of resolver6_across is
    signal a, b, c, d, e, f : std_logic;
    signal x : std_logic := 'X';
    signal off : std_logic := '0';
    shared variable t : tally;
begin
    g: entity sv2vhdl.sv_tranif1 port map (a => a, b => b, ctrl => x);
    h: entity sv2vhdl.sv_tranif1(behavioral) port map (a => c, b => d, ctrl => off);
    k: entity sv2vhdl.sv_tranif1 port map (a => e, b => f, ctrl => x);
    al: entity sv2vhdl.sv_alias port map (a => e, b => f);

    process
    begin
        a <= '1'; e <= '1';
        x <= 'X'; off <= '0';
        wait for 1 ns;
        t.check(a = '1' and b = 'X', "across: a gated switch, its control unknown, between two nets: "
                & chr(a) & chr(b));
        t.check(e = '1' and f = '1', "across: ... across a short of the design: " & chr(e) & chr(f));
        sv_net_short(".resolver6_across.a", ".resolver6_across.b");
        sv_net_short(".resolver6_across.c", ".resolver6_across.d");
        wait for 1 ns;
        t.check(a = '1' and b = '1', "across: ... across a short that is put in: " & chr(a) & chr(b));
        t.check(c = 'Z' and d = 'Z', "across: a behavioral switch that is off, across a short, on a net that "
                & "nothing drives: " & chr(c) & chr(d));
        a <= '0';
        wait for 1 ns;
        t.check(a = '0' and b = '0', "across: ... the driver changes: " & chr(a) & chr(b));
        sv_net_short(".resolver6_across.a", ".resolver6_across.b", false);
        wait for 1 ns;
        t.check(a = '0' and b = 'X', "across: ... the short is taken out: " & chr(a) & chr(b));
        t.done("a switch across a short is nothing");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- The strengths behind a resistive switch, on wires with no driver of
-- their own (a wire with a weak driver of its own shows 'W' for whatever
-- is against it below strong): a strong 1 is a pull behind one sv_rtran
-- and a weak 1 behind two, which against a weak 0 is a weak unknown; a
-- weak 1 behind one sv_rtran is less than weak, and a weak 0 wins.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_strength_pkg.all;
use sv2vhdl.logic3d_types_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_weak is end entity;

architecture test of resolver6_weak is
    signal a, m, n, z : std_logic;
    signal h, q, y : std_logic;
    shared variable t : tally;
begin
    r1: entity sv2vhdl.sv_rtran port map (a => a, b => m);
    r2: entity sv2vhdl.sv_rtran port map (a => m, b => n);
    n <= 'L';
    r3: entity sv2vhdl.sv_rtran port map (a => h, b => q);
    q <= 'L';
    az: entity sv2vhdl.sv_alias port map (a => n, b => z);
    ay: entity sv2vhdl.sv_alias port map (a => q, b => y);

    process
    begin
        a <= '1'; h <= 'H';
        wait for 1 ns;
        t.check(m = 'H' and z = 'Z' and sv_vstr(to_logic3d(n), "resolver6_weak.n") = "WeX",
                "weak: a strong 1 behind two sv_rtran is a weak 1, against a weak 0 a weak unknown: m " & chr(m)
                & " z " & chr(z) & " " & sv_vstr(to_logic3d(n), "resolver6_weak.n"));
        t.check(y = 'L' and sv_vstr(to_logic3d(q), "resolver6_weak.q") = "We0",
                "weak: a weak 1 behind an sv_rtran loses against a weak 0: y " & chr(y) & " "
                & sv_vstr(to_logic3d(q), "resolver6_weak.q"));
        t.done("the strengths behind a resistive switch");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A switch that its own net turns off, which turns it on again: with its
-- control at 0 or at 1 there is no state at rest.  The control is neither:
-- it is unknown, the switch passes an unknown, and the net shows it -- with
-- a warning, and the run goes on.  When the cause is gone so is the
-- unknown.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_selfosc is end entity;

architecture test of resolver6_selfosc is
    signal a, b : std_logic;
    shared variable t : tally;
begin
    f: entity sv2vhdl.sv_tranif1 port map (a => a, b => b, ctrl => b);

    process
    begin
        a <= 'Z'; b <= 'H';
        wait for 1 ns;
        t.check(b = 'H', "selfosc: nothing to pass: " & chr(b));
        a <= '0';
        wait for 1 ns;
        t.check(a = '0' and b = 'X', "selfosc: a switch that turns itself off: its control is unknown: "
                & chr(a) & chr(b));
        a <= '1';
        wait for 1 ns;
        t.check(a = '1' and b = '1', "selfosc: ... a value that keeps it on: " & chr(a) & chr(b));
        a <= '0';
        wait for 1 ns;
        t.check(b = 'X', "selfosc: ... unknown again: " & chr(b));
        a <= 'Z';
        wait for 1 ns;
        t.check(b = 'H', "selfosc: ... and nothing to pass: the unknown is gone: " & chr(b));
        t.done("a switch that turns itself off");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- ... and one that has no state at rest even so: a resistive switch that
-- turns itself off passes a pull, which the wire with its weak driver
-- shows as an unknown -- and an unknown pull, which it does not show.  The
-- run ends.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_noend is end entity;

architecture test of resolver6_noend is
    signal a, b : std_logic;
begin
    f: entity sv2vhdl.sv_rtranif0 port map (a => a, b => b, ctrl => b);

    process
    begin
        a <= 'Z'; b <= 'L';
        wait for 1 ns;
        a <= '1';
        wait for 1 ns;
        report "FAILED the run went on past a switch that has no state at rest";
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Two gated switches, the second turned off by the very wire that the first
-- passes its value to: the control and what the switch hears change together,
-- as where the switches are processes, and the wire behind the second switch
-- never has the value.  (With the controls held while the values pass, the two
-- would turn each other off and on for ever.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_hw1_bench is
    generic (name : string := "resolver6_hw1"; first : boolean := false);
end entity;

architecture t of resolver6_hw1_bench is
    signal w0, w1, w2 : std_logic;
begin
    s0: entity sv2vhdl.sv_tranif0 port map (a => w1, b => w0, ctrl => w2);
    s1: entity sv2vhdl.sv_tranif0 port map (a => w1, b => w2, ctrl => w1);
    w0 <= 'L';
    w1 <= 'L';
    w2 <= 'L';

    process
        variable wrong : natural := 0;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "w0 " & std_logic'image(w0) & " w1 " & std_logic'image(w1) & " w2 " & std_logic'image(w2);
        end function;
    begin
        if not first then
            w0 <= '0';
            wait for 1 ns;
            say(w0 = '0' and w1 = '0' and w2 = '0', name & ": w0 driven 0: " & allv);
        end if;
        w0 <= '1';
        wait for 1 ns;
        say(w0 = '1' and w1 = '1' and w2 = 'L', name & ": w0 driven 1: s0 on, s1 off: " & allv);
        w0 <= '0';
        wait for 1 ns;
        say(w0 = '0' and w1 = '0' and w2 = '0', name & ": w0 driven 0 again: " & allv);
        w0 <= '1';
        wait for 1 ns;
        say(w0 = '1' and w1 = '1' and w2 = 'L', name & ": w0 driven 1 again: " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver6_hw1a is end entity;
architecture t of resolver6_hw1a is begin u: entity work.resolver6_hw1_bench generic map (name => "resolver6_hw1a"); end architecture;
entity resolver6_hw1b is end entity;
architecture t of resolver6_hw1b is begin u: entity work.resolver6_hw1_bench generic map (name => "resolver6_hw1b", first => true); end architecture;

------------------------------------------------------------------------
-- A lot whose switches control each other is written once in a cycle: each
-- wire that changes has one event, with the value that it had for its
-- 'last_value -- a rising edge is seen -- and a wire that stays has none.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver6_hg1 is end entity;

architecture t of resolver6_hg1 is
    signal w0, w1, w2, w3, w4, z : std_logic;
    signal armed : boolean := false;
    signal nz, n1, n3, nr0, nr2 : natural := 0;
begin
    s0: entity sv2vhdl.sv_tranif0 port map (a => w2, b => w0, ctrl => w4);
    s1: entity sv2vhdl.sv_tranif0 port map (a => w0, b => w1, ctrl => w2);
    s2: entity sv2vhdl.sv_tranif1 port map (a => w4, b => w3, ctrl => w2);
    w1 <= '0';
    w4 <= '0';

    zmon: process (z)
    begin
        if armed then
            nz <= nz + 1;
            report "SAY  resolver6_hg1: event on z (shorted to w1): " & std_logic'image(z) & ", the value before it "
                & std_logic'image(z'last_value);
        end if;
    end process;

    m1: process (w1)
    begin
        if armed then
            n1 <= n1 + 1;
            report "SAY  resolver6_hg1: event on w1: " & std_logic'image(w1) & ", the value before it "
                & std_logic'image(w1'last_value);
        end if;
    end process;

    m3: process (w3)
    begin
        if armed then
            n3 <= n3 + 1;
            report "SAY  resolver6_hg1: event on w3: " & std_logic'image(w3) & ", the value before it "
                & std_logic'image(w3'last_value);
        end if;
    end process;

    -- (a process that is clocked by w0, and one by w2: each goes from '0' to '1' in the cycle)
    re: process (w0, w2)
    begin
        if armed and rising_edge(w0) then nr0 <= nr0 + 1; end if;
        if armed and rising_edge(w2) then nr2 <= nr2 + 1; end if;
    end process;

    process
        variable wrong : natural := 0;
        variable did : boolean;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "w0 " & std_logic'image(w0) & " w1 " & std_logic'image(w1) & " w2 " & std_logic'image(w2)
                & " w3 " & std_logic'image(w3) & " w4 " & std_logic'image(w4) & " z " & std_logic'image(z);
        end function;
    begin
        -- (the first cycles of the random design: w0 and w2 come to the 0 of w1 through s1, which w2 = '0'
        -- then keeps on)
        w0 <= 'L'; w2 <= 'Z'; w3 <= 'H';
        did := sv_net_short(".resolver6_hg1.w1", ".resolver6_hg1.z");
        wait for 1 ns;
        report "SAY  resolver6_hg1: w0 at 'L': " & allv;
        w3 <= 'L';
        wait for 1 ns;
        w0 <= 'H'; w2 <= 'H';
        wait for 1 ns;
        say(w0 = '0' and w1 = '0' and w2 = '0' and w3 = 'L' and z = '0', "resolver6_hg1: s0 and s1 on, the 0 of w1 on w0 "
            & "and w2: " & allv);
        armed <= true;
        wait for 1 ns;
        w0 <= '1';
        wait for 1 ns;
        say(w0 = '1' and w1 = '0' and w2 = '1' and w3 = '0' and z = '0', "resolver6_hg1: w0 driven to 1: s1 off, s2 on: "
            & allv);
        say(n1 = 0 and nz = 0, "resolver6_hg1: w1 was '0' and is '0': " & natural'image(n1) & " event(s) on it, "
            & natural'image(nz) & " on the plain wire shorted to it");
        say(n3 = 1, "resolver6_hg1: w3 went from 'L' to '0': " & natural'image(n3) & " event(s) on it");
        say(nr0 = 1 and nr2 = 1, "resolver6_hg1: w0 and w2 went from '0' to '1': " & natural'image(nr0)
            & " rising edge(s) on w0, " & natural'image(nr2) & " on w2");
        if wrong = 0 then
            report "PASSED resolver6_hg1";
        else
            report "FAILED resolver6_hg1: " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A pass gate that the wire behind a plain switch turns off (or on): every
-- edge of the driver is one event on the two wires, with the value before it,
-- and the wire behind the gate has none.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver6_vd1_bench is
    generic (name : string := "resolver6_vd1"; how : natural := 0);
end entity;

architecture t of resolver6_vd1_bench is
    signal d, w, q, z : std_logic;
    signal armed : boolean := false;
    signal nz, nq, nd, nw, ed, ew : natural := 0;
    constant hi : std_logic := '1';
begin
    g0: if how /= 2 generate
        s0: entity sv2vhdl.sv_tran port map (a => d, b => w);
    end generate;
    g2: if how = 2 generate
        s0: entity sv2vhdl.sv_alias port map (a => d, b => w);
    end generate;
    ga: if how /= 1 generate
        s1: entity sv2vhdl.sv_tranif0 port map (a => w, b => q, ctrl => w);
        q <= '0';
    end generate;
    gb: if how = 1 generate
        s1: entity sv2vhdl.sv_tranif1 port map (a => w, b => q, ctrl => w);
        q <= '1';
    end generate;

    zmon: process (z)
    begin
        if armed then
            nz <= nz + 1;
            report "SAY  " & name & ": event on z (shorted to q): " & std_logic'image(z) & ", the value before it "
                & std_logic'image(z'last_value);
        end if;
    end process;

    qmon: process (q)
    begin
        if armed then
            nq <= nq + 1;
            report "SAY  " & name & ": event on q: " & std_logic'image(q) & ", the value before it "
                & std_logic'image(q'last_value);
        end if;
    end process;

    -- (processes clocked by d and by w)
    dmon: process (d)
    begin
        if armed then
            nd <= nd + 1;
            if (how /= 1 and rising_edge(d)) or (how = 1 and falling_edge(d)) then ed <= ed + 1; end if;
            report "SAY  " & name & ": event on d: " & std_logic'image(d) & ", the value before it "
                & std_logic'image(d'last_value);
        end if;
    end process;

    wmon: process (w)
    begin
        if armed then
            nw <= nw + 1;
            if (how /= 1 and rising_edge(w)) or (how = 1 and falling_edge(w)) then ew <= ew + 1; end if;
            report "SAY  " & name & ": event on w: " & std_logic'image(w) & ", the value before it "
                & std_logic'image(w'last_value);
        end if;
    end process;

    process
        variable wrong : natural := 0;
        variable did : boolean;
        variable v0, v1 : std_logic;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "d " & std_logic'image(d) & " w " & std_logic'image(w) & " q " & std_logic'image(q) & " z "
                & std_logic'image(z);
        end function;
    begin
        if how = 1 then
            v0 := '1'; v1 := '0';
        else
            v0 := '0'; v1 := '1';
        end if;
        d <= v0;
        did := sv_net_short("." & name & ".u.q", "." & name & ".u.z");
        wait for 1 ns;
        say(d = v0 and w = v0 and q = v0 and z = v0, name & ": the switch is on, all at one value: " & allv);
        armed <= true;
        wait for 1 ns;
        for k in 1 to 2 loop
            d <= v1;
            wait for 1 ns;
            say(d = v1 and w = v1 and q = v0 and z = v0, name & ": d driven the other way: the switch is off: "
                & allv);
            say(nq = 0 and nz = 0, name & ": q has the value that it had: " & natural'image(nq)
                & " event(s) on it, " & natural'image(nz) & " on the plain wire shorted to it");
            say(ed = k and ew = k, name & ": d and w changed, one edge each: " & natural'image(ed)
                & " edge(s) seen on d, " & natural'image(ew) & " on w (of " & natural'image(k) & ")");
            d <= v0;
            wait for 1 ns;
            say(d = v0 and w = v0 and q = v0 and z = v0, name & ": d back: on again: " & allv);
        end loop;
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver6_vd1a is end entity;
architecture t of resolver6_vd1a is begin u: entity work.resolver6_vd1_bench generic map (name => "resolver6_vd1a", how => 0); end architecture;
entity resolver6_vd1b is end entity;
architecture t of resolver6_vd1b is begin u: entity work.resolver6_vd1_bench generic map (name => "resolver6_vd1b", how => 1); end architecture;
entity resolver6_vd1c is end entity;
architecture t of resolver6_vd1c is begin u: entity work.resolver6_vd1_bench generic map (name => "resolver6_vd1c", how => 2); end architecture;

------------------------------------------------------------------------
-- A short across a plain switch is taken out, and nothing else changes:
-- no event, no warning.  (The lot is first solved with its switches as they
-- were.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver6_hy1 is end entity;

architecture t of resolver6_hy1 is
    signal w0, w1, w3, w5, z : std_logic;
    signal armed : boolean := false;
    signal nz, n3 : natural := 0;
begin
    s1: entity sv2vhdl.sv_tran port map (a => w0, b => w1);
    s0: entity sv2vhdl.sv_tranif0 port map (a => w0, b => w1, ctrl => w3);
    s3: entity sv2vhdl.sv_rtranif1 port map (a => w5, b => w3, ctrl => w1);

    zmon: process (z)
    begin
        if armed then
            nz <= nz + 1;
            report "SAY  resolver6_hy1: event on z (shorted to w1): " & std_logic'image(z) & ", the value before it "
                & std_logic'image(z'last_value);
        end if;
    end process;

    m3: process (w3)
    begin
        if armed then
            n3 <= n3 + 1;
            report "SAY  resolver6_hy1: event on w3: " & std_logic'image(w3) & ", the value before it "
                & std_logic'image(w3'last_value);
        end if;
    end process;

    process
        variable wrong : natural := 0;
        variable did : boolean;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "w0 " & std_logic'image(w0) & " w1 " & std_logic'image(w1) & " w3 " & std_logic'image(w3)
                & " w5 " & std_logic'image(w5) & " z " & std_logic'image(z);
        end function;
    begin
        w0 <= '1'; w5 <= '1';
        did := sv_net_short(".resolver6_hy1.w0", ".resolver6_hy1.w1");
        did := sv_net_short(".resolver6_hy1.w1", ".resolver6_hy1.z");
        wait for 1 ns;
        say(w1 = '1' and w3 = 'H' and z = '1', "resolver6_hy1: w0 and w1 shorted: " & allv);
        armed <= true;
        wait for 1 ns;
        did := sv_net_short(".resolver6_hy1.w0", ".resolver6_hy1.w1", false);
        wait for 1 ns;
        say(w1 = '1' and w3 = 'H' and z = '1', "resolver6_hy1: the short taken out (" & boolean'image(did) & "): " & allv);
        say(nz = 0 and n3 = 0, "resolver6_hy1: nothing changed at rest: " & natural'image(nz) & " event(s) on z, "
            & natural'image(n3) & " on w3");
        if wrong = 0 then
            report "PASSED resolver6_hy1";
        else
            report "FAILED resolver6_hy1: " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A ring behind a gated switch whose control becomes unknown while the lot is
-- looked at: the ring keeps nothing of what the switch passed while its control
-- was known (a lot with a ring is solved from nothing, with its switches as
-- they have come to be).
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_strength_pkg.all;

entity resolver6_ha1_bench is
    generic (name : string := "resolver6_ha1"; ring : boolean := true; how : natural := 0);
end entity;

architecture t of resolver6_ha1_bench is
    signal d, ra, rb, rc, k, e, u : std_logic;
    signal zero : std_logic := '0';
begin
    sd: entity sv2vhdl.sv_tranif1(behavioral) port map (a => d, b => ra, ctrl => k);
    r1: entity sv2vhdl.sv_tran port map (a => ra, b => rb);
    r2: entity sv2vhdl.sv_tran port map (a => rb, b => rc);
    gr: if ring generate
        r3: entity sv2vhdl.sv_tran port map (a => rc, b => ra);
    end generate;
    g0: if how = 0 generate
        su: entity sv2vhdl.sv_tranif1 port map (a => e, b => k, ctrl => u);
        j1: entity sv2vhdl.sv_tranif1 port map (a => u, b => d, ctrl => zero);
    end generate;

    process
        variable wrong : natural := 0;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "d " & std_logic'image(d) & " ra " & std_logic'image(ra) & " rb " & std_logic'image(rb)
                & " rc " & std_logic'image(rc) & " k " & std_logic'image(k) & " e " & std_logic'image(e)
                & " u " & std_logic'image(u);
        end function;
    begin
        d <= '1'; e <= '1'; u <= 'Z';
        if how = 0 then
            k <= 'H';
        else
            k <= 'X';
        end if;
        wait for 1 ns;
        say(k = 'X' and ra /= '1' and rb /= '1' and rc /= '1' and ra /= '0',
            name & ": the control of sd is unknown, sd passes a weak unknown, the ring has no driver: " & allv);
        d <= '0';
        wait for 1 ns;
        say(k = 'X' and ra /= '1' and rb /= '1' and rc /= '1' and ra /= '0',
            name & ": d at 0 (the behavioral switch makes nothing of a 0 with its control unknown): " & allv);
        d <= '1';
        wait for 1 ns;
        say(k = 'X' and ra /= '1' and rb /= '1' and rc /= '1' and ra /= '0',
            name & ": d at 1 again: " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver6_ha1a is end entity;
architecture t of resolver6_ha1a is begin u0: entity work.resolver6_ha1_bench generic map (name => "resolver6_ha1a"); end architecture;
entity resolver6_ha1b is end entity;
architecture t of resolver6_ha1b is begin u0: entity work.resolver6_ha1_bench generic map (name => "resolver6_ha1b", ring => false); end architecture;
entity resolver6_ha1c is end entity;
architecture t of resolver6_ha1c is begin u0: entity work.resolver6_ha1_bench generic map (name => "resolver6_ha1c", how => 1); end architecture;

------------------------------------------------------------------------
-- A ring behind a gated switch that a net of its own lot turns off while the
-- lot is looked at.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_ha2 is end entity;

architecture t of resolver6_ha2 is
    signal d, ra, rb, rc, k, e : std_logic;
    signal zero : std_logic := '0';
    signal one : std_logic := '1';
begin
    sd: entity sv2vhdl.sv_tranif1(behavioral) port map (a => d, b => ra, ctrl => k);
    r1: entity sv2vhdl.sv_tran port map (a => ra, b => rb);
    r2: entity sv2vhdl.sv_tran port map (a => rb, b => rc);
    r3: entity sv2vhdl.sv_tran port map (a => rc, b => ra);
    su: entity sv2vhdl.sv_tranif1 port map (a => e, b => k, ctrl => one);
    j1: entity sv2vhdl.sv_tranif1 port map (a => k, b => d, ctrl => zero);

    process
        variable wrong : natural := 0;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "d " & std_logic'image(d) & " ra " & std_logic'image(ra) & " rb " & std_logic'image(rb)
                & " rc " & std_logic'image(rc) & " k " & std_logic'image(k) & " e " & std_logic'image(e);
        end function;
    begin
        d <= '1'; e <= '0'; k <= 'H';
        wait for 1 ns;
        say(k = '0' and ra = 'H' and rb = 'H' and rc = 'H', "resolver6_ha2: k at the 0 of e, sd off, the ring at a weak 1: "
            & allv);
        e <= 'Z';
        wait for 1 ns;
        say(k = 'H' and ra = '1' and rb = '1' and rc = '1', "resolver6_ha2: e lets go: k 'H', sd on, the ring at 1: " & allv);
        e <= '0';
        wait for 1 ns;
        say(k = '0' and ra = 'H' and rb = 'H' and rc = 'H', "resolver6_ha2: e at 0 again: the ring at a weak 1: " & allv);
        if wrong = 0 then
            report "PASSED resolver6_ha2";
        else
            report "FAILED resolver6_ha2: " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A switch that holds itself on keeps doing so when a short across it is put
-- in and taken out again.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver6_hs1_bench is
    generic (name : string := "resolver6_hs1"; how : natural := 0; beh : boolean := false);
end entity;

architecture t of resolver6_hs1_bench is
    signal d, w, f : std_logic;
begin
    gs: if not beh generate
        s: entity sv2vhdl.sv_tranif1 port map (a => d, b => w, ctrl => w);
    end generate;
    gb: if beh generate
        s: entity sv2vhdl.sv_tranif1(behavioral) port map (a => d, b => w, ctrl => w);
    end generate;

    process
        variable wrong : natural := 0;
        variable did : boolean;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "d " & std_logic'image(d) & " w " & std_logic'image(w);
        end function;
        constant p : string := "." & name & ".u.";
    begin
        d <= '1'; w <= 'H';
        wait for 1 ns;
        say(w = '1', name & ": pulled up, on: " & allv);
        if how = 2 then
            w <= 'L';
        else
            w <= 'Z';
        end if;
        wait for 1 ns;
        say(w = '1', name & ": the pull let go: the switch holds itself on: " & allv);
        if how = 3 then
            did := sv_net_short(p & "w", p & "f");
        else
            did := sv_net_short(p & "d", p & "w");
        end if;
        wait for 1 ns;
        say(w = '1', name & ": a short put in (" & boolean'image(did) & "): " & allv);
        if how = 3 then
            did := sv_net_short(p & "w", p & "f", false);
        else
            did := sv_net_short(p & "d", p & "w", false);
        end if;
        wait for 1 ns;
        say(w = '1', name & ": the short taken out (" & boolean'image(did) & "): " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver6_hs1a is end entity;
architecture t of resolver6_hs1a is begin u: entity work.resolver6_hs1_bench generic map (name => "resolver6_hs1a", how => 0); end architecture;
entity resolver6_hs1b is end entity;
architecture t of resolver6_hs1b is begin u: entity work.resolver6_hs1_bench generic map (name => "resolver6_hs1b", how => 0, beh => true); end architecture;
entity resolver6_hs1c is end entity;
architecture t of resolver6_hs1c is begin u: entity work.resolver6_hs1_bench generic map (name => "resolver6_hs1c", how => 2); end architecture;
entity resolver6_hs1d is end entity;
architecture t of resolver6_hs1d is begin u: entity work.resolver6_hs1_bench generic map (name => "resolver6_hs1d", how => 3); end architecture;

------------------------------------------------------------------------
-- Two switches that hold each other on, and a short across one of them, or
-- beside them, put in and taken out.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver6_hc2_bench is
    generic (name : string := "resolver6_hc2"; how : natural := 0; beh : boolean := false);
end entity;

architecture t of resolver6_hc2_bench is
    signal a, x, b, y : std_logic;
begin
    gs: if not beh generate
        s1: entity sv2vhdl.sv_tranif1 port map (a => a, b => x, ctrl => y);
        s2: entity sv2vhdl.sv_tranif1 port map (a => b, b => y, ctrl => x);
    end generate;
    gb: if beh generate
        s1: entity sv2vhdl.sv_tranif1(behavioral) port map (a => a, b => x, ctrl => y);
        s2: entity sv2vhdl.sv_tranif1(behavioral) port map (a => b, b => y, ctrl => x);
    end generate;

    process
        variable wrong : natural := 0;
        variable did : boolean;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "a " & std_logic'image(a) & " x " & std_logic'image(x) & " b " & std_logic'image(b) & " y "
                & std_logic'image(y);
        end function;
        constant p : string := "." & name & ".u.";
    begin
        a <= '1'; b <= '1'; x <= 'H'; y <= 'H';
        wait for 1 ns;
        say(x = '1' and y = '1', name & ": pulled up, both on: " & allv);
        x <= 'Z'; y <= 'Z';
        wait for 1 ns;
        say(x = '1' and y = '1', name & ": the pulls let go: the two hold each other on: " & allv);
        if how = 2 then
            did := sv_net_short(p & "x", p & "y");
        else
            did := sv_net_short(p & "a", p & "x");
        end if;
        if how = 3 then
            x <= 'L';
        end if;
        wait for 1 ns;
        say(x = '1' and y = '1', name & ": a short across s1 (" & boolean'image(did) & "): " & allv);
        if how = 2 then
            did := sv_net_short(p & "x", p & "y", false);
        else
            did := sv_net_short(p & "a", p & "x", false);
        end if;
        wait for 1 ns;
        say(x = '1' and y = '1', name & ": the short taken out (" & boolean'image(did) & "): " & allv);
        b <= '1';
        wait for 1 ns;
        say(x = '1' and y = '1', name & ": 1 ns later: " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver6_hc2a is end entity;
architecture t of resolver6_hc2a is begin u: entity work.resolver6_hc2_bench generic map (name => "resolver6_hc2a", how => 0); end architecture;
entity resolver6_hc2b is end entity;
architecture t of resolver6_hc2b is begin u: entity work.resolver6_hc2_bench generic map (name => "resolver6_hc2b", how => 0, beh => true); end architecture;
entity resolver6_hc2c is end entity;
architecture t of resolver6_hc2c is begin u: entity work.resolver6_hc2_bench generic map (name => "resolver6_hc2c", how => 2); end architecture;
entity resolver6_hc2d is end entity;
architecture t of resolver6_hc2d is begin u: entity work.resolver6_hc2_bench generic map (name => "resolver6_hc2d", how => 3); end architecture;

------------------------------------------------------------------------
-- Two switches that hold each other on stay on when what turned them on is
-- gone -- alone, with a ring or a row of plain switches in their lot, with
-- shorts beside them.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver6_hc1_bench is
    generic (name : string := "resolver6_hc1"; how : natural := 0);
end entity;

architecture t of resolver6_hc1_bench is
    signal a, x, b, y, m, n, f, g, h : std_logic;
    signal r0, r1, r2 : std_logic;
begin
    s1: entity sv2vhdl.sv_tranif1 port map (a => a, b => x, ctrl => y);
    s2: entity sv2vhdl.sv_tranif1 port map (a => b, b => y, ctrl => x);

    g1: if how = 1 or how = 4 generate
        t1: entity sv2vhdl.sv_tran port map (a => a, b => m);
        t2: entity sv2vhdl.sv_tran port map (a => m, b => n);
        g1r: if how = 1 generate
            t3: entity sv2vhdl.sv_tran port map (a => n, b => a);
        end generate;
    end generate;

    g2: if how = 2 generate
        -- another lot: r0 - r1 - r2 - r0, and a switch from r0 to g that x controls
        t1: entity sv2vhdl.sv_tran port map (a => r0, b => r1);
        t2: entity sv2vhdl.sv_tran port map (a => r1, b => r2);
        t3: entity sv2vhdl.sv_tran port map (a => r2, b => r0);
        t4: entity sv2vhdl.sv_tranif1 port map (a => r0, b => g, ctrl => x);
        r0 <= '0';
    end generate;

    g3: if how = 3 generate
        t1: entity sv2vhdl.sv_tran port map (a => g, b => h);
        g <= '0';
    end generate;

    process
        variable wrong : natural := 0;
        variable did : boolean;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "a " & std_logic'image(a) & " x " & std_logic'image(x) & " b " & std_logic'image(b) & " y "
                & std_logic'image(y) & " m " & std_logic'image(m) & " n " & std_logic'image(n)
                & " g " & std_logic'image(g) & " f " & std_logic'image(f);
        end function;
    begin
        a <= '1'; b <= '1'; x <= 'H'; y <= 'H';
        wait for 1 ns;
        say(x = '1' and y = '1', name & ": pulled up, both on: " & allv);
        x <= 'Z'; y <= 'Z';
        wait for 1 ns;
        say(x = '1' and y = '1', name & ": the pulls let go: the two hold each other on: " & allv);
        -- something beside them changes
        case how is
            when 1 | 4 =>
                m <= 'H';
            when 2 =>
                r1 <= 'L';
            when 3 =>
                did := sv_net_short(".resolver6_hc1d.u.h", ".resolver6_hc1d.u.f");
                report "SAY  " & name & ": a short between h and f: " & boolean'image(did);
            when 5 =>
                did := sv_net_short(".resolver6_hc1f.u.x", ".resolver6_hc1f.u.f");
                report "SAY  " & name & ": a short between x and f: " & boolean'image(did);
            when others =>
                b <= '1';
        end case;
        wait for 1 ns;
        say(x = '1' and y = '1', name & ": after a change beside them: " & allv);
        case how is
            when 1 | 4 =>
                m <= 'Z';
            when 2 =>
                r1 <= 'Z';
            when 3 =>
                did := sv_net_short(".resolver6_hc1d.u.h", ".resolver6_hc1d.u.f", false);
            when 5 =>
                did := sv_net_short(".resolver6_hc1f.u.x", ".resolver6_hc1f.u.f", false);
                report "SAY  " & name & ": the short between x and f out: " & boolean'image(did);
            when others =>
                null;
        end case;
        wait for 1 ns;
        say(x = '1' and y = '1', name & ": and after another: " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver6_hc1a is end entity;
architecture t of resolver6_hc1a is begin u: entity work.resolver6_hc1_bench generic map (name => "resolver6_hc1a", how => 0); end architecture;
entity resolver6_hc1b is end entity;
architecture t of resolver6_hc1b is begin u: entity work.resolver6_hc1_bench generic map (name => "resolver6_hc1b", how => 1); end architecture;
entity resolver6_hc1c is end entity;
architecture t of resolver6_hc1c is begin u: entity work.resolver6_hc1_bench generic map (name => "resolver6_hc1c", how => 2); end architecture;
entity resolver6_hc1d is end entity;
architecture t of resolver6_hc1d is begin u: entity work.resolver6_hc1_bench generic map (name => "resolver6_hc1d", how => 3); end architecture;
entity resolver6_hc1e is end entity;
architecture t of resolver6_hc1e is begin u: entity work.resolver6_hc1_bench generic map (name => "resolver6_hc1e", how => 4); end architecture;
entity resolver6_hc1f is end entity;
architecture t of resolver6_hc1f is begin u: entity work.resolver6_hc1_bench generic map (name => "resolver6_hc1f", how => 5); end architecture;

------------------------------------------------------------------------
-- Four switches that control each other between driven wires: every wire is at
-- what the drivers say from the first cycle, and when the drivers come later --
-- an unknown is not left over from the cycle in which two of the switches were
-- on together.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_hb1_bench is
    generic (name : string := "resolver6_hb1"; how : natural := 0; beh : boolean := false);
end entity;

architecture t of resolver6_hb1_bench is
    signal a, x, b, y, p, q, z : std_logic;
    signal tick : bit := '0';
begin
    gs: if not beh generate
        s1: entity sv2vhdl.sv_tranif1 port map (a => a, b => x, ctrl => y);
        s2: entity sv2vhdl.sv_tranif1 port map (a => b, b => y, ctrl => x);
        s3: entity sv2vhdl.sv_tranif1 port map (a => p, b => x, ctrl => z);
        s4: entity sv2vhdl.sv_tranif1 port map (a => q, b => z, ctrl => y);
    end generate;
    gb: if beh generate
        s1: entity sv2vhdl.sv_tranif1(behavioral) port map (a => a, b => x, ctrl => y);
        s2: entity sv2vhdl.sv_tranif1(behavioral) port map (a => b, b => y, ctrl => x);
        s3: entity sv2vhdl.sv_tranif1(behavioral) port map (a => p, b => x, ctrl => z);
        s4: entity sv2vhdl.sv_tranif1(behavioral) port map (a => q, b => z, ctrl => y);
    end generate;

    process
        variable wrong : natural := 0;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "a " & std_logic'image(a) & " x " & std_logic'image(x) & " b " & std_logic'image(b) & " y "
                & std_logic'image(y) & " p " & std_logic'image(p) & " q " & std_logic'image(q) & " z "
                & std_logic'image(z);
        end function;
    begin
        case how is
            when 0 =>
                a <= '0'; x <= 'H'; b <= '1'; y <= 'H'; p <= '1'; q <= '0'; z <= 'H';
            when 1 =>
                a <= 'Z'; x <= 'Z'; b <= 'Z'; y <= 'Z'; p <= 'Z'; q <= 'Z'; z <= 'Z';
                wait for 1 ns;
                report "SAY  " & name & ": nothing driven: " & allv;
                a <= '0'; x <= 'H'; b <= '1'; y <= 'H'; p <= '1'; q <= '0'; z <= 'H';
            when 2 =>
                a <= '0'; x <= 'H'; b <= '1'; y <= 'H'; p <= 'Z'; q <= '0'; z <= 'H';
                tick <= not tick;
                wait on tick;
                p <= '1';
            when others =>
                a <= 'Z'; x <= 'Z'; b <= 'Z'; y <= 'H'; p <= 'Z'; q <= '0'; z <= 'H';
                tick <= not tick;
                wait on tick;
                a <= '0'; x <= 'H'; b <= '1'; p <= '1';
        end case;
        wait for 1 ns;
        say(a = '0' and x = '0' and b = '1' and y = 'H' and p = '1' and q = '0' and z = '0',
            name & ": every driver constant, one state at rest with known controls: " & allv);
        -- (a change that changes nothing at rest: p to 0 and back)
        p <= '0';
        wait for 1 ns;
        say(x = '0' and y = 'H' and z = '0', name & ": p at 0: " & allv);
        p <= '1';
        wait for 1 ns;
        say(x = '0' and y = 'H' and z = '0', name & ": p at 1 again: " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver6_hb1a is end entity;
architecture t of resolver6_hb1a is begin u: entity work.resolver6_hb1_bench generic map (name => "resolver6_hb1a", how => 0); end architecture;
entity resolver6_hb1b is end entity;
architecture t of resolver6_hb1b is begin u: entity work.resolver6_hb1_bench generic map (name => "resolver6_hb1b", how => 1); end architecture;
entity resolver6_hb1c is end entity;
architecture t of resolver6_hb1c is begin u: entity work.resolver6_hb1_bench generic map (name => "resolver6_hb1c", how => 2); end architecture;
entity resolver6_hb1d is end entity;
architecture t of resolver6_hb1d is begin u: entity work.resolver6_hb1_bench generic map (name => "resolver6_hb1d", how => 3); end architecture;
entity resolver6_hb1e is end entity;
architecture t of resolver6_hb1e is begin u: entity work.resolver6_hb1_bench generic map (name => "resolver6_hb1e", how => 0, beh => true); end architecture;

------------------------------------------------------------------------
-- A control that was known in the cycle before and has no value at the start
-- of this one; two lots that control each other, one of them a ring whose
-- driver lets go; a switch three modules down whose control is a port of mode
-- inout of each of them.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_hk1 is end entity;

architecture t of resolver6_hk1 is
    signal a, x, b, y : std_logic;
begin
    s1: entity sv2vhdl.sv_tranif1 port map (a => a, b => x, ctrl => y);
    s2: entity sv2vhdl.sv_tranif1 port map (a => b, b => y, ctrl => x);

    process
        variable wrong : natural := 0;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "a " & std_logic'image(a) & " x " & std_logic'image(x) & " b " & std_logic'image(b) & " y "
                & std_logic'image(y);
        end function;
    begin
        a <= '1'; b <= '1'; x <= '0'; y <= '0';
        wait for 1 ns;
        say(x = '0' and y = '0', "resolver6_hk1: both controls driven 0: " & allv);
        x <= 'Z'; y <= 'H';
        wait for 1 ns;
        say(x = '1' and y = '1', "resolver6_hk1: x let go, y pulled up: both on: " & allv);
        if wrong = 0 then
            report "PASSED resolver6_hk1";
        else
            report "FAILED resolver6_hk1: " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_hm1_bench is
    generic (name : string := "resolver6_hm1"; ring_first : boolean := true);
end entity;

architecture t of resolver6_hm1_bench is
    signal r0, r1, r2, q, u, v : std_logic;
begin
    ga: if ring_first generate
        t1: entity sv2vhdl.sv_tran port map (a => r0, b => r1);
        t2: entity sv2vhdl.sv_tran port map (a => r1, b => r2);
        t3: entity sv2vhdl.sv_tran port map (a => r2, b => r0);
        g1: entity sv2vhdl.sv_tranif1 port map (a => r0, b => q, ctrl => v);
        g2: entity sv2vhdl.sv_tranif1 port map (a => u, b => v, ctrl => r1);
    end generate;
    gb: if not ring_first generate
        g2: entity sv2vhdl.sv_tranif1 port map (a => u, b => v, ctrl => r1);
        g1: entity sv2vhdl.sv_tranif1 port map (a => r0, b => q, ctrl => v);
        t3: entity sv2vhdl.sv_tran port map (a => r2, b => r0);
        t2: entity sv2vhdl.sv_tran port map (a => r1, b => r2);
        t1: entity sv2vhdl.sv_tran port map (a => r0, b => r1);
    end generate;

    process
        variable wrong : natural := 0;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "r0 " & std_logic'image(r0) & " r1 " & std_logic'image(r1) & " r2 " & std_logic'image(r2)
                & " q " & std_logic'image(q) & " u " & std_logic'image(u) & " v " & std_logic'image(v);
        end function;
    begin
        u <= '1'; r0 <= '1';
        wait for 1 ns;
        say(r0 = '1' and r1 = '1' and r2 = '1' and v = '1' and q = '1', name & ": the ring driven 1: " & allv);
        r0 <= 'Z';
        wait for 1 ns;
        say(r0 /= '1' and r1 /= '1' and r2 /= '1', name & ": the ring's driver let go: nothing goes round: "
            & allv);
        r0 <= '0';
        wait for 1 ns;
        -- (g2 is off, v has no driver: 'Z'; with its control at 'Z' g1 passes an unknown of the 0 of r0 to q)
        say(r0 = '0' and r1 = '0' and r2 = '0' and v = 'Z' and q = 'X', name & ": the ring driven 0: " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver6_hm1a is end entity;
architecture t of resolver6_hm1a is begin u0: entity work.resolver6_hm1_bench generic map (name => "resolver6_hm1a", ring_first => true); end architecture;
entity resolver6_hm1b is end entity;
architecture t of resolver6_hm1b is begin u0: entity work.resolver6_hm1_bench generic map (name => "resolver6_hm1b", ring_first => false); end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver6_e3_m1 is
    port (a, b : inout std_logic; en : inout std_logic);
end entity;

architecture s of resolver6_e3_m1 is
begin
    g: entity sv2vhdl.sv_tranif1 port map (a => a, b => b, ctrl => en);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver6_e3_m2 is
    port (a, b : inout std_logic; en : inout std_logic);
end entity;

architecture s of resolver6_e3_m2 is
begin
    u: entity work.resolver6_e3_m1 port map (a => a, b => b, en => en);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver6_e3_m3 is
    port (a, b : inout std_logic; en : inout std_logic);
end entity;

architecture s of resolver6_e3_m3 is
begin
    u: entity work.resolver6_e3_m2 port map (a => a, b => b, en => en);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver6_e3 is end entity;

architecture t of resolver6_e3 is
    signal a, b, z, sel : std_logic;
    signal armed : boolean := false;
    signal nz, nb : natural := 0;
begin
    g: entity work.resolver6_e3_m3 port map (a => a, b => b, en => sel);
    b <= 'H';

    zmon: process (z)
    begin
        if armed then
            nz <= nz + 1;
            report "SAY  resolver6_e3: event on z: " & std_logic'image(z) & ", the value before it "
                & std_logic'image(z'last_value);
        end if;
    end process;

    bmon: process (b) begin if armed then nb <= nb + 1; end if; end process;

    process
        variable wrong : natural := 0;
        variable did : boolean;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
    begin
        a <= 'Z'; sel <= '1';
        did := sv_net_short(".resolver6_e3.b", ".resolver6_e3.z");
        wait for 1 ns;
        say(b = 'H' and z = 'H', "resolver6_e3: on, nothing but the weak 1: " & std_logic'image(b) & std_logic'image(z));
        armed <= true;
        wait for 1 ns;
        sel <= '0'; a <= '0';
        wait for 1 ns;
        say(b = 'H' and z = 'H' and a = '0', "resolver6_e3: off as the driver takes over: " & std_logic'image(a)
            & std_logic'image(b) & std_logic'image(z));
        say(nz = 0 and nb = 0, "resolver6_e3: " & natural'image(nb) & " event(s) on the wire behind the switch, "
            & natural'image(nz) & " on the plain wire shorted to it");
        sel <= '1'; a <= 'Z';
        wait for 1 ns;
        say(b = 'H' and z = 'H' and nz = 0 and nb = 0, "resolver6_e3: on as the driver lets go: " & std_logic'image(b)
            & std_logic'image(z) & ", " & natural'image(nz) & " event(s)");
        if wrong = 0 then
            report "PASSED resolver6_e3";
        else
            report "FAILED resolver6_e3: " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A plain control becomes a wire of its switch's own lot with a short, holds
-- the switch on, and is taken off again; the events on the wire behind the
-- switch are counted.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver6_hl1 is end entity;

architecture t of resolver6_hl1 is
    signal a, b, c : std_logic;
    signal nb : natural := 0;
begin
    s: entity sv2vhdl.sv_tranif1 port map (a => a, b => b, ctrl => c);
    b <= 'L';

    bmon: process (b)
    begin
        nb <= nb + 1;
        report "SAY  resolver6_hl1: event on b: " & std_logic'image(b) & ", the value before it "
            & std_logic'image(b'last_value);
    end process;

    process
        variable wrong : natural := 0;
        variable did : boolean;
        variable n0 : natural;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "a " & std_logic'image(a) & " b " & std_logic'image(b) & " c " & std_logic'image(c) & "; "
                & natural'image(nb - n0) & " event(s) on b";
        end function;
    begin
        c <= '1'; a <= '1';
        wait for 1 ns;
        say(b = '1' and c = '1', "resolver6_hl1: on: " & allv);
        n0 := nb;
        did := sv_net_short(".resolver6_hl1.c", ".resolver6_hl1.b");
        wait for 1 ns;
        say(did and b = '1' and c = '1' and nb = n0, "resolver6_hl1: c shorted to b: " & allv);
        n0 := nb;
        c <= 'Z';
        wait for 1 ns;
        say(b = '1' and c = '1' and nb = n0, "resolver6_hl1: c's driver lets go, the net holds itself on: " & allv);
        n0 := nb;
        a <= '0';
        wait for 1 ns;
        say(b = 'L' and c = 'L' and nb = n0 + 1, "resolver6_hl1: a to 0: off, the weak 0 of b: " & allv);
        n0 := nb;
        a <= '1';
        wait for 1 ns;
        say(b = 'L' and c = 'L' and nb = n0, "resolver6_hl1: a to 1: stays off: " & allv);
        n0 := nb;
        c <= '1';
        wait for 1 ns;
        say(b = '1' and c = '1' and nb = n0 + 1, "resolver6_hl1: c driven 1: on: " & allv);
        n0 := nb;
        did := sv_net_short(".resolver6_hl1.c", ".resolver6_hl1.b", false);
        c <= '0';
        wait for 1 ns;
        say(did and b = 'L' and c = '0' and nb = n0 + 1, "resolver6_hl1: the short out as c goes to 0: " & allv);
        n0 := nb;
        c <= '1';
        wait for 1 ns;
        say(b = '1' and c = '1' and nb = n0 + 1, "resolver6_hl1: c to 1: on: " & allv);
        if wrong = 0 then
            report "PASSED resolver6_hl1";
        else
            report "FAILED resolver6_hl1: " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A control that is a net of its switch's own lot, forced and released; and
-- the same with a plain control.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver6_hf1_bench is
    generic (name : string := "resolver6_hf1"; live : boolean := true);
end entity;

architecture t of resolver6_hf1_bench is
    signal d, w, k, z : std_logic;
    signal zero : std_logic := '0';
    signal nz : natural := 0;
begin
    s1: entity sv2vhdl.sv_tranif1 port map (a => d, b => w, ctrl => k);
    gj: if live generate
        j: entity sv2vhdl.sv_tranif1 port map (a => k, b => w, ctrl => zero);
    end generate;

    zmon: process (z)
    begin
        nz <= nz + 1;
        report "SAY  " & name & ": event on z at " & time'image(now) & ": " & std_logic'image(z)
            & ", the value before it " & std_logic'image(z'last_value);
    end process;

    process
        variable wrong : natural := 0;
        variable did : boolean;
        variable n0 : natural;
        procedure say (ok : boolean; what : string) is
        begin
            if ok then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
        impure function allv return string is
        begin
            return "d " & std_logic'image(d) & " w " & std_logic'image(w) & " k " & std_logic'image(k) & " z "
                & std_logic'image(z) & "; " & natural'image(nz - n0) & " event(s) on z";
        end function;
    begin
        d <= '1'; w <= 'L'; k <= 'H';
        did := sv_net_short("." & name & ".u.w", "." & name & ".u.z");
        wait for 1 ns;
        say(w = '1' and z = '1', name & ": on: " & allv);
        n0 := nz;
        k <= force '0';
        wait for 1 ns;
        say(w = 'L' and z = 'L' and k = '0' and nz - n0 = 1, name & ": the control forced to 0: " & allv);
        n0 := nz;
        k <= release;
        wait for 1 ns;
        say(w = '1' and z = '1' and k = 'H' and nz - n0 = 1, name & ": released: " & allv);
        n0 := nz;
        k <= force 'X';
        wait for 1 ns;
        say(w = 'X' and z = 'X' and nz - n0 = 1, name & ": forced to X: " & allv);
        n0 := nz;
        k <= release;
        wait for 1 ns;
        say(w = '1' and z = '1' and k = 'H' and nz - n0 = 1, name & ": released: " & allv);
        n0 := nz;
        k <= force '0';
        d <= '0';
        wait for 1 ns;
        say(w = 'L' and z = 'L' and nz - n0 = 1, name & ": forced to 0 as d goes to 0: " & allv);
        n0 := nz;
        k <= release;
        d <= '1';
        wait for 1 ns;
        say(w = '1' and z = '1' and nz - n0 = 1, name & ": released as d goes to 1: " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver6_hf1a is end entity;
architecture t of resolver6_hf1a is begin u: entity work.resolver6_hf1_bench generic map (name => "resolver6_hf1a", live => true); end architecture;
entity resolver6_hf1b is end entity;
architecture t of resolver6_hf1b is begin u: entity work.resolver6_hf1_bench generic map (name => "resolver6_hf1b", live => false); end architecture;

------------------------------------------------------------------------
-- Two switches whose controls chase each other where each follows its net
-- at once (as where the switches are processes, which never come to rest
-- here): with the controls held while the switches pass, the lot comes to
-- the state at rest that it has -- the first switch on, the second off --
-- and there is no warning.  With the data at 1 there is no such state, and
-- the two wires are unknown.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_chase is end entity;

architecture test of resolver6_chase is
    signal v0, v1, v2 : std_logic;
    shared variable t : tally;
begin
    c0: entity sv2vhdl.sv_tranif0 port map (a => v2, b => v1, ctrl => v0);
    c1: entity sv2vhdl.sv_tranif1 port map (a => v1, b => v0, ctrl => v1);
    v0 <= 'L';
    v1 <= 'H';

    process
    begin
        v2 <= '0';
        wait for 1 ns;
        t.check(v0 = 'L' and v1 = '0' and v2 = '0',
                "chase: the first switch on, the second off: " & chr(v0) & chr(v1) & chr(v2));
        v2 <= '1';
        wait for 1 ns;
        t.check(v0 = 'X' and v1 = 'X' and v2 = '1',
                "chase: no state at rest with the controls known: " & chr(v0) & chr(v1) & chr(v2));
        v2 <= '0';
        wait for 1 ns;
        t.check(v0 = 'L' and v1 = '0' and v2 = '0',
                "chase: ... and back: " & chr(v0) & chr(v1) & chr(v2));
        t.done("controls that chase each other");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A ring of three wires with a gated switch of the behavioral kind in it
-- that is off (it makes a weak value of what it hears, and a weak 0 of
-- nothing): the ring has the same values whichever way round its wires are
-- declared and its switches written.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_order is end entity;

architecture test of resolver6_order is
    signal a0, a1, a2 : std_logic;
    signal b2, b1, b0 : std_logic;
    signal c1 : std_logic := '0';
    signal c4 : std_logic := '0';
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_tran port map (a => a2, b => a0);
    s1: entity sv2vhdl.sv_tranif0 port map (a => a0, b => a1, ctrl => c1);
    s2: entity sv2vhdl.sv_rtranif1(behavioral) port map (a => a1, b => a2, ctrl => c4);

    r2: entity sv2vhdl.sv_rtranif1(behavioral) port map (a => b1, b => b2, ctrl => c4);
    r1: entity sv2vhdl.sv_tranif0 port map (a => b0, b => b1, ctrl => c1);
    r0: entity sv2vhdl.sv_tran port map (a => b2, b => b0);

    process
        procedure step (v, e : std_logic; what : string) is
        begin
            a1 <= v;
            b1 <= v;
            wait for 1 ns;
            t.check(a0 = e and a1 = e and a2 = e and b0 = e and b1 = e and b2 = e,
                    "order: " & what & ": " & chr(a0) & chr(a1) & chr(a2) & " " & chr(b0) & chr(b1) & chr(b2));
        end procedure;
    begin
        step('H', 'H', "the ring pulled up");
        step('Z', 'L', "let go (the switch that is off makes a weak 0 of nothing)");
        step('1', '1', "driven 1");
        step('0', '0', "driven 0");
        step('L', 'L', "pulled down");
        t.done("a ring with a behavioral switch that is off, written either way round");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A lot that comes to rest neither with its controls at 0 or 1 nor with
-- the unknown ones passing what they make of that (a wire with a weak
-- driver of its own shows an unknown for one thing and its own value for
-- another, round and round): the controls that go round are taken for
-- unknown, with a warning, and the run goes on.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_unk3 is end entity;

architecture test of resolver6_unk3 is
    signal w0, w1, w2, w3, w4, c0 : std_logic;
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_tranif1 port map (a => w2, b => w0, ctrl => w1);
    s1: entity sv2vhdl.sv_tranif1 port map (a => w0, b => w1, ctrl => w3);
    s2: entity sv2vhdl.sv_tranif0 port map (a => w0, b => w1, ctrl => c0);
    s3: entity sv2vhdl.sv_rtranif0 port map (a => w0, b => w2, ctrl => w4);
    s4: entity sv2vhdl.sv_rtran port map (a => w4, b => w3);
    s5: entity sv2vhdl.sv_tranif0 port map (a => w4, b => w3, ctrl => w0);
    w0 <= 'L';
    w1 <= 'L';
    w2 <= 'H';
    w3 <= 'H';

    process
    begin
        w0 <= '0'; w1 <= 'Z'; w2 <= '1'; w3 <= '0'; w4 <= '0'; c0 <= 'L';
        wait for 1 ns;
        t.check(w0 = '0' and w1 = '0' and w2 = '1' and w3 = '0' and w4 = '0',
                "unk3: driven: " & chr(w0) & chr(w1) & chr(w2) & chr(w3) & chr(w4));
        c0 <= 'H'; w0 <= 'Z';
        wait for 1 ns;
        t.check(w0 = 'X' and w1 = 'X' and w2 = '1' and w3 = 'X' and w4 = 'X',
                "unk3: a driver let go: no state at rest with the controls known: "
                & chr(w0) & chr(w1) & chr(w2) & chr(w3) & chr(w4));
        w2 <= '0';
        wait for 1 ns;
        t.check(w0 = 'L' and w1 = 'L' and w2 = '0' and w3 = '0' and w4 = '0',
                "unk3: ... and one again: " & chr(w0) & chr(w1) & chr(w2) & chr(w3) & chr(w4));
        t.done("controls that go round are unknown");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A row of four hundred pass gates, each turned on by the wire before it,
-- with a ring of three wires at its far end -- so the lot has a ring -- and,
-- in the same lot, a switch that turns itself off and on.  A change at the
-- head is at the far end in the same cycle; the switch that turns itself
-- off is unknown, with one warning, whatever is beside it in its lot; and
-- the ring is solved from nothing a few times in a cycle, not once for each
-- gate.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_big is end entity;

architecture test of resolver6_big is
    constant NG : natural := 400;
    signal p : std_logic_vector(0 to NG);
    signal r0, r1, r2 : std_logic;
    signal od, ok : std_logic;
    signal zero : std_logic := '0';
    shared variable t : tally;
begin
    g: for i in 1 to NG generate
        s: entity sv2vhdl.sv_tranif1 port map (a => p(i - 1), b => p(i), ctrl => p(i - 1));
        p(i) <= 'L';
    end generate;
    t0: entity sv2vhdl.sv_tran port map (a => p(NG), b => r0);
    t1: entity sv2vhdl.sv_tran port map (a => r0, b => r1);
    t2: entity sv2vhdl.sv_tran port map (a => r1, b => r2);
    t3: entity sv2vhdl.sv_tran port map (a => r2, b => r0);
    so: entity sv2vhdl.sv_tranif1 port map (a => od, b => ok, ctrl => ok);
    sj: entity sv2vhdl.sv_tranif1 port map (a => ok, b => p(0), ctrl => zero);
    od <= '0';
    ok <= 'H';

    process
    begin
        for k in 1 to 4 loop
            if k mod 2 = 1 then
                p(0) <= '1';
            else
                p(0) <= '0';
            end if;
            wait for 1 ns;
            if k mod 2 = 1 then
                t.check(p(NG) = '1' and p(NG / 2) = '1' and r1 = '1' and ok = 'X',
                        "big: step " & integer'image(k) & ", every gate on: " & chr(p(NG / 2)) & chr(p(NG))
                        & chr(r1) & ", the switch that turns itself off " & chr(ok));
            else
                t.check(p(NG) = 'L' and p(NG / 2) = 'L' and r1 = 'L' and ok = 'X',
                        "big: step " & integer'image(k) & ", every gate off: " & chr(p(NG / 2)) & chr(p(NG))
                        & chr(r1) & ", the switch that turns itself off " & chr(ok));
            end if;
        end loop;
        t.done("a row of switches with a ring and a switch that turns itself off");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A ring of switches of both kinds between three wires -- gated switches of
-- the behavioral kind, on and off, beside switches of the strength kind.
-- Solved in rounds it goes round for ever (the behavioral kind has two
-- strengths for the eight of the other); with its nets looked at one after
-- the other it comes to rest.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_mixed is end entity;

architecture test of resolver6_mixed is
    signal w0, w1, w2, c0 : std_logic;
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_tranif0(behavioral) port map (a => w2, b => w1, ctrl => c0);
    s1: entity sv2vhdl.sv_rtran(strength) port map (a => w0, b => w2);
    s2: entity sv2vhdl.sv_tranif0(behavioral) port map (a => w1, b => w2, ctrl => c0);
    s3: entity sv2vhdl.sv_tranif1(behavioral) port map (a => w1, b => w2, ctrl => c0);
    s4: entity sv2vhdl.sv_tran(strength) port map (a => w2, b => w0);
    s5: entity sv2vhdl.sv_tranif1(behavioral) port map (a => w0, b => w1, ctrl => c0);
    s6: entity sv2vhdl.sv_rtranif0(behavioral) port map (a => w0, b => w1, ctrl => c0);
    s7: entity sv2vhdl.sv_tranif0(behavioral) port map (a => w0, b => w2, ctrl => c0);
    s8: entity sv2vhdl.sv_rtranif0(behavioral) port map (a => w0, b => w1, ctrl => c0);
    w0 <= 'L';
    w1 <= 'H';
    w2 <= 'L';

    process
    begin
        w0 <= 'H'; w1 <= 'H'; w2 <= 'Z'; c0 <= '1';
        wait for 1 ns;
        t.check(w0 = 'W' and w1 = 'W' and w2 = 'L', "mixed: the control at 1: " & chr(w0) & chr(w1) & chr(w2));
        w0 <= 'L'; w1 <= 'H'; w2 <= 'Z'; c0 <= 'H';
        wait for 1 ns;
        t.check(w0 = 'L' and w1 = 'W' and w2 = 'L', "mixed: other drivers: " & chr(w0) & chr(w1) & chr(w2));
        c0 <= '0';
        wait for 1 ns;
        t.check(w0 = 'L' and w1 = 'W' and w2 = 'L', "mixed: the control at 0: " & chr(w0) & chr(w1) & chr(w2));
        t.done("a ring of switches of both kinds");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A lot of six switches, three of them with controls of the lot's own,
-- and shorts that come and go, a delta cycle apart.  In each round of the
-- lot every switch goes by what the round before left: a net that is
-- looked at later in a round does not have what an earlier one of the
-- same round passed.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_sync is end entity;

architecture test of resolver6_sync is
    signal w0, w1, w2, w3, w4, w5, p0, c0, c1 : std_logic;
    signal sub : integer := -1;
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_tranif1 port map (a => w2, b => w1, ctrl => w0);
    s1: entity sv2vhdl.sv_tranif0 port map (a => w1, b => w0, ctrl => w2);
    s2: entity sv2vhdl.sv_rtranif0 port map (a => w0, b => w2, ctrl => w5);
    s3: entity sv2vhdl.sv_tranif1 port map (a => w4, b => w3, ctrl => c1);
    s4: entity sv2vhdl.sv_tranif0 port map (a => w3, b => w5, ctrl => c1);
    s5: entity sv2vhdl.sv_rtranif0 port map (a => w5, b => w4, ctrl => w4);
    a0: entity sv2vhdl.sv_alias port map (a => w5, b => w4);
    w1 <= 'H';
    w5 <= '0';

    process
        variable ok : boolean;
        impure function allv return string is
        begin
            return chr(w0) & chr(w1) & chr(w2) & chr(w3) & chr(w4) & chr(w5) & chr(p0);
        end function;
    begin
        w0 <= 'Z'; w1 <= '1'; w2 <= '1'; w3 <= 'W'; w5 <= 'L'; p0 <= 'L'; c0 <= '1'; c1 <= 'W';
        sub <= 0; wait on sub;
        wait for 1 ns;
        t.check(allv = "H11X00L", "sync: the first step: " & allv);
        w1 <= 'X'; w3 <= 'H';
        ok := sv_net_short(".resolver6_sync.w4", ".resolver6_sync.w5", false);
        sub <= 1; wait on sub;
        c0 <= '-';
        ok := sv_net_short(".resolver6_sync.p0", ".resolver6_sync.w0", true);
        ok := sv_net_short(".resolver6_sync.p0", ".resolver6_sync.w0", false);
        sub <= 2; wait on sub;
        w2 <= 'Z'; w3 <= 'W'; p0 <= 'H';
        sub <= 3; wait on sub;
        wait for 1 ns;
        t.check(allv = "XXXXX0H", "sync: the second: " & allv);
        w1 <= 'H'; w2 <= 'W'; w0 <= '1';
        ok := sv_net_short(".resolver6_sync.p0", ".resolver6_sync.w0", true);
        sub <= 4; wait on sub;
        c1 <= '0';
        sub <= 5; wait on sub;
        p0 <= 'H'; c1 <= '1'; w5 <= '0'; w1 <= '1';
        ok := sv_net_short(".resolver6_sync.p0", ".resolver6_sync.w0", false);
        sub <= 6; wait on sub;
        wait for 1 ns;
        t.check(allv = "111WL0H", "sync: the third: " & allv);
        t.done("a round is made of the round before");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Five switches, four of them with controls of the lot's own.  The first
-- time that the lot is looked at in the third step it comes to rest only
-- with three controls taken for unknown; looked at once more -- the
-- switches with unknown controls say nothing first -- it comes to rest
-- with every control known, and that is what it is written with: no
-- unknown, no warning.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver6_pkg.all;

entity resolver6_again is end entity;

architecture test of resolver6_again is
    signal w0, w1, w2, w3, w4, w5, w6, w7 : std_logic;
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_tranif1 port map (a => w2, b => w3, ctrl => w4);
    s1: entity sv2vhdl.sv_tranif0 port map (a => w3, b => w0, ctrl => w3);
    s2: entity sv2vhdl.sv_tranif1 port map (a => w2, b => w1, ctrl => w6);
    s3: entity sv2vhdl.sv_tranif0 port map (a => w5, b => w6, ctrl => w7);
    s4: entity sv2vhdl.sv_tranif0 port map (a => w6, b => w4, ctrl => w2);
    w1 <= '0';
    w4 <= 'L';
    w5 <= 'H';
    w6 <= 'L';

    process
        impure function allv return string is
        begin
            return chr(w0) & chr(w1) & chr(w2) & chr(w3) & chr(w4) & chr(w5) & chr(w6) & chr(w7);
        end function;
    begin
        w1 <= '1'; w3 <= 'H'; w4 <= 'H'; w5 <= '1'; w7 <= '0';
        wait for 1 ns;
        t.check(allv = "XXXXX110", "again: drivers against each other: " & allv);
        w7 <= 'L';
        wait for 1 ns;
        t.check(allv = "XXXXX11L", "again: ... still: " & allv);
        w4 <= '1'; w1 <= 'Z'; w5 <= 'L';
        wait for 1 ns;
        t.check(allv = "Z0HH1WLL", "again: every control known: " & allv);
        t.done("a lot is written with what looking at it again leaves");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Eleven switches in a ring with eight controls of the lot's own, and
-- shorts that come and go (a random design).  In its sixth sub-step the
-- rounds go round, the controls that are taken for unknown do not show an
-- unknown, and the lot comes to rest when the controls are held once more
-- with none taken for unknown: every wire known, no warning.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver6_pkg.all;

entity resolver6_lastheld is end entity;

architecture test of resolver6_lastheld is
    signal w0, w1, w2, w3, w4, w5, w6, w7, w8, w9, w10, c0 : std_logic;
    signal sub : integer := -1;
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_rtranif1(strength) port map (a => w3, b => w0, ctrl => w0);
    s1: entity sv2vhdl.sv_tranif0(strength) port map (a => w0, b => w2, ctrl => w9);
    s2: entity sv2vhdl.sv_rtranif0(strength) port map (a => w2, b => w5, ctrl => w5);
    s3: entity sv2vhdl.sv_tranif1(strength) port map (a => w5, b => w4, ctrl => w6);
    s4: entity sv2vhdl.sv_tranif0(strength) port map (a => w4, b => w1, ctrl => w10);
    s5: entity sv2vhdl.sv_rtranif0(strength) port map (a => w1, b => w3, ctrl => c0);
    s6: entity sv2vhdl.sv_tranif1(strength) port map (a => w9, b => w10, ctrl => c0);
    s7: entity sv2vhdl.sv_rtranif1(strength) port map (a => w10, b => w8, ctrl => w3);
    s8: entity sv2vhdl.sv_tranif0(strength) port map (a => w8, b => w6, ctrl => w2);
    s9: entity sv2vhdl.sv_rtranif1(strength) port map (a => w6, b => w7, ctrl => w1);
    s10: entity sv2vhdl.sv_tranif1(strength) port map (a => w7, b => w9, ctrl => w10);
    a0: entity sv2vhdl.sv_alias port map (a => w6, b => w8);
    w4 <= 'H';
    w7 <= 'L';

    process
        variable ok : boolean;
    begin
        w0 <= 'Z';
        w1 <= 'W';
        w2 <= '0';
        w3 <= '1';
        w4 <= '0';
        w5 <= 'H';
        w6 <= 'L';
        w7 <= 'X';
        w8 <= 'Z';
        w9 <= 'X';
        w10 <= 'Z';
        c0 <= '0';
        sub <= 0; wait on sub;
        wait for 1 ns;
        w9 <= 'X';
        w10 <= 'L';
        w3 <= '0';
        c0 <= '1';
        w1 <= '1';
        ok := sv_net_short(".resolver6_lastheld.w6", ".resolver6_lastheld.w8", false);
        sub <= 1; wait on sub;
        ok := sv_net_short(".resolver6_lastheld.w1", ".resolver6_lastheld.w3", true);
        w3 <= '1';
        ok := sv_net_short(".resolver6_lastheld.w4", ".resolver6_lastheld.w1", true);
        ok := sv_net_short(".resolver6_lastheld.w1", ".resolver6_lastheld.w4", false);
        c0 <= '1';
        sub <= 2; wait on sub;
        w1 <= 'L';
        w8 <= '0';
        ok := sv_net_short(".resolver6_lastheld.w5", ".resolver6_lastheld.w0", true);
        w0 <= 'X';
        ok := sv_net_short(".resolver6_lastheld.w1", ".resolver6_lastheld.w3", false);
        w5 <= '0';
        sub <= 3; wait on sub;
        wait for 1 ns;
        ok := sv_net_short(".resolver6_lastheld.w4", ".resolver6_lastheld.w5", false);
        w1 <= 'Z';
        w6 <= '1';
        ok := sv_net_short(".resolver6_lastheld.w0", ".resolver6_lastheld.w5", false);
        ok := sv_net_short(".resolver6_lastheld.w4", ".resolver6_lastheld.w5", true);
        w9 <= 'L';
        w2 <= '1';
        w8 <= 'Z';
        sub <= 4; wait on sub;
        wait for 1 ns;
        w6 <= '0';
        w2 <= 'Z';
        w9 <= 'H';
        sub <= 5; wait on sub;
        w6 <= 'L';
        w2 <= 'Z';
        ok := sv_net_short(".resolver6_lastheld.w0", ".resolver6_lastheld.w2", false);
        ok := sv_net_short(".resolver6_lastheld.w2", ".resolver6_lastheld.w0", true);
        w4 <= '0';
        w10 <= '0';
        w9 <= 'Z';
        w7 <= '1';
        ok := sv_net_short(".resolver6_lastheld.w3", ".resolver6_lastheld.w0", true);
        w0 <= 'Z';
        sub <= 6; wait on sub;
        wait for 1 ns;
        t.check(chr(w0) & chr(w1) & chr(w2) & chr(w3) & chr(w4) & chr(w5) & chr(w6) & chr(w7) & chr(w8) & chr(w9) & chr(w10) & chr(c0) = "101100L1L001",
                "lastheld: " & chr(w0) & chr(w1) & chr(w2) & chr(w3) & chr(w4) & chr(w5) & chr(w6) & chr(w7) & chr(w8) & chr(w9) & chr(w10) & chr(c0));
        t.done("lastheld");
        wait;
    end process;
end architecture;
EOF

nvc --std=2040 -a test.vhd

# A top with the plugin: it has to say PASSED once, and nothing may be
# wrong, warned of, declined or left to a process
run() {
  nvc --std=2040 -e resolver6_$1
  nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver6_$1 \
    >$1.txt 2>&1 || { cat $1.txt; exit 1; }
  grep "kernel solver\|kernel declined\|PASSED\|FAILED\|WRONG\|Warning\|in a ring" $1.txt
  [ $(grep -c "PASSED" $1.txt) = 1 ]
  if grep -q "FAILED\|WRONG\|Warning: \|kernel declined" $1.txt; then
    exit 1
  fi
}

run row
grep -q "kernel solver passes values through 12 switch(es), 0 left to their processes" row.txt

# Each kind of switch: the solver's values at rest are those of the
# library's own processes
run kinds
grep -q "kernel solver passes values through 20 switch(es), 0 left to their processes" kinds.txt
NVC_STITCH_PROC_SWITCHES=1 nvc --std=2040 -r --stop-time=200ns \
  --load=$plugin resolver6_kinds >kinds_proc.txt 2>&1 || { cat kinds_proc.txt; exit 1; }
grep -q "kernel solver passes values through 0 switch(es), 20 left to their processes" kinds_proc.txt
grep -q "PASSED each kind of switch" kinds_proc.txt
sed -n 's/^.*: REST /REST /p' kinds.txt >kinds.rest
sed -n 's/^.*: REST /REST /p' kinds_proc.txt >kinds_proc.rest
[ $(grep -c . kinds.rest) = 63 ]
diff kinds.rest kinds_proc.rest

run str
grep -q "kernel solver passes values through 5 switch(es), 0 left to their processes" str.txt

# Rings.  (The plugin says that there are rings: a note where all their
# switches are the solver's)
nvc --std=2040 -e resolver6_ring
nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver6_ring \
  >ring.txt 2>&1 || { cat ring.txt; exit 1; }
grep "kernel solver\|PASSED\|FAILED\|WRONG\|Warning\|in a ring" ring.txt
grep -q "PASSED rings of switches" ring.txt
grep -q "switches join nets in a ring, 3 time(s): " ring.txt
if grep -q "FAILED\|WRONG\|Warning: \|kernel declined" ring.txt; then
  exit 1
fi

run ctl
run hand

run deep
if grep -q "calculated twice" deep.txt; then exit 1; fi

# A long row, and a ring of 300 (of which the plugin says so)
nvc --std=2040 -e resolver6_long
nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver6_long \
  >long.txt 2>&1 || { cat long.txt; exit 1; }
grep "kernel solver\|PASSED\|FAILED\|WRONG\|Warning\|in a ring" long.txt
grep -q "PASSED a row of 3000 switches and a ring of 300" long.txt
grep -q "kernel solver passes values through 3300 switch(es), 0 left to their processes" long.txt
if grep -q "FAILED\|WRONG\|kernel declined" long.txt; then exit 1; fi

# A short that changes in the cycle of a change; controls of every kind;
# switches that control each other; a row of lots; a lot looked at with the
# values of one cycle; a switch across a short; strengths
run inshort
run late
grep -q "kernel solver passes values through 6 switch(es), 0 left to their processes" late.txt
run cross
run chain
run after
run mix
run across
run weak

# A control that was known and gets an unknown through its own switch: it is
# unknown, and nothing has to be taken for unknown for that (the solver's
# trace says when a control is)
run known
NVC_STITCH_DEBUG=2 nvc --std=2040 -r --stop-time=200ns --load=$plugin \
  resolver6_known >known_trace.txt 2>&1 || { tail -20 known_trace.txt; exit 1; }
if grep -q "would not settle" known_trace.txt; then exit 1; fi

# Switches that control each other: the control and what the switch hears
# change together; the lot is written once; shorts across switches that
# hold themselves; rings; controls of other kinds; controls that chase each
# other; a ring written either way round
for t in hw1a hw1b hb1a hb1b hg1 vd1a vd1b hy1 hs1a hs1c hc2a hl1 \
         ha1a ha2 hc1b hm1a hk1 e3 hf1a hf1b chase order mixed sync again \
         lastheld; do
  run $t
done

# The rounds of the lot of resolver6_chase go round, and the controls are
# held: the solver's trace says so
NVC_STITCH_DEBUG=2 nvc --std=2040 -r --stop-time=200ns --load=$plugin \
  resolver6_chase >chase_trace.txt 2>&1 || { tail -20 chase_trace.txt; exit 1; }
grep -q "the rounds go round: with the controls held" chase_trace.txt
if grep -q "would not settle" chase_trace.txt; then exit 1; fi

# Controls that go round are unknown: nvc says so, once for each wire
nvc --std=2040 -e resolver6_unk3
nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver6_unk3 \
  >unk3.txt 2>&1 || { cat unk3.txt; exit 1; }
grep "kernel solver\|PASSED\|FAILED\|WRONG\|Warning\|Fatal" unk3.txt
grep -q "PASSED controls that go round are unknown" unk3.txt
[ $(grep -c "Warning: .*the switches that .*resolver6_unk3.w[0134] controls do not settle with it at 0 or 1: it is taken for unknown" unk3.txt) = 4 ]
if grep -q "FAILED\|WRONG\|Fatal\|kernel declined" unk3.txt; then exit 1; fi

# Four hundred switches that control each other, a ring and a switch that
# turns itself off in one lot: the run goes on, with one warning; and the
# ring is solved from nothing a few times in a cycle, not once for each
# switch
nvc --std=2040 -e resolver6_big
nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver6_big \
  >big.txt 2>&1 || { tail -20 big.txt; exit 1; }
grep "kernel solver\|PASSED\|FAILED\|WRONG\|Warning\|Fatal" big.txt
grep -q "PASSED a row of switches with a ring" big.txt
[ $(grep -c "Warning: .*the switches that .*resolver6_big.ok controls do not settle with it at 0 or 1: it is taken for unknown" big.txt) = 1 ]
[ $(grep -c "Warning: " big.txt) = 1 ]
if grep -q "FAILED\|WRONG\|Fatal\|kernel declined" big.txt; then exit 1; fi
NVC_STITCH_DEBUG=2 nvc --std=2040 -r --stop-time=200ns --load=$plugin \
  resolver6_big 2>&1 | grep -c "controls of its own: from nothing" >big_count.txt
cat big_count.txt
[ $(cat big_count.txt) -le 24 ]

# A ring beside other lots: solved from nothing once for each step (and
# once as the simulation starts), not once for each of the other lots that
# the kernel comes to
run beside
NVC_STITCH_DEBUG=2 nvc --std=2040 -r --stop-time=200ns --load=$plugin \
  resolver6_beside >beside_trace.txt 2>&1 || { tail -20 beside_trace.txt; exit 1; }
grep -c "with a ring: from nothing" beside_trace.txt
[ $(grep -c "with a ring: from nothing" beside_trace.txt) -le 12 ]

# A switch that turns itself off: its control is unknown, and nvc says so
# once
nvc --std=2040 -e resolver6_selfosc
nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver6_selfosc \
  >osc.txt 2>&1 || { cat osc.txt; exit 1; }
grep "kernel solver\|PASSED\|FAILED\|WRONG\|Warning\|Fatal" osc.txt
grep -q "PASSED a switch that turns itself off" osc.txt
[ $(grep -c "Warning: .*the switches that .*resolver6_selfosc.b controls do not settle with it at 0 or 1: it is taken for unknown" osc.txt) = 1 ]
if grep -q "FAILED\|WRONG\|Fatal\|kernel declined" osc.txt; then exit 1; fi

# ... and one that has no state at rest: the run ends, and nvc says on
# which net
nvc --std=2040 -e resolver6_noend
if nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver6_noend \
  >noend.txt 2>&1; then
  cat noend.txt
  exit 1
fi
grep "Fatal\|FAILED" noend.txt
if grep -q FAILED noend.txt; then exit 1; fi
grep -q "times in one simulation cycle: .* no value to settle at" noend.txt
