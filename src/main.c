#include "lopan.h"
#include <stdio.h>
#include <string.h>

internal char const *usage =
    "lopan " LOPAN_VERSION ": a map of a code base\n"
    "\n"
    "  lopan --version                    the version\n"
    "  lopan [DIR]                        open the map of DIR in a window (no DIR: pick one)\n"
    "        [--grain file|interface|def|block]   detail level: files, interfaces (heads of functions), definitions, "
    "or blocks inside them\n"
    "  lopan export DIR [-o OUT.html] [-l LABELS]... [--grain G] [--layer NAME]... [--layers]\n"
    "                                     write the map as one HTML page (default: map.html)\n"
    "\n"
    "  lopan edit DIR VERB FIELD...       change the project by node id (docs/edit.md):\n"
    "                                       move ID HASH INTO [AFTER]   remove ID [HASH]\n"
    "                                       rename ID HASH NAME         new file PATH [TEXT]\n"
    "                                     prints the operations that undo it; `lopan edit DIR -` reads them back\n"
    "\n"
    "  lopan label DIR [--with COMMAND]   label files and directories whose label is missing or stale.\n"
    "                                     COMMAND reads jobs and prints `l` records (docs/labels.md);\n"
    "                                     default $LOPAN_LABELLER, else `head`: each file's opening comment\n"
    "\n"
    "  lopan tell DIR [--from WHO] [--session ID] [--at PLACE]... [--prompt | --focus] [TEXT | -]\n"
    "                                     send a message to whoever has DIR open (docs/inbox.md).\n"
    "                                     It shows in follow mode; --focus asks the map to jump to PLACE,\n"
    "                                     or to light up all of them, if there are several\n"
    "                                     (a node id, path:line or path). TEXT -: read from stdin\n"
    "\n"
    "  lopan HOST:DIR                     open a project on another machine, through ssh (docs/remote.md)\n"
    "  lopan PLACE --with PROGRAM [-- ARG...]\n"
    "                                     open what PROGRAM shows of PLACE: a source that is not lopan,\n"
    "                                     named by its program (on the PATH, or a path)\n"
    "  lopan sources [PROGRAM...]         whether these programs speak this lopan's protocol. Without a PROGRAM:\n"
    "                                     those opened with --with, and those in the settings (source.NAME)\n"
    "  lopan serve                        the other end of that: what the window asks, on stdin\n"
    "\n"
    "  lopan group DIR [--min N] [--clear] [--print]\n"
    "                                     split big flat directories and long files into groups of\n"
    "                                     related children (N: how many children count as big; default 16)\n"
    "\n"
    "single stages (FILE is a lopan file, - for stdin; several files are merged):\n"
    "  lopan scan DIR [--grain G] [--refs] [--layer NAME]... [--layers]\n"
    "                                     the index: nodes, attributes, edges (and every mention)\n"
    "  lopan layer NAME [FILE...]         run a built-in layer on an index (stdin if no FILE):\n"
    "                                     churn, age, owner, level, steps, cycle, coupling (docs/layers.md)\n"
    "  lopan layout [--fresh] FILE...     a box for every node; boxes already in the input are kept\n"
    "  lopan jobs [--kind dir|file] FILE...\n"
    "                                     what still needs a label\n"
    "  lopan html --root DIR FILE...      the map page, from index + boxes (+ labels)\n"
    "  lopan cat FILE...                  merge files into one, sorted\n"
    "  lopan stats FILE...                counts\n"
    "\n"
    "docs/ covers the file format, the frontend protocol and adding a language.\n";

/* the arguments from `from` on are another program's: the one beside this one, else on the PATH. It comes back only if there is
 * none */
internal void hand_over(char const *program, int argc, char **argv, int from) {
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 *v = PushArray(scratch.arena, String8, argc + 2);
    u32 n = 0;
    String8 near = Str8PathJoin(scratch.arena, Str8PathDir(OS_ExePath(scratch.arena)),
                                Str8Cat2(scratch.arena, Str8C(program), Str8Lit(OS_EXE)));
    v[n++] = OS_StatPath(near).kind == OS_Kind_File ? near : Str8C(program);
    for (int i = from; i < argc; i++)
        v[n++] = Str8C(argv[i]);
    OS_Exec(v, n);
    ScratchRelease(scratch);
}

