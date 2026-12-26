/*
 * A text of the editor (EditorText): the page it holds, its cursor, what is selected
 * of it, the wheel over it, and how its lines are drawn. What a page is
 * made of, and the cursor's steps in it, are lopan_page.c's (a Page).
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

internal f32 editor_line_h(View *v) {
    return U(v, EDITOR_CODE) * 1.35f;
}

/* a text made of an answer; the one before was dropped */
internal void editor_text_make(EditorText *tx, PageAnswer const *answer) {
    tx->arena = ArenaAlloc(GB(1));
    Page_Make(&tx->page, tx->arena, answer);
    tx->page_end = tx->arena->pos;
    tx->shown = b_true;
}

internal void editor_drop_page(EditorText *tx) {
    if (tx->arena)
        ArenaRelease(tx->arena);
    tx->arena = 0;
    tx->rows = 0;
    tx->row_count = tx->row_cols = 0;
    tx->shown = b_false;
    MemZero(&tx->page, sizeof(tx->page));
}

/* ---- rows ----
 * What is drawn one under the other: the lines, or where they are wrapped (in
 * the panel) the pieces of them. Scrolling goes by rows */

internal u32 text_rows(EditorText *tx) {
    return tx->rows ? tx->row_count : tx->page.lines;
}

/* the r-th row, from 0 */
internal PageRow text_row(EditorText *tx, u32 r) {
    if (tx->rows)
        return tx->rows[Min(r, tx->row_count - 1)];
    return (PageRow){ .line = r + 1, .to = (u32)Page_Line(&tx->page, r + 1).size };
}

/* the row a place is in */
internal u32 text_row_of(EditorText *tx, PagePos at) {
    if (!tx->rows)
        return at.line ? at.line - 1 : 0;
    u32 lo = 0, hi = tx->row_count; /* the first row of its line */
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (tx->rows[mid].line < at.line)
            lo = mid + 1;
        else
            hi = mid;
    }
    while (lo + 1 < tx->row_count && tx->rows[lo + 1].line == at.line && tx->rows[lo + 1].from < at.col)
        lo++;
    return Min(lo, tx->row_count - 1);
}

/* The panel's lines wrapped to the width it has now. What was at its top
 * stays there, though it may be another row by its number */
internal void editor_wrap(View *v) {
    EditorText *tx = &v->editor.panel.text;
    if (!tx->shown || v->editor.panel.closed)
        return;
    u32 cols = (u32)editor_cols(v, tx);
    if (tx->rows && tx->row_cols == cols)
        return;
    PageRow first = text_row(tx, (u32)tx->scroll);
    PagePos top = { first.line, first.from + 1 };
    if (v->editor.splitting || v->editor.resizing) {
        /* wrapped anew at every step: it goes by what was there at the first, or it creeps up with each */
        if (!tx->held.line)
            tx->held = top;
        top = tx->held;
    }
    b32 had = tx->rows != 0;
    ArenaPopTo(tx->arena, tx->page_end);
    tx->rows = Page_Wrap(&tx->page, tx->arena, cols, &tx->row_count);
    tx->row_cols = cols;
    if (had)
        tx->scroll = (f32)text_row_of(tx, top);
}

/* ---- the cursor ---- */

/* the cell the cursor is on; NONE if none (a page without cells: a plain cursor) */
internal u32 editor_cur_cell(EditorText *tx) {
    return tx->shown ? Page_CellAt(&tx->page, tx->cur) : NONE;
}

/* the page scrolled so the cursor is in sight, sideways too: all of the cell it is on, or its beginning if that is too long */
internal void editor_show_cursor(View *v, EditorText *tx) {
    f32 row = (f32)text_row_of(tx, tx->cur);
    u32 rows = editor_rows(v, tx);
    if (row < tx->scroll)
        tx->scroll = row;
    if (row > tx->scroll + rows - 1)
        tx->scroll = row - (rows - 1);
    if (tx->rows)
        return; /* wrapped: nothing is further right */

    f32 cols = editor_cols(v, tx);
    u32 cell = editor_cur_cell(tx);
    f32 from = (f32)Page_PlaceAt(&tx->page, tx->cur);
    PagePos end = tx->cur;
    end.col += cell != NONE ? tx->page.cells[cell].len : 1;
    f32 to = Max(from + 1, (f32)Page_PlaceAt(&tx->page, end));
    if (to > tx->across + cols)
        tx->across = ceilf(to - cols);
    if (from < tx->across)
        tx->across = from;
}

