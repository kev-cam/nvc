/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 D. Kevin Cameron
 *
 * The cache of decompressed segments: one file per segment on tmpfs
 * (/dev/shm/svcd-UID/KEY/SEQ.raw, KEY from the store's path), a page of
 * header (svcd_raw_head) and then the raw log, then the keyframe, each
 * page aligned, so a reader maps a file and uses it in place.
 *
 * A writer's log buffers are these files: the simulator appends into the
 * mapping, the saver child compresses it into the store and marks it DONE,
 * and the file stays as the cached copy.  Readers add files for segments
 * they decompress.  When the cache passes its limit (SVCD_CACHE, default a
 * quarter of RAM, over all of a user's stores) the least recently mapped
 * DONE files are unlinked; a reader that has one mapped keeps it until it
 * lets go.  Files of a writer that died (OPEN or SAVING, pid gone) go too.
 * Nothing here is ever the only copy except a FAILED segment, which stays.
 *
 * The store names its cache in a file `cache`: "DIR NONCE".  The nonce is
 * new for every run of a writer, so files left by an earlier run of the
 * same store are never taken for this one's.
 */
#include "svcd.h"
#include "svcd_internal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>

static size_t svcd_cache_parse_size(const char *s)
{
    char *end;
    double v = strtod(s, &end);
    switch (*end) {
    case 'k': case 'K': v *= 1024.0; break;
    case 'm': case 'M': v *= 1024.0 * 1024.0; break;
    case 'g': case 'G': v *= 1024.0 * 1024.0 * 1024.0; break;
    default: break;
    }
    return v > 0 ? (size_t)v : 0;
}

uint64_t svcd_cache_limit(void)
{
    const char *e = getenv("SVCD_CACHE");
    if (e && *e) return svcd_cache_parse_size(e); /* "0": no cache */
    long pages = sysconf(_SC_PHYS_PAGES), psz = sysconf(_SC_PAGESIZE);
    if (pages <= 0 || psz <= 0) return (uint64_t)1 << 30;
    return (uint64_t)pages * (uint64_t)psz / 4;
}

static int svcd_cache_root(char *buf, size_t len)
{
    const char *e = getenv("SVCD_CACHE_DIR");
    int n;
    if (e && *e)
        n = snprintf(buf, len, "%s", e);
    else
        n = snprintf(buf, len, "/dev/shm/svcd-%u", (unsigned)getuid());
    return n > 0 && (size_t)n < len ? 0 : -1;
}

static int svcd_cache_mkdirs(const char *path)
{
    char p[PATH_MAX];
    if (snprintf(p, sizeof p, "%s", path) >= (int)sizeof p) return -1;
    for (char *s = p + 1; *s; ++s) {
        if (*s != '/') continue;
        *s = 0;
        if (mkdir(p, 0777) != 0 && errno != EEXIST) return -1;
        *s = '/';
    }
    return (mkdir(p, 0777) == 0 || errno == EEXIST) ? 0 : -1;
}

/* KEY: the store's absolute path, hashed */
static int svcd_cache_dir_for(const char *store_dir, char *buf, size_t len)
{
    char root[PATH_MAX - 64], real[PATH_MAX];
    if (svcd_cache_root(root, sizeof root)) return -1;
    if (!realpath(store_dir, real)) return -1;
    int n = snprintf(buf, len, "%s/%016llx", root,
                     (unsigned long long)svcd_hash(real, strlen(real)));
    return n > 0 && (size_t)n < len ? 0 : -1;
}

int svcd_cache_key_dir(const char *store_dir, char *buf, size_t len)
{
    return svcd_cache_dir_for(store_dir, buf, len);
}

/* An existing directory at dirfd/name that must be ours: open it without
 * following a link, clear group/other write.  -1, errno ENOTDIR or EPERM
 * when it is not a directory of our own. */
static int svcd_cache_open_owned(int dirfd, const char *name)
{
    int fd = openat(dirfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ELOOP) errno = ENOTDIR;
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != geteuid()) {
        close(fd);
        errno = EPERM;
        return -1;
    }
    if ((st.st_mode & 022) && fchmod(fd, st.st_mode & 07755) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int svcd_cache_mkdirs_owned(const char *store_dir, char *keydir, size_t keylen, char *bad,
                            size_t badlen)
{
    char root[PATH_MAX - 64];
    if (badlen) bad[0] = 0;
    if (svcd_cache_root(root, sizeof root) || svcd_cache_dir_for(store_dir, keydir, keylen))
        return -1;
    /* Parents of the root: made if missing, not checked (they may be
     * /dev/shm or /tmp) */
    {
        char p[PATH_MAX];
        snprintf(p, sizeof p, "%s", root);
        for (char *q = p + 1; *q; ++q) {
            if (*q != '/') continue;
            *q = 0;
            if (mkdir(p, 0755) != 0 && errno != EEXIST) return -1;
            *q = '/';
        }
    }
    if (mkdir(root, 0755) == 0) chmod(root, 0755);
    else if (errno != EEXIST) return -1;
    int rfd = svcd_cache_open_owned(AT_FDCWD, root);
    if (rfd < 0) {
        if ((errno == EPERM || errno == ENOTDIR) && badlen) snprintf(bad, badlen, "%s", root);
        return -1;
    }
    const char *key = strrchr(keydir, '/') + 1; /* ROOT/KEY */
    if (mkdirat(rfd, key, 0755) == 0) fchmodat(rfd, key, 0755, 0);
    else if (errno != EEXIST) {
        close(rfd);
        return -1;
    }
    int kfd = svcd_cache_open_owned(rfd, key);
    if (kfd < 0 && (errno == EPERM || errno == ENOTDIR) && badlen)
        snprintf(bad, badlen, "%s", keydir);
    close(rfd);
    return kfd;
}

void svcd_cache_none(svcd_cache *c)
{
    memset(c, 0, sizeof *c);
    c->dirfd = -1;
}

void svcd_cache_close(svcd_cache *c)
{
    if (c->dirfd >= 0) close(c->dirfd);
    c->dirfd = -1;
}

static int svcd_cache_is_raw(const char *name)
{
    size_t l = strlen(name);
    return l > 4 && !strcmp(name + l - 4, ".raw");
}

int svcd_cache_writer_open(svcd_cache *c, int store_dirfd, const char *store_dir)
{
    svcd_cache_none(c);
    c->limit = svcd_cache_limit();
    unlinkat(store_dirfd, "cache", 0);
    if (!c->limit || svcd_cache_dir_for(store_dir, c->dir, sizeof c->dir)
        || svcd_cache_mkdirs(c->dir))
        return -1;
    c->dirfd = open(c->dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (c->dirfd < 0) return -1;

    /* What an earlier run of this store left */
    int dfd = dup(c->dirfd);
    DIR *d = dfd >= 0 ? fdopendir(dfd) : NULL;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)))
            if (svcd_cache_is_raw(e->d_name) || strstr(e->d_name, ".tmp"))
                unlinkat(c->dirfd, e->d_name, 0);
        closedir(d);
    } else if (dfd >= 0) {
        close(dfd);
    }

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    uint64_t seed[4] = {(uint64_t)ts.tv_sec, (uint64_t)ts.tv_nsec, (uint64_t)getpid(),
                        (uint64_t)(uintptr_t)c};
    c->nonce = svcd_hash(seed, sizeof seed) | 1;

    char line[PATH_MAX + 64];
    int n = snprintf(line, sizeof line, "%s %016llx\n", c->dir, (unsigned long long)c->nonce);
    int fd = openat(store_dirfd, "cache.tmp", O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0666);
    int ok = fd >= 0 && svcd_write_all(fd, line, (size_t)n) == 0;
    if (fd >= 0) ok = (close(fd) == 0) && ok;
    if (!ok || renameat(store_dirfd, "cache.tmp", store_dirfd, "cache") != 0) {
        unlinkat(store_dirfd, "cache.tmp", 0);
        svcd_cache_close(c);
        return -1;
    }
    return 0;
}

