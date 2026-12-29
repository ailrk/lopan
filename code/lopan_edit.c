#include "code.h"
#include <string.h>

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
 * Nothing here knows a language, but for what a module may be called
 * (name_importable): a definition is the lines its node covers, and a name
 * is where the frontend said it is written. Moving a
 * function does not add the import its new neighbours would need; the map
 * shows what broke.
 */

#define NONE NODE_NONE

typedef struct {
    String8 path, text;
    b32 remove, is_dir;

    String8 expect; /* put, del: what must be there now for it to be done: a hash of its bytes, or `-` for nothing */
    u32 mode;       /* who may read, write and run the file written (0755); 0: as the file there has it, or the usual */
    String8 from; /* the file it is written in the place of (moved, renamed): the folders made for it are as its are */
    String8 to;   /* removed: the file written in its place */

    /* what was there before, read just before writing: for the undo, and to put back if the writing fails */
    OS_Kind was;    /* OS_Kind_None: nothing was there */
    u32 was_mode;   /* its permission bits, a file's or a directory's */
    String8 before; /* a file's bytes */
    b32 written;    /* this change was made on disk */
    b32 done;       /* it was made already, by the same edit asked before and broken off (done_before) */
} Change;

/* a directory made for this edit: taken away again if the edit fails, and closed to its owner too, if the one it
 * stands for was, once all is written */
typedef struct MadeDir MadeDir;
struct MadeDir {
    MadeDir *next; /* the one made before it, never one inside it */
    String8 full;
    u32 closed; /* the mode it gets at the end; 0: it has it */
};

typedef struct {
    Project *p;
    Index *ix;
    Arena *arena;
    Change *changes; /* the files the operation writes, grown as needed */
    u32 change_count, change_cap;
    MadeDir *made; /* the last first */
    String8 error;
    String8 now;  /* id of what the operation made or moved, to select */
    u32 rewrites; /* places where an import or a module's name was written again */
    /* files whose imports still say the old name of what was moved */
    String8 *stale;
    u32 stale_count;
    String8 unimportable; /* the new name, if they do because their language can't import it */
} Edit;

internal b32 fail(Edit *e, char const *fmt, String8 a) {
    if (!e->error.size)
        e->error = Str8F(e->arena, fmt, Str8Expand(a));
    return b_false;
}

internal b32 is_kind(Node *n, char const *k) {
    return Str8Match(n->kind, Str8C(k));
}

internal u32 file_of(Index *ix, u32 at) {
    for (; at != NONE; at = ix->nodes[at].parent) {
        if (is_kind(&ix->nodes[at], "file"))
            return at;
        if (is_kind(&ix->nodes[at], "dir"))
            return NONE;
    }
    return NONE;
}

/* a file's text as this edit sees it: changed already, or as on disk */
internal String8 text_of(Edit *e, String8 path) {
    for (u32 i = e->change_count; i-- > 0;)
        if (Str8Match(e->changes[i].path, path))
            return e->changes[i].remove ? Str8(0, 0) : e->changes[i].text;
    return Code_Text(e->p, path);
}

internal b32 change(Edit *e, String8 path, String8 text, b32 remove, b32 is_dir) {
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        if (Str8Match(c->path, path) && c->is_dir == is_dir) {
            c->text = text;
            c->remove = remove;
            return b_true;
        }
    }
    if (e->change_count == e->change_cap) {
        u32 cap = e->change_cap ? e->change_cap * 2 : 64;
        Change *grown = PushArrayNoZero(e->arena, Change, cap);
        if (e->change_count)
            MemCopy(grown, e->changes, sizeof(Change) * e->change_count);
        e->changes = grown;
        e->change_cap = cap;
    }
    Change *c = &e->changes[e->change_count++];
    MemZero(c, sizeof(*c));
    c->path = Str8Copy(e->arena, path);
    c->text = text;
    c->remove = remove;
    c->is_dir = is_dir;
    return b_true;
}

/* A file written in the place of another (moved, renamed): it may be read,
 * written and run by whom the other could. A script moved still runs. */
internal b32 change_moved(Edit *e, String8 from, String8 to, String8 text) {
    if (!change(e, to, text, b_false, b_false))
        return b_false;
    ArenaTemp scratch = ScratchGet(&e->arena, 1);
    OS_Stat was = OS_StatPath(Str8PathJoin(scratch.arena, Code_Root(e->p), from));
    ScratchRelease(scratch);
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        if (Str8Match(c->path, to) && !c->is_dir) {
            c->mode = was.mode;
            c->from = Str8Copy(e->arena, from);
        }
        if (Str8Match(c->path, from) && c->remove && !c->is_dir)
            c->to = Str8Copy(e->arena, to);
    }
    return b_true;
}

/* ---- lines ---- */

typedef struct {
    String8 text;
    u32 *at;
    u32 count;
} Lines;

internal Lines lines_of(Arena *arena, String8 text) {
    Lines l = { 0 };
    l.text = text;
    u32 n = 0;
    for (usize i = 0; i < text.size; i++)
        if (text.str[i] == '\n')
            n++;
    if (text.size && text.str[text.size - 1] != '\n')
        n++;
    l.at = PushArrayNoZero(arena, u32, n + 2);
    l.count = n;
    u32 k = 0;
    l.at[k++] = 0;
    for (usize i = 0; i < text.size && k <= n; i++)
        if (text.str[i] == '\n')
            l.at[k++] = (u32)i + 1;
    while (k <= n + 1)
        l.at[k++] = (u32)text.size;
    return l;
}

/* lines a..b, 1-based inclusive, with their line ends */
internal String8 lines_get(Lines *l, u32 a, u32 b) {
    if (a < 1)
        a = 1;
    if (b > l->count)
        b = l->count;
    if (a > b)
        return Str8(0, 0);
    return Str8Substr(l->text, l->at[a - 1], l->at[b]);
}

internal b32 line_blank(Lines *l, u32 n) {
    if (n < 1 || n > l->count)
        return b_true;
    String8 s = lines_get(l, n, n);
    for (usize i = 0; i < s.size; i++)
        if (s.str[i] != ' ' && s.str[i] != '\t' && s.str[i] != '\n' && s.str[i] != '\r')
            return b_false;
    return b_true;
}

internal String8 with_newline(Arena *arena, String8 s) {
    if (!s.size || s.str[s.size - 1] == '\n')
        return s;
    return Str8Cat2(arena, s, Str8Lit("\n"));
}

/* the text without lines a..b; one of the blank lines around the hole goes too */
internal String8 cut_lines(Arena *arena, String8 text, u32 a, u32 b) {
    Lines l = lines_of(arena, text);
    if (line_blank(&l, a - 1) && line_blank(&l, b + 1)) {
        if (b < l.count)
            b++;
        else if (a > 1)
            a--;
    }
    return Str8Cat2(arena, lines_get(&l, 1, a - 1), lines_get(&l, b + 1, l.count));
}

/* the text with `piece` after line `after` (0: at the top), a blank line on each side that touches code */
internal String8 paste_lines(Arena *arena, String8 text, u32 after, String8 piece) {
    text = with_newline(arena, text);
    Lines l = lines_of(arena, text);
    if (after > l.count)
        after = l.count;
    piece = with_newline(arena, piece);
    String8 before = lines_get(&l, 1, after), rest = lines_get(&l, after + 1, l.count);
    b32 gap_before = after >= 1 && !line_blank(&l, after);
    b32 gap_after = after < l.count && !line_blank(&l, after + 1);
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutStr(&o, before);
    if (gap_before)
        OutStr(&o, Str8Lit("\n"));
    OutStr(&o, piece);
    if (gap_after)
        OutStr(&o, Str8Lit("\n"));
    OutStr(&o, rest);
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* ---- fields ---- */

internal b32 good_path(String8 p) {
    if (!p.size || p.str[0] == '/' || p.str[p.size - 1] == '/')
        return b_false;
    String8 rest = p;
    while (rest.size) {
        String8 part = Str8Eat(&rest, '/');
        if (!part.size || Str8Match(part, Str8Lit(".")) || Str8Match(part, Str8Lit("..")) ||
            Str8Match(part, Str8Lit(".git")))
            return b_false;
    }
    for (usize i = 0; i < p.size; i++)
        if (p.str[i] < 0x20)
            return b_false;
    return b_true;
}

internal b32 exists_on_disk(Edit *e, String8 path) {
    ArenaTemp scratch = ScratchGet(&e->arena, 1);
    b32 yes = OS_StatPath(Str8PathJoin(scratch.arena, Code_Root(e->p), path)).kind != OS_Kind_None;
    ScratchRelease(scratch);
    return yes;
}

internal u32 node_checked(Edit *e, String8 id, String8 hash) {
    u32 at = Idx_Find(e->ix, id);
    if (at == NONE) {
        fail(e, "no node %.*s", id);
        return NONE;
    }
    /* a group is a box on the map, not something in the files */
    if (is_kind(&e->ix->nodes[at], "group")) {
        fail(e, "%.*s is a group: it is only on the map", id);
        return NONE;
    }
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
        if (exists_on_disk(e, dest))
            return fail(e, "%.*s is already there", dest);
        ArenaTemp scratch = ScratchGet(&e->arena, 1);
        String8 text = n->line1 ? Code_Text(e->p, n->id)
                                : OS_FileRead(e->arena, Str8PathJoin(scratch.arena, Code_Root(e->p), n->id));
        ScratchRelease(scratch);
        return change(e, n->id, Str8(0, 0), b_true, b_false) && change_moved(e, n->id, dest, text);
    }
    if (!is_kind(n, "dir"))
        return b_true;
    for (u32 c = n->first_child; c != NONE; c = ix->nodes[c].next_sibling)
        if (!move_tree(e, c, from, to))
            return b_false;
    return change(e, n->id, Str8(0, 0), b_true, b_true);
}

/* ---- imports follow a file that moves ---- */

internal String8 path_dir(String8 p) {
    String8 d = Str8PathDir(p);
    return Str8Match(d, Str8Lit(".")) ? Str8(0, 0) : d;
}

internal String8 path_no_ext(String8 p) {
    for (usize i = p.size; i-- > 0;) {
        if (p.str[i] == '/')
            break;
        if (p.str[i] == '.')
            return i && p.str[i - 1] != '/' ? Str8Prefix(p, i) : p;
    }
    return p;
}