/* is the reader at the page's end: the cursor there, and the end in sight */
internal b32 editor_at_end(View *v, EditorText *tx) {
    if (!tx->shown)
        return b_false;
    PagePos end = Page_Home(&tx->page, b_true), cur = tx->cur;
    f32 below = (f32)text_rows(tx) - tx->scroll - (f32)editor_rows(v, tx);
    return cur.line == end.line && cur.col == end.col && below < 1;
}

internal void editor_cursor_to(View *v, EditorText *tx, PagePos at) {
    tx->cur = at;
    tx->unsure = b_false;
    editor_show_cursor(v, tx);
}

/* a step of the cursor: off the page's end, on to the next page */
internal void editor_step(View *v, EditorText *tx, i32 across, i32 down) {
    if (!tx->shown)
        return;
    i32 off = Page_Step(&tx->page, &tx->cur, across, down);
    if (off && tx == &v->editor.text)
        pager_turn(v, off, off < 0);
}

/* where a cell stands in a row, in places from the left; false if no piece of it is in it */
internal b32 cell_in_row(EditorText *tx, u32 cell, PageRow row, f32 *at) {
    PageCell *k = &tx->page.cells[cell];
    u32 from = Max(k->col - 1, row.from), to = Min(k->col - 1 + k->len, row.to);
    if (k->line != row.line || from >= to)
        return b_false;
    u32 begins = Page_PlaceAt(&tx->page, (PagePos){ row.line, row.from + 1 });
    *at = (f32)(row.indent + Page_PlaceAt(&tx->page, (PagePos){ row.line, from + 1 }) - begins);
    return b_true;
}

/* A step up or down in a wrapped text: to the nearest cell in the next row
 * that has another one than the cursor's. None that way: the text is moved a
 * row, so that it can be read to its end. True if the cursor moved */
internal b32 editor_step_row(EditorText *tx, i32 down) {
    u32 on = editor_cur_cell(tx);
    u32 at_row = text_row_of(tx, tx->cur);
    f32 x = 0;
    if (on != NONE)
        cell_in_row(tx, on, text_row(tx, at_row), &x);
    for (i64 r = (i64)at_row + down; r >= 0 && r < text_rows(tx); r += down) {
        PageRow row = text_row(tx, (u32)r);
        u32 best = NONE;
        f32 gap = 0;
        for (u32 c = tx->page.cells_from[row.line]; c < tx->page.cells_from[row.line + 1]; c++) {
            f32 at;
            if (c == on || !cell_in_row(tx, c, row, &at))
                continue;
            if (best == NONE || fabsf(at - x) < gap) {
                best = c;
                gap = fabsf(at - x);
            }
        }
        if (best != NONE) {
            tx->cur = (PagePos){ row.line, tx->page.cells[best].col };
            return b_true;
        }
    }
    tx->scroll = Max(0.0f, tx->scroll + (f32)down);
    return b_false;
}

/* a wrapped text a page up or down, and the cursor on the first cell there is in sight */
internal void editor_leaf(View *v, EditorText *tx, i32 by) {
    u32 rows = editor_rows(v, tx), all = text_rows(tx);
    f32 most = all > rows ? (f32)(all - rows) : 0;
    tx->scroll = Clamp(0.0f, tx->scroll + (f32)by * (f32)Max(1u, rows - 1), most);
    for (u32 r = (u32)tx->scroll; r < all && r < (u32)tx->scroll + rows; r++) {
        PageRow row = text_row(tx, r);
        for (u32 c = tx->page.cells_from[row.line]; c < tx->page.cells_from[row.line + 1]; c++) {
            if (tx->page.cells[c].col - 1 < row.from || tx->page.cells[c].col - 1 >= row.to)
                continue;
            tx->cur = (PagePos){ row.line, tx->page.cells[c].col };
            tx->unsure = b_false;
            return;
        }
    }
}

