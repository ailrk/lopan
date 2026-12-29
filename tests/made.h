/*
 * Made for tests: a random project on disk, changes to it, random edits; and the folder they are made in.
 * Included after prop.h by those that need it (tests/ways.c, and tests/props.c here and in lopan-code).
 */
#ifndef MADE_H
#define MADE_H

static String8 g_tmp; /* where the projects are made: a directory of our own in the system's temp dir */

static b32 ends_with(String8 s, String8 end) {
    return s.size >= end.size && Str8Match(Str8Suffix(s, end.size), end);
}

/* ---- a random project on disk ---- */

static void remove_tree(String8 path) {
    ArenaTemp t = ScratchGet(0, 0);
    OS_DirEntries es = OS_DirListKinds(t.arena, path);
    for (u32 i = 0; i < es.count; i++) {
        String8 child = Str8PathJoin(t.arena, path, es.names[i]);
        if (OS_StatPath(child).kind == OS_Kind_Dir) {
            remove_tree(child);
        } else {
            OS_Remove(child);
        }
    }
    OS_Remove(path);
    ScratchRelease(t);
}

/* A small project: C files whose functions call one another, and Python
 * files that import one another and call what they import. */
typedef struct {
    u32 c_files, py_files;
    u32 fns[16];      /* functions in each C file */
    u32 calls[16][8]; /* what each calls: file * 8 + function, or ~0 for nothing */
    u32 py_calls[8];  /* the Python file each imports and calls, or ~0 */
    u32 extra;        /* a version mark, so a change is a change */
} Shape;

static void random_shape(Rng *r, u32 size, Shape *s) {
    memset(s, 0, sizeof(*s));
    s->c_files = 1 + rng_below(r, Min(size, 15u) + 1);
    s->py_files = rng_below(r, Min(size / 2, 7u) + 1);
    for (u32 f = 0; f < s->c_files; f++) {
        s->fns[f] = 1 + rng_below(r, 6);
        for (u32 k = 0; k < 8; k++) {
            s->calls[f][k] = ~0u;
        }
    }
    for (u32 f = 0; f < s->c_files; f++) {
        for (u32 k = 0; k < s->fns[f]; k++) {
            if (rng_chance(r, 70)) {
                u32 g = rng_below(r, s->c_files);
                s->calls[f][k] = g * 8 + rng_below(r, s->fns[g]);
            }
        }
    }
    for (u32 f = 0; f < s->py_files; f++) {
        s->py_calls[f] = s->py_files > 1 && rng_chance(r, 70) ? rng_below(r, s->py_files) : ~0u;
    }
}

static String8 c_text(Arena *arena, Shape *s, u32 f) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutF(&o, "/* file %u, version %u */\n", f, s->extra);
    for (u32 k = 0; k < s->fns[f]; k++) {
        u32 c = s->calls[f][k];
        if (c == ~0u) {
            OutF(&o, "int fn_%u_%u(int x) {\n    return x + %u;\n}\n\n", f, k, k);
        } else {
            OutF(&o, "int fn_%u_%u(int x) {\n    return fn_%u_%u(x) * 2;\n}\n\n", f, k, c / 8, c % 8);
        }
    }
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

static String8 py_text(Arena *arena, Shape *s, u32 f) {
    u32 c = s->py_calls[f];
    if (c == ~0u || c == f) {
        return Str8F(arena, "def run_%u(x):\n    return x + 1\n", f);
    }
    return Str8F(arena, "from p%u import run_%u\n\ndef run_%u(x):\n    return run_%u(x) * 2\n", c, c, f, c);
}

/* the shape's files written into dir; `backwards` writes them in the other order */
static void write_shape(String8 dir, Shape *s, b32 backwards) {
    ArenaTemp t = ScratchGet(0, 0);
    OS_MakeDirs(dir);
    u32 total = s->c_files + s->py_files;
    for (u32 n = 0; n < total; n++) {
        u32 i = backwards ? total - 1 - n : n;
        String8 name, text;
        if (i < s->c_files) {
            name = Str8F(t.arena, "c%u.c", i);
            text = c_text(t.arena, s, i);
        } else {
            u32 f = i - s->c_files;
            name = Str8F(t.arena, "p%u.py", f);
            text = py_text(t.arena, s, f);
        }
        OS_FileWrite(Str8PathJoin(t.arena, dir, name), text);
    }
    ScratchRelease(t);
}

/* the project was read: its first file is in the index (a project read
 * as empty would make every comparison hold, and test nothing) */
