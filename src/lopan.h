#ifndef LOPAN_H
#define LOPAN_H

/*
 * lopan: a map of a code base.
 *
 * The pipeline, each stage reading and writing the same text format
 * (docs/format.md):
 *
 *   scan    the project is walked and its structure written: one tree of
 *           nodes (directory > file > symbol) and typed edges between
 *           nodes (calls, uses, imports, changed-together). What is
 *           inside a file comes from frontend plugins, one per language
 *           (docs/frontends.md); nothing in src/ knows a language
 *   label   an outside tool (an LLM) names the regions: `lopan jobs` says
 *           what needs a label, the tool answers with `l` records
 *   layout  every node gets a box; children are inside their parent
 *   html    the boxes, labels, edges and source text as one page to pan
 *           and zoom
 *
 * Modules, lowest first:
 *
 *   lopan_index   the in-memory index, reading and writing the format
 *   lopan_project a directory on disk: files, hashes, git co-change; runs
 *                 the frontend plugins on changed files and turns their
 *                 answers into nodes and edges
 *   lopan_edit    operations on the project's files, named by node, with undo
 *   lopan_group   the parts of a flat directory or a long file, from its edges
 *   lopan_layout  boxes: leaves sized by their text, containers packed
 *                 by the edges between their children
 *   lopan_label   label jobs
 *   lopan_page    a page of a node read in the editor: lines, cells, the cursor, selections
 *   lopan_html    the viewer page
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
    u32 id, node;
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
    String8 error;  /* the first thing wrong in what was read or linked (Idx_Error) */
    u32 *node_of_id;
    u32 node_of_id_count; /* a node by the number of its id in strings (Idx_FindId) */
    Arena *node_arena, *edge_arena, *attr_arena, *label_arena, *box_arena, *ref_arena;
    Node *nodes;
    u32 node_count;
    Edge *edges;
    u32 edge_count;
    Ref *refs;
    u32 ref_count;
    Attr *attrs;
    u32 attr_count;
    Label *labels;
    u32 label_count;
    Box *boxes;
    u32 box_count;
    u32 *table;
    u32 table_size; /* id -> node */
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
/* nodes in depth-first order, parents before children */
u32 *Idx_PreOrder(Index *ix, Arena *arena);
/* where the ancestries of a and b part ways: the box holding both, and in
 * *under_a, *under_b the box under it on each side (NODE_NONE when one holds the other) */
u32 Idx_PartWays(Index *ix, u32 a, u32 b, u32 *under_a, u32 *under_b);

/* ---- a project on disk (lopan_project.c) ---- */

typedef struct Project Project;

/* the directory holding the `frontends` table and what the plugins need:
 * $LOPAN_HOME, else lang/ next to the program, else ../share/lopan */
String8 Lopan_Home(Arena *arena);

/* grain: how fine the map is cut: "file" (files are the places, links between
 * them), "interface" (definitions, a function drawn as its doc comment and
 * signature), "" or "def" (definitions), "block" (and blocks inside them) */
/* Proj_Quiet: say nothing on stderr (a window says it its own way) */
/* What the frontends say is kept in the user's cache (Proj_CachePath) and
 * used again for files that have not changed, so opening a second time
 * does not parse them. Proj_NoCache: neither read nor write it.
 * Proj_NoColours: keep no colours (a program that never shows code: the agent).
 * Proj_Lean, of one opened by a call: the index goes to whoever asks (Proj_IndexNew) and isn't held beside it. A tenth of
 * what a page in a browser may have, for asking twice at each change. */
enum {
    Proj_Quiet = 1,
    Proj_NoCache = 2,
    Proj_NoColours = 4,
    Proj_Lean = 8
};
Project *Proj_Open(String8 root, String8 grain, u32 flags); /* 0: root is not a directory */
/* A project on another machine (docs/remote.md): lopan runs there
 * (`lopan serve`), on the remote `name`. The settings say how it is
 * reached (remote.NAME: `ssh host`, `tssh host`, `docker exec -i box`;
 * else `ssh NAME`) and where lopan is there (remote.NAME.lopan; else on
 * its PATH). Everything below works on it as on a local one; Proj_Root is
 * a directory of this machine's own for it (its saved layout and labels).
 * 0 if it could not be opened: *error. */
Project *Proj_OpenRemote(String8 with, String8 host, String8 dir, String8 grain, u32 flags, Arena *arena,
                         String8 *error);
/* a directory of this machine through the same questions, answered in this program: what a window sees of it is what it
 * sees of one elsewhere */
Project *Proj_OpenHere(String8 dir, String8 grain, u32 flags, Arena *arena, String8 *error);
/* its index, those records of it that `what` names (Idx_Nodes and so on), written into o as it comes */
b32 Proj_Print(String8 dir, String8 grain, u32 what, Out *o, Arena *arena, String8 *error);
/* and answered by the `lopan serve` beside this program, started for it */
Project *Proj_OpenServed(String8 dir, String8 grain, u32 flags, Arena *arena, String8 *error);
/* `name:path` (`host:path`, `user@host:path`): true, with the name and the
 * directory there (either may be 0) */
