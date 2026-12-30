#include <time.h>
#include "view.h"
#include "lopan_ring.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

/*
 * How the map is drawn.
 *
 * Every node has a box in map units (one character cell; a line is two
 * high). The camera is a scale and an offset. Walking down from the root:
 *
 *   a container big enough on screen is "open": its children are drawn,
 *   and its name sits in its title strip
 *   a closed container is one box with its name in the middle
 *   a leaf shows its text: as grey bars while a line is under 9 px, as
 *   the real code above that
 *
 * The selection is an overlay and never moves anything: the rest is
 * veiled, and lines run from the selection to what it depends on (warm)
 * and what depends on it (cool). A far or closed target is drawn as the
 * nearest region that is on screen, so a hundred lines to its parts become
 * one line to it.
 *
 * This file holds the View: its camera, selection, files' text, and what
 * a new index does to it. Its other parts are included into it, each from
 * where what it uses is above:
 *
 *   view_tilt     the map seen at a slant (3D)
 *   view_mini     the minimap, and the round buttons by it
 *   view_ring     the map as a ring
 *   view_map      the map: boxes, names, text, at every zoom
 *   view_change   the marks of a change on a box: colour, frame, sign
 *   view_layers   layers on the map, and how each is painted
 *   view_focus    the selection: its lines, the way between two places
 *   view_panels   search, info, lines and layers, the small map, help, settings
 *   view_stats    a source's stats card
 *   view_editor   the window to read and change what is selected, with
 *                 its tabs (_tabs), its text (_text), what is looked for in it
 *                 (_find), the ground its cells stand on (_tint), its
 *                 cells (_cell), its panel's parts (_parts), the
 *                 panel beside it (_panel) and view_pager, which turns its
 *                 pages (a page is lopan_page's)
 *   view_history  the way back through the places the reader was at
 *   view_lists    the log of changes, pins, the lists of pins and places
 *   view_menu     the right-click menu, and View_Draw: the frame, in order
 *   view_edit     what is under the pointer, moving a place by hand
 *   view_input    the mouse and keys
 */

#define NONE           NODE_NONE
#define OPEN_PX        150.0 /* a container this big on screen shows its children */
#define TEXT_PX        9.0   /* text is drawn when a line is this high */
#define READ_PX        12.0  /* ... and read without leaning in when it is this high */
#define MAX_HOT        512
#define MAX_LINKS      900
#define MAX_HITS       12
#define FIND_MAX       8   /* of what a source has beside them (view_find.c) */
#define MAX_REL        12  /* places listed on each side of the panel, until it is unfolded */
#define MAX_SHOWN      400 /* and once it is */
#define PANELS_BUTTON  30  /* the corner button that puts every panel away: big enough for a finger */
#define LEFT_W         360 /* the search box, the follow log and the panel of the selection */
#define LAYERS_W       196 /* the lines and layers, at the window's right edge */
#define STATS_W        250 /* what a source counts, left of them */
#define MAX_HISTORY    64
#define MAX_STRONG     36  /* lines of a selection drawn in full, each side */
#define MAX_FAINT      400 /* and faintly */
#define FLY_SECONDS    0.42
#define GLOW_SECONDS   14.0
#define LEGEND_SECONDS 60.0 /* a kind is in the legend while it lit something this recently */

/* The kinds of change a source elsewhere can say a node had (docs/remote.md:
 * node ID KIND), each in a colour of its own and lit for a time of its own.
 * A change lopan sees for itself (a file saved) is plain. */
typedef enum {
    Change_Plain,
    Change_New,     /* something came here */
    Change_Removed, /* something went away from here */
    Change_Written, /* changed in place: as plain */
    Change_Busy,    /* busy, with nothing new to see: no change for follow or c */
    Change_Grew,
    Change_Shrank,
    Change_Count
} ChangeKind;

static char const *const change_words[Change_Count] = {
    "plain", "new", "removed", "written", "busy", "grew", "shrank"
};

internal ChangeKind change_kind(String8 word) {
    for (u32 k = 1; k < Change_Count; k++)
        if (Str8Match(word, Str8C(change_words[k])))
            return (ChangeKind)k;
    return Change_Plain; /* a word it doesn't know: a change */
}

/* how long a change of this kind stays lit: busy while it is said again and
 * again, then only a moment; a size, long enough to see which way it goes */
internal f64 change_seconds(u8 kind) {
    return kind == Change_Busy ? 2.0 : (kind == Change_Grew || kind == Change_Shrank) ? 30.0 : GLOW_SECONDS;
}
#define BLINK_ON      0.55 /* of every second a caret is there, and so is the dot of a session that works */
#define FLASH_SECONDS 1.6  /* a use gone to is lit this long */

#define CORNER 0 /* how round a card, a button and a message are: square */

typedef struct {
    f64 x, y, w, h;
} Box64;
/* a file's text as the view draws it (file_text) */
typedef struct {
    String8 text;
    u32 *line_at; /* where each line starts */
    u32 lines;
    Paint *paints;
    u32 paint_count;
    ProjHunk *hunks; /* what differs from the last commit */
    u32 hunk_count;
    u32 *row_at, *row_at_full; /* rows before each line, wrapped (file_rows) */
    b32 stale;                 /* what the file was: shown till it comes again (a project elsewhere) */
    b32 carried;               /* taken over from the index before: made anew from the project at the first
                                * frame it can be asked (texts_carried) */
    b32 old;                   /* ... and it may be another by now: this is what it was, shown until that is known */
} FileText;
typedef struct {
    u32 node, count, type;
    b32 far;
} Rel; /* far: reached through others, not directly (the a key) */
typedef struct {
    f64 s, cx, cy; /* the scale, and what is in the middle of the window */
    b32 ring;      /* it is on the ring, not on the map (view_ring.c) */
} Camera;

/* the map as a ring (view_ring.c) */
typedef struct {
    u32 from, to, count;
} RingTie; /* all links between two files, one way */
Slice(RingTieSlice, RingTie);
/* the picture held of them (Gfx.hold): which part of the ring it is, at what size, and what it was drawn with */
typedef struct {
    f64 k; /* pixels for a unit of the ring; 0: there is none */
    f64 x0, y0, x1, y1;
    u64 of;   /* all that it was drawn from, as a number */
    u32 lost; /* Gfx.held_lost */
    PictureNo no;
} RingHeld;
/* the links of the map being gathered, a part in each frame */
typedef struct {
    u32 doing;          /* Gather_* */
    u32 of;             /* RingView.laid_no */
    u64 types;          /* of these types of line */
    u32 next;           /* the edge to go on with */
    RingTieSlice table; /* by both ends; its count is a power of two */
    u32 used;
} RingGather;
typedef struct {
    b32 asked; /* the button is down */
    b32 on;    /* and so it is: the camera is the ring's, and the pointer on it. (Tilted, the map lies flat first) */
    f32 shape; /* what is drawn: 0 the map, 1 the ring, or what is between them */
    f32 from;
    f64 t0;
    b32 turning;
    b32 go;       /* once the map is back, on to the selection */
    Camera other; /* the camera of the one that isn't shown */
    b32 has_other, other_fitted;
    Ring laid;   /* in ix_arena, when first asked for; empty: it isn't laid */
    u32 laid_no; /* counts how often it was */
    u32 seen;    /* how many pieces the last frame drew */
    /* the links behind the selection's, and what they were gathered for */
    Arena *arena;
    RingTieSlice haze, haze_buf[2];
    usize haze_end; /* of these, in the arena: behind it is what gather needs */
    u32 haze_no;    /* counts how often they were others */
    RingGather gather;
    u32 haze_all;
    RingHeld held;
    f64 last_k;  /* RingSight.k of the frame before */
    b32 scaling; /* it was another then: fingers pinch, the wheel turns */
    u32 haze_of; /* laid_no */
    u64 haze_types;
} RingView;

enum {
    Log_Change,
    Log_Say,
    Log_Prompt,
    Log_Act
}; /* Act: what an agent is doing (reading, searching, running), one line */
enum {
    Prompt_Search,
    Prompt_Rename,
    Prompt_NewFile,
    Prompt_Setting,
    Prompt_Note
};
enum {
    Hot_Node = 1,
    Hot_Rel, /* a row of used by / depends on: the link to that place, taken */
    Hot_Layer,
    Hot_Hit,
    Hot_Panel,
    Hot_Mini,
    Hot_Search,
    Hot_Button,
    Hot_Grain,
    Hot_VLayer,
    Hot_Setting,
    Hot_Menu,
    Hot_Fold,
    Hot_MiniSize,
    Hot_Hist,
    Hot_Pin,
    Hot_PinDel,
    Hot_Log,
    Hot_Use,
    Hot_Arrow,
    Hot_InfoFold,
    Hot_LogFold,
    Hot_LogMore,      /* a long message, or what else was said with it: shown whole, or no more */
    Hot_LogLink,      /* a name in a message that is a place on the map */
    Hot_ChatMenu,     /* the name over the log: which session to write to */
    Hot_ChatPick,     /* one of them; past the last: none */
    Hot_ChatLine,     /* the line to write in */
    Hot_ChatAbout,    /* the x by what goes along */
    Hot_ChatReads,    /* whether that session may read this map */
    Hot_ChatDrop,     /* a message that waits: taken back */
    Hot_ChatBack,     /* ... its words put back into the line */
    Hot_Start,        /* a button of the card for the first minute (StartDo_*) */
    Hot_StartIdea,    /* something one could ask, into the line */
    Hot_LinkFolder,   /* a row under the note at the foot: which folder it is */
    Hot_ChatNow,      /* ... sent all the same */
    Hot_ReaderAnswer, /* may an agent read this map: Allow, No */
    Hot_ReaderSign,   /* one that may, or may not: ended, or asked about again */
    Hot_Halt,         /* may the program be held while the window is paused: yes (1), no (0) */
    Hot_More,
    Hot_InfoBar,
    Hot_HelpBar,
    Hot_Split,
    Hot_LogStep,
    Hot_LogBar,
    Hot_LogNewest, /* over its lower edge: the way to the newest */
    Hot_Panels,
    Hot_Turn,
    Hot_Tilt,
    Hot_Ring,
    Hot_InfoTurn,
    Hot_StatFold,
    Hot_Stat,
    Hot_Kind,
    Hot_Unfold,
    Hot_TrailStep, /* a step in the list of the trail: gone back to */
    Hot_TrailOnly, /* "only" at the end of that list: the links of the place hidden, or back */
    Hot_EditorTitle,
    Hot_EditorPath, /* a box in the title: so many levels out from the innermost; PATH_SELF, PATH_MORE */
    Hot_PanelBody,
    Hot_PanelLink,
    Hot_EditorTab,
    Hot_EditorTabStep,
    Hot_FindBox,
    Hot_FindOnly,
    Hot_FindStep,
    Hot_FindClose,
    Hot_FindAll,
    Hot_EditorSplit,
    Hot_EditorResize,
    Hot_EditorPlace,
    Hot_TextBar,
    Hot_PanelPart,
    Hot_PanelFold,
    Hot_ValueField, /* the field a value is typed in, over its cell */
    Hot_PanelClose,
    Hot_PanelOpen,
    Hot_OpenTab,
    Hot_PagerPrev,
    Hot_PagerNext,
    Hot_EditorClose,
    Hot_EditorBody,
    Hot_EditorLink,
    Hot_PagerPos,
    Hot_COUNT
};
/* the edges of the editor's window that are held to make it another size */
/* where the editor stands: beside the map, which has the rest, or over it */
enum {
    Place_Foot,
    Place_Right,
    Place_Float,
    Place_COUNT
};
/* what it is held by, to make it another size */
enum {
    Edge_Left = 1 << 0,
    Edge_Right = 1 << 1,
    Edge_Top = 1 << 2,
    Edge_Foot = 1 << 3,
};

/* a scroll bar: the page's, at its right, or ... */
enum {
    Bar_Panel = 1 << 0,
    Bar_Foot = 1 << 1,
};

/* the editor's window, in UI units: its size, its title bar, its text */
#define EDITOR_W       640
#define EDITOR_HEAD    32
#define EDITOR_FIND    30 /* the row of its search, while it is open */
#define EDITOR_TABS    28 /* the row of tabs, if there are any */
#define EDITOR_CODE    12.5f
#define EDITOR_SHARE   0.42f /* of lopan's window, until its edge is drawn */
#define EDITOR_FLOAT_W 820   /* floating, until it is drawn */
#define EDITOR_FLOAT_H 460
#define EDITOR_ROOM_W  1300 /* in a narrower window it is slimmer, down to ... */
#define EDITOR_SLIM_W  420  /* what is left of a box one has gone to, beside the panel of the selection */
#define MAP_LEAST_W    360  /* what the map keeps at the least, however the edge is drawn */
#define MAP_LEAST_H    160
#define EDITOR_PAD     36         /* beside a text, both sides together: at its right are the bar and the marks */
#define EDITOR_BAR     13         /* the bar at a text's foot, where it is wider than its room */
#define EDITOR_WENT    26         /* the line that says that the node is gone */
#define PATH_SELF      (NONE - 1) /* the node the title is about */
#define PATH_MORE      (NONE - 2) /* the outer boxes there is no room for: a list of them */
#define EDITOR_LEAST_W 320        /* it is not drawn smaller */
#define EDITOR_LEAST_H 180
#define PANEL_HANDLE   16 /* what is left of a panel that is closed: to bring it back by */

/* The editor (view_editor.c): a window over the map, at screen size, to
 * read a node's pages and change what is on them. Its parts, each with a
 * file of its own: */

/* which topic (view_editor_tabs.c). name_len 0: the node has none, only pages */
typedef struct {
    u8 name[TAB_NAME_MAX];
    u32 name_len;
    b32 end;   /* what is new comes at its end, and the reader who is there stays there */
    b32 panel; /* there is more to say about what is on it */
    b32 parts; /* and that is in parts (view_editor_parts.c) */
    b32 tint;  /* its cells stand on a ground, a tone for each KEY */
    b32 aside; /* its titles stand beside what they are over, where there is room */
    b32 find;  /* the source can look through all of it */
} EditorTab;

/* which page (view_pager.c) */
typedef struct {
    u32 k, pages;     /* the page shown, from 1 (0: the node's own text), of how many */
    u32 ahead;        /* a link led to this page of the tab, more than the index knows of yet (tab_open_of) */
    b32 waiting;      /* a page asked for and not here yet; the one shown stays meanwhile */
    b32 missing;      /* the source sent no such page: said in its place, till it is asked for again */
    b32 again;        /* the page asked for is the one shown, as it is now: cursor and scroll stay */
    b32 cur_from_end; /* the page asked for came up from the next: the cursor at its end */
    b32 moved_on;     /* it was not the reader who asked for it: a page more, or fewer, or the tab went */
    b32 typing;       /* a page number is being typed */
    u8 typed[12];
    u32 typed_len;
} Pager;

/* its text (view_editor_text.c). Only the page shown is kept, as a Page (lopan_page.c) */
typedef struct {
    b32 shown;    /* a page is held */
    Arena *arena; /* the page's */
    Page page;
    /* the panel's lines are wrapped, in rows of so many places (editor_wrap); without rows each line is one */
    PageRow *rows;
    u32 row_count, row_cols, rows_widest;
    b32 filtered;   /* the rows are the lines that the search left (view_editor_find.c); rows 0: none */
    usize page_end; /* where in the arena the page ends, and the rows begin */
    PagePos held;   /* what is at its top while an edge is drawn; line 0: none is */
    /* rows down, and places to the right: as far as the reader went. A text that is not so wide is shown from as far
     * as it goes (`shown_across`), and the next that is wide enough from where they were */
    f32 scroll, across, shown_across;
    PagePos cur;   /* the cursor */
    PagePos sel;   /* where a selection starts; it ends at the cursor. line 0: none */
    PagePos press; /* where the mouse was pressed: a drag selects from there */
    b32 selecting; /* the mouse is held on the page */
    /* the text came again, and the value the cursor was on is not in it any more: what is under the cursor now may
     * be another's. e says so first, once; a move of the cursor, and it is the reader's choice again */
    b32 unsure;
    b32 still;     /* opened at its beginning, and nobody has touched it since: there it stays, whatever moves on it */
    u8 want[1024]; /* the key of the cell the page asked for is to open on (a link into it); want_len 0: none */
    u32 want_len;
    PagePos want_at; /* or it opens there (a search ended); line 0: none */
    /* where the text was drawn last, for the mouse */
    f32 left, top, line_h, advance;
    f32 bar_y; /* the middle of the bar at its foot */
    u32 first_row;
    f32 bar_top, bar_h, thumb_h;  /* its scroll bar, if it has one (bar_h 0: none), and the part of it that is held */
    f32 bar_left, bar_w, thumb_w; /* and the one at its foot */
    u32 head_line;                /* a heading above what is in sight, which stands over the first row; 0: none */
} EditorText;

/* ---- a box that is typed into (view_line.c) ---- */

/* a row of it as it is drawn: from where to where in the text; what stands between two rows is not drawn */
typedef struct {
    u32 at, end;
} BoxRow;

/* a change: this stood there, and now that does; and where the cursor was, and what was picked out */
typedef struct {
    u32 at, cur, from;
    String8 out, in;
} BoxStep;

#define BOX_STEPS 200 /* so many can be taken back */

typedef struct {
    u32 at, from; /* the cursor; what is picked out is between it and `from`: the same, nothing is */
    u32 len;      /* the text's length when it was last seen: another, and it is another text */
    b32 tail;     /* at the end of a row where a word was broken, not at the beginning of the next */
    b32 drag;     /* the button is held: the cursor follows the pointer */
    b32 keeps_x;  /* going up and down, it stays this far to the right */
    f32 x;
    f64 moved;    /* when it last did */
    u64 edits;    /* counted, for the rows */
    Arena *arena; /* what can be taken back: `done` steps, and those after them on again */
    BoxStep step[BOX_STEPS];
    u32 done, steps;
    b32 run; /* the last one goes on with the next letter */
    Arena *rows_arena;
    BoxRow *rows;
    u32 row_count, top; /* the first one in sight */
    u64 rows_edits;
    f32 rows_w, rows_fs;
    f32 draw_x, draw_y, draw_lh; /* where that was drawn */
} Caret;

/* whose text it is: made anew for each call */
typedef struct {
    u8 *text;
    u32 *len;
    u32 room;
    Caret *c;
    b32 many_lines; /* else it is one, which goes on past the box */
    FontId font;
    f32 adv; /* on a grid: how wide a place of it is, a wide letter having two; 0: it isn't */
} TextBox;

typedef enum {
    Box_Not, /* a key it has no use for */
    Box_Its,
    Box_Changed /* ... and the text is another */
} BoxDid;

typedef struct {
    b32 shown;
    f32 x, y, w, h, cursor;
    f64 moved; /* when it was, last */
} CaretPlace;

/* a new value being typed for a cell (view_editor_cell.c): e, on one the source says can be changed */
typedef struct {
    b32 typing;
    b32 in_panel; /* it is a cell of the panel, not of the page */
    u8 why[300];  /* the source refused it: why, until it is changed */
    u32 why_len;
    b32 drawn; /* its field stood in the text in this frame: else the foot says what is typed */
    u8 value[KB(4)];
    u32 value_len;
    Caret caret; /* in it */
    /* the cell the value is for: its edit id as the source gave it when e was
     * pressed. That is what is written, wherever the cursor or the page is by Enter */
    u8 id[1024];
    u32 id_len;
    /* the last value written by the reader, or undone: the cell's edit id then and since. Its id is another by it,
     * and the source says which (View_Wrote), so that the cursor still finds it */
    u8 wrote_from[1024], wrote_to[1024];
    u32 wrote_from_len, wrote_to_len;
} EditorCell;

/* what more there is to say about the cell under the cursor (view_editor_panel.c) */
typedef struct {
    EditorText text; /* shown: there is something to say */
    b32 closed;      /* put away by the reader, till they bring it back */
    b32 focused;     /* entered: the keys are its own, not the page's */
    b32 waiting;     /* asked, and not answered yet */
    b32 stale;       /* something changed since: to be asked for again */
    /* What is hidden on a cell is shown while the cursor is on it, as the reader asked (panel_show). holds: the text has
     * it, and goes as soon as they are elsewhere (panel_hide) */
    b32 show, holds;
    u8 show_key[1024];
    u32 show_len, show_nth;
    /* the cell it is about: an answer for this key is here, if only that there is nothing to say */
    b32 known;
    u8 key[1024];
    u32 key_len;
    u32 nth; /* and which of the cells with that key (PageCell) */
    /* the cell the cursor rests on, and since when */
    b32 resting;
    u8 rest[1024];
    u32 rest_len;
    u32 rest_nth;
    f64 rest_t0;
    b32 at_once; /* a link has brought the reader to it: asked about without a rest */
    b32 leads; /* the reader went to another cell in it, and the page's cursor along: the next answer finds them there */
    /* its parts (view_editor_parts.c), in the text's arena, where the tab has them: what each is called, and by line how
     * many of the next belong to it and whether it is left out */
    PagePart *parts;
    u32 part_count;
    u32 *inner;
    u8 *hide;
    u8 part[120]; /* the part the reader chose */
    u32 part_len;
    u8 seen[120]; /* the one shown last. Read again, it stays, though the reader chose none and another is first now */
    u32 seen_len;
    u64 open[64]; /* the rows they opened in this box (fold_id) */
    u32 open_count;
} EditorPanel;

