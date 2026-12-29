#include "lopan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Layers: other things to see on the same map (docs/layers.md).
 *
 * A layer is a command. It gets the index on stdin, runs in the project's
 * directory, and prints records of the index format under its own name:
 *
 *     a <node> <layer> <value>        something about a node
 *     e <layer> <src> <dst> <count>   a line between two nodes
 *
 * The core does not know what a layer means. A table (lang/layers beside
 * lopan, then .lopan/layers in the project) names each one and says how
 * its records are drawn: tint, kind, mark or lines. What one of lopan's
 * own printed is kept in the user's cache and used again while the index,
 * the command and the repository's state are the same: they read nothing
 * else. What a project's own reads is not known (a coverage.info git
 * ignores, a program's answer), so it is run each time it is asked for.
 *
 * Where the files are is where a command is run. A project on another
 * machine has its layers made there (Served, in the middle of this file),
 * but for those that go by the index alone: these are made here, on any
 * map of code.
 *
 * The layers that come with lopan are commands like any other:
 * `lopan layer churn`, and so on (the second half of this file).
 */

#define NONE NODE_NONE

typedef struct {
    String8 name, drawing, line, about, low, high; /* low, high: what the two ends of a tint mean */
    String8 argv[34];
    u32 argc;
    b32 own; /* lopan's own, and not the project's: its answer can be kept */
} LayerDef;

struct Layers {
    Arena *arena;
    LayerDef *v;
    u32 count;
};

internal b32 drawing_known(String8 d) {
    return Str8Match(d, Str8Lit("tint")) || Str8Match(d, Str8Lit("fade")) || Str8Match(d, Str8Lit("scale")) ||
           Str8Match(d, Str8Lit("kind")) || Str8Match(d, Str8Lit("mark")) || Str8Match(d, Str8Lit("lines"));
}

internal String8 word_eat(String8 *s) {
    *s = Str8Trim(*s);
    usize k = 0;
    while (k < s->size && s->str[k] != ' ' && s->str[k] != '\t')
        k++;
    String8 w = Str8Prefix(*s, k);
    *s = Str8Trim(Str8Skip(*s, k));
    return w;
}

/* a table's layers, after those there are; the first `kept` of these are not replaced by one of the same name.
 * own: the table is lopan's */
internal void layers_read(Layers *l, String8 text, String8 exe_dir, u32 kept, b32 own) {
    Arena *arena = l->arena;
    while (text.size) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        if (!line.size || line.str[0] == '#')
            continue;
        String8 name = word_eat(&line), drawing = word_eat(&line), about = { 0 };
        /* then, in quotes, a line for whoever wonders what it shows */
        if (line.size && line.str[0] == '"') {
            usize end = 1;
            while (end < line.size && line.str[end] != '"')
                end++;
            about = Str8Substr(line, 1, end);
            line = Str8Trim(Str8Skip(line, Min(line.size, end + 1)));
        }
        /* then low="…" and high="…": what the two ends of its colours mean, for the legend */
        String8 low = { 0 }, high = { 0 };
        for (;;) {
            b32 lo = Str8HasPrefix(line, Str8Lit("low=\"")), hi = Str8HasPrefix(line, Str8Lit("high=\""));
            if (!lo && !hi)
                break;
            usize from = lo ? 5 : 6, end = from;
            while (end < line.size && line.str[end] != '"')
                end++;
            if (lo)
                low = Str8Substr(line, from, end);
            else
                high = Str8Substr(line, from, end);
            line = Str8Trim(Str8Skip(line, Min(line.size, end + 1)));
        }
        if (!line.size || !drawing_known(drawing) || l->count == 64)
            continue;
        /* a layer of the same name said again replaces the first */
        u32 at = 0;
        while (at < l->count && !Str8Match(l->v[at].name, name))
            at++;
        LayerDef *d = &l->v[at];
        if (at < kept) {
            /* but for one of lopan's: a project may come from anyone, and a click on `churn` would run its command.
             * Said where that layer is described */
            String8 left_out = Str8Lit(" (Another of this name in .lopan/layers is left out.)");
            if (!Str8Match(Str8Suffix(d->about, left_out.size), left_out))
                d->about = Str8Cat2(arena, d->about, left_out);
            continue;
        }
        if (at == l->count)
            l->count++;
        MemZero(d, sizeof(*d));
        d->own = own;
        d->name = Str8Copy(arena, name);
        d->drawing = Str8Copy(arena, drawing);
        d->line = Str8Copy(arena, line);
        d->about = Str8Copy(arena, about);
        d->low = Str8Copy(arena, low);
        d->high = Str8Copy(arena, high);
        String8 rest = d->line;
        while (rest.size && d->argc < 32)
            d->argv[d->argc++] = word_eat(&rest);
        /* a command shipped next to lopan is found without PATH */
        if (Str8FindByte(d->argv[0], '/') == STR8_NOT_FOUND) {
            String8 near = Str8PathJoin(arena, exe_dir, Str8Cat2(arena, d->argv[0], Str8Lit(OS_EXE)));
            if (OS_StatPath(near).kind == OS_Kind_File)
                d->argv[0] = near;
        }
    }
}

