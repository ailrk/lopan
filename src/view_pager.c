/*
 * The pager: a node with more than its box shows (an attribute `pages`,
 * docs/remote.md) is read page by page in a window over the map, at screen
 * size whatever the zoom, that the reader drags by its title. Its pages are
 * asked of the source one at a time (VCmd_Page), and only the one shown is
 * kept.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

#define PAGER_W    640
#define PAGER_H    460
#define PAGER_HEAD 32
#define PAGER_CODE 12.5f /* the page's text, in UI units */

/* as wide as the page's longest line (and no less than PAGER_W), as tall as PAGER_H, inside the window */
internal void pager_size(View *v, f32 *w, f32 *h) {
    f32 adv = v->g->mono_advance(v->g->ctx) * U(v, PAGER_CODE);
    *w = Min(Max(U(v, PAGER_W), v->pager.widest * adv + U(v, 30)), v->W - U(v, 24));
    *h = Min(U(v, PAGER_H), v->H - U(v, 24));
}

/* how many pages a node has beyond what its text shows; 0: none */
internal u32 node_pages(View *v, u32 i) {
    if (!v->ix || i == NONE)
        return 0;
    return (u32)Str8ToU64(Idx_Attr(v->ix, i, Str8Lit("pages")), 10);
}

internal String8 pager_id(View *v) {
    return Str8(v->pager.id, v->pager.id_len);
}

/* page k asked for (the answer comes to View_SetPage); the one shown until then stays */
internal void pager_go(View *v, u32 k) {
    if (!v->pager.open || k < 1 || (v->pager.pages && k > v->pager.pages))
        return;
    v->pager.page = k;
    v->pager.waiting = b_true;
    v->pager.scroll = v->pager.across = 0;
    command(v, VCmd_Page, pager_id(v), k, Str8(0, 0));
}

internal void pager_close(View *v) {
    v->pager.open = v->pager.waiting = v->pager.dragging = v->pager.focused = v->pager.selecting = v->pager.typing =
        b_false;
    v->pager.cells = 0;
    v->pager.cell_count = 0;
    if (v->pager.arena)
        ArenaRelease(v->pager.arena);
    v->pager.arena = 0;
    v->pager.text = Str8(0, 0);
    v->pager.paints = 0;
    v->pager.paint_count = v->pager.lines = 0;
    v->pager.links = 0;
    v->pager.link_count = 0;
}

/* The pager as a magnifier, pointed at another node, where it is: its
 * pages from the first, or, with none, its own text when that is here.
 * Neither: what it showed stays. */
internal void pager_aim(View *v, u32 at) {
    String8 id = N(v, at)->id;
    if (id.size > sizeof(v->pager.id))
        return;
    u32 pages = node_pages(v, at);
    FileText *ft = 0;
    if (!pages && v->file_of[at] == at)
        ft = file_text(v, at);
    if (!pages && !(ft && ft->text.size))
        return;
    MemCopy(v->pager.id, id.str, id.size);
    v->pager.id_len = (u32)id.size;
    v->pager.pages = pages;
    if (pages) {
        v->pager.page = 0;
        pager_go(v, 1);
        return;
    }
    /* its own text, as it is in its box: the one page there is */
    v->pager.page = 0;
    v->pager.scroll = v->pager.across = 0;
    v->pager.waiting = b_false;
    PageAnswer own = { .text = ft->text, .paints = ft->paints, .paint_count = ft->paint_count };
    View_SetPage(v, id, 0, &own);
}

/* a link on the page clicked: to the node it leads to, on the map, and the pager with it */
internal void pager_follow(View *v, u32 k) {
    if (k >= v->pager.link_count)
        return;
    u32 at = Idx_Find(v->ix, v->pager.links[k].dst);
    if (at == NONE) {
        View_Toast(v, TR("not on the map now"), v->now);
        return;
    }
    go_to(v, at, b_true);
    pager_aim(v, at);
}

internal void pager_open(View *v, u32 i) {
    u32 pages = node_pages(v, i);
    String8 id = N(v, i)->id;
    if (!pages || id.size > sizeof(v->pager.id))
        return;
    pager_close(v);
    v->pager.open = v->pager.focused = b_true; /* opened: it has the keys */
    MemCopy(v->pager.id, id.str, id.size);
    v->pager.id_len = (u32)id.size;
    v->pager.pages = pages;
    /* right of the middle, where the map's own panels are not */
    f32 w, h;
    pager_size(v, &w, &h);
    v->pager.x = Max(U(v, 12), v->W * 0.55f - w / 2);
    v->pager.y = Max(U(v, 12), (v->H - h) / 2);
    pager_go(v, 1);
}

