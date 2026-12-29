/*
 * Properties of what reads a folder of code: what must hold whatever the input, checked on many random
 * inputs (tests/prop.h runs them; a failure says how to replay it).
 *
 *   just code-props        (just test runs it too)
 *
 * Projects are made in a directory of their own in the system's temp dir
 * (PROP_TMP says where else), outside any git work tree, and read with the
 * lopan-ts and grammars beside this program, as lopan-code itself would.
 */
#include "code.h"
#include "../../tests/prop.h"
#include "../../tests/made.h"
#include <string.h>

/* what lopan says of the project at dir: its index, as text */
static String8 index_text(Arena *arena, Project *p) {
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

/* After changes, a refresh of a project open all along says what a fresh
 * reading of it says: nothing kept from before (cached answers, a frontend
 * kept running, the old index) shows. */
static b32 refresh_holds(Rng *r, u32 size, Why *why) {
    Arena *arena = ArenaAlloc(GB(1));
    String8 dir = Str8PathJoin(arena, g_tmp, Str8Lit("refresh/proj"));
    remove_tree(Str8PathJoin(arena, g_tmp, Str8Lit("refresh")));
    Shape s;
    random_shape(r, size, &s);
    write_shape(dir, &s, b_false);

    Project *open = Code_Open(dir, Str8(0, 0), Proj_Quiet);
    b32 keep = rng_chance(r, 50); /* as a window keeps its frontends running, or not */
    if (keep) {
        Code_KeepRunning(open);
    }
    index_text(arena, open);

    u32 changes = 1 + rng_below(r, 3);
    for (u32 i = 0; i < changes; i++) {
        change_shape(r, &s);
    }
    remove_extra(dir, &s);
    write_shape(dir, &s, b_false);
    Code_Refresh(open);
    String8 refreshed = index_text(arena, open);

    Project *fresh = Code_Open(dir, Str8(0, 0), Proj_Quiet);
    String8 anew = index_text(arena, fresh);
    b32 ok = was_read(anew, why) && Str8Match(refreshed, anew);
    if (!ok && !why->text[0]) {
        first_difference(refreshed, anew, why,
                         keep ? "refreshed (frontends kept running) and read afresh differ"
                              : "refreshed and read afresh differ");
    }
    Code_Close(fresh);
    Code_Close(open);
    ArenaRelease(arena);
    return ok;
}

/* The same files, written in the other order (so a directory lists them
 * otherwise), give the same index. */
static b32 order_holds(Rng *r, u32 size, Why *why) {
    Arena *arena = ArenaAlloc(GB(1));
    remove_tree(Str8PathJoin(arena, g_tmp, Str8Lit("order")));
    String8 one = Str8PathJoin(arena, g_tmp, Str8Lit("order/one/proj"));
    String8 two = Str8PathJoin(arena, g_tmp, Str8Lit("order/two/proj"));
    Shape s;
    random_shape(r, size, &s);
    write_shape(one, &s, b_false);
    write_shape(two, &s, b_true);

    Project *a = Code_Open(one, Str8(0, 0), Proj_Quiet);
    Project *b = Code_Open(two, Str8(0, 0), Proj_Quiet);
    String8 ta = index_text(arena, a), tb = index_text(arena, b);
    b32 ok = was_read(ta, why) && Str8Match(ta, tb);
    if (!ok && !why->text[0]) {
        first_difference(ta, tb, why, "written in one order and in the other");
    }
    Code_Close(a);
    Code_Close(b);
    ArenaRelease(arena);
    return ok;
}

static u32 g_edits_done, g_edits_refused; /* to see that the property does something */

/* one operation done; on success what undoes it put before `undo` */
static b32 apply(Project *p, String8 op, Out *undo, Out *message) {
    Index *now = Idx_Make();
    Code_Index(p, now);
    Out one = OutMake();
    ArenaClear(message->arena);
    b32 ok = Code_Edit(p, now, op, &one, message, 0);
    if (ok && undo) {
        Out joined = OutMake();
        OutStr(&joined, OutString(&one));
        OutStr(&joined, OutString(undo));
        ArenaRelease(undo->arena);
        *undo = joined;
    }
    ArenaRelease(one.arena);
    Idx_Release(now);
    Code_Refresh(p);
    return ok;
}

/* Random edits, then their undo: every byte of every file is as it was. An
 * edit that is refused changes nothing. */
static b32 undo_holds(Rng *r, u32 size, Why *why) {
    Arena *arena = ArenaAlloc(GB(1));
    remove_tree(Str8PathJoin(arena, g_tmp, Str8Lit("edit")));
    String8 dir = Str8PathJoin(arena, g_tmp, Str8Lit("edit/proj"));
    Shape s;
    random_shape(r, size, &s);
    write_shape(dir, &s, b_false);
    OS_MakeDirs(Str8PathJoin(arena, dir, Str8Lit("lib")));
    OS_FileWrite(Str8PathJoin(arena, dir, Str8Lit("lib/l0.c")),
                 Str8Lit("/* calls into the top */\nint lib_0(int x) {\n    return fn_0_0(x);\n}\n"));
    String8 before = snapshot(arena, dir);

    Project *p = Code_Open(dir, Str8(0, 0), Proj_Quiet);
    Out undo = OutMake(), message = OutMake();
    b32 ok = b_true;
    u32 edits = 1 + rng_below(r, size + 1);
    for (u32 i = 0; i < edits && ok; i++) {
        Index *ix = Idx_Make();
        Code_Index(p, ix);
        String8 op = random_edit(arena, r, ix, i);
        Idx_Release(ix);
        String8 was = snapshot(arena, dir);
        if (apply(p, op, &undo, &message)) {
            g_edits_done++;
        } else {
            g_edits_refused++;
            if (getenv("PROP_SAY"))
                printf("refused: %.*s  (%.*s)\n", Str8Expand(op), Str8Expand(OutString(&message)));
            String8 now = snapshot(arena, dir);
            if (!Str8Match(was, now)) {
                WHY(why, "refused (%.*s), yet files changed: %.*s", Str8Expand(OutString(&message)), Str8Expand(op));
                ok = b_false;
            }
        }
    }
    String8 rest = Str8Copy(arena, OutString(&undo));
    while (ok && rest.size) {
        String8 op = Str8Eat(&rest, '\n');
        if (op.size && !apply(p, op, 0, &message)) {
            WHY(why, "an undo was refused (%.*s): %.*s", Str8Expand(OutString(&message)), (int)Min(op.size, 200),
                (char *)op.str);
            ok = b_false;
        }
    }
    if (ok) {
        String8 after = snapshot(arena, dir);
        if (!Str8Match(before, after)) {
            first_difference(before, after, why, "after the undo, the files are not as they were");
            ok = b_false;
        }
    }
    Code_Close(p);
    ArenaRelease(undo.arena);
    ArenaRelease(message.arena);
    ArenaRelease(arena);
    return ok;
}

/* ---- the tree-sitter plugin, given broken source ---- */

typedef struct {
    String8 path, ext, language;
} Source;

static Source g_sources[256];
static u32 g_source_count;
static String8 g_ts; /* the plugin, beside this program */

static String8 eat_word(String8 *s) {
    while (s->size && (s->str[0] == ' ' || s->str[0] == '\t')) {
        *s = Str8Skip(*s, 1);
    }
    usize n = 0;
    while (n < s->size && s->str[n] != ' ' && s->str[n] != '\t') {
        n++;
    }
    String8 word = Str8Prefix(*s, n);
    *s = Str8Skip(*s, n);
    return word;
}

/* the golden project's files that lopan-ts reads, by the frontends table */
static void find_sources(Arena *arena, String8 dir, String8 table) {
    /* in name order: a directory lists its files in any order, and a seed
     * must pick the same file on every machine */
    OS_DirEntries es = OS_DirListKinds(arena, dir);
    Sort(es.names, es.count, sizeof(String8), cmp_names, 0);
    for (u32 i = 0; i < es.count && g_source_count < ArrayCount(g_sources); i++) {
        String8 path = Str8PathJoin(arena, dir, es.names[i]);
        if (OS_StatPath(path).kind == OS_Kind_Dir) {
            find_sources(arena, path, table);
            continue;
        }
        usize dot = Str8FindByteRev(es.names[i], '.');
        if (dot == STR8_NOT_FOUND) {
            continue;
        }
        String8 ext = Str8Skip(es.names[i], dot + 1);
        String8 rest = table;
        while (rest.size) {
            String8 line = Str8Eat(&rest, '\n');
            String8 word = eat_word(&line);
            if (!Str8Match(word, ext)) {
                continue;
            }
            while (line.size) {
                word = eat_word(&line);
                if (ends_with(word, Str8Lit("lopan-ts"))) {
                    Source *src = &g_sources[g_source_count++];
                    src->path = path;
                    src->ext = ext;
                    src->language = eat_word(&line);
                    break;
                }
            }
            break;
        }
    }
}

static u32 count_lines(String8 text) {
    u32 lines = 0;
    for (u64 i = 0; i < text.size; i++) {
        lines += text.str[i] == '\n';
    }
    if (text.size && text.str[text.size - 1] != '\n') {
        lines++;
    }
    return lines;
}

/* what the plugin said is in the file: every line it names is one of the file's */
static b32 answer_fits(String8 answer, u32 lines, Why *why) {
    u32 last = Max(lines, 1u);
    if (!Str8HasPrefix(answer, Str8Lit("lopan-front"))) {
        WHY(why, "the answer does not start as the protocol says: \"%.*s\"", (int)Min(answer.size, 60),
            (char *)answer.str);
        return b_false;
    }
    while (answer.size) {
        String8 line = Str8Eat(&answer, '\n'), whole = line;
        String8 tag = Str8Eat(&line, '\t');
        u32 from = 0, to = 0;
        if (Str8Match(tag, Str8Lit("d"))) {
            Str8Eat(&line, '\t');
            from = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
            to = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        } else if (Str8Match(tag, Str8Lit("r")) || Str8Match(tag, Str8Lit("p"))) {
            Str8Eat(&line, '\t');
            from = to = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        } else if (Str8Match(tag, Str8Lit("i"))) {
            from = to = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        } else {
            continue;
        }
        if (from < 1 || from > to || to > last) {
            WHY(why, "a record past the file's %u lines: \"%.*s\"", lines, (int)Min(whole.size, 120),
                (char *)whole.str);
            return b_false;
        }
    }
    return b_true;
}

/* pieces of the language's files run together, with bytes put in and
 * taken out: source as it is while someone types, or worse */
static String8 broken_source(Arena *arena, Rng *r, u32 size, Source *base) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    u32 pieces = 1 + rng_below(r, size / 4 + 1);
    for (u32 k = 0; k < pieces; k++) {
        Source *src = base;
        for (u32 tries = 0; tries < 8 && k; tries++) {
            Source *other = &g_sources[rng_below(r, g_source_count)];
            if (Str8Match(other->language, base->language)) {
                src = other;
                break;
            }
        }
        ArenaTemp t = ScratchGet(&arena, 1);
        String8 text = OS_FileRead(t.arena, src->path);
        u32 a = rng_below(r, (u32)text.size + 1), b = rng_below(r, (u32)text.size + 1);
        if (rng_chance(r, 30)) {
            a = 0, b = (u32)text.size;
        }
        OutStr(&o, Str8(text.str + Min(a, b), Max(a, b) - Min(a, b)));
        ScratchRelease(t);
    }
    String8 out = Str8(start, (usize)(arena->base + arena->pos - start));
    u32 hits = rng_below(r, size + 1);
    for (u32 k = 0; k < hits && out.size; k++) {
        u32 at = rng_below(r, (u32)out.size);
        static u8 const odd[] = { 0, '\n', '\r', '"', '\'', '{', '}', '(', ')', '/', '*', '\\', 0xff, 0xc3, '\t' };
        out.str[at] = rng_chance(r, 50) ? odd[rng_below(r, sizeof(odd))] : (u8)rng_below(r, 256);
    }
    return out;
}

