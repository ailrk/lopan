/*
 * From the project to the index: nodes, and every mention matched to what it means.
 *
 * Part of lopan_project.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- the index ---- */

internal String8 dir_hash(Index *ix, u32 at) {
    Node *n = &ix->nodes[at];
    if (n->kind_id != Kind_Dir)
        return n->hash;
    HashCtx ctx;
    HashBegin(&ctx);
    for (u32 c = n->first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling) {
        String8 h = dir_hash(ix, c);
        Node *child = &ix->nodes[c];
        HashUpdate(&ctx, child->kind);
        HashUpdate(&ctx, Str8Lit(" "));
        HashUpdate(&ctx, h);
        HashUpdate(&ctx, Str8Lit(" "));
        HashUpdate(&ctx, child->name);
        HashUpdate(&ctx, Str8Lit("\n"));
    }
    n->hash = HashToHex(ix->arena, HashEnd(&ctx));
    return n->hash;
}

/* a definition by its name: atom is the name's number (atom()), what names are sorted and looked up by */
typedef struct {
    String8 name;
    u32 atom, file, node;
    b32 private, member;
} GName;
typedef struct {
    String8 key;
    u32 file;
} GPath;

internal int cmp_gname(void const *a, void const *b, void *ctx) {
    (void)ctx;
    GName const *x = a, *y = b;
    if (x->atom != y->atom)
        return x->atom < y->atom ? -1 : 1; /* by number, not by letter: no order is needed but sameness */
    if (x->file != y->file)
        return x->file < y->file ? -1 : 1;
    return (x->node > y->node) - (x->node < y->node);
}

internal int cmp_gpath(void const *a, void const *b, void *ctx) {
    (void)ctx;
    GPath const *x = a, *y = b;
    int c = Str8Cmp(x->key, y->key);
    if (c)
        return c;
    return (x->file > y->file) - (x->file < y->file);
}

internal u32 gpath_first(GPath *v, u32 count, String8 key) {
    u32 lo = 0, hi = count;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        if (Str8Cmp(v[mid].key, key) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

internal usize common_prefix(String8 a, String8 b) {
    usize n = 0;
    while (n < a.size && n < b.size && a.str[n] == b.str[n])
        n++;
    return n;
}

/* the file an import names, or NONE.
 *   ./x, ../x    from the importing file's directory
 *   anything     from that directory, else any file whose path ends with it
 * A target without an extension also matches x.<any> and x/index.<any>. */
/* the modules files say they are, sorted: set up before imports are resolved */
internal GPath *g_mods;
internal u32 g_mod_count;

internal void mods_build(Project *p, Arena *arena) {
    g_mod_count = 0;
    for (u32 i = 0; i < p->file_count; i++)
        g_mod_count += p->files[i].mod_count;
    g_mods = PushArrayNoZero(arena, GPath, g_mod_count + 1);
    u32 n = 0;
    for (u32 i = 0; i < p->file_count; i++)
        for (u32 k = 0; k < p->files[i].mod_count; k++) {
            g_mods[n].key = p->files[i].mods[k];
            g_mods[n++].file = i;
        }
    Sort(g_mods, n, sizeof(GPath), cmp_gpath, 0);
}

/* the one file of the importer's language that says it is this module; NONE
 * for none, or for several (a package of many files) */
internal u32 mod_file(Project *p, u32 file, String8 target) {
    u32 found = NONE;
    for (u32 i = gpath_first(g_mods, g_mod_count, target); i < g_mod_count && Str8Match(g_mods[i].key, target); i++) {
        u32 c = g_mods[i].file;
        if (c == file || !Str8Match(p->files[c].space, p->files[file].space) || c == found)
            continue;
        if (found != NONE)
            return NONE;
        found = c;
    }
    return found;
}

internal u32 resolve_path(Project *p, Arena *arena, GPath *by_base, u32 file, String8 target);

internal b32 is_python(String8 path) {
    String8 ext = ext_of(path);
    return Str8Match(ext, Str8Lit("py")) || Str8Match(ext, Str8Lit("pyi"));
}

/* How likely Python means the file whose path without its type is `stem` by an import of `target` without dots. That
 * is named from a folder Python looks in, not from inside a package: lib/sub/model.py is no `import model` where
 * lib/sub has an __init__.py (0). Among the others one from a folder the importer is in comes
 * before one from elsewhere */
internal usize python_likely(Project *p, Arena *arena, String8 importer, String8 stem, String8 target) {
    String8 from =
        Str8Prefix(stem, stem.size - Min(stem.size, target.size)); /* with its slash; empty: the project's own */
    if (!from.size)
        return (usize)1 << 21;
    if (file_find(p, Str8Cat2(arena, from, Str8Lit("__init__.py"))) != NONE)
        return 0;
    return Str8HasPrefix(importer, from) ? (usize)1 << 21 : 1;
}

/* Python's from ..core.util import f, its dots slashes by now (//core/util): the first is the importer's folder, each
 * further one the folder above. As a path: ../core/util */
internal String8 python_relative(Arena *arena, String8 path, String8 target) {
    if (!is_python(path) || !target.size || target.str[0] != '/')
        return target;
    String8 up = Str8Lit("./");
    target = Str8Skip(target, 1);
    for (; target.size && target.str[0] == '/'; target = Str8Skip(target, 1))
        up = Str8Match(up, Str8Lit("./")) ? Str8Lit("../") : Str8Cat2(arena, up, Str8Lit("../"));
    return Str8Cat2(arena, up, target);
}

/* An import, to the file it means: by its path, as most languages write it;
 * else the module a file says it is (defmodule App.U, package app.util),
 * or the module a name is imported from (import app.util.twice). */
internal u32 resolve_import(Project *p, Arena *arena, GPath *by_base, u32 file, String8 target) {
    u32 at = resolve_path(p, arena, by_base, file, target);
    if (at != NONE || !g_mod_count)
        return at;
    at = mod_file(p, file, target);
    if (at != NONE)
        return at;
    String8 up = Str8PathDir(target);
    return up.size ? mod_file(p, file, up) : NONE;
}

internal u32 resolve_path(Project *p, Arena *arena, GPath *by_base, u32 file, String8 target) {
    PFile *f = &p->files[file];
    target = python_relative(arena, f->path, target);
    b32 relative = Str8HasPrefix(target, Str8Lit("./")) || Str8HasPrefix(target, Str8Lit("../"));
    b32 has_ext = ext_of(target).size != 0;
    String8 near = Str8PathResolve(arena, Str8PathDir(f->path), target);
    if (near.size) {
        u32 at = file_find(p, near);
        if (at != NONE)
            return at;
    }
    String8 base = Str8PathBase(target);
    String8 key = has_ext ? no_ext(base) : base;
    u32 best = NONE;
    usize best_score = 0;
    for (u32 pass = 0; pass < 4; pass++) {
        /* pass 0: files named like the target; then: the file that speaks for a directory named like it */
        if (pass >= 1 && has_ext)
            break;
        /* a directory stands for the file in it that speaks for it */
        char const *speakers[] = { "", "index", "__init__", "mod" };
        String8 look = pass == 0 ? key : Str8C(speakers[pass]);
        for (u32 i = gpath_first(by_base, p->file_count, look); i < p->file_count && Str8Match(by_base[i].key, look);
             i++) {
            u32 c = by_base[i].file;
            if (c == file)
                continue;
            /* a file of another language is not what an import means (an
             * OCaml U is not an Agda U.agda); a file no frontend reads may be */
            if (f->space.size && p->files[c].space.size && !Str8Match(p->files[c].space, f->space))
                continue;
            String8 cand = p->files[c].path;
            String8 stem = has_ext ? cand : no_ext(cand);
            if (pass >= 1)
                stem = Str8PathDir(cand);
            /* beside the importer, as written: nothing is nearer */
            b32 beside = near.size && Str8Match(stem, near);
            b32 hit = beside;
            if (!hit && !relative) {
                hit = Str8Match(stem, target) ||
                      (stem.size > target.size && stem.str[stem.size - target.size - 1] == '/' &&
                       Str8Match(Str8Suffix(stem, target.size), target));
            }
            if (!hit)
                continue;
            usize likely = 1;
            if (!relative && is_python(f->path)) {
                likely = python_likely(p, arena, f->path, stem, target);
                if (!likely)
                    continue;
            }
            usize score = common_prefix(cand, f->path) + likely;
            if (beside)
                score += (usize)1 << 20;
            /* a module named without its file type is one of the importer's
             * own language before anything else (nat.ml, not nat.h) */
            if (!has_ext && Str8Match(p->files[c].space, f->space))
                score += (usize)1 << 24;
            if (score > best_score) {
                best = c;
                best_score = score;
            }
        }
        if (best != NONE)
            break;
    }
    /* TypeScript names the file it will become: ./x.js is ./x.ts (or .tsx)
     * when there is no x.js; likewise .mjs .mts, .cjs .cts, .jsx .tsx */
    if (best == NONE && has_ext) {
        String8 ext = ext_of(target);
        char const *alts[3] = { 0 };
        if (Str8Match(ext, Str8Lit("js"))) {
            alts[0] = "ts";
            alts[1] = "tsx";
            alts[2] = "d.ts";
        } else if (Str8Match(ext, Str8Lit("jsx"))) {
            alts[0] = "tsx";
        } else if (Str8Match(ext, Str8Lit("mjs"))) {
            alts[0] = "mts";
        } else if (Str8Match(ext, Str8Lit("cjs"))) {
            alts[0] = "cts";
        }
        for (u32 k = 0; k < 3 && alts[k]; k++) {
            u32 at =
                resolve_path(p, arena, by_base, file, Str8F(arena, "%.*s.%s", Str8Expand(no_ext(target)), alts[k]));
            if (at != NONE)
                return at;
        }
    }
    /* a module written Util may be the file util.* (OCaml) */
    if (best == NONE && base.size && base.str[0] >= 'A' && base.str[0] <= 'Z') {
        u8 *lower = (u8 *)ArenaPushAlignedNoZero(arena, target.size + 1, 1);
        MemCopy(lower, target.str, target.size);
        usize at = target.size - base.size;
        lower[at] = (u8)(lower[at] + 32);
        return resolve_path(p, arena, by_base, file, Str8(lower, target.size));
    }
    return best;
}

ProjImport *Proj_Imports(Project *p, Arena *arena, u32 *count) {
    if (p->remote) {
        *count = 0; /* not asked of a remote project yet (docs/remote.md) */
        return 0;
    }
    mods_build(p, arena);
    GPath *by_base = PushArrayNoZero(arena, GPath, p->file_count + 1);
    u32 total = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        by_base[i].key = no_ext(Str8PathBase(p->files[i].path));
        by_base[i].file = i;
        total += p->files[i].imp_count;
    }
    Sort(by_base, p->file_count, sizeof(GPath), cmp_gpath, 0);
    ProjImport *out = PushArrayNoZero(arena, ProjImport, total + 1);
    u32 n = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        for (u32 k = 0; k < f->imp_count; k++) {
            u32 to = resolve_import(p, arena, by_base, i, f->imps[k].target);
            if (to == NONE || to == i)
                continue;
            out[n].from = f->path;
            out[n].target = f->imps[k].target;
            out[n].to = p->files[to].path;
            out[n].line = f->imps[k].line;
            n++;
        }
    }
    *count = n;
    return out;
}

