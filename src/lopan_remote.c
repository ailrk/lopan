#include "lopan.h"
#include <stdio.h>
#include <stdlib.h>

/* ---- a project, asked of whoever has it (docs/remote.md) ----
 *
 * lopan runs there, next to the files (`lopan serve`), and the window here
 * talks to it through any program that joins a stdin and a stdout to that
 * machine: ssh, tssh, docker exec -i, kubectl exec -i, wsl. The project's
 * work (listing, parsing, matching, git, edits) is done there; the window
 * asks for the index, a file's text and colours, its changes, and sends
 * the edits. What lopan keeps about the map (layout, labels, pins) stays
 * here, in a directory of this machine's own for that remote project.
 *
 * Each message, both ways, is a word and what goes with it:
 *
 *   WORD \t SIZE \n  SIZE bytes
 *
 * Fields in what goes with it are separated by tabs and escaped as in the
 * index format. The window asks, lopan there answers `ok` or `no` (and
 * why); one question at a time. */

/* ---- here: the window's side ---- */

typedef struct Remote {
    Arena *own; /* it stands in it */
    /* how a question gets there: over a pipe to a program that serves, or by a call, answered in this one */
    OS_Proc proc;
    Wire wire;
    void *here;             /* 0: over the pipe */
    String8 name, via, dir; /* what it is called here, how it is reached, and the directory there */
    String8 with, host;     /* the program that serves it (empty: lopan), the machine (empty: this one) */
    /* the files asked or sent already: kept while their node's records stay the same */
    Arena *kept;
    /* the index as it was last sent, whole, as read and not linked (0: none, or one with nothing in it), its
     * version (index-delta), and whether it is out of date: something changed
     * since, or it was asked for and did not come. ask_whole: the source's
     * versions and the one held have parted, so the next is asked for whole */
    Index *held;
    usize held_packed; /* what its strings took when it was last made anew */
    u64 version;
    b32 index_stale, ask_whole;
    b32 only_shown; /* the last delta named nodes only to show them another way, or bring them into sight or out of it: no change */
    b32 read_changed; /* the last refresh said that what is being read changed, though not the map */
    /* the nodes the last delta brought into sight (shown): not changes. Their
     * ids, a line each, given to the next index made (Index.shown); and the
     * kinds of change it said (Index.kinds) */
    String8 shown, kinds, named;
    /* what the source said after a refresh answer, until the window takes
     * it: say lines (news), and its stats panel (stat lines; the last answer
     * that had any) */
    Arena *news_arena, *stats_arena;
    String8 news, stats;
    String8 args; /* the source's arguments, as fields (open): kept to open it again */
    b32 paused;   /* the window is paused: said in each refresh's flags */
    b32 halt;     /* and what is shown is to stand still, too */
    /* how that stands, as last said, and with it why it halted by itself, and where */
    String8 halt_said, halt_why, halt_place;
    b32 leaving;       /* it was let go, and no answer has said yet that it goes on */
    b32 can_halt_told; /* the source knows that this window understands that */
    u32 writing;       /* a question is written (SpinLock) */
    b32 ahead; /* a refresh was written ahead of the next question (Proj_GoOnNow): its answer comes before that one's */
    u8 view_sent[256]; /* the last view told, to tell only a change */
    usize view_sent_size;
    u32 file_count;
    struct RemoteFile {
        String8 path, text, hunks; /* hunks: as the source said them */
        Paint *paints;
        u32 paint_count;
        b32 held; /* text, colours and changes: they come together */
        b32 lost; /* held empty, as no answer came: the source ended, or refused */
    } *files;
    u32 file_cap;
    Str8HashMap by_path; /* its place in `files`: a delta can bring thousands, and the map asks for some every frame */
    b32 dead;
    u64 asked_ms;      /* since when an answer is waited for (OS_NowMs), 0: none is; read from the window's thread */
    u32 owed;          /* answers still to come to questions that nobody waits for any more: they are dropped */
    String8 last_word; /* the first word of the last answer: `ok` or `no`, from a source that keeps to the protocol */
    u32 flags;         /* what it says of itself in its answer to open (Source_...) */
    b32 lopan;         /* a lopan answers there: by its name in the answer to `hello` */
    String8 grains;    /* the grains it offers, words; empty: lopan's own */
    String8 missing;   /* those it can't show this time, a line each: the name, what would make it possible */
} Remote;

/* A project as lopan knows it: what it is called and where its things are kept, and the way to whoever has it */
struct Project {
    Arena *arena;
    String8 root, name, grain;
    b32 quiet;
    b32 hinted;            /* the next refresh looks at everything (Proj_Touch) */
    b32 files_here;        /* its files are in `root`, a directory of this machine */
    String8 folders;       /* Proj_Folders */
    String8 folders_there; /* as the source named them, on another machine */
    u64 last_ms;           /* what the last refresh cost */
    u32 last_parsed;
    Remote *remote;
};

internal Remote *remote_make(void) {
    Arena *own = ArenaAlloc(MB(1));
    Remote *r = PushStruct(own, Remote);
    r->own = own;
    return r;
}

/* set where the one that answers is linked in (lopan_wire.h) */
CodeByCall const *Code_InHere;

/* the question answered in this program, with no pipe between. The answer is written apart and then copied: what answers
 * takes scratch arenas of its own, and `arena` may be one of them */
internal b32 remote_call(Remote *r, Arena *arena, String8 word, String8 body, String8 *answer) {
    ArenaTemp t = ScratchGet(&arena, 1);
    Out o = OutMake();
    b32 writes = Str8Match(word, Str8Lit("edit")); /* (begun, it is finished) */
    if (writes)
        OS_EndWaits(b_true);
    r->last_word = Code_InHere->ask(r->here, t.arena, word, body, &o); /* `ok` or `no`: words of the program itself */
    if (writes)
        OS_EndWaits(b_false);
    *answer = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    ScratchRelease(t);
    return Str8Match(r->last_word, Str8Lit("ok"));
}

internal void remote_keep_news(Remote *r, String8 lines);

/* the first line of an answer to a refresh: CHANGED MS PARSED [HALT [WHY [PLACE]]]. asked_halt: it was asked with `halt`. An answer
 * from before the window let go says nothing of what is now */
internal void halt_take(Remote *r, String8 *f, b32 asked_halt) {
    if (!(r->flags & Source_Halts) || (asked_halt && !r->halt))
        return;
    String8 *kept[] = { &r->halt_said, &r->halt_why, &r->halt_place };
    for (u32 i = 0; i < ArrayCount(kept); i++)
        if (!Str8Match(*kept[i], f[3 + i]))
            *kept[i] = Str8Copy(r->kept, f[3 + i]);
    r->leaving = b_false;
}

/* the answer to a refresh that was written ahead */
internal void remote_ahead_take(Remote *r) {
    if (!__atomic_load_n(&r->ahead, __ATOMIC_ACQUIRE))
        return;
    ArenaTemp t = ScratchGet(0, 0);
    String8 word, answer, f[6];
    if (!Wire_Read(&r->wire, t.arena, &word, &answer))
        r->dead = b_true;
    else if (Str8Match(word, Str8Lit("ok"))) {
        Wire_Fields(t.arena, Str8Eat(&answer, '\n'), f, 6);
        halt_take(r, f, b_false);
        r->index_stale |= Str8Match(f[0], Str8Lit("1"));
        remote_keep_news(r, answer);
    }
    __atomic_store_n(&r->ahead, b_false, __ATOMIC_RELEASE);
    ScratchRelease(t);
}

/* is there something to read within so long, or the end? Before `until` (OS_NowMs); 0: no matter when */
internal b32 answer_begins(Remote *r, u64 until) {
    if (!until || Wire_Waiting(&r->wire))
        return b_true;
    u64 now = OS_NowMs();
    return now < until && OS_ReadWithin(r->proc.out, (u32)(until - now));
}

/* an answer that nobody waits for any more */
internal b32 answer_drop(Remote *r) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 word, dropped;
    b32 came = Wire_Read(&r->wire, t.arena, &word, &dropped);
    ScratchRelease(t);
    r->owed--;
    return came;
}

/* A refresh that was written ahead is answered before the next question, and after all that is owed: it was written while the last
 * question was out, and what is owed is of that one or older. So those are dropped, and it is taken, before anything is asked: else
 * its answer would be taken for one of them. False: that isn't through by `until` */
internal b32 remote_catch_up(Remote *r, u64 until) {
    if (!__atomic_load_n(&r->ahead, __ATOMIC_ACQUIRE))
        return b_true;
    b32 came = b_true;
    while (r->owed && came) {
        if (!answer_begins(r, until))
            return b_false;
        came = answer_drop(r);
    }
    if (came && !answer_begins(r, until))
        return b_false;
    remote_ahead_take(r);
    return b_true;
}

/* Ask, and wait for the answer: until it begins no longer than `ms` (0: as long as it takes), and then to its end. Gone, it
 * stays gone. One that isn't waited for is owed: it is read and dropped before the answer to the next question */
internal AskResult remote_ask_within(Remote *r, Arena *arena, char const *word, String8 body, u32 ms, String8 *answer) {
    *answer = Str8(0, 0);
    if (r->dead) {
        *answer = Str8Lit("the connection is gone");
        return Asked_Gone;
    }
    if (r->here)
        return remote_call(r, arena, Str8C(word), body, answer) ? Asked_Yes : Asked_No;
    u64 until = ms ? OS_NowMs() + ms : 0;
    if (!remote_catch_up(r, until))
        return Asked_Late; /* (nothing was written, so nothing is owed for it) */
    /* What is on the wire before the question is asked is no answer to it: the
     * source gave one too many to the last. Taken for this one's, every answer
     * from here on would be of the question before. (Before the first question
     * it is no answer at all, and that is told: a source printing.) */
    if (!r->owed && r->last_word.size && Wire_Waiting(&r->wire))
        r->owed = 1;

    SpinLock(&r->writing);
    __atomic_store_n(&r->asked_ms, OS_NowMs(), __ATOMIC_RELAXED);
    Wire_Write(r->proc.in, Str8C(word), body);
    SpinUnlock(&r->writing);
    String8 got;
    b32 begins = b_true, came = b_true;
    while (r->owed && came && (begins = answer_begins(r, until)))
        came = answer_drop(r);
    begins = begins && came && answer_begins(r, until);
    b32 late = came && !begins;
    came = begins && Wire_Read(&r->wire, arena, &got, answer);
    SpinLock(&r->writing);
    __atomic_store_n(&r->asked_ms, 0, __ATOMIC_RELAXED);
    SpinUnlock(&r->writing);
    if (late) {
        r->owed++;
        return Asked_Late;
    }
    if (!came) {
        r->dead = b_true;
        *answer = Str8Lit("the connection is gone");
        return Asked_Gone;
    }
    r->last_word = got;
    return Str8Match(got, Str8Lit("ok")) ? Asked_Yes : Asked_No;
}

/* ask, and wait for the answer as long as it takes. False if it says no (`answer` says why) or is gone */
internal b32 remote_ask(Remote *r, Arena *arena, char const *word, String8 body, String8 *answer) {
    return remote_ask_within(r, arena, word, body, 0, answer) == Asked_Yes;
}

AskResult Proj_Ask(Project *p, Arena *arena, char const *word, String8 body, u32 ms, String8 *answer) {
    return remote_ask_within(p->remote, arena, word, body, ms, answer);
}

internal String8 one_field(Arena *arena, String8 s) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutField(&o, s);
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* what was asked of a file before; 0 if nothing */
internal struct RemoteFile *remote_file_find(Remote *r, String8 path) {
    u64 *at = Str8HashMapFind(&r->by_path, path);
    return at ? &r->files[*at] : 0;
}

