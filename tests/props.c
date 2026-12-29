/*
 * Properties: what must hold whatever the input, checked on many random
 * inputs (tests/prop.h runs them; a failure says how to replay it).
 *
 *   just props        (just test runs it too)
 *
 * Projects are made in a directory of their own in the system's temp dir
 * (PROP_TMP says where else), outside any git work tree, and read with the
 * lopan-ts and grammars beside this program, as lopan itself would.
 */
#include "../src/lopan.h"
#include "prop.h"
#include <math.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#define dup  _dup
#define dup2 _dup2
#else
#include <unistd.h>
#endif
#include <fcntl.h>

static String8 g_tmp; /* where the projects are made: a directory of our own in the system's temp dir */

/* ---- a random index: directories, files and the functions in them ---- */

/* The same seed gives the same index. Files have lines and functions over
 * them, with calls between the functions: enough for the layout to place
 * things by what ties them. */
static Index *random_index(Rng *r, u32 size) {
    Index *ix = Idx_Make();
    Arena *arena = ArenaAlloc(MB(64));
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("proj"), Str8Lit("h"), 0, 0);

    String8 dirs[64];
    u32 dir_count = 0;
    dirs[dir_count++] = Str8Lit(".");
    u32 want_dirs = Min(rng_below(r, size / 2 + 1), ArrayCount(dirs) - 1);
    for (u32 i = 0; i < want_dirs; i++) {
        String8 up = dirs[rng_below(r, dir_count)];
        String8 id = Str8Match(up, Str8Lit(".")) ? Str8F(arena, "d%u", i) : Str8F(arena, "%.*s/d%u", Str8Expand(up), i);
        Idx_AddNode(ix, id, up, Str8Lit("dir"), Str8PathBase(id), Str8Lit("h"), 0, 0);
        dirs[dir_count++] = id;
    }

    String8 defs[512];
    u32 def_count = 0;
    u32 files = 1 + rng_below(r, size + 1);
    for (u32 i = 0; i < files; i++) {
        String8 up = dirs[rng_below(r, dir_count)];
        String8 path =
            Str8Match(up, Str8Lit(".")) ? Str8F(arena, "f%u.c", i) : Str8F(arena, "%.*s/f%u.c", Str8Expand(up), i);
        u32 lines = rng_between(r, 1, 300);
        Idx_AddNode(ix, path, up, Str8Lit("file"), Str8PathBase(path), Str8Lit("h"), 1, lines);
        Idx_AddAttr(ix, path, Str8Lit("cols"), Str8F(arena, "%u", rng_between(r, 1, 120)));

        /* functions over consecutive runs of its lines */
        u32 at = 1;
        u32 fns = rng_below(r, 6);
        for (u32 k = 0; k < fns && at <= lines && def_count < ArrayCount(defs); k++) {
            u32 end = Min(lines, at + rng_below(r, 40));
            String8 id = Str8F(arena, "%.*s#g%u", Str8Expand(path), k);
            Idx_AddNode(ix, id, path, Str8Lit("fn"), Str8F(arena, "g%u", k), Str8Lit("h"), at, end);
            Idx_AddAttr(ix, id, Str8Lit("cols"), Str8F(arena, "%u", rng_between(r, 1, 120)));
            defs[def_count++] = id;
            at = end + 1 + rng_below(r, 3);
        }
    }
    u32 calls = def_count > 1 ? rng_below(r, def_count * 2) : 0;
    for (u32 i = 0; i < calls; i++) {
        String8 a = defs[rng_below(r, def_count)], b = defs[rng_below(r, def_count)];
        Idx_AddEdge(ix, Str8Lit("call"), a, b, 1 + rng_below(r, 3), Str8Lit("name"));
    }
    Idx_Link(ix);
    ArenaRelease(arena);
    return ix;
}

