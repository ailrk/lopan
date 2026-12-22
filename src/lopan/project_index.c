/*
 * From the project to the index: nodes, and every mention matched to what it means.
 *
 * Part of lopan_project.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- the index ---- */

internal String8 dir_hash(Index *ix, u32 at) {
    Node *n = &ix->nodes[at];
    if (!Str8Match(n->kind, Str8Lit("dir")))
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

internal int cmp_gname(void const *a, void const *b) {
    GName const *x = a, *y = b;
    if (x->atom != y->atom)
        return x->atom < y->atom ? -1 : 1; /* by number, not by letter: no order is needed but sameness */
    if (x->file != y->file)
        return x->file < y->file ? -1 : 1;
    return (x->node > y->node) - (x->node < y->node);
}

internal int cmp_gpath(void const *a, void const *b) {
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
    sort_(g_mods, n, sizeof(GPath), cmp_gpath);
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
            usize score = common_prefix(cand, f->path) + 1;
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
        u8 *lower = (u8 *)ArenaPushAligned(arena, target.size + 1, 1);
        MemCopy(lower, target.str, target.size);
        usize at = target.size - base.size;
        lower[at] = (u8)(lower[at] + 32);
        return resolve_path(p, arena, by_base, file, Str8(lower, target.size));
    }
    return best;
}

ProjImport *Proj_Imports(Project *p, Arena *arena, u32 *count) {
    mods_build(p, arena);
    GPath *by_base = PushArrayNoZero(arena, GPath, p->file_count + 1);
    u32 total = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        by_base[i].key = no_ext(Str8PathBase(p->files[i].path));
        by_base[i].file = i;
        total += p->files[i].imp_count;
    }
    sort_(by_base, p->file_count, sizeof(GPath), cmp_gpath);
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
    if (Str8Match(src, dst))
        return;
    Idx_AddEdge(ix, type, src, dst, count, how);
}

