#ifndef LOPAN_INDEX_H
#define LOPAN_INDEX_H

/*
 * What lopan and the program that reads code (lopan-code, code/) have in common: the index and its text (docs/format.md),
 * how a colour and a change against git are said, the settings, and where the files are that come with lopan. With it go
 * lopan_wire.h, how the two talk, and lopan_table.h, the table of layers.
 *
 * Nothing in here knows a project.
 */

#include "base_types.h"
#include "base_string.h"
#include "base_hash.h"
#include "base_intern.h"
#include "os.h"

/* the version, from the file VERSION (the build passes it) */
#ifndef LOPAN_VERSION
#define LOPAN_VERSION "unknown"
#endif

/* the protocol lopan speaks with another machine's lopan and with a program that draws its map (docs/remote.md) */
#define REMOTE_PROTOCOL 3
#define LOPAN_QUOTE_(x) #x
#define LOPAN_QUOTE(x)  LOPAN_QUOTE_(x)
/* what --version says after the program's name */
#define LOPAN_VERSION_LINE LOPAN_VERSION " (protocol " LOPAN_QUOTE(REMOTE_PROTOCOL) ")\n"

/* ---- output buffer: an arena used as one growing string ---- */

typedef struct {
    Arena *arena;
    int to; /* a file to write to as it grows (OS_STDOUT, say): it then holds only what is not yet written; 0: it holds all */
} Out;

Out OutMake(void);
void OutFlush(Out *o); /* what it holds, written to `to` (and let go) */
void OutStr(Out *o, String8 s);
void OutF(Out *o, char const *fmt, ...) __attribute__((format(printf, 2, 3)));
void OutField(Out *o, String8 s); /* one field of the index format, escaped */
void OutF2(Out *o, f64 v);        /* v as "%.2f" writes it */
void OutU32(Out *o, u32 v);
void OutJson(Out *o, String8 s); /* a JSON string, with its quotes */
String8 OutString(Out *o);

/* ---- the index ---- */

#define NODE_NONE 0xffffffffu

/* The kinds of node and types of edge that lopan itself acts on, as
 * numbers: set when a node or edge is added (kind_id, type_id), so code
 * compares numbers and a misspelt kind does not compile. Any other kind or
 * type is _Other, and still has its name (kind, type). */
typedef enum {
    Kind_Other,
    Kind_Dir,
    Kind_File,
    Kind_Group,
    Kind_Text,
    Kind_Namespace
} NodeKind;
typedef enum {
    Edge_Other,
    Edge_Call,
    Edge_Use,
    Edge_Import,
    Edge_Declare,
    Edge_Cochange
} EdgeType;

typedef struct {
    /* the `n` record */
    String8 id, parent_id, kind, name, hash;
    u8 kind_id;       /* NodeKind */
    u8 added;         /* (Index.adding) */
    u32 line0, line1; /* 1-based, inclusive, in the node's file; 0 0 = no text */

    /* links (Idx_Link) */
    u32 parent, first_child, last_child, next_sibling, child_count, depth;

    /* attributes the tools read (`a` records) */
    u32 cols;       /* widest line */
    u32 wraps;      /* rows more it takes with its lines wrapped at LOPAN_WRAP columns */
    u32 wraps_full; /* and at LOPAN_FULL (lines longer than that are wrapped there when shown whole) */
    u32 sig;        /* drawn as an interface: a function's head (doc comment and signature), in lines; 0 all of it */
    u32 sig_line,
        sig_byte; /* and its line the body opens on (from line0, 1-based; 0 none), kept to that many bytes: the prototype alone */
    b32 private; /* seen only where it is (scope file): not part of an interface */
    u64 bytes;

    /* the `b` record */
    b32 has_box;
    f64 x, y, w, h; /* absolute, in character cells (a line is 2 high) */
    f64 head;       /* containers: height of the title strip */
    u32 ncol, colw; /* text leaves: columns of text and their width */

    /* the `l` record */
    String8 label;
    b32 label_stale; /* written for another version of the node */
} Node;

typedef struct {
    String8 type, how;
    u8 type_id;         /* EdgeType */
    u8 added;           /* (Index.adding) */
    u32 src_id, dst_id; /* the ends' ids, as numbers in the index's strings (Idx_Id): until Idx_Link finds the nodes */
    u32 src, dst, count;
    u32 type_rank; /* (Idx_Link: where its type stands among the types, by name) */
} Edge;

/* one mention of a name, where it is written and what it was matched to.
 * src_id, dst_id: the ends' ids as numbers (Idx_Id), until linked into src, dst.
 * guess: other definitions had the name too */