/* the search in its page (view_editor_find.c) */
typedef struct {
    u32 line, from, to; /* bytes of the line, from 0 */
} FindMatch;
typedef struct {
    b32 open;
    b32 typing; /* the box has the keys, not the text */
    b32 only;   /* only the lines that match are shown */
    u8 words[120];
    u32 len;
    Caret caret;   /* in them */
    PagePos start; /* where the cursor was when one began: other words are looked for from there */
    Arena *arena;  /* of what was found in the page shown */
    FindMatch *matches;
    u32 count;
    /* What the source found by these words in all of the tab is shown, or asked for (all_len 0: it isn't): its pages,
     * and where the reader was before, to go back to */
    u8 all[120];
    u32 all_len, all_pages;
    u32 back_k;
    PagePos back;
    u8 back_key[1024];
    u32 back_key_len;
} EditorFind;

/* where the reader was in a text, kept for [ and ] (view_history.c) */
typedef struct {
    PagePos cur;
    u32 row;            /* the cursor's */
    f32 scroll, across; /* how far the text was scrolled */
    u32 nth, key_len;   /* the cell the cursor was on: which of those with its key; key_len 0: none with one */
    u8 key[1024];
} PlaceSpot;

typedef struct {
    u32 k;
    b32 to_come; /* it was asked for and not here when it was left: spot.key is the cell it was to open on */
    b32 at_end;  /* of a log: it opens at its end again, wherever that is */
    b32 still;
    PlaceSpot spot;
} PlacePage;

typedef struct {
    b32 shown, focused;
    u8 part[120], seen[120];
    u32 part_len, seen_len;
    u64 open[64];
    u32 open_count;
    PlaceSpot spot;
} PlacePanel;

typedef struct {
    b32 open;
    b32 focused;              /* it has the keys: from opening it or a click on it, till Esc or a click off it */
    b32 dragging;             /* held by its title */
    b32 splitting;            /* held by the edge of its panel */
    f32 split, split_beneath; /* the panel's part of the window, as the reader drew it; 0: as it comes */
    u8 id[300];               /* the node it reads */
    u32 id_len;
    f32 x, y;           /* where it stands now (editor_stand) */
    f32 grab_x, grab_y; /* where its title or an edge is held, from its corner or that edge */
    f32 in_w, in_h;     /* lopan's window when it was drawn last: another size, and a floating editor comes inside */
    /* a name in its title, pressed: let go without a drag, the map goes there */
    b32 path_pressed;
    u32 path_which, path_shown; /* how many of the boxes stand in the title */
    f32 path_x, path_y;
    u8 kept_parent[400]; /* the box the node is in, by its id: also once the node is gone */
    u32 kept_parent_len;
    /* What it says of the node, as it was when that was on the map last: what is being read stays, whatever goes */
    u8 kept_tabs[4096], kept_title[400], kept_in[400];
    u8 kept_kind[40];
    u32 kept_tabs_len, kept_title_len, kept_in_len, kept_kind_len;
    b32 selected;     /* the node was the selection, too, in the last frame */
    b32 gone;         /* it went from the map: nothing is asked for any more */
    char gone_at[12]; /* since when, for people */
    u8 text_tab[120]; /* which page the text is: when the node is gone, that is all there is of it */
    u32 text_tab_len, text_k;
    /* Its place (Place_...) and its size in each, in UI units, are the reader's, whatever is read, and kept in the
     * settings. 0: never drawn, as it comes (editor_size) */
    u32 place;
    f32 right_w, foot_h, float_w, float_h;
    b32 placed; /* it floated before: where it was then */
    b32 moved;  /* by the reader: it stays where they put it */
    f32 float_x, float_y;
    u32 resizing; /* held by these of its edges (Edge_...) */
    u32 barring;  /* held by a scroll bar: 1 + Bar_... */
    f32 bar_grab; /* where on its handle */
    EditorTab tab;
    f32 tabs_moved; /* how far the row of tabs is moved, where there is no room for all */
    Pager pager;
    EditorText text;
    EditorCell cell;
    EditorPanel panel;
    EditorFind find;
    /* the page as the source sent it, where its titles may stand aside: the window makes it so or so, by its width */
    Arena *sent_arena;
    PageAnswer sent, sent_aside;
    u32 aside_wide; /* how many places that takes at the least; 0: it has none */
    b32 aside;      /* they are, now */
    b32 nothing; /* the box selected has nothing to read: that is said, and what was read stays kept for its own box */
    /* in this frame: the KEY of the cell the cursor is on, and of the one under the pointer. What has it is one thing,
     * on the page and in the panel, and lights in both. Their own copies (lit_text): a page may go at any time */
    String8 lit_cursor, lit_pointer;
    u8 lit_text[2][1024]; /* as long as a KEY of the panel may be; of a longer one the cell alone lights */
    /* a link followed to a node that isn't on the map yet: where in it, until it comes (View_AskFor) */
    struct {
        b32 on;
        b32 found; /* a search found it: the editor is opened for it if it isn't open */
        u8 tab[120], at[1024];
        u32 tab_len, at_len, tab_page, page;
    } sought;
    /* where the reader was, at a place they went back to: until its page is here, and what the panel says */
    struct {
        b32 page_on, panel_on;
        PlacePage page;
        PlacePanel panel;
    } back;
} Editor;

/* a text too long for the window, opened at its beginning, or in the column clicked on: the wheel reads on in it (read_wheel) */
typedef struct {
    b32 on, told;  /* told: that Ctrl and the wheel zoom */
    u32 col;       /* the column of the text that is read */
    f64 s, cx, cy; /* where that put the camera: anywhere else, the reader has moved it, and it is over */
    Box64 box;     /* and where the text was then */
    f64 wheel_t;   /* the wheel's last turn */
    f32 past;      /* turned past the column's end since the wheel was still, in notches; < 0: up */
    b32 may_pass;  /* that turn began at the end: it may go on in the next column */
} Reading;

/* a place the reader was at (view_history.c) */
typedef struct {
    b32 has_box;    /* one was selected */
    u8 ids[4096];   /* its id and those of what it is in, one after another, from the inside out */
    u32 id_end[16]; /* where each ends */
    u32 id_count;
    u8 name[120]; /* to say which it was */
    u32 name_len;
    u8 grain[40]; /* how the map was cut */
    u32 grain_len;
    Camera camera;
    Box64 box;     /* the box, as it was */
    Box64 from;    /* the one the camera is measured from */
    u32 camera_of; /* which of the ids that is; NONE: the whole map */
    Reading read;
    /* the editor */
    b32 editor; /* it was open */
    u8 read_id
        [300]; /* the box it read: the selected one, or with none selected the last; read_len 0: that had nothing */
    u32 read_len;
    b32 focused;
    u8 tab[120];
    u32 tab_len;
    PlacePage page;
    PlacePanel panel;
} Place;

typedef struct {
    Place places[MAX_HISTORY];
    u32 count, at; /* at: the mark, where the reader is */
    u32 to;        /* gone back to, and not on the map: its source was asked for it; NONE: none is */
    u32 cut_for;   /* gone back to, and of another grain: the map is being cut so; NONE: none is */
    b32 stays;     /* the project that comes is the same place, opened again (View_SamePlace) */
    b32 same_cut;  /* ... at the same detail level */
    b32 off;       /* nothing is selected: the mark is where the reader was before */
    b32 led;       /* [ or ] led to the mark, and the reader has selected nothing since */
    b32 taken;     /* off, though the reader let nothing go: an index took what [ or ] had led to */
    b32 stands_in; /* the box at the mark is gone, and another is shown for it */
    b32 follows;   /* follow mode made the place at the mark: where it goes on to is the same step */
    b32 moves;     /* the selection is being changed by what is no step of the reader's */
} History;

typedef struct {
    f32 x, y, w, h;
    u32 kind, arg;
    b32 spot; /* what is drawn there goes by it (spot, in view_log.c) */
} Hot;
/* when the ground of something to point at is lit */
typedef enum {
    Spot_Pointer, /* under the pointer */
    Spot_Yes,     /* the keyboard has chosen it */
    Spot_No       /* it has chosen another */
} SpotLit;
typedef struct {
    f32 ax, ay, cx, cy, bx, by;
    u32 node;
} Link;
typedef struct {
    f32 x, y, dx, dy;
    u32 node, count;
    u8 out;
} Arrow; /* a far end off the window, on its edge */

typedef struct {
    Color bg, dir[3], dir_line, file, file_line, leaf_line, ink, dim, code, comment, greek, veil;
    Color disc, mini; /* the minimap: its ground, its boxes */
    Color out, in, sel, panel, panel_line, link, glow, hover, removed,
        added;                  /* lines taken out, and new, since the last commit */
    Color turn;                 /* the arrows from the end of a column of code to the top of the next */
    Color linked;               /* what a choice on another map lights here */
    Color heat, mark, kinds[8]; /* what layers paint with */
    Color table_row;            /* the paler ground of every other row of a table */
    Color tint[2]
              [PAGE_TONES]; /* the ground cells stand on, by turns, of the page and of the panel (view_editor_tint.c) */
    Color tint_paint[Paint_Count]; /* paint, for a text whose cells stand on one */
    Color change[Change_Count];    /* a change's glow, by its kind */
    Color paint[Paint_Count];      /* by Paint_* */
    Color k_fn, k_type, k_enum, k_macro, k_var, k_text, k_inst;
} Palette;

/* a layer (docs/layers.md): what the index says it is, and whether it is shown */
typedef struct {
    u8 name[48];
    u32 name_len;
    u8 drawing; /* Draw_* */
    u8 style;   /* of a tint: 0 pale to strong, 1 strong to pale, 2 blue to red */
    b32 ran, on;
    char range[40], lo[20], hi[20];
    u8 about[160], low[48], high[48];
    u32 about_len, low_len, high_len;
} ViewLayer;

/* ---- the first minute with an agent (view_start.c) ---- */

typedef enum {
    Start_Nothing,
    Start_Connect,    /* one runs, and is not connected: a click does it */
    Start_Connecting, /* that is being done */
    Start_Waiting,    /* done: its session is to come in */
    Start_Again,      /* it did not: it has to be started again */
    Start_Failed,
    Start_NoAgent, /* how to begin */
    Start_Line     /* there is no line to the lopan-agent of that machine: why, and what to do */
} StartCard;

/* what is clicked on it: one of these, or a command that is copied (start_commands) */
enum {
    StartDo_Claude,
    StartDo_Continue,
    StartDo_Remove,
    StartDo_Copilot,
    StartDo_SetupCopilot,
    StartDo_SetupClaude,
    StartDo_Connect,
    StartDo_Away,
    StartDo_AgentLine, /* commands again: the line for the settings that says where lopan-agent is there, */
    StartDo_ShareLogin /* and those for ssh's */
};
global char const *const start_commands[] = { "claude",  "claude --continue",         "lopan-agent remove claude",
                                              "copilot", "lopan-agent setup copilot", "lopan-agent setup claude" };

typedef struct {
    u8 word[600]; /* what calls lopan-agent (View_SetAgentWord); empty: its name */
    u32 word_len;
    ClaudeThere claude; /* as the app sees it (View_SetAgentHere) */
    AgentThere here;
    b32 copilot, folder, history;
    /* View_SetMachine: name_len 0: this computer. no_line: it has none, and line says why */
    u8 name[64], host[64], state_dir[300], claude_dir[300];
    u32 name_len, host_len, state_dir_len, claude_dir_len;
    b32 no_line, never;
    WayState line;
    u8 line_why[200];
    u32 line_why_len;
    f64 since; /* that it is so, or that it was connected */
    enum {
        Connect_No,
        Connect_Runs,
        Connect_Done,
        Connect_Failed
    } connect;
    u8 why[400]; /* it failed */
    b32 other_server;
    b32 by_hand; /* ... and in a terminal it says more, or works */
    u32 why_len;
    b32 asked;      /* i was pressed */
    b32 away;       /* its x was, once and for all */
    b32 chose;      /* the user chose a session, or none: from here on they do */
    b32 said;       /* what was changed for it stands in the empty chat */
    StartCard card; /* the one drawn, */
    f32 h;          /* and how much of the left side it takes; 0: none */
} Start;

/* ---- the log: what changed, what was said, what agents do (view_log.c) ---- */

typedef u64 LogNo; /* the number of an entry: counted up, never given twice; 0: none */

#define LOG_ROOM      2048             /* so many entries at most; the one numbered N has its things at N % LOG_ROOM */
#define LOG_WAITS     8                /* and the user's own that no session has yet. They stand after all others, */
#define LOG_WAITS_NO  ((LogNo)1 << 62) /* so their numbers are above all others, until a session has them */
#define LOG_TEXT_MOST MB(8)            /* and so much text, its styles counted, too. Past either the oldest go */

typedef struct {
    LogNo no;
    MapNo map; /* on which its places are */
    b32 leads; /* there is one of them on it: that map says so, whenever its index is another */
    f64 at;
    u8 kind;        /* Log_Change, Log_Say, Log_Prompt, Log_Act */
    u8 change;      /* a change's kind (ChangeKind) */
    b32 fresh;      /* ... of something new */
    u64 session;    /* whose it is: its sender's session, hashed; 0: not known */
    u64 number;     /* of the user's message it answers, or is; 0: neither */
    String8 who;    /* who says it, or what changed */
    String8 where;  /* a change: in what */
    String8 places; /* where it leads, a line each; an agent's steps: the place of each */
    String8 text;   /* an agent's steps are one a line in it */
    u8 *style;      /* Md_* per byte of the text; 0: plain */
    usize first;    /* an answer, when the session ended its turn with more words: how much is the answer; 0: all */
    u32 steps;
    u32 noted; /* lines under the user's own that say what it waits for: their room stays until something follows */
} LogEntry;

/* a line of an entry, as it was broken: which part of its text, and where that stands, from the first one's top and left */
typedef struct {
    u32 at, size;
    f32 x, y;
} LogLine;

/* how an entry is laid out; and what that was made of, to see when it has to be made anew */
typedef struct {
    LogNo no;
    f32 w, fs, name_w;
    usize size;
    b32 open;
    LogLine *lines;
    u32 count;
    f32 lines_h;
    b32 more; /* under them stands `more`, or `less` */
    u32 note; /* ... and so many lines of what it waits for */
    f32 h;
} LogLaid;

/* where an entry that is shown stands, in pixels from the oldest */
typedef struct {
    LogNo no;
    f32 y, h;
} LogRow;

/* where the reader is */
typedef struct {
    b32 away;     /* not at the foot, where it stays with the newest */
    b32 holds;    /* something was opened: it stays until the reader moves, though it be at the foot */
    LogNo at;     /* the entry that stays where it is, */
    f32 off;      /* this far below the upper edge; negative: so far into it */
    f32 w, fs, h; /* for what width and letters that was, and how tall it was */
} LogPlace;

typedef struct {
    LogEntry all[LOG_ROOM + LOG_WAITS]; /* (no 0: nothing there) */
    LogNo first, next;                  /* those from first up to next are there */
    Arena *arena;                       /* their texts, and what is left of those that went */
    usize live;
    LogNo wait_next;
    LogNo opened[LOG_ROOM + LOG_WAITS]; /* what the reader opened: its number, or 0 */

    Arena *lines;
    LogLaid laid[LOG_ROOM + LOG_WAITS];
    LogRow rows[LOG_ROOM + LOG_WAITS]; /* those shown, the oldest first */
    u32 count;
    f32 lay_w, room, total, top; /* laid out for what width and height; how tall all is; what is at the upper edge */

    LogPlace place;
    struct {
        b32 used;
        u64 of;
        LogPlace place;
    } kept[17];      /* where the reader was in each session's */
    f32 glide;       /* so far it has still to go */
    b32 glide_began; /* and has not gone yet */

    b32 folded;     /* up to its title */
    f32 x, y, w, h; /* where the panel was drawn; w 0: it wasn't */
    f32 view_y;     /* ... and what is under its title */
    b32 bar_drag;
    f32 bar_grab, bar_top, bar_track, bar_h; /* its bar: where it was taken; as drawn, h 0: none */
} Log;

/* ---- the chat: the log with a line to write to one agent's session in (view_chat.c) ---- */

typedef enum {
    Chat_Unknown, /* nobody says what the session does */
    Chat_Rests,
    Chat_Works,
    Chat_Asks /* waits for the user's yes, in its terminal */
} ChatDoes;

typedef struct {
    u8 id[16], name[64], last[160], machine[48];
    u32 id_len, name_len, last_len; /* last: what it said last, for the list */
    u32 machine_len;                /* 0: this computer */
    b32 away;                       /* there is no connection to its machine: it is as it was last known */
    u64 hash;                       /* of its session's id, as the log's entries have it */
    u64 since;                      /* what it does, since when (seconds since 1970) */
    ChatDoes does;
    u32 unread; /* what it said while another was written to */
    b32 older;  /* a lopan of before 0.11 runs in it: there is nothing to tell but its folder */
    u8 folder[200], why_not[160];
    u32 folder_len, why_len; /* where it works, as it is shown; why it can't be written to */
    b32 no_tools;            /* it can show nothing on the map until it is started again */
    b32 belongs;             /* it works on this map */
    b32 has_files;           /* the map is of files on its machine, and needs no leave */
    b32 no_read;             /* the user took it out that a message lets it read this map */
} ChatSession;

#define CHAT_TEXT KB(32) /* the longest message: more is refused whole, and that is said */

/* what the user wrote and the session hasn't taken yet */
typedef struct {
    u64 number;
    MapNo map;   /* it was written on that one, and goes by its way: a leave to read is for that map alone */
    LogNo entry; /* where it stands in the log */
    u8 box[16], text[CHAT_TEXT], place[300];
    u32 box_len, text_len, place_len;
    b32 sent; /* it is on its way to the session's mailbox, or there: whether it was handed on, or taken back, its program says */
    b32 kept;       /* from another window, or from before this one was opened */
    b32 free;       /* its session rests, and it is the next one for it: */
    u64 free_since; /* since that rest (ChatSession.since), */
    f64 free_at;    /* and since when that was seen */
    b32 began;      /* it rested, and works now: that may be with this one, */
    f64 began_at;   /* since then */
    f64 got_at;
    b32 got;    /* handed on: it can't be taken back any more */
    b32 failed; /* it couldn't be written there */
    b32 reads;  /* it lets the session read this map: that was said when it was written, and no No came since */
    u64 of;     /* that session, as ChatSession.hash: cleared since, it has another, and a No may be to either */
    enum {
        Back_No,
        Back_Away, /* it is to be taken back */
        Back_Line  /* ... and its words into the line */
    } back;
} ChatMsg;

typedef struct {
    ChatSession all[SESSIONS_MOST]; /* those that can be written to, then those that can't */
    u32 count, pale_count;
    u32 left_out;   /* more run than that */
    ChatSession to; /* the one written to; to.id_len 0: none */
    b32 ended;      /* that one has */
    ChatMsg waits[LOG_WAITS];
    u32 wait_count;
    u64 done[32]; /* the numbers of those that wait no more, the last ones */
    u32 done_count;
    u64 unix_now, next_number, last_number;
    u64 seen; /* what there was to see of the sessions (sessions_seen) */
    /* who writes here and can't be written to: other agents, a session without lopan's tools */
    struct {
        u8 name[64];
        u32 name_len;
        u64 hash;
    } others[6];
    u32 other_count;
    u8 text[CHAT_TEXT]; /* the line */
    u32 text_len;
    Caret caret; /* in it */
    b32 typing, menu;
    u32 menu_at;
    f32 menu_top, menu_over; /* the list of sessions, scrolled so far; how much of it there is no room for */
    u32 menu_surface;
    b32 menu_keyed;   /* the arrows chose the row: it is brought into sight */
    b32 menu_pointed; /* the pointer is on a row of it */
    u8 place[300];    /* what goes along with it: settled when its first letter is written */
    u32 place_len;
    MapNo place_map; /* on which it is: from another map it doesn't go along */
    b32 elsewhere;   /* `to` can't be reached from the map in front */
    u64 no_place;    /* the x was clicked while this was to go along (its id, hashed): it doesn't */
    b32 asked;       /* agents can ask for this map (View_SetAsked) */
    u64 reads_of;    /* the session (its mailbox and its number) for which it was last said that it may read, */
    f64 reads_since; /* and since when */
    /* where things were drawn, for a script */
    f32 head_y, line_y, about_y, menu_y;
    f32 reads_x, reads_y, reads_w, reads_h; /* where the sentence stands that it may read; h 0: it doesn't */
    u32 reads_hot;                          /* what takes a click from this one on lies over it, or is it */
    b32 blinks;                             /* the dot of a session that works was drawn: it goes on and off */
} Chat;

