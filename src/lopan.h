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
 *           inside a file comes from lopan-code's frontends, one per
 *           language; nothing in src/ knows a language
 *   label   an outside tool (an LLM) names the regions: `lopan jobs` says
 *           what needs a label, the tool answers with `l` records
 *   layout  every node gets a box; children are inside their parent
 *   html    the boxes, labels, edges and source text as one page to pan
 *           and zoom
 *
 * Modules, lowest first:
 *
 *   lopan_index   the in-memory index, reading and writing the format
 *   lopan_wire    questions and answers over a pipe (docs/remote.md)
 *   lopan_remote  a project, asked of whoever has it: lopan-code for a
 *                 folder of code, here or on another machine, or a
 *                 program that draws a map of its own
 *   lopan_group   the parts of a flat directory or a long file, from its edges
 *   lopan_layout  boxes: leaves sized by their text, containers packed
 *                 by the edges between their children
 *   lopan_label   label jobs
 *   lopan_page    a page of a node read in the editor: lines, cells, the cursor, selections
 *   lopan_html    the viewer page
 */

#include "lopan_index.h"
#include "lopan_table.h"
#include "lopan_wire.h"

/* ---- a project, asked of whoever has it (lopan_remote.c) ---- */

typedef struct Project Project;

/* The way to a source while it is being opened: there is no project yet by which another thread could end it
 * (Proj_InterruptOpening). It is the caller's, one for each that is opened at the same time, and all 0 before */
typedef struct {
    OS_Proc proc;
    i32 set, unwanted; /* atomically */
} ProjOpening;

/* A project on another machine (docs/remote.md): lopan runs there
 * (`lopan serve`), on the remote `name`. The settings say how it is
 * reached (remote.NAME: `ssh host`, `tssh host`, `docker exec -i box`;
 * else `ssh NAME`) and where lopan is there (remote.NAME.lopan; else on
 * its PATH). Everything below works on it as on a local one; Proj_Root is
 * a directory of this machine's own for it (its saved layout and labels).
 * 0 if it could not be opened: *error. `opening`: by which it can be ended meanwhile; 0: nobody will. */
Project *Proj_OpenRemote(String8 with, String8 host, String8 dir, String8 grain, u32 flags, ProjOpening *opening,
                         Arena *arena, String8 *error);
/* A directory of this machine through the same questions: what a window sees of it is what it sees of one elsewhere. They
 * are answered by a `lopan-code serve` started for it, or, where Code_InHere is set, in this program, by a call */
extern CodeByCall const *Code_InHere;
Project *Proj_OpenHere(String8 dir, String8 grain, u32 flags, ProjOpening *opening, Arena *arena, String8 *error);
/* its index, those records of it that `what` names (Idx_Nodes and so on), written into o as it comes */
b32 Proj_Print(String8 dir, String8 grain, u32 what, Out *o, Arena *arena, String8 *error);
/* `name:path` (`host:path`, `user@host:path`): true, with the name and the
 * directory there (either may be 0) */
b32 Proj_PlaceIsRemote(String8 place, String8 *with, String8 *host, String8 *dir);
/* the same place as people read it: `./program (mapper)`; whole: its path as given, else the last part */
String8 Proj_PlaceSaid(Arena *arena, String8 place, b32 whole);
String8 Proj_With(Arena *arena, String8 place); /* the program that draws it; empty: lopan itself */
String8 Proj_RemoteSetting(Arena *arena, String8 name, char const *what); /* remote.NAME[.WHAT] */
/* the command that leads there, for the shell: remote.NAME, else ssh, which with never_asks asks for no password. Empty: that is no
 * name for a machine */
String8 Proj_RemoteWay(Arena *arena, String8 name, b32 never_asks);
String8 Sh_Quoted(Arena *arena, String8 text); /* as one word for the shell, whatever is in it */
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
String8 Proj_SourceProgram(Arena *arena,
                           String8 with); /* what is run for it: by the settings (source.NAME), else as it is */
b32 Proj_FilesHere(Project *p);           /* its files are under Proj_Root on this machine, whoever answers for them */
/* the folders of this machine that it belongs to, a line each: its own, or those its source names (docs/remote.md) */
String8 Proj_Folders(Project *p);
/* The map as it is known on the machine it is on, by its lopan-agent: its root there, or a name that stays the same (key); whose
 * folders they are; and whether it is of files there. False: that is this machine */
