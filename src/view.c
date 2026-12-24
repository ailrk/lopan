#include "view.h"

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
 */

#define NONE          NODE_NONE
#define OPEN_PX       150.0 /* a container this big on screen shows its children */
#define TEXT_PX       9.0   /* text is drawn when a line is this high */
#define MAX_HOT       512
#define MAX_LINKS     900
#define MAX_HITS      12
#define MAX_REL       12  /* places listed on each side of the panel, until it is unfolded */
#define MAX_SHOWN     400 /* and once it is */
#define PANELS_BUTTON 30  /* the corner button that puts every panel away: big enough for a finger */
#define LEFT_W        360 /* the search box, the follow log and the panel of the selection */
#define MAX_HISTORY   64
#define MAX_STRONG    36  /* lines of a selection drawn in full, each side */
#define MAX_FAINT     400 /* and faintly */
#define FLY_SECONDS   0.42
#define GLOW_SECONDS  14.0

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
#define FLASH_SECONDS 1.6 /* a use gone to is lit this long */

typedef struct {
    f64 x, y, w, h;
} Box64;
typedef struct {
    String8 text;
    u32 *line_at;
    u32 lines;
    Paint *paints;
    u32 paint_count;
    ProjHunk *hunks;
    u32 hunk_count;
    u32 *row_at, *row_at_full;
    b32 stale; /* what the file was: shown till it comes again (a project elsewhere) */
} FileText;
/* hunks: what differs from the last commit; row_at: rows before each line, wrapped (file_rows) */ /* hunks: what differs from the last commit */
typedef struct {
    u32 node, count, type;
    b32 far;
} Rel; /* far: reached through others, not directly (the a key) */
typedef struct {
    f64 cx, cy, s;
    String8 sel;
} Place;

enum {
    Feed_Change,
    Feed_Say,
    Feed_Prompt,
    Feed_Act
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
    Hot_Feed,
    Hot_Use,
    Hot_Arrow,
    Hot_InfoFold,
    Hot_FeedFold,
    Hot_More,
    Hot_InfoBar,
    Hot_Split,
    Hot_Step,
    Hot_FeedBar,
    Hot_Panels,
    Hot_Turn,
    Hot_Tilt,
    Hot_StatFold,
    Hot_Stat,
    Hot_Kind,
    Hot_Unfold,
    Hot_PagerTitle,
    Hot_PagerPrev,
    Hot_PagerNext,
    Hot_PagerClose,
    Hot_PagerBody,
    Hot_PagerLink,
    Hot_PagerPos
};
typedef struct {
    f32 x, y, w, h;
    u32 kind, arg;
} Hot;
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
    Color out, in, sel, panel, panel_line, link, glow, hover, removed,
        added;                  /* lines taken out, and new, since the last commit */
    Color turn;                 /* the arrows from the end of a column of code to the top of the next */
    Color heat, mark, kinds[8]; /* what layers paint with */
    Color change[Change_Count]; /* a change's glow, by its kind */
    Color paint[6];             /* by Paint_* */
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

/* an entry of the timeline of follow mode: a change, or a message from
 * another program (the inbox). An agent's steps (Feed_Act) are one a line in
 * text, their places one a line in places; open, they are shown step by step. */
typedef struct {
    u8 id[300], name[64], where[64];
    u32 id_len, name_len, where_len;
    f64 at;
    b32 fresh;
    u8 change;                /* a change's kind (ChangeKind) */
    u8 kind;                  /* Feed_Change, Feed_Say, Feed_Prompt, Feed_Act */
    u8 text[900], style[900]; /* style: Md_* per byte of text */
    u32 text_len;
    u8 places[900];
    u32 places_len;
    b32 open;
} FeedEntry;

/* A row of a source's stats panel (docs/remote.md: stat lines), and what it
 * was the last few times it came: a small line chart of FILL */
#define STAT_HISTORY 60
typedef struct {
    String8 group, name, value, place, tip;
    f32 fill; /* 0 to 1; below 0: none, no chart */
    f32 history[STAT_HISTORY];
    u32 history_count; /* the newest last */
} StatRow;

struct View {
    Arena *arena;    /* what outlives an index */
    Arena *ix_arena; /* what is derived from the current one */
    Project *proj;
    Index *ix;
    Palette pal;
    b32 dark;
    f32 ui, W, H;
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
    b32 fitted;
    f64 zoom_to, zoom_x, zoom_y, last_draw; /* the wheel sets a scale to glide to, about a point */

    /* selection */
    u32 sel, hover, hover_ref;
    u32 hover_diff, hover_diff_node; /* the hunk whose mark in the gutter is under the pointer, and the code it is in */
    b32 proj_busy;                   /* View_SetBusy */
    u32 multi[64], multi_count;      /* several places picked with Shift, the selection among them */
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
    b32 hist_open;                      /* the list of places looked at (h) */
    u32 mini_size;                      /* the small map: 0 small, 1 big, 2 put away */
    b32 panel_folded;                   /* the lines and layers are out of the way, under their title */
    b32 info_folded;                    /* what the selection depends on and what uses it: one line of counts */
    f32 info_scroll, info_over;         /* the lists of the panel, scrolled; how much they are too tall by */
    f32 info_x, info_y, info_w, info_h; /* where the panel was drawn, for the wheel */
    u32 layer_count;
    f32 *heat;    /* per node, for the tint that is on: 0..1 by rank, below 0 for none */
    u8 *heat_own; /* the node has the value itself (else: the most of what is inside it) */
    u8 *kind_of;  /* per node, for the kind layer that is on: 1 + which word; 0 none */
    u8 *kind_own; /* it has the word itself (else: a word of something inside it) */
    u8 kind_words[8][40];
    u32 kind_lens[8], kind_count;
    u8 *marked;             /* per node: 1 marked itself, 2 something inside it is */
    u32 way[24], way_count; /* the chain of calls and uses from one picked place to another */
    u8 sel_id_buf[1024];
    String8 sel_id;
    Rel *out, *in;
    u32 out_count, in_count;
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
    u8 *mod;                                     /* per node: 1 has uncommitted lines, 2 something inside has */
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
        u8 label[72];
        u32 label_len;
        u8 act;
        b32 rule;
    } menu[20];
    u32 menu_count, menu_node;
    f32 menu_x, menu_y;
    b32 menu_open;
    Link menu_link; /* the line it was opened on, if any */
    /* what was gone to from the search, newest first */
    u8 searched[12][400];
    u32 searched_len[12], searched_count;
    u32 type_count;

    /* history */
    Place hist[MAX_HISTORY];
    u8 hist_ids[MAX_HISTORY][512];
    u32 hist_count, hist_at;

    /* search */
    b32 searching;
    u8 query[160];
    u32 query_len;
    u32 hits[MAX_HITS], hit_count, hit_at;

    /* changed places, newest first */
    u32 recent[64], recent_count, recent_at;
    /* what changed, as it happened, newest last: read beside the map while following */
    /* the timeline of follow mode: changes, and messages from other programs (the inbox) */
    FeedEntry feed[240];
    u32 feed_count;
    u32 feed_up;                        /* rows scrolled back from the newest; 0: the newest is in sight */
    f32 feed_x, feed_y, feed_w, feed_h; /* where the log was drawn, for the wheel */
    b32 follow;                         /* go to each change as it arrives */
    b32 paused;                         /* space: the map stays as it is, nothing new comes (View_Paused) */
    b32 feed_folded;                    /* the log is folded up to its title */
    b32 panels_hidden;                  /* every panel put away, the map alone (the button in the corner, \\) */
    b32 touch;                          /* the last input was a finger: a tap may wander further before it is a drag */
    LongLines lines;               /* lines longer than a piece is wide: cut, wrapped, or whole (the setting `lines`) */
    u32 hover_cut, hover_cut_line; /* a cut line under the pointer (its piece, its line): the rest on a card */
    f32 fling_vx, fling_vy;        /* a flicked map glides on, slowing (pixels a second) */

    /* mouse */
    f32 mx, my, down_x, down_y;
    b32 down, dragged, mini_drag;
    b32 bar_drag;   /* the scroll bar of the panel is held */
    b32 split_drag; /* the gap between the log and the panel of the selection is held */
    b32 fbar_drag;  /* the scroll bar of the log is held */
    f32 fbar_grab, fbar_top, fbar_track, fbar_h;
    u32 fbar_back;                           /* where; its track as drawn; how far back the log goes */
    f32 split;                               /* the log's share of the left side, 0.15 to 0.85 */
    f32 bar_grab, bar_top, bar_track, bar_h; /* where it was taken; its track and length, as drawn */
    u32 down_mods;

    /* editing: a place being dragged somewhere else */
    b32 edit_mode;
    u32 down_node, moving, drop;
    f64 grab_x, grab_y; /* from the moved box's corner to the pointer, in map units */
    u32 prompt;         /* what the text box is for: Prompt_* */
    u32 prompt_node;

    Hot hot[MAX_HOT];
    u32 hot_count;
    Link links[MAX_LINKS];
    u32 link_count;

    u8 toast[256];
    u32 toast_len;
    f64 toast_t0;
    b32 help;
    b32 grain_menu; /* the picker g opens */
    /* files the map would draw but whose text is not here yet (a remote):
     * fetched together on the worker (View_TakeWanted); nodes of this index */
    u32 wanted[128];
    u32 wanted_count;
    /* the pager (view_pager.c): a window over the map, at screen size, to
     * read a node's pages one at a time; only the page shown is kept */
    struct {
        b32 open, waiting, dragging;
        b32 focused;   /* keys go to it, not to the map: from opening it or a click on it, till Esc or a click off it */
        b32 selecting; /* the mouse is held on the page: the selection follows it */
        b32 typing;    /* a page number is being typed */
        u8 id[300];
        u32 id_len, page, pages;
        f32 x, y, grab_x, grab_y, scroll, across; /* scroll: lines down; across: columns right */
        u32 widest;                               /* the page's longest line, in characters */
        Arena *arena;                             /* the page: its text, colours, links and cells */
        String8 text;
        Paint *paints;
        u32 paint_count, lines;
        PageLink *links; /* its links: the text at a line and column leads to a node */
        u32 link_count;
        PageCell *cells; /* its cells: bits of text that are one thing, lit together */
        u32 cell_count;
        u32 cur_line, cur_col;     /* the cursor, from 1 */
        u32 sel_line, sel_col;     /* where a selection starts (it ends at the cursor); 0: none */
        u32 press_line, press_col; /* the letter the mouse was pressed on: a drag selects from it */
        u8 typed[12];
        u32 typed_len;
        f32 g_left, g_top, g_lh, g_adv; /* where the text was drawn: the mouse is found in it */
        u32 g_first;
    } pager;
    u32 down_clicks; /* how many clicks the last press was (2: a double-click) */
    /* a source's stats panel (View_SetStats): its rows, in an arena of their own */
    Arena *stats_arena;
    StatRow *stats;
    u32 stat_count;
    String8 stats_title;
    b32 stats_folded;
    f32 stats_scroll, stats_over;           /* taller than its room: how far its rows are scrolled, and could be */
    f32 stats_x, stats_y, stats_w, stats_h; /* where it was drawn: the wheel over it scrolls it */
    /* a source's own grains (View_SetGrains), else lopan's four */
    String8 grains[8];
    u32 grain_count;
    u8 grains_buf[256];
    b32 mid_pan; /* the middle button is held: the map follows the mouse, wherever it is */
    /* text picked out of the code with the left button (view_edit.c); copied with Ctrl+C */
    b32 left_pans; /* a left drag always pans (the default); off with the setting `left select` */
    u32 tsel_node; /* the piece it was picked in, NONE: none */
    u32 tsel_a_line, tsel_a_byte, tsel_b_line, tsel_b_byte; /* where the drag began, and where it is */
    b32 tsel_drag;                                          /* being dragged out now */
    /* the 3D view (view_tilt.c) */
    b32 tilt_on;            /* asked for: the button beside the corner one */
    f32 tilt;               /* how far the map is tilted now: 0 flat, 1 all the way */
    f32 tilt_z;             /* how high what is being drawn stands, in pixels */
    f32 vx0, vy0, vx1, vy1; /* the part of the flat screen in sight (tilted, more than the window) */
    u32 *blocks;
    u32 block_count; /* this frame's blocks, drawn after the floor, far to near */
    b32 in_block;    /* drawing a block's top: draw_node draws it, not puts it off */
    struct {
        u32 node;
        f32 q[8];
    } pick[2048]; /* the tops of the blocks drawn, where they are seen, for a click */
    u32 pick_count;
    u32 grain; /* 0 files, 1 interfaces, 2 definitions, 3 blocks */
    ViewCmd cmds[8];
    u32 cmd_count;
    u8 cmd_buf[8][1024 + 16384];
};