internal b32 top_of_file(PFile *f, u32 node) {
    u32 up = f->nodes[node].parent;
    if (up == NONE)
        return b_true;
    return f->nodes[up].parent == NONE && Str8Match(f->nodes[up].kind, Str8Lit("namespace"));
}

/* is the definition inside something called `name`? App.Util holds for
 * Util, and Util for App.Util */
internal b32 held_by(PFile *f, u32 node, String8 name) {
    u32 up = f->nodes[node].parent;
    if (up == NONE)
        return b_false;
    String8 holder = f->nodes[up].name;
    if (Str8Match(holder, name))
        return b_true;
    String8 a = holder.size > name.size ? holder : name, b = holder.size > name.size ? name : holder;
    if (!b.size || a.size == b.size)
        return b_false;
    u8 sep = a.str[a.size - b.size - 1];
    return (sep == '.' || sep == ':') && Str8Match(Str8Suffix(a, b.size), b);
}

/* the place a node of a file is on the map: itself, or at the grain of
 * files the file (nothing inside a file is shown then) */
internal String8 place_id(Project *p, PFile *f, u32 node) {
    return node == NONE || p->file_grain ? f->path : f->nodes[node].id;
}

/* an edge between two places, unless both are one (at the grain of files, inside a file) */
internal void add_edge(Index *ix, String8 type, String8 src, String8 dst, u32 count, String8 how) {
    if (Str8Match(src, dst)) {
        return;
    }
    Idx_AddEdge(ix, type, src, dst, count, how);
}

/* ---- the boxes: files, what is in them, and the directories ---- */

