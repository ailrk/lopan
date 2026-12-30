/*
 * The way back: [ and ] go through the places the reader was at, as a
 * browser goes through its pages. Part of view.c.
 *
 * A place is a box, the view on it, and what the editor shows of it. The
 * list of them (v->hist) has a mark, where the reader is (at); [ and ] move
 * the mark and nothing else, so the same presses always lead the same way.
 * The place at the mark is written down when it is left (history_keep), and
 * at each new index before that takes anything away, so it is as it was
 * seen last.
 *
 *   A step      what the reader does to get somewhere else: another box
 *               selected by whatever means (select_node says so, nobody has
 *               to remember it), a link followed, a key that takes the view
 *               elsewhere (history_viewed), another grain. All that follow
 *               mode does by itself is one
 *   No step     a page, a tab, a row, scrolling, zooming by hand: they belong
 *               to the place, and are as they were when one comes back. A new
 *               index. A box that comes after it was asked for: that is the
 *               end of the step that asked
 *   Nothing     selected (Esc, a click beside every box) is no place: the
 *               first [ from there leads to the box that was (hist.off).
 *               But if [ had led to that box, and a new index took it, the
 *               next one goes on (hist.taken): on a map that changes all
 *               the time it would lead there for ever
 *
 * Nothing of an index is held here: a box is its id and the ids of what it
 * is in, the view is measured from a box (camera_keep). One that is not on
 * the map is asked of its source, if that can bring it, and the mark stays
 * till it is here (hist.to). One that can't be had is stood in for by the
 * nearest box around it, and that is said (hist.stands_in).
 */

/* ---- what a place is kept as ---- */

/* where the view is, or is on its way to */
internal Camera camera_goal(View *v) {
    if (v->flying)
        return (Camera){ v->fly_s1, v->fly_cx1, v->fly_cy1, v->ring.on };
    f64 s = v->s, ox = v->ox, oy = v->oy;
    if (v->zoom_to > 0) { /* the wheel's glide, at its end (View_Draw) */
        f64 k = v->zoom_to / s;
        ox = v->zoom_x - (v->zoom_x - ox) * k;
        oy = v->zoom_y - (v->zoom_y - oy) * k;
        s = v->zoom_to;
    }
    if (s <= 0)
        return (Camera){ 0 };
    return (Camera){ s, (v->W / 2 - ox) / s, (v->H / 2 - oy) / s, v->ring.on };
}

internal b32 camera_same(Camera a, Camera b) {
    return a.ring == b.ring && fabs(a.s - b.s) < 1e-6 * a.s && fabs(a.cx - b.cx) * a.s < 0.5 &&
           fabs(a.cy - b.cy) * a.s < 0.5;
}

internal String8 place_id(Place *p, u32 k) {
    u32 from = k ? p->id_end[k - 1] : 0;
    return Str8(p->ids + from, p->id_end[k] - from);
}

/* the box itself; empty: none was selected */
internal String8 place_box(Place *p) {
    return p->id_count && p->has_box ? place_id(p, 0) : Str8(0, 0);
}

/* the box and what it is in, from the inside out, as many as there is room for */
internal void ids_keep(View *v, Place *p) {
    p->id_count = 0;
    p->has_box = v->sel.at != NONE;
    u32 used = 0;
    for (u32 node = v->sel.at; node != NONE && p->id_count < ArrayCount(p->id_end); node = N(v, node)->parent) {
        String8 id = N(v, node)->id;
        if (id.size > sizeof(p->ids) - used)
            break;
        MemCopy(p->ids + used, id.str, id.size);
        used += (u32)id.size;
        p->id_end[p->id_count++] = used;
    }
    String8 name = v->sel.at != NONE ? display_name(v, v->sel.at) : Str8(0, 0);
    p->name_len = (u32)text_cut(name, sizeof(p->name));
    MemCopy(p->name, name.str, p->name_len);
}

/* The view, measured from the box it is a view of: the innermost of the
 * place's own that has the window's middle in it and is not small in it, else
 * the whole map. So it shows the same after the map was laid out anew */
