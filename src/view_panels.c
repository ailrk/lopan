/*
 * The panels: search, info, lines and layers with the legend, the small map, help, settings.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- drawing: panels ---- */

/* What is under the pointer is decided once for a frame, and by the shapes that take the click. Each panel, menu and
 * editor is a surface, drawn one over another, the map under them all. What lies in one lights up only if none that is
 * drawn later has the pointer, too. Which has it is known when all is drawn: so a frame is drawn by what the last one
 * found, and once more, before it is shown, if that has changed (View_Draw) */
internal b32 hot_is_surface(u32 kind) {
    return kind == Hot_Panel || kind == Hot_EditorBody;
}

internal b32 hot_same(Hot const *a, Hot const *b) {
    return a->kind == b->kind && a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h;
}

internal Hot *hot_add(View *v, f32 x, f32 y, f32 w, f32 h, u32 kind, u32 arg) {
    if (v->hot_count == MAX_HOT)
        return 0;
    Hot *hot = &v->hot[v->hot_count++];
    hot->x = x;
    hot->y = y;
    hot->w = w;
    hot->h = h;
    hot->kind = kind;
    hot->arg = arg;
    if (hot_is_surface(kind)) {
        v->surface.now++;
        v->surface.reached |= hot_same(hot, &v->surface.pointed);
    }
    return hot;
}

/* something lies over what is being drawn, where the pointer is: the surface that has it comes later */
internal b32 mouse_covered(View *v) {
    return v->surface.pointed.w > 0 && !v->surface.reached;
}

/* the uppermost surface with something at x, y, of those just drawn, by its number; 0: the map */
internal u32 surface_at(View *v, f32 x, f32 y) {
    u32 over = 0, k = 0;
    for (u32 i = 0; i < v->hot_count; i++) {
        Hot *h = &v->hot[i];
        k += hot_is_surface(h->kind);
        if (x >= h->x && y >= h->y && x < h->x + h->w && y < h->y + h->h)
            over = k;
    }
    return over;
}

/* the same, by its shape: its number may be another when it is drawn again, as others come and go */
internal Hot surface_pointed(View *v) {
    u32 over = surface_at(v, v->mx, v->my);
    for (u32 i = 0, k = 0; over && i < v->hot_count; i++) {
        k += hot_is_surface(v->hot[i].kind);
        if (k == over)
            return v->hot[i];
    }
    return (Hot){ 0 };
}

internal b32 mouse_in(View *v, f32 x, f32 y, f32 w, f32 h) {
    return v->mx >= x && v->my >= y && v->mx < x + w && v->my < y + h && !mouse_covered(v);
}

internal void panel_ground(View *v, f32 x, f32 y, f32 w, f32 h) {
    Gfx *g = v->g;
    f32 r = U(v, CORNER);
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, r, v->pal.panel_line);
    Gfx_Round(g, x, y, w, h, r, v->pal.panel);
}

internal void panel(View *v, f32 x, f32 y, f32 w, f32 h) {
    panel_ground(v, x, y, w, h);
    hot_add(v, x, y, w, h, Hot_Panel, 0);
}

internal String8 type_word(String8 t) {
    if (Str8Match(t, Str8Lit("call")))
        return TR("calls");
    if (Str8Match(t, Str8Lit("use")))
        return TR("uses");
    if (Str8Match(t, Str8Lit("declare")))
        return TR("declares");
    if (Str8Match(t, Str8Lit("import")))
        return TR("imports");
    if (Str8Match(t, Str8Lit("cochange")))
        return TR("changed together");
    return t;
}

/* a row of a list: a name, then a dimmer note; returns the next y */
internal f32 row_ink(View *v, f32 x, f32 y, f32 w, String8 name, String8 note, u32 kind, u32 arg, b32 on, Color ink);
internal f32 row(View *v, f32 x, f32 y, f32 w, String8 name, String8 note, u32 kind, u32 arg, b32 on) {
    return row_ink(v, x, y, w, name, note, kind, arg, on, v->pal.ink);
}

internal f32 row_ink(View *v, f32 x, f32 y, f32 w, String8 name, String8 note, u32 kind, u32 arg, b32 on, Color ink) {
    Gfx *g = v->g;
    f32 fs = U(v, 13), rh = U(v, 22);
    b32 over = mouse_in(v, x, y, w, rh);
    if (on || over)
        g->rect(g->ctx, x, y, w, rh, v->pal.hover);
    u8 buf[512];
    String8 shown;
    f32 pad = U(v, 12);
    f32 used = text_fit(v, Font_Sans, fs, name, w - pad * 2, &shown, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, fs, x + pad, y + rh * 0.68f, shown, ink, 0);
    f32 room = w - pad * 2 - used - U(v, 8);
    if (note.size && room > U(v, 30)) {
        text_fit(v, Font_Sans, fs * 0.92f, note, room, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs * 0.92f, x + pad + used + U(v, 8), y + rh * 0.68f, shown, v->pal.dim, 0);
    }
    hot_add(v, x, y, w, rh, kind, arg);
    return y + rh;
}

internal String8 where_of(View *v, u32 i) {
    /* the file a node is in, or the directory a file is in; at the top it is in nothing but the map */
    u32 f = v->file_of[i];
    if (f != NONE && f != i)
        return N(v, f)->name;
    u32 p = N(v, i)->parent;
    return p != NONE && N(v, p)->parent != NONE ? N(v, p)->id : Str8(0, 0);
}

internal String8 prompt_dir(View *v) {
    /* the directory a new file goes into: the selected one, or the one the selection is in */
    u32 i = v->prompt_node.at;
    if (i == NONE || !v->ix)
        return Str8(0, 0);
    u32 f = v->file_of[i];
    u32 d = v->cls[i] == 0 ? i : N(v, f != NONE ? f : i)->parent;
    if (d == NONE || N(v, d)->parent == NONE)
        return Str8(0, 0);
    return N(v, d)->id;
}

/* The signs of the modes that are on (moving, following), beside the search box: whole where there is room up to the next
 * card, else each is its key alone, which stands before its words */
internal String8 mode_sign(u32 k, b32 whole) {
    String8 all = k == 0 ? TR("m  moving mode") : TR("f  following mode");
    usize end = Str8FindSubstr(all, Str8Lit("  "));
    return whole || end == STR8_NOT_FOUND ? all : Str8Prefix(all, end);
}
internal b32 mode_on(View *v, u32 k) {
    return k == 0 ? v->edit_mode : v->follow;
}
internal f32 mode_signs_w(View *v, b32 whole) {
    f32 w = 0;
    for (u32 k = 0; k < 2 && v->g; k++) /* (before the first frame nobody can measure) */
        if (mode_on(v, k))
            w += v->g->text_width(v->g->ctx, Font_Bold, U(v, 12), mode_sign(k, whole)) + U(v, 12) * 2 + U(v, 8);
    return w;
}

/* The search box and the lines-and-layers panel share the top. The box
 * gives way down to 160; narrower than that, the panel goes below it. */
internal f32 search_room(View *v) {
    return v->W - U(v, 12 + 12 + LAYERS_W + 12) - mode_signs_w(v, b_false);
}
internal f32 search_w(View *v) {
    return Clamp(U(v, 160), search_room(v), U(v, LEFT_W));
}
/* the follow log and the panel of the selection, under it: as wide as the
 * search box, unless that is too narrow to read them in */
internal f32 left_w(View *v) {
    return Max(search_w(v), Min(U(v, 300), v->W - U(v, 24)));
}
internal b32 layers_below(View *v) {
    return search_room(v) < U(v, 160);
}
/* a card was drawn there: in the row of the search box, it bounds the signs of the modes */
internal void top_card(View *v, f32 x, f32 y) {
    if (y < U(v, 12 + 36))
        v->cards_left = Min(v->cards_left, x);
}

internal void tip_ask(View *v, f32 x, f32 w, f32 ry, f32 rh, String8 text);

internal void draw_search(View *v) {
    Gfx *g = v->g;
    f32 x = U(v, 12), y = U(v, 12), w = search_w(v), bh = U(v, 36);
    b32 finding = v->searching && v->prompt == Prompt_Search;
    b32 no_match = finding && v->query_len && !v->hit_count && v->find_state == Ask_None;
    f32 rows_h = 0;
    if (finding && v->hit_count)
        rows_h = v->hit_count * U(v, 22) + U(v, 6);
    if (no_match)
        rows_h = U(v, 22) + U(v, 6); /* a line to say so */
    if (finding)
        rows_h += find_rows_h(v);
    f32 h = bh + rows_h;
    panel(v, x, y, w, h);
    hot_add(v, x, y, w, bh, Hot_Search, 0);
    f32 fs = U(v, 13.5f);
    if (v->searching) {
        f32 tx = x + U(v, 12);
        if (v->prompt != Prompt_Search) {
            u8 buf[300];
            String8 lead;
            if (v->prompt == Prompt_Rename)
                lead = TR("rename to  ");
            else if (v->prompt == Prompt_Note)
                lead = TR("pin note  ");
            else if (v->prompt == Prompt_Setting) {
                int n = snprintf((char *)buf, sizeof(buf), "%.*s  ", (int)v->settings[v->setting_at].key_len,
                                 (char *)v->settings[v->setting_at].key);
                lead = Str8(buf, n);
            } else {
                String8 d = prompt_dir(v);
                int n = snprintf((char *)buf, sizeof(buf), TRF("new file  %.*s%s"), (int)Min(d.size, 200),
                                 (char *)d.str, d.size ? "/" : "");
                lead = Str8(buf, n);
            }
            u8 cut[300];
            String8 shown;
            text_fit(v, Font_Sans, fs, lead, w * 0.6f, &shown, cut, sizeof(cut));
            tx += g->text(g->ctx, Font_Sans, fs, tx, y + bh * 0.64f, shown, v->pal.dim, 0);
        }
        TextBox b = query_box(v);
        f32 room = Max(U(v, 40), x + w - U(v, 14) - tx);
        f32 at = box_draw_line(v, &b, fs, tx, y + bh * 0.25f, bh * 0.5f, y + bh * 0.64f, room, v->pal.ink);
        if (caret_lit(v, &v->query_caret))
            g->rect(g->ctx, at + 1, y + bh * 0.25f, Max(1, U(v, 1.5f)), bh * 0.5f, v->pal.ink);
        f32 ry = y + bh;
        if (finding && !v->query_len && v->hit_count)
            g->text(g->ctx, Font_Sans, U(v, 12),
                    x + w - U(v, 12) - g->text_width(g->ctx, Font_Sans, U(v, 12), TR("recent")), y + bh * 0.64f,
                    TR("recent"), v->pal.dim, 0);
        if (finding)
            draw_hits(v, x, ry, w);
        if (no_match) {
            u8 cut[300];
            String8 shown;
            text_fit(v, Font_Sans, U(v, 13), no_hit_said(v), w - U(v, 24), &shown, cut, sizeof(cut));
            g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 12), ry + U(v, 22) * 0.68f, shown, v->pal.dim, 0);
        }
    } else {
        g->text(g->ctx, Font_Sans, fs, x + U(v, 12), y + bh * 0.64f, TR("Search   /"), v->pal.dim, 0);
    }
    f32 chip_x = x + w + U(v, 10);
    b32 whole = chip_x + mode_signs_w(v, b_true) <= v->cards_left;
    for (u32 k = 0; k < 2; k++) {
        if (!mode_on(v, k))
            continue;
        String8 t = mode_sign(k, whole);
        f32 ts = U(v, 12), tw = g->text_width(g->ctx, Font_Bold, ts, t), pad = U(v, 12);
        Gfx_Round(g, chip_x, y + U(v, 4), tw + pad * 2, U(v, 28), U(v, CORNER), k == 0 ? v->pal.out : v->pal.turn);
        g->text(g->ctx, Font_Bold, ts, chip_x + pad, y + U(v, 23), t, v->pal.panel, 0);
        if (!whole && mouse_in(v, chip_x, y + U(v, 4), tw + pad * 2, U(v, 28)))
            tip_ask(v, chip_x, tw + pad * 2, y + U(v, 4), U(v, 28), mode_sign(k, b_true));
        chip_x += tw + pad * 2 + U(v, 8);
    }
}

