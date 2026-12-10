# libsvcd (vendored)

The writer half of Super-VCD (libsvcd) and what its index needs, copied
unchanged from `libsvcd/` in kev-cam/surfer-ams at 11178def:
`svcd.h`, `svcd_nvc.h` (the dialect nvc writes), `svcd_index.h`,
`svcd_internal.h`, `svcd_util.c`, `svcd_cache.c`, `svcd_ctl.c` (the
control channel), `svcd_writer.c`, `svcd_index.c`, and
`svcd_reader.c` with `svcd_nvc.c`, which the index uses for the design's
top-level scopes.  `svcd-linux.c` is nvc's: it compiles them on Linux
only.  GPL-3.0-or-later, as nvc.

`nvc --wave --format=svcd` writes a store through it (src/rt/wave.c).
With `SVCD_INDEX` set (a Valkey or Redis, `unix:/path` or `host:port`),
the store registers there and each segment is announced as it is saved
(run name from `SVCD_RUN` or `SVCD_RUN_PREFIX`).  While it runs, the
store has a control channel (unless `SVCD_CTL=0`): `svcd status`,
`pause`, `step`, `run [--until T]`, `seal`, `stop` and `select` (which
of the dumped signals are recorded from now on; `SVCD_RECORD=none`
starts with none) act on the simulation at the end of a time step
(while paused, `NVC_PARALLEL_PROCS` or `NVC_TWO_PHASE` worker threads
keep spinning, one core each, and a co-simulation's analog engine waits
too).  Reading, checking, exporting and finding stores (`svcd info`,
`check`, `export-vcd`, `find`, `reindex`) is libsvcd's `svcd` tool.

To update, copy the files again from a newer libsvcd and change the
commit above.
