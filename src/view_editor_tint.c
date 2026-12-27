/*
 * What stands under the text.
 *
 * A table's rows, by turns on a paler ground, right across the text: the eye
 * finds its way from a name to its value (Page.table says what is one).
 *
 * A row whose cells have all one KEY is one thing (a struct's field): lit, it
 * is lit from edge to edge, with one frame.
 *
 * The ground cells stand on: one sees what belongs together before one reads
 * (a chunk's bytes, field by field). A tab asks for it with the flag `tint`
 * (docs/remote.md); a table without it gets no stripes. The cells of one KEY
 * have one tone, on the page and behind their name in the panel; which one is
 * Page_Tones' choice, so that neighbours differ. All else that marks a cell
 * lies over it. What cursor and pointer light is framed there, dark and blue:
 * one more colour would be taken for one more field.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* the ground under the bytes from..to, on whole pixels: what stands beside it meets it without a seam */
internal void tint_run(View *v, EditorText *tx, LineDraw const *d, u32 from, u32 to, u32 tone) {
    from = Max(from, d->from);
    to = Min(to, d->to);
    if (!tone || from >= to)
        return;
    f32 x0 = floorf(line_x(d, from)), x1 = floorf(line_x(d, to));
    f32 y0 = floorf(d->base - d->fs), y1 = floorf(d->base - d->fs + d->fs * 1.35f);
    v->g->rect(v->g->ctx, x0, y0, x1 - x0, y1 - y0, v->pal.tint[tx == &v->editor.panel.text][tone - 1]);
}

/* do the cells of this text stand on grounds? */
internal b32 text_tinted(View *v, EditorText *tx) {
    return tx->shown && v->editor.text.page.tone_count > 0;
}

/* under the row `line` of the page or of the panel */
internal void draw_tint(View *v, EditorText *tx, LineDraw const *d, u32 line) {
    Page *page = &tx->page;
    if (!text_tinted(v, tx))
        return;
    String8 key = { 0 };
    u32 from = 0, to = 0; /* cells of one KEY, and the gaps between them, so far */
    for (u32 c = page->cells_from[line]; c < page->cells_from[line + 1]; c++) {
        PageCell *k = &page->cells[c];
        if (to && Str8Match(k->key, key) && k->col - 1 <= to + LIT_TOGETHER) {
            to = Max(to, k->col - 1 + k->len);
            continue;
        }
        tint_run(v, tx, d, from, to, Page_Tone(&v->editor.text.page, key));
        key = k->key;
        from = k->col - 1;
        to = from + k->len;
    }
    tint_run(v, tx, d, from, to, Page_Tone(&v->editor.text.page, key));
}

/* the ground of a table's row, if it is one of those that have it: the second under the heading, and every other from
 * there. It goes by the rows there are to see: with lines left out by the search the rest still go by turns */
internal void draw_table_row(View *v, EditorText *tx, u32 line, u32 row, f32 x, f32 w, f32 y, f32 h) {
    u32 head = tx->page.table[line];
    if (!head || head == line)
        return;
    u32 under = text_row_of(tx, (PagePos){ head, 1 });
    if (row <= under || (row - under) % 2)
        return;
    f32 y0 = floorf(y), y1 = floorf(y + h);
    v->g->rect(v->g->ctx, x, y0, w - U(v, EDITOR_PAD - 14), y1 - y0, v->pal.table_row);
}

/* the KEY of a table's row, if all its cells have the same; empty if they are things of their own (a database's values),
 * or it is no row of a table */
internal String8 row_key(EditorText *tx, u32 line) {
    Page *page = &tx->page;
    String8 key = { 0 };
    if (!tx->shown || line < 1 || line > page->lines || !page->table[line] || page->table[line] == line)
        return key;
    for (u32 c = page->cells_from[line]; c < page->cells_from[line + 1]; c++) {
        String8 its = page->cells[c].key;
        if (!its.size)
            continue; /* a link or a value that is no cell by itself */
        if (key.size && !Str8Match(key, its))
            return Str8(0, 0);
        key = its;
    }
    return key;
}

/* what lights a KEY in this text: 0 nothing, 1 the pointer, 2 the cursor. `on`: the key of the cell its own cursor is on */
internal u32 lit_by(View *v, EditorText *tx, String8 key, String8 on) {
    b32 its = tx == &v->editor.text || (v->editor.focused && tx == editor_keys_text(v));
    if (!key.size)
        return 0;
    if ((its && Str8Match(key, on)) || Str8Match(key, v->editor.lit_cursor))
        return 2;
    return Str8Match(key, v->editor.lit_pointer) ? 1 : 0;
}

/* The ground of a lit row, or (`frame`) its frame: rows of one KEY that stand together have one round them all, so it is
 * open where the row above or below, `above` and `below` its lines (0: none in sight), is lit as well */
internal void draw_lit_row(View *v, EditorText *tx, String8 on, u32 line, u32 above, u32 below, b32 frame, f32 x, f32 w,
                           f32 y, f32 h) {
    Gfx *g = v->g;
    String8 key = row_key(tx, line);
    u32 by = lit_by(v, tx, key, on);
    if (!by)
        return;
    f32 y0 = floorf(y), y1 = floorf(y + h), t = Max(1.0f, floorf(U(v, 1))), x0 = floorf(x + U(v, 1));
    f32 x1 = floorf(x + w - U(v, EDITOR_PAD - 14));
    if (!frame) {
        g->rect(g->ctx, x0, y0, x1 - x0, y1 - y0, Fade(v->pal.in, by == 2 ? 0.15f : 0.07f));
        return;
    }
    Color c = Fade(by == 2 ? v->pal.ink : v->pal.in, by == 2 ? 0.75f : 0.5f);
    g->rect(g->ctx, x0, y0, t, y1 - y0, c);
    g->rect(g->ctx, x1 - t, y0, t, y1 - y0, c);
    if (!Str8Match(row_key(tx, above), key))
        g->rect(g->ctx, x0 + t, y0, x1 - x0 - 2 * t, t, c);
    if (!Str8Match(row_key(tx, below), key))
        g->rect(g->ctx, x0 + t, y1 - t, x1 - x0 - 2 * t, t, c);
}
