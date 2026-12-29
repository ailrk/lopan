/*
 * The log of changes, pins, and the lists of pins and of places looked at.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- the log of changes, while following ---- */

/* A place named by someone else (an agent, the inbox): a node id, path:line
 * (the smallest place over that line), or a path. NONE if there is none. */
internal u32 place_find(View *v, String8 place) {
    return v->ix ? Idx_Place(v->ix, place) : NONE;
}

/* ---- what agents write: a little markdown ---- */

enum {
    Md_Plain,
    Md_Bold,
    Md_Code,
    Md_Em,
    Md_Link /* code that names one place on the map */
};

internal b32 md_word(u8 c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 0x80;
}

/* the marker `m` (1 or 2 bytes) closes again on this line, after some text */
internal b32 md_closes(String8 s, usize from, String8 m) {
    for (usize k = from + 1; k + m.size <= s.size && s.str[k] != '\n'; k++)
        if (MemMatch(s.str + k, m.str, m.size) && s.str[k - 1] != ' ')
            return b_true;
    return b_false;
}

/* Markdown, as agents write it, to plain text and a style per byte: **bold**,
 * *em* and _em_ (not the _ in snake_case), `code`, # headings (bold), - and
 * * lists (a bullet), > quotes (em), ``` blocks (code), [links](url) (the
 * words only). What does not close is left as it was written. */
internal u32 md_plain(String8 s, u8 *out, u8 *style, u32 cap) {
    u32 n = 0;
    b32 bold = b_false, em = b_false, fence = b_false;
#define PUT(c, st)                                                                                                     \
    do {                                                                                                               \
        if (n < cap) {                                                                                                 \
            out[n] = (c);                                                                                              \
            style[n] = (st);                                                                                           \
            n++;                                                                                                       \
        }                                                                                                              \
    } while (0)
    for (usize i = 0; i < s.size;) {
        b32 line_start = i == 0 || s.str[i - 1] == '\n';
        if (line_start) {
            usize j = i;
            while (j < s.size && s.str[j] == ' ')
                j++;
            String8 rest = Str8Skip(s, j);
            if (Str8HasPrefix(rest, Str8Lit("```"))) { /* a fence: the line itself goes */
                fence = !fence;
                while (j < s.size && s.str[j] != '\n')
                    j++;
                i = j < s.size ? j + 1 : j;
                continue;
            }
            if (fence) {
                for (; i < s.size && s.str[i] != '\n'; i++)
                    PUT(s.str[i], Md_Code);
                if (i < s.size) {
                    PUT('\n', Md_Plain);
                    i++;
                }
                continue;
            }
            usize h = j;
            while (h < s.size && s.str[h] == '#')
                h++;
            if (h > j && h - j <= 6 && h < s.size && s.str[h] == ' ') { /* a heading: the line in bold */
                for (i = h + 1; i < s.size && s.str[i] != '\n'; i++)
                    PUT(s.str[i], Md_Bold);
                continue;
            }
            if (j + 1 < s.size && (s.str[j] == '-' || s.str[j] == '*' || s.str[j] == '+') && s.str[j + 1] == ' ') {
                for (usize k = i; k < j; k++)
                    PUT(' ', Md_Plain);
                PUT(0xe2, Md_Plain);
                PUT(0x80, Md_Plain);
                PUT(0xa2, Md_Plain);
                PUT(' ', Md_Plain); /* • */
                i = j + 2;
                continue;
            }
            if (j < s.size && s.str[j] == '>') {
                i = j + 1;
                if (i < s.size && s.str[i] == ' ')
                    i++;
                em = b_true;
            }
        }
        u8 c = s.str[i];
        if (c == '\n') {
            PUT('\n', Md_Plain);
            i++;
            em = b_false;
            bold = b_false;
            continue;
        }
        if (c == '`') {
            usize e = i + 1;
            while (e < s.size && s.str[e] != '`' && s.str[e] != '\n')
                e++;
            if (e < s.size && s.str[e] == '`' && e > i + 1) {
                for (usize k = i + 1; k < e; k++)
                    PUT(s.str[k], Md_Code);
                i = e + 1;
                continue;
            }
        }
        if ((c == '*' || c == '_') && i + 1 < s.size && s.str[i + 1] == c) {
            String8 m = Str8(s.str + i, 2);
            if (bold || md_closes(s, i + 1, m)) {
                bold = !bold;
                i += 2;
                continue;
            }
        }
        if (c == '*' || c == '_') {
            b32 inside_word = c == '_' && i && md_word(s.str[i - 1]) && i + 1 < s.size && md_word(s.str[i + 1]);
            if (!inside_word &&
                (em || (i + 1 < s.size && s.str[i + 1] != ' ' && md_closes(s, i, Str8(s.str + i, 1))))) {
                em = !em;
                i++;
                continue;
            }
        }
        if (c == '[') {
            usize e = i + 1;
            while (e < s.size && s.str[e] != ']' && s.str[e] != '\n')
                e++;
            if (e + 1 < s.size && s.str[e] == ']' && s.str[e + 1] == '(') {
                usize u = e + 2;
                while (u < s.size && s.str[u] != ')' && s.str[u] != '\n')
                    u++;
                if (u < s.size && s.str[u] == ')') {
                    for (usize k = i + 1; k < e; k++)
                        PUT(s.str[k], bold ? Md_Bold : em ? Md_Em : Md_Plain);
                    i = u + 1;
                    continue;
                }
            }
        }
        PUT(c, bold ? Md_Bold : em ? Md_Em : Md_Plain);
        i++;
    }
#undef PUT
    while (n && (out[n - 1] == '\n' || out[n - 1] == ' '))
        n--;
    return n;
}

/* A place as an agent writes it in a sentence: what place_find knows, or a
 * name that only one place on the map has, also with () behind it */
internal u32 place_named(View *v, String8 name) {
    if (name.size > 2 && Str8Match(Str8Skip(name, name.size - 2), Str8Lit("()")))
        name.size -= 2;
    u32 at = place_find(v, name);
    if (at != NONE || !v->ix || name.size < 2)
        return at;
    for (u32 i = 0; i < v->ix->node_count; i++) {
        if (N(v, i)->name.size != name.size || !Str8Match(N(v, i)->name, name))
            continue;
        if (at != NONE)
            return NONE; /* which of them is meant isn't known */
        at = i;
    }
    return at;
}

/* what a message has as `code` and is a place on the map is a link there */
internal void feed_links(View *v, FeedEntry *e, u32 from) {
    for (u32 a = from, runs = 0; a < e->text_len && runs < 40; a++) {
        if (e->style[a] != Md_Code)
            continue;
        u32 b = a;
        while (b < e->text_len && e->style[b] == Md_Code)
            b++;
        if (place_named(v, Str8(e->text + a, b - a)) != NONE)
            MemSet(e->style + a, Md_Link, b - a);
        a = b;
        runs++;
    }
}

/* a line of a message, run by run in the style of each piece; cut with an
 * ellipsis at `right`. `where`: the line's own place for its links, as Hot_FeedLink has it */
internal void md_line(View *v, f32 fs, f32 x, f32 base, f32 right, String8 line, u8 const *style, Color ink,
                      u32 where) {
    Gfx *g = v->g;
    for (usize a = 0; a < line.size && x < right;) {
        usize b = a;
        while (b < line.size && style[b] == style[a])
            b++;
        u8 st = style[a];
        FontId font = st == Md_Bold ? Font_Bold : st == Md_Code || st == Md_Link ? Font_Mono : Font_Sans;
        f32 size = st == Md_Code || st == Md_Link ? fs * 0.92f : fs;
        Color c = st == Md_Em ? v->pal.dim : st == Md_Code ? v->pal.code : st == Md_Link ? v->pal.link : ink;
        u8 buf[400];
        String8 shown;
        f32 tw = text_fit(v, font, size, Str8Substr(line, a, b), right - x, &shown, buf, sizeof(buf));
        if (st == Md_Code && shown.size)
            Gfx_Round(g, x - size * 0.15f, base - size * 0.95f, tw + size * 0.3f, size * 1.3f, size * 0.25f,
                      Fade(v->pal.dim, 0.15f));
        g->text(g->ctx, font, size, x, base, shown, c, 0);
        if (st == Md_Link) {
            f32 h = mouse_in(v, x, base - size, tw, size * 1.4f) ? 2 : 1;
            g->rect(g->ctx, x, base + size * 0.32f, tw, Max(1, U(v, h)), c);
            hot_add(v, x, base - size, tw, size * 1.4f, Hot_FeedLink, where + (u32)a);
        }
        if (shown.size < b - a)
            break; /* cut: nothing fits after it */
        x += tw;
        a = b;
    }
}