/* lopan-ts, given broken source of any language it reads, ends well and
 * names only lines the file has */
static b32 ts_holds(Rng *r, u32 size, Why *why) {
    if (!g_source_count) {
        WHY(why, "no source files found to break");
        return b_false;
    }
    Arena *arena = ArenaAlloc(GB(1));
    Source *base = &g_sources[rng_below(r, g_source_count)];
    String8 text = broken_source(arena, r, size, base);
    String8 dir = Str8PathJoin(arena, g_tmp, Str8Lit("ts"));
    OS_MakeDirs(dir);
    String8 name = Str8F(arena, "x.%.*s", Str8Expand(base->ext));
    OS_FileWrite(Str8PathJoin(arena, dir, name), text);

    String8 argv[4] = { g_ts, base->language, Str8Lit("--grain"),
                        rng_chance(r, 30) ? Str8Lit("block") : Str8Lit("def") };
    i32 code = 0;
    String8 answer = OS_Run(arena, argv, 4, dir, Str8F(arena, "%.*s\n", Str8Expand(name)), b_true, &code);
    b32 ok = code == 0;
    if (!ok) {
        WHY(why,
            "lopan-ts %.*s ended with %d on broken %.*s (PROP_KEEP=1 keeps it, in the temp dir's lopan-props-*/ts)",
            Str8Expand(base->language), code, Str8Expand(base->path));
    } else {
        ok = answer_fits(answer, count_lines(text), why);
    }
    ArenaRelease(arena);
    return ok;
}

