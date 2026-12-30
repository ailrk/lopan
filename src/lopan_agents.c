#include "lopan.h"
#include "lopan_wire.h"
#include <stdlib.h>
#include <string.h>

/*
 * The window's end of the line to `lopan-agent serve`, on whatever machine the agents run (docs/agents-wire.md). One AgentWay
 * is the way to one machine; a window has one for this computer and one for the machine its project is on.
 *
 * Nothing here waits: Way_Step takes in what has come and sends what is due, and is called between frames. A question that is held
 * at the other end (`news`) is always under way, so that whatever happens there comes at once and an idle window asks little.
 *
 * What the user wrote stays here until the other end has said `ok` to it. After a lost line it is sent again, with its number, by
 * which it is known there; but only after one `news`, as a session that has ended is known from the inbox alone.
 */

#define WAY_PROTOCOL 1
#ifndef WAY_NEWS_MS
#define WAY_NEWS_MS                                                                                                    \
    20000 /* so long `news` is held; the other end takes 60 seconds without a question for a dead line */
#endif
#ifndef WAY_ANSWER_MS       /* (a test has less time) */
#define WAY_ANSWER_MS 35000 /* nothing came for so long, though it was asked: the line is dead */
#endif
#define WAY_START_MS   60000 /* the first answer may wait for a login */
#define WAY_MOST       MB(4) /* no answer is longer: 256 KB is what the other end sends */
#define WAY_ASKED_MOST 64    /* questions without an answer yet */
#define WAY_UNREAD                                                                                                     \
    KB(48) /* so much may be under way: a pipe takes it all, though nobody reads at its end, and nothing waits */
#define WAY_OWN_TRIES 3 /* of a command of the user's own: it may ask them something each time */

typedef enum {
    Asked_Hello,
    Asked_Open,
    Asked_News,
    Asked_Write,
    Asked_Here,
    Asked_Other
} AskedKind;

typedef struct {
    AskedKind kind;
    u64 number; /* of the message, for Asked_Write */
    b32 drop;
    b32 look; /* for Asked_News: what Way_Look wants */
    usize size;
} Asked;

/* a message of the user's, until the other end has it */
typedef struct WayMail {
    struct WayMail *next;
    Arena *arena;
    String8 fields[6]; /* SESSION NUMBER KIND PLACE TEXT PASS */
    u64 number;
    b32 drop, sent;
} WayMail;

struct AgentWay {
    Arena *arena;    /* what stays as long as it does */
    String8 host;    /* the name in the settings; empty: this computer */
    b32 own_command; /* the user wrote how it is reached */
    WayState state;
    WayState failed_as;  /* what the last try ended with */
    String8 programs[2]; /* tried in this order */
    u32 program, program_count;

    OS_Proc proc;
    u8 *buf; /* what has come and is no whole answer yet */
    usize have, room;
    u64 heard_ms, begun_ms; /* when something came last; when it was started */
    Asked asked[WAY_ASKED_MOST];
    u32 asked_at, asked_count;
    usize unread; /* the size of those questions */
    b32 news_asked;
    b32 look_wanted, look_asked; /* Way_Look */

    Arena *map_arena; /* the map it is open for */
    b32 has_map;
    WayMap map;
    String8 readers;
    u64 from;   /* where the news go on */
    b32 opened; /* it was opened before: `from` holds */
    b32 has_from, news_came;
    b32 older;

    Arena *about_arena; /* what `hello` said */
    String8 version, machine, id;
    Arena *
        why_arena; /* what the command that leads there says beside it: in a file, until there is a line; and its last line */
    String8 why_file, why;

    WayMail *mail;
    u32 tries;
    u64 again_ms; /* when to try again; 0: not by itself */
    u64 gone_ms;  /* since when there is no line */
};

/* ---- starting it ---- */

/* the lopan-agent that lies beside the lopan of that setting; empty: the setting names no such file */
String8 Way_Beside(Arena *arena, String8 lopan) {
    for (usize i = 0; i < lopan.size;
         i++) /* a command with arguments, or in quotes: nobody knows what is a path in it */
        if (lopan.str[i] <= ' ' || strchr("'\"\\`;|&()<>", lopan.str[i]))
            return Str8(0, 0);
    String8 name = Str8PathBase(lopan);
    if (name.size == lopan.size || !Str8Match(name, Str8Lit("lopan")))
        return Str8(0, 0);
    return Str8Cat2(arena, lopan, Str8Lit("-agent"));
}

