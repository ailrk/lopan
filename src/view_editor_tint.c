/*
 * What stands under the text.
 *
 * A table's rows, by turns on a paler ground, right across the text: the eye
 * finds its way from a name to its value (Page.table says what is one).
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
