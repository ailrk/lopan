/*
 * An agent wants to read this map: the line that asks the user, and the sign that stands as long as their answer holds
 * (docs/agents.md). Part of view.c.
 *
 *   Read_Asked   the line stands at the top: who asks, for which map, and why
 *   Read_Yes     allowed, for this program and this map in this window. A sign says so; a click on it ends that
 *   Read_No      refused, or taken back. However often the agent asks, the line doesn't come back by itself: only the
 *                sign, for a minute. A click on that brings the line back, for a `no` that was a slip
 *
 * The line is answered only by a click, and only one on a button that has stood still in the window for READER_STILL: a line
 * that comes while the user types, or under a click meant for what was there before, answers nothing. No key does, no
 * setting, and nothing an agent writes; and nothing of it is written down.
 *
 * There is one other way to a yes: the user writes to a session from this map, and beside the line they write in it stands
 * that it may then read it, as long before they send (chat_reads_shown). A click takes that out. The session's program shows
 * by a word that lay with the message that it is the one (app_reader.c), and gets the yes that a click would give. It is never
 * given over a No.
 *
 * The map is named as the user opened it (View_SetPlace), never as its source calls itself. What the agent says of
 * itself is shown as its words: in quotes, on one line, with nothing in it that could turn or hide what stands beside it.
 */

#define READER_STILL 1.0  /* seconds */
#define READER_NO    60.0 /* so long the sign of a `no` stands, and again when the agent asks again */

/* a double quote, of whatever shape: the line's own must be the only ones */
internal b32 is_quote(u32 cp) {
    return cp == '"' || cp == 0xab || cp == 0xbb || (cp >= 0x201c && cp <= 0x201f) || cp == 0x2033 || cp == 0x2036 ||
           (cp >= 0x275d && cp <= 0x275e) || (cp >= 0x301d && cp <= 0x301f) || cp == 0xff02;
}

/* what another program says, for the line: at most `letters` of it, a quote of its own made single */
internal u32 reader_words(String8 s, u8 *out, u32 cap, u32 letters) {
    u32 n = 0;
    for (usize i = 0, len; i < s.size && letters; i += len) {
        u32 cp = utf8_at(s, i, &len);
        b32 space = cp == '\n' || cp == '\t' || cp == '\r';
        if (Wire_HidesOrTurns(cp) && !space)
            continue;
        if (n + len > cap)
            break;
        if (space || is_quote(cp))
            out[n++] = space ? ' ' : '\'';
        else {
            MemCopy(out + n, s.str + i, len);
            n += (u32)len;
        }
        letters--;
    }
    return n;
}

String8 View_Said(Arena *arena, String8 s) {
    u8 *out = PushArray(arena, u8, s.size + 1);
    return Str8(out, reader_words(s, out, (u32)s.size, (u32)s.size));
}

internal Reader *reader_find(View *v, u64 word) {
    for (u32 k = 0; k < v->reader_count; k++)
        if (v->readers[k].word == word)
            return &v->readers[k];
    return 0;
}

/* the one the line is about; NONE: there is no line */
internal Reader const *reader_asked(MapSaid const *of) {
    for (u32 k = 0; k < of->reader_count; k++)
        if (of->readers[k].may == Read_Asked)
            return &of->readers[k];
    return 0;
}

b32 View_ReaderAsks(View *v, u64 word, String8 name, String8 session, String8 title, String8 machine, String8 why) {
    Reader *r = reader_find(v, word);
    if (r) { /* asked already, or answered: no second line */
        r->no_since = v->now;
        if (r->may != Read_Asked) /* the user may have named the session since. Under a line that waits nothing moves */
            r->title_len = reader_words(title, r->title, sizeof(r->title), 40);
        return b_true;
    }
    if (!word || v->reader_count == ArrayCount(v->readers))
        return b_false;
    r = &v->readers[v->reader_count++];
    MemZero(r, sizeof(*r));
    r->word = word;
    r->name_len = reader_words(name, r->name, sizeof(r->name), 24);
    if (!r->name_len)
        r->name_len = reader_words(Str8Lit("agent"), r->name, sizeof(r->name), 24);
    r->session_len = reader_words(session_shown(session), r->session, sizeof(r->session), 4);
    r->title_len = reader_words(title, r->title, sizeof(r->title), 40);
    r->machine_len = reader_words(machine, r->machine, sizeof(r->machine), 40);
    r->why_len = reader_words(why, r->why, sizeof(r->why), 100);
    r->of = session.size ? Str8Hash(session) : 0;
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
    v->talk->chat.reads_of = 0; /* nor does what was written on that map let anybody read this one */
    for (u32 k = 0; k < v->talk->chat.wait_count; k++)
        if (v->talk->chat.waits[k].map == v->no)
            v->talk->chat.waits[k].reads = b_false;
}

