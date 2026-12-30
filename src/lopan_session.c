#include "lopan.h"

/*
 * The way from the window to one agent's session (docs/agents.md).
 *
 * Each `lopan-agent mcp` says that it runs, and those that can hand on what the user writes have a mailbox: files under a name
 * of its own in the user's state directory, sessions/. Whoever runs lopan-agent: nothing here knows one agent from another.
 *
 *   ID.about   whose it is, a line: <session> TAB <name> TAB <from> TAB <started> TAB <state> TAB
 *              <since> TAB <root> TAB <format> TAB <takes> TAB <pid>. The format: how it reads its mail (FORMAT).
 *              A window that writes another way leaves it alone. takes: 1, 2 if it was started without the flag for that, or 0
 *              if nothing can be written to it (it
 *              has no ID.mail then). pid: the agent's process, which may have started two of these
 *   ID.mail    what the user wrote, a line each: write TAB <time> TAB <number> TAB <root> TAB <desk> TAB <pass> TAB
 *              <place> TAB <text> TAB . (the dot: a line without it was cut short, and counts for nothing). root: the project
 *              the window shows, to whose inbox the answer goes. desk, pass: UserMsg has them. `now` in the place of `write`: not
 *              held till the session rests. `drop`: the one of that number is taken back, if it is still held; that it
 *              was, or that one was handed on, that program says in the inbox (dropped, got). The lines stay as long as
 *              the session: by its number a hook finds from which map a message came (Mail_Find)
 *   ID.done    the numbers handed on or taken back, a line each, with when it had been written that the session rests: what else is in
 *              the mail waits still (Mail_Waiting). A mailbox stays if its about ends in TAB 1: Claude Code's hook waits for one message and ends with it, so its readers follow one another;
 *              between two of them the lock is free, and the session is there as long as its agent runs
 *   last-HASH  the session last written to from a map, by the hash of the map's root
 *   ID.lock    held as long as that program runs. (Its own file: on Windows nobody else can read a file that is held)
 *
 * Only that program reads the mailbox, so a message reaches one session and never two. What lies in it speaks with the
 * user's voice, so only the window writes there: not `lopan tell`, not a hook, not the inbox. The folder and the files
 * are for the user's eyes alone. Another program that runs as the same user could still write there, as it could type
 * into the user's terminal.
 *
 * A mailbox whose lock is free is of a session that ended, however it did. Whoever comes upon it takes it away.
 */

#define FORMAT "2" /* of the mail; another, when a line of it is written otherwise */

#define ABOUT ".about"
#define MAIL  ".mail"
#define LOCK  ".lock"
#define DONE  ".done"

internal String8 sessions_dir(Arena *arena) {
    String8 state = OS_UserDir(arena, OS_Dir_State);
    return state.size ? Str8PathJoin(arena, state, Str8Lit("lopan/sessions")) : Str8(0, 0);
}

internal String8 box_file(Arena *arena, String8 id, char const *what) {
    return Str8F(arena, "%.*s/%.*s%s", Str8Expand(sessions_dir(arena)), Str8Expand(id), what);
}

/* a name as Mailbox_Open makes them: nothing in it leads out of the folder */
internal b32 is_box_id(String8 id) {
    for (usize i = 0; i < id.size; i++)
        if (!((id.str[i] >= '0' && id.str[i] <= '9') || (id.str[i] >= 'a' && id.str[i] <= 'f')))
            return b_false;
    return id.size == 12;
}

internal AgentSession about_read(Arena *arena, String8 id);

/* does the program run that has it? If not, what it left is taken away */
internal b32 box_lives(Arena *arena, String8 id) {
    isize lock = OS_LockTake(box_file(arena, id, LOCK), 0);
    if (lock == -1)
        return b_true;
    AgentSession s = about_read(arena, id);
    if (s.stays && OS_PidRuns(s.pid)) {
        OS_LockDrop(lock);
        return b_true;
    }
    OS_Remove(box_file(arena, id, ABOUT));
    OS_Remove(box_file(arena, id, MAIL));
    OS_Remove(box_file(arena, id, DONE));
    OS_LockDrop(lock);
    OS_Remove(box_file(arena, id, LOCK));
    return b_false;
}

