#include "lopan.h"

#include <stdlib.h>

/*
 * A project: a directory being mapped, kept in memory so that a change on
 * disk costs only the files that changed.
 *
 *   files      from `git ls-files` (tracked and new, not ignored) when the
 *              directory is a git work tree, else from walking it without
 *              dot files and the plain names in its .gitignore
 *   frontends  a file whose extension is in the `frontends` table is given
 *              to that plugin, which answers with the definitions, mentions
 *              and imports it sees (docs/frontends.md). Nothing here knows
 *              a language.
 *   nodes      made here from a plugin's answer: ids, hashes, and `text`
 *              nodes for the lines between definitions
 *   edges      made here: a mention is matched to a definition by name,
 *              an import to a file by path; plus cochange from git
 *
 * Proj_Refresh looks at the disk and re-reads what changed; Proj_Index
 * writes the whole index from memory.
 */

#define PROJ_MAX_TEXT    MB(2)      /* bigger files are boxes without text */
#define PROJ_MAX_COMMITS "5000"
#define PROJ_MAX_COMMIT_FILES 40    /* a commit touching more says little about any pair */
#define NONE 0xffffffffu

typedef struct { String8 kind, name; u32 line0, line1, name_line, name_col; b32 anon, private, seq, member; } FDef;
typedef struct { u32 line; String8 name; } FAlias;
typedef struct { u32 line; String8 target, alias; b32 passed, qualified; } FImp;

typedef struct {
    String8 id, kind, name, hash;
    u32     line0, line1, cols;
    u32     parent;             /* in the file's nodes; NONE = the file */
    b32     anon, private, seq, gap, member;
} PNode;

typedef struct { String8 name; u32 node; b32 private, member; } PName;
typedef struct { String8 type, name, qual; u32 line, col, node; b32 member; } PRef;
typedef struct { String8 name; u32 line, col, node; } PSite;     /* where a definition's own name is written */

typedef struct {
    String8 path, hash, text, head;
    u64     size, mtime;
    u32     lines, cols;
    u32     front;              /* NONE: no plugin for it */
    String8 space;              /* the language its names belong to */
    u32     reach;              /* where its names can come from: Reach_* */
    b32     dirty;

    /* what the plugin said */
    FDef   *defs;    u32 def_count;
    FAlias *aliases; u32 alias_count;
    PRef   *refs;    u32 ref_count;
    FImp   *imps;    u32 imp_count;

    /* made from it */
    PNode  *nodes;   u32 node_count;
    PName  *names;   u32 name_count;
    PSite  *sites;   u32 site_count;
    Paint  *paints;  u32 paint_count;    /* how to colour its text, by line and column */
    String8 paint_raw;                    /* the same, as the frontend wrote it: read when first asked for */
} PFile;

typedef struct { String8 ext, space; u32 cmd; u32 reach; } FrontExt;
enum { Reach_Imports, Reach_Directory, Reach_Project };
typedef struct { String8 *argv; u32 argc; String8 line; b32 serves, missing, warned; OS_Proc proc; } FrontCmd;
typedef struct { String8 a, b; u32 count; } CoPair;
typedef struct { String8 path; u32 line0, line1; } Hunk;     /* lines not in the last commit; 0 0 = the whole file */

typedef struct Kept { String8 key, raw; b32 used; } Kept;

struct Project {
    Arena   *arena;             /* everything that lives as long as the project */
    Arena   *file_arena;        /* the PFile array of the current listing */
    String8  root, name, home, grain;
    PFile   *files;  u32 file_count;
    FrontExt *exts;  u32 ext_count;
    FrontCmd *cmds;  u32 cmd_count;
    CoPair  *pairs;  u32 pair_count, pair_cap;
    /* the git work trees in it: "" when the project is one; else the
     * repositories found inside a folder that is not one itself */
    String8  repos[256]; u32 repo_count;
    Hunk    *hunks;  u32 hunk_count;
    Arena   *hunk_arena;
    u64      git_stamp;         /* of .git/index, to notice a commit */
    b32      in_git, quiet, keep_running;
    OS_Watch *watch;            /* told when files change; 0: look every time */
    /* what the frontends said, kept between runs (the file `parsed` among
     * the project's data): by the hash of a file's text and the frontend
     * that read it. Loaded for the first refresh, then let go. */
    Arena   *kept_arena;
    struct Kept *kept;  u32 kept_count;
    b32      keeps;
    b32      kept_first;        /* the first refresh is still to come */
    String8  kept_stamp;        /* the frontends as installed: another stamp, and nothing kept counts */
    Out     *capture;           /* while an answer is read: what it says per file goes here too */
    String8  capture_cmd;
    u64      last_ms;           /* what the last refresh cost */
    u32      last_parsed;
};

/* ---- small things ---- */

internal void sort_(void *v, usize count, usize size, int (*cmp)(void const *, void const *)) {
    if (count > 1) qsort(v, count, size, cmp);
}


void Scan_TextMetrics(String8 text, u32 *lines, u32 *cols) {
    u32 l = 0, widest = 0, col = 0;
    for (usize i = 0; i < text.size; i++) {
        u8 c = text.str[i];
        if (c == '\n') { l++; if (col > widest) widest = col; col = 0; }
        else if (c == '\t') col = (col / 4 + 1) * 4;
        else if (c == '\r') {}
        else if ((c & 0xc0) != 0x80) col++;         /* count characters, not bytes */
    }
    if (text.size && text.str[text.size-1] != '\n') { l++; if (col > widest) widest = col; }
    *lines = l;
    *cols  = widest;
}

internal int cmp_str(void const *a, void const *b) {
    return Str8Cmp(*(String8 const*)a, *(String8 const*)b);
}

internal int cmp_u64(void const *a, void const *b) {
    u64 x = *(u64 const*)a, y = *(u64 const*)b;
    return (x > y) - (x < y);
}

typedef struct { String8 *v; u32 count, cap; } StrList;

internal void list_push(Arena *arena, StrList *l, String8 s) {
    if (l->count == l->cap) {
        u32 ncap = l->cap ? l->cap * 2 : 1024;
        String8 *grown = PushArrayNoZero(arena, String8, ncap);
        if (l->count) MemCopy(grown, l->v, sizeof(String8) * l->count);
        l->v = grown; l->cap = ncap;
    }
    l->v[l->count++] = s;
}

/* the plain names in a .gitignore ("dist/", "result"): enough to keep
 * build output off the map when git is not there to ask */
internal StrList ignored_names(Arena *arena, String8 root) {
    StrList names = {0};
    String8 text = OS_FileRead(arena, Str8PathJoin(arena, root, Str8Lit(".gitignore")));
    while (text.size) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        if (line.size && line.str[0] == '/') line = Str8Skip(line, 1);
        if (line.size && line.str[line.size-1] == '/') line = Str8Chop(line, 1);
        if (!line.size || line.str[0] == '#' || line.str[0] == '!') continue;
        b32 plain = b_true;
        for (usize i = 0; i < line.size; i++) {
            u8 c = line.str[i];
            if (c == '/' || c == '*' || c == '?' || c == '[') plain = b_false;
        }
        if (plain) list_push(arena, &names, line);
    }
    return names;
}

/* A folder that is not a git work tree. A directory in it that is one is
 * listed by git (so its ignored files stay out) and remembered in `repos`;
 * elsewhere dot files are left out, and the plain names in the .gitignore
 * of each directory on the way down. */
internal void walk(Arena *arena, StrList *out, StrList *ignore, String8 root, String8 rel, String8 *repos, u32 *repo_count, u32 repo_cap) {
    String8 dir = rel.size ? Str8PathJoin(arena, root, rel) : root;
    if (rel.size && OS_StatPath(Str8PathJoin(arena, dir, Str8Lit(".git"))).kind != OS_Kind_None) {
        String8 argv[] = { Str8Lit("git"), Str8Lit("-C"), dir, Str8Lit("ls-files"), Str8Lit("-z"),
                           Str8Lit("--cached"), Str8Lit("--others"), Str8Lit("--exclude-standard") };
        i32 code;
        String8 listed = OS_RunCapture(arena, argv, ArrayCount(argv), &code);
        if (code == 0) {
            while (listed.size) {
                String8 path = Str8Eat(&listed, 0);
                if (path.size) list_push(arena, out, Str8PathJoin(arena, rel, path));
            }
            if (*repo_count < repo_cap) repos[(*repo_count)++] = rel;
            return;
        }
    }
    StrList here = *ignore;
    if (rel.size) {
        StrList own = ignored_names(arena, dir);
        if (own.count) {
            here.v = PushArrayNoZero(arena, String8, ignore->count + own.count);
            here.cap = here.count = ignore->count + own.count;
            if (ignore->count) MemCopy(here.v, ignore->v, sizeof(String8) * ignore->count);
            MemCopy(here.v + ignore->count, own.v, sizeof(String8) * own.count);
        }
    }
    OS_DirEntries es = OS_DirListKinds(arena, dir);
    for (u32 i = 0; i < es.count; i++) {
        String8 name = es.names[i];
        if (name.str[0] == '.') continue;
        b32 skip = b_false;
        for (u32 k = 0; k < here.count && !skip; k++) skip = Str8Match(here.v[k], name);
        if (skip) continue;
        String8 path = rel.size ? Str8PathJoin(arena, rel, name) : name;
        u8 kind = es.kinds[i];
        if (kind == OS_Kind_None) kind = (u8)OS_StatPath(Str8PathJoin(arena, root, path)).kind;
        if (kind == OS_Kind_Dir) walk(arena, out, &here, root, path, repos, repo_count, repo_cap);
        else if (kind == OS_Kind_File) list_push(arena, out, path);
    }
}

/* the start of a text, on one line, for whoever labels the file */
internal String8 head_of(Arena *arena, String8 text) {
    usize n = Min(text.size, 400);
    while (n < text.size && n > 0 && (text.str[n] & 0xc0) == 0x80) n--;     /* not inside a character */
    u8 *buf = (u8*)ArenaPushAligned(arena, n + 1, 1);
    usize len = 0;
    for (usize i = 0; i < n; i++) {
        u8 c = text.str[i];
        if (c <= ' ' || c == 0x7f) { if (len && buf[len-1] != ' ') buf[len++] = ' '; }
        else buf[len++] = c;
    }
    while (len && buf[len-1] == ' ') len--;
    return Str8(buf, len);
}

