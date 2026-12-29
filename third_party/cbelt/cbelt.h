#ifndef CBELT_H
#define CBELT_H

/*
 * cbelt: a minimal base library for C.
 *
 * Any C11 compiler with the GNU extensions builds it (gcc, clang). A file
 * that includes this header itself is held to docs/rules.md by cbelt's
 * tools; without them this is an ordinary library.
 *
 *   types     u8 ... f64, usize, b32
 *   slices    Slice: a pointer that knows its count
 *   arrays    GrowingArray: a slice that grows, on an arena
 *   arenas    all memory; scoped scratch for what is temporary
 *   strings   String8: bytes with their length, never NUL-terminated
 *
 * How things are named:
 *   Make      something of a given size, zeroed; Push puts one more into what is there
 *   NoZero    old contents are in it. Without the word it is zeroed
 *   Release   gives up what you own: an arena, what has one, something on the heap
 *   Slice, GrowingArray, HeapArray declare a type, and the functions for it
 *   Of        looks at what is there already, and copies nothing
 *   PushArray, PushStruct, ArenaPush: onto the arena they are given
 *
 * The signatures are in cbelt.cbelt (docs/rules.md). What is unsafe there
 * can't be called from safe code: the raw pushes, Str8C, Str8Range.
 *
 * Short names that may clash with other libraries (Min, Assert)
 * are in cbelt_lib.h.
 */

#include <stddef.h>
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;
typedef float f32;
typedef double f64;
typedef u64 usize;
typedef i64 isize;
typedef i32 b32;

/* COUNTED(n): the pointer has n elements, n being a field of the same
 * struct, declared before it (clang wants that order). With
 * -fsanitize=bounds, indexing the field past n traps. Nothing where the
 * compiler doesn't know it: Clang checks pointers from version 21 on. Before that it
 * takes the attribute and checks nothing, and Apple's may not even take it.
 *
 * Not with GCC, unless CBELT_GCC_COUNTED is defined: GCC 16.2 calls f twice in
 * f().str, if str has a count. Who defines it has to write String8 s = f(); s.str */
#if defined(__clang__) ? __clang_major__ >= 21 : defined(CBELT_GCC_COUNTED)
#if __has_attribute(counted_by)
#define COUNTED(n)   __attribute__((counted_by(n)))
#define CBELT_COUNTS 1 /* the compiler knows the counts */
#endif
#endif
#ifndef COUNTED
#define COUNTED(n)
#endif

/* how a format string is read: gcc for Windows would take the old Microsoft one */
#if defined(__MINGW32__) && !defined(__clang__)
#define CBELT_PRINTF gnu_printf
#else
#define CBELT_PRINTF printf
#endif

/* Ends the program with a message. The hook, if set, is called first: it
 * may clean up, or leave by itself (exit, longjmp). */
typedef void CbeltDieHook(char const *msg);
void CbeltSetDieHook(CbeltDieHook *hook);
_Noreturn void CbeltDie(char const *msg);

#if defined(__SANITIZE_ADDRESS__)
#define CBELT_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define CBELT_ASAN 1
#endif
#endif

/* ---- arenas ----
 * A linear allocator over one big reservation of address space. The system
 * backs only the pages that are touched, so reserve generously. A web page has
 * nothing to reserve with: there a big one is cut down (ARENA_CUT in cbelt.c). Lifetimes
 * are which arena you push onto, and scratch scopes:
 *
 *     ArenaTemp t = ScratchGet(&out, 1);   // scratch that isn't `out`
 *     ... push freely onto t.arena ...
 *     ScratchRelease(t);                   // everything since is gone
 *
 * Under AddressSanitizer, memory not pushed is poisoned and there is a gap
 * after each push, so running from one object into the next is caught. Things
 * pushed one after another are no array then: that takes PushInPlace, or
 * ArenaPushPackedNoZero.
 *
 * -DCBELT_FILL=0xa5 fills what the NoZero pushes give, to find code that reads
 * it before it is written: build once with it and once without, and compare. */

