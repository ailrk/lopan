#include "code.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Layers that need the project's files (docs/layers.md): what git remembers (churn, age, owner), and the project's own
 * commands (.lopan/layers).
 *
 * Such a layer is a command. It gets the index on stdin, runs in the project's
 * directory, and prints records of the index format under its own name:
 *
 *     a <node> <layer> <value>        something about a node
 *     e <layer> <src> <dst> <count>   a line between two nodes
 *
 * What one of lopan's own printed is kept in the user's cache and used again while the index,
 * the command and the repository's state are the same: they read nothing
 * else. What a project's own reads is not known (a coverage.info git
 * ignores, a program's answer), so it is run each time it is asked for.
 */

#define NONE NODE_NONE

/* the project's layers: lopan's own that need files, and those in .lopan/layers */
internal Layers *layers_load(Project *p) {
    Layers *l = Table_Make();
    String8 exe_dir = Str8PathDir(OS_ExePath(l->arena));
    Table_Read(l, OS_FileRead(l->arena, Str8PathJoin(l->arena, Lopan_Home(l->arena), Str8Lit("layers"))), exe_dir, 0,
               b_true);
    Table_Read(l, OS_FileRead(l->arena, Str8PathJoin(l->arena, Code_Root(p), Str8Lit(".lopan/layers"))), exe_dir,
               l->count, b_false);
    return l;
}

internal b32 is_layer(Layers *l, String8 name) {
    for (u32 i = 0; i < l->count; i++)
        if (Str8Match(l->v[i].name, name))
            return b_true;
    return b_false;
}

/* The index as a layer is given it: without what layers added, so that one
 * layer does not see another's records, and its answer can be kept. */
internal String8 layer_input(Layers *l, Index *ix, Arena *arena) {
    Out all = OutMake();
    Idx_Write(ix, &all, Idx_Nodes | Idx_Edges | Idx_Attrs);
    String8 text = OutString(&all);
    u8 *out = (u8 *)ArenaPushAlignedNoZero(arena, text.size + 1, 1);
    usize n = 0;
    while (text.size) {
        u8 *start = text.str;
        String8 line = Str8Eat(&text, '\n');
        usize len = (usize)(text.str - start);
        if (!text.size && line.size && start[len - 1] != '\n')
            len = line.size;
        b32 keep = b_true;
        if (line.size > 2 && line.str[1] == '\t' && (line.str[0] == 'a' || line.str[0] == 'e')) {
            String8 rest = Str8Skip(line, 2);
            String8 f1 = Str8Eat(&rest, '\t'), f2 = Str8Eat(&rest, '\t');
            String8 name = line.str[0] == 'e' ? f1 : f2;
            if (Str8HasPrefix(name, Str8Lit("layer:")) || Str8HasPrefix(name, Str8Lit("layer-")) || is_layer(l, name))
                keep = b_false;
        }
        if (keep) {
            MemCopy(out + n, start, len);
            n += len;
        }
    }
    ArenaRelease(all.arena);
    return Str8(out, n);
}

/* what a layer may depend on besides the index: where the repository is */
internal u64 repo_stamp(Arena *arena, String8 root) {
    String8 at = root;
    for (u32 up = 0; up < 32 && at.size > 1; up++) {
        String8 git = Str8PathJoin(arena, at, Str8Lit(".git"));
        if (OS_StatPath(git).kind != OS_Kind_None) {
            OS_Stat a = OS_StatPath(Str8PathJoin(arena, git, Str8Lit("index")));
            OS_Stat b = OS_StatPath(Str8PathJoin(arena, git, Str8Lit("logs/HEAD")));
            OS_Stat c = OS_StatPath(Str8PathJoin(arena, git, Str8Lit("HEAD")));
            return a.mtime * 31 + b.mtime * 17 + b.size + c.mtime;
        }
        at = Str8PathDir(at);
    }
    return 0;
}

