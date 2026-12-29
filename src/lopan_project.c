#include <stdio.h>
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

#define PROJ_MAX_TEXT         MB(2) /* bigger files are boxes without text */
#define PROJ_MAX_COMMITS      "5000"
#define PROJ_MAX_COMMIT_FILES 40 /* a commit touching more says little about any pair */
#define NONE                  0xffffffffu

typedef struct {
    String8 kind, name;
    u32 line0, line1, name_line, name_col;
    b32 anon, private, seq, member;
} FDef;
typedef struct {
    u32 line;
    String8 name;
} FAlias;
typedef struct {
    u32 line;
    String8 target, alias;
    b32 passed, qualified, text;
} FImp; /* text: its text is part of this file (#include) */

typedef struct {
    String8 id, kind, name, hash;
    u32 line0, line1, cols, wraps, wraps_full;
    u32 name_line;          /* where its name is written; 0 not known */
    u32 sig;                /* a function's head: its doc comment and its signature, in lines (0: none, or all of it) */
    u32 sig_line, sig_byte; /* the head's line the body opens on, and how much of it is the prototype (0: all) */
    u32 parent;             /* in the file's nodes; NONE = the file */
    b32 anon, private, seq, gap, member;
} PNode;

typedef struct {
    String8 name;
    u32 node;
    b32 private, member;
} PName;
/* a mention: its name and what it is written after (qual) are atoms, as is its type */
typedef struct {
    u32 name, qual, line, col, node;
    u32 type : 31, member : 1;
} PRef;
typedef struct {
    String8 name;
    u32 line, col, node;
} PSite; /* where a definition's own name is written */

typedef struct {
    String8 path, hash, text, head;
    u64 size, mtime;
    u32 lines, cols, wraps, wraps_full;
    u32 front;     /* NONE: no plugin for it */
    String8 space; /* the language its names belong to */
    u32 reach;     /* where its names can come from: Reach_* */
    b32 dirty;

    /* what the plugin said */
    FDef *defs;
    u32 def_count;
    FAlias *aliases;
    u32 alias_count;
    PRef *refs;
    u32 ref_count;
    FImp *imps;
    u32 imp_count;
    String8 mods[4];
    u32 mod_count; /* the modules it says it is (package app.util; defmodule App.U), as paths */

    /* made from it */
    PNode *nodes;
    u32 node_count;
    PName *names;
    u32 name_count;
    PSite *sites;
    u32 site_count;
    Paint *paints;
    u32 paint_count;      /* how to colour its text, by line and column */
    String8 paint_raw;    /* the same, as the frontend wrote it, while its answer is read */
    String8 paint_packed; /* and kept packed after (paints_pack): unpacked when first asked for */
} PFile;

typedef struct {
    String8 ext, space;
    u32 cmd;
    u32 reach;
} FrontExt;
enum {
    Reach_Imports,
    Reach_Directory,
    Reach_Project
};
typedef struct {
    String8 *argv;
    u32 argc;
    String8 line;
    b32 serves, missing, warned;
    OS_Proc proc; /* running, if it stays (--serve) and a file of its language changed of late */
    u64 asked_ms; /* when it was last asked: one not asked for a while is ended (Proj_EndIdle) */
} FrontCmd;
typedef struct {
    String8 a, b;
    u32 count;
} CoPair;
typedef struct {
    String8 path;
    u32 line0, line1;
    b32 only_removed;
    String8 old;
} Hunk; /* lines not in the last commit; 0 0 = the whole file; old: what was there */

typedef struct Kept {
    String8 key, raw;
    b32 used;
} Kept;

internal String8 paints_pack(Arena *arena, String8 raw);