typedef struct Arena {
    u8 *base;
    usize pos;
    usize cap;
    usize peak;   /* what lies above it, and above pos, was never written to: it is zero */
    usize mapped; /* bytes reserved from the system; 0: it is from malloc */
    usize backed; /* of those, what is memory already: on Windows it is asked for bit by bit */
    usize ready;  /* pushes up to here need nothing from the system */
} Arena;

typedef struct ArenaTemp {
    Arena *arena;
    usize pos;
} ArenaTemp;

/* Cheap enough for one small tree: up to 64 KB it is one malloc, and a bigger one that
 * was released is used again. */
Arena *ArenaAlloc(usize cap);   /* whoever has it releases it, or gives it to something that does */
Arena *ArenaForever(usize cap); /* the same, never to be released: what is in it lasts as long as the program */
void ArenaRelease(Arena *arena);
void *ArenaPushAlignedNoZero(Arena *arena, usize size, usize align); /* not zeroed; align: a power of two */
void *ArenaPushNoZero(Arena *arena, usize size);                     /* 8-aligned, not zeroed */
void *ArenaPush(Arena *arena, usize size);                           /* 8-aligned, zeroed */
/* no gap under ASan either: for an array or a string that grows in place on an arena of its own */
void *ArenaPushPackedNoZero(Arena *arena, usize size, usize align);
void *CbeltPushSlow(Arena *arena, usize elem, usize count, usize align);
void CbeltZeroUsed(Arena *arena, void *mem, usize size);
/* count elements; dies if the size doesn't fit. At least 8-aligned */
__attribute__((unused)) static inline void *ArenaPushCountNoZero(Arena *arena, usize elem, usize count, usize align) {
#if !defined(CBELT_ASAN) && !defined(CBELT_FILL)
    usize size, to = align < 8 ? 8 : align;
    usize start = (arena->pos + to - 1) & ~(to - 1);
    /* the base is aligned to 16 */
    if (__builtin_expect(to <= 16 && !__builtin_mul_overflow(elem, count, &size) && start <= arena->ready &&
                             size <= arena->ready - start,
                         1)) {
        arena->pos = start + size;
        return arena->base + start;
    }
#endif
    return CbeltPushSlow(arena, elem, count, align);
}
__attribute__((unused)) static inline void *ArenaPushCount(Arena *arena, usize elem, usize count, usize align) {
    void *mem = ArenaPushCountNoZero(arena, elem, count, align);
    usize size = elem * count; /* it fits: ArenaPushCountNoZero looked */
    if (__builtin_constant_p(size) && size <= 256)
        __builtin_memset(mem, 0, size);
    else
        CbeltZeroUsed(arena, mem, size);
    return mem;
}
void ArenaPopTo(Arena *arena, usize pos);
void ArenaClear(Arena *arena);
usize ArenaPos(Arena *arena);

ArenaTemp ArenaTempBegin(Arena *arena);
void ArenaTempEnd(ArenaTemp temp);

/* per-thread scratch arenas; pass the arenas you return results on as
 * `conflict`, so scratch is none of them */
ArenaTemp ScratchGet(Arena **conflict, u32 count);
#define ScratchRelease(s) ArenaTempEnd(s)
void ScratchThreadFree(void); /* before a worker thread exits */

#define PushArray(a, T, n)       ((T *)ArenaPushCount((a), sizeof(T), (n), _Alignof(T)))
#define PushArrayNoZero(a, T, n) ((T *)ArenaPushCountNoZero((a), sizeof(T), (n), _Alignof(T)))
#define PushStruct(a, T)         PushArray(a, T, 1)
/* Is there room for n of them? A push without room ends the program, so ask first if n is
 * from a file or another program:
 *     if (!ArenaFits(arena, Entry, n)) return b_false;
 *     EntrySlice entries = EntrySliceMake(arena, n); */
#define ArenaFits(a, T, n) CbeltHasRoom((a), sizeof(T), (n), _Alignof(T))
b32 CbeltHasRoom(Arena const *arena, usize elem, usize count, usize align);

