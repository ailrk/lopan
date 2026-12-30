/*
 * lopan-agent serve: what lopan's window hears of the agents on this machine, and says to them (docs/agents-wire.md). The window
 * starts it, here or over there by the command that reaches that machine, and asks over its stdin, one question at a time. It has
 * nothing of its own: all lies in files of the user's state directory, which hooks, `mcp` and `mailbox` write and read, whether a
 * window listens or not.
 *
 * Part of lopan_agent.c: included there, and not compiled by itself.
 */

#define SERVE_PROTOCOL "1"
#define SERVE_QUIET    60    /* seconds without a question: the line is dead, though nothing said so */
#define QUESTION_MOST  MB(4) /* an answer to an agent is the longest there is */
#define NEWS_MS        20000 /* the window asks again at least as often */
#define NEWS_LOOK_MS   100   /* the inbox and the desk are looked at so often while `news` is held */
#define SESSIONS_MS    1000  /* and the sessions; more often while a message waits for one */
#define SESSIONS_SOON  200
#define NEWS_MOST      KB(256) /* of one answer. Each part has its share of it: */
#define SAID_MOST      KB(110) /* the inbox; one message alone may be longer, and nothing else goes along then */
#define WAITING_MOST   KB(48)
#define ASKS_MOST      KB(32)
#define SERVE_READERS  64
#define SERVE_ASKS     32

typedef struct {
    Arena *keep; /* what lasts as long as the map does */
    String8 root, folders, inbox, last;
    b32 files, open; /* the map is of files here; there is one */
    Desk desk;
    /* what the window was told, as checksums: said again when they are other ones */
    u64 sessions, waiting;
    b32 told, waits, older; /* it was told anything at all; something waits; it wants those of an older lopan */
    u64 next_sessions, next_tidy;
    OS_Stat inbox_was;
    u64 inbox_end; /* all of it was read, up to here */
    u64 given;     /* and the window was given it up to here */
    u8 readers[SERVE_READERS][12];
    u32 reader_count;
    struct {
        u8 number[12], reader[12];
        String8 text;
    } asks[SERVE_ASKS]; /* taken from the desk, not said yet */
    u32 ask_count;
    Arena *ask_arena;
    struct { /* whose question had which number: an answer names the question alone */
        u8 number[12], reader[12];
    } asked[SERVE_ASKS];
    u32 asked_count;
} Serve;

/* what its watching thread sees, too */
global u64 serve_heard, serve_quiet_ms;
global u32 serve_desk_there;
global u8 serve_desk[12];
/* setup, on a thread of its own as it takes seconds: 0 none, 1 it runs, 2 it has ended */
global u32 setup_state;
global i32 setup_exit;
global String8 setup_argv[4];
global u32 setup_argc;

/* Ends the program when nothing was heard for long, or the window came back by another line and wants its desk. Not the main
 * thread's to do: that may be stuck in writing to a line that nobody reads any more. Nothing is lost by it: what isn't
 * said yet lies in the files */
internal void serve_watch(void *arg) {
    Unused(arg);
    for (;;) {
        OS_SleepMs(100);
        u64 heard = __atomic_load_n(&serve_heard, __ATOMIC_RELAXED), now = OS_NowMs();
        b32 quiet = now > heard && now - heard > serve_quiet_ms;
        b32 wanted = __atomic_load_n(&serve_desk_there, __ATOMIC_ACQUIRE) && Desk_Wanted(Str8(serve_desk, 12));
        if (quiet || wanted)
            _exit(0);
    }
}

internal void setup_work(void *arg) {
    Unused(arg);
    Arena *arena = ArenaAlloc(MB(64));
    i32 code = 127;
    OS_Run(arena, setup_argv, setup_argc, Str8(0, 0), Str8(0, 0), b_true, &code);
    ArenaRelease(arena);
    setup_exit = code;
    __atomic_store_n(&setup_state, 2, __ATOMIC_RELEASE);
}

/* ---- who this machine is ---- */

internal String8 machine_name(Arena *arena) {
#if defined(_WIN32)
    return OS_Env("COMPUTERNAME");
#else
    char name[256] = { 0 };
    gethostname(name, sizeof(name) - 1);
    return Str8Copy(arena, Str8C(name));
#endif
}

