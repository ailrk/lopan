#include "lopan.h"

#include <stdlib.h>

/*
 * Editing a project through its map (docs/edit.md).
 *
 * An operation names nodes by id and says what should happen to them:
 * move this function into that file, rename this type, remove this file.
 * It is worked out here into new contents for whole files, the files are
 * written, and what was there before is given back as operations that put
 * it back exactly. So anything that can send a line of text can edit, and
 * everything can be undone.
 *
 * Nothing here knows a language: a definition is the lines its node
 * covers, and a name is where the frontend said it is written. Moving a
 * function does not add the import its new neighbours would need; the map
 * shows what broke.
 */

#define NONE NODE_NONE

typedef struct { String8 path, text; b32 remove, is_dir; } Change;

typedef struct {
    Project *p;
    Index   *ix;
    Arena   *arena;
    Change   changes[256];
    u32      change_count;
    String8  error;
    String8  now;           /* id of what the operation made or moved, to select */
} Edit;

internal b32 fail(Edit *e, char const *fmt, String8 a) {
    if (!e->error.size) e->error = Str8F(e->arena, fmt, Str8Expand(a));
    return b_false;
}

internal b32 is_kind(Node *n, char const *k) { return Str8Match(n->kind, Str8C(k)); }

internal u32 file_of(Index *ix, u32 at) {
    for (; at != NONE; at = ix->nodes[at].parent) {
        if (is_kind(&ix->nodes[at], "file")) return at;
        if (is_kind(&ix->nodes[at], "dir")) return NONE;
    }
    return NONE;
}

/* a file's text as this edit sees it: changed already, or as on disk */
internal String8 text_of(Edit *e, String8 path) {
    for (u32 i = e->change_count; i-- > 0;)
        if (Str8Match(e->changes[i].path, path)) return e->changes[i].remove ? Str8(0, 0) : e->changes[i].text;
    return Proj_Text(e->p, path);
}

internal b32 change(Edit *e, String8 path, String8 text, b32 remove, b32 is_dir) {
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        if (Str8Match(c->path, path) && c->is_dir == is_dir) { c->text = text; c->remove = remove; return b_true; }
    }
    if (e->change_count == ArrayCount(e->changes)) return fail(e, "too many files in one operation%.*s", Str8Lit(""));
    Change *c = &e->changes[e->change_count++];
    c->path = Str8Copy(e->arena, path); c->text = text; c->remove = remove; c->is_dir = is_dir;
    return b_true;
}

/* ---- lines ---- */

typedef struct { String8 text; u32 *at; u32 count; } Lines;

internal Lines lines_of(Arena *arena, String8 text) {
    Lines l = {0};
    l.text = text;
    u32 n = 0;
    for (usize i = 0; i < text.size; i++) if (text.str[i] == '\n') n++;
    if (text.size && text.str[text.size-1] != '\n') n++;
    l.at = PushArrayNoZero(arena, u32, n + 2);
    l.count = n;
    u32 k = 0;
    l.at[k++] = 0;
    for (usize i = 0; i < text.size && k <= n; i++) if (text.str[i] == '\n') l.at[k++] = (u32)i + 1;
    while (k <= n + 1) l.at[k++] = (u32)text.size;
    return l;
}

/* lines a..b, 1-based inclusive, with their line ends */
internal String8 lines_get(Lines *l, u32 a, u32 b) {
    if (a < 1) a = 1;
    if (b > l->count) b = l->count;
    if (a > b) return Str8(0, 0);
    return Str8Substr(l->text, l->at[a-1], l->at[b]);
}

internal b32 line_blank(Lines *l, u32 n) {
    if (n < 1 || n > l->count) return b_true;
    String8 s = lines_get(l, n, n);
    for (usize i = 0; i < s.size; i++) if (s.str[i] != ' ' && s.str[i] != '\t' && s.str[i] != '\n' && s.str[i] != '\r') return b_false;
    return b_true;
}

internal String8 with_newline(Arena *arena, String8 s) {
    if (!s.size || s.str[s.size-1] == '\n') return s;
    return Str8Cat2(arena, s, Str8Lit("\n"));
}

/* the text without lines a..b; one of the blank lines around the hole goes too */
internal String8 cut_lines(Arena *arena, String8 text, u32 a, u32 b) {
    Lines l = lines_of(arena, text);
    if (line_blank(&l, a - 1) && line_blank(&l, b + 1)) {
        if (b < l.count) b++; else if (a > 1) a--;
    }
    return Str8Cat2(arena, lines_get(&l, 1, a - 1), lines_get(&l, b + 1, l.count));
}