/* an edge type a layer brought is shown with the layers, not among the code's own */
internal b32 type_is_layer(View *v, u32 t) {
    for (u32 k = 0; k < v->layer_count; k++)
        if (v->layers[k].drawing == Draw_Lines && Str8Match(v->types[t], layer_name(v, k)))
            return b_true;
    return b_false;
}

internal String8 type_about(String8 t) {
    if (Str8Match(t, Str8Lit("call")))
        return TR("A function calls another.");
    if (Str8Match(t, Str8Lit("use")))
        return TR("A name is mentioned: a type, a constant, a variable.");
    if (Str8Match(t, Str8Lit("import")))
        return TR("A file includes or imports another.");
    if (Str8Match(t, Str8Lit("declare")))
        return TR("A header declares what is defined elsewhere.");
    if (Str8Match(t, Str8Lit("cochange")))
        return TR("Files that were changed in the same commits.");
    return Str8(0, 0);
}

/* ---- tips ----
 * A word on what a row of a panel is, while the pointer is on the row. A
 * panel asks for one (tip_ask); it is drawn when everything else is, over
 * all of it (draw_tip_asked) */

#define TIP_W     430 /* some 65 letters to a line */
#define TIP_LINES 8   /* more than that is not said */

/* for the row of height rh, from ry down, of the panel at x, w wide */
internal void tip_ask(View *v, f32 x, f32 w, f32 ry, f32 rh, String8 text) {
    v->tip.len = (u32)text_cut(text, sizeof(v->tip.text));
    MemCopy(v->tip.text, text.str, v->tip.len);
    v->tip.x = x;
    v->tip.w = w;
    v->tip.row_y = ry;
    v->tip.row_h = rh;
}

/* how much of a text goes on a line `room` wide: to a space, else behind a
 * sign that parts it (a path's /), else as many letters as fit */
internal usize tip_line_end(View *v, f32 fs, String8 text, f32 room) {
    Gfx *g = v->g;
    usize to = 0, space = 0, sign = 0;
    while (to < text.size) {
        usize next = to + 1;
        while (next < text.size && (text.str[next] & 0xc0) == 0x80)
            next++;
        if (g->text_width(g->ctx, Font_Sans, fs, Str8Prefix(text, next)) > room)
            break;
        if (text.str[to] == ' ')
            space = to;
        if (text.str[to] == '/' || text.str[to] == ',' || text.str[to] == '=' || text.str[to] == ':')
            sign = next;
        to = next;
    }
    if (to == text.size || (to < text.size && text.str[to] == ' '))
        return to;
    if (space)
        return space;
    return sign ? sign : Max(to, (usize)1);
}

/* the text in lines no wider than `room`; its last ends in ... if there is more than TIP_LINES. How many */
internal u32 tip_wrap(View *v, Arena *arena, f32 fs, String8 text, f32 room, String8 *lines, f32 *widest) {
    Gfx *g = v->g;
    u32 n = 0;
    *widest = 0;
    while (text.size && n < TIP_LINES) {
        String8 line = Str8Eat(&text, '\n');
        do {
            usize to = tip_line_end(v, fs, line, room);
            String8 piece = Str8Prefix(line, to);
            line = Str8Skip(line, to);
            while (line.size && line.str[0] == ' ')
                line = Str8Skip(line, 1);
            b32 last = n + 1 == TIP_LINES && (line.size || text.size);
            if (last) {
                String8 more = Str8Lit("\xe2\x80\xa6");
                usize fits = tip_line_end(v, fs, piece, room - g->text_width(g->ctx, Font_Sans, fs, more));
                piece = Str8Cat2(arena, Str8Prefix(piece, fits), more);
            }
            lines[n++] = piece;
            *widest = Max(*widest, g->text_width(g->ctx, Font_Sans, fs, piece));
        } while (line.size && n < TIP_LINES);
    }
    return n;
}

/* Beside its panel: at the left, or the right, as there is room; in a window
 * with too little at both, under its row or over it. Never over the row
 * itself, nor out of the window */
internal void draw_tip_asked(View *v) {
    String8 text = Str8(v->tip.text, v->tip.len);
    v->tip.len = 0;
    v->tip.lines = 0;
    Hot *on = hot_at(v, v->mx, v->my);
    b32 row = on && (on->kind == Hot_Stat || on->kind == Hot_Kind || on->kind == Hot_Layer || on->kind == Hot_VLayer ||
                     on->kind == Hot_FindOnly || on->kind == Hot_FindAll || on->kind == Hot_EditorPlace ||
                     on->kind == Hot_ReaderSign);
    if (!text.size || !row || v->down)
        return; /* (something else is over the row) */
    Gfx *g = v->g;
    f32 fs = U(v, 12.5f), pad = U(v, 10), lh = U(v, 17), gap = U(v, 10), edge = U(v, 8);
    /* a row of the editor is as wide as that is: under its button, not beside it */
    b32 in_editor = on->kind == Hot_EditorPlace || on->kind == Hot_FindOnly || on->kind == Hot_FindAll;
    f32 W = in_editor ? v->full_w : v->W, H = in_editor ? v->full_h : v->H;
    f32 at_left = v->tip.x - gap - edge - pad * 2, at_right = W - edge - (v->tip.x + v->tip.w + gap) - pad * 2;
    f32 most = U(v, TIP_W), least = Min(most, U(v, 180));
    ArenaTemp t = ScratchGet(0, 0);
    String8 lines[TIP_LINES];
    f32 widest;
    b32 beneath = in_editor || (at_left < least && at_right < least);
    f32 room = beneath ? Min(most, W - edge * 2 - pad * 2) : Min(most, at_left);
    u32 count = tip_wrap(v, t.arena, fs, text, Max(room, U(v, 40)), lines, &widest);
    /* it has fewer lines at the right, and there is room for them */
    b32 right = !beneath && at_left < most && at_right > at_left;
    if (right)
        count = tip_wrap(v, t.arena, fs, text, Min(most, at_right), lines, &widest);
    f32 w = widest + pad * 2, h = count * lh + pad * 1.4f;
    f32 x = right ? v->tip.x + v->tip.w + gap : v->tip.x - gap - w;
    f32 y = v->tip.row_y + v->tip.row_h / 2 - h / 2;
    if (beneath) {
        x = v->tip.x + v->tip.w - w;
        y = v->tip.row_y + v->tip.row_h + U(v, 4);
        if (y + h > H - edge)
            y = v->tip.row_y - h - U(v, 4);
    }
    x = Clamp(edge, x, Max(edge, W - w - edge));
    y = Clamp(edge, y, Max(edge, H - h - edge));
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, CORNER), v->pal.panel_line);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), v->pal.panel);
    for (u32 i = 0; i < count; i++)
        g->text(g->ctx, Font_Sans, fs, x + pad, y + pad * 0.7f + (i + 0.72f) * lh, lines[i], v->pal.ink, 0);
    v->tip.lines = count;
    v->tip.at_x = x;
    v->tip.at_y = y;
    v->tip.at_w = w;
    v->tip.at_h = h;
    ScratchRelease(t);
}

/* What the colours of the layer that is on mean, under the panel: made
 * from what its line in the table says, the same for every layer. */
/* how many rows a layer's legend has, as it is drawn */
internal u32 legend_rows(View *v, u8 drawing, b32 one_value) {
    switch (drawing) {
    case Draw_Kind:
        return Max(v->kind_count, 1u);
    case Draw_Tint:
        return one_value ? 1 : 2;
    case Draw_Lines:
        return 4;
    default:
        return 1;
    }
}