/* made up once, and kept */
internal String8 machine_id(Arena *arena) {
    String8 dir = Str8PathDir(sessions_dir(arena)), path = Str8PathJoin(arena, dir, Str8Lit("machine"));
    String8 id = Str8Trim(OS_FileRead(arena, path));
    if (id.size || !OS_MakeDirPrivate(sessions_dir(arena)))
        return id;
    /* (two windows may begin at the same moment) */
    String8 by = Str8Cat2(arena, path, Str8Lit(".lock"));
    isize lock = OS_LockTake(by, 2000);
    id = Str8Trim(OS_FileRead(arena, path));
    if (!id.size) {
        id = Desk_Word(arena);
        OS_FileWritePrivate(path, id);
    }
    OS_LockDrop(lock);
    return id;
}

/* ---- the news ---- */

internal void line_of(Out *o, String8 const *fields, u32 count) {
    Wire_Put(o, fields, count);
    OutStr(o, Str8Lit("\n"));
}

/* so long ago, in seconds; empty: not known when */
internal String8 ago(Arena *arena, u64 then) {
    u64 now = OS_UnixTime();
    return then ? Str8U64(arena, now > then ? now - then : 0) : Str8(0, 0);
}

/* no longer than so many bytes, and no character cut */
internal String8 at_most(String8 s, usize most) {
    if (s.size <= most)
        return s;
    while (most && (s.str[most] & 0xc0) == 0x80)
        most--;
    return Str8Prefix(s, most);
}

/* The inbox from `from` on, which moves to behind what is said. True: that is all there is */
internal b32 news_said(Serve *s, Arena *arena, u64 *from, Out *o) {
    OS_Stat now = OS_StatPath(s->inbox);
    if (*from == s->inbox_end && now.size == s->inbox_was.size && now.mtime == s->inbox_was.mtime &&
        now.kind == s->inbox_was.kind)
        return b_true;
    InboxMsg *msgs;
    b32 cut;
    u64 end = *from;
    u32 n = Inbox_News(arena, s->inbox, &end, &msgs, &cut);
    if (cut)
        OutStr(o, Str8Lit("cut\n"));
    for (u32 i = 0; i < n; i++) {
        InboxMsg *m = &msgs[i];
        usize before = ArenaPos(o->arena);
        String8 fields[] = { Str8Lit("msg"),
                             m->kind,
                             ago(arena, m->time),
                             at_most(m->from, 256),
                             m->session,
                             m->number ? Str8U64(arena, m->number) : Str8(0, 0),
                             at_most(m->place, KB(16)),
                             at_most(m->text, KB(64)) };
        line_of(o, fields, ArrayCount(fields));
        if (i && OutString(o).size > SAID_MOST) { /* the rest comes with the next */
            ArenaPopTo(o->arena, before);
            *from = msgs[i - 1].end;
            return b_false;
        }
    }
    *from = end;
    s->inbox_was = now;
    s->inbox_end = end;
    return b_true;
}

internal char const *can_words[] = { [Session_Can] = "yes",
                                     [Session_TakesNone] = "none",
                                     [Session_NotSetUp] = "not-set-up",
                                     [Session_OtherLopan] = "other",
                                     [Session_Older] = "older" };