int main(void) {
    Arena *arena = ArenaAlloc(MB(64));
    made_begin(arena);
    prop_run("refresh: after changes, the same index as a fresh reading", 40, 12, refresh_holds);
    prop_run("order: files written in another order, the same index", 20, 12, order_holds);
    prop_run("undo: edits and then their undo leave every byte as it was", 25, 10, undo_holds);
    if (g_edits_done) {
        printf("      (%u edits done and undone, %u refused)\n", g_edits_done, g_edits_refused);
    }

    String8 table = OS_FileRead(arena, Str8PathJoin(arena, Lopan_Home(arena), Str8Lit("frontends")));
    find_sources(arena, OS_RealPath(arena, Str8Lit("code/tests/golden/project")), table);
    String8 here = Str8PathDir(OS_ExePath(arena));
    g_ts = Str8PathJoin(arena, here, Str8Lit("lopan-ts"));
    if (OS_StatPath(g_ts).kind != OS_Kind_File) {
        g_ts = Str8PathJoin(arena, here, Str8Lit("lopan-ts.exe"));
    }
    u32 languages = 0;
    for (u32 i = 0; i < g_source_count; i++) {
        u32 j = 0;
        while (j < i && !Str8Match(g_sources[j].language, g_sources[i].language)) {
            j++;
        }
        languages += j == i;
    }
    printf("      (lopan-ts given broken pieces of %u files, in %u languages)\n", g_source_count, languages);
    /* a sanitizer build of lopan-ts: leaks not counted (tree-sitter leaves
     * a little behind when a query pattern does not compile, which
     * lopan-ts asks of it on purpose); every other error still ends it.
     * Read by the programs started from here on, not by this one. */
    if (!getenv("ASAN_OPTIONS")) {
        OS_SetEnv("ASAN_OPTIONS", Str8Lit("detect_leaks=0"));
    }
    prop_run("lopan-ts: broken source never makes it fail, nor name lines the file lacks", 60, 30, ts_holds);

    return made_end();
}
