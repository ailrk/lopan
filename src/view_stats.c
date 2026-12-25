/*
 * A source's stats panel: what a source elsewhere says about itself, in
 * rows (docs/remote.md: stat lines), on a card left of the lines and
 * layers. Its width is fixed, and so is how much of each field fits, as
 * the protocol says: a source fits its rows to it, and says more in a
 * row's tooltip, which may be as wide as it needs.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* as the protocol has them: at most this many characters of each field */
#define STAT_GROUP_CHARS 28
#define STAT_NAME_CHARS  12
#define STAT_VALUE_CHARS 10
/* the card and its columns (UI units): a name, the chart, the value */
#define STAT_NAME_W  90
#define STAT_CHART_W 52
#define STAT_VALUE_W 72

/* `s` cut to `max` characters (UTF-8), with an ellipsis; *cut if it was */
internal String8 stat_cut(String8 s, u32 max, u8 *buf, usize cap, b32 *cut) {
    u32 chars = 0;
    usize at = 0;
    while (at < s.size && chars < max) {
        at++;
        while (at < s.size && (s.str[at] & 0xc0) == 0x80)
            at++;
        chars++;
    }
    if (at >= s.size)
        return s;
    *cut = b_true;
    usize n = Min(at, cap - 3);
    MemCopy(buf, s.str, n);
    MemCopy(buf + n, "\xe2\x80\xa6", 3);
    return Str8(buf, n + 3);
}

void View_SetStats(View *v, String8 title, String8 lines) {
    Arena *next = ArenaAlloc(GB(1));
    u32 count = 0;
    for (String8 rest = lines; rest.size;)
        count += Str8Eat(&rest, '\n').size > 0;
    StatRow *rows = PushArray(next, StatRow, count + 1);
    u32 n = 0;
    for (String8 rest = lines; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        if (!Str8Match(Str8Eat(&line, '\t'), Str8Lit("stat")) || !line.size)
            continue; /* a bare stat: none */
        StatRow *r = &rows[n++];
        String8 *field[] = { &r->group, &r->name, &r->value, 0, &r->place, &r->tip };
        String8 fill = { 0 };
        for (u32 k = 0; k < ArrayCount(field); k++) {
            String8 f = Str8Unescape(next, Str8Eat(&line, '\t'));
            if (k == 3)
                fill = f;
            else
                *field[k] = f;
        }
        r->fill = fill.size ? Clamp(0.0f, (f32)atof(Str8CStr(next, fill)), 1.0f) : -1.0f;
        /* what this row was before (the same group and name): its chart goes on */
        for (u32 o = 0; o < v->stat_count; o++) {
            StatRow *was = &v->stats[o];
            if (!Str8Match(was->group, r->group) || !Str8Match(was->name, r->name))
                continue;
            r->history_count = was->history_count;
            MemCopy(r->history, was->history, sizeof(r->history));
            break;
        }
        if (r->fill >= 0) {
            if (r->history_count == STAT_HISTORY) {
                MemMove(r->history, r->history + 1, sizeof(f32) * (STAT_HISTORY - 1));
                r->history_count--;
            }
            r->history[r->history_count++] = r->fill;
        }
    }
    String8 kept = Str8Copy(next, title);
    if (v->stats_arena)
        ArenaRelease(v->stats_arena);
    v->stats_arena = next;
    b32 card_came = !v->stat_count && n;
    v->stats = rows;
    v->stat_count = n;
    v->stats_title = kept;

    /* the card takes room the first fit didn't know of: fitted again beside
     * it, if nobody has moved the map since */
    if (card_came && v->ix && camera_as_fitted(v))
        View_Fit(v);
}

/* a tooltip as wide as its longest line (lines break at \n only), left of `right` */
internal void draw_stat_tip(View *v, f32 right, f32 cy, String8 text) {
    if (!text.size)
        return;
    Gfx *g = v->g;
    f32 fs = U(v, 12.5f), pad = U(v, 10), lh = U(v, 17);
    String8 lines[24];
    u32 count = 0;
    for (String8 rest = text; rest.size && count < ArrayCount(lines);)
        lines[count++] = Str8Eat(&rest, '\n');
    f32 widest = 0;
    for (u32 i = 0; i < count; i++)
        widest = Max(widest, g->text_width(g->ctx, Font_Sans, fs, lines[i]));
    f32 w = widest + pad * 2, h = count * lh + pad * 1.4f;
    f32 x = Max(U(v, 8), right - w - U(v, 10)), y = Clamp(U(v, 8), cy - h / 2, v->H - h - U(v, 8));
    Gfx_Round(g, x + 1, y + 3, w, h, U(v, 7), Rgba(0x000000, 0.10f));
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, 8), v->pal.panel_line);
    Gfx_Round(g, x, y, w, h, U(v, 7), v->pal.panel);
    for (u32 i = 0; i < count; i++)
        g->text(g->ctx, Font_Sans, fs, x + pad, y + pad * 0.7f + (i + 0.72f) * lh, lines[i], v->pal.ink, 0);
}

