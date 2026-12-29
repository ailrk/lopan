#ifndef CODE_H
#define CODE_H

/*
 * lopan-code: reads a folder of code and answers what it is asked of it (docs/remote.md). lopan draws the map.
 *
 *   lopan_project       a directory on disk: files, hashes, git co-change; runs the frontend plugins on changed files and
 *                       turns their answers into nodes and edges
 *   project_frontends,  parts of it, included there: the plugins, what git says, matching names, the end that answers
 *   _git, _index, _serve
 *   lopan_edit          operations on the project's files, named by node, with undo
 *   code_layer          layers that need the files: what git remembers, and the project's own commands
 *   main                the program
 *
 * Of lopan it uses what both have in common and nothing else: lopan_index.h, lopan_wire.h, lopan_table.h.
 */
#include "lopan_index.h"
#include "lopan_table.h"
#include "lopan_wire.h"

typedef struct Project Project;

Project *Code_Open(String8 root, String8 grain,
                   u32 flags); /* 0: root is not a directory. flags: Proj_Quiet and so on */
void Code_Close(Project *p);   /* stops what it keeps running, frees it */
b32 Code_Changed(Project *p);  /* cheap: might Code_Refresh find something? */
void Code_Touch(Project *p);   /* the next refresh looks, whatever the watch says */
/* look at the disk again; true if anything changed. Only changed files are read and given to their plugin */
b32 Code_Refresh(Project *p);
void Code_Index(Project *p, Index *ix); /* the whole index, from memory, into an empty one; linked */
String8 Code_Root(Project *p);
String8 Code_CachePath(Project *p, Arena *arena, char const *name); /* empty if the system has no cache */
String8 Code_Text(Project *p, String8 path);                        /* a file's text; empty if none */
Paint *Code_Paint(Project *p, String8 path, u32 *count);
/* what of a file differs from the last commit (git diff), copied into `arena` */
ProjHunk *Code_Hunks(Project *p, Arena *arena, String8 path, u32 *count);
b32 Code_FileAsMapped(Project *p, String8 path, String8 now); /* its bytes now are those the map was made of */
/* every import that names a file of the project: where it is written, the
 * target as written, and the file it was taken to mean */
typedef struct {
    String8 from, target, to;
    u32 line;
} ProjImport;
ProjImport *Code_Imports(Project *p, Arena *arena, u32 *count);

String8 Code_Missing(Project *p, Arena *arena); /* languages with files here and no frontend installed: "go, rust" */
void Code_KeepRunning(Project *p);              /* keep frontends that can stay, for quick updates */
void Code_EndIdle(Project *p);                  /* end those not asked for a while (when no refresh is under way) */
u32 Code_FrontendsRunning(Project *p);          /* how many stay now */
u64 Code_LastMs(Project *p);                    /* what the last refresh cost */
u32 Code_LastParsed(Project *p);                /* and how many files went to a plugin */
u32 Code_FrontendCount(Project *p);

/* what git says, asked in `dir`, with nothing run that the repository's own configuration names. args: its command and what
 * follows; before it, `-c` and a setting, each apart */
String8 Git_Ask(Arena *arena, String8 dir, String8 const *args, u32 count, String8 input, i32 *code);

/* lines and widest line of a text (tabs are 4 wide) */
void Scan_TextMetrics(String8 text, u32 *lines, u32 *cols);
u32 Scan_TextWraps(String8 text, u32 width); /* rows more, its lines wrapped at `width` columns */

/* Do one operation (a line of tab-separated fields, docs/edit.md) on the project's
 * files. `ix` is the project's current index. On success the operations
 * that undo it exactly are added to `undo`, and the id of what was made or
 * moved to `now`; else `message` says why not. If it failed half way and
 * could not be put back, `undo` has what undoes the part that stays done:
 * a file's text may be nowhere else by then. On success `message` may
 * say what else was written (imports that followed a move). The caller
 * refreshes. */
b32 Code_Edit(Project *p, Index *ix, String8 op, Out *undo, Out *message, Out *now);

/* ---- layers, made beside the questions (code_layer.c; docs/remote.md, layer) ---- */
typedef struct Served Served;
Served *Served_Make(Project *p, b32 quiet); /* not quiet: for a command in a terminal */
void Served_Release(Served *s);             /* what is still running is ended */
b32 Served_Want(Served *s, String8 name, b32 on, b32 by_user, Out *why);
void Served_Stale(Served *s);                                /* all are made again at the next look */
b32 Served_Look(Served *s, Project *p, b32 project_changed); /* is there something new to send? */
void Served_Take(Served *s, Project *p, Index *ix); /* an index that was sent, to make them of; released later */
String8 Served_Warning(Served *s, Arena *arena, String8 *name); /* what is to be said of them, one at a time */
void Served_Into(Served *s, Index *ix);            /* which there are, and what those say that were asked for */
b32 Served_Owns(Served *s, String8 name);          /* is it the name of one that was asked for? */
b32 Code_Layer(String8 name, Index *ix, Out *out); /* churn, age, owner; false if NAME is none of these */

/* ---- the end that answers ---- */
void Code_Serve(u32 flags);          /* questions on stdin, answers on stdout, till stdin ends */
extern CodeByCall const Code_ByCall; /* the same, asked by a call */

#endif /* CODE_H */
