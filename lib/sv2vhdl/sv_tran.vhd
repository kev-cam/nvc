-- SystemVerilog Bidirectional Switches
-- IEEE 1800 Section 28.8
--
-- Modeled using 'driver/'other implicit signals on inout ports.
-- 'DRIVER  = implicit signal for what this entity drives onto the net
-- 'OTHER   = implicit signal for the resolved value excluding this driver
-- 'DRIVER and 'OTHER are universal (untyped).
--
-- Two architecture variants per entity:
--   behavioral : uses logic3d (3-bit, no strength resolution)
--   strength   : uses logic3ds (4-byte, full IEEE strength resolution)
-- Same entity (std_logic ports); translator selects architecture.
--
-- logic3d encoding: bit2=uncertain, bit1=driven, bit0=value
-- Blocked:        x mod L3D_DRIVEN                    (keep value, clear driven)
-- Uncertain ctrl: (x mod L3D_DRIVEN) + L3D_UNCERTAIN  (keep value, mark uncertain)
--
-- The processes below say what each switch does.  Where nvc's net solver
-- has the nets on both ends of a switch (--std=2040, with the resolver
-- plugin), it passes the values through the switch itself, with no delay
-- (IEEE 1800 28.8): what the switch's process would make of them, in the
-- same cycle, through any number of switches.  The process is then given
-- nothing and asked nothing.  Elsewhere a switch is its process: a delta
-- cycle from one side to the other.
--
-- So what a process below does is written twice: here, and in the solver
-- (stitch_pass, src/rt/model.c; the table in STD_MX_EXTENSIONS.md,
-- "Switches").  A change to one is a change to the other; the regression
-- resolver6 holds the two against each other, kind by kind.

---------------------------------------------------------------------------
-- TRAN: Always-on bidirectional switch
---------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity sv_tran is
    port (
        a : inout std_logic;
        b : inout std_logic
    );
end entity sv_tran;

architecture behavioral of sv_tran is
begin
    process (a'other, b'other)
    begin
        a'driver := b'other;
        b'driver := a'other;
    end process;
end architecture behavioral;

-- Strength-aware: cap supply to strong per IEEE 1364 Section 28.8
library ieee;
use ieee.std_logic_1164.all;
use work.logic3ds_pkg.all;

architecture strength of sv_tran is
begin
    process (a'other, b'other)
        variable a_val, b_val : logic3ds;
    begin
        a_val := b'other;
        b_val := a'other;
        a'driver := l3ds_cap_supply(a_val);
        b'driver := l3ds_cap_supply(b_val);
        -- No port signal assignments (a <= / b <=) here.
        -- The resolver network deposits to signal.receiver which
        -- propagates to the parent signal via SOURCE_IMPLICIT.
        -- Port relay drivers would create VHDL SOURCE_DRIVERs that
        -- conflict with the deposit mechanism in chain topologies.
    end process;
end architecture strength;

---------------------------------------------------------------------------
-- ALIAS: bidirectional short (SystemVerilog 'alias' statement).
-- Like TRAN but a true wire join: no strength reduction in either variant,
-- so a value driven on one side appears unchanged on the other. The
-- translator emits this to short ports that share a net (e.g. module id(a,a)).
--
-- A short has no delay.  The resolver plugin takes the nets on its two
-- ends for ONE net: what drives one of them is on the other in the same
-- cycle, and a driver that is handed over from one side to the other leaves
-- no cycle in between.  In the kernel's net solver the short is a thing of
-- its own between the two wires, which can be taken out and put in again
-- while the simulation runs: sv_net_pkg.
--
-- The short is the solver's.  Where the solver does not have its nets (nvc
-- runs without the resolver plugin, the solver is off, a net is of a type
-- that it has no values of) the short joins nothing: the processes below
-- only make pins of the two ports, and nothing gives them what they hear.
---------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity sv_alias is
    port (
        a : inout std_logic;
        b : inout std_logic
    );
end entity sv_alias;

