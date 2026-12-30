#include "lopan.h"

/*
 * The inbox: messages from other programs to whoever has the map open
 * (docs/inbox.md). An agent says what it is doing, a test run says what
 * failed, anything asks the map to show a place. lopan does not know who
 * writes: a line is a message.
 *
 *   <kind> TAB <time> TAB <from> TAB <place> TAB <text>
 *
 *   kind    say (a message), prompt (what someone asked), focus (show the place),
 *           act (what an agent is doing: reading, searching, running; one quiet line),
 *           got (what the user wrote to a session was handed to it, lopan_session.c),
 *           dropped (it was taken back before that)
 *   time    seconds since 1970; then, a space before each, the sender's
 *           session (- if not known), the number of the message this one
 *           answers (0: none), and each further place it is about, with
 *           a space in it written \s. A reader that knows of the time alone
 *           stops there, and has the first place
 *   from    who: "claude", "copilot", "tests"
 *   place   a node id, path:line, or a path; may be empty
 *   text    the message; tabs, newlines and backslashes written \t \n \\
 *
 * One file per project, in the user's state directory (it is not for git),
 * appended to by any number of writers. A window watches it and shows what
 * is new; past messages are history, not replayed.
 */

#define INBOX_MAX MB(1)  /* past this, the older half goes */
#define LOCK_MS   2000   /* a writer waits this long for the others */
#define TEXT_MAX  KB(64) /* of one message: more than anyone reads in a timeline */

/* A file that was cut begins with a line that says how many bytes of messages
 * were there before the first it still has:
 *
 *   cut TAB <bytes>
 *
 * So a reader's place is counted from the first message ever written, and
 * holds through a cut: nothing old is read again as if it were new. */
typedef struct {
    u64 before;       /* bytes of messages cut away so far */
    String8 messages; /* what follows the line */
} InboxFile;

internal InboxFile inbox_file(String8 text) {
    InboxFile file = { 0, text };
    if (!Str8HasPrefix(text, Str8Lit("cut\t")))
        return file;
    String8 line = Str8Eat(&file.messages, '\n');
    file.before = Str8ToU64(Str8Skip(line, 4), 10);
    return file;
}

/* the older half goes, by whole lines */
internal void inbox_cut(Arena *arena, String8 path) {
    InboxFile file = inbox_file(OS_FileRead(arena, path));
    String8 keep = Str8Skip(file.messages, file.messages.size / 2);
    usize line_end = Str8FindByte(keep, '\n');
    keep = line_end == STR8_NOT_FOUND ? Str8(0, 0) : Str8Skip(keep, line_end + 1);

    u64 before = file.before + (file.messages.size - keep.size);
    String8 first = Str8F(arena, "cut\t%llu\n", (unsigned long long)before);
    OS_FileWrite(path, Str8Cat2(arena, first, keep));
}

/* a message's text, at most TEXT_MAX of it, never cut inside a character */
internal String8 text_kept(Arena *arena, String8 text) {
    if (text.size <= TEXT_MAX)
        return text;
    usize end = TEXT_MAX;
    while (end > 0 && (text.str[end] & 0xc0) == 0x80)
        end--;
    return Str8Cat2(arena, Str8Prefix(text, end), Str8Lit("\xe2\x80\xa6"));
}

String8 Inbox_Path(Arena *arena, String8 root) {
    String8 state = OS_UserDir(arena, OS_Dir_State);
    if (!state.size)
        return Str8(0, 0);
    usize at = root.size;
    while (at > 0 && root.str[at - 1] != '/')
        at--;
    String8 name = Str8Skip(root, at);
    if (!name.size)
        name = Str8Lit("root");
    String8 key = HashToHex(arena, HashBytes(root));
    return Str8F(arena, "%.*s/lopan/inbox/%.*s-%.*s", Str8Expand(state), Str8Expand(name), 12, (char *)key.str);
}

/* The nearest directory at or above `dir` that a window has open (it makes
 * the inbox file); empty if none. An agent working in src/ still reaches the
 * map of the whole project. */