int svcd_cache_reader_open(svcd_cache *c, int store_dirfd, const char *store_dir)
{
    svcd_cache_none(c);
    c->limit = svcd_cache_limit();
    if (!c->limit) return -1;
    char line[PATH_MAX + 64] = "";
    int fd = openat(store_dirfd, "cache", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, line, sizeof line - 1);
        close(fd);
        line[n > 0 ? n : 0] = 0;
        char *sp = strrchr(line, ' ');
        if (!sp || (size_t)(sp - line) >= sizeof c->dir) return -1;
        memcpy(c->dir, line, (size_t)(sp - line));
        c->dir[sp - line] = 0;
        c->nonce = strtoull(sp + 1, NULL, 16);
    } else {
        /* A store whose writer kept no cache: readers keep one of their
         * own, named after the schema (rewritten by every run) */
        struct stat st;
        if (fstatat(store_dirfd, "schema", &st, 0)
            || svcd_cache_dir_for(store_dir, c->dir, sizeof c->dir))
            return -1;
        uint64_t seed[4] = {(uint64_t)st.st_ino, (uint64_t)st.st_mtim.tv_sec,
                            (uint64_t)st.st_mtim.tv_nsec, (uint64_t)st.st_size};
        c->nonce = svcd_hash(seed, sizeof seed) | 1;
        svcd_cache_mkdirs(c->dir);
    }
    c->dirfd = open(c->dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    return c->dirfd < 0 ? -1 : 0;
}

/*----------------------------------------------------------------------
 * Eviction
 */