/* one of lopan's own that reads nothing but the index: made wherever the map is */
internal b32 by_index(LayerDef *d) {
    String8 const names[] = { Str8Lit("level"), Str8Lit("steps"), Str8Lit("cycle"), Str8Lit("coupling") };
    b32 of_lopan = d->own && d->argc == 3 && Str8Match(d->argv[1], Str8Lit("layer")) &&
                   Str8Match(Str8PathBase(d->argv[0]), Str8Lit("lopan" OS_EXE));
    for (u32 i = 0; i < ArrayCount(names) && of_lopan; i++)
        if (Str8Match(d->argv[2], names[i]))
            return b_true;
    return b_false;
}

Layers *Layers_Load(Project *p) {
    Arena *arena = ArenaAlloc(MB(16));
    Layers *l = PushStruct(arena, Layers);
    l->arena = arena;
    l->v = PushArray(arena, LayerDef, 64);
    String8 exe_dir = Str8PathDir(OS_ExePath(arena));
    /* the layers that come with lopan are about files and their history */
    if (Proj_Can(p) & Source_Files)
        layers_read(l, OS_FileRead(arena, Str8PathJoin(arena, Lopan_Home(arena), Str8Lit("layers"))), exe_dir, 0,
                    b_true);
    if (Proj_IsRemote(p)) {
        /* the files are elsewhere: whoever has them says which other layers there are, and makes them */
        u32 kept = 0;
        for (u32 i = 0; i < l->count; i++)
            if (by_index(&l->v[i]))
                l->v[kept++] = l->v[i];
        l->count = kept;
        return l;
    }
    layers_read(l, OS_FileRead(arena, Str8PathJoin(arena, Proj_Root(p), Str8Lit(".lopan/layers"))), exe_dir, l->count,
                b_false);
    return l;
}

u32 Layers_Count(Layers *l) {
    return l->count;
}
String8 Layers_Name(Layers *l, u32 i) {
    return i < l->count ? l->v[i].name : Str8(0, 0);
}
String8 Layers_Drawing(Layers *l, u32 i) {
    return i < l->count ? l->v[i].drawing : Str8(0, 0);
}

b32 Layers_Own(Layers *l, u32 i) {
    return i < l->count && l->v[i].own;
}

internal void root_says(Index *ix, char const *what, String8 name, String8 value) {
    ArenaTemp scratch = ScratchGet(0, 0);
    Idx_AddAttr(ix, Str8Lit("."), Str8Cat2(scratch.arena, Str8C(what), name), value);
    ScratchRelease(scratch);
}

/* a layer, as attributes of the root. asked: its values aren't here, but can be asked for */
internal void layer_list(LayerDef *d, Index *ix, b32 asked) {
    ArenaTemp scratch = ScratchGet(0, 0);
    if (asked)
        root_says(ix, "layer-ask:", d->name,
                  d->own ? d->drawing : Str8Cat2(scratch.arena, d->drawing, Str8Lit(" own")));
    else
        root_says(ix, "layer:", d->name, d->drawing);
    if (d->about.size)
        root_says(ix, "layer-about:", d->name, d->about);
    if (d->low.size)
        root_says(ix, "layer-low:", d->name, d->low);
    if (d->high.size)
        root_says(ix, "layer-high:", d->name, d->high);
    ScratchRelease(scratch);
}

