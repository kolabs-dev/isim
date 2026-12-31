/*
 * isim loader: loads an x86_64 iOS-Simulator Mach-O executable and its dylib
 * dependencies on Linux, applies fixups, registers Objective-C metadata, runs
 * initializers and calls main().
 *
 * Supported: MH_EXECUTE/MH_DYLIB, LC_BUILD_VERSION platform IOSSIMULATOR only,
 * legacy rebase/bind opcodes (lazy binds resolved eagerly), chained fixups
 * (DYLD_CHAINED_PTR_64 / _64_OFFSET), export tries (LC_DYLD_EXPORTS_TRIE or
 * dyld_info), two-level namespace + flat lookup, re-exports of symbols,
 * @rpath/@executable_path/@loader_path, __mod_init_func and __init_offsets,
 * thread-local variables, dlopen of dylibs, bundles and frameworks (never
 * unloaded). Host pseudo-libraries (libSystem, libobjc, libisim_host) are
 * tables of Linux-native functions (runtime.h).
 *
 * Not supported: fat files, weak-def coalescing, code signature validation,
 * dyld interposing, DYLD_* env vars.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <ucontext.h>
#include <libgen.h>
#include <limits.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "macho.h"
#include "runtime.h"
#include "platform.h"

#define MAX_SEGS 32
#define MAX_DEPS 64
#define MAX_IMAGES 128

struct image {
    char *path;
    const char *install_name;
    uint8_t *file; size_t file_size;
    const struct mach_header_64 *mh;
    uint32_t sdk;                             /* LC_BUILD_VERSION sdk */
    struct segment_command_64 *segs[MAX_SEGS]; int nsegs;
    uint64_t slide; uint8_t *base; uint64_t span;
    int ndeps;
    const char *dep_names[MAX_DEPS];
    struct image *deps[MAX_DEPS];        /* NULL when the dependency is a host library */
    const struct host_lib *host_deps[MAX_DEPS];
    int dep_reexport[MAX_DEPS];
    const char *rpaths[16]; int nrpaths;
    const struct dyld_info_command *dyld_info;
    const struct linkedit_data_command *chained, *exports;
    const struct entry_point_command *entry;
    int objc_mapped, initialized;
};

static struct image *images[MAX_IMAGES];
static int nimages;
static struct image *main_image;
static const char *sysroot;
static int unresolved_count;
int isim_verbose;

static const struct host_lib *const host_libs[] = { &host_libsystem, &host_libobjc, &host_isim, &host_sqlite, &host_libz, &host_libcompression, &host_jsc };

/* while dlopen maps images, a fatal loading error fails that dlopen (dlerror) instead of ending the process */
static __thread jmp_buf *dl_fail;
static __thread const char *dl_error;
static __thread char dl_error_buf[1024];
static __thread const char *dl_fail_prefix;
void isim_fatal(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    if (dl_fail) {
        int n = snprintf(dl_error_buf, sizeof dl_error_buf, "%s", dl_fail_prefix);
        vsnprintf(dl_error_buf + n, sizeof dl_error_buf - n, fmt, ap);
        va_end(ap);
        dl_error = dl_error_buf;
        longjmp(*dl_fail, 1);
    }
    fflush(NULL);
    fputs("isim: ", stderr); vfprintf(stderr, fmt, ap); fputc('\n', stderr);
    va_end(ap);
    exit(127);
}

const char *isim_main_executable_path(void) { return main_image ? main_image->path : NULL; }
/* the SDK the main executable was linked against (LC_BUILD_VERSION, xxxx.yy.zz in nibbles; 0: isim's own SDK) */
static uint32_t main_sdk;
uint32_t isim_main_executable_sdk(void) { return main_sdk; }
const char *isim_sysroot(void) { return sysroot; }   /* --root (XCUITest launches apps with the same root) */

/* libSystem re-exports these tables in order, after its own definitions. */
static const struct host_lib host_dyld;
static const struct host_lib *const system_extras[] = { &host_dyld, &host_commoncrypto, &host_libsystem_os };

/* Names are immutable. Keep pointers to the original shims: lazy loaders
 * (SQLite, zlib, JavaScriptCore) replace their addresses on the first hit. */
struct shim_index { const struct shim **slots; size_t mask; };
static struct shim_index host_indices[sizeof host_libs / sizeof *host_libs];
static struct shim_index extra_indices[sizeof system_extras / sizeof *system_extras];
static pthread_once_t index_once = PTHREAD_ONCE_INIT;

static size_t sym_hash(const char *s) {
    size_t h = 1469598103934665603ull;
    while (*s) h = (h ^ (uint8_t)*s++) * 1099511628211ull;
    return h;
}

static void index_shims(struct shim_index *idx, const struct host_lib *lib) {
    size_t cap = 2;
    while (cap / 2 < lib->count) {
        if (cap > SIZE_MAX / 2) return;
        cap *= 2;
    }
    idx->slots = calloc(cap, sizeof *idx->slots);
    if (!idx->slots) return;  /* keep the linear lookup */
    idx->mask = cap - 1;
    for (size_t i = 0; i < lib->count; i++) {
        size_t j = sym_hash(lib->table[i].name) & idx->mask;
        while (idx->slots[j]) j = (j + 1) & idx->mask;
        idx->slots[j] = &lib->table[i];  /* duplicates probe in declaration order */
    }
}

static void index_host_libs(void) {
    for (size_t i = 0; i < sizeof host_libs / sizeof *host_libs; i++)
        index_shims(&host_indices[i], host_libs[i]);
    for (size_t i = 0; i < sizeof system_extras / sizeof *system_extras; i++)
        index_shims(&extra_indices[i], system_extras[i]);
}

static const struct shim *find_shim(const struct host_lib *lib, const struct shim_index *idx, const char *name, size_t hash) {
    const struct shim *s = NULL;
    if (idx && idx->slots) {
        size_t j = hash & idx->mask;
        while ((s = idx->slots[j]) && strcmp(s->name, name)) j = (j + 1) & idx->mask;
    } else {
        for (size_t i = 0; i < lib->count; i++)
            if (!strcmp(lib->table[i].name, name)) { s = &lib->table[i]; break; }
    }
    if (s && lib->load) lib->load();
    return s;
}

const struct shim *host_lib_lookup(const struct host_lib *lib, const char *name) {
    pthread_once(&index_once, index_host_libs);
    size_t hash = sym_hash(name);
    const struct shim_index *idx = NULL;
    for (size_t i = 0; i < sizeof host_libs / sizeof *host_libs; i++)
        if (host_libs[i] == lib) { idx = &host_indices[i]; break; }
    const struct shim *s = find_shim(lib, idx, name, hash);
    if (!s && lib == &host_libsystem)
        for (size_t i = 0; !s && i < sizeof system_extras / sizeof *system_extras; i++)
            s = find_shim(system_extras[i], &extra_indices[i], name, hash);
    return s;
}

static const struct host_lib *host_lib_for(const char *install_name) {
    for (size_t i = 0; i < sizeof host_libs / sizeof *host_libs; i++)
        if (!strcmp(host_libs[i]->install_name, install_name)) return host_libs[i];
    if (!strncmp(install_name, "/usr/lib/system/", 16)) return &host_libsystem; /* libSystem sub-libraries */
    return NULL;
}

/* ---------------- traps for unresolved imports ---------------- */
static void unresolved_called(const char *name) {
    fflush(NULL);
    fprintf(stderr, "isim: FATAL: guest called unimplemented function %s\n", name);
    abort();
}
static struct image *image_for_address(const void *addr);
static void *make_trap(const char *name) {
    static uint8_t *page; static size_t used;
    if (!page || used + 32 > 4096) {
        page = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED) isim_fatal("trap mmap failed");
        used = 0;
    }
    uint8_t *p = page + used; used += 32;
    p[0] = 0x48; p[1] = 0xBF; memcpy(p + 2, &name, 8);                 /* movabs rdi, name */
    void *fn = (void *)unresolved_called;
    p[10] = 0x48; p[11] = 0xB8; memcpy(p + 12, &fn, 8);                /* movabs rax, fn */
    p[20] = 0xFF; p[21] = 0xE0;                                        /* jmp rax */
    return p;
}

/* ---------------- LEB128 ---------------- */
static uint64_t uleb(const uint8_t **p, const uint8_t *end) {
    uint64_t r = 0; int shift = 0;
    while (*p < end) { uint8_t b = *(*p)++; if (shift < 64) r |= (uint64_t)(b & 0x7f) << shift; shift += 7; if (!(b & 0x80)) break; }
    return r;
}
static int64_t sleb(const uint8_t **p, const uint8_t *end) {
    int64_t r = 0; int shift = 0; uint8_t b = 0;
    while (*p < end) { b = *(*p)++; r |= (int64_t)(b & 0x7f) << shift; shift += 7; if (!(b & 0x80)) break; }
    if (shift < 64 && (b & 0x40)) r |= -((int64_t)1 << shift);
    return r;
}

/* ---------------- export trie ---------------- */
static int image_export(struct image *im, const char *sym, uint64_t *addr, int depth);

static int trie_lookup(struct image *im, const uint8_t *trie, uint32_t size, const char *sym, uint64_t *addr, int depth) {
    const uint8_t *end = trie + size, *p = trie;
    const char *s = sym;
    for (int guard = 0; guard < 4096; guard++) {
        if (p >= end) return 0;
        uint64_t term = uleb(&p, end);
        if (*s == 0 && term) {
            uint64_t flags = uleb(&p, end);
            if (flags & 0x08) {                                    /* EXPORT_SYMBOL_FLAGS_REEXPORT */
                uint64_t ord = uleb(&p, end);
                const char *imported = (const char *)p;
                if (!*imported) imported = sym;
                if (ord < 1 || ord > (uint64_t)im->ndeps) return 0;
                struct image *dep = im->deps[ord - 1];
                if (dep) return image_export(dep, imported, addr, depth + 1);
                const struct shim *sh = host_lib_lookup(im->host_deps[ord - 1], imported);
                if (sh) { *addr = (uint64_t)(uintptr_t)sh->addr; return 1; }
                return 0;
            }
            if (flags & 0x10) isim_fatal("%s: stub-and-resolver export %s unsupported", im->path, sym);
            uint64_t off = uleb(&p, end);
            if ((flags & 3) == 2) *addr = off;                     /* absolute */
            else if ((flags & 3) == 1) isim_fatal("%s: thread-local export %s unsupported", im->path, sym);
            else *addr = (uint64_t)(uintptr_t)im->base + off;
            return 1;
        }
        if (term >= (uint64_t)(end - p)) return 0;
        p += term;   /* skip terminal info */
        uint8_t nchild = *p++;
        const uint8_t *next = NULL;
        for (uint8_t c = 0; c < nchild; c++) {
            const char *edge = (const char *)p;
            size_t elen = strnlen(edge, (size_t)(end - p));
            if (elen == (size_t)(end - p)) return 0;
            p += elen + 1;
            uint64_t child = uleb(&p, end);
            if (elen && (*edge != *s || strncmp(s, edge, elen))) continue;
            if (child >= size) return 0;
            next = trie + child;
            s += elen;
            break;
        }
        if (!next) return 0;
        p = next;
    }
    return 0;
}

static int image_export(struct image *im, const char *sym, uint64_t *addr, int depth) {
    if (depth > 8) return 0;
    if (im->exports && trie_lookup(im, im->file + im->exports->dataoff, im->exports->datasize, sym, addr, depth)) return 1;
    if (im->dyld_info && im->dyld_info->export_size &&
        trie_lookup(im, im->file + im->dyld_info->export_off, im->dyld_info->export_size, sym, addr, depth)) return 1;
    for (int i = 0; i < im->ndeps; i++) {                          /* LC_REEXPORT_DYLIB */
        if (!im->dep_reexport[i]) continue;
        if (im->deps[i] && image_export(im->deps[i], sym, addr, depth + 1)) return 1;
        if (!im->deps[i]) { const struct shim *sh = host_lib_lookup(im->host_deps[i], sym); if (sh) { *addr = (uint64_t)(uintptr_t)sh->addr; return 1; } }
    }
    return 0;
}