static b32 same_boxes(Index *a, Index *b, Why *why) {
    for (u32 i = 0; i < a->node_count; i++) {
        Node *x = &a->nodes[i], *y = &b->nodes[i];
        if (x->x != y->x || x->y != y->y || x->w != y->w || x->h != y->h) {
            WHY(why, "%.*s at %g %g %gx%g, then at %g %g %gx%g", Str8Expand(x->id), x->x, x->y, x->w, x->h, y->x, y->y,
                y->w, y->h);
            return b_false;
        }
    }
    return b_true;
}

/* do two boxes share area (more than a hair) */
static b32 overlap(Node *a, Node *b) {
    f64 eps = 1e-6;
    return a->x + eps < b->x + b->w && b->x + eps < a->x + a->w && a->y + eps < b->y + b->h && b->y + eps < a->y + a->h;
}

/* Every box has a size; a child is inside its parent; siblings never
 * overlap; the same index is laid out the same; and a layout read back is
 * kept as it is. */
static b32 layout_holds(Rng *r, u32 size, Why *why) {
    Rng again = *r, third = *r;
    Index *ix = random_index(r, size);
    Lay_Run(ix, 0, Lines_Cut);

    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        b32 sized = n->has_box && n->w > 0 && n->h > 0 && isfinite(n->x) && isfinite(n->y);
        if (!sized) {
            WHY(why, "%.*s has no proper box (%g %g %gx%g)", Str8Expand(n->id), n->x, n->y, n->w, n->h);
            return b_false;
        }
        if (n->parent == NODE_NONE) {
            continue;
        }
        Node *p = &ix->nodes[n->parent];
        f64 eps = 0.011; /* boxes are kept in hundredths */
        b32 inside = n->x >= p->x - eps && n->y >= p->y - eps && n->x + n->w <= p->x + p->w + eps &&
                     n->y + n->h <= p->y + p->h + eps;
        if (!inside) {
            WHY(why, "%.*s (%g %g %gx%g) is not inside %.*s (%g %g %gx%g)", Str8Expand(n->id), n->x, n->y, n->w, n->h,
                Str8Expand(p->id), p->x, p->y, p->w, p->h);
            return b_false;
        }
    }
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *p = &ix->nodes[i];
        for (u32 a = p->first_child; a != NODE_NONE; a = ix->nodes[a].next_sibling) {
            for (u32 b = ix->nodes[a].next_sibling; b != NODE_NONE; b = ix->nodes[b].next_sibling) {
                if (overlap(&ix->nodes[a], &ix->nodes[b])) {
                    WHY(why, "%.*s and %.*s overlap", Str8Expand(ix->nodes[a].id), Str8Expand(ix->nodes[b].id));
                    return b_false;
                }
            }
        }
    }

    Index *same = random_index(&again, size);
    Lay_Run(same, 0, Lines_Cut);
    b32 ok = same_boxes(ix, same, why);
    if (!ok) {
        char text[600];
        snprintf(text, sizeof(text), "laid out twice, differently: %.500s", why->text);
        WHY(why, "%s", text);
    }

    if (ok) {
        Out boxes = OutMake();
        Idx_Write(ix, &boxes, Idx_Boxes);
        Index *back = random_index(&third, size);
        Idx_Parse(back, OutString(&boxes), Str8Lit("boxes"));
        Idx_Link(back);
        Lay_Run(back, 0, Lines_Cut);
        ok = same_boxes(ix, back, why);
        /* PROP_DUMP=DIR: the index and both layouts written there, to look at with lopan */
        char const *dump = getenv("PROP_DUMP");
        if (dump) {
            Out o = OutMake();
            Idx_Write(ix, &o, Idx_Nodes | Idx_Attrs | Idx_Edges);
            OS_FileWrite(Str8F(o.arena, "%s/index.idx", dump), OutString(&o));
            OS_FileWrite(Str8F(o.arena, "%s/first.idx", dump), OutString(&boxes));
            Out second = OutMake();
            Idx_Write(back, &second, Idx_Boxes);
            OS_FileWrite(Str8F(o.arena, "%s/second.idx", dump), OutString(&second));
            ArenaRelease(second.arena);
            ArenaRelease(o.arena);
        }
        if (!ok) {
            char text[600];
            snprintf(text, sizeof(text), "read back and laid out again, moved: %.500s", why->text);
            WHY(why, "%s", text);
        }
        Idx_Release(back);
        ArenaRelease(boxes.arena);
    }
    Idx_Release(same);
    Idx_Release(ix);
    return ok;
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

    Project *open = Proj_Open(dir, Str8(0, 0), Proj_Quiet);
    b32 keep = rng_chance(r, 50); /* as a window keeps its frontends running, or not */
    if (keep) {
        Proj_KeepRunning(open);
    }
    index_text(arena, open);

    u32 changes = 1 + rng_below(r, 3);
    for (u32 i = 0; i < changes; i++) {
        change_shape(r, &s);
    }
    remove_extra(dir, &s);
    write_shape(dir, &s, b_false);
    Proj_Refresh(open);
    String8 refreshed = index_text(arena, open);

    Project *fresh = Proj_Open(dir, Str8(0, 0), Proj_Quiet);
    String8 anew = index_text(arena, fresh);
    b32 ok = was_read(anew, why) && Str8Match(refreshed, anew);
    if (!ok && !why->text[0]) {
        first_difference(refreshed, anew, why,
                         keep ? "refreshed (frontends kept running) and read afresh differ"
                              : "refreshed and read afresh differ");
    }
    Proj_Close(fresh);
    Proj_Close(open);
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

    Project *a = Proj_Open(one, Str8(0, 0), Proj_Quiet);
    Project *b = Proj_Open(two, Str8(0, 0), Proj_Quiet);
    String8 ta = index_text(arena, a), tb = index_text(arena, b);
    b32 ok = was_read(ta, why) && Str8Match(ta, tb);
    if (!ok && !why->text[0]) {
        first_difference(ta, tb, why, "written in one order and in the other");
    }
    Proj_Close(a);
    Proj_Close(b);
    ArenaRelease(arena);
    return ok;
}

