/*
 * resolver.c -- VHPI plugin for sv2vhdl resolution network generation
 *
 * Walks the elaborated design hierarchy, detects _driver/_others vector
 * signal pairs, and calls Python to generate resolver VHDL using
 * VHDL-2008 external names.
 *
 * Two-pass workflow:
 *   1. Discovery run with this plugin: generates + compiles resolver VHDL
 *   2. Standalone run: wrapper entity instantiates DUT + resolver
 *
 * Build:  make
 * Usage:  nvc -r --load=./libresolver.so <top_entity>
 *
 * Copyright (C) 2025  sv2ghdl contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include "vhpi_user.h"
#include "rt/model.h"
#include "rt/structs.h"
#include "ident.h"
#include "tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <ctype.h>
#include <float.h>
#include <math.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdarg.h>
#include <signal.h>

static int g_quiet = 0;
#define resolver_printf(...) do { if (!g_quiet) vhpi_printf(__VA_ARGS__); } while(0)

/* An error line, "** Error: resolver: ERROR - <text>", on stderr whatever
 * SV2VHDL_QUIET says.  vhpi_printf makes a line an nvc note, which
 * bin/vvp-sv2ghdl and vamos print on stdout as simulation output
 * ("ERROR - cannot import ..."); an error line is shown as nvc's own
 * errors are, apart from the design's output */