/* where what a layer says is kept; empty for a project's own: neither read nor kept */
internal String8 layer_kept_at(LayerDef *d, Project *p, Arena *arena) {
    char file[96];
    snprintf(file, sizeof(file), "layer-%.*s", (int)Min(d->name.size, 60), (char *)d->name.str);
    return d->own ? Code_CachePath(p, arena, file) : Str8(0, 0);
}

/* What a layer says, in `arena`, of a project whose directory is `root`, with what was kept in `path` (empty: nothing is); the
 * program it runs is `who` meanwhile. It only reads the index */
internal b32 layer_fetch(Layers *l, LayerDef *d, Index *ix, String8 root, String8 path, OS_Running *who, Arena *arena,
                         String8 *out, Out *message) {
    /* what the answer depends on: the project as it is (the root's hash
     * covers every file's text), the command, the repository's state. The
     * index is written out for the command only if there is no answer kept. */
    String8 root_hash = ix->root != NONE ? ix->nodes[ix->root].hash : Str8(0, 0);
    String8 key =
        HashToHex(arena, HashBytes(Str8F(arena, "%.*s\n%.*s\n%llu\n%.*s", Str8Expand(root_hash), Str8Expand(d->line),
                                         (unsigned long long)repo_stamp(arena, root), Str8Expand(d->drawing))));
    String8 answer = { 0 };
    b32 have = b_false;
    if (path.size) {
        String8 kept = OS_FileRead(arena, path);
        String8 head = Str8Eat(&kept, '\n');
        String8 magic = Str8Eat(&head, '\t');
        if (Str8Match(magic, Str8Lit("lopan-layer 1")) && Str8Match(head, key)) {
            answer = kept;
            have = b_true;
        }
    }
    b32 ok = b_true;
    if (!have) {
        i32 code = 0;
        String8 input = layer_input(l, ix, arena);
        answer = OS_RunOf(who, arena, d->argv, d->argc, root, input, b_true, &code);
        if (code != 0) {
            ok = b_false;
            if (message)
                OutF(message, "layer %.*s: `%.*s` failed (exit %d)", Str8Expand(d->name), Str8Expand(d->line), code);
        } else if (path.size) {
            Out o = OutMake();
            OutF(&o, "lopan-layer 1\t%.*s\n", Str8Expand(key));
            OutStr(&o, answer);
            OS_MakeDirs(Str8PathDir(path));
            OS_FileWrite(path, OutString(&o));
            ArenaRelease(o.arena);
        }
    }
    if (ok)
        *out = answer;
    return ok;
}

/* ---- made for whoever asks, beside its questions (docs/remote.md, layer) ----
 *
 * The window asks for a layer, and later for it to end. Until then it is
 * kept right: made again each time the project changed. That is done on a
 * thread, on an index of its own, as a git log of some seconds or a command
 * of the project's must not hold up the next question. What it said goes
 * into every index sent from then on; what it said before stays in there
 * until the new answer has come.
 */

/* one layer being made. It belongs to its thread and to the layer it is for: the second to let go of it releases it */
typedef struct {
    Arena *arena;
    Layers *l;
    LayerDef *d;
    Index *ix;
    String8 root, path, answer;
    OS_Running who;
    b32 ok, says; /* says: on stderr, why a command failed */
    u32 state;    /* Making_... */
} Making;

enum {
    Making_On,
    Making_Done,
    Making_Unwanted
};

/* one that was asked for */
typedef struct {
    Arena *arena; /* its name, and what it said */
    String8 name, answer;
    Making *making;
    b32 has, stale; /* an answer; one that is to be made again */
    b32 failed; /* the last time. Without an answer from before it is over then: not wanted any more once that is said */
    String8 warn, warn_arg; /* to be said to the window, once */
} Wanted;

struct Served {
    Layers *l;
    String8 root;
    Arena *arena;
    Wanted v[32];
    u32 count;
    b32 changed; /* what is sent of them is another than when last asked (Served_Look) */
    b32 quiet; /* else it answers a command in a terminal, that is told what went wrong and ended by Ctrl+C with all it runs */
};

internal void making_free(Making *m) {
    Table_Release(m->l);
    ArenaRelease(m->arena);
}