internal void camera_keep(View *v, Place *p, Camera c) {
    u32 of = v->ix->root;
    p->camera_of = NONE;
    for (u32 k = 0; k < p->id_count && !c.ring; k++) { /* (the ring is around the whole map) */
        u32 node = Idx_Find(v->ix, place_id(p, k));
        if (node == NONE)
            continue;
        Box64 b = v->box[node];
        b32 around = c.cx >= b.x && c.cx <= b.x + b.w && c.cy >= b.y && c.cy <= b.y + b.h;
        b32 large = b.w * c.s >= v->W / 4 || b.h * c.s >= v->H / 4;
        if (around && large) {
            of = node;
            p->camera_of = k;
            break;
        }
    }
    p->from = v->box[of];
    p->box = p->has_box ? v->box[v->sel.at] : p->from;
    p->camera = c;
}

/* false: the box it was measured from is gone */
internal b32 camera_back(View *v, Place *p, Camera *c) {
    u32 of = p->camera_of == NONE ? v->ix->root : Idx_Find(v->ix, place_id(p, p->camera_of));
    if (of == NONE || p->camera.s <= 0)
        return b_false;
    Box64 now = v->box[of], was = p->from;
    *c = p->camera;
    u32 at = p->has_box && p->id_count ? Idx_Find(v->ix, place_id(p, 0)) : NONE;
    b32 stands = at != NONE && MemMatch(&v->box[at], &p->box, sizeof(p->box));
    if (stands)
        return b_true; /* it is where it was: what grew or shrank is elsewhere */
    c->cx += now.x - was.x;
    c->cy += now.y - was.y;
    if (was.w > 0 && was.h > 0 && now.w > 0 && now.h > 0 && (was.w != now.w || was.h != now.h)) {
        /* it is of another size: the same part of it, as large in the window */
        c->cx = now.x + (p->camera.cx - was.x) / was.w * now.w;
        c->cy = now.y + (p->camera.cy - was.y) / was.h * now.h;
        c->s = p->camera.s * Max(was.w / now.w, was.h / now.h);
    }
    return b_true;
}

/* the cell a text's cursor is on, by its key and which of those with it */
internal void spot_keep(EditorText *tx, PlaceSpot *spot) {
    MemZero(spot, offsetof(PlaceSpot, key));
    if (!tx->shown)
        return;
    spot->cur = tx->cur;
    spot->row = text_row_of(tx, tx->cur);
    spot->scroll = tx->scroll;
    spot->across = tx->across;
    u32 cell = editor_cur_cell(tx);
    String8 key = cell != NONE ? tx->page.cells[cell].key : Str8(0, 0);
    if (!key.size || key.size > sizeof(spot->key))
        return;
    MemCopy(spot->key, key.str, key.size);
    spot->key_len = (u32)key.size;
    spot->nth = editor_cells_with(tx, key, tx->page.cell_count - cell);
}

/* the cursor on it again, and the text scrolled as it was: as far down from there */
internal void spot_back(EditorText *tx, PlaceSpot const *spot) {
    if (!tx->shown)
        return;
    String8 key = Str8((u8 *)spot->key, spot->key_len);
    PagePos at = Page_Clamp(&tx->page, spot->cur);
    u32 cell = Page_CellAt(&tx->page, at);
    b32 stands = cell != NONE && Str8Match(tx->page.cells[cell].key, key);
    b32 lost = b_false;
    if (key.size && !stands) {
        cell = editor_cell_with(tx, key, spot->nth);
        lost = cell == NONE;
        if (!lost)
            at = (PagePos){ tx->page.cells[cell].line, tx->page.cells[cell].col };
    }
    if (!text_sees(tx, at.line))
        at = text_home(tx, b_false);
    tx->sel.line = 0;
    tx->cur = at;
    tx->unsure = lost; /* (another value may stand there now: e asks first) */
    tx->scroll = Max(0.0f, spot->scroll + (f32)text_row_of(tx, at) - (f32)spot->row);
    tx->across = spot->across;
}

internal void page_keep(View *v, PlacePage *p) {
    Editor *e = &v->editor;
    if (e->back.page_on) { /* not here yet: it is still as it was when it was left */
        *p = e->back.page;
        return;
    }
    p->k = e->pager.k;
    p->to_come = e->pager.waiting && !e->pager.again;
    p->at_end = !p->to_come && pager_ends(v) && e->pager.k == e->pager.pages && editor_at_end(v, &e->text);
    p->still = e->text.still;
    spot_keep(&e->text, &p->spot);
    if (p->to_come) { /* what is in the window is of the page before */
        MemZero(&p->spot, offsetof(PlaceSpot, key));
        p->spot.key_len = e->text.want_len;
        MemCopy(p->spot.key, e->text.want, e->text.want_len);
        p->still = !e->text.want_len;
    }
    if (e->find.all_len) { /* a page of what was found in the tab: the one the search began on */
        p->k = e->find.back_k;
        p->at_end = p->still = b_false;
        MemZero(&p->spot, offsetof(PlaceSpot, key));
        p->spot.cur = e->find.back;
        p->spot.key_len = e->find.back_key_len;
        MemCopy(p->spot.key, e->find.back_key, e->find.back_key_len);
        p->spot.row = e->find.back.line ? e->find.back.line - 1 : 0;
        p->spot.scroll = Max(0.0f, (f32)p->spot.row - (f32)editor_rows(v, &e->text) / 2);
    }
}

