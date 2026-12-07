set -xe

pwd
which nvc

# Regression for the sv2vhdl resolver plugin and the kernel's net solver:
# rings in lots of switches that control each other.
#
# A ring in a lot with controls of its own is solved from nothing where
# the lot is at rest and something that was said on the ring is said no
# more: resolver7_hq3*, hq1*: an unknown, or the value that its driver had,
# does not go round a ring and hold a control of the ring where it was;
# resolver7_hq2*: nor does it hold a gate open for data that comes as the
# driver lets go; resolver7_hq4*: nor a switch that turns itself off.
# resolver7_ringout: what is behind a switch out of the ring follows.
# resolver7_ringctl: ... in the rounds of the same cycle, where it is the
# control of a gate.  resolver7_ringwait: the nets that waited for the
# rounds when a ring was solved wait still.
# resolver7_ringgate: a gate in a ring goes by its control of this cycle.
# resolver7_ringhop: while the switches of a ring turn each other over, a
# value crosses them a round a switch.  resolver7_ringself: a switch in a
# ring that held its own wire on by that wire's driver is shut in the cycle
# in which the driver lets go, whatever its other end is driven to then.
# resolver7_ringweak: ... and one whose control only goes from a strong 0
# to a weak one stays on.  resolver7_ringleak: a switch of the behavioral
# kind that the drivers of the cycle turn goes on making its weak value.
# resolver7_rings: a chain of rings costs a few looks from nothing a ring.
# resolver7_ringunk: a random design in which a control in a ring with
# switches of the behavioral kind comes to be known: the run goes on.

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

package resolver7_pkg is
    type tally is protected
        procedure check (ok : boolean; what : string);
        procedure done (name : string);
    end protected;

    function chr (v : std_logic) return character;
end package;