internal String8 about_line(Arena *arena, AgentSession const *s) {
    Out o = OutMake();
    OutField(&o, s->session);
    OutStr(&o, Str8Lit("\t"));
    OutField(&o, s->name);
    OutStr(&o, Str8Lit("\t"));
    OutField(&o, s->from);
    OutF(&o, "\t%llu\t", (unsigned long long)s->started);
    OutField(&o, s->state);
    OutF(&o, "\t%llu\t", (unsigned long long)s->since);
    OutField(&o, s->root);
    OutF(&o, "\t" FORMAT "\t%d\t%u%s\n", s->takes ? 1 : s->not_set_up ? 2 : 0, s->pid, s->stays ? "\t1" : "");
    String8 line = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return line;
}

b32 Mailbox_Open(Mailbox *box, Arena *arena, AgentSession const *whose) {
    *box = (Mailbox){ .lock = -1 };
    String8 dir = sessions_dir(arena);
    if (!dir.size || !OS_MakeDirPrivate(dir))
        return b_false;
    /* where this is in memory differs from one program to the next, also where two begin at the same moment */
    String8 seed = Str8F(arena, "%.*s %.*s %llu %llu %p", Str8Expand(whose->root), Str8Expand(whose->session),
                         (unsigned long long)OS_UnixTime(), (unsigned long long)OS_NowMs(), (void *)box);
    String8 id = Str8Prefix(HashToHex(arena, HashBytes(seed)), 12);
    if (OS_StatPath(box_file(arena, id, LOCK)).kind != OS_Kind_None)
        return b_false;
    isize lock = OS_LockTake(box_file(arena, id, LOCK), 0);
    if (lock == -1)
        return b_false;
    box->lock = lock;
    box->arena = arena;
    box->id = id;
    box->mail = box_file(arena, id, MAIL);
    box->done_file = box_file(arena, id, DONE);
    /* the mail before the rest: who finds the session can write to it */
    if ((whose->takes && !OS_FileWritePrivate(box->mail, Str8(0, 0))) || !Mailbox_Whose(box, whose)) {
        Mailbox_Close(box);
        return b_false;
    }
    return b_true;
}

#define STAY_MS 500 /* who looks whether the session runs holds the lock for a moment, too */

b32 Mailbox_Stay(Mailbox *box, Arena *arena, AgentSession const *whose) {
    *box = (Mailbox){ .lock = -1 };
    String8 dir = sessions_dir(arena);
    if (!whose->pid || !dir.size || !OS_MakeDirPrivate(dir))
        return b_false;
    String8 id = Str8Prefix(HashToHex(arena, HashBytes(Str8F(arena, "stays %u", whose->pid))), 12);
    isize lock = OS_LockTake(box_file(arena, id, LOCK), STAY_MS);
    if (lock == -1)
        return b_false;
    box->lock = lock;
    box->arena = arena;
    box->id = id;
    box->mail = box_file(arena, id, MAIL);
    box->done_file = box_file(arena, id, DONE);
    box->gone = OS_FileRead(arena, box->done_file);
    AgentSession as = *whose, was = about_read(arena, id);
    as.stays = b_true;
    box->started = was.started ? was.started : whose->started;
    if ((OS_StatPath(box->mail).kind != OS_Kind_File && !OS_FileWritePrivate(box->mail, Str8(0, 0))) ||
        !Mailbox_Whose(box, &as)) {
        Mailbox_Leave(box);
        return b_false;
    }
    return b_true;
}

void Mailbox_Leave(Mailbox *box) {
    if (box->lock != -1)
        OS_LockDrop(box->lock);
    box->lock = -1;
}

u64 Mailbox_Last(Mailbox const *box, u64 *rested) {
    String8 line = Str8Trim(box->gone);
    usize end = Str8FindByteRev(line, '\n');
    if (end != STR8_NOT_FOUND)
        line = Str8Skip(line, end + 1);
    u64 number = Str8ToU64(Str8Eat(&line, ' '), 10);
    *rested = Str8ToU64(line, 10);
    return number;
}