internal String8 unescape(Arena *arena, String8 s) {
    if (Str8FindByte(s, '\\') == STR8_NOT_FOUND) return Str8Copy(arena, s);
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
/* a field of an answer: where it is, unless it has escapes to undo */
internal String8 field(Arena *arena, String8 s) {
    if (Str8FindByte(s, '\\') == STR8_NOT_FOUND) return s;
    return unescape(arena, s);
}


internal String8 ext_of(String8 path) {
    usize slash = Str8FindByteRev(path, '/');
    String8 base = slash == STR8_NOT_FOUND ? path : Str8Skip(path, slash + 1);
    usize dot = Str8FindByteRev(base, '.');
    if (dot == STR8_NOT_FOUND || dot == 0) return Str8(0, 0);
    return Str8Skip(base, dot + 1);
}

internal String8 no_ext(String8 path) {
    String8 e = ext_of(path);
    return e.size ? Str8Chop(path, e.size + 1) : path;
}

internal String8 base_of(String8 path) {
    usize slash = Str8FindByteRev(path, '/');
    return slash == STR8_NOT_FOUND ? path : Str8Skip(path, slash + 1);
}

/* dir/rel with . and .. resolved; empty if it leaves the project */
internal String8 path_resolve(Arena *arena, String8 dir, String8 rel) {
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

/* ---- the frontends table ---- */

String8 Lopan_Home(Arena *arena) {
    String8 env = OS_Env("LOPAN_HOME");
    if (env.size) return Str8Copy(arena, env);
    String8 dir = Str8PathDir(OS_ExePath(arena));
    String8 a = Str8PathJoin(arena, dir, Str8Lit("lang"));
    if (OS_StatPath(a).kind == OS_Kind_Dir) return a;
    String8 b = OS_RealPath(arena, Str8PathJoin(arena, dir, Str8Lit("../share/lopan")));
    return b;
}

internal void load_frontends(Project *p) {
    Arena *arena = p->arena;
    String8 text = OS_FileRead(arena, Str8PathJoin(arena, p->home, Str8Lit("frontends")));
    u32 cap = 256;
    p->exts = PushArray(arena, FrontExt, cap);
    p->cmds = PushArray(arena, FrontCmd, cap);
    String8 exe_dir = Str8PathDir(OS_ExePath(arena));
    while (text.size) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        if (!line.size || line.str[0] == '#') continue;
        usize sp = 0;
        while (sp < line.size && line.str[sp] != ' ' && line.str[sp] != '\t') sp++;
        String8 ext = Str8Prefix(line, sp);
        String8 cmd = Str8Trim(Str8Skip(line, sp));
        /* words before the command say how lopan treats it:
         *   serve          it can stay running (given --serve)
         *   names=X        the language its names belong to, when that is not
         *                  the command's last word (TypeScript, JavaScript)
         *   reach=project  a name may mean a definition in any file of the
         *                  language, not only in files reached by imports
         *                  (C: a header does not import the file that defines) */
        b32 serves = b_false;
        u32 reach = Reach_Imports;
        String8 space = {0};
        for (;;) {
            usize k = 0;
            while (k < cmd.size && cmd.str[k] != ' ' && cmd.str[k] != '\t') k++;
            String8 word = Str8Prefix(cmd, k);
            if (Str8Match(word, Str8Lit("serve"))) serves = b_true;
            else if (Str8HasPrefix(word, Str8Lit("names="))) space = Str8Skip(word, 6);
            else if (Str8Match(word, Str8Lit("reach=project")))   reach = Reach_Project;
            else if (Str8Match(word, Str8Lit("reach=directory"))) reach = Reach_Directory;
            else if (Str8Match(word, Str8Lit("reach=imports")))   reach = Reach_Imports;
            else break;
            cmd = Str8Trim(Str8Skip(cmd, k));
        }
        if (!cmd.size || p->ext_count == cap) continue;
        if (!space.size) {
            usize k = cmd.size;
            while (k > 0 && cmd.str[k-1] != ' ' && cmd.str[k-1] != '\t') k--;
            space = Str8Skip(cmd, k);
        }
        u32 c = 0;
        while (c < p->cmd_count && !Str8Match(p->cmds[c].line, cmd)) c++;
        if (c == p->cmd_count) {
            FrontCmd *fc = &p->cmds[p->cmd_count++];
            fc->line = cmd;
            fc->serves = serves;
            fc->argv = PushArray(arena, String8, 34);
            String8 rest = cmd;
            while (rest.size && fc->argc < 30) {
                usize k = 0;
                while (k < rest.size && rest.str[k] != ' ' && rest.str[k] != '\t') k++;
                fc->argv[fc->argc++] = Str8Prefix(rest, k);
                rest = Str8Trim(Str8Skip(rest, k));
            }
            /* a plugin shipped next to lopan is found without PATH */
            if (Str8FindByte(fc->argv[0], '/') == STR8_NOT_FOUND) {
                String8 near = Str8PathJoin(arena, exe_dir, fc->argv[0]);
                if (OS_StatPath(near).kind == OS_Kind_File) fc->argv[0] = near;
            }
            if (p->grain.size && !Str8Match(p->grain, Str8Lit("def"))) {
                fc->argv[fc->argc++] = Str8Lit("--grain");
                fc->argv[fc->argc++] = p->grain;
            }
        }
        p->exts[p->ext_count].ext = ext;
        p->exts[p->ext_count].space = space;
        p->exts[p->ext_count].reach = reach;
        p->exts[p->ext_count++].cmd = c;
    }
}

internal u32 front_for(Project *p, String8 path, String8 *space, u32 *reach) {
    String8 ext = ext_of(path);
    *space = Str8(0, 0);
    *reach = Reach_Imports;
    if (!ext.size) return NONE;
    for (u32 i = 0; i < p->ext_count; i++)
        if (Str8Match(p->exts[i].ext, ext)) { *space = p->exts[i].space; *reach = p->exts[i].reach; return p->exts[i].cmd; }
    return NONE;
}

/* ---- from a plugin's answer to nodes ---- */

internal int cmp_fdef(void const *a, void const *b) {
    FDef const *x = a, *y = b;
    if (x->line0 != y->line0) return x->line0 < y->line0 ? -1 : 1;
    if (x->line1 != y->line1) return x->line1 > y->line1 ? -1 : 1;
    return 0;
}

internal int cmp_paint(void const *a, void const *b) {
    Paint const *x = a, *y = b;
    if (x->line != y->line) return x->line < y->line ? -1 : 1;
    if (x->col != y->col) return x->col < y->col ? -1 : 1;
    return (x->len < y->len) - (x->len > y->len);       /* the longer first: a comment over what is in it */
}

internal int cmp_pref(void const *a, void const *b) {
    PRef const *x = a, *y = b;
    if (x->line != y->line) return x->line < y->line ? -1 : 1;
    return (x->col > y->col) - (x->col < y->col);
}

internal b32 blank_lines(String8 text, u32 *line_at, u32 l0, u32 l1) {
    if (l0 > l1) return b_true;
    for (usize i = line_at[l0-1]; i < line_at[l1]; i++) {
        u8 c = text.str[i];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') return b_false;
    }
    return b_true;
}

internal void node_finish(Arena *arena, PNode *n, String8 text, u32 *line_at) {
    String8 own = Str8Substr(text, line_at[n->line0-1], line_at[n->line1]);
    u32 lines;
    n->hash = HashToHex(arena, HashBytes(own));
    Scan_TextMetrics(own, &lines, &n->cols);
}

internal PNode *g_sort_nodes;
internal String8 *g_sort_own;
internal int cmp_sibling_name(void const *a, void const *b) {
    u32 x = *(u32 const*)a, y = *(u32 const*)b;
    u32 px = g_sort_nodes[x].parent, py = g_sort_nodes[y].parent;
    if (px != py) return px < py ? -1 : 1;
    int c = Str8Cmp(g_sort_own[x], g_sort_own[y]);
    if (c) return c;
    return (x > y) - (x < y);       /* in source order */
}

internal void assemble(Project *p, PFile *f) {
    Arena *arena = p->arena;
    f->node_count = f->name_count = f->site_count = 0;
    f->nodes = 0; f->names = 0; f->sites = 0;
    if (!f->lines || !f->def_count) {
        for (u32 i = 0; i < f->ref_count; i++) f->refs[i].node = NONE;
        return;
    }

    u32 *line_at = PushArrayNoZero(arena, u32, f->lines + 2);   /* byte where line k+1 starts */
    {
        u32 l = 0;
        line_at[l++] = 0;
        for (usize i = 0; i < f->text.size && l <= f->lines; i++) if (f->text.str[i] == '\n') line_at[l++] = (u32)i + 1;
        while (l <= f->lines + 1) line_at[l++] = (u32)f->text.size;
    }

    sort_(f->defs, f->def_count, sizeof(FDef), cmp_fdef);

    u32 cap = f->def_count * 2 + 2;
    PNode *nodes = PushArray(arena, PNode, cap);
    u32   *last_child = PushArrayNoZero(arena, u32, cap + 1);   /* [0] is the file's */
    PName *names = PushArray(arena, PName, f->def_count + f->alias_count + 1);
    PSite *sites = PushArray(arena, PSite, f->def_count + 1);
    u32 nn = 0, name_n = 0, site_n = 0;
    for (u32 i = 0; i <= cap; i++) last_child[i] = NONE;
    u32 stack[64], depth = 0;

    for (u32 i = 0; i < f->def_count; i++) {
        FDef d = f->defs[i];
        if (d.line0 < 1) d.line0 = 1;
        if (d.line1 > f->lines) d.line1 = f->lines;
        if (d.line1 < d.line0) continue;
        while (depth && nodes[stack[depth-1]].line1 < d.line0) depth--;
        u32 up = depth ? stack[depth-1] : NONE;
        if (up != NONE && d.line1 > nodes[up].line1) d.line1 = nodes[up].line1;
        /* the same lines as the node around it, or sharing a line with the
         * node before it: not a place of its own, only another name */
        u32 prev = last_child[up == NONE ? 0 : up + 1];
        u32 merge = NONE;
        if (up != NONE && d.line0 == nodes[up].line0 && d.line1 == nodes[up].line1) merge = up;
        else if (prev != NONE && d.line0 <= nodes[prev].line1) merge = prev;
        if (merge != NONE) {
            if (d.name_line) { sites[site_n].name = d.name; sites[site_n].line = d.name_line; sites[site_n].col = d.name_col; sites[site_n++].node = merge; }
            if (!d.anon && d.name.size && !Str8Match(d.name, nodes[merge].name)) {
                names[name_n].name = d.name; names[name_n].node = merge; names[name_n].member = d.member; names[name_n++].private = d.private;
            }
            continue;
        }
        /* a signature and its clauses: one name, one kind, nothing between */
        if (prev != NONE && !d.anon && !nodes[prev].anon && Str8Match(nodes[prev].name, d.name)
            && Str8Match(nodes[prev].kind, d.kind) && blank_lines(f->text, line_at, nodes[prev].line1 + 1, d.line0 - 1)) {
            nodes[prev].line1 = d.line1;
            if (d.name_line) { sites[site_n].name = d.name; sites[site_n].line = d.name_line; sites[site_n].col = d.name_col; sites[site_n++].node = prev; }
            if (depth < ArrayCount(stack)) stack[depth++] = prev;
            continue;
        }
        if (depth == ArrayCount(stack) || nn == cap) continue;
        PNode *n = &nodes[nn];
        n->kind = d.kind; n->name = d.name; n->line0 = d.line0; n->line1 = d.line1;
        n->parent = up; n->anon = d.anon; n->private = d.private; n->seq = d.seq; n->member = d.member;
        if (!d.anon && d.name.size) { names[name_n].name = d.name; names[name_n].node = nn; names[name_n].member = d.member; names[name_n++].private = d.private; }
        if (d.name_line) { sites[site_n].name = d.name; sites[site_n].line = d.name_line; sites[site_n].col = d.name_col; sites[site_n++].node = nn; }
        last_child[up == NONE ? 0 : up + 1] = nn;
        stack[depth++] = nn;
        nn++;
    }
    u32 def_nodes = nn;

    /* the innermost definition on each line */
    u32 *owner = PushArrayNoZero(arena, u32, f->lines + 2);
    for (u32 l = 0; l <= f->lines + 1; l++) owner[l] = NONE;
    for (u32 i = 0; i < def_nodes; i++)
        for (u32 l = nodes[i].line0; l <= nodes[i].line1; l++) owner[l] = i;

    for (u32 i = 0; i < f->alias_count; i++) {
        FAlias *a = &f->aliases[i];
        u32 at = a->line >= 1 && a->line <= f->lines ? owner[a->line] : NONE;
        if (at == NONE || Str8Match(nodes[at].name, a->name)) continue;
        names[name_n].name = a->name; names[name_n].node = at; names[name_n].member = nodes[at].member; names[name_n++].private = nodes[at].private;
    }

    /* ids: the file's path, #, then the names down to the node. A second
     * of the same name beside the first is ~2, and so on. */
    {
        String8 *own = PushArrayNoZero(arena, String8, def_nodes + 1);
        u32 *by_name = PushArrayNoZero(arena, u32, def_nodes + 1);
        u32 *nth = PushArray(arena, u32, def_nodes + 1);
        for (u32 i = 0; i < def_nodes; i++) {
            own[i] = nodes[i].name.size ? nodes[i].name : Str8Cat2(arena, Str8Lit("@"), nodes[i].kind);
            by_name[i] = i;
        }
        g_sort_nodes = nodes; g_sort_own = own;
        sort_(by_name, def_nodes, sizeof(u32), cmp_sibling_name);
        for (u32 k = 0; k < def_nodes; k++) {
            u32 i = by_name[k];
            b32 same = k && nodes[by_name[k-1]].parent == nodes[i].parent && Str8Match(own[by_name[k-1]], own[i]);
            nth[i] = same ? nth[by_name[k-1]] + 1 : 1;
        }
        for (u32 i = 0; i < def_nodes; i++) {       /* parents come before their children */
            PNode *n = &nodes[i];
            String8 up = n->parent == NONE ? Str8Cat2(arena, f->path, Str8Lit("#"))
                                           : Str8Cat2(arena, nodes[n->parent].id, Str8Lit("."));
            n->id = nth[i] > 1 ? Str8F(arena, "%.*s%.*s~%u", Str8Expand(up), Str8Expand(own[i]), nth[i])
                               : Str8Cat2(arena, up, own[i]);
        }
    }

    /* text nodes for the lines of a container that no child covers */
    for (u32 c = 0; c <= def_nodes; c++) {
        u32 container = c == def_nodes ? NONE : c;
        if (last_child[container == NONE ? 0 : container + 1] == NONE) continue;
        u32 from = container == NONE ? 1 : nodes[container].line0;
        u32 to   = container == NONE ? f->lines : nodes[container].line1;
        String8 up = container == NONE ? Str8Cat2(arena, f->path, Str8Lit("#"))
                                       : Str8Cat2(arena, nodes[container].id, Str8Lit("."));
        String8 after = {0};
        u32 line = from;
        b32 first = b_true;
        for (u32 k = 0; k <= def_nodes; k++) {
            b32 end = k == def_nodes;
            if (!end && nodes[k].parent != container) continue;
            u32 g0 = line, g1 = end ? to : nodes[k].line0 - 1;
            while (g0 <= g1 && blank_lines(f->text, line_at, g0, g0)) g0++;
            while (g1 >= g0 && blank_lines(f->text, line_at, g1, g1)) g1--;
            if (g0 <= g1 && nn < cap) {
                PNode *n = &nodes[nn++];
                n->kind = Str8Lit("text");
                n->line0 = g0; n->line1 = g1; n->parent = container; n->gap = b_true; n->anon = b_true;
                n->id = first ? Str8Cat2(arena, up, Str8Lit("@head"))
                              : Str8F(arena, "%.*s@after:%.*s", Str8Expand(up), Str8Expand(after));
                for (u32 l = g0; l <= g1; l++) owner[l] = nn - 1;
            }
            if (end) break;
            first = b_false;
            after = Str8Skip(nodes[k].id, up.size);
            line = nodes[k].line1 + 1;
        }
    }
    for (u32 i = 0; i < nn; i++) node_finish(arena, &nodes[i], f->text, line_at);

    for (u32 i = 0; i < f->ref_count; i++) {
        PRef *r = &f->refs[i];
        r->node = r->line >= 1 && r->line <= f->lines ? owner[r->line] : NONE;
    }
    f->nodes = nodes; f->node_count = nn;
    f->names = names; f->name_count = name_n;
    f->sites = sites; f->site_count = site_n;
}

/* ---- running the plugins ---- */

internal u32 file_find(Project *p, String8 path) {
    u32 lo = 0, hi = p->file_count;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        int c = Str8Cmp(p->files[mid].path, path);
        if (!c) return mid;
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return NONE;
}

#define PUSH_GROW(arena, arr, count, cap, T) do {                       \
        if ((count) == (cap)) {                                         \
            u32 ncap_ = (cap) ? (cap) * 2 : 16;                         \
            T *grown_ = PushArrayNoZero((arena), T, ncap_);             \
            if (count) MemCopy(grown_, (arr), sizeof(T) * (count));     \
            (arr) = grown_; (cap) = ncap_;                              \
        }                                                               \
    } while (0)