/* the sessions, and what waits for them, each if it has changed */
internal void news_sessions(Serve *s, Arena *arena, Out *o) {
    u64 now = OS_NowMs();
    if (s->told && now < s->next_sessions)
        return;
    SessionsOf map = { .folders = s->folders, .last = s->last };
    AgentSession *all;
    u32 left_out, n = Sessions_List(arena, &map, &all, &left_out);
    if (s->older) {
        AgentSession *more = PushArray(arena, AgentSession, SESSIONS_MOST);
        MemCopy(more, all, sizeof(*all) * n);
        all = more;
        n = Sessions_Older(arena, all, n, SESSIONS_MOST);
    }
    Out list = OutMake(), wait = OutMake();
    u64 seen = left_out + 1, held = 1;
    u32 waits = 0;
    for (u32 i = 0; i < n; i++) {
        AgentSession *a = &all[i];
        String8 flags =
            Str8F(arena, "%s%s%s", a->belongs ? "belongs " : "", a->last ? "last " : "", a->no_tools ? "no-tools" : "");
        String8 fields[] = { Str8Lit("session"),
                             a->id,
                             a->session,
                             at_most(a->name, 256),
                             at_most(a->from, 64),
                             at_most(a->root, 1024),
                             ago(arena, a->started),
                             a->state,
                             ago(arena, a->since),
                             Str8C(can_words[a->can]),
                             Str8Trim(flags) };
        line_of(&list, fields, ArrayCount(fields));
        for (u32 k = 1; k < ArrayCount(fields); k++)
            if (k != 6 && k != 8)
                seen = seen * 1099511628211ull ^ Str8Hash(fields[k]);
        seen = (seen * 1099511628211ull ^ a->started) * 1099511628211ull ^ a->since;

        UserMsg *mail;
        u32 count = a->can == Session_Can ? Mail_Waiting(arena, a->id, s->root, &mail) : 0;
        for (u32 k = 0; k < count; k++) {
            usize before = ArenaPos(wait.arena);
            String8 number = Str8U64(arena, mail[k].number);
            String8 of[] = { Str8Lit("wait"), a->id, number, ago(arena, mail[k].time), mail[k].place, mail[k].text };
            line_of(&wait, of, ArrayCount(of));
            if (OutString(&wait).size > WAITING_MOST) {
                ArenaPopTo(wait.arena, before);
                break;
            }
            held = (held * 1099511628211ull ^ Str8Hash(a->id)) * 1099511628211ull ^ mail[k].number;
            waits++;
        }
    }
    s->waits = waits != 0;
    s->next_sessions = now + (s->waits ? SESSIONS_SOON : SESSIONS_MS);
    if (!s->told || seen != s->sessions)
        OutF(o, "sessions\t%u\n%.*s", left_out, Str8Expand(OutString(&list)));
    if (!s->told || held != s->waiting)
        OutF(o, "waiting\n%.*s", Str8Expand(OutString(&wait)));
    s->sessions = seen;
    s->waiting = held;
    s->told = b_true;
    ArenaRelease(list.arena);
    ArenaRelease(wait.arena);
}

/* who asks, to say it when that program ends */
internal void reader_add(Serve *s, String8 id) {
    if (id.size != 12)
        return;
    for (u32 k = 0; k < s->reader_count; k++)
        if (MemMatch(s->readers[k], id.str, 12))
            return;
    if (s->reader_count < SERVE_READERS)
        MemCopy(s->readers[s->reader_count++], id.str, 12);
}

/* The questions that lie on the desk are taken before the inbox is read, and said after it: that a message was handed on is then
 * known before its PASS is shown */
internal void asks_take(Serve *s, Arena *arena) {
    MapAsk ask;
    if (!s->ask_count)
        ArenaClear(s->ask_arena);
    while (s->ask_count < SERVE_ASKS && Desk_Next(&s->desk, arena, &ask)) {
        u32 k = s->ask_count++, at = s->asked_count++ % SERVE_ASKS;
        MemCopy(s->asks[k].number, ask.number.str, 12);
        MemCopy(s->asks[k].reader, ask.reader.str, 12);
        s->asks[k].text = Ask_Write(s->ask_arena, &ask);
        MemCopy(s->asked[at].number, ask.number.str, 12);
        MemCopy(s->asked[at].reader, ask.reader.str, 12);
        reader_add(s, ask.reader);
    }
}
internal void news_asks(Serve *s, Out *o) {
    u32 said = 0;
    for (usize begin = OutString(o).size; said < s->ask_count && (!said || OutString(o).size - begin < ASKS_MOST);
         said++) {
        String8 fields[] = { Str8Lit("ask"), Str8(s->asks[said].number, 12), s->asks[said].text };
        line_of(o, fields, ArrayCount(fields));
    }
    s->ask_count -= said;
    MemMove(s->asks, s->asks + said, sizeof(s->asks[0]) * s->ask_count);
}

/* programs that ended, answers that nobody fetched */
internal void news_gone(Serve *s, Out *o) {
    if (OS_NowMs() < s->next_tidy)
        return;
    s->next_tidy = OS_NowMs() + 1000;
    Desk_Sweep(&s->desk, 0);
    for (u32 k = s->reader_count; k-- > 0;) {
        String8 id = Str8(s->readers[k], 12);
        b32 asks = b_false; /* (its last question comes first) */
        for (u32 i = 0; i < s->ask_count; i++)
            asks |= MemMatch(s->asks[i].reader, id.str, 12);
        if (asks || Reader_Runs(id))
            continue;
        OutF(o, "gone\t%.*s\n", Str8Expand(id));
        MemCopy(s->readers[k], s->readers[--s->reader_count], 12);
    }
}