/* how to write `to` from inside the directory `dir` */
internal String8 path_between(Arena *arena, String8 dir, String8 to) {
    usize same = 0, i = 0;
    for (;; i++) {
        b32 de = i == dir.size, te = i == to.size;
        if ((de || dir.str[i] == '/') && (te || to.str[i] == '/'))
            same = i;
        if (de || te || dir.str[i] != to.str[i])
            break;
    }
    if (!dir.size)
        same = 0;
    u32 ups = 0;
    if (dir.size > same) {
        ups = 1;
        for (usize k = same + 1; k < dir.size; k++)
            if (dir.str[k] == '/')
                ups++;
    }
    String8 rest = same < to.size ? Str8Skip(to, same ? same + 1 : 0) : Str8(0, 0);
    u8 *out = (u8 *)ArenaPushAlignedNoZero(arena, ups * 3 + rest.size + 1, 1);
    usize n = 0;
    for (u32 k = 0; k < ups; k++) {
        out[n++] = '.';
        out[n++] = '.';
        out[n++] = '/';
    }
    MemCopy(out + n, rest.str, rest.size);
    n += rest.size;
    if (n && out[n - 1] == '/')
        n--;
    if (!n)
        return Str8Lit(".");
    return Str8(out, n);
}

internal String8 moved_path(Edit *e, String8 path, String8 from, String8 to) {
    if (Str8Match(path, from))
        return to;
    if (path.size > from.size && Str8HasPrefix(path, from) && path.str[from.size] == '/')
        return Str8Cat2(e->arena, to, Str8Skip(path, from.size));
    return path;
}

/* a file as an import may name it: 0 whole, 1 without its type, 2 by its directory */
internal String8 stem_of(String8 path, u32 form) {
    return form == 0 ? path : form == 1 ? path_no_ext(path) : path_dir(path);
}

internal b32 word_char(u8 c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
           c == '\'' || c >= 0x80;
}

internal String8 dotted(Arena *arena, String8 path) {
    String8 out = Str8Copy(arena, path);
    for (usize i = 0; i < out.size; i++)
        if (out.str[i] == '/')
            out.str[i] = '.';
    return out;
}

internal b32 has_word(String8 text, String8 old) {
    if (!old.size)
        return b_false;
    for (usize i = 0; i + old.size <= text.size; i++) {
        if (text.str[i] != old.str[0] || (i && word_char(text.str[i - 1])))
            continue;
        if (memcmp(text.str + i, old.str, old.size) != 0)
            continue;
        if (i + old.size == text.size || !word_char(text.str[i + old.size]))
            return b_true;
    }
    return b_false;
}

/* every `old` standing as a word of its own becomes `fresh` */
/* After a module's name, `.x` is something of the module (App.Types.area);
 * `.Other` is too, unless App.Types.Other is a module itself. `modules`:
 * every name a file of the project could have as a module, each ending in a dot. */
internal b32 word_ends(String8 text, usize at, String8 old, String8 modules) {
    if (at >= text.size || !word_char(text.str[at]))
        return b_true;
    if (text.str[at] != '.' || !modules.size)
        return b_false;
    if (at + 1 >= text.size)
        return b_true;
    u8 c = text.str[at + 1];
    if (c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == ')')
        return b_true; /* the end of a sentence */
    if ((c >= 'a' && c <= 'z') || c == '_')
        return b_true;
    if (!(c >= 'A' && c <= 'Z'))
        return b_false;
    usize end = at + 1;
    while (end < text.size && word_char(text.str[end]) && text.str[end] != '.')
        end++;
    /* old.Seg. somewhere in the list: a module of its own, or the way to one */
    usize need = old.size + (end - at) + 1;
    for (usize i = 0; i + need <= modules.size; i++) {
        if (i && modules.str[i - 1] != '\n')
            continue;
        if (memcmp(modules.str + i, old.str, old.size) != 0)
            continue;
        if (memcmp(modules.str + i + old.size, text.str + at, end - at) != 0)
            continue;
        if (modules.str[i + need - 1] == '.')
            return b_false;
    }
    return b_true;
}

internal String8 replace_words(Arena *arena, String8 text, String8 old, String8 fresh, String8 modules, u32 *count) {
    if (!old.size)
        return text;
    /* most files do not say it at all: look before making anything */
    usize first = STR8_NOT_FOUND;
    for (usize i = 0; i + old.size <= text.size; i++) {
        u8 *hit = (u8 *)memchr(text.str + i, old.str[0], text.size - old.size - i + 1);
        if (!hit)
            break;
        i = (usize)(hit - text.str);
        if (memcmp(hit, old.str, old.size) == 0) {
            first = i;
            break;
        }
    }
    if (first == STR8_NOT_FOUND)
        return text;
    Out o = OutMake();
    usize from = 0;
    for (usize i = first; i + old.size <= text.size; i++) {
        if (text.str[i] != old.str[0] || (i && word_char(text.str[i - 1])))
            continue;
        if (!Str8Match(Str8Substr(text, i, i + old.size), old))
            continue;
        if (!word_ends(text, i + old.size, old, modules))
            continue;
        OutStr(&o, Str8Substr(text, from, i));
        OutStr(&o, fresh);
        from = i + old.size;
        i = from - 1;
        (*count)++;
    }
    OutStr(&o, Str8Skip(text, from));
    String8 out = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return out;
}

/* a module that moved: the file it is in now, and its name before and after */
typedef struct {
    String8 file, old, fresh;
} Renamed;

/* what fixing the imports of one move finds on its way */
typedef struct {
    Renamed *renamed;
    u32 renamed_count;
    /* where module names start from: hs/ for hs/App/Types.hs called App.Types; one a file at most */
    String8 *roots;
    u32 root_count;
    /* files that go on calling a module by its old name (import util2 as util), and that name */
    Renamed *aliased; /* .file, .old */
    u32 aliased_count;
} ImportFix;

internal b32 renamed_has(ImportFix *fx, String8 file) {
    for (u32 k = 0; k < fx->renamed_count; k++)
        if (Str8Match(fx->renamed[k].file, file))
            return b_true;
    return b_false;
}

internal void renamed_add(ImportFix *fx, String8 file, String8 old, String8 fresh) {
    Renamed *r = &fx->renamed[fx->renamed_count++];
    r->file = file;
    r->old = old;
    r->fresh = fresh;
}

internal void root_add(ImportFix *fx, String8 root) {
    for (u32 k = 0; k < fx->root_count; k++)
        if (Str8Match(fx->roots[k], root))
            return;
    fx->roots[fx->root_count++] = root;
}

/* Where on its line an import's target is written, and how: as a path
 * after a quote or <, or else as a module name (the path with dots), a
 * whole word. STR8_NOT_FOUND if it is neither */
internal usize import_find(Edit *e, String8 line, String8 target, String8 *written, b32 *module) {
    *module = b_false;
    *written = target;
    for (usize k = 1; k + target.size <= line.size; k++) {
        u8 c = line.str[k - 1];
        if ((c == '"' || c == '\'' || c == '<') && Str8Match(Str8Substr(line, k, k + target.size), target))
            return k;
    }
    String8 name = dotted(e->arena, target);
    *written = name;
    for (usize k = 1; k + name.size <= line.size; k++) {
        if (word_char(line.str[k - 1]) || !Str8Match(Str8Substr(line, k, k + name.size), name))
            continue;
        if (k + name.size < line.size && word_char(line.str[k + name.size]))
            continue;
        *module = b_true;
        return k;
    }
    return STR8_NOT_FOUND;
}

/* `stem` is `tail`, or ends with /`tail`: the tail names it from some root */
internal b32 named_from_root(String8 stem, String8 tail) {
    if (Str8Match(stem, tail))
        return b_true;
    return stem.size > tail.size && stem.str[stem.size - tail.size - 1] == '/' &&
           Str8Match(Str8Suffix(stem, tail.size), tail);
}

/* What an import should say once the move is made, as a path (empty: leave
 * it). The imported file is tried in the forms an import may name it by
 * (stem_of); the import names it either from beside the importer, or from
 * a root. importer1 and imported1 are where the two files are afterwards */
internal String8 import_fresh(Edit *e, ImportFix *fx, ProjImport *im, String8 importer1, String8 imported1,
                              b32 imported_moved, b32 module) {
    String8 t = im->target;
    String8 near = module ? Str8(0, 0) : Str8PathResolve(e->arena, path_dir(im->from), t);
    for (u32 form = 0; form < 3; form++) {
        String8 stem = stem_of(im->to, form);
        if (!stem.size)
            continue;
        /* a file renamed away from speaking for its directory is named itself */
        u32 form1 = form;
        if (form == 2 && !Str8Match(path_no_ext(Str8PathBase(im->to)), path_no_ext(Str8PathBase(imported1))))
            form1 = 1;
        String8 stem1 = stem_of(imported1, form1);
        if (near.size && Str8Match(near, stem)) {
            /* from beside the importer */
            String8 fresh = path_between(e->arena, path_dir(importer1), stem1);
            b32 dot = t.str[0] == '.';
            if (dot && !Str8HasPrefix(fresh, Str8Lit("../")))
                fresh = Str8Cat2(e->arena, Str8Lit("./"), fresh);
            return fresh;
        }
        if (imported_moved && named_from_root(stem, t)) {
            /* from a root: src/ + base/x.h. Still under that root, it is named from there */
            String8 root = Str8Prefix(stem, stem.size - t.size);
            if (module && form == 1)
                root_add(fx, root);
            if (Str8HasPrefix(stem1, root) && stem1.size > root.size)
                return Str8Skip(stem1, root.size);
            return Str8(0, 0);
        }
    }
    return Str8(0, 0);
}

internal b32 is_python(String8 path) {
    String8 ext = Str8Skip(path, path_no_ext(path).size);
    return Str8Match(ext, Str8Lit(".py")) || Str8Match(ext, Str8Lit(".pyi"));
}

/* Can a file of the importer's language name the module at this path, without its type (my-util: not in Python)? Where that isn't plain, yes: some
 * languages take any name (Lua's require "my-util"), some have a way to quote one */