/* the index says which layers there are, so whoever draws it can offer them */
void Layers_List(Layers *l, Index *ix) {
    for (u32 i = 0; i < l->count; i++)
        layer_list(&l->v[i], ix, b_false);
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

/* what a layer answered, into the index (linked again, so the next can read it) */
internal b32 layer_take(LayerDef *d, Index *ix, String8 answer, Out *message, Arena *arena) {
    /* only what it says under its own name is taken */
    Out o = OutMake();
    OutStr(&o, Str8Lit("lopan\t1\n"));
    u32 taken = 0, lines = 0;
    String8 note = { 0 };
    while (answer.size) {
        String8 line = Str8Eat(&answer, '\n');
        /* `! text`: something for the person looking, not for the map */
        if (line.size > 2 && line.str[0] == '!' && (line.str[1] == '\t' || line.str[1] == ' ')) {
            if (!note.size)
                note = Str8Trim(Str8Skip(line, 2));
            continue;
        }
        if (line.size < 3 || line.str[1] != '\t' || (line.str[0] != 'a' && line.str[0] != 'e'))
            continue;
        String8 rest = Str8Skip(line, 2);
        String8 f1 = Str8Eat(&rest, '\t'), f2 = Str8Eat(&rest, '\t');
        /* (and, of the root, the colours of its own words: layer-colour:NAME:WORD) */
        String8 colour_of = Str8Cat3(arena, Str8Lit("layer-colour:"), d->name, Str8Lit(":"));
        b32 own_colour = line.str[0] == 'a' && Str8Match(f1, Str8Lit(".")) && Str8HasPrefix(f2, colour_of);
        if (!Str8Match(line.str[0] == 'e' ? f1 : f2, d->name) && !own_colour)
            continue;
        /* a record cut short is completed or left out, never a reason to stop */
        if (line.str[0] == 'a') {
            if (!f1.size)
                continue;
            OutStr(&o, Str8Lit("a\t"));
            OutStr(&o, f1);
            OutStr(&o, Str8Lit("\t"));
            OutStr(&o, f2);
            OutStr(&o, Str8Lit("\t"));
            OutStr(&o, Str8Eat(&rest, '\t'));
            OutStr(&o, Str8Lit("\n"));
        } else {
            String8 dst = Str8Eat(&rest, '\t'), count = Str8Eat(&rest, '\t');
            if (!f2.size || !dst.size)
                continue;
            lines++;
            OutF(&o, "e\t%.*s\t%.*s\t%.*s\t%llu\tlayer\n", Str8Expand(f1), Str8Expand(f2), Str8Expand(dst),
                 (unsigned long long)Max((u64)1, Str8ToU64(count, 10)));
        }
        taken++;
    }
    if (taken)
        Idx_Parse(ix, OutString(&o), d->name);
    ArenaRelease(o.arena);
    if (message && note.size)
        OutF(message, "%.*s: %.*s", Str8Expand(d->name), (int)Min(note.size, 200), (char *)note.str);
    else if (message && !taken)
        OutF(message, "%.*s: nothing to show here", Str8Expand(d->name));
    /* it ran, whatever it found: said on the root, so an empty answer is not taken for one not asked */
    Idx_AddAttr(ix, Str8Lit("."), Str8Cat2(arena, Str8Lit("layer-ran:"), d->name), Str8F(arena, "%u", taken));
    if (lines)
        Idx_Link(ix);
    else
        Idx_LinkAttrs(ix);
    return b_true;
}

internal LayerDef *layer_def(Layers *l, String8 name) {
    for (u32 i = 0; i < l->count; i++)
        if (Str8Match(l->v[i].name, name))
            return &l->v[i];
    return 0;
}

b32 Layers_Has(Layers *l, String8 name) {
    return layer_def(l, name) != 0;
}

/* where what a layer says is kept; empty for a project's own: neither read nor kept */
internal String8 layer_kept_at(LayerDef *d, Project *p, Arena *arena) {
    char file[96];
    snprintf(file, sizeof(file), "layer-%.*s", (int)Min(d->name.size, 60), (char *)d->name.str);
    return d->own ? Proj_CachePath(p, arena, file) : Str8(0, 0);
}

internal b32 layer_fetch(Layers *l, LayerDef *d, Index *ix, String8 root, String8 path, OS_Running *who, Arena *arena,
                         String8 *out, Out *message);

/* What a layer says, in `arena`: the slow part (it may run a program),
 * and it only reads the index, so it can be done beside a window that
 * shows it. Layers_Take puts the answer into the index. */
b32 Layers_Fetch(Layers *l, Project *p, Index *ix, String8 name, Arena *arena, String8 *out, Out *message) {
    *out = Str8(0, 0);
    LayerDef *d = layer_def(l, name);
    if (!d) {
        if (message)
            OutF(message, "no layer called %.*s", Str8Expand(name));
        return b_false;
    }
    OS_SetEnv("LOPAN_HOME", Lopan_Home(arena));
    OS_Running who = { 0 };
    return layer_fetch(l, d, ix, Proj_Root(p), layer_kept_at(d, p, arena), &who, arena, out, message);
}

/* the same, of a project whose directory is `root`, with what was kept in `path`; the program it runs is `who` meanwhile */
internal b32 layer_fetch(Layers *l, LayerDef *d, Index *ix, String8 root, String8 path, OS_Running *who, Arena *arena,
                         String8 *out, Out *message) {
    /* The ones of lopan's own that read nothing but the index are run here,
     * on the index as it is: writing it out for another process to read
     * back costs more than they do. */
    if (by_index(d)) {
        Out o = OutMake();
        Layer_Builtin(d->argv[2], ix, &o);
        *out = Str8Copy(arena, OutString(&o));
        ArenaRelease(o.arena);
        return b_true;
    }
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

b32 Layers_Take(Layers *l, Index *ix, String8 name, String8 answer, Out *message) {
    LayerDef *d = layer_def(l, name);
    if (!d)
        return b_false;
    Arena *arena = ArenaAlloc(GB(1));
    b32 taken = layer_take(d, ix, answer, message, arena);
    ArenaRelease(arena);
    return taken;
}

b32 Layers_Run(Layers *l, Project *p, Index *ix, String8 name, Out *message) {
    Arena *arena = ArenaAlloc(GB(4));
    String8 answer;
    b32 ok = Layers_Fetch(l, p, ix, name, arena, &answer, message);
    if (ok)
        ok = Layers_Take(l, ix, name, answer, message);
    ArenaRelease(arena);
    return ok;
}

void Layers_Release(Layers *l) {
    ArenaRelease(l->arena);
}

/* ---- layers made for a window elsewhere (lopan serve; docs/remote.md, layer) ----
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
    Layers_Release(m->l);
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
    m->d = layer_def(m->l, w->name);
    m->root = Str8Copy(arena, Proj_Root(p));
    m->who.family = s->quiet; /* (a script of the project's may start others) */
    m->says = !s->quiet;
    w->stale = b_false;
    m->path = layer_kept_at(m->d, p, arena);
    m->ix = ix ? ix : Idx_Make();
    if (!ix)
        Proj_Index(p, m->ix);
    w->making = m;
    if (!OS_ThreadStart(making_work, m))
        making_work(m);
}

Served *Served_Make(Project *p, b32 quiet) {
    Arena *arena = ArenaAlloc(MB(1));
    Served *s = PushStruct(arena, Served);
    s->arena = arena;
    s->l = Layers_Load(p);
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
    Layers_Release(s->l);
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
    LayerDef *d = layer_def(s->l, name);
    if (!d || by_index(d)) {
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
        if (by_index(d))
            continue;
        Wanted *w = 0;
        for (u32 k = 0; k < s->count; k++)
            if (s->v[k].has && Str8Match(s->v[k].name, d->name))
                w = &s->v[k];
        layer_list(d, ix, !w);
        if (w)
            Layers_Take(s->l, ix, d->name, w->answer, 0);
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

/* ---- the layers that come with lopan ---- */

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

/* coupling: files that changed in the same commits three times or more
 * and that nothing in the code ties together: no call, use, import or
 * declaration between them, either way. Lines. (The index already has
 * what changed together, as `cochange` edges; this takes away the pairs
 * the code explains.) */
internal void layer_coupling(Index *ix, Out *out) {
    Arena *arena = ArenaAlloc(GB(2));
    /* pairs of files the code ties, as sorted (low, high) keys */
    u64 *tied = PushArray(arena, u64, ix->edge_count + 1);
    u32 tied_count = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (e->type_id == Edge_Cochange || Idx_IsLayer(ix, e->type) || e->src == NONE || e->dst == NONE)
            continue;
        u32 a = file_of_(ix, e->src), b = file_of_(ix, e->dst);
        if (a == NONE || b == NONE || a == b)
            continue;
        tied[tied_count++] = a < b ? ((u64)a << 32) | b : ((u64)b << 32) | a;
    }
    Sort(tied, tied_count, sizeof(u64), cmp_u64_, 0);
    u32 together = 0, found = 0;
    for (u32 i = 0; i < ix->edge_count; i++)
        if (ix->edges[i].type_id == Edge_Cochange)
            together++;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (e->type_id != Edge_Cochange || e->count < 3 || e->src == NONE || e->dst == NONE)
            continue;
        u64 key = e->src < e->dst ? ((u64)e->src << 32) | e->dst : ((u64)e->dst << 32) | e->src;
        u32 lo = 0, hi = tied_count;
        while (lo < hi) {
            u32 mid = (lo + hi) / 2;
            if (tied[mid] < key)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo < tied_count && tied[lo] == key)
            continue;
        OutStr(out, Str8Lit("e\tcoupling\t"));
        OutField(out, ix->nodes[e->src].id);
        OutStr(out, Str8Lit("\t"));
        OutField(out, ix->nodes[e->dst].id);
        OutF(out, "\t%u\n", e->count);
        found++;
    }
    if (!together)
        OutStr(out, Str8Lit("!\tno files here changed together often enough to tell\n"));
    else if (!found)
        OutStr(out, Str8Lit("!\tall that changes together is tied in the code: no hidden coupling found\n"));
    ArenaRelease(arena);
}

/* Some nodes as a graph (the files, or the children of one container):
 * an edge from one to each it calls, uses or imports something of.
 * Strongly connected components by two passes (Kosaraju), without
 * recursion: comp[] numbers them so that every edge between components
 * goes from a lower number to a higher one. */
typedef struct {
    u32 *nodes, count; /* node indices */
    u32 *local;        /* node -> index among them, or NONE */
    u32 *first, *to;   /* edges out, by file */
    u32 *rfirst, *rto; /* edges in */
    u32 *comp, comp_count;
    u32 *comp_size;
} Graph;

/* the files, in the order a search along the edges finishes with them */
internal u32 *finish_order(Graph *g, Arena *arena) {
    u32 fc = g->count;
    u32 *order = PushArray(arena, u32, fc + 1), done = 0;
    u8 *seen = PushArray(arena, u8, fc + 1);
    u32 *stack = PushArray(arena, u32, fc + 1), *next_edge = PushArray(arena, u32, fc + 1);
    for (u32 s = 0; s < fc; s++) {
        if (seen[s]) {
            continue;
        }
        u32 top = 0;
        stack[0] = s;
        next_edge[0] = g->first[s];
        seen[s] = 1;
        for (;;) {
            u32 x = stack[top];
            if (next_edge[top] < g->first[x + 1]) {
                u32 y = g->to[next_edge[top]++];
                if (!seen[y]) {
                    seen[y] = 1;
                    top++;
                    stack[top] = y;
                    next_edge[top] = g->first[y];
                }
            } else {
                order[done++] = x;
                if (!top) {
                    break;
                }
                top--;
            }
        }
    }
    return order;
}

/* Files that reach each other (a cycle) are one component: searched
 * against the edges, last finished first, each search is one. */
internal void find_components(Graph *g, Arena *arena, u32 *order) {
    u32 fc = g->count;
    u32 *stack = PushArray(arena, u32, fc + 1);
    g->comp = PushArray(arena, u32, fc + 1);
    g->comp_size = PushArray(arena, u32, fc + 1);
    for (u32 i = 0; i < fc; i++) {
        g->comp[i] = NONE;
    }
    for (u32 k = fc; k-- > 0;) {
        u32 s = order[k];
        if (g->comp[s] != NONE) {
            continue;
        }
        u32 c = g->comp_count++, top = 0;
        stack[top++] = s;
        g->comp[s] = c;
        while (top) {
            u32 x = stack[--top];
            g->comp_size[c]++;
            for (u32 e = g->rfirst[x]; e < g->rfirst[x + 1]; e++) {
                u32 y = g->rto[e];
                if (g->comp[y] == NONE) {
                    g->comp[y] = c;
                    stack[top++] = y;
                }
            }
        }
    }
}

/* The files and the code's lines between them (calls, uses, imports; not
 * within a file), both ways, and the components they make. */
/* the graph's edges, given as pairs of its own indices: both ways, and its rings */
internal void graph_finish(Graph *g, Arena *arena, u32 *src, u32 *dst, u32 edge_count) {
    Buckets out = Bucket(arena, src, dst, edge_count, g->count);
    Buckets in = Bucket(arena, dst, src, edge_count, g->count);
    g->first = out.first;
    g->to = out.list;
    g->rfirst = in.first;
    g->rto = in.list;
    find_components(g, arena, finish_order(g, arena));
}

/* the files, an edge from a file to each file it calls, uses or imports something of */
internal Graph file_graph(Index *ix, Arena *arena) {
    Graph g = { 0 };
    u32 n = ix->node_count;
    g.nodes = PushArray(arena, u32, n + 1);
    g.local = PushArray(arena, u32, n + 1);
    for (u32 i = 0; i < n; i++) {
        g.local[i] = NONE;
        if (ix->nodes[i].kind_id == Kind_File) {
            g.local[i] = g.count;
            g.nodes[g.count++] = i;
        }
    }

    u32 *src = PushArray(arena, u32, ix->edge_count + 1), *dst = PushArray(arena, u32, ix->edge_count + 1);
    u32 ec = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        b32 code = e->type_id == Edge_Call || e->type_id == Edge_Use || e->type_id == Edge_Import;
        if (!code || e->src == NONE || e->dst == NONE) {
            continue;
        }
        u32 a = file_of_(ix, e->src), b = file_of_(ix, e->dst);
        if (a == NONE || b == NONE || a == b) {
            continue;
        }
        src[ec] = g.local[a];
        dst[ec++] = g.local[b];
    }
    graph_finish(&g, arena, src, dst, ec);
    return g;
}

