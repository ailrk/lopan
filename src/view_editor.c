/*
 * The editor: a window over the map, at screen size whatever the zoom, to
 * read what is selected and to change it. Dragged by its title. While open
 * it follows the selection, as a magnifier would.
 *
 * This file is the window: which node it is on, its place and size, who
 * has the keys, and its frame. What is in it has a file each:
 *
 *   view_editor_text   the page's text, the cursor, what is selected
 *   view_editor_cell   the cell under the cursor: its note, a new value
 *   view_pager         which page it is, and the way to the others
 *
 * The rest of the view reaches it only through the functions declared for
 * it in view.c.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- size ---- */

/* as wide as the page's longest line (and no less than EDITOR_W), as tall as EDITOR_H, inside the window */
internal void editor_size(View *v, f32 *w, f32 *h) {
    f32 adv = v->g->mono_advance(v->g->ctx) * U(v, EDITOR_CODE);
    f32 widest = v->editor.text.shown ? (f32)v->editor.text.page.widest : 0;
    *w = Min(Max(U(v, EDITOR_W), widest * adv + U(v, 30)), v->W - U(v, 24));
    *h = Min(U(v, EDITOR_H), v->H - U(v, 24));
}

/* how many lines of the page fit in the window */
internal u32 editor_rows(View *v) {
    f32 w, h;
    editor_size(v, &w, &h);
    f32 lh = editor_line_h(v);
    f32 room = h - U(v, EDITOR_HEAD) - U(v, 16) - (editor_has_foot(v) ? lh + U(v, 8) : 0);
    return (u32)Max(1.0f, room / lh);
}

/* a page wider than the one before makes the window wider: moved left
 * if it would otherwise reach past the edge (its close button is there) */
internal void editor_keep_inside(View *v) {
    f32 w, h;
    editor_size(v, &w, &h);
    f32 edge = v->W - U(v, 12);
    if (v->editor.x + w > edge)
        v->editor.x = Max(U(v, 12), edge - w);
}

/* ---- which node ---- */

internal String8 editor_id(View *v) {
    return Str8(v->editor.id, v->editor.id_len);
}

internal b32 editor_reads(View *v, u32 node) {
    return node != NONE && Str8Match(N(v, node)->id, editor_id(v));
}

internal void editor_close(View *v) {
    editor_value_drop(v);
    editor_drop_page(v);
    v->editor.open = v->editor.focused = v->editor.dragging = b_false;
    v->editor.pager.waiting = v->editor.pager.typing = b_false;
    v->editor.text.selecting = v->editor.cell.typing = b_false;
}

internal void editor_set_id(View *v, String8 id) {
    MemCopy(v->editor.id, id.str, id.size);
    v->editor.id_len = (u32)id.size;
}

/* The editor pointed at another node, where it is: its pages from the
 * first, or, with none, its own text when that is here. Neither: what it
 * showed stays. */