internal b32 name_importable(String8 importer, String8 path) {
    static char const *const python_words[] = {
        "False", "None",     "True",  "and",    "as",   "assert", "async",  "await",    "break",
        "class", "continue", "def",   "del",    "elif", "else",   "except", "finally",  "for",
        "from",  "global",   "if",    "import", "in",   "is",     "lambda", "nonlocal", "not",
        "or",    "pass",     "raise", "return", "try",  "while",  "with",   "yield",
    };
    String8 ext = Str8Skip(importer, path_no_ext(importer).size);
    b32 python = is_python(importer);
    b32 haskell = Str8Match(ext, Str8Lit(".hs")) || Str8Match(ext, Str8Lit(".lhs"));
    if (!python && !haskell && !Str8Match(ext, Str8Lit(".java")))
        return b_true;
    while (path.size) {
        String8 part = Str8Eat(&path, '/');
        if (!part.size || (part.str[0] >= '0' && part.str[0] <= '9') ||
            (haskell && part.str[0] < 0x80 && !(part.str[0] >= 'A' && part.str[0] <= 'Z')))
            return b_false;
        for (usize i = 0; i < part.size; i++)
            if (!word_char(part.str[i]) || part.str[i] == '.' || (part.str[i] == '\'' && !haskell))
                return b_false;
        for (u32 k = 0; python && k < ArrayCount(python_words); k++)
            if (Str8Match(part, Str8C(python_words[k])))
                return b_false;
    }
    return b_true;
}

/* an import in `file` still says the old name; `unimportable`: the new one, if that is why */
internal void stale_add(Edit *e, String8 file, String8 unimportable) {
    if (unimportable.size)
        e->unimportable = unimportable;
    for (u32 k = 0; k < e->stale_count; k++)
        if (Str8Match(e->stale[k], file))
            return;
    e->stale[e->stale_count++] = file;
}

/* does the line say `name`, whole, whatever dots stand beside it (.util, pkg.util)? */
internal b32 says_name(String8 line, String8 name) {
    for (usize i = 0; name.size && i + name.size <= line.size; i++) {
        u8 before = i ? line.str[i - 1] : ' ', after = i + name.size < line.size ? line.str[i + name.size] : ' ';
        if (Str8Match(Str8Substr(line, i, i + name.size), name) && (before == '.' || !word_char(before)) &&
            (after == '.' || !word_char(after)))
            return b_true;
    }
    return b_false;
}

/* An import that isn't rewritten, though the file it means has gone from under it: in Python one of a name out of a
 * package (from pkg import util), or any whose name can't be written now */
internal void stale_if_python(Edit *e, ProjImport *im, String8 line, String8 from, String8 to) {
    if (!is_python(im->from))
        return;
    String8 name = path_no_ext(Str8PathBase(from));
    /* what is new in its path: a folder it is in now may be what can't be named */
    usize same = 0;
    for (usize i = 0; i < from.size && i < to.size && from.str[i] == to.str[i]; i++)
        if (to.str[i] == '/')
            same = i + 1;
    String8 fresh = path_no_ext(Str8Skip(to, same));
    b32 its_package = Str8Match(path_no_ext(Str8PathBase(im->to)), Str8Lit("__init__")) &&
                      Str8Match(path_dir(im->to), path_dir(from));
    b32 it = Str8Match(im->to, from) || Str8HasPrefix(im->to, Str8Cat2(e->arena, from, Str8Lit("/")));
    line = Str8Prefix(line, Min(line.size, Str8FindByte(line, '#')));
    while (its_package && line.size && !Str8HasPrefix(line, Str8Lit("import")))
        line = Str8Skip(line, 1); /* what comes out of it, not where from */
    if ((it || its_package) && says_name(line, name))
        stale_add(e, moved_path(e, im->from, from, to),
                  name_importable(im->from, fresh) ? Str8(0, 0) : dotted(e->arena, fresh));
}

/* a file as Python imports it: a package goes by its folder */
internal String8 python_stem(String8 path) {
    String8 stem = path_no_ext(path);
    return Str8Match(Str8PathBase(stem), Str8Lit("__init__")) ? path_dir(stem) : stem;
}

/* where a relative import leads, written in `file`: a dot (here /) is its folder, each further one the folder above */
internal String8 relative_stem(Edit *e, String8 target, String8 file) {
    String8 base = path_dir(file);
    usize dots = 0;
    for (; dots < target.size && target.str[dots] == '/'; dots++)
        base = dots ? path_dir(base) : base;
    String8 rest = Str8Skip(target, dots);
    return !rest.size ? base : !base.size ? rest : Str8Cat3(e->arena, base, Str8Lit("/"), rest);
}

/* A relative import of Python (from .util import f, from ..core.types import T) once the move is made, as im->target
 * is: dots as slashes. As it was, if it still leads there; empty if it is not known to have led there, or none can */
internal String8 relative_fresh(Edit *e, ProjImport *im, String8 importer1, String8 imported1) {
    String8 stem = python_stem(imported1), dots = Str8Lit("/");
    if (!Str8Match(relative_stem(e, im->target, im->from), python_stem(im->to)))
        return Str8(0, 0);
    if (Str8Match(relative_stem(e, im->target, importer1), stem))
        return im->target;
    for (String8 base = path_dir(importer1); base.size; base = path_dir(base)) {
        if (Str8Match(stem, base))
            return dots;
        if (stem.size > base.size && Str8HasPrefix(stem, base) && stem.str[base.size] == '/')
            return Str8Cat2(e->arena, dots, Str8Skip(stem, base.size + 1));
        dots = Str8Cat2(e->arena, dots, Str8Lit("/"));
    }
    return Str8(0, 0);
}

/* ---- a module under its old name (Python) ----
 * import util, and util.f() further down: the import alone can't say util2.
 * import util2 as util changes one line, and what stands below it holds */

internal b32 py_char(u8 c) {
    return word_char(c) && c != '.' && c != '\'';
}

/* past spaces, lines that go on (\\), and in brackets line ends and comments */
internal usize py_skip(String8 text, usize at, b32 brackets) {
    for (; at < text.size; at++) {
        u8 c = text.str[at];
        if (c == '\\' && at + 1 < text.size && (text.str[at + 1] == '\n' || text.str[at + 1] == '\r'))
            continue;
        b32 end = c == '\n' || c == '\r';
        if (end && at && !brackets && text.str[at - 1] != '\\' && text.str[at - 1] != '\r')
            break;
        if (c == '#' && brackets)
            while (at + 1 < text.size && text.str[at + 1] != '\n')
                at++;
        else if (c != ' ' && c != '\t' && !end)
            break;
    }
    return at;
}

/* the word at `at` (with dots: a module's), `end` past it */
internal String8 py_word(String8 text, usize at, b32 dots, usize *end) {
    usize to = at;
    while (to < text.size && (py_char(text.str[to]) || (dots && text.str[to] == '.')))
        to++;
    *end = to;
    return Str8Substr(text, at, to);
}

/* the name given with `as` after `at`, and where that ends; empty, and `at`, if none is */
internal String8 py_alias(String8 text, usize at, b32 brackets, usize *end) {
    usize to;
    *end = at;
    if (!Str8Match(py_word(text, py_skip(text, at, brackets), b_false, &to), Str8Lit("as")))
        return Str8(0, 0);
    String8 alias = py_word(text, py_skip(text, to, brackets), b_false, &to);
    if (alias.size)
        *end = to;
    return alias;
}

/* is the module at `at` of a line imported whole (import os, util), not names out of it (from util import f)? */
internal b32 py_imports_whole(String8 line, usize at) {
    b32 whole = b_false;
    for (usize i = 0, end; i < at; i = Max(end, i + 1)) {
        String8 word = py_word(line, i, b_false, &end);
        if (Str8Match(word, Str8Lit("import")))
            whole = b_true;
        else if (Str8Match(word, Str8Lit("from")))
            whole = b_false;
    }
    return whole;
}

/* what an import says that gives `fresh` the name the file calls it by */
internal String8 py_as(Edit *e, String8 fresh, String8 called) {
    return Str8Match(fresh, called) ? fresh : Str8Cat3(e->arena, fresh, Str8Lit(" as "), called);
}

/* from PACKAGE import a, b as c: where the package stands, how many names, and the one looked for */
typedef struct {
    usize from0, pack0, pack1, name0, name1; /* name1: past its `as` */
    b32 brackets;
    u32 count;
    String8 called; /* what the file calls it; empty: it isn't there */
} PyFrom;

internal PyFrom py_from(String8 text, usize at, String8 package, String8 name) {
    PyFrom f = { 0 };
    usize stop = at, end;
    while (stop < text.size && text.str[stop] != '\n')
        stop++;
    for (; at < stop; at = Max(end, at + 1)) {
        if (!Str8Match(py_word(text, at, b_false, &end), Str8Lit("from")))
            continue;
        f.from0 = at;
        f.pack0 = py_skip(text, end, b_false);
        if (Str8Match(py_word(text, f.pack0, b_true, &f.pack1), package))
            break;
    }
    if (at >= stop || !Str8Match(py_word(text, py_skip(text, f.pack1, b_false), b_false, &end), Str8Lit("import")))
        return f;
    at = py_skip(text, end, b_false);
    b32 brackets = f.brackets = at < text.size && text.str[at] == '(';
    for (at += brackets;; at = end + 1) {
        at = py_skip(text, at, brackets);
        String8 one = py_word(text, at, b_false, &end), alias;
        if (!one.size)
            break;
        f.count++;
        usize one0 = at;
        alias = py_alias(text, end, brackets, &end);
        if (Str8Match(one, name) && !f.called.size) {
            f.name0 = one0;
            f.name1 = end;
            f.called = alias.size ? alias : one;
        }
        end = py_skip(text, end, brackets);
        if (end >= text.size || text.str[end] != ',')
            break;
    }
    return f;
}

/* does an import in this text give that name (from .util import util, from . import core as util)? */
internal b32 py_import_gives(String8 text, String8 name) {
    for (usize i = 0, end; i < text.size; i = Max(end, i + 1)) {
        end = i;
        if (text.str[i] == '#')
            while (end < text.size && text.str[end] != '\n')
                end++;
        if (!py_char(text.str[i]) || !Str8Match(py_word(text, i, b_false, &end), Str8Lit("import")))
            continue;
        usize at = py_skip(text, end, b_false), past;
        b32 brackets = at < text.size && text.str[at] == '(';
        for (at += brackets;; at = past + 1) {
            String8 one = py_word(text, py_skip(text, at, brackets), b_true, &past);
            String8 alias = one.size ? py_alias(text, past, brackets, &past) : one;
            if (one.size && Str8Match(alias.size ? alias : one, name))
                return b_true;
            past = py_skip(text, past, brackets);
            if (!one.size || past >= text.size || text.str[past] != ',')
                break;
        }
    }
    return b_false;
}

/* Does a package's own text give something that name in another way (util = ...)? Then that may be
 * what is imported from it */
