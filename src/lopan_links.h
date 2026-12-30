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

/* may that file be one of them? If the source has more than it named, any may */
b32 Link_MayHave(LinkPaths const *paths, PathThere path);

/* All wait on the network. What they answer is in the arena */
LinkIs Link_AskIs(LinkEnd *end, LinkAsk const *ask, Arena *arena);
LinkWhere Link_AskWhere(LinkEnd *end, Address const *addresses, u32 count, Arena *arena);
LinkPaths Link_AskPaths(LinkEnd *end, Arena *arena);

/* ---- what a source offers to do at an address, and its marks ---- */

/* Both are attributes of its root, `offer:WORD` and `mark:NAME`, and only words to be shown: nothing comes of them until
 * somebody picks the row (Link_Do) */

#define OFFERS_MOST     8
#define OFFER_WORD_MOST 24 /* bytes */
#define OFFER_TEXT      40 /* letters */
#define MARKS_MOST      200
#define LINK_DO_TEXT    200   /* letters of what is said after it was done */
#define LINK_DO_MS      10000 /* so long an answer is waited for: it may have to read much first */

/* a mark's sign, `here` or `halt` or one that lopan doesn't know, which is drawn as a dot */
typedef String8 Sign;

typedef struct {
    String8 word; /* what is sent */
    String8 kind; /* of the addresses that it is for */
    String8 text; /* the row in the menu */
    Sign only;    /* only where such a mark is, or, */
    b32 without;  /* where none is; empty: no matter */
} Offer;
typedef struct {
    Offer v[OFFERS_MOST]; /* by their word */
    u32 count, all;       /* all: with those left out for want of room */
} Offers;

typedef struct {
    String8 name; /* the same mark has the same, wherever it goes */
    Sign sign;
    String8 text;
    Address address;
} Mark;
typedef struct {
    Mark *v; /* by their name */
    u32 count, all;
} Marks;

/* They point into the index and the arena */
Offers Offers_Of(Index *ix, Arena *arena);
Marks Marks_Of(Index *ix, Arena *arena);
/* the first `here` that wasn't there before, or stood elsewhere: a map may go there. 0: none */
Mark const *Marks_Arrived(Marks const *before, Marks const *now);

/* Where a mark is on a map of files. Its lines are as they are here: of code that has moved, those of what has the name */
typedef struct {
    u32 node; /* NODE_NONE: it isn't on this map */
    FileHere at;
} MarkPlace;
MarkPlace Mark_Place(Mark const *mark, Index *files, Folder const *folder, Arena *arena);
Address Address_OfPlace(FileHere const *file, Arena *arena); /* as the map of files spells it: only to be compared */

/* The rows for the menu of a box or a line, whose addresses are `at`, the nearest first. marked: where each of the marks
 * is, spelled as `at` is; one without a kind isn't on that map */
typedef struct {
    u32 offer;   /* which */
    u32 address; /* and which of `at` is sent with it */
} OfferRow;
u32 Offers_At(Offers const *offers, Address const *at, u32 at_count, Marks const *marks, Address const *marked,
              OfferRow rows[OFFERS_MOST]);

typedef enum {
    Do_Done,
    Do_Not,
    Do_Unknown, /* no answer, or none that can be read: it may have been done */
} DoState;
typedef struct {
    DoState state;
    String8 says; /* may be empty */
} LinkDone;
/* The row was picked: called for that and for nothing else. Asked once. there: the address as the source spells it */
LinkDone Link_Do(LinkEnd *end, Offer const *offer, Address const *there, Arena *arena);

#endif /* LOPAN_LINKS_H */
