set -xe

pwd
which nvc

# Regression for the sv2vhdl resolver plugin and the kernel's net solver:
# rings and shorts in lots of switches that control each other -- where
# the drivers of a cycle turn a switch of a ring, and where a short goes
# beside what else changes.
#
# resolver9_hr2*: a gate in a ring whose control is a wire of the ring goes
# by that wire's value of the cycle: what shuts it does not pass it.
# resolver9_hr1*: a switch in a ring that holds itself on stays on when
# another wire of the ring changes.  resolver9_hp1*: a switch out of a ring
# does not pass while the ring is solved.  resolver9_hs1*: a short across
# or beside a plain switch that goes as the wire's driver lets go leaves
# the wire at what is left on it at once.  resolver9_ht1*, hy1*: a short
# elsewhere in the design, or on a stub of the lot, changes nothing of
# what a lot with a ring comes to.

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

package resolver9_pkg is
    type tally is protected
        procedure check (ok : boolean; what : string);
        procedure done (name : string);
    end protected;

    function chr (v : std_logic) return character;
end package;

package body resolver9_pkg is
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
-- A gate IN a ring that a wire of the ring turns on, and that wire's own
-- driver has another value: the gate goes by that value in the cycle, and
-- does not pass with the control that it had -- the value that shuts it does
-- not pass it, and the latch behind it stays off.  (With a row for the ring,
-- and with the gate out of the ring, likewise.)
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver9_hr2_bench is
    generic (name : string := "resolver9_hr2"; how : natural := 0);
end entity;

architecture t of resolver9_hr2_bench is
    signal d, q, p, m, c, zero : std_logic;
    signal nq : natural := 0;
