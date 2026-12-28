/*
 * The editor's panel: what more there is to say about the cell the cursor
 * is on (docs/remote.md, a tab with the flag `panel`). It is a text like
 * the page beside it, with links and values of its own, asked for when the
 * cursor has rested, and shown only if there is something to say.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

#define PANEL_ROOM  3   /* rows in sight after the one it opens at */
#define PANEL_AFTER 0.2 /* seconds the cursor rests on a cell before it is asked about */

/* ---- what is hidden, shown (docs/remote.md) ----
 * It is in the panel's text and nowhere else, and goes with that: what a
 * source shows once can't be told from the rest of its text */

/* it is hidden again: the text that has it goes at once, and the panel is asked for without it */
internal void panel_hide(View *v) {
    EditorPanel *p = &v->editor.panel;
    if (p->holds) {
        if (v->editor.cell.in_panel)
            editor_value_drop(v); /* (a value being typed for it: its id may say the old one) */
        editor_drop_page(&p->text);
        p->text.sel.line = 0;
        p->text.selecting = b_false;
        p->stale = b_true;
    }
    p->show = p->holds = b_false;
}

/* what it says is no longer looked at as its answer, though it stays to be read till the next one is here */
internal void panel_ask_anew(View *v) {
    panel_hide(v);
    EditorPanel *p = &v->editor.panel;
    p->focused = p->waiting = p->stale = p->known = p->resting = p->at_once = p->leads = b_false;
    p->key_len = p->rest_len = 0;
}

/* it says nothing any more. Its room beside the page stays, that is the reader's (panel.closed) */
internal void panel_drop(View *v) {
    editor_drop_page(&v->editor.panel.text);
    panel_ask_anew(v);
}

/* put away, or brought back; kept in the settings */
internal void panel_set_closed(View *v, b32 closed) {
    v->editor.panel.closed = closed;
    v->editor.panel.focused = b_false;
    command(v, VCmd_Setting, Str8Lit("editor-panel"), 1, closed ? Str8Lit("closed") : Str8(0, 0));
}

/* the text that has the keys: the panel's once it was entered, else the page's */
internal EditorText *editor_keys_text(View *v) {
    b32 panel = v->editor.panel.focused && v->editor.panel.text.shown;
    return panel ? &v->editor.panel.text : &v->editor.text;
}

/* is it about that cell: the key, and which of those with it? */
internal b32 panel_about(EditorPanel *p, String8 key, u32 nth) {
    return p->known && p->nth == nth && Str8Match(key, Str8(p->key, p->key_len));
}

/* What the panel is to be about now: the key of the cell under the cursor
 * and which of those with it that is (PageCell); empty for the tab as a whole. False if nothing is asked: no such tab, its
 * page not here, or another place on it than the value being typed is for */
internal b32 panel_subject(View *v, String8 *key, u32 *nth) {
    Editor *e = &v->editor;
    *key = Str8(0, 0);
    *nth = NONE;
    if (!e->open || e->nothing || e->gone || !e->tab.panel || e->panel.closed || !e->text.shown ||
        (e->pager.waiting && !e->pager.again))
        return b_false;
    u32 cell = editor_cur_cell(&e->text);
    if (cell != NONE) {
        *key = e->text.page.cells[cell].key;
        *nth = e->text.page.cells[cell].nth;
    }
    return key->size <= sizeof(e->panel.key) && (!e->cell.typing || panel_about(&e->panel, *key, *nth));
}

/* is the reader still on the cell that they had shown? */
internal void panel_hide_left(View *v) {
    EditorPanel *p = &v->editor.panel;
    if (!p->show && !p->holds)
        return;
    String8 key;
    u32 nth;
    if (!panel_subject(v, &key, &nth) || nth != p->show_nth || !Str8Match(key, Str8(p->show_key, p->show_len)))
        panel_hide(v);
}

/* the reader wants to see what is hidden on the cell the page's cursor is on: the panel is asked for with it */
internal void panel_show(View *v) {
    EditorPanel *p = &v->editor.panel;
    String8 key;
    u32 nth;
    panel_hide_left(v);
    if (p->show || !panel_subject(v, &key, &nth))
        return;
    MemCopy(p->show_key, key.str, key.size);
    p->show_len = (u32)key.size;
    p->show_nth = nth;
    p->show = p->stale = p->at_once = b_true;
}