ReadMay View_ReaderMay(View *v, u64 word) {
    Reader *r = reader_find(v, word);
    return r ? r->may : Read_Asked;
}

/* ---- the yes that goes along with a message ---- */

/* did the user say No to that session, or take the leave out? */
internal b32 reads_refused(View *v, MapSaid const *of, u64 session) {
    for (u32 k = 0; k < of->reader_count; k++)
        if (of->readers[k].of == session &&
            (of->readers[k].may == Read_No || (of->readers[k].may == Read_Asked && of->readers[k].again)))
            return b_true;
    for (u32 k = 0; k < v->talk->chat.count; k++)
        if (v->talk->chat.all[k].no_read && v->talk->chat.all[k].hash == session)
            return b_true;
    return b_false;
}

/* From a No on, or when the leave is taken out, nothing written before gives one: neither what waits here nor what was
 * handed on, whatever the user allows later, and also when the session is cleared meanwhile. 0: which one nobody
 * knows, so to all */
internal void reads_end(View *v, u64 session) {
    for (u32 k = 0; k < v->talk->chat.wait_count; k++) {
        ChatMsg *m = &v->talk->chat.waits[k];
        ChatSession *s = chat_find(v, m->box, m->box_len);
        if (m->map != v->no)
            continue; /* (it was for another map, and is answered there) */
        if (!session || m->of == session || (s && s->hash == session))
            m->reads = b_false;
    }
    command_to(v, v->no, VCmd_NoRead, Str8(0, 0), 0, Str8(0, 0))->number = session;
}

/* The user said No, and wants to be asked again (by the sign, or the sentence beside the chat's line). That gives nothing:
 * only Allow does now, and no message (reads_refused) */
internal void reader_again(Reader *r) {
    r->may = Read_Asked;
    r->again = b_true;
}

/* the question about the one written to is up again: that is where it is answered */
internal b32 chat_reads_asked(View *v) {
    MapSaid const *of = chat_map(v);
    for (u32 k = 0; k < of->reader_count; k++)
        if (of->readers[k].may == Read_Asked && of->readers[k].again && of->readers[k].of == v->talk->chat.to.hash)
            return b_true;
    return b_false;
}

/* the user said No to the one written to */
internal b32 chat_reads_no(View *v) {
    MapSaid const *of = chat_map(v);
    for (u32 k = 0; k < of->reader_count; k++)
        if (of->readers[k].may == Read_No && of->readers[k].of == v->talk->chat.to.hash)
            return b_true;
    return b_false;
}

b32 View_ReaderGiven(View *v, u64 word) {
    Reader *r = reader_find(v, word);
    if (!r || r->may != Read_Asked || reads_refused(v, map_said(v, v->no), r->of))
        return b_false;
    r->may = Read_Yes;
    return b_true;
}

void View_SetAsked(View *v, b32 can) {
    v->talk->chat.asked = can;
}

ChatRead View_ChatMayRead(View *v) {
    MapSaid const *of = chat_map(v);
    ChatSession const *to = &v->talk->chat.to;
    if (!v->talk->chat.asked || to->has_files || !chat_writes(v))
        return ChatRead_Nothing;
    for (u32 k = 0; k < of->reader_count; k++)
        if (of->readers[k].may == Read_Yes && of->readers[k].of == to->hash)
            return ChatRead_Nothing;
    return reads_refused(v, of, to->hash) ? ChatRead_MayNot : ChatRead_May;
}

/* The one written to, and the map: cleared, it is another session, and with another map in front it is about that. The sentence has
 * to stand anew each time */
internal u64 chat_reads_whose(View *v) {
    ChatSession const *to = &v->talk->chat.to;
    u64 key[] = { Str8Hash(Str8((u8 *)to->id, to->id_len)), to->hash, chat_map(v)->no };
    return Str8Hash(Str8((u8 *)key, sizeof(key))) | 1;
}

