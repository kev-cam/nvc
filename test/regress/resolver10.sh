set -xe

pwd
which nvc

# Regression for the sv2vhdl resolver plugin and the kernel's net solver:
# a ring in a lot of switches that control each other is solved from
# nothing only where something may go round it.  A gated switch that a
# signal from outside the lot holds off closes no ring: a ring that only
# such switches close is worked out in rounds, as a lot that has none.
#
# resolver10_va7*, va8*: a gate in a ring that only such switches close,
# whose control follows the driven wire through a switch, is shut before
# its data is there: the ring is as its row.  resolver10_ringrow: so is a
# row with such switches between its wires, and with two switches beside
# each other in it; a wire there that holds itself on goes on doing so.
# resolver10_ringheld: a ring that a plain signal closes, or may close,
# or closed until this cycle, has nothing left on it of what its driver
# said.  resolver10_ringbeh: nor has one that a switch of the behavioral
# kind closes, which is off.  resolver10_ringlive: nor one that a wire of
# its own lot closes, off: the rounds may turn such a switch on, and the
# ring is solved from nothing.  resolver10_ringfed: a ring that is fed
# through a switch from outside is at the feed's value: what that switch
# says stays while the ring is solved.  resolver10_ringleak2: a switch of
# the behavioral kind that the drivers of the cycle turn, in a ring that
# is solved, goes on making its weak value.  resolver10_xcl*, xcf*: the
# walk that finds what may go round keeps to the switches of the ring,
# and starts from every wire of it that it has not come to.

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

package resolver10_pkg is
    type tally is protected
        procedure check (ok : boolean; what : string);
        procedure done (name : string);
    end protected;

    function chr (v : std_logic) return character;
end package;

package body resolver10_pkg is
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
-- A gate in a ring whose control FOLLOWS the driven wire through a switch,
-- and whose data comes to it through two: the gate is shut before its data
-- is there, as with the same switches in a row -- the latch behind it stays
-- off (how 0), a switch that holds its wire on goes on doing so (how 1).
-- (Where what a ring has come to turns a switch of the ring, the ring is
-- solved once more, that switch as one that is off.)  The tops ...r have the
-- ring, the tops ...w the row.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver10_va_lim is
    generic (name : string := "va"; ring : boolean := true; how : natural := 0);
end entity;

architecture t of resolver10_va_lim is
    signal d, c, e, f, q, p, g, zero : std_logic;
    signal nq : natural := 0;
begin
    t1: entity sv2vhdl.sv_tran port map (a => d, b => c);
    ta: entity sv2vhdl.sv_tran port map (a => d, b => e);
    tb: entity sv2vhdl.sv_tran port map (a => e, b => f);
    sa: entity sv2vhdl.sv_tranif0 port map (a => f, b => q, ctrl => c);
    h0: if how = 0 generate
        sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
        p <= '1';
        q <= 'L';
    end generate;
    h1: if how = 1 generate
        s2: entity sv2vhdl.sv_tranif0 port map (a => g, b => q, ctrl => q);
        g <= '0';
    end generate;
    gr: if ring generate
        sz: entity sv2vhdl.sv_tranif1 port map (a => q, b => d, ctrl => zero);
        sx: entity sv2vhdl.sv_tranif1 port map (a => c, b => q, ctrl => zero);
    end generate;
    zero <= '0';

    process (q)
    begin
        if now > 0 ns then
            nq <= nq + 1;
        end if;
    end process;

    process
        procedure show (what : string) is
        begin
            report "SAY  " & name & ": step " & what & ": d " & std_logic'image(d) & " c " & std_logic'image(c)
                & " f " & std_logic'image(f) & " q " & std_logic'image(q) & " events " & natural'image(nq);
        end procedure;
    begin
        d <= '0';
        wait for 1 ns; show("01 d 0: the gate on, q 0");
        d <= '1';
        wait for 1 ns; show("02 d 1: the gate is shut before the 1 comes to it");
        d <= '0';
        wait for 1 ns; show("03 d 0 again");
        d <= '1';
        wait for 1 ns; show("04 d 1 again");
        report "PASSED " & name & " (values only)";
        wait;
    end process;