void Mailbox_Handed(Mailbox *box, u64 number, u64 rested) {
    ArenaTemp t = ScratchGet(0, 0);
    OS_FileAppend(box->done_file,
                  Str8F(t.arena, "%llu %llu\n", (unsigned long long)number, (unsigned long long)rested));
    ScratchRelease(t);
}

b32 Mailbox_Whose(Mailbox *box, AgentSession const *whose) {
    ArenaTemp t = ScratchGet(0, 0);
    AgentSession as = *whose;
    if (box->started)
        as.started = box->started;
    b32 ok = OS_FileWritePrivate(box_file(t.arena, box->id, ABOUT), about_line(t.arena, &as));
    ScratchRelease(t);
    return ok;
}

typedef struct MailHeld {
    UserMsg msg;
    struct MailHeld *next;
} MailHeld;

/* a line of the mail, its fields still as they are written; false: it is none, or was cut short */
internal b32 mail_line(String8 line, UserMsg *m) {
    String8 end = Str8Lit("\t.");
    if (line.size < end.size || !Str8Match(Str8Skip(line, line.size - end.size), end))
        return b_false;
    line.size -= end.size;
    String8 kind = Str8Eat(&line, '\t');
    *m = (UserMsg){ 0 };
    m->time = Str8ToU64(Str8Eat(&line, '\t'), 10);
    m->number = Str8ToU64(Str8Eat(&line, '\t'), 10);
    m->kind = Str8Match(kind, Str8Lit("now")) ? Mail_Now : Str8Match(kind, Str8Lit("drop")) ? Mail_Drop : Mail_Write;
    m->root = Str8Eat(&line, '\t');
    m->desk = Str8Eat(&line, '\t');
    m->pass = Str8Eat(&line, '\t');
    m->place = Str8Eat(&line, '\t');
    m->text = line;
    return m->kind != Mail_Write || Str8Match(kind, Str8Lit("write"));
}

/* its fields as they were meant, in an arena of the caller's */
internal void mail_unescape(Arena *arena, UserMsg *m) {
    m->root = Str8Unescape(arena, m->root);
    m->desk = Str8Unescape(arena, m->desk);
    m->pass = Str8Unescape(arena, m->pass);
    m->place = Str8Unescape(arena, m->place);
    m->text = Str8Unescape(arena, m->text);
}

/* one line of the mail, put with those that are held */
internal void mail_hold(Mailbox *box, String8 line) {
    UserMsg m;
    if (!mail_line(line, &m))
        return;
    MailHeld **at = &box->held;
    for (; *at; at = &(*at)->next)
        if (m.number && (*at)->msg.number == m.number) {
            if (m.kind != Mail_Write) /* (else it was sent again, after a lost connection) */
                (*at)->msg.kind = m.kind;
            return;
        }
    for (u32 i = 0; i < ArrayCount(box->done); i++)
        if (m.number && box->done[i] == m.number)
            return; /* handed on already, and that was said */
    for (String8 rest = box->gone; rest.size;)
        if (Str8ToU64(Str8Eat(&rest, '\n'), 10) == m.number)
            return;
    if (m.kind == Mail_Drop)
        return;
    mail_unescape(box->arena, &m);
    *at = PushStruct(box->arena, MailHeld);
    (*at)->msg = m;
}