void Proj_Index(Project *p, Index *ix) {
    Arena *arena = ArenaAlloc(GB(8));
    mods_build(p, arena);
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), p->name, Str8(0, 0), 0, 0);
    /* drawn as interfaces: a function as its head alone (the layout and the window read it) */
    if (p->iface_grain)
        Idx_AddAttr(ix, Str8Lit("."), Str8Lit("view"), Str8Lit("interface"));

    StrList dirs = { 0 };
    u32 name_total = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        String8 path = f->path;
        String8 dir = Str8PathDir(path);
        Idx_AddNode(ix, path, dir.size ? dir : Str8Lit("."), Str8Lit("file"), Str8PathBase(path), f->hash,
                    f->lines ? 1 : 0, f->lines);
        Idx_AddAttr(ix, path, Str8Lit("bytes"), Str8U64(arena, f->size));
        if (f->lines) {
            Idx_AddAttr(ix, path, Str8Lit("cols"), Str8U64(arena, f->cols));
            if (f->wraps)
                Idx_AddAttr(ix, path, Str8Lit("wraps"), Str8U64(arena, f->wraps));
            if (f->wraps_full)
                Idx_AddAttr(ix, path, Str8Lit("wraps_full"), Str8U64(arena, f->wraps_full));
            if (f->head.size)
                Idx_AddAttr(ix, path, Str8Lit("head"), f->head);
        }
        for (usize k = 0; k < path.size; k++)
            if (path.str[k] == '/')
                list_push(arena, &dirs, Str8Prefix(path, k));
        for (u32 k = 0; k < f->node_count && !p->file_grain; k++) {
            PNode *n = &f->nodes[k];
            String8 up = n->parent == NONE ? path : f->nodes[n->parent].id;
            Idx_AddNode(ix, n->id, up, n->kind, n->name.size ? n->name : (n->gap ? Str8(0, 0) : n->kind), n->hash,
                        n->line0, n->line1);
            Idx_AddAttr(ix, n->id, Str8Lit("cols"), Str8U64(arena, n->cols));
            if (n->wraps)
                Idx_AddAttr(ix, n->id, Str8Lit("wraps"), Str8U64(arena, n->wraps));
            if (n->wraps_full)
                Idx_AddAttr(ix, n->id, Str8Lit("wraps_full"), Str8U64(arena, n->wraps_full));
            /* lines of the head; the line the body opens on, from the node's first; how much of it is the prototype */
            if (n->sig && p->iface_grain)
                Idx_AddAttr(
                    ix, n->id, Str8Lit("sig"),
                    Str8F(arena, "%u %u %u", n->sig, n->sig_byte ? n->sig_line - n->line0 + 1 : 0, n->sig_byte));
            /* what is inside a definition is read top to bottom */
            if (n->parent != NONE)
                Idx_AddAttr(ix, f->nodes[n->parent].id, Str8Lit("flow"), Str8Lit("seq"));
            if (n->private)
                Idx_AddAttr(ix, n->id, Str8Lit("scope"), Str8Lit("file"));
        }
        name_total += f->name_count;
    }
    sort_(dirs.v, dirs.count, sizeof(String8), cmp_str);
    for (u32 i = 0; i < dirs.count; i++) {
        String8 d = dirs.v[i];
        if (i && Str8Match(d, dirs.v[i - 1]))
            continue;
        String8 up = Str8PathDir(d);
        Idx_AddNode(ix, d, up.size ? up : Str8Lit("."), Str8Lit("dir"), Str8PathBase(d), Str8(0, 0), 0, 0);
    }

    time_note("matching: nodes");
    /* every name defined anywhere, and every file by its base name */
    GName *names = PushArrayNoZero(arena, GName, name_total + 1);
    GPath *by_base = PushArrayNoZero(arena, GPath, p->file_count + 1);
    u32 nn = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        /* an interface beside it (u.mli for u.ml) says what of it is public */
        PFile *face = 0;
        {
            ArenaTemp tmp = ArenaTempBegin(arena);
            u32 fi = file_find(p, Str8F(arena, "%.*si", Str8Expand(f->path)));
            ArenaTempEnd(tmp);
            if (fi != NONE && fi != i && Str8Match(p->files[fi].space, f->space))
                face = &p->files[fi];
        }
        for (u32 k = 0; k < f->name_count; k++) {
            names[nn].name = f->names[k].name;
            names[nn].atom = atom(p, f->names[k].name);
            names[nn].file = i;
            names[nn].node = f->names[k].node;
            names[nn].member = f->names[k].member;
            names[nn].private = f->names[k].private;
            if (face && f->nodes[f->names[k].node].parent == NONE) {
                b32 said = b_false;
                for (u32 q = 0; q < face->name_count && !said; q++)
                    said = Str8Match(face->names[q].name, f->names[k].name);
                if (!said)
                    names[nn].private = b_true;
            }
            nn++;
        }
        by_base[i].key = no_ext(Str8PathBase(f->path));
        by_base[i].file = i;
    }
    sort_(names, nn, sizeof(GName), cmp_gname);
    sort_(by_base, p->file_count, sizeof(GPath), cmp_gpath);
    /* where each atom's run of names starts: name_at[a] .. name_at[a + 1]
     * (a mention is looked up in it hundreds of thousands of times) */
    u32 atoms = p->names.count;
    u32 *name_at = PushArray(arena, u32, atoms + 2);
    for (u32 q = 0; q < nn; q++)
        name_at[names[q].atom + 1]++;
    for (u32 a = 0; a <= atoms; a++)
        name_at[a + 1] += name_at[a];

    time_note("matching: names sorted");
    /* what every file imports, first: a name is looked for along these */
    u32 *imp_first = PushArrayNoZero(arena, u32, p->file_count + 1);
    u32 *imp_list, imp_total = 0;
    for (u32 i = 0; i < p->file_count; i++)
        imp_total += p->files[i].imp_count;
    imp_list = PushArrayNoZero(arena, u32, imp_total + 1);
    u8 *imp_passed = PushArray(arena, u8, imp_total + 1);
    imp_total = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        imp_first[i] = imp_total;
        for (u32 k = 0; k < f->imp_count; k++) {
            ArenaTemp t = ArenaTempBegin(arena);
            u32 to = resolve_import(p, arena, by_base, i, f->imps[k].target);
            ArenaTempEnd(t);
            imp_passed[imp_total] = f->imps[k].passed ? 1 : 0;
            imp_list[imp_total++] = to == i ? NONE : to;
        }
    }
    imp_first[p->file_count] = imp_total;
    /* who takes each file's text in as its own (#include "part.c"): per file,
     * the files that include it so */
    u32 *tby_first = PushArray(arena, u32, p->file_count + 2), *tby_list;
    for (u32 i = 0; i < p->file_count; i++)
        for (u32 k = 0; k < p->files[i].imp_count; k++) {
            u32 to = imp_list[imp_first[i] + k];
            if (to != NONE && p->files[i].imps[k].text)
                tby_first[to + 1]++;
        }
    for (u32 i = 0; i < p->file_count; i++)
        tby_first[i + 1] += tby_first[i];
    tby_list = PushArrayNoZero(arena, u32, tby_first[p->file_count] + 1);
    {
        u32 *fill = PushArrayNoZero(arena, u32, p->file_count + 1);
        MemCopy(fill, tby_first, sizeof(u32) * p->file_count);
        for (u32 i = 0; i < p->file_count; i++)
            for (u32 k = 0; k < p->files[i].imp_count; k++) {
                u32 to = imp_list[imp_first[i] + k];
                if (to != NONE && p->files[i].imps[k].text)
                    tby_list[fill[to]++] = i;
            }
    }
    u32 *unit_seen = PushArray(arena, u32, p->file_count + 1); /* == i + 1: in file i's unit of text */
    u32 *imp_seen = PushArray(arena, u32, p->file_count + 1);  /* == i + 1: file i sees its names (unit, imports) */
    time_note("matching: imports");
    /* reached[x] == i + 1: file x is reached from file i through imports */
    u32 *reached = PushArray(arena, u32, p->file_count + 1);
    u32 *queue = PushArrayNoZero(arena, u32, p->file_count + 1);

    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        ArenaTemp scratch = ArenaTempBegin(arena);
        /* One unit of text: text included into a file is part of it, both ways.
         *  - down: what the file includes as text, and what that includes (a
         *    static helper in a header is the includer's own);
         *  - up: a file included by exactly one other is a part of it (a unity
         *    build: view_focus.c inside view.c), and sees what that one
         *    defines and includes. A header included by many is part of none
         *    of them: walking up from it would take in the whole project. */
        u32 unit_n = 0, *unit = PushArrayNoZero(arena, u32, p->file_count + 1);
        unit_seen[i] = i + 1;