internal void panel_keep(View *v, PlacePanel *p) {
    EditorPanel *pn = &v->editor.panel;
    if (v->editor.back.panel_on) {
        *p = v->editor.back.panel;
        return;
    }
    p->shown = pn->text.shown && pn->known;
    p->focused = p->shown && pn->focused;
    p->part_len = pn->part_len;
    MemCopy(p->part, pn->part, pn->part_len);
    p->seen_len = pn->seen_len;
    MemCopy(p->seen, pn->seen, pn->seen_len);
    p->open_count = pn->open_count;
    MemCopy(p->open, pn->open, pn->open_count * sizeof(pn->open[0]));
    spot_keep(&pn->text, &p->spot);
}

/* The place at the mark, as it is now, with the view that is given: called
 * before anything of it changes. Not when what is in the window isn't it */
internal void history_keep_as(View *v, Camera c) {
    History *h = &v->hist;
    if (!v->ix || v->ix->root == NONE || !h->count || h->off || h->stands_in || c.s <= 0)
        return;
    Place *p = &h->places[h->at];
    u64 of = p->camera_of < p->id_count ? Str8Hash(place_id(p, p->camera_of)) : 0;
    ids_keep(v, p);
    b32 of_it = (p->camera_of < p->id_count ? Str8Hash(place_id(p, p->camera_of)) : 0) == of;
    /* (a map laid out anew under a view that nobody moved: it is still the view of the box as it was) */
    if (!of_it || !camera_same(p->camera, c))
        camera_keep(v, p, c);
    p->read = v->read;
    String8 grain = grain_name(v);
    p->grain_len = grain.size <= sizeof(p->grain) ? (u32)grain.size : 0;
    MemCopy(p->grain, grain.str, p->grain_len);
    p->editor = v->editor.open;
    if (!p->editor)
        return;
    b32 reads = v->sel.at == NONE || editor_reads(v, v->sel.at);
    p->read_len = reads ? v->editor.id_len : 0;
    MemCopy(p->read_id, v->editor.id, p->read_len);
    p->focused = v->editor.focused;
    p->tab_len = v->editor.tab.name_len;
    MemCopy(p->tab, v->editor.tab.name, p->tab_len);
    page_keep(v, &p->page);
    panel_keep(v, &p->panel);
}

internal void history_keep(View *v) {
    history_keep_as(v, camera_goal(v));
}

/* ---- steps ---- */

internal void history_clear(View *v) {
    History *h = &v->hist;
    h->count = h->at = 0;
    h->to = h->cut_for = NONE;
    h->off = h->led = h->stands_in = h->follows = b_false;
    v->editor.back.page_on = v->editor.back.panel_on = b_false;
}

/* A new place behind the mark, and the mark on it; what lay forward goes.
 * The one that is left has been kept */
internal void history_add(View *v) {
    History *h = &v->hist;
    u32 next = h->at + 1;
    if (next == MAX_HISTORY) { /* full: the oldest goes */
        MemMove(&h->places[0], &h->places[1], (MAX_HISTORY - 1) * sizeof(h->places[0]));
        next--;
    }
    MemZero(&h->places[next], sizeof(h->places[next]));
    h->at = next;
    h->count = next + 1;
    h->to = h->cut_for = NONE;
    h->off = h->led = h->stands_in = h->follows = b_false;
    v->editor.back.page_on = v->editor.back.panel_on = b_false;
}

/* where one is before the first step is a place, too, though nothing may be selected */
internal void history_begin(View *v) {
    History *h = &v->hist;
    if (h->count)
        return;
    MemZero(&h->places[0], sizeof(h->places[0]));
    h->count = 1;
    h->at = 0;
}

internal void history_step_from(View *v, Camera c) {
    if (!v->ix || v->ix->root == NONE || c.s <= 0)
        return;
    history_begin(v);
    history_keep_as(v, c);
    history_add(v);
}