internal void capture_file(Project *p, PFile *f, u8 *from, u8 *to) {
    if (!p->capture || !f || to <= from) return;
    b32 open_end = to[-1] != '\n';
    OutF(p->capture, "F\t%.*s\t%.*s\t%llu\n", Str8Expand(f->hash), Str8Expand(p->capture_cmd), (unsigned long long)((usize)(to - from) + (open_end ? 1 : 0)));
    OutStr(p->capture, Str8(from, (usize)(to - from)));
    if (open_end) OutStr(p->capture, Str8Lit("\n"));
}

internal void parse_answer(Project *p, String8 out, String8 who, b32 header_seen) {
    Arena *arena = p->arena;
    /* kept whole with the project: the names in it are used where they
     * are, not copied one by one */
    out = Str8Copy(arena, out);
    PFile *f = 0;
    u8 *seg = 0, *end = out.str + out.size;    /* where the lines of the file being read began */
    u32 def_cap = 0, alias_cap = 0, ref_cap = 0, imp_cap = 0;
    b32 header = header_seen;
    u8 *paint_from = 0;     /* where the colours of the file being read begin */
    while (out.size) {
        String8 line = Str8Eat(&out, '\n');
        u8 *line_end = line.str + line.size;
        if (!line.size) continue;
        /* a colour (most lines are): noted where it is, read later (Proj_Paint) */
        if (f && header && line.size > 2 && line.str[0] == 'p' && line.str[1] == '\t') {
            if (!paint_from) paint_from = line.str;
            f->paint_raw = Str8(paint_from, (usize)(line_end - paint_from));
            continue;
        }
        String8 fld[8];
        u32 nf = 0;
        while (nf < ArrayCount(fld)) {
            b32 last = Str8FindByte(line, '\t') == STR8_NOT_FOUND;
            fld[nf++] = Str8Eat(&line, '\t');
            if (last) break;
        }
        String8 r = fld[0];
        if (Str8Match(r, Str8Lit("lopan-front"))) { header = nf >= 2 && Str8ToU64(fld[1], 10) == 1; if (header) continue; }
        if (!header) {
            if (b_true) {
                OS_EPrintF("warning: `%.*s` does not speak the frontend protocol; ignored\n", Str8Expand(who));
                return;
            }
            header = b_true;
            continue;
        }
        if (Str8Match(r, Str8Lit("f")) && nf >= 2) {
            capture_file(p, f, seg, fld[0].str);
            seg = out.size ? out.str : end;
            u32 at = file_find(p, field(arena, fld[1]));
            f = at != NONE && p->files[at].dirty ? &p->files[at] : 0;
            def_cap = alias_cap = ref_cap = imp_cap = 0;
            paint_from = 0;
            if (f) {
                f->def_count = f->alias_count = f->ref_count = f->imp_count = f->paint_count = 0;
                f->paint_raw = Str8(0, 0);
                /* how many of each this file has, so each array is made once at its size:
                 * grown by doubling in an arena, every smaller copy would stay behind */
                u32 nd = 0, na = 0, nr = 0, ni = 0;
                for (String8 ahead = out; ahead.size;) {
                    String8 l = Str8Eat(&ahead, '\n');
                    if (l.size < 2 || l.str[1] != '\t') continue;
                    u8 c = l.str[0];
                    if (c == 'f') break;
                    nd += c == 'd'; na += c == 'a'; nr += c == 'r'; ni += c == 'i';
                }
                if (nd) { f->defs = PushArrayNoZero(arena, FDef, nd);      def_cap = nd; }
                if (na) { f->aliases = PushArrayNoZero(arena, FAlias, na); alias_cap = na; }
                if (nr) { f->refs = PushArrayNoZero(arena, PRef, nr);      ref_cap = nr; }
                if (ni) { f->imps = PushArrayNoZero(arena, FImp, ni);      imp_cap = ni; }
            }
            continue;
        }
        if (!f) continue;
        if (Str8Match(r, Str8Lit("d")) && nf >= 5) {
            PUSH_GROW(arena, f->defs, f->def_count, def_cap, FDef);
            FDef *d = &f->defs[f->def_count++];
            MemZero(d, sizeof(*d));
            d->kind  = field(arena, fld[1]);
            d->line0 = (u32)Str8ToU64(fld[2], 10);
            d->line1 = (u32)Str8ToU64(fld[3], 10);
            d->name  = field(arena, fld[4]);
            String8 flags = nf > 5 ? fld[5] : Str8(0, 0);
            for (usize k = 0; k < flags.size; k++) {
                if (flags.str[k] == 'a') d->anon = b_true;
                if (flags.str[k] == 'p') d->private = b_true;
                if (flags.str[k] == 's') d->seq = b_true;
                if (flags.str[k] == 'm') d->member = b_true;
            }
            if (!d->name.size) d->anon = b_true;
            if (nf >= 8) { d->name_line = (u32)Str8ToU64(fld[6], 10); d->name_col = (u32)Str8ToU64(fld[7], 10); }
        } else if (Str8Match(r, Str8Lit("a")) && nf >= 3) {
            PUSH_GROW(arena, f->aliases, f->alias_count, alias_cap, FAlias);
            FAlias *a = &f->aliases[f->alias_count++];
            a->line = (u32)Str8ToU64(fld[1], 10);
            a->name = field(arena, fld[2]);
        } else if (Str8Match(r, Str8Lit("r")) && nf >= 5) {
            PUSH_GROW(arena, f->refs, f->ref_count, ref_cap, PRef);
            PRef *x = &f->refs[f->ref_count++];
            x->type = field(arena, fld[1]);
            x->line = (u32)Str8ToU64(fld[2], 10);
            x->col  = (u32)Str8ToU64(fld[3], 10);
            x->name = field(arena, fld[4]);
            x->node = NONE;
            x->member = nf > 5 && Str8FindByte(fld[5], 'm') != STR8_NOT_FOUND;
            x->qual = nf > 6 ? field(arena, fld[6]) : Str8(0, 0);
        } else if (Str8Match(r, Str8Lit("p")) && nf >= 5) {
            /* Colours are half of what a frontend says, and only a file whose
             * text is shown needs them: the lines are kept as they are (in
             * the answer, which is kept), and read when asked for. */
            if (!paint_from) paint_from = fld[0].str;
            f->paint_raw = Str8(paint_from, (usize)(line_end - paint_from));
        } else if (Str8Match(r, Str8Lit("i")) && nf >= 3) {
            PUSH_GROW(arena, f->imps, f->imp_count, imp_cap, FImp);
            FImp *im = &f->imps[f->imp_count++];
            im->line   = (u32)Str8ToU64(fld[1], 10);
            im->target = field(arena, fld[2]);
            im->passed = nf > 3 && Str8FindByte(fld[3], 'x') != STR8_NOT_FOUND;
            im->qualified = nf > 3 && Str8FindByte(fld[3], 'q') != STR8_NOT_FOUND;
            im->alias = nf > 4 ? field(arena, fld[4]) : Str8(0, 0);
        }
    }
    capture_file(p, f, seg, end);
}