/* Symbols that alias another symbol (Apple ships these as aliases/"class-ified" data). */
static const char *const aliases[][2] = {
    { "___CFConstantStringClassReference", "_OBJC_CLASS_$___NSCFConstantString" },
    /* moved from CoreData to UIKit in 0.16 (where iOS has it): apps built earlier find it there */
    { "_OBJC_CLASS_$_NSDiffableDataSourceSnapshotReference", "_OBJC_CLASS_$_NSDiffableDataSourceSnapshotReference" },
    { "_OBJC_METACLASS_$_NSDiffableDataSourceSnapshotReference", "_OBJC_METACLASS_$_NSDiffableDataSourceSnapshotReference" },
};

/* Inline short prefixes from the tables, so most misses need no strcmp. */
static inline int symbol_matches(const char *sym, const char *name) {
    for (size_t i = 0; i < 3; i++) {
        if (sym[i] != name[i]) return 0;
        if (!sym[i]) return 1;
    }
    return !strcmp(sym + 3, name + 3);
}

/* Targets are final. A self-alias still requests a global search before the named dependency. */
static const char *symbol_alias(const char *sym) {
    for (size_t i = 0; i < sizeof aliases / sizeof *aliases; i++)
        if (symbol_matches(sym, aliases[i][0])) return aliases[i][1];
    return NULL;
}

static void *lookup_symbol(const char *sym) {
    uint64_t a;
    for (int i = 0; i < nimages; i++) if (image_export(images[i], sym, &a, 0)) return (void *)(uintptr_t)a;
    for (size_t i = 0; i < sizeof host_libs / sizeof *host_libs; i++) {
        const struct shim *s = host_lib_lookup(host_libs[i], sym);
        if (s) return s->addr;
    }
    return NULL;
}

void *isim_lookup_symbol(const char *sym) {
    const char *alias = symbol_alias(sym);
    return lookup_symbol(alias ? alias : sym);
}

/* a symbol defined by a loaded guest image itself, never a host table (objc_exc.c: libc++abi's entry points) */
void *isim_lookup_image_symbol(const char *sym) {
    uint64_t a;
    for (int i = 0; i < nimages; i++)
        if (image_export(images[i], sym, &a, 0) && image_for_address((void *)(uintptr_t)a)) return (void *)(uintptr_t)a;
    return NULL;
}

/* libc++abi's catch entry points, as other images call them, go through objc_exc.c (Objective-C exceptions caught by C++
   handlers); libc++ itself keeps calling its own */
extern void *isim_cxa_begin_catch(void *);
extern void isim_cxa_end_catch(void);
extern void isim_cxa_rethrow(void);
static const struct { const char *sym; void *fn; } interposed[] = {
    { "___cxa_begin_catch", (void *)isim_cxa_begin_catch }, { "___cxa_end_catch", (void *)isim_cxa_end_catch },
    { "___cxa_rethrow", (void *)isim_cxa_rethrow },
};
static uint64_t interpose(struct image *im, const char *sym, uint64_t a) {
    for (size_t i = 0; i < sizeof interposed / sizeof *interposed; i++) {
        if (!symbol_matches(sym, interposed[i].sym)) continue;
        struct image *def = image_for_address((void *)(uintptr_t)a);
        if (def && def != im) return (uint64_t)(uintptr_t)interposed[i].fn;
        break;
    }
    return a;
}

static uint64_t resolve(struct image *im, int ordinal, const char *sym, int weak) {
    const char *alias = symbol_alias(sym);
    if (alias) {
        void *p = lookup_symbol(alias);
        if (p) return (uint64_t)(uintptr_t)p;
    }
    uint64_t a = 0; int found = 0; const char *from = "flat namespace";
    if (ordinal > 0 && ordinal <= im->ndeps) {
        from = im->dep_names[ordinal - 1];
        if (im->deps[ordinal - 1]) found = image_export(im->deps[ordinal - 1], sym, &a, 0);
        else if (im->host_deps[ordinal - 1]) {
            const struct shim *s = host_lib_lookup(im->host_deps[ordinal - 1], sym);
            if (s) { a = (uint64_t)(uintptr_t)s->addr; found = 1; }
            else if (im->host_deps[ordinal - 1] != &host_libobjc) {
                /* libSystem umbrella: Apple re-exports libobjc-adjacent symbols; accept host tables */
                void *p = isim_lookup_symbol(sym); if (p) { a = (uint64_t)(uintptr_t)p; found = 1; }
            }
        }
    } else if (ordinal == 0) {
        found = image_export(im, sym, &a, 0); from = "self";
    } else if (ordinal == -1) {
        found = image_export(main_image, sym, &a, 0); from = "main executable";
    } else {                                                        /* -2 flat, -3 weak lookup */
        void *p = isim_lookup_symbol(sym); if (p) { a = (uint64_t)(uintptr_t)p; found = 1; }
    }
    if (found) return interpose(im, sym, a);
    if (weak) return 0;
    unresolved_count++;
    fprintf(stderr, "isim: warning: unresolved symbol %s (expected in %s, referenced from %s)\n", sym, from, im->path);
    return (uint64_t)(uintptr_t)make_trap(strdup(sym));
}

/* ---------------- fixups ---------------- */
static uint64_t *seg_ptr(struct image *im, int seg, uint64_t off) {
    if (seg < 0 || seg >= im->nsegs || off + 8 > im->segs[seg]->vmsize) isim_fatal("%s: fixup outside segment", im->path);
    return (uint64_t *)(uintptr_t)(im->segs[seg]->vmaddr + im->slide + off);
}

static void do_rebase(struct image *im, const uint8_t *p, const uint8_t *end) {
    int seg = 0; uint64_t off = 0;
    while (p < end) {
        uint8_t b = *p++, op = b & 0xF0, imm = b & 0x0F;
        switch (op) {
        case 0x00: return;
        case 0x10: break;
        case 0x20: seg = imm; off = uleb(&p, end); break;
        case 0x30: off += uleb(&p, end); break;
        case 0x40: off += imm * 8; break;
        case 0x50: for (int i = 0; i < imm; i++) { *seg_ptr(im, seg, off) += im->slide; off += 8; } break;
        case 0x60: { uint64_t n = uleb(&p, end); for (uint64_t i = 0; i < n; i++) { *seg_ptr(im, seg, off) += im->slide; off += 8; } break; }
        case 0x70: *seg_ptr(im, seg, off) += im->slide; off += 8 + uleb(&p, end); break;
        case 0x80: { uint64_t n = uleb(&p, end), skip = uleb(&p, end);
                     for (uint64_t i = 0; i < n; i++) { *seg_ptr(im, seg, off) += im->slide; off += 8 + skip; } break; }
        default: isim_fatal("%s: bad rebase opcode 0x%x", im->path, b);
        }
    }
}

static void do_bind(struct image *im, const uint8_t *p, const uint8_t *end, int lazy) {
    int seg = 0, ordinal = 0, weak = 0; uint64_t off = 0; int64_t addend = 0; const char *sym = NULL;
    while (p < end) {
        uint8_t b = *p++, op = b & 0xF0, imm = b & 0x0F;
        switch (op) {
        case 0x00: if (!lazy) return; break;
        case 0x10: ordinal = imm; break;
        case 0x20: ordinal = (int)uleb(&p, end); break;
        case 0x30: ordinal = imm ? (int8_t)(0xF0 | imm) : 0; break;
        case 0x40: sym = (const char *)p; weak = imm & 1; p += strlen(sym) + 1; break;
        case 0x50: if (imm != 1) isim_fatal("%s: non-pointer bind", im->path); break;
        case 0x60: addend = sleb(&p, end); break;
        case 0x70: seg = imm; off = uleb(&p, end); break;
        case 0x80: off += uleb(&p, end); break;
        case 0x90: *seg_ptr(im, seg, off) = resolve(im, ordinal, sym, weak) + addend; off += 8; break;
        case 0xA0: *seg_ptr(im, seg, off) = resolve(im, ordinal, sym, weak) + addend; off += 8 + uleb(&p, end); break;
        case 0xB0: *seg_ptr(im, seg, off) = resolve(im, ordinal, sym, weak) + addend; off += 8 + imm * 8; break;
        case 0xC0: { uint64_t n = uleb(&p, end), skip = uleb(&p, end); uint64_t v = resolve(im, ordinal, sym, weak) + addend;
                     for (uint64_t i = 0; i < n; i++) { *seg_ptr(im, seg, off) = v; off += 8 + skip; } break; }
        default: isim_fatal("%s: unsupported bind opcode 0x%x", im->path, b);
        }
    }
}

struct cf_header { uint32_t version, starts_offset, imports_offset, symbols_offset, imports_count, imports_format, symbols_format; };
struct cf_starts_seg { uint32_t size; uint16_t page_size, pointer_format; uint64_t segment_offset; uint32_t max_valid_pointer; uint16_t page_count, page_start[]; };

static void do_chained(struct image *im) {
    const uint8_t *blob = im->file + im->chained->dataoff;
    const struct cf_header *h = (const void *)blob;
    if (h->version != 0 || h->symbols_format != 0) isim_fatal("%s: unsupported chained fixups header", im->path);
    uint64_t *targets = calloc(h->imports_count + 1, sizeof *targets);
    const char *names = (const char *)blob + h->symbols_offset;
    const uint8_t *imp = blob + h->imports_offset;
    for (uint32_t i = 0; i < h->imports_count; i++) {
        int ord = 0, weak = 0; uint32_t name_off = 0; int64_t addend = 0;
        if (h->imports_format == 1 || h->imports_format == 2) {
            uint32_t v; memcpy(&v, imp, 4);
            ord = (int8_t)(v & 0xff); weak = (v >> 8) & 1; name_off = v >> 9;
            if (h->imports_format == 2) { int32_t a; memcpy(&a, imp + 4, 4); addend = a; imp += 8; } else imp += 4;
        } else if (h->imports_format == 3) {
            uint64_t v; memcpy(&v, imp, 8);
            ord = (int16_t)(v & 0xffff); weak = (v >> 16) & 1; name_off = (uint32_t)(v >> 32);
            memcpy(&addend, imp + 8, 8); imp += 16;
        } else isim_fatal("%s: unknown chained imports format", im->path);
        targets[i] = resolve(im, ord, names + name_off, weak) + addend;
    }
    const uint8_t *starts = blob + h->starts_offset;
    uint32_t seg_count; memcpy(&seg_count, starts, 4);
    for (uint32_t s = 0; s < seg_count; s++) {
        uint32_t info_off; memcpy(&info_off, starts + 4 + 4 * s, 4);
        if (!info_off) continue;
        const struct cf_starts_seg *ss = (const void *)(starts + info_off);
        if (ss->pointer_format != 2 && ss->pointer_format != 6)
            isim_fatal("%s: chained pointer format %u unsupported", im->path, ss->pointer_format);
        for (uint16_t pg = 0; pg < ss->page_count; pg++) {
            uint16_t start = ss->page_start[pg];
            if (start == 0xFFFF) continue;
            if (start & 0x8000) isim_fatal("%s: DYLD_CHAINED_PTR_START_MULTI unsupported", im->path);
            uint8_t *loc = im->base + ss->segment_offset + (uint64_t)pg * ss->page_size + start;
            for (;;) {
                uint64_t raw; memcpy(&raw, loc, 8);
                uint64_t next = (raw >> 51) & 0xFFF, val;
                if (raw >> 63) {
                    uint32_t ord = raw & 0xFFFFFF; int64_t add = (raw >> 24) & 0xFF;
                    if (ord >= h->imports_count) isim_fatal("%s: bind ordinal out of range", im->path);
                    val = targets[ord] + add;
                } else {
                    uint64_t target = raw & 0xFFFFFFFFFull, high8 = (raw >> 36) & 0xFF;
                    val = (ss->pointer_format == 2 ? target + im->slide : (uint64_t)(uintptr_t)im->base + target) | (high8 << 56);
                }
                memcpy(loc, &val, 8);
                if (!next) break;
                loc += next * 4;
            }
        }
    }
    free(targets);
}