/* what was asked of a file before (made if not) */
internal struct RemoteFile *remote_file(Remote *r, String8 path) {
    struct RemoteFile *known = remote_file_find(r, path);
    if (known)
        return known;
    if (r->file_count == r->file_cap) {
        u32 cap = r->file_cap ? r->file_cap * 2 : 64;
        struct RemoteFile *files = PushArray(r->kept, struct RemoteFile, cap);
        if (r->file_count)
            MemCopy(files, r->files, sizeof(*files) * r->file_count);
        r->files = files;
        r->file_cap = cap;
    }
    struct RemoteFile *f = &r->files[r->file_count];
    MemZero(f, sizeof(*f));
    f->path = Str8Copy(r->kept, path);
    r->by_path.arena = r->kept;
    *Str8HashMapAdd(&r->by_path, f->path, 0) = r->file_count++;
    return f;
}

/* the texts and colours asked before are all out of date */
internal void remote_forget(Remote *r) {
    ArenaClear(r->kept);
    r->files = 0;
    r->file_count = r->file_cap = 0;
    r->by_path = (Str8HashMap){ 0 };
}

/* one file's text and colours are out of date (its node's records changed) */
internal void remote_forget_file(Remote *r, String8 path) {
    struct RemoteFile *f = remote_file_find(r, path);
    if (f)
        f->held = b_false; /* asked again; what it was stays till then (Proj_Stale) */
}

internal int cmp_ids(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(*(String8 const *)a, *(String8 const *)b);
}

/* where `id` is among sorted ids; `count` if it isn't */
internal u32 id_among(String8 *ids, u32 count, String8 id) {
    u32 lo = 0, hi = count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        int c = Str8Cmp(ids[mid], id);
        if (c == 0)
            return mid;
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return count;
}

/* what an index's strings take: those of the nodes that changed stay in it until it is packed again */
internal usize held_strings(Index *ix) {
    return Intern_Bytes(&ix->strings) + ix->arena->pos;
}

/* the most of an index that is asked for at once, in bytes: it takes a big project's in parts, which are read as they
 * come, so neither end holds the whole of its text. LOPAN_PART: another size, for the tests */
internal u64 index_part_size(void) {
    u64 said = Str8ToU64(OS_Env("LOPAN_PART"), 10);
    return said ? said : MB(16);
}

/* a line of a delta that is not a record: a node named (node, drop, shown,
 * hidden), or a file's text (t); 0 for a record. *id: what follows the mark */
typedef enum {
    Mark_None,
    Mark_Node,
    Mark_Drop,
    Mark_File
} DeltaMark;

internal DeltaMark delta_mark(String8 line, String8 *id) {
    static struct {
        char const *word;
        DeltaMark mark;
    } const marks[] = { { "node", Mark_Node }, { "drop", Mark_Drop }, { "t", Mark_File } };
    String8 rest = line, word = Str8Eat(&rest, '\t');
    if (rest.size == 0 && line.size == word.size)
        return Mark_None; /* no tab: not a mark */
    for (u32 k = 0; k < ArrayCount(marks); k++) {
        if (Str8Match(word, Str8C(marks[k].word))) {
            *id = rest;
            return marks[k].mark;
        }
    }
    return Mark_None;
}

/* A node that is only shown another way (a layer was turned on): its text is the one held, if its hash is the same as
 * before, and it has one. `shown`: the ids of such nodes; the texts of the others among them are asked for again */
internal void remote_keep_texts(Remote *r, String8 delta, String8 *shown, u32 count) {
    ArenaTemp t = ScratchGet(0, 0);
    Sort(shown, count, sizeof(String8), cmp_ids, 0);
    String8 *was = PushArray(t.arena, String8, count + 1);
    u8 *same = PushArray(t.arena, u8, count + 1);
    for (u32 i = 0; i < r->held->node_count; i++) {
        u32 at = id_among(shown, count, r->held->nodes[i].id);
        if (at < count)
            was[at] = r->held->nodes[i].hash;
    }
    for (String8 rest = delta; rest.size;) {
        /* n ID PARENT KIND HASH ... */
        String8 line = Str8Eat(&rest, '\n');
        if (!Str8Match(Str8Eat(&line, '\t'), Str8Lit("n")))
            continue;
        u32 at = id_among(shown, count, Str8Unescape(t.arena, Str8Eat(&line, '\t')));
        Str8Eat(&line, '\t');
        Str8Eat(&line, '\t');
        String8 hash = Str8Eat(&line, '\t');
        if (at < count)
            same[at] = hash.size && Str8Match(hash, was[at]);
    }
    for (u32 i = 0; i < count; i++)
        if (!same[i])
            remote_forget_file(r, shown[i]);
    ScratchRelease(t);
}

/* a delta on the index: the old records of the nodes it names go, its own come */
internal void remote_index_apply(Remote *r, String8 delta) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 *gone = PushArrayNoZero(t.arena, String8, Wire_Lines(delta));
    String8 *only_shown = PushArrayNoZero(t.arena, String8, Wire_Lines(delta));
    u32 gone_count = 0, only_shown_count = 0, hidden_count = 0;
    Out shown = OutMake(), kinds = OutMake(), named = OutMake();
    for (String8 rest = delta; rest.size;) {
        String8 after, line = Str8Eat(&rest, '\n');
        DeltaMark mark = delta_mark(line, &after);
        /* node brings a node's records anew, drop takes them away. A mark may
         * say what kind of change it was (node ID KIND); the kinds shown and
         * hidden are only into or out of sight, which is no change */
        String8 id = Str8Eat(&after, '\t');
        String8 kind = after;
        if (mark == Mark_None || mark == Mark_File || !id.size)
            continue;
        String8 raw = Str8Unescape(t.arena, id);
        gone[gone_count++] = raw;
        if (mark == Mark_Node && Str8Match(kind, Str8Lit("shown")))
            only_shown[only_shown_count++] = raw;
        else
            remote_forget_file(r, raw); /* its text is asked again */
        hidden_count += mark == Mark_Drop && Str8Match(kind, Str8Lit("hidden"));
        if (mark != Mark_Node)
            continue;
        OutF(&named, "%.*s\n", Str8Expand(raw));
        if (!kind.size)
            continue;
        if (Str8Match(kind, Str8Lit("shown"))) {
            OutStr(&shown, raw);
            OutStr(&shown, Str8Lit("\n"));
        } else
            OutF(&kinds, "%.*s\t%.*s\n", Str8Expand(raw), Str8Expand(kind));
    }
    r->shown = Str8Copy(r->kept, OutString(&shown));
    r->kinds = Str8Copy(r->kept, OutString(&kinds));
    r->named = Str8Copy(r->kept, OutString(&named));
    ArenaRelease(shown.arena);
    ArenaRelease(kinds.arena);
    ArenaRelease(named.arena);
    r->only_shown = gone_count == only_shown_count + hidden_count;
    if (only_shown_count)
        remote_keep_texts(r, delta, only_shown, only_shown_count);
    Idx_Drop(r->held, gone, gone_count);
    Out o = OutMake();
    OutStr(&o, Str8Lit("lopan\t1\n"));
    for (String8 rest = delta; rest.size;) {
        String8 id, line = Str8Eat(&rest, '\n');
        if (!line.size || Str8HasPrefix(line, Str8Lit("lopan\t")) || delta_mark(line, &id) != Mark_None)
            continue;
        OutStr(&o, line);
        OutStr(&o, Str8Lit("\n"));
    }
    Idx_Parse(r->held, OutString(&o), Str8Lit("the remote project"));
    ArenaRelease(o.arena);
    /* a source that says something new each second must not fill the memory with what it said before */
    if (held_strings(r->held) > 2 * r->held_packed + MB(1)) {
        r->held = Idx_Repack(r->held);
        r->held_packed = held_strings(r->held);
    }
    ScratchRelease(t);
}

internal String8 remote_take_files(Remote *r, Arena *arena, String8 text);

/* the whole index, version r->version, whose first part has come: the parts after it are asked for, each read before the
 * next takes its place in `t`. False if one didn't come: the index held stays then */
internal b32 remote_index_whole(Remote *r, ArenaTemp t, String8 part, b32 more) {
    Index *next = Idx_Make();
    b32 any = b_false, came = b_true;
    remote_forget(r);
    for (;;) {
        String8 records = remote_take_files(r, t.arena, part);
        if (records.size)
            Idx_Parse(next, records, Str8Lit("the remote project"));
        any = any || records.size;
        if (!more)
            break;
        /* no record in it, only the line that says what it is: a source that goes on like this never ends */
        if (Str8FindSubstr(part, Str8Lit("\n")) + 1 >= part.size) {
            came = b_false;
            break;
        }
        ArenaPopTo(t.arena, t.pos);
        String8 answer, version = Str8F(t.arena, "%llu", (unsigned long long)r->version);
        came = remote_ask(r, t.arena, "index-part", version, &answer);
        String8 head = Str8Eat(&answer, '\n');
        came = came && Str8ToU64(Str8Eat(&head, ' '), 10) == r->version;
        if (!came)
            break;
        part = answer;
        more = Str8Match(head, Str8Lit("more"));
    }
    if (came) {
        if (r->held)
            Idx_Release(r->held);
        r->held = any ? next : 0; /* (nothing in it: none is held) */
        r->held_packed = held_strings(next);
    }
    if (!came || !any)
        Idx_Release(next);
    return came;
}

/* The index whoever asks has (`now`) is a source's with something added, and none is held beside it (Proj_IndexNew). Is it that of
 * the version the source tells the changes since? */
internal b32 is_held(Remote *r, Index *now) {
    return r->held || (now && now->version && now->version == r->version);
}

/* here it is again as it came, to put changes into */
internal void held_again(Remote *r, Index *now) {
    if (!r->held && is_held(r, now))
        r->held = Idx_Bare(now);
}

/* the index as it is now: what changed since the version held (index-delta);
 * what only came into sight is told once, to the next index made (remote_index). False if it did not come:
 * the connection ended, the source refused, or it told what changed since a
 * version not held. The index held then stays, out of date (index_stale). */
internal b32 remote_index_fetch(Remote *r, Index *now) {
    ArenaTemp t = ScratchGet(0, 0);
    if (r->kept->pos > Min((usize)MB(512), r->kept->cap / 2)) /* (a page's arenas are smaller) */
        remote_forget(r);                                     /* texts asked again and again: start over */
    r->shown = r->kinds = r->named = Str8(0, 0);
    r->only_shown = b_false;
    r->index_stale = b_true;
    for (u32 tries = 0; tries < 2 && r->index_stale; tries++) {
        b32 whole = r->ask_whole || !is_held(r, now);
        String8 have = whole ? Str8(0, 0) : Str8F(t.arena, "%llu", (unsigned long long)r->version);
        String8 answer;
        if (r->flags & Source_Parts)
            have = Str8F(t.arena, "%.*s\t%llu", Str8Expand(have), (unsigned long long)index_part_size());
        if (!remote_ask(r, t.arena, "index-delta", have, &answer))
            break;
        String8 rest = answer, head = Str8Eat(&rest, '\n');
        String8 kind = Str8Eat(&head, ' ');
        if (Str8Match(kind, Str8Lit("full"))) {
            r->version = Str8ToU64(Str8Eat(&head, ' '), 10);
            r->ask_whole = b_true; /* until all of it is here */
            if (!remote_index_whole(r, t, rest, Str8Match(head, Str8Lit("more"))))
                break;
            r->ask_whole = b_false;
            r->index_stale = b_false;
        } else if (Str8Match(kind, Str8Lit("delta"))) {
            u64 from = Str8ToU64(Str8Eat(&head, ' '), 10);
            if (whole || from != r->version) {
                r->ask_whole = b_true; /* not the version held */
                continue;
            }
            held_again(r, now);          /* (after the answer: whoever made it needs the most memory while it does) */
            remote_index_apply(r, rest); /* forgets the texts of the nodes it names */
            remote_take_files(r, t.arena, rest);
            r->version = Str8ToU64(head, 10);
            r->index_stale = b_false;
        } else {
            break; /* no answer the protocol has */
        }
    }
    ScratchRelease(t);
    return !r->index_stale;
}

