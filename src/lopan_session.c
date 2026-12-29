#include "lopan.h"

/*
 * The way from the window to one agent's session (docs/agents.md).
 *
 * Each `lopan-agent mcp` that can hand on what the user writes has a mailbox: three files under a name of its own in the
 * user's state directory, sessions/.
 *
 *   ID.about   whose it is, a line: <session> TAB <name> TAB <from> TAB <started> TAB <state> TAB
 *              <since> TAB <root> TAB <format>. The format: how it reads its mail (FORMAT). A window that
 *              writes another way leaves it alone
 *   ID.mail    what the user wrote, a line each: write TAB <time> TAB <number> TAB <root> TAB <place> TAB
 *              <text> TAB . (the dot: a line without it was cut short, and counts for nothing). root: the project
 *              the window shows, to whose inbox the answer goes. `now` in the place of `write`: not held till the
 *              session rests. `drop`: the one of that number is taken back, if it is still held; that it was, or
 *              that one was handed on, that program says in the inbox (dropped, got)
 *   ID.lock    held as long as that program runs. (Its own file: on Windows nobody else can read a file that is held)
 *
 * Only that program reads the mailbox, so a message reaches one session and never two. What lies in it speaks with the
 * user's voice, so only the window writes there: not `lopan tell`, not a hook, not the inbox. The folder and the files
 * are for the user's eyes alone. Another program that runs as the same user could still write there, as it could type
 * into the user's terminal.
 *
 * A mailbox whose lock is free is of a session that ended, however it did. Whoever comes upon it takes it away.
 */

#define FORMAT "1" /* of the mail; another, when a line of it is written otherwise */

#define ABOUT ".about"
#define MAIL  ".mail"
#define LOCK  ".lock"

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

/* does the program run that has it? If not, what it left is taken away */
internal b32 box_lives(Arena *arena, String8 id) {
    isize lock = OS_LockTake(box_file(arena, id, LOCK), 0);
    if (lock == -1)
        return b_true;
    OS_Remove(box_file(arena, id, ABOUT));
    OS_Remove(box_file(arena, id, MAIL));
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
    OutStr(&o, Str8Lit("\t" FORMAT "\n"));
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
    /* the mail before the rest: who finds the session can write to it */
    if (!OS_FileWritePrivate(box->mail, Str8(0, 0)) || !Mailbox_Whose(box, whose)) {
        Mailbox_Close(box);
        return b_false;
    }
    return b_true;
}

b32 Mailbox_Whose(Mailbox *box, AgentSession const *whose) {
    ArenaTemp t = ScratchGet(0, 0);
    b32 ok = OS_FileWritePrivate(box_file(t.arena, box->id, ABOUT), about_line(t.arena, whose));
    ScratchRelease(t);
    return ok;
}

typedef struct MailHeld {
    UserMsg msg;
    struct MailHeld *next;
} MailHeld;

/* one line of the mail, put with those that are held */
internal void mail_hold(Mailbox *box, String8 line) {
    String8 end = Str8Lit("\t.");
    if (line.size < end.size || !Str8Match(Str8Skip(line, line.size - end.size), end))
        return; /* cut short */
    line.size -= end.size;
    String8 kind = Str8Eat(&line, '\t');
    UserMsg m = { 0 };
    m.time = Str8ToU64(Str8Eat(&line, '\t'), 10);
    m.number = Str8ToU64(Str8Eat(&line, '\t'), 10);
    m.kind = Str8Match(kind, Str8Lit("now")) ? Mail_Now : Str8Match(kind, Str8Lit("drop")) ? Mail_Drop : Mail_Write;
    if (m.kind == Mail_Write && !Str8Match(kind, Str8Lit("write")))
        return;
    MailHeld **at = &box->held;
    for (; *at; at = &(*at)->next)
        if (m.kind != Mail_Write && (*at)->msg.number == m.number) {
            (*at)->msg.kind = m.kind;
            return;
        }
    for (u32 i = 0; i < ArrayCount(box->done); i++)
        if (m.number && box->done[i] == m.number)
            return; /* handed on already, and that was said */
    if (m.kind == Mail_Drop)
        return;
    m.root = Str8Unescape(box->arena, Str8Eat(&line, '\t'));
    m.place = Str8Unescape(box->arena, Str8Eat(&line, '\t'));
    m.text = Str8Unescape(box->arena, line);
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

internal int cmp_session(void const *a, void const *b, void *ctx) {
    (void)ctx;
    AgentSession const *x = (AgentSession const *)a, *y = (AgentSession const *)b;
    if (x->started != y->started)
        return x->started > y->started ? -1 : 1;
    return Str8Cmp(x->id, y->id);
}

u32 Sessions_List(Arena *arena, String8 root, AgentSession **out) {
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
        String8 line = OS_FileRead(arena, Str8PathJoin(arena, dir, name));
        line = Str8Eat(&line, '\n');
        AgentSession s = { .id = id };
        s.session = Str8Unescape(arena, Str8Eat(&line, '\t'));
        s.name = Str8Unescape(arena, Str8Eat(&line, '\t'));
        s.from = Str8Unescape(arena, Str8Eat(&line, '\t'));
        s.started = Str8ToU64(Str8Eat(&line, '\t'), 10);
        s.state = Str8Unescape(arena, Str8Eat(&line, '\t'));
        s.since = Str8ToU64(Str8Eat(&line, '\t'), 10);
        s.root = Str8Unescape(arena, Str8Eat(&line, '\t'));
        if (Str8Match(line, Str8Lit(FORMAT)) && s.root.size && on_one_project(s.root, root))
            all[n++] = s;
    }
    Sort(all, n, sizeof(AgentSession), cmp_session, 0);
    *out = all;
    return n;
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
