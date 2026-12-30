/*
 * The editor: a window over the map, at screen size whatever the zoom, to
 * read what is selected and to change it. Dragged by its title. While open
 * it follows the selection, as a magnifier would.
 *
 * This file is the window: which node it is on, its place and size, who
 * has the keys, and its frame. What is in it has a file each:
 *
 *   view_editor_tabs   its topics, and which is open
 *   view_editor_text   the page's text, the cursor, what is selected
 *   view_editor_cell   the cell under the cursor: its note, a new value
 *   view_pager         which page it is, and the way to the others
 *
 * The rest of the view reaches it only through the functions declared for
 * it in view.c.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- size ---- */

/* It stands at the foot of the map, as wide as the window, or at its right,
 * as high: beside it, and the map has the rest. Or it floats over it */

/* a side of it: as it was drawn, or `usual`, and of the window (`full`) no more than leaves the map its least */
internal f32 editor_side(View *v, f32 drawn, f32 usual, f32 least, f32 full, f32 map_least) {
    f32 most = Max(full * 0.4f, full - U(v, map_least));
    return floorf(Clamp(Min(U(v, least), most), drawn > 0 ? U(v, drawn) : usual, most));
}

/* how wide a floating one is until it is drawn: in a narrow window it leaves room beside it for the box it is about */
internal f32 editor_float_w(View *v) {
    f32 lacks = Max(0, U(v, EDITOR_ROOM_W) - v->full_w);
    return Max(U(v, EDITOR_SLIM_W), U(v, EDITOR_FLOAT_W) - lacks * 1.2f);
}

internal void editor_size(View *v, f32 *w, f32 *h) {
    Editor *e = &v->editor;
    *w = v->full_w;
    *h = v->full_h;
    switch (e->place) {
    case Place_Foot:
        *h = editor_side(v, e->foot_h, *h * EDITOR_SHARE, EDITOR_LEAST_H, *h, MAP_LEAST_H);
        break;
    case Place_Right:
        *w = editor_side(v, e->right_w, *w * EDITOR_SHARE, EDITOR_LEAST_W, *w, MAP_LEAST_W);
        break;
    default:
        *w = editor_side(v, e->float_w, editor_float_w(v), EDITOR_LEAST_W, *w, 24);
        *h = editor_side(v, e->float_h, U(v, EDITOR_FLOAT_H), EDITOR_LEAST_H, *h, 24);
    }
}

/* how much of the box the editor is about would be under it, if its left side were at x: as wide as it is there. The
 * box as it will stand, if the map is on its way to it */
internal f32 editor_covers(View *v, f32 x, f32 w) {
    u32 at = v->ix ? Idx_Find(v->ix, Str8(v->editor.id, v->editor.id_len)) : NONE;
    if (at == NONE || v->ring.on)
        return 0;
    Box64 b = v->box[at];
    f64 s = v->flying ? v->fly_s1 : v->s;
    f64 left = v->flying ? v->W / 2 + (b.x - v->fly_cx1) * s : v->ox + b.x * s;
    return (f32)Max(0, Min(left + b.w * s, x + w) - Max(left, x));
}

/* all of a floating one in the window, as far as there is room */
internal void editor_keep_inside(View *v) {
    Editor *e = &v->editor;
    f32 w, h, edge = U(v, 12);
    editor_size(v, &w, &h);
    if (!e->placed) { /* right of the middle, where the map's own panels are not */
        e->float_x = v->full_w * 0.55f - w / 2;
        e->float_y = (v->full_h - h) / 2;
        if (v->full_w < U(v, EDITOR_ROOM_W)) { /* there it would hide the box: at the side where it hides least of it */
            f32 sides[] = { v->full_w - edge - w, edge };
            for (u32 k = 0; k < ArrayCount(sides); k++)
                if (editor_covers(v, sides[k], w) < editor_covers(v, e->float_x, w))
                    e->float_x = sides[k];
        }
        e->placed = b_true;
    }
    e->float_x = Max(edge, Min(e->float_x, v->full_w - edge - w));
    e->float_y = Max(edge, Min(e->float_y, v->full_h - edge - h));
}

/* its corner now: from its place, its size and lopan's window */
internal void editor_stand(View *v) {
    Editor *e = &v->editor;
    f32 w, h;
    editor_size(v, &w, &h);
    if (e->place != Place_Float) {
        e->x = v->full_w - w;
        e->y = v->full_h - h;
    } else {
        if (e->in_w != v->full_w || e->in_h != v->full_h)
            e->placed = e->moved;
        if (!e->placed || e->in_w != v->full_w || e->in_h != v->full_h)
            editor_keep_inside(v);
        /* dragged anywhere, but its title stays in the window */
        e->x = e->float_x = Clamp(U(v, 40) - w, e->float_x, v->full_w - U(v, 40));
        e->y = e->float_y = Clamp(0, e->float_y, v->full_h - U(v, EDITOR_HEAD));
    }
    e->in_w = v->full_w;
    e->in_h = v->full_h;
}

/* what it leaves of the window to the map */
internal void editor_map_room(View *v, f32 *w, f32 *h) {
    f32 ew, eh;
    editor_size(v, &ew, &eh);
    b32 open = v->editor.open;
    *w = v->full_w - (open && v->editor.place == Place_Right ? ew : 0);
    *h = v->full_h - (open && v->editor.place == Place_Foot ? eh : 0);
}

/* where its texts stand: the page, and the panel at its right, or beneath it in a window too narrow for both */
typedef struct {
    f32 x, y, w, h;
    f32 top, page_w, page_bottom;
    b32 panel, beneath;
    b32 handle; /* the panel is closed: a strip at its edge brings it back */
    f32 panel_x, panel_top, panel_w;
    f32 parts_y; /* the row of its parts, where the tab has them */
    f32 bottom;  /* of both; the foot is under it */
} EditorParts;

/* The panel's part of the width till the reader draws it: a third; half where it is in parts, as those have tables;
 * something between where the page's titles want room beside it as well */
internal f32 panel_usual(View *v) {
    if (!v->editor.tab.parts)
        return 1 / 3.0f;
    return v->editor.tab.aside ? 0.37f : 0.5f;
}

internal EditorParts editor_parts(View *v) {
    EditorParts p = { .x = v->editor.x, .y = v->editor.y };
    editor_size(v, &p.w, &p.h);
    p.top = p.y + U(v, EDITOR_HEAD) + (v->editor.tab.name_len ? U(v, EDITOR_TABS) : 0) + U(v, 8);
    if (v->editor.gone)
        p.top += U(v, EDITOR_WENT);
    if (v->editor.find.open)
        p.top += U(v, EDITOR_FIND);
    p.bottom = p.y + p.h - U(v, 8) - (editor_has_foot(v) ? editor_line_h(v) + U(v, 8) : 0);
    p.page_w = p.w;
    p.page_bottom = p.bottom;
    /* The panel has its room on every tab with one, whatever there is to say just now: till the reader draws it, a
     * third, or half where it is in parts, as those have tables */
    p.beneath =
        p.w < U(v, v->editor.place == Place_Foot ? 560 : EDITOR_W + 100); /* (at the foot there is little height) */
    p.panel = v->editor.tab.panel && !v->editor.panel.closed;
    p.handle = v->editor.tab.panel && v->editor.panel.closed;
    if (p.handle && p.beneath)
        p.page_bottom -= U(v, PANEL_HANDLE);
    else if (p.handle)
        p.page_w -= U(v, PANEL_HANDLE);
    if (!p.panel)
        return p;
    if (p.beneath) {
        f32 part = v->editor.split_beneath > 0 ? v->editor.split_beneath : v->editor.tab.parts ? 0.5f : 0.4f;
        p.page_bottom = p.top + (p.bottom - p.top) * (1 - part);
        p.panel_x = p.x;
        p.panel_w = p.w;
        p.panel_top = p.page_bottom + U(v, 8);
        p.parts_y = p.page_bottom + U(v, 4) + 1;
    } else {
        p.panel_w = floorf(p.w * (v->editor.split > 0 ? v->editor.split : panel_usual(v)));
        p.page_w = p.w - p.panel_w;
        p.panel_x = p.x + p.page_w;
        p.panel_top = p.top;
        p.parts_y = p.top - U(v, 8) + 1;
    }
    if (v->editor.tab.parts)
        p.panel_top = p.parts_y + U(v, EDITOR_TABS + 8);
    return p;
}

/* is a point over its page? or over its panel */
internal b32 editor_over(View *v, f32 x, f32 y, b32 *panel) {
    EditorParts p = editor_parts(v);
    *panel = p.panel && x >= p.panel_x && x < p.panel_x + p.panel_w && y >= p.panel_top && y < p.bottom;
    return !*panel && x >= p.x && x < p.x + p.page_w && y >= p.top && y < p.page_bottom;
}

/* how many lines of a text of it fit */
internal u32 editor_rows(View *v, EditorText *tx) {
    EditorParts p = editor_parts(v);
    f32 room = tx == &v->editor.panel.text ? p.bottom - p.panel_top : p.page_bottom - p.top;
    if (editor_bar_foot(v, tx))
        room -= U(v, EDITOR_BAR);
    return (u32)Max(1.0f, room / editor_line_h(v));
}

/* and how many letters of its lines */
internal f32 editor_cols(View *v, EditorText *tx) {
    EditorParts p = editor_parts(v);
    b32 panel = tx == &v->editor.panel.text;
    f32 w = panel ? p.panel_w - U(v, 14) : p.page_w; /* (its cross stands over whichever row is at the top) */
    return Max(1.0f, floorf((w - U(v, EDITOR_PAD)) / (v->g->mono_advance(v->g->ctx) * U(v, EDITOR_CODE))));
}

/* is a text wider than its room? Then a bar at its foot moves it sideways */
internal b32 editor_bar_foot(View *v, EditorText *tx) {
    return tx->shown && (f32)text_widest(tx) > editor_cols(v, tx);
}

internal char const *place_names[Place_COUNT] = { "foot", "right", "floating" };

/* as the settings have it. size: the width at the right, the height at the foot, both of the floating one; 0 or
 * nothing: never drawn */
void View_SetEditorLayout(View *v, String8 place, String8 size, String8 split, String8 panel) {
    if (v->editor.resizing || v->editor.splitting)
        return; /* it is being drawn just now */
    v->editor.place = Place_Foot;
    for (u32 k = 0; k < Place_COUNT; k++) {
        if (Str8Match(place, Str8C(place_names[k])))
            v->editor.place = k;
    }
    f32 *drawn[] = { &v->editor.right_w, &v->editor.foot_h, &v->editor.float_w, &v->editor.float_h };
    for (u32 k = 0; k < ArrayCount(drawn); k++) {
        u64 n = Str8ToU64(Str8Eat(&size, ' '), 10);
        *drawn[k] = (f32)Min(n, (u64)100000);
    }
    u32 beside = (u32)Str8ToU64(Str8Eat(&split, ' '), 10), beneath = (u32)Str8ToU64(split, 10);
    v->editor.split = beside ? Clamp(0.2f, (f32)beside / 100, 0.75f) : 0;
    v->editor.split_beneath = beneath ? Clamp(0.15f, (f32)beneath / 100, 0.85f) : 0;
    v->editor.panel.closed = Str8Match(panel, Str8Lit("closed"));
}

/* what the reader drew, for the settings */
internal void editor_layout_keep(View *v) {
    char t[64];
    int n;
    Editor *e = &v->editor;
    command(v, VCmd_Setting, Str8Lit("editor-place"), 1, e->place ? Str8C(place_names[e->place]) : Str8(0, 0));
    if (e->right_w > 0 || e->foot_h > 0 || e->float_w > 0) {
        n = snprintf(t, sizeof(t), "%d %d %d %d", (int)e->right_w, (int)e->foot_h, (int)e->float_w, (int)e->float_h);
        command(v, VCmd_Setting, Str8Lit("editor-size"), 1, Str8(t, n));
    }
    if (v->editor.split > 0 || v->editor.split_beneath > 0) {
        n = snprintf(t, sizeof(t), "%d %d", (int)(v->editor.split * 100 + 0.5f),
                     (int)(v->editor.split_beneath * 100 + 0.5f));
        command(v, VCmd_Setting, Str8Lit("editor-split"), 1, Str8(t, n));
    }
}