/* ---------------- loading ---------------- */
static int is_mapped_seg(const struct segment_command_64 *s) { return s->vmsize && (s->initprot || s->maxprot); }
static int prot_of(uint32_t v) { return (v & 1 ? PROT_READ : 0) | (v & 2 ? PROT_WRITE : 0) | (v & 4 ? PROT_EXEC : 0); }

/* A noexec mount permits a writable private map but rejects mprotect(RX).
   Keep the original copy path unless executable file mappings are supported. */
static int can_map_exec(int fd) {
#ifdef ST_NOEXEC
    struct statvfs fs;
    return fstatvfs(fd, &fs) == 0 && !(fs.f_flag & ST_NOEXEC);
#else
    return 0;
#endif
}

static char *expand_path(struct image *loader, const char *name) {
    char buf[PATH_MAX];
    if (!strncmp(name, "@executable_path/", 17)) {
        char *d = strdup(main_image ? main_image->path : loader->path);
        snprintf(buf, sizeof buf, "%s/%s", dirname(d), name + 17); free(d);
        return strdup(buf);
    }
    if (!strncmp(name, "@loader_path/", 13)) {
        char *d = strdup(loader->path);
        snprintf(buf, sizeof buf, "%s/%s", dirname(d), name + 13); free(d);
        return strdup(buf);
    }
    if (!strncmp(name, "@rpath/", 7)) {
        struct image *chain[2] = { loader, main_image };
        for (int c = 0; c < 2; c++) {
            if (!chain[c]) continue;
            for (int i = 0; i < chain[c]->nrpaths; i++) {
                char rp[PATH_MAX]; snprintf(rp, sizeof rp, "%s/%s", chain[c]->rpaths[i], name + 7);
                char *full = expand_path(chain[c], rp);
                if (access(full, R_OK) == 0) return full;
                free(full);
            }
        }
        return NULL;
    }
    if (name[0] == '/') { snprintf(buf, sizeof buf, "%s%s", sysroot, name); return strdup(buf); }
    return strdup(name);
}

static struct image *find_loaded(const char *install_name, const char *path) {
    for (int i = 0; i < nimages; i++) {
        if (install_name && images[i]->install_name && !strcmp(images[i]->install_name, install_name)) return images[i];
        if (path && !strcmp(images[i]->path, path)) return images[i];
    }
    return NULL;
}

static struct image *load_image(const char *path, int want_type);

static struct image *map_image(const char *path, int want_type) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st; fstat(fd, &st);
    struct image *im = calloc(1, sizeof *im);
    im->path = realpath(path, NULL); if (!im->path) im->path = strdup(path);
    im->file_size = st.st_size;
    im->file = mmap(NULL, im->file_size, PROT_READ, MAP_PRIVATE, fd, 0);
    /* Recoverable dlopen errors can longjmp past cleanup. Only defer the close during startup. */
    if (dl_fail) { close(fd); fd = -1; }
    if (im->file == MAP_FAILED) isim_fatal("%s: mmap failed", path);
    im->mh = (const void *)im->file;
    if (im->file_size < sizeof *im->mh || im->mh->magic != MH_MAGIC_64)
        isim_fatal("%s: not a thin 64-bit Mach-O (fat files unsupported)", path);
    if (im->mh->cputype != CPU_TYPE_X86_64)
        isim_fatal("%s: not x86_64 (arm64 device binaries are not runnable here)", path);
    if (want_type == 0 && (im->mh->filetype == MH_EXECUTE || im->mh->filetype == MH_DYLIB || im->mh->filetype == 8 /* MH_BUNDLE */)) { /* dlopen */ }
    else if (im->mh->filetype != (uint32_t)want_type)
        isim_fatal("%s: unexpected Mach-O filetype %u", path, im->mh->filetype);

    int platform = -1;
    const uint8_t *lc = im->file + sizeof *im->mh;
    for (uint32_t i = 0; i < im->mh->ncmds; i++) {
        const struct load_command *c = (const void *)lc;
        switch (c->cmd) {
        case LC_SEGMENT_64: if (im->nsegs < MAX_SEGS) im->segs[im->nsegs++] = (void *)c; break;
        case LC_ID_DYLIB: im->install_name = (const char *)c + ((const struct dylib_command *)c)->name_off; break;
        case LC_LOAD_DYLIB: case LC_LOAD_WEAK_DYLIB: case LC_REEXPORT_DYLIB: case LC_LOAD_UPWARD_DYLIB:
            if (im->ndeps < MAX_DEPS) {
                im->dep_reexport[im->ndeps] = c->cmd == LC_REEXPORT_DYLIB;
                im->dep_names[im->ndeps++] = (const char *)c + ((const struct dylib_command *)c)->name_off;
            }
            break;
        case LC_RPATH: if (im->nrpaths < 16) im->rpaths[im->nrpaths++] = (const char *)c + ((const struct rpath_command *)c)->path_off; break;
        case LC_DYLD_INFO: case LC_DYLD_INFO_ONLY: im->dyld_info = (const void *)c; break;
        case LC_DYLD_CHAINED_FIXUPS: im->chained = (const void *)c; break;
        case LC_DYLD_EXPORTS_TRIE: im->exports = (const void *)c; break;
        case LC_MAIN: im->entry = (const void *)c; break;
        case LC_BUILD_VERSION: platform = ((const struct build_version_command *)c)->platform; im->sdk = ((const struct build_version_command *)c)->sdk; break;
        }
        lc += c->cmdsize;
    }
    if (platform != PLATFORM_IOSSIMULATOR)
        isim_fatal("%s: LC_BUILD_VERSION platform %d is not IOSSIMULATOR (7); refusing to load", path, platform);

    uint64_t lo = UINT64_MAX, hi = 0;
    for (int i = 0; i < im->nsegs; i++) {
        if (!is_mapped_seg(im->segs[i])) continue;
        if (im->segs[i]->vmaddr < lo) lo = im->segs[i]->vmaddr;
        if (im->segs[i]->vmaddr + im->segs[i]->vmsize > hi) hi = im->segs[i]->vmaddr + im->segs[i]->vmsize;
    }
    uint8_t *base = mmap(NULL, hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) isim_fatal("%s: address reservation failed", path);
    im->slide = (uint64_t)(uintptr_t)base - lo;
    im->span = hi - lo;
    const size_t page = (size_t)getpagesize();
    for (int i = 0; i < im->nsegs; i++) {
        struct segment_command_64 *s = im->segs[i];
        if (!is_mapped_seg(s)) continue;
        void *at = (void *)(uintptr_t)(s->vmaddr + im->slide);
        /* Keep whole file-backed pages mapped MAP_PRIVATE from disk. Untouched
           code and data pages avoid eager copies and RSS; fixups COW only modified
           pages, while the final fragment and zero-fill remain anonymous. */
        size_t shared = 0;
        if (fd >= 0 && s->fileoff % page == 0 &&
            s->filesize <= s->vmsize && s->fileoff <= im->file_size && s->filesize <= im->file_size - s->fileoff) {
            size_t bytes = s->filesize - s->filesize % page;
            if (bytes && (!(prot_of(s->initprot) & PROT_EXEC) || can_map_exec(fd)) &&
                mmap(at, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, fd, s->fileoff) != MAP_FAILED)
                shared = bytes;
        }
        uint8_t *tail = (uint8_t *)at + shared;
        if (s->vmsize > shared &&
            mmap(tail, s->vmsize - shared, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED)
            isim_fatal("%s: segment map failed", path);
        if (s->filesize > shared) memcpy(tail, im->file + s->fileoff + shared, s->filesize - shared);
        if (s->fileoff == 0 && s->filesize) im->base = at;
    }
    if (fd >= 0) close(fd);
    if (!im->base) isim_fatal("%s: no segment maps the Mach-O header", path);
    if (isim_verbose) fprintf(stderr, "isim: mapped %s at %p\n", im->path, im->base);
    if (nimages >= MAX_IMAGES) isim_fatal("too many images");
    images[nimages++] = im;
    return im;
}

static struct image *load_image(const char *path, int want_type) {
    struct image *im = map_image(path, want_type);
    if (!im) return NULL;
    if (want_type == MH_EXECUTE) { main_image = im; main_sdk = im->sdk; }
    for (int i = 0; i < im->ndeps; i++) {
        const char *name = im->dep_names[i];
        const struct host_lib *h = host_lib_for(name);
        if (h) { im->host_deps[i] = h; continue; }
        struct image *dep = find_loaded(name, NULL);
        if (!dep) {
            char *full = expand_path(im, name);
            if (full) dep = find_loaded(NULL, full);
            if (!dep && full) dep = load_image(full, MH_DYLIB);
            if (!dep) isim_fatal("Library not loaded: %s\n  referenced from: %s\n  looked at: %s", name, im->path, full ? full : "(no rpath match)");
            free(full);
        }
        im->deps[i] = dep;
    }
    return im;
}

/* ---------------- thread-local variables (Mach-O TLV) ----------------
 * Each __thread_vars descriptor is { thunk, key, offset }. Compiled code calls desc->thunk(desc) with the
 * descriptor in %rdi and expects the variable's address in %rax with every other register preserved.
 * isim gives each image a pthread key; a thread's block is a copy of the image's TLV template
 * (__thread_data contents followed by zeroed __thread_bss), allocated on first access. */
struct tlv_image { pthread_key_t key; const uint8_t *init; size_t init_size, size; };
static struct tlv_image tlv_images[MAX_IMAGES]; static int ntlv_images;
struct tlv_desc { void *thunk; unsigned long key; unsigned long offset; };

void *isim_tlv_addr(struct tlv_desc *d) {
    struct tlv_image *t = &tlv_images[d->key];
    uint8_t *block = pthread_getspecific(t->key);
    if (!block) {
        block = calloc(1, t->size ? t->size : 1);
        if (t->init_size) memcpy(block, t->init, t->init_size);
        pthread_setspecific(t->key, block);
    }
    return block + d->offset;
}
__asm__(
    ".text\n.globl isim_tlv_get_addr\n.type isim_tlv_get_addr,@function\nisim_tlv_get_addr:\n"
    "  push %rbp\n  mov %rsp, %rbp\n  sub $0x150, %rsp\n  and $-16, %rsp\n"
    "  mov %rcx, 0x00(%rsp)\n  mov %rdx, 0x08(%rsp)\n  mov %rsi, 0x10(%rsp)\n  mov %rdi, 0x18(%rsp)\n"
    "  mov %r8, 0x20(%rsp)\n  mov %r9, 0x28(%rsp)\n  mov %r10, 0x30(%rsp)\n  mov %r11, 0x38(%rsp)\n"
    "  movdqa %xmm0, 0x40(%rsp)\n  movdqa %xmm1, 0x50(%rsp)\n  movdqa %xmm2, 0x60(%rsp)\n  movdqa %xmm3, 0x70(%rsp)\n"
    "  movdqa %xmm4, 0x80(%rsp)\n  movdqa %xmm5, 0x90(%rsp)\n  movdqa %xmm6, 0xa0(%rsp)\n  movdqa %xmm7, 0xb0(%rsp)\n"
    "  movdqa %xmm8, 0xc0(%rsp)\n  movdqa %xmm9, 0xd0(%rsp)\n  movdqa %xmm10, 0xe0(%rsp)\n  movdqa %xmm11, 0xf0(%rsp)\n"
    "  movdqa %xmm12, 0x100(%rsp)\n  movdqa %xmm13, 0x110(%rsp)\n  movdqa %xmm14, 0x120(%rsp)\n  movdqa %xmm15, 0x130(%rsp)\n"
    "  call isim_tlv_addr\n"
    "  mov 0x00(%rsp), %rcx\n  mov 0x08(%rsp), %rdx\n  mov 0x10(%rsp), %rsi\n  mov 0x18(%rsp), %rdi\n"
    "  mov 0x20(%rsp), %r8\n  mov 0x28(%rsp), %r9\n  mov 0x30(%rsp), %r10\n  mov 0x38(%rsp), %r11\n"
    "  movdqa 0x40(%rsp), %xmm0\n  movdqa 0x50(%rsp), %xmm1\n  movdqa 0x60(%rsp), %xmm2\n  movdqa 0x70(%rsp), %xmm3\n"
    "  movdqa 0x80(%rsp), %xmm4\n  movdqa 0x90(%rsp), %xmm5\n  movdqa 0xa0(%rsp), %xmm6\n  movdqa 0xb0(%rsp), %xmm7\n"
    "  movdqa 0xc0(%rsp), %xmm8\n  movdqa 0xd0(%rsp), %xmm9\n  movdqa 0xe0(%rsp), %xmm10\n  movdqa 0xf0(%rsp), %xmm11\n"
    "  movdqa 0x100(%rsp), %xmm12\n  movdqa 0x110(%rsp), %xmm13\n  movdqa 0x120(%rsp), %xmm14\n  movdqa 0x130(%rsp), %xmm15\n"
    "  mov %rbp, %rsp\n  pop %rbp\n  ret\n");