/* the window is another program, so that this one needs nothing but libc */
internal void open_app(int argc, char **argv, int from) {
    hand_over("lopan-app", argc, argv, from);
    OS_Die(
        Str8Lit("cannot start lopan-app (the window). Use `lopan export DIR` to get the map as an HTML page instead."));
}

/* what reading or linking found wrong in the index: the command ends with it */
internal void stop_if_wrong(Index *ix) {
    if (Idx_Error(ix).size)
        OS_Die(Idx_Error(ix));
}

internal void stop_if_no_directory(String8 dir) {
    if (OS_StatPath(dir).kind != OS_Kind_Dir)
        OS_DieF("%.*s is not a directory", Str8Expand(dir));
}

/* The project at dir, or the command ends. It is asked as the window asks one, by the questions of docs/remote.md */
internal Project *open_project(String8 dir, String8 grain) {
    stop_if_no_directory(dir);
    String8 error;
    Project *p = Proj_OpenHere(dir, grain, 0, 0, ArenaAlloc(MB(64)), &error);
    if (!p)
        OS_DieF("%.*s: %.*s", Str8Expand(dir), Str8Expand(error));
    return p;
}

/* the index linked, or the command ends saying what is wrong with it */
internal void link(Index *ix) {
    Idx_Link(ix);
    stop_if_wrong(ix);
}

/* --layer NAME (again for more) and --layers (all of them) */
typedef struct {
    String8 want[32];
    u32 count;
    b32 all;
} LayerArgs;

/* what a layer had to say, if it is there; else why not: the command ends with it, unless it wanted all there are */
internal void layer_said(b32 there, Out *message, b32 all) {
    String8 said = OutString(message);
    if (!there && !all)
        OS_DieF("%.*s", Str8Expand(said));
    if (!there)
        OS_EPrintF("warning: %.*s\n", Str8Expand(said));
    ArenaClear(message->arena);
}

/* The project's index, to keep, with the layers asked for (or all). Those that need its files are made by whoever has them
 * (docs/remote.md, layer), the others here */
internal Index *index_with(Project *p, LayerArgs *layers) {
    Layers *l = Layers_Load(p);
    Out message = OutMake();
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 asked = layers->all ? Proj_LayersAsked(p, scratch.arena) : Str8(0, 0);
    while (asked.size)
        layer_said(Proj_LayerGet(p, 0, Str8Eat(&asked, '\n'), b_true, &message), &message, b_true);
    for (u32 i = 0; i < layers->count && !layers->all; i++)
        if (!Layers_Has(l, layers->want[i]))
            layer_said(Proj_LayerGet(p, 0, layers->want[i], b_true, &message), &message, b_false);

    Index *ix = Proj_TakeIndex(p, layers->count || layers->all);
    stop_if_wrong(ix);
    if (layers->count || layers->all)
        Layers_List(l, ix);
    for (u32 i = 0; i < (layers->all ? Layers_Count(l) : layers->count); i++) {
        String8 name = layers->all ? Layers_Name(l, i) : layers->want[i];
        if (Layers_Has(l, name))
            layer_said(Layers_Run(l, ix, name, &message), &message, layers->all);
    }
    if (layers->count || layers->all)
        link(ix);
    ArenaRelease(message.arena);
    Layers_Release(l);
    ScratchRelease(scratch);
    return ix;
}

internal void read_into(Index *ix, String8 path) {
    Arena *arena = ArenaAlloc(GB(4));
    String8 text;
    if (Str8Match(path, Str8Lit("-"))) {
        text = OS_ReadAll(arena, OS_STDIN);
    } else {
        if (OS_StatPath(path).kind != OS_Kind_File)
            OS_DieF("cannot read %.*s", Str8Expand(path));
        text = OS_FileRead(arena, path);
    }
    Idx_Parse(ix, text, path);
    stop_if_wrong(ix);
    ArenaRelease(arena);
}

internal void print(Out *o) {
    OS_WriteAll(OS_STDOUT, OutString(o));
}

/* key counted once more in a table of at most 64 keys */
typedef struct {
    String8 keys[64];
    u32 counts[64];
    u32 count;
} Tally;

internal void tally(Tally *t, String8 key) {
    u32 k = 0;
    while (k < t->count && !Str8Match(t->keys[k], key)) {
        k++;
    }
    if (k == t->count) {
        if (t->count == ArrayCount(t->keys)) {
            return;
        }
        t->keys[t->count] = key;
        t->counts[t->count++] = 0;
    }
    t->counts[k]++;
}

