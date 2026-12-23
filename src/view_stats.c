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
#define STATS_W      250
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
    v->stats = rows;
    v->stat_count = n;
    v->stats_title = kept;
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

internal void draw_stats(View *v) {
    if (!v->stat_count)
        return;
    Gfx *g = v->g;
    f32 w = U(v, STATS_W), head = U(v, 26), rh = U(v, 21), gh = U(v, 20);
    /* left of the lines and layers, at their top; not over the search */
    f32 x = v->W - U(v, LAYERS_W) - U(v, 12) - U(v, 10) - w;
    f32 y = layers_below(v) ? U(v, 12 + 36 + 10) : U(v, 12);
    if (x < search_w(v) + U(v, 24))
        return;
    u32 groups = 0;
    for (u32 i = 0; i < v->stat_count; i++)
        groups += i == 0 || !Str8Match(v->stats[i].group, v->stats[i - 1].group);
    f32 h = v->stats_folded ? head + U(v, 2) : head + groups * gh + v->stat_count * rh + U(v, 8);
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

    f32 ty = y + head - U(v, 2);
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
    draw_stat_tip(v, x, tip_y, tip);
}
