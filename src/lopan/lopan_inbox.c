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
 *           act (what an agent is doing: reading, searching, running; one quiet line)
 *   time    seconds since 1970
 *   from    who: "claude", "copilot", "tests"
 *   place   a node id, path:line, or a path; may be empty
 *   text    the message; tabs, newlines and backslashes written \t \n \\
 *
 * One file per project, in the user's state directory (it is not for git),
 * appended to by any number of writers. A window watches it and shows what
 * is new; past messages are history, not replayed.
 */

#define INBOX_MAX MB(1)         /* past this, the older half goes */

String8 Inbox_Path(Arena *arena, String8 root) {
    String8 state = OS_UserDir(arena, OS_Dir_State);
    if (!state.size) return Str8(0, 0);
    usize at = root.size;
    while (at > 0 && root.str[at-1] != '/') at--;
    String8 name = Str8Skip(root, at);
    if (!name.size) name = Str8Lit("root");
    String8 key = HashToHex(arena, HashBytes(root));
    return Str8F(arena, "%.*s/lopan/inbox/%.*s-%.*s", Str8Expand(state), Str8Expand(name), 12, (char*)key.str);
}

internal void put_escaped(Out *o, String8 s) {
    usize from = 0;
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        if (c != '\t' && c != '\n' && c != '\r' && c != '\\') continue;
        OutStr(o, Str8Substr(s, from, i));
        OutStr(o, c == '\t' ? Str8Lit("\\t") : c == '\n' ? Str8Lit("\\n") : c == '\r' ? Str8Lit("\\r") : Str8Lit("\\\\"));
        from = i + 1;
    }
    OutStr(o, Str8Skip(s, from));
}

internal String8 get_escaped(Arena *arena, String8 s) {
    if (Str8FindByte(s, '\\') == STR8_NOT_FOUND) return Str8Copy(arena, s);
    u8 *out = PushArrayNoZero(arena, u8, s.size);
    usize n = 0;
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        if (c == '\\' && i + 1 < s.size) {
            u8 d = s.str[++i];
            c = d == 't' ? '\t' : d == 'n' ? '\n' : d == 'r' ? '\r' : d;
        }
        out[n++] = c;
    }
    return Str8(out, n);
}

/* Where to write for a directory: the inbox of the nearest directory at or
 * above it that a window has open (it makes the file), else its own. An
 * agent working in src/ still reaches the map of the whole project. */
internal String8 inbox_for(Arena *arena, String8 dir) {
    for (String8 at = dir; at.size > 1; ) {
        String8 path = Inbox_Path(arena, at);
        if (path.size && OS_StatPath(path).kind == OS_Kind_File) return path;
        String8 up = Str8PathDir(at);
        if (!up.size || up.size >= at.size) break;
        at = up;
    }
    return Inbox_Path(arena, dir);
}

b32 Inbox_Exists(String8 dir) {
    Arena *arena = ArenaAlloc(MB(16));
    b32 there = OS_StatPath(inbox_for(arena, dir)).kind == OS_Kind_File;
    ArenaRelease(arena);
    return there;
}

b32 Inbox_Append(String8 root, InboxMsg m) {
    Arena *arena = ArenaAlloc(MB(64));
    String8 path = inbox_for(arena, root);
    b32 ok = b_false;
    if (path.size) {
        OS_MakeDirs(Str8PathDir(path));
        Out o = OutMake();
        OutStr(&o, m.kind.size ? m.kind : Str8Lit("say"));
        OutF(&o, "\t%llu\t", (unsigned long long)(m.time ? m.time : OS_UnixTime()));
        put_escaped(&o, m.from); OutStr(&o, Str8Lit("\t"));
        put_escaped(&o, m.place); OutStr(&o, Str8Lit("\t"));
        put_escaped(&o, m.text); OutStr(&o, Str8Lit("\n"));
        /* grown big: the newer half is kept (whoever reads goes by size, and starts over when it shrinks) */
        OS_Stat st = OS_StatPath(path);
        if (st.kind == OS_Kind_File && st.size > INBOX_MAX) {
            String8 all = OS_FileRead(arena, path);
            String8 keep = Str8Skip(all, all.size / 2);
            usize nl = Str8FindByte(keep, '\n');
            keep = nl == STR8_NOT_FOUND ? Str8(0, 0) : Str8Skip(keep, nl + 1);
            OS_FileWrite(path, keep);
        }
        ok = OS_FileAppend(path, OutString(&o));
        ArenaRelease(o.arena);
    }
    ArenaRelease(arena);
    return ok;
}

u32 Inbox_Read(Arena *arena, String8 path, u64 *offset, InboxMsg **out) {
    *out = 0;
    OS_Stat st = OS_StatPath(path);
    if (st.kind != OS_Kind_File) { *offset = 0; return 0; }
    if (st.size < *offset) *offset = 0;            /* cut short since: read from the start of what is left */
    if (st.size == *offset) return 0;
    String8 all = OS_FileRead(arena, path);
    if (*offset > all.size) *offset = 0;
    String8 rest = Str8Skip(all, (usize)*offset);
    /* only whole lines: a writer may be half way through one */
    usize last = Str8FindByteRev(rest, '\n');
    if (last == STR8_NOT_FOUND) return 0;
    rest = Str8Prefix(rest, last + 1);
    *offset += rest.size;
    u32 cap = 1;
    for (usize i = 0; i < rest.size; i++) cap += rest.str[i] == '\n';
    InboxMsg *msgs = PushArray(arena, InboxMsg, cap);
    u32 n = 0;
    while (rest.size) {
        String8 line = Str8Eat(&rest, '\n');
        if (!line.size) continue;
        String8 kind = Str8Eat(&line, '\t'), time = Str8Eat(&line, '\t'), from = Str8Eat(&line, '\t'), place = Str8Eat(&line, '\t');
        if (!Str8Match(kind, Str8Lit("say")) && !Str8Match(kind, Str8Lit("prompt")) && !Str8Match(kind, Str8Lit("focus"))
            && !Str8Match(kind, Str8Lit("act"))) continue;
        InboxMsg *m = &msgs[n++];
        m->kind = Str8Copy(arena, kind);
        m->time = Str8ToU64(time, 10);
        m->from = get_escaped(arena, from);
        m->place = get_escaped(arena, place);
        m->text = get_escaped(arena, line);
    }
    *out = msgs;
    return n;
}

void Inbox_Open(String8 path) {
    if (!path.size) return;
    OS_MakeDirs(Str8PathDir(path));
    OS_FileAppend(path, Str8(0, 0));        /* there to be found (inbox_for) */
}

u64 Inbox_End(String8 path) {
    OS_Stat st = OS_StatPath(path);
    return st.kind == OS_Kind_File ? st.size : 0;
}
