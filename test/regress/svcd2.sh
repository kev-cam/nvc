set -xe

pwd
which nvc

# The control channel of a --format=svcd store (thirdparty/svcd): while
# nvc runs, STORE/ctl names a page on tmpfs through which other processes
# pause the simulation at the end of a time step, step it, run it to a
# time, seal the open segment or stop it (libsvcd's `svcd status`,
# `pause`, `step`, `run`, `seal`, `stop`).  SVCD_CTL=0 turns it off;
# SVCD_PAUSE=start pauses after time 0 has settled.
#
# Always checked: the channel is there while the run is and gone after
# it, SVCD_CTL=0 has none and writes the same segments, and Ctrl-C while
# paused ends the run at once, as without control.  With libsvcd's
# `svcd` tool on the PATH (kev-cam/surfer-ams, libsvcd/build) the run is
# also paused, stepped, run to a time and stopped through it, and the
# stores are checked and exported (compared with --format=vcd when
# wavediff is on the PATH too).

case $(uname -s) in
  Linux) ;;
  *) echo "svcd is written on Linux only"; exit 0 ;;
esac

cat > svcd2.vhd <<'VHDL'
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity svcd2 is
end entity;

architecture test of svcd2 is
  type state_t is (idle, run, done);
  type rec_t is record
    n : integer;
    v : bit_vector(3 downto 0);
  end record;
  signal clk   : std_logic := '0';
  signal cnt   : unsigned(7 downto 0) := (others => '0');
  signal i     : integer := 0;
  signal r     : real := 0.0;
  signal st    : state_t := idle;
  signal t     : time := 0 ns;
  signal s     : string(1 to 3) := "abc";
  signal rec   : rec_t := (0, "0000");
begin
  clk <= not clk after 5 ns when now < 500 ns;

  process (clk) is
  begin
    if rising_edge(clk) then
      cnt <= cnt + 1;
      i <= i + 3;
      r <= r + 0.5;
      t <= t + 1500 ps;
      st <= state_t'val((state_t'pos(st) + 1) mod 3);
      s <= s(2 to 3) & s(1);
      rec.n <= rec.n - 7;
      rec.v <= not rec.v;
    end if;
  end process;
end architecture;

-- Runs until it is interrupted (or 1 s of simulated time)
entity svcd2run is
end entity;

architecture test of svcd2run is
  signal clk : bit := '0';
  signal n   : natural := 0;
begin
  clk <= not clk after 5 ns;
  n <= n + 1 when clk = '1' and clk'event;
end architecture;
VHDL

nvc --std=2008 -a svcd2.vhd -e svcd2 -e svcd2run

run() {
  nvc --std=2008 -r --wave=$1 --format=svcd svcd2
}

# In the background: $! is nvc's pid, which STORE/ctl names.  A failed
# check must not leave a paused run behind.
pid=
wpid=
trap 'kill -KILL $pid $wpid 2>/dev/null || :' EXIT
bg() {
  nvc --std=2008 -r --stop-time=1sec --wave=$1 --format=svcd ${3:-svcd2} \
      > $2 2>&1 &
  pid=$!
}

# The end the channel reports (from `svcd wait --closed`, started while
# the run is paused, in the background: the page goes with the run)
wait_closed() {
  svcd wait $1 --closed --timeout 60 > $2 2>&1 &
  wpid=$!
  sleep 0.2
}

# STORE/ctl appears when the run has its schema (the Ctrl-C handler is
# installed by then)
wait_ctl() {
  for n in $(seq 300); do
    [ -f $1/ctl ] && return 0
    kill -0 $2 2>/dev/null || return 1
    sleep 0.1
  done
  return 1
}

field() {
  svcd status $1 --raw | tr ' ' '\n' | sed -n "s/^$2=//p"
}

# The default run and SVCD_CTL=0: no pointer left, the same segments
# (the schema has the date in it)
SVCD_SEGMENT=256 run on.svcd
SVCD_CTL=0 SVCD_SEGMENT=256 run off.svcd
[ ! -e on.svcd/ctl ]
[ ! -e off.svcd/ctl ]
nsegs=$(ls on.svcd | grep -c '\.seg$')
[ $nsegs -gt 2 ]
for f in manifest $(cd on.svcd && ls | grep '\.seg$'); do
  cmp on.svcd/$f off.svcd/$f
done
[ $(ls off.svcd | grep -c '\.seg$') = $nsegs ]

# SVCD_CTL=0 with SVCD_PAUSE=start: nothing to pause through, it runs
SVCD_CTL=0 SVCD_PAUSE=start run off2.svcd
[ ! -e off2.svcd/ctl ]

