#ifndef LOPAN_LINKS_H
#define LOPAN_LINKS_H

/*
 * Links between two maps (docs/remote.md, Links to another map). Neither knows of the other: each says by addresses what its
 * boxes stand for outside the map, a file's lines, a process, or something lopan has never heard of, and lopan asks the
 * other one which of its boxes those are.
 *
 * Here is what lopan does for that without a window: addresses read, written and compared, the folder of a build found
 * among the files of a map, a map of files answering from its nodes and lines, and the three questions to a source.
 *
 * What a source says may be made to deceive. A path is held against the files a map has, never against the disk, and nothing
 * here opens, runs or writes anything.
 */
#include "lopan.h"

/* ---- addresses ---- */

#define ADDRESS_MOST 4096 /* bytes; a longer one is left out */

/* What a box stands for outside its map: its kind, and its fields as they were sent. What isn't known is passed on just so */
typedef struct {
    String8 kind;
    String8 fields; /* still escaped, a tab between them */
} Address;

typedef u32 LineNo; /* from 1 */

/* Two spellings of a file's path that must not be mixed up, so each is a type of its own. PathHere: as a map of files has it,
 * from its root, `src/cache.c`; it is a node's id. PathThere: as the other source spells it, `/build/shop/src/cache.c`, or
 * without a `/` in front if it doesn't know where it begins */
typedef struct {
    String8 s;
} PathHere;
typedef struct {
    String8 s;
} PathThere;

/* some lines of a file, both included; 0 0: all of it */
typedef struct {
    LineNo line0, line1;
    String8 name; /* what is defined there, its last name; empty: not said */
} FilePart;
typedef struct {
    PathHere path;
    FilePart part;
} FileHere;
typedef struct {
    PathThere path;
    FilePart part;
} FileThere;

/* a line as it was sent. False if it is none: no kind, too long, a control character in it. What it points to is `line` itself */
b32 Address_Read(String8 line, Address *out);
/* `file PATH LINE0 LINE1 [NAME]`; false for another kind, or if it isn't written as one is. In the arena */
b32 Address_File(Address const *address, Arena *arena, FileThere *out);
Address Address_OfFile(FileThere const *file, Arena *arena);
void Address_Write(Out *o, Address const *address); /* its line, without the end */
/* The same place? Two files: the same one, with lines in common. Of any other kind: every field the same */
b32 Address_Meets(Address const *a, Address const *b);

/* ---- which folder there is which folder here ---- */

/* `there` stands for `here`. there: `/` is the top; empty, where paths begin that have no `/` in front. here: empty for the root */
typedef struct {
    PathThere there;
    PathHere here;
} Folder;

/* a path in the other spelling; false: it isn't under that folder */
b32 Folder_Here(Folder const *folder, PathThere path, Arena *arena, PathHere *out);
b32 Folder_There(Folder const *folder, PathHere path, Arena *arena, PathThere *out);

typedef enum {
    Folder_None,  /* none fits well enough */
    Folder_Found, /* `folder` */
    Folder_Alike, /* `folder` or `other`: it can't be told which */
} FolderState;
typedef struct {
    FolderState state;
    Folder folder, other;
    u32 matched, under; /* of `folder`: so many of the `under` paths in it are files here */
} FolderFound;

/* The folder is found by the files: what a path there and a file here share at their end is taken off, and the two folders
 * left over get a vote. A file's name alone says nothing. What it answers points into `paths` and `files` */
FolderFound Folder_Find(PathThere const *paths, u32 path_count, PathHere const *files, u32 file_count);

/* ---- a map of files answers from its nodes ---- */

PathHere *Files_Of(Index *ix, Arena *arena, u32 *count); /* its files */
/* what a node stands for; false: for no lines of a file (a folder, a group) */
b32 Files_Is(Index *ix, u32 node, FileHere *out);

typedef enum {
    Files_Unknown, /* it has no such file */
    Files_There,   /* `node` is at those lines */
    Files_Moved,   /* at those lines is something else: `node` has the name */
    Files_Changed, /* the file is there, and neither those lines nor the name */
} FilesState;
typedef struct {
    FilesState state;
    u32 node; /* NODE_NONE if there is none */
} FilesHit;
FilesHit Files_Where(Index *ix, FileHere const *file);

/* ---- a source is asked ---- */

#define LINK_ADDRESSES 16    /* of one node: more are not looked at */
#define LINK_HITS      500   /* nodes that one question lights */
#define LINK_PATHS     2000  /* of a list of files */
#define LINK_TEXT      60    /* letters of what a source says for people */
#define LINK_WAITS_MS  2000  /* then the answer is dropped */
#define LINK_PATHS_MS  10000 /* the same for a list of files, asked for once */
#define LINK_LATE_MOST 3     /* late so often in a row, a source isn't asked any more */

/* a source that is asked, and how it kept to the time. Made anew whenever it is opened */
typedef struct {
    Project *project;
    u32 late; /* so many answers in a row */
} LinkEnd;

typedef enum {
    Link_Answered,
    Link_Not,     /* not asked: it doesn't say it can, or was late too often */
    Link_Refused, /* it said no, or is gone */
    Link_Late,
} LinkState;

/* a node, or a cell on page k of one of its tabs (tab empty: the node) */
typedef struct {
    String8 id, tab, key;
    u32 k;
} LinkAsk;
typedef struct {
    LinkState state;
    Address *addresses; /* the nearest first */
    u32 count;
    String8 none; /* there is no address: why, if it says so */
} LinkIs;

typedef struct {
    u32 address; /* which of those asked about */
    String8 id;
    f64 share;   /* how much of the node, 0 to 1 */
    b32 through; /* only by way of something nearer */
    b32 moved;   /* found by its name, at other lines */
} LinkHit;
typedef struct {
    u32 address;
    String8 text;
} LinkNone;
typedef struct {
    LinkState state;
    FindResult more; /* are there more hits than these? */
    LinkHit *hits;
    u32 count;
    LinkNone nones[LINK_ADDRESSES]; /* places it knows, with nothing there now: at most one said of each address */
    u32 none_count;
} LinkWhere;

typedef struct {
    LinkState state;
    PathThere *paths;
    u32 count;
    u64 all; /* how many the source has */
} LinkPaths;

/* All wait on the network. What they answer is in the arena */
LinkIs Link_AskIs(LinkEnd *end, LinkAsk const *ask, Arena *arena);
LinkWhere Link_AskWhere(LinkEnd *end, Address const *addresses, u32 count, Arena *arena);
LinkPaths Link_AskPaths(LinkEnd *end, Arena *arena);

#endif /* LOPAN_LINKS_H */