b32 Proj_PlaceIsRemote(String8 place, String8 *with, String8 *host, String8 *dir);
/* the same place as people read it: `./program (mapper)`; whole: its path as given, else the last part */
String8 Proj_PlaceSaid(Arena *arena, String8 place, b32 whole);
String8 Proj_RemoteSetting(Arena *arena, String8 name, char const *what); /* remote.NAME[.WHAT] */
/* whether a source speaks this lopan's protocol (lopan sources) */
typedef enum {
    Fit_Yes,
    Fit_Older,    /* the source is the one to update */
    Fit_Newer,    /* lopan is */
    Fit_NotRun,   /* no such program, or not to be run */
    Fit_NoSource, /* it ended, or said something else */
    Fit_Silent,   /* no answer in time */
} SourceFitState;
typedef struct {
    SourceFitState state;
    u32 protocol;    /* 0: it did not say */
    String8 who;     /* name and version, as it says them; may be empty */
    String8 program; /* what was run */
} SourceFit;
SourceFit Proj_SourceFit(String8 with, u32 ms, Arena *arena);
String8 *Proj_SourcesKnown(Arena *arena, u32 *count);
b32 Proj_IsRemote(Project *p);
b32 Proj_FilesHere(Project *p); /* its files are under Proj_Root on this machine, whoever answers for them */
/* what a source elsewhere says of itself, in its answer to open (docs/remote.md) */
enum {
    Source_LayoutGiven = 1 << 0,   /* it places every box: its boxes are the layout, none of lopan's, none saved */
    Source_BoxesRelative = 1 << 2, /* a box's corner is from its parent's */
    Source_InSight = 1 << 3,       /* it builds only what is in sight (the view): Proj_InSight */
    Source_Lights = 1 << 5,        /* told what is selected, it marks where that is in another grain (lit) */
    Source_Finds = 1 << 4,         /* it can be asked for what is not on the map (find): Proj_Find */
    Source_Parts = 1 << 6,         /* a big index can be had in parts (index-part) */
    Source_Files = 1 << 7,         /* its nodes of kind `file` are files under the root, their ids the paths */
    /* what may be changed on it, by the operations of docs/edit.md */
    Source_Move = 1 << 8,
    Source_Rename = 1 << 9,
    Source_Remove = 1 << 10,
    Source_New = 1 << 11,
    Source_Edits = Source_Move | Source_Rename | Source_Remove | Source_New,
};
u32 Proj_Source(Project *p); /* Source_...; 0 for a project on this disk */
/* what can be done with its map: Source_Files and Source_Edits of it. Lopan asks this, and never what the map is of */
u32 Proj_Can(Project *p);
/* what kind of project it is, for what the window may leave out: paused,
 * the first two need no looks at all, the third must still be told the view */
typedef enum {
    Proj_Local,   /* on this disk: the whole map is here */
    Proj_Whole,   /* elsewhere, sending the whole map (lopan serve) */
    Proj_InSight, /* elsewhere, building only what is in sight (flag in-sight) */
} ProjKind;
ProjKind Proj_Kind(Project *p);
/* an in-sight source paused (on) or going on: it answers from its state as
 * it was, so what the view opens still comes. It waits on the network */
void Proj_Pause(Project *p, b32 on);
/* what the window shows: map units, the scale, the selection, and the size
 * at which a container shows its children (pixels) */
typedef struct ProjView {
    f64 x0, y0, x1, y1, scale, open_px;
    String8 selection;
} ProjView;
/* a look for changes, refreshed if there are any (true then). A source
 * elsewhere is told the view (0: nobody looks); what it has to say comes in
 * *news (say lines) and its stats panel in *stats (stat lines; empty: as it
 * was). It waits on the network */
b32 Proj_Look(Project *p, ProjView const *view, Arena *arena, String8 *news, String8 *stats);
/* is the file's text here? Always, on this disk; elsewhere, once fetched.
 * Asking for a text not held waits on the network: Proj_Fetch them first */
b32 Proj_Held(Project *p, String8 path);
b32 Proj_Fetch(Project *p, String8 *paths, u32 count); /* those not held, in one question; false: not all came */
/* the source's own grains, as words; empty: lopan's (file, interface, def, block) */
String8 Proj_Grain(Project *p); /* the one it is cut in now */
String8 Proj_Grains(Project *p);
/* those it has but can't show this time: a line each, the name, a space, what would make it possible */
String8 Proj_GrainsMissing(Project *p);
/* the same project cut another way, on the connection there is; false: open it again. `chosen`: the id of
 * what is selected, for a source that marks where it is then (Source_Lights) */
b32 Proj_SetGrain(Project *p, String8 grain, String8 chosen, ProjView const *view);
String8 Proj_RemotePlace(Project *p, Arena *arena); /* "name\tdir there"; empty for a local one */
String8 Proj_PlaceAgain(Project *p, Arena *arena);  /* the place that opens it again; empty for a local one */
void Proj_InterruptOpening(void);                   /* the same for one still being opened (Proj_OpenRemote) */
b32 Proj_Gone(Project *p);                          /* a project elsewhere whose connection has ended */
u64 Proj_WaitedMs(Project *p);       /* how long it has owed an answer; 0: it owes none. From any thread */
String8 Proj_RemoteHost(Project *p); /* the machine it is on; empty: this one */
/* a project elsewhere: its connection ended now, from any thread, so a
 * question waiting on it returns; nothing for one on this disk */