/* the edges held are where the pointer is */
internal void editor_resize_to(View *v, f32 x, f32 y) {
    Editor *e = &v->editor;
    f32 w, h, unit = U(v, 1), right, foot;
    editor_size(v, &w, &h);
    right = e->x + w;
    foot = e->y + h;
    if (e->resizing & Edge_Right)
        w = x + e->grab_x - e->x;
    if (e->resizing & Edge_Left)
        w = right - (x + e->grab_x);
    if (e->resizing & Edge_Foot)
        h = y + e->grab_y - e->y;
    if (e->resizing & Edge_Top)
        h = foot - (y + e->grab_y);
    f32 *to_w = e->place == Place_Right ? &e->right_w : &e->float_w;
    f32 *to_h = e->place == Place_Foot ? &e->foot_h : &e->float_h;
    b32 wide = e->place != Place_Foot, high = e->place != Place_Right;
    if (wide)
        *to_w = Max(1.0f, w / unit);
    if (high)
        *to_h = Max(1.0f, h / unit);
    editor_size(v, &w, &h); /* no further than it can go */
    if (wide)
        *to_w = w / unit;
    if (high)
        *to_h = h / unit;
    if (e->place == Place_Float && (e->resizing & Edge_Left))
        e->float_x = right - w;
    e->moved = e->moved || e->place == Place_Float;
    editor_stand(v);
}

/* to another place, for good */
internal void editor_move_to(View *v, u32 place) {
    if (place >= Place_COUNT)
        return;
    v->editor.place = place;
    if (place == Place_Float)
        editor_keep_inside(v);
    editor_stand(v);
    editor_layout_keep(v);
}

/* the pointer's shape where an edge can be held, as View_Cursor counts them; 0: no edge */
internal u32 editor_pointer(View *v) {
    if (!v->editor.open)
        return 0;
    Hot *hot = v->down ? 0 : hot_at(v, v->mx, v->my);
    if (v->editor.splitting || (hot && hot->kind == Hot_EditorSplit))
        return editor_parts(v).beneath ? 5 : 4;
    u32 edges = hot && hot->kind == Hot_EditorResize ? hot->arg : v->editor.resizing;
    b32 across = (edges & (Edge_Left | Edge_Right)) != 0, down = (edges & (Edge_Top | Edge_Foot)) != 0;
    if (across && down)
        return edges & Edge_Right ? 6 : 7;
    return across ? 4 : down ? 5 : 0;
}

/* ---- which node ---- */

internal String8 editor_id(View *v) {
    return Str8(v->editor.id, v->editor.id_len);
}

internal b32 editor_reads(View *v, u32 node) {
    return node != NONE && Str8Match(N(v, node)->id, editor_id(v));
}

internal void editor_close(View *v) {
    editor_value_drop(v);
    editor_drop_page(&v->editor.text);
    panel_drop(v);
    v->editor.back.page_on = v->editor.back.panel_on = b_false;
    v->editor.open = v->editor.focused = v->editor.dragging = v->editor.path_pressed = v->editor.gone =
        v->editor.selected = b_false;
    v->editor.pager.waiting = v->editor.pager.typing = b_false;
    v->editor.text.selecting = v->editor.cell.typing = b_false;
    v->editor.find.open = v->editor.find.typing = v->editor.nothing = b_false;
    find_again(v);
}

internal void editor_set_id(View *v, String8 id) {
    v->editor.find.all_len = 0; /* (found in the other's) */
    if (!Str8Match(id, editor_id(v))) {
        panel_drop(v); /* it was about the other */
        v->editor.gone = v->editor.selected = b_false;
        v->editor.panel.open_count = 0; /* (what was folded open was the other's) */
        v->editor.kept_tabs_len = v->editor.kept_title_len = v->editor.kept_kind_len = v->editor.kept_in_len =
            v->editor.kept_parent_len = 0;
    }
    MemCopy(v->editor.id, id.str, id.size);
    v->editor.id_len = (u32)id.size;
}

/* The editor pointed at a node by topic: tab `name` if the node has it, else
 * the one it opens on; at page k (0: where the tab opens by itself), on the
 * cell with the key `want` if given. False if the node has no tabs */
internal b32 editor_aim_tab(View *v, u32 at, String8 name, u32 k, String8 want) {
    ArenaTemp t = ScratchGet(0, 0);
    Tab *tabs;
    u32 count = node_tabs(v, at, t.arena, &tabs);
    if (count) {
        u32 which = Tab_Named(tabs, count, name);
        if (which == NONE) {
            which = tab_first(tabs, count);
            k = 0; /* the page and the cell were of the other */
            want.size = 0;
        }
        editor_value_drop(v); /* a value being typed was for the place before */
        editor_set_id(v, N(v, at)->id);
        tab_open_of(v, &tabs[which], k, k);
        if (want.size && want.size <= sizeof(v->editor.text.want)) {
            MemCopy(v->editor.text.want, want.str, want.size);
            v->editor.text.want_len = (u32)want.size;
        }
    }
    ScratchRelease(t);
    return count > 0;
}

/* The editor pointed at another node, where it is: the topic it was on, or
 * the one that node opens on; without topics its pages from the first; with
 * none, its own text when that is here. Neither: what it showed is kept, but
 * not seen (editor.nothing) */
internal void editor_aim(View *v, u32 at) {
    String8 id = N(v, at)->id;
    if (id.size > sizeof(v->editor.id))
        return;
    if (editor_aim_tab(v, at, editor_tab(v), 0, Str8(0, 0)))
        return;
    u32 pages = node_pages(v, at);
    FileText *ft = 0;
    if (!pages && v->file_of[at] == at)
        ft = file_text(v, at);
    if (!pages && !(ft && ft->text.size))
        return;
    editor_value_drop(v); /* another place: a value being typed was for the one before */
    editor_set_id(v, id);
    tab_none(v);
    v->editor.pager.pages = pages;
    v->editor.pager.cur_from_end = b_false;
    if (pages) {
        pager_go(v, 1);
        return;
    }
    /* its own text, as it is in its box: the one page there is */
    v->editor.pager.k = 0;
    v->editor.pager.waiting = b_false;
    v->editor.text.scroll = v->editor.text.across = 0;
    ArenaTemp t = ScratchGet(0, 0);
    PageAnswer own = { .text = ft->text };
    own.spans = PushArray(t.arena, TextSpan, ft->paint_count + 1);
    for (u32 n = 0; n < ft->paint_count; n++) { /* its colours, as spans */
        TextSpan *sp = &own.spans[own.span_count++];
        sp->line = ft->paints[n].line;
        sp->col = ft->paints[n].col;
        sp->len = ft->paints[n].len;
        sp->has_class = b_true;
        sp->cls = ft->paints[n].cls;
    }
    PageAsk of = { .id = id };
    View_SetPage(v, &of, &own);
    ScratchRelease(t);
}

/* The editor to where a link leads, in a node that is on the map */
internal void editor_land(View *v, u32 at, PageLink const *to) {
    b32 into_tab = to->tab.size && N(v, at)->id.size <= sizeof(v->editor.id) &&
                   editor_aim_tab(v, at, to->tab, to->tab_page, to->at);
    if (into_tab)
        return;
    editor_aim(v, at);
    if (to->page > 1 && !v->editor.tab.name_len && editor_reads(v, at))
        pager_go(v, to->page); /* the link says where in it */
}

/* What is not on the map is asked for by its id, and where in it one wants to go is kept till it comes: by a link, or
 * `found` by a search. False: that can't be asked for */
internal b32 editor_seeks(View *v, PageLink const *to, b32 found) {
    if (!source_finds(v) || to->tab.size > sizeof(v->editor.sought.tab) || to->at.size > sizeof(v->editor.sought.at) ||
        !seek_id(v, to->dst))
        return b_false;
    v->editor.sought.on = b_true;
    v->editor.sought.found = found;
    MemCopy(v->editor.sought.tab, to->tab.str, to->tab.size);
    v->editor.sought.tab_len = (u32)to->tab.size;
    MemCopy(v->editor.sought.at, to->at.str, to->at.size);
    v->editor.sought.at_len = (u32)to->at.size;
    v->editor.sought.tab_page = to->tab_page;
    v->editor.sought.page = to->page;
    return b_true;
}

/* is it a link that leads to what is asked for, and not a search that found it? */
internal b32 sought_by_link(View *v) {
    return v->editor.sought.on && !v->editor.sought.found;
}

/* A link to what is not on the map. A source that can bring what a search finds brings this as well (docs/remote.md,
 * find) */
internal void editor_seek(View *v, PageLink const *to) {
    if (!editor_seeks(v, to, b_false)) {
        View_Toast(v, TR("not on the map now"), v->now);
        return;
    }
    ArenaTemp t = ScratchGet(0, 0);
    View_Toast(v, Str8F(t.arena, TRF("asking %.*s\xe2\x80\xa6"), Str8Expand(source_name(v, t.arena))), v->now);
    ScratchRelease(t);
}

internal void editor_open_at(View *v, u32 i, PageLink const *to);

/* The editor to where a link leads, or a search that `found` a row on a page: one has yet to open it for that, and
 * reads there next. A link's editor that was closed meanwhile stays closed */
internal void editor_arrive(View *v, u32 at, PageLink const *to, b32 found) {
    if (found && !v->editor.open) {
        editor_open_at(v, at, to);
        return;
    }
    if (!v->editor.open)
        return;
    v->editor.focused |= found;
    v->editor.panel.focused = b_false; /* where it leads is a page */
    editor_land(v, at, to);
}

/* it is on the map now, and selected: the editor goes there too */
internal void editor_sought_came(View *v) {
    if (v->editor.sought.on && v->sel.at != NONE) {
        PageLink to = { .page = v->editor.sought.page, .tab_page = v->editor.sought.tab_page };
        to.tab = Str8(v->editor.sought.tab, v->editor.sought.tab_len);
        to.at = Str8(v->editor.sought.at, v->editor.sought.at_len);
        editor_arrive(v, v->sel.at, &to, v->editor.sought.found);
    }
    v->editor.sought.on = b_false;
}

/* does it lead to where the reader is? */
internal b32 link_is_here(View *v, u32 at, PageLink const *to) {
    Editor *e = &v->editor;
    u32 page = to->tab.size ? to->tab_page : to->page, cell = editor_cur_cell(&e->text);
    b32 on_page = editor_reads(v, at) && (!to->tab.size || Str8Match(to->tab, editor_tab(v))) &&
                  Max(page, 1u) == e->pager.k && !e->pager.waiting;
    return on_page && (!to->at.size || (cell != NONE && Str8Match(e->text.page.cells[cell].key, to->at)));
}

/* to a place in a node that is on the map: that is selected, and the editor goes with it */
internal void editor_go(View *v, u32 at, PageLink const *leads, b32 found) {
    /* what it says is copied: the text it is in goes */
    ArenaTemp t = ScratchGet(0, 0);
    PageLink to = *leads;
    to.tab = Str8Copy(t.arena, to.tab);
    to.at = Str8Copy(t.arena, to.at);
    if (at == v->sel.at && v->editor.open && !link_is_here(v, at, &to))
        history_step(v); /* to elsewhere in the same box (to another, selecting it is the step) */
    go_to(v, at, b_true);
    editor_arrive(v, at, &to, found);
    ScratchRelease(t);
}

/* a link of a text of it taken: to the node it leads to, on the map, and the editor with it */
internal void editor_follow(View *v, EditorText *tx, u32 link) {
    if (link >= tx->page.link_count)
        return;
    PageLink to = tx->page.links[link];
    u32 at = Idx_Find(v->ix, to.dst);
    if (at == NONE) {
        editor_seek(v, &to);
        return;
    }
    editor_go(v, at, &to, b_false);
}

/* The editor opened on a node, on a tab of it, a page and a cell there; what isn't said: where it opens by itself */
internal void editor_open_at(View *v, u32 i, PageLink const *to) {
    u32 pages = node_pages(v, i);
    String8 id = N(v, i)->id;
    if (!node_opens(v, i) || id.size > sizeof(v->editor.id))
        return;
    editor_close(v);
    tab_none(v);
    v->editor.open = v->editor.focused = b_true; /* opened: it has the keys */
    v->editor.text.across = v->editor.panel.text.across = 0;
    editor_set_id(v, id);
    v->editor.pager.pages = pages;
    v->editor.placed = v->editor.moved;
    editor_stand(v);
    if (!editor_aim_tab(v, i, to->tab, to->tab_page, to->at))
        pager_go(v, 1);
}

internal void editor_open(View *v, u32 i, String8 name) {
    PageLink to = { .tab = name };
    editor_open_at(v, i, &to);
}

/* the button by the box: on the tab of that place in its row */
internal void editor_open_tab(View *v, u32 which) {
    if (v->sel.at == NONE)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    Tab *tabs;
    u32 count = node_tabs(v, v->sel.at, t.arena, &tabs);
    editor_open(v, v->sel.at, which < count ? tabs[which].name : Str8(0, 0));
    ScratchRelease(t);
}

