/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * The index (svcd_index.h): store identities, a small RESP2 client, and
 * the announcements a writer makes.  No client library: the protocol is
 * a few lines, and the saver child must not take locks.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "svcd_index.h"
#include "svcd_internal.h"
#include "svcd_nvc.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

/*----------------------------------------------------------------------
 * Identity
 */
static void svcd_copy(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

/* The store's name: last path part without ".svcd" */
static void svcd_store_name(const char *dir, char *out, size_t cap)
{
    size_t n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/') --n;
    size_t b = n;
    while (b > 0 && dir[b - 1] != '/') --b;
    size_t l = n - b;
    if (l > 5 && !memcmp(dir + n - 5, ".svcd", 5)) l -= 5;
    if (l >= cap) l = cap - 1;
    memcpy(out, dir + b, l);
    out[l] = 0;
}

static void svcd_abs_path(const char *dir, char *out, size_t cap)
{
    char *r = realpath(dir, NULL);
    svcd_copy(out, cap, r ? r : dir);
    free(r);
}

void svcd_ident_init(svcd_ident *id, const char *dir, const char *run, const char *slice)
{
    memset(id, 0, sizeof *id);
    if (gethostname(id->host, sizeof id->host - 1) != 0) svcd_copy(id->host, sizeof id->host, "?");
    id->pid = (long long)getpid();
    id->start = (uint64_t)time(NULL);
    svcd_copy(id->state, sizeof id->state, "running");
    svcd_abs_path(dir, id->path, sizeof id->path);
    if (!getcwd(id->cwd, sizeof id->cwd)) id->cwd[0] = 0;

    char name[256];
    svcd_store_name(dir, name, sizeof name);
    const char *e;
    if (!run && (e = getenv("SVCD_RUN")) && *e) run = e;
    if (run)
        svcd_copy(id->run, sizeof id->run, run);
    else if ((e = getenv("SVCD_RUN_PREFIX")) && *e)
        snprintf(id->run, sizeof id->run, "%s/%s", e, name);
    else
        snprintf(id->run, sizeof id->run, "%s@%s:%lld", name, id->host, id->pid);
    if (!slice && (e = getenv("SVCD_SLICE")) && *e) slice = e;
    svcd_copy(id->slice, sizeof id->slice, slice ? slice : "0");

    /* The command line, arguments joined by spaces */
    int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, id->command, sizeof id->command - 1);
        close(fd);
        if (n > 0) {
            for (ssize_t i = 0; i < n; ++i)
                if (!id->command[i]) id->command[i] = ' ';
            while (n > 0 && id->command[n - 1] == ' ') --n;
            id->command[n] = 0;
        }
    }
}

/* ident lines: "key value", value with \\ and \n escaped */
static size_t svcd_put_line(char *buf, size_t at, size_t cap, const char *key, const char *val)
{
    size_t k = strlen(key);
    if (at + k + 2 >= cap) return at;
    memcpy(buf + at, key, k);
    at += k;
    buf[at++] = ' ';
    for (const char *p = val; *p && at + 3 < cap; ++p) {
        if (*p == '\\' || *p == '\n') {
            buf[at++] = '\\';
            buf[at++] = *p == '\n' ? 'n' : '\\';
        } else
            buf[at++] = *p;
    }
    buf[at++] = '\n';
    return at;
}