#define UNIT_ADD(x)                                                                                                    \
    do {                                                                                                               \
        u32 x_ = (x);                                                                                                  \
        if (x_ != NONE && unit_seen[x_] != i + 1) {                                                                    \
            unit_seen[x_] = i + 1;                                                                                     \
            unit[unit_n++] = x_;                                                                                       \
        }                                                                                                              \
    } while (0)
        for (u32 k = 0; k < f->imp_count; k++)
            if (f->imps[k].text)
                UNIT_ADD(imp_list[imp_first[i] + k]);
        for (u32 head = 0; head < unit_n; head++) {
            u32 at = unit[head];
            for (u32 k = 0; k < p->files[at].imp_count; k++)
                if (p->files[at].imps[k].text)
                    UNIT_ADD(imp_list[imp_first[at] + k]);
        }
        for (u32 at = i, steps = 0; tby_first[at + 1] - tby_first[at] == 1 && steps < 16; steps++) {
            u32 whole = tby_list[tby_first[at]];
            if (unit_seen[whole] == i + 1 && whole != at)
                break; /* round again */
            UNIT_ADD(whole);
            /* the other parts and headers of the whole, one step down */
            for (u32 k = 0; k < p->files[whole].imp_count; k++)
                UNIT_ADD(imp_list[imp_first[whole] + k]);
            at = whole;
        }
