/*
 * A page of a node, read in the pager (docs/remote.md, Pages): its lines,
 * its cells in order with an index by line, the cursor's steps, words and
 * selections. Nothing here draws or knows the window: the view keeps a
 * Page and asks it where things are.
 */
#include "lopan.h"
#include "base_sort.h"

#define NONE NODE_NONE /* no cell */

/* ---- making one ---- */

internal int cmp_cell_place(void const *a, void const *b, void *ctx) {
    (void)ctx;
    PageCell const *x = a;
    PageCell const *y = b;
    if (x->line != y->line)
        return x->line < y->line ? -1 : 1;
    if (x->col != y->col)
        return x->col < y->col ? -1 : 1;
    return 0;
}

internal int cmp_paint_place(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Paint const *x = a;
    Paint const *y = b;
    if (x->line != y->line)
        return x->line < y->line ? -1 : 1;
    if (x->col != y->col)
        return x->col < y->col ? -1 : 1;
    return 0;
}

internal int cmp_cell_key(void const *a, void const *b, void *ctx) {
    PageCell const *cells = ctx;
    return Str8Cmp(cells[*(u32 const *)a].key, cells[*(u32 const *)b].key);
}

/* a cell without a note says what the first of its key with one says (in
 * the order they came: Sort keeps it), so a field's note is sent once */
internal void share_notes(PageCell *cells, u32 count) {
    ArenaTemp t = ScratchGet(0, 0);
    u32 *order = PushArrayNoZero(t.arena, u32, count + 1);
    for (u32 n = 0; n < count; n++)
        order[n] = n;
    Sort(order, count, sizeof(u32), cmp_cell_key, cells);
    for (u32 a = 0; a < count;) {
        String8 key = cells[order[a]].key;
        String8 note = Str8(0, 0);
        u32 b = a;
        for (; b < count && Str8Match(cells[order[b]].key, key); b++)
            if (!note.size)
                note = cells[order[b]].note;
        for (u32 n = a; n < b; n++)
            if (!cells[order[n]].note.size)
                cells[order[n]].note = note;
        a = b;
    }
    ScratchRelease(t);
}

internal void find_lines(Page *page, Arena *arena) {
    String8 text = page->text;
    u32 count = 1;
    for (usize i = 0; i < text.size; i++)
        count += text.str[i] == '\n';
    /* a last newline ends the last line; it doesn't start another */
    if (text.size && text.str[text.size - 1] == '\n')
        count--;
    page->lines = count;
    page->line_at = PushArrayNoZero(arena, u32, count + 1);
    u32 l = 0;
    page->line_at[l++] = 0;
    for (usize i = 0; i < text.size && l < count; i++)
        if (text.str[i] == '\n')
            page->line_at[l++] = (u32)i + 1;
    /* past the last line's end, as if a newline followed it */
    b32 ends_in_newline = text.size && text.str[text.size - 1] == '\n';
    page->line_at[count] = (u32)text.size + (ends_in_newline ? 0 : 1);
    page->widest = 0;
    for (u32 k = 1; k <= count; k++)
        page->widest = Max(page->widest, (u32)Page_Line(page, k).size);
}

/* where each line's cells start: cells_from[l] is the first cell on line l or after it */
internal void index_cells(Page *page, Arena *arena) {
    page->cells_from = PushArrayNoZero(arena, u32, page->lines + 2);
    u32 c = 0;
    for (u32 l = 0; l <= page->lines + 1; l++) {
        while (c < page->cell_count && page->cells[c].line < l)
            c++;
        page->cells_from[l] = c;
    }
}

void Page_Make(Page *page, Arena *arena, PageAnswer const *answer) {
    MemZero(page, sizeof(*page));
    page->text = Str8Copy(arena, answer->text);
    find_lines(page, arena);

    page->paint_count = answer->paint_count;
    page->paints = PushArray(arena, Paint, answer->paint_count + 1);
    if (answer->paint_count)
        MemCopy(page->paints, answer->paints, sizeof(Paint) * answer->paint_count);
    Sort(page->paints, page->paint_count, sizeof(Paint), cmp_paint_place, 0); /* drawn line by line */

    page->link_count = answer->link_count;
    page->links = PushArray(arena, PageLink, answer->link_count + 1);
    for (u32 n = 0; n < answer->link_count; n++) {
        page->links[n] = answer->links[n];
        page->links[n].dst = Str8Copy(arena, answer->links[n].dst);
    }

    /* cells past the page's lines, or empty, are left out */
    page->cells = PushArray(arena, PageCell, answer->cell_count + 1);
    for (u32 n = 0; n < answer->cell_count; n++) {
        PageCell const *in = &answer->cells[n];
        if (in->line < 1 || in->line > page->lines || in->col < 1 || in->len < 1)
            continue;
        PageCell *c = &page->cells[page->cell_count++];
        *c = *in;
        c->key = Str8Copy(arena, in->key);
        c->note = Str8Copy(arena, in->note);
    }
    share_notes(page->cells, page->cell_count);
    Sort(page->cells, page->cell_count, sizeof(PageCell), cmp_cell_place, 0);
    index_cells(page, arena);
}

