/*
 * Paused (space): the notes that say so for as long as it lasts, and, where the source can hold what it shows (a program), whether
 * that stands still, too. Part of view.c.
 *
 * Others may be waiting for a program that ran before it was looked at. So the user is told that before the first time, once for
 * each map they open; until they click, the pause is the view's alone. Space goes on, whatever is asked. No key holds it.
 */

internal b32 is_halted(View *v) {
    return Str8Match(Str8(v->halt_said, v->halt_said_len), Str8Lit("halted"));
}

/* at most so many bytes, not ending inside a letter */
internal String8 cut_whole(String8 s, usize most) {
    usize n = Min(s.size, most);
    while (n < s.size && n && (s.str[n] & 0xc0) == 0x80)
        n--;
    return Str8Prefix(s, n);
}

internal void halt_said_none(View *v) {
    v->halt_said_len = v->halt_why_len = 0;
    v->halt_asks = b_false;
}

internal void pause_turned(View *v) {
    v->paused = !v->paused;
    b32 holds = v->halts == Halt_Yes || (v->halts == Halt_Ask && v->halt_allowed);
    v->halt_leaves = !v->paused && is_halted(v);
    v->halt_ends = !v->paused && (v->halt_said_len ? is_halted(v) : holds); /* (not when it was said to run on) */
    halt_said_none(v);
    v->halt_asks = v->paused && v->halts == Halt_Ask && !v->halt_answered;
    command(v, VCmd_Pause, Str8(0, 0), !v->paused ? 0 : holds ? 2 : 1, Str8(0, 0));
}

void View_SetHalts(View *v, HaltMay may) {
    if (v->halts != may)
        v->halt_answered = v->halt_allowed = b_false; /* (the setting was changed: a `no` can be thought over so) */
    v->halts = may;
    if (may != Halt_Ask)
        v->halt_asks = b_false;
}

b32 View_SetHalted(View *v, String8 said, String8 why, String8 place, b32 leaving) {
    b32 leaves = leaving && !v->paused, changed = v->halt_leaves != leaves;
    v->halt_leaves = leaves;
    /* (space was pressed, and the source not told yet: this is still of the pause before, if that held it) */
    b32 lets_go = !v->paused && v->halt_ends && command_waits(v, VCmd_Pause);
    b32 by_itself = !v->paused && !leaving && !lets_go && Str8Match(said, Str8Lit("halted"));
    if (by_itself) { /* as if space had been pressed; not asked about, as the user wanted to be told of this */
        v->paused = changed = b_true;
        halt_said_none(v);
        command(v, VCmd_Pause, Str8(0, 0), 2, Str8(0, 0));
        u32 at = place.size ? Idx_Find(v->ix, place) : NODE_NONE;
        if (at != NODE_NONE)
            go_to(v, at, b_true);
    }
    struct {
        String8 from;
        u8 *to;
        u32 *len;
    } texts[] = { { said, v->halt_said, &v->halt_said_len }, { why, v->halt_why, &v->halt_why_len } };
    for (u32 i = 0; i < ArrayCount(texts); i++) {
        String8 text = v->paused ? cut_whole(texts[i].from, sizeof(v->halt_said)) : Str8(0, 0);
        changed |= !Str8Match(text, Str8(texts[i].to, *texts[i].len));
        *texts[i].len = (u32)text.size;
        MemCopy(texts[i].to, text.str, text.size);
    }
    return changed;
}

internal f32 halt_button(View *v, f32 right, f32 y, String8 word, u32 answer) {
    Gfx *g = v->g;
    f32 fs = U(v, 13), h = U(v, 28), w = reader_button_w(v, word), x = right - w;
    if (mouse_in(v, x, y, w, h))
        g->rect(g->ctx, x, y, w, h, v->pal.hover);
    Gfx_Frame(g, x, y, w, h, Max(1, U(v, 1)), v->pal.ink);
    f32 tw = g->text_width(g->ctx, Font_Bold, fs, word);
    g->text(g->ctx, Font_Bold, fs, x + (w - tw) / 2, y + h * 0.66f, word, v->pal.ink, 0);
    hot_add(v, x, y, w, h, Hot_Halt, answer);
    return x;
}

