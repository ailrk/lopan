#include "lopan/lopan.h"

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
    "  lopan tell DIR [--from WHO] [--at PLACE] [--prompt | --focus] [TEXT | -]\n"
    "                                     send a message to whoever has DIR open (docs/inbox.md).\n"
    "                                     It shows in follow mode; --focus asks the map to jump to PLACE\n"
    "                                     (a node id, path:line or path). TEXT -: read from stdin\n"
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

/* the window is another program, so that this one needs nothing but libc */
internal void open_app(int argc, char **argv, int from) {
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 *v = PushArray(scratch.arena, String8, argc + 2);
    u32 n = 0;
    String8 near = Str8PathJoin(scratch.arena, Str8PathDir(OS_ExePath(scratch.arena)), Str8Lit("lopan-app" OS_EXE));
    v[n++] = OS_StatPath(near).kind == OS_Kind_File ? near : Str8Lit("lopan-app");
    for (int i = from; i < argc; i++)
        v[n++] = Str8C(argv[i]);
    OS_Exec(v, n);
    OS_Die(
        Str8Lit("cannot start lopan-app (the window). Use `lopan export DIR` to get the map as an HTML page instead."));
}

/* the layers asked for (or all), added to an index of the project */
internal void add_layers(Project *p, Index *ix, String8 *want, u32 want_count, b32 all) {
    if (!want_count && !all)
        return;
    Layers *l = Layers_Load(p);
    Layers_List(l, ix);
    Out msg = OutMake();
    for (u32 i = 0; i < (all ? Layers_Count(l) : want_count); i++) {
        msg.arena->pos = 0;
        if (!Layers_Run(l, p, ix, all ? Layers_Name(l, i) : want[i], &msg)) {
            if (all)
                OS_EPrintF("warning: %.*s\n", Str8Expand(OutString(&msg)));
            else
                OS_DieF("%.*s", Str8Expand(OutString(&msg)));
        }
    }
    Idx_Link(ix);
    Layers_Release(l);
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
    ArenaRelease(arena);
}

internal void print(Out *o) {
    OS_WriteAll(OS_STDOUT, OutString(o));
}

internal void stats(Index *ix) {
    String8 kinds[64];
    u32 kind_n[64];
    u32 kind_count = 0;
    for (u32 i = 0; i < ix->node_count; i++) {
        u32 k = 0;
        while (k < kind_count && !Str8Match(kinds[k], ix->nodes[i].kind))
            k++;
        if (k == kind_count) {
            if (kind_count == 64)
                continue;
            kinds[kind_count] = ix->nodes[i].kind;
            kind_n[kind_count++] = 0;
        }
        kind_n[k]++;
    }
    OS_EPrintF("%u nodes:", ix->node_count);
    for (u32 k = 0; k < kind_count; k++)
        OS_EPrintF(" %u %.*s", kind_n[k], Str8Expand(kinds[k]));
    String8 types[64];
    u32 type_n[64];
    u32 type_count = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        u32 k = 0;
        while (k < type_count && !Str8Match(types[k], ix->edges[i].type))
            k++;
        if (k == type_count) {
            if (type_count == 64)
                continue;
            types[type_count] = ix->edges[i].type;
            type_n[type_count++] = 0;
        }
        type_n[k]++;
    }
    OS_EPrintF("\n%u edges:", ix->edge_count);
    for (u32 k = 0; k < type_count; k++)
        OS_EPrintF(" %u %.*s", type_n[k], Str8Expand(types[k]));
    u32 labelled = 0;
    for (u32 i = 0; i < ix->node_count; i++)
        if (ix->nodes[i].label.size)
            labelled++;
    OS_EPrintF("\n%u labels\n", labelled);
}