/* the text to copy: what is selected, or with nothing selected the cell under the cursor */
internal String8 editor_copy_text(EditorText *tx, Arena *arena) {
    Page *page = &tx->page;
    if (tx->sel.line)
        return Page_Slice(page, arena, tx->sel, tx->cur);
    u32 cell = editor_cur_cell(tx);
    if (cell == NONE)
        return Str8(0, 0);
    PagePos at = { page->cells[cell].line, page->cells[cell].col };
    return Page_Slice(page, arena, at, at);
}

/* ---- the mouse ---- */

/* the place under a point of the page: its line kept on the page, its column from 1 */
internal PagePos editor_hit(EditorText *tx, f32 x, f32 y) {
    f32 adv = tx->advance > 0 ? tx->advance : 1;
    f32 lh = tx->line_h > 0 ? tx->line_h : 1;
    i64 r = (i64)tx->first_row + (i64)floorf((y - tx->top) / lh);
    PageRow row = text_row(tx, (u32)Clamp(0, r, (i64)Max(1u, text_rows(tx)) - 1));
    f32 across = Max(0.0f, floorf((x - tx->left) / adv) - (f32)row.indent);
    u32 begins = Page_PlaceAt(&tx->page, (PagePos){ row.line, row.from + 1 });
    PagePos p = { .line = Max(1u, row.line) };
    p.col = Page_ColAt(&tx->page, p.line, begins + (u32)across);
    if (tx->rows)
        p.col = Clamp(row.from + 1, p.col, Max(row.to, row.from + 1));
    return p;
}

/* a press on the page: the cursor there (on the cell there, or the nearest
 * on its line); held and moved, a selection; twice, a word */
internal void editor_press_page(View *v, EditorText *tx, f32 x, f32 y, u32 clicks) {
    v->editor.pager.typing = b_false;
    if (!tx->shown)
        return;
    Page *page = &tx->page;
    PagePos at = editor_hit(tx, x, y);
    tx->unsure = b_false;
    if (clicks >= 2) {
        PagePos from, to;
        if (Page_Word(page, at, &from, &to)) {
            tx->sel = from;
            tx->cur = to;
        }
        return;
    }
    u32 cell = Page_CellAt(page, at);
    if (cell == NONE)
        cell = Page_CellNear(page, at.line, at.col);
    if (cell != NONE) {
        PagePos c = { page->cells[cell].line, page->cells[cell].col };
        tx->cur = c;
    } else
        tx->cur = Page_Clamp(page, at);
    tx->press = Page_Clamp(page, at);
    tx->sel.line = 0; /* a selection only once the mouse moves */
    tx->selecting = b_true;
    v->down = b_true;
}

/* ---- drawing ---- */

/* where a line is drawn, and what lights it */
typedef struct {
    f32 x, base, fs, adv;
    String8 key;              /* the cursor's cell's key: the cells with it light too */
    PagePos sel_from, sel_to; /* the selection, in order; line 0: none */
    u32 *place;               /* of the line's bytes, where each stands on the grid (Page_Places) */
    u32 size;                 /* how many bytes it has */
    u32 from, to;             /* the piece of it in this row */
} LineDraw;

/* where the letter at a byte of the line begins; past its end each byte is a place */
internal f32 line_x(LineDraw const *d, usize at) {
    u32 place = at < d->size ? d->place[at] : d->place[d->size] + (u32)(at - d->size);
    return d->x + place * d->adv;
}

/* a mark under the bytes from..to of the line, as far as they are in this row */
internal void line_mark(Gfx *g, LineDraw const *d, u32 from, u32 to, Color c) {
    from = Max(from, d->from);
    if (d->to < d->size) /* (past a line's end one can be, too) */
        to = Min(to, d->to);
    if (from < to)
        g->rect(g->ctx, line_x(d, from), d->base - d->fs, line_x(d, to) - line_x(d, from), d->fs * 1.35f, c);
}

