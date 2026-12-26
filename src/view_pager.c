/*
 * The pager: a node with more than its box shows (an attribute `pages`,
 * docs/remote.md) is read page by page in a window over the map, at screen
 * size whatever the zoom, dragged by its title. While open it follows the
 * selection, as a magnifier would.
 *
 * The page itself, its lines and cells, the cursor's steps and the text
 * of a selection are lopan_page.c's (a Page); this file asks for pages,
 * takes the reader's keys and mouse, and draws. The rest of the view
 * reaches it only through the functions declared for it in view.c.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

#define PAGER_W    640
#define PAGER_H    460
#define PAGER_HEAD 32
#define PAGER_CODE 12.5f /* the page's text, in UI units */

/* ---- size ---- */

internal f32 pager_line_h(View *v) {
    return U(v, PAGER_CODE) * 1.35f;
}

/* as wide as the page's longest line (and no less than PAGER_W), as tall as PAGER_H, inside the window */
internal void pager_size(View *v, f32 *w, f32 *h) {
    f32 adv = v->g->mono_advance(v->g->ctx) * U(v, PAGER_CODE);
    f32 widest = v->pager.shown ? (f32)v->pager.page.widest : 0;
    *w = Min(Max(U(v, PAGER_W), widest * adv + U(v, 30)), v->W - U(v, 24));
    *h = Min(U(v, PAGER_H), v->H - U(v, 24));
}

internal b32 pager_has_foot(View *v) {
    return v->pager.shown && v->pager.page.cell_count > 0; /* a line at the foot: what the cursor is on */
}

/* how many lines of the page fit in the window */
internal u32 pager_rows(View *v) {
    f32 w, h;
    pager_size(v, &w, &h);
    f32 lh = pager_line_h(v);
    f32 room = h - U(v, PAGER_HEAD) - U(v, 16) - (pager_has_foot(v) ? lh + U(v, 8) : 0);
    return (u32)Max(1.0f, room / lh);
}

/* ---- which node, which page ---- */

/* how many pages a node has beyond what its text shows; 0: none */
internal u32 node_pages(View *v, u32 i) {
    if (!v->ix || i == NONE)
        return 0;
    return (u32)Str8ToU64(Idx_Attr(v->ix, i, Str8Lit("pages")), 10);
}

internal String8 pager_id(View *v) {
    return Str8(v->pager.id, v->pager.id_len);
}

internal b32 pager_reads(View *v, u32 node) {
    return node != NONE && Str8Match(N(v, node)->id, pager_id(v));
}

/* page k asked for (the answer comes to View_SetPage); the one shown until then stays */
internal void pager_go(View *v, u32 k) {
    if (!v->pager.open || k < 1 || (v->pager.pages && k > v->pager.pages))
        return;
    v->pager.k = k;
    v->pager.waiting = b_true;
    v->pager.again = b_false;
    v->pager.scroll = v->pager.across = 0;
    command(v, VCmd_Page, pager_id(v), k, Str8(0, 0));
}

/* the page before or after; the cursor lands at its start, or its end when going back */
internal void pager_turn(View *v, i32 by, b32 to_end) {
    i64 k = (i64)v->pager.k + by;
    if (!v->pager.pages || k < 1 || k > v->pager.pages)
        return;
    pager_go(v, (u32)k);
    v->pager.cur_from_end = to_end;
}

/* The value being typed is let go without being written: the cell it was
 * for is no longer there to write to (it changed, went, or the pager shows
 * something else now). Said, with what was typed, so it is not lost to the
 * reader. */
internal void pager_edit_drop(View *v) {
    if (!v->pager.editing)
        return;
    v->pager.editing = b_false;
    if (!v->pager.value_len)
        return; /* nothing was typed yet: nothing is lost, nothing to say */
    char msg[260];
    int n = snprintf(msg, sizeof(msg), TRF("that cell changed or is no longer shown; not written: %.*s"),
                     (int)v->pager.value_len, (char *)v->pager.value);
    View_Toast(v, Str8(msg, n), v->now);
}

/* the cell of the page shown that has this edit id; NONE if none has */
internal u32 pager_cell_of(View *v, String8 edit_id) {
    Page *page = &v->pager.page;
    for (u32 c = 0; v->pager.shown && c < page->cell_count; c++) {
        if (Str8Match(page->cells[c].edit, edit_id))
            return c;
    }
    return NONE;
}

internal void pager_drop_page(View *v) {
    if (v->pager.arena)
        ArenaRelease(v->pager.arena);
    v->pager.arena = 0;
    v->pager.shown = b_false;
    MemZero(&v->pager.page, sizeof(v->pager.page));
}

internal void pager_close(View *v) {
    pager_edit_drop(v);
    pager_drop_page(v);
    v->pager.open = v->pager.waiting = v->pager.focused = b_false;
    v->pager.dragging = v->pager.selecting = v->pager.typing = v->pager.editing = b_false;
}

internal void pager_set_id(View *v, String8 id) {
    MemCopy(v->pager.id, id.str, id.size);
    v->pager.id_len = (u32)id.size;
}

