# STD_MX VHDL Extensions for SystemVerilog Translation

## Overview

The `--std=2040` (STD_MX) mode extends VHDL to support constructs needed for
translating SystemVerilog netlists into simulatable VHDL. These extensions are
implemented in the NVC simulator fork and are not part of any IEEE VHDL standard.

The core problem: SystemVerilog has a rich wire/net model with strength-aware
resolution, bidirectional `tran` gates, and immediate (`blocking`) assignments.
Standard VHDL has none of these. STD_MX bridges the gap by adding implicit
signals, deposit assignments, and a resolution network architecture.

## Implicit Signal Attributes

Semantically, signal/port declarations create composite objects: a net connection
and drivers and receivers. A bare signal name is actually an alias for a driver
when used in the LHS of an assignment, and a receiver alias when on the RHS. The
extennsions here just make those explicitly accessible, and add extra capability
to support bidirectional modeling.

While Verilog and VHDL stanndards don't mention receivers and multi-target
resolution, it should be noted that doing something like back-annotating with SDF
breaks up a net and creates multiple receivers, so support is there already for
these constructs.

The second extension is to allow external generation of resolver code, recognizing
that the driver/receiver constructs can be treated as signals which are input/output
to an entity/architecture that is just described with regular VHDL - similar to
the connect-module construct in Verilog-AMS. Those architectures can be used as a
bridge to external simulators for federated/mixed-signal simulation.

For mixed-signal simulation the main constraint on port connnections is nature and
discipline compatibility (as well as dimensionality), types belong to the drivers
and receivers and not to the wire, so the extended VHDL largely ignores port types
in the resolution process. Resolution for electrical connections requires resolving
Voltage in one direction and current in another. 

Operations in the resolvers need to be zero-time, so we are also adding Verilog's
blocking assignment for signals, which is also needed for faithful translation of
SystemVerilog.

### 'DRIVER

Each signal in STD_MX mode has an implicit `'DRIVER` signal that represents
what this particular driver is asserting onto the net.

- **Type**: Determined by the assignment context (typically `logic3ds` for
  strength-aware gates), NOT by the port declaration type.
- **Write**: `y'driver <= value after delay;` or `y'driver := value;`
- **Read**: Via VHDL-2008 external names in the resolver:
  `<< signal .wrapper.dut.instance.port.driver : logic3ds >>`
- **External name path**: `.signal.driver` maps to internal name `signal$driver`

### 'RECEIVER

Each signal has an implicit `'RECEIVER` signal that represents the resolved
value that the outside world is providing to this signal.

- **Type**: Determined by the assignment context (typically `std_logic` for
  resolved output).
- **Write**: Only by the resolution network via deposit: `rcv := value;`
- **Read**: Implicitly -- in STD_MX mode, `x` on the RHS of an expression
  is equivalent to `x'receiver`.
- **External name path**: `.signal.receiver` maps to internal name `signal$receiver`

### 'OTHER