/* Where a file stands between what depends on nothing and what nothing
 * depends on (and, the same way, a definition among those beside it).
 *   steps   how far above the bottom: 0 uses no other file of the project,
 *           a file is one above the highest it uses. Absolute: a test that
 *           drives a whole library stands higher than the library's own
 *           entry point.
 *   level   the same as a share of the way, 0 to 100: steps below it over
 *           steps below and above it. Every entry point is 100 and every
 *           foundation 0, whichever part of the project it belongs to and
 *           however deep that part is.
 * Files that use each other in a ring share a place. */
internal void heights_write(Index *ix, Graph *gp, Arena *arena, Out *out, b32 relative) {
    Graph g = *gp;
    u32 *below = PushArray(arena, u32, g.comp_count + 1), *above = PushArray(arena, u32, g.comp_count + 1);
    Buckets members = Bucket(arena, g.comp, 0, g.count, g.comp_count);

    /* edges go from lower component numbers to higher: the highest are settled first for what is below */
    for (u32 c = g.comp_count; c-- > 0;) {
        u32 best = 0;
        for (u32 m = members.first[c]; m < members.first[c + 1]; m++) {
            u32 x = members.list[m];
            for (u32 e = g.first[x]; e < g.first[x + 1]; e++) {
                u32 d = g.comp[g.to[e]];
                if (d != c && below[d] + 1 > best) {
                    best = below[d] + 1;
                }
            }
        }
        below[c] = best;
    }
    /* and the lowest first for what is above: each passes its height on to what it uses */
    for (u32 c = 0; c < g.comp_count; c++) {
        for (u32 m = members.first[c]; m < members.first[c + 1]; m++) {
            u32 x = members.list[m];
            for (u32 e = g.first[x]; e < g.first[x + 1]; e++) {
                u32 d = g.comp[g.to[e]];
                if (d != c && above[c] + 1 > above[d]) {
                    above[d] = above[c] + 1;
                }
            }
        }
    }

    for (u32 i = 0; i < g.count; i++) {
        /* one tied to nothing has no place */
        b32 no_ties = g.first[i] == g.first[i + 1] && g.rfirst[i] == g.rfirst[i + 1];
        if (no_ties) {
            continue;
        }
        u32 c = g.comp[i];
        OutStr(out, Str8Lit("a\t"));
        OutField(out, ix->nodes[g.nodes[i]].id);
        if (relative) {
            u32 span = below[c] + above[c];
            u32 level = span ? (below[c] * 100 + span / 2) / span : 50;
            OutF(out, "\tlevel\t%u\n", level);
        } else {
            OutF(out, "\tsteps\t%u\n", below[c]);
        }
    }
}