/* The pager pointed at another node, where it is: its pages from the
 * first, or, with none, its own text when that is here. Neither: what it
 * showed stays. */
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
    pager_edit_drop(v); /* another place: a value being typed was for the one before */
    pager_set_id(v, id);
    v->pager.pages = pages;
    v->pager.cur_from_end = b_false;
    if (pages) {
        pager_go(v, 1);
        return;
    }
    /* its own text, as it is in its box: the one page there is */
    v->pager.k = 0;
    v->pager.waiting = b_false;
    v->pager.scroll = v->pager.across = 0;
    ArenaTemp t = ScratchGet(0, 0);
    PageAnswer own = { .text = ft->text };
    own.spans = PushArray(t.arena, TextSpan, ft->paint_count + 1);
    for (u32 n = 0; n < ft->paint_count; n++) { /* its colours, as spans */
        TextSpan *sp = &own.spans[own.span_count++];
        sp->line = ft->paints[n].line;
        sp->col = ft->paints[n].col;
        sp->len = ft->paints[n].len;
        sp->has_class = b_true;
        sp->cls = ft->paints[n].cls;
    }
    View_SetPage(v, id, 0, &own);
    ScratchRelease(t);
}

/* a link on the page clicked: to the node it leads to, on the map, and the pager with it */
internal void pager_follow(View *v, u32 link) {
    if (link >= v->pager.page.link_count)
        return;
    u32 at = Idx_Find(v->ix, v->pager.page.links[link].dst);
    if (at == NONE) {
        View_Toast(v, TR("not on the map now"), v->now);
        return;
    }
    u32 page = v->pager.page.links[link].page; /* read before the page it is on goes */
    go_to(v, at, b_true);
    pager_aim(v, at);
    if (page > 1 && pager_reads(v, at))
        pager_go(v, page); /* the link says where in it */
}

internal void pager_open(View *v, u32 i) {
    u32 pages = node_pages(v, i);
    String8 id = N(v, i)->id;
    if (!pages || id.size > sizeof(v->pager.id))
        return;
    pager_close(v);
    v->pager.open = v->pager.focused = b_true; /* opened: it has the keys */
    pager_set_id(v, id);
    v->pager.pages = pages;
    /* right of the middle, where the map's own panels are not */
    f32 w, h;
    pager_size(v, &w, &h);
    v->pager.x = Max(U(v, 12), v->W * 0.55f - w / 2);
    v->pager.y = Max(U(v, 12), (v->H - h) / 2);
    pager_go(v, 1);
}

/* ---- the cursor ---- */

/* the cell the cursor is on; NONE if none (a page without cells: a plain cursor) */
internal u32 pager_cur_cell(View *v) {
    return v->pager.shown ? Page_CellAt(&v->pager.page, v->pager.cur) : NONE;
}

/* the page scrolled so the cursor is in sight */
internal void pager_show_cursor(View *v) {
    f32 line = (f32)v->pager.cur.line - 1;
    u32 rows = pager_rows(v);
    if (line < v->pager.scroll)
        v->pager.scroll = line;
    if (line > v->pager.scroll + rows - 1)
        v->pager.scroll = line - (rows - 1);
}

internal void pager_cursor_to(View *v, PagePos at) {
    v->pager.cur = at;
    v->pager.unsure = b_false;
    pager_show_cursor(v);
}

/* a page wider than the one before makes the window wider: moved left
 * if it would otherwise reach past the edge (its close button is there) */
internal void pager_keep_inside(View *v) {
    f32 w, h;
    pager_size(v, &w, &h);
    f32 edge = v->W - U(v, 12);
    if (v->pager.x + w > edge)
        v->pager.x = Max(U(v, 12), edge - w);
}

/* The cell with that edit id: where the cursor was, if it still is there
 * (several can change the same, a field's bytes), else the first. NONE: none */
internal u32 pager_cell_again(View *v, String8 edit_id, PagePos was) {
    if (!edit_id.size)
        return NONE;
    u32 here = Page_CellAt(&v->pager.page, was);
    if (here != NONE && Str8Match(v->pager.page.cells[here].edit, edit_id))
        return here;
    return pager_cell_of(v, edit_id);
}

/* The same page is here as it is now, and the reader stays where they were.
 * On a value that can be changed, that is that value, wherever it stands
 * now: rows may have come or gone above it, and the reader may have changed
 * it. If it is not there (another changed it, or its row went) the cursor
 * stays on its line, but that may be another row's: pager.unsure */
internal void pager_place_again(View *v, String8 was_edit) {
    Page *page = &v->pager.page;
    PagePos was = v->pager.cur;
    v->pager.cur = Page_Clamp(page, was);
    u32 same = pager_cell_again(v, was_edit, v->pager.cur);
    b32 own = Str8Match(was_edit, Str8(v->pager.wrote_from, v->pager.wrote_from_len));
    if (same == NONE && own)
        same = pager_cell_again(v, Str8(v->pager.wrote_to, v->pager.wrote_to_len), v->pager.cur);
    if (same == NONE) {
        u32 here = pager_cur_cell(v);
        if (here != NONE && page->cells[here].edit.size)
            v->pager.unsure = b_true;
        return;
    }
    u32 line = page->cells[same].line;
    v->pager.cur = (PagePos){ line, page->cells[same].col };
    if (line == was.line)
        return;
    v->pager.sel.line = 0; /* what was selected is not where it was */
    v->pager.scroll = Max(0.0f, v->pager.scroll + (f32)line - (f32)was.line);
}

