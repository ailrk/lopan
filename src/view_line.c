/*
 * A box that text is typed into: its cursor, what is picked out, the keys that
 * move and change it, taking back, and its lines. All boxes are this one; whose
 * text it is, where it is drawn and what Enter does is theirs (a TextBox says).
 *
 * A place in the text is a byte, always at the beginning of a character or at
 * the text's end. Whoever sets the text without these functions need not say
 * so: another length than the one last seen begins anew, the cursor at the end.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- characters and words ---- */

/* it stands on the letter before it: an accent of its own, the sign that joins two, a variant */
internal b32 joins_before(u32 cp) {
    return (cp >= 0x300 && cp < 0x370) || cp == 0x200d || (cp >= 0xfe00 && cp < 0xfe10) ||
           (cp >= 0x1f3fb && cp < 0x1f400);
}

internal u32 text_next(String8 s, u32 at) {
    usize len;
    if (at >= s.size)
        return (u32)s.size;
    b32 joined;
    do {
        joined = utf8_at(s, at, &len) == 0x200d;
        at += (u32)len;
    } while (at < s.size && (joined || joins_before(utf8_at(s, at, &len))));
    return at;
}

internal u32 text_prev(String8 s, u32 at) {
    /* (from far enough before it: where a character begins is known by going on from one before) */
    u32 from = at > 64 ? at - 64 : 0, prev = from;
    while (from && from < at && (s.str[from] & 0xc0) == 0x80)
        from++;
    for (prev = from; from < at; from = text_next(s, from))
        prev = from;
    return prev;
}

internal b32 text_in_word(String8 s, u32 at) {
    return at < s.size && (md_word(s.str[at]) || s.str[at] == '_');
}

/* over what stands between words, then over the word */
internal u32 text_word_next(String8 s, u32 at) {
    while (at < s.size && !text_in_word(s, at))
        at = text_next(s, at);
    while (at < s.size && text_in_word(s, at))
        at = text_next(s, at);
    return at;
}

internal u32 text_word_prev(String8 s, u32 at) {
    while (at && !text_in_word(s, text_prev(s, at)))
        at = text_prev(s, at);
    while (at && text_in_word(s, text_prev(s, at)))
        at = text_prev(s, at);
    return at;
}

/* ---- the boxes there are ---- */

internal TextBox query_box(View *v) {
    return (TextBox){ v->query, &v->query_len, sizeof(v->query), &v->query_caret, .font = Font_Sans };
}
internal TextBox list_box(View *v) {
    return (TextBox){ v->list_query, &v->list_len, sizeof(v->list_query), &v->list_caret, .font = Font_Sans };
}
internal TextBox find_box(View *v) {
    EditorFind *f = &v->editor.find;
    return (TextBox){ f->words, &f->len, sizeof(f->words), &f->caret, .font = Font_Mono };
}
internal TextBox value_box(View *v) {
    EditorCell *e = &v->editor.cell;
    return (TextBox){ e->value, &e->value_len, sizeof(e->value), &e->caret, .font = Font_Mono };
}
internal TextBox chat_box(View *v) {
    Chat *c = &v->talk->chat;
    return (TextBox){ c->text, &c->text_len, sizeof(c->text), &c->caret, .many_lines = b_true, .font = Font_Sans };
}

/* the one that is typed into now; false: none is */
internal b32 box_with_keys(View *v, TextBox *b) {
    b32 editor = v->editor.open && v->editor.focused;
    if (v->searching)
        *b = query_box(v);
    else if (v->pins_open || v->hist_open)
        *b = list_box(v);
    else if (v->talk->chat.typing)
        *b = chat_box(v);
    else if (editor && v->editor.cell.typing)
        *b = value_box(v);
    else if (editor && v->editor.find.typing)
        *b = find_box(v);
    else
        return b_false;
    return b_true;
}

/* ---- the text and its cursor ---- */

internal String8 box_text(TextBox const *b) {
    return Str8(b->text, *b->len);
}

/* nothing can be taken back any more */
internal void box_forget(TextBox *b) {
    Caret *c = b->c;
    c->steps = c->done = 0;
    c->run = b_false;
    if (c->arena)
        ArenaClear(c->arena);
}

