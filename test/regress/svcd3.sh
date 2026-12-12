set -xe

pwd
which nvc

# Piecewise-linear signals in --format=svcd stores.  A real signal whose
# type is marked PWL (`attribute pwl of <type> : subtype is true') ramps
# from its value when its driver's next transaction is scheduled to that
# transaction's value at its time.  Events happen only at the points, with
# their values; a process reading it between them reads the ramp.  The
# store records each ramp as a level and a slope.
#
# Checked: the values the design reads, the events it sees, and (with
# libsvcd's `svcd` tool on the PATH) that what it read is, bit for bit,
# what the store gives at the same times (`svcd eval`), that a plain real
# steps, and that the store checks.

case $(uname -s) in
  Linux) ;;
  *) echo "svcd is written on Linux only"; exit 0 ;;
esac

cat > svcd3.vhd <<'VHDL'
package svcd3_pkg is
  subtype probability is real;
  attribute pwl : boolean;
  attribute pwl of probability : subtype is true;
end package;

use work.svcd3_pkg.all;

entity svcd3 is
end entity;

architecture test of svcd3 is
  signal p      : probability := 0.0;
  signal r      : real := 0.0;
  signal events : natural := 0;
begin
  drive: process is
  begin
    p <= 0.1 after 3300 ps, 0.3 after 7100 ps;
    r <= 0.1 after 3300 ps, 0.3 after 7100 ps;
    wait for 5 ns;
    -- a later point: the ramp to 0.3 at 7.1 ns is unchanged
    p <= transport 0.7 after 4 ns;
    wait for 1 ns;
    -- inertial: the points after now are taken back; a ramp from the
    -- value now to 0.5 at 7 ns
    p <= 0.5 after 1 ns;
    wait for 3 ns;
    p <= 0.5 after 1 ns, -0.2 after 4700 ps;
    wait;
  end process;

  count: process (p) is
  begin
    if now > 0 ns then
      events <= events + 1;
    end if;
  end process;

  sample: process is
  begin
    for i in 1 to 22 loop
      wait for 700 ps;
      report "sample " & time'image(now) & " " & to_string(p, "%a")
        & " " & to_string(r, "%a");
    end loop;
    report "events " & natural'image(events);
    wait;
  end process;
end architecture;
VHDL

nvc --std=2008 -a svcd3.vhd -e svcd3
nvc --std=2008 -r --wave=svcd3.svcd --format=svcd svcd3 2>&1 \
  | sed -n 's/.*\(sample [0-9].*\|events [0-9].*\)/\1/p' > read.txt
cat read.txt

# Ramps: 0 -> 0.1 by 3.3 ns, then (retargeted at 6 ns) to 0.5 at 7 ns,
# level 0.5 at 9 ns, then to 0.5 at 10 ns and -0.2 at 13.7 ns
grep -q '^sample 2100000 fs ' read.txt
python3 - read.txt <<'PY'
import sys
rows = [l.split() for l in open(sys.argv[1]) if l.startswith('sample')]
p = {int(r[1]): float.fromhex(r[3]) for r in rows}
r = {int(r[1]): float.fromhex(r[4]) for r in rows}
assert abs(p[2100000] - 0.1 * 2.1 / 3.3) < 1e-15, p[2100000]
assert r[2100000] == 0.0, r[2100000]           # a plain real steps
assert p[3500000] > 0.1 and p[3500000] < 0.3   # on the ramp to 0.3
assert p[6300000] > p[5600000]                 # retargeted toward 0.5
assert p[7700000] == 0.5 and p[9100000] == 0.5
assert p[11200000] < 0.5 and p[11200000] > -0.2
assert p[14000000] == -0.2
PY
# events at 3.3 ns (0.1), 7 ns (0.5) and 13.7 ns (-0.2) only
grep -q '^events 3$' read.txt

if command -v svcd >/dev/null; then
  svcd check svcd3.svcd
  svcd info svcd3.svcd | grep -q 'with a slope'
  while read -r what t unit pv rv; do
    [ "$what" = sample ] || continue
    want=$(python3 -c "print(float.fromhex('$pv').hex())")
    got=$(svcd eval svcd3.svcd "${t}fs" \
            | awk '$1 == "svcd3.p" { print $2 }')
    got=$(python3 -c "import struct; print(struct.unpack('<d', bytes.fromhex('$got')[::-1])[0].hex())")
    [ "$want" = "$got" ] || { echo "at $t fs read $want, store $got"; exit 1; }
  done < read.txt
fi

echo PASSED