static b32 ends_with(String8 s, String8 end) {
    return s.size >= end.size && Str8Match(Str8Suffix(s, end.size), end);
}

/* the next word, spaces and tabs before it skipped */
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

/* ---- an index written and read ---- */

/* a name with what the index format must escape in it (tabs, newlines,
 * backslashes) and more than ASCII; never a / or # (they shape ids) */
static String8 odd_name(Arena *arena, Rng *r, char const *plain) {
    static char const *const bits[] = { "a", "b", "z",  "_", " ", "\t", "\n", "\r", "\\", "\\t",
                                        "é", "λ", "😀", "-", ".", "0",  "9",  "\"", "'",  ";" };
    if (rng_chance(r, 30)) {
        return Str8C(plain);
    }
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutStr(&o, Str8C(plain)); /* kept apart from its siblings by the plain part */
    u32 n = rng_between(r, 1, 6);
    for (u32 i = 0; i < n; i++) {
        OutStr(&o, Str8C(bits[rng_below(r, ArrayCount(bits))]));
    }
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* a random index with every kind of record, and odd names in it */
static Index *odd_index(Rng *r, u32 size, Arena *arena) {
    Index *ix = Idx_Make();
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("proj"), Str8Lit("h0"), 0, 0);
    String8 ids[256];
    u32 count = 0;
    ids[count++] = Str8Lit(".");
    u32 want = Min(1 + rng_below(r, size * 3 + 1), (u32)ArrayCount(ids) - 1);
    for (u32 i = 0; i < want; i++) {
        String8 up = ids[rng_below(r, count)];
        String8 name = odd_name(arena, r, (char const *)Str8F(arena, "n%u", i).str);
        b32 top = Str8Match(up, Str8Lit("."));
        b32 in_file = Str8FindByte(up, '#') != STR8_NOT_FOUND || (!top && rng_chance(r, 40));
        String8 id;
        if (top) {
            id = name;
        } else {
            id = Str8F(arena, "%.*s%c%.*s", Str8Expand(up), in_file ? '#' : '/', Str8Expand(name));
        }
        static char const *const kinds[] = { "dir", "file", "fn", "type", "group", "text" };
        String8 kind = Str8C(kinds[rng_below(r, ArrayCount(kinds))]);
        u32 l0 = rng_below(r, 200), l1 = l0 + rng_below(r, 50);
        Idx_AddNode(ix, id, up, kind, name, Str8F(arena, "h%u", rng_below(r, 1000)), l0, l1);
        ids[count++] = id;
    }
    static char const *const types[] = { "call", "use", "import", "declare", "cochange", "layer:odd" };
    u32 edges = rng_below(r, count * 2);
    for (u32 i = 0; i < edges; i++) {
        Idx_AddEdge(ix, Str8C(types[rng_below(r, ArrayCount(types))]), ids[rng_below(r, count)],
                    ids[rng_below(r, count)], 1 + rng_below(r, 9), odd_name(arena, r, "how"));
    }
    u32 attrs = rng_below(r, count * 2);
    for (u32 i = 0; i < attrs; i++) {
        Idx_AddAttr(ix, ids[rng_below(r, count)], odd_name(arena, r, "key"), odd_name(arena, r, "value"));
    }
    u32 refs = rng_below(r, count * 2);
    for (u32 i = 0; i < refs; i++) {
        b32 matched = rng_chance(r, 60);
        Idx_AddRef(ix, Str8C(types[rng_below(r, 2)]), ids[rng_below(r, count)], 1 + rng_below(r, 300),
                   1 + rng_below(r, 80), odd_name(arena, r, "name"), matched ? ids[rng_below(r, count)] : Str8(0, 0),
                   matched && rng_chance(r, 30));
    }
    u32 labels = rng_below(r, count);
    for (u32 i = 0; i < labels; i++) {
        Idx_AddLabel(ix, ids[rng_below(r, count)], Str8F(arena, "h%u", rng_below(r, 1000)),
                     odd_name(arena, r, "label"));
    }
    Idx_Link(ix);
    return ix;
}

