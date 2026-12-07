-- Shorts between wires, put in and taken out by a VHPI plugin
-- (test/vhpi/mxshort1.c, nvc_vhpi_stitch_short): asked for at the start of
-- simulation, where they wait for the first cycle, and at 2 ns and 4 ns.
-- The signals are on no net: each becomes a wire with its first short.

library ieee;
use ieee.std_logic_1164.all;

entity mxshort1 is
end entity;

architecture test of mxshort1 is
    signal a, b, c, d, e, f : std_logic;
    signal i : integer := 0;
begin

    a <= '1';
    c <= '0';
    e <= '1';

    check: process is
    begin
        wait for 1 ns;
        -- Asked for at the start: put in, taken out and put in again
        assert b = '1'
            report "at 1 ns b is " & std_logic'image(b) & ", not '1'"
            severity failure;
        -- Two between e and f
        assert f = '1'
            report "at 1 ns f is " & std_logic'image(f) & ", not '1'"
            severity failure;
        -- No short was asked for on d yet: a signal that nothing drives
        assert d = 'U'
            report "at 1 ns d is " & std_logic'image(d) & ", not 'U'"
            severity failure;

        wait for 2 ns;
        -- At 2 ns: a and b parted (a wire that nothing drives is at 'Z'),
        -- one of the two shorts between e and f taken out, c and d joined
        assert b = 'Z'
            report "at 3 ns b is " & std_logic'image(b) & ", not 'Z'"
            severity failure;
        assert a = '1'
            report "at 3 ns a is " & std_logic'image(a) & ", not '1'"
            severity failure;
        assert f = '1'
            report "at 3 ns f is " & std_logic'image(f) & ", not '1'"
            severity failure;
        assert d = '0'
            report "at 3 ns d is " & std_logic'image(d) & ", not '0'"
            severity failure;

        wait for 2 ns;
        -- At 4 ns: the other one between e and f
        assert f = 'Z'
            report "at 5 ns f is " & std_logic'image(f) & ", not 'Z'"
            severity failure;
        assert e = '1' and d = '0' and c = '0'
            report "at 5 ns e, d, c are " & std_logic'image(e)
            & std_logic'image(d) & std_logic'image(c)
            severity failure;
        assert i = 0;
        wait;
    end process;

end architecture;