internal void editor_aim(View *v, u32 at) {
    String8 id = N(v, at)->id;
    if (id.size > sizeof(v->editor.id))
        return;
    u32 pages = node_pages(v, at);
    FileText *ft = 0;
    if (!pages && v->file_of[at] == at)
        ft = file_text(v, at);
    if (!pages && !(ft && ft->text.size))
        return;
    editor_value_drop(v); /* another place: a value being typed was for the one before */
    editor_set_id(v, id);
    v->editor.pager.pages = pages;
    v->editor.pager.cur_from_end = b_false;
    if (pages) {
        pager_go(v, 1);
        return;
    }
    /* its own text, as it is in its box: the one page there is */
    v->editor.pager.k = 0;
    v->editor.pager.waiting = b_false;
    v->editor.text.scroll = v->editor.text.across = 0;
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

/* a link on the page clicked: to the node it leads to, on the map, and the editor with it */
internal void editor_follow(View *v, u32 link) {
    if (link >= v->editor.text.page.link_count)
        return;
    u32 at = Idx_Find(v->ix, v->editor.text.page.links[link].dst);
    if (at == NONE) {
        View_Toast(v, TR("not on the map now"), v->now);
        return;
    }
    u32 page = v->editor.text.page.links[link].page; /* read before the page it is on goes */
    go_to(v, at, b_true);
    editor_aim(v, at);
    if (page > 1 && editor_reads(v, at))
        pager_go(v, page); /* the link says where in it */
}

internal void editor_open(View *v, u32 i) {
    u32 pages = node_pages(v, i);
    String8 id = N(v, i)->id;
    if (!pages || id.size > sizeof(v->editor.id))
        return;
    editor_close(v);
    v->editor.open = v->editor.focused = b_true; /* opened: it has the keys */
    editor_set_id(v, id);
    v->editor.pager.pages = pages;
    /* right of the middle, where the map's own panels are not */
    f32 w, h;
    editor_size(v, &w, &h);
    v->editor.x = Max(U(v, 12), v->W * 0.55f - w / 2);
    v->editor.y = Max(U(v, 12), (v->H - h) / 2);
    pager_go(v, 1);
}

/* o on the map: the editor opened on the selection, or closed if it is open */
internal void editor_toggle(View *v) {
    if (v->editor.open) {
        editor_close(v);
        return;
    }
    if (v->sel.at == NONE || !node_pages(v, v->sel.at)) {
        View_Toast(v, TR("nothing more to read here: select a box that says it has pages"), v->now);
        return;
    }
    editor_open(v, v->sel.at);
}

/* ---- what comes from outside ---- */

void View_SetPage(View *v, String8 id, u32 k, PageAnswer const *answer) {
    if (!v->editor.open || k != v->editor.pager.k || !Str8Match(id, editor_id(v)))
        return; /* closed, or another page asked for since */
    editor_drop_page(v);
    v->editor.text.arena = ArenaAlloc(GB(1));
    Page_Make(&v->editor.text.page, v->editor.text.arena, answer);
    v->editor.text.shown = b_true;
    v->editor.pager.waiting = b_false;
    editor_keep_inside(v);

    /* A value is being typed for a cell of the page before. If that very
     * cell is on this page (the same edit id), the cursor goes to where it
     * is now, and the typing with it; if not, the typing ends, unwritten. */
    if (v->editor.cell.typing) {
        u32 cell = editor_cell_of(v, Str8(v->editor.cell.id, v->editor.cell.id_len));
        if (cell == NONE) {
            editor_value_drop(v);
        } else {
            v->editor.pager.again = b_false;
            PageCell *at = &v->editor.text.page.cells[cell];
            editor_cursor_to(v, (PagePos){ at->line, at->col });
            return;
        }
    }
    if (v->editor.pager.again) {
        /* the same page, as it is now: the reader stays where they were */
        v->editor.pager.again = b_false;
        v->editor.text.cur = Page_Clamp(&v->editor.text.page, v->editor.text.cur);
        return;
    }
    v->editor.text.sel.line = 0;
    editor_cursor_to(v, Page_Home(&v->editor.text.page, v->editor.pager.cur_from_end));
    v->editor.pager.cur_from_end = b_false;
}

/* A new index: something changed, and the page shown may have too (a
 * source of live memory can't say which pages did), so it is asked for
 * again. Not while paused: nothing moves then */
internal void editor_index_came(View *v) {
    if (v->editor.open && !v->paused)
        pager_again(v);
}

void View_Unfold(View *v) {
    if (v->sel.at != NONE)
        editor_open(v, v->sel.at);
}

void View_PageGo(View *v, String8 how) {
    if (Str8Match(how, Str8Lit("close")))
        editor_close(v);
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

/* ---- keys ---- */

/* a key while the editor has the keys; false if it is not its own (the map takes it) */
internal b32 editor_key(View *v, u32 key, u32 mods) {
    if (!v->editor.open || !v->editor.focused)
        return b_false;
    if (v->editor.cell.typing) {
        editor_value_key(v, key);
        return b_true;
    }
    if (v->editor.pager.typing && pager_typing_key(v, key))
        return b_true;
    b32 ctrl = (mods & VMod_Ctrl) != 0;
    PagePos was = v->editor.text.cur;
    switch (key) {
    case VKey_Escape:
        if (v->editor.text.sel.line)
            v->editor.text.sel.line = 0;
        else
            v->editor.focused = b_false; /* the keys back to the map */
        return b_true;
    case VKey_PageUp:
        pager_turn(v, -1, b_false);
        return b_true;
    case VKey_PageDown:
        pager_turn(v, 1, b_false);
        return b_true;
    case VKey_Home:
    case VKey_End:
        if (v->editor.text.shown)
            editor_cursor_to(v, Page_Home(&v->editor.text.page, key == VKey_End));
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
            String8 text = editor_copy_text(v, t.arena);
            if (text.size)
                command(v, VCmd_Copy, Str8(0, 0), 0, text);
            ScratchRelease(t);
        }
        return b_true;
    case VKey_Left:
        editor_step(v, -1, 0);
        break;
    case VKey_Right:
        editor_step(v, 1, 0);
        break;
    case VKey_Up:
        editor_step(v, 0, -1);
        break;
    case VKey_Down:
        editor_step(v, 0, 1);
        break;
    default:
        return b_false;
    }
    /* a move: with Shift the selection grows from where the cursor was, without it there is none */
    if (!(mods & VMod_Shift))
        v->editor.text.sel.line = 0;
    else if (!v->editor.text.sel.line)
        v->editor.text.sel = was;
    editor_show_cursor(v);
    return b_true;
}

/* A character while the editor has the keys: h j k l move, digits a page
 * number. [ and ] stay the map's (back and forward through what was looked
 * at), and the editor follows. */
internal b32 editor_char(View *v, u8 c) {
    if (!v->editor.open || !v->editor.focused)
        return b_false;
    if (v->editor.cell.typing) {
        if (c >= 0x20 && v->editor.cell.value_len < sizeof(v->editor.cell.value))
            v->editor.cell.value[v->editor.cell.value_len++] = c;
        return b_true;
    }
    if (c == 'e') {
        editor_value_begin(v);
        return b_true;
    }
    if (c == 'q' || c == 'o') {
        editor_close(v); /* q here closes what is being read, not the program */
        return b_true;
    }
    if (c >= '0' && c <= '9') {
        pager_digit(v, c);
        return b_true;
    }
    switch (c) {
    case 'h':
        return editor_key(v, VKey_Left, 0);
    case 'j':
        return editor_key(v, VKey_Down, 0);
    case 'k':
        return editor_key(v, VKey_Up, 0);
    case 'l':
        return editor_key(v, VKey_Right, 0);
    default:
        return b_false;
    }
}

/* ---- the mouse ---- */

internal void editor_press_hot(View *v, Hot *h, f32 x, f32 y, u32 clicks) {
    switch (h->kind) {
    case Hot_Unfold:
        editor_open(v, h->arg);
        break;
    case Hot_PagerPos: /* the page number: type another */
        v->editor.pager.typing = b_true;
        v->editor.pager.typed_len = 0;
        break;
    case Hot_EditorTitle:
        v->down = b_true;
        v->editor.dragging = b_true;
        v->editor.grab_x = x - v->editor.x;
        v->editor.grab_y = y - v->editor.y;
        break;
    case Hot_PagerPrev:
        pager_turn(v, -1, b_false);
        break;
    case Hot_PagerNext:
        pager_turn(v, 1, b_false);
        break;
    case Hot_EditorClose:
        editor_close(v);
        break;
    case Hot_EditorBody:
        editor_press_page(v, x, y, clicks);
        break;
    case Hot_EditorLink:
        editor_follow(v, h->arg);
        break;
    default:
        break;
    }
}

/* a click anywhere: the editor has the keys if it is what is clicked */
internal void editor_click_focus(View *v, Hot *on) {
    if (!v->editor.open)
        return;
    b32 mine = b_false;
    if (on)
        switch (on->kind) {
        case Hot_PagerPos:
        case Hot_EditorTitle:
        case Hot_PagerPrev:
        case Hot_PagerNext:
        case Hot_EditorClose:
        case Hot_EditorBody:
        case Hot_EditorLink:
            mine = b_true;
            break;
        default:
            break;
        }
    v->editor.focused = mine;
    v->editor.cell.typing = b_false; /* a click anywhere: the value being typed is let go */
    if (!mine)
        v->editor.pager.typing = b_false;
}

/* the mouse moved with a button held: true if the editor took it */
internal b32 editor_move(View *v, f32 x, f32 y) {
    if (v->editor.dragging) {
        v->editor.x = x - v->editor.grab_x;
        v->editor.y = y - v->editor.grab_y;
        return b_true;
    }
    if (!v->editor.text.selecting)
        return b_false;
    PagePos at = editor_hit(v, x, y);
    b32 moved = at.line != v->editor.text.press.line || at.col != v->editor.text.press.col;
    if (!v->editor.text.sel.line && !moved)
        return b_true; /* not off the letter pressed yet */
    if (!v->editor.text.sel.line)
        v->editor.text.sel = v->editor.text.press;
    v->editor.text.cur = Page_Clamp(&v->editor.text.page, at); /* by letters: what is picked out is text */
    return b_true;
}

/* the button let go: true if it was its own */
internal b32 editor_release(View *v) {
    b32 mine = v->editor.dragging || v->editor.text.selecting;
    v->editor.dragging = v->editor.text.selecting = b_false;
    return mine;
}

/* the wheel over the editor reads down its page, or with Shift across it
 * (a line wider than the window); true if it was over it */
internal b32 editor_wheel(View *v, f32 x, f32 y, f32 dy, b32 across) {
    if (!v->editor.open)
        return b_false;
    f32 w, h;
    editor_size(v, &w, &h);
    if (x < v->editor.x || y < v->editor.y || x >= v->editor.x + w || y >= v->editor.y + h)
        return b_false;
    if (across)
        v->editor.text.across = Max(0.0f, v->editor.text.across - dy * 6); /* columns */
    else
        v->editor.text.scroll = Max(0.0f, v->editor.text.scroll - dy * 3); /* lines */
    return b_true;
}

/* ---- drawing ---- */

/* on the map, by the selected box: the way into its pages, as the arrows to a
 * column's top are. Only while the editor is closed: open, it follows the selection */
internal void draw_box_unfold(View *v) {
    if (v->sel.at == NONE || v->editor.open)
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

/* the title bar: what it reads, which page, the way to the others, close */
internal void draw_editor_title(View *v, f32 x, f32 y, f32 w, u32 at_node) {
    Gfx *g = v->g;
    f32 head = U(v, EDITOR_HEAD);
    f32 fs = U(v, 13);
    f32 bw = U(v, 26);
    f32 bh = head - U(v, 6);
    f32 by = y + U(v, 3);
    g->rect(g->ctx, x + U(v, 1), y + head, w - U(v, 2), 1, v->pal.panel_line);

    f32 cx = x + w - U(v, 8) - bw; /* close */
    if (mouse_in(v, cx, by, bw, bh))
        Gfx_Round(g, cx, by, bw, bh, U(v, CORNER), v->pal.hover);
    g->text(g->ctx, Font_Sans, U(v, 15), cx + U(v, 8), y + head * 0.7f, Str8Lit("\xc3\x97"), v->pal.dim, 0);
    hot_add(v, cx, y, bw, head, Hot_EditorClose, 0);

    f32 px = draw_pager(v, cx, y);

    /* the name; the bar left of the buttons is held to drag */
    u8 nb[300];
    String8 name;
    String8 full = at_node != NONE ? display_name(v, at_node) : editor_id(v);
    text_fit(v, Font_Bold, fs, full, px - x - U(v, 20), &name, nb, sizeof(nb));
    g->text(g->ctx, Font_Bold, fs, x + U(v, 12), y + head * 0.66f, name, v->pal.ink, 0);
    hot_add(v, x, y, px - x - U(v, 4), head, Hot_EditorTitle, 0);
}

internal void draw_editor(View *v) {
    if (!v->editor.open)
        return;
    Gfx *g = v->g;
    /* a magnifier: it shows what is selected, wherever that is */
    if (v->sel.at != NONE && !editor_reads(v, v->sel.at))
        editor_aim(v, v->sel.at);
    /* the node it reads: its page count may have changed with the index */
    u32 at_node = Idx_Find(v->ix, editor_id(v));
    if (node_pages(v, at_node))
        v->editor.pager.pages = node_pages(v, at_node);

    f32 w, h;
    f32 head = U(v, EDITOR_HEAD);
    editor_size(v, &w, &h);
    /* dragged anywhere, but its title stays in the window */
    v->editor.x = Clamp(U(v, 40) - w, v->editor.x, v->W - U(v, 40));
    v->editor.y = Clamp(0, v->editor.y, v->H - head);
    f32 x = v->editor.x;
    f32 y = v->editor.y;
    /* its border says who has the keys: blue it does, red a value is being typed to write */
    Color border = v->pal.panel_line;
    if (v->editor.cell.typing)
        border = v->pal.removed;
    else if (v->editor.focused)
        border = v->pal.in;
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, CORNER), border);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), v->pal.panel);
    hot_add(v, x, y, w, h, Hot_EditorBody, 0);
    draw_editor_title(v, x, y, w, at_node);

    f32 top = y + head + U(v, 8);
    if (!v->editor.text.shown) {
        g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 14), top + U(v, 13), TR("reading\xe2\x80\xa6"), v->pal.dim, 0);
        return;
    }
    b32 foot = editor_has_foot(v);
    f32 bottom = y + h - U(v, 8) - (foot ? editor_line_h(v) + U(v, 8) : 0);
    g->clip(g->ctx, x, top - U(v, 4), w, bottom - top + (foot ? U(v, 4) : U(v, 8)));
    draw_editor_lines(v, x, w, top, bottom);
    g->unclip(g->ctx);
    if (foot)
        draw_editor_foot(v, x, w, bottom);
    /* Another page is coming, which the reader asked for: said, while the one
     * shown stays. Not when the page shown is only asked for again (at every
     * update of a map that changes by itself): the word would come and go
     * with each, and nothing the reader did is under way. */
    b32 turning = v->editor.pager.waiting && !v->editor.pager.again;
    if (turning)
        g->text(g->ctx, Font_Sans, U(v, 11), x + w - U(v, 80), y + h - U(v, 10), TR("reading\xe2\x80\xa6"), v->pal.dim,
                0);
}