void Proj_Interrupt(Project *p);
/* is its files' writer a lopan of ours, on this machine? Then an edit under way is waited for, however long: ended in the middle it
 * would leave half of the files written, and nobody who knows which */
b32 Proj_WrittenHere(Project *p);
void Proj_Serve(void);        /* `lopan serve`: the other end, on stdin and stdout */
void Proj_Close(Project *p);  /* stops what it keeps running, frees it */
b32 Proj_Changed(Project *p); /* cheap: might Proj_Refresh find something? */
/* what git says, asked in `dir`, with nothing run that the repository's own configuration names. args: its command and what
 * follows; before it, `-c` and a setting, each apart */
String8 Git_Ask(Arena *arena, String8 dir, String8 const *args, u32 count, String8 input, i32 *code);
void Proj_Touch(Project *p); /* the next refresh looks, whatever the watch says */
/* look at the disk again; true if anything changed. Only changed files
 * are read and given to their plugin. */
b32 Proj_Refresh(Project *p);
/* the whole index, from memory, into an empty one */
Index *Proj_IndexNew(Project *p); /* a new index with Proj_Index in it */
void Proj_Index(Project *p, Index *ix);
/* the same for who wants it once: given away, not copied. layers: it says which there are. To be released */
Index *Proj_TakeIndex(Project *p, b32 layers);
/* a layer that a source says can be asked for (layer-ask:NAME) is wanted from now on, by the user, or not any more: what it
 * says comes with a later look. False, and why, if it is refused */
b32 Proj_LayerWant(Project *p, String8 name, b32 on, Arena *arena, String8 *why);
/* the names of the layers it would make, a line each */
String8 Proj_LayersAsked(Project *p, Arena *arena);
/* The same, and waited for: true once the next index has it. by_user: a person asked for it; only then a project's own is
 * run. What there is to say of it goes into message */
b32 Proj_LayerGet(Project *p, String8 name, b32 by_user, Out *message);
/* false: a source's newest index was asked for and did not come; what Proj_Index gives is the one before */
b32 Proj_IndexCame(Project *p);
/* the index is another, but only by what is shown of it: a layer's values, what came into sight */
b32 Proj_OnlyShown(Project *p);
/* the last look found the map as it was, but a source says that what is being read of it (a page) changed */
b32 Proj_ReadChanged(Project *p);
String8 Proj_Root(Project *p);
/* where what lopan keeps about this project is: .lopan/ in it if that
 * exists (to share the map with the project), else a directory of the
 * user's own. `name` is the file: "layout", "labels". */
String8 Proj_DataPath(Project *p, Arena *arena, char const *name);
/* add the saved layout and labels to an index just made, and link it */
void Proj_LoadSaved(Project *p, Index *ix, b32 layout); /* the saved layout (if `layout`), labels and groups */
void Proj_Save(Project *p, Index *ix, u32 what);        /* Idx_Boxes and/or Idx_Labels */
/* keep `groups` (a lopan file of group attributes) as this project's; empty: none */
void Proj_SaveGroups(Project *p, String8 groups);
String8 Proj_CachePath(Project *p, Arena *arena, char const *name); /* empty if the system has no cache */
String8 Proj_Text(Project *p, String8 path);                        /* a file's text; empty if none */
b32 Proj_FileAsMapped(Project *p, String8 path, String8 now);       /* its bytes now are those the map was made of */
/* every import that names a file of the project: where it is written, the
 * target as written, and the file it was taken to mean */
typedef struct {
    String8 from, target, to;
    u32 line;
} ProjImport;
ProjImport *Proj_Imports(Project *p, Arena *arena, u32 *count);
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
Paint *Proj_Paint(Project *p, String8 path, u32 *count);
/* ---- pages (lopan_page) ----
 * A node with more than its box holds (attribute `pages`, docs/remote.md)
 * is read a page at a time. Lines and columns on a page count from 1. */

/* A span: something said about LEN bytes of a text at LINE COL, as a
 * source says it (a line of a t record's SPANS). What it says is in the
 * fields it has; the others are empty. Spans may overlap: for each field,
 * the narrowest span that covers a piece and has the field says it */
typedef struct {
    u32 line, col, len;
    b32 has_class;
    u8 cls;       /* its colour (Paint_*) */
    String8 key;  /* spans with the same key are one thing: a cell */
    String8 note; /* what it is */
    String8 dst;  /* a node it leads to */
    u32 page;     /* with dst: the page of that node to land on; 0: none said */
    String8 edit; /* an id the source takes in `edit`: it can be changed */
    String8 tab;  /* with dst: the tab of that node it leads into ... */
    u32 tab_page; /* ... at this page of it (0: where it opens) ... */
    String8 at;   /* ... on the cell with this key */
    b32 shown;    /* something is hidden here, and the reader can have it shown (PageAsk.shown) */
} TextSpan;

/* a link on a page: the text at LINE COL leads to the node DST, to its page
 * PAGE if not 0; or, where the node has tabs, into TAB (as in TextSpan) */
typedef struct {
    u32 line, col, len;
    String8 dst;
    u32 page;
    String8 tab, at;
    u32 tab_page;
} PageLink;

