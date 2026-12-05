-- Net taps: a plugin listens in line to the events on a signal, and comes
-- and goes during the run (test/vhpi/tap1.c)

entity tap1 is
end entity;

architecture test of tap1 is
    signal s : integer := 0;
    signal r : real := 0.0;
    signal q : integer := 0;
begin

    p: process is
    begin
        wait for 1 ns;
        s := 1;
        r := 0.5;
        q <= 1;
        wait for 1 ns;
        s := 2;
        wait for 1 ns;
        s := 2;                 -- Changes nothing: not a delivery
        r := 1.25;
        wait for 1 ns;          -- At 3.5 ns the taps change
        s := 7;
        wait for 1 ns;
        s := 8;
        s := 9;                 -- Twice in one delta: two deliveries
        r := 2.0;
        wait for 1 ns;
        assert s = 9 and r = 2.0 and q = 1;
        wait;
    end process;

end architecture;
