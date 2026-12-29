/* The library itself is what safe code trusts, so all of it is unsafe. */
#define _GNU_SOURCE /* MAP_ANONYMOUS, madvise */
#ifdef __MINGW32__
#define __USE_MINGW_ANSI_STDIO 1 /* a vsnprintf that says how much it needs */
#endif
#include "cbelt.h"
#include "cbelt_lib.h"

#define CBELT_UNSAFE "cbelt's own base: raw memory underneath the safe interface"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__EMSCRIPTEN__) || defined(__wasm__)
#define CBELT_WEB 1
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#else
#error "cbelt: Linux, macOS, Windows and WebAssembly for now"
#endif

#ifdef CBELT_ASAN
#include <sanitizer/asan_interface.h>
#define Poison(p, n)   __asan_poison_memory_region((p), (n))
#define Unpoison(p, n) __asan_unpoison_memory_region((p), (n))
#define ARENA_GAP      16
#else
#define Poison(p, n)   ((void)(p), (void)(n))
#define Unpoison(p, n) ((void)(p), (void)(n))
#define ARENA_GAP      0
#endif

#ifdef CBELT_FILL
#define IS_FILLED 1
#else
#define IS_FILLED 0
#endif

#define AlignUpPow2(x, p) (((x) + ((p) - 1)) & ~((usize)(p) - 1))
#define IsPow2(x)         ((x) != 0 && ((x) & ((x) - 1)) == 0)
#define Unlikely(x)       __builtin_expect(!!(x), 0)

/* ---- ending ---- */

static CbeltDieHook *g_die_hook;

void CbeltSetDieHook(CbeltDieHook *hook) {
    g_die_hook = hook;
}

_Noreturn void CbeltDie(char const *msg) {
    CbeltDieHook *hook = g_die_hook;
    g_die_hook = 0; /* a hook that dies doesn't come back here */
    if (hook)
        hook(msg);
    fprintf(stderr, "cbelt: %s\n", msg);
    abort();
}

/* malloc takes a size_t, which is 32 bits on the web */
static size_t memory_size(usize size) {
    if ((size_t)size != size)
        CbeltDie("more memory than there can be");
    return (size_t)size;
}

/* ---- the system's memory ----
 * os_reserve gives room, os_back makes it memory, from a place that is a multiple of
 * 64 KB. New memory is zero, and so is what os_give_back took, when it is had again. */

#ifdef CBELT_WEB

/* A page has 4 GB in all, and no room without memory behind it. So all arenas come from
 * malloc, and a big one is cut to a size a page can afford: what is cut is had in full,
 * used or not. Another cut: -D'ARENA_CUT(cap)=...' */
#ifndef ARENA_CUT
#define ARENA_CUT(cap) ((cap) <= MB(64) ? (cap) : Clamp(MB(32), (cap) / 128, MB(384)))
#endif
#ifndef SCRATCH_RESERVE
#define SCRATCH_RESERVE MB(64)
#endif
#define ARENA_SMALL (~(usize)0) /* up to this much room an arena is from malloc: all */

#define OS_BACK_STEP MB(1) /* nothing is ever backed: these are not reached */

static void *os_reserve(usize size) {
    (void)size;
    return 0;
}
static void os_back(void *at, usize size) {
    (void)at, (void)size;
}
static b32 os_give_back(void *at, usize size) {
    (void)at, (void)size;
    return 0;
}
static void os_release(void *mem, usize size) {
    (void)mem, (void)size;
}

#elif defined(_WIN32)

#define OS_BACK_STEP MB(1)

static void *os_reserve(usize size) {
    return VirtualAlloc(0, size, MEM_RESERVE, PAGE_NOACCESS);
}
static void os_back(void *at, usize size) {
    if (!VirtualAlloc(at, size, MEM_COMMIT, PAGE_READWRITE))
        CbeltDie("out of memory");
}
static b32 os_give_back(void *at, usize size) {
    return VirtualFree(at, size, MEM_DECOMMIT) != 0;
}
static void os_release(void *mem, usize size) {
    (void)size;
    VirtualFree(mem, 0, MEM_RELEASE);
}

#else

#define OS_BACK_STEP MB(1)