/* a cell: LEN bytes of the text at LINE COL that are one thing. Cells with
 * the same key light together (a byte's hex digits and its character); a
 * cell's note says what it is */
typedef struct {
    u32 line, col, len;
    String8 key, note, edit;
    u32 nth; /* which of the cells with its key it is, from 0, in the order the source sent them; NODE_NONE: the only one */
    b32 names; /* it leads somewhere and can't be changed: at the head of a table's row it says whose row that is */
} PageCell;

/* a place where something is hidden that can be shown */
typedef struct {
    u32 line, col, len;
} PageHidden;

/* a page as a source answers it: its text, and what is said about pieces of it */
typedef struct {
    String8 text;
    TextSpan *spans;
    u32 span_count;
    u32 pages;        /* of what was looked for (PageAsk.find): how many pages there are of it, at least 1 */
    b32 stops;        /* a link or a value without a key is a cell, too: the cursor stops at it (the panel) */
    u8 const *begins; /* by line, 0 or Page_Aside's: a title stands beside it, so another thing begins there */
} PageAnswer;

/* What is asked of a node: page `k` (from 1), of its tab `tab` (empty: it
 * has none); or, `panel`, what there is to say about the cell `key` on it
 * (empty: about the tab as a whole), the `nth` of those with that key (PageCell) */
typedef struct {
    String8 id, tab;
    u32 k;
    b32 panel;
    String8 key;
    u32 nth;
    String8 find; /* not empty: page k of what the source finds by it in all of the tab */
    b32 shown; /* panel: with what is hidden in it. The answer is for the reader's eyes: nothing of it is written down */
} PageAsk;

/* A topic a node can be read by (attribute `tabs`), with pages of its own */
#define TAB_NAME_MAX 120
typedef struct {
    String8 name, says; /* says: a few letters beside the name */
    u32 pages;
    b32 first;     /* a window opened on the node opens here */
    b32 end;       /* it opens at its end, and stays there while the reader does */
    b32 panel;     /* there is more to say about what is on it */
    b32 parts;     /* and that is in parts */
    b32 tint;      /* its cells stand on a ground, a tone for each KEY */
    b32 aside;     /* its titles stand beside what they are over, where there is room */
    b32 find;      /* the source can look through all of it */
    b32 find_seen; /* and finds only by what its pages show: an agent may have it look, too */
} Tab;
/* a node's tabs, from its attribute, in `arena`, in the order of their row; how many: 0 if it has none */
u32 Tabs_Read(String8 lines, Arena *arena, Tab **out);
u32 Tab_Named(Tab const *tabs, u32 count, String8 name); /* which has that name; NODE_NONE: none */

/* its answer, in `arena`. False if there is none (a project on this disk
 * has no pages). It waits on the network */
b32 Proj_Page(Project *p, PageAsk const *ask, Arena *arena, PageAnswer *page);

/* ---- a search that asks the source (docs/remote.md, find) ---- */

/* something the source has that its words match; it need not be on the map */
typedef struct {
    String8 id, name, kind;
    String8 where;   /* for people: what it is in */
    String8 tab, at; /* a row on a page of it: the tab, and the cell's key there; tab empty: the node itself */
    u32 tab_page;    /* the page that row is on; 0: not known */
} FindHit;

typedef enum {
    Find_All,     /* these are all */
    Find_More,    /* there are more than these */
    Find_Unsaid,  /* the source does not know whether there are more */
    Find_Refused, /* it did not look: why, in `refusal` */
} FindResult;

typedef struct {
    FindResult result;
    String8 refusal;
    FindHit *hits; /* the best first */
    u32 count;
} FindAnswer;

/* Ask the source what matches `words`, at most `max` of it. Only one that
 * says it can (Source_Finds): any other is not asked. It waits on the network */
void Proj_Find(Project *p, String8 words, u32 max, Arena *arena, FindAnswer *found);

/* a place on a page */
typedef struct {
    u32 line, col;
} PagePos;

/* the tone the cells of a key stand on, from 1 */
#define PAGE_TONES 6
typedef struct {
    String8 key;
    u32 tone;
} KeyTone;

/* A page made to be read: its text copied, its lines found, and its spans
 * taken apart into colours, links and cells. The cells are in line and
 * column order, each with its note (its own; else its key's first; else
 * that of the narrowest wider span over it), and indexed by line. A table is
 * a heading (CLASS 6 from its first letter to its last) of three columns or
 * more, and the lines under it up to an empty one or another heading */
typedef struct {
    String8 text;
    u32 *line_at; /* where each line starts in text; lines + 1 of them */
    u32 lines, widest;
    Paint *paints; /* in line order */
    u32 paint_count;
    PageLink *links;
    u32 link_count;
    PageHidden *hidden;
    u32 hidden_count;
    PageCell *cells;
    u32 cell_count;
    u32 *cells_from; /* line l's cells: cells_from[l] up to cells_from[l + 1] */
    u32 *table;      /* line l is of the table whose heading is line table[l], it itself, too; 0: of none */
    u8 *title; /* by line: it begins as a heading and goes on as text (a chunk's type, its address): over what follows */
    u8 *begins;     /* by line: another thing begins with it: a title stands beside it (Page_Aside) */
    KeyTone *tones; /* by key; none unless Page_Tones was asked for them */
    u32 tone_count;
} Page;

