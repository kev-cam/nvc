set -xe

pwd
which nvc

# --format=svcd: a Super-VCD store (thirdparty/svcd, dialect "nvc").
# Each dumped signal has a net tap that appends its raw value to the
# store's log; at the end of a time step past the segment size (256 bytes
# here) the log is sealed into a numbered segment by a forked child.
#
# This checks the store's files.  With libsvcd's `svcd` tool on the PATH
# (kev-cam/surfer-ams, libsvcd/) the store is also checked (hashes,
# keyframe replay) and exported, and the export is compared with what
# --format=vcd writes: the same lines in each time step, in any order.

case $(uname -s) in
  Linux) ;;
  *) echo "svcd is written on Linux only"; exit 0 ;;
esac

cat > svcd1.vhd <<'VHDL'
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity svcd1 is
end entity;

architecture test of svcd1 is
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
VHDL

nvc --std=2008 -a svcd1.vhd -e svcd1
SVCD_SEGMENT=256 nvc --std=2008 -r --wave=svcd1.svcd --format=svcd svcd1

[ -f svcd1.svcd/schema ]
[ -f svcd1.svcd/manifest ]
grep -q nvc svcd1.svcd/schema
nsegs=$(ls svcd1.svcd | grep -c '\.seg$')
[ $nsegs -gt 2 ]

if command -v svcd >/dev/null && command -v wavediff >/dev/null; then
  svcd check svcd1.svcd
  svcd export-vcd svcd1.svcd -o export.vcd
  nvc --std=2008 -r --wave=svcd1.vcd --format=vcd svcd1
  wavediff svcd1.vcd export.vcd
fi

echo PASSED