/* is something hidden under a text's cursor, or at a place in it, that isn't shown yet? */
internal b32 panel_can_show(View *v, EditorText *tx, PagePos at) {
    return tx->shown && v->editor.tab.panel && !v->editor.panel.closed && !v->editor.gone && !v->editor.panel.show &&
           Page_HidesAt(&tx->page, at);
}

/* does the panel say what it has to say about that already? */
internal b32 panel_has(View *v, String8 key, u32 nth) {
    return !v->editor.panel.stale && panel_about(&v->editor.panel, key, nth);
}

/* is it about the cell the page's cursor is on? */
internal b32 panel_of_cursor(View *v) {
    u32 cell = v->editor.text.shown ? editor_cur_cell(&v->editor.text) : NONE;
    PageCell *c = cell == NONE ? 0 : &v->editor.text.page.cells[cell];
    return c && panel_about(&v->editor.panel, c->key, c->nth);
}

/* The page came again, and the reader is on the cell they were on, which the
 * panel is about. A row that came above with the same key makes another
 * number of it, and no other cell */
internal void panel_cell_moved(View *v) {
    EditorText *tx = &v->editor.text;
    u32 cell = tx->shown && !tx->unsure ? editor_cur_cell(tx) : NONE;
    if (cell != NONE && Str8Match(tx->page.cells[cell].key, Str8(v->editor.panel.key, v->editor.panel.key_len)))
        v->editor.panel.nth = v->editor.panel.show_nth = tx->page.cells[cell].nth; /* (shown is only what is on it) */
}

/* seconds until it is due to ask about `key`: at once about what it shows (it changed), or what a link led to, else when
 * the cursor has rested */
internal f64 panel_wait(View *v, String8 key, u32 nth, f64 now) {
    EditorPanel *p = &v->editor.panel;
    if (p->at_once || panel_about(p, key, nth))
        return 0;
    if (!p->resting || nth != p->rest_nth || !Str8Match(key, Str8(p->rest, p->rest_len)))
        return PANEL_AFTER;
    return Max(0.0, PANEL_AFTER - (now - p->rest_t0));
}

void View_PanelTick(View *v, f64 now) {
    if (asked_due(v))
        asked_go(v);
    EditorPanel *p = &v->editor.panel;
    panel_hide_left(v);
    String8 key;
    u32 nth;
    if (!panel_subject(v, &key, &nth)) {
        p->resting = b_false;
        return;
    }
    if (!p->resting || nth != p->rest_nth || !Str8Match(key, Str8(p->rest, p->rest_len))) {
        MemCopy(p->rest, key.str, key.size);
        p->rest_len = (u32)key.size;
        p->rest_nth = nth;
        p->rest_t0 = now;
        p->resting = b_true;
    }
    if (panel_has(v, key, nth))
        p->at_once = b_false; /* (it was there already) */
    /* the page first, if that is asked for again: the cell may be gone from it */
    if (p->waiting || v->editor.pager.waiting || panel_has(v, key, nth) || panel_wait(v, key, nth, now) > 0)
        return;
    ViewCmd *c = command(v, VCmd_Panel, editor_id(v), v->editor.pager.k, editor_tab(v));
    c->key = Str8Copy(v->cmd_arena, key);
    c->nth = nth;
    c->shown = p->show;
    p->at_once = b_false;
    p->waiting = b_true;
    p->stale = b_false;
}

/* seconds until View_PanelTick has something to do; < 0: nothing */
internal f64 panel_next(View *v, f64 now) {
    if (asked_due(v))
        return 0;
    String8 key;
    u32 nth;
    if (!panel_subject(v, &key, &nth) || v->editor.panel.waiting || v->editor.pager.waiting || panel_has(v, key, nth))
        return -1;
    return panel_wait(v, key, nth, now);
}

/* An answer. About another cell than the cursor is on by now it is dropped,
 * and the one it is on is asked about in its turn. But what is shown may
 * have been asked for again by it, and is still the old: that stays to be
 * asked for. No text: nothing to say */