architecture behavioral of sv_alias is
begin
    process (a'other, b'other)
    begin
        a'driver := b'other;
        b'driver := a'other;
    end process;
end architecture behavioral;

-- Strength-aware: identical to behavioral — an alias is a wire join, so it
-- passes strength through unchanged (no cap, no weaken).
library ieee;
use ieee.std_logic_1164.all;

architecture strength of sv_alias is
begin
    process (a'other, b'other)
    begin
        a'driver := b'other;
        b'driver := a'other;
    end process;
end architecture strength;

---------------------------------------------------------------------------
-- Shorts while the simulation runs (hot plug): a board plugged in, a wire
-- cut and joined elsewhere, a parasitic taken out for a short and put back
-- as another back-annotation is tried.
--
-- A short joins two nets into one, as SV_ALIAS does, with no delay: what
-- drives one is on the other in the same cycle.  One that a process puts
-- in or takes out is there, or gone, in the next delta cycle, as a signal
-- that it assigns to has its value.
--
-- A net is named by its signal, or by a port of an instance that is on it:
-- ".top.w", "top.u1.p", ":top:bus(3)" (one scalar of a vector).  It is a
-- net that the kernel's net solver has -- one with a switch, a short or
-- another pin of the kind on it -- or a signal of one scalar of std_ulogic
-- or of logic3d that is on none, which becomes one with its first short.
-- (nvc has to run with --std=2040 and with the resolver plugin loaded.)
--
-- Shorts between the same two nets are counted: the two are one net until
-- as many are taken out as were put in, the SV_ALIAS instances between
-- them among them.  (So an SV_ALIAS of the design is taken out by the names
-- of the two nets that it joins.)
--
-- The function says whether it did it: false if a name is no net that can
-- have a short on it, or there is no short between the two to take out.
-- The procedure warns of that.
---------------------------------------------------------------------------
package sv_net_pkg is
    impure function sv_net_short (a, b : string; plug : boolean := true)
        return boolean;
    procedure sv_net_short (a, b : string; plug : boolean := true);
end package sv_net_pkg;

package body sv_net_pkg is

    impure function sv_net_short_c (a, b : string; plug : integer)
        return integer is
    begin
        -- Stub body; replaced by VHPIDIRECT at load time
        return 0;
    end function;
    attribute foreign of sv_net_short_c [string, string, integer
                                         return integer] : function is
        "VHPIDIRECT sv2vhdl_net_short";

    impure function sv_net_short (a, b : string; plug : boolean := true)
        return boolean is
    begin
        if plug then
            return sv_net_short_c(a, b, 1) /= 0;
        else
            return sv_net_short_c(a, b, 0) /= 0;
        end if;
    end function;

    procedure sv_net_short (a, b : string; plug : boolean := true) is
        variable done : boolean;
    begin
        done := sv_net_short(a, b, plug);
        if not done and plug then
            report "sv_net_short: no short put between " & a & " and " & b
                & ": not both are nets that can have one" severity warning;
        elsif not done then
            report "sv_net_short: no short between " & a & " and " & b
                & " to take out" severity warning;
        end if;
    end procedure;

end package body sv_net_pkg;

---------------------------------------------------------------------------
-- TRANIF0: Bidirectional switch, conducts when ctrl=0
---------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
use work.logic3d_types_pkg.all;

entity sv_tranif0 is
    port (
        a    : inout std_logic;
        b    : inout std_logic;
        ctrl : in    std_logic
    );
end entity sv_tranif0;

architecture behavioral of sv_tranif0 is
begin
    process (a'other, b'other, ctrl)
        variable c : logic3d;
        variable a_val, b_val : logic3d;
    begin
        c := to_logic3d(ctrl);
        a_val := b'other;
        b_val := a'other;

        if is_uncertain(c) then
            a_val := (a_val mod L3D_DRIVEN) + L3D_UNCERTAIN;
            b_val := (b_val mod L3D_DRIVEN) + L3D_UNCERTAIN;
        elsif is_one(c) then
            a_val := a_val mod L3D_DRIVEN;
            b_val := b_val mod L3D_DRIVEN;
        end if;

        a'driver := a_val;
        b'driver := b_val;
    end process;
