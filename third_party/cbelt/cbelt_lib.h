#ifndef CBELT_LIB_H
#define CBELT_LIB_H

/* The short names of the base layer, for programs. Not for the headers of
 * a library: they may clash with somebody else's. */

#include "cbelt.h"

/* Each argument is evaluated once, so Min(n, ReadSome(c)) reads once. They are no
 * constants: not for the size of an array */
#define Min(a, b)              CbeltPick(<, a, b, __COUNTER__)
#define Max(a, b)              CbeltPick(>, a, b, __COUNTER__)
#define Clamp(lo, x, hi)       Min(Max(lo, x), hi)
#define CbeltPick(is, a, b, n) CbeltPick2(is, a, b, n)
#define CbeltPick2(is, a, b, n)                                                                                        \
    __extension__({                                                                                                    \
        __typeof__(1 ? (a) : (b)) cbelt_a##n = (a);                                                                    \
        __typeof__(1 ? (a) : (b)) cbelt_b##n = (b);                                                                    \
        cbelt_a##n is cbelt_b##n ? cbelt_a##n : cbelt_b##n;                                                            \
    })
#define ArrayCount(a) (sizeof(a) / sizeof((a)[0]))

#define KB(n) ((u64)(n) * 1024ULL)
#define MB(n) ((u64)(n) * 1024ULL * 1024ULL)
#define GB(n) ((u64)(n) * 1024ULL * 1024ULL * 1024ULL)

#define Assert(c)                                                                                                      \
    do {                                                                                                               \
        if (!(c))                                                                                                      \
            __builtin_trap();                                                                                          \
    } while (0)
#define Unused(x) ((void)(x))

#define MemZero(p, n)     __builtin_memset((p), 0, (n))
#define MemCopy(d, s, n)  __builtin_memcpy((d), (s), (n))
#define MemMatch(a, b, n) (__builtin_memcmp((a), (b), (n)) == 0)

#endif /* CBELT_LIB_H */