/* under the line: what is selected on it, and the cells the cursor lights */
internal void editor_line_marks(View *v, EditorText *tx, LineDraw const *d, String8 line, u32 li) {
    Gfx *g = v->g;
    Page *page = &tx->page;
    if (d->sel_from.line && li >= d->sel_from.line && li <= d->sel_to.line) {
        u32 a = li == d->sel_from.line ? d->sel_from.col : 1;
        u32 b = li == d->sel_to.line ? d->sel_to.col : (u32)line.size;
        if (b >= a)
            line_mark(g, d, a - 1, b, Fade(v->pal.in, 0.22f));
    }
    b32 keys = v->editor.focused && tx == editor_keys_text(v);
    b32 panel = tx == &v->editor.panel.text;
    if (!keys && (panel || !d->key.size))
        return; /* (the page's cell stays lit while the panel has the keys: that is what it is about) */
    for (u32 c = page->cells_from[li]; c < page->cells_from[li + 1]; c++) {
        PageCell *k = &page->cells[c];
        b32 cur = li == tx->cur.line && tx->cur.col >= k->col && tx->cur.col < k->col + k->len;
        b32 same = d->key.size && Str8Match(k->key, d->key);
        if (cur || same)
            line_mark(g, d, k->col - 1, k->col - 1 + k->len, Fade(v->pal.in, cur ? 0.40f : 0.20f));
    }
    if (keys && !page->cell_count && li == tx->cur.line) /* a plain cursor */
        line_mark(g, d, tx->cur.col - 1, tx->cur.col, Fade(v->pal.in, 0.40f));
}

#define INK_PLAIN 0xff
#define INK_LINK  0xfe

/* the line's text, in runs of one colour: its paints, then its links over them */
internal void editor_line_text(View *v, EditorText *tx, LineDraw const *d, String8 line, u32 li, u32 *paint_at,
                               Arena *scratch) {
    Gfx *g = v->g;
    Page *page = &tx->page;
    u8 *ink = PushArrayNoZero(scratch, u8, line.size + 1);
    MemSet(ink, INK_PLAIN, line.size);
    while (*paint_at < page->paint_count && page->paints[*paint_at].line < li)
        (*paint_at)++;
    for (u32 q = *paint_at; q < page->paint_count && page->paints[q].line == li; q++) {
        Paint *p = &page->paints[q];
        u8 cls = p->cls < ArrayCount(v->pal.paint) ? p->cls : 0;
        usize from = p->col ? (usize)p->col - 1 : 0;
        for (usize b = from; b < line.size && b < from + p->len; b++)
            ink[b] = cls;
    }
    for (u32 k = 0; k < page->link_count; k++) {
        PageLink *l = &page->links[k];
        if (l->line != li || !l->col)
            continue;
        for (usize b = l->col - 1; b < line.size && b < (usize)l->col - 1 + l->len; b++)
            ink[b] = INK_LINK;
    }
    for (usize a = d->from; a < d->to;) {
        usize b = a;
        while (b < d->to && (ink[b] == ink[a] || d->place[b] == d->place[a])) /* a letter is not cut */
            b++;
        Color c = v->pal.code;
        if (ink[a] == INK_LINK)
            c = v->pal.link;
        else if (ink[a] != INK_PLAIN)
            c = v->pal.paint[ink[a]];
        g->text(g->ctx, Font_Mono, d->fs, line_x(d, a), d->base, Str8Substr(line, a, b), c, d->adv);
        if (ink[a] == Paint_Heading) /* bold, in letters as wide as the others: drawn twice */
            g->text(g->ctx, Font_Mono, d->fs, line_x(d, a) + U(v, 0.6f), d->base, Str8Substr(line, a, b), c, d->adv);
        a = b;
    }
}

/* the line's links: underlined, a click away */
internal void editor_line_links(View *v, EditorText *tx, LineDraw const *d, String8 line, u32 li) {
    Gfx *g = v->g;
    Page *page = &tx->page;
    f32 top = d->base - d->fs;
    f32 tall = d->fs * 1.35f;
    for (u32 k = 0; k < page->link_count; k++) {
        PageLink *l = &page->links[k];
        if (l->line != li || l->col == 0 || l->col - 1 >= line.size)
            continue;
        u32 from = Max(l->col - 1, d->from), to = Min(l->col - 1 + l->len, d->to);
        if (from >= to)
            continue;
        f32 px = line_x(d, from);
        f32 pw = line_x(d, to) - px;
        if (mouse_in(v, px, top, pw, tall))
            g->rect(g->ctx, px, top, pw, tall, v->pal.hover);
        g->rect(g->ctx, px, d->base + d->fs * 0.15f, pw, 1, v->pal.link);
        hot_add(v, px, top, pw, tall, tx == &v->editor.panel.text ? Hot_PanelLink : Hot_EditorLink, k);
    }
}