void Page_Make(Page *page, Arena *arena, PageAnswer const *answer);
String8 Page_Line(Page const *page, u32 line); /* without its end; empty past the last */
/* a tone for each key of the page, so that cells beside or above each other have another; and the one a key has (0: none) */
void Page_Tones(Page *page, Arena *arena);
u32 Page_Tone(Page const *page, String8 key);
/* the cell at a place, or the nearest on that line; NONE if none */
u32 Page_CellAt(Page const *page, PagePos at);
u32 Page_CellNear(Page const *page, u32 line, u32 col);
b32 Page_HidesAt(Page const *page, PagePos at); /* is something hidden there that can be shown? */
/* the first place to be: the first cell, or the last (end); the page's start or end without cells */
PagePos Page_Home(Page const *page, b32 end);
/* A step of the cursor: across (by -1 or 1) to the cell before or after,
 * or down (by -1 or 1) to the nearest cell on the next line that has one.
 * Without cells, a letter or a line. Returns 0, or -1 / 1 when the step
 * goes off the page's start or end (the cursor then stays) */
i32 Page_Step(Page const *page, PagePos *cur, i32 across, i32 down);
/* the text from a to b, both in it (in either order), lines joined by
 * newlines; a cell at the later end is taken whole */
String8 Page_Slice(Page const *page, Arena *arena, PagePos a, PagePos b);
/* the word at a place (what is not a space either side): its ends; false if there is none */
b32 Page_Word(Page const *page, PagePos at, PagePos *from, PagePos *to);
/* Columns count bytes, as a source gives them; a letter can be several, and
 * is drawn on one place of the grid or (a wide one) two. place[b]: how many
 * places stand before the letter byte b is of; line.size + 1 of them */
u32 *Page_Places(Arena *arena, String8 line);
/* A row a page is drawn in where its lines are wrapped: the bytes from..to of
 * a line, so many places in from the left */
typedef struct {
    u32 line, from, to, indent;
} PageRow;
/* The page's lines in rows no wider than `cols`: broken at a space, or, in a
 * word longer than a row, anywhere. What follows stands under the line's
 * second column if it has one ("name   value"), else under its beginning.
 * A line of three columns or more is of a table, and with it those next to
 * it that have columns: they are not wrapped, however wide. widest: of the
 * rows, in places. hide: by line, not 0: it is left out (hide 0: none is) */
PageRow *Page_Wrap(Page const *page, Arena *arena, u32 cols, u8 const *hide, u32 *count, u32 *widest);
/* A page's titles (Page.title), each beside the line below it, at its right:
 * all in one column, three places right of the widest line under them. How
 * many places that takes at the least: 24 of the widest title, what it is and
 * where, though it goes on past the edge; 0: there are none, or no line to
 * stand beside. *out: such an answer, in `arena` */
u32 Page_Aside(PageAnswer const *answer, Arena *arena, PageAnswer *out);
/* The parts a panel is in (docs/remote.md): each begun by a heading without
 * columns, `line`, and going on to `to`, before the next */
typedef struct {
    String8 name;
    u32 line, to;
    b32 filled; /* something stands under its heading */
} PagePart;
u32 Page_Parts(Page const *page, Arena *arena, PagePart **out);
/* By line: how many of those after it belong to it: in a table (Page.table), those that begin further in than it */
u32 *Page_Inner(Page const *page, Arena *arena);
u32 Page_PlaceAt(Page const *page, PagePos at);        /* how many stand before that column */
u32 Page_ColAt(Page const *page, u32 line, u32 place); /* the column of the letter that stands there */
/* a place kept inside its line's text (column 1 on an empty line) */
PagePos Page_Clamp(Page const *page, PagePos at);
/* a before b, or b before a: in order */
void Page_Order(PagePos *a, PagePos *b);

/* ---- a trail: links taken one after another, by hand (lopan_trail.c) ---- */

#define TRAIL_MAX 64
typedef struct {
    String8 id;     /* the place */
    String8 within; /* the ids of what it is in, nearest first, a newline between */
    String8 link;   /* the type of the link taken to come here; empty for the first */
    b32 against;    /* taken from its far end: to what uses the place before, not what it uses */
} TrailStep;
typedef struct {
    Arena *arena;
    TrailStep steps[TRAIL_MAX];
    u32 count; /* how many there are */
    u32 at;    /* the one the reader is at */
    /* a link taken to an earlier step closes a ring: from which step to which, and the link */
    b32 ring;
    u32 ring_from, ring_to;
    String8 ring_link;
    b32 ring_against;
    /* after a ring was closed, Trail_Back returns to where its link was taken, once */
    b32 has_back;
    u32 back_to;
} Trail;
typedef enum {
    Trail_Stepped, /* one more step */
    Trail_Ring,    /* to an earlier step: there now, all steps kept */
    Trail_Full,    /* no room for another */
} TrailTook;
void Trail_Clear(Trail *t);
u32 Trail_Find(Trail const *t, String8 id); /* which step a place is, or NONE */
TrailTook Trail_Take(Trail *t, String8 from, String8 from_within, String8 to, String8 to_within, String8 link,
                     b32 against);