/* the text with `piece` after line `after` (0: at the top), a blank line on each side that touches code */
internal String8 paste_lines(Arena *arena, String8 text, u32 after, String8 piece) {
    text = with_newline(arena, text);
    Lines l = lines_of(arena, text);
    if (after > l.count) after = l.count;
    piece = with_newline(arena, piece);
    String8 before = lines_get(&l, 1, after), rest = lines_get(&l, after + 1, l.count);
    b32 gap_before = after >= 1 && !line_blank(&l, after);
    b32 gap_after  = after < l.count && !line_blank(&l, after + 1);
    Out o = { arena };
    u8 *start = arena->base + arena->pos;
    OutStr(&o, before);
    if (gap_before) OutStr(&o, Str8Lit("\n"));
    OutStr(&o, piece);
    if (gap_after) OutStr(&o, Str8Lit("\n"));
    OutStr(&o, rest);
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* ---- fields ---- */

internal String8 unescape(Arena *arena, String8 s) {
    u8 *buf = (u8*)ArenaPushAligned(arena, s.size + 1, 1);
    usize n = 0;
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        if (c == '\\' && i + 1 < s.size) {
            u8 d = s.str[++i];
            c = d == 't' ? '\t' : d == 'n' ? '\n' : d == 'r' ? '\r' : d;
        }
        buf[n++] = c;
    }
    return Str8(buf, n);
}

internal b32 good_path(String8 p) {
    if (!p.size || p.str[0] == '/' || p.str[p.size-1] == '/') return b_false;
    String8 rest = p;
    while (rest.size) {
        String8 part = Str8Eat(&rest, '/');
        if (!part.size || Str8Match(part, Str8Lit(".")) || Str8Match(part, Str8Lit("..")) || Str8Match(part, Str8Lit(".git"))) return b_false;
    }
    for (usize i = 0; i < p.size; i++) if (p.str[i] < 0x20) return b_false;
    return b_true;
}

internal b32 exists_on_disk(Edit *e, String8 path) {
    ArenaTemp scratch = ScratchGet(&e->arena, 1);
    b32 yes = OS_StatPath(Str8PathJoin(scratch.arena, Proj_Root(e->p), path)).kind != OS_Kind_None;
    ScratchRelease(scratch);
    return yes;
}

internal u32 node_checked(Edit *e, String8 id, String8 hash) {
    u32 at = Idx_Find(e->ix, id);
    if (at == NONE) { fail(e, "no node %.*s", id); return NONE; }
    /* a group is a box on the map, not something in the files */
    if (is_kind(&e->ix->nodes[at], "group")) { fail(e, "%.*s is a group: it is only on the map", id); return NONE; }
    if (hash.size && !Str8Match(hash, e->ix->nodes[at].hash)) {
        fail(e, "%.*s has changed since it was looked at", id);
        return NONE;
    }
    return at;
}

/* ---- the operations ---- */

/* every file under a directory node (or the file itself), to another path prefix */
internal b32 move_tree(Edit *e, u32 at, String8 from, String8 to) {
    Index *ix = e->ix;
    Node *n = &ix->nodes[at];
    if (is_kind(n, "file")) {
        String8 dest = Str8Cat2(e->arena, to, Str8Skip(n->id, from.size));
        if (exists_on_disk(e, dest)) return fail(e, "%.*s is already there", dest);
        ArenaTemp scratch = ScratchGet(&e->arena, 1);
        String8 text = n->line1 ? Proj_Text(e->p, n->id)
                                : OS_FileRead(e->arena, Str8PathJoin(scratch.arena, Proj_Root(e->p), n->id));
        ScratchRelease(scratch);
        return change(e, n->id, Str8(0, 0), b_true, b_false) && change(e, dest, text, b_false, b_false);
    }
    if (!is_kind(n, "dir")) return b_true;
    for (u32 c = n->first_child; c != NONE; c = ix->nodes[c].next_sibling)
        if (!move_tree(e, c, from, to)) return b_false;
    return change(e, n->id, Str8(0, 0), b_true, b_true);
}

/* ---- imports follow a file that moves ---- */