internal void making_work(void *arg) {
    Making *m = arg;
    Out why = OutMake();
    m->ok = layer_fetch(m->l, m->d, m->ix, m->root, m->path, &m->who, m->arena, &m->answer, &why);
    if (!m->ok && m->says)
        OS_EPrintF("%.*s\n", Str8Expand(OutString(&why)));
    ArenaRelease(why.arena);
    Idx_Release(m->ix);
    if (__atomic_exchange_n(&m->state, Making_Done, __ATOMIC_ACQ_REL) == Making_Unwanted)
        making_free(m);
}

internal void making_drop(Making *m) {
    if (!m)
        return;
    OS_RunEnd(&m->who); /* (a command may never end by itself) */
    if (__atomic_exchange_n(&m->state, Making_Unwanted, __ATOMIC_ACQ_REL) == Making_Done)
        making_free(m);
}

/* the table once more, for a thread that may outlive this one */
internal Layers *layers_copy(Layers *l) {
    Arena *arena = ArenaAlloc(MB(16));
    Layers *c = PushStruct(arena, Layers);
    c->arena = arena;
    c->v = PushArray(arena, LayerDef, l->count + 1);
    c->count = l->count;
    for (u32 i = 0; i < l->count; i++) {
        LayerDef *d = &c->v[i];
        *d = l->v[i];
        String8 *texts[] = { &d->name, &d->drawing, &d->line, &d->about, &d->low, &d->high };
        for (u32 k = 0; k < ArrayCount(texts); k++)
            *texts[k] = Str8Copy(arena, *texts[k]);
        for (u32 k = 0; k < d->argc; k++)
            d->argv[k] = Str8Copy(arena, d->argv[k]);
    }
    return c;
}

/* ix: the project's index, which goes to it; 0: it makes one.
 * The command is the one that was there when the window was told of the layer, not what .lopan/layers says by now: the user
 * asked for that one, and what came with a pull since they have not seen */
internal void making_start(Served *s, Wanted *w, Project *p, Index *ix) {
    Arena *arena = ArenaAlloc(GB(4));
    Making *m = PushStruct(arena, Making);
    m->arena = arena;
    m->l = layers_copy(s->l);
    m->d = Table_Find(m->l, w->name);
    m->root = Str8Copy(arena, Code_Root(p));
    m->who.family = s->quiet; /* (a script of the project's may start others) */
    m->says = !s->quiet;
    w->stale = b_false;
    m->path = layer_kept_at(m->d, p, arena);
    m->ix = ix ? ix : Idx_Make();
    if (!ix)
        Code_Index(p, m->ix);
    w->making = m;
    if (!OS_ThreadStart(making_work, m))
        making_work(m);
}

Served *Served_Make(Project *p, b32 quiet) {
    Arena *arena = ArenaAlloc(MB(1));
    Served *s = PushStruct(arena, Served);
    s->arena = arena;
    s->l = layers_load(p);
    s->quiet = quiet;
    OS_SetEnv("LOPAN_HOME", Lopan_Home(arena)); /* (for the commands: before there is a thread that reads it) */
    return s;
}

void Served_Release(Served *s) {
    if (!s)
        return;
    for (u32 i = 0; i < s->count; i++) {
        making_drop(s->v[i].making);
        ArenaRelease(s->v[i].arena);
    }
    Table_Release(s->l);
    ArenaRelease(s->arena);
}

/* The project is cut another way: what is asked for stays so, and is made again */
void Served_Stale(Served *s) {
    for (u32 i = 0; i < s->count; i++)
        s->v[i].stale = b_true;
}

internal void wanted_drop(Served *s, u32 at) {
    Wanted w = s->v[at];
    s->changed |= w.has;
    making_drop(w.making);
    ArenaRelease(w.arena);
    s->v[at] = s->v[--s->count];
}

/* A layer is wanted from now on, or not any more. by_user: a person asked for it, and no program of its own accord. False,
 * and why, if it can't be had */