/* the font a message is wrapped by: the widest of its styles, so no line
 * is wider than the room once its bold and code are drawn */
internal FontId feed_wrap_font(View *v, u32 q) {
    for (u32 k = 0; k < v->feed[q].text_len; k++)
        if (v->feed[q].style[k] != Md_Plain)
            return Font_Bold;
    return Font_Sans;
}

/* the timeline: a message is one entry */
internal void feed_push(View *v, u8 kind, String8 from, u64 session, String8 place, String8 text, f64 now) {
    if (v->feed_count == ArrayCount(v->feed)) {
        for (u32 k = 1; k < v->feed_count; k++)
            v->feed[k - 1] = v->feed[k];
        v->feed_count--;
    }
    u32 k = v->feed_count++;
    MemZero(&v->feed[k], sizeof(v->feed[k]));
    v->feed[k].kind = kind;
    v->feed[k].at = now;
    v->feed[k].name_len = (u32)Min(from.size, sizeof(v->feed[k].name));
    MemCopy(v->feed[k].name, from.str, v->feed[k].name_len);
    v->feed[k].id_len = (u32)Min(place.size, sizeof(v->feed[k].id));
    MemCopy(v->feed[k].id, place.str, v->feed[k].id_len);
    v->feed[k].session = session;
    if (v->feed_up && !chat_hides(v, &v->feed[k]))
        v->feed_up++; /* reading further back: stay on the same lines */
    v->feed[k].text_len = md_plain(text, v->feed[k].text, v->feed[k].style, sizeof(v->feed[k].text));
    if (kind == Feed_Say)
        feed_links(v, &v->feed[k], 0);
}

void View_Message(View *v, String8 kind, String8 from, String8 session, u64 answers, String8 place, String8 text,
                  f64 now) {
    if (!v->ix)
        return;
    u64 of = session.size ? Str8Hash(session) : 0;
    /* what an agent is doing: one line, the newest few steps of the same agent
     * in a row (reading pack.c · searching Pack_Stats · running just test) */
    if (Str8Match(kind, Str8Lit("act"))) {
        u32 last = v->feed_count ? v->feed_count - 1 : NONE;
        chat_heard(v, from, of, Str8(0, 0));
        if (!(last != NONE && v->feed[last].kind == Feed_Act && now - v->feed[last].at < 120 &&
              v->feed[last].session == of && Str8Match(Str8(v->feed[last].name, v->feed[last].name_len), from))) {
            feed_push(v, Feed_Act, from, of, place, Str8(0, 0), now);
            last = v->feed_count - 1;
        }
        /* one step more: its words and its place, a line each; the oldest go
         * when there is no room (the line shows the newest) */
#define e (&v->feed[last])
        text = Str8Prefix(text, 200);
        place = Str8Prefix(place, 300);
        for (u32 k = 0; k < text.size; k++)
            if (text.str[k] == '\n')
                text.size = k;
        while (e->text_len && (e->text_len + text.size + 1 > sizeof(e->places) ||
                               e->places_len + place.size + 1 > sizeof(e->places))) {
            usize t1 = 0, p1 = 0;
            while (t1 < e->text_len && e->text[t1] != '\n')
                t1++;
            while (p1 < e->places_len && e->places[p1] != '\n')
                p1++;
            t1 = Min(t1 + 1, e->text_len);
            p1 = Min(p1 + 1, e->places_len);
            MemMove(e->text, e->text + t1, e->text_len - t1);
            e->text_len -= (u32)t1;
            MemMove(e->places, e->places + p1, e->places_len - p1);
            e->places_len -= (u32)p1;
        }
        b32 had = e->text_len != 0;
        if (had)
            e->text[e->text_len++] = '\n';
        MemCopy(e->text + e->text_len, text.str, text.size);
        e->text_len += (u32)text.size;
        if (had)
            e->places[e->places_len++] = '\n';
        MemCopy(e->places + e->places_len, place.str, place.size);
        e->places_len += (u32)place.size;
        MemZero(e->style, e->text_len);
        e->id_len = (u32)Min(place.size, sizeof(e->id));
        MemCopy(e->id, place.str, e->id_len);
        e->at = now;
#undef e
        return;
    }
    b32 prompt = Str8Match(kind, Str8Lit("prompt"));
    b32 dropped = Str8Match(kind, Str8Lit("dropped"));
    if (dropped || Str8Match(kind, Str8Lit("got"))) {
        chat_mail_said(v, answers, dropped, now); /* that the session has it is seen by what follows */
        return;
    }
    /* (what only claims to be the user's, a `say`, is shown as it came) */
    u64 number = prompt ? chat_unwrap(&text) : 0;
    if (number) {
        /* the user's words, whoever the hook takes them for: the session has them. Not from this window: from another's */
        if (chat_taken(v, number, of, now))
            return;
        from = Str8Lit("you");
    } else if (!prompt) {
        chat_taken(v, answers, of, now); /* no hook said so: the answer does */
        chat_heard(v, from, of, text);
        if (!answers && chat_same_turn(v, of, text))
            return;
    }
    feed_push(v, prompt ? Feed_Prompt : Feed_Say, from, of, place, text, now);
    v->feed[v->feed_count - 1].number = answers;
    if (chat_hides(v, &v->feed[v->feed_count - 1]))
        return;
    text = Str8(v->feed[v->feed_count - 1].text, v->feed[v->feed_count - 1].text_len); /* without its markdown */
    /* not following: the log is not on screen, so it is said once */
    if (!log_shown(v) && text.size) {
        char t[220];
        int n = snprintf(t, sizeof(t), "%.*s: %.*s", (int)Min(from.size, 30), (char *)from.str,
                         (int)Min(text.size, 160), (char *)text.str);
        for (int i = 0; i < n; i++)
            if (t[i] == '\n' || t[i] == '\t')
                t[i] = ' ';
        View_Toast(v, Str8(t, Min(n, (int)sizeof(t) - 1)), now);
    }
}

b32 View_Show(View *v, String8 place, String8 from, f64 now) {
    u32 at = place_find(v, place);
    if (at == NONE)
        return b_false;
    select_node(v, at);
    look_at(v, at, 0, b_true);
    char t[160];
    String8 name = display_name(v, at);
    int n = snprintf(t, sizeof(t), TRF("showing %.*s"), (int)text_cut(name, 100), (char *)name.str);
    feed_push(v, Feed_Say, from, 0, place, Str8(t, n), now);
    return b_true;
}

/* text broken at spaces into lines no wider than `room`, the first no wider
 * than `first` (it starts after something); newlines are kept */

#define FEED_MSG_LINES  6 /* a long message shows its beginning; the rest is a click away */
#define FEED_OPEN_LINES 60

/* Under the search box: what changed and what was said, the newest at the
 * bottom. A change, or a message about a place, goes there on a click. */
/* ---- the timeline of follow mode ---- */

internal String8 feed_name(FeedEntry *e) {
    return Str8(e->name, e->name_len);
}

internal String8 feed_text(FeedEntry *e) {
    return Str8(e->text, e->text_len);
}

/* an agent's steps are one a line */
internal u32 feed_steps(FeedEntry *e) {
    u32 steps = 1;
    for (u32 k = 0; k < e->text_len; k++) {
        if (e->text[k] == '\n') {
            steps++;
        }
    }
    return steps;
}

/* the button in the corner of the panel that folds it up, or opens it again */
internal void feed_fold_button(View *v, f32 bx, f32 by, f32 bs, b32 folded) {
    Gfx *g = v->g;
    if (mouse_in(v, bx, by, bs, bs)) {
        Gfx_Round(g, bx, by, bs, bs, U(v, CORNER), v->pal.hover);
    }
    String8 arrow = folded ? Str8Lit("\xe2\x96\xbe") : Str8Lit("\xe2\x96\xb4");
    g->text(g->ctx, Font_Sans, U(v, 12.5f), bx + bs * 0.3f, by + bs * 0.7f, arrow, v->pal.dim, 0);
    hot_add(v, bx, by, bs, bs, Hot_FeedFold, 0);
}