internal b32 py_gives(String8 text, String8 name) {
    for (usize i = 0, end; i + name.size <= text.size; i = Max(end, i + 1)) {
        u8 c = text.str[i], before = i ? text.str[i - 1] : ' ';
        end = i;
        if (c == '#')
            while (end < text.size && text.str[end] != '\n')
                end++;
        if (!py_char(c) || !Str8Match(py_word(text, i, b_false, &end), name))
            continue;
        u8 after = end < text.size ? text.str[end] : ' ';
        usize past;
        b32 other = py_alias(text, end, b_false, &past).size != 0; /* import util as u gives u */
        if (before != '.' && before != '"' && before != '\'' && after != '.' && !other)
            return b_true;
    }
    return b_false;
}

/* from pkg import util, and pkg/util.py is somewhere else or called something else. What can't be written on that one
 * line is left, and said */
internal b32 fix_from_package(Edit *e, ImportFix *fx, ProjImport *im, String8 file, String8 from, String8 to) {
    u32 at_node = Idx_Find(e->ix, from);
    b32 dir = at_node != NONE && is_kind(&e->ix->nodes[at_node], "dir");
    String8 name = Str8PathBase(from), name1 = Str8PathBase(to);
    if (!dir) {
        name = path_no_ext(name);
        name1 = path_no_ext(name1);
    }
    if (!is_python(im->from) || !Str8Match(path_dir(im->to), path_dir(from)))
        return b_true;
    String8 text = text_of(e, file);
    Lines l = lines_of(e->arena, text);
    if (!im->line || im->line > l.count)
        return b_true;
    usize line_at = (usize)(lines_get(&l, im->line, im->line).str - text.str);
    PyFrom f = py_from(text, line_at, dotted(e->arena, im->target), name);
    if (!f.called.size)
        return b_true;

    /* one that the package makes itself, or imports: there it was mended, and here it holds */
    b32 own = Str8Match(im->to, im->from);
    b32 can = name_importable(im->from, name1);
    if (can && !own && py_import_gives(text_of(e, im->to), name))
        return b_true;

    String8 package = Str8Substr(text, f.pack0, f.pack1), dir1 = path_dir(to);
    b32 to_root = !dir1.size && path_dir(from).size && f.count == 1 && !f.brackets;
    if (can && to_root) { /* out of any package: import util */
        String8 whole = Str8Cat2(e->arena, Str8Lit("import "), py_as(e, name1, f.called));
        e->rewrites++;
        return change(e, file, Str8Cat3(e->arena, Str8Prefix(text, f.from0), whole, Str8Skip(text, f.name1)), b_false,
                      b_false);
    }
    if (!Str8Match(dir1, path_dir(from))) {
        /* another package: the line can say so if that is all it imports */
        String8 init1 = Str8Cat2(e->arena, dir1, Str8Lit("/__init__.py")), fresh = { 0 };
        if (dir1.size && f.count == 1)
            fresh = im->target.str[0] == '/' ? relative_fresh(e, im, file, init1)
                                             : import_fresh(e, fx, im, file, init1, b_true, b_true);
        String8 names = fresh;
        while (names.size && names.str[0] == '/')
            names = Str8Skip(names, 1);
        can = can && fresh.size && name_importable(im->from, names);
        package = dotted(e->arena, fresh);
    }
    if (!can || (!own && py_gives(text_of(e, im->to), name))) {
        String8 whole =
            !dir1.size || Str8Match(dir1, path_dir(from)) ? name1 : Str8Cat3(e->arena, dir1, Str8Lit("/"), name1);
        stale_add(e, file, name_importable(im->from, whole) ? Str8(0, 0) : dotted(e->arena, whole));
        return b_true;
    }
    String8 out = Str8Cat3(e->arena, Str8Prefix(text, f.pack0), package, Str8Substr(text, f.pack1, f.name0));
    out = Str8Cat3(e->arena, out, py_as(e, name1, f.called), Str8Skip(text, f.name1));
    if (!change(e, file, out, b_false, b_false))
        return b_false;
    e->rewrites++;
    return b_true;
}

/* one import, rewritten in its file if the move changes what it should say. False if the file could not be changed */
internal b32 fix_one_import(Edit *e, ImportFix *fx, ProjImport *im, String8 from, String8 to) {
    String8 importer1 = moved_path(e, im->from, from, to);
    String8 imported1 = moved_path(e, im->to, from, to);
    b32 importer_moved = importer1.str != im->from.str;
    b32 imported_moved = imported1.str != im->to.str;
    String8 t = im->target;
    b32 package = Str8Match(path_no_ext(Str8PathBase(im->to)), Str8Lit("__init__")); /* what is in it may have moved */
    if ((!importer_moved && !imported_moved && !package) || !t.size)
        return b_true;

    if (!importer_moved && !imported_moved)
        return fix_from_package(e, fx, im, importer1, from, to);

    /* how it is written on its line */
    String8 text = text_of(e, importer1);
    Lines l = lines_of(e->arena, text);
    if (!im->line || im->line > l.count)
        return b_true;
    String8 line = lines_get(&l, im->line, im->line);
    String8 written;
    b32 module;
    usize at = import_find(e, line, t, &written, &module);
    if (at == STR8_NOT_FOUND) {
        stale_if_python(e, im, line, from, to);
        return b_true;
    }

    b32 relative = module && t.str[0] == '/' && is_python(im->from);
    String8 fresh = relative ? relative_fresh(e, im, importer1, imported1)
                             : import_fresh(e, fx, im, importer1, imported1, imported_moved, module);
    b32 led_there = relative && Str8Match(relative_stem(e, t, im->from), python_stem(im->to));
    if (!fresh.size && led_there) /* out of its top folder: no dots lead back */
        stale_add(e, importer1, Str8(0, 0));
    else if (!fresh.size)
        stale_if_python(e, im, line, from, to);
    if (!fresh.size || Str8Match(fresh, t))
        return b_true;
    if (module) {
        String8 names = fresh; /* (without the dots before them) */
        while (names.size && names.str[0] == '/')
            names = Str8Skip(names, 1);
        b32 importable = name_importable(im->from, names);
        fresh = dotted(e->arena, fresh);
        if (!importable) {
            stale_add(e, importer1, dotted(e->arena, names));
            return b_true;
        }
        if (!relative && !renamed_has(fx, imported1))
            renamed_add(fx, imported1, written, fresh);
    }
    usize off = (usize)(line.str - text.str) + at, past = off + written.size;
    /* import util, not from util import f; and pkg.util is written anew wherever it stands */
    if (module && !relative && is_python(im->from) && Str8FindByte(written, '.') == STR8_NOT_FOUND &&
        py_imports_whole(line, at)) {
        String8 alias = py_alias(text, past, b_false, &past), called = alias.size ? alias : written;
        fresh = py_as(e, fresh, called);
        fx->aliased[fx->aliased_count++] = (Renamed){ .file = importer1, .old = written };
    }
    String8 out = Str8Cat3(e->arena, Str8Prefix(text, off), fresh, Str8Skip(text, past));
    if (!change(e, importer1, out, b_false, b_false))
        return b_false;
    e->rewrites++;
    return b_true;
}

/* The root a moved module is named from, when nothing imports it: one the
 * imports showed, or else the one it calls itself by (its text has its
 * path from there, with dots). stem and stem1: its path without its type,
 * before and after; file1: where its text is now */
internal b32 module_root(Edit *e, ImportFix *fx, String8 stem, String8 stem1, String8 file1, String8 *root) {
    for (u32 k = 0; k < fx->root_count; k++)
        if (Str8HasPrefix(stem, fx->roots[k]) && Str8HasPrefix(stem1, fx->roots[k])) {
            *root = fx->roots[k];
            return b_true;
        }
    String8 text = text_of(e, file1);
    for (usize k = 0; k < stem.size; k++) {
        if (k && stem.str[k - 1] != '/')
            continue;
        String8 rest = Str8Skip(stem, k);
        if (Str8FindByte(rest, '/') == STR8_NOT_FOUND)
            break;
        if (has_word(text, dotted(e->arena, rest)) && Str8HasPrefix(stem1, Str8Prefix(stem, k))) {
            *root = Str8Prefix(stem, k);
            return b_true;
        }
    }
    return b_false;
}

/* a module that moved and that nothing imports has a name too */
internal void rename_unimported(Edit *e, ImportFix *fx, String8 from, String8 to) {
    for (u32 i = 0; i < e->ix->node_count; i++) {
        Node *n = &e->ix->nodes[i];
        if (!is_kind(n, "file") || !n->line1)
            continue;
        String8 file1 = moved_path(e, n->id, from, to);
        if (file1.str == n->id.str || renamed_has(fx, file1))
            continue;
        String8 stem = path_no_ext(n->id);
        String8 stem1 = path_no_ext(file1);
        String8 root = { 0 };
        if (!module_root(e, fx, stem, stem1, file1, &root))
            continue;
        if (stem1.size <= root.size || stem.size <= root.size)
            continue;
        String8 old = dotted(e->arena, Str8Skip(stem, root.size));
        String8 fresh = dotted(e->arena, Str8Skip(stem1, root.size));
        if (!Str8Match(old, fresh) && name_importable(file1, Str8Skip(stem1, root.size)))
            renamed_add(fx, file1, old, fresh);
    }
}

/* every module there could be: each file's path without its type, from
 * every directory on the way down, "A.B.\n" each. It tells
 * App.Types.Other the module from Other of App.Types. */
internal String8 all_modules(Edit *e) {
    Out mods = OutMake();
    Index *ix = e->ix;
    for (u32 i = 0; i < ix->node_count; i++) {
        if (!is_kind(&ix->nodes[i], "file"))
            continue;
        String8 name = dotted(e->arena, path_no_ext(ix->nodes[i].id));
        for (usize k = 0; k < name.size; k++) {
            if (k && name.str[k - 1] != '.')
                continue;
            OutStr(&mods, Str8Skip(name, k));
            OutStr(&mods, Str8Lit(".\n"));
        }
    }
    String8 modules = Str8Copy(e->arena, OutString(&mods));
    ArenaRelease(mods.arena);
    return modules;
}

/* Every other file that writes a renamed module's name out whole is told
 * it: a list of modules to build (a .cabal file), a comment. Only a name
 * with a dot in it: a bare word could be anything. */