#define READERS_MOST 8

/* an agent's program that wants to read this map (view_reader.c), and what the user said */
typedef struct {
    u64 word;
    u8 name[100], session[16], title[160], why[400], machine[100];
    u32 name_len, session_len, title_len, why_len;
    u32 machine_len; /* 0: this computer */
    u64 of;          /* its session, as ChatSession.hash */
    ReadMay may;
    b32 again;    /* asked again after a `no`: only a click on Allow lets it, and no message */
    f64 no_since; /* a `no`: since when its sign stands */
} Reader;

/* A row of a source's stats panel (docs/remote.md: stat lines), and what it
 * was the last few times it came: a small line chart of FILL */
#define STAT_HISTORY 60
typedef struct {
    String8 group, name, value, place, tip;
    f32 fill; /* 0 to 1; below 0: none, no chart */
    f32 history[STAT_HISTORY];
    u32 history_count; /* the newest last */
} StatRow;

#define KIND_WORDS 8 /* the words a kind layer can tell apart (the rest share the last) */

/* the place a name of an open box takes on the screen */
typedef struct {
    f32 x, y, w, h;
} HeadSpot;

/* A node held across indexes: its number in the index there is now, and
 * what finds it in the next (view_kept.c, which is where all of this is
 * said). Set by hold(), read as .at. */
typedef struct {
    u32 at;   /* NONE: none held */
    b32 sure; /* found again, and certainly the same thing */
    u32 id_len, name_len, hash_len, parent_len;
    u8 id[1024], name[160], hash[128];
    u8 parent[1024]; /* the id of what it is in: among whose children its namesakes are looked for */
    /* an id longer than there is room for is kept by its start, its whole length and a hash of all of it: the start
     * alone is another node's id, or nobody's (a source's ids are as long as it likes) */
    u32 id_size, parent_size;
    u64 id_hash, parent_hash;
    u32 namesakes; /* how many of its name were in there when it was held, itself among them */
} NodeRef;

/* a node that is, or holds, what was selected before the grain changed (view_lit.c) */
typedef struct {
    u32 node;
    f32 share; /* how much of it: over 0, to 1 */
} Lit;

/* a search that asks the source: how far it is (view_find.c) */
typedef enum {
    Ask_None,
    Ask_Typed,
    Ask_Out,
    Ask_Answered,
    Ask_Late,
} AskState;

/* rows that may be taller than their room, and the bar that says so, as they were drawn last */
typedef struct {
    f32 at, over; /* how far down they are, and could be; over 0: all are in sight */
    f32 room;     /* how much of them is in sight */
    b32 held;     /* the bar follows the pointer */
    f32 bar_grab, bar_top, bar_track, bar_h;
} Scrolled;

/* What a map says of itself to the others in its window (View_Tell). Each writes its own, and reads the others': no map holds
 * another one, and what it wants of it goes through the window (hand_on) */
typedef struct {
    MapNo no;
    b32 seen; /* (the window says that: Talk_Show) */
    b32 follow;
    u8 sel[1024]; /* the id of what is selected; none: nothing, or all of the map, or one too long for this */
    u32 sel_len;
    Reader readers[READERS_MOST]; /* who asked to read it */
    u32 reader_count;
    u8 place[1100], program[300]; /* how it was opened */
    u32 place_len, program_len;
} MapSaid;

/* What a window has once, whatever maps are in it: the log, the line to write in and the sessions it goes to, and the card for
 * who begins with an agent */
struct Talk {
    Log log;
    Chat chat;
    Start start;
    MapSaid maps[VIEW_MAPS_MOST];
    u32 map_count;
    MapNo front; /* the one of them that shows all this, */
    MapNo works; /* and the one it is about: the user works on it */
};

#define CMDS_HANDED 16 /* places in the queue for what the window hands on: it is taken after each event */

struct View {
    MapNo no;
    b32 room_shared; /* View_RoomShared, until it is drawn */
    Arena *arena;    /* what outlives an index */
    Arena *ix_arena; /* what is derived from the current one */
    Project *proj;
    u64 index_turn;
    Index *ix;
    Palette pal;
    ViewWindow window; /* the same for each map in it */
    MapLook look;      /* this one's own */
    f32 W, H;
    f32 full_w, full_h; /* lopan's window: the map (W, H) has what the editor leaves of it */
    Gfx *g;
    f64 now;

    /* per node */
    Box64 *box, *from;
    u32 *file_of;
    u8 *cls;        /* 0 directory, 1 file, 2 inside a file */
    u8 *grp;        /* a group: a box on the map only */
    f64 *changed;   /* when its content last changed; 0 = not seen to */
    u8 *change;     /* what kind of change that was (ChangeKind) */
    f64 glow_until; /* the last change lit goes dark then: drawn frame by frame till */
    /* the legend of change kinds (view_stats.c): when each kind last lit
     * something, what the source says it means here, and which of its nodes
     * a click on its row went to last */
    f64 kind_seen[Change_Count];
    u8 kind_meaning[Change_Count][240];
    u32 kind_meaning_len[Change_Count], kind_step[Change_Count];
    FileText **text;    /* file nodes, made on first use */
    u32 texts_carried;  /* how many of them the last index took over from the one before, unchanged */
    u32 texts_old;      /* ... and how many as what they were, their file having changed */
    u32 *acc, *touched; /* scratch for adding up edges per region */
    u8 *acc_near;       /* and whether any of them is direct */
    u32 touched_count;
    b32 morphing;
    f64 morph_t0;

    /* mentions, by file */
    u32 *ref_start; /* per node (file): first of its refs, in ref_order */
    u32 *ref_order;

    /* camera */
    f64 s, ox, oy;
    b32 flying;
    f64 fly_t0, fly_s0, fly_s1, fly_cx0, fly_cy0, fly_cx1, fly_cy1;
    u32 cannot; /* what this map does not offer, of Source_Files and Source_Edits: no key, no menu has it */
    b32 fitted;
    f64 fit_s, fit_ox, fit_oy; /* the camera as the fit of the whole map left it: still there, nobody moved it */
    b32 had_log;               /* in the frame before: the whole map makes room for it as it comes */
    f64 zoom_to, zoom_x, zoom_y, last_draw; /* the wheel sets a scale to glide to, about a point */
    Reading read;

    /* selection */
    NodeRef sel, hover;
    u32 hover_ref;
    u32 hover_diff;          /* the hunk whose mark in the gutter is under the pointer */
    NodeRef hover_diff_node; /* ... and the code it is in */
    b32 proj_busy;           /* View_SetBusy */
    NodeRef multi[64];       /* several places picked with Shift, the selection among them */
    u32 multi_count;
    /* layers (docs/layers.md): what the index says there are, and which are shown */
    ViewLayer layers[32];
    u8 heat_style;
    /* pins: places marked to come back to, each with a note if it was given one */
    struct {
        u8 id[400], note[100];
        u32 id_len, note_len;
    } pins[64];
    u32 pin_count;
    b32 pins_open; /* the list of them (P) */
    /* what is typed into a list that is open (pins, history) narrows it; one row is the one Enter takes */
    u8 list_query[64];
    u32 list_len, list_at;
    Caret list_caret;
    b32 hist_open; /* the list of places looked at (h) */
    /* a tip to draw this frame, over all else (draw_tip_asked): its text (len 0: none), the panel and the row it is
     * of; and where the last was drawn, in how many lines */
    struct {
        u8 text[2048];
        u32 len, lines;
        f32 x, w, row_y, row_h;
        f32 at_x, at_y, at_w, at_h;
    } tip;
    f32 cards_left;    /* where the first card right of the search box begins, in this frame; W: there is none */
    f32 layers_bottom; /* where that panel and what hangs under it ended, the last frame; 0: not drawn */
    f32 info_scroll, info_over;         /* the lists of the panel, scrolled; how much they are too tall by */
    f32 info_x, info_y, info_w, info_h; /* where the panel was drawn, for the wheel */
    u32 layer_count;
    f32 *heat;      /* per node, for the tint that is on: 0..1 by rank, below 0 for none */
    u8 *heat_own;   /* the node has the value itself (else: the most of what is inside it) */
    u8 *kind_of;    /* per node, for the kind layer that is on: 1 + which word; 0 none */
    u8 *kind_own;   /* it has the word itself (else: a word of something inside it) */
    u8 *kind_share; /* per node, KIND_WORDS of them: how much of what it holds has each word, of 255 */
    u8 kind_words[8][40];
    u32 kind_lens[8], kind_count;
    u8 kind_colour[8]; /* which of pal.kinds each of those words is painted with */
    u8 *marked;        /* per node: 1 marked itself, 2 something inside it is */
    NodeRef way[24];   /* the chain of calls and uses from one picked place to another */
    u32 way_count;
    u8 way_by[24]; /* how each was come to from the one before (Way_*) */
    Trail trail;   /* links taken by hand, one after another (view_trail.c) */
    /* every link of the map drawn at once (view_all.c) */
    b32 all_links;       /* on now: the source asked for it, or the reader did */
    b32 all_by_reader;   /* the reader pressed L on this map at this grain: their choice holds until another */
    u64 all_wish;        /* what the root's all-links lines say, as a number; 0: none */
    b32 all_star;        /* ... for every type */
    b32 all_type[32];    /* ... for these of v->types */
    u32 all_pairs;       /* how many lines the last frame drew of them */
    u32 all_frame;       /* counts the frames that drew them: rep_memo is of this one or not */
    u32 *rep_memo;       /* per node, what stands for it on screen, as found this frame */
    u32 *rep_memo_frame; /* ... and the frame it was found in */
    u8 asked_id[1024];   /* a place asked of its source by id, not on the map yet (view_kept.c: View_AskFor) */
    u32 asked_id_len;    /* 0: none */
    /* what was selected before the grain changed, and where it is now (view_lit.c) */
    u8 chosen[1024];
    u32 chosen_len; /* 0: none */
    /* what another map lights here (view_linked.c), and what it says of that; and the maps there are */
    Arena *linked_arena;
    ViewLinked *linked;
    u32 linked_count;
    u8 linked_note[240];
    u32 linked_note_len;
    u8 link_ask[LINK_ASKS][1200];
    u32 link_ask_len[LINK_ASKS], link_ask_count;
    b32 link_chosen;
    struct {
        MapNo no;
        u8 name[48];
        u32 name_len;
    } others[VIEW_MAPS_MOST];
    u32 other_count;
    Lit *lit; /* in ix_arena */
    u32 lit_count;
    u8 shown[KB(4)]; /* what somebody lit up together: their ids, a line each (view_lit.c) */
    u32 shown_len;
    u32 asked_looks;        /* answered looks that did not bring it (view_find.c) */
    b32 asked_came;         /* the index that just came has it: it is selected, and to be gone to */
    HeadSpot head_spot[48]; /* while drawing a box: the names of the open boxes it is in (view_map.c) */
    u32 head_spots;
    b32 trail_only; /* only the trail's lines are drawn: the links of the selection are hidden */
    b32 trail_kept; /* what is selected now is the trail's doing, or a new index's: the trail stays */
    u8 sel_id_buf[1024];
    String8 sel_id;
    Rel *out, *in;
    u32 out_count, in_count;
    u32 in_around;  /* nothing leads to the selection: the nearest box around it that something does lead to, or NONE */
    b32 in_unclear; /* more may lead to it than is known: a mention that could mean several definitions of its name */
    Rel *out_top, *in_top; /* each place once, the strongest first */
    b32 rel_open[2];       /* the panel lists all of them: depends on, used by */
    u32 out_top_count, in_top_count, out_distinct, in_distinct;
    u32 *uses, use_count; /* mentions across the selection's edge, both ways: places in ref_order */
    u8 *use_type;         /* per use: its kind of line, to follow what is switched on */
    u32 use_at;           /* j and k: the use of the selection gone to last; NONE before the first */
    u32 flash_ref;        /* a use just gone to, lit for a moment */
    f64 flash_t0;
    /* where a blue line meets the code: per piece of code, the first use of the selection in it */
    struct {
        u32 key;
        f32 x, y;
    } spot[512];
    u32 spot_count;
    /* the places at the far end of a line that are off screen, gathered on the edge of the window */
    Arrow arrow[48];
    struct {
        u32 node, c, line;
        b32 up;
        f32 x, x1, y;
    } turn
        [16]; /* this frame's arrows between columns of code: from column c, up to the next or down to the one before; column c spans x..x1 on screen, y is its end or top */
    u32 turn_count;
    u32 arrow_count;

    /* edge types */
    String8 types[32];
    b32 type_on[32];
    b32 type_here[32]; /* the index has a line of this type now (else its row is grey: it has been there) */
    u8 *mod;           /* per node: 1 has uncommitted lines, 2 something inside has */
    u32 pending[256], pending_count, pending_at; /* the smallest uncommitted places */
    u8 *hub;                                     /* per node: used from so many files that it says little */
    u32 hub_count;
    b32 show_hubs;
    b32 reach; /* the lines of a selection are followed all the way, not one step */
    /* the settings panel (,): rows the application gave */
    struct {
        u8 key[24], value[200], hint[100];
        u32 key_len, value_len, hint_len;
        b32 text;
    } settings[16];
    u32 setting_count, setting_at;
    b32 settings_open;
    /* the menu a right click opens: what can be done with what is under the pointer */
    struct {
        u8 label[240];
        u32 label_len;
        u8 act;
        b32 rule;
        MapNo other; /* Act_ShowIn */
        u8 what[24]; /* Act_CopyWhat: what of the node, as the source names it (copy:WHAT) */
        u32 what_len;
    } menu[32];
    u32 menu_count;
    u64 menu_turn;   /* counted up with each box's menu */
    u32 menu_offers; /* what programs offer stands from that row on (View_SetMenuOffers) */
    b32 menu_of_box;
    MapNo menu_other; /* the row picked was about that map */
    NodeRef menu_node;
    f32 menu_x, menu_y;
    b32 menu_open;
    /* what was gone to from the search, newest first */
    u8 searched[12][400];
    u32 searched_len[12], searched_count;
    u32 type_count;

    /* history */
    History hist;

    /* search */
    b32 searching;
    u8 query[160];
    u32 query_len;
    Caret query_caret;
    u32 hits[MAX_HITS], hit_count, hit_at;
    u64 hit_key; /* what stands at hit_at (hit_hold); 0: nothing */
    u64 hits_of; /* the words the list is of */
    /* and what a source has that is not on the map (view_find.c) */
    AskState find_state;
    Reader readers[READERS_MOST];
    u32 reader_count;
    MapNo reader_of;  /* the map that line is about */
    u64 reader_word;  /* and who asks there */
    u64 reader_line;  /* the line that stands: about whom, and where; 0: none */
    f64 reader_since; /* ... since when it has stood there */
    f32 reader_h;     /* what it takes of the top */
    u8 place[1100], program[300];
    u32 place_len, program_len;
    u8 trouble[200]; /* what is wrong with the source (View_SetTrouble) */
    u32 trouble_len;
    b32 find_out;   /* a question is on its way */
    f64 find_t0;    /* when the words were typed */
    f64 find_asked; /* when the question that is out was asked */
    u8 find_words[160];
    u32 find_words_len;
    Arena *find_arena; /* what is in found */
    FindAnswer found;
    u32 find_rows[FIND_MAX], find_row_count; /* those of found that are not on the map */
    u32 hits_above;                          /* of the view's own hits, those that stand above them (hits_part) */

    /* changed places, newest first */
    u32 recent[64], recent_count, recent_at;
    /* what changed, as it happened, newest last: read beside the map while following */
    Talk *talk;                      /* that, and what is said; the window's: maps in one window have the same */
    b32 paused;                      /* space: the map stays as it is, nothing new comes (View_Paused) */
    HaltMay halts;                   /* and what it shows stands still, too (View_SetHalts) */
    b32 halt_answered, halt_allowed; /* what the user said to that, for this map */
    b32 halt_asks;                   /* they are being asked */
    u8 halt_said[220];               /* how it stands, as the source says */
    u32 halt_said_len;
    u8 halt_why[220]; /* it halted by itself: why */
    u32 halt_why_len;
    b32 halt_leaves;        /* it was let go, and hasn't said yet that it goes on */
    b32 halt_ends;          /* the pause that space ended last held it, or was to */
    CaretPlace caret;       /* of the box that has the keys, as drawn last */
    b32 touch;              /* the last input was a finger: a tap may wander further before it is a drag */
    LongLines lines;        /* lines longer than a piece is wide: cut, wrapped, or whole (the setting `lines`) */
    NodeRef hover_cut;      /* a cut line under the pointer: its piece; the rest of the line is on a card */
    u32 hover_cut_line;     /* ... and its line */
    f32 fling_vx, fling_vy; /* a flicked map glides on, slowing (pixels a second) */

    /* mouse */
    f32 mx, my, down_x, down_y;
    b32 down, dragged, mini_drag;
    b32 bar_drag;                            /* the scroll bar of the panel is held */
    b32 split_drag;                          /* the gap between the log and the panel of the selection is held */
    f32 bar_grab, bar_top, bar_track, bar_h; /* where it was taken; its track and length, as drawn */
    u32 down_mods;

    /* editing: a place being dragged somewhere else */
    b32 edit_mode;
    NodeRef down_node, moving, drop;
    f64 grab_x, grab_y; /* from the moved box's corner to the pointer, in map units */
    u32 prompt;         /* what the text box is for: Prompt_* */
    NodeRef prompt_node;

    Hot hot[MAX_HOT];
    u32 hot_count;
    struct {
        u32 now;                      /* the one being drawn, counted (hot_is_surface) */
        Hot pointed;                  /* the uppermost that the pointer is on; none: the map */
        b32 reached;                  /* that one is being drawn, or was */
        Hot on, held;                 /* what the pointer is on; what the button went down on, while it is down */
        u32 stats, editor, log, info; /* those that the wheel scrolls */
    } surface;
    Link links[MAX_LINKS];
    u32 link_count;

    u8 toast[512];
    u32 toast_len;
    f64 toast_t0;
    b32 toast_bad;  /* something was refused: in red */
    b32 toast_news; /* it tells of what happened by itself, not of what the reader did */
    f64 news_after; /* before that time no such note is said again */
    b32 help;
    Scrolled help_rows;
    b32 grain_menu; /* the picker g opens */
    b32 cut_anew;   /* the index that comes is of another grain (View_CutAnew) */
    /* files the map would draw but whose text is not here yet (a remote):
     * fetched together on the worker (View_TakeWanted); nodes of this index */
    u32 wanted[128];
    u32 wanted_count;
    Editor editor;   /* view_editor.c */
    u32 down_clicks; /* how many clicks the last press was (2: a double-click) */
    /* a source's stats panel (View_SetStats): its rows, in an arena of their own */
    Arena *stats_arena;
    StatRow *stats;
    u32 stat_count;
    String8 stats_title;
    f32 stats_scroll, stats_over;           /* taller than its room: how far its rows are scrolled, and could be */
    f32 stats_x, stats_y, stats_w, stats_h; /* where it was drawn: the wheel over it scrolls it */
    /* the grains there are (View_SetGrains): a source's own, or lopan's four (grains_known) */
    b32 grains_known;
    String8 grains[8];
    u32 grain_count;
    /* and those it can't show this time (View_SetGrainsMissing), each with what would make it possible */
    struct {
        String8 name, needs;
    } missing[8];
    u32 missing_count;
    u8 missing_buf[2048];
    u8 grains_buf[256];
    b32 mid_pan; /* the middle button is held: the map follows the mouse, wherever it is */
    /* text picked out of the code with the left button (view_edit.c); copied with Ctrl+C */
    NodeRef tsel_node;                                      /* the piece it was picked in, NONE: none */
    u32 tsel_a_line, tsel_a_byte, tsel_b_line, tsel_b_byte; /* where the drag began, and where it is */
    b32 tsel_drag;                                          /* being dragged out now */
    /* the 3D view (view_tilt.c) */
    f32 tilt;               /* how far the map is tilted now: 0 flat, 1 all the way */
    f32 tilt_z;             /* how high what is being drawn stands, in pixels */
    f32 vx0, vy0, vx1, vy1; /* the part of the flat screen in sight (tilted, more than the window) */
    RingView ring;
    u32 *blocks;
    u32 block_count; /* this frame's blocks, drawn after the floor, far to near */
    b32 in_block;    /* drawing a block's top: draw_node draws it, not puts it off */
    u32 *pick;       /* the blocks drawn, far to near: for a click, and as many as there are */
    u32 pick_count;
    u32 grain; /* which of `grains` the map is cut at */
    /* what the view asks of the app (View_NextCommand), first in first out.
     * Their strings are in cmd_arena, cleared when the app has taken them all */
    u8 names[8][300]; /* display_name */
    u32 name_turn;
    ViewCmd cmds[64 + CMDS_HANDED], cmd_dropped; /* (the last: one more than there is room for) */
    u32 cmd_head, cmd_count;
    Arena *cmd_arena;
};