end architecture;
entity resolver10_va7r is end entity;
architecture t of resolver10_va7r is begin u: entity work.resolver10_va_lim generic map (name => "va7", ring => true, how => 0); end architecture;
entity resolver10_va7w is end entity;
architecture t of resolver10_va7w is begin u: entity work.resolver10_va_lim generic map (name => "va7", ring => false, how => 0); end architecture;
entity resolver10_va8r is end entity;
architecture t of resolver10_va8r is begin u: entity work.resolver10_va_lim generic map (name => "va8", ring => true, how => 1); end architecture;
entity resolver10_va8w is end entity;
architecture t of resolver10_va8w is begin u: entity work.resolver10_va_lim generic map (name => "va8", ring => false, how => 1); end architecture;

------------------------------------------------------------------------
-- The walk that finds whether something may go round a ring.  xc_leaf2: a
-- row that held-off switches make a ring of, and a wire that is NO wire of
-- the ring on a plain switch to the driven wire, the first that the solver
-- is told of (and a chain of two such wires): the walk keeps to the
-- switches of the ring, and the ring is its row.  xc_fa, xc_fb: a triangle
-- of plain switches and a row of two wires, made ONE ring by switches that
-- are off for good, the row's wires declared first or the triangle's:
-- something goes round the triangle, and the ring is solved from nothing
-- from whichever of its wires the walk starts -- what the triangle's driver
-- said does not hold a gate open for data that comes as the driver goes.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver10_xc_fa is
    generic (name : string := "xcf"; jn : natural := 0; nd : natural := 4);
end entity;

architecture t of resolver10_xc_fa is
    signal a0, a1 : std_logic;
    signal t0, t1, t2 : std_logic;
    signal zero, p, q : std_logic;
    signal dd : std_logic_vector(0 to nd);
    signal nq : natural := 0;
begin
    sr: entity sv2vhdl.sv_tran port map (a => a0, b => a1);
    h1: entity sv2vhdl.sv_tranif1 port map (a => a0, b => t0, ctrl => zero);
    h2: entity sv2vhdl.sv_tranif1 port map (a => a1, b => t2, ctrl => zero);
    s1: entity sv2vhdl.sv_tran port map (a => t0, b => t1);
    s2: entity sv2vhdl.sv_tran port map (a => t1, b => t2);
    s3: entity sv2vhdl.sv_tran port map (a => t2, b => t0);
    dg: for i in 1 to nd generate
        td: entity sv2vhdl.sv_tran port map (a => dd(i - 1), b => dd(i));
    end generate;
    sg: entity sv2vhdl.sv_tranif1 port map (a => dd(nd), b => q, ctrl => t1);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    j0: if jn = 0 generate
        sj: entity sv2vhdl.sv_tranif1 port map (a => t1, b => q, ctrl => zero);
    end generate;
    j1: if jn = 1 generate
        sj: entity sv2vhdl.sv_tranif1 port map (a => a0, b => q, ctrl => zero);
    end generate;
    t1 <= 'L';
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
        procedure show (what : string) is
        begin
            report "SAY  " & name & ": step " & what & ": t " & std_logic'image(t0) & std_logic'image(t1)
                & std_logic'image(t2) & " a " & std_logic'image(a0) & std_logic'image(a1) & " q "
                & std_logic'image(q) & " events " & natural'image(nq);
        end procedure;
        procedure unlatch is
        begin
            q <= '0';
            wait for 1 ns;
            q <= 'Z';
            wait for 1 ns;
        end procedure;
    begin
        q <= 'Z';
        t0 <= '1'; dd(0) <= '0';
        wait for 1 ns; show("01 driven 1, the gate on, its data 0");
        t0 <= 'Z'; dd(0) <= '1';
        wait for 1 ns; show("02 the driver gone as the data comes");
        dd(0) <= '0';
        wait for 1 ns;
        unlatch; show("03 the latch reset");
        t0 <= '1';
        wait for 1 ns; show("04 driven 1 again");
        t0 <= '0'; dd(0) <= '1';
        wait for 1 ns; show("05 driven 0 as the data comes");
        dd(0) <= '0';
        wait for 1 ns;
        unlatch; show("06 the latch reset");
        t0 <= '1';
        wait for 1 ns; show("07 driven 1");
        t0 <= 'H'; dd(0) <= '1';
        wait for 1 ns; show("08 driven a weak 1 as the data comes");
        report "PASSED " & name & " (values only)";
        wait;
    end process;
