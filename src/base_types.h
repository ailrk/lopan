#ifndef BASE_TYPES_H
#define BASE_TYPES_H

/* Types, arenas and strings are cbelt's (third_party/cbelt/cbelt.h says how each is used). Here is what lopan has
 * beyond them */
#include "../third_party/cbelt/cbelt.h"
#include "../third_party/cbelt/cbelt_lib.h"

#define b_true  1
#define b_false 0

#define internal static
#define global   static

#define MemSet(p, v, n)  __builtin_memset((p), (v), (n))
#define MemMove(d, s, n) __builtin_memmove((d), (s), (n))

/* One more item, zeroed, of an array that grows in place: they lie behind one another, and nothing else is put on the
 * arena meanwhile. (PushStruct leaves gaps when AddressSanitizer looks on.) GrowFrom: where such an array will begin */
#define GrowFrom(a, T)   ((T *)ArenaPushPackedNoZero((a), 0, _Alignof(T)))
#define GrowStruct(a, T) ((T *)MemZero(ArenaPushPackedNoZero((a), sizeof(T), _Alignof(T)), sizeof(T)))

#define CBELT_UNSAFE "the caller says how many bytes there are; a lock is made here and of nothing safer"
/* little-endian integers of n bytes (the on-disk formats) */
static inline void PutLE(u8 *p, u64 v, u32 n) {
    for (u32 i = 0; i < n; i++)
        p[i] = (u8)(v >> (8 * i));
}
static inline u64 GetLE(u8 const *p, u32 n) {
    u64 v = 0;
    for (u32 i = 0; i < n; i++)
        v |= (u64)p[i] << (8 * i);
    return v;
}

/* a spinlock for a few instructions' worth of work: never hold one across
 * a syscall that can block (use OS_Sync) */
static inline void SpinLock(u32 *l) {
    while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(l, __ATOMIC_RELAXED)) {
        }
    }
}
static inline void SpinUnlock(u32 *l) {
    __atomic_store_n(l, 0, __ATOMIC_RELEASE);
}
#undef CBELT_UNSAFE

#endif /* BASE_TYPES_H */