/* o on the map: the editor opened on the selection, or closed if it is open */
internal void editor_toggle(View *v) {
    if (v->editor.open) {
        editor_close(v);
        return;
    }
    if (v->sel.at == NONE || !node_opens(v, v->sel.at)) {
        View_Toast(v, TR("nothing more to read here: select a box that says it has pages"), v->now);
        return;
    }
    editor_open(v, v->sel.at, Str8(0, 0));
}

/* ---- what comes from outside ---- */

/* how many cells have that key, but for the last `but` of the text */
internal u32 editor_cells_with(EditorText *tx, String8 key, u32 but) {
    u32 n = 0;
    for (u32 c = 0; c + but < tx->page.cell_count; c++)
        n += Str8Match(tx->page.cells[c].key, key);
    return n;
}

/* the node the link at a place leads to; empty if there is none */
internal String8 editor_leads_to(EditorText *tx, PagePos at) {
    for (u32 k = 0; k < tx->page.link_count; k++) {
        PageLink *l = &tx->page.links[k];
        if (l->line == at.line && at.col >= l->col && at.col < l->col + l->len)
            return l->dst;
    }
    return Str8(0, 0);
}

internal ReaderPlace editor_place(View *v, EditorText *tx, Arena *arena) {
    ReaderPlace p = { .line = tx->cur.line, .col = tx->cur.col, .row = tx->shown ? text_row_of(tx, tx->cur) : 0 };
    if (!tx->shown)
        return p;
    Page *page = &tx->page;
    p.at_end = editor_at_end(v, tx);
    u32 cell = editor_cur_cell(tx);
    if (cell == NONE)
        return p;
    p.on_cell = b_true;
    p.key = Str8Copy(arena, page->cells[cell].key);
    p.edit = Str8Copy(arena, page->cells[cell].edit);
    p.dst = Str8Copy(arena, editor_leads_to(tx, tx->cur));
    p.nth = editor_cells_with(tx, p.key, page->cell_count - cell);
    p.alike = editor_cells_with(tx, p.key, 0);
    return p;
}

/* the nth cell with that key (the last of them if there are fewer now); NONE if there is none */
internal u32 editor_cell_with(EditorText *tx, String8 key, u32 nth) {
    Page *page = &tx->page;
    u32 found = NONE;
    for (u32 c = 0; c < page->cell_count; c++) {
        if (!Str8Match(page->cells[c].key, key))
            continue;
        found = c;
        if (!nth--)
            break;
    }
    return found;
}

/* The cell that changes what this id says: where the cursor was, if it is
 * still there (several can change the same, a field's bytes), else the
 * first. With `key`, only among those that have it. NONE: none */
internal u32 editor_cell_changing(EditorText *tx, String8 edit, String8 key, PagePos was) {
    Page *page = &tx->page;
    u32 first = NONE;
    for (u32 c = 0; edit.size && c < page->cell_count; c++) {
        PageCell *k = &page->cells[c];
        if (!Str8Match(k->edit, edit) || (key.size && !Str8Match(k->key, key)))
            continue;
        if (k->line == was.line && k->col == was.col)
            return c;
        if (first == NONE)
            first = c;
    }
    return first;
}

/* the same for the id it had, or, as the reader has changed it, for the one it has since */
internal u32 editor_cell_changing_it(View *v, EditorText *tx, ReaderPlace const *was, String8 key) {
    EditorCell *cell = &v->editor.cell;
    PagePos at = { was->line, was->col };
    u32 same = editor_cell_changing(tx, was->edit, key, at);
    b32 own = was->edit.size && Str8Match(was->edit, Str8(cell->wrote_from, cell->wrote_from_len));
    if (same == NONE && own)
        same = editor_cell_changing(tx, Str8(cell->wrote_to, cell->wrote_to_len), key, at);
    return same;
}

/* The cell the reader was on, in the text as it is now, if that can be said
 * for sure; NONE if not. On a tab its key says it; of several with one key
 * (a row's cells) what it changes, or, for one that changes nothing, its
 * number among them, if there are as many as before. On a page without tabs a key may only be a line's
 * number: there it is what the cell changes. One that changes nothing goes
 * by what it leads to */
internal u32 editor_cell_again(View *v, EditorText *tx, ReaderPlace const *was) {
    Page *page = &tx->page;
    b32 tab = v->editor.tab.name_len > 0;
    if (tab && was->key.size) {
        u32 alike = editor_cells_with(tx, was->key, 0);
        if (was->alike == 1 && alike == 1)
            return editor_cell_with(tx, was->key, 0);
        u32 same = editor_cell_changing_it(v, tx, was, was->key);
        if (same != NONE || was->edit.size || alike != was->alike)
            return same; /* (one value may have gone and another come: their number says nothing of a value) */
        return editor_cell_with(tx, was->key, was->nth);
    }
    if (was->edit.size)
        return editor_cell_changing_it(v, tx, was, Str8(0, 0));
    for (u32 c = 0; tab && was->dst.size && c < page->cell_count; c++) {
        PagePos at = { page->cells[c].line, page->cells[c].col };
        if (Str8Match(editor_leads_to(tx, at), was->dst))
            return c;
    }
    return NONE;
}

/* The same asked for again is here, and the reader stays: at the end, where
 * they followed what grows; on the same cell, wherever it is now; else on
 * the same line. If that is not surely the cell they were on, e says so
 * before it changes it: text.unsure */
internal void editor_place_back(View *v, EditorText *tx, ReaderPlace const *was) {
    Page *page = &tx->page;
    b32 unsure = tx->unsure;
    u32 cell = was->on_cell ? editor_cell_again(v, tx, was) : NONE;
    if (tx == &v->editor.text && v->editor.tab.end && was->at_end) {
        editor_to_end(v, tx);
        tx->unsure = unsure || cell == NONE || editor_cur_cell(tx) != cell;
        return;
    }
    if (cell == NONE) {
        /* not for sure: near what has its key still, or on the same line */
        tx->unsure = b_true;
        if (v->editor.tab.name_len && was->on_cell && was->key.size)
            cell = editor_cell_with(tx, was->key, was->nth);
    }
    if (cell == NONE) {
        tx->cur = Page_Clamp(page, tx->cur);
        return;
    }
    u32 line = page->cells[cell].line;
    tx->cur = (PagePos){ line, page->cells[cell].col };
    if (line != was->line)
        tx->sel.line = 0; /* what was selected is not where it was */
    tx->scroll = Max(0.0f, tx->scroll + (f32)text_row_of(tx, tx->cur) - (f32)was->row);
}

/* the edit id a `write` is for, if that is all the operation is, unescaped in `arena`; else empty */
internal String8 write_id(Arena *arena, String8 op) {
    String8 line = Str8Eat(&op, '\n');
    if (op.size || !Str8Match(Str8Eat(&line, '\t'), Str8Lit("write")))
        return Str8(0, 0);
    return Str8Unescape(arena, Str8Eat(&line, '\t'));
}

void View_Wrote(View *v, String8 op, String8 undo) {
    EditorCell *cell = &v->editor.cell;
    ArenaTemp t = ScratchGet(0, 0);
    String8 from = write_id(t.arena, op), to = write_id(t.arena, undo);
    if (from.size && from.size <= sizeof(cell->wrote_from) && to.size <= sizeof(cell->wrote_to)) {
        MemCopy(cell->wrote_from, from.str, from.size);
        MemCopy(cell->wrote_to, to.str, to.size);
        cell->wrote_from_len = (u32)from.size;
        cell->wrote_to_len = (u32)to.size;
    }
    ScratchRelease(t);
}

/* A value is being typed for a cell of the text that was here before. If
 * that very cell is in this one (the same edit id), the cursor goes to where
 * it is now, and the typing with it; if not, the typing ends, unwritten.
 * True if it goes on */
internal b32 editor_value_keep(View *v, EditorText *tx) {
    u32 cell = editor_cell_of(tx, Str8(v->editor.cell.id, v->editor.cell.id_len));
    if (cell == NONE) {
        editor_value_drop(v);
        return b_false;
    }
    editor_cursor_to(v, tx, (PagePos){ tx->page.cells[cell].line, tx->page.cells[cell].col });
    return b_true;
}

/* ---- titles beside what they are over (a tab with the flag `aside`) ----
 * Only the window knows whether there is room. So the page is kept as it was
 * sent, and made one way or the other, all of its titles alike */

/* a piece of an answer that outlives it */
internal PageAnswer answer_copy(Arena *arena, PageAnswer const *a) {
    PageAnswer c = *a;
    c.text = Str8Copy(arena, a->text);
    c.spans = PushArrayNoZero(arena, TextSpan, a->span_count + 1);
    for (u32 k = 0; k < a->span_count; k++) {
        TextSpan *sp = &c.spans[k];
        *sp = a->spans[k];
        String8 *say[] = { &sp->key, &sp->note, &sp->dst, &sp->edit, &sp->tab, &sp->at };
        for (u32 i = 0; i < ArrayCount(say); i++)
            *say[i] = Str8Copy(arena, *say[i]);
    }
    return c;
}

/* the page's text made of what was sent; of `answer`, if one has just come */
internal void page_text_make(View *v, PageAnswer const *answer) {
    Editor *e = &v->editor;
    if (answer) {
        if (e->sent_arena)
            ArenaRelease(e->sent_arena);
        e->sent_arena = 0;
        e->aside_wide = 0;
        if (e->tab.aside) {
            e->sent_arena = ArenaAlloc(GB(4)); /* reserved, not used */
            e->sent = answer_copy(e->sent_arena, answer);
            e->aside_wide = Page_Aside(&e->sent, e->sent_arena, &e->sent_aside);
        }
    }
    /* (its width does not go by whether there is a text: as it is when that is here) */
    e->aside = e->aside_wide && (f32)e->aside_wide <= editor_cols(v, &e->text);
    PageAnswer const *of = e->aside ? &e->sent_aside : e->sent_arena ? &e->sent : answer;
    editor_text_make(&e->text, of);
    if (e->tab.tint)
        Page_Tones(&e->text.page, e->text.arena);
    e->text.page_end = e->text.arena->pos;
    find_again(v);
}

/* The window has another width: the titles go aside, or back over what they
 * are over. The reader stays on their cell, and that where it was */
internal void editor_aside(View *v) {
    Editor *e = &v->editor;
    b32 room = e->aside_wide && (f32)e->aside_wide <= editor_cols(v, &e->text);
    if (!e->text.shown || !e->sent_arena || e->gone || room == e->aside)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    ReaderPlace was = editor_place(v, &e->text, t.arena);
    b32 unsure = e->text.unsure;
    page_text_make(v, 0);
    e->text.sel.line = 0;
    if (e->cell.typing && !e->cell.in_panel)
        editor_value_keep(v, &e->text);
    else
        editor_place_back(v, &e->text, &was);
    e->text.unsure = unsure; /* (it is the very same page) */
    ScratchRelease(t);
}

/* a page that came, shown */
internal void editor_page_put(View *v, PageAnswer const *answer, ReaderPlace const *was) {
    EditorText *tx = &v->editor.text;
    if (!v->editor.pager.waiting && tx->shown)
        v->editor.pager.again = b_true; /* asked for twice, and here already: the reader stays where they are */
    page_text_make(v, answer);
    v->editor.pager.waiting = b_false;

    b32 typing = v->editor.cell.typing && !v->editor.cell.in_panel;
    if (typing && editor_value_keep(v, tx)) {
        v->editor.pager.again = b_false;
        return;
    }
    if (v->editor.pager.again) {
        v->editor.pager.again = b_false;
        if (tx->still) {
            b32 same = was->on_cell && editor_cell_again(v, tx, was) == Page_CellAt(&tx->page, text_home(tx, b_false));
            tx->cur = text_home(tx, b_false);
            tx->unsure = tx->unsure || !same;
        } else {
            editor_place_back(v, tx, was);
        }
        if (find_settle(v))
            tx->unsure = b_true;
        return;
    }
    tx->sel.line = 0;
    PagePos at = text_home(tx, v->editor.pager.cur_from_end);
    u32 wanted = tx->want_len ? editor_cell_with(tx, Str8(tx->want, tx->want_len), 0) : NONE;
    b32 returned = tx->want_at.line > 0; /* from what was found in all of it: to where the reader was */
    if (returned) {
        at = (PagePos){ Min(tx->want_at.line, tx->page.lines), tx->want_at.col };
        u32 there = Page_CellAt(&tx->page, at);
        if (there != NONE && Str8Match(tx->page.cells[there].key, Str8(tx->want, tx->want_len)))
            wanted = NONE; /* it stands where it stood (another may have its key) */
    }
    if (wanted != NONE)
        at = (PagePos){ tx->page.cells[wanted].line, tx->page.cells[wanted].col };
    editor_cursor_to(v, tx, at);
    if (wanted == NONE && !returned && v->editor.pager.cur_from_end)
        editor_to_end(v, tx);
    if (wanted != NONE || returned) {
        editor_show_cursor(v, tx); /* (else the reader stays as far to the right as they were) */
        v->editor.panel.at_once = b_true;
    }
    if (wanted == NONE && !returned && find_on(v) &&
        !find_shows_all(v)) /* the search stays: on this page, too, one is on a match */
        find_go(v, at, v->editor.pager.cur_from_end ? -1 : 0);
    v->editor.find.start = tx->cur;
    tx->still =
        wanted == NONE && !returned && !find_on(v) && !v->editor.pager.cur_from_end && !v->editor.pager.moved_on;
    tx->unsure = v->editor.pager.moved_on;
    v->editor.pager.cur_from_end = v->editor.pager.moved_on = b_false;
    tx->want_len = 0;
    tx->want_at.line = 0;
}

