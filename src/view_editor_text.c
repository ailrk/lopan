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

internal void editor_drop_page(EditorText *tx);

/* a text made of an answer, in place of the one before */
internal void editor_text_make(EditorText *tx, PageAnswer const *answer) {
    editor_drop_page(tx);
    tx->arena = ArenaAlloc(GB(4)); /* reserved, not used: a source's answer may be a GB, and its rows more */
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
    tx->filtered = b_false;
    tx->shown = b_false;
    MemZero(&tx->page, sizeof(tx->page));
}

/* ---- rows ----
 * What is drawn one under the other: the lines, or where they are wrapped (in
 * the panel) the pieces of them. Scrolling goes by rows */

internal u32 text_rows(EditorText *tx) {
    if (tx->filtered && !tx->rows)
        return 0;
    return tx->rows ? tx->row_count : tx->page.lines;
}

/* how wide the widest of them is, in places */
internal u32 text_widest(EditorText *tx) {
    return tx->rows ? tx->rows_widest : tx->page.widest;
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

/* is the line shown: all are, but for those a search left out */
internal b32 text_sees(EditorText *tx, u32 line) {
    return !tx->filtered || (tx->rows && text_row(tx, text_row_of(tx, (PagePos){ line, 1 })).line == line);
}

/* the first cell there is, or the last (`end`), of what is shown */
internal PagePos text_home(EditorText *tx, b32 end) {
    if (!tx->filtered || !tx->rows)
        return Page_Home(&tx->page, end);
    for (u32 k = 0; k < tx->row_count; k++) {
        u32 line = tx->rows[end ? tx->row_count - 1 - k : k].line;
        u32 from = tx->page.cells_from[line], to = tx->page.cells_from[line + 1];
        if (from < to)
            return (PagePos){ line, tx->page.cells[end ? to - 1 : from].col };
    }
    return (PagePos){ tx->rows[end ? tx->row_count - 1 : 0].line, 1 };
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
    tx->rows = Page_Wrap(&tx->page, tx->arena, cols, v->editor.panel.hide, &tx->row_count, &tx->rows_widest);
    tx->row_cols = cols;
    tx->filtered = v->editor.panel.hide != 0;
    if (!tx->row_count)
        tx->rows = 0;
    if (had)
        tx->scroll = (f32)text_row_of(tx, top);
}

/* ---- the cursor ---- */

/* the cell the cursor is on; NONE if none (a page without cells: a plain cursor) */
internal u32 editor_cur_cell(EditorText *tx) {
    if (!tx->shown || !text_sees(tx, tx->cur.line))
        return NONE;
    return Page_CellAt(&tx->page, tx->cur);
}

/* The heading a row is under, if that is above it: the last line before it
 * that begins as one (CLASS 6). Over a table it says what its columns are,
 * and stays in sight while the reader is further down. In the panel, whose
 * lines are wrapped, only over a table; 0: none */
internal u32 text_head(View *v, EditorText *tx, u32 row) {
    if (!tx->shown || row >= text_rows(tx))
        return 0;
    u32 line = text_row(tx, row).line;
    if (tx ==
        &v->editor.panel.text) /* (also where only one of its parts is shown: a part's name is no head over its rows) */
        return tx->page.table[line] != line ? tx->page.table[line] : 0;
    row = line - 1; /* as many lines are above it, in sight or not */
    u32 head = 0;
    for (u32 k = 0; k < tx->page.paint_count && tx->page.paints[k].line <= row; k++) {
        Paint *p = &tx->page.paints[k];
        /* (on a tab with `aside` a title is over its own lines only, and is not kept in sight) */
        if (p->cls == Paint_Heading && p->col == 1 && !(v->editor.tab.aside && tx->page.title[p->line]))
            head = p->line;
    }
    return head;
}

/* the heading that stands over the first row, as a row: all of its line */
internal PageRow head_row(EditorText *tx) {
    return (PageRow){ .line = tx->head_line, .to = (u32)Page_Line(&tx->page, tx->head_line).size };
}

/* scrolled down or up so that the cursor's row is in sight, and not under a heading that stands there */
internal void editor_show_row(View *v, EditorText *tx) {
    f32 row = (f32)text_row_of(tx, tx->cur);
    u32 rows = editor_rows(v, tx);
    f32 under = text_head(v, tx, (u32)row) && rows > 2 ? 1 : 0;
    if (row - under < tx->scroll)
        tx->scroll = row - under;
    if (row > tx->scroll + rows - 1)
        tx->scroll = row - (rows - 1);
}

/* so many places to the right, as far as there is something */
internal void editor_go_across(View *v, EditorText *tx, f32 to) {
    f32 most = Max(0.0f, (f32)text_widest(tx) - editor_cols(v, tx));
    tx->across = tx->shown_across = Clamp(0.0f, to, most);
}

/* and sideways, too: all of the cell the cursor is on, or its beginning if that is too long */
internal void editor_show_cursor(View *v, EditorText *tx) {
    if (!tx->shown)
        return;
    editor_show_row(v, tx);
    f32 cols = editor_cols(v, tx);
    if ((f32)text_widest(tx) <= cols)
        return;
    PageRow row = text_row(tx, text_row_of(tx, tx->cur));
    u32 begins = Page_PlaceAt(&tx->page, (PagePos){ row.line, row.from + 1 });
    u32 cell = editor_cur_cell(tx);
    PagePos end = tx->cur;
    end.col += cell != NONE ? tx->page.cells[cell].len : 1;
    f32 from = (f32)(row.indent + Page_PlaceAt(&tx->page, tx->cur) - begins);
    f32 to = Max(from + 1, (f32)(row.indent + Page_PlaceAt(&tx->page, end) - begins));
    f32 across = tx->shown_across;
    if (to > across + cols)
        across = ceilf(to - cols);
    if (from < across)
        across = from;
    if (across != tx->shown_across)
        editor_go_across(v, tx, across);
}

/* is the reader at the page's end: the cursor there, and the end in sight */
internal b32 editor_at_end(View *v, EditorText *tx) {
    if (!tx->shown)
        return b_false;
    PagePos end = text_home(tx, b_true), cur = tx->cur;
    f32 below = (f32)text_rows(tx) - tx->scroll - (f32)editor_rows(v, tx);
    return cur.line == end.line && cur.col == end.col && below < 1;
}

/* the cursor at a place, and that in sight; sideways the text stays, it is the reader who goes there (editor_show_cursor) */
internal void editor_cursor_to(View *v, EditorText *tx, PagePos at) {
    tx->cur = at;
    tx->unsure = b_false;
    editor_show_row(v, tx);
}

/* To the end of the page: the cursor on its last cell. Where a tab's end is what
 * matters (a log), its last line comes in sight, too, though the last cell
 * may be far above it, a link in the second line */
internal void editor_to_end(View *v, EditorText *tx) {
    editor_cursor_to(v, tx, text_home(tx, b_true));
    if (tx == &v->editor.text && v->editor.tab.end)
        tx->scroll = Max(0.0f, (f32)text_rows(tx) - (f32)editor_rows(v, tx));
}

/* a step of the cursor: off the page's end, on to the next page */
internal void editor_step(View *v, EditorText *tx, i32 across, i32 down) {
    if (!tx->shown)
        return;
    if (tx->filtered) {
        /* over the lines that the search left out; back, if there is none to stand on that way */
        PagePos was = tx->cur, before;
        do {
            before = tx->cur;
            if (Page_Step(&tx->page, &tx->cur, across, down) ||
                (tx->cur.line == before.line && tx->cur.col == before.col)) {
                tx->cur = was;
                return;
            }
        } while (!text_sees(tx, tx->cur.line));
        return;
    }
    i32 off = Page_Step(&tx->page, &tx->cur, across, down);
    if (off && tx == &v->editor.text)
        pager_turn(v, off, off < 0);
}

/* The wheel has moved the text, and not the cursor: the first arrow takes it
 * to what is seen, to the row nearest to where it was that there is something
 * on to stand, and the text stays. False if it is in sight, or none is there */
internal b32 editor_step_into_sight(View *v, EditorText *tx);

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

internal b32 editor_step_into_sight(View *v, EditorText *tx) {
    if (!tx->shown || !text_rows(tx))
        return b_false;
    u32 rows = editor_rows(v, tx), at = text_row_of(tx, tx->cur), first = (u32)tx->scroll;
    u32 last = Min(first + Max(rows, 1u), text_rows(tx)) - 1;
    if (rows > 2 && text_head(v, tx, first))
        first++; /* a heading stands over that one */
    if (at >= first && at <= last)
        return b_false;
    b32 above = at < first; /* it was further up: from the top */
    f32 x = 0;
    u32 on = editor_cur_cell(tx);
    if (on != NONE)
        cell_in_row(tx, on, text_row(tx, at), &x);
    for (u32 n = 0; first + n <= last; n++) {
        PageRow row = text_row(tx, above ? first + n : last - n);
        u32 best = NONE;
        f32 gap = 0, its;
        for (u32 c = tx->page.cells_from[row.line]; c < tx->page.cells_from[row.line + 1]; c++)
            if (cell_in_row(tx, c, row, &its) && (best == NONE || fabsf(its - x) < gap)) {
                best = c;
                gap = fabsf(its - x);
            }
        if (best == NONE && tx->page.cell_count)
            continue;
        tx->cur = best != NONE ? (PagePos){ row.line, tx->page.cells[best].col }
                               : Page_Clamp(&tx->page, (PagePos){ row.line, tx->cur.col });
        return b_true;
    }
    return b_false;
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
    i64 next = (i64)at_row + down;
    if (tx->filtered && !tx->page.cell_count && next >= 0 && next < text_rows(tx)) {
        tx->cur.line = text_row(tx, (u32)next).line; /* (a page without cells: a line down) */
        tx->cur = Page_Clamp(&tx->page, tx->cur);
        return b_true;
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
    if (tx->sel.line && tx->filtered) { /* what one sees is what is copied */
        PagePos from = tx->sel, to = tx->cur;
        Page_Order(&from, &to);
        String8 out = { 0 };
        for (u32 l = from.line; l <= to.line && l <= page->lines; l++) {
            if (!text_sees(tx, l))
                continue;
            PagePos a = l == from.line ? from : (PagePos){ l, 1 };
            PagePos b = l == to.line ? to : (PagePos){ l, Max(1u, (u32)Page_Line(page, l).size) };
            String8 line = Page_Slice(page, arena, a, b);
            out = out.size ? Str8Cat3(arena, out, Str8Lit("\n"), line) : line;
        }
        return out;
    }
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
    b32 on_head = tx->head_line && r == (i64)tx->first_row; /* the heading that stands there */
    PageRow row = on_head ? head_row(tx) : text_row(tx, (u32)Clamp(0, r, (i64)Max(1u, text_rows(tx)) - 1));
    f32 across = Max(0.0f, floorf((x - tx->left) / adv) - (f32)row.indent);
    u32 begins = Page_PlaceAt(&tx->page, (PagePos){ row.line, row.from + 1 });
    PagePos p = { .line = Max(1u, row.line) };
    p.col = Page_ColAt(&tx->page, p.line, begins + (u32)across);
    if (tx->rows)
        p.col = Clamp(row.from + 1, p.col, Max(row.to, row.from + 1));
    return p;
}

/* how many letters a line's first column has, with what stands before it */
internal u32 first_column(String8 line) {
    usize end = 0;
    while (end < line.size && line.str[end] == ' ')
        end++;
    while (end < line.size && !(line.str[end] == ' ' && (end + 1 == line.size || line.str[end + 1] == ' ')))
        end++;
    return (u32)end;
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
    b32 panel = tx == &v->editor.panel.text;
    /* a row that holds others, clicked anywhere on its words: it opens, but for what a click does something else with */
    b32 own = cell != NONE && (page->cells[cell].edit.size || Page_HidesAt(page, at));
    if (panel && !own && at.col <= Page_Line(page, at.line).size && fold_toggle(v, at.line)) {
        tx->press = Page_Clamp(page, at); /* (held on, the mouse selects from there, as anywhere) */
        tx->selecting = v->down = b_true;
        return;
    }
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
    if (panel)
        panel_lead(v);
    if (panel_can_show(v, tx, at))
        panel_show(v);
}

/* ---- drawing ---- */

/* where a line is drawn, and what lights it */
struct LineDraw {
    f32 x, base, fs, adv;
    String8 key;              /* the cursor's cell's key: the cells with it light too */
    PagePos sel_from, sel_to; /* the selection, in order; line 0: none */
    u32 *place;               /* of the line's bytes, where each stands on the grid (Page_Places) */
    u32 size;                 /* how many bytes it has */
    u32 from, to;             /* the piece of it in this row */
};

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

internal void draw_find_marks(View *v, LineDraw const *d, u32 line);
internal b32 text_tinted(View *v, EditorText *tx);
internal void draw_tint(View *v, EditorText *tx, LineDraw const *d, u32 line);
internal void draw_table_row(View *v, EditorText *tx, u32 line, u32 row, f32 x, f32 w, f32 y, f32 h);
internal String8 row_key(EditorText *tx, u32 line);
internal void draw_lit_row(View *v, EditorText *tx, String8 on, u32 line, u32 above, u32 below, b32 frame, f32 x, f32 w,
                           f32 y, f32 h);

#define LIT_TOGETHER 2 /* places between two cells of one KEY that are still one thing to look at */

/* What is under the pointer is seen beside what the cursor lights, and not taken for it: a frame round it, and round
 * all of it, though its cells stand a place or two apart (a number's bytes) */
internal void line_frame(View *v, LineDraw const *d, u32 from, u32 to, f32 thick, f32 fill, Color c) {
    from = Max(from, d->from);
    if (d->to < d->size)
        to = Min(to, d->to);
    if (from >= to)
        return;
    f32 x = line_x(d, from), line = Max(1.0f, floorf(U(v, thick)));
    if (fill > 0)
        line_mark(v->g, d, from, to, Fade(c, fill));
    Gfx_Frame(v->g, x - line, d->base - d->fs, line_x(d, to) - x + line * 2, d->fs * 1.35f, line, Fade(c, 0.75f));
}

/* cells that stand together on a line, framed as one: `next` is the next of them, or, with none, what there is so far */
typedef struct {
    u32 from, to;
    f32 thick, fill;
    Color c;
} LitRun;

internal void lit_run(View *v, LineDraw const *d, LitRun *run, PageCell const *next) {
    if (run->to && (!next || next->col - 1 > run->to + LIT_TOGETHER)) {
        line_frame(v, d, run->from, run->to, run->thick, run->fill, run->c);
        run->to = 0;
    }
    if (!next)
        return;
    if (!run->to)
        run->from = next->col - 1;
    run->to = Max(run->to, next->col - 1 + next->len);
}

/* under the line: what is looked for, what is selected on it, and the cells the cursor and the pointer light */
internal void editor_line_marks(View *v, EditorText *tx, LineDraw const *d, String8 line, u32 li) {
    Gfx *g = v->g;
    Page *page = &tx->page;
    draw_tint(v, tx, d, li);
    if (tx == &v->editor.text)
        draw_find_marks(v, d, li);
    if (d->sel_from.line && li >= d->sel_from.line && li <= d->sel_to.line) {
        u32 a = li == d->sel_from.line ? d->sel_from.col : 1;
        u32 b = li == d->sel_to.line ? d->sel_to.col : (u32)line.size;
        if (b >= a)
            line_mark(g, d, a - 1, b, Fade(v->pal.in, 0.22f));
    }
    b32 keys = v->editor.focused && tx == editor_keys_text(v), panel_text = tx == &v->editor.panel.text;
    b32 its =
        keys || tx == &v->editor.text; /* (the page's cell stays lit while the panel has the keys: it is about that) */
    String8 cursor = v->editor.lit_cursor, pointer = v->editor.lit_pointer;
    /* the panel has the keys, and is on what the page has not: what the page's cursor is on is not meant now */
    b32 elsewhere = !keys && its && v->editor.focused && !Str8Match(cursor, d->key);
    b32 tinted = text_tinted(v, tx);
    b32 whole = row_key(tx, li).size > 0; /* a row that is one thing is lit as one (draw_lit_row) */
    LitRun by_pointer = { .thick = 1, .fill = tinted ? 0 : 0.16f, .c = v->pal.in };
    LitRun by_cursor = { .thick = 1, .c = Fade(v->pal.ink, elsewhere ? 0.4f : 1) };
    for (u32 c = page->cells_from[li]; c < page->cells_from[li + 1]; c++) {
        PageCell *k = &page->cells[c];
        b32 cur = its && li == tx->cur.line && tx->cur.col >= k->col && tx->cur.col < k->col + k->len;
        b32 same = k->key.size && ((d->key.size && its && Str8Match(k->key, d->key)) || Str8Match(k->key, cursor));
        if (cur ? !whole || keys : same && !tinted && !whole)
            line_mark(g, d, k->col - 1, k->col - 1 + k->len, Fade(v->pal.in, elsewhere ? 0.12f : cur ? 0.40f : 0.24f));
        if (same && tinted && !whole)
            lit_run(v, d, &by_cursor, k);
        if (k->key.size && !whole && Str8Match(k->key, pointer))
            lit_run(v, d, &by_pointer, k);
    }
    lit_run(v, d, &by_cursor, 0);
    lit_run(v, d, &by_pointer, 0);
    if (keys && panel_text && li == tx->cur.line && !d->from && editor_cur_cell(tx) == NONE && page->cell_count)
        line_mark(g, d, 0, first_column(line), Fade(v->pal.in, 0.40f)); /* a row that is no cell: its name */
    if (keys && !page->cell_count && li == tx->cur.line)                /* a plain cursor */
        line_mark(g, d, tx->cur.col - 1, tx->cur.col, Fade(v->pal.in, 0.40f));
}

#define INK_PLAIN 0xff
#define INK_LINK  0xfe

/* the line's text, in runs of one colour: its paints, then its links over them */
internal void editor_line_text(View *v, EditorText *tx, LineDraw const *d, String8 line, u32 li, u32 *paint_at,
                               Arena *scratch) {
    Gfx *g = v->g;
    Page *page = &tx->page;
    b32 tinted = text_tinted(v, tx);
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
            c = (tinted ? v->pal.tint_paint : v->pal.paint)[ink[a]];
        FontId font = ink[a] == Paint_Heading ? Font_MonoBold : Font_Mono;
        g->text(g->ctx, font, d->fs, line_x(d, a), d->base, Str8Substr(line, a, b), c, d->adv);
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

/* what is hidden on the line and can be shown: dots under it, a click away, too */
internal void editor_line_hidden(View *v, EditorText *tx, LineDraw const *d, String8 line, u32 li) {
    Gfx *g = v->g;
    for (u32 k = 0; k < tx->page.hidden_count; k++) {
        PageHidden *h = &tx->page.hidden[k];
        if (h->line != li || h->col - 1 >= line.size || !panel_can_show(v, tx, (PagePos){ li, h->col }))
            continue;
        u32 from = Max(h->col - 1, d->from), to = Min(h->col - 1 + h->len, d->to);
        if (from >= to)
            continue;
        f32 left = line_x(d, from), right = line_x(d, to), dot = Max(1.0f, floorf(U(v, 1.5f)));
        if (mouse_in(v, left, d->base - d->fs, right - left, d->fs * 1.35f))
            g->rect(g->ctx, left, d->base - d->fs, right - left, d->fs * 1.35f, v->pal.hover);
        for (f32 x = left; x + dot <= right; x += dot * 3)
            g->rect(g->ctx, x, d->base + d->fs * 0.15f, dot, dot, v->pal.link);
    }
}

/* At the text's right edge, when there is more of it than fits: how much of
 * it is in sight, and where that is. Its handle is held to go elsewhere */
internal void draw_text_bar(View *v, EditorText *tx, f32 right, f32 top, f32 bottom, u32 rows) {
    u32 all = text_rows(tx);
    tx->bar_h = 0;
    if (all <= rows)
        return;
    Gfx *g = v->g;
    b32 panel = tx == &v->editor.panel.text;
    f32 h = bottom - top, wide = U(v, 13);
    f32 thumb = Min(h, Max(U(v, 28), h * (f32)rows / (f32)all));
    f32 at = top + (h - thumb) * tx->scroll / (f32)(all - rows);
    tx->bar_top = top;
    tx->bar_h = h;
    tx->thumb_h = thumb;
    b32 grabbed = v->editor.barring == 1u + (panel ? Bar_Panel : 0);
    b32 over = grabbed || mouse_in(v, right - U(v, 4) - wide, top, wide, h);
    f32 w = U(v, over ? 8 : 5), x = right - U(v, 5) - w;
    g->rect(g->ctx, x, top, w, h, Fade(v->pal.panel_line, 0.35f));
    g->rect(g->ctx, x, at, w, thumb, grabbed ? v->pal.in : Fade(v->pal.dim, over ? 0.95f : 0.7f));
    hot_add(v, right - U(v, 4) - wide, top, wide, h, Hot_TextBar, panel);
}

/* the one at its foot, where it is wider than its room */
internal void draw_foot_bar(View *v, EditorText *tx, f32 x, f32 wide, f32 y) {
    f32 cols = editor_cols(v, tx), all = (f32)text_widest(tx);
    tx->bar_w = 0;
    if (all <= cols)
        return;
    Gfx *g = v->g;
    b32 panel = tx == &v->editor.panel.text;
    f32 left = x + U(v, 14), w = wide - U(v, EDITOR_PAD), room = U(v, EDITOR_BAR);
    f32 thumb = Min(w, Max(U(v, 28), w * cols / all));
    tx->bar_left = left;
    tx->bar_w = w;
    tx->bar_y = y + room / 2;
    tx->thumb_w = thumb;
    b32 grabbed = v->editor.barring == 1u + Bar_Foot + (panel ? Bar_Panel : 0);
    b32 over = grabbed || mouse_in(v, left, y, w, room);
    f32 h = U(v, over ? 8 : 5), by = y + (room - h) / 2;
    g->rect(g->ctx, left, by, w, h, Fade(v->pal.panel_line, 0.35f));
    g->rect(g->ctx, left + (w - thumb) * tx->shown_across / (all - cols), by, thumb, h,
            grabbed ? v->pal.in : Fade(v->pal.dim, over ? 0.95f : 0.7f));
    hot_add(v, left, y, w, room, Hot_TextBar, Bar_Foot | (panel ? Bar_Panel : 0));
}

/* a bar's handle taken to where the pointer is */
internal void editor_bar_to(View *v, u32 bar, f32 x, f32 y) {
    EditorText *tx = bar & Bar_Panel ? &v->editor.panel.text : &v->editor.text;
    if (bar & Bar_Foot) {
        f32 way = tx->bar_w - tx->thumb_w, over = (f32)text_widest(tx) - editor_cols(v, tx);
        if (way > 0 && over > 0)
            editor_go_across(v, tx, Clamp(0.0f, (x - v->editor.bar_grab - tx->bar_left) / way, 1.0f) * over);
        return;
    }
    u32 rows = editor_rows(v, tx), all = text_rows(tx);
    f32 way = tx->bar_h - tx->thumb_h;
    if (all > rows && way > 0)
        tx->scroll = Clamp(0.0f, (y - v->editor.bar_grab - tx->bar_top) / way, 1.0f) * (f32)(all - rows);
}

/* a press on a bar: its handle is taken, or, beside it, the text goes on by what is in sight */
internal void editor_bar_press(View *v, u32 bar, f32 x, f32 y) {
    EditorText *tx = bar & Bar_Panel ? &v->editor.panel.text : &v->editor.text;
    b32 foot = (bar & Bar_Foot) != 0;
    f32 seen = foot ? editor_cols(v, tx) : (f32)editor_rows(v, tx);
    f32 over = (foot ? (f32)text_widest(tx) : (f32)text_rows(tx)) - seen;
    if (over <= 0)
        return;
    f32 at = foot ? tx->bar_left + (tx->bar_w - tx->thumb_w) * tx->shown_across / over
                  : tx->bar_top + (tx->bar_h - tx->thumb_h) * tx->scroll / over;
    f32 pointer = foot ? x : y, thumb = foot ? tx->thumb_w : tx->thumb_h;
    if (pointer >= at && pointer < at + thumb) {
        v->down = b_true;
        v->editor.barring = 1 + bar;
        v->editor.bar_grab = pointer - at;
        return;
    }
    f32 by = Max(1.0f, seen - 1);
    if (pointer < at)
        by = -by;
    if (foot)
        editor_go_across(v, tx, tx->shown_across + by);
    else
        tx->scroll = Clamp(0.0f, tx->scroll + by, over);
}

/* a line that goes on past an edge says so there, in the margin, so wide */
internal void draw_goes_on(View *v, LineDraw const *d, f32 x, f32 wide, b32 right) {
    Gfx *g = v->g;
    f32 y0 = floorf(d->base - d->fs), y1 = ceilf(d->base + d->fs * 0.35f); /* over all of a ground that is there */
    g->rect(g->ctx, x, y0, wide, y1 - y0, v->pal.panel);
    g->text(g->ctx, Font_Bold, d->fs, x + U(v, 1), d->base, right ? Str8Lit("\xe2\x80\xba") : Str8Lit("\xe2\x80\xb9"),
            v->pal.in, 0);
}

#define CELL_GAP 4 /* letters between two cells of a row that still belong to one of them: a row of bytes */

/* On the blank between two cells that stand close: the nearer, as a click
 * there takes it. So the light doesn't go out from byte to byte. NONE where
 * the cells are further apart (a table's columns), or there is none on a side */
internal u32 cell_over_gap(Page const *page, PagePos at) {
    if (at.line < 1 || at.line > page->lines)
        return NONE;
    u32 left = 0, right = 0; /* the columns where the one before ends and the one after begins; 0: none */
    for (u32 c = page->cells_from[at.line]; c < page->cells_from[at.line + 1]; c++) {
        PageCell const *k = &page->cells[c];
        if (k->col + k->len <= at.col)
            left = Max(left, k->col + k->len);
        else if (k->col > at.col && (!right || k->col < right))
            right = k->col;
    }
    return left && right && right - left <= CELL_GAP ? Page_CellNear(page, at.line, at.col) : NONE;
}

/* the cell under a point of the window; NONE if there is none. By where the text was drawn last */
internal u32 editor_cell_under(EditorText *tx, f32 x, f32 y) {
    if (!tx->shown || tx->advance <= 0 || y < tx->top)
        return NONE;
    PagePos at = editor_hit(tx, x, y);
    u32 cell = Page_CellAt(&tx->page, at);
    if (cell == NONE)
        cell = cell_over_gap(&tx->page, at);
    if (cell == NONE)
        return NONE;
    /* (right of a line's end it would be its last letter) */
    PageRow row = text_row(tx, text_row_of(tx, at));
    u32 begins = Page_PlaceAt(&tx->page, (PagePos){ row.line, row.from + 1 });
    u32 ends = Page_PlaceAt(&tx->page, (PagePos){ row.line, row.to + 1 });
    f32 place = (x - tx->left) / tx->advance - (f32)row.indent;
    return place >= 0 && place < (f32)(ends - begins) ? cell : NONE;
}

/* the row at that height, from 0; NONE where there is none, or the heading that stays */
internal u32 editor_row_under(EditorText *tx, f32 y) {
    i64 r = (i64)tx->first_row + (i64)floorf((y - tx->top) / Max(tx->line_h, 1.0f));
    b32 none = y < tx->top || r >= (i64)text_rows(tx) || (tx->head_line && r == (i64)tx->first_row);
    return none ? NONE : (u32)r;
}

/* which KEYs light, as they stand in the texts */
internal void editor_find_lit(View *v) {
    Editor *e = &v->editor;
    EditorText *keys = editor_keys_text(v);
    u32 on = keys->shown ? editor_cur_cell(keys) : NONE;
    e->lit_cursor = on != NONE && e->focused ? keys->page.cells[on].key : Str8(0, 0);
    if (e->focused && keys == &e->panel.text)
        e->lit_cursor = panel_key_meant(&e->panel);
    e->lit_pointer = Str8(0, 0);
    if (v->down || v->menu_open || v->help)
        return;
    b32 on_panel, on_page = editor_over(v, v->mx, v->my, &on_panel);
    EditorText *tx = on_panel ? &e->panel.text : on_page ? &e->text : 0;
    u32 under = tx ? editor_cell_under(tx, v->mx, v->my) : NONE;
    if (under != NONE)
        e->lit_pointer = tx->page.cells[under].key;
    else if (tx && tx->shown && editor_row_under(tx, v->my) != NONE) /* beside its cells: the row, if it is one thing */
        e->lit_pointer = row_key(tx, text_row(tx, editor_row_under(tx, v->my)).line);
}

/* which KEYs light in this frame, on the page and in the panel */
internal void editor_light(View *v) {
    editor_find_lit(v);
    String8 *lit[] = { &v->editor.lit_cursor, &v->editor.lit_pointer };
    for (u32 n = 0; n < ArrayCount(lit); n++) {
        u8 *own = v->editor.lit_text[n];
        usize size = lit[n]->size <= sizeof(v->editor.lit_text[n]) ? lit[n]->size : 0;
        if (size)
            MemCopy(own, lit[n]->str, size);
        *lit[n] = Str8(own, size);
    }
}

/* the text's rows, from the first scrolled to, as many as fit between top and bottom */
internal void draw_editor_lines(View *v, EditorText *tx, f32 x, f32 w, f32 top, f32 room_bottom) {
    Gfx *g = v->g;
    Page *page = &tx->page;
    f32 cs = U(v, EDITOR_CODE);
    f32 lh = editor_line_h(v);
    f32 adv = g->mono_advance(g->ctx) * cs;
    u32 rows = editor_rows(v, tx);
    u32 all = text_rows(tx);
    f32 most = all > rows ? (f32)(all - rows) : 0;
    tx->scroll = Clamp(0, tx->scroll, most);
    f32 cols = editor_cols(
        v, tx); /* what fits across; the rest by the cursor, the bar at the foot, or sideways with the wheel */
    f32 widest = (f32)text_widest(tx);
    tx->shown_across = Clamp(0, tx->across, Max(0.0f, widest - cols));
    u32 first = (u32)tx->scroll;
    f32 left = x + U(v, 14) - (f32)(u32)tx->shown_across * adv;
    tx->left = left;
    tx->top = top;
    tx->line_h = lh;
    tx->advance = adv;
    tx->first_row = first;
    tx->head_line = rows > 2 ? text_head(v, tx, first) : 0;

    LineDraw d = { .x = left, .fs = cs, .adv = adv };
    u32 cell = editor_cur_cell(tx);
    if (cell != NONE)
        d.key = page->cells[cell].key;
    if (tx->sel.line) {
        d.sel_from = tx->sel;
        d.sel_to = tx->cur;
        Page_Order(&d.sel_from, &d.sel_to);
    }
    b32 typing = v->editor.cell.typing && v->editor.cell.in_panel == (tx == &v->editor.panel.text);
    u32 typed = typing ? editor_cell_of(tx, Str8(v->editor.cell.id, v->editor.cell.id_len)) : NONE;
    f32 field_x = 0, field_base = 0, field_w = 0; /* where its cell stands; w 0: not in sight */
    ArenaTemp t = ScratchGet(0, 0);
    u32 paint_at = 0;
    String8 line = { 0 };
    u32 li = 0;
    for (u32 r = first; r < all && r < first + rows; r++) { /* no half row at the foot */
        d.base = top + (r - first + 1) * lh - lh * 0.25f;
        /* the heading of what is in sight stands where its first row would */
        b32 head = tx->head_line && r == first;
        PageRow row = head ? head_row(tx) : text_row(tx, r);
        if (r == first + 1 && tx->head_line)
            paint_at = 0; /* (it was further up) */
        if (row.line != li) {
            li = row.line;
            line = Page_Line(page, li);
            d.place = Page_Places(t.arena, line);
            d.size = (u32)line.size;
        }
        d.from = row.from;
        d.to = row.to;
        d.x = left + ((f32)row.indent - (f32)d.place[row.from]) * adv;
        if (typed != NONE && page->cells[typed].line == li && page->cells[typed].col - 1 >= row.from &&
            page->cells[typed].col - 1 < Max(row.to, row.from + 1)) {
            u32 from = page->cells[typed].col - 1;
            field_x = line_x(&d, from);
            field_base = d.base;
            field_w = line_x(&d, Min(from + page->cells[typed].len, Max(row.to, from + 1))) - field_x;
        }
        draw_table_row(v, tx, li, r, x, w, d.base - lh * 0.75f, lh);
        u32 above = r > first && !(tx->head_line && r == first + 1) ? text_row(tx, r - 1).line : 0;
        u32 below = r + 1 < all && r + 1 < first + rows ? text_row(tx, r + 1).line : 0;
        if (!head)
            draw_lit_row(v, tx, d.key, li, above, below, b_false, x, w, d.base - lh * 0.75f, lh);
        if (page->begins[li] && !head && r > first) /* its title is beside it: a thin line says where it begins */
            g->rect(g->ctx, x + U(v, 14), floorf(d.base - lh * 0.75f), widest * adv, 1, v->pal.panel_line);
        editor_line_marks(v, tx, &d, line, li);
        if (!head)
            draw_lit_row(v, tx, d.key, li, above, below, b_true, x, w, d.base - lh * 0.75f, lh);
        editor_line_text(v, tx, &d, line, li, &paint_at, t.arena);
        editor_line_links(v, tx, &d, line, li);
        editor_line_hidden(v, tx, &d, line, li);
        draw_fold(v, tx, &d, line, li, row.from);
        f32 ends = (f32)row.indent + (f32)d.place[row.to] - (f32)d.place[row.from];
        if (ends > (f32)(u32)tx->shown_across + cols + 0.5f)
            draw_goes_on(v, &d, x + w - U(v, EDITOR_PAD - 14), U(v, EDITOR_PAD - 14), b_true);
        if ((u32)tx->shown_across && row.to > row.from)
            draw_goes_on(v, &d, x, U(v, 14), b_false);
        if (head)
            g->rect(g->ctx, x + U(v, 14), d.base + lh * 0.25f, w - U(v, EDITOR_PAD), 1, v->pal.panel_line);
    }
    if (field_w > 0) {
        PageCell *k = &page->cells[typed];
        draw_value_field(v, Str8Substr(Page_Line(page, k->line), k->col - 1, k->col - 1 + k->len), field_x, field_base,
                         field_w, adv, x + U(v, 9), x + w - U(v, EDITOR_PAD - 14));
    }
    /* the bars go by the room there is, and not by the last whole row: what is left of one stands between */
    f32 bottom = room_bottom - (editor_bar_foot(v, tx) ? U(v, EDITOR_BAR) : 0);
    draw_text_bar(v, tx, x + w, top, bottom, rows);
    draw_foot_bar(v, tx, x, w, bottom);
    ScratchRelease(t);
}