/* Whoever draws the sentence says so with each frame: a leave that nobody could read is none. While it says that it may
 * not, no time runs for the other one */
internal void chat_reads_shown(View *v) {
    Chat *c = &v->talk->chat;
    u64 of = View_ChatMayRead(v) == ChatRead_May ? chat_reads_whose(v) : 0;
    if (c->reads_of == of)
        return;
    c->reads_of = of;
    c->reads_since = v->now;
}

/* the message sent now lets its session read: the sentence stands, and has long enough */
internal b32 chat_reads_said(View *v) {
    Chat *c = &v->talk->chat;
    return View_ChatMayRead(v) == ChatRead_May && c->reads_of == chat_reads_whose(v) &&
           v->now - c->reads_since >= READER_STILL;
}

/* a click on the sentence, which is about this map: out, or in again; after a No, the question comes up again */
internal void chat_reads_click(View *v) {
    if (v->talk->works != v->no)
        return; /* (it is about another one by now) */
    ChatSession *s = chat_find(v, v->talk->chat.to.id, v->talk->chat.to.id_len);
    if (!s || View_ChatMayRead(v) == ChatRead_Nothing || chat_reads_asked(v))
        return;
    if (chat_reads_no(v)) {
        for (u32 k = 0; k < v->reader_count; k++)
            if (v->readers[k].may == Read_No && v->readers[k].of == s->hash)
                reader_again(&v->readers[k]);
        return;
    }
    s->no_read = !s->no_read;
    v->talk->chat.to.no_read = s->no_read;
    v->talk->chat.reads_of = 0;
    if (s->no_read)
        reads_end(v, s->hash);
}

void View_SetPlace(View *v, String8 place, String8 program) {
    v->halt_answered = v->halt_allowed = b_false; /* (that was of the map there was) */
    v->place_len = reader_words(place, v->place, sizeof(v->place), sizeof(v->place));
    v->program_len = reader_words(program, v->program, sizeof(v->program), sizeof(v->program));
}

String8 View_Place(View *v) {
    return Str8(v->place, v->place_len);
}