void isim_tlv_get_addr(void);

static void setup_tlv(struct image *im) {
    uint64_t lo = UINT64_MAX, hi = 0, init_hi = 0;
    struct tlv_desc *descs = NULL; uint64_t ndescs = 0;
    for (int i = 0; i < im->nsegs; i++) {
        const struct section_64 *sec = (const void *)(im->segs[i] + 1);
        for (uint32_t j = 0; j < im->segs[i]->nsects; j++) {
            uint32_t type = sec[j].flags & SECTION_TYPE;
            if (type == S_THREAD_LOCAL_VARIABLES) { descs = (void *)(uintptr_t)(sec[j].addr + im->slide); ndescs = sec[j].size / sizeof *descs; }
            if (type == S_THREAD_LOCAL_REGULAR || type == S_THREAD_LOCAL_ZEROFILL) {
                if (sec[j].addr < lo) lo = sec[j].addr;
                if (sec[j].addr + sec[j].size > hi) hi = sec[j].addr + sec[j].size;
                if (type == S_THREAD_LOCAL_REGULAR && sec[j].addr + sec[j].size > init_hi) init_hi = sec[j].addr + sec[j].size;
            }
        }
    }
    if (!descs) return;
    if (ntlv_images >= MAX_IMAGES) isim_fatal("too many TLV images");
    struct tlv_image *t = &tlv_images[ntlv_images];
    pthread_key_create(&t->key, free);
    if (hi > lo) {
        t->size = hi - lo;
        t->init = (const uint8_t *)(uintptr_t)(lo + im->slide);
        t->init_size = init_hi > lo ? init_hi - lo : 0;
    }
    for (uint64_t k = 0; k < ndescs; k++) { descs[k].thunk = (void *)isim_tlv_get_addr; descs[k].key = (unsigned long)ntlv_images; }
    if (isim_verbose) fprintf(stderr, "isim: %s: %lu thread-local variables, template %zu bytes\n", im->path, (unsigned long)ndescs, t->size);
    ntlv_images++;
}

/* ---------------- ObjC + initializers ---------------- */
static void *img_find_section(const struct objc_image *oi, const char *sectname, uint64_t *size) {
    struct image *im = oi->ctx;
    for (int i = 0; i < im->nsegs; i++) {
        const struct section_64 *sec = (const void *)(im->segs[i] + 1);
        for (uint32_t j = 0; j < im->segs[i]->nsects; j++)
            if (!strncmp(sec[j].sectname, sectname, 16)) { *size = sec[j].size; return (void *)(uintptr_t)(sec[j].addr + im->slide); }
    }
    *size = 0;
    return NULL;
}

/* dependency order: dependencies before dependents */
static void order_images(struct image *im, struct image **out, int *n, int *visiting) {
    for (int i = 0; i < *n; i++) if (out[i] == im) return;
    int idx = 0; while (images[idx] != im) idx++;
    if (visiting[idx]) return;                      /* cycle (upward deps) */
    visiting[idx] = 1;
    for (int i = 0; i < im->ndeps; i++) if (im->deps[i]) order_images(im->deps[i], out, n, visiting);
    out[(*n)++] = im;
}

typedef void (*initializer_fn)(int, char **, char **, char **);

static void run_initializers(struct image *im, int argc, char **argv, char **envp, char **apple) {
    for (int i = 0; i < im->nsegs; i++) {
        const struct section_64 *sec = (const void *)(im->segs[i] + 1);
        for (uint32_t j = 0; j < im->segs[i]->nsects; j++) {
            uint32_t type = sec[j].flags & SECTION_TYPE;
            uint8_t *at = (uint8_t *)(uintptr_t)(sec[j].addr + im->slide);
            if (type == S_MOD_INIT_FUNC_POINTERS)
                for (uint64_t k = 0; k < sec[j].size / 8; k++) ((initializer_fn *)at)[k](argc, argv, envp, apple);
            else if (type == S_INIT_FUNC_OFFSETS)
                for (uint64_t k = 0; k < sec[j].size / 4; k++) ((initializer_fn)(im->base + ((uint32_t *)at)[k]))(argc, argv, envp, apple);
        }
    }
}

static void print_exports(const char *lib) {
    for (size_t i = 0; i < sizeof host_libs / sizeof *host_libs; i++) {
        if (strcmp(host_libs[i]->install_name, lib)) continue;
        for (size_t j = 0; j < host_libs[i]->count; j++) printf("%s %s\n", host_libs[i]->table[j].name, host_libs[i]->table[j].status);
        if (host_libs[i] == &host_libsystem)
            for (size_t k = 0; k < sizeof system_extras / sizeof *system_extras; k++) {
                const struct host_lib *x = system_extras[k];
                for (size_t j = 0; j < x->count; j++) printf("%s %s\n", x->table[j].name, x->table[j].status);
            }
        return;
    }
    fprintf(stderr, "unknown host library %s\n", lib);
    exit(2);
}

static const char *default_root(void) {
    static char buf[PATH_MAX];
    char self[PATH_MAX];
    if (isim_self_path(self, sizeof self) <= 0) return ".";
    snprintf(buf, sizeof buf, "%s/../sdk", dirname(self));
    return buf;
}

/* ================= libdyld / dlfcn subset (answered from the loader's image list) ================= */
static struct image *image_for_header(const void *mh) { for (int i = 0; i < nimages; i++) if (images[i]->base == mh) return images[i]; return NULL; }
static struct image *image_for_address(const void *addr) {
    for (int i = 0; i < nimages; i++)
        if ((const uint8_t *)addr >= images[i]->base && (const uint8_t *)addr < images[i]->base + images[i]->span) return images[i];
    return NULL;
}
const char *isim_image_path_for_address(const void *addr) { struct image *im = image_for_address(addr); return im ? im->path : NULL; }
/* image enumeration for the exception unwinder (objc_exc.c) */
int isim_image_count(void) { return nimages; }
void *isim_image_section(int i, const char *sectname, uint64_t *size, uint8_t **base) {
    if (i < 0 || i >= nimages) { *size = 0; return NULL; }
    struct objc_image oi = { images[i]->path, img_find_section, images[i] };
    *base = images[i]->base;
    return img_find_section(&oi, sectname, size);
}

static uint32_t d_dyld_image_count(void) { return (uint32_t)nimages; }
static const void *d_dyld_get_image_header(uint32_t i) { return i < (uint32_t)nimages ? images[i]->base : NULL; }
static intptr_t d_dyld_get_image_vmaddr_slide(uint32_t i) { return i < (uint32_t)nimages ? (intptr_t)images[i]->slide : 0; }
static const char *d_dyld_get_image_name(uint32_t i) { return i < (uint32_t)nimages ? images[i]->path : NULL; }
typedef void (*add_image_cb)(const void *mh, intptr_t slide);
static add_image_cb add_cbs[32]; static int nadd_cbs;
static void d_dyld_register_func_for_add_image(add_image_cb f) {
    if (nadd_cbs < 32) add_cbs[nadd_cbs++] = f;
    for (int i = 0; i < nimages; i++) f(images[i]->base, (intptr_t)images[i]->slide);   /* dyld calls back for existing images */
}
static void d_dyld_register_func_for_remove_image(add_image_cb f) { (void)f; }      /* images are never unloaded */
static int d_dyld_is_objc_constant(int kind, const void *addr) { return 0; }
static const char *d_dyld_image_path_containing_address(const void *addr) { return isim_image_path_for_address(addr); }
static int d_dyld_is_memory_immutable(const void *addr, size_t n) { return 0; }

static uint8_t *d_getsectiondata(const void *mh, const char *segname, const char *sectname, unsigned long *size) {
    struct image *im = image_for_header(mh);
    *size = 0;
    if (!im) return NULL;
    for (int i = 0; i < im->nsegs; i++) {
        const struct section_64 *sec = (const void *)(im->segs[i] + 1);
        for (uint32_t j = 0; j < im->segs[i]->nsects; j++)
            if (!strncmp(sec[j].segname, segname, 16) && !strncmp(sec[j].sectname, sectname, 16)) {
                *size = sec[j].size;
                return (uint8_t *)(uintptr_t)(sec[j].addr + im->slide);
            }
    }
    return NULL;
}

#define D_RTLD_NOLOAD 0x10
#define D_RTLD_FIRST 0x100
static int is_handle(void *h) { for (int i = 0; i < nimages; i++) if (images[i] == h) return 1; return 0; }
/* dlsym(handle): the image, then (unless it was opened RTLD_FIRST) its dependencies breadth-first, like dyld */
static void *handle_lookup(struct image *im, const char *sym, int first_only) {
    struct image *queue[MAX_IMAGES]; int head = 0, tail = 0;
    queue[tail++] = im;
    while (head < tail) {
        struct image *cur = queue[head++];
        uint64_t a;
        if (image_export(cur, sym, &a, 0)) return (void *)(uintptr_t)a;
        if (first_only) return NULL;
        for (int d = 0; d < cur->ndeps; d++) {
            if (!cur->deps[d]) {
                const struct shim *sh = cur->host_deps[d] ? host_lib_lookup(cur->host_deps[d], sym) : NULL;
                if (sh) return sh->addr;
                continue;
            }
            int seen = 0;
            for (int k = 0; k < tail; k++) if (queue[k] == cur->deps[d]) seen = 1;
            if (!seen && tail < MAX_IMAGES) queue[tail++] = cur->deps[d];
        }
    }
    return NULL;
}
static struct image *first_handles[MAX_IMAGES]; static int nfirst_handles;   /* images dlopen'd with RTLD_FIRST */
static void *d_dlsym(void *handle, const char *name) {
    char mangled[512]; snprintf(mangled, sizeof mangled, "_%s", name);
    void *p = NULL;
    intptr_t h = (intptr_t)handle;
    if (h == -5) {                                                   /* RTLD_MAIN_ONLY */
        uint64_t a; if (image_export(main_image, mangled, &a, 0)) p = (void *)(uintptr_t)a;
    } else if (h == -1 || h == -3) {                                 /* RTLD_NEXT / RTLD_SELF: images after (or from) the caller */
        struct image *caller = image_for_address(__builtin_return_address(0));
        int from = 0;
        for (int i = 0; caller && i < nimages; i++) if (images[i] == caller) from = h == -1 ? i + 1 : i;
        for (int i = from; i < nimages && !p; i++) { uint64_t a; if (image_export(images[i], mangled, &a, 0)) p = (void *)(uintptr_t)a; }
        for (size_t i = 0; !p && i < sizeof host_libs / sizeof *host_libs; i++) { const struct shim *s = host_lib_lookup(host_libs[i], mangled); if (s) p = s->addr; }
    } else if (h == -2 || !handle) p = isim_lookup_symbol(mangled); /* RTLD_DEFAULT, host libraries */
    else if (is_handle(handle)) {
        int first_only = 0;
        for (int i = 0; i < nfirst_handles; i++) if (first_handles[i] == handle) first_only = 1;
        p = handle_lookup(handle, mangled, first_only);
    } else {
        snprintf(dl_error_buf, sizeof dl_error_buf, "dlsym(%p, %s): invalid handle", handle, name); dl_error = dl_error_buf;
        return NULL;
    }
    if (!p) { snprintf(dl_error_buf, sizeof dl_error_buf, "dlsym(%p, %s): symbol not found", handle, name); dl_error = dl_error_buf; }
    return p;
}
/* Runtime loading (dlopen of a dylib, bundle or another executable such as an app extension's):
 * maps the image and new dependencies, then fixups, TLV, ObjC registration, dyld add-image
 * callbacks (Swift metadata) and initializers, dependencies first. Images are never unloaded. */