internal void draw_legend(View *v, f32 x, f32 y, f32 w) {
    Gfx *g = v->g;
    u32 k = 0;
    while (k < v->layer_count && !v->layers[k].on)
        k++;
    if (k == v->layer_count)
        return;
    f32 pad = U(v, 12), fs = U(v, 12.5f), lh = U(v, 17), rh = U(v, 21);
    /* what it shows, broken to the width: all of it (160 bytes at most, in a narrow card) */
    String8 lines[14];
    u32 count = wrap_text(v, Font_Sans, fs, Tr(Str8(v->layers[k].about, v->layers[k].about_len)), w - pad * 2,
                          w - pad * 2, lines, ArrayCount(lines));
    u8 d = v->layers[k].drawing;
    b32 one = v->layers[k].lo[0] && !v->layers[k].hi[0]; /* a tint with one value: no range, and neither end's word */
    u32 rows = legend_rows(v, d, one);
    f32 h = U(v, 30) + count * lh + (d == Draw_Tint && !one ? U(v, 22) : 0) + rows * rh + U(v, 8);
    panel(v, x, y, w, h);
    top_card(v, x, y);
    v->layers_bottom = y + h;
    f32 ty = y + U(v, 21);
    {
        u8 tb[80];
        String8 ts;
        text_fit(v, Font_Bold, U(v, 13), Tr(layer_name(v, k)), w - pad * 2, &ts, tb, sizeof(tb));
        g->text(g->ctx, Font_Bold, U(v, 13), x + pad, ty, ts, v->pal.ink, 0);
    }
    for (u32 i = 0; i < count; i++) {
        ty += lh;
        g->text(g->ctx, Font_Sans, fs, x + pad, ty, lines[i], v->pal.dim, 0);
    }
    ty += U(v, 10);
    u8 buf[120];
    String8 shown;
    if (d == Draw_Tint && one) {
        f32 bs = U(v, 11), by = ty + (rh - bs) / 2 - U(v, 2);
        g->rect(g->ctx, x + pad, by, bs, bs, v->pal.file);
        Gfx_Frame(g, x + pad, by, bs, bs, 1, v->pal.panel_line);
        /* as its boxes are painted, from afar and near: so pale a fill alone looks like none */
        Color c = v->heat_style == 2 ? v->pal.kinds[5] : v->pal.heat;
        f32 alpha = v->heat_style == 2 ? 0.08f : 0.05f;
        layer_wash(v, x + pad, by, bs, bs, c, alpha, 0);
        layer_wash(v, x + pad, by, bs, bs, c, alpha, 1);
        g->text(g->ctx, Font_Sans, fs, x + pad + bs + U(v, 8), ty + rh * 0.55f, Str8C(v->layers[k].lo), v->pal.ink, 0);
    } else if (d == Draw_Tint) {
        /* the colours from the lowest to the highest, as they are painted */
        f32 bw = w - pad * 2, bh = U(v, 12);
        u32 steps = 24;
        g->rect(g->ctx, x + pad, ty, bw, bh, v->pal.file);
        for (u32 i = 0; i < steps; i++) {
            f32 t = (f32)i / (f32)(steps - 1);
            if (v->layers[k].style == 1)
                t = 1 - t;
            Color c = v->heat_style == 2
                          ? Fade(t < 0.5f ? v->pal.kinds[0] : v->pal.kinds[5], 0.08f + 0.55f * fabsf(t - 0.5f) * 2)
                          : Fade(v->pal.heat, 0.05f + 0.62f * t * t);
            g->rect(g->ctx, x + pad + bw * i / steps, ty, bw / steps + 1, bh, c);
        }
        Gfx_Frame(g, x + pad, ty, bw, bh, 1, v->pal.panel_line);
        ty += U(v, 22);
        for (u32 end = 0; end < 2; end++) {
            char text[100];
            String8 word =
                Tr(end ? Str8(v->layers[k].high, v->layers[k].high_len) : Str8(v->layers[k].low, v->layers[k].low_len));
            int n = snprintf(text, sizeof(text), "%s  %.*s", end ? v->layers[k].hi : v->layers[k].lo,
                             (int)Min(word.size, 60), (char *)word.str);
            f32 bs = U(v, 11), by = ty + (rh - bs) / 2 - U(v, 2);
            f32 t = end ? 1 : 0;
            if (v->layers[k].style == 1)
                t = 1 - t;
            g->rect(g->ctx, x + pad, by, bs, bs, v->pal.file);
            g->rect(g->ctx, x + pad, by, bs, bs,
                    v->heat_style == 2 ? Fade(t < 0.5f ? v->pal.kinds[0] : v->pal.kinds[5], 0.63f)
                                       : Fade(v->pal.heat, 0.05f + 0.62f * t * t));
            Gfx_Frame(g, x + pad, by, bs, bs, 1, v->pal.panel_line);
            text_fit(v, Font_Sans, fs, Str8(text, n), w - pad * 2 - bs - U(v, 8), &shown, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, fs, x + pad + bs + U(v, 8), ty + rh * 0.55f, shown, v->pal.ink, 0);
            ty += rh;
        }
    } else if (d == Draw_Kind) {
        for (u32 q = 0; q < v->kind_count; q++) {
            f32 bs = U(v, 11), by = ty + (rh - bs) / 2 - U(v, 2);
            g->rect(g->ctx, x + pad, by, bs, bs, v->pal.file);
            g->rect(g->ctx, x + pad, by, bs, bs, Fade(kind_color(v, q), 0.30f));
            Gfx_Frame(g, x + pad, by, bs, bs, 1, v->pal.panel_line);
            text_fit(v, Font_Sans, fs, Str8(v->kind_words[q], v->kind_lens[q]), w - pad * 2 - bs - U(v, 8), &shown, buf,
                     sizeof(buf));
            g->text(g->ctx, Font_Sans, fs, x + pad + bs + U(v, 8), ty + rh * 0.55f, shown, v->pal.ink, 0);
            ty += rh;
        }
        if (!v->kind_count)
            g->text(g->ctx, Font_Sans, fs, x + pad, ty + rh * 0.55f, TR("nothing to show here"), v->pal.dim, 0);
    } else if (d == Draw_Mark) {
        f32 bs = U(v, 11), by = ty + (rh - bs) / 2 - U(v, 2);
        Gfx_Frame(g, x + pad, by, bs, bs, U(v, 2), v->pal.mark);
        char text[60];
        int n = snprintf(text, sizeof(text), TRF("marked: %s"), v->layers[k].range[0] ? v->layers[k].range : "0");
        text_fit(v, Font_Sans, fs, Str8(text, n), w - pad * 2 - bs - U(v, 8), &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs, x + pad + bs + U(v, 8), ty + rh * 0.55f, shown, v->pal.ink, 0);
    } else {
        Gfx_Curve(g, x + pad, ty + rh * 0.7f, x + pad + U(v, 30), ty - U(v, 2), x + pad + U(v, 60), ty + rh * 0.7f,
                  U(v, 2.5f), v->pal.mark);
        Gfx_Disc(g, x + pad + U(v, 60), ty + rh * 0.7f, U(v, 3.5f), v->pal.mark);
        ty += rh + U(v, 4);
        g->text(g->ctx, Font_Sans, fs, x + pad, ty + lh * 0.3f, TR("Select a file to see lines"), v->pal.ink, 0);
        g->text(g->ctx, Font_Sans, fs, x + pad, ty + lh * 1.3f, TR("to the files linked to it."), v->pal.ink, 0);
        g->text(g->ctx, Font_Sans, fs, x + pad, ty + lh * 2.3f, TR("Code lines are hidden."), v->pal.ink, 0);
    }
}

internal void draw_layers(View *v) {
    Gfx *g = v->g;
    u32 rows = 0, extra = v->layer_count;
    for (u32 t = 0; t < v->type_count; t++)
        if (!type_is_layer(v, t))
            rows++;
    if (v->hub_count)
        rows++;
    if (rows)
        rows++; /* every link at once */
    v->layers_bottom = 0;
    if (!rows && !extra)
        return;
    f32 rh = U(v, 22), w = U(v, LAYERS_W), head = U(v, 26);
    f32 h = head + (rows + extra) * rh + U(v, 8) + (extra && rows ? U(v, 9) : 0);
    f32 x = v->W - w - U(v, 12), y = layers_below(v) ? U(v, 12 + 36 + 10) : U(v, 12);
    /* its title folds it away: only what is on stays named */
    if (v->panel_folded) {
        u32 on = 0;
        for (u32 k = 0; k < v->layer_count; k++)
            if (v->layers[k].on)
                on++;
        Unused(on);
        panel(v, x, y, w, head + U(v, 2));
        top_card(v, x, y);
        if (mouse_in(v, x, y, w, head))
            g->rect(g->ctx, x, y, w, head + U(v, 2), v->pal.hover);
        g->text(g->ctx, Font_Sans, U(v, 12.5f), x + U(v, 12), y + head * 0.68f, TR("Lines and layers"), v->pal.dim, 0);
        g->text(g->ctx, Font_Sans, U(v, 12.5f), x + w - U(v, 22), y + head * 0.68f, Str8Lit("\xe2\x96\xb8"), v->pal.dim,
                0);
        hot_add(v, x, y, w, head + U(v, 2), Hot_Fold, 0);
        v->layers_bottom = y + head + U(v, 2);
        draw_legend(v, x, y + head + U(v, 10), w);
        return;
    }
    panel(v, x, y, w, h);
    top_card(v, x, y);
    v->layers_bottom = y + h;
    if (mouse_in(v, x, y, w, head))
        g->rect(g->ctx, x, y, w, head, v->pal.hover);
    g->text(g->ctx, Font_Sans, U(v, 12.5f), x + U(v, 12), y + head * 0.68f, TR("Lines and layers"), v->pal.dim, 0);
    g->text(g->ctx, Font_Sans, U(v, 12.5f), x + w - U(v, 22), y + head * 0.68f, Str8Lit("\xe2\x96\xbe"), v->pal.dim, 0);
    hot_add(v, x, y, w, head, Hot_Fold, 0);
    y += head - U(v, 4);
    h -= head - U(v, 4);
    String8 tip = { 0 };
    f32 tip_y = 0;
    u32 row = 0;
    u32 line_rows = rows;
    for (u32 i = 0; i <= v->type_count + 1 && line_rows; i++) {
        /* the last rows are not edge types: the things everything uses, and every link drawn at once */
        b32 hubs = i == v->type_count;
        b32 whole = i == v->type_count + 1;
        if (whole) {
            f32 ry = y + U(v, 6) + row++ * rh, bs = U(v, 12);
            if (mouse_in(v, x, ry, w, rh)) {
                g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
                tip = TR("Every link of the map, not only the selection's (L).");
                tip_y = ry;
            }
            f32 bx = x + U(v, 12), by = ry + (rh - bs) / 2;
            Gfx_Round(g, bx, by, bs, bs, U(v, CORNER), v->all_links ? v->pal.ink : v->pal.panel_line);
            if (!v->all_links)
                Gfx_Round(g, bx + 1.5f, by + 1.5f, bs - 3, bs - 3, 0, v->pal.panel);
            g->text(g->ctx, Font_Sans, U(v, 13), bx + bs + U(v, 8), ry + rh * 0.68f, TR("all at once"), v->pal.dim, 0);
            hot_add(v, x, ry, w, rh, Hot_Layer, i);
            continue;
        }
        if (hubs ? !v->hub_count : type_is_layer(v, i))
            continue;
        b32 on = hubs ? v->show_hubs : v->type_on[i];
        f32 ry = y + U(v, 6) + row++ * rh, bs = U(v, 12);
        if (mouse_in(v, x, ry, w, rh)) {
            g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
            tip = hubs ? TR("Names used almost everywhere, hidden.") : type_about(v->types[i]);
            tip_y = ry;
        }
        f32 bx = x + U(v, 12), by = ry + (rh - bs) / 2;
        Gfx_Round(g, bx, by, bs, bs, U(v, CORNER), on ? v->pal.turn : v->pal.panel_line);
        if (!on)
            Gfx_Round(g, bx + 1.5f, by + 1.5f, bs - 3, bs - 3, 0, v->pal.panel);
        char buf[64];
        String8 word = type_word(v->types[hubs ? 0 : i]);
        if (hubs)
            word = Str8(buf, snprintf(buf, sizeof(buf), TRF("common names  %u"), v->hub_count));
        b32 none_now = !hubs && !v->type_here[i]; /* a type the map had and has none of at the moment */
        Color ink = hubs ? v->pal.dim : none_now ? Fade(v->pal.dim, 0.6f) : v->pal.ink;
        g->text(g->ctx, Font_Sans, U(v, 13), bx + bs + U(v, 8), ry + rh * 0.68f, word, ink, 0);
        hot_add(v, x, ry, w, rh, Hot_Layer, i);
    }
    /* the layers, under a line: a box in the colour each paints with */
    f32 ly = y + U(v, 6) + rows * rh + (rows ? U(v, 9) : 0);
    if (extra && rows)
        g->rect(g->ctx, x + U(v, 12), ly - U(v, 5), w - U(v, 24), 1, v->pal.panel_line);
    for (u32 k = 0; k < v->layer_count; k++) {
        f32 ry = ly + k * rh, bs = U(v, 12);
        b32 on = v->layers[k].on;
        if (mouse_in(v, x, ry, w, rh)) {
            g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
            tip = Tr(Str8(v->layers[k].about, v->layers[k].about_len));
            tip_y = ry;
        }
        f32 bx = x + U(v, 12), by = ry + (rh - bs) / 2;
        Color c = v->layers[k].drawing == Draw_Tint   ? v->pal.heat
                  : v->layers[k].drawing == Draw_Mark ? v->pal.mark
                                                      : v->pal.in;
        Gfx_Round(g, bx, by, bs, bs, bs / 2, on ? c : v->pal.panel_line);
        if (!on)
            Gfx_Round(g, bx + 1.5f, by + 1.5f, bs - 3, bs - 3, (bs - 3) / 2, v->pal.panel);
        f32 tx = bx + bs + U(v, 8);
        u8 nb[80];
        String8 ns;
        text_fit(v, Font_Sans, U(v, 13), Tr(layer_name(v, k)), x + w - tx - U(v, 10), &ns, nb, sizeof(nb));
        g->text(g->ctx, Font_Sans, U(v, 13), tx, ry + rh * 0.68f, ns, v->pal.ink, 0);
        hot_add(v, x, ry, w, rh, Hot_VLayer, k);
    }
    if (tip.size)
        tip_ask(v, x, w, tip_y, rh, tip);
    draw_legend(v, x, y + h + U(v, 8), w);
}

/* The uses behind a row of the panel: for "used by", the lines in that
 * place that use the selection; for "depends on", the lines in the
 * selection that name it. Places in v->uses, the first `max`; how many in all. */
internal u32 row_uses(View *v, u32 node, b32 in, u32 *out, u32 max) {
    u32 n = 0;
    for (u32 k = 0; k < v->use_count; k++) {
        if (!use_on(v, k) || use_in(v, k) != in)
            continue;
        Ref *r = use_ref(v, k);
        if (!inside(v, in ? r->src : r->dst, node))
            continue;
        /* one row a line */
        if (n && n <= max && use_ref(v, out[n - 1])->line == r->line && use_ref(v, out[n - 1])->src == r->src)
            continue;
        if (n < max)
            out[n] = k;
        n++;
    }
    return n;
}