internal void add_file_nodes(Project *p, Index *ix, Arena *arena, PFile *f) {
    String8 path = f->path;
    String8 dir = Str8PathDir(path);
    String8 up = dir.size ? dir : Str8Lit(".");
    Idx_AddNode(ix, path, up, Str8Lit("file"), Str8PathBase(path), f->hash, f->lines ? 1 : 0, f->lines);

    Idx_AddAttr(ix, path, Str8Lit("bytes"), Str8U64(arena, f->size));
    if (f->lines) {
        Idx_AddAttr(ix, path, Str8Lit("cols"), Str8U64(arena, f->cols));
        if (f->wraps) {
            Idx_AddAttr(ix, path, Str8Lit("wraps"), Str8U64(arena, f->wraps));
        }
        if (f->wraps_full) {
            Idx_AddAttr(ix, path, Str8Lit("wraps_full"), Str8U64(arena, f->wraps_full));
        }
        if (f->head.size) {
            Idx_AddAttr(ix, path, Str8Lit("head"), f->head);
        }
    }

    /* at the grain of files, a file is one box */
    if (p->file_grain) {
        return;
    }
    for (u32 k = 0; k < f->node_count; k++) {
        PNode *n = &f->nodes[k];
        String8 parent = n->parent == NONE ? path : f->nodes[n->parent].id;
        String8 name = n->name.size ? n->name : (n->gap ? Str8(0, 0) : n->kind);
        Idx_AddNode(ix, n->id, parent, n->kind, name, n->hash, n->line0, n->line1);

        Idx_AddAttr(ix, n->id, Str8Lit("cols"), Str8U64(arena, n->cols));
        if (n->wraps) {
            Idx_AddAttr(ix, n->id, Str8Lit("wraps"), Str8U64(arena, n->wraps));
        }
        if (n->wraps_full) {
            Idx_AddAttr(ix, n->id, Str8Lit("wraps_full"), Str8U64(arena, n->wraps_full));
        }
        /* lines of the head; the line the body opens on, from the node's first; how much of it is the prototype */
        if (n->sig && p->iface_grain) {
            u32 body_line = n->sig_byte ? n->sig_line - n->line0 + 1 : 0;
            Idx_AddAttr(ix, n->id, Str8Lit("sig"), Str8F(arena, "%u %u %u", n->sig, body_line, n->sig_byte));
        }
        /* what is inside a definition is read top to bottom */
        if (n->parent != NONE) {
            Idx_AddAttr(ix, f->nodes[n->parent].id, Str8Lit("flow"), Str8Lit("seq"));
        }
        if (n->private) {
            Idx_AddAttr(ix, n->id, Str8Lit("scope"), Str8Lit("file"));
        }
        if (n->entry) {
            Idx_AddAttr(ix, n->id, Str8Lit("called"), Str8Lit("outside"));
        }
    }
}

/* every file, with what is in it, and every directory above them */
internal void add_files_and_dirs(Project *p, Index *ix, Arena *arena) {
    StrList dirs = { 0 };
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        add_file_nodes(p, ix, arena, f);
        for (usize k = 0; k < f->path.size; k++) {
            if (f->path.str[k] == '/') {
                list_push(arena, &dirs, Str8Prefix(f->path, k));
            }
        }
    }

    Sort(dirs.v, dirs.count, sizeof(String8), cmp_str, 0);
    for (u32 i = 0; i < dirs.count; i++) {
        String8 d = dirs.v[i];
        if (i && Str8Match(d, dirs.v[i - 1])) {
            continue;
        }
        String8 up = Str8PathDir(d);
        Idx_AddNode(ix, d, up.size ? up : Str8Lit("."), Str8Lit("dir"), Str8PathBase(d), Str8(0, 0), 0, 0);
    }
}

/* ---- matching names ----
 *
 * Every mention a frontend found is matched to the definition it means, by
 * name alone: first in its own file, then in the files it imports, then
 * among what is within its reach. */

/* a definition that such mentions could mean: how many, and where the first are */
enum {
    UNCLEAR_PLACES = 100
};
typedef struct UnclearAt UnclearAt;
struct UnclearAt {
    UnclearAt *next;
    u32 file, line, col;
};
typedef struct {
    u32 count;
    UnclearAt last; /* the last one counted */
    UnclearAt *first, **end;
} UnclearDef;

/* what matching needs of the whole project, worked out once */
typedef struct {
    Project *p;
    Index *ix;
    Arena *arena;

    GName *names; /* every name defined anywhere, sorted (by name, file, node) */
    u32 name_count;
    u32 *name_at;   /* where each name's run in `names` starts: name_at[a] .. name_at[a + 1] */
    u32 atoms;      /* how many names there are at all */
    GPath *by_base; /* every file by its base name without its extension, sorted */

    /* file i's imports are imp_list[imp_first[i] .. imp_first[i + 1]]: the file each means, or NONE */
    u32 *imp_first, *imp_list;
    u8 *imp_passed; /* ... and whether the file passes it on (exports it again) */

    /* file t is taken in as text (#include "part.c") by tby_list[tby_first[t] .. tby_first[t + 1]] */
    u32 *tby_first, *tby_list;

    /* Marks for the file being matched: == i + 1 when set for file i, so
     * nothing needs clearing between one file and the next. */
    u32 *unit_seen; /* in file i's unit of text */
    u32 *imp_seen;  /* file i sees its names: its unit, and its imports */
    u32 *reached;   /* reached from file i through imports */
    u32 *queue;

    /* mentions that could mean one of several definitions, and nothing says which (say_unclear) */
    UnclearDef *
        *unclear; /* by file, then by node (its own, or the file's at the grain of files); 0: none of the file's */
    Arena *unclear_arena;

    /* by definition (node_base[file] + node): its name is mentioned where it isn't known what is meant (note_unsure) */
    u32 *node_base;
    u8 *unsure;
} Matcher;

/* the file whose mentions are being matched */
typedef struct {
    u32 i;
    PFile *f;
    u32 seen_count; /* how many files it sees names of */
    b32 reach_done; /* `reached` is filled for it */
    struct SelfCalls {
        u32 count, line;
    } *selfs; /* by node: how often it calls itself, and where first */
} Matching;

/* the mention being matched, and the names it could mean: names[first .. end] */
typedef struct {
    PRef *r;
    String8 name, qual, type;
    u32 first, end;
    b32 typed;      /* Name.member, Name written like a type or a module */
    u32 candidates; /* how many definitions it could mean by name alone (2: two or more) */
} Mention;

/* what a mention was matched to */
typedef struct {
    u32 file, node;
    b32 guess;
    b32 told; /* none, but those that it could mean have been told of it (note_unclear) */
} Match;

/* the interface beside a file (u.mli for u.ml), which says what of it is public; 0 if none */
internal PFile *interface_beside(Project *p, Arena *arena, u32 i) {
    PFile *f = &p->files[i];
    ArenaTemp tmp = ArenaTempBegin(arena);
    u32 fi = file_find(p, Str8F(arena, "%.*si", Str8Expand(f->path)));
    ArenaTempEnd(tmp);
    if (fi == NONE || fi == i || !Str8Match(p->files[fi].space, f->space)) {
        return 0;
    }
    return &p->files[fi];
}

internal b32 names_it(PFile *face, String8 name) {
    for (u32 q = 0; q < face->name_count; q++) {
        if (Str8Match(face->names[q].name, name)) {
            return b_true;
        }
    }
    return b_false;
}

/* every name defined anywhere, and every file by its base name */
internal void gather_names(Matcher *m) {
    Project *p = m->p;
    Arena *arena = m->arena;

    u32 total = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        total += p->files[i].name_count;
    }
    m->names = PushArrayNoZero(arena, GName, total + 1);
    m->by_base = PushArrayNoZero(arena, GPath, p->file_count + 1);

    u32 nn = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        PFile *face = interface_beside(p, arena, i);
        for (u32 k = 0; k < f->name_count; k++) {
            PName *fn = &f->names[k];
            GName *g = &m->names[nn++];
            g->name = fn->name;
            g->atom = atom(p, fn->name);
            g->file = i;
            g->node = fn->node;
            g->member = fn->member;
            g->private = fn->private;
            /* not in the interface: private */
            b32 top = f->nodes[fn->node].parent == NONE;
            if (face && top && !names_it(face, fn->name)) {
                g->private = b_true;
            }
        }
        m->by_base[i].key = no_ext(Str8PathBase(f->path));
        m->by_base[i].file = i;
    }
    m->name_count = nn;
    Sort(m->names, nn, sizeof(GName), cmp_gname, 0);
    Sort(m->by_base, p->file_count, sizeof(GPath), cmp_gpath, 0);

    /* where each name's run starts (a mention is looked up in it hundreds of thousands of times) */
    m->atoms = p->names.count;
    m->name_at = PushArray(arena, u32, m->atoms + 2);
    for (u32 q = 0; q < nn; q++) {
        m->name_at[m->names[q].atom + 1]++;
    }
    for (u32 a = 0; a <= m->atoms; a++) {
        m->name_at[a + 1] += m->name_at[a];
    }
}

