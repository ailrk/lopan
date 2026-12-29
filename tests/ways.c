/*
 * lopan and lopan-code together, on random projects: what the asking end says of a folder is what a reading of it says, and
 * edits made through it, then their undo, leave every byte as it was (tests/prop.h runs them; a failure says how to replay it).
 *
 *   just ways        (just test runs it too). It needs lopan, lopan-code and lopan-ts beside it.
 */
#include "../src/lopan.h"
#include "../code/code.h"
#include "prop.h"
#include "made.h"
#include <string.h>

/* what lopan says of the project at dir: its index, as text */
static String8 index_text(Arena *arena, Project *p) {
    Index *ix = Idx_Make();
    Proj_Index(p, ix);
    Out all = OutMake(), o = OutMake();
    Idx_Write(ix, &all, Idx_Nodes | Idx_Attrs | Idx_Edges | Idx_Refs);
    /* (but for which layers there are: only one that is served says so, with its index) */
    for (String8 rest = OutString(&all); rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        if (!Str8HasPrefix(line, Str8Lit("a\t.\tlayer")))
            OutF(&o, "%.*s\n", Str8Expand(line));
    }
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(all.arena);
    ArenaRelease(o.arena);
    Idx_Release(ix);
    return text;
}

/* the same, read here */
static String8 code_index_text(Arena *arena, Project *p) {
    Index *ix = Idx_Make();
    Code_Index(p, ix);
    Out all = OutMake(), o = OutMake();
    Idx_Write(ix, &all, Idx_Nodes | Idx_Attrs | Idx_Edges | Idx_Refs);
    /* (but for which layers there are: only one that is served says so, with its index) */
    for (String8 rest = OutString(&all); rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        if (!Str8HasPrefix(line, Str8Lit("a\t.\tlayer")))
            OutF(&o, "%.*s\n", Str8Expand(line));
    }
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(all.arena);
    ArenaRelease(o.arena);
    Idx_Release(ix);
    return text;
}

/* one operation done; on success what undoes it put before `undo` */
static b32 apply(Project *p, String8 op, Out *undo, Out *message) {
    Out one = OutMake();
    ArenaClear(message->arena);
    b32 ok = Edit_Apply(p, op, &one, message, 0);
    if (ok && undo) {
        Out joined = OutMake();
        OutStr(&joined, OutString(&one));
        OutStr(&joined, OutString(undo));
        ArenaRelease(undo->arena);
        *undo = joined;
    }
    ArenaRelease(one.arena);
    Proj_Refresh(p);
    return ok;
}

/* ---- a project on another machine (docs/remote.md) ---- */

