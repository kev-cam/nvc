set -xe

pwd
which nvc

# Piecewise-linear signals that are resolved (see svcd3 for one driver).
# Each driver is in its own instance, on a port of mode inout of a
# resolved net.  The net is piecewise-linear between its points, which
# are the points scheduled beneath it; its value at a point is what its
# resolution function gives from its sources then (a driver's port that
# is in a ramp gives the value on it).  A process reading the net, or
# the inout port it is the actual of, between points reads the ramp.
# Checked for a scalar (resolved by a sum) and a record resolved as a
# whole (a weighted mix, as stat-sim's prob_load), with a load that does
# not vote: the values read, at points and between, and (with libsvcd's
# `svcd` on the PATH) that what was read is what the store gives.

case $(uname -s) in
  Linux) ;;
  *) echo "svcd is written on Linux only"; exit 0 ;;
esac

cat > svcd4.vhd <<'VHDL'
package svcd4_pkg is
  subtype prob is real;
  attribute pwl : boolean;
  attribute pwl of prob : subtype is true;

  type prob_vector is array (natural range <>) of prob;
  function sum (v : prob_vector) return prob;
  subtype rprob is sum prob;

  type pl is record
    p : prob;
    g : real;     -- weight: steps
  end record;
  type pl_vector is array (natural range <>) of pl;
  function mix (v : pl_vector) return pl;
  subtype rpl is mix pl;
end package;

package body svcd4_pkg is
  function sum (v : prob_vector) return prob is
    variable s : real := 0.0;
  begin
    for i in v'range loop
      s := s + v(i);
    end loop;
    return s;
  end function;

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

use work.svcd4_pkg.all;

entity svcd4_drv is
  generic ( t0, t1 : time; v0, v1 : prob; g : real; watch : boolean );
  port ( s : inout rprob := 0.0; r : inout rpl := (0.0, 0.0) );
end entity;

architecture a of svcd4_drv is
begin
  process is
  begin
    s <= v0 after t0, v1 after t1;
    if g > 0.0 then
      r <= (v0, g) after t0, (v1, g) after t1;
    end if;
    wait;
  end process;

  -- an inout port reads its actual: the net, on its ramp
  inside: process is
  begin
    if watch then
      for i in 1 to 6 loop
        wait for 1500 ps;
        report "inside " & time'image(now) & " " & to_string(s, "%a");
      end loop;
    end if;
    wait;
  end process;
end architecture;

use work.svcd4_pkg.all;

entity svcd4 is
end entity;

architecture test of svcd4 is
  signal net    : rprob := 0.0;
  signal rec    : rpl := (0.0, 0.0);
  signal events : natural := 0;
begin
  a: entity work.svcd4_drv
    generic map (2 ns, 10 ns, 0.2, 0.6, 2.0, true)
    port map (net, rec);
  b: entity work.svcd4_drv
    generic map (5 ns, 8 ns, 0.1, 0.3, 1.0, false)
    port map (net, rec);
  load: entity work.svcd4_drv     -- drives nothing that votes
    generic map (1 ns, 2 ns, 0.0, 0.0, 0.0, false)
    port map (open, rec);

  count: process (net) is
  begin
    if now > 0 ns then
      events <= events + 1;
    end if;
  end process;

  sample: process is
  begin
    for i in 1 to 24 loop
      wait for 500 ps;
      report "sample " & time'image(now) & " " & to_string(net, "%a")
        & " " & to_string(rec.p, "%a");
    end loop;
    report "events " & natural'image(events);
    wait;
  end process;
end architecture;
VHDL

nvc --std=2008 -a svcd4.vhd -e svcd4
nvc --std=2008 -r --wave=svcd4.svcd --format=svcd svcd4 2>&1 \
  | sed -n 's/.*\(sample [0-9].*\|inside [0-9].*\|events [0-9].*\)/\1/p' \
  > read.txt
cat read.txt

python3 - read.txt <<'PY'
import sys
rows = [l.split() for l in open(sys.argv[1])]
net = {int(r[1]): float.fromhex(r[3]) for r in rows if r[0] == 'sample'}
rec = {int(r[1]): float.fromhex(r[4]) for r in rows if r[0] == 'sample'}
inside = {int(r[1]): float.fromhex(r[3]) for r in rows if r[0] == 'inside'}
ns = 1000000
def near(a, b): return abs(a - b) < 1e-12
# a's port ramps 0 -> 0.2 by 2 ns -> 0.6 by 10 ns; b's 0 -> 0.1 by 5 ns
# -> 0.3 by 8 ns, held after; the net is their sum at its points, linear
# between them
a = lambda t: 0.2 * t / 2 if t <= 2 else 0.2 + 0.4 * (t - 2) / 8 if t <= 10 else 0.6
b = lambda t: 0.1 * t / 5 if t <= 5 else 0.1 + 0.2 * (t - 5) / 3 if t <= 8 else 0.3
for t in (2, 5, 8, 10, 11):
    assert near(net[t * ns], a(t) + b(t)), (t, net[t * ns], a(t) + b(t))
assert net[1 * ns] > 0 and net[1 * ns] < net[2 * ns]
assert net[9 * ns] > net[8 * ns] and net[9 * ns] < net[10 * ns]
# the record: the g-weighted mix (a weighs 2, b 1, the load 0)
for t in (5, 8, 10):
    want = (2 * a(t) + 1 * b(t)) / 3 if t >= 5 else a(t)
    assert near(rec[t * ns], want), (t, rec[t * ns], want)
# the inout port reads what the net is
for t, v in inside.items():
    assert t in net and net[t] == v, (t, v, net.get(t))
assert len(inside) == 6
PY
grep -q '^events [1-9]' read.txt

if command -v svcd >/dev/null; then
  svcd check svcd4.svcd
  svcd info svcd4.svcd | grep -q 'with a slope'
  while read -r what t unit nv rv; do
    [ "$what" = sample ] || continue
    for pair in "svcd4.net $nv" "svcd4.rec.p $rv"; do
      set -- $pair
      want=$(python3 -c "print(float.fromhex('$2').hex())")
      got=$(svcd eval svcd4.svcd "${t}fs" | awk -v v="$1" '$1 == v { print $2 }')
      got=$(python3 -c "import struct; print(struct.unpack('<d', bytes.fromhex('$got')[::-1])[0].hex())")
      [ "$want" = "$got" ] || { echo "$1 at $t fs read $want, store $got"; exit 1; }
    done
  done < read.txt
fi

echo PASSED