static void link_new_images(int first, int gargc, char **gargv);
static pthread_mutex_t dlopen_lock = PTHREAD_MUTEX_INITIALIZER;
/* the file dlopen(path) names: @executable_path/, @loader_path/ (the image calling dlopen) and @rpath/ (its LC_RPATHs,
   then the main executable's) as dyld expands them; an SDK install name (/System/Library/...) under --root, like
   DYLD_ROOT_PATH. NULL when nothing matches (dl_error_buf says what was tried). */
static char *dlopen_file(const char *path, struct image *caller, int mode) {
    char *full = path[0] == '@' ? expand_path(caller ? caller : main_image, path) : strdup(path);
    if (full && path[0] == '/' && access(full, R_OK) != 0 && sysroot) {
        char rooted[PATH_MAX]; snprintf(rooted, sizeof rooted, "%s%s", sysroot, full);
        if (access(rooted, R_OK) == 0) { free(full); full = strdup(rooted); }
    }
    if (full && access(full, R_OK) == 0) return full;
    snprintf(dl_error_buf, sizeof dl_error_buf, "dlopen(%s, 0x%04X): tried: '%s' (no such file)", path, mode, full ? full : path);
    free(full);
    return NULL;
}
static void *d_dlopen(const char *path, int mode) {
    if (!path) return main_image;
    for (size_t i = 0; i < sizeof host_libs / sizeof *host_libs; i++)
        if (!strcmp(host_libs[i]->install_name, path)) return (void *)-2;      /* host libraries: global lookup */
    struct image *caller = image_for_address(__builtin_return_address(0));
    pthread_mutex_lock(&dlopen_lock);
    struct image *im = NULL;
    for (int i = 0; i < nimages && !im; i++) {
        const char *n = images[i]->install_name;
        if (!strcmp(images[i]->path, path) || (n && !strcmp(n, path))) im = images[i];
    }
    char *full = im ? NULL : dlopen_file(path, caller, mode);
    if (full) {
        char *real = realpath(full, NULL);
        for (int i = 0; i < nimages && !im; i++) if (real && !strcmp(images[i]->path, real)) im = images[i];
        free(real);
        if (!im && (mode & D_RTLD_NOLOAD))
            snprintf(dl_error_buf, sizeof dl_error_buf, "dlopen(%s, 0x%04X): not already loaded (RTLD_NOLOAD)", path, mode);
        else if (!im) {
            int first = nimages;
            struct image *saved_main = main_image;
            char prefix[PATH_MAX + 32]; snprintf(prefix, sizeof prefix, "dlopen(%s, 0x%04X): ", path, mode);
            jmp_buf fail; dl_fail_prefix = prefix;
            if (setjmp(fail) == 0) {
                dl_fail = &fail;
                im = load_image(full, 0);
                dl_fail = NULL;
                main_image = saved_main;
                if (im) link_new_images(first, 0, NULL);
            } else {                                                    /* not loadable: forget what it mapped */
                dl_fail = NULL;
                main_image = saved_main;
                nimages = first;
                im = NULL;
            }
        }
    }
    if (im && (mode & D_RTLD_FIRST) && nfirst_handles < MAX_IMAGES) first_handles[nfirst_handles++] = im;
    pthread_mutex_unlock(&dlopen_lock);
    free(full);
    if (!im) dl_error = dl_error_buf;
    return im;
}
/* dlopen_preflight: whether dlopen would load the file (mapped, then forgotten) */
static int d_dlopen_preflight(const char *path) {
    struct image *caller = image_for_address(__builtin_return_address(0));
    pthread_mutex_lock(&dlopen_lock);
    int ok = 0;
    char *full = dlopen_file(path, caller, 0);
    if (full) {
        char *real = realpath(full, NULL);
        for (int i = 0; i < nimages && !ok; i++) if (real && !strcmp(images[i]->path, real)) ok = 1;
        free(real);
        int first = nimages;
        struct image *saved_main = main_image;
        char prefix[PATH_MAX + 32]; snprintf(prefix, sizeof prefix, "dlopen_preflight(%s): ", path);
        jmp_buf fail; dl_fail_prefix = prefix;
        if (!ok) {
            if (setjmp(fail) == 0) { dl_fail = &fail; ok = load_image(full, 0) != NULL; }
            dl_fail = NULL; main_image = saved_main; nimages = first;
        }
    }
    pthread_mutex_unlock(&dlopen_lock);
    free(full);
    if (!ok) dl_error = dl_error_buf;
    return ok;
}
static int d_dlclose(void *h) {                                         /* images stay loaded (as on iOS for ObjC/Swift code) */
    if (h == (void *)-2 || is_handle(h)) return 0;
    snprintf(dl_error_buf, sizeof dl_error_buf, "dlclose(%p): invalid handle", h); dl_error = dl_error_buf;
    return -1;
}
static char *d_dlerror(void) { const char *e = dl_error; dl_error = NULL; return (char *)e; }

struct nlist_64 { uint32_t n_strx; uint8_t n_type, n_sect; uint16_t n_desc; uint64_t n_value; };
struct symtab_command { uint32_t cmd, cmdsize, symoff, nsyms, stroff, strsize; };
typedef struct { const char *dli_fname; void *dli_fbase; const char *dli_sname; void *dli_saddr; } d_dl_info;
static int d_dladdr(const void *addr, d_dl_info *info) {
    struct image *im = image_for_address(addr);
    if (!im) return 0;
    info->dli_fname = im->path; info->dli_fbase = im->base; info->dli_sname = NULL; info->dli_saddr = NULL;
    const uint8_t *lc = im->file + sizeof *im->mh;
    for (uint32_t i = 0; i < im->mh->ncmds; i++, lc += ((const struct load_command *)lc)->cmdsize) {
        if (((const struct load_command *)lc)->cmd != 0x2) continue;              /* LC_SYMTAB */
        const struct symtab_command *st = (const void *)lc;
        const struct nlist_64 *nl = (const void *)(im->file + st->symoff);
        const char *strs = (const char *)im->file + st->stroff;
        uint64_t best = 0;
        for (uint32_t k = 0; k < st->nsyms; k++) {
            if ((nl[k].n_type & 0xe0) || (nl[k].n_type & 0x0e) != 0x0e) continue;   /* defined, non-stab, N_SECT */
            uint64_t a = nl[k].n_value + im->slide;
            if (a <= (uint64_t)(uintptr_t)addr && a >= best) { best = a; info->dli_sname = strs + nl[k].n_strx; }
        }
        if (info->dli_sname) { if (*info->dli_sname == '_') info->dli_sname++; info->dli_saddr = (void *)(uintptr_t)best; }
    }
    return 1;
}

/* ---- crash reports: signal, faulting address, and a frame-pointer backtrace symbolized
 * against the loaded Mach-O images (Darwin code always keeps frame pointers). ---- */
static void print_frame(int i, uintptr_t pc) {
    d_dl_info di;
    if (d_dladdr((void *)pc, &di)) {
        const char *base = strrchr(di.dli_fname, '/');
        fprintf(stderr, "  #%-2d 0x%012lx %s`%s + %lu\n", i, (unsigned long)pc, base ? base + 1 : di.dli_fname,
                di.dli_sname ? di.dli_sname : "?", di.dli_saddr ? (unsigned long)(pc - (uintptr_t)di.dli_saddr) : 0UL);
    } else {
        Dl_info hi;
        if (dladdr((void *)pc, &hi) && hi.dli_sname) fprintf(stderr, "  #%-2d 0x%012lx [host] %s + %lu\n", i, (unsigned long)pc, hi.dli_sname, (unsigned long)(pc - (uintptr_t)hi.dli_saddr));
        else if (hi.dli_fname) {                           /* static function: module + offset (for addr2line) */
            const char *base = strrchr(hi.dli_fname, '/');
            fprintf(stderr, "  #%-2d 0x%012lx [host] %s+0x%lx\n", i, (unsigned long)pc, base ? base + 1 : hi.dli_fname, (unsigned long)(pc - (uintptr_t)hi.dli_fbase));
        } else fprintf(stderr, "  #%-2d 0x%012lx [host]\n", i, (unsigned long)pc);
    }
}
/* backtrace from a frame pointer (used for fatal Objective-C errors) */
void isim_print_backtrace(void *frame) {
    uintptr_t fp = (uintptr_t)frame;
    for (int i = 0; i < 64 && fp && !(fp & 7); i++) {
        uintptr_t next = ((uintptr_t *)fp)[0], ret = ((uintptr_t *)fp)[1];
        if (!ret) break;
        print_frame(i, ret);
        if (next <= fp) break;
        fp = next;
    }
}

/* execinfo.h for guest code: a frame-pointer walk from the caller (Darwin code always keeps frame pointers), ending
   where the frames leave the guest images; symbols in Darwin's format ("0   MyApp   0x... main + 52") */
__attribute__((noinline)) static int d_backtrace(void **buf, int size) {
    uintptr_t fp = (uintptr_t)__builtin_frame_address(0);
    int n = 0;
    for (; n < size && fp && !(fp & 7); ) {
        uintptr_t next = ((uintptr_t *)fp)[0], ret = ((uintptr_t *)fp)[1];
        if (!ret || !image_for_address((void *)ret)) break;
        buf[n++] = (void *)ret;
        if (next <= fp) break;
        fp = next;
    }
    return n;
}
static int frame_line(char *out, size_t cap, int i, void *pc) {
    d_dl_info di;
    if (d_dladdr(pc, &di)) {
        const char *base = strrchr(di.dli_fname, '/');
        return snprintf(out, cap, "%-4d%-35s 0x%016lx %s + %lu", i, base ? base + 1 : di.dli_fname, (unsigned long)(uintptr_t)pc,
                        di.dli_sname ? di.dli_sname : "???", di.dli_saddr ? (unsigned long)((uintptr_t)pc - (uintptr_t)di.dli_saddr) : 0UL);
    }
    return snprintf(out, cap, "%-4d%-35s 0x%016lx 0x0 + %lu", i, "???", (unsigned long)(uintptr_t)pc, (unsigned long)(uintptr_t)pc);
}
static char **d_backtrace_symbols(void *const *pcs, int n) {
    if (n <= 0) return NULL;
    char line[1024];
    size_t total = (size_t)n * sizeof(char *);
    for (int i = 0; i < n; i++) total += (size_t)frame_line(line, sizeof line, i, pcs[i]) + 1;
    char **out = malloc(total), *w = (char *)(out + n);
    for (int i = 0; i < n; i++) { int l = frame_line(w, sizeof line, i, pcs[i]); out[i] = w; w += l + 1; }
    return out;
}
static void d_backtrace_symbols_fd(void *const *pcs, int n, int fd) {
    char line[1024];
    for (int i = 0; i < n; i++) {
        int l = frame_line(line, sizeof line - 1, i, pcs[i]);
        if (l > (int)sizeof line - 2) l = (int)sizeof line - 2;
        line[l++] = '\n';
        if (write(fd, line, (size_t)l) < 0) break;
    }
}
static void write_crash_report(int sig, siginfo_t *si, ucontext_t *uc, const uintptr_t *pcs, int n);
static int crash_pcs(ucontext_t *uc, uintptr_t *pcs, int max);
static void crash_handler(int sig, siginfo_t *si, void *ctx) {
    ucontext_t *uc = ctx;
    uintptr_t pcs[64]; int n = crash_pcs(uc, pcs, 64);
    write_crash_report(sig, si, uc, pcs, n);
    fprintf(stderr, "\nisim: guest crashed: %s at address %p\n", strsignal(sig), si->si_addr);
    for (int i = 0; i < n; i++) print_frame(i, pcs[i]);
    signal(sig, SIG_DFL);
    raise(sig);
}
/* ---- hang diagnostics: every thread's stack on stderr. isim_dump_all_threads() (the control-FIFO watchdog in
 * host.c), or from outside `kill -s RTMIN+5 PID` (isimtest sends it when a wait times out). A helper thread signals
 * each thread in turn; each prints its own frame-pointer backtrace from its signal handler. Memory is read through a
 * pipe (write(2) fails with EFAULT instead of faulting), so a broken frame chain ends the walk instead of crashing. ---- */