internal Hot *hot_at(View *v, f32 x, f32 y);
internal void hover_again(View *v);  /* view_input.c */
internal b32 mouse_covered(View *v); /* view_panels.c */
internal b32 mouse_in(View *v, f32 x, f32 y, f32 w, f32 h);
internal Link *link_at(View *v, f32 x, f32 y);
internal void trail_selected(View *v, u32 node); /* view_trail.c */
/* view_ring.c */
#define RING_FLAT      "3D is for the map: the ring lies flat"
#define RING_ALL_LINKS "The ring shows every link, always."
#define RING_NO_MOVES  "boxes are moved on the map"
internal Box64 whole_box(View *v);
internal b32 ring_shows_inside(View *v, u32 i);
internal u32 ring_at(View *v, f32 px, f32 py);
internal void ring_look_at(View *v, u32 node, b32 animate);
internal void ring_turn(View *v, b32 ring, b32 to_selection);
internal void ring_switch(View *v);
internal void ring_step(View *v);
internal void ring_anew(View *v, b32 same_project);
internal void ring_mark_at(View *v, u32 i, f32 *x, f32 *y);
internal void ring_mini_click(View *v, f32 x, f32 y);
internal b32 ring_middle_seen(View *v, u32 i);
internal void draw_ring(View *v);
internal b32 tilt_wanted(View *v);
/* view_history.c: what the rest tells it, and asks of it */
/* view_chat.c */
internal void panels_toggle(View *v);
internal void chat_clear(View *v);
internal void chat_map_goes(View *v);
/* view_talk.c */
internal MapSaid *said_by(Talk *talk, MapNo no);
internal MapSaid const *map_said(View *v, MapNo no);
internal void hand_on(View *v, MapNo to, ViewCmdKind kind, u64 number, u32 line, String8 text);
internal b32 follows(View *v);
internal String8 middle_cut(View *v, Arena *arena, FontId font, f32 size, String8 s, f32 room);
internal MapSaid const *chat_map(View *v); /* the one it is about */
internal void log_leads_again(View *v);
internal b32 log_under(View *v, f32 x, f32 y);
internal void chat_line_leave(View *v);
internal void chat_place_settle(View *v);
internal b32 log_on(View *v);
internal b32 log_shown(View *v);
internal b32 chat_any(View *v);
/* view_start.c */
internal f64 chat_next(View *v, f64 now);
internal f64 start_next(View *v, f64 now);
internal void start_choose(View *v);
internal b32 start_ask(View *v);
internal b32 start_click(View *v, Hot const *h);
internal b32 start_ideas_shown(View *v);
internal void draw_start(View *v);
internal void draw_start_ideas(View *v, f32 x, f32 y, f32 w);
internal void start_state(View *v, Out *o);
internal b32 chat_on(View *v);
internal b32 chat_writes(View *v);
internal b32 chat_menu_under(View *v, f32 x, f32 y);
internal void chat_menu_scroll(View *v, f32 px);
/* view_log.c */
internal u32 log_count(View *v);
internal LogEntry *log_newest(View *v);
internal void log_clear(View *v);
internal void log_add_change(View *v, u32 at, b32 fresh, u8 change, f64 now);
internal b32 spot(View *v, f32 x, f32 y, f32 w, f32 h, u32 kind, u32 arg, SpotLit lit);
#define HELP_ROW 24                                    /* a shortcut's row */
internal void help_open(View *v);                      /* view_panels.c */
internal f32 bar_grab_at(f32 y, f32 bar_y, f32 bar_h); /* view_input.c */
internal b32 chat_hides(View *v, LogEntry const *e);
internal String8 chat_says(View *v, LogEntry *e);
internal b32 chat_taken(View *v, u64 number, u64 session);
#define CHAT_NOTE_LINES 4 /* what is said under one that waits: no more lines than that */
internal u64 chat_unwrap(String8 *text);
internal void chat_mail_said(View *v, u64 number, b32 dropped, f64 now);
internal b32 chat_same_turn(View *v, u64 session, String8 text);
internal void chat_heard(View *v, String8 from, u64 session, String8 text);
internal void chat_draw_head(View *v, f32 x, f32 y, f32 right);
/* what of it stands under the log */
typedef struct {
    f32 h;
    u32 lines; /* of the line one writes in */
    b32 reads; /* the sentence that the session may read the map */
    b32 tools; /* that it can show nothing yet */
    b32 about; /* what goes along */
} ChatFoot;
internal ChatFoot chat_foot(View *v, f32 w, f32 room);
internal u32 chat_wait_of(View *v, LogEntry const *e);
internal u32 chat_note_lines(View *v, Arena *arena, u32 k, f32 w, String8 *lines);
internal void chat_draw_note(View *v, u32 k, f32 x, f32 w, f32 tx, f32 y);
internal b32 chat_can_back(View *v, u32 k);
internal f32 reader_signs_h(View *v);
internal void chat_draw_foot(View *v, ChatFoot const *f, f32 x, f32 y, f32 w);
internal void chat_draw_menu(View *v, f32 x, f32 y, f32 w, f32 room);
internal void chat_state(View *v, Out *o);
/* view_reader.c */
internal void reader_state(View *v, Out *o);
internal f64 reader_next(View *v, f64 now);
internal void draw_reader_line(View *v);
internal void draw_reader_signs(View *v);
internal b32 reader_press(View *v, Hot *h);
internal void pause_turned(View *v);
internal void draw_pause(View *v, u32 at);
internal b32 halt_press(View *v, Hot *h);
internal void halt_state(View *v, Out *o);
internal void history_clear(View *v);
internal Camera camera_goal(View *v);
internal void history_keep(View *v);
internal void history_step(View *v);
internal void history_add(View *v);
internal void history_viewed(View *v, Camera was);
internal void history_selects(View *v, u32 node);
internal void history_index_came(View *v, b32 had_selection);
internal void history_came_to(View *v);
internal void history_begin(View *v);
internal String8 grain_name(View *v);
internal void history_follow(View *v, u32 node);
internal b32 history_asked(View *v, u32 to, b32 came);
internal void history_page_came(View *v);
internal void history_panel_came(View *v);
internal void history_go(View *v, int dir);
internal void history_jump(View *v, u32 at);
internal void history_state(View *v, Out *o);
internal String8 place_box(Place *p);
internal b32 trail_alone(View *v);                             /* view_trail.c */
internal void all_links_index_came(View *v, b32 same_project); /* view_all.c */
internal void all_links_grain_came(View *v);
internal void run_search(View *v);
/* view_find.c: what the rest asks of a search that asks the source */
internal void searched_add(View *v, u32 node);
internal void find_typed(View *v);
internal f64 find_next(View *v, f64 now);
internal f64 panel_next(View *v, f64 now);
internal u32 hits_all(View *v);
internal void lit_again(View *v);
internal u32 lit_show(View *v, String8 places);
internal void hit_pick(View *v, u32 k);
internal b32 hit_awaited(View *v);
internal void hit_again(View *v);
internal void hit_step(View *v, b32 down);
internal String8 no_hit_said(View *v);
internal f32 find_rows_h(View *v);
internal void draw_hits(View *v, f32 x, f32 y, f32 w);
internal void find_state_said(View *v, Out *o);
internal void trail_index_came(View *v);
internal Hot *hot_add(View *v, f32 x, f32 y, f32 w, f32 h, u32 kind, u32 arg);
/* view_editor.c: what the rest of the view asks of the editor */
internal void editor_press_hot(View *v, Hot *h, f32 x, f32 y, u32 clicks);
internal void editor_click_focus(View *v, Hot *on);
internal b32 editor_move(View *v, f32 x, f32 y);
internal b32 editor_release(View *v);
internal b32 editor_key(View *v, u32 key, u32 mods);
internal b32 editor_char(View *v, u8 c);
internal b32 editor_find_asked(View *v);
internal f32 choice_width(View *v, f32 fs, String8 name);
internal b32 editor_find_text(View *v, String8 s);
internal b32 editor_value_text(View *v, String8 s);
internal void type_into(View *v, TextBox *b, String8 s);
internal void find_changed(View *v);
internal String8 box_picked(TextBox const *b);
internal u32 text_places(String8 s);
internal void find_again(View *v);
internal void editor_value_drop(View *v);
internal String8 write_id(Arena *arena, String8 op);
internal Color value_colour(View *v);
internal void parts_make(View *v);
internal void panel_lead(View *v);
internal String8 panel_key_meant(EditorPanel *p);
internal u32 first_column(String8 line);
internal b32 part_has(EditorPanel *p, u32 line);
internal void draw_parts(View *v, f32 x, f32 y, f32 w);
internal void parts_open_to(View *v, u32 line);
internal b32 part_step(View *v, i32 by);
internal void part_pick(View *v, u32 which);
internal b32 fold_toggle(View *v, u32 line);
internal void parts_hide(View *v);
typedef struct LineDraw LineDraw;
internal void draw_fold(View *v, EditorText *tx, LineDraw const *d, String8 line, u32 li, u32 from);
internal u32 editor_cell_of(EditorText *tx, String8 edit_id);
internal void draw_value_field(View *v, String8 old, f32 x, f32 base, f32 wide, f32 adv, f32 left, f32 right);
internal b32 editor_over(View *v, f32 x, f32 y, b32 *panel);
/* view_line.c */
internal b32 box_with_keys(View *v, TextBox *b);
internal TextBox query_box(View *v);
internal TextBox list_box(View *v);
internal TextBox find_box(View *v);
internal TextBox value_box(View *v);
internal TextBox chat_box(View *v);
internal b32 caret_lit(View *v, Caret const *c);
internal f32 box_draw_line(View *v, TextBox *b, f32 fs, f32 x, f32 y, f32 h, f32 base, f32 room, Color ink);
internal BoxDid box_key(View *v, TextBox *b, u32 key, u32 mods);
internal b32 box_put(View *v, TextBox *b, String8 s, b32 typed);
internal void box_anew(TextBox *b);
internal void box_free(Caret *c);
internal BoxRow *box_rows(View *v, TextBox *b, f32 fs, f32 w, u32 *count);
internal void box_press(View *v, TextBox *b, f32 x, f32 y, u32 clicks, b32 picks);
internal b32 box_drag(View *v, TextBox *b, f32 x, f32 y);
internal void box_draw(View *v, TextBox *b, f32 fs, f32 x, f32 y, f32 w, f32 lh, u32 most, b32 keys);
internal void editor_state(View *v, Out *o);
internal void editor_index_came(View *v);
internal void editor_close(View *v);
internal void editor_toggle(View *v);
/* and its parts of the window they are in */
internal String8 editor_id(View *v);
internal String8 editor_tab(View *v);
internal u32 editor_rows(View *v, EditorText *tx);
internal f32 editor_cols(View *v, EditorText *tx);
internal b32 editor_bar_foot(View *v, EditorText *tx);
/* where the reader is in a text, to be found again when the same comes anew */
typedef struct {
    b32 on_cell;       /* the cursor is on one */
    String8 key;       /* its key (one without counts among those without) */
    String8 edit, dst; /* without a key: what it changes, or leads to, is what it is known by */
    u32 line, col;     /* the cursor's place */
    u32 nth;           /* which of the cells with that key */
    u32 alike;         /* how many there were with that key */
    u32 row;           /* the row of it */
    b32 at_end;        /* at its end, with the end in sight */
} ReaderPlace;
internal ReaderPlace editor_place(View *v, EditorText *tx, Arena *arena);
internal void editor_place_back(View *v, EditorText *tx, ReaderPlace const *was);
internal void editor_text_make(EditorText *tx, PageAnswer const *answer);
internal b32 editor_value_keep(View *v, EditorText *tx);
internal void editor_follow(View *v, EditorText *tx, u32 link);
internal void editor_sought_came(View *v);
internal b32 sought_by_link(View *v);
internal b32 editor_seeks(View *v, PageLink const *to, b32 found);
internal void editor_go(View *v, u32 at, PageLink const *to, b32 found);
internal b32 panel_of_cursor(View *v);
internal void panel_cell_moved(View *v);
internal b32 source_finds(View *v);
internal String8 source_name(View *v, Arena *arena);
internal b32 seek_id(View *v, String8 id);
internal b32 asked_waits(View *v);
internal b32 asked_due(View *v);
internal void asked_go(View *v);
internal EditorText *editor_keys_text(View *v);
internal void panel_drop(View *v);
internal void panel_hide(View *v);
internal void panel_hide_left(View *v);
internal void panel_show(View *v);
internal b32 panel_can_show(View *v, EditorText *tx, PagePos at);
internal b32 one_plain_line(String8 s); /* view_menu.c */
internal void panel_ask_anew(View *v);
internal void panel_set_closed(View *v, b32 closed);
internal u32 editor_pointer(View *v);
internal u32 path_up(View *v, u32 levels);
internal void editor_path_go(View *v, u32 which);
internal void editor_go_out(View *v);
internal void menu_path(View *v, u32 from, f32 x, f32 y);
internal void editor_show_kept(View *v);
internal void editor_stand(View *v);
internal void editor_map_room(View *v, f32 *w, f32 *h);
internal u32 node_pages(View *v, u32 i);
internal void pager_go(View *v, u32 k);
internal void pager_turn(View *v, i32 by, b32 to_end);
internal void layers_rebuild(View *v);
internal u32 place_find(View *v, String8 place);
internal void menu_do(View *v, u32 k);
internal void toggle_layer(View *v, u32 k);
internal void draw_moving(View *v);
internal b32 in_multi(View *v, u32 node);
internal u32 node_at(View *v, f32 px, f32 py);
internal u32 ref_at(View *v, u32 node, f32 px, f32 py);
internal u32 diff_at(View *v, u32 node, f32 px, f32 py);
internal u32 cut_at(View *v, u32 node, f32 px, f32 py);

/* ---- colours ---- */

/* The grounds cells stand on, six hues: the page's, and a step stronger the panel's, where there is little of each. In
 * such an order that neighbours are far apart for those, too, who see no red or no green, lighter and darker by turns.
 * And the paints for a text on them, a little darker (in the dark lighter), so that each is 4.5 to 1 on every one */
internal void tint_palette(Palette *p, b32 dark) {
    static u32 const page[2][PAGE_TONES] = { { 0xcce2fe, 0xc8f1f3, 0xc8ebc8, 0xffe3e6, 0xe8d7fe, 0xfcecc4 },
                                             { 0x224167, 0x013739, 0x503d01, 0x38244d, 0x234a26, 0x4e1c25 } };
    static u32 const panel[2][PAGE_TONES] = { { 0xbedafe, 0xb7edf0, 0xb8e6b8, 0xffdbde, 0xe2ccff, 0xfae4b0 },
                                              { 0x234877, 0x023f42, 0x5a4403, 0x42285b, 0x245427, 0x5c1f2a } };
    b32 d = dark != 0;
    for (u32 n = 0; n < PAGE_TONES; n++) {
        p->tint[0][n] = Rgb(page[d][n]);
        p->tint[1][n] = Rgb(panel[d][n]);
    }
    MemCopy(p->tint_paint, p->paint, sizeof(p->paint));
    p->tint_paint[Paint_Comment] = Rgb(dark ? 0xafbeb7 : 0x4e6057);
    p->tint_paint[Paint_String] = Rgb(dark ? 0xa5c98a : 0x35662b);
    p->tint_paint[Paint_Number] = Rgb(dark ? 0xe1b273 : 0x8a4a0d);
    p->tint_paint[Paint_Keyword] = Rgb(dark ? 0xd1abf2 : 0x7a3e9d);
    p->tint_paint[Paint_Type] = Rgb(dark ? 0x7fc8d0 : 0x1c646e);
}

internal Palette palette(b32 dark) {
    Palette p;
    if (!dark) {
        p.bg = Rgb(0xdce7e0);
        p.disc = Rgb(0xc3dacd);
        p.mini = Rgb(0x7fa894);
        p.dir[0] = Rgb(0xebf2ed);
        p.dir[1] = Rgb(0xe2ebe5);
        p.dir[2] = Rgb(0xf1f6f2);
        p.dir_line = Rgb(0x97b0a4);
        p.file = Rgb(0xfbfdfb);
        p.file_line = Rgb(0x86a295);
        p.leaf_line = Rgba(0x000000, 0.20f);
        p.ink = Rgb(0x13231d);
        p.dim = Rgb(0x4b6156);
        p.code = Rgb(0x1b2a24);
        p.comment = Rgb(0x5b7065);
        p.greek = Rgba(0x24382f, 0.30f);
        p.veil = Rgba(0xdce7e0, 0.66f);
        p.out = Rgb(0xc2410c);
        p.in = Rgb(0x1d6fd1);
        p.sel = Rgb(0x111111);
        p.panel = Rgb(0xfbfdfb);
        p.panel_line = Rgb(0x8aa497);
        p.link = Rgb(0x1a56a8);
        p.turn = Rgb(0x0f5c46);
        p.linked = Rgb(0x7a2fa8);
        p.glow = Rgb(0xd97706);
        p.hover = Rgba(0x000000, 0.07f);
        p.removed = Rgb(0xc62828);
        p.added = Rgb(0x2e7d32);
        p.heat = Rgb(0xc0186f);
        p.mark = Rgb(0x6d28d9);
        p.kinds[0] = Rgb(0x2563eb);
        p.kinds[1] = Rgb(0xd97706);
        p.kinds[2] = Rgb(0x16a34a);
        p.kinds[3] = Rgb(0xc026d3);
        p.kinds[4] = Rgb(0x0891b2);
        p.kinds[5] = Rgb(0xdc2626);
        p.kinds[6] = Rgb(0x65a30d);
        p.kinds[7] = Rgb(0x7c3aed);
        p.k_fn = Rgb(0xffffff);
        p.k_type = Rgb(0xe6eff9);
        p.k_enum = Rgb(0xece8f7);
        p.k_macro = Rgb(0xfbf1d6);
        p.k_var = Rgb(0xe4f2cd);
        p.k_text = Rgb(0xe9f0eb);
        p.k_inst = Rgb(0xf5e9ee);
        p.paint[0] = p.code;
        p.paint[Paint_Comment] = p.comment;
        p.paint[Paint_String] = Rgb(0x3f7a33);
        p.paint[Paint_Number] = Rgb(0xa1560f);
        p.paint[Paint_Keyword] = Rgb(0x7a3e9d);
        p.paint[Paint_Type] = Rgb(0x1f6f7a);
        p.paint[Paint_Heading] = p.ink;
        p.table_row = Rgb(0xf0f5f2);
    } else {
        p.bg = Rgb(0x0d1512);
        p.disc = Rgb(0x1d332a);
        p.mini = Rgb(0x4f7a68);
        p.dir[0] = Rgb(0x14201b);
        p.dir[1] = Rgb(0x18261f);
        p.dir[2] = Rgb(0x111b17);
        p.dir_line = Rgb(0x365045);
        p.file = Rgb(0x1b2924);
        p.file_line = Rgb(0x466559);
        p.leaf_line = Rgba(0xffffff, 0.15f);
        p.ink = Rgb(0xe0eae5);
        p.dim = Rgb(0x90a69b);
        p.code = Rgb(0xd2ddd7);
        p.comment = Rgb(0x829a8e);
        p.greek = Rgba(0xd2e0d9, 0.28f);
        p.veil = Rgba(0x0d1512, 0.68f);
        p.out = Rgb(0xff9a57);
        p.in = Rgb(0x6cb2ff);
        p.sel = Rgb(0xffffff);
        p.panel = Rgb(0x15211c);
        p.panel_line = Rgb(0x34493f);
        p.link = Rgb(0x8cc4ff);
        p.turn = Rgb(0x6fc7a6);
        p.linked = Rgb(0xc99bf2);
        p.glow = Rgb(0xffb020);
        p.hover = Rgba(0xffffff, 0.08f);
        p.removed = Rgb(0xff6b6b);
        p.added = Rgb(0x57c25e);
        p.heat = Rgb(0xff5cae);
        p.mark = Rgb(0xb794ff);
        p.kinds[0] = Rgb(0x60a5fa);
        p.kinds[1] = Rgb(0xfbbf24);
        p.kinds[2] = Rgb(0x4ade80);
        p.kinds[3] = Rgb(0xe879f9);
        p.kinds[4] = Rgb(0x22d3ee);
        p.kinds[5] = Rgb(0xf87171);
        p.kinds[6] = Rgb(0xa3e635);
        p.kinds[7] = Rgb(0xa78bfa);
        p.k_fn = Rgb(0x23332d);
        p.k_type = Rgb(0x243242);
        p.k_enum = Rgb(0x2e2a40);
        p.k_macro = Rgb(0x3a3320);
        p.k_var = Rgb(0x264a2c);
        p.k_text = Rgb(0x1d2a25);
        p.k_inst = Rgb(0x382a33);
        p.paint[0] = p.code;
        p.paint[Paint_Comment] = p.comment;
        p.paint[Paint_String] = Rgb(0xa5c98a);
        p.paint[Paint_Number] = Rgb(0xe0b070);
        p.paint[Paint_Keyword] = Rgb(0xc89bf0);
        p.paint[Paint_Type] = Rgb(0x7fc8d0);
        p.paint[Paint_Heading] = p.ink;
        p.table_row = Rgb(0x1c2a24);
    }
    p.change[Change_Plain] = p.change[Change_Written] = p.glow;
    p.change[Change_New] = p.added;
    p.change[Change_Removed] = p.removed;
    p.change[Change_Busy] = dark ? Rgb(0x74897f) : Rgb(0x8aa096);
    p.change[Change_Grew] = p.in;
    p.change[Change_Shrank] = p.mark;
    tint_palette(&p, dark);
    return p;
}