/* ---- what the frontends said, kept between runs ---- */

internal int cmp_kept(void const *a, void const *b) { return Str8Cmp(((Kept const*)a)->key, ((Kept const*)b)->key); }

/* everything a frontend's answer depends on besides the file: the table,
 * the grammars and queries, the plugins beside this program */
internal String8 kept_stamp(Project *p, Arena *arena) {
    Out o = OutMake();
    OutStr(&o, p->grain);
    String8 dirs[2] = { p->home, Str8PathDir(OS_ExePath(arena)) };
    for (u32 d = 0; d < 2; d++) {
        if (!dirs[d].size) continue;
        /* where it is installed counts too: in a store every file has the same date */
        OutStr(&o, Str8Lit("\n")); OutStr(&o, dirs[d]);
        OS_DirEntries es = OS_DirListKinds(arena, dirs[d]);
        for (u32 i = 0; i < es.count; i++) {
            OS_Stat st = OS_StatPath(Str8PathJoin(arena, dirs[d], es.names[i]));
            if (st.kind != OS_Kind_File) continue;
            OutF(&o, "\n%.*s %llu %llu", Str8Expand(es.names[i]), (unsigned long long)st.size, (unsigned long long)st.mtime);
        }
    }
    String8 stamp = HashToHex(arena, HashBytes(OutString(&o)));
    ArenaRelease(o.arena);
    return stamp;
}

internal void kept_load(Project *p) {
    p->kept_first = b_true;
    p->kept_stamp = kept_stamp(p, p->arena);
    String8 path = Proj_CachePath(p, p->arena, "parsed");
    if (!path.size) return;
    p->kept_arena = ArenaAlloc(GB(8));
    String8 all = OS_FileRead(p->kept_arena, path);
    String8 head = Str8Eat(&all, '\n');
    String8 magic = Str8Eat(&head, '\t');
    if (!Str8Match(magic, Str8Lit("lopan-parsed 1")) || !Str8Match(head, p->kept_stamp)) return;
    u32 cap = 0;
    while (all.size) {
        String8 line = Str8Eat(&all, '\n');
        String8 tag = Str8Eat(&line, '\t'), hash = Str8Eat(&line, '\t'), cmd = Str8Eat(&line, '\t');
        usize n = (usize)Str8ToU64(line, 10);
        if (!Str8Match(tag, Str8Lit("F")) || n > all.size) break;      /* cut short: what is whole is kept */
        PUSH_GROW(p->kept_arena, p->kept, p->kept_count, cap, Kept);
        Kept *k = &p->kept[p->kept_count++];
        k->key = Str8(hash.str, (usize)(cmd.str + cmd.size - hash.str));     /* "hash<tab>cmd", as written */
        k->raw = Str8Prefix(all, n);
        k->used = b_false;
        all = Str8Skip(all, n);
    }
    sort_(p->kept, p->kept_count, sizeof(Kept), cmp_kept);
}

internal Kept *kept_find(Project *p, String8 hash, String8 cmd) {
    if (!p->kept_count) return 0;
    u8 buf[160];
    if (hash.size + cmd.size + 1 > sizeof(buf)) return 0;
    MemCopy(buf, hash.str, hash.size); buf[hash.size] = '\t'; MemCopy(buf + hash.size + 1, cmd.str, cmd.size);
    String8 key = Str8(buf, hash.size + 1 + cmd.size);
    u32 lo = 0, hi = p->kept_count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        int c = Str8Cmp(p->kept[mid].key, key);
        if (c == 0) return &p->kept[mid];
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return 0;
}

/* After the first refresh: the file is written again with what was of use
 * and what is new, so it does not keep every version a file ever had.
 * After later ones: what is new is added at its end. */
internal void kept_store(Project *p, Out *fresh) {
    Arena *arena = ArenaAlloc(MB(1));
    String8 path = Proj_CachePath(p, arena, "parsed");
    if (path.size && p->kept_first) {
        u32 unused = 0;
        for (u32 i = 0; i < p->kept_count; i++) if (!p->kept[i].used) unused++;
        b32 there = p->kept_count != 0;
        if (!there || unused || OutString(fresh).size) {
            Out o = OutMake();
            OutF(&o, "lopan-parsed 1\t%.*s\n", Str8Expand(p->kept_stamp));
            for (u32 i = 0; i < p->kept_count; i++) {
                Kept *k = &p->kept[i];
                if (!k->used) continue;
                OutF(&o, "F\t%.*s\t%llu\n", Str8Expand(k->key), (unsigned long long)k->raw.size);
                OutStr(&o, k->raw);
            }
            OutStr(&o, OutString(fresh));
            OS_MakeDirs(Str8PathDir(path));
            OS_FileWrite(path, OutString(&o));
            ArenaRelease(o.arena);
        }
    } else if (path.size && OutString(fresh).size) {
        OS_FileAppend(path, OutString(fresh));
    }
    if (p->kept_first) {
        if (p->kept_arena) ArenaRelease(p->kept_arena);
        p->kept_arena = 0; p->kept = 0; p->kept_count = 0;
        p->kept_first = b_false;
    }
    ArenaRelease(arena);
}

internal PFile *g_sort_files;
internal int cmp_file_size(void const *a, void const *b) {
    u32 x = *(u32 const*)a, y = *(u32 const*)b;
    u64 sx = g_sort_files[x].size, sy = g_sort_files[y].size;
    if (sx != sy) return sx > sy ? -1 : 1;
    return (x > y) - (x < y);
}

internal u32 run_frontends(Project *p) {
    u32 parsed = 0;
    Out fresh = OutMake();
    OS_SetEnv("LOPAN_HOME", p->home);
    for (u32 c = 0; c < p->cmd_count; c++) {
        /* the files of this frontend, dealt out to as many runs as there
         * are processors: its work is all in reading code, file by file.
         * Dealt by size, biggest first, so the runs end together. */
        Arena *scratch = ArenaAlloc(GB(1));
        u32 *mine = PushArrayNoZero(scratch, u32, p->file_count + 1), n = 0;
        for (u32 i = 0; i < p->file_count; i++) {
            PFile *f = &p->files[i];
            if (!f->dirty || f->front != c || !f->lines) continue;
            /* a path with a newline in it cannot be passed on a line */
            if (Str8FindByte(f->path, '\n') != STR8_NOT_FOUND) continue;
            f->def_count = f->alias_count = f->ref_count = f->imp_count = f->paint_count = 0;
            f->paint_raw = Str8(0, 0);
            mine[n++] = i;
        }
        FrontCmd *fc = &p->cmds[c];
        if (fc->missing) n = 0;
        String8 cmd_key = HashToHex(scratch, HashBytes(fc->line));
        /* files read before, by this frontend as it is now: its answer was kept */
        if (n && p->kept_count) {
            Out again = OutMake();
            OutStr(&again, Str8Lit("lopan-front 1\n"));
            u32 left = 0;
            for (u32 k = 0; k < n; k++) {
                PFile *f = &p->files[mine[k]];
                Kept *kept = Str8FindByte(f->path, '\t') == STR8_NOT_FOUND && Str8FindByte(f->path, '\\') == STR8_NOT_FOUND
                           ? kept_find(p, f->hash, cmd_key) : 0;
                if (!kept) { mine[left++] = mine[k]; continue; }
                kept->used = b_true;
                OutStr(&again, Str8Lit("f\t")); OutStr(&again, f->path); OutStr(&again, Str8Lit("\n"));
                OutStr(&again, kept->raw);
            }
            if (left < n) parse_answer(p, OutString(&again), fc->line, b_true);
            ArenaRelease(again.arena);
            n = left;
        }
        p->capture_cmd = cmd_key;
        if (n && n <= 8 && fc->serves && p->keep_running) {
            /* a few files, and a frontend that stays: no start-up to pay */
            if (!fc->proc.pid) {
                String8 argv[40];
                for (u32 k = 0; k < fc->argc; k++) argv[k] = fc->argv[k];
                argv[fc->argc] = Str8Lit("--serve");
                fc->proc = OS_ProcStart(argv, fc->argc + 1, p->root, p->quiet);
            }
            Out list = OutMake();
            for (u32 k = 0; k < n; k++) { OutStr(&list, p->files[mine[k]].path); OutStr(&list, Str8Lit("\n")); }
            OutStr(&list, Str8Lit("\n"));
            String8 answer;
            if (OS_ProcAsk(&fc->proc, scratch, OutString(&list), Str8Lit("."), &answer)) {
                p->capture = p->keeps ? &fresh : 0;
                parse_answer(p, answer, fc->line, b_true);
                p->capture = 0;
                parsed += n;
                n = 0;
            } else {
                OS_ProcStop(&fc->proc);         /* it died: the usual way, below */
                fc->serves = b_false;
            }
            ArenaRelease(list.arena);
        }
        if (n) {
            u32 runs = Min(OS_CpuCount(), (n + 15) / 16);
            if (runs > 32) runs = 32;
            if (runs < 1) runs = 1;
            g_sort_files = p->files;
            sort_(mine, n, sizeof(u32), cmp_file_size);
            Out lists[32];
            u64 load[32] = {0};
            String8 inputs[32], outputs[32];
            Arena *arenas[32];
            for (u32 r = 0; r < runs; r++) lists[r] = OutMake();
            for (u32 k = 0; k < n; k++) {
                u32 least = 0;
                for (u32 r = 1; r < runs; r++) if (load[r] < load[least]) least = r;
                OutStr(&lists[least], p->files[mine[k]].path); OutStr(&lists[least], Str8Lit("\n"));
                load[least] += p->files[mine[k]].size + 2000;
            }
            for (u32 r = 0; r < runs; r++) inputs[r] = OutString(&lists[r]);
            i32 codes[32];
        u32 ok = OS_RunMany(p->cmds[c].argv, p->cmds[c].argc, p->root, p->quiet, runs, inputs, outputs, arenas, codes);
            /* exit 3 or not found: this frontend is not installed. Its files
             * are text, and it is not asked again. Anything else is said once. */
            for (u32 r = 0; r < runs && ok != runs; r++) {
                if (codes[r] == 3 || codes[r] == 127) fc->missing = b_true;
                else if (codes[r] != 0 && !fc->warned && !p->quiet) {
                    fc->warned = b_true;
                    OS_EPrintF("warning: frontend `%.*s` failed (exit %d); its files are shown as text\n", Str8Expand(fc->line), codes[r]);
                }
            }
            for (u32 r = 0; r < runs; r++) {
                p->capture = p->keeps && codes[r] == 0 ? &fresh : 0;        /* an answer cut short is not kept */
                parse_answer(p, outputs[r], p->cmds[c].line, b_false);
                p->capture = 0;
                ArenaRelease(arenas[r]);
                ArenaRelease(lists[r].arena);
            }
            parsed += n;
        }
        ArenaRelease(scratch);
    }
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        if (!f->dirty) continue;
        sort_(f->refs, f->ref_count, sizeof(PRef), cmp_pref);
        assemble(p, f);
        f->dirty = b_false;
    }
    if (p->keeps) kept_store(p, &fresh);

    ArenaRelease(fresh.arena);
    return parsed;
}