static void *os_map(void *at, usize size, int may, int more) {
    int flags = MAP_PRIVATE | MAP_ANONYMOUS | more;
#ifdef MAP_NORESERVE
    flags |= MAP_NORESERVE;
#endif
    void *mem = mmap(at, size, may, flags, -1, 0);
    return mem == MAP_FAILED ? 0 : mem;
}
static void *os_reserve(usize size) {
    return os_map(0, size, PROT_NONE, 0);
}
/* Bit by bit: a system that doesn't overcommit (vm.overcommit_memory = 2) counts all that may
 * be written to, touched or not, and would refuse an arena of some GB */
static void os_back(void *at, usize size) {
    if (mprotect(at, size, PROT_READ | PROT_WRITE))
        CbeltDie("out of memory");
}
/* what is given back can still be read and written, so `backed` stays as it is */
static b32 os_give_back(void *at, usize size) {
#ifdef __linux__
    return madvise(at, size, MADV_DONTNEED) == 0;
#else
    return os_map(at, size, PROT_READ | PROT_WRITE, MAP_FIXED) != 0; /* new pages in the place of the old ones */
#endif
}
static void os_release(void *mem, usize size) {
    munmap(mem, size);
}

#endif

/* ---- arenas ---- */

#define ARENA_HEADER  64
#define SCRATCH_COUNT 2
#ifndef SCRATCH_RESERVE
/* Reserved, not used: the system backs only what is touched. Each thread has up to two. More:
 * build this file with -D'SCRATCH_RESERVE=GB(4)' */
#define SCRATCH_RESERVE GB(1)
#endif
#ifndef ARENA_CUT
#define ARENA_CUT(cap) (cap)
#endif
/* what an arena held for a while goes back to the system, but for this much */
#define ARENA_GIVE_BACK MB(4)

_Static_assert(sizeof(Arena) <= ARENA_HEADER, "an arena's header fits before its memory");

static _Thread_local Arena *g_scratch[SCRATCH_COUNT];

/* Up to this much room an arena is one block from malloc: the system is slow to ask */
#ifndef ARENA_SMALL
#define ARENA_SMALL KB(64)
#endif

/* Bigger ones that were released, for whoever wants one next, in any thread. Not with
 * ASan: there, what is used after its release is to be noticed */
#define SPARE_COUNT  8
#define SPARE_MAPPED MB(16)  /* at least, so that one fits another's use */
#define SPARE_USED   KB(256) /* what one may keep of the system's memory */
static Arena *g_spare[SPARE_COUNT];

/* from malloc, to 16 bytes */
static void *aligned_block(usize size) {
#ifdef CBELT_WEB
    void *mem = aligned_alloc(16, memory_size(AlignUpPow2(size, (usize)16)));
#else
    void *mem = malloc(size);
#endif
    if (!mem)
        CbeltDie("out of memory");
    return mem;
}