/* what every file imports, first: a name is looked for along these */
internal void resolve_imports(Matcher *m) {
    Project *p = m->p;
    Arena *arena = m->arena;

    u32 total = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        total += p->files[i].imp_count;
    }
    m->imp_first = PushArrayNoZero(arena, u32, p->file_count + 1);
    m->imp_list = PushArrayNoZero(arena, u32, total + 1);
    m->imp_passed = PushArray(arena, u8, total + 1);

    u32 n = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        m->imp_first[i] = n;
        for (u32 k = 0; k < f->imp_count; k++) {
            ArenaTemp t = ArenaTempBegin(arena);
            u32 to = resolve_import(p, arena, m->by_base, i, f->imps[k].target);
            ArenaTempEnd(t);
            m->imp_passed[n] = f->imps[k].passed ? 1 : 0;
            m->imp_list[n++] = to == i ? NONE : to;
        }
    }
    m->imp_first[p->file_count] = n;
}

/* the file the k-th import of file i means, or NONE */
internal u32 import_of(Matcher *m, u32 i, u32 k) {
    return m->imp_list[m->imp_first[i] + k];
}

/* is the k-th import of file i text it takes in as its own (#include "part.c") */
internal b32 takes_in(Matcher *m, u32 i, u32 k) {
    return import_of(m, i, k) != NONE && m->p->files[i].imps[k].text;
}

/* for each file, the files that take its text in */
internal void find_includers(Matcher *m) {
    Project *p = m->p;
    u32 files = p->file_count, n = 0;
    u32 *included = PushArrayNoZero(m->arena, u32, m->imp_first[files] + 1);
    u32 *by = PushArrayNoZero(m->arena, u32, m->imp_first[files] + 1);
    for (u32 i = 0; i < files; i++) {
        for (u32 k = 0; k < p->files[i].imp_count; k++) {
            if (takes_in(m, i, k)) {
                included[n] = import_of(m, i, k);
                by[n++] = i;
            }
        }
    }
    Buckets b = Bucket(m->arena, included, by, n, files);
    m->tby_first = b.first;
    m->tby_list = b.list;
}

/* ---- one file's view of the project ---- */

typedef struct {
    u32 *v;
    u32 count;
} FileList;

/* x into file i's unit, once */
internal void unit_add(Matcher *m, u32 i, FileList *unit, u32 x) {
    if (x == NONE || m->unit_seen[x] == i + 1) {
        return;
    }
    m->unit_seen[x] = i + 1;
    unit->v[unit->count++] = x;
}

/* and what those of it from `next` on include as text, all the way down */
internal void unit_down(Matcher *m, u32 i, FileList *unit, u32 next) {
    for (; next < unit->count; next++) {
        PFile *f = &m->p->files[unit->v[next]];
        for (u32 k = 0; k < f->imp_count; k++) {
            if (f->imps[k].text) {
                unit_add(m, i, unit, import_of(m, unit->v[next], k));
            }
        }
    }
}

/* One unit of text: text included into a file is part of it, both ways.
 *  - down: what the file includes as text, and what that includes (a
 *    static helper in a header is the includer's own);
 *  - up: a file included by exactly one other is a part of it (a unity
 *    build: view_focus.c inside view.c), and sees what that one defines and
 *    includes. A header included by many is part of none of them: walking
 *    up from it would take in the whole project. */
internal FileList unit_of(Matcher *m, u32 i) {
    Project *p = m->p;
    FileList unit = { PushArrayNoZero(m->arena, u32, p->file_count + 1), 0 };
    m->unit_seen[i] = i + 1;

    /* down */
    for (u32 k = 0; k < p->files[i].imp_count; k++) {
        if (p->files[i].imps[k].text) {
            unit_add(m, i, &unit, import_of(m, i, k));
        }
    }
    unit_down(m, i, &unit, 0);

    /* up, while one file alone takes this one in */
    u32 at = i;
    for (u32 steps = 0; steps < 16; steps++) {
        b32 one_includer = m->tby_first[at + 1] - m->tby_first[at] == 1;
        if (!one_includer) {
            break;
        }
        u32 whole = m->tby_list[m->tby_first[at]];
        if (m->unit_seen[whole] == i + 1 && whole != at) {
            break; /* round again */
        }
        u32 had = unit.count;
        unit_add(m, i, &unit, whole);
        /* the other parts and headers of the whole, and what those include */
        for (u32 k = 0; k < p->files[whole].imp_count; k++) {
            unit_add(m, i, &unit, import_of(m, whole, k));
        }
        unit_down(m, i, &unit, had);
        at = whole;
    }
    return unit;
}

/* the smallest node of f whose lines hold `line` (NONE: the file itself) */
internal u32 node_at_line(PFile *f, u32 line) {
    u32 best = NONE;
    for (u32 q = 0; q < f->node_count; q++) {
        PNode *n = &f->nodes[q];
        if (n->line0 > line || line > n->line1) {
            continue;
        }
        b32 smaller = best == NONE || n->line1 - n->line0 <= f->nodes[best].line1 - f->nodes[best].line0;
        if (smaller) {
            best = q;
        }
    }
    return best;
}

/* What file i can see names of, marked for a quick look: its unit, and
 * what it imports (except what it imports under a name only, whose names
 * are not seen bare). Each import is also an edge, from the node it is
 * written in to the file. */
internal void see_unit_and_imports(Matcher *m, Matching *mt, FileList unit) {
    Project *p = m->p;
    PFile *f = mt->f;
    u32 i = mt->i;

    for (u32 k = 0; k < unit.count; k++) {
        m->imp_seen[unit.v[k]] = i + 1;
        mt->seen_count++;
    }
    for (u32 k = 0; k < f->imp_count; k++) {
        u32 to = import_of(m, i, k);
        if (to == NONE) {
            continue;
        }
        if (!f->imps[k].qualified) {
            m->imp_seen[to] = i + 1;
            mt->seen_count++;
        }
        u32 written_in = node_at_line(f, f->imps[k].line);
        add_edge(m->ix, Str8Lit("import"), place_id(p, f, written_in), p->files[to].path, 1, Str8Lit("path"));
    }
}

/* Where each definition's own name is written: a mention of itself, of
 * type `def`, which is not an edge but is what a rename needs. */