struct Project {
    Arena *arena;      /* everything that lives as long as the project */
    Arena *file_arena; /* the PFile array of the current listing */
    String8 root, name, home, grain;
    b32 file_grain;  /* grain "file": files are the places; what is inside them is read, not shown */
    b32 iface_grain; /* grain "interface": definitions as usual, a function shown as its head alone */
    PFile *files;
    u32 file_count;
    FrontExt *exts;
    u32 ext_count;
    FrontCmd *cmds;
    u32 cmd_count;
    CoPair *pairs;
    u32 pair_count, pair_cap;
    /* the git work trees in it: "" when the project is one; else the
     * repositories found inside a folder that is not one itself */
    String8 repos[256];
    u32 repo_count;
    Hunk *hunks;
    u32 hunk_count;
    Arena *hunk_arena;
    u64 git_stamp; /* of .git/index, to notice a commit */
    b32 in_git, quiet, keep_running;
    b32 read_once;   /* the files were read a first time: from then on a change may be asked of a frontend that stays */
    b32 colours;     /* keeps what the frontends say of colours (not: Proj_NoColours) */
    OS_Watch *watch; /* told when files change; 0: look every time */
    b32 hinted;      /* told already (Proj_Changed) or asked to look (Proj_Touch): the next refresh looks */
    /* what the frontends said, kept between runs (the file `parsed` among
     * the project's data): by the hash of a file's text and the frontend
     * that read it. Loaded for the first refresh, then let go. */
    Arena *kept_arena;
    struct Kept *kept;
    u32 kept_count;
    b32 keeps;
    b32 kept_first;     /* the first refresh is still to come */
    String8 kept_stamp; /* the frontends as installed: another stamp, and nothing kept counts */
    Out *capture;       /* while an answer is read: what it says per file goes here too */
    String8 capture_cmd;
    u64 last_ms; /* what the last refresh cost */
    u32 last_parsed;
    struct Remote *remote; /* on another machine: everything is asked of lopan there (project_remote.c) */
    b32 files_here;        /* of a remote one: its files are in `root`, a directory of this machine */

    /* Names, each kept once (atom()): what the frontends say names the same
     * few things over and over (a function is mentioned thousands of times),
     * so a mention holds a number, not a string. */
    Intern names;
    Arena *text_arena; /* the text of files asked for (Proj_Text) */
};

/* ---- small things ---- */

/* LOPAN_MEM=1: how long each step of a refresh took, for chasing big projects */
internal void time_note(char const *step) {
    static u64 last;
    static int asked = -1; /* -1: not looked at yet */
    if (asked < 0)
        asked = OS_Env("LOPAN_MEM").size != 0;
    if (!asked)
        return;
    u64 now = OS_NowMs();
    if (last)
        fprintf(stderr, "time: %-22s %6llu ms\n", step, (unsigned long long)(now - last));
    last = now;
}

void Scan_TextMetrics(String8 text, u32 *lines, u32 *cols) {
    u32 l = 0, widest = 0, col = 0;
    for (usize i = 0; i < text.size; i++) {
        u8 c = text.str[i];
        if (c == '\n') {
            l++;
            if (col > widest)
                widest = col;
            col = 0;
        } else if (c == '\t')
            col = (col / 4 + 1) * 4;
        else if (c == '\r') {
        } else if ((c & 0xc0) != 0x80)
            col += Utf8Cells(text.str + i, text.size - i); /* characters, not bytes; a wide one is two */
    }
    if (text.size && text.str[text.size - 1] != '\n') {
        l++;
        if (col > widest)
            widest = col;
    }
    *lines = l;
    *cols = widest;
}

u32 Scan_TextWraps(String8 text, u32 width) {
    u32 extra = 0, col = 0;
    for (usize i = 0; i <= text.size; i++) {
        u8 c = i < text.size ? text.str[i] : '\n';
        if (c == '\n') {
            if (col > width)
                extra += (col - 1) / width;
            col = 0;
        } else if (c == '\t')
            col = (col / 4 + 1) * 4;
        else if (c == '\r') {
        } else if ((c & 0xc0) != 0x80)
            col += i < text.size ? Utf8Cells(text.str + i, text.size - i) : 1;
    }
    return extra;
}

LongLines Lines_Parse(String8 s) {
    return Str8Match(s, Str8Lit("wrap")) ? Lines_Wrap : Str8Match(s, Str8Lit("cut")) ? Lines_Cut : Lines_Full;
}

internal int cmp_str(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(*(String8 const *)a, *(String8 const *)b);
}

internal int cmp_u64(void const *a, void const *b, void *ctx) {
    (void)ctx;
    u64 x = *(u64 const *)a, y = *(u64 const *)b;
    return (x > y) - (x < y);
}

typedef struct {
    String8 *v;
    u32 count, cap;
} StrList;

internal void list_push(Arena *arena, StrList *l, String8 s) {
    if (l->count == l->cap) {
        u32 ncap = l->cap ? l->cap * 2 : 1024;
        String8 *grown = PushArrayNoZero(arena, String8, ncap);
        if (l->count)
            MemCopy(grown, l->v, sizeof(String8) * l->count);
        l->v = grown;
        l->cap = ncap;
    }
    l->v[l->count++] = s;
}

/* the plain names in a .gitignore ("dist/", "result"): enough to keep
 * build output off the map when git is not there to ask */
