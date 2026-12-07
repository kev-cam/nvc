# libsvcd writer (vendored)

The writer half of Super-VCD (libsvcd), copied unchanged from
`libsvcd/` in kev-cam/surfer-ams at d9175c20: `svcd.h`, `svcd_nvc.h`
(the dialect nvc writes), `svcd_internal.h`, `svcd_util.c`,
`svcd_writer.c`.  `svcd-linux.c` is nvc's: it compiles the writer on
Linux only.  GPL-3.0-or-later, as nvc.

`nvc --wave --format=svcd` writes a store through it (src/rt/wave.c).
Reading, checking and exporting a store (`svcd info`, `svcd check`,
`svcd export-vcd`) is libsvcd's `svcd` tool; nvc only writes.

To update, copy the five files again from a newer libsvcd and change
the commit above.
