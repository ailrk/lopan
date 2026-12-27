/*
 * The panel in parts (docs/remote.md, a tab with the flag `parts`): its
 * headings are tabs over it, one part is shown, and rows of a table that
 * belong to the one above them are folded away until it is opened.
 *
 * What is not shown is left out of the panel's rows (editor_wrap); the page
 * itself has it all. The part the reader chose stays, by its name, from cell
 * to cell and box to box; the rows they opened while the box is read.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* The part shown: the one the reader chose, else the one they read (`seen`), else the first; one that says
 * nothing is none. NONE: there are none */
internal u32 part_shown(EditorPanel *p) {
    u32 first = NONE;
    for (u32 k = 0; p->text.shown && k < p->part_count; k++) {
        if (!p->parts[k].filled)
            continue;
        if (Str8Match(p->parts[k].name, Str8(p->part, p->part_len)))
            return k;
        if (first == NONE || Str8Match(p->parts[k].name, Str8(p->seen, p->seen_len)))
            first = k;
    }
    return first;
}

/* is a line of the part shown, or before the first? */
internal b32 part_has(EditorPanel *p, u32 line) {
    u32 at = part_shown(p);
    return !p->part_count || line < p->parts[0].line ||
           (at != NONE && (line > p->parts[at].line && line <= p->parts[at].to));
}

/* a row that holds others, told from the rest: by the KEY of its first cell, else by its first column */
internal u64 fold_id(EditorPanel *p, u32 line) {
    Page *page = &p->text.page;
    u32 part = part_shown(p);
    u64 id = part != NONE ? Str8Hash(p->parts[part].name) : 0;
    u32 c = page->cells_from[line];
    if (c < page->cells_from[line + 1] && page->cells[c].key.size)
        return id ^ Str8Hash(page->cells[c].key);
    String8 text = Str8Trim(Page_Line(page, line));
    usize end = Str8FindSubstr(text, Str8Lit("  "));
    return id ^ Str8Hash(end == STR8_NOT_FOUND ? text : Str8Prefix(text, end));
}

internal u32 fold_find(EditorPanel *p, u64 id) {
    for (u32 k = 0; k < p->open_count; k++) {
        if (p->open[k] == id)
            return k;
    }
    return NONE;
}

internal void fold_set(EditorPanel *p, u32 line, b32 open) {
    u64 id = fold_id(p, line);
    u32 at = fold_find(p, id);
    if (at != NONE && !open) {
        p->open[at] = p->open[--p->open_count];
    } else if (at == NONE && open) {
        if (p->open_count == ArrayCount(p->open)) { /* the one opened longest ago closes */
            for (u32 k = 1; k < p->open_count; k++)
                p->open[k - 1] = p->open[k];
            p->open_count--;
        }
        p->open[p->open_count++] = id;
    }
}

/* which lines are left out now: other parts, the headings that are tabs, and what is folded */
internal void parts_hide(View *v) {
    EditorPanel *p = &v->editor.panel;
    if (!p->text.shown || !p->hide)
        return;
    u32 lines = p->text.page.lines, shown = part_shown(p);
    MemZero(p->hide, lines + 2);
    for (u32 k = 0; k < p->part_count; k++) {
        u32 from = p->parts[k].line, to = k == shown ? from : p->parts[k].to;
        for (u32 l = from; l <= to; l++)
            p->hide[l] = 1;
    }
    for (u32 l = 1; l <= lines; l++) {
        if (!p->inner[l] || p->hide[l] || fold_find(p, fold_id(p, l)) != NONE)
            continue;
        for (u32 k = l + 1; k <= l + p->inner[l]; k++)
            p->hide[k] = 1;
        l += p->inner[l];
    }
    p->text.row_cols = 0; /* to be wrapped anew */
}

/* an answer came: what parts it has, and which of its rows hold others */
internal void parts_make(View *v) {
    EditorPanel *p = &v->editor.panel;
    EditorText *tx = &p->text;
    p->parts = 0;
    p->part_count = 0;
    p->hide = 0;
    p->inner = 0;
    if (!tx->shown || !v->editor.tab.parts)
        return;
    p->part_count = Page_Parts(&tx->page, tx->arena, &p->parts);
    p->inner = Page_Inner(&tx->page, tx->arena);
    p->hide = PushArray(tx->arena, u8, tx->page.lines + 2);
    tx->page_end = tx->arena->pos; /* (the rows come after it) */
    parts_hide(v);
    u32 at = part_shown(p);
    p->seen_len = at != NONE ? (u32)text_cut(p->parts[at].name, sizeof(p->seen)) : 0;
    MemCopy(p->seen, at != NONE ? p->parts[at].name.str : p->seen, p->seen_len);
}

/* the rows opened that hold a line, or it could not be seen */
internal void parts_open_to(View *v, u32 line) {
    EditorPanel *p = &v->editor.panel;
    if (!p->hide || !p->hide[line])
        return;
    for (u32 l = 1; l < line; l++) {
        if (p->inner[l] && line <= l + p->inner[l])
            fold_set(p, l, b_true);
    }
    parts_hide(v);
}