static String8 written(Arena *arena, Index *ix, u32 what) {
    Out o = OutMake();
    Idx_Write(ix, &o, what);
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return text;
}

/* An index written, read back and written again comes out the same, with
 * nothing found wrong in it: escaping and numbers survive the trip. */
static b32 round_trip_holds(Rng *r, u32 size, Why *why) {
    Arena *arena = ArenaAlloc(GB(1));
    Index *ix = odd_index(r, size, arena);
    Lay_Run(ix, 0, rng_below(r, 3));
    String8 first = written(arena, ix, Idx_All);

    Index *back = Idx_Make();
    Idx_Parse(back, first, Str8Lit("written"));
    Idx_Link(back);
    String8 second = written(arena, back, Idx_All);
    b32 ok = Str8Match(first, second);
    if (!ok) {
        first_difference(first, second, why, "written, read back and written again");
    } else if (Idx_Error(back).size) {
        ok = b_false;
        WHY(why, "read back, it was found wrong: %.*s", Str8Expand(Idx_Error(back)));
    }
    Idx_Release(back);
    Idx_Release(ix);
    ArenaRelease(arena);
    return ok;
}

/* ---- the settings file, one key changed ---- */

/* a line of a settings file, of any sort: blank, a comment, a setting with
 * odd spacing, ended one way or the other */
static void random_settings_line(Rng *r, Out *o, String8 const *keys, u32 key_count) {
    char const *blanks[] = { "", " ", "\t", "   " };
    u32 sort = rng_below(r, 10);
    if (sort == 0) {
        OutStr(o, Str8C(blanks[rng_below(r, 4)]));
    } else if (sort == 1) {
        OutStr(o, Str8C(blanks[rng_below(r, 4)]));
        OutStr(o, Str8Lit("# "));
        OutStr(o, keys[rng_below(r, key_count)]);
        OutStr(o, Str8Lit(" a note"));
    } else {
        OutStr(o, Str8C(blanks[rng_below(r, 4)]));
        OutStr(o, keys[rng_below(r, key_count)]);
        if (rng_chance(r, 90)) {
            OutStr(o, Str8C(blanks[1 + rng_below(r, 3)]));
            OutF(o, "v%u w", rng_below(r, 5));
        }
        OutStr(o, Str8C(blanks[rng_below(r, 4)]));
    }
    OutStr(o, rng_chance(r, 20) ? Str8Lit("\r\n") : Str8Lit("\n"));
}

