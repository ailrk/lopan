#include "lopan.h"
#include <stddef.h>

/*
 * How an agent's question reaches the window that shows a map, and the answer comes back (docs/agents.md).
 *
 * A window that shows what another program serves has a desk: files under a random name in the user's state directory,
 * maps/. Nothing there says what the map is of: an agent may read the folder, and the user may not have said yes.
 *
 *   ID.lock      held as long as the window has the desk
 *   ID.q-NUMBER  a question, `key TAB value` a line, written whole. The window takes it away as it reads it
 *   ID.a-NUMBER  the answer: HOW TAB WHAT TAB SAYS (AskPart), a line's end, the text. The agent takes it away. One that nobody fetches in ANSWER_WAITS the
 *                window does
 *   ID.take      another `lopan-agent serve` wants the desk, for the same window: its line was cut, and the one that has the desk may not
 *                know yet. That one ends (Desk_Wanted)
 *   r-ID.lock    held as long as the agent's program (one `lopan-agent mcp`) runs
 *
 * Each question has the reader's id and a word that it made up when it began, and the agent's session, which may change while
 * the program goes on (/clear): by the three the window knows who has the user's yes (Desk_Key). A yes is not written down
 * here, nor anywhere.
 *
 * The folder and the files are for the user's eyes alone. Another program that runs as the same user could read a word there,
 * as it could start the program behind the map itself: the question keeps lopan from being the way in, no more.
 *
 * A desk whose lock is free is of a window that ended, however it did. Whoever comes upon it takes it away.
 */

#define FORMAT       "1"    /* of question and answer; another, when they are written otherwise */
#define QUESTION_MAX KB(16) /* a question is a few words */
#define ANSWER_WAITS 10000  /* ms */

internal String8 maps_dir(Arena *arena) {
    String8 state = OS_UserDir(arena, OS_Dir_State);
    return state.size ? Str8PathJoin(arena, state, Str8Lit("lopan/maps")) : Str8(0, 0);
}

internal String8 desk_file(Arena *arena, String8 id, char const *what, String8 number) {
    return Str8F(arena, "%.*s/%.*s%s%.*s", Str8Expand(maps_dir(arena)), Str8Expand(id), what, Str8Expand(number));
}

internal String8 reader_lock(Arena *arena, String8 id) {
    return Str8F(arena, "%.*s/r-%.*s.lock", Str8Expand(maps_dir(arena)), Str8Expand(id));
}

/* a name as random_name makes them: nothing in it leads out of the folder */
internal b32 is_name(String8 s) {
    for (usize i = 0; i < s.size; i++)
        if (!((s.str[i] >= '0' && s.str[i] <= '9') || (s.str[i] >= 'a' && s.str[i] <= 'f')))
            return b_false;
    return s.size == 12;
}

/* Another one each time, in this program and in any other: by when and where in memory it is made. (That nobody could guess
 * it is not needed: who may write into the folder may read it, too) */
internal String8 random_name(Arena *arena) {
    static u32 made;
    String8 seed = Str8F(arena, "%llu %llu %p %p %u", (unsigned long long)OS_UnixTime(), (unsigned long long)OS_NowMs(),
                         (void *)arena, (void *)&made, made);
    made++;
    return Str8Prefix(HashToHex(arena, HashBytes(seed)), 12);
}

/* the desk's files taken away, but for its lock */
internal void desk_clear(Arena *arena, String8 id) {
    String8 dir = maps_dir(arena);
    OS_DirEntries files = OS_DirListKinds(arena, dir);
    for (u32 i = 0; i < files.count; i++) {
        String8 rest = Str8Skip(files.names[i], 12);
        if (Str8HasPrefix(files.names[i], id) && rest.size && !Str8Match(rest, Str8Lit(".lock")))
            OS_Remove(Str8PathJoin(arena, dir, files.names[i]));
    }
}

/* does the window run that has it? If not, what it left is taken away */
internal b32 desk_lives(Arena *arena, String8 id) {
    String8 path = desk_file(arena, id, ".lock", Str8Lit(""));
    isize lock = OS_LockTake(path, 0);
    if (lock == -1)
        return b_true;
    desk_clear(arena, id);
    OS_LockDrop(lock);
    OS_Remove(path);
    return b_false;
}