AgentWay *Way_Make(String8 host) {
    Arena *arena = ArenaAlloc(MB(16));
    AgentWay *w = PushStruct(arena, AgentWay);
    w->arena = arena;
    w->map_arena = ArenaAlloc(MB(16));
    w->about_arena = ArenaAlloc(MB(1));
    w->why_arena = ArenaAlloc(MB(1));
    w->host = Str8Copy(arena, host);
    w->state = Way_Off;
    return w;
}

/* which programs may be it, as the settings are now */
internal void way_programs(AgentWay *w) {
    w->program = w->program_count = 0;
    if (!w->host.size) {
#ifdef _WIN32
        String8 name = Str8Lit("lopan-agent.exe");
#else
        String8 name = Str8Lit("lopan-agent");
#endif
        String8 beside = Str8PathJoin(w->arena, Str8PathDir(OS_ExePath(w->arena)), name);
        if (OS_StatPath(beside).kind == OS_Kind_File)
            w->programs[w->program_count++] = beside;
        else
            w->programs[w->program_count++] = Str8Lit("lopan-agent");
        return;
    }
    w->own_command = Proj_RemoteSetting(w->arena, w->host, 0).size != 0;
    String8 set = Proj_RemoteSetting(w->arena, w->host, "agent");
    if (Str8Match(set, Str8Lit("no")))
        return;
    if (set.size) {
        w->programs[w->program_count++] = Str8Copy(w->arena, set);
        return;
    }
    String8 beside = Way_Beside(w->arena, Proj_RemoteSetting(w->arena, w->host, "lopan"));
    if (beside.size)
        w->programs[w->program_count++] = beside;
    w->programs[w->program_count++] = Str8Lit("lopan-agent");
}

internal void way_send(AgentWay *w, AskedKind kind, char const *word, String8 const *fields, u32 count, u64 number,
                       b32 drop) {
    Out o = OutMake();
    Wire_Put(&o, fields, count);
    w->asked[(w->asked_at + w->asked_count++) % WAY_ASKED_MOST] =
        (Asked){ .kind = kind, .number = number, .drop = drop, .size = OutString(&o).size };
    w->unread += OutString(&o).size;
    if (w->asked_count == 1)
        w->heard_ms = OS_NowMs(); /* from now on something is waited for */
    w->news_asked |= kind == Asked_News;
    Wire_Write(w->proc.in, Str8C(word), OutString(&o));
    ArenaRelease(o.arena);
}

/* a file for its stderr, readable by the user alone; empty: there can be none */
internal void way_why_begin(AgentWay *w) {
    ArenaClear(w->why_arena);
    w->why = Str8(0, 0);
    String8 state = OS_UserDir(w->why_arena, OS_Dir_State);
    String8 dir = Str8PathJoin(w->why_arena, state, Str8Lit("lopan"));
    w->why_file = Str8F(w->why_arena, "%.*s/way-%p-%llu", Str8Expand(dir), (void *)w, (unsigned long long)OS_NowMs());
    if (!state.size || !OS_MakeDirs(dir) || !OS_FileWritePrivate(w->why_file, Str8(0, 0)))
        w->why_file = Str8(0, 0);
}

internal void way_why_end(AgentWay *w, b32 read) {
    if (!w->why_file.size)
        return;
    String8 said = read ? Str8Trim(OS_FileRead(w->why_arena, w->why_file)) : Str8(0, 0);
    usize line = Str8FindByteRev(said, '\n');
    w->why = Str8Trim(line == STR8_NOT_FOUND ? said : Str8Skip(said, line + 1));
    OS_Remove(w->why_file);
    w->why_file = Str8(0, 0);
}