/* It, the beginning of its session's number, and what the session is called, if it is: two may call themselves the same */
internal String8 reader_name(Arena *arena, Reader const *r) {
    String8 name = Str8((u8 *)r->name, r->name_len);
    if (r->session_len)
        name = Str8F(arena, "%.*s %.*s", Str8Expand(name), (int)r->session_len, (char *)r->session);
    if (r->title_len)
        name = Str8F(arena, "%.*s \"%.*s\"", Str8Expand(name), (int)r->title_len, (char *)r->title);
    if (r->machine_len) /* what it reads goes there */
        name = Str8F(arena, TRF("%.*s on %.*s"), Str8Expand(name), (int)r->machine_len, (char *)r->machine);
    return name;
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

/* seconds until the buttons take a click, or a sign goes; < 0: nothing is to come */
internal f64 reader_next(View *v, f64 now) {
    f64 next = READER_STILL - (now - v->reader_since);
    if (!v->reader_line || next <= 0)
        next = -1;
    for (u32 k = 0; k < v->reader_count; k++) {
        f64 left = READER_NO - (now - v->readers[k].no_since);
        if (v->readers[k].may == Read_No && left > 0 && (next < 0 || left < next))
            next = left;
    }
    return next;
}

internal f32 reader_button_w(View *v, String8 word) {
    return Max(U(v, 64), v->g->text_width(v->g->ctx, Font_Bold, U(v, 13), word) + U(v, 28));
}

/* a button that ends at `right`; its left edge */
internal f32 reader_button(View *v, f32 right, f32 y, String8 word, u32 answer) {
    Gfx *g = v->g;
    f32 fs = U(v, 13), h = U(v, 28), w = reader_button_w(v, word);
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

/* The map an agent waits for: this one, else any that isn't seen, whose user is to hear of it all the same. The line names it.
 * 0: there is none */
internal MapSaid const *reader_map(View *v) {
    MapSaid const *own = map_said(v, v->no);
    if (reader_asked(own))
        return own;
    for (u32 k = 0; k < v->talk->map_count && v->talk->front == v->no; k++)
        if (!v->talk->maps[k].seen && reader_asked(&v->talk->maps[k]))
            return &v->talk->maps[k];
    return 0;
}

/* What the line says, broken into lines no wider than `room`. Whole, however narrow the window: only the agent's own
 * reason is cut, and a very long place in its middle */
typedef struct {
    String8 text;
    FontId font;
    Color colour;
} ReaderText;

internal u32 reader_wrap(View *v, ReaderText *out, u32 count, u32 max, FontId font, String8 text, f32 room, Color c) {
    String8 lines[8];
    u32 n = wrap_text(v, font, U(v, 13), text, room, room, lines, Min((u32)ArrayCount(lines), max - count));
    for (u32 i = 0; i < n; i++)
        out[count++] = (ReaderText){ lines[i], font, c };
    return count;
}

internal u32 reader_text(View *v, Arena *arena, MapSaid const *of, Reader const *r, f32 room, ReaderText *out,
                         u32 max) {
    f32 fs = U(v, 13);
    u32 n = 0;
    n = reader_wrap(v, out, n, max, Font_Sans,
                    Str8F(arena,
                          of->no == v->no ? TRF("%.*s wants to read this map:")
                                          : TRF("%.*s wants to read another map of this window, not the one you see:"),
                          Str8Expand(reader_name(arena, r))),
                    room, v->pal.ink);
    String8 place = middle_cut(v, arena, Font_Bold, fs, Str8((u8 *)of->place, of->place_len), room * 2.5f);
    n = reader_wrap(v, out, n, max, Font_Bold, place, room, v->pal.ink);
    if (of->program_len) {
        String8 program = middle_cut(v, arena, Font_Sans, fs, Str8((u8 *)of->program, of->program_len), room * 1.5f);
        n = reader_wrap(v, out, n, max, Font_Sans, Str8F(arena, TRF("opened with %.*s"), Str8Expand(program)), room,
                        v->pal.ink);
    }
    if (r->why_len) {
        u8 *buf = PushArray(arena, u8, 700);
        String8 why = Str8F(arena, TRF("It says: \"%.*s\""), (int)r->why_len, (char *)r->why), cut;
        text_fit(v, Font_Sans, fs, why, room, &cut, buf, 700);
        out[n++] = (ReaderText){ cut, Font_Sans, v->pal.ink };
    }
    n = reader_wrap(v, out, n, max, Font_Sans, TR("What it reads may be sent to the agent's maker."), room, v->pal.dim);
    return reader_wrap(v, out, n, max, Font_Sans, TR("Allow holds until you stop it or close that map."), room,
                       v->pal.dim);
}

/* The line: over all else, beside the search box while there is room. What it takes of the top is kept free of the
 * notes there (draw_note) */
internal void draw_reader_line(View *v) {
    MapSaid const *of = reader_map(v);
    if (!of) {
        v->reader_line = 0;
        v->reader_h = 0;
        return;
    }
    Gfx *g = v->g;
    Reader const *r = reader_asked(of);
    ArenaTemp t = ScratchGet(0, 0);
    f32 pad = U(v, 14), lh = U(v, 20), fs = U(v, 13), edge = U(v, 12), bh = U(v, 28);
    f32 left = v->look.panels_hidden ? edge : edge + search_w(v) + edge;
    f32 right = v->W - (v->look.panels_hidden || layers_below(v) ? edge : edge + U(v, LAYERS_W) + edge);
    if (right - left < U(v, 460)) { /* no room between the panels: over them */
        left = edge;
        right = v->W - edge;
    }
    f32 w = Min(right - left, U(v, 720)), x = left + (right - left - w) / 2, y = edge;
    f32 buttons = reader_button_w(v, TR("Allow")) + U(v, 8) + reader_button_w(v, TR("No"));
    b32 beside = w >= U(v, 560); /* else they stand under the text */
    f32 room = w - pad * 2 - (beside ? buttons + pad : 0);
    ReaderText lines[40];
    u32 count = reader_text(v, t.arena, of, r, room, lines, ArrayCount(lines));
    f32 h = pad * 2 + lh * count - U(v, 4) + (beside ? 0 : bh + U(v, 10));

    /* another line, the same about another map, or elsewhere in the window: it has to stand still anew */
    u64 at[] = { of->no, r->word, (u64)(i64)x, (u64)(i64)y, (u64)(i64)w, (u64)(i64)h, (u64)(i64)v->W };
    u64 line = Str8Hash(Str8((u8 *)at, sizeof(at))) | 1;
    if (v->reader_line != line) {
        v->reader_line = line;
        v->reader_of = of->no;
        v->reader_word = r->word;
        v->reader_since = v->now;
    }
    v->reader_h = h + U(v, 8);

    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, CORNER), v->pal.out);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), v->pal.panel);
    hot_add(v, x, y, w, h, Hot_Panel, 0);
    f32 by = beside ? y + (h - bh) / 2 : y + h - pad - bh;
    f32 bx = reader_button(v, x + w - pad, by, TR("No"), Read_No);
    reader_button(v, bx - U(v, 8), by, TR("Allow"), Read_Yes);
    for (u32 i = 0; i < count; i++)
        g->text(g->ctx, lines[i].font, fs, x + pad, y + pad + U(v, 12) + lh * i, lines[i].text, lines[i].colour, 0);
    ScratchRelease(t);
}

