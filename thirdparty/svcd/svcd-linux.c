/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The vendored libsvcd writer, where it builds: it uses fork, mmap and
 * mremap.  Elsewhere nothing, and nvc refuses --format=svcd (wave.c). */
#ifdef __linux__
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "svcd_util.c"
#include "svcd_cache.c"
#include "svcd_ctl.c"
#include "svcd_writer.c"
#include "svcd_reader.c"
#include "svcd_nvc.c"
#include "svcd_index.c"
#endif