/* the reader goes somewhere else: called while everything is still as it was */
internal void history_step(View *v) {
    if (!v->hist.moves)
        history_step_from(v, camera_goal(v));
}

/* a key has taken the view elsewhere, the selection staying: `was` is where it was. The same view again is no step */
internal void history_viewed(View *v, Camera was) {
    if (!v->hist.moves && !camera_same(was, camera_goal(v)))
        history_step_from(v, was);
}

/* another box is about to be selected, or none (select_node) */
internal void history_selects(View *v, u32 node) {
    History *h = &v->hist;
    if (h->moves || !v->ix || node == v->sel.at)
        return;
    if (node == NONE) {
        history_begin(v);
        history_keep(v);
        h->off = b_true;
        h->taken = b_false;
        return;
    }
    b32 back = h->off && h->count && Str8Match(place_box(&h->places[h->at]), N(v, node)->id);
    if (back)
        h->off = h->led = h->stands_in = b_false; /* the box that was selected last, again: one is there still */
    else
        history_step(v);
}

/* ---- back to a place ---- */

/* the page that was asked for is here: to where the reader was on it */
internal void history_page_came(View *v) {
    Editor *e = &v->editor;
    if (!e->back.page_on)
        return;
    e->back.page_on = b_false;
    PlacePage const *p = &e->back.page;
    if (p->at_end && pager_ends(v)) {
        editor_to_end(v, &e->text);
    } else if (p->spot.cur.line) { /* (else it was never read: it stands where it opened) */
        spot_back(&e->text, &p->spot);
    }
    e->text.still = p->still;
    e->find.start = e->text.cur;
    e->panel.at_once = b_true; /* what the panel says of it, without a rest */
}

/* and the panel's answer about what the cursor is on */
internal void history_panel_came(View *v) {
    Editor *e = &v->editor;
    if (!e->back.panel_on || e->back.page_on)
        return;
    e->back.panel_on = b_false;
    EditorPanel *pn = &e->panel;
    PlacePanel const *p = &e->back.panel;
    if (!pn->text.shown || !p->shown)
        return;
    pn->seen_len = p->seen_len;
    MemCopy(pn->seen, p->seen, p->seen_len);
    parts_hide(v);
    editor_wrap(v);
    spot_back(&pn->text, &p->spot);
    pn->focused = p->focused;
}

/* the editor as it was at the place */
internal void editor_back(View *v, Place const *p) {
    Editor *e = &v->editor;
    if (!p->editor) {
        if (e->open)
            editor_close(v);
        return;
    }
    if (!e->open) {
        tab_none(v);
        e->open = b_true;
        e->focused = p->focused;
        e->placed = e->moved;
        editor_stand(v);
    }
    u32 node = p->read_len ? Idx_Find(v->ix, Str8((u8 *)p->read_id, p->read_len)) : NONE;
    if (node == NONE) { /* there was nothing to read in the box selected: the next frame says so */
        if (p->read_len && !p->has_box)
            editor_close(v); /* or what it read is not on the map: no other in its place */
        return;
    }

    /* the tab and the page: what is there already isn't asked for anew */
    String8 tab = Str8((u8 *)p->tab, p->tab_len);
    b32 here = editor_reads(v, node) && Str8Match(tab, editor_tab(v)) && !e->find.all_len && !e->gone &&
               e->pager.k == p->page.k && e->text.shown && !e->pager.waiting && !p->page.to_come;
    e->gone = b_false; /* (it is on the map: asked for as any other) */
    if (!here) {
        ArenaTemp t = ScratchGet(0, 0);
        Tab *tabs;
        u32 count = node_tabs(v, node, t.arena, &tabs);
        u32 which = Tab_Named(tabs, count, tab);
        b32 same_tab = !count ? !tab.size : which != NONE;
        if (which != NONE) {
            editor_set_id(v, N(v, node)->id);
            tab_open(v, &tabs[which], p->page.at_end ? 0 : p->page.k);
        } else {
            editor_aim(v, node);
            if (same_tab && p->page.k > 1 && editor_reads(v, node))
                pager_go(v, Min(p->page.k, e->pager.pages));
        }
        ScratchRelease(t);
        if (!same_tab || !editor_reads(v, node))
            return; /* that tab is gone: where the box opens by itself */
    }
    if (p->page.to_come) { /* it had not come when it was left: as whoever asked for it wanted it */
        e->text.want_len = p->page.spot.key_len;
        MemCopy(e->text.want, p->page.spot.key, p->page.spot.key_len);
    } else {
        e->back.page = p->page;
        e->back.page_on = b_true;
        if (!e->pager.waiting || e->pager.again)
            history_page_came(v);
    }
    EditorPanel *pn = &e->panel;
    pn->part_len = p->panel.part_len;
    MemCopy(pn->part, p->panel.part, p->panel.part_len);
    pn->open_count = p->panel.open_count;
    MemCopy(pn->open, p->panel.open, p->panel.open_count * sizeof(pn->open[0]));
    parts_hide(v);
    if (!p->panel.shown || !e->tab.panel || pn->closed)
        return;
    e->back.panel = p->panel;
    e->back.panel_on = b_true;
    if (!e->back.page_on && panel_of_cursor(v) && !pn->stale && !pn->waiting)
        history_panel_came(v);
}