b32 Mailbox_Next(Mailbox *box, b32 rests, UserMsg *out) {
    if (box->lock == -1)
        return b_false;
    if (OS_StatPath(box->mail).size > box->at) {
        ArenaTemp t = ScratchGet(&box->arena, 1);
        String8 rest = Str8Skip(OS_FileRead(t.arena, box->mail), (usize)box->at);
        /* only whole lines: the window may be half way through one */
        for (usize end; (end = Str8FindByte(rest, '\n')) != STR8_NOT_FOUND;) {
            mail_hold(box, Str8Prefix(rest, end));
            rest = Str8Skip(rest, end + 1);
            box->at += end + 1;
        }
        ScratchRelease(t);
    }
    MailHeld **next = 0;
    for (MailHeld **at = &box->held; *at; at = &(*at)->next) {
        if ((*at)->msg.kind == Mail_Write && !rests)
            continue;
        if (!next ||
            (*at)->msg.kind > (*next)->msg.kind) /* what was taken back, then what won't wait, then the first */
            next = at;
    }
    if (!next)
        return b_false;
    *out = (*next)->msg;
    if (out->kind != Mail_Drop)
        box->done[box->done_count++ % ArrayCount(box->done)] = out->number;
    *next = (*next)->next;
    return b_true;
}

b32 Mail_Find(Arena *arena, String8 box, u64 number, UserMsg *out) {
    *out = (UserMsg){ 0 };
    if (!is_box_id(box) || !number)
        return b_false;
    String8 rest = OS_FileRead(arena, box_file(arena, box, MAIL));
    while (rest.size) {
        UserMsg m;
        /* (the first with that number: what comes after it says only that it goes at once, or is taken back) */
        if (!mail_line(Str8Eat(&rest, '\n'), &m) || m.number != number || m.kind == Mail_Drop)
            continue;
        mail_unescape(arena, &m);
        *out = m;
        return b_true;
    }
    return b_false;
}

u32 Mail_Waiting(Arena *arena, String8 box, String8 root, UserMsg **out) {
    *out = 0;
    if (!is_box_id(box))
        return 0;
    /* the mail first: one handed on meanwhile counts as that */
    String8 mail = OS_FileRead(arena, box_file(arena, box, MAIL)),
            done = OS_FileRead(arena, box_file(arena, box, DONE));
    u32 most = 0, n = 0;
    for (usize i = 0; i < mail.size; i++)
        most += mail.str[i] == '\n';
    UserMsg *list = PushArray(arena, UserMsg, most + 1), m;
    while (mail.size) {
        if (!mail_line(Str8Eat(&mail, '\n'), &m) || m.kind == Mail_Drop ||
            !Str8Match(Str8Unescape(arena, m.root), root))
            continue;
        b32 over = b_false;
        for (u32 k = 0; k < n; k++)
            over |= list[k].number == m.number; /* (sent again, or to go at once) */
        for (String8 rest = done; rest.size && !over;)
            over = Str8ToU64(Str8Eat(&rest, '\n'), 10) == m.number;
        if (!over) {
            mail_unescape(arena, &m);
            list[n++] = m;
        }
    }
    *out = list;
    return n;
}

void Mailbox_Close(Mailbox *box) {
    if (box->lock == -1)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    OS_LockDrop(box->lock);
    box->lock = -1;
    box_lives(t.arena, box->id);
    ScratchRelease(t);
}

/* is one of them the other, or in it? */
internal b32 on_one_project(String8 a, String8 b) {
    String8 outer = a.size <= b.size ? a : b, inner = a.size <= b.size ? b : a;
    return Str8HasPrefix(inner, outer) && (inner.size == outer.size || inner.str[outer.size] == '/' ||
                                           (outer.size && outer.str[outer.size - 1] == '/'));
}

/* The map's own first, then the one written to last, then the last one started. Those that can't be written to stand after all
 * that can: nobody looks for them */
internal int cmp_session(void const *a, void const *b, void *ctx) {
    (void)ctx;
    AgentSession const *x = (AgentSession const *)a, *y = (AgentSession const *)b;
    if ((x->can == Session_Can) != (y->can == Session_Can))
        return x->can == Session_Can ? -1 : 1;
    if (x->belongs != y->belongs)
        return x->belongs ? -1 : 1;
    if (x->last != y->last)
        return x->last ? -1 : 1;
    if (x->started != y->started)
        return x->started > y->started ? -1 : 1;
    return Str8Cmp(x->id, y->id);
}

