set -xe

pwd
which nvc

# Regression for the sv2vhdl resolver plugin and the kernel's net solver:
# what follows from a port of any mode passing its net on (resolver3.sh).
#
# Events.  The solver's callbacks ran among the processes, so what they
# wrote was a change that the processes it woke ran on one cycle later,
# where S'event is false: a clock had no edges on the other side of a
# switch.  With a port of mode out a member of the net of the signal
# outside, the signal has its value from the solver too, and a clock that
# a module makes on such a port would have had none outside the module.
# The solver now works in the update phase of the cycle, when the explicit
# signals have their values: what it writes are events of that cycle.
#
# One write in a cycle.  The solver handled each thing that changed on a
# net by itself, and wrote the net each time: a net that stays at 1 while
# one driver lets go and another takes over in the same cycle went through
# the value in between, which was an event with that value as its last
# one -- a rising edge on a wire that did not move.  Now everything that
# changed on a net in a cycle is counted first, a member's own value is
# calculated by the solver and not before it, and the net is written once.
#
# Loops.  A switch between a port of mode out and one of mode inout of a
# module, and a second way from the one signal outside to the other, is
# two switches between the same two nets.  Each would pass on what the
# other brought, and a value would stay on the two nets after its driver
# let go.  The plugin tells the kernel which ends of a net are switches to
# one and the same other net; what one of them hears of the net leaves out
# what all of them say.  That is exact for any number of switches between
# two nets (two in parallel, the two halves of a transmission gate).  A
# ring through three or more nets is not told from what is driven onto it:
# the plugin says so.
#
# Size.  A net had room for 64 pins, counted over a whole design once pins
# inside modules were on the net of the signal outside: a bus with 70 pad
# cells was no net.  The list of the names that a net is reached by was
# cut at 1023 characters, and the cut name taken for a name of the net: a
# switch ten modules deep was put on the wrong wire.  A net has as many
# pins as the design gives it, and a name is kept whole or not at all.
#
# Eleven designs.  resolver4_ev: clocks through switches and out of modules.
# resolver4_hand: a net whose driver is handed over.  resolver4_odd: names
# with odd characters, and what the solver has no values of.
# resolver4_part: a net that ends at a port, and what the port is mapped to;
# resolver4_twice: such a port that changes twice in one cycle.
# resolver4_up: a port of mode out handed up through the modules around it.
# resolver4_loop: switches in parallel, a switch across a module, a module
# with both ports on one wire.  resolver4_ring: three nets in a ring.
# resolver4_big: buses of 64 and of 70 pad cells.  resolver4_long: a switch
# twelve modules deep under long labels, and one at the top;
# resolver4_toolong: one deeper than the plugin keeps the name of.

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

export PYTHONPATH=$TESTDIR/../lib/sv2vhdl

cat > test.vhd <<'EOF'
------------------------------------------------------------------------
-- Events

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A module that makes a clock on a port of mode out, with a switch on it
entity resolver4_osc is
  port (c : out std_logic;
        tap : inout std_logic);
end entity;

architecture a of resolver4_osc is
  signal ck : std_logic := '0';
begin
  ck <= not ck after 1 ns when now < 10 ns;
  c <= ck;
  t: entity sv2vhdl.sv_tran port map (a => c, b => tap);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A clock gate: a switch that passes the clock while it is enabled.  The
-- module counts the edges that come out of it
entity resolver4_gate is
  port (ck, gck : inout std_logic;
        en : in std_logic;
        n : out natural);
end entity;

architecture a of resolver4_gate is
  signal cnt : natural := 0;
begin
  t: entity sv2vhdl.sv_tranif1 port map (a => ck, b => gck, ctrl => en);

  process (gck)
  begin
    if rising_edge(gck) then
      cnt <= cnt + 1;
    end if;
  end process;

  n <= cnt;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver4_ev is end entity;

architecture test of resolver4_ev is
  -- The clock of a module, on its port of mode out and behind its switch
  signal clk, tap : std_logic;
  signal n_clk, n_tap, e_clk : natural := 0;

  -- A clock without a resolution function, with a switch on it
  signal uclk : std_ulogic := '0';
  signal utap : std_logic;
  signal n_uclk, n_utap : natural := 0;

  -- A gated clock: enabled for the edges at 3, 5 and 7 ns
  signal gck : std_logic;
  signal gen : std_logic := '0';
  signal n_gate : natural;
  signal n_gck : natural := 0;
begin
  u: entity work.resolver4_osc port map (c => clk, tap => tap);

  process (clk)
  begin
    if clk'event then
      e_clk <= e_clk + 1;
    end if;
    if rising_edge(clk) then
      n_clk <= n_clk + 1;
    end if;
  end process;

  process (tap)
  begin
    if rising_edge(tap) then
      n_tap <= n_tap + 1;
    end if;
  end process;

  uclk <= not uclk after 1 ns when now < 10 ns;
  tu: entity sv2vhdl.sv_tran port map (a => uclk, b => utap);

  process (uclk)
  begin
    if rising_edge(uclk) then
      n_uclk <= n_uclk + 1;
    end if;
  end process;

  process (utap)
  begin
    if rising_edge(utap) then
      n_utap <= n_utap + 1;
    end if;
  end process;

  -- An implicit signal that depends on a net has the net's value of the
  -- same cycle: the guard of a block is what its expression gives whenever
  -- a process looks
  bg: block (utap = '1')
  begin
    process (utap, guard)
    begin
      assert guard = (utap = '1')
        report "the guard of a block lags the net that it depends on"
        severity failure;
    end process;
  end block;

  gen <= '1' after 2500 ps, '0' after 7500 ps;
  g: entity work.resolver4_gate
    port map (ck => clk, gck => gck, en => gen, n => n_gate);

  process (gck)
  begin
    if rising_edge(gck) then
      n_gck <= n_gck + 1;
    end if;
  end process;

  check: process
    procedure expect (what : string; got, want : natural) is
    begin
      assert got = want
        report what & ": " & integer'image(got) & ", not "
          & integer'image(want)
        severity failure;
    end procedure;
  begin
    wait for 12 ns;
    expect("rising edges of a module's clock, outside the module", n_clk, 5);
    -- (the first is the clock's first value, at time zero)
    expect("events of a module's clock, outside the module", e_clk, 11);
    expect("rising edges behind the module's switch", n_tap, 5);
    expect("rising edges of a clock without resolution", n_uclk, 5);
    expect("rising edges behind its switch", n_utap, 5);
    expect("rising edges of the gated clock, in the gate's module", n_gate, 3);
    expect("rising edges of the gated clock, outside", n_gck, 3);
    report "PASSED events";
    wait;
  end process;
end architecture;

------------------------------------------------------------------------
-- A driver handed over

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A module that drives its port of mode out, with a switch on the port.
-- It counts the events on its port once it is armed
entity resolver4_od is
  port (o : out std_logic;
        tap : inout std_logic;
        en : in std_logic;
        armed : in boolean;
        events : out natural);
end entity;

architecture a of resolver4_od is
  signal n : natural := 0;
begin
  o <= '1' when en = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => o, b => tap);

  process (o)
  begin
    if armed then
      n <= n + 1;
    end if;
  end process;

  events <= n;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A bus with a weak 0 and a driver of its own, and a wire that reaches it
-- through a switch.  The driver behind the switch takes over at `go`; the
-- bus's own driver lets go `behind` cycles after the 1 from behind the
-- switch is on the bus (a switch takes one cycle).  The bus stays at 1:
-- the cell counts the events on it
entity resolver4_hcell is
  generic (behind : natural);
  port (go : in std_logic;
        events : out natural);
end entity;

architecture a of resolver4_hcell is
  signal w, b : std_logic;
  signal c : std_logic_vector(0 to behind) := (others => '0');
  signal armed : boolean := false;
  signal n : natural := 0;
