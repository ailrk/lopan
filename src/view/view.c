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

#define NONE        NODE_NONE
#define OPEN_PX     150.0     /* a container this big on screen shows its children */
#define TEXT_PX     9.0       /* text is drawn when a line is this high */
#define MAX_HOT     512
#define MAX_LINKS   900
#define MAX_HITS    12
#define MAX_REL     12
#define MAX_HISTORY 64
#define MAX_STRONG  36        /* lines of a selection drawn in full, each side */
#define MAX_FAINT   400       /* and faintly */
#define FLY_SECONDS 0.42
#define GLOW_SECONDS 14.0

typedef struct { f64 x, y, w, h; } Box64;
typedef struct { String8 text; u32 *line_at; u32 lines; Paint *paints; u32 paint_count; } FileText;
typedef struct { u32 node, count, type; } Rel;
typedef struct { f64 cx, cy, s; String8 sel; } Place;

enum { Prompt_Search, Prompt_Rename, Prompt_NewFile, Prompt_Setting, Prompt_Note };
enum { Hot_Node = 1, Hot_Layer, Hot_Hit, Hot_Panel, Hot_Mini, Hot_Search, Hot_Button, Hot_Grain, Hot_VLayer, Hot_Setting, Hot_Menu, Hot_Fold, Hot_MiniSize, Hot_Hist, Hot_Pin, Hot_PinDel, Hot_Feed };
typedef struct { f32 x, y, w, h; u32 kind, arg; } Hot;
typedef struct { f32 ax, ay, cx, cy, bx, by; u32 node; } Link;

typedef struct {
    Color bg, dir[3], dir_line, file, file_line, leaf_line, ink, dim, code, comment, greek, veil;
    Color out, in, sel, panel, panel_line, link, glow, hover;
    Color heat, mark, kinds[8];     /* what layers paint with */
    Color paint[6];             /* by Paint_* */
    Color k_fn, k_type, k_enum, k_macro, k_var, k_text, k_inst;
} Palette;

struct View {
    Arena   *arena;             /* what outlives an index */
    Arena   *ix_arena;          /* what is derived from the current one */
    Project *proj;
    Index   *ix;
    Palette  pal;
    b32      dark;
    f32      ui, W, H;
    Gfx     *g;
    f64      now;

    /* per node */
    Box64   *box, *from;
    u32     *file_of;
    u8      *cls;               /* 0 directory, 1 file, 2 inside a file */
    u8      *grp;               /* a group: a box on the map only */
    f64     *changed;           /* when its content last changed; 0 = not seen to */
    FileText **text;            /* file nodes, made on first use */
    u32     *acc, *touched;     /* scratch for adding up edges per region */
    u32      touched_count;
    b32      morphing;
    f64      morph_t0;

    /* mentions, by file */
    u32     *ref_start;         /* per node (file): first of its refs, in ref_order */
    u32     *ref_order;

    /* camera */
    f64      s, ox, oy;
    b32      flying;
    f64      fly_t0, fly_s0, fly_s1, fly_cx0, fly_cy0, fly_cx1, fly_cy1;
    b32      fitted;
    f64      zoom_to, zoom_x, zoom_y, last_draw;    /* the wheel sets a scale to glide to, about a point */

    /* selection */
    u32      sel, hover, hover_ref;
    u32      multi[64], multi_count;     /* several places picked with Shift, the selection among them */
    /* layers (docs/layers.md): what the index says there are, and which are shown */
    struct { u8 name[48]; u32 name_len; u8 drawing, style; b32 ran, on; char range[40], lo[20], hi[20]; u8 about[160], low[48], high[48]; u32 about_len, low_len, high_len; } layers[32];   /* style of a tint: 0 pale to strong, 1 strong to pale, 2 blue to red */
    u8       heat_style;
    /* pins: places marked to come back to, each with a note if it was given one */
    struct { u8 id[400], note[100]; u32 id_len, note_len; } pins[64];
    u32      pin_count;
    b32      pins_open;         /* the list of them (P) */
    /* what is typed into a list that is open (pins, history) narrows it; one row is the one Enter takes */
    u8       list_query[64]; u32 list_len, list_at;
    b32      hist_open;         /* the list of places looked at (h) */
    u32      mini_size;         /* the small map: 0 small, 1 big, 2 put away */
    b32      panel_folded;      /* the lines and layers are out of the way, under their title */
    u32      layer_count;
    f32     *heat;              /* per node, for the tint that is on: 0..1 by rank, below 0 for none */
    u8      *heat_own;          /* the node has the value itself (else: the most of what is inside it) */
    u8      *kind_of;           /* per node, for the kind layer that is on: 1 + which word; 0 none */
    u8      *kind_own;          /* it has the word itself (else: a word of something inside it) */
    u8       kind_words[8][40]; u32 kind_lens[8], kind_count;
    u8      *marked;            /* per node: 1 marked itself, 2 something inside it is */
    u32      way[24], way_count;         /* the chain of calls and uses from one picked place to another */
    u8       sel_id_buf[1024];
    String8  sel_id;
    Rel     *out, *in;   u32 out_count, in_count;
    Rel      out_top[MAX_REL], in_top[MAX_REL];
    u32      out_top_count, in_top_count, out_distinct, in_distinct;

    /* edge types */
    String8  types[32];
    b32      type_on[32];
    u8      *mod;               /* per node: 1 has uncommitted lines, 2 something inside has */
    u32      pending[256], pending_count, pending_at;   /* the smallest uncommitted places */
    u8      *hub;               /* per node: used from so many files that it says little */
    u32      hub_count;
    b32      show_hubs;
    b32      reach;             /* the lines of a selection are followed all the way, not one step */
    /* the settings panel (,): rows the application gave */
    struct { u8 key[24], value[200], hint[100]; u32 key_len, value_len, hint_len; b32 text; } settings[16];
    u32      setting_count, setting_at;
    b32      settings_open;
    /* the menu a right click opens: what can be done with what is under the pointer */
    struct { u8 label[72]; u32 label_len; u8 act; b32 rule; } menu[20];
    u32      menu_count, menu_node;
    f32      menu_x, menu_y;
    b32      menu_open;
    Link     menu_link;         /* the line it was opened on, if any */
    /* what was gone to from the search, newest first */
    u8       searched[12][400]; u32 searched_len[12], searched_count;
    u32      type_count;

    /* history */
    Place    hist[MAX_HISTORY];
    u8       hist_ids[MAX_HISTORY][512];
    u32      hist_count, hist_at;

    /* search */
    b32      searching;
    u8       query[160];
    u32      query_len;
    u32      hits[MAX_HITS], hit_count, hit_at;

    /* changed places, newest first */
    u32      recent[64], recent_count, recent_at;
    /* what changed, as it happened, newest last: read beside the map while following */
    struct { u8 id[300], name[64], where[64]; u32 id_len, name_len, where_len; f64 at; b32 fresh; } feed[240];
    u32      feed_count;
    u32      feed_up;           /* rows scrolled back from the newest; 0: the newest is in sight */
    f32      feed_x, feed_y, feed_w, feed_h;    /* where the log was drawn, for the wheel */
    b32      follow;            /* go to each change as it arrives */

    /* mouse */
    f32      mx, my, down_x, down_y;
    b32      down, dragged, mini_drag;
    u32      down_mods;

    /* editing: a place being dragged somewhere else */
    b32      edit_mode;
    u32      down_node, moving, drop;
    f64      grab_x, grab_y;    /* from the moved box's corner to the pointer, in map units */
    u32      prompt;            /* what the text box is for: Prompt_* */
    u32      prompt_node;

    Hot      hot[MAX_HOT];   u32 hot_count;
    Link     links[MAX_LINKS]; u32 link_count;

    u8       toast[256]; u32 toast_len; f64 toast_t0;
    b32      help;
    b32      grain_menu;        /* the picker g opens */
    u32      grain;             /* 0 definitions, 1 blocks, 2 lines */
    ViewCmd  cmds[8]; u32 cmd_count;
    u8       cmd_buf[8][1024 + 16384];
};

internal Hot *hot_at(View *v, f32 x, f32 y);
internal Link *link_at(View *v, f32 x, f32 y);
internal void layers_rebuild(View *v);
internal void menu_do(View *v, u32 k);
internal void toggle_layer(View *v, u32 k);
internal void draw_moving(View *v);
internal b32  in_multi(View *v, u32 node);
internal u32  node_at(View *v, f32 px, f32 py);
internal u32  ref_at(View *v, u32 node, f32 px, f32 py);

/* ---- colours ---- */

internal Palette palette(b32 dark) {
    Palette p;
    if (!dark) {
        p.bg = Rgb(0xe8e4da);
        p.dir[0] = Rgb(0xf2eee4); p.dir[1] = Rgb(0xece7da); p.dir[2] = Rgb(0xf6f3ea);
        p.dir_line = Rgb(0xbfb6a2); p.file = Rgb(0xfbf9f3); p.file_line = Rgb(0xb0a791);
        p.leaf_line = Rgba(0x000000, 0.20f); p.ink = Rgb(0x23211c); p.dim = Rgb(0x6f6a5f);
        p.code = Rgb(0x2b2a27); p.comment = Rgb(0x8d8778); p.greek = Rgba(0x323028, 0.30f);
        p.veil = Rgba(0xe8e4da, 0.66f); p.out = Rgb(0xc2410c); p.in = Rgb(0x1d6fd1); p.sel = Rgb(0x111111);
        p.panel = Rgb(0xfbfaf6); p.panel_line = Rgb(0xcfc8b8); p.link = Rgb(0x1a56a8);
        p.glow = Rgb(0xd97706); p.hover = Rgba(0x000000, 0.07f);
        p.heat = Rgb(0xc0186f); p.mark = Rgb(0x6d28d9);
        p.kinds[0] = Rgb(0x2563eb); p.kinds[1] = Rgb(0xd97706); p.kinds[2] = Rgb(0x16a34a); p.kinds[3] = Rgb(0xc026d3);
        p.kinds[4] = Rgb(0x0891b2); p.kinds[5] = Rgb(0xdc2626); p.kinds[6] = Rgb(0x65a30d); p.kinds[7] = Rgb(0x7c3aed);
        p.k_fn = Rgb(0xffffff); p.k_type = Rgb(0xe6eff9); p.k_enum = Rgb(0xece8f7); p.k_macro = Rgb(0xfbf1d6);
        p.k_var = Rgb(0xe5f3e4); p.k_text = Rgb(0xf0eee7); p.k_inst = Rgb(0xf5e9ee);
        p.paint[0] = p.code; p.paint[Paint_Comment] = p.comment; p.paint[Paint_String] = Rgb(0x3f7a33);
        p.paint[Paint_Number] = Rgb(0xa1560f); p.paint[Paint_Keyword] = Rgb(0x7a3e9d); p.paint[Paint_Type] = Rgb(0x1f6f7a);
    } else {
        p.bg = Rgb(0x121416);
        p.dir[0] = Rgb(0x191c20); p.dir[1] = Rgb(0x1d2126); p.dir[2] = Rgb(0x16191c);
        p.dir_line = Rgb(0x3c444e); p.file = Rgb(0x22262c); p.file_line = Rgb(0x4b5561);
        p.leaf_line = Rgba(0xffffff, 0.15f); p.ink = Rgb(0xe3e6ea); p.dim = Rgb(0x939aa3);
        p.code = Rgb(0xd4d8dd); p.comment = Rgb(0x7c8590); p.greek = Rgba(0xd2d7de, 0.28f);
        p.veil = Rgba(0x121416, 0.68f); p.out = Rgb(0xff9a57); p.in = Rgb(0x6cb2ff); p.sel = Rgb(0xffffff);
        p.panel = Rgb(0x1c1f23); p.panel_line = Rgb(0x353c45); p.link = Rgb(0x8cc4ff);
        p.glow = Rgb(0xffb020); p.hover = Rgba(0xffffff, 0.08f);
        p.heat = Rgb(0xff5cae); p.mark = Rgb(0xb794ff);
        p.kinds[0] = Rgb(0x60a5fa); p.kinds[1] = Rgb(0xfbbf24); p.kinds[2] = Rgb(0x4ade80); p.kinds[3] = Rgb(0xe879f9);
        p.kinds[4] = Rgb(0x22d3ee); p.kinds[5] = Rgb(0xf87171); p.kinds[6] = Rgb(0xa3e635); p.kinds[7] = Rgb(0xa78bfa);
        p.k_fn = Rgb(0x2b3037); p.k_type = Rgb(0x243242); p.k_enum = Rgb(0x2e2a40); p.k_macro = Rgb(0x3a3320);
        p.k_var = Rgb(0x22342a); p.k_text = Rgb(0x24272b); p.k_inst = Rgb(0x382a33);
        p.paint[0] = p.code; p.paint[Paint_Comment] = p.comment; p.paint[Paint_String] = Rgb(0xa5c98a);
        p.paint[Paint_Number] = Rgb(0xe0b070); p.paint[Paint_Keyword] = Rgb(0xc89bf0); p.paint[Paint_Type] = Rgb(0x7fc8d0);
    }
    return p;
}

internal b32 kind_is(String8 kind, char const *list) {
    /* list: names separated by spaces */
    String8 l = Str8C(list);
    while (l.size) {
        String8 one = Str8Eat(&l, ' ');
        if (Str8Match(one, kind)) return b_true;
    }
    return b_false;
}

internal Color leaf_color(View *v, String8 kind) {
    Palette *p = &v->pal;
    if (kind_is(kind, "fn method function"))                         return p->k_fn;
    if (kind_is(kind, "struct union class data type interface"))     return p->k_type;
    if (kind_is(kind, "enum namespace"))                             return p->k_enum;
    if (kind_is(kind, "macro"))                                      return p->k_macro;
    if (kind_is(kind, "var const"))                                  return p->k_var;
    if (kind_is(kind, "instance"))                                   return p->k_inst;
    if (kind_is(kind, "text"))                                       return p->k_text;
    if (kind_is(kind, "file"))                                       return p->file;
    return p->k_fn;
}

/* ---- small things ---- */

internal f64 clamp01(f64 x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
internal f64 ease(f64 t) { t = clamp01(t); return t < 0.5 ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t); }
internal f32 U(View *v, f32 px) { return px * v->ui; }

internal Node *N(View *v, u32 i) { return &v->ix->nodes[i]; }

internal Box64 cur_box(View *v, u32 i) {
    if (!v->morphing) return v->box[i];
    f64 t = ease((v->now - v->morph_t0) / 0.35);
    Box64 a = v->from[i], b = v->box[i], r;
    r.x = a.x + (b.x - a.x) * t; r.y = a.y + (b.y - a.y) * t;
    r.w = a.w + (b.w - a.w) * t; r.h = a.h + (b.h - a.h) * t;
    return r;
}

internal b32 is_open(View *v, u32 i) {
    Node *n = N(v, i);
    if (n->first_child == NONE) return b_false;
    Box64 b = cur_box(v, i);
    return sqrt(b.w * b.h) * v->s >= OPEN_PX * v->ui;
}

internal b32 inside(View *v, u32 a, u32 anc) {
    for (; a != NONE; a = N(v, a)->parent) if (a == anc) return b_true;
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
        int len = n->child_count > 1 ? snprintf((char*)b, 300, "%.*s +%u", (int)Min(n->name.size, 250), (char*)n->name.str, n->child_count - 1)
                                     : snprintf((char*)b, 300, "%.*s", (int)Min(n->name.size, 250), (char*)n->name.str);
        return Str8(b, len);
    }
    if (n->name.size) return n->name;
    /* text between definitions has no name: say where it is */
    u32 f = v->file_of[i];
    if (f == NONE || f == i) return n->id;
    static u8 buf[4][300];
    static u32 turn;
    u8 *b = buf[turn++ & 3];
    int len = snprintf((char*)b, 300, "%.*s:%u", (int)Min(N(v, f)->name.size, 250), (char*)N(v, f)->name.str, n->line0);
    return Str8(b, len);
}

internal ViewCmd *command(View *v, ViewCmdKind kind, String8 path, u32 line, String8 text) {
    static ViewCmd dropped;
    if (v->cmd_count == ArrayCount(v->cmds)) return &dropped;
    u8 *buf = v->cmd_buf[v->cmd_count];
    ViewCmd *c = &v->cmds[v->cmd_count++];
    usize a = Min(path.size, 1000), b = Min(text.size, 16384);
    if (a) MemCopy(buf, path.str, a);
    if (b) MemCopy(buf + 1024, text.str, b);
    MemZero(c, sizeof(*c));
    c->kind = kind; c->line = line;
    c->path = Str8(buf, a);
    c->text = Str8(buf + 1024, b);
    return c;
}

ViewCmd View_NextCommand(View *v) {
    ViewCmd none = {0};
    if (!v->cmd_count) return none;
    /* the strings are copied out of the slot that is about to be reused */
    static u8 out[1024 + 16384];
    ViewCmd c = v->cmds[0];
    MemCopy(out, v->cmd_buf[0], sizeof(out));
    c.path.str = out; c.text.str = out + 1024;
    v->cmd_count--;
    for (u32 i = 0; i < v->cmd_count; i++) {
        v->cmds[i] = v->cmds[i+1];
        MemCopy(v->cmd_buf[i], v->cmd_buf[i+1], sizeof(v->cmd_buf[0]));
        v->cmds[i].path.str = v->cmd_buf[i]; v->cmds[i].text.str = v->cmd_buf[i] + 1024;
    }
    return c;
}

void View_Toast(View *v, String8 text, f64 now) {
    v->toast_len = (u32)Min(text.size, sizeof(v->toast));
    MemCopy(v->toast, text.str, v->toast_len);
    v->toast_t0 = now;
}

/* ---- file text ---- */

internal FileText *file_text(View *v, u32 file) {
    if (file == NONE) return 0;
    if (v->text[file]) return v->text[file];
    FileText *ft = PushStruct(v->ix_arena, FileText);
    ft->text = v->proj ? Proj_Text(v->proj, N(v, file)->id) : Str8(0, 0);
    ft->paints = v->proj ? Proj_Paint(v->proj, N(v, file)->id, &ft->paint_count) : 0;
    u32 count = 1;
    for (usize i = 0; i < ft->text.size; i++) if (ft->text.str[i] == '\n') count++;
    ft->line_at = PushArrayNoZero(v->ix_arena, u32, count + 1);
    u32 l = 0;
    ft->line_at[l++] = 0;
    for (usize i = 0; i < ft->text.size; i++) if (ft->text.str[i] == '\n') ft->line_at[l++] = (u32)i + 1;
    ft->line_at[l] = (u32)ft->text.size;
    ft->lines = l;
    v->text[file] = ft;
    return ft;
}

internal String8 file_line(FileText *ft, u32 li) {       /* 0-based; without its line end */
    if (li >= ft->lines) return Str8(0, 0);
    String8 s = Str8Substr(ft->text, ft->line_at[li], ft->line_at[li+1]);
    while (s.size && (s.str[s.size-1] == '\n' || s.str[s.size-1] == '\r')) s.size--;
    return s;
}

/* ---- camera ---- */

internal void fit_box(View *v, Box64 b, f64 max_scale, f64 *s, f64 *cx, f64 *cy) {
    f64 W = v->W > 1 ? v->W : 1280, H = v->H > 1 ? v->H : 800;
    f64 sc = Min(W * 0.84 / b.w, H * 0.84 / b.h);
    /* a place being looked at goes to the right of the panel that describes it */
    f64 inset = max_scale > 0 && W > 900 * v->ui ? 364 * v->ui : 0;
    sc = Min((W - inset) * 0.84 / b.w, H * 0.84 / b.h);
    if (max_scale > 0 && sc > max_scale) sc = max_scale;
    *s = sc; *cx = b.x + b.w / 2 - inset / (2 * sc); *cy = b.y + b.h / 2;
}

internal void camera_set(View *v, f64 s, f64 cx, f64 cy) {
    v->s = s;
    v->ox = v->W / 2 - cx * s;
    v->oy = v->H / 2 - cy * s;
}

internal f64 reading_scale(View *v) { return 7.5 * v->ui; }

internal void fly_to_box(View *v, Box64 b, f64 max_scale) {
    v->zoom_to = 0;
    f64 s, cx, cy;
    fit_box(v, b, max_scale, &s, &cx, &cy);
    v->fly_s0 = v->s; v->fly_cx0 = (v->W / 2 - v->ox) / v->s; v->fly_cy0 = (v->H / 2 - v->oy) / v->s;
    v->fly_s1 = s; v->fly_cx1 = cx; v->fly_cy1 = cy;
    v->fly_t0 = v->now;
    v->flying = b_true;
}

internal void history_push(View *v) {
    if (!v->ix || v->s <= 0) return;
    if (v->hist_at < v->hist_count) v->hist_count = v->hist_at;         /* drop the forward part */
    if (v->hist_count == MAX_HISTORY) {
        for (u32 i = 1; i < MAX_HISTORY; i++) {
            v->hist[i-1] = v->hist[i];
            MemCopy(v->hist_ids[i-1], v->hist_ids[i], sizeof(v->hist_ids[0]));
            v->hist[i-1].sel.str = v->hist_ids[i-1];
        }
        v->hist_count--;
    }
    Place *p = &v->hist[v->hist_count];
    p->s = v->s; p->cx = (v->W / 2 - v->ox) / v->s; p->cy = (v->H / 2 - v->oy) / v->s;
    usize n = Min(v->sel_id.size, sizeof(v->hist_ids[0]));
    MemCopy(v->hist_ids[v->hist_count], v->sel_id.str, n);
    p->sel = Str8(v->hist_ids[v->hist_count], n);
    v->hist_count++;
    v->hist_at = v->hist_count;
}

/* ---- selection ---- */

internal int cmp_rel(void const *a, void const *b) {
    Rel const *x = a, *y = b;
    if (x->count != y->count) return x->count > y->count ? -1 : 1;
    return (x->node > y->node) - (x->node < y->node);
}

internal u32 top_rels(View *v, Rel *list, u32 count, Rel *top, u32 *distinct) {
    v->touched_count = 0;
    for (u32 i = 0; i < count; i++) {
        if (!v->type_on[list[i].type]) continue;
        if (!v->acc[list[i].node]) v->touched[v->touched_count++] = list[i].node;
        v->acc[list[i].node] += list[i].count;
    }
    ArenaTemp scratch = ScratchGet(0, 0);
    Rel *all = PushArrayNoZero(scratch.arena, Rel, v->touched_count + 1);
    for (u32 i = 0; i < v->touched_count; i++) {
        all[i].node = v->touched[i]; all[i].count = v->acc[v->touched[i]]; all[i].type = 0;
        v->acc[v->touched[i]] = 0;
    }
    if (v->touched_count > 1) qsort(all, v->touched_count, sizeof(Rel), cmp_rel);
    u32 n = Min(v->touched_count, MAX_REL);
    for (u32 i = 0; i < n; i++) top[i] = all[i];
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
        if (!v->layers[k].on || v->layers[k].drawing != 4) continue;        /* Draw_Lines */
        for (u32 t = 0; t < v->type_count; t++) if (Str8Match(v->types[t], Str8(v->layers[k].name, v->layers[k].name_len))) return t;
    }
    return NONE;
}

internal u32 reach_fill(View *v, u32 node, b32 back, Rel *list) {
    Index *ix = v->ix;
    u32 n = ix->node_count, count = 0;
    ArenaTemp scratch = ScratchGet(0, 0);
    Arena *arena = scratch.arena;
    u32 *first = PushArray(arena, u32, n + 2);
    u8  *type_of = PushArray(arena, u8, ix->edge_count + 1);       /* 1 + type, 0: not walked */
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (Str8Match(e->type, Str8Lit("cochange")) || e->src == NONE || e->dst == NONE) continue;
        /* a header that declares a function does not depend on it: else all who include the header would */
        if (Str8Match(e->type, Str8Lit("declare"))) continue;
        u32 type = 0;
        while (type < v->type_count && !Str8Match(v->types[type], e->type)) type++;
        if (type == v->type_count || !v->type_on[type]) continue;
        if (v->hub[e->dst] && !v->show_hubs) continue;
        type_of[i] = (u8)(type + 1);
        for (u32 at = back ? e->dst : e->src; at != NONE; at = N(v, at)->parent) first[at + 1]++;
    }
    for (u32 i = 0; i < n; i++) first[i + 1] += first[i];
    u32 *fill = PushArrayNoZero(arena, u32, n + 1);
    MemCopy(fill, first, sizeof(u32) * n);
    u32 *to = PushArrayNoZero(arena, u32, first[n] + 1);
    u8  *tt = PushArrayNoZero(arena, u8, first[n] + 1);
    for (u32 i = 0; i < ix->edge_count; i++) {
        if (!type_of[i]) continue;
        Edge *e = &ix->edges[i];
        for (u32 at = back ? e->dst : e->src; at != NONE; at = N(v, at)->parent) { tt[fill[at]] = type_of[i]; to[fill[at]++] = back ? e->src : e->dst; }
    }
    u32 *depth = PushArray(arena, u32, n + 1);
    u32 *queue = PushArrayNoZero(arena, u32, n + 1);
    u32 head = 0, tail = 0;
    queue[tail++] = node; depth[node] = 1;
    while (head < tail) {
        u32 x = queue[head++];
        for (u32 k = first[x]; k < first[x + 1]; k++) {
            u32 d = to[k];
            if (depth[d] || inside(v, d, node) || inside(v, node, d) || inside(v, d, x) || inside(v, x, d)) continue;
            depth[d] = depth[x] + 1;
            queue[tail++] = d;
            Rel *r = &list[count++];
            r->node = d; r->type = (u32)(tt[k] - 1);
            r->count = depth[d] == 2 ? 1000 : 1000 / depth[d] + 1;
        }
    }
    ScratchRelease(scratch);
    return count;
}