b32 Trail_Back(Trail *t);
b32 Trail_Go(Trail *t, u32 k);
u32 Trail_Where(Trail const *t, u32 k, u32 (*find)(void *ctx, String8 id), void *ctx, b32 *gone);
/* a file not held, but held before: what it was (text and colours), to show
 * till it comes again. False if there is none */
b32 Proj_Stale(Project *p, String8 path, String8 *text, Paint **paints, u32 *paint_count);
/* What of a file differs from the last commit (git diff), copied into `arena`:
 * lines line0..line1 are new or changed and `old` is what was there before
 * (its lines, each ended by a newline); only_removed: nothing new, the old
 * lines were after line0. One with line0 0 is a file git does not know. */
typedef struct {
    u32 line0, line1;
    b32 only_removed;
    String8 old;
} ProjHunk;
ProjHunk *Proj_Hunks(Project *p, Arena *arena, String8 path, u32 *count);
String8 Proj_Missing(Project *p, Arena *arena); /* languages with files here and no frontend installed: "go, rust" */
void Proj_KeepRunning(Project *p);              /* keep frontends that can stay, for quick updates */
void Proj_EndIdle(Project *p);                  /* end those not asked for a while (when no refresh is under way) */
u32 Proj_FrontendsRunning(Project *p);          /* how many stay now */
u64 Proj_LastMs(Project *p);                    /* what the last refresh cost */
u32 Proj_LastParsed(Project *p);                /* and how many files went to a plugin */
u32 Proj_FrontendCount(Project *p);

/* lines and widest line of a text (tabs are 4 wide) */
void Scan_TextMetrics(String8 text, u32 *lines, u32 *cols);
u32 Scan_TextWraps(String8 text, u32 width); /* rows more, its lines wrapped at `width` columns */

/* ---- editing (lopan_edit.c, docs/edit.md) ---- */

/* Do one operation (a line of tab-separated fields) on the project's
 * files. `ix` is the project's current index. On success the operations
 * that undo it exactly are added to `undo`, and the id of what was made or
 * moved to `now`; else `message` says why not. If it failed half way and
 * could not be put back, `undo` has what undoes the part that stays done:
 * a file's text may be nowhere else by then. On success `message` may
 * say what else was written (imports that followed a move). The caller
 * refreshes. */
b32 Edit_Apply(Project *p, Index *ix, String8 op, Out *undo, Out *message, Out *now);
b32 Proj_RemoteEdit(Project *p, String8 op, Out *undo, Out *message, Out *now); /* Edit_Apply, remote */

/* ---- the inbox (lopan_inbox.c, docs/inbox.md) ---- */

/* Messages from other programs (an agent, a test run) to whoever has the
 * map of a project open: one file per project, appended to. */
typedef struct {
    String8 kind;              /* say, prompt or focus */
    u64 time;                  /* seconds since 1970; 0 when appending: now */
    String8 from, place, text; /* place: a node id, path:line or path; may be empty */
    String8 session;           /* of which of the sender's sessions, by its id; empty: not known */
    u64 number;                /* of the message that this one answers; 0: none */
} InboxMsg;
String8 Inbox_Path(Arena *arena, String8 root); /* root: the project's real path */
/* ---- the interface in the user's language (lopan_i18n.c, lang/i18n/) ---- */
void Tr_Load(String8 language);  /* a code (zh, de); empty: the system's; en: none */
String8 Tr(String8 en);          /* in that language, or as it is */
char const *TrC(char const *en); /* a printf format, the same way */
String8 Tr_Language(void);       /* the code in force */
u32 Tr_Languages(Arena *arena, String8 *codes, String8 *names, u32 max);
#define TR(s)  Tr(Str8Lit(s))
#define TRF(s) TrC(s)

b32 Inbox_Append(String8 root, InboxMsg m);
b32 Inbox_Exists(String8 dir); /* a window has (had) this project, or one above it, open */
String8 Inbox_Root(Arena *arena,
                   String8 dir); /* and which: that directory, whose places messages name; empty if none */
/* what was added since *offset (which moves on): whole lines only. An offset
 * counts from the first message there ever was: it holds when the file is cut */
u32 Inbox_Read(Arena *arena, String8 path, u64 *offset, InboxMsg **out);
u64 Inbox_End(String8 path);   /* where to start reading so as to see only what comes */
void Inbox_Open(String8 path); /* a window reads it: writers from a directory inside the project find it */

/* ---- writing to one agent's session (lopan_session.c) ---- */

/* a session that is open, and can be written to */
typedef struct {
    String8 id;      /* its mailbox */
    String8 session; /* as the agent numbers it; may be empty */
    String8 name;    /* as the user named it; may be empty */
    String8 from;    /* who the agent is: "claude" */
    String8 root;    /* where it works */
    u64 started;     /* seconds since 1970 */
    /* what it does, as its hooks said last: works, rests, or asks (it waits for the user's yes in its terminal); empty: not
     * known, as without lopan's hooks. And since when */
    String8 state;
    u64 since;
} AgentSession;

/* what the user wrote to it. `number`: the window's own, by which it knows the answer again; `root`: the project it shows,
 * to whose inbox the answer goes, and which the place is of */