#define ROW_USES 2 /* lines of code under a row of the panel */

/* a line of code under a row: its number, then the line, the name in the colour of its side */
internal f32 use_row(View *v, f32 x, f32 y, f32 w, u32 k, Color c) {
    Gfx *g = v->g;
    f32 rh = U(v, 19), pad = U(v, 12), fs = U(v, 11.5f);
    if (mouse_in(v, x, y, w, rh))
        g->rect(g->ctx, x, y, w, rh, v->pal.hover);
    hot_add(v, x, y, w, rh, Hot_Use, k);
    Ref *r = use_ref(v, k);
    FileText *ft = file_text(v, v->file_of[r->src]);
    if (!ft)
        return y + rh;
    char num[16];
    int nl = snprintf(num, sizeof(num), "%u", r->line);
    f32 base = y + rh * 0.7f, nx = x + pad + U(v, 10);
    g->text(g->ctx, Font_Mono, fs * 0.9f, nx, base, Str8(num, nl), v->pal.dim, 0);
    f32 cx = nx + U(v, 40);
    /* the line from its first letter, tabs as spaces */
    String8 line = file_line(ft, r->line - 1);
    usize lead = 0;
    while (lead < line.size && (line.str[lead] == ' ' || line.str[lead] == '\t'))
        lead++;
    u8 text[300];
    usize len = 0;
    for (usize q = lead; q < line.size && len < sizeof(text); q++)
        text[len++] = line.str[q] == '\t' ? ' ' : line.str[q];
    String8 shown;
    u8 buf[320];
    text_fit(v, Font_Mono, fs, Str8(text, len), x + w - pad - cx, &shown, buf, sizeof(buf));
    g->text(g->ctx, Font_Mono, fs, cx, base, shown, v->pal.code, 0);
    /* the name, if it is in what fits */
    if (r->col >= 1 && r->col - 1 >= lead) {
        usize at = r->col - 1 - lead, end = at + r->name.size;
        b32 cut = shown.size < len;
        if (end <= (cut ? shown.size - 3 : shown.size)) {
            f32 nx2 = cx + g->text_width(g->ctx, Font_Mono, fs, Str8(text, at));
            g->text(g->ctx, Font_Mono, fs, nx2, base, Str8(text + at, r->name.size), c, 0);
        }
    }
    return y + rh;
}

/* How the panel of the selection (or of what is under the pointer) is
 * made up, and how tall it would be with room for all of it. 0: none. */
#define INFO_LABEL_H(v)  U(v, 40)
#define INFO_COUNTS_H(v) U(v, 28) /* the line that stands for the lists, folded */
typedef struct {
    u32 node, lists, code_rows, rows[2], shown_uses[2][MAX_SHOWN][ROW_USES], shown_n[2][MAX_SHOWN];
    b32 sel, foldable, folded;
    b32 none_in; /* nothing leads to it, of any kind of line: said in words, as silence reads as "none" */
    f32 h;
} InfoShape;

/* Nothing leads to the selection. On a map of code that is "none found":
 * names are matched, and a use through a macro or a string isn't seen. On
 * another program's map lopan knows only that no line was sent, which is no
 * "nobody uses it": the source may not have looked, or drawn none as the one
 * lies in the other. So it is said not to be known. Not said of the
 * whole project, nor while the lists show something else (what is reached,
 * a layer's lines). */
internal b32 none_leads_in(View *v, u32 node) {
    return v->sel.at == node && node != v->ix->root && !v->reach && layer_lines_type(v) == NONE && v->in_count == 0;
}

/* That, in words; `brief`: where there is little room */
internal String8 none_in_said(View *v, Arena *arena, b32 brief) {
    if (of_files(v))
        return !v->in_unclear ? TR("used by: none found")
               : brief        ? TR("used by: not clear")
                              : TR("used by: not clear, as there are several definitions of one name");
    if (v->in_around != NONE) {
        String8 name = display_name(v, v->in_around);
        return Str8F(arena, brief ? TRF("used by: see %.*s") : TRF("used by: see %.*s, the box around it"),
                     (int)text_cut(name, 60), (char *)name.str);
    }
    return brief ? TR("used by: not known") : TR("used by: not known from this map");
}

internal void info_shape(View *v, InfoShape *f) {
    f->h = 0;
    f->node = v->sel.at != NONE ? v->sel.at : v->hover.at;
    if (f->node == NONE)
        return;
    Node *n = N(v, f->node);
    f32 rh = U(v, 22);
    f->sel = v->sel.at != NONE;
    /* each side: its title, its places (the first few, or all once unfolded), and
     * a row that unfolds the rest, or folds them again */
    f->lists = 0;
    for (u32 side = 0; side < 2; side++) {
        u32 count = side ? v->in_top_count : v->out_top_count;
        f->rows[side] = f->sel ? Min(count, v->rel_open[side] ? MAX_SHOWN : MAX_REL) : 0;
        if (f->rows[side])
            f->lists += 1 + f->rows[side] + (count > MAX_REL);
    }
    f->none_in = f->sel && none_leads_in(v, f->node);
    f->lists += f->none_in;
    /* the lines of code under each row */
    f->code_rows = 0;
    for (u32 side = 0; side < 2 && f->sel; side++) {
        Rel *top = side ? v->in_top : v->out_top;
        u32 count = f->rows[side];
        for (u32 k = 0; k < count; k++) {
            f->shown_n[side][k] =
                v->reach ? 0 : Min(ROW_USES, row_uses(v, top[k].node, side == 1, f->shown_uses[side][k], ROW_USES));
            f->code_rows += f->shown_n[side][k];
        }
    }
    /* folded: the lists give way to one line of what they hold */
    f->foldable = f->sel && f->lists;
    f->folded = f->foldable && v->info_folded;
    f32 body = f->folded ? INFO_COUNTS_H(v) : f->lists * rh + f->code_rows * U(v, 19) + (f->lists ? U(v, 8) : 0);
    f->h = U(v, 74) + (n->label.size ? INFO_LABEL_H(v) : 0) + body;
}

/* The left side of the window, from under the search box to the bottom,
 * is shared by the log of follow mode (at the top) and the panel of the
 * selection (at the bottom). Neither covers the other: while both want
 * more than half, each has half; one folded, the other has the rest. */
#define LEFT_TOP 58
#define LEFT_GAP 10

/* where they begin: under the search box, or under the card that stands there (view_start.c) */
internal f32 left_top(View *v) {
    return U(v, LEFT_TOP) + (v->talk->front == v ? v->talk->start.h : 0);
}
internal f32 left_room(View *v) {
    return v->H - left_top(v) - U(v, 12);
}

/* What the panel of the selection takes, folded: its lines. With nothing
 * selected, the most it may be, so that the log stays as it is while the
 * pointer goes over the map, and nearly so when a place is selected. */
internal f32 info_folded_h(View *v) {
    if (v->sel.at == NONE)
        return U(v, 74) + INFO_LABEL_H(v) + INFO_COUNTS_H(v);
    InfoShape f;
    info_shape(v, &f);
    return f.h;
}

internal char const *side_word(View *v, u32 side) {
    if (v->reach)
        return side ? TRF("reached from") : TRF("reaches");
    return side ? TRF("used by") : TRF("depends on");
}

/* a side's title, with how many places it has: "depends on 16", "used by 3";
 * "used by 3+" where there may be more, as it isn't clear which definition is meant; "used by 3 boxes" on another program's map;
 * "reaches", "reached from" with everything reached; a lines layer's type when one is on (lt) */
internal int side_title(View *v, u32 side, u32 distinct, u32 lt, char *buf, usize size) {
    if (lt != NONE) {
        String8 type = Tr(v->types[lt]);
        return snprintf(buf, size, "%.*s  %u", (int)Min(type.size, 40), (char *)type.str, distinct);
    }
    int n = snprintf(buf, size, "%s  ", side_word(v, side));
    n = Min(n, (int)size - 1);
    /* On another program's map the number says what it counts, the boxes that lines lead to: a tab of the
     * editor may stand beside it with the same words, and count what its source counts */
    char const *count = of_files(v)     ? (side && v->in_unclear && !v->reach ? "%u+" : "%u")
                        : distinct == 1 ? TRF("%u box")
                                        : TRF("%u boxes");
    return n + snprintf(buf + n, size - n, count, distinct);
}

internal Color side_color(View *v, u32 side) {
    return side ? v->pal.in : v->pal.out;
}

/* the button in the panel's corner that folds the lists away, and brings them back */
internal void info_fold_button(View *v, f32 x, f32 y, f32 w, b32 folded) {
    Gfx *g = v->g;
    f32 bs = U(v, 22), bx = x + w - bs - U(v, 6), by = y + U(v, 6);
    if (mouse_in(v, bx, by, bs, bs)) {
        Gfx_Round(g, bx, by, bs, bs, U(v, CORNER), v->pal.hover);
    }
    String8 arrow = folded ? Str8Lit("\xe2\x96\xb4") : Str8Lit("\xe2\x96\xbe");
    g->text(g->ctx, Font_Sans, U(v, 12.5f), bx + bs * 0.3f, by + bs * 0.7f, arrow, v->pal.dim, 0);
    hot_add(v, bx, by, bs, bs, Hot_InfoFold, 0);
}

/* what a node is, in the reader's language. A source's kinds are its own words, and stay */
internal String8 kind_said(View *v, String8 kind) {
    return !of_files(v) ? kind : Tr(kind);
}

/* What its source says a node is, in a word for people (`a ID what pod`): a source's boxes are all `dir` and
 * `file` by kind, as that says how they are drawn. Empty if it says nothing */
internal String8 node_what(View *v, u32 i) {
    String8 what = Idx_Attr(v->ix, i, Str8Lit("what"));
    return one_plain_line(what) ? Str8Prefix(what, text_cut(what, 40)) : Str8(0, 0);
}

/* what it is, for beside its name: that, else its kind */
internal String8 node_said(View *v, u32 i) {
    String8 what = node_what(v, i);
    return what.size ? what : kind_said(v, N(v, i)->kind);
}

/* the line over the name: its kind, how many lines, how much inside, what the layers that are on say of it */
internal int info_meta(View *v, u32 i, char *meta, usize size) {
    Node *n = N(v, i);
    u32 lines = n->line1 ? n->line1 - n->line0 + 1 : 0;
    String8 kind = node_said(v, i);
    int ml = snprintf(meta, size, "%.*s", (int)text_cut(kind, 40), (char *)kind.str);
    if (lines) {
        ml += snprintf(meta + ml, size - ml, TRF("  ·  %u lines"), lines);
    }
    if (n->child_count) {
        ml += snprintf(meta + ml, size - ml, TRF("  ·  %u inside"), n->child_count);
    }
    for (u32 k = 0; k < v->layer_count && ml < (int)size - 70; k++) {
        ViewLayer *l = &v->layers[k];
        if (!l->on) {
            continue;
        }
        String8 val = Idx_Attr(v->ix, i, layer_name(v, k));
        if (val.size) {
            ml += snprintf(meta + ml, size - ml, "  ·  %.*s %.*s", (int)l->name_len, (char *)l->name,
                           (int)Min(val.size, 20), (char *)val.str);
        }
    }
    return ml;
}