/* a note at the right of the title, left of the fold button */
internal void feed_note(View *v, f32 right, f32 y, String8 note, Color c) {
    Gfx *g = v->g;
    f32 nw = g->text_width(g->ctx, Font_Sans, U(v, 11.5f), note);
    g->text(g->ctx, Font_Sans, U(v, 11.5f), right - nw - U(v, 6), y + U(v, 19), note, c, 0);
}

/* a message's lines as they are shown, the first beside the name; `more`: there is a line under them to
 * show the rest of it, or no more than its beginning */
internal u32 feed_lines(View *v, u32 q, f32 w, f32 name_w, String8 *lines, b32 *more) {
    FeedEntry *e = &v->feed[q];
    f32 room = w - U(v, 60);
    String8 text = feed_text(e);
    if (e->first_len && !e->open)
        text.size = e->first_len;
    u32 max = e->open ? FEED_OPEN_LINES : FEED_MSG_LINES;
    u32 n = wrap_text(v, feed_wrap_font(v, q), U(v, 12.5f), text, room - name_w, room, lines, max + 1);
    *more = e->open || e->first_len || n > max;
    return Min(n, max);
}

/* how tall an entry is: a change one row, a message as many lines as it wraps to, open steps a line each */
internal f32 feed_entry_height(View *v, u32 q, f32 w) {
    Gfx *g = v->g;
    FeedEntry *e = &v->feed[q];
    f32 rh = U(v, 22), lh = U(v, 17), fs = U(v, 12.5f);
    if (e->kind == Feed_Act) {
        return e->open ? rh + feed_steps(e) * lh + U(v, 6) : rh;
    }
    if (e->kind == Feed_Change) {
        return rh;
    }
    String8 lines[FEED_OPEN_LINES + 1];
    f32 name_w = Min(U(v, 120), g->text_width(g->ctx, Font_Bold, fs, chat_says(v, e))) + U(v, 8);
    b32 more;
    u32 n = feed_lines(v, q, w, name_w, lines, &more);
    return U(v, 6) + lh * (f32)(Max(n, 1u) + more) + U(v, 6);
}

/* how long ago: now, 12s, 3m, 2h */
internal void age_text(f64 age, char *buf, usize size) {
    if (age < 5) {
        snprintf(buf, size, "%s", TRF("now"));
    } else if (age < 90) {
        snprintf(buf, size, TRF("%ds"), (int)age);
    } else if (age < 5400) {
        snprintf(buf, size, TRF("%dm"), (int)(age / 60));
    } else {
        snprintf(buf, size, TRF("%dh"), (int)(age / 3600));
    }
}

/* a change: "new" if the file is, its name, and where it is if there is room */
internal void feed_draw_change(View *v, FeedEntry *e, f32 x, f32 w, f32 tx, f32 baseline) {
    Gfx *g = v->g;
    f32 fs = U(v, 12.5f);
    u8 buf[160];
    String8 cut;
    /* what kind of change, in its colour: new, a size that went up or down, something gone */
    String8 word = e->change == Change_Grew              ? TR("grew ")
                   : e->change == Change_Shrank          ? TR("shrank ")
                   : e->change == Change_Removed         ? TR("removed ")
                   : e->fresh || e->change == Change_New ? TR("new ")
                                                         : Str8(0, 0);
    if (word.size) {
        Color c = e->change != Change_Plain && e->change < Change_Count ? v->pal.change[e->change] : v->pal.out;
        tx += g->text(g->ctx, Font_Bold, U(v, 11), tx, baseline, word, c, 0);
    }
    f32 name_w = text_fit(v, Font_Bold, fs, feed_name(e), x + w - tx - U(v, 12), &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Bold, fs, tx, baseline, cut, v->pal.ink, 0);
    f32 left = x + w - tx - name_w - U(v, 20); /* what is left for where it is */
    if (left > U(v, 30) && e->where_len) {
        text_fit(v, Font_Sans, fs * 0.94f, Str8(e->where, e->where_len), left, &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs * 0.94f, tx + name_w + U(v, 8), baseline, cut, v->pal.dim, 0);
    }
}

/* an agent's steps folded: on one line joined with dots; too long, whole
 * steps go from the front first, and only the newest alone is ever cut, at its end */
internal void feed_draw_steps_folded(View *v, FeedEntry *e, f32 at, f32 baseline, f32 right) {
    Gfx *g = v->g;
    f32 afs = U(v, 12.5f) * 0.94f;
    String8 all = feed_text(e);

    u8 joined[1400];
    usize n = 0;
    for (usize k = 0; k < all.size && n + 6 < sizeof(joined); k++) {
        if (all.str[k] == '\n') {
            MemCopy(joined + n, "  \xc2\xb7  ", 6);
            n += 6;
        } else {
            joined[n++] = all.str[k];
        }
    }
    String8 t = Str8(joined, n);

    f32 arrow = g->text_width(g->ctx, Font_Sans, afs, Str8Lit("  \xe2\x96\xb8"));
    f32 fit = right - at - arrow - U(v, 12);
    /* whole steps off the front, up to and past the next dot */
    while (g->text_width(g->ctx, Font_Sans, afs, t) > fit) {
        usize dot = 0;
        while (dot + 2 <= t.size && !MemMatch(t.str + dot, "\xc2\xb7", 2)) {
            dot++;
        }
        if (dot + 2 > t.size) {
            break;
        }
        t = Str8Skip(t, Min(t.size, dot + 4));
    }
    b32 dropped = t.size < n;
    if (dropped)
        fit -= g->text_width(g->ctx, Font_Sans, afs, Str8Lit("\xe2\x80\xa6 "));
    u8 buf[1400];
    text_fit(v, Font_Sans, afs, t, fit, &t, buf, sizeof(buf)); /* the newest alone: its beginning says what it is */

    if (dropped) {
        at += g->text(g->ctx, Font_Sans, afs, at, baseline, Str8Lit("\xe2\x80\xa6 "), v->pal.dim, 0);
    }
    at += g->text(g->ctx, Font_Sans, afs, at, baseline, t, v->pal.dim, 0);
    if (feed_steps(e) > 1) {
        g->text(g->ctx, Font_Sans, afs, at, baseline, Str8Lit("  \xe2\x96\xb8"), v->pal.dim, 0);
    }
}

/* an agent's steps open: how many, then each on its line, a click from its place */
internal void feed_draw_steps_open(View *v, u32 q, f32 x, f32 w, f32 tx, f32 ry, f32 at, f32 right) {
    Gfx *g = v->g;
    FeedEntry *e = &v->feed[q];
    f32 rh = U(v, 22), lh = U(v, 17), afs = U(v, 12.5f) * 0.94f;
    u8 buf[160];
    String8 cut;

    char count[32];
    int cl = snprintf(count, sizeof(count), "\xe2\x96\xbe  %u", feed_steps(e));
    g->text(g->ctx, Font_Sans, afs, at, ry + rh * 0.68f, Str8(count, cl), v->pal.dim, 0);
    hot_add(v, x, ry, w, rh, Hot_Feed, q);

    f32 sy = ry + rh;
    f32 step_x = tx + U(v, 12);
    String8 rest = feed_text(e);
    for (u32 k = 0; rest.size || k == 0; k++) {
        String8 step = Str8Eat(&rest, '\n');
        if (mouse_in(v, x, sy, w, lh)) {
            g->rect(g->ctx, x, sy, w, lh, v->pal.hover);
        }
        text_fit(v, Font_Sans, afs, step, right - step_x, &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, afs, step_x, sy + lh * 0.72f, cut, v->pal.dim, 0);
        if (k < 256) {
            hot_add(v, x, sy, w, lh, Hot_Step, (q << 8) | k);
        }
        sy += lh;
        if (!rest.size) {
            break;
        }
    }
}

/* what an agent is doing: quiet, its name and then its steps */
internal void feed_draw_act(View *v, u32 q, f32 x, f32 w, f32 tx, f32 ry) {
    Gfx *g = v->g;
    FeedEntry *e = &v->feed[q];
    f32 baseline = ry + U(v, 22) * 0.68f;
    f32 afs = U(v, 12.5f) * 0.94f;
    u8 buf[160];
    String8 cut;
    f32 name_w = text_fit(v, Font_Sans, afs, chat_says(v, e), U(v, 100), &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, afs, tx, baseline, cut, v->pal.dim, 0);

    f32 at = tx + name_w + U(v, 8);
    f32 right = x + w - U(v, 12);
    if (e->open) {
        feed_draw_steps_open(v, q, x, w, tx, ry, at, right);
    } else {
        feed_draw_steps_folded(v, e, at, baseline, right);
    }
}