/* All there is to say now. True: there was something, and `from` has moved */
internal b32 news_look(Serve *s, Arena *arena, u64 *from, Out *o) {
    u64 was = *from;
    asks_take(s, arena);
    b32 all = news_said(s, arena, from, o);
    if (OutString(o).size < SAID_MOST) {
        news_sessions(s, arena, o);
        if (__atomic_load_n(&setup_state, __ATOMIC_ACQUIRE) == 2) {
            OutF(o, "setup\t%.*s\t%d\n", Str8Expand(setup_argv[2]), setup_exit);
            __atomic_store_n(&setup_state, 0, __ATOMIC_RELEASE);
        }
        if (all) {
            news_gone(s, o);
            news_asks(s, o);
        }
    }
    return OutString(o).size || *from != was;
}

/* held until there is something, the time is up, or another question comes */
internal void serve_news(Serve *s, Wire *w, Arena *arena, String8 *f) {
    /* (a question that was asked before the last one's answer came begins where that one did: not said twice) */
    u64 from = Max(Str8ToU64(f[0], 10), s->given), until = OS_NowMs() + Min(Str8ToU64(f[1], 10), (u64)NEWS_MS);
    b32 older = Str8FindSubstr(f[2], Str8Lit("older")) != STR8_NOT_FOUND;
    b32 at_once = Str8FindSubstr(f[2], Str8Lit("now")) != STR8_NOT_FOUND;
    if (older != s->older || at_once)
        s->next_sessions = 0;
    if (at_once)
        s->next_tidy = 0;
    s->older = older;
    Out o = OutMake();
    usize mark = ArenaPos(arena);
    for (;;) {
        u64 now = OS_NowMs();
        if (news_look(s, arena, &from, &o) || Wire_Waiting(w) || now >= until)
            break;
        if (OS_ReadWithin(w->fd, (u32)Min(until - now, (u64)NEWS_LOOK_MS)))
            break;
        ArenaPopTo(arena, mark);
    }
    s->given = from;
    Wire_Write(OS_STDOUT, Str8Lit("ok"),
               Str8F(arena, "%llu\n%.*s", (unsigned long long)from, Str8Expand(OutString(&o))));
    ArenaRelease(o.arena);
}

/* ---- the other questions ---- */

internal void say_ok(String8 body) {
    Wire_Write(OS_STDOUT, Str8Lit("ok"), body);
}
internal void say_no(char const *why) {
    Wire_Write(OS_STDOUT, Str8Lit("no"), Str8C(why));
}

internal void serve_close(Serve *s) {
    __atomic_store_n(&serve_desk_there, 0, __ATOMIC_RELEASE);
    Desk_Close(&s->desk);
    if (s->keep)
        ArenaRelease(s->keep);
    if (s->ask_arena)
        ArenaRelease(s->ask_arena);
    *s = (Serve){ .desk = { .lock = -1 } };
}

internal void serve_open(Serve *s, Arena *arena, String8 *f) {
    serve_close(s);
    s->keep = ArenaAlloc(MB(16));
    s->ask_arena = ArenaAlloc(MB(16));
    s->root = Str8Copy(s->keep, f[0]);
    s->files = Str8Match(f[1], Str8Lit("1"));
    s->folders = Str8Copy(s->keep, f[2]);
    s->inbox = Inbox_Path(s->keep, s->root);
    if (!s->root.size || !s->inbox.size) {
        serve_close(s);
        say_no(f[0].size ? "the state directory can't be found" : "which map?");
        return;
    }
    Inbox_Open(s->inbox);
    s->last = Session_Last(s->keep, s->root);
    s->open = b_true;
    /* (without a desk the map is only not to be asked about: the rest goes on) */
    b32 desk = !s->files && f[3].size &&
               (Str8Match(f[3], Str8Lit("new")) ? Desk_Open(&s->desk) : Desk_OpenAgain(&s->desk, f[3]));
    if (desk) {
        MemCopy(serve_desk, s->desk.id.str, 12);
        __atomic_store_n(&serve_desk_there, 1, __ATOMIC_RELEASE);
        for (String8 rest = f[4]; rest.size;)
            reader_add(s, Str8Eat(&rest, '\n'));
    }
    s->inbox_end = Inbox_End(s->inbox);
    s->inbox_was = OS_StatPath(s->inbox);
    say_ok(Str8F(arena, "%llu\t%.*s", (unsigned long long)s->inbox_end, Str8Expand(s->desk.id)));
}