internal b32 rename_everywhere(Edit *e, ImportFix *fx, String8 modules, String8 from, String8 to) {
    b32 any = b_false;
    for (u32 k = 0; k < fx->renamed_count && !any; k++)
        any = Str8FindByte(fx->renamed[k].old, '.') != STR8_NOT_FOUND;
    if (!any)
        return b_true;
    Index *ix = e->ix;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        if (!is_kind(n, "file") || !n->line1)
            continue;
        String8 path = moved_path(e, n->id, from, to);
        String8 text = text_of(e, path);
        if (!text.size || text.size > MB(1))
            continue;
        u32 total = 0;
        for (u32 k = 0; k < fx->renamed_count; k++) {
            Renamed *r = &fx->renamed[k];
            if (Str8FindByte(r->old, '.') == STR8_NOT_FOUND)
                continue;
            b32 under_old = b_false; /* import lib as pkg: there pkg.util is still what it was */
            for (u32 q = 0; q < fx->aliased_count && !under_old; q++) {
                Renamed *a = &fx->aliased[q];
                under_old = Str8Match(a->file, path) && Str8HasPrefix(r->old, a->old) && r->old.size > a->old.size &&
                            r->old.str[a->old.size] == '.';
            }
            if (under_old)
                continue;
            u32 hits = 0;
            String8 out = replace_words(e->arena, text, r->old, r->fresh, modules, &hits);
            if (hits) {
                text = out;
                total += hits;
            }
        }
        if (total && !change(e, path, text, b_false, b_false))
            return b_false;
        e->rewrites += total;
    }
    return b_true;
}

/* A package that imports out of itself (from . import util, in pkg/__init__.py): no import of another file, so not
 * among those */
internal b32 fix_own_package(Edit *e, ImportFix *fx, String8 from, String8 to) {
    String8 dir = path_dir(from);
    String8 init = dir.size ? Str8Cat2(e->arena, dir, Str8Lit("/__init__.py")) : Str8Lit("__init__.py");
    if (Idx_Find(e->ix, init) == NONE)
        return b_true;
    u32 count = lines_of(e->arena, text_of(e, init)).count;
    for (u32 line = 1; line <= count; line++) {
        ProjImport own = { .from = init, .to = init, .target = Str8Lit("/"), .line = line };
        if (!fix_from_package(e, fx, &own, init, from, to))
            return b_false;
    }
    return b_true;
}

/* `from` (a file, or a directory with all in it) is about to be at `to`.
 * An import that names a file of the project is rewritten to say where
 * the file now is, in the two ways imports are written:
 *   a path in quotes    "x.h", './lib/util', <base/x.h>: beside
 *                       the importer, or from some root the file's path
 *                       ends with (src/ + base/x.h);
 *   a module name       App.Types, pkg.util: always from a root. The file
 *                       that moved is told its own new name too
 *                       (module App.Types where). */
internal b32 fix_imports(Edit *e, String8 from, String8 to) {
    u32 count = 0;
    ProjImport *imps = Code_Imports(e->p, e->arena, &count);
    ImportFix fx = { 0 };
    fx.renamed = PushArrayNoZero(e->arena, Renamed, count + e->ix->node_count + 1);
    fx.roots = PushArrayNoZero(e->arena, String8, count + 1);
    e->stale = PushArrayNoZero(e->arena, String8, count + e->ix->node_count + 1);
    fx.aliased = PushArrayNoZero(e->arena, Renamed, count + 1);

    if (!fix_own_package(e, &fx, from, to))
        return b_false;
    for (u32 i = 0; i < count; i++)
        if (!fix_one_import(e, &fx, &imps[i], from, to))
            return b_false;
    rename_unimported(e, &fx, from, to);

    String8 modules = fx.renamed_count ? all_modules(e) : Str8(0, 0);
    /* the module that moved says its own name somewhere: module App.Types where */
    for (u32 k = 0; k < fx.renamed_count; k++) {
        Renamed *r = &fx.renamed[k];
        u32 n = 0;
        if (is_python(r->file) && Str8FindByte(r->old, '.') == STR8_NOT_FOUND)
            continue; /* Python's don't: util there is a name like any other */
        String8 out = replace_words(e->arena, text_of(e, r->file), r->old, r->fresh, modules, &n);
        if (n && !change(e, r->file, out, b_false, b_false))
            return b_false;
        e->rewrites += n;
    }
    return rename_everywhere(e, &fx, modules, from, to);
}

internal b32 remove_tree(Edit *e, u32 at) {
    Index *ix = e->ix;
    Node *n = &ix->nodes[at];
    if (is_kind(n, "file"))
        return change(e, n->id, Str8(0, 0), b_true, b_false);
    for (u32 c = n->first_child; c != NONE; c = ix->nodes[c].next_sibling)
        if (!remove_tree(e, c))
            return b_false;
    return change(e, n->id, Str8(0, 0), b_true, b_true);
}

/* the parent of a node, looking through the groups it is shown in */
internal u32 real_parent_of(Index *ix, u32 at) {
    u32 up = ix->nodes[at].parent;
    while (up != NONE && is_kind(&ix->nodes[up], "group"))
        up = ix->nodes[up].parent;
    return up;
}

/* the last line of a container's children that are not loose text */
internal u32 last_child_line(Index *ix, u32 container) {
    u32 last = 0;
    for (u32 k = ix->nodes[container].first_child; k != NONE; k = ix->nodes[k].next_sibling) {
        u32 l = is_kind(&ix->nodes[k], "group")  ? last_child_line(ix, k)
                : is_kind(&ix->nodes[k], "text") ? 0
                                                 : ix->nodes[k].line1;
        if (l > last)
            last = l;
    }
    return last;
}

/* the line of the container after which something new goes: after `after`,
 * else after its last child, else at its end (a file) or before its last line */
internal u32 landing_line(Edit *e, u32 container, u32 after, Lines *l) {
    Index *ix = e->ix;
    Node *c = &ix->nodes[container];
    if (after != NONE)
        return ix->nodes[after].line1;
    b32 is_file = is_kind(c, "file");
    if (is_file)
        return l->count;
    u32 last = last_child_line(ix, container);
    if (last)
        return last;
    return c->line1 > c->line0 ? c->line1 - 1 : c->line1;
}

internal b32 op_move(Edit *e, String8 id, String8 hash, String8 to_id, String8 after_id) {
    Index *ix = e->ix;
    u32 at = node_checked(e, id, hash);
    if (at == NONE)
        return b_false;
    u32 to = Idx_Find(ix, to_id);
    if (to == NONE)
        return fail(e, "no node %.*s to move into", to_id);
    /* into a group means into what the group is in */
    while (is_kind(&ix->nodes[to], "group") && ix->nodes[to].parent != NONE) {
        to = ix->nodes[to].parent;
        to_id = ix->nodes[to].id;
    }
    Node *n = &ix->nodes[at], *t = &ix->nodes[to];
    for (u32 a = to; a != NONE; a = ix->nodes[a].parent)
        if (a == at)
            return fail(e, "%.*s cannot move into itself", id);

    if (is_kind(n, "file") || is_kind(n, "dir")) {
        if (!is_kind(t, "dir"))
            return fail(e, "%.*s is not a directory", to_id);
        if (real_parent_of(ix, at) == to)
            return fail(e, "%.*s is already there", id);
        if (n->parent == NONE)
            return fail(e, "the project itself cannot be moved%.*s", Str8Lit(""));
        String8 dest = Str8Match(to_id, Str8Lit(".")) ? n->name : Str8Cat3(e->arena, to_id, Str8Lit("/"), n->name);
        if (exists_on_disk(e, dest))
            return fail(e, "%.*s is already there", dest);
        e->now = dest;
        return move_tree(e, at, n->id, dest) && fix_imports(e, n->id, dest);
    }

    /* lines of one file into a file, or into a definition */
    u32 src_file = file_of(ix, at), dst_file = file_of(ix, to);
    if (src_file == NONE)
        return fail(e, "%.*s is not in a file", id);
    if (dst_file == NONE)
        return fail(e, "%.*s is not a file or inside one", to_id);
    u32 after = NONE;
    if (after_id.size) {
        after = Idx_Find(ix, after_id);
        if (after == NONE || real_parent_of(ix, after) != to)
            return fail(e, "%.*s is not directly inside the target", after_id);
        if (after == at)
            return fail(e, "%.*s cannot go after itself", id);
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
        if (land >= n->line0 && land < n->line1)
            return fail(e, "%.*s cannot move into itself", id);
        if (land == n->line1 || land + 1 == n->line0)
            return fail(e, "%.*s is already there", id);
        String8 cut = cut_lines(e->arena, src_text, n->line0, n->line1);
        /* where the landing line is once the lines above it are gone */
        u32 removed = sl.count - lines_of(e->arena, cut).count;
        if (land > n->line1)
            land -= removed;
        return change(e, src_path, paste_lines(e->arena, cut, land, piece), b_false, b_false);
    }
    String8 dst_text = text_of(e, dst_path);
    Lines dl = lines_of(e->arena, dst_text);
    u32 land = landing_line(e, to, after, &dl);
    return change(e, src_path, cut_lines(e->arena, src_text, n->line0, n->line1), b_false, b_false) &&
           change(e, dst_path, paste_lines(e->arena, dst_text, land, piece), b_false, b_false);
}

internal b32 op_remove(Edit *e, String8 id, String8 hash) {
    Index *ix = e->ix;
    u32 at = node_checked(e, id, hash);
    if (at == NONE)
        return b_false;
    Node *n = &ix->nodes[at];
    if (n->parent == NONE)
        return fail(e, "the project itself cannot be removed%.*s", Str8Lit(""));
    if (is_kind(n, "file") || is_kind(n, "dir"))
        return remove_tree(e, at);
    u32 f = file_of(ix, at);
    if (f == NONE)
        return fail(e, "%.*s is not in a file", id);
    String8 path = ix->nodes[f].id;
    return change(e, path, cut_lines(e->arena, text_of(e, path), n->line0, n->line1), b_false, b_false);
}

internal b32 op_write(Edit *e, String8 id, String8 hash, String8 text) {
    Index *ix = e->ix;
    u32 at = node_checked(e, id, hash);
    if (at == NONE)
        return b_false;
    Node *n = &ix->nodes[at];
    if (is_kind(n, "dir"))
        return fail(e, "%.*s is a directory", id);
    u32 f = file_of(ix, at);
    if (f == NONE)
        return fail(e, "%.*s is not in a file", id);
    String8 path = ix->nodes[f].id;
    e->now = id;
    if (at == f)
        return change(e, path, text, b_false, b_false);
    String8 old = text_of(e, path);
    Lines l = lines_of(e->arena, old);
    String8 out = Str8Cat3(e->arena, lines_get(&l, 1, n->line0 - 1), with_newline(e->arena, text),
                           lines_get(&l, n->line1 + 1, l.count));
    return change(e, path, out, b_false, b_false);
}