internal void add_def_sites(Project *p, Index *ix, PFile *f) {
    for (u32 k = 0; k < f->site_count; k++) {
        PSite *st = &f->sites[k];
        String8 id = place_id(p, f, st->node);
        Idx_AddRef(ix, Str8Lit("def"), id, st->line, st->col, st->name, id, b_false);
    }
}

/* the files reached from file i through imports: its own (not those under a
 * name only), and of those only what they pass on */
internal void find_reach(Matcher *m, Matching *mt) {
    u32 i = mt->i;
    u32 head = 0, tail = 0;
    m->reached[i] = i + 1;
    m->queue[tail++] = i;
    while (head < tail) {
        u32 at = m->queue[head++];
        for (u32 e = m->imp_first[at]; e < m->imp_first[at + 1]; e++) {
            u32 to = m->imp_list[e];
            if (to == NONE || m->reached[to] == i + 1) {
                continue;
            }
            b32 follows = at == i ? !mt->f->imps[e - m->imp_first[i]].qualified : m->imp_passed[e];
            if (!follows) {
                continue;
            }
            m->reached[to] = i + 1;
            m->queue[tail++] = to;
        }
    }
    mt->reach_done = b_true;
}

/* ---- what a name can mean ---- */

/* q is in the same language as the file: a Haskell `render` is not what a JavaScript `render` mentions */
internal b32 same_space(Matcher *m, Matching *mt, u32 q) {
    return Str8Match(m->p->files[m->names[q].file].space, mt->f->space);
}

internal PNode *name_node(Matcher *m, u32 q) {
    return &m->p->files[m->names[q].file].nodes[m->names[q].node];
}

/* a definition not inside another */
internal b32 outermost(Matcher *m, u32 q) {
    return name_node(m, q)->parent == NONE;
}

/* at the top of its file, or directly inside a namespace that is (defmodule
 * App.U do ... end): what importing the file gives */
internal b32 topmost(Matcher *m, u32 q) {
    return top_of_file(&m->p->files[m->names[q].file], m->names[q].node);
}

/* Name.member, with Name written like a type or a module: only a member of
 * something called Name can be meant (Math.max is then nobody's here) */
internal b32 held(Matcher *m, Mention *mn, u32 q) {
    return !mn->typed || held_by(&m->p->files[m->names[q].file], m->names[q].node, mn->qual);
}

/* from another file: what is outermost in it, or a member when the name is written after a dot */
internal b32 seen_from_outside(Matcher *m, Mention *mn, u32 q) {
    return mn->r->member ? m->names[q].member : outermost(m, q);
}

/* How many definitions the mention could mean by name alone (counting to
 * two): the public ones outermost in a file of its language, or members for
 * x.name. A match picked out of several is a guess. */
internal u32 count_candidates(Matcher *m, Matching *mt, Mention *mn) {
    u32 count = 0;
    u32 last_file = NONE, last_node = NONE;
    for (u32 q = mn->first; q < mn->end && count < 2; q++) {
        GName *g = &m->names[q];
        b32 hidden = g->private && g->file != mt->i;
        if (!same_space(m, mt, q) || hidden || !seen_from_outside(m, mn, q)) {
            continue;
        }
        b32 same_as_last = g->file == last_file && g->node == last_node;
        if (same_as_last) {
            continue;
        }
        last_file = g->file;
        last_node = g->node;
        count++;
    }
    return count;
}

/* X.name where X is what this file calls an import: the name is looked for
 * at the top of that file, and nowhere else. False if X is no import. */
internal b32 match_through_import(Matcher *m, Matching *mt, Mention *mn) {
    Project *p = m->p;
    PFile *f = mt->f;
    b32 is_import = b_false;
    u32 target = NONE, found = NONE;
    for (u32 k = 0; k < f->imp_count && found == NONE; k++) {
        if (!Str8Match(f->imps[k].alias, mn->qual)) {
            continue;
        }
        is_import = b_true;
        u32 to = import_of(m, mt->i, k);
        if (to == NONE) {
            continue;
        }
        target = to;
        for (u32 q = mn->first; q < mn->end && found == NONE; q++) {
            GName *g = &m->names[q];
            if (g->file == to && !g->private && top_of_file(&p->files[to], g->node)) {
                found = q;
            }
        }
    }
    if (is_import && found != NONE) {
        String8 src = place_id(p, f, mn->r->node);
        String8 dst = place_id(p, &p->files[target], m->names[found].node);
        add_edge(m->ix, mn->type, src, dst, 1, Str8Lit("name"));
        Idx_AddRef(m->ix, mn->type, src, mn->r->line, mn->r->col, mn->name, dst, b_false);
    }
    return is_import;
}

typedef enum {
    Found_None,
    Found_It,
    Found_Self, /* the definition the mention is in: says nothing */
} Found;

/* 1. this file: the nearest scope around the mention that defines the name */
internal Found in_this_file(Matcher *m, Matching *mt, Mention *mn, Match *out) {
    PFile *f = mt->f;
    PRef *r = mn->r;

    /* the names of this file: names[a .. b] */
    u32 a = mn->first;
    while (a < mn->end && m->names[a].file < mt->i) {
        a++;
    }
    u32 b = a;
    while (b < mn->end && m->names[b].file == mt->i) {
        b++;
    }
    if (a == b) {
        return Found_None;
    }

    /* outwards from the mention's own scope */
    u32 scope = r->node == NONE ? NONE : f->nodes[r->node].parent;
    u32 found = NONE;
    for (;;) {
        for (u32 q = a; q < b && found == NONE; q++) {
            /* x.name is a member of something: only what the frontend says is one */
            if (r->member && !m->names[q].member) {
                continue;
            }
            if (held(m, mn, q) && f->nodes[m->names[q].node].parent == scope) {
                found = m->names[q].node;
            }
        }
        if (found != NONE || scope == NONE) {
            break;
        }
        scope = f->nodes[scope].parent;
    }

    /* x.name can be a member of anything in the file; a plain name cannot
     * see a definition nested inside something else */
    for (u32 q = a; q < b && found == NONE && r->member; q++) {
        if (m->names[q].member && held(m, mn, q)) {
            found = m->names[q].node;
            out->guess = mn->candidates > 1;
        }
    }
    if (found == NONE) {
        return Found_None;
    }

    for (u32 up = r->node; up != NONE; up = f->nodes[up].parent) {
        if (up == found) {
            out->node = found;
            return Found_Self;
        }
    }
    out->file = mt->i;
    out->node = found;
    return Found_It;
}

/* 2. the files this one imports: the one definition of the name they have */
internal b32 in_imports(Matcher *m, Matching *mt, Mention *mn, Match *out) {
    u32 i = mt->i;
    u32 hits = 0;
    for (u32 q = mn->first; q < mn->end; q++) {
        GName *g = &m->names[q];
        if (!same_space(m, mt, q)) {
            continue;
        }
        /* private to its file: seen only by text that is part of that file (#include) */
        if (g->private && m->unit_seen[g->file] != i + 1) {
            continue;
        }
        b32 importable = mn->r->member ? g->member : topmost(m, q);
        if (!importable || !held(m, mn, q) || m->imp_seen[g->file] != i + 1) {
            continue;
        }
        if (!hits) {
            out->file = g->file;
            out->node = g->node;
        }
        hits++;
    }
    if (hits != 1) {
        out->file = NONE;
        return b_false;
    }
    /* x.name: which x's, an import does not say */
    out->guess = mn->r->member && mn->candidates > 1;
    return b_true;
}