#include <semaphore.h>
#include <dirent.h>
#include <errno.h>
#include <sys/syscall.h>
#include <unwind.h>
ISIM_GUEST_ABI extern _Unwind_Reason_Code isim_unwind_backtrace(_Unwind_Trace_Fn, void *);   /* objc_exc.c: guest images registered */
struct dump_pcs { uintptr_t pc[48]; int n; };
static _Unwind_Reason_Code dump_collect(struct _Unwind_Context *c, void *arg) {
    struct dump_pcs *d = arg;
    if (d->n >= 48) return _URC_END_OF_STACK;
    d->pc[d->n++] = _Unwind_GetIP(c);
    return _URC_NO_REASON;
}
static int dump_sig, dump_pipe[2] = { -1, -1 };
static sem_t dump_sem;
static volatile int dump_ack;
static int safe_word(uintptr_t addr, uintptr_t *out) {
    if (!addr || (addr & 7) || dump_pipe[0] < 0) return 0;
    if (write(dump_pipe[1], (void *)addr, sizeof *out) != (ssize_t)sizeof *out) return 0;
    return read(dump_pipe[0], out, sizeof *out) == (ssize_t)sizeof *out;
}
static void dump_frame(char *buf, size_t cap, int i, uintptr_t pc) {
    d_dl_info di; Dl_info hi;
    if (d_dladdr((void *)pc, &di)) {
        const char *base = strrchr(di.dli_fname, '/');
        snprintf(buf, cap, "  #%-2d 0x%012lx %s`%s + %lu\n", i, (unsigned long)pc, base ? base + 1 : di.dli_fname,
                 di.dli_sname ? di.dli_sname : "?", di.dli_saddr ? (unsigned long)(pc - (uintptr_t)di.dli_saddr) : 0UL);
    } else if (dladdr((void *)pc, &hi) && hi.dli_sname)
        snprintf(buf, cap, "  #%-2d 0x%012lx [host] %s + %lu\n", i, (unsigned long)pc, hi.dli_sname, (unsigned long)(pc - (uintptr_t)hi.dli_saddr));
    else if (hi.dli_fname) {                               /* static function: module + offset (for addr2line) */
        const char *base = strrchr(hi.dli_fname, '/');
        snprintf(buf, cap, "  #%-2d 0x%012lx [host] %s+0x%lx\n", i, (unsigned long)pc, base ? base + 1 : hi.dli_fname, (unsigned long)(pc - (uintptr_t)hi.dli_fbase));
    } else snprintf(buf, cap, "  #%-2d 0x%012lx ?\n", i, (unsigned long)pc);
}
/* a thread's pcs from its signal context: the frame-pointer chain (guest code always keeps frame pointers). No DWARF
   unwinding here: the unwinder takes the dynamic loader's lock, which the interrupted thread may hold (a hang inside
   dlopen would never end). Memory is read through the pipe (safe_word) when `safe` */
static int collect_pcs(ucontext_t *uc, uintptr_t *pcs, int max, int safe) {
    uintptr_t pc = uc->uc_mcontext.gregs[REG_RIP], fp = uc->uc_mcontext.gregs[REG_RBP], sp = uc->uc_mcontext.gregs[REG_RSP], w;
    int n = 0;
    pcs[n++] = pc;
    #define READW(a, o) (safe ? safe_word((a), (o)) : ((a) && !((a) & 7) ? (*(o) = *(uintptr_t *)(a), 1) : 0))
    if (READW(sp, &w) && image_for_address((void *)w) && n < max) pcs[n++] = w;
    for (int i = 0; i < 64 && n < max; i++) {
        uintptr_t next, ret;
        if (!READW(fp, &next) || !READW(fp + 8, &ret) || !ret) break;
        pcs[n++] = ret;
        if (next <= fp) break;
        fp = next;
    }
    #undef READW
    return n;
}
/* the crashing thread's pcs. A crash in guest code: its frame-pointer chain. A crash in the host (isim-runtime and
   the host libraries keep no frame pointers, so the chain would end at frame #0): a DWARF unwind through the signal
   frame, which also covers the guest frames above it (their images are registered with the unwinder); the chain
   when that finds nothing. The return addresses stay as they are (the .ips format and `isim crashlog` expect them). */
static int crash_pcs(ucontext_t *uc, uintptr_t *pcs, int max) {
    uintptr_t pc = uc->uc_mcontext.gregs[REG_RIP];
    if (!image_for_address((void *)pc)) {
        struct dump_pcs d = { .n = 0 };
        isim_unwind_backtrace(dump_collect, &d);
        int first = -1;
        for (int i = 0; i < d.n; i++) if (d.pc[i] == pc || d.pc[i] == pc + 1) { first = i; break; }
        if (first >= 0 && d.n - first > 1) {
            int n = 0;
            pcs[n++] = pc;
            for (int i = first + 1; i < d.n && n < max; i++) pcs[n++] = d.pc[i];
            return n;
        }
    }
    return collect_pcs(uc, pcs, max, dump_pipe[0] >= 0);
}
static volatile int capture_tid, capture_n;
static uintptr_t capture_pcs[64];
static void dump_handler(int sig, siginfo_t *si, void *ctx) {
    int saved = errno;
    if (si->si_pid != getpid()) { sem_post(&dump_sem); errno = saved; return; }     /* from outside: dump everything */
    ucontext_t *uc = ctx;
    int tid = (int)syscall(SYS_gettid);
    if (__atomic_load_n(&capture_tid, __ATOMIC_ACQUIRE) == tid) {   /* isim_sample_thread: just the pcs */
        int n = collect_pcs(uc, capture_pcs, 64, 1);
        __atomic_store_n(&capture_n, n, __ATOMIC_RELEASE);
        errno = saved; return;
    }
    char out[16384], name[32] = "?", path[64]; size_t len = 0;
    snprintf(path, sizeof path, "/proc/self/task/%d/comm", tid);
    int fd = open(path, O_RDONLY);
    if (fd >= 0) { ssize_t n = read(fd, name, sizeof name - 1); name[n > 0 ? n : 0] = 0; if (n > 0 && name[n - 1] == '\n') name[n - 1] = 0; close(fd); }
    len += snprintf(out + len, sizeof out - len, "isim: thread %d (%s)%s\n", tid, name, tid == getpid() ? " [main]" : "");
    uintptr_t pc = uc->uc_mcontext.gregs[REG_RIP], fp = uc->uc_mcontext.gregs[REG_RBP], sp = uc->uc_mcontext.gregs[REG_RSP], w;
    /* DWARF unwind through the signal frame (host libraries have no frame pointers; guest images are registered);
       the frames up to and including the signal trampoline are this handler's own */
    struct dump_pcs d = { .n = 0 };
    isim_unwind_backtrace(dump_collect, &d);
    int first = -1;
    for (int i = 0; i < d.n; i++) if (d.pc[i] == pc || d.pc[i] == pc + 1) { first = i; break; }
    if (first >= 0 && d.n - first > 2) {
        for (int i = first; i < d.n && len < sizeof out - 256; i++) {
            dump_frame(out + len, sizeof out - len, i - first, i == first ? pc : d.pc[i] - 1); len += strlen(out + len);
        }
        goto done;
    }
    dump_frame(out + len, sizeof out - len, 0, pc); len += strlen(out + len);
    if (safe_word(sp, &w) && image_for_address((void *)w)) { dump_frame(out + len, sizeof out - len, 1, w); len += strlen(out + len); }
    for (int i = 2; i < 48 && len < sizeof out - 256; i++) {
        uintptr_t next, ret;
        if (!safe_word(fp, &next) || !safe_word(fp + 8, &ret) || !ret) break;
        dump_frame(out + len, sizeof out - len, i, ret); len += strlen(out + len);
        if (next <= fp) break;
        fp = next;
    }
done:
    for (size_t o = 0; o < len;) { ssize_t n = write(2, out + o, len - o); if (n <= 0) break; o += n; }
    __atomic_store_n(&dump_ack, tid, __ATOMIC_RELEASE);
    errno = saved;
}
static void *dump_thread(void *arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "isim-stackdump");
    int self = (int)syscall(SYS_gettid);
    for (;;) {
        while (sem_wait(&dump_sem) && errno == EINTR) {}
        DIR *d = opendir("/proc/self/task");
        if (!d) continue;
        fprintf(stderr, "isim: ---- thread stacks (pid %d) ----\n", getpid());
        void isim_control_state(void); isim_control_state(); fflush(stderr);
        for (struct dirent *e; (e = readdir(d));) {
            int tid = atoi(e->d_name);
            if (tid <= 0 || tid == self) continue;
            __atomic_store_n(&dump_ack, 0, __ATOMIC_RELEASE);
            if (syscall(SYS_tgkill, getpid(), tid, dump_sig)) continue;
            for (int k = 0; k < 200 && __atomic_load_n(&dump_ack, __ATOMIC_ACQUIRE) != tid; k++) usleep(1000);
            if (__atomic_load_n(&dump_ack, __ATOMIC_ACQUIRE) != tid) fprintf(stderr, "isim: thread %d did not answer (signal blocked?)\n", tid);
        }
        closedir(d);
        fprintf(stderr, "isim: ---- end of thread stacks ----\n"); fflush(stderr);
    }
    return NULL;
}
void isim_dump_all_threads(void) { if (dump_sig) sem_post(&dump_sem); }
static void install_stack_dumper(void) {
    if (getenv("ISIM_NO_STACK_DUMP") || pipe2(dump_pipe, O_CLOEXEC | O_NONBLOCK)) return;
    fcntl(dump_pipe[1], F_SETPIPE_SZ, 4096);
    sem_init(&dump_sem, 0, 0);
    dump_sig = SIGRTMIN + 5;
    struct sigaction sa = { .sa_sigaction = dump_handler, .sa_flags = SA_SIGINFO | SA_RESTART };
    sigemptyset(&sa.sa_mask);
    sigaction(dump_sig, &sa, NULL);
    pthread_t t;
    if (pthread_create(&t, NULL, dump_thread, NULL)) { dump_sig = 0; return; }
    pthread_detach(t);
}