/* is it of the node and the topic the editor is on now? */
internal b32 editor_asked(View *v, PageAsk const *of) {
    return v->editor.open && Str8Match(of->id, editor_id(v)) && Str8Match(of->tab, editor_tab(v));
}

/* and the page it is on: the tab's own, or of what was looked for in all of it */
internal b32 page_asked(View *v, PageAsk const *of) {
    EditorFind *f = &v->editor.find;
    return of->k == v->editor.pager.k && Str8Match(of->find, Str8(f->all, f->all_len));
}

/* ---- a node that goes while it is read ----
 * Nothing of what is on the screen goes with it: the page, the panel and the
 * tabs stay as they were read last, under a line that says so. Nothing more
 * is asked of the source, until the node is on the map again */

/* which of what was read is there to show: the page and the panel, on their own tab */
internal void editor_show_kept(View *v) {
    Editor *e = &v->editor;
    b32 its = Str8Match(editor_tab(v), Str8(e->text_tab, e->text_tab_len)) && e->pager.k == e->text_k;
    e->text.shown = its && e->text.arena;
    e->panel.text.shown = its && e->panel.text.arena;
    e->pager.waiting = e->pager.again = e->pager.missing = b_false;
}

internal void editor_went(View *v) {
    Editor *e = &v->editor;
    if (e->gone)
        return;
    editor_value_drop(v); /* there is nothing to write it to */
    b32 in_sight =
        e->text.shown && (f32)text_row_of(&e->text, e->text.cur) < e->text.scroll + (f32)editor_rows(v, &e->text);
    e->gone = b_true;
    if (in_sight)
        editor_show_row(v, &e->text); /* the line that says so takes some of its room */
    time_t now = time(0);
    struct tm *at = localtime(&now);
    if (!at || !strftime(e->gone_at, sizeof(e->gone_at), "%H:%M", at))
        e->gone_at[0] = 0;
    editor_show_kept(v);
}

/* it is on the map again: read on from where the reader is */
internal void editor_came_back(View *v) {
    v->editor.gone = b_false;
    View_Toast(v, TR("it is on the map again"), v->now);
    if (v->editor.text.shown) {
        pager_again(v);
    } else {
        pager_go(v, v->editor.pager.k);
        v->editor.pager.moved_on = b_true;
    }
    panel_ask_anew(v);
    /* by its name it is: it may be another (an address or a number given out again), so e asks first */
    v->editor.text.unsure = v->editor.panel.text.unsure = b_true;
}

/* Is the node there in the index that came? A source that builds only what
 * is in sight leaves out, too, what the reader has just turned away from: of
 * that its pages can still be had, and only if they can't is it gone. The
 * selection it always keeps */
internal void editor_look_for(View *v) {
    b32 there = Idx_Find(v->ix, editor_id(v)) != NONE;
    b32 in_sight = v->proj && Proj_Kind(v->proj) == Proj_InSight;
    if (there && v->editor.gone)
        editor_came_back(v);
    else if (!there && (v->editor.selected || !in_sight))
        editor_went(v);
}

void View_SetPage(View *v, PageAsk const *of, PageAnswer const *answer) {
    b32 here = editor_asked(v, of);
    if (of->panel) {
        if (here)
            panel_put(v, of, answer);
        else
            v->editor.panel.waiting = b_false;
        return;
    }
    if (!here || !page_asked(v, of))
        return; /* closed, or another page asked for since */
    if (!answer->text.size && !of->find.size && page_not_ahead(v))
        return;
    if (of->find.size)
        v->editor.find.all_pages = v->editor.pager.pages = Max(1u, answer->pages);
    /* nothing, where there was something: what is read stays till there is something new. Of a node that is not
     * on the map either there won't be; the answer may be to what was asked before it went */
    b32 nothing = (v->editor.pager.again || v->editor.gone) && !answer->text.size && v->editor.text.page.text.size;
    if (nothing) {
        v->editor.pager.waiting = v->editor.pager.again = b_false;
        if (Idx_Find(v->ix, editor_id(v)) == NONE)
            editor_went(v);
        return;
    }
    ArenaTemp t = ScratchGet(0, 0);
    ReaderPlace was = editor_place(v, &v->editor.text, t.arena); /* before the page goes */
    b32 of_cursor = panel_of_cursor(v);
    editor_page_put(v, answer, &was);
    history_page_came(v);
    if (of_cursor)
        panel_cell_moved(v);
    if (v->editor.text.unsure)
        panel_hide(v);                                      /* it may be another's cell now */
    MemCopy(v->editor.text_tab, of->tab.str, of->tab.size); /* (as long as editor_tab's at the most) */
    v->editor.text_tab_len = (u32)of->tab.size;
    v->editor.text_k = of->k;
    ScratchRelease(t);
}

/* The page asked for did not come: the source has none, or answered with
 * something else. Asked for again, what is shown stays; else that is said
 * where the page would be, and the one before, of another place, goes */
void View_NoPage(View *v, PageAsk const *of) {
    b32 here = editor_asked(v, of);
    if (of->panel) {
        if (here)
            panel_put(v, of, 0); /* nothing to say, for all we know */
        else
            v->editor.panel.waiting = b_false;
        return;
    }
    if (!here || !page_asked(v, of) || page_not_ahead(v))
        return;
    b32 again = v->editor.pager.again;
    v->editor.pager.waiting = v->editor.pager.again = b_false;
    if (Idx_Find(v->ix, editor_id(v)) == NONE) {
        editor_went(v);
        return;
    }
    if (again)
        return;
    editor_value_drop(v);
    editor_drop_page(&v->editor.text);
    v->editor.pager.missing = b_true;
}

/* A new index: something changed, and the page shown may have too (a
 * source of live memory can't say which pages did), so it is asked for
 * again. Not while paused: nothing moves then */
internal void editor_index_came(View *v) {
    if (!v->editor.open)
        return;
    editor_look_for(v);
    if (!v->paused)
        pager_again(v);
}

void View_Unfold(View *v) {
    if (v->sel.at != NONE)
        editor_open(v, v->sel.at, Str8(0, 0));
}

void View_PageGo(View *v, String8 how) {
    if (Str8Match(how, Str8Lit("close")))
        editor_close(v);
    else if (Str8Match(how, Str8Lit("next")))
        pager_turn(v, 1, b_false);
    else if (Str8Match(how, Str8Lit("prev")))
        pager_turn(v, -1, b_false);
    else if (Str8HasPrefix(how, Str8Lit("tab ")))
        tab_go(v, Str8Skip(how, 4));
    else
        pager_go(v, (u32)Str8ToU64(how, 10));
}

/* The source says that what is read changed. Not while paused: nothing
 * moves then, and the first refresh after it says that all did */
void View_ReadChanged(View *v) {
    if (!v->paused)
        View_PageAgain(v);
}

void View_PageAgain(View *v) {
    pager_again(v);
}

/* ---- keys ---- */

/* a key while the editor has the keys; false if it is not its own (the map takes it) */
internal b32 editor_key(View *v, u32 key, u32 mods) {
    b32 typing = v->editor.focused && (v->editor.cell.typing || v->editor.pager.typing || v->editor.find.typing);
    if (key == VKey_Escape && v->editor.open && v->editor.panel.show && !typing) {
        panel_hide(v); /* first of all, and whoever has the keys */
        return b_true;
    }
    if (!v->editor.open || !v->editor.focused)
        return b_false;
    v->editor.text.still = b_false;
    if (v->editor.nothing) { /* the keys are for a text that isn't seen: only out of here */
        if (key == VKey_Up && (mods & VMod_Alt))
            editor_go_out(v);
        else if (key == VKey_Escape)
            v->editor.focused = b_false;
        else
            return b_false;
        return b_true;
    }
    if (v->editor.cell.typing) {
        editor_value_key(v, key, mods);
        return b_true;
    }
    if (v->editor.pager.typing && pager_typing_key(v, key))
        return b_true;
    if (v->editor.find.typing && find_key(v, key, mods))
        return b_true;
    b32 ctrl = (mods & VMod_Ctrl) != 0;
    EditorText *tx = editor_keys_text(v);
    b32 in_panel = tx == &v->editor.panel.text;
    PagePos was = tx->cur;
    switch (key) {
    case VKey_Enter: /* into the panel, and there what it is on; without one it is the map's */
        if (in_panel)
            panel_take(v);
        else if (panel_can_show(v, tx, tx->cur))
            panel_show(v);
        else if (v->editor.tab.panel && !v->editor.panel.closed)
            panel_enter(v);
        else if (editor_cur_link(tx) != NONE)
            editor_follow(v, tx, editor_cur_link(tx)); /* there is no panel to go into */
        else
            return b_false;
        return b_true;
    case VKey_Tab: /* with tabs, the next; else it is the map's */
        if (in_panel && part_step(v, (mods & VMod_Shift) ? -1 : 1))
            return b_true; /* (in a panel with parts, those) */
        return tab_step(v, (mods & VMod_Shift) ? -1 : 1);
    case VKey_Escape:
        if (tx->sel.line)
            tx->sel.line = 0;
        else if (in_panel)
            v->editor.panel.focused = b_false; /* the keys back to the page */
        else if (v->editor.find.open)
            find_close(v);
        else
            v->editor.focused = b_false; /* the keys back to the map */
        return b_true;
    case VKey_PageUp:
    case VKey_PageDown:
        if (in_panel)
            editor_leaf(v, tx, key == VKey_PageUp ? -1 : 1);
        else
            pager_turn(v, key == VKey_PageUp ? -1 : 1, b_false);
        return b_true;
    case VKey_Home:
    case VKey_End:
        if (tx->shown)
            editor_cursor_to(v, tx, text_home(tx, key == VKey_End));
        editor_show_cursor(v, tx);
        if (tx->shown && key == VKey_End)
            editor_to_end(v, tx);
        return b_true;
    case 'p':
    case 'n': /* Ctrl+P and Ctrl+N turn the page too */
        if (!ctrl)
            return b_false;
        pager_turn(v, key == 'p' ? -1 : 1, b_false);
        return b_true;
    case 'f':
        return ctrl && editor_find_asked(v);
    case 'l': /* only the lines that match */
        if (!ctrl || !v->editor.find.open)
            return b_false;
        find_only(v);
        return b_true;
    case 'c':
        if (!ctrl)
            return b_false;
        {
            ArenaTemp t = ScratchGet(0, 0);
            String8 text = editor_copy_text(tx, t.arena);
            if (text.size)
                command(v, VCmd_Copy, Str8(0, 0), 0, text);
            ScratchRelease(t);
        }
        return b_true;
    case VKey_Left:
        if (!editor_step_into_sight(v, tx))
            editor_step(v, tx, -1, 0);
        break;
    case VKey_Right:
        if (!editor_step_into_sight(v, tx))
            editor_step(v, tx, 1, 0);
        break;
    case VKey_Up:
    case VKey_Down: {
        if (key == VKey_Up && (mods & VMod_Alt)) {
            editor_go_out(v);
            return b_true;
        }
        i32 down = key == VKey_Up ? -1 : 1;
        if (editor_step_into_sight(v, tx))
            break;
        if (!tx->rows)
            editor_step(v, tx, 0, down);
        else if (!editor_step_row(tx, down))
            return b_true; /* the text moved, and the cursor didn't */
    } break;
    default:
        return b_false;
    }
    tx->unsure = b_false; /* moved: where it is now the reader chose */
    /* with Shift the selection grows from where the cursor was, without it there is none */
    if (!(mods & VMod_Shift))
        tx->sel.line = 0;
    else if (!tx->sel.line)
        tx->sel = was;
    editor_show_cursor(v, tx);
    if (in_panel)
        panel_lead(v);
    return b_true;
}

/* A character while the editor has the keys: h j k l move, digits a page
 * number. [ and ] stay the map's (back and forward through what was looked
 * at), and the editor follows. */