/* the text is another's: the cursor stands at its end */
internal void box_anew(TextBox *b) {
    Caret *c = b->c;
    box_forget(b);
    c->at = c->from = c->len = *b->len;
    c->tail = c->keeps_x = c->drag = b_false;
    c->top = 0;
    c->edits++;
}

internal void box_sync(TextBox *b) {
    if (b->c->len != *b->len)
        box_anew(b);
}

internal void box_free(Caret *c) {
    if (c->arena)
        ArenaRelease(c->arena);
    if (c->rows_arena)
        ArenaRelease(c->rows_arena);
    MemZero(c, sizeof(*c));
}

internal u32 box_first(Caret const *c) {
    return Min(c->at, c->from);
}
internal u32 box_last(Caret const *c) {
    return Max(c->at, c->from);
}
internal String8 box_picked(TextBox const *b) {
    return Str8Substr(box_text(b), box_first(b->c), box_last(b->c));
}

/* the cursor to a place; `picks`: what is between there and where the picking began is picked out */
internal void box_go(View *v, TextBox *b, u32 at, b32 picks) {
    Caret *c = b->c;
    c->at = at;
    if (!picks)
        c->from = at;
    c->tail = c->keeps_x = c->run = b_false;
    c->moved = v->now;
}

/* in place of `from` up to `to`: this. (There is room: box_put has seen to that) */
internal void box_splice(TextBox *b, u32 from, u32 to, String8 in) {
    MemMove(b->text + from + in.size, b->text + to, *b->len - to);
    MemCopy(b->text + from, in.str, in.size);
    *b->len += (u32)in.size - (to - from);
    b->c->len = *b->len;
    b->c->edits++;
}

/* `more` behind a text that is kept; in place, if nothing was kept since */
internal String8 box_longer(Arena *arena, String8 s, String8 more) {
    if (s.str + s.size != arena->base + ArenaPos(arena))
        return Str8Cat2(arena, s, more);
    MemCopy(PushArrayNoZero(arena, u8, more.size), more.str, more.size);
    return Str8(s.str, s.size + more.size);
}

/* A change, which can be taken back. `runs`: it goes on with the one before, if that was of its kind and ended here: what
 * is typed, or rubbed out, in one go is one step */
internal void box_change(View *v, TextBox *b, u32 from, u32 to, String8 in, b32 runs) {
    Caret *c = b->c;
    if (!c->arena)
        c->arena = ArenaAlloc(GB(1));
    if (ArenaPos(c->arena) > MB(16))
        box_forget(b);
    String8 out = Str8Substr(box_text(b), from, to);
    BoxStep *last = c->run && runs && c->done ? &c->step[c->done - 1] : 0;
    if (last && last->in.size + last->out.size > KB(1))
        last = 0;
    c->steps = c->done; /* what was taken back before is gone */
    if (last && in.size && !out.size && last->at + last->in.size == from) {
        last->in = box_longer(c->arena, last->in, in);
    } else if (last && !in.size && !last->in.size && to == last->at) {
        last->out = Str8Cat2(c->arena, out, last->out);
        last->at = from;
    } else if (last && !in.size && !last->in.size && from == last->at) {
        last->out = box_longer(c->arena, last->out, out);
    } else {
        if (c->done == BOX_STEPS) {
            MemMove(c->step, c->step + 1, sizeof(c->step[0]) * (BOX_STEPS - 1));
            c->done--;
        }
        c->step[c->done++] = (BoxStep){
            .at = from, .out = Str8Copy(c->arena, out), .in = Str8Copy(c->arena, in), .cur = c->at, .from = c->from
        };
        c->steps = c->done;
    }
    box_splice(b, from, to, in);
    box_go(v, b, from + (u32)in.size, b_false);
    c->run = runs;
}

/* what is written, in place of what is picked out; false, and nothing is changed: there is no room for it */
internal b32 box_put(View *v, TextBox *b, String8 s, b32 typed) {
    box_sync(b);
    Caret *c = b->c;
    u32 from = box_first(c), to = box_last(c);
    if (s.size > b->room - (*b->len - (to - from)))
        return b_false;
    if (s.size || to > from)
        box_change(v, b, from, to, s, typed && from == to);
    return b_true;
}