b32 Proj_There(Project *p, Arena *arena, String8 *key, String8 *folders, b32 *files);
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
    Source_Halts = 1 << 12, /* what it shows can be made to stand still while the window is paused (can-halt) */
    Source_HaltAsks =
        1 << 13, /* and others may be waiting for it: the user is told before the first time (can-halt:ask) */
    Source_Move = 1 << 8,
    Source_Rename = 1 << 9,
    Source_Remove = 1 << 10,
    Source_New = 1 << 11,
    Source_EditMany =
        1 << 14, /* several file operations (put, del, mkdir, rmdir) can be one edit, done whole or not at all */
    Source_Is = 1 << 15, /* it says what a node stands for outside the map (is), for links to another: lopan_links.h */
    Source_Where = 1 << 16, /* and which of its nodes an address is (where) */
    Source_Edits = Source_Move | Source_Rename | Source_Remove | Source_New,
};
u32 Proj_Source(Project *p); /* Source_...; 0 for a project on this disk */
/* what can be done with its map: Source_Files and Source_Edits of it. Lopan asks this, and never what the map is of */
u32 Proj_Can(Project *p);
/* what kind of project it is, for what the window may leave out: paused,
 * the first two need no looks at all, the third must still be told the view */
typedef enum {
    Proj_Whole,   /* elsewhere, sending the whole map (lopan serve) */
    Proj_InSight, /* elsewhere, building only what is in sight (flag in-sight) */
} ProjKind;
ProjKind Proj_Kind(Project *p);
/* an in-sight source paused (on) or going on: it answers from its state as
 * it was, so what the view opens still comes. halt: what it shows is to stand
 * still for as long, if it can (Source_Halts). It waits on the network */
void Proj_Pause(Project *p, b32 on, b32 halt);
b32 Proj_Halting(Project *p); /* paused so: it has to be asked again and again, or it lets go */
/* How that stands, as it said last: `halted`, or why not; empty: not asked for, or not said yet. `halted` also unasked, when
 * something happened that the user wanted to be told of: *why, and where (a node's id), empty if it isn't said.
 * *leaving: it was let go, and hasn't said yet that it goes on */
String8 Proj_HaltSaid(Project *p, String8 *why, String8 *place, b32 *leaving);
/* A pause with a halt is over, and the source is busy with an answer (a big one takes seconds): told so at once, ahead of the
 * worker's next question. From any thread. False: nothing is waited for; Proj_Pause says it then */
b32 Proj_GoOnNow(Project *p);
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
/* the same for one still being opened, from any thread; also if its source has not been started yet */
void Proj_InterruptOpening(ProjOpening *opening);
b32 Proj_Gone(Project *p);           /* a project elsewhere whose connection has ended */
u64 Proj_WaitedMs(Project *p);       /* how long it has owed an answer; 0: it owes none. From any thread */
String8 Proj_RemoteHost(Project *p); /* the machine it is on; empty: this one */
/* a project elsewhere: its connection ended now, from any thread, so a
 * question waiting on it returns; nothing for one on this disk */
void Proj_Interrupt(Project *p);
/* is its files' writer a lopan of ours, on this machine? Then an edit under way is waited for, however long: ended in the middle it
 * would leave half of the files written, and nobody who knows which */
b32 Proj_WrittenHere(Project *p);
/* A question that lopan_remote.c doesn't ask itself, and how it went. Not waited for longer than `ms` (0: as long as it takes)
 * until the answer begins: one that comes later is dropped, before the answer to whatever is asked next */
typedef enum {
    Asked_Yes,  /* *answer */
    Asked_No,   /* refused: *answer says why */
    Asked_Late, /* no answer in time */
    Asked_Gone, /* the connection is */
} AskResult;
AskResult Proj_Ask(Project *p, Arena *arena, char const *word, String8 body, u32 ms, String8 *answer);
/* A program that is no project's: started, asked this one thing after `hello`, and ended, all within `ms` and the moment it
 * takes to end. Asked_No, too, if it speaks another protocol; Asked_Gone: it is no source. From any thread */
AskResult Proj_AskUnopened(String8 program, char const *word, String8 body, u32 ms, Arena *arena, String8 *answer);
void Proj_Close(Project *p); /* stops what it keeps running, frees it */
void Proj_Touch(Project *p); /* the next refresh looks, whatever the watch says */
/* look at the disk again; true if anything changed. Only changed files
 * are read and given to their plugin. */