/* what stands in ID.about */
internal AgentSession about_read(Arena *arena, String8 id) {
    String8 line = OS_FileRead(arena, box_file(arena, id, ABOUT));
    line = Str8Eat(&line, '\n');
    AgentSession s = { .id = id };
    s.session = Str8Unescape(arena, Str8Eat(&line, '\t'));
    s.name = Str8Unescape(arena, Str8Eat(&line, '\t'));
    s.from = Str8Unescape(arena, Str8Eat(&line, '\t'));
    s.started = Str8ToU64(Str8Eat(&line, '\t'), 10);
    s.state = Str8Unescape(arena, Str8Eat(&line, '\t'));
    s.since = Str8ToU64(Str8Eat(&line, '\t'), 10);
    s.root = Str8Unescape(arena, Str8Eat(&line, '\t'));
    b32 known = Str8Match(Str8Eat(&line, '\t'), Str8Lit(FORMAT));
    String8 takes = Str8Eat(&line, '\t');
    s.takes = Str8Match(takes, Str8Lit("1"));
    s.not_set_up = Str8Match(takes, Str8Lit("2"));
    s.pid = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
    s.stays = Str8Match(line, Str8Lit("1"));
    s.can = !known ? Session_OtherLopan : s.takes ? Session_Can : s.not_set_up ? Session_NotSetUp : Session_TakesNone;
    return s;
}

/* the sessions that run, in no order */
internal u32 sessions_all(Arena *arena, AgentSession **out) {
    *out = 0;
    String8 dir = sessions_dir(arena);
    if (!dir.size)
        return 0;
    OS_DirEntries files = OS_DirListKinds(arena, dir);
    AgentSession *all = PushArray(arena, AgentSession, files.count + 1);
    u32 n = 0;
    for (u32 i = 0; i < files.count; i++) {
        String8 name = files.names[i], end = Str8Lit(ABOUT);
        String8 id = Str8Prefix(name, 12);
        /* one that was never whole, or came again after it was taken away: nobody else would find what lies in it */
        if (is_box_id(id) && !Str8Match(Str8Skip(name, 12), end) &&
            OS_StatPath(box_file(arena, id, ABOUT)).kind == OS_Kind_None)
            box_lives(arena, id);
        if (files.kinds[i] != OS_Kind_File || !is_box_id(id) || !Str8Match(Str8Skip(name, 12), end) ||
            !box_lives(arena, id))
            continue;
        AgentSession s = about_read(arena, id);
        if (s.root.size)
            all[n++] = s;
    }
    *out = all;
    return n;
}

#define TOOLS_SECONDS  10 /* a session that starts brings its `lopan-agent mcp` within that */
#define BEFORE_SECONDS 20 /* so much longer than its first hook it ran: that is no slow start */

b32 Session_HasNoTools(AgentSession const *s, OS_Program const *claude, u32 claudes, OS_Program const *mcp, u32 mcps,
                       u64 now) {
    b32 before = b_false;
    for (u32 k = 0; k < claudes; k++)
        before |= claude[k].pid == s->pid && claude[k].seconds > (now - s->started) + BEFORE_SECONDS;
    for (u32 k = 0; k < mcps; k++) {
        b32 of_another = b_false;
        for (u32 c = 0; c < claudes; c++)
            of_another |= mcp[k].parent == claude[c].pid && claude[c].pid != s->pid;
        if (!of_another && (mcp[k].parent == s->pid || Str8Match(mcp[k].folder, s->root)))
            return b_false;
    }
    return before;
}

