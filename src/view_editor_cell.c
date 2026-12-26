/*
 * A cell of the editor's page: what it is, said at the foot, and a new
 * value typed for it there (docs/remote.md, a span's NOTE and EDIT).
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

internal b32 editor_has_foot(View *v) {
    /* A line at the foot: what the cursor is on. Where there are topics or pages it has its room on each of them, or
     * the text would be another size on one without cells */
    if (v->editor.tab.name_len || v->editor.pager.pages > 1)
        return b_true;
    EditorText *page = &v->editor.text, *panel = &v->editor.panel.text;
    return (page->shown && page->page.cell_count > 0) || (panel->shown && panel->page.cell_count > 0);
}

/* the cell under the cursor, if the source says it can be changed; NONE if not */
internal u32 editor_editable(EditorText *tx) {
    u32 cell = editor_cur_cell(tx);
    if (cell == NONE || !tx->page.cells[cell].edit.size)
        return NONE;
    return cell;
}

/* the cell of the page shown that has this edit id; NONE if none has */
internal u32 editor_cell_of(EditorText *tx, String8 edit_id) {
    Page *page = &tx->page;
    for (u32 c = 0; tx->shown && c < page->cell_count; c++) {
        if (Str8Match(page->cells[c].edit, edit_id))
            return c;
    }
    return NONE;
}

/* ---- changing it ---- */

/* The value being typed is let go without being written: the cell it was
 * for is no longer there to write to (it changed, went, or the editor shows
 * something else now). Said, with what was typed, so it is not lost to the
 * reader. */
internal void editor_value_drop(View *v) {
    if (!v->editor.cell.typing)
        return;
    v->editor.cell.typing = b_false;
    if (!v->editor.cell.value_len)
        return; /* nothing was typed yet: nothing is lost, nothing to say */
    char msg[260];
    int n = snprintf(msg, sizeof(msg), TRF("that cell changed or is no longer shown; not written: %.*s"),
                     (int)v->editor.cell.value_len, (char *)v->editor.cell.value);
    View_Toast(v, Str8(msg, n), v->now);
}

/* e: a new value for the cell under the cursor is typed, at the foot */
internal void editor_value_begin(View *v) {
    if (v->editor.gone) {
        View_Toast(v, TR("it is gone from the map: nothing of it can be changed"), v->now);
        return;
    }
    EditorText *tx = editor_keys_text(v);
    u32 cell = editor_editable(tx);
    String8 edit_id = cell != NONE ? tx->page.cells[cell].edit : Str8(0, 0);
    if (cell == NONE || edit_id.size > sizeof(v->editor.cell.id)) {
        View_Toast(v, TR("this can't be changed here"), v->now);
        return;
    }
    if (tx->unsure) {
        tx->unsure = b_false;
        View_Toast(v, TR("what the cursor was on has changed or gone: look, then e again"), v->now);
        return;
    }
    /* which cell: kept from now, by the id the source gave it */
    MemCopy(v->editor.cell.id, edit_id.str, edit_id.size);
    v->editor.cell.id_len = (u32)edit_id.size;
    v->editor.cell.typing = b_true;
    v->editor.cell.in_panel = tx == &v->editor.panel.text;
    v->editor.pager.typing = b_false;
    v->editor.cell.value_len = 0;
    editor_show_cursor(v, tx); /* the text may have been scrolled away from it: what is changed is seen */
}

/* Enter: the value typed is sent, as the operation any edit is (docs/edit.md):
 * write EDIT HASH TEXT, the id as the source gave it, no hash (what a source
 * needs to refuse a stale write is in its id). The answer comes as any
 * edit's: a note, the undo for u, and the page asked for again.
 *
 * The id sent is the one kept when e was pressed, never that of whatever is
 * under the cursor now: the page may have changed while the value was
 * typed, and a row come before this one. With the old id, a source that
 * puts the value shown into its ids refuses a cell that changed since. */
internal void editor_value_send(View *v) {
    v->editor.cell.typing = b_false;
    if (!v->editor.cell.value_len)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    Out o = { .arena = t.arena };
    u8 *start = t.arena->base + t.arena->pos;
    OutStr(&o, Str8Lit("write\t"));
    OutField(&o, Str8(v->editor.cell.id, v->editor.cell.id_len));
    OutStr(&o, Str8Lit("\t\t"));
    OutField(&o, Str8(v->editor.cell.value, v->editor.cell.value_len));
    String8 op = Str8(start, (usize)(t.arena->base + t.arena->pos - start));
    command(v, VCmd_Op, Str8(0, 0), 0, op);
    ScratchRelease(t);
}

/* a key while a value is typed: all of them are its */
internal void editor_value_key(View *v, u32 key) {
    switch (key) {
    case VKey_Enter:
        editor_value_send(v);
        break;
    case VKey_Escape:
        v->editor.cell.typing = b_false;
        break;
    case VKey_Backspace:
        if (v->editor.cell.value_len)
            v->editor.cell.value_len--;
        break;
    default:
        break;
    }
}

/* ---- drawing ---- */

/* the foot: what the cursor is on, as the source says it */
internal void draw_editor_foot(View *v, f32 x, f32 w, f32 top) {
    Gfx *g = v->g;
    g->rect(g->ctx, x + U(v, 1), top + U(v, 4), w - U(v, 2), 1, v->pal.panel_line);
    EditorText *tx = editor_keys_text(v);
    u32 cell = editor_cur_cell(tx);
    String8 note = cell != NONE ? tx->page.cells[cell].note : Str8(0, 0);
    f32 base = top + U(v, 8) + editor_line_h(v) * 0.8f;
    f32 left = x + U(v, 14);
    if (v->editor.cell.typing) {
        /* the value being typed, in place of the note: Enter writes it */
        char buf[200];
        int n = snprintf(buf, sizeof(buf), TRF("new value: %.*s_"), (int)v->editor.cell.value_len,
                         (char *)v->editor.cell.value);
        g->text(g->ctx, Font_Mono, U(v, 12), left, base, Str8(buf, n), v->pal.removed, 0);
        String8 how = TR("Enter writes it  \xc2\xb7  Esc");
        f32 hw = g->text_width(g->ctx, Font_Sans, U(v, 11), how);
        g->text(g->ctx, Font_Sans, U(v, 11), x + w - hw - U(v, 14), base, how, v->pal.dim, 0);
        return;
    }
    u8 fb[512];
    String8 shown;
    text_fit(v, Font_Mono, U(v, 12), note, w - U(v, 120), &shown, fb, sizeof(fb));
    g->text(g->ctx, Font_Mono, U(v, 12), left, base, shown, v->pal.ink, 0);
    /* what can be changed says so */
    if (v->editor.focused && editor_editable(tx) != NONE) {
        String8 how = TR("e to change");
        f32 hw = g->text_width(g->ctx, Font_Sans, U(v, 11), how);
        g->text(g->ctx, Font_Sans, U(v, 11), x + w - hw - U(v, 14), base, how, v->pal.dim, 0);
    }
}