b32 Served_Want(Served *s, String8 name, b32 on, b32 by_user, Out *why) {
    LayerDef *d = Table_Find(s->l, name);
    if (!d || Table_ByIndex(d)) {
        OutF(why, "no layer called %.*s", Str8Expand(name));
        return b_false;
    }
    if (on && !d->own && !by_user) {
        OutF(why, "%.*s is a layer of the project's own. It runs a command, so only the user can ask for it",
             Str8Expand(name));
        return b_false;
    }
    u32 at = 0;
    while (at < s->count && !Str8Match(s->v[at].name, name))
        at++;
    if (on && at == s->count) {
        if (s->count == ArrayCount(s->v)) {
            OutStr(why, Str8Lit("too many layers are on"));
            return b_false;
        }
        Arena *arena = ArenaAlloc(GB(4));
        s->v[s->count++] = (Wanted){ .arena = arena, .name = Str8Copy(arena, name), .stale = b_true };
    } else if (on && s->v[at].failed) {
        s->v[at].failed = b_false; /* asked for again: tried again */
        s->v[at].stale = b_true;
    } else if (!on && at < s->count) {
        wanted_drop(s, at);
    }
    return b_true;
}

/* what an answer has to say to whoever asked for it: the text of its first `!` line, or that there is nothing in it. A phrase
 * the window can have in its own language, for a layer's name (warn) */
internal String8 answer_note(Arena *arena, String8 answer) {
    b32 any = b_false;
    while (answer.size) {
        String8 line = Str8Eat(&answer, '\n');
        if (line.size > 2 && line.str[0] == '!' && (line.str[1] == '\t' || line.str[1] == ' ')) {
            String8 note = Str8Trim(Str8Skip(line, 2));
            return Str8Cat2(arena, Str8Lit("%.*s: "), Str8Prefix(note, Min(note.size, 200)));
        }
        any = any || (line.size > 2 && line.str[1] == '\t' && (line.str[0] == 'a' || line.str[0] == 'e'));
    }
    return any ? Str8(0, 0) : Str8Lit("%.*s: nothing to show here");
}

/* Has any of them something new to send? project_changed: they are made again, but not begun yet: the window asks for the
 * index now, and that one can be had (Served_Take) */
b32 Served_Look(Served *s, Project *p, b32 project_changed) {
    for (u32 i = 0; i < s->count; i++) {
        Wanted *w = &s->v[i];
        w->stale |= project_changed && (w->has || !w->failed);
        Making *m = w->making;
        if (m && __atomic_load_n(&m->state, __ATOMIC_ACQUIRE) == Making_Done) {
            String8 name = Str8Copy(m->arena, w->name);
            b32 same = m->ok && w->has && Str8Match(m->answer, w->answer);
            if (m->ok && !same) {
                ArenaClear(w->arena);
                w->name = Str8Copy(w->arena, name);
                w->answer = Str8Copy(w->arena, m->answer);
                w->warn = answer_note(w->arena, w->answer);
                w->has = s->changed = b_true;
            } else if (!m->ok && !w->failed) {
                w->warn = Str8Lit("layer %.*s failed"); /* (once, and not with every change of the project) */
            }
            w->failed = !m->ok;
            w->stale &= w->has || !w->failed;
            making_free(m);
            w->making = 0;
        }
        if (w->stale && !w->making && !project_changed)
            making_start(s, w, p, 0);
    }
    b32 changed = s->changed;
    s->changed = b_false;
    return changed;
}

/* An index that was sent isn't needed any more: one that is to be made again is made of it, which saves making another.
 * (It has what they say themselves in it: none is given that) */
void Served_Take(Served *s, Project *p, Index *ix) {
    for (u32 i = 0; i < s->count; i++)
        if (s->v[i].stale && !s->v[i].making) {
            making_start(s, &s->v[i], p, ix);
            return;
        }
    Idx_Release(ix);
}

/* the next thing to be said of them (a phrase, for the layer's name): one at a time, as the window shows one. Empty: nothing.
 * One that failed and has nothing from before is not wanted any more from here on */