/* another part, for as long as the reader leaves it */
internal void part_pick(View *v, u32 which) {
    EditorPanel *p = &v->editor.panel;
    if (which >= p->part_count || v->editor.cell.typing)
        return;
    String8 name = p->parts[which].name;
    p->part_len = (u32)text_cut(name, sizeof(p->part));
    MemCopy(p->part, name.str, p->part_len);
    parts_hide(v);
    editor_wrap(v);
    p->text.scroll = p->text.across = 0;
    p->text.sel.line = 0;
    p->text.cur = text_home(&p->text, b_false);
    p->text.unsure = b_false;
    p->focused = b_true; /* (the keys are its, as after any click in it) */
}

/* the next one or the one before, round at the ends; false if there are not two */
internal b32 part_step(View *v, i32 by) {
    EditorPanel *p = &v->editor.panel;
    u32 at = part_shown(p), to = at;
    if (at == NONE)
        return b_false;
    do
        to = (to + p->part_count + (u32)by) % p->part_count;
    while (!p->parts[to].filled);
    if (to == at)
        return b_false;
    part_pick(v, to);
    return b_true;
}

/* a row opened, or closed again; false if it holds none */
internal b32 fold_toggle(View *v, u32 line) {
    EditorPanel *p = &v->editor.panel;
    if (!p->text.shown || !p->inner || line < 1 || line > p->text.page.lines || !p->inner[line] ||
        v->editor.cell.typing)
        return b_false;
    fold_set(p, line, fold_find(p, fold_id(p, line)) == NONE);
    parts_hide(v);
    editor_wrap(v);
    /* the reader is on that row, and the keys go on from there */
    u32 c = p->text.page.cells_from[line];
    b32 cell = c < p->text.page.cells_from[line + 1];
    p->text.cur = (PagePos){ line, cell ? p->text.page.cells[c].col : 1 };
    p->text.sel.line = 0;
    p->text.unsure = b_false;
    p->focused = b_true;
    panel_lead(v);
    return b_true;
}

/* ---- drawing ---- */

/* the row of tabs over the panel, but for where its cross stands */
internal void draw_parts(View *v, f32 x, f32 y, f32 w) {
    EditorPanel *p = &v->editor.panel;
    Gfx *g = v->g;
    f32 h = U(v, EDITOR_TABS);
    u32 shown = part_shown(p);
    f32 room = w - U(v, 30), tx = x + 1;
    g->rect(g->ctx, x + 1, y, w - 1, h, Fade(v->pal.panel_line, 0.18f));
    f32 open_x = x, open_w = 0;
    g->clip(g->ctx, x, y, room, h + 1);
    for (u32 k = 0; k < p->part_count && p->text.shown; k++) {
        if (!p->parts[k].filled)
            continue;
        b32 on = k == shown;
        f32 fs = U(v, 12.5f), tw = g->text_width(g->ctx, on ? Font_Bold : Font_Sans, fs, p->parts[k].name) + U(v, 24);
        if (on) {
            g->rect(g->ctx, tx, y, tw, h + 1, v->pal.panel);
            g->rect(g->ctx, tx, y, 1, h, v->pal.panel_line);
            g->rect(g->ctx, tx + tw - 1, y, 1, h, v->pal.panel_line);
            open_x = tx;
            open_w = tw;
        } else if (mouse_in(v, tx, y, tw, h)) {
            g->rect(g->ctx, tx, y, tw, h, v->pal.hover);
        }
        g->text(g->ctx, on ? Font_Bold : Font_Sans, fs, tx + U(v, 12), y + h * 0.67f, p->parts[k].name,
                on ? v->pal.ink : v->pal.dim, 0);
        if (tx < x + room)
            hot_add(v, tx, y, Min(tw, x + room - tx), h, Hot_PanelPart, k);
        tx += tw;
    }
    g->unclip(g->ctx);
    f32 a = Min(open_x, x + room), b = Min(open_x + open_w, x + room);
    g->rect(g->ctx, x, y + h, a - x, 1, v->pal.panel_line);
    g->rect(g->ctx, b, y + h, x + w - b, 1, v->pal.panel_line);
}

/* the triangle of a row that holds others, in the two places before its first letter */
internal void draw_fold(View *v, EditorText *tx, LineDraw const *d, String8 line, u32 li, u32 from) {
    EditorPanel *p = &v->editor.panel;
    if (tx != &p->text || !p->inner || !p->inner[li] || from)
        return;
    usize first = 0;
    while (first < line.size && line.str[first] == ' ')
        first++;
    b32 open = fold_find(p, fold_id(p, li)) != NONE;
    f32 x = line_x(d, first) - d->adv * 1.8f, y = d->base - d->fs, w = d->adv * 1.8f, h = d->fs * 1.35f;
    b32 over = mouse_in(v, x, y, w, h);
    v->g->text(v->g->ctx, Font_Mono, d->fs * 1.45f, x + d->adv * 0.15f, d->base + d->fs * 0.08f,
               open ? Str8Lit("\xe2\x96\xbe") : Str8Lit("\xe2\x96\xb8"), over ? v->pal.ink : v->pal.dim, 0);
    hot_add(v, x, y, w, h, Hot_PanelFold, li);
}
