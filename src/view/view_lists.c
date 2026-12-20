/*
 * The log of changes, pins, and the lists of pins and of places looked at.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- the log of changes, while following ---- */

/* Under the search box: what changed and how long ago, the newest at the
 * bottom, older lines fading as they rise. A click goes there. */
internal void draw_feed(View *v) {
    Gfx *g = v->g;
    v->feed_w = 0;
    if (!v->follow || v->searching) return;
    f32 rh = U(v, 22), w = U(v, 340), x = U(v, 12), y = U(v, 58);
    u32 room = (u32)Max(3, Min(12.0f, (v->H * 0.42f) / rh));
    u32 shown = Min(v->feed_count, room);
    if (v->feed_up + shown > v->feed_count) v->feed_up = v->feed_count - shown;
    f32 h = Max(shown, 1u) * rh + U(v, 36);
    panel(v, x, y, w, h);
    v->feed_x = x; v->feed_y = y; v->feed_w = w; v->feed_h = h;
    g->text(g->ctx, Font_Bold, U(v, 11.5f), x + U(v, 12), y + U(v, 19), Str8Lit("CHANGES"), v->pal.in, 0);
    if (!shown) { g->text(g->ctx, Font_Sans, U(v, 12.5f), x + U(v, 12), y + U(v, 26) + rh * 0.68f, Str8Lit("waiting for the first one\xe2\x80\xa6"), v->pal.dim, 0); return; }
    /* how many there are, and how far back this is */
    {
        char note[64];
        int n = v->feed_up ? snprintf(note, sizeof(note), "%u newer below  \xe2\x86\x93", v->feed_up)
              : v->feed_count > shown ? snprintf(note, sizeof(note), "%u  \xc2\xb7  wheel for earlier", v->feed_count) : 0;
        if (n) {
            f32 nw = g->text_width(g->ctx, Font_Sans, U(v, 11.5f), Str8(note, n));
            g->text(g->ctx, Font_Sans, U(v, 11.5f), x + w - nw - U(v, 12), y + U(v, 19), Str8(note, n), v->feed_up ? v->pal.out : v->pal.dim, 0);
        }
    }
    f32 ry = y + U(v, 26);
    u32 end = v->feed_count - v->feed_up;
    for (u32 q = end - shown; q < end; q++) {
        f64 age = v->now - v->feed[q].at;
        char when[24];
        if (age < 5) snprintf(when, sizeof(when), "now");
        else if (age < 90) snprintf(when, sizeof(when), "%ds", (int)age);
        else if (age < 5400) snprintf(when, sizeof(when), "%dm", (int)(age / 60));
        else snprintf(when, sizeof(when), "%dh", (int)(age / 3600));
        if (mouse_in(v, x, ry, w, rh)) g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
        /* just arrived: lit, then it settles */
        if (age < GLOW_SECONDS) g->rect(g->ctx, x, ry, U(v, 3), rh, Fade(v->pal.glow, (f32)(1 - age / GLOW_SECONDS)));
        f32 fs = U(v, 12.5f);
        g->text(g->ctx, Font_Mono, U(v, 11), x + U(v, 12), ry + rh * 0.68f, Str8C(when), v->pal.dim, 0);
        f32 tx = x + U(v, 48);
        u8 buf[160]; String8 cut;
        if (v->feed[q].fresh) tx += g->text(g->ctx, Font_Bold, U(v, 11), tx, ry + rh * 0.68f, Str8Lit("new "), v->pal.out, 0);
        f32 used = text_fit(v, Font_Bold, fs, Str8(v->feed[q].name, v->feed[q].name_len), x + w - tx - U(v, 12), &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Bold, fs, tx, ry + rh * 0.68f, cut, v->pal.ink, 0);
        f32 left = x + w - tx - used - U(v, 20);
        if (left > U(v, 30) && v->feed[q].where_len) {
            text_fit(v, Font_Sans, fs * 0.94f, Str8(v->feed[q].where, v->feed[q].where_len), left, &cut, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, fs * 0.94f, tx + used + U(v, 8), ry + rh * 0.68f, cut, v->pal.dim, 0);
        }
        hot_add(v, x, ry, w, rh, Hot_Feed, q);
        ry += rh;
    }
    /* where this is in all of it */
    if (v->feed_count > shown) {
        f32 track = shown * rh, bar = Max(U(v, 14), track * shown / v->feed_count);
        f32 top = y + U(v, 26) + (track - bar) * (f32)(end - shown) / (f32)(v->feed_count - shown);
        g->rect(g->ctx, x + w - U(v, 5), top, U(v, 3), bar, Fade(v->pal.dim, 0.55f));
    }
}

