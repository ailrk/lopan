#include "lopan_wire.h"
#include <stdio.h>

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

/* the next message: its word and what goes with it (in `arena`) */
b32 Wire_Read(Wire *w, Arena *arena, String8 *word, String8 *body) {
    /* the header: WORD \t SIZE \n */
    char head[256];
    usize n = 0;
    for (;;) {
        if (!wire_fill(w))
            return b_false;
        u8 c = w->buf[w->at++];
        if (c == '\n')
            break;
        if (n + 1 >= sizeof(head))
            return b_false; /* not one of ours */
        head[n++] = (char)c;
    }
    String8 line = Str8(head, n);
    String8 got_word = Str8Eat(&line, '\t');
    u64 size = Str8ToU64(line, 10);
    if (size > (w->most ? w->most : WIRE_MAX_MESSAGE))
        return b_false;

    /* what goes with it: what is buffered first, then straight from the pipe */
    u8 *bytes = PushArrayNoZero(arena, u8, size + 1);
    u64 have = 0;
    while (have < size) {
        if (w->at < w->len) {
            usize take = (usize)Min((u64)(w->len - w->at), size - have);
            MemCopy(bytes + have, w->buf + w->at, take);
            w->at += take;
            have += take;
            continue;
        }
        if (!wire_wait(w))
            return b_false;
        isize got = OS_ReadSome(w->fd, bytes + have, (usize)Min(size - have, (u64)1 << 30));
        if (got <= 0)
            return b_false;
        have += (u64)got;
    }
    bytes[size] = 0;
    *word = Str8Copy(arena, got_word);
    *body = Str8(bytes, size);
    return b_true;
}

void Wire_Write(i32 fd, String8 word, String8 body) {
    char head[96];
    int n = snprintf(head, sizeof(head), "%.*s\t%llu\n", Str8Expand(word), (unsigned long long)body.size);
    OS_WriteAll(fd, Str8(head, n));
    OS_WriteAll(fd, body);
}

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

u32 Wire_Lines(String8 text) {
    u32 n = 0;
    for (usize i = 0; i < text.size; i++)
        n += text.str[i] == '\n';
    return n + 1;
}