/* the page's line k (from 1), without its end */
internal String8 pager_line_text(View *v, u32 k) {
    String8 rest = v->pager.text;
    for (u32 n = 1; n < k && rest.size; n++)
        Str8Eat(&rest, '\n');
    if (k < 1 || (!rest.size && k > 1))
        return Str8(0, 0);
    return Str8Eat(&rest, '\n');
}

/* cells by key; one key's in the order they came (Sort keeps it) */
internal int cmp_cell_key(void const *a, void const *b, void *ctx) {
    PageCell const *cells = ctx;
    return Str8Cmp(cells[*(u32 const *)a].key, cells[*(u32 const *)b].key);
}

/* a cell without a note says what the first of its key with one says: a
 * source sends a field's note once, not with each of its bytes */
internal void cells_share_notes(PageCell *cells, u32 count) {
    ArenaTemp t = ScratchGet(0, 0);
    u32 *order = PushArrayNoZero(t.arena, u32, count + 1);
    for (u32 n = 0; n < count; n++)
        order[n] = n;
    Sort(order, count, sizeof(u32), cmp_cell_key, cells);
    for (u32 a = 0; a < count;) {
        u32 b = a;
        String8 note = Str8(0, 0);
        while (b < count && Str8Match(cells[order[b]].key, cells[order[a]].key)) {
            if (!note.size)
                note = cells[order[b]].note;
            b++;
        }
        for (u32 n = a; n < b; n++)
            if (!cells[order[n]].note.size)
                cells[order[n]].note = note;
        a = b;
    }
    ScratchRelease(t);
}

internal int cmp_cell(void const *a, void const *b, void *ctx) {
    (void)ctx;
    PageCell const *x = a, *y = b;
    return x->line != y->line ? (x->line < y->line ? -1 : 1) : x->col < y->col ? -1 : x->col > y->col ? 1 : 0;
}

/* the cell at a line and column; NONE if none (cells are in line, column order) */
internal u32 pager_cell_at(View *v, u32 line, u32 col) {
    for (u32 c = 0; c < v->pager.cell_count; c++) {
        PageCell *k = &v->pager.cells[c];
        if (k->line == line && col >= k->col && col < k->col + k->len)
            return c;
        if (k->line > line)
            break;
    }
    return NONE;
}

/* the cell on `line` nearest to column `col`; NONE if the line has none */
internal u32 pager_cell_near(View *v, u32 line, u32 col) {
    u32 best = NONE, gap = ~0u;
    for (u32 c = 0; c < v->pager.cell_count; c++) {
        PageCell *k = &v->pager.cells[c];
        if (k->line != line)
            continue;
        u32 d = col < k->col ? k->col - col : col >= k->col + k->len ? col - (k->col + k->len - 1) : 0;
        if (d < gap) {
            gap = d;
            best = c;
        }
    }
    return best;
}

/* the cursor's cell; NONE if it is on none (a page without cells: a plain cursor) */
internal u32 pager_cur_cell(View *v) {
    return v->pager.cell_count ? pager_cell_at(v, v->pager.cur_line, v->pager.cur_col) : NONE;
}

/* the cursor kept in sight: the page scrolled to it */
internal void pager_show_cursor(View *v) {
    f32 w, h;
    pager_size(v, &w, &h);
    f32 lh = U(v, PAGER_CODE) * 1.35f;
    u32 fit = (u32)Max(1.0f, (h - U(v, PAGER_HEAD) - U(v, 16) - (v->pager.cell_count ? lh : 0)) / lh);
    f32 line = (f32)v->pager.cur_line - 1;
    if (line < v->pager.scroll)
        v->pager.scroll = line;
    if (line > v->pager.scroll + fit - 1)
        v->pager.scroll = line - (fit - 1);
}

/* the cursor at the first cell of the page, or its last (going up from the next) */
internal void pager_cursor_home(View *v, b32 end) {
    if (v->pager.cell_count) {
        PageCell *k = &v->pager.cells[end ? v->pager.cell_count - 1 : 0];
        v->pager.cur_line = k->line;
        v->pager.cur_col = k->col;
    } else {
        v->pager.cur_line = end ? v->pager.lines : 1;
        v->pager.cur_col = 1;
    }
    pager_show_cursor(v);
}

