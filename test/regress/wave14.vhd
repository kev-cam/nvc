-- --std=2040: X'DRIVER (what X sends) and X'OTHER (what it is handed) are
-- dumped next to X, as X'driver and X'other: a record with a field that
-- is an array of records, and a scalar.  The resolver's own names for them
-- (external names, as nvc's resolver plugin writes) are aliases: not dumped.
package wave14_pkg is
    type pair is record
        re, im : real;
    end record;
    type pairs is array (0 to 1) of pair;
    type spectrum is record
        freq  : real;
        lines : pairs;
    end record;
end package;

use work.wave14_pkg.all;

-- Hands each net what it sends, its carrier moved, as a resolver joining
-- it to a mirror would
entity wave14_mirror is
end entity;

architecture generated of wave14_mirror is
    alias s_drv is << signal .wave14.s.driver : spectrum >>;
    alias s_oth is << signal .wave14.s.other : spectrum >>;
    alias n_drv is << signal .wave14.n.driver : integer >>;
    alias n_oth is << signal .wave14.n.other : integer >>;
begin
    swap: process (s_drv, n_drv)
        variable v : spectrum;
    begin
        v := s_drv;
        v.freq := v.freq + 1.0;
        s_oth := v;
        n_oth := n_drv + 1;
    end process;
end architecture;

use work.wave14_pkg.all;

entity wave14 is
end entity;

architecture test of wave14 is
    signal s : spectrum := (0.0, (others => (0.0, 0.0)));
    signal n : integer := 0;
begin

    -- What s and n send, and what they are handed
    send: process is
        variable v : spectrum;
        variable k : integer;
    begin
        v := (100.0, ((1.0, 2.0), (3.0, 4.0)));
        s'driver := v;
        k := 5;
        n'driver := k;
        wait for 1 ns;
        v := s'other;
        assert v.freq = 101.0;
        k := n'other;
        assert k = 6;
        v := (-1.0, ((0.0, 0.0), (0.0, 0.0)));
        s'driver := v;
        k := 7;
        n'driver := k;
        wait;
    end process;

    mirror: entity work.wave14_mirror;

end architecture;
