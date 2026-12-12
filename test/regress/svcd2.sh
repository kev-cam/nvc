set -xe

pwd
which nvc

# The control channel of a --format=svcd store (thirdparty/svcd): while
# nvc runs, STORE/ctl names a page on tmpfs through which other processes
# pause the simulation at the end of a time step, step it, run it to a
# time, seal the open segment, stop it or choose which of the dumped
# signals are recorded (libsvcd's `svcd status`, `pause`, `step`, `run`,
# `seal`, `stop`, `select`).  SVCD_CTL=0 turns it off; SVCD_PAUSE=start
# pauses after time 0 has settled; SVCD_RECORD=none records only the
# values at time 0.
#
# Always checked: the channel is there while the run is and gone after
# it, SVCD_CTL=0 has none and writes the same segments (SVCD_RECORD=none
# too, which needs the channel), and Ctrl-C while paused ends the run at
# once, as without control.  With libsvcd's `svcd` tool on the PATH
# (kev-cam/surfer-ams, libsvcd/build) the run is also paused, stepped,
# run to a time, has signals selected out and back and is stopped
# through it, and the stores are checked and exported (a signal not
# recorded is unknown in the export; compared with --format=vcd when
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

-- Ends partway through the time step of 10 ns, in which x changed
entity svcd2fin is
end entity;

architecture test of svcd2fin is
  signal x : integer := 0;
  signal y : integer := 0;
begin
  process is
  begin
    wait for 5 ns;
    y <= 1;
    wait for 5 ns;
    x <= 7;
    y <= 2;
    wait for 0 ns;
    wait for 0 ns;
    std.env.finish;
    wait;
  end process;
end architecture;
VHDL

nvc --std=2008 -a svcd2.vhd -e svcd2 -e svcd2run -e svcd2fin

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

# SVCD_RECORD=none without the channel: a warning, and every signal is
# recorded as without it
SVCD_CTL=0 SVCD_RECORD=none SVCD_SEGMENT=256 run off3.svcd 2> off3.log
cat off3.log
grep -q 'SVCD_RECORD=none: no control channel' off3.log
for f in manifest $(cd off.svcd && ls | grep '\.seg$'); do
  cmp off.svcd/$f off3.svcd/$f
done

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

# cnt and r are selected out at 100 ns: their values are exact through
# it, so their M_OFF records go in at the next step, 105 ns.  Run to
# 200 ns without them, then record everything again (their values at
# 200 ns are recorded then).
svcd select ctl.svcd -'*.cnt' -'*.r' --list > sel.out
cat sel.out
grep -q '^- svcd2\.cnt\[7:0\]$' sel.out
grep -q '^- svcd2\.r$' sel.out
grep -q '^+ svcd2\.i$' sel.out
[ "$(field ctl.svcd recorded)" = 7/9 ]
[ "$(field ctl.svcd state)" = paused ]
svcd run ctl.svcd --until 200ns
[ "$(field ctl.svcd t)" = 200000000 ]
svcd select ctl.svcd +all
[ "$(field ctl.svcd recorded)" = 9/9 ]

svcd run ctl.svcd
st=0
wait $pid || st=$?
pid=
cat ctl.log
[ $st = 0 ]
[ ! -e ctl.svcd/ctl ]
svcd check ctl.svcd
svcd info ctl.svcd | grep -q '^not recorded: 2 spans'

# Unknown from 105 ns (cnt bxxxxxxxx, r rnan), no change of either
# before 200 ns, then their values
svcd export-vcd ctl.svcd -o export.vcd
awk '$1 == "$var" && $5 == "cnt[7:0]" { c = $4 }
     $1 == "$var" && $5 == "r" { r = $4 }
     /^#/ { t = substr($0, 2) + 0; next }
     NF == 2 && ($2 == c || $2 == r) {
       if (t == 105000000)
         nx += ($2 == c && $1 == "bxxxxxxxx") || ($2 == r && $1 == "rnan")
       else if (t > 105000000 && t < 200000000)
         bad++
       else if (t == 200000000)
         back += ($2 == c && $1 == "b00010100") || ($2 == r && $1 == "r10")
     }
     END { exit !(nx == 2 && back == 2 && bad == 0) }' export.vcd

if command -v wavediff >/dev/null; then
  nvc --std=2008 -r --wave=svcd2.vcd --format=vcd svcd2
  wavediff --end 104999999 svcd2.vcd export.vcd
  wavediff --start 200000001 svcd2.vcd export.vcd
  inside=$(wavediff --start 105000000 --end 199999999 svcd2.vcd \
             export.vcd | grep -v -e 'svcd2\.cnt\[7:0\] ' -e 'svcd2\.r ' || :)
  [ -z "$inside" ]