internal b32 layer_want(Project *p, String8 name, b32 on, b32 by_user, Arena *arena, String8 *why) {
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 body[3] = { name, on ? Str8Lit("1") : Str8Lit("0"), Str8Lit("user") };
    Out o = OutMake();
    Wire_Put(&o, body, on && by_user ? 3 : 2);
    String8 answer;
    b32 done = remote_ask(p->remote, t.arena, "layer", OutString(&o), &answer);
    *why = Str8Copy(arena, answer);
    ArenaRelease(o.arena);
    ScratchRelease(t);
    return done;
}

b32 Proj_LayerWant(Project *p, String8 name, b32 on, Arena *arena, String8 *why) {
    return layer_want(p, name, on, b_true, arena, why);
}

/* what the root of the index held says under `key`; that index isn't linked */
internal String8 held_root_says(Remote *r, String8 key) {
    for (u32 i = 0; r->held && i < r->held->attr_count; i++) {
        Attr *a = &r->held->attrs[i];
        if (Str8Match(a->key, key) && Str8Match(Idx_Id(r->held, a->id), Str8Lit(".")))
            return a->value;
    }
    return Str8(0, 0);
}

String8 Proj_LayersAsked(Project *p, Arena *arena) {
    Index *held = p->remote ? p->remote->held : 0;
    String8 names = { 0 }, lead = Str8Lit("layer-ask:");
    for (u32 i = 0; held && i < held->attr_count; i++) {
        Attr *a = &held->attrs[i];
        if (Str8HasPrefix(a->key, lead) && Str8Match(Idx_Id(held, a->id), Str8Lit(".")))
            names = Str8Cat3(arena, names, Str8Skip(a->key, lead.size), Str8Lit("\n"));
    }
    return names;
}

/* what the source said of a layer since the last look (warn, a phrase, the layer's name), as a sentence. False: it failed */
internal b32 layer_news(String8 news, String8 name, Arena *arena, Out *message) {
    while (news.size) {
        String8 line = Str8Eat(&news, '\n');
        if (!Str8Match(Str8Eat(&line, '\t'), Str8Lit("warn")))
            continue;
        Str8Eat(&line, '\t');
        String8 said = Str8Unescape(arena, Str8Eat(&line, '\t'));
        usize at = Str8FindSubstr(said, Str8Lit("%.*s"));
        if (at == STR8_NOT_FOUND || !Str8Match(Str8Unescape(arena, line), name))
            continue;
        OutF(message, "%.*s%.*s%.*s", Str8Expand(Str8Prefix(said, at)), Str8Expand(name),
             Str8Expand(Str8Skip(said, at + 4)));
        if (Str8Match(said, Str8Lit("layer %.*s failed")))
            return b_false;
    }
    return b_true;
}

b32 Proj_LayerGet(Project *p, Index *now, String8 name, b32 by_user, Out *message) {
    Remote *r = p->remote;
    held_again(r, now);
    Arena *arena = ArenaAlloc(GB(1));
    String8 ran = Str8Cat2(arena, Str8Lit("layer-ran:"), name), why, news, stats;
    if (Proj_Look(p, 0, arena, &news,
                  &stats)) /* (what it has to say of itself comes first: not taken for the layer's) */
        remote_index_fetch(r, 0);
    b32 here = held_root_says(r, ran).size != 0, ok = here || layer_want(p, name, b_true, by_user, arena, &why);
    if (!ok)
        OutStr(message, why);
    while (ok && !here) {
        ArenaTemp t = ArenaTempBegin(arena);
        b32 changed = Proj_Look(p, 0, arena, &news, &stats);
        ok = layer_news(news, name, arena, message);
        if (ok && changed) {
            remote_index_fetch(r, 0);
            here = held_root_says(r, ran).size != 0;
        }
        if (ok && r->dead) {
            OutStr(message, Str8Lit("the connection is gone"));
            ok = b_false;
        }
        ArenaTempEnd(t);
        if (ok && !here)
            OS_SleepMs(10);
    }
    ArenaRelease(arena);
    return ok;
}

b32 Proj_IndexCame(Project *p) {
    return !p->remote || !p->remote->index_stale;
}

b32 Proj_OnlyShown(Project *p) {
    return p->remote->only_shown;
}

b32 Proj_ReadChanged(Project *p) {
    return p->remote->read_changed;
}

b32 Proj_FilesHere(Project *p) {
    return p && p->files_here;
}

String8 Proj_Folders(Project *p) {
    return p->folders;
}

b32 Proj_There(Project *p, Arena *arena, String8 *key, String8 *folders, b32 *files) {
    Remote *r = p->remote;
    if (!r->host.size)
        return b_false;
    *files = (Proj_Can(p) & Source_Files) != 0;
    *key = *files ? r->dir : Str8F(arena, "%.*s:%.*s", Str8Expand(Str8PathBase(r->with)), Str8Expand(r->dir));
    *folders = *files ? r->dir : p->folders_there;
    return b_true;
}

/* Is it lopan itself that answers? Not every one opened without --with is: a remote's command (remote.NAME.lopan) may be any source */
internal b32 is_lopan(Remote *r) {
    return !r->with.size && r->lopan;
}

u32 Proj_Can(Project *p) {
    u32 all = Source_Files | Source_Edits;
    /* (`lopan serve` of before 0.11 says none of it, and can do it all) */
    if (is_lopan(p->remote) && !(p->remote->flags & Source_Files))
        return all;
    return p->remote->flags & all;
}

/* what a source elsewhere says of itself: the words of the flags in its answer to open */
internal u32 source_flags(String8 words) {
    static struct {
        char const *word;
        u32 flag;
    } const known[] = { { "layout-given", Source_LayoutGiven },
                        { "boxes-relative", Source_BoxesRelative },
                        { "in-sight", Source_InSight },
                        { "find", Source_Finds },
                        { "index-parts", Source_Parts },
                        { "lit", Source_Lights },
                        { "can-halt", Source_Halts },
                        { "can-halt:ask", Source_Halts | Source_HaltAsks },
                        { "files", Source_Files },
                        { "edit-move", Source_Move },
                        { "edit-rename", Source_Rename },
                        { "edit-remove", Source_Remove },
                        { "edit-new", Source_New },
                        { "edit-many", Source_EditMany },
                        { "is", Source_Is },
                        { "where", Source_Where } };
    u32 flags = 0;
    for (String8 said = words; said.size;) {
        String8 word = Str8Eat(&said, ' ');
        for (u32 k = 0; k < ArrayCount(known); k++)
            if (Str8Match(word, Str8C(known[k].word)))
                flags |= known[k].flag;
    }
    return flags; /* a word it doesn't know: ignored */
}

u32 Proj_Source(Project *p) {
    return p ? p->remote->flags : 0;
}

ProjKind Proj_Kind(Project *p) {
    return (p->remote->flags & Source_InSight) ? Proj_InSight : Proj_Whole;
}

/* paused or not: said with each refresh from now (the words `paused` and
 * `halt` in its flags), to a source that builds what is in sight or that can
 * halt; the others are simply not asked meanwhile */
void Proj_Pause(Project *p, b32 on, b32 halt) {
    if (Proj_Kind(p) != Proj_InSight && !(Proj_Source(p) & Source_Halts))
        return;
    Remote *r = p->remote;
    halt = on && halt && (r->flags & Source_Halts);
    if (halt && r->paused && !r->halt) {
        /* a pause that began without it stays without: it is ended first, and another begins */
        r->paused = b_false;
        Proj_Refresh(p);
    }
    if (r->halt && !halt && Str8Match(r->halt_said, Str8Lit("halted")))
        r->leaving = b_true;
    r->paused = on;
    r->halt = halt;
    if (!halt ||
        !Str8Match(r->halt_said, Str8Lit("halted"))) /* (halted by itself, the pause that follows is of that) */
        r->halt_said = r->halt_why = r->halt_place = Str8(0, 0);
}

b32 Proj_GoOnNow(Project *p) {
    if (!p || p->remote->here)
        return b_false;
    Remote *r = p->remote;
    SpinLock(&r->writing);
    b32 busy = __atomic_load_n(&r->asked_ms, __ATOMIC_RELAXED) != 0 && !__atomic_load_n(&r->ahead, __ATOMIC_ACQUIRE);
    if (busy && r->halt) {
        Wire_Write(r->proc.in, Str8Lit("refresh"), Str8(0, 0));
        r->paused = r->halt = b_false;
        r->leaving = b_true;
        r->halt_said = r->halt_why = r->halt_place = Str8(0, 0);
        __atomic_store_n(&r->ahead, b_true, __ATOMIC_RELEASE);
    } else
        busy = b_false;
    SpinUnlock(&r->writing);
    return busy;
}

b32 Proj_Halting(Project *p) {
    return p && p->remote->halt;
}

String8 Proj_HaltSaid(Project *p, String8 *why, String8 *place, b32 *leaving) {
    *why = *place = Str8(0, 0);
    *leaving = b_false;
    if (!p)
        return Str8(0, 0);
    *why = p->remote->halt_why;
    *place = p->remote->halt_place;
    *leaving = p->remote->leaving;
    return p->remote->halt_said;
}

/* A place is where a project is, as the window keeps it (one line, its
 * parts separated by tabs):
 *
 *   [--with=PROGRAM]  LOCATION  [ARG...]
 *
 * LOCATION is a path here, or HOST:path on another machine (as scp writes
 * it; HOST is a remote the settings describe, remote.HOST, or a host ssh
 * reaches as it is). What is there on this machine under that very name
 * (a folder with a colon in it) is a path here: what exists beats a guess. PROGRAM, when given, is the source that serves it in
 * lopan's place (`lopan --with PROGRAM`); the ARGs are that source's, each
 * escaped as a field.
 *
 * Is it served by a source (lopan elsewhere, or another program), not read
 * here as a directory? *with, *host and *dir (any may be 0): the program
 * (empty: lopan), the machine (empty: this one), and the path with its
 * arguments after it. Slices of `place`. */
b32 Proj_PlaceIsRemote(String8 place, String8 *with, String8 *host, String8 *dir) {
    String8 program = Str8(0, 0);
    if (Str8HasPrefix(place, Str8Lit("--with="))) {
        program = Str8Skip(Str8Eat(&place, '\t'), 7);
    }
    String8 location = place;
    location = Str8Eat(&location, '\t');
    /* HOST:path. Not a Windows drive (C:\x), nor a path with a colon further on */
    String8 machine = Str8(0, 0);
    usize colon = Str8FindByte(location, ':');
    b32 named = colon != STR8_NOT_FOUND && colon > 1;
    if (colon == 1) {
        /* one letter is a drive, unless the settings say how that machine is reached */
        ArenaTemp t = ScratchGet(0, 0);
        named = Proj_RemoteSetting(t.arena, Str8Prefix(location, 1), 0).size != 0;
        ScratchRelease(t);
    }
    if (named) {
        String8 before = Str8Prefix(location, colon);
        b32 a_path = Str8FindByte(before, '/') != STR8_NOT_FOUND || Str8FindByte(before, '\\') != STR8_NOT_FOUND;
        if (!a_path)
            machine = before;
    }
    /* a file or folder here by that whole name: no other machine is meant */
    if (machine.size && OS_StatPath(location).kind != OS_Kind_None)
        machine = Str8(0, 0);
    if (!program.size && !machine.size)
        return b_false;
    if (with)
        *with = program;
    if (host)
        *host = machine;
    if (dir) {
        *dir = machine.size ? Str8Skip(place, colon + 1) : place;
        if (!dir->size || dir->str[0] == '\t')
            *dir = Str8Lit("."); /* HOST: alone is the home directory there */
    }
    return b_true;
}

/* one of a remote's settings: remote.NAME, or remote.NAME.WHAT; empty if not set */
String8 Proj_RemoteSetting(Arena *arena, String8 name, char const *what) {
    String8 key =
        what ? Str8F(arena, "remote.%.*s.%s", Str8Expand(name), what) : Str8F(arena, "remote.%.*s", Str8Expand(name));
    return Settings_Get((char const *)key.str);
}