/* the id, cut from the left: its end says more */
internal void info_id(View *v, String8 full, f32 x, f32 ty, f32 room) {
    Gfx *g = v->g;
    f32 fs = U(v, 11.5f);
    String8 id = full;
    while (id.size > 4 && g->text_width(g->ctx, Font_Mono, fs, id) > room - fs) {
        id = Str8Skip(id, 1);
        while (id.size && (id.str[0] & 0xc0) == 0x80) {
            id = Str8Skip(id, 1);
        }
    }
    if (id.size < full.size) {
        x += g->text(g->ctx, Font_Mono, fs, x, ty, Str8Lit("\xe2\x80\xa6"), v->pal.dim, 0);
    }
    g->text(g->ctx, Font_Mono, fs, x, ty, id, v->pal.dim, 0);
}

/* the label, on at most two lines, broken between words; ty moves down by what it takes */
internal f32 info_label(View *v, String8 label, f32 x, f32 ty, f32 room) {
    Gfx *g = v->g;
    u8 buf[512];
    String8 shown;
    String8 rest = label;
    for (u32 line = 0; line < 2 && rest.size; line++) {
        /* as many words as fit */
        usize cut = 0, best = 0;
        while (cut < rest.size) {
            usize next = cut;
            while (next < rest.size && rest.str[next] != ' ') {
                next++;
            }
            if (g->text_width(g->ctx, Font_Sans, U(v, 13), Str8Prefix(rest, next)) > room && best) {
                break;
            }
            best = next;
            cut = next + 1;
        }
        ty += U(v, 18);
        text_fit(v, Font_Sans, U(v, 13), Str8Prefix(rest, best ? best : rest.size), room, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, U(v, 13), x, ty, shown, v->pal.ink, 0);
        rest = Str8Skip(rest, Min(rest.size, best + 1));
    }
    return ty + U(v, 4);
}

/* the sides' titles folded; the number alone, without what it counts, from the `named`th on */
internal int info_count_title(View *v, u32 side, u32 named, u32 nth, char *title, usize size) {
    u32 distinct = side ? v->in_distinct : v->out_distinct;
    if (nth < named)
        return side_title(v, side, distinct, NONE, title, size);
    return snprintf(title, size, side && v->in_unclear && !v->reach ? "%s  %u+" : "%s  %u", side_word(v, side),
                    distinct);
}

/* Folded: the two sides on one line, "depends on 16  ·  used by 1"; or
 * "depends on 16 boxes  ·  used by 1 box", where the number says what it
 * counts. Too long for the line, the second says only the number (it is of
 * the same), and then both */
internal void info_counts(View *v, f32 x, f32 ty, f32 w) {
    Gfx *g = v->g;
    f32 rh = U(v, 22), fs = U(v, 12), gap = U(v, 18), end = x + w;
    char title[96];
    u32 named = 2;
    for (;; named--) {
        f32 wide = 0;
        u32 nth = 0;
        for (u32 side = 0; side < 2; side++) {
            if (!(side ? v->in_top_count : v->out_top_count))
                continue;
            int tl = info_count_title(v, side, named, nth++, title, sizeof(title));
            wide += g->text_width(g->ctx, Font_Bold, fs, Str8(title, tl)) + (nth > 1 ? gap : 0);
        }
        if (!named || wide <= w)
            break;
    }
    u32 nth = 0;
    for (u32 side = 0; side < 2; side++) {
        if (!(side ? v->in_top_count : v->out_top_count))
            continue;
        int tl = info_count_title(v, side, named, nth++, title, sizeof(title));
        x += g->text(g->ctx, Font_Bold, fs, x, ty + rh * 0.68f, Str8(title, tl), side_color(v, side), 0) + gap;
    }
    if (none_leads_in(v, v->sel.at)) {
        u8 buf[160];
        String8 said;
        ArenaTemp t = ScratchGet(0, 0);
        String8 words = none_in_said(v, t.arena, b_false);
        if (g->text_width(g->ctx, Font_Sans, fs, words) > end - x)
            words = none_in_said(v, t.arena, b_true);
        text_fit(v, Font_Sans, fs, words, end - x, &said, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs, x, ty + rh * 0.68f, said, v->pal.dim, 0);
        ScratchRelease(t);
    }
}

/* what the lists can be drawn in: the panel below list_top */
typedef struct {
    f32 x, w;
    f32 top, bottom;
} ListRoom;

internal b32 in_room(ListRoom *r, f32 ty, f32 h) {
    return ty + h > r->top && ty < r->bottom;
}

/* One side of the selection: its title, its places (each with where it is,
 * and how many times when more than once), under each the lines of code that
 * tie them, then a row that unfolds the rest or folds them again. Rows out
 * of sight are passed over, not drawn. ty moves down by what it takes. */
internal f32 info_side(View *v, InfoShape *f, u32 side, ListRoom *room, f32 ty) {
    Gfx *g = v->g;
    f32 x = room->x, w = room->w, pad = U(v, 12), rh = U(v, 22);
    Rel *top = side ? v->in_top : v->out_top;
    u32 count = f->rows[side];
    u32 all = side ? v->in_top_count : v->out_top_count;
    u32 distinct = side ? v->in_distinct : v->out_distinct;
    Color lc = side_color(v, side);

    char title[64];
    u32 lt = layer_lines_type(v);
    int tl = side_title(v, side, distinct, lt, title, sizeof(title));
    g->text(g->ctx, Font_Bold, U(v, 12), x + pad, ty + rh * 0.68f, Str8(title, tl), lt != NONE ? v->pal.mark : lc, 0);
    ty += rh;

    for (u32 k = 0; k < count; k++) {
        Rel *rel = &top[k];
        char note[200];
        String8 wh = where_of(v, rel->node);
        int nl;
        if (rel->count > 1 && !v->reach) {
            nl = snprintf(note, sizeof(note), "%.*s%s×%u", (int)Min(wh.size, 150), (char *)wh.str, wh.size ? "  " : "",
                          rel->count);
        } else {
            nl = snprintf(note, sizeof(note), "%.*s", (int)Min(wh.size, 150), (char *)wh.str);
        }
        if (in_room(room, ty, rh)) {
            /* reached only through others: dimmer, with a dashed tick as its line is dashed */
            if (rel->far) {
                for (int d = 0; d < 3; d++) {
                    g->rect(g->ctx, x + U(v, 5), ty + U(v, 5 + d * 5), U(v, 2), U(v, 3), Fade(lc, 0.7f));
                }
            }
            ty = row_ink(v, x, ty, w, display_name(v, rel->node), Str8(note, nl), Hot_Rel, rel->node, b_false,
                         rel->far ? v->pal.dim : v->pal.ink);
        } else {
            ty += rh;
        }
        for (u32 q = 0; q < f->shown_n[side][k]; q++) {
            if (in_room(room, ty, U(v, 19))) {
                ty = use_row(v, x, ty, w, f->shown_uses[side][k][q], lc);
            } else {
                ty += U(v, 19);
            }
        }
    }

    if (all > MAX_REL) {
        /* the rest, unfolded by a click; or folded again */
        char more[64];
        int l;
        if (count < all) {
            l = snprintf(more, sizeof(more), TRF("… %u more"), distinct - count);
        } else {
            l = snprintf(more, sizeof(more), "%s", TRF("show fewer"));
        }
        if (in_room(room, ty, rh)) {
            if (mouse_in(v, x, ty, w, rh)) {
                g->rect(g->ctx, x, ty, w, rh, v->pal.hover);
            }
            hot_add(v, x, ty, w, rh, Hot_More, side);
        }
        g->text(g->ctx, Font_Sans, U(v, 12), x + pad, ty + rh * 0.68f, Str8(more, l), lc, 0);
        ty += rh;
    }
    return ty;
}

/* the handle of a scroll bar at the right edge of its panel: wider while it is held, or the pointer is on it */
internal void scroll_handle(View *v, f32 right, f32 y, f32 h, b32 on) {
    f32 w = on ? U(v, 6) : U(v, 3);
    Gfx_Round(v->g, right - U(v, 4) - w, y, w, h, w / 2, Fade(v->pal.dim, on ? 0.8f : 0.5f));
}

/* how far down the lists are, while there is more than shows: it can be taken and dragged, or its track clicked */
internal void info_scroll_bar(View *v, ListRoom *room) {
    f32 x = room->x, w = room->w, list_top = room->top;
    f32 track = room->bottom - list_top - U(v, 8), frac = track / (track + v->info_over);
    f32 bh = Max(U(v, 24), track * frac), by = list_top + (track - bh) * (v->info_scroll / v->info_over);
    v->bar_top = list_top;
    v->bar_track = track;
    v->bar_h = bh;
    f32 hx = x + w - U(v, 14);
    b32 on = v->bar_drag || mouse_in(v, hx, list_top, U(v, 14), track);
    scroll_handle(v, x + w, by, bh, on);
    hot_add(v, hx, list_top, U(v, 14), track, Hot_InfoBar, 0);
}

/* The panel of the selection (or of what is under the pointer), at the
 * bottom left: what it is, its name and id, its label, then what it depends
 * on and what uses it, folded to one line or as lists that scroll. */
internal void draw_info(View *v) {
    Gfx *g = v->g;
    InfoShape f;
    info_shape(v, &f);
    if (!f.h) {
        return;
    }
    u32 i = f.node;
    Node *n = N(v, i);
    f32 w = left_w(v), pad = U(v, 12);
    f32 h = f.h;

    /* where it goes: up from the bottom, in what the log above leaves */
    b32 log = v->talk->front == v && v->talk->log.w > 0;
    f32 left = left_room(v) - (log ? v->talk->log.h + U(v, LEFT_GAP) : 0);
    f32 x = U(v, 12), y = v->H - h - U(v, 12);
    v->info_over = 0;
    if (h > left && left < U(v, 40)) { /* the log has it all: a chat in a small window */
        v->info_w = v->info_h = 0;
        return;
    }
    if (h > left) {
        /* too tall for its room: the lists scroll under the name, by the wheel */
        v->info_over = h - left;
        h = left;
        y = v->H - h - U(v, 12);
    } else if (f.sel && log && !v->info_folded) {
        /* beside the log, a selection's panel that is open has all the rest,
         * whatever it holds: neither moves when the other changes */
        h = left;
        y = v->H - h - U(v, 12);
    }
    v->info_scroll = Clamp(0, v->info_scroll, v->info_over);
    v->info_x = x;
    v->info_y = y;
    v->info_w = w;
    v->info_h = h;
    panel(v, x, y, w, h);
    v->surface.info = v->surface.now;
    g->clip(g->ctx, x, y, w, h);
    if (f.foldable) {
        info_fold_button(v, x, y, w, f.folded);
    }

    /* what it is, its name, its id, its label */
    char meta[160];
    int ml = info_meta(v, i, meta, sizeof(meta));
    f32 ty = y + U(v, 20);
    g->text(g->ctx, Font_Sans, U(v, 12), x + pad, ty, Str8(meta, ml), v->pal.dim, 0);
    u8 buf[512];
    String8 shown;
    ty += U(v, 21);
    text_fit(v, Font_Bold, U(v, 15.5f), display_name(v, i), w - pad * 2, &shown, buf, sizeof(buf));
    g->text(g->ctx, Font_Bold, U(v, 15.5f), x + pad, ty, shown, v->pal.ink, 0);
    ty += U(v, 18);
    info_id(v, n->id, x + pad, ty, w - pad * 2);
    ty += U(v, 10);
    if (n->label.size) {
        ty = info_label(v, n->label, x + pad, ty, w - pad * 2);
    }

    if (f.folded) {
        info_counts(v, x + pad, ty + U(v, 6), w - pad * 2);
    } else if (f.sel) {
        /* the lists, under what names the place: they are what scrolls */
        ty += U(v, 6);
        ListRoom room = { x, w, ty, y + h };
        g->unclip(g->ctx);
        g->clip(g->ctx, x, room.top, w, room.bottom - room.top);
        ty -= v->info_scroll;
        for (u32 side = 0; side < 2; side++) {
            if (f.rows[side]) {
                ty = info_side(v, &f, side, &room, ty);
            }
        }
        if (f.none_in && in_room(&room, ty, U(v, 22))) {
            ArenaTemp t = ScratchGet(0, 0);
            text_fit(v, Font_Sans, U(v, 12), none_in_said(v, t.arena, b_false), w - pad * 2, &shown, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, U(v, 12), x + pad, ty + U(v, 22) * 0.68f, shown, v->pal.dim, 0);
            ScratchRelease(t);
        }
        if (v->info_over > 0) {
            info_scroll_bar(v, &room);
        }
    }
    g->unclip(g->ctx);
}

