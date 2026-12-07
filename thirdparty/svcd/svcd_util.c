/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * Hash, zstd loader, I/O helpers.  Written to compile as C or C++ (the
 * Verilator runtime includes the library sources into one C++ file).
 */
#include "svcd_internal.h"

#include <dlfcn.h>
#include <pthread.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* 64-bit multiply-xor hash, 8 bytes at a time.  Not cryptographic; it
 * catches damaged files and is fast enough to run in the saver child. */
uint64_t svcd_hash(const void *p, size_t n)
{
    const unsigned char *b = (const unsigned char *)p;
    uint64_t h = 0x9e3779b97f4a7c15ull ^ (uint64_t)n;
    while (n >= 8) {
        uint64_t w;
        memcpy(&w, b, 8);
        h ^= w * 0xbf58476d1ce4e5b9ull;
        h = (h << 31 | h >> 33) * 0x94d049bb133111ebull;
        b += 8;
        n -= 8;
    }
    uint64_t t = 0;
    memcpy(&t, b, n);
    h ^= t * 0xbf58476d1ce4e5b9ull;
    h ^= h >> 29;
    h *= 0x94d049bb133111ebull;
    h ^= h >> 32;
    return h;
}

/* zstd ------------------------------------------------------------- */

#define SVCD_ZSTD_c_compressionLevel 100
#define SVCD_ZSTD_c_checksumFlag 201

static struct {
    int state; /* 0 untried, 1 loaded, -1 unavailable */
    size_t (*bound)(size_t);
    void *(*createCCtx)(void);
    size_t (*freeCCtx)(void *);
    size_t (*setParameter)(void *, int, int);
    size_t (*compress2)(void *, void *, size_t, const void *, size_t);
    size_t (*decompress)(void *, size_t, const void *, size_t);
    unsigned (*isError)(size_t);
} svcd_z;

/* Once per process, whichever thread asks first (readers replay segments
 * in parallel) */
static void svcd_zstd_load_once(void)
{
    void *h = dlopen("libzstd.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        svcd_z.state = -1;
        return;
    }
#define SVCD_SYM(f, n) (*(void **)&svcd_z.f = dlsym(h, n))
    SVCD_SYM(bound, "ZSTD_compressBound");
    SVCD_SYM(createCCtx, "ZSTD_createCCtx");
    SVCD_SYM(freeCCtx, "ZSTD_freeCCtx");
    SVCD_SYM(setParameter, "ZSTD_CCtx_setParameter");
    SVCD_SYM(compress2, "ZSTD_compress2");
    SVCD_SYM(decompress, "ZSTD_decompress");
    SVCD_SYM(isError, "ZSTD_isError");
#undef SVCD_SYM
    if (!svcd_z.bound || !svcd_z.createCCtx || !svcd_z.freeCCtx || !svcd_z.setParameter
        || !svcd_z.compress2 || !svcd_z.decompress || !svcd_z.isError) {
        svcd_z.state = -1;
        return;
    }
    svcd_z.state = 1;
}

int svcd_zstd_load(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, svcd_zstd_load_once);
    return svcd_z.state > 0 ? 0 : -1;
}

size_t svcd_zstd_bound(size_t n) { return svcd_z.state > 0 ? svcd_z.bound(n) : 0; }

size_t svcd_zstd_compress(void *dst, size_t cap, const void *src, size_t n, int level)
{
    if (svcd_z.state <= 0) return 0;
    void *cc = svcd_z.createCCtx();
    if (!cc) return 0;
    svcd_z.setParameter(cc, SVCD_ZSTD_c_compressionLevel, level);
    svcd_z.setParameter(cc, SVCD_ZSTD_c_checksumFlag, 1);
    size_t r = svcd_z.compress2(cc, dst, cap, src, n);
    svcd_z.freeCCtx(cc);
    return svcd_z.isError(r) ? 0 : r;
}

int svcd_zstd_decompress(void *dst, size_t n, const void *src, size_t stored)
{
    if (svcd_z.state <= 0 && svcd_zstd_load() != 0) return -1;
    size_t r = svcd_z.decompress(dst, n, src, stored);
    return (svcd_z.isError(r) || r != n) ? -1 : 0;
}

/* I/O ------------------------------------------------------------- */

int svcd_write_all(int fd, const void *p, size_t n)
{
    const char *c = (const char *)p;
    while (n) {
        ssize_t r = write(fd, c, n);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        c += r;
        n -= (size_t)r;
    }
    return 0;
}

int svcd_read_all(int fd, void *p, size_t n, uint64_t off)
{
    char *c = (char *)p;
    while (n) {
        ssize_t r = pread(fd, c, n, (off_t)off);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) return -1;
        c += r;
        n -= (size_t)r;
        off += (uint64_t)r;
    }
    return 0;
}

void svcd_seterr(char *err, size_t errlen, const char *fmt, ...)
{
    if (!err || !errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}