# A model stopped from outside during a step (test/vhpi/svcd2.c: VHPI
# finish at the end of the processes of time 0) is not paused after it
vhpi=$(dirname $(command -v nvc))/../lib/vhpi_test.so
if [ -f $vhpi ]; then
  SVCD_PAUSE=start TEST_NAME=svcd2 nvc --std=2008 -r --load=$vhpi \
      --wave=fin.svcd --format=svcd svcd2 > fin.log 2>&1
  cat fin.log
  grep -q 'end of simulation' fin.log
  [ $(grep -c paused fin.log) = 0 ]
  [ ! -e fin.svcd/ctl ]
fi

# Ctrl-C while paused at the start: "interrupted", exit status 1, at once
SVCD_PAUSE=start bg int.svcd int.log
wait_ctl int.svcd $pid
grep -q " $pid " int.svcd/ctl
if command -v svcd >/dev/null; then
  svcd wait int.svcd --paused --timeout 30
  [ "$(field int.svcd state)" = paused ]
  [ "$(field int.svcd t)" = 0 ]
  wait_closed int.svcd int.closed
else
  sleep 0.5
fi
kill -0 $pid
t0=$(date +%s%N)
kill -INT $pid
st=0
wait $pid || st=$?
pid=
t1=$(date +%s%N)
cat int.log
[ $st = 1 ]
[ $(( (t1 - t0) / 1000000 )) -lt 1000 ]
grep -q interrupted int.log
[ ! -e int.svcd/ctl ]

if ! command -v svcd >/dev/null; then
  echo "svcd not on the PATH: control commands not checked"
  echo PASSED
  exit 0
fi

wait $wpid
wpid=
cat int.closed
grep -q '^finished at 0 fs (interrupted)$' int.closed
svcd check int.svcd

# Ctrl-C while running: the same end
SVCD_PAUSE=start bg run.svcd run.log svcd2run
wait_ctl run.svcd $pid
svcd wait run.svcd --paused --timeout 30
wait_closed run.svcd run.closed
svcd run run.svcd
sleep 0.3
[ "$(field run.svcd state)" = running ]
kill -INT $pid
st=0
wait $pid || st=$?
pid=
cat run.log
[ $st = 1 ]
grep -q interrupted run.log
wait $wpid
wpid=
cat run.closed
grep -q '^finished at .* (interrupted)$' run.closed
[ ! -e run.svcd/ctl ]
svcd check run.svcd

# Pause at the start, step, run to a time, run to the end.  The clock
# changes every 5 ns, so step 3 ends at 15 ns, and --until 102ns holds
# at 102 ns with the last step at 100 ns and the next event at 105 ns.
SVCD_PAUSE=start bg ctl.svcd ctl.log
wait_ctl ctl.svcd $pid
svcd wait ctl.svcd --paused --timeout 30
svcd status ctl.svcd --raw
[ "$(field ctl.svcd cause)" = start ]
[ "$(field ctl.svcd t)" = 0 ]
[ "$(field ctl.svcd t_next)" = 5000000 ]
[ "$(field ctl.svcd unit)" = 1e-15 ]

svcd step ctl.svcd 3
svcd status ctl.svcd --raw
[ "$(field ctl.svcd state)" = paused ]
[ "$(field ctl.svcd cause)" = steps ]
[ "$(field ctl.svcd t)" = 15000000 ]

svcd run ctl.svcd --until 102ns
svcd status ctl.svcd --raw
[ "$(field ctl.svcd cause)" = until ]
[ "$(field ctl.svcd t)" = 100000000 ]
[ "$(field ctl.svcd t_hold)" = 102000000 ]
[ "$(field ctl.svcd t_next)" = 105000000 ]

# The ack comes when the segment is handed to the saver (a forked child
# that compresses it and renames it into place)
[ $(ls ctl.svcd | grep -c '\.seg$') = 0 ]
svcd seal ctl.svcd
for n in $(seq 300); do
  [ $(ls ctl.svcd | grep -c '\.seg$') = 1 ] && break
  sleep 0.1
done
[ $(ls ctl.svcd | grep -c '\.seg$') = 1 ]
[ "$(field ctl.svcd state)" = paused ]

svcd run ctl.svcd
st=0
wait $pid || st=$?
pid=
cat ctl.log
[ $st = 0 ]
[ ! -e ctl.svcd/ctl ]
svcd check ctl.svcd

if command -v wavediff >/dev/null; then
  svcd export-vcd ctl.svcd -o export.vcd
  nvc --std=2008 -r --wave=svcd2.vcd --format=vcd svcd2
  wavediff svcd2.vcd export.vcd
fi

# A stop while paused ends the run gracefully: exit status 0, the store
# closed at the time it was paused at
SVCD_PAUSE=start bg stop.svcd stop.log
wait_ctl stop.svcd $pid
svcd wait stop.svcd --paused --timeout 30
svcd step stop.svcd 2
svcd stop stop.svcd
st=0
wait $pid || st=$?
pid=
cat stop.log
[ $st = 0 ]
[ ! -e stop.svcd/ctl ]
svcd check stop.svcd
svcd info stop.svcd | grep -q 'time *0 \.\. 10000000$'

echo PASSED