b32 Proj_Refresh(Project *p);
/* the whole index, from memory, into an empty one */
/* a new index with Proj_Index in it. now: the last one it gave, if it is still there: only what changed since is asked for */
Index *Proj_IndexNew(Project *p, Index *now);
void Proj_Index(Project *p, Index *ix);
/* the same for who wants it once: given away, not copied. layers: it says which there are. To be released */
Index *Proj_TakeIndex(Project *p, b32 layers);
/* a layer that a source says can be asked for (layer-ask:NAME) is wanted from now on, by the user, or not any more: what it
 * says comes with a later look. False, and why, if it is refused */
b32 Proj_LayerWant(Project *p, String8 name, b32 on, Arena *arena, String8 *why);
/* the names of the layers it would make, a line each */
String8 Proj_LayersAsked(Project *p, Arena *arena);
/* The same, and waited for: true once the next index has it. by_user: a person asked for it; only then a project's own is
 * run. What there is to say of it goes into message. now: as for Proj_IndexNew, or 0 */
b32 Proj_LayerGet(Project *p, Index *now, String8 name, b32 by_user, Out *message);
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
String8 Proj_Text(Project *p, String8 path); /* a file's text; empty if none */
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
/* what of a file differs from the last commit, copied into `arena` */
ProjHunk *Proj_Hunks(Project *p, Arena *arena, String8 path, u32 *count);
u64 Proj_LastMs(Project *p);     /* what the last refresh cost */
u32 Proj_LastParsed(Project *p); /* and how many files went to a plugin */

/* ---- editing (docs/edit.md) ---- */

/* Do one operation (a line of tab-separated fields) on the project's
 * files. On success the operations
 * that undo it exactly are added to `undo`, and the id of what was made or
 * moved to `now`; else `message` says why not. If it failed half way and
 * could not be put back, `undo` has what undoes the part that stays done:
 * a file's text may be nowhere else by then. On success `message` may
 * say what else was written (imports that followed a move). The caller
 * refreshes. */
b32 Edit_Apply(Project *p, String8 op, Out *undo, Out *message, Out *now);

/* ---- the inbox (lopan_inbox.c, docs/inbox.md) ---- */

/* Messages from other programs (an agent, a test run) to whoever has the
 * map of a project open: one file per project, appended to. */
typedef struct {
    String8 kind;              /* say, prompt or focus */
    u64 time;                  /* seconds since 1970; 0 when appending: now */
    String8 from, place, text; /* place: a node id, path:line or path; may be empty; several: a line each */
    String8 session;           /* of which of the sender's sessions, by its id; empty: not known */
    u64 number;                /* of the message that this one answers; 0: none */
    u64 end;                   /* read: where it ends, for who doesn't take them all at once */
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

#define INBOX_PLACES 32 /* so many one message may name */
b32 Inbox_Append(String8 root, InboxMsg m);
b32 Inbox_Exists(String8 dir); /* a window has (had) this project, or one above it, open */
String8 Inbox_Root(Arena *arena,
                   String8 dir); /* and which: that directory, whose places messages name; empty if none */
/* what was added since *offset (which moves on): whole lines only. An offset
 * counts from the first message there ever was: it holds when the file is cut */
u32 Inbox_Read(Arena *arena, String8 path, u64 *offset, InboxMsg **out);
/* the same; cut: some of it went before it was read */
u32 Inbox_News(Arena *arena, String8 path, u64 *offset, InboxMsg **out, b32 *cut);
u64 Inbox_End(String8 path);   /* where to start reading so as to see only what comes */
void Inbox_Open(String8 path); /* a window reads it: writers from a directory inside the project find it */

/* ---- writing to one agent's session (lopan_session.c) ---- */

/* a session that is open */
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
    b32 not_set_up; /* it could, were lopan's hooks set up for it (or its flag given): then `takes` is false */
    /* It was open before lopan was set up for it: it answers, and has none of lopan's tools until it is started again. Said only
     * where that is certain (on Linux) */
    b32 no_tools;
    b32 stays; /* its mailbox is read by one program after another, as long as the agent itself runs (Mailbox_Stay) */
    b32 takes; /* the user can write to it; and the agent's own process (0: not known) */
    u32 pid;
    enum {
        Session_Can,
        Session_TakesNone,  /* nothing was found that hands a message on to that agent */
        Session_NotSetUp,   /* Claude Code, without the hook that hands a message on */
        Session_OtherLopan, /* its lopan-agent is of another version, and reads its mail otherwise */
        Session_Older /* ... of before 0.11, which knows no mailbox: only where it works is known. Its id is none (Sessions_Older) */
    } can;
    b32 belongs, last; /* for the map it is listed for: it works there; it was written to from there before */
    /* of another machine than this window's: what that is called. away: the line to it is gone, and this is what was known */
    String8 machine;
    b32 away;
    b32 has_files; /* the map is of files on its machine: it needs nobody's leave to read them */
    /* for the window: where it works, as it is shown; and why it can't be written to, in the user's language. Empty: it can */
    String8 folder, why_not;
} AgentSession;