/* ... looked up among the user's programs once for each session, as it doesn't change */
internal b32 looked_up_no_tools(AgentSession const *s) {
    static struct {
        u32 pid;
        u64 started;
        b32 none;
    } known[SESSIONS_MOST];
    static u32 next;
    u64 now = OS_UnixTime();
    if (!s->pid || !s->stays || !Str8Match(s->from, Str8Lit("claude")) || now < s->started + TOOLS_SECONDS)
        return b_false;
    for (u32 k = 0; k < ArrayCount(known); k++)
        if (known[k].pid == s->pid && known[k].started == s->started)
            return known[k].none;
    ArenaTemp t = ScratchGet(0, 0);
    OS_Program *claude = 0, *wrapped, *mcp;
    u32 claudes = 0, more, mcps;
    b32 none = b_false;
    if (OS_RunningAs(t.arena, Str8Lit("lopan-agent"), Str8Lit("mcp"), &mcp, &mcps)) {
        OS_RunningAs(t.arena, Str8Lit("claude"), Str8(0, 0), &claude, &claudes);
        OS_RunningAs(t.arena, Str8Lit(".claude-wrapped"), Str8(0, 0), &wrapped, &more);
        OS_Program *all = PushArray(t.arena, OS_Program, claudes + more + 1);
        MemCopy(all, claude, sizeof(*all) * claudes);
        MemCopy(all + claudes, wrapped, sizeof(*all) * more);
        none = Session_HasNoTools(s, all, claudes + more, mcp, mcps, now);
    }
    ScratchRelease(t);
    known[next].pid = s->pid;
    known[next].started = s->started;
    known[next].none = none;
    next = (next + 1) % ArrayCount(known);
    return none;
}

u32 Sessions_List(Arena *arena, SessionsOf const *map, AgentSession **out, u32 *left_out) {
    AgentSession *all;
    u32 count = sessions_all(arena, &all), n = 0;
    AgentSession *list = PushArray(arena, AgentSession, count + 1);
    for (u32 i = 0; i < count; i++) {
        AgentSession s = all[i];
        /* an agent may have started two: the one that takes mail stands for it */
        b32 other = b_false;
        for (u32 k = 0; k < count && s.pid && !s.takes; k++)
            other |= all[k].pid == s.pid && all[k].can == Session_Can;
        if (other)
            continue;
        b32 tools = !s.takes;
        for (u32 k = 0; k < count && !tools; k++)
            tools =
                k != i && ((s.pid && all[k].pid == s.pid) || (s.session.size && Str8Match(all[k].session, s.session)));
        s.no_tools = !tools && looked_up_no_tools(&s);
        for (String8 rest = map->folders; rest.size;) {
            String8 folder = Str8Eat(&rest, '\n');
            s.belongs |= folder.size > 1 && on_one_project(s.root, folder);
        }
        s.last = map->last.size && Str8Match(s.session, map->last);
        list[n++] = s;
    }
    if (n)
        Sort(list, n, sizeof(AgentSession), cmp_session, 0);
    *left_out = n > SESSIONS_MOST ? n - SESSIONS_MOST : 0;
    *out = list;
    return n - *left_out;
}

#define OLDER_SECONDS 5 /* one that has only just begun may not have put itself down yet */

u32 Sessions_Older(Arena *arena, AgentSession *list, u32 count, u32 most) {
    AgentSession *all;
    OS_Program *run;
    u32 runs, known = sessions_all(arena, &all), n = count;
    OS_RunningAs(arena, Str8Lit("lopan-agent"), Str8Lit("mcp"), &run, &runs);
    for (u32 i = 0; i < runs && n < most; i++) {
        b32 other = run[i].parent <= 1 || run[i].seconds < OLDER_SECONDS; /* (1: its agent is gone) */
        for (u32 k = 0; k < known; k++)
            other |= all[k].pid == run[i].parent;
        for (u32 k = 0; k < i; k++)
            other |= run[k].parent == run[i].parent;
        if (!other)
            list[n++] = (AgentSession){ .id = Str8F(arena, "old-%08x", run[i].parent), /* (no name of a mailbox) */
                                        .root = run[i].folder,
                                        .pid = run[i].parent,
                                        .can = Session_Older };
    }
    return n;
}

#define WAITS_SINCE_MAJOR 0
#define WAITS_SINCE_MINOR 11