/* ---- git: which files changed together ---- */

internal void cochange_in(Project *p, String8 prefix) {
    Arena *arena = p->arena;
    String8 where = prefix.size ? Str8PathJoin(arena, p->root, prefix) : p->root;
    String8 argv[] = {
        Str8Lit("git"), Str8Lit("-C"), where, Str8Lit("-c"), Str8Lit("core.quotepath=off"),
        Str8Lit("log"), Str8Lit("--no-merges"), Str8Lit("--name-only"), Str8Lit("--format=%x01"),
        Str8Lit("-n"), Str8Lit(PROJ_MAX_COMMITS),
        /* a directory inside a repository: its commits only, its files named from it */
        Str8Lit("--relative"), Str8Lit("--"), Str8Lit("."),
    };
    i32 code;
    Arena *log_arena = ArenaAlloc(GB(4));
    String8 log = OS_RunCapture(log_arena, argv, ArrayCount(argv), &code);
    if (code != 0) { ArenaRelease(log_arena); return; }

    Arena *pair_arena = ArenaAlloc(GB(4));
    u64 *pairs = (u64*)pair_arena->base;
    u64  pair_count = 0;
    u32  files[PROJ_MAX_COMMIT_FILES];
    u32  n = 0;
    b32  too_many = b_false;
    for (;;) {
        b32 end = log.size == 0;
        String8 line = Str8Eat(&log, '\n');
        if (end || (line.size && line.str[0] == 1)) {
            if (!too_many) for (u32 i = 0; i < n; i++) for (u32 j = i + 1; j < n; j++) {
                u32 a = Min(files[i], files[j]), b = Max(files[i], files[j]);
                if (a == b) continue;
                *(u64*)ArenaPush(pair_arena, sizeof(u64)) = (u64)a << 32 | b;
                pair_count++;
            }
            n = 0;
            too_many = b_false;
            if (end) break;
            continue;
        }
        if (!line.size) continue;
        u32 at = file_find(p, prefix.size ? Str8PathJoin(log_arena, prefix, line) : line);
        if (at == NONE) continue;
        if (n == PROJ_MAX_COMMIT_FILES) too_many = b_true; else files[n++] = at;
    }
    sort_(pairs, pair_count, sizeof(u64), cmp_u64);
    for (u64 i = 0; i < pair_count;) {
        u64 j = i;
        while (j < pair_count && pairs[j] == pairs[i]) j++;
        if (j - i >= 2) {
            PUSH_GROW(arena, p->pairs, p->pair_count, p->pair_cap, CoPair);
            CoPair *cp = &p->pairs[p->pair_count++];
            cp->a = Str8Copy(arena, p->files[pairs[i] >> 32].path);
            cp->b = Str8Copy(arena, p->files[pairs[i] & 0xffffffffu].path);
            cp->count = (u32)(j - i);
        }
        i = j;
    }
    ArenaRelease(pair_arena);
    ArenaRelease(log_arena);
}

internal void cochange(Project *p) {
    for (u32 i = 0; i < p->repo_count; i++) cochange_in(p, p->repos[i]);
}

/* ---- git: what is not committed ---- */

/* The lines that differ from the last commit, from `git diff -U0 HEAD`,
 * and files git does not know yet. Kept per refresh; the index marks the
 * smallest nodes over those lines (attribute `changed`). */
internal void uncommitted(Project *p) {
    if (!p->hunk_arena) p->hunk_arena = ArenaAlloc(GB(1));
    ArenaClear(p->hunk_arena);
    p->hunks = (Hunk*)p->hunk_arena->base;
    p->hunk_count = 0;
    if (!p->in_git) return;
    Arena *arena = ArenaAlloc(GB(2));
    Arena *strings = ArenaAlloc(GB(1));
    Hunk *list = PushArrayNoZero(arena, Hunk, 1);
    u32 count = 0;
    for (u32 rp = 0; rp < p->repo_count; rp++) {
    String8 prefix = p->repos[rp];
    String8 where = prefix.size ? Str8PathJoin(strings, p->root, prefix) : p->root;
    {
        String8 argv[] = { Str8Lit("git"), Str8Lit("-C"), where, Str8Lit("-c"), Str8Lit("core.quotepath=off"),
                           Str8Lit("diff"), Str8Lit("-U0"), Str8Lit("--no-color"), Str8Lit("--no-ext-diff"), Str8Lit("--relative"), Str8Lit("HEAD"), Str8Lit("--") };
        i32 code;
        Arena *out_arena = ArenaAlloc(GB(2));
        String8 out = OS_RunCapture(out_arena, argv, ArrayCount(argv), &code);
        String8 path = {0};
        while (code == 0 && out.size) {
            String8 line = Str8Eat(&out, '\n');
            if (Str8HasPrefix(line, Str8Lit("+++ "))) {
                path = Str8Skip(line, 4);
                if (Str8HasPrefix(path, Str8Lit("b/"))) path = prefix.size ? Str8PathJoin(strings, prefix, Str8Skip(path, 2)) : Str8Copy(strings, Str8Skip(path, 2));
                else path = Str8(0, 0);                 /* /dev/null: the file is gone */
            } else if (Str8HasPrefix(line, Str8Lit("@@ ")) && path.size) {
                /* @@ -a,b +c,d @@ : d lines from c are new (d = 0: lines were only removed, before c + 1) */
                usize plus = Str8FindByte(line, '+');
                if (plus == STR8_NOT_FOUND) continue;
                String8 rest = Str8Skip(line, plus + 1);
                String8 nums = Str8Eat(&rest, ' ');
                String8 start = Str8Eat(&nums, ',');
                u32 c = (u32)Str8ToU64(start, 10), d = nums.size ? (u32)Str8ToU64(nums, 10) : 1;
                Hunk *h = PushStruct(arena, Hunk);
                Unused(h);
                list[count].path = path;
                list[count].line0 = d ? c : (c ? c : 1);
                list[count].line1 = d ? c + d - 1 : (c ? c : 1);
                count++;
            }
        }
        ArenaRelease(out_arena);
    }
    {
        String8 argv[] = { Str8Lit("git"), Str8Lit("-C"), where, Str8Lit("ls-files"), Str8Lit("-z"), Str8Lit("--others"), Str8Lit("--exclude-standard") };
        i32 code;
        Arena *out_arena = ArenaAlloc(GB(1));
        String8 out = OS_RunCapture(out_arena, argv, ArrayCount(argv), &code);
        while (code == 0 && out.size) {
            String8 path = Str8Eat(&out, 0);
            if (!path.size) continue;
            PushStruct(arena, Hunk);
            list[count].path = prefix.size ? Str8PathJoin(strings, prefix, path) : Str8Copy(strings, path);
            list[count].line0 = list[count].line1 = 0;
            count++;
        }
        ArenaRelease(out_arena);
    }
    }
    /* the array first, then its strings behind it */
    for (u32 i = 0; i < count; i++) *PushStruct(p->hunk_arena, Hunk) = list[i];
    for (u32 i = 0; i < count; i++) p->hunks[i].path = Str8Copy(p->hunk_arena, list[i].path);
    p->hunk_count = count;
    ArenaRelease(arena);
    ArenaRelease(strings);
}

/* ---- open, refresh ---- */

Project *Proj_Open(String8 root, String8 grain, u32 flags) {
    Arena *arena = ArenaAlloc(GB(64));
    Project *p = PushStruct(arena, Project);
    p->arena = arena;
    p->file_arena = ArenaAlloc(GB(4));
    String8 real = OS_RealPath(arena, root);
    if (!real.size || OS_StatPath(real).kind != OS_Kind_Dir) OS_DieF("%.*s is not a directory", Str8Expand(root));
    p->root  = real;
    p->name  = base_of(real);
    p->grain = Str8Copy(arena, grain);
    p->quiet = (flags & Proj_Quiet) != 0;
    p->home  = Lopan_Home(arena);
    load_frontends(p);
    p->keeps = !(flags & Proj_NoCache);
    if (p->keeps) kept_load(p);
    Proj_Refresh(p);
    if (p->in_git) cochange(p);
    return p;
}

void Proj_SetQuiet(Project *p, b32 quiet) { p->quiet = quiet; }

/* the languages this project has files in but no frontend installed for,
 * as "go, rust"; empty when there are none */