/* the edit id a `write` is for, if that is all the operation is, unescaped in `arena`; else empty */
internal String8 write_id(Arena *arena, String8 op) {
    String8 line = Str8Eat(&op, '\n');
    if (op.size || !Str8Match(Str8Eat(&line, '\t'), Str8Lit("write")))
        return Str8(0, 0);
    return Str8Unescape(arena, Str8Eat(&line, '\t'));
}

void View_Wrote(View *v, String8 op, String8 undo) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 from = write_id(t.arena, op), to = write_id(t.arena, undo);
    if (from.size && from.size <= sizeof(v->pager.wrote_from) && to.size <= sizeof(v->pager.wrote_to)) {
        MemCopy(v->pager.wrote_from, from.str, from.size);
        MemCopy(v->pager.wrote_to, to.str, to.size);
        v->pager.wrote_from_len = (u32)from.size;
        v->pager.wrote_to_len = (u32)to.size;
    }
    ScratchRelease(t);
}

/* a page that came, shown; was_edit: the edit id of what the cursor was on */
internal void pager_put(View *v, PageAnswer const *answer, String8 was_edit) {
    v->pager.arena = ArenaAlloc(GB(1));
    Page_Make(&v->pager.page, v->pager.arena, answer);
    v->pager.shown = b_true;
    v->pager.waiting = b_false;
    pager_keep_inside(v);

    /* A value is being typed for a cell of the page before. If that very
     * cell is on this page (the same edit id), the cursor goes to where it
     * is now, and the typing with it; if not, the typing ends, unwritten. */
    if (v->pager.editing) {
        u32 cell = pager_cell_of(v, Str8(v->pager.edit_id, v->pager.edit_id_len));
        if (cell == NONE) {
            pager_edit_drop(v);
        } else {
            v->pager.again = b_false;
            PageCell *at = &v->pager.page.cells[cell];
            pager_cursor_to(v, (PagePos){ at->line, at->col });
            return;
        }
    }
    if (v->pager.again) {
        /* the same page, as it is now: the reader stays where they were */
        v->pager.again = b_false;
        pager_place_again(v, was_edit);
        return;
    }
    v->pager.sel.line = 0;
    pager_cursor_to(v, Page_Home(&v->pager.page, v->pager.cur_from_end));
    v->pager.cur_from_end = b_false;
}

void View_SetPage(View *v, String8 id, u32 k, PageAnswer const *answer) {
    if (!v->pager.open || k != v->pager.k || !Str8Match(id, pager_id(v)))
        return; /* closed, or another page asked for since */
    /* what the cursor was on, before the page goes */
    ArenaTemp t = ScratchGet(0, 0);
    u32 was_on = pager_cur_cell(v);
    String8 was_edit = was_on != NONE ? Str8Copy(t.arena, v->pager.page.cells[was_on].edit) : Str8(0, 0);
    pager_drop_page(v);
    pager_put(v, answer, was_edit);
    ScratchRelease(t);
}

/* The page shown asked for again, as it is now. Nothing moves for the reader */
internal void pager_again(View *v) {
    if (!v->pager.open || !v->pager.shown || v->pager.waiting || !v->pager.k)
        return;
    v->pager.again = b_true;
    v->pager.waiting = b_true;
    command(v, VCmd_Page, pager_id(v), v->pager.k, Str8(0, 0));
}

void View_Unfold(View *v) {
    if (v->sel.at != NONE)
        pager_open(v, v->sel.at);
}

/* o on the map: the pager opened on the selection, or closed if it is open */
internal void pager_toggle(View *v) {
    if (v->pager.open) {
        pager_close(v);
        return;
    }
    if (v->sel.at == NONE || !node_pages(v, v->sel.at)) {
        View_Toast(v, TR("nothing more to read here: select a box that says it has pages"), v->now);
        return;
    }
    pager_open(v, v->sel.at);
}

void View_PageGo(View *v, String8 how) {
    if (Str8Match(how, Str8Lit("close")))
        pager_close(v);
    else if (Str8Match(how, Str8Lit("next")))
        pager_turn(v, 1, b_false);
    else if (Str8Match(how, Str8Lit("prev")))
        pager_turn(v, -1, b_false);
    else
        pager_go(v, (u32)Str8ToU64(how, 10));
}

void View_PageAgain(View *v) {
    pager_again(v);
}

/* ---- changing a cell ---- */

/* the cell under the cursor, if the source says it can be changed; NONE if not */
internal u32 pager_editable(View *v) {
    u32 cell = pager_cur_cell(v);
    if (cell == NONE || !v->pager.page.cells[cell].edit.size)
        return NONE;
    return cell;
}