/* where a card w by h goes: right of the mouse and below it (by dx and
 * below), or above it (by above) where there is no room below; inside the window */
internal void card_by_mouse(View *v, f32 w, f32 h, f32 dx, f32 below, f32 above, f32 *x, f32 *y) {
    *x = v->mx + dx;
    *y = v->my + below;
    if (*x + w > v->W - U(v, 8))
        *x = v->W - U(v, 8) - w;
    if (*y + h > v->H - U(v, 8))
        *y = v->my - above - h;
    if (*x < U(v, 8))
        *x = U(v, 8);
}

/* A name under the pointer that leads somewhere: a card with what it leads
 * to, its comment and the line that declares it, so a glance can do
 * instead of a trip there and back. */
internal void draw_ref_card(View *v) {
    if (v->hover_ref == NONE || v->down || v->menu_open || v->searching || v->help)
        return;
    Gfx *g = v->g;
    Ref *r = &v->ix->refs[v->hover_ref];
    if (r->dst == NONE || r->src == r->dst)
        return;
    Node *d = N(v, r->dst);
    f32 pad = U(v, 10), fs = U(v, 12), lh = U(v, 17), max_w = Min(U(v, 560), v->W - U(v, 24));
    String8 lines[6];
    u32 count = 0;
    FileText *ft = d->line1 && v->file_of[r->dst] != NONE ? file_text(v, v->file_of[r->dst]) : 0;
    if (ft) {
        /* the comment above it (the last three lines of it), then its first line
         * of code, and the next while the declaration goes on */
        u32 top = d->line0;
        while (top > 1 && d->line0 - top < 3 && comment_line(file_line(ft, top - 2)))
            top--;
        for (u32 li = top; li <= d->line1 && li <= ft->lines && count < ArrayCount(lines); li++) {
            String8 t = file_line(ft, li - 1);
            if (!Str8Trim(t).size) {
                if (count)
                    break;
                continue;
            }
            lines[count++] = t;
            if (comment_line(t))
                continue;
            u8 e = Str8Trim(t).str[Str8Trim(t).size - 1];
            if (e != ',' && e != '(')
                break;
        }
    }
    char head[200];
    String8 wh = where_of(v, r->dst), kind = node_said(v, r->dst);
    int hl = snprintf(head, sizeof(head), "%.*s%s%.*s", (int)text_cut(kind, 40), (char *)kind.str,
                      wh.size ? "  \xc2\xb7  " : "", (int)Min(wh.size, 120), (char *)wh.str);
    /* as wide as what it says, up to a limit */
    f32 w = g->text_width(g->ctx, Font_Sans, U(v, 11.5f), Str8(head, hl));
    u8 tmp[600];
    for (u32 i = 0; i < count; i++) {
        usize n = 0;
        for (usize q = 0; q < lines[i].size && n < sizeof(tmp); q++) {
            if (lines[i].str[q] == '\t') {
                for (u32 sp = 0; sp < 4 && n < sizeof(tmp); sp++)
                    tmp[n++] = ' ';
            } else
                tmp[n++] = lines[i].str[q];
        }
        w = Max(w, g->text_width(g->ctx, Font_Mono, fs, Str8(tmp, n)));
    }
    if (d->label.size)
        w = Max(w, Min(g->text_width(g->ctx, Font_Sans, U(v, 12.5f), d->label), U(v, 380)));
    String8 why = TR("a guess: other definitions have this name too");
    if (r->guess)
        w = Max(w, g->text_width(g->ctx, Font_Sans, U(v, 11.5f), why));
    w = Min(w + pad * 2, max_w);
    f32 h = pad * 2 + U(v, 14) + count * lh + (d->label.size ? lh + U(v, 4) : 0) + (count ? U(v, 6) : 0) +
            (r->guess ? lh : 0);
    f32 x, y;
    card_by_mouse(v, w, h, U(v, 14), U(v, 22), U(v, 14), &x, &y);
    panel_ground(v, x, y, w, h); /* (it follows the pointer, which is never on it) */
    g->clip(g->ctx, x, y, w, h);
    u8 buf[640];
    String8 shown;
    f32 ty = y + pad + U(v, 10);
    text_fit(v, Font_Sans, U(v, 11.5f), Str8(head, hl), w - pad * 2, &shown, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, U(v, 11.5f), x + pad, ty, shown, v->pal.dim, 0);
    ty += U(v, 6);
    if (d->label.size) {
        ty += lh;
        text_fit(v, Font_Sans, U(v, 12.5f), d->label, w - pad * 2, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, U(v, 12.5f), x + pad, ty, shown, v->pal.ink, 0);
        ty += U(v, 4);
    }
    /* the code, with the indentation the first line has taken off all */
    usize cut = 0;
    if (count)
        while (cut < lines[0].size && (lines[0].str[cut] == ' ' || lines[0].str[cut] == '\t'))
            cut++;
    for (u32 i = 0; i < count; i++) {
        ty += lh;
        usize from = 0;
        while (from < cut && from < lines[i].size && (lines[i].str[from] == ' ' || lines[i].str[from] == '\t'))
            from++;
        usize n = 0;
        for (usize q = from; q < lines[i].size && n < sizeof(tmp); q++) {
            if (lines[i].str[q] == '\t') {
                for (u32 sp = 0; sp < 4 && n < sizeof(tmp); sp++)
                    tmp[n++] = ' ';
            } else
                tmp[n++] = lines[i].str[q];
        }
        text_fit(v, Font_Mono, fs, Str8(tmp, n), w - pad * 2, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Mono, fs, x + pad, ty, shown, comment_line(lines[i]) ? v->pal.comment : v->pal.code, 0);
    }
    if (r->guess) {
        ty += lh;
        text_fit(v, Font_Sans, U(v, 11.5f), why, w - pad * 2, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, U(v, 11.5f), x + pad, ty, shown, v->pal.dim, 0);
    }
    g->unclip(g->ctx);
}

/* a change's lines, old and new, as many as a card shows */
#define CARD_LINES 8
typedef struct {
    String8 olds[CARD_LINES], news[CARD_LINES];
    u32 old_count, new_count;
    u32 more_old, more_new; /* past what is shown */
} ChangeLines;

/* line k of the card: the old ones first, then the new */
internal String8 change_line(ChangeLines *c, u32 k) {
    return k < c->old_count ? c->olds[k] : c->news[k - c->old_count];
}

/* the indentation the lines share (blank ones aside), to take off */
internal usize shared_indent(ChangeLines *c) {
    usize cut = (usize)-1;
    for (u32 k = 0; k < c->old_count + c->new_count; k++) {
        String8 l = change_line(c, k);
        if (!Str8Trim(l).size) {
            continue;
        }
        usize s = 0;
        while (s < l.size && (l.str[s] == ' ' || l.str[s] == '\t')) {
            s++;
        }
        if (s < cut) {
            cut = s;
        }
    }
    return cut == (usize)-1 ? 0 : cut;
}

/* a line as the card shows it: - or + before it, its shared indentation taken off, tabs as four spaces */
internal String8 card_line(String8 src, u8 mark, usize cut, u8 *buf, usize cap) {
    usize n = 0;
    buf[n++] = mark;
    buf[n++] = ' ';
    for (usize q = Min(cut, src.size); q < src.size && n < cap - 4; q++) {
        if (src.str[q] == '\t') {
            MemCopy(buf + n, "    ", 4);
            n += 4;
        } else {
            buf[n++] = src.str[q];
        }
    }
    return Str8(buf, n);
}

/* A mark of a change under the pointer: a card with what was there before
 * (in red, each line after a minus) and what is there now (after a plus,
 * in green). */
internal void draw_diff_card(View *v) {
    b32 busy = v->down || v->menu_open || v->searching || v->help;
    if (v->hover_diff == NONE || v->hover_diff_node.at == NONE || busy) {
        return;
    }
    FileText *ft = file_text(v, v->file_of[v->hover_diff_node.at]);
    if (!ft || v->hover_diff >= ft->hunk_count) {
        return;
    }
    ProjHunk *hk = &ft->hunks[v->hover_diff];
    Gfx *g = v->g;
    f32 pad = U(v, 10), fs = U(v, 12), lh = U(v, 16.5f);

    /* the lines: old from the hunk, new from the file */
    ChangeLines c = { 0 };
    for (String8 rest = hk->old; rest.size;) {
        String8 l = Str8Eat(&rest, '\n');
        if (c.old_count < CARD_LINES) {
            c.olds[c.old_count++] = l;
        } else {
            c.more_old++;
        }
    }
    if (!hk->only_removed) {
        for (u32 li = hk->line0; li <= hk->line1 && li <= ft->lines; li++) {
            if (c.new_count < CARD_LINES) {
                c.news[c.new_count++] = file_line(ft, li - 1);
            } else {
                c.more_new++;
            }
        }
    }
    u32 lines = c.old_count + c.new_count;
    usize cut = shared_indent(&c);

    String8 head;
    if (hk->only_removed) {
        head = TR("taken out since the last commit");
    } else if (c.old_count) {
        head = TR("changed since the last commit");
    } else {
        head = TR("new since the last commit");
    }

    /* as wide as its widest line, within reason */
    u8 tmp[600];
    f32 w = g->text_width(g->ctx, Font_Sans, U(v, 11.5f), head);
    for (u32 k = 0; k < lines; k++) {
        String8 l = card_line(change_line(&c, k), k < c.old_count ? '-' : '+', cut, tmp, sizeof(tmp));
        w = Max(w, g->text_width(g->ctx, Font_Mono, fs, l));
    }
    w = Min(w + pad * 2, Min(U(v, 640), v->W - U(v, 24)));
    u32 rows = lines + (c.more_old > 0) + (c.more_new > 0);
    f32 h = pad * 2 + U(v, 12) + U(v, 6) + rows * lh;

    f32 x, y;
    card_by_mouse(v, w, h, U(v, 16), U(v, 18), U(v, 12), &x, &y);
    panel_ground(v, x, y, w, h); /* (it follows the pointer, which is never on it) */
    g->clip(g->ctx, x, y, w, h);
    u8 buf[640];
    String8 shown;
    f32 ty = y + pad + U(v, 10);
    text_fit(v, Font_Sans, U(v, 11.5f), head, w - pad * 2, &shown, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, U(v, 11.5f), x + pad, ty, shown, v->pal.dim, 0);
    ty += U(v, 6);

    for (u32 k = 0; k < lines; k++) {
        b32 gone = k < c.old_count;
        Color ink = gone ? v->pal.removed : v->pal.added;
        ty += lh;
        String8 l = card_line(change_line(&c, k), gone ? '-' : '+', cut, tmp, sizeof(tmp));
        g->rect(g->ctx, x + 1, ty - lh * 0.74f, w - 2, lh, Fade(ink, 0.16f));
        text_fit(v, Font_Mono, fs, l, w - pad * 2, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Mono, fs, x + pad, ty, shown, ink, 0);

        /* after the last old or new line shown: how many more there are */
        b32 last_old = gone && k + 1 == c.old_count && c.more_old;
        b32 last_new = !gone && k + 1 == lines && c.more_new;
        if (last_old || last_new) {
            ty += lh;
            char more[48];
            int ml = snprintf(more, sizeof(more), TRF("\xe2\x80\xa6 %u more"), gone ? c.more_old : c.more_new);
            g->text(g->ctx, Font_Sans, U(v, 11.5f), x + pad, ty, Str8(more, ml), v->pal.dim, 0);
        }
    }
    g->unclip(g->ctx);
}