internal void tally_print(Tally *t) {
    for (u32 k = 0; k < t->count; k++) {
        OS_EPrintF(" %u %.*s", t->counts[k], Str8Expand(t->keys[k]));
    }
}

/* how many places of each kind, lines of each type, and labels */
internal void stats(Index *ix) {
    Tally kinds = { 0 }, types = { 0 };
    u32 labelled = 0;
    for (u32 i = 0; i < ix->node_count; i++) {
        tally(&kinds, ix->nodes[i].kind);
        if (ix->nodes[i].label.size) {
            labelled++;
        }
    }
    for (u32 i = 0; i < ix->edge_count; i++) {
        tally(&types, ix->edges[i].type);
    }
    OS_EPrintF("%u nodes:", ix->node_count);
    tally_print(&kinds);
    OS_EPrintF("\n%u edges:", ix->edge_count);
    tally_print(&types);
    OS_EPrintF("\n%u labels\n", labelled);
}

/* argument i, when it is one of those: taken (with its value), and true */
internal b32 layer_arg(int argc, char **argv, int *i, LayerArgs *l) {
    String8 a = Str8C(argv[*i]);
    if (Str8Match(a, Str8Lit("--layer")) && *i + 1 < argc && l->count < ArrayCount(l->want)) {
        l->want[l->count++] = Str8C(argv[++*i]);
        return b_true;
    }
    if (Str8Match(a, Str8Lit("--layers"))) {
        l->all = b_true;
        return b_true;
    }
    return b_false;
}

/* is argument i `name`, with a value after it */
internal b32 option(int argc, char **argv, int i, char const *name) {
    return Str8Match(Str8C(argv[i]), Str8C(name)) && i + 1 < argc;
}

/* the file or directory of a place: without the `#name` or the `:line` after it */
internal String8 place_path(String8 place) {
    usize end = Str8FindByte(place, '#');
    if (end != STR8_NOT_FOUND)
        return Str8Prefix(place, end);
    end = place.size;
    while (end > 0 && place.str[end - 1] >= '0' && place.str[end - 1] <= '9')
        end--;
    b32 line = end > 0 && end < place.size && place.str[end - 1] == ':';
    return line ? Str8Prefix(place, end - 1) : place;
}

/* A place in `dir`, as the map that is open names it: that may show the
 * project `dir` is a folder of. One that isn't there is left as it was
 * written. */
internal String8 place_on_map(Arena *arena, String8 dir, String8 place) {
    String8 open = Inbox_Root(arena, dir);
    if (!open.size || open.size >= dir.size || !place.size)
        return place;
    String8 here = place;
    while (Str8HasPrefix(here, Str8Lit("./")))
        here = Str8Skip(here, 2);
    String8 folder = Str8Skip(dir, open.size + 1);
    if (Str8Match(here, Str8Lit(".")))
        return folder;
    String8 path = Str8PathJoin(arena, dir, place_path(here));
    if (OS_StatPath(path).kind == OS_Kind_None)
        return place;
    return Str8PathJoin(arena, folder, here);
}