/* a change still lit on node i: how strongly (1 at first, 0 when gone) and
 * in what colour; false if none */
internal b32 change_lit(View *v, u32 i, f32 *alpha, Color *color) {
    if (v->changed[i] <= 0)
        return b_false;
    f64 age = v->now - v->changed[i], seconds = change_seconds(v->change[i]);
    if (age >= seconds)
        return b_false;
    *alpha = (f32)(1 - age / seconds);
    *color = v->pal.change[v->change[i] < Change_Count ? v->change[i] : Change_Plain];
    return b_true;
}

internal b32 kind_is(String8 kind, char const *list) {
    /* list: names separated by spaces */
    String8 l = Str8C(list);
    while (l.size) {
        String8 one = Str8Eat(&l, ' ');
        if (Str8Match(one, kind))
            return b_true;
    }
    return b_false;
}

internal b32 blink_on(View *v) {
    return fmod(v->now, 1.0) < BLINK_ON;
}

internal b32 tilt_reading(View *v);
internal b32 text_point(View *v, u32 node, f32 px, f32 py, b32 clamp, u32 *line, u32 *byte);
internal void text_copy(View *v);
internal b32 tsel_range(View *v, u32 *l0, u32 *b0, u32 *l1, u32 *b1);
internal String8 tsel_text(View *v, Arena *arena);

internal Color leaf_color(View *v, String8 kind) {
    Palette *p = &v->pal;
    if (kind_is(kind, "fn method function"))
        return p->k_fn;
    if (kind_is(kind, "struct union class data type interface"))
        return p->k_type;
    if (kind_is(kind, "enum namespace"))
        return p->k_enum;
    if (kind_is(kind, "macro"))
        return p->k_macro;
    if (kind_is(kind, "var const"))
        return p->k_var;
    if (kind_is(kind, "instance"))
        return p->k_inst;
    if (kind_is(kind, "text"))
        return p->k_text;
    if (kind_is(kind, "file"))
        return p->file;
    return p->k_fn;
}

/* ---- small things ---- */

internal f64 clamp01(f64 x) {
    return x < 0 ? 0 : x > 1 ? 1 : x;
}
internal f64 ease(f64 t) {
    t = clamp01(t);
    return t < 0.5 ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t);
}
/* What the wheel sets going glides to its end: which part of what is left it goes in dt seconds. Most of it in a tenth */
internal f64 glide_part(f64 dt) {
    return 1.0 - exp(-dt * 22.0);
}
internal f32 U(View *v, f32 px) {
    return px * v->window.ui;
}

internal Node *N(View *v, u32 i) {
    return &v->ix->nodes[i];
}

internal Box64 cur_box(View *v, u32 i) {
    if (!v->morphing)
        return v->box[i];
    f64 t = ease((v->now - v->morph_t0) / 0.35);
    Box64 a = v->from[i], b = v->box[i], r;
    r.x = a.x + (b.x - a.x) * t;
    r.y = a.y + (b.y - a.y) * t;
    r.w = a.w + (b.w - a.w) * t;
    r.h = a.h + (b.h - a.h) * t;
    return r;
}

internal b32 is_open(View *v, u32 i) {
    Node *n = N(v, i);
    if (n->first_child == NONE)
        return b_false;
    if (v->ring.on)
        return ring_shows_inside(v, i);
    Box64 b = cur_box(v, i);
    return sqrt(b.w * b.h) * v->s >= OPEN_PX * v->window.ui;
}

internal b32 inside(View *v, u32 a, u32 anc) {
    for (; a != NONE; a = N(v, a)->parent)
        if (a == anc)
            return b_true;
    return b_false;
}

internal b32 off_screen(View *v, u32 i) {
    if (v->ring.on)
        return b_false; /* (its lines run to it, wherever it is) */
    Box64 b = cur_box(v, i);
    f64 x = b.x * v->s + v->ox, y = b.y * v->s + v->oy;
    return x > v->W || y > v->H || x + b.w * v->s < 0 || y + b.h * v->s < 0;
}

/* for a name that is made up as it is shown: it is there until as many others were */
internal u8 *name_room(View *v) {
    return v->names[v->name_turn++ % ArrayCount(v->names)];
}

internal String8 display_name(View *v, u32 i) {
    Node *n = N(v, i);
    if (v->grp[i]) {
        /* a group is called after one of its members: say there are more */
        u8 *b = name_room(v);
        int len = n->child_count > 1 ? snprintf((char *)b, sizeof(v->names[0]), "%.*s +%u", (int)Min(n->name.size, 250),
                                                (char *)n->name.str, n->child_count - 1)
                                     : snprintf((char *)b, sizeof(v->names[0]), "%.*s", (int)Min(n->name.size, 250),
                                                (char *)n->name.str);
        return Str8(b, len);
    }
    if (n->name.size)
        return n->name;
    /* text between definitions has no name: say where it is */
    u32 f = v->file_of[i];
    if (f == NONE || f == i)
        return n->id;
    u8 *b = name_room(v);
    int len = snprintf((char *)b, sizeof(v->names[0]), "%.*s:%u", (int)Min(N(v, f)->name.size, 250),
                       (char *)N(v, f)->name.str, n->line0);
    return Str8(b, len);
}

/* a command queued for the app, its strings copied; when the queue is full
 * (the app hasn't run for 64 of them), it goes nowhere */
internal ViewCmd *command_in(View *v, u32 room, ViewCmdKind kind, String8 path, u32 line, String8 text) {
    if (v->cmd_count >= room)
        return &v->cmd_dropped;
    ViewCmd *c = &v->cmds[(v->cmd_head + v->cmd_count++) % ArrayCount(v->cmds)];
    MemZero(c, sizeof(*c));
    c->kind = kind;
    c->line = line;
    c->path = Str8Copy(v->cmd_arena, path);
    c->text = Str8Copy(v->cmd_arena, text);
    return c;
}

internal ViewCmd *command(View *v, ViewCmdKind kind, String8 path, u32 line, String8 text) {
    return command_in(v, ArrayCount(v->cmds) - CMDS_HANDED, kind, path, line, text);
}

/* one for a map by its number, which the window hands on at once. It has room also where those that wait fill the queue: a No is
 * never what goes nowhere */
internal ViewCmd *command_to(View *v, MapNo map, ViewCmdKind kind, String8 path, u32 line, String8 text) {
    ViewCmd *c = command_in(v, ArrayCount(v->cmds), kind, path, line, text);
    c->map = map;
    return c;
}

/* a command that says nothing more than what it is */
internal void ask(View *v, ViewCmdKind kind) {
    command(v, kind, Str8(0, 0), 0, Str8(0, 0));
}

ViewCmdKind View_PeekCommand(View *v) {
    return v->cmd_count ? v->cmds[v->cmd_head].kind : VCmd_None;
}
internal b32 command_waits(View *v, ViewCmdKind kind) {
    for (u32 i = 0; i < v->cmd_count; i++)
        if (v->cmds[(v->cmd_head + i) % ArrayCount(v->cmds)].kind == kind)
            return b_true;
    return b_false;
}
b32 View_TakeCommand(View *v, ViewCmdKind kind) {
    u32 kept = 0, cap = ArrayCount(v->cmds);
    for (u32 i = 0; i < v->cmd_count; i++) {
        ViewCmd c = v->cmds[(v->cmd_head + i) % cap];
        if (c.kind != kind)
            v->cmds[(v->cmd_head + kept++) % cap] = c;
    }
    b32 any = kept < v->cmd_count;
    v->cmd_count = kept;
    return any;
}

b32 View_HandsOn(View *v, ViewCmd *c) {
    u32 kept = 0, cap = ArrayCount(v->cmds);
    b32 any = b_false;
    for (u32 i = 0; i < v->cmd_count; i++) {
        ViewCmd at = v->cmds[(v->cmd_head + i) % cap];
        if (!any && at.map) {
            *c = at;
            any = b_true;
        } else
            v->cmds[(v->cmd_head + kept++) % cap] = at;
    }
    v->cmd_count = kept;
    return any;
}

void View_SetBusy(View *v, b32 busy) {
    v->proj_busy = busy;
}

/* the next command; its strings hold till the queue is empty again (the
 * call that finds it so clears them) */
ViewCmd View_NextCommand(View *v) {
    ViewCmd none = { 0 };
    if (!v->cmd_count) {
        ArenaClear(v->cmd_arena);
        v->cmd_head = 0;
        return none;
    }
    ViewCmd c = v->cmds[v->cmd_head];
    v->cmd_head = (v->cmd_head + 1) % ArrayCount(v->cmds);
    v->cmd_count--;
    return c;
}

void View_Toast(View *v, String8 text, f64 now) {
    v->toast_len = (u32)Min(text.size, sizeof(v->toast));
    MemCopy(v->toast, text.str, v->toast_len);
    v->toast_t0 = now;
    v->toast_news = v->toast_bad = b_false;
}

/* what was refused, or could not be done, and why */
void View_ToastBad(View *v, String8 text, f64 now) {
    View_Toast(v, text, now);
    v->toast_bad = b_true;
}

/* A note of what happened by itself (the map was updated). Said once and not again until the map was still for ten seconds: the
 * map of a running program changes all the time, and the note would stand over it for as long. It does not take the place of one
 * that answers what the reader just did */
void View_ToastNews(View *v, String8 text, f64 now) {
    b32 said = now < v->news_after;
    b32 answer_up = v->toast_len && !v->toast_news && now - v->toast_t0 < 3.4;
    if (answer_up && !said)
        return; /* (the next one says it) */
    v->news_after = now + 10;
    if (said)
        return;
    View_Toast(v, text, now);
    v->toast_news = b_true;
}

/* does the map offer it: Source_Files, or one of Source_Edits? */
internal b32 map_can(View *v, u32 what) {
    return !(v->cannot & what);
}

/* are its nodes files, and what is in them? Else its words and numbers are its source's, and nothing is known of them */
internal b32 of_files(View *v) {
    return map_can(v, Source_Files);
}

#include "view_kept.c"

/* ---- text broken into lines ---- */

/* the character at s[at] and its length in bytes */
internal u32 utf8_at(String8 s, usize at, usize *len) {
    u8 c = s.str[at];
    usize n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    if (at + n > s.size)
        n = s.size - at;
    u32 cp = n == 1 ? c : c & (0xff >> (n + 1));
    for (usize i = 1; i < n; i++)
        cp = cp << 6 | (s.str[at + i] & 63);
    *len = n ? n : 1;
    return cp;
}

/* How many bytes of a text to show when no more than `max` may be: all of
 * it, or cut where a character ends, never inside one (a name in Chinese
 * cut by bytes ends in a broken character). */
internal usize text_cut(String8 s, usize max) {
    if (s.size <= max)
        return s.size;
    usize n = max;
    while (n > 0 && (s.str[n] & 0xc0) == 0x80)
        n--;
    return n;
}

/* the same for the end of a text: where its last `max` bytes begin, at the start of a character */
internal usize text_tail(String8 s, usize max) {
    if (s.size <= max)
        return 0;
    usize at = s.size - max;
    while (at < s.size && (s.str[at] & 0xc0) == 0x80)
        at++;
    return at;
}

/* Chinese, Japanese, Korean and their punctuation: a line may end between any two */
internal b32 wide_char(u32 cp) {
    return cp >= 0x2e80 && cp < 0xa000   ? b_true
           : cp >= 0xac00 && cp < 0xd7b0 ? b_true
           : cp >= 0xf900 && cp < 0xfb00 ? b_true
                                         : cp >= 0xff00 && cp < 0xffef;
}

/* Lines no wider than `room` (the first: `first`): broken at spaces, at
 * line ends, and between wide characters; a word too long for a line is
 * cut where the room ends. */
internal u32 wrap_text(View *v, FontId font, f32 fs, String8 text, f32 first, f32 room, String8 *lines, u32 max) {
    u32 count = 0;
    while (text.size && count < max) {
        String8 para = Str8Eat(&text, '\n');
        do {
            f32 width = count ? room : first;
            usize at = 0, brk = 0, skip = 0; /* the last place it may break, and what is dropped there */
            while (at < para.size) {
                usize len;
                u32 cp = utf8_at(para, at, &len);
                if (cp == ' ') {
                    brk = at;
                    skip = 1;
                } else if (wide_char(cp) && at) {
                    brk = at;
                    skip = 0;
                }
                if (v->g->text_width(v->g->ctx, font, fs, Str8Prefix(para, at + len)) > width && at) {
                    if (!brk) {
                        brk = at;
                        skip = 0;
                    } /* no break: cut where it no longer fits */
                    break;
                }
                at += len;
            }
            usize end = at >= para.size ? para.size : brk;
            lines[count++] = Str8Prefix(para, end);
            para = Str8Skip(para, Min(para.size, end + (at >= para.size ? 0 : skip)));
        } while (para.size && count < max);
    }
    return count;
}

/* ---- file text ---- */

/* a file elsewhere, not here yet: asked for with the others this frame wants (View_TakeWanted) */
internal void want_file(View *v, u32 file) {
    for (u32 k = 0; k < v->wanted_count; k++)
        if (v->wanted[k] == file)
            return;
    if (v->wanted_count < ArrayCount(v->wanted))
        v->wanted[v->wanted_count++] = file;
}

/* A file elsewhere that was here before a change came for it: what it was,
 * shown till the new one comes, so nothing that shows it goes blank and
 * back. Copied: the project's own may be cleared while this is drawn. False
 * if it was never here */
internal b32 file_text_stale(View *v, u32 file, FileText *ft) {
    String8 was;
    Paint *paints;
    u32 count;
    if (!Proj_Stale(v->proj, N(v, file)->id, &was, &paints, &count))
        return b_false;
    ft->stale = b_true;
    ft->text = Str8Copy(v->ix_arena, was);
    ft->paints = PushArray(v->ix_arena, Paint, count + 1);
    if (count)
        MemCopy(ft->paints, paints, sizeof(Paint) * count);
    ft->paint_count = count;
    return b_true;
}

/* the file as the project has it now: text, colours, and what differs from the last commit */
internal void file_text_held(View *v, u32 file, FileText *ft) {
    if (!v->proj)
        return;
    String8 id = N(v, file)->id;
    /* copied, all three: the project clears its own when it next looks at git, or when a source says its index whole */
    ft->text = Str8Copy(v->ix_arena, Proj_Text(v->proj, id));
    Paint *paints = Proj_Paint(v->proj, id, &ft->paint_count);
    ft->paints = PushArray(v->ix_arena, Paint, ft->paint_count + 1);
    if (ft->paint_count)
        MemCopy(ft->paints, paints, sizeof(Paint) * ft->paint_count);
    ft->hunks = Proj_Hunks(v->proj, v->ix_arena, id, &ft->hunk_count);
}

/* where each of its lines starts */
internal void file_text_lines(View *v, FileText *ft) {
    u32 count = 1;
    for (usize i = 0; i < ft->text.size; i++)
        count += ft->text.str[i] == '\n';
    ft->line_at = PushArrayNoZero(v->ix_arena, u32, count + 1);
    u32 l = 0;
    ft->line_at[l++] = 0;
    for (usize i = 0; i < ft->text.size; i++)
        if (ft->text.str[i] == '\n')
            ft->line_at[l++] = (u32)i + 1;
    ft->line_at[l] = (u32)ft->text.size;
    ft->lines = l;
}

/* A file's text for drawing, kept till the index changes. 0 when it is not
 * to be had this frame: another thread is at the project, or it is
 * elsewhere and has not come yet (it is asked for). */
internal FileText *file_text(View *v, u32 file) {
    if (file == NONE)
        return 0;
    FileText *kept = v->text[file];
    if (kept && !kept->stale && !kept->carried)
        return kept;
    if (v->proj_busy)
        return kept; /* another thread is at the project: what there is, till the next frame after it */
    b32 here = !v->proj || Proj_Held(v->proj, N(v, file)->id);
    if (kept && !here) {
        /* what it was, still: the new one hasn't come. One taken over from the index before has not been asked for yet;
         * if nothing says that it changed, it needn't be */
        if (kept->carried && kept->old)
            want_file(v, file);
        return kept;
    }
    FileText *ft = PushStruct(v->ix_arena, FileText);
    if (here)
        file_text_held(v, file, ft);
    else {
        want_file(v, file);
        if (!file_text_stale(v, file, ft))
            return 0;
    }
    file_text_lines(v, ft);
    v->text[file] = ft;
    return ft;
}

internal String8 file_line(FileText *ft, u32 li) { /* 0-based; without its line end */
    if (li >= ft->lines)
        return Str8(0, 0);
    String8 s = Str8Substr(ft->text, ft->line_at[li], ft->line_at[li + 1]);
    while (s.size && (s.str[s.size - 1] == '\n' || s.str[s.size - 1] == '\r'))
        s.size--;
    return s;
}

/* ---- camera ---- */

/* is there a card of lines and layers? Not on a map with neither */
internal b32 has_layers_card(View *v) {
    return v->type_count || v->layer_count || v->hub_count;
}

/* The part of the window the cards leave free, from side to side: what is
 * gone to should be seen there, not under a card. By which cards there are,
 * not by how tall they stand now: a card that folds or grows moves nothing.
 *
 *   beside_panel   a place is being looked at: the panel that describes it
 *                  is on the left. The log takes the same room, if there is one
 */
internal b32 has_log(View *v) {
    return v->talk->front == v->no && (follows(v) || v->talk->chat.to.id_len);
}

internal void free_span(View *v, b32 beside_panel, f64 W, f64 *left, f64 *right) {
    *left = 0;
    *right = 0;
    if (v->look.panels_hidden || W <= 900 * v->window.ui)
        return; /* a narrow window: the cards are over the map anyway */

    if (beside_panel || has_log(v))
        *left = (LEFT_W + 24) * v->window.ui;

    /* the cards of the top row, from the right edge: the lines and layers,
     * then what a source counts */
    if (has_layers_card(v))
        *right += (LAYERS_W + 10) * v->window.ui;
    if (v->stat_count)
        *right += (STATS_W + 10) * v->window.ui;
    if (*right > 0)
        *right += (12 + 12) * v->window.ui; /* the window's edge, and air before the map */

    /* too little left between them to see anything in: the cards on the
     * right are the ones that can be folded, so it is their side given up */
    if (W - *left - *right < W * 0.3)
        *right = 0;
}

internal void fit_box(View *v, Box64 b, f64 max_scale, f64 *s, f64 *cx, f64 *cy) {
    f64 W = v->W > 1 ? v->W : 1280, H = v->H > 1 ? v->H : 800;
    f64 left, right;
    free_span(v, max_scale > 0, W, &left, &right);

    /* (a source may give its map no size: such a box is taken as a letter large, there is no scale to it else) */
    f64 sc = Min((W - left - right) * 0.84 / Max(b.w, 1.0), H * 0.84 / Max(b.h, 1.0));
    if (max_scale > 0 && sc > max_scale)
        sc = max_scale;

    /* the box's middle at the middle of the free part, which is off the
     * window's middle by half the difference of the two sides */
    *s = sc;
    *cx = b.x + b.w / 2 - (left - right) / (2 * sc);
    *cy = b.y + b.h / 2;
}

