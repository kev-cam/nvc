-- A record resolved as a whole, through ports of mode inout with one
-- driver each: the resolution function sees every field of a driver's
-- transaction, not one field new and the others old
package signal38_pkg is
  type pl is record
    p : real;
    g : real;
  end record;
  type pl_vector is array (natural range <>) of pl;
  function mix (v : pl_vector) return pl;
  subtype rpl is mix pl;
end package;

package body signal38_pkg is
  function mix (v : pl_vector) return pl is
    variable g, gp : real := 0.0;
  begin
    for i in v'range loop
      g := g + v(i).g;
      gp := gp + v(i).g * v(i).p;
    end loop;
    if g = 0.0 then
      return (0.0, 0.0);
    end if;
    return (gp / g, g);
  end function;
end package body;

use work.signal38_pkg.all;

entity signal38_drv is
  generic ( t0 : time; v0, g : real );
  port ( r : inout rpl := (0.0, 0.0) );
end entity;

architecture a of signal38_drv is
begin
  process is
  begin
    r <= (v0, g) after t0;
    wait;
  end process;
end architecture;

use work.signal38_pkg.all;

entity signal38 is
end entity;

architecture test of signal38 is
  signal direct : rpl := (0.0, 0.0);
  signal ported : rpl := (0.0, 0.0);
begin
  d1: process is
  begin
    direct <= (0.2, 2.0) after 2 ns;
    wait;
  end process;

  d2: process is
  begin
    direct <= (0.1, 1.0) after 5 ns;
    wait;
  end process;

  a: entity work.signal38_drv generic map (2 ns, 0.2, 2.0) port map (ported);
  b: entity work.signal38_drv generic map (5 ns, 0.1, 1.0) port map (ported);

  check: process is
  begin
    wait for 3 ns;
    assert direct = (0.2, 2.0) report "direct at 3 ns" severity failure;
    assert ported = (0.2, 2.0) report "ported at 3 ns: ("
      & real'image(ported.p) & ", " & real'image(ported.g) & ")"
      severity failure;
    wait for 3 ns;
    assert abs (direct.p - 0.5 / 3.0) < 1.0e-12 and direct.g = 3.0
      report "direct at 6 ns" severity failure;
    assert ported = direct report "ported at 6 ns: ("
      & real'image(ported.p) & ", " & real'image(ported.g) & ")"
      severity failure;
    report "PASSED";
    wait;
  end process;
end architecture;