/* ---- slices ----
 *     Slice(HashSlice, Hash);
 *     HashSlice ids = HashSliceMake(arena, n);      // zeroed
 *     for (usize i = 0; i < ids.count; i++) ... ids.v[i] ...
 *     HashSlice mine = HashSliceCopy(arena, ids);
 *     HashSliceMove(ids, 1, 0, n - 1);             // memmove, by elements
 *     HashSliceSort(ids, by_bytes);                 // CbeltOrder
 *     HashSlice some = HashSliceSub(ids, lo, hi);   // [lo, hi), cut to what there is
 * Index through the slice: `Hash *p = ids.v; p[i]` is not checked. */
#define Slice(Name, T)                                                                                                 \
    typedef struct {                                                                                                   \
        usize count;                                                                                                   \
        T *v COUNTED(count);                                                                                           \
    } Name;                                                                                                            \
    __attribute__((unused)) static inline Name Name##Make(Arena *arena, usize count) {                                 \
        return (Name){ .count = count, .v = PushArray(arena, T, count) };                                              \
    }                                                                                                                  \
    /* with what was there before in it: for numbers, not for what points somewhere */                                 \
    __attribute__((unused)) static inline Name Name##MakeNoZero(Arena *arena, usize count) {                           \
        return (Name){ .count = count, .v = PushArrayNoZero(arena, T, count) };                                        \
    }                                                                                                                  \
    __attribute__((unused)) static inline Name Name##Sub(Name s, usize lo, usize hi) {                                 \
        hi = hi < s.count ? hi : s.count;                                                                              \
        lo = lo < hi ? lo : hi;                                                                                        \
        return (Name){ .count = hi - lo, .v = s.v ? s.v + lo : s.v };                                                  \
    }                                                                                                                  \
    __attribute__((unused)) static inline Name Name##Copy(Arena *arena, Name s) {                                      \
        Name to = { .count = s.count, .v = PushArrayNoZero(arena, T, s.count) };                                       \
        if (s.count)                                                                                                   \
            __builtin_memcpy(to.v, s.v, s.count * sizeof(T));                                                          \
        return to;                                                                                                     \
    }                                                                                                                  \
    /* n elements from `from` on go to `to` on; they may overlap */                                                    \
    __attribute__((unused)) static inline void Name##Move(Name s, usize to, usize from, usize n) {                     \
        if (n > s.count || to > s.count - n || from > s.count - n)                                                     \
            CbeltDie("elements moved past the end");                                                                   \
        if (n)                                                                                                         \
            __builtin_memmove(s.v + to, s.v + from, n * sizeof(T));                                                    \
    }                                                                                                                  \
    __attribute__((unused)) static inline void Name##Sort(Name s, CbeltOrder *order) {                                 \
        CbeltSort(s.v, s.count, sizeof(T), order);                                                                     \
    }                                                                                                                  \
    _Static_assert(1, "")

/* A counted pair in a struct of your own, set together: count elements, zeroed.
 *     struct { u32 chunk_count; ChunkRef *chunks COUNTED(chunk_count); ... } m;
 *     MakeCounted(arena, m.chunks, m.chunk_count, n);
 * and from a slice, which it then shares. If other pointers have the same count, use
 * MakeTables: they would not have as many. */
#define MakeCounted(a, pointer, count_field, n)                                                                        \
    do {                                                                                                               \
        usize cbelt_count = (n);                                                                                       \
        __typeof__(pointer) cbelt_new = (__typeof__(pointer))ArenaPushCount((a), sizeof(*(pointer)), cbelt_count,      \
                                                                            _Alignof(__typeof__(*(pointer))));         \
        if (!CbeltIsPair(pointer, count_field))                                                                        \
            CbeltDie("this is not the count of that pointer");                                                         \
        (count_field) = CbeltFits(cbelt_count, (__typeof__(count_field))cbelt_count);                                  \
        (pointer) = cbelt_new;                                                                                         \
    } while (0)