/* e: a new value for the cell under the cursor is typed, at the foot */
internal void pager_edit_begin(View *v) {
    u32 cell = pager_editable(v);
    String8 edit_id = cell != NONE ? v->pager.page.cells[cell].edit : Str8(0, 0);
    if (cell == NONE || edit_id.size > sizeof(v->pager.edit_id)) {
        View_Toast(v, TR("this can't be changed here"), v->now);
        return;
    }
    if (v->pager.unsure) {
        v->pager.unsure = b_false;
        View_Toast(v, TR("what the cursor was on has changed or gone: look, then e again"), v->now);
        return;
    }
    /* which cell: kept from now, by the id the source gave it */
    MemCopy(v->pager.edit_id, edit_id.str, edit_id.size);
    v->pager.edit_id_len = (u32)edit_id.size;
    v->pager.editing = b_true;
    v->pager.typing = b_false;
    v->pager.value_len = 0;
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
internal void pager_edit_send(View *v) {
    v->pager.editing = b_false;
    if (!v->pager.value_len)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    Out o = { .arena = t.arena };
    u8 *start = t.arena->base + t.arena->pos;
    OutStr(&o, Str8Lit("write\t"));
    OutField(&o, Str8(v->pager.edit_id, v->pager.edit_id_len));
    OutStr(&o, Str8Lit("\t\t"));
    OutField(&o, Str8(v->pager.value, v->pager.value_len));
    String8 op = Str8(start, (usize)(t.arena->base + t.arena->pos - start));
    command(v, VCmd_Op, Str8(0, 0), 0, op);
    ScratchRelease(t);
}

/* a key while a value is typed: all of them are its */
internal void pager_edit_key(View *v, u32 key) {
    switch (key) {
    case VKey_Enter:
        pager_edit_send(v);
        break;
    case VKey_Escape:
        v->pager.editing = b_false;
        break;
    case VKey_Backspace:
        if (v->pager.value_len)
            v->pager.value_len--;
        break;
    default:
        break;
    }
}

/* A new index: something changed, and the page shown may have too (a
 * source of live memory can't say which pages did), so it is asked for
 * again. Not while paused: nothing moves then */
internal void pager_index_came(View *v) {
    if (v->pager.open && !v->paused)
        pager_again(v);
}

/* ---- keys ---- */

/* the text to copy: what is selected, or with nothing selected the cell under the cursor */
internal String8 pager_copy_text(View *v, Arena *arena) {
    Page *page = &v->pager.page;
    if (v->pager.sel.line)
        return Page_Slice(page, arena, v->pager.sel, v->pager.cur);
    u32 cell = pager_cur_cell(v);
    if (cell == NONE)
        return Str8(0, 0);
    PagePos at = { page->cells[cell].line, page->cells[cell].col };
    return Page_Slice(page, arena, at, at);
}

/* a key while typing a page number; false if it is not one typing takes */
internal b32 pager_typing_key(View *v, u32 key) {
    switch (key) {
    case VKey_Enter: {
        u32 k = (u32)Str8ToU64(Str8(v->pager.typed, v->pager.typed_len), 10);
        v->pager.typing = b_false;
        if (k >= 1 && k <= v->pager.pages)
            pager_go(v, k);
        return b_true;
    }
    case VKey_Backspace:
        if (v->pager.typed_len)
            v->pager.typed_len--;
        return b_true;
    case VKey_Escape:
        v->pager.typing = b_false;
        return b_true;
    default:
        return b_false;
    }
}

/* a step of the cursor: off the page's end, on to the next page */
internal void pager_step(View *v, i32 across, i32 down) {
    if (!v->pager.shown)
        return;
    i32 off = Page_Step(&v->pager.page, &v->pager.cur, across, down);
    if (off)
        pager_turn(v, off, off < 0);
}

/* a key while the pager has the keys; false if it is not the pager's (the map takes it) */
internal b32 pager_key(View *v, u32 key, u32 mods) {
    if (!v->pager.open || !v->pager.focused)
        return b_false;
    if (v->pager.editing) {
        pager_edit_key(v, key);
        return b_true;
    }
    if (v->pager.typing && pager_typing_key(v, key))
        return b_true;
    b32 ctrl = (mods & VMod_Ctrl) != 0;
    PagePos was = v->pager.cur;
    switch (key) {
    case VKey_Escape:
        if (v->pager.sel.line)
            v->pager.sel.line = 0;
        else
            v->pager.focused = b_false; /* the keys back to the map */
        return b_true;
    case VKey_PageUp:
        pager_turn(v, -1, b_false);
        return b_true;
    case VKey_PageDown:
        pager_turn(v, 1, b_false);
        return b_true;
    case VKey_Home:
    case VKey_End:
        if (v->pager.shown)
            pager_cursor_to(v, Page_Home(&v->pager.page, key == VKey_End));
        return b_true;
    case 'p':
    case 'n': /* Ctrl+P and Ctrl+N turn the page too */
        if (!ctrl)
            return b_false;
        pager_turn(v, key == 'p' ? -1 : 1, b_false);
        return b_true;
    case 'c':
        if (!ctrl)
            return b_false;
        {
            ArenaTemp t = ScratchGet(0, 0);
            String8 text = pager_copy_text(v, t.arena);
            if (text.size)
                command(v, VCmd_Copy, Str8(0, 0), 0, text);
            ScratchRelease(t);
        }
        return b_true;
    case VKey_Left:
        pager_step(v, -1, 0);
        break;
    case VKey_Right:
        pager_step(v, 1, 0);
        break;
    case VKey_Up:
        pager_step(v, 0, -1);
        break;
    case VKey_Down:
        pager_step(v, 0, 1);
        break;
    default:
        return b_false;
    }
    v->pager.unsure = b_false; /* moved: where it is now the reader chose */
    /* with Shift the selection grows from where the cursor was, without it there is none */
    if (!(mods & VMod_Shift))
        v->pager.sel.line = 0;
    else if (!v->pager.sel.line)
        v->pager.sel = was;
    pager_show_cursor(v);
    return b_true;
}

/* A character while the pager has the keys: h j k l move, digits a page
 * number. [ and ] stay the map's (back and forward through what was looked
 * at), and the pager follows. */
internal b32 pager_char(View *v, u8 c) {
    if (!v->pager.open || !v->pager.focused)
        return b_false;
    if (v->pager.editing) {
        if (c >= 0x20 && v->pager.value_len < sizeof(v->pager.value))
            v->pager.value[v->pager.value_len++] = c;
        return b_true;
    }
    if (c == 'e') {
        pager_edit_begin(v);
        return b_true;
    }
    if (c == 'q' || c == 'o') {
        pager_close(v); /* q here closes what is being read, not the program */
        return b_true;
    }
    if (c >= '0' && c <= '9') {
        if (!v->pager.typing) {
            v->pager.typing = b_true;
            v->pager.typed_len = 0;
        }
        if (v->pager.typed_len < sizeof(v->pager.typed))
            v->pager.typed[v->pager.typed_len++] = c;
        return b_true;
    }
    switch (c) {
    case 'h':
        return pager_key(v, VKey_Left, 0);
    case 'j':
        return pager_key(v, VKey_Down, 0);
    case 'k':
        return pager_key(v, VKey_Up, 0);
    case 'l':
        return pager_key(v, VKey_Right, 0);
    default:
        return b_false;
    }
}

/* ---- the mouse ---- */

/* the place under a point of the page: its line kept on the page, its column from 1 */
internal PagePos pager_hit(View *v, f32 x, f32 y) {
    f32 adv = v->pager.advance > 0 ? v->pager.advance : 1;
    f32 lh = v->pager.line_h > 0 ? v->pager.line_h : 1;
    i64 line = (i64)v->pager.first_line + (i64)floorf((y - v->pager.text_top) / lh) + 1;
    i64 col = (i64)floorf((x - v->pager.text_left) / adv) + 1;
    PagePos p = { (u32)Clamp(1, line, (i64)Max(1u, v->pager.page.lines)), (u32)Max(1, col) };
    return p;
}

/* a press on the page: the cursor there (on the cell there, or the nearest
 * on its line); held and moved, a selection; twice, a word */
internal void pager_press_page(View *v, f32 x, f32 y, u32 clicks) {
    v->pager.typing = b_false;
    if (!v->pager.shown)
        return;
    v->pager.unsure = b_false;
    Page *page = &v->pager.page;
    PagePos at = pager_hit(v, x, y);
    if (clicks >= 2) {
        PagePos from, to;
        if (Page_Word(page, at, &from, &to)) {
            v->pager.sel = from;
            v->pager.cur = to;
        }
        return;
    }
    u32 cell = Page_CellAt(page, at);
    if (cell == NONE)
        cell = Page_CellNear(page, at.line, at.col);
    if (cell != NONE) {
        PagePos c = { page->cells[cell].line, page->cells[cell].col };
        v->pager.cur = c;
    } else
        v->pager.cur = Page_Clamp(page, at);
    v->pager.press = Page_Clamp(page, at);
    v->pager.sel.line = 0; /* a selection only once the mouse moves */
    v->pager.selecting = b_true;
    v->down = b_true;
}

internal void pager_press_hot(View *v, Hot *h, f32 x, f32 y, u32 clicks) {
    switch (h->kind) {
    case Hot_Unfold:
        pager_open(v, h->arg);
        break;
    case Hot_PagerPos: /* the page number: type another */
        v->pager.typing = b_true;
        v->pager.typed_len = 0;
        break;
    case Hot_PagerTitle:
        v->down = b_true;
        v->pager.dragging = b_true;
        v->pager.grab_x = x - v->pager.x;
        v->pager.grab_y = y - v->pager.y;
        break;
    case Hot_PagerPrev:
        pager_turn(v, -1, b_false);
        break;
    case Hot_PagerNext:
        pager_turn(v, 1, b_false);
        break;
    case Hot_PagerClose:
        pager_close(v);
        break;
    case Hot_PagerBody:
        pager_press_page(v, x, y, clicks);
        break;
    case Hot_PagerLink:
        pager_follow(v, h->arg);
        break;
    default:
        break;
    }
}

/* a click anywhere: the pager has the keys if it is the pager that is clicked */
internal void pager_click_focus(View *v, Hot *on) {
    if (!v->pager.open)
        return;
    b32 mine = b_false;
    if (on)
        switch (on->kind) {
        case Hot_PagerPos:
        case Hot_PagerTitle:
        case Hot_PagerPrev:
        case Hot_PagerNext:
        case Hot_PagerClose:
        case Hot_PagerBody:
        case Hot_PagerLink:
            mine = b_true;
            break;
        default:
            break;
        }
    v->pager.focused = mine;
    v->pager.editing = b_false; /* a click anywhere: the value being typed is let go */
    if (!mine)
        v->pager.typing = b_false;
}

/* the mouse moved with a button held: true if the pager took it */
internal b32 pager_move(View *v, f32 x, f32 y) {
    if (v->pager.dragging) {
        v->pager.x = x - v->pager.grab_x;
        v->pager.y = y - v->pager.grab_y;
        return b_true;
    }
    if (!v->pager.selecting)
        return b_false;
    PagePos at = pager_hit(v, x, y);
    b32 moved = at.line != v->pager.press.line || at.col != v->pager.press.col;
    if (!v->pager.sel.line && !moved)
        return b_true; /* not off the letter pressed yet */
    if (!v->pager.sel.line)
        v->pager.sel = v->pager.press;
    v->pager.cur = Page_Clamp(&v->pager.page, at); /* by letters: what is picked out is text */
    return b_true;
}

/* the button let go: true if it was the pager's */
internal b32 pager_release(View *v) {
    b32 mine = v->pager.dragging || v->pager.selecting;
    v->pager.dragging = v->pager.selecting = b_false;
    return mine;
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

/* ---- drawing ---- */

/* on the map, by the selected box: the way into its pages, as the arrows to a
 * column's top are. Only while the pager is closed: open, it follows the selection */
internal void draw_box_unfold(View *v) {
    if (v->sel.at == NONE || v->pager.open)
        return;
    u32 pages = node_pages(v, v->sel.at);
    if (!pages)
        return;
    Gfx *g = v->g;
    Box64 b = cur_box(v, v->sel.at);
    f32 bx = (f32)(b.x * v->s + v->ox);
    f32 by = (f32)(b.y * v->s + v->oy);
    f32 bw = (f32)(b.w * v->s);
    f32 bh = (f32)(b.h * v->s);
    if (bx + bw < 0 || bx > v->W || by > v->H || by + bh < 0)
        return; /* its box is out of the window */
    char buf[48];
    int n = snprintf(buf, sizeof(buf), pages == 1 ? TRF("Unfold %u page") : TRF("Unfold %u pages"), pages);
    f32 fs = U(v, 12);
    f32 pad = U(v, 9);
    f32 h = U(v, 22);
    /* after the words, the key that does the same */
    String8 key = Str8Lit("o");
    f32 text_w = g->text_width(g->ctx, Font_Bold, fs, Str8(buf, n));
    f32 key_gap = U(v, 9);
    f32 key_w = g->text_width(g->ctx, Font_Bold, fs, key);
    f32 w = ceilf(text_w + key_gap + key_w + pad * 2 + U(v, 4));
    /* whole pixels: no seam where the round ends meet the middle */
    f32 x = floorf(Clamp(U(v, 8), bx + bw - w, v->W - w - U(v, 8)));
    f32 y = floorf(Clamp(U(v, 8), by - h - U(v, 5), v->H - h - U(v, 8)));
    b32 over = mouse_in(v, x, y, w, h);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), over ? Fade(v->pal.turn, 0.85f) : v->pal.turn);
    g->text(g->ctx, Font_Bold, fs, x + pad, y + h * 0.69f, Str8(buf, n), v->pal.panel, 0);
    g->text(g->ctx, Font_Bold, fs, x + pad + text_w + key_gap, y + h * 0.69f, key, Fade(v->pal.panel, 0.7f), 0);
    hot_add(v, x, y, w, h, Hot_Unfold, v->sel.at);
}