internal void camera_set(View *v, f64 s, f64 cx, f64 cy) {
    v->s = s;
    v->ox = v->W / 2 - cx * s;
    v->oy = v->H / 2 - cy * s;
}

/* as near as one can zoom */
internal f64 nearest_scale(View *v) {
    return 40 * v->window.ui;
}

/* all of the map, or of the ring, just fills the window */
internal f64 whole_scale(View *v) {
    Box64 b = whole_box(v);
    return Min(v->W / Max(b.w, 1.0), v->H / Max(b.h, 1.0));
}

internal f64 reading_scale(View *v) {
    return 7.5 * v->window.ui;
}

/* the camera flies from where it is to scale s, centred on cx, cy */
internal void fly_to(View *v, f64 s, f64 cx, f64 cy) {
    v->fly_s0 = v->s;
    v->fly_cx0 = (v->W / 2 - v->ox) / v->s;
    v->fly_cy0 = (v->H / 2 - v->oy) / v->s;
    v->fly_s1 = s;
    v->fly_cx1 = cx;
    v->fly_cy1 = cy;
    v->fly_t0 = v->now;
    v->flying = b_true;
}

internal void fly_to_box(View *v, Box64 b, f64 max_scale) {
    v->zoom_to = 0;
    f64 s, cx, cy;
    if (v->ring.on) /* (a box of the map isn't there: all of the ring) */
        b = whole_box(v);
    fit_box(v, b, max_scale, &s, &cx, &cy);
    fly_to(v, s, cx, cy);
}

/* ---- selection ---- */

internal int cmp_rel(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Rel const *x = a, *y = b;
    if (x->count != y->count)
        return x->count > y->count ? -1 : 1;
    return (x->node > y->node) - (x->node < y->node);
}

internal u32 top_rels(View *v, Rel *list, u32 count, Rel *top, u32 *distinct) {
    v->touched_count = 0;
    for (u32 i = 0; i < count; i++) {
        if (!v->type_on[list[i].type])
            continue;
        if (!v->acc[list[i].node])
            v->touched[v->touched_count++] = list[i].node;
        v->acc[list[i].node] += list[i].count;
        if (!list[i].far)
            v->acc_near[list[i].node] = 1;
    }
    ArenaTemp scratch = ScratchGet(0, 0);
    Rel *all = PushArrayNoZero(scratch.arena, Rel, v->touched_count + 1);
    for (u32 i = 0; i < v->touched_count; i++) {
        all[i].node = v->touched[i];
        all[i].count = v->acc[v->touched[i]];
        all[i].type = 0;
        all[i].far = !v->acc_near[v->touched[i]];
        v->acc[v->touched[i]] = 0;
        v->acc_near[v->touched[i]] = 0;
    }
    if (v->touched_count > 1)
        Sort(all, v->touched_count, sizeof(Rel), cmp_rel, 0);
    u32 n = v->touched_count;
    for (u32 i = 0; i < n; i++)
        top[i] = all[i];
    *distinct = v->touched_count;
    ScratchRelease(scratch);
    return n;
}

/* Everything `node` reaches along the lines that are switched on (or, with
 * `back`, everything that reaches it), each step from a place or from
 * something inside it. The nearer, the higher its count, so the nearest
 * are the ones drawn in full. */
/* the edge type of the lines layer that is on, or NONE: while one is, its lines are the ones shown */
internal u32 layer_lines_type(View *v) {
    for (u32 k = 0; k < v->layer_count; k++) {
        if (!v->layers[k].on || v->layers[k].drawing != 4)
            continue; /* Draw_Lines */
        for (u32 t = 0; t < v->type_count; t++)
            if (Str8Match(v->types[t], Str8(v->layers[k].name, v->layers[k].name_len)))
                return t;
    }
    return NONE;
}

internal u32 reach_fill(View *v, u32 node, b32 back, Rel *list) {
    Index *ix = v->ix;
    u32 n = ix->node_count, count = 0;
    ArenaTemp scratch = ScratchGet(0, 0);
    Arena *arena = scratch.arena;
    u32 *first = PushArray(arena, u32, n + 2);
    u8 *type_of = PushArray(arena, u8, ix->edge_count + 1); /* 1 + type, 0: not walked */
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (e->type_id == Edge_Cochange || e->src == NONE || e->dst == NONE)
            continue;
        /* a header that declares a function does not depend on it: else all who include the header would */
        if (e->type_id == Edge_Declare)
            continue;
        u32 type = 0;
        while (type < v->type_count && !Str8Match(v->types[type], e->type))
            type++;
        if (type == v->type_count || !v->type_on[type])
            continue;
        /* what nearly everything uses is left out, or all would reach all
         * through it; but not when it is the very thing asked about, whose
         * users are the answer */
        b32 asked_about = e->dst == node || inside(v, e->dst, node);
        if (v->hub[e->dst] && !v->show_hubs && !asked_about)
            continue;
        type_of[i] = (u8)(type + 1);
        for (u32 at = back ? e->dst : e->src; at != NONE; at = N(v, at)->parent)
            first[at + 1]++;
    }
    for (u32 i = 0; i < n; i++)
        first[i + 1] += first[i];
    u32 *fill = PushArrayNoZero(arena, u32, n + 1);
    MemCopy(fill, first, sizeof(u32) * n);
    u32 *to = PushArrayNoZero(arena, u32, first[n] + 1);
    u8 *tt = PushArrayNoZero(arena, u8, first[n] + 1);
    for (u32 i = 0; i < ix->edge_count; i++) {
        if (!type_of[i])
            continue;
        Edge *e = &ix->edges[i];
        for (u32 at = back ? e->dst : e->src; at != NONE; at = N(v, at)->parent) {
            tt[fill[at]] = type_of[i];
            to[fill[at]++] = back ? e->src : e->dst;
        }
    }
    u32 *depth = PushArray(arena, u32, n + 1);
    u32 *queue = PushArrayNoZero(arena, u32, n + 1);
    u32 head = 0, tail = 0;
    queue[tail++] = node;
    depth[node] = 1;
    while (head < tail) {
        u32 x = queue[head++];
        for (u32 k = first[x]; k < first[x + 1]; k++) {
            u32 d = to[k];
            if (depth[d] || inside(v, d, node) || inside(v, node, d) || inside(v, d, x) || inside(v, x, d))
                continue;
            depth[d] = depth[x] + 1;
            queue[tail++] = d;
            Rel *r = &list[count++];
            r->node = d;
            r->type = (u32)(tt[k] - 1);
            r->far = depth[d] > 2;
            r->count = depth[d] == 2 ? 1000 : 1000 / depth[d] + 1;
        }
    }
    ScratchRelease(scratch);
    return count;
}

/* the nearest box around the node that something outside of it leads to; NONE: there is none */
internal u32 used_around(View *v, u32 node) {
    Index *ix = v->ix;
    u32 best = NONE;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (e->src == NONE || e->dst == NONE || e->dst == node || e->dst == ix->root || !inside(v, node, e->dst) ||
            inside(v, e->src, e->dst) || Idx_IsLayer(ix, e->type))
            continue;
        if (best == NONE || inside(v, e->dst, best))
            best = e->dst;
    }
    return best;
}

/* Another box selected than the one that is, or none, is a step of the reader's ([ goes back over it, view_history.c),
 * but for what sets hist.moves meanwhile */
internal void select_node(View *v, u32 node) {
    history_selects(v, node);
    if (!v->trail_kept) { /* (then it is only a new index: nothing the reader did) */
        View_AskedDrop(v);
        v->chosen_len = v->shown_len = v->lit_count = 0;
        /* places picked together are the selection while it is one of them. Gone
         * elsewhere (a search, a step, an agent), they are let go: Delete would
         * else take them, out of sight, and not what is selected */
        if (!in_multi(v, node))
            v->multi_count = 0;
    }
    if (node != v->sel.at) {
        v->info_scroll = 0;
        v->rel_open[0] = v->rel_open[1] = b_false;
    }
    hold(v, &v->sel, node);
    v->way_count = 0;
    trail_selected(v, node);
    v->out_count = v->in_count = v->use_count = 0;
    v->in_around = NONE;
    v->use_at = NONE;
    v->out_top_count = v->in_top_count = 0;
    v->sel_id = Str8(v->sel_id_buf, 0);
    if (node == NONE || !v->ix)
        return;
    String8 id = N(v, node)->id;
    usize n = Min(id.size, sizeof(v->sel_id_buf));
    MemCopy(v->sel_id_buf, id.str, n);
    v->sel_id = Str8(v->sel_id_buf, n);
    Index *ix = v->ix;
    u32 only = layer_lines_type(v);
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        b32 a = inside(v, e->src, node), b = inside(v, e->dst, node);
        u32 type = 0;
        while (type < v->type_count && !Str8Match(v->types[type], e->type))
            type++;
        if (type == v->type_count)
            continue;
        if (only != NONE && type != only)
            continue;
        b32 undirected = e->type_id == Edge_Cochange || type == only;
        /* what everything uses says nothing about this place in particular */
        if (a && !b && v->hub[e->dst] && !v->show_hubs)
            continue;
        if (a && !b) {
            Rel *r = &v->out[v->out_count++];
            r->node = e->dst;
            r->count = e->count;
            r->type = type;
            r->far = b_false;
        } else if (b && !a) {
            Rel *r = undirected ? &v->out[v->out_count++] : &v->in[v->in_count++];
            r->node = e->src;
            r->count = e->count;
            r->type = type;
            r->far = b_false;
        }
    }
    if (!of_files(v) && !v->in_count)
        v->in_around = used_around(v, node);
    v->in_unclear = of_files(v) && Idx_Unclear(ix, node);
    /* where, in the code, the selection is named by what uses it, and
     * names what it uses: the exact places its lines stand for */
    if (only == NONE) {
        for (u32 k = 0; k < ix->ref_count; k++) {
            Ref *r = &ix->refs[v->ref_order[k]];
            if (r->src == NONE || r->dst == NONE || r->src == r->dst)
                continue;
            b32 a = inside(v, r->src, node), b = inside(v, r->dst, node);
            if (a == b || (a && v->hub[r->dst] && !v->show_hubs))
                continue;
            u32 type = 0;
            while (type < v->type_count && !Str8Match(v->types[type], r->type))
                type++;
            if (type == v->type_count)
                continue;
            v->use_type[v->use_count] = (u8)type;
            v->uses[v->use_count++] = k;
        }
    }
    if (v->reach && only == NONE) {
        v->out_count = reach_fill(v, node, b_false, v->out);
        v->in_count = reach_fill(v, node, b_true, v->in);
    }
    v->out_top_count = top_rels(v, v->out, v->out_count, v->out_top, &v->out_distinct);
    v->in_top_count = top_rels(v, v->in, v->in_count, v->in_top, &v->in_distinct);
}

/* what to fit when going to a node: a piece of code by its text, since its
 * box may be wider (as wide as its neighbours in a stack) */
internal Box64 focus_box(View *v, u32 node) {
    Box64 b = v->box[node];
    Node *n = N(v, node);
    if (n->first_child == NONE && n->ncol) {
        f64 w = n->ncol * n->colw + (n->ncol - 1) * 4.0 + 4.0;
        if (w < b.w)
            b.w = w;
    }
    return b;
}

/* to a node, all of it in the window; a text that would be too small to read so: to its beginning, or to the
 * column and line at a point of the map (x, y; 0: none was aimed at) (view_map.c) */
internal void look_at(View *v, u32 node, f64 const *spot, b32 animate);

internal void go_to_spot(View *v, u32 node, f64 const *spot, b32 animate) {
    if (node == NONE)
        return;
    select_node(v, node);
    look_at(v, node, spot, animate);
}

internal void go_to(View *v, u32 node, b32 animate) {
    go_to_spot(v, node, 0, animate);
}

/* ---- the view made, and what the app sets on it ---- */

/* lopan's words for how fine a map of files is cut, in this order: each has a name and a sentence in the reader's language
 * (draw_grain_menu) */
internal char const *grain_words[] = { "file", "interface", "def", "block" };

internal u32 grain_word(String8 word) {
    for (u32 i = 0; i < ArrayCount(grain_words); i++)
        if (Str8Match(word, Str8C(grain_words[i])))
            return i;
    return NONE;
}

void View_TalkClear(View *v) {
    log_clear(v);
    chat_clear(v);
}

/* (nothing else is in that arena, and a page pays for what is reserved) */
Talk *Talk_Make(void) {
    return PushStruct(ArenaAlloc(sizeof(Talk) + KB(64)), Talk);
}

View *View_MakeIn(Talk *talk, MapNo no) {
    Arena *arena = ArenaAlloc(GB(1));
    View *v = PushStruct(arena, View);
    v->talk = talk;
    v->no = no;
    Assert(no && talk->map_count < VIEW_MAPS_MOST);
    b32 first = talk->map_count == 0;
    talk->maps[talk->map_count++] = (MapSaid){ .no = no, .seen = first };
    if (first)
        talk->front = talk->works = no;
    v->hist.to = v->hist.cut_for = NONE;
    v->arena = arena;
    v->ix_arena = ArenaAlloc(GB(16));
    v->cmd_arena = ArenaAlloc(GB(1));
    v->window = (ViewWindow){ .ui = 1, .left_pans = b_true };
    v->look = Look_Fresh();
    hold(v, &v->sel, NONE);
    hold(v, &v->hover, NONE);
    v->hover_ref = NONE;
    v->flash_ref = NONE;
    v->use_at = NONE;
    v->hover_diff = NONE;
    hold(v, &v->hover_cut, NONE);
    hold(v, &v->moving, NONE);
    hold(v, &v->drop, NONE);
    hold(v, &v->down_node, NONE);
    hold(v, &v->tsel_node, NONE);
    v->pal = palette(b_false);
    v->sel_id = Str8(v->sel_id_buf, 0);
    View_SetGrains(v, Str8(0, 0));
    v->grain = grain_word(Str8Lit("def"));
    return v;
}

View *View_Make(void) {
    return View_MakeIn(Talk_Make(), 1);
}

b32 View_OnTalk(View *v, f32 x, f32 y) {
    Hot *h = hot_at(v, x, y);
    return log_under(v, x, y) ||
           (h && (h->kind == Hot_ReaderAnswer || h->kind == Hot_Start || h->kind == Hot_LinkFolder));
}

void View_RoomShared(View *v) {
    v->room_shared = b_true;
}

b32 View_Dragged(View *v) {
    return v->down || v->mid_pan;
}

b32 View_IsRead(View *v) {
    b32 read = b_false;
    for (u32 k = 0; k < v->reader_count; k++)
        read |= v->readers[k].may == Read_Yes;
    return read;
}

b32 View_Writes(View *v, b32 last) {
    b32 named = v->searching && v->prompt != Prompt_Search && v->query_len;
    return named || v->editor.cell.typing || (last && v->talk->chat.text_len);
}

void View_Release(View *v) {
    Talk *talk = v->talk;
    chat_map_goes(v);
    View_Clear(v);
    MapSaid *said = said_by(talk, v->no); /* (the last one takes its row) */
    *said = talk->maps[talk->map_count - 1];
    talk->map_count--;
    if (talk->front == v->no)
        talk->front = talk->map_count ? talk->maps[0].no : 0;
    if (talk->works == v->no)
        talk->works = talk->front;
    Editor *e = &v->editor;
    Caret *carets[] = { &v->list_caret, &v->query_caret, &e->cell.caret, &e->find.caret };
    for (u32 i = 0; i < ArrayCount(carets); i++)
        box_free(carets[i]);
    Arena *own[] = { v->linked_arena, e->text.arena, e->panel.text.arena, e->find.arena,
                     e->sent_arena,   v->find_arena, v->stats_arena,      v->cmd_arena };
    for (u32 i = 0; i < ArrayCount(own); i++)
        if (own[i])
            ArenaRelease(own[i]);
    ArenaRelease(v->arena); /* it itself is in it */
}

void View_SetWindow(View *v, ViewWindow const *window) {
    v->window = *window;
    if (v->window.ui <= 0.25f)
        v->window.ui = 1;
    v->pal = palette(v->window.dark);
    if (v->window.left_pans)
        hold(v, &v->tsel_node, NONE);
}

void View_Settings(View *v, ViewSetting *rows, u32 count) {
    v->setting_count = Min(count, (u32)ArrayCount(v->settings));
    for (u32 i = 0; i < v->setting_count; i++) {
        v->settings[i].key_len = (u32)Min(rows[i].key.size, sizeof(v->settings[i].key));
        v->settings[i].value_len = (u32)Min(rows[i].value.size, sizeof(v->settings[i].value));
        v->settings[i].hint_len = (u32)Min(rows[i].hint.size, sizeof(v->settings[i].hint));
        MemCopy(v->settings[i].key, rows[i].key.str, v->settings[i].key_len);
        MemCopy(v->settings[i].value, rows[i].value.str, v->settings[i].value_len);
        MemCopy(v->settings[i].hint, rows[i].hint.str, v->settings[i].hint_len);
        v->settings[i].text = rows[i].text;
    }
}

void View_SetFollow(View *v, b32 follow) {
    v->look.follow = follow;
}
b32 View_Following(View *v) {
    return v->look.follow;
}
b32 View_Paused(View *v) {
    return v->paused;
}
void View_SetFeedFolded(View *v, b32 folded) {
    v->talk->log.folded = folded;
}
void View_SetTouch(View *v, b32 touch) {
    v->touch = touch;
}
void View_SetLines(View *v, LongLines lines) {
    v->lines = lines;
}
void View_Fling(View *v, f32 vx, f32 vy) {
    /* too slow to be a flick: the map stays where the finger left it */
    if (vx * vx + vy * vy < U(v, 300) * U(v, 300))
        return;
    v->fling_vx = vx;
    v->fling_vy = vy;
    v->flying = b_false;
    v->zoom_to = 0;
}

void View_SetGrains(View *v, String8 words) {
    if (!Str8Trim(words).size)
        words = Str8Lit("file interface def block");
    v->grain_count = 0;
    v->grains_known = b_true;
    usize used = 0;
    while (words.size && v->grain_count < ArrayCount(v->grains)) {
        String8 w = Str8Eat(&words, ' ');
        if (!w.size || used + w.size > sizeof(v->grains_buf))
            continue;
        MemCopy(v->grains_buf + used, w.str, w.size);
        v->grains[v->grain_count++] = Str8(v->grains_buf + used, w.size);
        used += w.size;
        v->grains_known = v->grains_known && grain_word(w) != NONE;
    }
    /* a source begins with the one its map is cut at; those of lopan's stand in their own order all the same */
    for (u32 i = 1; v->grains_known && i < v->grain_count; i++)
        for (u32 k = i; k > 0 && grain_word(v->grains[k]) < grain_word(v->grains[k - 1]); k--) {
            String8 w = v->grains[k];
            v->grains[k] = v->grains[k - 1];
            v->grains[k - 1] = w;
        }
}

void View_SetGrainsMissing(View *v, String8 lines) {
    v->missing_count = 0;
    usize used = 0;
    while (lines.size && v->missing_count < ArrayCount(v->missing)) {
        String8 line = Str8Trim(Str8Eat(&lines, '\n'));
        if (!line.size || used + line.size > sizeof(v->missing_buf))
            continue;
        MemCopy(v->missing_buf + used, line.str, line.size);
        String8 needs = Str8(v->missing_buf + used, line.size);
        String8 name = Str8Eat(&needs, ' ');
        b32 there = b_false;
        for (u32 i = 0; i < v->grain_count; i++)
            there = there || Str8Match(v->grains[i], name);
        if (there)
            continue; /* it can be had after all */
        v->missing[v->missing_count].name = name;
        v->missing[v->missing_count++].needs = Str8Trim(needs);
        used += line.size;
    }
}

String8 View_GrainsMissing(View *v, Arena *arena) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    for (u32 i = 0; i < v->missing_count; i++)
        OutF(&o, "%.*s %.*s\n", Str8Expand(v->missing[i].name), Str8Expand(v->missing[i].needs));
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

void View_SetCan(View *v, u32 can) {
    v->cannot = ~can & (Source_Files | Source_Edits);
    if (v->cannot & Source_Move)
        v->edit_mode = b_false;
}

/* before something that not every map offers: does this one? Where not, it says so */
internal b32 can_here(View *v, u32 what) {
    if (map_can(v, what))
        return b_true;
    View_Toast(v, TR("this map doesn't offer that"), v->now);
    return b_false;
}