internal void select_node(View *v, u32 node) {
    v->sel = node;
    v->way_count = 0;
    v->out_count = v->in_count = 0;
    v->out_top_count = v->in_top_count = 0;
    v->sel_id = Str8(v->sel_id_buf, 0);
    if (node == NONE || !v->ix) return;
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
        while (type < v->type_count && !Str8Match(v->types[type], e->type)) type++;
        if (type == v->type_count) continue;
        if (only != NONE && type != only) continue;
        b32 undirected = Str8Match(e->type, Str8Lit("cochange")) || type == only;
        /* what everything uses says nothing about this place in particular */
        if (a && !b && v->hub[e->dst] && !v->show_hubs) continue;
        if (a && !b) { Rel *r = &v->out[v->out_count++]; r->node = e->dst; r->count = e->count; r->type = type; }
        else if (b && !a) {
            Rel *r = undirected ? &v->out[v->out_count++] : &v->in[v->in_count++];
            r->node = e->src; r->count = e->count; r->type = type;
        }
    }
    if (v->reach && only == NONE) {
        v->out_count = reach_fill(v, node, b_false, v->out);
        v->in_count  = reach_fill(v, node, b_true,  v->in);
    }
    v->out_top_count = top_rels(v, v->out, v->out_count, v->out_top, &v->out_distinct);
    v->in_top_count  = top_rels(v, v->in,  v->in_count,  v->in_top,  &v->in_distinct);
}

/* what to fit when going to a node: a piece of code by its text, since its
 * box may be wider (as wide as its neighbours in a stack) */
internal Box64 focus_box(View *v, u32 node) {
    Box64 b = v->box[node];
    Node *n = N(v, node);
    if (n->first_child == NONE && n->ncol) {
        f64 w = n->ncol * n->colw + (n->ncol - 1) * 4.0 + 4.0;
        if (w < b.w) b.w = w;
    }
    return b;
}

internal void go_to(View *v, u32 node, b32 animate) {
    if (node == NONE) return;
    history_push(v);
    select_node(v, node);
    Box64 b = focus_box(v, node);
    if (animate) fly_to_box(v, b, reading_scale(v));
    else {
        f64 s, cx, cy;
        fit_box(v, b, reading_scale(v), &s, &cx, &cy);
        camera_set(v, s, cx, cy);
        v->flying = b_false;
    }
}

/* to a place of the history, by where it is in the list */
internal void history_jump(View *v, u32 at) {
    if (at >= v->hist_count) return;
    if (v->hist_at == v->hist_count) { history_push(v); if (at >= v->hist_count) return; }   /* where we are, to come back to */
    v->hist_at = at;
    Place *p = &v->hist[at];
    select_node(v, p->sel.size ? Idx_Find(v->ix, p->sel) : NONE);
    v->fly_s0 = v->s; v->fly_cx0 = (v->W / 2 - v->ox) / v->s; v->fly_cy0 = (v->H / 2 - v->oy) / v->s;
    v->fly_s1 = p->s; v->fly_cx1 = p->cx; v->fly_cy1 = p->cy;
    v->fly_t0 = v->now; v->flying = b_true;
}

internal void history_go(View *v, int dir) {
    if (dir < 0) {
        if (!v->hist_at) return;
        if (v->hist_at == v->hist_count) {      /* remember where we are, to come forward to */
            history_push(v);
            v->hist_at = v->hist_count - 1;
        }
        v->hist_at--;
    } else {
        if (v->hist_at + 1 >= v->hist_count) return;
        v->hist_at++;
    }
    Place *p = &v->hist[v->hist_at];
    select_node(v, p->sel.size ? Idx_Find(v->ix, p->sel) : NONE);
    v->fly_s0 = v->s; v->fly_cx0 = (v->W / 2 - v->ox) / v->s; v->fly_cy0 = (v->H / 2 - v->oy) / v->s;
    v->fly_s1 = p->s; v->fly_cx1 = p->cx; v->fly_cy1 = p->cy;
    v->fly_t0 = v->now; v->flying = b_true;
}

/* ---- a new index ---- */

internal int cmp_ref_order(void const *a, void const *b, void *ctx);

typedef struct { View *v; } RefSort;
internal View *g_sort_view;
internal int cmp_u64v(void const *a, void const *b) {
    u64 x = *(u64 const*)a, y = *(u64 const*)b;
    return (x > y) - (x < y);
}

internal int cmp_ref_idx(void const *a, void const *b) {
    View *v = g_sort_view;
    Ref *x = &v->ix->refs[*(u32 const*)a], *y = &v->ix->refs[*(u32 const*)b];
    u32 fx = v->file_of[x->src], fy = v->file_of[y->src];
    if (fx != fy) return fx < fy ? -1 : 1;
    if (x->line != y->line) return x->line < y->line ? -1 : 1;
    return (x->col > y->col) - (x->col < y->col);
}

View *View_Make(void) {
    Arena *arena = ArenaAlloc(GB(1));
    View *v = PushStruct(arena, View);
    v->arena = arena;
    v->ix_arena = ArenaAlloc(GB(16));
    v->ui = 1;
    v->sel = v->hover = v->hover_ref = NONE;
    v->moving = v->drop = v->down_node = NONE;
    v->pal = palette(b_false);
    v->sel_id = Str8(v->sel_id_buf, 0);
    return v;
}

void View_SetScale(View *v, f32 ui) { v->ui = ui > 0.25f ? ui : 1; }
void View_Settings(View *v, ViewSetting *rows, u32 count) {
    v->setting_count = Min(count, (u32)ArrayCount(v->settings));
    for (u32 i = 0; i < v->setting_count; i++) {
        v->settings[i].key_len   = (u32)Min(rows[i].key.size,   sizeof(v->settings[i].key));
        v->settings[i].value_len = (u32)Min(rows[i].value.size, sizeof(v->settings[i].value));
        v->settings[i].hint_len  = (u32)Min(rows[i].hint.size,  sizeof(v->settings[i].hint));
        MemCopy(v->settings[i].key,   rows[i].key.str,   v->settings[i].key_len);
        MemCopy(v->settings[i].value, rows[i].value.str, v->settings[i].value_len);
        MemCopy(v->settings[i].hint,  rows[i].hint.str,  v->settings[i].hint_len);
        v->settings[i].text = rows[i].text;
    }
}

void View_SetFollow(View *v, b32 follow) { v->follow = follow; }
void View_SetFolded(View *v, b32 folded) { v->panel_folded = folded; }
void View_SetMiniSize(View *v, u32 size) { v->mini_size = Min(size, 2u); }

void View_SetGrain(View *v, String8 grain) {
    v->grain = Str8Match(grain, Str8Lit("block")) ? 1 : Str8Match(grain, Str8Lit("line")) ? 2 : 0;
}

void View_SetDark(View *v, b32 dark) { v->dark = dark; v->pal = palette(dark); }
Color View_Background(View *v) { return v->pal.bg; }
Index *View_Index(View *v) { return v->ix; }
String8 View_Selection(View *v) { return v->sel_id; }

void View_SetIndex(View *v, Project *p, Index *ix, f64 now) {
    Index *old = v->ix;
    b32 same_project = old && v->proj == p;
    Arena *next = ArenaAlloc(GB(16));
    u32 n = ix->node_count;
    Box64 *box = PushArrayNoZero(next, Box64, n + 1), *from = PushArrayNoZero(next, Box64, n + 1);
    f64 *changed = PushArray(next, f64, n + 1);
    u32 recent[64], recent_count = 0;
    u8  recent_new[64];
    b32 any_moved = b_false;
    for (u32 i = 0; i < n; i++) {
        Node *nd = &ix->nodes[i];
        box[i].x = nd->x; box[i].y = nd->y; box[i].w = nd->w; box[i].h = nd->h;
        from[i] = box[i];
        if (!same_project) continue;
        u32 was = Idx_Find(old, nd->id);
        if (was == NONE) { changed[i] = now; continue; }
        from[i] = v->box[was];
        changed[i] = v->changed[was];
        if (!Str8Match(old->nodes[was].hash, nd->hash)) changed[i] = now;
        if (fabs(from[i].x - box[i].x) + fabs(from[i].y - box[i].y) + fabs(from[i].w - box[i].w) + fabs(from[i].h - box[i].h) > 0.01) any_moved = b_true;
    }
    /* a node that is new starts from where its parent was */
    if (same_project) for (u32 i = 0; i < n; i++) {
        Node *nd = &ix->nodes[i];
        if (Idx_Find(old, nd->id) != NONE) continue;
        u32 up = nd->parent;
        while (up != NONE && Idx_Find(old, ix->nodes[up].id) == NONE) up = ix->nodes[up].parent;
        if (up != NONE) {
            Box64 pb = from[up];
            from[i].x = pb.x + pb.w / 2; from[i].y = pb.y + pb.h / 2; from[i].w = 0; from[i].h = 0;
            any_moved = b_true;
        }
    }
    /* the smallest changed places, to visit with `c` */
    if (same_project) for (u32 i = 0; i < n && recent_count < ArrayCount(recent); i++) {
        if (changed[i] != now) continue;
        b32 finer = b_false;
        for (u32 c = ix->nodes[i].first_child; c != NONE && !finer; c = ix->nodes[c].next_sibling) finer = changed[c] == now;
        if (!finer) { recent_new[recent_count] = Idx_Find(old, ix->nodes[i].id) == NONE; recent[recent_count++] = i; }
    }

    u8 keep_sel[1024];
    usize keep_n = v->sel_id.size;
    MemCopy(keep_sel, v->sel_id.str, keep_n);

    if (old && old != ix) Idx_Release(old);      /* the same index again: it got more records (a layer ran) */
    ArenaRelease(v->ix_arena);
    v->ix_arena = next;
    v->ix = ix; v->proj = p;
    v->box = box; v->from = from; v->changed = changed;
    v->file_of = PushArrayNoZero(next, u32, n + 1);
    v->cls     = PushArray(next, u8, n + 1);
    v->grp     = PushArray(next, u8, n + 1);
    v->text    = PushArray(next, FileText*, n + 1);
    v->acc     = PushArray(next, u32, n + 1);
    v->touched = PushArrayNoZero(next, u32, n + 1);
    v->out     = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    v->in      = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    u32 *order = Idx_PreOrder(ix, next);
    for (u32 k = 0; k < n; k++) {
        u32 i = order[k];
        Node *nd = &ix->nodes[i];
        b32 is_dir = Str8Match(nd->kind, Str8Lit("dir")), is_file = Str8Match(nd->kind, Str8Lit("file"));
        v->cls[i] = is_dir ? 0 : is_file ? 1 : 2;
        /* a group among files and directories is drawn and treated as a directory */
        if (Str8Match(nd->kind, Str8Lit("group"))) {
            v->grp[i] = 1;
            if (nd->parent == NONE || v->cls[nd->parent] == 0) { v->cls[i] = 0; is_dir = b_true; }
        }
        v->file_of[i] = is_file ? i : (nd->parent != NONE && !is_dir ? v->file_of[nd->parent] : NONE);
    }

    /* edge types, keeping what was switched off */
    {
        String8 was[32]; b32 was_on[32]; u32 was_count = v->type_count;
        for (u32 i = 0; i < was_count; i++) { was[i] = v->types[i]; was_on[i] = v->type_on[i]; }
        v->type_count = 0;
        for (u32 i = 0; i < ix->edge_count && v->type_count < ArrayCount(v->types); i++) {
            String8 t = ix->edges[i].type;
            u32 k = 0;
            while (k < v->type_count && !Str8Match(v->types[k], t)) k++;
            if (k < v->type_count) continue;
            b32 on = !Str8Match(t, Str8Lit("cochange"));
            for (u32 q = 0; q < was_count; q++) if (Str8Match(was[q], t)) on = was_on[q];
            v->types[v->type_count] = Str8Copy(v->arena, t);
            v->type_on[v->type_count++] = on;
        }
    }

    /* what is not committed (attribute `changed`), and what holds such */
    v->mod = PushArray(next, u8, n + 1);
    v->pending_count = 0; v->pending_at = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, Str8Lit("changed")) || a->node == NONE) continue;
        v->mod[a->node] |= 1;
        if (v->pending_count < ArrayCount(v->pending)) v->pending[v->pending_count++] = a->node;
        for (u32 up = ix->nodes[a->node].parent; up != NONE && !(v->mod[up] & 2); up = ix->nodes[up].parent) v->mod[up] |= 2;
    }

    /* everyday things: what a quarter of the files with code mention */
    {
        v->hub = PushArray(next, u8, n + 1);
        v->hub_count = 0;
        u64 *pairs = PushArrayNoZero(next, u64, ix->edge_count + 1);
        u8  *is_src = PushArray(next, u8, n + 1);
        u32 pair_count = 0, src_files = 0;
        for (u32 i = 0; i < ix->edge_count; i++) {
            Edge *e = &ix->edges[i];
            u32 sf = v->file_of[e->src], df = v->file_of[e->dst];
            if (sf == NONE || df == NONE || sf == df || Str8Match(e->type, Str8Lit("cochange")) || v->cls[e->dst] != 2) continue;
            pairs[pair_count++] = (u64)e->dst << 32 | sf;
            if (!is_src[sf]) { is_src[sf] = 1; src_files++; }
        }
        if (pair_count > 1) qsort(pairs, pair_count, sizeof(u64), cmp_u64v);
        u32 need = Max(6, src_files / 4);
        for (u32 i = 0; i < pair_count;) {
            u32 dst = (u32)(pairs[i] >> 32), files = 0;
            u64 last = ~(u64)0;
            u32 j = i;
            for (; j < pair_count && (u32)(pairs[j] >> 32) == dst; j++) if (pairs[j] != last) { files++; last = pairs[j]; }
            if (files >= need) { v->hub[dst] = 1; v->hub_count++; }
            i = j;
        }
    }

    /* mentions by file and position */
    v->ref_order = PushArrayNoZero(next, u32, ix->ref_count + 1);
    v->ref_start = PushArrayNoZero(next, u32, n + 2);
    for (u32 i = 0; i < ix->ref_count; i++) v->ref_order[i] = i;
    g_sort_view = v;
    if (ix->ref_count > 1) qsort(v->ref_order, ix->ref_count, sizeof(u32), cmp_ref_idx);
    for (u32 i = 0; i <= n; i++) v->ref_start[i] = NONE;
    for (u32 i = ix->ref_count; i-- > 0;) {
        u32 f = v->file_of[ix->refs[v->ref_order[i]].src];
        if (f != NONE) v->ref_start[f] = i;
    }

    v->hover = v->hover_ref = NONE;
    v->moving = v->drop = v->down_node = NONE;
    v->down = b_false;
    v->multi_count = 0;
    v->hit_count = 0;
    if (!same_project) { v->layer_count = 0; v->feed_count = 0; v->feed_up = 0; }
    layers_rebuild(v);
    select_node(v, keep_n && same_project ? Idx_Find(ix, Str8(keep_sel, keep_n)) : NONE);
    if (same_project) {
        v->morphing = any_moved;
        v->morph_t0 = now;
        /* each goes on the log of what happened */
        for (u32 q = 0; q < recent_count; q++) {
            Node *nd = N(v, recent[q]);
            if (!nd->id.size || nd->id.size > sizeof(v->feed[0].id)) continue;
            if (v->feed_count == ArrayCount(v->feed)) { for (u32 k = 1; k < v->feed_count; k++) v->feed[k-1] = v->feed[k]; v->feed_count--; }
            if (v->feed_up) v->feed_up++;       /* reading further back: stay on the same lines */
            u32 k = v->feed_count++;
            /* a piece of text between definitions has no name of its own: it is told by its file and line */
            String8 name = display_name(v, recent[q]);
            u32 f = v->file_of[recent[q]];
            String8 where = !nd->name.size ? Str8(0, 0) : f != NONE && f != recent[q] ? N(v, f)->name : nd->parent != NONE ? N(v, nd->parent)->id : Str8(0, 0);
            MemCopy(v->feed[k].id, nd->id.str, nd->id.size); v->feed[k].id_len = (u32)nd->id.size;
            v->feed[k].name_len = (u32)Min(name.size, sizeof(v->feed[k].name));   MemCopy(v->feed[k].name, name.str, v->feed[k].name_len);
            v->feed[k].where_len = (u32)Min(where.size, sizeof(v->feed[k].where)); MemCopy(v->feed[k].where, where.str, v->feed[k].where_len);
            v->feed[k].at = now; v->feed[k].fresh = recent_new[q];
        }
        if (recent_count) {
            MemCopy(v->recent, recent, sizeof(u32) * recent_count);
            v->recent_count = recent_count; v->recent_at = 0;
            if (v->follow && !v->down) {
                /* the biggest of what changed: one place to look at */
                u32 best = recent[0];
                for (u32 i = 1; i < recent_count; i++)
                    if (ix->nodes[recent[i]].line1 - ix->nodes[recent[i]].line0 > ix->nodes[best].line1 - ix->nodes[best].line0) best = recent[i];
                go_to(v, best, v->W > 0);
                v->recent_at = 1;
            }
        } else {
            v->recent_count = 0;        /* node numbers are those of the old index */
        }
    } else {
        v->morphing = b_false;
        v->recent_count = 0;
        v->hist_count = v->hist_at = 0;
        v->fitted = b_false;
    }
    v->now = now;
}

void View_Relaid(View *v, f64 now) {
    Index *ix = v->ix;
    if (!ix) return;
    for (u32 i = 0; i < ix->node_count; i++) {
        v->from[i] = cur_box(v, i);
        Node *n = &ix->nodes[i];
        v->box[i].x = n->x; v->box[i].y = n->y; v->box[i].w = n->w; v->box[i].h = n->h;
    }
    v->morphing = b_true;
    v->morph_t0 = now;
    v->now = now;
}

b32 View_Select(View *v, String8 id) {
    if (!v->ix) return b_false;
    u32 at = Idx_Find(v->ix, id);
    if (at == NONE) return b_false;
    select_node(v, at);
    return b_true;
}

void View_Fit(View *v) {
    if (!v->ix || v->ix->root == NONE) return;
    f64 s, cx, cy;
    fit_box(v, v->box[v->ix->root], 0, &s, &cx, &cy);
    camera_set(v, s, cx, cy);
    v->flying = b_false;
    v->fitted = b_true;
}

b32 View_Goto(View *v, String8 id) {
    if (!v->ix) return b_false;
    u32 at = Idx_Find(v->ix, id);
    if (at == NONE) return b_false;
    go_to(v, at, b_false);
    v->fitted = b_true;
    return b_true;
}

b32 View_Pick(View *v, String8 id) {
    if (!v->ix) return b_false;
    u32 at = Idx_Find(v->ix, id);
    if (at == NONE || v->multi_count >= ArrayCount(v->multi)) return b_false;
    if (!v->multi_count && v->sel != NONE && v->sel != at) v->multi[v->multi_count++] = v->sel;
    if (!in_multi(v, at)) v->multi[v->multi_count++] = at;
    select_node(v, at);
    return b_true;
}

/* what the pointer would do here: 0 nothing in particular, 1 a click does something, 2 it is carrying a box */
u32 View_Cursor(View *v) {
    if (!v->ix) return 0;
    if (v->moving != NONE) return 2;
    if (v->down && v->dragged) return 0;
    Hot *h = hot_at(v, v->mx, v->my);
    if (h) return h->kind == Hot_Panel ? 0 : 1;
    if (v->sel != NONE && v->way_count < 2 && link_at(v, v->mx, v->my)) return 1;
    u32 at = node_at(v, v->mx, v->my);
    if (at != NONE && ref_at(v, at, v->mx, v->my) != NONE) return 1;
    return 0;
}

u32 View_Related(View *v, b32 used_by) { return used_by ? v->in_distinct : v->out_distinct; }
u32 View_WayCount(View *v) { return v->way_count > 1 ? v->way_count : 0; }
String8 View_WayAt(View *v, u32 i) { return i < v->way_count ? N(v, v->way[i])->id : Str8(0, 0); }

void View_Zoom(View *v, f64 factor) {
    f64 cx = (v->W / 2 - v->ox) / v->s, cy = (v->H / 2 - v->oy) / v->s;
    camera_set(v, v->s * factor, cx, cy);
}

b32 View_Animating(View *v) {
    if (v->flying || v->morphing || v->zoom_to > 0) return b_true;
    /* a toast stands still until it fades: only the fading is drawn frame by frame */
    if (v->toast_len && v->now - v->toast_t0 >= 3.4 && v->now - v->toast_t0 < 4.0) return b_true;
    for (u32 i = 0; i < v->recent_count; i++) if (v->now - v->changed[v->recent[i]] < GLOW_SECONDS) return b_true;
    return b_false;
}

/* When the picture changes by itself, with nothing happening: a toast
 * that starts to fade, a caret that blinks, ages on the log of changes.
 * Seconds from now; below zero, never. The window sleeps until then. */
f64 View_NextChange(View *v, f64 now) {
    f64 next = -1;
#define SOONER(t) do { f64 t_ = (t); if (t_ >= 0 && (next < 0 || t_ < next)) next = t_; } while (0)
    if (v->toast_len) SOONER(Max(0.0, 3.4 - (now - v->toast_t0)));
    if (v->searching || v->pins_open || v->hist_open) {
        /* the caret is on for 0.55 of every second */
        f64 f = fmod(now, 1.0);
        SOONER(f < 0.55 ? 0.55 - f : 1.0 - f);
    }
    if (v->follow && v->feed_count) SOONER(1.0 - fmod(now, 1.0));       /* "12s" becomes "13s" */
#undef SOONER
    return next;
}

/* ---- search ---- */

/* how well `q` (lowercase) is found in `s`: every character in order;
 * better when together, at the start, or at the start of a word */
internal i32 fuzzy(String8 q, String8 s) {
    if (!q.size) return 0;
    i32 score = 0;
    usize qi = 0, last = STR8_NOT_FOUND;
    for (usize i = 0; i < s.size && qi < q.size; i++) {
        u8 c = s.str[i];
        u8 lc = c >= 'A' && c <= 'Z' ? c + 32 : c;
        if (lc != q.str[qi]) continue;
        i32 pts = 1;
        if (last != STR8_NOT_FOUND && i == last + 1) pts += 6;
        if (i == 0) pts += 8;
        else {
            u8 p = s.str[i-1];
            if (p == '_' || p == '/' || p == '.' || p == '#' || p == '-' || (p >= 'a' && p <= 'z' && c >= 'A' && c <= 'Z')) pts += 5;
        }
        score += pts;
        last = i;
        qi++;
    }
    if (qi < q.size) return -1;
    return score * 16 - (i32)Min(s.size, 200);
}

/* a place was gone to from the search: it is the newest of those remembered */
internal void searched_add(View *v, u32 node) {
    String8 id = N(v, node)->id;
    if (!id.size || id.size > sizeof(v->searched[0])) return;
    u32 at = 0;
    while (at < v->searched_count && !Str8Match(Str8(v->searched[at], v->searched_len[at]), id)) at++;
    if (at == v->searched_count) { if (v->searched_count < ArrayCount(v->searched)) v->searched_count++; else at--; }
    for (u32 k = at; k > 0; k--) { MemCopy(v->searched[k], v->searched[k-1], v->searched_len[k-1]); v->searched_len[k] = v->searched_len[k-1]; }
    MemCopy(v->searched[0], id.str, id.size); v->searched_len[0] = (u32)id.size;
    u8 buf[12 * 401];
    usize n = 0;
    for (u32 k = 0; k < v->searched_count; k++) { MemCopy(buf + n, v->searched[k], v->searched_len[k]); n += v->searched_len[k]; buf[n++] = '\n'; }
    command(v, VCmd_Searched, Str8(0, 0), 0, Str8(buf, n));
}

void View_SetSearched(View *v, String8 ids) {
    v->searched_count = 0;
    while (ids.size && v->searched_count < ArrayCount(v->searched)) {
        String8 id = Str8Eat(&ids, '\n');
        if (!id.size || id.size > sizeof(v->searched[0])) continue;
        MemCopy(v->searched[v->searched_count], id.str, id.size);
        v->searched_len[v->searched_count++] = (u32)id.size;
    }
}

internal void run_search(View *v) {
    v->hit_count = 0; v->hit_at = 0;
    if (!v->ix) return;
    if (!v->query_len) {
        /* nothing typed yet: where the search led before, newest first */
        for (u32 k = 0; k < v->searched_count && v->hit_count < MAX_HITS; k++) {
            u32 at = Idx_Find(v->ix, Str8(v->searched[k], v->searched_len[k]));
            if (at != NONE) v->hits[v->hit_count++] = at;
        }
        return;
    }
    u8 lower[160];
    for (u32 i = 0; i < v->query_len; i++) { u8 c = v->query[i]; lower[i] = c >= 'A' && c <= 'Z' ? c + 32 : c; }
    String8 q = Str8(lower, v->query_len);
    b32 by_path = Str8FindByte(q, '/') != STR8_NOT_FOUND || Str8FindByte(q, '#') != STR8_NOT_FOUND;
    i32 scores[MAX_HITS];
    for (u32 i = 0; i < v->ix->node_count; i++) {
        Node *n = N(v, i);
        if (!n->name.size) continue;
        i32 sc = fuzzy(q, by_path ? n->id : n->name);
        if (sc < 0) continue;
        if (v->cls[i] < 2) sc += 4;            /* files and directories first among equals */
        u32 at = v->hit_count;
        while (at > 0 && scores[at-1] < sc) at--;
        if (at >= MAX_HITS) continue;
        u32 end = Min(v->hit_count, MAX_HITS - 1);
        for (u32 k = end; k > at; k--) { v->hits[k] = v->hits[k-1]; scores[k] = scores[k-1]; }
        v->hits[at] = i; scores[at] = sc;
        if (v->hit_count < MAX_HITS) v->hit_count++;
    }
}

void View_Search(View *v, String8 query) {
    v->searching = b_true;
    v->prompt = Prompt_Search;
    v->query_len = (u32)Min(query.size, sizeof(v->query));
    MemCopy(v->query, query.str, v->query_len);
    run_search(v);
}