static b32 was_read(String8 index, Why *why) {
    if (Str8FindSubstr(index, Str8Lit("\nn\tc0.c\t")) == STR8_NOT_FOUND) {
        WHY(why, "the project was read as empty");
        return b_false;
    }
    return b_true;
}

/* where two texts first differ, as a line of each */
static void first_difference(String8 a, String8 b, Why *why, char const *what) {
    u32 line = 1;
    while (a.size && b.size) {
        String8 la = Str8Eat(&a, '\n'), lb = Str8Eat(&b, '\n');
        if (!Str8Match(la, lb)) {
            WHY(why, "%s, line %u: \"%.*s\" against \"%.*s\"", what, line, (int)Min(la.size, 120), (char *)la.str,
                (int)Min(lb.size, 120), (char *)lb.str);
            return;
        }
        line++;
    }
    WHY(why, "%s: one is longer (line %u)", what, line);
}

/* one random change to the project: a call moved, a function added or
 * gone, a file added or gone, a Python import changed */
static void change_shape(Rng *r, Shape *s) {
    s->extra++;
    u32 f = rng_below(r, s->c_files);
    switch (rng_below(r, 5)) {
    case 0: {
        u32 g = rng_below(r, s->c_files);
        s->calls[f][rng_below(r, s->fns[f])] = rng_chance(r, 20) ? ~0u : g * 8 + rng_below(r, s->fns[g]);
    } break;
    case 1:
        if (s->fns[f] < 8) {
            s->calls[f][s->fns[f]++] = ~0u;
        }
        break;
    case 2:
        if (s->fns[f] > 1) {
            s->fns[f]--;
        }
        break;
    case 3:
        if (s->c_files < 16) {
            u32 n = s->c_files++;
            s->fns[n] = 1;
            s->calls[n][0] = f * 8;
        }
        break;
    default:
        if (s->py_files) {
            u32 p = rng_below(r, s->py_files);
            s->py_calls[p] = rng_below(r, s->py_files);
        }
        break;
    }
}

/* the files of the shape that are no longer in it, gone from dir */
static void remove_extra(String8 dir, Shape *s) {
    ArenaTemp t = ScratchGet(0, 0);
    for (u32 i = s->c_files; i < 16; i++) {
        OS_Remove(Str8PathJoin(t.arena, dir, Str8F(t.arena, "c%u.c", i)));
    }
    ScratchRelease(t);
}

/* ---- editing, and undoing it ---- */

static int cmp_names(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(*(String8 const *)a, *(String8 const *)b);
}

/* every directory and file under dir, with its bytes, in name order */
static void snapshot_into(Out *o, String8 dir, String8 rel) {
    ArenaTemp t = ScratchGet(&o->arena, 1);
    OS_DirEntries es = OS_DirListKinds(t.arena, dir);
    String8 *names = PushArray(t.arena, String8, es.count + 1);
    for (u32 i = 0; i < es.count; i++) {
        names[i] = es.names[i];
    }
    Sort(names, es.count, sizeof(String8), cmp_names, 0);
    for (u32 i = 0; i < es.count; i++) {
        String8 path = Str8PathJoin(t.arena, dir, names[i]);
        String8 name = rel.size ? Str8F(t.arena, "%.*s/%.*s", Str8Expand(rel), Str8Expand(names[i])) : names[i];
        if (OS_StatPath(path).kind == OS_Kind_Dir) {
            OutF(o, "dir %.*s\n", Str8Expand(name));
            snapshot_into(o, path, name);
        } else {
            String8 bytes = OS_FileRead(t.arena, path);
            OutF(o, "file %.*s %llu\n%.*s\n", Str8Expand(name), (unsigned long long)bytes.size, Str8Expand(bytes));
        }
    }
    ScratchRelease(t);
}

static String8 snapshot(Arena *arena, String8 dir) {
    Out o = OutMake();
    snapshot_into(&o, dir, Str8(0, 0));
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return text;
}

/* the nodes of one kind: files, directories, or what is in files */
static u32 nodes_of(Index *ix, u32 *out, int which) {
    u32 count = 0;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *x = &ix->nodes[i];
        b32 in_file = x->parent != NODE_NONE && ix->nodes[x->parent].kind_id == Kind_File;
        b32 take = which == 0 ? x->kind_id == Kind_File : which == 1 ? x->kind_id == Kind_Dir : in_file;
        if (take) {
            out[count++] = i;
        }
    }
    return count;
}

