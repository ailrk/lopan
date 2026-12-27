/*
 * The editor's own search: / or Ctrl+F while it has the keys. Its box is in
 * the editor, over the text it looks through, and says so; the map's search
 * is the window's, at its top left. What is looked through is the page that
 * is here: where there are more, that is said, too.
 *
 * It lights what matches, goes from one to the next, and can leave only the
 * lines that have one (tx->rows, as where lines are wrapped). It stays from
 * page to page, tab to tab and box to box, and as a page is read again.
 *
 * A source that can look through all of a tab says so (its flag `find`,
 * docs/remote.md): then what it finds is shown in place of the tab's pages,
 * a page like any other, until the search is ended.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

internal String8 find_words(View *v) {
    return Str8(v->editor.find.words, v->editor.find.len);
}

/* is it looking for something in the page now */
internal b32 find_on(View *v) {
    return v->editor.find.open && v->editor.find.len > 0;
}

/* what the page shows is what the source found by these very words: it knows better than the letters do what matches */
internal b32 find_shows_all(View *v) {
    EditorFind *f = &v->editor.find;
    return f->all_len && Str8Match(Str8(f->all, f->all_len), find_words(v));
}

/* can the source be asked to look through all of the tab for them */
internal b32 find_can_all(View *v) {
    return find_on(v) && v->editor.tab.find && !v->editor.gone && !v->editor.nothing && !find_shows_all(v);
}

/* does `words` stand at byte `at`? Small letters find capitals, too, unless a capital was typed */
internal b32 words_at(String8 line, usize at, String8 words, b32 exact) {
    if (at + words.size > line.size)
        return b_false;
    for (usize i = 0; i < words.size; i++) {
        u8 c = line.str[at + i];
        if (!exact && c >= 'A' && c <= 'Z')
            c += 32;
        if (c != words.str[i])
            return b_false;
    }
    return b_true;
}

/* every match in the page, in order, onto the arena. How many */
internal u32 find_scan(Page const *page, String8 words, Arena *arena) {
    b32 exact = b_false;
    for (usize i = 0; i < words.size; i++)
        exact |= words.str[i] >= 'A' && words.str[i] <= 'Z';
    u32 n = 0;
    for (u32 l = 1; l <= page->lines; l++) {
        String8 line = Page_Line(page, l);
        for (usize b = 0; b + words.size <= line.size;) {
            if (!words_at(line, b, words, exact)) {
                b++;
                continue;
            }
            /* (aligned as it is: they lie behind one another, an array) */
            *(FindMatch *)ArenaPushAligned(arena, sizeof(FindMatch), _Alignof(FindMatch)) =
                (FindMatch){ l, (u32)b, (u32)(b + words.size) };
            n++;
            b += words.size;
        }
    }
    return n;
}

/* Only the lines with a match are left, and the headings over them: a table
 * keeps the names of its columns */
internal void find_leave_only(View *v) {
    EditorFind *f = &v->editor.find;
    EditorText *tx = &v->editor.text;
    Page *page = &tx->page;
    ArenaTemp t = ScratchGet(&f->arena, 1);
    u8 *keep = PushArray(t.arena, u8, page->lines + 2), *head = PushArray(t.arena, u8, page->lines + 2);
    for (u32 k = 0; k < page->paint_count; k++) {
        if (page->paints[k].cls == Paint_Heading && page->paints[k].col == 1 && page->paints[k].line <= page->lines)
            head[page->paints[k].line] = 1;
    }
    for (u32 k = 0; k < f->count; k++)
        keep[f->matches[k].line] = 1;
    u32 n = 0;
    b32 under = b_false; /* there is a match under the heading */
    for (u32 l = page->lines; l >= 1; l--) {
        if (head[l]) {
            keep[l] |= under;
            under = under && head[l - 1]; /* (several stand together) */
        } else if (keep[l]) {
            under = b_true;
        }
        n += keep[l];
    }
    tx->filtered = b_true;
    tx->rows = PushArrayNoZero(f->arena, PageRow, n + 1);
    tx->row_count = 0;
    tx->rows_widest = 0;
    for (u32 l = 1; l <= page->lines; l++) {
        if (!keep[l])
            continue;
        u32 size = (u32)Page_Line(page, l).size;
        tx->rows[tx->row_count++] = (PageRow){ .line = l, .to = size };
        tx->rows_widest = Max(tx->rows_widest, Page_PlaceAt(page, (PagePos){ l, size + 1 }));
    }
    if (!n)
        tx->rows = 0;
    ScratchRelease(t);
}