/* ---- drawing: the map ---- */

internal f32 text_fit(View *v, FontId font, f32 size, String8 s, f32 room, String8 *out, u8 *buf, usize buf_size) {
    /* the text, cut with an ellipsis if it is wider than `room` */
    Gfx *g = v->g;
    f32 w = g->text_width(g->ctx, font, size, s);
    *out = s;
    if (w <= room) return w;
    usize n = Min(s.size, buf_size - 4);
    while (n > 1) {
        n--;
        while (n > 1 && (s.str[n] & 0xc0) == 0x80) n--;
        MemCopy(buf, s.str, n);
        buf[n] = 0xe2; buf[n+1] = 0x80; buf[n+2] = 0xa6;
        *out = Str8(buf, n + 3);
        w = g->text_width(g->ctx, font, size, *out);
        if (w <= room) return w;
    }
    *out = Str8(0, 0);
    return 0;
}

internal String8 chain_name(View *v, u32 i, u8 *buf, usize size);

internal void draw_name(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, f32 alpha, b32 with_label) {
    Gfx *g = v->g;
    /* a directory reached through directories that hold nothing else is named with the way to it */
    u8 chain[512];
    String8 name = v->cls[i] == 0 ? chain_name(v, i, chain, sizeof(chain)) : display_name(v, i);
    /* the part of the box that is on screen */
    f32 x0 = Max(x, 0), y0 = Max(y, 0), x1 = Min(x + w, v->W), y1 = Min(y + h, v->H);
    f32 vw = x1 - x0, vh = y1 - y0;
    if (vw < U(v, 24) || vh < U(v, 12)) return;
    f32 fs = Min(vh * 0.3f, U(v, 44));
    f32 tw = g->text_width(g->ctx, Font_Bold, fs, name);
    if (tw > vw * 0.88f) { fs *= vw * 0.88f / tw; }
    u8 cut_buf[300];
    if (fs < U(v, 8.5f)) {
        /* too long to fit at a readable size: its beginning, on a box wide
         * enough for that to say something */
        if (vw < U(v, 54) || vh < U(v, 14) || alpha < 1) return;
        fs = U(v, 9.5f);
        String8 shown;
        text_fit(v, Font_Bold, fs, name, vw * 0.9f, &shown, cut_buf, sizeof(cut_buf));
        if (shown.size < 5) return;
        name = shown;
    }
    fs = floorf(fs);
    tw = g->text_width(g->ctx, Font_Bold, fs, name);
    String8 label = with_label ? N(v, i)->label : Str8(0, 0);
    f32 fs2 = Clamp(U(v, 10.5f), fs * 0.46f, U(v, 15));
    b32 sub = label.size && vh > fs + fs2 * 3 && vw > U(v, 110);
    f32 cx = x0 + vw / 2, cy = y0 + vh / 2 - (sub ? fs2 * 0.9f : 0);
    g->text(g->ctx, Font_Bold, fs, cx - tw / 2, cy + fs * 0.35f, name, Fade(v->pal.ink, alpha), 0);
    if (sub) {
        /* up to three lines of the label, wrapped at words */
        f32 room = vw * 0.84f, ly = cy + fs * 0.75f + fs2;
        u32 max_lines = (u32)Min(3, (vh / 2 - fs) / (fs2 * 1.3f));
        String8 rest = label;
        for (u32 line = 0; line < max_lines && rest.size; line++) {
            usize cut = 0, best = 0;
            while (cut < rest.size) {
                usize next = cut;
                while (next < rest.size && rest.str[next] != ' ') next++;
                if (g->text_width(g->ctx, Font_Sans, fs2, Str8Prefix(rest, next)) > room && best) break;
                best = next;
                cut = next + 1;
            }
            String8 part = Str8Prefix(rest, best ? best : rest.size);
            u8 buf[512]; String8 shown;
            b32 last = line + 1 == max_lines && best < rest.size;
            f32 pw = text_fit(v, Font_Sans, fs2, part, last ? room * 0.9f : room * 1.2f, &shown, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, fs2, cx - pw / 2, ly, shown, Fade(v->pal.dim, alpha), 0);
            ly += fs2 * 1.3f;
            rest = Str8Skip(rest, Min(rest.size, best + 1));
        }
    }
}

/* a directory whose only child is a directory is not named on its own:
 * the child is named with the whole way down to it (server/NoodleOS/Server) */
internal b32 chain_link(View *v, u32 i) {
    Node *n = N(v, i);
    return v->cls[i] == 0 && n->child_count == 1 && v->cls[n->first_child] == 0 && n->parent != NONE;
}

internal String8 chain_name(View *v, u32 i, u8 *buf, usize size) {
    u32 path[16], depth = 0;
    for (u32 a = i; depth < ArrayCount(path); a = N(v, a)->parent) {
        path[depth++] = a;
        u32 up = N(v, a)->parent;
        if (up == NONE || !chain_link(v, up)) break;
    }
    if (depth == 1) return display_name(v, i);
    usize len = 0;
    for (u32 k = depth; k-- > 0;) {
        String8 name = N(v, path[k])->name;
        if (len + name.size + 1 >= size) break;
        MemCopy(buf + len, name.str, name.size);
        len += name.size;
        if (k) buf[len++] = '/';
    }
    return Str8(buf, len);
}

/* the name of an open container, in its title strip. While the strip is
 * too low for it the name is drawn anyway, small, on a backing: a region
 * you can see into should never be nameless. */
internal void draw_head(View *v, u32 i, f32 x, f32 y, f32 w, f32 hh) {
    Gfx *g = v->g;
    if (chain_link(v, i)) return;
    b32 cramped = hh < U(v, 15);
    f32 fs = floorf(Clamp(U(v, 10.5f), hh * 0.6f, U(v, 17)));
    f32 tx = Max(x, 0) + Max(U(v, 6), fs * 0.6f);
    f32 room = Min(x + w, v->W) - tx - U(v, 8);
    if (room < U(v, 30) || y + Max(hh, fs * 1.4f) < 0) return;
    u8 buf[512], name_buf[512]; String8 shown;
    f32 used = text_fit(v, Font_Bold, fs, chain_name(v, i, name_buf, sizeof(name_buf)), room, &shown, buf, sizeof(buf));
    if (!shown.size) return;
    f32 base = y + hh * 0.56f + fs * 0.35f;
    if (cramped) {
        base = y + fs * 1.15f;
        Color back = v->cls[i] == 0 ? v->pal.dir[N(v, i)->depth % 3] : v->pal.file;
        g->rect(g->ctx, tx - fs * 0.3f, y + 1, used + fs * 0.6f, fs * 1.5f, Fade(back, 0.86f));
    }
    g->text(g->ctx, Font_Bold, fs, tx, base, shown, cramped ? v->pal.dim : v->pal.ink, 0);
    String8 label = N(v, i)->label;
    if (!cramped && label.size && room - used > U(v, 60)) {
        text_fit(v, Font_Sans, fs * 0.86f, label, room - used - fs * 0.8f, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs * 0.86f, tx + used + fs * 0.8f, base, shown, v->pal.dim, 0);
    }
}

internal b32 comment_line(String8 line) {
    String8 t = Str8Trim(line);
    if (t.size >= 2) {
        u8 a = t.str[0], b = t.str[1];
        if ((a == '/' && (b == '/' || b == '*')) || (a == '*' && (b == ' ' || b == '/')) || (a == '-' && b == '-') || (a == '{' && b == '-')) return b_true;
    }
    return t.size == 1 && t.str[0] == '*';
}

/* where on screen a text leaf puts its lines */
typedef struct { f32 x, top, lh, cell; u32 rows, ncol, colw, total; } TextGeo;

internal TextGeo text_geo(View *v, u32 i, Box64 b) {
    Node *n = N(v, i);
    TextGeo t;
    t.cell = (f32)v->s; t.lh = (f32)(2 * v->s);
    t.x = (f32)(b.x * v->s + v->ox); t.top = (f32)(b.y * v->s + v->oy) + t.cell;
    t.ncol = n->ncol; t.colw = n->colw;
    t.total = n->line1 - n->line0 + 1;
    t.rows = t.ncol ? (t.total + t.ncol - 1) / t.ncol : 0;
    return t;
}

internal void draw_text(View *v, u32 i, Box64 b) {
    Gfx *g = v->g;
    Node *n = N(v, i);
    FileText *ft = file_text(v, v->file_of[i]);
    if (!ft || !n->ncol || !n->line1) return;
    TextGeo t = text_geo(v, i, b);
    b32 real = t.lh >= TEXT_PX * v->ui;
    f32 size = t.cell / g->mono_advance(g->ctx);
    i32 r0 = (i32)floorf(-t.top / t.lh), r1 = (i32)ceilf((v->H - t.top) / t.lh);
    if (r0 < 0) r0 = 0;
    if (r1 > (i32)t.rows) r1 = (i32)t.rows;
    u32 file = v->file_of[i];
    for (u32 c = 0; c < t.ncol; c++) {
        f32 cx = t.x + (2 + c * (t.colw + 4)) * t.cell;
        if (cx > v->W || cx + t.colw * t.cell < 0) continue;
        for (i32 r = r0; r < r1; r++) {
            u32 li = n->line0 - 1 + c * t.rows + (u32)r;
            if (li > n->line1 - 1 || li >= ft->lines) break;
            String8 line = file_line(ft, li);
            if (!line.size) continue;
            f32 ly = t.top + r * t.lh;
            if (real) {
                /* cut to the column: by characters, tabs counted as they are drawn */
                usize cut = 0; u32 col = 0;
                while (cut < line.size && col < t.colw) {
                    u8 ch = line.str[cut];
                    if (ch == '\t') col = (col / 4 + 1) * 4; else if ((ch & 0xc0) != 0x80) col++;
                    cut++;
                }
                while (cut < line.size && (line.str[cut] & 0xc0) == 0x80) cut++;
                String8 shown = Str8Prefix(line, cut);
                f32 base = ly + t.lh * 0.74f;
                /* the colours a frontend gave for this line, if any */
                u32 p0 = 0, p1 = 0;
                if (ft->paint_count) {
                    u32 lo = 0, hi = ft->paint_count;
                    while (lo < hi) { u32 mid = lo + (hi - lo) / 2; if (ft->paints[mid].line < li + 1) lo = mid + 1; else hi = mid; }
                    p0 = p1 = lo;
                    while (p1 < ft->paint_count && ft->paints[p1].line == li + 1) p1++;
                }
                /* a tab after the indentation would land differently in a piece drawn on its own */
                b32 plain = p0 == p1;
                for (usize k = 0, lead = 1; k < shown.size && !plain; k++) {
                    if (shown.str[k] != '\t' && shown.str[k] != ' ') lead = 0;
                    else if (shown.str[k] == '\t' && !lead) plain = b_true;
                }
                if (plain) {
                    Color ink = !ft->paint_count && comment_line(line) ? v->pal.comment : v->pal.code;
                    g->text(g->ctx, Font_Mono, size, cx, base, shown, ink, t.cell);
                } else {
                    /* piece by piece: plain text up to a span, the span in its colour, and on */
                    usize at = 0; u32 dcol = 0;
                    for (u32 q = p0; q <= p1 && at < shown.size; q++) {
                        usize s0 = q < p1 ? Min((usize)ft->paints[q].col - 1, shown.size) : shown.size;
                        usize s1 = q < p1 ? Min(s0 + ft->paints[q].len, shown.size) : shown.size;
                        if (s0 < at) { if (s1 <= at) continue; s0 = at; }      /* inside the one before */
                        for (u32 piece = 0; piece < 2; piece++) {
                            usize a0 = piece ? s0 : at, a1 = piece ? s1 : s0;
                            if (a1 <= a0) continue;
                            String8 part = Str8Substr(shown, a0, a1);
                            Color ink = piece ? v->pal.paint[ft->paints[q].cls] : v->pal.code;
                            /* leading tabs are in the first piece, which starts at column 0 */
                            g->text(g->ctx, Font_Mono, size, cx + dcol * t.cell, base, part, ink, t.cell);
                            for (usize k = a0; k < a1; k++) {
                                u8 ch = shown.str[k];
                                if (ch == '\t') dcol = (dcol / 4 + 1) * 4; else if ((ch & 0xc0) != 0x80) dcol++;
                            }
                        }
                        at = s1;
                    }
                }
            } else {
                u32 ind = 0, len = 0;
                for (usize k = 0; k < line.size; k++) {
                    u8 ch = line.str[k];
                    if (ch == '\t') len = (len / 4 + 1) * 4; else if ((ch & 0xc0) != 0x80) len++;
                    if (ind == (u32)k && (ch == ' ' || ch == '\t')) ind = ch == '\t' ? len : ind + 1;
                }
                /* `ind` counted bytes until the first non-blank; turn into columns */
                u32 lead = 0;
                for (usize k = 0; k < line.size && (line.str[k] == ' ' || line.str[k] == '\t'); k++)
                    lead = line.str[k] == '\t' ? (lead / 4 + 1) * 4 : lead + 1;
                if (len > t.colw) len = t.colw;
                if (len > lead) g->rect(g->ctx, cx + lead * t.cell, ly + t.lh * 0.28f, (len - lead) * t.cell, Max(t.lh * 0.44f, 0.7f), v->pal.greek);
            }
        }
    }
    /* names that lead somewhere, over the text in the link colour */
    if (real && file != NONE && v->ref_start[file] != NONE) {
        Index *ix = v->ix;
        u32 at = v->ref_start[file];
        /* first mention at or after the node's first line */
        u32 lo = at, hi = ix->ref_count;
        while (lo < hi) {
            u32 mid = lo + (hi - lo) / 2;
            Ref *r = &ix->refs[v->ref_order[mid]];
            if (v->file_of[r->src] == file && r->line < n->line0) lo = mid + 1; else hi = mid;
        }
        for (u32 k = lo; k < ix->ref_count; k++) {
            Ref *r = &ix->refs[v->ref_order[k]];
            if (v->file_of[r->src] != file || r->line > n->line1) break;
            if (r->src == r->dst) continue;             /* the definition's own name */
            u32 rel = r->line - n->line0, c = rel / t.rows, row = rel % t.rows;
            if ((i32)row < r0 || (i32)row >= r1) continue;
            String8 line = file_line(ft, r->line - 1);
            if (r->col < 1 || r->col - 1 + r->name.size > line.size) continue;
            u32 col = 0;
            for (usize q = 0; q + 1 < r->col; q++) {
                u8 ch = line.str[q];
                if (ch == '\t') col = (col / 4 + 1) * 4; else if ((ch & 0xc0) != 0x80) col++;
            }
            if (col + r->name.size > t.colw) continue;
            f32 x = t.x + (2 + c * (t.colw + 4) + col) * t.cell, ly = t.top + row * t.lh;
            b32 hot = v->hover_ref == v->ref_order[k];
            g->text(g->ctx, Font_Mono, size, x, ly + t.lh * 0.74f, r->name, v->pal.link, t.cell);
            if (hot) g->rect(g->ctx, x, ly + t.lh * 0.86f, r->name.size * t.cell, Max(1, t.lh * 0.06f), v->pal.link);
        }
    }
}

/* ---- layers ---- */

enum { Draw_Tint = 1, Draw_Kind, Draw_Mark, Draw_Lines };

internal String8 layer_name(View *v, u32 k) { return Str8(v->layers[k].name, v->layers[k].name_len); }

internal int cmp_f64_(void const *a, void const *b) { f64 x = *(f64 const*)a, y = *(f64 const*)b; return (x > y) - (x < y); }

/* The layers the index names (attributes of the root), keeping which were
 * on; then, per node, what the ones that are on say. */
internal void layers_rebuild(View *v) {
    Index *ix = v->ix;
    if (!ix) return;
    u8 was_name[32][48]; u32 was_len[32]; b32 was_on[32]; u32 was_count = v->layer_count;
    for (u32 k = 0; k < was_count; k++) { MemCopy(was_name[k], v->layers[k].name, 48); was_len[k] = v->layers[k].name_len; was_on[k] = v->layers[k].on; }
    v->layer_count = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (a->node != ix->root || !Str8HasPrefix(a->key, Str8Lit("layer:")) || v->layer_count == ArrayCount(v->layers)) continue;
        String8 name = Str8Skip(a->key, 6);
        if (!name.size || name.size > 47) continue;
        u32 k = v->layer_count++;
        MemZero(&v->layers[k], sizeof(v->layers[k]));
        MemCopy(v->layers[k].name, name.str, name.size); v->layers[k].name_len = (u32)name.size;
        v->layers[k].style = Str8Match(a->value, Str8Lit("fade")) ? 1 : Str8Match(a->value, Str8Lit("scale")) ? 2 : 0;
        v->layers[k].drawing = Str8Match(a->value, Str8Lit("tint")) || v->layers[k].style ? Draw_Tint : Str8Match(a->value, Str8Lit("kind")) ? Draw_Kind
                             : Str8Match(a->value, Str8Lit("mark")) ? Draw_Mark : Draw_Lines;
        ArenaTemp scratch = ScratchGet(0, 0);
        v->layers[k].ran = Idx_Attr(ix, ix->root, Str8Cat2(scratch.arena, Str8Lit("layer-ran:"), name)).size != 0;
        String8 about = Idx_Attr(ix, ix->root, Str8Cat2(scratch.arena, Str8Lit("layer-about:"), name));
        v->layers[k].about_len = (u32)Min(about.size, sizeof(v->layers[k].about));
        MemCopy(v->layers[k].about, about.str, v->layers[k].about_len);
        String8 low = Idx_Attr(ix, ix->root, Str8Cat2(scratch.arena, Str8Lit("layer-low:"), name)), high = Idx_Attr(ix, ix->root, Str8Cat2(scratch.arena, Str8Lit("layer-high:"), name));
        v->layers[k].low_len = (u32)Min(low.size, sizeof(v->layers[k].low));    MemCopy(v->layers[k].low, low.str, v->layers[k].low_len);
        v->layers[k].high_len = (u32)Min(high.size, sizeof(v->layers[k].high)); MemCopy(v->layers[k].high, high.str, v->layers[k].high_len);
        ScratchRelease(scratch);
        for (u32 w = 0; w < was_count; w++)
            if (was_len[w] == name.size && memcmp(was_name[w], name.str, name.size) == 0) v->layers[k].on = was_on[w] && v->layers[k].ran;
    }
    /* a lines layer is its edge type, switched with its own row */
    for (u32 k = 0; k < v->layer_count; k++) {
        if (v->layers[k].drawing != Draw_Lines) continue;
        for (u32 t = 0; t < v->type_count; t++) if (Str8Match(v->types[t], layer_name(v, k))) v->type_on[t] = v->layers[k].on;
    }
    u32 n = ix->node_count;
    v->heat = 0; v->kind_of = 0; v->marked = 0; v->kind_count = 0;
    for (u32 k = 0; k < v->layer_count; k++) {
        if (!v->layers[k].on) continue;
        String8 name = layer_name(v, k);
        if (v->layers[k].drawing == Draw_Tint && !v->heat) {
            v->heat_style = v->layers[k].style;
            v->heat = PushArrayNoZero(v->ix_arena, f32, n + 1);
            v->heat_own = PushArray(v->ix_arena, u8, n + 1);
            for (u32 i = 0; i < n; i++) v->heat[i] = -1;
            ArenaTemp scratch = ScratchGet(0, 0);
            f64 *vals = PushArrayNoZero(scratch.arena, f64, ix->attr_count + 1);
            u32 count = 0;
            for (u32 i = 0; i < ix->attr_count; i++) if (Str8Match(ix->attrs[i].key, name)) vals[count++] = strtod((char*)Str8CStr(scratch.arena, ix->attrs[i].value), 0);
            qsort(vals, count, sizeof(f64), cmp_f64_);
            /* by rank among the values there are: one file changed a thousand times does not leave the rest pale */
            u32 distinct = 0;
            for (u32 i = 0; i < count; i++) if (!i || vals[i] != vals[i-1]) vals[distinct++] = vals[i];
            for (u32 i = 0; i < ix->attr_count; i++) {
                Attr *a = &ix->attrs[i];
                if (!Str8Match(a->key, name) || a->node == NONE) continue;
                f64 x = strtod((char*)Str8CStr(scratch.arena, a->value), 0);
                u32 lo = 0, hi = distinct;
                while (lo < hi) { u32 mid = (lo + hi) / 2; if (vals[mid] < x) lo = mid + 1; else hi = mid; }
                v->heat[a->node] = distinct > 1 ? (f32)lo / (f32)(distinct - 1) : 1;
                if (v->layers[k].style == 1) v->heat[a->node] = 1 - v->heat[a->node];     /* the lowest is the strongest */
                v->heat_own[a->node] = 1;
            }
            if (distinct) snprintf(v->layers[k].range, sizeof(v->layers[k].range), "%g \xe2\x80\x93 %g", vals[0], vals[distinct - 1]);
            if (distinct) { snprintf(v->layers[k].lo, sizeof(v->layers[k].lo), "%g", vals[0]); snprintf(v->layers[k].hi, sizeof(v->layers[k].hi), "%g", vals[distinct - 1]); }
            ScratchRelease(scratch);
            /* what holds them shows the most of what is inside, while it is closed */
            for (u32 i = n; i-- > 1;) {
                u32 up = N(v, i)->parent;
                if (up != NONE && !v->heat_own[up] && v->heat[i] > v->heat[up]) v->heat[up] = v->heat[i];
            }
        } else if (v->layers[k].drawing == Draw_Kind && !v->kind_of) {
            v->kind_of = PushArray(v->ix_arena, u8, n + 1);
            v->kind_own = PushArray(v->ix_arena, u8, n + 1);
            for (u32 i = 0; i < ix->attr_count; i++) {
                Attr *a = &ix->attrs[i];
                if (!Str8Match(a->key, name) || a->node == NONE || !a->value.size) continue;
                u32 w = 0;
                while (w < v->kind_count && !(v->kind_lens[w] == Min(a->value.size, 39) && memcmp(v->kind_words[w], a->value.str, v->kind_lens[w]) == 0)) w++;
                if (w == v->kind_count) {
                    if (w == 8) { v->kind_of[a->node] = 8; continue; }      /* past seven words: the rest share the last colour */
                    v->kind_lens[w] = (u32)Min(a->value.size, 39);
                    MemCopy(v->kind_words[w], a->value.str, v->kind_lens[w]);
                    v->kind_count++;
                }
                v->kind_of[a->node] = (u8)(w + 1);
            }
            for (u32 i = 0; i < n; i++) v->kind_own[i] = v->kind_of[i] != 0;
            /* closed, what holds them shows the word most of them have */
            {
                ArenaTemp scratch = ScratchGet(0, 0);
                u32 *tally = PushArray(scratch.arena, u32, (usize)(n + 1) * 9);
                for (u32 i = n; i-- > 1;) {
                    u32 up = N(v, i)->parent;
                    if (up == NONE) continue;
                    if (v->kind_own[i]) tally[(usize)up * 9 + v->kind_of[i]]++;
                    else for (u32 q = 1; q < 9; q++) tally[(usize)up * 9 + q] += tally[(usize)i * 9 + q];
                }
                for (u32 i = 0; i < n; i++) {
                    if (v->kind_own[i]) continue;
                    u32 best = 0;
                    for (u32 q = 1; q < 9; q++) if (tally[(usize)i * 9 + q] > tally[(usize)i * 9 + best]) best = q;
                    if (best && tally[(usize)i * 9 + best]) v->kind_of[i] = (u8)best;
                }
                ScratchRelease(scratch);
            }
        } else if (v->layers[k].drawing == Draw_Mark) {
            if (!v->marked) v->marked = PushArray(v->ix_arena, u8, n + 1);
            u32 count = 0;
            for (u32 i = 0; i < ix->attr_count; i++) {
                Attr *a = &ix->attrs[i];
                if (!Str8Match(a->key, name) || a->node == NONE) continue;
                v->marked[a->node] = 1; count++;
                for (u32 up = N(v, a->node)->parent; up != NONE && !v->marked[up]; up = N(v, up)->parent) v->marked[up] = 2;
            }
            snprintf(v->layers[k].range, sizeof(v->layers[k].range), "%u", count);
        }
    }
}

void View_LayersChanged(View *v, String8 on) {
    if (!v->ix) return;
    layers_rebuild(v);
    for (u32 k = 0; k < v->layer_count; k++) {
        if (!on.size || !Str8Match(layer_name(v, k), on) || !v->layers[k].ran) continue;
        /* one layer at a time */
        for (u32 o = 0; o < v->layer_count; o++) if (o != k) {
            if (v->layers[o].on) command(v, VCmd_Layer, Str8(0, 0), 0, layer_name(v, o));
            v->layers[o].on = b_false;
        }
        v->layers[k].on = b_true;
    }
    layers_rebuild(v);
    /* lines a layer brought are edges like any other: their types may be new */
    u32 sel = v->sel;
    select_node(v, sel);
}

b32 View_MenuPick(View *v, String8 label) {
    if (!v->menu_open) return b_false;
    for (u32 k = 0; k < v->menu_count; k++)
        if (v->menu[k].act && Str8HasPrefix(Str8(v->menu[k].label, v->menu[k].label_len), label)) { menu_do(v, k); return b_true; }
    return b_false;
}

void View_ToggleLayer(View *v, String8 name) {
    for (u32 k = 0; k < v->layer_count; k++) if (Str8Match(layer_name(v, k), name)) { toggle_layer(v, k); return; }
}

String8 View_LayerValue(View *v, String8 name) {
    if (!v->ix || v->sel == NONE) return Str8(0, 0);
    return Idx_Attr(v->ix, v->sel, name);
}