/* a message: who (an agent in its colour, what someone asked in the other),
 * then what was said, its first line beside the name if it fits, the rest under */
internal void feed_draw_message(View *v, u32 q, f32 x, f32 w, f32 tx, f32 ry) {
    Gfx *g = v->g;
    FeedEntry *e = &v->feed[q];
    f32 lh = U(v, 17), fs = U(v, 12.5f);
    u8 buf[160];
    String8 cut;

    Color who_color = e->kind == Feed_Prompt ? v->pal.out : v->pal.in;
    String8 who = chat_says(v, e);
    f32 who_w = text_fit(v, Font_Bold, fs, who.size ? who : Str8Lit("?"), U(v, 120), &cut, buf, sizeof(buf));
    f32 first_y = ry + U(v, 6) + lh * 0.78f;
    g->text(g->ctx, Font_Bold, fs, tx, first_y, cut, who_color, 0);

    String8 lines[FEED_OPEN_LINES + 1];
    b32 more;
    u32 n = feed_lines(v, q, w, who_w + U(v, 8), lines, &more);
    for (u32 i = 0; i < n; i++) {
        f32 lx = i == 0 ? tx + who_w + U(v, 8) : tx;
        usize offset = (usize)(lines[i].str - e->text);
        md_line(v, fs, lx, first_y + lh * (f32)i, x + w - U(v, 12), lines[i], e->style + offset, v->pal.ink,
                (q << 12) + (u32)offset);
    }
    if (more)
        g->text(g->ctx, Font_Sans, U(v, 11.5f), tx, first_y + lh * (f32)n,
                e->open ? TR("\xe2\x96\xbe  less") : TR("\xe2\x96\xb8  more"), v->pal.dim, 0);
}

internal b32 feed_is_cut(View *v, u32 q, f32 w) {
    FeedEntry *e = &v->feed[q];
    if (e->kind == Feed_Change || e->kind == Feed_Act)
        return b_false;
    String8 lines[FEED_OPEN_LINES + 1];
    b32 more;
    f32 name_w = Min(U(v, 120), v->g->text_width(v->g->ctx, Font_Bold, U(v, 12.5f), chat_says(v, e))) + U(v, 8);
    feed_lines(v, q, w, name_w, lines, &more);
    return more;
}

/* one entry, at ry, hq tall */
internal void feed_draw_entry(View *v, u32 q, f32 x, f32 w, f32 ry, f32 hq) {
    Gfx *g = v->g;
    FeedEntry *e = &v->feed[q];
    f32 rh = U(v, 22);

    /* a place it leads to: lit under the mouse; new: a glow at its edge */
    f64 age = v->now - e->at;
    b32 linked = e->kind == Feed_Change || place_find(v, Str8(e->id, e->id_len)) != NONE;
    if (linked && mouse_in(v, x, ry, w, hq)) {
        g->rect(g->ctx, x, ry, w, hq, v->pal.hover);
    }
    f64 lit = e->kind == Feed_Change ? change_seconds(e->change) : GLOW_SECONDS;
    if (age < lit) {
        Color c = e->kind == Feed_Change && e->change < Change_Count ? v->pal.change[e->change] : v->pal.glow;
        g->rect(g->ctx, x, ry, U(v, 3), hq, Fade(c, (f32)(1 - age / lit)));
    }

    char when[24];
    age_text(age, when, sizeof(when));
    g->text(g->ctx, Font_Mono, U(v, 11), x + U(v, 12), ry + rh * 0.68f, Str8C(when), v->pal.dim, 0);

    /* open steps are clicked one by one; anything else as a whole, but for what lies on it */
    if (!(e->kind == Feed_Act && e->open))
        hot_add(v, x, ry, w, hq, Hot_Feed, q);

    f32 tx = x + U(v, 48);
    if (e->kind == Feed_Change) {
        feed_draw_change(v, e, x, w, tx, ry + rh * 0.68f);
    } else if (e->kind == Feed_Act) {
        feed_draw_act(v, q, x, w, tx, ry);
    } else {
        feed_draw_message(v, q, x, w, tx, ry);
        if (feed_is_cut(v, q, w))
            hot_add(v, x, ry + hq - U(v, 21), w, U(v, 21), Hot_FeedMore, q);
    }
}

/* the gap under the panel: dragged, it sets how the two panels share the side */
internal void split_gap(View *v, f32 x, f32 gy, f32 w) {
    Gfx *g = v->g;
    f32 gh = U(v, LEFT_GAP);
    b32 on = v->split_drag || mouse_in(v, x, gy - U(v, 2), w, gh + U(v, 4));
    if (on) {
        Color c = Fade(v->pal.dim, v->split_drag ? 0.9f : 0.6f);
        Gfx_Round(g, x + w / 2 - U(v, 22), gy + gh / 2 - U(v, 2), U(v, 44), U(v, 4), U(v, 2), c);
    }
    hot_add(v, x, gy - U(v, 2), w, gh + U(v, 4), Hot_Split, 0);
}

/* how far back it is: at the top, the oldest; held, it is dragged, or its track clicked */
internal void feed_scroll_bar(View *v, f32 x, f32 w, f32 top0, f32 track, u32 shown, u32 count, u32 back) {
    Gfx *g = v->g;
    f32 bar = Max(U(v, 18), track * shown / count);
    f32 top = top0 + (track - bar) * (1 - (f32)v->feed_up / (f32)back);
    v->fbar_top = top0;
    v->fbar_track = track;
    v->fbar_h = bar;
    v->fbar_back = back;
    f32 hx = x + w - U(v, 14);
    b32 on = v->fbar_drag || mouse_in(v, hx, top0, U(v, 14), track);
    f32 bw = on ? U(v, 6) : U(v, 3);
    Gfx_Round(g, x + w - U(v, 4) - bw, top, bw, bar, bw / 2, Fade(v->pal.dim, on ? 0.8f : 0.55f));
    hot_add(v, hx, top0, U(v, 14), track, Hot_FeedBar, 0);
}