String8 Served_Warning(Served *s, Arena *arena, String8 *name) {
    for (u32 i = 0; i < s->count; i++) {
        Wanted *w = &s->v[i];
        if (!w->warn.size)
            continue;
        String8 said = Str8Copy(arena, w->warn);
        *name = Str8Copy(arena, w->name);
        w->warn = Str8(0, 0);
        if (w->failed && !w->has)
            wanted_drop(s, i);
        return said;
    }
    return Str8(0, 0);
}

/* into an index to be sent: which layers can be asked for, and what those say that were */
void Served_Into(Served *s, Index *ix) {
    for (u32 i = 0; i < s->l->count; i++) {
        LayerDef *d = &s->l->v[i];
        if (Table_ByIndex(d))
            continue;
        Wanted *w = 0;
        for (u32 k = 0; k < s->count; k++)
            if (s->v[k].has && Str8Match(s->v[k].name, d->name))
                w = &s->v[k];
        Table_Say(d, ix, !w);
        if (w)
            Table_Take(d, ix, w->answer, 0);
    }
    Idx_LinkAttrs(ix);
}

/* is an attribute of this name, or an edge of this type, one of theirs? */
b32 Served_Owns(Served *s, String8 name) {
    for (u32 i = 0; i < s->count; i++)
        if (Str8Match(s->v[i].name, name))
            return b_true;
    return b_false;
}

/* ---- churn, age, owner ---- */

internal int cmp_u64_(void const *a, void const *b, void *ctx) {
    (void)ctx;
    u64 x = *(u64 const *)a, y = *(u64 const *)b;
    return (x > y) - (x < y);
}

internal u32 file_of_(Index *ix, u32 at) {
    for (; at != NONE; at = ix->nodes[at].parent) {
        if (ix->nodes[at].kind_id == Kind_File)
            return at;
        if (ix->nodes[at].kind_id == Kind_Dir)
            return NONE;
    }
    return NONE;
}

/* What git remembers, for the layers that ask: the last 5000 commits of
 * each repository the project is in or holds, newest first. Every time a
 * commit changed a file of the index is one Touch. */
typedef struct {
    u32 node, commit;
} Touch;
typedef struct {
    Touch *touches;
    u32 touch_count;
    u64 *when;
    String8 *who;
    u32 commit_count; /* per commit: seconds since 1970, author */
    b32 shallow;      /* a repository was cloned without its past */
} History;