Each signal has an implicit `'OTHER` signal used in bidirectional (tran) gate
resolution, representing what all OTHER drivers on the net are asserting
(excluding this endpoint's own driver).

- **Type**: Same as 'DRIVER (determined by assignment context).
- **Write**: Only by the resolution network.
- **Read**: By the gate/primitive to know what others are driving.
- **External name path**: `.signal.other` maps to internal name `signal$other`

### RHS Aliasing Rules

In STD_MX mode, signal references on the right-hand side of expressions are
implicitly aliased:

| Expression | Equivalent to | Meaning |
|-----------|---------------|---------|
| `x` (RHS) | `x'receiver` | What the resolved net value is |
| `x'driver` (RHS) | `x` (the raw signal) | What this driver is asserting |

This means a gate that writes `y'driver := L3DS_1` and later reads `y` will
see the resolved value from all drivers, not its own driven value.

## Deposit Assignment (`:=` for signals)

STD_MX adds the `:=` operator for signal targets (T_DEPOSIT), providing
immediate value update without delta-cycle scheduling.

```vhdl
signal_name := value;  -- Immediate deposit, no delta delay
```

### Semantics

- Writes directly to the signal's effective value buffer (nexus_effective)
- Does NOT create a SOURCE_DRIVER on the signal's nexus
- Triggers wakeup of processes sensitive to the signal
- Propagates through output chains (SOURCE_PORT, SOURCE_IMPLICIT) via
  deferred driving update (one delta cycle propagation)
- Contrast with `<=` which schedules a waveform for the next delta cycle

### Use case

The resolution network deposits computed values into 'RECEIVER signals:
```vhdl
alias rcv is << signal .wrapper.dut.y.receiver : std_logic >>;
-- ...
rcv := resolved_value;  -- Immediate update
```

## Strength-Aware Types

### logic3d (3-bit encoded)

Compact 3-bit encoding for logic values with strength information:
- Bit 0: value (0 or 1)
- Bit 1: strength (0=weak, 1=strong)
- Bit 2: uncertain (0=known, 1=unknown/X)

Defined in `logic3d_types_pkg`.

### logic3ds (4-byte record)

Full strength-aware type for detailed resolution:

```vhdl
type logic3ds is record
    value    : integer range 0 to 255;   -- 0=low, 255=high
    strength : l3ds_strength;            -- ST_HIGHZ..ST_SUPPLY (0..10)
    flags    : l3ds_flags;               -- FL_KNOWN, FL_UNKNOWN, etc.
    reserved : integer range 0 to 255;
end record;
```

Key constants:
| Constant | value | strength | flags |
|----------|-------|----------|-------|
| L3DS_0 | 0 | ST_STRONG (8) | FL_KNOWN (0) |
| L3DS_1 | 255 | ST_STRONG (8) | FL_KNOWN (0) |
| L3DS_X | 0 | ST_STRONG (8) | FL_UNKNOWN (1) |
| L3DS_Z | 0 | ST_HIGHZ (0) | FL_KNOWN (0) |

Defined in `logic3ds_pkg` with resolution function `l3ds_resolve`.

## Resolution Network Architecture

The resolution network resolves multi-driver nets using a plugin-based
architecture that operates alongside the main simulation.

### Components

1. **VHPI Plugin** (`resolver.c`): Walks the design hierarchy at elaboration
   time, discovers nets with multiple endpoints, groups them by actual signal.

2. **Python Generator** (`sv2vhdl_resolver.py`): Generates per-net VHDL
   resolver entities and a wrapper entity.

3. **Wrapper Entity**: Top-level entity that instantiates the DUT and all
   resolver entities side by side.

### Signal Flow

```
Gate Process           Resolution Network         Parent Signal
     |                       |                        |
     |-- y'driver := val --> |                        |
     |                  [read via external name]      |
     |                       |                        |
     |                  resolve(all drivers)          |
     |                       |                        |
     |                  rcv := result  ------------> y (= y'receiver)
     |                       |                        |
```

### Per-Net Resolution

For N endpoints on the same net:

- **N=2** (common tran case): Simple swap
  ```vhdl
  rcv_0 := drv_1;  -- endpoint 0 sees what endpoint 1 drives
  rcv_1 := drv_0;  -- endpoint 1 sees what endpoint 0 drives
  ```

- **N>2**: Each receiver gets the resolution of all other drivers
  ```vhdl
  rcv_i := resolve(drv_0, drv_1, ..., drv_{i-1}, drv_{i+1}, ..., drv_{N-1});
  ```

### External Name Convention

The resolver accesses implicit signals via VHDL-2008 external names:
```vhdl
alias drv_0 is << signal .wrapper.dut.inst.port.driver : logic3ds >>;
alias rcv   is << signal .wrapper.dut.signal.receiver  : std_logic >>;
```

Path mapping: `.signal.driver` -> `signal$driver`, `.signal.other` -> `signal$other`

## Nets and Hierarchy

A *pin* is a port of an instance whose architecture uses the port's
`'driver` / `'other` (a switch, an end of a wire that is resolved by its
type).  The plugin puts the pins of a design on nets, and a net is one wire
whatever modules its pins are in.

### What a net is

nvc names the net of a pin by what its kernel joined the pin's port to when
the design was elaborated (`nvc_vhpi_get_port_map_nets`), not by how the
port map spells it.  Where that is a port of the module that the pin is in,
the net is the net of what THAT port is mapped to, and so on outwards,
whatever the mode of the port: a net is named by the signal furthest out
(`.top.w`, not `.top.u1.p`), and the ports on the way are further names of
it (`nvc_vhpi_get_port_map_hops`; the plugin's report lists them as
`through:`).  A pin inside a module and a pin outside it that meet at the
module's port are on one net.

A net ends at a port only where what is on the port does not go through as
one wire: the port is open, or mapped in parts to things that are apart, or
through a conversion (see below).  The plugin's report says `ends at a port
of its module` of such a net: what the port is mapped to is another net.

### Ports that are members of a net

A port of mode `inout` shows inside its module what is on the signal
outside.  Three kinds of port do not: one of mode `out` or `buffer` (its
value is what its own sources give), one that is mapped through
conversions, and one whose scalars are of another kind of logic than the
signal's (a `std_logic` port on a `logic3d` signal: the kernel takes
nothing of what drives the port across).  On a net of switches each such
port on the way from a pin to the net's signal is a *member* of the net
beside the signal: the kernel's net solver counts what drives it locally
and gives it the value of the rest of the net.  The port is then no source
of what it is mapped to (the solver has both), so a value cannot go round
through it.  A driver of the signal outside a port of mode `out` is seen by
a switch on that port inside the module, as in Verilog, where a port and
what it is connected to are one net.

A port of mode `inout` of another kind of logic than its signal reads the
signal's value in its own kind, each of the nine values of `std_ulogic` and
of the eight of `logic3d` as the other kind has it (an X on a `logic3d` wire
is `'X'` in a `std_logic` module, a W is `'W'`), with or without switches.

A signal is of the kind of logic that its type is made from: a wire of a
subtype of the designer's (`subtype wire_t is resolved_logic3d`) is a
`logic3d` wire, whatever the subtype is called.  The solver takes no signal
whose scalars are not of the size of its kind (it would read and write them
as what they are not): such a net is declined.

### Conversions in a port map

A conversion function in the port map of a module is the designer's: it may
invert, shift a level, or know values that the solver does not.  A net of
switches goes through a conversion only where it is known to leave what is
on the wire as it is:

- a type conversion, to a signal of a kind of logic that the solver knows
  (not to an `integer`);
- the sv2vhdl library's own functions between its logic and `std_logic`,
  those whose names begin with `to_logic3d` or `to_std_logic` (not a
  function of the designer's of such a name, nor another function of the
  library, `l3d_to_2state`).

Through these the port is a member of the net of the signal outside (a
type conversion between array types of one kind of logic is no conversion
to the kernel at all).  Through any other function the port is where
the net ends: the signal outside has the port's value through the function
as that of a source (with what the switches on the port bring), and the
module reads the signal through the function on its port; but a switch on
the port does not hear what drives the signal outside.

In plain VHDL too, a port of mode `inout` behind conversion functions has
the converted value of its actual whenever another source changes the
actual (it kept the value it had when it last drove); and a port of mode
`in` behind a conversion function has the conversion of its actual's value
in the cycle in which that changes, also where the actual has a port of
mode `inout` as well (it was one value behind, for good).

A net that is resolved by its type (a `RESOLUTION` attribute on the type of
`'driver`) has nothing on its signals: its ends are joined by generated
VHDL through external names of their `'driver` / `'other`, at any depth and
through any conversion of a whole port.

### Switches

A switch of the library (`sv_tran`, `sv_rtran`, `sv_tranif0`, `sv_tranif1`,
`sv_rtranif0`, `sv_rtranif1`) is written as a process: what each of its ends
says is what the switch makes of what its other end hears,
`a'driver := f(b'other)`.  Where the kernel's solver has the nets on both
ends of such a switch it passes the values itself -- the plugin tells it
each switch (`nvc_vhpi_stitch_switch`) -- and the process is given nothing
and asked nothing.

A switch has no delay then, as in Verilog (IEEE 1800, 28.8).  What is on one
side is on the other in the same cycle, through any number of switches in a
row; a gated switch passes, or stops passing, in the cycle in which its
control changes.  In each cycle every net shows what the nets and switches
are at rest for the values that the drivers have in that cycle.  Nothing is
under way from one net to the next: no net is for a cycle at what was there
before, a driver that lets go on one side of a switch while another takes
over on the other side leaves no cycle in between, and when shorts come and
go (below) nothing is left of the nets as they were.

What each kind makes of a value is what its process says, in the kind of
logic that its architecture has it in:

| | behavioral (`logic3d`) | strength (`logic3ds`) |
|---|---|---|
| `sv_tran` | (see below) | supply becomes strong |
| `sv_rtran` | (see below) | one strength weaker |
| `sv_tranif0/1` | on: as it is; off: the value bit alone (`'L'`, `'H'`); control uncertain: the value bit, uncertain | on: as it is; off: nothing; control uncertain: unknown at its strength |
| `sv_rtranif0/1` | as `sv_tranif0/1` | one strength weaker, then as `sv_tranif0/1` |

(The behavioral `sv_tran` and `sv_rtran` say nothing of the kind of logic of
their ends -- `a'driver := b'other` -- so their ends are of none, and the
nets that they are on are not the solver's.)

The nets that such switches join are a *lot*.  A lot is written as one: where
the kernel comes to the highest member of any of its nets in the order of
the driving values, and after the controls of its switches, the solver
works out what every switch of the lot passes, and then writes all the nets
of the lot that changed (see "When the solver runs").  That is done once in
a cycle, when everything that the lot is made of has its value of that
cycle, and not before.

A ring of nets and switches -- three nets in a triangle, two ways from one
net to another through nets of their own -- is solved as a whole.  In each
cycle in which something changes on a net of such a lot its switches start
from nothing and pass what the drivers say until nothing changes, so nothing
goes round a ring after its driver let go.  (That takes all the nets of the
lot, where a lot without a ring takes the nets that change.  In a lot with
switches that control each other a ring is solved so where the lot is at
rest: see below.)  What the switches pass can only grow on the way, so the
lot has one such state --
unless a switch of it makes less of more: a gated switch of the behavioral
kind that is off, or whose control is uncertain (it makes a weak 0 of
nothing), and a switch of the behavioral kind beside switches of the
strength kind (it has two strengths for their eight).  A lot with a switch
of the behavioral kind in it is therefore solved in rounds, in which every
switch goes by what the round before left -- one answer, in whatever order
the nets and switches are declared -- and its gated switches of that kind
that are off or uncertain say nothing until the others have come to rest.
(Where the rounds go round all the same, see "Limits".)

**Switches that control each other.**  The control of a gated switch may be
a net of the switch's own lot (a pass gate that the wire behind it turns
on), and two switches may each have a net of the other's lot for a control
(a pair of cross-coupled pass gates).  Lots that control each other, round
any number of them, are *one* lot.  Such a control has no value of the cycle
until its lot is written, and the lot cannot be written until its switches
are worked out, so the two are worked out together, with nothing written
meanwhile.

That is done in *rounds*, as the processes of the library would do it a
delta cycle a switch.  In each round every switch on a net that the round
before changed gives its other end what it makes of what it hears, and
every control on such a net is what its net makes of it now: the control of
a switch and what the switch hears change together.  A round is made of the
round before and of nothing else -- not of the order in which the nets were
declared, or in which the kernel comes to anything.  Nothing is written and
nothing is scheduled meanwhile; when a round changes nothing, the lot is at
rest, and is written.  Where the processes come to rest, this is where they
come to rest -- but for what they do not do (the steps here, and what is
said of rings and of shorts after them):

1. First the switches whose control is a net of the lot and is not known
   (it is not at `'0'`, `'1'`, `'L'` or `'H'`) say nothing, and the rest of
   the lot comes to rest: what drives the lot has its say before an unknown
   has.  (A switch whose control is a signal of its own, at an unknown,
   passes what it makes of that from the first.)
2. Then those switches pass what they make of an unknown control, and the
   lot comes to rest with that.
3. A lot with a ring in it is then solved from nothing, with its switches
   as they have come to be (above).  If a control is another for that, 1 to
   3 again.
4. If that leaves the lot with a control unknown, 1 to 3 are done once
   more, until they leave the lot as it is (four times at the most): the
   lot is written with a state that looking at it again does not change,
   however many times the kernel comes to it in a cycle.  (If looking at
   it again comes to no state at rest, the run is ended as below.)

So an unknown does not hold itself up through the controls from one cycle to
the next: cross-coupled pass gates between driven wires are at what the
drivers say, from the first cycle on.  What the switches pass with their
controls known is kept: two switches that hold each other on stay on when
what turned them on is gone -- with a ring in their lot as well, and when a
short across one of them is put in and taken out again.  (One reserve: in a
ring that something may go round, a gate may let a value through that the
cycle shuts it for, and a switch that holds itself on beside it lose its
hold -- see "Limits".)

*A ring in such a lot.*  In the rounds a value crosses the switches of a
ring a round a switch, as it crosses any others.  But what is on its way
round a ring is not told from what is driven: the wire of a ring whose
driver let go would show what the ring still says, and a switch that this
wire controls would pass, or be shut, for a value that is no more.  So where
something that was said on a wire of a ring is said no more, or otherwise --
its driver lets go or has another value, a switch stops passing to it -- the
ring is solved from nothing, with the gated switches in it as they are, and
the controls that are wires of the ring are given what they are to be then.
That is done where the lot is at rest: before the first round when the lot
is looked at (it rested, and its drivers have their values of the cycle),
and wherever the rounds have come to rest, after which they go on if a
control is another for it.  Before the first round every control on a wire
on which something changed is asked first -- one on a wire of a ring too, as
that wire is with the drivers of the cycle and what its switches said before
-- and a switch that this turns (its control was at 0 and is at 1, or the
other way round) is as one that is off while the rings are solved; one whose
control was or is neither 0 nor 1 says nothing, as any switch does at first
whose control is not known.  Both are looked at in the round that follows.
So the rings are solved with the gated switches in them as they were, but
for those that the drivers of the cycle have turned: a switch that held
itself on by its own wire's driver is shut in the cycle in which that driver
lets go, whatever its other end is driven to then, and one that is opened
passes from the first round on, a round a switch.  So a ring whose driver
lets go, or goes to another value, is at what is left on it in that cycle,
and a switch that a wire of the ring controls goes by that; and a switch
that turns itself off through a ring is not held where it is by what it
passed.  (A ring is the nets that switches join by more than one way -- each
two of them: a triangle, two triangles with a net in common.  The switches
from such nets to the rest of the lot are no part of it, and switches
between the same two nets make no ring of the two: see "Switches between the
same two nets".)

*What may go round.*  A ring is solved so only where something may go round
it.  A gated switch of the strength kind that is off passes nothing, and
where its control is a signal from outside the lot it stays off for as long
as the lot is looked at -- a signal that only follows a wire of the lot,
through a conversion in a port map or an assignment, a delta cycle behind
it, is such a signal.  (A switch that the signal has turned off in this very
cycle still says what it passed until it is looked at, and is taken for one
that passes.)  When a ring is about to be solved, the switches of it that
may pass are looked for -- the plain ones; the gated ones that are on, or
whose control is not known; those whose control is a wire of the lot itself,
which the rounds may turn on; those of the behavioral kind, which make a
weak value of what they hear when they are off.  Where no two wires of the
ring are joined by more than one way of those, nothing can go round:
whatever is said on a wire of the ring comes by one way, from a driver, and
the ring is not solved from nothing at all -- the rounds see to it, a round
a switch, as in a lot that has no ring.  So a row of switches that only
switches which a signal from outside the lot holds off make a ring of is
worked out as the row alone is: a gate whose control is nearer to the driven
wire than its data is shut before the data comes, with them and without.
Where the switches that may pass do close a ring, anywhere in it, the ring
is solved from nothing as a whole, as above.

*Shorts in such a lot.*  When a short is put in or taken out, the nets are
made anew of the wires, and what every end of a switch said is said on the
nets as they are: the lot is where it was, and it is worked out from there
in rounds, with the drivers and the controls of the cycle.  A gate that is
shut in the cycle in which a short changes -- anywhere in its lot, or
bringing the gate its value -- passes nothing, and a wire that holds itself
on goes on doing so: the cycle comes to what it would come to had the short
not changed, wherever the short itself joins nothing that matters (two cases
apart: see "Limits").  Three kinds of ends do not say what they said:

- An end that said less than its switch passes, because of the short, is
  given what its switch would have said had the short not been there, when
  the short goes.  The end of a switch across the short (it said nothing):
  what the switch makes of the OTHER part of the net, as it was -- nothing
  of its own part, so that a wire whose driver lets go in that cycle is at
  what is left on it at once.  The ends of switches that the short had
  put between the same two nets (each said what its switch makes of the
  other net without what the others bring): each as its switch is from
  there on, on both of its nets.  These ends are worked out together, from
  nothing, so that a wire that had its value through two such switches in
  a row has it still.
- A switch that the short puts across says nothing from that cycle on.
- An end of a switch whose control is a net of its lot and not known says
  nothing on a net that is made anew: an unknown that held itself up on
  one wire is not carried to another by a short (the switch says nothing
  first in any case, as in 1).

A ring with a wire on whose net something was said that is not said there
any more, for a short that went, is solved from nothing in that cycle --
what the wire that is gone said may be on its way round the ring still.
No other ring is: a short elsewhere in the design, or one that only joins
a wire to a ring, changes nothing of what the ring comes to.

At the start of the simulation, with a short in the design, the switches
of its lot have not been looked at, and their ends say nothing: the lot is
looked at once with each control at what its signal has, and the controls
are asked then.

Rounds may have no end: two controls that each follow their net at once may
chase each other, as the processes would to the limit of delta cycles.  The
solver sees that the lot has come back to a state that it was in.  Then the
controls are *held* while the switches pass until nothing changes, each
control is given what its net has come to, and so on until no control has
another value: what the lot is made of has its say before any control
changes, and a lot that has a state at rest mostly comes to it so.  If that
has no end either, in step 1 step 2 follows from where the lot is; in step
2 the controls that have other values round after round are neither 0 nor
1 -- a switch that its own net turns off, which turns it on again.  Each of
them is taken for unknown, its switches pass what they make of that, and
when the lot rests so nvc warns, once for each such wire ("the switches
that ... controls do not settle with it at 0 or 1: it is taken for
unknown").  A control that was taken for unknown has to show an unknown
where the lot then rests.  If one shows 0 or 1, every control of the lot's
own is taken for unknown; and at last the controls are held once more, with
none taken for unknown.  If none of that comes to a state at rest, the lot
has none that the solver finds: the run is ended, as at the limit of delta
cycles, and nvc says on which net.

The implicit signals of the ends of such a switch (`a'driver`, `a'other`, as
a waveform or a VHPI client sees them) are not kept up: the solver has what
the ends say and hear, and the signals stay what they were when the
simulation started.  `NVC_STITCH_CHECK` in the environment has the solver
check itself: each time it has worked out what the switches pass, every lot
that it looked at is solved once more from nothing -- a lot with controls
of its own with its switches as they have come to be, and each of those
controls has to be what the lot was worked out with -- and the run ends if
that is not what the lot was.

A switch stays its process's, a delta cycle from one side to the other,
where the solver does not have the net on one of its ends, where it is no
switch of the library (an entity of the designer's own that works like
one), and where the environment says so: `SV2VHDL_PROC_SWITCHES` (the
plugin tells no switch) or `NVC_STITCH_PROC_SWITCHES` (the kernel takes
none).  The plugin's report says how many switches the solver passes values
through and how many are left to their processes.

### Switches between the same two nets

Each end of a switch hears its net without what it says itself and says
that on the net of its other end, which is exact where the nets are a tree.
Two switches between the same two nets (two in parallel, the halves of a
transmission gate, a switch inside a module and a second way round the
module) are no tree: each would pass on what the other brought, and a value
would stay on the two nets after its driver let go.  The plugin tells the
kernel, for each end of a switch, the net that the switch's other end is on
(`nvc_vhpi_stitch_net2`).  The kernel makes a group of the ends of a net
that are switches to one and the same other net; such an end hears the net
without what any of its group says.  That is exact for any number of
switches between two nets.

A switch with both its ends on one net (the two ports of a module mapped to
one signal) is nothing, and is left out of the net.

### Shorts

A short (`sv_alias`: Verilog's `alias`, and what the translator makes of two
ports of a module that share a net) is no switch.  The wires on its two ends
are one wire, and the plugin takes the nets on its two ends for ONE net:
every pin of both hears what all the others on either say, and what drives
one of the wires is on the other in the same cycle.  A short has no delay.
A driver that is handed over from one side of a short to the other within a
cycle (two blocking assignments in one `always` block) leaves no cycle in
between, and no event on either side.  Any number of shorts -- in a row, in
a star, in a ring -- make one net of all their wires.

The plugin's report shows such a net once, by the first of its wires, with
the others as `and: ... (one net with it, by a short)`, and it is handed to
the resolver generator as one net: the pins of every wire, and every wire's
signal.  A short with an end left open joins nothing; one with both its
ends on one wire is nothing.

In the kernel's solver each wire stays what it is -- a signal, the ports on
the way to it that are members, its pins -- and a short is a thing of its
own between two wires (`nvc_vhpi_stitch_short`).  The ports on the way from
a short to the signal of its wire are members of the wire as they are on
the way from a switch: a port of mode `out` with nothing but a short on it
inside its module shows the module what is on the wire.  The solver's nets
are made of the wires by the shorts that there are.  The signal of each wire
has the net's value, through its own resolution of what drives it and of
the rest of the net (see Limits for what that does not carry).  A switch
from each of two wires to a third net is two switches in parallel once a
short joins the two wires, and a switch across a short is nothing while the
short is there -- its two ends say nothing on the net: the kernel makes the
groups of switches by the nets as they are.

A net that is resolved by its type has nothing on its signals: a short
between two of its wires makes one net of them in the generated resolver,
which is handed the ends of all the wires.

### Shorts that come and go

Because a short is a thing of its own, it can be taken out and put in while
the simulation runs: a board plugged in, a pin routed to another net, the
ideal wire of a net replaced by what a back-annotation says of it, and put
back.

```vhdl
library sv2vhdl;
use sv2vhdl.sv_net_pkg.all;
...
sv_net_short(".top.u1.pad", ".top.bus(3)");           -- put in
sv_net_short(".top.u1.pad", ".top.bus(3)", false);    -- taken out
if sv_net_short(a_name, b_name) then ...              -- did it?
```

A plugin (a co-simulation bridge, a back-annotator) calls
`int nvc_vhpi_stitch_short(const vhpiCharT *a, const vhpiCharT *b, int on)`.

- **Names.**  A net is named by its signal or by a port of an instance that
  is on it (a cell's pin: the net is the net of what the port is mapped
  to, or of what that scalar of the port is mapped to where the port map
  has the port in parts), in any of the spellings `.top.u1.w`, `top.u1.w`,
  `:TOP:U1:W`; one scalar of a vector by its index, `.top.bus(3)`.  A port
  that is joined to no signal outside its instance (it is open, or mapped
  to an expression) is a signal of its own.  The function returns
  false, and the procedure warns, if a name is no net that can have a short
  on it, or if there is no short between the two to take out.  A signal
  that is declared in a package has no name here, and neither has a field
  of a record; and the plugin has every name in small letters, so extended
  identifiers that differ in capitals only are one name.
- **What can have a short on it.**  A net that the kernel's solver has (one
  with a switch, a short or another pin of the kind on it); and a signal
  that is on no net, if it is one scalar of `std_ulogic` or of `logic3d`.
  Such a signal becomes a wire with its first short, and is one from then
  on: its value is what drives it, and `'Z'` when nothing does.  (As on any
  net, the initial value of a signal without a driver is no driver, and
  neither is a constant that a port is tied to in its port map; a wire of
  a subtype that has no `'Z'` is given `'Z'` all the same.)  Shorts are of
  `--std=2040`: in another standard the call is refused.
- **When.**  A short that a process puts in or takes out is there, or gone,
  in the cycle after the call, as a signal that the process assigns to has
  its value then.  (A process that wants to go on in that cycle waits on a
  signal that it assigns to in the same step: in `--std=2040` one that
  waits for 0 ns runs after all the delta cycles that are due.)  All the
  shorts that change in a cycle change at once: a
  pin that is moved from one net to another by a short taken out and one
  put in is never on neither, and what it drives sees one change, or none.
  (Where switches join the two nets, the one that the pin leaves has it
  back through them in the same cycle.)
  A short that is put in in the cycle in which the wire's driver changes
  takes the wire from what it was to the new value.  A short that a plugin
  asks for before the first cycle (in its callback at the start of
  simulation) is put in in the first cycle, when every plugin has
  registered its nets; where such a request has to wait, the answer says
  that both names are nets, and no more.  (A process that asks when it
  first runs is in the first cycle, and is answered as at any other time.)
  A callback of a plugin that runs as a cycle begins (after a delay, at the
  start of the next cycle, at the next time step) comes before the nets
  are made: what it asks for between wires that there are is there in that
  very cycle, while a request that has to make a wire of a signal waits in
  the same way as one before the first cycle -- it is done before the next
  cycle, and what is asked after it waits behind it.  A callback that runs
  when the values of the cycle are in (on a change of value, at the end of
  the processes, in the last known delta cycle) is where a process is:
  what it asks for is there, or gone, in the next cycle.
  What a plugin asks for at the end of a time step is there in the first
  cycle of the next one.  (nvc loads the plugins of one `--load` option,
  separated by commas: of several options the last one counts.)
- **Counting.**  Shorts between the same two wires are counted, the
  `sv_alias` instances between them among them: the two are one net until
  as many are taken out as were put in.  (The short of an instance is taken
  out by the names of the two nets that it joins.)
- **Cost.**  A cycle in which shorts change costs a few passes over the
  solver's wires.  A net whose wires stay what they were is not made anew; it
  is written in that cycle only if a switch on it came to be in parallel with
  others, or no longer is, or what a switch passes onto it changed.  The
  switches on the nets that were made, and on the nets that those switches go
  to, are looked at once more, and what that changes goes on through the
  switches as any change of value does: the nets that change, and no others.
  (A lot with a ring in it is solved as a whole.)  Otherwise a short costs
  little: a net of forty wires is written as one net, and what the switches
  in parallel between two nets hear is made once for all of them.  (A net of
  N wires costs N times N steps in a cycle in which the own drivers of all
  its wires change.)

The wire of a net is replaced by a model of it like this: the driver's side
and the receiver's side are two signals, with a short between them while the
wire is ideal.  The model runs all the time, and drives the receiver while
the annotation is on:

```vhdl
dly <= transport drv after 300 ps;
rcv <= dly when annotated else 'Z';
```

To put the annotation on, the model is given the receiver one cycle before
the short is taken out; to take it off, the model is told to let go one
cycle before the short is put in, so that the short is there in the cycle
in which the model's driver is gone:

```vhdl
annotated <= true;                               -- on
wait on annotated;
sv_net_short(".top.drv", ".top.rcv", false);
...
annotated <= false;                              -- off
wait on annotated;
sv_net_short(".top.drv", ".top.rcv");
```

The receiver is never let go, and the model's driver and the real one are
never on one net.  While the driver stands still the receiver has no event
either way.  Within the model's delay after an edge of the driver the two
wires are not at one value, and the receiver goes to where it is taken:
back to the model's (the value before the edge) when the annotation is put
on, on to the driver's when it is taken off.

The names are looked up through VHPI, which nvc has while a design runs
with a plugin loaded, as every design with a switch or a short in it does
(the resolver plugin).  Without one no short is put in, and nvc says so.

### When the solver runs

The solver works in the update phase of the simulation cycle, among the
kernel's driving values and before the implicit signals and the processes.
What the pins say that changed since the last cycle is counted first (the
outputs of gates, and of the switches that are left to their processes).
Each net that something changed on is then written where the kernel comes
to it in the order of the driving values -- where the net's outermost
member is in that order, after everything that the net is made of and
before everything that its value goes into: the value of the net on each of
its members, and what each pin hears.  (A member's own value is calculated
there, and not where the kernel comes to the member.)  So what
the solver writes is a change of that cycle, which a process that it wakes
sees with `S'event` true; a net on which one driver lets go while another
takes over in the same cycle is never at the value in between; and neither
is a signal that a net's value goes into, the one that a port at which a
net ends is mapped to.  A member is active (`S'active`, `S'transaction`) in
a cycle in which one of its own sources is, or a port of it that is a
member too (as the signal outside any port is when the port is), or what it
hears of the rest of its net changes.  A value takes no time between the
members of a net, between the wires that shorts join, or across a switch
that the solver passes values through; it takes one delta cycle to cross a
switch that is left to its process.

The nets that switches join -- a lot -- are written where the kernel comes
to the highest member of any of them, and after the controls of the lot's
gated switches.  There, and not before, the solver works out what each
switch of that lot passes: every switch on a net on which something changed
gives its other end what it makes of what is heard on the net now, which
may change the next net, and so on until nothing changes; then the nets of
the lot that changed are written, all at once.  So no net of a lot is at a
value that it does not keep, a lot is never worked out with some of this
cycle's values and some of the last one's, and a process that a net wakes
sees every net of the lot at its value of that cycle.  (What the switches
of a lot with controls of its own hold each other at is the lot's own, from
one cycle to the next; for a control that is a wire of a ring in its lot
see "Limits".)  What the value of a
member of a lot goes into -- a signal above a port with a function in its
port map -- comes after the lot in the kernel's order, and is calculated
once, with the value of that cycle.

The control of a gated switch has its value of the cycle where the kernel
calculates its driving value, and the lot of the switch comes after that:
data and control that change in one cycle are seen together, and the lot is
written once.  That holds whatever kind of signal the control is: one of
which `'transaction`, `'stable` or `'quiet` is used, one that a port of
mode `inout` is mapped to, a port (the control is then the signal outside
that the port has its value from), a signal behind functions in port maps.
A control may itself be a net of the solver's (a select line behind a
switch): its lot is written first, and the lot of the switch after it, with
the control's value of that cycle, through any number of lots in a row.
Lots that control each other are one lot, and a control that is a net of
its switch's own lot is worked out with the lot (see "Switches"): when the
kernel then writes that control, with the value that the lot was worked out
with, the lot is not looked at again.

A net of several wires that shorts join is written where the kernel comes
to the highest of its wires in that order, all its wires at once.  The
shorts that were put in or taken out since the last cycle are worked in
before anything else of the update phase: the nets are made anew of the
wires, with them the lots and their places in the kernel's order (what
waits for its value in that cycle waits where it is now), and each net that
is not what it was is written in that cycle.