/* the paints of a file, as text: to compare two readings */
static String8 paints_text(Arena *arena, Project *p, String8 path) {
    u32 count = 0;
    Paint *paints = Proj_Paint(p, path, &count);
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutF(&o, "%u:", count);
    for (u32 i = 0; i < count; i++) {
        OutF(&o, " %u.%u.%u.%u", paints[i].line, paints[i].col, paints[i].len, paints[i].cls);
    }
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* the same, read here */
static String8 code_paints_text(Arena *arena, Project *p, String8 path) {
    u32 count = 0;
    Paint *paints = Code_Paint(p, path, &count);
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutF(&o, "%u:", count);
    for (u32 i = 0; i < count; i++) {
        OutF(&o, " %u.%u.%u.%u", paints[i].line, paints[i].col, paints[i].len, paints[i].cls);
    }
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* The window's side of a remote project, talking to lopan serve through a
 * stand-in transport (remote.here: `env`), says what a local reading says:
 * the same index, texts and colours. Random edits made through it, then
 * their undo, leave every byte as it was; after them it still agrees with
 * a fresh local reading. */
static b32 remote_holds(Rng *r, u32 size, Why *why) {
    Arena *arena = ArenaAlloc(GB(1));
    remove_tree(Str8PathJoin(arena, g_tmp, Str8Lit("remote")));
    String8 dir = Str8PathJoin(arena, g_tmp, Str8Lit("remote/proj"));
    Shape s;
    random_shape(r, size, &s);
    write_shape(dir, &s, b_false);
    String8 before = snapshot(arena, dir);

    String8 error;
    /* the questions go to a program, or are answered in this one */
    b32 by_call = rng_below(r, 2) != 0;
    Code_InHere = by_call ? &Code_ByCall : 0;
    Project *rem = by_call ? Proj_OpenHere(dir, Str8(0, 0), Proj_Quiet, arena, &error)
                           : Proj_OpenRemote(Str8(0, 0), Str8Lit("here"), dir, Str8(0, 0), Proj_Quiet, arena, &error);
    if (!rem) {
        WHY(why, "could not open it: %.*s", Str8Expand(error));
        ArenaRelease(arena);
        return b_false;
    }
    Project *loc = Code_Open(dir, Str8(0, 0), Proj_Quiet);
    String8 there = index_text(arena, rem), here = code_index_text(arena, loc);
    b32 ok = was_read(here, why);
    if (ok && !Str8Match(there, here)) {
        first_difference(there, here, why, "the index through the remote and read here differ");
        ok = b_false;
    }
    u32 total = s.c_files + s.py_files;
    for (u32 i = 0; i < total && ok; i++) {
        String8 path = i < s.c_files ? Str8F(arena, "c%u.c", i) : Str8F(arena, "p%u.py", i - s.c_files);
        if (!Str8Match(Proj_Text(rem, path), Code_Text(loc, path))) {
            WHY(why, "the text of %.*s differs through the remote", Str8Expand(path));
            ok = b_false;
        } else if (!Str8Match(paints_text(arena, rem, path), code_paints_text(arena, loc, path))) {
            WHY(why, "the colours of %.*s differ through the remote", Str8Expand(path));
            ok = b_false;
        }
    }
    Code_Close(loc);

    /* edits made there, then their undo */
    Out undo = OutMake(), message = OutMake();
    u32 edits = ok ? 1 + rng_below(r, size / 2 + 1) : 0;
    for (u32 i = 0; i < edits; i++) {
        Index *ix = Idx_Make();
        Proj_Index(rem, ix);
        String8 op = random_edit(arena, r, ix, i);
        Idx_Release(ix);
        apply(rem, op, &undo, &message);
    }
    if (ok && edits) {
        Project *fresh = Code_Open(dir, Str8(0, 0), Proj_Quiet);
        String8 a = index_text(arena, rem), b = code_index_text(arena, fresh);
        if (!Str8Match(a, b)) {
            first_difference(a, b, why, "after edits, the remote and a fresh reading differ");
            ok = b_false;
        }
        Code_Close(fresh);
    }
    String8 rest = Str8Copy(arena, OutString(&undo));
    while (ok && rest.size) {
        String8 op = Str8Eat(&rest, '\n');
        if (op.size && !apply(rem, op, 0, &message)) {
            WHY(why, "an undo was refused through the remote (%.*s)", Str8Expand(OutString(&message)));
            ok = b_false;
        }
    }
    if (ok) {
        String8 after = snapshot(arena, dir);
        if (!Str8Match(before, after)) {
            first_difference(before, after, why, "after the undo through the remote, the files are not as they were");
            ok = b_false;
        }
    }
    Proj_Close(rem);
    Code_InHere = 0;
    ArenaRelease(undo.arena);
    ArenaRelease(message.arena);
    ArenaRelease(arena);
    return ok;
}

/* A remote whose lopan is not there says which setting to give, and the
 * window is not left waiting. */
static b32 remote_missing_holds(Rng *r, u32 size, Why *why) {
    (void)r, (void)size;
    Arena *arena = ArenaAlloc(MB(64));
    String8 error;
    Project *p = Proj_OpenRemote(Str8(0, 0), Str8Lit("gone"), g_tmp, Str8(0, 0), Proj_Quiet, arena, &error);
    b32 ok = !p && Str8FindSubstr(error, Str8Lit("remote.gone.lopan")) != STR8_NOT_FOUND;
    if (!ok) {
        WHY(why, "opened (%d), or the error does not name remote.gone.lopan: %.*s", p != 0, Str8Expand(error));
    }
    Proj_Close(p);
    ArenaRelease(arena);
    return ok;
}

int main(void) {
    Arena *arena = ArenaAlloc(MB(64));
    made_begin(arena);
    /* the settings of the remote properties: lopan serve beside this
     * program, reached by `env` (a stand-in for ssh); and one whose lopan
     * is not there */
    {
        String8 config = Str8PathJoin(arena, g_tmp, Str8Lit("config"));
        String8 here = Str8PathDir(OS_ExePath(arena));
        OS_MakeDirs(Str8PathJoin(arena, config, Str8Lit("lopan")));
        OS_FileWrite(Str8PathJoin(arena, config, Str8Lit("lopan/settings")),
                     Str8F(arena,
                           "remote.here env\nremote.here.lopan '%.*s/lopan'\n"
                           "remote.gone env\nremote.gone.lopan /no/such/lopan\n",
                           Str8Expand(here)));
        OS_SetEnv("XDG_CONFIG_HOME", config);
        Settings_Load();
    }

    prop_run("remote: through lopan serve and by a call, what a reading here says; edits and undo too", 20, 8,
             remote_holds);
    prop_run("remote: a lopan that is not there is named in the error", 1, 1, remote_missing_holds);
    return made_end();
}