internal History history(Index *ix, Arena *arena) {
    History h = { 0 };
    /* the repositories: the directory itself (or one it is inside), else those up to three directories down */
    String8 repos[256];
    u32 repo_count = 0;
    {
        String8 ask[] = { Str8Lit("rev-parse"), Str8Lit("--is-inside-work-tree") };
        i32 code;
        Git_Ask(arena, Str8Lit("."), ask, ArrayCount(ask), Str8(0, 0), &code);
        if (code == 0)
            repos[repo_count++] = Str8(0, 0);
    }
    if (!repo_count) {
        for (u32 i = 0; i < ix->node_count && repo_count < ArrayCount(repos); i++) {
            Node *n = &ix->nodes[i];
            if (n->kind_id != Kind_Dir || n->depth < 1 || n->depth > 3)
                continue;
            b32 inside = b_false;
            for (u32 k = 0; k < repo_count && !inside; k++)
                inside =
                    Str8HasPrefix(n->id, repos[k]) && n->id.size > repos[k].size && n->id.str[repos[k].size] == '/';
            if (inside)
                continue;
            if (OS_StatPath(Str8PathJoin(arena, n->id, Str8Lit(".git"))).kind != OS_Kind_None)
                repos[repo_count++] = n->id;
        }
    }
    u32 touch_cap = 0, commit_cap = 0;
    for (u32 r = 0; r < repo_count; r++) {
        String8 where = repos[r].size ? repos[r] : Str8Lit(".");
        String8 ask[] = {
            Str8Lit("log"), Str8Lit("--no-merges"), Str8Lit("--name-only"), Str8Lit("--format=%x01%ct%x09%an"),
            Str8Lit("-n"),  Str8Lit("5000"),        Str8Lit("--relative"),  Str8Lit("--"),
            Str8Lit("."),
        };
        i32 code;
        String8 log = Git_Ask(arena, where, ask, ArrayCount(ask), Str8(0, 0), &code);
        if (code != 0)
            continue;
        {
            String8 shallow[] = { Str8Lit("rev-parse"), Str8Lit("--is-shallow-repository") };
            i32 sc;
            if (Str8HasPrefix(Str8Trim(Git_Ask(arena, where, shallow, ArrayCount(shallow), Str8(0, 0), &sc)),
                              Str8Lit("true")))
                h.shallow = b_true;
        }
        while (log.size) {
            String8 line = Str8Eat(&log, '\n');
            if (!line.size)
                continue;
            if (line.str[0] == 1) {
                line = Str8Skip(line, 1);
                String8 t = Str8Eat(&line, '\t');
                if (h.commit_count == commit_cap) {
                    u32 cap = commit_cap ? commit_cap * 2 : 1024;
                    u64 *w = PushArray(arena, u64, cap);
                    String8 *a = PushArray(arena, String8, cap);
                    if (h.commit_count) {
                        MemCopy(w, h.when, sizeof(u64) * h.commit_count);
                        MemCopy(a, h.who, sizeof(String8) * h.commit_count);
                    }
                    h.when = w;
                    h.who = a;
                    commit_cap = cap;
                }
                h.when[h.commit_count] = Str8ToU64(t, 10);
                h.who[h.commit_count++] = line;
                continue;
            }
            if (!h.commit_count)
                continue;
            u32 at = Idx_Find(ix, repos[r].size ? Str8PathJoin(arena, repos[r], line) : line);
            if (at == NONE)
                continue;
            if (h.touch_count == touch_cap) {
                u32 cap = touch_cap ? touch_cap * 2 : 4096;
                Touch *t = PushArray(arena, Touch, cap);
                if (h.touch_count)
                    MemCopy(t, h.touches, sizeof(Touch) * h.touch_count);
                h.touches = t;
                touch_cap = cap;
            }
            h.touches[h.touch_count].node = at;
            h.touches[h.touch_count++].commit = h.commit_count - 1;
        }
    }
    return h;
}

/* too little of the past to say anything from: said, and nothing else is */
internal b32 history_thin(History *h, Out *out) {
    if (h->commit_count >= 3)
        return b_false;
    if (h->shallow)
        OutStr(out,
               Str8Lit("!\tthe repository was cloned without its history: nothing to go by. `git fetch --unshallow` "
                       "brings it\n"));
    else if (!h->commit_count)
        OutStr(out, Str8Lit("!\tno git history here\n"));
    else
        OutStr(out, Str8Lit("!\ttoo little git history to go by\n"));
    return b_true;
}

/* churn: in how many commits each file changed. A tint. */
internal void layer_churn(Index *ix, Out *out) {
    Arena *arena = ArenaAlloc(GB(4));
    History h = history(ix, arena);
    if (history_thin(&h, out)) {
        ArenaRelease(arena);
        return;
    }
    u32 *count = PushArray(arena, u32, ix->node_count + 1);
    for (u32 i = 0; i < h.touch_count; i++)
        count[h.touches[i].node]++;
    for (u32 i = 0; i < ix->node_count; i++) {
        if (!count[i])
            continue;
        OutStr(out, Str8Lit("a\t"));
        OutField(out, ix->nodes[i].id);
        OutF(out, "\tchurn\t%u\n", count[i]);
    }
    ArenaRelease(arena);
}

/* age: days since each file last changed, counted from the newest commit
 * there is (so the answer does not change by itself overnight). Drawn as
 * a fade: strong is just changed, pale is long untouched. */