/* a lock on a file of a new name; the name is `id`, in `arena`. -1: none was to be had */
internal isize new_lock(Arena *arena, String8 *id, b32 reader) {
    String8 dir = maps_dir(arena);
    if (!dir.size || !OS_MakeDirPrivate(dir))
        return -1;
    *id = random_name(arena);
    String8 path = reader ? reader_lock(arena, *id) : desk_file(arena, *id, ".lock", Str8Lit(""));
    return OS_StatPath(path).kind == OS_Kind_None ? OS_LockTake(path, 0) : -1;
}

/* ---- the question, as it is written ---- */

typedef struct {
    char const *key;
    usize at;
    b32 number;
} AskField;

#define TEXT_FIELD(name)   { #name, offsetof(MapAsk, name), b_false }
#define NUMBER_FIELD(name) { #name, offsetof(MapAsk, name), b_true }
internal AskField const ask_fields[] = {
    TEXT_FIELD(reader), TEXT_FIELD(word),   TEXT_FIELD(from),  TEXT_FIELD(session), TEXT_FIELD(title),
    TEXT_FIELD(why),    TEXT_FIELD(tool),   TEXT_FIELD(place), TEXT_FIELD(tab),     TEXT_FIELD(key),
    TEXT_FIELD(part),   TEXT_FIELD(words),  TEXT_FIELD(by),    TEXT_FIELD(pass),    NUMBER_FIELD(page),
    NUMBER_FIELD(nth),  NUMBER_FIELD(line),
};

String8 Ask_Write(Arena *arena, MapAsk const *ask) {
    Out o = OutMake();
    OutStr(&o, Str8Lit("ask\t" FORMAT "\n"));
    for (u32 i = 0; i < ArrayCount(ask_fields); i++) {
        AskField const *f = &ask_fields[i];
        void const *at = (u8 const *)ask + f->at;
        if (f->number && *(u32 const *)at)
            OutF(&o, "%s\t%u\n", f->key, *(u32 const *)at);
        else if (!f->number && ((String8 const *)at)->size) {
            OutF(&o, "%s\t", f->key);
            OutField(&o, *(String8 const *)at);
            OutStr(&o, Str8Lit("\n"));
        }
    }
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return text;
}

b32 Ask_Read(Arena *arena, String8 text, MapAsk *ask) {
    MemZero(ask, sizeof(*ask));
    if (!Str8Match(Str8Eat(&text, '\n'), Str8Lit("ask\t" FORMAT)))
        return b_false;
    while (text.size) {
        String8 line = Str8Eat(&text, '\n'), key = Str8Eat(&line, '\t');
        for (u32 i = 0; i < ArrayCount(ask_fields); i++) {
            AskField const *f = &ask_fields[i];
            if (!Str8Match(key, Str8C(f->key)))
                continue;
            void *at = (u8 *)ask + f->at;
            if (f->number)
                *(u32 *)at = (u32)Min(Str8ToU64(line, 10), (u64)0x7fffffff);
            else
                *(String8 *)at = Str8Unescape(arena, line);
        }
    }
    return is_name(ask->reader) && is_name(ask->word) && ask->tool.size;
}

/* ---- the window ---- */

b32 Desk_Open(Desk *d) {
    *d = (Desk){ .lock = -1 };
    d->arena = ArenaAlloc(MB(1));
    d->lock = new_lock(d->arena, &d->id, b_false);
    if (d->lock == -1) {
        ArenaRelease(d->arena);
        d->arena = 0;
        return b_false;
    }
    return b_true;
}

#define LOOK_MS 300  /* who looks whether a window stands holds the lock for a moment, too */
#define TAKE_MS 5000 /* the one that has the desk looks for ID.take several times a second */

/* the lock of a desk that there was. A looker may have taken the file away while this waited for it: a lock on that is none */
internal isize desk_lock_again(Arena *arena, String8 id, u32 ms) {
    String8 path = desk_file(arena, id, ".lock", Str8Lit(""));
    for (u64 end = OS_NowMs() + ms;;) {
        u64 now = OS_NowMs();
        isize lock = OS_LockTake(path, now < end ? (u32)(end - now) : 0);
        if (lock == -1 || OS_StatPath(path).kind == OS_Kind_File)
            return lock;
        OS_LockDrop(lock);
    }
}