end architecture behavioral;

-- Strength-aware tranif0
library ieee;
use ieee.std_logic_1164.all;
use work.logic3d_types_pkg.all;
use work.logic3ds_pkg.all;

architecture strength of sv_tranif0 is
begin
    process (a'other, b'other, ctrl)
        variable c : logic3d;
        variable a_val, b_val : logic3ds;
    begin
        c := to_logic3d(ctrl);
        a_val := b'other;
        b_val := a'other;

        if is_uncertain(c) then
            a_val := l3ds_set_unknown(a_val);
            b_val := l3ds_set_unknown(b_val);
        elsif is_one(c) then
            -- ctrl=1: tranif0 blocks
            a_val := L3DS_Z;
            b_val := L3DS_Z;
        end if;

        a'driver := a_val;
        b'driver := b_val;
    end process;
end architecture strength;

---------------------------------------------------------------------------
-- TRANIF1: Bidirectional switch, conducts when ctrl=1
---------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
use work.logic3d_types_pkg.all;

entity sv_tranif1 is
    port (
        a    : inout std_logic;
        b    : inout std_logic;
        ctrl : in    std_logic
    );
end entity sv_tranif1;

architecture behavioral of sv_tranif1 is
begin
    process (a'other, b'other, ctrl)
        variable c : logic3d;
        variable a_val, b_val : logic3d;
    begin
        c := to_logic3d(ctrl);
        a_val := b'other;
        b_val := a'other;

        if is_uncertain(c) then
            a_val := (a_val mod L3D_DRIVEN) + L3D_UNCERTAIN;
            b_val := (b_val mod L3D_DRIVEN) + L3D_UNCERTAIN;
        elsif is_zero(c) then
            a_val := a_val mod L3D_DRIVEN;
            b_val := b_val mod L3D_DRIVEN;
        end if;

        a'driver := a_val;
        b'driver := b_val;
    end process;
end architecture behavioral;

-- Strength-aware tranif1
library ieee;
use ieee.std_logic_1164.all;
use work.logic3d_types_pkg.all;
use work.logic3ds_pkg.all;

architecture strength of sv_tranif1 is
begin
    process (a'other, b'other, ctrl)
        variable c : logic3d;
        variable a_val, b_val : logic3ds;
    begin
        c := to_logic3d(ctrl);
        a_val := b'other;
        b_val := a'other;

        if is_uncertain(c) then
            a_val := l3ds_set_unknown(a_val);
            b_val := l3ds_set_unknown(b_val);
        elsif is_zero(c) then
            -- ctrl=0: tranif1 blocks
            a_val := L3DS_Z;
            b_val := L3DS_Z;
        end if;

        a'driver := a_val;
        b'driver := b_val;
    end process;
end architecture strength;

---------------------------------------------------------------------------
-- RTRAN: Resistive always-on bidirectional switch
---------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity sv_rtran is
    port (
        a : inout std_logic;
        b : inout std_logic
    );
end entity sv_rtran;

-- logic3d: equivalent to tran (no strength to reduce)
architecture behavioral of sv_rtran is
begin
    process (a'other, b'other)
    begin
        a'driver := b'other;
        b'driver := a'other;
    end process;
end architecture behavioral;

-- Strength-aware: reduce strength by one level
library ieee;
use ieee.std_logic_1164.all;
use work.logic3ds_pkg.all;

architecture strength of sv_rtran is
begin
    process (a'other, b'other)
        variable a_val, b_val : logic3ds;
    begin
        a_val := b'other;
        b_val := a'other;
        a_val := l3ds_weaken(a_val);
        b_val := l3ds_weaken(b_val);
        a'driver := a_val;
        b'driver := b_val;
    end process;
end architecture strength;

---------------------------------------------------------------------------
-- RTRANIF0: Resistive bidirectional switch, conducts when ctrl=0
---------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
use work.logic3d_types_pkg.all;

