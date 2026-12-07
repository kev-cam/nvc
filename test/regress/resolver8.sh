set -xe

pwd
which nvc

# Regression for the sv2vhdl resolver plugin and the kernel's net solver:
# shorts that come and go in lots of switches that control each other.
#
# When a short is put in or taken out, what every end of a switch said is
# said on the nets as they are, and the lot is worked out from where it
# was, with the drivers and the controls of the cycle.  resolver8_hn1*,
# hn2*, shortv: a gate that is shut in the cycle in which a short changes
# passes nothing, and a wire that holds itself goes on doing so.
# resolver8_parallel, shortacross: what a switch beside or across a short
# passed is on each part when the short goes.  resolver8_shortunk: an
# unknown that held itself up on one wire is not carried to another.
# resolver8_aliasinit: the start, with a short in the design.
# resolver8_ringcut: what a wire said that a short joined to a ring is not
# on the ring when the short is gone.  resolver8_ringfloat: a short to a
# wire that nothing drives, taken off a ring, changes nothing.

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

package resolver8_pkg is
    type tally is protected
        procedure check (ok : boolean; what : string);
        procedure done (name : string);
    end protected;

    function chr (v : std_logic) return character;
end package;

package body resolver8_pkg is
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
-- A pass gate is shut in the cycle in which its data comes, and in that
-- cycle a short is put in or taken out between two wires of the lot that
-- nothing drives (or the data itself comes through a short): the data does
-- not pass, and the latch behind the gate stays off -- as without the short.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver8_hn1_bench is
    generic (name : string := "resolver8_hn1"; how : natural := 0);
end entity;

architecture t of resolver8_hn1_bench is
    signal r, c, q, p, v, z1, z2, y1, y2, zero : std_logic;
    signal nq : natural := 0;
    signal tick : bit := '0';