/* lopan tell DIR [--from WHO] [--session ID] [--at PLACE]... [--focus|--prompt] TEXT... */
internal int cmd_tell(int argc, char **argv) {
    Arena *arena = ArenaAlloc(GB(1));
    InboxMsg m = { 0 };
    String8 dir = { 0 }, text = { 0 }, places[INBOX_PLACES];
    u32 place_count = 0;
    m.kind = Str8Lit("say");
    m.from = OS_Env("LOPAN_FROM");
    for (int i = 2; i < argc; i++) {
        String8 a = Str8C(argv[i]);
        if (option(argc, argv, i, "--from")) {
            m.from = Str8C(argv[++i]);
        } else if (option(argc, argv, i, "--session")) {
            m.session = Str8C(argv[++i]);
        } else if (option(argc, argv, i, "--at")) {
            if (place_count == INBOX_PLACES)
                OS_DieF("tell: a message can name %u places at most", INBOX_PLACES);
            places[place_count++] = Str8C(argv[++i]);
        } else if (Str8Match(a, Str8Lit("--focus"))) {
            m.kind = Str8Lit("focus");
        } else if (Str8Match(a, Str8Lit("--prompt"))) {
            m.kind = Str8Lit("prompt");
        } else if (!dir.size) {
            dir = a;
        } else if (Str8Match(a, Str8Lit("-"))) {
            text = OS_ReadAll(arena, OS_STDIN);
        } else {
            text = text.size ? Str8Cat3(arena, text, Str8Lit(" "), a) : a;
        }
    }
    if (!dir.size) {
        OS_Die(Str8Lit("tell: which project? (a directory)"));
    }
    String8 root = OS_RealPath(arena, dir);
    if (!root.size) {
        OS_DieF("%.*s does not exist", Str8Expand(dir));
    }
    if (OS_StatPath(root).kind != OS_Kind_Dir) { /* (written, nobody would ever read it) */
        OS_DieF("tell: %.*s is not a directory. A map that another program draws can't be told anything this way",
                Str8Expand(dir));
    }
    while (text.size && (text.str[text.size - 1] == '\n' || text.str[text.size - 1] == ' ')) {
        text.size--;
    }
    /* focus with no --at: the text is the place */
    if (Str8Match(m.kind, Str8Lit("focus")) && !place_count) {
        places[place_count++] = text;
        text = Str8(0, 0);
    }
    for (u32 i = 0; i < place_count; i++) {
        String8 place = place_on_map(arena, root, places[i]);
        if (place.size)
            m.place = m.place.size ? Str8Cat3(arena, m.place, Str8Lit("\n"), place) : place;
    }
    if (!text.size && !m.place.size) {
        OS_Die(Str8Lit("tell: nothing to say"));
    }
    if (!m.from.size) {
        m.from = Str8Lit("someone");
    }
    m.text = text;
    if (!Inbox_Append(root, m)) {
        OS_Die(Str8Lit("tell: the inbox could not be written"));
    }
    return 0;
}

/* lopan layer NAME [FILE...]: a built-in layer on an index */
internal int cmd_layer(int argc, char **argv) {
    char const *names = "churn, age, owner, level, steps, cycle, coupling";
    if (argc < 3) {
        OS_DieF("layer: which one? (%s)", names);
    }
    /* what git remembers is read by lopan-code */
    if (!strcmp(argv[2], "churn") || !strcmp(argv[2], "age") || !strcmp(argv[2], "owner")) {
        hand_over("lopan-code", argc, argv, 1);
        OS_Die(Str8Lit("layer: lopan-code, which reads what git remembers, is not beside lopan and not on the PATH"));
    }
    Index *ix = Idx_Make();
    if (argc == 3) {
        read_into(ix, Str8Lit("-"));
    }
    for (int i = 3; i < argc; i++) {
        read_into(ix, Str8C(argv[i]));
    }
    link(ix);
    Out out = OutMake();
    if (!Layer_Builtin(Str8C(argv[2]), ix, &out)) {
        OS_DieF("no layer called %s comes with lopan (%s)", argv[2], names);
    }
    print(&out);
    return 0;
}

/* lopan export DIR [-o FILE] [-l FILE] [--grain G] [--layer NAME] [--layers] */
internal int cmd_export(int argc, char **argv) {
    String8 *more = PushArray(ArenaAlloc(MB(1)), String8, argc);
    u32 more_count = 0;
    String8 dir = { 0 }, dest = Str8Lit("map.html"), grain = { 0 };
    LayerArgs layers = { 0 };
    for (int i = 2; i < argc; i++) {
        String8 a = Str8C(argv[i]);
        if (option(argc, argv, i, "-o")) {
            dest = Str8C(argv[++i]);
        } else if (option(argc, argv, i, "-l")) {
            more[more_count++] = Str8C(argv[++i]);
        } else if (option(argc, argv, i, "--grain")) {
            grain = Str8C(argv[++i]);
        } else if (layer_arg(argc, argv, &i, &layers)) {
            continue;
        } else if (!dir.size) {
            dir = a;
        } else {
            OS_DieF("unexpected argument %.*s", Str8Expand(a));
        }
    }
    if (!dir.size) {
        OS_Die(Str8Lit("export: which directory?"));
    }

    Project *p = open_project(dir, grain);
    Index *ix = index_with(p, &layers);
    for (u32 i = 0; i < more_count; i++)
        read_into(ix, more[i]);
    if (more_count)
        link(ix);
    Proj_LoadSaved(p, ix, b_true); /* the layout, labels and groups the window has for it */

    /* the page draws lines cut or whole, not wrapped: wrapped is laid out cut */
    LongLines lines = Lines_Parse(Settings_Get("lines"));
    Lay_Run(ix, 0, lines == Lines_Wrap ? Lines_Cut : lines);

    Out out = OutMake();
    if (!Html_Write(ix, Proj_Root(p), p, &out) || !OS_FileWrite(dest, OutString(&out))) {
        OS_DieF("cannot write %.*s", Str8Expand(dest));
    }
    stats(ix);
    OS_EPrintF("wrote %.*s\n", Str8Expand(dest));
    return 0;
}