/* the row's last few FILLs, 0 at the bottom and 1 at the top, the newest at the right */
internal void draw_stat_chart(View *v, StatRow *r, f32 x, f32 y, f32 w, f32 h) {
    Gfx *g = v->g;
    g->rect(g->ctx, x, y + h, w, 1, v->pal.panel_line);
    if (!r->history_count)
        return;
    f32 xy[STAT_HISTORY * 2], step = w / (STAT_HISTORY - 1);
    u32 n = r->history_count;
    for (u32 i = 0; i < n; i++) {
        xy[i * 2] = x + w - (n - 1 - i) * step;
        xy[i * 2 + 1] = y + h - r->history[i] * h;
    }
    if (n > 1)
        Gfx_Polyline(g, xy, (int)n - 1, U(v, 1.4f), 0, v->pal.in); /* n points: n - 1 segments */
    Gfx_Disc(g, xy[(n - 1) * 2], xy[(n - 1) * 2 + 1], U(v, 2), v->pal.in);
}

/* The cards of the top row, right to left: the lines and layers, then the
 * stats (when a source sends any), then the legend of change kinds. The
 * left edge of the next card's room; *y, the top they share */
internal f32 top_row_left(View *v, b32 with_stats, f32 *y) {
    *y = layers_below(v) ? U(v, 12 + 36 + 10) : U(v, 12);
    f32 x = v->W - U(v, 12);
    if (has_layers_card(v))
        x -= U(v, LAYERS_W);
    else
        x += U(v, 10); /* no card there: the next one starts at the edge, without the gap between two */
    if (with_stats && v->stat_count && x - U(v, 10) - U(v, STATS_W) >= search_w(v) + U(v, 24))
        x -= U(v, 10) + U(v, STATS_W);
    return x;
}