/* ---- for scripts (state) ---- */

internal void editor_state(View *v, Out *o) {
    for (u32 k = 0; k < v->hot_count; k++)
        if (v->hot[k].kind == Hot_Unfold) {
            OutF(o, "unfold_at %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2), (int)(v->hot[k].y + v->hot[k].h / 2));
            break;
        }
    if (!v->editor.open)
        return;
    /* the cursor, what it is on, whether it has the keys, and the middle of the page's first letter */
    u32 cell = editor_cur_cell(v);
    String8 note = cell != NONE ? v->editor.text.page.cells[cell].note : Str8(0, 0);
    OutF(o, "pager %u %u\npager_at %d %d\n", v->editor.pager.pages, v->editor.pager.k, (int)v->editor.x,
         (int)v->editor.y);
    OutF(o, "pager_cursor %u %u\npager_note %.*s\npager_focused %d\n", v->editor.text.cur.line, v->editor.text.cur.col,
         (int)note.size, (char *)note.str, v->editor.focused);
    OutF(o, "pager_editing %d %.*s\n", v->editor.cell.typing, (int)v->editor.cell.value_len,
         (char *)v->editor.cell.value);
    OutF(o, "pager_text %d %d\n", (int)(v->editor.text.left + v->editor.text.advance / 2),
         (int)(v->editor.text.top + v->editor.text.line_h / 2));
    for (u32 k = 0; k < v->hot_count; k++)
        if (v->hot[k].kind == Hot_EditorLink) {
            OutF(o, "pager_link %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2), (int)(v->hot[k].y + v->hot[k].h / 2));
            break;
        }
}
