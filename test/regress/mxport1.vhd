-- A port of a module is a source of the signal it is mapped to if anything
-- inside drives it, wherever among the port's own sources that is.
--
-- The port IO of each module below has two sources: the port of a module
-- inside that nothing drives (mapped first), and what does drive it -- a
-- process of the module, or the port of another module inside.
--
-- With the process, the port has one live source that is not its first
-- one.  It was put on the fast path of a signal with a single driver, which
-- reads the first source: after the first value the port showed whatever
-- that read gave, and so did the signal outside.
--
-- With the driven port second, the port was taken for one that nothing
-- drives, since only the first of a port's port sources was looked into:
-- what the module drove never reached the signal outside.  The search for
-- what drives a port is bounded, and the ports that nothing drives are not
-- to use the bound up: a wire may have a great many of them on it.

library ieee;
use ieee.std_logic_1164.all;

-- Reads its port, never drives it
entity mxport1_leaf is
    port (io : inout std_logic;
          seen : out std_logic);
end entity;

architecture a of mxport1_leaf is
begin
    seen <= io;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- Drives its port
entity mxport1_drv is
    port (io : inout std_logic;
          en, d : in std_logic);
end entity;

architecture a of mxport1_drv is
begin
    io <= d when en = '1' else 'Z';
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- The undriven port first, then a process
entity mxport1_proc is
    port (io : inout std_logic;
          en, d : in std_logic;
          seen : out std_logic);
end entity;

architecture a of mxport1_proc is
begin
    l: entity work.mxport1_leaf port map (io => io, seen => seen);
    io <= d when en = '1' else 'Z';
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- The undriven port first, then a driven one
entity mxport1_sub is
    port (io : inout std_logic;
          en, d : in std_logic;
          seen : out std_logic);
end entity;

architecture a of mxport1_sub is
begin
    l: entity work.mxport1_leaf port map (io => io, seen => seen);
    dr: entity work.mxport1_drv port map (io => io, en => en, d => d);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- The same two levels further in
entity mxport1_deep is
    port (io : inout std_logic;
          en, d : in std_logic;
          seen : out std_logic);
end entity;

architecture a of mxport1_deep is
    signal s2 : std_logic;
begin
    l: entity work.mxport1_leaf port map (io => io, seen => s2);
    m: entity work.mxport1_sub port map (io => io, en => en, d => d, seen => seen);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- Eighty undriven ports first, then a port that is driven from further in
entity mxport1_many is
    port (io : inout std_logic;
          en, d : in std_logic;
          seen : out std_logic);
end entity;

architecture a of mxport1_many is
    signal s : std_logic_vector(1 to 80);
begin
    g: for i in 1 to 80 generate
        l: entity work.mxport1_leaf port map (io => io, seen => s(i));
    end generate;
    m: entity work.mxport1_sub port map (io => io, en => en, d => d, seen => seen);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity mxport1 is
end entity;

architecture test of mxport1 is
    signal w1, w2, w3, w4, w5 : std_logic;
    signal s1, s2, s3, s4, s5 : std_logic;
    signal en, d : std_logic := '0';
begin
    u1: entity work.mxport1_proc port map (io => w1, en => en, d => d, seen => s1);
    u2: entity work.mxport1_sub port map (io => w2, en => en, d => d, seen => s2);
    u3: entity work.mxport1_deep port map (io => w3, en => en, d => d, seen => s3);
    u5: entity work.mxport1_many port map (io => w5, en => en, d => d, seen => s5);

    -- And with another driver on the signal outside
    u4: entity work.mxport1_proc port map (io => w4, en => en, d => d, seen => s4);
    w4 <= 'Z', '1' after 5 ns;

    check: process
        procedure expect (v : std_logic) is
        begin
            assert w1 = v and s1 = v
                report "process after an undriven port: w1 = " & std_logic'image(w1)
                    & " seen inside as " & std_logic'image(s1) & ", not " & std_logic'image(v)
                severity failure;
            assert w2 = v and s2 = v
                report "driven port after an undriven one: w2 = " & std_logic'image(w2)
                    & " seen inside as " & std_logic'image(s2) & ", not " & std_logic'image(v)
                severity failure;
            assert w3 = v and s3 = v
                report "the same further in: w3 = " & std_logic'image(w3)
                    & " seen inside as " & std_logic'image(s3) & ", not " & std_logic'image(v)
                severity failure;
            assert w5 = v and s5 = v
                report "after eighty undriven ports: w5 = " & std_logic'image(w5)
                    & " seen inside as " & std_logic'image(s5) & ", not " & std_logic'image(v)
                severity failure;
        end procedure;
    begin
        en <= '1';
        d <= '1';
        wait for 1 ns;
        expect('1');
        assert w4 = '1' and s4 = '1' report "w4 = " & std_logic'image(w4) severity failure;
        d <= '0';
        wait for 1 ns;
        expect('0');
        assert w4 = '0' and s4 = '0' report "w4 = " & std_logic'image(w4) severity failure;
        d <= '1';
        wait for 1 ns;
        expect('1');
        en <= '0';
        wait for 1 ns;
        expect('Z');
        assert w4 = 'Z' and s4 = 'Z' report "w4 = " & std_logic'image(w4) severity failure;
        wait for 2 ns;
        assert w4 = '1' and s4 = '1'
            report "the driver outside: w4 = " & std_logic'image(w4) severity failure;
        en <= '1';
        d <= '0';
        wait for 1 ns;
        expect('0');
        assert w4 = 'X' and s4 = 'X'
            report "both drivers: w4 = " & std_logic'image(w4) severity failure;
        report "PASSED";
        wait;
    end process;
end architecture;
