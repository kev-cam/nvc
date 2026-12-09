# libsvcd (vendored)

The writer half of Super-VCD (libsvcd) and what its index needs, copied
unchanged from `libsvcd/` in kev-cam/surfer-ams at 7f9a46c7:
`svcd.h`, `svcd_nvc.h` (the dialect nvc writes), `svcd_index.h`,
`svcd_internal.h`, `svcd_util.c`, `svcd_cache.c`, `svcd_writer.c`, `svcd_index.c`, and
`svcd_reader.c` with `svcd_nvc.c`, which the index uses for the design's
top-level scopes.  `svcd-linux.c` is nvc's: it compiles them on Linux
only.  GPL-3.0-or-later, as nvc.

`nvc --wave --format=svcd` writes a store through it (src/rt/wave.c).
With `SVCD_INDEX` set (a Valkey or Redis, `unix:/path` or `host:port`),
the store registers there and each segment is announced as it is saved
(run name from `SVCD_RUN` or `SVCD_RUN_PREFIX`).  Reading, checking,
exporting and finding stores (`svcd info`, `check`, `export-vcd`,
`find`, `reindex`) is libsvcd's `svcd` tool.

To update, copy the files again from a newer libsvcd and change the
commit above.