internal void way_start(AgentWay *w) {
    way_why_end(w, b_false);
    ArenaTemp t = ScratchGet(0, 0);
    String8 program = w->programs[w->program];
    if (w->host.size) {
        way_why_begin(w);
        String8 err = w->why_file.size ? Sh_Quoted(t.arena, w->why_file) : Str8Lit("/dev/null");
        String8 command =
            Str8F(t.arena, "exec %.*s %.*s serve 2> %.*s", Str8Expand(Proj_RemoteWay(t.arena, w->host, b_true)),
                  Str8Expand(program), Str8Expand(err));
        String8 argv[3] = { Str8Lit("sh"), Str8Lit("-c"), command };
        w->proc = OS_ProcStart(argv, 3, Str8(0, 0), b_true);
    } else {
        String8 argv[2] = { program, Str8Lit("serve") };
        w->proc = OS_ProcStart(argv, 2, Str8(0, 0), b_true);
    }
    ScratchRelease(t);
    w->have = 0;
    w->asked_at = w->asked_count = 0;
    w->unread = 0;
    w->news_asked = w->news_came = w->look_asked = b_false;
    w->again_ms = 0;
    w->begun_ms = OS_NowMs();
    w->state = Way_Starting;
    for (WayMail *m = w->mail; m; m = m->next)
        m->sent = b_false;
    if (!w->proc.pid) {
        w->state = Way_None;
        return;
    }
    String8 mine = Str8Lit(LOPAN_QUOTE(WAY_PROTOCOL));
    way_send(w, Asked_Hello, "hello", &mine, 1, 0, b_false);
}

/* ---- its end ---- */

/* A program on a dead line may take seconds to end: that is waited for apart */
internal void way_collect(void *arg) {
    OS_Proc proc = *(OS_Proc *)arg;
    free(arg);
    OS_ProcStop(&proc);
}

internal void way_end_apart(OS_Proc *proc, b32 kill) {
    if (kill)
        OS_ProcKill(proc);
    OS_Proc *own = malloc(sizeof(*own));
    if (own)
        *own = *proc;
    if (!own || !OS_ThreadStart(way_collect, own)) {
        free(own);
        OS_ProcStop(proc);
    }
    *proc = (OS_Proc){ 0 };
}

/* The line is gone */
internal void way_lost(AgentWay *w, WayState as) {
    u64 const again[] = { 1000, 5000, 15000, 30000 };
    b32 was_on = w->state == Way_On;
    if (was_on || !w->gone_ms)
        w->gone_ms = OS_NowMs();
    if (w->proc.pid)
        way_end_apart(&w->proc, b_true);
    w->state = as;
    if (was_on)
        w->tries = 0;
    /* (one that isn't there, is too old or lets nobody in will be the same in a moment) */
    b32 worth = as == Way_Gone && !(w->own_command && w->tries >= WAY_OWN_TRIES);
    w->again_ms = worth ? OS_NowMs() + again[Min(w->tries, (u32)ArrayCount(again) - 1)] : 0;
    w->tries++;
}

/* its output has ended: why */
internal void way_ended(AgentWay *w) {
    b32 spoke = w->state == Way_On || w->version.size;
    i32 code = OS_ProcStop(&w->proc);
    way_why_end(w, b_true);
    b32 missing = code == 126 || code == 127;
    if (!spoke && missing && w->program + 1 < w->program_count) {
        w->program++;
        way_start(w);
        return;
    }
    /* (2: a lopan-agent of before 0.11 says how it is used; 255: ssh, that it did not come through) */
    way_lost(w, spoke                                            ? Way_Gone
                : missing                                        ? Way_None
                : code == 2                                      ? Way_Older
                : code == 255 && w->host.size && !w->own_command ? Way_Login
                                                                 : Way_Gone);
}

void Way_Again(AgentWay *w) {
    if (w->state == Way_On || w->state == Way_Starting || !w->has_map)
        return;
    w->tries = 0;
    way_programs(w);
    if (!w->program_count) {
        w->state = Way_Off;
        return;
    }
    way_start(w);
}

internal void way_mail_drop(WayMail **at) {
    WayMail *m = *at;
    *at = m->next;
    ArenaRelease(m->arena);
}

internal void way_mail_send(AgentWay *w);

void Way_Close(AgentWay *w, b32 waits) {
    if (!w)
        return;
    if (w->state == Way_On && w->opened && w->news_came)
        way_mail_send(w); /* (what was written last goes with it) */
    while (w->mail)
        way_mail_drop(&w->mail);
    if (w->proc.pid) {
        if (w->state == Way_On && w->unread < WAY_UNREAD)
            Wire_Write(w->proc.in, Str8Lit("quit"), Str8(0, 0));
        if (waits)
            OS_ProcStop(&w->proc);
        else
            way_end_apart(&w->proc, b_false);
    }
    way_why_end(w, b_false);
    free(w->buf);
    ArenaRelease(w->why_arena);
    ArenaRelease(w->map_arena);
    ArenaRelease(w->about_arena);
    ArenaRelease(w->arena);
}