/* what the layers that are on paint over a node's own colour */
internal void draw_layer_paint(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, b32 open) {
    Gfx *g = v->g;
    if (v->heat && v->heat[i] >= 0 && (v->heat_own[i] || !open)) {
        f32 t = v->heat[i];
        if (v->heat_style == 2) {
            /* two colours, so both ends are seen: blue low, red high, pale between */
            Color lo = v->pal.kinds[0], hi = v->pal.kinds[5];
            Color c = t < 0.5f ? lo : hi;
            g->rect(g->ctx, x, y, w, h, Fade(c, 0.08f + 0.55f * fabsf(t - 0.5f) * 2));
        } else {
            g->rect(g->ctx, x, y, w, h, Fade(v->pal.heat, 0.05f + 0.62f * t * t));
        }
    }
    if (v->kind_of && v->kind_of[i] && (v->kind_own[i] || !open))
        g->rect(g->ctx, x, y, w, h, Fade(v->pal.kinds[(v->kind_of[i] - 1) % 8], 0.30f));
}

internal void draw_layer_mark(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, b32 open) {
    Gfx *g = v->g;
    if (!v->marked || !v->marked[i] || (v->marked[i] == 2 && open)) return;
    if (w < 6 || h < 6) return;
    f32 t = Clamp(1.5f, w * 0.02f, U(v, 3));
    Gfx_Frame(g, x, y, w, h, t, v->pal.mark);
    f32 r = Clamp(2, Min(w, h) * 0.07f, U(v, 6));
    Gfx_Disc(g, x + w - r * 1.6f, y + r * 1.6f, r, v->pal.mark);
}

internal void draw_node(View *v, u32 i) {
    Gfx *g = v->g;
    Node *n = N(v, i);
    Box64 b = cur_box(v, i);
    f64 s = v->s;
    f32 x = (f32)(b.x * s + v->ox), y = (f32)(b.y * s + v->oy), w = (f32)(b.w * s), h = (f32)(b.h * s);
    if (x > v->W || y > v->H || x + w < 0 || y + h < 0) return;
    if (w < 1.2f && h < 1.2f) return;
    b32 container = n->first_child != NONE;
    u8 cls = v->cls[i];
    Color fill = cls == 0 || v->grp[i] ? v->pal.dir[n->depth % 3] : container ? v->pal.file : leaf_color(v, n->kind);
    g->rect(g->ctx, x, y, w, h, fill);
    b32 open = container && is_open(v, i);
    if (v->heat || v->kind_of) draw_layer_paint(v, i, x, y, w, h, open);
    if (w > 5 && h > 5) {
        Color line = cls == 0 ? v->pal.dir_line : container ? v->pal.file_line : v->pal.leaf_line;
        Gfx_Frame(g, x, y, w, h, 1, line);
    }
    if (container) {
        if (open) {
            for (u32 c = n->first_child; c != NONE; c = N(v, c)->next_sibling) draw_node(v, c);
            /* one read top to bottom has no title strip: its first line names it */
            if (n->head > 0) draw_head(v, i, x, y, w, (f32)(n->head * s));
        } else {
            draw_name(v, i, x, y, w, h, 1, b_true);
        }
    } else {
        f32 lh = (f32)(2 * s);
        if (n->ncol && lh >= 1.3f) draw_text(v, i, b);
        if (n->name.size || cls == 1) {
            f32 a = (f32)clamp01((TEXT_PX * v->ui + 1 - lh) / 4);
            if (a > 0.03f) draw_name(v, i, x, y, w, h, a, b_false);
        }
    }
    if (v->marked) draw_layer_mark(v, i, x, y, w, h, open);
    /* not committed: a bar down its left side, at whatever size it is seen */
    if (!open && v->mod[i]) {
        f32 t = Clamp(2, w * 0.03f, U(v, 4));
        g->rect(g->ctx, x, y, t, h, v->pal.glow);
    }
    if (!open && v->changed[i] > 0) {
        f64 age = v->now - v->changed[i];
        if (age < GLOW_SECONDS) {
            f32 a = (f32)(1 - age / GLOW_SECONDS);
            f32 t = Max(2, U(v, 2.5f));
            Gfx_Frame(g, x - t, y - t, w + 2 * t, h + 2 * t, t, Fade(v->pal.glow, a));
            g->rect(g->ctx, x, y, w, h, Fade(v->pal.glow, a * 0.10f));
        }
    }
}

/* ---- drawing: the selection ---- */

/* the box that stands for a node now: its outermost ancestor that is not
 * showing its children, or that is wholly off screen */
internal u32 rep(View *v, u32 i) {
    u32 path[128], depth = 0;
    for (u32 a = i; a != NONE && depth < ArrayCount(path); a = N(v, a)->parent) path[depth++] = a;
    for (u32 k = depth; k-- > 1;) if (!is_open(v, path[k]) || off_screen(v, path[k])) return path[k];
    return path[0];
}

internal void pill(View *v, FontId font, f32 size, f32 cx, f32 cy, String8 s, Color ink) {
    Gfx *g = v->g;
    f32 w = g->text_width(g->ctx, font, size, s), pad = size * 0.45f;
    Gfx_Round(g, cx - w / 2 - pad, cy - size * 0.75f, w + pad * 2, size * 1.5f, size * 0.4f, Fade(v->pal.panel, 0.92f));
    g->text(g->ctx, font, size, cx - w / 2, cy + size * 0.35f, s, ink, 0);
}

internal void draw_links(View *v, Rel *list, u32 count, Color color, f32 bend) {
    Gfx *g = v->g;
    f64 s = v->s;
    Box64 sb = cur_box(v, v->sel);
    f32 fx = (f32)((sb.x + sb.w / 2) * s + v->ox), fy = (f32)((sb.y + sb.h / 2) * s + v->oy);
    v->touched_count = 0;
    for (u32 i = 0; i < count; i++) {
        if (!v->type_on[list[i].type]) continue;
        u32 r = rep(v, list[i].node);
        if (inside(v, v->sel, r)) continue;         /* it contains the selection */
        if (!v->acc[r]) v->touched[v->touched_count++] = r;
        v->acc[r] += list[i].count;
    }
    ArenaTemp scratch = ScratchGet(0, 0);
    Rel *reps = PushArrayNoZero(scratch.arena, Rel, v->touched_count + 1);
    for (u32 i = 0; i < v->touched_count; i++) {
        reps[i].node = v->touched[i]; reps[i].count = v->acc[v->touched[i]];
        v->acc[v->touched[i]] = 0;
    }
    if (v->touched_count > 1) qsort(reps, v->touched_count, sizeof(Rel), cmp_rel);
    u32 tags = 0;
    for (u32 i = 0; i < v->touched_count; i++) {
        u32 r = reps[i].node;
        Box64 rb = cur_box(v, r);
        f32 tx = (f32)((rb.x + rb.w / 2) * s + v->ox), ty = (f32)((rb.y + rb.h / 2) * s + v->oy);
        f32 dx = tx - fx, dy = ty - fy;
        /* start where the way to it leaves the selection, so its inside stays clear */
        f32 k = Min(1, Min((f32)(sb.w * s / 2) / (fabsf(dx) + 1e-6f), (f32)(sb.h * s / 2) / (fabsf(dy) + 1e-6f)));
        f32 ax = fx + dx * k, ay = fy + dy * k;
        f32 cx = (ax + tx) / 2 - (ty - ay) * bend, cy = (ay + ty) / 2 + (tx - ax) * bend;
        /* the strongest ties are drawn in full; past those, a faint line
         * each, so a place tied to a thousand others still shows where they
         * are without burying the map */
        if (i >= MAX_STRONG) {
            if (i < MAX_FAINT) {
                Gfx_Curve(g, ax, ay, cx, cy, tx, ty, U(v, 1), Fade(color, 0.16f));
                /* faint, and still a line that leads somewhere */
                if (v->link_count < MAX_LINKS) {
                    Link *l = &v->links[v->link_count++];
                    l->ax = ax; l->ay = ay; l->cx = cx; l->cy = cy; l->bx = tx; l->by = ty; l->node = r;
                }
            }
            continue;
        }
        f32 thick = Min(U(v, 6), U(v, 1.2f) + 0.9f * log2f((f32)reps[i].count + 1));
        Gfx_Curve(g, ax, ay, cx, cy, tx, ty, thick, Fade(color, 0.72f));
        Gfx_Frame(g, (f32)(rb.x * s + v->ox), (f32)(rb.y * s + v->oy), (f32)(rb.w * s), (f32)(rb.h * s), U(v, 2), color);
        Gfx_Disc(g, tx, ty, U(v, 3.5f), color);
        if (v->link_count < MAX_LINKS) {
            Link *l = &v->links[v->link_count++];
            l->ax = ax; l->ay = ay; l->cx = cx; l->cy = cy; l->bx = tx; l->by = ty; l->node = r;
        }
        /* a name tag, unless the place is big enough to be read as it is */
        b32 readable = N(v, r)->first_child == NONE && 2 * s >= TEXT_PX * v->ui;
        if (tags < 24 && !readable && N(v, r)->name.size && tx > 0 && ty > 0 && tx < v->W && ty < v->H) {
            pill(v, Font_Bold, U(v, 11.5f), tx, ty - U(v, 16), N(v, r)->name, color);
            tags++;
        }
    }
    ScratchRelease(scratch);
}

/* The shortest chain from a to b along what is switched on (calls, uses,
 * and, if asked, imports), each step from a place, or from something
 * inside it, to the next. Its places are written to v->way; false if
 * there is none. */
internal b32 find_way(View *v, u32 a, u32 b, b32 imports) {
    Index *ix = v->ix;
    u32 n = ix->node_count;
    ArenaTemp scratch = ScratchGet(0, 0);
    Arena *arena = scratch.arena;
    /* every edge under the place it leaves and under all that place is in */
    u32 *first = PushArray(arena, u32, n + 2);
    u8 *usable = PushArray(arena, u8, ix->edge_count + 1);
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (Str8Match(e->type, Str8Lit("cochange")) || e->src == NONE || e->dst == NONE) continue;
        if (!imports && (Str8Match(e->type, Str8Lit("import")) || Str8Match(e->type, Str8Lit("declare")))) continue;
        u32 type = 0;
        while (type < v->type_count && !Str8Match(v->types[type], e->type)) type++;
        if (type == v->type_count || !v->type_on[type]) continue;
        /* what everything uses leads everywhere; unless it is where the way is to end */
        if (v->hub[e->dst] && !v->show_hubs && !inside(v, e->dst, b)) continue;
        usable[i] = 1;
        for (u32 at = e->src; at != NONE; at = N(v, at)->parent) first[at + 1]++;
    }
    for (u32 i = 0; i < n; i++) first[i + 1] += first[i];
    u32 *fill = PushArrayNoZero(arena, u32, n + 1);
    MemCopy(fill, first, sizeof(u32) * n);
    u32 *list = PushArrayNoZero(arena, u32, first[n] + 1);
    for (u32 i = 0; i < ix->edge_count; i++) {
        if (!usable[i]) continue;
        for (u32 at = ix->edges[i].src; at != NONE; at = N(v, at)->parent) list[fill[at]++] = ix->edges[i].dst;
    }
    u32 *prev = PushArrayNoZero(arena, u32, n + 1);
    u8 *seen = PushArray(arena, u8, n + 1);
    u32 *queue = PushArrayNoZero(arena, u32, n + 1);
    u32 head = 0, tail = 0, goal = NONE;
    queue[tail++] = a; seen[a] = 1; prev[a] = NONE;
    while (head < tail && goal == NONE) {
        u32 x = queue[head++];
        for (u32 k = first[x]; k < first[x + 1]; k++) {
            u32 d = list[k];
            if (seen[d] || inside(v, d, x) || inside(v, x, d)) continue;
            seen[d] = 1; prev[d] = x;
            if (inside(v, d, b)) { goal = d; break; }
            queue[tail++] = d;
        }
    }
    b32 found = b_false;
    if (goal != NONE) {
        u32 len = 0;
        for (u32 at = goal; at != NONE; at = prev[at]) len++;
        if (len <= ArrayCount(v->way)) {
            v->way_count = len;
            for (u32 at = goal; at != NONE; at = prev[at]) v->way[--len] = at;
            found = b_true;
        }
    }
    ScratchRelease(scratch);
    return found;
}

/* w: from the first place picked to the second, or the other way round */
internal void show_way(View *v) {
    if (v->multi_count != 2) {
        View_Toast(v, Str8Lit("pick two places (click one, Shift+click the other), then w shows the way between them"), v->now);
        return;
    }
    u32 a = v->multi[0], b = v->multi[1];
    if (inside(v, a, b) || inside(v, b, a)) { View_Toast(v, Str8Lit("one is inside the other"), v->now); return; }
    v->way_count = 0;
    /* who calls and uses whom says more than who includes whom: imports
     * are walked only when there is no way without them */
    if (!find_way(v, a, b, b_false) && !find_way(v, b, a, b_false) && !find_way(v, a, b, b_true) && !find_way(v, b, a, b_true)) {
        View_Toast(v, Str8Lit("no way between them along the lines that are switched on"), v->now);
        return;
    }
    /* all of it on screen */
    f64 x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (u32 i = 0; i < v->way_count; i++) {
        Box64 bx = v->box[v->way[i]];
        x0 = Min(x0, bx.x); y0 = Min(y0, bx.y); x1 = Max(x1, bx.x + bx.w); y1 = Max(y1, bx.y + bx.h);
    }
    Box64 all = { x0, y0, x1 - x0, y1 - y0 };
    history_push(v);
    fly_to_box(v, all, 0);
    char msg[240];
    int len = snprintf(msg, sizeof(msg), "%u step%s:  ", v->way_count - 1, v->way_count == 2 ? "" : "s");
    for (u32 i = 0; i < v->way_count && len < (int)sizeof(msg) - 40; i++) {
        String8 name = display_name(v, v->way[i]);
        len += snprintf(msg + len, sizeof(msg) - len, "%s%.*s", i ? "  \xe2\x86\x92  " : "", (int)Min(name.size, 28), (char*)name.str);
    }
    View_Toast(v, Str8(msg, Min(len, (int)sizeof(msg) - 1)), v->now);
}

internal void draw_way(View *v) {
    Gfx *g = v->g;
    f64 s = v->s;
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    f32 px = 0, py = 0;
    for (u32 i = 0; i < v->way_count; i++) {
        u32 r = rep(v, v->way[i]);
        Box64 b = cur_box(v, r);
        f32 x = (f32)(b.x * s + v->ox), y = (f32)(b.y * s + v->oy), w = (f32)(b.w * s), h = (f32)(b.h * s);
        f32 cx = x + w / 2, cy = y + h / 2;
        if (i) {
            /* from the edge of the one before to the edge of this one */
            f32 dx = cx - px, dy = cy - py;
            f32 mx = (px + cx) / 2 - dy * 0.10f, my = (py + cy) / 2 + dx * 0.10f;
            Gfx_Curve(g, px, py, mx, my, cx, cy, U(v, 3), Fade(v->pal.out, 0.85f));
            Gfx_Disc(g, cx, cy, U(v, 4.5f), v->pal.out);
        }
        b32 end = r == rep(v, v->way[0]) || r == rep(v, v->way[v->way_count - 1]);
        Gfx_Frame(g, x - 1, y - 1, w + 2, h + 2, U(v, 2.5f), end ? v->pal.sel : v->pal.out);
        px = cx; py = cy;
    }
    /* names over the lines, numbered in the order of the way; steps that
     * fall in one box on screen (it is closed) share one tag */
    for (u32 i = 0; i < v->way_count;) {
        u32 r = rep(v, v->way[i]);
        Box64 b = cur_box(v, r);
        f32 cx = (f32)((b.x + b.w / 2) * s + v->ox), top = (f32)(b.y * s + v->oy);
        char text[200];
        int len = snprintf(text, sizeof(text), "%u  ", i + 1);
        u32 k = i;
        for (; k < v->way_count && rep(v, v->way[k]) == r; k++) {
            String8 name = display_name(v, v->way[k]);
            if (len < (int)sizeof(text) - 50)
                len += snprintf(text + len, sizeof(text) - len, "%s%.*s", k > i ? "  \xe2\x86\x92  " : "", (int)Min(name.size, 40), (char*)name.str);
        }
        b32 end = i == 0 || k == v->way_count;
        pill(v, Font_Bold, U(v, 12), cx, top - U(v, 12), Str8(text, len), end ? v->pal.sel : v->pal.out);
        i = k;
    }
}

internal void draw_focus(View *v) {
    if (v->way_count > 1) { v->link_count = 0; draw_way(v); return; }
    Gfx *g = v->g;
    Box64 b = cur_box(v, v->sel);
    f32 x = (f32)(b.x * v->s + v->ox), y = (f32)(b.y * v->s + v->oy), w = (f32)(b.w * v->s), h = (f32)(b.h * v->s);
    /* veil everything but the selection */
    /* on whole pixels, or the four pieces show seams between them */
    f32 x0 = floorf(Clamp(0, x, v->W)), x1 = floorf(Clamp(0, x + w, v->W)), y0 = floorf(Clamp(0, y, v->H)), y1 = floorf(Clamp(0, y + h, v->H));
    g->rect(g->ctx, 0, 0, v->W, y0, v->pal.veil);
    g->rect(g->ctx, 0, y1, v->W, v->H - y1, v->pal.veil);
    g->rect(g->ctx, 0, y0, x0, y1 - y0, v->pal.veil);
    g->rect(g->ctx, x1, y0, v->W - x1, y1 - y0, v->pal.veil);
    v->link_count = 0;
    /* a layer's lines have the layer's colour, and no direction */
    b32 layered = layer_lines_type(v) != NONE;
    draw_links(v, v->in,  v->in_count,  v->pal.in,  0.12f);
    draw_links(v, v->out, v->out_count, layered ? v->pal.mark : v->pal.out, -0.12f);
    /* the line under the pointer says it can be clicked: it leads to its other end */
    if (!v->down && !hot_at(v, v->mx, v->my)) {
        Link *l = link_at(v, v->mx, v->my);
        if (l) {
            Gfx_Curve(g, l->ax, l->ay, l->cx, l->cy, l->bx, l->by, U(v, 6), Fade(v->pal.sel, 0.55f));
            Gfx_Disc(g, l->bx, l->by, U(v, 6), v->pal.sel);
        }
    }
    Gfx_Frame(g, x - 1, y - 1, w + 2, h + 2, U(v, 2.5f), v->pal.sel);
    /* the others picked with it */
    for (u32 i = 0; i < v->multi_count; i++) {
        if (v->multi[i] == v->sel) continue;
        Box64 mb = cur_box(v, v->multi[i]);
        Gfx_Frame(g, (f32)(mb.x * v->s + v->ox) - 1, (f32)(mb.y * v->s + v->oy) - 1, (f32)(mb.w * v->s) + 2, (f32)(mb.h * v->s) + 2, U(v, 2), v->pal.sel);
    }
}

/* ---- drawing: panels ---- */

internal Hot *hot_add(View *v, f32 x, f32 y, f32 w, f32 h, u32 kind, u32 arg) {
    if (v->hot_count == MAX_HOT) return 0;
    Hot *hot = &v->hot[v->hot_count++];
    hot->x = x; hot->y = y; hot->w = w; hot->h = h; hot->kind = kind; hot->arg = arg;
    return hot;
}

internal b32 mouse_in(View *v, f32 x, f32 y, f32 w, f32 h) {
    return v->mx >= x && v->my >= y && v->mx < x + w && v->my < y + h;
}

internal void panel(View *v, f32 x, f32 y, f32 w, f32 h) {
    Gfx *g = v->g;
    f32 r = U(v, 8);
    Gfx_Round(g, x + 1, y + 3, w, h, r, Rgba(0x000000, 0.10f));
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, r + 1, v->pal.panel_line);
    Gfx_Round(g, x, y, w, h, r, v->pal.panel);
    hot_add(v, x, y, w, h, Hot_Panel, 0);
}

internal String8 type_word(String8 t) {
    if (Str8Match(t, Str8Lit("call")))     return Str8Lit("calls");
    if (Str8Match(t, Str8Lit("use")))      return Str8Lit("uses");
    if (Str8Match(t, Str8Lit("declare")))  return Str8Lit("declares");
    if (Str8Match(t, Str8Lit("import")))   return Str8Lit("imports");
    if (Str8Match(t, Str8Lit("cochange"))) return Str8Lit("changed together");
    return t;
}

/* a row of a list: a name, then a dimmer note; returns the next y */
internal f32 row(View *v, f32 x, f32 y, f32 w, String8 name, String8 note, u32 kind, u32 arg, b32 on) {
    Gfx *g = v->g;
    f32 fs = U(v, 13), rh = U(v, 22);
    b32 over = mouse_in(v, x, y, w, rh);
    if (on || over) g->rect(g->ctx, x, y, w, rh, v->pal.hover);
    u8 buf[512]; String8 shown;
    f32 pad = U(v, 12);
    f32 used = text_fit(v, Font_Sans, fs, name, w - pad * 2, &shown, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, fs, x + pad, y + rh * 0.68f, shown, v->pal.ink, 0);
    f32 room = w - pad * 2 - used - U(v, 8);
    if (note.size && room > U(v, 30)) {
        text_fit(v, Font_Sans, fs * 0.92f, note, room, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs * 0.92f, x + pad + used + U(v, 8), y + rh * 0.68f, shown, v->pal.dim, 0);
    }
    hot_add(v, x, y, w, rh, kind, arg);
    return y + rh;
}

internal String8 where_of(View *v, u32 i) {
    /* the file a node is in, or the directory a file is in */
    u32 f = v->file_of[i];
    if (f != NONE && f != i) return N(v, f)->name;
    u32 p = N(v, i)->parent;
    return p != NONE ? N(v, p)->id : Str8(0, 0);
}

internal String8 prompt_dir(View *v) {
    /* the directory a new file goes into: the selected one, or the one the selection is in */
    u32 i = v->prompt_node;
    if (i == NONE || !v->ix) return Str8(0, 0);
    u32 f = v->file_of[i];
    u32 d = v->cls[i] == 0 ? i : N(v, f != NONE ? f : i)->parent;
    if (d == NONE || N(v, d)->parent == NONE) return Str8(0, 0);
    return N(v, d)->id;
}

internal void draw_search(View *v) {
    Gfx *g = v->g;
    f32 x = U(v, 12), y = U(v, 12), w = U(v, 340), bh = U(v, 36);
    b32 finding = v->searching && v->prompt == Prompt_Search;
    f32 h = bh + (finding ? v->hit_count * U(v, 22) + (v->hit_count ? U(v, 6) : 0) : 0);
    panel(v, x, y, w, h);
    hot_add(v, x, y, w, bh, Hot_Search, 0);
    f32 fs = U(v, 13.5f);
    if (v->searching) {
        f32 tx = x + U(v, 12);
        if (v->prompt != Prompt_Search) {
            u8 buf[300]; String8 lead;
            if (v->prompt == Prompt_Rename) lead = Str8Lit("rename to  ");
            else if (v->prompt == Prompt_Note) lead = Str8Lit("note on the pin  ");
            else if (v->prompt == Prompt_Setting) {
                int n = snprintf((char*)buf, sizeof(buf), "%.*s  ", (int)v->settings[v->setting_at].key_len, (char*)v->settings[v->setting_at].key);
                lead = Str8(buf, n);
            } else {
                String8 d = prompt_dir(v);
                int n = snprintf((char*)buf, sizeof(buf), "new file  %.*s%s", (int)Min(d.size, 200), (char*)d.str, d.size ? "/" : "");
                lead = Str8(buf, n);
            }
            u8 cut[300]; String8 shown;
            text_fit(v, Font_Sans, fs, lead, w * 0.6f, &shown, cut, sizeof(cut));
            tx += g->text(g->ctx, Font_Sans, fs, tx, y + bh * 0.64f, shown, v->pal.dim, 0);
        }
        String8 q = Str8(v->query, v->query_len);
        f32 tw = g->text(g->ctx, Font_Sans, fs, tx, y + bh * 0.64f, q, v->pal.ink, 0);
        if (fmod(v->now, 1.0) < 0.55) g->rect(g->ctx, tx + tw + 1, y + bh * 0.25f, Max(1, U(v, 1.5f)), bh * 0.5f, v->pal.ink);
        f32 ry = y + bh;
        if (finding && !v->query_len && v->hit_count)
            g->text(g->ctx, Font_Sans, U(v, 12), x + w - U(v, 12) - g->text_width(g->ctx, Font_Sans, U(v, 12), Str8Lit("where you went before")), y + bh * 0.64f, Str8Lit("where you went before"), v->pal.dim, 0);
        if (finding) for (u32 i = 0; i < v->hit_count; i++)
            ry = row(v, x, ry, w, display_name(v, v->hits[i]), where_of(v, v->hits[i]), Hot_Hit, i, i == v->hit_at);
    } else {
        g->text(g->ctx, Font_Sans, fs, x + U(v, 12), y + bh * 0.64f, Str8Lit("Search   /"), v->pal.dim, 0);
    }
    f32 chip_x = x + w + U(v, 10);
    for (u32 k = 0; k < 2; k++) {
        if (k == 0 ? !v->edit_mode : !v->follow) continue;
        String8 t = k == 0 ? Str8Lit("MOVING   drag a place to move it  \xc2\xb7  m to stop")
                           : Str8Lit("FOLLOWING   the map goes to each change  \xc2\xb7  f to stop");
        f32 ts = U(v, 12), tw = g->text_width(g->ctx, Font_Bold, ts, t), pad = U(v, 12);
        Gfx_Round(g, chip_x, y + U(v, 4), tw + pad * 2, U(v, 28), U(v, 14), k == 0 ? v->pal.out : v->pal.in);
        g->text(g->ctx, Font_Bold, ts, chip_x + pad, y + U(v, 23), t, v->pal.panel, 0);
        chip_x += tw + pad * 2 + U(v, 8);
    }
}