/* at the text's right edge, when there is more of it than fits: how much of it is in sight, and where that is */
internal void draw_text_bar(View *v, EditorText *tx, f32 right, f32 top, f32 bottom, u32 rows) {
    u32 all = text_rows(tx);
    if (all <= rows)
        return;
    Gfx *g = v->g;
    f32 h = bottom - top;
    f32 thumb = Max(U(v, 18), h * (f32)rows / (f32)all);
    f32 at = top + (h - thumb) * tx->scroll / (f32)(all - rows);
    g->rect(g->ctx, right - U(v, 6), top, U(v, 4), h, Fade(v->pal.panel_line, 0.35f));
    g->rect(g->ctx, right - U(v, 6), at, U(v, 4), thumb, Fade(v->pal.dim, 0.75f));
}

/* a line that goes on past an edge says so there, in the margin, so wide */
internal void draw_goes_on(View *v, LineDraw const *d, f32 x, f32 wide, b32 right) {
    Gfx *g = v->g;
    g->rect(g->ctx, x, d->base - d->fs, wide, d->fs * 1.35f, v->pal.panel);
    g->text(g->ctx, Font_Bold, d->fs, x + U(v, 1), d->base, right ? Str8Lit("\xe2\x80\xba") : Str8Lit("\xe2\x80\xb9"),
            v->pal.in, 0);
}

/* the text's rows, from the first scrolled to, as many as fit between top and bottom */
internal void draw_editor_lines(View *v, EditorText *tx, f32 x, f32 w, f32 top, f32 bottom) {
    Gfx *g = v->g;
    Page *page = &tx->page;
    f32 cs = U(v, EDITOR_CODE);
    f32 lh = editor_line_h(v);
    f32 adv = g->mono_advance(g->ctx) * cs;
    u32 rows = (u32)Max(1.0f, (bottom - top) / lh);
    u32 all = text_rows(tx);
    f32 most = all > rows ? (f32)(all - rows) : 0;
    tx->scroll = Clamp(0, tx->scroll, most);
    f32 cols =
        (w - U(v, 28)) / adv; /* what fits across (editor_cols); the rest by the cursor, or Shift and the wheel */
    tx->across = tx->rows ? 0 : Clamp(0, tx->across, Max(0.0f, page->widest - cols));
    u32 first = (u32)tx->scroll;
    f32 left = x + U(v, 14) - (f32)(u32)tx->across * adv;
    tx->left = left;
    tx->top = top;
    tx->line_h = lh;
    tx->advance = adv;
    tx->first_row = first;

    LineDraw d = { .x = left, .fs = cs, .adv = adv };
    u32 cell = editor_cur_cell(tx);
    if (cell != NONE)
        d.key = page->cells[cell].key;
    if (tx->sel.line) {
        d.sel_from = tx->sel;
        d.sel_to = tx->cur;
        Page_Order(&d.sel_from, &d.sel_to);
    }
    ArenaTemp t = ScratchGet(0, 0);
    u32 paint_at = 0;
    String8 line = { 0 };
    u32 li = 0;
    for (u32 r = first; r < all && r < first + rows; r++) { /* no half row at the foot */
        d.base = top + (r - first + 1) * lh - lh * 0.25f;
        PageRow row = text_row(tx, r);
        if (row.line != li) {
            li = row.line;
            line = Page_Line(page, li);
            d.place = Page_Places(t.arena, line);
            d.size = (u32)line.size;
        }
        d.from = row.from;
        d.to = row.to;
        d.x = left + ((f32)row.indent - (f32)d.place[row.from]) * adv;
        editor_line_marks(v, tx, &d, line, li);
        editor_line_text(v, tx, &d, line, li, &paint_at, t.arena);
        editor_line_links(v, tx, &d, line, li);
        if (!tx->rows && (f32)d.place[d.size] > (f32)(u32)tx->across + cols + 0.5f)
            draw_goes_on(v, &d, x + w - U(v, 14), U(v, 14) + 1, b_true);
        if ((u32)tx->across && line.size)
            draw_goes_on(v, &d, x, U(v, 14), b_false);
    }
    draw_text_bar(v, tx, x + w, top, bottom, rows);
    ScratchRelease(t);
}
