#include "lopan_wire.h"
#include "../third_party/cbelt/cbelt.h"

/* wait for something to read, or its end; false if the time was up before */
internal b32 wire_wait(Wire *w) {
    if (!w->until)
        return b_true;
    u64 now = OS_NowMs();
    return OS_ReadWithin(w->fd, now < w->until ? (u32)(w->until - now) : 0);
}

internal b32 wire_fill(Wire *w) {
    if (w->at < w->len)
        return b_true;
    if (!wire_wait(w))
        return b_false;
    isize n = OS_ReadSome(w->fd, w->buf, sizeof(w->buf));
    if (n <= 0)
        return b_false;
    w->at = 0;
    w->len = (usize)n;
    return b_true;
}

/* is there something to read already? It does not wait */
b32 Wire_Waiting(Wire *w) {
    return w->at < w->len || OS_ReadWaits(w->fd);
}

/* what is there to be read, into `to`, as OS_ReadSome says it */
internal isize read_into(i32 fd, String8 to) {
    return OS_ReadSome(fd, to.str, to.size);
}

/* the next message: its word and what goes with it (in `arena`) */
b32 Wire_Read(Wire *w, Arena *arena, String8 *word, String8 *body) {
    /* the header: WORD \t SIZE \n */
    u8 head[256];
    usize n = 0;
    for (;;) {
        if (!wire_fill(w))
            return b_false;
        u8 c = w->buf[w->at++];
        if (c == '\n')
            break;
        if (n + 1 >= sizeof(head))
            return b_false; /* not one of ours */
        head[n++] = c;
    }
    String8 line = Str8Prefix(Str8Of(head), n);
    String8 got_word = Str8Eat(&line, '\t');
    u64 size = Str8ToU64(line, 10);
    if (size > (w->most ? w->most : WIRE_MAX_MESSAGE))
        return b_false;

    /* what goes with it: what is buffered first, then straight from the pipe */
    String8 bytes = Str8MakeNoZero(arena, size + 1);
    u64 have = 0;
    while (have < size) {
        if (w->at < w->len) {
            usize take = (usize)Min((u64)(w->len - w->at), size - have);
            Str8Put(bytes, have, Str8Substr(Str8Of(w->buf), w->at, w->at + take));
            w->at += take;
            have += take;
            continue;
        }
        if (!wire_wait(w))
            return b_false;
        isize got = read_into(w->fd, Str8Substr(bytes, have, size));
        if (got <= 0)
            return b_false;
        have += (u64)got;
    }
    bytes.str[size] = 0;
    *word = Str8Copy(arena, got_word);
    *body = Str8Prefix(bytes, size);
    return b_true;
}

void Wire_Write(i32 fd, String8 word, String8 body) {
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 size = Str8Cat3(scratch.arena, Str8Lit("\t"), Str8U64(scratch.arena, body.size), Str8Lit("\n"));
    OS_WriteAll(fd, Str8Cat2(scratch.arena, word, size));
    OS_WriteAll(fd, body);
    ScratchRelease(scratch);
}

#define CBELT_UNSAFE "`out` and `fields` have as many as is said with them"
/* the fields of a body (unescaped, in `arena`); how many there were */
u32 Wire_Fields(Arena *arena, String8 body, String8 *out, u32 max) {
    u32 n = 0;
    while (n < max && (body.size || n == 0)) {
        out[n++] = Str8Unescape(arena, Str8Eat(&body, '\t'));
        if (!body.size)
            break;
    }
    for (u32 i = n; i < max; i++)
        out[i] = Str8(0, 0);
    return n;
}

void Wire_Put(Out *o, String8 const *fields, u32 count) {
    for (u32 i = 0; i < count; i++) {
        if (i)
            OutStr(o, Str8Lit("\t"));
        OutField(o, fields[i]);
    }
}
#undef CBELT_UNSAFE

u32 Wire_Lines(String8 text) {
    u32 n = 0;
    for (usize i = 0; i < text.size; i++)
        n += text.str[i] == '\n';
    return n + 1;
}

b32 Wire_HidesOrTurns(u32 cp) {
    return cp < 0x20 || (cp >= 0x7f && cp < 0xa0) || cp == 0xad || cp == 0x61c || (cp >= 0x200b && cp <= 0x200f) ||
           (cp >= 0x2028 && cp <= 0x202e) || (cp >= 0x2060 && cp <= 0x206f) || cp == 0xfeff ||
           (cp >= 0xe0000 && cp < 0xe0080);
}

u32 Wire_Letter(String8 text, usize at, usize *next) {
    u8 first = text.str[at];
    u32 letter = first < 0x80 ? first : first < 0xe0 ? first & 0x1f : first < 0xf0 ? first & 0x0f : first & 0x07;
    for (*next = at + 1; *next < text.size && (text.str[*next] & 0xc0) == 0x80; (*next)++)
        letter = letter << 6 | (text.str[*next] & 0x3f);
    return letter;
}

#define CBELT_UNSAFE "written into room for the whole text, which what is left of it fits in"
b32 Wire_TextForPeople(String8 text, u32 most, Arena *arena, String8 *out) {
    for (usize i = 0; i < text.size; i++)
        if (text.str[i] < 0x20 || text.str[i] == 0x7f)
            return b_false;
    u8 *shown = PushArrayNoZero(arena, u8, text.size + 1);
    usize size = 0, next;
    u32 letters = 0;
    for (usize at = 0; at < text.size && letters < most; at = next) {
        if (Wire_HidesOrTurns(Wire_Letter(text, at, &next)))
            continue;
        MemCopy(shown + size, text.str + at, next - at);
        size += next - at;
        letters++;
    }
    *out = Str8(shown, size);
    return size > 0;
}
#undef CBELT_UNSAFE