#undef UNIT_ADD
        /* what this file can see names of, marked for a quick look: its unit and its imports */
        u32 imported_n = 0;
        for (u32 k = 0; k < unit_n; k++) {
            imp_seen[unit[k]] = i + 1;
            imported_n++;
        }
        b32 reach_done = b_false;
        for (u32 k = 0; k < f->imp_count; k++) {
            u32 to = imp_list[imp_first[i] + k];
            if (to == NONE)
                continue;
            /* imported only under a name: its names are not seen bare */
            if (!f->imps[k].qualified) {
                imp_seen[to] = i + 1;
                imported_n++;
            }
            /* from the node the import is written in, to the file */
            u32 l = f->imps[k].line, src = NONE;
            for (u32 q = 0; q < f->node_count; q++) {
                PNode *n = &f->nodes[q];
                if (n->line0 <= l && l <= n->line1 &&
                    (src == NONE || n->line1 - n->line0 <= f->nodes[src].line1 - f->nodes[src].line0))
                    src = q;
            }
            add_edge(ix, Str8Lit("import"), place_id(p, f, src), p->files[to].path, 1, Str8Lit("path"));
        }

        /* where each definition's own name is written: a mention of itself,
         * of type `def`, which is not an edge but is what a rename needs */
        for (u32 k = 0; k < f->site_count; k++) {
            PSite *st = &f->sites[k];
            String8 nid = place_id(p, f, st->node);
            Idx_AddRef(ix, Str8Lit("def"), nid, st->line, st->col, st->name, nid, b_false);
        }

        for (u32 k = 0; k < f->ref_count; k++) {
            PRef *r = &f->refs[k];
            if (!f->node_count && !nn)
                break;
            /* the mention's words, from the names kept once */
            String8 rname = atom_str(p, r->name), rqual = atom_str(p, r->qual), rtype = atom_str(p, r->type);
            if (r->name >= atoms)
                continue; /* (no name is defined so) */
            u32 first = name_at[r->name], end = name_at[r->name + 1];
            if (first == end)
                continue;
            /* a name means something only in its own language: a Haskell
             * `render` is not what a JavaScript `render` mentions */
#define SAME_SPACE(q) Str8Match(p->files[names[q].file].space, f->space)

            /* X.name where X is what this file calls an import: the name is
             * looked for at the top of that file, and nowhere else */
            if (rqual.size) {
                b32 is_import = b_false;
                u32 target = NONE, found = NONE;
                for (u32 k2 = 0; k2 < f->imp_count; k2++) {
                    if (!Str8Match(f->imps[k2].alias, rqual))
                        continue;
                    is_import = b_true;
                    u32 to = imp_list[imp_first[i] + k2];
                    if (to == NONE)
                        continue;
                    target = to;
                    for (u32 q = first; q < end && found == NONE; q++)
                        if (names[q].file == to && !names[q].private && top_of_file(&p->files[to], names[q].node))
                            found = q;
                    if (found != NONE)
                        break;
                }
                if (is_import) {
                    if (found == NONE)
                        continue;
                    String8 qsrc = place_id(p, f, r->node);
                    String8 qdst = place_id(p, &p->files[target], names[found].node);
                    add_edge(ix, rtype, qsrc, qdst, 1, Str8Lit("name"));
                    Idx_AddRef(ix, rtype, qsrc, r->line, r->col, rname, qdst, b_false);
                    continue;
                }
                if (!r->member)
                    continue; /* after a name we know nothing of */
            }

            /* Name.member, with Name written like a type or a module: only a
             * member of something called Name can be meant. Math.max and
             * Enum.map are then nobody's, as they should be here. */
            b32 typed = r->member && rqual.size && rqual.str[0] >= 'A' && rqual.str[0] <= 'Z';
#define HELD(q) (!typed || held_by(&p->files[names[q].file], names[q].node, rqual))
/* at the top of its file, or directly inside a namespace that is (defmodule
 * App.U do ... end): what importing the file gives */
#define TOPMOST(q) top_of_file(&p->files[names[q].file], names[q].node)

            /* How many definitions it could mean, by name alone: the public ones
             * at the top of a file of its language, or members for x.name. A
             * match is a guess when one was chosen out of several by nearness,
             * or x.name was taken for one member of many. */
            u32 cands = 0;
            {
                u32 last_file = NONE, last_node = NONE;
                for (u32 q = first; q < end && cands < 2; q++) {
                    if (!SAME_SPACE(q) || (names[q].private && names[q].file != i))
                        continue;
                    if (r->member ? !names[q].member : p->files[names[q].file].nodes[names[q].node].parent != NONE)
                        continue;
                    if (names[q].file == last_file && names[q].node == last_node)
                        continue;
                    last_file = names[q].file;
                    last_node = names[q].node;
                    cands++;
                }
            }
            b32 guess = b_false;
            u32 dst_file = NONE, dst_node = NONE;
            /* 1. this file: the nearest scope around the mention */
            {
                u32 a = first, b = end;
                while (a < b && names[a].file < i)
                    a++;
                b = a;
                while (b < end && names[b].file == i)
                    b++;
                if (a < b) {
                    u32 scope = r->node == NONE ? NONE : f->nodes[r->node].parent;
                    u32 found = NONE;
                    for (;;) {
                        for (u32 q = a; q < b && found == NONE; q++) {
                            /* x.name is a member of something: only what the frontend says is one */
                            if (r->member && !names[q].member)
                                continue;
                            if (!HELD(q))
                                continue;
                            if (f->nodes[names[q].node].parent == scope)
                                found = names[q].node;
                        }
                        if (found != NONE || scope == NONE)
                            break;
                        scope = f->nodes[scope].parent;
                    }
                    /* x.name can be a member of anything in the file; a plain name
                     * cannot see a definition nested inside something else */
                    for (u32 q = a; q < b && found == NONE && r->member; q++)
                        if (names[q].member && HELD(q)) {
                            found = names[q].node;
                            guess = cands > 1;
                        }
                    if (found != NONE) {
                        /* a mention of the definition it is in says nothing */
                        b32 self = b_false;
                        for (u32 up = r->node; up != NONE; up = f->nodes[up].parent)
                            if (up == found)
                                self = b_true;
                        if (self)
                            continue;
                        dst_file = i;
                        dst_node = found;
                    }
                }
            }
            /* 2. files this one imports */
            if (dst_file == NONE && imported_n) {
                u32 hits = 0;
                for (u32 q = first; q < end; q++) {
                    if (!SAME_SPACE(q))
                        continue;
                    /* private to its file: seen only by text that is part of that file (#include) */
                    if (names[q].private && unit_seen[names[q].file] != i + 1)
                        continue;
                    if (r->member ? !names[q].member : !TOPMOST(q))
                        continue;
                    if (!HELD(q))
                        continue;
                    if (imp_seen[names[q].file] != i + 1)
                        continue;
                    if (!hits) {
                        dst_file = names[q].file;
                        dst_node = names[q].node;
                    }
                    hits++;
                }
                if (hits != 1)
                    dst_file = NONE;
                else
                    guess = r->member && cands > 1; /* x.name: which x's, an import does not say */
            }
            /* 3. the only public one within reach, 4. or in this directory.
             * Within reach: what this file imports, and what those pass on
             * (export again). For a language marked reach=project: any file. */
            if (dst_file == NONE) {
                if (f->reach != Reach_Project && !reach_done) {
                    u32 head = 0, tail = 0;
                    reached[i] = i + 1;
                    queue[tail++] = i;
                    while (head < tail) {
                        u32 at = queue[head++];
                        for (u32 e = imp_first[at]; e < imp_first[at + 1]; e++) {
                            u32 to = imp_list[e];
                            /* its own imports (not those under a name only), and of those only what they pass on */
                            if (to == NONE || reached[to] == i + 1)
                                continue;
                            if (at == i ? f->imps[e - imp_first[i]].qualified : !imp_passed[e])
                                continue;
                            reached[to] = i + 1;
                            queue[tail++] = to;
                        }
                    }
                    reach_done = b_true;
                }
                /* Of several, the nearest: the one sharing the deepest
                 * directory with this file (its own project, in a folder
                 * of many; its own package, in a project). Two as near as
                 * each other and the mention is dropped. */
                u32 best = NONE, best_depth = 0, ties = 0;
                String8 dir = Str8PathDir(f->path);
                for (u32 q = first; q < end; q++) {
                    if (names[q].private || names[q].file == i || !SAME_SPACE(q))
                        continue;
                    String8 qdir = Str8PathDir(p->files[names[q].file].path);
                    if (f->reach != Reach_Project && reached[names[q].file] != i + 1 &&
                        !(f->reach == Reach_Directory && Str8Match(qdir, dir)))
                        continue;
                    /* from another file only what is at the top of its file can be
                     * meant, or a member when the name is written after a dot */
                    if (r->member ? !names[q].member : p->files[names[q].file].nodes[names[q].node].parent != NONE)
                        continue;
                    if (!HELD(q))
                        continue;
                    /* how many directories down the two paths run together (+1, so 0 is "none yet") */
                    u32 depth = 1;
                    usize at_k = 0;
                    while (at_k < dir.size && at_k < qdir.size && dir.str[at_k] == qdir.str[at_k]) {
                        if (dir.str[at_k] == '/')
                            depth++;
                        at_k++;
                    }
                    if (at_k == dir.size && at_k == qdir.size)
                        depth += dir.size ? 2 : 1; /* the same directory */
                    else if ((at_k == dir.size && qdir.str[at_k] == '/') || (at_k == qdir.size && dir.str[at_k] == '/'))
                        depth++; /* one inside the other */
                    if (best != NONE && names[q].file == names[best].file && names[q].node == names[best].node)
                        continue;
                    if (depth > best_depth) {
                        best = q;
                        best_depth = depth;
                        ties = 0;
                    } else if (depth == best_depth)
                        ties++;
                }
                if (best != NONE && !ties) {
                    dst_file = names[best].file;
                    dst_node = names[best].node;
                    /* reached through imports, it is what the file sees; picked by
                     * nearness out of the project or its directory, it is a guess */
                    guess = cands > 1 && (f->reach != Reach_Imports || r->member);
                }
            }
            if (dst_file == NONE)
                continue;
            String8 src = place_id(p, f, r->node);
            String8 dst = place_id(p, &p->files[dst_file], dst_node);
            add_edge(ix, rtype, src, dst, 1, Str8Lit("name"));
            Idx_AddRef(ix, rtype, src, r->line, r->col, rname, dst, guess);
        }