internal void draw_stats(View *v) {
    if (!v->stat_count)
        return;
    Gfx *g = v->g;
    f32 w = U(v, STATS_W), head = U(v, 26), rh = U(v, 21), gh = U(v, 20);
    /* left of the lines and layers, at their top; not over the search */
    f32 y, x = top_row_left(v, b_false, &y) - U(v, 10) - w;
    if (x < search_w(v) + U(v, 24))
        return;
    u32 groups = 0;
    for (u32 i = 0; i < v->stat_count; i++)
        groups += i == 0 || !Str8Match(v->stats[i].group, v->stats[i - 1].group);
    f32 h = v->stats_folded ? head + U(v, 2) : head + groups * gh + v->stat_count * rh + U(v, 8);
    /* no lower than the small map, where it is under the card: the rows scroll in what is left */
    f32 bottom = v->H - U(v, 12);
    if (v->mini_size != 2 && mini_fits(v)) {
        f32 mx, my, mw, mh;
        f64 mk;
        mini_geo(v, &mx, &my, &mw, &mh, &mk);
        if (mx - U(v, 6) < x + w)
            bottom = my - U(v, 6) - U(v, 10);
    }
    v->stats_over = Max(0.0f, h - (bottom - y));
    v->stats_scroll = Clamp(0, v->stats_scroll, v->stats_over);
    h -= v->stats_over;
    v->stats_x = x;
    v->stats_y = y;
    v->stats_w = w;
    v->stats_h = h;
    panel(v, x, y, w, h);
    if (mouse_in(v, x, y, w, head))
        g->rect(g->ctx, x, y, w, head, v->pal.hover);
    u8 tb[160];
    String8 title;
    text_fit(v, Font_Sans, U(v, 12.5f), v->stats_title, w - U(v, 44), &title, tb, sizeof(tb));
    g->text(g->ctx, Font_Sans, U(v, 12.5f), x + U(v, 12), y + head * 0.68f, title, v->pal.dim, 0);
    g->text(g->ctx, Font_Sans, U(v, 12.5f), x + w - U(v, 22), y + head * 0.68f,
            v->stats_folded ? Str8Lit("\xe2\x96\xb8") : Str8Lit("\xe2\x96\xbe"), v->pal.dim, 0);
    hot_add(v, x, y, w, head, Hot_StatFold, 0);
    if (v->stats_folded)
        return;

    f32 ty = y + head - U(v, 2) - v->stats_scroll;
    f32 rows_top = y + head - U(v, 2), rows_bottom = y + h - U(v, 4);
    g->clip(g->ctx, x, rows_top, w, rows_bottom - rows_top);
    String8 tip = { 0 };
    f32 tip_y = 0;
    u8 tip_buf[2048];
    for (u32 i = 0; i < v->stat_count; i++) {
        StatRow *r = &v->stats[i];
        if (i == 0 || !Str8Match(r->group, v->stats[i - 1].group)) {
            u8 gb[STAT_GROUP_CHARS * 4 + 4];
            b32 cut = b_false;
            String8 group = stat_cut(r->group, STAT_GROUP_CHARS, gb, sizeof(gb), &cut);
            g->text(g->ctx, Font_Bold, U(v, 11.5f), x + U(v, 12), ty + gh * 0.72f, group, v->pal.dim, 0);
            ty += gh;
        }
        if (ty + rh <= rows_top || ty >= rows_bottom) { /* scrolled out of sight: nothing drawn, nothing to click */
            ty += rh;
            continue;
        }
        b32 cut = b_false;
        u8 nb[STAT_NAME_CHARS * 4 + 4], vb[STAT_VALUE_CHARS * 4 + 4], fb[96];
        String8 name = stat_cut(r->name, STAT_NAME_CHARS, nb, sizeof(nb), &cut);
        String8 value = stat_cut(r->value, STAT_VALUE_CHARS, vb, sizeof(vb), &cut);
        if (mouse_in(v, x, ty, w, rh)) {
            g->rect(g->ctx, x, ty, w, rh, v->pal.hover);
            /* the tooltip: what was cut, whole, then what the source says of the row */
            int k = snprintf((char *)tip_buf, sizeof(tip_buf), "%.*s%s%.*s%s%.*s", cut ? (int)r->name.size : 0,
                             (char *)r->name.str, cut ? "  " : "", cut ? (int)r->value.size : 0, (char *)r->value.str,
                             cut && r->tip.size ? "\n" : "", Str8Expand(r->tip));
            tip = Str8(tip_buf, (usize)Clamp(0, k, (int)sizeof(tip_buf) - 1));
            tip_y = ty + rh / 2;
        }
        f32 nx = x + U(v, 12), cx = nx + U(v, STAT_NAME_W) + U(v, 6), vx = x + w - U(v, 12);
        String8 fit;
        text_fit(v, Font_Sans, U(v, 13), name, U(v, STAT_NAME_W), &fit, fb, sizeof(fb));
        g->text(g->ctx, Font_Sans, U(v, 13), nx, ty + rh * 0.7f, fit, v->pal.ink, 0);
        if (r->fill >= 0)
            draw_stat_chart(v, r, cx, ty + U(v, 4), U(v, STAT_CHART_W), rh - U(v, 9));
        f32 vw = text_fit(v, Font_Sans, U(v, 13), value, U(v, STAT_VALUE_W), &fit, fb, sizeof(fb));
        g->text(g->ctx, Font_Sans, U(v, 13), vx - vw, ty + rh * 0.7f, fit, v->pal.ink, 0);
        hot_add(v, x, ty, w, rh, Hot_Stat, i);
        ty += rh;
    }
    g->unclip(g->ctx);
    if (v->stats_over > 0) {
        /* how far down: a thin bar on its right */
        f32 track = rows_bottom - rows_top, bar = Max(U(v, 16), track * track / (track + v->stats_over));
        f32 by = rows_top + (track - bar) * (v->stats_scroll / v->stats_over);
        Gfx_Round(g, x + w - U(v, 5), by, U(v, 3), bar, U(v, 1.5f), v->pal.panel_line);
    }
    draw_stat_tip(v, x, tip_y, tip);
}

/* ---- the legend of change kinds: what the colours a change lights mean ---- */

#define LEGEND_W       150
#define LEGEND_SECONDS 60.0 /* a kind is in the legend while it lit something this recently */

internal String8 change_word(u32 k) {
    switch (k) {
    case Change_New:
        return TR("new");
    case Change_Removed:
        return TR("removed");
    case Change_Written:
        return TR("written");
    case Change_Busy:
        return TR("busy");
    case Change_Grew:
        return TR("grew");
    case Change_Shrank:
        return TR("shrank");
    default:
        return TR("changed");
    }
}