#define SetCounted(pointer, count_field, slice)                                                                        \
    do {                                                                                                               \
        __typeof__(slice) cbelt_slice = (slice);                                                                       \
        if (!CbeltIsPair(pointer, count_field))                                                                        \
            CbeltDie("this is not the count of that pointer");                                                         \
        (count_field) = CbeltFits(cbelt_slice.count, (__typeof__(count_field))cbelt_slice.count);                      \
        (pointer) = cbelt_slice.v;                                                                                     \
    } while (0)
/* One more in a counted pair, zeroed: it is the last, pointer[count_field - 1]. None
 * ever moves, so pointers to them stay good. For that the arena is the pair's alone.
 *     PushCountedInPlace(ix->node_arena, ix->nodes, ix->node_count); */
#define PushCountedInPlace(only, pointer, count_field)                                                                 \
    do {                                                                                                               \
        if (!CbeltIsPair(pointer, count_field))                                                                        \
            CbeltDie("this is not the count of that pointer");                                                         \
        __typeof__(pointer) cbelt_all =                                                                                \
            (__typeof__(pointer))CbeltGrow((only), (pointer), (count_field), sizeof(*(pointer)));                      \
        (count_field) = CbeltFits((usize)(count_field) + 1, (__typeof__(count_field))((count_field) + 1));             \
        (pointer) = cbelt_all;                                                                                         \
    } while (0)
/* the first n of a counted pair stay; if there are fewer, all do */
#define CutCounted(pointer, count_field, n)                                                                            \
    do {                                                                                                               \
        usize cbelt_count = (n);                                                                                       \
        if (!CbeltIsPair(pointer, count_field))                                                                        \
            CbeltDie("this is not the count of that pointer");                                                         \
        if (cbelt_count < (count_field))                                                                               \
            (count_field) = (__typeof__(count_field))cbelt_count;                                                      \
    } while (0)
/* the same for a pair that PushCountedInPlace filled, and the arena has the room again */
#define CutCountedInPlace(only, pointer, count_field, n)                                                               \
    do {                                                                                                               \
        Arena *cbelt_only = (only);                                                                                    \
        CutCounted(pointer, count_field, n);                                                                           \
        if (!CbeltCutBack(cbelt_only, (pointer), (usize)(count_field) * sizeof(*(pointer)),                            \
                          (pointer) ? ArenaPos(cbelt_only) : 0))                                                       \
            CbeltDie("an array that is cut in place shares its arena");                                                \
    } while (0)
/* Several arrays with one count in common, all made at once and zeroed:
 *     struct { u32 nodes; Box *box COUNTED(nodes); u8 *changed COUNTED(nodes); } v;
 *     MakeTables(v.nodes, n) {
 *         MakeTable(arena, v.box);
 *         MakeTable(arena, v.changed);
 *     }
 * Until the end of the block the count is 0. All that have this count belong in it:
 * cbelt lint tells which one is missing. */
#define MakeTables(count_field, n)                                                                                     \
    for (                                                                                                              \
        struct {                                                                                                       \
            usize count;                                                                                               \
            void *at;                                                                                                  \
            int is_open;                                                                                               \
        } cbelt_tables = { (n), &(count_field), ((count_field) = 0, 1) };                                              \
        cbelt_tables.is_open;                                                                                          \
        (count_field) = CbeltFits(cbelt_tables.count, (__typeof__(count_field))cbelt_tables.count),                    \
          cbelt_tables.is_open = 0)
#define MakeTable(a, pointer)                                                                                          \
    do {                                                                                                               \
        __typeof__(pointer) cbelt_table = (__typeof__(pointer))ArenaPushCount(                                         \
            (a), sizeof(*(pointer)), cbelt_tables.count, _Alignof(__typeof__(*(pointer))));                            \
        if (!CbeltIsCountOf(pointer, cbelt_tables.at))                                                                 \
            CbeltDie("this is not the count of that pointer");                                                         \
        (pointer) = cbelt_table;                                                                                       \
    } while (0)