int svcd_ident_write(int dirfd, const svcd_ident *id)
{
    char buf[16384], num[3][32];
    size_t at = 0, cap = sizeof buf;
    snprintf(num[0], sizeof num[0], "%lld", id->pid);
    snprintf(num[1], sizeof num[1], "%llu", (unsigned long long)id->start);
    snprintf(num[2], sizeof num[2], "%llu", (unsigned long long)id->end);
    at = svcd_put_line(buf, at, cap, "run", id->run);
    at = svcd_put_line(buf, at, cap, "slice", id->slice);
    at = svcd_put_line(buf, at, cap, "host", id->host);
    at = svcd_put_line(buf, at, cap, "pid", num[0]);
    at = svcd_put_line(buf, at, cap, "dialect", id->dialect);
    at = svcd_put_line(buf, at, cap, "state", id->state);
    at = svcd_put_line(buf, at, cap, "start", num[1]);
    at = svcd_put_line(buf, at, cap, "end", num[2]);
    at = svcd_put_line(buf, at, cap, "path", id->path);
    at = svcd_put_line(buf, at, cap, "cwd", id->cwd);
    at = svcd_put_line(buf, at, cap, "command", id->command);
    int fd = openat(dirfd, "ident.tmp", O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return -1;
    int ok = svcd_write_all(fd, buf, at) == 0;
    ok = close(fd) == 0 && ok;
    if (!ok || renameat(dirfd, "ident.tmp", dirfd, "ident") != 0) {
        unlinkat(dirfd, "ident.tmp", 0);
        return -1;
    }
    return 0;
}

int svcd_ident_read(const char *dir, svcd_ident *id)
{
    memset(id, 0, sizeof *id);
    char name[256];
    svcd_store_name(dir, name, sizeof name);
    svcd_copy(id->run, sizeof id->run, name);
    svcd_copy(id->slice, sizeof id->slice, "0");
    svcd_copy(id->state, sizeof id->state, "done");
    svcd_abs_path(dir, id->path, sizeof id->path);

    char path[4200];
    snprintf(path, sizeof path, "%s/ident", dir);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[16384];
    while (fgets(line, sizeof line, f)) {
        char *sp = strchr(line, ' ');
        if (!sp) continue;
        *sp = 0;
        char *v = sp + 1, *o = v;
        for (char *p = v; *p && *p != '\n'; ++p) {
            if (*p == '\\' && p[1]) {
                ++p;
                *o++ = *p == 'n' ? '\n' : *p;
            } else
                *o++ = *p;
        }
        *o = 0;
        if (!strcmp(line, "run")) svcd_copy(id->run, sizeof id->run, v);
        else if (!strcmp(line, "slice")) svcd_copy(id->slice, sizeof id->slice, v);
        else if (!strcmp(line, "host")) svcd_copy(id->host, sizeof id->host, v);
        else if (!strcmp(line, "pid")) id->pid = atoll(v);
        else if (!strcmp(line, "dialect")) svcd_copy(id->dialect, sizeof id->dialect, v);
        else if (!strcmp(line, "state")) svcd_copy(id->state, sizeof id->state, v);
        else if (!strcmp(line, "start")) id->start = strtoull(v, NULL, 10);
        else if (!strcmp(line, "end")) id->end = strtoull(v, NULL, 10);
        else if (!strcmp(line, "cwd")) svcd_copy(id->cwd, sizeof id->cwd, v);
        else if (!strcmp(line, "command")) svcd_copy(id->command, sizeof id->command, v);
        /* path: where the store is now, not where it was written */
    }
    fclose(f);
    return 0;
}

/*----------------------------------------------------------------------
 * Connection
 */
struct svcd_index {
    char addr[512];
    struct sockaddr_storage sa;
    socklen_t salen;
};

svcd_index *svcd_index_open(const char *addr, char *err, size_t errlen)
{
    if (err && errlen) err[0] = 0;
    if (!addr) addr = getenv("SVCD_INDEX");
    if (!addr || !*addr) return NULL;
    svcd_index *ix = (svcd_index *)calloc(1, sizeof *ix);
    if (!ix) return NULL;
    svcd_copy(ix->addr, sizeof ix->addr, addr);
    if (!strncmp(addr, "unix:", 5)) {
        struct sockaddr_un *un = (struct sockaddr_un *)&ix->sa;
        const char *p = addr + 5;
        if (!strncmp(p, "//", 2)) p += 2;
        if (strlen(p) >= sizeof un->sun_path || !*p) {
            svcd_seterr(err, errlen, "svcd: index socket path too long or empty: %s", addr);
            free(ix);
            return NULL;
        }
        un->sun_family = AF_UNIX;
        strcpy(un->sun_path, p);
        ix->salen = (socklen_t)sizeof *un;
        return ix;
    }
    const char *p = addr;
    if (!strncmp(p, "redis://", 8)) p += 8;
    else if (!strncmp(p, "valkey://", 9)) p += 9;
    else if (!strncmp(p, "tcp://", 6)) p += 6;
    char host[256], port[16] = "6379";
    const char *colon = strrchr(p, ':');
    size_t hl = colon ? (size_t)(colon - p) : strlen(p);
    if (colon) {
        size_t pl = strcspn(colon + 1, "/");
        if (pl >= sizeof port) pl = sizeof port - 1;
        memcpy(port, colon + 1, pl);
        port[pl] = 0;
    } else
        hl = strcspn(p, "/");
    if (hl >= sizeof host) hl = sizeof host - 1;
    memcpy(host, p, hl);
    host[hl] = 0;
    if (host[0] == '[' && hl > 1 && host[hl - 1] == ']') {
        memmove(host, host + 1, hl - 2);
        host[hl - 2] = 0;
    }
    if (!host[0]) svcd_copy(host, sizeof host, "127.0.0.1");
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    int g = getaddrinfo(host, port, &hints, &res);
    if (g != 0 || !res) {
        svcd_seterr(err, errlen, "svcd: index %s: %s", addr, gai_strerror(g));
        free(ix);
        return NULL;
    }
    memcpy(&ix->sa, res->ai_addr, res->ai_addrlen);
    ix->salen = res->ai_addrlen;
    freeaddrinfo(res);
    return ix;
}

void svcd_index_close(svcd_index *ix) { free(ix); }
const char *svcd_index_addr(const svcd_index *ix) { return ix->addr; }

/*----------------------------------------------------------------------
 * RESP2
 */
static void svcd_ix_room(svcd_ixcmds *c, size_t more)
{
    if (c->oom || c->len + more <= c->cap) return;
    size_t cap = c->cap ? c->cap : 1024;
    while (cap < c->len + more) cap *= 2;
    char *p = (char *)realloc(c->p, cap);
    if (!p) {
        c->oom = 1;
        return;
    }
    c->p = p;
    c->cap = cap;
}

void svcd_ix_add(svcd_ixcmds *c, int argc, const char *const *argv)
{
    char head[32];
    int hn = snprintf(head, sizeof head, "*%d\r\n", argc);
    svcd_ix_room(c, (size_t)hn);
    if (c->oom) return;
    memcpy(c->p + c->len, head, (size_t)hn);
    c->len += (size_t)hn;
    for (int i = 0; i < argc; ++i) {
        size_t n = strlen(argv[i]);
        hn = snprintf(head, sizeof head, "$%zu\r\n", n);
        svcd_ix_room(c, (size_t)hn + n + 2);
        if (c->oom) return;
        memcpy(c->p + c->len, head, (size_t)hn);
        c->len += (size_t)hn;
        memcpy(c->p + c->len, argv[i], n);
        c->len += n;
        memcpy(c->p + c->len, "\r\n", 2);
        c->len += 2;
    }
    c->n++;
}

void svcd_ix_free(svcd_ixcmds *c)
{
    free(c->p);
    memset(c, 0, sizeof *c);
}

void svcd_ixreply_free(svcd_ixreply *r)
{
    if (!r) return;
    for (size_t i = 0; i < r->n; ++i) svcd_ixreply_free(r->elem[i]);
    free(r->elem);
    free(r->str);
    free(r);
}

void svcd_ixreplies_free(svcd_ixreply **r, int n)
{
    if (!r) return;
    for (int i = 0; i < n; ++i) svcd_ixreply_free(r[i]);
    free(r);
}

const char *svcd_ixreply_field(const svcd_ixreply *r, const char *field)
{
    if (!r || r->type != '*') return NULL;
    for (size_t i = 0; i + 1 < r->n; i += 2)
        if (r->elem[i]->str && !strcmp(r->elem[i]->str, field)) return r->elem[i + 1]->str;
    return NULL;
}

/* One reply at b[0..n): bytes it takes, 0 if incomplete, -1 if bad.
 * out NULL: only measure. */
static long svcd_parse(const char *b, size_t n, svcd_ixreply **out)
{
    const char *eol = (const char *)memchr(b, '\n', n);
    if (!eol) return 0;
    if (eol == b || eol[-1] != '\r') return -1;
    size_t line = (size_t)(eol - b) + 1;
    char type = b[0];
    long long v = 0;
    if (type == ':' || type == '$' || type == '*') {
        char num[32];
        size_t l = line - 3;
        if (l == 0 || l >= sizeof num) return -1;
        memcpy(num, b + 1, l);
        num[l] = 0;
        v = atoll(num);
    }
    svcd_ixreply *r = NULL;
    if (out) {
        r = (svcd_ixreply *)calloc(1, sizeof *r);
        if (!r) return -1;
        r->type = type;
    }
    long used = (long)line;
    switch (type) {
    case '+': case '-':
        if (r) {
            r->len = line - 3;
            r->str = (char *)malloc(r->len + 1);
            if (!r->str) goto bad;
            memcpy(r->str, b + 1, r->len);
            r->str[r->len] = 0;
        }
        break;
    case ':':
        if (r) r->integer = v;
        break;
    case '$':
        if (v < 0) {
            if (r) r->type = 0;
            break;
        }
        if ((unsigned long long)v > n || n - line < (size_t)v + 2) {
            svcd_ixreply_free(r);
            return 0;
        }
        if (r) {
            r->len = (size_t)v;
            r->str = (char *)malloc(r->len + 1);
            if (!r->str) goto bad;
            memcpy(r->str, b + line, r->len);
            r->str[r->len] = 0;
        }
        used += (long)v + 2;
        break;
    case '*':
        if (v < 0) {
            if (r) r->type = 0;
            break;
        }
        /* every element takes at least 3 bytes: wait for them before
         * allocating for them */
        if ((unsigned long long)v > (n - line) / 3) {
            svcd_ixreply_free(r);
            return 0;
        }
        if (r && v > 0) {
            r->elem = (svcd_ixreply **)calloc((size_t)v, sizeof *r->elem);
            if (!r->elem) goto bad;
        }
        for (long long i = 0; i < v; ++i) {
            long k = svcd_parse(b + used, n - (size_t)used, r ? &r->elem[i] : NULL);
            if (k <= 0) {
                svcd_ixreply_free(r);
                return k;
            }
            if (r) r->n++;
            used += k;
        }
        break;
    default:
        goto bad;
    }
    if (out) *out = r;
    return used;
bad:
    svcd_ixreply_free(r);
    return -1;
}

static long long svcd_ms_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int svcd_wait_fd(int fd, short ev, long long deadline)
{
    for (;;) {
        long long left = deadline - svcd_ms_now();
        if (left <= 0) return -1;
        struct pollfd p = {fd, ev, 0};
        int r = poll(&p, 1, (int)left);
        if (r > 0) return 0;
        if (r < 0 && errno != EINTR) return -1;
    }
}

int svcd_index_send(svcd_index *ix, const svcd_ixcmds *c, svcd_ixreply ***replies,
                    int timeout_ms, char *err, size_t errlen)
{
    if (replies) *replies = NULL;
    if (c->oom) {
        svcd_seterr(err, errlen, "svcd: index: out of memory");
        return -1;
    }
    if (c->n == 0) return 0;
    long long deadline = svcd_ms_now() + (timeout_ms > 0 ? timeout_ms : 2000);
    char *in = NULL;
    svcd_ixreply **rs = NULL;
    int rc = -1;
    int fd = socket(ix->sa.ss_family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        svcd_seterr(err, errlen, "svcd: index %s: %s", ix->addr, strerror(errno));
        return -1;
    }
    if (connect(fd, (const struct sockaddr *)&ix->sa, ix->salen) != 0) {
        int e = errno, so = 0;
        socklen_t sl = sizeof so;
        if ((e != EINPROGRESS && e != EAGAIN) || svcd_wait_fd(fd, POLLOUT, deadline) != 0
            || getsockopt(fd, SOL_SOCKET, SO_ERROR, &so, &sl) != 0 || so != 0) {
            svcd_seterr(err, errlen, "svcd: index %s: %s", ix->addr,
                        strerror(so ? so : (e == EINPROGRESS ? ETIMEDOUT : e)));
            goto done;
        }
    }
    {
        size_t off = 0, cap = 4096, have = 0, parsed = 0;
        int got = 0;
        in = (char *)malloc(cap);
        if (replies) rs = (svcd_ixreply **)calloc((size_t)c->n, sizeof *rs);
        if (!in || (replies && !rs)) {
            svcd_seterr(err, errlen, "svcd: index: out of memory");
            goto done;
        }
        while (got < c->n) {
            short ev = POLLIN | (off < c->len ? POLLOUT : 0);
            if (svcd_wait_fd(fd, ev, deadline) != 0) {
                svcd_seterr(err, errlen, "svcd: index %s: timed out", ix->addr);
                goto done;
            }
            if (off < c->len) {
                ssize_t w = send(fd, c->p + off, c->len - off, MSG_NOSIGNAL);
                if (w > 0) off += (size_t)w;
                else if (w < 0 && errno != EAGAIN && errno != EINTR) {
                    svcd_seterr(err, errlen, "svcd: index %s: %s", ix->addr, strerror(errno));
                    goto done;
                }
            }
            if (have == cap) {
                char *p = (char *)realloc(in, cap * 2);
                if (!p) {
                    svcd_seterr(err, errlen, "svcd: index: out of memory");
                    goto done;
                }
                in = p;
                cap *= 2;
            }
            ssize_t r = recv(fd, in + have, cap - have, 0);
            if (r == 0) {
                svcd_seterr(err, errlen, "svcd: index %s: connection closed", ix->addr);
                goto done;
            }
            if (r < 0) {
                if (errno == EAGAIN || errno == EINTR) continue;
                svcd_seterr(err, errlen, "svcd: index %s: %s", ix->addr, strerror(errno));
                goto done;
            }
            have += (size_t)r;
            while (got < c->n) {
                long k = svcd_parse(in + parsed, have - parsed, rs ? &rs[got] : NULL);
                if (k < 0) {
                    svcd_seterr(err, errlen, "svcd: index %s: bad reply", ix->addr);
                    goto done;
                }
                if (k == 0) break;
                parsed += (size_t)k;
                ++got;
            }
            if (parsed == have) parsed = have = 0;
        }
    }
    rc = 0;
done:
    close(fd);
    free(in);
    if (rc == 0 && replies)
        *replies = rs;
    else
        svcd_ixreplies_free(rs, c->n);
    return rc;
}

/*----------------------------------------------------------------------
 * Announcements
 */
#define SVCD_IX_TIMEOUT 1000

typedef struct svcd_keys {
    char run[600], slices[620], slice[800], seg[800], scope[620], events[620];
} svcd_keys;

static void svcd_keys_of(const svcd_ident *id, svcd_keys *k)
{
    snprintf(k->run, sizeof k->run, "wdb:run:%s", id->run);
    snprintf(k->slices, sizeof k->slices, "wdb:run:%s:slices", id->run);
    snprintf(k->slice, sizeof k->slice, "wdb:slice:%s:%s", id->run, id->slice);
    snprintf(k->seg, sizeof k->seg, "wdb:seg:%s:%s", id->run, id->slice);
    snprintf(k->scope, sizeof k->scope, "wdb:scope:%s", id->run);
    snprintf(k->events, sizeof k->events, "wdb:events:%s", id->run);
}

static void svcd_add_slice(svcd_ixcmds *c, const svcd_ident *id, const svcd_keys *k)
{
    char start[32], end[32], pid[32], now[32];
    snprintf(start, sizeof start, "%llu", (unsigned long long)id->start);
    snprintf(end, sizeof end, "%llu", (unsigned long long)id->end);
    snprintf(pid, sizeof pid, "%lld", id->pid);
    snprintf(now, sizeof now, "%llu", (unsigned long long)time(NULL));
    SVCD_IX(c, "ZADD", "wdb:runs", "NX", start, id->run);
    SVCD_IX(c, "HSETNX", k->run, "start", start);
    SVCD_IX(c, "HSETNX", k->run, "host", id->host);
    SVCD_IX(c, "HSETNX", k->run, "command", id->command);
    SVCD_IX(c, "HSETNX", k->run, "cwd", id->cwd);
    SVCD_IX(c, "SADD", k->slices, id->slice);
    SVCD_IX(c, "DEL", k->slice);
    SVCD_IX(c, "HSET", k->slice, "host", id->host, "pid", pid, "path", id->path, "dialect",
            id->dialect, "state", id->state, "start", start, "end", end, "heartbeat", now);
}

int svcd_index_register(svcd_index *ix, const svcd_ident *id, char *err, size_t errlen)
{
    svcd_keys k;
    svcd_keys_of(id, &k);
    svcd_ixcmds c;
    memset(&c, 0, sizeof c);
    svcd_add_slice(&c, id, &k);
    SVCD_IX(&c, "DEL", k.seg);
    SVCD_IX(&c, "XADD", k.events, "MAXLEN", "~", "100000", "*", "type", "open", "slice", id->slice);
    int rc = svcd_index_send(ix, &c, NULL, SVCD_IX_TIMEOUT, err, errlen);
    svcd_ix_free(&c);
    return rc;
}

static void svcd_add_seg(svcd_ixcmds *c, const svcd_keys *k, uint64_t seq, uint64_t t0,
                         uint64_t t1, uint64_t bytes)
{
    char score[32], member[128];
    snprintf(score, sizeof score, "%llu", (unsigned long long)t0);
    snprintf(member, sizeof member, "%llu %llu %llu %06llu.seg", (unsigned long long)seq,
             (unsigned long long)t1, (unsigned long long)bytes, (unsigned long long)seq);
    SVCD_IX(c, "ZADD", k->seg, score, member);
}

int svcd_index_segment(svcd_index *ix, const svcd_ident *id, uint64_t seq, uint64_t t_first,
                       uint64_t t_last, uint64_t bytes, char *err, size_t errlen)
{
    svcd_keys k;
    svcd_keys_of(id, &k);
    char now[32], s[32], t[32];
    snprintf(now, sizeof now, "%llu", (unsigned long long)time(NULL));
    snprintf(s, sizeof s, "%llu", (unsigned long long)seq);
    snprintf(t, sizeof t, "%llu", (unsigned long long)t_last);
    svcd_ixcmds c;
    memset(&c, 0, sizeof c);
    svcd_add_seg(&c, &k, seq, t_first, t_last, bytes);
    SVCD_IX(&c, "HSET", k.slice, "heartbeat", now);
    SVCD_IX(&c, "XADD", k.events, "MAXLEN", "~", "100000", "*", "type", "seal", "slice", id->slice,
            "seq", s, "t_last", t);
    int rc = svcd_index_send(ix, &c, NULL, SVCD_IX_TIMEOUT, err, errlen);
    svcd_ix_free(&c);
    return rc;
}

typedef struct svcd_scope_acc {
    svcd_ixcmds *c;
    const char *key, *slice;
} svcd_scope_acc;

static void svcd_scope_cb(void *user, const char *name, size_t len)
{
    svcd_scope_acc *a = (svcd_scope_acc *)user;
    char n[512];
    if (len >= sizeof n) len = sizeof n - 1;
    memcpy(n, name, len);
    n[len] = 0;
    SVCD_IX(a->c, "HSET", a->key, n, a->slice);
}

static void svcd_add_scopes(svcd_ixcmds *c, const svcd_keys *k, const svcd_ident *id,
                            svcd_store *s)
{
    svcd_scope_acc a = {c, k->scope, id->slice};
    svcd_store_scopes(s, svcd_scope_cb, &a);
}

int svcd_index_schema(svcd_index *ix, const svcd_ident *id, char *err, size_t errlen)
{
    svcd_store *s = svcd_store_open(id->path, err, errlen);
    if (!s) return -1;
    svcd_keys k;
    svcd_keys_of(id, &k);
    svcd_ixcmds c;
    memset(&c, 0, sizeof c);
    svcd_add_scopes(&c, &k, id, s);
    SVCD_IX(&c, "HSET", k.slice, "dialect", svcd_store_dialect(s));
    svcd_store_close(s);
    int rc = svcd_index_send(ix, &c, NULL, SVCD_IX_TIMEOUT, err, errlen);
    svcd_ix_free(&c);
    return rc;
}

int svcd_index_finish(svcd_index *ix, const svcd_ident *id, char *err, size_t errlen)
{
    svcd_keys k;
    svcd_keys_of(id, &k);
    char end[32];
    snprintf(end, sizeof end, "%llu", (unsigned long long)id->end);
    svcd_ixcmds c;
    memset(&c, 0, sizeof c);
    SVCD_IX(&c, "HSET", k.slice, "state", id->state, "end", end, "heartbeat", end);
    SVCD_IX(&c, "XADD", k.events, "MAXLEN", "~", "100000", "*", "type", "close", "slice", id->slice,
            "state", id->state);
    int rc = svcd_index_send(ix, &c, NULL, SVCD_IX_TIMEOUT, err, errlen);
    svcd_ix_free(&c);
    return rc;
}

int svcd_index_reindex(svcd_index *ix, const char *dir, char *err, size_t errlen)
{
    svcd_store *s = svcd_store_open(dir, err, errlen);
    if (!s) return -1;
    svcd_ident id;
    svcd_ident_read(dir, &id);
    svcd_copy(id.dialect, sizeof id.dialect, svcd_store_dialect(s));
    /* A writer that never finished: gone if it was on this host and its
     * process is not there any more */
    if (!strcmp(id.state, "running")) {
        char host[256] = "";
        gethostname(host, sizeof host - 1);
        if (!strcmp(host, id.host) && id.pid > 0 && kill((pid_t)id.pid, 0) != 0 && errno == ESRCH)
            svcd_copy(id.state, sizeof id.state, "dead");
    }
    svcd_keys k;
    svcd_keys_of(&id, &k);
    svcd_ixcmds c;
    memset(&c, 0, sizeof c);
    svcd_add_slice(&c, &id, &k);
    SVCD_IX(&c, "DEL", k.seg);
    /* (every file, as the savers announce them: also one saved ahead of
     * a segment that is not there) */
    for (size_t i = 0; i < svcd_store_nfiles(s); ++i) {
        const svcd_seg_info *g = svcd_store_file(s, i);
        svcd_add_seg(&c, &k, g->seq, g->t_first, g->t_last, g->file_bytes);
    }
    svcd_add_scopes(&c, &k, &id, s);
    svcd_store_close(s);
    int rc = svcd_index_send(ix, &c, NULL, 30000, err, errlen);
    svcd_ix_free(&c);
    return rc;
}

int svcd_index_clear(svcd_index *ix, char *err, size_t errlen)
{
    char cursor[32] = "0";
    do {
        svcd_ixcmds c;
        memset(&c, 0, sizeof c);
        SVCD_IX(&c, "SCAN", cursor, "MATCH", "wdb:*", "COUNT", "1000");
        svcd_ixreply **r = NULL;
        if (svcd_index_send(ix, &c, &r, 10000, err, errlen) != 0) {
            svcd_ix_free(&c);
            return -1;
        }
        svcd_ix_free(&c);
        if (!r[0] || r[0]->type != '*' || r[0]->n != 2 || !r[0]->elem[0]->str) {
            svcd_ixreplies_free(r, 1);
            svcd_seterr(err, errlen, "svcd: index: unexpected reply to SCAN");
            return -1;
        }
        svcd_copy(cursor, sizeof cursor, r[0]->elem[0]->str);
        svcd_ixreply *keys = r[0]->elem[1];
        if (keys->n) {
            svcd_ixcmds d;
            memset(&d, 0, sizeof d);
            for (size_t i = 0; i < keys->n; ++i) SVCD_IX(&d, "UNLINK", keys->elem[i]->str);
            int rc = svcd_index_send(ix, &d, NULL, 10000, err, errlen);
            svcd_ix_free(&d);
            if (rc) {
                svcd_ixreplies_free(r, 1);
                return -1;
            }
        }
        svcd_ixreplies_free(r, 1);
    } while (strcmp(cursor, "0"));
    return 0;
}

/*----------------------------------------------------------------------
 * Scopes
 */
int svcd_store_scopes(svcd_store *s, void (*fn)(void *user, const char *name, size_t len),
                      void *user)
{
    if (strcmp(svcd_store_dialect(s), SVCD_NVC_DIALECT)) return 0;
    const char *t;
    size_t n;
    uint32_t maxh;
    char err[256];
    if (svcd_nvc_vcd_header(s, &t, &n, &maxh, err, sizeof err)) return -1;
    /* Tokens: "$scope <kind> <name> $end" opens, "$upscope" closes */
    int depth = 0, found = 0;
    size_t i = 0;
    const char *tok[3];
    size_t tl[3];
    int have = 0;
    while (i < n) {
        while (i < n && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) ++i;
        size_t b = i;
        while (i < n && !(t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) ++i;
        if (i == b) break;
        if (have < 3) {
            tok[have] = t + b;
            tl[have] = i - b;
            ++have;
        }
        if (have == 1 && !(tl[0] == 6 && !memcmp(tok[0], "$scope", 6))) {
            if (tl[0] == 8 && !memcmp(tok[0], "$upscope", 8) && depth > 0) --depth;
            have = 0;
        } else if (have == 3) {
            if (depth == 0) {
                fn(user, tok[2], tl[2]);
                ++found;
            }
            ++depth;
            have = 0;
        }
    }
    return found;
}