internal Hot *hot_at(View *v, f32 x, f32 y);
internal Link *link_at(View *v, f32 x, f32 y);
internal Hot *hot_add(View *v, f32 x, f32 y, f32 w, f32 h, u32 kind, u32 arg);
/* view_pager.c */
internal void pager_press(View *v, f32 x, f32 y, u32 clicks);
internal void pager_drag(View *v, f32 x, f32 y);
internal b32 pager_key(View *v, u32 key, u32 mods);
internal b32 pager_char(View *v, u8 c);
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

internal Palette palette(b32 dark) {
    Palette p;
    if (!dark) {
        p.bg = Rgb(0xe8e4da);
        p.dir[0] = Rgb(0xf2eee4);
        p.dir[1] = Rgb(0xece7da);
        p.dir[2] = Rgb(0xf6f3ea);
        p.dir_line = Rgb(0xbfb6a2);
        p.file = Rgb(0xfbf9f3);
        p.file_line = Rgb(0xb0a791);
        p.leaf_line = Rgba(0x000000, 0.20f);
        p.ink = Rgb(0x23211c);
        p.dim = Rgb(0x6f6a5f);
        p.code = Rgb(0x2b2a27);
        p.comment = Rgb(0x8d8778);
        p.greek = Rgba(0x323028, 0.30f);
        p.veil = Rgba(0xe8e4da, 0.66f);
        p.out = Rgb(0xc2410c);
        p.in = Rgb(0x1d6fd1);
        p.sel = Rgb(0x111111);
        p.panel = Rgb(0xfbfaf6);
        p.panel_line = Rgb(0xcfc8b8);
        p.link = Rgb(0x1a56a8);
        p.turn = Rgb(0x0f766e);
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
        p.k_var = Rgb(0xe5f3e4);
        p.k_text = Rgb(0xf0eee7);
        p.k_inst = Rgb(0xf5e9ee);
        p.paint[0] = p.code;
        p.paint[Paint_Comment] = p.comment;
        p.paint[Paint_String] = Rgb(0x3f7a33);
        p.paint[Paint_Number] = Rgb(0xa1560f);
        p.paint[Paint_Keyword] = Rgb(0x7a3e9d);
        p.paint[Paint_Type] = Rgb(0x1f6f7a);
    } else {
        p.bg = Rgb(0x121416);
        p.dir[0] = Rgb(0x191c20);
        p.dir[1] = Rgb(0x1d2126);
        p.dir[2] = Rgb(0x16191c);
        p.dir_line = Rgb(0x3c444e);
        p.file = Rgb(0x22262c);
        p.file_line = Rgb(0x4b5561);
        p.leaf_line = Rgba(0xffffff, 0.15f);
        p.ink = Rgb(0xe3e6ea);
        p.dim = Rgb(0x939aa3);
        p.code = Rgb(0xd4d8dd);
        p.comment = Rgb(0x7c8590);
        p.greek = Rgba(0xd2d7de, 0.28f);
        p.veil = Rgba(0x121416, 0.68f);
        p.out = Rgb(0xff9a57);
        p.in = Rgb(0x6cb2ff);
        p.sel = Rgb(0xffffff);
        p.panel = Rgb(0x1c1f23);
        p.panel_line = Rgb(0x353c45);
        p.link = Rgb(0x8cc4ff);
        p.turn = Rgb(0x2dd4bf);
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
        p.k_fn = Rgb(0x2b3037);
        p.k_type = Rgb(0x243242);
        p.k_enum = Rgb(0x2e2a40);
        p.k_macro = Rgb(0x3a3320);
        p.k_var = Rgb(0x22342a);
        p.k_text = Rgb(0x24272b);
        p.k_inst = Rgb(0x382a33);
        p.paint[0] = p.code;
        p.paint[Paint_Comment] = p.comment;
        p.paint[Paint_String] = Rgb(0xa5c98a);
        p.paint[Paint_Number] = Rgb(0xe0b070);
        p.paint[Paint_Keyword] = Rgb(0xc89bf0);
        p.paint[Paint_Type] = Rgb(0x7fc8d0);
    }
    p.change[Change_Plain] = p.change[Change_Written] = p.glow;
    p.change[Change_New] = p.added;
    p.change[Change_Removed] = p.removed;
    p.change[Change_Busy] = dark ? Rgb(0x7d8794) : Rgb(0x8f97a3);
    p.change[Change_Grew] = p.in;
    p.change[Change_Shrank] = p.mark;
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
internal f32 U(View *v, f32 px) {
    return px * v->ui;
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
    Box64 b = cur_box(v, i);
    return sqrt(b.w * b.h) * v->s >= OPEN_PX * v->ui;
}

internal b32 inside(View *v, u32 a, u32 anc) {
    for (; a != NONE; a = N(v, a)->parent)
        if (a == anc)
            return b_true;
    return b_false;
}

internal b32 off_screen(View *v, u32 i) {
    Box64 b = cur_box(v, i);
    f64 x = b.x * v->s + v->ox, y = b.y * v->s + v->oy;
    return x > v->W || y > v->H || x + b.w * v->s < 0 || y + b.h * v->s < 0;
}

internal String8 display_name(View *v, u32 i) {
    Node *n = N(v, i);
    if (v->grp[i]) {
        /* a group is called after one of its members: say there are more */
        static u8 gbuf[4][300];
        static u32 gturn;
        u8 *b = gbuf[gturn++ & 3];
        int len = n->child_count > 1
                      ? snprintf((char *)b, 300, "%.*s +%u", (int)Min(n->name.size, 250), (char *)n->name.str,
                                 n->child_count - 1)
                      : snprintf((char *)b, 300, "%.*s", (int)Min(n->name.size, 250), (char *)n->name.str);
        return Str8(b, len);
    }
    if (n->name.size)
        return n->name;
    /* text between definitions has no name: say where it is */
    u32 f = v->file_of[i];
    if (f == NONE || f == i)
        return n->id;
    static u8 buf[4][300];
    static u32 turn;
    u8 *b = buf[turn++ & 3];
    int len =
        snprintf((char *)b, 300, "%.*s:%u", (int)Min(N(v, f)->name.size, 250), (char *)N(v, f)->name.str, n->line0);
    return Str8(b, len);
}

internal ViewCmd *command(View *v, ViewCmdKind kind, String8 path, u32 line, String8 text) {
    static ViewCmd dropped;
    if (v->cmd_count == ArrayCount(v->cmds))
        return &dropped;
    u8 *buf = v->cmd_buf[v->cmd_count];
    ViewCmd *c = &v->cmds[v->cmd_count++];
    usize a = Min(path.size, 1000), b = Min(text.size, 16384);
    if (a)
        MemCopy(buf, path.str, a);
    if (b)
        MemCopy(buf + 1024, text.str, b);
    MemZero(c, sizeof(*c));
    c->kind = kind;
    c->line = line;
    c->path = Str8(buf, a);
    c->text = Str8(buf + 1024, b);
    return c;
}

/* a command that says nothing more than what it is */
internal void ask(View *v, ViewCmdKind kind) {
    command(v, kind, Str8(0, 0), 0, Str8(0, 0));
}

ViewCmdKind View_PeekCommand(View *v) {
    return v->cmd_count ? v->cmds[0].kind : VCmd_None;
}
void View_SetBusy(View *v, b32 busy) {
    v->proj_busy = busy;
}

ViewCmd View_NextCommand(View *v) {
    ViewCmd none = { 0 };
    if (!v->cmd_count)
        return none;
    /* the strings are copied out of the slot that is about to be reused */
    static u8 out[1024 + 16384];
    ViewCmd c = v->cmds[0];
    MemCopy(out, v->cmd_buf[0], sizeof(out));
    c.path.str = out;
    c.text.str = out + 1024;
    v->cmd_count--;
    for (u32 i = 0; i < v->cmd_count; i++) {
        v->cmds[i] = v->cmds[i + 1];
        MemCopy(v->cmd_buf[i], v->cmd_buf[i + 1], sizeof(v->cmd_buf[0]));
        v->cmds[i].path.str = v->cmd_buf[i];
        v->cmds[i].text.str = v->cmd_buf[i] + 1024;
    }
    return c;
}

void View_Toast(View *v, String8 text, f64 now) {
    v->toast_len = (u32)Min(text.size, sizeof(v->toast));
    MemCopy(v->toast, text.str, v->toast_len);
    v->toast_t0 = now;
}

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

internal FileText *file_text(View *v, u32 file) {
    if (file == NONE)
        return 0;
    /* what it was, shown till it came again: kept till then */
    if (v->text[file] && !(v->text[file]->stale && !v->proj_busy && Proj_Held(v->proj, N(v, file)->id)))
        return v->text[file];
    if (v->proj_busy)
        return 0; /* another thread is at the project: the next frame after it */
    FileText *ft = PushStruct(v->ix_arena, FileText);
    if (v->proj && !Proj_Held(v->proj, N(v, file)->id)) {
        /* elsewhere and not here yet: asked for with the others this frame wants */
        b32 listed = b_false;
        for (u32 k = 0; k < v->wanted_count && !listed; k++)
            listed = v->wanted[k] == file;
        if (!listed && v->wanted_count < ArrayCount(v->wanted))
            v->wanted[v->wanted_count++] = file;
        /* held before (a change came for it): what it was, meanwhile, so
         * nothing that shows it goes blank and back. Copied: the project's
         * own may be cleared while this is drawn */
        String8 was;
        Paint *was_paints;
        u32 was_count;
        if (!Proj_Stale(v->proj, N(v, file)->id, &was, &was_paints, &was_count))
            return 0;
        ft->stale = b_true;
        ft->text = Str8Copy(v->ix_arena, was);
        ft->paints = PushArray(v->ix_arena, Paint, was_count + 1);
        if (was_count)
            MemCopy(ft->paints, was_paints, sizeof(Paint) * was_count);
        ft->paint_count = was_count;
    } else {
        ft->text = v->proj ? Proj_Text(v->proj, N(v, file)->id) : Str8(0, 0);
        ft->paints = v->proj ? Proj_Paint(v->proj, N(v, file)->id, &ft->paint_count) : 0;
        /* copied: the project clears its own when it next looks at git */
        ft->hunks = v->proj ? Proj_Hunks(v->proj, v->ix_arena, N(v, file)->id, &ft->hunk_count) : 0;
    }
    u32 count = 1;
    for (usize i = 0; i < ft->text.size; i++)
        if (ft->text.str[i] == '\n')
            count++;
    ft->line_at = PushArrayNoZero(v->ix_arena, u32, count + 1);
    u32 l = 0;
    ft->line_at[l++] = 0;
    for (usize i = 0; i < ft->text.size; i++)
        if (ft->text.str[i] == '\n')
            ft->line_at[l++] = (u32)i + 1;
    ft->line_at[l] = (u32)ft->text.size;
    ft->lines = l;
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

internal void fit_box(View *v, Box64 b, f64 max_scale, f64 *s, f64 *cx, f64 *cy) {
    f64 W = v->W > 1 ? v->W : 1280, H = v->H > 1 ? v->H : 800;
    /* a place being looked at goes to the right of the panel that describes it */
    f64 inset = max_scale > 0 && W > 900 * v->ui && !v->panels_hidden ? (LEFT_W + 24) * v->ui : 0;
    f64 sc = Min((W - inset) * 0.84 / b.w, H * 0.84 / b.h);
    if (max_scale > 0 && sc > max_scale)
        sc = max_scale;
    *s = sc;
    *cx = b.x + b.w / 2 - inset / (2 * sc);
    *cy = b.y + b.h / 2;
}

internal void camera_set(View *v, f64 s, f64 cx, f64 cy) {
    v->s = s;
    v->ox = v->W / 2 - cx * s;
    v->oy = v->H / 2 - cy * s;
}

internal f64 reading_scale(View *v) {
    return 7.5 * v->ui;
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
    fit_box(v, b, max_scale, &s, &cx, &cy);
    fly_to(v, s, cx, cy);
}

internal void history_push(View *v) {
    if (!v->ix || v->s <= 0)
        return;
    if (v->hist_at < v->hist_count)
        v->hist_count = v->hist_at; /* drop the forward part */
    if (v->hist_count == MAX_HISTORY) {
        for (u32 i = 1; i < MAX_HISTORY; i++) {
            v->hist[i - 1] = v->hist[i];
            MemCopy(v->hist_ids[i - 1], v->hist_ids[i], sizeof(v->hist_ids[0]));
            v->hist[i - 1].sel.str = v->hist_ids[i - 1];
        }
        v->hist_count--;
    }
    Place *p = &v->hist[v->hist_count];
    p->s = v->s;
    p->cx = (v->W / 2 - v->ox) / v->s;
    p->cy = (v->H / 2 - v->oy) / v->s;
    usize n = Min(v->sel_id.size, sizeof(v->hist_ids[0]));
    MemCopy(v->hist_ids[v->hist_count], v->sel_id.str, n);
    p->sel = Str8(v->hist_ids[v->hist_count], n);
    v->hist_count++;
    v->hist_at = v->hist_count;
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
        if (v->hub[e->dst] && !v->show_hubs)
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

internal void select_node(View *v, u32 node) {
    if (node != v->sel) {
        v->info_scroll = 0;
        v->rel_open[0] = v->rel_open[1] = b_false;
    }
    v->sel = node;
    v->way_count = 0;
    v->out_count = v->in_count = v->use_count = 0;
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

internal void go_to(View *v, u32 node, b32 animate) {
    if (node == NONE)
        return;
    history_push(v);
    select_node(v, node);
    Box64 b = focus_box(v, node);
    if (animate)
        fly_to_box(v, b, reading_scale(v));
    else {
        f64 s, cx, cy;
        fit_box(v, b, reading_scale(v), &s, &cx, &cy);
        camera_set(v, s, cx, cy);
        v->flying = b_false;
    }
}

/* the place of the history we are at: selected again, and flown to */
internal void history_show(View *v) {
    Place *p = &v->hist[v->hist_at];
    select_node(v, p->sel.size ? Idx_Find(v->ix, p->sel) : NONE);
    fly_to(v, p->s, p->cx, p->cy);
}

/* to a place of the history, by where it is in the list */
internal void history_jump(View *v, u32 at) {
    if (at >= v->hist_count)
        return;
    if (v->hist_at == v->hist_count) {
        history_push(v);
        if (at >= v->hist_count)
            return;
    } /* where we are, to come back to */
    v->hist_at = at;
    history_show(v);
}

internal void history_go(View *v, int dir) {
    if (dir < 0) {
        if (!v->hist_at)
            return;
        if (v->hist_at == v->hist_count) { /* remember where we are, to come forward to */
            history_push(v);
            v->hist_at = v->hist_count - 1;
        }
        v->hist_at--;
    } else {
        if (v->hist_at + 1 >= v->hist_count)
            return;
        v->hist_at++;
    }
    history_show(v);
}

/* ---- a new index ---- */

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

View *View_Make(void) {
    Arena *arena = ArenaAlloc(GB(1));
    View *v = PushStruct(arena, View);
    v->arena = arena;
    v->ix_arena = ArenaAlloc(GB(16));
    v->ui = 1;
    v->split = 0.45f;
    v->left_pans = b_true; /* a left drag pans; picking text is the setting `left select` */
    v->sel = v->hover = v->hover_ref = v->flash_ref = v->use_at = v->hover_diff = v->hover_cut = NONE;
    v->moving = v->drop = v->down_node = v->tsel_node = NONE;
    v->pal = palette(b_false);
    v->sel_id = Str8(v->sel_id_buf, 0);
    return v;
}

void View_SetScale(View *v, f32 ui) {
    v->ui = ui > 0.25f ? ui : 1;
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
    v->follow = follow;
}
b32 View_Following(View *v) {
    return v->follow;
}
b32 View_Paused(View *v) {
    return v->paused;
}
void View_SetFolded(View *v, b32 folded) {
    v->panel_folded = folded;
}
void View_SetInfoFolded(View *v, b32 folded) {
    v->info_folded = folded;
}
void View_SetFeedFolded(View *v, b32 folded) {
    v->feed_folded = folded;
}
void View_SetPanelsHidden(View *v, b32 hidden) {
    v->panels_hidden = hidden;
}
void View_SetTilted(View *v, b32 on) {
    v->tilt_on = on;
}
void View_SetLeftPans(View *v, b32 pans) {
    v->left_pans = pans;
    if (pans)
        v->tsel_node = NONE;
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
void View_SetSplit(View *v, f32 split) {
    v->split = split >= 0.15f && split <= 0.85f ? split : 0.45f;
}
void View_SetMiniSize(View *v, u32 size) {
    v->mini_size = Min(size, 2u);
}

void View_SetGrains(View *v, String8 words) {
    v->grain_count = 0;
    usize used = 0;
    while (words.size && v->grain_count < ArrayCount(v->grains)) {
        String8 w = Str8Eat(&words, ' ');
        if (!w.size || used + w.size > sizeof(v->grains_buf))
            continue;
        MemCopy(v->grains_buf + used, w.str, w.size);
        v->grains[v->grain_count++] = Str8(v->grains_buf + used, w.size);
        used += w.size;
    }
}

void View_SetGrain(View *v, String8 grain) {
    if (v->grain_count) {
        /* one of the source's: its place in the list (the first if not there) */
        v->grain = 0;
        for (u32 i = 0; i < v->grain_count; i++)
            if (Str8Match(v->grains[i], grain))
                v->grain = i;
        return;
    }
    v->grain = Str8Match(grain, Str8Lit("file"))        ? 0
               : Str8Match(grain, Str8Lit("interface")) ? 1
               : Str8Match(grain, Str8Lit("block"))     ? 3
                                                        : 2;
}

void View_SetDark(View *v, b32 dark) {
    v->dark = dark;
    v->pal = palette(dark);
}
Color View_Background(View *v) {
    return v->pal.bg;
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
    *x0 = (fx0 - v->ox) / s;
    *y0 = (fy0 - v->oy) / s;
    *x1 = (fx1 - v->ox) / s;
    *y1 = (fy1 - v->oy) / s;
    *scale = s;
    *open_px = OPEN_PX * v->ui; /* is_open: sqrt(w * h) * s at least this */
}

void View_Clear(View *v) {
    if (v->ix)
        Idx_Release(v->ix);
    if (v->ix_arena)
        ArenaRelease(v->ix_arena);
    v->ix_arena = 0;
    v->ix = 0;
    v->proj = 0;
    v->sel = v->hover = v->hover_ref = v->flash_ref = v->use_at = v->hover_diff = NONE;
    v->sel_id = Str8(v->sel_id_buf, 0);
    v->multi_count = v->way_count = 0;
    v->hist_count = v->hist_at = 0;
    v->feed_count = 0;
    v->menu_open = b_false;
    v->searching = b_false;
    v->reach = b_false;
    v->layer_count = 0;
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
internal void edge_types_again(View *v, Index *ix) {
    String8 was[32];
    b32 was_on[32];
    u32 was_count = v->type_count;
    for (u32 i = 0; i < was_count; i++) {
        was[i] = v->types[i];
        was_on[i] = v->type_on[i];
    }
    v->type_count = 0;
    for (u32 i = 0; i < ix->edge_count && v->type_count < ArrayCount(v->types); i++) {
        String8 t = ix->edges[i].type;
        b32 known = b_false;
        for (u32 k = 0; k < v->type_count && !known; k++) {
            known = Str8Match(v->types[k], t);
        }
        if (known) {
            continue;
        }
        b32 on = !Str8Match(t, Str8Lit("cochange"));
        for (u32 q = 0; q < was_count; q++) {
            if (Str8Match(was[q], t)) {
                on = was_on[q];
            }
        }
        v->types[v->type_count] = Str8Copy(v->arena, t);
        v->type_on[v->type_count++] = on;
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

/* a change goes on the log of what happened, the oldest dropped when it is full */
internal void feed_add_change(View *v, u32 at, b32 fresh, u8 change, f64 now) {
    Node *nd = N(v, at);
    if (!nd->id.size || nd->id.size > sizeof(v->feed[0].id)) {
        return;
    }
    if (v->feed_count == ArrayCount(v->feed)) {
        for (u32 k = 1; k < v->feed_count; k++) {
            v->feed[k - 1] = v->feed[k];
        }
        v->feed_count--;
    }
    if (v->feed_up) {
        v->feed_up++; /* reading further back: stay on the same lines */
    }

    /* a piece of text between definitions has no name of its own: it is told by its file and line */
    String8 name = display_name(v, at);
    u32 f = v->file_of[at];
    String8 where = Str8(0, 0);
    if (nd->name.size) {
        if (f != NONE && f != at) {
            where = N(v, f)->name;
        } else if (nd->parent != NONE) {
            where = N(v, nd->parent)->id;
        }
    }

    FeedEntry *e = &v->feed[v->feed_count++];
    MemCopy(e->id, nd->id.str, nd->id.size);
    e->id_len = (u32)nd->id.size;
    e->name_len = (u32)Min(name.size, sizeof(e->name));
    MemCopy(e->name, name.str, e->name_len);
    e->where_len = (u32)Min(where.size, sizeof(e->where));
    MemCopy(e->where, where.str, e->where_len);
    e->at = now;
    e->fresh = fresh;
    e->change = change;
    e->kind = Feed_Change;
    e->text_len = 0;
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

void View_SetIndex(View *v, Project *p, Index *ix, f64 now) {
    Index *old = v->ix;
    v->wanted_count = 0; /* nodes of the index before */
    if (v->proj != p)
        View_SetStats(v, Str8(0, 0), Str8(0, 0)); /* another project: none of the last one's stats */
    b32 same_project = old && v->proj == p;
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
    arrival_glow(ix, now, &a);
    if (same_project) {
        arrival_new_from_parents(ix, &a);
        arrival_recent(ix, now, &a);
    }

    /* the selection, by its id: found again in the new index */
    u8 keep_sel[1024];
    usize keep_n = v->sel_id.size;
    MemCopy(keep_sel, v->sel_id.str, keep_n);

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
    v->text = PushArray(next, FileText *, n + 1);
    v->acc = PushArray(next, u32, n + 1);
    v->acc_near = PushArray(next, u8, n + 1);
    v->blocks = PushArrayNoZero(next, u32, n + 1);
    v->touched = PushArrayNoZero(next, u32, n + 1);
    v->out = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    v->in = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    v->out_top = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    v->in_top = PushArrayNoZero(next, Rel, ix->edge_count + 1);

    /* what is derived from it */
    classify_nodes(v, ix);
    edge_types_again(v, ix);
    uncommitted_again(v, ix);
    find_hubs(v, ix);
    order_mentions(v, ix);

    /* nothing under the pointer or being dragged any more */
    v->hover = v->hover_ref = v->flash_ref = v->hover_diff = v->tsel_node = NONE;
    v->moving = v->drop = v->down_node = NONE;
    v->down = b_false;
    v->multi_count = 0;
    v->hit_count = 0;
    if (!same_project) {
        v->layer_count = 0;
        v->feed_count = 0;
        v->feed_up = 0;
    }
    layers_rebuild(v);
    select_node(v, keep_n && same_project ? Idx_Find(ix, Str8(keep_sel, keep_n)) : NONE);

    if (!same_project) {
        v->morphing = b_false;
        v->recent_count = 0;
        v->hist_count = v->hist_at = 0;
        v->fitted = b_false;
        v->now = now;
        return;
    }

    /* the same project: boxes glide to their new places, and what changed goes on the log */
    v->morphing = a.any_moved;
    v->morph_t0 = now;
    for (u32 q = 0; q < a.recent_count; q++) {
        feed_add_change(v, a.recent[q], a.recent_new[q], a.change[a.recent[q]], now);
    }
    if (a.recent_count) {
        MemCopy(v->recent, a.recent, sizeof(u32) * a.recent_count);
        v->recent_count = a.recent_count;
        v->recent_at = 0;
        if (v->follow && !v->down) {
            go_to(v, biggest_of(ix, a.recent, a.recent_count), v->W > 0);
            v->recent_at = 1;
        }
    } else {
        v->recent_count = 0; /* node numbers are those of the old index */
    }
    v->now = now;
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
    fit_box(v, v->box[v->ix->root], 0, &s, &cx, &cy);
    camera_set(v, s, cx, cy);
    v->flying = b_false;
    v->fitted = b_true;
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
    if (!v->multi_count && v->sel != NONE && v->sel != at)
        v->multi[v->multi_count++] = v->sel;
    if (!in_multi(v, at))
        v->multi[v->multi_count++] = at;
    select_node(v, at);
    return b_true;
}

/* what the pointer would do here: 0 nothing in particular, 1 a click does something, 2 it is carrying a box */
u32 View_Cursor(View *v) {
    if (!v->ix)
        return 0;
    if (v->moving != NONE)
        return 2;
    if (v->down && v->dragged)
        return 0;
    Hot *h = hot_at(v, v->mx, v->my);
    if (h)
        return h->kind == Hot_Panel ? 0 : 1;
    if (v->sel != NONE && v->way_count < 2 && link_at(v, v->mx, v->my))
        return 1;
    if (v->tsel_drag)
        return 3;
    u32 at = node_at(v, v->mx, v->my);
    if (at != NONE && ref_at(v, at, v->mx, v->my) != NONE)
        return 1;
    u32 l, b;
    if (!v->left_pans && at != NONE && text_point(v, at, v->mx, v->my, b_false, &l, &b))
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
    return i < v->way_count ? N(v, v->way[i])->id : Str8(0, 0);
}

void View_Zoom(View *v, f64 factor) {
    f64 cx = (v->W / 2 - v->ox) / v->s, cy = (v->H / 2 - v->oy) / v->s;
    camera_set(v, v->s * factor, cx, cy);
}

b32 View_Animating(View *v) {
    if (v->flying || v->morphing || v->zoom_to > 0)
        return b_true;
    if (v->tilt != (v->tilt_on && !tilt_reading(v) ? 1.0f : 0.0f))
        return b_true; /* tilting or flattening */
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
    if (v->searching || v->pins_open || v->hist_open) {
        /* the caret is on for 0.55 of every second */
        f64 f = fmod(now, 1.0);
        SOONER(f < 0.55 ? 0.55 - f : 1.0 - f);
    }
    if (v->follow && v->feed_count)
        SOONER(1.0 - fmod(now, 1.0)); /* "12s" becomes "13s" */
#undef SOONER
    return next;
}

/* ---- search ---- */

/* how well `q` (lowercase) is found in `s`: every character in order;
 * better when together, at the start, or at the start of a word */
internal i32 fuzzy(String8 q, String8 s) {
    if (!q.size)
        return 0;
    i32 score = 0;
    usize qi = 0, last = STR8_NOT_FOUND;
    for (usize i = 0; i < s.size && qi < q.size; i++) {
        u8 c = s.str[i];
        u8 lc = c >= 'A' && c <= 'Z' ? c + 32 : c;
        if (lc != q.str[qi])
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
    if (qi < q.size)
        return -1;
    return score * 16 - (i32)Min(s.size, 200);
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

internal void run_search(View *v) {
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
    b32 by_path = Str8FindByte(q, '/') != STR8_NOT_FOUND || Str8FindByte(q, '#') != STR8_NOT_FOUND;
    i32 scores[MAX_HITS];
    for (u32 i = 0; i < v->ix->node_count; i++) {
        Node *n = N(v, i);
        if (!n->name.size)
            continue;
        i32 sc = fuzzy(q, by_path ? n->id : n->name);
        if (sc < 0)
            continue;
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

void View_Search(View *v, String8 query) {
    v->searching = b_true;
    v->prompt = Prompt_Search;
    v->query_len = (u32)Min(query.size, sizeof(v->query));
    MemCopy(v->query, query.str, v->query_len);
    run_search(v);
}

#include "view_tilt.c"

#include "view_map.c"

#include "view_layers.c"

#include "view_focus.c"

#include "view_panels.c"

#include "view_stats.c"

#include "view_pager.c"

#include "view_lists.c"

#include "view_menu.c"

#include "view_edit.c"

/* ---- input ---- */

internal void toggle_layer(View *v, u32 k) {
    if (k >= v->layer_count)
        return;
    String8 name = layer_name(v, k);
    if (!v->layers[k].ran) {
        /* not asked yet: the application runs it, and says when it has */
        command(v, VCmd_Layer, Str8(0, 0), 1, name);
        return;
    }
    b32 on = !v->layers[k].on;
    /* one layer at a time: two say less than one */
    if (on)
        for (u32 o = 0; o < v->layer_count; o++) {
            if (o == k)
                continue;
            if (v->layers[o].on)
                command(v, VCmd_Layer, Str8(0, 0), 0, layer_name(v, o));
            v->layers[o].on = b_false;
        }
    v->layers[k].on = on;
    command(v, VCmd_Layer, Str8(0, 0), on ? 2 : 0, name); /* 2: on again, nothing to run */
    layers_rebuild(v);
    select_node(v, v->sel);
}

/* the scroll bar of the panel, held, follows the pointer */
internal void bar_move(View *v, f32 y) {
    f32 room = v->bar_track - v->bar_h;
    if (room <= 0 || v->info_over <= 0)
        return;
    v->info_scroll = Clamp(0, (y - v->bar_grab - v->bar_top) / room * v->info_over, v->info_over);
}

/* the log's scroll bar, held: at the top the oldest, at the bottom the newest */
internal void fbar_move(View *v, f32 y) {
    f32 room = v->fbar_track - v->fbar_h;
    if (room <= 0 || !v->fbar_back)
        return;
    f32 pos = Clamp(0, (y - v->fbar_grab - v->fbar_top) / room, 1);
    v->feed_up = (u32)((1 - pos) * v->fbar_back + 0.5f);
}

internal void mini_move(View *v, f32 x, f32 y) {
    f32 mx, my, mw, mh;
    f64 k;
    mini_geo(v, &mx, &my, &mw, &mh, &k);
    Box64 rb = v->box[v->ix->root];
    camera_set(v, v->s, rb.x + (x - mx) / k, rb.y + (y - my) / k);
    v->flying = b_false;
}

void View_MouseMove(View *v, f32 x, f32 y) {
    f32 dx = x - v->mx, dy = y - v->my;
    v->mx = x;
    v->my = y;
    if (!v->ix)
        return;
    if (v->tilt > 0) {
        /* tilted: the map point under the pointer follows it */
        f32 ax, ay, bx, by;
        tilt_unproject(v, x - dx, y - dy, &ax, &ay);
        tilt_unproject(v, x, y, &bx, &by);
        dx = bx - ax;
        dy = by - ay;
    }
    if (v->mid_pan) {
        v->ox += dx;
        v->oy += dy;
        v->flying = b_false;
        return;
    }
    if (v->down) {
        if (v->mini_drag) {
            mini_move(v, x, y);
            return;
        }
        if (v->bar_drag) {
            bar_move(v, y);
            return;
        }
        if (v->fbar_drag) {
            fbar_move(v, y);
            return;
        }
        if (v->pager.dragging) {
            v->pager.x = x - v->pager.grab_x;
            v->pager.y = y - v->pager.grab_y;
            return;
        }
        if (v->pager.selecting) {
            pager_drag(v, x, y);
            return;
        }
        if (v->split_drag) {
            f32 avail = v->H - U(v, LEFT_TOP) - U(v, 12);
            if (avail > 1)
                v->split = Clamp(0.15f, (y - U(v, LEFT_TOP)) / avail, 0.85f);
            return;
        }
        /* a finger is not as steady as a mouse: a tap may wander further */
        if (fabsf(x - v->down_x) + fabsf(y - v->down_y) > U(v, v->touch ? 12 : 4))
            v->dragged = b_true;
        if (v->tsel_drag) {
            /* picking out text: its end follows the pointer, held to the piece it began in */
            u32 l, b;
            if (v->dragged && text_point(v, v->tsel_node, x, y, b_true, &l, &b)) {
                v->tsel_b_line = l;
                v->tsel_b_byte = b;
            }
            return;
        }
        b32 armed = v->edit_mode || (v->down_mods & VMod_Alt);
        if (v->dragged && armed && v->moving == NONE && v->down_node != NONE && N(v, v->down_node)->parent != NONE) {
            v->moving = v->down_node;
            Box64 b = v->box[v->moving];
            f64 gx, gy;
            map_point(v, v->down_x, v->down_y, &gx, &gy);
            v->grab_x = gx - b.x;
            v->grab_y = gy - b.y;
        }
        if (v->moving != NONE) {
            u32 under;
            v->drop = drop_target(v, x, y, &under);
            return;
        }
        if (v->dragged && !armed) {
            v->ox += dx;
            v->oy += dy;
            v->flying = b_false;
        }
        return;
    }
    if (hot_at(v, x, y)) {
        v->hover = v->hover_ref = v->hover_diff = NONE;
        return;
    }
    v->hover = node_at(v, x, y);
    v->hover_ref = ref_at(v, v->hover, x, y);
    v->hover_diff = diff_at(v, v->hover, x, y);
    v->hover_diff_node = v->hover;
    v->hover_cut_line = v->hover_ref == NONE ? cut_at(v, v->hover, x, y) : 0;
    v->hover_cut = v->hover;
}

/* a click on the timeline: an agent's steps open or fold; anything else goes to its place */
internal void click_feed(View *v, u32 q) {
    if (q >= v->feed_count) {
        return;
    }
    FeedEntry *e = &v->feed[q];
    if (e->kind == Feed_Act) {
        e->open = !e->open;
        return;
    }
    u32 at = place_find(v, Str8(e->id, e->id_len));
    if (at != NONE) {
        go_to(v, at, b_true);
    }
}

/* one step of an opened line of what an agent did (q << 8 | k): to its place */
internal void click_step(View *v, u32 arg) {
    u32 q = arg >> 8, k = arg & 0xff;
    if (q >= v->feed_count) {
        return;
    }
    String8 rest = Str8(v->feed[q].places, v->feed[q].places_len), place = { 0 };
    for (u32 j = 0; j <= k && rest.size; j++) {
        place = Str8Eat(&rest, '\n');
    }
    u32 at = place.size ? place_find(v, place) : NONE;
    if (at != NONE) {
        go_to(v, at, b_true);
    }
}

/* a scroll bar taken at y: where it is held, or on its track, by its middle */
internal f32 bar_grab_at(f32 y, f32 bar_y, f32 bar_h) {
    return y >= bar_y && y < bar_y + bar_h ? y - bar_y : bar_h / 2;
}

internal void grab_feed_bar(View *v, f32 y) {
    f32 at_back = v->fbar_back ? 1 - (f32)v->feed_up / (f32)v->fbar_back : 1;
    f32 by = v->fbar_top + (v->fbar_track - v->fbar_h) * at_back;
    v->fbar_grab = bar_grab_at(y, by, v->fbar_h);
    v->down = b_true;
    v->fbar_drag = b_true;
    fbar_move(v, y);
}

internal void grab_info_bar(View *v, f32 y) {
    f32 by = v->bar_top + (v->bar_track - v->bar_h) * (v->info_over > 0 ? v->info_scroll / v->info_over : 0);
    v->bar_grab = bar_grab_at(y, by, v->bar_h);
    v->down = b_true;
    v->bar_drag = b_true;
    bar_move(v, y);
}

/* a left click on something drawn to be clicked: a row, a button, a bar */
internal void click_hot(View *v, Hot *h, f32 x, f32 y) {
    switch (h->kind) {
    case Hot_Node:
        go_to(v, h->arg, b_true);
        break;
    case Hot_Layer:
        if (h->arg == v->type_count) {
            v->show_hubs = !v->show_hubs;
            select_node(v, v->sel);
            break;
        }
        v->type_on[h->arg] = !v->type_on[h->arg];
        v->out_top_count = top_rels(v, v->out, v->out_count, v->out_top, &v->out_distinct);
        v->in_top_count = top_rels(v, v->in, v->in_count, v->in_top, &v->in_distinct);
        break;
    case Hot_VLayer:
        toggle_layer(v, h->arg);
        break;
    case Hot_Setting:
        pick_setting(v, h->arg);
        break;
    case Hot_Hist:
        list_take(v, h->arg);
        break;
    case Hot_Use:
        go_to_use(v, h->arg);
        break;
    case Hot_Arrow:
        arrow_take(v, h->arg);
        break;
    case Hot_Turn:
        turn_take(v, h->arg);
        break;
    case Hot_Tilt:
        tilt_toggle(v);
        break;
    case Hot_Feed:
        click_feed(v, h->arg);
        break;
    case Hot_Step:
        click_step(v, h->arg);
        break;
    case Hot_Pin: {
        v->pins_open = b_false;
        u32 at = h->arg < v->pin_count ? Idx_Find(v->ix, Str8(v->pins[h->arg].id, v->pins[h->arg].id_len)) : NONE;
        if (at != NONE)
            go_to(v, at, b_true);
    } break;
    case Hot_More:
        v->rel_open[h->arg & 1] = !v->rel_open[h->arg & 1];
        break;
    case Hot_FeedFold:
        v->feed_folded = !v->feed_folded;
        command(v, VCmd_Setting, Str8Lit("log"), 1, v->feed_folded ? Str8Lit("folded") : Str8(0, 0));
        break;
    case Hot_InfoFold:
        v->info_folded = !v->info_folded;
        command(v, VCmd_Setting, Str8Lit("info"), 1, v->info_folded ? Str8(0, 0) : Str8Lit("open"));
        break;
    case Hot_StatFold:
        v->stats_folded = !v->stats_folded;
        break;
    case Hot_Kind:
        kind_step(v, h->arg);
        break;
    case Hot_Unfold:
        pager_open(v, h->arg);
        break;
    case Hot_PagerPos:
        v->pager.focused = v->pager.typing = b_true; /* the page number: type another */
        v->pager.typed_len = 0;
        break;
    case Hot_PagerTitle:
        v->down = b_true;
        v->pager.dragging = b_true;
        v->pager.grab_x = x - v->pager.x;
        v->pager.grab_y = y - v->pager.y;
        break;
    case Hot_PagerPrev:
        pager_go(v, v->pager.page - 1);
        break;
    case Hot_PagerNext:
        pager_go(v, v->pager.page + 1);
        break;
    case Hot_PagerClose:
        pager_close(v);
        break;
    case Hot_PagerBody:
        pager_press(v, x, y, v->down_clicks); /* the cursor there; held, a selection; twice, a word */
        break;
    case Hot_PagerLink:
        pager_follow(v, h->arg);
        break;
    case Hot_Stat: {
        u32 at = h->arg < v->stat_count && v->stats[h->arg].place.size ? Idx_Find(v->ix, v->stats[h->arg].place) : NONE;
        if (at != NONE)
            go_to(v, at, b_true);
    } break;
    case Hot_Fold:
        v->panel_folded = !v->panel_folded;
        command(v, VCmd_Setting, Str8Lit("panel"), 1, v->panel_folded ? Str8Lit("folded") : Str8(0, 0));
        break;
    case Hot_Grain:
        pick_grain(v, h->arg);
        break;
    case Hot_Hit:
        searched_add(v, v->hits[h->arg]);
        go_to(v, v->hits[h->arg], b_true);
        v->searching = b_false;
        break;
    case Hot_Search:
        v->searching = b_true;
        v->prompt = Prompt_Search;
        run_search(v);
        break;
    case Hot_Mini:
        v->down = b_true;
        v->mini_drag = b_true;
        mini_move(v, x, y);
        break;
    case Hot_Split:
        v->down = b_true;
        v->split_drag = b_true;
        break;
    case Hot_Panels:
        panels_toggle(v);
        break;
    case Hot_FeedBar:
        grab_feed_bar(v, y);
        break;
    case Hot_InfoBar:
        grab_info_bar(v, y);
        break;
    case Hot_MiniSize: {
        v->mini_size = (v->mini_size + 1) % 3;
        char const *names[] = { "", "big", "off" };
        command(v, VCmd_Setting, Str8Lit("minimap"), 1, Str8C(names[v->mini_size]));
    } break;
    default:
        break;
    }
}

/* a left press on the map itself: what a drag would move, or text it would pick out; two clicks go there */
internal void press_map(View *v, f32 x, f32 y, u32 clicks, u32 mods) {
    if (v->searching)
        v->searching = b_false;
    v->down = b_true;
    v->dragged = b_false;
    v->mini_drag = b_false;
    v->down_x = x;
    v->down_y = y;
    v->down_mods = mods;
    /* what a drag would move: the selection if the pointer is on it, else what is under it */
    v->down_node = node_at(v, x, y);
    /* on code that can be read, a drag picks out text (unless left drags pan, or it is a finger, or a move) */
    v->tsel_drag = b_false;
    if (!v->left_pans && !v->touch && clicks < 2 && !v->edit_mode && !(mods & VMod_Alt)) {
        u32 l, b;
        if (v->down_node != NONE && text_point(v, v->down_node, x, y, b_false, &l, &b)) {
            v->tsel_drag = b_true;
            v->tsel_node = v->down_node;
            v->tsel_a_line = v->tsel_b_line = l;
            v->tsel_a_byte = v->tsel_b_byte = b;
        } else
            v->tsel_node = NONE;
    }
    if (v->sel != NONE && v->down_node != NONE && inside(v, v->down_node, v->sel))
        v->down_node = v->sel;
    if (clicks >= 2) {
        u32 at = node_at(v, x, y);
        if (at != NONE) {
            go_to(v, at, b_true);
            v->down = b_false;
        }
    }
}

void View_MouseDown(View *v, u32 button, f32 x, f32 y, u32 clicks, u32 mods) {
    v->mx = x;
    v->my = y;
    v->fling_vx = v->fling_vy = 0; /* a touch stops a gliding map */
    if (!v->ix)
        return;
    if (button == VButton_Back) {
        history_go(v, -1);
        return;
    }
    if (button == VButton_Forward) {
        history_go(v, 1);
        return;
    }
    /* the middle button pans, over anything: nothing is picked or moved */
    if (button == VButton_Middle) {
        v->mid_pan = b_true;
        v->flying = b_false;
        v->zoom_to = 0;
        return;
    }
    if (button == VButton_Right) {
        /* over a panel there is nothing to ask about */
        Hot *over = v->menu_open ? 0 : hot_at(v, x, y);
        if (!over && !v->help && !v->grain_menu && !v->settings_open)
            menu_open_at(v, x, y);
        else
            v->menu_open = b_false;
        return;
    }
    if (button != VButton_Left)
        return;
    v->down_clicks = clicks;
    /* the pager keeps the keys while it is clicked on, and leaves them to the map when anything else is */
    if (v->pager.open) {
        Hot *on = hot_at(v, x, y);
        v->pager.focused = on && on->kind >= Hot_Unfold && on->kind <= Hot_PagerPos;
        if (!v->pager.focused)
            v->pager.typing = b_false;
    }
    if (v->help) {
        v->help = b_false;
        return;
    }
    if (v->pins_open || v->hist_open) {
        Hot *m = hot_at(v, x, y);
        if (m && m->kind == Hot_PinDel) {
            pin_remove(v, m->arg);
        } else if (m && (m->kind == Hot_Pin || m->kind == Hot_Hist))
            list_take(v, m->arg);
        else if (!m || m->kind != Hot_Panel)
            v->pins_open = v->hist_open = b_false;
        return;
    }
    if (v->menu_open) {
        Hot *m = hot_at(v, x, y);
        if (m && m->kind == Hot_Menu)
            menu_do(v, m->arg);
        else
            v->menu_open = b_false;
        return;
    }
    Hot *h = hot_at(v, x, y);
    if (h) {
        click_hot(v, h, x, y);
        return;
    }
    if (v->grain_menu) {
        v->grain_menu = b_false;
        return;
    }
    press_map(v, x, y, clicks, mods);
}

void View_MouseUp(View *v, u32 button, f32 x, f32 y) {
    if (button == VButton_Middle) {
        v->mid_pan = b_false;
        return;
    }
    if (button != VButton_Left || !v->down)
        return;
    v->down = b_false;
    if (v->tsel_drag) {
        v->tsel_drag = b_false;
        /* text was picked out: that was all. Only a click: nothing picked, and the click is a click */
        if (v->tsel_a_line != v->tsel_b_line || v->tsel_a_byte != v->tsel_b_byte)
            return;
        v->tsel_node = NONE;
    }
    if (v->mini_drag) {
        v->mini_drag = b_false;
        return;
    }
    if (v->pager.dragging) {
        v->pager.dragging = b_false;
        return;
    }
    if (v->pager.selecting) {
        v->pager.selecting = b_false;
        return;
    }
    if (v->bar_drag) {
        v->bar_drag = b_false;
        return;
    }
    if (v->fbar_drag) {
        v->fbar_drag = b_false;
        return;
    }
    if (v->split_drag) {
        v->split_drag = b_false;
        char t[16];
        int n = snprintf(t, sizeof(t), "%.2f", v->split);
        command(v, VCmd_Setting, Str8Lit("split"), 1, Str8(t, n));
        return;
    }
    if (v->moving != NONE) {
        drop_moving(v, x, y);
        return;
    }
    if (v->dragged || !v->ix)
        return;
    /* a click. A line of the selection: go to its far end */
    if (v->sel != NONE) {
        Link *l = link_at(v, x, y);
        if (l) {
            f32 da = (l->ax - x) * (l->ax - x) + (l->ay - y) * (l->ay - y);
            f32 db = (l->bx - x) * (l->bx - x) + (l->by - y) * (l->by - y);
            u32 keep = v->sel;
            /* to where it uses the selection, if it does: that line, not the whole of it */
            if (db >= da || off_screen(v, l->node)) {
                u32 k = first_use_in(v, l->node);
                if (k != NONE) {
                    go_to_use(v, k);
                    return;
                }
            }
            history_push(v);
            if (db >= da || off_screen(v, l->node))
                fly_to_box(v, focus_box(v, l->node), reading_scale(v));
            else
                fly_to_box(v, focus_box(v, keep), reading_scale(v));
            return;
        }
    }
    u32 at = node_at(v, x, y);
    u32 ref = ref_at(v, at, x, y);
    if (ref != NONE) {
        go_to(v, v->ix->refs[ref].dst, b_true);
        return;
    }
    if ((v->down_mods & VMod_Shift) && at != NONE) {
        /* Shift: pick one more (or one less) */
        if (!v->multi_count && v->sel != NONE && v->sel != at)
            v->multi[v->multi_count++] = v->sel;
        u32 k = 0;
        while (k < v->multi_count && v->multi[k] != at)
            k++;
        if (k < v->multi_count) {
            v->multi[k] = v->multi[--v->multi_count];
            select_node(v, v->multi_count ? v->multi[v->multi_count - 1] : NONE);
        } else if (v->multi_count < ArrayCount(v->multi)) {
            v->multi[v->multi_count++] = at;
            select_node(v, at);
        }
        char msg[96];
        int n = v->multi_count == 2
                    ? snprintf(msg, sizeof(msg), "%s", TRF("2 selected  \xc2\xb7  w shows the path between them"))
                    : snprintf(msg, sizeof(msg), TRF("%u selected"), v->multi_count);
        if (v->multi_count > 1)
            View_Toast(v, Str8(msg, n), v->now);
        return;
    }
    v->multi_count = 0;
    /* where the eye was is remembered: [ goes back to it */
    if (at != NONE && at != v->sel && v->sel != NONE)
        history_push(v);
    select_node(v, at == v->sel ? NONE : at);
}

void View_Wheel(View *v, f32 x, f32 y, f32 dy, u32 mods) {
    Unused(mods);
    if (!v->ix || v->s <= 0)
        return;
    /* over a source's stats, too tall for their room: they scroll */
    if (v->stat_count && v->stats_over > 0 && x >= v->stats_x && x < v->stats_x + v->stats_w && y >= v->stats_y &&
        y < v->stats_y + v->stats_h) {
        v->stats_scroll = Clamp(0, v->stats_scroll - dy * U(v, 21) * 2, v->stats_over);
        return;
    }
    /* over the pager the wheel reads down its page */
    if (pager_wheel(v, x, y, dy, (mods & VMod_Shift) != 0))
        return;
    /* over the log of changes the wheel reads back through it */
    if (v->feed_w > 0 && !v->feed_folded && x >= v->feed_x && x < v->feed_x + v->feed_w && y >= v->feed_y &&
        y < v->feed_y + v->feed_h) {
        i32 step = dy > 0 ? 2 : -2;
        i32 up = (i32)v->feed_up + step;
        v->feed_up = up < 0 ? 0 : (u32)up; /* the top is held to in drawing */
        return;
    }
    /* over the panel of the selection, too tall for the window: its lists scroll */
    if (v->info_over > 0 && x >= v->info_x && x < v->info_x + v->info_w && y >= v->info_y &&
        y < v->info_y + v->info_h) {
        v->info_scroll = Clamp(0, v->info_scroll - dy * U(v, 44), v->info_over);
        return;
    }
    Hot *h = hot_at(v, x, y);
    if (h && h->kind != Hot_Mini)
        return;
    Box64 rb = v->box[v->ix->root];
    f64 min_s = Min(v->W / rb.w, v->H / rb.h) * 0.3, max_s = 40 * v->ui;
    /* notches add up while the glide is still on its way */
    f64 from = v->zoom_to > 0 ? v->zoom_to : v->s;
    v->zoom_to = Clamp(min_s, from * exp(dy * 0.2), max_s);
    tilt_unproject(v, x, y, &x, &y); /* about the map point under the pointer */
    v->zoom_x = x;
    v->zoom_y = y;
    v->flying = b_false;
}

void View_ZoomBy(View *v, f32 x, f32 y, f64 factor) {
    if (!v->ix || v->s <= 0 || factor <= 0)
        return;
    Box64 rb = v->box[v->ix->root];
    f64 min_s = Min(v->W / rb.w, v->H / rb.h) * 0.3, max_s = 40 * v->ui;
    f64 s = Clamp(min_s, v->s * factor, max_s), k = s / v->s;
    v->ox = x - (x - v->ox) * k;
    v->oy = y - (y - v->oy) * k;
    v->s = s;
    v->zoom_to = 0;
    v->flying = b_false;
}

void View_PanBy(View *v, f32 dx, f32 dy) {
    v->ox += dx;
    v->oy += dy;
    v->flying = b_false;
}

void View_MouseCancel(View *v) {
    v->down = b_false;
    v->dragged = b_false;
    v->mini_drag = b_false;
    v->bar_drag = b_false;
    v->split_drag = b_false;
    v->fbar_drag = b_false;
    v->moving = NONE;
}

internal void edit_selection(View *v) {
    u32 i = v->sel != NONE ? v->sel : v->hover;
    if (i == NONE)
        return;
    u32 f = v->file_of[i];
    if (f == NONE) {
        View_Toast(v, TR("select a file, or something in a file"), v->now);
        return;
    }
    command(v, VCmd_Edit, N(v, f)->id, N(v, i)->line0 ? N(v, i)->line0 : 1, Str8(0, 0));
}

internal void start_rename(View *v) {
    u32 i = v->sel;
    if (i == NONE) {
        View_Toast(v, TR("select something to rename first"), v->now);
        return;
    }
    Node *n = N(v, i);
    if (!n->name.size || n->parent == NONE) {
        View_Toast(v, TR("this can't be renamed"), v->now);
        return;
    }
    v->searching = b_true;
    v->prompt = Prompt_Rename;
    v->prompt_node = i;
    v->query_len = (u32)Min(n->name.size, sizeof(v->query));
    MemCopy(v->query, n->name.str, v->query_len);
    v->hit_count = 0;
}

/* Backspace in a line being typed: its last character (all of a UTF-8 one), or all of it */
internal void text_back(u8 const *text, u32 *len, b32 all) {
    if (all)
        *len = 0;
    while (*len && (text[*len - 1] & 0xc0) == 0x80)
        (*len)--;
    if (*len)
        (*len)--;
}

void View_Key(View *v, u32 key, u32 mods) {
    if (!v->ix)
        return;
    /* the pager has the keys while it has focus, and nothing else that takes them is open */
    b32 other =
        v->searching || v->pins_open || v->hist_open || v->menu_open || v->grain_menu || v->help || v->settings_open;
    if (v->pager.open && v->pager.focused && !other && pager_key(v, key, mods))
        return;
    if (v->grain_menu) {
        if (key == VKey_Escape)
            v->grain_menu = b_false;
        return;
    }
    if (v->help) {
        v->help = b_false;
        if (key == VKey_Escape)
            return;
    }
    if (v->menu_open) {
        v->menu_open = b_false;
        if (key == VKey_Escape)
            return;
    }
    if (v->hist_open || v->pins_open) {
        u32 rows[24];
        u32 count = list_rows(v, rows, ArrayCount(rows));
        switch (key) {
        case VKey_Escape:
            v->hist_open = v->pins_open = b_false;
            break;
        case VKey_Enter:
            if (v->list_at < count)
                list_take(v, rows[v->list_at]);
            break;
        case VKey_Down:
        case VKey_Tab:
            if (count)
                v->list_at = (v->list_at + 1) % count;
            break;
        case VKey_Up:
            if (count)
                v->list_at = (v->list_at + count - 1) % count;
            break;
        case VKey_Delete:
            if (v->pins_open && v->list_at < count)
                pin_remove(v, rows[v->list_at]);
            break;
        case VKey_Backspace:
            text_back(v->list_query, &v->list_len, mods & VMod_Ctrl);
            v->list_at = 0;
            break;
        default:
            break;
        }
        return;
    }
    if (v->settings_open && !v->searching && key == VKey_Escape) {
        v->settings_open = b_false;
        return;
    }
    if (v->searching) {
        switch (key) {
        case VKey_Escape:
            v->searching = b_false;
            break;
        case VKey_Enter:
            v->searching = b_false;
            if (v->prompt == Prompt_Search) {
                if (v->hit_count) {
                    searched_add(v, v->hits[v->hit_at]);
                    go_to(v, v->hits[v->hit_at], b_true);
                }
                break;
            }
            if (v->prompt == Prompt_Note) {
                if (v->prompt_node != NONE && v->prompt_node < v->ix->node_count)
                    pin_set(v, v->prompt_node, Str8(v->query, v->query_len), b_false);
                break;
            }
            if (v->prompt == Prompt_Setting) {
                command(v, VCmd_Setting, Str8(v->settings[v->setting_at].key, v->settings[v->setting_at].key_len), 1,
                        Str8(v->query, v->query_len));
                break;
            }
            if (!v->query_len || v->prompt_node == NONE || v->prompt_node >= v->ix->node_count)
                break;
            if (v->prompt == Prompt_Rename) {
                op_send(v, "rename", v->prompt_node, Str8(v->query, v->query_len), Str8(0, 0), b_false, 0, 0);
            } else {
                u8 buf[900];
                String8 d = prompt_dir(v);
                int len = snprintf((char *)buf, sizeof(buf), "new\tfile\t%.*s%s%.*s", (int)Min(d.size, 500),
                                   (char *)d.str, d.size ? "/" : "", (int)v->query_len, (char *)v->query);
                command(v, VCmd_Op, Str8(0, 0), 0, Str8(buf, len));
            }
            break;
        case VKey_Backspace:
            text_back(v->query, &v->query_len, mods & VMod_Ctrl);
            if (v->prompt == Prompt_Search)
                run_search(v);
            break;
        case VKey_Down:
        case VKey_Tab:
            if (v->hit_count)
                v->hit_at = (v->hit_at + 1) % v->hit_count;
            break;
        case VKey_Up:
            if (v->hit_count)
                v->hit_at = (v->hit_at + v->hit_count - 1) % v->hit_count;
            break;
        default:
            break;
        }
        return;
    }
    f32 step = U(v, 120);
    switch (key) {
    case VKey_Escape:
        if (v->tsel_node != NONE)
            v->tsel_node = NONE; /* the text picked out first */
        else if (v->moving != NONE) {
            v->moving = v->drop = NONE;
            v->down = b_false;
        } else if (v->edit_mode)
            v->edit_mode = b_false;
        else {
            v->multi_count = 0;
            select_node(v, NONE);
        }
        break;
    case VKey_Delete:
        if (v->sel == NONE)
            View_Toast(v, TR("select something to remove first"), v->now);
        else if (v->multi_count > 1)
            op_send_all(v, "remove", v->sel, Str8(0, 0), Str8(0, 0), b_false, 0, 0);
        else if (N(v, v->sel)->parent != NONE)
            op_send(v, "remove", v->sel, Str8(0, 0), Str8(0, 0), b_false, 0, 0);
        break;
    case VKey_F2:
        start_rename(v);
        break;
    case VKey_Tab:
        v->edit_mode = !v->edit_mode;
        break;
    case 'c':
        if (mods & VMod_Ctrl)
            text_copy(v);
        break;
    case 'z':
        if (mods & VMod_Ctrl)
            ask(v, (mods & VMod_Shift) ? VCmd_Redo : VCmd_Undo);
        break;
    case 'y':
        if (mods & VMod_Ctrl)
            ask(v, VCmd_Redo);
        break;
    case VKey_Backspace:
        history_go(v, (mods & VMod_Shift) ? 1 : -1);
        break;
    case VKey_Left:
        if (mods & VMod_Alt)
            history_go(v, -1);
        else
            v->ox += step;
        break;
    case VKey_Right:
        if (mods & VMod_Alt)
            history_go(v, 1);
        else
            v->ox -= step;
        break;
    case VKey_Up:
        v->oy += step;
        break;
    case VKey_Down:
        v->oy -= step;
        break;
    case VKey_Home:
        history_push(v);
        fly_to_box(v, v->box[v->ix->root], 0);
        break;
    case VKey_Enter:
        if (v->sel != NONE) {
            history_push(v);
            fly_to_box(v, focus_box(v, v->sel), reading_scale(v));
        }
        break;
    case VKey_F5:
        ask(v, VCmd_Rescan);
        break;
    case 'p':
    case 'f':
        if (mods & VMod_Ctrl) {
            v->searching = b_true;
            v->prompt = Prompt_Search;
            v->query_len = 0;
            run_search(v);
        }
        break;
    case 'o':
        if (mods & VMod_Ctrl)
            ask(v, VCmd_OpenProject);
        break;
    case 'w':
        if (mods & VMod_Ctrl)
            ask(v, VCmd_CloseProject);
        break;
    case 'q':
        if (mods & VMod_Ctrl)
            ask(v, VCmd_Quit);
        break;
    default:
        break;
    }
}

void View_Text(View *v, String8 s) {
    if (!v->ix)
        return;
    if (v->searching) {
        for (usize i = 0; i < s.size && v->query_len < sizeof(v->query); i++)
            if (s.str[i] >= 0x20)
                v->query[v->query_len++] = s.str[i];
        if (v->prompt == Prompt_Search)
            run_search(v);
        return;
    }
    if (v->pins_open || v->hist_open) {
        for (usize i = 0; i < s.size && v->list_len < sizeof(v->list_query); i++)
            if (s.str[i] >= 0x20)
                v->list_query[v->list_len++] = s.str[i];
        v->list_at = 0;
        return;
    }
    if (s.size != 1)
        return;
    if (v->pager.open && v->pager.focused && pager_char(v, s.str[0]))
        return; /* the pager has the keys */
    if (v->help) {
        v->help = b_false;
        return;
    }
    if (v->grain_menu && v->grain_count) {
        /* a source's grains: by number, or by first letter */
        u8 c = s.str[0];
        u32 which = c >= '1' && c <= '9' ? (u32)(c - '1') : ~0u;
        for (u32 i = 0; i < v->grain_count && which == ~0u; i++)
            if (v->grains[i].str[0] == c)
                which = i;
        pick_grain(v, which);
        return;
    }
    if (v->grain_menu) {
        u8 c = s.str[0];
        pick_grain(v, c == 'f' || c == '1'   ? 0
                      : c == 'i' || c == '2' ? 1
                      : c == 'd' || c == '3' ? 2
                      : c == 'b' || c == '4' ? 3
                                             : 4);
        return;
    }
    switch (s.str[0]) {
    case '/':
        v->searching = b_true;
        v->prompt = Prompt_Search;
        v->query_len = 0;
        run_search(v);
        break;
    case 'm':
        v->edit_mode = !v->edit_mode;
        break;
    case 'r':
        start_rename(v);
        break;
    case 'n':
        v->prompt_node = v->sel != NONE ? v->sel : v->ix->root;
        v->searching = b_true;
        v->prompt = Prompt_NewFile;
        v->query_len = 0;
        v->hit_count = 0;
        break;
    case 'u':
        ask(v, VCmd_Undo);
        break;
    case 'g':
        v->grain_menu = b_true;
        break;
    case 'G':
        ask(v, VCmd_Group);
        break;
    case 'l':
        ask(v, VCmd_Label);
        break;
    case '0':
        history_push(v);
        fly_to_box(v, v->box[v->ix->root], 0);
        break;
    case '+':
    case '=':
        View_Zoom(v, 1.3);
        break;
    case '-':
        View_Zoom(v, 1 / 1.3);
        break;
    case '?':
        v->help = b_true;
        break;
    case '\\':
        panels_toggle(v);
        break;
    case ',':
        v->settings_open = !v->settings_open;
        break;
    case 'h':
        list_open(v, b_false);
        break;
    case 's':
        pin_toggle(v, v->sel);
        break; /* s: near the hand; again on a pinned place takes the pin away */
    case 'p':
        list_open(v, b_true);
        break;
    case '[':
        history_go(v, -1);
        break;
    case ']':
        history_go(v, 1);
        break;
    case 'w':
        show_way(v);
        break;
    case 'j':
        step_use(v, 1);
        break;
    case 'k':
        step_use(v, -1);
        break;
    case 'a':
        v->reach = !v->reach;
        select_node(v, v->sel);
        View_Toast(v, v->reach ? TR("all links, indirect too") : TR("direct links only"), v->now);
        break;
    case 'e':
        edit_selection(v);
        break;
    case 'x':
        ask(v, VCmd_Export);
        break;
    case 't':
        View_SetDark(v, !v->dark);
        break;
    case 'q':
        ask(v, VCmd_Quit);
        break;
    case ' ':
        v->paused = !v->paused; /* the note at the top says so while it lasts */
        command(v, VCmd_Pause, Str8(0, 0), v->paused, Str8(0, 0));
        break;
    case 'f':
        v->follow = !v->follow;
        View_Toast(v, v->follow ? TR("following changes") : TR("stopped following"), v->now);
        break;
    case 'F':
        ask(v, VCmd_Fullscreen);
        break;
    case 'c':
        /* what changed while the map was open first; else what is not committed */
        if (v->recent_count) {
            go_to(v, v->recent[v->recent_at % v->recent_count], b_true);
            v->recent_at++;
        } else if (v->pending_count) {
            go_to(v, v->pending[v->pending_at % v->pending_count], b_true);
            v->pending_at++;
        } else
            View_Toast(v, TR("no changes"), v->now);
        break;
    default:
        break;
    }
}