internal void draw_feed(View *v) {
    Gfx *g = v->g;
    v->feed_w = 0;
    if (!log_shown(v) || (v->searching && !chat_on(v))) {
        return;
    }
    f32 rh = U(v, 22), w = left_w(v), x = U(v, 12), y = U(v, LEFT_TOP), fs = U(v, 12.5f);
    f32 bs = U(v, 22), bx = x + w - bs - U(v, 6), by = y + U(v, 4); /* the fold button */

    /* folded up: its title alone */
    if (v->feed_folded) {
        f32 h = U(v, 30);
        panel(v, x, y, w, h);
        v->feed_x = x;
        v->feed_y = y;
        v->feed_w = w;
        v->feed_h = h;
        if (chat_on(v))
            chat_draw_head(v, x, y, bx, b_false);
        else
            g->text(g->ctx, Font_Bold, U(v, 11.5f), x + U(v, 12), y + U(v, 19), TR("FOLLOWING"), v->pal.in, 0);
        if (v->feed_count && !chat_on(v)) {
            char note[32];
            int n = snprintf(note, sizeof(note), "%u", v->feed_count);
            feed_note(v, bx, y, Str8(note, n), v->pal.dim);
        }
        feed_fold_button(v, bx, by, bs, b_true);
        return;
    }

    /* a fixed share of the left side (see left_room), whatever it holds, so
     * nothing moves as entries come; the user sets it by dragging the gap
     * below it. The panel of the selection has the rest; folded, it is as
     * tall as its lines, and it is the log that has the rest. */
    f32 avail = left_room(v);
    f32 h = v->info_folded ? Max(U(v, 90), avail - info_folded_h(v) - U(v, LEFT_GAP))
                           : Clamp(U(v, 90), avail * v->split, Max(U(v, 90), avail - U(v, 140)));
    f32 foot = chat_foot_h(v, w);
    f32 room = Max(U(v, 40), h - U(v, 36) - foot); /* for the entries */

    /* those that are shown: all, but for other sessions' words while one is written to */
    u32 at[ArrayCount(v->feed)], count = 0;
    f32 heights[ArrayCount(v->feed)];
    for (u32 q = 0; q < v->feed_count; q++) {
        if (!chat_hides(v, &v->feed[q])) {
            at[count] = q;
            heights[count++] = feed_entry_height(v, q, w);
        }
    }

    /* scrolled back no further than where the oldest is at the top with the
     * room filled: past that, a turn of the wheel would only drop the newest */
    u32 fit = 0;
    f32 sum = 0;
    while (fit < count && (sum + heights[fit] <= room || !fit)) {
        sum += heights[fit++];
    }
    u32 back = count - fit;
    if (v->feed_up > back) {
        v->feed_up = back;
    }

    /* which are shown: from the newest in sight up, until the room is used */
    u32 end = count - v->feed_up, first = end;
    f32 used = 0;
    while (first > 0) {
        f32 hq = heights[first - 1];
        if (used + hq > room && first != end) {
            break;
        }
        used += hq;
        first--;
    }
    u32 shown = end - first;

    panel(v, x, y, w, h);
    v->surface.log = v->surface.now;
    v->feed_x = x;
    v->feed_y = y;
    v->feed_w = w;
    v->feed_h = h;
    if (!v->info_folded)
        split_gap(v, x, y + h, w);
    if (chat_any(v))
        chat_draw_head(v, x, y, bx, v->feed_up != 0);
    else
        g->text(g->ctx, Font_Bold, U(v, 11.5f), x + U(v, 12), y + U(v, 19), TR("FOLLOWING"), v->pal.in, 0);
    feed_fold_button(v, bx, by, bs, b_false);
    if (foot > 0)
        chat_draw_foot(v, x, y + h - foot, w);
    if (!count) {
        if (!chat_on(v))
            g->text(g->ctx, Font_Sans, fs, x + U(v, 12), y + U(v, 26) + rh * 0.68f,
                    TR("waiting for the first change\xe2\x80\xa6"), v->pal.dim, 0);
        chat_draw_menu(v, x, y + U(v, 26), w, h - U(v, 26));
        return;
    }

    /* newer ones below, or older ones to scroll back to */
    char note[64];
    int n = 0;
    if (v->feed_up) {
        n = snprintf(note, sizeof(note), TRF("%u newer below  \xe2\x86\x93"), v->feed_up);
    } else if (count > shown && !chat_any(v)) {
        n = snprintf(note, sizeof(note), TRF("%u  \xc2\xb7  scroll for older"), count);
    }
    if (n) {
        feed_note(v, bx, y, Str8(note, n), v->feed_up ? v->pal.out : v->pal.dim);
    }

    f32 ry = y + U(v, 26);
    g->clip(g->ctx, x, ry, w, room); /* one that is open may be taller than all of it */
    for (u32 k = first; k < end; k++) {
        feed_draw_entry(v, at[k], x, w, ry, heights[k]);
        ry += heights[k];
    }
    g->unclip(g->ctx);

    v->fbar_back = 0;
    if (back > 0) {
        feed_scroll_bar(v, x, w, y + U(v, 26), room, shown, count, back);
    }
    chat_draw_menu(v, x, y + U(v, 26), w, h - U(v, 26));
}

/* ---- pins ---- */

internal u32 pin_find(View *v, u32 node) {
    String8 id = N(v, node)->id;
    for (u32 k = 0; k < v->pin_count; k++)
        if (Str8Match(Str8(v->pins[k].id, v->pins[k].id_len), id))
            return k;
    return NONE;
}

/* all of them, for the application to keep with the project */
String8 View_Pins(View *v, Arena *arena) {
    Out o = OutMake();
    for (u32 k = 0; k < v->pin_count; k++) {
        OutStr(&o, Str8(v->pins[k].id, v->pins[k].id_len));
        OutStr(&o, Str8Lit("\t"));
        OutStr(&o, Str8(v->pins[k].note, v->pins[k].note_len));
        OutStr(&o, Str8Lit("\n"));
    }
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return text;
}

internal void pins_changed(View *v) {
    ArenaTemp t = ScratchGet(0, 0);
    command(v, VCmd_Pins, Str8(0, 0), 0, View_Pins(v, t.arena));
    ScratchRelease(t);
}

internal void pin_set(View *v, u32 node, String8 note, b32 keep_note) {
    u32 k = pin_find(v, node);
    if (k == NONE) {
        if (v->pin_count == ArrayCount(v->pins)) {
            View_Toast(v, TR("pin limit reached"), v->now);
            return;
        }
        String8 id = N(v, node)->id;
        if (id.size > sizeof(v->pins[0].id))
            return;
        k = v->pin_count++;
        MemCopy(v->pins[k].id, id.str, id.size);
        v->pins[k].id_len = (u32)id.size;
        v->pins[k].note_len = 0;
    }
    if (!keep_note) {
        v->pins[k].note_len = (u32)Min(note.size, sizeof(v->pins[k].note));
        MemCopy(v->pins[k].note, note.str, v->pins[k].note_len);
    }
    pins_changed(v);
}

internal void pin_remove(View *v, u32 k) {
    if (k >= v->pin_count)
        return;
    for (u32 i = k; i + 1 < v->pin_count; i++)
        v->pins[i] = v->pins[i + 1];
    v->pin_count--;
    pins_changed(v);
}

/* p: the selection gets a pin, or loses the one it has */
internal void pin_toggle(View *v, u32 node) {
    if (node == NONE) {
        View_Toast(v, TR("select a place to pin"), v->now);
        return;
    }
    u32 k = pin_find(v, node);
    if (k != NONE) {
        pin_remove(v, k);
        View_Toast(v, TR("unpinned"), v->now);
    } else {
        pin_set(v, node, Str8(0, 0), b_false);
        View_Toast(v, TR("pinned  \xc2\xb7  p lists pins"), v->now);
    }
}

internal void pin_note(View *v, u32 node) {
    if (node == NONE)
        return;
    u32 k = pin_find(v, node);
    hold(v, &v->prompt_node, node);
    v->searching = b_true;
    v->prompt = Prompt_Note;
    v->hit_count = 0;
    v->query_len = k != NONE ? Min(v->pins[k].note_len, (u32)sizeof(v->query) - 1) : 0;
    if (v->query_len)
        MemCopy(v->query, v->pins[k].note, v->query_len);
}

void View_SetPins(View *v, String8 pins) {
    v->pin_count = 0;
    while (pins.size && v->pin_count < ArrayCount(v->pins)) {
        String8 line = Str8Eat(&pins, '\n');
        String8 id = Str8Eat(&line, '\t');
        if (!id.size || id.size > sizeof(v->pins[0].id))
            continue;
        u32 k = v->pin_count++;
        MemCopy(v->pins[k].id, id.str, id.size);
        v->pins[k].id_len = (u32)id.size;
        v->pins[k].note_len = (u32)Min(line.size, sizeof(v->pins[k].note));
        MemCopy(v->pins[k].note, line.str, v->pins[k].note_len);
    }
}

u32 View_PinCount(View *v) {
    return v->pin_count;
}

internal String8 toast_shown(View *v, u8 *buf, usize size);

/* What the window shows that a test can check, `key value` a line, and where
 * to point to work it (the script's `state`). */