/* A place as people read it: what is looked at, and who draws it if that is a
 * program of its own: "./program (mapper)", "box:/src". Not how it is
 * kept, with an option and tabs between its arguments. `whole`: the path as it
 * was given; else its last part */
String8 Proj_With(Arena *arena, String8 place) {
    String8 option = Str8Lit("--with=");
    return Str8HasPrefix(place, option) ? Str8Copy(arena, Str8PathBase(Str8Skip(Str8Eat(&place, '\t'), option.size)))
                                        : Str8(0, 0);
}

String8 Proj_PlaceSaid(Arena *arena, String8 place, b32 whole) {
    String8 option = Str8Lit("--with="), with = Str8(0, 0), rest = place;
    if (Str8HasPrefix(rest, option))
        with = Str8PathBase(Str8Skip(Str8Eat(&rest, '\t'), option.size));
    String8 location = Str8Eat(&rest, '\t');
    if (!whole && Str8PathBase(location).size) /* (`/` has no last name) */
        location = Str8PathBase(location);
    if (!with.size)
        return Str8Copy(arena, location);
    return Str8F(arena, "%.*s (%.*s)", Str8Expand(location), Str8Expand(with));
}

/* where this machine keeps what it has of a remote project: the root the
 * rest of lopan sees (its saved layout, labels, an export, the inbox) */
internal String8 remote_home(Arena *arena, String8 remote, String8 root, String8 name) {
    String8 state = OS_UserDir(arena, OS_Dir_State);
    if (!state.size)
        state = Str8Lit(".");
    /* by the remote's name, not its command: reached another way (tssh for
     * ssh), it is the same project with the same map */
    String8 key = HashToHex(arena, HashBytes(Str8Cat3(arena, remote, Str8Lit("\n"), root)));
    String8 home =
        Str8F(arena, "%.*s/lopan/remote/%.*s-%.*s", Str8Expand(state), Str8Expand(name), 12, (char *)key.str);
    OS_MakeDirs(home);
    return home;
}

/* `text` as one word for the shell, whatever is in it */
String8 Sh_Quoted(Arena *arena, String8 text) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutStr(&o, Str8Lit("'"));
    for (usize k = 0; k < text.size; k++) {
        if (text.str[k] == '\'')
            OutStr(&o, Str8Lit("'\\''"));
        else
            OutStr(&o, Str8(text.str + k, 1));
    }
    OutStr(&o, Str8Lit("'"));
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

String8 Proj_RemoteWay(Arena *arena, String8 name, b32 never_asks) {
    String8 via = Proj_RemoteSetting(arena, name, 0);
    if (via.size || !name.size || name.str[0] == '-')
        return via;
    return Str8F(arena, "ssh %s%.*s", never_asks ? "-o BatchMode=yes " : "", Str8Expand(Sh_Quoted(arena, name)));
}

/* hello N: the two ends say which protocol they speak, before anything is
 * opened. True if the source speaks this one; else *error says what is the
 * matter and what to do, in words for whoever typed the command. Who that
 * is differs: with a `host` it is somebody whose lopan on another machine
 * is older than the one here, or whose shell there prints a greeting; without
 * one it is who wrote the source. */
internal b32 remote_hello(Remote *r, Arena *arena, String8 with, String8 program, String8 host, String8 *error) {
    String8 answer;
    String8 mine = Str8F(arena, "%u", REMOTE_PROTOCOL);
    r->last_word = Str8(0, 0);
    if (!remote_ask(r, arena, "hello", mine, &answer)) {
        if (r->dead)
            return b_false;
        /* what is neither ok nor no is said where the opening ends (Proj_OpenRemote): the same there for `open` */
        String8 heard = Str8Prefix(answer, Min(answer.size, (usize)120));
        if (!Str8Match(r->last_word, Str8Lit("no")))
            return b_false;
        if (host.size && !with.size) /* (a program of its own there is not lopan) */
            *error = Str8F(arena, TRF("lopan on %.*s is older than this one (%s): update lopan there"),
                           Str8Expand(host), LOPAN_VERSION);
        else
            *error = Str8F(arena,
                           "`%.*s` does not say which protocol it speaks (it answered: %.*s). It may be older "
                           "than protocol %u, or not a source for lopan",
                           Str8Expand(program), Str8Expand(heard), REMOTE_PROTOCOL);
        return b_false;
    }
    String8 f[2]; /* PROTOCOL [WHO] */
    Wire_Fields(arena, answer, f, 2);
    u64 theirs = Str8ToU64(f[0], 10);
    String8 name = f[1]; /* `lopan 0.10.1`, `lopan-code 0.11.0`: so has each said that speaks this protocol */
    name = Str8Eat(&name, ' ');
    r->lopan = Str8Match(name, Str8Lit("lopan")) || Str8Match(name, Str8Lit("lopan-code"));
    if (f[0].size && theirs == REMOTE_PROTOCOL)
        return b_true;
    String8 who = f[1].size ? f[1] : program;
    if (host.size)
        who = Str8F(arena, "%.*s (%.*s)", Str8Expand(who), Str8Expand(host));
    if (!f[0].size) {
        *error = Str8F(arena, TRF("%.*s did not say which protocol it speaks; this lopan (%s) speaks %u"),
                       Str8Expand(who), LOPAN_VERSION, REMOTE_PROTOCOL);
        return b_false;
    }
    /* the older of the two is the one to update: said, as the numbers alone tell nobody what to do */
    String8 older = theirs < REMOTE_PROTOCOL ? who : Tr(Str8Lit("this lopan"));
    *error = Str8F(arena, TRF("%.*s speaks protocol %.*s, this lopan (%s) speaks %u. The older one is %.*s: update it"),
                   Str8Expand(who), Str8Expand(f[0]), LOPAN_VERSION, REMOTE_PROTOCOL, Str8Expand(older));
    return b_false;
}

/* ---- a source that is being opened (ProjOpening) ---- */

internal void opening_starts(ProjOpening *o, OS_Proc proc) {
    if (!o)
        return;
    o->proc = proc;
    __atomic_store_n(&o->set, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&o->unwanted, __ATOMIC_SEQ_CST)) /* the window was closed before it was started */
        OS_ProcKill(&o->proc);
}

internal void opening_over(ProjOpening *o) {
    if (o)
        __atomic_store_n(&o->set, 0, __ATOMIC_RELEASE);
}

void Proj_InterruptOpening(ProjOpening *o) {
    __atomic_store_n(&o->unwanted, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&o->set, __ATOMIC_SEQ_CST))
        OS_ProcKill(&o->proc);
}

/* the program a source is run by: its name's own setting (source.NAME), else as it was given */
String8 Proj_SourceProgram(Arena *arena, String8 with) {
    String8 named = Settings_Get((char const *)Str8F(arena, "source.%.*s", Str8Expand(with)).str);
    return named.size ? named : with;
}

/* `PROGRAM serve` run here. exec: the shell becomes the source, so ending it ends that */
internal OS_Proc source_start(Arena *arena, String8 program, b32 quiet) {
    String8 command = Str8F(arena, "exec %.*s serve", Str8Expand(Sh_Quoted(arena, program)));
    String8 argv[3] = { Str8Lit("sh"), Str8Lit("-c"), command };
    OS_Proc proc = OS_ProcStart(argv, 3, Str8(0, 0), quiet);
    if (!proc.pid) {
        /* no sh (Windows without MSYS2 or Git): it is started without one */
        String8 direct[2] = { program, Str8Lit("serve") };
        proc = OS_ProcStart(direct, 2, Str8(0, 0), quiet);
    }
    return proc;
}

/* ---- which sources there are, and what each says before anything is opened ---- */

/* A source started, asked and ended again, with nothing opened: `hello`, then `word`, if there is one and it speaks this lopan's
 * protocol. All of it has `ms`; one that is late is ended. *fit: how it answered `hello` */
internal AskResult source_ask(String8 program, char const *word, String8 body, u32 ms, Arena *arena, SourceFit *fit,
                              String8 *answer) {
    *fit = (SourceFit){ .state = Fit_NotRun, .program = program };
    *answer = Str8(0, 0);
    AskResult result = Asked_Gone;
    Remote *r = remote_make();
    r->kept = ArenaAlloc(MB(64));
    r->proc = source_start(arena, program, b_true);
    r->wire.fd = r->proc.out;
    r->wire.until = OS_NowMs() + ms;
    r->wire.most = KB(64); /* names, and a line for each: whatever says more is no source */
    if (r->proc.pid) {
        String8 said, f[2] = { 0 }; /* PROTOCOL [WHO] */
        b32 yes = remote_ask(r, arena, "hello", Str8F(arena, "%u", REMOTE_PROTOCOL), &said);
        b32 no = !yes && Str8Match(r->last_word, Str8Lit("no"));
        if (yes)
            Wire_Fields(arena, said, f, 2);
        u32 protocol = (u32)Min(Str8ToU64(f[0], 10), (u64)0xffffffff);
        b32 silent = r->dead && OS_NowMs() >= r->wire.until, gone = r->dead;
        if (!r->dead)
            result = yes && word && protocol == REMOTE_PROTOCOL && remote_ask(r, arena, word, body, answer) ? Asked_Yes
                                                                                                            : Asked_No;
        if (r->dead)
            result = OS_NowMs() >= r->wire.until ? Asked_Late : Asked_Gone;
        if (result == Asked_Late)
            OS_ProcKill(&r->proc);
        else if (word && !r->dead)
            Wire_Write(r->proc.in, Str8Lit("quit"), Str8(0, 0));
        i32 code = OS_ProcStop(&r->proc);
        if (silent)
            fit->state = Fit_Silent;
        else if (gone)
            fit->state = code == 126 || code == 127 ? Fit_NotRun : Fit_NoSource; /* (the shell's own) */
        else if (!yes)
            /* `no` is what one from before there was a hello says; anything else is no answer */
            fit->state = no ? Fit_Older : Fit_NoSource;
        else {
            fit->protocol = protocol;
            fit->who = f[1];
            fit->state = protocol < REMOTE_PROTOCOL ? Fit_Older : protocol > REMOTE_PROTOCOL ? Fit_Newer : Fit_Yes;
        }
    }
    ArenaRelease(r->kept);
    ArenaRelease(r->own);
    return result;
}

/* Does the source speak this lopan's protocol? It is asked `hello` alone */
SourceFit Proj_SourceFit(String8 with, u32 ms, Arena *arena) {
    SourceFit fit;
    String8 none;
    source_ask(Proj_SourceProgram(arena, with), 0, Str8(0, 0), ms, arena, &fit, &none);
    return fit;
}

AskResult Proj_AskUnopened(String8 program, char const *word, String8 body, u32 ms, Arena *arena, String8 *answer) {
    SourceFit fit;
    return source_ask(program, word, body, ms, arena, &fit, answer);
}

/* The sources the reader has: those opened with --with on this machine (the
 * recent places tell) and those the settings name (source.NAME). Each once,
 * by the program that is run */
String8 *Proj_SourcesKnown(Arena *arena, u32 *count) {
    String8 state = OS_UserDir(arena, OS_Dir_State), settings = Settings_Path(arena);
    String8 texts[2] = { state.size ? OS_FileRead(arena, Str8PathJoin(arena, state, Str8Lit("lopan/recent"))) : state,
                         settings.size ? OS_FileRead(arena, settings) : settings };
    u32 most = 0;
    for (u32 t = 0; t < 2; t++)
        for (usize i = 0; i <= texts[t].size; i++)
            most += i == texts[t].size || texts[t].str[i] == '\n';
    String8 *known = PushArray(arena, String8, most), lead = Str8Lit("source.");
    *count = 0;
    for (u32 t = 0; t < 2; t++) {
        while (texts[t].size) {
            String8 line = Str8Trim(Str8Eat(&texts[t], '\n')), with = { 0 }, host = { 0 };
            if (t == 0) {
                if (!Proj_PlaceIsRemote(line, &with, &host, 0) || host.size)
                    continue; /* (one on another machine would have to be reached first) */
            } else if (Str8HasPrefix(line, lead)) {
                usize end = lead.size;
                while (end < line.size && line.str[end] != ' ' && line.str[end] != '\t')
                    end++;
                with = Str8Skip(Str8Prefix(line, end), lead.size);
            }
            String8 program = Proj_SourceProgram(arena, with);
            b32 there = !with.size;
            for (u32 k = 0; k < *count && !there; k++)
                there = Str8Match(Proj_SourceProgram(arena, known[k]), program);
            if (!there)
                known[(*count)++] = with;
        }
    }
    return known;
}