/* the lines of `text` that are not settings of `key`, joined: what a change to `key` may not touch */
static String8 settings_others(Arena *arena, String8 text, String8 key) {
    Out o = OutMake();
    while (text.size) {
        usize len = 0;
        while (len < text.size && text.str[len] != '\n')
            len++;
        usize next = len < text.size ? len + 1 : len;
        String8 line = Str8Prefix(text, next);
        text = Str8Skip(text, next);

        String8 body = Str8Trim(line);
        usize k = 0;
        while (k < body.size && body.str[k] != ' ' && body.str[k] != '\t')
            k++;
        if (Str8Match(Str8Prefix(body, k), key))
            continue;
        OutStr(&o, line);
    }
    String8 made = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return made;
}

/* the value the file gives a key, as Settings_Load reads it: the first line of the key */
static String8 settings_value(String8 text, String8 key, b32 *there) {
    *there = b_false;
    while (text.size) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        if (!line.size || line.str[0] == '#')
            continue;
        usize k = 0;
        while (k < line.size && line.str[k] != ' ' && line.str[k] != '\t')
            k++;
        if (Str8Match(Str8Prefix(line, k), key)) {
            *there = b_true;
            return Str8Trim(Str8Skip(line, k));
        }
    }
    return Str8(0, 0);
}

static b32 settings_holds(Rng *r, u32 size, Why *why) {
    Arena *arena = ArenaAlloc(MB(64));
    String8 keys[] = { Str8Lit("theme"), Str8Lit("editor"), Str8Lit("remote.box"), Str8Lit("remote.box.lopan"),
                       Str8Lit("x") };
    Out o = OutMake();
    u32 lines = rng_below(r, size * 2 + 1);
    for (u32 i = 0; i < lines; i++)
        random_settings_line(r, &o, keys, ArrayCount(keys));
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    if (text.size && rng_chance(r, 20))
        text.size--; /* a last line without its end */

    b32 ok = b_true;
    for (u32 step = 0; ok && step < 6; step++) {
        String8 key = keys[rng_below(r, ArrayCount(keys))];
        String8 value = rng_chance(r, 30) ? Str8(0, 0) : Str8F(arena, "new%u value", rng_below(r, 4));
        String8 now = Settings_Edit(arena, text, key, value);

        b32 was_there, is_there;
        String8 was = settings_value(text, key, &was_there);
        String8 is = settings_value(now, key, &is_there);
        b32 fresh_file = !text.size && value.size; /* gets its first line, a comment */

        if (value.size && !(is_there && Str8Match(is, value))) {
            ok = b_false;
            WHY(why, "set %.*s to '%.*s', read back '%.*s'", Str8Expand(key), Str8Expand(value), Str8Expand(is));
        } else if (!value.size && is_there) {
            ok = b_false;
            WHY(why, "%.*s taken away, and still there: '%.*s'", Str8Expand(key), Str8Expand(is));
        } else if (value.size && was_there && Str8Match(was, value) && !Str8Match(text, now)) {
            ok = b_false;
            WHY(why, "%.*s was already '%.*s', and the text changed", Str8Expand(key), Str8Expand(value));
        } else if (!fresh_file) {
            String8 before = settings_others(arena, text, key);
            String8 after = settings_others(arena, now, key);
            /* a last line without an end is given one when a line is added after it */
            b32 end_added = after.size == before.size + 1 || after.size == before.size + 2;
            b32 same = Str8Match(before, after) || (end_added && Str8HasPrefix(after, before));
            if (!same) {
                ok = b_false;
                first_difference(before, after, why, "the lines of other keys, before and after");
            }
        }
        text = now;
    }
    ArenaRelease(arena);
    return ok;
}

/* ---- a damaged index read ---- */

