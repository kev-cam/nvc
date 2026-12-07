-- Mixed mode (--std=2040): which ports are sources of what they are mapped
-- to, further cases (see mxport1.vhd).  No plugin.
--
--  * The driver of a port is found however deep it is below the port, and
--    however many ports that nothing drives come before it.
--  * A signal WITHOUT a resolution function, and one whose resolution
--    function is not the identity for one source, has the value of its one
--    live source when that is not its first source: the kernel's short
--    ways for a signal with one driver are for a signal with one SOURCE.
--  * A port that nothing drives, but that is written by a deposit or
--    forced, is a source.

library ieee;
use ieee.std_logic_1164.all;

package mxport2_pkg is
  -- One source: X01Z of it; several: std_logic's, then X01Z
  function res_x01 (s : std_ulogic_vector) return std_ulogic;
  subtype x01_logic is res_x01 std_ulogic;
end package;

package body mxport2_pkg is
  function res_x01 (s : std_ulogic_vector) return std_ulogic is
  begin
    if s'length = 0 then
      return 'Z';
    elsif s'length = 1 then
      return to_x01z(s(s'low));
    else
      return to_x01z(resolved(s));
    end if;
  end function;
end package body;

------------------------------------------------------------------------
-- A driver `depth` modules below a port (no port of mode in is handed
-- down: the driver has its waveform in it)

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_self is
  port (io : inout std_logic);
end entity;

architecture a of mxport2_self is
begin
  io <= '1' after 500 ps, '0' after 1500 ps, 'Z' after 2500 ps;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_nest is
  generic (depth : natural);
  port (io : inout std_logic);
end entity;

architecture a of mxport2_nest is
begin
  leaf: if depth = 0 generate
    dr: entity work.mxport2_self port map (io => io);
  end generate;
  more: if depth > 0 generate
    u: entity work.mxport2_nest
      generic map (depth => depth - 1) port map (io => io);
  end generate;
end architecture;

------------------------------------------------------------------------
-- Many ports that nothing drives, each two modules deep, before the one
-- that is driven two modules deep

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_leaf is
  port (io : inout std_logic; seen : out std_logic);
end entity;

architecture a of mxport2_leaf is
begin
  seen <= io;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_leaf2 is
  port (io : inout std_logic; seen : out std_logic);
end entity;

architecture a of mxport2_leaf2 is
begin
  l: entity work.mxport2_leaf port map (io => io, seen => seen);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_drv is
  port (io : inout std_logic; en, d : in std_logic);
end entity;

architecture a of mxport2_drv is
begin
  io <= d when en = '1' else 'Z';
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_drv2 is
  port (io : inout std_logic; en, d : in std_logic);
end entity;

architecture a of mxport2_drv2 is
begin
  u: entity work.mxport2_drv port map (io => io, en => en, d => d);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_wide is
  generic (n : natural);
  port (io : inout std_logic; en, d : in std_logic;
        seen : out std_logic_vector(1 to n));
end entity;

architecture a of mxport2_wide is
begin
  g: for i in 1 to n generate
    l: entity work.mxport2_leaf2 port map (io => io, seen => seen(i));
  end generate;
  dr: entity work.mxport2_drv2 port map (io => io, en => en, d => d);
end architecture;

------------------------------------------------------------------------
-- A port without a resolution function: the port of a module inside that
-- nothing drives is its first source, a process its second

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_leaf_u is
  port (io : inout std_ulogic; seen : out std_ulogic);
end entity;

architecture a of mxport2_leaf_u is
begin
  seen <= io;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_proc_u is
  port (io : inout std_ulogic; en, d : in std_ulogic; seen : out std_ulogic);
end entity;

architecture a of mxport2_proc_u is
begin
  l: entity work.mxport2_leaf_u port map (io => io, seen => seen);
  io <= d when en = '1' else 'Z';
end architecture;

------------------------------------------------------------------------
-- The same with a resolution function that is not the identity for one
-- source

library ieee;
use ieee.std_logic_1164.all;
use work.mxport2_pkg.all;

entity mxport2_leaf_m is
  port (io : inout x01_logic; seen : out std_ulogic);
end entity;

architecture a of mxport2_leaf_m is
begin
  seen <= io;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.mxport2_pkg.all;

entity mxport2_proc_m is
  port (io : inout x01_logic; en, d : in std_ulogic; seen : out std_ulogic);
end entity;

architecture a of mxport2_proc_m is
begin
  l: entity work.mxport2_leaf_m port map (io => io, seen => seen);
  io <= d when en = '1' else 'Z';
end architecture;

------------------------------------------------------------------------
-- A port that is written by a deposit, and one that is forced; each also
-- a module further in

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_dep is
  port (o : out std_ulogic);
end entity;

architecture a of mxport2_dep is
begin
  process
  begin
    wait for 1 ns;
    o := '1';
    wait for 1 ns;
    o := '0';
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_dep2 is
  port (o : out std_ulogic);
end entity;

architecture a of mxport2_dep2 is
begin
  u: entity work.mxport2_dep port map (o => o);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_frc is
  port (o : out std_logic);
end entity;

architecture a of mxport2_frc is
begin
  process
  begin
    wait for 1 ns;
    o <= force '1';
    wait for 1 ns;
    o <= force '0';
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxport2_frc2 is
  port (o : out std_logic);
end entity;

architecture a of mxport2_frc2 is
begin
  u: entity work.mxport2_frc port map (o => o);
end architecture;

------------------------------------------------------------------------

library ieee;
use ieee.std_logic_1164.all;
use work.mxport2_pkg.all;

entity mxport2 is
end entity;

architecture test of mxport2 is
  constant n : natural := 70;

  signal deep8, deep20 : std_logic;
  signal ww : std_logic;
  signal ws : std_logic_vector(1 to n);
  signal wu, su : std_ulogic;
  signal wm : x01_logic;
  signal sm : std_ulogic;
  signal dep1, dep2 : std_ulogic;
  signal frc1, frc2 : std_logic;
  signal en, d : std_ulogic := '0';
begin
  d8: entity work.mxport2_nest generic map (depth => 8) port map (io => deep8);
  d20: entity work.mxport2_nest
    generic map (depth => 20) port map (io => deep20);

  wd: entity work.mxport2_wide
    generic map (n => n) port map (io => ww, en => en, d => d, seen => ws);

  uu: entity work.mxport2_proc_u
    port map (io => wu, en => en, d => d, seen => su);
  um: entity work.mxport2_proc_m
    port map (io => wm, en => en, d => d, seen => sm);

  p1: entity work.mxport2_dep port map (o => dep1);
  p2: entity work.mxport2_dep2 port map (o => dep2);
  f1: entity work.mxport2_frc port map (o => frc1);
  f2: entity work.mxport2_frc2 port map (o => frc2);

  check: process
    procedure expect (what : string; got, want : std_ulogic_vector) is
    begin
      assert got = want
        report what & ": " & to_string(got) & ", not " & to_string(want)
        severity failure;
    end procedure;

    constant ones  : std_logic_vector(1 to n) := (others => '1');
    constant zeros : std_logic_vector(1 to n) := (others => '0');
    constant zs    : std_logic_vector(1 to n) := (others => 'Z');
  begin
    -- The drivers that have their waveforms in them
    wait for 1 ns;
    expect("driver 8 and 20 modules deep", deep8 & deep20, "11");
    wait for 500 ps;
    expect("deposited and forced ports", dep1 & dep2 & frc1 & frc2, "1111");
    wait for 500 ps;
    expect("driver 8 and 20 modules deep", deep8 & deep20, "00");
    wait for 500 ps;
    expect("deposited and forced ports", dep1 & dep2 & frc1 & frc2, "0000");
    wait for 500 ps;
    expect("driver 8 and 20 modules deep, off", deep8 & deep20, "ZZ");

    -- The drivers that the test bench controls
    en <= '1';
    d <= '1';
    wait for 1 ns;
    expect("after many undriven ports", ww & ws, '1' & ones);
    expect("no resolution function", wu & su, "11");
    expect("resolution not the identity", wm & sm, "11");
    d <= 'L';
    wait for 1 ns;
    expect("no resolution function", wu & su, "LL");
    expect("resolution not the identity", wm & sm, "00");
    d <= 'H';
    wait for 1 ns;
    expect("resolution not the identity", wm & sm, "11");
    d <= '0';
    wait for 1 ns;
    expect("after many undriven ports", ww & ws, '0' & zeros);
    expect("no resolution function", wu & su, "00");
    expect("resolution not the identity", wm & sm, "00");
    en <= '0';
    wait for 1 ns;
    expect("after many undriven ports, off", ww & ws, 'Z' & zs);
    expect("no resolution function, off", wu & su, "ZZ");
    expect("resolution not the identity, off", wm & sm, "ZZ");

    report "PASSED";
    wait;
  end process;
end architecture;