/* one thread's stack (MetricKit hang diagnostics): signal it and take the pcs its handler collects */
ISIM_GUEST_ABI int isim_sample_thread(int tid, uintptr_t *pcs, int max) {
    static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    if (!dump_sig) return 0;
    pthread_mutex_lock(&m);
    __atomic_store_n(&capture_n, -1, __ATOMIC_RELEASE);
    __atomic_store_n(&capture_tid, tid, __ATOMIC_RELEASE);
    int n = 0;
    if (!syscall(SYS_tgkill, getpid(), tid, dump_sig)) {
        for (int k = 0; k < 200 && __atomic_load_n(&capture_n, __ATOMIC_ACQUIRE) < 0; k++) usleep(1000);
        n = __atomic_load_n(&capture_n, __ATOMIC_ACQUIRE);
        if (n < 0) n = 0;
        if (n > max) n = max;
        memcpy(pcs, capture_pcs, (size_t)n * sizeof *pcs);
    }
    __atomic_store_n(&capture_tid, 0, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&m);
    return n;
}
/* a pc: its image's file name, the symbol, the offset into the image (from its Mach-O header) and into the symbol */
int isim_symbolize(uintptr_t pc, char *image, size_t icap, char *sym, size_t scap, uint64_t *image_offset,
                   uint64_t *sym_offset, uint64_t *image_base) {
    d_dl_info di; Dl_info hi;
    image[0] = sym[0] = 0; *image_offset = *sym_offset = *image_base = 0;
    if (d_dladdr((void *)pc, &di)) {
        const char *base = strrchr(di.dli_fname, '/');
        snprintf(image, icap, "%s", base ? base + 1 : di.dli_fname);
        snprintf(sym, scap, "%s", di.dli_sname ? di.dli_sname : "");
        *image_base = (uint64_t)(uintptr_t)di.dli_fbase; *image_offset = pc - (uintptr_t)di.dli_fbase;
        *sym_offset = di.dli_saddr ? pc - (uintptr_t)di.dli_saddr : 0;
        return 1;
    }
    if (dladdr((void *)pc, &hi) && hi.dli_fname) {
        const char *base = strrchr(hi.dli_fname, '/');
        snprintf(image, icap, "%s", base ? base + 1 : hi.dli_fname);
        snprintf(sym, scap, "%s", hi.dli_sname ? hi.dli_sname : "");
        *image_base = (uint64_t)(uintptr_t)hi.dli_fbase; *image_offset = pc - (uintptr_t)hi.dli_fbase;
        *sym_offset = hi.dli_saddr ? pc - (uintptr_t)hi.dli_saddr : 0;
        return 2;
    }
    snprintf(image, icap, "???");
    return 0;
}

/* ---- crash reports: an Apple-style .ips file (a JSON header line, then the JSON report) in
 * $ISIM_DATA/Library/Logs/DiagnosticReports/<Process>-<date>.ips, like the Simulator's crash logs in
 * ~/Library/Logs/DiagnosticReports. Written from the crash signal handler (the process is dying anyway): the
 * exception and termination, the crashed thread's frames symbolized against the images, the guest images (with
 * their LC_UUID), and for an uncaught Objective-C exception its name, reason and backtrace. `isim crashlog` lists
 * and prints them; MetricKit turns them into MXCrashDiagnostic on the app's next launch. ---- */
static char exc_name[256], exc_reason[1024], exc_class[128];
static uintptr_t exc_pcs[64]; static int exc_n;
void isim_crash_set_exception(const char *name, const char *reason, const char *cls, void *frame) {
    snprintf(exc_name, sizeof exc_name, "%s", name ? name : "");
    snprintf(exc_reason, sizeof exc_reason, "%s", reason ? reason : "");
    snprintf(exc_class, sizeof exc_class, "%s", cls ? cls : "");
    uintptr_t fp = (uintptr_t)frame; exc_n = 0;
    for (int i = 0; i < 64 && fp && !(fp & 7); i++) {
        uintptr_t next = ((uintptr_t *)fp)[0], ret = ((uintptr_t *)fp)[1];
        if (!ret) break;
        exc_pcs[exc_n++] = ret;
        if (next <= fp) break;
        fp = next;
    }
}
static char *rep; static size_t rep_len, rep_cap;
static void put(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void put(const char *fmt, ...) {
    if (!rep || rep_len >= rep_cap) return;
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(rep + rep_len, rep_cap - rep_len, fmt, ap);
    va_end(ap);
    if (n > 0) rep_len = rep_len + (size_t)n < rep_cap ? rep_len + (size_t)n : rep_cap;
}
static void put_str(const char *s) {                       /* a JSON string */
    put("\"");
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '"' || *p == '\\') put("\\%c", *p);
        else if (*p == '\n') put("\\n");
        else if (*p < 0x20) put("\\u%04x", *p);
        else put("%c", *p);
    }
    put("\"");
}
static void image_uuid(const struct image *im, char *out) {
    strcpy(out, "00000000-0000-0000-0000-000000000000");
    const uint8_t *lc = im->file + sizeof *im->mh;
    for (uint32_t i = 0; i < im->mh->ncmds; i++, lc += ((const struct load_command *)lc)->cmdsize) {
        if (((const struct load_command *)lc)->cmd != 0x1b) continue;          /* LC_UUID */
        const uint8_t *u = lc + 8;
        sprintf(out, "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", u[0], u[1], u[2], u[3], u[4],
                u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
        return;
    }
}
static void put_frames(const uintptr_t *pcs, int n) {
    put("[");
    for (int i = 0; i < n; i++) {
        int index = -1;
        for (int k = 0; k < nimages; k++) {
            uintptr_t lo = (uintptr_t)images[k]->base;
            if (pcs[i] >= lo && pcs[i] < lo + images[k]->span) { index = k; break; }
        }
        char image[256], sym[256]; uint64_t ioff, soff, base;
        isim_symbolize(pcs[i], image, sizeof image, sym, sizeof sym, &ioff, &soff, &base);
        put("%s{\"imageOffset\":%llu,", i ? "," : "", (unsigned long long)ioff);
        if (sym[0]) { put("\"symbol\":"); put_str(sym); put(",\"symbolLocation\":%llu,", (unsigned long long)soff); }
        if (index >= 0) put("\"imageIndex\":%d}", index);
        else { put("\"imageName\":"); put_str(image); put("}"); }
    }
    put("]");
}
static void write_crash_report(int sig, siginfo_t *si, ucontext_t *uc, const uintptr_t *pcs, int n) {
    static int writing;
    if (writing++ || getenv("ISIM_NO_CRASH_REPORT")) return;
    const char *data = getenv("ISIM_DATA"), *home = getenv("HOME");
    char dir[1024], path[1200];
    if (data && *data) snprintf(dir, sizeof dir, "%s/Library/Logs/DiagnosticReports", data);
    else snprintf(dir, sizeof dir, "%s/.local/share/isim/Library/Logs/DiagnosticReports", home ? home : "/tmp");
    for (char *p = dir + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
    mkdir(dir, 0755);
    const char *exe = isim_main_executable_path(), *proc = exe ? strrchr(exe, '/') : NULL;
    proc = proc ? proc + 1 : exe ? exe : "app";
    struct timeval tv; gettimeofday(&tv, NULL);
    time_t t = tv.tv_sec; struct tm tm; localtime_r(&t, &tm);
    char stamp[64], when[64], tz[16];
    strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", &tm);
    strftime(tz, sizeof tz, "%z", &tm);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
    snprintf(path, sizeof path, "%s/%s-%s.ips", dir, proc, stamp);
    static char buf[256 * 1024]; rep = buf; rep_len = 0; rep_cap = sizeof buf;
    const char *bundle = isim_diag_app(0), *version = isim_diag_app(1), *build = isim_diag_app(2);
    const char *osv = getenv("ISIM_OS_VERSION");
    char incident[40]; unsigned r = (unsigned)tv.tv_usec ^ (unsigned)getpid() * 2654435761u;
    snprintf(incident, sizeof incident, "%08X-%04X-4%03X-8%03X-%08X%04X", r, (unsigned)tv.tv_sec & 0xffff, r & 0xfff,
             (r >> 12) & 0xfff, (unsigned)tv.tv_sec, (unsigned)getpid() & 0xffff);
    const char *type = "EXC_CRASH", *signame = "SIGABRT", *indicator = "Abort trap: 6";
    int exc_type = 10, code = sig;
    switch (sig) {
    case SIGSEGV: type = "EXC_BAD_ACCESS"; signame = "SIGSEGV"; indicator = "Segmentation fault: 11"; exc_type = 1; break;
    case SIGBUS: type = "EXC_BAD_ACCESS"; signame = "SIGBUS"; indicator = "Bus error: 10"; exc_type = 1; break;
    case SIGILL: type = "EXC_BAD_INSTRUCTION"; signame = "SIGILL"; indicator = "Illegal instruction: 4"; exc_type = 2; break;
    case SIGFPE: type = "EXC_ARITHMETIC"; signame = "SIGFPE"; indicator = "Floating point exception: 8"; exc_type = 3; break;
    case SIGTRAP: type = "EXC_BREAKPOINT"; signame = "SIGTRAP"; indicator = "Trace/BPT trap: 5"; exc_type = 6; break;
    }
    /* header line */
    put("{\"app_name\":"); put_str(proc); put(",\"timestamp\":\"%s.%02ld %s\",\"app_version\":", when, (long)(tv.tv_usec / 10000), tz);
    put_str(version); put(",\"build_version\":"); put_str(build); put(",\"bundleID\":"); put_str(bundle);
    put(",\"platform\":7,\"share_with_app_devs\":0,\"is_first_party\":0,\"bug_type\":\"309\",\"os_version\":\"iPhone OS %s (isim)\","
        "\"incident_id\":\"%s\",\"name\":", osv && *osv ? osv : "18.0", incident);
    put_str(proc); put("}\n");
    /* the report */
    put("{\n  \"uptime\" : %.0f,\n  \"procRole\" : \"Foreground\",\n  \"version\" : 2,\n  \"userID\" : %d,\n",
        tv.tv_sec + tv.tv_usec / 1e6 - isim_diag_process_start(), (int)getuid());
    put("  \"modelCode\" : "); put_str(getenv("ISIM_DEVICE") ? getenv("ISIM_DEVICE") : "iphone16pro");
    put(",\n  \"captureTime\" : \"%s.%04ld %s\",\n  \"incident\" : \"%s\",\n  \"pid\" : %d,\n  \"cpuType\" : \"X86-64\",\n",
        when, (long)(tv.tv_usec / 100), tz, incident, getpid());
    put("  \"procName\" : "); put_str(proc); put(",\n  \"procPath\" : "); put_str(exe ? exe : "");
    put(",\n  \"bundleInfo\" : {\"CFBundleShortVersionString\":"); put_str(version); put(",\"CFBundleVersion\":"); put_str(build);
    put(",\"CFBundleIdentifier\":"); put_str(bundle); put("},\n  \"parentProc\" : \"isim\",\n");
    put("  \"osVersion\" : {\"train\":\"iPhone OS %s\",\"build\":\"isim\",\"releaseType\":\"User\"},\n", osv && *osv ? osv : "18.0");
    put("  \"exception\" : {\"codes\":\"0x%016llx, 0x%016llx\",\"rawCodes\":[%d,%llu],\"type\":\"%s\",\"signal\":\"%s\"",
        (unsigned long long)(sig == SIGSEGV || sig == SIGBUS ? 1 : 0), (unsigned long long)(uintptr_t)si->si_addr,
        sig == SIGSEGV || sig == SIGBUS ? 1 : 0, (unsigned long long)(uintptr_t)si->si_addr, type, signame);
    if (sig == SIGSEGV || sig == SIGBUS) put(",\"subtype\":\"KERN_INVALID_ADDRESS at 0x%016llx\"", (unsigned long long)(uintptr_t)si->si_addr);
    put("},\n  \"termination\" : {\"flags\":0,\"code\":%d,\"namespace\":\"SIGNAL\",\"indicator\":\"%s\",\"byProc\":", code, indicator);
    put_str(proc); put(",\"byPid\":%d},\n", getpid());
    put("  \"isimExceptionType\" : %d,\n", exc_type);
    if (exc_name[0]) {
        put("  \"asi\" : {\"CoreFoundation\":[");
        char line[1600]; snprintf(line, sizeof line, "*** Terminating app due to uncaught exception '%s', reason: '%s'", exc_name, exc_reason);
        put_str(line); put("]},\n  \"exceptionReason\" : {\"name\":"); put_str(exc_name); put(",\"reason\":"); put_str(exc_reason);
        put(",\"className\":"); put_str(exc_class[0] ? exc_class : "NSException"); put("},\n");
        put("  \"lastExceptionBacktrace\" : "); put_frames(exc_pcs, exc_n); put(",\n");
    }
    (void)uc;
    put("  \"faultingThread\" : 0,\n  \"threads\" : [{\"triggered\":true,\"id\":%ld,%s\"frames\":", (long)syscall(SYS_gettid),
        syscall(SYS_gettid) == getpid() ? "\"queue\":\"com.apple.main-thread\"," : "");
    put_frames(pcs, n);
    put("}],\n  \"usedImages\" : [");
    for (int k = 0; k < nimages; k++) {
        char uuid[40]; image_uuid(images[k], uuid);
        const char *b = strrchr(images[k]->path, '/');
        put("%s\n    {\"source\":\"P\",\"arch\":\"x86_64\",\"base\":%llu,\"size\":%llu,\"uuid\":\"%s\",\"path\":", k ? "," : "",
            (unsigned long long)(uintptr_t)images[k]->base, (unsigned long long)images[k]->span, uuid);
        put_str(images[k]->path); put(",\"name\":"); put_str(b ? b + 1 : images[k]->path); put("}");
    }
    put("\n  ]\n}\n");
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        for (size_t o = 0; o < rep_len;) { ssize_t w = write(fd, rep + o, rep_len - o); if (w <= 0) break; o += (size_t)w; }
        close(fd);
        fprintf(stderr, "isim: crash report written to %s\n", path);
    }
}

/* a crash report from here (the uncaught-exception path, which aborts with the default SIGABRT action) */
void isim_write_crash_report_here(int sig) {
    ucontext_t uc; getcontext(&uc);
    siginfo_t si; memset(&si, 0, sizeof si); si.si_signo = sig;
    /* the frames above this one: a DWARF unwind (the uncaught-exception path runs in the host, which keeps no frame
       pointers), else the frame-pointer chain */
    struct dump_pcs d = { .n = 0 };
    isim_unwind_backtrace(dump_collect, &d);
    uintptr_t pcs[64]; int n = 0;
    for (int i = 1; i < d.n && n < 64; i++) pcs[n++] = d.pc[i];
    if (n < 2) n = collect_pcs(&uc, pcs, 64, dump_pipe[0] >= 0);
    write_crash_report(sig, &si, &uc, pcs, n);
}

static void install_crash_handler(void) {
    install_stack_dumper();
    if (getenv("ISIM_NO_CRASH_HANDLER")) return;
    static char altstack[64 * 1024];
    stack_t ss = { .ss_sp = altstack, .ss_size = sizeof altstack };
    sigaltstack(&ss, NULL);
    struct sigaction sa = { .sa_sigaction = crash_handler, .sa_flags = SA_SIGINFO | SA_ONSTACK };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL); sigaction(SIGILL, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL); sigaction(SIGTRAP, &sa, NULL); sigaction(SIGABRT, &sa, NULL);
}