/* lopan scan DIR [--grain G] [--refs] [--layer NAME] [--layers]: the index, on stdout */
internal int cmd_scan(int argc, char **argv) {
    String8 dir = { 0 }, grain = { 0 };
    u32 what = Idx_Nodes | Idx_Attrs | Idx_Edges;
    LayerArgs layers = { 0 };
    for (int i = 2; i < argc; i++) {
        String8 a = Str8C(argv[i]);
        if (option(argc, argv, i, "--grain")) {
            grain = Str8C(argv[++i]);
        } else if (Str8Match(a, Str8Lit("--refs"))) {
            what |= Idx_Refs;
        } else if (layer_arg(argc, argv, &i, &layers)) {
            continue;
        } else if (!dir.size) {
            dir = a;
        } else {
            OS_DieF("unexpected argument %.*s", Str8Expand(a));
        }
    }
    if (!dir.size) {
        OS_Die(Str8Lit("scan: which directory?"));
    }

    Out out = OutMake();
    out.to = OS_STDOUT; /* streamed: not the whole index in memory at once */
    if (layers.count || layers.all) {
        Project *p = open_project(dir, grain);
        Index *ix = index_with(p, &layers);
        Idx_Write(ix, &out, what);
    } else {
        stop_if_no_directory(dir);
        String8 error;
        if (!Proj_Print(dir, grain, what, &out, ArenaAlloc(MB(64)), &error))
            OS_DieF("%.*s: %.*s", Str8Expand(dir), Str8Expand(error));
    }
    OutFlush(&out);
    return 0;
}

/* lopan edit DIR VERB FIELD...   one operation, its fields as arguments
 * lopan edit DIR -               operations on stdin, one per line
 * Prints what undoes them all. */
internal int cmd_edit(int argc, char **argv) {
    if (argc < 4) {
        OS_Die(Str8Lit("edit: lopan edit DIR move|remove|rename|write|insert|new FIELD...   "
                       "(or `-` for operations on stdin)"));
    }
    Project *p = open_project(Str8C(argv[2]), Str8(0, 0));

    Out ops = OutMake();
    if (Str8Match(Str8C(argv[3]), Str8Lit("-"))) {
        OutStr(&ops, OS_ReadAll(ArenaAlloc(GB(4)), OS_STDIN));
    } else {
        for (int i = 3; i < argc; i++) {
            if (i > 3) {
                OutStr(&ops, Str8Lit("\t"));
            }
            OutField(&ops, Str8C(argv[i]));
        }
        OutStr(&ops, Str8Lit("\n"));
    }

    Out undo = OutMake(), msg = OutMake(), all_undo = OutMake();
    String8 rest = OutString(&ops);
    while (rest.size) {
        String8 line = Str8Eat(&rest, '\n');
        if (!line.size) {
            continue;
        }
        ArenaClear(undo.arena);
        OS_EndWaits(b_true); /* (Ctrl+C: this one is finished, and its undo printed) */
        if (!Edit_Apply(p, line, &undo, &msg, 0)) {
            /* say what to run to take back what was done before the failure, and what stays done of this one */
            print(&undo);
            print(&all_undo);
            OS_DieF("%.*s", Str8Expand(OutString(&msg)));
        }
        if (OutString(&msg).size) {
            OS_EPrintF("%.*s\n", Str8Expand(OutString(&msg)));
            ArenaClear(msg.arena);
        }
        /* undo runs backwards: the last operation's first */
        Out joined = OutMake();
        OutStr(&joined, OutString(&undo));
        OutStr(&joined, OutString(&all_undo));
        ArenaRelease(all_undo.arena);
        all_undo = joined;
        if (OS_EndAsked())
            print(&all_undo);
        OS_EndWaits(b_false);
        Proj_Refresh(p);
    }
    print(&all_undo);
    return 0;
}

