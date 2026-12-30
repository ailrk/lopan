/*
 * A cell of the editor's page: what it is, said at the foot, and a new
 * value typed for it in its place (docs/remote.md, a span's NOTE and EDIT).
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

/* The cell to change from where the cursor is: the one under it, if the
 * source says that it can be changed; else the one that can of those with
 * its KEY, if there is just one (on a field's name, its value). NONE: none */
internal u32 editor_editable(EditorText *tx) {
    u32 cell = editor_cur_cell(tx), found = NONE;
    if (cell == NONE || tx->page.cells[cell].edit.size)
        return cell;
    String8 key = tx->page.cells[cell].key;
    for (u32 c = 0; key.size && c < tx->page.cell_count; c++) {
        if (!tx->page.cells[c].edit.size || !Str8Match(tx->page.cells[c].key, key))
            continue;
        if (found != NONE)
            return NONE; /* which of them, is for the reader to say */
        found = c;
    }
    return found;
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
                     (int)text_cut(Str8(v->editor.cell.value, v->editor.cell.value_len), 150),
                     (char *)v->editor.cell.value);
    View_ToastBad(v, Str8(msg, Min(n, (int)sizeof(msg) - 1)), v->now);
}

/* e: a new value for the cell under the cursor is typed, where it stands */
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
    v->editor.cell.value_len = v->editor.cell.why_len = 0;
    TextBox b = value_box(v);
    box_anew(&b);
    if (cell != editor_cur_cell(tx))
        editor_cursor_to(v, tx, (PagePos){ tx->page.cells[cell].line, tx->page.cells[cell].col });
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

/* An edit was refused: why, in red. Was it the value typed last, and is the
 * reader still on its cell, it is typed on, so that `abc` can be put right:
 * with the reason at the foot. The page is read again, as the reason may be
 * that the value has changed: then its cell has another id, and it is let go */
void View_Refused(View *v, String8 op, String8 why) {
    View_ToastBad(v, why, v->now);
    Editor *e = &v->editor;
    ArenaTemp t = ScratchGet(0, 0);
    String8 id = write_id(t.arena, op);
    EditorText *tx = e->cell.in_panel ? &e->panel.text : &e->text;
    b32 its = id.size && Str8Match(id, Str8(e->cell.id, e->cell.id_len)) && e->cell.value_len;
    b32 there = e->open && e->focused && !e->gone && !e->cell.typing && !e->pager.typing && !e->find.typing &&
                tx == editor_keys_text(v) && tx->shown;
    if (its && there && editor_cell_of(tx, id) != NONE && editor_cell_of(tx, id) == editor_cur_cell(tx)) {
        e->cell.typing = b_true;
        e->cell.why_len = (u32)text_cut(why, sizeof(e->cell.why));
        MemCopy(e->cell.why, why.str, e->cell.why_len);
        editor_show_cursor(v, tx);
    }
    ScratchRelease(t);
    if (its)
        View_PageAgain(v);
}

/* a key while a value is typed: all of them are its */
internal void editor_value_key(View *v, u32 key, u32 mods) {
    switch (key) {
    case VKey_Enter:
        editor_value_send(v);
        break;
    case VKey_Escape:
        v->editor.cell.typing = b_false;
        v->editor.cell.why_len = 0;
        break;
    default: {
        TextBox b = value_box(v);
        if (box_key(v, &b, key, mods) == Box_Changed)
            v->editor.cell.why_len = 0;
    } break;
    }
}

/* text typed, or pasted, while a value is */
internal b32 editor_value_text(View *v, String8 s) {
    if (!v->editor.open || !v->editor.focused || !v->editor.cell.typing)
        return b_false;
    v->editor.cell.why_len = 0;
    TextBox b = value_box(v);
    type_into(v, &b, s);
    return b_true;
}

/* ---- drawing ---- */

/* what is typed is in the colour of what is written; refused, in red, until it is changed */
internal Color value_colour(View *v) {
    return v->editor.cell.why_len ? v->pal.removed : v->pal.change[Change_Written];
}

/* how many places of the grid a text takes: a wide letter two */
internal u32 text_places(String8 s) {
    u32 places = 0;
    for (usize i = 0; i < s.size;) {
        usize n = 1;
        while (i + n < s.size && (s.str[i + n] & 0xc0) == 0x80)
            n++;
        places += Utf8Cells(s.str + i, n);
        i += n;
    }
    return places;
}