/* The place at the mark, shown: its box is on the map, or it had none */
internal void history_show(View *v) {
    History *h = &v->hist;
    Place *p = &h->places[h->at];
    String8 box = place_box(p);
    u32 node = box.size ? Idx_Find(v->ix, box) : NONE;
    h->off = h->stands_in = h->follows = b_false;
    h->to = NONE;
    v->editor.back.page_on = v->editor.back.panel_on = b_false;
    h->moves = b_true;
    select_node(v, node);
    h->moves = b_false;
    h->led = b_true;
    editor_back(v, p);
    v->fitted = b_true;
    if (v->full_w > 0) /* (the map's room is another with the editor open or closed, and the view goes by it) */
        editor_map_room(v, &v->W, &v->H);
    Camera c;
    v->fling_vx = v->fling_vy = 0;
    v->zoom_to = 0;
    if (camera_back(v, p, &c)) {
        if (c.ring != v->ring.on) { /* it was seen the other way */
            ring_turn(v, c.ring, b_false);
            h->moves = b_true;
            ring_switch(v);
            h->moves = b_false;
        }
        fly_to(v, c.s, c.cx, c.cy);
        v->read = p->read; /* (the wheel reads on, if that is where the text was read) */
        camera_keep(v, p, c);
    } else if (node != NONE) {
        look_at(v, node, 0, b_true);
    }
}

/* its box is not to be had: the nearest around it that is, and which one was meant */
internal void history_stand_in(View *v) {
    History *h = &v->hist;
    Place *p = &h->places[h->at];
    u32 node = NONE;
    for (u32 k = 1; k < p->id_count && node == NONE; k++)
        node = Idx_Find(v->ix, place_id(p, k));
    if (node == NONE)
        node = v->ix->root;
    h->to = NONE;
    h->off = h->follows = b_false;
    v->editor.back.page_on = v->editor.back.panel_on = b_false;
    h->moves = b_true;
    select_node(v, node);
    h->moves = b_false;
    h->led = h->stands_in = v->fitted = b_true;
    look_at(v, node, 0, b_true);
    ArenaTemp t = ScratchGet(0, 0);
    View_Toast(v, Str8F(t.arena, TRF("%.*s is not on the map now: this is what it was in"), (int)p->name_len, p->name),
               v->now);
    ScratchRelease(t);
}

/* is the place of another grain than the map is cut at now, and one it can be cut at? */
internal b32 cut_otherwise(View *v, Place *p) {
    String8 grain = Str8(p->grain, p->grain_len);
    if (!grain.size || Str8Match(grain, grain_name(v)))
        return b_false;
    for (u32 i = 0; i < v->grain_count; i++)
        if (Str8Match(v->grains[i], grain))
            return b_true;
    return b_false;
}

/* To a place of the list: at once if its box is here, else when its source has brought it, or the map is cut so. The
 * place that is left has been kept */
internal void history_to(View *v, u32 at) {
    History *h = &v->hist;
    if (at >= h->count || !v->ix || v->ix->root == NONE)
        return;
    h->cut_for = NONE;
    if (cut_otherwise(v, &h->places[at])) {
        View_AskedDrop(v);
        h->cut_for = at;
        command(v, VCmd_Grain, Str8(0, 0), 0, Str8(h->places[at].grain, h->places[at].grain_len));
        return; /* on from there when the map is cut so (View_GrainCame) */
    }
    String8 box = place_box(&h->places[at]);
    b32 here = !box.size ? !h->places[at].has_box : Idx_Find(v->ix, box) != NONE;
    if (!here && box.size && source_finds(v) && seek_id(v, box)) {
        h->to = at;
        ArenaTemp t = ScratchGet(0, 0);
        View_Toast(v, Str8F(t.arena, TRF("asking %.*s\xe2\x80\xa6"), Str8Expand(source_name(v, t.arena))), v->now);
        ScratchRelease(t);
        return;
    }
    View_AskedDrop(v);
    h->at = at;
    if (here)
        history_show(v);
    else
        history_stand_in(v);
}