/* what lopan says on stderr of what it reads (rightly: it is damaged),
 * into a file instead, unless PROP_LOUD is set */
static int quiet_begin(void) {
    if (getenv("PROP_LOUD")) {
        return -1;
    }
    fflush(stderr);
    int was = dup(2);
    ArenaTemp t = ScratchGet(0, 0);
    int sink =
        open(Str8CStr(t.arena, Str8PathJoin(t.arena, g_tmp, Str8Lit("said.txt"))), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    ScratchRelease(t);
    if (sink >= 0) {
        dup2(sink, 2);
        close(sink);
    }
    return was;
}

static void quiet_end(int was) {
    if (was >= 0) {
        fflush(stderr);
        dup2(was, 2);
        close(was);
    }
}

/* the text with lines dropped, doubled, cut short, swapped, fields
 * replaced by ids that are not there, and junk */
static String8 damage(Arena *arena, Rng *r, String8 text, String8 *ids, u32 id_count) {
    static char const *const junk[] = { "",      "nope",      "nope/x#y", "-5", "99999999999999999999",
                                        "nan",   "1e400",     "\\",       "\t", ".",
                                        "lopan", "4294967295" };
    String8 lines[4096];
    u32 n = 0;
    while (text.size && n < ArrayCount(lines)) {
        lines[n++] = Str8Eat(&text, '\n');
    }
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    for (u32 i = 0; i < n; i++) {
        String8 line = lines[i];
        if (i == 0 && rng_chance(r, 95)) {
            OutF(&o, "%.*s\n", Str8Expand(line)); /* the header, mostly kept: else nothing is read */
            continue;
        }
        u32 roll = rng_below(r, 100);
        if (roll < 60) {
            OutF(&o, "%.*s\n", Str8Expand(line));
        } else if (roll < 68) {
            /* dropped */
        } else if (roll < 73) {
            OutF(&o, "%.*s\n%.*s\n", Str8Expand(line), Str8Expand(line));
        } else if (roll < 78) {
            OutF(&o, "%.*s\n", (int)rng_below(r, (u32)line.size + 1), (char *)line.str);
        } else if (roll < 83) {
            OutF(&o, "%.*s\n", Str8Expand(lines[rng_below(r, n)]));
        } else if (roll < 95) {
            /* one field replaced: by another id (a parent that makes a ring), or junk */
            u32 fields = 1;
            for (u32 k = 0; k < line.size; k++) {
                fields += line.str[k] == '\t';
            }
            u32 which = 1 + rng_below(r, fields > 1 ? fields - 1 : 1);
            String8 rest = line;
            for (u32 f = 0; rest.size || f <= which; f++) {
                String8 field = Str8Eat(&rest, '\t');
                if (f) {
                    OutStr(&o, Str8Lit("\t"));
                }
                if (f == which) {
                    OutStr(&o, rng_chance(r, 60) && id_count ? ids[rng_below(r, id_count)]
                                                             : Str8C(junk[rng_below(r, ArrayCount(junk))]));
                } else {
                    OutStr(&o, field);
                }
                if (!rest.size && f >= which) {
                    break;
                }
            }
            OutStr(&o, Str8Lit("\n"));
        } else {
            u32 bytes = rng_between(r, 1, 12);
            for (u32 k = 0; k < bytes; k++) {
                u8 c = (u8)rng_below(r, 256);
                OutStr(&o, Str8(&c, 1));
            }
            OutStr(&o, Str8Lit("\n"));
        }
    }
    String8 out = Str8(start, (usize)(arena->base + arena->pos - start));
    if (rng_chance(r, 20)) {
        out.size = rng_below(r, (u32)out.size + 1); /* cut off anywhere */
    }
    return out;
}

/* the index is one tree: one root, every other node under a parent that
 * is there, reached from the root once, at the depth below its parent's */
static b32 is_sound(Index *ix, Why *why) {
    u32 n = ix->node_count;
    if (!n) {
        return b_true;
    }
    if (ix->root >= n || ix->nodes[ix->root].parent != NODE_NONE) {
        WHY(why, "no proper root (%u of %u nodes)", ix->root, n);
        return b_false;
    }
    for (u32 i = 0; i < n; i++) {
        Node *x = &ix->nodes[i];
        if (i != ix->root && x->parent >= n) {
            WHY(why, "%.*s has a parent that is not there (%u)", Str8Expand(x->id), x->parent);
            return b_false;
        }
    }
    ArenaTemp t = ScratchGet(0, 0);
    u8 *seen = PushArray(t.arena, u8, n);
    u32 *stack = PushArrayNoZero(t.arena, u32, n + 1);
    u32 top = 0, reached = 0;
    b32 ok = b_true;
    stack[top++] = ix->root;
    seen[ix->root] = 1;
    while (top && ok) {
        u32 at = stack[--top];
        reached++;
        u32 kids = 0;
        for (u32 c = ix->nodes[at].first_child; c != NODE_NONE && ok; c = ix->nodes[c].next_sibling) {
            Node *kid = c < n ? &ix->nodes[c] : 0;
            if (!kid || seen[c] || kid->parent != at || kid->depth != ix->nodes[at].depth + 1) {
                WHY(why, "the children of %.*s are not right (child %u)", Str8Expand(ix->nodes[at].id), c);
                ok = b_false;
                break;
            }
            seen[c] = 1;
            stack[top++] = c;
            kids++;
        }
        if (ok && kids != ix->nodes[at].child_count) {
            WHY(why, "%.*s says %u children and has %u", Str8Expand(ix->nodes[at].id), ix->nodes[at].child_count, kids);
            ok = b_false;
        }
    }
    if (ok && reached != n) {
        WHY(why, "%u of %u nodes are reached from the root", reached, n);
        ok = b_false;
    }
    for (u32 i = 0; i < ix->edge_count && ok; i++) {
        Edge *e = &ix->edges[i];
        if ((e->src != NODE_NONE && e->src >= n) || (e->dst != NODE_NONE && e->dst >= n)) {
            WHY(why, "an edge goes to a node that is not there");
            ok = b_false;
        }
    }
    for (u32 i = 0; i < ix->ref_count && ok; i++) {
        Ref *f = &ix->refs[i];
        if ((f->src != NODE_NONE && f->src >= n) || (f->dst != NODE_NONE && f->dst >= n)) {
            WHY(why, "a mention is in or of a node that is not there");
            ok = b_false;
        }
    }
    ScratchRelease(t);
    return ok;
}

/* A damaged index is read without a crash and comes out one sound tree,
 * linked once or twice; and laying it out still works. */
static b32 damaged_holds(Rng *r, u32 size, Why *why) {
    Arena *arena = ArenaAlloc(GB(1));
    Index *ix = odd_index(r, size, arena);
    Lay_Run(ix, 0, Lines_Cut);
    String8 text = written(arena, ix, Idx_All);
    String8 *ids = PushArray(arena, String8, ix->node_count + 1);
    for (u32 i = 0; i < ix->node_count; i++) {
        ids[i] = Str8Copy(arena, ix->nodes[i].id);
    }
    String8 bad = damage(arena, r, text, ids, ix->node_count);

    int was = quiet_begin();
    Index *back = Idx_Make();
    Idx_Parse(back, bad, Str8Lit("damaged"));
    Idx_Link(back);
    b32 ok = is_sound(back, why);
    if (ok) {
        Idx_Link(back);
        ok = is_sound(back, why);
    }
    if (ok && back->node_count) {
        Lay_Run(back, 0, Lines_Cut);
    }
    quiet_end(was);
    if (!ok && getenv("PROP_DUMP")) {
        OS_FileWrite(Str8F(arena, "%s/damaged.idx", getenv("PROP_DUMP")), bad);
    }
    Idx_Release(back);
    Idx_Release(ix);
    ArenaRelease(arena);
    return ok;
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

static u32 g_edits_done, g_edits_refused; /* to see that the property does something */

/* one operation done; on success what undoes it put before `undo` */
static b32 apply(Project *p, String8 op, Out *undo, Out *message) {
    Index *now = Idx_Make();
    Proj_Index(p, now);
    Out one = OutMake();
    ArenaClear(message->arena);
    b32 ok = Edit_Apply(p, now, op, &one, message, 0);
    if (ok && undo) {
        Out joined = OutMake();
        OutStr(&joined, OutString(&one));
        OutStr(&joined, OutString(undo));
        ArenaRelease(undo->arena);
        *undo = joined;
    }
    ArenaRelease(one.arena);
    Idx_Release(now);
    Proj_Refresh(p);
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

    Project *p = Proj_Open(dir, Str8(0, 0), Proj_Quiet);
    Out undo = OutMake(), message = OutMake();
    b32 ok = b_true;
    u32 edits = 1 + rng_below(r, size + 1);
    for (u32 i = 0; i < edits && ok; i++) {
        Index *ix = Idx_Make();
        Proj_Index(p, ix);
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
    Proj_Close(p);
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
    Project *rem = rng_below(r, 2)
                       ? Proj_OpenHere(dir, Str8(0, 0), Proj_Quiet, arena, &error)
                       : Proj_OpenRemote(Str8(0, 0), Str8Lit("here"), dir, Str8(0, 0), Proj_Quiet, arena, &error);
    if (!rem) {
        WHY(why, "could not open it: %.*s", Str8Expand(error));
        ArenaRelease(arena);
        return b_false;
    }
    Project *loc = Proj_Open(dir, Str8(0, 0), Proj_Quiet);
    String8 there = index_text(arena, rem), here = index_text(arena, loc);
    b32 ok = was_read(here, why);
    if (ok && !Str8Match(there, here)) {
        first_difference(there, here, why, "the index through the remote and read here differ");
        ok = b_false;
    }
    u32 total = s.c_files + s.py_files;
    for (u32 i = 0; i < total && ok; i++) {
        String8 path = i < s.c_files ? Str8F(arena, "c%u.c", i) : Str8F(arena, "p%u.py", i - s.c_files);
        if (!Str8Match(Proj_Text(rem, path), Proj_Text(loc, path))) {
            WHY(why, "the text of %.*s differs through the remote", Str8Expand(path));
            ok = b_false;
        } else if (!Str8Match(paints_text(arena, rem, path), paints_text(arena, loc, path))) {
            WHY(why, "the colours of %.*s differ through the remote", Str8Expand(path));
            ok = b_false;
        }
    }
    Proj_Close(loc);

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
        Project *fresh = Proj_Open(dir, Str8(0, 0), Proj_Quiet);
        String8 a = index_text(arena, rem), b = index_text(arena, fresh);
        if (!Str8Match(a, b)) {
            first_difference(a, b, why, "after edits, the remote and a fresh reading differ");
            ok = b_false;
        }
        Proj_Close(fresh);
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

    prop_run("layout: boxes sized, inside their parent, never overlapping, the same every time", 300, 40, layout_holds);
    prop_run("refresh: after changes, the same index as a fresh reading", 40, 12, refresh_holds);
    prop_run("order: files written in another order, the same index", 20, 12, order_holds);
    prop_run("round trip: an index written and read back is the same", 300, 30, round_trip_holds);
    prop_run("damaged: a broken index is read as one sound tree", 500, 30, damaged_holds);
    prop_run("settings: one key changed, every other line as it was", 500, 30, settings_holds);
    prop_run("undo: edits and then their undo leave every byte as it was", 25, 10, undo_holds);
    prop_run("remote: through lopan serve, what a local reading says; edits and undo too", 20, 8, remote_holds);
    prop_run("remote: a lopan that is not there is named in the error", 1, 1, remote_missing_holds);
    if (g_edits_done) {
        printf("      (%u edits done and undone, %u refused)\n", g_edits_done, g_edits_refused);
    }

    String8 table = OS_FileRead(arena, Str8PathJoin(arena, Lopan_Home(arena), Str8Lit("frontends")));
    find_sources(arena, OS_RealPath(arena, Str8Lit("tests/golden/project")), table);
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