typedef struct svcd_cache_ent {
    int dirfd; /* borrowed from the dir list */
    char name[48];
    uint64_t bytes;
    struct timespec mtime;
    int evictable;
} svcd_cache_ent;

static int svcd_cache_ent_cmp(const void *a, const void *b)
{
    const svcd_cache_ent *x = (const svcd_cache_ent *)a, *y = (const svcd_cache_ent *)b;
    if (x->mtime.tv_sec != y->mtime.tv_sec) return x->mtime.tv_sec < y->mtime.tv_sec ? -1 : 1;
    if (x->mtime.tv_nsec != y->mtime.tv_nsec) return x->mtime.tv_nsec < y->mtime.tv_nsec ? -1 : 1;
    return 0;
}

static int svcd_cache_evictable(int dirfd, const char *name, const struct stat *st)
{
    if (!strcmp(name, "control")) {
        /* A writer's control page (svcd_ctl.c): gone with its writer, or a
         * minute after it closed */
        uint8_t head[512];
        int fd = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) return 0;
        int ok = svcd_read_all(fd, head, sizeof head, 0) == 0;
        close(fd);
        if (!ok || memcmp(head, SVCD_CTL_MAGIC, 8)) return time(NULL) - st->st_mtim.tv_sec > 60;
        int32_t pid;
        uint32_t state;
        uint64_t start;
        memcpy(&pid, head + offsetof(svcd_ctl_page, pid), 4);
        memcpy(&start, head + offsetof(svcd_ctl_page, pid_start), 8);
        memcpy(&state, head + offsetof(svcd_ctl_page, state), 4);
        if (pid > 0 && !svcd_pid_alive(pid, start)) return 1;
        return state == SVCD_CTL_CLOSED && time(NULL) - st->st_mtim.tv_sec > 60;
    }
    if (!svcd_cache_is_raw(name)) {
        /* A reader's half-made file: gone once it is a minute old */
        return strstr(name, ".tmp") && time(NULL) - st->st_mtim.tv_sec > 60;
    }
    svcd_raw_head h;
    int fd = openat(dirfd, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    int ok = svcd_read_all(fd, &h, sizeof h, 0) == 0;
    close(fd);
    if (!ok || memcmp(h.magic, SVCD_RAW_MAGIC, 8)) return 1;
    if (h.state == SVCD_RAW_DONE) return 1;
    if (h.state == SVCD_RAW_FAILED) return 0; /* the only copy */
    /* OPEN or SAVING: only if its writer is gone */
    return h.pid > 0 && kill((pid_t)h.pid, 0) != 0 && errno == ESRCH;
}

void svcd_cache_evict(svcd_cache *c, uint64_t need)
{
    char root[PATH_MAX];
    if (c->dirfd < 0 || svcd_cache_root(root, sizeof root)) return;
    int rfd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (rfd < 0) return;
    DIR *rd = fdopendir(rfd);
    if (!rd) {
        close(rfd);
        return;
    }
    int *dirs = NULL;
    size_t ndirs = 0, capd = 0, nent = 0, cape = 0;
    svcd_cache_ent *ents = NULL;
    uint64_t total = 0;
    struct dirent *re;
    while ((re = readdir(rd))) {
        if (re->d_name[0] == '.') continue;
        int dfd = openat(rfd, re->d_name, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (dfd < 0) continue;
        int dfd2 = dup(dfd);
        DIR *d = dfd2 >= 0 ? fdopendir(dfd2) : NULL;
        if (!d) {
            if (dfd2 >= 0) close(dfd2);
            close(dfd);
            continue;
        }
        if (ndirs == capd) {
            capd = capd ? capd * 2 : 16;
            dirs = (int *)realloc(dirs, capd * sizeof *dirs);
        }
        dirs[ndirs++] = dfd;
        struct dirent *e;
        size_t files = 0;
        while ((e = readdir(d))) {
            if (e->d_name[0] != '.') ++files;
            if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof ents[0].name) continue;
            struct stat st;
            if (fstatat(dfd, e->d_name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode))
                continue;
            if (nent == cape) {
                cape = cape ? cape * 2 : 64;
                ents = (svcd_cache_ent *)realloc(ents, cape * sizeof *ents);
            }
            svcd_cache_ent *x = &ents[nent++];
            x->dirfd = dfd;
            snprintf(x->name, sizeof x->name, "%s", e->d_name);
            x->bytes = (uint64_t)st.st_blocks * 512;
            x->mtime = st.st_mtim;
            x->evictable = -1; /* read the header only if it comes to it */
            total += x->bytes;
        }
        closedir(d);
        /* A store's directory left empty: gone once it is a minute old (a
         * writer that has just made one fills it straight away) */
        struct stat dst;
        if (!files && fstat(dfd, &dst) == 0 && time(NULL) - dst.st_mtim.tv_sec > 60)
            unlinkat(rfd, re->d_name, AT_REMOVEDIR);
    }
    closedir(rd);

    if (total + need > c->limit && nent) {
        qsort(ents, nent, sizeof *ents, svcd_cache_ent_cmp);
        for (size_t i = 0; i < nent && total + need > c->limit; ++i) {
            svcd_cache_ent *x = &ents[i];
            struct stat st;
            if (fstatat(x->dirfd, x->name, &st, 0)) continue;
            if (!svcd_cache_evictable(x->dirfd, x->name, &st)) continue;
            if (unlinkat(x->dirfd, x->name, 0) == 0) total -= x->bytes;
        }
    }
    for (size_t i = 0; i < ndirs; ++i) close(dirs[i]);
    free(dirs);
    free(ents);
}