internal void remote_close(Remote *r) {
    if (r->here) {
        Code_InHere->over(r->here);
    } else {
        if (!r->dead)
            Wire_Write(r->proc.in, Str8Lit("quit"), Str8(0, 0));
        OS_ProcStop(&r->proc);
    }
    ArenaRelease(r->kept);
    if (r->held)
        Idx_Release(r->held);
    if (r->news_arena)
        ArenaRelease(r->news_arena);
    if (r->stats_arena)
        ArenaRelease(r->stats_arena);
    ArenaRelease(r->own);
}

#define OPEN_FIELDS 6 /* of its answer to `open` */

/* The folders here that a source says its map belongs to (a line each), as far as they are any. That only orders the agents'
 * sessions (Sessions_List). `/` would be around them all, and what a source on another machine says is meant for there */
internal String8 folders_here(Arena *arena, String8 folders) {
    String8 all = Str8(0, 0);
    for (u32 n = 0; folders.size && n < 16; n++) {
        String8 folder = Str8Trim(Str8Eat(&folders, '\n'));
        while (folder.size > 1 && folder.str[folder.size - 1] == '/')
            folder.size--;
        if (folder.size > 1 && OS_IsAbsolute(folder) && OS_StatPath(folder).kind == OS_Kind_Dir)
            all = all.size ? Str8Cat3(arena, all, Str8Lit("\n"), folder) : Str8Copy(arena, folder);
    }
    return all;
}

/* the project of a source that has answered `open` (f: ROOT NAME [FLAGS [GRAINS [MISSING [FOLDERS]]]]) and sent its first map. What
 * `r` says of the way there is copied */
internal Project *remote_project(Remote *r, String8 *f, String8 grain, u32 flags) {
    Arena *parena = ArenaAlloc(MB(16)); /* (some names: what is big is kept in `r`) */
    Project *p = PushStruct(parena, Project);
    p->arena = parena;
    p->remote = r;
    r->name = Str8Copy(parena, r->name);
    r->with = Str8Copy(parena, r->with);
    r->host = Str8Copy(parena, r->host);
    r->via = Str8Copy(parena, r->via);
    r->dir = Str8Copy(parena, f[0]);
    r->args = Str8Copy(parena, r->args);
    r->grains = Str8Copy(parena, f[3]);
    r->missing = Str8Copy(parena, f[4]);
    p->name = Str8Copy(parena, f[1]);
    /* a directory of this machine is the project's root, whoever answers for it: its places, pins and labels are kept as
     * they always were, and agents and the window find each other by it */
    b32 files_here = !r->host.size && (r->flags & Source_Files) && OS_StatPath(r->dir).kind == OS_Kind_Dir;
    p->files_here = files_here;
    p->root = files_here ? r->dir : remote_home(parena, r->name, f[0], f[1]);
    p->folders_there = r->host.size ? Str8Copy(parena, f[5]) : Str8(0, 0);
    p->folders = files_here ? p->root : r->host.size ? Str8(0, 0) : folders_here(parena, f[5]);
    p->grain = Str8Copy(parena, grain);
    p->quiet = (flags & Proj_Quiet) != 0;
    return p;
}

/* Open the project at `dir` (its arguments after it, a tab before each)
 * with the source `with` on the machine `host`; either may be empty, not
 * both.
 *
 *   host   reached by the command in remote.HOST (one the shell reads:
 *          `ssh host`, `docker exec -i box`), else `ssh HOST`. Empty: the
 *          source is run here
 *   with   the program that serves the project, run as `PROGRAM serve`: a
 *          name the settings give another for (source.NAME), or a program
 *          on the PATH, or a path. Empty: lopan there (remote.HOST.lopan,
 *          else `lopan` on its PATH)
 *
 * 0 if not; *error says why. */
Project *Proj_OpenRemote(String8 with, String8 host, String8 dir, String8 grain, u32 flags, ProjOpening *opening,
                         Arena *arena, String8 *error) {
    *error = Str8(0, 0);
    String8 program = with;
    if (with.size) {
        program = Proj_SourceProgram(arena, with);
    } else {
        program = Proj_RemoteSetting(arena, host, "lopan");
        if (!program.size)
            program = Str8Lit("lopan");
    }
    /* exec: the shell becomes the way to it, so ending it ends the
     * connection (Proj_Interrupt), not only a shell with ssh still running under it */
    String8 via = Str8(0, 0);
    String8 command;
    if (host.size) {
        /* The way there is the reader's own to write, for the shell
         * (remote.HOST). The host is not: it is whatever stood before a
         * colon, perhaps the name of a folder from somewhere else. It
         * reaches ssh as one word, whatever is in it, and never as an option. */
        via = Proj_RemoteWay(arena, host, b_false);
        if (!via.size) {
            *error = Str8F(arena, "%.*s is no name for a machine: it starts with a dash", Str8Expand(host));
            return 0;
        }
        command = Str8F(arena, "exec %.*s %.*s serve", Str8Expand(via), Str8Expand(program));
    } else {
        command = Str8F(arena, "exec %.*s serve", Str8Expand(Sh_Quoted(arena, program)));
    }
    Remote *r = remote_make();
    r->kept = ArenaAlloc(GB(16));
    /* its stderr is the terminal's: ssh may ask for a password there */
    if (host.size) {
        String8 argv[3] = { Str8Lit("sh"), Str8Lit("-c"), command };
        r->proc = OS_ProcStart(argv, 3, Str8(0, 0), b_false);
    } else {
        r->proc = source_start(arena, program, b_false);
    }
    r->wire.fd = r->proc.out;
    if (!r->proc.pid) {
        if (host.size)
            *error = Str8F(arena,
                           "lopan reaches %.*s through `sh`, and there is none on the PATH: on Windows, MSYS2 and "
                           "Git for Windows have one",
                           Str8Expand(host));
        else
            *error = Str8F(arena,
                           "`%.*s` could not be run: is it installed, and on the PATH? A script needs `sh`, which "
                           "MSYS2 and Git for Windows have",
                           Str8Expand(program));
        ArenaRelease(r->kept);
        ArenaRelease(r->own);
        return 0;
    }

    opening_starts(opening, r->proc);

    /* which protocol, first: nothing is opened (a source may start a program) by one that speaks another */
    String8 answer = Str8(0, 0);
    b32 opened = remote_hello(r, arena, with, program, host, &answer);

    /* open DIR GRAIN [ARG...]: what follows the directory in the place (a tab,
     * then arguments for the source, a field each, as the command line gave them) */
    String8 args = dir;
    dir = Str8Eat(&args, '\t');
    String8 f[OPEN_FIELDS]; /* ROOT NAME [FLAGS [GRAINS [MISSING [FOLDERS]]]] */
    if (opened) {
        String8 ask[2] = { dir, grain };
        Out o = OutMake();
        Wire_Put(&o, ask, 2);
        if (args.size) {
            OutStr(&o, Str8Lit("\t"));
            OutStr(&o, args); /* fields already */
        }
        opened = remote_ask(r, arena, "open", OutString(&o), &answer);
        ArenaRelease(o.arena);
        if (opened)
            Wire_Fields(arena, answer, f, OPEN_FIELDS);
    }
    if (!opened) {
        opening_over(opening);
        i32 code = OS_ProcStop(&r->proc);
        b32 an_answer = Str8Match(r->last_word, Str8Lit("ok")) || Str8Match(r->last_word, Str8Lit("no"));
        if (!r->dead && !an_answer && host.size) {
            /* on another machine it is seldom the source: a shell's startup file there greets whoever comes */
            *error = Str8F(arena,
                           TRF("%.*s printed something before lopan could speak (%.*s). A shell's startup file "
                               "there does that: make it print nothing when the shell is not interactive"),
                           Str8Expand(host), (int)Min(r->last_word.size, 80), (char *)r->last_word.str);
        } else if (!r->dead && !an_answer) {
            /* neither yes nor no came back, but something else: the likeliest
             * mistake of a new source is a line of its own on stdout */
            *error = Str8F(arena,
                           "`%.*s` answered with something that is no answer: \"%.*s\". A source's stdout is "
                           "the connection, so what it has to say for itself belongs on stderr (docs/remote.md)",
                           Str8Expand(program), (int)Min(r->last_word.size, 80), (char *)r->last_word.str);
        } else if (!r->dead) {
            *error = Str8Copy(arena, answer);
        } else if (code == 127 && !host.size) {
            *error = Str8F(arena, "`%.*s` was not found: is it installed, and on the PATH? (--with takes a path too)",
                           Str8Expand(program));
        } else if (code == 127) {
            /* the shell there found no such command: an ssh command does not
             * get the login PATH, so a full path is surest */
            *error = Str8F(arena,
                           "`%.*s` was not found on %.*s: set remote.%.*s.lopan to its full path there "
                           "(docs/remote.md)",
                           Str8Expand(program), Str8Expand(host), Str8Expand(host));
        } else if (!host.size) {
            *error = Str8F(arena,
                           "`%.*s` is not a source for lopan: run as `%.*s serve` it ended without answering (exit %d)",
                           Str8Expand(program), Str8Expand(program), code);
        } else {
            *error = Str8F(arena, "nothing answered through `%.*s` (exit %d)", Str8Expand(command), code);
        }
        ArenaRelease(r->kept);
        ArenaRelease(r->own);
        return 0;
    }
    /* The map itself, before the project is taken for open: one that does not
     * come is a project that could not be opened, and no empty map */
    r->flags = source_flags(f[2]);
    b32 map_came = remote_index_fetch(r, 0);
    opening_over(opening);
    if (!map_came) {
        if (r->dead)
            *error = Str8F(arena, "the connection ended before the map came through `%.*s` (exit %d)",
                           Str8Expand(command), OS_ProcStop(&r->proc));
        else {
            *error = Str8F(arena, "`%.*s` opened the project but sent no map of it", Str8Expand(program));
            OS_ProcStop(&r->proc);
        }
        ArenaRelease(r->kept);
        ArenaRelease(r->own);
        return 0;
    }

    /* what it is called here: the machine, or the program that serves it */
    r->name = host.size ? host : Str8PathBase(with);
    r->with = with;
    r->host = host;
    r->via = via;
    r->args = args;
    return remote_project(r, f, grain, flags);
}

/* a directory of this machine opened over a way that is there, without its map yet; f: what it answered (remote_project).
 * False if it refused; *error says why */
internal b32 remote_opens(Remote *r, String8 dir, String8 grain, Arena *arena, String8 *f, String8 *error) {
    Out ask = OutMake();
    String8 asked[2] = { dir, grain }, answer;
    Wire_Put(&ask, asked, 2);
    b32 opened = remote_ask(r, arena, "open", OutString(&ask), &answer);
    ArenaRelease(ask.arena);
    if (!opened) {
        *error = Str8Copy(arena, answer);
        return b_false;
    }
    Wire_Fields(arena, answer, f, OPEN_FIELDS); /* ROOT NAME [FLAGS [GRAINS [MISSING [FOLDERS]]]] */
    r->flags = source_flags(f[2]);
    r->name = r->here ? f[1] : Str8Lit("lopan-code"); /* what is said to have ended, if it does */
    return b_true;
}

/* and with its map: `r` goes to the project, or is let go of */
internal Project *open_here(Remote *r, String8 dir, String8 grain, u32 flags, ProjOpening *opening, Arena *arena,
                            String8 *error) {
    String8 f[OPEN_FIELDS];
    b32 opened = remote_opens(r, dir, grain, arena, f, error);
    b32 map_came = opened && remote_index_fetch(r, 0);
    opening_over(opening);
    if (map_came)
        return remote_project(r, f, grain, flags);
    if (opened)
        *error = Str8Lit("the program that reads the project ended before the map came");
    remote_close(r);
    return 0;
}