static void resolver_error(const char *fmt, ...)
{
    va_list ap;
    fflush(stdout);
    fputs("** Error: resolver: ERROR - ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

/* A warning line on stderr whatever SV2VHDL_QUIET says: for what may make
 * the nets other than the design's, which is not to pass unseen */
static void resolver_warning(const char *fmt, ...)
{
    va_list ap;
    fflush(stdout);
    fputs("** Warning: resolver: WARNING - ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>

/* NVC extension: port map and implicit type discovery */
extern const vhpiCharT *nvc_vhpi_get_port_map(vhpiHandleT inst_handle);
extern int nvc_vhpi_stitch_net(int nep, const vhpiCharT **inst_paths,
                               const vhpiCharT **ports,
                               const vhpiCharT *net_path);
extern const vhpiCharT *nvc_vhpi_get_driver_type(vhpiHandleT inst_handle,
                                                  const vhpiCharT *port_name);

/* ---------- Configuration ---------- */

#define MAX_NAME  512
#define MAX_TYPE  128
#define MAX_VAL   1024

/* Tran-like entity names (bidirectional switches using 'driver/'other).
 * SV_ALIAS is a permanent wire join (the SystemVerilog 'alias' short); it
 * uses the same 'driver/'other endpoint mechanism, so it resolves identically. */
static const char *tran_entities[] = {
    "SV_TRAN", "SV_TRANIF0", "SV_TRANIF1",
    "SV_RTRAN", "SV_RTRANIF0", "SV_RTRANIF1",
    "SV_ALIAS", "SV_STRENGTH_BUF",
    NULL
};

#define RESOLVER_MODULE  "sv2vhdl_resolver"
#define RESOLVER_FUNC    "resolve_net"

#define CACHE_DIR        "_sv2vhdl_cache"
#define VHPI_MODULE      "_sv2vhdl_vhpi"

/* Cycle sim: compiled state machine acceleration */
#define ACCEL_DIR           "_accel"

typedef void (*sm_eval_fn)(void);
typedef void (*sm_init_fn)(uint8_t **ptrs, int *widths, int n);
typedef void (*sm_reset_fn)(void);

/* ---------- Data structures ---------- */

#define MAX_HOPS      64   /* names kept of what a pin reaches its net through */

struct net_info;

/*
 * One endpoint on a net: a 'driver signal paired with a 'receiver (or 'other).
 */
typedef struct endpoint {
    char driver_ename[MAX_NAME];   /* external name path: ".top.inst.port.driver" */
    char receiver_ename[MAX_NAME]; /* external name path: ".top.inst.port.other" */
    char type_name[MAX_TYPE];      /* signal type */
    int  is_signal;                /* 1 if this reads the net signal directly (no receiver) */
    char mode[8];                  /* static port mode: "in"/"out"/"inout"/"" */
    char kind[24];                 /* primitive entity, lowercased: "sv_alias".. */
    char type_attrs[MAX_VAL];      /* the 'driver type's user attributes: "NAME=value" lines */
    struct net_info *other;        /* a switch's end: the net of its other end */
    struct net_info *other_wire;   /* ... and the wire of that net that the
                                      other end is on (join_shorts) */
    int  across;                   /* a switch's end whose other end is on
                                      another wire of its own net: with the
                                      short that joins the two wires, the
                                      switch is nothing */
    int  gone;                     /* a short's own pin: no end of the net (it
                                      says and hears nothing), but the way
                                      from it to the wire's signal is the
                                      wire's (stitch_register_net) */
    int  pair_first;               /* a switch's end: the one of its two by
                                      which the switch is told to the
                                      kernel (stitch_register_switches) */
} endpoint_t;

/*
 * A net requiring resolution: has a list of driver signals and
 * a corresponding list of receiver signals.
 */
typedef struct net_info {
    char net_name[MAX_NAME];
    int  id;                   /* its number, for the kernel (group_switches) */
    char init_value[MAX_VAL];  /* initial value of net signal (read at time 0) */
    endpoint_t *endpoints;     /* as many as the design puts on the net */
    int  n_endpoints;
    int  cap_endpoints;
    int  needs_resolution;
    int  has_span;             /* nvc said where in its object the net is */
    unsigned long long span_obj;    /* the object, as a number */
    unsigned long long span_off;    /* the scalar of it the net starts at */
    unsigned long long span_width;  /* the scalars the net has */
    int  kernel_named;         /* net_name is where nvc's kernel says the net ends */
    int  ends_at_port;         /* ... and that is a port of a module */
    char **aliases;            /* the ports the net is reached through, by name */
    int  n_aliases;
    char *long_name;           /* the whole name, if net_name is short for it
                                  (fit_ename) */
    struct net_info *shorted;  /* a wire of a net of several, which a short
                                  joins (join_shorts): the one of them that
                                  the net is known by -- itself, for that one */
    struct net_info *next_wire;  /* ... the next wire of that net; of the one
                                    that it is known by, the first other */
    struct net_info *last_wire;  /* (of the one that it is known by: the last) */
    int  offered;              /* the generator left the net to the kernel */
    int  first_short;          /* of the one that the net is known by: the
                                  first short of the net, as 1 + its place
                                  in g_shorts; 0: none */
    struct net_info *joined;   /* nets joined by switches: towards one of them */
    struct net_info *next;
} net_info_t;

/* ---------- Global state ---------- */

static net_info_t *g_nets = NULL;
static int g_total_instances = 0;

/* A short (sv_alias) between two wires: see join_shorts */
typedef struct {
    char inst[MAX_NAME];
    net_info_t *a, *b;
    int next;                  /* the next short of the same net, as 1 + its
                                  place in g_shorts; 0: none */
} short_t;

static short_t *g_shorts = NULL;
static int g_n_shorts = 0;

/* The net that a wire is part of, by the wire that the net is known by */
static net_info_t *short_rep(net_info_t *n)
{
    return n->shorted ? n->shorted : n;
}


/* The ends of a net that are ends of it: not the pins of shorts */
static int net_live_ends(const net_info_t *n)
{
    int live = 0;
    for (int i = 0; i < n->n_endpoints; i++)
        live += !n->endpoints[i].gone;
    return live;
}

/* Is a net resolved by its type (a RESOLUTION attribute on the type of an
 * end's 'driver)?  Of a net of several wires, any of them */
static int net_by_type(const net_info_t *n)
{
    for (const net_info_t *w = n; w; w = w->next_wire) {
        for (int i = 0; i < w->n_endpoints; i++) {
            if (strstr(w->endpoints[i].type_attrs, "RESOLUTION=") != NULL)
                return 1;
        }
    }
    return 0;
}
static int g_spelled = 0;   /* pins that are on a net by their spelling */
#define MAX_SPELLED_SHOWN 8
static int g_cut = 0;       /* names too long to keep */
static int g_depth = 0;
static char g_design_name[MAX_NAME] = {0};

/* Python state */
static int g_python_ok = 0;
static PyObject *g_py_module = NULL;
static PyObject *g_py_func = NULL;

/* ---------- Utility functions ---------- */

static int streqi(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        a++; b++;
    }
    return *a == *b;
}

static void safe_copy(char *dst, const char *src, size_t dstsz)
{
    if (!src) { dst[0] = '\0'; return; }
    size_t len = strlen(src);
    if (len >= dstsz) len = dstsz - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

/*
 * Convert a VHPI full name to an external name path.
 * VHPI format: ":ENTITY:SIGNAL" or ":ENTITY:INSTANCE:SIGNAL"
 * External name: ".entity.signal" or ".entity.instance.signal"
 * Simply: strip leading :/@ , replace : with . , lowercase.
 */
static void vhpi_to_ename(const char *vhpi_full, char *ename, size_t esz)
{
    const char *src = vhpi_full;

    /* Strip leading : or @ */
    while (*src == ':' || *src == '@') src++;

    /* Copy, replacing : with . and lowercasing */
    char *dst = ename;
    char *end = ename + esz - 1;

    /* Leading dot for absolute external name */
    if (dst < end) *dst++ = '.';

    while (*src && dst < end) {
        if (*src == ':')
            *dst++ = '.';
        else
            *dst++ = tolower((unsigned char)*src);
        src++;
    }
    *dst = '\0';
}

/*
 * A name of nvc's (`len` characters of it) as an ename, in a buffer of the
 * plugin's.  One that does not fit is kept as its beginning and a number
 * made of all of it, which stands for the rest: the pins of one net still
 * have one name for it, and two long names that begin alike are two names
 * (cut short, as such a name once was, they were one net).  The result is
 * then no path that nvc knows a signal by; the whole ename is returned for
 * that, to be freed by the caller (NULL if the name fits, or if there is no
 * memory for it).
 */
static char *fit_ename(const char *vhpi_name, size_t len, char *dst,
                       size_t dstsz)
{
    char *raw = malloc(len + 1);
    char *whole = malloc(len + 3);
    if (!raw || !whole) {
        free(raw);
        free(whole);
        safe_copy(dst, "?", dstsz);
        return NULL;
    }
    memcpy(raw, vhpi_name, len);
    raw[len] = '\0';
    vhpi_to_ename(raw, whole, len + 3);
    free(raw);

    const size_t elen = strlen(whole);
    if (elen < dstsz) {
        memcpy(dst, whole, elen + 1);
        free(whole);
        return NULL;
    }

    unsigned long long h = 1469598103934665603ULL;   /* FNV-1a */
    for (const unsigned char *p = (const unsigned char *)whole; *p; p++) {
        h ^= *p;
        h *= 1099511628211ULL;
    }

    const size_t keep = dstsz - 1 - 18;   /* '~', sixteen digits, '~' */
    memcpy(dst, whole, keep);
    snprintf(dst + keep, dstsz - keep, "~%016llx~", h);
    return whole;
}

/* The net that has this name, or that is reached through what has it */
static net_info_t *find_net(const char *name)
{
    for (net_info_t *n = g_nets; n; n = n->next) {
        if (streqi(n->net_name, name))
            return n;
        for (int i = 0; i < n->n_aliases; i++)
            if (streqi(n->aliases[i], name))
                return n;
    }
    return NULL;
}

static net_info_t *create_net(const char *name)
{
    net_info_t *n = calloc(1, sizeof(*n));
    if (!n) { resolver_printf("resolver: out of memory"); return NULL; }
    safe_copy(n->net_name, name, sizeof(n->net_name));
    n->next = g_nets;
    g_nets = n;
    return n;
}

/* One more name that a net is reached by (nothing if it has it already) */
static void net_add_alias(net_info_t *net, const char *name)
{
    if (streqi(net->net_name, name))
        return;
    for (int i = 0; i < net->n_aliases; i++)
        if (streqi(net->aliases[i], name))
            return;
    char **v = realloc(net->aliases, (net->n_aliases + 1) * sizeof(*v));
    char *copy = strdup(name);
    if (!v || !copy) {
        free(copy);
        if (v) net->aliases = v;
        resolver_printf("resolver: out of memory");
        return;
    }
    net->aliases = v;
    net->aliases[net->n_aliases++] = copy;
}

/* A net gets the name of where it ends; what it was called is kept as one
 * of the names it is reached by.  (Only a net that no pin has given a name
 * of the kernel's yet is renamed: it has no place in a signal yet, and
 * the new name is none that it is known by, or the net would have been
 * found by it.) */
static void net_rename(net_info_t *net, const char *name)
{
    char old[MAX_NAME];
    safe_copy(old, net->net_name, sizeof(old));
    safe_copy(net->net_name, name, sizeof(net->net_name));
    net->init_value[0] = '\0';   /* that of the signal of the new name */
    free(net->long_name);        /* (the caller says if the new one is short for one) */
    net->long_name = NULL;
    net_add_alias(net, old);
}

/* One more pin on a net, all of it zero */
static endpoint_t *net_new_endpoint(net_info_t *net)
{
    if (net->n_endpoints == net->cap_endpoints) {
        const int cap = net->cap_endpoints ? 2 * net->cap_endpoints : 4;
        endpoint_t *v = realloc(net->endpoints, cap * sizeof(*v));
        if (!v) {
            resolver_error("out of memory: a pin of net %s is left out",
                           net->net_name);
            return NULL;
        }
        net->endpoints = v;
        net->cap_endpoints = cap;
    }
    endpoint_t *ep = &net->endpoints[net->n_endpoints++];
    memset(ep, 0, sizeof(*ep));
    return ep;
}

/* A net is no more */
static void net_free(net_info_t *net)
{
    for (int i = 0; i < net->n_aliases; i++)
        free(net->aliases[i]);
    free(net->aliases);
    free(net->endpoints);
    free(net->long_name);
    free(net);
}

/* Two nets that are one: the pins and the names of `from` go to `into`,
 * and `from` is no more */
static void net_merge(net_info_t *into, net_info_t *from)
{
    for (int i = 0; i < from->n_endpoints; i++) {
        endpoint_t *ep = net_new_endpoint(into);
        if (ep)
            *ep = from->endpoints[i];
    }
    net_add_alias(into, from->net_name);
    for (int i = 0; i < from->n_aliases; i++)
        net_add_alias(into, from->aliases[i]);

    for (net_info_t **pp = &g_nets; *pp; pp = &(*pp)->next) {
        if (*pp == from) {
            *pp = from->next;
            break;
        }
    }
    net_free(from);
}

/*
 * The net of a pin.  `name` is its net as nvc names it, or as its actual
 * is spelled; `hops` are the names of the ports that nvc's kernel reaches
 * the net through from the pin (get_port_map_hops), if the kernel names it
 * (kernel_named).
 *
 * A pin inside a module, on a port of it, is on the net of the signal that
 * the port is mapped to, and so on outwards: the net is named by where it
 * ends.  Another pin of the same wire may have a name for it from further
 * in -- nvc could name its net only from its port map's actual, which
 * stops at the port of the module that the pin is in.  So pins are on one
 * net if they have ANY name of it in common: the net keeps every name it is
 * reached by, and takes for its own the one where the kernel says it ends.
 */
static net_info_t *net_of_pin(const char *name, char **hops, int nhops,
                              int kernel_named)
{
    net_info_t *net = find_net(name);
    for (int i = 0; i < nhops; i++) {
        net_info_t *other = find_net(hops[i]);
        if (other == NULL || other == net)
            continue;
        else if (net == NULL)
            net = other;
        else if (other->kernel_named && !net->kernel_named) {
            net_merge(other, net);
            net = other;
        }
        else
            net_merge(net, other);
    }

    if (net == NULL) {
        net = create_net(name);
        if (net == NULL)
            return NULL;
        net->kernel_named = kernel_named;
    }
    else if (kernel_named && !net->kernel_named) {
        if (!streqi(net->net_name, name))
            net_rename(net, name);
        net->kernel_named = 1;
    }

    for (int i = 0; i < nhops; i++)
        net_add_alias(net, hops[i]);
    net_add_alias(net, name);
    return net;
}

static int net_add_endpoint(net_info_t *net,
                            const char *driver_ename,
                            const char *receiver_ename,
                            const char *type_name,
                            const char *mode,
                            const char *kind)
{
    endpoint_t *ep = net_new_endpoint(net);
    if (ep == NULL)
        return -1;
    safe_copy(ep->driver_ename, driver_ename, sizeof(ep->driver_ename));
    safe_copy(ep->receiver_ename, receiver_ename, sizeof(ep->receiver_ename));
    safe_copy(ep->type_name, type_name, sizeof(ep->type_name));
    safe_copy(ep->mode, mode ? mode : "", sizeof(ep->mode));
    safe_copy(ep->kind, kind ? kind : "", sizeof(ep->kind));
    return 0;
}

/*
 * The user attributes of a port's 'driver type ("NAME=value" lines), through
 * the nvc extension nvc_vhpi_get_driver_type_attrs: how the generator is to
 * resolve a net can be said by its type, e.g.
 *     attribute resolution of rf_air : subtype is "arena";
 * Looked up at run time, so an nvc without the extension gives "".
 */
static void get_type_attrs(vhpiHandleT inst, const char *port_name,
                           char *buf, size_t len)
{
    typedef const vhpiCharT *(*fn_t)(vhpiHandleT, const vhpiCharT *);
    static fn_t fn = NULL;
    static int looked = 0;
    if (!looked) {
        looked = 1;
        fn = (fn_t)dlsym(RTLD_DEFAULT, "nvc_vhpi_get_driver_type_attrs");
    }
    buf[0] = '\0';
    if (fn == NULL)
        return;
    const vhpiCharT *a = fn(inst, (const vhpiCharT *)port_name);
    if (a != NULL)
        safe_copy(buf, (const char *)a, len);
}

/*
 * The net each port of an instance is on, through the nvc extension
 * nvc_vhpi_get_port_map_nets: "FORMAL=:TOP:G(1):FEED(3);...", the
 * hierarchical name of the signal that the port's actual stands for, by the
 * region that declares it, and the part of it that is meant.  A signal
 * declared in a generate or a block statement is a net of that region, and
 * a different one in each iteration of a for-generate; an alias and a block
 * statement's port are followed to the signal they stand for, and so is a
 * port of mode inout or in of the module that the instance is in, to the
 * signal that the module's instance maps it to: a pin inside a module is on
 * the net of the wire outside (a port of mode out is a net of its own, of
 * which the wire outside has the value as that of a driver).  nvc takes
 * the part from what its kernel joined the port to, so an index that only
 * running the design gives and a slice ("V(7 downto 4)") are the elements
 * that are meant, also behind a conversion.  A name after a "~" is one
 * that does not say which part is meant: nvc could not evaluate an index
 * of it, and the kernel has no joint for the port that leads to one part
 * of a signal.
 * Looked up at run time: an nvc without the extension gives NULL, and every
 * actual is then taken for a signal of the architecture around the instance.
 */
static const char *get_port_map_nets(vhpiHandleT inst)
{
    typedef const vhpiCharT *(*fn_t)(vhpiHandleT);
    static fn_t fn = NULL;
    static int looked = 0;
    if (!looked) {
        looked = 1;
        fn = (fn_t)dlsym(RTLD_DEFAULT, "nvc_vhpi_get_port_map_nets");
        if (fn == NULL)
            resolver_printf("resolver: WARNING - this nvc does not say where "
                            "a port map's actual is declared: a signal "
                            "declared in a generate or block statement is "
                            "taken for one of the architecture around it");
    }
    return fn ? (const char *)fn(inst) : NULL;
}

/*
 * Where in its object the net of each port is, through the nvc extension
 * nvc_vhpi_get_port_map_spans: "FORMAL=object,offset,width;...", for the
 * ports whose net nvc names by what its kernel joined them to.  Two nets
 * that share scalars of one object without being the same part of it are
 * found by these (check_spans).  NULL from an nvc without the extension.
 */
static const char *get_port_map_spans(vhpiHandleT inst)
{
    typedef const vhpiCharT *(*fn_t)(vhpiHandleT);
    static fn_t fn = NULL;
    static int looked = 0;
    if (!looked) {
        looked = 1;
        fn = (fn_t)dlsym(RTLD_DEFAULT, "nvc_vhpi_get_port_map_spans");
    }
    return fn ? (const char *)fn(inst) : NULL;
}

/*
 * What the net of each port is reached through, through the nvc extension
 * nvc_vhpi_get_port_map_hops: "FORMAL=name|name;...", for the ports whose
 * net nvc names by what its kernel joined them to: the ports of the modules
 * and blocks between the pin and its net, each as nvc_vhpi_get_port_map_nets
 * would name it, the one that the pin's port map names first.  These are
 * names that other pins of the same net may have for it (net_of_pin).
 * NULL from an nvc without the extension.
 */
static const char *get_port_map_hops(vhpiHandleT inst)
{
    typedef const vhpiCharT *(*fn_t)(vhpiHandleT);
    static fn_t fn = NULL;
    static int looked = 0;
    if (!looked) {
        looked = 1;
        fn = (fn_t)dlsym(RTLD_DEFAULT, "nvc_vhpi_get_port_map_hops");
    }
    return fn ? (const char *)fn(inst) : NULL;
}

/* A pin whose 'driver type carries a RESOLUTION attribute */
static int port_type_resolved(vhpiHandleT inst, const char *port_name)
{
    char attrs[MAX_VAL];
    get_type_attrs(inst, port_name, attrs, sizeof(attrs));
    return strncmp(attrs, "RESOLUTION=", 11) == 0
        || strstr(attrs, "\nRESOLUTION=") != NULL;
}

static int inst_has_type_resolved_port(vhpiHandleT inst)
{
    vhpiHandleT piter = vhpi_iterator(vhpiPortDecls, inst);
    if (!piter)
        return 0;
    int found = 0;
    for (vhpiHandleT port = vhpi_scan(piter); port; port = vhpi_scan(piter)) {
        const char *name = (const char *)vhpi_get_str(vhpiNameP, port);
        if (!found && name && port_type_resolved(inst, name))
            found = 1;
        vhpi_release_handle(port);
    }
    vhpi_release_handle(piter);
    return found;
}

/*
 * Read the initial value of a net signal via VHPI.
 * Called at start_of_sim, so signals have their declared initial values.
 * Stores the value string (e.g., "0", "1", "U", "0000") in net->init_value.
 */
static void read_net_init(net_info_t *net)
{
    if (net->init_value[0] != '\0')
        return;  /* already read */

    /* Strip leading dot from ename for vhpi_handle_by_name */
    const char *path = net->long_name ? net->long_name : net->net_name;
    if (*path == '.') path++;

    vhpiHandleT sig = vhpi_handle_by_name(path, NULL);
    if (!sig) {
        safe_copy(net->init_value, "U", sizeof(net->init_value));
        return;
    }

    char valbuf[MAX_VAL];
    vhpiValueT val;
    memset(&val, 0, sizeof(val));
    val.format = vhpiStrVal;
    val.bufSize = sizeof(valbuf);
    val.value.str = (vhpiCharT *)valbuf;

    if (vhpi_get_value(sig, &val) == 0)
        safe_copy(net->init_value, valbuf, sizeof(net->init_value));
    else
        safe_copy(net->init_value, "U", sizeof(net->init_value));

    vhpi_release_handle(sig);
}

static int is_tran_entity(const char *entity_name)
{
    for (const char **p = tran_entities; *p; p++)
        if (streqi(entity_name, *p))
            return 1;
    return 0;
}

/*
 * Parse a port map string from nvc_vhpi_get_port_map().
 * Format: "FORMAL1=ACTUAL1;FORMAL2=ACTUAL2;..."
 * Looks up the given formal_name and copies the actual name to dst.
 * Returns 1 on success, 0 if not found.
 */
static int portmap_lookup(const char *portmap, const char *formal_name,
                          char *dst, size_t dstsz)
{
    if (!portmap || !formal_name) return 0;

    const char *p = portmap;
    size_t flen = strlen(formal_name);

    while (*p) {
        /* Match formal name (case-insensitive) */
        const char *eq = strchr(p, '=');
        if (!eq) break;

        size_t name_len = (size_t)(eq - p);
        int match = (name_len == flen);
        if (match) {
            for (size_t i = 0; i < flen; i++) {
                if (tolower((unsigned char)p[i]) !=
                    tolower((unsigned char)formal_name[i])) {
                    match = 0;
                    break;
                }
            }
        }

        /* Find end of actual (next ';' or end of string) */
        const char *actual_start = eq + 1;
        const char *semi = strchr(actual_start, ';');
        size_t actual_len = semi ? (size_t)(semi - actual_start)
                                 : strlen(actual_start);

        if (match) {
            if (actual_len >= dstsz) actual_len = dstsz - 1;
            memcpy(dst, actual_start, actual_len);
            dst[actual_len] = '\0';
            return 1;
        }

        p = semi ? semi + 1 : actual_start + actual_len;
    }
    return 0;
}

/*
 * Where the actual of a formal starts in a port map string of nvc's
 * ("FORMAL1=ACTUAL1;FORMAL2=..."), or NULL; it ends at the next ';' or at
 * the end of the string.  For what may be longer than a buffer.
 */
static const char *portmap_find(const char *portmap, const char *formal_name)
{
    if (!portmap || !formal_name) return NULL;

    const size_t flen = strlen(formal_name);
    for (const char *p = portmap; *p; ) {
        const char *eq = strchr(p, '=');
        if (!eq) break;

        if ((size_t)(eq - p) == flen && strncasecmp(p, formal_name, flen) == 0)
            return eq + 1;

        const char *semi = strchr(eq + 1, ';');
        if (!semi) break;
        p = semi + 1;
    }
    return NULL;
}

/* A name that is too long to keep is not kept in part: cut short, it could
 * be the name of something else */
static void name_cut(const char *what, const char *inst, const char *port,
                     size_t len)
{
    if (++g_cut <= MAX_SPELLED_SHOWN)
        resolver_warning("%s of %s.%s has %zu characters, more than the %d "
                         "that are kept: it is left out", what, inst, port,
                         len, MAX_NAME - 1);
}

/* The same of a pin: its name is that of its instance, which is as long as
 * the instance is deep in the design.  A pin under a name that does not
 * fit is on no net, and that is said */
static int g_long_path = 0;   /* in a region whose name does not fit */

static void path_cut(const char *prefix, const char *name)
{
    if (++g_cut <= MAX_SPELLED_SHOWN)
        resolver_warning("the name of %s, below %.64s..., has more than the "
                         "%d characters that are kept: it is left out, and "
                         "is on no net", name, prefix, MAX_NAME - 1);
}

/* ---------- Hierarchy walker ---------- */

static const char *get_name(vhpiHandleT h)
{
    return (const char *)vhpi_get_str(vhpiNameP, h);
}

static const char *get_full_name(vhpiHandleT h)
{
    return (const char *)vhpi_get_str(vhpiFullNameP, h);
}

static void indent(void)
{
    for (int i = 0; i < g_depth; i++)
        resolver_printf("  ");
}

/*
 * Get type info for a signal.
 * sig_type_buf: full type name ("STD_LOGIC_VECTOR" or "STD_LOGIC")
 * elem_type_buf: element type for arrays ("STD_ULOGIC"), same as sig for scalars
 */
static void get_type_info(vhpiHandleT sig, char *sig_type_buf, size_t stbufsz,
                          char *elem_type_buf, size_t etbufsz)
{
    sig_type_buf[0] = '\0';
    elem_type_buf[0] = '\0';
    vhpiHandleT type = vhpi_handle(vhpiType, sig);
    if (!type) {
        safe_copy(sig_type_buf, "?", stbufsz);
        safe_copy(elem_type_buf, "?", etbufsz);
        return;
    }

    /* Get the signal's own type name */
    const char *tn = (const char *)vhpi_get_str(vhpiNameP, type);
    safe_copy(sig_type_buf, tn ? tn : "?", stbufsz);

    /* Try to get element type (for arrays) */
    vhpiHandleT etype = vhpi_handle(vhpiElemType, type);
    if (etype) {
        const char *etn = (const char *)vhpi_get_str(vhpiNameP, etype);
        safe_copy(elem_type_buf, etn ? etn : "?", etbufsz);
        vhpi_release_handle(etype);
    } else {
        /* Scalar: element type = signal type */
        safe_copy(elem_type_buf, tn ? tn : "?", etbufsz);
    }
    vhpi_release_handle(type);
}

/*
 * Scan instances in a region.  For each instance whose entity is a
 * tran-like primitive, use nvc_vhpi_get_port_map() to discover the
 * actual signal each inout port connects to, and group endpoints
 * by actual signal (the "net").
 *
 * Example: tran instances with port map(a => ac(2), b => ac(3))
 *   - Signal AC(2) gets an endpoint: {tc.a.driver, tc.a.other}
 *   - Signal AC(3) gets an endpoint: {tc.b.driver, tc.b.other}
 *
 * path_prefix is the accumulated hierarchical ename path, e.g.
 * ".test_tran_str.gen_chain(1)"
 *
 * A net is named by the signal that the pin's actual stands for, where it
 * is declared, and the part of it that is meant: nvc says which that is
 * (get_port_map_nets), a signal of the architecture, of a generate or block
 * statement between it and the instance, of a package, or -- through the
 * ports of the modules around the instance -- of an architecture further
 * out.  The names of those ports are names of the net too (net_of_pin):
 * another pin may have one of them for its net.  Where nvc names
 * none (its kernel joined the port to no one part of a signal and the
 * actual as written leads to none: a pin behind a conversion to a record,
 * on an element of an alias of a slice), the actual is known by its
 * spelling and sig_prefix, the ename path of the enclosing architecture
 * (e.g. ".test_tran_str"), as every actual once was; where nvc's name does
 * not say which part is meant, the pin joins those spelled the same.  Both
 * are said, for the first few pins.
 * A pin left open is a net of its own, "<instance>.<port>.open".
 */
static void scan_instances(vhpiHandleT region, const char *path_prefix,
                           const char *sig_prefix)
{
    vhpiHandleT iter = vhpi_iterator(vhpiCompInstStmts, region);
    if (!iter) return;

    for (vhpiHandleT inst = vhpi_scan(iter); inst; inst = vhpi_scan(iter)) {
        const char *inst_name = get_name(inst);
        g_total_instances++;

        /* Get entity name */
        const char *entity_name = NULL;
        vhpiHandleT du = vhpi_handle(vhpiDesignUnit, inst);
        if (du) {
            vhpiHandleT entity = vhpi_handle(vhpiPrimaryUnit, du);
            if (entity) {
                entity_name = get_name(entity);
                vhpi_release_handle(entity);
            }
            vhpi_release_handle(du);
        }

        /* Build full instance ename path */
        char inst_ename[MAX_NAME];
        char inst_lower[MAX_NAME];
        safe_copy(inst_lower, inst_name ? inst_name : "?", sizeof(inst_lower));
        for (char *c = inst_lower; *c; c++)
            *c = tolower((unsigned char)*c);
        snprintf(inst_ename, sizeof(inst_ename), "%s.%s",
                 path_prefix, inst_lower);

        indent();
        resolver_printf("  instance: %s  entity: %s  ename: %s",
                     inst_name ? inst_name : "?",
                     entity_name ? entity_name : "?",
                     inst_ename);

        /* Any other component takes part through those of its pins whose
         * 'driver type says how it resolves (a RESOLUTION attribute on the
         * type, e.g. an antenna's arena pin): only those pins join nets */
        const int by_type = !entity_name || !is_tran_entity(entity_name);
        if (by_type && !inst_has_type_resolved_port(inst)) {
            vhpi_release_handle(inst);
            continue;
        }

        if (g_long_path
            || strlen(path_prefix) + 1 + strlen(inst_lower) >= MAX_NAME) {
            path_cut(path_prefix, inst_lower);
            vhpi_release_handle(inst);
            continue;
        }

        /* Get port map from NVC extension */
        const vhpiCharT *portmap =
            (const vhpiCharT *)nvc_vhpi_get_port_map(inst);
        if (!portmap) {
            indent();
            resolver_printf("    WARNING: no port map for tran instance");
            vhpi_release_handle(inst);
            continue;
        }

        indent();
        resolver_printf("    portmap: %s", (const char *)portmap);

        /* The net of each port (NULL: an nvc that cannot say), where in
         * its object it is, and what it is reached through.  Each string
         * is nvc's until the next is asked for, so the first two are kept */
        const char *nets_now = get_port_map_nets(inst);
        char *nets = nets_now ? strdup(nets_now) : NULL;
        const char *spans_now = get_port_map_spans(inst);
        char *spans = spans_now ? strdup(spans_now) : NULL;
        const char *hops = get_port_map_hops(inst);

        /* Scan inout ports, using port map to identify actual signals */
        vhpiHandleT piter = vhpi_iterator(vhpiPortDecls, inst);
        if (!piter) {
            free(nets);
            free(spans);
            vhpi_release_handle(inst);
            continue;
        }

        for (vhpiHandleT port = vhpi_scan(piter); port;
             port = vhpi_scan(piter)) {
            /* Static direction for the Python generator: alias-class
             * emission needs to know which endpoints can ever drive */
            vhpiModeT mode = (vhpiModeT)vhpi_get(vhpiModeP, port);
            const char *mode_str =
                mode == vhpiInMode ? "in" :
                mode == vhpiOutMode ? "out" :
                mode == vhpiInoutMode ? "inout" : "";

            const char *port_name = get_name(port);
            if (!port_name) {
                vhpi_release_handle(port);
                continue;
            }

            /* Get implicit signal type (actual 'driver type, not port type).
             * Falls back to port element type if no implicit signal found. */
            char port_type[MAX_TYPE], port_etype[MAX_TYPE];
            get_type_info(port, port_type, sizeof(port_type),
                          port_etype, sizeof(port_etype));

            const vhpiCharT *drv_type =
                nvc_vhpi_get_driver_type(inst, (const vhpiCharT *)port_name);
            if (drv_type)
                safe_copy(port_etype, (const char *)drv_type,
                          sizeof(port_etype));
            if (by_type && !port_type_resolved(inst, port_name)) {
                vhpi_release_handle(port);
                continue;
            }

            char port_lower[MAX_NAME];
            safe_copy(port_lower, port_name, sizeof(port_lower));
            for (char *c = port_lower; *c; c++)
                *c = tolower((unsigned char)*c);

            /* (".<port>.driver" after the instance's name) */
            if (strlen(inst_ename) + strlen(port_lower) + 9 > MAX_NAME) {
                path_cut(inst_ename, port_lower);
                vhpi_release_handle(port);
                continue;
            }

            /* Look up actual signal from port map */
            char actual[MAX_NAME];
            if (!portmap_lookup((const char *)portmap, port_name,
                                actual, sizeof(actual))) {
                indent();
                resolver_printf("    WARNING: port %s not in port map", port_name);
                vhpi_release_handle(port);
                continue;
            }

            /* A pin left open is a net of its own (one end): its actual
             * is no signal, and the open pins of an architecture share
             * nothing */
            const int is_open = strcmp(actual, "OPEN") == 0;

            /* Lowercase the actual signal name */
            for (char *c = actual; *c; c++)
                *c = tolower((unsigned char)*c);

            /* Build net name: the signal the actual stands for, as nvc
             * names it, e.g. ".test_tran_str.ac(2)" for a signal of the
             * architecture, ".top.g(1).feed" for one declared in an
             * iteration of a generate; else sig_prefix + "." + actual */
            char net_full[MAX_NAME];
            char net_name[MAX_NAME];
            char *net_whole = NULL;   /* what net_name is short for */
            int unsure = 0, unnamed = 0;
            if (is_open)
                snprintf(net_name, sizeof(net_name), "%s.%s.open",
                         inst_ename, port_lower);
            else if (nets && portmap_lookup(nets, port_name,
                                            net_full, sizeof(net_full))
                     && net_full[0] != '\0'
                     && strcspn(portmap_find(nets, port_name), ";")
                        < sizeof(net_full) - 1) {
                unsure = net_full[0] == '~';
                vhpi_to_ename(net_full + unsure, net_name, sizeof(net_name));
            }
            else if (portmap_find(nets, port_name) != NULL
                     && strcspn(portmap_find(nets, port_name), ";")
                        >= sizeof(net_full) - 1) {
                /* A name of nvc's that is too long to keep.  The net of
                 * a switch is known by a name that is short for it
                 * (fit_ename), and nvc finds its signal by the whole one.
                 * A net that a resolver in VHDL has to name cannot be: its
                 * pin is left out.  (Named by how its actual is spelled
                 * instead, or by its name cut short, it would be on one
                 * net with every pin whose long name begins alike.) */
                const char *nn = portmap_find(nets, port_name);
                const size_t nlen = strcspn(nn, ";");
                if (by_type) {
                    name_cut("the name of the net", inst_ename, port_lower,
                             nlen);
                    vhpi_release_handle(port);
                    continue;
                }
                unsure = nn[0] == '~';
                net_whole = fit_ename(nn + unsure, nlen - unsure, net_name,
                                      sizeof(net_name));
            }
            else {
                /* A name that the plugin makes itself and that is too long
                 * to keep: the pin is left out of its net */
                if (strlen(sig_prefix) + 1 + strlen(actual)
                    >= sizeof(net_name)) {
                    path_cut(sig_prefix, actual);
                    vhpi_release_handle(port);
                    continue;
                }
                unnamed = nets != NULL;
                snprintf(net_name, sizeof(net_name), "%s.%s",
                         sig_prefix, actual);
            }

            /* A pin that takes part in its net and is on it by the
             * spelling of its actual: nvc names a net that does not say
             * which part of the signal is meant, or names none.  The
             * pins that are spelled alike may be on different wires, and
             * pins on one wire may be spelled differently */
            if ((unsure || unnamed) && strcmp(mode_str, "in") != 0
                && ++g_spelled <= MAX_SPELLED_SHOWN) {
                if (unsure)
                    resolver_warning("the actual of %s.%s is %s, of which "
                                     "nvc cannot tell the part that is "
                                     "meant: the pin is on net %s with "
                                     "every pin whose actual is spelled "
                                     "the same", inst_ename, port_lower,
                                     actual, net_name);
                else
                    resolver_warning("nvc cannot tell what the actual %s "
                                     "of %s.%s is a part of: the pin is on "
                                     "net %s with every pin of its "
                                     "architecture whose actual is spelled "
                                     "the same", actual, inst_ename,
                                     port_lower, net_name);
            }

            /* External name paths for implicit signals:
             * .top.inst.port.driver and .top.inst.port.other */
            char drv_ename[MAX_NAME], rcv_ename[MAX_NAME];
            snprintf(drv_ename, sizeof(drv_ename), "%s.%s.driver",
                     inst_ename, port_lower);
            snprintf(rcv_ename, sizeof(rcv_ename), "%s.%s.other",
                     inst_ename, port_lower);

            /* Where in its object the net is: nvc says so of the nets
             * that it names by what its kernel joined the port to */
            char span[96];
            unsigned long long sp_obj = 0, sp_off = 0, sp_width = 0;
            const int kernel_named = !is_open && spans
                && portmap_lookup(spans, port_name, span, sizeof(span))
                && sscanf(span, "%llx,%llu,%llu", &sp_obj, &sp_off,
                          &sp_width) == 3;

            /* The ports that the net is reached through, as names: each
             * one whole, or not at all (the list is as long as the pin is
             * deep in the design, times the length of a name).  The unit
             * separator is between them, which no name has */
            char hop_names[MAX_HOPS][MAX_NAME];
            char *hop_v[MAX_HOPS];
            int nhops = 0;
            int ends_at_port = 0;
            const char *hl = kernel_named ? portmap_find(hops, port_name) : NULL;
            while (hl != NULL && *hl != '\0' && *hl != ';') {
                const size_t len = strcspn(hl, "\x1f;");
                if (len == 1 && *hl == '!')
                    ends_at_port = 1;   /* (no name: nvc says where the net ends) */
                else if (len > 0 && nhops < MAX_HOPS) {
                    /* (one that is too long as the net's own name would
                     * be: another pin has the same short name for it) */
                    free(fit_ename(hl, len, hop_names[nhops], MAX_NAME));
                    hop_v[nhops] = hop_names[nhops];
                    nhops++;
                }
                hl += len;
                if (*hl == '\x1f')
                    hl++;
            }

            /* Group by actual signal: all tran ports connecting
             * to the same signal form one resolution group */
            net_info_t *net = net_of_pin(net_name, hop_v, nhops,
                                         kernel_named);
            if (net && net_whole && !net->long_name
                && streqi(net->net_name, net_name)) {
                net->long_name = net_whole;
                net_whole = NULL;
            }
            free(net_whole);
            if (net) {
                if (ends_at_port && streqi(net->net_name, net_name))
                    net->ends_at_port = 1;
                if (kernel_named && !net->has_span
                    && streqi(net->net_name, net_name)) {
                    net->span_obj = sp_obj;
                    net->span_off = sp_off;
                    net->span_width = sp_width;
                    net->has_span = 1;
                }
                read_net_init(net);
                char kind_lower[24];
                safe_copy(kind_lower, entity_name ? entity_name : "",
                          sizeof(kind_lower));
                for (char *c = kind_lower; *c; c++)
                    *c = tolower((unsigned char)*c);
                if (net_add_endpoint(net, drv_ename, rcv_ename, port_etype,
                                     mode_str, kind_lower) == 0)
                    get_type_attrs(inst, port_name,
                                   net->endpoints[net->n_endpoints - 1].type_attrs,
                                   MAX_VAL);
                indent();
                resolver_printf("    port %s -> actual=%s net=%s init=%s",
                             port_name, actual, net->net_name,
                             net->init_value);
                resolver_printf("      drv=%s rcv=%s", drv_ename, rcv_ename);
            }

            vhpi_release_handle(port);
        }
        vhpi_release_handle(piter);
        free(nets);
        free(spans);
        vhpi_release_handle(inst);
    }
    vhpi_release_handle(iter);
}

/*
 * Walk the hierarchy recursively.
 * path_prefix: accumulated ename of this region (e.g. ".test.gen(1)")
 * sig_prefix:  ename of the enclosing architecture (e.g. ".test"): where
 *              an actual of a port map is taken to be declared when nvc
 *              does not name its net (see scan_instances)
 */
static void walk_hierarchy(vhpiHandleT region, const char *path_prefix,
                           const char *sig_prefix)
{
    const char *rname = get_name(region);
    indent();
    resolver_printf("region: %s  path: %s  sig_prefix: %s",
                rname ? rname : "(root)", path_prefix, sig_prefix);

    scan_instances(region, path_prefix, sig_prefix);

    vhpiHandleT riter = vhpi_iterator(vhpiInternalRegions, region);
    if (riter) {
        for (vhpiHandleT sub = vhpi_scan(riter); sub;
             sub = vhpi_scan(riter)) {
            const char *sub_name = get_name(sub);
            char sub_path[MAX_NAME];
            char sub_lower[MAX_NAME];
            safe_copy(sub_lower, sub_name ? sub_name : "?",
                      sizeof(sub_lower));
            for (char *c = sub_lower; *c; c++)
                *c = tolower((unsigned char)*c);
            snprintf(sub_path, sizeof(sub_path), "%s.%s",
                     path_prefix, sub_lower);

            /* Determine sig_prefix for the sub-region: the enclosing
             * architecture.  Generate and block statements are regions
             * of the same architecture, so sig_prefix stays the same
             * (a signal they declare themselves is told apart by the
             * name nvc gives its net, in scan_instances).
             * For component instances (entity architectures), the
             * sig_prefix becomes the instance path. */
            vhpiIntT kind = vhpi_get(vhpiKindP, sub);
            const char *sub_sig_prefix;
            if (kind == vhpiCompInstStmtK || kind == vhpiRootInstK)
                sub_sig_prefix = sub_path;  /* entering a new entity */
            else
                sub_sig_prefix = sig_prefix;  /* generate/block: same scope */

            /* (a name that does not fit: what is below it is still
             * looked at, to say what is left out) */
            const int too_long =
                strlen(path_prefix) + 1 + strlen(sub_lower) >= MAX_NAME;

            g_long_path += too_long;
            g_depth++;
            walk_hierarchy(sub, sub_path, sub_sig_prefix);
            g_depth--;
            g_long_path -= too_long;
            vhpi_release_handle(sub);
        }
        vhpi_release_handle(riter);
    }
}

/* ---------- Analysis ---------- */

/* The primitives that join their two ends A and B: a switch or an alias */
static int is_switch_kind(const char *kind)
{
    static const char *kinds[] = {
        "sv_tran", "sv_tranif0", "sv_tranif1",
        "sv_rtran", "sv_rtranif0", "sv_rtranif1", "sv_alias", NULL
    };
    for (const char **k = kinds; *k; k++)
        if (strcmp(kind, *k) == 0)
            return 1;
    return 0;
}

/* The length of the instance's path in "<instance>.<port>.driver" */
static size_t pin_instance_len(const char *driver_ename)
{
    const char *end = strrchr(driver_ename, '.');
    if (end == NULL || strcmp(end, ".driver") != 0)
        return 0;
    const char *p = end;
    while (p > driver_ename && p[-1] != '.')
        p--;
    return p > driver_ename ? (size_t)(p - 1 - driver_ename) : 0;
}

/*
 * A switch whose two ends are on one net joins that net to itself, which
 * is nothing.  Left on the net, each end would say what the other hears:
 * the two keep each other's last value up after every driver has let go,
 * and the net stays at it.  The two ports of a module that has a switch
 * between them may well be mapped to one signal, so the ends of such a
 * switch are taken off their net here, and a net that had nothing else on
 * it is no net.  (A pin that only reads, a switch's control, stays.)
 */
static void drop_shorted_switches(void)
{
    for (net_info_t **pp = &g_nets; *pp; ) {
        net_info_t *n = *pp;
        int dropped = 0;

        for (int i = 0; i < n->n_endpoints; i++) {
            const endpoint_t *a = &n->endpoints[i];
            const size_t len = pin_instance_len(a->driver_ename);
            if (len == 0 || !is_switch_kind(a->kind) || a->gone
                || strcmp(a->mode, "in") == 0)
                continue;

            for (int j = i + 1; j < n->n_endpoints; j++) {
                const endpoint_t *b = &n->endpoints[j];
                if (strcmp(b->mode, "in") == 0 || b->gone
                    || pin_instance_len(b->driver_ename) != len
                    || strncmp(a->driver_ename, b->driver_ename, len) != 0)
                    continue;

                resolver_printf("resolver: the two ends of %.*s are on one "
                                "net, %s: the switch is left out of it",
                                (int)len, a->driver_ename, n->net_name);
                memmove(&n->endpoints[j], &n->endpoints[j + 1],
                        (n->n_endpoints - j - 1) * sizeof(endpoint_t));
                n->n_endpoints--;
                memmove(&n->endpoints[i], &n->endpoints[i + 1],
                        (n->n_endpoints - i - 1) * sizeof(endpoint_t));
                n->n_endpoints--;
                dropped = 1;
                i--;
                break;
            }
        }

        if (dropped && net_live_ends(n) == 0 && !n->shorted) {
            *pp = n->next;
            net_free(n);
        }
        else
            pp = &n->next;
    }
}

/* An end of a switch, by the instance that the switch is */
typedef struct {
    const char *inst;
    size_t      len;
    net_info_t *net;
    int         idx;
} switch_end_t;

static int switch_end_cmp(const void *a, const void *b)
{
    const switch_end_t *x = a, *y = b;
    if (x->len != y->len)
        return x->len < y->len ? -1 : 1;
    return memcmp(x->inst, y->inst, x->len);
}

static int short_class(int *parent, int k)
{
    while (parent[k] != k) {
        parent[k] = parent[parent[k]];
        k = parent[k];
    }
    return k;
}

/* A pin that is left open is a net of its own, named so (scan_instances) */
static int is_open_net(const net_info_t *n)
{
    const size_t len = strlen(n->net_name);
    return !n->kernel_named && len > 5
        && strcmp(n->net_name + len - 5, ".open") == 0;
}

/*
 * A short (sv_alias) is no switch: the wires on its two ends are one wire.
 * The nets of its two ends are one net from here on -- every pin of both
 * hears what all the others on either say, and what drives one of the
 * wires is on the other in the same cycle, as on one wire.  (As two nets
 * with a process between them, which is all that the short's architecture
 * can be, a value took a cycle to cross, and a driver that was handed over
 * from one side to the other left both at the value in between for that
 * cycle.)
 *
 * The nets stay the wires that they are, each with its signal and its
 * pins: they are handed to the resolver generator as one net
 * (build_net_dict), and to the kernel's solver each as a wire, with the
 * shorts between them (stitch_register_class) -- which may be taken out
 * and put in while the simulation runs.  The short's own two pins are no
 * ends of anything any more: they stay on their wires only for the kernel
 * to follow, from each to the wire's signal (a port of mode out on the way
 * is a member of the wire, as it is on the way from a switch).  A short with
 * an end left open joins nothing.
 *
 * Called when the pins are all on their nets, before the switches are
 * looked at.
 */
static void join_shorts(void)
{
    int n_ends = 0, n_nets = 0;
    for (net_info_t *n = g_nets; n; n = n->next) {
        n_nets++;
        for (int i = 0; i < n->n_endpoints; i++) {
            const endpoint_t *ep = &n->endpoints[i];
            n_ends += !ep->is_signal && strcmp(ep->kind, "sv_alias") == 0
                && strcmp(ep->mode, "in") != 0
                && pin_instance_len(ep->driver_ename) > 0;
        }
    }
    if (n_ends < 2)
        return;

    net_info_t **nets = malloc(n_nets * sizeof(*nets));
    int *parent = malloc(n_nets * sizeof(*parent));
    int *best = malloc(n_nets * sizeof(*best));
    int *size = calloc(n_nets, sizeof(*size));
    switch_end_t *v = malloc(n_ends * sizeof(*v));
    short_t *shorts = malloc((n_ends / 2 + 1) * sizeof(*shorts));
    if (!nets || !parent || !best || !size || !v || !shorts) {
        resolver_error("out of memory: the shorts join nothing");
        free(nets);
        free(parent);
        free(best);
        free(size);
        free(v);
        free(shorts);
        return;
    }

    n_nets = n_ends = 0;
    for (net_info_t *n = g_nets; n; n = n->next) {
        for (int i = 0; i < n->n_endpoints; i++) {
            const endpoint_t *ep = &n->endpoints[i];
            const size_t len = pin_instance_len(ep->driver_ename);
            if (ep->is_signal || len == 0 || strcmp(ep->kind, "sv_alias") != 0
                || strcmp(ep->mode, "in") == 0)
                continue;
            /* (idx: the number of the net here, not that of the end) */
            v[n_ends++] = (switch_end_t){ ep->driver_ename, len, n, n_nets };
        }
        parent[n_nets] = n_nets;
        best[n_nets] = -1;
        nets[n_nets++] = n;
    }
    qsort(v, n_ends, sizeof(*v), switch_end_cmp);

    /* The two ends of each short: their nets are one */
    for (int i = 0; i < n_ends; ) {
        int j = i + 1;
        while (j < n_ends && switch_end_cmp(&v[i], &v[j]) == 0)
            j++;

        if (j - i == 2) {
            net_info_t *a = v[i].net, *b = v[i + 1].net;

            /* (the ends themselves, by their names) */
            for (int e = i; e < j; e++) {
                net_info_t *n = v[e].net;
                for (int x = 0; x < n->n_endpoints; x++) {
                    if (n->endpoints[x].driver_ename == v[e].inst)
                        n->endpoints[x].gone = 1;
                }
            }

            if (is_open_net(a) || is_open_net(b))
                resolver_printf("resolver: the short %.*s has an end left "
                                "open: it joins nothing", (int)v[i].len,
                                v[i].inst);
            else if (a != b) {
                const int ra = short_class(parent, v[i].idx);
                const int rb = short_class(parent, v[i + 1].idx);
                if (ra != rb)
                    parent[rb] = ra;

                short_t *sh = &shorts[g_n_shorts++];
                snprintf(sh->inst, sizeof(sh->inst), "%.*s", (int)v[i].len,
                         v[i].inst);
                sh->a = a;
                sh->b = b;
                resolver_printf("resolver: %.*s is a short: %s and %s are "
                                "one net", (int)v[i].len, v[i].inst,
                                a->net_name, b->net_name);
            }
            else
                resolver_printf("resolver: the two ends of the short %.*s "
                                "are on one net, %s", (int)v[i].len,
                                v[i].inst, a->net_name);
        }
        else if (j - i > 2) {
            /* More than two pins by the name of one short: two shorts
             * whose names differ in capitals only are one name here (the
             * plugin has every name in small letters).  Which pin is of
             * which is not told: they join nothing, which is said */
            resolver_warning("%d pins are by the name of one short, %.*s "
                             "(names that differ in capitals only are one "
                             "name to the resolver): the shorts of that "
                             "name join nothing", j - i, (int)v[i].len,
                             v[i].inst);
            for (int e = i; e < j; e++) {
                net_info_t *n = v[e].net;
                for (int x = 0; x < n->n_endpoints; x++) {
                    if (n->endpoints[x].driver_ename == v[e].inst)
                        n->endpoints[x].gone = 1;
                }
            }
        }
        /* (an instance with one end only is none of ours: its end stays
         * as it is) */

        i = j;
    }
    free(v);

    /* A net of several wires is known by the one of them that nvc names by
     * a signal, the first by its name if there are several */
    for (int k = 0; k < n_nets; k++) {
        const int r = short_class(parent, k);
        const net_info_t *b = best[r] < 0 ? NULL : nets[best[r]];
        size[r]++;
        if (b == NULL || nets[k]->kernel_named > b->kernel_named
            || (nets[k]->kernel_named == b->kernel_named
                && strcmp(nets[k]->net_name, b->net_name) < 0))
            best[r] = k;
    }
    for (int k = 0; k < n_nets; k++) {
        const int r = short_class(parent, k);
        if (size[r] > 1)
            nets[k]->shorted = nets[best[r]];
    }

    /* The wires of each such net in a list, in the order of the nets, from
     * the one that the net is known by; and its shorts */
    for (int k = 0; k < n_nets; k++) {
        net_info_t *w = nets[k], *r = w->shorted;
        if (r == w) {
            if (w->last_wire == NULL)
                w->last_wire = w;
        }
        else if (r != NULL) {
            if (r->last_wire == NULL)
                r->last_wire = r;
            r->last_wire->next_wire = w;
            r->last_wire = w;
        }
    }
    for (int k = g_n_shorts - 1; k >= 0; k--) {
        net_info_t *r = shorts[k].a->shorted;
        shorts[k].next = r->first_short;
        r->first_short = k + 1;
    }

    /* A net that had nothing but ends of shorts on it, and is no wire of a
     * net of several, is no net */
    for (int k = 0; k < n_nets; k++) {
        net_info_t *n = nets[k];
        if (net_live_ends(n) > 0 || n->shorted)
            continue;
        for (net_info_t **pp = &g_nets; *pp; pp = &(*pp)->next) {
            if (*pp == n) {
                *pp = n->next;
                break;
            }
        }
        net_free(n);
    }

    if (g_n_shorts > 0)
        g_shorts = shorts;
    else
        free(shorts);

    free(nets);
    free(parent);
    free(best);
    free(size);
}

/*
 * A switch whose two ends are on two wires that a short joins is a switch
 * with both its ends on one net: nothing, as drop_shorted_switches has it.
 * It is left out of the net that the generator is handed.  Its ends stay
 * on their wires for the kernel's solver, which finds the same while the
 * short is there (stitch_group), and has the switch between two nets again
 * when the short is taken out.
 */
static void drop_switches_across_shorts(void)
{
    if (g_n_shorts == 0)
        return;

    int n_ends = 0;
    for (net_info_t *n = g_nets; n; n = n->next) {
        for (int i = 0; n->shorted && i < n->n_endpoints; i++) {
            const endpoint_t *ep = &n->endpoints[i];
            n_ends += !ep->is_signal && is_switch_kind(ep->kind) && !ep->gone
                && strcmp(ep->mode, "in") != 0
                && pin_instance_len(ep->driver_ename) > 0;
        }
    }
    if (n_ends < 2)
        return;

    switch_end_t *v = malloc(n_ends * sizeof(*v));
    if (!v)
        return;
    n_ends = 0;
    for (net_info_t *n = g_nets; n; n = n->next) {
        for (int i = 0; n->shorted && i < n->n_endpoints; i++) {
            const endpoint_t *ep = &n->endpoints[i];
            const size_t len = pin_instance_len(ep->driver_ename);
            if (ep->is_signal || len == 0 || !is_switch_kind(ep->kind)
                || ep->gone || strcmp(ep->mode, "in") == 0)
                continue;
            v[n_ends++] = (switch_end_t){ ep->driver_ename, len, n, i };
        }
    }
    qsort(v, n_ends, sizeof(*v), switch_end_cmp);

    for (int i = 0; i + 1 < n_ends; i++) {
        if (switch_end_cmp(&v[i], &v[i + 1]) != 0)
            continue;
        if (i + 2 < n_ends && switch_end_cmp(&v[i], &v[i + 2]) == 0) {
            while (i + 1 < n_ends && switch_end_cmp(&v[i], &v[i + 1]) == 0)
                i++;
            continue;
        }
        if (v[i].net != v[i + 1].net
            && short_rep(v[i].net) == short_rep(v[i + 1].net)) {
            resolver_printf("resolver: the two ends of %.*s are on one "
                            "net, %s, by a short: the switch is nothing "
                            "while that is there", (int)v[i].len, v[i].inst,
                            short_rep(v[i].net)->net_name);
            v[i].net->endpoints[v[i].idx].across = 1;
            v[i + 1].net->endpoints[v[i + 1].idx].across = 1;
        }
        i++;
    }
    free(v);
}

static net_info_t *net_joined(net_info_t *n)
{
    while (n->joined != NULL) {
        if (n->joined->joined != NULL)
            n->joined = n->joined->joined;   /* (shorter next time) */
        n = n->joined;
    }
    return n;
}

/*
 * The switches between nets.  Each end of a switch hears its net without
 * what it says itself, and says that on the net of its other end: on a
 * tree of nets nothing comes back to where it came from.
 *
 * Two switches between the same two nets (two in parallel, the two halves
 * of a transmission gate) are no tree: each would pass on what the other
 * brought, and a value would go round between the two nets and stay after
 * its driver let go.  The ends on a net of the switches that go to one and
 * the same other net are a group: what one of them hears leaves out what
 * all of them say.  The kernel's solver makes the groups (stitch_group),
 * and makes them anew when a short joins nets or parts them; it is told,
 * for each end of a switch, the wire that the other end is on.
 *
 * That is exact for any number of switches between two nets, and so for
 * every design whose nets are a tree once each such bundle counts as one
 * link.  A ring through three or more nets is none: what goes round it is
 * not told from what is driven onto it, where the switches are processes.
 * That is said (ring_report: a warning; a note where the kernel's solver
 * passes the values through all the switches itself, and solves the nets
 * of a ring as a whole).
 *
 * Called when the nets are all there and no pin is added any more.
 */
static int g_rings = 0;
static const net_info_t *g_ring_a = NULL, *g_ring_b = NULL;

static void group_switches(void)
{
    int n_ends = 0, id = 0;
    for (net_info_t *n = g_nets; n; n = n->next) {
        n->joined = NULL;
        n->id = id++;
        for (int i = 0; i < n->n_endpoints; i++) {
            endpoint_t *ep = &n->endpoints[i];
            ep->other = NULL;
            ep->other_wire = NULL;
            ep->pair_first = 0;
            n_ends += !ep->is_signal && is_switch_kind(ep->kind) && !ep->gone
                && strcmp(ep->mode, "in") != 0;
        }
    }
    if (n_ends < 2)
        return;

    switch_end_t *v = malloc(n_ends * sizeof(*v));
    if (!v)
        return;
    n_ends = 0;
    for (net_info_t *n = g_nets; n; n = n->next) {
        for (int i = 0; i < n->n_endpoints; i++) {
            const endpoint_t *ep = &n->endpoints[i];
            const size_t len = pin_instance_len(ep->driver_ename);
            if (ep->is_signal || len == 0 || !is_switch_kind(ep->kind)
                || ep->gone || strcmp(ep->mode, "in") == 0)
                continue;
            v[n_ends++] = (switch_end_t){ ep->driver_ename, len, n, i };
        }
    }
    qsort(v, n_ends, sizeof(*v), switch_end_cmp);

    /* The two ends of each switch: the net of the other one */
    for (int i = 0; i + 1 < n_ends; i++) {
        if (switch_end_cmp(&v[i], &v[i + 1]) != 0)
            continue;
        if (i + 2 < n_ends && switch_end_cmp(&v[i], &v[i + 2]) == 0) {
            /* (more than two ends by one name: no switch of ours) */
            while (i + 1 < n_ends && switch_end_cmp(&v[i], &v[i + 1]) == 0)
                i++;
            continue;
        }
        /* (the net of the other end: the one that its wire is part of) */
        v[i].net->endpoints[v[i].idx].other = short_rep(v[i + 1].net);
        v[i].net->endpoints[v[i].idx].other_wire = v[i + 1].net;
        v[i].net->endpoints[v[i].idx].pair_first = 1;
        v[i + 1].net->endpoints[v[i + 1].idx].other = short_rep(v[i].net);
        v[i + 1].net->endpoints[v[i + 1].idx].other_wire = v[i].net;
        i++;
    }
    free(v);

    /* The nets that switches join, any number of switches between two of
     * them as one link: are they a tree? */
    int rings = 0;
    const net_info_t *ring_a = NULL, *ring_b = NULL;
    for (net_info_t *n = g_nets; n; n = n->next) {
        net_info_t *me = short_rep(n);
        for (int i = 0; i < n->n_endpoints; i++) {
            endpoint_t *ep = &n->endpoints[i];
            if (ep->other == NULL || ep->other == me)
                continue;

            /* Each pair of nets once, from the first end of the lower
             * one that is a switch to the other: are the two joined
             * already, some other way round?  (Of a net of several wires,
             * the first end of the first of its wires that has one.) */
            int first = me < ep->other;
            for (int j = 0; first && j < i; j++)
                first = n->endpoints[j].other != ep->other;
            for (net_info_t *w = me; first && me->shorted && w != n;
                 w = w->next_wire) {
                for (int j = 0; first && j < w->n_endpoints; j++)
                    first = w->endpoints[j].other != ep->other;
            }
            if (first) {
                net_info_t *a = net_joined(me), *b = net_joined(ep->other);
                if (a != b)
                    a->joined = b;
                else if (rings++ == 0) {
                    ring_a = me;
                    ring_b = ep->other;
                }
            }
        }
    }

    /* (said when it is known whose the switches are: ring_report) */
    g_rings = rings;
    g_ring_a = ring_a;
    g_ring_b = ring_b;
}

/*
 * What is said of the rings that group_switches found.  Where the kernel's
 * solver passes the values through every switch itself, the nets of a ring
 * are solved as a whole, each time something changes on them: nothing goes
 * round.  A switch that is left to its process passes on what it heard a
 * cycle ago, whatever that was made of.
 */
static void ring_report(int solver_has_all)
{
    if (g_rings == 0)
        return;

    if (solver_has_all)
        resolver_printf("resolver: switches join nets in a ring, %d time(s): "
                        "%s and %s are joined through other nets as well as "
                        "by a switch between them.  The kernel's solver "
                        "solves the nets of a ring as a whole", g_rings,
                        g_ring_a->net_name, g_ring_b->net_name);
    else
        resolver_warning("switches join nets in a ring, %d time(s): %s and "
                         "%s are joined through other nets as well as by a "
                         "switch between them.  What goes round a ring is "
                         "not told from what is driven onto it, and may "
                         "stay on it after its driver let go", g_rings,
                         g_ring_a->net_name, g_ring_b->net_name);
    g_rings = 0;
}

static int span_cmp(const void *a, const void *b)
{
    const net_info_t *x = *(net_info_t *const *)a;
    const net_info_t *y = *(net_info_t *const *)b;
    if (x->span_obj != y->span_obj)
        return x->span_obj < y->span_obj ? -1 : 1;
    if (x->span_off != y->span_off)
        return x->span_off < y->span_off ? -1 : 1;
    if (x->span_width != y->span_width)
        return x->span_width < y->span_width ? -1 : 1;
    return 0;
}

/*
 * Nets are told apart by the part of a signal they are.  Two that share
 * scalars of one signal (a pin on a slice and one on an element of it, a
 * pin on a record and one on a field of it, a vector of one element and
 * that element) are resolved apart, each as if the other were not there,
 * which is not what the design says: nothing here resolves a net by its
 * elements.  It is said, once for each such net, up to a few.  So is the
 * number of pins beyond the first few that are on a net by the spelling
 * of their actual (scan_instances).
 */
static void check_spans(void)
{
    if (g_spelled > MAX_SPELLED_SHOWN)
        resolver_warning("%d more pins are on a net by the spelling of "
                         "their actual", g_spelled - MAX_SPELLED_SHOWN);
    if (g_cut > MAX_SPELLED_SHOWN)
        resolver_warning("%d more names are too long to keep",
                         g_cut - MAX_SPELLED_SHOWN);

    int n = 0;
    for (net_info_t *p = g_nets; p; p = p->next)
        n += p->has_span;
    if (n < 2)
        return;

    net_info_t **v = malloc(n * sizeof(*v));
    if (!v)
        return;
    n = 0;
    for (net_info_t *p = g_nets; p; p = p->next)
        if (p->has_span)
            v[n++] = p;
    qsort(v, n, sizeof(*v), span_cmp);

    int found = 0;
    net_info_t *reach = v[0];   /* the net that ends last, so far */
    for (int i = 1; i < n; i++) {
        net_info_t *c = v[i];
        if (c->span_obj != reach->span_obj) {
            reach = c;
            continue;
        }
        if (c->span_off < reach->span_off + reach->span_width
            && short_rep(c) != short_rep(reach) && ++found <= 8)
            resolver_warning("nets %s and %s share scalars of one signal "
                             "and are resolved apart", reach->net_name,
                             c->net_name);
        if (c->span_off + c->span_width
            > reach->span_off + reach->span_width)
            reach = c;
    }
    if (found > 8)
        resolver_warning("%d more nets share a part of a signal with "
                         "another", found - 8);
    free(v);
}

static void analyze_nets(void)
{
    for (net_info_t *n = g_nets; n; n = n->next) {
        /* A net that was renamed since (net_of_pin) starts as its signal does */
        read_net_init(n);
        if (n->n_endpoints >= 1 || n->shorted) {
            /* Always add the net signal itself as a read-only driver
             * endpoint.  This captures contributions from non-tran
             * entities (e.g., bufif1, continuous assigns) that also
             * drive the same signal.  The signal endpoint is read-only
             * -- it has a driver alias but no receiver ('other).
             *
             * For nets without an external non-tran driver, the signal
             * value will be 'U' (harmless -- gets filtered by resolver).
             */
            endpoint_t *ep = net_new_endpoint(n);
            if (ep != NULL) {
                safe_copy(ep->driver_ename, n->net_name,
                          sizeof(ep->driver_ename));
                ep->receiver_ename[0] = '\0';
                /* Type the signal endpoint by the net's actual declared type
                 * (e.g. logic3d), not a hardcoded std_logic. The generated
                 * resolver assigns between this signal and a tran/alias port's
                 * driver/other (integer-based logic3d), so a std_logic signal
                 * would be a type mismatch (STD_LOGIC vs INTEGER). */
                const char *path = n->long_name ? n->long_name : n->net_name;
                if (*path == '.') path++;
                vhpiHandleT sh = vhpi_handle_by_name(path, NULL);
                if (sh) {
                    char st[MAX_TYPE], et[MAX_TYPE];
                    get_type_info(sh, st, sizeof st, et, sizeof et);
                    safe_copy(ep->type_name,
                              (st[0] && st[0] != '?') ? st : "std_logic",
                              sizeof(ep->type_name));
                    vhpi_release_handle(sh);
                } else {
                    safe_copy(ep->type_name, "std_logic",
                              sizeof(ep->type_name));
                }
                ep->is_signal = 1;
            }
            n->needs_resolution = 1;
        }
    }
}


/* ---------- VHPI bridge for Python ---------- */

/*
 * Python module: _sv2vhdl_vhpi
 *
 * Gives Python code direct VHPI access to explore the design hierarchy.
 * Uses vhpi_handle_by_name() for navigation (NVC accepts both ":" and "."
 * delimiters, so enames work directly).
 *
 * Functions:
 *   get_signals(region_path)   -> list of signal dicts
 *   get_instances(region_path) -> list of instance dicts
 *   get_generics(path)         -> dict of generic name -> value
 *   get_value(signal_path)     -> string value
 *   get_signal_info(path)      -> dict with signal properties
 */

/*
 * Resolve a path to a VHPI handle.
 * Accepts ename format (.foo.bar) or VHPI format (:FOO:BAR).
 * Returns NULL with Python exception set on failure.
 */
static vhpiHandleT resolve_path(const char *path)
{
    if (!path || !*path) {
        PyErr_SetString(PyExc_ValueError, "empty path");
        return NULL;
    }

    /* Skip leading dot for enames — vhpi_handle_by_name handles both */
    const char *p = path;
    if (*p == '.') p++;

    vhpiHandleT h = vhpi_handle_by_name(p, NULL);
    if (!h) {
        PyErr_Format(PyExc_KeyError, "VHPI path not found: %s", path);
        return NULL;
    }
    return h;
}

/*
 * get_signals(region_path) -> list of dicts
 *
 * Each dict: {name, full_name, ename, type, elem_type, size}
 */
static PyObject *py_vhpi_get_signals(PyObject *self, PyObject *args)
{
    (void)self;
    const char *path;
    if (!PyArg_ParseTuple(args, "s", &path))
        return NULL;

    vhpiHandleT region = resolve_path(path);
    if (!region) return NULL;

    PyObject *result = PyList_New(0);
    if (!result) { vhpi_release_handle(region); return NULL; }

    vhpiHandleT iter = vhpi_iterator(vhpiSigDecls, region);
    if (!iter) {
        vhpi_release_handle(region);
        return result;  /* empty list — no signals */
    }

    for (vhpiHandleT sig = vhpi_scan(iter); sig; sig = vhpi_scan(iter)) {
        const char *name = get_name(sig);
        const char *full = get_full_name(sig);
        int size = vhpi_get(vhpiSizeP, sig);
        if (size <= 0) size = 1;

        char sig_type[MAX_TYPE], elem_type[MAX_TYPE], ename[MAX_NAME];
        get_type_info(sig, sig_type, sizeof(sig_type),
                      elem_type, sizeof(elem_type));
        if (full)
            vhpi_to_ename(full, ename, sizeof(ename));
        else
            ename[0] = '\0';

        PyObject *d = PyDict_New();
        if (d) {
            PyDict_SetItemString(d, "name",
                PyUnicode_FromString(name ? name : ""));
            PyDict_SetItemString(d, "full_name",
                PyUnicode_FromString(full ? full : ""));
            PyDict_SetItemString(d, "ename",
                PyUnicode_FromString(ename));
            PyDict_SetItemString(d, "type",
                PyUnicode_FromString(sig_type));
            PyDict_SetItemString(d, "elem_type",
                PyUnicode_FromString(elem_type));
            PyDict_SetItemString(d, "size",
                PyLong_FromLong(size));
            PyList_Append(result, d);
            Py_DECREF(d);
        }
        vhpi_release_handle(sig);
    }
    vhpi_release_handle(iter);
    vhpi_release_handle(region);
    return result;
}

/*
 * get_instances(region_path) -> list of dicts
 *
 * Each dict: {name, full_name, ename, entity}
 */
static PyObject *py_vhpi_get_instances(PyObject *self, PyObject *args)
{
    (void)self;
    const char *path;
    if (!PyArg_ParseTuple(args, "s", &path))
        return NULL;

    vhpiHandleT region = resolve_path(path);
    if (!region) return NULL;

    PyObject *result = PyList_New(0);
    if (!result) { vhpi_release_handle(region); return NULL; }

    vhpiHandleT iter = vhpi_iterator(vhpiCompInstStmts, region);
    if (!iter) {
        vhpi_release_handle(region);
        return result;
    }

    for (vhpiHandleT inst = vhpi_scan(iter); inst; inst = vhpi_scan(iter)) {
        const char *name = get_name(inst);
        const char *full = get_full_name(inst);

        /* Get entity name */
        const char *entity_name = "";
        vhpiHandleT du = vhpi_handle(vhpiDesignUnit, inst);
        if (du) {
            vhpiHandleT entity = vhpi_handle(vhpiPrimaryUnit, du);
            if (entity) {
                const char *en = get_name(entity);
                if (en) entity_name = en;
                vhpi_release_handle(entity);
            }
            vhpi_release_handle(du);
        }

        char ename[MAX_NAME];
        if (full)
            vhpi_to_ename(full, ename, sizeof(ename));
        else
            ename[0] = '\0';

        PyObject *d = PyDict_New();
        if (d) {
            PyDict_SetItemString(d, "name",
                PyUnicode_FromString(name ? name : ""));
            PyDict_SetItemString(d, "full_name",
                PyUnicode_FromString(full ? full : ""));
            PyDict_SetItemString(d, "ename",
                PyUnicode_FromString(ename));
            PyDict_SetItemString(d, "entity",
                PyUnicode_FromString(entity_name));
            PyList_Append(result, d);
            Py_DECREF(d);
        }
        vhpi_release_handle(inst);
    }
    vhpi_release_handle(iter);
    vhpi_release_handle(region);
    return result;
}

/*
 * get_generics(path) -> dict of {name: value}
 *
 * Reads generic constants from an instance or entity.
 * Values returned as Python int, float, or string depending on VHPI type.
 */
static PyObject *py_vhpi_get_generics(PyObject *self, PyObject *args)
{
    (void)self;
    const char *path;
    if (!PyArg_ParseTuple(args, "s", &path))
        return NULL;

    vhpiHandleT obj = resolve_path(path);
    if (!obj) return NULL;

    PyObject *result = PyDict_New();
    if (!result) { vhpi_release_handle(obj); return NULL; }

    vhpiHandleT iter = vhpi_iterator(vhpiGenericDecls, obj);
    if (!iter) {
        vhpi_release_handle(obj);
        return result;  /* empty dict */
    }

    for (vhpiHandleT gen = vhpi_scan(iter); gen; gen = vhpi_scan(iter)) {
        const char *gname = get_name(gen);
        if (!gname) {
            vhpi_release_handle(gen);
            continue;
        }

        vhpiValueT val;

        /* A TIME generic: "<n> fs" (physical values are not integers) */
        vhpiHandleT ty = vhpi_handle(vhpiType, gen);
        if (ty) {
            vhpiHandleT bt = vhpi_handle(vhpiBaseType, ty);
            vhpiHandleT t = bt ? bt : ty;
            const char *tn = (const char *)vhpi_get_str(vhpiNameP, t);
            const int tk = vhpi_get(vhpiKindP, t);
            if (tk == vhpiPhysTypeDeclK && tn && !strcasecmp(tn, "TIME")) {
                memset(&val, 0, sizeof(val));
                val.format = vhpiObjTypeVal;   /* its own format, decoded below */
                int64_t fs = 0;
                int ok = vhpi_get_value(gen, &val) == 0;
                if (ok) {
                    switch (val.format) {
                    case vhpiTimeVal:
                        fs = ((int64_t)val.value.time.high << 32) | (uint32_t)val.value.time.low;
                        break;
                    case vhpiPhysVal:
                        fs = ((int64_t)val.value.phys.high << 32) | (uint32_t)val.value.phys.low;
                        break;
                    case vhpiSmallPhysVal: fs = val.value.smallphys; break;
                    case vhpiLongIntVal: fs = val.value.longintg; break;
                    case vhpiIntVal: fs = val.value.intg; break;
                    default: ok = 0; break;
                    }
                }
                if (ok) {
                    char tb[64];
                    snprintf(tb, sizeof tb, "%lld fs", (long long)fs);
                    PyDict_SetItemString(result, gname, PyUnicode_FromString(tb));
                    if (bt) vhpi_release_handle(bt);
                    vhpi_release_handle(ty);
                    vhpi_release_handle(gen);
                    continue;
                }
            }
            if (bt) vhpi_release_handle(bt);
            vhpi_release_handle(ty);
        }

        /* Try reading as integer first */
        memset(&val, 0, sizeof(val));
        val.format = vhpiIntVal;
        if (vhpi_get_value(gen, &val) == 0) {
            PyDict_SetItemString(result, gname,
                PyLong_FromLong(val.value.intg));
            vhpi_release_handle(gen);
            continue;
        }

        /* Try as real */
        memset(&val, 0, sizeof(val));
        val.format = vhpiRealVal;
        if (vhpi_get_value(gen, &val) == 0) {
            PyDict_SetItemString(result, gname,
                PyFloat_FromDouble(val.value.real));
            vhpi_release_handle(gen);
            continue;
        }

        /* Fall back to string */
        char strbuf[MAX_VAL];
        memset(&val, 0, sizeof(val));
        val.format = vhpiStrVal;
        val.bufSize = sizeof(strbuf);
        val.value.str = (vhpiCharT *)strbuf;
        if (vhpi_get_value(gen, &val) == 0) {
            PyDict_SetItemString(result, gname,
                PyUnicode_FromString(strbuf));
        } else {
            /* Can't read — store None */
            PyDict_SetItemString(result, gname, Py_None);
        }

        vhpi_release_handle(gen);
    }
    vhpi_release_handle(iter);
    vhpi_release_handle(obj);
    return result;
}

/*
 * get_value(signal_path) -> string
 *
 * Reads the current value of a signal as a string.
 * For std_logic: "1", "0", "X", "Z", "U", etc.
 * For vectors: "10XZ" etc.
 */
static PyObject *py_vhpi_get_value(PyObject *self, PyObject *args)
{
    (void)self;
    const char *path;
    if (!PyArg_ParseTuple(args, "s", &path))
        return NULL;

    vhpiHandleT sig = resolve_path(path);
    if (!sig) return NULL;

    char strbuf[MAX_VAL];
    vhpiValueT val;
    memset(&val, 0, sizeof(val));
    val.format = vhpiStrVal;
    val.bufSize = sizeof(strbuf);
    val.value.str = (vhpiCharT *)strbuf;

    if (vhpi_get_value(sig, &val) != 0) {
        vhpi_release_handle(sig);
        PyErr_Format(PyExc_RuntimeError,
                     "vhpi_get_value failed for: %s", path);
        return NULL;
    }

    vhpi_release_handle(sig);
    return PyUnicode_FromString(strbuf);
}

/*
 * get_signal_info(signal_path) -> dict
 *
 * Returns detailed info about a single signal:
 * {name, full_name, ename, type, elem_type, size, value}
 */
static PyObject *py_vhpi_get_signal_info(PyObject *self, PyObject *args)
{
    (void)self;
    const char *path;
    if (!PyArg_ParseTuple(args, "s", &path))
        return NULL;

    vhpiHandleT sig = resolve_path(path);
    if (!sig) return NULL;

    const char *name = get_name(sig);
    const char *full = get_full_name(sig);
    int size = vhpi_get(vhpiSizeP, sig);
    if (size <= 0) size = 1;

    char sig_type[MAX_TYPE], elem_type[MAX_TYPE], ename[MAX_NAME];
    get_type_info(sig, sig_type, sizeof(sig_type),
                  elem_type, sizeof(elem_type));
    if (full)
        vhpi_to_ename(full, ename, sizeof(ename));
    else
        ename[0] = '\0';

    /* Read value */
    char valbuf[MAX_VAL];
    vhpiValueT val;
    memset(&val, 0, sizeof(val));
    val.format = vhpiStrVal;
    val.bufSize = sizeof(valbuf);
    val.value.str = (vhpiCharT *)valbuf;
    int got_val = (vhpi_get_value(sig, &val) == 0);

    PyObject *d = PyDict_New();
    if (d) {
        PyDict_SetItemString(d, "name",
            PyUnicode_FromString(name ? name : ""));
        PyDict_SetItemString(d, "full_name",
            PyUnicode_FromString(full ? full : ""));
        PyDict_SetItemString(d, "ename",
            PyUnicode_FromString(ename));
        PyDict_SetItemString(d, "type",
            PyUnicode_FromString(sig_type));
        PyDict_SetItemString(d, "elem_type",
            PyUnicode_FromString(elem_type));
        PyDict_SetItemString(d, "size",
            PyLong_FromLong(size));
        PyDict_SetItemString(d, "value",
            got_val ? PyUnicode_FromString(valbuf)
                    : PyUnicode_FromString("?"));
    }

    vhpi_release_handle(sig);
    return d;
}

/* Module method table */
static PyMethodDef vhpi_methods[] = {
    {"get_signals",     py_vhpi_get_signals,     METH_VARARGS,
     "get_signals(region_path) -> list of signal dicts in a region"},
    {"get_instances",   py_vhpi_get_instances,   METH_VARARGS,
     "get_instances(region_path) -> list of instance dicts in a region"},
    {"get_generics",    py_vhpi_get_generics,    METH_VARARGS,
     "get_generics(path) -> dict of generic name -> value"},
    {"get_value",       py_vhpi_get_value,       METH_VARARGS,
     "get_value(signal_path) -> string value of a signal"},
    {"get_signal_info", py_vhpi_get_signal_info, METH_VARARGS,
     "get_signal_info(signal_path) -> dict with full signal properties"},
    {NULL, NULL, 0, NULL}
};

static struct PyModuleDef vhpi_module_def = {
    PyModuleDef_HEAD_INIT,
    VHPI_MODULE,                          /* m_name */
    "VHPI bridge for Python — explore "
    "design hierarchy from sv2vhdl",      /* m_doc */
    -1,                                   /* m_size */
    vhpi_methods,                         /* m_methods */
    NULL, NULL, NULL, NULL                /* m_slots, traverse, clear, free */
};

static PyObject *PyInit_sv2vhdl_vhpi(void)
{
    return PyModule_Create(&vhpi_module_def);
}

/* ---------- Python interface ---------- */

static const char *get_plugin_dir(void)
{
    static char dir[MAX_NAME] = {0};
    if (dir[0]) return dir;

    Dl_info info;
    if (dladdr((void *)get_plugin_dir, &info) && info.dli_fname) {
        safe_copy(dir, info.dli_fname, sizeof(dir));
        char *slash = strrchr(dir, '/');
        if (slash) *slash = '\0';
        else safe_copy(dir, ".", sizeof(dir));
    }
    else {
        safe_copy(dir, ".", sizeof(dir));
    }
    return dir;
}

/*
 * Python must not take SIGINT.  The plugin starts Python while nvc loads it,
 * before nvc installs its own handler; Python's handler would turn a SIGINT
 * arriving then into a KeyboardInterrupt inside the resolver, and the run
 * would go on.  Py_InitializeEx(0) installs none, but importing Python's
 * signal module installs one while SIGINT is at its default, so the
 * disposition is also put back after each call into Python.
 */
static struct sigaction g_sigint;

static void sigint_save(void)
{
    sigaction(SIGINT, NULL, &g_sigint);
}

static void sigint_restore(void)
{
    sigaction(SIGINT, &g_sigint, NULL);
}

static int python_init_body(void);

static int python_init(void)
{
    sigint_save();
    const int ok = python_init_body();
    sigint_restore();
    return ok;
}

static int python_init_body(void)
{
    /* Register VHPI bridge module BEFORE Py_Initialize */
    PyImport_AppendInittab(VHPI_MODULE, PyInit_sv2vhdl_vhpi);

    /* Py_InitializeEx(0), not Py_Initialize(): no Python signal handlers */
    Py_InitializeEx(0);
    if (!Py_IsInitialized()) {
        resolver_error("failed to initialize Python");
        return 0;
    }

    const char *plugin_dir = get_plugin_dir();
    PyObject *sys_path = PySys_GetObject("path");
    if (sys_path) {
        PyObject *dir_str = PyUnicode_FromString(plugin_dir);
        if (dir_str) {
            PyList_Insert(sys_path, 0, dir_str);
            Py_DECREF(dir_str);
        }
    }

    resolver_printf("resolver: Python %s initialized, module path: %s",
                Py_GetVersion(), plugin_dir);

    g_py_module = PyImport_ImportModule(RESOLVER_MODULE);
    if (!g_py_module) {
        resolver_error("cannot import %s", RESOLVER_MODULE);
        if (PyErr_Occurred()) {
            PyErr_Print();
            PyErr_Clear();
        }
        return 0;
    }

    g_py_func = PyObject_GetAttrString(g_py_module, RESOLVER_FUNC);
    if (!g_py_func || !PyCallable_Check(g_py_func)) {
        resolver_error("%s.%s not callable", RESOLVER_MODULE, RESOLVER_FUNC);
        Py_XDECREF(g_py_func);
        g_py_func = NULL;
        return 0;
    }

    resolver_printf("resolver: loaded %s.%s", RESOLVER_MODULE, RESOLVER_FUNC);
    return 1;
}

static void python_fini(void)
{
    Py_XDECREF(g_py_func);
    Py_XDECREF(g_py_module);
    g_py_func = NULL;
    g_py_module = NULL;
    if (Py_IsInitialized())
        Py_Finalize();
}

/* The wires of the net that is known by `net`, one after the other: `net`
 * itself, then the others in the order of the list (NULL after the last) */
static const net_info_t *net_next_wire(const net_info_t *net,
                                       const net_info_t *w)
{
    (void)net;
    return w->next_wire;
}

static PyObject *build_net_dict(const net_info_t *net)
{
    PyObject *d = PyDict_New();
    if (!d) return NULL;

    PyDict_SetItemString(d, "net_name",
                         PyUnicode_FromString(net->net_name));

    /* Build lists of driver and receiver external name paths + types.
     * A net of several wires (two that a short joins) is handed over as
     * one net: the pins of every wire, and every wire's signal -- the wire
     * that the net is known by first */
    PyObject *drivers = PyList_New(0);
    PyObject *receivers = PyList_New(0);

    for (const net_info_t *w = net; w != NULL;
         w = net_next_wire(net, w)) {
    for (int i = 0; i < w->n_endpoints; i++) {
        const endpoint_t *ep = &w->endpoints[i];

        /* (a switch across a short of this net is nothing, and a short's
         * own pin is no end) */
        if (ep->across || ep->gone)
            continue;

        PyObject *drv = PyDict_New();
        PyDict_SetItemString(drv, "ename",
                             PyUnicode_FromString(ep->driver_ename));
        PyDict_SetItemString(drv, "type",
                             PyUnicode_FromString(ep->type_name));
        if (ep->is_signal)
            PyDict_SetItemString(drv, "is_signal", Py_True);
        if (ep->mode[0])
            PyDict_SetItemString(drv, "mode",
                                 PyUnicode_FromString(ep->mode));
        if (ep->kind[0])
            PyDict_SetItemString(drv, "kind",
                                 PyUnicode_FromString(ep->kind));
        if (ep->type_attrs[0]) {
            /* {"RESOLUTION": "arena", ...}: the generator's choice by type */
            PyObject *ta = PyDict_New();
            char tmp[MAX_VAL];
            safe_copy(tmp, ep->type_attrs, sizeof(tmp));
            char *save = NULL;
            for (char *line = strtok_r(tmp, "\n", &save); line;
                 line = strtok_r(NULL, "\n", &save)) {
                char *eq = strchr(line, '=');
                if (eq == NULL)
                    continue;
                *eq = '\0';
                /* nearest level first: keep the first value of a name */
                if (PyDict_GetItemString(ta, line) == NULL) {
                    PyObject *v = PyUnicode_FromString(eq + 1);
                    PyDict_SetItemString(ta, line, v);
                    Py_DECREF(v);
                }
            }
            PyDict_SetItemString(drv, "type_attrs", ta);
            Py_DECREF(ta);
        }
        PyList_Append(drivers, drv);
        Py_DECREF(drv);

        PyObject *rcv = PyDict_New();
        PyDict_SetItemString(rcv, "ename",
                             PyUnicode_FromString(ep->receiver_ename));
        PyDict_SetItemString(rcv, "type",
                             PyUnicode_FromString(ep->type_name));
        if (ep->is_signal)
            PyDict_SetItemString(rcv, "is_signal", Py_True);
        PyList_Append(receivers, rcv);
        Py_DECREF(rcv);
    }
    }

    PyDict_SetItemString(d, "drivers", drivers);
    PyDict_SetItemString(d, "receivers", receivers);
    PyDict_SetItemString(d, "init_value",
                         PyUnicode_FromString(net->init_value));
    Py_DECREF(drivers);
    Py_DECREF(receivers);

    return d;
}

/*
 * Call Python resolve_net() with list of nets needing resolution.
 * Returns a PyDict {filename: vhdl_string} (new reference), or NULL.
 * Caller must Py_DECREF the result.
 */
/* #75: register one net with the kernel solver (called only for nets
 * the Python generator marked kernel-eligible — connect, federation,
 * mixed-type and SV2VHDL_KERNEL_EXCLUDE'd nets never reach here). */
static int stitch_register_net(net_info_t *n)
{
    const char *net_path = NULL;
    int nep = 0, live = 0, ok = 0;

    /* Each end's instance and port, from "<instance>.<port>.driver" */
    const int cap = n->n_endpoints > 0 ? n->n_endpoints : 1;
    const vhpiCharT **inst_paths = calloc(cap, sizeof(*inst_paths));
    const vhpiCharT **port_names = calloc(cap, sizeof(*port_names));
    int32_t *others = calloc(cap, sizeof(*others));
    char *names = malloc((size_t)cap * MAX_NAME);
    if (!inst_paths || !port_names || !others || !names)
        goto out;

    for (int i = 0; i < n->n_endpoints; i++) {
        endpoint_t *ep = &n->endpoints[i];
        if (ep->is_signal) {
            net_path = n->long_name ? n->long_name : ep->driver_ename;
            continue;
        }
        /* Receiver-only in-mode ports contribute nothing and their
           'driver implicits may not exist (never referenced): the port
           reads the resolved actual through the normal port-map
           conversion instead */
        if (strcmp(ep->mode, "in") == 0)
            continue;
        /* driver_ename = "<inst_path>.<port>.driver" */
        char *path = names + (size_t)nep * MAX_NAME;
        safe_copy(path, ep->driver_ename, MAX_NAME);
        char *suffix = strrchr(path, '.');
        if (suffix == NULL || strcmp(suffix, ".driver") != 0)
            goto out;
        *suffix = '\0';
        char *pdot = strrchr(path, '.');
        if (pdot == NULL)
            goto out;
        *pdot = '\0';
        inst_paths[nep] = (const vhpiCharT *)path;
        port_names[nep] = (const vhpiCharT *)(pdot + 1);
        /* An end of a switch: the wire that the other end is on.  The ends
         * that are switches to one and the same other net are a group,
         * which the kernel makes of these (group_switches).  A short's own
         * pin is no end: the kernel follows it to the wire's signal, and
         * has the ports on the way for the wire's (NVC_STITCH_FOLLOW) */
        others[nep] = ep->gone ? -2
            : ep->other_wire ? ep->other_wire->id : -1;
        live += !ep->gone;
        nep++;
    }

    if (live == 0 && !n->shorted) {
        /* Every capable endpoint was a receiver (mode in): the signal's
           native drivers already feed them through the port maps —
           nothing to solve, trivially handled */
        ok = net_path != NULL;
        goto out;
    }
    /* (a wire of a net of several is registered whatever is on it: the
       shorts join it to the others) */

    /* (an nvc before the groups takes a net of up to 64 ends) */
    typedef int (*net2_fn_t)(int, const vhpiCharT **, const vhpiCharT **,
                             const int32_t *, const vhpiCharT *, int32_t);
    static net2_fn_t net2_fn = NULL;
    static int looked2 = 0;
    if (!looked2) {
        looked2 = 1;
        net2_fn = (net2_fn_t)dlsym(RTLD_DEFAULT, "nvc_vhpi_stitch_net2");
    }
    ok = net2_fn
        ? net2_fn(nep, inst_paths, port_names, others,
                  (const vhpiCharT *)net_path, n->id)
        : nvc_vhpi_stitch_net(nep, inst_paths, port_names,
                              (const vhpiCharT *)net_path);
    if (!ok)
        goto out;

    /* The kernel knows the net by its signal.  From inside a module the
     * net is the module's port: its strength is asked for (%v) by that
     * name, so the kernel is told the names the net is reached through
     * (an nvc without the extension answers such a query by the value) */
    typedef int (*alias_fn_t)(const vhpiCharT *, const vhpiCharT *);
    static alias_fn_t alias_fn = NULL;
    static int looked = 0;
    if (!looked) {
        looked = 1;
        alias_fn = (alias_fn_t)dlsym(RTLD_DEFAULT, "nvc_vhpi_stitch_net_alias");
    }
    for (int i = 0; alias_fn && net_path && i < n->n_aliases; i++)
        (void)alias_fn((const vhpiCharT *)net_path,
                       (const vhpiCharT *)n->aliases[i]);

 out:
    free(inst_paths);
    free(port_names);
    free(others);
    free(names);
    return ok;
}

/*
 * A net as the generator has it, to the kernel's solver: each of its wires
 * -- one, or those that shorts join -- and the shorts between them.  A
 * short is told as what it is, so that it can be taken out and put in
 * again while the simulation runs (nvc_vhpi_stitch_short;
 * sv_strength_pkg.sv_net_short from VHDL).
 */
/*
 * The switches of the library are told to the kernel's net solver, which
 * passes values through them itself: what is on one side of a switch is on
 * the other in the same cycle, through any number of switches, as IEEE
 * 1800 has it (28.8: no delay).  Left to its process a switch takes a
 * delta cycle, and the nets behind it are meanwhile at values that they
 * do not keep.
 *
 * Each switch whose two ends were paired (group_switches), when the nets
 * are registered.  A switch that the kernel does not take -- an end of it
 * is on a net that the kernel does not have, or it is none of the kinds of
 * the library -- stays its process's.  (An sv_alias is no switch: a short,
 * which is the kernel's already.)  SV2VHDL_PROC_SWITCHES in the
 * environment leaves all of them to their processes.
 *
 * 1 if the kernel has every switch, 0 if any is left to its process.
 */
static int stitch_register_switches(void)
{
    static const struct { const char *name; int kind; } kinds[] = {
        { "sv_tran", 1 }, { "sv_rtran", 2 }, { "sv_tranif0", 3 },
        { "sv_tranif1", 4 }, { "sv_rtranif0", 5 }, { "sv_rtranif1", 6 },
    };

    typedef int (*switch_fn_t)(const vhpiCharT *, int32_t);
    switch_fn_t fn = (switch_fn_t)dlsym(RTLD_DEFAULT, "nvc_vhpi_stitch_switch");
    if (fn == NULL || getenv("SV2VHDL_PROC_SWITCHES") != NULL)
        return 0;   /* (an nvc before this, or asked not to) */

    int took = 0, left = 0;
    for (net_info_t *n = g_nets; n; n = n->next) {
        for (int i = 0; i < n->n_endpoints; i++) {
            const endpoint_t *ep = &n->endpoints[i];
            if (ep->is_signal || !ep->pair_first || ep->gone)
                continue;

            int kind = 0;
            for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
                if (strcmp(ep->kind, kinds[k].name) == 0)
                    kind = kinds[k].kind;
            }
            if (kind == 0)
                continue;

            /* driver_ename = "<inst_path>.<port>.driver" */
            char path[MAX_NAME];
            safe_copy(path, ep->driver_ename, MAX_NAME);
            char *suffix = strrchr(path, '.');
            if (suffix == NULL || strcmp(suffix, ".driver") != 0)
                continue;
            *suffix = '\0';
            char *pdot = strrchr(path, '.');
            if (pdot == NULL)
                continue;
            *pdot = '\0';

            if (fn((const vhpiCharT *)path, kind))
                took++;
            else
                left++;
        }
    }

    if (took + left > 0)
        resolver_printf("resolver: kernel solver passes values through %d "
                        "switch(es), %d left to their processes", took, left);
    return left == 0;
}

static int stitch_register_class(net_info_t *n)
{
    n->offered = 1;

    if (n->shorted != n) {
        /* (a net of one wire) */
        if (!stitch_register_net(n))
            return 0;
        n->needs_resolution = 0;
        return 1;
    }

    /* A wire that the kernel does not take (a signal that it has no
     * values of) is said, whichever of the net's wires it is: the shorts
     * to it join nothing */
    int taken = 0, not_taken = 0;
    for (net_info_t *w = n; w; w = w->next_wire) {
        if (stitch_register_net(w)) {
            w->needs_resolution = 0;
            taken++;
        }
        else {
            not_taken++;
            if (w == n)
                resolver_warning("the kernel's net solver does not take %s: "
                                 "the shorts onto it join nothing",
                                 w->net_name);
            else
                resolver_warning("the kernel's net solver does not take %s, a "
                                 "wire of the net of %s: the shorts onto it "
                                 "join nothing", w->net_name, n->net_name);
        }
    }

    typedef int (*short_fn_t)(const vhpiCharT *, const vhpiCharT *, int);
    static short_fn_t short_fn = NULL;
    static int looked = 0;
    if (!looked) {
        looked = 1;
        short_fn = (short_fn_t)dlsym(RTLD_DEFAULT, "nvc_vhpi_stitch_short");
    }

    for (int i = n->first_short; i > 0; i = g_shorts[i - 1].next) {
        const short_t *sh = &g_shorts[i - 1];
        if (sh->a->needs_resolution || sh->b->needs_resolution)
            continue;   /* (said above) */

        const char *pa = sh->a->long_name ? sh->a->long_name : sh->a->net_name;
        const char *pb = sh->b->long_name ? sh->b->long_name : sh->b->net_name;
        if (!short_fn || short_fn((const vhpiCharT *)pa,
                                  (const vhpiCharT *)pb, 1) != 1) {
            not_taken++;
            resolver_warning("the kernel's net solver does not join %s and "
                             "%s: the short %s joins nothing",
                             sh->a->net_name, sh->b->net_name, sh->inst);
        }
    }

    return not_taken == 0 ? 1 : taken == 0 ? 0 : -1;
}

static PyObject *call_python_resolver(void)
{
    if (!g_python_ok || !g_py_func) {
        resolver_printf("resolver: Python not available, skipping resolver calls");
        return NULL;
    }

    /* Build list of nets needing resolution */
    PyObject *net_list = PyList_New(0);
    if (!net_list) {
        resolver_error("cannot create Python list");
        return NULL;
    }

    for (net_info_t *n = g_nets; n; n = n->next) {
        if (!n->needs_resolution) continue;
        /* (a wire of a net of several goes with the wire that the net is
         * known by: one net, handed over once) */
        if (n->shorted && n->shorted != n) continue;
        PyObject *nd = build_net_dict(n);
        if (nd) {
            PyList_Append(net_list, nd);
            Py_DECREF(nd);
        }
    }

    Py_ssize_t list_len = PyList_Size(net_list);
    if (list_len == 0) {
        Py_DECREF(net_list);
        resolver_printf("resolver: no nets need resolution");
        return NULL;
    }

    resolver_printf("resolver: calling %s.%s with %zd net(s), design=%s",
                RESOLVER_MODULE, RESOLVER_FUNC, list_len, g_design_name);

    /* Call: resolve_net(net_list, design_name) */
    PyObject *py_design = PyUnicode_FromString(g_design_name);
    PyObject *args = PyTuple_Pack(2, net_list, py_design);
    sigint_save();
    PyObject *result = PyObject_CallObject(g_py_func, args);
    sigint_restore();
    Py_DECREF(args);
    Py_DECREF(py_design);
    Py_DECREF(net_list);

    if (!result) {
        resolver_error("Python exception in %s", RESOLVER_FUNC);
        if (PyErr_Occurred()) {
            PyErr_Print();
            PyErr_Clear();
        }
        return NULL;
    }

    if (result == Py_None) {
        Py_DECREF(result);
        resolver_printf("resolver: Python returned None (no resolver generated)");
        return NULL;
    }

    if (!PyDict_Check(result)) {
        resolver_printf("resolver: WARNING - expected dict from Python, got %s",
                     Py_TYPE(result)->tp_name);
        Py_DECREF(result);
        return NULL;
    }

    return result;  /* caller must Py_DECREF */
}

/* ---------- Report ---------- */

static void print_report(void)
{
    int nets_needing = 0;
    int total_nets = 0;

    resolver_printf("");
    resolver_printf("=== SV2VHDL Resolution Network Analysis ===");
    resolver_printf("");

    for (net_info_t *n = g_nets; n; n = n->next) {
        /* (a wire of a net of several: with the wire that the net is
         * known by) */
        if (n->shorted && n->shorted != n) continue;
        total_nets++;
        if (!n->needs_resolution) continue;
        nets_needing++;

        int n_ends = 0;
        for (const net_info_t *w = n; w; w = net_next_wire(n, w))
            n_ends += net_live_ends(w);
        resolver_printf("--- Net: %s  (%d endpoints) ---",
                     n->net_name, n_ends);
        for (const net_info_t *w = net_next_wire(n, n); w;
             w = net_next_wire(n, w))
            resolver_printf("  and: %s  (one net with it, by a short)",
                            w->net_name);

        int k = 0;
        for (const net_info_t *w = n; w; w = net_next_wire(n, w)) {
            if (w->long_name)
                resolver_printf("  short for a name of %zu characters, which "
                                "ends ...%s", strlen(w->long_name),
                                w->long_name + strlen(w->long_name) - 48);
            for (int i = 0; i < w->n_aliases; i++)
                resolver_printf("  through: %s", w->aliases[i]);
            if (w->ends_at_port)
                resolver_printf("  ends at a port of its module: what the "
                                "port is mapped to is another net");
            for (int i = 0; i < w->n_endpoints; i++) {
                if (w->endpoints[i].gone)
                    continue;   /* (a short's own pin) */
                k++;
                resolver_printf("  [%d] driver:   %s  type: %s%s",
                             k - 1, w->endpoints[i].driver_ename,
                             w->endpoints[i].type_name,
                             w->endpoints[i].across
                             ? "  (a switch across a short of this net)" : "");
                resolver_printf("      receiver: %s",
                             w->endpoints[i].receiver_ename);
            }
        }
        resolver_printf("");
    }

    resolver_printf("=== Summary ===");
    resolver_printf("Total instances scanned: %d", g_total_instances);
    resolver_printf("Total nets discovered: %d", total_nets);
    resolver_printf("Nets requiring resolution: %d", nets_needing);
    resolver_printf("");
}

/* ---------- Cleanup ---------- */

static void cleanup(void)
{
    net_info_t *n = g_nets;
    while (n) {
        net_info_t *nn = n->next;
        net_free(n);
        n = nn;
    }
    g_nets = NULL;
    free(g_shorts);
    g_shorts = NULL;
    g_n_shorts = 0;
    g_total_instances = 0;
    g_spelled = 0;
    g_cut = 0;
    g_long_path = 0;
}

/* ---------- VHPI callbacks ---------- */

static void start_of_sim(const vhpiCbDataT *cb_data)
{
    (void)cb_data;

    resolver_printf("");
    resolver_printf("=== SV2VHDL Resolver Plugin ===");
    resolver_printf("");

    vhpiHandleT root = vhpi_handle(vhpiRootInst, NULL);
    if (!root) {
        resolver_error("cannot get root instance");
        return;
    }

    /* Get design name for wrapper entity generation */
    const char *root_name = get_name(root);
    if (root_name)
        safe_copy(g_design_name, root_name, sizeof(g_design_name));
    /* Lowercase it */
    for (char *c = g_design_name; *c; c++)
        *c = tolower((unsigned char)*c);

    const char *root_full = get_full_name(root);
    resolver_printf("Root: %s (design: %s)", root_full ? root_full : "(unnamed)",
                g_design_name);
    resolver_printf("");

    /* Phase 1: Discover resolution networks */
    resolver_printf("--- Hierarchy Trace ---");
    g_depth = 0;
    char root_ename[MAX_NAME];
    snprintf(root_ename, sizeof(root_ename), ".%s", g_design_name);
    walk_hierarchy(root, root_ename, root_ename);

    resolver_printf("");
    resolver_printf("--- Analysis ---");
    join_shorts();
    drop_shorted_switches();
    drop_switches_across_shorts();
    check_spans();
    analyze_nets();
    group_switches();

    /* Report */
    print_report();

    /* Phase 2: Mark all nets as needing resolution.
     * Even single-driver nets go through the resolver generator so that
     * back-annotation and federated simulation can intercept any net. */
    int nets_needing = 0;
    for (net_info_t *n = g_nets; n; n = n->next) {
        n->needs_resolution = 1;
        nets_needing++;
    }

    if (nets_needing == 0) {
        resolver_printf("resolver: no nets discovered, nothing to generate");
        cleanup();
        vhpi_release_handle(root);
        return;
    }

    /* Phase 3: Call Python to generate per-net VHDL files */
    PyObject *file_dict = call_python_resolver();
    if (!file_dict) {
        resolver_error("no VHDL generated");
        for (net_info_t *n = g_nets; n; n = n->next) {
            if (n->needs_resolution) {
                resolver_printf("resolver: UNRESOLVED net %s (%d endpoints)",
                             n->net_name, n->n_endpoints);
            }
        }
        cleanup();
        vhpi_release_handle(root);
        return;
    }

    /* #75: register the generator's kernel-eligible nets with the
     * kernel solver.  Nets the generator kept for itself (connect,
     * federation, mixed-type, excluded) are untouched. */
    {
        PyObject *py_kn = PyDict_GetItemString(file_dict, "__kernel_nets__");
        if (py_kn != NULL) {
            const char *kn = PyUnicode_AsUTF8(py_kn);
            int stitched = 0, declined = 0;
            char name[MAX_NAME];
            while (kn != NULL && *kn != '\0') {
                const char *nl = strchr(kn, '\n');
                const size_t len = nl ? (size_t)(nl - kn) : strlen(kn);
                snprintf(name, sizeof(name), "%.*s", (int)len, kn);
                for (net_info_t *n = g_nets; n; n = n->next) {
                    if (strcmp(n->net_name, name) != 0)
                        continue;
                    /* (1: all of it; 0: none of it; else a net of
                     * several wires of which the kernel has some, which
                     * was said wire by wire) */
                    const int took = stitch_register_class(n);
                    if (took == 1)
                        stitched++;
                    else {
                        declined++;
                        if (took == 0)
                            resolver_printf("resolver: kernel declined %s "
                                            "(UNRESOLVED)", n->net_name);
                    }
                    break;
                }
                kn = nl ? nl + 1 : NULL;
            }
            resolver_printf("resolver: kernel solver took %d net(s), "
                            "%d declined", stitched, declined);
            PyDict_DelItemString(file_dict, "__kernel_nets__");

            /* (the switches between the nets that it took) */
            ring_report(stitch_register_switches());
        }
        else
            ring_report(0);

        /* A short between wires of logic is the kernel's solver's:
         * generated VHDL has nothing that makes two signals one wire.  (A
         * net that is resolved by its type has nothing on its signals: its
         * generated resolver joins the ends of all its wires.) */
        for (net_info_t *n = g_nets; n; n = n->next) {
            if (n->shorted == n && !n->offered && !net_by_type(n))
                resolver_warning("the wires of net %s, which a short joins, "
                                 "are one net in the kernel's net solver "
                                 "only, and it does not have this net: "
                                 "they are not joined", n->net_name);
        }
    }

    Py_ssize_t n_files = PyDict_Size(file_dict);
    resolver_printf("resolver: received %zd VHDL file(s)", n_files);

    /* Phase 4: Write files and optionally compile (per-file caching) */
    const char *resolver_dir = getenv("NVC_RESOLVER_DIR");
    if (!resolver_dir) resolver_dir = CACHE_DIR;
    mkdir(resolver_dir, 0755);
    const char *rcmode = getenv("NVC_RCMODE");
    const int skip_compile = (rcmode && strcmp(rcmode, "none") == 0);
    const char *work_dir = getenv("NVC_WORK");
    if (!work_dir) work_dir = "work";

    int written = 0, cached = 0, compiled = 0, errors = 0;

    PyObject *py_fname, *py_vhdl;
    Py_ssize_t pos = 0;
    while (PyDict_Next(file_dict, &pos, &py_fname, &py_vhdl)) {
        const char *fname = PyUnicode_AsUTF8(py_fname);
        const char *vhdl = PyUnicode_AsUTF8(py_vhdl);
        if (!fname || !vhdl) continue;

        char cache_path[MAX_NAME];
        snprintf(cache_path, sizeof(cache_path), "%s/%s",
                 resolver_dir, fname);

        /* Per-file cache: compare first line (net hash comment) */
        {
            FILE *existing = fopen(cache_path, "r");
            if (existing) {
                char old_line[256], new_line[256];
                if (fgets(old_line, sizeof(old_line), existing)) {
                    /* Extract first line from new VHDL */
                    const char *nl = strchr(vhdl, '\n');
                    size_t len = nl ? (size_t)(nl - vhdl) : strlen(vhdl);
                    if (len >= sizeof(new_line)) len = sizeof(new_line) - 1;
                    memcpy(new_line, vhdl, len);
                    new_line[len] = '\0';

                    /* Strip newlines for comparison */
                    size_t olen = strlen(old_line);
                    if (olen > 0 && old_line[olen-1] == '\n')
                        old_line[olen-1] = '\0';

                    if (strcmp(old_line, new_line) == 0) {
                        fclose(existing);
                        cached++;
                        continue;  /* file unchanged */
                    }
                }
                fclose(existing);
            }
        }

        /* Write the file */
        FILE *f = fopen(cache_path, "w");
        if (!f) {
            resolver_error("cannot write %s: %s", cache_path, strerror(errno));
            errors++;
            continue;
        }
        fputs(vhdl, f);
        fclose(f);
        written++;

        /* Compile if not in rcmode=none */
        if (!skip_compile) {
            char cmd[MAX_NAME * 2];
            snprintf(cmd, sizeof(cmd),
                     "nvc --std=2040 --work=%s -a %s 2>&1",
                     work_dir, cache_path);

            FILE *proc = popen(cmd, "r");
            if (!proc) {
                resolver_error("cannot spawn nvc for %s", fname);
                errors++;
                continue;
            }

            char line[512];
            while (fgets(line, sizeof(line), proc)) {
                size_t len = strlen(line);
                if (len > 0 && line[len-1] == '\n') line[len-1] = '\0';
                resolver_printf("  nvc: %s", line);
            }

            int status = pclose(proc);
            if (status != 0) {
                resolver_error("compilation failed for %s", fname);
                errors++;
            } else {
                compiled++;
            }
        }
    }

    resolver_printf("");
    if (skip_compile) {
        resolver_printf("resolver: --rcmode=none: wrote %d file(s), "
                     "%d cached, %d error(s)", written, cached, errors);
        resolver_printf("resolver: output directory: %s", resolver_dir);
        resolver_printf("resolver: to compile and run manually:");
        resolver_printf("  nvc --std=2040 -a %s/%s_rn_*.vhd %s/%s_wrapper.vhd",
                     resolver_dir, g_design_name, resolver_dir, g_design_name);
        resolver_printf("  nvc --std=2040 -e resolved_%s", g_design_name);
        resolver_printf("  nvc --std=2040 -r resolved_%s", g_design_name);
    } else {
        resolver_printf("resolver: wrote %d, cached %d, compiled %d, errors %d",
                     written, cached, compiled, errors);
        if (errors == 0) {
            resolver_printf("resolver: for standalone simulation:");
            resolver_printf("  nvc --std=2040 --work=%s -e resolved_%s",
                         work_dir, g_design_name);
            resolver_printf("  nvc --std=2040 --work=%s -r resolved_%s",
                         work_dir, g_design_name);
        }
    }

    Py_DECREF(file_dict);
    cleanup();
    vhpi_release_handle(root);

    /* Phase 4: Check for compiled state machine acceleration.
     * Look for sm_<design>.so in ACCEL_DIR or current directory.
     * If found, load it and wire signals through the state machine
     * instead of the JIT-compiled processes. */
    {
        char so_path[MAX_NAME];
        snprintf(so_path, sizeof(so_path), "sm_%s.so", g_design_name);

        void *dl = dlopen(so_path, RTLD_NOW);
        if (!dl) {
            /* Try in ACCEL_DIR */
            snprintf(so_path, sizeof(so_path), "%s/sm_%s.so",
                     ACCEL_DIR, g_design_name);
            dl = dlopen(so_path, RTLD_NOW);
        }

        if (dl) {
            sm_eval_fn eval = dlsym(dl, "sm_eval_mapped");
            sm_init_fn init = dlsym(dl, "sm_init_mapped");
            sm_reset_fn reset = dlsym(dl, "sm_reset_mapped");
            int *n_regs = dlsym(dl, "sm_n_regs");
            const char **reg_names = dlsym(dl, "sm_reg_names");

            if (eval && init && n_regs && reg_names) {
                resolver_printf("accel: loaded %s (%d registers)", so_path, *n_regs);
                for (int i = 0; i < *n_regs; i++)
                    resolver_printf("  reg[%d]: %s", i, reg_names[i]);

                /* Map NVC signal storage to state machine registers */
                rt_model_t *mdl = get_model_or_null();
                if (mdl) {
                    rt_scope_t *rscope = root_scope(mdl);
                    uint8_t **ptrs = calloc(*n_regs, sizeof(uint8_t *));
                    int *widths = calloc(*n_regs, sizeof(int));
                    int mapped = 0;

                    /* Walk child scopes to find matching signals */
                    for (int ci = 0; ; ci++) {
                        rt_scope_t *cs = child_scope_at(rscope, ci);
                        if (!cs) break;
                        for (int si = 0; si < cs->signals.count; si++) {
                            rt_signal_t *sig = cs->signals.items[si];
                            const char *sn = istr(tree_ident(sig->where));
                            for (int r = 0; r < *n_regs; r++) {
                                if (ptrs[r]) continue;
                                const char *rn = reg_names[r] + 1;
                                if (sn && strstr(sn, rn)) {
                                    ptrs[r] = (uint8_t *)sig->shared.data;
                                    widths[r] = sig->nexus.width;
                                    mapped++;
                                    resolver_printf("accel:   %s -> %s (%d bits)",
                                                 reg_names[r], sn, widths[r]);
                                }
                            }
                        }
                    }

                    if (mapped == *n_regs) {
                        init(ptrs, widths, *n_regs);
                        resolver_printf("accel: %d/%d mapped — active",
                                     mapped, *n_regs);
                    }
                    else {
                        resolver_printf("accel: %d/%d mapped — JIT fallback",
                                     mapped, *n_regs);
                    }
                    free(ptrs);
                    free(widths);
                }
            }
            else {
                resolver_printf("accel: %s missing required symbols", so_path);
                dlclose(dl);
            }
        }
    }
}

static void resolver_startup(void)
{
    g_quiet = (getenv("SV2VHDL_QUIET") != NULL);
    resolver_printf("resolver: plugin loaded");
    g_python_ok = python_init();

    vhpiCbDataT cb = {
        .reason = vhpiCbStartOfSimulation,
        .cb_rtn = start_of_sim,
    };
    vhpi_register_cb(&cb, vhpiReturnCb);
}

static void end_of_sim(const vhpiCbDataT *cb_data)
{
    (void)cb_data;
    python_fini();
    resolver_printf("resolver: Python finalized");
}

static void resolver_register_cleanup(void)
{
    vhpiCbDataT cb = {
        .reason = vhpiCbEndOfSimulation,
        .cb_rtn = end_of_sim,
    };
    vhpi_register_cb(&cb, vhpiReturnCb);
}

/* ---------- $test$plusargs ----------
 *
 * VHPIDIRECT target of sv_math_pkg.sv_test_plusargs(prefix : string).  NVC
 * passes an unconstrained string as (data, length).  The simulator's plusargs
 * reach VHPI as the tool's argv ("+name" strings); like Verilog, a plusarg
 * matches when its text after the '+' starts with prefix.
 */
int32_t sv_test_plusargs(const char *prefix, int64_t len)
{
    vhpiHandleT tool = vhpi_handle(vhpiTool, NULL);
    if (tool == NULL)
        return 0;
    vhpiHandleT it = vhpi_iterator(vhpiArgvs, tool);
    if (it == NULL)
        return 0;
    int32_t found = 0;
    vhpiHandleT a;
    while ((a = vhpi_scan(it)) != NULL) {
        const char *v = (const char *)vhpi_get_str(vhpiStrValP, a);
        if (!found && v != NULL && v[0] == '+'
            && (int64_t)strlen(v + 1) >= len && strncmp(v + 1, prefix, len) == 0)
            found = 1;
        vhpi_release_handle(a);
    }
    return found;
}

/* ---------- $value$plusargs ----------
 *
 * VHPIDIRECT targets of sv_math_pkg.{sv_value_plusargs, sv_plusarg_real,
 * sv_plusarg_bits}.  fmt is "<prefix>%<code>"; the first +plusarg starting
 * with <prefix> supplies the text.  Validation and conversion follow Icarus
 * (vpi/sys_plusargs.c + vvp string put_value): an invalid number becomes all
 * x with a warning, '-' only as the first character negates (two's
 * complement), x/z digits set x/z bits, '_' is ignored, %s packs characters
 * right-aligned 8 bits each.
 */

/* Split fmt into prefix length + lower-case code; 0 when fmt has no code. */
static int plusarg_fmt(const char *fmt, int64_t flen, int64_t *plen)
{
    for (int64_t i = 0; i < flen; i++) {
        if (fmt[i] == '%') {
            if (i + 1 >= flen)
                return 0;
            *plen = i;
            return tolower((unsigned char)fmt[i + 1]);
        }
    }
    return 0;
}

/* Text after "+<prefix>" of the first matching plusarg, or NULL. */
static const char *plusarg_find(const char *prefix, int64_t plen)
{
    vhpiHandleT tool = vhpi_handle(vhpiTool, NULL);
    if (tool == NULL)
        return NULL;
    vhpiHandleT it = vhpi_iterator(vhpiArgvs, tool);
    if (it == NULL)
        return NULL;
    const char *hit = NULL;
    vhpiHandleT a;
    while ((a = vhpi_scan(it)) != NULL) {
        const char *v = (const char *)vhpi_get_str(vhpiStrValP, a);
        if (hit == NULL && v != NULL && v[0] == '+'
            && (int64_t)strlen(v + 1) >= plen
            && strncmp(v + 1, prefix, plen) == 0)
            hit = v + 1 + plen;
        vhpi_release_handle(a);
    }
    return hit;
}

static void plusarg_warn(const char *what, const char *text)
{
    fprintf(stderr, "WARNING: %s passed to $value$plusargs:\n"
            "         \"%s\".\n", what, text);
}

int32_t sv_value_plusargs(const char *fmt, int64_t flen)
{
    int64_t plen;
    if (!plusarg_fmt(fmt, flen, &plen))
        return 0;
    return plusarg_find(fmt, plen) != NULL;
}

/* Is every character of sp in set? */
static int all_in(const char *sp, const char *set)
{
    return strspn(sp, set) == strlen(sp);
}

/* Two's-complement negate a bit string (MSB first, '0'/'1' only). */
static void bits_negate(char *b, int64_t w)
{
    for (int64_t i = 0; i < w; i++)
        b[i] = (b[i] == '1') ? '0' : '1';
    for (int64_t i = w - 1; i >= 0; i--) {          /* +1 */
        if (b[i] == '0') {
            b[i] = '1';
            break;
        }
        b[i] = '0';
    }
}

/* Radix 2/8/16 digits (with x/z) into b[0..w), right-aligned. */
static void bits_from_radix(char *b, int64_t w, const char *sp, int shift)
{
    int neg = 0, xz = 0;
    if (*sp == '-') {
        neg = 1;
        sp++;
    }
    int64_t pos = w - 1;                             /* next bit from the LSB */
    for (int64_t i = (int64_t)strlen(sp) - 1; i >= 0 && pos >= 0; i--) {
        char c = sp[i];
        if (c == '_')
            continue;
        char fill = 0;
        int val = 0;
        if (c == 'x' || c == 'X')
            fill = 'x';
        else if (c == 'z' || c == 'Z')
            fill = 'z';
        else if (isdigit((unsigned char)c))
            val = c - '0';
        else
            val = tolower((unsigned char)c) - 'a' + 10;
        if (fill)
            xz = 1;
        for (int k = 0; k < shift && pos >= 0; k++, pos--)
            b[pos] = fill ? fill : (((val >> k) & 1) ? '1' : '0');
    }
    if (neg && !xz)
        bits_negate(b, w);
}

/* Decimal digits into b[0..w) (two's complement), via b = b*10 + d. */
static void bits_from_decimal(char *b, int64_t w, const char *sp)
{
    int neg = 0;
    if (*sp == '-') {
        neg = 1;
        sp++;
    }
    for (; *sp; sp++) {
        if (*sp == '_')
            continue;
        int carry = *sp - '0';
        for (int64_t i = w - 1; i >= 0; i--) {
            int v = (b[i] == '1') * 10 + carry;
            b[i] = (v & 1) ? '1' : '0';
            carry = v >> 1;
        }
    }
    if (neg)
        bits_negate(b, w);
}

static double plusarg_strtod(const char *sp)
{
    char *end;
    double d = strtod(sp, &end);
    /* tgt-vhdl writes a Verilog infinity constant (1.0/0.0) as real'high,
     * since VHDL has no infinity literal. Use the same representation so
     * "+x=Inf" compares equal to it inside the translated design. */
    if (isinf(d))
        d = d > 0 ? DBL_MAX : -DBL_MAX;
    if (*end) {
        if (end == sp)
            plusarg_warn("Invalid real value", sp);
        else
            plusarg_warn("Extra character(s) in real value", sp);
    }
    return d;
}

void sv_plusarg_bits(const char *fmt, int64_t flen, char *b, int64_t w)
{
    for (int64_t i = 0; i < w; i++)
        b[i] = '0';
    int64_t plen;
    int code = plusarg_fmt(fmt, flen, &plen);
    const char *sp = code ? plusarg_find(fmt, plen) : NULL;
    if (sp == NULL)
        return;

    const char *digits = NULL, *what = NULL;
    int shift = 0;
    switch (code) {
    case 'd':
        if (*sp && (all_in(sp, "xX_") || all_in(sp, "zZ_"))) {
            char f = strpbrk(sp, "xX") ? 'x' : 'z';
            for (int64_t i = 0; i < w; i++)
                b[i] = f;
            return;
        }
        digits = "-0123456789_";
        what = "Invalid decimal value";
        break;
    case 'o':
        digits = "-01234567_xXzZ";
        what = "Invalid octal value";
        shift = 3;
        break;
    case 'h':
    case 'x':
        digits = "-0123456789aAbBcCdDeEfF_xXzZ";
        what = "Invalid hex value";
        shift = 4;
        break;
    case 'b':
        digits = "-01_xXzZ";
        what = "Invalid binary value";
        shift = 1;
        break;
    case 'e':
    case 'f':
    case 'g': {
        double d = plusarg_strtod(sp);
        int64_t v = (int64_t)(d >= 0 ? d + 0.5 : d - 0.5);
        for (int64_t i = w - 1, k = 0; i >= 0; i--, k++) {
            int bit = k < 64 ? (int)(((uint64_t)v >> k) & 1) : (v < 0);
            b[i] = bit ? '1' : '0';
        }
        return;
    }
    case 's': {
        int64_t pos = w - 1;
        for (int64_t i = (int64_t)strlen(sp) - 1; i >= 0 && pos >= 0; i--)
            for (int k = 0; k < 8 && pos >= 0; k++, pos--)
                b[pos] = (((unsigned char)sp[i] >> k) & 1) ? '1' : '0';
        return;
    }
    default:
        return;
    }

    const char *minus = strrchr(sp, '-');
    if (*sp == '\0' || !all_in(sp, digits) || *sp == '_'
        || (minus != NULL && minus != sp)) {
        plusarg_warn(what, sp);
        for (int64_t i = 0; i < w; i++)
            b[i] = 'x';
        return;
    }
    if (code == 'd')
        bits_from_decimal(b, w, sp);
    else
        bits_from_radix(b, w, sp, shift);
}

double sv_plusarg_real(const char *fmt, int64_t flen)
{
    int64_t plen;
    int code = plusarg_fmt(fmt, flen, &plen);
    const char *sp = code ? plusarg_find(fmt, plen) : NULL;
    if (sp == NULL)
        return 0.0;
    if (code == 'e' || code == 'f' || code == 'g')
        return plusarg_strtod(sp);
    if (code == 'd' || code == 'o' || code == 'h' || code == 'x'
        || code == 'b') {
        int base = code == 'd' ? 10 : code == 'o' ? 8 : code == 'b' ? 2 : 16;
        char clean[256];
        size_t k = 0;
        for (const char *c = sp; *c && k < sizeof(clean) - 1; c++)
            if (*c != '_')
                clean[k++] = *c;
        clean[k] = '\0';
        char *end;
        long long v = strtoll(clean, &end, base);
        if (*end || end == clean)
            return 0.0;                     /* x/z or garbage: no real value */
        return (double)v;
    }
    return 0.0;
}

/* ---------- VHPI entry point ---------- */

void (*vhpi_startup_routines[])() = {
    resolver_startup,
    resolver_register_cleanup,
    NULL
};