internal b32 op_insert(Edit *e, String8 to_id, String8 after_id, String8 text) {
    Index *ix = e->ix;
    u32 to = Idx_Find(ix, to_id);
    if (to == NONE)
        return fail(e, "no node %.*s to insert into", to_id);
    while (is_kind(&ix->nodes[to], "group") && ix->nodes[to].parent != NONE)
        to = ix->nodes[to].parent;
    u32 f = file_of(ix, to);
    if (f == NONE)
        return fail(e, "%.*s is not a file or inside one", to_id);
    u32 after = NONE;
    if (after_id.size) {
        after = Idx_Find(ix, after_id);
        if (after == NONE || real_parent_of(ix, after) != to)
            return fail(e, "%.*s is not directly inside the target", after_id);
    }
    String8 path = ix->nodes[f].id, old = text_of(e, path);
    Lines l = lines_of(e->arena, old);
    e->now = path;
    return change(e, path, paste_lines(e->arena, old, landing_line(e, to, after, &l), text), b_false, b_false);
}

typedef struct {
    u32 line, col;
} Site;

internal int cmp_site(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Site const *x = a, *y = b;
    if (x->line != y->line)
        return x->line > y->line ? -1 : 1; /* last first: columns stay valid */
    return (x->col < y->col) - (x->col > y->col);
}

internal b32 name_char(u8 c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '\'' ||
           c >= 0x80;
}

internal b32 op_rename(Edit *e, String8 id, String8 hash, String8 name) {
    Index *ix = e->ix;
    u32 at = node_checked(e, id, hash);
    if (at == NONE)
        return b_false;
    Node *n = &ix->nodes[at];
    if (!name.size)
        return fail(e, "a name is needed%.*s", Str8Lit(""));
    b32 on_disk = is_kind(n, "file") || is_kind(n, "dir");
    for (usize i = 0; i < name.size; i++) {
        /* a file's name may have a space in it; at its ends it is a slip */
        b32 inside = i > 0 && i + 1 < name.size;
        if (name.str[i] < ' ' || name.str[i] == '/' || (name.str[i] == ' ' && !(on_disk && inside)))
            return fail(e, "%.*s is not a name", name);
    }
    if (Str8Match(name, n->name))
        return fail(e, "it is already called %.*s", name);

    if (on_disk) {
        if (n->parent == NONE)
            return fail(e, "the project itself cannot be renamed%.*s", Str8Lit(""));
        String8 up = Str8PathDir(n->id);
        String8 dest = up.size ? Str8Cat3(e->arena, up, Str8Lit("/"), name) : name;
        if (!good_path(dest))
            return fail(e, "%.*s is not a name", name);
        if (exists_on_disk(e, dest))
            return fail(e, "%.*s is already there", dest);
        e->now = dest;
        return move_tree(e, at, n->id, dest) && fix_imports(e, n->id, dest);
    }

    /* every place the name is written and was matched to this node */
    String8 old = n->name;
    if (!old.size)
        return fail(e, "%.*s has no name", id);
    u32 *files = PushArrayNoZero(e->arena, u32, ix->node_count + 1), file_count = 0; /* one a file at most */
    for (u32 i = 0; i < ix->ref_count; i++) {
        Ref *r = &ix->refs[i];
        if (r->dst != at || !Str8Match(r->name, old))
            continue;
        u32 f = file_of(ix, r->src);
        u32 k = 0;
        while (k < file_count && files[k] != f)
            k++;
        if (k == file_count && f != NONE)
            files[file_count++] = f;
    }
    if (!file_count)
        return fail(e, "the frontend did not say where %.*s is written", old);
    b32 at_definition = b_false;
    for (u32 k = 0; k < file_count; k++) {
        Site *sites = PushArrayNoZero(e->arena, Site, ix->ref_count + 1);
        u32 site_count = 0;
        for (u32 i = 0; i < ix->ref_count; i++) {
            Ref *r = &ix->refs[i];
            if (r->dst != at || !Str8Match(r->name, old) || file_of(ix, r->src) != files[k])
                continue;
            sites[site_count].line = r->line;
            sites[site_count++].col = r->col;
            if (Str8Match(r->type, Str8Lit("def")))
                at_definition = b_true;
        }
        Sort(sites, site_count, sizeof(Site), cmp_site, 0);
        String8 path = ix->nodes[files[k]].id, text = text_of(e, path);
        for (u32 s = 0; s < site_count; s++) {
            if (s && sites[s].line == sites[s - 1].line && sites[s].col == sites[s - 1].col)
                continue;
            Lines l = lines_of(e->arena, text);
            if (sites[s].line < 1 || sites[s].line > l.count)
                continue;
            usize pos = l.at[sites[s].line - 1] + sites[s].col - 1;
            if (pos + old.size > text.size || !Str8Match(Str8Substr(text, pos, pos + old.size), old))
                continue;
            if (pos + old.size < text.size && name_char(text.str[pos + old.size]) && name_char(old.str[old.size - 1]))
                continue;
            text = Str8Cat3(e->arena, Str8Prefix(text, pos), name, Str8Skip(text, pos + old.size));
        }
        if (!change(e, path, text, b_false, b_false))
            return b_false;
    }
    if (!at_definition)
        return fail(e, "the frontend did not say where %.*s is defined", old);
    /* the id it will have: the old one with its last name replaced */
    e->now = Str8Cat2(e->arena, Str8Chop(n->id, old.size), name);
    return b_true;
}

internal b32 op_new(Edit *e, String8 what, String8 path, String8 text) {
    if (!good_path(path))
        return fail(e, "%.*s is not a path inside the project", path);
    if (exists_on_disk(e, path))
        return fail(e, "%.*s is already there", path);
    e->now = path;
    if (Str8Match(what, Str8Lit("dir")))
        return change(e, path, Str8(0, 0), b_false, b_true);
    return change(e, path, text, b_false, b_false);
}

/* ---- applying ---- */

internal void emit(Out *o, char const *op, String8 a, String8 b, b32 has_b) {
    OutStr(o, Str8C(op));
    OutStr(o, Str8Lit("\t"));
    OutField(o, a);
    if (has_b) {
        OutStr(o, Str8Lit("\t"));
        OutField(o, b);
    }
    OutStr(o, Str8Lit("\n"));
}

/* What an operation leaves at a path, for the undo to be held against:
 * the hash of the file's bytes, or `-` where it leaves no file. An undo
 * is done only if that is still what is there: what someone else wrote
 * since is not written over. */
internal String8 left_there(Edit *e, Change *c) {
    if (c->remove)
        return Str8Lit("-");
    return HashToHex(e->arena, HashBytes(c->text));
}

/* put PATH TEXT MODE NOW [OTHER]: a file as it was, with who may read, write and
 * run it (octal, the nine bits), if what is there is still NOW. OTHER: the file in whose
 * place it comes back, if that was moved: whoever may read, write and run that by then */
internal void emit_put(Out *o, String8 path, String8 text, u32 mode, String8 now, String8 other) {
    OutStr(o, Str8Lit("put\t"));
    OutField(o, path);
    OutStr(o, Str8Lit("\t"));
    OutField(o, text);
    OutStr(o, Str8Lit("\t"));
    if (mode)
        OutF(o, "%o", mode & 0777);
    OutStr(o, Str8Lit("\t"));
    OutField(o, now);
    if (other.size) {
        OutStr(o, Str8Lit("\t"));
        OutField(o, other);
    }
    OutStr(o, Str8Lit("\n"));
}

/* op A B [OTHER] */
internal void emit_other(Out *o, char const *op, String8 a, String8 b, String8 other) {
    String8 fields[] = { Str8C(op), a, b, other };
    for (u32 i = 0; i < (other.size ? 4u : 3u); i++) {
        if (i)
            OutStr(o, Str8Lit("\t"));
        OutField(o, fields[i]);
    }
    OutStr(o, Str8Lit("\n"));
}

/* the mode a `put` or a `mkdir` names: the bits in `may`, and nothing of what else a mode can say (an undo is text,
 * and texts get edited) */
internal u32 mode_read(String8 field, u32 may) {
    u32 mode = 0;
    for (usize i = 0; i < field.size; i++) {
        if (field.str[i] < '0' || field.str[i] > '7')
            return 0;
        mode = mode * 8 + (u32)(field.str[i] - '0');
    }
    return mode & may;
}

/* A directory an operation may take away (one it removes, or whose last file goes), and who might enter it */
typedef struct {
    String8 path;
    u32 mode;
} DirWas;

internal int cmp_dir_was(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(((DirWas const *)a)->path, ((DirWas const *)b)->path);
}

/* those there are before the writing, each once, a directory before what is in it */
internal DirWas *dirs_before(Edit *e, String8 root, u32 *count) {
    u32 cap = 0;
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        for (String8 up = c->path; c->remove && up.size; up = Str8PathDir(up))
            cap++;
    }
    DirWas *dirs = PushArray(e->arena, DirWas, cap + 1);
    u32 n = 0;
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        if (!c->remove)
            continue;
        for (String8 up = c->is_dir ? c->path : Str8PathDir(c->path); up.size; up = Str8PathDir(up))
            dirs[n++].path = up;
    }
    if (n > 1)
        Sort(dirs, n, sizeof(DirWas), cmp_dir_was, 0);

    u32 kept = 0;
    for (u32 i = 0; i < n; i++) {
        if (kept && Str8Match(dirs[kept - 1].path, dirs[i].path))
            continue;
        OS_Stat st = OS_StatPath(Str8PathJoin(e->arena, root, dirs[i].path));
        if (st.kind == OS_Kind_Dir)
            dirs[kept++] = (DirWas){ dirs[i].path, st.mode };
    }
    *count = kept;
    return dirs;
}

/* The folder that has taken the place of one that is gone: a file of it was written as the same file of another, new
 * one. (In a folder that was there before, it only came to others.) Empty if there is none. */
internal String8 dir_became(Edit *e, String8 root, String8 dir, b32 primitive) {
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        if (!c->remove || c->to.size < c->path.size - dir.size || c->path.size <= dir.size ||
            !Str8Match(Str8Prefix(c->path, dir.size), dir) || c->path.str[dir.size] != '/')
            continue;
        String8 in = Str8Skip(c->path, dir.size), became = Str8Chop(c->to, in.size);
        if (!became.size || !Str8Match(Str8Skip(c->to, became.size), in))
            continue;
        String8 full = Str8PathJoin(e->arena, root, became);
        b32 made = primitive; /* (an undo makes its folders with a line of their own, before) */
        for (MadeDir *d = e->made; d && !made; d = d->next)
            made = Str8Match(d->full, full);
        if (made)
            return became;
    }
    return Str8(0, 0);
}