/* questions answered in this program, by a call; flags: a project is opened with these */
internal Remote *remote_by_call(u32 flags) {
    Remote *r = remote_make();
    r->kept = ArenaAlloc(GB(16));
    r->here = Code_InHere->make(flags);
    r->lopan = b_true;
    return r;
}

/* the program that reads code: beside this one, else on the PATH */
internal String8 code_program(Arena *arena) {
    String8 near = Str8PathJoin(arena, Str8PathDir(OS_ExePath(arena)), Str8Lit("lopan-code" OS_EXE));
    return OS_StatPath(near).kind == OS_Kind_File ? near : Str8Lit("lopan-code");
}

/* why there is no lopan-code to ask. code: how it ended, 127 if it could not be run */
internal String8 code_program_why(Arena *arena, String8 program, i32 code) {
    b32 beside = !Str8Match(program, Str8Lit("lopan-code"));
    if (!beside && code == 127)
        return Str8Lit("lopan-code, which reads a folder of code, is not beside this program and not on the PATH");
    return Str8F(arena,
                 "`%.*s`, which reads a folder of code, is there but gave no answer (exit %d). Take the one of this "
                 "lopan, " LOPAN_VERSION ", made for this system",
                 Str8Expand(program), code);
}

/* the way to whoever reads a directory of this machine: a lopan-code started for it. 0 if there is none; *error says why */
internal Remote *remote_here(u32 flags, ProjOpening *opening, Arena *arena, String8 *error) {
    if (Code_InHere)
        return remote_by_call(flags);
    String8 argv[4] = { code_program(arena), Str8Lit("serve") };
    u32 argc = 2;
    if (!(flags & Proj_Quiet))
        argv[argc++] = Str8Lit("--loud");
    if (flags & Proj_NoColours)
        argv[argc++] = Str8Lit("--no-colours");
    OS_Proc proc = OS_ProcStart(argv, argc, Str8(0, 0), b_false);
    if (!proc.pid) {
        *error = code_program_why(arena, argv[0], 127);
        return 0;
    }
    Remote *r = remote_make();
    r->kept = ArenaAlloc(GB(16));
    r->proc = proc;
    r->wire.fd = proc.out;
    opening_starts(opening, proc);
    if (remote_hello(r, arena, argv[0], argv[0], Str8(0, 0), error))
        return r;
    opening_over(opening);
    i32 code = OS_ProcStop(&r->proc);
    r->dead = b_true;
    if (!error->size)
        *error = code_program_why(arena, argv[0], code);
    remote_close(r);
    return 0;
}

Project *Proj_OpenHere(String8 dir, String8 grain, u32 flags, ProjOpening *opening, Arena *arena, String8 *error) {
    *error = Str8(0, 0);
    Remote *r = remote_here(flags, opening, arena, error);
    return r ? open_here(r, dir, grain, flags, opening, arena, error) : 0;
}

/* those records of a part that are wanted (Idx_Nodes and so on), as they stand */
internal void part_print(String8 part, u32 what, Out *o) {
    static struct {
        char const *begins;
        u32 what;
    } const records[] = { { "a\t.\tlayer", 0 }, /* (which layers can be asked for: nobody can ask who reads this) */
                          { "n\t", Idx_Nodes },
                          { "a\t", Idx_Attrs },
                          { "e\t", Idx_Edges },
                          { "r\t", Idx_Refs } };
    while (part.size) {
        String8 line = Str8Eat(&part, '\n');
        for (u32 i = 0; i < ArrayCount(records); i++)
            if (Str8HasPrefix(line, Str8C(records[i].begins))) {
                if (what & records[i].what) {
                    OutStr(o, line);
                    OutStr(o, Str8Lit("\n"));
                }
                break;
            }
    }
}

/* The index of a directory here, written as it comes, a part at a time: it is never read. False, and why, if it did not
 * come whole */
b32 Proj_Print(String8 dir, String8 grain, u32 what, Out *o, Arena *arena, String8 *error) {
    String8 f[OPEN_FIELDS];
    *error = Str8(0, 0);
    Remote *r = remote_here(0, 0, arena, error);
    if (!r)
        return b_false;
    if (!remote_opens(r, dir, grain, arena, f, error)) {
        remote_close(r);
        return b_false;
    }
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 answer;
    b32 came =
        remote_ask(r, t.arena, "index-delta", Str8F(t.arena, "\t%llu", (unsigned long long)index_part_size()), &answer);
    OutStr(o, Str8Lit("lopan\t1\n"));
    while (came) {
        String8 head = Str8Eat(&answer, '\n'); /* `full V[ more]`, then `V[ more]` */
        if (Str8HasPrefix(head, Str8Lit("full ")))
            head = Str8Skip(head, 5);
        String8 version = Str8Copy(arena, Str8Eat(&head, ' '));
        part_print(answer, what, o);
        if (!Str8Match(head, Str8Lit("more")))
            break;
        ArenaPopTo(t.arena, t.pos);
        came = remote_ask(r, t.arena, "index-part", version, &answer);
    }
    if (!came)
        *error = Str8Copy(arena, answer);
    ScratchRelease(t);
    remote_close(r);
    return came;
}

internal Paint *paints_parse(Arena *arena, String8 paint, u32 *count);

internal TextSpan *spans_parse(Arena *arena, String8 spans, u32 *count);

/* A node's page K, or that of one of its tabs, asked as a file is (files:
 * ID K [TAB]) and answered with one t record, ID TEXT SPANS HUNKS K [TAB],
 * read here and nowhere else: a page is not the node's text, which stays as
 * it is (docs/remote.md, Pages). The panel is asked for as ID K TAB panel
 * KEY [N [shown]], N only if other cells have that key, and its answer ends in the
 * same; N may be missing there. One with what is hidden, unasked for, is dropped. What the source finds in all of a tab: ID K
 * TAB find TEXT, and the answer ends in the same and in how many pages it has */
b32 Proj_Page(Project *p, PageAsk const *ask, Arena *arena, PageAnswer *page) {
    MemZero(page, sizeof(*page));
    ArenaTemp t = ScratchGet(&arena, 1);
    Out o = { .arena = t.arena };
    u8 *start = t.arena->base + t.arena->pos;
    OutField(&o, ask->id);
    OutF(&o, "\t%u", ask->k);
    if (ask->tab.size) {
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, ask->tab);
    }
    if (ask->panel) {
        OutStr(&o, Str8Lit("\tpanel\t"));
        OutField(&o, ask->key);
        if (ask->nth != NODE_NONE)
            OutF(&o, "\t%u", ask->nth);
        if (ask->shown)
            OutStr(&o, ask->nth != NODE_NONE ? Str8Lit("\tshown") : Str8Lit("\t\tshown"));
    }
    if (ask->find.size) {
        OutStr(&o, Str8Lit("\tfind\t"));
        OutField(&o, ask->find);
    }
    OutStr(&o, Str8Lit("\n"));
    String8 body = Str8(start, (usize)(t.arena->base + t.arena->pos - start));
    String8 answer;
    b32 got = b_false;
    if (remote_ask(p->remote, t.arena, "files", body, &answer)) {
        for (String8 rest = answer; rest.size && !got;) {
            String8 line = Str8Eat(&rest, '\n');
            String8 fields;
            if (delta_mark(line, &fields) != Mark_File)
                continue;
            /* ID (the one asked) TEXT SPANS HUNKS K [TAB [panel KEY [N [shown]] | find TEXT [PAGES]]] */
            String8 part[10];
            Wire_Fields(t.arena, fields, part, 10);
            String8 what = ask->panel ? Str8Lit("panel") : ask->find.size ? Str8Lit("find") : Str8(0, 0);
            String8 of = ask->panel ? ask->key : ask->find;
            b32 as_asked = Str8Match(part[6], what) && Str8Match(part[7], of);
            if (!Str8Match(part[0], ask->id) || Str8ToU64(part[4], 10) != ask->k || !Str8Match(part[5], ask->tab) ||
                !as_asked)
                continue; /* not what was asked */
            if (ask->panel && part[8].size && Str8ToU64(part[8], 10) != ask->nth)
                continue; /* about another with that key */
            if (ask->panel && part[9].size && !ask->shown)
                continue; /* it was not asked to show anything */
            page->pages = ask->find.size ? (u32)Clamp((u64)1, Str8ToU64(part[8], 10), (u64)0xffffffff) : 0;
            page->text = Str8Copy(arena, part[1]);
            page->spans = spans_parse(arena, part[2], &page->span_count);
            got = b_true;
        }
    }
    ScratchRelease(t);
    return got;
}

/* find: MAX WORDS, answered MORE and then a line a hit, ID NAME KIND WHERE */
void Proj_Find(Project *p, String8 words, u32 max, Arena *arena, FindAnswer *found) {
    MemZero(found, sizeof(*found));
    found->result = Find_Refused;
    if (!(Proj_Source(p) & Source_Finds))
        return;

    ArenaTemp t = ScratchGet(&arena, 1);
    Out o = OutMake();
    OutF(&o, "%u\t", max);
    OutField(&o, words);
    String8 answer;
    b32 looked = remote_ask(p->remote, t.arena, "find", OutString(&o), &answer);
    ArenaRelease(o.arena);
    if (!looked) {
        found->refusal = Str8Copy(arena, answer);
        ScratchRelease(t);
        return;
    }

    String8 more = Str8Eat(&answer, '\n');
    found->result = Str8Match(more, Str8Lit("0")) ? Find_All : Str8Match(more, Str8Lit("1")) ? Find_More : Find_Unsaid;
    found->hits = PushArray(arena, FindHit, max);
    while (answer.size) {
        String8 field[7], line = Str8Eat(&answer, '\n');
        Wire_Fields(arena, line, field, 7);
        if (!field[0].size)
            continue; /* nothing to go to */
        if (found->count == max) {
            found->result = Find_More; /* more than was asked for */
            break;
        }
        FindHit *hit = &found->hits[found->count++];
        *hit = (FindHit){ field[0], field[1].size ? field[1] : field[0], field[2], field[3], .tab = field[4] };
        if (hit->tab.size) { /* (a page and a cell are of a tab) */
            hit->tab_page = (u32)Str8ToU64(field[5], 10);
            hit->at = field[6];
        }
    }
    ScratchRelease(t);
}

/* the connection ended now, from any thread: a question waiting on it
 * returns (the window quits while the network has gone quiet) */
void Proj_Interrupt(Project *p) {
    if (p && !p->remote->here) /* (0: it is still being opened) */
        OS_ProcKill(&p->remote->proc);
}

b32 Proj_WrittenHere(Project *p) {
    return p && !p->remote->host.size && !p->remote->with.size;
}

b32 Proj_Gone(Project *p) {
    return p->remote->dead;
}

u64 Proj_WaitedMs(Project *p) {
    u64 asked = __atomic_load_n(&p->remote->asked_ms, __ATOMIC_RELAXED);
    u64 now = OS_NowMs();
    return asked && now > asked ? now - asked : 0;
}

/* the machine it is on; empty: this one */
String8 Proj_RemoteHost(Project *p) {
    return p->remote->host;
}

/* the remote's name and the directory there: "name\tdir"; empty for a local one */
String8 Proj_RemotePlace(Project *p, Arena *arena) {
    return Str8F(arena, "%.*s\t%.*s", Str8Expand(p->remote->name), Str8Expand(p->remote->dir));
}

/* the place that opens this project again (Proj_PlaceIsRemote): its source,
 * its machine and the root it answered, its arguments; empty for a local one */