internal void serve_write(Serve *s, Arena *arena, String8 *f) {
    UserMsg m = { .number = Str8ToU64(f[1], 10),
                  .root = s->root,
                  .desk = s->files        ? Str8(0, 0)
                          : s->desk.arena ? s->desk.id
                                          : Str8Lit("-"),
                  .place = f[3],
                  .text = f[4],
                  .pass = s->desk.arena ? f[5] : Str8(0, 0),
                  .kind = Str8Match(f[2], Str8Lit("now"))    ? Mail_Now
                          : Str8Match(f[2], Str8Lit("drop")) ? Mail_Drop
                                                             : Mail_Write };
    if (!m.number || (m.kind == Mail_Write && !Str8Match(f[2], Str8Lit("write")))) {
        say_no("what is that?");
        return;
    }
    if (!Session_Open(f[0])) {
        say_no("ended");
        return;
    }
    UserMsg was;
    b32 there = m.kind == Mail_Write && Mail_Find(arena, f[0], m.number, &was); /* sent again: its answer was lost */
    if (!there && !Session_Write(f[0], m)) {
        say_no(Session_Open(f[0]) ? "full" : "ended");
        return;
    }
    s->next_sessions = 0;
    String8 session = Session_Number(arena, f[0]);
    if (m.kind != Mail_Drop && session.size && !Str8Match(session, s->last)) {
        s->last = Str8Copy(s->keep, session);
        Session_SetLast(s->root, session);
    }
    say_ok(Str8(0, 0));
}

/* An answer and the question that it is for: the desk knows them by the asker's program alone, as `forget` names it */
internal MapAsk ask_by(String8 number, String8 reader) {
    String8 none = Str8Lit("000000000000");
    return (MapAsk){ .number = number, .reader = reader.size == 12 ? reader : none, .word = none };
}
internal void serve_answer(Serve *s, String8 *f) {
    char const *hows[] = { "ok", "asked", "no", "full" }, *how = 0;
    for (u32 i = 0; i < ArrayCount(hows); i++)
        if (Str8Match(f[1], Str8C(hows[i])))
            how = hows[i];
    /* (one that the serve before this one took may be answered here, and whose it is isn't known then) */
    String8 reader = Str8(0, 0);
    for (u32 k = 0; k < Min(s->asked_count, (u32)SERVE_ASKS) && f[0].size == 12; k++)
        if (MemMatch(s->asked[k].number, f[0].str, 12))
            reader = Str8(s->asked[k].reader, 12);
    MapAsk ask = ask_by(f[0], reader);
    AskPart part = { Str8ToU64(f[2], 16), Str8ToU64(f[3], 16) };
    if (how && Desk_Answer(&s->desk, &ask, how, part, f[4]))
        say_ok(Str8(0, 0));
    else
        say_no("it can't be answered");
}

internal void serve_here(Arena *arena, String8 folders) {
    char const *claude[] = {
        [Claude_None] = "none", [Claude_NotSetUp] = "not", [Claude_SetUp] = "yes", [Claude_Stale] = "stale"
    };
    char const *runs[] = {
        [Agent_None] = "none", [Agent_CantTell] = "unknown", [Agent_Runs] = "runs", [Agent_Connected] = "connected"
    };
    /* (asked for its version once: Claude_There asks another one, and only the last answer is remembered) */
    static b32 known;
    static u8 word[1200];
    static usize word_size;
    if (!known) {
        String8 agent = Str8Lit("lopan-agent");
        if (!Agent_KnowsWait(agent))
            agent = shell_word(arena, OS_ExePath(arena));
        word_size = agent.size <= sizeof(word) ? agent.size : 0;
        MemCopy(word, agent.str, word_size);
        known = b_true;
    }
    AgentThere there = Agent_None;
    while (folders.size)
        there = Max(there, Agent_RunsIn(Str8Eat(&folders, '\n')));
    String8 fields[] = { Str8C(claude[Claude_There()]),
                         Str8C(runs[there]),
                         OS_FindProgram(arena, Str8Lit("copilot")).size ? Str8Lit("copilot") : Str8(0, 0),
                         Str8PathDir(sessions_dir(arena)),
                         home_path(arena, "CLAUDE_CONFIG_DIR", ".claude"),
                         Str8(word, word_size) };
    Out o = OutMake();
    Wire_Put(&o, fields, ArrayCount(fields));
    say_ok(OutString(&o));
    ArenaRelease(o.arena);
}