/* ---- questions ---- */

internal void way_open(AgentWay *w) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 fields[5] = { w->map.key, w->map.files ? Str8Lit("1") : Str8Lit("0"), w->map.folders, w->map.desk,
                          w->readers };
    way_send(w, Asked_Open, "open", fields, 5, 0, b_false);
    ScratchRelease(t);
}

internal void way_mail_send(AgentWay *w) {
    for (WayMail *m = w->mail; m; m = m->next)
        if (!m->sent) {
            usize size = m->fields[3].size + m->fields[4].size;
            if (w->asked_count + 3 >= WAY_ASKED_MOST || (w->unread && w->unread + size > WAY_UNREAD))
                return; /* the rest once that is answered: they stay in order */
            m->sent = b_true;
            way_send(w, Asked_Write, "write", m->fields, ArrayCount(m->fields), m->number, m->drop);
        }
}

b32 Way_Open(AgentWay *w, WayMap const *map) {
    /* what was written on another map goes as of that, or not at all. The same one again (F5, as its source had ended) goes on
     * where it was: nothing said since is lost, nor what waits for the line */
    b32 same = w->has_map && w->map.files == map->files && Str8Match(w->map.key, map->key);
    if (w->state == Way_On && w->opened && w->news_came)
        way_mail_send(w);
    while (w->mail && !same)
        way_mail_drop(&w->mail);
    ArenaClear(w->map_arena);
    w->map = (WayMap){ .key = Str8Copy(w->map_arena, map->key),
                       .folders = Str8Copy(w->map_arena, map->folders),
                       .desk = Str8Copy(w->map_arena, map->desk),
                       .files = map->files };
    w->readers = Str8(0, 0);
    w->has_map = b_true;
    w->opened = b_false;
    w->has_from &= same;
    if (w->state == Way_On)
        way_open(w);
    else if (w->state != Way_Starting)
        Way_Again(w);
    return same;
}

internal void way_ask_news(AgentWay *w, u32 ms, b32 look) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 flags = Str8F(t.arena, "%s%s", w->older ? "older " : "", look ? "now" : "");
    String8 fields[3] = { Str8F(t.arena, "%llu", (unsigned long long)w->from), Str8F(t.arena, "%u", ms),
                          Str8Trim(flags) };
    way_send(w, Asked_News, "news", fields, 3, 0, b_false);
    w->asked[(w->asked_at + w->asked_count - 1) % WAY_ASKED_MOST].look = look;
    w->look_asked |= look;
    ScratchRelease(t);
}

void Way_Look(AgentWay *w) {
    w->look_wanted = b_true;
}

b32 Way_Looked(AgentWay const *w) {
    return !w->look_wanted || (w->state != Way_On && w->state != Way_Starting);
}

internal b32 way_mail_waits(AgentWay const *w) {
    for (WayMail *m = w->mail; m; m = m->next)
        if (!m->sent)
            return b_true;
    return b_false;
}

b32 Way_Write(AgentWay *w, String8 session, u64 number, char const *kind, String8 place, String8 text, String8 pass) {
    if (!w->has_map)
        return b_false;
    Arena *arena = ArenaAlloc(MB(1));
    WayMail *m = PushStruct(arena, WayMail), **at = &w->mail;
    m->arena = arena;
    m->number = number;
    m->drop = !strcmp(kind, "drop");
    String8 fields[6] = { session, Str8F(arena, "%llu", (unsigned long long)number), Str8C(kind), place, text, pass };
    for (u32 i = 0; i < ArrayCount(fields); i++)
        m->fields[i] = Str8Copy(arena, fields[i]);
    while (*at)
        at = &(*at)->next;
    *at = m;
    return b_true;
}

internal void way_other(AgentWay *w, AskedKind kind, char const *word, String8 const *fields, u32 count) {
    if (w->state == Way_On && w->opened && w->asked_count + 1 < WAY_ASKED_MOST)
        way_send(w, kind, word, fields, count, 0, b_false);
}