internal StrList ignored_names(Arena *arena, String8 root) {
    StrList names = { 0 };
    String8 text = OS_FileRead(arena, Str8PathJoin(arena, root, Str8Lit(".gitignore")));
    while (text.size) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        if (line.size && line.str[0] == '/')
            line = Str8Skip(line, 1);
        if (line.size && line.str[line.size - 1] == '/')
            line = Str8Chop(line, 1);
        if (!line.size || line.str[0] == '#' || line.str[0] == '!')
            continue;
        b32 plain = b_true;
        for (usize i = 0; i < line.size; i++) {
            u8 c = line.str[i];
            if (c == '/' || c == '*' || c == '?' || c == '[')
                plain = b_false;
        }
        if (plain)
            list_push(arena, &names, line);
    }
    return names;
}

/* A folder that is not a git work tree. A directory in it that is one is
 * listed by git (so its ignored files stay out) and remembered in `repos`;
 * elsewhere dot files are left out, and the plain names in the .gitignore
 * of each directory on the way down. */
internal void walk(Arena *arena, StrList *out, StrList *ignore, String8 root, String8 rel, String8 *repos,
                   u32 *repo_count, u32 repo_cap) {
    String8 dir = rel.size ? Str8PathJoin(arena, root, rel) : root;
    if (rel.size && OS_StatPath(Str8PathJoin(arena, dir, Str8Lit(".git"))).kind != OS_Kind_None) {
        String8 argv[] = { Str8Lit("git"),
                           Str8Lit("-C"),
                           dir,
                           Str8Lit("ls-files"),
                           Str8Lit("-z"),
                           Str8Lit("--cached"),
                           Str8Lit("--others"),
                           Str8Lit("--exclude-standard") };
        i32 code;
        String8 listed = OS_RunCapture(arena, argv, ArrayCount(argv), &code);
        if (code == 0) {
            while (listed.size) {
                String8 path = Str8Eat(&listed, 0);
                if (path.size)
                    list_push(arena, out, Str8PathJoin(arena, rel, path));
            }
            if (*repo_count < repo_cap)
                repos[(*repo_count)++] = rel;
            return;
        }
    }
    StrList here = *ignore;
    if (rel.size) {
        StrList own = ignored_names(arena, dir);
        if (own.count) {
            here.v = PushArrayNoZero(arena, String8, ignore->count + own.count);
            here.cap = here.count = ignore->count + own.count;
            if (ignore->count)
                MemCopy(here.v, ignore->v, sizeof(String8) * ignore->count);
            MemCopy(here.v + ignore->count, own.v, sizeof(String8) * own.count);
        }
    }
    OS_DirEntries es = OS_DirListKinds(arena, dir);
    for (u32 i = 0; i < es.count; i++) {
        String8 name = es.names[i];
        if (name.str[0] == '.')
            continue;
        b32 skip = b_false;
        for (u32 k = 0; k < here.count && !skip; k++)
            skip = Str8Match(here.v[k], name);
        if (skip)
            continue;
        String8 path = rel.size ? Str8PathJoin(arena, rel, name) : name;
        u8 kind = es.kinds[i];
        if (kind == OS_Kind_None)
            kind = (u8)OS_StatPath(Str8PathJoin(arena, root, path)).kind;
        if (kind == OS_Kind_Dir)
            walk(arena, out, &here, root, path, repos, repo_count, repo_cap);
        else if (kind == OS_Kind_File)
            list_push(arena, out, path);
    }
}

/* the start of a text, on one line, for whoever labels the file */
internal String8 head_of(Arena *arena, String8 text) {
    usize n = Min(text.size, 400);
    while (n < text.size && n > 0 && (text.str[n] & 0xc0) == 0x80)
        n--; /* not inside a character */
    u8 *buf = (u8 *)ArenaPushAlignedNoZero(arena, n + 1, 1);
    usize len = 0;
    for (usize i = 0; i < n; i++) {
        u8 c = text.str[i];
        if (c <= ' ' || c == 0x7f) {
            if (len && buf[len - 1] != ' ')
                buf[len++] = ' ';
        } else
            buf[len++] = c;
    }
    while (len && buf[len - 1] == ' ')
        len--;
    return Str8(buf, len);
}

/* a field of an answer: where it is, unless it has escapes to undo */
internal String8 field(Arena *arena, String8 s) {
    if (Str8FindByte(s, '\\') == STR8_NOT_FOUND)
        return s;
    return Str8Unescape(arena, s);
}

/* ---- names, each kept once (base_intern.h) ---- */

internal u32 atom(Project *p, String8 s) {
    return Intern_Id(&p->names, s);
}
internal String8 atom_str(Project *p, u32 a) {
    return Intern_Str(&p->names, a);
}