internal void serve_setup(String8 *f) {
    b32 claude = Str8Match(f[0], Str8Lit("claude")), dry = Str8Match(f[1], Str8Lit("dry"));
    if ((!claude && !Str8Match(f[0], Str8Lit("copilot"))) || (f[1].size && !dry)) {
        say_no("which agent?");
        return;
    }
    if (__atomic_load_n(&setup_state, __ATOMIC_ACQUIRE)) {
        say_no("it runs already");
        return;
    }
    static Arena *keep;
    if (!keep)
        keep = ArenaAlloc(MB(1));
    ArenaClear(keep);
    setup_argv[0] = OS_ExePath(keep);
    setup_argv[1] = Str8Lit("setup");
    setup_argv[2] = claude ? Str8Lit("claude") : Str8Lit("copilot");
    setup_argv[3] = Str8Lit("--dry-run");
    setup_argc = dry ? 4 : 3;
    __atomic_store_n(&setup_state, 1, __ATOMIC_RELEASE);
    if (!OS_ThreadStart(setup_work, 0)) {
        __atomic_store_n(&setup_state, 0, __ATOMIC_RELEASE);
        say_no("it can't be started");
        return;
    }
    say_ok(Str8(0, 0));
}

internal int run_serve(String8 seconds) {
#if !defined(_WIN32)
    signal(SIGPIPE, SIG_IGN); /* a line that is gone is noticed by reading */
#endif
    u64 quiet = Str8ToU64(seconds, 10);
    serve_quiet_ms = 1000 * (quiet ? quiet : SERVE_QUIET);
    serve_heard = OS_NowMs();
    if (!OS_ThreadStart(serve_watch, 0))
        return 1;
    static Wire w = { .fd = OS_STDIN, .most = QUESTION_MOST };
    Serve s = { .desk = { .lock = -1 } };
    Arena *arena = ArenaAlloc(GB(4));
    String8 word, body, f[8];
    while (ArenaClear(arena), Wire_Read(&w, arena, &word, &body)) {
        __atomic_store_n(&serve_heard, OS_NowMs(), __ATOMIC_RELAXED);
        Wire_Fields(arena, body, f, ArrayCount(f));
        if (Str8Match(word, Str8Lit("hello"))) {
            String8 who[] = { Str8Lit(SERVE_PROTOCOL), Str8Lit("lopan-agent " LOPAN_VERSION), machine_name(arena),
                              machine_id(arena) };
            Out o = OutMake();
            Wire_Put(&o, who, ArrayCount(who));
            say_ok(OutString(&o));
            ArenaRelease(o.arena);
        } else if (Str8Match(word, Str8Lit("quit")))
            break;
        else if (Str8Match(word, Str8Lit("here")))
            serve_here(arena, f[0]);
        else if (Str8Match(word, Str8Lit("setup")))
            serve_setup(f);
        else if (Str8Match(word, Str8Lit("open")))
            serve_open(&s, arena, f);
        else if (!s.open)
            say_no("no map is open");
        else if (Str8Match(word, Str8Lit("news")))
            serve_news(&s, &w, arena, f);
        else if (Str8Match(word, Str8Lit("write")))
            serve_write(&s, arena, f);
        else if (Str8Match(word, Str8Lit("answer")))
            serve_answer(&s, f);
        else if (Str8Match(word, Str8Lit("forget"))) {
            MapAsk ask = ask_by(Str8(0, 0), f[0]);
            Desk_Sweep(&s.desk, Desk_Key(&ask));
            say_ok(Str8(0, 0));
        } else
            say_no("what is that?");
    }
    serve_close(&s);
    return 0;
}