The nets are registered when the simulation starts, after the initial
values of the signals are calculated: the members of each net are given
the net's value then, and what a member's value goes into is calculated
anew -- a function in a port map above a net is called a second time at
the start.

### Limits

- A ring of nets and switches is solved as a whole where the solver passes
  the values through its switches (see "Switches").  Where a switch of the
  ring is left to its process, what goes round the ring is not told from
  what is driven onto it, and may stay after its driver let go, or go round
  until the limit of delta cycles ends the run; the plugin warns of such a
  ring that the design has (of a ring whose switches are all the solver's
  it says so in a note), and of one that a short closes while the simulation
  runs nothing is said.  The same holds for a way round through a port that
  is mapped through a conversion function of the designer's own (the net
  ends there, and the plugin does not see the ring).
- A switch that is left to its process takes one delta cycle.  Where a net's
  own driver lets go in the very cycle in which a driver behind such a
  switch takes over (or the other way round), the net is for that one cycle
  at what is left on it, with an event: an edge-triggered process on the net
  sees an edge.  When shorts come and go, what such a switch last passed was
  made of the nets as they were, and is on the nets as they are until the
  process has run: a value that is no longer on the other side of the
  switch, for one cycle.  (A switch across a short is nothing while the
  short is there, of whichever kind it is.)
