/*
 * An agent wants to read this map: the line that asks the user, and the sign that stands as long as their answer holds
 * (docs/agents.md). Part of view.c.
 *
 *   Read_Asked   the line stands at the top: who asks, for which map, and why
 *   Read_Yes     allowed, for this program and this map in this window. A sign says so; a click on it ends that
 *   Read_No      refused, or taken back. The agent isn't asked about again by itself; a click on the sign brings the
 *                line back, for a `no` that was a slip
 *
 * Only a click answers, and only one on a button that has stood still in the window for READER_STILL: a line that comes
 * while the user types, or under a click meant for what was there before, answers nothing. No key, no word of a message
 * and no setting does, and nothing of it is written down.
 *
 * The map is named as the user opened it (View_SetPlace), never as its source calls itself. What the agent says of
 * itself is shown as its words: in quotes, on one line, with nothing in it that could turn or hide what stands beside it.
 */

#define READER_STILL 1.0 /* seconds */

/* does this character change how others are shown, or not show at all? Controls, marks of direction, of no width */
internal b32 hides_or_turns(u32 cp) {
    return cp < 0x20 || (cp >= 0x7f && cp < 0xa0) || cp == 0xad || cp == 0x61c || (cp >= 0x200b && cp <= 0x200f) ||
           (cp >= 0x2028 && cp <= 0x202e) || (cp >= 0x2060 && cp <= 0x206f) || cp == 0xfeff ||
           (cp >= 0xe0000 && cp < 0xe0080);
}

/* what another program says, for the line: at most `letters` of it, a quote of its own made single */
internal u32 reader_words(String8 s, u8 *out, u32 cap, u32 letters) {
    u32 n = 0;
    for (usize i = 0, len; i < s.size && letters; i += len) {
        u32 cp = utf8_at(s, i, &len);
        b32 space = cp == '\n' || cp == '\t' || cp == '\r';
        if (hides_or_turns(cp) && !space)
            continue;
        if (n + len > cap)
            break;
        if (space || cp == '"')
            out[n++] = space ? ' ' : '\'';
        else {
            MemCopy(out + n, s.str + i, len);
            n += (u32)len;
        }
        letters--;
    }
    return n;
}

internal Reader *reader_find(View *v, u64 word) {
    for (u32 k = 0; k < v->reader_count; k++)
        if (v->readers[k].word == word)
            return &v->readers[k];
    return 0;
}

/* the one the line is about; NONE: there is no line */
internal u32 reader_asked(View *v) {
    for (u32 k = 0; k < v->reader_count; k++)
        if (v->readers[k].may == Read_Asked)
            return k;
    return NONE;
}

b32 View_ReaderAsks(View *v, u64 word, String8 name, String8 session, String8 why) {
    if (reader_find(v, word))
        return b_true; /* asked already, or answered: no second line */
    if (!word || v->reader_count == ArrayCount(v->readers))
        return b_false;
    Reader *r = &v->readers[v->reader_count++];
    MemZero(r, sizeof(*r));
    r->word = word;
    r->name_len = reader_words(name, r->name, sizeof(r->name), 24);
    if (!r->name_len)
        r->name_len = reader_words(Str8Lit("agent"), r->name, sizeof(r->name), 24);
    r->session_len = reader_words(session, r->session, sizeof(r->session), 24);
    r->why_len = reader_words(why, r->why, sizeof(r->why), 100);
    return b_true;
}

void View_ReaderGone(View *v, u64 word) {
    Reader *r = reader_find(v, word);
    if (!r)
        return;
    v->reader_count--;
    for (u32 k = (u32)(r - v->readers); k < v->reader_count; k++)
        v->readers[k] = v->readers[k + 1];
}

void View_ReadersGone(View *v) {
    v->reader_count = 0;
    v->reader_line = 0;
}

ReadMay View_ReaderMay(View *v, u64 word) {
    Reader *r = reader_find(v, word);
    return r ? r->may : Read_Asked;
}

void View_SetPlace(View *v, String8 place, String8 program) {
    v->place_len = reader_words(place, v->place, sizeof(v->place), sizeof(v->place));
    v->program_len = reader_words(program, v->program, sizeof(v->program), sizeof(v->program));
}

/* it and its session, always both: two may call themselves the same */
internal String8 reader_name(Arena *arena, Reader *r) {
    if (!r->session_len)
        return Str8(r->name, r->name_len);
    return Str8F(arena, "%.*s %.*s", (int)r->name_len, (char *)r->name, (int)r->session_len, (char *)r->session);
}