/* which of the grains this is, by its place in the list. One that isn't there is the one a map opens at: `def` among lopan's
 * own, else the first */
internal u32 grain_number(View *v, String8 grain) {
    u32 at = 0;
    for (u32 i = 0; i < v->grain_count; i++)
        if (v->grains_known && Str8Match(v->grains[i], Str8Lit("def")))
            at = i;
    for (u32 i = 0; i < v->grain_count; i++)
        if (Str8Match(v->grains[i], grain))
            at = i;
    return at;
}

/* the grain the map is cut at, by its name */
internal String8 grain_name(View *v) {
    return v->grain < v->grain_count ? v->grains[v->grain] : Str8(0, 0);
}

void View_CutAnew(View *v) {
    v->cut_anew = b_true;
}

void View_SetGrain(View *v, String8 grain) {
    u32 before = v->grain;
    v->grain = grain_number(v, grain);
    if (v->grain != before)
        all_links_grain_came(v); /* another cut of the map: it starts as its source says */
}

Color View_Background(View *v) {
    return v->pal.bg;
}
u64 View_IndexTurn(View *v) {
    return v->index_turn;
}
Index *View_Index(View *v) {
    return v->ix;
}
String8 View_Selection(View *v) {
    return v->sel_id;
}

void View_Viewport(View *v, f64 *x0, f64 *y0, f64 *x1, f64 *y1, f64 *scale, f64 *open_px) {
    /* the bounds of the last frame drawn; before any, the window */
    b32 drawn = v->vx1 > v->vx0 && v->vy1 > v->vy0;
    f64 fx0 = drawn ? v->vx0 : 0, fy0 = drawn ? v->vy0 : 0;
    f64 fx1 = drawn ? v->vx1 : v->W, fy1 = drawn ? v->vy1 : v->H;
    f64 s = v->s > 0 ? v->s : 1;
    if (v->ring.on) { /* all of the map is in sight, and nothing of what is in its boxes */
        Box64 b = v->ix ? v->box[v->ix->root] : (Box64){ 0 };
        *x0 = b.x;
        *y0 = b.y;
        *x1 = b.x + b.w;
        *y1 = b.y + b.h;
        *scale = b.w > 0 ? v->W / b.w : s;
        *open_px = OPEN_PX * v->window.ui;
        return;
    }
    *x0 = (fx0 - v->ox) / s;
    *y0 = (fy0 - v->oy) / s;
    *x1 = (fx1 - v->ox) / s;
    *y1 = (fy1 - v->oy) / s;
    *scale = s;
    *open_px = OPEN_PX * v->window.ui; /* is_open: sqrt(w * h) * s at least this */
}

void View_Clear(View *v) {
    editor_close(v); /* what it reads is of the project that goes */
    if (v->ix)
        Idx_Release(v->ix);
    if (v->ix_arena)
        ArenaRelease(v->ix_arena);
    v->ix_arena = 0;
    v->ix = 0;
    v->proj = 0;
    hold(v, &v->sel, NONE);
    hold(v, &v->hover, NONE);
    v->hover_ref = NONE;
    v->flash_ref = NONE;
    v->use_at = NONE;
    v->hover_diff = NONE;
    v->sel_id = Str8(v->sel_id_buf, 0);
    v->chosen_len = v->shown_len = v->lit_count = 0;
    v->multi_count = v->way_count = 0;
    history_clear(v);
    v->menu_open = b_false;
    v->searching = b_false;
    v->reach = b_false;
    v->layer_count = 0;
    log_leads_again(v);
}

/* ---- a new index ----
 * Measured against the one before it, so boxes move from where they were
 * and changes light up; and what is computed once per index: kinds of
 * node, hubs, the order of mentions, the log of changes. */

internal int cmp_u64v(void const *a, void const *b, void *ctx) {
    (void)ctx;
    u64 x = *(u64 const *)a, y = *(u64 const *)b;
    return (x > y) - (x < y);
}

/* within one file: by position, and of two at one place the one first in the index */
internal int cmp_ref_idx(void const *a, void const *b, void *ctx) {
    View *v = (View *)ctx;
    u32 i = *(u32 const *)a, j = *(u32 const *)b;
    Ref *x = &v->ix->refs[i], *y = &v->ix->refs[j];
    if (x->line != y->line)
        return x->line < y->line ? -1 : 1;
    if (x->col != y->col)
        return x->col < y->col ? -1 : 1;
    return (i > j) - (i < j);
}

/* a new index, measured against the one before it (of the same project) */
typedef struct {
    Box64 *box;   /* each node's box now */
    Box64 *from;  /* where it glides from: its old box, or the middle of its parent's */
    f64 *changed; /* when it last changed */
    u8 *change;   /* and what kind of change it was */
    u32 *was_at;  /* its number in the old index (NONE: it is new) */
    b32 any_moved;
    u32 recent[64]; /* the smallest changed places, to visit with `c` */
    u8 recent_new[64];
    u32 recent_count;
    f64 glow_until; /* when what changed now goes dark */
} Arrival;

internal f64 box_distance(Box64 a, Box64 b) {
    return fabs(a.x - b.x) + fabs(a.y - b.y) + fabs(a.w - b.w) + fabs(a.h - b.h);
}

/* each node's box, and for the same project: where it was, and when it changed */
internal void arrival_compare(View *v, Index *old, Index *ix, b32 same_project, f64 now, Arrival *a) {
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *nd = &ix->nodes[i];
        a->box[i].x = nd->x;
        a->box[i].y = nd->y;
        a->box[i].w = nd->w;
        a->box[i].h = nd->h;
        /* where it was is for the glide from an old layout to this one: a
         * project just opened has none, and the pages are not touched
         * (View_Relaid fills them when there is one) */
        if (!same_project) {
            continue;
        }
        a->from[i] = a->box[i];
        u32 was = a->was_at[i] = Idx_Find(old, nd->id);
        if (was == NONE) {
            a->changed[i] = now;
            continue;
        }
        a->from[i] = v->box[was];
        a->changed[i] = v->changed[was];
        a->change[i] = v->change[was];
        if (!Str8Match(old->nodes[was].hash, nd->hash)) {
            a->changed[i] = now;
            a->change[i] = Change_Plain;
        }
        if (box_distance(a->from[i], a->box[i]) > 0.01) {
            a->any_moved = b_true;
        }
    }
}

/* what kind of change a source said a node had: lit now in that kind's
 * colour, its records changed or not (busy: the same, again and again) */
internal void arrival_kinds(Index *ix, f64 now, Arrival *a) {
    for (String8 rest = ix->kinds; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        String8 id = Str8Eat(&line, '\t');
        u32 at = id.size ? Idx_Find(ix, id) : NONE;
        if (at == NONE)
            continue;
        a->changed[at] = now;
        a->change[at] = (u8)change_kind(line);
    }
}

/* when what changed now goes dark, the latest of their kinds */
internal void arrival_glow(Index *ix, f64 now, Arrival *a) {
    a->glow_until = 0;
    for (u32 i = 0; i < ix->node_count; i++)
        if (a->changed[i] == now)
            a->glow_until = Max(a->glow_until, now + change_seconds(a->change[i]));
}

/* nodes that only came into sight (a source that builds what is in view): no
 * change, so no glow and nothing for follow or c */
internal void arrival_shown(Index *ix, Arrival *a) {
    for (String8 rest = ix->shown; rest.size;) {
        String8 id = Str8Eat(&rest, '\n');
        u32 at = id.size ? Idx_Find(ix, id) : NONE;
        if (at != NONE)
            a->changed[at] = 0;
    }
}

u32 View_TakeWanted(View *v, Arena *arena, String8 **ids) {
    u32 count = 0;
    *ids = PushArray(arena, String8, v->wanted_count + 1);
    for (u32 k = 0; k < v->wanted_count; k++)
        if (v->ix && v->wanted[k] < v->ix->node_count)
            (*ids)[count++] = Str8Copy(arena, N(v, v->wanted[k])->id);
    v->wanted_count = 0;
    return count;
}

/* a node that is new starts from the middle of where its nearest old parent was */
internal void arrival_new_from_parents(Index *ix, Arrival *a) {
    for (u32 i = 0; i < ix->node_count; i++) {
        if (a->was_at[i] != NONE) {
            continue;
        }
        u32 up = ix->nodes[i].parent;
        while (up != NONE && a->was_at[up] == NONE) {
            up = ix->nodes[up].parent;
        }
        if (up == NONE) {
            continue;
        }
        Box64 pb = a->from[up];
        a->from[i].x = pb.x + pb.w / 2;
        a->from[i].y = pb.y + pb.h / 2;
        a->from[i].w = 0;
        a->from[i].h = 0;
        a->any_moved = b_true;
    }
}

/* the smallest places that changed now: none of their children did. Busy
 * is no change here: nothing to go to, nothing for the log */
internal void arrival_recent(Index *ix, f64 now, Arrival *a) {
    for (u32 i = 0; i < ix->node_count && a->recent_count < ArrayCount(a->recent); i++) {
        if (a->changed[i] != now || a->change[i] == Change_Busy) {
            continue;
        }
        b32 finer = b_false;
        for (u32 c = ix->nodes[i].first_child; c != NONE && !finer; c = ix->nodes[c].next_sibling) {
            finer = a->changed[c] == now && a->change[c] != Change_Busy;
        }
        if (!finer) {
            a->recent_new[a->recent_count] = a->was_at[i] == NONE;
            a->recent[a->recent_count++] = i;
        }
    }
}

/* What each node is drawn as (cls: 0 a directory, 1 a file, 2 what is in a
 * file), and the file it is in. Parents come before children. */
internal void classify_nodes(View *v, Index *ix) {
    u32 *order = Idx_PreOrder(ix, v->ix_arena);
    for (u32 k = 0; k < ix->node_count; k++) {
        u32 i = order[k];
        Node *nd = &ix->nodes[i];
        b32 is_dir = nd->kind_id == Kind_Dir;
        b32 is_file = nd->kind_id == Kind_File;
        v->cls[i] = is_dir ? 0 : is_file ? 1 : 2;
        /* a group among files and directories is drawn and treated as a directory */
        if (nd->kind_id == Kind_Group) {
            v->grp[i] = 1;
            if (nd->parent == NONE || v->cls[nd->parent] == 0) {
                v->cls[i] = 0;
                is_dir = b_true;
            }
        }
        if (is_file) {
            v->file_of[i] = i;
        } else if (nd->parent != NONE && !is_dir) {
            v->file_of[i] = v->file_of[nd->parent];
        } else {
            v->file_of[i] = NONE;
        }
    }
}

/* the edge types there are, each on unless switched off before (changed together: off at first) */
internal void edge_types_again(View *v, Index *ix, b32 same_project) {
    /* The types of line there have been on this map stay, in the order they
     * came, whether or not the index has one of them now: a row of the
     * panel that comes and goes with a live map moves every row under it,
     * and the pointer with them. One that has none now is drawn grey. */
    if (!same_project)
        v->type_count = 0;
    for (u32 t = 0; t < v->type_count; t++)
        v->type_here[t] = b_false;

    for (u32 i = 0; i < ix->edge_count; i++) {
        String8 type = ix->edges[i].type;
        u32 at = 0;
        while (at < v->type_count && !Str8Match(v->types[at], type))
            at++;
        if (at < v->type_count) {
            v->type_here[at] = b_true;
            continue;
        }
        if (v->type_count == ArrayCount(v->types))
            continue;
        v->types[at] = Str8Copy(v->arena, type);
        v->type_on[at] = !Str8Match(type, Str8Lit("cochange"));
        v->type_here[at] = b_true;
        v->type_count++;
    }
}

/* what is not committed (attribute `changed`: mod 1), and what holds such (mod 2) */
internal void uncommitted_again(View *v, Index *ix) {
    v->mod = PushArray(v->ix_arena, u8, ix->node_count + 1);
    v->pending_count = 0;
    v->pending_at = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, Str8Lit("changed")) || a->node == NONE) {
            continue;
        }
        v->mod[a->node] |= 1;
        if (v->pending_count < ArrayCount(v->pending)) {
            v->pending[v->pending_count++] = a->node;
        }
        for (u32 up = ix->nodes[a->node].parent; up != NONE && !(v->mod[up] & 2); up = ix->nodes[up].parent) {
            v->mod[up] |= 2;
        }
    }
}

/* Everyday things: what a quarter of the files with code mention (their
 * lines are hidden, or everything would point at them). Each line from
 * another file to something in a file is a (what, from which file) pair;
 * sorted, each thing's pairs are together and its files are counted. */
internal void find_hubs(View *v, Index *ix) {
    Arena *arena = v->ix_arena;
    u32 n = ix->node_count;
    v->hub = PushArray(arena, u8, n + 1);
    v->hub_count = 0;
    u64 *pairs = PushArrayNoZero(arena, u64, ix->edge_count + 1);
    u8 *is_src = PushArray(arena, u8, n + 1);
    u32 pair_count = 0, src_files = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        u32 from_file = v->file_of[e->src], to_file = v->file_of[e->dst];
        b32 counts = from_file != NONE && to_file != NONE && from_file != to_file && e->type_id != Edge_Cochange &&
                     v->cls[e->dst] == 2;
        if (!counts) {
            continue;
        }
        pairs[pair_count++] = (u64)e->dst << 32 | from_file;
        if (!is_src[from_file]) {
            is_src[from_file] = 1;
            src_files++;
        }
    }
    if (pair_count > 1) {
        Sort(pairs, pair_count, sizeof(u64), cmp_u64v, 0);
    }

    u32 need = Max(6, src_files / 4);
    for (u32 i = 0; i < pair_count;) {
        u32 what = (u32)(pairs[i] >> 32);
        u32 files = 0;
        u64 last = ~(u64)0;
        u32 j = i;
        for (; j < pair_count && (u32)(pairs[j] >> 32) == what; j++) {
            if (pairs[j] != last) {
                files++;
                last = pairs[j];
            }
        }
        if (files >= need) {
            v->hub[what] = 1;
            v->hub_count++;
        }
        i = j;
    }
}

/* Mentions by file and position: dealt out by file first (in file order,
 * those of no file last), then each file's sorted by position, many short
 * sorts and not one long. ref_start[f]: where file f's begin. */
internal void order_mentions(View *v, Index *ix) {
    Arena *next = v->ix_arena;
    u32 n = ix->node_count;
    v->ref_order = PushArrayNoZero(next, u32, ix->ref_count + 1);
    v->ref_start = PushArrayNoZero(next, u32, n + 2);
    v->uses = PushArrayNoZero(next, u32, ix->ref_count + 1);
    v->use_type = PushArrayNoZero(next, u8, ix->ref_count + 1);
    v->use_count = 0;

    ArenaTemp t = ScratchGet(&next, 1);
    u32 *file = PushArrayNoZero(t.arena, u32, ix->ref_count + 1); /* the file each is in; no file is n */
    for (u32 i = 0; i < ix->ref_count; i++) {
        u32 f = v->file_of[ix->refs[i].src];
        file[i] = f == NONE ? n : f;
    }
    Buckets by_file = Bucket(t.arena, file, 0, ix->ref_count, n + 1);
    u32 *at = by_file.first; /* file f's run: at[f] .. at[f + 1] */
    MemCopy(v->ref_order, by_file.list, sizeof(u32) * ix->ref_count);
    for (u32 f = 0; f <= n; f++) {
        u32 count = at[f + 1] - at[f];
        if (count > 1) {
            Sort(v->ref_order + at[f], count, sizeof(u32), cmp_ref_idx, v);
        }
    }
    ScratchRelease(t);

    for (u32 i = 0; i <= n; i++) {
        v->ref_start[i] = NONE;
    }
    for (u32 i = ix->ref_count; i-- > 0;) {
        u32 f = v->file_of[ix->refs[v->ref_order[i]].src];
        if (f != NONE) {
            v->ref_start[f] = i;
        }
    }
}

/* of what changed, the biggest: one place to look at */
internal u32 biggest_of(Index *ix, u32 *nodes, u32 count) {
    u32 best = nodes[0];
    for (u32 i = 1; i < count; i++) {
        Node *a = &ix->nodes[nodes[i]], *b = &ix->nodes[best];
        if (a->line1 - a->line0 > b->line1 - b->line0) {
            best = nodes[i];
        }
    }
    return best;
}

/* The texts the view had made, taken over into the index that came, for
 * every file that is the same as it was (its hash). A new index has no
 * texts of its own yet, and they can only be made while no other thread is
 * at the project: with a question out (the editor asks for its page at
 * every new index), every box stood without its text until the answer
 * came, the unchanged ones too, at each update. A text taken over is
 * drawn until the project can be asked, and is then made anew (file_text):
 * what differs from the last commit may have changed though the file did
 * not. How many were taken over.
 *
 * May it be another by now? Yes with another hash or none; if the delta named its node, whatever the hash; and if that
 * was so at an index before and it hasn't been made anew since, as it was out of sight. A whole index names no node:
 * there the hash decides, or every text in sight would be asked for at each. */
internal u32 texts_carried(View *v, Index *old, Index *ix, u32 *was_at, Arena *next, FileText **texts) {
    u32 carried = 0;
    ArenaTemp t = ScratchGet(&next, 1);
    b32 *named = PushArray(t.arena, b32, ix->node_count + 1);
    for (String8 rest = ix->named; rest.size;) {
        u32 at = Idx_Find(ix, Str8Eat(&rest, '\n'));
        if (at != NONE)
            named[at] = b_true;
    }
    for (u32 i = 0; i < ix->node_count; i++) {
        u32 was = was_at[i];
        if (was == NONE || !v->text[was] || v->text[was]->stale)
            continue;
        /* a file that changed is taken over too, as what it was: better its old text for a moment than none */
        FileText *before = v->text[was];
        b32 same_hash = ix->nodes[i].hash.size && Str8Match(old->nodes[was].hash, ix->nodes[i].hash);
        b32 changed = !same_hash || named[i] || (before->carried && before->old);

        FileText *ft = PushStruct(next, FileText);
        ft->carried = b_true;
        ft->old = changed;
        ft->text = Str8Copy(next, before->text);
        ft->lines = before->lines;
        ft->line_at = PushArrayNoZero(next, u32, before->lines + 1);
        MemCopy(ft->line_at, before->line_at, sizeof(u32) * (before->lines + 1));
        ft->paint_count = before->paint_count;
        ft->paints = PushArray(next, Paint, before->paint_count + 1);
        if (before->paint_count)
            MemCopy(ft->paints, before->paints, sizeof(Paint) * before->paint_count);
        ft->hunk_count = before->hunk_count;
        ft->hunks = PushArray(next, ProjHunk, before->hunk_count + 1);
        for (u32 h = 0; h < before->hunk_count; h++) {
            ft->hunks[h] = before->hunks[h];
            ft->hunks[h].old = Str8Copy(next, before->hunks[h].old);
        }
        /* (its rows, wrapped, are counted again when it is drawn: row_at) */
        texts[i] = ft;
        if (changed)
            v->texts_old++;
        else
            carried++;
    }
    ScratchRelease(t);
    return carried;
}