/* inside a file, not a file or directory itself */
internal b32 inside_file(Index *ix, u32 at) {
    u32 kind = ix->nodes[at].kind_id;
    return kind != Kind_File && kind != Kind_Dir && file_of_(ix, at) != NONE;
}

/* Inside files, the children of each container as a graph of their own.
 * A call or use counts once, between the two children of the container
 * where its ends part ways: a method calling the one beside it, in its
 * class; calling a function beside the class, in the file, from the class. */
internal void inner_heights(Index *ix, Arena *arena, Out *out, b32 relative) {
    u32 n = ix->node_count;
    u32 *container = PushArrayNoZero(arena, u32, ix->edge_count + 1);
    u32 *from = PushArrayNoZero(arena, u32, ix->edge_count + 1), *to = PushArrayNoZero(arena, u32, ix->edge_count + 1);
    u32 pairs = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        b32 code = e->type_id == Edge_Call || e->type_id == Edge_Use || e->type_id == Edge_Import;
        if (!code || e->src == NONE || e->dst == NONE) {
            continue;
        }
        u32 under_a, under_b;
        u32 at = Idx_PartWays(ix, e->src, e->dst, &under_a, &under_b);
        if (at == NONE || under_a == NONE || under_b == NONE) {
            continue; /* the same place, or one holds the other */
        }
        if (!inside_file(ix, under_a) || !inside_file(ix, under_b)) {
            continue; /* between files: the files' own graph */
        }
        container[pairs] = at;
        from[pairs] = under_a;
        to[pairs] = under_b;
        pairs++;
    }

    Buckets by_container = Bucket(arena, container, 0, pairs, n);
    u32 *local = PushArrayNoZero(arena, u32, n + 1);
    for (u32 i = 0; i < n; i++) {
        local[i] = NONE;
    }
    for (u32 c = 0; c < n; c++) {
        u32 first = by_container.first[c], last = by_container.first[c + 1];
        if (first == last) {
            continue;
        }
        ArenaTemp t = ScratchGet(&arena, 1);
        Graph g = { 0 };
        g.local = local;
        g.nodes = PushArrayNoZero(t.arena, u32, 2 * (last - first) + 1);
        u32 *src = PushArrayNoZero(t.arena, u32, last - first + 1),
            *dst = PushArrayNoZero(t.arena, u32, last - first + 1);
        u32 edge_count = 0;
        for (u32 k = first; k < last; k++) {
            u32 p = by_container.list[k];
            u32 ends[2] = { from[p], to[p] };
            for (u32 e = 0; e < 2; e++) {
                if (local[ends[e]] == NONE) {
                    local[ends[e]] = g.count;
                    g.nodes[g.count++] = ends[e];
                }
            }
            src[edge_count] = local[from[p]];
            dst[edge_count] = local[to[p]];
            edge_count++;
        }
        graph_finish(&g, t.arena, src, dst, edge_count);
        heights_write(ix, &g, t.arena, out, relative);
        for (u32 k = 0; k < g.count; k++) {
            local[g.nodes[k]] = NONE;
        }
        ScratchRelease(t);
    }
}