/* where a line is drawn, and what lights it */
typedef struct {
    f32 x, base, fs, adv;
    String8 key;              /* the cursor's cell's key: the cells with it light too */
    PagePos sel_from, sel_to; /* the selection, in order; line 0: none */
} LineDraw;

/* under the line: what is selected on it, and the cells the cursor lights */
internal void pager_line_marks(View *v, LineDraw const *d, String8 line, u32 li) {
    Gfx *g = v->g;
    Page *page = &v->pager.page;
    f32 top = d->base - d->fs;
    f32 tall = d->fs * 1.35f;
    if (d->sel_from.line && li >= d->sel_from.line && li <= d->sel_to.line) {
        u32 a = li == d->sel_from.line ? d->sel_from.col : 1;
        u32 b = li == d->sel_to.line ? d->sel_to.col : (u32)line.size;
        if (b >= a)
            g->rect(g->ctx, d->x + (a - 1) * d->adv, top, (b - a + 1) * d->adv, tall, Fade(v->pal.in, 0.22f));
    }
    if (!v->pager.focused && !d->key.size)
        return;
    for (u32 c = page->cells_from[li]; c < page->cells_from[li + 1]; c++) {
        PageCell *k = &page->cells[c];
        b32 cur = li == v->pager.cur.line && v->pager.cur.col >= k->col && v->pager.cur.col < k->col + k->len;
        b32 same = d->key.size && Str8Match(k->key, d->key);
        if (cur || same)
            g->rect(g->ctx, d->x + (k->col - 1) * d->adv, top, k->len * d->adv, tall,
                    Fade(v->pal.in, cur ? 0.40f : 0.20f));
    }
    if (v->pager.focused && !page->cell_count && li == v->pager.cur.line) /* a plain cursor */
        g->rect(g->ctx, d->x + (v->pager.cur.col - 1) * d->adv, top, d->adv, tall, Fade(v->pal.in, 0.40f));
}