/* the name, kept once: a string that lives as long as the project */
internal String8 interned(Project *p, String8 s) {
    return Intern_Keep(&p->names, s);
}

internal String8 ext_of(String8 path) {
    String8 base = Str8PathBase(path);
    usize dot = Str8FindByteRev(base, '.');
    if (dot == STR8_NOT_FOUND || dot == 0)
        return Str8(0, 0);
    return Str8Skip(base, dot + 1);
}

internal String8 no_ext(String8 path) {
    String8 e = ext_of(path);
    return e.size ? Str8Chop(path, e.size + 1) : path;
}

#include "project_frontends.c"

#include "project_git.c"

/* how long a frontend that stays may go unasked, in milliseconds */
internal u64 front_idle_ms(void) {
    String8 seconds = OS_Env("LOPAN_FRONTEND_IDLE"); /* for a test, or a machine short of memory */
    if (seconds.size)
        return Str8ToU64(seconds, 10) * 1000;
    return 5 * 60 * 1000;
}

#include "project_remote.c"

/* ---- open, refresh ---- */

Project *Proj_Open(String8 root, String8 grain, u32 flags) {
    Arena *arena = ArenaAlloc(GB(64));
    Project *p = PushStruct(arena, Project);
    p->arena = arena;
    p->file_arena = ArenaAlloc(GB(4));
    String8 real = OS_RealPath(arena, root);
    if (!real.size || OS_StatPath(real).kind != OS_Kind_Dir) {
        ArenaRelease(p->file_arena);
        ArenaRelease(arena);
        return 0;
    }
    p->root = real;
    p->name = Str8PathBase(real);
    p->grain = Str8Copy(arena, grain);
    p->file_grain = Str8Match(grain, Str8Lit("file"));
    p->iface_grain = Str8Match(grain, Str8Lit("interface"));
    p->quiet = (flags & Proj_Quiet) != 0;
    p->home = Lopan_Home(arena);
    load_frontends(p);
    p->keeps = !(flags & Proj_NoCache);
    p->colours = !(flags & Proj_NoColours);
    if (p->keeps)
        kept_load(p);
    Proj_Refresh(p);
    if (p->in_git)
        cochange(p);
    return p;
}

/* might a refresh find something? Cheap (what the watch was told), so a
 * window can ask before handing the refresh to another thread */
b32 Proj_Changed(Project *p) {
    if (p->remote)
        return remote_changed(p);
    if (!p->watch || p->hinted)
        return b_true;
    i32 r = OS_WatchPoll(p->watch);
    if (r != 0)
        p->hinted = b_true;
    return r != 0;
}

void Proj_Touch(Project *p) {
    p->hinted = b_true;
}

/* done with it: frontends that stay running are stopped, its memory goes */
void Proj_Close(Project *p) {
    if (!p)
        return;
    if (p->remote)
        remote_close(p->remote);
    for (u32 c = 0; c < p->cmd_count; c++)
        OS_ProcStop(&p->cmds[c].proc);
    OS_WatchFree(p->watch);
    if (p->hunk_arena)
        ArenaRelease(p->hunk_arena);
    if (p->kept_arena)
        ArenaRelease(p->kept_arena);
    Intern_Release(&p->names);
    if (p->text_arena)
        ArenaRelease(p->text_arena);
    ArenaRelease(p->file_arena);
    ArenaRelease(p->arena); /* p itself is in it */
}

/* the languages this project has files in but no frontend installed for,
 * as "go, rust"; empty when there are none */