/* A cut line under the pointer: a card with the whole of it, wrapped to fit */
internal void draw_cut_card(View *v) {
    if (!v->hover_cut_line || v->hover_cut.at == NONE || v->down || v->menu_open || v->searching || v->help)
        return;
    if (v->hover_ref != NONE || v->hover_diff != NONE)
        return;
    FileText *ft = file_text(v, v->file_of[v->hover_cut.at]);
    if (!ft || v->hover_cut_line > ft->lines)
        return;
    Gfx *g = v->g;
    String8 line = file_line(ft, v->hover_cut_line - 1);
    /* tabs as spaces, the indentation off: what is long is the rest */
    u8 buf[4096];
    usize n = 0, at = 0;
    while (at < line.size && (line.str[at] == ' ' || line.str[at] == '\t'))
        at++;
    for (; at < line.size && n < sizeof(buf) - 4; at++) {
        if (line.str[at] == '\t') {
            buf[n++] = ' ';
            buf[n++] = ' ';
        } else
            buf[n++] = line.str[at];
    }
    String8 text = Str8(buf, n);
    f32 pad = U(v, 10), fs = U(v, 12), lh = U(v, 16.5f);
    f32 adv = g->text_width(g->ctx, Font_Mono, fs, Str8Lit("m"));
    u32 per = (u32)Max(20, Min(100, (v->W * 0.6f) / adv)); /* characters a row of the card */
    enum {
        MAXR = 14
    };
    String8 rows[MAXR];
    u32 count = 0;
    usize shown_to = 0;
    for (usize k = 0; k < text.size && count < MAXR;) {
        usize e = k, chars = 0;
        while (e < text.size && chars < per) {
            e++;
            while (e < text.size && (text.str[e] & 0xc0) == 0x80)
                e++;
            chars++;
        }
        rows[count++] = Str8Substr(text, k, e);
        k = shown_to = e;
    }
    /* a line of megabytes (minified, a dump) shows its beginning, and says how much is left */
    u32 left = line_col(text, text.size) - line_col(text, shown_to);
    char head[80];
    int hl = snprintf(head, sizeof(head), TRF("line %u, %u columns"), v->hover_cut_line, line_col(line, line.size));
    f32 w = Max(g->text_width(g->ctx, Font_Sans, U(v, 11.5f), Str8(head, hl)), per * adv) + pad * 2;
    if (count < MAXR)
        w = Min(w, (count == 1 ? g->text_width(g->ctx, Font_Mono, fs, rows[0]) : per * adv) + pad * 2);
    w = Max(w, g->text_width(g->ctx, Font_Sans, U(v, 11.5f), Str8(head, hl)) + pad * 2);
    f32 h = pad * 2 + U(v, 16) + count * lh + (left ? lh : 0);
    f32 x, y;
    card_by_mouse(v, w, h, U(v, 16), U(v, 18), U(v, 12), &x, &y);
    panel_ground(v, x, y, w, h); /* (it follows the pointer, which is never on it) */
    g->clip(g->ctx, x, y, w, h);
    f32 ty = y + pad + U(v, 10);
    g->text(g->ctx, Font_Sans, U(v, 11.5f), x + pad, ty, Str8(head, hl), v->pal.dim, 0);
    ty += U(v, 6);
    for (u32 k = 0; k < count; k++) {
        ty += lh;
        g->text(g->ctx, Font_Mono, fs, x + pad, ty, rows[k], v->pal.code, 0);
    }
    if (left) {
        char more[64];
        int ml = snprintf(more, sizeof(more), TRF("\xe2\x80\xa6 %u more"), left);
        ty += lh;
        g->text(g->ctx, Font_Sans, U(v, 11.5f), x + pad, ty, Str8(more, ml), v->pal.dim, 0);
    }
    g->unclip(g->ctx);
}

/* a square button over the map, as the corner ones are: dimmed when what it stands for is away */
internal void square_button(View *v, f32 x, f32 y, f32 s, b32 over, b32 dim) {
    Gfx *g = v->g;
    Gfx_Round(g, x, y, s, s, U(v, CORNER), Fade(v->pal.panel, dim ? 0.75f : 0.95f));
    Gfx_Frame(g, x, y, s, s, 1, over ? v->pal.dim : v->pal.panel_line);
}

/* the height the small map may take: what is left under the lines and layers
 * (they share the right edge), and never more than half the window */
internal f32 mini_room(View *v) {
    f32 foot = U(v, 56); /* the line at the bottom and the corner button */
    f32 room = v->H * 0.5f;
    if (v->layers_bottom > 0) {
        f32 gap = U(v, 10) + U(v, 6) * 2; /* between the panels, and the small map's own border */
        room = Min(room, v->H - foot - v->layers_bottom - gap);
    }
    return room;
}

/* is there a place for the small map at all? Not in a small window, nor
 * where the panels above it leave too little to tell one place from another */
internal b32 mini_fits(View *v) {
    if (v->W < U(v, v->editor.open && v->editor.place == Place_Right ? 520 : 760) || v->H < U(v, 420))
        return b_false;
    return mini_room(v) >= U(v, 70);
}

internal void mini_geo(View *v, f32 *x, f32 *y, f32 *w, f32 *h, f64 *k) {
    Box64 rb = v->box[v->ix->root];
    /* big enough to find a directory on, and never more than a quarter of the window */
    f32 sizes[2][2] = { { 340, 240 }, { 520, 370 } };
    u32 q = v->mini_size == 1 ? 1 : 0;
    f32 max_w = Min(U(v, sizes[q][0]), v->W * 0.45f);
    max_w = Min(max_w, v->W - U(v, 12 + 20 + 16) - left_w(v)); /* and beside the panel of the selection */
    f32 max_h = Min(U(v, sizes[q][1]), mini_room(v));
    f64 sc = Min(max_w / rb.w, max_h / rb.h);
    *w = (f32)(rb.w * sc);
    *h = (f32)(rb.h * sc);
    *x = v->W - *w - U(v, 20);
    *y = v->H - *h - U(v, 56); /* clear of the line at the bottom and the corner button */
    *k = sc;
}

/* the minimap: where it is on the screen, and how the map is scaled into it */
typedef struct {
    f32 x, y, w, h;
    f64 k;      /* minimap pixels per map unit */
    Box64 root; /* the whole map */
} MiniMap;

/* from map coordinates to the minimap's */
internal f32 mini_x(MiniMap *m, f64 map_x) {
    return m->x + (f32)((map_x - m->root.x) * m->k);
}

internal f32 mini_y(MiniMap *m, f64 map_y) {
    return m->y + (f32)((map_y - m->root.y) * m->k);
}

internal f32 mini_len(MiniMap *m, f64 map_len) {
    return (f32)(map_len * m->k);
}

/* put away: a button like the corner one, just above it, a little map on it to bring the minimap back */
internal void draw_mini_away(View *v) {
    Gfx *g = v->g;
    f32 s = U(v, PANELS_BUTTON), tx = v->W - s - U(v, 14), ty = v->H - 2 * s - U(v, 6 + 8);
    b32 over = mouse_in(v, tx, ty, s, s);
    square_button(v, tx, ty, s, over, b_false);
    Color ic = over ? v->pal.ink : v->pal.dim;
    Gfx_Frame(g, tx + s * 0.24f, ty + s * 0.28f, s * 0.52f, s * 0.44f, Max(1, U(v, 1.5f)), ic);
    g->rect(g->ctx, tx + s * 0.36f, ty + s * 0.40f, s * 0.16f, s * 0.12f, ic);
    hot_add(v, tx, ty, s, s, Hot_MiniSize, 0);
}

/* Directories and files, a few levels deep, enough to recognise the shape;
 * the layers that are on, as on the map (a directory deeper than the
 * minimap goes shows what is inside it). What changed is drawn last: it wins. */
internal void draw_mini_places(View *v, MiniMap *m) {
    Gfx *g = v->g;
    Index *ix = v->ix;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        if (n->depth == 0 || n->depth > 3 || v->cls[i] == 2) {
            continue;
        }
        Box64 b = v->box[i];
        f32 bx = mini_x(m, b.x), by = mini_y(m, b.y), bw = mini_len(m, b.w), bh = mini_len(m, b.h);
        if (bw < 1.5f || bh < 1.5f) {
            continue;
        }
        b32 is_dir = v->cls[i] == 0, is_file = v->cls[i] == 1;
        g->rect(g->ctx, bx, by, bw, bh, Fade(v->pal.ink, is_dir ? 0.07f : 0.13f));

        b32 open = is_dir && n->depth < 3;
        draw_layer_paint(v, i, bx, by, bw, bh, open, 0);
        draw_layer_mark(v, i, bx, by, bw, bh, open);

        if ((v->mod[i] & 3) && is_file) {
            g->rect(g->ctx, bx, by, Max(bw, 2), Max(bh, 2), Fade(v->pal.glow, 0.9f));
        }
        f32 a;
        Color lit;
        if (is_file && change_lit(v, i, &a, &lit)) {
            bw = Max(bw, 2);
            bh = Max(bh, 2);
            if (v->change[i] == Change_Removed && Min(bw, bh) >= 4) { /* hollow, as on the map */
                Gfx_Frame(g, bx, by, bw, bh, 1, Fade(lit, a));
                draw_change_small(v, v->change[i], bx + 1, by + 1, bw - 2, bh - 2, a * 0.8f, lit);
            } else
                g->rect(g->ctx, bx, by, bw, bh, Fade(lit, a));
        }
    }
}

/* the selection, outlined, and the pins, as dots */
internal void draw_mini_marks(View *v, MiniMap *m) {
    Gfx *g = v->g;
    if (v->sel.at != NONE) {
        Box64 b = v->box[v->sel.at];
        g->rect(g->ctx, mini_x(m, b.x) - 1, mini_y(m, b.y) - 1, Max(3, mini_len(m, b.w) + 2),
                Max(3, mini_len(m, b.h) + 2), v->pal.out);
    }
    for (u32 q = 0; q < v->pin_count; q++) {
        u32 at = Idx_Find(v->ix, Str8(v->pins[q].id, v->pins[q].id_len));
        if (at == NONE) {
            continue;
        }
        Box64 b = v->box[at];
        Gfx_Disc(g, mini_x(m, b.x + b.w / 2), mini_y(m, b.y + b.h / 2), U(v, 3), v->pal.kinds[5]);
    }
}

/* what the window shows, as a frame, kept inside the minimap and at least 3 pixels a side */
internal void draw_mini_window(View *v, MiniMap *m) {
    Gfx *g = v->g;
    /* the window's corners, on the map */
    f64 vx0 = (0 - v->ox) / v->s, vy0 = (0 - v->oy) / v->s;
    f64 vx1 = (v->W - v->ox) / v->s, vy1 = (v->H - v->oy) / v->s;

    f32 fx0 = Clamp(m->x, mini_x(m, vx0), m->x + m->w), fx1 = Clamp(m->x, mini_x(m, vx1), m->x + m->w);
    f32 fy0 = Clamp(m->y, mini_y(m, vy0), m->y + m->h), fy1 = Clamp(m->y, mini_y(m, vy1), m->y + m->h);
    if (fx1 - fx0 < 3) {
        fx1 = fx0 + 3;
    }
    if (fy1 - fy0 < 3) {
        fy1 = fy0 + 3;
    }
    g->rect(g->ctx, fx0, fy0, fx1 - fx0, fy1 - fy0, Fade(v->pal.turn, 0.14f));
    Gfx_Frame(g, fx0, fy0, fx1 - fx0, fy1 - fy0, Max(1, U(v, 1.5f)), v->pal.turn);
}

