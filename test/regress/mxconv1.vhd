-- Two things about the sources of a signal that plain VHDL depends on:
--
--  * A port of mode inout that is mapped through conversion functions has
--    the effective value of its actual, converted, also when ANOTHER source
--    changes the actual.  (What the conversion is to was not marked as
--    having an effective value of its own, so nothing told the port: it
--    kept the value it had when it last drove.)
--
--  * A signal with several drivers of which one is connected (a guarded
--    signal, the others' guards being off) has the value of that one
--    whichever of them it is; when another one is connected later the
--    signal is resolved again.  (The kernel's short way for a signal with
--    one driver was taken for a signal with one LIVE driver, and stayed.)
--
--  * A port of mode in that is mapped through a conversion function has
--    the conversion of its actual's effective value in the cycle in which
--    that changes, also when the actual's effective value is calculated
--    apart from its driving value (the actual has a port of mode inout as
--    well).  (The conversion ran with the driving values, on the effective
--    value of the cycle before: the port was one value behind, for good.)

library ieee;
use ieee.std_logic_1164.all;

entity mxconv1_sub is
  port (io : inout bit;
        en, d : in bit;
        seen : out bit);
end entity;

architecture a of mxconv1_sub is
begin
  seen <= io;
  io <= d when en = '1' else '0';
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxconv1_conv is
  port (ok : out boolean := false);
end entity;

architecture test of mxconv1_conv is
  signal w : std_logic := 'Z';
  signal dw : std_logic := 'Z';
  signal s : bit;
  signal en, d : bit := '0';

  -- The port drives weakly, so that a driver of the wire wins
  function to_sl (b : bit) return std_logic is
  begin
    if b = '1' then
      return 'H';
    else
      return 'L';
    end if;
  end function;

  function to_b (x : std_logic) return bit is
  begin
    return to_bit(x);
  end function;
begin
  w <= dw;
  u: entity work.mxconv1_sub
    port map (to_sl(io) => to_b(w), en => en, d => d, seen => s);

  check: process
    procedure expect (what : string; got_w : std_logic; got_s : bit;
                      want_w : std_logic; want_s : bit) is
    begin
      assert got_w = want_w and got_s = want_s
        report what & ": w = " & to_string(got_w) & " seen inside as "
        & to_string(got_s) & ", not " & to_string(want_w) & " and "
        & to_string(want_s)
        severity failure;
    end procedure;
  begin
    wait for 1 ns;
    expect("port drives 0 weakly", w, s, 'L', '0');
    -- Another source of the actual: the port has to see it
    dw <= '1';
    wait for 1 ns;
    expect("wire driven 1", w, s, '1', '1');
    dw <= '0';
    wait for 1 ns;
    expect("wire driven 0", w, s, '0', '0');
    dw <= '1';
    wait for 1 ns;
    expect("wire driven 1 again", w, s, '1', '1');
    dw <= 'Z';
    wait for 1 ns;
    expect("wire released", w, s, 'L', '0');
    -- The port's own driver
    en <= '1';
    d <= '1';
    wait for 1 ns;
    expect("port drives 1 weakly", w, s, 'H', '1');
    dw <= '0';
    wait for 1 ns;
    expect("wire driven 0 against the port", w, s, '0', '0');
    dw <= 'Z';
    wait for 1 ns;
    expect("wire released again", w, s, 'H', '1');
    ok <= true;
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxconv1_guard is
  port (ok : out boolean := false);
end entity;

architecture test of mxconv1_guard is
  signal b : std_logic bus;
  signal r : std_logic register;
  -- (Both guards are on at first: a driver that is disconnected at time
  -- zero is another matter)
  signal g1, g2 : boolean := true;
  signal d1, d2 : std_logic := 'Z';
begin
  b1: block (g1) begin
    b <= guarded d1;
    r <= guarded d1;
  end block;
  b2: block (g2) begin
    b <= guarded d2;
    r <= guarded d2;
  end block;

  check: process
    procedure expect (what : string; want : std_logic_vector(1 to 2)) is
    begin
      assert b & r = want
        report what & ": bus and register " & to_string(b & r) & ", not "
        & to_string(want)
        severity failure;
    end procedure;
  begin
    wait for 1 ns;
    expect("both guards on, nothing driven", "ZZ");
    g2 <= false; d1 <= '1';
    wait for 1 ns;
    expect("first guard alone, 1", "11");
    d1 <= '0';
    wait for 1 ns;
    expect("first guard alone, 0", "00");
    d1 <= '1';
    g2 <= true; d2 <= '0';
    wait for 1 ns;
    expect("both guards on, 1 against 0", "XX");
    -- The second driver alone: it is not the signal's first source
    g1 <= false;
    wait for 1 ns;
    expect("second guard alone, 0", "00");
    d2 <= '1';
    wait for 1 ns;
    expect("second guard alone, 1", "11");
    d2 <= '0';
    wait for 1 ns;
    expect("second guard alone, 0 again", "00");
    g2 <= false;
    wait for 1 ns;
    expect("both guards off", "Z0");
    g2 <= true; d2 <= '1';
    wait for 1 ns;
    expect("second guard on again, 1", "11");
    -- The first driver joins it: the signal is resolved again
    g1 <= true; d1 <= '1';
    wait for 1 ns;
    expect("both guards on, 1 and 1", "11");
    d2 <= '0';
    wait for 1 ns;
    expect("both guards on, 1 against 0 again", "XX");
    d1 <= '0';
    wait for 1 ns;
    expect("both guards on, 0 and 0", "00");
    g2 <= false;
    d1 <= '1';
    wait for 1 ns;
    expect("first guard alone again, 1", "11");
    g2 <= true; d2 <= '0';
    wait for 1 ns;
    expect("second guard on once more, 1 against 0", "XX");
    ok <= true;
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

package mxconv1_pkg is
  type pair is record
    a, b : std_logic;
  end record;
  function to_pair (v : std_logic_vector(1 downto 0)) return pair;
end package;

package body mxconv1_pkg is
  function to_pair (v : std_logic_vector(1 downto 0)) return pair is
  begin
    return (a => v(1), b => v(0));
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use work.mxconv1_pkg.all;

-- The same with a port of mode in of a record type, whose elements are
-- signals of their own
entity mxconv1_rdr is
  port (k : in pair;
        io : inout std_logic_vector(1 downto 0));
end entity;

architecture a of mxconv1_rdr is
begin
  io <= "ZZ";
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- Reads a port of mode in and one of mode inout that it does not drive
entity mxconv1_rd is
  port (k : in std_logic;
        io : inout std_logic);
end entity;

architecture a of mxconv1_rd is
begin
  io <= 'Z';
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.mxconv1_pkg.all;

entity mxconv1_inport is
  port (ok : out boolean := false);
end entity;

architecture test of mxconv1_inport is
  function same (s : std_logic) return std_logic is
  begin
    return s;
  end function;

  signal w1, w2 : std_logic;
  signal w3 : std_logic_vector(1 downto 0);
  signal d : std_logic := 'Z';
  signal seen, behind : natural := 0;
begin
  w1 <= d;
  w2 <= d;
  w3 <= d & d;
  -- The actual of the port of mode in has a port of mode inout as well:
  -- behind conversions ...
  r1: entity work.mxconv1_rd port map (k => same(w1), same(io) => same(w1));
  -- ... or mapped plainly
  r2: entity work.mxconv1_rd port map (k => same(w2), io => w2);
  -- A vector to a port of a record type
  r3: entity work.mxconv1_rdr port map (k => to_pair(w3), io => w3);

  -- In the cycle in which the wires change, the ports have their value
  same_cycle: process (w1, w2, w3)
  begin
    if now > 0 ns then
      seen <= seen + 1;
      if << signal r1.k : std_logic >> /= w1
        or << signal r1.io : std_logic >> /= w1
        or << signal r2.k : std_logic >> /= w2
        or << signal r2.io : std_logic >> /= w2
        or << signal r3.k : pair >> /= to_pair(w3)
      then
        behind <= behind + 1;
      end if;
    end if;
  end process;

  check: process
  begin
    wait for 1 ns;
    d <= '1';
    wait for 1 ns;
    d <= '0';
    wait for 1 ns;
    d <= 'Z';
    wait for 1 ns;
    d <= '1';
    wait for 1 ns;
    assert seen = 4
      report "the wires changed " & integer'image(seen) & " times, not 4"
      severity failure;
    assert behind = 0
      report "a port did not have its actual's value in the cycle in which "
        & "that changed, " & integer'image(behind) & " time(s)"
      severity failure;
    assert << signal r1.k : std_logic >> = '1'
      and << signal r1.io : std_logic >> = '1'
      and << signal r2.k : std_logic >> = '1'
      and << signal r2.io : std_logic >> = '1'
      and << signal r3.k : pair >> = pair'('1', '1')
      report "the ports at the end: "
        & to_string(<< signal r1.k : std_logic >>)
        & to_string(<< signal r1.io : std_logic >>)
        & to_string(<< signal r2.k : std_logic >>)
        & to_string(<< signal r2.io : std_logic >>) & ", not 1111"
      severity failure;
    ok <= true;
    wait;
  end process;
end architecture;

entity mxconv1 is
end entity;

architecture test of mxconv1 is
  signal ok1, ok2, ok3 : boolean;
begin
  c: entity work.mxconv1_conv port map (ok => ok1);
  g: entity work.mxconv1_guard port map (ok => ok2);
  i: entity work.mxconv1_inport port map (ok => ok3);

  process
  begin
    wait for 20 ns;
    assert ok1 report "the conversion test did not end" severity failure;
    assert ok2 report "the guarded signal test did not end" severity failure;
    assert ok3 report "the in port test did not end" severity failure;
    report "PASSED";
    wait;
  end process;
end architecture;