internal b32 editor_char(View *v, u8 c) {
    if (!v->editor.open || !v->editor.focused)
        return b_false;
    v->editor.text.still = b_false;
    if (v->editor.nothing) {
        if (c == 'q' || c == 'o')
            editor_close(v);
        return b_true;
    }
    if (v->editor.cell.typing) {
        return b_true; /* (editor_value_text has had it) */
    }
    if (c == ' ' && v->editor.panel.focused && fold_toggle(v, v->editor.panel.text.cur.line))
        return b_true;
    if (c == '/') {
        find_open(v);
        return b_true;
    }
    if ((c == 'n' || c == 'N') && v->editor.find.open) {
        find_go(v, v->editor.text.cur, c == 'n' ? 1 : -1);
        return b_true;
    }
    if (c == 'e') {
        editor_value_begin(v);
        return b_true;
    }
    if (c == '\\' && v->editor.tab.panel) { /* as it hides the map's panels */
        panel_set_closed(v, !v->editor.panel.closed);
        return b_true;
    }
    if (c == 'q' || c == 'o') {
        editor_close(v); /* q here closes what is being read, not the program */
        return b_true;
    }
    if (c >= '0' && c <= '9') {
        pager_digit(v, c);
        return b_true;
    }
    switch (c) {
    case 'h':
        return editor_key(v, VKey_Left, 0);
    case 'j':
        return editor_key(v, VKey_Down, 0);
    case 'k':
        return editor_key(v, VKey_Up, 0);
    case 'l':
        return editor_key(v, VKey_Right, 0);
    default:
        return b_false;
    }
}

/* ---- the mouse ---- */

internal void editor_press_hot(View *v, Hot *h, f32 x, f32 y, u32 clicks) {
    v->editor.text.still = b_false;
    switch (h->kind) {
    case Hot_Unfold:
        editor_open(v, h->arg, Str8(0, 0));
        break;
    case Hot_OpenTab:
        editor_open_tab(v, h->arg);
        break;
    case Hot_EditorTab:
        tab_pick(v, h->arg);
        break;
    case Hot_TextBar:
        editor_bar_press(v, h->arg, x, y);
        break;
    case Hot_EditorResize: {
        f32 w, hh;
        editor_size(v, &w, &hh);
        v->down = b_true;
        v->editor.resizing = h->arg;
        v->editor.grab_x = v->editor.x + (h->arg & Edge_Right ? w : 0) - x;
        v->editor.grab_y = v->editor.y + (h->arg & Edge_Foot ? hh : 0) - y;
    } break;
    case Hot_EditorPlace:
        editor_move_to(v, h->arg);
        break;
    case Hot_PanelPart:
        part_pick(v, h->arg);
        break;
    case Hot_PanelFold:
        fold_toggle(v, h->arg);
        break;
    case Hot_PanelClose:
        panel_set_closed(v, b_true);
        break;
    case Hot_PanelOpen:
        panel_set_closed(v, b_false);
        break;
    case Hot_EditorSplit:
        v->down = b_true;
        v->editor.splitting = b_true;
        break;
    case Hot_EditorTabStep:
        tab_step(v, h->arg ? 1 : -1);
        break;
    case Hot_FindBox: {
        b32 typed = v->editor.find.typing;
        find_open(v);
        TextBox b = find_box(v);
        if (typed)
            box_press(v, &b, x, y, clicks, (v->down_mods & VMod_Shift) != 0);
    } break;
    case Hot_FindOnly:
        find_only(v);
        break;
    case Hot_FindStep:
        find_go(v, v->editor.text.cur, h->arg ? 1 : -1);
        break;
    case Hot_FindClose:
        find_close(v);
        break;
    case Hot_FindAll:
        find_all(v);
        break;
    case Hot_PagerPos: /* the page number: type another */
        v->editor.pager.typing = b_true;
        v->editor.pager.typed_len = 0;
        break;
    case Hot_EditorPath: /* a link, or if the mouse moves the title, held to drag */
    case Hot_EditorTitle:
        v->down = b_true;
        v->editor.path_pressed = h->kind == Hot_EditorPath;
        v->editor.path_which = h->arg;
        v->editor.path_x = x;
        v->editor.path_y = y;
        v->editor.dragging = b_true;
        v->editor.grab_x = x - v->editor.x;
        v->editor.grab_y = y - v->editor.y;
        break;
    case Hot_PagerPrev:
        pager_turn(v, -1, b_false);
        break;
    case Hot_PagerNext:
        pager_turn(v, 1, b_false);
        break;
    case Hot_EditorClose:
        editor_close(v);
        break;
    case Hot_EditorBody:
        if (!v->editor.nothing)
            editor_press_page(v, &v->editor.text, x, y, clicks);
        break;
    case Hot_EditorLink:
        editor_follow(v, &v->editor.text, h->arg);
        break;
    case Hot_PanelBody:
        v->editor.panel.focused = b_true;
        editor_press_page(v, &v->editor.panel.text, x, y, clicks);
        break;
    case Hot_PanelLink:
        editor_follow(v, &v->editor.panel.text, h->arg);
        break;
    default:
        break;
    }
}

/* a click anywhere: the editor has the keys if it is what is clicked */
internal void editor_click_focus(View *v, Hot *on) {
    if (!v->editor.open)
        return;
    /* the window or its panel drawn, moved or scrolled while one reads: the keys stay where they were in it, and a
     * value being typed goes on */
    if (on && (on->kind == Hot_EditorTitle || on->kind == Hot_EditorPath || on->kind == Hot_EditorSplit ||
               on->kind == Hot_EditorResize || on->kind == Hot_EditorPlace || on->kind == Hot_TextBar ||
               on->kind == Hot_ValueField)) {
        v->editor.focused = b_true;
        return;
    }
    b32 mine = b_false;
    if (on)
        switch (on->kind) {
        case Hot_PagerPos:
        case Hot_EditorTab:
        case Hot_EditorTabStep:
        case Hot_FindBox:
        case Hot_FindOnly:
        case Hot_FindStep:
        case Hot_FindClose:
        case Hot_FindAll:
        case Hot_PanelPart:
        case Hot_PanelFold:
        case Hot_PanelClose:
        case Hot_PanelOpen:
        case Hot_EditorPlace:
        case Hot_PagerPrev:
        case Hot_PagerNext:
        case Hot_EditorClose:
        case Hot_EditorBody:
        case Hot_EditorLink:
        case Hot_PanelBody:
        case Hot_PanelLink:
            mine = b_true;
            break;
        default:
            break;
        }
    v->editor.focused = mine;
    if (!on ||
        (on->kind != Hot_FindBox && on->kind != Hot_FindOnly && on->kind != Hot_FindStep && on->kind != Hot_FindAll))
        v->editor.find.typing = b_false; /* the keys are the text's */
    v->editor.panel.focused = b_false;   /* (its own press says otherwise) */
    v->editor.cell.typing = b_false;     /* a click anywhere: the value being typed is let go */
    if (!mine)
        v->editor.pager.typing = b_false;
}

/* the mouse moved with a button held: true if the editor took it */
internal b32 editor_move(View *v, f32 x, f32 y) {
    if (v->editor.dragging) {
        f32 slack = U(v, 5);
        if (v->editor.path_pressed && fabsf(x - v->editor.path_x) < slack && fabsf(y - v->editor.path_y) < slack)
            return b_true; /* a click, so far */
        v->editor.path_pressed = b_false;
        if (v->editor.place == Place_Float) { /* (beside the map it stands where it stands) */
            v->editor.moved = b_true;
            v->editor.float_x = x - v->editor.grab_x;
            v->editor.float_y = y - v->editor.grab_y;
        }
        return b_true;
    }
    if (v->editor.barring) {
        editor_bar_to(v, v->editor.barring - 1, x, y);
        return b_true;
    }
    if (v->editor.resizing) {
        editor_resize_to(v, x, y);
        return b_true;
    }
    if (v->editor.splitting) {
        EditorParts p = editor_parts(v);
        if (p.beneath)
            v->editor.split_beneath = Clamp(0.15f, (p.bottom - y) / (p.bottom - p.top), 0.85f);
        else
            v->editor.split = Clamp(0.2f, (p.x + p.w - x) / p.w, 0.75f);
        return b_true;
    }
    EditorText *tx = v->editor.panel.text.selecting ? &v->editor.panel.text : &v->editor.text;
    if (!tx->selecting || !tx->shown)
        return tx->selecting;
    PagePos at = editor_hit(tx, x, y);
    b32 moved = at.line != tx->press.line || at.col != tx->press.col;
    if (!tx->sel.line && !moved)
        return b_true; /* not off the letter pressed yet */
    if (!tx->sel.line)
        tx->sel = tx->press;
    tx->cur = Page_Clamp(&tx->page, at); /* by letters: what is picked out is text */
    return b_true;
}

/* what it is held by is let go, and nothing comes of it: the press became a pinch, or a menu */
internal void editor_let_go(View *v) {
    Editor *e = &v->editor;
    e->dragging = e->splitting = e->path_pressed = b_false;
    e->resizing = e->barring = 0;
    e->text.selecting = e->panel.text.selecting = b_false;
    e->panel.text.held.line = 0;
}

/* the button let go: true if it was its own */
internal b32 editor_release(View *v) {
    if (v->editor.barring) {
        v->editor.barring = 0;
        return b_true;
    }
    if (v->editor.resizing || v->editor.splitting) {
        v->editor.resizing = 0;
        v->editor.splitting = b_false;
        v->editor.panel.text.held.line = 0;
        editor_layout_keep(v);
        return b_true;
    }
    if (v->editor.path_pressed) {
        v->editor.path_pressed = v->editor.dragging = b_false;
        editor_path_go(v, v->editor.path_which);
        return b_true;
    }
    b32 mine = v->editor.dragging || v->editor.text.selecting || v->editor.panel.text.selecting;
    v->editor.dragging = v->editor.text.selecting = v->editor.panel.text.selecting = b_false;
    return mine;
}

internal b32 editor_wheel(View *v, f32 x, f32 y, f32 dy, b32 across);

/* sideways over the editor: what a trackpad or a second wheel does, and Shift with the first */
void View_WheelAcross(View *v, f32 x, f32 y, f32 dx) {
    if (v->ix)
        editor_wheel(v, x, y, -dx, b_true);
}

/* the wheel over the editor reads down the text under it, or with Shift
 * across it (a line wider than its room); true if it was over it */
internal b32 editor_wheel(View *v, f32 x, f32 y, f32 dy, b32 across) {
    if (!v->editor.open)
        return b_false;
    EditorParts p = editor_parts(v);
    if (x < p.x || y < p.y || x >= p.x + p.w || y >= p.y + p.h || surface_at(v, x, y) != v->surface.editor)
        return b_false;
    if (v->editor.nothing)
        return b_true; /* what is there doesn't move */
    b32 on_panel = p.panel && (p.beneath ? y >= p.page_bottom : x >= p.panel_x);
    EditorText *tx = on_panel ? &v->editor.panel.text : &v->editor.text;
    tx->still = b_false;
    if (across)
        editor_go_across(v, tx, tx->shown_across - dy * 6); /* places */
    else
        tx->scroll = Max(0.0f, tx->scroll - dy * 3); /* rows */
    return b_true;
}

/* ---- drawing ---- */

/* The words of the button by a box with tabs: "Open" and the names of its
 * tabs, each a way in. As many as fit in most of the window */
#define OPEN_NAMES 8
internal void draw_box_open(View *v, Tab const *tabs, u32 count, f32 bx, f32 by, f32 bw) {
    Gfx *g = v->g;
    String8 open = TR("Open"), key = Str8Lit("o");
    f32 fs = U(v, 12), pad = U(v, 9), gap = U(v, 9), h = U(v, 22);
    f32 open_w = g->text_width(g->ctx, Font_Bold, fs, open);
    f32 key_w = g->text_width(g->ctx, Font_Bold, fs, key);
    f32 w = pad * 2 + open_w + gap + key_w;
    f32 name_w[OPEN_NAMES];
    u32 shown = 0;
    for (; shown < Min(count, (u32)OPEN_NAMES); shown++) {
        name_w[shown] = g->text_width(g->ctx, Font_Sans, fs, tabs[shown].name);
        if (w + name_w[shown] + gap > v->W * 0.8f)
            break;
        w += name_w[shown] + gap;
    }
    w = ceilf(w);
    f32 x = floorf(Clamp(U(v, 8), bx + bw - w, v->W - w - U(v, 8)));
    f32 y = floorf(Clamp(U(v, 8), by - h - U(v, 5), v->H - h - U(v, 8)));
    b32 over = mouse_in(v, x, y, w, h);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), v->pal.turn);
    hot_add(v, x, y, w, h, Hot_Unfold, v->sel.at);

    f32 base = y + h * 0.69f, tx = x + pad;
    g->text(g->ctx, Font_Bold, fs, tx, base, open, v->pal.panel, 0);
    tx += open_w + gap;
    for (u32 i = 0; i < shown; i++) {
        f32 from = tx - gap / 2, wide = name_w[i] + gap;
        if (over && mouse_in(v, from, y, wide, h))
            g->rect(g->ctx, from, y, wide, h, Fade(v->pal.panel, 0.2f));
        g->text(g->ctx, Font_Sans, fs, tx, base, tabs[i].name, v->pal.panel, 0);
        hot_add(v, from, y, wide, h, Hot_OpenTab, i);
        tx += name_w[i] + gap;
    }
    g->text(g->ctx, Font_Bold, fs, tx, base, key, Fade(v->pal.panel, 0.7f), 0);
}

