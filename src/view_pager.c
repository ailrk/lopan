/*
 * The pager: the part of the editor that turns pages. A node with more
 * than its box shows says how many pages it has (an attribute `pages`,
 * docs/remote.md); each is asked for as it is shown. Here a page is asked
 * for, turned, and gone to by its number, and the way to do that is drawn
 * in the editor's title.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* how many pages a node has beyond what its text shows; 0: none */
internal u32 node_pages(View *v, u32 i) {
    if (!v->ix || i == NONE)
        return 0;
    return (u32)Str8ToU64(Idx_Attr(v->ix, i, Str8Lit("pages")), 10);
}

/* the page the pager is on asked for: the tab's, or of what the source found in all of it */
internal void pager_ask(View *v) {
    ViewCmd *c = command(v, VCmd_Page, editor_id(v), v->editor.pager.k, editor_tab(v));
    c->key = Str8Copy(v->cmd_arena, Str8(v->editor.find.all, v->editor.find.all_len));
}

/* does the page show what is new, or last, at its end (a log)? What was found in it begins at its beginning */
internal b32 pager_ends(View *v) {
    return v->editor.tab.end && !v->editor.find.all_len;
}

/* page k asked for (the answer comes to View_SetPage); the one shown until then stays */
internal void pager_go(View *v, u32 k) {
    if (!v->editor.open || k < 1 || (v->editor.pager.pages && k > v->editor.pager.pages))
        return;
    v->editor.panel.focused = b_false; /* the keys are the page's */
    v->editor.back.page_on = v->editor.back.panel_on = b_false;
    v->editor.pager.k = k;
    if (v->editor.gone) { /* nothing more comes of it */
        editor_show_kept(v);
        return;
    }
    v->editor.pager.waiting = b_true;
    v->editor.pager.again = v->editor.pager.missing = v->editor.pager.moved_on = b_false;
    v->editor.pager.cur_from_end = pager_ends(v); /* of a log one wants the last words, of an older page too */
    v->editor.text.scroll = 0;                    /* (sideways the reader stays where they are, on the same tab) */
    v->editor.text.want_len = 0;
    v->editor.text.want_at.line = 0;
    pager_ask(v);
}

/* The page before or after; the cursor lands at its start, or (to_end) at
 * its end. On a tab that has its news at the end it lands there, but for a
 * page read on to from the one before: that goes on at its start */
internal void pager_turn(View *v, i32 by, b32 to_end) {
    i64 k = (i64)v->editor.pager.k + by;
    if (!v->editor.pager.pages || k < 1 || k > v->editor.pager.pages)
        return;
    pager_go(v, (u32)k);
    b32 reads_on = by > 0 && k < v->editor.pager.pages;
    v->editor.pager.cur_from_end = to_end || (pager_ends(v) && !reads_on);
}

/* The page shown asked for again, as it is now. Nothing moves for the
 * reader. One that did not come is asked for as if for the first time */
internal void pager_again(View *v) {
    v->editor.panel.stale = b_true; /* what it says, too */
    if (!v->editor.open || v->editor.gone || v->editor.pager.waiting || !v->editor.pager.k)
        return;
    if (v->editor.pager.missing) {
        pager_go(v, v->editor.pager.k);
        return;
    }
    if (!v->editor.text.shown)
        return;
    v->editor.pager.again = b_true;
    v->editor.pager.waiting = b_true;
    pager_ask(v);
}

/* a key while typing a page number; false if it is not one typing takes */
internal b32 pager_typing_key(View *v, u32 key) {
    switch (key) {
    case VKey_Enter: {
        u32 k = (u32)Str8ToU64(Str8(v->editor.pager.typed, v->editor.pager.typed_len), 10);
        v->editor.pager.typing = b_false;
        if (k >= 1 && k <= v->editor.pager.pages)
            pager_go(v, k);
        return b_true;
    }
    case VKey_Backspace:
        if (v->editor.pager.typed_len)
            v->editor.pager.typed_len--;
        return b_true;
    case VKey_Escape:
        v->editor.pager.typing = b_false;
        return b_true;
    default:
        return b_false;
    }
}

/* a digit: a page number begun, or gone on with */
internal void pager_digit(View *v, u8 c) {
    if (!v->editor.pager.typing) {
        v->editor.pager.typing = b_true;
        v->editor.pager.typed_len = 0;
    }
    if (v->editor.pager.typed_len < sizeof(v->editor.pager.typed))
        v->editor.pager.typed[v->editor.pager.typed_len++] = c;
}

/* which page, and the way to the others, in a bar `head` high (the
 * editor's title, or its tabs): they end left of `right`; the answer is
 * where they begin */
internal f32 draw_pager(View *v, f32 right, f32 y, f32 head) {
    Gfx *g = v->g;
    f32 bw = U(v, 26);
    f32 bh = head - U(v, 6);
    f32 by = y + U(v, 3);
    char pos[64];
    int pn;
    if (v->editor.pager.typing)
        pn = snprintf(pos, sizeof(pos), TRF("page %.*s_ of %u"), (int)v->editor.pager.typed_len,
                      (char *)v->editor.pager.typed, v->editor.pager.pages);
    else if (v->editor.pager.pages)
        pn = snprintf(pos, sizeof(pos), TRF("page %u of %u"), v->editor.pager.k, v->editor.pager.pages);
    else
        pn = snprintf(pos, sizeof(pos), "%s", TRF("its text"));
    f32 pw = g->text_width(g->ctx, Font_Sans, U(v, 12), Str8(pos, pn));
    f32 nx = right - U(v, 6) - bw;
    f32 tx = nx - U(v, 6) - pw;
    f32 px = tx - U(v, 6) - bw;

    /* previous and next */
    for (u32 k = 0; k < 2; k++) {
        b32 next = k == 1;
        f32 bx = next ? nx : px;
        b32 can = next ? v->editor.pager.k < v->editor.pager.pages : v->editor.pager.k > 1;
        if (can && mouse_in(v, bx, by, bw, bh))
            Gfx_Round(g, bx, by, bw, bh, U(v, CORNER), v->pal.hover);
        String8 arrow = next ? Str8Lit("\xe2\x80\xba") : Str8Lit("\xe2\x80\xb9");
        g->text(g->ctx, Font_Bold, U(v, 15), bx + U(v, 8), y + head * 0.7f, arrow, can ? v->pal.ink : v->pal.panel_line,
                0);
        if (can)
            hot_add(v, bx, y, bw, head, next ? Hot_PagerNext : Hot_PagerPrev, 0);
    }

    /* the page number: clicked (or a digit typed), another is typed */
    if (v->editor.pager.typing)
        Gfx_Round(g, tx - U(v, 4), y + U(v, 6), pw + U(v, 8), head - U(v, 12), U(v, CORNER), Fade(v->pal.turn, 0.18f));
    Color pos_ink = v->editor.pager.typing ? v->pal.ink : v->pal.dim;
    g->text(g->ctx, Font_Sans, U(v, 12), tx, y + head * 0.66f, Str8(pos, pn), pos_ink, 0);
    if (v->editor.pager.pages)
        hot_add(v, tx - U(v, 4), y, pw + U(v, 8), head, Hot_PagerPos, 0);
    return px;
}