/* an edge type a layer brought is shown with the layers, not among the code's own */
internal b32 type_is_layer(View *v, u32 t) {
    for (u32 k = 0; k < v->layer_count; k++) if (v->layers[k].drawing == Draw_Lines && Str8Match(v->types[t], layer_name(v, k))) return b_true;
    return b_false;
}

internal String8 type_about(String8 t) {
    if (Str8Match(t, Str8Lit("call")))     return Str8Lit("A function calls another.");
    if (Str8Match(t, Str8Lit("use")))      return Str8Lit("A name is mentioned: a type, a constant, a variable.");
    if (Str8Match(t, Str8Lit("import")))   return Str8Lit("A file includes or imports another.");
    if (Str8Match(t, Str8Lit("declare")))  return Str8Lit("A header says something exists that is defined elsewhere.");
    if (Str8Match(t, Str8Lit("cochange"))) return Str8Lit("Files that were changed in the same commits.");
    return Str8(0, 0);
}

/* a word on what a row is, beside the panel, while the pointer is on the row */
internal void draw_tip(View *v, f32 right, f32 cy, String8 text) {
    if (!text.size) return;
    Gfx *g = v->g;
    f32 fs = U(v, 12.5f), pad = U(v, 10), room = U(v, 300), lh = U(v, 17);
    /* broken at spaces into lines no wider than the room */
    String8 lines[6]; u32 count = 0;
    String8 rest = text;
    f32 widest = 0;
    while (rest.size && count < ArrayCount(lines)) {
        usize cut = 0, best = 0;
        while (cut < rest.size) {
            usize next = cut;
            while (next < rest.size && rest.str[next] != ' ') next++;
            if (g->text_width(g->ctx, Font_Sans, fs, Str8Prefix(rest, next)) > room && best) break;
            best = next; cut = next + 1;
        }
        if (!best) best = rest.size;
        lines[count] = Str8Prefix(rest, best);
        widest = Max(widest, g->text_width(g->ctx, Font_Sans, fs, lines[count]));
        count++;
        rest = Str8Skip(rest, Min(rest.size, best + 1));
    }
    f32 w = widest + pad * 2, h = count * lh + pad * 1.4f;
    f32 x = right - w - U(v, 10), y = Clamp(U(v, 8), cy - h / 2, v->H - h - U(v, 8));
    Gfx_Round(g, x + 1, y + 3, w, h, U(v, 7), Rgba(0x000000, 0.10f));
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, 8), v->pal.panel_line);
    Gfx_Round(g, x, y, w, h, U(v, 7), v->pal.panel);
    for (u32 i = 0; i < count; i++) g->text(g->ctx, Font_Sans, fs, x + pad, y + pad * 0.7f + (i + 0.72f) * lh, lines[i], v->pal.ink, 0);
}

/* What the colours of the layer that is on mean, under the panel: made
 * from what its line in the table says, the same for every layer. */
internal void draw_legend(View *v, f32 x, f32 y, f32 w) {
    Gfx *g = v->g;
    u32 k = 0;
    while (k < v->layer_count && !v->layers[k].on) k++;
    if (k == v->layer_count) return;
    f32 pad = U(v, 12), fs = U(v, 12.5f), lh = U(v, 17), rh = U(v, 21);
    /* what it shows, broken to the width */
    String8 lines[5]; u32 count = 0;
    String8 rest = Str8(v->layers[k].about, v->layers[k].about_len);
    while (rest.size && count < ArrayCount(lines)) {
        usize cut = 0, best = 0;
        while (cut < rest.size) {
            usize next = cut;
            while (next < rest.size && rest.str[next] != ' ') next++;
            if (g->text_width(g->ctx, Font_Sans, fs, Str8Prefix(rest, next)) > w - pad * 2 && best) break;
            best = next; cut = next + 1;
        }
        if (!best) best = rest.size;
        lines[count++] = Str8Prefix(rest, best);
        rest = Str8Skip(rest, Min(rest.size, best + 1));
    }
    u8 d = v->layers[k].drawing;
    u32 rows = d == Draw_Kind ? Max(v->kind_count, 1u) : d == Draw_Tint ? 2 : d == Draw_Lines ? 4 : 1;
    f32 h = U(v, 30) + count * lh + (d == Draw_Tint ? U(v, 22) : 0) + rows * rh + U(v, 8);
    panel(v, x, y, w, h);
    f32 ty = y + U(v, 21);
    {
        u8 tb[80]; String8 ts;
        text_fit(v, Font_Bold, U(v, 13), layer_name(v, k), w - pad * 2, &ts, tb, sizeof(tb));
        g->text(g->ctx, Font_Bold, U(v, 13), x + pad, ty, ts, v->pal.ink, 0);
    }
    for (u32 i = 0; i < count; i++) { ty += lh; g->text(g->ctx, Font_Sans, fs, x + pad, ty, lines[i], v->pal.dim, 0); }
    ty += U(v, 10);
    u8 buf[120]; String8 shown;
    if (d == Draw_Tint) {
        /* the colours from the lowest to the highest, as they are painted */
        f32 bw = w - pad * 2, bh = U(v, 12);
        u32 steps = 24;
        g->rect(g->ctx, x + pad, ty, bw, bh, v->pal.file);
        for (u32 i = 0; i < steps; i++) {
            f32 t = (f32)i / (f32)(steps - 1);
            if (v->layers[k].style == 1) t = 1 - t;
            Color c = v->heat_style == 2 ? Fade(t < 0.5f ? v->pal.kinds[0] : v->pal.kinds[5], 0.08f + 0.55f * fabsf(t - 0.5f) * 2)
                                         : Fade(v->pal.heat, 0.05f + 0.62f * t * t);
            g->rect(g->ctx, x + pad + bw * i / steps, ty, bw / steps + 1, bh, c);
        }
        Gfx_Frame(g, x + pad, ty, bw, bh, 1, v->pal.panel_line);
        ty += U(v, 22);
        for (u32 end = 0; end < 2; end++) {
            char text[100];
            String8 word = end ? Str8(v->layers[k].high, v->layers[k].high_len) : Str8(v->layers[k].low, v->layers[k].low_len);
            int n = snprintf(text, sizeof(text), "%s  %.*s", end ? v->layers[k].hi : v->layers[k].lo, (int)Min(word.size, 60), (char*)word.str);
            f32 bs = U(v, 11), by = ty + (rh - bs) / 2 - U(v, 2);
            f32 t = end ? 1 : 0;
            if (v->layers[k].style == 1) t = 1 - t;
            g->rect(g->ctx, x + pad, by, bs, bs, v->pal.file);
            g->rect(g->ctx, x + pad, by, bs, bs, v->heat_style == 2 ? Fade(t < 0.5f ? v->pal.kinds[0] : v->pal.kinds[5], 0.63f) : Fade(v->pal.heat, 0.05f + 0.62f * t * t));
            Gfx_Frame(g, x + pad, by, bs, bs, 1, v->pal.panel_line);
            text_fit(v, Font_Sans, fs, Str8(text, n), w - pad * 2 - bs - U(v, 8), &shown, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, fs, x + pad + bs + U(v, 8), ty + rh * 0.55f, shown, v->pal.ink, 0);
            ty += rh;
        }
    } else if (d == Draw_Kind) {
        for (u32 q = 0; q < v->kind_count; q++) {
            f32 bs = U(v, 11), by = ty + (rh - bs) / 2 - U(v, 2);
            g->rect(g->ctx, x + pad, by, bs, bs, v->pal.file);
            g->rect(g->ctx, x + pad, by, bs, bs, Fade(v->pal.kinds[q % 8], 0.30f));
            Gfx_Frame(g, x + pad, by, bs, bs, 1, v->pal.panel_line);
            text_fit(v, Font_Sans, fs, Str8(v->kind_words[q], v->kind_lens[q]), w - pad * 2 - bs - U(v, 8), &shown, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, fs, x + pad + bs + U(v, 8), ty + rh * 0.55f, shown, v->pal.ink, 0);
            ty += rh;
        }
        if (!v->kind_count) g->text(g->ctx, Font_Sans, fs, x + pad, ty + rh * 0.55f, Str8Lit("nothing to show here"), v->pal.dim, 0);
    } else if (d == Draw_Mark) {
        f32 bs = U(v, 11), by = ty + (rh - bs) / 2 - U(v, 2);
        Gfx_Frame(g, x + pad, by, bs, bs, U(v, 2), v->pal.mark);
        char text[60];
        int n = snprintf(text, sizeof(text), "marked: %s", v->layers[k].range[0] ? v->layers[k].range : "0");
        text_fit(v, Font_Sans, fs, Str8(text, n), w - pad * 2 - bs - U(v, 8), &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs, x + pad + bs + U(v, 8), ty + rh * 0.55f, shown, v->pal.ink, 0);
    } else {
        Gfx_Curve(g, x + pad, ty + rh * 0.7f, x + pad + U(v, 30), ty - U(v, 2), x + pad + U(v, 60), ty + rh * 0.7f, U(v, 2.5f), v->pal.mark);
        Gfx_Disc(g, x + pad + U(v, 60), ty + rh * 0.7f, U(v, 3.5f), v->pal.mark);
        ty += rh + U(v, 4);
        g->text(g->ctx, Font_Sans, fs, x + pad, ty + lh * 0.3f, Str8Lit("Select a file: lines run"), v->pal.ink, 0);
        g->text(g->ctx, Font_Sans, fs, x + pad, ty + lh * 1.3f, Str8Lit("to the ones tied to it. The"), v->pal.ink, 0);
        g->text(g->ctx, Font_Sans, fs, x + pad, ty + lh * 2.3f, Str8Lit("code's lines are hidden."), v->pal.ink, 0);
    }
}

internal void draw_layers(View *v) {
    Gfx *g = v->g;
    u32 rows = 0, extra = v->layer_count;
    for (u32 t = 0; t < v->type_count; t++) if (!type_is_layer(v, t)) rows++;
    if (v->hub_count) rows++;
    if (!rows && !extra) return;
    f32 rh = U(v, 22), w = U(v, 196), head = U(v, 26);
    f32 h = head + (rows + extra) * rh + U(v, 8) + (extra && rows ? U(v, 9) : 0);
    f32 x = v->W - w - U(v, 12), y = U(v, 12);
    /* its title folds it away: only what is on stays named */
    if (v->panel_folded) {
        u32 on = 0;
        for (u32 k = 0; k < v->layer_count; k++) if (v->layers[k].on) on++;
        Unused(on);
        panel(v, x, y, w, head + U(v, 2));
        if (mouse_in(v, x, y, w, head)) g->rect(g->ctx, x, y, w, head + U(v, 2), v->pal.hover);
        g->text(g->ctx, Font_Sans, U(v, 12.5f), x + U(v, 12), y + head * 0.68f, Str8Lit("Lines and layers"), v->pal.dim, 0);
        g->text(g->ctx, Font_Sans, U(v, 12.5f), x + w - U(v, 22), y + head * 0.68f, Str8Lit("\xe2\x96\xb8"), v->pal.dim, 0);
        hot_add(v, x, y, w, head + U(v, 2), Hot_Fold, 0);
        draw_legend(v, x, y + head + U(v, 10), w);
        return;
    }
    panel(v, x, y, w, h);
    if (mouse_in(v, x, y, w, head)) g->rect(g->ctx, x, y, w, head, v->pal.hover);
    g->text(g->ctx, Font_Sans, U(v, 12.5f), x + U(v, 12), y + head * 0.68f, Str8Lit("Lines and layers"), v->pal.dim, 0);
    g->text(g->ctx, Font_Sans, U(v, 12.5f), x + w - U(v, 22), y + head * 0.68f, Str8Lit("\xe2\x96\xbe"), v->pal.dim, 0);
    hot_add(v, x, y, w, head, Hot_Fold, 0);
    y += head - U(v, 4);
    h -= head - U(v, 4);
    String8 tip = {0};
    f32 tip_y = 0;
    u32 row = 0;
    for (u32 i = 0; i <= v->type_count; i++) {
        /* the last row is not an edge type: the things everything uses */
        b32 hubs = i == v->type_count;
        if (hubs ? !v->hub_count : type_is_layer(v, i)) continue;
        b32 on = hubs ? v->show_hubs : v->type_on[i];
        f32 ry = y + U(v, 6) + row++ * rh, bs = U(v, 12);
        if (mouse_in(v, x, ry, w, rh)) {
            g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
            tip = hubs ? Str8Lit("Names used almost everywhere; hidden to keep the lines readable.") : type_about(v->types[i]);
            tip_y = ry + rh / 2;
        }
        f32 bx = x + U(v, 12), by = ry + (rh - bs) / 2;
        Gfx_Round(g, bx, by, bs, bs, U(v, 3), on ? v->pal.in : v->pal.panel_line);
        if (!on) Gfx_Round(g, bx + 1.5f, by + 1.5f, bs - 3, bs - 3, U(v, 2), v->pal.panel);
        char buf[64];
        String8 word = type_word(v->types[hubs ? 0 : i]);
        if (hubs) word = Str8(buf, snprintf(buf, sizeof(buf), "everyday names  %u", v->hub_count));
        g->text(g->ctx, Font_Sans, U(v, 13), bx + bs + U(v, 8), ry + rh * 0.68f, word, hubs ? v->pal.dim : v->pal.ink, 0);
        hot_add(v, x, ry, w, rh, Hot_Layer, i);
    }
    /* the layers, under a line: a box in the colour each paints with */
    f32 ly = y + U(v, 6) + rows * rh + (rows ? U(v, 9) : 0);
    if (extra && rows) g->rect(g->ctx, x + U(v, 12), ly - U(v, 5), w - U(v, 24), 1, v->pal.panel_line);
    for (u32 k = 0; k < v->layer_count; k++) {
        f32 ry = ly + k * rh, bs = U(v, 12);
        b32 on = v->layers[k].on;
        if (mouse_in(v, x, ry, w, rh)) {
            g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
            tip = Str8(v->layers[k].about, v->layers[k].about_len);
            tip_y = ry + rh / 2;
        }
        f32 bx = x + U(v, 12), by = ry + (rh - bs) / 2;
        Color c = v->layers[k].drawing == Draw_Tint ? v->pal.heat : v->layers[k].drawing == Draw_Mark ? v->pal.mark : v->pal.in;
        Gfx_Round(g, bx, by, bs, bs, bs / 2, on ? c : v->pal.panel_line);
        if (!on) Gfx_Round(g, bx + 1.5f, by + 1.5f, bs - 3, bs - 3, (bs - 3) / 2, v->pal.panel);
        f32 tx = bx + bs + U(v, 8);
        u8 nb[80]; String8 ns;
        text_fit(v, Font_Sans, U(v, 13), layer_name(v, k), x + w - tx - U(v, 10), &ns, nb, sizeof(nb));
        g->text(g->ctx, Font_Sans, U(v, 13), tx, ry + rh * 0.68f, ns, v->pal.ink, 0);
        hot_add(v, x, ry, w, rh, Hot_VLayer, k);
    }
    draw_tip(v, x, tip_y, tip);
    draw_legend(v, x, y + h + U(v, 8), w);
}

internal void draw_info(View *v) {
    Gfx *g = v->g;
    u32 i = v->sel != NONE ? v->sel : v->hover;
    if (i == NONE) return;
    Node *n = N(v, i);
    b32 sel = v->sel != NONE;
    f32 w = U(v, 340), pad = U(v, 12), rh = U(v, 22);
    u32 lists = sel ? (v->out_top_count ? v->out_top_count + 1 + (v->out_distinct > v->out_top_count) : 0)
                    + (v->in_top_count ? v->in_top_count + 1 + (v->in_distinct > v->in_top_count) : 0) : 0;
    f32 h = U(v, 74) + (n->label.size ? U(v, 40) : 0) + lists * rh + (lists ? U(v, 8) : 0);
    f32 x = U(v, 12), y = v->H - h - U(v, 12);
    if (y < U(v, 60)) { y = U(v, 60); h = v->H - y - U(v, 12); }
    panel(v, x, y, w, h);
    g->clip(g->ctx, x, y, w, h);
    char meta[160];
    u32 lines = n->line1 ? n->line1 - n->line0 + 1 : 0;
    int ml = snprintf(meta, sizeof(meta), "%.*s", (int)Min(n->kind.size, 40), (char*)n->kind.str);
    if (lines) ml += snprintf(meta + ml, sizeof(meta) - ml, "  ·  %u lines", lines);
    if (n->child_count) ml += snprintf(meta + ml, sizeof(meta) - ml, "  ·  %u inside", n->child_count);
    /* what the layers that are on say of it */
    for (u32 k = 0; k < v->layer_count && ml < (int)sizeof(meta) - 70; k++) {
        if (!v->layers[k].on) continue;
        String8 val = Idx_Attr(v->ix, i, layer_name(v, k));
        if (val.size) ml += snprintf(meta + ml, sizeof(meta) - ml, "  ·  %.*s %.*s", (int)v->layers[k].name_len, (char*)v->layers[k].name, (int)Min(val.size, 20), (char*)val.str);
    }
    f32 ty = y + U(v, 20);
    g->text(g->ctx, Font_Sans, U(v, 12), x + pad, ty, Str8(meta, ml), v->pal.dim, 0);
    u8 buf[512]; String8 shown;
    ty += U(v, 21);
    text_fit(v, Font_Bold, U(v, 15.5f), display_name(v, i), w - pad * 2, &shown, buf, sizeof(buf));
    g->text(g->ctx, Font_Bold, U(v, 15.5f), x + pad, ty, shown, v->pal.ink, 0);
    ty += U(v, 18);
    /* the id, cut from the left: its end says more */
    {
        String8 id = n->id;
        f32 fs = U(v, 11.5f), room = w - pad * 2;
        while (id.size > 4 && g->text_width(g->ctx, Font_Mono, fs, id) > room - fs) {
            id = Str8Skip(id, 1);
            while (id.size && (id.str[0] & 0xc0) == 0x80) id = Str8Skip(id, 1);
        }
        f32 at = x + pad;
        if (id.size < n->id.size) at += g->text(g->ctx, Font_Mono, fs, at, ty, Str8Lit("\xe2\x80\xa6"), v->pal.dim, 0);
        g->text(g->ctx, Font_Mono, fs, at, ty, id, v->pal.dim, 0);
    }
    ty += U(v, 10);
    if (n->label.size) {
        String8 rest = n->label;
        for (u32 line = 0; line < 2 && rest.size; line++) {
            usize cut = 0, best = 0;
            while (cut < rest.size) {
                usize next = cut;
                while (next < rest.size && rest.str[next] != ' ') next++;
                if (g->text_width(g->ctx, Font_Sans, U(v, 13), Str8Prefix(rest, next)) > w - pad * 2 && best) break;
                best = next; cut = next + 1;
            }
            ty += U(v, 18);
            text_fit(v, Font_Sans, U(v, 13), Str8Prefix(rest, best ? best : rest.size), w - pad * 2, &shown, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, U(v, 13), x + pad, ty, shown, v->pal.ink, 0);
            rest = Str8Skip(rest, Min(rest.size, best + 1));
        }
        ty += U(v, 4);
    }
    if (sel) {
        ty += U(v, 6);
        for (u32 side = 0; side < 2; side++) {
            Rel *top = side ? v->in_top : v->out_top;
            u32 count = side ? v->in_top_count : v->out_top_count, distinct = side ? v->in_distinct : v->out_distinct;
            if (!count) continue;
            char title[64];
            u32 lt = layer_lines_type(v);
            int tl = lt != NONE ? snprintf(title, sizeof(title), "%.*s  %u", (int)Min(v->types[lt].size, 40), (char*)v->types[lt].str, distinct)
                                : snprintf(title, sizeof(title), "%s  %u", v->reach ? (side ? "reached from" : "reaches") : (side ? "used by" : "depends on"), distinct);
            g->text(g->ctx, Font_Bold, U(v, 12), x + pad, ty + rh * 0.68f, Str8(title, tl), lt != NONE ? v->pal.mark : side ? v->pal.in : v->pal.out, 0);
            ty += rh;
            for (u32 k = 0; k < count; k++) {
                char note[200];
                String8 wh = where_of(v, top[k].node);
                int nl = top[k].count > 1 && !v->reach ? snprintf(note, sizeof(note), "%.*s  ×%u", (int)Min(wh.size, 150), (char*)wh.str, top[k].count)
                                          : snprintf(note, sizeof(note), "%.*s", (int)Min(wh.size, 150), (char*)wh.str);
                ty = row(v, x, ty, w, display_name(v, top[k].node), Str8(note, nl), Hot_Node, top[k].node, b_false);
            }
            if (distinct > count) {
                char more[64];
                int l = snprintf(more, sizeof(more), "… %u more", distinct - count);
                g->text(g->ctx, Font_Sans, U(v, 12), x + pad, ty + rh * 0.68f, Str8(more, l), v->pal.dim, 0);
                ty += rh;
            }
        }
    }
    g->unclip(g->ctx);
}

internal void mini_geo(View *v, f32 *x, f32 *y, f32 *w, f32 *h, f64 *k) {
    Box64 rb = v->box[v->ix->root];
    /* big enough to find a directory on, and never more than a quarter of the window */
    f32 sizes[2][2] = { { 340, 240 }, { 520, 370 } };
    u32 q = v->mini_size == 1 ? 1 : 0;
    f32 max_w = Min(U(v, sizes[q][0]), v->W * 0.45f), max_h = Min(U(v, sizes[q][1]), v->H * 0.5f);
    f64 sc = Min(max_w / rb.w, max_h / rb.h);
    *w = (f32)(rb.w * sc); *h = (f32)(rb.h * sc);
    *x = v->W - *w - U(v, 20); *y = v->H - *h - U(v, 44);
    *k = sc;
}

internal void draw_mini(View *v) {
    Gfx *g = v->g;
    if (v->W < U(v, 760) || v->H < U(v, 420)) return;
    f32 x, y, w, h; f64 k;
    mini_geo(v, &x, &y, &w, &h, &k);
    f32 pad = U(v, 6);
    /* a button in its corner: small, big, put away (then the button alone, where the corner was) */
    f32 bt = U(v, 20);
    if (v->mini_size == 2) {
        f32 tx = v->W - bt - U(v, 14), ty = v->H - bt - U(v, 38);
        panel(v, tx, ty, bt, bt);
        if (mouse_in(v, tx, ty, bt, bt)) g->rect(g->ctx, tx, ty, bt, bt, v->pal.hover);
        /* a little map: bring it back */
        Gfx_Frame(g, tx + bt * 0.22f, ty + bt * 0.28f, bt * 0.56f, bt * 0.44f, 1.5f, v->pal.dim);
        g->rect(g->ctx, tx + bt * 0.34f, ty + bt * 0.40f, bt * 0.18f, bt * 0.14f, v->pal.dim);
        hot_add(v, tx, ty, bt, bt, Hot_MiniSize, 0);
        return;
    }
    panel(v, x - pad, y - pad, w + pad * 2, h + pad * 2);
    hot_add(v, x - pad, y - pad, w + pad * 2, h + pad * 2, Hot_Mini, 0);
    Box64 rb = v->box[v->ix->root];
    Index *ix = v->ix;
    /* directories and files, two levels deep, enough to recognise the shape */
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        if (n->depth == 0 || n->depth > 3 || v->cls[i] == 2) continue;
        Box64 b = v->box[i];
        f32 bx = x + (f32)((b.x - rb.x) * k), by = y + (f32)((b.y - rb.y) * k), bw = (f32)(b.w * k), bh = (f32)(b.h * k);
        if (bw < 1.5f || bh < 1.5f) continue;
        g->rect(g->ctx, bx, by, bw, bh, Fade(v->pal.ink, v->cls[i] == 0 ? 0.07f : 0.13f));
        if ((v->mod[i] & 3) && v->cls[i] == 1) g->rect(g->ctx, bx, by, Max(bw, 2), Max(bh, 2), Fade(v->pal.glow, 0.55f));
        if (v->changed[i] > 0 && v->now - v->changed[i] < GLOW_SECONDS && v->cls[i] == 1)
            g->rect(g->ctx, bx, by, Max(bw, 2), Max(bh, 2), Fade(v->pal.glow, (f32)(1 - (v->now - v->changed[i]) / GLOW_SECONDS)));
    }
    if (v->sel != NONE) {
        Box64 b = v->box[v->sel];
        g->rect(g->ctx, x + (f32)((b.x - rb.x) * k) - 1, y + (f32)((b.y - rb.y) * k) - 1, Max(3, (f32)(b.w * k) + 2), Max(3, (f32)(b.h * k) + 2), v->pal.out);
    }
    /* the pins */
    for (u32 q = 0; q < v->pin_count; q++) {
        u32 at = Idx_Find(v->ix, Str8(v->pins[q].id, v->pins[q].id_len));
        if (at == NONE) continue;
        Box64 b = v->box[at];
        Gfx_Disc(g, x + (f32)((b.x + b.w / 2 - rb.x) * k), y + (f32)((b.y + b.h / 2 - rb.y) * k), U(v, 3), v->pal.kinds[5]);
    }
    /* what the window shows */
    f64 vx0 = (0 - v->ox) / v->s, vy0 = (0 - v->oy) / v->s, vx1 = (v->W - v->ox) / v->s, vy1 = (v->H - v->oy) / v->s;
    f32 fx0 = Clamp(x, x + (f32)((vx0 - rb.x) * k), x + w), fx1 = Clamp(x, x + (f32)((vx1 - rb.x) * k), x + w);
    f32 fy0 = Clamp(y, y + (f32)((vy0 - rb.y) * k), y + h), fy1 = Clamp(y, y + (f32)((vy1 - rb.y) * k), y + h);
    if (fx1 - fx0 < 3) fx1 = fx0 + 3;
    if (fy1 - fy0 < 3) fy1 = fy0 + 3;
    g->rect(g->ctx, fx0, fy0, fx1 - fx0, fy1 - fy0, Fade(v->pal.in, 0.16f));
    Gfx_Frame(g, fx0, fy0, fx1 - fx0, fy1 - fy0, Max(1, U(v, 1.5f)), v->pal.in);
    /* the button, over the map's top right corner: bigger when small, away when big */
    {
        f32 tx = x + w - bt, ty = y;
        b32 over = mouse_in(v, tx, ty, bt, bt);
        g->rect(g->ctx, tx, ty, bt, bt, Fade(v->pal.panel, over ? 1.0f : 0.82f));
        Gfx_Frame(g, tx, ty, bt, bt, 1, v->pal.panel_line);
        Color ink = over ? v->pal.ink : v->pal.dim;
        if (v->mini_size == 0) {
            /* two corners pulling apart: make it big */
            f32 m = bt * 0.26f, t = 1.5f, a2 = bt * 0.26f;
            g->rect(g->ctx, tx + bt - m - a2, ty + m, a2, t, ink); g->rect(g->ctx, tx + bt - m - t, ty + m, t, a2, ink);
            g->rect(g->ctx, tx + m, ty + bt - m - t, a2, t, ink);  g->rect(g->ctx, tx + m, ty + bt - m - a2, t, a2, ink);
        } else {
            /* a bar at the bottom: put it away */
            g->rect(g->ctx, tx + bt * 0.26f, ty + bt * 0.66f, bt * 0.48f, 2, ink);
        }
        hot_add(v, tx, ty, bt, bt, Hot_MiniSize, 0);
    }
}