internal void layer_age(Index *ix, Out *out) {
    Arena *arena = ArenaAlloc(GB(4));
    History h = history(ix, arena);
    if (history_thin(&h, out)) {
        ArenaRelease(arena);
        return;
    }
    u64 *last = PushArray(arena, u64, ix->node_count + 1), newest = 0;
    for (u32 i = 0; i < h.commit_count; i++)
        if (h.when[i] > newest)
            newest = h.when[i];
    for (u32 i = 0; i < h.touch_count; i++) {
        u64 t = h.when[h.touches[i].commit];
        if (t > last[h.touches[i].node])
            last[h.touches[i].node] = t;
    }
    for (u32 i = 0; i < ix->node_count; i++) {
        if (!last[i])
            continue;
        OutStr(out, Str8Lit("a\t"));
        OutField(out, ix->nodes[i].id);
        OutF(out, "\tage\t%llu\n", (unsigned long long)((newest - last[i]) / 86400));
    }
    ArenaRelease(arena);
}

/* owner: who changed each file in the most commits. A kind: the seven
 * names with the most files, and "others". */
internal void layer_owner(Index *ix, Out *out) {
    Arena *arena = ArenaAlloc(GB(4));
    History h = history(ix, arena);
    if (history_thin(&h, out)) {
        ArenaRelease(arena);
        return;
    }
    /* authors, numbered */
    String8 *names = PushArray(arena, String8, h.commit_count + 1);
    u32 *author = PushArray(arena, u32, h.commit_count + 1), name_count = 0;
    for (u32 i = 0; i < h.commit_count; i++) {
        u32 k = 0;
        while (k < name_count && !Str8Match(names[k], h.who[i]))
            k++;
        if (k == name_count)
            names[name_count++] = h.who[i];
        author[i] = k;
    }
    /* per file, the author with the most touches: touches are sorted by (node, author) and counted in runs */
    u32 n = ix->node_count;
    u32 *touch_node = PushArray(arena, u32, h.touch_count + 1),
        *touch_author = PushArray(arena, u32, h.touch_count + 1);
    for (u32 i = 0; i < h.touch_count; i++) {
        touch_node[i] = h.touches[i].node;
        touch_author[i] = author[h.touches[i].commit];
    }
    Buckets touches = Bucket(arena, touch_node, touch_author, h.touch_count, n);
    u32 *first = touches.first, *by = touches.list;
    u32 *owner = PushArray(arena, u32, n + 1), *files = PushArray(arena, u32, name_count + 1);
    u32 *tally = PushArray(arena, u32, name_count + 1);
    for (u32 i = 0; i < n; i++) {
        owner[i] = NONE;
        if (first[i] == first[i + 1])
            continue;
        u32 best = NONE;
        for (u32 k = first[i]; k < first[i + 1]; k++) {
            tally[by[k]]++;
            if (best == NONE || tally[by[k]] > tally[best])
                best = by[k];
        }
        for (u32 k = first[i]; k < first[i + 1]; k++)
            tally[by[k]] = 0;
        owner[i] = best;
        files[best]++;
    }
    /* the seven with the most files keep their names */
    u8 *top = PushArray(arena, u8, name_count + 1);
    for (u32 pick = 0; pick < 7; pick++) {
        u32 best = NONE;
        for (u32 k = 0; k < name_count; k++)
            if (!top[k] && files[k] && (best == NONE || files[k] > files[best]))
                best = k;
        if (best == NONE)
            break;
        top[best] = 1;
    }
    /* the most files first, so the colours are given in that order */
    for (u32 pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i < n; i++) {
            if (owner[i] == NONE || (pass == 0) != (top[owner[i]] != 0))
                continue;
            OutStr(out, Str8Lit("a\t"));
            OutField(out, ix->nodes[i].id);
            OutStr(out, Str8Lit("\towner\t"));
            OutField(out, pass == 0 ? names[owner[i]] : Str8Lit("others"));
            OutStr(out, Str8Lit("\n"));
        }
    }
    ArenaRelease(arena);
}

b32 Code_Layer(String8 name, Index *ix, Out *out) {
    if (Str8Match(name, Str8Lit("churn")))
        layer_churn(ix, out);
    else if (Str8Match(name, Str8Lit("age")))
        layer_age(ix, out);
    else if (Str8Match(name, Str8Lit("owner")))
        layer_owner(ix, out);
    else
        return b_false;
    return b_true;
}
