#ifndef BASE_SORT_H
#define BASE_SORT_H

#include "base_types.h"

/* How two items compare (below 0: a first; 0: either), with what the
 * comparison needs to know (ctx), so that no global has to say it. */
typedef int (*SortCmp)(void const *a, void const *b, void *ctx);

/* A stable sort: items that compare equal keep the order they were in. The
 * C library's qsort promises no order for those, and the libraries differ
 * (glibc keeps it, others do not), so the same input would come out
 * differently on another system. A merge sort, in steps of `size` bytes. */
void Sort(void *items, usize count, usize size, SortCmp cmp, void *ctx);

#endif