int main(int argc, char **argv) {
    Settings_Load(); /* where the cache and the state are, if the user said */
    if (argc < 2)
        open_app(argc, argv, 1);
    String8 cmd = Str8C(argv[1]);
    if (Str8Match(cmd, Str8Lit("--version")) || Str8Match(cmd, Str8Lit("-V")) || Str8Match(cmd, Str8Lit("version"))) {
        OS_WriteAll(OS_STDOUT, Str8Lit("lopan " LOPAN_VERSION "\n"));
        return 0;
    }
    if (Str8Match(cmd, Str8Lit("-h")) || Str8Match(cmd, Str8Lit("--help")) || Str8Match(cmd, Str8Lit("help"))) {
        OS_WriteAll(OS_STDOUT, Str8C(usage));
        return 0;
    }
    if (Str8Match(cmd, Str8Lit("open")))
        open_app(argc, argv, 2);
    if (OS_StatPath(cmd).kind == OS_Kind_Dir || (cmd.size > 2 && cmd.str[0] == '-' && cmd.str[1] == '-'))
        open_app(argc, argv, 1);
    Index *ix = Idx_Make();
    Out out = OutMake();

    if (Str8Match(cmd, Str8Lit("tell"))) {
        InboxMsg m = { 0 };
        String8 dir = { 0 }, text = { 0 };
        m.kind = Str8Lit("say");
        m.from = OS_Env("LOPAN_FROM");
        for (int i = 2; i < argc; i++) {
            String8 a = Str8C(argv[i]);
            if (Str8Match(a, Str8Lit("--from")) && i + 1 < argc)
                m.from = Str8C(argv[++i]);
            else if (Str8Match(a, Str8Lit("--at")) && i + 1 < argc)
                m.place = Str8C(argv[++i]);
            else if (Str8Match(a, Str8Lit("--focus")))
                m.kind = Str8Lit("focus");
            else if (Str8Match(a, Str8Lit("--prompt")))
                m.kind = Str8Lit("prompt");
            else if (!dir.size)
                dir = a;
            else if (Str8Match(a, Str8Lit("-")))
                text = OS_ReadAll(ix->arena, OS_STDIN);
            else
                text = text.size ? Str8Cat3(ix->arena, text, Str8Lit(" "), a) : a;
        }
        if (!dir.size)
            OS_Die(Str8Lit("tell: which project? (a directory)"));
        String8 root = OS_RealPath(ix->arena, dir);
        if (!root.size)
            OS_DieF("%.*s does not exist", Str8Expand(dir));
        while (text.size && (text.str[text.size - 1] == '\n' || text.str[text.size - 1] == ' '))
            text.size--;
        if (Str8Match(m.kind, Str8Lit("focus")) && !m.place.size) {
            m.place = text;
            text = Str8(0, 0);
        }
        if (!text.size && !m.place.size)
            OS_Die(Str8Lit("tell: nothing to say"));
        if (!m.from.size)
            m.from = Str8Lit("someone");
        m.text = text;
        if (!Inbox_Append(root, m))
            OS_Die(Str8Lit("tell: the inbox could not be written"));
        return 0;
    }
    if (Str8Match(cmd, Str8Lit("layer"))) {
        if (argc < 3)
            OS_Die(Str8Lit("layer: which one? (churn, age, owner, level, steps, cycle, coupling)"));
        if (argc == 3)
            read_into(ix, Str8Lit("-"));
        for (int i = 3; i < argc; i++)
            read_into(ix, Str8C(argv[i]));
        Idx_Link(ix);
        if (!Layer_Builtin(Str8C(argv[2]), ix, &out))
            OS_DieF("no layer called %s comes with lopan (churn, age, owner, level, steps, cycle, coupling)", argv[2]);
        print(&out);
        return 0;
    }
    if (Str8Match(cmd, Str8Lit("export")) || Str8Match(cmd, Str8Lit("map"))) {
        String8 dir = { 0 }, dest = Str8Lit("map.html"), grain = { 0 };
        String8 want[32];
        u32 want_count = 0;
        b32 all_layers = b_false;
        for (int i = 2; i < argc; i++) {
            String8 a = Str8C(argv[i]);
            if (Str8Match(a, Str8Lit("-o")) && i + 1 < argc)
                dest = Str8C(argv[++i]);
            else if (Str8Match(a, Str8Lit("-l")) && i + 1 < argc)
                read_into(ix, Str8C(argv[++i]));
            else if (Str8Match(a, Str8Lit("--grain")) && i + 1 < argc)
                grain = Str8C(argv[++i]);
            else if (Str8Match(a, Str8Lit("--layer")) && i + 1 < argc && want_count < 32)
                want[want_count++] = Str8C(argv[++i]);
            else if (Str8Match(a, Str8Lit("--layers")))
                all_layers = b_true;
            else if (!dir.size)
                dir = a;
            else
                OS_DieF("unexpected argument %.*s", Str8Expand(a));
        }
        if (!dir.size)
            OS_Die(Str8Lit("export: which directory?"));
        Project *p = Proj_Open(dir, grain, 0);
        Proj_Index(p, ix);
        add_layers(p, ix, want, want_count, all_layers);
        Proj_LoadSaved(p, ix, b_true); /* the layout, labels and groups the window has for it */
        /* the page draws lines cut or whole, not wrapped: wrapped is laid out cut */
        LongLines lines = Lines_Parse(Settings_Get("lines"));
        Lay_Run(ix, 0, lines == Lines_Wrap ? Lines_Cut : lines);
        Html_Write(ix, Proj_Root(p), p, &out);
        if (!OS_FileWrite(dest, OutString(&out)))
            OS_DieF("cannot write %.*s", Str8Expand(dest));
        stats(ix);
        OS_EPrintF("wrote %.*s\n", Str8Expand(dest));
        return 0;
    }
    if (Str8Match(cmd, Str8Lit("scan"))) {
        String8 dir = { 0 }, grain = { 0 };
        u32 what = Idx_Nodes | Idx_Attrs | Idx_Edges;
        String8 want[32];
        u32 want_count = 0;
        b32 all_layers = b_false;
        for (int i = 2; i < argc; i++) {
            String8 a = Str8C(argv[i]);
            if (Str8Match(a, Str8Lit("--grain")) && i + 1 < argc)
                grain = Str8C(argv[++i]);
            else if (Str8Match(a, Str8Lit("--refs")))
                what |= Idx_Refs;
            else if (Str8Match(a, Str8Lit("--layer")) && i + 1 < argc && want_count < 32)
                want[want_count++] = Str8C(argv[++i]);
            else if (Str8Match(a, Str8Lit("--layers")))
                all_layers = b_true;
            else if (!dir.size)
                dir = a;
            else
                OS_DieF("unexpected argument %.*s", Str8Expand(a));
        }
        if (!dir.size)
            OS_Die(Str8Lit("scan: which directory?"));
        if (want_count || all_layers) {
            Project *p = Proj_Open(dir, grain, 0);
            Proj_Index(p, ix);
            add_layers(p, ix, want, want_count, all_layers);
        } else
            Scan_Run(ix, dir, grain);
        out.to = OS_STDOUT; /* streamed: not the whole index in memory at once */
        Idx_Write(ix, &out, what);
        OutFlush(&out);
        return 0;
    }

    if (Str8Match(cmd, Str8Lit("edit"))) {
        /* lopan edit DIR VERB FIELD...   one operation, its fields as arguments
         * lopan edit DIR -               operations on stdin, one per line */
        if (argc < 4)
            OS_Die(Str8Lit("edit: lopan edit DIR move|remove|rename|write|insert|new FIELD...   (or `-` for operations "
                           "on stdin)"));
        Project *p = Proj_Open(Str8C(argv[2]), Str8(0, 0), 0);
        Out ops = OutMake(), undo = OutMake(), msg = OutMake(), all_undo = OutMake();
        if (Str8Match(Str8C(argv[3]), Str8Lit("-"))) {
            OutStr(&ops, OS_ReadAll(ArenaAlloc(GB(4)), OS_STDIN));
        } else {
            for (int i = 3; i < argc; i++) {
                if (i > 3)
                    OutStr(&ops, Str8Lit("\t"));
                OutField(&ops, Str8C(argv[i]));
            }
            OutStr(&ops, Str8Lit("\n"));
        }
        String8 rest = OutString(&ops);
        while (rest.size) {
            String8 line = Str8Eat(&rest, '\n');
            if (!line.size)
                continue;
            Index *now_ix = Idx_Make();
            Proj_Index(p, now_ix);
            undo.arena->pos = 0;
            if (!Edit_Apply(p, now_ix, line, &undo, &msg, 0)) {
                /* say what to run to take back what was done before the failure */
                print(&all_undo);
                OS_DieF("%.*s", Str8Expand(OutString(&msg)));
            }
            if (OutString(&msg).size) {
                OS_EPrintF("%.*s\n", Str8Expand(OutString(&msg)));
                msg.arena->pos = 0;
            }
            /* undo runs backwards: the last operation's first */
            Out joined = OutMake();
            OutStr(&joined, OutString(&undo));
            OutStr(&joined, OutString(&all_undo));
            ArenaRelease(all_undo.arena);
            all_undo = joined;
            Idx_Release(now_ix);
            Proj_Refresh(p);
        }
        print(&all_undo);
        return 0;
    }

    if (Str8Match(cmd, Str8Lit("group"))) {
        String8 dir = { 0 }, grain = { 0 };
        u32 min = 16;
        b32 clear = b_false, show = b_false;
        for (int i = 2; i < argc; i++) {
            String8 a = Str8C(argv[i]);
            if (Str8Match(a, Str8Lit("--min")) && i + 1 < argc)
                min = (u32)Str8ToU64(Str8C(argv[++i]), 10);
            else if (Str8Match(a, Str8Lit("--grain")) && i + 1 < argc)
                grain = Str8C(argv[++i]);
            else if (Str8Match(a, Str8Lit("--clear")))
                clear = b_true;
            else if (Str8Match(a, Str8Lit("--print")))
                show = b_true;
            else if (!dir.size)
                dir = a;
            else
                OS_DieF("unexpected argument %.*s", Str8Expand(a));
        }
        if (!dir.size)
            OS_Die(Str8Lit("group: which directory?"));
        Project *p = Proj_Open(dir, grain, 0);
        if (clear) {
            Proj_SaveGroups(p, Str8(0, 0));
            OS_EPrintF("groups cleared\n");
            return 0;
        }
        Proj_Index(p, ix);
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
    if (Str8Match(cmd, Str8Lit("label"))) {
        String8 dir = { 0 }, with = OS_Env("LOPAN_LABELLER"), grain = { 0 };
        for (int i = 2; i < argc; i++) {
            String8 a = Str8C(argv[i]);
            if (Str8Match(a, Str8Lit("--with")) && i + 1 < argc)
                with = Str8C(argv[++i]);
            else if (Str8Match(a, Str8Lit("--grain")) && i + 1 < argc)
                grain = Str8C(argv[++i]);
            else if (!dir.size)
                dir = a;
            else
                OS_DieF("unexpected argument %.*s", Str8Expand(a));
        }
        if (!dir.size)
            OS_Die(Str8Lit("label: which directory?"));
        if (!with.size)
            with = Str8Lit("head");
        Project *p = Proj_Open(dir, grain, 0);
        Proj_Index(p, ix);
        Proj_LoadSaved(p, ix, b_true);
        u32 added = Label_Run(ix, with, Proj_Root(p), b_false);
        Proj_Save(p, ix, Idx_Labels);
        ArenaTemp scratch = ScratchGet(0, 0);
        OS_EPrintF("%u new, kept in %.*s\n", added, Str8Expand(Proj_DataPath(p, scratch.arena, "labels")));
        ScratchRelease(scratch);
        return 0;
    }

    /* the rest read lopan files */
    String8 root = { 0 }, kind = { 0 };
    u32 inputs = 0;
    b32 fresh = b_false;
    for (int i = 2; i < argc; i++) {
        String8 a = Str8C(argv[i]);
        if (Str8Match(a, Str8Lit("--root")) && i + 1 < argc)
            root = Str8C(argv[++i]);
        else if (Str8Match(a, Str8Lit("--kind")) && i + 1 < argc)
            kind = Str8C(argv[++i]);
        else if (Str8Match(a, Str8Lit("--fresh")))
            fresh = b_true;
        else {
            read_into(ix, a);
            inputs++;
        }
    }
    if (!inputs)
        OS_DieF("%.*s: which files?", Str8Expand(cmd));
    Idx_Link(ix);

    if (Str8Match(cmd, Str8Lit("layout"))) {
        if (fresh)
            for (u32 i = 0; i < ix->node_count; i++)
                ix->nodes[i].has_box = b_false;
        Lay_Run(ix, 0, Lines_Parse(Settings_Get("lines")));
        Idx_Write(ix, &out, Idx_Boxes);
    } else if (Str8Match(cmd, Str8Lit("jobs"))) {
        Label_Jobs(ix, kind, &out);
    } else if (Str8Match(cmd, Str8Lit("html"))) {
        if (!root.size)
            OS_Die(Str8Lit("html: --root DIR (where the files are) is needed"));
        String8 real = OS_RealPath(ix->arena, root);
        if (!real.size)
            OS_DieF("%.*s does not exist", Str8Expand(root));
        for (u32 i = 0; i < ix->node_count; i++)
            if (!ix->nodes[i].has_box)
                OS_DieF("node %.*s has no box; run `lopan layout` and pass its output too",
                        Str8Expand(ix->nodes[i].id));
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
