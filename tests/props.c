/*
 * Properties: what must hold whatever the input, checked on many random
 * inputs (tests/prop.h runs them; a failure says how to replay it).
 *
 *   just props        (just test runs it too)
 *
 * Projects are made under dist/props-tmp/ and read with the lopan-ts and
 * grammars beside this program, as lopan itself would.
 */
#include "../src/lopan/lopan.h"
#include "prop.h"
#include <math.h>
#include <string.h>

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
        snprintf(text, sizeof(text), "laid out twice, differently: %s", why->text);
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
            snprintf(text, sizeof(text), "read back and laid out again, moved: %s", why->text);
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

static String8 g_tmp; /* dist/props-tmp, as an absolute path */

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
    Out o = OutMake();
    Idx_Write(ix, &o, Idx_Nodes | Idx_Attrs | Idx_Edges | Idx_Refs);
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    Idx_Release(ix);
    return text;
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
    b32 ok = Str8Match(refreshed, anew);
    if (!ok) {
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
    b32 ok = Str8Match(ta, tb);
    if (!ok) {
        first_difference(ta, tb, why, "written in one order and in the other");
    }
    Proj_Close(a);
    Proj_Close(b);
    ArenaRelease(arena);
    return ok;
}

int main(void) {
    Arena *arena = ArenaAlloc(MB(64));
    String8 tmp = Str8PathJoin(arena, OS_RealPath(arena, Str8Lit(".")), Str8Lit("dist/props-tmp"));
    OS_MakeDirs(tmp);
    g_tmp = OS_RealPath(arena, tmp);
    /* the cache and the saved state of these projects: here, not the user's */
    OS_SetEnv("XDG_CACHE_HOME", Str8PathJoin(arena, g_tmp, Str8Lit("cache")));
    OS_SetEnv("XDG_STATE_HOME", Str8PathJoin(arena, g_tmp, Str8Lit("state")));

    prop_run("layout: boxes sized, inside their parent, never overlapping, the same every time", 300, 40, layout_holds);
    prop_run("refresh: after changes, the same index as a fresh reading", 40, 12, refresh_holds);
    prop_run("order: files written in another order, the same index", 20, 12, order_holds);

    remove_tree(g_tmp);
    if (g_props_failed) {
        printf("props: %d failed\n", g_props_failed);
        return 1;
    }
    printf("props: all held\n");
    return 0;
}