b32 Agent_KnowsWait(String8 program) {
    static u64 asked;
    static b32 knows;
    ArenaTemp t = ScratchGet(0, 0);
    String8 found = OS_FindProgram(t.arena, program);
    /* (the file itself: a link may lead to another one after an update) */
    String8 file = found.size ? OS_RealPath(t.arena, found) : found;
    OS_Stat st = OS_StatPath(file);
    if (st.kind != OS_Kind_File) {
        ScratchRelease(t);
        return b_false;
    }
    u64 key = Str8Hash(Str8F(t.arena, "%.*s\t%llu\t%llu", Str8Expand(file), (unsigned long long)st.size,
                             (unsigned long long)st.mtime));
    if (key != asked) {
        String8 argv[] = { file, Str8Lit("--version") }, name = Str8Lit("lopan-agent ");
        i32 exit = 1;
        String8 said = OS_Run(t.arena, argv, 2, Str8(0, 0), Str8(0, 0), b_true, &exit);
        b32 ours = exit == 0 && Str8HasPrefix(said, name);
        String8 version = ours ? Str8Skip(said, name.size) : Str8(0, 0);
        /* (one built without a number is as new as this program, if that has none either) */
        b32 same = ours && Str8HasPrefix(version, Str8Lit(LOPAN_VERSION));
        u64 major = Str8ToU64(Str8Eat(&version, '.'), 10), minor = Str8ToU64(Str8Eat(&version, '.'), 10);
        knows = same || major > WAITS_SINCE_MAJOR || (major == WAITS_SINCE_MAJOR && minor >= WAITS_SINCE_MINOR);
        asked = key;
    }
    ScratchRelease(t);
    return knows;
}

/* The program of the hook that waits, as Claude Code's settings name it: "command": "PROGRAM hook --wait --from claude", as setup
 * writes it, in quotes where the shell needs them. Empty: there is no such hook */
internal String8 waiting_program(Arena *arena, String8 settings) {
    usize end = Str8FindSubstr(settings, Str8Lit(" hook --wait --from claude\""));
    if (end == STR8_NOT_FOUND)
        return Str8(0, 0);
    usize from = end;
    for (; from; from--) { /* back to the quote that begins the string: one with no backslash before it */
        if (settings.str[from - 1] != '"')
            continue;
        usize slashes = 0;
        while (slashes < from - 1 && settings.str[from - 2 - slashes] == '\\')
            slashes++;
        if (slashes % 2 == 0)
            break;
    }
    String8 word = Str8Unescape(arena, Str8Substr(settings, from, end));
    if (word.size < 2 || (word.str[0] != '\'' && word.str[0] != '"') || word.str[word.size - 1] != word.str[0])
        return word;
    word = Str8Substr(word, 1, word.size - 1);
    String8List parts = { 0 };
    for (String8 again = Str8Lit("'\\''");;) { /* (a quote inside the quotes) */
        usize at = Str8FindSubstr(word, again);
        Str8ListPush(arena, &parts, Str8Prefix(word, at == STR8_NOT_FOUND ? word.size : at));
        if (at == STR8_NOT_FOUND)
            break;
        Str8ListPush(arena, &parts, Str8Lit("'"));
        word = Str8Skip(word, at + again.size);
    }
    return Str8ListJoin(arena, &parts, Str8(0, 0));
}

ClaudeThere Claude_There(void) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 dir = OS_Env("CLAUDE_CONFIG_DIR");
    if (!dir.size)
        dir = Str8PathJoin(t.arena, OS_Env("HOME").size ? OS_Env("HOME") : OS_Env("USERPROFILE"), Str8Lit(".claude"));
    String8 settings = OS_FileRead(t.arena, Str8PathJoin(t.arena, dir, Str8Lit("settings.json")));
    String8 waits = waiting_program(t.arena, settings);
    ClaudeThere there = waits.size ? (Agent_KnowsWait(waits) ? Claude_SetUp : Claude_Stale)
                        : OS_StatPath(dir).kind == OS_Kind_Dir || OS_FindProgram(t.arena, Str8Lit("claude")).size
                            ? Claude_NotSetUp
                            : Claude_None;
    ScratchRelease(t);
    return there;
}

internal b32 in_folder(String8 path, String8 folder) {
    return folder.size > 1 && Str8HasPrefix(path, folder) &&
           (path.size == folder.size || path.str[folder.size] == '/' || path.str[folder.size] == '\\');
}