internal String8 path_dir(String8 p) { String8 d = Str8PathDir(p); return Str8Match(d, Str8Lit(".")) ? Str8(0, 0) : d; }

internal String8 path_no_ext(String8 p) {
    for (usize i = p.size; i-- > 0;) {
        if (p.str[i] == '/') break;
        if (p.str[i] == '.') return i && p.str[i-1] != '/' ? Str8Prefix(p, i) : p;
    }
    return p;
}

/* dir/rel with . and .. resolved; empty if it leaves the project */
internal String8 path_from(Arena *arena, String8 dir, String8 rel) {
    String8 joined = dir.size ? Str8Cat3(arena, dir, Str8Lit("/"), rel) : Str8Copy(arena, rel);
    u8 *out = (u8*)ArenaPushAligned(arena, joined.size + 1, 1);
    usize n = 0;
    while (joined.size) {
        String8 part = Str8Eat(&joined, '/');
        if (!part.size || Str8Match(part, Str8Lit("."))) continue;
        if (Str8Match(part, Str8Lit(".."))) {
            if (!n) return Str8(0, 0);
            while (n && out[n-1] != '/') n--;
            if (n) n--;
            continue;
        }
        if (n) out[n++] = '/';
        MemCopy(out + n, part.str, part.size);
        n += part.size;
    }
    return Str8(out, n);
}

/* how to write `to` from inside the directory `dir` */
internal String8 path_between(Arena *arena, String8 dir, String8 to) {
    usize same = 0, i = 0;
    for (;; i++) {
        b32 de = i == dir.size, te = i == to.size;
        if ((de || dir.str[i] == '/') && (te || to.str[i] == '/')) same = i;
        if (de || te || dir.str[i] != to.str[i]) break;
    }
    if (!dir.size) same = 0;
    u32 ups = 0;
    if (dir.size > same) { ups = 1; for (usize k = same + 1; k < dir.size; k++) if (dir.str[k] == '/') ups++; }
    String8 rest = same < to.size ? Str8Skip(to, same ? same + 1 : 0) : Str8(0, 0);
    u8 *out = (u8*)ArenaPushAligned(arena, ups * 3 + rest.size + 1, 1);
    usize n = 0;
    for (u32 k = 0; k < ups; k++) { out[n++] = '.'; out[n++] = '.'; out[n++] = '/'; }
    MemCopy(out + n, rest.str, rest.size); n += rest.size;
    if (n && out[n-1] == '/') n--;
    if (!n) return Str8Lit(".");
    return Str8(out, n);
}

internal String8 path_base(String8 p) {
    for (usize i = p.size; i-- > 0;) if (p.str[i] == '/') return Str8Skip(p, i + 1);
    return p;
}

internal String8 moved_path(Edit *e, String8 path, String8 from, String8 to) {
    if (Str8Match(path, from)) return to;
    if (path.size > from.size && Str8HasPrefix(path, from) && path.str[from.size] == '/')
        return Str8Cat2(e->arena, to, Str8Skip(path, from.size));
    return path;
}

/* a file as an import may name it: 0 whole, 1 without its type, 2 by its directory */
internal String8 stem_of(String8 path, u32 form) {
    return form == 0 ? path : form == 1 ? path_no_ext(path) : path_dir(path);
}

/* `from` (a file, or a directory with all in it) is about to be at `to`.
 * An import written as a path — beside the importer, or from some root
 * the path of the file ends with — is rewritten to say where the file now
 * is. One that names a module some other way (A.B.C) is left alone: it is
 * not found on its line as written. */