/* lopan group DIR [--min N] [--grain G] [--clear] [--print] */
internal int cmd_group(int argc, char **argv) {
    String8 dir = { 0 }, grain = { 0 };
    u32 min = 16;
    b32 clear = b_false, show = b_false;
    for (int i = 2; i < argc; i++) {
        String8 a = Str8C(argv[i]);
        if (option(argc, argv, i, "--min")) {
            min = (u32)Str8ToU64(Str8C(argv[++i]), 10);
        } else if (option(argc, argv, i, "--grain")) {
            grain = Str8C(argv[++i]);
        } else if (Str8Match(a, Str8Lit("--clear"))) {
            clear = b_true;
        } else if (Str8Match(a, Str8Lit("--print"))) {
            show = b_true;
        } else if (!dir.size) {
            dir = a;
        } else {
            OS_DieF("unexpected argument %.*s", Str8Expand(a));
        }
    }
    if (!dir.size) {
        OS_Die(Str8Lit("group: which directory?"));
    }

    Project *p = open_project(dir, grain);
    if (clear) {
        Proj_SaveGroups(p, Str8(0, 0));
        OS_EPrintF("groups cleared\n");
        return 0;
    }
    Index *ix = Proj_TakeIndex(p, b_false);
    stop_if_wrong(ix);
    Out out = OutMake();
    OutStr(&out, Str8Lit("lopan\t1\n"));
    u32 made = Group_Auto(ix, min, &out);
    if (show) {
        print(&out);
        return 0;
    }
    Proj_SaveGroups(p, made ? OutString(&out) : Str8(0, 0));
    ArenaTemp scratch = ScratchGet(0, 0);
    OS_EPrintF("%u groups, kept in %.*s\n", made, Str8Expand(Proj_DataPath(p, scratch.arena, "groups")));
    ScratchRelease(scratch);
    return 0;
}

/* lopan label DIR [--with COMMAND] [--grain G] */
internal int cmd_label(int argc, char **argv) {
    String8 dir = { 0 }, with = OS_Env("LOPAN_LABELLER"), grain = { 0 };
    for (int i = 2; i < argc; i++) {
        String8 a = Str8C(argv[i]);
        if (option(argc, argv, i, "--with")) {
            with = Str8C(argv[++i]);
        } else if (option(argc, argv, i, "--grain")) {
            grain = Str8C(argv[++i]);
        } else if (!dir.size) {
            dir = a;
        } else {
            OS_DieF("unexpected argument %.*s", Str8Expand(a));
        }
    }
    if (!dir.size) {
        OS_Die(Str8Lit("label: which directory?"));
    }
    if (!with.size) {
        with = Str8Lit("head");
    }

    Project *p = open_project(dir, grain);
    Index *ix = Proj_TakeIndex(p, b_false);
    stop_if_wrong(ix);
    Proj_LoadSaved(p, ix, b_true);
    u32 added = Label_Run(ix, with, Proj_Root(p), b_false);
    Proj_Save(p, ix, Idx_Labels);
    ArenaTemp scratch = ScratchGet(0, 0);
    OS_EPrintF("%u new, kept in %.*s\n", added, Str8Expand(Proj_DataPath(p, scratch.arena, "labels")));
    ScratchRelease(scratch);
    return 0;
}

/* the commands that read lopan files: layout, jobs, html, cat, stats */
internal int cmd_files(String8 cmd, int argc, char **argv) {
    Index *ix = Idx_Make();
    String8 root = { 0 }, kind = { 0 };
    u32 inputs = 0;
    b32 fresh = b_false;
    for (int i = 2; i < argc; i++) {
        String8 a = Str8C(argv[i]);
        if (option(argc, argv, i, "--root")) {
            root = Str8C(argv[++i]);
        } else if (option(argc, argv, i, "--kind")) {
            kind = Str8C(argv[++i]);
        } else if (Str8Match(a, Str8Lit("--fresh"))) {
            fresh = b_true;
        } else {
            read_into(ix, a);
            inputs++;
        }
    }
    if (!inputs) {
        OS_DieF("%.*s: which files?", Str8Expand(cmd));
    }
    link(ix);

    Out out = OutMake();
    if (Str8Match(cmd, Str8Lit("layout"))) {
        if (fresh) {
            for (u32 i = 0; i < ix->node_count; i++) {
                ix->nodes[i].has_box = b_false;
            }
        }
        Lay_Run(ix, 0, Lines_Parse(Settings_Get("lines")));
        Idx_Write(ix, &out, Idx_Boxes);
    } else if (Str8Match(cmd, Str8Lit("jobs"))) {
        Label_Jobs(ix, kind, &out);
    } else if (Str8Match(cmd, Str8Lit("html"))) {
        if (!root.size) {
            OS_Die(Str8Lit("html: --root DIR (where the files are) is needed"));
        }
        String8 real = OS_RealPath(ix->arena, root);
        if (!real.size) {
            OS_DieF("%.*s does not exist", Str8Expand(root));
        }
        for (u32 i = 0; i < ix->node_count; i++) {
            if (!ix->nodes[i].has_box) {
                OS_DieF("node %.*s has no box; run `lopan layout` and pass its output too",
                        Str8Expand(ix->nodes[i].id));
            }
        }
        Html_Write(ix, real, 0, &out);
    } else if (Str8Match(cmd, Str8Lit("cat"))) {
        Idx_Write(ix, &out, Idx_All);
    } else if (Str8Match(cmd, Str8Lit("stats"))) {
        stats(ix);
    } else {
        OS_WriteAll(OS_STDERR, Str8C(usage));
        return 2;
    }
    print(&out);
    return 0;
}