/* on the map, by the selected box: the way into its pages, as the arrows to a
 * column's top are. Only while the editor is closed: open, it follows the selection */
internal void draw_box_unfold(View *v) {
    if (v->sel.at == NONE || v->editor.open)
        return;
    if (!node_opens(v, v->sel.at))
        return;
    Gfx *g = v->g;
    Box64 b = cur_box(v, v->sel.at);
    f32 bx = (f32)(b.x * v->s + v->ox);
    f32 by = (f32)(b.y * v->s + v->oy);
    f32 bw = (f32)(b.w * v->s);
    f32 bh = (f32)(b.h * v->s);
    if (v->ring.on) { /* at the end of its piece */
        ring_mark_at(v, rep(v, v->sel.at), &bx, &by);
        bw = bh = 0;
    }
    if (bx + bw < 0 || bx > v->W || by > v->H || by + bh < 0)
        return; /* its box is out of the window */
    ArenaTemp t = ScratchGet(0, 0);
    Tab *tabs;
    u32 tab_count = node_tabs(v, v->sel.at, t.arena, &tabs);
    if (tab_count)
        draw_box_open(v, tabs, tab_count, bx, by, bw);
    ScratchRelease(t);
    if (tab_count)
        return;
    u32 pages = node_pages(v, v->sel.at);
    char buf[48];
    int n = snprintf(buf, sizeof(buf), pages == 1 ? TRF("Unfold %u page") : TRF("Unfold %u pages"), pages);
    f32 fs = U(v, 12);
    f32 pad = U(v, 9);
    f32 h = U(v, 22);
    /* after the words, the key that does the same */
    String8 key = Str8Lit("o");
    f32 text_w = g->text_width(g->ctx, Font_Bold, fs, Str8(buf, n));
    f32 key_gap = U(v, 9);
    f32 key_w = g->text_width(g->ctx, Font_Bold, fs, key);
    f32 w = ceilf(text_w + key_gap + key_w + pad * 2 + U(v, 4));
    /* whole pixels: no seam where the round ends meet the middle */
    f32 x = floorf(Clamp(U(v, 8), bx + bw - w, v->W - w - U(v, 8)));
    f32 y = floorf(Clamp(U(v, 8), by - h - U(v, 5), v->H - h - U(v, 8)));
    b32 over = mouse_in(v, x, y, w, h);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), over ? Fade(v->pal.turn, 0.85f) : v->pal.turn);
    g->text(g->ctx, Font_Bold, fs, x + pad, y + h * 0.69f, Str8(buf, n), v->pal.panel, 0);
    g->text(g->ctx, Font_Bold, fs, x + pad + text_w + key_gap, y + h * 0.69f, key, Fade(v->pal.panel, 0.7f), 0);
    hot_add(v, x, y, w, h, Hot_Unfold, v->sel.at);
}

/* What the title calls the node: its whole name, where its source gives one
 * to copy (copy:name), as a box has often only its last piece; else the map's */
internal String8 node_title(View *v, u32 node) {
    String8 whole = Idx_Attr(v->ix, node, Str8Lit("copy:name"));
    return whole.size && one_plain_line(whole) ? whole : display_name(v, node);
}

/* the title, though the node may be gone */
internal String8 editor_title(View *v) {
    u32 node = Idx_Find(v->ix, editor_id(v));
    if (node != NONE)
        return node_title(v, node);
    return v->editor.kept_title_len ? Str8(v->editor.kept_title, v->editor.kept_title_len) : editor_id(v);
}

#define PATH_BETWEEN "  \xe2\x80\xba  "

internal u32 keep_text(u8 *to, usize room, String8 s) {
    usize n = text_cut(s, room);
    MemCopy(to, s.str, n);
    return (u32)n;
}

/* What it is, in a word, for beside its name: a pod, a struct. By kind, `dir`, `file`
 * and `text` say how a box is drawn and nothing about it: no word then */
internal String8 node_kind(View *v, u32 node) {
    String8 kind = N(v, node)->kind, what = node_what(v, node);
    if (what.size)
        return what;
    b32 plain = Str8Match(kind, Str8Lit("dir")) || Str8Match(kind, Str8Lit("file")) ||
                Str8Match(kind, Str8Lit("text")) || Str8Match(kind, Str8Lit("group"));
    return plain || !one_plain_line(kind) ? Str8(0, 0) : kind_said(v, kind);
}

/* what is said of the node now, for when it is not on the map any more */
internal void editor_keep(View *v, u32 node) {
    Editor *e = &v->editor;
    ArenaTemp t = ScratchGet(0, 0);
    String8 in = { 0 };
    for (u32 up = N(v, node)->parent; up != NONE && N(v, up)->parent != NONE; up = N(v, up)->parent) {
        String8 name = display_name(v, up);
        in = in.size ? Str8Cat3(t.arena, name, Str8Lit(PATH_BETWEEN), in) : Str8Copy(t.arena, name);
    }
    String8 parent = N(v, node)->parent != NONE ? N(v, N(v, node)->parent)->id : Str8(0, 0);
    e->kept_parent_len =
        parent.size <= sizeof(e->kept_parent) ? keep_text(e->kept_parent, sizeof(e->kept_parent), parent) : 0;
    e->kept_in_len = keep_text(e->kept_in, sizeof(e->kept_in), in);
    e->kept_kind_len = keep_text(e->kept_kind, sizeof(e->kept_kind), node_kind(v, node));
    e->kept_title_len = keep_text(e->kept_title, sizeof(e->kept_title), node_title(v, node));
    String8 tabs = Idx_Attr(v->ix, node, Str8Lit("tabs"));
    e->kept_tabs_len = tabs.size <= sizeof(e->kept_tabs) ? keep_text(e->kept_tabs, sizeof(e->kept_tabs), tabs) : 0;
    ScratchRelease(t);
}

/* The boxes it is in, from the innermost (0) out; NONE past the last. The
 * whole map is none of them */
internal u32 path_up(View *v, u32 levels) {
    u32 up = v->editor.kept_parent_len ? Idx_Find(v->ix, Str8(v->editor.kept_parent, v->editor.kept_parent_len)) : NONE;
    while (levels-- && up != NONE)
        up = N(v, up)->parent;
    return up != NONE && N(v, up)->parent != NONE ? up : NONE;
}

/* a name of the title that leads somewhere; `right`: where the next one begins */
internal f32 draw_path_name(View *v, u32 font, f32 fs, f32 x, f32 base, String8 name, Color ink, u32 which) {
    Gfx *g = v->g;
    f32 top = v->editor.y + U(v, 4), tall = U(v, EDITOR_HEAD) - U(v, 8);
    f32 w = g->text_width(g->ctx, font, fs, name);
    b32 over = mouse_in(v, x - U(v, 2), top, w + U(v, 4), tall);
    g->text(g->ctx, font, fs, x, base, name, over ? v->pal.in : ink, 0);
    if (over)
        g->rect(g->ctx, x, base + U(v, 3), w, 1, v->pal.in);
    hot_add(v, x - U(v, 2), top, w + U(v, 4), tall, Hot_EditorPath, which);
    return x + w;
}

/* After the name, dim, the boxes it is in, each a link to it: a name such
 * as "[0]" or "id" doesn't say of what. The innermost is what tells most:
 * where there is not room for all, the outer ones go, into a list */
internal void draw_editor_in(View *v, f32 x, f32 base, f32 right) {
    Gfx *g = v->g;
    f32 fs = U(v, 12);
    String8 between = Str8Lit(PATH_BETWEEN), more = Str8Lit("\xe2\x80\xa6");
    if (path_up(v, 0) == NONE) { /* they are gone, too, or there are none: as it was */
        if (v->editor.gone)
            g->text(g->ctx, Font_Sans, fs, x, base, Str8(v->editor.kept_in, v->editor.kept_in_len), v->pal.dim, 0);
        return;
    }
    f32 between_w = g->text_width(g->ctx, Font_Sans, fs, between);
    f32 more_w = g->text_width(g->ctx, Font_Sans, fs, more);
    u32 shown = 0;
    f32 used = 0;
    for (u32 up; (up = path_up(v, shown)) != NONE; shown++) {
        f32 w = g->text_width(g->ctx, Font_Sans, fs, display_name(v, up)) + (shown ? between_w : 0);
        b32 last = path_up(v, shown + 1) == NONE;
        if (x + used + w + (last ? 0 : between_w + more_w) > right)
            break;
        used += w;
    }
    if (path_up(v, shown) != NONE) {
        if (x + more_w > right)
            return;
        x = draw_path_name(v, Font_Sans, fs, x, base, more, v->pal.dim, PATH_MORE);
        v->editor.path_shown = shown; /* the first of the list */
        if (shown)
            x += g->text(g->ctx, Font_Sans, fs, x, base, between, v->pal.dim, 0);
    }
    for (u32 k = shown; k-- > 0;) {
        x = draw_path_name(v, Font_Sans, fs, x, base, display_name(v, path_up(v, k)), v->pal.dim, k);
        if (k)
            x += g->text(g->ctx, Font_Sans, fs, x, base, between, v->pal.dim, 0);
    }
}

/* a name of the title, clicked */
internal void editor_path_go(View *v, u32 which) {
    if (which == PATH_MORE) {
        menu_path(v, v->editor.path_shown, v->editor.path_x, v->editor.y + U(v, EDITOR_HEAD));
        return;
    }
    u32 to = which == PATH_SELF ? Idx_Find(v->ix, editor_id(v)) : path_up(v, which);
    if (to == NONE)
        View_Toast(v, TR("not on the map now"), v->now);
    else
        go_to(v, to, b_true); /* (and the editor follows the selection) */
}

/* Alt and up: a box out from where the reader is, at last to the whole map,
 * which can have pages, too. The editor stays on what it showed where that box
 * has nothing to read, so it goes by the selection */
internal void editor_go_out(View *v) {
    u32 up = v->sel.at != NONE ? N(v, v->sel.at)->parent : path_up(v, 0);
    if (up != NONE)
        go_to(v, up, b_true);
}

internal f32 draw_editor_places(View *v, f32 right, f32 y, f32 head);

/* the title bar: what it reads, which page, the way to the others, close */
internal void draw_editor_title(View *v, f32 x, f32 y, f32 w) {
    Gfx *g = v->g;
    f32 head = U(v, EDITOR_HEAD);
    f32 fs = U(v, 13);
    f32 bw = U(v, 26);
    f32 bh = head - U(v, 6);
    f32 by = y + U(v, 3);
    g->rect(g->ctx, x + U(v, 1), y + head, w - U(v, 2), 1, v->pal.panel_line);

    f32 cx = x + w - U(v, 8) - bw; /* close */
    if (mouse_in(v, cx, by, bw, bh))
        Gfx_Round(g, cx, by, bw, bh, U(v, CORNER), v->pal.hover);
    g->text(g->ctx, Font_Sans, U(v, 15), cx + U(v, 8), y + head * 0.7f, Str8Lit("\xc3\x97"), v->pal.dim, 0);
    hot_add(v, cx, y, bw, head, Hot_EditorClose, 0);

    cx = draw_editor_places(v, cx - U(v, 4), y, head);

    if (v->editor.nothing) { /* the selected box's name, and beside it the way back to what was read */
        f32 right = cx - U(v, 8), at = x + U(v, 12), base = y + head * 0.66f;
        hot_add(v, x, y, cx - x - U(v, 4), head, Hot_EditorTitle, 0);
        u8 nb[300];
        String8 name;
        at +=
            text_fit(v, Font_Bold, fs, node_title(v, v->sel.at), (right - at) * 0.6f, &name, nb, sizeof(nb)) + U(v, 16);
        g->text(g->ctx, Font_Bold, fs, x + U(v, 12), base, name, v->pal.ink, 0);
        at += g->text(g->ctx, Font_Bold, fs, at, base, Str8Lit("\xe2\x80\xb9"), v->pal.dim, 0) + U(v, 5);
        text_fit(v, Font_Sans, U(v, 12), editor_title(v), right - at, &name, nb, sizeof(nb));
        draw_path_name(v, Font_Sans, U(v, 12), at, base, name, v->pal.dim, PATH_SELF);
        return;
    }

    /* the way to the other pages stands here, or with the tabs if there are any */
    f32 px = v->editor.tab.name_len ? cx : draw_pager(v, cx, y, head);

    /* the bar left of the buttons is held to drag; the names in it are links */
    hot_add(v, x, y, px - x - U(v, 4), head, Hot_EditorTitle, 0);
    u8 nb[300];
    String8 name;
    text_fit(v, Font_Bold, fs, editor_title(v), px - x - U(v, v->editor.kept_parent_len ? 52 : 20), &name, nb,
             sizeof(nb));
    f32 ends = draw_path_name(v, Font_Bold, fs, x + U(v, 12), y + head * 0.66f, name, v->pal.ink, PATH_SELF);
    f32 in = ends + U(v, 12), right = px - U(v, 8);
    String8 kind = Str8(v->editor.kept_kind, v->editor.kept_kind_len);
    if (kind.size && in + g->text_width(g->ctx, Font_Sans, U(v, 12), kind) + U(v, 30) < right)
        in += g->text(g->ctx, Font_Sans, U(v, 12), in, y + head * 0.66f, kind, v->pal.ink, 0) + U(v, 12);
    draw_editor_in(v, in, y + head * 0.66f, right);
}