internal b32 fix_imports(Edit *e, String8 from, String8 to) {
    u32 count = 0;
    ProjImport *imps = Proj_Imports(e->p, e->arena, &count);
    for (u32 i = 0; i < count; i++) {
        ProjImport *im = &imps[i];
        String8 f1 = moved_path(e, im->from, from, to), g1 = moved_path(e, im->to, from, to);
        b32 f_moved = f1.str != im->from.str, g_moved = g1.str != im->to.str;
        if (!f_moved && !g_moved) continue;
        String8 t = im->target, fresh = {0};
        String8 near = path_from(e->arena, path_dir(im->from), t);
        b32 done = b_false;
        for (u32 form = 0; form < 3 && !done; form++) {
            String8 stem = stem_of(im->to, form);
            if (!stem.size) continue;
            /* a file renamed away from speaking for its directory is named itself */
            u32 form1 = form;
            if (form == 2 && !Str8Match(path_no_ext(path_base(im->to)), path_no_ext(path_base(g1)))) form1 = 1;
            String8 stem1 = stem_of(g1, form1);
            if (near.size && Str8Match(near, stem)) {
                fresh = path_between(e->arena, path_dir(f1), stem1);
                b32 dotted = t.str[0] == '.';
                if (dotted && !Str8HasPrefix(fresh, Str8Lit("../"))) fresh = Str8Cat2(e->arena, Str8Lit("./"), fresh);
                done = b_true;
            } else if (g_moved && (Str8Match(stem, t) || (stem.size > t.size && stem.str[stem.size - t.size - 1] == '/' && Str8Match(Str8Suffix(stem, t.size), t)))) {
                /* from a root: src/ + base/x.h. Still under that root, it is named from there */
                String8 root = Str8Prefix(stem, stem.size - t.size);
                if (Str8HasPrefix(stem1, root)) fresh = Str8Skip(stem1, root.size);
                done = b_true;
            }
        }
        if (!fresh.size || Str8Match(fresh, t)) continue;
        /* on its line, as written, after a quote, a bracket or a space */
        String8 text = text_of(e, f1);
        Lines l = lines_of(e->arena, text);
        if (!im->line || im->line > l.count) continue;
        String8 line = lines_get(&l, im->line, im->line);
        usize at = STR8_NOT_FOUND;
        for (usize k = 1; k + t.size <= line.size; k++) {
            u8 c = line.str[k-1];
            if ((c == '"' || c == '\'' || c == '<' || c == ' ' || c == '\t' || c == '(') && Str8Match(Str8Substr(line, k, k + t.size), t)) { at = k; break; }
        }
        if (at == STR8_NOT_FOUND) continue;
        usize off = (usize)(line.str - text.str) + at;
        String8 out = Str8Cat3(e->arena, Str8Prefix(text, off), fresh, Str8Skip(text, off + t.size));
        if (!change(e, f1, out, b_false, b_false)) return b_false;
    }
    return b_true;
}

internal b32 remove_tree(Edit *e, u32 at) {
    Index *ix = e->ix;
    Node *n = &ix->nodes[at];
    if (is_kind(n, "file")) return change(e, n->id, Str8(0, 0), b_true, b_false);
    for (u32 c = n->first_child; c != NONE; c = ix->nodes[c].next_sibling)
        if (!remove_tree(e, c)) return b_false;
    return change(e, n->id, Str8(0, 0), b_true, b_true);
}

/* the parent of a node, looking through the groups it is shown in */
internal u32 real_parent_of(Index *ix, u32 at) {
    u32 up = ix->nodes[at].parent;
    while (up != NONE && is_kind(&ix->nodes[up], "group")) up = ix->nodes[up].parent;
    return up;
}

/* the last line of a container's children that are not loose text */
internal u32 last_child_line(Index *ix, u32 container) {
    u32 last = 0;
    for (u32 k = ix->nodes[container].first_child; k != NONE; k = ix->nodes[k].next_sibling) {
        u32 l = is_kind(&ix->nodes[k], "group") ? last_child_line(ix, k) : is_kind(&ix->nodes[k], "text") ? 0 : ix->nodes[k].line1;
        if (l > last) last = l;
    }
    return last;
}

/* the line of the container after which something new goes: after `after`,
 * else after its last child, else at its end (a file) or before its last line */
internal u32 landing_line(Edit *e, u32 container, u32 after, Lines *l) {
    Index *ix = e->ix;
    Node *c = &ix->nodes[container];
    if (after != NONE) return ix->nodes[after].line1;
    b32 is_file = is_kind(c, "file");
    if (is_file) return l->count;
    u32 last = last_child_line(ix, container);
    if (last) return last;
    return c->line1 > c->line0 ? c->line1 - 1 : c->line1;
}