/* the same with a slice there is, in place of a new array. It has at least as many */
#define SetTable(pointer, slice)                                                                                       \
    do {                                                                                                               \
        __typeof__(slice) cbelt_table = (slice);                                                                       \
        if (cbelt_table.count < cbelt_tables.count)                                                                    \
            CbeltDie("a table shorter than its count");                                                                \
        if (!CbeltIsCountOf(pointer, cbelt_tables.at))                                                                 \
            CbeltDie("this is not the count of that pointer");                                                         \
        (pointer) = cbelt_table.v;                                                                                     \
    } while (0)
/* One of them anew, zeroed, with as many as the count says there are */
#define RemakeTable(a, pointer, count_field)                                                                           \
    do {                                                                                                               \
        __typeof__(pointer) cbelt_table = (__typeof__(pointer))ArenaPushCount((a), sizeof(*(pointer)), (count_field),  \
                                                                              _Alignof(__typeof__(*(pointer))));       \
        if (!CbeltIsPair(pointer, count_field))                                                                        \
            CbeltDie("this is not the count of that pointer");                                                         \
        (pointer) = cbelt_table;                                                                                       \
    } while (0)
/* is count_field the one that COUNTED names for the pointer? The compiler knows,
 * and there is nothing left of the question when it is optimized. An older clang
 * (21) knows it only of arrays at a struct's end: there it isn't asked */
#if defined(__has_builtin) && defined(CBELT_COUNTS)
#if __has_builtin(__builtin_counted_by_ref) && (!defined(__clang__) || __clang_major__ >= 23)
#define CbeltIsCountOf(pointer, at)       ((void *)__builtin_counted_by_ref(pointer) == (at))
#define CbeltIsPair(pointer, count_field) CbeltIsCountOf(pointer, (void *)&(count_field))
#define CBELT_KNOWS_PAIRS                 1
#endif
#endif
#ifndef CbeltIsPair
#define CbeltIsCountOf(pointer, at)       1
#define CbeltIsPair(pointer, count_field) 1
#endif
/* room for one more behind the `count` there are, where they are: they begin the arena */
void *CbeltGrow(Arena *only, void *v, usize count, usize size);
/* If the arena ends with the `room` bytes at v, only the first `used` of them stay */
b32 CbeltCutBack(Arena *only, void *v, usize used, usize room);
/* a u32 count_field can't hold every usize */
usize CbeltFits(usize count, usize as_field);

/* sorts the slice in place, by order(&a, &b): < 0, 0 or > 0. Its parameters are
 * void const * to C, and T const ptr to cbelt */
typedef int CbeltOrder(void const *a, void const *b);
void CbeltSort(void *v, usize count, usize size, CbeltOrder *order);

/* a fixed array as a slice: U32Slice s = SliceOf(U32Slice, counts); */
#define SliceOf(Name, a) ((Name){ .count = sizeof(a) / sizeof((a)[0]) + CbeltIsArray(a), .v = (a) })

/* ---- arrays that grow ----
 *     GrowingArray(HashArray, HashSlice, Hash);      // after its slice
 *     HashArray a = { 0 };
 *     HashArrayPush(arena, &a, h);                  // a.v[i] as in a slice
 *     Hash *h = HashArrayPushInPlace(own_arena, &a); // instead of Push: in place, h stays good
 *     HashArrayCut(&a, 1);                          // the first one stays
 *     HashSlice s = HashArrayView(a);               // what it holds now
 * Growing copies to a place twice as big; a view from before still shows the
 * old place. */