/* one step back, or on again */
internal b32 box_undo(View *v, TextBox *b, b32 again) {
    Caret *c = b->c;
    if (again ? c->done == c->steps : !c->done)
        return b_false;
    BoxStep s = c->step[again ? c->done : c->done - 1];
    String8 there = again ? s.out : s.in, then = again ? s.in : s.out;
    if (!Str8Match(Str8Substr(box_text(b), Min(s.at, *b->len), Min(s.at + there.size, *b->len)), there)) {
        box_forget(b); /* (it isn't the text that this was done to) */
        return b_false;
    }
    box_splice(b, s.at, s.at + (u32)there.size, then);
    c->done += again ? 1 : -1;
    box_go(v, b, again ? s.at + (u32)then.size : s.cur, b_false);
    if (!again)
        c->from = s.from;
    return b_true;
}

/* ---- its lines ---- */

/* where each begins and ends as it is drawn in `w`; kept until the text or the width is another */
internal BoxRow *box_rows(View *v, TextBox *b, f32 fs, f32 w, u32 *count) {
    box_sync(b);
    Caret *c = b->c;
    if (c->rows && c->rows_edits == c->edits && c->rows_w == w && c->rows_fs == fs) {
        *count = c->row_count;
        return c->rows;
    }
    if (!c->rows_arena)
        c->rows_arena = ArenaAlloc(GB(1));
    ArenaClear(c->rows_arena);
    String8 s = box_text(b);
    BoxRow *rows = PushArrayNoZero(c->rows_arena, BoxRow, s.size + 2); /* (a line has a character, or ends one) */
    u8 *style = PushArray(c->rows_arena, u8, s.size + 1);
    u32 n = 0;
    if (!b->many_lines)
        rows[n++] = (BoxRow){ 0, (u32)s.size };
    for (usize at = 0; b->many_lines;) {
        usize end = at;
        while (end < s.size && s.str[end] != '\n')
            end++;
        do {
            usize next, stop = md_line_end(v, fs, s, style, at, end, w, &next);
            rows[n++] = (BoxRow){ (u32)at, (u32)stop };
            at = next;
        } while (at < end);
        if (end >= s.size)
            break;
        at = end + 1;
    }
    c->rows = rows;
    c->rows_edits = c->edits;
    c->rows_w = w;
    c->rows_fs = fs;
    c->row_count = n;
    *count = n;
    return rows;
}

/* how wide a piece of it is */
internal f32 box_width(View *v, TextBox const *b, String8 s) {
    return b->adv > 0 ? (f32)text_places(s) * b->adv : v->g->text_width(v->g->ctx, b->font, b->c->rows_fs, s);
}

/* the row a place stands on: where a word was broken, the end of one is the beginning of the next (`tail`: the end is meant) */
internal u32 box_row_of(BoxRow const *rows, u32 count, u32 at, b32 tail) {
    u32 k = 0;
    while (k + 1 < count && rows[k + 1].at <= at)
        k++;
    return tail && k && rows[k].at == at && rows[k - 1].end == at ? k - 1 : k;
}

internal f32 box_x(View *v, TextBox const *b, BoxRow row, u32 at) {
    return box_width(v, b, Str8Substr(box_text(b), row.at, Clamp(row.at, at, row.end)));
}

/* the place on a row nearest to x */
internal u32 box_at_x(View *v, TextBox const *b, BoxRow row, f32 x) {
    String8 s = box_text(b);
    f32 left = 0;
    for (u32 at = row.at; at < row.end;) {
        u32 next = Min(text_next(s, at), row.end);
        f32 right = box_x(v, b, row, next);
        if (x < (left + right) / 2)
            return at;
        left = right;
        at = next;
    }
    return row.end;
}

/* a row up or down, as far to the right as when that began; before the first is its beginning, after the last its end */
internal void box_updown(View *v, TextBox *b, i32 way, b32 picks) {
    Caret *c = b->c;
    if (!c->rows)
        return;
    u32 n;
    BoxRow *rows = box_rows(v, b, c->rows_fs, c->rows_w, &n);
    u32 k = box_row_of(rows, n, c->at, c->tail);
    f32 x = c->keeps_x ? c->x : box_x(v, b, rows[k], c->at);
    if (way < 0 ? !k : k + 1 == n) {
        box_go(v, b, way < 0 ? 0 : *b->len, picks);
        return;
    }
    k += way;
    box_go(v, b, box_at_x(v, b, rows[k], x), picks);
    c->tail = c->at == rows[k].end;
    c->x = x;
    c->keeps_x = b_true;
}