String8 Inbox_Root(Arena *arena, String8 dir) {
    for (String8 at = dir; at.size > 1;) {
        String8 path = Inbox_Path(arena, at);
        if (path.size && OS_StatPath(path).kind == OS_Kind_File)
            return at;
        String8 up = Str8PathDir(at);
        if (!up.size || up.size >= at.size)
            break;
        at = up;
    }
    return Str8(0, 0);
}

/* where to write for a directory: the inbox of the project that is open, else its own */
internal String8 inbox_for(Arena *arena, String8 dir) {
    String8 root = Inbox_Root(arena, dir);
    return Inbox_Path(arena, root.size ? root : dir);
}

b32 Inbox_Exists(String8 dir) {
    Arena *arena = ArenaAlloc(MB(16));
    b32 there = Inbox_Root(arena, dir).size != 0;
    ArenaRelease(arena);
    return there;
}

/* one lock for all inboxes, beside their directory: in there every file is an inbox */
internal String8 inbox_lock(Arena *arena, String8 path) {
    return Str8Cat2(arena, Str8PathDir(path), Str8Lit(".lock"));
}

/* a session's id as it stands in a line: one word; empty if it is none */
internal String8 session_word(String8 id) {
    for (usize i = 0; i < id.size; i++)
        if (id.str[i] <= ' ' || id.str[i] == 0x7f)
            return Str8(0, 0);
    return id.size <= 128 && !Str8Match(id, Str8Lit("-")) ? id : Str8(0, 0);
}

/* a place as a word beside the time: a space in it would end it */
internal void place_word(Out *o, String8 place) {
    Out word = OutMake();
    OutField(&word, place);
    String8 rest = OutString(&word);
    while (rest.size) {
        usize space = Str8FindByte(rest, ' ');
        OutStr(o, Str8Prefix(rest, Min(space, rest.size)));
        if (space == STR8_NOT_FOUND)
            break;
        OutStr(o, Str8Lit("\\s"));
        rest = Str8Skip(rest, space + 1);
    }
    ArenaRelease(word.arena);
}

/* ... and read again: what stands after a backslash is never looked at twice */
internal String8 place_of_word(Arena *arena, String8 word) {
    u8 *out = PushArrayNoZero(arena, u8, word.size + 1);
    usize n = 0;
    for (usize i = 0; i < word.size; i++) {
        b32 pair = word.str[i] == '\\' && i + 1 < word.size;
        if (pair && word.str[i + 1] == 's') {
            out[n++] = ' ';
            i++;
            continue;
        }
        out[n++] = word.str[i];
        if (pair)
            out[n++] = word.str[++i];
    }
    return Str8Unescape(arena, Str8(out, n));
}

b32 Inbox_Append(String8 root, InboxMsg m) {
    Arena *arena = ArenaAlloc(GB(4)); /* reserved: a file another program made big is read whole, to be cut */
    String8 path = inbox_for(arena, root);
    b32 ok = b_false;
    if (path.size) {
        OS_MakeDirs(Str8PathDir(path));
        Out o = OutMake();
        OutStr(&o, m.kind.size ? m.kind : Str8Lit("say"));
        OutF(&o, "\t%llu", (unsigned long long)(m.time ? m.time : OS_UnixTime()));
        String8 session = session_word(m.session);
        String8 more = m.place, first = Str8Eat(&more, '\n');
        if (session.size || m.number || more.size)
            OutF(&o, " %.*s", Str8Expand(session.size ? session : Str8Lit("-")));
        if (m.number || more.size)
            OutF(&o, " %llu", (unsigned long long)m.number);
        for (u32 n = 1; more.size && n < INBOX_PLACES;) {
            String8 place = Str8Eat(&more, '\n');
            if (!place.size)
                continue;
            OutStr(&o, Str8Lit(" "));
            place_word(&o, place);
            n++;
        }
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, m.from);
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, first);
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, text_kept(arena, m.text));
        OutStr(&o, Str8Lit("\n"));
        /* A cut puts a new file in the place of the old: what another writer appends to the old one meanwhile would go
         * with it. So one writes at a time. Without the lock a message is written all the same, and the cut comes later:
         * where there are no locks at all the file must not grow for ever. */
        isize lock = OS_LockTake(inbox_lock(arena, path), LOCK_MS);
        OS_Stat st = OS_StatPath(path);
        u64 most = lock != -1 ? INBOX_MAX : 4 * INBOX_MAX;
        if (st.kind == OS_Kind_File && st.size > most)
            inbox_cut(arena, path);
        ok = OS_FileAppend(path, OutString(&o));
        OS_LockDrop(lock);
        ArenaRelease(o.arena);
    }
    ArenaRelease(arena);
    return ok;
}