#define D(n, f) { n, (void *)f, "isim" }
static const struct shim dyld_table[] = {
    D("__dyld_image_count", d_dyld_image_count), D("__dyld_get_image_header", d_dyld_get_image_header),
    D("__dyld_get_image_vmaddr_slide", d_dyld_get_image_vmaddr_slide), D("__dyld_get_image_name", d_dyld_get_image_name),
    D("__dyld_register_func_for_add_image", d_dyld_register_func_for_add_image),
    D("__dyld_register_func_for_remove_image", d_dyld_register_func_for_remove_image),
    D("__dyld_is_objc_constant", d_dyld_is_objc_constant), D("_dyld_image_path_containing_address", d_dyld_image_path_containing_address),
    D("__dyld_is_memory_immutable", d_dyld_is_memory_immutable), D("_getsectiondata", d_getsectiondata),
    D("_dlsym", d_dlsym), D("_dlopen", d_dlopen), D("_dlclose", d_dlclose), D("_dlerror", d_dlerror), D("_dladdr", d_dladdr),
    D("_dlopen_preflight", d_dlopen_preflight), D("_backtrace", d_backtrace), D("_backtrace_symbols", d_backtrace_symbols),
    D("_backtrace_symbols_fd", d_backtrace_symbols_fd),
};
static const struct host_lib host_dyld = { NULL, dyld_table, sizeof dyld_table / sizeof *dyld_table, NULL };

static void protect_image(const struct image *im) {
    for (int i = 0; i < im->nsegs; i++) {
        const struct segment_command_64 *s = im->segs[i];
        if (is_mapped_seg(s) && mprotect((void *)(uintptr_t)(s->vmaddr + im->slide), s->vmsize, prot_of(s->initprot)) != 0)
            isim_fatal("%s: mprotect %.16s failed: %s", im->path, s->segname, strerror(errno));
    }
}

static void link_new_images(int first, int gargc, char **gargv) {
    for (int i = first; i < nimages; i++) {
        struct image *im = images[i];
        if (im->chained) do_chained(im);
        if (im->dyld_info) {
            const struct dyld_info_command *d = im->dyld_info;
            do_rebase(im, im->file + d->rebase_off, im->file + d->rebase_off + d->rebase_size);
            do_bind(im, im->file + d->bind_off, im->file + d->bind_off + d->bind_size, 0);
            do_bind(im, im->file + d->lazy_bind_off, im->file + d->lazy_bind_off + d->lazy_bind_size, 1);
        }
    }
    for (int i = first; i < nimages; i++) setup_tlv(images[i]);
    /* dependencies are mapped after the image that needs them: reverse order = dependencies first */
    int n = nimages - first;
    struct image *order[MAX_IMAGES]; struct objc_image *oimgs = calloc(n ? n : 1, sizeof *oimgs);
    for (int i = 0; i < n; i++) order[i] = images[nimages - 1 - i];
    for (int i = 0; i < n; i++) { oimgs[i] = (struct objc_image){ order[i]->path, img_find_section, order[i] }; objc_rt_map_image(&oimgs[i]); }
    for (int i = 0; i < n; i++) protect_image(order[i]);
    for (int i = 0; i < n; i++) for (int c = 0; c < nadd_cbs; c++) add_cbs[c](order[i]->base, (intptr_t)order[i]->slide);
    char *apple[] = { NULL };
    char *noargv[] = { NULL };
    for (int i = 0; i < n; i++) objc_rt_load_image(&oimgs[i]);
    for (int i = 0; i < n; i++) run_initializers(order[i], gargc, gargv ? gargv : noargv, environ, apple);
    /* the objc image records must outlive the call (the runtime keeps pointers) */
}

int main(int argc, char **argv, char **envp) {
    /* apps' output reaches log readers (tests, `isim run | ...`) line by line, not only when the buffer fills or at exit */
    if (!isatty(1)) setvbuf(stdout, NULL, _IOLBF, 0);
    /* TZ always exists, before any thread starts: ":/etc/localtime" is the host zone, the same as no TZ. Time zone
       code switches TZ from any thread (NSTimeZone offsets, Settings), and adding or removing a variable reallocates
       environ under threads that walk it (SDL's audio init copies it); replacing an existing value does not
       (issue #437) */
    if (!getenv("TZ")) setenv("TZ", ":/etc/localtime", 1);
    int ai = 1;
    sysroot = getenv("ISIM_ROOT");
    while (ai < argc && argv[ai][0] == '-') {
        if (!strcmp(argv[ai], "-v")) { isim_verbose = 1; ai++; }
        else if (!strcmp(argv[ai], "--root") && ai + 1 < argc) { sysroot = argv[ai + 1]; ai += 2; }
        else if (!strcmp(argv[ai], "--print-exports") && ai + 1 < argc) { print_exports(argv[ai + 1]); return 0; }
        else if (!strcmp(argv[ai], "--list-devices")) { extern void isim_list_devices(void); isim_list_devices(); return 0; }
        else if (!strcmp(argv[ai], "--os-check")) {          /* validate ISIM_DEVICE + ISIM_OS_VERSION/ISIM_OS_DEFAULT, print the version */
            extern int isim_os_select(void); int r = isim_os_select(); if (!r) printf("%s\n", getenv("ISIM_OS_VERSION")); return r;
        }
        else if (!strcmp(argv[ai], "--shell") && ai + 2 < argc) {
            /* --shell <home screen .app> <its executable> [--open <App.app> <its executable> [args...]]:
               run the isim shell (each app is a child process), optionally opening an app at boot */
            extern int isim_shell_main(const char *self, const char *root, const char *bundle, const char *exe, char **open);
            if (!sysroot) sysroot = default_root();
            char *rr = realpath(sysroot, NULL); if (rr) sysroot = rr;
            setenv("ISIM_ROOT", sysroot, 1);
            char self[PATH_MAX]; if (isim_self_path(self, sizeof self) <= 0) self[0] = 0;
            char **open = ai + 5 < argc && !strcmp(argv[ai + 3], "--open") ? argv + ai + 4 : NULL;
            extern int isim_os_select(void); if (isim_os_select()) return 2;
            install_stack_dumper();       /* the shell answers SIGRTMIN+5 too (a test's timeout) instead of dying of it */
            return isim_shell_main(self, sysroot, argv[ai + 1], argv[ai + 2], open);
        }
        else break;
    }
    if (ai >= argc) {
        fprintf(stderr, "usage: isim-runtime [-v] [--root SDKROOT] <ios-simulator-executable> [args...]\n"
                        "       isim-runtime --print-exports <host-install-name>\n");
        return 2;
    }
    if (!sysroot) sysroot = default_root();
    char *rr = realpath(sysroot, NULL); if (rr) sysroot = rr;
    setenv("ISIM_ROOT", sysroot, 1);             /* the SDK root, for frameworks' data files (MapKit's land shapes) */

    { extern int isim_os_select(void); if (isim_os_select()) return 2; }   /* the iOS version this run reports (host.c) */
    if (!load_image(argv[ai], MH_EXECUTE)) isim_fatal("cannot open %s", argv[ai]);
    if (!main_image->entry) isim_fatal("%s: no LC_MAIN", main_image->path);

    install_crash_handler();
    libsystem_init(argc - ai, argv + ai);
    for (int i = 0; i < nimages; i++) {
        struct image *im = images[i];
        if (im->chained) do_chained(im);
        if (im->dyld_info) {
            const struct dyld_info_command *d = im->dyld_info;
            do_rebase(im, im->file + d->rebase_off, im->file + d->rebase_off + d->rebase_size);
            do_bind(im, im->file + d->bind_off, im->file + d->bind_off + d->bind_size, 0);
            do_bind(im, im->file + d->lazy_bind_off, im->file + d->lazy_bind_off + d->lazy_bind_size, 1);
        }
    }

    for (int i = 0; i < nimages; i++) setup_tlv(images[i]);   /* after fixups (descriptors' offsets are final) */

    struct image *order[MAX_IMAGES]; int n = 0; int visiting[MAX_IMAGES] = {0};
    order_images(main_image, order, &n, visiting);
    struct objc_image oimgs[MAX_IMAGES];
    for (int i = 0; i < n; i++) {
        oimgs[i] = (struct objc_image){ order[i]->path, img_find_section, order[i] };
        objc_rt_map_image(&oimgs[i]);
    }
    for (int i = 0; i < n; i++) protect_image(order[i]);
    if (unresolved_count) fprintf(stderr, "isim: %d unresolved symbol(s); calling them aborts\n", unresolved_count);

    char exec_path[PATH_MAX + 32]; snprintf(exec_path, sizeof exec_path, "executable_path=%s", main_image->path);
    char *apple[] = { exec_path, NULL };
    char **gargv = argv + ai; int gargc = argc - ai;
    for (int i = 0; i < n; i++) objc_rt_load_image(&oimgs[i]);
    for (int i = 0; i < n; i++) run_initializers(order[i], gargc, gargv, envp, apple);

    objc_rt_audit();                                     /* ISIM_OBJC_AUDIT=1 */
    int (*guest_main)(int, char **, char **, char **) = (void *)(main_image->base + main_image->entry->entryoff);
    exit(guest_main(gargc, gargv, envp, apple));
}