String8 Proj_Missing(Project *p, Arena *arena) {
    if (p->remote)
        return Str8(0, 0); /* a source says so itself, in what it says after a refresh */
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    u32 count = 0;
    for (u32 c = 0; c < p->cmd_count; c++) {
        FrontCmd *fc = &p->cmds[c];
        if (!fc->missing)
            continue;
        usize k = fc->line.size;
        while (k > 0 && fc->line.str[k - 1] != ' ' && fc->line.str[k - 1] != '\t')
            k--;
        if (count++)
            OutStr(&o, Str8Lit(", "));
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
    if (!p->watch)
        return;
    Arena *arena = ArenaAlloc(GB(1));
    /* the root, each repository's, and at most all on the way down to each file */
    usize most = 1 + (usize)p->repo_count;
    for (u32 i = 0; i < p->file_count; i++)
        for (usize k = 0; k < p->files[i].path.size; k++)
            most += p->files[i].path.str[k] == '/';
    String8 *dirs = PushArrayNoZero(arena, String8, most);
    u32 n = 0;
    dirs[n++] = p->root;
    String8 last = { 0 };
    for (u32 i = 0; i < p->file_count; i++) {
        String8 d = Str8PathDir(p->files[i].path);
        if (!d.size || Str8Match(d, Str8Lit(".")) || Str8Match(d, last))
            continue;
        /* every directory on the way down: a file can appear in one that held only directories */
        for (usize k = 0; k <= d.size; k++) {
            if (k < d.size && d.str[k] != '/')
                continue;
            String8 up = Str8Prefix(d, k);
            if (last.size >= up.size && Str8Match(Str8Prefix(last, up.size), up) &&
                (last.size == up.size || last.str[up.size] == '/'))
                continue;
            dirs[n++] = Str8PathJoin(arena, p->root, up);
        }
        last = d;
    }
    for (u32 r = 0; r < p->repo_count; r++) {
        String8 at = p->repos[r].size ? Str8PathJoin(arena, p->root, p->repos[r]) : p->root;
        for (u32 up = 0; up < 32 && at.size > 1; up++) {
            String8 git = Str8PathJoin(arena, at, Str8Lit(".git"));
            if (OS_StatPath(git).kind == OS_Kind_Dir) {
                dirs[n++] = git;
                break;
            }
            if (OS_StatPath(git).kind != OS_Kind_None)
                break; /* a worktree's .git file: not watched */
            at = Str8PathDir(at);
        }
    }
    OS_WatchDirs(p->watch, dirs, n);
    ArenaRelease(arena);
    /* What changed since the files were listed was not told: the watch starts
     * anew, and a directory that is new was not watched. So it is looked at
     * once more, or a file written meanwhile stays on the map as it was. */
    p->hinted = b_true;
}

void Proj_KeepRunning(Project *p) {
    if (p->remote)
        return; /* lopan there keeps its own running */
    p->keep_running = b_true;
    /* a program that stays: told what changes, instead of looking every time */
    if (!p->watch) {
        p->watch = OS_WatchMake();
        watch_dirs(p);
    }
    /* no frontend is started here: one stays from the first change of a
     * file in its language (front_read), and not for ever (Proj_EndIdle).
     * A project of thirty languages is not thirty programs waiting. */
}

/* the project whose frontends run in this program: one opened here, or the one that answers for it by a call
 * (Proj_OpenHere). 0: they run elsewhere */
internal Project *answers_for(Project *p) {
    if (p && p->remote)
        return p->remote->here ? p->remote->here->p : 0;
    return p;
}

/* Frontends that stay and were not asked for a while are ended; the next
 * change in their language starts one again. For whoever keeps a project
 * open to call now and then, when no refresh of it is under way. */
void Proj_EndIdle(Project *p) {
    p = answers_for(p);
    if (!p)
        return;
    u64 now = OS_NowMs();
    u64 idle = front_idle_ms();
    for (u32 c = 0; c < p->cmd_count; c++) {
        FrontCmd *fc = &p->cmds[c];
        if (fc->proc.pid && now - fc->asked_ms >= idle)
            OS_ProcStop(&fc->proc);
    }
}

/* how many frontends are running now, staying for the next change */
u32 Proj_FrontendsRunning(Project *p) {
    u32 running = 0;
    p = answers_for(p);
    for (u32 c = 0; p && c < p->cmd_count; c++) {
        if (p->cmds[c].proc.pid)
            running++;
    }
    return running;
}
String8 Proj_Root(Project *p) {
    return p->root;
}
u64 Proj_LastMs(Project *p) {
    return p->last_ms;
}
u32 Proj_LastParsed(Project *p) {
    return p->last_parsed;
}
u32 Proj_FrontendCount(Project *p) {
    return p->cmd_count; /* of a project here; a source elsewhere reads its own way */
}

ProjHunk *Proj_Hunks(Project *p, Arena *arena, String8 path, u32 *count) {
    if (p->remote)
        return remote_hunks(p, arena, path, count);
    *count = 0;
    u32 n = 0;
    for (u32 i = 0; i < p->hunk_count; i++)
        if (Str8Match(p->hunks[i].path, path))
            n++;
    if (!n)
        return 0;
    ProjHunk *out = PushArray(arena, ProjHunk, n);
    for (u32 i = 0; i < p->hunk_count; i++) {
        Hunk *h = &p->hunks[i];
        if (!Str8Match(h->path, path))
            continue;
        ProjHunk *o = &out[(*count)++];
        o->line0 = h->line0;
        o->line1 = h->line1;
        o->only_removed = h->only_removed;
        o->old = Str8Copy(arena, h->old);
    }
    return out;
}

/* A file's colours are kept packed (paints_pack): a few bytes each, where
 * the frontend's lines are some twenty; most files are never shown, and a
 * big project has millions of colours. Unpacked when the file is. */
internal void put_varint(u8 **at, u32 x) {
    while (x >= 0x80) {
        *(*at)++ = (u8)(x | 0x80);
        x >>= 7;
    }
    *(*at)++ = (u8)x;
}
internal u32 get_varint(u8 const **at, u8 const *end) {
    u32 x = 0;
    int shift = 0;
    while (*at < end && shift < 32) {
        u8 b = *(*at)++;
        x |= (u32)(b & 0x7f) << shift;
        if (!(b & 0x80))
            break;
        shift += 7;
    }
    return x;
}

/* the frontend's colour lines (any other record among them passed over), as packed bytes */
internal String8 paints_pack(Arena *arena, String8 raw) {
    if (!raw.size)
        return Str8(0, 0);
    ArenaTemp tmp = ScratchGet(&arena, 1);
    u32 cap = 1, n = 0;
    for (usize i = 0; i < raw.size; i++)
        cap += raw.str[i] == '\n';
    Paint *ps = PushArrayNoZero(tmp.arena, Paint, cap);
    String8 rest = raw;
    while (rest.size && n < cap) {
        String8 line = Str8Eat(&rest, '\n');
        if (line.size < 3 || line.str[0] != 'p' || line.str[1] != '\t')
            continue;
        line = Str8Skip(line, 2);
        String8 cls = Str8Eat(&line, '\t'), ln = Str8Eat(&line, '\t'), col = Str8Eat(&line, '\t'),
                len = Str8Eat(&line, '\t');
        if (!len.size)
            continue;
        u8 code = Str8Match(cls, Str8Lit("comment"))   ? Paint_Comment
                  : Str8Match(cls, Str8Lit("string"))  ? Paint_String
                  : Str8Match(cls, Str8Lit("number"))  ? Paint_Number
                  : Str8Match(cls, Str8Lit("keyword")) ? Paint_Keyword
                  : Str8Match(cls, Str8Lit("type"))    ? Paint_Type
                                                       : 0;
        if (!code)
            continue;
        Paint *pt = &ps[n++];
        pt->line = (u32)Str8ToU64(ln, 10);
        pt->col = (u16)Min(Str8ToU64(col, 10), 65535);
        pt->len = (u16)Min(Str8ToU64(len, 10), 65535);
        pt->cls = code;
    }
    Sort(ps, n, sizeof(Paint), cmp_paint, 0);
    /* how many, then each: the line after the one before, column, length, kind */
    u8 *buf = PushArrayNoZero(tmp.arena, u8, (usize)n * 16 + 8), *at = buf;
    put_varint(&at, n);
    u32 prev = 0;
    for (u32 i = 0; i < n; i++) {
        put_varint(&at, ps[i].line - prev);
        prev = ps[i].line;
        put_varint(&at, ps[i].col);
        put_varint(&at, ps[i].len);
        *at++ = ps[i].cls;
    }
    String8 packed = Str8Copy(arena, Str8(buf, (usize)(at - buf)));
    ScratchRelease(tmp);
    return packed;
}

Paint *Proj_Paint(Project *p, String8 path, u32 *count) {
    if (p->remote)
        return remote_paint(p, path, count);
    u32 at = file_find(p, path);
    if (at == NONE) {
        *count = 0;
        return 0;
    }
    PFile *f = &p->files[at];
    if (f->paint_packed.size) {
        /* first asked for: unpacked, and kept so */
        u8 const *in = f->paint_packed.str, *end = in + f->paint_packed.size;
        u32 n = get_varint(&in, end), line = 0;
        f->paints = PushArrayNoZero(p->arena, Paint, n + 1);
        f->paint_count = 0;
        for (u32 i = 0; i < n && in < end; i++) {
            Paint *pt = &f->paints[f->paint_count++];
            line += get_varint(&in, end);
            pt->line = line;
            u32 col = get_varint(&in, end),
                len = get_varint(&in, end); /* (not inside Min: it reads its arguments twice) */
            pt->col = (u16)Min(col, 65535);
            pt->len = (u16)Min(len, 65535);
            pt->cls = in < end ? *in++ : 0;
        }
        f->paint_packed = Str8(0, 0);
    }
    *count = f->paint_count;
    return f->paints;
}

/* A file's text, read from disk the first time it is asked for and kept
 * from then on: most files are never shown, and a big project's text is
 * gigabytes. What is kept stays where it is while the project is open. */
String8 Proj_Text(Project *p, String8 path) {
    if (p->remote)
        return remote_text(p, path);
    u32 at = file_find(p, path);
    if (at == NONE)
        return Str8(0, 0);
    PFile *f = &p->files[at];
    if (!f->text.size && f->lines) {
        if (!p->text_arena)
            p->text_arena = ArenaAlloc(GB(16));
        ArenaTemp tmp = ScratchGet(0, 0);
        f->text = OS_FileRead(p->text_arena, Str8PathJoin(tmp.arena, p->root, f->path));
        ScratchRelease(tmp);
    }
    return f->text;
}

/* Is the file still what the map was made of? `now` is its bytes as read
 * this moment. True for a file the project doesn't know (a new one). */
b32 Proj_FileAsMapped(Project *p, String8 path, String8 now) {
    if (p->remote)
        return b_true; /* asked where the files are */
    u32 at = file_find(p, path);
    if (at == NONE)
        return b_true;
    ArenaTemp scratch = ScratchGet(0, 0);
    b32 same = Str8Match(p->files[at].hash, HashToHex(scratch.arena, HashBytes(now)));
    ScratchRelease(scratch);
    return same;
}

/* what git says is in the work tree (tracked, and untracked but not
 * ignored), onto `all`. False if the directory is in no work tree */
internal b32 list_git_files(Project *p, Arena *list_arena, StrList *all) {
    String8 argv[] = { Str8Lit("git"),
                       Str8Lit("-C"),
                       p->root,
                       Str8Lit("ls-files"),
                       Str8Lit("-z"),
                       Str8Lit("--cached"),
                       Str8Lit("--others"),
                       Str8Lit("--exclude-standard") };
    i32 code;
    Arena *git_arena = ArenaAlloc(GB(2));
    String8 listed = OS_RunCapture(git_arena, argv, ArrayCount(argv), &code);
    while (code == 0 && listed.size) {
        String8 path = Str8Eat(&listed, 0);
        /* lopan's own notes on the project are not the project */
        if (Str8HasPrefix(path, Str8Lit(".lopan/")))
            continue;
        if (path.size)
            list_push(list_arena, all, Str8Copy(list_arena, path));
    }
    ArenaRelease(git_arena);
    return code == 0;
}

/* The project's files, sorted, onto `all`: git's listing where the
 * directory is in a work tree; else a walk, which also finds the
 * repositories under it. Those are kept by the project (the same strings
 * when nothing changed) */
internal void list_files(Project *p, Arena *list_arena, StrList *all) {
    String8 repos[256];
    u32 repo_count = 0;
    if (list_git_files(p, list_arena, all))
        repos[repo_count++] = Str8(0, 0); /* the directory itself */
    else {
        StrList ignore = ignored_names(list_arena, p->root);
        walk(list_arena, all, &ignore, p->root, Str8(0, 0), repos, &repo_count, ArrayCount(repos));
    }
    b32 same = repo_count == p->repo_count;
    for (u32 i = 0; i < repo_count && same; i++)
        same = Str8Match(repos[i], p->repos[i]);
    if (!same) {
        for (u32 i = 0; i < repo_count; i++)
            p->repos[i] = Str8Copy(p->arena, repos[i]);
        p->repo_count = repo_count;
    }
    p->in_git = repo_count > 0;
    Sort(all->v, all->count, sizeof(String8), cmp_str, 0);
}

/* text, as far as lopan reads it: not too big, no zero byte near its start */
internal b32 looks_like_text(String8 text) {
    if (text.size > PROJ_MAX_TEXT)
        return b_false;
    for (usize k = 0; k < Min(text.size, 8000); k++)
        if (!text.str[k])
            return b_false;
    return b_true;
}

/* A file new or changed, measured from its text: `was` is what was known
 * of it (0: new). Its text is not kept: what is needed is counted here,
 * and the rest read again when asked for (Proj_Text) */
internal void file_measure(Project *p, PFile *f, PFile *was, String8 path, OS_Stat st, String8 text, String8 hash) {
    f->path = was ? was->path : Str8Copy(p->arena, path);
    f->size = st.size;
    f->mtime = st.mtime;
    f->hash = Str8Copy(p->arena, hash);
    if (looks_like_text(text)) {
        Scan_TextMetrics(text, &f->lines, &f->cols);
        f->wraps = f->cols > LOPAN_WRAP ? Scan_TextWraps(text, LOPAN_WRAP) : 0;
        f->wraps_full = f->cols > LOPAN_FULL ? Scan_TextWraps(text, LOPAN_FULL) : 0;
        f->head = head_of(p->arena, text);
    }
    f->text = Str8(0, 0);
    f->front = front_for(p, path, &f->space, &f->reach);
    if (!f->lines)
        f->front = NONE;
    f->dirty = b_true;
}

/* The project's files made anew from the sorted listing, taking over what
 * is known of those that did not change (same size and time, or the same
 * hash). True if any file came, went or changed */
internal b32 files_update(Project *p, StrList *all) {
    Arena *next_arena = ArenaAlloc(GB(4));
    PFile *next = (PFile *)next_arena->base;
    u32 next_count = 0;
    u32 old = 0; /* walks the files known, which are sorted too */
    b32 changed = b_false;
    for (u32 i = 0; i < all->count; i++) {
        String8 path = all->v[i];
        if (i && Str8Match(path, all->v[i - 1]))
            continue;
        ArenaTemp scratch = ScratchGet(0, 0);
        String8 full = Str8PathJoin(scratch.arena, p->root, path);
        OS_Stat st = OS_StatPath(full);
        if (st.kind != OS_Kind_File) { /* deleted, a symlink, a submodule */
            ScratchRelease(scratch);
            continue;
        }
        while (old < p->file_count && Str8Cmp(p->files[old].path, path) < 0) {
            old++; /* known, and gone */
            changed = b_true;
        }
        PFile *was = old < p->file_count && Str8Match(p->files[old].path, path) ? &p->files[old] : 0;
        if (was)
            old++;
        PFile *f = GrowStruct(next_arena, PFile);
        next_count++;
        if (was && was->size == st.size && was->mtime == st.mtime) {
            *f = *was;
            ScratchRelease(scratch);
            continue;
        }
        String8 text = OS_FileRead(scratch.arena, full);
        String8 hash = HashToHex(scratch.arena, HashBytes(text));
        if (was && Str8Match(was->hash, hash)) { /* touched, not changed */
            *f = *was;
            f->mtime = st.mtime;
        } else {
            file_measure(p, f, was, path, st, text, hash);
            changed = b_true;
        }
        ScratchRelease(scratch);
    }
    if (old < p->file_count)
        changed = b_true;
    ArenaRelease(p->file_arena);
    p->file_arena = next_arena;
    p->files = next;
    p->file_count = next_count;
    return changed;
}

/* when the repositories' indexes last changed, added up: a commit changes
 * nothing on disk but what counts as uncommitted */
internal u64 git_index_stamp(Project *p) {
    ArenaTemp scratch = ScratchGet(0, 0);
    u64 stamp = 0;
    for (u32 i = 0; i < p->repo_count; i++) {
        String8 at = p->repos[i].size ? Str8PathJoin(scratch.arena, p->root, p->repos[i]) : p->root;
        /* the repository's index; the project may be a directory some way inside it */
        for (u32 up = 0; up < 32 && at.size > 1; up++) {
            OS_Stat st = OS_StatPath(Str8PathJoin(scratch.arena, at, Str8Lit(".git/index")));
            if (st.kind != OS_Kind_None) {
                stamp += st.mtime;
                break;
            }
            at = Str8PathDir(at);
        }
    }
    ScratchRelease(scratch);
    return stamp;
}

b32 Proj_Refresh(Project *p) {
    if (p->remote)
        return remote_refresh(p);
    u64 t0 = OS_NowMs();
    time_note("start");
    Proj_EndIdle(p);
    /* told that nothing changed: nothing to look at */
    if (p->watch && !p->hinted && OS_WatchPoll(p->watch) == 0) {
        p->last_parsed = 0;
        p->last_ms = 0;
        return b_false;
    }
    p->hinted = b_false;

    Arena *list_arena = ArenaAlloc(GB(4));
    StrList all = { 0 };
    list_files(p, list_arena, &all);
    b32 changed = files_update(p, &all);
    ArenaRelease(list_arena);
    time_note("listing the files");

    u64 stamp = git_index_stamp(p);
    if (p->in_git && (changed || stamp != p->git_stamp || !p->hunk_arena)) {
        b32 had = p->hunk_count != 0;
        uncommitted(p);
        if (stamp != p->git_stamp && (had || p->hunk_count))
            changed = b_true;
        p->git_stamp = stamp;
    }
    time_note("git");

    p->last_parsed = changed ? run_frontends(p) : 0;
    time_note("frontends, assembling");
    if (changed && p->watch)
        watch_dirs(p);
    p->last_ms = OS_NowMs() - t0;
    return changed;
}

#include "project_index.c"
