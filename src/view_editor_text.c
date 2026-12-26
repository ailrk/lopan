/*
 * The text of the editor: the page it holds, its cursor, what is selected
 * of it, the wheel over it, and how its lines are drawn. What a page is
 * made of, and the cursor's steps in it, are lopan_page.c's (a Page).
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

internal f32 editor_line_h(View *v) {
    return U(v, EDITOR_CODE) * 1.35f;
}

internal void editor_drop_page(View *v) {
    if (v->editor.text.arena)
        ArenaRelease(v->editor.text.arena);
    v->editor.text.arena = 0;
    v->editor.text.shown = b_false;
    MemZero(&v->editor.text.page, sizeof(v->editor.text.page));
}

/* ---- the cursor ---- */

/* the cell the cursor is on; NONE if none (a page without cells: a plain cursor) */
internal u32 editor_cur_cell(View *v) {
    return v->editor.text.shown ? Page_CellAt(&v->editor.text.page, v->editor.text.cur) : NONE;
}

/* the page scrolled so the cursor is in sight */
internal void editor_show_cursor(View *v) {
    f32 line = (f32)v->editor.text.cur.line - 1;
    u32 rows = editor_rows(v);
    if (line < v->editor.text.scroll)
        v->editor.text.scroll = line;
    if (line > v->editor.text.scroll + rows - 1)
        v->editor.text.scroll = line - (rows - 1);
}

/* is the reader at the page's end: the cursor there, and the end in sight */
internal b32 editor_at_end(View *v) {
    if (!v->editor.text.shown)
        return b_false;
    PagePos end = Page_Home(&v->editor.text.page, b_true), cur = v->editor.text.cur;
    f32 below = (f32)v->editor.text.page.lines - v->editor.text.scroll - (f32)editor_rows(v);
    return cur.line == end.line && cur.col == end.col && below < 1;
}

internal void editor_cursor_to(View *v, PagePos at) {
    v->editor.text.cur = at;
    editor_show_cursor(v);
}

/* a step of the cursor: off the page's end, on to the next page */
internal void editor_step(View *v, i32 across, i32 down) {
    if (!v->editor.text.shown)
        return;
    i32 off = Page_Step(&v->editor.text.page, &v->editor.text.cur, across, down);
    if (off)
        pager_turn(v, off, off < 0);
}

/* the text to copy: what is selected, or with nothing selected the cell under the cursor */
internal String8 editor_copy_text(View *v, Arena *arena) {
    Page *page = &v->editor.text.page;
    if (v->editor.text.sel.line)
        return Page_Slice(page, arena, v->editor.text.sel, v->editor.text.cur);
    u32 cell = editor_cur_cell(v);
    if (cell == NONE)
        return Str8(0, 0);
    PagePos at = { page->cells[cell].line, page->cells[cell].col };
    return Page_Slice(page, arena, at, at);
}

/* ---- the mouse ---- */

/* the place under a point of the page: its line kept on the page, its column from 1 */
internal PagePos editor_hit(View *v, f32 x, f32 y) {
    f32 adv = v->editor.text.advance > 0 ? v->editor.text.advance : 1;
    f32 lh = v->editor.text.line_h > 0 ? v->editor.text.line_h : 1;
    i64 line = (i64)v->editor.text.first_line + (i64)floorf((y - v->editor.text.top) / lh) + 1;
    i64 col = (i64)floorf((x - v->editor.text.left) / adv) + 1;
    PagePos p = { (u32)Clamp(1, line, (i64)Max(1u, v->editor.text.page.lines)), (u32)Max(1, col) };
    return p;
}

/* a press on the page: the cursor there (on the cell there, or the nearest
 * on its line); held and moved, a selection; twice, a word */
internal void editor_press_page(View *v, f32 x, f32 y, u32 clicks) {
    v->editor.pager.typing = b_false;
    if (!v->editor.text.shown)
        return;
    Page *page = &v->editor.text.page;
    PagePos at = editor_hit(v, x, y);
    if (clicks >= 2) {
        PagePos from, to;
        if (Page_Word(page, at, &from, &to)) {
            v->editor.text.sel = from;
            v->editor.text.cur = to;
        }
        return;
    }
    u32 cell = Page_CellAt(page, at);
    if (cell == NONE)
        cell = Page_CellNear(page, at.line, at.col);
    if (cell != NONE) {
        PagePos c = { page->cells[cell].line, page->cells[cell].col };
        v->editor.text.cur = c;
    } else
        v->editor.text.cur = Page_Clamp(page, at);
    v->editor.text.press = Page_Clamp(page, at);
    v->editor.text.sel.line = 0; /* a selection only once the mouse moves */
    v->editor.text.selecting = b_true;
    v->down = b_true;
}

/* ---- drawing ---- */

/* where a line is drawn, and what lights it */
typedef struct {
    f32 x, base, fs, adv;
    String8 key;              /* the cursor's cell's key: the cells with it light too */
    PagePos sel_from, sel_to; /* the selection, in order; line 0: none */
} LineDraw;