end architecture;
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver10_xc_fb is
    generic (name : string := "xcf"; jn : natural := 0; nd : natural := 4);
end entity;

architecture t of resolver10_xc_fb is
    signal b0, b1, b2 : std_logic;
    signal r0, r1 : std_logic;
    signal zero, p, q : std_logic;
    signal dd : std_logic_vector(0 to nd);
    signal nq : natural := 0;
begin
    s1: entity sv2vhdl.sv_tran port map (a => b0, b => b1);
    s2: entity sv2vhdl.sv_tran port map (a => b1, b => b2);
    s3: entity sv2vhdl.sv_tran port map (a => b2, b => b0);
    sr: entity sv2vhdl.sv_tran port map (a => r0, b => r1);
    h1: entity sv2vhdl.sv_tranif1 port map (a => r0, b => b0, ctrl => zero);
    h2: entity sv2vhdl.sv_tranif1 port map (a => r1, b => b2, ctrl => zero);
    dg: for i in 1 to nd generate
        td: entity sv2vhdl.sv_tran port map (a => dd(i - 1), b => dd(i));
    end generate;
    sg: entity sv2vhdl.sv_tranif1 port map (a => dd(nd), b => q, ctrl => b1);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    j0: if jn = 0 generate
        sj: entity sv2vhdl.sv_tranif1 port map (a => b1, b => q, ctrl => zero);
    end generate;
    j1: if jn = 1 generate
        sj: entity sv2vhdl.sv_tranif1 port map (a => r0, b => q, ctrl => zero);
    end generate;
    b1 <= 'L';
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
        procedure show (what : string) is
        begin
            report "SAY  " & name & ": step " & what & ": t " & std_logic'image(b0) & std_logic'image(b1)
                & std_logic'image(b2) & " a " & std_logic'image(r0) & std_logic'image(r1) & " q "
                & std_logic'image(q) & " events " & natural'image(nq);
        end procedure;
        procedure unlatch is
        begin
            q <= '0';
            wait for 1 ns;
            q <= 'Z';
            wait for 1 ns;
        end procedure;
    begin
        q <= 'Z';
        b0 <= '1'; dd(0) <= '0';
        wait for 1 ns; show("01 driven 1, the gate on, its data 0");
        b0 <= 'Z'; dd(0) <= '1';
        wait for 1 ns; show("02 the driver gone as the data comes");
        dd(0) <= '0';
        wait for 1 ns;
        unlatch; show("03 the latch reset");
        b0 <= '1';
        wait for 1 ns; show("04 driven 1 again");
        b0 <= '0'; dd(0) <= '1';
        wait for 1 ns; show("05 driven 0 as the data comes");
        dd(0) <= '0';
        wait for 1 ns;
        unlatch; show("06 the latch reset");
        b0 <= '1';
        wait for 1 ns; show("07 driven 1");
        b0 <= 'H'; dd(0) <= '1';
        wait for 1 ns; show("08 driven a weak 1 as the data comes");
        report "PASSED " & name & " (values only)";
        wait;
    end process;
end architecture;
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver10_xc_leaf2 is
    generic (name : string := "xcl"; ring : boolean := true; ch : natural := 0);
end entity;

architecture t of resolver10_xc_leaf2 is
    signal a_leaf, a_far : std_logic;
    signal d, c, e, f, q, p, zero : std_logic;