void View_SetIndex(View *v, Project *p, Index *ix, f64 now) {
    Index *old = v->ix;
    v->index_turn++;
    v->wanted_count = 0; /* nodes of the index before */
    if (v->proj != p) {
        View_SetStats(v, Str8(0, 0), Str8(0, 0)); /* another project: none of the last one's stats */
        View_ReadersGone(v);                      /* and a yes was for that one */
    }
    b32 same_project = old && v->proj == p;
    b32 same_place = same_project || (old && v->hist.stays);
    v->hist.stays = b_false;
    if (v->cut_anew || !same_project)
        history_begin(v); /* (another grain is a step, though it may be the first) */
    if (same_place)
        history_keep(v); /* while all of the place is still there */
    b32 had_selection = v->sel.at != NONE;
    u32 went_back_to = v->hist.to; /* (what [ asked for, if that comes with this one) */
    Arena *next = ArenaAlloc(GB(16));
    u32 n = ix->node_count;

    /* what changed since the index before */
    Arrival a = { 0 };
    a.box = PushArrayNoZero(next, Box64, n + 1);
    a.from = PushArrayNoZero(next, Box64, n + 1);
    a.changed = PushArray(next, f64, n + 1);
    a.change = PushArray(next, u8, n + 1);
    a.was_at = PushArrayNoZero(next, u32, n + 1);
    arrival_compare(v, old, ix, same_project, now, &a);
    arrival_kinds(ix, now, &a);
    arrival_shown(ix, &a);
    for (u32 i = 0; v->cut_anew && i < n; i++)
        a.changed[i] = 0; /* another grain: no box is news */
    v->cut_anew = b_false;
    arrival_glow(ix, now, &a);
    if (same_project) {
        arrival_new_from_parents(ix, &a);
        arrival_recent(ix, now, &a);
    }

    /* What the left button holds, if it is down. A pan, or one of the
     * panels' own drags (the small map, a scroll bar, the split, the editor),
     * holds no node: it goes on through the new index, or a map that changes
     * every second could not be dragged. A node being moved, or text being
     * picked out, is of the old index: that ends here, as it did. */
    b32 holds_a_node = v->moving.at != NONE || v->tsel_drag;
    b32 press_goes_on = same_project && v->down && !holds_a_node;

    /* a box at the top that is closed, and a menu that is, are about nothing any more */
    b32 prompt_about_a_node = v->searching && v->prompt != Prompt_Search && v->prompt != Prompt_Setting;
    if (!prompt_about_a_node)
        hold(v, &v->prompt_node, NONE);
    if (!v->menu_open)
        hold(v, &v->menu_node, NONE);

    /* the texts of files that are as they were go with them into this index */
    FileText **texts = PushArray(next, FileText *, n + 1);
    v->texts_old = 0;
    v->texts_carried = same_project ? texts_carried(v, old, ix, a.was_at, next, texts) : 0;

    /* the old index goes (unless it is this one again: it got more records, as a layer ran) */
    if (old && old != ix) {
        Idx_Release(old);
    }
    if (v->ix_arena) {
        ArenaRelease(v->ix_arena);
    }
    v->ix_arena = next;
    v->ix = ix;
    v->proj = p;
    v->box = a.box;
    v->from = a.from;
    v->changed = a.changed;
    v->change = a.change;
    if (same_project) {
        v->glow_until = Max(v->glow_until, a.glow_until);
        for (u32 i = 0; i < n; i++)
            if (a.changed[i] == now && a.change[i] < Change_Count)
                v->kind_seen[a.change[i]] = now; /* for the legend */
    } else {
        MemZero(v->kind_seen, sizeof(v->kind_seen));
        MemZero(v->kind_meaning_len, sizeof(v->kind_meaning_len));
    }
    v->file_of = PushArrayNoZero(next, u32, n + 1);
    v->cls = PushArray(next, u8, n + 1);
    v->grp = PushArray(next, u8, n + 1);
    v->text = texts;
    v->acc = PushArray(next, u32, n + 1);
    v->acc_near = PushArray(next, u8, n + 1);
    v->blocks = PushArrayNoZero(next, u32, n + 1);
    v->pick = PushArrayNoZero(next, u32, n + 1);
    v->touched = PushArrayNoZero(next, u32, n + 1);
    v->out = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    v->in = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    v->out_top = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    v->in_top = PushArrayNoZero(next, Rel, ix->edge_count + 1);

    /* what is derived from it */
    classify_nodes(v, ix);
    edge_types_again(v, ix, same_project);
    uncommitted_again(v, ix);
    find_hubs(v, ix);
    all_links_index_came(v, same_project);
    order_mentions(v, ix);

    /* Everything held of the index before: found again in this one, or let
     * go and said (view_kept.c has the list, and it is the whole of it). */
    held_again(v, ix, same_project, now);

    /* a pan goes on; a press that held a node being moved, or text, ended with them */
    if (!press_goes_on) {
        v->down = b_false;
        hold(v, &v->down_node, NONE);
    }
    /* a search being typed is made again: its list was of the old index */
    if (v->searching && v->prompt == Prompt_Search)
        run_search(v);

    if (!same_project) {
        v->chosen_len = v->shown_len = 0;
        v->layer_count = 0;
    }
    ring_anew(v, same_project);
    lit_again(v);
    log_leads_again(v);
    layers_rebuild(v);
    if (!same_project)
        Trail_Clear(&v->trail);
    v->trail_kept = b_true;       /* a new index is not the reader leaving the trail */
    u32 way_steps = v->way_count; /* (a selection made ends a path shown; this one is the same selection) */
    select_node(v, v->sel.at);
    v->way_count = way_steps;
    if (v->asked_came && !history_asked(v, went_back_to, b_true)) {
        if (!sought_by_link(v))
            searched_add(v, v->sel.at);
        /* What was asked for by its id has come: there. The place that is left was kept above: here it is gone */
        history_came_to(v);
        look_at(v, v->sel.at, 0, v->W > 0);
    }
    v->trail_kept = b_false;
    trail_index_came(v);
    history_index_came(v, had_selection);

    if (!same_project) {
        v->editor.sought.on = b_false;
        v->morphing = b_false;
        v->recent_count = 0;
        if (same_place)
            history_index_came(v, had_selection);
        else
            history_clear(v);
        v->fitted &= same_place && v->hist.same_cut;
        v->now = now;
        return;
    }

    /* the same project: boxes glide to their new places, and what changed goes on the log */
    v->morphing = a.any_moved;
    v->morph_t0 = now;
    for (u32 q = 0; q < a.recent_count; q++) {
        log_add_change(v, a.recent[q], a.recent_new[q], a.change[a.recent[q]], now);
    }
    if (a.recent_count) {
        MemCopy(v->recent, a.recent, sizeof(u32) * a.recent_count);
        v->recent_count = a.recent_count;
        v->recent_at = 0;
        if (v->look.follow && !v->down) {
            history_follow(v, biggest_of(ix, a.recent, a.recent_count));
            v->recent_at = 1;
        }
    } else {
        v->recent_count = 0; /* node numbers are those of the old index */
    }
    v->now = now;
    editor_index_came(v);
    if (v->asked_came) {
        chat_place_settle(v); /* the user asked for it */
        editor_sought_came(v);
    }
}

void View_Relaid(View *v, f64 now) {
    Index *ix = v->ix;
    if (!ix)
        return;
    for (u32 i = 0; i < ix->node_count; i++) {
        v->from[i] = cur_box(v, i);
        Node *n = &ix->nodes[i];
        v->box[i].x = n->x;
        v->box[i].y = n->y;
        v->box[i].w = n->w;
        v->box[i].h = n->h;
    }
    ring_anew(v, b_true);
    v->morphing = b_true;
    v->morph_t0 = now;
    v->now = now;
}

b32 View_Select(View *v, String8 id) {
    if (!v->ix)
        return b_false;
    u32 at = Idx_Find(v->ix, id);
    if (at == NONE)
        return b_false;
    select_node(v, at);
    return b_true;
}

void View_Fit(View *v) {
    if (!v->ix || v->ix->root == NONE)
        return;
    f64 s, cx, cy;
    fit_box(v, whole_box(v), 0, &s, &cx, &cy);
    camera_set(v, s, cx, cy);
    v->flying = b_false;
    v->fitted = b_true;
    v->fit_s = v->s;
    v->fit_ox = v->ox;
    v->fit_oy = v->oy;
}

/* the same, but it glides there, and is as fitted when it has arrived */
internal void fit_glide(View *v) {
    f64 from = v->s, ox = v->ox, oy = v->oy, s, cx, cy;
    fit_box(v, whole_box(v), 0, &s, &cx, &cy);
    View_Fit(v);
    v->s = from;
    v->ox = ox;
    v->oy = oy;
    fly_to(v, s, cx, cy);
}

/* is the camera still where the fit of the whole map left it? */
internal b32 camera_as_fitted(View *v) {
    return v->fitted && !v->flying && v->s == v->fit_s && v->ox == v->fit_ox && v->oy == v->fit_oy;
}

b32 View_Goto(View *v, String8 id) {
    if (!v->ix)
        return b_false;
    u32 at = Idx_Find(v->ix, id);
    if (at == NONE)
        return b_false;
    go_to(v, at, b_false);
    v->fitted = b_true;
    return b_true;
}

b32 View_Pick(View *v, String8 id) {
    if (!v->ix)
        return b_false;
    u32 at = Idx_Find(v->ix, id);
    if (at == NONE || v->multi_count >= ArrayCount(v->multi))
        return b_false;
    if (!v->multi_count && v->sel.at != NONE && v->sel.at != at)
        hold(v, &v->multi[v->multi_count++], v->sel.at);
    if (!in_multi(v, at))
        hold(v, &v->multi[v->multi_count++], at);
    select_node(v, at);
    return b_true;
}

/* what the pointer would do here: 0 nothing in particular, 1 a click does something, 2 it is carrying a box */
u32 View_Cursor(View *v) {
    if (!v->ix)
        return 0;
    if (v->moving.at != NONE)
        return 2;
    u32 edge = editor_pointer(v);
    if (edge)
        return edge;
    if (v->down && v->dragged)
        return 0;
    Hot *h = hot_at(v, v->mx, v->my);
    if (h && h->kind == Hot_ChatLine && chat_writes(v))
        return 3;
    if (h)
        return h->kind == Hot_Panel || h->kind == Hot_LogBar ? 0 : 1;
    if (v->sel.at != NONE && v->way_count < 2 && link_at(v, v->mx, v->my))
        return 1;
    if (v->tsel_drag)
        return 3;
    u32 at = node_at(v, v->mx, v->my);
    if (at != NONE && ref_at(v, at, v->mx, v->my) != NONE)
        return 1;
    u32 l, b;
    if (!v->window.left_pans && at != NONE && text_point(v, at, v->mx, v->my, b_false, &l, &b))
        return 3; /* code: a drag picks text */
    return 0;
}

u32 View_Related(View *v, b32 used_by) {
    return used_by ? v->in_distinct : v->out_distinct;
}
u32 View_WayCount(View *v) {
    return v->way_count > 1 ? v->way_count : 0;
}
String8 View_WayAt(View *v, u32 i) {
    return i < v->way_count ? N(v, v->way[i].at)->id : Str8(0, 0);
}

void View_Zoom(View *v, f64 factor) {
    f64 cx = (v->W / 2 - v->ox) / v->s, cy = (v->H / 2 - v->oy) / v->s;
    camera_set(v, v->s * factor, cx, cy);
}

b32 View_Glides(View *v) {
    return v->talk->log.glide != 0;
}

b32 View_Animating(View *v) {
    if (v->flying || v->morphing || v->zoom_to > 0 || v->talk->log.glide != 0)
        return b_true;
    if (v->tilt != (tilt_wanted(v) ? 1.0f : 0.0f))
        return b_true; /* tilting or flattening */
    if (v->ring.turning || v->ring.asked != v->ring.on || (v->ring.on && (v->ring.gather.doing || v->ring.scaling)))
        return b_true;
    if (v->fling_vx != 0 || v->fling_vy != 0)
        return b_true;
    if (v->flash_ref != NONE && v->now - v->flash_t0 < FLASH_SECONDS)
        return b_true;
    /* a toast stands still until it fades: only the fading is drawn frame by frame */
    if (v->toast_len && v->now - v->toast_t0 >= 3.4 && v->now - v->toast_t0 < 4.0)
        return b_true;
    if (v->now < v->glow_until)
        return b_true; /* a change still lit: it fades */
    return b_false;
}

/* When the picture changes by itself, with nothing happening: a toast
 * that starts to fade, a caret that blinks, ages on the log of changes.
 * Seconds from now; below zero, never. The window sleeps until then. */
f64 View_NextChange(View *v, f64 now) {
    f64 next = -1;
#define SOONER(t)                                                                                                      \
    do {                                                                                                               \
        f64 t_ = (t);                                                                                                  \
        if (t_ >= 0 && (next < 0 || t_ < next))                                                                        \
            next = t_;                                                                                                 \
    } while (0)
    if (v->toast_len)
        SOONER(Max(0.0, 3.4 - (now - v->toast_t0)));
    if (v->searching || v->pins_open || v->hist_open || v->editor.cell.typing || v->talk->chat.typing ||
        v->talk->chat.blinks) {
        f64 f = fmod(now, 1.0);
        SOONER(f < BLINK_ON ? BLINK_ON - f : 1.0 - f);
        if (v->caret.shown && now < v->caret.moved + BLINK_ON) /* (while it moves it is there) */
            SOONER(v->caret.moved + BLINK_ON - now);
    }
    SOONER(find_next(v, now));
    SOONER(panel_next(v, now));
    SOONER(reader_next(v, now));
    SOONER(start_next(v, now));
    SOONER(chat_next(v, now));
    if ((v->look.follow && (log_count(v) || v->talk->chat.wait_count)) || v->talk->chat.to.id_len) {
        SOONER(1.0 - fmod(now, 1.0)); /* "12s" becomes "13s" */
        LogEntry *newest = log_newest(v);
        if (newest && now - newest->at < GLOW_SECONDS)
            SOONER(0.4); /* the glow at its edge fades */
    }
    for (u32 k = 0; k < Change_Count; k++) /* its row of the legend goes */
        if (v->kind_seen[k] > 0 && now - v->kind_seen[k] < LEGEND_SECONDS)
            SOONER(LEGEND_SECONDS - (now - v->kind_seen[k]));
#undef SOONER
    return next;
}

/* ---- search ---- */

/* how well `q` (lowercase) is found in `s`: every character in order;
 * better when together, at the start, or at the start of a word. A space is
 * found in a space, or else it only stands between two words of the name:
 * "write pack" is in write_pack_file */
internal i32 fuzzy(String8 q, String8 s) {
    if (!q.size)
        return 0;
    i32 score = 0;
    usize qi = 0, last = STR8_NOT_FOUND;
    for (usize i = 0; i < s.size && qi < q.size; i++) {
        u8 c = s.str[i];
        u8 lc = c >= 'A' && c <= 'Z' ? c + 32 : c;
        while (c != ' ' && qi < q.size && q.str[qi] == ' ')
            qi++;
        if (qi == q.size || lc != q.str[qi])
            continue;
        i32 pts = 1;
        if (last != STR8_NOT_FOUND && i == last + 1)
            pts += 6;
        if (i == 0)
            pts += 8;
        else {
            u8 p = s.str[i - 1];
            if (p == '_' || p == '/' || p == '.' || p == '#' || p == '-' ||
                (p >= 'a' && p <= 'z' && c >= 'A' && c <= 'Z'))
                pts += 5;
        }
        score += pts;
        last = i;
        qi++;
    }
    while (qi < q.size && q.str[qi] == ' ')
        qi++;
    if (qi < q.size || last == STR8_NOT_FOUND)
        return -1;
    return score * 16 - (i32)Min(s.size, 200);
}

/* A name that is what was typed, all of it, stands above every other: first with the same capitals, then without. No
 * score of fuzzy() comes near these */
#define WHOLE_AS_TYPED (1 << 21)
#define WHOLE_BUT_CASE (1 << 20)

internal i32 whole_name(String8 typed, String8 lower, String8 s) {
    if (Str8Match(typed, s))
        return WHOLE_AS_TYPED;
    if (lower.size != s.size)
        return 0;
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        if (lower.str[i] != (c >= 'A' && c <= 'Z' ? c + 32 : c))
            return 0;
    }
    return WHOLE_BUT_CASE;
}

/* what of a node is looked through: its name, or its id for words with a path's signs */
internal String8 searched_in(Node *n, String8 words) {
    b32 by_path = Str8FindByte(words, '/') != STR8_NOT_FOUND || Str8FindByte(words, '#') != STR8_NOT_FOUND;
    return by_path ? n->id : n->name;
}

/* a place was gone to from the search: it is the newest of those remembered */
internal void searched_add(View *v, u32 node) {
    String8 id = N(v, node)->id;
    if (!id.size || id.size > sizeof(v->searched[0]))
        return;
    u32 at = 0;
    while (at < v->searched_count && !Str8Match(Str8(v->searched[at], v->searched_len[at]), id))
        at++;
    if (at == v->searched_count) {
        if (v->searched_count < ArrayCount(v->searched))
            v->searched_count++;
        else
            at--;
    }
    for (u32 k = at; k > 0; k--) {
        MemCopy(v->searched[k], v->searched[k - 1], v->searched_len[k - 1]);
        v->searched_len[k] = v->searched_len[k - 1];
    }
    MemCopy(v->searched[0], id.str, id.size);
    v->searched_len[0] = (u32)id.size;
    u8 buf[12 * 401];
    usize n = 0;
    for (u32 k = 0; k < v->searched_count; k++) {
        MemCopy(buf + n, v->searched[k], v->searched_len[k]);
        n += v->searched_len[k];
        buf[n++] = '\n';
    }
    command(v, VCmd_Searched, Str8(0, 0), 0, Str8(buf, n));
}

void View_SetSearched(View *v, String8 ids) {
    v->searched_count = 0;
    while (ids.size && v->searched_count < ArrayCount(v->searched)) {
        String8 id = Str8Eat(&ids, '\n');
        if (!id.size || id.size > sizeof(v->searched[0]))
            continue;
        MemCopy(v->searched[v->searched_count], id.str, id.size);
        v->searched_len[v->searched_count++] = (u32)id.size;
    }
}

internal void search_index(View *v) {
    v->hit_count = 0;
    v->hit_at = 0;
    if (!v->ix)
        return;
    if (!v->query_len) {
        /* nothing typed yet: where the search led before, newest first */
        for (u32 k = 0; k < v->searched_count && v->hit_count < MAX_HITS; k++) {
            u32 at = Idx_Find(v->ix, Str8(v->searched[k], v->searched_len[k]));
            if (at != NONE)
                v->hits[v->hit_count++] = at;
        }
        return;
    }
    u8 lower[160];
    for (u32 i = 0; i < v->query_len; i++) {
        u8 c = v->query[i];
        lower[i] = c >= 'A' && c <= 'Z' ? c + 32 : c;
    }
    String8 q = Str8(lower, v->query_len);
    i32 scores[MAX_HITS];
    for (u32 i = 0; i < v->ix->node_count; i++) {
        Node *n = N(v, i);
        if (!n->name.size)
            continue;
        String8 in = searched_in(n, q);
        i32 sc = fuzzy(q, in);
        if (sc < 0)
            continue;
        sc += whole_name(Str8(v->query, v->query_len), q, in);
        if (v->cls[i] < 2)
            sc += 4; /* files and directories first among equals */
        u32 at = v->hit_count;
        while (at > 0 && scores[at - 1] < sc)
            at--;
        if (at >= MAX_HITS)
            continue;
        u32 end = Min(v->hit_count, MAX_HITS - 1);
        for (u32 k = end; k > at; k--) {
            v->hits[k] = v->hits[k - 1];
            scores[k] = scores[k - 1];
        }
        v->hits[at] = i;
        scores[at] = sc;
        if (v->hit_count < MAX_HITS)
            v->hit_count++;
    }
}

/* what is typed, looked for: here at once, and at a source that can be asked */
internal void run_search(View *v) {
    u64 words = Str8Hash(Str8(v->query, v->query_len));
    if (words != v->hits_of)
        v->hit_key = 0; /* other words: from the top */
    v->hits_of = words;
    search_index(v);
    find_typed(v);
    hit_again(v);
}

void View_Search(View *v, String8 query) {
    v->searching = b_true;
    v->prompt = Prompt_Search;
    v->query_len = (u32)Min(query.size, sizeof(v->query));
    MemCopy(v->query, query.str, v->query_len);
    TextBox b = query_box(v);
    box_anew(&b);
    v->hits_of = 0; /* a list of its own: from the top */
    run_search(v);
}

/* the search box opened, empty */
internal void search_open(View *v) {
    chat_line_leave(v);
    View_Search(v, Str8(0, 0));
}

/* the box at the top asks for a new file's name, to be made by `node` */
internal void new_file_prompt(View *v, u32 node) {
    hold(v, &v->prompt_node, node);
    v->searching = b_true;
    v->prompt = Prompt_NewFile;
    v->query_len = 0;
    TextBox b = query_box(v);
    box_anew(&b);
    v->hit_count = 0;
}

/* the whole map in sight, from wherever */
internal void show_all(View *v) {
    Camera was = camera_goal(v);
    fly_to_box(v, v->box[v->ix->root], 0);
    history_viewed(v, was);
}

#include "view_look.c"

#include "view_tilt.c"

#include "view_map.c"

#include "view_change.c"
#include "view_layers.c"

#include "view_focus.c"

#include "view_all.c"

#include "view_lit.c"
#include "view_linked.c"

#include "view_panels.c"
#include "view_mini.c"

#include "view_find.c"

#include "view_stats.c"

#include "view_trail.c"

#include "view_ring.c"

#include "view_editor_text.c"

#include "view_editor_find.c"
#include "view_editor_tint.c"

#include "view_editor_cell.c"

#include "view_pager.c"

#include "view_editor_parts.c"
#include "view_editor_panel.c"

#include "view_editor_tabs.c"

#include "view_editor.c"

#include "view_history.c"

#include "view_log.c"

#include "view_lists.c"

#include "view_line.c"

#include "view_chat.c"

#include "view_reader.c"

#include "view_start.c"

#include "view_menu.c"

#include "view_talk.c"

#include "view_pause.c"

#include "view_edit.c"

#include "view_input.c"