String8 Proj_Missing(Project *p, Arena *arena) {
    Out o = { arena };
    u8 *start = arena->base + arena->pos;
    u32 count = 0;
    for (u32 c = 0; c < p->cmd_count; c++) {
        FrontCmd *fc = &p->cmds[c];
        if (!fc->missing) continue;
        usize k = fc->line.size;
        while (k > 0 && fc->line.str[k-1] != ' ' && fc->line.str[k-1] != '\t') k--;
        if (count++) OutStr(&o, Str8Lit(", "));
        OutStr(&o, Str8Skip(fc->line, k));
    }
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* for a program that stays open: frontends that can are kept running, so a
 * changed file costs its parse and not the frontend's start-up */
/* What to watch: every directory files of the project are in (a new or
 * removed file changes its directory), and the .git directories, for a
 * commit or a change of what is staged. */
internal void watch_dirs(Project *p) {
    if (!p->watch) return;
    Arena *arena = ArenaAlloc(GB(1));
    String8 *dirs = PushArrayNoZero(arena, String8, p->file_count + p->repo_count + 34);
    u32 n = 0;
    dirs[n++] = p->root;
    String8 last = {0};
    for (u32 i = 0; i < p->file_count; i++) {
        String8 d = Str8PathDir(p->files[i].path);
        if (!d.size || Str8Match(d, Str8Lit(".")) || Str8Match(d, last)) continue;
        /* every directory on the way down: a file can appear in one that held only directories */
        for (usize k = 0; k <= d.size; k++) {
            if (k < d.size && d.str[k] != '/') continue;
            String8 up = Str8Prefix(d, k);
            if (last.size >= up.size && Str8Match(Str8Prefix(last, up.size), up) && (last.size == up.size || last.str[up.size] == '/')) continue;
            dirs[n++] = Str8PathJoin(arena, p->root, up);
        }
        last = d;
    }
    for (u32 r = 0; r < p->repo_count; r++) {
        String8 at = p->repos[r].size ? Str8PathJoin(arena, p->root, p->repos[r]) : p->root;
        for (u32 up = 0; up < 32 && at.size > 1; up++) {
            String8 git = Str8PathJoin(arena, at, Str8Lit(".git"));
            if (OS_StatPath(git).kind == OS_Kind_Dir) { dirs[n++] = git; break; }
            if (OS_StatPath(git).kind != OS_Kind_None) break;          /* a worktree's .git file: not watched */
            at = Str8PathDir(at);
        }
    }
    OS_WatchDirs(p->watch, dirs, n);
    ArenaRelease(arena);
}

void Proj_KeepRunning(Project *p) {
    p->keep_running = b_true;
    /* a program that stays: told what changes, instead of looking every time */
    if (!p->watch) { p->watch = OS_WatchMake(); watch_dirs(p); }
    OS_SetEnv("LOPAN_HOME", p->home);
    for (u32 c = 0; c < p->cmd_count; c++) {
        FrontCmd *fc = &p->cmds[c];
        if (!fc->serves || fc->proc.pid || fc->missing) continue;
        b32 used = b_false;
        for (u32 i = 0; i < p->file_count && !used; i++) used = p->files[i].front == c;
        if (!used) continue;
        String8 argv[40];
        for (u32 k = 0; k < fc->argc; k++) argv[k] = fc->argv[k];
        argv[fc->argc] = Str8Lit("--serve");
        fc->proc = OS_ProcStart(argv, fc->argc + 1, p->root, p->quiet);
    }
}
String8 Proj_Root(Project *p) { return p->root; }
u64 Proj_LastMs(Project *p) { return p->last_ms; }
u32 Proj_LastParsed(Project *p) { return p->last_parsed; }
u32 Proj_FrontendCount(Project *p) { return p->cmd_count; }

Paint *Proj_Paint(Project *p, String8 path, u32 *count) {
    u32 at = file_find(p, path);
    if (at == NONE) { *count = 0; return 0; }
    PFile *f = &p->files[at];
    if (f->paint_raw.size) {
        /* first asked for: read from the frontend's lines (any other record among them is passed over) */
        String8 rest = f->paint_raw;
        u32 cap = 1;
        for (usize i = 0; i < rest.size; i++) cap += rest.str[i] == '\n';     /* at most a colour a line: made once */
        f->paints = PushArrayNoZero(p->arena, Paint, cap);
        f->paint_count = 0;
        while (rest.size) {
            String8 line = Str8Eat(&rest, '\n');
            if (line.size < 3 || line.str[0] != 'p' || line.str[1] != '\t') continue;
            line = Str8Skip(line, 2);
            String8 cls = Str8Eat(&line, '\t'), ln = Str8Eat(&line, '\t'), col = Str8Eat(&line, '\t'), len = Str8Eat(&line, '\t');
            if (!len.size) continue;
            u8 code = Str8Match(cls, Str8Lit("comment")) ? Paint_Comment : Str8Match(cls, Str8Lit("string")) ? Paint_String
                    : Str8Match(cls, Str8Lit("number")) ? Paint_Number : Str8Match(cls, Str8Lit("keyword")) ? Paint_Keyword
                    : Str8Match(cls, Str8Lit("type")) ? Paint_Type : 0;
            if (!code) continue;
            PUSH_GROW(p->arena, f->paints, f->paint_count, cap, Paint);
            Paint *pt = &f->paints[f->paint_count++];
            pt->line = (u32)Str8ToU64(ln, 10);
            pt->col  = (u16)Min(Str8ToU64(col, 10), 65535);
            pt->len  = (u16)Min(Str8ToU64(len, 10), 65535);
            pt->cls  = code;
        }
        sort_(f->paints, f->paint_count, sizeof(Paint), cmp_paint);
        f->paint_raw = Str8(0, 0);
    }
    *count = f->paint_count;
    return f->paints;
}

String8 Proj_Text(Project *p, String8 path) {
    u32 at = file_find(p, path);
    return at == NONE ? Str8(0, 0) : p->files[at].text;
}

b32 Proj_Refresh(Project *p) {
    u64 t0 = OS_NowMs();
    /* told that nothing changed: nothing to look at */
    if (p->watch && OS_WatchPoll(p->watch) == 0) { p->last_parsed = 0; p->last_ms = 0; return b_false; }
    Arena *arena = p->arena;
    Arena *list_arena = ArenaAlloc(GB(4));
    StrList all = {0};
    p->in_git = b_false;
    {
        String8 argv[] = { Str8Lit("git"), Str8Lit("-C"), p->root, Str8Lit("ls-files"), Str8Lit("-z"),
                           Str8Lit("--cached"), Str8Lit("--others"), Str8Lit("--exclude-standard") };
        i32 code;
        Arena *git_arena = ArenaAlloc(GB(2));
        String8 listed = OS_RunCapture(git_arena, argv, ArrayCount(argv), &code);
        if (code == 0) {
            /* a work tree; but only if the directory is its top or inside it */
            p->in_git = b_true;
            while (listed.size) {
                String8 path = Str8Eat(&listed, 0);
                /* lopan's own notes on the project are not the project */
                if (Str8HasPrefix(path, Str8Lit(".lopan/"))) continue;
                if (path.size) list_push(list_arena, &all, Str8Copy(list_arena, path));
            }
        }
        ArenaRelease(git_arena);
    }
    String8 repos[256];
    u32 repo_count = 0;
    if (p->in_git) repos[repo_count++] = Str8(0, 0);
    else {
        StrList ignore = ignored_names(list_arena, p->root);
        walk(list_arena, &all, &ignore, p->root, Str8(0, 0), repos, &repo_count, ArrayCount(repos));
    }
    /* the repositories, kept by the project (the same strings when nothing changed) */
    {
        b32 same = repo_count == p->repo_count;
        for (u32 i = 0; i < repo_count && same; i++) same = Str8Match(repos[i], p->repos[i]);
        if (!same) {
            for (u32 i = 0; i < repo_count; i++) p->repos[i] = Str8Copy(arena, repos[i]);
            p->repo_count = repo_count;
        }
        p->in_git = repo_count > 0;
    }
    sort_(all.v, all.count, sizeof(String8), cmp_str);

    /* the new listing, taking over what is known about unchanged files */
    Arena *next_arena = ArenaAlloc(GB(4));
    PFile *next = (PFile*)next_arena->base;
    u32 next_count = 0, old = 0;
    b32 changed = b_false;
    for (u32 i = 0; i < all.count; i++) {
        String8 path = all.v[i];
        if (i && Str8Match(path, all.v[i-1])) continue;
        ArenaTemp scratch = ScratchGet(0, 0);
        String8 full = Str8PathJoin(scratch.arena, p->root, path);
        OS_Stat st = OS_StatPath(full);
        if (st.kind != OS_Kind_File) { ScratchRelease(scratch); continue; }    /* deleted, a symlink, a submodule */

        while (old < p->file_count && Str8Cmp(p->files[old].path, path) < 0) { old++; changed = b_true; }
        PFile *was = old < p->file_count && Str8Match(p->files[old].path, path) ? &p->files[old] : 0;
        PFile *f = PushStruct(next_arena, PFile);
        next_count++;
        if (was && was->size == st.size && was->mtime == st.mtime) {
            *f = *was;
            old++;
            ScratchRelease(scratch);
            continue;
        }
        String8 text = OS_FileRead(scratch.arena, full);
        String8 hash = HashToHex(scratch.arena, HashBytes(text));
        if (was && Str8Match(was->hash, hash)) {        /* touched, not changed */
            *f = *was;
            f->mtime = st.mtime;
            old++;
            ScratchRelease(scratch);
            continue;
        }
        if (was) old++;
        changed = b_true;
        f->path  = was ? was->path : Str8Copy(arena, path);
        f->size  = st.size;
        f->mtime = st.mtime;
        f->hash  = Str8Copy(arena, hash);
        b32 is_text = text.size <= PROJ_MAX_TEXT;
        for (usize k = 0; is_text && k < Min(text.size, 8000); k++) if (!text.str[k]) is_text = b_false;
        if (is_text) {
            f->text = Str8Copy(arena, text);
            Scan_TextMetrics(f->text, &f->lines, &f->cols);
            f->head = head_of(arena, f->text);
        }
        f->front = front_for(p, path, &f->space, &f->reach);
        if (!f->lines) f->front = NONE;
        f->dirty = b_true;
        ScratchRelease(scratch);
    }
    if (old < p->file_count) changed = b_true;

    ArenaRelease(p->file_arena);
    p->file_arena = next_arena;
    p->files = next;
    p->file_count = next_count;
    ArenaRelease(list_arena);

    /* a commit changes nothing on disk but what counts as uncommitted */
    {
        ArenaTemp scratch = ScratchGet(0, 0);
        u64 stamp = 0;
        for (u32 i = 0; i < p->repo_count; i++) {
            String8 at = p->repos[i].size ? Str8PathJoin(scratch.arena, p->root, p->repos[i]) : p->root;
            /* the repository's index; the project may be a directory some way inside it */
            for (u32 up = 0; up < 32 && at.size > 1; up++) {
                OS_Stat st = OS_StatPath(Str8PathJoin(scratch.arena, at, Str8Lit(".git/index")));
                if (st.kind != OS_Kind_None) { stamp += st.mtime; break; }
                at = Str8PathDir(at);
            }
        }
        ScratchRelease(scratch);
        if (p->in_git && (changed || stamp != p->git_stamp || !p->hunk_arena)) {
            b32 had = p->hunk_count != 0;
            uncommitted(p);
            if (stamp != p->git_stamp && (had || p->hunk_count)) changed = b_true;
            p->git_stamp = stamp;
        }
    }
    p->last_parsed = changed ? run_frontends(p) : 0;

    if (changed && p->watch) watch_dirs(p);
    p->last_ms = OS_NowMs() - t0;
    return changed;
}

/* ---- the index ---- */

internal String8 dir_hash(Index *ix, u32 at) {
    Node *n = &ix->nodes[at];
    if (!Str8Match(n->kind, Str8Lit("dir"))) return n->hash;
    HashCtx ctx;
    HashBegin(&ctx);
    for (u32 c = n->first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling) {
        String8 h = dir_hash(ix, c);
        Node *child = &ix->nodes[c];
        HashUpdate(&ctx, child->kind); HashUpdate(&ctx, Str8Lit(" "));
        HashUpdate(&ctx, h);           HashUpdate(&ctx, Str8Lit(" "));
        HashUpdate(&ctx, child->name); HashUpdate(&ctx, Str8Lit("\n"));
    }
    n->hash = HashToHex(ix->arena, HashEnd(&ctx));
    return n->hash;
}

typedef struct { String8 name; u32 file, node; b32 private, member; } GName;
typedef struct { String8 key; u32 file; } GPath;

internal int cmp_gname(void const *a, void const *b) {
    GName const *x = a, *y = b;
    int c = Str8Cmp(x->name, y->name);
    if (c) return c;
    if (x->file != y->file) return x->file < y->file ? -1 : 1;
    return (x->node > y->node) - (x->node < y->node);
}

internal int cmp_gpath(void const *a, void const *b) {
    GPath const *x = a, *y = b;
    int c = Str8Cmp(x->key, y->key);
    if (c) return c;
    return (x->file > y->file) - (x->file < y->file);
}

internal u32 gpath_first(GPath *v, u32 count, String8 key) {
    u32 lo = 0, hi = count;
    while (lo < hi) { u32 mid = lo + (hi - lo) / 2; if (Str8Cmp(v[mid].key, key) < 0) lo = mid + 1; else hi = mid; }
    return lo;
}

internal usize common_prefix(String8 a, String8 b) {
    usize n = 0;
    while (n < a.size && n < b.size && a.str[n] == b.str[n]) n++;
    return n;
}

/* the file an import names, or NONE.
 *   ./x, ../x    from the importing file's directory
 *   anything     from that directory, else any file whose path ends with it
 * A target without an extension also matches x.<any> and x/index.<any>. */
internal u32 resolve_import(Project *p, Arena *arena, GPath *by_base, u32 file, String8 target) {
    PFile *f = &p->files[file];
    b32 relative = Str8HasPrefix(target, Str8Lit("./")) || Str8HasPrefix(target, Str8Lit("../"));
    b32 has_ext = ext_of(target).size != 0;
    String8 near = path_resolve(arena, Str8PathDir(f->path), target);
    if (near.size) {
        u32 at = file_find(p, near);
        if (at != NONE) return at;
    }
    String8 base = base_of(target);
    String8 key = has_ext ? no_ext(base) : base;
    u32 best = NONE;
    usize best_score = 0;
    for (u32 pass = 0; pass < 4; pass++) {
        /* pass 0: files named like the target; then: the file that speaks for a directory named like it */
        if (pass >= 1 && has_ext) break;
        /* a directory stands for the file in it that speaks for it */
        char const *speakers[] = { "", "index", "__init__", "mod" };
        String8 look = pass == 0 ? key : Str8C(speakers[pass]);
        for (u32 i = gpath_first(by_base, p->file_count, look); i < p->file_count && Str8Match(by_base[i].key, look); i++) {
            u32 c = by_base[i].file;
            if (c == file) continue;
            String8 cand = p->files[c].path;
            String8 stem = has_ext ? cand : no_ext(cand);
            if (pass >= 1) stem = Str8PathDir(cand);
            /* beside the importer, as written: nothing is nearer */
            b32 beside = near.size && Str8Match(stem, near);
            b32 hit = beside;
            if (!hit && !relative) {
                hit = Str8Match(stem, target)
                   || (stem.size > target.size && stem.str[stem.size - target.size - 1] == '/'
                       && Str8Match(Str8Suffix(stem, target.size), target));
            }
            if (!hit) continue;
            usize score = common_prefix(cand, f->path) + 1;
            if (beside) score += (usize)1 << 20;
            /* a module named without its file type is one of the importer's
             * own language before anything else (nat.ml, not nat.h) */
            if (!has_ext && Str8Match(p->files[c].space, f->space)) score += (usize)1 << 24;
            if (score > best_score) { best = c; best_score = score; }
        }
        if (best != NONE) break;
    }
    /* a module written Util may be the file util.* (OCaml) */
    if (best == NONE && base.size && base.str[0] >= 'A' && base.str[0] <= 'Z') {
        u8 *lower = (u8*)ArenaPushAligned(arena, target.size + 1, 1);
        MemCopy(lower, target.str, target.size);
        usize at = target.size - base.size;
        lower[at] = (u8)(lower[at] + 32);
        return resolve_import(p, arena, by_base, file, Str8(lower, target.size));
    }
    return best;
}

ProjImport *Proj_Imports(Project *p, Arena *arena, u32 *count) {
    GPath *by_base = PushArrayNoZero(arena, GPath, p->file_count + 1);
    u32 total = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        by_base[i].key = no_ext(base_of(p->files[i].path));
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
            if (to == NONE || to == i) continue;
            out[n].from = f->path; out[n].target = f->imps[k].target;
            out[n].to = p->files[to].path; out[n].line = f->imps[k].line;
            n++;
        }
    }
    *count = n;
    return out;
}