begin
    lf: entity sv2vhdl.sv_tran port map (a => a_leaf, b => d);
    c1: if ch = 1 generate
        lg: entity sv2vhdl.sv_tran port map (a => a_far, b => a_leaf);
    end generate;
    t1: entity sv2vhdl.sv_tran port map (a => d, b => c);
    ta: entity sv2vhdl.sv_tran port map (a => d, b => e);
    tb: entity sv2vhdl.sv_tran port map (a => e, b => f);
    sa: entity sv2vhdl.sv_tranif0 port map (a => f, b => q, ctrl => c);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    p <= '1';
    q <= 'L';
    gr: if ring generate
        sz: entity sv2vhdl.sv_tranif1 port map (a => q, b => d, ctrl => zero);
        sx: entity sv2vhdl.sv_tranif1 port map (a => c, b => q, ctrl => zero);
    end generate;
    zero <= '0';

    process
        procedure show (what : string) is
        begin
            report "SAY  " & name & ": step " & what & ": d " & std_logic'image(d) & " c " & std_logic'image(c)
                & " f " & std_logic'image(f) & " q " & std_logic'image(q);
        end procedure;
    begin
        d <= '0';
        wait for 1 ns; show("01 d 0: the gate on, q 0");
        d <= '1';
        wait for 1 ns; show("02 d 1: the gate is shut before the 1 comes to it");
        d <= '0';
        wait for 1 ns; show("03 d 0 again");
        d <= '1';
        wait for 1 ns; show("04 d 1 again");
        d <= 'Z';
        wait for 1 ns; show("05 d not driven");
        d <= '0';
        wait for 1 ns; show("06 d 0");
        d <= 'H';
        wait for 1 ns; show("07 d a weak 1");
        report "PASSED " & name & " (values only)";
        wait;
    end process;
end architecture;
entity resolver10_xcfa1 is end entity;
architecture t of resolver10_xcfa1 is begin u: entity work.resolver10_xc_fa generic map (jn => 1); end architecture;
entity resolver10_xcfb1 is end entity;
architecture t of resolver10_xcfb1 is begin u: entity work.resolver10_xc_fb generic map (jn => 1); end architecture;
entity resolver10_xcl4w is end entity;
architecture t of resolver10_xcl4w is begin u: entity work.resolver10_xc_leaf2 generic map (ring => false, ch => 0); end architecture;
entity resolver10_xcl4r is end entity;
architecture t of resolver10_xcl4r is begin u: entity work.resolver10_xc_leaf2 generic map (ring => true, ch => 0); end architecture;
entity resolver10_xcl5w is end entity;
architecture t of resolver10_xcl5w is begin u: entity work.resolver10_xc_leaf2 generic map (ring => false, ch => 1); end architecture;
entity resolver10_xcl5r is end entity;
architecture t of resolver10_xcl5r is begin u: entity work.resolver10_xc_leaf2 generic map (ring => true, ch => 1); end architecture;

------------------------------------------------------------------------
-- A row of switches out of a driven wire: a pass gate whose control is
-- one switch away from the driven wire, and whose data is two -- the
-- gate is shut before its data is there, and the latch behind it stays
-- off; and a wire that holds itself at 0.  Three times: as it is; with
-- switches between its wires that a plain signal holds off for good,
-- which make a ring of it; and with those and a second switch beside the
-- first on the data's way.  Nothing can go round that ring: it is not
-- solved from nothing, a value crosses the switches a round a switch,
-- and the three come to the same, step by step.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver10_pkg.all;

entity resolver10_ringrow is end entity;

architecture test of resolver10_ringrow is
    signal zero : std_logic;
    shared variable t : tally;
begin
    zero <= '0';

    g: for i in 0 to 2 generate
        signal d, c, e, f, q, p, g2, h2 : std_logic;
    begin
        t1: entity sv2vhdl.sv_tran port map (a => d, b => c);
        ta: entity sv2vhdl.sv_tran port map (a => d, b => e);
        tb: entity sv2vhdl.sv_tran port map (a => e, b => f);
        sa: entity sv2vhdl.sv_tranif0 port map (a => f, b => q, ctrl => c);
        sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
        sh: entity sv2vhdl.sv_tranif0 port map (a => g2, b => h2, ctrl => h2);
        p <= '1';
        q <= 'L';
        g2 <= '0';

        one: if i >= 1 generate
            sz: entity sv2vhdl.sv_tranif1 port map (a => q, b => d, ctrl => zero);
            sx: entity sv2vhdl.sv_tranif1 port map (a => c, b => q, ctrl => zero);
            sy: entity sv2vhdl.sv_tranif1 port map (a => h2, b => d, ctrl => zero);
            sw: entity sv2vhdl.sv_tranif1 port map (a => g2, b => q, ctrl => zero);
        end generate;

        twin: if i = 2 generate
            tc: entity sv2vhdl.sv_tran port map (a => d, b => e);
        end generate;

        process
            impure function allv return string is
            begin
                return chr(d) & chr(c) & chr(f) & chr(q) & chr(h2);
            end function;

            constant name : string := "ringrow " & integer'image(i) & ": ";
        begin
            d <= '0';
            h2 <= '0';
            wait for 1 ns;
            t.check(allv = "00000", name & "the gate on, its data 0: " & allv);
            d <= '1';
            h2 <= 'Z';
            wait for 1 ns;
            t.check(allv = "111L0", name & "shut before the 1 comes: " & allv);
            d <= '0';
            wait for 1 ns;
            t.check(allv = "00000", name & "on again: " & allv);
            d <= '1';
            wait for 1 ns;
            t.check(allv = "111L0", name & "shut again: " & allv);
            wait;
        end process;
    end generate;

    process
    begin
        wait for 10 ns;
        t.done("a row that switches which are held off make a ring of");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A ring of two plain switches and a gated one that a plain signal