/* what the user wrote to it. `number`: the window's own, by which it knows the answer again; `root`: the project it shows,
 * to whose inbox the answer goes, and which the place is of */
typedef struct {
    u64 number, time; /* time 0 when writing: now */
    String8 root, place, text;
    /* for a map whose files are not in a folder here: the desk of the window that shows it, by which the agent can ask it
     * (lopan_desk.c); "-" if it has none. Empty: `root` is the folder, and places are places in it */
    String8 desk;
    /* The user lets the session it is written to read that map: with this the agent shows that it is that session. The
     * window made it up (Desk_Word), for this message alone. Empty: they don't */
    String8 pass;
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
    u64 started; /* one that stays: when its first reader began, whatever the later ones say; else 0 */
    String8
        done_file; /* the numbers handed on are kept there: for who looks what waits, and who reads one that stays next */
    String8 gone; /* one that stays: those there were */
} Mailbox;
b32 Mailbox_Open(Mailbox *box, Arena *arena, AgentSession const *whose); /* what it names lives in `arena` */
/* The same for an agent whose hook waits for one message and ends with it: the mailbox is always the same for `whose->pid`, and
 * is left (Mailbox_Leave) for the next to go on with. False: another reads it */
b32 Mailbox_Stay(Mailbox *box, Arena *arena, AgentSession const *whose);
void Mailbox_Leave(Mailbox *box);
u64 Mailbox_Last(Mailbox const *box, u64 *rested); /* the last number handed on, and what was said with it; 0: none */
b32 Mailbox_Whose(Mailbox *box, AgentSession const *whose); /* the session has another id, name or state now */
/* what is to be done next: hand on a message, or say that one was taken back (Mail_Drop). False: nothing, or what there
 * is waits till the session rests */
b32 Mailbox_Next(Mailbox *box, b32 rests, UserMsg *out);
void Mailbox_Handed(Mailbox *box, u64 number, u64 rested); /* or taken back */
void Mailbox_Close(Mailbox *box);

/* a message that is, or was, in a mailbox: by its number, which only its window gave */
b32 Mail_Find(Arena *arena, String8 box, u64 number, UserMsg *out);
/* what a mailbox holds that was written from the map of that root, and is not handed on yet; the first one first */
u32 Mail_Waiting(Arena *arena, String8 box, String8 root, UserMsg **out);
String8 Mailbox_Of(Arena *arena, String8 session); /* the mailbox of a session, by the agent's number; empty: none */
String8 Session_Number(Arena *arena, String8 id);  /* and that number, by the mailbox */
/* the session last written to from the map of that root, by its number: kept with the mailboxes, never in a project */
String8 Session_Last(Arena *arena, String8 root);
void Session_SetLast(String8 root, String8 session);

/* for the window: all sessions that run, those first that belong to its map. That only orders them: none is ever chosen
 * for the user */
typedef struct {
    String8
        folders; /* the map's, whole paths on this machine, a line each: who works in one, or around it, belongs to it */
    String8 last; /* the session last written to from this map */
} SessionsOf;
#define SESSIONS_MOST 64
/* Is that a session of Claude Code that was open when lopan was set up? Its hooks came with the change of the settings, its
 * tools only come with a new start. Its process is then older than its mailbox, and no `lopan-agent mcp` runs under it, nor
 * one that can't be told whose it is. `now`: seconds since 1970 */
b32 Session_HasNoTools(AgentSession const *s, OS_Program const *claude, u32 claudes, OS_Program const *mcp, u32 mcps,
                       u64 now);
u32 Sessions_List(Arena *arena, SessionsOf const *map, AgentSession **out,
                  u32 *left_out); /* left_out: more than that */
/* those whose lopan-agent is too old to say that they run: found among the user's programs, where that can be done. After
 * the `count` that there is room for in `list` already; how many there are then */
u32 Sessions_Older(Arena *arena, AgentSession *list, u32 count, u32 most);
/* Claude Code, for who shows how it is connected. Is it there, and has setup been run (as of now: the hook that waits)?
 * Stale: it has, but the lopan-agent that the hook names is gone, or too old to wait: no message would ever arrive */