#undef SAME_SPACE
#undef HELD
#undef TOPMOST
        ArenaTempEnd(scratch);
    }

    /* what is not committed: on the smallest nodes over the changed lines */
    for (u32 i = 0; i < p->hunk_count; i++) {
        Hunk *h = &p->hunks[i];
        u32 at = file_find(p, h->path);
        if (at == NONE)
            continue;
        PFile *f = &p->files[at];
        b32 marked = b_false;
        if (h->line0)
            for (u32 k = 0; k < f->node_count; k++) {
                PNode *n = &f->nodes[k];
                if (n->line1 < h->line0 || n->line0 > h->line1)
                    continue;
                /* a leaf: nothing of the file is inside it */
                b32 leaf = b_true;
                for (u32 q = 0; q < f->node_count && leaf; q++)
                    leaf = f->nodes[q].parent != k;
                if (!leaf)
                    continue;
                Idx_AddAttr(ix, n->id, Str8Lit("changed"), h->line0 ? Str8Lit("lines") : Str8Lit("new"));
                marked = b_true;
            }
        if (!marked)
            Idx_AddAttr(ix, f->path, Str8Lit("changed"), h->line0 ? Str8Lit("lines") : Str8Lit("new"));
    }

    for (u32 i = 0; i < p->pair_count; i++) {
        CoPair *cp = &p->pairs[i];
        if (file_find(p, cp->a) == NONE || file_find(p, cp->b) == NONE)
            continue;
        Idx_AddEdge(ix, Str8Lit("cochange"), cp->a, cp->b, cp->count, Str8Lit("git"));
    }

    time_note("matching");
    Idx_Link(ix);
    time_note("linking");
    dir_hash(ix, ix->root);
    /* labels were matched against hashes before the directories had theirs */
    Idx_LinkLabels(ix);
    time_note("hashes, labels");
    /* LOPAN_MEM=1: where the memory went, for chasing big projects */
    if (OS_Env("LOPAN_MEM").size) {
        u64 text = 0, refs = 0, defs = 0, nodes = 0, nnames = 0;
        for (u32 i = 0; i < p->file_count; i++) {
            text += p->files[i].size;
            refs += p->files[i].ref_count;
            defs += p->files[i].def_count;
            nodes += p->files[i].node_count;
            nnames += p->files[i].name_count;
        }
#define MB_(a) ((a) ? (double)(a)->peak / (1 << 20) : 0.0)
        fprintf(stderr, "mem: %u files, text %.0f MB; %llu defs, %llu nodes, %llu names, %llu mentions\n",
                p->file_count, text / 1048576.0, (unsigned long long)defs, (unsigned long long)nodes,
                (unsigned long long)nnames, (unsigned long long)refs);
        fprintf(stderr,
                "mem: project %.0f MB, files %.0f MB, kept %.0f MB, matching %.0f MB, names kept once %.0f MB (%u)\n",
                MB_(p->arena), MB_(p->file_arena), MB_(p->kept_arena), MB_(arena), Intern_Bytes(&p->names) / 1048576.0,
                p->names.count);
        u64 paint_raw = 0, sites = 0, paints = 0;
        for (u32 i = 0; i < p->file_count; i++) {
            paint_raw += p->files[i].paint_packed.size;
            sites += p->files[i].site_count;
            paints += p->files[i].paint_count;
        }
        fprintf(stderr,
                "mem: in it: mentions %.0f MB (%u B each), defs %.0f MB, nodes %.0f MB, names %.0f MB, sites %.0f MB, "
                "colours kept packed %.0f MB, colours read %.0f MB\n",
                refs * sizeof(PRef) / 1048576.0, (unsigned)sizeof(PRef), defs * sizeof(FDef) / 1048576.0,
                nodes * sizeof(PNode) / 1048576.0, nnames * sizeof(PName) / 1048576.0,
                sites * sizeof(PSite) / 1048576.0, paint_raw / 1048576.0, paints * sizeof(Paint) / 1048576.0);
        fprintf(stderr, "mem: index strings kept once %.0f MB (%u)\n", Intern_Bytes(&ix->strings) / 1048576.0,
                ix->strings.count);
        fprintf(stderr,
                "mem: index strings %.0f MB, nodes %.0f MB, edges %.0f MB (%u), attrs %.0f MB, refs %.0f MB (%u)\n",
                MB_(ix->arena), MB_(ix->node_arena), MB_(ix->edge_arena), ix->edge_count, MB_(ix->attr_arena),
                MB_(ix->ref_arena), ix->ref_count);
#undef MB_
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
        }
    }
    ArenaRelease(arena);
    if (read)
        Idx_Link(ix);
}

void Proj_Save(Project *p, Index *ix, u32 what) {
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

void Scan_Run(Index *ix, String8 root, String8 grain) {
    Project *p = Proj_Open(root, grain, 0);
    Proj_Index(p, ix);
}