void Way_Answer(AgentWay *w, String8 question, char const *how, AskPart part, String8 text) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 fields[5] = { question, Str8C(how), Str8F(t.arena, "%llx", (unsigned long long)part.what),
                          Str8F(t.arena, "%llx", (unsigned long long)part.says), text };
    way_other(w, Asked_Other, "answer", fields, 5);
    ScratchRelease(t);
}

void Way_Forget(AgentWay *w, String8 reader) {
    way_other(w, Asked_Other, "forget", &reader, 1);
}

void Way_Readers(AgentWay *w, String8 readers) {
    if (!Str8Match(readers, w->readers))
        w->readers = Str8Copy(w->map_arena, readers);
}

void Way_AskHere(AgentWay *w) {
    way_other(w, Asked_Here, "here", &w->map.folders, 1);
}

b32 Way_Setup(AgentWay *w, String8 agent, b32 dry) {
    if (w->state != Way_On || !w->opened)
        return b_false;
    String8 fields[2] = { agent, Str8Lit("dry") };
    way_other(w, Asked_Other, "setup", fields, dry ? 2 : 1);
    return b_true;
}

void Way_Older_Too(AgentWay *w, b32 older) {
    if (w->older == older)
        return;
    w->older = older;
    if (w->state == Way_On && w->has_from && w->news_asked)
        way_ask_news(w, WAY_NEWS_MS, b_false); /* (the one that is held is answered then) */
}

/* ---- what comes ---- */

typedef struct {
    Arena *arena;
    AgentNews *first, *last;
} NewsList;

internal AgentNews *news_add(NewsList *l, NewsKind kind) {
    AgentNews *n = PushStruct(l->arena, AgentNews);
    n->kind = kind;
    if (l->last)
        l->last->next = n;
    else
        l->first = n;
    l->last = n;
    return n;
}

internal u64 ago(String8 seconds) {
    u64 now = OS_UnixTime(), s = Str8ToU64(seconds, 10);
    return s < now ? now - s : 0;
}

internal b32 has_word(String8 words, char const *word) {
    while (words.size)
        if (Str8Match(Str8Eat(&words, ' '), Str8C(word)))
            return b_true;
    return b_false;
}

internal AgentSession session_of(String8 const *f) {
    char const *can[] = { "yes", "none", "not-set-up", "other", "older" };
    AgentSession s = { .id = f[0],
                       .session = f[1],
                       .name = f[2],
                       .from = f[3],
                       .root = f[4],
                       .started = ago(f[5]),
                       .state = f[6],
                       .since = ago(f[7]),
                       .can = Session_TakesNone,
                       .belongs = has_word(f[9], "belongs"),
                       .last = has_word(f[9], "last"),
                       .no_tools = has_word(f[9], "no-tools") };
    for (u32 i = 0; i < ArrayCount(can); i++)
        if (Str8Match(f[8], Str8C(can[i])))
            s.can = i;
    s.takes = s.can == Session_Can;
    return s;
}

/* a line of the news; a word this lopan doesn't know is passed over */
internal void news_line(NewsList *l, String8 line, u32 lines) {
    String8 f[12];
    Wire_Fields(l->arena, line, f, ArrayCount(f));
    AgentNews *last = l->last;
    if (Str8Match(f[0], Str8Lit("cut")))
        news_add(l, News_Cut);
    else if (Str8Match(f[0], Str8Lit("msg"))) {
        AgentNews *n = news_add(l, News_Msg);
        n->msg = (InboxMsg){ .kind = f[1],
                             .time = ago(f[2]),
                             .from = f[3],
                             .session = f[4],
                             .number = Str8ToU64(f[5], 10),
                             .place = f[6],
                             .text = f[7] };
    } else if (Str8Match(f[0], Str8Lit("sessions"))) {
        AgentNews *n = news_add(l, News_Sessions);
        n->left_out = (u32)Str8ToU64(f[1], 10);
        n->sessions = PushArray(l->arena, AgentSession, Min(lines, (u32)SESSIONS_MOST));
    } else if (Str8Match(f[0], Str8Lit("session")) && last && last->kind == News_Sessions) {
        if (last->count < Min(lines, (u32)SESSIONS_MOST))
            last->sessions[last->count++] = session_of(f + 1);
        else
            last->left_out++;
    } else if (Str8Match(f[0], Str8Lit("waiting"))) {
        AgentNews *n = news_add(l, News_Waiting);
        n->waits = PushArray(l->arena, WayWait, lines);
    } else if (Str8Match(f[0], Str8Lit("wait")) && last && last->kind == News_Waiting) {
        last->waits[last->count++] =
            (WayWait){ .session = f[1], .number = Str8ToU64(f[2], 10), .time = ago(f[3]), .place = f[4], .text = f[5] };
    } else if (Str8Match(f[0], Str8Lit("setup"))) {
        AgentNews *n = news_add(l, News_Setup);
        n->text = f[1];
        n->exit = (i32)Str8ToU64(f[2], 10);
    } else if (Str8Match(f[0], Str8Lit("gone"))) {
        news_add(l, News_Gone)->text = f[1];
    } else if (Str8Match(f[0], Str8Lit("ask"))) {
        AgentNews *n = news_add(l, News_Ask);
        n->question = f[1];
        n->text = f[2];
    }
}