void View_SetPage(View *v, String8 id, u32 k, PageAnswer const *page) {
    if (!v->pager.open || k != v->pager.page || !Str8Match(id, pager_id(v)))
        return; /* closed, or another page asked for since */
    Arena *next = ArenaAlloc(GB(1));
    v->pager.text = Str8Copy(next, page->text);
    v->pager.paints = PushArray(next, Paint, page->paint_count + 1);
    if (page->paint_count)
        MemCopy(v->pager.paints, page->paints, sizeof(Paint) * page->paint_count);
    v->pager.paint_count = page->paint_count;
    v->pager.links = PushArray(next, PageLink, page->link_count + 1);
    for (u32 n = 0; n < page->link_count; n++) {
        v->pager.links[n] = page->links[n];
        v->pager.links[n].dst = Str8Copy(next, page->links[n].dst);
    }
    v->pager.link_count = page->link_count;
    v->pager.cells = PushArray(next, PageCell, page->cell_count + 1);
    for (u32 n = 0; n < page->cell_count; n++) {
        v->pager.cells[n] = page->cells[n];
        v->pager.cells[n].key = Str8Copy(next, page->cells[n].key);
        v->pager.cells[n].note = Str8Copy(next, page->cells[n].note);
    }
    v->pager.cell_count = page->cell_count;
    cells_share_notes(v->pager.cells, v->pager.cell_count);
    Sort(v->pager.cells, v->pager.cell_count, sizeof(PageCell), cmp_cell, 0);
    if (v->pager.arena)
        ArenaRelease(v->pager.arena);
    v->pager.arena = next;
    v->pager.lines = 1;
    v->pager.widest = 0;
    for (String8 rest = v->pager.text; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        v->pager.widest = Max(v->pager.widest, (u32)line.size);
        v->pager.lines += rest.size > 0;
    }
    v->pager.waiting = b_false;
    v->pager.sel_line = 0;
    pager_cursor_home(v, v->pager.cur_line == ~0u); /* ~0: it came up from the next page */
}

void View_Unfold(View *v) {
    if (v->sel != NONE)
        pager_open(v, v->sel);
}

void View_PageGo(View *v, String8 how) {
    if (Str8Match(how, Str8Lit("close")))
        pager_close(v);
    else if (Str8Match(how, Str8Lit("next")))
        pager_go(v, v->pager.page + 1);
    else if (Str8Match(how, Str8Lit("prev")))
        pager_go(v, v->pager.page - 1);
    else
        pager_go(v, (u32)Str8ToU64(how, 10));
}

/* the wheel over the pager reads down its page, or with Shift across it
 * (a line wider than the window); true if it was over it */
internal b32 pager_wheel(View *v, f32 x, f32 y, f32 dy, b32 across) {
    if (!v->pager.open)
        return b_false;
    f32 w, h;
    pager_size(v, &w, &h);
    if (x < v->pager.x || y < v->pager.y || x >= v->pager.x + w || y >= v->pager.y + h)
        return b_false;
    if (across)
        v->pager.across = Max(0.0f, v->pager.across - dy * 6); /* columns */
    else
        v->pager.scroll = Max(0.0f, v->pager.scroll - dy * 3); /* lines */
    return b_true;
}

/* ---- the cursor, moved by keys: cell to cell, or character to character ---- */

internal void pager_turn(View *v, i32 by, b32 to_end) {
    u32 k = v->pager.page + (u32)by;
    if (!v->pager.pages || k < 1 || k > v->pager.pages)
        return;
    pager_go(v, k);
    v->pager.cur_line = to_end ? ~0u : 0; /* where the cursor goes on it: its end, or its start */
}

/* across a line: the next or the one before; at its end, on to the next line with cells */
internal void pager_move_across(View *v, i32 by) {
    if (!v->pager.cell_count) {
        String8 line = pager_line_text(v, v->pager.cur_line);
        if (by < 0 && v->pager.cur_col > 1)
            v->pager.cur_col--;
        else if (by > 0 && v->pager.cur_col < Max(1u, (u32)line.size))
            v->pager.cur_col++;
        return;
    }
    u32 at = pager_cur_cell(v);
    if (at == NONE)
        at = pager_cell_near(v, v->pager.cur_line, v->pager.cur_col);
    if (at == NONE)
        return;
    i64 to = (i64)at + by;
    if (to < 0) {
        pager_turn(v, -1, b_true);
        return;
    }
    if (to >= v->pager.cell_count) {
        pager_turn(v, 1, b_false);
        return;
    }
    v->pager.cur_line = v->pager.cells[to].line;
    v->pager.cur_col = v->pager.cells[to].col;
}