internal b32 op_move(Edit *e, String8 id, String8 hash, String8 to_id, String8 after_id) {
    Index *ix = e->ix;
    u32 at = node_checked(e, id, hash);
    if (at == NONE) return b_false;
    u32 to = Idx_Find(ix, to_id);
    if (to == NONE) return fail(e, "no node %.*s to move into", to_id);
    /* into a group means into what the group is in */
    while (is_kind(&ix->nodes[to], "group") && ix->nodes[to].parent != NONE) { to = ix->nodes[to].parent; to_id = ix->nodes[to].id; }
    Node *n = &ix->nodes[at], *t = &ix->nodes[to];
    for (u32 a = to; a != NONE; a = ix->nodes[a].parent) if (a == at) return fail(e, "%.*s cannot move into itself", id);

    if (is_kind(n, "file") || is_kind(n, "dir")) {
        if (!is_kind(t, "dir")) return fail(e, "%.*s is not a directory", to_id);
        if (real_parent_of(ix, at) == to) return fail(e, "%.*s is already there", id);
        if (n->parent == NONE) return fail(e, "the project itself cannot be moved%.*s", Str8Lit(""));
        String8 dest = Str8Match(to_id, Str8Lit(".")) ? n->name : Str8Cat3(e->arena, to_id, Str8Lit("/"), n->name);
        if (exists_on_disk(e, dest)) return fail(e, "%.*s is already there", dest);
        e->now = dest;
        return move_tree(e, at, n->id, dest) && fix_imports(e, n->id, dest);
    }

    /* lines of one file into a file, or into a definition */
    u32 src_file = file_of(ix, at), dst_file = file_of(ix, to);
    if (src_file == NONE) return fail(e, "%.*s is not in a file", id);
    if (dst_file == NONE) return fail(e, "%.*s is not a file or inside one", to_id);
    u32 after = NONE;
    if (after_id.size) {
        after = Idx_Find(ix, after_id);
        if (after == NONE || real_parent_of(ix, after) != to) return fail(e, "%.*s is not directly inside the target", after_id);
        if (after == at) return fail(e, "%.*s cannot go after itself", id);
    }
    String8 src_path = ix->nodes[src_file].id, dst_path = ix->nodes[dst_file].id;
    String8 src_text = text_of(e, src_path);
    Lines sl = lines_of(e->arena, src_text);
    String8 piece = Str8Copy(e->arena, lines_get(&sl, n->line0, n->line1));
    String8 own = n->name.size ? n->name : Str8Cat2(e->arena, Str8Lit("@"), n->kind);
    e->now = to == dst_file ? Str8F(e->arena, "%.*s#%.*s", Str8Expand(dst_path), Str8Expand(own))
                            : Str8F(e->arena, "%.*s.%.*s", Str8Expand(to_id), Str8Expand(own));
    if (src_file == dst_file) {
        Lines dl = sl;
        u32 land = landing_line(e, to, after, &dl);
        if (land >= n->line0 && land < n->line1) return fail(e, "%.*s cannot move into itself", id);
        if (land == n->line1 || land + 1 == n->line0) return fail(e, "%.*s is already there", id);
        String8 cut = cut_lines(e->arena, src_text, n->line0, n->line1);
        /* where the landing line is once the lines above it are gone */
        u32 removed = sl.count - lines_of(e->arena, cut).count;
        if (land > n->line1) land -= removed;
        return change(e, src_path, paste_lines(e->arena, cut, land, piece), b_false, b_false);
    }
    String8 dst_text = text_of(e, dst_path);
    Lines dl = lines_of(e->arena, dst_text);
    u32 land = landing_line(e, to, after, &dl);
    return change(e, src_path, cut_lines(e->arena, src_text, n->line0, n->line1), b_false, b_false)
        && change(e, dst_path, paste_lines(e->arena, dst_text, land, piece), b_false, b_false);
}

internal b32 op_remove(Edit *e, String8 id, String8 hash) {
    Index *ix = e->ix;
    u32 at = node_checked(e, id, hash);
    if (at == NONE) return b_false;
    Node *n = &ix->nodes[at];
    if (n->parent == NONE) return fail(e, "the project itself cannot be removed%.*s", Str8Lit(""));
    if (is_kind(n, "file") || is_kind(n, "dir")) return remove_tree(e, at);
    u32 f = file_of(ix, at);
    if (f == NONE) return fail(e, "%.*s is not in a file", id);
    String8 path = ix->nodes[f].id;
    return change(e, path, cut_lines(e->arena, text_of(e, path), n->line0, n->line1), b_false, b_false);
}

