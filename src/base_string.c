#include "base_string.h"
#include "../third_party/cbelt/cbelt.h"

u32 CodepointCells(u32 cp) {
    if (cp < 0x1100)
        return 1;
    return (cp <= 0x115f) ||                                                             /* Hangul jamo */
                   (cp >= 0x2e80 && cp <= 0x303e) ||                                     /* CJK radicals, punctuation */
                   (cp >= 0x3041 && cp <= 0x33ff) ||                                     /* kana, CJK symbols */
                   (cp >= 0x3400 && cp <= 0x4dbf) ||                                     /* CJK extension A */
                   (cp >= 0x4e00 && cp <= 0x9fff) ||                                     /* CJK */
                   (cp >= 0xa000 && cp <= 0xa4cf) ||                                     /* Yi */
                   (cp >= 0xac00 && cp <= 0xd7a3) ||                                     /* Hangul syllables */
                   (cp >= 0xf900 && cp <= 0xfaff) ||                                     /* CJK compatibility */
                   (cp >= 0xfe30 && cp <= 0xfe4f) ||                                     /* CJK compatibility forms */
                   (cp >= 0xff00 && cp <= 0xff60) ||                                     /* fullwidth forms */
                   (cp >= 0xffe0 && cp <= 0xffe6) || (cp >= 0x1f300 && cp <= 0x1f64f) || /* emoji */
                   (cp >= 0x1f900 && cp <= 0x1f9ff) || (cp >= 0x20000 && cp <= 0x3fffd)
               ? 2
               : 1; /* CJK extensions B on */
}

#define CBELT_UNSAFE "n bytes from s on, as the caller says"
u32 Utf8Cells(u8 const *s, usize n) {
    u8 c = s[0];
    if (c < 0xe1 || n < 3)
        return 1; /* below U+1100 */
    if (c < 0xf0)
        return CodepointCells(((u32)(c & 0x0f) << 12) | ((u32)(s[1] & 0x3f) << 6) | (s[2] & 0x3f));
    if (n < 4)
        return 1;
    return CodepointCells(((u32)(c & 0x07) << 18) | ((u32)(s[1] & 0x3f) << 12) | ((u32)(s[2] & 0x3f) << 6) |
                          (s[3] & 0x3f));
}
#undef CBELT_UNSAFE

String8 Str8PathResolve(Arena *arena, String8 dir, String8 rel) {
    String8 joined = dir.size ? Str8Cat3(arena, dir, Str8Lit("/"), rel) : Str8Copy(arena, rel);
    String8 out = Str8MakeNoZero(arena, joined.size + 1);
    usize n = 0;
    while (joined.size) {
        String8 part = Str8Eat(&joined, '/');
        if (!part.size || Str8Match(part, Str8Lit(".")))
            continue;
        if (Str8Match(part, Str8Lit(".."))) {
            if (!n)
                return (String8){ 0 };
            while (n && out.str[n - 1] != '/')
                n--;
            if (n)
                n--;
            continue;
        }
        if (n)
            out.str[n++] = '/';
        Str8Put(out, n, part);
        n += part.size;
    }
    return Str8Prefix(out, n);
}

b32 Str8IsHex(String8 s) {
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return b_false;
    }
    return s.size > 0;
}

#define CBELT_UNSAFE "raw writers for hot loops: the caller has made room"
u8 *PutU64(u8 *p, u64 v) {
    u8 tmp[20];
    u32 n = 0;
    do {
        tmp[n++] = (u8)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        *p++ = tmp[--n];
    return p;
}

String8 Str8U64(Arena *arena, u64 v) {
    u8 buf[20];
    return Str8Copy(arena, Str8(buf, PutU64(buf, v) - buf));
}

u8 *PutBytes(u8 *p, String8 s) {
    if (s.size)
        MemCopy(p, s.str, s.size);
    return p + s.size;
}
#undef CBELT_UNSAFE

String8 Str8Unescape(Arena *arena, String8 s) {
    String8 out = Str8MakeNoZero(arena, s.size + 1);
    usize n = 0;
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        if (c == '\\' && i + 1 < s.size) {
            u8 d = s.str[++i];
            c = d == 't' ? '\t' : d == 'n' ? '\n' : d == 'r' ? '\r' : d;
        }
        out.str[n++] = c;
    }
    out.str[n] = 0;
    return Str8Prefix(out, n);
}