typedef struct {
    String8 type, name;
    u32 src_id, dst_id, line, col, src, dst;
    b32 guess;
} Ref;
typedef struct {
    String8 key, value;
    u32 id : 31, added : 1; /* (Index.adding) */
    u32 node;
} Attr; /* id: the node's, as a number (Idx_Id), until linked into node */
typedef struct {
    String8 id, hash, text;
} Label;
typedef struct {
    String8 id;
    f64 x, y, w, h, head;
    u32 ncol, colw;
} Box;

typedef struct {
    Arena *arena;   /* strings made here (group ids, the table below) */
    Intern strings; /* ids, kinds, names, types: each kept once */
    b32 interface;  /* the grain of interfaces (root's view = interface): functions as their heads alone */
    b32 adding;  /* what is added from now on is lopan's own and not its source's (layers, groups, labels): Idx_Bare */
    u64 version; /* of its source's index (Proj_IndexNew); 0: not known */
    String8 error; /* the first thing wrong in what was read or linked (Idx_Error) */
    u32 node_of_id_count;
    u32 *node_of_id COUNTED(node_of_id_count); /* a node by the number of its id in strings (Idx_FindId) */
    /* the records, each kind in an arena of its own, where they grow in place: none ever moves */
    Arena *node_arena, *edge_arena, *attr_arena, *label_arena, *box_arena, *ref_arena;
    u32 node_count;
    Node *nodes COUNTED(node_count);
    u32 edge_count;
    Edge *edges COUNTED(edge_count);
    u32 ref_count;
    Ref *refs COUNTED(ref_count);
    u32 attr_count;
    Attr *attrs COUNTED(attr_count);
    u32 label_count;
    Label *labels COUNTED(label_count);
    u32 box_count;
    Box *boxes COUNTED(box_count);
    u32 table_size;
    u32 *table COUNTED(table_size); /* id -> node */
    u32 root;
    /* ids, a line each, of nodes that only came into sight in this index (a
     * remote's delta: shown): no change, so no glow; empty for most */
    String8 shown;
    /* every node the delta that brought this index named, whatever it said of it, an id a line: what is known of its
     * text is out of date. Empty after a whole index, which names none */
    String8 named;
    /* edges may name nodes not in it, and are dropped without a word: a
     * source that builds what is in sight leaves out what is not */
    b32 open_edges;
    /* `ID\tKIND` a line: what kind of change a remote's delta said a node
     * had (new, removed, written, busy, grew, shrank); empty for most */
    String8 kinds;
} Index;

enum {
    Idx_Nodes = 1 << 0,
    Idx_Edges = 1 << 1,
    Idx_Attrs = 1 << 2,
    Idx_Labels = 1 << 3,
    Idx_Boxes = 1 << 4,
    Idx_Refs = 1 << 5,
    Idx_All = 63,
};

Index *Idx_Make(void);
void Idx_Release(Index *ix);
void Idx_AddNode(Index *ix, String8 id, String8 parent, String8 kind, String8 name, String8 hash, u32 line0, u32 line1);
void Idx_AddEdge(Index *ix, String8 type, String8 src, String8 dst, u32 count, String8 how);
void Idx_AddRef(Index *ix, String8 type, String8 src, u32 line, u32 col, String8 name, String8 dst, b32 guess);
void Idx_AddAttr(Index *ix, String8 id, String8 key, String8 value);
void Idx_AddLabel(Index *ix, String8 id, String8 hash, String8 text);
/* Reading and linking say what is wrong instead of ending the program: a
 * record with too few fields is skipped, a file that is not lopan's is not
 * read, a node with no parent (or a second root, or a ring of parents) is
 * put under the root. The first such thing is kept: Idx_Error. */
void Idx_Parse(Index *ix, String8 text, String8 where);
/* For an index that is only read into and never linked: what a remote project's window holds, to put changes into and
 * to make each index of the map from, with no text parsed twice. */
void Idx_Drop(Index *ix, String8 const *ids,
              u32 count);              /* all records of these nodes: their own, and what they are the source of */
void Idx_Copy(Index *ix, Index *from); /* its records into ix, which has none yet */
Index *Idx_Bare(
    Index *from); /* a new one with the records as they came, without what was added; not linked. `from` is linked */
Index *Idx_Repack(Index *ix); /* the same records without the strings that none of them has any more; ix is released */
String8 Idx_Error(Index *ix); /* empty: nothing went wrong */
void Idx_ClearError(Index *ix);
/* sorts everything, resolves ids to nodes and builds the tree; call after
 * adding records and before anything below. May be called again. */