String8 Proj_PlaceAgain(Project *p, Arena *arena) {
    Remote *r = p->remote;
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    if (r->with.size)
        OutF(&o, "--with=%.*s\t", Str8Expand(r->with));
    if (r->host.size)
        OutF(&o, "%.*s:", Str8Expand(r->host));
    OutStr(&o, r->dir);
    if (r->args.size)
        OutF(&o, "\t%.*s", Str8Expand(r->args));
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* what a source said after a refresh answer, kept until Proj_Look hands
 * it to the window: say lines added to those not taken yet; stat lines,
 * when there are any, in place of the panel there was */
internal void remote_keep_news(Remote *r, String8 more) {
    Out says = OutMake(), stats = OutMake();
    for (String8 rest = more; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        b32 stat = Str8Match(line, Str8Lit("stat")) || Str8HasPrefix(line, Str8Lit("stat\t"));
        if (!line.size)
            continue;
        OutStr(stat ? &stats : &says, line);
        OutStr(stat ? &stats : &says, Str8Lit("\n"));
    }
    if (OutString(&says).size) {
        if (!r->news_arena)
            r->news_arena = ArenaAlloc(GB(1));
        if (!r->news.size)
            ArenaClear(r->news_arena);
        r->news = Str8F(r->news_arena, "%.*s%.*s", Str8Expand(r->news), Str8Expand(OutString(&says)));
    }
    if (OutString(&stats).size) {
        if (!r->stats_arena)
            r->stats_arena = ArenaAlloc(GB(1));
        ArenaClear(r->stats_arena);
        r->stats = Str8Copy(r->stats_arena, OutString(&stats));
    }
    ArenaRelease(says.arena);
    ArenaRelease(stats.arena);
}

/* refresh, FLAGS, VIEW: CHANGED MS PARSED [HALT [WHY PLACE]], then what the source has to
 * say, a line each. FLAGS are words: `paused` while the window is, `halt`
 * beside it when what is shown is to stand still, which HALT answers, `all`
 * when every file is to be looked at (Proj_Touch). The view goes with it
 * when it changed (else an empty line: as last said). With neither flags
 * nor view, the body is empty */
internal b32 remote_refresh_view(Project *p, String8 view) {
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(0, 0);
    String8 answer, f[6];
    b32 changed = b_false, asked_halt = r->halt;
    r->read_changed = b_false;
    String8 flags = asked_halt ? Str8Lit("paused halt") : r->paused ? Str8Lit("paused") : Str8(0, 0);
    if ((r->flags & Source_Halts) && !r->can_halt_told) { /* (once, so that it knows who it speaks to) */
        flags = flags.size ? Str8Cat2(t.arena, flags, Str8Lit(" can-halt")) : Str8Lit("can-halt");
        r->can_halt_told = b_true;
    }
    if (p->hinted)
        flags = flags.size ? Str8Cat2(t.arena, flags, Str8Lit(" all")) : Str8Lit("all");
    String8 body = Str8(0, 0);
    if (flags.size || view.size)
        body = Str8F(t.arena, "%.*s\n%.*s", Str8Expand(flags), Str8Expand(view));
    if (remote_ask(r, t.arena, "refresh", body, &answer)) {
        String8 first = Str8Eat(&answer, '\n');
        Wire_Fields(t.arena, first, f, 6);
        halt_take(r, f, asked_halt);
        /* 2: the map is as it was, but not what is being read of it */
        changed = Str8Match(f[0], Str8Lit("1"));
        r->read_changed = Str8Match(f[0], Str8Lit("2"));
        p->last_ms = Str8ToU64(f[1], 10);
        p->last_parsed = (u32)Str8ToU64(f[2], 10);
        remote_keep_news(r, answer);
    }
    ScratchRelease(t);
    p->hinted = b_false;
    if (changed)
        r->index_stale = b_true; /* asked for at the next Proj_Index: what changed only */
    return changed;
}

b32 Proj_Refresh(Project *p) {
    return remote_refresh_view(p, Str8(0, 0));
}

/* boxes-relative: a box's corner is from its parent's corner; made
 * absolute, parents first, on the nodes and on the boxes read (which a
 * later Idx_Link puts on the nodes again) */
internal void boxes_absolute(Index *ix) {
    ArenaTemp t = ScratchGet(0, 0);
    u32 *order = Idx_PreOrder(ix, t.arena);
    for (u32 k = 0; k < ix->node_count; k++) {
        if (order[k] == NODE_NONE)
            continue;
        Node *n = &ix->nodes[order[k]];
        if (n->parent == NODE_NONE || !n->has_box)
            continue;
        Node *up = &ix->nodes[n->parent];
        if (!up->has_box)
            continue;
        n->x += up->x;
        n->y += up->y;
    }
    for (u32 b = 0; b < ix->box_count; b++) {
        u32 at = Idx_Find(ix, ix->boxes[b].id);
        if (at == NODE_NONE)
            continue;
        ix->boxes[b].x = ix->nodes[at].x;
        ix->boxes[b].y = ix->nodes[at].y;
    }
    ScratchRelease(t);
}

internal void index_fetch_due(Remote *r, Index *now) {
    if (r->index_stale || !is_held(r, now))
        remote_index_fetch(r, now);
}

/* what was said of the changes it came with is for this index alone */
internal void index_told(Remote *r, Index *ix) {
    ix->shown = Str8Copy(ix->arena, r->shown);
    ix->kinds = Str8Copy(ix->arena, r->kinds);
    ix->named = Str8Copy(ix->arena, r->named);
    r->shown = r->kinds = r->named = Str8(0, 0);
}

void Proj_Index(Project *p, Index *ix) {
    Remote *r = p->remote;
    index_fetch_due(r, 0);
    index_told(r, ix);
    /* in sight only: an edge's other end may be out of sight, and is no mistake */
    ix->open_edges = (r->flags & Source_InSight) != 0;
    if (r->held) {
        Idx_Copy(ix, r->held);
        Idx_ClearError(r->held); /* told once: the record may be put right, and a later one has its own */
        Idx_Link(ix);
        if (r->flags & Source_BoxesRelative)
            boxes_absolute(ix);
    } else {
        /* it came, with nothing in it: the root alone, so there is still a map to show */
        Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), p->name, Str8(0, 0), 0, 0);
        Idx_Link(ix);
    }
}

/* An index given away: nobody can ask for a layer any more who has it. Those that could be asked for (layer-ask:NAME DRAWING
 * [WORDS]) are listed as all are (layer:NAME DRAWING), or go */
internal void layers_not_asked(Index *ix, b32 listed) {
    String8 lead = Str8Lit("layer-ask:");
    u32 kept = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr a = ix->attrs[i];
        if (Str8HasPrefix(a.key, lead) && Str8Match(Idx_Id(ix, a.id), Str8Lit("."))) {
            if (!listed)
                continue;
            a.key = Str8Cat2(ix->arena, Str8Lit("layer:"), Str8Skip(a.key, lead.size));
            a.value = Str8Eat(&a.value, ' ');
        }
        ix->attrs[kept++] = a;
    }
    ix->attr_count = kept;
}

/* A lopan sends its index linked, with nothing in it that is missing its other end: it goes to whoever asks and is the only one
 * there is. Another source's is held beside the map's: what doesn't fit now may fit later (open_edges), and its boxes are moved */
Index *Proj_IndexNew(Project *p, Index *now) {
    Remote *r = p->remote;
    b32 of_lopan = is_lopan(r);
    u64 version = 0; /* 0: the one just told */
    if (of_lopan) {
        index_fetch_due(r, now);
        held_again(r, now);
        if (r->index_stale && !r->held && now) { /* it broke off on the way: what there was stays */
            r->held = Idx_Bare(now);
            version = now->version;
        }
    }
    if (of_lopan && r->held) {
        Index *ix = r->held;
        r->held = 0;
        index_told(r, ix);
        Idx_Link(ix);
        ix->version = version ? version : r->version;
        ix->adding = b_true;
        return ix;
    }
    Index *ix = Idx_Make();
    Proj_Index(p, ix);
    return ix;
}

Index *Proj_TakeIndex(Project *p, b32 layers) {
    Remote *r = p->remote;
    b32 as_it_stands = r && r->held && !r->index_stale && !(r->flags & (Source_InSight | Source_BoxesRelative));
    if (!as_it_stands) {
        Index *ix = Idx_Make();
        Proj_Index(p, ix);
        layers_not_asked(ix, layers);
        Idx_Link(ix);
        return ix;
    }
    Index *ix = r->held;
    r->held = 0; /* (the next look asks for all of it) */
    layers_not_asked(ix, layers);
    Idx_Link(ix);
    return ix;
}

/* The colours among a text's spans (LINE COL LEN CLASS ...): what a node's
 * own text shows of them. What else a span says is for pages (spans_parse) */
internal Paint *paints_parse(Arena *arena, String8 spans, u32 *count) {
    Paint *paints = PushArray(arena, Paint, Wire_Lines(spans) + 1);
    *count = 0;
    while (spans.size) {
        String8 line = Str8Eat(&spans, '\n');
        if (!line.size)
            continue;
        Paint one = { 0 };
        one.line = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        one.col = (u16)Str8ToU64(Str8Eat(&line, '\t'), 10);
        one.len = (u16)Str8ToU64(Str8Eat(&line, '\t'), 10);
        String8 cls = Str8Eat(&line, '\t');
        if (!cls.size)
            continue; /* a span that says something else, and no colour */
        u64 code = Str8ToU64(cls, 10);
        one.cls = code < Paint_Count ? (u8)code : 0; /* one of a newer source: plain */
        paints[(*count)++] = one;
    }
    return paints;
}

/* The spans of a text, a line each: LINE COL LEN CLASS [KEY [NOTE [DST
 * [EDIT [PAGE [TAB [K [AT]]]]]]]], each field escaped as an index field (`spans` is the
 * t record's field, already unescaped once). In `arena` */
internal TextSpan *spans_parse(Arena *arena, String8 spans, u32 *count) {
    TextSpan *out = PushArray(arena, TextSpan, Wire_Lines(spans) + 1);
    *count = 0;
    while (spans.size) {
        String8 line = Str8Eat(&spans, '\n');
        if (!line.size)
            continue;
        String8 f[13];
        Wire_Fields(arena, line, f, 13);
        TextSpan *sp = &out[(*count)++];
        sp->line = (u32)Str8ToU64(f[0], 10);
        sp->col = (u32)Str8ToU64(f[1], 10);
        sp->len = (u32)Str8ToU64(f[2], 10);
        sp->has_class = f[3].size != 0;
        sp->cls = (u8)Min(Str8ToU64(f[3], 10), (u64)Paint_Count); /* (past those there are: drawn plain) */
        sp->key = f[4];
        sp->note = f[5];
        sp->dst = f[6];
        sp->edit = f[7];
        sp->page = (u32)Str8ToU64(f[8], 10);
        sp->tab = f[9];
        sp->tab_page = (u32)Str8ToU64(f[10], 10);
        sp->at = f[11];
        sp->shown = Str8Match(f[12], Str8Lit("shown"));
    }
    return out;
}

/* a file's text, colours and changes, kept */
internal void remote_file_set(Remote *r, struct RemoteFile *f, String8 text, String8 paint, String8 hunks) {
    f->text = Str8Copy(r->kept, text);
    f->paints = paints_parse(r->kept, paint, &f->paint_count);
    f->hunks = Str8Copy(r->kept, hunks);
    f->held = b_true;
    f->lost = b_false;
}

/* files, an id a line: those not held, in one question; each comes as a t record.
 * One the source sends nothing for is held empty, so it is not asked again. False if one of them was asked for,
 * now or before, and no answer came */