internal char const *help_lines[] = {
    "drag  \xc2\xb7  wheel", "move, zoom",
    "click", "select",
    "click a line", "go to its other end",
    "double-click", "go there",
    "right click", "menu: copy, open, rename\xe2\x80\xa6",
    "Shift+click", "pick a second place",
    "/", "search",
    "[   ]", "back, forward",
    "h", "where you have been",
    "p   P", "pin the selection, list the pins",
    "0", "whole map",
    "e", "open in editor",
    "w", "way between two picked places",
    "a", "follow lines all the way",
    "c", "next changed place",
    "f", "follow changes",
    "g", "how fine to cut",
    "G", "group big files and folders",
    "m", "move mode (drag into another place)",
    "r   n   Delete", "rename, new file, remove",
    "u", "undo",
    "l", "label",
    "x", "export as a page",
    ",", "settings",
    "t", "light / dark",
    "Esc   q", "clear, quit",
};

internal void draw_help(View *v) {
    Gfx *g = v->g;
    u32 n = ArrayCount(help_lines) / 2;
    f32 rh = U(v, 24), w = U(v, 200), h = n * rh + U(v, 28);
    /* as wide as its longest line */
    for (u32 i = 0; i < n; i++) w = Max(w, U(v, 190) + g->text_width(g->ctx, Font_Sans, U(v, 13), Str8C(help_lines[i*2+1])));
    f32 x = (v->W - w) / 2, y = (v->H - h) / 2;
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    panel(v, x, y, w, h);
    for (u32 i = 0; i < n; i++) {
        f32 ry = y + U(v, 14) + i * rh;
        g->text(g->ctx, Font_Bold, U(v, 13), x + U(v, 20), ry + rh * 0.68f, Str8C(help_lines[i*2]), v->pal.ink, 0);
        g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 170), ry + rh * 0.68f, Str8C(help_lines[i*2+1]), v->pal.dim, 0);
    }
}

/* ---- the log of changes, while following ---- */

/* Under the search box: what changed and how long ago, the newest at the
 * bottom, older lines fading as they rise. A click goes there. */
internal void draw_feed(View *v) {
    Gfx *g = v->g;
    v->feed_w = 0;
    if (!v->follow || v->searching) return;
    f32 rh = U(v, 22), w = U(v, 340), x = U(v, 12), y = U(v, 58);
    u32 room = (u32)Max(3, Min(12.0f, (v->H * 0.42f) / rh));
    u32 shown = Min(v->feed_count, room);
    if (v->feed_up + shown > v->feed_count) v->feed_up = v->feed_count - shown;
    f32 h = Max(shown, 1u) * rh + U(v, 36);
    panel(v, x, y, w, h);
    v->feed_x = x; v->feed_y = y; v->feed_w = w; v->feed_h = h;
    g->text(g->ctx, Font_Bold, U(v, 11.5f), x + U(v, 12), y + U(v, 19), Str8Lit("CHANGES"), v->pal.in, 0);
    if (!shown) { g->text(g->ctx, Font_Sans, U(v, 12.5f), x + U(v, 12), y + U(v, 26) + rh * 0.68f, Str8Lit("waiting for the first one\xe2\x80\xa6"), v->pal.dim, 0); return; }
    /* how many there are, and how far back this is */
    {
        char note[64];
        int n = v->feed_up ? snprintf(note, sizeof(note), "%u newer below  \xe2\x86\x93", v->feed_up)
              : v->feed_count > shown ? snprintf(note, sizeof(note), "%u  \xc2\xb7  wheel for earlier", v->feed_count) : 0;
        if (n) {
            f32 nw = g->text_width(g->ctx, Font_Sans, U(v, 11.5f), Str8(note, n));
            g->text(g->ctx, Font_Sans, U(v, 11.5f), x + w - nw - U(v, 12), y + U(v, 19), Str8(note, n), v->feed_up ? v->pal.out : v->pal.dim, 0);
        }
    }
    f32 ry = y + U(v, 26);
    u32 end = v->feed_count - v->feed_up;
    for (u32 q = end - shown; q < end; q++) {
        f64 age = v->now - v->feed[q].at;
        char when[24];
        if (age < 5) snprintf(when, sizeof(when), "now");
        else if (age < 90) snprintf(when, sizeof(when), "%ds", (int)age);
        else if (age < 5400) snprintf(when, sizeof(when), "%dm", (int)(age / 60));
        else snprintf(when, sizeof(when), "%dh", (int)(age / 3600));
        if (mouse_in(v, x, ry, w, rh)) g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
        /* just arrived: lit, then it settles */
        if (age < GLOW_SECONDS) g->rect(g->ctx, x, ry, U(v, 3), rh, Fade(v->pal.glow, (f32)(1 - age / GLOW_SECONDS)));
        f32 fs = U(v, 12.5f);
        g->text(g->ctx, Font_Mono, U(v, 11), x + U(v, 12), ry + rh * 0.68f, Str8C(when), v->pal.dim, 0);
        f32 tx = x + U(v, 48);
        u8 buf[160]; String8 cut;
        if (v->feed[q].fresh) tx += g->text(g->ctx, Font_Bold, U(v, 11), tx, ry + rh * 0.68f, Str8Lit("new "), v->pal.out, 0);
        f32 used = text_fit(v, Font_Bold, fs, Str8(v->feed[q].name, v->feed[q].name_len), x + w - tx - U(v, 12), &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Bold, fs, tx, ry + rh * 0.68f, cut, v->pal.ink, 0);
        f32 left = x + w - tx - used - U(v, 20);
        if (left > U(v, 30) && v->feed[q].where_len) {
            text_fit(v, Font_Sans, fs * 0.94f, Str8(v->feed[q].where, v->feed[q].where_len), left, &cut, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, fs * 0.94f, tx + used + U(v, 8), ry + rh * 0.68f, cut, v->pal.dim, 0);
        }
        hot_add(v, x, ry, w, rh, Hot_Feed, q);
        ry += rh;
    }
    /* where this is in all of it */
    if (v->feed_count > shown) {
        f32 track = shown * rh, bar = Max(U(v, 14), track * shown / v->feed_count);
        f32 top = y + U(v, 26) + (track - bar) * (f32)(end - shown) / (f32)(v->feed_count - shown);
        g->rect(g->ctx, x + w - U(v, 5), top, U(v, 3), bar, Fade(v->pal.dim, 0.55f));
    }
}

/* ---- pins ---- */

internal u32 pin_find(View *v, u32 node) {
    String8 id = N(v, node)->id;
    for (u32 k = 0; k < v->pin_count; k++) if (Str8Match(Str8(v->pins[k].id, v->pins[k].id_len), id)) return k;
    return NONE;
}

/* all of them, for the application to keep with the project */
internal void pins_changed(View *v) {
    ArenaTemp scratch = ScratchGet(0, 0);
    Out o = { scratch.arena };
    u8 *start = scratch.arena->base + scratch.arena->pos;
    for (u32 k = 0; k < v->pin_count; k++) {
        OutStr(&o, Str8(v->pins[k].id, v->pins[k].id_len)); OutStr(&o, Str8Lit("\t"));
        OutStr(&o, Str8(v->pins[k].note, v->pins[k].note_len)); OutStr(&o, Str8Lit("\n"));
    }
    String8 text = Str8(start, (usize)(scratch.arena->base + scratch.arena->pos - start));
    command(v, VCmd_Pins, Str8(0, 0), 0, Str8Prefix(text, Min(text.size, 16000)));
    ScratchRelease(scratch);
}

internal void pin_set(View *v, u32 node, String8 note, b32 keep_note) {
    u32 k = pin_find(v, node);
    if (k == NONE) {
        if (v->pin_count == ArrayCount(v->pins)) { View_Toast(v, Str8Lit("that is as many pins as there are"), v->now); return; }
        String8 id = N(v, node)->id;
        if (id.size > sizeof(v->pins[0].id)) return;
        k = v->pin_count++;
        MemCopy(v->pins[k].id, id.str, id.size); v->pins[k].id_len = (u32)id.size;
        v->pins[k].note_len = 0;
    }
    if (!keep_note) {
        v->pins[k].note_len = (u32)Min(note.size, sizeof(v->pins[k].note));
        MemCopy(v->pins[k].note, note.str, v->pins[k].note_len);
    }
    pins_changed(v);
}

internal void pin_remove(View *v, u32 k) {
    if (k >= v->pin_count) return;
    for (u32 i = k; i + 1 < v->pin_count; i++) v->pins[i] = v->pins[i + 1];
    v->pin_count--;
    pins_changed(v);
}

/* p: the selection gets a pin, or loses the one it has */
internal void pin_toggle(View *v, u32 node) {
    if (node == NONE) { View_Toast(v, Str8Lit("select a place to pin"), v->now); return; }
    u32 k = pin_find(v, node);
    if (k != NONE) { pin_remove(v, k); View_Toast(v, Str8Lit("unpinned"), v->now); }
    else { pin_set(v, node, Str8(0, 0), b_false); View_Toast(v, Str8Lit("pinned  \xc2\xb7  P lists the pins"), v->now); }
}

internal void pin_note(View *v, u32 node) {
    if (node == NONE) return;
    u32 k = pin_find(v, node);
    v->prompt_node = node;
    v->searching = b_true; v->prompt = Prompt_Note; v->hit_count = 0;
    v->query_len = k != NONE ? Min(v->pins[k].note_len, (u32)sizeof(v->query) - 1) : 0;
    if (v->query_len) MemCopy(v->query, v->pins[k].note, v->query_len);
}

void View_SetPins(View *v, String8 pins) {
    v->pin_count = 0;
    while (pins.size && v->pin_count < ArrayCount(v->pins)) {
        String8 line = Str8Eat(&pins, '\n');
        String8 id = Str8Eat(&line, '\t');
        if (!id.size || id.size > sizeof(v->pins[0].id)) continue;
        u32 k = v->pin_count++;
        MemCopy(v->pins[k].id, id.str, id.size); v->pins[k].id_len = (u32)id.size;
        v->pins[k].note_len = (u32)Min(line.size, sizeof(v->pins[k].note));
        MemCopy(v->pins[k].note, line.str, v->pins[k].note_len);
    }
}

u32 View_PinCount(View *v) { return v->pin_count; }

/* A pin stands on its place at any zoom: on the place itself, or on what
 * holds it while that is closed. Its note is beside it when there is one. */
internal void draw_pins(View *v) {
    Gfx *g = v->g;
    Color c = v->pal.kinds[5];
    for (u32 k = 0; k < v->pin_count; k++) {
        u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
        if (at == NONE) continue;
        u32 r = rep(v, at);
        Box64 b = cur_box(v, r);
        f32 x = (f32)((b.x + b.w) * v->s + v->ox), y = (f32)(b.y * v->s + v->oy);
        if (x < -40 || y < -40 || x > v->W + 40 || y > v->H + 40) continue;
        /* a head and a point, standing on the top right corner */
        f32 rr = U(v, 7), px = x - Min(rr * 1.4f, (f32)(b.w * v->s) / 2), py = y - rr * 0.4f;
        f32 thick = U(v, 2.5f);
        Gfx_Curve(g, px, py, px, py + rr, px, py + rr * 2.2f, thick, c);
        Gfx_Disc(g, px, py - rr * 0.2f, rr, c);
        Gfx_Disc(g, px, py - rr * 0.2f, rr * 0.38f, v->pal.panel);
        b32 over = mouse_in(v, px - rr * 1.4f, py - rr * 1.4f, rr * 2.8f, rr * 3.6f);
        hot_add(v, px - rr * 1.4f, py - rr * 1.4f, rr * 2.8f, rr * 3.6f, Hot_Pin, k);
        /* the note, or under the pointer the name of what is pinned */
        String8 text = Str8(v->pins[k].note, v->pins[k].note_len);
        if (!text.size && (over || r != at)) text = display_name(v, at);
        if (text.size && (over || v->pins[k].note_len)) {
            f32 fs = U(v, 11.5f);
            u8 buf[140]; String8 shown;
            f32 tw = text_fit(v, Font_Bold, fs, text, U(v, 220), &shown, buf, sizeof(buf));
            f32 lx = px + rr * 1.5f, ly = py - rr * 0.2f;
            Gfx_Round(g, lx, ly - fs * 0.8f, tw + fs, fs * 1.6f, fs * 0.4f, Fade(v->pal.panel, 0.94f));
            g->text(g->ctx, Font_Bold, fs, lx + fs * 0.5f, ly + fs * 0.36f, shown, c, 0);
        }
    }
}

/* ---- the lists (pins, where you have been): typing narrows them ---- */

internal i32 fuzzy(String8 q, String8 s);

/* how well what was typed is found in a row's words; below zero: not at all */
internal i32 list_score(View *v, String8 a, String8 b) {
    if (!v->list_len) return 0;
    u8 q[64], text[400];
    for (u32 i = 0; i < v->list_len; i++) { u8 c = v->list_query[i]; q[i] = c >= 'A' && c <= 'Z' ? c + 32 : c; }
    usize n = Min(a.size, 250);
    MemCopy(text, a.str, n);
    text[n++] = ' ';
    usize m = Min(b.size, sizeof(text) - n);
    MemCopy(text + n, b.str, m);
    return fuzzy(Str8(q, v->list_len), Str8(text, n + m));
}

/* the rows of an open list that what was typed leaves, the best first: indices of pins, or of history places */
internal u32 list_rows(View *v, u32 *rows, u32 cap) {
    u32 count = 0;
    i32 scores[64];
    if (cap > 64) cap = 64;
    if (v->pins_open) {
        for (u32 k = 0; k < v->pin_count; k++) {
            u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
            String8 name = at != NONE ? display_name(v, at) : Str8(v->pins[k].id, v->pins[k].id_len);
            i32 sc = list_score(v, name, Str8(v->pins[k].note, v->pins[k].note_len));
            if (sc < 0) continue;
            u32 pos = count;
            while (v->list_len && pos > 0 && scores[pos-1] < sc) pos--;
            if (pos >= cap) continue;
            for (u32 j = Min(count, cap - 1); j > pos; j--) { rows[j] = rows[j-1]; scores[j] = scores[j-1]; }
            rows[pos] = k; scores[pos] = sc;
            if (count < cap) count++;
        }
    } else if (v->hist_open) {
        String8 last = {0};
        for (u32 i = v->hist_count; i-- > 0;) {
            if (!v->hist[i].sel.size || Str8Match(last, v->hist[i].sel)) continue;     /* the same place twice in a row is one row */
            u32 at = Idx_Find(v->ix, v->hist[i].sel);
            if (at == NONE) continue;
            last = v->hist[i].sel;
            i32 sc = list_score(v, display_name(v, at), where_of(v, at));
            if (sc < 0) continue;
            u32 pos = count;
            while (v->list_len && pos > 0 && scores[pos-1] < sc) pos--;
            if (pos >= cap) continue;
            for (u32 j = Min(count, cap - 1); j > pos; j--) { rows[j] = rows[j-1]; scores[j] = scores[j-1]; }
            rows[pos] = i; scores[pos] = sc;
            if (count < cap) count++;
        }
    }
    return count;
}

internal void list_open(View *v, b32 pins) {
    v->pins_open = pins; v->hist_open = !pins;
    v->list_len = 0; v->list_at = 0;
}

/* the row Enter takes (or the one clicked): go there */
internal void list_take(View *v, u32 row) {
    b32 pins = v->pins_open;
    v->pins_open = v->hist_open = b_false;
    if (pins) {
        u32 at = row < v->pin_count ? Idx_Find(v->ix, Str8(v->pins[row].id, v->pins[row].id_len)) : NONE;
        if (at != NONE) go_to(v, at, b_true);
    } else history_jump(v, row);
}

internal void draw_list(View *v) {
    Gfx *g = v->g;
    b32 pins = v->pins_open;
    u32 rows[24];
    u32 count = list_rows(v, rows, ArrayCount(rows));
    if (v->list_at >= count) v->list_at = count ? count - 1 : 0;
    f32 rh = U(v, 24), w = U(v, 460), h = Max(count, 1u) * rh + U(v, 96);
    f32 x = (v->W - w) / 2, y = Max(U(v, 60), (v->H - h) / 2);
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    panel(v, x, y, w, h);
    g->text(g->ctx, Font_Bold, U(v, 14), x + U(v, 16), y + U(v, 26), pins ? Str8Lit("Pins") : Str8Lit("Where you have been"), v->pal.ink, 0);
    /* what is typed */
    f32 qy = y + U(v, 36), qh = U(v, 26);
    Gfx_Round(g, x + U(v, 12), qy, w - U(v, 24), qh, U(v, 5), v->pal.hover);
    f32 tx = x + U(v, 24);
    if (v->list_len) tx += g->text(g->ctx, Font_Sans, U(v, 13), tx, qy + qh * 0.68f, Str8(v->list_query, v->list_len), v->pal.ink, 0);
    else g->text(g->ctx, Font_Sans, U(v, 13), tx, qy + qh * 0.68f, Str8Lit("type to narrow"), v->pal.dim, 0);
    if (fmod(v->now, 1.0) < 0.55) g->rect(g->ctx, tx + 1, qy + qh * 0.22f, Max(1, U(v, 1.5f)), qh * 0.56f, v->pal.ink);
    f32 ry = qy + qh + U(v, 6);
    if (!count) {
        String8 none = v->list_len ? Str8Lit("nothing like that") : pins ? Str8Lit("none yet: select a place and press p") : Str8Lit("nowhere yet: select a place, go to another");
        g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 24), ry + rh * 0.68f, none, v->pal.dim, 0);
    }
    /* the rows stand under the box: their words begin where its words do, and they end where it ends */
    f32 rx = x + U(v, 12), rw = w - U(v, 24);
    for (u32 q = 0; q < count; q++) {
        u32 k = rows[q];
        b32 on = q == v->list_at;
        f32 del = pins ? U(v, 26) : 0;
        if (pins) {
            u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
            String8 note = Str8(v->pins[k].note, v->pins[k].note_len);
            if (at == NONE) row(v, rx, ry, rw - del, Str8(v->pins[k].id, v->pins[k].id_len), Str8Lit("gone"), Hot_Pin, k, on);
            else row(v, rx, ry, rw - del, display_name(v, at), note.size ? note : where_of(v, at), Hot_Pin, k, on);
            /* take the pin away */
            f32 dx = rx + rw - del;
            b32 over = mouse_in(v, dx, ry, del, U(v, 22));
            if (on || over) g->rect(g->ctx, dx, ry, del, U(v, 22), v->pal.hover);
            f32 xw = g->text_width(g->ctx, Font_Sans, U(v, 14), Str8Lit("\xc3\x97"));
            g->text(g->ctx, Font_Sans, U(v, 14), dx + (del - xw) / 2, ry + U(v, 22) * 0.70f, Str8Lit("\xc3\x97"), over ? v->pal.kinds[5] : v->pal.dim, 0);
            hot_add(v, dx, ry, del, U(v, 22), Hot_PinDel, k);
        } else {
            u32 at = Idx_Find(v->ix, v->hist[k].sel);
            b32 here = k == v->hist_at || (v->hist_at == v->hist_count && at == v->sel);
            if (here) g->rect(g->ctx, rx, ry, U(v, 3), U(v, 22), v->pal.in);
            row(v, rx, ry, rw, display_name(v, at), where_of(v, at), Hot_Hist, k, on);
        }
        ry += rh;
    }
    g->text(g->ctx, Font_Sans, U(v, 12), x + U(v, 16), y + h - U(v, 12),
            pins ? Str8Lit("Enter or click: go there  \xc2\xb7  Delete or \xc3\x97: take the pin away  \xc2\xb7  Esc")
                 : Str8Lit("Enter or click: go there  \xc2\xb7  Esc"), v->pal.dim, 0);
}

/* a click on a row: one of a few values takes its next; one that is typed opens the box with what it is now */
internal void pick_setting(View *v, u32 k) {
    if (k >= v->setting_count) return;
    String8 key = Str8(v->settings[k].key, v->settings[k].key_len);
    if (!v->settings[k].text) { command(v, VCmd_Setting, key, 0, Str8(0, 0)); return; }
    v->setting_at = k;
    v->searching = b_true; v->prompt = Prompt_Setting;
    v->query_len = Min(v->settings[k].value_len, (u32)sizeof(v->query) - 1);
    MemCopy(v->query, v->settings[k].value, v->query_len);
    v->hit_count = 0;
}

internal void draw_settings(View *v) {
    Gfx *g = v->g;
    f32 rh = U(v, 30), w = U(v, 640), h = v->setting_count * rh + U(v, 78);
    f32 x = (v->W - w) / 2, y = Max(U(v, 60), (v->H - h) / 2);
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    panel(v, x, y, w, h);
    g->text(g->ctx, Font_Bold, U(v, 14), x + U(v, 18), y + U(v, 28), Str8Lit("Settings"), v->pal.ink, 0);
    for (u32 i = 0; i < v->setting_count; i++) {
        f32 ry = y + U(v, 44) + i * rh;
        if (mouse_in(v, x, ry, w, rh)) g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
        String8 val = Str8(v->settings[i].value, v->settings[i].value_len);
        g->text(g->ctx, Font_Bold, U(v, 13), x + U(v, 18), ry + rh * 0.66f, Str8(v->settings[i].key, v->settings[i].key_len), v->pal.ink, 0);
        u8 buf[260]; String8 shown;
        f32 used = text_fit(v, Font_Mono, U(v, 12.5f), val.size ? val : Str8Lit("\xe2\x80\x94"), U(v, 230), &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Mono, U(v, 12.5f), x + U(v, 90), ry + rh * 0.66f, shown, val.size ? v->pal.link : v->pal.dim, 0);
        f32 hx = x + U(v, 90) + Max(used + U(v, 14), U(v, 120));
        text_fit(v, Font_Sans, U(v, 12.5f), Str8(v->settings[i].hint, v->settings[i].hint_len), x + w - hx - U(v, 14), &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, U(v, 12.5f), hx, ry + rh * 0.66f, shown, v->pal.dim, 0);
        hot_add(v, x, ry, w, rh, Hot_Setting, i);
    }
    g->text(g->ctx, Font_Sans, U(v, 12), x + U(v, 18), y + h - U(v, 14),
            Str8Lit("click to change  \xc2\xb7  an empty value: what lopan does by itself  \xc2\xb7  Esc to close"), v->pal.dim, 0);
}

/* ---- the menu of a right click ---- */

enum { Act_None, Act_CopyPos, Act_CopyId, Act_CopyCode, Act_CopyName, Act_Edit, Act_GoTo, Act_Reach, Act_Way, Act_Rename, Act_NewFile,
       Act_Remove, Act_Move, Act_LinkEnd, Act_Whole, Act_Search, Act_Settings, Act_Export, Act_Afresh, Act_Help, Act_Grain, Act_Rescan, Act_History, Act_Pin, Act_PinNote, Act_Pins };

internal void menu_add(View *v, u8 act, char const *fmt, ...) {
    if (v->menu_count == ArrayCount(v->menu)) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf((char*)v->menu[v->menu_count].label, sizeof(v->menu[0].label), fmt, ap);
    va_end(ap);
    v->menu[v->menu_count].label_len = (u32)Min(n, (int)sizeof(v->menu[0].label) - 1);
    v->menu[v->menu_count].act = act;
    v->menu[v->menu_count].rule = b_false;
    v->menu_count++;
}
internal void menu_rule(View *v) { if (v->menu_count) v->menu[v->menu_count - 1].rule = b_true; }

/* What is offered goes by what is under the pointer: a line of the
 * selection, a place (with what the layers that are on say of it, to
 * read), or the map itself. */