/* ---- pins ---- */

internal u32 pin_find(View *v, u32 node) {
    String8 id = N(v, node)->id;
    for (u32 k = 0; k < v->pin_count; k++) if (Str8Match(Str8(v->pins[k].id, v->pins[k].id_len), id)) return k;
    return NONE;
}

/* all of them, for the application to keep with the project */
internal void pins_changed(View *v) {
    ArenaTemp scratch = ScratchGet(0, 0);
    Out o = { scratch.arena };
    u8 *start = scratch.arena->base + scratch.arena->pos;
    for (u32 k = 0; k < v->pin_count; k++) {
        OutStr(&o, Str8(v->pins[k].id, v->pins[k].id_len)); OutStr(&o, Str8Lit("\t"));
        OutStr(&o, Str8(v->pins[k].note, v->pins[k].note_len)); OutStr(&o, Str8Lit("\n"));
    }
    String8 text = Str8(start, (usize)(scratch.arena->base + scratch.arena->pos - start));
    command(v, VCmd_Pins, Str8(0, 0), 0, Str8Prefix(text, Min(text.size, 16000)));
    ScratchRelease(scratch);
}

internal void pin_set(View *v, u32 node, String8 note, b32 keep_note) {
    u32 k = pin_find(v, node);
    if (k == NONE) {
        if (v->pin_count == ArrayCount(v->pins)) { View_Toast(v, Str8Lit("that is as many pins as there are"), v->now); return; }
        String8 id = N(v, node)->id;
        if (id.size > sizeof(v->pins[0].id)) return;
        k = v->pin_count++;
        MemCopy(v->pins[k].id, id.str, id.size); v->pins[k].id_len = (u32)id.size;
        v->pins[k].note_len = 0;
    }
    if (!keep_note) {
        v->pins[k].note_len = (u32)Min(note.size, sizeof(v->pins[k].note));
        MemCopy(v->pins[k].note, note.str, v->pins[k].note_len);
    }
    pins_changed(v);
}

internal void pin_remove(View *v, u32 k) {
    if (k >= v->pin_count) return;
    for (u32 i = k; i + 1 < v->pin_count; i++) v->pins[i] = v->pins[i + 1];
    v->pin_count--;
    pins_changed(v);
}

/* p: the selection gets a pin, or loses the one it has */
internal void pin_toggle(View *v, u32 node) {
    if (node == NONE) { View_Toast(v, Str8Lit("select a place to pin"), v->now); return; }
    u32 k = pin_find(v, node);
    if (k != NONE) { pin_remove(v, k); View_Toast(v, Str8Lit("unpinned"), v->now); }
    else { pin_set(v, node, Str8(0, 0), b_false); View_Toast(v, Str8Lit("pinned  \xc2\xb7  P lists the pins"), v->now); }
}

internal void pin_note(View *v, u32 node) {
    if (node == NONE) return;
    u32 k = pin_find(v, node);
    v->prompt_node = node;
    v->searching = b_true; v->prompt = Prompt_Note; v->hit_count = 0;
    v->query_len = k != NONE ? Min(v->pins[k].note_len, (u32)sizeof(v->query) - 1) : 0;
    if (v->query_len) MemCopy(v->query, v->pins[k].note, v->query_len);
}

void View_SetPins(View *v, String8 pins) {
    v->pin_count = 0;
    while (pins.size && v->pin_count < ArrayCount(v->pins)) {
        String8 line = Str8Eat(&pins, '\n');
        String8 id = Str8Eat(&line, '\t');
        if (!id.size || id.size > sizeof(v->pins[0].id)) continue;
        u32 k = v->pin_count++;
        MemCopy(v->pins[k].id, id.str, id.size); v->pins[k].id_len = (u32)id.size;
        v->pins[k].note_len = (u32)Min(line.size, sizeof(v->pins[k].note));
        MemCopy(v->pins[k].note, line.str, v->pins[k].note_len);
    }
}

u32 View_PinCount(View *v) { return v->pin_count; }

/* A pin stands on its place at any zoom: on the place itself, or on what
 * holds it while that is closed. Its note is beside it when there is one. */