begin
    sa: entity sv2vhdl.sv_tranif1 port map (a => r, b => q, ctrl => c);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sc: entity sv2vhdl.sv_tranif1 port map (a => c, b => p, ctrl => zero);
    sz: entity sv2vhdl.sv_tranif1 port map (a => z1, b => p, ctrl => zero);
    p <= '1';
    q <= 'L';
    v <= '1';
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
            return "r " & std_logic'image(r) & " c " & std_logic'image(c) & " q " & std_logic'image(q)
                & " p " & std_logic'image(p);
        end function;
        constant pa : string := "." & name & ".u.";
    begin
        c <= '1';
        r <= 'Z';
        if how = 3 then
            did := sv_net_short(pa & "z1", pa & "z2");
        end if;
        wait for 1 ns;
        say(q = 'L' and c = '1', name & ": c at 1, r not driven: the gate is on, the latch is off: " & allv);

        -- in one cycle: the gate closes as the 1 comes
        c <= '0';
        case how is
            when 0 => r <= '1';
            when 1 => r <= '1'; did := sv_net_short(pa & "z1", pa & "z2");
            when 2 => did := sv_net_short(pa & "r", pa & "v");
            when 3 => r <= '1'; did := sv_net_short(pa & "z1", pa & "z2", false);
            when 4 => r <= '1'; did := sv_net_short(pa & "y1", pa & "y2");
            when others =>
                did := sv_net_short(pa & "z1", pa & "z2");
                tick <= not tick; wait on tick;
                r <= '1';
        end case;
        wait for 1 ns;
        say(q = 'L' and r = '1' and c = '0',
            name & ": r at 1 and c at 0 in one cycle: the 1 never passes, the latch stays off: " & allv);
        say(nq = 0, name & ": q stays at 'L': " & natural'image(nq) & " event(s) on it");

        -- (the latch is a latch: once q has been at 1 it stays there)
        r <= 'Z';
        wait for 1 ns;
        say(q = 'L', name & ": r let go: " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver8_hn1a is end entity;
architecture t of resolver8_hn1a is begin u: entity work.resolver8_hn1_bench generic map (name => "resolver8_hn1a", how => 0); end architecture;
entity resolver8_hn1b is end entity;
architecture t of resolver8_hn1b is begin u: entity work.resolver8_hn1_bench generic map (name => "resolver8_hn1b", how => 1); end architecture;
entity resolver8_hn1c is end entity;
architecture t of resolver8_hn1c is begin u: entity work.resolver8_hn1_bench generic map (name => "resolver8_hn1c", how => 2); end architecture;
entity resolver8_hn1d is end entity;
architecture t of resolver8_hn1d is begin u: entity work.resolver8_hn1_bench generic map (name => "resolver8_hn1d", how => 3); end architecture;
entity resolver8_hn1e is end entity;
architecture t of resolver8_hn1e is begin u: entity work.resolver8_hn1_bench generic map (name => "resolver8_hn1e", how => 4); end architecture;
entity resolver8_hn1f is end entity;
architecture t of resolver8_hn1f is begin u: entity work.resolver8_hn1_bench generic map (name => "resolver8_hn1f", how => 5); end architecture;

------------------------------------------------------------------------
-- A wire that holds itself on has its feed handed from one gate to another
-- in one cycle, and in that cycle a short between two wires that nothing
-- drives is put in or taken out: it stays on.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver8_hn2_bench is
    generic (name : string := "resolver8_hn2"; how : natural := 0);
end entity;

architecture t of resolver8_hn2_bench is
    signal s1, s2, c1, c2, p, q, z1, z2, y1, y2, zero : std_logic;
    signal nq, np : natural := 0;
begin
    sp1: entity sv2vhdl.sv_tranif1 port map (a => s1, b => p, ctrl => c1);
    sp2: entity sv2vhdl.sv_tranif1 port map (a => s2, b => p, ctrl => c2);
    sl:  entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sc1: entity sv2vhdl.sv_tranif1 port map (a => c1, b => p, ctrl => zero);
    sc2: entity sv2vhdl.sv_tranif1 port map (a => c2, b => p, ctrl => zero);
    sz:  entity sv2vhdl.sv_tranif1 port map (a => z1, b => p, ctrl => zero);
    q <= 'L';
    zero <= '0';

    process (q)
    begin
        if now > 1500 ps then
            report "SAY  " & name & ": event on q: " & std_logic'image(q) & ", the value before it "
                & std_logic'image(q'last_value);
            nq <= nq + 1;
        end if;
    end process;

    process (p)
    begin
        if now > 1500 ps then
            report "SAY  " & name & ": event on p: " & std_logic'image(p) & ", the value before it "
                & std_logic'image(p'last_value);
            np <= np + 1;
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
            return "s1 " & std_logic'image(s1) & " c1 " & std_logic'image(c1) & " s2 " & std_logic'image(s2)
                & " c2 " & std_logic'image(c2) & " p " & std_logic'image(p) & " q " & std_logic'image(q);
        end function;
        constant pa : string := "." & name & ".u.";
    begin
        s1 <= '1'; s2 <= '1'; c1 <= '1'; c2 <= '0'; q <= '1';
        if how = 2 then
            did := sv_net_short(pa & "z1", pa & "z2");
        end if;
        wait for 1 ns;
        say(p = '1' and q = '1', name & ": p fed from s1, q driven 1: " & allv);
        q <= 'Z';
        wait for 1 ns;
        say(p = '1' and q = '1', name & ": q let go: the latch holds itself on: " & allv);

        -- in one cycle: the feed of p is handed over from s1 to s2, and s1 goes to 0
        c1 <= '0'; c2 <= '1'; s1 <= '0';
        case how is
            when 0 => null;
            when 1 => did := sv_net_short(pa & "z1", pa & "z2");
            when 2 => did := sv_net_short(pa & "z1", pa & "z2", false);
            when others => did := sv_net_short(pa & "y1", pa & "y2");
        end case;
        wait for 1 ns;
        say(p = '1' and q = '1', name & ": the feed handed over in one cycle: p stays at 1, the latch stays on: "
            & allv);
        say(nq = 0 and np = 0, name & ": p and q stay at '1': " & natural'image(np) & " event(s) on p, "
            & natural'image(nq) & " on q");
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver8_hn2a is end entity;
architecture t of resolver8_hn2a is begin u: entity work.resolver8_hn2_bench generic map (name => "resolver8_hn2a", how => 0); end architecture;
entity resolver8_hn2b is end entity;
architecture t of resolver8_hn2b is begin u: entity work.resolver8_hn2_bench generic map (name => "resolver8_hn2b", how => 1); end architecture;
entity resolver8_hn2c is end entity;
architecture t of resolver8_hn2c is begin u: entity work.resolver8_hn2_bench generic map (name => "resolver8_hn2c", how => 2); end architecture;
entity resolver8_hn2d is end entity;
architecture t of resolver8_hn2d is begin u: entity work.resolver8_hn2_bench generic map (name => "resolver8_hn2d", how => 3); end architecture;

------------------------------------------------------------------------
-- A short brings a value to a pass gate in the very cycle in which the
-- gate is shut: the value does not pass, and the latch behind the gate
-- stays off.  (The wire with the value is one that the solver has had
-- from the start -- a switch is on it: what is on it is on the gate's wire
-- as soon as the short is there.)  With the gate open the same short sets
-- the latch.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver8_pkg.all;

entity resolver8_shortv is end entity;

architecture test of resolver8_shortv is
    signal r, c, q, p, v, zero : std_logic;
    signal nq : natural := 0;
    shared variable t : tally;
begin
    sa: entity sv2vhdl.sv_tranif1 port map (a => r, b => q, ctrl => c);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sc: entity sv2vhdl.sv_tranif1 port map (a => c, b => p, ctrl => zero);
    sv: entity sv2vhdl.sv_tranif1 port map (a => v, b => p, ctrl => zero);
    p <= '1';
    q <= 'L';
    v <= '1';
    zero <= '0';

    process (q)
    begin
        if now > 0 ns then
            nq <= nq + 1;
        end if;
    end process;

    process
        variable ok : boolean;
        impure function allv return string is
        begin
            return chr(r) & chr(c) & chr(q) & chr(v) & " " & natural'image(nq);
        end function;
    begin
        c <= '1';
        r <= 'Z';
        wait for 1 ns;
        t.check(allv = "L1L1 0", "shortv: the gate open, nothing on its wire: " & allv);
        -- the gate is shut as the short brings the 1
        c <= '0';
        ok := sv_net_short(".resolver8_shortv.r", ".resolver8_shortv.v");
        wait for 1 ns;
        t.check(allv = "10L1 0", "shortv: shut as the short comes: " & allv);
        -- the short goes as the gate opens
        c <= '1';
        ok := sv_net_short(".resolver8_shortv.r", ".resolver8_shortv.v", false);
        wait for 1 ns;
        t.check(allv = "L1L1 0", "shortv: open as the short goes: " & allv);
        -- the gate open, and the short: the 1 passes, the latch keeps it
        ok := sv_net_short(".resolver8_shortv.r", ".resolver8_shortv.v");
        wait for 1 ns;
        t.check(allv = "1111 1", "shortv: the short with the gate open: " & allv);
        c <= '0';
        ok := sv_net_short(".resolver8_shortv.r", ".resolver8_shortv.v", false);
        wait for 1 ns;
        t.check(allv = "Z011 1", "shortv: the latch holds: " & allv);
        t.done("a short and a gate in one cycle");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- Two plain switches from the two ends of a wire to a wire in the middle,
-- and a short between the two ends that goes.  The end that has no driver
-- of its own keeps the value of the other end -- through the short, and
-- when that is gone through the two switches: it is at no time at its own
-- pull, and the gate that it would turn on with a 0 stays off.  (The latch
-- behind that gate would keep what the gate passed.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver8_pkg.all;

entity resolver8_parallel is end entity;

architecture test of resolver8_parallel is
    signal a, b, mid, p, q, zero : std_logic;
    signal nq, na : natural := 0;
    shared variable t : tally;
begin
    t1: entity sv2vhdl.sv_tran port map (a => a, b => mid);
    t2: entity sv2vhdl.sv_tran port map (a => mid, b => b);
    g:  entity sv2vhdl.sv_tranif0 port map (a => p, b => q, ctrl => a);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sj: entity sv2vhdl.sv_tranif1 port map (a => a, b => p, ctrl => zero);
    a <= 'L';
    p <= '1';
    q <= 'L';
    zero <= '0';

    process (q)
    begin
        if now > 0 ns then
            nq <= nq + 1;
        end if;
    end process;

    process (a)
    begin
        if now > 0 ns then
            na <= na + 1;
        end if;
    end process;

    process
        variable ok : boolean;
        impure function allv return string is
        begin
            return chr(a) & chr(mid) & chr(b) & chr(q) & " " & natural'image(na)
                & " " & natural'image(nq);
        end function;
    begin
        b <= '1';
        ok := sv_net_short(".resolver8_parallel.a", ".resolver8_parallel.b");
        wait for 1 ns;
        t.check(allv = "111L 0 0", "parallel: the two ends one wire: " & allv);
        -- the short goes, and nothing else
        ok := sv_net_short(".resolver8_parallel.a", ".resolver8_parallel.b", false);
        wait for 1 ns;
        t.check(allv = "111L 0 0", "parallel: the short gone: " & allv);
        -- ... and comes back, and goes again
        ok := sv_net_short(".resolver8_parallel.a", ".resolver8_parallel.b");
        wait for 1 ns;
        ok := sv_net_short(".resolver8_parallel.a", ".resolver8_parallel.b", false);
        wait for 1 ns;
        t.check(allv = "111L 0 0", "parallel: put in and taken out again: " & allv);
        -- (the gate and the latch are what they are said to be: the driver
        -- of the other end lets go)
        b <= 'Z';
        wait for 1 ns;
        t.check(allv = "LLL1 1 1", "parallel: the driver lets go: " & allv);
        b <= '1';
        wait for 1 ns;
        t.check(allv = "1111 2 1", "parallel: the latch holds: " & allv);
        t.done("switches beside a short that goes");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A wire that holds itself at a weak 0 (a switch of the behavioral kind
-- that its own wire turns on makes a weak 0 of nothing while it is off),
-- and beside it a switch whose control nothing drives: that one passes an
-- unknown of the weak 0 to the wire behind it.  A short across it: the two
-- wires are one, at the weak 0 -- the switch is nothing, from the cycle in
-- which the short is there.  The short gone: the first wire is at its weak
-- 0 as it was, the other at the unknown again -- the switch does not make
-- an unknown of the first wire's own value for the first wire.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver8_pkg.all;

entity resolver8_shortacross is end entity;

architecture test of resolver8_shortacross is
    signal w0, w1, w2, pz : std_logic;
    shared variable t : tally;
begin
    s2: entity sv2vhdl.sv_tranif1(behavioral) port map (a => w0, b => w1, ctrl => w1);
    s3: entity sv2vhdl.sv_tranif0 port map (a => w1, b => w2, ctrl => pz);

    process
        variable ok : boolean;
        impure function allv return string is
        begin
            return chr(w0) & chr(w1) & chr(w2);
        end function;
    begin
        w1 <= 'L';
        wait for 1 ns;
        w1 <= 'Z';
        wait for 1 ns;
        t.check(allv = "LLZ", "shortacross: the wire holds itself: " & allv);
        ok := sv_net_short(".resolver8_shortacross.w1", ".resolver8_shortacross.w2");
        wait for 1 ns;
        t.check(allv = "LLL", "shortacross: the short across the switch: " & allv);
        ok := sv_net_short(".resolver8_shortacross.w1", ".resolver8_shortacross.w2", false);
        wait for 1 ns;
        t.check(allv = "LLZ", "shortacross: the short gone: " & allv);
        t.done("a short across a switch with an unknown control");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- An unknown that only holds itself up on one wire -- a switch that its
-- own wire turns on, with nothing on the wire -- is not carried to another
-- wire by a short: the wire that is joined to it has a switch of its own
-- that is on, and the two are at what that switch passes.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver8_pkg.all;

entity resolver8_shortunk is end entity;

architecture test of resolver8_shortunk is
    signal w0, w1, w2 : std_logic;
    shared variable t : tally;
begin
    s0: entity sv2vhdl.sv_rtranif0 port map (a => w0, b => w2, ctrl => w2);
    s1: entity sv2vhdl.sv_tranif0 port map (a => w0, b => w1, ctrl => w1);
    w0 <= 'L';

    process
        variable ok : boolean;
        impure function allv return string is
        begin
            return chr(w0) & chr(w1) & chr(w2);
        end function;
    begin
        ok := sv_net_short(".resolver8_shortunk.w0", ".resolver8_shortunk.w2");
        wait for 1 ns;
        t.check(allv = "LZL", "shortunk: w2 with w0, w1 not known: " & allv);
        ok := sv_net_short(".resolver8_shortunk.w1", ".resolver8_shortunk.w2");
        ok := sv_net_short(".resolver8_shortunk.w0", ".resolver8_shortunk.w2", false);
        wait for 1 ns;
        t.check(allv = "LLL", "shortunk: w2 from w0 to w1 in one cycle: " & allv);
        ok := sv_net_short(".resolver8_shortunk.w1", ".resolver8_shortunk.w2", false);
        wait for 1 ns;
        t.check(allv = "LLL", "shortunk: the short gone: " & allv);
        t.done("an unknown and a short");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- The start of the simulation with a short in the design: the switches
-- have not been looked at, and what their ends say is nothing.  The lot is
-- looked at once with its controls at what their signals have -- so the
-- wire that turns its own switches on keeps the weak 0 that it starts
-- with, and is at the pull of the shorted pair in the first cycle.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use work.resolver8_pkg.all;

entity resolver8_aliasinit is end entity;

architecture test of resolver8_aliasinit is
    signal w0, w1, w2 : std_logic;
    shared variable t : tally;
begin
    s2: entity sv2vhdl.sv_tranif1(behavioral) port map (a => w2, b => w0, ctrl => w2);
    s5: entity sv2vhdl.sv_tranif0(behavioral) port map (a => w1, b => w2, ctrl => w2);
    a0: entity sv2vhdl.sv_alias port map (a => w1, b => w0);
    w0 <= 'H';
    w1 <= 'H';

    process
        impure function allv return string is
        begin
            return chr(w0) & chr(w1) & chr(w2);
        end function;
    begin
        wait for 1 ns;
        t.check(allv = "HHH", "aliasinit: the first step: " & allv);
        t.done("the start, with a short in the design");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A ring of plain switches, and a driven wire that a short joins to one
-- wire of the ring; a pass gate that another wire of the ring turns on,
-- with a latch behind it.  The short goes in the cycle in which the gate's
-- data comes: what the wire that is gone said is on the ring no more, at
-- once -- it does not go on round the ring and hold the gate open -- and
-- the latch stays off.  With the short back the ring is at the wire's
-- value again, and the data passes.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver8_pkg.all;

entity resolver8_ringcut is end entity;

architecture test of resolver8_ringcut is
    signal a, b, c, x, d, q, p, zero : std_logic;
    shared variable t : tally;
begin
    ra: entity sv2vhdl.sv_tran port map (a => a, b => b);
    rb: entity sv2vhdl.sv_tran port map (a => b, b => c);
    rc: entity sv2vhdl.sv_tran port map (a => c, b => a);
    g:  entity sv2vhdl.sv_tranif1 port map (a => d, b => q, ctrl => c);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    sj: entity sv2vhdl.sv_tranif1 port map (a => p, b => b, ctrl => zero);
    b <= 'L';
    p <= '1';
    q <= 'L';
    zero <= '0';

    process
        variable ok : boolean;
        impure function allv return string is
        begin
            return chr(a) & chr(b) & chr(c) & chr(x) & " " & chr(q);
        end function;
    begin
        x <= '1';
        d <= '0';
        ok := sv_net_short(".resolver8_ringcut.x", ".resolver8_ringcut.a");
        wait for 1 ns;
        t.check(allv = "1111 0", "ringcut: the driven wire shorted to the ring: " & allv);
        ok := sv_net_short(".resolver8_ringcut.x", ".resolver8_ringcut.a", false);
        d <= '1';
        wait for 1 ns;
        t.check(allv = "LLL1 L", "ringcut: the short gone as the data comes: " & allv);
        ok := sv_net_short(".resolver8_ringcut.x", ".resolver8_ringcut.a");
        wait for 1 ns;
        t.check(allv = "1111 1", "ringcut: the short back: " & allv);
        x <= '0';
        wait for 1 ns;
        t.check(allv = "0000 1", "ringcut: the wire driven 0, the latch holds: " & allv);
        t.done("a driven wire cut off a ring");
        wait;
    end process;
end architecture;

------------------------------------------------------------------------
-- A triangle of gated switches, two of them turned over by a plain signal
-- in one cycle; the third holds its wire at 0 once the wire has been at 0.
-- A short between a wire of the triangle and a plain wire that nothing
-- drives is taken out in that cycle: nothing that was said on the wire's
-- net is gone with it, the ring is not solved from nothing for it, and the
-- lot comes to what it comes to without the short.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver8_pkg.all;

entity resolver8_ringfloat is end entity;

architecture test of resolver8_ringfloat is
    signal w3, w4, w5, c1, y : std_logic;
    shared variable t : tally;
begin
    s4: entity sv2vhdl.sv_tranif0 port map (a => w3, b => w5, ctrl => c1);
    s3: entity sv2vhdl.sv_tranif1 port map (a => w4, b => w3, ctrl => c1);
    s5: entity sv2vhdl.sv_rtranif0 port map (a => w5, b => w4, ctrl => w4);
    w5 <= '0';
    w3 <= 'H';

    process
        variable ok : boolean;
        impure function allv return string is
        begin
            return chr(w3) & chr(w4) & chr(w5);
        end function;
    begin
        c1 <= '0';
        ok := sv_net_short(".resolver8_ringfloat.w3", ".resolver8_ringfloat.y");
        wait for 1 ns;
        t.check(allv = "0Z0", "ringfloat: the first switch on: " & allv);
        c1 <= '1';
        ok := sv_net_short(".resolver8_ringfloat.w3", ".resolver8_ringfloat.y", false);
        wait for 1 ns;
        t.check(allv = "WL0", "ringfloat: turned over as the short goes: " & allv);
        t.done("a short to a wire that nothing drives, off a ring");
        wait;
    end process;
end architecture;
EOF

nvc --std=2040 -a test.vhd

# A top with the plugin: it has to say PASSED once, and nothing may be
# wrong, warned of, declined or left to a process
run() {
  nvc --std=2040 -e resolver8_$1
  nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver8_$1 \
    >$1.txt 2>&1 || { cat $1.txt; exit 1; }
  grep "kernel solver\|kernel declined\|PASSED\|FAILED\|WRONG\|Warning\|in a ring" $1.txt
  [ $(grep -c "PASSED" $1.txt) = 1 ]
  if grep -q "FAILED\|WRONG\|Warning: \|kernel declined" $1.txt; then
    exit 1
  fi
}

# Shorts that change in the cycle of another change, beside and across
# switches; an unknown and a short; the start with a short in the design
for t in hn1a hn1b hn1c hn1d hn1e hn1f hn2a hn2b hn2c hn2d shortv parallel \
         shortacross shortunk aliasinit ringcut ringfloat; do
  run $t
done