/* what holding it may do, and the two answers, below the `at` notes there are */
internal void draw_halt_asks(View *v, u32 at) {
    Gfx *g = v->g;
    ArenaTemp t = ScratchGet(0, 0);
    f32 pad = U(v, 14), lh = U(v, 20), fs = U(v, 13), bh = U(v, 28);
    f32 w = Min(U(v, 440), v->W - U(v, 24)), room = w - pad * 2;
    ReaderText lines[12];
    u32 count = 0;
    count = reader_wrap(v, lines, count, ArrayCount(lines), Font_Bold, TR("Hold the program, too?"), room, v->pal.ink);
    String8 may[] = { TR("Nothing in it moves then, and others may take it for dead."),
                      TR("Connections to it time out, and a watchdog may end it.") };
    for (u32 i = 0; i < ArrayCount(may); i++)
        count = reader_wrap(v, lines, count, ArrayCount(lines), Font_Sans, may[i], room, v->pal.ink);
    f32 h = pad * 2 + lh * count + bh + U(v, 6);
    f32 x = (v->W - w) / 2, y = U(v, 14) + v->reader_h + at * (U(v, 30) + U(v, 8));
    f32 clear = U(v, 12) + search_w(v) + U(v, 12); /* (as draw_note) */
    if (!v->look.panels_hidden && x < clear && clear + w < v->W)
        x = clear;
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, CORNER), v->pal.out);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), v->pal.panel);
    hot_add(v, x, y, w, h, Hot_Panel, 0);
    f32 bx = halt_button(v, x + w - pad, y + h - pad - bh, TR("Only the view"), 0);
    halt_button(v, bx - U(v, 8), y + h - pad - bh, TR("Hold it"), 1);
    for (u32 i = 0; i < count; i++)
        g->text(g->ctx, lines[i].font, fs, x + pad, y + pad + U(v, 12) + lh * i, lines[i].text, lines[i].colour, 0);
    ScratchRelease(t);
}

internal void draw_pause(View *v, u32 at) {
    if (v->halt_leaves) {
        draw_note(v, at, TR("letting the program go on"), v->pal.dim);
        return;
    }
    if (is_halted(v)) {
        draw_note(v, at, TR("the program stands still  \xc2\xb7  space lets it go on"), v->pal.removed);
        if (v->halt_why_len) {
            ArenaTemp t = ScratchGet(0, 0);
            String8 why = Str8(v->halt_why, v->halt_why_len);
            text_fit(v, Font_Sans, U(v, 13), why, v->W - U(v, 80), &why, PushArray(t.arena, u8, 400), 400);
            draw_note(v, at + 1, why, v->pal.dim);
            ScratchRelease(t);
        }
        return;
    }
    draw_note(v, at++, TR("paused  \xc2\xb7  space to go on"), v->pal.glow);
    if (v->halt_said_len) {
        ArenaTemp t = ScratchGet(0, 0);
        u8 *cut = PushArray(t.arena, u8, 400);
        String8 why = Str8F(t.arena, TRF("the program runs on: %.*s"), (int)v->halt_said_len, (char *)v->halt_said);
        text_fit(v, Font_Sans, U(v, 13), why, v->W - U(v, 80), &why, cut, 400);
        draw_note(v, at++, why, v->pal.dim);
        ScratchRelease(t);
    }
    if (v->halt_asks)
        draw_halt_asks(v, at);
}

/* a press on one of the two answers; false: it was on neither */
internal b32 halt_press(View *v, Hot *h) {
    if (!h || h->kind != Hot_Halt)
        return b_false;
    v->halt_asks = b_false;
    v->halt_answered = b_true;
    v->halt_allowed = h->arg != 0;
    if (v->halt_allowed) {
        command(v, VCmd_Pause, Str8(0, 0), 2, Str8(0, 0));
    }
    return b_true;
}

/* for a script (state) */
internal void halt_state(View *v, Out *o) {
    if (v->halt_asks)
        OutStr(o, Str8Lit("halt asks\n"));
    if (v->halt_leaves)
        OutStr(o, Str8Lit("halt leaves\n"));
    if (v->halt_why_len)
        OutF(o, "halt why %.*s\n", (int)v->halt_why_len, (char *)v->halt_why);
    if (v->halt_said_len)
        OutF(o, "halt %.*s\n", (int)v->halt_said_len, (char *)v->halt_said);
}