/* down or up a line: the nearest cell there, lines without cells passed over (a fold, the header) */
internal void pager_move_down(View *v, i32 by) {
    if (!v->pager.cell_count) {
        i64 to = (i64)v->pager.cur_line + by;
        if (to < 1) {
            pager_turn(v, -1, b_true);
            return;
        }
        if (to > v->pager.lines) {
            pager_turn(v, 1, b_false);
            return;
        }
        v->pager.cur_line = (u32)to;
        return;
    }
    for (i64 line = (i64)v->pager.cur_line + by; line >= 1 && line <= v->pager.lines; line += by) {
        u32 c = pager_cell_near(v, (u32)line, v->pager.cur_col);
        if (c != NONE) {
            v->pager.cur_line = v->pager.cells[c].line;
            v->pager.cur_col = v->pager.cells[c].col;
            return;
        }
    }
    pager_turn(v, by, by < 0);
}

/* what is selected, as text: from where it started to the cursor, both ends in it */
internal String8 pager_selected(View *v, Arena *arena) {
    if (!v->pager.sel_line)
        return Str8(0, 0);
    u32 l0 = v->pager.sel_line, c0 = v->pager.sel_col, l1 = v->pager.cur_line, c1 = v->pager.cur_col;
    if (l1 < l0 || (l1 == l0 && c1 < c0)) {
        u32 t = l0;
        l0 = l1;
        l1 = t;
        t = c0;
        c0 = c1;
        c1 = t;
    }
    u32 at = pager_cur_cell(v);
    if (at != NONE && v->pager.cells[at].line == l1 && v->pager.cells[at].col == c1)
        c1 += v->pager.cells[at].len - 1; /* a cell at the end: the whole of it */
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    for (u32 l = l0; l <= l1; l++) {
        String8 line = pager_line_text(v, l);
        usize a = l == l0 ? Min((usize)c0 - 1, line.size) : 0, b = l == l1 ? Min((usize)c1, line.size) : line.size;
        if (b > a)
            OutStr(&o, Str8Substr(line, a, b));
        if (l < l1)
            OutStr(&o, Str8Lit("\n"));
    }
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* a key while the pager has focus; false if it is not the pager's (the map takes it) */
internal b32 pager_key(View *v, u32 key, u32 mods) {
    if (v->pager.typing) {
        if (key == VKey_Enter) {
            u32 k = (u32)Str8ToU64(Str8(v->pager.typed, v->pager.typed_len), 10);
            v->pager.typing = b_false;
            if (k >= 1 && k <= v->pager.pages)
                pager_go(v, k);
            return b_true;
        }
        if (key == VKey_Backspace) {
            if (v->pager.typed_len)
                v->pager.typed_len--;
            return b_true;
        }
        if (key == VKey_Escape) {
            v->pager.typing = b_false;
            return b_true;
        }
    }
    b32 shift = (mods & VMod_Shift) != 0;
    u32 was_line = v->pager.cur_line, was_col = v->pager.cur_col;
    switch (key) {
    case VKey_Escape:
        if (v->pager.sel_line)
            v->pager.sel_line = 0;
        else
            v->pager.focused = b_false; /* the keys back to the map */
        return b_true;
    case VKey_Left:
        pager_move_across(v, -1);
        break;
    case VKey_Right:
        pager_move_across(v, 1);
        break;
    case VKey_Up:
        pager_move_down(v, -1);
        break;
    case VKey_Down:
        pager_move_down(v, 1);
        break;
    case VKey_PageUp:
        pager_turn(v, -1, b_false);
        return b_true;
    case VKey_PageDown:
        pager_turn(v, 1, b_false);
        return b_true;
    case VKey_Home:
        pager_cursor_home(v, b_false);
        return b_true;
    case VKey_End:
        pager_cursor_home(v, b_true);
        return b_true;
    case 'p':
    case 'n':
        /* Ctrl+P and Ctrl+N turn the page, as Page Up and Page Down do */
        if (!(mods & VMod_Ctrl))
            return b_false;
        pager_turn(v, key == 'p' ? -1 : 1, b_false);
        return b_true;
    case 'c':
        if (mods & VMod_Ctrl) {
            ArenaTemp t = ScratchGet(0, 0);
            String8 text = pager_selected(v, t.arena);
            u32 cell = pager_cur_cell(v);
            if (!text.size && cell != NONE) { /* nothing selected: the cell the cursor is on */
                PageCell *k = &v->pager.cells[cell];
                String8 line = pager_line_text(v, k->line);
                text = Str8Substr(line, Min((usize)k->col - 1, line.size), Min((usize)k->col - 1 + k->len, line.size));
            }
            if (text.size)
                command(v, VCmd_Copy, Str8(0, 0), 0, text);
            ScratchRelease(t);
            return b_true;
        }
        return b_false;
    default:
        return b_false;
    }
    /* Shift and a move: the selection grows from where the cursor was */
    if (shift && !v->pager.sel_line) {
        v->pager.sel_line = was_line;
        v->pager.sel_col = was_col;
    } else if (!shift)
        v->pager.sel_line = 0;
    pager_show_cursor(v);
    return b_true;
}

/* a character while the pager has focus: h j k l move, digits a page number. [ and ] are
 * the map's still: back and forward through what was looked at, and the pager follows */
internal b32 pager_char(View *v, u8 c) {
    if (c >= '0' && c <= '9') {
        if (!v->pager.typing) {
            v->pager.typing = b_true;
            v->pager.typed_len = 0;
        }
        if (v->pager.typed_len < sizeof(v->pager.typed))
            v->pager.typed[v->pager.typed_len++] = c;
        return b_true;
    }
    u32 keys[4] = { VKey_Left, VKey_Down, VKey_Up, VKey_Right };
    char const *hjkl = "hjkl";
    for (u32 n = 0; n < 4; n++)
        if (c == (u8)hjkl[n])
            return pager_key(v, keys[n], 0);
    return b_false;
}

/* ---- the mouse on the page: the cursor, a selection, a word ---- */

/* the line and column under a point of the page */
internal void pager_hit(View *v, f32 x, f32 y, u32 *line, u32 *col) {
    f32 adv = v->pager.g_adv > 0 ? v->pager.g_adv : 1, lh = v->pager.g_lh > 0 ? v->pager.g_lh : 1;
    i64 l = (i64)v->pager.g_first + (i64)floorf((y - v->pager.g_top) / lh) + 1;
    i64 c = (i64)floorf((x - v->pager.g_left) / adv) + 1;
    *line = (u32)Clamp(1, l, (i64)v->pager.lines);
    *col = (u32)Max(1, c);
}

/* the cursor to a point: on the cell there, or the nearest one on its line */
internal void pager_point(View *v, f32 x, f32 y) {
    u32 line, col;
    pager_hit(v, x, y, &line, &col);
    if (v->pager.cell_count) {
        u32 c = pager_cell_at(v, line, col);
        if (c == NONE)
            c = pager_cell_near(v, line, col);
        if (c != NONE) {
            v->pager.cur_line = v->pager.cells[c].line;
            v->pager.cur_col = v->pager.cells[c].col;
            return;
        }
    }
    String8 text = pager_line_text(v, line);
    v->pager.cur_line = line;
    v->pager.cur_col = Clamp(1u, col, Max(1u, (u32)text.size));
}

internal void pager_press(View *v, f32 x, f32 y, u32 clicks) {
    v->pager.focused = b_true;
    v->pager.typing = b_false;
    if (v->pager.waiting && !v->pager.text.size)
        return;
    u32 line, col;
    pager_hit(v, x, y, &line, &col);
    if (clicks >= 2) {
        /* a word: what is not a space either side of the point */
        String8 text = pager_line_text(v, line);
        if (col > text.size || text.str[col - 1] == ' ')
            return;
        u32 a = col, b = col;
        while (a > 1 && text.str[a - 2] != ' ')
            a--;
        while (b < text.size && text.str[b] != ' ')
            b++;
        v->pager.sel_line = line;
        v->pager.sel_col = a;
        v->pager.cur_line = line;
        v->pager.cur_col = b;
        return;
    }
    pager_point(v, x, y);
    v->pager.press_line = line;
    v->pager.press_col = Clamp(1u, col, Max(1u, (u32)pager_line_text(v, line).size));
    v->pager.sel_line = 0; /* a selection only once the mouse moves */
    v->pager.selecting = b_true;
    v->down = b_true;
}

internal void pager_drag(View *v, f32 x, f32 y) {
    u32 line, col;
    pager_hit(v, x, y, &line, &col);
    if (!v->pager.sel_line && line == v->pager.press_line && col == v->pager.press_col)
        return; /* not off the letter pressed yet */
    if (!v->pager.sel_line) {
        v->pager.sel_line = v->pager.press_line;
        v->pager.sel_col = v->pager.press_col;
    }
    String8 text = pager_line_text(v, line);
    v->pager.cur_line = line;
    v->pager.cur_col = Clamp(1u, col, Max(1u, (u32)text.size)); /* by characters: what is picked out is text */
}

/* ---- drawing ---- */

/* on the map, by the selected box: the way into its pages, as the arrows to a column's top are */
internal void draw_box_unfold(View *v) {
    if (v->sel == NONE || v->pager.open)
        return; /* open, it follows the selection anyway */
    u32 pages = node_pages(v, v->sel);
    if (!pages)
        return;
    Gfx *g = v->g;
    Box64 b = cur_box(v, v->sel);
    f32 bx = (f32)(b.x * v->s + v->ox), by = (f32)(b.y * v->s + v->oy), bw = (f32)(b.w * v->s);
    if (bx + bw < 0 || bx > v->W || by > v->H || by + (f32)(b.h * v->s) < 0)
        return; /* its box is out of the window */
    char buf[48];
    int n = snprintf(buf, sizeof(buf), pages == 1 ? TRF("Unfold %u page") : TRF("Unfold %u pages"), pages);
    f32 fs = U(v, 12), tw = g->text_width(g->ctx, Font_Bold, fs, Str8(buf, n)), pad = U(v, 9), h = U(v, 22);
    f32 w = tw + pad * 2, x = bx + bw - w, y = by - h - U(v, 5);
    x = floorf(Clamp(U(v, 8), x, v->W - w - U(v, 8)));
    y = floorf(Clamp(U(v, 8), y, v->H - h - U(v, 8)));
    w = ceilf(w + U(v, 4)); /* whole pixels: no seam where the ends meet the middle */
    b32 over = mouse_in(v, x, y, w, h);
    Gfx_Round(g, x, y, w, h, U(v, 7), over ? Fade(v->pal.turn, 0.85f) : v->pal.turn);
    g->text(g->ctx, Font_Bold, fs, x + pad, y + h * 0.69f, Str8(buf, n), v->pal.panel, 0);
    hot_add(v, x, y, w, h, Hot_Unfold, v->sel);
}

/* one line of the page: under it, what is selected and the cells the cursor lights; then the
 * text, run by run in its colours; then its links (paints, links and cells are by line and column, from 1) */
internal void pager_line(View *v, String8 line, u32 li, f32 x, f32 base, f32 fs, f32 adv, u32 *at, String8 key) {
    Gfx *g = v->g;
    f32 top = base - fs, tall = fs * 1.35f;
    /* selected */
    if (v->pager.sel_line) {
        u32 l0 = v->pager.sel_line, c0 = v->pager.sel_col, l1 = v->pager.cur_line, c1 = v->pager.cur_col;
        if (l1 < l0 || (l1 == l0 && c1 < c0)) {
            u32 t = l0;
            l0 = l1;
            l1 = t;
            t = c0;
            c0 = c1;
            c1 = t;
        }
        if (li >= l0 && li <= l1) {
            u32 a = li == l0 ? c0 : 1, b = li == l1 ? c1 : (u32)line.size;
            if (b >= a)
                g->rect(g->ctx, x + (a - 1) * adv, top, (b - a + 1) * adv, tall, Fade(v->pal.in, 0.22f));
        }
    }
    /* the cells the cursor is on: it, and the others that are the same thing */
    if (v->pager.focused || key.size)
        for (u32 c = 0; c < v->pager.cell_count; c++) {
            PageCell *k = &v->pager.cells[c];
            if (k->line != li)
                continue;
            b32 cur = li == v->pager.cur_line && v->pager.cur_col >= k->col && v->pager.cur_col < k->col + k->len;
            if (cur || (key.size && Str8Match(k->key, key)))
                g->rect(g->ctx, x + (k->col - 1) * adv, top, k->len * adv, tall, Fade(v->pal.in, cur ? 0.40f : 0.20f));
        }
    if (v->pager.focused && !v->pager.cell_count && li == v->pager.cur_line)
        g->rect(g->ctx, x + (v->pager.cur_col - 1) * adv, top, adv, tall, Fade(v->pal.in, 0.40f)); /* a plain cursor */

    /* the text, in runs of one colour */
    u8 ink[1024];
    usize n = Min(line.size, sizeof(ink));
    MemSet(ink, 0xff, n);
    while (*at < v->pager.paint_count && v->pager.paints[*at].line < li)
        (*at)++;
    for (u32 q = *at; q < v->pager.paint_count && v->pager.paints[q].line == li; q++) {
        Paint *p = &v->pager.paints[q];
        for (usize b = p->col ? p->col - 1 : 0; b < n && b < (usize)(p->col ? p->col - 1 : 0) + p->len; b++)
            ink[b] = p->cls < ArrayCount(v->pal.paint) ? p->cls : 0;
    }
    for (u32 k = 0; k < v->pager.link_count; k++) {
        PageLink *l = &v->pager.links[k];
        if (l->line == li && l->col)
            for (usize b = l->col - 1; b < n && b < l->col - 1 + l->len; b++)
                ink[b] = 0xfe;
    }
    for (usize a = 0; a < n;) {
        usize b = a;
        while (b < n && ink[b] == ink[a])
            b++;
        Color c = ink[a] == 0xff ? v->pal.code : ink[a] == 0xfe ? v->pal.link : v->pal.paint[ink[a]];
        g->text(g->ctx, Font_Mono, fs, x + a * adv, base, Str8Substr(line, a, b), c, adv);
        a = b;
    }
    /* its links: underlined, a click away */
    for (u32 k = 0; k < v->pager.link_count; k++) {
        PageLink *l = &v->pager.links[k];
        if (l->line != li || l->col == 0 || l->col - 1 >= line.size)
            continue;
        f32 px = x + (l->col - 1) * adv, pw = Min(l->len, (u32)line.size - (l->col - 1)) * adv;
        if (mouse_in(v, px, top, pw, tall))
            g->rect(g->ctx, px, top, pw, tall, v->pal.hover);
        g->rect(g->ctx, px, base + fs * 0.15f, pw, 1, v->pal.link);
        hot_add(v, px, top, pw, tall, Hot_PagerLink, k);
    }
}

internal void draw_pager(View *v) {
    if (!v->pager.open)
        return;
    Gfx *g = v->g;
    /* a magnifier: it shows what is selected, wherever that is */
    if (v->sel != NONE && !Str8Match(N(v, v->sel)->id, pager_id(v)))
        pager_aim(v, v->sel);
    /* the node it reads: its page count may have changed with the index */
    u32 at_node = Idx_Find(v->ix, pager_id(v));
    if (at_node != NONE && node_pages(v, at_node))
        v->pager.pages = node_pages(v, at_node);
    f32 w, h, head = U(v, PAGER_HEAD);
    pager_size(v, &w, &h);
    /* dragged anywhere, but its title stays in the window */
    v->pager.x = Clamp(U(v, 40) - w, v->pager.x, v->W - U(v, 40));
    v->pager.y = Clamp(0, v->pager.y, v->H - head);
    f32 x = v->pager.x, y = v->pager.y;
    Gfx_Round(g, x + 2, y + 4, w, h, U(v, 9), Rgba(0x000000, v->dark ? 0.35f : 0.14f));
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, 10), v->pager.focused ? v->pal.in : v->pal.panel_line);
    Gfx_Round(g, x, y, w, h, U(v, 9), v->pal.panel);
    hot_add(v, x, y, w, h, Hot_PagerBody, 0);

    /* the title: what it reads, which page, the way to the others */
    f32 fs = U(v, 13), bw = U(v, 26), right = x + w - U(v, 8);
    g->rect(g->ctx, x + U(v, 1), y + head, w - U(v, 2), 1, v->pal.panel_line);
    f32 cx = right - bw; /* close */
    if (mouse_in(v, cx, y + U(v, 3), bw, head - U(v, 6)))
        Gfx_Round(g, cx, y + U(v, 3), bw, head - U(v, 6), U(v, 6), v->pal.hover);
    g->text(g->ctx, Font_Sans, U(v, 15), cx + U(v, 8), y + head * 0.7f, Str8Lit("\xc3\x97"), v->pal.dim, 0);
    hot_add(v, cx, y, bw, head, Hot_PagerClose, 0);
    char pos[64];
    int pn;
    if (v->pager.typing)
        pn = snprintf(pos, sizeof(pos), TRF("page %.*s_ of %u"), (int)v->pager.typed_len, (char *)v->pager.typed,
                      v->pager.pages);
    else if (v->pager.pages)
        pn = snprintf(pos, sizeof(pos), TRF("page %u of %u"), v->pager.page, v->pager.pages);
    else
        pn = snprintf(pos, sizeof(pos), "%s", TRF("its text"));
    f32 pw = g->text_width(g->ctx, Font_Sans, U(v, 12), Str8(pos, pn));
    f32 nx = cx - U(v, 6) - bw, tx = nx - U(v, 6) - pw, px = tx - U(v, 6) - bw;
    b32 can_prev = v->pager.page > 1, can_next = v->pager.page < v->pager.pages;
    for (u32 k = 0; k < 2; k++) {
        f32 bx = k ? nx : px;
        b32 can = k ? can_next : can_prev;
        if (can && mouse_in(v, bx, y + U(v, 3), bw, head - U(v, 6)))
            Gfx_Round(g, bx, y + U(v, 3), bw, head - U(v, 6), U(v, 6), v->pal.hover);
        g->text(g->ctx, Font_Bold, U(v, 15), bx + U(v, 8), y + head * 0.7f,
                k ? Str8Lit("\xe2\x80\xba") : Str8Lit("\xe2\x80\xb9"), can ? v->pal.ink : v->pal.panel_line, 0);
        if (can)
            hot_add(v, bx, y, bw, head, k ? Hot_PagerNext : Hot_PagerPrev, 0);
    }
    /* the page number: clicked (or a digit typed), another is typed */
    if (v->pager.typing)
        Gfx_Round(g, tx - U(v, 4), y + U(v, 6), pw + U(v, 8), head - U(v, 12), U(v, 5), Fade(v->pal.in, 0.15f));
    g->text(g->ctx, Font_Sans, U(v, 12), tx, y + head * 0.66f, Str8(pos, pn), v->pager.typing ? v->pal.ink : v->pal.dim,
            0);
    if (v->pager.pages)
        hot_add(v, tx - U(v, 4), y, pw + U(v, 8), head, Hot_PagerPos, 0);
    u8 nb[300];
    String8 name;
    String8 full = at_node != NONE ? display_name(v, at_node) : pager_id(v);
    text_fit(v, Font_Bold, fs, full, px - x - U(v, 20), &name, nb, sizeof(nb));
    g->text(g->ctx, Font_Bold, fs, x + U(v, 12), y + head * 0.66f, name, v->pal.ink, 0);
    hot_add(v, x, y, px - x - U(v, 4), head, Hot_PagerTitle, 0); /* the title bar: held to drag */

    /* the page */
    f32 cs = U(v, PAGER_CODE), lh = cs * 1.35f, adv = g->mono_advance(g->ctx) * cs;
    u32 cell = pager_cur_cell(v);
    b32 foot = v->pager.cell_count > 0; /* a line at the foot: what the cursor is on */
    f32 top = y + head + U(v, 8), bottom = y + h - U(v, 8) - (foot ? lh + U(v, 8) : 0), left = x + U(v, 14);
    if (v->pager.waiting && !v->pager.text.size) {
        g->text(g->ctx, Font_Sans, fs, left, top + fs, TR("reading\xe2\x80\xa6"), v->pal.dim, 0);
        return;
    }
    u32 fit = (u32)Max(1.0f, (bottom - top) / lh);
    f32 most = v->pager.lines > fit ? (f32)(v->pager.lines - fit) : 0;
    v->pager.scroll = Clamp(0, v->pager.scroll, most);
    f32 cols = (w - U(v, 28)) / adv; /* what fits across; the rest by Shift and the wheel */
    v->pager.across = Clamp(0, v->pager.across, Max(0.0f, v->pager.widest - cols));
    left -= (f32)(u32)v->pager.across * adv;
    u32 first = (u32)v->pager.scroll;
    v->pager.g_left = left;
    v->pager.g_top = top;
    v->pager.g_lh = lh;
    v->pager.g_adv = adv;
    v->pager.g_first = first;
    String8 key = cell != NONE ? v->pager.cells[cell].key : Str8(0, 0);
    g->clip(g->ctx, x, top - U(v, 4), w, bottom - top + (foot ? U(v, 4) : U(v, 8)));
    String8 rest = v->pager.text;
    u32 li = 0, at = 0;
    while (rest.size || li == 0) {
        String8 line = Str8Eat(&rest, '\n');
        li++;
        if (li - 1 < first)
            continue;
        f32 base = top + (li - first) * lh - lh * 0.25f;
        if (base > bottom + lh)
            break;
        pager_line(v, line, li, left, base, cs, adv, &at, key);
        if (!rest.size)
            break;
    }
    g->unclip(g->ctx);
    if (foot) {
        /* what the cursor is on, as the source says it */
        g->rect(g->ctx, x + U(v, 1), bottom + U(v, 4), w - U(v, 2), 1, v->pal.panel_line);
        String8 note = cell != NONE ? v->pager.cells[cell].note : Str8(0, 0);
        u8 fb[512];
        String8 shown;
        text_fit(v, Font_Mono, U(v, 12), note, w - U(v, 120), &shown, fb, sizeof(fb));
        g->text(g->ctx, Font_Mono, U(v, 12), x + U(v, 14), bottom + U(v, 8) + lh * 0.8f, shown, v->pal.ink, 0);
    }
    if (v->pager.waiting) /* the next page is coming: the one shown stays meanwhile */
        g->text(g->ctx, Font_Sans, U(v, 11), x + w - U(v, 80), y + h - U(v, 10), TR("reading\xe2\x80\xa6"), v->pal.dim,
                0);
}