String8 View_State(View *v, Arena *arena) {
    Out o = OutMake();
    if (v->ix) {
        u32 total = 0, at = 0;
        for (u32 k = 0; k < v->use_count; k++) {
            if (!use_on(v, k) || !use_in(v, k))
                continue;
            total++;
            if (k == v->use_at)
                at = total;
        }
        OutF(&o, "uses %u\nuse_at %u\n", total, at);
        if (v->sel.at != NONE) {
            OutF(&o, "selected %.*s\n", Str8Expand(N(v, v->sel.at)->id));
            Node *sn = N(v, v->sel.at); /* its box in the index: as laid out, or as a source gave it */
            OutF(&o, "sel_box %.2f %.2f %.2f %.2f\n", sn->x, sn->y, sn->w, sn->h);
            /* where its middle is in the window */
            Box64 sb = cur_box(v, v->sel.at);
            OutF(&o, "sel_at %d %d\n", (int)((sb.x + sb.w / 2) * v->s + v->ox),
                 (int)((sb.y + sb.h / 2) * v->s + v->oy));
            if (v->heat && v->heat[v->sel.at] >= 0) /* with a tint on: how strong it is painted, 0 to 1 */
                OutF(&o, "sel_tint %.2f\n", v->heat[v->sel.at]);
            /* with a kind layer on, a box with no word of its own: the words in it, as its stripes are */
            if (v->kind_of && !v->kind_own[v->sel.at] && kind_words_in(v, v->sel.at)) {
                OutStr(&o, Str8Lit("sel_kinds"));
                u8 *share = &v->kind_share[(usize)v->sel.at * KIND_WORDS];
                for (u32 q = 0; q < KIND_WORDS && q < v->kind_count; q++) {
                    if (share[q])
                        OutF(&o, " %.*s", (int)v->kind_lens[q], (char *)v->kind_words[q]);
                }
                OutStr(&o, Str8Lit("\n"));
            }
        }
        /* the rows of line types, in their order; one the map has none of now ends in a dash */
        if (v->type_count) {
            OutStr(&o, Str8Lit("line_types"));
            for (u32 t = 0; t < v->type_count; t++)
                OutF(&o, " %.*s%s", Str8Expand(v->types[t]), v->type_here[t] ? "" : "-");
            OutStr(&o, Str8Lit("\n"));
        }
        /* by the last index, from the one before it: unchanged files, and changed ones as what they were */
        OutF(&o, "texts_carried %u %u\n", v->texts_carried, v->texts_old);
        OutF(&o, "layers_offered %u\n", v->layer_count);
        /* a tint that is on: the two ends of its legend, as they are written there */
        for (u32 k = 0; k < v->layer_count; k++) {
            if (v->layers[k].on && v->layers[k].drawing == Draw_Tint)
                OutF(&o, "layer_range %s%s%s\n", v->layers[k].lo, v->layers[k].hi[0] ? " " : "", v->layers[k].hi);
        }
        if (v->all_links)
            OutF(&o, "all_links %u\n", v->all_pairs); /* on: how many lines of them the last frame drew */
        /* with a kind layer on: its legend, each word and the colour it has */
        for (u32 q = 0; v->kind_of && q < v->kind_count; q++) {
            OutF(&o, "kind %.*s\t%s\n", (int)v->kind_lens[q], (char *)v->kind_words[q],
                 kind_colour_names[v->kind_colour[q] % KIND_WORDS]);
        }
        if (v->searching && v->prompt == Prompt_Search && v->query_len && !v->hit_count)
            OutF(&o, "search_none\nsearch_said %.*s\n", Str8Expand(no_hit_said(v)));
        find_state_said(v, &o);
        if (v->trouble_len)
            OutF(&o, "trouble %.*s\n", (int)v->trouble_len, (char *)v->trouble);
        if (v->tip.lines)
            OutF(&o, "tip %d %d %d %d %u\n", (int)v->tip.at_x, (int)v->tip.at_y, (int)v->tip.at_w, (int)v->tip.at_h,
                 v->tip.lines);
        if (v->toast_len) {
            OutF(&o, "refusal %d\n", v->toast_bad);
            OutF(&o, "toast %.*s\n", (int)v->toast_len, v->toast);
            u8 cut[sizeof(v->toast) + 4];
            String8 shown = v->g ? toast_shown(v, cut, sizeof(cut)) : Str8(0, 0);
            OutF(&o, "shown_toast %.0f of %.0f: %.*s\n",
                 v->g ? v->g->text_width(v->g->ctx, Font_Sans, U(v, 13), shown) : 0, v->W, Str8Expand(shown));
        }
        trail_state(v, &o);
        {
            u32 l0, b0, l1, b1;
            if (tsel_range(v, &l0, &b0, &l1, &b1)) {
                ArenaTemp t = ScratchGet(&arena, 1);
                String8 txt = tsel_text(v, t.arena);
                OutF(&o, "text_sel %u:%u %u:%u %llu\n", l0, b0, l1, b1, (unsigned long long)txt.size);
                ScratchRelease(t);
            }
            /* where the selection's code starts on the screen, and a row and a column's size */
            if (v->sel.at != NONE && N(v, v->sel.at)->first_child == NONE && N(v, v->sel.at)->ncol) {
                TextGeo tg = text_geo(v, v->sel.at, cur_box(v, v->sel.at));
                OutF(&o, "code %d %d %.2f %.2f\n", (int)(tg.x + 2 * tg.cell), (int)tg.top, tg.cell, tg.lh);
                OutF(&o, "text_columns %u %.2f %u\n", tg.ncol, (tg.colw + 4) * tg.cell, tg.rows);
            }
        }
        InfoShape f = { 0 }; /* nothing selected: info_shape leaves it as it is */
        info_shape(v, &f);
        if (f.h > 0)
            OutF(&o, "info_box %d %d\ninfo_right %d\n", (int)v->info_y, (int)v->info_h, (int)(v->info_x + v->info_w));
        for (u32 side = 0; f.sel && side < 2; side++) {
            char title[96];
            if (f.rows[side]) {
                side_title(v, side, side ? v->in_distinct : v->out_distinct, NONE, title, sizeof(title));
                OutF(&o, "info_count %s\n", title);
            }
        }
        if (f.none_in) {
            ArenaTemp t = ScratchGet(&o.arena, 1);
            OutF(&o, "info_said %.*s\n", Str8Expand(none_in_said(v, t.arena, b_false)));
            ScratchRelease(t);
        }
        OutF(&o, "info_rows %u\ninfo_code_rows %u\ninfo_folded %d\ninfo_over %d\ninfo_scroll %d\n", f.lists,
             f.code_rows, v->info_folded, (int)v->info_over, (int)v->info_scroll);
        if (v->info_over > 0)
            OutF(&o, "info_bar %d %d %d\n", (int)(v->info_x + v->info_w - U(v, 7)), (int)v->bar_top,
                 (int)(v->bar_top + v->bar_track));
        chat_state(v, &o);
        reader_state(v, &o);
        OutF(&o, "feed %u\nfeed_folded %d\nfeed_up %u\nsplit %.2f\n", v->feed_count, v->feed_folded, v->feed_up,
             v->split);
        if (v->feed_w > 0 && !v->feed_folded) {
            if (!v->info_folded)
                OutF(&o, "split_at %d %d\n", (int)(v->feed_x + v->feed_w / 2),
                     (int)(v->feed_y + v->feed_h + U(v, LEFT_GAP) / 2));
            OutF(&o, "feed_row %d %d\nfeed_h %d\n", (int)(v->feed_x + U(v, 120)),
                 (int)(v->feed_y + U(v, 26) + U(v, 11)), (int)v->feed_h);
            if (v->fbar_back)
                OutF(&o, "feed_bar %d %d %d\n", (int)(v->feed_x + v->feed_w - U(v, 7)), (int)v->fbar_top,
                     (int)(v->fbar_top + v->fbar_track));
        }
        if (v->feed_count) {
            u32 q = v->feed_count - 1, steps = 1;
            for (u32 k = 0; k < v->feed[q].text_len; k++)
                steps += v->feed[q].text[k] == '\n';
            char const *kinds[] = { "change", "say", "prompt", "act" };
            OutF(&o, "last %s %u %d\n", kinds[v->feed[q].kind & 3], steps, v->feed[q].open);
        }
        /* what of the selection's file differs from the last commit, and where the first mark is */
        if (v->sel.at != NONE && v->file_of[v->sel.at] != NONE) {
            FileText *ft = file_text(v, v->file_of[v->sel.at]);
            OutF(&o, "hunks %u\n", ft ? ft->hunk_count : 0);
            Node *n = N(v, v->sel.at);
            for (u32 h = 0; ft && h < ft->hunk_count; h++) {
                ProjHunk *hk = &ft->hunks[h];
                if (!hk->line0 || n->first_child != NONE || !n->ncol || hk->line0 < n->line0 || hk->line0 > n->line1)
                    continue;
                TextGeo t = text_geo(v, v->sel.at, cur_box(v, v->sel.at));
                if (!t.rows)
                    break;
                TextAt a = text_at(&t, hk->line0, 0);
                OutF(&o, "gutter %d %d\nold %u\n", (int)(t.x + (a.c * (t.colw + 4) + 1) * t.cell),
                     (int)(t.top + a.row * t.lh + t.lh / 2), (u32)hk->old.size);
                break;
            }
        }
        OutF(&o, "hover_diff %d\nhover_card %d\n", v->hover_diff != NONE, v->hover_ref != NONE);
        OutF(&o, "hover_cut %u\nlines %d\n", v->hover_cut.at != NONE ? v->hover_cut_line : 0, (int)v->lines);
        /* the arrows between columns: which way, to what line, where to click; and where the view is */
        for (u32 k = 0; k < v->turn_count; k++) {
            char text[64];
            int len;
            f32 lx, ly, w, h;
            turn_rect(v, k, &lx, &ly, &w, &h, text, &len);
            OutF(&o, "turn %s %u %d %d\n", v->turn[k].up ? "up" : "down", v->turn[k].line, (int)(lx + w / 2),
                 (int)(ly + h / 2));
        }
        if (v->sel.at != NONE) {
            char meta[400];
            int n = info_meta(v, v->sel.at, meta, sizeof(meta));
            OutF(&o, "info_meta %.*s\n", n, meta);
        }
        OutF(&o, "tilt %.2f\ntilt_button %d %d\nblocks %u\n", v->tilt, (int)(v->W - U(v, PANELS_BUTTON * 1.5f + 22)),
             (int)(v->H - U(v, PANELS_BUTTON / 2 + 6)), v->pick_count);
        if (v->pick_count) {
            /* the selection's block, else the nearest, and the middle of its top: a click there picks it */
            u32 k = v->pick_count - 1;
            for (u32 b = 0; b < v->pick_count; b++) {
                if (v->pick[b] == v->sel.at)
                    k = b;
            }
            f32 face[3][8], *q = face[0], *wall = face[1];
            block_faces(v, v->pick[k], face);
            OutF(&o, "block %.*s %d %d\n", Str8Expand(N(v, v->pick[k])->id), (int)((q[0] + q[2] + q[4] + q[6]) / 4),
                 (int)((q[1] + q[3] + q[5] + q[7]) / 4));
            OutF(&o, "block_wall %d %d\n", (int)((wall[0] + wall[2] + wall[4] + wall[6]) / 4),
                 (int)((wall[1] + wall[3] + wall[5] + wall[7]) / 4));
        }
        if (v->link_count) {
            Link *l = &v->links[0]; /* a point on the first line of the selection, halfway along */
            OutF(&o, "link_mid %d %d\n", (int)((l->ax + 2 * l->cx + l->bx) / 4),
                 (int)((l->ay + 2 * l->cy + l->by) / 4));
        }
        OutF(&o, "camera %d %d\n", (int)((v->W / 2 - v->ox) / v->s), (int)((v->H / 2 - v->oy) / v->s));
        if (v->sel.at != NONE) {
            f32 lit_a;
            Color lit_c;
            if (change_lit(v, v->sel.at, &lit_a, &lit_c))
                OutF(&o, "sel_change %s\n",
                     change_words[v->change[v->sel.at] < Change_Count ? v->change[v->sel.at] : 0]);
        }
        {
            /* the legend of change kinds: its rows, and where the first is */
            u32 rows = 0;
            for (u32 k = 0; k < Change_Count; k++)
                rows += kind_shown(v, k);
            if (rows)
                OutF(&o, "legend %u\n", rows);
            for (u32 k = 0; k < v->hot_count && rows; k++)
                if (v->hot[k].kind == Hot_Kind) {
                    OutF(&o, "legend_row %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2),
                         (int)(v->hot[k].y + v->hot[k].h / 2));
                    break;
                }
        }
        history_state(v, &o);
        editor_state(v, &o);
        if (v->stat_count) {
            /* a source's stats panel: its rows, the first's chart, and where that row is */
            OutF(&o, "stats %u\nstat_history %u\nstats_over %d\n", v->stat_count, v->stats[0].history_count,
                 (int)v->stats_over);
            for (u32 k = 0; k < v->hot_count; k++)
                if (v->hot[k].kind == Hot_Stat) {
                    OutF(&o, "stat_row %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2),
                         (int)(v->hot[k].y + v->hot[k].h / 2));
                    break;
                }
        }
        if (mini_fits(v) && v->mini_size != 2 && !v->panels_hidden) {
            f32 x, y, w, h;
            f64 k;
            mini_geo(v, &x, &y, &w, &h, &k);
            OutF(&o, "minimap %d %d %d %d\n", (int)x, (int)y, (int)w, (int)h);
        }
        OutF(&o, "panels_hidden %d\npanels_button %d %d\n", v->panels_hidden,
             (int)(v->W - U(v, PANELS_BUTTON / 2 + 14)), (int)(v->H - U(v, PANELS_BUTTON / 2 + 6)));
    }
    String8 s = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return s;
}