entity sv_rtranif0 is
    port (
        a    : inout std_logic;
        b    : inout std_logic;
        ctrl : in    std_logic
    );
end entity sv_rtranif0;

-- logic3d: equivalent to tranif0 (no strength to reduce)
architecture behavioral of sv_rtranif0 is
begin
    process (a'other, b'other, ctrl)
        variable c : logic3d;
        variable a_val, b_val : logic3d;
    begin
        c := to_logic3d(ctrl);
        a_val := b'other;
        b_val := a'other;

        if is_uncertain(c) then
            a_val := (a_val mod L3D_DRIVEN) + L3D_UNCERTAIN;
            b_val := (b_val mod L3D_DRIVEN) + L3D_UNCERTAIN;
        elsif is_one(c) then
            a_val := a_val mod L3D_DRIVEN;
            b_val := b_val mod L3D_DRIVEN;
        end if;

        a'driver := a_val;
        b'driver := b_val;
    end process;
end architecture behavioral;

-- Strength-aware rtranif0: weaken + control gating
library ieee;
use ieee.std_logic_1164.all;
use work.logic3d_types_pkg.all;
use work.logic3ds_pkg.all;

architecture strength of sv_rtranif0 is
begin
    process (a'other, b'other, ctrl)
        variable c : logic3d;
        variable a_val, b_val : logic3ds;
    begin
        c := to_logic3d(ctrl);
        a_val := b'other;
        b_val := a'other;
        a_val := l3ds_weaken(a_val);
        b_val := l3ds_weaken(b_val);

        if is_uncertain(c) then
            a_val := l3ds_set_unknown(a_val);
            b_val := l3ds_set_unknown(b_val);
        elsif is_one(c) then
            -- ctrl=1: rtranif0 blocks
            a_val := L3DS_Z;
            b_val := L3DS_Z;
        end if;

        a'driver := a_val;
        b'driver := b_val;
    end process;
end architecture strength;

---------------------------------------------------------------------------
-- RTRANIF1: Resistive bidirectional switch, conducts when ctrl=1
---------------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;
use work.logic3d_types_pkg.all;

entity sv_rtranif1 is
    port (
        a    : inout std_logic;
        b    : inout std_logic;
        ctrl : in    std_logic
    );
end entity sv_rtranif1;

-- logic3d: equivalent to tranif1 (no strength to reduce)
architecture behavioral of sv_rtranif1 is
begin
    process (a'other, b'other, ctrl)
        variable c : logic3d;
        variable a_val, b_val : logic3d;
    begin
        c := to_logic3d(ctrl);
        a_val := b'other;
        b_val := a'other;

        if is_uncertain(c) then
            a_val := (a_val mod L3D_DRIVEN) + L3D_UNCERTAIN;
            b_val := (b_val mod L3D_DRIVEN) + L3D_UNCERTAIN;
        elsif is_zero(c) then
            a_val := a_val mod L3D_DRIVEN;
            b_val := b_val mod L3D_DRIVEN;
        end if;

        a'driver := a_val;
        b'driver := b_val;
    end process;
end architecture behavioral;

-- Strength-aware rtranif1: weaken + control gating
library ieee;
use ieee.std_logic_1164.all;
use work.logic3d_types_pkg.all;
use work.logic3ds_pkg.all;

architecture strength of sv_rtranif1 is
begin
    process (a'other, b'other, ctrl)
        variable c : logic3d;
        variable a_val, b_val : logic3ds;
    begin
        c := to_logic3d(ctrl);
        a_val := b'other;
        b_val := a'other;
        a_val := l3ds_weaken(a_val);
        b_val := l3ds_weaken(b_val);

        if is_uncertain(c) then
            a_val := l3ds_set_unknown(a_val);
            b_val := l3ds_set_unknown(b_val);
        elsif is_zero(c) then
            -- ctrl=0: rtranif1 blocks
            a_val := L3DS_Z;
            b_val := L3DS_Z;
        end if;

        a'driver := a_val;
        b'driver := b_val;
    end process;
end architecture strength;