#define INK_PLAIN 0xff
#define INK_LINK  0xfe

/* the line's text, in runs of one colour: its paints, then its links over them */
internal void pager_line_text(View *v, LineDraw const *d, String8 line, u32 li, u32 *paint_at, Arena *scratch) {
    Gfx *g = v->g;
    Page *page = &v->pager.page;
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
internal void pager_line_links(View *v, LineDraw const *d, String8 line, u32 li) {
    Gfx *g = v->g;
    Page *page = &v->pager.page;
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
        hot_add(v, px, top, pw, tall, Hot_PagerLink, k);
    }
}

/* the title bar: what it reads, which page, the way to the others, close */
internal void draw_pager_title(View *v, f32 x, f32 y, f32 w, u32 at_node) {
    Gfx *g = v->g;
    f32 head = U(v, PAGER_HEAD);
    f32 fs = U(v, 13);
    f32 bw = U(v, 26);
    f32 bh = head - U(v, 6);
    f32 by = y + U(v, 3);
    g->rect(g->ctx, x + U(v, 1), y + head, w - U(v, 2), 1, v->pal.panel_line);

    f32 cx = x + w - U(v, 8) - bw; /* close */
    if (mouse_in(v, cx, by, bw, bh))
        Gfx_Round(g, cx, by, bw, bh, U(v, CORNER), v->pal.hover);
    g->text(g->ctx, Font_Sans, U(v, 15), cx + U(v, 8), y + head * 0.7f, Str8Lit("\xc3\x97"), v->pal.dim, 0);
    hot_add(v, cx, y, bw, head, Hot_PagerClose, 0);

    char pos[64];
    int pn;
    if (v->pager.typing)
        pn = snprintf(pos, sizeof(pos), TRF("page %.*s_ of %u"), (int)v->pager.typed_len, (char *)v->pager.typed,
                      v->pager.pages);
    else if (v->pager.pages)
        pn = snprintf(pos, sizeof(pos), TRF("page %u of %u"), v->pager.k, v->pager.pages);
    else
        pn = snprintf(pos, sizeof(pos), "%s", TRF("its text"));
    f32 pw = g->text_width(g->ctx, Font_Sans, U(v, 12), Str8(pos, pn));
    f32 nx = cx - U(v, 6) - bw;
    f32 tx = nx - U(v, 6) - pw;
    f32 px = tx - U(v, 6) - bw;

    /* previous and next */
    for (u32 k = 0; k < 2; k++) {
        b32 next = k == 1;
        f32 bx = next ? nx : px;
        b32 can = next ? v->pager.k < v->pager.pages : v->pager.k > 1;
        if (can && mouse_in(v, bx, by, bw, bh))
            Gfx_Round(g, bx, by, bw, bh, U(v, CORNER), v->pal.hover);
        String8 arrow = next ? Str8Lit("\xe2\x80\xba") : Str8Lit("\xe2\x80\xb9");
        g->text(g->ctx, Font_Bold, U(v, 15), bx + U(v, 8), y + head * 0.7f, arrow, can ? v->pal.ink : v->pal.panel_line,
                0);
        if (can)
            hot_add(v, bx, y, bw, head, next ? Hot_PagerNext : Hot_PagerPrev, 0);
    }

    /* the page number: clicked (or a digit typed), another is typed */
    if (v->pager.typing)
        Gfx_Round(g, tx - U(v, 4), y + U(v, 6), pw + U(v, 8), head - U(v, 12), U(v, CORNER), Fade(v->pal.turn, 0.18f));
    Color pos_ink = v->pager.typing ? v->pal.ink : v->pal.dim;
    g->text(g->ctx, Font_Sans, U(v, 12), tx, y + head * 0.66f, Str8(pos, pn), pos_ink, 0);
    if (v->pager.pages)
        hot_add(v, tx - U(v, 4), y, pw + U(v, 8), head, Hot_PagerPos, 0);

    /* the name; the bar left of the buttons is held to drag */
    u8 nb[300];
    String8 name;
    String8 full = at_node != NONE ? display_name(v, at_node) : pager_id(v);
    text_fit(v, Font_Bold, fs, full, px - x - U(v, 20), &name, nb, sizeof(nb));
    g->text(g->ctx, Font_Bold, fs, x + U(v, 12), y + head * 0.66f, name, v->pal.ink, 0);
    hot_add(v, x, y, px - x - U(v, 4), head, Hot_PagerTitle, 0);
}