/* the panel's cross, over its corner; and closed, the strip that brings it back */
internal void draw_panel_buttons(View *v, EditorParts const *p) {
    Gfx *g = v->g;
    if (p->panel) {
        f32 s = U(v, 18), x = p->panel_x + p->panel_w - s - U(v, 9), y = p->panel_top - U(v, p->beneath ? 3 : 5);
        if (v->editor.tab.parts) /* in the row of its parts */
            y = p->parts_y + U(v, 5);
        else if (v->editor.panel.text.shown && v->editor.panel.text.bar_h > 0) /* beside the bar, not over its top */
            x -= U(v, EDITOR_BAR + 4 - 9);
        g->rect(g->ctx, x, y, s, s, mouse_in(v, x, y, s, s) ? v->pal.hover : v->pal.panel);
        g->text(g->ctx, Font_Sans, U(v, 14), x + U(v, 5), y + s * 0.78f, Str8Lit("\xc3\x97"), v->pal.dim, 0);
        hot_add(v, x, y, s, s, Hot_PanelClose, 0);
    } else if (p->handle) {
        f32 s = U(v, PANEL_HANDLE);
        f32 x = p->beneath ? p->x : p->x + p->page_w, y = p->beneath ? p->page_bottom + U(v, 4) : p->top - U(v, 7);
        f32 w = p->beneath ? p->w : s, h = p->beneath ? s : p->bottom - p->top + U(v, 11);
        g->rect(g->ctx, x, y, w, h, mouse_in(v, x, y, w, h) ? v->pal.hover : Fade(v->pal.panel_line, 0.18f));
        g->rect(g->ctx, x, y, p->beneath ? w : 1, p->beneath ? 1 : h, v->pal.panel_line);
        String8 arrow = p->beneath ? Str8Lit("\xe2\x96\xb4") : Str8Lit("\xe2\x80\xb9");
        g->text(g->ctx, Font_Bold, U(v, 13), x + (p->beneath ? w / 2 : U(v, 5)), y + (p->beneath ? h * 0.8f : h / 2),
                arrow, v->pal.dim, 0);
        hot_add(v, x, y, w, h, Hot_PanelOpen, 0);
    }
}

/* its edges, held to make it another size: a little in and a little out. Beside the map the one to it; floating,
 * three of them and the lower corners */
internal void draw_editor_edges(View *v, f32 x, f32 y, f32 w, f32 h) {
    Gfx *g = v->g;
    f32 s = U(v, 7), out = U(v, 3), corner = U(v, 14), top = y + U(v, EDITOR_HEAD), side = h - U(v, EDITOR_HEAD);
    if (v->editor.place != Place_Float) {
        b32 foot = v->editor.place == Place_Foot;
        f32 ew = foot ? w : s, eh = foot ? s : h, ex = foot ? x : x - out, ey = foot ? y - out : y;
        if (v->editor.resizing || mouse_in(v, ex, ey, ew, eh))
            g->rect(g->ctx, foot ? x : x - U(v, 1), foot ? y - U(v, 1) : y, foot ? w : U(v, 3), foot ? U(v, 3) : h,
                    v->pal.in);
        hot_add(v, ex, ey, ew, eh, Hot_EditorResize, foot ? Edge_Top : Edge_Left);
        return;
    }
    hot_add(v, x - out, top, s, side, Hot_EditorResize, Edge_Left);
    hot_add(v, x + w + out - s, top, s, side, Hot_EditorResize, Edge_Right);
    hot_add(v, x, y + h + out - s, w, s, Hot_EditorResize, Edge_Foot);
    hot_add(v, x - out, y + h + out - corner, corner, corner, Hot_EditorResize, Edge_Left | Edge_Foot);
    hot_add(v, x + w + out - corner, y + h + out - corner, corner, corner, Hot_EditorResize, Edge_Right | Edge_Foot);
    /* the right one is marked, as such corners are: three steps of dots */
    for (u32 k = 0; k < 3; k++) {
        for (u32 i = 0; i <= k; i++)
            g->rect(g->ctx, x + w - U(v, 4.0f + 3.5f * (f32)i), y + h - U(v, 4.0f + 3.5f * (f32)(k - i)), U(v, 1.6f),
                    U(v, 1.6f), v->pal.dim);
    }
}

/* The three places, side by side: each a small window, and in it where the
 * editor would stand; the one it is in is marked. Their left end */
internal f32 draw_editor_places(View *v, f32 right, f32 y, f32 head) {
    Gfx *g = v->g;
    char const *say[Place_COUNT] = { TRF("at the foot of the map"), TRF("at the right of the map"),
                                     TRF("floating over the map") };
    f32 bw = U(v, 23), bh = head - U(v, 8), by = y + U(v, 4), left = right - Place_COUNT * bw;
    f32 w = U(v, 13), h = U(v, 10), t = Max(1.0f, floorf(U(v, 1)));
    for (u32 k = 0; k < Place_COUNT; k++) {
        f32 x = left + (f32)k * bw, ix = floorf(x + (bw - w) / 2), iy = floorf(y + (head - h) / 2);
        b32 here = v->editor.place == k, over = mouse_in(v, x, y, bw, head);
        if (here || over)
            g->rect(g->ctx, x, by, bw, bh, here ? Fade(v->pal.in, 0.16f) : v->pal.hover);
        if (over)
            tip_ask(v, x, bw, y, head, Str8C(say[k]));
        Color c = here ? v->pal.in : over ? v->pal.ink : v->pal.dim;
        Gfx_Frame(g, ix, iy, w, h, t, c);
        if (k == Place_Foot)
            g->rect(g->ctx, ix, iy + h * 0.55f, w, h * 0.45f, c);
        else if (k == Place_Right)
            g->rect(g->ctx, ix + w * 0.58f, iy, w * 0.42f, h, c);
        else
            g->rect(g->ctx, ix + w * 0.27f, iy + h * 0.3f, w * 0.46f, h * 0.4f, c);
        hot_add(v, x, y, bw, head, Hot_EditorPlace, k);
    }
    return left - U(v, 4);
}

/* The selected box has nothing to read. The text of the one before is not shown as if it were this one's: it is there
 * again when its box is selected */
internal void draw_editor_nothing(View *v) {
    Gfx *g = v->g;
    v->editor.find.typing = v->editor.pager.typing = b_false; /* (nothing is typed where one can't see it) */
    v->editor.cell.drawn = b_false;
    f32 w, h, head = U(v, EDITOR_HEAD);
    editor_size(v, &w, &h);
    editor_stand(v);
    f32 x = v->editor.x, y = v->editor.y;
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, CORNER), v->editor.focused ? v->pal.in : v->pal.panel_line);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), v->pal.panel);
    hot_add(v, x, y, w, h, Hot_EditorBody, 0);
    v->surface.editor = v->surface.now;
    draw_editor_title(v, x, y, w);

    ArenaTemp t = ScratchGet(0, 0);
    u32 at = v->sel.at;
    b32 awaited = v->file_of[at] == at && N(v, at)->line1 && !file_text(v, at); /* its own text is on its way */
    String8 said = awaited ? TR("reading\xe2\x80\xa6")
                           : Str8F(t.arena, TRF("nothing to read in %.*s"), Str8Expand(node_title(v, at)));
    u8 cut[600];
    String8 shown;
    text_fit(v, Font_Sans, U(v, 13), said, w - U(v, 28), &shown, cut, sizeof(cut));
    g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 14), y + head + U(v, 26), shown, v->pal.dim, 0);
    ScratchRelease(t);
    draw_editor_edges(v, x, y, w, h);
}

internal void draw_editor(View *v) {
    if (!v->editor.open)
        return;
    Gfx *g = v->g;
    /* a magnifier: it shows what is selected, wherever that is */
    if (v->sel.at != NONE && !editor_reads(v, v->sel.at))
        editor_aim(v, v->sel.at);
    v->editor.nothing = v->sel.at != NONE && !editor_reads(v, v->sel.at);
    panel_hide_left(v); /* (before anything is drawn: the reader may have gone on) */
    if (v->editor.nothing) {
        draw_editor_nothing(v);
        return;
    }
    /* the node it reads: its page count may have changed with the index */
    u32 at_node = Idx_Find(v->ix, editor_id(v));
    v->editor.selected = v->sel.at != NONE && editor_reads(v, v->sel.at);
    if (at_node != NONE)
        editor_keep(v, at_node);
    if (!tabs_now(v, at_node) && !v->editor.tab.name_len && node_pages(v, at_node))
        v->editor.pager.pages = node_pages(v, at_node);
    panel_hide_left(v); /* (another tab, if this one went) */

    f32 w, h;
    f32 head = U(v, EDITOR_HEAD);
    editor_size(v, &w, &h);
    editor_stand(v);
    f32 x = v->editor.x;
    f32 y = v->editor.y;
    /* its border says who has the keys: blue it does, orange a value is being typed, red it was refused */
    Color border = v->pal.panel_line;
    if (v->editor.cell.typing)
        border = value_colour(v);
    else if (v->editor.focused)
        border = v->pal.in;
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, CORNER), border);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), v->pal.panel);
    hot_add(v, x, y, w, h, Hot_EditorBody, 0);
    v->surface.editor = v->surface.now;
    draw_editor_title(v, x, y, w);
    if (v->editor.tab.name_len) {
        ArenaTemp t = ScratchGet(0, 0);
        Tab *tabs;
        u32 count = editor_tabs(v, t.arena, &tabs);
        draw_tabs(v, tabs, count, x, y + head, w);
        ScratchRelease(t);
    }
    EditorParts p = editor_parts(v);
    if (v->editor.gone) {
        f32 wy = p.top - U(v, 8) - U(v, EDITOR_WENT) + 1, wh = U(v, EDITOR_WENT);
        char said[160];
        int n = snprintf(said, sizeof(said), TRF("gone from the map since %s: this is what was read last"),
                         v->editor.gone_at);
        g->rect(g->ctx, x, wy, w, wh, v->pal.removed);
        g->text(g->ctx, Font_Bold, U(v, 12.5f), x + U(v, 14), wy + wh * 0.68f, Str8(said, (usize)n), v->pal.panel, 0);
    }
    if (v->editor.find.open)
        draw_find(v, x, y + head + (v->editor.tab.name_len ? U(v, EDITOR_TABS) : 0) + 1, w);
    editor_aside(v);
    editor_wrap(v);
    editor_light(v);
    v->editor.cell.drawn = b_false;
    f32 top = p.top;
    if (!v->editor.text.shown) {
        draw_panel_buttons(v, &p);
        String8 why = v->editor.gone            ? TR("not read before it went")
                      : v->editor.pager.missing ? TR("this page did not come")
                                                : TR("reading\xe2\x80\xa6");
        g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 14), top + U(v, 13), why, v->pal.dim, 0);
        draw_editor_edges(v, x, y, w, h);
        return;
    }
    f32 under = editor_has_foot(v) ? 0 : U(v, 4);
    g->clip(g->ctx, x, top - U(v, 4), p.page_w, p.page_bottom - top + U(v, 4) + under);
    if (v->editor.text.filtered && !v->editor.text.rows)
        g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 14), top + U(v, 13), TR("no line on this page matches"),
                v->pal.dim, 0);
    else
        draw_editor_lines(v, &v->editor.text, x, p.page_w, top, p.page_bottom);
    g->unclip(g->ctx);
    if (p.panel) {
        /* a line between them, in the colour of who has the keys while the panel has them */
        Color line = v->editor.panel.focused && v->editor.focused ? border : v->pal.panel_line;
        if (p.beneath)
            g->rect(g->ctx, x + 1, p.page_bottom + U(v, 4), w - 2, 1, line);
        else
            g->rect(g->ctx, p.panel_x, top - U(v, 7), 1, p.bottom - top + U(v, 11), line);
        hot_add(v, p.panel_x, p.panel_top - U(v, 4), p.panel_w, p.bottom - p.panel_top + U(v, 8), Hot_PanelBody, 0);
        g->clip(g->ctx, p.panel_x + 1, p.panel_top - U(v, 4), p.panel_w - 1, p.bottom - p.panel_top + U(v, 4) + under);
        if (v->editor.panel.text.shown) {
            draw_editor_lines(v, &v->editor.panel.text, p.panel_x, p.panel_w, p.panel_top, p.bottom);
            /* it is of the tab before, till the answer is here: paler, as it is not of what the cursor is on */
            if (!v->editor.panel.known && !v->editor.gone)
                g->rect(g->ctx, p.panel_x + 1, p.panel_top - U(v, 4), p.panel_w - 1, p.bottom - p.panel_top + U(v, 8),
                        Fade(v->pal.panel, 0.6f));
        } else if (v->editor.panel.known)
            g->text(g->ctx, Font_Sans, U(v, 12), p.panel_x + U(v, 14), p.panel_top + U(v, 12),
                    TR("nothing more to say here"), v->pal.dim, 0);
        g->unclip(g->ctx);
        /* the edge between them is held to draw it */
        f32 grip = U(v, 8);
        f32 gx = p.beneath ? x : p.panel_x - grip / 2, gy = p.beneath ? p.page_bottom : top;
        f32 gw = p.beneath ? w : grip, gh = p.beneath ? grip : p.bottom - top;
        if (v->editor.splitting || mouse_in(v, gx, gy, gw, gh)) {
            f32 thick = U(v, 3);
            if (p.beneath)
                g->rect(g->ctx, x + 1, p.page_bottom + U(v, 4) - thick / 2, w - 2, thick, v->pal.in);
            else
                g->rect(g->ctx, p.panel_x - thick / 2, top - U(v, 7), thick, p.bottom - top + U(v, 11), v->pal.in);
        }
        hot_add(v, gx, gy, gw, gh, Hot_EditorSplit, 0);
    }
    if (p.panel && v->editor.tab.parts)
        draw_parts(v, p.panel_x, p.parts_y, p.panel_w);
    draw_panel_buttons(v, &p);
    if (editor_has_foot(v))
        draw_editor_foot(v, x, w, p.bottom);
    draw_editor_edges(v, x, y, w, h); /* over the panel, whose edge the right one is, too */
    /* Another page is coming, which the reader asked for: said, while the one
     * shown stays. Not when the page shown is only asked for again (at every
     * update of a map that changes by itself): the word would come and go
     * with each, and nothing the reader did is under way. */
    b32 turning = v->editor.pager.waiting && !v->editor.pager.again;
    if (turning)
        g->text(g->ctx, Font_Sans, U(v, 11), x + w - U(v, 80), y + h - U(v, 10), TR("reading\xe2\x80\xa6"), v->pal.dim,
                0);
}