- A control that is a net of the switch's own lot, and lots that control
  each other, are worked out with their lot (see "Switches").  A control
  that is made of a net of the lot's through a FUNCTION in a port map, with
  no process on the way, is not: it has its value when the lot has been
  written, the switch is looked at again, and the lot may be written a
  second time in that cycle -- a net of it then has an event in the cycle
  even if it ends at the value that it had, and its `'last_value` may be
  the value in between.  If that never comes to an end (the function's
  result turns the switch off, which turns it on again) the run is ended,
  as at the limit of delta cycles.
- The kernel has 255 places in its order.  Lots in a row, each controlled by
  a net of the one before, take one place each: beyond that many (less what
  the design's hierarchy of ports with functions takes) the further lots
  are where the last place is, and such a lot may be written before its
  control and again after it, with an event as in the entry above.
- A switch that turns itself off and on has its control unknown, with a
  warning, where that is a state at rest (see "Switches"); where the lot
  has none that the solver finds, the run is ended and nvc says on which
  net.  A wire of `std_logic` with a weak driver of its own shows `'W'` for
  a pull against it and its own weak value for an unknown pull (see the
  entry on `'W'` below): a switch that such a wire controls may have no
  state at rest for that, with its control taken for unknown or not.
- The solver does not always find a state at rest that a lot of switches
  that control each other has.  Where the rounds go round it holds the
  controls, and then takes the controls that go round for unknown: that is
  not every way in which the controls could be.  So a run may be ended
  although the lot has a state at rest, and a warning "taken for unknown"
  may be given for a lot that has a state with every control at 0 or 1 --
  one that neither the rounds nor the library's processes come to.
- In a ring, a switch that makes less of more -- a gated switch of the
  behavioral kind that is off or whose control is uncertain, a switch of
  the behavioral kind beside switches of the strength kind -- may leave the
  ring with several states at rest, or with none that is found.  The rounds
  have one answer in whatever order the nets and switches are declared.
  Where they go round, the nets are looked at one after the other instead,
  each with what the one before it left: what the ring comes to, and
  whether it comes to rest, may then depend on the order in which its nets
  and switches are declared.  If that has no end either, the run is ended
  in the same way.
- What switches that control each other come to is not always what the
  library's processes come to delta cycle by delta cycle.  The processes
  keep an unknown that holds itself up through the controls, where the
  solver has the driven values.  Of two states that the switches can hold
  each other in, the two may be in different ones.  A gated switch of the
  behavioral kind whose control is unknown passes a weak value all the same
  (the value bit, uncertain), which with the processes may be what makes
  its own control known: the solver has such a switch say nothing until the
  rest of its lot is at rest, and may be left with the unknown.  And where
  the processes never come to rest (controls that chase each other), the
  solver comes to a state at rest or takes the controls for unknown.
- A ring in a lot with controls of its own that something may go round (see
  "Switches") is solved from nothing where the lot is at rest, with the gated
  switches in it as they are -- all of it, also where the switches that may
  pass close only a part of it.  Before the first round that is with the
  switches as they were, but for those that the drivers of the cycle have
  turned -- and all round the ring at once, where the rounds, and a row of
  the same switches, have the values of a cycle a round a switch.  So a
  switch in the ring whose control is a wire of a ring, and is another only
  for what the ring comes to, lets the values of this cycle through the ring,
  and is turned over after it: a latch behind it may keep what it let
  through, and a switch that holds itself on beside it may lose its hold (its
  wire is unknown, with what was let through on it and what it held).  A row
  of the same switches does neither where the control is nearer to the driven
  wire than the data, and neither does a ring that only switches which are
  held off from outside the lot close: that is no ring for this.  (A ring
  that a gated switch closes whose control is a wire of the lot itself is
  one, whether that switch is on or off: the rounds may turn it on.)  And the
  ring is solved with what the switches from outside it said before: where
  its own driver lets go in the very cycle in which a wire that feeds it
  through a switch has another value, the ring is at the feed's value of
  before, all round it, until the rounds have brought the new one, and a
  switch that a wire of the ring controls goes by that.  And while the rounds
  go, what leaves a ring is on it still until the rounds have come to rest: a
  switch that a wire of the ring controls goes by it for those rounds -- so
  where a ring is fed through a switch from a driven wire that is no wire of
  it, and that wire's driver lets go, the ring has what it was fed until
  then.  Where switches of a ring turn each other over, what the ring comes
  to may so be another of its states at rest than a row of the same switches
  comes to, and another than the processes come to (which keep what goes
  round a ring for good).  A ring with a switch in it that makes less of more
  (see above) may come to another state solved by itself than when its lot is
  solved as a whole: the lot is written with what it comes to as a whole
  (step 3), and if a control is another for that, steps 1 to 3 are done
  again.
- When a short is put in or taken out in a lot with controls of its own, the
  lot is worked out from where it was (see "Switches").  A wire that had its
  value through the short alone -- no switch passed it that value -- is at
  its own drivers when the short goes, until its switches have been looked
  at: a switch that held itself on through that wire lets go, as it does with
  the library's processes.  An unknown that held itself up on a wire is not
  carried to the wire that a short joins it to, where the processes carry it.
  And where the processes keep, between two switches beside a short that
  goes, what the wire's own driver said before, the solver has the wire at
  what is left on it.  Two things are as they are with the processes, and not
  as the same cycle without the short: a short that is PUT IN and makes a
  pair of two switches between the same two nets, or one that closes a ring
  of plain switches and is taken out, in the very cycle in which the wire's
  own driver lets go -- the wire has what its driver said before for a round
  or two more (it comes back through the other switch, or round the ring),
  and a gate that the wire turns on passes for that long.
- A net with many switches on it whose controls are nets of its own lot (a
  star of pass gates, each turned on by the wire of the gate before it) is
  looked at once for each of them that turns on, and each look takes all the
  switches on the net: such a change costs the square of their number.  So
  does a ring of many stages in a lot with controls of its own, each stage
  turned over by the one before: the ring is solved from nothing, all of it,
  for each stage that is turned over.  (Rings that are joined by more than
  one switch each are ONE ring, whatever those switches pass -- also switches
  that are off for good: all its switches are walked each time it is about to
  be solved, and where something may go round any part of it, all of it is
  solved.)  The rounds in which a lot is worked out are limited to the limit
  of delta cycles (`--stop-delta`) and four times the ends of the lot's
  switches; beyond that the run is ended.  It is ended as well where the
  switches on one net have been looked at more often than there may be delta
  cycles (and no less than a thousand times) in one cycle -- in a lot with
  controls of its own, which is solved from nothing many times in a cycle: in
  one such solving.
- A value that is deposited through VHPI on a control that is a net of its
  switch's own lot is what the switches go by in that cycle: the lot is
  looked at again, and may be written a second time in it.  From the next
  cycle on the control is worked out with its lot again; for that the lots
  of the whole design are made anew in the next cycle, which costs a pass
  over every net for each cycle with such a deposit.
- Shorts between wires of logic are the kernel's solver's.  The wires of a
  net that the solver does not have (`SV2VHDL_KERNEL_NETS=0`, a net that is
  excluded) are not joined by the shorts between them, and neither is a
  wire that the solver does not take (a signal of a type that it has no
  values of) joined to the rest of its net; the plugin warns of each:
  generated VHDL has nothing that makes two signals one wire.
- A ring without a delay has no value to settle at: nets that go into each
  other through the functions of ports, closed by shorts, with an inversion
  on the way.  nvc ends the run when a net has been written as often in one
  cycle as there may be delta cycles (`--stop-delta`, and no less than a
  hundred times), and says which net.
- A net that ends at a port (the port is mapped through a function of the
  designer's) does not hear what drives the signal outside, and neither
  does a wire that a short joins to it: the port reads the signal outside
  through its function, and the wire beside it does not.
- The wires that a short joins are of one sort: of logic (the kernel's),
  or resolved by one type (their generated resolver's).  A wire of logic
  shorted to one that is resolved by its type is no net that anything
  resolves, and neither is a signal with pins of both sorts on it.
- The signal of each wire of a net of several has the net's value through
  its own resolution, and `std_logic` has one level below a strong drive.
  Where a pull and a weak drive of opposite values meet on such a net, the
  wire that has the weak driver of its own shows `'W'` while the others show
  the pull, which wins.  A wire without a driver of its own shows `'Z'`
  while the rest of its net is at a weak unknown (a weak 1 against a weak
  0, a driver at `'W'`) or driven by a `'U'` only, as the net behind a
  switch does -- and so does a port of a module while the only driver of
  its net, further in, is at `'U'`.  The net's strength as `%v` has it is
  exact, and the same by the name of any of its wires.
- A net of several wires, and a lot of several nets, is written where the
  kernel comes to the highest of its members.  What the value of a lower
  member goes into -- the signal that a port at which a net ends is mapped
  to through a function -- is put after the net in the kernel's order, and
  is calculated once.  Where that cannot be had -- nets that go into each
  other through the functions of ports, so that there is no order of them
  -- such a signal has the right value in that cycle, but if another source
  of it changes in the same cycle it is calculated twice: its `'last_value`
  is the value in between, and it has an event in that cycle even if it
  ends at the value that it had.
- The name of a pin is kept up to 511 characters: a pin under a longer name
  is left out of its net with a warning.  A net with a longer name is known
  by a name that is short for it -- its beginning and a number made of all
  of it; the report says what it is short for -- and nvc finds its signal by
  the whole name.  A net that a generated resolver has to name (one that is
  resolved by its type) cannot be: its pins are left out with a warning.
- Names with `;`, `=` or `.` in them (extended identifiers) are not told
  from the separators of the plugin's lists.
- A pin whose port map associates the port element by element, or with an
  expression, is named from the actual as it is written.
- A conversion function in the port map of a switch itself is not applied
  by the solver: the switch is on the net of the signal, of whatever type.
  A forced or deposited value on a net's signal shows on the signal and is
  not what its switches pass on.
- A port of mode `in` that nvc collapsed into its actual is a name of the
  net, not followed further: a net that is reached only through such a
  port is named by the port.
- Without a switch on it, a port of another kind of logic than its signal
  passes nothing outwards -- what drives the port inside its module does
  not reach the signal -- and a port of mode `in` reads `'U'`.  Only a port
  of mode `inout` reads the signal, in its own kind.

## Net Taps: attaching a viewer to a running simulation

A tap is a receive-only debug end of a net: a waveform viewer, or any
plugin, that listens to a net of a simulation that is running, without the
simulation writing a file.  It contributes nothing to the net, so no
resolver has to know about it, and it can be attached and removed at any
time during the run.

A tap is one more receiver, called in line:

- **On a signal** (`tap_signal`) it is a waiter on the signal, like a
  process that reads it, but one that is called at the event itself and not
  queued for later in the cycle (`WATCH_INLINE` in `rt/model.h`).  It hears
  what resolver code deposits to the `'other` or `'receiver` of a port, the
  view the kernel's net solver hands an endpoint, and any other change of
  the signal.  A signal without a tap pays nothing: the tap is an entry in
  the kernel's own list of who waits on the signal.  The `'driver` and
  `'other` of the ends of a switch that the solver passes values through
  are not kept up (see Switches): a tap on one hears its value at the
  start and nothing after.  Tap the net instead.
- **On a net of the kernel's net solver** (`tap_net`), which may have no
  signal of its own, it hears the solver's result for the whole net, as
  `{ std_ulogic position, l3ds value, strength, flags }`.  A net without a
  tap pays one test per update of its views.

The function is called once when the tap is attached, with the value then,
and after that with each new value: `fn(user, time in fs, delta, value,
size in bytes)`.  It runs inside the kernel and may only look.

Plugins use the VHPI extension (`src/vhpi/vhpi-model.c`):

| function | listens to |
|----------|------------|
| `nvc_vhpi_tap_signal(handle, fn, user)` | a signal |
| `nvc_vhpi_tap_implicit(inst, port, which, field, fn, user)` | the `'driver` (0), `'other` (1) or `'receiver` (2) of the port of an instance; `field` names the field of a record type (each field is a signal) |
| `nvc_vhpi_tap_net(handle, elem, inst, port, fn, user)` | the solver's net of a member signal (or of one element of a vector), or the one the port of an instance is an end of |
| `nvc_vhpi_untap(tap)` | removes a tap |

Tests: `tap1` (a plain signal), `tap2` (a net resolved by generated
resolver code, with a real field, and nets of the kernel's solver); what
is checked is in `test/vhpi/tap1.c`.

## STD_MX Mode Behavioral Changes

When `--std=2040` is active:

1. **Suppressed warnings**: Non-fatal standard compliance warnings are suppressed.

2. **Inout port source dropping**: Undriven inout ports don't contribute 'U'
   to resolution. SOURCE_PORT is skipped in `calculate_driving_value` when the
   input nexus has no SOURCE_DRIVER.

3. **Auto-receiver creation**: Every `T_SIGNAL_DECL` in architecture blocks
   automatically gets a 'RECEIVER implicit signal (`elab_auto_receivers`).

4. **Implicit signal creation**: 'DRIVER and 'OTHER are created as standalone
   signals during lowering (IMPLICIT_DRIVER/IMPLICIT_OTHER).

5. **Reverse implicit mapping**: 'RECEIVER uses `emit_map_implicit` with
   reversed direction (receiver=src, parent=dst), creating a SOURCE_IMPLICIT
   on the parent's nexus that reads from the receiver's nexus.

## Implementation Notes

### NVC Source Files

| File | Role |
|------|------|
| `src/parse.c` | Parser extensions for 'DRIVER/'OTHER/'RECEIVER attributes |
| `src/sem.c` | Semantic analysis; T_DEPOSIT for `:=` on signal targets |
| `src/simp.c` | Simplifier replaces attr_ref with T_REF to implicit signal |
| `src/lower.c` | Lowers implicit signals; reverse emit_map_implicit for 'RECEIVER |
| `src/elab.c` | `elab_auto_receivers`: auto-creates 'RECEIVER for all signals |
| `src/rt/model.c` | Runtime: source_value, deposit_signal, calculate_driving_value |
| `src/rt/model.c` | The net solver (`stitch_*`): wires, shorts, nets, the switches that it passes values through (`stitch_pass`, `stitch_relax`, `stitch_lots`) |
| `src/vhpi/vhpi-model.c` | What the plugin tells the solver: `nvc_vhpi_stitch_net2`, `nvc_vhpi_stitch_short`, `nvc_vhpi_stitch_switch` |
| `lib/sv2vhdl/resolver.c` | The plugin: finds the nets, shorts and switches of a design |
| `lib/sv2vhdl/sv_tran.vhd` | The switches as processes, and `sv_net_pkg` (shorts while the simulation runs) |
| `src/rt/ename.c` | External name resolution: `.driver`->`$driver`, `.other`->`$other` |

### Signal Data Buffer Layout

Every signal gets a 3*size data buffer:
- Offset 0 to size-1: **effective value** (what RHS reads see)
- Offset size to 2*size-1: **last value** (previous effective value)
- Offset 2*size to 3*size-1: **driving value** (used when NET_F_EFFECTIVE set)

### Deposit Propagation Path

1. `deposit_signal` writes directly to `nexus_effective`
2. Iterates output chain; for SOURCE_IMPLICIT outputs, calls
   `defer_driving_update` on the parent nexus
3. Parent's `calculate_driving_value` runs in next delta cycle
4. SOURCE_IMPLICIT source calls `source_value` which reads
   `nexus_effective` of the receiver (the deposited value)
5. Parent's effective value updates, visible to processes

### source_value Guard for SOURCE_IMPLICIT

The `source_value` function uses `last_event < TIME_HIGH` to decide whether
to include a receiver's value in the parent's resolution:

- **Receiver deposited to** (by resolver): `last_event` is set to simulation
  time by `deposit_signal` -- returns `nexus_effective(receiver)` and
  contributes the resolved value to the parent signal.
- **Receiver never touched** (e.g., signals without a resolver): `last_event`
  stays at `TIME_HIGH` (initial value) -- returns NULL, does not contribute,
  avoiding stale 'U' poisoning resolution.

This matters because `elab_auto_receivers` creates receivers for ALL
architecture signals, including those that don't participate in external
resolution.

### Known Limitations

- Deposit propagation takes one delta cycle (deferred driving update)
- See "Nets and Hierarchy" for the limits of nets across modules
- `<=` (signal assignment) to 'RECEIVER signals is not yet disallowed but
  should be -- only `:=` (deposit) gives correct immediate-update semantics