/* mkdir PATH MODE [OTHER] for each of them that is gone now: what makes them again as they were */
internal void emit_dirs_gone(Edit *e, Out *o, String8 root, DirWas const *dirs, u32 count, b32 primitive) {
    for (u32 i = 0; i < count; i++) {
        if (OS_StatPath(Str8PathJoin(e->arena, root, dirs[i].path)).kind == OS_Kind_None)
            emit_other(o, "mkdir", dirs[i].path, Str8F(e->arena, "%o", dirs[i].mode),
                       dir_became(e, root, dirs[i].path, primitive));
    }
}

/* The directories of a file to be written, those that aren't there. For a
 * file moved with its folder, each as the one it was in: a folder only its
 * owner may enter isn't opened to others by a rename. Its owner may write
 * in each until the end, or it couldn't be filled, nor be taken away again. */
internal void make_dirs_of(Edit *e, String8 root, String8 path, String8 from) {
    String8 dir = Str8PathDir(path), from_dir = Str8PathDir(from);
    String8 full = Str8PathJoin(e->arena, root, dir);
    if (!dir.size || OS_StatPath(full).kind != OS_Kind_None)
        return;
    make_dirs_of(e, root, dir, from_dir);
    OS_MakeDirs(full);
    MadeDir *made = PushStruct(e->arena, MadeDir);
    *made = (MadeDir){ e->made, full, 0 };
    e->made = made;
    if (!from_dir.size)
        return;
    OS_Stat was = OS_StatPath(Str8PathJoin(e->arena, root, from_dir));
    if (was.kind != OS_Kind_Dir)
        return;
    OS_SetMode(full, was.mode | 0700);
    if ((was.mode & 0700) != 0700)
        made->closed = was.mode;
}

internal void remove_empty_dirs(Edit *e, String8 path) {
    /* a directory that lost its last file goes too, as git would have it */
    Arena *arena = e->arena;
    for (String8 up = Str8PathDir(path); up.size; up = Str8PathDir(up)) {
        String8 full = Str8PathJoin(arena, Code_Root(e->p), up);
        if (OS_DirListKinds(arena, full).count)
            break;
        if (!OS_Remove(full))
            break;
    }
}

/* The changes made on disk: directories, files, then removals (files
 * before their directories). False at the first that can't be made; those
 * made before it are marked (written), for changes_put_back. */
internal b32 changes_write(Edit *e, String8 root) {
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        b32 a_new_dir = c->is_dir && !c->remove;
        if (!a_new_dir)
            continue;
        make_dirs_of(e, root, c->path, Str8(0, 0));
        if (!OS_MakeDirs(Str8PathJoin(e->arena, root, c->path)))
            return fail(e, "cannot make %.*s", c->path);
        c->written = b_true;
        if (c->mode && c->was == OS_Kind_None)
            OS_SetMode(Str8PathJoin(e->arena, root, c->path), c->mode);
    }
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        if (c->is_dir || c->remove)
            continue;
        String8 full = Str8PathJoin(e->arena, root, c->path);
        make_dirs_of(e, root, c->path, c->from);
        if (!OS_FileWrite(full, c->text))
            return fail(e, "cannot write %.*s", c->path);
        c->written = b_true;
        if (c->mode)
            OS_SetMode(full, c->mode);
    }
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        if (c->is_dir || !c->remove || c->was == OS_Kind_None)
            continue;
        if (!OS_Remove(Str8PathJoin(e->arena, root, c->path)))
            return fail(e, "cannot remove %.*s", c->path);
        c->written = b_true;
    }
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        if (c->is_dir && c->remove && OS_Remove(Str8PathJoin(e->arena, root, c->path)))
            c->written = b_true; /* (one that still holds something stays, as before) */
    }
    for (u32 i = 0; i < e->change_count; i++) {
        if (!e->changes[i].is_dir && e->changes[i].remove)
            remove_empty_dirs(e, e->changes[i].path);
    }
    for (MadeDir *d = e->made; d; d = d->next) /* the last made first: what is in one before it */
        if (d->closed)
            OS_SetMode(d->full, d->closed);
    return b_true;
}

/* An edit is all of its files or none. The writing failed part way: each
 * change that was made is taken back, the last first, from what was read
 * before the writing began. If that fails too, the message says which
 * files are not as they were, and `undo` has what makes them so. */
internal void changes_put_back(Edit *e, String8 root, Out *undo) {
    Out stuck = OutMake();
    Out dirs_back = OutMake(), files_back = OutMake(), rm_back = OutMake();
    for (u32 i = e->change_count; i-- > 0;) {
        Change *c = &e->changes[i];
        if (!c->written)
            continue;
        String8 full = Str8PathJoin(e->arena, root, c->path);
        b32 back = b_true;
        if (c->is_dir && c->remove) {
            back = OS_MakeDirs(full);
            if (back && c->was_mode)
                OS_SetMode(full, c->was_mode);
        } else if (c->is_dir) {
            if (c->was == OS_Kind_None)
                OS_Remove(full); /* (not empty by now: it stays, and holds what could not be put back) */
        } else if (c->was == OS_Kind_File) {
            OS_MakeDirs(Str8PathDir(full));
            back = OS_FileWrite(full, c->before); /* it was changed, or removed */
            if (back && c->was_mode)
                OS_SetMode(full, c->was_mode);
        } else {
            back = OS_Remove(full); /* it was new */
        }
        if (back)
            continue;
        OutF(&stuck, "%s%.*s", OutString(&stuck).size ? ", " : "", Str8Expand(c->path));
        if (c->is_dir)
            emit(&dirs_back, "mkdir", c->path, Str8F(e->arena, "%o", c->was_mode), b_true);
        else if (c->was == OS_Kind_File)
            emit_put(&files_back, c->path, c->before, c->was_mode, left_there(e, c), Str8(0, 0));
        else
            emit(&rm_back, "del", c->path, left_there(e, c), b_true);
    }
    for (MadeDir *d = e->made; d; d = d->next)
        OS_Remove(d->full); /* (one that holds what could not be put back stays) */
    if (undo) {
        OutStr(undo, OutString(&dirs_back));
        OutStr(undo, OutString(&files_back));
        OutStr(undo, OutString(&rm_back));
    }
    ArenaRelease(dirs_back.arena);
    ArenaRelease(files_back.arena);
    ArenaRelease(rm_back.arena);
    if (OutString(&stuck).size)
        e->error = Str8F(e->arena, "%.*s; and these could not be put back as they were: %.*s", Str8Expand(e->error),
                         Str8Expand(OutString(&stuck)));
    else
        e->error = Str8F(e->arena, "%.*s: nothing was changed", Str8Expand(e->error));
    ArenaRelease(stuck.arena);
}

/* Folders that were to go (renamed, moved, removed) and are still there, and
 * why, in words; empty if there are none. Mostly it is what the map doesn't
 * show that is still in them, as git ignores it; else the folder they are in
 * can't be written. */
internal String8 folders_left(Edit *e, String8 root) {
    String8 *left = PushArray(e->arena, String8, e->change_count + 1);
    u32 count = 0;
    for (u32 i = 0; i < e->change_count; i++) {
        Change *c = &e->changes[i];
        if (c->is_dir && c->remove && !c->written &&
            OS_StatPath(Str8PathJoin(e->arena, root, c->path)).kind == OS_Kind_Dir)
            left[count++] = c->path;
    }
    if (!count)
        return Str8(0, 0);

    b32 unseen = b_false;
    for (u32 i = 0; i < count && !unseen; i++) {
        u32 known = 0; /* of what is in it: folders that were to go, too */
        for (u32 k = 0; k < count; k++)
            known += Str8Match(Str8PathDir(left[k]), left[i]);
        unseen = OS_DirListKinds(e->arena, Str8PathJoin(e->arena, root, left[i])).count > known;
    }
    String8 outermost = left[count - 1]; /* a folder's change comes after those of what is in it */
    if (unseen)
        return Str8F(e->arena, "what the map doesn't show stays in %.*s", Str8Expand(outermost));
    return Str8F(e->arena, "the empty folder %.*s could not be removed", Str8Expand(outermost));
}

/* what a line of an undo brings its file or folder back in the place of, as it is now: somebody may have closed it to
 * others since */
internal OS_Stat other_now(Edit *e, String8 other) {
    if (!other.size || !good_path(other))
        return (OS_Stat){ 0 };
    return OS_StatPath(Str8PathJoin(e->arena, Code_Root(e->p), other));
}

internal b32 plain_verb(String8 verb) {
    return Str8Match(verb, Str8Lit("put")) || Str8Match(verb, Str8Lit("del")) || Str8Match(verb, Str8Lit("mkdir")) ||
           Str8Match(verb, Str8Lit("rmdir"));
}

/* a line's fields, unescaped, those missing empty; how many it has */
#define OP_FIELDS 6
internal u32 op_fields(Edit *e, String8 line, String8 *f) {
    u32 nf = 0;
    if (line.size && line.str[line.size - 1] == '\r')
        line.size--;
    while (nf < OP_FIELDS) {
        b32 last = Str8FindByte(line, '\t') == STR8_NOT_FOUND;
        f[nf++] = Str8Unescape(e->arena, Str8Eat(&line, '\t'));
        if (last)
            break;
    }
    for (u32 i = nf; i < OP_FIELDS; i++)
        f[i] = Str8(0, 0);
    return nf;
}

internal b32 change_of(Edit *e, String8 path) {
    for (u32 i = 0; i < e->change_count; i++)
        if (Str8Match(e->changes[i].path, path))
            return b_true;
    return b_false;
}