-- turns; a wire of the ring turns on a gate with a latch behind it, and
-- the gate's data is two switches from its driver.  With the gated switch
-- of the ring on, something goes round: when the ring's driver lets go as
-- the data comes, the ring is at what is left on it at once -- what the
-- driver said does not go on round it and hold the gate open -- and the
-- latch stays off.  With the switch off nothing can go round, and the
-- rounds come to the same.  And where the switch is turned in that very
-- cycle the ring is solved from nothing as well -- turned on, with it
-- on; turned off, because it still says what it passed until it is
-- looked at -- and nothing of what the driver said holds the gate open.
-- (With its control unknown the switch may pass too.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver10_pkg.all;

entity resolver10_ringheld is end entity;

architecture test of resolver10_ringheld is
    signal a, b, c, k, d0, d1, d2, q, p, zero : std_logic;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    s2: entity sv2vhdl.sv_tran port map (a => b, b => c);
    g:  entity sv2vhdl.sv_tranif1 port map (a => c, b => a, ctrl => k);
    t1: entity sv2vhdl.sv_tran port map (a => d0, b => d1);
    t2: entity sv2vhdl.sv_tran port map (a => d1, b => d2);
    sg: entity sv2vhdl.sv_tranif1 port map (a => d2, b => q, ctrl => c);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sj: entity sv2vhdl.sv_tranif1 port map (a => b, b => q, ctrl => zero);
    b <= 'L';
    p <= '1';
    q <= 'L';
    zero <= '0';

    process
        impure function allv return string is
        begin
            return chr(a) & chr(b) & chr(c) & chr(q);
        end function;

        impure function ring return string is
        begin
            return chr(a) & chr(b) & chr(c);
        end function;

        -- The ring driven 1 and the gate on, its data 0; then the driver
        -- lets go as the data comes, the plain signal as it is to be
        procedure go (k0, k1 : std_logic; what : string) is
        begin
            k <= k0;
            a <= '1';
            d0 <= '0';
            wait for 1 ns;
            t.check(allv = "1110", "ringheld: " & what & ", driven 1: " & allv);
            k <= k1;
            a <= 'Z';
            d0 <= '1';
            wait for 1 ns;
            t.check(allv = "LLLL", "ringheld: " & what & ", the driver gone as the data comes: " & allv);
            d0 <= '0';
            wait for 1 ns;
        end procedure;
    begin
        go('1', '1', "on");
        go('0', '0', "off");
        go('1', '0', "turned off");
        go('0', '1', "turned on");

        k <= '1';
        a <= '1';
        wait for 1 ns;
        a <= '0';
        wait for 1 ns;
        t.check(allv = "000L", "ringheld: on, driven 0: " & allv);

        k <= 'X';
        a <= '1';
        wait for 1 ns;
        t.check(ring = "XXX", "ringheld: unknown, driven 1: " & allv);
        a <= 'Z';
        wait for 1 ns;
        t.check(ring = "ZLZ", "ringheld: unknown, the driver gone: " & allv);

        k <= '0';
        a <= '1';
        wait for 1 ns;
        t.check(ring = "111", "ringheld: off, driven 1 once more: " & allv);
        k <= 'X';
        a <= 'Z';
        wait for 1 ns;
        t.check(ring = "ZLZ", "ringheld: unknown as the driver goes: " & allv);
        t.done("a ring that a plain signal closes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- The same ring, closed by a gated switch of the behavioral kind that a
-- plain signal holds off, and with nothing on it but its driver.  Such a
-- switch makes something of what it hears when it is off -- a weak value
-- -- so something goes round all the same: when the driver lets go the
-- ring is solved from nothing, the weak 1 that the switch made of the
-- driver's 1 does not go on round it and hold the gate open, and the
-- latch stays off.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver10_pkg.all;

entity resolver10_ringbeh is end entity;

architecture test of resolver10_ringbeh is
    signal a, b, c, k, d0, d1, d2, q, p, zero : std_logic;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    s2: entity sv2vhdl.sv_tran port map (a => b, b => c);
    g:  entity sv2vhdl.sv_tranif1(behavioral) port map (a => c, b => a, ctrl => k);
    t1: entity sv2vhdl.sv_tran port map (a => d0, b => d1);
    t2: entity sv2vhdl.sv_tran port map (a => d1, b => d2);
    sg: entity sv2vhdl.sv_tranif1 port map (a => d2, b => q, ctrl => c);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sj: entity sv2vhdl.sv_tranif1 port map (a => b, b => q, ctrl => zero);
    p <= '1';
    q <= 'L';
    k <= '0';
    zero <= '0';

    process
        impure function allv return string is
        begin
            return chr(a) & chr(b) & chr(c) & chr(q);
        end function;
    begin
        for i in 1 to 2 loop
            a <= '1';
            d0 <= '0';
            wait for 1 ns;
            t.check(allv = "1110", "ringbeh: driven 1: " & allv);
            a <= 'Z';
            d0 <= '1';
            wait for 1 ns;
            t.check(allv = "LLLL", "ringbeh: the driver gone as the data comes: " & allv);
            d0 <= '0';
            wait for 1 ns;
        end loop;
        t.done("a ring that a switch of the behavioral kind closes, off");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- The same ring once more, closed by a gated switch whose control is a
-- wire of the lot itself, at 0.  The rounds may turn such a switch on,
-- so it is taken for one that may pass: when the driver lets go the ring
-- is solved from nothing (the test looks for that in the solver's
-- trace), and is at what is left on it.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver10_pkg.all;

entity resolver10_ringlive is end entity;

architecture test of resolver10_ringlive is
    signal a, b, c, h, p, q, zero : std_logic;
    shared variable t : tally;
begin
    s1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    s2: entity sv2vhdl.sv_tran port map (a => b, b => c);
    g:  entity sv2vhdl.sv_tranif1 port map (a => c, b => a, ctrl => h);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sj: entity sv2vhdl.sv_tranif1 port map (a => b, b => q, ctrl => zero);
    sh: entity sv2vhdl.sv_tranif1 port map (a => h, b => q, ctrl => zero);
    b <= 'L';
    h <= '0';
    p <= '1';
    q <= 'L';
    zero <= '0';

    process
        impure function allv return string is
        begin
            return chr(a) & chr(b) & chr(c) & chr(q);
        end function;
    begin
        a <= '1';
        wait for 1 ns;
        t.check(allv = "111L", "ringlive: driven 1: " & allv);
        a <= 'Z';
        wait for 1 ns;
        t.check(allv = "LLLL", "ringlive: the driver gone: " & allv);
        a <= '1';
        wait for 1 ns;
        t.check(allv = "111L", "ringlive: driven 1 again: " & allv);
        a <= 'Z';
        wait for 1 ns;
        t.check(allv = "LLLL", "ringlive: the driver gone again: " & allv);
        t.done("a ring that a wire of its own lot closes, off");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A ring of plain switches that is fed through a switch from a wire out
-- of it, with a pull on one of its wires.  When something that is said
-- on the ring is said no more -- a weak 1 on another of its wires goes
-- -- the ring is solved from nothing, its own switches alone: what the
-- switch from outside says on the ring stays, the ring is at the feed's
-- value all the while and never at its pull, and a switch that a wire of
-- the ring holds off stays off (the wire behind it, which holds itself
-- at 0, goes on doing so).  And with another value of the feed, or none,
-- the ring is at that, or at what is left on it.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver10_pkg.all;

entity resolver10_ringfed is end entity;

architecture test of resolver10_ringfed is
    signal f, a, b, c, p, h2, g2, zero : std_logic;
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_tran port map (a => f, b => a);
    s1: entity sv2vhdl.sv_tran port map (a => a, b => b);
    s2: entity sv2vhdl.sv_tran port map (a => b, b => c);
    s3: entity sv2vhdl.sv_tran port map (a => c, b => a);
    sk: entity sv2vhdl.sv_tranif0 port map (a => p, b => h2, ctrl => c);
    sh: entity sv2vhdl.sv_tranif0 port map (a => g2, b => h2, ctrl => h2);
    sj: entity sv2vhdl.sv_tranif1 port map (a => b, b => p, ctrl => zero);
    b <= 'L';
    p <= '1';
    g2 <= '0';
    zero <= '0';

    process
        impure function allv return string is
        begin
            return chr(f) & chr(a) & chr(b) & chr(c);
        end function;
    begin
        f <= '1';
        c <= 'H';
        h2 <= '0';
        wait for 1 ns;
        t.check(allv = "1111" and h2 = '0', "ringfed: fed 1: " & allv & chr(h2));
        h2 <= 'Z';
        wait for 1 ns;
        t.check(allv = "1111" and h2 = '0', "ringfed: the wire holds itself: " & allv & chr(h2));
        c <= 'Z';
        wait for 1 ns;
        t.check(allv = "1111" and h2 = '0', "ringfed: the weak 1 gone: " & allv & chr(h2));
        c <= 'H';
        wait for 1 ns;
        t.check(allv = "1111" and h2 = '0', "ringfed: the weak 1 back: " & allv & chr(h2));
        c <= 'Z';
        wait for 1 ns;
        f <= '0';
        wait for 1 ns;
        t.check(allv = "0000", "ringfed: fed 0: " & allv);
        f <= 'Z';
        wait for 1 ns;
        t.check(allv = "LLLL", "ringfed: the feed gone: " & allv);
        f <= '1';
        wait for 1 ns;
        t.check(allv = "1111", "ringfed: fed 1 again: " & allv);
        t.done("a ring that is fed from outside");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A gated switch of the behavioral kind in a ring that a wire of the lot
-- itself holds open (two switches that are off, their control a wire of
-- the lot): something may go round, and the ring is solved from nothing.
-- The behavioral switch is turned on by its own wire, which is driven 0:
-- it is off, and what it makes of the 1 on its other end -- a weak 1 --
-- loses against the 0.  The driver lets go: the weak 1 is all that is on
-- the wire, it turns the switch on, and the wire is at the 1 of the other
-- end.  (While the ring is solved the switch, which the drivers of the
-- cycle have turned, is as one that is off: it goes on making its weak
-- 1.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver10_pkg.all;

entity resolver10_ringleak2 is end entity;

architecture test of resolver10_ringleak2 is
    signal w3, w4, w5, one, zero : std_logic;
    shared variable t : tally;
begin
    s3: entity sv2vhdl.sv_tranif0 port map (a => w3, b => w5, ctrl => one);
    s4: entity sv2vhdl.sv_tranif1(behavioral) port map (a => w5, b => w4, ctrl => w5);
    s5: entity sv2vhdl.sv_tranif0 port map (a => w4, b => w3, ctrl => one);
    sj: entity sv2vhdl.sv_tranif1 port map (a => one, b => w3, ctrl => zero);
    one <= '1';
    zero <= '0';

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
        t.check(allv = "Z10", "ringleak2: the wire driven 0: " & allv);
        w5 <= 'Z';
        wait for 1 ns;
        t.check(allv = "Z11", "ringleak2: its driver gone: " & allv);
        w5 <= '0';
        wait for 1 ns;
        t.check(allv = "Z10", "ringleak2: driven 0 again: " & allv);
        t.done("a switch of the behavioral kind in a ring that is solved");
        wait;
    end process;
end architecture;
EOF

nvc --std=2040 -a test.vhd

# A top with the plugin: it has to say PASSED once, and nothing may be
# wrong, warned of, declined or left to a process
run() {
  nvc --std=2040 -e resolver10_$1
  nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver10_$1 \
    >$1.txt 2>&1 || { cat $1.txt; exit 1; }
  grep "kernel solver\|kernel declined\|PASSED\|FAILED\|WRONG\|Warning\|in a ring" $1.txt
  [ $(grep -c "PASSED" $1.txt) = 1 ]
  if grep -q "FAILED\|WRONG\|Warning: \|kernel declined" $1.txt; then
    exit 1
  fi
}

# A gate in a ring whose control follows the driven wire through a switch:
# the ring is as the same switches in a row, step by step
for t in va7 va8; do
  for k in r w; do
    nvc --std=2040 -e resolver10_$t$k
    nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver10_$t$k \
      >$t$k.txt 2>&1 || { cat $t$k.txt; exit 1; }
    if grep -q "Warning: \|Fatal\|kernel declined" $t$k.txt; then exit 1; fi
    sed -n 's/^.*SAY  //p' $t$k.txt >$t$k.say
  done
  cat ${t}r.say
  [ $(grep -c . ${t}r.say) = 4 ]
  diff ${t}r.say ${t}w.say
done
grep -q "step 02 .* q 'L' " va7r.say
grep -q "step 02 .* q '0' " va8r.say

# A wire that is no wire of the ring, on a plain switch to the driven wire
# and the first that the solver is told of: the ring that held-off
# switches make of the row is its row all the same
for t in xcl4 xcl5; do
  for k in r w; do
    nvc --std=2040 -e resolver10_$t$k
    nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver10_$t$k \
      >$t$k.txt 2>&1 || { cat $t$k.txt; exit 1; }
    if grep -q "Warning: \|Fatal\|kernel declined" $t$k.txt; then exit 1; fi
    sed -n 's/^.*SAY  //p' $t$k.txt >$t$k.say
  done
  cat ${t}r.say
  [ $(grep -c . ${t}r.say) = 7 ]
  diff ${t}r.say ${t}w.say
done
grep -q "step 02 .* q 'L'" xcl4r.say

# A triangle and a row made one ring by switches that are off for good:
# something goes round the triangle, wherever the walk starts, and the
# ring is solved from nothing -- the gate is shut as its data comes
for t in xcfa1 xcfb1; do
  nvc --std=2040 -e resolver10_$t
  nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver10_$t \
    >$t.txt 2>&1 || { cat $t.txt; exit 1; }
  grep "kernel solver\|SAY\|Warning\|Fatal" $t.txt
  grep -q "step 02 .* q 'L' " $t.txt
  grep -q "step 08 .* q 'L' " $t.txt
  if grep -q "Warning: \|Fatal\|kernel declined" $t.txt; then exit 1; fi
done

# A row that switches which are held off make a ring of; a ring that a
# plain signal closes, one that a switch of the behavioral kind closes,
# one that a wire of its own lot closes; a ring that is fed from outside
for t in ringrow ringheld ringbeh ringlive ringfed ringleak2; do
  run $t
done

# A ring is solved from nothing where something may go round it, and only
# there: never the row that held-off switches make a ring of; the ring
# that a plain signal closes, while that holds its switch on or is
# unknown -- not while it holds the switch off, which it does in five
# cycles of this run; the one that a wire of the lot itself closes,
# whatever that wire is at
for t in ringrow ringheld ringlive; do
  NVC_STITCH_DEBUG=2 nvc --std=2040 -r --stop-time=200ns --load=$plugin \
    resolver10_$t >${t}_trace.txt 2>&1 || { tail -20 ${t}_trace.txt; exit 1; }
  grep -c "the ring of net=.* from nothing" ${t}_trace.txt >${t}_count.txt || true
  grep -c "nothing may go round the ring" ${t}_trace.txt >>${t}_count.txt || true
  cat ${t}_count.txt
done
[ $(sed -n 1p ringrow_count.txt) = 0 ]
[ $(sed -n 2p ringrow_count.txt) -ge 4 ]
[ $(sed -n 1p ringheld_count.txt) -ge 4 ]
[ $(sed -n 2p ringheld_count.txt) = 5 ]
[ $(sed -n 1p ringlive_count.txt) -ge 2 ]
[ $(sed -n 2p ringlive_count.txt) = 0 ]