/* level and steps: of the files among the files, and of what is inside a
 * file among what is beside it (the blocks of an opened file stand at
 * their own heights) */
internal void layer_height(Index *ix, Out *out, b32 relative) {
    Arena *arena = ArenaAlloc(GB(2));
    Graph files = file_graph(ix, arena);
    heights_write(ix, &files, arena, out, relative);
    inner_heights(ix, arena, out, relative);
    ArenaRelease(arena);
}

/* cycle: files that use each other in a ring, directly or through others.
 * A kind: each ring is a word of its own ("27 files: gyt.h"), named by
 * its size and the file in it that most of the others use; the biggest
 * first, so they get the colours. Past seven: "smaller rings". */
internal void layer_cycle(Index *ix, Out *out) {
    Arena *arena = ArenaAlloc(GB(2));
    Graph g = file_graph(ix, arena);
    /* per ring: the file with the most edges in from its own ring */
    u32 *best = PushArray(arena, u32, g.comp_count + 1), *best_in = PushArray(arena, u32, g.comp_count + 1);
    for (u32 c = 0; c < g.comp_count; c++)
        best[c] = NONE;
    for (u32 i = 0; i < g.count; i++) {
        u32 c = g.comp[i];
        if (g.comp_size[c] < 2)
            continue;
        u32 in = 0;
        for (u32 e = g.rfirst[i]; e < g.rfirst[i + 1]; e++)
            if (g.comp[g.rto[e]] == c)
                in++;
        if (best[c] == NONE || in > best_in[c]) {
            best[c] = i;
            best_in[c] = in;
        }
    }
    u8 *done = PushArray(arena, u8, g.comp_count + 1);
    u32 rings = 0;
    for (u32 c = 0; c < g.comp_count; c++)
        if (g.comp_size[c] >= 2)
            rings++;
    for (u32 pick = 0; pick < rings; pick++) {
        u32 c = NONE;
        for (u32 k = 0; k < g.comp_count; k++)
            if (g.comp_size[k] >= 2 && !done[k] && (c == NONE || g.comp_size[k] > g.comp_size[c]))
                c = k;
        if (c == NONE)
            break;
        done[c] = 1;
        for (u32 i = 0; i < g.count; i++) {
            if (g.comp[i] != c)
                continue;
            OutStr(out, Str8Lit("a\t"));
            OutField(out, ix->nodes[g.nodes[i]].id);
            OutStr(out, Str8Lit("\tcycle\t"));
            if (pick < 7) {
                OutF(out, "%u files: ", g.comp_size[c]);
                OutField(out, ix->nodes[g.nodes[best[c]]].name);
            } else
                OutStr(out, Str8Lit("smaller rings"));
            OutStr(out, Str8Lit("\n"));
        }
    }
    if (!rings)
        OutStr(out, Str8Lit("!\tno files use each other in a ring\n"));
    ArenaRelease(arena);
}

b32 Layer_Builtin(String8 name, Index *ix, Out *out) {
    if (Str8Match(name, Str8Lit("churn")))
        layer_churn(ix, out);
    else if (Str8Match(name, Str8Lit("age")))
        layer_age(ix, out);
    else if (Str8Match(name, Str8Lit("owner")))
        layer_owner(ix, out);
    else if (Str8Match(name, Str8Lit("coupling")))
        layer_coupling(ix, out);
    else if (Str8Match(name, Str8Lit("level")))
        layer_height(ix, out, b_true);
    else if (Str8Match(name, Str8Lit("steps")))
        layer_height(ix, out, b_false);
    else if (Str8Match(name, Str8Lit("cycle")))
        layer_cycle(ix, out);
    else
        return b_false;
    return b_true;
}