/* some of what comes after the cursor's row is in sight with it: what is said of a field may go on under it */
internal void panel_room_after(View *v, EditorText *tx) {
    u32 rows = editor_rows(v, tx), at = text_row_of(tx, tx->cur);
    if (rows > PANEL_ROOM * 2 && at + 1 + PANEL_ROOM > (u32)tx->scroll + rows)
        tx->scroll = (f32)(at + 1 + PANEL_ROOM - rows); /* (drawing holds it to the end) */
}

/* the panel's first cell with a KEY, in the part that is shown; to_do: one that leads somewhere or can be changed. NONE: none */
internal u32 panel_cell_of(EditorPanel *p, String8 key, b32 to_do) {
    Page *page = &p->text.page;
    for (u32 c = 0; c < page->cell_count; c++) {
        PageCell *k = &page->cells[c];
        b32 does = k->edit.size > 0;
        for (u32 l = 0; l < page->link_count && !does; l++)
            does = page->links[l].line == k->line && page->links[l].col == k->col;
        b32 other_part = p->hide && p->part_count && !part_has(p, k->line);
        if (Str8Match(k->key, key) && (does || !to_do) && !other_part)
            return c;
    }
    return NONE;
}

internal void panel_put(View *v, PageAsk const *of, PageAnswer const *answer) {
    EditorPanel *p = &v->editor.panel;
    p->waiting = b_false;
    panel_hide_left(v);
    String8 key;
    u32 nth;
    b32 unasked = of->shown && !p->show; /* the reader has had it hidden since */
    if (!panel_subject(v, &key, &nth) || nth != of->nth || !Str8Match(key, of->key) || unasked) {
        p->stale = b_true;
        return;
    }
    b32 same = panel_about(p, key, nth) || (p->leads && p->focused);
    p->leads = b_false;
    if (!same)
        p->seen_len = 0; /* about another thing it begins with the first of its parts */
    ArenaTemp t = ScratchGet(0, 0);
    ReaderPlace was = editor_place(v, &p->text, t.arena); /* before it goes */
    editor_drop_page(&p->text);
    MemCopy(p->key, key.str, key.size);
    p->key_len = (u32)key.size;
    p->nth = nth;
    p->known = b_true;
    p->holds = of->shown;
    if (p->show && !of->shown)
        p->stale = b_true; /* asked for before they wanted to see it */
    if (answer && answer->text.size) {
        PageAnswer stops = *answer;
        stops.stops = b_true;
        editor_text_make(&p->text, &stops);
        parts_make(v);
        editor_wrap(v);
    } else {
        p->focused = b_false;
    }
    if (v->editor.cell.typing && v->editor.cell.in_panel) {
        editor_value_keep(v, &p->text);
    } else if (same && p->text.shown) {
        editor_place_back(v, &p->text, &was);
        if (!text_sees(&p->text, p->text.cur.line)) { /* (what they were on isn't shown any more) */
            p->text.cur = text_home(&p->text, b_false);
            p->text.unsure = b_true;
        }
    } else {
        p->text.sel.line = 0;
        p->text.scroll = 0;
        p->text.cur = p->text.shown ? text_home(&p->text, b_false) : (PagePos){ 0 };
        /* it opens where it speaks of what the page's cursor is on */
        u32 field = p->text.shown && key.size ? panel_cell_of(p, key, b_false) : NONE;
        if (field != NONE) {
            parts_open_to(v, p->text.page.cells[field].line);
            editor_wrap(v);
            editor_cursor_to(v, &p->text, (PagePos){ p->text.page.cells[field].line, p->text.page.cells[field].col });
            panel_room_after(v, &p->text);
        }
        /* the reader is in it, and it is about something else now: what they were on went from the page */
        p->text.unsure = p->focused;
    }
    history_panel_came(v);
    ScratchRelease(t);
}

/* The KEY of what the reader is on in the panel: that of the cell under the
 * cursor, or on a row that holds others and has none, of the first of them
 * (a struct is its fields) */
