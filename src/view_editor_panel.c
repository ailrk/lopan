/*
 * The editor's panel: what more there is to say about the cell the cursor
 * is on (docs/remote.md, a tab with the flag `panel`). It is a text like
 * the page beside it, with links and values of its own, asked for when the
 * cursor has rested, and shown only if there is something to say.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

#define PANEL_AFTER 0.2 /* seconds the cursor rests on a cell before it is asked about */

/* what it says is no longer looked at as its answer, though it stays to be read till the next one is here */
internal void panel_ask_anew(View *v) {
    EditorPanel *p = &v->editor.panel;
    p->focused = p->waiting = p->stale = p->known = p->resting = b_false;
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

/* What the panel is to be about now: the key of the cell under the cursor,
 * empty for the tab as a whole. False if nothing is asked: no such tab, its
 * page not here, or another place on it than the value being typed is for */
internal b32 panel_subject(View *v, String8 *key) {
    Editor *e = &v->editor;
    *key = Str8(0, 0);
    if (!e->open || e->gone || !e->tab.panel || e->panel.closed || !e->text.shown ||
        (e->pager.waiting && !e->pager.again))
        return b_false;
    u32 cell = editor_cur_cell(&e->text);
    if (cell != NONE)
        *key = e->text.page.cells[cell].key;
    b32 same = e->panel.known && Str8Match(*key, Str8(e->panel.key, e->panel.key_len));
    return key->size <= sizeof(e->panel.key) && (!e->cell.typing || same);
}

/* does the panel say what it has to say about that already? */
internal b32 panel_has(View *v, String8 key) {
    EditorPanel *p = &v->editor.panel;
    return p->known && !p->stale && Str8Match(key, Str8(p->key, p->key_len));
}

/* seconds until it is due to ask about `key`: at once about what it shows (it changed), else when the cursor has rested */
internal f64 panel_wait(View *v, String8 key, f64 now) {
    EditorPanel *p = &v->editor.panel;
    if (p->known && Str8Match(key, Str8(p->key, p->key_len)))
        return 0;
    if (!p->resting || !Str8Match(key, Str8(p->rest, p->rest_len)))
        return PANEL_AFTER;
    return Max(0.0, PANEL_AFTER - (now - p->rest_t0));
}

void View_PanelTick(View *v, f64 now) {
    EditorPanel *p = &v->editor.panel;
    String8 key;
    if (!panel_subject(v, &key)) {
        p->resting = b_false;
        return;
    }
    if (!p->resting || !Str8Match(key, Str8(p->rest, p->rest_len))) {
        MemCopy(p->rest, key.str, key.size);
        p->rest_len = (u32)key.size;
        p->rest_t0 = now;
        p->resting = b_true;
    }
    /* the page first, if that is asked for again: the cell may be gone from it */
    if (p->waiting || v->editor.pager.waiting || panel_has(v, key) || panel_wait(v, key, now) > 0)
        return;
    ViewCmd *c = command(v, VCmd_Panel, editor_id(v), v->editor.pager.k, editor_tab(v));
    c->key = Str8Copy(v->cmd_arena, key);
    p->waiting = b_true;
    p->stale = b_false;
}

/* seconds until View_PanelTick has something to do; < 0: nothing */
internal f64 panel_next(View *v, f64 now) {
    String8 key;
    if (!panel_subject(v, &key) || v->editor.panel.waiting || v->editor.pager.waiting || panel_has(v, key))
        return -1;
    return panel_wait(v, key, now);
}

/* An answer. About another cell than the cursor is on by now it is dropped,
 * and the one it is on is asked about in its turn. But what is shown may
 * have been asked for again by it, and is still the old: that stays to be
 * asked for. No text: nothing to say */
internal void panel_put(View *v, PageAsk const *of, PageAnswer const *answer) {
    EditorPanel *p = &v->editor.panel;
    p->waiting = b_false;
    String8 key;
    if (!panel_subject(v, &key) || !Str8Match(key, of->key)) {
        p->stale = b_true;
        return;
    }
    b32 same = p->known && Str8Match(key, Str8(p->key, p->key_len));
    b32 was_shown = p->text.shown;
    ArenaTemp t = ScratchGet(0, 0);
    ReaderPlace was = editor_place(v, &p->text, t.arena); /* before it goes */
    editor_drop_page(&p->text);
    MemCopy(p->key, key.str, key.size);
    p->key_len = (u32)key.size;
    p->known = b_true;
    if (answer && answer->text.size) {
        PageAnswer stops = *answer;
        stops.stops = b_true;
        editor_text_make(&p->text, &stops);
        editor_wrap(v);
    } else {
        p->focused = b_false;
    }
    if (v->editor.cell.typing && v->editor.cell.in_panel) {
        editor_value_keep(v, &p->text);
    } else if (same && p->text.shown) {
        editor_place_back(v, &p->text, &was);
    } else {
        p->text.sel.line = 0;
        p->text.scroll = 0;
        p->text.cur = p->text.shown ? Page_Home(&p->text.page, b_false) : (PagePos){ 0 };
        /* the reader is in it, and it is about something else now: what they were on went from the page */
        p->text.unsure = p->focused;
    }
    ScratchRelease(t);
    if (p->text.shown != was_shown)
        editor_show_cursor(v, &v->editor.text); /* the page has another room now */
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
    b32 kept = v->editor.gone && p->text.shown; /* no more is asked, and it can still be read */
    if (!kept && (!p->text.shown || !p->known || !panel_subject(v, &key) || !Str8Match(key, Str8(p->key, p->key_len))))
        return;
    p->focused = b_true;
    p->text.unsure = b_false;
    Page *page = &p->text.page;
    for (u32 c = 0; c < page->cell_count; c++) {
        p->text.cur = (PagePos){ page->cells[c].line, page->cells[c].col };
        if (page->cells[c].edit.size || editor_cur_link(&p->text) != NONE) {
            editor_show_cursor(v, &p->text);
            return;
        }
    }
    editor_cursor_to(v, &p->text, Page_Home(page, b_false));
}

/* Enter in the panel: what the cursor is on is followed, or a new value begun for it */
internal void panel_take(View *v) {
    EditorText *tx = &v->editor.panel.text;
    u32 link = editor_cur_link(tx);
    if (link != NONE)
        editor_follow(v, tx, link);
    else if (editor_editable(tx) != NONE)
        editor_value_begin(v);
}