#define GrowingArray(Name, ItsSlice, T)                                                                                   \
    typedef struct {                                                                                                      \
        usize count, cap;                                                                                                 \
        T *v COUNTED(count);                                                                                              \
    } Name;                                                                                                               \
    __attribute__((unused)) static inline void Name##Push(Arena *arena, Name *a, T x) {                                   \
        if (a->count == a->cap) {                                                                                         \
            usize cap = a->cap ? a->cap * 2 : 16;                                                                         \
            T *v = PushArrayNoZero(arena, T, cap);                                                                        \
            if (a->count)                                                                                                 \
                __builtin_memcpy(v, a->v, a->count * sizeof(T));                                                          \
            a->v = v;                                                                                                     \
            a->cap = cap;                                                                                                 \
        }                                                                                                                 \
        a->count++;                                                                                                       \
        a->v[a->count - 1] = x;                                                                                           \
    }                                                                                                                     \
    /* One more, zeroed, and none ever moves: pointers to them stay good. For                                           \
     * this the arena must be the array's alone, or the program ends */ \
    __attribute__((unused)) static inline T *Name##PushInPlace(Arena *only, Name *a) {                                    \
        if (a->count != a->cap) /* it was cut: go on where it ends now */                                                 \
            CbeltCutBack(only, a->v, a->count * sizeof(T), a->cap * sizeof(T));                                           \
        T *next = (T *)ArenaPushPackedNoZero(only, sizeof(T), _Alignof(T));                                               \
        if (a->count && next != a->v + a->count)                                                                          \
            CbeltDie("an array that grows in place shares its arena");                                                    \
        if (!a->count)                                                                                                    \
            a->v = next;                                                                                                  \
        a->count++;                                                                                                       \
        a->cap = a->count;                                                                                                \
        __builtin_memset(next, 0, sizeof(T));                                                                             \
        return next;                                                                                                      \
    }                                                                                                                     \
    /* the first count stay, and the room for the rest */                                                                 \
    __attribute__((unused)) static inline void Name##Cut(Name *a, usize count) {                                          \
        if (count < a->count)                                                                                             \
            a->count = count;                                                                                             \
    }                                                                                                                     \
    /* the same for one that PushInPlace filled, and the arena has the room again */                                      \
    __attribute__((unused)) static inline void Name##CutInPlace(Arena *only, Name *a, usize count) {                      \
        Name##Cut(a, count);                                                                                              \
        if (!CbeltCutBack(only, a->v, a->count * sizeof(T), a->cap * sizeof(T)))                                          \
            CbeltDie("an array that is cut in place shares its arena");                                                   \
        a->cap = a->count;                                                                                                \
    }                                                                                                                     \
    __attribute__((unused)) static inline ItsSlice Name##View(Name a) {                                                   \
        return (ItsSlice){ .count = a.count, .v = a.v };                                                                  \
    }                                                                                                                     \
    _Static_assert(1, "")

/* ---- the heap ----
 * For what ends by itself, and not with an arena. Each thing has one owner: a
 * variable, or a field that is `own`.
 *     Node *n = HeapNew(Node);                      // zeroed
 *     HeapRelease(n);
 * and arrays that grow, and move when they do:
 *     HeapArray(Ints, IntSlice, i32);        // after its slice
 *     Ints a = { 0 };
 *     IntsPush(&a, 5);                              // pointers into it are no good after this
 *     IntsCut(&a, 1);
 *     IntSlice s = IntsView(a);
 *     IntsRelease(&a);                              // a is empty then, and can be used again
 * With ArenaAlloc and GrowingArray's PushInPlace an array never moves. */
#define HeapNew(T) ((T *)CbeltHeapNew(sizeof(T)))
void *CbeltHeapNew(usize size);
void HeapRelease(void *p); /* 0 is fine */
void *CbeltHeapGrow(void *v, usize elem, usize *cap);
#define HeapArray(Name, ItsSlice, T)                                                                                   \
    typedef struct {                                                                                                   \
        usize count, cap;                                                                                              \
        T *v COUNTED(count);                                                                                           \
    } Name;                                                                                                            \
    __attribute__((unused)) static inline void Name##Push(Name *a, T x) {                                              \
        if (a->count == a->cap)                                                                                        \
            a->v = (T *)CbeltHeapGrow(a->v, sizeof(T), &a->cap);                                                       \
        a->count++;                                                                                                    \
        a->v[a->count - 1] = x;                                                                                        \
    }                                                                                                                  \
    __attribute__((unused)) static inline void Name##Cut(Name *a, usize count) {                                       \
        if (count < a->count)                                                                                          \
            a->count = count;                                                                                          \
    }                                                                                                                  \
    __attribute__((unused)) static inline void Name##Release(Name *a) {                                                \
        HeapRelease(a->v);                                                                                             \
        *a = (Name){ 0 };                                                                                              \
    }                                                                                                                  \
    __attribute__((unused)) static inline ItsSlice Name##View(Name a) {                                                \
        return (ItsSlice){ .count = a.count, .v = a.v };                                                               \
    }                                                                                                                  \
    _Static_assert(1, "")