begin
    g01: if how = 0 or how = 1 generate
        sa: entity sv2vhdl.sv_tranif0 port map (a => d, b => q, ctrl => d);
    end generate;
    g23: if how = 2 or how = 3 generate
        sa: entity sv2vhdl.sv_tranif1 port map (a => d, b => q, ctrl => c);
        sc1: entity sv2vhdl.sv_tranif1 port map (a => c, b => q, ctrl => zero);
    end generate;
    g2: if how = 2 generate
        sc2: entity sv2vhdl.sv_tranif1 port map (a => c, b => d, ctrl => zero);
    end generate;
    g4: if how = 4 generate
        sa: entity sv2vhdl.sv_tranif1 port map (a => d, b => q, ctrl => d);
        sl: entity sv2vhdl.sv_tranif0 port map (a => p, b => q, ctrl => q);
        q <= 'H';
        p <= '0';
    end generate;
    gn4: if how /= 4 generate
        sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
        q <= 'L';
        p <= '1';
    end generate;
    sz: entity sv2vhdl.sv_tranif1 port map (a => q, b => m, ctrl => zero);
    gy: if how /= 1 generate
        sy: entity sv2vhdl.sv_tranif1 port map (a => m, b => d, ctrl => zero);
    end generate;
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
            return "d " & std_logic'image(d) & " q " & std_logic'image(q) & " p " & std_logic'image(p);
        end function;
    begin
        if how = 4 then
            d <= '1';
            wait for 1 ns;
            say(d = '1' and q = '1', name & ": d driven 1: the gate is on, q at 1, the latch (of 0) off: " & allv);
            d <= '0';
            wait for 1 ns;
            say(d = '0' and q = 'H', name & ": d driven 0: the gate is shut by d itself, q at its own 'H': " & allv);
            say(nq = 1, name & ": one event on q (1 -> H): " & natural'image(nq));
        else
            d <= '0'; c <= '1';
            wait for 1 ns;
            say(d = '0' and q = '0', name & ": d driven 0: the gate is on, q at 0, the latch off: " & allv);
            d <= '1'; c <= '0';
            wait for 1 ns;
            say(d = '1' and q = 'L', name & ": d driven 1: the gate is shut in that cycle, q at its own 'L': " & allv);
            say(nq = 1, name & ": one event on q (0 -> L): " & natural'image(nq));
        end if;
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver9_hr2a is end entity;
architecture t of resolver9_hr2a is begin u: entity work.resolver9_hr2_bench generic map (name => "resolver9_hr2a", how => 0); end architecture;
entity resolver9_hr2b is end entity;
architecture t of resolver9_hr2b is begin u: entity work.resolver9_hr2_bench generic map (name => "resolver9_hr2b", how => 1); end architecture;
entity resolver9_hr2c is end entity;
architecture t of resolver9_hr2c is begin u: entity work.resolver9_hr2_bench generic map (name => "resolver9_hr2c", how => 2); end architecture;
entity resolver9_hr2d is end entity;
architecture t of resolver9_hr2d is begin u: entity work.resolver9_hr2_bench generic map (name => "resolver9_hr2d", how => 3); end architecture;
entity resolver9_hr2e is end entity;
architecture t of resolver9_hr2e is begin u: entity work.resolver9_hr2_bench generic map (name => "resolver9_hr2e", how => 4); end architecture;

------------------------------------------------------------------------
-- A switch in a ring that holds itself on, its control known: it stays on
-- when another wire of the ring has another value, and its wire is not
-- unknown for it.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver9_hr1_bench is
    generic (name : string := "resolver9_hr1"; how : natural := 0);
end entity;

architecture t of resolver9_hr1_bench is
    signal w0, w1, w2, zero : std_logic;
    signal n1 : natural := 0;
begin
    s2: entity sv2vhdl.sv_tranif0 port map (a => w0, b => w1, ctrl => w1);
    s0: entity sv2vhdl.sv_tranif0 port map (a => w1, b => w2, ctrl => w2);
    g0: if how = 0 generate
        s1: entity sv2vhdl.sv_tranif1 port map (a => w2, b => w0, ctrl => w1);
    end generate;
    g2: if how >= 2 generate
        s1: entity sv2vhdl.sv_tranif1 port map (a => w2, b => w0, ctrl => zero);
    end generate;
    g3: if how = 3 generate
        w1 <= 'H';
    end generate;
    w0 <= '0';
    zero <= '0';

    process (w1)
    begin
        if now > 0 ns then
            report "SAY  " & name & ": event on w1: " & std_logic'image(w1) & ", the value before it "
                & std_logic'image(w1'last_value);
            n1 <= n1 + 1;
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
            return "w0 " & std_logic'image(w0) & " w1 " & std_logic'image(w1) & " w2 " & std_logic'image(w2);
        end function;
    begin
        w2 <= '0';
        wait for 1 ns;
        say(w0 = '0' and w1 = '0' and w2 = '0', name & ": w2 driven 0: all at 0, s2 holds w1: " & allv);
        w2 <= '1';
        wait for 1 ns;
        say(w0 = '0' and w1 = '0' and w2 = '1',
            name & ": w2 driven 1: s0 is shut by its own wire, w1 stays at 0 through s2: " & allv);
        say(n1 = 0, name & ": w1 stays: " & natural'image(n1) & " event(s) on it");
        w2 <= '0';
        wait for 1 ns;
        say(w0 = '0' and w1 = '0' and w2 = '0', name & ": w2 driven 0 again: " & allv);
        w2 <= '1';
        wait for 1 ns;
        say(w0 = '0' and w1 = '0' and w2 = '1', name & ": w2 driven 1 again: " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver9_hr1a is end entity;
architecture t of resolver9_hr1a is begin u: entity work.resolver9_hr1_bench generic map (name => "resolver9_hr1a", how => 0); end architecture;
entity resolver9_hr1b is end entity;
architecture t of resolver9_hr1b is begin u: entity work.resolver9_hr1_bench generic map (name => "resolver9_hr1b", how => 1); end architecture;
entity resolver9_hr1c is end entity;
architecture t of resolver9_hr1c is begin u: entity work.resolver9_hr1_bench generic map (name => "resolver9_hr1c", how => 2); end architecture;
entity resolver9_hr1d is end entity;
architecture t of resolver9_hr1d is begin u: entity work.resolver9_hr1_bench generic map (name => "resolver9_hr1d", how => 3); end architecture;

------------------------------------------------------------------------
-- A switch OUT of a ring, shut by a wire of the ring whose driver lets go
-- as the switch's data comes: while the ring is solved from nothing only the
-- switches of the ring are looked at, and the switch out of it does not pass
-- with its control as it was -- the latch behind it stays off.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver9_hp1_bench is
    generic (name : string := "resolver9_hp1"; how : natural := 0);
end entity;

architecture t of resolver9_hp1_bench is
    signal r0, r1, r2, q, p : std_logic;
begin
    t1: entity sv2vhdl.sv_tran port map (a => r0, b => r1);
    t2: entity sv2vhdl.sv_tran port map (a => r1, b => r2);
    g3: if how = 0 generate
        t3: entity sv2vhdl.sv_tran port map (a => r2, b => r0);
    end generate;
    g: entity sv2vhdl.sv_tranif1 port map (a => r2, b => q, ctrl => r1);
    sl: entity sv2vhdl.sv_tranif0 port map (a => p, b => q, ctrl => q);
    p <= '0';
    q <= 'H';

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
                & " q " & std_logic'image(q);
        end function;
    begin
        r0 <= '1';
        wait for 1 ns;
        say(r2 = '1' and q = '1', name & ": the ring driven 1: g on, q at 1: " & allv);
        r0 <= '0';
        wait for 1 ns;
        say(r2 = '0' and r1 = '0' and q = 'H', name & ": the ring driven 0: g is shut, q at its own 'H': " & allv);
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver9_hp1a is end entity;
architecture t of resolver9_hp1a is begin u: entity work.resolver9_hp1_bench generic map (name => "resolver9_hp1a", how => 0); end architecture;
entity resolver9_hp1b is end entity;
architecture t of resolver9_hp1b is begin u: entity work.resolver9_hp1_bench generic map (name => "resolver9_hp1b", how => 1); end architecture;

------------------------------------------------------------------------
-- A short across a plain switch (or beside two) is taken out in the cycle
-- in which the wire's own driver lets go and the data of a gate comes that
-- the wire turns on: the wire is at what is left on it at once -- the switch
-- is given what it would have said had the short not been there, which is
-- nothing of the wire's own -- and the gate is shut as its data comes.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver9_hs1_bench is
    generic (name : string := "resolver9_hs1"; how : natural := 0);
end entity;

architecture t of resolver9_hs1_bench is
    signal x, y, d, q, p, zero : std_logic;
    signal nq : natural := 0;
    signal tick : bit := '0';
begin
    s: entity sv2vhdl.sv_tran port map (a => x, b => y);
    ga: entity sv2vhdl.sv_tranif1 port map (a => d, b => q, ctrl => x);
    sj: entity sv2vhdl.sv_tranif1 port map (a => x, b => p, ctrl => zero);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    x <= 'L';
    p <= '1';
    q <= 'L';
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
            return "x " & std_logic'image(x) & " y " & std_logic'image(y)
                & " d " & std_logic'image(d) & " q " & std_logic'image(q);
        end function;
        constant pa : string := "." & name & ".u.";
    begin
        d <= 'Z';
        x <= '1';
        wait for 1 ns;
        say(q = 'L' and x = '1' and y = '1', name & ": x driven 1, d not driven: the gate on, the latch off: " & allv);
        if how = 1 or how = 2 or how = 3 then
            did := sv_net_short(pa & "x", pa & "y");
        end if;
        wait for 1 ns;
        say(q = 'L' and x = '1' and y = '1', name & ": with the short (if any): as it was: " & allv);

        -- in one cycle: the driver lets go, the gate shuts as the 1 comes; and the short goes
        if how = 1 then
            did := sv_net_short(pa & "x", pa & "y", false);
        elsif how = 3 then
            did := sv_net_short(pa & "x", pa & "y", false);
            tick <= not tick; wait on tick;
        end if;
        x <= 'Z';
        d <= '1';
        wait for 1 ns;
        say(q = 'L' and d = '1' and x = 'L' and y = 'L',
            name & ": x's driver let go and d driven 1 in one cycle: the gate is shut, q stays 'L': " & allv);
        say(nq = 0, name & ": q stays at 'L': " & natural'image(nq) & " event(s) on it");
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver9_hs1_beside is
    generic (name : string := "resolver9_hs1"; how : natural := 0);
end entity;

architecture t of resolver9_hs1_beside is
    signal m, y, y2, d, q, p, zero : std_logic;
    signal nq : natural := 0;
begin
    s: entity sv2vhdl.sv_tran port map (a => m, b => y);
    s2: entity sv2vhdl.sv_tran port map (a => m, b => y2);
    ga: entity sv2vhdl.sv_tranif1 port map (a => d, b => q, ctrl => y);
    sj: entity sv2vhdl.sv_tranif1 port map (a => y, b => p, ctrl => zero);
    sl: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => q);
    y <= 'L';
    p <= '1';
    q <= 'L';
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
            return "m " & std_logic'image(m) & " y " & std_logic'image(y) & " y2 " & std_logic'image(y2)
                & " d " & std_logic'image(d) & " q " & std_logic'image(q);
        end function;
        constant pa : string := "." & name & ".u.";
    begin
        d <= 'Z';
        y <= '1';
        wait for 1 ns;
        say(q = 'L' and m = '1' and y = '1' and y2 = '1',
            name & ": y driven 1, d not driven: the gate on, the latch off: " & allv);
        if how = 1 then
            did := sv_net_short(pa & "y", pa & "y2");
        end if;
        wait for 1 ns;
        say(q = 'L' and m = '1' and y = '1' and y2 = '1', name & ": with the short (if any): as it was: " & allv);
        if how = 1 then
            did := sv_net_short(pa & "y", pa & "y2", false);
        end if;
        y <= 'Z';
        d <= '1';
        wait for 1 ns;
        say(q = 'L' and d = '1' and y = 'L' and y2 = 'L' and m = 'L',
            name & ": y's driver let go and d driven 1 in one cycle: the gate is shut, q stays 'L': " & allv);
        say(nq = 0, name & ": q stays at 'L': " & natural'image(nq) & " event(s) on it");
        if wrong = 0 then
            report "PASSED " & name;
        else
            report "FAILED " & name & ": " & natural'image(wrong) & " wrong";
        end if;
        wait;
    end process;
end architecture;

entity resolver9_hs1a is end entity;
architecture t of resolver9_hs1a is begin u: entity work.resolver9_hs1_bench generic map (name => "resolver9_hs1a", how => 0); end architecture;
entity resolver9_hs1b is end entity;
architecture t of resolver9_hs1b is begin u: entity work.resolver9_hs1_bench generic map (name => "resolver9_hs1b", how => 1); end architecture;
entity resolver9_hs1c is end entity;
architecture t of resolver9_hs1c is begin u: entity work.resolver9_hs1_bench generic map (name => "resolver9_hs1c", how => 2); end architecture;
entity resolver9_hs1d is end entity;
architecture t of resolver9_hs1d is begin u: entity work.resolver9_hs1_bench generic map (name => "resolver9_hs1d", how => 3); end architecture;
entity resolver9_hs1e is end entity;
architecture t of resolver9_hs1e is begin u: entity work.resolver9_hs1_beside generic map (name => "resolver9_hs1e", how => 1); end architecture;
entity resolver9_hs1f is end entity;
architecture t of resolver9_hs1f is begin u: entity work.resolver9_hs1_beside generic map (name => "resolver9_hs1f", how => 0); end architecture;

------------------------------------------------------------------------
-- A triangle of gated switches, two of them turned over by a plain signal
-- in one cycle; the third holds its wire at 0 once the wire has been at 0.
-- What the lot comes to is the same with a short between two plain wires
-- elsewhere in the design -- put in before, put in and taken out again, put
-- in in that cycle -- and with a short on a stub of the lot itself, as
-- without any.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;

entity resolver9_ht1_bench is
    generic (name : string := "resolver9_ht1"; how : natural := 0);
end entity;

architecture t of resolver9_ht1_bench is
    signal w3, w4, w5, c1, y1, y2, z1, z2, zero : std_logic;
begin
    s4: entity sv2vhdl.sv_tranif0 port map (a => w3, b => w5, ctrl => c1);
    s3: entity sv2vhdl.sv_tranif1 port map (a => w4, b => w3, ctrl => c1);
    s5: entity sv2vhdl.sv_rtranif0 port map (a => w5, b => w4, ctrl => w4);
    w5 <= '0';
    w3 <= 'H';
    gz: if how >= 4 generate
        sz: entity sv2vhdl.sv_tranif1 port map (a => z1, b => w5, ctrl => zero);
        zero <= '0';
    end generate;

    process
        variable did : boolean;
        constant pa : string := "." & name & ".u.";
        impure function allv return string is
        begin
            return "w3 " & std_logic'image(w3) & " w4 " & std_logic'image(w4) & " w5 " & std_logic'image(w5);
        end function;
    begin
        c1 <= '0';
        wait for 500 ps;
        if how = 1 or how = 2 then
            did := sv_net_short(pa & "y1", pa & "y2");
        elsif how = 5 then
            did := sv_net_short(pa & "z1", pa & "z2");
        end if;
        wait for 250 ps;
        if how = 2 then
            did := sv_net_short(pa & "y1", pa & "y2", false);
        end if;
        wait for 250 ps;
        report "SAY  " & name & ": c1 at 0: " & allv;
        c1 <= '1';
        if how = 3 then
            did := sv_net_short(pa & "y1", pa & "y2");
        elsif how = 4 then
            did := sv_net_short(pa & "z1", pa & "z2");
        end if;
        wait for 1 ns;
        report "SAY  " & name & ": c1 at 1 (s4 shut, s3 open): " & allv;
        wait;
    end process;
end architecture;

entity resolver9_ht1a is end entity;
architecture t of resolver9_ht1a is begin u: entity work.resolver9_ht1_bench generic map (name => "resolver9_ht1a", how => 0); end architecture;
entity resolver9_ht1b is end entity;
architecture t of resolver9_ht1b is begin u: entity work.resolver9_ht1_bench generic map (name => "resolver9_ht1b", how => 1); end architecture;
entity resolver9_ht1c is end entity;
architecture t of resolver9_ht1c is begin u: entity work.resolver9_ht1_bench generic map (name => "resolver9_ht1c", how => 2); end architecture;
entity resolver9_ht1d is end entity;
architecture t of resolver9_ht1d is begin u: entity work.resolver9_ht1_bench generic map (name => "resolver9_ht1d", how => 3); end architecture;
entity resolver9_ht1e is end entity;
architecture t of resolver9_ht1e is begin u: entity work.resolver9_ht1_bench generic map (name => "resolver9_ht1e", how => 4); end architecture;
entity resolver9_ht1f is end entity;
architecture t of resolver9_ht1f is begin u: entity work.resolver9_ht1_bench generic map (name => "resolver9_ht1f", how => 5); end architecture;
entity resolver9_ht1g is end entity;
architecture t of resolver9_ht1g is begin u: entity work.resolver9_ht1_bench generic map (name => "resolver9_ht1g", how => 6); end architecture;

------------------------------------------------------------------------
-- The third step of the design "sync" (the sixth of these tests), with its
-- short taken out in the cycle of
-- the other changes, a delta cycle before them, and never put in: the lot
-- of the other triangle comes to the same.
library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
use work.resolver9_pkg.all;

entity resolver9_hy1_bench is
    generic (name : string := "resolver9_hy1"; how : natural := 0);
end entity;

architecture test of resolver9_hy1_bench is
    signal w0, w1, w2, w3, w4, w5, p0, c0, c1 : std_logic;
    signal sub : integer := -1;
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
        constant pa : string := "." & name & ".u.";
        impure function allv return string is
        begin
            return chr(w0) & chr(w1) & chr(w2) & chr(w3) & chr(w4) & chr(w5) & chr(p0);
        end function;
    begin
        w0 <= 'Z'; w1 <= '1'; w2 <= '1'; w3 <= 'W'; w5 <= 'L'; p0 <= 'L'; c0 <= '1'; c1 <= 'W';
        sub <= 0; wait on sub;
        wait for 1 ns;
        report "SAY  " & name & ": the first step: " & allv;
        w1 <= 'X'; w3 <= 'H';
        ok := sv_net_short(pa & "w4", pa & "w5", false);
        sub <= 1; wait on sub;
        c0 <= '-';
        if how /= 2 then
            ok := sv_net_short(pa & "p0", pa & "w0", true);
            ok := sv_net_short(pa & "p0", pa & "w0", false);
        end if;
        sub <= 2; wait on sub;
        w2 <= 'Z'; w3 <= 'W'; p0 <= 'H';
        sub <= 3; wait on sub;
        wait for 1 ns;
        report "SAY  " & name & ": the second: " & allv;
        w1 <= 'H'; w2 <= 'W'; w0 <= '1';
        if how /= 2 then
            ok := sv_net_short(pa & "p0", pa & "w0", true);
        end if;
        sub <= 4; wait on sub;
        c1 <= '0';
        sub <= 5; wait on sub;
        wait for 1 ns;
        report "SAY  " & name & ": before the third (c1 at 0): " & allv;
        if how = 1 then
            -- the short goes, and nothing else; a delta cycle later the rest
            ok := sv_net_short(pa & "p0", pa & "w0", false);
            sub <= 6; wait on sub;
            p0 <= 'H'; c1 <= '1'; w5 <= '0'; w1 <= '1';
            sub <= 7; wait on sub;
        else
            p0 <= 'H'; c1 <= '1'; w5 <= '0'; w1 <= '1';
            if how = 0 then
                ok := sv_net_short(pa & "p0", pa & "w0", false);
            end if;
            sub <= 6; wait on sub;
        end if;
        wait for 1 ns;
        report "SAY  " & name & ": the third: " & allv & "   (w0 w1 w2 w3 w4 w5 p0)";
        wait;
    end process;
end architecture;

entity resolver9_hy1a is end entity;
architecture t of resolver9_hy1a is begin u: entity work.resolver9_hy1_bench generic map (name => "resolver9_hy1a", how => 0); end architecture;
entity resolver9_hy1b is end entity;
architecture t of resolver9_hy1b is begin u: entity work.resolver9_hy1_bench generic map (name => "resolver9_hy1b", how => 1); end architecture;
entity resolver9_hy1c is end entity;
architecture t of resolver9_hy1c is begin u: entity work.resolver9_hy1_bench generic map (name => "resolver9_hy1c", how => 2); end architecture;
EOF

nvc --std=2040 -a test.vhd

# A top with the plugin: it has to say PASSED once, and nothing may be
# wrong, warned of, declined or left to a process
run() {
  nvc --std=2040 -e resolver9_$1
  nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver9_$1 \
    >$1.txt 2>&1 || { cat $1.txt; exit 1; }
  grep "kernel solver\|kernel declined\|PASSED\|FAILED\|WRONG\|Warning\|in a ring" $1.txt
  [ $(grep -c "PASSED" $1.txt) = 1 ]
  if grep -q "FAILED\|WRONG\|Warning: \|kernel declined" $1.txt; then
    exit 1
  fi
}

# A gate in a ring and the wire of the ring that turns it on; a switch in a
# ring that holds itself on; a switch out of a ring; a short across or
# beside a plain switch that goes as the wire's driver lets go
for t in hr2a hr2b hr2c hr2d hr2e hr1a hr1b hr1c hr1d hp1a hp1b \
         hs1a hs1b hs1c hs1d hs1e hs1f; do
  run $t
done

# The same cycle with a short elsewhere in the design, or on a stub of the
# lot, as without
for t in ht1a ht1b ht1c ht1d ht1e ht1f ht1g; do
  nvc --std=2040 -e resolver9_$t
  nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver9_$t \
    >$t.txt 2>&1 || { cat $t.txt; exit 1; }
  grep "kernel solver\|SAY\|Warning\|Fatal" $t.txt
  grep -q "c1 at 1 (s4 shut, s3 open): w3 'W' w4 'L' w5 '0'" $t.txt
  if grep -q "Warning: \|Fatal\|kernel declined" $t.txt; then exit 1; fi
done

for t in hy1a hy1b hy1c; do
  nvc --std=2040 -e resolver9_$t
  nvc --std=2040 -r --stop-time=200ns --load=$plugin resolver9_$t \
    >$t.txt 2>&1 || { cat $t.txt; exit 1; }
  grep "kernel solver\|SAY\|Warning\|Fatal" $t.txt
  grep -q "the third: 111WL0H " $t.txt
  if grep -q "Warning: \|Fatal\|kernel declined" $t.txt; then exit 1; fi
done
