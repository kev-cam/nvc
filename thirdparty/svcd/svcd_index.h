/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * The index: where runs, slices and segments are, kept in Redis or Valkey
 * (any server that speaks RESP2).  It is never the truth: every key can be
 * rebuilt from the stores' files with svcd_index_reindex().
 *
 * Keys (<run> and <slice> are taken as given, any bytes):
 *
 *   wdb:runs                    sorted set  start (unix s) -> run
 *   wdb:run:<run>               hash        start, host, command, cwd; and what
 *                                           others set: result, fail_time, ...
 *   wdb:run:<run>:slices        set         slice names
 *   wdb:slice:<run>:<slice>     hash        host, pid, path, dialect, state,
 *                                           start, end, heartbeat (unix s)
 *   wdb:seg:<run>:<slice>       sorted set  t_first -> "<seq> <t_last> <bytes> <file>"
 *   wdb:scope:<run>             hash        top-level scope -> slice
 *   wdb:events:<run>            stream      open, seal, close
 *
 * A store says which run and slice it is in its `ident` file.  A writer
 * takes them from svcd_writer_opts or the environment: SVCD_RUN, else
 * SVCD_RUN_PREFIX + "/" + the store's name, else "<name>@<host>:<pid>";
 * SVCD_SLICE, else "0".  The index is at SVCD_INDEX: "unix:/path",
 * "host:port" or "redis://host:port".
 */
#ifndef SVCD_INDEX_H
#define SVCD_INDEX_H

#include "svcd.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct svcd_ident {
    char run[512];
    char slice[128];
    char host[256];
    char dialect[64];
    char state[16]; /* running, done; dead when reindex finds its writer gone */
    char path[4096]; /* absolute */
    char command[2048];
    char cwd[1024];
    long long pid;
    uint64_t start, end; /* unix seconds; end 0 while running */
} svcd_ident;

/* An identity for a store being written in dir (run/slice NULL: from the
 * environment, as above). */
void svcd_ident_init(svcd_ident *id, const char *dir, const char *run, const char *slice);

/* <dir>/ident.  read: 0, or -1 if there is none (id then holds what
 * reindex assumes for an older store: run = the store's name, slice 0). */
int svcd_ident_read(const char *dir, svcd_ident *id);
int svcd_ident_write(int dirfd, const svcd_ident *id);

/*----------------------------------------------------------------------
 * Talking to the server: commands are batched and pipelined over one
 * connection that lives for one svcd_index_send().  Safe in a child
 * forked from a threaded process (sockets and poll only, plus malloc).
 */
typedef struct svcd_index svcd_index;

/* addr NULL: $SVCD_INDEX.  Returns NULL with err "" when no index is
 * configured, NULL with a message when addr is bad.  Names are resolved
 * here, so call it before forking. */
svcd_index *svcd_index_open(const char *addr, char *err, size_t errlen);
void svcd_index_close(svcd_index *ix);
const char *svcd_index_addr(const svcd_index *ix);

typedef struct svcd_ixcmds {
    char *p;
    size_t len, cap;
    int n;
    int oom;
} svcd_ixcmds;

void svcd_ix_add(svcd_ixcmds *c, int argc, const char *const *argv);
void svcd_ix_free(svcd_ixcmds *c);
#define SVCD_IX(c, ...)                                                                    \
    do {                                                                                   \
        const char *svcd_a_[] = {__VA_ARGS__};                                             \
        svcd_ix_add((c), (int)(sizeof svcd_a_ / sizeof svcd_a_[0]), svcd_a_);              \
    } while (0)

typedef struct svcd_ixreply {
    char type; /* + - : $ *, or 0 for a null */
    long long integer;
    char *str; /* + - $: NUL-terminated (may hold NULs) */
    size_t len;
    size_t n; /* *: elements */
    struct svcd_ixreply **elem;
} svcd_ixreply;

/* Send every command in c, read one reply each.  replies NULL: discard
 * them; else *replies = malloc'ed array of c->n trees (free with
 * svcd_ixreplies_free).  Returns 0, or -1 (err) if the server could not
 * be reached or the connection broke; error replies are not failures. */
int svcd_index_send(svcd_index *ix, const svcd_ixcmds *c, svcd_ixreply ***replies,
                    int timeout_ms, char *err, size_t errlen);
void svcd_ixreplies_free(svcd_ixreply **r, int n);
void svcd_ixreply_free(svcd_ixreply *r);
/* In a reply to HGETALL: the value of field, or NULL */
const char *svcd_ixreply_field(const svcd_ixreply *r, const char *field);

/*----------------------------------------------------------------------
 * Announcing (the writer calls these; reindex too)
 */
/* A slice starts: run registered, slice hash, segments of an earlier
 * store of the same run and slice dropped. */
int svcd_index_register(svcd_index *ix, const svcd_ident *id, char *err, size_t errlen);
/* A segment is on disk (called by the saver) */
int svcd_index_segment(svcd_index *ix, const svcd_ident *id, uint64_t seq, uint64_t t_first,
                       uint64_t t_last, uint64_t bytes, char *err, size_t errlen);
/* The schema is on disk: top-level scopes, where the dialect has them */
int svcd_index_schema(svcd_index *ix, const svcd_ident *id, char *err, size_t errlen);
/* The slice is finished (state and end from id) */
int svcd_index_finish(svcd_index *ix, const svcd_ident *id, char *err, size_t errlen);

/* Every key of one store, from its files.  Returns 0 or -1 (err). */
int svcd_index_reindex(svcd_index *ix, const char *dir, char *err, size_t errlen);
/* Delete every wdb:* key */
int svcd_index_clear(svcd_index *ix, char *err, size_t errlen);

/* Top-level scope names of a store (nvc: from its VCD header), one call
 * each.  Returns how many, or -1. */
int svcd_store_scopes(svcd_store *s, void (*fn)(void *user, const char *name, size_t len),
                      void *user);

#ifdef __cplusplus
}
#endif

#endif