/* is the definition inside something called `name`? App.Util holds for
 * Util, and Util for App.Util */
internal b32 held_by(PFile *f, u32 node, String8 name) {
    u32 up = f->nodes[node].parent;
    if (up == NONE) return b_false;
    String8 holder = f->nodes[up].name;
    if (Str8Match(holder, name)) return b_true;
    String8 a = holder.size > name.size ? holder : name, b = holder.size > name.size ? name : holder;
    if (!b.size || a.size == b.size) return b_false;
    u8 sep = a.str[a.size - b.size - 1];
    return (sep == '.' || sep == ':') && Str8Match(Str8Suffix(a, b.size), b);
}

void Proj_Index(Project *p, Index *ix) {
    Arena *arena = ArenaAlloc(GB(8));
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), p->name, Str8(0, 0), 0, 0);

    StrList dirs = {0};
    u32 name_total = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        String8 path = f->path;
        String8 dir = Str8PathDir(path);
        Idx_AddNode(ix, path, dir.size ? dir : Str8Lit("."), Str8Lit("file"), base_of(path), f->hash, f->lines ? 1 : 0, f->lines);
        Idx_AddAttr(ix, path, Str8Lit("bytes"), Str8F(arena, "%llu", (unsigned long long)f->size));
        if (f->lines) {
            Idx_AddAttr(ix, path, Str8Lit("cols"), Str8F(arena, "%u", f->cols));
            if (f->head.size) Idx_AddAttr(ix, path, Str8Lit("head"), f->head);
        }
        for (usize k = 0; k < path.size; k++) if (path.str[k] == '/') list_push(arena, &dirs, Str8Prefix(path, k));
        for (u32 k = 0; k < f->node_count; k++) {
            PNode *n = &f->nodes[k];
            String8 up = n->parent == NONE ? path : f->nodes[n->parent].id;
            Idx_AddNode(ix, n->id, up, n->kind, n->name.size ? n->name : (n->gap ? Str8(0, 0) : n->kind), n->hash, n->line0, n->line1);
            Idx_AddAttr(ix, n->id, Str8Lit("cols"), Str8F(arena, "%u", n->cols));
            /* what is inside a definition is read top to bottom */
            if (n->parent != NONE) Idx_AddAttr(ix, f->nodes[n->parent].id, Str8Lit("flow"), Str8Lit("seq"));
            if (n->private) Idx_AddAttr(ix, n->id, Str8Lit("scope"), Str8Lit("file"));
        }
        name_total += f->name_count;
    }
    sort_(dirs.v, dirs.count, sizeof(String8), cmp_str);
    for (u32 i = 0; i < dirs.count; i++) {
        String8 d = dirs.v[i];
        if (i && Str8Match(d, dirs.v[i-1])) continue;
        String8 up = Str8PathDir(d);
        Idx_AddNode(ix, d, up.size ? up : Str8Lit("."), Str8Lit("dir"), base_of(d), Str8(0, 0), 0, 0);
    }

    /* every name defined anywhere, and every file by its base name */
    GName *names = PushArrayNoZero(arena, GName, name_total + 1);
    GPath *by_base = PushArrayNoZero(arena, GPath, p->file_count + 1);
    u32 nn = 0;
    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        for (u32 k = 0; k < f->name_count; k++) {
            names[nn].name = f->names[k].name; names[nn].file = i;
            names[nn].node = f->names[k].node; names[nn].member = f->names[k].member; names[nn++].private = f->names[k].private;
        }
        by_base[i].key = no_ext(base_of(f->path));
        by_base[i].file = i;
    }
    sort_(names, nn, sizeof(GName), cmp_gname);
    sort_(by_base, p->file_count, sizeof(GPath), cmp_gpath);

    /* what every file imports, first: a name is looked for along these */
    u32 *imp_first = PushArrayNoZero(arena, u32, p->file_count + 1);
    u32 *imp_list, imp_total = 0;
    for (u32 i = 0; i < p->file_count; i++) imp_total += p->files[i].imp_count;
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
    /* reached[x] == i + 1: file x is reached from file i through imports */
    u32 *reached = PushArray(arena, u32, p->file_count + 1);
    u32 *queue = PushArrayNoZero(arena, u32, p->file_count + 1);

    for (u32 i = 0; i < p->file_count; i++) {
        PFile *f = &p->files[i];
        ArenaTemp scratch = ArenaTempBegin(arena);
        u32 *imported = PushArrayNoZero(arena, u32, f->imp_count + 1);
        u32 imported_n = 0;
        b32 reach_done = b_false;
        for (u32 k = 0; k < f->imp_count; k++) {
            u32 to = imp_list[imp_first[i] + k];
            if (to == NONE) continue;
            /* imported only under a name: its names are not seen bare */
            if (!f->imps[k].qualified) imported[imported_n++] = to;
            /* from the node the import is written in, to the file */
            u32 l = f->imps[k].line, src = NONE;
            for (u32 q = 0; q < f->node_count; q++) {
                PNode *n = &f->nodes[q];
                if (n->line0 <= l && l <= n->line1 && (src == NONE || n->line1 - n->line0 <= f->nodes[src].line1 - f->nodes[src].line0)) src = q;
            }
            Idx_AddEdge(ix, Str8Lit("import"), src == NONE ? f->path : f->nodes[src].id, p->files[to].path, 1, Str8Lit("path"));
        }

        /* where each definition's own name is written: a mention of itself,
         * of type `def`, which is not an edge but is what a rename needs */
        for (u32 k = 0; k < f->site_count; k++) {
            PSite *st = &f->sites[k];
            String8 nid = f->nodes[st->node].id;
            Idx_AddRef(ix, Str8Lit("def"), nid, st->line, st->col, st->name, nid);
        }

        for (u32 k = 0; k < f->ref_count; k++) {
            PRef *r = &f->refs[k];
            if (!f->node_count && !nn) break;
            u32 lo = 0, hi = nn;
            while (lo < hi) { u32 mid = lo + (hi - lo) / 2; if (Str8Cmp(names[mid].name, r->name) < 0) lo = mid + 1; else hi = mid; }
            u32 first = lo, end = lo;
            while (end < nn && Str8Match(names[end].name, r->name)) end++;
            if (first == end) continue;
            /* a name means something only in its own language: a Haskell
             * `render` is not what a JavaScript `render` mentions */
#define SAME_SPACE(q) Str8Match(p->files[names[q].file].space, f->space)

            /* X.name where X is what this file calls an import: the name is
             * looked for at the top of that file, and nowhere else */
            if (r->qual.size) {
                b32 is_import = b_false;
                u32 target = NONE, found = NONE;
                for (u32 k2 = 0; k2 < f->imp_count; k2++) {
                    if (!Str8Match(f->imps[k2].alias, r->qual)) continue;
                    is_import = b_true;
                    u32 to = imp_list[imp_first[i] + k2];
                    if (to == NONE) continue;
                    target = to;
                    for (u32 q = first; q < end && found == NONE; q++)
                        if (names[q].file == to && p->files[to].nodes[names[q].node].parent == NONE) found = q;
                    if (found != NONE) break;
                }
                if (is_import) {
                    if (found == NONE) continue;
                    String8 qsrc = r->node == NONE ? f->path : f->nodes[r->node].id;
                    String8 qdst = p->files[target].nodes[names[found].node].id;
                    Idx_AddEdge(ix, r->type, qsrc, qdst, 1, Str8Lit("name"));
                    Idx_AddRef(ix, r->type, qsrc, r->line, r->col, r->name, qdst);
                    continue;
                }
                if (!r->member) continue;       /* after a name we know nothing of */
            }

            /* Name.member, with Name written like a type or a module: only a
             * member of something called Name can be meant. Math.max and
             * Enum.map are then nobody's, as they should be here. */
            b32 typed = r->member && r->qual.size && r->qual.str[0] >= 'A' && r->qual.str[0] <= 'Z';
#define HELD(q) (!typed || held_by(&p->files[names[q].file], names[q].node, r->qual))

            u32 dst_file = NONE, dst_node = NONE;
            /* 1. this file: the nearest scope around the mention */
            {
                u32 a = first, b = end;
                while (a < b && names[a].file < i) a++;
                b = a;
                while (b < end && names[b].file == i) b++;
                if (a < b) {
                    u32 scope = r->node == NONE ? NONE : f->nodes[r->node].parent;
                    u32 found = NONE;
                    for (;;) {
                        for (u32 q = a; q < b && found == NONE; q++) {
                            /* x.name is a member of something: only what the frontend says is one */
                            if (r->member && !names[q].member) continue;
                            if (!HELD(q)) continue;
                            if (f->nodes[names[q].node].parent == scope) found = names[q].node;
                        }
                        if (found != NONE || scope == NONE) break;
                        scope = f->nodes[scope].parent;
                    }
                    /* x.name can be a member of anything in the file; a plain name
                     * cannot see a definition nested inside something else */
                    for (u32 q = a; q < b && found == NONE && r->member; q++)
                        if (names[q].member && HELD(q)) found = names[q].node;
                    if (found != NONE) {
                        /* a mention of the definition it is in says nothing */
                        b32 self = b_false;
                        for (u32 up = r->node; up != NONE; up = f->nodes[up].parent) if (up == found) self = b_true;
                        if (self) continue;
                        dst_file = i; dst_node = found;
                    }
                }
            }
            /* 2. files this one imports */
            if (dst_file == NONE && imported_n) {
                u32 hits = 0;
                for (u32 q = first; q < end; q++) {
                    if (!SAME_SPACE(q)) continue;
                    if (r->member ? !names[q].member : p->files[names[q].file].nodes[names[q].node].parent != NONE) continue;
                    if (!HELD(q)) continue;
                    b32 in = b_false;
                    for (u32 m = 0; m < imported_n && !in; m++) in = imported[m] == names[q].file;
                    if (!in) continue;
                    if (!hits) { dst_file = names[q].file; dst_node = names[q].node; }
                    hits++;
                }
                if (hits != 1) dst_file = NONE;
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
                            if (to == NONE || reached[to] == i + 1) continue;
                            if (at == i ? f->imps[e - imp_first[i]].qualified : !imp_passed[e]) continue;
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
                    if (names[q].private || names[q].file == i || !SAME_SPACE(q)) continue;
                    String8 qdir = Str8PathDir(p->files[names[q].file].path);
                    if (f->reach != Reach_Project && reached[names[q].file] != i + 1
                        && !(f->reach == Reach_Directory && Str8Match(qdir, dir))) continue;
                    /* from another file only what is at the top of its file can be
                     * meant, or a member when the name is written after a dot */
                    if (r->member ? !names[q].member : p->files[names[q].file].nodes[names[q].node].parent != NONE) continue;
                    if (!HELD(q)) continue;
                    /* how many directories down the two paths run together (+1, so 0 is "none yet") */
                    u32 depth = 1;
                    usize at_k = 0;
                    while (at_k < dir.size && at_k < qdir.size && dir.str[at_k] == qdir.str[at_k]) {
                        if (dir.str[at_k] == '/') depth++;
                        at_k++;
                    }
                    if (at_k == dir.size && at_k == qdir.size) depth += dir.size ? 2 : 1;                  /* the same directory */
                    else if ((at_k == dir.size && qdir.str[at_k] == '/') || (at_k == qdir.size && dir.str[at_k] == '/')) depth++;  /* one inside the other */
                    if (best != NONE && names[q].file == names[best].file && names[q].node == names[best].node) continue;
                    if (depth > best_depth) { best = q; best_depth = depth; ties = 0; }
                    else if (depth == best_depth) ties++;
                }
                if (best != NONE && !ties) { dst_file = names[best].file; dst_node = names[best].node; }
            }
            if (dst_file == NONE) continue;
            String8 src = r->node == NONE ? f->path : f->nodes[r->node].id;
            String8 dst = p->files[dst_file].nodes[dst_node].id;
            Idx_AddEdge(ix, r->type, src, dst, 1, Str8Lit("name"));
            Idx_AddRef(ix, r->type, src, r->line, r->col, r->name, dst);
        }