/* how many directories two directories share, from the top (+1, so 0 is
 * "none yet"); one more when one is inside the other, two more when they are one */
internal u32 shared_depth(String8 dir, String8 other) {
    u32 depth = 1;
    usize k = 0;
    while (k < dir.size && k < other.size && dir.str[k] == other.str[k]) {
        if (dir.str[k] == '/') {
            depth++;
        }
        k++;
    }
    b32 same = k == dir.size && k == other.size;
    if (same) {
        depth += dir.size ? 2 : 1;
        return depth;
    }
    b32 nested = (k == dir.size && other.str[k] == '/') || (k == other.size && dir.str[k] == '/');
    if (nested) {
        depth++;
    }
    return depth;
}

/* one mention that could mean q or another definition of the name */
internal void note_unclear(Matcher *m, Matching *mt, Mention *mn, u32 q) {
    if (Str8Match(mn->type, Str8Lit("declare")))
        return; /* (that it is declared is no use of it) */
    PFile *f = &m->p->files[m->names[q].file];
    UnclearDef **of = &m->unclear[m->names[q].file];
    if (!*of)
        *of = PushArray(m->unclear_arena, UnclearDef, f->node_count + 1);
    UnclearDef *d = *of + (m->p->file_grain ? 0 : m->names[q].node);
    UnclearAt at = { 0, mt->i, mn->r->line, mn->r->col };
    b32 again = d->count && d->last.file == at.file && d->last.line == at.line && d->last.col == at.col;
    if (again)
        return; /* (it has the name twice, or its file has two of the name) */
    d->last = at;
    if (!d->count++)
        d->end = &d->first;
    if (d->count > UNCLEAR_PLACES)
        return;
    UnclearAt *kept = PushStruct(m->unclear_arena, UnclearAt);
    *kept = at;
    *d->end = kept;
    d->end = &kept->next;
}

/* `unclear` of each such definition: how many mentions, its language, and a line for each file they are in, with LINE:COL
 * of each (docs/format.md). No edge: which definition is meant isn't known, and a line on the map would say it is */
internal void say_unclear(Matcher *m) {
    Project *p = m->p;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        for (u32 k = 0; m->unclear[i] && k < Max(f->node_count, 1u); k++) {
            UnclearDef *d = &m->unclear[i][k];
            if (!d->count)
                continue;
            Out o = OutMake();
            OutF(&o, "%u %.*s", d->count, Str8Expand(f->space));
            u32 file = NONE;
            for (UnclearAt *a = d->first; a; a = a->next) {
                if (a->file != file)
                    OutF(&o, "\n%.*s\t", Str8Expand(p->files[a->file].path));
                OutF(&o, "%s%u:%u", a->file == file ? " " : "", a->line, a->col);
                file = a->file;
            }
            Idx_AddAttr(m->ix, place_id(p, f, k), Str8Lit("unclear"), OutString(&o));
            ArenaRelease(o.arena);
        }
    }
}

/* could the mention mean q, in another file? One within this file's reach (3, 4) */
internal b32 can_mean(Matcher *m, Matching *mt, Mention *mn, u32 q, String8 dir) {
    GName *g = &m->names[q];
    u32 reach = mt->f->reach;
    if (g->private || g->file == mt->i || !same_space(m, mt, q)) {
        return b_false;
    }
    b32 reachable = reach == Reach_Project || m->reached[g->file] == mt->i + 1 ||
                    (reach == Reach_Directory && Str8Match(Str8PathDir(m->p->files[g->file].path), dir));
    return reachable && seen_from_outside(m, mn, q) && held(m, mn, q);
}

/* 3. the only public one within reach, 4. or in this directory. Within
 * reach: what this file imports, and what those pass on. For a language
 * marked reach=project: any file. Of several, the nearest: the one sharing
 * the deepest directory with this file (its own project, in a folder of
 * many; its own package, in a project). Two as near, and all of them are
 * told of it instead (say_unclear). */
internal b32 within_reach(Matcher *m, Matching *mt, Mention *mn, Match *out) {
    Project *p = m->p;
    PFile *f = mt->f;
    if (f->reach != Reach_Project && !mt->reach_done) {
        find_reach(m, mt);
    }

    String8 dir = Str8PathDir(f->path);
    u32 best = NONE, best_depth = 0, ties = 0;
    for (u32 q = mn->first; q < mn->end; q++) {
        GName *g = &m->names[q];
        if (!can_mean(m, mt, mn, q, dir)) {
            continue;
        }
        u32 depth = shared_depth(dir, Str8PathDir(p->files[g->file].path));
        b32 same_as_best = best != NONE && g->file == m->names[best].file && g->node == m->names[best].node;
        if (same_as_best) {
            continue;
        }
        if (depth > best_depth) {
            best = q;
            best_depth = depth;
            ties = 0;
        } else if (depth == best_depth) {
            ties++;
        }
    }
    if (best == NONE) {
        return b_false;
    }
    if (ties) {
        for (u32 q = mn->first; q < mn->end; q++) {
            if (can_mean(m, mt, mn, q, dir)) {
                note_unclear(m, mt, mn, q);
            }
        }
        out->told = b_true;
        return b_false;
    }
    out->file = m->names[best].file;
    out->node = m->names[best].node;
    /* reached through imports, it is what the file sees; picked by nearness
     * out of the project or its directory, it is a guess */
    out->guess = mn->candidates > 1 && (f->reach != Reach_Imports || mn->r->member);
    return b_true;
}

/* A mention that led nowhere, or to one of several by a guess: every definition of the name that this file could see may be the one
 * meant. (No list of them, as in note_unclear: `x.close()` may be any of hundreds, or a library's) */
internal void note_unsure(Matcher *m, Matching *mt, PRef *r) {
    if (Str8Match(atom_str(m->p, r->type), Str8Lit("declare")))
        return;
    for (u32 q = m->name_at[r->name]; q < m->name_at[r->name + 1]; q++) {
        GName *g = &m->names[q];
        b32 hidden = g->private && !g->member && g->file != mt->i && m->unit_seen[g->file] != mt->i + 1;
        if (hidden || !same_space(m, mt, q)) {
            continue;
        }
        b32 within = b_false; /* (what only calls itself isn't used by that) */
        for (u32 up = r->node; g->file == mt->i && up != NONE && !within; up = mt->f->nodes[up].parent) {
            within = up == g->node;
        }
        if (!within) {
            m->unsure[m->node_base[g->file] + g->node] = 1;
        }
    }
}

internal void say_unsure(Matcher *m) {
    Project *p = m->p;
    for (u32 i = 0; i < p->file_count && !p->file_grain; i++) {
        for (u32 k = 0; k < p->files[i].node_count; k++) {
            if (m->unsure[m->node_base[i] + k]) {
                Idx_AddAttr(m->ix, p->files[i].nodes[k].id, Str8Lit("named"), Str8Lit("unsure"));
            }
        }
    }
}