b32 Desk_OpenAgain(Desk *d, String8 id) {
    *d = (Desk){ .lock = -1 };
    ArenaTemp t = ScratchGet(0, 0);
    String8 dir = maps_dir(t.arena);
    if (is_name(id) && dir.size && OS_MakeDirPrivate(dir)) {
        d->lock = desk_lock_again(t.arena, id, LOOK_MS);
        if (d->lock == -1) {
            String8 take = desk_file(t.arena, id, ".take", Str8Lit(""));
            if (OS_FileWritePrivate(take, Str8(0, 0)))
                d->lock = desk_lock_again(t.arena, id, TAKE_MS);
            OS_Remove(take);
        }
    }
    ScratchRelease(t);
    if (d->lock == -1)
        return b_false;
    d->arena = ArenaAlloc(MB(1));
    d->id = Str8Copy(d->arena, id);
    return b_true;
}

b32 Desk_Wanted(String8 id) {
    ArenaTemp t = ScratchGet(0, 0);
    b32 wanted = OS_StatPath(desk_file(t.arena, id, ".take", Str8Lit(""))).kind == OS_Kind_File;
    ScratchRelease(t);
    return wanted;
}

void Desk_Close(Desk *d) {
    if (!d->arena)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    OS_LockDrop(d->lock);
    desk_lives(t.arena, d->id);
    ScratchRelease(t);
    ArenaRelease(d->arena);
    *d = (Desk){ .lock = -1 };
}

String8 Desk_Dir(Arena *arena) {
    return maps_dir(arena);
}

String8 Desk_Word(Arena *arena) {
    return random_name(arena);
}

u64 Desk_Program(MapAsk const *ask) {
    u8 both[24];
    MemCopy(both, ask->reader.str, 12); /* (each is 12 long: ask_read) */
    MemCopy(both + 12, ask->word.str, 12);
    return Str8Hash(Str8(both, sizeof(both))) | 1;
}

u64 Desk_Key(MapAsk const *ask) {
    u64 both[] = { Desk_Program(ask), Str8Hash(ask->session) };
    return Str8Hash(Str8((u8 *)both, sizeof(both))) | 1;
}

b32 Desk_Next(Desk *d, Arena *arena, MapAsk *ask) {
    if (!d->arena)
        return b_false;
    String8 dir = maps_dir(arena), mark = Str8Lit(".q-");
    OS_DirEntries files = OS_DirListKinds(arena, dir);
    for (u32 i = 0; i < files.count; i++) {
        String8 name = files.names[i], number = Str8Skip(name, 15);
        if (files.kinds[i] != OS_Kind_File || !Str8HasPrefix(name, d->id) || !Str8HasPrefix(Str8Skip(name, 12), mark) ||
            !is_name(number))
            continue;
        String8 path = Str8PathJoin(arena, dir, name);
        String8 text = OS_StatPath(path).size <= QUESTION_MAX ? OS_FileRead(arena, path) : Str8(0, 0);
        /* (one that can't be taken away would be answered for ever) */
        if (!OS_Remove(path) || !Ask_Read(arena, text, ask) || !Reader_Runs(ask->reader))
            continue;
        ask->number = Str8Copy(arena, number);
        return b_true;
    }
    return b_false;
}

internal void answer_drop(Desk *d, u32 k) {
    ArenaTemp t = ScratchGet(0, 0);
    OS_Remove(desk_file(t.arena, d->id, ".a-", Str8(d->answers[k].number, 12)));
    d->answer_count--;
    for (; k < d->answer_count; k++) /* (in their order: the oldest is the first) */
        d->answers[k] = d->answers[k + 1];
    ScratchRelease(t);
}

b32 Desk_Answer(Desk *d, MapAsk const *ask, char const *how, AskPart part, String8 text) {
    if (!d->arena || !is_name(ask->number))
        return b_false;
    if (d->answer_count == ArrayCount(d->answers)) /* the one that has waited longest */
        answer_drop(d, 0);
    ArenaTemp t = ScratchGet(0, 0);
    String8 whole = Str8F(t.arena, "%s\t%llx\t%llx\n%.*s", how, (unsigned long long)part.what,
                          (unsigned long long)part.says, Str8Expand(text));
    b32 ok = OS_FileWritePrivate(desk_file(t.arena, d->id, ".a-", ask->number), whole);
    ScratchRelease(t);
    DeskAnswer *a = &d->answers[d->answer_count++];
    MemCopy(a->number, ask->number.str, 12);
    a->key = Desk_Key(ask);
    a->ms = OS_NowMs();
    a->says = text.size > 0;
    return ok;
}