internal b32 op_write(Edit *e, String8 id, String8 hash, String8 text) {
    Index *ix = e->ix;
    u32 at = node_checked(e, id, hash);
    if (at == NONE) return b_false;
    Node *n = &ix->nodes[at];
    if (is_kind(n, "dir")) return fail(e, "%.*s is a directory", id);
    u32 f = file_of(ix, at);
    if (f == NONE) return fail(e, "%.*s is not in a file", id);
    String8 path = ix->nodes[f].id;
    e->now = id;
    if (at == f) return change(e, path, text, b_false, b_false);
    String8 old = text_of(e, path);
    Lines l = lines_of(e->arena, old);
    String8 out = Str8Cat3(e->arena, lines_get(&l, 1, n->line0 - 1), with_newline(e->arena, text), lines_get(&l, n->line1 + 1, l.count));
    return change(e, path, out, b_false, b_false);
}

internal b32 op_insert(Edit *e, String8 to_id, String8 after_id, String8 text) {
    Index *ix = e->ix;
    u32 to = Idx_Find(ix, to_id);
    if (to == NONE) return fail(e, "no node %.*s to insert into", to_id);
    while (is_kind(&ix->nodes[to], "group") && ix->nodes[to].parent != NONE) to = ix->nodes[to].parent;
    u32 f = file_of(ix, to);
    if (f == NONE) return fail(e, "%.*s is not a file or inside one", to_id);
    u32 after = NONE;
    if (after_id.size) {
        after = Idx_Find(ix, after_id);
        if (after == NONE || real_parent_of(ix, after) != to) return fail(e, "%.*s is not directly inside the target", after_id);
    }
    String8 path = ix->nodes[f].id, old = text_of(e, path);
    Lines l = lines_of(e->arena, old);
    e->now = path;
    return change(e, path, paste_lines(e->arena, old, landing_line(e, to, after, &l), text), b_false, b_false);
}

typedef struct { u32 line, col; } Site;

internal int cmp_site(void const *a, void const *b) {
    Site const *x = a, *y = b;
    if (x->line != y->line) return x->line > y->line ? -1 : 1;      /* last first: columns stay valid */
    return (x->col < y->col) - (x->col > y->col);
}

internal b32 name_char(u8 c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '\'' || c >= 0x80;
}

internal b32 op_rename(Edit *e, String8 id, String8 hash, String8 name) {
    Index *ix = e->ix;
    u32 at = node_checked(e, id, hash);
    if (at == NONE) return b_false;
    Node *n = &ix->nodes[at];
    if (!name.size) return fail(e, "a name is needed%.*s", Str8Lit(""));
    for (usize i = 0; i < name.size; i++)
        if (name.str[i] <= ' ' || name.str[i] == '/') return fail(e, "%.*s is not a name", name);
    if (Str8Match(name, n->name)) return fail(e, "it is already called %.*s", name);

    if (is_kind(n, "file") || is_kind(n, "dir")) {
        if (n->parent == NONE) return fail(e, "the project itself cannot be renamed%.*s", Str8Lit(""));
        String8 up = Str8PathDir(n->id);
        String8 dest = up.size ? Str8Cat3(e->arena, up, Str8Lit("/"), name) : name;
        if (!good_path(dest)) return fail(e, "%.*s is not a name", name);
        if (exists_on_disk(e, dest)) return fail(e, "%.*s is already there", dest);
        e->now = dest;
        return move_tree(e, at, n->id, dest) && fix_imports(e, n->id, dest);
    }

    /* every place the name is written and was matched to this node */
    String8 old = n->name;
    if (!old.size) return fail(e, "%.*s has no name", id);
    u32 files[256], file_count = 0;
    for (u32 i = 0; i < ix->ref_count; i++) {
        Ref *r = &ix->refs[i];
        if (r->dst != at || !Str8Match(r->name, old)) continue;
        u32 f = file_of(ix, r->src);
        u32 k = 0;
        while (k < file_count && files[k] != f) k++;
        if (k == file_count && file_count < ArrayCount(files) && f != NONE) files[file_count++] = f;
    }
    if (!file_count) return fail(e, "the frontend did not say where %.*s is written", old);
    b32 at_definition = b_false;
    for (u32 k = 0; k < file_count; k++) {
        Site *sites = PushArrayNoZero(e->arena, Site, ix->ref_count + 1);
        u32 site_count = 0;
        for (u32 i = 0; i < ix->ref_count; i++) {
            Ref *r = &ix->refs[i];
            if (r->dst != at || !Str8Match(r->name, old) || file_of(ix, r->src) != files[k]) continue;
            sites[site_count].line = r->line; sites[site_count++].col = r->col;
            if (Str8Match(r->type, Str8Lit("def"))) at_definition = b_true;
        }
        qsort(sites, site_count, sizeof(Site), cmp_site);
        String8 path = ix->nodes[files[k]].id, text = text_of(e, path);
        for (u32 s = 0; s < site_count; s++) {
            if (s && sites[s].line == sites[s-1].line && sites[s].col == sites[s-1].col) continue;
            Lines l = lines_of(e->arena, text);
            if (sites[s].line < 1 || sites[s].line > l.count) continue;
            usize pos = l.at[sites[s].line - 1] + sites[s].col - 1;
            if (pos + old.size > text.size || !Str8Match(Str8Substr(text, pos, pos + old.size), old)) continue;
            if (pos + old.size < text.size && name_char(text.str[pos + old.size]) && name_char(old.str[old.size-1])) continue;
            text = Str8Cat3(e->arena, Str8Prefix(text, pos), name, Str8Skip(text, pos + old.size));
        }
        if (!change(e, path, text, b_false, b_false)) return b_false;
    }
    if (!at_definition) return fail(e, "the frontend did not say where %.*s is defined", old);
    /* the id it will have: the old one with its last name replaced */
    e->now = Str8Cat2(e->arena, Str8Chop(n->id, old.size), name);
    return b_true;
}