/* ---- strings ---- */

typedef struct String8 {
    usize size;
    u8 *str COUNTED(size);
} String8;

typedef struct String8Node String8Node;
struct String8Node {
    String8Node *next;
    String8 string;
};

typedef struct String8List {
    String8Node *first;
    String8Node *last;
    usize node_count;
    usize total_size;
} String8List;

#define Str8(p, n)     ((String8){ .size = (usize)(n), .str = (u8 *)(p) })
#define Str8Lit(s)     ((String8){ .size = sizeof("" s) - 1, .str = (u8 *)(s) })
#define Str8Expand(s)  (int)(s).size, (char *)(s).str /* for %.*s */
#define STR8_NOT_FOUND (~(usize)0)

String8 Str8C(char const *cstr);
String8 Str8Range(u8 *first, u8 *opl);

/* slicing: always cut to what there is */
String8 Str8Prefix(String8 s, usize n);
String8 Str8Suffix(String8 s, usize n);
String8 Str8Skip(String8 s, usize n);
String8 Str8Chop(String8 s, usize n);
String8 Str8Substr(String8 s, usize lo, usize hi);
String8 Str8Trim(String8 s);

/* searching, comparing */
usize Str8FindByte(String8 s, u8 byte);
usize Str8FindByteRev(String8 s, u8 byte);
usize Str8FindSubstr(String8 hay, String8 needle);
b32 Str8Match(String8 a, String8 b);
b32 Str8HasPrefix(String8 s, String8 prefix);
i32 Str8Cmp(String8 a, String8 b); /* bytewise, shorter first on tie */
u64 Str8Hash(String8 s);           /* for tables in memory only: not the same on every machine */

/* pops up to (not including) `sep` from *s, and the sep */
String8 Str8Eat(String8 *s, u8 sep);

/* building. What is made has a NUL after it, not counted */
void Str8ListPush(Arena *arena, String8List *list, String8 str);
void Str8ListPushF(Arena *arena, String8List *list, char const *fmt, ...) __attribute__((format(CBELT_PRINTF, 3, 4)));
String8 Str8ListJoin(Arena *arena, String8List *list, String8 sep);
String8 Str8Cat2(Arena *arena, String8 a, String8 b);
String8 Str8Cat3(Arena *arena, String8 a, String8 b, String8 c);
String8 Str8Copy(Arena *arena, String8 s);
String8 Str8F(Arena *arena, char const *fmt, ...) __attribute__((format(CBELT_PRINTF, 2, 3)));
char *Str8CStr(Arena *arena, String8 s);

/* paths, always with '/' */
String8 Str8PathJoin(Arena *arena, String8 a, String8 b);
String8 Str8PathDir(String8 path);  /* "" if no slash */
String8 Str8PathBase(String8 path); /* what follows the last slash; all of it if none */

/* bytes to be filled in: s.str[i] = ... ; */
String8 Str8Make(Arena *arena, usize size);
String8 Str8MakeNoZero(Arena *arena, usize size);
/* a fixed array as bytes, u8 b[32] say; what isn't an array doesn't compile */
#define Str8Of(a) ((String8){ .size = sizeof(a) + CbeltIsArray(a), .str = (u8 *)(a) })
/* the other way: s has just as many bytes as the array, or the program ends */
#define Str8Into(a, s) CbeltCopyInto((a), sizeof(a) + CbeltIsArray(a), (s))
#define CbeltIsArray(a)                                                                                                \
    (0 *                                                                                                               \
     sizeof(struct { int not_an_array : __builtin_types_compatible_p(__typeof__(a), __typeof__(&(a)[0])) ? -1 : 1; }))
void CbeltCopyInto(void *array, usize size, String8 s);