package body resolver7_pkg is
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
-- A ring of three wires with a pass gate beside one of its switches that a
-- wire of the ring turns on.  One cycle of an unknown on the ring -- a second
-- driver against the first, or a driven 'X' -- and then the first driver
-- alone: every wire of the ring is at what that driver says.  (The unknown
-- does not hold itself up through the control from one cycle to the next;
-- with a row for the ring likewise; and with the gate going to a driven wire
-- outside the ring.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver7_hq3_bench is
    generic (name : string := "resolver7_hq3"; how : natural := 0);
end entity;

architecture t of resolver7_hq3_bench is
    signal w0, w1, w2, f, q : std_logic;
begin
    s0: entity sv2vhdl.sv_tran port map (a => w0, b => w1);
    s1: entity sv2vhdl.sv_tran port map (a => w1, b => w2);
    g2: if how /= 1 generate
        s2: entity sv2vhdl.sv_tran port map (a => w2, b => w0);
    end generate;
    gq: if how = 2 generate
        g: entity sv2vhdl.sv_tranif1 port map (a => w0, b => w1, ctrl => q);
        q <= w2;
    end generate;
    gf: if how = 4 generate
        g: entity sv2vhdl.sv_tranif1 port map (a => w2, b => f, ctrl => w1);
        f <= '1';
    end generate;
    gg: if how /= 2 and how /= 4 generate
        g: entity sv2vhdl.sv_tranif1 port map (a => w0, b => w1, ctrl => w2);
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
            return "w0 " & std_logic'image(w0) & " w1 " & std_logic'image(w1) & " w2 " & std_logic'image(w2);
        end function;
    begin
        w0 <= '1'; w1 <= 'Z';
        wait for 1 ns;
        say(w0 = '1' and w1 = '1' and w2 = '1', name & ": w0 driven 1: " & allv);
        if how = 3 then
            w1 <= 'X';
        else
            w1 <= '0';
        end if;
        wait for 1 ns;
        say(w0 = 'X' and w1 = 'X' and w2 = 'X', name & ": w1 driven against it for 1 ns: " & allv);
        w1 <= 'Z';
        wait for 1 ns;
        say(w0 = '1' and w1 = '1' and w2 = '1', name & ": w1's driver gone again: every wire at the 1 of w0: " & allv);
        w0 <= '0';
        wait for 1 ns;
        say(w0 = '0' and w1 = '0' and w2 = '0', name & ": w0 driven 0: " & allv);
        w0 <= '1';
        wait for 1 ns;
        say(w0 = '1' and w1 = '1' and w2 = '1', name & ": w0 driven 1: " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver7_hq3a is end entity;
architecture t of resolver7_hq3a is begin u: entity work.resolver7_hq3_bench generic map (name => "resolver7_hq3a", how => 0); end architecture;
entity resolver7_hq3b is end entity;
architecture t of resolver7_hq3b is begin u: entity work.resolver7_hq3_bench generic map (name => "resolver7_hq3b", how => 1); end architecture;
entity resolver7_hq3d is end entity;
architecture t of resolver7_hq3d is begin u: entity work.resolver7_hq3_bench generic map (name => "resolver7_hq3d", how => 3); end architecture;
entity resolver7_hq3e is end entity;
architecture t of resolver7_hq3e is begin u: entity work.resolver7_hq3_bench generic map (name => "resolver7_hq3e", how => 4); end architecture;

------------------------------------------------------------------------
-- A pass gate that a wire of a ring turns on: between the ring and a driven
-- wire, between two rings.  The ring's driver goes from 1 to 0 and back, and
-- nothing is ever driven unknown: the ring is at what its driver says in the
-- same cycle, and what is behind the gate at its own.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver7_hq1_bench is
    generic (name : string := "resolver7_hq1"; how : natural := 0);
end entity;

architecture t of resolver7_hq1_bench is
    signal a0, b0, c0, a1, b1, c1, q : std_logic;
    signal ne : natural := 0;
begin
    t1: entity sv2vhdl.sv_tran port map (a => a0, b => b0);
    t2: entity sv2vhdl.sv_tran port map (a => b0, b => c0);
    g3: if how /= 2 generate
        t3: entity sv2vhdl.sv_tran port map (a => c0, b => a0);
    end generate;
    gq: if how = 3 generate
        g: entity sv2vhdl.sv_tranif1 port map (a => c0, b => a1, ctrl => q);
    end generate;
    gb: if how /= 3 generate
        g: entity sv2vhdl.sv_tranif1 port map (a => c0, b => a1, ctrl => b0);
    end generate;
    gr: if how /= 5 and how /= 6 generate
        u1: entity sv2vhdl.sv_tran port map (a => a1, b => b1);
        u2: entity sv2vhdl.sv_tran port map (a => b1, b => c1);
        g4: if how /= 1 generate
            u3: entity sv2vhdl.sv_tran port map (a => c1, b => a1);
        end generate;
    end generate;
    gf: if how = 5 generate
        u1: entity sv2vhdl.sv_tran port map (a => a1, b => a0);
    end generate;
    a1 <= 'L';
    gg: if how = 6 generate
        a1 <= '1';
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
            return "a0 " & std_logic'image(a0) & " b0 " & std_logic'image(b0) & " c0 " & std_logic'image(c0)
                & " a1 " & std_logic'image(a1) & " b1 " & std_logic'image(b1) & " c1 " & std_logic'image(c1);
        end function;
        procedure step (v : std_logic) is
        begin
            a0 <= v; q <= v;
            wait for 1 ns;
            if how = 5 then
                -- (a1 is on the first ring's net through u1: everything is at what a0 is driven to)
                say(a0 = v and b0 = v and c0 = v and a1 = v, name & ": a0 driven " & std_logic'image(v) & ": " & allv);
            elsif how = 6 then
                say(a0 = v and b0 = v and c0 = v and a1 = '1', name & ": a0 driven " & std_logic'image(v)
                    & ": the ring at that, a1 at its own 1: " & allv);
            elsif v = '1' then
                say(a0 = '1' and b0 = '1' and c0 = '1' and a1 = '1' and (b1 = '1' or how = 5) and (c1 = '1' or how = 5),
                    name & ": a0 driven 1: the gate is on, everything at 1: " & allv);
            else
                say(a0 = '0' and b0 = '0' and c0 = '0' and a1 = 'L' and (b1 = 'L' or how = 5) and (c1 = 'L' or how = 5),
                    name & ": a0 driven 0: the first ring at 0, the gate is off, the rest at its weak 0: " & allv);
            end if;
        end procedure;
    begin
        if how = 4 then
            step('0'); step('1'); step('0'); step('1');
        else
            step('1'); step('0'); step('1'); step('0');
        end if;
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver7_hq1a is end entity;
architecture t of resolver7_hq1a is begin u: entity work.resolver7_hq1_bench generic map (name => "resolver7_hq1a", how => 0); end architecture;
entity resolver7_hq1b is end entity;
architecture t of resolver7_hq1b is begin u: entity work.resolver7_hq1_bench generic map (name => "resolver7_hq1b", how => 1); end architecture;
entity resolver7_hq1c is end entity;
architecture t of resolver7_hq1c is begin u: entity work.resolver7_hq1_bench generic map (name => "resolver7_hq1c", how => 2); end architecture;
entity resolver7_hq1d is end entity;
architecture t of resolver7_hq1d is begin u: entity work.resolver7_hq1_bench generic map (name => "resolver7_hq1d", how => 3); end architecture;
entity resolver7_hq1e is end entity;
architecture t of resolver7_hq1e is begin u: entity work.resolver7_hq1_bench generic map (name => "resolver7_hq1e", how => 4); end architecture;
entity resolver7_hq1f is end entity;
architecture t of resolver7_hq1f is begin u: entity work.resolver7_hq1_bench generic map (name => "resolver7_hq1f", how => 5); end architecture;
entity resolver7_hq1g is end entity;
architecture t of resolver7_hq1g is begin u: entity work.resolver7_hq1_bench generic map (name => "resolver7_hq1g", how => 6); end architecture;

------------------------------------------------------------------------
-- A ring whose driver lets go in the very cycle in which the data of a pass
-- gate comes that the driven wire of the ring holds on.  The ring falls to
-- its own weak 0 at once -- nothing goes round it after its driver let go --
-- so the gate is shut as its data comes, and the latch behind it stays off.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver7_hq2_bench is
    generic (name : string := "resolver7_hq2"; how : natural := 0);
end entity;

architecture t of resolver7_hq2_bench is
    signal r0, r1, r2, x, q, p, zero : std_logic;
    signal nq : natural := 0;
    signal tick : bit := '0';
begin
    t1: entity sv2vhdl.sv_tran port map (a => r0, b => r1);
    t2: entity sv2vhdl.sv_tran port map (a => r1, b => r2);
    g3: if how /= 1 and how /= 6 generate
        t3: entity sv2vhdl.sv_tran port map (a => r2, b => r0);
    end generate;
    gc2: if how /= 5 and how /= 6 generate
        ga: entity sv2vhdl.sv_tranif1 port map (a => x, b => q, ctrl => r2);
    end generate;
    gc0: if how = 5 or how = 6 generate
        ga: entity sv2vhdl.sv_tranif1 port map (a => x, b => q, ctrl => r0);
    end generate;
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    gj: if how /= 4 generate
        sj: entity sv2vhdl.sv_tranif1 port map (a => p, b => r0, ctrl => zero);
    end generate;
    r1 <= 'L';
    q <= 'L';
    p <= '1';
    zero <= '0';

    process (q)
    begin
        if now > 0 ns then
            report "SAY  " & name & ": event on q: " & std_logic'image(q) & ", the value before it "
                & std_logic'image(q'last_value);
            nq <= nq + 1;
        end if;
    end process;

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
                & " x " & std_logic'image(x) & " q " & std_logic'image(q);
        end function;
    begin
        r0 <= '1'; x <= 'Z';
        wait for 1 ns;
        say(r2 = '1' and q = 'L', name & ": the ring driven 1: the gate is on, the latch is off: " & allv);
        if how = 3 then
            r0 <= '0';
        else
            r0 <= 'Z';
        end if;
        if how = 2 then
            tick <= not tick; wait on tick;
        end if;
        x <= '1';
        wait for 1 ns;
        say((r2 = 'L' or r2 = '0') and (r0 = 'L' or r0 = '0') and q = 'L' and x = '1',
            name & ": the ring's driver let go and x driven 1 in one cycle: the gate is off, q stays 'L': " & allv);
        say(nq = 0, name & ": q stays at 'L': " & natural'image(nq) & " event(s) on it");
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver7_hq2c is end entity;
architecture t of resolver7_hq2c is begin u: entity work.resolver7_hq2_bench generic map (name => "resolver7_hq2c", how => 2); end architecture;
entity resolver7_hq2d is end entity;
architecture t of resolver7_hq2d is begin u: entity work.resolver7_hq2_bench generic map (name => "resolver7_hq2d", how => 3); end architecture;
entity resolver7_hq2e is end entity;
architecture t of resolver7_hq2e is begin u: entity work.resolver7_hq2_bench generic map (name => "resolver7_hq2e", how => 5); end architecture;
entity resolver7_hq2f is end entity;
architecture t of resolver7_hq2f is begin u: entity work.resolver7_hq2_bench generic map (name => "resolver7_hq2f", how => 6); end architecture;

------------------------------------------------------------------------
-- A switch that turns itself off and on, with its own wire on a ring of plain
-- switches (or the ring a row, or on its far side): its control is unknown,
-- with one warning, and the run goes on -- what the switch passed does not
-- hold its wire where it was by going round the ring.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver7_hq4_bench is
    generic (name : string := "resolver7_hq4"; how : natural := 0);
end entity;

architecture t of resolver7_hq4_bench is
    signal od, ok, m, n, x : std_logic;
begin
    g0: if how /= 2 generate
        so: entity sv2vhdl.sv_tranif1 port map (a => od, b => ok, ctrl => ok);
        od <= '0';
        ok <= 'H';
    end generate;
    g2: if how = 2 generate
        so: entity sv2vhdl.sv_tranif0 port map (a => od, b => ok, ctrl => ok);
        od <= '1';
        ok <= 'L';
    end generate;
    gr: if how /= 3 generate
        t1: entity sv2vhdl.sv_tran port map (a => ok, b => m);
        t2: entity sv2vhdl.sv_tran port map (a => m, b => n);
        g3: if how /= 1 generate
            t3: entity sv2vhdl.sv_tran port map (a => n, b => ok);
        end generate;
    end generate;
    gd: if how = 3 generate
        t1: entity sv2vhdl.sv_tran port map (a => od, b => m);
        t2: entity sv2vhdl.sv_tran port map (a => m, b => n);
        t3: entity sv2vhdl.sv_tran port map (a => n, b => od);
    end generate;

    process
        variable wrong : natural := 0;
        procedure say (ok_p : boolean; what : string) is
        begin
            if ok_p then
                report "SAY  ok  " & what;
            else
                report "SAY  WRONG  " & what;
                wrong := wrong + 1;
            end if;
        end procedure;
    begin
        x <= '0';
        wait for 1 ns;
        say(ok = 'X', name & ": the switch that turns itself off: its control unknown: od " & std_logic'image(od)
            & " ok " & std_logic'image(ok) & " m " & std_logic'image(m) & " n " & std_logic'image(n));
        x <= '1';
        wait for 1 ns;
        say(ok = 'X', name & ": 1 ns later: ok " & std_logic'image(ok));
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver7_hq4a is end entity;
architecture t of resolver7_hq4a is begin u: entity work.resolver7_hq4_bench generic map (name => "resolver7_hq4a", how => 0); end architecture;
entity resolver7_hq4b is end entity;
architecture t of resolver7_hq4b is begin u: entity work.resolver7_hq4_bench generic map (name => "resolver7_hq4b", how => 1); end architecture;
entity resolver7_hq4c is end entity;
architecture t of resolver7_hq4c is begin u: entity work.resolver7_hq4_bench generic map (name => "resolver7_hq4c", how => 2); end architecture;
entity resolver7_hq4d is end entity;
architecture t of resolver7_hq4d is begin u: entity work.resolver7_hq4_bench generic map (name => "resolver7_hq4d", how => 3); end architecture;

------------------------------------------------------------------------
-- A ring in a lot with a control of its own, and a plain switch from the
-- ring to a wire outside it: the wire outside follows the ring in the same
-- cycle, with one event for each change -- also where the ring's driver
-- lets go and the ring falls to its own pull.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver7_pkg.all;

entity resolver7_ringout is end entity;

architecture test of resolver7_ringout is
    signal a, b, c, o, p, q, zero : std_logic;
    signal no : natural := 0;
    shared variable t : tally;
begin
    ra: entity sv2vhdl.sv_tran port map (a => a, b => b);
    rb: entity sv2vhdl.sv_tran port map (a => b, b => c);
    rc: entity sv2vhdl.sv_tran port map (a => c, b => a);
    ot: entity sv2vhdl.sv_tran port map (a => c, b => o);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sj: entity sv2vhdl.sv_tranif1 port map (a => p, b => o, ctrl => zero);
    b <= 'L';
    p <= '1';
    q <= 'L';
    zero <= '0';

    process (o)
    begin
        if now > 0 ns then
            no <= no + 1;
        end if;
    end process;

    process
        impure function allv return string is
        begin
            return chr(a) & chr(b) & chr(c) & chr(o) & " " & natural'image(no);
        end function;
    begin
        a <= '1';
        wait for 1 ns;
        t.check(allv = "1111 0", "ringout: driven 1: " & allv);
        a <= '0';
        wait for 1 ns;
        t.check(allv = "0000 1", "ringout: driven 0: " & allv);
        a <= 'Z';
        wait for 1 ns;
        t.check(allv = "LLLL 2", "ringout: let go: " & allv);
        a <= '1';
        wait for 1 ns;
        t.check(allv = "1111 3", "ringout: driven 1 again: " & allv);
        t.done("a ring and the wire behind a switch out of it");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A pass gate whose control is a wire behind a plain switch OUT of a ring,
-- and the ring's driver lets go in the cycle in which the gate's data
-- comes, three switches away.  The ring falls to its own weak 0 at once,
-- the wire behind the switch out of it follows in the next round, and the
-- gate is shut before its data is there: the latch behind it stays off.
-- (What the ring has come to is passed on by its switches to the rest of
-- the lot, and the nets that waited when the ring was solved wait still.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver7_pkg.all;

entity resolver7_ringctl is end entity;

architecture test of resolver7_ringctl is
    signal a, b, c, x, d, d1, d2, d3, q, p, zero : std_logic;
    shared variable t : tally;
begin
    ra: entity sv2vhdl.sv_tran port map (a => a, b => b);
    rb: entity sv2vhdl.sv_tran port map (a => b, b => c);
    rc: entity sv2vhdl.sv_tran port map (a => c, b => a);
    ot: entity sv2vhdl.sv_tran port map (a => c, b => x);
    t1: entity sv2vhdl.sv_tran port map (a => d, b => d1);
    t2: entity sv2vhdl.sv_tran port map (a => d1, b => d2);
    t3: entity sv2vhdl.sv_tran port map (a => d2, b => d3);
    g:  entity sv2vhdl.sv_tranif1 port map (a => d3, b => q, ctrl => x);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sj: entity sv2vhdl.sv_tranif1 port map (a => p, b => x, ctrl => zero);
    b <= 'L';
    p <= '1';
    q <= 'L';
    zero <= '0';

    process
        impure function allv return string is
        begin
            return chr(a) & chr(b) & chr(c) & chr(x) & " " & chr(d3) & chr(q);
        end function;
    begin
        a <= '1';
        d <= '0';
        wait for 1 ns;
        t.check(allv = "1111 00", "ringctl: the gate open, its data 0: " & allv);
        a <= 'Z';
        d <= '1';
        wait for 1 ns;
        t.check(allv = "LLLL 1L", "ringctl: the ring let go as the data comes: " & allv);
        d <= '0';
        wait for 1 ns;
        a <= '1';
        wait for 1 ns;
        t.check(allv = "1111 00", "ringctl: the gate open again: " & allv);
        d <= '1';
        wait for 1 ns;
        t.check(allv = "1111 11", "ringctl: its data 1: " & allv);
        t.done("a control behind a switch out of a ring");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A ring anywhere in the lot whose driver has another value in the cycle
-- in which a pass gate is shut as its data comes.  The ring is solved from
-- nothing before the first round, and the nets that waited for the rounds
-- wait still: the gate's control is there a round after, its data three
-- rounds after, and the latch behind the gate stays off.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver7_pkg.all;

entity resolver7_ringwait is end entity;

architecture test of resolver7_ringwait is
    signal a, b, c, y, x, d, d1, d2, d3, q, p, zero : std_logic;
    shared variable t : tally;
begin
    ra: entity sv2vhdl.sv_tran port map (a => a, b => b);
    rb: entity sv2vhdl.sv_tran port map (a => b, b => c);
    rc: entity sv2vhdl.sv_tran port map (a => c, b => a);
    sj: entity sv2vhdl.sv_tranif1 port map (a => p, b => c, ctrl => zero);
    sk: entity sv2vhdl.sv_tranif1 port map (a => p, b => y, ctrl => zero);
    ty: entity sv2vhdl.sv_tran port map (a => y, b => x);
    t1: entity sv2vhdl.sv_tran port map (a => d, b => d1);
    t2: entity sv2vhdl.sv_tran port map (a => d1, b => d2);
    t3: entity sv2vhdl.sv_tran port map (a => d2, b => d3);
    g:  entity sv2vhdl.sv_tranif1 port map (a => d3, b => q, ctrl => x);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    p <= '1';
    q <= 'L';
    zero <= '0';

    process
        impure function allv return string is
        begin
            return chr(a) & chr(b) & chr(c) & " " & chr(x) & chr(d3) & chr(q);
        end function;
    begin
        a <= '1';
        y <= '1';
        d <= '0';
        wait for 1 ns;
        t.check(allv = "111 100", "ringwait: the gate open, its data 0: " & allv);
        a <= '0';
        y <= '0';
        d <= '1';
        wait for 1 ns;
        t.check(allv = "000 01L", "ringwait: shut as the data comes: " & allv);
        a <= '1';
        y <= '1';
        wait for 1 ns;
        t.check(allv = "111 111", "ringwait: open, its data 1: " & allv);
        a <= '0';
        y <= '0';
        d <= '0';
        wait for 1 ns;
        t.check(allv = "000 001", "ringwait: shut, the latch holds: " & allv);
        t.done("the nets that wait while a ring is solved");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A pass gate in a ring -- its two wires are joined by another way as
-- well, through a switch that is off -- that a driven wire outside the
-- ring shuts in the cycle in which its data comes: the data does not pass,
-- and the latch behind the gate stays off.  (The ring is solved from
-- nothing, with the gate as it is in that cycle: its control is asked
-- before the ring is solved.)  With the gate open the data is round the
-- ring in the same cycle.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver7_pkg.all;

entity resolver7_ringgate is end entity;

architecture test of resolver7_ringgate is
    signal r, c, q, m, p, zero : std_logic;
    signal nq : natural := 0;
    shared variable t : tally;
begin
    sa: entity sv2vhdl.sv_tranif1 port map (a => r, b => q, ctrl => c);
    t2: entity sv2vhdl.sv_tran port map (a => q, b => m);
    sb: entity sv2vhdl.sv_tranif1 port map (a => m, b => r, ctrl => zero);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sc: entity sv2vhdl.sv_tranif1 port map (a => c, b => p, ctrl => zero);
    p <= '1';
    q <= 'L';
    zero <= '0';

    process (q)
    begin
        if now > 0 ns then
            nq <= nq + 1;
        end if;
    end process;

    process
        impure function allv return string is
        begin
            return chr(r) & chr(c) & chr(q) & chr(m) & " " & natural'image(nq);
        end function;
    begin
        c <= '1';
        r <= 'Z';
        wait for 1 ns;
        t.check(allv = "L1LL 0", "ringgate: the gate open, nothing on its wire: " & allv);
        c <= '0';
        r <= '1';
        wait for 1 ns;
        t.check(allv = "10LL 0", "ringgate: shut as the 1 comes: " & allv);
        r <= 'Z';
        wait for 1 ns;
        c <= '1';
        wait for 1 ns;
        t.check(allv = "L1LL 0", "ringgate: open again: " & allv);
        r <= '1';
        wait for 1 ns;
        t.check(allv = "1111 1", "ringgate: the 1 with the gate open: " & allv);
        c <= '0';
        r <= '0';
        wait for 1 ns;
        t.check(allv = "0011 1", "ringgate: the latch holds: " & allv);
        t.done("a gate in a ring, shut as its data comes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A ring of four wires, three of its switches turned over by wires of the
-- ring itself.  As the first wire is driven its 0 goes round the ring a
-- switch a round, and the switches are shut and opened as it comes: one of
-- them is shut before the 0 comes to it, and the wire behind it stays at
-- its own pull.  (A ring is solved from nothing where the lot is at rest;
-- solved in the middle of this it would have the 0 behind that switch.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver7_pkg.all;

entity resolver7_ringhop is end entity;

architecture test of resolver7_ringhop is
    signal w0, w1, w2, w3 : std_logic;
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_tranif0 port map (a => w2, b => w3, ctrl => w0);
    s1: entity sv2vhdl.sv_tranif0 port map (a => w3, b => w1, ctrl => w1);
    s2: entity sv2vhdl.sv_tranif1 port map (a => w1, b => w0, ctrl => w2);
    s3: entity sv2vhdl.sv_tran port map (a => w0, b => w2);
    w0 <= 'L';
    w1 <= 'H';
    w2 <= 'H';
    w3 <= 'H';

    process
        impure function allv return string is
        begin
            return chr(w0) & chr(w1) & chr(w2) & chr(w3);
        end function;
    begin
        w0 <= '0';
        wait for 1 ns;
        t.check(allv = "0H00", "ringhop: the first cycle: " & allv);
        w0 <= '1';
        wait for 1 ns;
        t.check(allv = "111H", "ringhop: driven 1: " & allv);
        w0 <= '0';
        wait for 1 ns;
        t.check(allv = "0H00", "ringhop: driven 0 again: " & allv);
        t.done("a ring whose switches turn each other over");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A switch that holds its own wire on, in a ring.  While the wire's own
-- driver is at 1 the switch is on, with nothing on its other end.  In one
-- cycle that driver lets go and the other end is driven 1: the switch is
-- shut by its control of that cycle, the 1 does not pass, and the wire is
-- at its own pull.  (The ring is solved with its switches as they were,
-- but for those that the drivers of the cycle have turned.)  Driven on
-- again while the other end is at 1, and its driver gone: now it holds
-- itself on -- also when the ring is solved once more, for a driver
-- elsewhere on it that comes and goes.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver7_pkg.all;

entity resolver7_ringself is end entity;

architecture test of resolver7_ringself is
    signal p, q, r, zero : std_logic;
    shared variable t : tally;
begin
    sh: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    s1: entity sv2vhdl.sv_tranif1 port map (a => q, b => r, ctrl => zero);
    s2: entity sv2vhdl.sv_tranif1 port map (a => r, b => p, ctrl => zero);
    q <= 'L';
    r <= 'L';
    zero <= '0';

    process
        impure function allv return string is
        begin
            return chr(p) & chr(q) & chr(r);
        end function;
    begin
        p <= 'Z';
        r <= 'Z';
        q <= '1';
        wait for 1 ns;
        t.check(allv = "11L", "ringself: the wire driven 1: " & allv);
        q <= 'Z';
        p <= '1';
        wait for 1 ns;
        t.check(allv = "1LL", "ringself: its driver gone as the other end is driven: " & allv);
        q <= '1';
        wait for 1 ns;
        t.check(allv = "11L", "ringself: driven 1 again: " & allv);
        q <= 'Z';
        wait for 1 ns;
        t.check(allv = "11L", "ringself: its driver gone: it holds itself: " & allv);
        r <= '0';
        wait for 1 ns;
        t.check(allv = "110", "ringself: a driver elsewhere on the ring: " & allv);
        r <= 'Z';
        wait for 1 ns;
        t.check(allv = "11L", "ringself: ... gone again: it holds itself still: " & allv);
        p <= 'Z';
        wait for 1 ns;
        t.check(allv = "ZLL", "ringself: the other end let go: " & allv);
        t.done("a switch in a ring that holds its own wire on");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A ring of three gated switches, two of them turned on by a wire of the
-- ring that is driven 0 -- one of the two goes to that very wire.  The
-- driver lets go: the wire is at the weak 0 that its own switch passes it
-- from the wire beside it, which keeps both switches on, and the ring is
-- at that weak 0.  (The control has another value, a weak 0 for a strong
-- one, and its switches are what they were: they pass while the ring is
-- solved.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver7_pkg.all;

entity resolver7_ringweak is end entity;

architecture test of resolver7_ringweak is
    signal w0, w1, w2 : std_logic;
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_tranif1 port map (a => w2, b => w1, ctrl => w0);
    s1: entity sv2vhdl.sv_tranif0 port map (a => w0, b => w1, ctrl => w2);
    s2: entity sv2vhdl.sv_tranif0 port map (a => w0, b => w2, ctrl => w2);
    w0 <= 'L';

    process
        impure function allv return string is
        begin
            return chr(w0) & chr(w1) & chr(w2);
        end function;
    begin
        w2 <= '0';
        wait for 1 ns;
        t.check(allv = "000", "ringweak: driven 0: " & allv);
        w2 <= 'Z';
        wait for 1 ns;
        t.check(allv = "LLL", "ringweak: the driver gone: " & allv);
        w2 <= '0';
        wait for 1 ns;
        t.check(allv = "000", "ringweak: driven 0 again: " & allv);
        t.done("a control in a ring that goes from a strong 0 to a weak one");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A gated switch of the behavioral kind in a ring, turned on by its own
-- wire, which is driven 0: the switch is off, and what it makes of the 1
-- on its other end -- a weak 1 -- loses against the 0.  The driver lets
-- go: the weak 1 is all that is on the wire, it turns the switch on, and
-- the wire is at the 1 of the other end.  (While the ring is solved the
-- switch, which the drivers of the cycle have turned, is as one that is
-- off: it goes on making its weak 1.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver7_pkg.all;

entity resolver7_ringleak is end entity;

architecture test of resolver7_ringleak is
    signal w3, w4, w5, one : std_logic;
    shared variable t : tally;
begin
    s3: entity sv2vhdl.sv_tranif0 port map (a => w3, b => w5, ctrl => one);
    s4: entity sv2vhdl.sv_tranif1(behavioral) port map (a => w5, b => w4, ctrl => w5);
    s5: entity sv2vhdl.sv_tranif0 port map (a => w4, b => w3, ctrl => one);
    one <= '1';

    process
        impure function allv return string is
        begin
            return chr(w3) & chr(w4) & chr(w5);
        end function;
    begin
        w3 <= 'Z';
        w4 <= '1';
        w5 <= '0';
        wait for 1 ns;
        t.check(allv = "Z10", "ringleak: the wire driven 0: " & allv);
        w5 <= 'Z';
        wait for 1 ns;
        t.check(allv = "Z11", "ringleak: its driver gone: " & allv);
        w5 <= '0';
        wait for 1 ns;
        t.check(allv = "Z10", "ringleak: driven 0 again: " & allv);
        t.done("a switch of the behavioral kind in a ring that turns itself on");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A chain of rings in one lot: each stage is three wires in a ring with a
-- weak 0 of its own, fed from a strong 1 through a pass gate that a wire
-- of the stage before turns on.  The first stage is driven 1 and 0 in
-- turn: every stage follows in the same cycle, and each ring is solved
-- from nothing a few times in a cycle -- not once for each stage of the
-- chain.  (`joined`: one switch more a stage, off for good, from each
-- ring to the one before -- all the stages are ONE ring then, which is
-- solved once for each stage that is turned over.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver7_pkg.all;

entity resolver7_rings is
    generic (n : positive := 60; joined : boolean := false);
end entity;

architecture test of resolver7_rings is
    signal a, b, c, v : std_logic_vector(0 to n - 1);
    signal zero : std_logic;
    shared variable t : tally;
begin
    stage: for i in 0 to n - 1 generate
        ra: entity sv2vhdl.sv_tran port map (a => a(i), b => b(i));
        rb: entity sv2vhdl.sv_tran port map (a => b(i), b => c(i));
        rc: entity sv2vhdl.sv_tran port map (a => c(i), b => a(i));
        fed: if i > 0 generate
            g: entity sv2vhdl.sv_tranif1
                port map (a => v(i), b => a(i), ctrl => b(i - 1));
            j: entity sv2vhdl.sv_tranif1
                port map (a => v(i), b => v(i - 1), ctrl => zero);
            a(i) <= 'L';
            one: if joined generate
                k: entity sv2vhdl.sv_tranif1
                    port map (a => a(i), b => a(i - 1), ctrl => zero);
            end generate;
        end generate;
    end generate;
    v <= (others => '1');
    zero <= '0';

    process
        impure function all_at (x : std_logic; from : natural) return boolean is
        begin
            for i in from to n - 1 loop
                if a(i) /= x or b(i) /= x or c(i) /= x then
                    return false;
                end if;
            end loop;
            return true;
        end function;
        impure function ends return string is
        begin
            return chr(a(0)) & chr(c(0)) & chr(a(1)) & chr(c(n / 2)) & chr(c(n - 1));
        end function;
    begin
        a(0) <= '1';
        wait for 1 ns;
        t.check(all_at('1', 0), "rings: the first driven 1, every stage at 1: " & ends);
        a(0) <= '0';
        wait for 1 ns;
        t.check(a(0) = '0' and b(0) = '0' and c(0) = '0' and all_at('L', 1),
                "rings: the first driven 0, the others at their own: " & ends);
        a(0) <= '1';
        wait for 1 ns;
        t.check(all_at('1', 0), "rings: ... and 1 again: " & ends);
        t.done("a chain of rings");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A random design: a ring of three wires with switches of the behavioral
-- kind beside switches of the strength kind in it, one of them turned on by
-- a wire of the ring, with shorts that come and go beside it.  From one
-- cycle to the next that control comes to be known: its switch says
-- nothing while the ring is solved -- as one whose control is not known
-- does at first -- and the ring comes to rest.  (As a switch that is off,
-- which a switch of that kind is not silent as, the ring would have no
-- state that is found, and the run would be ended.)  Every time step is at
-- what the library's processes come to.
library ieee;
use ieee.std_logic_1164.all;
use std.textio.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver7_pkg.all;

entity resolver7_ringunk is
    generic (path : string := ".resolver7_ringunk");
end entity;

architecture t of resolver7_ringunk is
    signal w0, w1, w2, w3, w4, p0, c0 : std_logic;
    signal sub : integer := -1;
    signal prep : bit := '0';
begin
    s0: entity sv2vhdl.sv_rtranif1(behavioral) port map (a => w0, b => w2, ctrl => w1);
    s1: entity sv2vhdl.sv_tranif1(behavioral) port map (a => w1, b => w0, ctrl => w3);
    s2: entity sv2vhdl.sv_rtran(strength) port map (a => w2, b => w1);
    s3: entity sv2vhdl.sv_tranif0(strength) port map (a => w2, b => w1, ctrl => c0);
    s4: entity sv2vhdl.sv_tranif1(strength) port map (a => w4, b => w3, ctrl => w3);
    s5: entity sv2vhdl.sv_tran(strength) port map (a => w4, b => w3);
    s6: entity sv2vhdl.sv_tranif0(strength) port map (a => w3, b => w4, ctrl => p0);
    s7: entity sv2vhdl.sv_tranif1(strength) port map (a => w4, b => w3, ctrl => c0);
    a0: entity sv2vhdl.sv_alias port map (a => w3, b => w4);

    stim: process
        variable l : line;
        variable ok : boolean;
        procedure rest (n : integer) is
        begin
            write(l, string'("R|resolver7_ringunk|") & integer'image(n) & "|" & chr(w0) & chr(w1) & chr(w2) & chr(w3) & chr(w4) & chr(p0) & chr(c0));
            writeline(output, l);
        end procedure;
    begin
        -- step 0
        w0 <= 'L';
        w1 <= 'L';
        w2 <= 'Z';
        w3 <= 'L';
        w4 <= '0';
        p0 <= '1';
        c0 <= '0';
        sub <= 0; wait on sub;
        wait for 1 ns;
        rest(0);
        -- step 1
        w1 <= 'X';
        w2 <= 'Z';
        w4 <= 'H';
        sub <= 1; wait on sub;
        w0 <= 'X';
        ok := sv_net_short(path & ".w3", path & ".w4", false);
        p0 <= '1';
        w4 <= 'X';
        sub <= 2; wait on sub;
        w0 <= 'W';
        sub <= 3; wait on sub;
        p0 <= 'Z';
        w1 <= 'H';
        w0 <= 'H';
        sub <= 4; wait on sub;
        wait for 1 ns;
        rest(4);
        -- step 2
        p0 <= '1';
        ok := sv_net_short(path & ".w4", path & ".w3", true);
        ok := sv_net_short(path & ".w0", path & ".w2", true);
        w4 <= '0';
        ok := sv_net_short(path & ".w0", path & ".w2", false);
        sub <= 5; wait on sub;
        wait for 1 ns;
        rest(5);
        -- step 3
        w2 <= '1';
        p0 <= 'Z';
        w1 <= 'H';
        w4 <= '0';
        w0 <= 'Z';
        sub <= 6; wait on sub;
        wait for 1 ns;
        rest(6);
        -- step 4
        p0 <= 'X';
        sub <= 7; wait on sub;
        wait for 1 ns;
        rest(7);
        -- step 5
        w0 <= 'Z';
        ok := sv_net_short(path & ".w2", path & ".p0", true);
        c0 <= 'U';
        w1 <= '1';
        p0 <= 'H';
        w2 <= 'Z';
        ok := sv_net_short(path & ".w3", path & ".w4", true);
        w3 <= 'L';
        ok := sv_net_short(path & ".w3", path & ".w4", false);
        sub <= 8; wait on sub;
        ok := sv_net_short(path & ".p0", path & ".w2", false);
        w1 <= 'W';
        w2 <= '0';
        ok := sv_net_short(path & ".w0", path & ".w2", true);
        ok := sv_net_short(path & ".w3", path & ".w4", false);
        sub <= 9; wait on sub;
        w2 <= '1';
        ok := sv_net_short(path & ".w3", path & ".w4", true);
        ok := sv_net_short(path & ".w0", path & ".w2", false);
        sub <= 10; wait on sub;
        ok := sv_net_short(path & ".w1", path & ".w0", true);
        w1 <= 'Z';
        ok := sv_net_short(path & ".w3", path & ".w4", true);
        c0 <= 'Z';
        sub <= 11; wait on sub;
        wait for 1 ns;
        rest(11);
        -- step 6
        w1 <= 'W';
        c0 <= 'W';
        w3 <= '1';
        sub <= 12; wait on sub;
        wait for 1 ns;
        rest(12);
        -- step 7
        w3 <= 'L';
        p0 <= '1';
        w1 <= 'Z';
        sub <= 13; wait on sub;
        wait for 1 ns;
        rest(13);
        -- step 8
        p0 <= 'W';
        w4 <= '1';
        sub <= 14; wait on sub;
        sub <= 15; wait on sub;
        p0 <= 'L';
        sub <= 16; wait on sub;
        wait for 1 ns;
        rest(16);
        -- step 9
        w0 <= 'H';
        sub <= 17; wait on sub;
        wait for 1 ns;
        rest(17);
        -- step 10
        w0 <= 'X';
        w4 <= 'L';
        sub <= 18; wait on sub;
        w2 <= '0';
        sub <= 19; wait on sub;
        wait for 1 ns;
        rest(19);
        -- step 11
        p0 <= 'L';
        ok := sv_net_short(path & ".w3", path & ".w4", false);
        ok := sv_net_short(path & ".w3", path & ".w4", false);
        w0 <= 'X';
        w1 <= 'W';
        w4 <= 'W';
        sub <= 20; wait on sub;
        wait for 1 ns;
        rest(20);
        -- step 12
        ok := sv_net_short(path & ".w0", path & ".p0", true);
        ok := sv_net_short(path & ".w0", path & ".w2", true);
        sub <= 21; wait on sub;
        wait for 1 ns;
        rest(21);
        wait;
    end process;
end architecture;
EOF

nvc --std=2040 -a test.vhd

# A top with the plugin: it has to say PASSED once, and nothing may be
# wrong, warned of, declined or left to a process
run() {
  nvc --std=2040 -e resolver7_$1
  nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver7_$1 \
    >$1.txt 2>&1 || { cat $1.txt; exit 1; }
  grep "kernel solver\|kernel declined\|PASSED\|FAILED\|WRONG\|Warning\|in a ring" $1.txt
  [ $(grep -c "PASSED" $1.txt) = 1 ]
  if grep -q "FAILED\|WRONG\|Warning: \|kernel declined" $1.txt; then
    exit 1
  fi
}

# An unknown, the value that a driver had, what a switch passed -- none of
# it goes round a ring and holds a control where it was; what is behind a
# switch out of a ring follows; a gate in a ring goes by its control of the
# cycle; the switches of a ring that turn each other over
for t in hq3a hq3b hq3d hq3e hq1a hq1b hq1c hq1d hq1e hq1f hq1g \
         hq2c hq2d hq2e hq2f ringout ringctl ringwait ringgate ringhop \
         ringself ringweak ringleak; do
  run $t
done

# A switch that turns itself off and on, its wire on a ring: unknown, with
# one warning, and the run goes on
for t in hq4a hq4b hq4c hq4d; do
  nvc --std=2040 -e resolver7_$t
  nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver7_$t \
    >$t.txt 2>&1 || { cat $t.txt; exit 1; }
  grep "kernel solver\|PASSED\|FAILED\|WRONG\|Warning\|Fatal" $t.txt
  [ $(grep -c "PASSED" $t.txt) = 1 ]
  [ $(grep -c "Warning: .*the switches that .*resolver7_$t.u.ok controls do not settle with it at 0 or 1: it is taken for unknown" $t.txt) = 1 ]
  [ $(grep -c "Warning: " $t.txt) = 1 ]
  if grep -q "FAILED\|WRONG\|Fatal\|kernel declined" $t.txt; then exit 1; fi
done

# A chain of sixty rings: every ring is solved from nothing a few times in
# the run, and the lot as a whole a few times -- not once for each ring
run rings
NVC_STITCH_DEBUG=2 nvc --std=2040 -r --stop-time=200ns --load=$plugin \
  resolver7_rings >rings_trace.txt 2>&1 || { tail -20 rings_trace.txt; exit 1; }
grep -c "the ring of net=" rings_trace.txt >rings_count.txt || true
grep -c "controls of its own: from nothing" rings_trace.txt >>rings_count.txt || true
cat rings_count.txt
[ $(sed -n 1p rings_count.txt) -ge 60 ]
[ $(sed -n 1p rings_count.txt) -le 300 ]
[ $(sed -n 2p rings_count.txt) -le 16 ]

# The same chain with one switch more a stage, off for good, which makes
# ONE ring of all the stages -- 260 of them, and a thousand delta cycles
# for the limit: the ring is solved once for each stage that is turned
# over, and how often the switches on a net are looked at is counted for
# each such solving, not for the cycle.  The run goes on
nvc --std=2040 -e -gn=260 -gjoined=true resolver7_rings
nvc --std=2040 -r --stop-time=200ns --stop-delta=1000 --load=$plugin \
  resolver7_rings >rings_joined.txt 2>&1 || { tail -5 rings_joined.txt; exit 1; }
grep "PASSED\|FAILED\|WRONG\|Fatal" rings_joined.txt
grep -q "PASSED a chain of rings" rings_joined.txt
if grep -q "FAILED\|WRONG\|Fatal" rings_joined.txt; then exit 1; fi

# A random design with switches of the behavioral kind in a ring, in which
# a control comes to be known from one cycle to the next: the run goes on,
# and every time step is at what the library's processes come to
nvc --std=2040 -e resolver7_ringunk
nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver7_ringunk \
  >ringunk.txt 2>&1 || { cat ringunk.txt; exit 1; }
if grep -q "Fatal\|kernel declined" ringunk.txt; then
  cat ringunk.txt
  exit 1
fi
sed -n 's/^R|[^|]*|//p' ringunk.txt >ringunk.got
cat >ringunk.exp <<'EOF'
0|LLL0010
4|HHZXXZ0
5|HHH0010
6|11100Z0
7|11100X0
11|XX100HZ
12|XX1XXHW
13|XX1001W
16|XX111LW
17|XX111LW
19|XXXLLLW
20|XXXLWLW
21|XXXLWXW
EOF
diff ringunk.exp ringunk.got