internal b32 op_new(Edit *e, String8 what, String8 path, String8 text) {
    if (!good_path(path)) return fail(e, "%.*s is not a path inside the project", path);
    if (exists_on_disk(e, path)) return fail(e, "%.*s is already there", path);
    e->now = path;
    if (Str8Match(what, Str8Lit("dir"))) return change(e, path, Str8(0, 0), b_false, b_true);
    return change(e, path, text, b_false, b_false);
}

/* ---- applying ---- */

internal void emit(Out *o, char const *op, String8 a, String8 b, b32 has_b) {
    OutStr(o, Str8C(op)); OutStr(o, Str8Lit("\t")); OutField(o, a);
    if (has_b) { OutStr(o, Str8Lit("\t")); OutField(o, b); }
    OutStr(o, Str8Lit("\n"));
}

internal void remove_empty_dirs(Edit *e, String8 path) {
    /* a directory that lost its last file goes too, as git would have it */
    Arena *arena = e->arena;
    for (String8 up = Str8PathDir(path); up.size; up = Str8PathDir(up)) {
        String8 full = Str8PathJoin(arena, Proj_Root(e->p), up);
        if (OS_DirListKinds(arena, full).count) break;
        if (!OS_Remove(full)) break;
    }
}

b32 Edit_Apply(Project *p, Index *ix, String8 op, Out *undo, Out *message, Out *now) {
    Edit ed = {0};
    Edit *e = &ed;
    e->p = p; e->ix = ix;
    e->arena = ArenaAlloc(GB(8));
    b32 ok = b_false;

    String8 f[6];
    u32 nf = 0;
    String8 line = op;
    while (line.size && (line.str[line.size-1] == '\n' || line.str[line.size-1] == '\r')) line.size--;
    while (nf < ArrayCount(f)) {
        b32 last = Str8FindByte(line, '\t') == STR8_NOT_FOUND;
        f[nf++] = unescape(e->arena, Str8Eat(&line, '\t'));
        if (last) break;
    }
    for (u32 i = nf; i < ArrayCount(f); i++) f[i] = Str8(0, 0);
    String8 verb = f[0];
    b32 primitive = b_false;

    if      (Str8Match(verb, Str8Lit("move")) && nf >= 4)   ok = op_move(e, f[1], f[2], f[3], f[4]);
    else if (Str8Match(verb, Str8Lit("remove")) && nf >= 2) ok = op_remove(e, f[1], f[2]);
    else if (Str8Match(verb, Str8Lit("rename")) && nf >= 4) ok = op_rename(e, f[1], f[2], f[3]);
    else if (Str8Match(verb, Str8Lit("write")) && nf >= 4)  ok = op_write(e, f[1], f[2], f[3]);
    else if (Str8Match(verb, Str8Lit("insert")) && nf >= 4) ok = op_insert(e, f[1], f[2], f[3]);
    else if (Str8Match(verb, Str8Lit("new")) && nf >= 3)    ok = op_new(e, f[1], f[2], f[3]);
    /* the plain file operations undo is written in */
    else if (Str8Match(verb, Str8Lit("put")) && nf >= 2)    { primitive = b_true; ok = good_path(f[1]) ? change(e, f[1], f[2], b_false, b_false) : fail(e, "%.*s is not a path inside the project", f[1]); }
    else if (Str8Match(verb, Str8Lit("del")) && nf >= 2)    { primitive = b_true; ok = good_path(f[1]) ? change(e, f[1], Str8(0, 0), b_true, b_false) : fail(e, "%.*s is not a path inside the project", f[1]); }
    else if (Str8Match(verb, Str8Lit("mkdir")) && nf >= 2)  { primitive = b_true; ok = good_path(f[1]) ? change(e, f[1], Str8(0, 0), b_false, b_true) : fail(e, "%.*s is not a path inside the project", f[1]); }
    else if (Str8Match(verb, Str8Lit("rmdir")) && nf >= 2)  { primitive = b_true; ok = good_path(f[1]) ? change(e, f[1], Str8(0, 0), b_true, b_true) : fail(e, "%.*s is not a path inside the project", f[1]); }
    else fail(e, "unknown operation, or too few fields: %.*s", verb);
    Unused(primitive);

    if (ok) {
        /* what is there now, as the operations that bring it back; they are
         * read top to bottom, so directories are made before files are put in them */
        String8 root = Proj_Root(p);
        Out dirs_back = OutMake(), files_back = OutMake(), rm_back = OutMake();
        for (u32 i = 0; i < e->change_count; i++) {
            Change *c = &e->changes[i];
            String8 full = Str8PathJoin(e->arena, root, c->path);
            OS_Stat st = OS_StatPath(full);
            if (c->is_dir) {
                if (c->remove && st.kind == OS_Kind_Dir) emit(&dirs_back, "mkdir", c->path, Str8(0, 0), b_false);
                if (!c->remove && st.kind == OS_Kind_None) emit(&rm_back, "rmdir", c->path, Str8(0, 0), b_false);
            } else if (st.kind == OS_Kind_File) {
                emit(&files_back, "put", c->path, OS_FileRead(e->arena, full), b_true);
            } else if (st.kind == OS_Kind_None) {
                emit(&rm_back, "del", c->path, Str8(0, 0), b_false);
            } else {
                ok = fail(e, "%.*s is not a plain file", c->path);
            }
        }
        if (ok) {
            /* write: directories, files, then removals (files before their directories) */
            for (u32 i = 0; i < e->change_count && ok; i++) {
                Change *c = &e->changes[i];
                if (c->is_dir && !c->remove && !OS_MakeDirs(Str8PathJoin(e->arena, root, c->path))) ok = fail(e, "cannot make %.*s", c->path);
            }
            for (u32 i = 0; i < e->change_count && ok; i++) {
                Change *c = &e->changes[i];
                if (c->is_dir || c->remove) continue;
                String8 full = Str8PathJoin(e->arena, root, c->path);
                OS_MakeDirs(Str8PathDir(full));
                if (!OS_FileWrite(full, c->text)) ok = fail(e, "cannot write %.*s", c->path);
            }
            for (u32 i = 0; i < e->change_count && ok; i++) {
                Change *c = &e->changes[i];
                if (c->is_dir || !c->remove) continue;
                OS_Remove(Str8PathJoin(e->arena, root, c->path));
            }
            for (u32 i = 0; i < e->change_count && ok; i++) {
                Change *c = &e->changes[i];
                if (c->is_dir && c->remove) OS_Remove(Str8PathJoin(e->arena, root, c->path));
            }
            for (u32 i = 0; i < e->change_count && ok; i++)
                if (!e->changes[i].is_dir && e->changes[i].remove) remove_empty_dirs(e, e->changes[i].path);
        }
        if (ok && undo) {
            OutStr(undo, OutString(&dirs_back));
            OutStr(undo, OutString(&files_back));
            OutStr(undo, OutString(&rm_back));
        }
        ArenaRelease(dirs_back.arena); ArenaRelease(files_back.arena); ArenaRelease(rm_back.arena);
    }
    if (!ok && message) OutStr(message, e->error.size ? e->error : Str8Lit("the operation could not be done"));
    if (ok && now) OutStr(now, e->now);
    ArenaRelease(e->arena);
    return ok;
}