internal b32 remote_files_fetch(Remote *r, String8 *paths, u32 count) {
    ArenaTemp t = ScratchGet(&r->kept, 1);
    Out o = { .arena = t.arena };
    u8 *start = t.arena->base + t.arena->pos;
    u32 asked = 0;
    for (u32 i = 0; i < count; i++) {
        struct RemoteFile *f = remote_file_find(r, paths[i]);
        if (paths[i].size && !(f && f->held)) {
            OutField(&o, paths[i]); /* escaped: a tab after it would be a page's number */
            OutStr(&o, Str8Lit("\n"));
            asked++;
        }
    }
    if (asked) {
        String8 body = Str8(start, (usize)(t.arena->base + t.arena->pos - start)), answer;
        b32 answered = remote_ask(r, t.arena, "files", body, &answer);
        if (answered)
            remote_take_files(r, t.arena, answer);
        for (u32 i = 0; i < count; i++) {
            struct RemoteFile *f = paths[i].size ? remote_file(r, paths[i]) : 0;
            if (f && !f->held) {
                remote_file_set(r, f, Str8(0, 0), Str8(0, 0), Str8(0, 0));
                f->lost = !answered;
            }
        }
    }
    ScratchRelease(t);
    b32 all = b_true;
    for (u32 i = 0; i < count && all; i++) {
        struct RemoteFile *f = remote_file_find(r, paths[i]);
        all = !(f && f->lost);
    }
    return all;
}

/* t records (a source sends what it just showed): kept as if asked; the
 * text without them, the rest of the index */
internal String8 remote_take_files(Remote *r, Arena *arena, String8 text) {
    if (Str8FindSubstr(text, Str8Lit("\nt\t")) == STR8_NOT_FOUND && !Str8HasPrefix(text, Str8Lit("t\t")))
        return text;
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    ArenaTemp t = ScratchGet(&arena, 1);
    for (String8 rest = text; rest.size;) {
        String8 fields, line = Str8Eat(&rest, '\n');
        if (delta_mark(line, &fields) != Mark_File) {
            OutStr(&o, line);
            OutStr(&o, Str8Lit("\n"));
            continue;
        }
        String8 part[5]; /* ID TEXT SPANS HUNKS [K] */
        Wire_Fields(t.arena, fields, part, 5);
        if (part[4].size)
            continue; /* a page: not the node's text */
        remote_file_set(r, remote_file(r, part[0]), part[1], part[2], part[3]);
    }
    ScratchRelease(t);
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* a file, asked for alone if it isn't held (the map asks for what it
 * lacks all at once, on the worker: Proj_Fetch) */
internal struct RemoteFile *remote_held(Project *p, String8 path) {
    Remote *r = p->remote;
    struct RemoteFile *f = remote_file(r, path);
    if (!f->held)
        remote_files_fetch(r, &path, 1);
    return f;
}

String8 Proj_Text(Project *p, String8 path) {
    return remote_held(p, path)->text;
}

Paint *Proj_Paint(Project *p, String8 path, u32 *count) {
    struct RemoteFile *f = remote_held(p, path);
    *count = f->paint_count;
    return f->paints;
}

ProjHunk *Proj_Hunks(Project *p, Arena *arena, String8 path, u32 *count) {
    String8 answer = remote_held(p, path)->hunks;
    ProjHunk *hunks = PushArray(arena, ProjHunk, Wire_Lines(answer) + 1);
    *count = 0;
    while (answer.size) {
        String8 line = Str8Eat(&answer, '\n');
        if (!line.size)
            continue;
        ProjHunk *h = &hunks[(*count)++];
        h->line0 = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        h->line1 = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        h->only_removed = Str8Match(Str8Eat(&line, '\t'), Str8Lit("1"));
        h->old = Str8Unescape(arena, line);
    }
    return hunks;
}

b32 Proj_Held(Project *p, String8 path) {
    struct RemoteFile *f = remote_file_find(p->remote, path);
    return f && f->held;
}

b32 Proj_Stale(Project *p, String8 path, String8 *text, Paint **paints, u32 *paint_count) {
    struct RemoteFile *f = remote_file_find(p->remote, path);
    if (!f || f->held || !f->text.size)
        return b_false;
    *text = f->text;
    *paints = f->paints;
    *paint_count = f->paint_count;
    return b_true;
}

b32 Proj_Fetch(Project *p, String8 *paths, u32 count) {
    return !count || remote_files_fetch(p->remote, paths, count);
}

String8 Proj_Grain(Project *p) {
    return p->grain;
}

/* the grains the source offers, as words ("" for lopan's own) */
String8 Proj_Grains(Project *p) {
    return p->remote->grains;
}

String8 Proj_GrainsMissing(Project *p) {
    return p->remote->missing;
}

/* Cut the same project another way on the connection there is (grain): a
 * source with state (an attached process, what it learned) keeps it. False
 * if it does not do that: the window opens it again instead. */
internal String8 remote_view_change(Remote *r, Arena *arena, ProjView const *v);

/* The source cuts its map another way, on the connection there is. It is
 * told what the window shows first, if that changed since it was last told
 * (a refresh, as any other): a source that builds its map around what is
 * looked at would else cut it for a selection a second old. */
b32 Proj_SetGrain(Project *p, String8 grain, String8 chosen, ProjView const *view) {
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(0, 0);
    if (view) {
        String8 change = remote_view_change(r, t.arena, view);
        if (change.size)
            remote_refresh_view(p, change); /* what it says in answer is kept for the next look */
    }
    String8 answer;
    Out o = { .arena = t.arena };
    u8 *start = t.arena->base + t.arena->pos;
    OutField(&o, grain);
    if (r->flags & Source_Lights) {
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, chosen);
    }
    String8 body = Str8(start, (usize)(t.arena->base + t.arena->pos - start));
    b32 done = remote_ask(r, t.arena, "grain", body, &answer);
    ScratchRelease(t);
    if (!done)
        return b_false;
    p->grain = Str8Copy(p->arena, grain);
    r->index_stale = b_true;
    remote_forget(r); /* every text is another one now */
    return b_true;
}

/* what the window shows, as told (X0 Y0 X1 Y1 SCALE SEL OPEN); empty when
 * it is what was told last, as only a change is told */
internal String8 remote_view_change(Remote *r, Arena *arena, ProjView const *v) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutF(&o, "%.2f\t%.2f\t%.2f\t%.2f\t%.4f\t", v->x0, v->y0, v->x1, v->y1, v->scale);
    OutField(&o, v->selection);
    OutF(&o, "\t%.1f", v->open_px); /* a container this big on screen (sqrt(w*h)*SCALE) shows its children */
    String8 view = Str8(start, (usize)(arena->base + arena->pos - start));
    if (Str8Match(view, Str8(r->view_sent, r->view_sent_size)))
        return Str8(0, 0);
    r->view_sent_size = Min(view.size, sizeof(r->view_sent));
    MemCopy(r->view_sent, view.str, r->view_sent_size);
    return view;
}

/* A look for changes: at a source elsewhere one question, refresh, with
 * what is in sight when it changed; what the source has to say comes in its
 * answer. It waits on the network: the window asks on another thread. */
b32 Proj_Look(Project *p, ProjView const *v, Arena *arena, String8 *news, String8 *stats) {
    *news = *stats = Str8(0, 0);
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(&arena, 1);
    b32 changed = remote_refresh_view(p, v ? remote_view_change(r, t.arena, v) : Str8(0, 0));
    *news = Str8Copy(arena, r->news);
    *stats = Str8Copy(arena, r->stats);
    r->news = r->stats = Str8(0, 0);
    ScratchRelease(t);
    if (r->index_stale && !r->dead)
        changed = b_true; /* what changed before did not come: asked for again */
    return changed;
}

/* the edit is made where the files are */
b32 Edit_Apply(Project *p, String8 op, Out *undo, Out *message, Out *now) {
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(0, 0);
    String8 answer, f[4];
    b32 done = b_false;
    b32 was_there = !r->dead;
    if (remote_ask(r, t.arena, "edit", op, &answer)) {
        Wire_Fields(t.arena, answer, f, 4);
        done = Str8Match(f[0], Str8Lit("1"));
        OutStr(undo, f[1]);
        OutStr(message, f[2]);
        if (now)
            OutStr(now, f[3]);
    } else if (was_there && r->dead) {
        /* asked, and no answer: it may have been done all the same, and the undo went with the answer */
        OutStr(message, Str8Lit("the connection ended before the answer came: this may have been done"));
    } else {
        OutStr(message, answer);
    }
    ScratchRelease(t);
    return done; /* the caller refreshes */
}

/* ---- what lopan keeps about a project ---- */

String8 Proj_DataPath(Project *p, Arena *arena, char const *name) {
    String8 local = Str8PathJoin(arena, p->root, Str8Lit(".lopan"));
    if (OS_StatPath(local).kind == OS_Kind_Dir)
        return Str8PathJoin(arena, local, Str8C(name));
    String8 state = OS_UserDir(arena, OS_Dir_State);
    if (!state.size)
        return Str8(0, 0);
    /* one directory per project path, with the grain: a finer map is another map */
    String8 key = HashToHex(arena, HashBytes(Str8Cat3(arena, p->root, Str8Lit("\n"), p->grain)));
    return Str8F(arena, "%.*s/lopan/%.*s-%.*s/%s", Str8Expand(state), Str8Expand(p->name), 12, (char *)key.str, name);
}

/* The index is linked already (as Proj_Index leaves it): linked again
 * only if something was read into it. Without `layout` the boxes saved
 * are not read: a refresh, where the layout on screen is newer. */
void Proj_LoadSaved(Project *p, Index *ix, b32 layout) {
    Arena *arena = ArenaAlloc(GB(4));
    char const *names[] = { "layout", "labels", "groups" };
    b32 read = b_false;
    for (u32 i = layout ? 0 : 1; i < ArrayCount(names); i++) {
        String8 path = Proj_DataPath(p, arena, names[i]);
        if (!path.size || OS_StatPath(path).kind != OS_Kind_File)
            continue;
        String8 text = OS_FileRead(arena, path);
        if (Str8HasPrefix(text, Str8Lit("lopan\t1\n"))) {
            Idx_Parse(ix, text, path);
            read = b_true;
            /* what is kept between runs: a broken line costs that line, not the project */
            if (Idx_Error(ix).size) {
                if (!p->quiet)
                    OS_EPrintF("warning: %.*s (the rest was read)\n", Str8Expand(Idx_Error(ix)));
                Idx_ClearError(ix);
            }
        }
    }
    ArenaRelease(arena);
    if (read)
        Idx_Link(ix);
}

/* May the layout of this index take the place of the one kept? Not when a
 * source's newest index did not come (the one held may be of another grain),
 * and not when there is nothing on the map, the root alone: what was kept
 * then waits for the map to come again. */
internal b32 layout_worth_keeping(Project *p, Index *ix) {
    return Proj_IndexCame(p) && ix->node_count > 1;
}

void Proj_Save(Project *p, Index *ix, u32 what) {
    if (!layout_worth_keeping(p, ix))
        what &= ~(u32)Idx_Boxes;
    Arena *arena = ArenaAlloc(MB(64));
    for (u32 pass = 0; pass < 2; pass++) {
        u32 one = pass ? Idx_Labels : Idx_Boxes;
        if (!(what & one))
            continue;
        String8 path = Proj_DataPath(p, arena, pass ? "labels" : "layout");
        if (!path.size)
            continue;
        Out o = OutMake();
        Idx_Write(ix, &o, one);
        OS_MakeDirs(Str8PathDir(path));
        OS_FileWrite(path, OutString(&o));
        ArenaRelease(o.arena);
    }
    ArenaRelease(arena);
}

void Proj_SaveGroups(Project *p, String8 groups) {
    Arena *arena = ArenaAlloc(MB(16));
    String8 path = Proj_DataPath(p, arena, "groups");
    if (path.size) {
        if (!groups.size)
            OS_Remove(path);
        else {
            OS_MakeDirs(Str8PathDir(path));
            OS_FileWrite(path, groups);
        }
    }
    ArenaRelease(arena);
}

/* ---- small things ---- */

String8 Proj_Root(Project *p) {
    return p->root;
}
u64 Proj_LastMs(Project *p) {
    return p->last_ms;
}
u32 Proj_LastParsed(Project *p) {
    return p->last_parsed;
}
void Proj_Touch(Project *p) {
    p->hinted = b_true;
}
void Proj_Close(Project *p) {
    if (!p)
        return;
    remote_close(p->remote);
    ArenaRelease(p->arena); /* p itself is in it */
}