/* the letter at `i`, in bytes; 0 if a terminal is not to have it: a control
 * character (those of two bytes, C1, are obeyed by some), one that turns
 * the way the line is written, or bytes that are no letter */
internal usize plain_letter(String8 s, usize i) {
    u8 c = s.str[i];
    if (c < 0x80)
        return c >= 0x20 && c != 0x7f;
    usize n = c >= 0xc2 && c < 0xe0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : c >= 0xf0 && c < 0xf5 ? 4 : 0;
    if (!n || i + n > s.size)
        return 0;
    u32 code = c & (0x7f >> n);
    for (usize k = 1; k < n; k++) {
        if ((s.str[i + k] & 0xc0) != 0x80)
            return 0;
        code = code << 6 | (s.str[i + k] & 0x3f);
    }
    b32 turns =
        code == 0x200e || code == 0x200f || (code >= 0x202a && code <= 0x202e) || (code >= 0x2066 && code <= 0x2069);
    return code < 0xa0 || turns ? 0 : n;
}

/* a text from a program, as a terminal can be given it: one line, eighty bytes at the most, spaces for what is no letter */
internal String8 plain_line(Arena *arena, String8 s) {
    String8 out = Str8(PushArrayNoZero(arena, u8, 80), 0);
    for (usize i = 0; i < s.size;) {
        usize n = plain_letter(s, i);
        if (out.size + Max(n, (usize)1) > 80)
            break;
        if (n)
            MemCopy(out.str + out.size, s.str + i, n);
        else
            out.str[out.size] = ' ';
        out.size += Max(n, (usize)1);
        i += Max(n, (usize)1);
    }
    return out;
}

/* lopan sources [PROGRAM...]: a line each: who it says it is, its protocol,
 * whether it fits, and the program. Exits 1 if one doesn't */
internal int cmd_sources(int argc, char **argv) {
    enum {
        SOURCE_WAITS_MS = 5000
    };
    Arena *arena = ArenaAlloc(MB(256));
    u32 count = (u32)(argc - 2);
    String8 *with;
    if (count) {
        with = PushArray(arena, String8, count);
        for (u32 i = 0; i < count; i++)
            with[i] = Str8C(argv[i + 2]);
    } else {
        with = Proj_SourcesKnown(arena, &count);
    }
    if (!count) {
        printf("no sources yet: `lopan PLACE --with PROGRAM` opens one, `lopan sources PROGRAM` asks any\n");
        return 0;
    }
    int status = 0;
    for (u32 i = 0; i < count; i++) {
        SourceFit fit = Proj_SourceFit(with[i], SOURCE_WAITS_MS, arena);
        char const *said[] = {
            [Fit_Yes] = "ok",
            [Fit_Older] = "too old: update it",
            [Fit_Newer] = "newer than this lopan: update lopan",
            [Fit_NotRun] = "could not be run: is it installed?",
            [Fit_NoSource] = "not a source for lopan",
            [Fit_Silent] = "no answer in 5 seconds",
        };
        String8 who = plain_line(arena, fit.who.size ? fit.who : Str8PathBase(with[i]));
        char protocol[32] = "protocol ?";
        if (fit.protocol)
            snprintf(protocol, sizeof(protocol), "protocol %u", fit.protocol);
        printf("%-28.*s  %-10s  %-35s  %.*s\n", Str8Expand(who), protocol, said[fit.state],
               Str8Expand(plain_line(arena, fit.program)));
        fflush(stdout); /* the next may take its time */
        if (fit.state != Fit_Yes)
            status = 1;
    }
    return status;
}