typedef struct {
    u64 number, time; /* time 0 when writing: now */
    String8 root, place, text;
    enum {
        Mail_Write, /* to be handed on when the session rests */
        Mail_Now,   /* at once: the user won't wait, or nobody says what it does. Also of one that is held already */
        Mail_Drop   /* taken back, if it wasn't handed on yet: the number alone counts */
    } kind;
} UserMsg;

/* for the agent's program: the mailbox that it alone reads, as long as it runs */
typedef struct {
    String8 id, mail;
    u64 at; /* read up to here */
    isize lock;
    Arena *arena;
    struct MailHeld *held; /* read, and not handed on: the first one first */
    u64 done[64];          /* the numbers handed on last: none of them comes twice */
    u32 done_count;
} Mailbox;
b32 Mailbox_Open(Mailbox *box, Arena *arena, AgentSession const *whose); /* what it names lives in `arena` */
b32 Mailbox_Whose(Mailbox *box, AgentSession const *whose); /* the session has another id, name or state now */
/* what is to be done next: hand on a message, or say that one was taken back (Mail_Drop). False: nothing, or what there
 * is waits till the session rests */
b32 Mailbox_Next(Mailbox *box, b32 rests, UserMsg *out);
void Mailbox_Close(Mailbox *box);

/* for the window: the sessions on that project, in it or around it, the last one started first */
u32 Sessions_List(Arena *arena, String8 root, AgentSession **out);
b32 Session_Write(String8 id, UserMsg m); /* false: it has ended, or the disk is full */

/* ---- an agent's question for a map that a window shows (lopan_desk.c, lopan_ask.c) ---- */

/* What is asked, and by whom. What isn't said is empty, or 0 */
typedef struct {
    String8 number;       /* the question's own */
    String8 reader, word; /* the agent's program (MapReader): its id, and what only it knows */
    String8 from;         /* what the agent calls itself */
    String8 session, title;
    String8 why;  /* its reason, for the user */
    String8 tool; /* maps, read, find, describe, inside */
    String8 place, tab, key, part, words, by;
    u32 page, nth, line; /* each from 1. nth: which of several cells with that key; line: where to go on, or the row */
} MapAsk;

/* What an answer is a part of, as checksums: which page or list, and all that it says now. The next part may be of another
 * state of it, and the two together would say what never was. 0 0: it is no part of anything */
typedef struct {
    u64 what, says;
} AskPart;

/* the window's: where questions for its map arrive */
typedef struct {
    u8 number[12];
    u64 key, ms; /* whose it is, and when it was written */
    b32 says;    /* it has something of the map in it */
} DeskAnswer;
typedef struct {
    Arena *arena; /* 0: it has none */
    String8 id;
    isize lock;
    DeskAnswer answers[32]; /* written, and maybe not fetched yet; the oldest first */
    u32 answer_count;
} Desk;
b32 Desk_Open(Desk *d);
void Desk_Close(Desk *d);
String8 Desk_Dir(Arena *arena);                    /* the folder where they arrive, to be watched */
b32 Desk_Next(Desk *d, Arena *arena, MapAsk *ask); /* one that waits, taken away; false: there is none */
/* who asks, as a number: the agent's program, and that in its session of now, to which a yes is given. Never 0 */
u64 Desk_Program(MapAsk const *ask);
u64 Desk_Key(MapAsk const *ask);
/* how: ok (the text is what was asked for), asked (the user has not answered), no, full (no room to ask them) */
b32 Desk_Answer(Desk *d, MapAsk const *ask, char const *how, AskPart part, String8 text);
/* answers nobody fetched are taken away: those that are old; with a key, all that say something of the map to that asker */
void Desk_Sweep(Desk *d, u64 key);
b32 Reader_Runs(String8 id); /* does the program run that asked? */

/* the agent's program: who it is, as long as it runs */
typedef struct {
    String8 id, word;
    isize lock;
} MapReader;
b32 Reader_Open(MapReader *r, Arena *arena);
void Reader_Close(MapReader *r);
String8 *Desks_List(Arena *arena, String8 own, u32 *count); /* the desks of windows that run. own: this program's id */
/* the question's number; empty: it could not be asked */
String8 Desk_Ask(Arena *arena, String8 desk, MapAsk const *ask);
b32 Desk_Took(String8 desk, String8 number); /* the window has taken it */
b32 Desk_Fetch(Arena *arena, String8 desk, String8 number, String8 *how, AskPart *part,
               String8 *text); /* false: not there yet */
void Desk_Withdraw(String8 desk, String8 number);

/* What a map says to such a question, as text: from the index as it is shown, and from the source's own pages (it may wait on
 * the network). Never more than ASK_BYTES and a last line, which says what is missing and how to go on. What the source hides
 * stays hidden */
#define ASK_BYTES 4096
#define ASK_ROWS  40
/* What an agent has seen of a map, to say what changed since it last asked (inside, by changes; ask_changes.c) */
typedef struct Seen Seen;
Seen *Seen_Make(Index *ix, String8 grain);
void Seen_Release(Seen *s);
/* The answer for the place `at`, which counts as seen from then on. source: what the map says of itself (Source_InSight, of
 * which only what the user looks at is there; Source_Files, whose directories have nothing of their own). from: 0, or the row
 * to go on at in the last answer */