void Idx_Link(Index *ix);
/* only match labels to nodes again (after hashes changed) */
void Idx_LinkAttrs(Index *ix); /* after adding attributes only: far less work than Idx_Link */
void Idx_LinkLabels(Index *ix);
u32 Idx_Find(Index *ix, String8 id); /* NODE_NONE if absent */
String8 Idx_Id(Index *ix, u32 id);   /* an id an edge or mention gives as a number: its string */
u32 Idx_FindId(Index *ix, u32 id);   /* the node with that id, by its number: no string looked at */
/* a place as written by people: node id, path:line (the smallest place over it), or path */
u32 Idx_Place(Index *ix, String8 place);
String8 Idx_Attr(Index *ix, u32 node, String8 key); /* empty if absent */
/* is it, or something in it, one of several definitions that a mention from outside it could mean (`unclear`,
 * docs/format.md)? NODE_NONE: is there any at all? */
b32 Idx_Unclear(Index *ix, u32 node);
b32 Idx_IsLayer(Index *ix, String8 name); /* the index names a layer so (its edges are not the code's) */
void Idx_Write(Index *ix, Out *o, u32 what);
/* only the records of the nodes marked in `of`, a byte each (0: of all): its own, and the edges, mentions and attributes
 * it is the source of. For an index that is linked; labels are always all written */
void Idx_WriteOf(Index *ix, Out *o, u32 what, u8 const *of);
/* the same a part at a time: some `most` bytes (0: all there is), from *at on, which begins as zeros and is moved on.
 * Each part is an index by itself, with its first line. True once the last is written */
typedef struct {
    u32 list, row;
} IdxAt;
b32 Idx_WritePart(Index *ix, Out *o, u32 what, u8 const *of, IdxAt *at, u64 most);
/* an index that is only written on from `at` and then let go of: the memory of the records before it goes back to the system. Not
 * of one whose boxes are still to be written */
void Idx_Spare(Index *ix, IdxAt const *at);
/* nodes in depth-first order, parents before children */
u32 *Idx_PreOrder(Index *ix, Arena *arena);
/* where the ancestries of a and b part ways: the box holding both, and in
 * *under_a, *under_b the box under it on each side (NODE_NONE when one holds the other) */
u32 Idx_PartWays(Index *ix, u32 a, u32 b, u32 *under_a, u32 *under_b);

/* ---- what is said of a file's text ---- */

/* how a frontend said to colour a file: spans sorted by line and column
 * (1-based, in bytes). Not part of the index: only a viewer wants it. */
enum {
    Paint_Comment = 1,
    Paint_String,
    Paint_Number,
    Paint_Keyword,
    Paint_Type,
    Paint_Heading, /* (a source says it, no frontend does) */
    Paint_Count
};
typedef struct {
    u32 line;
    u16 col, len;
    u8 cls;
} Paint;

/* What of a file differs from the last commit (git diff):
 * lines line0..line1 are new or changed and `old` is what was there before
 * (its lines, each ended by a newline); only_removed: nothing new, the old
 * lines were after line0. One with line0 0 is a file git does not know. */
typedef struct {
    u32 line0, line1;
    b32 only_removed;
    String8 old;
} ProjHunk;

/* Lines longer than a piece of code is wide: cut at LOPAN_WRAP columns
 * (the rest on a card), wrapped there onto more rows, or shown whole (the
 * box as wide as its widest line, up to LOPAN_FULL; longer ones, a line of
 * minified JSON, wrapped at that). The setting `lines`; whole when not set. */
#define LOPAN_WRAP 100
#define LOPAN_FULL 300 /* real code rarely goes past it; what does (minified, data) wraps there */

/* ---- settings (lopan_settings.c) ---- */

/* `key value` lines in the user's configuration directory; `cache` and
 * `state` say where those directories are, so every program loads them. */
void Settings_Load(void);
String8 Settings_Get(char const *key);            /* empty if not set */
b32 Settings_Set(char const *key, String8 value); /* empty: unset. Writes the file */
String8 Settings_Path(Arena *arena);
/* the file's text with one key set (empty: taken away), the rest byte for byte as it was */
String8 Settings_Edit(Arena *arena, String8 text, String8 key, String8 value);

/* ---- where things are ---- */

/* the directory holding the `frontends` table and what the plugins need:
 * $LOPAN_HOME, else lang/ next to the program, else ../share/lopan */
String8 Lopan_Home(Arena *arena);
/* where what can be made again is kept, for a project's directory cut by a grain; empty if the system has no cache */
String8 Lopan_CachePath(Arena *arena, String8 root, String8 name, String8 grain, char const *file);

#endif /* LOPAN_INDEX_H */