/* A pin stands on its place at any zoom: on the place itself, or on what
 * holds it while that is closed. Its note is beside it when there is one. */
internal void draw_pins(View *v) {
    Gfx *g = v->g;
    Color c = v->pal.kinds[5];
    for (u32 k = 0; k < v->pin_count; k++) {
        u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
        if (at == NONE)
            continue;
        u32 r = rep(v, at);
        Box64 b = cur_box(v, r);
        f32 x = (f32)((b.x + b.w) * v->s + v->ox), y = (f32)(b.y * v->s + v->oy);
        if (x < -40 || y < -40 || x > v->W + 40 || y > v->H + 40)
            continue;
        /* a head and a point, standing on the top right corner */
        f32 rr = U(v, 7), px = x - Min(rr * 1.4f, (f32)(b.w * v->s) / 2), py = y - rr * 0.4f;
        f32 thick = U(v, 2.5f);
        Gfx_Curve(g, px, py, px, py + rr, px, py + rr * 2.2f, thick, c);
        Gfx_Disc(g, px, py - rr * 0.2f, rr, c);
        Gfx_Disc(g, px, py - rr * 0.2f, rr * 0.38f, v->pal.panel);
        b32 over = mouse_in(v, px - rr * 1.4f, py - rr * 1.4f, rr * 2.8f, rr * 3.6f);
        hot_add(v, px - rr * 1.4f, py - rr * 1.4f, rr * 2.8f, rr * 3.6f, Hot_Pin, k);
        /* the note, or under the pointer the name of what is pinned */
        String8 text = Str8(v->pins[k].note, v->pins[k].note_len);
        if (!text.size && (over || r != at))
            text = display_name(v, at);
        if (text.size && (over || v->pins[k].note_len)) {
            f32 fs = U(v, 11.5f);
            u8 buf[140];
            String8 shown;
            f32 tw = text_fit(v, Font_Bold, fs, text, U(v, 220), &shown, buf, sizeof(buf));
            f32 lx = px + rr * 1.5f, ly = py - rr * 0.2f;
            Gfx_Round(g, lx, ly - fs * 0.8f, tw + fs, fs * 1.6f, fs * 0.4f, Fade(v->pal.panel, 0.94f));
            g->text(g->ctx, Font_Bold, fs, lx + fs * 0.5f, ly + fs * 0.36f, shown, c, 0);
        }
    }
}

/* ---- the lists (pins, where you have been): typing narrows them ---- */

internal i32 fuzzy(String8 q, String8 s);

/* how well what was typed is found in a row's words; below zero: not at all */
internal i32 list_score(View *v, String8 a, String8 b) {
    if (!v->list_len)
        return 0;
    u8 q[64], text[400];
    for (u32 i = 0; i < v->list_len; i++) {
        u8 c = v->list_query[i];
        q[i] = c >= 'A' && c <= 'Z' ? c + 32 : c;
    }
    usize n = Min(a.size, 250);
    MemCopy(text, a.str, n);
    text[n++] = ' ';
    usize m = Min(b.size, sizeof(text) - n);
    MemCopy(text + n, b.str, m);
    return fuzzy(Str8(q, v->list_len), Str8(text, n + m));
}

/* row `at` with score `sc` into the first `cap` rows: by score when `by_score`
 * (something is typed), else in the order they come */
internal void rank_in(u32 *rows, i32 *scores, u32 *count, u32 cap, u32 at, i32 sc, b32 by_score) {
    u32 pos = *count;
    while (by_score && pos > 0 && scores[pos - 1] < sc)
        pos--;
    if (pos >= cap)
        return;
    for (u32 j = Min(*count, cap - 1); j > pos; j--) {
        rows[j] = rows[j - 1];
        scores[j] = scores[j - 1];
    }
    rows[pos] = at;
    scores[pos] = sc;
    if (*count < cap)
        (*count)++;
}

/* the rows of an open list that what was typed leaves, the best first: indices of pins, or of history places */
internal u32 list_rows(View *v, u32 *rows, u32 cap) {
    u32 count = 0;
    i32 scores[64];
    if (cap > 64)
        cap = 64;
    if (v->pins_open) {
        for (u32 k = 0; k < v->pin_count; k++) {
            u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
            String8 name = at != NONE ? display_name(v, at) : Str8(v->pins[k].id, v->pins[k].id_len);
            i32 sc = list_score(v, name, Str8(v->pins[k].note, v->pins[k].note_len));
            if (sc >= 0)
                rank_in(rows, scores, &count, cap, k, sc, v->list_len > 0);
        }
    } else if (v->hist_open) {
        String8 last = { 0 };
        for (u32 i = v->hist.count; i-- > 0;) {
            String8 box = place_box(&v->hist.places[i]);
            if (!box.size || Str8Match(last, box))
                continue; /* the same place twice in a row is one row */
            u32 at = Idx_Find(v->ix, box);
            if (at == NONE)
                continue;
            last = box;
            i32 sc = list_score(v, display_name(v, at), where_of(v, at));
            if (sc >= 0)
                rank_in(rows, scores, &count, cap, i, sc, v->list_len > 0);
        }
    }
    return count;
}