/* what a kind means, when the source doesn't say (docs/remote.md) */
internal String8 kind_about(u32 k) {
    switch (k) {
    case Change_New:
        return TR("something came here");
    case Change_Removed:
        return TR("something went away from here");
    case Change_Written:
        return TR("changed in place");
    case Change_Busy:
        return TR("busy, with nothing new to see");
    case Change_Grew:
        return TR("its size went up");
    case Change_Shrank:
        return TR("its size went down");
    default:
        return TR("changed");
    }
}

void View_SetKindMeaning(View *v, String8 kind, String8 text) {
    u32 k = change_kind(kind);
    if (k == Change_Plain)
        return; /* a kind it doesn't know */
    usize n = Min(text.size, sizeof(v->kind_meaning[k]));
    MemCopy(v->kind_meaning[k], text.str, n);
    v->kind_meaning_len[k] = (u32)n;
}

/* is the kind in the legend: lit something lately. A plain change only
 * beside another kind: alone, it needs no legend (a file saved) */
internal b32 kind_shown(View *v, u32 k) {
    b32 lately = v->kind_seen[k] > 0 && v->now - v->kind_seen[k] < LEGEND_SECONDS;
    if (k != Change_Plain)
        return lately;
    for (u32 o = 1; o < Change_Count; o++)
        if (o != Change_Written && v->kind_seen[o] > 0 && v->now - v->kind_seen[o] < LEGEND_SECONDS)
            return lately;
    return b_false;
}

/* nodes by their area, biggest first */
internal int cmp_bigger(void const *a, void const *b, void *ctx) {
    View *v = ctx;
    f64 x = N(v, *(u32 const *)a)->w * N(v, *(u32 const *)a)->h,
        y = N(v, *(u32 const *)b)->w * N(v, *(u32 const *)b)->h;
    return x > y ? -1 : x < y ? 1 : 0;
}

/* a click on a kind's row: the next node lit with that kind, the biggest first */
internal void kind_step(View *v, u32 k) {
    if (!v->ix || k >= Change_Count)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    u32 *lit = PushArrayNoZero(t.arena, u32, v->ix->node_count + 1), count = 0;
    for (u32 i = 0; i < v->ix->node_count; i++) {
        f32 a;
        Color c;
        if (v->change[i] == k && change_lit(v, i, &a, &c))
            lit[count++] = i;
    }
    /* the biggest first: what a change is most about (busy can light thousands) */
    Sort(lit, count, sizeof(u32), cmp_bigger, v);
    if (count)
        go_to(v, lit[v->kind_step[k]++ % count], b_true);
    ScratchRelease(t);
}

internal void draw_change_legend(View *v) {
    u32 rows = 0;
    for (u32 k = 0; k < Change_Count; k++)
        rows += kind_shown(v, k);
    if (!rows)
        return;
    Gfx *g = v->g;
    f32 w = U(v, LEGEND_W), head = U(v, 26), rh = U(v, 21);
    f32 y, x = top_row_left(v, b_true, &y) - U(v, 10) - w;
    if (x < search_w(v) + U(v, 24))
        return;
    f32 h = head + rows * rh + U(v, 6);
    panel(v, x, y, w, h);
    g->text(g->ctx, Font_Sans, U(v, 12.5f), x + U(v, 12), y + head * 0.68f, TR("Changes"), v->pal.dim, 0);
    f32 ty = y + head - U(v, 2);
    String8 tip = { 0 };
    f32 tip_y = 0;
    /* the plain change last: the others say more */
    for (u32 n = 0; n < Change_Count; n++) {
        u32 k = (n + 1) % Change_Count;
        if (!kind_shown(v, k))
            continue;
        if (mouse_in(v, x, ty, w, rh)) {
            g->rect(g->ctx, x, ty, w, rh, v->pal.hover);
            tip = v->kind_meaning_len[k] ? Str8(v->kind_meaning[k], v->kind_meaning_len[k]) : kind_about(k);
            tip_y = ty + rh / 2;
        }
        f32 bs = U(v, 11), bx = x + U(v, 12), by = ty + (rh - bs) / 2;
        Gfx_Round(g, bx, by, bs, bs, U(v, 3), v->pal.change[k]);
        g->text(g->ctx, Font_Sans, U(v, 13), bx + bs + U(v, 8), ty + rh * 0.7f, change_word(k), v->pal.ink, 0);
        hot_add(v, x, ty, w, rh, Hot_Kind, k);
        ty += rh;
    }
    draw_stat_tip(v, x, tip_y, tip);
}