/* under the line: what is selected on it, and the cells the cursor lights */
internal void editor_line_marks(View *v, LineDraw const *d, String8 line, u32 li) {
    Gfx *g = v->g;
    Page *page = &v->editor.text.page;
    f32 top = d->base - d->fs;
    f32 tall = d->fs * 1.35f;
    if (d->sel_from.line && li >= d->sel_from.line && li <= d->sel_to.line) {
        u32 a = li == d->sel_from.line ? d->sel_from.col : 1;
        u32 b = li == d->sel_to.line ? d->sel_to.col : (u32)line.size;
        if (b >= a)
            g->rect(g->ctx, d->x + (a - 1) * d->adv, top, (b - a + 1) * d->adv, tall, Fade(v->pal.in, 0.22f));
    }
    if (!v->editor.focused && !d->key.size)
        return;
    for (u32 c = page->cells_from[li]; c < page->cells_from[li + 1]; c++) {
        PageCell *k = &page->cells[c];
        b32 cur = li == v->editor.text.cur.line && v->editor.text.cur.col >= k->col &&
                  v->editor.text.cur.col < k->col + k->len;
        b32 same = d->key.size && Str8Match(k->key, d->key);
        if (cur || same)
            g->rect(g->ctx, d->x + (k->col - 1) * d->adv, top, k->len * d->adv, tall,
                    Fade(v->pal.in, cur ? 0.40f : 0.20f));
    }
    if (v->editor.focused && !page->cell_count && li == v->editor.text.cur.line) /* a plain cursor */
        g->rect(g->ctx, d->x + (v->editor.text.cur.col - 1) * d->adv, top, d->adv, tall, Fade(v->pal.in, 0.40f));
}

#define INK_PLAIN 0xff
#define INK_LINK  0xfe

/* the line's text, in runs of one colour: its paints, then its links over them */
internal void editor_line_text(View *v, LineDraw const *d, String8 line, u32 li, u32 *paint_at, Arena *scratch) {
    Gfx *g = v->g;
    Page *page = &v->editor.text.page;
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
    for (usize a = 0; a < line.size;) {
        usize b = a;
        while (b < line.size && ink[b] == ink[a])
            b++;
        Color c = v->pal.code;
        if (ink[a] == INK_LINK)
            c = v->pal.link;
        else if (ink[a] != INK_PLAIN)
            c = v->pal.paint[ink[a]];
        g->text(g->ctx, Font_Mono, d->fs, d->x + a * d->adv, d->base, Str8Substr(line, a, b), c, d->adv);
        a = b;
    }
}

/* the line's links: underlined, a click away */
internal void editor_line_links(View *v, LineDraw const *d, String8 line, u32 li) {
    Gfx *g = v->g;
    Page *page = &v->editor.text.page;
    f32 top = d->base - d->fs;
    f32 tall = d->fs * 1.35f;
    for (u32 k = 0; k < page->link_count; k++) {
        PageLink *l = &page->links[k];
        if (l->line != li || l->col == 0 || l->col - 1 >= line.size)
            continue;
        f32 px = d->x + (l->col - 1) * d->adv;
        f32 pw = Min(l->len, (u32)line.size - (l->col - 1)) * d->adv;
        if (mouse_in(v, px, top, pw, tall))
            g->rect(g->ctx, px, top, pw, tall, v->pal.hover);
        g->rect(g->ctx, px, d->base + d->fs * 0.15f, pw, 1, v->pal.link);
        hot_add(v, px, top, pw, tall, Hot_EditorLink, k);
    }
}

/* the page's lines, from the first scrolled to, as many as fit between top and bottom */
internal void draw_editor_lines(View *v, f32 x, f32 w, f32 top, f32 bottom) {
    Gfx *g = v->g;
    Page *page = &v->editor.text.page;
    f32 cs = U(v, EDITOR_CODE);
    f32 lh = editor_line_h(v);
    f32 adv = g->mono_advance(g->ctx) * cs;
    u32 rows = (u32)Max(1.0f, (bottom - top) / lh);
    f32 most = page->lines > rows ? (f32)(page->lines - rows) : 0;
    v->editor.text.scroll = Clamp(0, v->editor.text.scroll, most);
    f32 cols = (w - U(v, 28)) / adv; /* what fits across; the rest by Shift and the wheel */
    v->editor.text.across = Clamp(0, v->editor.text.across, Max(0.0f, page->widest - cols));
    u32 first = (u32)v->editor.text.scroll;
    f32 left = x + U(v, 14) - (f32)(u32)v->editor.text.across * adv;
    v->editor.text.left = left;
    v->editor.text.top = top;
    v->editor.text.line_h = lh;
    v->editor.text.advance = adv;
    v->editor.text.first_line = first;

    LineDraw d = { .x = left, .fs = cs, .adv = adv };
    u32 cell = editor_cur_cell(v);
    if (cell != NONE)
        d.key = page->cells[cell].key;
    if (v->editor.text.sel.line) {
        d.sel_from = v->editor.text.sel;
        d.sel_to = v->editor.text.cur;
        Page_Order(&d.sel_from, &d.sel_to);
    }
    ArenaTemp t = ScratchGet(0, 0);
    u32 paint_at = 0;
    for (u32 li = first + 1; li <= page->lines; li++) {
        d.base = top + (li - first) * lh - lh * 0.25f;
        if (d.base > bottom + lh)
            break;
        String8 line = Page_Line(page, li);
        editor_line_marks(v, &d, line, li);
        editor_line_text(v, &d, line, li, &paint_at, t.arena);
        editor_line_links(v, &d, line, li);
    }
    ScratchRelease(t);
}