/* the answer to the oldest question */
internal void way_answered(AgentWay *w, String8 word, String8 body, NewsList *l) {
    Asked a = w->asked[w->asked_at];
    w->asked_at = (w->asked_at + 1) % WAY_ASKED_MOST;
    w->asked_count--;
    w->unread -= Min(w->unread, a.size);
    b32 ok = Str8Match(word, Str8Lit("ok"));
    String8 f[8];
    switch (a.kind) {
    case Asked_Hello:
        ArenaClear(w->about_arena);
        Wire_Fields(w->about_arena, body, f, 4);
        w->version = f[1];
        w->machine = f[2];
        w->id = f[3];
        if (!ok || Str8ToU64(f[0], 10) != WAY_PROTOCOL) {
            way_lost(w, ok && Str8ToU64(f[0], 10) > WAY_PROTOCOL ? Way_Newer : Way_Older);
            return;
        }
        way_why_end(w, b_false);
        w->state = Way_On;
        w->gone_ms = 0;
        news_add(l, News_On);
        way_open(w);
        break;
    case Asked_Open:
        if (!ok) {
            way_lost(w, Way_Gone);
            return;
        }
        Wire_Fields(l->arena, body, f, 2);
        if (!w->has_from)
            w->from = Str8ToU64(f[0], 10);
        w->has_from = w->opened = b_true;
        if (f[1].size)
            w->map.desk = Str8Copy(w->map_arena, f[1]); /* the same again after a lost line */
        break;
    case Asked_News: {
        w->news_asked = b_false;
        if (a.look)
            w->look_wanted = w->look_asked = b_false;
        for (u32 k = 0; k < w->asked_count; k++) /* (another was asked before this one was answered) */
            w->news_asked |= w->asked[(w->asked_at + k) % WAY_ASKED_MOST].kind == Asked_News;
        if (!ok || !w->has_from)
            break;
        w->news_came = b_true;
        u32 lines = Wire_Lines(body);
        w->from = Str8ToU64(Str8Eat(&body, '\n'), 10);
        while (body.size)
            news_line(l, Str8Eat(&body, '\n'), lines);
        break;
    }
    case Asked_Write:
        for (WayMail **at = &w->mail; *at; at = &(*at)->next)
            if ((*at)->sent && (*at)->number == a.number && (*at)->drop == a.drop) {
                way_mail_drop(at);
                break;
            }
        if (!ok) {
            AgentNews *n = news_add(l, News_Refused);
            n->msg.number = a.number;
            n->text = Str8Copy(l->arena, body);
        }
        break;
    case Asked_Here:
        if (ok) {
            Wire_Fields(l->arena, body, f, 6);
            AgentNews *n = news_add(l, News_Here);
            n->here = (WayHere){ .setup = f[0],
                                 .runs = f[1],
                                 .copilot = Str8Match(f[2], Str8Lit("copilot")),
                                 .state_dir = f[3],
                                 .claude_dir = f[4],
                                 .word = f[5] };
        }
        break;
    case Asked_Other:
        break;
    }
}