/* `from`, written over what is in `to` from `at` on */
void Str8Put(String8 to, usize at, String8 from);

/* the first n bytes, taken off *s; fewer if there are no more */
String8 Str8EatBytes(String8 *s, usize n);

/* numbers: read up to the first byte that is no digit; too big wraps */
u64 Str8ToU64(String8 s, u32 base);
i64 Str8ToI64(String8 s);

/* ---- writing into a buffer whose size is known ----
 *     Buf b = BufMake(arena, 40);
 *     BufStr(&b, name);
 *     BufByte(&b, ' ');
 *     BufU64(&b, size);
 *     String8 line = BufDone(&b);     // what was written
 * More than there is room for ends the program. */
typedef struct Buf {
    usize cap;
    u8 *v COUNTED(cap);
    usize at;
} Buf;

Buf BufMake(Arena *arena, usize cap);
Buf BufOn(String8 room); /* over bytes there are: u8 b[24]; BufOn(Str8Of(b)) */
void BufStr(Buf *b, String8 s);
void BufByte(Buf *b, u8 byte);
void BufU64(Buf *b, u64 n); /* in decimal */
String8 BufDone(Buf *b);

/* ---- hash maps ----
 * A number, or text, to a number: a count, or the place of something in an array.
 *     HashMap m = { .arena = arena };
 *     b32 is_new;
 *     u64 *n = HashMapAdd(&m, addr, &is_new);   // the value there, or a new one: 0
 *     u64 *was = HashMapFind(&m, addr);         // 0: not there
 * A pointer to a value is good until the next Add: the map may grow then. It grows on its
 * arena, and the old copy stays there: all of them together take as much as the map at most.
 * HashMapReserve, if you know how many there will be.
 * With `.most = n`, Add gives 0 for a new key when there are n: test it.
 * Keys can't be taken out: for what comes and goes, write a table of your own. A HashMap has
 * no order; keep a list of your own to go through them. Two u32 make one key: (u64)a << 32 | b.
 * Find writes nothing, so threads may share a map that is made. */

typedef struct {
    Arena *arena;
    u32 count, most;         /* most: Add gives 0 past it; 0: none */
    u32 room;                /* a power of two, and one more: the last is for key 0 */
    u64 *keys COUNTED(room); /* 0: free */
    u64 *values COUNTED(room);
} HashMap;

typedef struct {
    String8 key; /* not copied: the text has to live as long as the map */
    u64 value;
} Str8HashMapItem;
typedef struct {
    Arena *arena;
    u32 count, most;
    u32 room;
    Str8HashMapItem *items COUNTED(room); /* in the order they were added */
    u32 slot_count;
    u64 *slots COUNTED(slot_count); /* half of the hash << 32 | the item's place + 1; 0: free */
} Str8HashMap;

void HashMapReserve(HashMap *m, u32 count);
u64 *HashMapAdd(HashMap *m, u64 key, b32 *is_new); /* is_new may be 0 */
void Str8HashMapReserve(Str8HashMap *m, u32 count);
u64 *Str8HashMapFind(Str8HashMap const *m, String8 key);
u64 *Str8HashMapAdd(Str8HashMap *m, String8 key, b32 *is_new);

/* where key is, or would be. There is room: a map is never more than half full */
__attribute__((unused)) static inline u32 CbeltMapPlace(HashMap const *m, u64 key) {
    if (!key)
        return m->room - 1;
    u64 h = (key ^ key >> 32) * 0x9e3779b97f4a7c15ull;
    u32 mask = m->room - 2;
    u32 at = (u32)(h >> __builtin_clzll(mask)); /* the highest bits: with others, evenly spaced addresses bunch up */
    while (m->keys[at] && m->keys[at] != key)
        at = (at + 1) & mask;
    return at;
}
__attribute__((unused)) static inline u64 *HashMapFind(HashMap const *m, u64 key) {
    if (!m->room)
        return 0;
    u32 at = CbeltMapPlace(m, key);
    return m->keys[at] ? &m->values[at] : 0;
}

#endif /* CBELT_H */