/* a text no wider than `room`, cut in its middle, so that both ends stay */
internal String8 middle_cut(View *v, Arena *arena, FontId font, f32 size, String8 s, f32 room) {
    Gfx *g = v->g;
    if (g->text_width(g->ctx, font, size, s) <= room)
        return s;
    for (usize keep = s.size; keep > 2;) {
        keep--;
        usize first = text_cut(s, (keep + 1) / 2), last = text_tail(s, keep / 2);
        String8 cut =
            Str8F(arena, "%.*s\xe2\x80\xa6%.*s", Str8Expand(Str8Prefix(s, first)), Str8Expand(Str8Skip(s, last)));
        if (g->text_width(g->ctx, font, size, cut) <= room)
            return cut;
    }
    return Str8Lit("\xe2\x80\xa6");
}

internal b32 reader_still(View *v) {
    return v->reader_line && v->now - v->reader_since >= READER_STILL;
}

/* seconds until the buttons take a click; < 0: they do, or there is no line */
internal f64 reader_next(View *v, f64 now) {
    f64 left = READER_STILL - (now - v->reader_since);
    return v->reader_line && left > 0 ? left : -1;
}

/* a button that ends at `right`; its left edge */
internal f32 reader_button(View *v, f32 right, f32 y, String8 word, u32 answer) {
    Gfx *g = v->g;
    f32 fs = U(v, 13), h = U(v, 28), w = Max(U(v, 64), g->text_width(g->ctx, Font_Bold, fs, word) + U(v, 28));
    f32 x = right - w;
    b32 takes = reader_still(v);
    if (takes && mouse_in(v, x, y, w, h))
        g->rect(g->ctx, x, y, w, h, v->pal.hover);
    Gfx_Frame(g, x, y, w, h, Max(1, U(v, 1)), takes ? v->pal.ink : v->pal.panel_line);
    f32 tw = g->text_width(g->ctx, Font_Bold, fs, word);
    g->text(g->ctx, Font_Bold, fs, x + (w - tw) / 2, y + h * 0.66f, word, takes ? v->pal.ink : v->pal.dim, 0);
    hot_add(v, x, y, w, h, Hot_ReaderAnswer, answer);
    return x;
}

/* The line: over all else, beside the search box while there is room. What it takes of the top is kept free of the
 * notes there (draw_note) */
internal void draw_reader_line(View *v) {
    u32 k = reader_asked(v);
    if (k == NONE) {
        v->reader_line = 0;
        v->reader_h = 0;
        return;
    }
    Gfx *g = v->g;
    Reader *r = &v->readers[k];
    ArenaTemp t = ScratchGet(0, 0);
    f32 pad = U(v, 14), lh = U(v, 20), fs = U(v, 13), edge = U(v, 12),
        h = pad * 2 + lh * (r->why_len ? 4 : 3) - U(v, 4);
    f32 left = v->panels_hidden ? edge : edge + search_w(v) + edge;
    f32 right = v->W - (v->panels_hidden || layers_below(v) ? edge : edge + U(v, LAYERS_W) + edge);
    if (right - left < U(v, 460)) { /* no room between the panels: over them */
        left = edge;
        right = v->W - edge;
    }
    f32 w = Min(right - left, U(v, 720)), x = left + (right - left - w) / 2, y = edge;

    /* another line, or the same elsewhere: it has to stand still anew */
    u64 at[] = { r->word, (u64)(i64)x, (u64)(i64)y, (u64)(i64)w, (u64)(i64)v->W };
    u64 line = Str8Hash(Str8((u8 *)at, sizeof(at))) | 1;
    if (v->reader_line != line) {
        v->reader_line = line;
        v->reader_since = v->now;
    }
    v->reader_h = h + U(v, 8);

    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, CORNER), v->pal.out);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), v->pal.panel);
    hot_add(v, x, y, w, h, Hot_Panel, 0);
    f32 bx = reader_button(v, x + w - pad, y + (h - U(v, 28)) / 2, TR("No"), Read_No);
    bx = reader_button(v, bx - U(v, 8), y + (h - U(v, 28)) / 2, TR("Allow"), Read_Yes);

    f32 tx = x + pad, room = bx - pad - tx, base = y + pad + U(v, 12);
    u8 buf[700];
    String8 cut;
    text_fit(v, Font_Sans, fs, Str8F(t.arena, TRF("%.*s wants to read this map:"), Str8Expand(reader_name(t.arena, r))),
             room, &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, fs, tx, base, cut, v->pal.ink, 0);

    base += lh;
    /* the place first; the program has what that leaves, and at least a third */
    String8 name = Str8(v->place, v->place_len), with = Str8(v->program, v->program_len);
    String8 opened = with.size ? TR("opened with") : Str8(0, 0);
    f32 gap = U(v, 8), opened_w = with.size ? g->text_width(g->ctx, Font_Sans, fs, opened) + gap * 2 : 0;
    f32 name_w = g->text_width(g->ctx, Font_Bold, fs, name), with_w = g->text_width(g->ctx, Font_Sans, fs, with);
    f32 for_both = Max(0, room - opened_w), for_with = Min(with_w, Max(for_both / 3, for_both - name_w));
    String8 place = middle_cut(v, t.arena, Font_Bold, fs, name, for_both - for_with);
    f32 at_x = tx + g->text(g->ctx, Font_Bold, fs, tx, base, place, v->pal.ink, 0) + gap;
    if (with.size) {
        at_x += g->text(g->ctx, Font_Sans, fs, at_x, base, opened, v->pal.dim, 0) + gap;
        g->text(g->ctx, Font_Sans, fs, at_x, base, middle_cut(v, t.arena, Font_Sans, fs, with, for_with + 0.5f),
                v->pal.ink, 0);
    }

    base += lh;
    if (r->why_len) {
        String8 why = Str8F(t.arena, TRF("It says: \"%.*s\""), (int)r->why_len, (char *)r->why);
        text_fit(v, Font_Sans, fs, why, room, &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs, tx, base, cut, v->pal.ink, 0);
        base += lh;
    }
    text_fit(v, Font_Sans, fs, TR("What it reads may be sent to the agent's maker."), room, &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, fs, tx, base, cut, v->pal.dim, 0);
    ScratchRelease(t);
}