AgentThere Agent_RunsIn(String8 folder) {
    ArenaTemp t = ScratchGet(0, 0);
    AgentSession *all;
    AgentThere there = Agent_None;
    u32 known = sessions_all(t.arena, &all);
    for (u32 k = 0; k < known; k++)
        if (in_folder(all[k].root, folder))
            there = Max(there, all[k].can == Session_Can ? Agent_Connected : Agent_Runs);
    char const *names[] = { "claude", ".claude-wrapped" }; /* (the second: as nix has it) */
    for (u32 i = 0; i < ArrayCount(names) && there == Agent_None; i++) {
        OS_Program *run;
        u32 count;
        if (!OS_RunningAs(t.arena, Str8C(names[i]), Str8(0, 0), &run, &count)) {
            there = Agent_CantTell;
            break;
        }
        /* (one that was started for a single question is nobody's to be written to) */
        for (u32 k = 0; k < count; k++)
            if (in_folder(run[k].folder, folder) && OS_StartedWith(run[k].pid, Str8Lit("claude"), Str8Lit("-p")) != 1)
                there = Agent_Runs;
    }
    ScratchRelease(t);
    return there;
}

String8 Session_Number(Arena *arena, String8 id) {
    return is_box_id(id) ? about_read(arena, id).session : Str8(0, 0);
}

internal String8 last_file(Arena *arena, String8 root) {
    String8 dir = sessions_dir(arena);
    return dir.size ? Str8F(arena, "%.*s/last-%.*s", Str8Expand(dir),
                            Str8Expand(Str8Prefix(HashToHex(arena, HashBytes(root)), 12)))
                    : Str8(0, 0);
}

String8 Session_Last(Arena *arena, String8 root) {
    String8 path = last_file(arena, root);
    return path.size ? Str8Trim(OS_FileRead(arena, path)) : Str8(0, 0);
}

void Session_SetLast(String8 root, String8 session) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 path = last_file(t.arena, root);
    if (path.size)
        OS_FileWritePrivate(path, session);
    ScratchRelease(t);
}

String8 Mailbox_Of(Arena *arena, String8 session) {
    AgentSession *all;
    u32 n = session.size ? sessions_all(arena, &all) : 0;
    for (u32 i = 0; i < n; i++)
        if (all[i].can == Session_Can && Str8Match(all[i].session, session))
            return all[i].id;
    return Str8(0, 0);
}

b32 Session_Open(String8 id) {
    if (!is_box_id(id))
        return b_false;
    ArenaTemp t = ScratchGet(0, 0);
    b32 open = OS_StatPath(box_file(t.arena, id, ABOUT)).kind == OS_Kind_File && box_lives(t.arena, id) &&
               about_read(t.arena, id).can == Session_Can;
    ScratchRelease(t);
    return open;
}

b32 Session_Write(String8 id, UserMsg m) {
    if (!is_box_id(id))
        return b_false;
    ArenaTemp t = ScratchGet(0, 0);
    String8 mail = box_file(t.arena, id, MAIL);
    b32 ok = b_false;
    /* (a file that isn't there is not made: nobody would read it) */
    if (box_lives(t.arena, id) && OS_StatPath(mail).kind == OS_Kind_File) {
        Out o = OutMake();
        /* what another began and couldn't end, on a full disk: this is no part of it */
        String8 before = OS_FileRead(t.arena, mail);
        if (before.size && before.str[before.size - 1] != '\n')
            OutStr(&o, Str8Lit("\n"));
        char const *kinds[] = { "write", "now", "drop" };
        OutF(&o, "%s\t%llu\t%llu\t", kinds[m.kind], (unsigned long long)(m.time ? m.time : OS_UnixTime()),
             (unsigned long long)m.number);
        OutField(&o, m.root);
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, m.desk);
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, m.pass);
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, m.place);
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, m.text);
        OutStr(&o, Str8Lit("\t.\n"));
        ok = OS_FileAppend(mail, OutString(&o));
        ArenaRelease(o.arena);
    }
    ScratchRelease(t);
    return ok;
}