/* one of the plain file operations: a change to be written with the others */
internal b32 op_plain(Edit *e, String8 *f) {
    String8 verb = f[0];
    b32 ok = b_false;
    if (Str8Match(verb, Str8Lit("put"))) {
        ok = good_path(f[1]) ? change(e, f[1], f[2], b_false, b_false)
                             : fail(e, "%.*s is not a path inside the project", f[1]);
        if (ok) {
            Change *put = &e->changes[e->change_count - 1]; /* put PATH TEXT [MODE [NOW [OTHER]]] */
            OS_Stat other = other_now(e, f[5]);
            put->mode = other.kind == OS_Kind_File ? other.mode & 0777 : mode_read(f[3], 0777);
            put->expect = f[4];
            put->from = good_path(f[5]) ? f[5] : Str8(0, 0);
        }
    } else if (Str8Match(verb, Str8Lit("del"))) {
        ok = good_path(f[1]) ? change(e, f[1], Str8(0, 0), b_true, b_false)
                             : fail(e, "%.*s is not a path inside the project", f[1]);
        if (ok) {
            Change *del = &e->changes[e->change_count - 1]; /* del PATH [NOW [OTHER]] */
            del->expect = f[2];
            del->to = good_path(f[3]) ? f[3] : Str8(0, 0);
        }
    } else if (Str8Match(verb, Str8Lit("mkdir"))) {
        ok = good_path(f[1]) ? change(e, f[1], Str8(0, 0), b_false, b_true)
                             : fail(e, "%.*s is not a path inside the project", f[1]);
        if (ok) { /* mkdir PATH [MODE [OTHER]] */
            OS_Stat other = other_now(e, f[3]);
            u32 mode = mode_read(f[2], 03777);
            e->changes[e->change_count - 1].mode =
                other.kind == OS_Kind_Dir && (mode & other.mode) ? mode & other.mode : mode;
        }
    } else if (Str8Match(verb, Str8Lit("rmdir"))) {
        ok = good_path(f[1]) ? change(e, f[1], Str8(0, 0), b_true, b_true)
                             : fail(e, "%.*s is not a path inside the project", f[1]);
    }
    return ok;
}

/* Several plain lines are written in the order of changes_write: files, then removals. If that was broken off (this program was
 * killed) and the same is asked again, the first of them are done and the others are not: those are not refused for being as
 * asked, or the texts of the others would never come back. One done out of that order is somebody else's doing */
internal void done_before(Edit *e, String8 root) {
    for (b32 removals = 0; removals < 2; removals++) {
        for (u32 i = 0; i < e->change_count; i++) {
            Change *c = &e->changes[i];
            if (c->is_dir || c->remove != removals)
                continue;
            String8 full = Str8PathJoin(e->arena, root, c->path);
            OS_Stat st = OS_StatPath(full);
            c->done = removals ? st.kind == OS_Kind_None
                               : st.kind == OS_Kind_File && st.size == c->text.size &&
                                     Str8Match(OS_FileRead(e->arena, full), c->text);
            if (!c->done)
                return;
        }
    }
}

b32 Code_Edit(Project *p, Index *ix, String8 op, Out *undo, Out *message, Out *now) {
    Edit ed = { 0 };
    Edit *e = &ed;
    e->p = p;
    e->ix = ix;
    e->arena = ArenaAlloc(GB(8));
    b32 ok = b_false;

    String8 f[OP_FIELDS];
    while (op.size && (op.str[op.size - 1] == '\n' || op.str[op.size - 1] == '\r'))
        op.size--;
    String8 more = op, line = Str8Eat(&more, '\n'); /* more: the lines after the first, of the plain ones alone */
    u32 nf = op_fields(e, line, f);
    String8 verb = f[0];
    b32 primitive = b_false;

    if (Str8Match(verb, Str8Lit("move")) && nf >= 4)
        ok = op_move(e, f[1], f[2], f[3], f[4]);
    else if (Str8Match(verb, Str8Lit("remove")) && nf >= 2)
        ok = op_remove(e, f[1], f[2]);
    else if (Str8Match(verb, Str8Lit("rename")) && nf >= 4)
        ok = op_rename(e, f[1], f[2], f[3]);
    else if (Str8Match(verb, Str8Lit("write")) && nf >= 4)
        ok = op_write(e, f[1], f[2], f[3]);
    else if (Str8Match(verb, Str8Lit("insert")) && nf >= 4)
        ok = op_insert(e, f[1], f[2], f[3]);
    else if (Str8Match(verb, Str8Lit("new")) && nf >= 3)
        ok = op_new(e, f[1], f[2], f[3]);
    /* the plain file operations undo is written in */
    else if (plain_verb(verb) && nf >= 2) {
        primitive = b_true;
        ok = op_plain(e, f);
        while (ok && more.size) { /* several of these are one operation: all of them are done, or none */
            nf = op_fields(e, Str8Eat(&more, '\n'), f);
            ok = plain_verb(f[0]) && nf >= 2 && !change_of(e, f[1])
                     ? op_plain(e, f)
                     : fail(e, "only file operations, each of another path, can be done together: %.*s", f[0]);
        }
    } else
        fail(e, "unknown operation, or too few fields: %.*s", verb);

    /* Before anything is written, every file is read again, as it is this
     * moment. One that can't be read is not taken for empty, and one that
     * is no longer what the map was made of is not written over: someone
     * else changed it since the last look. Then nothing is written at all.
     * (The plain operations an undo is written in say whole files, not
     * places in them: they are not held against the map.) */
    String8 root_dir = Code_Root(p);
    b32 half_known = b_false; /* what some of the files done before held is not known any more */
    if (ok && primitive && e->change_count > 1)
        done_before(e, root_dir);
    for (u32 i = 0; i < e->change_count && ok; i++) {
        Change *c = &e->changes[i];
        String8 full = Str8PathJoin(e->arena, root_dir, c->path);
        OS_Stat st = OS_StatPath(full);
        c->was = st.kind;
        c->was_mode = st.mode;
        if (c->is_dir)
            continue;

        /* an undo says what its edit left there: nothing, or a file of these bytes */
        b32 expects_nothing = Str8Match(c->expect, Str8Lit("-"));
        if (c->done) {
            c->before = c->text;
            if (expects_nothing)
                c->was = OS_Kind_None;
            half_known |= c->expect.size && !expects_nothing;
            continue;
        }
        if (expects_nothing && st.kind != OS_Kind_None) {
            ok = fail(e, "%.*s was put there by something else since: nothing was changed", c->path);
            continue;
        }
        if (c->expect.size && !expects_nothing && st.kind != OS_Kind_File) {
            ok = fail(e, "%.*s was taken away by something else since: nothing was changed", c->path);
            continue;
        }
        if (st.kind != OS_Kind_File)
            continue;

        c->before = OS_FileRead(e->arena, full);
        if (c->expect.size && !Str8Match(c->expect, HashToHex(e->arena, HashBytes(c->before)))) {
            ok = fail(e,
                      "%.*s was changed by something else since: nothing was changed. Save what is there, or look and "
                      "try again",
                      c->path);
            continue;
        }
        b32 unreadable = st.size > 0 && !c->before.size;
        if (unreadable) {
            ok = fail(e, "%.*s can't be read: nothing was changed", c->path);
        } else if (!primitive && !Code_FileAsMapped(p, c->path, c->before)) {
            ok = fail(e, "%.*s was changed by something else since the map last looked: nothing was changed. Ask again",
                      c->path);
            Code_Touch(p); /* the next look reads everything */
        }
    }

    if (ok) {
        /* what is there now, as the operations that bring it back; they are
         * read top to bottom, so directories are made before files are put in them */
        String8 root = Code_Root(p);
        Out dirs_back = OutMake(), files_back = OutMake(), rm_back = OutMake();
        u32 dir_count = 0;
        DirWas *dirs = dirs_before(e, root, &dir_count);
        for (u32 i = 0; i < e->change_count; i++) {
            Change *c = &e->changes[i];
            String8 full = Str8PathJoin(e->arena, root, c->path);
            OS_Stat st = OS_StatPath(full);
            b32 unknown = c->done && c->expect.size && c->was == st.kind;
            if (unknown)
                continue;
            if (c->done)
                st.kind = c->was;
            if (c->is_dir) {
                if (!c->remove && st.kind == OS_Kind_None)
                    emit(&rm_back, "rmdir", c->path, Str8(0, 0), b_false);
            } else if (st.kind == OS_Kind_File) {
                /* its mode only if this takes it away: one that stays keeps what somebody may give it meanwhile */
                b32 mode_goes = c->remove || (c->mode && c->mode != c->was_mode);
                emit_put(&files_back, c->path, c->before, mode_goes ? c->was_mode : 0, left_there(e, c), c->to);
            } else if (st.kind == OS_Kind_None) {
                emit_other(&rm_back, "del", c->path, left_there(e, c), c->from); /* del PATH NOW [OTHER] */
            } else {
                ok = fail(e, "%.*s is not a plain file", c->path);
            }
        }
        if (ok) {
            ok = changes_write(e, root);
            if (!ok)
                changes_put_back(e, root, undo);
        }
        if (ok && undo) {
            emit_dirs_gone(e, &dirs_back, root, dirs, dir_count, primitive);
            OutStr(undo, OutString(&dirs_back));
            OutStr(undo, OutString(&files_back));
            if (!half_known) /* a way back that isn't whole brings texts, and takes no file away */
                OutStr(undo, OutString(&rm_back));
        }
        ArenaRelease(dirs_back.arena);
        ArenaRelease(files_back.arena);
        ArenaRelease(rm_back.arena);
    }
    if (!ok && message)
        OutStr(message, e->error.size ? e->error : Str8Lit("the operation could not be done"));
    if (ok && now)
        OutStr(now, e->now);
    /* done, and worth a word: what else was written besides what was asked, and what was left */
    if (ok && message && e->rewrites)
        OutStr(message, Str8F(e->arena, "%u import%s rewritten", e->rewrites, e->rewrites == 1 ? "" : "s and names"));
    if (ok && message && e->stale_count) {
        b32 one = e->stale_count == 1;
        OutStr(message, Str8F(e->arena, "%s%u file%s still import%s the old name", e->rewrites ? "; " : "",
                              e->stale_count, one ? "" : "s", one ? "s" : ""));
        if (e->unimportable.size)
            OutStr(message, Str8F(e->arena, ", as %.*s can't be imported", Str8Expand(e->unimportable)));
        OutStr(message, Str8Lit(": "));
        for (u32 k = 0; k < e->stale_count; k++)
            OutStr(message, Str8F(e->arena, "%s%.*s", k ? ", " : "", Str8Expand(e->stale[k])));
    }
    String8 left = ok && !primitive ? folders_left(e, Code_Root(p)) : Str8(0, 0);
    if (message && left.size)
        OutStr(message, Str8F(e->arena, "%s%.*s", e->rewrites || e->stale_count ? "; " : "", Str8Expand(left)));
    ArenaRelease(e->arena);
    return ok;
}