internal void menu_open_at(View *v, f32 x, f32 y) {
    v->menu_count = 0; v->menu_open = b_true; v->menu_x = x; v->menu_y = y;
    v->menu_node = NONE;
    Link *l = v->sel != NONE && v->way_count < 2 ? link_at(v, x, y) : 0;
    if (l) {
        v->menu_link = *l;
        v->menu_node = l->node;
        String8 name = display_name(v, l->node);
        menu_add(v, Act_LinkEnd, "Go to %.*s", (int)Min(name.size, 40), (char*)name.str);
        menu_add(v, Act_Way, "The way from the selection to it");
        menu_add(v, Act_CopyPos, "Copy where it is  (file:line)");
        return;
    }
    u32 at = node_at(v, x, y);
    if (at != NONE && at != v->ix->root) {
        v->menu_node = at;
        Node *n = N(v, at);
        b32 in_file = v->file_of[at] != NONE;
        String8 name = display_name(v, at);
        menu_add(v, Act_None, "%.*s", (int)Min(name.size, 60), (char*)name.str);
        /* what the layers say of it, to read */
        for (u32 k = 0; k < v->layer_count; k++) {
            if (!v->layers[k].ran) continue;
            String8 val = Idx_Attr(v->ix, at, layer_name(v, k));
            if (val.size) menu_add(v, Act_None, "%.*s  %.*s", (int)v->layers[k].name_len, (char*)v->layers[k].name, (int)Min(val.size, 30), (char*)val.str);
        }
        menu_rule(v);
        menu_add(v, Act_GoTo, "Go there");
        if (in_file) menu_add(v, Act_Edit, "Open in the editor");
        if (v->sel != NONE && v->sel != at && !inside(v, at, v->sel) && !inside(v, v->sel, at)) menu_add(v, Act_Way, "The way from the selection to here");
        menu_add(v, Act_Reach, "All it reaches, and all that reaches it");
        menu_rule(v);
        menu_add(v, Act_CopyPos, in_file && v->file_of[at] != at ? "Copy where it is  (file:line)" : "Copy its path");
        if (n->name.size) menu_add(v, Act_CopyName, "Copy its name");
        if (in_file && n->line1) menu_add(v, Act_CopyCode, "Copy its text  (%u line%s)", n->line1 - n->line0 + 1, n->line1 == n->line0 ? "" : "s");
        menu_add(v, Act_CopyId, "Copy its id");
        menu_rule(v);
        menu_add(v, Act_Pin, pin_find(v, at) != NONE ? "Unpin it" : "Pin it");
        menu_add(v, Act_PinNote, pin_find(v, at) != NONE ? "Its note\xe2\x80\xa6" : "Pin it with a note\xe2\x80\xa6");
        menu_rule(v);
        if (n->name.size) menu_add(v, Act_Rename, "Rename\xe2\x80\xa6");
        menu_add(v, Act_Move, "Move it  (then drag)");
        menu_add(v, Act_NewFile, "New file here\xe2\x80\xa6");
        menu_add(v, Act_Remove, "Remove");
        return;
    }
    menu_add(v, Act_Whole, "The whole map");
    menu_add(v, Act_Search, "Search\xe2\x80\xa6");
    menu_add(v, Act_History, "Where you have been\xe2\x80\xa6");
    menu_add(v, Act_Pins, "Pins\xe2\x80\xa6");
    menu_rule(v);
    menu_add(v, Act_Grain, "How fine to cut\xe2\x80\xa6");
    menu_add(v, Act_Afresh, "Lay the map out afresh");
    menu_add(v, Act_Rescan, "Look at the disk again");
    menu_rule(v);
    menu_add(v, Act_Export, "Export as a page");
    menu_add(v, Act_Settings, "Settings\xe2\x80\xa6");
    menu_add(v, Act_Help, "The keys");
}

/* path:line of a node (its file's path, the line it starts at), or the path of a file or directory */
internal String8 node_position(View *v, u32 at, u8 *buf, usize size) {
    u32 f = v->file_of[at];
    if (f == NONE || f == at || !N(v, at)->line0) return N(v, f == NONE ? at : f)->id;
    int n = snprintf((char*)buf, size, "%.*s:%u", (int)Min(N(v, f)->id.size, size - 16), (char*)N(v, f)->id.str, N(v, at)->line0);
    return Str8(buf, n);
}

internal void show_way(View *v);
internal void start_rename(View *v);
internal void edit_selection(View *v);
internal void op_send(View *v, char const *verb, u32 node, String8 a, String8 b, b32 has_pos, f64 x, f64 y);

internal void menu_do(View *v, u32 k) {
    v->menu_open = b_false;
    if (k >= v->menu_count) return;
    u32 at = v->menu_node;
    u8 buf[1200];
    switch (v->menu[k].act) {
    case Act_CopyPos:  if (at != NONE) { command(v, VCmd_Copy, Str8(0, 0), 0, node_position(v, at, buf, sizeof(buf))); View_Toast(v, Str8Lit("copied where it is"), v->now); } break;
    case Act_CopyId:   if (at != NONE) { command(v, VCmd_Copy, Str8(0, 0), 0, N(v, at)->id); View_Toast(v, Str8Lit("copied its id"), v->now); } break;
    case Act_CopyName: if (at != NONE) { command(v, VCmd_Copy, Str8(0, 0), 0, N(v, at)->name); View_Toast(v, Str8Lit("copied its name"), v->now); } break;
    case Act_CopyCode: {
        if (at == NONE) break;
        FileText *ft = file_text(v, v->file_of[at]);
        if (!ft) { View_Toast(v, Str8Lit("its text is not at hand"), v->now); break; }
        ArenaTemp scratch = ScratchGet(0, 0);
        Out o = { scratch.arena };
        u8 *start = scratch.arena->base + scratch.arena->pos;
        for (u32 li = N(v, at)->line0; li <= N(v, at)->line1; li++) { OutStr(&o, file_line(ft, li - 1)); OutStr(&o, Str8Lit("\n")); }
        String8 text = Str8(start, (usize)(scratch.arena->base + scratch.arena->pos - start));
        b32 cut = text.size > 16000;
        command(v, VCmd_Copy, Str8(0, 0), 0, cut ? Str8Prefix(text, 16000) : text);
        View_Toast(v, cut ? Str8Lit("copied its beginning (it is long)") : Str8Lit("copied its text"), v->now);
        ScratchRelease(scratch);
    } break;
    case Act_Edit:     if (at != NONE) { u32 f = v->file_of[at]; if (f != NONE) command(v, VCmd_Edit, N(v, f)->id, N(v, at)->line0 ? N(v, at)->line0 : 1, Str8(0, 0)); } break;
    case Act_GoTo:     if (at != NONE) go_to(v, at, b_true); break;
    case Act_LinkEnd:  if (at != NONE) { history_push(v); fly_to_box(v, focus_box(v, at), reading_scale(v)); } break;
    case Act_Reach:    if (at != NONE) { if (at != v->sel) { history_push(v); select_node(v, at); } if (!v->reach) { v->reach = b_true; select_node(v, at); } } break;
    case Act_Way:
        if (at != NONE && v->sel != NONE && at != v->sel) {
            u32 from = v->sel;
            v->multi_count = 0; v->multi[v->multi_count++] = from; v->multi[v->multi_count++] = at;
            select_node(v, at);
            show_way(v);
        }
        break;
    case Act_Rename:   if (at != NONE) { select_node(v, at); start_rename(v); } break;
    case Act_NewFile:  if (at != NONE) { v->prompt_node = at; v->searching = b_true; v->prompt = Prompt_NewFile; v->query_len = 0; v->hit_count = 0; } break;
    case Act_Remove:   if (at != NONE && N(v, at)->parent != NONE) op_send(v, "remove", at, Str8(0, 0), Str8(0, 0), b_false, 0, 0); break;
    case Act_Move:     if (at != NONE) { select_node(v, at); v->edit_mode = b_true; View_Toast(v, Str8Lit("moving: drag it into another place  \xc2\xb7  m to stop"), v->now); } break;
    case Act_Whole:    history_push(v); fly_to_box(v, v->box[v->ix->root], 0); break;
    case Act_Search:   v->searching = b_true; v->prompt = Prompt_Search; v->query_len = 0; run_search(v); break;
    case Act_Settings: v->settings_open = b_true; break;
    case Act_Export:   command(v, VCmd_Export, Str8(0, 0), 0, Str8(0, 0)); break;
    case Act_Afresh:   command(v, VCmd_Arrange, Str8(0, 0), 1, Str8(0, 0)); break;
    case Act_Rescan:   command(v, VCmd_Rescan, Str8(0, 0), 0, Str8(0, 0)); break;
    case Act_Help:     v->help = b_true; break;
    case Act_History:  list_open(v, b_false); break;
    case Act_Pin:      if (at != NONE) pin_toggle(v, at); break;
    case Act_PinNote:  if (at != NONE) pin_note(v, at); break;
    case Act_Pins:     list_open(v, b_true); break;
    case Act_Grain:    v->grain_menu = b_true; break;
    default: break;
    }
}

internal void draw_menu(View *v) {
    Gfx *g = v->g;
    f32 rh = U(v, 25), w = U(v, 150), pad = U(v, 14);
    for (u32 i = 0; i < v->menu_count; i++)
        w = Max(w, g->text_width(g->ctx, v->menu[i].act ? Font_Sans : Font_Bold, U(v, 13), Str8(v->menu[i].label, v->menu[i].label_len)) + pad * 2);
    w = Min(w, U(v, 460));
    u32 rules = 0;
    for (u32 i = 0; i + 1 < v->menu_count; i++) if (v->menu[i].rule) rules++;
    f32 h = v->menu_count * rh + rules * U(v, 9) + U(v, 10);
    /* inside the window, wherever it was asked for */
    f32 x = Min(v->menu_x, v->W - w - U(v, 8)), y = Min(v->menu_y, v->H - h - U(v, 8));
    if (x < U(v, 8)) x = U(v, 8);
    if (y < U(v, 8)) y = U(v, 8);
    panel(v, x, y, w, h);
    f32 ry = y + U(v, 5);
    for (u32 i = 0; i < v->menu_count; i++) {
        b32 can = v->menu[i].act != Act_None;
        if (can && mouse_in(v, x, ry, w, rh)) g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
        u8 buf[200]; String8 shown;
        b32 title = !can && i == 0;
        text_fit(v, title ? Font_Bold : Font_Sans, U(v, 13), Str8(v->menu[i].label, v->menu[i].label_len), w - pad * 2, &shown, buf, sizeof(buf));
        g->text(g->ctx, title ? Font_Bold : Font_Sans, U(v, 13), x + pad, ry + rh * 0.68f, shown, can || title ? v->pal.ink : v->pal.dim, 0);
        if (can) hot_add(v, x, ry, w, rh, Hot_Menu, i);
        ry += rh;
        if (v->menu[i].rule && i + 1 < v->menu_count) { g->rect(g->ctx, x + pad, ry + U(v, 4), w - pad * 2, 1, v->pal.panel_line); ry += U(v, 9); }
    }
}

internal char const *grain_names[] = { "def", "block", "line" };

internal void pick_grain(View *v, u32 which) {
    v->grain_menu = b_false;
    if (which > 2 || which == v->grain) return;
    command(v, VCmd_Grain, Str8(0, 0), 0, Str8C(grain_names[which]));
}

/* how fine the map is cut: chosen directly, since the finest is slow to make */
internal void draw_grain_menu(View *v) {
    Gfx *g = v->g;
    char const *rows[] = {
        "d", "definitions", "functions, types: the usual map",
        "b", "blocks", "and the blocks inside them: an if, a loop, a where",
        "l", "lines", "down to single statements (slow on a big project)",
    };
    f32 rh = U(v, 30), w = U(v, 520), h = 3 * rh + U(v, 52);
    f32 x = (v->W - w) / 2, y = U(v, 70);
    panel(v, x, y, w, h);
    g->text(g->ctx, Font_Sans, U(v, 12), x + U(v, 18), y + U(v, 24), Str8Lit("How fine to cut the map"), v->pal.dim, 0);
    for (u32 i = 0; i < 3; i++) {
        f32 ry = y + U(v, 38) + i * rh;
        b32 current = i == v->grain;
        if (current || mouse_in(v, x, ry, w, rh)) g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
        if (current) g->rect(g->ctx, x, ry, U(v, 3), rh, v->pal.in);
        g->text(g->ctx, Font_Bold, U(v, 13), x + U(v, 18), ry + rh * 0.66f, Str8C(rows[i*3]), v->pal.ink, 0);
        f32 nw = g->text(g->ctx, Font_Bold, U(v, 13), x + U(v, 46), ry + rh * 0.66f, Str8C(rows[i*3+1]), v->pal.ink, 0);
        g->text(g->ctx, Font_Sans, U(v, 12.5f), x + U(v, 58) + nw, ry + rh * 0.66f, Str8C(rows[i*3+2]), v->pal.dim, 0);
        hot_add(v, x, ry, w, rh, Hot_Grain, i);
    }
}

internal void draw_footer(View *v) {
    Gfx *g = v->g;
    String8 hint = Str8Lit("?  for the keys");
    f32 fs = U(v, 12);
    f32 w = g->text_width(g->ctx, Font_Sans, fs, hint);
    g->text(g->ctx, Font_Sans, fs, v->W - w - U(v, 16), v->H - U(v, 14), hint, v->pal.dim, 0);
    if (v->pending_count) {
        char buf[96];
        int n = snprintf(buf, sizeof(buf), "%u%s not committed  \xc2\xb7  c to visit", v->pending_count, v->pending_count == ArrayCount(v->pending) ? "+" : "");
        f32 pw = g->text_width(g->ctx, Font_Sans, fs, Str8(buf, n));
        f32 px = v->W - w - U(v, 16) - pw - U(v, 26), py = v->H - U(v, 14);
        g->rect(g->ctx, px - U(v, 9), py - fs * 0.8f, U(v, 3), fs, v->pal.glow);
        g->text(g->ctx, Font_Sans, fs, px, py, Str8(buf, n), v->pal.dim, 0);
    }
    if (v->toast_len) {
        f64 age = v->now - v->toast_t0;
        if (age < 4.0) {
            f32 a = (f32)clamp01((4.0 - age) / 0.6);
            String8 t = Str8(v->toast, v->toast_len);
            f32 ts = U(v, 13), tw = g->text_width(g->ctx, Font_Sans, ts, t), pad = U(v, 14);
            f32 bx = (v->W - tw) / 2 - pad, by = v->H - U(v, 56);
            Gfx_Round(g, bx, by, tw + pad * 2, U(v, 32), U(v, 16), Fade(v->pal.ink, 0.88f * a));
            g->text(g->ctx, Font_Sans, ts, bx + pad, by + U(v, 21), t, Fade(v->pal.bg, a), 0);
        } else v->toast_len = 0;
    }
}

void View_Draw(View *v, Gfx *g, f64 now) {
    v->g = g; v->now = now;
    b32 resized = v->W != g->w || v->H != g->h;
    f64 cx = 0, cy = 0;
    if (resized && v->fitted && v->W > 0) { cx = (v->W / 2 - v->ox) / v->s; cy = (v->H / 2 - v->oy) / v->s; }
    f32 old_w = v->W;
    v->W = g->w; v->H = g->h;
    v->hot_count = 0; v->link_count = 0;
    if (!v->ix || v->ix->root == NONE) {
        String8 msg = Str8Lit("no project");
        f32 w = g->text_width(g->ctx, Font_Sans, U(v, 16), msg);
        g->text(g->ctx, Font_Sans, U(v, 16), (v->W - w) / 2, v->H / 2, msg, v->pal.dim, 0);
        return;
    }
    if (!v->fitted) View_Fit(v);
    else if (resized && old_w > 0) camera_set(v, v->s, cx, cy);

    if (v->flying) {
        f64 t = ease((now - v->fly_t0) / FLY_SECONDS);
        f64 s = exp(log(v->fly_s0) + (log(v->fly_s1) - log(v->fly_s0)) * t);
        camera_set(v, s, v->fly_cx0 + (v->fly_cx1 - v->fly_cx0) * t, v->fly_cy0 + (v->fly_cy1 - v->fly_cy0) * t);
        if (now - v->fly_t0 >= FLY_SECONDS) v->flying = b_false;
    }
    if (v->morphing && now - v->morph_t0 >= 0.35) v->morphing = b_false;
    if (v->zoom_to > 0) {
        /* most of the way in a tenth of a second, the point under the pointer staying put */
        f64 dt = Clamp(0.0, now - v->last_draw, 0.1);
        f64 left = log(v->zoom_to / v->s);
        f64 step = fabs(left) < 0.004 || v->flying ? 1.0 : 1.0 - exp(-dt * 22.0);
        if (v->flying) v->zoom_to = 0;
        else {
            f64 ns = step >= 1.0 ? v->zoom_to : v->s * exp(left * step), k = ns / v->s;
            v->ox = v->zoom_x - (v->zoom_x - v->ox) * k;
            v->oy = v->zoom_y - (v->zoom_y - v->oy) * k;
            v->s = ns;
            if (step >= 1.0) v->zoom_to = 0;
            v->hover = node_at(v, v->mx, v->my);
            v->hover_ref = ref_at(v, v->hover, v->mx, v->my);
        }
    }
    v->last_draw = now;

    draw_node(v, v->ix->root);
    if (v->sel != NONE) draw_focus(v);
    if (v->pin_count) draw_pins(v);
    draw_moving(v);
    draw_mini(v);
    draw_layers(v);
    draw_info(v);
    draw_search(v);
    draw_feed(v);
    draw_footer(v);
    if (v->hist_open || v->pins_open) draw_list(v);
    if (v->settings_open) draw_settings(v);
    if (v->menu_open) draw_menu(v);
    if (v->grain_menu) draw_grain_menu(v);
    if (v->help) draw_help(v);
}

/* ---- picking ---- */

internal u32 node_at(View *v, f32 px, f32 py) {
    if (!v->ix || v->ix->root == NONE) return NONE;
    u32 at = v->ix->root;
    Box64 b = cur_box(v, at);
    f64 mx = (px - v->ox) / v->s, my = (py - v->oy) / v->s;
    if (mx < b.x || my < b.y || mx >= b.x + b.w || my >= b.y + b.h) return NONE;
    for (;;) {
        if (!is_open(v, at)) return at;
        u32 hit = NONE;
        for (u32 c = N(v, at)->first_child; c != NONE; c = N(v, c)->next_sibling) {
            Box64 cb = cur_box(v, c);
            if (mx >= cb.x && my >= cb.y && mx < cb.x + cb.w && my < cb.y + cb.h) { hit = c; break; }
        }
        if (hit == NONE) return at;
        at = hit;
    }
}

/* the mention under a point of a text leaf shown as real text, or NONE */
internal u32 ref_at(View *v, u32 node, f32 px, f32 py) {
    if (node == NONE) return NONE;
    Node *n = N(v, node);
    u32 file = v->file_of[node];
    if (n->first_child != NONE || !n->ncol || file == NONE || v->ref_start[file] == NONE) return NONE;
    TextGeo t = text_geo(v, node, cur_box(v, node));
    if (t.lh < TEXT_PX * v->ui) return NONE;
    f32 rel_x = (px - t.x) / t.cell - 2, rel_y = (py - t.top) / t.lh;
    if (rel_x < 0 || rel_y < 0) return NONE;
    u32 c = (u32)(rel_x / (t.colw + 4)), row = (u32)rel_y;
    u32 col = (u32)(rel_x - c * (t.colw + 4));
    if (c >= t.ncol || row >= t.rows || col >= t.colw) return NONE;
    u32 line = n->line0 + c * t.rows + row;
    if (line > n->line1) return NONE;
    FileText *ft = file_text(v, file);
    String8 text = file_line(ft, line - 1);
    Index *ix = v->ix;
    u32 lo = v->ref_start[file], hi = ix->ref_count;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        Ref *r = &ix->refs[v->ref_order[mid]];
        if (v->file_of[r->src] == file && r->line < line) lo = mid + 1; else hi = mid;
    }
    for (u32 k = lo; k < ix->ref_count; k++) {
        Ref *r = &ix->refs[v->ref_order[k]];
        if (v->file_of[r->src] != file || r->line != line) break;
        if (r->src == r->dst) continue;
        if (r->col < 1 || r->col - 1 > text.size) continue;
        u32 dc = 0;
        for (usize q = 0; q + 1 < r->col; q++) {
            u8 ch = text.str[q];
            if (ch == '\t') dc = (dc / 4 + 1) * 4; else if ((ch & 0xc0) != 0x80) dc++;
        }
        if (col >= dc && col < dc + r->name.size) return v->ref_order[k];
    }
    return NONE;
}

internal Hot *hot_at(View *v, f32 x, f32 y) {
    for (u32 i = v->hot_count; i-- > 0;) {
        Hot *h = &v->hot[i];
        if (x >= h->x && y >= h->y && x < h->x + h->w && y < h->y + h->h) return h;
    }
    return 0;
}

internal Link *link_at(View *v, f32 x, f32 y) {
    /* How far the pointer is from each line: from the pieces between points
     * along it, not from the points (on a long line they are far apart, and
     * the pointer could sit on the line between two and miss). The nearest
     * within reach wins; the full lines before the faint ones at equal distance. */
    f32 best = U(v, 12);
    Link *hit = 0;
    for (u32 i = 0; i < v->link_count; i++) {
        Link *l = &v->links[i];
        /* nowhere near its box: not this one */
        f32 x0 = Min(l->ax, Min(l->bx, l->cx)) - best, x1 = Max(l->ax, Max(l->bx, l->cx)) + best;
        f32 y0 = Min(l->ay, Min(l->by, l->cy)) - best, y1 = Max(l->ay, Max(l->by, l->cy)) + best;
        if (x < x0 || x > x1 || y < y0 || y > y1) continue;
        f32 px = l->ax, py = l->ay;
        for (int k = 1; k <= 24; k++) {
            f32 u = k / 24.0f, w = 1 - u;
            f32 qx = w * w * l->ax + 2 * w * u * l->cx + u * u * l->bx;
            f32 qy = w * w * l->ay + 2 * w * u * l->cy + u * u * l->by;
            f32 dx = qx - px, dy = qy - py, len2 = dx * dx + dy * dy;
            f32 t = len2 > 0 ? Clamp(0, ((x - px) * dx + (y - py) * dy) / len2, 1) : 0;
            f32 ex = px + dx * t - x, ey = py + dy * t - y;
            f32 d = sqrtf(ex * ex + ey * ey);
            if (d < best) { best = d; hit = l; }
            px = qx; py = qy;
        }
    }
    return hit;
}

/* ---- moving a place by hand ---- */

internal b32 can_hold(View *v, u32 target, u32 moving) {
    if (target == NONE) return b_false;
    if (v->cls[moving] < 2) return v->cls[target] == 0 && !v->grp[target];  /* files and directories go into directories */
    if (v->grp[target]) return b_false;                                 /* a group is not in the code: what it is in is asked */
    if (v->cls[target] == 1) return N(v, target)->line1 > 0;            /* definitions go into a file with text */
    return v->cls[target] == 2 && N(v, target)->first_child != NONE;    /* or into a definition that has parts */
}

/* where the dragged place would go if dropped at a point: the innermost
 * thing under it that can hold it; NONE if nothing can */
internal u32 drop_target(View *v, f32 px, f32 py, u32 *under) {
    u32 m = v->moving;
    *under = NONE;
    if (!v->ix || m == NONE) return NONE;
    f64 mx = (px - v->ox) / v->s, my = (py - v->oy) / v->s;
    u32 at = v->ix->root;
    Box64 rb = v->box[at];
    if (mx < rb.x || my < rb.y || mx >= rb.x + rb.w || my >= rb.y + rb.h) return NONE;
    for (;;) {
        u32 hit = NONE;
        if (is_open(v, at)) for (u32 c = N(v, at)->first_child; c != NONE; c = N(v, c)->next_sibling) {
            if (c == m) continue;
            Box64 cb = v->box[c];
            if (mx >= cb.x && my >= cb.y && mx < cb.x + cb.w && my < cb.y + cb.h) { hit = c; break; }
        }
        if (hit == NONE) break;
        at = hit;
    }
    u32 target = at;
    while (target != NONE && !can_hold(v, target, m)) { *under = target; target = N(v, target)->parent; }
    if (target == NONE || N(v, *under == NONE ? target : *under)->parent != target) { if (*under != NONE && N(v, *under)->parent != target) *under = NONE; }
    return target;
}

internal b32 is_stack(View *v, u32 i) { return v->cls[i] == 2 && !v->grp[i] && N(v, i)->first_child != NONE; }

internal void draw_moving(View *v) {
    Gfx *g = v->g;
    u32 m = v->moving;
    if (m == NONE) return;
    Box64 b = v->box[m];
    f32 w = (f32)(b.w * v->s), h = (f32)(b.h * v->s);
    f32 x = v->mx - (f32)(v->grab_x * v->s), y = v->my - (f32)(v->grab_y * v->s);
    u32 t = v->drop;
    char msg[400];
    int n;
    Color tone = v->pal.out;
    if (t == NONE) {
        n = snprintf(msg, sizeof(msg), "cannot go here");
        tone = v->pal.dim;
    } else {
        Box64 tb = v->box[t];
        Gfx_Frame(g, (f32)(tb.x * v->s + v->ox) - 2, (f32)(tb.y * v->s + v->oy) - 2, (f32)(tb.w * v->s) + 4, (f32)(tb.h * v->s) + 4, U(v, 3), tone);
        String8 tn = display_name(v, t);
        if (t == N(v, m)->parent && !is_stack(v, t)) n = snprintf(msg, sizeof(msg), "put here (the code stays as it is)");
        else if (t == N(v, m)->parent) n = snprintf(msg, sizeof(msg), "reorder inside %.*s", (int)Min(tn.size, 200), (char*)tn.str);
        else n = snprintf(msg, sizeof(msg), "move into %.*s", (int)Min(tn.size, 200), (char*)tn.str);
    }
    g->rect(g->ctx, x, y, w, h, Fade(tone, 0.16f));
    Gfx_Frame(g, x, y, w, h, U(v, 2), tone);
    String8 name = display_name(v, m);
    f32 fs = U(v, 12);
    f32 tw = g->text_width(g->ctx, Font_Bold, fs, name), pad = U(v, 8);
    f32 px = v->mx + U(v, 14), py = v->my + U(v, 18);
    f32 mw = g->text_width(g->ctx, Font_Sans, fs, Str8(msg, n));
    Gfx_Round(g, px, py, Max(tw, mw) + pad * 2, fs * 3.4f, U(v, 6), Fade(v->pal.panel, 0.95f));
    g->text(g->ctx, Font_Bold, fs, px + pad, py + fs * 1.35f, name, v->pal.ink, 0);
    g->text(g->ctx, Font_Sans, fs, px + pad, py + fs * 2.75f, Str8(msg, n), tone, 0);
}