/* a kind this lopan knows; a line of another is passed over */
internal b32 is_kind(String8 kind) {
    char const *kinds[] = { "say", "prompt", "focus", "act", "got", "dropped" };
    for (u32 i = 0; i < ArrayCount(kinds); i++)
        if (Str8Match(kind, Str8C(kinds[i])))
            return b_true;
    return b_false;
}

u32 Inbox_Read(Arena *arena, String8 path, u64 *offset, InboxMsg **out) {
    b32 cut;
    return Inbox_News(arena, path, offset, out, &cut);
}

u32 Inbox_News(Arena *arena, String8 path, u64 *offset, InboxMsg **out, b32 *cut) {
    *cut = b_false;
    *out = 0;
    OS_Stat st = OS_StatPath(path);
    if (st.kind != OS_Kind_File) {
        *offset = 0;
        return 0;
    }
    InboxFile file = inbox_file(OS_FileRead(arena, path));
    u64 end = file.before + file.messages.size;
    *cut = *offset < file.before;
    if (*cut)
        *offset = file.before; /* what was cut away unread is gone */
    if (*offset > end)
        *offset = end; /* made anew by something else: which of it is new can't be told, so none is */
    String8 rest = Str8Skip(file.messages, (usize)(*offset - file.before));
    /* only whole lines: a writer may be half way through one */
    usize last = Str8FindByteRev(rest, '\n');
    if (last == STR8_NOT_FOUND)
        return 0;
    rest = Str8Prefix(rest, last + 1);
    u64 at = *offset;
    *offset += rest.size;
    u32 cap = 1;
    for (usize i = 0; i < rest.size; i++)
        cap += rest.str[i] == '\n';
    InboxMsg *msgs = PushArray(arena, InboxMsg, cap);
    u32 n = 0;
    while (rest.size) {
        String8 line = Str8Eat(&rest, '\n');
        at += line.size + 1;
        if (!line.size)
            continue;
        String8 kind = Str8Eat(&line, '\t'), time = Str8Eat(&line, '\t'), from = Str8Eat(&line, '\t'),
                place = Str8Eat(&line, '\t');
        if (!is_kind(kind))
            continue;
        InboxMsg *m = &msgs[n++];
        m->end = at;
        m->kind = Str8Copy(arena, kind);
        m->time = Str8ToU64(Str8Eat(&time, ' '), 10);
        m->session = Str8Copy(arena, session_word(Str8Eat(&time, ' ')));
        m->number = Str8ToU64(Str8Eat(&time, ' '), 10);
        m->from = Str8Unescape(arena, from);
        m->place = Str8Unescape(arena, place);
        for (u32 k = 1; time.size && k < INBOX_PLACES && !Str8Match(kind, Str8Lit("act")); k++) /* (a step has one) */
            m->place = Str8Cat3(arena, m->place, Str8Lit("\n"), place_of_word(arena, Str8Eat(&time, ' ')));
        m->text = Str8Unescape(arena, line);
    }
    *out = msgs;
    return n;
}

void Inbox_Open(String8 path) {
    if (!path.size)
        return;
    OS_MakeDirs(Str8PathDir(path));
    OS_FileAppend(path, Str8(0, 0)); /* there to be found (inbox_for) */
}

u64 Inbox_End(String8 path) {
    ArenaTemp t = ScratchGet(0, 0);
    InboxFile file = inbox_file(OS_FileRead(t.arena, path));
    u64 end = file.before + file.messages.size;
    ScratchRelease(t);
    return end;
}