internal void history_jump(View *v, u32 at) {
    history_keep(v);
    history_to(v, at);
}

internal void history_go(View *v, int dir) {
    History *h = &v->hist;
    u32 awaited = h->cut_for != NONE ? h->cut_for : h->to; /* (one that is not here yet is passed over) */
    u32 from = awaited != NONE ? awaited : h->at;
    b32 none = h->off && !h->taken && awaited == NONE; /* nothing is selected: back is the box that was */
    b32 can = dir < 0 ? h->count && (from || none) : from + 1 < h->count;
    if (!can) {
        View_Toast(v, dir < 0 ? TR("nothing further back") : TR("nothing further on"), v->now);
        return;
    }
    history_jump(v, dir < 0 ? (none ? from : from - 1) : from + 1);
}

/* what was asked for has come, or won't. False: it was not for [ or ] */
internal b32 history_asked(View *v, u32 to, b32 came) {
    if (to == NONE || to >= v->hist.count)
        return b_false;
    v->hist.at = to;
    if (came)
        history_show(v);
    else
        history_stand_in(v);
    return b_true;
}

/* A new index has taken the selection away: the place was kept before it came */
internal void history_index_came(View *v, b32 had_selection) {
    History *h = &v->hist;
    if (!had_selection || v->sel.at != NONE || !h->count)
        return;
    h->off = b_true;
    h->taken = h->led;
}

/* The box that was asked for by a link or a search is here, and is selected already: the reader's step ends */
internal void history_came_to(View *v) {
    History *h = &v->hist;
    if (!h->count)
        return;
    b32 there = Str8Match(place_box(&h->places[h->at]), v->sel_id) && !v->editor.sought.on;
    if (there)
        h->off = h->stands_in = b_false; /* it is the box the reader was on, which had gone meanwhile */
    else
        history_add(v);
}

/* Follow mode goes to what changed. However often it does, that is one step: [ leads to where the reader was before */
internal void history_follow(View *v, u32 node) {
    History *h = &v->hist;
    if (node == NONE)
        return;
    if (h->follows) {
        h->off = b_false;
        h->moves = b_true;
        select_node(v, node);
        h->moves = b_false;
    } else {
        u32 before = v->sel.at;
        select_node(v, node);
        h->follows = node != before;
    }
    look_at(v, node, 0, v->W > 0);
}

/* ---- another grain ----
 * That is a step, too: [ over it cuts the map as it was. The app does that (VCmd_Grain), on the same connection or by
 * opening the project again, and says when it is done */

void View_SamePlace(View *v, b32 same_cut) {
    v->hist.stays = b_true;
    v->hist.same_cut = same_cut;
}

String8 View_CutFor(View *v) {
    return v->hist.cut_for != NONE ? place_box(&v->hist.places[v->hist.cut_for]) : Str8(0, 0);
}

b32 View_GrainCame(View *v, String8 chosen) {
    History *h = &v->hist;
    if (!v->ix || v->ix->root == NONE)
        return b_false;
    u32 back = h->cut_for;
    h->cut_for = NONE;
    if (back != NONE) {
        if (cut_otherwise(v, &h->places[back])) { /* it could not be cut so, and one stays; why was said */
            return v->sel.at != NONE;
        }
        history_to(v, back); /* (what is left was kept before the map was cut) */
        return b_true;
    }
    b32 other = h->count && !Str8Match(Str8(h->places[h->at].grain, h->places[h->at].grain_len), grain_name(v));
    if (other)
        history_add(v);
    u32 node = chosen.size ? Idx_Find(v->ix, chosen) : NONE;
    if (node == NONE)
        return b_false;
    h->moves = other; /* (what was selected is so still: the same step) */
    go_to(v, node, b_false);
    h->moves = b_false;
    v->fitted = b_true;
    return b_true;
}

/* for a script: the list, the mark, and what is under way */
internal void history_state(View *v, Out *o) {
    History *h = &v->hist;
    OutF(o, "history %u %u%s%s%s\n", h->count, h->at, h->off ? " off" : "", h->stands_in ? " stands-in" : "",
         h->to != NONE ? " asking" : "");
}