fi

# Selected out and back in the same pause: nothing is left out, the
# store is what an uncontrolled run writes
SVCD_PAUSE=start bg back.svcd back.log
wait_ctl back.svcd $pid
svcd wait back.svcd --paused --timeout 30
svcd run back.svcd --until 100ns
svcd select back.svcd -'*.cnt'
svcd select back.svcd +'*.cnt'
svcd run back.svcd
st=0
wait $pid || st=$?
pid=
[ $st = 0 ]
svcd check back.svcd
[ $(svcd info back.svcd | grep -c 'not recorded') = 0 ]
svcd export-vcd back.svcd -o back.vcd
if command -v wavediff >/dev/null; then
  wavediff svcd2.vcd back.vcd
fi

# Selected out after a seal while paused and back in after another: the
# segment after the second seal continues its time step
SVCD_PAUSE=start bg cont.svcd cont.log
wait_ctl cont.svcd $pid
svcd wait cont.svcd --paused --timeout 30
svcd run cont.svcd --until 100ns
svcd seal cont.svcd
svcd select cont.svcd -'*.cnt'
svcd run cont.svcd --until 150ns
svcd seal cont.svcd
svcd select cont.svcd +all
svcd run cont.svcd
st=0
wait $pid || st=$?
pid=
[ $st = 0 ]
svcd check cont.svcd
svcd info cont.svcd | grep -q '^not recorded: 1 span '
svcd info cont.svcd | grep -q '^segments *3$'
if command -v wavediff >/dev/null; then
  svcd export-vcd cont.svcd -o cont.vcd
  wavediff --end 104999999 svcd2.vcd cont.vcd
  wavediff --start 150000001 svcd2.vcd cont.vcd
fi

# SVCD_RECORD=none: the values at time 0, then nothing (unknown from
# the next step)
SVCD_RECORD=none run none.svcd
svcd check none.svcd
svcd info none.svcd | grep -q '^not recorded: 9 spans'
svcd export-vcd none.svcd -o none.vcd
[ "$(sed -n '/^#5000000$/,$p' none.vcd | grep -c x)" -gt 0 ]
[ "$(grep -c '^#' none.vcd)" = 3 ]

# Selected out at 5 ns, and the run ends in a delta cycle of the next
# step (std.env.finish at 10 ns + 2), whose end never comes: x changed in
# it unseen, so it is unknown from 10 ns, not 0 to the end
SVCD_PAUSE=start bg dfin.svcd dfin.log svcd2fin
wait_ctl dfin.svcd $pid
svcd wait dfin.svcd --paused --timeout 30
svcd run dfin.svcd --until 5ns
svcd select dfin.svcd -'*.x'
svcd run dfin.svcd
st=0
wait $pid || st=$?
pid=
cat dfin.log
[ $st = 0 ]
grep -q 'FINISH called' dfin.log
svcd check dfin.svcd
svcd info dfin.svcd | grep -q 'time *0 \.\. 10000000\( \|$\)'
svcd info dfin.svcd | grep -q '^not recorded: 1 span '
svcd export-vcd dfin.svcd -o dfin.vcd
cat dfin.vcd
awk '$1 == "$var" && $5 == "x" { x = $4 }
     /^#/ { t = substr($0, 2) + 0; next }
     NF == 2 && $2 == x && t > 0 {
       if (t == 10000000 && $1 ~ /^bx+$/) nx++; else bad++
     }
     END { exit !(nx == 1 && bad == 0) }' dfin.vcd

# Selected out at the step the run then ends at (a stop while paused):
# exact to the end, nothing left out
SVCD_PAUSE=start bg dstop.svcd dstop.log svcd2fin
wait_ctl dstop.svcd $pid
svcd wait dstop.svcd --paused --timeout 30
svcd run dstop.svcd --until 5ns
svcd select dstop.svcd -'*.x'
svcd stop dstop.svcd
st=0
wait $pid || st=$?
pid=
[ $st = 0 ]
svcd check dstop.svcd
svcd info dstop.svcd | grep -q 'time *0 \.\. 5000000\( \|$\)'
[ $(svcd info dstop.svcd | grep -c 'not recorded') = 0 ]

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
svcd info stop.svcd | grep -q 'time *0 \.\. 10000000\( \|$\)'

echo PASSED
