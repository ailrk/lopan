#include "base_intern.h"
#include "../third_party/cbelt/cbelt.h"

#define CBELT_UNSAFE                                                                                                   \
    "the strings are the arena `list` itself, which grows in place; no slice says how many there are, but count"
String8 Intern_Str(Intern *t, u32 id) {
    return id < t->count ? ((String8 *)t->list->base)[id] : Str8(0, 0);
}

u32 Intern_Id(Intern *t, String8 s) {
    if (!s.size)
        return 0;
    if (!t->list) {
        /* enough for every name in a Linux tree (reserved: only what is used
         * is backed); a page in a browser cuts these to tens of MB */
        t->text = ArenaAlloc(GB(2));
        t->list = ArenaAlloc(GB(1));
        t->slot_arena = ArenaAlloc(GB(1));
        *GrowStruct(t->list, String8) = Str8(0, 0);
        t->count = 1;
    }
    /* grown at half full, so a free slot is always near; made again from the list */
    if (2 * (t->count + 1) > t->slot_count) {
        u32 n = t->slot_count ? t->slot_count * 2 : 1 << 12;
        ArenaClear(t->slot_arena);
        u32 *slots = PushArray(t->slot_arena, u32, n);
        String8 *list = (String8 *)t->list->base;
        for (u32 a = 1; a < t->count; a++) {
            u32 at = (u32)Str8Hash(list[a]) & (n - 1);
            while (slots[at])
                at = (at + 1) & (n - 1);
            slots[at] = a;
        }
        t->slots = slots;
        t->slot_count = n;
    }
    String8 *list = (String8 *)t->list->base;
    u32 at = (u32)Str8Hash(s) & (t->slot_count - 1);
    while (t->slots[at]) {
        u32 a = t->slots[at];
        if (Str8Match(list[a], s))
            return a;
        at = (at + 1) & (t->slot_count - 1);
    }
    *GrowStruct(t->list, String8) = Str8Copy(t->text, s);
    t->slots[at] = t->count;
    return t->count++;
}

String8 Intern_Keep(Intern *t, String8 s) {
    return Intern_Str(t, Intern_Id(t, s));
}

usize Intern_Bytes(Intern *t) {
    return t->list ? t->text->pos + t->list->pos + t->slot_arena->pos : 0;
}

void Intern_Copy(Intern *t, Intern *from) {
    Assert(!t->list);
    if (!from->list)
        return;
    t->text = ArenaAlloc(from->text->cap);
    t->list = ArenaAlloc(from->list->cap);
    t->slot_arena = ArenaAlloc(from->slot_arena->cap);
    MemCopy(ArenaPushPackedNoZero(t->list, from->list->pos, 8), from->list->base, from->list->pos);
    t->slots = PushArrayNoZero(t->slot_arena, u32, from->slot_count);
    MemCopy(t->slots, from->slots, from->slot_count * sizeof(u32));
    t->count = from->count;
    t->slot_count = from->slot_count;
    /* one block for all strings, each where it was in the other: what is between two may not be read (cbelt.h, arenas) */
    u8 *text = (u8 *)ArenaPushPackedNoZero(t->text, from->text->pos, 8);
    String8 *list = (String8 *)t->list->base;
    for (u32 a = 1; a < t->count; a++) {
        u8 *at = text + (list[a].str - from->text->base);
        MemCopy(at, list[a].str, list[a].size);
        list[a].str = at;
    }
}

void Intern_Release(Intern *t) {
    if (t->list) {
        ArenaRelease(t->text);
        ArenaRelease(t->list);
        ArenaRelease(t->slot_arena);
    }
    MemZero(t, sizeof(*t));
}