/* one operation as a line: verb, id, hash, then up to two more fields.
 * Tabs and newlines cannot be in the ids we send. */
internal usize op_line(View *v, u8 *buf, usize cap, char const *verb, u32 node, String8 a, String8 b) {
    Node *n = N(v, node);
    int len = snprintf((char*)buf, cap, "%s\t%.*s\t%.*s\t%.*s%s%.*s\n", verb, (int)Min(n->id.size, 400), (char*)n->id.str,
                       (int)n->hash.size, (char*)n->hash.str, (int)Min(a.size, 300), (char*)a.str,
                       b.size ? "\t" : "", (int)Min(b.size, 200), (char*)b.str);
    return len < 0 ? 0 : Min((usize)len, cap);
}

internal void op_send(View *v, char const *verb, u32 node, String8 a, String8 b, b32 has_pos, f64 x, f64 y) {
    u8 buf[1000];
    usize len = op_line(v, buf, sizeof(buf), verb, node, a, b);
    ViewCmd *c = command(v, VCmd_Op, Str8(0, 0), 0, Str8(buf, len));
    c->has_pos = has_pos; c->x = x; c->y = y;
}

internal b32 in_multi(View *v, u32 node) {
    for (u32 i = 0; i < v->multi_count; i++) if (v->multi[i] == node) return b_true;
    return b_false;
}

/* the same operation on every place picked, as one command (and one undo).
 * A place inside another picked place goes with it and is not named. */
internal void op_send_all(View *v, char const *verb, u32 lead, String8 a, String8 b, b32 has_pos, f64 x, f64 y) {
    static u8 buf[16000];
    usize len = 0;
    /* the lead last: it is the one that is selected afterwards, and placed */
    for (u32 pass = 0; pass < 2; pass++) for (u32 i = 0; i < v->multi_count; i++) {
        u32 node = v->multi[i];
        if ((node == lead) != (pass == 1)) continue;
        if ((v->cls[node] < 2) != (v->cls[lead] < 2)) continue;
        b32 covered = b_false;
        for (u32 k = 0; k < v->multi_count && !covered; k++) covered = v->multi[k] != node && inside(v, node, v->multi[k]);
        if (covered || N(v, node)->parent == NONE || len + 1000 > sizeof(buf)) continue;
        len += op_line(v, buf + len, sizeof(buf) - len, verb, node, a, node == lead ? b : Str8(0, 0));
    }
    ViewCmd *c = command(v, VCmd_Op, Str8(0, 0), 0, Str8(buf, len));
    c->has_pos = has_pos; c->x = x; c->y = y;
}

internal void drop_moving(View *v, f32 px, f32 py) {
    u32 m = v->moving, under;
    u32 t = drop_target(v, px, py, &under);
    v->moving = v->drop = NONE;
    if (t == NONE) { View_Toast(v, Str8Lit("it cannot go there"), v->now); return; }
    f64 nx = (px - v->ox) / v->s - v->grab_x, ny = (py - v->oy) / v->s - v->grab_y;
    if (t == N(v, m)->parent && !is_stack(v, t)) {
        /* the same container: only the map changes. Its box, and all inside it, move */
        Index *ix = v->ix;
        f64 dx = nx - ix->nodes[m].x, dy = ny - ix->nodes[m].y;
        for (u32 i = 0; i < ix->node_count; i++) {
            if (!inside(v, i, m)) continue;
            ix->nodes[i].x += dx; ix->nodes[i].y += dy;
        }
        command(v, VCmd_Arrange, Str8(0, 0), 0, Str8(0, 0));
        return;
    }
    /* into a stack: after the part the pointer is below */
    String8 after = Str8(0, 0);
    if (is_stack(v, t)) {
        f64 my = (py - v->oy) / v->s;
        u32 best = NONE;
        for (u32 c = N(v, t)->first_child; c != NONE; c = N(v, c)->next_sibling) {
            if (c == m) continue;
            Box64 cb = v->box[c];
            if (cb.y + cb.h / 2 <= my && (best == NONE || cb.y > v->box[best].y)) best = c;
        }
        if (best != NONE) after = N(v, best)->id;
        else {
            /* above everything: after the opening line, which is the first text part */
            for (u32 c = N(v, t)->first_child; c != NONE; c = N(v, c)->next_sibling)
                if (c != m && (best == NONE || v->box[c].y < v->box[best].y)) best = c;
            if (best != NONE) after = N(v, best)->id;
        }
    } else if (v->cls[m] == 2 && under != NONE && under != m) {
        after = N(v, under)->id;        /* dropped on a definition of the file: after it in the source */
    }
    if (v->multi_count > 1 && in_multi(v, m)) op_send_all(v, "move", m, N(v, t)->id, after, b_true, nx, ny);
    else op_send(v, "move", m, N(v, t)->id, after, b_true, nx, ny);
}

/* ---- input ---- */

internal void toggle_layer(View *v, u32 k) {
    if (k >= v->layer_count) return;
    String8 name = layer_name(v, k);
    if (!v->layers[k].ran) {
        /* not asked yet: the application runs it, and says when it has */
        command(v, VCmd_Layer, Str8(0, 0), 1, name);
        return;
    }
    b32 on = !v->layers[k].on;
    /* one layer at a time: two say less than one */
    if (on) for (u32 o = 0; o < v->layer_count; o++) {
        if (o == k) continue;
        if (v->layers[o].on) command(v, VCmd_Layer, Str8(0, 0), 0, layer_name(v, o));
        v->layers[o].on = b_false;
    }
    v->layers[k].on = on;
    command(v, VCmd_Layer, Str8(0, 0), on ? 2 : 0, name);      /* 2: on again, nothing to run */
    layers_rebuild(v);
    select_node(v, v->sel);
}

internal void mini_move(View *v, f32 x, f32 y) {
    f32 mx, my, mw, mh; f64 k;
    mini_geo(v, &mx, &my, &mw, &mh, &k);
    Box64 rb = v->box[v->ix->root];
    camera_set(v, v->s, rb.x + (x - mx) / k, rb.y + (y - my) / k);
    v->flying = b_false;
}

void View_MouseMove(View *v, f32 x, f32 y) {
    f32 dx = x - v->mx, dy = y - v->my;
    v->mx = x; v->my = y;
    if (!v->ix) return;
    if (v->down) {
        if (v->mini_drag) { mini_move(v, x, y); return; }
        if (fabsf(x - v->down_x) + fabsf(y - v->down_y) > U(v, 4)) v->dragged = b_true;
        b32 armed = v->edit_mode || (v->down_mods & VMod_Alt);
        if (v->dragged && armed && v->moving == NONE && v->down_node != NONE && N(v, v->down_node)->parent != NONE) {
            v->moving = v->down_node;
            Box64 b = v->box[v->moving];
            v->grab_x = (v->down_x - v->ox) / v->s - b.x;
            v->grab_y = (v->down_y - v->oy) / v->s - b.y;
        }
        if (v->moving != NONE) { u32 under; v->drop = drop_target(v, x, y, &under); return; }
        if (v->dragged && !armed) { v->ox += dx; v->oy += dy; v->flying = b_false; }
        return;
    }
    if (hot_at(v, x, y)) { v->hover = v->hover_ref = NONE; return; }
    v->hover = node_at(v, x, y);
    v->hover_ref = ref_at(v, v->hover, x, y);
}

void View_MouseDown(View *v, u32 button, f32 x, f32 y, u32 clicks, u32 mods) {
    v->mx = x; v->my = y;
    if (!v->ix) return;
    if (button == VButton_Back)    { history_go(v, -1); return; }
    if (button == VButton_Forward) { history_go(v, 1); return; }
    if (button == VButton_Right) {
        /* over a panel there is nothing to ask about */
        Hot *over = v->menu_open ? 0 : hot_at(v, x, y);
        if (!over && !v->help && !v->grain_menu && !v->settings_open) menu_open_at(v, x, y);
        else v->menu_open = b_false;
        return;
    }
    if (button != VButton_Left) return;
    if (v->help) { v->help = b_false; return; }
    if (v->pins_open || v->hist_open) {
        Hot *m = hot_at(v, x, y);
        if (m && m->kind == Hot_PinDel) { pin_remove(v, m->arg); }
        else if (m && (m->kind == Hot_Pin || m->kind == Hot_Hist)) list_take(v, m->arg);
        else if (!m || m->kind != Hot_Panel) v->pins_open = v->hist_open = b_false;
        return;
    }
    if (v->menu_open) {
        Hot *m = hot_at(v, x, y);
        if (m && m->kind == Hot_Menu) menu_do(v, m->arg); else v->menu_open = b_false;
        return;
    }
    Hot *h = hot_at(v, x, y);
    if (h) {
        switch (h->kind) {
        case Hot_Node:   go_to(v, h->arg, b_true); break;
        case Hot_Layer:
            if (h->arg == v->type_count) { v->show_hubs = !v->show_hubs; select_node(v, v->sel); break; }
            v->type_on[h->arg] = !v->type_on[h->arg];
            v->out_top_count = top_rels(v, v->out, v->out_count, v->out_top, &v->out_distinct);
            v->in_top_count  = top_rels(v, v->in,  v->in_count,  v->in_top,  &v->in_distinct);
            break;
        case Hot_VLayer: toggle_layer(v, h->arg); break;
        case Hot_Setting: pick_setting(v, h->arg); break;
        case Hot_Hist: list_take(v, h->arg); break;
        case Hot_Feed:
            if (h->arg < v->feed_count) { u32 at = Idx_Find(v->ix, Str8(v->feed[h->arg].id, v->feed[h->arg].id_len)); if (at != NONE) go_to(v, at, b_true); }
            break;
        case Hot_Pin: {
            v->pins_open = b_false;
            u32 at = h->arg < v->pin_count ? Idx_Find(v->ix, Str8(v->pins[h->arg].id, v->pins[h->arg].id_len)) : NONE;
            if (at != NONE) go_to(v, at, b_true);
        } break;
        case Hot_Fold:
            v->panel_folded = !v->panel_folded;
            command(v, VCmd_Setting, Str8Lit("panel"), 1, v->panel_folded ? Str8Lit("folded") : Str8(0, 0));
            break;
        case Hot_Grain:  pick_grain(v, h->arg); break;
        case Hot_Hit:    searched_add(v, v->hits[h->arg]); go_to(v, v->hits[h->arg], b_true); v->searching = b_false; break;
        case Hot_Search: v->searching = b_true; v->prompt = Prompt_Search; run_search(v); break;
        case Hot_Mini:   v->down = b_true; v->mini_drag = b_true; mini_move(v, x, y); break;
        case Hot_MiniSize: {
            v->mini_size = (v->mini_size + 1) % 3;
            char const *names[] = { "", "big", "off" };
            command(v, VCmd_Setting, Str8Lit("minimap"), 1, Str8C(names[v->mini_size]));
        } break;
        default: break;
        }
        return;
    }
    if (v->grain_menu) { v->grain_menu = b_false; return; }
    if (v->searching) v->searching = b_false;
    v->down = b_true; v->dragged = b_false; v->mini_drag = b_false;
    v->down_x = x; v->down_y = y; v->down_mods = mods;
    /* what a drag would move: the selection if the pointer is on it, else what is under it */
    v->down_node = node_at(v, x, y);
    if (v->sel != NONE && v->down_node != NONE && inside(v, v->down_node, v->sel)) v->down_node = v->sel;
    if (clicks >= 2) {
        u32 at = node_at(v, x, y);
        if (at != NONE) { go_to(v, at, b_true); v->down = b_false; }
    }
}

void View_MouseUp(View *v, u32 button, f32 x, f32 y) {
    if (button != VButton_Left || !v->down) return;
    v->down = b_false;
    if (v->mini_drag) { v->mini_drag = b_false; return; }
    if (v->moving != NONE) { drop_moving(v, x, y); return; }
    if (v->dragged || !v->ix) return;
    /* a click. A line of the selection: go to its far end */
    if (v->sel != NONE) {
        Link *l = link_at(v, x, y);
        if (l) {
            f32 da = (l->ax - x) * (l->ax - x) + (l->ay - y) * (l->ay - y);
            f32 db = (l->bx - x) * (l->bx - x) + (l->by - y) * (l->by - y);
            u32 keep = v->sel;
            history_push(v);
            if (db >= da || off_screen(v, l->node)) fly_to_box(v, focus_box(v, l->node), reading_scale(v));
            else fly_to_box(v, focus_box(v, keep), reading_scale(v));
            return;
        }
    }
    u32 at = node_at(v, x, y);
    u32 ref = ref_at(v, at, x, y);
    if (ref != NONE) { go_to(v, v->ix->refs[ref].dst, b_true); return; }
    if ((v->down_mods & VMod_Shift) && at != NONE) {
        /* Shift: pick one more (or one less) */
        if (!v->multi_count && v->sel != NONE && v->sel != at) v->multi[v->multi_count++] = v->sel;
        u32 k = 0;
        while (k < v->multi_count && v->multi[k] != at) k++;
        if (k < v->multi_count) {
            v->multi[k] = v->multi[--v->multi_count];
            select_node(v, v->multi_count ? v->multi[v->multi_count - 1] : NONE);
        } else if (v->multi_count < ArrayCount(v->multi)) {
            v->multi[v->multi_count++] = at;
            select_node(v, at);
        }
        char msg[96];
        int n = v->multi_count == 2
            ? snprintf(msg, sizeof(msg), "2 picked  \xc2\xb7  w shows the way between them")
            : snprintf(msg, sizeof(msg), "%u picked", v->multi_count);
        if (v->multi_count > 1) View_Toast(v, Str8(msg, n), v->now);
        return;
    }
    v->multi_count = 0;
    /* where the eye was is remembered: [ goes back to it */
    if (at != NONE && at != v->sel && v->sel != NONE) history_push(v);
    select_node(v, at == v->sel ? NONE : at);
}

void View_Wheel(View *v, f32 x, f32 y, f32 dy, u32 mods) {
    Unused(mods);
    if (!v->ix || v->s <= 0) return;
    /* over the log of changes the wheel reads back through it */
    if (v->feed_w > 0 && x >= v->feed_x && x < v->feed_x + v->feed_w && y >= v->feed_y && y < v->feed_y + v->feed_h) {
        i32 step = dy > 0 ? 2 : -2;
        i32 up = (i32)v->feed_up + step;
        v->feed_up = up < 0 ? 0 : (u32)up;      /* the top is held to in drawing */
        return;
    }
    Hot *h = hot_at(v, x, y);
    if (h && h->kind != Hot_Mini) return;
    Box64 rb = v->box[v->ix->root];
    f64 min_s = Min(v->W / rb.w, v->H / rb.h) * 0.3, max_s = 40 * v->ui;
    /* notches add up while the glide is still on its way */
    f64 from = v->zoom_to > 0 ? v->zoom_to : v->s;
    v->zoom_to = Clamp(min_s, from * exp(dy * 0.2), max_s);
    v->zoom_x = x; v->zoom_y = y;
    v->flying = b_false;
}

internal void edit_selection(View *v) {
    u32 i = v->sel != NONE ? v->sel : v->hover;
    if (i == NONE) return;
    u32 f = v->file_of[i];
    if (f == NONE) { View_Toast(v, Str8Lit("select a file or something in one"), v->now); return; }
    command(v, VCmd_Edit, N(v, f)->id, N(v, i)->line0 ? N(v, i)->line0 : 1, Str8(0, 0));
}

internal void start_rename(View *v) {
    u32 i = v->sel;
    if (i == NONE) { View_Toast(v, Str8Lit("select what to rename first"), v->now); return; }
    Node *n = N(v, i);
    if (!n->name.size || n->parent == NONE) { View_Toast(v, Str8Lit("this has no name to change"), v->now); return; }
    v->searching = b_true; v->prompt = Prompt_Rename; v->prompt_node = i;
    v->query_len = (u32)Min(n->name.size, sizeof(v->query));
    MemCopy(v->query, n->name.str, v->query_len);
    v->hit_count = 0;
}

void View_Key(View *v, u32 key, u32 mods) {
    if (!v->ix) return;
    if (v->grain_menu) {
        if (key == VKey_Escape) v->grain_menu = b_false;
        else if (key == VKey_Up || key == VKey_Down) v->grain = v->grain;      /* the letters choose */
        return;
    }
    if (v->help) { v->help = b_false; if (key == VKey_Escape) return; }
    if (v->menu_open) { v->menu_open = b_false; if (key == VKey_Escape) return; }
    if (v->hist_open || v->pins_open) {
        u32 rows[24];
        u32 count = list_rows(v, rows, ArrayCount(rows));
        switch (key) {
        case VKey_Escape: v->hist_open = v->pins_open = b_false; break;
        case VKey_Enter:  if (v->list_at < count) list_take(v, rows[v->list_at]); break;
        case VKey_Down: case VKey_Tab: if (count) v->list_at = (v->list_at + 1) % count; break;
        case VKey_Up:     if (count) v->list_at = (v->list_at + count - 1) % count; break;
        case VKey_Delete: if (v->pins_open && v->list_at < count) pin_remove(v, rows[v->list_at]); break;
        case VKey_Backspace:
            if (mods & VMod_Ctrl) v->list_len = 0;
            while (v->list_len && (v->list_query[v->list_len-1] & 0xc0) == 0x80) v->list_len--;
            if (v->list_len) v->list_len--;
            v->list_at = 0;
            break;
        default: break;
        }
        return;
    }
    if (v->settings_open && !v->searching && key == VKey_Escape) { v->settings_open = b_false; return; }
    if (v->searching) {
        switch (key) {
        case VKey_Escape: v->searching = b_false; break;
        case VKey_Enter:
            v->searching = b_false;
            if (v->prompt == Prompt_Search) { if (v->hit_count) { searched_add(v, v->hits[v->hit_at]); go_to(v, v->hits[v->hit_at], b_true); } break; }
            if (v->prompt == Prompt_Note) {
                if (v->prompt_node != NONE && v->prompt_node < v->ix->node_count) pin_set(v, v->prompt_node, Str8(v->query, v->query_len), b_false);
                break;
            }
            if (v->prompt == Prompt_Setting) {
                command(v, VCmd_Setting, Str8(v->settings[v->setting_at].key, v->settings[v->setting_at].key_len), 1, Str8(v->query, v->query_len));
                break;
            }
            if (!v->query_len || v->prompt_node == NONE || v->prompt_node >= v->ix->node_count) break;
            if (v->prompt == Prompt_Rename) {
                op_send(v, "rename", v->prompt_node, Str8(v->query, v->query_len), Str8(0, 0), b_false, 0, 0);
            } else {
                u8 buf[900];
                String8 d = prompt_dir(v);
                int len = snprintf((char*)buf, sizeof(buf), "new\tfile\t%.*s%s%.*s", (int)Min(d.size, 500), (char*)d.str, d.size ? "/" : "",
                                   (int)v->query_len, (char*)v->query);
                command(v, VCmd_Op, Str8(0, 0), 0, Str8(buf, len));
            }
            break;
        case VKey_Backspace:
            if (mods & VMod_Ctrl) v->query_len = 0;
            while (v->query_len && (v->query[v->query_len-1] & 0xc0) == 0x80) v->query_len--;
            if (v->query_len) v->query_len--;
            if (v->prompt == Prompt_Search) run_search(v);
            break;
        case VKey_Down: case VKey_Tab: if (v->hit_count) v->hit_at = (v->hit_at + 1) % v->hit_count; break;
        case VKey_Up:   if (v->hit_count) v->hit_at = (v->hit_at + v->hit_count - 1) % v->hit_count; break;
        default: break;
        }
        return;
    }
    f32 step = U(v, 120);
    switch (key) {
    case VKey_Escape:
        if (v->moving != NONE) { v->moving = v->drop = NONE; v->down = b_false; }
        else if (v->edit_mode) v->edit_mode = b_false;
        else { v->multi_count = 0; select_node(v, NONE); }
        break;
    case VKey_Delete:
        if (v->sel == NONE) View_Toast(v, Str8Lit("select what to remove first"), v->now);
        else if (v->multi_count > 1) op_send_all(v, "remove", v->sel, Str8(0, 0), Str8(0, 0), b_false, 0, 0);
        else if (N(v, v->sel)->parent != NONE) op_send(v, "remove", v->sel, Str8(0, 0), Str8(0, 0), b_false, 0, 0);
        break;
    case VKey_F2:        start_rename(v); break;
    case VKey_Tab:       v->edit_mode = !v->edit_mode; break;
    case 'z':            if (mods & VMod_Ctrl) command(v, (mods & VMod_Shift) ? VCmd_Redo : VCmd_Undo, Str8(0, 0), 0, Str8(0, 0)); break;
    case 'y':            if (mods & VMod_Ctrl) command(v, VCmd_Redo, Str8(0, 0), 0, Str8(0, 0)); break;
    case VKey_Backspace: history_go(v, (mods & VMod_Shift) ? 1 : -1); break;
    case VKey_Left:      if (mods & VMod_Alt) history_go(v, -1); else v->ox += step; break;
    case VKey_Right:     if (mods & VMod_Alt) history_go(v, 1);  else v->ox -= step; break;
    case VKey_Up:        v->oy += step; break;
    case VKey_Down:      v->oy -= step; break;
    case VKey_Home:      history_push(v); fly_to_box(v, v->box[v->ix->root], 0); break;
    case VKey_Enter:     if (v->sel != NONE) { history_push(v); fly_to_box(v, focus_box(v, v->sel), reading_scale(v)); } break;
    case VKey_F5:        command(v, VCmd_Rescan, Str8(0, 0), 0, Str8(0, 0)); break;
    case 'p': case 'f':  if (mods & VMod_Ctrl) { v->searching = b_true; v->prompt = Prompt_Search; v->query_len = 0; run_search(v); } break;
    case 'o':            if (mods & VMod_Ctrl) command(v, VCmd_OpenProject, Str8(0, 0), 0, Str8(0, 0)); break;
    case 'q':            if (mods & VMod_Ctrl) command(v, VCmd_Quit, Str8(0, 0), 0, Str8(0, 0)); break;
    default: break;
    }
}

void View_Text(View *v, String8 s) {
    if (!v->ix) return;
    if (v->searching) {
        for (usize i = 0; i < s.size && v->query_len < sizeof(v->query); i++) if (s.str[i] >= 0x20) v->query[v->query_len++] = s.str[i];
        if (v->prompt == Prompt_Search) run_search(v);
        return;
    }
    if (v->pins_open || v->hist_open) {
        for (usize i = 0; i < s.size && v->list_len < sizeof(v->list_query); i++) if (s.str[i] >= 0x20) v->list_query[v->list_len++] = s.str[i];
        v->list_at = 0;
        return;
    }
    if (s.size != 1) return;
    if (v->help) { v->help = b_false; return; }
    if (v->grain_menu) {
        u8 c = s.str[0];
        pick_grain(v, c == 'd' || c == '1' ? 0 : c == 'b' || c == '2' ? 1 : c == 'l' || c == '3' ? 2 : 3);
        return;
    }
    switch (s.str[0]) {
    case '/': v->searching = b_true; v->prompt = Prompt_Search; v->query_len = 0; run_search(v); break;
    case 'm': v->edit_mode = !v->edit_mode; break;
    case 'r': start_rename(v); break;
    case 'n':
        v->prompt_node = v->sel != NONE ? v->sel : v->ix->root;
        v->searching = b_true; v->prompt = Prompt_NewFile; v->query_len = 0; v->hit_count = 0;
        break;
    case 'u': command(v, VCmd_Undo, Str8(0, 0), 0, Str8(0, 0)); break;
    case 'g': v->grain_menu = b_true; break;
    case 'G': command(v, VCmd_Group, Str8(0, 0), 0, Str8(0, 0)); break;
    case 'l': command(v, VCmd_Label, Str8(0, 0), 0, Str8(0, 0)); break;
    case '0': history_push(v); fly_to_box(v, v->box[v->ix->root], 0); break;
    case '+': case '=': View_Zoom(v, 1.3); break;
    case '-': View_Zoom(v, 1 / 1.3); break;
    case '?': v->help = b_true; break;
    case ',': v->settings_open = !v->settings_open; break;
    case 'h': list_open(v, b_false); break;
    case 'p': pin_toggle(v, v->sel); break;
    case 'P': list_open(v, b_true); break;
    case '[': history_go(v, -1); break;
    case ']': history_go(v, 1); break;
    case 'w': show_way(v); break;
    case 'a':
        v->reach = !v->reach;
        select_node(v, v->sel);
        View_Toast(v, v->reach ? Str8Lit("all the way: everything the selection reaches, and everything that reaches it") : Str8Lit("one step: what the selection touches directly"), v->now);
        break;
    case 'e': edit_selection(v); break;
    case 'x': command(v, VCmd_Export, Str8(0, 0), 0, Str8(0, 0)); break;
    case 't': View_SetDark(v, !v->dark); break;
    case 'q': command(v, VCmd_Quit, Str8(0, 0), 0, Str8(0, 0)); break;
    case 'f':
        v->follow = !v->follow;
        View_Toast(v, v->follow ? Str8Lit("following: the map will go to each change as it is written") : Str8Lit("no longer following changes"), v->now);
        break;
    case 'F': command(v, VCmd_Fullscreen, Str8(0, 0), 0, Str8(0, 0)); break;
    case 'c':
        /* what changed while the map was open first; else what is not committed */
        if (v->recent_count) { go_to(v, v->recent[v->recent_at % v->recent_count], b_true); v->recent_at++; }
        else if (v->pending_count) { go_to(v, v->pending[v->pending_at % v->pending_count], b_true); v->pending_at++; }
        else View_Toast(v, Str8Lit("nothing has changed: no edits since the map opened, nothing uncommitted"), v->now);
        break;
    default: break;
    }
}