/* the page's lines, from the first scrolled to, as many as fit between top and bottom */
internal void draw_pager_lines(View *v, f32 x, f32 w, f32 top, f32 bottom) {
    Gfx *g = v->g;
    Page *page = &v->pager.page;
    f32 cs = U(v, PAGER_CODE);
    f32 lh = pager_line_h(v);
    f32 adv = g->mono_advance(g->ctx) * cs;
    u32 rows = (u32)Max(1.0f, (bottom - top) / lh);
    f32 most = page->lines > rows ? (f32)(page->lines - rows) : 0;
    v->pager.scroll = Clamp(0, v->pager.scroll, most);
    f32 cols = (w - U(v, 28)) / adv; /* what fits across; the rest by Shift and the wheel */
    v->pager.across = Clamp(0, v->pager.across, Max(0.0f, page->widest - cols));
    u32 first = (u32)v->pager.scroll;
    f32 left = x + U(v, 14) - (f32)(u32)v->pager.across * adv;
    v->pager.text_left = left;
    v->pager.text_top = top;
    v->pager.line_h = lh;
    v->pager.advance = adv;
    v->pager.first_line = first;

    LineDraw d = { .x = left, .fs = cs, .adv = adv };
    u32 cell = pager_cur_cell(v);
    if (cell != NONE)
        d.key = page->cells[cell].key;
    if (v->pager.sel.line) {
        d.sel_from = v->pager.sel;
        d.sel_to = v->pager.cur;
        Page_Order(&d.sel_from, &d.sel_to);
    }
    ArenaTemp t = ScratchGet(0, 0);
    u32 paint_at = 0;
    for (u32 li = first + 1; li <= page->lines; li++) {
        d.base = top + (li - first) * lh - lh * 0.25f;
        if (d.base > bottom + lh)
            break;
        String8 line = Page_Line(page, li);
        pager_line_marks(v, &d, line, li);
        pager_line_text(v, &d, line, li, &paint_at, t.arena);
        pager_line_links(v, &d, line, li);
    }
    ScratchRelease(t);
}