/* the button over the minimap's top right corner: bigger when small, away when big */
internal void draw_mini_size_button(View *v, MiniMap *m) {
    Gfx *g = v->g;
    f32 bt = U(v, 20);
    f32 tx = m->x + m->w - bt, ty = m->y;
    b32 over = mouse_in(v, tx, ty, bt, bt);
    g->rect(g->ctx, tx, ty, bt, bt, Fade(v->pal.panel, over ? 1.0f : 0.82f));
    Gfx_Frame(g, tx, ty, bt, bt, 1, v->pal.panel_line);
    Color ink = over ? v->pal.ink : v->pal.dim;
    if (v->mini_size == 0) {
        /* two corners pulling apart: make it big */
        f32 m_ = bt * 0.26f, t = 1.5f, arm = bt * 0.26f;
        g->rect(g->ctx, tx + bt - m_ - arm, ty + m_, arm, t, ink);
        g->rect(g->ctx, tx + bt - m_ - t, ty + m_, t, arm, ink);
        g->rect(g->ctx, tx + m_, ty + bt - m_ - t, arm, t, ink);
        g->rect(g->ctx, tx + m_, ty + bt - m_ - arm, t, arm, ink);
    } else {
        /* a bar at the bottom: put it away */
        g->rect(g->ctx, tx + bt * 0.26f, ty + bt * 0.66f, bt * 0.48f, 2, ink);
    }
    hot_add(v, tx, ty, bt, bt, Hot_MiniSize, 0);
}

/* the whole map, small, in the bottom right corner (not in a small window) */
internal void draw_mini(View *v) {
    if (!mini_fits(v)) {
        return;
    }
    if (v->mini_size == 2) {
        draw_mini_away(v);
        return;
    }
    MiniMap m;
    mini_geo(v, &m.x, &m.y, &m.w, &m.h, &m.k);
    m.root = v->box[v->ix->root];

    f32 pad = U(v, 6);
    panel(v, m.x - pad, m.y - pad, m.w + pad * 2, m.h + pad * 2);
    hot_add(v, m.x - pad, m.y - pad, m.w + pad * 2, m.h + pad * 2, Hot_Mini, 0);
    draw_mini_places(v, &m);
    draw_mini_marks(v, &m);
    draw_mini_window(v, &m);
    draw_mini_size_button(v, &m);
}

/* clang-format off */
internal char const *help_lines[] = {
    "drag  \xc2\xb7  wheel", "move, zoom",
    "middle button", "move, from anywhere",
    "drag on code", "pans; to select text (Ctrl+C copies it), set left to select (,)",
    "click", "select",
    "click a line", "go to its other end",
    "double-click", "go there",
    "Enter", "zoom in to read the selection",
    "+   -", "zoom",
    "right click", "menu",
    "Shift+click", "select a second place",
    "/", "search",
    "i", "write to an agent's session",
    "Ctrl+V", "search for what was copied",
    "[   ]", "back, forward",
    "Backspace", "trail: a step back along the links taken",
    "T", "trail: only its lines, or the links of the place too",
    "L", "every link of the map at once, or only the selection's",
    "h", "history",
    "s   p", "pin, list pins",
    "0", "whole map",
    "e", "open in editor",
    "w", "path between two places",
    "j   k", "next, previous use",
    "a", "all links, indirect too",
    "c", "next changed place",
    "f", "following mode",
    "Space", "pause changes and following",
    "F5", "look for changes now",
    "g", "detail level",
    "G", "group big files and folders",
    "m", "moving mode",
    "r   n   Delete", "rename, new file, remove",
    "u", "undo",
    "l", "label files",
    "x", "export as HTML",
    ",", "settings",
    "t", "light / dark",
    "Ctrl+T   Ctrl+Tab", "one more map in this window, the next one",
    "Ctrl+W", "close the project",
    "\\", "hide panels",
    "o", "editor: more of the selection",
    "Tab", "editor: the next topic",
    "Ctrl+F   Ctrl+L", "editor: search in it, only matching lines",
    "PgUp   PgDn", "editor: turn the page, or type its number",
    "e   q", "editor: change a value, close it",
    "Esc", "clear",
    "Ctrl+Q", "quit",
};
/* clang-format on */

/* the keys of help_lines that not every map offers, and what it has to offer for them: one of it is enough */
internal struct {
    char const *keys;
    u32 what;
} const help_if[] = { { "e", Source_Files },
                      { "m", Source_Move },
                      { "r   n   Delete", Source_Rename | Source_New | Source_Remove },
                      { "l", Source_Files },
                      { "G", Source_Files } };

/* the shortcuts there are on this map: their places in help_lines */
internal u32 help_shown(View *v, u32 *shown) {
    u32 n = 0;
    for (u32 i = 0; i < ArrayCount(help_lines) / 2; i++) {
        b32 offered = b_true;
        for (u32 k = 0; k < ArrayCount(help_if); k++)
            if (!strcmp(help_lines[i * 2], help_if[k].keys))
                offered = (v->cannot & help_if[k].what) != help_if[k].what;
        if (!offered)
            continue;
        shown[n++] = i;
    }
    return n;
}

internal void help_open(View *v) {
    v->help = b_true;
    v->help_rows = (Scrolled){ 0 };
}

#define HELP_COLUMNS 4
#define HELP_MORE    18 /* a row more of a line that is broken */

/* the shortcuts side by side: in each column the keys, as wide as its widest, then what they do */
typedef struct {
    u32 count, rows; /* rows: in each, but for the last */
    f32 keys_w[HELP_COLUMNS], text_w[HELP_COLUMNS], w[HELP_COLUMNS];
    f32 all_w;
} HelpColumns;

internal HelpColumns help_columns(View *v, u32 const *shown, u32 n, u32 count) {
    Gfx *g = v->g;
    f32 fs = U(v, 13);
    HelpColumns c = { .count = count, .rows = (n + count - 1) / count };
    for (u32 k = 0; k < count; k++) {
        for (u32 i = k * c.rows; i < n && i < (k + 1) * c.rows; i++) {
            char const *keys = help_lines[shown[i] * 2];
            char const *what = help_lines[shown[i] * 2 + 1];
            c.keys_w[k] = Max(c.keys_w[k], g->text_width(g->ctx, Font_Bold, fs, Str8C(TrC(keys))));
            c.text_w[k] = Max(c.text_w[k], g->text_width(g->ctx, Font_Sans, fs, Str8C(TrC(what))));
        }
        c.keys_w[k] += U(v, 24);
        c.w[k] = U(v, 20) + c.keys_w[k] + c.text_w[k] + U(v, 20);
        c.all_w += c.w[k];
    }
    return c;
}

/* how far down the shortcuts are: it can be taken and dragged, or its track clicked */
internal void help_scroll_bar(View *v, ListRoom *room) {
    Scrolled *rows = &v->help_rows;
    f32 track = room->bottom - room->top;
    rows->bar_top = room->top;
    rows->bar_track = track;
    rows->bar_h = Max(U(v, 24), track * track / (track + rows->over));
    f32 right = room->x + room->w, hit_w = U(v, 14);
    f32 y = rows->bar_top + (track - rows->bar_h) * (rows->at / rows->over);
    b32 on = rows->held || mouse_in(v, right - hit_w, room->top, hit_w, track);
    scroll_handle(v, right, y, rows->bar_h, on);
    hot_add(v, right - hit_w, room->top, hit_w, track, Hot_HelpBar, 0);
}

/* The shortcuts, in as many columns as it takes for all of them to be in the window, each column as wide as its own
 * longest line. In a small window, or with large letters, in as many as fit: then they scroll. Nothing is cut: if even
 * one column is too wide, what the keys do goes on in the next row. */
internal void draw_help(View *v) {
    Gfx *g = v->g;
    u32 shown[ArrayCount(help_lines) / 2];
    u32 n = help_shown(v, shown);
    f32 rh = U(v, HELP_ROW);
    f32 fs = U(v, 13);
    f32 pad = U(v, 14);
    f32 most_w = v->W - U(v, 16), most_h = v->H - U(v, 16);

    u32 fit = (u32)Max(1.0f, (v->H - U(v, 60)) / rh); /* rows the window has room for */
    HelpColumns c = help_columns(v, shown, n, Min((n + fit - 1) / fit, (u32)HELP_COLUMNS));
    while (c.all_w > most_w && c.count > 1)
        c = help_columns(v, shown, n, c.count - 1);
    b32 broken = c.all_w > most_w;
    if (broken) {
        c.text_w[0] = Max(U(v, 40), c.text_w[0] - (c.all_w - most_w));
        c.all_w = c.w[0] = most_w;
    }

    /* what each does, broken into lines, and how tall the rows are with that */
    ArenaTemp t = ScratchGet(0, 0);
    typedef struct {
        String8 lines[12];
        u32 count;
    } HelpWhat;
    HelpWhat *what = PushArray(t.arena, HelpWhat, n);
    f32 rows_h = c.rows * rh;
    for (u32 i = 0; i < n; i++) {
        String8 text = Str8C(TrC(help_lines[shown[i] * 2 + 1]));
        what[i].lines[0] = text;
        what[i].count = 1;
        if (broken)
            what[i].count =
                wrap_text(v, Font_Sans, fs, text, c.text_w[0], c.text_w[0], what[i].lines, ArrayCount(what[i].lines));
        rows_h += (what[i].count - 1) * U(v, HELP_MORE); /* (only one column is broken) */
    }

    f32 w = c.all_w, h = Min(rows_h + 2 * pad, most_h);
    f32 x = Max(U(v, 8), (v->W - w) / 2);
    f32 y = Max(U(v, 8), (v->H - h) / 2);
    Scrolled *rows = &v->help_rows;
    rows->room = h - 2 * pad;
    rows->over = Max(0, rows_h - rows->room);
    rows->at = Clamp(0, rows->at, rows->over);
    ListRoom room = { .x = x, .w = w, .top = y + pad, .bottom = y + h - pad };
    b32 scrolls = rows->over > 0;

    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    panel(v, x, y, w, h);
    if (scrolls)
        g->clip(g->ctx, x, room.top, w, room.bottom - room.top);
    f32 cx = x;
    for (u32 k = 0; k < c.count; k++) {
        f32 ty = room.top - rows->at;
        f32 left = cx + U(v, 20);
        for (u32 i = k * c.rows; i < n && i < (k + 1) * c.rows; i++) {
            f32 row_h = rh + (what[i].count - 1) * U(v, HELP_MORE);
            if (in_room(&room, ty, row_h)) {
                f32 base = ty + rh * 0.68f;
                g->text(g->ctx, Font_Bold, fs, left, base, Str8C(TrC(help_lines[shown[i] * 2])), v->pal.ink, 0);
                for (u32 line = 0; line < what[i].count; line++)
                    g->text(g->ctx, Font_Sans, fs, left + c.keys_w[k], base + line * U(v, HELP_MORE),
                            what[i].lines[line], v->pal.dim, 0);
            }
            ty += row_h;
        }
        cx += c.w[k];
    }
    if (scrolls) {
        g->unclip(g->ctx);
        help_scroll_bar(v, &room);
    }
    ScratchRelease(t);
}
