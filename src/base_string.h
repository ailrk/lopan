#ifndef BASE_STRING_H
#define BASE_STRING_H

#include "base_types.h"

/* what lopan has for strings beyond cbelt's */

/* how many cells of a grid of code a character takes: 2 for the wide ones
 * (CJK, Hangul, kana, fullwidth forms, most emoji), else 1 */
u32 CodepointCells(u32 cp);
/* the same for the character whose first byte is at s, n bytes from there to the end */
u32 Utf8Cells(u8 const *s, usize n);

/* the text of a literal that came through a parameter, or of another that ends in a 0 */
static inline String8 Str8Literal(char const *s) {
    return Str8C(s);
}

/* dir/rel with . and .. worked out; empty if .. climbs above dir's start */
String8 Str8PathResolve(Arena *arena, String8 dir, String8 rel);
/* \t \n \r \\ (and \x for any other x) undone, as lopan's files write them; a copy, with a NUL after it */
String8 Str8Unescape(Arena *arena, String8 s);

/* raw writers for hot loops: write at p, return the new end. No checks;
 * caller sizes the buffer (U64 needs <= 20 bytes). */
u8 *PutU64(u8 *p, u64 v);
u8 *PutBytes(u8 *p, String8 s);
String8 Str8U64(Arena *arena, u64 v); /* v in decimal, as "%llu" writes it */

b32 Str8IsHex(String8 s);

#endif /* BASE_STRING_H */