internal void draw_pins(View *v) {
    Gfx *g = v->g;
    Color c = v->pal.kinds[5];
    for (u32 k = 0; k < v->pin_count; k++) {
        u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
        if (at == NONE) continue;
        u32 r = rep(v, at);
        Box64 b = cur_box(v, r);
        f32 x = (f32)((b.x + b.w) * v->s + v->ox), y = (f32)(b.y * v->s + v->oy);
        if (x < -40 || y < -40 || x > v->W + 40 || y > v->H + 40) continue;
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
        if (!text.size && (over || r != at)) text = display_name(v, at);
        if (text.size && (over || v->pins[k].note_len)) {
            f32 fs = U(v, 11.5f);
            u8 buf[140]; String8 shown;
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
    if (!v->list_len) return 0;
    u8 q[64], text[400];
    for (u32 i = 0; i < v->list_len; i++) { u8 c = v->list_query[i]; q[i] = c >= 'A' && c <= 'Z' ? c + 32 : c; }
    usize n = Min(a.size, 250);
    MemCopy(text, a.str, n);
    text[n++] = ' ';
    usize m = Min(b.size, sizeof(text) - n);
    MemCopy(text + n, b.str, m);
    return fuzzy(Str8(q, v->list_len), Str8(text, n + m));
}

/* the rows of an open list that what was typed leaves, the best first: indices of pins, or of history places */
internal u32 list_rows(View *v, u32 *rows, u32 cap) {
    u32 count = 0;
    i32 scores[64];
    if (cap > 64) cap = 64;
    if (v->pins_open) {
        for (u32 k = 0; k < v->pin_count; k++) {
            u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
            String8 name = at != NONE ? display_name(v, at) : Str8(v->pins[k].id, v->pins[k].id_len);
            i32 sc = list_score(v, name, Str8(v->pins[k].note, v->pins[k].note_len));
            if (sc < 0) continue;
            u32 pos = count;
            while (v->list_len && pos > 0 && scores[pos-1] < sc) pos--;
            if (pos >= cap) continue;
            for (u32 j = Min(count, cap - 1); j > pos; j--) { rows[j] = rows[j-1]; scores[j] = scores[j-1]; }
            rows[pos] = k; scores[pos] = sc;
            if (count < cap) count++;
        }
    } else if (v->hist_open) {
        String8 last = {0};
        for (u32 i = v->hist_count; i-- > 0;) {
            if (!v->hist[i].sel.size || Str8Match(last, v->hist[i].sel)) continue;     /* the same place twice in a row is one row */
            u32 at = Idx_Find(v->ix, v->hist[i].sel);
            if (at == NONE) continue;
            last = v->hist[i].sel;
            i32 sc = list_score(v, display_name(v, at), where_of(v, at));
            if (sc < 0) continue;
            u32 pos = count;
            while (v->list_len && pos > 0 && scores[pos-1] < sc) pos--;
            if (pos >= cap) continue;
            for (u32 j = Min(count, cap - 1); j > pos; j--) { rows[j] = rows[j-1]; scores[j] = scores[j-1]; }
            rows[pos] = i; scores[pos] = sc;
            if (count < cap) count++;
        }
    }
    return count;
}

internal void list_open(View *v, b32 pins) {
    v->pins_open = pins; v->hist_open = !pins;
    v->list_len = 0; v->list_at = 0;
}

/* the row Enter takes (or the one clicked): go there */
internal void list_take(View *v, u32 row) {
    b32 pins = v->pins_open;
    v->pins_open = v->hist_open = b_false;
    if (pins) {
        u32 at = row < v->pin_count ? Idx_Find(v->ix, Str8(v->pins[row].id, v->pins[row].id_len)) : NONE;
        if (at != NONE) go_to(v, at, b_true);
    } else history_jump(v, row);
}

internal void draw_list(View *v) {
    Gfx *g = v->g;
    b32 pins = v->pins_open;
    u32 rows[24];
    u32 count = list_rows(v, rows, ArrayCount(rows));
    if (v->list_at >= count) v->list_at = count ? count - 1 : 0;
    f32 rh = U(v, 24), w = U(v, 460), h = Max(count, 1u) * rh + U(v, 96);
    f32 x = (v->W - w) / 2, y = Max(U(v, 60), (v->H - h) / 2);
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    panel(v, x, y, w, h);
    g->text(g->ctx, Font_Bold, U(v, 14), x + U(v, 16), y + U(v, 26), pins ? Str8Lit("Pins") : Str8Lit("Where you have been"), v->pal.ink, 0);
    /* what is typed */
    f32 qy = y + U(v, 36), qh = U(v, 26);
    Gfx_Round(g, x + U(v, 12), qy, w - U(v, 24), qh, U(v, 5), v->pal.hover);
    f32 tx = x + U(v, 24);
    if (v->list_len) tx += g->text(g->ctx, Font_Sans, U(v, 13), tx, qy + qh * 0.68f, Str8(v->list_query, v->list_len), v->pal.ink, 0);
    else g->text(g->ctx, Font_Sans, U(v, 13), tx, qy + qh * 0.68f, Str8Lit("type to narrow"), v->pal.dim, 0);
    if (fmod(v->now, 1.0) < 0.55) g->rect(g->ctx, tx + 1, qy + qh * 0.22f, Max(1, U(v, 1.5f)), qh * 0.56f, v->pal.ink);
    f32 ry = qy + qh + U(v, 6);
    if (!count) {
        String8 none = v->list_len ? Str8Lit("nothing like that") : pins ? Str8Lit("none yet: select a place and press p") : Str8Lit("nowhere yet: select a place, go to another");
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
            if (at == NONE) row(v, rx, ry, rw - del, Str8(v->pins[k].id, v->pins[k].id_len), Str8Lit("gone"), Hot_Pin, k, on);
            else row(v, rx, ry, rw - del, display_name(v, at), note.size ? note : where_of(v, at), Hot_Pin, k, on);
            /* take the pin away */
            f32 dx = rx + rw - del;
            b32 over = mouse_in(v, dx, ry, del, U(v, 22));
            if (on || over) g->rect(g->ctx, dx, ry, del, U(v, 22), v->pal.hover);
            f32 xw = g->text_width(g->ctx, Font_Sans, U(v, 14), Str8Lit("\xc3\x97"));
            g->text(g->ctx, Font_Sans, U(v, 14), dx + (del - xw) / 2, ry + U(v, 22) * 0.70f, Str8Lit("\xc3\x97"), over ? v->pal.kinds[5] : v->pal.dim, 0);
            hot_add(v, dx, ry, del, U(v, 22), Hot_PinDel, k);
        } else {
            u32 at = Idx_Find(v->ix, v->hist[k].sel);
            b32 here = k == v->hist_at || (v->hist_at == v->hist_count && at == v->sel);
            if (here) g->rect(g->ctx, rx, ry, U(v, 3), U(v, 22), v->pal.in);
            row(v, rx, ry, rw, display_name(v, at), where_of(v, at), Hot_Hist, k, on);
        }
        ry += rh;
    }
    g->text(g->ctx, Font_Sans, U(v, 12), x + U(v, 16), y + h - U(v, 12),
            pins ? Str8Lit("Enter or click: go there  \xc2\xb7  Delete or \xc3\x97: take the pin away  \xc2\xb7  Esc")
                 : Str8Lit("Enter or click: go there  \xc2\xb7  Esc"), v->pal.dim, 0);
}

/* a click on a row: one of a few values takes its next; one that is typed opens the box with what it is now */
internal void pick_setting(View *v, u32 k) {
    if (k >= v->setting_count) return;
    String8 key = Str8(v->settings[k].key, v->settings[k].key_len);
    if (!v->settings[k].text) { command(v, VCmd_Setting, key, 0, Str8(0, 0)); return; }
    v->setting_at = k;
    v->searching = b_true; v->prompt = Prompt_Setting;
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
    g->text(g->ctx, Font_Bold, U(v, 14), x + U(v, 18), y + U(v, 28), Str8Lit("Settings"), v->pal.ink, 0);
    for (u32 i = 0; i < v->setting_count; i++) {
        f32 ry = y + U(v, 44) + i * rh;
        if (mouse_in(v, x, ry, w, rh)) g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
        String8 val = Str8(v->settings[i].value, v->settings[i].value_len);
        g->text(g->ctx, Font_Bold, U(v, 13), x + U(v, 18), ry + rh * 0.66f, Str8(v->settings[i].key, v->settings[i].key_len), v->pal.ink, 0);
        u8 buf[260]; String8 shown;
        f32 used = text_fit(v, Font_Mono, U(v, 12.5f), val.size ? val : Str8Lit("\xe2\x80\x94"), U(v, 230), &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Mono, U(v, 12.5f), x + U(v, 90), ry + rh * 0.66f, shown, val.size ? v->pal.link : v->pal.dim, 0);
        f32 hx = x + U(v, 90) + Max(used + U(v, 14), U(v, 120));
        text_fit(v, Font_Sans, U(v, 12.5f), Str8(v->settings[i].hint, v->settings[i].hint_len), x + w - hx - U(v, 14), &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, U(v, 12.5f), hx, ry + rh * 0.66f, shown, v->pal.dim, 0);
        hot_add(v, x, ry, w, rh, Hot_Setting, i);
    }
    g->text(g->ctx, Font_Sans, U(v, 12), x + U(v, 18), y + h - U(v, 14),
            Str8Lit("click to change  \xc2\xb7  an empty value: what lopan does by itself  \xc2\xb7  Esc to close"), v->pal.dim, 0);
}