static b32 spare_put(Arena *arena) {
    for (u32 i = 0; i < SPARE_COUNT; i++) {
        Arena *none = 0;
        if (!__atomic_load_n(&g_spare[i], __ATOMIC_RELAXED) &&
            __atomic_compare_exchange_n(&g_spare[i], &none, arena, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
            return 1;
    }
    return 0;
}

static Arena *spare_take(usize total) {
    for (u32 i = 0; i < SPARE_COUNT; i++) {
        if (!__atomic_load_n(&g_spare[i], __ATOMIC_RELAXED))
            continue;
        Arena *arena = __atomic_exchange_n(&g_spare[i], 0, __ATOMIC_ACQUIRE);
        if (arena && arena->mapped >= total)
            return arena;
        if (arena && !spare_put(arena))
            os_release(arena, arena->mapped);
    }
    return 0;
}

/* whole pages above `keep` go back to the system, and read as zero again */
static void arena_give_back(Arena *arena, usize keep) {
    /* offsets from the block's start, which is page aligned; 64K: no page is bigger */
    usize from = AlignUpPow2(ARENA_HEADER + keep, (usize)KB(64));
    usize to = Min(AlignUpPow2(ARENA_HEADER + arena->peak, (usize)KB(64)), arena->mapped);
    if (to <= from || !os_give_back((u8 *)arena + from, to - from))
        return;
    arena->peak = from - ARENA_HEADER;
#ifdef _WIN32
    /* what was backed above `to` was never touched, and goes, too: so one number says it */
    if (arena->backed > to)
        os_give_back((u8 *)arena + to, arena->backed - to);
    arena->backed = from;
    arena->ready = Min(arena->ready, from - ARENA_HEADER);
#endif
}

/* memory for all up to `end`, an offset from the base */
static void arena_back(Arena *arena, usize end) {
    usize want = AlignUpPow2(ARENA_HEADER + end, (usize)KB(64));
    usize step = Max(OS_BACK_STEP, arena->backed / 8); /* a big one asks less often */
    if (want - arena->backed < step)
        want = AlignUpPow2(arena->backed + step, (usize)KB(64));
    want = Min(want, arena->mapped);
    os_back((u8 *)arena + arena->backed, want - arena->backed);
    arena->backed = want;
    arena->ready = Min(want - ARENA_HEADER, arena->cap);
}

static Arena *arena_make(usize cap) {
    usize total;
    if (__builtin_add_overflow(cap, (usize)ARENA_HEADER, &total) || total > (usize)1 << 62)
        CbeltDie("an arena too big to reserve");
    Arena *arena = 0;
    if (cap <= ARENA_SMALL) {
        arena = aligned_block(total);
        arena->mapped = arena->backed = 0;
        arena->peak = cap; /* who knows what is in it */
    } else {
        arena = spare_take(total);
    }
    if (!arena) {
        usize mapped = SPARE_MAPPED;
        while (mapped < cap)
            mapped *= 2;
        mapped += KB(64); /* for the header: with it inside, room for 8 GB would take 16 */
        arena = os_reserve(mapped);
        if (!arena)
            CbeltDie("could not reserve memory for an arena");
        usize first = Min(OS_BACK_STEP, mapped);
        os_back(arena, first);
        arena->mapped = mapped;
        arena->backed = first;
        arena->peak = 0;
    }
    arena->base = (u8 *)arena + ARENA_HEADER;
    arena->pos = 0;
    arena->cap = cap;
    arena->ready = arena->mapped ? Min(arena->backed - ARENA_HEADER, cap) : cap;
    /* only the start: shadow for gigabytes would be slow to fill. The rest is
     * poisoned a piece at a time, ahead of the pushes (arena_push) */
    Poison(arena->base, Min(cap, (usize)KB(64)));
    return arena;
}

Arena *ArenaAlloc(usize cap) {
    return arena_make(ARENA_CUT(cap));
}

Arena *ArenaForever(usize cap) {
    return ArenaAlloc(cap);
}

void ArenaRelease(Arena *arena) {
    Unpoison(arena->base, Min(arena->cap, arena->peak + KB(64)));
    if (!arena->mapped) {
        free(arena);
        return;
    }
    arena->peak = Max(arena->peak, arena->pos);
    if (!ARENA_GAP) {
        arena_give_back(arena, SPARE_USED);
        if (arena->peak <= SPARE_USED + KB(64) && spare_put(arena))
            return;
    }
    os_release(arena, arena->mapped);
}

static void *arena_push(Arena *arena, usize size, usize align, usize gap) {
    Assert(IsPow2(align) && align <= 4096);
    if (ARENA_GAP && gap)
        align = Max(align, (usize)8); /* ASan's grain */
    usize at = (usize)(arena->base + arena->pos);
    usize pad = AlignUpPow2(at, align) - at;
    usize left = arena->cap - arena->pos;
    if (Unlikely(pad > left || size > left - pad))
        CbeltDie(arena == g_scratch[0] || arena == g_scratch[1]
                     ? "scratch is full: build cbelt.c with a larger SCRATCH_RESERVE"
                     : "arena out of reserve");
    usize start = arena->pos + pad;
    usize end = start + size;
    usize next = end + Min(gap, arena->cap - end);
    if (Unlikely(next > arena->ready))
        arena_back(arena, next);
    u8 *mem = arena->base + start;
    Unpoison(mem, size);
#ifdef CBELT_FILL
    memset(mem, CBELT_FILL, size);
#endif
    Poison(arena->base + end, Min(gap + KB(64), arena->cap - end));
    arena->pos = next;
    if (ARENA_GAP && next > arena->peak)
        arena->peak = next; /* how far the poison goes. Without ASan it moves when pos goes back */
    return mem;
}

void *ArenaPushAlignedNoZero(Arena *arena, usize size, usize align) {
    return arena_push(arena, size, align, ARENA_GAP);
}

void *ArenaPushNoZero(Arena *arena, usize size) {
    return arena_push(arena, size, 8, ARENA_GAP);
}

void *ArenaPush(Arena *arena, usize size) {
    void *mem = ArenaPushNoZero(arena, size);
    CbeltZeroUsed(arena, mem, size);
    return mem;
}

void *ArenaPushPackedNoZero(Arena *arena, usize size, usize align) {
    return arena_push(arena, size, align, 0);
}

void *CbeltPushSlow(Arena *arena, usize elem, usize count, usize align) {
    usize size;
    if (Unlikely(__builtin_mul_overflow(elem, count, &size)))
        CbeltDie("an array too big for any arena");
    return ArenaPushAlignedNoZero(arena, size, Max(align, (usize)8));
}

b32 CbeltHasRoom(Arena const *arena, usize elem, usize count, usize align) {
    usize size, to = Max(align, (usize)8);
    if (__builtin_mul_overflow(elem, count, &size))
        return 0;
    usize at = (usize)(arena->base + arena->pos);
    usize pad = AlignUpPow2(at, to) - at;
    usize left = arena->cap - arena->pos;
    return pad <= left && size <= left - pad;
}

/* mem was just pushed: what of it was written to before is zeroed */
void CbeltZeroUsed(Arena *arena, void *mem, usize size) {
    usize start = (usize)((u8 *)mem - arena->base);
    if (ARENA_GAP || IS_FILLED)
        MemZero(mem, size);
    else if (start < arena->peak)
        MemZero(mem, Min(size, arena->peak - start));
}

void ArenaPopTo(Arena *arena, usize pos) {
    Assert(pos <= arena->pos);
    Poison(arena->base + pos, arena->pos - pos);
    arena->peak = Max(arena->peak, arena->pos);
    arena->pos = pos;
    /* with ASan, peak says how far the poison goes */
    if (!ARENA_GAP && arena->mapped && arena->peak - pos >= ARENA_GIVE_BACK)
        arena_give_back(arena, pos + ARENA_GIVE_BACK);
}

void ArenaClear(Arena *arena) {
    ArenaPopTo(arena, 0);
}

usize ArenaPos(Arena *arena) {
    return arena->pos;
}

ArenaTemp ArenaTempBegin(Arena *arena) {
    return (ArenaTemp){ .arena = arena, .pos = arena->pos };
}

void ArenaTempEnd(ArenaTemp temp) {
    ArenaPopTo(temp.arena, temp.pos);
}

ArenaTemp ScratchGet(Arena **conflict, u32 count) {
    for (u32 i = 0; i < SCRATCH_COUNT; i++) {
        if (!g_scratch[i])
            g_scratch[i] = arena_make(SCRATCH_RESERVE); /* as big as it says: not cut */
        b32 blocked = 0;
        for (u32 j = 0; j < count; j++)
            blocked |= conflict[j] == g_scratch[i];
        if (!blocked)
            return ArenaTempBegin(g_scratch[i]);
    }
    CbeltDie("no scratch arena free of conflicts");
}

void ScratchThreadFree(void) {
    for (u32 i = 0; i < SCRATCH_COUNT; i++) {
        if (g_scratch[i])
            ArenaRelease(g_scratch[i]);
        g_scratch[i] = 0;
    }
}

/* ---- the heap ---- */

void *CbeltHeapNew(usize size) {
    void *p = calloc(1, memory_size(size));
    if (!p)
        CbeltDie("out of memory");
    return p;
}

void HeapRelease(void *p) {
    free(p);
}

void *CbeltHeapGrow(void *v, usize elem, usize *cap) {
    usize more = *cap ? *cap * 2 : 8, size;
    if (more < *cap || __builtin_mul_overflow(more, elem, &size))
        CbeltDie("an array too big for the heap");
    void *grown = realloc(v, memory_size(size));
    if (!grown)
        CbeltDie("out of memory");
    *cap = more;
    return grown;
}

/* ---- strings ---- */

static b32 is_space(u8 c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

String8 Str8C(char const *cstr) {
    usize len = 0;
    while (cstr[len])
        len++;
    return Str8((u8 *)cstr, len);
}

String8 Str8Range(u8 *first, u8 *opl) {
    Assert(opl >= first);
    return Str8(first, (usize)(opl - first));
}

String8 Str8Prefix(String8 s, usize n) {
    return Str8(s.str, Min(n, s.size));
}
String8 Str8Suffix(String8 s, usize n) {
    n = Min(n, s.size);
    return Str8(s.str + s.size - n, n);
}
String8 Str8Skip(String8 s, usize n) {
    n = Min(n, s.size);
    return Str8(s.str + n, s.size - n);
}
String8 Str8Chop(String8 s, usize n) {
    n = Min(n, s.size);
    return Str8(s.str, s.size - n);
}

String8 Str8Substr(String8 s, usize lo, usize hi) {
    lo = Min(lo, s.size);
    hi = Min(hi, s.size);
    if (hi <= lo)
        return Str8(s.str, 0);
    return Str8(s.str + lo, hi - lo);
}

String8 Str8Trim(String8 s) {
    while (s.size > 0 && is_space(s.str[0])) {
        s.str++;
        s.size--;
    }
    while (s.size > 0 && is_space(s.str[s.size - 1])) {
        s.size--;
    }
    return s;
}

usize Str8FindByte(String8 s, u8 byte) {
    if (!s.size)
        return STR8_NOT_FOUND;
    u8 const *at = (u8 const *)memchr(s.str, byte, s.size);
    return at ? (usize)(at - s.str) : STR8_NOT_FOUND;
}

usize Str8FindByteRev(String8 s, u8 byte) {
    for (usize i = s.size; i > 0; i--)
        if (s.str[i - 1] == byte)
            return i - 1;
    return STR8_NOT_FOUND;
}

usize Str8FindSubstr(String8 hay, String8 needle) {
    if (needle.size == 0)
        return 0;
    if (needle.size > hay.size)
        return STR8_NOT_FOUND;
    /* where the first byte is, then whether the rest follows */
    usize at = 0, limit = hay.size - needle.size;
    while (at <= limit) {
        u8 const *p = (u8 const *)memchr(hay.str + at, needle.str[0], limit - at + 1);
        if (!p)
            break;
        at = (usize)(p - hay.str);
        if (MemMatch(hay.str + at, needle.str, needle.size))
            return at;
        at++;
    }
    return STR8_NOT_FOUND;
}

b32 Str8Match(String8 a, String8 b) {
    return a.size == b.size && (!a.size || MemMatch(a.str, b.str, a.size));
}

b32 Str8HasPrefix(String8 s, String8 prefix) {
    return prefix.size <= s.size && (!prefix.size || MemMatch(s.str, prefix.str, prefix.size));
}

i32 Str8Cmp(String8 a, String8 b) {
    usize n = Min(a.size, b.size);
    i32 c = n ? memcmp(a.str, b.str, n) : 0;
    if (c)
        return c;
    return (a.size > b.size) - (a.size < b.size);
}

/* Eight bytes at a time, mixed well enough that strings differing in one
 * letter land apart. */
u64 Str8Hash(String8 s) {
    u64 h = 0x9e3779b97f4a7c15ull ^ s.size;
    usize i = 0;
    for (; i + 8 <= s.size; i += 8) {
        u64 w;
        MemCopy(&w, s.str + i, 8);
        h = (h ^ w) * 0xff51afd7ed558ccdull;
        h ^= h >> 32;
    }
    u64 w = 0;
    for (usize k = 0; i + k < s.size; k++)
        w |= (u64)s.str[i + k] << (8 * k);
    h = (h ^ w) * 0xc4ceb9fe1a85ec53ull;
    return h ^ (h >> 29);
}

String8 Str8Eat(String8 *s, u8 sep) {
    usize at = Str8FindByte(*s, sep);
    String8 head;
    if (at == STR8_NOT_FOUND) {
        head = *s;
        *s = Str8(s->str + s->size, 0);
    } else {
        head = Str8Prefix(*s, at);
        *s = Str8Skip(*s, at + 1);
    }
    return head;
}

void Str8ListPush(Arena *arena, String8List *list, String8 str) {
    String8Node *node = PushStruct(arena, String8Node);
    node->string = str;
    if (list->last)
        list->last->next = node;
    else
        list->first = node;
    list->last = node;
    list->node_count++;
    list->total_size += str.size;
}

static String8 str8_fv(Arena *arena, char const *fmt, va_list args) {
    if (!fmt)
        return Str8(0, 0);
    va_list copy;
    va_copy(copy, args);
    char probe[1];
    int need = vsnprintf(probe, sizeof(probe), fmt, copy);
    va_end(copy);
    Assert(need >= 0);
    u8 *buf = (u8 *)ArenaPushAlignedNoZero(arena, (usize)need + 1, 1);
    vsnprintf((char *)buf, (usize)need + 1, fmt, args);
    return Str8(buf, (usize)need);
}

String8 Str8F(Arena *arena, char const *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    String8 s = str8_fv(arena, fmt, args);
    va_end(args);
    return s;
}

void Str8ListPushF(Arena *arena, String8List *list, char const *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    String8 s = str8_fv(arena, fmt, args);
    va_end(args);
    Str8ListPush(arena, list, s);
}

String8 Str8ListJoin(Arena *arena, String8List *list, String8 sep) {
    /* from the nodes themselves: a list changed by hand may have its total wrong */
    usize total = 0;
    b32 over = 0;
    for (String8Node *n = list->first; n; n = n->next) {
        over |= __builtin_add_overflow(total, n->string.size, &total);
        if (n->next)
            over |= __builtin_add_overflow(total, sep.size, &total);
    }
    if (over || total + 1 == 0)
        CbeltDie("a string too big to join");
    u8 *buf = (u8 *)ArenaPushAlignedNoZero(arena, total + 1, 1);
    u8 *cur = buf;
    for (String8Node *n = list->first; n; n = n->next) {
        if (n->string.size)
            MemCopy(cur, n->string.str, n->string.size);
        cur += n->string.size;
        if (n->next && sep.size) {
            MemCopy(cur, sep.str, sep.size);
            cur += sep.size;
        }
    }
    *cur = 0;
    return Str8(buf, total);
}

String8 Str8Cat2(Arena *arena, String8 a, String8 b) {
    return Str8Cat3(arena, a, b, Str8(0, 0));
}

String8 Str8Cat3(Arena *arena, String8 a, String8 b, String8 c) {
    usize total;
    if (__builtin_add_overflow(a.size, b.size, &total) || __builtin_add_overflow(total, c.size, &total) ||
        total + 1 == 0)
        CbeltDie("a string too big to build");
    u8 *buf = (u8 *)ArenaPushAlignedNoZero(arena, total + 1, 1);
    if (a.size)
        MemCopy(buf, a.str, a.size);
    if (b.size)
        MemCopy(buf + a.size, b.str, b.size);
    if (c.size)
        MemCopy(buf + a.size + b.size, c.str, c.size);
    buf[total] = 0;
    return Str8(buf, total);
}

String8 Str8Copy(Arena *arena, String8 s) {
    return Str8Cat3(arena, s, Str8(0, 0), Str8(0, 0));
}

char *Str8CStr(Arena *arena, String8 s) {
    String8 copy = Str8Copy(arena, s);
    return (char *)copy.str;
}

String8 Str8PathJoin(Arena *arena, String8 a, String8 b) {
    if (a.size == 0)
        return Str8Copy(arena, b);
    if (b.size == 0)
        return Str8Copy(arena, a);
    if (a.str[a.size - 1] == '/')
        return Str8Cat2(arena, a, b);
    return Str8Cat3(arena, a, Str8Lit("/"), b);
}

String8 Str8PathDir(String8 path) {
    usize at = Str8FindByteRev(path, '/');
    return at == STR8_NOT_FOUND ? Str8(path.str, 0) : Str8Prefix(path, at);
}

String8 Str8PathBase(String8 path) {
    usize at = Str8FindByteRev(path, '/');
    return at == STR8_NOT_FOUND ? path : Str8Skip(path, at + 1);
}

u64 Str8ToU64(String8 s, u32 base) {
    u64 result = 0;
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        u64 digit;
        if (c >= '0' && c <= '9')
            digit = (u64)(c - '0');
        else if (c >= 'a' && c <= 'f')
            digit = (u64)(10 + c - 'a');
        else if (c >= 'A' && c <= 'F')
            digit = (u64)(10 + c - 'A');
        else
            break;
        if (digit >= base)
            break;
        result = result * base + digit;
    }
    return result;
}

i64 Str8ToI64(String8 s) {
    if (s.size > 0 && s.str[0] == '-')
        return (i64)(0 - Str8ToU64(Str8Skip(s, 1), 10)); /* unsigned: the smallest i64 has no positive */
    return (i64)Str8ToU64(s, 10);
}

/* ---- bytes ---- */

String8 Str8Make(Arena *arena, usize size) {
    return Str8(ArenaPushCount(arena, 1, size, 1), size);
}

String8 Str8MakeNoZero(Arena *arena, usize size) {
    return Str8(ArenaPushAlignedNoZero(arena, size, 1), size);
}

void CbeltCopyInto(void *array, usize size, String8 s) {
    if (s.size != size)
        CbeltDie("bytes copied into an array of another size");
    MemCopy(array, s.str, size);
}

static void need(String8 s, usize at, usize n) {
    if (at > s.size || n > s.size - at)
        CbeltDie("bytes written past the end");
}

void Str8Put(String8 to, usize at, String8 from) {
    need(to, at, from.size);
    if (from.size)
        memmove(to.str + at, from.str, from.size);
}

String8 Str8EatBytes(String8 *s, usize n) {
    String8 head = Str8Prefix(*s, n);
    *s = Str8Skip(*s, n);
    return head;
}

void *CbeltGrow(Arena *only, void *v, usize count, usize size) {
    if (v ? v != only->base : ArenaPos(only) != 0)
        CbeltDie("an array that grows in place shares its arena");
    ArenaPopTo(only, count * size); /* what was cut off is written over */
    u8 *next = ArenaPushPackedNoZero(only, size, 1);
    MemZero(next, size);
    return only->base;
}

b32 CbeltCutBack(Arena *only, void *v, usize used, usize room) {
    usize pos = ArenaPos(only);
    if (!v || used == room) /* nothing to give back */
        return 1;
    if (used > room || room > pos || (u8 *)v != only->base + (pos - room))
        return 0;
    ArenaPopTo(only, pos - room + used);
    return 1;
}

usize CbeltFits(usize count, usize as_field) {
    if (count != as_field)
        CbeltDie("a count too big for its field");
    return count;
}

void CbeltSort(void *v, usize count, usize size, CbeltOrder *order) {
    if (count > 1)
        qsort(v, count, size, order);
}

/* ---- a buffer ---- */

Buf BufOn(String8 room) {
    return (Buf){ .cap = room.size, .v = room.str };
}

Buf BufMake(Arena *arena, usize cap) {
    return (Buf){ .cap = cap, .v = (u8 *)ArenaPushAlignedNoZero(arena, cap, 1) };
}

/* where the next n bytes go */
static u8 *buf_take(Buf *b, usize n) {
    if (Unlikely(n > b->cap - b->at))
        CbeltDie("a buffer too small for what is written");
    u8 *p = b->v + b->at;
    b->at += n;
    return p;
}

void BufStr(Buf *b, String8 s) {
    u8 *p = buf_take(b, s.size);
    if (s.size)
        MemCopy(p, s.str, s.size);
}

void BufByte(Buf *b, u8 byte) {
    *buf_take(b, 1) = byte;
}

void BufU64(Buf *b, u64 n) {
    u8 digits[20];
    u32 at = sizeof(digits);
    do {
        digits[--at] = (u8)('0' + n % 10);
        n /= 10;
    } while (n);
    BufStr(b, Str8(digits + at, sizeof(digits) - at));
}

String8 BufDone(Buf *b) {
    return Str8(b->v, b->at);
}

/* ---- hash maps ---- */

#define MAP_MOST (1u << 30)

Slice(Str8HashMapItems, Str8HashMapItem);
Slice(MapSlots, u64);

/* how many slots for so many: at most half of them are filled */
static u32 map_slots(Arena *arena, u32 count) {
    if (!arena)
        CbeltDie("a hash map without an arena");
    if (count > MAP_MOST)
        CbeltDie("too many for a hash map");
    u32 n = 16;
    while (n / 2 < count)
        n *= 2;
    return n;
}

void HashMapReserve(HashMap *m, u32 count) {
    u32 n = map_slots(m->arena, count);
    if (n < m->room)
        return;
    HashMap old = *m;
    MakeTables(m->room, n + 1) {
        MakeTable(m->arena, m->keys);
        MakeTable(m->arena, m->values);
    }
    for (u32 i = 0; i < old.room; i++) {
        if (!old.keys[i])
            continue;
        u32 at = i == old.room - 1 ? n : CbeltMapPlace(m, old.keys[i]);
        m->keys[at] = old.keys[i];
        m->values[at] = old.values[i];
    }
}

u64 *HashMapAdd(HashMap *m, u64 key, b32 *is_new) {
    if (is_new)
        *is_new = 0;
    u32 at = 0;
    if (m->room) {
        at = CbeltMapPlace(m, key);
        if (m->keys[at])
            return &m->values[at];
    }
    if (m->most && m->count == m->most)
        return 0;
    if (m->count >= m->room / 2) {
        HashMapReserve(m, m->count + 1);
        at = CbeltMapPlace(m, key);
    }
    m->keys[at] = key ? key : 1;
    m->count++;
    if (is_new)
        *is_new = 1;
    return &m->values[at];
}

void Str8HashMapReserve(Str8HashMap *m, u32 count) {
    u32 n = map_slots(m->arena, count);
    if (count > m->room) {
        Str8HashMapItems items = Str8HashMapItemsMake(m->arena, count);
        for (u32 i = 0; i < m->count; i++)
            items.v[i] = m->items[i];
        SetCounted(m->items, m->room, items);
    }
    if (n <= m->slot_count)
        return;
    MapSlots slots = MapSlotsMake(m->arena, n);
    for (u32 i = 0; i < m->slot_count; i++) {
        u64 s = m->slots[i];
        if (!s)
            continue;
        u32 at = (u32)(s >> 32) & (n - 1);
        while (slots.v[at])
            at = (at + 1) & (n - 1);
        slots.v[at] = s;
    }
    SetCounted(m->slots, m->slot_count, slots);
}

/* the slot key is in, or the free one where it goes */
static u32 text_slot(Str8HashMap const *m, String8 key, u32 hash) {
    u32 mask = m->slot_count - 1;
    u32 at = hash & mask;
    for (; m->slots[at]; at = (at + 1) & mask) {
        u64 s = m->slots[at];
        if ((u32)(s >> 32) == hash && Str8Match(m->items[(u32)s - 1].key, key))
            break;
    }
    return at;
}

u64 *Str8HashMapFind(Str8HashMap const *m, String8 key) {
    if (!m->slot_count)
        return 0;
    u32 is = (u32)m->slots[text_slot(m, key, (u32)(Str8Hash(key) >> 32))];
    return is ? &m->items[is - 1].value : 0;
}

u64 *Str8HashMapAdd(Str8HashMap *m, String8 key, b32 *is_new) {
    if (is_new)
        *is_new = 0;
    u32 hash = (u32)(Str8Hash(key) >> 32), at = 0;
    if (m->slot_count) {
        at = text_slot(m, key, hash);
        u32 is = (u32)m->slots[at];
        if (is)
            return &m->items[is - 1].value;
    }
    if (m->most && m->count == m->most)
        return 0;
    if (m->count == m->room) {
        Str8HashMapReserve(m, m->room ? m->room * 2 : 8);
        at = text_slot(m, key, hash);
    }
    m->items[m->count] = (Str8HashMapItem){ .key = key };
    m->slots[at] = (u64)hash << 32 | ++m->count;
    if (is_new)
        *is_new = 1;
    return &m->items[m->count - 1].value;
}