/* a random operation on the project as the index has it (docs/edit.md) */
static String8 random_edit(Arena *arena, Rng *r, Index *ix, u32 step) {
    u32 *files = PushArray(arena, u32, ix->node_count + 1), *dirs = PushArray(arena, u32, ix->node_count + 1);
    u32 *defs = PushArray(arena, u32, ix->node_count + 1);
    u32 nf = nodes_of(ix, files, 0), nd = nodes_of(ix, dirs, 1), nn = nodes_of(ix, defs, 2);
    String8 file = nf ? ix->nodes[files[rng_below(r, nf)]].id : Str8Lit("c0.c");
    String8 dir = ix->nodes[dirs[rng_below(r, nd)]].id;
    String8 def = nn ? ix->nodes[defs[rng_below(r, nn)]].id : file;
    b32 py = ends_with(file, Str8Lit(".py"));
    String8 code = py ? Str8F(arena, "def w%u(x):\n    return x\n", step)
                      : Str8F(arena, "int w%u(int x) {\n    return fn_0_0(x);\n}\n", step);

    String8 f[4];
    u32 n = 0;
    switch (rng_below(r, 10)) {
    case 0: /* a definition renamed, at every mention */
        f[n++] = Str8Lit("rename"), f[n++] = def, f[n++] = Str8Lit(""), f[n++] = Str8F(arena, "r%u", step);
        break;
    case 1: { /* a file renamed: its importers follow */
        String8 base = Str8PathBase(file);
        f[n++] = Str8Lit("rename"), f[n++] = file, f[n++] = Str8Lit(""),
        f[n++] = Str8F(arena, "z%u%.*s", step, Str8Expand(base));
    } break;
    case 2: /* a definition into another file */
        f[n++] = Str8Lit("move"), f[n++] = def, f[n++] = Str8Lit(""), f[n++] = file;
        break;
    case 3: /* a file into a directory */
        f[n++] = Str8Lit("move"), f[n++] = file, f[n++] = Str8Lit(""), f[n++] = dir;
        break;
    case 4:
        f[n++] = Str8Lit("remove"), f[n++] = rng_chance(r, 70) ? def : file;
        break;
    case 5:
        f[n++] = Str8Lit("write"), f[n++] = def, f[n++] = Str8Lit(""), f[n++] = code;
        break;
    case 6:
        f[n++] = Str8Lit("insert"), f[n++] = file, f[n++] = Str8Lit(""), f[n++] = code;
        break;
    case 7:
        f[n++] = Str8Lit("new"), f[n++] = Str8Lit("file"),
        f[n++] = Str8F(arena, "d%u/n%u.%s", rng_below(r, 3), step, rng_chance(r, 50) ? "py" : "c"), f[n++] = code;
        break;
    case 8:
        f[n++] = Str8Lit("remove"), f[n++] = dir; /* the root is refused */
        break;
    default:
        f[n++] = Str8Lit("rename"), f[n++] = dir, f[n++] = Str8Lit(""), f[n++] = Str8F(arena, "dir%u", step);
        break;
    }
    /* (begun after the names above, which are in the same arena) */
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    for (u32 i = 0; i < n; i++) {
        if (i) {
            OutStr(&o, Str8Lit("\t"));
        }
        OutField(&o, f[i]);
    }
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* the folder, and what these programs keep of their own is in it, too */
static void made_begin(Arena *arena) {
    /* the projects are made outside any git work tree: in one, lopan
     * leaves out the files git ignores (as dist/ is in lopan's) */
    char const *base = getenv("PROP_TMP");
    char const *const temps[] = { "TMPDIR", "TEMP", "TMP" };
    for (u32 i = 0; i < ArrayCount(temps) && !base; i++) {
        base = getenv(temps[i]);
    }
    String8 tmp = Str8F(arena, "%s/lopan-props-%llu-%llu", base ? base : "/tmp", (unsigned long long)OS_UnixTime(),
                        (unsigned long long)OS_NowMs());
    OS_MakeDirs(tmp);
    g_tmp = OS_RealPath(arena, tmp);
    /* the cache and the saved state of these projects: here, not the user's */
    OS_SetEnv("XDG_CACHE_HOME", Str8PathJoin(arena, g_tmp, Str8Lit("cache")));
    OS_SetEnv("XDG_STATE_HOME", Str8PathJoin(arena, g_tmp, Str8Lit("state")));
}

static int made_end(void) {
    if (!getenv("PROP_KEEP")) {
        remove_tree(g_tmp);
    }
    if (g_props_failed) {
        printf("props: %d failed\n", g_props_failed);
        return 1;
    }
    printf("props: all held\n");
    return 0;
}

#endif /* MADE_H */