/* one mention: matched, and if it means something, an edge and a mention in the index. False: it isn't sure that it means that, and
 * nothing else */
internal b32 match_mention(Matcher *m, Matching *mt, PRef *r) {
    Project *p = m->p;
    if (r->name >= m->atoms) {
        return b_true; /* no name is defined so */
    }
    Mention mn = { .r = r };
    mn.name = atom_str(p, r->name);
    mn.qual = atom_str(p, r->qual);
    mn.type = atom_str(p, r->type);
    mn.first = m->name_at[r->name];
    mn.end = m->name_at[r->name + 1];
    if (mn.first == mn.end) {
        return b_true;
    }

    if (mn.qual.size) {
        if (match_through_import(m, mt, &mn)) {
            return b_true;
        }
        if (!r->member) {
            return b_false; /* after a name we know nothing of */
        }
    }
    mn.typed = r->member && mn.qual.size && mn.qual.str[0] >= 'A' && mn.qual.str[0] <= 'Z';
    mn.candidates = count_candidates(m, mt, &mn);

    Match match = { NONE, NONE, b_false, b_false };
    Found here = in_this_file(m, mt, &mn, &match);
    if (here == Found_Self) {
        struct SelfCalls *s = &mt->selfs[match.node];
        if (Str8Match(mn.type, Str8Lit("call"))) {
            s->line = s->count++ ? Min(s->line, r->line) : r->line;
        }
        return !r->member || mn.candidates < 2;
    }
    b32 found = here == Found_It;
    if (!found && mt->seen_count) {
        found = in_imports(m, mt, &mn, &match);
    }
    if (!found) {
        found = within_reach(m, mt, &mn, &match);
    }
    if (!found) {
        return match.told;
    }

    String8 src = place_id(p, mt->f, r->node);
    String8 dst = place_id(p, &p->files[match.file], match.node);
    add_edge(m->ix, mn.type, src, dst, 1, Str8Lit("name"));
    Idx_AddRef(m->ix, mn.type, src, r->line, r->col, mn.name, dst, match.guess);
    return !match.guess;
}

/* What calls itself: no mention and no edge, as it says nothing of how things hang together; but whoever changes a function's
 * arguments wants to know. The line is counted from its first, so that it stays when the definition moves */
internal void say_selfs(Matcher *m, Matching *mt) {
    PFile *f = mt->f;
    for (u32 k = 0; k < f->node_count; k++) {
        struct SelfCalls *s = &mt->selfs[k];
        if (!s->count || !Str8Match(place_id(m->p, f, k), f->nodes[k].id)) /* (at the grain of files it has no node) */
            continue;
        u8 text[32];
        i32 size = snprintf((char *)text, sizeof(text), "%u %u", s->line - f->nodes[k].line0, s->count);
        Idx_AddAttr(m->ix, f->nodes[k].id, Str8Lit("itself"), Str8(text, (usize)size));
    }
}

internal void match_file(Matcher *m, u32 i) {
    Project *p = m->p;
    Matching mt = { .i = i, .f = &p->files[i] };
    ArenaTemp scratch = ArenaTempBegin(m->arena);

    FileList unit = unit_of(m, i);
    see_unit_and_imports(m, &mt, unit);
    add_def_sites(p, m->ix, mt.f);
    if (mt.f->node_count || m->name_count) {
        mt.selfs = PushArray(m->arena, struct SelfCalls, mt.f->node_count + 1);
        for (u32 k = 0; k < mt.f->ref_count; k++) {
            if (!match_mention(m, &mt, &mt.f->refs[k])) {
                note_unsure(m, &mt, &mt.f->refs[k]);
            }
        }
        say_selfs(m, &mt);
    }
    ArenaTempEnd(scratch);
}

/* ---- the rest ---- */

/* a node of f with no other node of f inside it */
internal b32 is_leaf(PFile *f, u32 k) {
    for (u32 q = 0; q < f->node_count; q++) {
        if (f->nodes[q].parent == k) {
            return b_false;
        }
    }
    return b_true;
}

/* what is not committed: on the smallest nodes over the changed lines, else on the file */
internal void mark_uncommitted(Project *p, Index *ix) {
    for (u32 i = 0; i < p->hunk_count; i++) {
        Hunk *h = &p->hunks[i];
        u32 at = file_find(p, h->path);
        if (at == NONE) {
            continue;
        }
        PFile *f = &p->files[at];
        String8 how = h->line0 ? Str8Lit("lines") : Str8Lit("new");
        b32 marked = b_false;
        if (h->line0) {
            for (u32 k = 0; k < f->node_count; k++) {
                PNode *n = &f->nodes[k];
                b32 over = n->line1 >= h->line0 && n->line0 <= h->line1;
                if (over && is_leaf(f, k)) {
                    Idx_AddAttr(ix, n->id, Str8Lit("changed"), how);
                    marked = b_true;
                }
            }
        }
        if (!marked) {
            Idx_AddAttr(ix, f->path, Str8Lit("changed"), how);
        }
    }
}

/* files changed in the same commits */
internal void add_cochanges(Project *p, Index *ix) {
    for (u32 i = 0; i < p->pair_count; i++) {
        CoPair *cp = &p->pairs[i];
        if (file_find(p, cp->a) == NONE || file_find(p, cp->b) == NONE) {
            continue;
        }
        Idx_AddEdge(ix, Str8Lit("cochange"), cp->a, cp->b, cp->count, Str8Lit("git"));
    }
}

internal f64 peak_mb(Arena *a) {
    return a ? (f64)a->peak / (1 << 20) : 0.0;
}

/* LOPAN_MEM=1: where the memory went, for chasing big projects */
internal void report_memory(Project *p, Index *ix, Arena *matching) {
    u64 text = 0, refs = 0, defs = 0, nodes = 0, names = 0, paint_raw = 0, sites = 0, paints = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        text += f->size;
        refs += f->ref_count;
        defs += f->def_count;
        nodes += f->node_count;
        names += f->name_count;
        paint_raw += f->paint_packed.size;
        sites += f->site_count;
        paints += f->paint_count;
    }
    f64 mb = 1048576.0;
    fprintf(stderr, "mem: %u files, text %.0f MB; %llu defs, %llu nodes, %llu names, %llu mentions\n", p->file_count,
            text / mb, (unsigned long long)defs, (unsigned long long)nodes, (unsigned long long)names,
            (unsigned long long)refs);
    fprintf(stderr,
            "mem: project %.0f MB, files %.0f MB, kept %.0f MB, matching %.0f MB, names kept once %.0f MB (%u)\n",
            peak_mb(p->arena), peak_mb(p->file_arena), peak_mb(p->kept_arena), peak_mb(matching),
            Intern_Bytes(&p->names) / mb, p->names.count);
    fprintf(stderr,
            "mem: in it: mentions %.0f MB (%u B each), defs %.0f MB, nodes %.0f MB, names %.0f MB, sites %.0f MB, "
            "colours kept packed %.0f MB, colours read %.0f MB\n",
            refs * sizeof(PRef) / mb, (unsigned)sizeof(PRef), defs * sizeof(FDef) / mb, nodes * sizeof(PNode) / mb,
            names * sizeof(PName) / mb, sites * sizeof(PSite) / mb, paint_raw / mb, paints * sizeof(Paint) / mb);
    fprintf(stderr, "mem: index strings kept once %.0f MB (%u)\n", Intern_Bytes(&ix->strings) / mb, ix->strings.count);
    fprintf(stderr, "mem: index strings %.0f MB, nodes %.0f MB, edges %.0f MB (%u), attrs %.0f MB, refs %.0f MB (%u)\n",
            peak_mb(ix->arena), peak_mb(ix->node_arena), peak_mb(ix->edge_arena), ix->edge_count,
            peak_mb(ix->attr_arena), peak_mb(ix->ref_arena), ix->ref_count);
}