/* the first whole answer in what has come; how long it is. 0: none yet, -1: that is none */
internal isize answer_whole(u8 const *at, usize have, String8 *word, String8 *body) {
    u8 const *nl = memchr(at, '\n', have);
    if (!nl)
        return have > 256 ? -1 : 0;
    String8 head = Str8((u8 *)at, (usize)(nl - at));
    *word = Str8Eat(&head, '\t');
    u64 size = Str8ToU64(head, 10);
    if (!word->size || word->size > 16 || !head.size || size > WAY_MOST)
        return -1;
    usize start = (usize)(nl - at) + 1;
    if (have - start < size)
        return 0;
    *body = Str8((u8 *)at + start, (usize)size);
    return (isize)(start + size);
}

/* false: the line has ended, or said what is no answer */
internal b32 way_take(AgentWay *w, NewsList *l) {
    while (OS_ReadWithin(w->proc.out, 0)) { /* (its end, too, is something to be read) */
        if (w->room - w->have < KB(64)) {
            w->room = Max(w->room * 2, KB(128));
            u8 *more = realloc(w->buf, w->room);
            if (!more)
                return b_false;
            w->buf = more;
        }
        isize n = OS_ReadSome(w->proc.out, w->buf + w->have, KB(64));
        if (n <= 0) {
            way_ended(w);
            return b_false;
        }
        w->heard_ms = OS_NowMs();
        w->have += (usize)n;
        usize used = 0;
        for (;;) {
            String8 word, body;
            isize size = answer_whole(w->buf + used, w->have - used, &word, &body);
            if (!size)
                break;
            if (size < 0 || !w->asked_count) { /* a shell that greets, or one answer too many */
                way_lost(w, Way_Gone);
                return b_false;
            }
            way_answered(w, word, body, l);
            if (!w->proc.pid)
                return b_false;
            used += (usize)size;
        }
        MemMove(w->buf, w->buf + used, w->have - used);
        w->have -= used;
    }
    return b_true;
}

AgentNews *Way_Step(AgentWay *w, Arena *arena) {
    NewsList l = { .arena = arena };
    WayState was = w->state;
    if (!w->proc.pid) {
        if (w->again_ms && OS_NowMs() >= w->again_ms)
            way_start(w);
    } else if (way_take(w, &l)) {
        /* (the time as it is after that: what came may have come only now) */
        u64 silent = OS_NowMs() - w->heard_ms, most = w->state == Way_Starting ? WAY_START_MS : WAY_ANSWER_MS;
        if (w->asked_count && silent > most)
            way_lost(w, Way_Gone);
    }
    if (w->state == Way_On && w->opened && w->has_from) {
        /* what was sent, and may have arrived: the news first, they may say that it did */
        if (w->news_came)
            way_mail_send(w);
        if (w->news_came && w->look_wanted && !w->look_asked && !way_mail_waits(w))
            way_ask_news(w, 0, b_true);
        else if (!w->news_asked)
            way_ask_news(w, w->news_came ? WAY_NEWS_MS : 0, b_false);
    }
    if (w->state != was && w->state != Way_On && w->state != Way_Starting)
        news_add(&l, News_Off);
    return l.first;
}

/* ---- what is known of it ---- */

WayState Way_State(AgentWay const *w) {
    return w->state;
}

String8 Way_Host(AgentWay const *w) {
    return w->host;
}

String8 Way_Machine(AgentWay const *w) {
    b32 says_nothing = !w->machine.size || Str8Match(w->machine, Str8Lit("localhost"));
    return says_nothing ? w->host : w->machine;
}

String8 Way_Id(AgentWay const *w) {
    return w->id;
}

String8 Way_Version(AgentWay const *w) {
    return w->version;
}

String8 Way_Why(AgentWay const *w) {
    return w->why;
}

String8 Way_Key(AgentWay const *w) {
    return w->map.key;
}

String8 Way_Desk(AgentWay const *w) {
    return w->map.desk;
}

b32 Way_Same(AgentWay const *a, AgentWay const *b) {
    return a->id.size && Str8Match(a->id, b->id) && Str8Match(a->machine, b->machine);
}

i32 Way_Fd(AgentWay const *w) {
    return w->proc.pid ? w->proc.out : -1;
}

u64 Way_NextMs(AgentWay const *w) {
    return w->again_ms;
}