internal String8 panel_key_meant(EditorPanel *p) {
    u32 on = p->text.shown ? editor_cur_cell(&p->text) : NONE;
    Page *page = &p->text.page;
    if (on != NONE && page->cells[on].key.size)
        return page->cells[on].key;
    u32 line = p->text.cur.line;
    if (!p->text.shown || !p->inner || line < 1 || line > page->lines || !p->inner[line])
        return Str8(0, 0);
    for (u32 c = page->cells_from[line]; c < page->cells_from[line + p->inner[line] + 1]; c++) {
        if (page->cells[c].key.size)
            return page->cells[c].key;
    }
    return Str8(0, 0);
}

/* The reader goes to a cell of the panel, by a click or a key: the page's
 * cursor goes along, to the nearest cell with its KEY, so that there is one
 * thing the two are about. What the panel says is asked for anew, as it may
 * say more of that; its part, its open rows and the reader's place in it
 * stay. A KEY the page has not: its cursor stays, and its light is pale */
internal void panel_lead(View *v) {
    EditorPanel *p = &v->editor.panel;
    EditorText *page = &v->editor.text;
    u32 on = p->focused ? editor_cur_cell(&p->text) : NONE, now = page->shown ? editor_cur_cell(page) : NONE;
    if ((on == NONE && !panel_key_meant(p).size) || !page->shown || v->editor.cell.typing || v->editor.gone)
        return;
    String8 key = panel_key_meant(p);
    if (!key.size || (now != NONE && Str8Match(page->page.cells[now].key, key)))
        return;
    u32 best = NONE, away = ~0u;
    for (u32 c = 0; c < page->page.cell_count; c++) {
        PageCell *k = &page->page.cells[c];
        u32 d = k->line > page->cur.line ? k->line - page->cur.line : page->cur.line - k->line;
        if (d < away && Str8Match(k->key, key) && text_sees(page, k->line)) {
            best = c;
            away = d;
        }
    }
    if (best == NONE)
        return;
    editor_cursor_to(v, page, (PagePos){ page->page.cells[best].line, page->page.cells[best].col });
    p->leads = b_true;
}

/* ---- keys ---- */

/* the link of a text under its cursor; NONE if none */
internal u32 editor_cur_link(EditorText *tx) {
    for (u32 k = 0; tx->shown && k < tx->page.link_count; k++) {
        PageLink *l = &tx->page.links[k];
        if (l->line == tx->cur.line && tx->cur.col >= l->col && tx->cur.col < l->col + l->len)
            return k;
    }
    return NONE;
}

/* Enter on the page: into the panel, to its first link or value. Only when
 * it is about the cell the cursor is on: it may still be the last one's */
internal void panel_enter(View *v) {
    EditorPanel *p = &v->editor.panel;
    String8 key;
    u32 nth;
    b32 kept = v->editor.gone && p->text.shown; /* no more is asked, and it can still be read */
    if (!kept && (!p->text.shown || !panel_subject(v, &key, &nth) || !panel_about(p, key, nth)))
        return;
    p->focused = b_true;
    p->text.unsure = b_false;
    Page *page = &p->text.page;
    /* to what the page's cursor is on, if the panel has it; else to the first that is a link or a value */
    u32 field = !kept && key.size ? panel_cell_of(p, key, b_true) : NONE;
    if (field != NONE) {
        parts_open_to(v, page->cells[field].line);
        editor_wrap(v);
        p->text.cur = (PagePos){ page->cells[field].line, page->cells[field].col };
        editor_show_cursor(v, &p->text);
        return;
    }
    for (u32 c = 0; c < page->cell_count; c++) {
        if (!text_sees(&p->text, page->cells[c].line))
            continue;
        p->text.cur = (PagePos){ page->cells[c].line, page->cells[c].col };
        if (page->cells[c].edit.size || editor_cur_link(&p->text) != NONE) {
            editor_show_cursor(v, &p->text);
            return;
        }
    }
    editor_cursor_to(v, &p->text, text_home(&p->text, b_false));
}

/* Enter in the panel: what the cursor is on is followed, or a new value begun for it */
internal void panel_take(View *v) {
    EditorText *tx = &v->editor.panel.text;
    u32 link = editor_cur_link(tx);
    if (link != NONE)
        editor_follow(v, tx, link);
    else if (panel_can_show(v, tx, tx->cur))
        panel_show(v);
    else if (editor_editable(tx) != NONE)
        editor_value_begin(v);
}