/* no lopan-code here: a window elsewhere hears that in words, as the answer to what it wants to open */
internal void serve_nothing(void) {
    Wire *in = PushStruct(ArenaAlloc(MB(1)), Wire);
    in->fd = OS_STDIN;
    Arena *arena = ArenaAlloc(GB(1));
    String8 word, body;
    while (Wire_Read(in, arena, &word, &body) && !Str8Match(word, Str8Lit("quit"))) {
        b32 hello = Str8Match(word, Str8Lit("hello"));
        Wire_Write(OS_STDOUT, hello ? Str8Lit("ok") : Str8Lit("no"),
                   hello ? Str8Lit(LOPAN_QUOTE(REMOTE_PROTOCOL) "\tlopan " LOPAN_VERSION)
                         : Str8Lit("lopan-code, which reads a folder of code, is not installed there"));
        ArenaClear(arena);
    }
}

internal b32 is(String8 cmd, char const *a, char const *b, char const *c) {
    return Str8Match(cmd, Str8C(a)) || (b && Str8Match(cmd, Str8C(b))) || (c && Str8Match(cmd, Str8C(c)));
}

int main(int argc, char **argv) {
    Settings_Load(); /* where the cache and the state are, if the user said */
    if (argc < 2) {
        open_app(argc, argv, 1);
    }
    String8 cmd = Str8C(argv[1]);

    if (is(cmd, "--version", "-V", "version")) {
        OS_WriteAll(OS_STDOUT, Str8Lit("lopan " LOPAN_VERSION_LINE));
        return 0;
    }
    if (is(cmd, "-h", "--help", "help")) {
        OS_WriteAll(OS_STDOUT, Str8C(usage));
        return 0;
    }

    /* the window: `lopan open ...`, `lopan DIR`, `lopan --option ...` */
    if (is(cmd, "open", 0, 0)) {
        open_app(argc, argv, 2);
    }
    b32 an_option = cmd.size > 2 && cmd.str[0] == '-' && cmd.str[1] == '-';
    if (OS_StatPath(cmd).kind == OS_Kind_Dir || an_option || Proj_PlaceIsRemote(cmd, 0, 0, 0)) {
        open_app(argc, argv, 1);
    }
    /* the other end of a remote project: questions on stdin (docs/remote.md). A lopan elsewhere starts this one, and lopan-code
     * answers */
    if (is(cmd, "serve", 0, 0)) {
        hand_over("lopan-code", argc, argv, 1);
        serve_nothing();
        return 0;
    }

    if (is(cmd, "sources", 0, 0)) {
        return cmd_sources(argc, argv);
    }

    if (is(cmd, "tell", 0, 0)) {
        return cmd_tell(argc, argv);
    }
    if (is(cmd, "layer", 0, 0)) {
        return cmd_layer(argc, argv);
    }
    if (is(cmd, "export", "map", 0)) {
        return cmd_export(argc, argv);
    }
    if (is(cmd, "scan", 0, 0)) {
        return cmd_scan(argc, argv);
    }
    if (is(cmd, "edit", 0, 0)) {
        return cmd_edit(argc, argv);
    }
    if (is(cmd, "group", 0, 0)) {
        return cmd_group(argc, argv);
    }
    if (is(cmd, "label", 0, 0)) {
        return cmd_label(argc, argv);
    }
    /* lopan PLACE --with PROGRAM: what a source shows need not be a directory
     * (a program, a process). After the commands: `label` has a --with of its own */
    for (int i = 2; i < argc; i++)
        if (Str8Match(Str8C(argv[i]), Str8Lit("--with")))
            open_app(argc, argv, 1);
    if (is(cmd, "layout", "jobs", 0) || is(cmd, "html", "cat", 0) || is(cmd, "stats", 0, 0))
        return cmd_files(cmd, argc, argv);
    /* none of the above: said so, with what it might have been */
    OS_Kind kind = OS_StatPath(cmd).kind;
    if (kind == OS_Kind_File)
        OS_DieF("%.*s is a file, not a directory. To see what another program shows of it: lopan %.*s --with PROGRAM",
                Str8Expand(cmd), Str8Expand(cmd));
    OS_DieF("%.*s is not a directory here, nor a command of lopan's (lopan --help lists them)", Str8Expand(cmd));
    return 2;
}
