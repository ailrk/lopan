/*
 * Properties: what must hold whatever the input, checked on many random
 * inputs (tests/prop.h runs them; a failure says how to replay it).
 *
 *   just props        (just test runs it too)
 *
 * What reads a folder of code has properties of its own (lopan-code's tests/props.c); those of both together are in tests/ways.c.
 */
#include "../src/lopan.h"
#include "prop.h"
#include "made.h"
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

/* the next word, spaces and tabs before it skipped */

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

int main(void) {
    Arena *arena = ArenaAlloc(MB(64));
    made_begin(arena);
    prop_run("layout: boxes sized, inside their parent, never overlapping, the same every time", 300, 40, layout_holds);
    prop_run("round trip: an index written and read back is the same", 300, 30, round_trip_holds);
    prop_run("damaged: a broken index is read as one sound tree", 500, 30, damaged_holds);
    prop_run("settings: one key changed, every other line as it was", 500, 30, settings_holds);
    return made_end();
}