/* is the sign of it there? */
internal b32 reader_signed(View *v, Reader *r) {
    return r->may == Read_Yes || (r->may == Read_No && v->now - r->no_since < READER_NO);
}

internal f32 reader_signs_h(View *v) {
    f32 h = 0;
    for (u32 k = 0; k < v->reader_count; k++)
        h += reader_signed(v, &v->readers[k]) ? U(v, 24 + 6) : 0;
    return h;
}

/* a sign for each that has an answer, in the corner at the foot, the panels away too */
internal void draw_reader_signs(View *v) {
    Gfx *g = v->g;
    ArenaTemp t = ScratchGet(0, 0);
    f32 fs = U(v, 12), h = U(v, 24), x = U(v, 12), y = v->H - U(v, 12);
    for (u32 k = 0; k < v->reader_count; k++) {
        Reader *r = &v->readers[k];
        if (!reader_signed(v, r))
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
                    yes ? TR("Click to stop it. What it has read already can't be taken back.")
                        : TR("Click to be asked again."));
        y -= U(v, 6);
    }
    ScratchRelease(t);
}

/* The user's answer to one that asked for this map. A yes only while it asks; a No also takes back a yes that came before it, by a
 * click or by its session's word */
internal void reader_answer(View *v, u64 word, ReadMay may) {
    Reader *r = reader_find(v, word);
    if (!r || (may != Read_No && r->may != Read_Asked))
        return;
    r->may = may;
    r->no_since = v->now;
    if (may == Read_No)
        reads_end(v, r->of);
}

/* a press on the line or a sign; false: it was on neither */
internal b32 reader_press(View *v, Hot *h) {
    if (!h)
        return b_false;
    if (h->kind == Hot_ReaderAnswer) {
        /* to the one that the line stood for when it was drawn, whoever asks by now */
        if (reader_still(v))
            hand_on(v, v->reader_of, VCmd_ReaderAnswer, v->reader_word, h->arg, Str8(0, 0));
        return b_true;
    }
    if (h->kind == Hot_ChatReads) {
        hand_on(v, v->talk->works, VCmd_ChatReads, 0, 0, Str8(0, 0));
        return b_true;
    }
    if (h->kind == Hot_ReaderSign) {
        Reader *r = h->arg < v->reader_count ? &v->readers[h->arg] : 0;
        if (r && r->may != Read_Asked) {
            if (r->may == Read_No)
                reader_again(r);
            else {
                r->may = Read_No;
                reads_end(v, r->of);
            }
            r->no_since = v->now;
        }
        return b_true;
    }
    return b_false;
}

/* for a script (state) */
internal void reader_state(View *v, Out *o) {
    char const *may[] = { "asked", "yes", "no" }, *chat[] = { "nothing", "may", "may not" };
    if (v->talk->chat.asked)
        OutF(o, "chat_reads %s\n", chat[View_ChatMayRead(v)]);
    ArenaTemp t = ScratchGet(&o->arena, 1);
    for (u32 k = 0; k < v->reader_count; k++)
        OutF(o, "reader %s %.*s\n", may[v->readers[k].may], Str8Expand(reader_name(t.arena, &v->readers[k])));
    ScratchRelease(t);
}