begin
  w <= 'L';
  w <= '1' when c(behind) = '0' else 'Z';
  b <= '1' when go = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => b, b => w);

  c(0) <= go;
  g: for i in 1 to behind generate
    c(i) <= c(i - 1);
  end generate;

  armed <= true after 500 ps;

  process (w)
  begin
    if armed then
      n <= n + 1;
    end if;
  end process;

  events <= n;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver4_hand is end entity;

architecture test of resolver4_hand is
  -- Three wires with a switch each to a bus: two with a driver, one with a
  -- weak 0
  signal w, a, b, c : std_logic;
  signal ad, bd : std_logic := 'Z';
  -- Two modules that drive one bus through ports of mode out
  signal wm, t1, t2 : std_logic;
  signal e1, e2 : std_logic := '0';
  signal ev_o1, ev_o2 : natural;
  -- The bus's own driver and a switch
  signal go : std_logic := '0';
  type nat_vec is array (natural range <>) of natural;
  signal cell_events : nat_vec(0 to 2);

  signal armed : boolean := false;
  signal ev_w, ev_wm, re_w, re_wm : natural := 0;
begin
  a <= ad;
  b <= bd;
  c <= 'L';
  ta: entity sv2vhdl.sv_tran port map (a => a, b => w);
  tb: entity sv2vhdl.sv_tran port map (a => b, b => w);
  tc: entity sv2vhdl.sv_tran port map (a => c, b => w);

  wm <= 'L';
  u1: entity work.resolver4_od
    port map (o => wm, tap => t1, en => e1, armed => armed, events => ev_o1);
  u2: entity work.resolver4_od
    port map (o => wm, tap => t2, en => e2, armed => armed, events => ev_o2);

  cells: for k in cell_events'range generate
    h: entity work.resolver4_hcell
      generic map (behind => k)
      port map (go => go, events => cell_events(k));
  end generate;

  process (w)
  begin
    if armed then
      ev_w <= ev_w + 1;
      if rising_edge(w) then
        re_w <= re_w + 1;
      end if;
    end if;
  end process;

  process (wm)
  begin
    if armed then
      ev_wm <= ev_wm + 1;
      if rising_edge(wm) then
        re_wm <= re_wm + 1;
      end if;
    end if;
  end process;

  check: process
  begin
    ad <= '1';
    e1 <= '1';
    wait for 1 ns;
    assert w = '1' and wm = '1' and t1 = '1' and t2 = '1'
      report "before the handovers: " & to_string(w & wm & t1 & t2)
      severity failure;
    armed <= true;
    wait for 1 ns;
    -- Four times one driver lets go and the other takes over, in one cycle
    for i in 1 to 2 loop
      ad <= 'Z'; bd <= '1';
      e1 <= '0'; e2 <= '1';
      wait for 1 ns;
      assert w = '1' and wm = '1' report "handed over" severity failure;
      bd <= 'Z'; ad <= '1';
      e2 <= '0'; e1 <= '1';
      wait for 1 ns;
      assert w = '1' and wm = '1' report "handed back" severity failure;
    end loop;
    assert ev_w = 0 and re_w = 0
      report "three wires on a bus, its driver handed over four times: "
        & integer'image(ev_w) & " event(s) on the bus, "
        & integer'image(re_w) & " rising edge(s)"
      severity failure;
    assert ev_wm = 0 and re_wm = 0
      report "two modules on a bus, its driver handed over four times: "
        & integer'image(ev_wm) & " event(s) on the bus, "
        & integer'image(re_wm) & " rising edge(s)"
      severity failure;
    -- ... nor does the bus move as the modules read it on their ports
    assert ev_o1 = 0 and ev_o2 = 0
      report "two modules on a bus, its driver handed over four times: "
        & integer'image(ev_o1) & " and " & integer'image(ev_o2)
        & " event(s) on the modules' ports"
      severity failure;
    go <= '1';
    wait for 1 ns;
    for k in cell_events'range loop
      assert cell_events(k) = 0
        report "the bus's own driver lets go " & integer'image(k)
          & " cycle(s) after the driver behind its switch took over: "
          & integer'image(cell_events(k)) & " event(s) on the bus"
        severity failure;
    end loop;
    report "PASSED handovers";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A module that drives its port p of mode inout, with a switch from p to q
entity resolver4_pq is
  port (p, q : inout std_logic;
        en : in std_logic);
end entity;

architecture a of resolver4_pq is
begin
  p <= '1' when en = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => p, b => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A module that is only a switch from its port p to its port q
entity resolver4_sw is
  port (p, q : inout std_logic);
end entity;