typedef enum {
    Claude_None,
    Claude_NotSetUp,
    Claude_SetUp,
    Claude_Stale
} ClaudeThere;
/* Can this lopan-agent (a path, or a word to be looked up in PATH) wait for the user's messages? It is asked for its version,
 * once for each file. For one thread: it remembers the last answer */
b32 Agent_KnowsWait(String8 program);
ClaudeThere Claude_There(void);
/* Does an agent run in that folder, or under it? Those that can be written to are known on every system; that Claude Code runs and
 * isn't connected can be seen on Linux alone, elsewhere it can't be told. For who shows it, about once a second: it goes
 * through the user's programs, if none is connected */
typedef enum {
    Agent_None,
    Agent_CantTell,
    Agent_Runs,
    Agent_Connected
} AgentThere;
AgentThere Agent_RunsIn(String8 folder);
b32 Session_Open(String8 id);             /* does that mailbox stand, and can this lopan write to it? */
b32 Session_Write(String8 id, UserMsg m); /* false: it has ended, or the disk is full */

/* ---- an agent's question for a map that a window shows (lopan_desk.c, lopan_ask.c) ---- */

/* What is asked, and by whom. What isn't said is empty, or 0 */
typedef struct {
    String8 number;       /* the question's own */
    String8 reader, word; /* the agent's program (MapReader): its id, and what only it knows */
    String8 from;         /* what the agent calls itself */
    String8 session, title;
    String8 pass; /* of a message it was given from that map (UserMsg) */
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
/* the desk of that id again, after a lost connection; whoever has it still is told to end. False: it could not be had */
b32 Desk_OpenAgain(Desk *d, String8 id);
b32 Desk_Wanted(String8 id); /* does another want it so? */
/* a question as it lies there, and as it crosses to the window. The number isn't in it. False: it is none */
String8 Ask_Write(Arena *arena, MapAsk const *ask);
b32 Ask_Read(Arena *arena, String8 text, MapAsk *ask);
void Desk_Close(Desk *d);
String8 Desk_Dir(Arena *arena);                    /* the folder where they arrive, to be watched */
String8 Desk_Word(Arena *arena);                   /* a word made up, another one each time */
b32 Desk_Next(Desk *d, Arena *arena, MapAsk *ask); /* one that waits, taken away; false: there is none */
/* who asks, as a number: the agent's program, and that in its session of now, to which a yes is given. Never 0 */
u64 Desk_Program(MapAsk const *ask);
u64 Desk_Key(MapAsk const *ask);
/* how: ok (the text is what was asked for), asked (the user has not answered), no, full (no room to ask them) */
b32 Desk_Answer(Desk *d, MapAsk const *ask, char const *how, AskPart part, String8 text);
/* answers nobody fetched are taken away: those that are old; with a key, all that say something of the map to that asker */
void Desk_Sweep(Desk *d, u64 key);
b32 Reader_Runs(String8 id); /* does the program run that asked? */
b32 Desk_Stands(String8 id); /* does the window still show that map? */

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

/* ---- the window's way to lopan-agent (lopan_agents.c, docs/agents-wire.md) ---- */

/* the way to the lopan-agent of one machine, by which the window hears of the agents there and writes to them */
typedef struct AgentWay AgentWay;
typedef enum {
    Way_Off, /* the settings want none, or no map is open yet */
    Way_Starting,
    Way_On,
    Way_Gone,  /* there was a line, or almost: it is tried again */
    Way_None,  /* no lopan-agent there */
    Way_Older, /* one that doesn't speak this protocol yet */
    Way_Newer, /* or no more */
    Way_Login  /* ssh lets nobody in without asking */
} WayState;

/* the map it is open for */
typedef struct {
    String8 key;     /* its root, or for a map of something else a name that stays the same */
    String8 folders; /* whose sessions stand first, a line each */
    String8 desk;    /* empty: no agent has to ask for it; `new`; or the id of the desk it had */
    b32 files;       /* it is of files on that machine */
} WayMap;

/* a message from this map that no session has been given yet */
typedef struct {
    String8 session, place, text;
    u64 number, time;
} WayWait;

/* how it is with Claude Code there: the words of `here` */
typedef struct {
    String8 setup, runs, state_dir, claude_dir, word;
    b32 copilot;
} WayHere;

typedef enum {
    News_On,       /* there is a line now */
    News_Off,      /* there is none: Way_State says why */
    News_Cut,      /* messages were cut away before this window had them */
    News_Msg,      /* msg */
    News_Sessions, /* sessions, count, left_out: all there are */
    News_Waiting,  /* waits, count: all there are */
    News_Refused,  /* the message msg.number was not taken; text: ended, full */
    News_Setup,    /* text: which agent; exit */
    News_Here,     /* here */
    News_Gone,     /* text: the asker that ended */
    News_Ask       /* an agent's question: its number, and as it was written */
} NewsKind;

typedef struct AgentNews {
    struct AgentNews *next;
    NewsKind kind;
    InboxMsg msg;
    AgentSession *sessions;
    WayWait *waits;
    u32 count, left_out;
    i32 exit;
    WayHere here;
    String8 question, text;
} AgentNews;

AgentWay *Way_Make(String8 host);       /* a name in the settings (remote.NAME); empty: this computer */
void Way_Close(AgentWay *w, b32 waits); /* waits: until its other end has ended, else that ends by itself */
/* True: it is the one it was open for already, and goes on where it was */
b32 Way_Open(AgentWay *w, WayMap const *map); /* from now on for this map. It is started if it doesn't run */
AgentNews *Way_Step(AgentWay *w,
                    Arena *arena); /* what is new, in order; it never waits. To be called again and again */
void Way_Again(AgentWay *w);       /* tried again now, by the settings as they are */
/* kind: write, now, drop. Kept until it is there, also over a lost line. False: there is no map */
b32 Way_Write(AgentWay *w, String8 session, u64 number, char const *kind, String8 place, String8 text, String8 pass);
void Way_Answer(AgentWay *w, String8 question, char const *how, AskPart part, String8 text);
void Way_Forget(AgentWay *w, String8 reader);
void Way_Readers(AgentWay *w, String8 readers); /* the askers known here, a line each: told with the next connection */
void Way_AskHere(AgentWay *w);
b32 Way_Setup(AgentWay *w, String8 agent, b32 dry); /* only by the user's click. False: there is no line */
void Way_Look(AgentWay *w); /* look at everything now: what there is by then has come once Way_Looked. For a script */
b32 Way_Looked(AgentWay const *w);          /* ... or there is no line */
void Way_Older_Too(AgentWay *w, b32 older); /* sessions of an older lopan are looked for */
WayState Way_State(AgentWay const *w);
String8 Way_Host(AgentWay const *w);
String8 Way_Machine(AgentWay const *w); /* its own name, else as the settings call it */
String8 Way_Id(AgentWay const *w);
String8 Way_Version(AgentWay const *w); /* empty: it never answered */
String8
Way_Why(AgentWay const *w); /* why there is no line, in the words of the command that leads there: its last one */
String8 Way_Key(AgentWay const *w); /* of the map it is open for: whose inbox it reads */
String8 Way_Desk(AgentWay const *w);
b32 Way_Same(AgentWay const *a, AgentWay const *b); /* do both lead to the same machine? */
i32 Way_Fd(AgentWay const *w);                      /* to be woken by; -1: there is none */
u64 Way_NextMs(AgentWay const *w);                  /* when it tries again (OS_NowMs); 0: not by itself */
String8 Way_Beside(Arena *arena, String8 lopan);

/* ---- layers (lopan_layer.c, docs/layers.md) ---- */

/* Other things to see on the map, each a command that reads the index and
 * prints attributes and edges under its own name. */
Layers *
Layers_Load(Project *p); /* those of lang/layers that go by the index alone; none for a map that is not of files */
void Layers_Release(Layers *l);
u32 Layers_Count(Layers *l);
String8 Layers_Name(Layers *l, u32 i);
String8 Layers_Drawing(Layers *l, u32 i); /* tint, kind, mark or lines */
/* say on the root which layers there are: `a . layer:<name> <drawing>` */
void Layers_List(Layers *l, Index *ix);
/* Run one (or take its kept answer) and add its records to the index; the
 * caller links. False, with a message, if there is no such layer or its
 * command failed. */
b32 Layers_Run(Layers *l, Index *ix, String8 name, Out *message); /* Fetch, then Take */
b32 Layers_Fetch(Layers *l, Index *ix, String8 name, Arena *arena, String8 *answer,
                 Out *message);                                                    /* slow; reads ix only */
b32 Layers_Take(Layers *l, Index *ix, String8 name, String8 answer, Out *message); /* quick; into ix */
b32 Layers_Has(Layers *l, String8 name);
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
/* how such lines are drawn: the setting `lines` */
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