/* the foot: what the cursor is on, as the source says it */
internal void draw_pager_foot(View *v, f32 x, f32 w, f32 top) {
    Gfx *g = v->g;
    g->rect(g->ctx, x + U(v, 1), top + U(v, 4), w - U(v, 2), 1, v->pal.panel_line);
    u32 cell = pager_cur_cell(v);
    String8 note = cell != NONE ? v->pager.page.cells[cell].note : Str8(0, 0);
    f32 base = top + U(v, 8) + pager_line_h(v) * 0.8f;
    f32 left = x + U(v, 14);
    if (v->pager.editing) {
        /* the value being typed, in place of the note: Enter writes it */
        char buf[200];
        int n = snprintf(buf, sizeof(buf), TRF("new value: %.*s_"), (int)v->pager.value_len, (char *)v->pager.value);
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
    if (v->pager.focused && pager_editable(v) != NONE) {
        String8 how = TR("e to change");
        f32 hw = g->text_width(g->ctx, Font_Sans, U(v, 11), how);
        g->text(g->ctx, Font_Sans, U(v, 11), x + w - hw - U(v, 14), base, how, v->pal.dim, 0);
    }
}

internal void draw_pager(View *v) {
    if (!v->pager.open)
        return;
    Gfx *g = v->g;
    /* a magnifier: it shows what is selected, wherever that is */
    if (v->sel.at != NONE && !pager_reads(v, v->sel.at))
        pager_aim(v, v->sel.at);
    /* the node it reads: its page count may have changed with the index */
    u32 at_node = Idx_Find(v->ix, pager_id(v));
    if (node_pages(v, at_node))
        v->pager.pages = node_pages(v, at_node);

    f32 w, h;
    f32 head = U(v, PAGER_HEAD);
    pager_size(v, &w, &h);
    /* dragged anywhere, but its title stays in the window */
    v->pager.x = Clamp(U(v, 40) - w, v->pager.x, v->W - U(v, 40));
    v->pager.y = Clamp(0, v->pager.y, v->H - head);
    f32 x = v->pager.x;
    f32 y = v->pager.y;
    /* its border says who has the keys: blue it does, red a value is being typed to write */
    Color border = v->pal.panel_line;
    if (v->pager.editing)
        border = v->pal.removed;
    else if (v->pager.focused)
        border = v->pal.in;
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, CORNER), border);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), v->pal.panel);
    hot_add(v, x, y, w, h, Hot_PagerBody, 0);
    draw_pager_title(v, x, y, w, at_node);

    f32 top = y + head + U(v, 8);
    if (!v->pager.shown) {
        g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 14), top + U(v, 13), TR("reading\xe2\x80\xa6"), v->pal.dim, 0);
        return;
    }
    b32 foot = pager_has_foot(v);
    f32 bottom = y + h - U(v, 8) - (foot ? pager_line_h(v) + U(v, 8) : 0);
    g->clip(g->ctx, x, top - U(v, 4), w, bottom - top + (foot ? U(v, 4) : U(v, 8)));
    draw_pager_lines(v, x, w, top, bottom);
    g->unclip(g->ctx);
    if (foot)
        draw_pager_foot(v, x, w, bottom);
    /* Another page is coming, which the reader asked for: said, while the one
     * shown stays. Not when the page shown is only asked for again (at every
     * update of a map that changes by itself): the word would come and go
     * with each, and nothing the reader did is under way. */
    b32 turning = v->pager.waiting && !v->pager.again;
    if (turning)
        g->text(g->ctx, Font_Sans, U(v, 11), x + w - U(v, 80), y + h - U(v, 10), TR("reading\xe2\x80\xa6"), v->pal.dim,
                0);
}

/* ---- for scripts (state) ---- */

internal void pager_state(View *v, Out *o) {
    for (u32 k = 0; k < v->hot_count; k++)
        if (v->hot[k].kind == Hot_Unfold) {
            OutF(o, "unfold_at %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2), (int)(v->hot[k].y + v->hot[k].h / 2));
            break;
        }
    if (!v->pager.open)
        return;
    /* the cursor, what it is on, whether the pager has the keys, and the middle of the page's first letter */
    u32 cell = pager_cur_cell(v);
    String8 note = cell != NONE ? v->pager.page.cells[cell].note : Str8(0, 0);
    OutF(o, "pager %u %u\npager_at %d %d\n", v->pager.pages, v->pager.k, (int)v->pager.x, (int)v->pager.y);
    OutF(o, "pager_cursor %u %u\npager_note %.*s\npager_focused %d\n", v->pager.cur.line, v->pager.cur.col,
         (int)note.size, (char *)note.str, v->pager.focused);
    OutF(o, "pager_editing %d %.*s\n", v->pager.editing, (int)v->pager.value_len, (char *)v->pager.value);
    OutF(o, "pager_text %d %d\n", (int)(v->pager.text_left + v->pager.advance / 2),
         (int)(v->pager.text_top + v->pager.line_h / 2));
    for (u32 k = 0; k < v->hot_count; k++)
        if (v->hot[k].kind == Hot_PagerLink) {
            OutF(o, "pager_link %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2), (int)(v->hot[k].y + v->hot[k].h / 2));
            break;
        }
}