/* a sign for each that has an answer, in the corner at the foot, the panels away too */
internal void draw_reader_signs(View *v) {
    Gfx *g = v->g;
    ArenaTemp t = ScratchGet(0, 0);
    f32 fs = U(v, 12), h = U(v, 24), x = U(v, 12), y = v->H - U(v, 12);
    for (u32 k = 0; k < v->reader_count; k++) {
        Reader *r = &v->readers[k];
        if (r->may == Read_Asked)
            continue;
        b32 yes = r->may == Read_Yes;
        String8 says = Str8F(t.arena, yes ? TRF("%.*s reads this map") : TRF("%.*s may not read this map"),
                             Str8Expand(reader_name(t.arena, r)));
        f32 dot = U(v, 7), w = U(v, 10) + dot + U(v, 7) + g->text_width(g->ctx, Font_Sans, fs, says) + U(v, 10);
        y -= h;
        b32 over = mouse_in(v, x, y, w, h);
        Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, CORNER), v->pal.panel_line);
        Gfx_Round(g, x, y, w, h, U(v, CORNER), over ? v->pal.hover : v->pal.panel);
        Gfx_Round(g, x + U(v, 10), y + (h - dot) / 2, dot, dot, dot / 2, yes ? v->pal.in : v->pal.dim);
        g->text(g->ctx, Font_Sans, fs, x + U(v, 17) + dot, y + h * 0.67f, says, yes ? v->pal.ink : v->pal.dim, 0);
        hot_add(v, x, y, w, h, Hot_ReaderSign, k);
        if (over)
            tip_ask(v, x, w, y, h,
                    yes ? TR("Click to end this. What it has read, it has.") : TR("Click to be asked again."));
        y -= U(v, 6);
    }
    ScratchRelease(t);
}

/* a press on the line or a sign; false: it was on neither */
internal b32 reader_press(View *v, Hot *h) {
    if (!h)
        return b_false;
    if (h->kind == Hot_ReaderAnswer) {
        u32 k = reader_asked(v);
        if (k != NONE && reader_still(v))
            v->readers[k].may = (ReadMay)h->arg;
        return b_true;
    }
    if (h->kind == Hot_ReaderSign) {
        Reader *r = h->arg < v->reader_count ? &v->readers[h->arg] : 0;
        if (r && r->may != Read_Asked)
            r->may = r->may == Read_Yes ? Read_No : Read_Asked;
        return b_true;
    }
    return b_false;
}

/* for a script (state) */
internal void reader_state(View *v, Out *o) {
    char const *may[] = { "asked", "yes", "no" };
    ArenaTemp t = ScratchGet(&o->arena, 1);
    for (u32 k = 0; k < v->reader_count; k++)
        OutF(o, "reader %s %.*s\n", may[v->readers[k].may], Str8Expand(reader_name(t.arena, &v->readers[k])));
    ScratchRelease(t);
}
