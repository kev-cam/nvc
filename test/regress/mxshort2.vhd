-- Shorts are of --std=2040.  In another standard a plugin that asks for
-- one (test/vhpi/mxshort2.c, nvc_vhpi_stitch_short) is answered that there
-- is none, and the signals are what they were.

library ieee;
use ieee.std_logic_1164.all;

entity mxshort2 is
end entity;

architecture test of mxshort2 is
    signal a, b : std_logic;
begin

    a <= '1';

    check: process is
    begin
        wait for 2 ns;
        assert a = '1' and b = 'U'
            report "a, b are " & std_logic'image(a) & std_logic'image(b)
            & ", not '1' and 'U'"
            severity failure;
        wait;
    end process;

end architecture;