/* the ends of the row the cursor is on; without rows, of the text */
internal void box_row_end(View *v, TextBox *b, b32 last, b32 picks) {
    Caret *c = b->c;
    u32 n = 0, at = last ? *b->len : 0;
    if (b->many_lines && c->rows) {
        BoxRow *rows = box_rows(v, b, c->rows_fs, c->rows_w, &n), row = rows[box_row_of(rows, n, c->at, c->tail)];
        at = last ? row.end : row.at;
    }
    box_go(v, b, at, picks);
    c->tail = last;
}

/* ---- keys ---- */

/* On a Mac the keys are others: Option goes by words, Command to a line's ends and the text's, and rubs out to the line's
 * beginning. Said here in the words of the others' (cmd: it is held; it stands in mods as Ctrl) */
void View_MacKey(u32 *key, u32 *mods, b32 cmd) {
    b32 across = *key == VKey_Left || *key == VKey_Right, rubs = *key == VKey_Backspace || *key == VKey_Delete;
    if (cmd && across) {
        *key = *key == VKey_Left ? VKey_Home : VKey_End;
        *mods &= ~(u32)VMod_Ctrl;
    } else if (cmd && (*key == VKey_Up || *key == VKey_Down)) {
        *key = *key == VKey_Up ? VKey_Home : VKey_End;
    } else if (cmd && *key == VKey_Backspace) {
        *mods |= VMod_Alt;
    } else if ((*mods & VMod_Alt) && (across || rubs)) {
        *mods = (*mods & ~(u32)VMod_Alt) | VMod_Ctrl;
    }
}

/* Backspace and Delete: what is picked out; else a character, with Ctrl a word, with Ctrl and Alt to the line's beginning */
internal BoxDid box_rub(View *v, TextBox *b, b32 back, u32 mods) {
    Caret *c = b->c;
    String8 s = box_text(b);
    b32 ctrl = (mods & VMod_Ctrl) != 0, picked = c->at != c->from;
    u32 from = box_first(c), to = box_last(c);
    if (!picked && back && ctrl && (mods & VMod_Alt)) {
        box_row_end(v, b, b_false, b_true);
        from = c->at;
        c->at = c->from = to;
        if (from == to) /* at its beginning already: what is before that */
            from = text_prev(s, to);
    } else if (!picked && back) {
        from = ctrl ? text_word_prev(s, from) : text_prev(s, from);
    } else if (!picked) {
        to = ctrl ? text_word_next(s, to) : text_next(s, to);
    }
    if (from == to)
        return Box_Its;
    box_change(v, b, from, to, Str8(0, 0), !picked);
    return Box_Changed;
}

internal BoxDid box_letter(View *v, TextBox *b, u32 key, u32 mods) {
    Caret *c = b->c;
    switch (key) {
    case 'a':
        box_go(v, b, *b->len, b_false);
        c->from = 0;
        return Box_Its;
    case 'c':
    case 'x':
        if (c->at == c->from)
            return Box_Not;
        command(v, VCmd_Copy, Str8(0, 0), 0, box_picked(b));
        return key == 'x' ? box_rub(v, b, b_true, 0) : Box_Its;
    case 'v':
        ask(v, VCmd_Paste);
        return Box_Its;
    case 'z':
    case 'y':
        return box_undo(v, b, key == 'y' || (mods & VMod_Shift)) ? Box_Changed : Box_Its;
    default:
        return Box_Not;
    }
}