void Desk_Sweep(Desk *d, u64 key) {
    for (u32 k = d->answer_count; k-- > 0;) {
        DeskAnswer *a = &d->answers[k];
        if (key ? a->key == key && a->says : OS_NowMs() - a->ms >= ANSWER_WAITS)
            answer_drop(d, k);
    }
}

b32 Desk_Stands(String8 id) {
    if (!is_name(id))
        return b_false;
    ArenaTemp t = ScratchGet(0, 0);
    b32 stands =
        OS_StatPath(desk_file(t.arena, id, ".lock", Str8Lit(""))).kind == OS_Kind_File && desk_lives(t.arena, id);
    ScratchRelease(t);
    return stands;
}

b32 Reader_Runs(String8 id) {
    if (!is_name(id))
        return b_false;
    ArenaTemp t = ScratchGet(0, 0);
    String8 path = reader_lock(t.arena, id);
    b32 runs = OS_StatPath(path).kind == OS_Kind_File;
    isize lock = runs ? OS_LockTake(path, 0) : -1;
    if (lock != -1) {
        OS_LockDrop(lock);
        OS_Remove(path);
        runs = b_false;
    }
    ScratchRelease(t);
    return runs;
}

/* ---- the agent's program ---- */

b32 Reader_Open(MapReader *r, Arena *arena) {
    *r = (MapReader){ .lock = -1 };
    r->lock = new_lock(arena, &r->id, b_true);
    r->word = random_name(arena);
    return r->lock != -1;
}

void Reader_Close(MapReader *r) {
    if (r->lock == -1)
        return;
    OS_LockDrop(r->lock);
    r->lock = -1;
    Reader_Runs(r->id); /* (takes the file away) */
}

String8 *Desks_List(Arena *arena, String8 own, u32 *count) {
    String8 dir = maps_dir(arena);
    OS_DirEntries files = OS_DirListKinds(arena, dir);
    String8 *ids = PushArray(arena, String8, files.count + 1);
    *count = 0;
    for (u32 i = 0; i < files.count; i++) {
        String8 name = files.names[i], id = Str8Prefix(name, 12), rest = Str8Skip(name, 12);
        if (Str8HasPrefix(name, Str8Lit("r-"))) {
            String8 reader = Str8Prefix(Str8Skip(name, 2), 12);
            if (!Str8Match(reader, own)) /* (a lock of this program's own may not hold against itself) */
                Reader_Runs(reader);
        } else if (is_name(id) && Str8Match(rest, Str8Lit(".lock"))) {
            if (desk_lives(arena, id))
                ids[(*count)++] = id;
        } else if (is_name(id) && OS_StatPath(desk_file(arena, id, ".lock", Str8Lit(""))).kind == OS_Kind_None)
            desk_clear(arena, id); /* it came as its window ended */
    }
    return ids;
}

String8 Desk_Ask(Arena *arena, String8 desk, MapAsk const *ask) {
    String8 number = random_name(arena);
    b32 ok = is_name(desk) && OS_FileWritePrivate(desk_file(arena, desk, ".q-", number), Ask_Write(arena, ask));
    return ok ? number : Str8(0, 0);
}

b32 Desk_Took(String8 desk, String8 number) {
    ArenaTemp t = ScratchGet(0, 0);
    b32 lies = OS_StatPath(desk_file(t.arena, desk, ".q-", number)).kind == OS_Kind_File;
    ScratchRelease(t);
    return !lies;
}

b32 Desk_Fetch(Arena *arena, String8 desk, String8 number, String8 *how, AskPart *part, String8 *text) {
    String8 path = desk_file(arena, desk, ".a-", number);
    if (OS_StatPath(path).kind != OS_Kind_File)
        return b_false;
    *text = OS_FileRead(arena, path);
    String8 line = Str8Eat(text, '\n');
    *how = Str8Eat(&line, '\t');
    part->what = Str8ToU64(Str8Eat(&line, '\t'), 16);
    part->says = Str8ToU64(line, 16);
    OS_Remove(path);
    return how->size > 0;
}

void Desk_Withdraw(String8 desk, String8 number) {
    ArenaTemp t = ScratchGet(0, 0);
    OS_Remove(desk_file(t.arena, desk, ".q-", number));
    OS_Remove(desk_file(t.arena, desk, ".a-", number));
    ScratchRelease(t);
}