/* The field a value is typed in: over its cell, which begins at (x, base)
 * and is `wide`, and over what stands beside it as far as the value needs;
 * no further than from `left` to `right`. Until something is typed the old
 * value stands in it, pale */
internal void draw_value_field(View *v, String8 old, f32 x, f32 base, f32 wide, f32 adv, f32 left, f32 right) {
    Gfx *g = v->g;
    f32 fs = U(v, EDITOR_CODE), pad = U(v, 5), frame = Max(2.0f, floorf(U(v, 2)));
    String8 value = Str8(v->editor.cell.value, v->editor.cell.value_len);
    Color ink = value_colour(v);
    f32 room = right - left - 2 * pad - adv;
    f32 typed = Min((f32)text_places(value) * adv, room);
    f32 w = Min(Max(wide, typed + adv) + 2 * pad, right - left);
    f32 fx = Clamp(left, x - pad, right - w), top = base - fs - U(v, 3), h = fs * 1.35f + U(v, 6);
    g->rect(g->ctx, fx - frame, top - frame, w + 2 * frame, h + 2 * frame, ink);
    g->rect(g->ctx, fx, top, w, h, v->pal.panel);
    g->rect(g->ctx, fx, top, w, h, Fade(ink, 0.10f));
    TextBox b = value_box(v);
    b.adv = adv;
    f32 at = box_draw_line(v, &b, fs, fx + pad, top, h, base, room, v->pal.ink) - fx - pad;
    if (!value.size) {
        usize fits = old.size;
        while (fits && (f32)text_places(Str8Prefix(old, fits)) * adv > w - 2 * pad)
            do
                fits--;
            while (fits && (old.str[fits] & 0xc0) == 0x80);
        g->text(g->ctx, Font_Mono, fs, fx + pad, base, Str8Prefix(old, fits), Fade(v->pal.dim, 0.55f), adv);
    }
    if (caret_lit(v, &v->editor.cell.caret))
        g->rect(g->ctx, fx + pad + at, top + U(v, 2), Max(2.0f, U(v, 2)), h - U(v, 4), ink);
    hot_add(v, fx - frame, top - frame, w + 2 * frame, h + 2 * frame, Hot_ValueField, 0);
    v->editor.cell.drawn = b_true;
}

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
        /* the keys, and what is changed. The value too, where its field was scrolled out of sight */
        char buf[400];
        int n;
        b32 why = v->editor.cell.why_len > 0, note_only = v->editor.cell.drawn || why;
        if (why) /* refused: the reason, till the value is changed */
            note = Str8(v->editor.cell.why, v->editor.cell.why_len);
        if (note_only)
            n = snprintf(buf, sizeof(buf), "%.*s", (int)text_cut(note, 300), (char *)note.str);
        else {
            String8 value = Str8(v->editor.cell.value, v->editor.cell.value_len);
            value = Str8Skip(value, text_tail(value, 300));
            n = snprintf(buf, sizeof(buf), TRF("new value: %.*s_"), Str8Expand(value));
        }
        u8 fb[400];
        String8 said;
        text_fit(v, Font_Mono, U(v, 12), Str8(buf, (usize)n), w - U(v, 190), &said, fb, sizeof(fb));
        g->text(g->ctx, Font_Mono, U(v, 12), left, base, said, note_only && !why ? v->pal.ink : value_colour(v), 0);
        String8 how = TR("Enter writes it  \xc2\xb7  Esc");
        f32 hw = g->text_width(g->ctx, Font_Sans, U(v, 11), how);
        g->text(g->ctx, Font_Sans, U(v, 11), x + w - hw - U(v, 14), base, how, value_colour(v), 0);
        return;
    }
    u8 fb[512];
    String8 shown;
    text_fit(v, Font_Mono, U(v, 12), note, w - U(v, 120), &shown, fb, sizeof(fb));
    g->text(g->ctx, Font_Mono, U(v, 12), left, base, shown, v->pal.ink, 0);
    /* what can be changed says so */
    b32 hides = panel_can_show(v, tx, tx->cur);
    if (v->editor.focused && (hides || editor_editable(tx) != NONE)) {
        String8 how = hides ? TR("Enter shows it") : TR("e to change");
        f32 hw = g->text_width(g->ctx, Font_Sans, U(v, 11), how);
        g->text(g->ctx, Font_Sans, U(v, 11), x + w - hw - U(v, 14), base, how, v->pal.dim, 0);
    }
}