/* A key while a box has them. Up and Down are its own only if it has lines; Enter and Esc never */
internal BoxDid box_key(View *v, TextBox *b, u32 key, u32 mods) {
    box_sync(b);
    Caret *c = b->c;
    String8 s = box_text(b);
    b32 ctrl = (mods & VMod_Ctrl) != 0, picks = (mods & VMod_Shift) != 0;
    switch (key) {
    case VKey_Left:
        if (c->at != c->from && !picks && !ctrl)
            box_go(v, b, box_first(c), b_false);
        else
            box_go(v, b, ctrl ? text_word_prev(s, c->at) : text_prev(s, c->at), picks);
        return Box_Its;
    case VKey_Right:
        if (c->at != c->from && !picks && !ctrl)
            box_go(v, b, box_last(c), b_false);
        else
            box_go(v, b, ctrl ? text_word_next(s, c->at) : text_next(s, c->at), picks);
        return Box_Its;
    case VKey_Home:
    case VKey_End:
        if (ctrl)
            box_go(v, b, key == VKey_Home ? 0 : *b->len, picks);
        else
            box_row_end(v, b, key == VKey_End, picks);
        return Box_Its;
    case VKey_Up:
    case VKey_Down:
        if (!b->many_lines)
            return Box_Not;
        box_updown(v, b, key == VKey_Up ? -1 : 1, picks);
        return Box_Its;
    case VKey_Backspace:
    case VKey_Delete:
        return box_rub(v, b, key == VKey_Backspace, mods);
    default:
        return ctrl ? box_letter(v, b, key, mods) : Box_Not;
    }
}

/* ---- the mouse, and drawing ---- */

/* where the pointer is, in the box as it was drawn last */
internal u32 box_under(View *v, TextBox *b, f32 x, f32 y, b32 *tail) {
    Caret *c = b->c;
    u32 n;
    BoxRow *rows = box_rows(v, b, c->rows_fs, c->rows_w, &n);
    i32 k = (i32)c->top + (i32)floorf((y - c->draw_y) / Max(1, c->draw_lh));
    k = b->many_lines ? Clamp(0, k, (i32)n - 1) : 0;
    u32 at = box_at_x(v, b, rows[k], x - c->draw_x);
    *tail = at == rows[k].end;
    return at;
}

/* pressed: the cursor there; twice, its word, three times, its line. Held, it picks out (box_drag) */
internal void box_press(View *v, TextBox *b, f32 x, f32 y, u32 clicks, b32 picks) {
    Caret *c = b->c;
    box_sync(b);
    if (!c->rows)
        return;
    String8 s = box_text(b);
    b32 tail;
    u32 at = box_under(v, b, x, y, &tail);
    box_go(v, b, at, picks);
    c->tail = tail;
    c->drag = clicks < 2;
    if (clicks == 2) {
        b32 word = text_in_word(s, at) || (at && text_in_word(s, text_prev(s, at)));
        u32 from = at, to = at;
        while (word && from && text_in_word(s, text_prev(s, from)))
            from = text_prev(s, from);
        while (word && text_in_word(s, to))
            to = text_next(s, to);
        box_go(v, b, word ? to : text_next(s, at), b_false);
        c->from = from;
    } else if (clicks > 2) {
        u32 from = at, to = at;
        while (from && s.str[from - 1] != '\n')
            from--;
        while (to < s.size && s.str[to] != '\n')
            to++;
        box_go(v, b, to, b_false);
        c->from = from;
    }
}

internal b32 box_drag(View *v, TextBox *b, f32 x, f32 y) {
    if (!b->c->drag)
        return b_false;
    b32 tail;
    box_sync(b);
    if (!b->c->drag || !b->c->rows)
        return b_false;
    u32 at = box_under(v, b, x, y, &tail);
    box_go(v, b, at, b_true);
    b->c->tail = tail;
    return b_true;
}

/* the first of the `most` rows that are drawn: so that the cursor is on one of them */
internal void box_scroll(Caret *c, BoxRow const *rows, u32 count, u32 most) {
    u32 k = box_row_of(rows, count, c->at, c->tail);
    c->top = Clamp(k + 1 > most ? k + 1 - most : 0, c->top, k);
    c->top = Min(c->top, count > most ? count - most : 0);
}

/* it goes on and off; while it moves it is there */
internal b32 caret_lit(View *v, Caret const *c) {
    return blink_on(v) || v->now - c->moved < BLINK_ON;
}

/* One line in `room`, from x, its box from y and h high: as much of it as there is room for, the cursor in it, and what is
 * picked out. Where the cursor stands: whose box it is draws that */