String8 Page_Line(Page const *page, u32 line) {
    if (line < 1 || line > page->lines)
        return Str8(0, 0);
    u32 from = page->line_at[line - 1];
    u32 to = page->line_at[line] - 1; /* before its newline */
    return Str8Substr(page->text, from, Max(from, to));
}

/* ---- cells ---- */

u32 Page_CellAt(Page const *page, PagePos at) {
    if (at.line < 1 || at.line > page->lines)
        return NONE;
    for (u32 c = page->cells_from[at.line]; c < page->cells_from[at.line + 1]; c++) {
        PageCell const *k = &page->cells[c];
        if (at.col >= k->col && at.col < k->col + k->len)
            return c;
    }
    return NONE;
}

u32 Page_CellNear(Page const *page, u32 line, u32 col) {
    if (line < 1 || line > page->lines)
        return NONE;
    u32 best = NONE;
    u32 gap = ~0u;
    for (u32 c = page->cells_from[line]; c < page->cells_from[line + 1]; c++) {
        PageCell const *k = &page->cells[c];
        u32 last = k->col + k->len - 1;
        u32 d = 0;
        if (col < k->col)
            d = k->col - col;
        else if (col > last)
            d = col - last;
        if (d < gap) {
            gap = d;
            best = c;
        }
    }
    return best;
}

internal PagePos cell_pos(Page const *page, u32 c) {
    PagePos p = { page->cells[c].line, page->cells[c].col };
    return p;
}

/* ---- the cursor ---- */

PagePos Page_Clamp(Page const *page, PagePos at) {
    at.line = Clamp(1u, at.line, Max(1u, page->lines));
    u32 size = (u32)Page_Line(page, at.line).size;
    at.col = Clamp(1u, at.col, Max(1u, size));
    return at;
}

PagePos Page_Home(Page const *page, b32 end) {
    if (page->cell_count)
        return cell_pos(page, end ? page->cell_count - 1 : 0);
    PagePos p = { end ? Max(1u, page->lines) : 1, 1 };
    return p;
}

/* without cells: a letter across, a line down */
internal i32 step_letters(Page const *page, PagePos *cur, i32 across, i32 down) {
    if (across) {
        u32 size = Max(1u, (u32)Page_Line(page, cur->line).size);
        if (across < 0 && cur->col > 1)
            cur->col--;
        else if (across > 0 && cur->col < size)
            cur->col++;
        return 0;
    }
    i64 to = (i64)cur->line + down;
    if (to < 1)
        return -1;
    if (to > page->lines)
        return 1;
    cur->line = (u32)to;
    *cur = Page_Clamp(page, *cur);
    return 0;
}

i32 Page_Step(Page const *page, PagePos *cur, i32 across, i32 down) {
    if (!page->cell_count)
        return step_letters(page, cur, across, down);
    if (across) {
        u32 at = Page_CellAt(page, *cur);
        if (at == NONE)
            at = Page_CellNear(page, cur->line, cur->col);
        if (at == NONE)
            return 0; /* a line without cells: nowhere across */
        i64 to = (i64)at + across;
        if (to < 0)
            return -1;
        if (to >= page->cell_count)
            return 1;
        *cur = cell_pos(page, (u32)to);
        return 0;
    }
    /* down or up: lines without cells (a fold, the header) are passed over */
    for (i64 line = (i64)cur->line + down; line >= 1 && line <= page->lines; line += down) {
        u32 c = Page_CellNear(page, (u32)line, cur->col);
        if (c != NONE) {
            *cur = cell_pos(page, c);
            return 0;
        }
    }
    return down < 0 ? -1 : 1;
}

/* ---- selections ---- */

void Page_Order(PagePos *a, PagePos *b) {
    b32 after = a->line > b->line || (a->line == b->line && a->col > b->col);
    if (!after)
        return;
    PagePos t = *a;
    *a = *b;
    *b = t;
}

String8 Page_Slice(Page const *page, Arena *arena, PagePos a, PagePos b) {
    Page_Order(&a, &b);
    u32 end_cell = Page_CellAt(page, b);
    if (end_cell != NONE) {
        PageCell const *k = &page->cells[end_cell];
        b.col = k->col + k->len - 1; /* a cell at the end: the whole of it */
    }
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    for (u32 l = a.line; l <= b.line && l <= page->lines; l++) {
        String8 line = Page_Line(page, l);
        usize from = l == a.line ? Min((usize)a.col - 1, line.size) : 0;
        usize to = l == b.line ? Min((usize)b.col, line.size) : line.size;
        if (to > from)
            OutStr(&o, Str8Substr(line, from, to));
        if (l < b.line)
            OutStr(&o, Str8Lit("\n"));
    }
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

b32 Page_Word(Page const *page, PagePos at, PagePos *from, PagePos *to) {
    String8 line = Page_Line(page, at.line);
    if (at.col < 1 || at.col > line.size || line.str[at.col - 1] == ' ')
        return b_false;
    u32 a = at.col;
    u32 b = at.col;
    while (a > 1 && line.str[a - 2] != ' ')
        a--;
    while (b < line.size && line.str[b] != ' ')
        b++;
    from->line = to->line = at.line;
    from->col = a;
    to->col = b;
    return b_true;
}