#undef SAME_SPACE
#undef HELD
        ArenaTempEnd(scratch);
    }

    /* what is not committed: on the smallest nodes over the changed lines */
    for (u32 i = 0; i < p->hunk_count; i++) {
        Hunk *h = &p->hunks[i];
        u32 at = file_find(p, h->path);
        if (at == NONE) continue;
        PFile *f = &p->files[at];
        b32 marked = b_false;
        if (h->line0) for (u32 k = 0; k < f->node_count; k++) {
            PNode *n = &f->nodes[k];
            if (n->line1 < h->line0 || n->line0 > h->line1) continue;
            /* a leaf: nothing of the file is inside it */
            b32 leaf = b_true;
            for (u32 q = 0; q < f->node_count && leaf; q++) leaf = f->nodes[q].parent != k;
            if (!leaf) continue;
            Idx_AddAttr(ix, n->id, Str8Lit("changed"), h->line0 ? Str8Lit("lines") : Str8Lit("new"));
            marked = b_true;
        }
        if (!marked) Idx_AddAttr(ix, f->path, Str8Lit("changed"), h->line0 ? Str8Lit("lines") : Str8Lit("new"));
    }

    for (u32 i = 0; i < p->pair_count; i++) {
        CoPair *cp = &p->pairs[i];
        if (file_find(p, cp->a) == NONE || file_find(p, cp->b) == NONE) continue;
        Idx_AddEdge(ix, Str8Lit("cochange"), cp->a, cp->b, cp->count, Str8Lit("git"));
    }

    Idx_Link(ix);
    dir_hash(ix, ix->root);
    /* labels were matched against hashes before the directories had theirs */
    Idx_LinkLabels(ix);
    ArenaRelease(arena);
}

String8 Proj_DataPath(Project *p, Arena *arena, char const *name) {
    String8 local = Str8PathJoin(arena, p->root, Str8Lit(".lopan"));
    if (OS_StatPath(local).kind == OS_Kind_Dir) return Str8PathJoin(arena, local, Str8C(name));
    String8 state = OS_UserDir(arena, OS_Dir_State);
    if (!state.size) return Str8(0, 0);
    /* one directory per project path, with the grain: a finer map is another map */
    String8 key = HashToHex(arena, HashBytes(Str8Cat3(arena, p->root, Str8Lit("\n"), p->grain)));
    return Str8F(arena, "%.*s/lopan/%.*s-%.*s/%s", Str8Expand(state), Str8Expand(p->name), 12, (char*)key.str, name);
}

/* What can be made again (what the frontends said, what the layers found)
 * goes to the user's cache, never into the project: deleting it costs
 * time and nothing else. */
String8 Proj_CachePath(Project *p, Arena *arena, char const *name) {
    String8 cache = OS_UserDir(arena, OS_Dir_Cache);
    if (!cache.size) return Str8(0, 0);
    String8 key = HashToHex(arena, HashBytes(Str8Cat3(arena, p->root, Str8Lit("\n"), p->grain)));
    return Str8F(arena, "%.*s/lopan/%.*s-%.*s/%s", Str8Expand(cache), Str8Expand(p->name), 12, (char*)key.str, name);
}

void Proj_LoadSaved(Project *p, Index *ix) {
    Arena *arena = ArenaAlloc(GB(4));
    char const *names[] = { "layout", "labels", "groups" };
    for (u32 i = 0; i < ArrayCount(names); i++) {
        String8 path = Proj_DataPath(p, arena, names[i]);
        if (!path.size || OS_StatPath(path).kind != OS_Kind_File) continue;
        String8 text = OS_FileRead(arena, path);
        if (Str8HasPrefix(text, Str8Lit("lopan\t1\n"))) Idx_Parse(ix, text, path);
    }
    ArenaRelease(arena);
    Idx_Link(ix);
}

void Proj_Save(Project *p, Index *ix, u32 what) {
    Arena *arena = ArenaAlloc(MB(64));
    for (u32 pass = 0; pass < 2; pass++) {
        u32 one = pass ? Idx_Labels : Idx_Boxes;
        if (!(what & one)) continue;
        String8 path = Proj_DataPath(p, arena, pass ? "labels" : "layout");
        if (!path.size) continue;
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
        if (!groups.size) OS_Remove(path);
        else { OS_MakeDirs(Str8PathDir(path)); OS_FileWrite(path, groups); }
    }
    ArenaRelease(arena);
}

void Scan_Run(Index *ix, String8 root, String8 grain) {
    Project *p = Proj_Open(root, grain, 0);
    Proj_Index(p, ix);
}