internal f32 box_draw_line(View *v, TextBox *b, f32 fs, f32 x, f32 y, f32 h, f32 base, f32 room, Color ink) {
    Gfx *g = v->g;
    Caret *c = b->c;
    u32 n;
    box_rows(v, b, fs, 0, &n);
    String8 s = box_text(b);
    /* `top` is the first letter in sight: no further on than the cursor, and none left out that there is room for */
    u32 from = Min(c->top, c->at);
    while (from < c->at && box_width(v, b, Str8Substr(s, from, c->at)) > room)
        from = text_next(s, from);
    while (from && box_width(v, b, Str8Skip(s, text_prev(s, from))) <= room)
        from = text_prev(s, from);
    u32 to = c->at;
    for (f32 used = box_width(v, b, Str8Substr(s, from, to)); to < s.size;) {
        u32 next = text_next(s, to);
        used += box_width(v, b, Str8Substr(s, to, next));
        if (used > room)
            break;
        to = next;
    }
    c->top = from;
    u32 first = Clamp(from, box_first(c), to), last = Clamp(from, box_last(c), to);
    if (first < last) {
        f32 left = box_width(v, b, Str8Substr(s, from, first)), w = box_width(v, b, Str8Substr(s, first, last));
        g->rect(g->ctx, x + left, y, w, h, Fade(v->pal.in, 0.22f));
    }
    g->text(g->ctx, b->font, fs, x, base, Str8Substr(s, from, to), ink, b->adv);
    f32 cursor = box_width(v, b, Str8Substr(s, from, c->at));
    c->draw_x = x - box_width(v, b, Str8Prefix(s, from));
    c->draw_y = y;
    c->draw_lh = h;
    v->caret = (CaretPlace){ b_true, x, y, room, h, cursor, c->moved };
    return x + cursor;
}

/* `most` rows of it, each lh high, the first at y: what is picked out, the words, and while it has the keys the cursor */
internal void box_draw(View *v, TextBox *b, f32 fs, f32 x, f32 y, f32 w, f32 lh, u32 most, b32 keys) {
    Gfx *g = v->g;
    Caret *c = b->c;
    u32 n;
    BoxRow *rows = box_rows(v, b, fs, w, &n);
    box_scroll(c, rows, n, most);
    c->draw_x = x;
    c->draw_y = y;
    c->draw_lh = lh;
    String8 s = box_text(b);
    u32 first = box_first(c), last = box_last(c), cur = box_row_of(rows, n, c->at, c->tail);
    for (u32 k = c->top; k < n && k < c->top + most; k++) {
        BoxRow row = rows[k];
        f32 ry = y + lh * (f32)(k - c->top);
        if (first < last && first <= row.end && last > row.at) {
            f32 from = box_x(v, b, row, first), to = box_x(v, b, row, last);
            b32 on = last > row.end && row.end < s.size && s.str[row.end] == '\n'; /* its end, too */
            g->rect(g->ctx, x + from, ry, to - from + (on ? U(v, 4) : 0), lh, Fade(v->pal.in, keys ? 0.22f : 0.12f));
        }
        g->text(g->ctx, Font_Sans, fs, x, ry + lh * 0.78f, Str8Substr(s, row.at, row.end),
                keys ? v->pal.ink : v->pal.dim, 0);
        if (keys && k == cur) {
            f32 cx = x + (s.size ? box_x(v, b, row, c->at) - U(v, 0.75f)
                                 : -U(v, 2.5f)); /* (empty: before what stands there pale) */
            v->caret = (CaretPlace){ b_true, x, ry, w, lh, cx - x, c->moved };
            if (caret_lit(v, c))
                g->rect(g->ctx, cx, ry + U(v, 1), Max(2.0f, U(v, 1.5f)), lh - U(v, 1), v->pal.ink);
        }
    }
}

/* where the cursor of the box that has the keys was drawn: there an input method opens. False: none has them */
b32 View_CaretAt(View *v, f32 *x, f32 *y, f32 *w, f32 *h, f32 *cursor) {
    *x = v->caret.x, *y = v->caret.y, *w = v->caret.w, *h = v->caret.h, *cursor = v->caret.cursor;
    return v->caret.shown;
}