/* looked for anew: the words are others, or the page is */
internal void find_again(View *v) {
    EditorFind *f = &v->editor.find;
    EditorText *tx = &v->editor.text;
    if (f->arena)
        ArenaRelease(f->arena);
    f->arena = 0;
    f->matches = 0;
    f->count = 0;
    if (tx->filtered)
        tx->rows = 0;
    tx->filtered = b_false;
    if (!find_on(v) || !tx->shown)
        return;
    f->arena = ArenaAlloc(GB(4)); /* reserved, not used */
    f->matches = PushArrayNoZero(f->arena, FindMatch, 0);
    f->count = find_scan(&tx->page, find_words(v), f->arena);
    if (f->only && !find_shows_all(v))
        find_leave_only(v);
}

/* the first match on that line or after it */
internal u32 find_from_line(EditorFind *f, u32 line) {
    u32 lo = 0, hi = f->count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (f->matches[mid].line < line)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

/* the match the cursor is on, from 0: at its letter, or in its cell; NONE if it is on none */
internal u32 find_at(View *v) {
    EditorFind *f = &v->editor.find;
    EditorText *tx = &v->editor.text;
    u32 cell = editor_cur_cell(tx), from = tx->cur.col - 1, to = from + 1, in_cell = NONE;
    if (cell != NONE) {
        from = tx->page.cells[cell].col - 1;
        to = from + tx->page.cells[cell].len;
    }
    for (u32 k = find_from_line(f, tx->cur.line); k < f->count && f->matches[k].line == tx->cur.line; k++) {
        FindMatch *m = &f->matches[k];
        if (tx->cur.col > m->from && tx->cur.col <= m->to)
            return k;
        if (in_cell == NONE && m->from < to && m->to > from)
            in_cell = k;
    }
    return in_cell;
}

/* The cursor on a match, all of it in sight: the one after where it is (by
 * 1), the one before (-1), or the first at `from` or after it (0). Round at
 * the ends */
internal void find_go(View *v, PagePos from, i32 by) {
    EditorFind *f = &v->editor.find;
    EditorText *tx = &v->editor.text;
    if (!f->count || !tx->shown)
        return;
    u32 on = by ? find_at(v) : NONE;
    u32 to = 0;
    if (on != NONE) {
        to = (on + f->count + (u32)by) % f->count;
    } else {
        to = find_from_line(f, from.line);
        while (to < f->count && f->matches[to].line == from.line && f->matches[to].to < from.col)
            to++;
        to = by < 0 ? (to + f->count - 1) % f->count : to % f->count;
    }
    FindMatch m = f->matches[to];
    tx->sel.line = 0;
    editor_cursor_to(v, tx, (PagePos){ m.line, m.to });
    editor_show_cursor(v, tx);
    editor_cursor_to(v, tx, (PagePos){ m.line, m.from + 1 });
    editor_show_cursor(v, tx);
}

/* the cursor on a line that is left: where the reader was, or the nearest. True if it had to move */
internal b32 find_settle(View *v) {
    EditorText *tx = &v->editor.text;
    if (!tx->shown || !tx->filtered || !tx->rows || text_sees(tx, tx->cur.line))
        return b_false;
    u32 line = text_row(tx, text_row_of(tx, tx->cur)).line;
    u32 cell = Page_CellNear(&tx->page, line, tx->cur.col);
    editor_cursor_to(v, tx, (PagePos){ line, cell != NONE ? tx->page.cells[cell].col : 1 });
    return b_true;
}

/* other words: from where one began to look */
internal void find_changed(View *v) {
    find_again(v);
    EditorFind *f = &v->editor.find;
    /* a log is read from its end: with nothing after it, what is nearest is before it */
    b32 back = f->count && v->editor.tab.end && f->matches[f->count - 1].line < f->start.line;
    if (f->count)
        find_go(v, f->start, back ? -1 : 0);
    else
        editor_show_cursor(v, &v->editor.text);
}

/* The source asked for all it has of these words. Where the reader began to look is kept, to come back to */
internal void find_all(View *v) {
    EditorFind *f = &v->editor.find;
    EditorText *tx = &v->editor.text;
    if (!f->all_len) {
        u32 cell = tx->shown && f->start.line ? Page_CellAt(&tx->page, f->start) : NONE;
        String8 key = cell != NONE ? tx->page.cells[cell].key : Str8(0, 0);
        f->back_k = v->editor.pager.k;
        f->back = f->start;
        f->back_key_len = key.size <= sizeof(f->back_key) ? (u32)key.size : 0;
        MemCopy(f->back_key, key.str, f->back_key_len);
    }
    MemCopy(f->all, f->words, f->len);
    f->all_len = f->len;
    f->all_pages = v->editor.pager.pages = 1; /* till the answer says */
    pager_go(v, 1);
}

/* from what was found back to the tab's own page, and there to the cell or the line the reader was on */
internal void find_leave_all(View *v) {
    EditorFind *f = &v->editor.find;
    EditorText *tx = &v->editor.text;
    f->all_len = 0;
    v->editor.pager.pages = 0; /* (the tab says it again with the next frame) */
    pager_go(v, Max(1u, f->back_k));
    tx->want_at = f->back;
    tx->want_len = f->back_key_len;
    MemCopy(tx->want, f->back_key, f->back_key_len);
}

internal void find_open(View *v) {
    EditorFind *f = &v->editor.find;
    editor_value_drop(v);
    v->editor.focused = b_true;
    v->editor.panel.focused = v->editor.pager.typing = b_false;
    if (!f->open)
        f->len = 0;
    f->open = f->typing = b_true;
    f->start = v->editor.text.cur;
}

/* put away: all lines are there again, and the reader where they are */
internal void find_close(View *v) {
    v->editor.find.open = v->editor.find.typing = b_false;
    if (v->editor.find.all_len && !v->editor.gone) { /* (gone from the map: there is only what is here) */
        find_leave_all(v);
        return;
    }
    find_again(v);
    editor_show_cursor(v, &v->editor.text);
}

internal void find_only(View *v) {
    v->editor.find.only = !v->editor.find.only;
    find_again(v);
    find_settle(v);
    editor_show_cursor(v, &v->editor.text);
}

/* / or Ctrl+F when there is an editor to look in; false if there is none */
internal b32 editor_find_asked(View *v) {
    if (!v->editor.open || v->editor.nothing)
        return b_false;
    find_open(v);
    return b_true;
}

/* text typed, or pasted, while the box has the keys */
internal b32 editor_find_text(View *v, String8 s) {
    EditorFind *f = &v->editor.find;
    if (!v->editor.open || !v->editor.focused || !f->typing)
        return b_false;
    type_into(f->words, &f->len, sizeof(f->words), s);
    find_changed(v);
    return b_true;
}

/* A key while the box has them; false if it is not its own. The arrows go
 * into the text, and take the keys along: the search stays, / is the way back */
internal b32 find_key(View *v, u32 key, u32 mods) {
    EditorFind *f = &v->editor.find;
    b32 ctrl = (mods & VMod_Ctrl) != 0;
    switch (key) {
    case VKey_Escape:
        find_close(v);
        return b_true;
    case VKey_Enter:
        if (find_can_all(v) && (ctrl || !f->count)) {
            find_all(v);
            return b_true;
        }
        find_go(v, v->editor.text.cur, (mods & VMod_Shift) ? -1 : 1);
        f->start = v->editor.text.cur;
        return b_true;
    case VKey_Backspace:
        text_back(f->words, &f->len, ctrl);
        find_changed(v);
        return b_true;
    case 'v':
        if (!ctrl)
            return b_false;
        ask(v, VCmd_Paste);
        return b_true;
    case 'f': /* asked for where one is: all of it is typed anew */
        if (!ctrl)
            return b_false;
        f->len = 0;
        find_changed(v);
        return b_true;
    case VKey_Up:
    case VKey_Down:
    case VKey_Left:
    case VKey_Right:
    case VKey_Home:
    case VKey_End:
        f->typing = b_false;
        return b_false;
    default:
        return b_false;
    }
}

/* ---- drawing ---- */

/* which match of how many; and where there are more pages than the one that was looked through, that */
internal String8 find_count_said(View *v, char *buf, usize cap) {
    EditorFind *f = &v->editor.find;
    u32 pages = v->editor.pager.pages, at = find_at(v);
    int n = 0;
    if (!f->len || !v->editor.text.shown)
        return Str8(0, 0);
    b32 all = find_shows_all(v);
    if (all && v->editor.pager.waiting && !v->editor.pager.again)
        return TR("looking through all\xe2\x80\xa6");
    if (all)
        return TR("looked through all");
    if (pages > 1 && !f->count)
        n = snprintf(buf, cap, "%s", TRF("none on this page"));
    else if (pages > 1 && at == NONE)
        n = snprintf(buf, cap, TRF("%u on this page"), f->count);
    else if (pages > 1)
        n = snprintf(buf, cap, TRF("%u of %u on this page"), at + 1, f->count);
    else if (!f->count)
        n = snprintf(buf, cap, "%s", TRF("none"));
    else if (at == NONE)
        n = snprintf(buf, cap, TRF("%u found"), f->count);
    else
        n = snprintf(buf, cap, TRF("%u of %u"), at + 1, f->count);
    return Str8(buf, Min((usize)n, cap - 1));
}

/* The row over the text: what is looked through, the words, which match of
 * how many, the way to the others, the switch, and the way out */
internal void draw_find(View *v, f32 x, f32 y, f32 w) {
    EditorFind *f = &v->editor.find;
    Gfx *g = v->g;
    f32 h = U(v, EDITOR_FIND), fs = U(v, 12.5f), base = y + h * 0.66f, pad = U(v, 10);
    g->rect(g->ctx, x, y, w, h, Fade(v->pal.in, 0.07f));
    g->rect(g->ctx, x, y + h - 1, w, 1, v->pal.panel_line);

    /* from the right: out, the switch, the two steps, the count */
    f32 right = x + w - U(v, 8), bw = U(v, 22);
    right -= bw;
    if (mouse_in(v, right, y, bw, h))
        g->rect(g->ctx, right, y, bw, h, v->pal.hover);
    g->text(g->ctx, Font_Sans, U(v, 14), right + U(v, 7), base, Str8Lit("\xc3\x97"), v->pal.dim, 0);
    hot_add(v, right, y, bw, h, Hot_FindClose, 0);

    String8 only = TR("only matching lines");
    f32 only_w = g->text_width(g->ctx, Font_Sans, fs, only), bs = U(v, 12);
    b32 worded = w >= U(v, 380) + only_w; /* (beside it the count, and enough of a box to type in) */
    if (!worded)
        only_w = 0; /* the box alone, its words in a tip */
    f32 sw = bs + (only_w > 0 ? U(v, 6) + only_w : 0) + pad;
    right -= sw;
    f32 by = y + (h - bs) / 2;
    if (mouse_in(v, right - U(v, 5), y, sw, h))
        g->rect(g->ctx, right - U(v, 5), y, sw, h, v->pal.hover);
    if (!worded && mouse_in(v, right - U(v, 5), y, sw, h))
        tip_ask(v, x, w, y, h, only);
    Gfx_Round(g, right, by, bs, bs, U(v, CORNER), f->only ? v->pal.turn : v->pal.dim);
    if (!f->only)
        Gfx_Round(g, right + 1.5f, by + 1.5f, bs - 3, bs - 3, 0, v->pal.panel);
    if (only_w > 0)
        g->text(g->ctx, Font_Sans, fs, right + bs + U(v, 6), base, only, v->pal.ink, 0);
    hot_add(v, right - U(v, 5), y, sw, h, Hot_FindOnly, 0);
    right -= pad;

    for (u32 k = 2; k-- > 0;) {
        right -= bw;
        b32 can = f->count > 0;
        if (can && mouse_in(v, right, y, bw, h))
            g->rect(g->ctx, right, y, bw, h, v->pal.hover);
        g->text(g->ctx, Font_Bold, U(v, 14), right + U(v, 7), base,
                k ? Str8Lit("\xe2\x80\xba") : Str8Lit("\xe2\x80\xb9"), can ? v->pal.ink : v->pal.panel_line, 0);
        hot_add(v, right, y, bw, h, Hot_FindStep, k);
    }
    char buf[120];
    String8 said = find_count_said(v, buf, sizeof(buf));
    f32 said_w = g->text_width(g->ctx, Font_Sans, fs, said);
    right -= said_w + pad;
    g->text(g->ctx, Font_Sans, fs, right, base, said,
            f->count || !f->len || find_shows_all(v) ? v->pal.dim : v->pal.removed, 0);
    right -= pad;
    if (find_can_all(v) && v->editor.text.shown) {
        String8 offer = f->count ? TR("look through all") : TR("Enter: look through all");
        f32 offer_w = g->text_width(g->ctx, Font_Sans, fs, offer);
        if (right - offer_w < x + U(v, 150)) { /* narrow: enough of a box to type in is left */
            offer = TR("all");
            offer_w = g->text_width(g->ctx, Font_Sans, fs, offer);
        }
        right -= offer_w;
        if (mouse_in(v, right - U(v, 5), y, offer_w + pad, h)) {
            g->rect(g->ctx, right - U(v, 5), y, offer_w + pad, h, v->pal.hover);
            tip_ask(v, x, w, y, h, f->count ? TR("look through all (Ctrl+Enter)") : TR("Enter: look through all"));
        }
        g->text(g->ctx, Font_Sans, fs, right, base, offer, v->pal.in, 0);
        hot_add(v, right - U(v, 5), y, offer_w + pad, h, Hot_FindAll, 0);
        right -= pad;
    }

    /* from the left: what is looked through, and the box in what is left */
    f32 left = x + U(v, 14);
    char what[180];
    String8 tab = editor_tab(v);
    int n = tab.size ? snprintf(what, sizeof(what), TRF("find in %.*s"), Str8Expand(tab))
                     : snprintf(what, sizeof(what), "%s", TRF("find in this text"));
    String8 label = Str8(what, Min((usize)n, sizeof(what) - 1));
    f32 label_w = g->text_width(g->ctx, Font_Sans, fs, label);
    b32 beside = left + label_w + U(v, 110) < right;
    if (beside) {
        g->text(g->ctx, Font_Sans, fs, left, base, label, v->pal.dim, 0);
        left += label_w + U(v, 8);
    }
    f32 box = Max(U(v, 40), right - left), bh = h - U(v, 8), byy = y + U(v, 4);
    Gfx_Round(g, left - 1, byy - 1, box + 2, bh + 2, U(v, CORNER),
              f->typing && v->editor.focused ? v->pal.in : v->pal.panel_line);
    Gfx_Round(g, left, byy, box, bh, U(v, CORNER), v->pal.panel);
    hot_add(v, left, y, box, h, Hot_FindBox, 0);
    String8 words = find_words(v);
    f32 room = box - U(v, 14);
    if (!beside && !words.size) { /* no room beside the box: in it, until something is typed */
        u8 cut[200];
        String8 shown;
        text_fit(v, Font_Sans, fs, label, room, &shown, cut, sizeof(cut));
        g->text(g->ctx, Font_Sans, fs, left + U(v, 8), base, shown, v->pal.dim, 0);
    }
    while (words.size && g->text_width(g->ctx, Font_Mono, fs, words) > room) { /* its end is what is being typed */
        words = Str8Skip(words, 1);
        while (words.size && (words.str[0] & 0xc0) == 0x80)
            words = Str8Skip(words, 1);
    }
    g->text(g->ctx, Font_Mono, fs, left + U(v, 6), base, words, v->pal.ink, 0);
    if (f->typing && v->editor.focused)
        g->rect(g->ctx, left + U(v, 6) + g->text_width(g->ctx, Font_Mono, fs, words) + 1, byy + U(v, 4), U(v, 1.5f),
                bh - U(v, 8), v->pal.in);
}

/* on a line of the page: what matches, the one the cursor is on more */
internal void draw_find_marks(View *v, LineDraw const *d, u32 line) {
    EditorFind *f = &v->editor.find;
    u32 k = find_from_line(f, line);
    if (k == f->count || f->matches[k].line != line)
        return;
    u32 at = find_at(v);
    for (; k < f->count && f->matches[k].line == line; k++) {
        FindMatch *m = &f->matches[k];
        line_mark(v->g, d, m->from, m->to, Fade(v->pal.change[Change_Written], k == at ? 0.75f : 0.32f));
    }
}