internal void list_open(View *v, b32 pins) {
    if (!pins)
        history_keep(v); /* where one is now is in it */
    v->pins_open = pins;
    v->hist_open = !pins;
    v->list_len = 0;
    v->list_at = 0;
}

/* the row Enter takes (or the one clicked): go there */
internal void list_take(View *v, u32 row) {
    b32 pins = v->pins_open;
    v->pins_open = v->hist_open = b_false;
    if (pins) {
        u32 at = row < v->pin_count ? Idx_Find(v->ix, Str8(v->pins[row].id, v->pins[row].id_len)) : NONE;
        if (at != NONE)
            go_to(v, at, b_true);
    } else
        history_jump(v, row);
}

internal void draw_list(View *v) {
    Gfx *g = v->g;
    b32 pins = v->pins_open;
    u32 rows[24];
    u32 count = list_rows(v, rows, ArrayCount(rows));
    if (v->list_at >= count)
        v->list_at = count ? count - 1 : 0;
    f32 rh = U(v, 24), w = U(v, 460), h = Max(count, 1u) * rh + U(v, 96);
    f32 x = (v->W - w) / 2, y = Max(U(v, 60), (v->H - h) / 2);
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    panel(v, x, y, w, h);
    g->text(g->ctx, Font_Bold, U(v, 14), x + U(v, 16), y + U(v, 26), pins ? TR("Pins") : TR("History"), v->pal.ink, 0);
    /* what is typed */
    f32 qy = y + U(v, 36), qh = U(v, 26);
    Gfx_Round(g, x + U(v, 12), qy, w - U(v, 24), qh, U(v, CORNER), v->pal.hover);
    f32 tx = x + U(v, 24);
    if (v->list_len)
        tx +=
            g->text(g->ctx, Font_Sans, U(v, 13), tx, qy + qh * 0.68f, Str8(v->list_query, v->list_len), v->pal.ink, 0);
    else
        g->text(g->ctx, Font_Sans, U(v, 13), tx, qy + qh * 0.68f, TR("type to filter"), v->pal.dim, 0);
    if (fmod(v->now, 1.0) < 0.55)
        g->rect(g->ctx, tx + 1, qy + qh * 0.22f, Max(1, U(v, 1.5f)), qh * 0.56f, v->pal.ink);
    f32 ry = qy + qh + U(v, 6);
    if (!count) {
        String8 none = v->list_len ? TR("no matches")
                       : pins      ? TR("no pins yet  \xc2\xb7  s pins a place")
                                   : TR("empty");
        g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 24), ry + rh * 0.68f, none, v->pal.dim, 0);
    }
    /* the rows stand under the box: their words begin where its words do, and they end where it ends */
    f32 rx = x + U(v, 12), rw = w - U(v, 24);
    for (u32 q = 0; q < count; q++) {
        u32 k = rows[q];
        b32 on = q == v->list_at;
        f32 del = pins ? U(v, 26) : 0;
        if (pins) {
            u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
            String8 note = Str8(v->pins[k].note, v->pins[k].note_len);
            if (at == NONE)
                row(v, rx, ry, rw - del, Str8(v->pins[k].id, v->pins[k].id_len), TR("missing"), Hot_Pin, k, on);
            else
                row(v, rx, ry, rw - del, display_name(v, at), note.size ? note : where_of(v, at), Hot_Pin, k, on);
            /* take the pin away */
            f32 dx = rx + rw - del;
            b32 over = mouse_in(v, dx, ry, del, U(v, 22));
            if (on || over)
                g->rect(g->ctx, dx, ry, del, U(v, 22), v->pal.hover);
            f32 xw = g->text_width(g->ctx, Font_Sans, U(v, 14), Str8Lit("\xc3\x97"));
            g->text(g->ctx, Font_Sans, U(v, 14), dx + (del - xw) / 2, ry + U(v, 22) * 0.70f, Str8Lit("\xc3\x97"),
                    over ? v->pal.kinds[5] : v->pal.dim, 0);
            hot_add(v, dx, ry, del, U(v, 22), Hot_PinDel, k);
        } else {
            u32 at = Idx_Find(v->ix, place_box(&v->hist.places[k]));
            b32 here = k == v->hist.at && !v->hist.off;
            if (here)
                g->rect(g->ctx, rx, ry, U(v, 3), U(v, 22), v->pal.in);
            row(v, rx, ry, rw, display_name(v, at), where_of(v, at), Hot_Hist, k, on);
        }
        ry += rh;
    }
    g->text(g->ctx, Font_Sans, U(v, 12), x + U(v, 16), y + h - U(v, 12),
            pins ? TR("Enter or click: go  \xc2\xb7  Delete or \xc3\x97: unpin  \xc2\xb7  Esc: close")
                 : TR("Enter or click: go  \xc2\xb7  Esc: close"),
            v->pal.dim, 0);
}

/* a click on a row: one of a few values takes its next; one that is typed opens the box with what it is now */
internal void pick_setting(View *v, u32 k) {
    if (k >= v->setting_count)
        return;
    String8 key = Str8(v->settings[k].key, v->settings[k].key_len);
    if (!v->settings[k].text) {
        command(v, VCmd_Setting, key, 0, Str8(0, 0));
        return;
    }
    v->setting_at = k;
    v->searching = b_true;
    v->prompt = Prompt_Setting;
    v->query_len = Min(v->settings[k].value_len, (u32)sizeof(v->query) - 1);
    MemCopy(v->query, v->settings[k].value, v->query_len);
    v->hit_count = 0;
}

internal void draw_settings(View *v) {
    Gfx *g = v->g;
    f32 rh = U(v, 30), w = U(v, 640), h = v->setting_count * rh + U(v, 78);
    f32 x = (v->W - w) / 2, y = Max(U(v, 60), (v->H - h) / 2);
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    panel(v, x, y, w, h);
    g->text(g->ctx, Font_Bold, U(v, 14), x + U(v, 18), y + U(v, 28), TR("Settings"), v->pal.ink, 0);
    /* the values start after the longest name, in whatever language it is: a fixed place ran into them */
    f32 names_w = U(v, 72);
    for (u32 i = 0; i < v->setting_count; i++)
        names_w = Max(names_w,
                      g->text_width(g->ctx, Font_Bold, U(v, 13), Tr(Str8(v->settings[i].key, v->settings[i].key_len))) +
                          U(v, 16));
    f32 vx = x + U(v, 18) + names_w;
    for (u32 i = 0; i < v->setting_count; i++) {
        f32 ry = y + U(v, 44) + i * rh;
        if (mouse_in(v, x, ry, w, rh))
            g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
        String8 val = Str8(v->settings[i].value, v->settings[i].value_len);
        g->text(g->ctx, Font_Bold, U(v, 13), x + U(v, 18), ry + rh * 0.66f,
                Tr(Str8(v->settings[i].key, v->settings[i].key_len)), v->pal.ink, 0);
        if (!v->settings[i].text)
            val = Tr(val);
        u8 buf[260];
        String8 shown;
        f32 used = text_fit(v, Font_Mono, U(v, 12.5f), val.size ? val : Str8Lit("\xe2\x80\x94"), U(v, 230), &shown, buf,
                            sizeof(buf));
        g->text(g->ctx, Font_Mono, U(v, 12.5f), vx, ry + rh * 0.66f, shown, val.size ? v->pal.link : v->pal.dim, 0);
        f32 hx = vx + Max(used + U(v, 14), U(v, 120));
        text_fit(v, Font_Sans, U(v, 12.5f), Str8(v->settings[i].hint, v->settings[i].hint_len), x + w - hx - U(v, 14),
                 &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, U(v, 12.5f), hx, ry + rh * 0.66f, shown, v->pal.dim, 0);
        hot_add(v, x, ry, w, rh, Hot_Setting, i);
    }
    g->text(g->ctx, Font_Sans, U(v, 12), x + U(v, 18), y + h - U(v, 14), TR("click to change  \xc2\xb7  Esc to close"),
            v->pal.dim, 0);
}