void Proj_Index(Project *p, Index *ix) {
    if (p->remote) {
        remote_index(p, ix);
        return;
    }
    Arena *arena = ArenaAlloc(GB(8));
    mods_build(p, arena);

    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), p->name, Str8(0, 0), 0, 0);
    /* drawn as interfaces: a function as its head alone (the layout and the window read it) */
    if (p->iface_grain) {
        Idx_AddAttr(ix, Str8Lit("."), Str8Lit("view"), Str8Lit("interface"));
    }
    add_files_and_dirs(p, ix, arena);
    time_note("matching: nodes");

    Matcher m = { .p = p, .ix = ix, .arena = arena };
    gather_names(&m);
    time_note("matching: names sorted");
    resolve_imports(&m);
    find_includers(&m);
    m.unit_seen = PushArray(arena, u32, p->file_count + 1);
    m.imp_seen = PushArray(arena, u32, p->file_count + 1);
    m.reached = PushArray(arena, u32, p->file_count + 1);
    m.queue = PushArrayNoZero(arena, u32, p->file_count + 1);
    m.unclear = PushArray(arena, UnclearDef *, p->file_count + 1);
    m.unclear_arena = ArenaAlloc(GB(8)); /* (the other one is emptied after each file) */
    m.node_base = PushArrayNoZero(arena, u32, p->file_count + 1);
    u32 nodes = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        m.node_base[i] = nodes;
        nodes += p->files[i].node_count;
    }
    m.unsure = PushArray(arena, u8, nodes + 1);
    time_note("matching: imports");
    for (u32 i = 0; i < p->file_count; i++) {
        match_file(&m, i);
    }
    say_unclear(&m);
    say_unsure(&m);
    ArenaRelease(m.unclear_arena);

    mark_uncommitted(p, ix);
    add_cochanges(p, ix);
    time_note("matching");

    Idx_Link(ix);
    time_note("linking");
    dir_hash(ix, ix->root);
    /* labels were matched against hashes before the directories had theirs */
    Idx_LinkLabels(ix);
    time_note("hashes, labels");

    if (OS_Env("LOPAN_MEM").size) {
        report_memory(p, ix, arena);
    }
    ArenaRelease(arena);
}

String8 Proj_DataPath(Project *p, Arena *arena, char const *name) {
    String8 local = Str8PathJoin(arena, p->root, Str8Lit(".lopan"));
    if (OS_StatPath(local).kind == OS_Kind_Dir)
        return Str8PathJoin(arena, local, Str8C(name));
    String8 state = OS_UserDir(arena, OS_Dir_State);
    if (!state.size)
        return Str8(0, 0);
    /* one directory per project path, with the grain: a finer map is another map */
    String8 key = HashToHex(arena, HashBytes(Str8Cat3(arena, p->root, Str8Lit("\n"), p->grain)));
    return Str8F(arena, "%.*s/lopan/%.*s-%.*s/%s", Str8Expand(state), Str8Expand(p->name), 12, (char *)key.str, name);
}

/* What can be made again (what the frontends said, what the layers found)
 * goes to the user's cache, never into the project: deleting it costs
 * time and nothing else. */
String8 Proj_CachePath(Project *p, Arena *arena, char const *name) {
    String8 cache = OS_UserDir(arena, OS_Dir_Cache);
    if (!cache.size)
        return Str8(0, 0);
    String8 key = HashToHex(arena, HashBytes(Str8Cat3(arena, p->root, Str8Lit("\n"), p->grain)));
    return Str8F(arena, "%.*s/lopan/%.*s-%.*s/%s", Str8Expand(cache), Str8Expand(p->name), 12, (char *)key.str, name);
}

/* The index is linked already (as Proj_Index leaves it): linked again
 * only if something was read into it. Without `layout` the boxes saved
 * are not read: a refresh, where the layout on screen is newer. */
void Proj_LoadSaved(Project *p, Index *ix, b32 layout) {
    Arena *arena = ArenaAlloc(GB(4));
    char const *names[] = { "layout", "labels", "groups" };
    b32 read = b_false;
    for (u32 i = layout ? 0 : 1; i < ArrayCount(names); i++) {
        String8 path = Proj_DataPath(p, arena, names[i]);
        if (!path.size || OS_StatPath(path).kind != OS_Kind_File)
            continue;
        String8 text = OS_FileRead(arena, path);
        if (Str8HasPrefix(text, Str8Lit("lopan\t1\n"))) {
            Idx_Parse(ix, text, path);
            read = b_true;
            /* what is kept between runs: a broken line costs that line, not the project */
            if (Idx_Error(ix).size) {
                if (!p->quiet)
                    OS_EPrintF("warning: %.*s (the rest was read)\n", Str8Expand(Idx_Error(ix)));
                Idx_ClearError(ix);
            }
        }
    }
    ArenaRelease(arena);
    if (read)
        Idx_Link(ix);
}

/* May the layout of this index take the place of the one kept? Not when a
 * source's newest index did not come (the one held may be of another grain),
 * and not when there is nothing on the map, the root alone: what was kept
 * then waits for the map to come again. */
internal b32 layout_worth_keeping(Project *p, Index *ix) {
    return Proj_IndexCame(p) && ix->node_count > 1;
}

void Proj_Save(Project *p, Index *ix, u32 what) {
    if (!layout_worth_keeping(p, ix))
        what &= ~(u32)Idx_Boxes;
    Arena *arena = ArenaAlloc(MB(64));
    for (u32 pass = 0; pass < 2; pass++) {
        u32 one = pass ? Idx_Labels : Idx_Boxes;
        if (!(what & one))
            continue;
        String8 path = Proj_DataPath(p, arena, pass ? "labels" : "layout");
        if (!path.size)
            continue;
        Out o = OutMake();
        Idx_Write(ix, &o, one);
        OS_MakeDirs(Str8PathDir(path));
        OS_FileWrite(path, OutString(&o));
        ArenaRelease(o.arena);
    }
    ArenaRelease(arena);
}

void Proj_SaveGroups(Project *p, String8 groups) {
    Arena *arena = ArenaAlloc(MB(16));
    String8 path = Proj_DataPath(p, arena, "groups");
    if (path.size) {
        if (!groups.size)
            OS_Remove(path);
        else {
            OS_MakeDirs(Str8PathDir(path));
            OS_FileWrite(path, groups);
        }
    }
    ArenaRelease(arena);
}