void Seen_Changes(Seen *s, Index *ix, u32 at, String8 grain, u32 source, u32 from, Arena *arena, Out *o);
/* seen: what the one who asks has seen before; made here if it is their first question */
AskPart Ask_Map(Project *p, Index *ix, MapAsk const *ask, Seen **seen, Arena *arena, Out *o);

/* ---- settings (lopan_settings.c) ---- */

/* `key value` lines in the user's configuration directory; `cache` and
 * `state` say where those directories are, so every program loads them. */
void Settings_Load(void);
String8 Settings_Get(char const *key);            /* empty if not set */
b32 Settings_Set(char const *key, String8 value); /* empty: unset. Writes the file */
String8 Settings_Path(Arena *arena);
/* the file's text with one key set (empty: taken away), the rest byte for byte as it was */
String8 Settings_Edit(Arena *arena, String8 text, String8 key, String8 value);

/* ---- layers (lopan_layer.c, docs/layers.md) ---- */

/* Other things to see on the map, each a command that reads the index and
 * prints attributes and edges under its own name. */
typedef struct Layers Layers;
Layers *Layers_Load(Project *p); /* lang/layers beside lopan, then .lopan/layers in the project */
void Layers_Release(Layers *l);
u32 Layers_Count(Layers *l);
String8 Layers_Name(Layers *l, u32 i);
String8 Layers_Drawing(Layers *l, u32 i); /* tint, kind, mark or lines */
b32 Layers_Own(Layers *l, u32 i);         /* it came with lopan, not with the project */
/* say on the root which layers there are: `a . layer:<name> <drawing>` */
void Layers_List(Layers *l, Index *ix);
/* Run one (or take its kept answer) and add its records to the index; the
 * caller links. False, with a message, if there is no such layer or its
 * command failed. */
b32 Layers_Run(Layers *l, Project *p, Index *ix, String8 name, Out *message); /* Fetch, then Take */
b32 Layers_Fetch(Layers *l, Project *p, Index *ix, String8 name, Arena *arena, String8 *answer,
                 Out *message);                                                    /* slow; reads ix only */
b32 Layers_Take(Layers *l, Index *ix, String8 name, String8 answer, Out *message); /* quick; into ix */
b32 Layers_Has(Layers *l, String8 name);
/* Layers made for a window on another machine, beside its questions (lopan serve; docs/remote.md, layer) */
typedef struct Served Served;
Served *Served_Make(Project *p, b32 quiet); /* not quiet: for a command in a terminal */
void Served_Release(Served *s);             /* what is still running is ended */
b32 Served_Want(Served *s, String8 name, b32 on, b32 by_user, Out *why);
void Served_Stale(Served *s);                                /* all are made again at the next look */
b32 Served_Look(Served *s, Project *p, b32 project_changed); /* is there something new to send? */
void Served_Take(Served *s, Project *p, Index *ix); /* an index that was sent, to make them of; released later */
String8 Served_Warning(Served *s, Arena *arena, String8 *name); /* what is to be said of them, one at a time */
void Served_Into(Served *s, Index *ix);   /* which there are, and what those say that were asked for */
b32 Served_Owns(Served *s, String8 name); /* is it the name of one that was asked for? */
/* the layers that come with lopan: `lopan layer NAME`. False if NAME is not one. */
b32 Layer_Builtin(String8 name, Index *ix, Out *out);

/* ---- grouping (lopan_group.c) ---- */

/* Find the parts of directories and files with at least `min_children`
 * children from the edges between them, and write them as `group`
 * attributes. Returns how many groups. The index must be linked, and is
 * not changed. */
u32 Group_Auto(Index *ix, u32 min_children, Out *o);

/* ---- later stages ---- */

/* a box for every node. Boxes from before (those of `prev` when given,
 * else those already on the nodes) are kept: what was there stays where
 * it was and only what is new is placed. */
/* Lines longer than a piece of code is wide: cut at LOPAN_WRAP columns
 * (the rest on a card), wrapped there onto more rows, or shown whole (the
 * box as wide as its widest line, up to LOPAN_FULL; longer ones, a line of
 * minified JSON, wrapped at that). The setting `lines`; whole when not set. */
#define LOPAN_WRAP 100
#define LOPAN_FULL 300 /* real code rarely goes past it; what does (minified, data) wraps there */
typedef enum {
    Lines_Cut,
    Lines_Wrap,
    Lines_Full
} LongLines;
LongLines Lines_Parse(String8 s); /* cut, wrap, full; anything else: full */
void Lay_Run(Index *ix, Index *prev, LongLines lines);
void Label_Jobs(Index *ix, String8 kind, Out *o); /* kind "" = all */
/* Ask a labeller for the labels that are missing: files, then directories.
 * `command` is run by sh with the jobs on stdin and answers with `l`
 * records; "head" is the labeller built in. Returns how many were added
 * (they are in the index, linked). */
u32 Label_Run(Index *ix, String8 command, String8 cwd, b32 quiet);
/* `proj` may be 0: the page then has no colours for the code. False: a project elsewhere didn't send all its
 * texts, and what is in `o` is no page */
b32 Html_Write(Index *ix, String8 root, Project *proj, Out *o);

#endif /* LOPAN_H */