/*----------------------------------------------------------------------
 * Files
 */
static void svcd_cache_name(char *buf, size_t len, uint64_t seq)
{
    snprintf(buf, len, "%06llu.raw", (unsigned long long)seq);
}

size_t svcd_cache_page_up(size_t n)
{
    return (n + SVCD_RAW_HEAD - 1) & ~(size_t)(SVCD_RAW_HEAD - 1);
}

void *svcd_cache_create(svcd_cache *c, uint64_t seq, size_t cap, uint64_t t_last, char *tmpname,
                        int *fdp)
{
    /* Readers' files are made under a name of their own (threads of one
     * reader may fill the same segment at once) and renamed when whole */
    static unsigned counter;
    char name[64];
    if (tmpname) {
        snprintf(tmpname, 64, "%06llu.tmp.%ld.%u", (unsigned long long)seq, (long)getpid(),
                 __atomic_add_fetch(&counter, 1, __ATOMIC_RELAXED));
        snprintf(name, sizeof name, "%s", tmpname);
    } else {
        svcd_cache_name(name, sizeof name, seq);
    }
    size_t len = SVCD_RAW_HEAD + svcd_cache_page_up(cap);
    int fd = openat(c->dirfd, name, O_CREAT | O_RDWR | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return NULL;
    if (ftruncate(fd, (off_t)len) != 0) {
        close(fd);
        unlinkat(c->dirfd, name, 0);
        return NULL;
    }
    void *p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_NORESERVE, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        unlinkat(c->dirfd, name, 0);
        return NULL;
    }
    svcd_raw_head *h = (svcd_raw_head *)p;
    memcpy(h->magic, SVCD_RAW_MAGIC, 8);
    h->version = SVCD_FORMAT_VERSION;
    h->nonce = c->nonce;
    h->seq = seq;
    h->t_last = t_last;
    h->log_off = SVCD_RAW_HEAD;
    h->pid = (int32_t)getpid();
    h->time_exp = SVCD_EXP_NONE; /* no segment time yet (base_lo, base_hi: zero) */
    h->state = SVCD_RAW_OPEN;
    *fdp = fd;
    return p;
}

int svcd_cache_publish(svcd_cache *c, const char *tmpname, uint64_t seq)
{
    char name[64];
    svcd_cache_name(name, sizeof name, seq);
    if (renameat(c->dirfd, tmpname, c->dirfd, name) == 0) return 0;
    unlinkat(c->dirfd, tmpname, 0);
    return -1;
}

int svcd_cache_rename(svcd_cache *c, uint64_t from, uint64_t to)
{
    char a[64], b[64];
    svcd_cache_name(a, sizeof a, from);
    svcd_cache_name(b, sizeof b, to);
    return renameat(c->dirfd, a, c->dirfd, b);
}

void svcd_cache_unlink(svcd_cache *c, uint64_t seq)
{
    char name[64];
    svcd_cache_name(name, sizeof name, seq);
    unlinkat(c->dirfd, name, 0);
}

/* Map SEQ.raw read-only if it is this store's; *lenp = mapping length.
 * Marks it recently used. */
void *svcd_cache_map(svcd_cache *c, uint64_t seq, size_t *lenp)
{
    char name[64];
    svcd_cache_name(name, sizeof name, seq);
    int fd = openat(c->dirfd, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct stat st;
    void *p = MAP_FAILED;
    if (fstat(fd, &st) == 0 && (size_t)st.st_size >= SVCD_RAW_HEAD)
        p = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    if (p != MAP_FAILED) {
        const svcd_raw_head *h = (const svcd_raw_head *)p;
        if (memcmp(h->magic, SVCD_RAW_MAGIC, 8) || h->nonce != c->nonce || h->seq != seq) {
            munmap(p, (size_t)st.st_size);
            p = MAP_FAILED;
        } else {
            futimens(fd, NULL); /* LRU; not allowed on another user's file */
        }
    }
    close(fd);
    if (p == MAP_FAILED) return NULL;
    *lenp = (size_t)st.st_size;
    return p;
}