architecture a of resolver4_sw is
begin
  t: entity sv2vhdl.sv_tran port map (a => p, b => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- Handovers on what a net's value goes into, and after the kernel has put
-- a member of a net back on its plain way of calculating a value.  Each of
-- the six wires stays at 1 while its driver is handed over in one cycle:
-- no event on it, no edge
entity resolver4_hand2 is end entity;

architecture test of resolver4_hand2 is
  -- A function of the designer's in a port map: the net of the module's
  -- switch ends at the port, and the wire outside has the port's value
  -- through the function, as that of a source
  function same (s : std_logic) return std_logic is
  begin
    return s;
  end function;

  -- 1: a wire with a weak 0 and a driver, and a module's port of mode
  -- inout on it through the function.  2: the same with a port of mode out
  signal w1, t1, w2, t2 : std_logic;
  signal eo, ei : std_logic := '0';
  -- 3: the wire has a switch of its own to a wire with a driver, and the
  -- module is in step with that driver: a switch has no delay, so the
  -- other's 1 comes through the switch in the cycle in which the module
  -- lets go
  signal w3, v3, t3 : std_logic;
  -- 4: a bus with a weak 0, a driver of its own and a switch to a wire
  -- with a driver, the two drivers in step; the bus was forced, and
  -- released
  signal w4, a4 : std_logic;
  signal wd4, ad4 : std_logic := 'Z';
  -- 5: the same on a guarded signal, whose driver lets go by being
  -- disconnected
  signal w5 : std_logic bus;
  signal a5 : std_logic;
  signal g5 : boolean := false;
  -- 6: a wire with a weak 0 and a driver of its own, and on it through the
  -- function the port of a module that is only a switch: the net that ends
  -- at the port is changed through the switch, by no driver on the port.
  -- The wire's own driver is in step with the driver behind the switch
  signal w6, t6 : std_logic;

  signal armed : boolean := false;
  type nat_vec is array (1 to 6) of natural;
  signal ev, re : nat_vec := (others => 0);
begin
  w1 <= 'L';
  w1 <= '1' when eo = '1' else 'Z';
  u1: entity work.resolver4_pq
    port map (same(p) => same(w1), q => t1, en => ei);

  w2 <= 'L';
  w2 <= '1' when eo = '1' else 'Z';
  u2: entity work.resolver4_od
    port map (same(o) => w2, tap => t2, en => ei, armed => armed,
              events => open);

  w3 <= 'L';
  v3 <= '1' when eo = '1' else 'Z';
  tv3: entity sv2vhdl.sv_tran port map (a => v3, b => w3);
  u3: entity work.resolver4_pq
    port map (same(p) => same(w3), q => t3, en => ei);

  a4 <= ad4;
  w4 <= wd4;
  w4 <= 'L';
  t4: entity sv2vhdl.sv_tran port map (a => a4, b => w4);

  a5 <= ad4;
  weak5: process
  begin
    w5 <= 'L';
    wait;
  end process;
  own5: block (g5)
  begin
    w5 <= guarded '1';
  end block;
  t5: entity sv2vhdl.sv_tran port map (a => a5, b => w5);

  w6 <= 'L';
  w6 <= wd4;
  t6 <= ad4;
  u6: entity work.resolver4_sw port map (same(p) => same(w6), q => t6);

  c1: process (w1)
  begin
    if armed then
      ev(1) <= ev(1) + 1;
      if rising_edge(w1) then re(1) <= re(1) + 1; end if;
    end if;
  end process;

  c2: process (w2)
  begin
    if armed then
      ev(2) <= ev(2) + 1;
      if rising_edge(w2) then re(2) <= re(2) + 1; end if;
    end if;
  end process;

  c3: process (w3)
  begin
    if armed then
      ev(3) <= ev(3) + 1;
      if rising_edge(w3) then re(3) <= re(3) + 1; end if;
    end if;
  end process;

  c4: process (w4)
  begin
    if armed then
      ev(4) <= ev(4) + 1;
      if rising_edge(w4) then re(4) <= re(4) + 1; end if;
    end if;
  end process;

  c5: process (w5)
  begin
    if armed then
      ev(5) <= ev(5) + 1;
      if rising_edge(w5) then re(5) <= re(5) + 1; end if;
    end if;
  end process;

  c6: process (w6)
  begin
    if armed then
      ev(6) <= ev(6) + 1;
      if rising_edge(w6) then re(6) <= re(6) + 1; end if;
    end if;
  end process;

  check: process
    procedure all_ones (what : string) is
    begin
      assert w1 = '1' and w2 = '1' and w3 = '1' and w4 = '1' and w5 = '1'
        and w6 = '1'
        report what & ": the wires are "
          & to_string(w1 & w2 & w3 & w4 & w5 & w6) & ", not 111111"
        severity failure;
    end procedure;
  begin
    eo <= '1';
    wd4 <= '1';
    g5 <= true;
    wait for 1 ns;
    all_ones("driven from outside");
    -- The bus is forced to the value that it has, and released
    w4 <= force '1';
    wait for 1 ns;
    w4 <= release;
    wait for 1 ns;
    all_ones("after the force");
    assert a4 = '1'
      report "after the force, behind the bus's switch: " & to_string(a4)
      severity failure;
    armed <= true;
    wait for 1 ns;
    for i in 1 to 3 loop
      eo <= '0'; ei <= '1';
      wd4 <= 'Z'; ad4 <= '1';
      g5 <= false;
      wait for 1 ns;
      all_ones("handed over");
      ei <= '0'; eo <= '1';
      ad4 <= 'Z'; wd4 <= '1';
      g5 <= true;
      wait for 1 ns;
      all_ones("handed back");
    end loop;
    for k in ev'range loop
      assert ev(k) = 0 and re(k) = 0
        report "wire " & integer'image(k) & ", its driver handed over "
          & "six times: " & integer'image(ev(k)) & " event(s) on it, "
          & integer'image(re(k)) & " rising edge(s)"
        severity failure;
    end loop;
    report "PASSED handovers above a port and after a force";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A module that assigns its port of mode out at every tick, whatever the
-- value: a transaction each time.  With a switch on the port, or without
-- one.  It counts the transactions that it sees on the port itself
entity resolver4_tod is
  generic (with_sw : boolean);
  port (o : out std_logic;
        tap : inout std_logic;
        tick : in bit;
        d : in std_logic;
        seen : out natural);
end entity;

architecture a of resolver4_tod is
  signal n : natural := 0;
begin
  process (tick)
  begin
    o <= d;
  end process;

  g: if with_sw generate
    t: entity sv2vhdl.sv_tran port map (a => o, b => tap);
  end generate;

  process (o'transaction)
  begin
    if now > 0 ns then
      n <= n + 1;
    end if;
  end process;

  seen <= n;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- S'transaction and S'active of a signal that is a member of a net: a
-- transaction for each of the signal's own, and none when its net is merely
-- written (the kernel is sent to the net, not to the signal).  And the
-- wire outside a module's port is active when the port is, with a switch on
-- the port as without one
entity resolver4_tr is end entity;

architecture test of resolver4_tr is
  signal su : std_ulogic := '0';       -- no resolution function
  signal st : std_logic := '0';
  signal sn : std_ulogic := '0';       -- no switch: for comparison
  signal xu, xt : std_logic;
  signal nu, nt, nn : natural := 0;
  signal bad_u, bad_t : natural := 0;

  -- The wires outside two modules of a kind, one with a switch on its port
  signal w1, w2, tap1, tap2 : std_logic;
  signal tick : bit := '0';
  signal dd : std_logic := '1';
  signal in1, in2 : natural;
  signal nw1, nw2 : natural := 0;
begin
  tu: entity sv2vhdl.sv_tran port map (a => su, b => xu);
  tt: entity sv2vhdl.sv_tran port map (a => st, b => xt);

  w1 <= 'L';
  m1: entity work.resolver4_tod
    generic map (with_sw => true)
    port map (o => w1, tap => tap1, tick => tick, d => dd, seen => in1);
  w2 <= 'L';
  m2: entity work.resolver4_tod
    generic map (with_sw => false)
    port map (o => w2, tap => tap2, tick => tick, d => dd, seen => in2);

  c1: process (w1'transaction)
  begin
    if now > 0 ns then
      nw1 <= nw1 + 1;
    end if;
  end process;

  c2: process (w2'transaction)
  begin
    if now > 0 ns then
      nw2 <= nw2 + 1;
    end if;
  end process;

  stim: process
  begin
    -- (the modules assign a 1 four times, then a 0 twice)
    for i in 1 to 2 loop
      wait for 1 ns; su <= '1'; st <= '1'; sn <= '1'; tick <= not tick;
      wait for 1 ns; su <= '0'; st <= '0'; sn <= '0'; tick <= not tick;
    end loop;
    wait for 1 ns; su <= 'Z'; st <= 'Z'; sn <= 'Z';
    dd <= '0'; tick <= not tick;
    wait for 1 ns; tick <= not tick;
    wait;
  end process;

  cu: process (su'transaction)
  begin
    if now > 0 ns then
      nu <= nu + 1;
      if not su'active or not su'event then
        bad_u <= bad_u + 1;
      end if;
    end if;
  end process;

  ct: process (st'transaction)
  begin
    if now > 0 ns then
      nt <= nt + 1;
      if not st'active or not st'event then
        bad_t <= bad_t + 1;
      end if;
    end if;
  end process;

  cn: process (sn'transaction)
  begin
    if now > 0 ns then
      nn <= nn + 1;
    end if;
  end process;

  check: process
  begin
    wait for 10 ns;
    assert nn = 5
      report "the signal without a switch had " & integer'image(nn)
        & " transactions, not 5"
      severity failure;
    assert nu = 5 and nt = 5
      report "the signals with a switch had " & integer'image(nu) & " and "
        & integer'image(nt) & " transactions, not 5 each"
      severity failure;
    assert bad_u = 0 and bad_t = 0
      report "a transaction without the signal being active, or without an "
        & "event on it: " & integer'image(bad_u) & " and "
        & integer'image(bad_t) & " time(s)"
      severity failure;
    assert su = 'Z' and st = 'Z' and xu = 'Z' and xt = 'Z'
      report "at the end: " & to_string(su & st & xu & xt)
      severity failure;
    assert nw2 > 0 and nw1 = nw2 and in1 = in2
      report "the wire outside a module's port had " & integer'image(nw1)
        & " transactions with a switch on the port and "
        & integer'image(nw2) & " without one (the ports themselves "
        & integer'image(in1) & " and " & integer'image(in2) & ")"
      severity failure;
    assert w1 = '0' and w2 = '0' and tap1 = '0'
      report "the wires outside the modules at the end: "
        & to_string(w1 & w2 & tap1)
      severity failure;
    report "PASSED transactions";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A module that drives its port of mode out, and has in it a module that
-- drives the same port and has a switch on it.  It counts the events on its
-- port once it is armed
entity resolver4_nest is
  port (o : out std_logic;
        tap : inout std_logic;
        en, en_in : in std_logic;
        armed : in boolean;
        events, events_in : out natural);
end entity;

architecture a of resolver4_nest is
  signal n : natural := 0;
begin
  o <= '1' when en = '1' else 'Z';
  u: entity work.resolver4_od
    port map (o => o, tap => tap, en => en_in, armed => armed,
              events => events_in);

  process (o)
  begin
    if armed then
      n <= n + 1;
    end if;
  end process;

  events <= n;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A net with members at three depths -- the wire, the port of a module on
-- it, and the port of a module in that -- each with a driver of its own.
-- The driver is handed over between any two of them in one cycle: the net
-- stays at 1 on every one of its members.  (A member's value waits for its
-- whole net, which is written where the kernel comes to the outermost of
-- them.)
--
-- And a wire whose own driver goes from 'U' to 'Z' in the cycle in which a
-- 1 takes the place of a 0 behind its switch: the wire goes from 'U' to
-- '1', and was never at the '0' or the '1' in between.
entity resolver4_hand3 is end entity;

architecture test of resolver4_hand3 is
  signal wn, tn : std_logic;
  signal et, eo, ei : std_logic := '0';
  signal ev_o, ev_i : natural;
  signal ev_w, re_w : natural := 0;
  signal armed : boolean := false;

  signal wu, au : std_logic;
  signal adu : std_logic := '0';
  signal wdu, wdu_d : std_logic := 'U';
  signal ev_u, re_u : natural := 0;
begin
  wn <= 'L';
  wn <= '1' when et = '1' else 'Z';
  un: entity work.resolver4_nest
    port map (o => wn, tap => tn, en => eo, en_in => ei, armed => armed,
              events => ev_o, events_in => ev_i);

  process (wn)
  begin
    if armed then
      ev_w <= ev_w + 1;
      if rising_edge(wn) then
        re_w <= re_w + 1;
      end if;
    end if;
  end process;

  au <= adu;
  wdu_d <= wdu;
  wu <= wdu_d;
  tu: entity sv2vhdl.sv_tran port map (a => au, b => wu);

  process (wu)
  begin
    if armed then
      ev_u <= ev_u + 1;
      if rising_edge(wu) then
        re_u <= re_u + 1;
      end if;
    end if;
  end process;

  check: process
    -- The driver goes from one of the three to another in one cycle
    procedure hand (signal src, dst : out std_logic; what : string) is
    begin
      src <= '0';
      dst <= '1';
      wait for 1 ns;
      assert wn = '1' and tn = '1'
        report what & ": the wire and the tap are " & to_string(wn & tn)
        severity failure;
    end procedure;
  begin
    et <= '1';
    wait for 1 ns;
    assert wn = '1' and tn = '1' and wu = 'U'
      report "at first: " & to_string(wn & tn & wu) severity failure;
    armed <= true;
    wait for 1 ns;
    hand(et, eo, "from the wire's driver to the module's");
    hand(eo, ei, "from the module's to the inner module's");
    hand(ei, et, "from the inner module's to the wire's");
    hand(et, ei, "from the wire's to the inner module's");
    hand(ei, eo, "from the inner module's to the module's");
    hand(eo, et, "from the module's to the wire's");
    assert ev_w = 0 and re_w = 0 and ev_o = 0 and ev_i = 0
      report "a driver handed over six times between three depths: "
        & integer'image(ev_w) & " event(s) on the wire ("
        & integer'image(re_w) & " rising), " & integer'image(ev_o)
        & " on the module's port, " & integer'image(ev_i)
        & " on the inner module's"
      severity failure;

    adu <= '1';
    wdu <= 'Z';
    wait for 1 ns;
    assert wu = '1' and ev_u = 1 and re_u = 0
      report "from 'U' to '1': the wire is " & to_string(wu) & " after "
        & integer'image(ev_u) & " event(s), " & integer'image(re_u)
        & " of them a rising edge"
      severity failure;
    report "PASSED handovers between depths";
    wait;
  end process;
end architecture;

------------------------------------------------------------------------
-- Names with odd characters; what the solver has no values of

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver4_inner is
  port (p, q : inout std_logic);
end entity;

architecture a of resolver4_inner is
begin
  t: entity sv2vhdl.sv_tran port map (a => p, b => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- An instance under a label with the character in it that used to be
-- between the names of a net
entity resolver4_bar is
  port (p, q : inout std_logic);
end entity;

architecture a of resolver4_bar is
begin
  \in|ner\: entity work.resolver4_inner port map (p => p, q => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver4_odd is end entity;

architecture test of resolver4_odd is
  signal a, b : std_logic;
  signal a_d : std_logic := 'Z';

  -- A signal without a resolution function, with a switch on it: while
  -- nothing comes through the switch it has its driver's value, whatever
  -- that is
  signal su : std_ulogic := 'Z';
  signal sx : std_logic;

  -- A signal of type bit behind conversions in the switch's own port map:
  -- the solver has no values of bit, and writes none
  signal sb : bit := '0';
  signal bx : std_logic;
  signal bx_d : std_logic := 'Z';

  function to_b (v : std_logic) return bit is
  begin
    return to_bit(v);
  end function;

  function to_sl (v : bit) return std_logic is
  begin
    return to_stdulogic(v);
  end function;

  -- The same switch bound through a component: the conversions are in the
  -- switch's own port map all the same, and nvc names the net
  component sv_tran is
    port (a, b : inout std_logic);
  end component;

  for tc : sv_tran use entity sv2vhdl.sv_tran;

  signal sc : bit := '0';
  signal cx : std_logic;
begin
  a <= a_d;
  u1: entity work.resolver4_bar port map (p => a, q => b);

  tc: sv_tran port map (to_b(a) => to_sl(sc), b => cx);

  tu: entity sv2vhdl.sv_tran port map (a => su, b => sx);

  bx <= bx_d;
  tx: entity sv2vhdl.sv_tran port map (to_b(a) => to_sl(sb), b => bx);

  check: process
  begin
    a_d <= '1';
    su <= 'U';
    bx_d <= '1';
    wait for 1 ns;
    assert a = '1' and b = '1'
      report "under a label with a bar: " & to_string(a & b)
      severity failure;
    assert su = 'U' report "driven U: " & std_ulogic'image(su)
      severity failure;
    assert bit'pos(sb) <= 1
      report "a bit at position " & integer'image(bit'pos(sb))
      severity failure;
    a_d <= '0';
    su <= 'W';
    bx_d <= '0';
    wait for 1 ns;
    assert a = '0' and b = '0'
      report "under a label with a bar: " & to_string(a & b)
      severity failure;
    assert su = 'W' report "driven W: " & std_ulogic'image(su)
      severity failure;
    assert bit'pos(sb) <= 1
      report "a bit at position " & integer'image(bit'pos(sb))
      severity failure;
    a_d <= 'Z';
    su <= '-';
    wait for 1 ns;
    assert a = 'Z' and b = 'Z'
      report "under a label with a bar, released: " & to_string(a & b)
      severity failure;
    assert su = '-' report "driven -: " & std_ulogic'image(su)
      severity failure;
    report "PASSED odd names and types";
    wait;
  end process;
end architecture;

------------------------------------------------------------------------
-- A port of mode out, handed up

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A switch from a port of mode inout to a port of mode out
entity resolver4_po is
  port (p : inout std_logic;
        o : out std_logic);
end entity;

architecture a of resolver4_po is
begin
  t: entity sv2vhdl.sv_tran port map (a => p, b => o);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- The same a module further in: the port of mode out is mapped to one
entity resolver4_po2 is
  port (p : inout std_logic;
        o : out std_logic);
end entity;

architecture a of resolver4_po2 is
begin
  u: entity work.resolver4_po port map (p => p, o => o);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- And another, whose own port is of mode inout: it is a port after one
-- that has a value of its own, and so has one itself
entity resolver4_po3 is
  port (p : inout std_logic;
        o : inout std_logic);
end entity;

architecture a of resolver4_po3 is
begin
  u: entity work.resolver4_po2 port map (p => p, o => o);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A tie cell: a switch from a wire that is tied high to the cell's output
entity resolver4_tie is
  port (o : out std_logic);
end entity;

architecture a of resolver4_tie is
  signal vdd : std_logic := '1';
begin
  vdd <= '1';
  t: entity sv2vhdl.sv_tran port map (a => vdd, b => o);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver4_tie2 is
  port (o : out std_logic);
end entity;

architecture a of resolver4_tie2 is
begin
  u: entity work.resolver4_tie port map (o => o);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver4_up is end entity;

architecture test of resolver4_up is
  signal x : std_logic;
  signal y1, y2, y3 : std_logic;
  signal x_d, y3_d : std_logic := 'Z';
  signal t1, t2 : std_logic;
begin
  x <= x_d;
  y3 <= y3_d;
  u1: entity work.resolver4_po port map (p => x, o => y1);
  u2: entity work.resolver4_po2 port map (p => x, o => y2);
  u3: entity work.resolver4_po3 port map (p => x, o => y3);

  c1: entity work.resolver4_tie port map (o => t1);
  c2: entity work.resolver4_tie2 port map (o => t2);

  check: process
    procedure expect (what : string; want : std_logic_vector(1 to 4)) is
    begin
      assert x & y1 & y2 & y3 = want
        report what & ": x y1 y2 y3 are " & to_string(x & y1 & y2 & y3)
          & ", not " & to_string(want)
        severity failure;
    end procedure;
  begin
    -- Nothing has changed yet: the wires are at what their nets have
    wait for 1 ns;
    expect("nothing drives", "ZZZZ");
    assert t1 = '1' and t2 = '1'
      report "tie cells one and two modules deep: " & to_string(t1 & t2)
      severity failure;
    x_d <= '1';
    wait for 1 ns;
    expect("x driven", "1111");
    x_d <= 'Z';
    wait for 1 ns;
    expect("x released", "ZZZZ");
    -- From the far end of the deepest one: in through three ports, the
    -- outer one of mode inout, and out through the others
    y3_d <= '0';
    wait for 1 ns;
    expect("y3 driven", "0000");
    x_d <= '1';
    wait for 1 ns;
    expect("y3 at 0 against x at 1", "XXXX");
    x_d <= 'Z';
    y3_d <= 'Z';
    wait for 1 ns;
    expect("released", "ZZZZ");
    report "PASSED out ports handed up";
    wait;
  end process;
end architecture;

------------------------------------------------------------------------
-- A net that ends at a port

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- The module drives an element of its port and has a switch on it
entity resolver4_vo is
  port (o : out std_logic_vector(1 downto 0);
        x : inout std_logic;
        en, d : in std_logic);
end entity;

architecture a of resolver4_vo is
begin
  o(1) <= d when en = '1' else 'Z';
  o(0) <= 'Z';
  t: entity sv2vhdl.sv_tran port map (a => o(1), b => x);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- The port is mapped in parts, each through a conversion: what is on an
-- element of it does not go through as one wire.  The element is its
-- net's signal, and what it is mapped to has the net's value through the
-- conversion, as that of a source
entity resolver4_part is end entity;

architecture test of resolver4_part is
  signal s1, s0 : std_logic;
  signal x, y : std_logic;
  signal x_d : std_logic := 'Z';
  signal en, d : std_logic := '0';

  function same (v : std_logic) return std_logic is
  begin
    return v;
  end function;
begin
  x <= x_d;
  u: entity work.resolver4_vo
    port map (same(o(1)) => s1, same(o(0)) => s0, x => x, en => en, d => d);

  -- What the port is mapped to is a net of its own, with a switch on it:
  -- what the solver writes on the port's net comes to it through the
  -- function, in the same cycle, and goes on from there
  ty: entity sv2vhdl.sv_tran port map (a => s1, b => y);

  check: process
    procedure expect (what : string; want : std_logic_vector(1 to 3)) is
    begin
      assert s1 & x & y = want
        report what & ": s1, x and y are " & to_string(s1 & x & y)
          & ", not " & to_string(want)
        severity failure;
    end procedure;
  begin
    en <= '1';
    d <= '1';
    wait for 1 ns;
    expect("driven inside", "111");
    en <= '0';
    wait for 1 ns;
    expect("released", "ZZZ");
    x_d <= '0';
    wait for 1 ns;
    expect("driven on x", "000");
    report "PASSED a net that ends at a port";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- One of a grid: the module's own driver comes `own` cycles after `go`,
-- the driver of the wire behind its switch `far` cycles after it
entity resolver4_cell is
  generic (own, far : natural);
  port (go : in std_logic;
        s1, x : out std_logic);
end entity;

architecture a of resolver4_cell is
  signal co : std_logic_vector(0 to own) := (others => '0');
  signal cf : std_logic_vector(0 to far) := (others => '0');
  signal xw, sw, s0 : std_logic;

  function same (v : std_logic) return std_logic is
  begin
    return v;
  end function;
begin
  co(0) <= go;
  go1: for i in 1 to own generate
    co(i) <= co(i - 1);
  end generate;

  cf(0) <= go;
  gf1: for i in 1 to far generate
    cf(i) <= cf(i - 1);
  end generate;

  xw <= '1' when cf(far) = '1' else 'Z';
  u: entity work.resolver4_vo
    port map (same(o(1)) => sw, same(o(0)) => s0, x => xw,
              en => co(own), d => 'L');
  s1 <= sw;
  x <= xw;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- The port changes twice in one cycle: by its own driver (to a weak 0)
-- and by what its switch brings (a 1).  The conversion to the signal that
-- the port is mapped to has run for the first in that cycle, and has to
-- run again for the second.  In which of the cells the two fall into one
-- cycle depends on how many cycles a switch takes: all of them have to
-- end with the 1
entity resolver4_twice is end entity;

architecture test of resolver4_twice is
  constant n : natural := 4;
  signal go : std_logic := '0';
  type grid is array (0 to n, 0 to n) of std_logic;
  signal s1, x : grid;
begin
  go_own: for a in 0 to n generate
    go_far: for b in 0 to n generate
      c: entity work.resolver4_cell
        generic map (own => a, far => b)
        port map (go => go, s1 => s1(a, b), x => x(a, b));
    end generate;
  end generate;

  check: process
  begin
    wait for 1 ns;
    go <= '1';
    wait for 1 ns;
    for a in 0 to n loop
      for b in 0 to n loop
        assert s1(a, b) = '1' and x(a, b) = '1'
          report "own driver " & integer'image(a) & " and far driver "
            & integer'image(b) & " cycles after go: s1 "
            & std_logic'image(s1(a, b)) & " x " & std_logic'image(x(a, b))
          severity failure;
      end loop;
    end loop;
    report "PASSED a port that changes twice in a cycle";
    wait;
  end process;
end architecture;

------------------------------------------------------------------------
-- Loops

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A port of mode out that the module drives, and a switch from it to a
-- port of mode inout
entity resolver4_oi is
  port (o : out std_logic;
        x : inout std_logic;
        en, d : in std_logic);
end entity;

architecture a of resolver4_oi is
begin
  o <= d when en = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => o, b => x);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A transmission gate: two switches between the same two ports, one on
-- while its control is 1 and one while its control is 0
entity resolver4_tg is
  port (p, q : inout std_logic;
        en, enb : in std_logic);
end entity;

architecture a of resolver4_tg is
begin
  tn: entity sv2vhdl.sv_tranif1 port map (a => p, b => q, ctrl => en);
  tp: entity sv2vhdl.sv_tranif0 port map (a => p, b => q, ctrl => enb);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver4_loop is end entity;

architecture test of resolver4_loop is
  -- The two ports of the module on one signal
  signal l1 : std_logic;
  -- One on each of two signals that a switch outside joins as well
  signal l2a, l2b : std_logic;
  -- Two such modules head to tail
  signal l3a, l3b : std_logic;
  signal en, d : std_logic := '0';

  -- Two switches in parallel, and three
  signal pa, pb : std_logic;
  signal ta, tb : std_logic;
  signal pa_d, pb_d, ta_d : std_logic := 'Z';

  -- A transmission gate in a module, and a second way round it
  signal ga, gb : std_logic;
  signal ga_d : std_logic := 'Z';
  signal gen, genb : std_logic := '0';

  -- A net between two bundles: what comes over one goes on over the other
  signal ca, cb, cc : std_logic;
  signal ca_d, cc_d : std_logic := 'Z';
begin
  u1: entity work.resolver4_oi
    port map (o => l1, x => l1, en => en, d => d);

  u2: entity work.resolver4_oi
    port map (o => l2a, x => l2b, en => en, d => d);
  t2: entity sv2vhdl.sv_tran port map (a => l2a, b => l2b);

  u3: entity work.resolver4_oi
    port map (o => l3a, x => l3b, en => en, d => d);
  u4: entity work.resolver4_oi
    port map (o => l3b, x => l3a, en => '0', d => '0');

  pa <= pa_d;
  pb <= pb_d;
  p1: entity sv2vhdl.sv_tran port map (a => pa, b => pb);
  p2: entity sv2vhdl.sv_tran port map (a => pb, b => pa);

  ta <= ta_d;
  q1: entity sv2vhdl.sv_tran port map (a => ta, b => tb);
  q2: entity sv2vhdl.sv_tran port map (a => ta, b => tb);
  q3: entity sv2vhdl.sv_tran port map (a => tb, b => ta);

  ga <= ga_d;
  ug: entity work.resolver4_tg
    port map (p => ga, q => gb, en => gen, enb => genb);

  ca <= ca_d;
  cc <= cc_d;
  c1: entity sv2vhdl.sv_tran port map (a => ca, b => cb);
  c2: entity sv2vhdl.sv_tran port map (a => ca, b => cb);
  c3: entity sv2vhdl.sv_tran port map (a => cb, b => cc);
  c4: entity sv2vhdl.sv_tran port map (a => cc, b => cb);

  check: process
    procedure expect (what : string; got, want : std_logic_vector) is
    begin
      assert got = want
        report what & ": " & to_string(got) & ", not " & to_string(want)
        severity failure;
    end procedure;
  begin
    -- A value goes round, and goes when its driver lets go
    en <= '1';
    d <= '1';
    wait for 1 ns;
    expect("module across one signal", l1 & l1, "11");
    expect("module beside a switch", l2a & l2b, "11");
    expect("two modules head to tail", l3a & l3b, "11");
    d <= '0';
    wait for 1 ns;
    expect("module across one signal", l1 & l1, "00");
    expect("module beside a switch", l2a & l2b, "00");
    expect("two modules head to tail", l3a & l3b, "00");
    en <= '0';
    wait for 1 ns;
    expect("module across one signal, released", l1 & l1, "ZZ");
    expect("module beside a switch, released", l2a & l2b, "ZZ");
    expect("two modules head to tail, released", l3a & l3b, "ZZ");

    pa_d <= '1';
    ta_d <= '1';
    wait for 1 ns;
    expect("two switches in parallel", pa & pb, "11");
    expect("three switches in parallel", ta & tb, "11");
    pa_d <= 'Z';
    ta_d <= '0';
    wait for 1 ns;
    expect("two switches in parallel, released", pa & pb, "ZZ");
    expect("three switches in parallel", ta & tb, "00");
    pb_d <= '0';
    ta_d <= 'Z';
    wait for 1 ns;
    expect("two switches in parallel, from the other side", pa & pb, "00");
    expect("three switches in parallel, released", ta & tb, "ZZ");
    pa_d <= '1';
    wait for 1 ns;
    expect("two switches in parallel, 1 against 0", pa & pb, "XX");
    pa_d <= 'Z';
    pb_d <= 'Z';
    wait for 1 ns;
    expect("two switches in parallel, released again", pa & pb, "ZZ");

    -- The gate: on by both halves, by one, by neither
    gen <= '1';
    genb <= '0';
    ga_d <= '1';
    wait for 1 ns;
    expect("transmission gate on", ga & gb, "11");
    ga_d <= '0';
    wait for 1 ns;
    expect("transmission gate on", ga & gb, "00");
    genb <= '1';
    ga_d <= '1';
    wait for 1 ns;
    expect("transmission gate, one half on", ga & gb, "11");
    gen <= '0';
    wait for 1 ns;
    expect("transmission gate off", ga & gb, "1Z");
    gen <= '1';
    genb <= '0';
    wait for 1 ns;
    expect("transmission gate on again", ga & gb, "11");
    ga_d <= 'Z';
    wait for 1 ns;
    expect("transmission gate released", ga & gb, "ZZ");

    -- Through two bundles in a row, one way and the other
    ca_d <= '1';
    wait for 1 ns;
    expect("two bundles in a row", ca & cb & cc, "111");
    ca_d <= 'Z';
    cc_d <= '0';
    wait for 1 ns;
    expect("two bundles in a row, from the other end", ca & cb & cc, "000");
    cc_d <= 'Z';
    wait for 1 ns;
    expect("two bundles in a row, released", ca & cb & cc, "ZZZ");

    report "PASSED loops";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- Three nets in a ring: no tree of nets, however switches between the
-- same two are bundled
entity resolver4_ring is end entity;

architecture test of resolver4_ring is
  signal a, b, c : std_logic;
  signal a_d : std_logic := 'Z';
begin
  a <= a_d;
  t1: entity sv2vhdl.sv_tran port map (a => a, b => b);
  t2: entity sv2vhdl.sv_tran port map (a => b, b => c);
  t3: entity sv2vhdl.sv_tran port map (a => c, b => a);

  check: process
  begin
    a_d <= '1';
    wait for 1 ns;
    assert a = '1' and b = '1' and c = '1'
      report "ring driven: " & to_string(a & b & c) severity failure;
    report "PASSED a ring passes what is driven onto it";
    wait;
  end process;
end architecture;

------------------------------------------------------------------------
-- Size

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A pad cell: a driver with an enable, and a switch to the bus
entity resolver4_pad is
  port (bus_io : inout std_logic;
        d, oe : in std_logic);
end entity;

architecture a of resolver4_pad is
  signal n : std_logic;
begin
  n <= d when oe = '1' else 'Z';
  t: entity sv2vhdl.sv_tran port map (a => n, b => bus_io);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity resolver4_bus is
  generic (n : positive);
  port (ok : out boolean := false);
end entity;

architecture test of resolver4_bus is
  signal b : std_logic;
  signal d, oe : std_logic_vector(0 to n - 1) := (others => '0');
  signal seen : std_logic;
begin
  g: for i in 0 to n - 1 generate
    u: entity work.resolver4_pad
      port map (bus_io => b, d => d(i), oe => oe(i));
  end generate;
  seen <= b;

  check: process
    procedure expect (what : string; want : std_logic) is
    begin
      assert b = want and seen = want
        report "bus of " & integer'image(n) & ", " & what & ": "
          & std_logic'image(b) & " read as " & std_logic'image(seen)
          & ", not " & std_logic'image(want)
        severity failure;
    end procedure;
  begin
    oe(0) <= '1';
    d(0) <= '1';
    wait for 1 ns;
    expect("first pad drives 1", '1');
    d(0) <= '0';
    wait for 1 ns;
    expect("first pad drives 0", '0');
    oe(0) <= '0';
    oe(n - 1) <= '1';
    d(n - 1) <= '1';
    wait for 1 ns;
    expect("last pad drives 1", '1');
    oe(n - 1) <= '0';
    wait for 1 ns;
    expect("no pad drives", 'Z');
    oe(0) <= '1';
    oe(n - 1) <= '1';
    d(0) <= '0';
    d(n - 1) <= '1';
    wait for 1 ns;
    expect("two pads drive 0 and 1", 'X');
    ok <= true;
    wait;
  end process;
end architecture;

entity resolver4_big is end entity;

architecture test of resolver4_big is
  signal ok64, ok70 : boolean;
begin
  b64: entity work.resolver4_bus generic map (n => 64) port map (ok => ok64);
  b70: entity work.resolver4_bus generic map (n => 70) port map (ok => ok70);

  process
  begin
    wait for 10 ns;
    assert ok64 and ok70 report "a bus did not end its test" severity failure;
    report "PASSED big nets";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- A switch `depth` modules deep, the instances under a long label
entity resolver4_deep is
  generic (depth : natural);
  port (p, q : inout std_logic);
end entity;

architecture a of resolver4_deep is
begin
  leaf: if depth = 0 generate
    t: entity sv2vhdl.sv_tran port map (a => p, b => q);
  end generate;
  more: if depth > 0 generate
    a_label_of_thirty_characters_x:
      entity work.resolver4_deep
        generic map (depth => depth - 1) port map (p => p, q => q);
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

entity resolver4_long is end entity;

architecture test of resolver4_long is
  signal u, x : std_logic;     -- a pair of wires, a switch between them
  signal w, y : std_logic;     -- another pair, its switch twelve modules deep
  signal ud, wd : std_logic := 'Z';
begin
  u <= ud;
  w <= wd;
  t0: entity sv2vhdl.sv_tran port map (a => u, b => x);
  ubig: entity work.resolver4_deep
    generic map (depth => 12) port map (p => w, q => y);

  check: process
    procedure expect (what : string; want : std_logic_vector(1 to 4)) is
    begin
      assert u & x & w & y = want
        report what & ": u x w y are " & to_string(u & x & w & y)
          & ", not " & to_string(want)
        severity failure;
    end procedure;
  begin
    ud <= '1';
    wd <= '0';
    wait for 1 ns;
    expect("u at 1, w at 0", "1100");
    ud <= '0';
    wd <= '1';
    wait for 1 ns;
    expect("u at 0, w at 1", "0011");
    ud <= 'Z';
    wait for 1 ns;
    expect("u released", "ZZ11");
    ud <= '1';
    wd <= 'Z';
    wait for 1 ns;
    expect("w released", "11ZZ");
    report "PASSED long names";
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
library sv2vhdl;

-- Two wires `depth` modules deep whose names are long and begin alike,
-- each between two switches
entity resolver4_deepw is
  generic (depth : natural);
  port (p, q, r, s : inout std_logic);
end entity;

architecture a of resolver4_deepw is
begin
  leaf: if depth = 0 generate
    signal a_wire_with_a_name_that_is_long_enough_to_pass_the_limit_alpha,
           a_wire_with_a_name_that_is_long_enough_to_pass_the_limit_bravo
      : std_logic;
  begin
    t1: entity sv2vhdl.sv_tran
      port map (a => p,
                b => a_wire_with_a_name_that_is_long_enough_to_pass_the_limit_alpha);
    t2: entity sv2vhdl.sv_tran
      port map (a => a_wire_with_a_name_that_is_long_enough_to_pass_the_limit_alpha,
                b => q);
    t3: entity sv2vhdl.sv_tran
      port map (a => r,
                b => a_wire_with_a_name_that_is_long_enough_to_pass_the_limit_bravo);
    t4: entity sv2vhdl.sv_tran
      port map (a => a_wire_with_a_name_that_is_long_enough_to_pass_the_limit_bravo,
                b => s);
  end generate;
  more: if depth > 0 generate
    a_label_of_thirty_characters_x:
      entity work.resolver4_deepw
        generic map (depth => depth - 1)
        port map (p => p, q => q, r => r, s => s);
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- One so deep that the plugin does not keep its name; and wires whose
-- names it does not keep whole, under instances whose names it does
entity resolver4_toolong is end entity;

architecture test of resolver4_toolong is
  signal w, y : std_logic;
  signal wp, wq, wr, ws : std_logic;
begin
  ubig: entity work.resolver4_deep
    generic map (depth => 20) port map (p => w, q => y);

  wp <= '1';
  wr <= '0';
  unet: entity work.resolver4_deepw
    generic map (depth => 12)
    port map (p => wp, q => wq, r => wr, s => ws);

  check: process
  begin
    wait for 500 ps;
    -- The two wires are not one: the 1 and the 0 do not meet
    assert wp = '1' and wr = '0'
      report "wires with long names: " & to_string(wp & wr)
      severity failure;
    -- ... and each of them passes what is driven on it
    assert wq = '1' and ws = '0'
      report "behind the wires with long names: " & to_string(wq & ws)
      severity failure;
    report "PASSED long names apart";
    wait;
  end process;
end architecture;
EOF

nvc --std=2040 -a test.vhd

# Events: edges on the other side of a switch, and outside a module that
# makes its clock on a port of mode out
nvc --std=2040 -e resolver4_ev
nvc --std=2040 -r --stop-time=20ns --load=$plugin resolver4_ev >ev.txt 2>&1 \
  || { cat ev.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning\|--- Net: " ev.txt
grep -q "PASSED events" ev.txt
grep -q "kernel solver took 6 net(s), 0 declined" ev.txt
if grep -q "Warning: resolver" ev.txt; then exit 1; fi
# The module's clock is the net of the signal outside, with the clock
# gate's pin on it
grep -q -- "--- Net: .resolver4_ev.clk  (3 endpoints)" ev.txt
grep -q "  through: .resolver4_ev.u.c" ev.txt

# A driver handed over in one cycle: the bus does not move
nvc --std=2040 -e resolver4_hand
nvc --std=2040 -r --stop-time=20ns --load=$plugin resolver4_hand \
  >hand.txt 2>&1 || { cat hand.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning" hand.txt
grep -q "PASSED handovers" hand.txt
if grep -q "Warning: \|kernel declined" hand.txt; then exit 1; fi

# ... nor does what a net's value goes into (the wire above a port at which
# a net ends), nor a bus after a force and a release, nor a guarded one
nvc --std=2040 -e resolver4_hand2
nvc --std=2040 -r --stop-time=20ns --load=$plugin resolver4_hand2 \
  >hand2.txt 2>&1 || { cat hand2.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning\|--- Net: " hand2.txt
grep -q "PASSED handovers above a port and after a force" hand2.txt
if grep -q "Warning: \|kernel declined" hand2.txt; then exit 1; fi
# The nets of the modules' switches end at their ports
grep -q -- "--- Net: .resolver4_hand2.u1.p  (2 endpoints)" hand2.txt
grep -q -- "--- Net: .resolver4_hand2.u2.o  (2 endpoints)" hand2.txt
grep -q -- "--- Net: .resolver4_hand2.u3.p  (2 endpoints)" hand2.txt
grep -q -- "--- Net: .resolver4_hand2.u6.p  (2 endpoints)" hand2.txt
[ $(grep -c "  ends at a port of its module" hand2.txt) = 4 ]
if grep -q -- "--- Net: .resolver4_hand2.w[12] " hand2.txt; then exit 1; fi

# S'transaction of a member of a net: one for each transaction of its own
nvc --std=2040 -e resolver4_tr
nvc --std=2040 -r --stop-time=20ns --load=$plugin resolver4_tr >tr.txt 2>&1   || { cat tr.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning" tr.txt
grep -q "PASSED transactions" tr.txt
if grep -q "Warning: \|kernel declined" tr.txt; then exit 1; fi
grep -q "kernel solver took 6 net(s), 0 declined" tr.txt

# ... nor a net with members at three depths, each with a driver of its own
nvc --std=2040 -e resolver4_hand3
nvc --std=2040 -r --stop-time=20ns --load=$plugin resolver4_hand3 >hand3.txt 2>&1 || { cat hand3.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning\|--- Net: " hand3.txt
grep -q "PASSED handovers between depths" hand3.txt
if grep -q "Warning: \|kernel declined" hand3.txt; then exit 1; fi
grep -q -- "--- Net: .resolver4_hand3.wn  (2 endpoints)" hand3.txt
grep -q "  through: .resolver4_hand3.un.u.o" hand3.txt
grep -q "kernel solver took 4 net(s), 0 declined" hand3.txt

# Names with odd characters, a signal without a resolution function, and
# a signal of a type that the solver has no values of
nvc --std=2040 -e resolver4_odd
nvc --std=2040 -r --stop-time=20ns --load=$plugin resolver4_odd \
  >odd.txt 2>&1 || { cat odd.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning\|on one net\|--- Net: " odd.txt
grep -q "PASSED odd names and types" odd.txt
if grep -q "Warning: \|kernel declined\|on one net" odd.txt; then exit 1; fi
grep -q -- "--- Net: .resolver4_odd.a  (2 endpoints)" odd.txt
grep -q -- "--- Net: .resolver4_odd.sc  (2 endpoints)" odd.txt
grep -q -- "--- Net: .resolver4_odd.b  (2 endpoints)" odd.txt

# A port of mode out under the ports of the modules around it: each of
# them is a member of the net of the signal furthest out
nvc --std=2040 -e resolver4_up
nvc --std=2040 -r --stop-time=20ns --load=$plugin resolver4_up >up.txt 2>&1 \
  || { cat up.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning\|--- Net: " up.txt
grep -q "PASSED out ports handed up" up.txt
if grep -q "Warning: \|kernel declined" up.txt; then exit 1; fi
grep -q "kernel solver took 8 net(s), 0 declined" up.txt
grep -q -- "--- Net: .resolver4_up.x  (4 endpoints)" up.txt
grep -q -- "--- Net: .resolver4_up.y3  (2 endpoints)" up.txt
grep -q "  through: .resolver4_up.u3.u.u.o" up.txt
grep -q -- "--- Net: .resolver4_up.t2  (2 endpoints)" up.txt

# A net that ends at a port: what the port is mapped to has its value
nvc --std=2040 -e resolver4_part
nvc --std=2040 -r --stop-time=20ns --load=$plugin resolver4_part \
  >part.txt 2>&1 || { cat part.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning\|--- Net: " part.txt
grep -q "PASSED a net that ends at a port" part.txt
if grep -q "Warning: \|kernel declined" part.txt; then exit 1; fi
grep -q -- "--- Net: .resolver4_part.u.o(1)  (2 endpoints)" part.txt
grep -q "  ends at a port of its module" part.txt
grep -q -- "--- Net: .resolver4_part.s1  (2 endpoints)" part.txt

nvc --std=2040 -e resolver4_twice
nvc --std=2040 -r --stop-time=20ns --load=$plugin resolver4_twice \
  >twice.txt 2>&1 || { cat twice.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning" twice.txt
grep -q "PASSED a port that changes twice in a cycle" twice.txt
if grep -q "Warning: \|kernel declined" twice.txt; then exit 1; fi

# Loops: nothing stays on a net after its driver let go
nvc --std=2040 -e resolver4_loop
NVC_PORT_NETS_CHECK=$PWD/check.txt \
  nvc --std=2040 -r --stop-time=40ns --load=$plugin resolver4_loop \
  >loop.txt 2>&1 || { cat loop.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning\|on one net\|--- Net: " loop.txt
grep -q "PASSED loops" loop.txt
if grep -q "Warning: \|kernel declined" loop.txt; then exit 1; fi
# The module with both its ports on one signal: its switch is left out
grep -q "the two ends of .resolver4_loop.u1.t are on one net, .resolver4_loop.l1:" loop.txt
if grep -q -- "--- Net: .resolver4_loop.l1 " loop.txt; then exit 1; fi
# The nets are those of the signals: the module's switch and the one
# outside are both on l2a and on l2b
grep -q -- "--- Net: .resolver4_loop.l2a  (3 endpoints)" loop.txt
grep -q -- "--- Net: .resolver4_loop.l2b  (3 endpoints)" loop.txt
grep -q -- "--- Net: .resolver4_loop.cb  (5 endpoints)" loop.txt
# The net that the kernel has for a pin, and the one that its port map's
# actual names, are one for every pin of the design
if [ -s check.txt ]; then cat check.txt; exit 1; fi

# A ring of three nets: the plugin says that it is one -- in a note, where
# the kernel's solver passes the values through all its switches itself and
# solves the ring as a whole; with the switches left to their processes it
# warns, as what goes round such a ring may stay
nvc --std=2040 -e resolver4_ring
nvc --std=2040 -r --stop-time=10ns --load=$plugin resolver4_ring \
  >ring.txt 2>&1 || { cat ring.txt; exit 1; }
grep "kernel solver\|PASSED\|Warning\|in a ring" ring.txt
grep -q "PASSED a ring passes what is driven onto it" ring.txt
if grep -q "Warning: " ring.txt; then exit 1; fi
grep -q "switches join nets in a ring, 1 time(s): .* solves the nets of a ring as a whole" ring.txt
SV2VHDL_PROC_SWITCHES=1 nvc --std=2040 -r --stop-time=10ns --load=$plugin \
  resolver4_ring >ring_proc.txt 2>&1 || { cat ring_proc.txt; exit 1; }
grep -q "PASSED a ring passes what is driven onto it" ring_proc.txt
[ $(grep -c "Warning: resolver" ring_proc.txt) = 1 ]
grep -q "switches join nets in a ring, 1 time(s): .* may stay on it after its driver let go" ring_proc.txt
# ... and not of switches in parallel, or of nets in a row
if grep -q "in a ring" loop.txt ev.txt; then exit 1; fi

# Buses of 64 and of 70 pad cells
nvc --std=2040 -e resolver4_big
nvc --std=2040 -r --stop-time=20ns --load=$plugin resolver4_big \
  >big.txt 2>&1 || { cat big.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning\|\.b  (" big.txt
grep -q "PASSED big nets" big.txt
if grep -q "Warning: \|kernel declined" big.txt; then exit 1; fi
grep -q -- "--- Net: .resolver4_big.b64.b  (65 endpoints)" big.txt
grep -q -- "--- Net: .resolver4_big.b70.b  (71 endpoints)" big.txt
grep -q "kernel solver took 136 net(s), 0 declined" big.txt

# Long names: the deep switch is on its own two wires
nvc --std=2040 -e resolver4_long
nvc --std=2040 -r --stop-time=10ns --load=$plugin resolver4_long \
  >long.txt 2>&1 || { cat long.txt; exit 1; }
grep "kernel solver took\|kernel declined\|PASSED\|Warning\|--- Net: " long.txt
grep -q "PASSED long names" long.txt
if grep -q "Warning: \|kernel declined" long.txt; then exit 1; fi
grep -q "kernel solver took 4 net(s), 0 declined" long.txt
for n in u x w y; do
  grep -q -- "--- Net: .resolver4_long.$n  (2 endpoints)" long.txt
done
# (the names that w is reached by have nearly 3000 characters together,
# the longest of them over 400)
[ $(grep "  through: .resolver4_long.ubig" long.txt | wc -c) -gt 5000 ]

# A pin under a name that is longer than the plugin keeps is on no net:
# the plugin says so (it put the pin on a net by a name cut short).  A net
# whose own name is longer is known by a name that is short for it: its
# pins are on it, and two such nets whose names begin alike are two
nvc --std=2040 -e resolver4_toolong
nvc --std=2040 -r --stop-time=1ns --load=$plugin resolver4_toolong   >toolong.txt 2>&1 || { cat toolong.txt; exit 1; }
grep "kernel solver took\|kernel declined\|Warning\|short for" toolong.txt | cut -c1-300
grep -q "PASSED long names apart" toolong.txt
# (one switch too deep)
[ $(grep -c "Warning: resolver" toolong.txt) = 1 ]
grep -q "the name of t, below .*, has more than the 511 characters that are kept" toolong.txt
# What is left out is on no net: none that the kernel has to decline, and
# none by a name cut short
if grep -q "kernel declined\|cannot tell\|the name of the net of" toolong.txt
then
  exit 1
fi
# The two wires, each with its two switches on it
[ $(grep -c -- "--- Net: .*~[0-9a-f]*~  (3 endpoints)" toolong.txt) = 2 ]
[ $(grep -c "  short for a name of 5[0-9][0-9] characters, which ends .*_limit_alpha$" toolong.txt) = 1 ]
[ $(grep -c "  short for a name of 5[0-9][0-9] characters, which ends .*_limit_bravo$" toolong.txt) = 1 ]
grep -q "kernel solver took 6 net(s), 0 declined" toolong.txt
