#include "code.h"
#include <stdio.h>
#include <string.h>

/* lopan-code: reads a folder of code. The window, the commands and the agent's program of lopan start it and ask it; by hand
 * it is good for looking at what it makes of a project. */

internal char const usage[] =
    "lopan-code, which reads a folder of code for lopan (https://github.com/ailrk/lopan)\n"
    "\n"
    "  lopan-code serve [--loud] [--no-colours]\n"
    "                                     answers questions on stdin (docs/remote.md)\n"
    "  lopan-code scan DIR [--grain G]    the index: nodes, attributes, edges, every mention\n"
    "  lopan-code layer NAME [FILE...]    churn, age or owner, of an index (stdin if no FILE)\n"
    "  lopan-code --version\n";

internal void index_read(Index *ix, String8 path) {
    Arena *arena = ArenaAlloc(GB(4));
    b32 in = Str8Match(path, Str8Lit("-"));
    if (!in && OS_StatPath(path).kind != OS_Kind_File)
        OS_DieF("cannot read %.*s", Str8Expand(path));
    Idx_Parse(ix, in ? OS_ReadAll(arena, OS_STDIN) : OS_FileRead(arena, path), path);
    ArenaRelease(arena);
}

internal int cmd_layer(int argc, char **argv) {
    if (argc < 3)
        OS_DieF("layer: which one? (churn, age, owner)");
    Index *ix = Idx_Make();
    if (argc == 3)
        index_read(ix, Str8Lit("-"));
    for (int i = 3; i < argc; i++)
        index_read(ix, Str8C(argv[i]));
    Idx_Link(ix);
    if (Idx_Error(ix).size)
        OS_Die(Idx_Error(ix));
    Out out = OutMake();
    if (!Code_Layer(Str8C(argv[2]), ix, &out))
        OS_DieF("no layer called %s is made here (churn, age, owner)", argv[2]);
    OS_WriteAll(OS_STDOUT, OutString(&out));
    return 0;
}

internal int cmd_scan(int argc, char **argv) {
    String8 dir = Str8(0, 0), grain = Str8(0, 0);
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--grain") && i + 1 < argc)
            grain = Str8C(argv[++i]);
        else if (argv[i][0] == '-')
            OS_DieF("scan: %s is not known", argv[i]);
        else
            dir = Str8C(argv[i]);
    }
    Project *p = dir.size ? Code_Open(dir, grain, 0) : 0;
    if (!p)
        OS_DieF("scan: %.*s is not a directory", Str8Expand(dir));
    Index *ix = Idx_Make();
    Code_Index(p, ix);
    Out out = { .arena = ArenaAlloc(GB(1)), .to = OS_STDOUT };
    Idx_Write(ix, &out, Idx_Nodes | Idx_Attrs | Idx_Edges | Idx_Refs);
    OutFlush(&out);
    Code_Close(p);
    return 0;
}

int main(int argc, char **argv) {
    Settings_Load(); /* where the cache is, if the user said */
    char const *cmd = argc > 1 ? argv[1] : "--help";
    if (!strcmp(cmd, "serve")) {
        u32 flags = Proj_Quiet;
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--loud"))
                flags &= ~(u32)Proj_Quiet;
            if (!strcmp(argv[i], "--no-colours"))
                flags |= Proj_NoColours;
        }
        Code_Serve(flags);
        return 0;
    }
    if (!strcmp(cmd, "scan"))
        return cmd_scan(argc, argv);
    if (!strcmp(cmd, "layer"))
        return cmd_layer(argc, argv);
    if (!strcmp(cmd, "--version")) {
        OS_WriteAll(OS_STDOUT, Str8Lit("lopan-code " LOPAN_VERSION_LINE));
        return 0;
    }
    OS_WriteAll(OS_STDOUT, Str8C(usage));
    return strcmp(cmd, "--help") ? 2 : 0;
}