/* ---- for scripts (state) ---- */

internal void editor_state(View *v, Out *o) {
    for (u32 k = 0; k < v->hot_count; k++)
        if (v->hot[k].kind == Hot_Unfold) {
            OutF(o, "unfold_at %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2), (int)(v->hot[k].y + v->hot[k].h / 2));
            break;
        }
    if (!v->editor.open)
        return;
    /* its tabs, as they stand in the row: open or not, pages, name, what is said, and where to click */
    ArenaTemp t = ScratchGet(0, 0);
    Tab *tabs;
    u32 count = editor_tabs(v, t.arena, &tabs);
    for (u32 k = 0; k < v->hot_count; k++) {
        Hot *hot = &v->hot[k];
        if (hot->kind != Hot_EditorTab || hot->arg >= count)
            continue;
        Tab *tab = &tabs[hot->arg];
        OutF(o, "editor_tab %d %u %.*s%s%.*s\n", Str8Match(tab->name, editor_tab(v)), tab->pages, Str8Expand(tab->name),
             tab->says.size ? " | " : "", Str8Expand(tab->says));
        OutF(o, "editor_tab_at %d %d %.*s\n", (int)(hot->x + hot->w / 2), (int)(hot->y + hot->h / 2),
             Str8Expand(tab->name));
    }
    ScratchRelease(t);
    if (v->editor.gone)
        OutF(o, "editor_gone %s %d\n", v->editor.gone_at, v->editor.text.shown);
    for (u32 k = 0; k < 2; k++) {
        EditorText *of = k ? &v->editor.panel.text : &v->editor.text;
        if (of->shown && of->bar_h > 0)
            OutF(o, "bar %s %d %d %d %d\n", k ? "panel" : "page", (int)of->bar_top, (int)of->bar_h, (int)of->thumb_h,
                 (int)of->scroll);
        if (of->shown && of->bar_w > 0)
            OutF(o, "foot_bar %s %d %d %d %d %d\n", k ? "panel" : "page", (int)of->bar_left, (int)of->bar_y,
                 (int)of->bar_w, (int)of->thumb_w, (int)of->shown_across);
        if (of->shown && of->head_line)
            OutF(o, "head_line %s %u\n", k ? "panel" : "page", of->head_line);
    }
    for (u32 k = 0; k < v->hot_count; k++) {
        Hot *h = &v->hot[k];
        if (h->kind == Hot_EditorPath)
            OutF(o, "path %d %d %d\n",
                 (int)(h->arg == PATH_SELF   ? -1
                       : h->arg == PATH_MORE ? -2
                                             : (i32)h->arg),
                 (int)(h->x + h->w / 2), (int)(h->y + h->h / 2));
    }
    OutF(o, "editor_kind %.*s\n", (int)v->editor.kept_kind_len, (char *)v->editor.kept_kind);
    if (v->editor.nothing && v->sel.at != NONE)
        OutF(o, "editor_nothing %.*s\n", Str8Expand(node_title(v, v->sel.at)));
    OutStr(o, Str8Lit("editor_title "));
    OutStr(o, editor_title(v));
    OutStr(o, Str8Lit("\n"));
    /* the cursor, what it is on, whether it has the keys, and the middle of the page's first letter */
    u32 cell = editor_cur_cell(&v->editor.text);
    String8 note = cell != NONE ? v->editor.text.page.cells[cell].note : Str8(0, 0);
    OutF(o, "pager %u %u\npager_at %d %d\n", v->editor.pager.pages, v->editor.pager.k, (int)v->editor.x,
         (int)v->editor.y);
    if (v->editor.pager.missing)
        OutF(o, "pager_missing\n");
    f32 w, h;
    editor_size(v, &w, &h);
    EditorParts parts = editor_parts(v);
    OutF(o, "editor_place %s\n", place_names[v->editor.place]);
    for (u32 k = 0; k < v->hot_count; k++)
        if (v->hot[k].kind == Hot_EditorPlace)
            OutF(o, "place_at %s %d %d\n", place_names[v->hot[k].arg], (int)(v->hot[k].x + v->hot[k].w / 2),
                 (int)(v->hot[k].y + v->hot[k].h / 2));
    OutF(o, "editor_rect %d %d %d %d\npage_rect %d %d\n", (int)v->editor.x, (int)v->editor.y, (int)w, (int)h,
         (int)parts.page_w, (int)(parts.page_bottom - parts.top));
    for (u32 k = 0; k < v->hot_count; k++) {
        Hot *hot = &v->hot[k];
        char const *what = hot->kind == Hot_PanelClose ? "panel_close" : hot->kind == Hot_PanelOpen ? "panel_open" : 0;
        if (what)
            OutF(o, "%s %d %d\n", what, (int)(hot->x + hot->w / 2), (int)(hot->y + hot->h / 2));
    }
    OutF(o, "editor_size %d %d\neditor_across %d\n", (int)w, (int)h, (int)v->editor.text.shown_across);
    OutF(o, "pager_cursor %u %u\npager_note %.*s\npager_focused %d\n", v->editor.text.cur.line, v->editor.text.cur.col,
         (int)note.size, (char *)note.str, v->editor.focused);
    for (u32 k = 0; k < v->hot_count; k++)
        if (v->hot[k].kind == Hot_ValueField)
            OutF(o, "value_field %d %d %d %d\n", (int)v->hot[k].x, (int)v->hot[k].y, (int)v->hot[k].w,
                 (int)v->hot[k].h);
    EditorPanel *pn = &v->editor.panel;
    for (u32 k = 0; k < v->hot_count; k++) {
        Hot *at = &v->hot[k];
        int mx = (int)(at->x + at->w / 2), my = (int)(at->y + at->h / 2);
        if (at->kind == Hot_PanelPart)
            OutF(o, "part %d %d %d %.*s\n", at->arg == part_shown(pn), mx, my, Str8Expand(pn->parts[at->arg].name));
        if (at->kind == Hot_PanelFold)
            OutF(o, "fold %d %d %d %u\n", fold_find(pn, fold_id(pn, at->arg)) != NONE, mx, my, pn->inner[at->arg]);
    }
    if (v->editor.find.all_len)
        OutF(o, "find_all %u %u %.*s\n", v->editor.pager.k, v->editor.find.all_pages, (int)v->editor.find.all_len,
             (char *)v->editor.find.all);
    OutF(o, "aside %d %u\n", v->editor.aside, v->editor.aside_wide);
    OutF(o, "lit %.*s | %.*s\n", Str8Expand(v->editor.lit_cursor), Str8Expand(v->editor.lit_pointer));
    if (v->editor.cell.why_len)
        OutF(o, "value_why %.*s\n", (int)v->editor.cell.why_len, (char *)v->editor.cell.why);
    OutF(o, "pager_editing %d %.*s\n", v->editor.cell.typing, (int)v->editor.cell.value_len,
         (char *)v->editor.cell.value);
    OutF(o, "pager_text %d %d\n", (int)(v->editor.text.left + v->editor.text.advance / 2),
         (int)(v->editor.text.top + v->editor.text.line_h / 2));
    if (v->editor.find.open) {
        char buf[120];
        OutF(o, "find %d %d %u %.*s | %.*s\n", v->editor.find.typing, v->editor.find.only, text_rows(&v->editor.text),
             Str8Expand(find_words(v)), Str8Expand(find_count_said(v, buf, sizeof(buf))));
        for (u32 k = 0; k < v->hot_count; k++) {
            if (v->hot[k].kind == Hot_FindAll)
                OutF(o, "find_all_at %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2),
                     (int)(v->hot[k].y + v->hot[k].h / 2));
            if (v->hot[k].kind == Hot_FindOnly)
                OutF(o, "find_only_at %d %d\n", (int)(v->hot[k].x + U(v, 10)), (int)(v->hot[k].y + v->hot[k].h / 2));
        }
    }
    /* the panel: its lines, what it is about, where its keys are, its first letter and link */
    EditorPanel *panel = &v->editor.panel;
    if (panel->text.shown && editor_parts(v).panel) {
        EditorText *tx = &panel->text;
        String8 first = panel->holds ? Str8Lit("(shown)") : Page_Line(&tx->page, 1); /* (never what was hidden) */
        OutF(o, "panel %u %d ", tx->page.lines, panel->focused);
        OutStr(o, Str8(panel->key, panel->key_len));
        OutStr(o, Str8Lit(" | "));
        OutStr(o, first); /* whole, however long: a test reads it */
        OutStr(o, Str8Lit("\n"));
        OutF(o, "panel_rows %u %u\npanel_edge %d %d\n", text_rows(tx), (u32)tx->scroll, (int)editor_parts(v).panel_x,
             (int)editor_parts(v).panel_top);
        OutF(o, "panel_shown %d\n", panel->holds);
        OutF(o, "panel_at %u of %u\n", text_row_of(tx, tx->cur) - (u32)tx->scroll, editor_rows(v, tx));
        OutF(o, "panel_cursor %u %u\npanel_text %d %d\n", tx->cur.line, tx->cur.col, (int)(tx->left + tx->advance / 2),
             (int)(tx->top + tx->line_h / 2));
        for (u32 k = 0; k < v->hot_count; k++)
            if (v->hot[k].kind == Hot_PanelLink) {
                OutF(o, "panel_link %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2),
                     (int)(v->hot[k].y + v->hot[k].h / 2));
                break;
            }
    }
    for (u32 k = 0; k < v->hot_count; k++)
        if (v->hot[k].kind == Hot_EditorLink) {
            OutF(o, "pager_link %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2), (int)(v->hot[k].y + v->hot[k].h / 2));
            break;
        }
}
