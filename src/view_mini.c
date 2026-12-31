/*
 * The minimap: the whole map, small, on a disc in the bottom right corner, with the round buttons beside it.
 *
 * On the disc is the map as boxes, whatever the window shows, map or ring; over it five arcs say how far in one is,
 * from the whole of it to as near as it goes.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

#define MINI_SMALL  80.0f /* the disc's radius, in interface pixels */
#define MINI_BIG    110.0f
#define MINI_LEAST  46.0f /* smaller, one place can't be told from another: then only the buttons are there */
#define MINI_RIGHT  16.0f /* from the window's edge to what is drawn around the disc */
#define MINI_FOOT   44.0f
#define MINI_AROUND 14.0f /* the arcs' room around it */
#define MINI_BUTTON 18.0f /* a button's radius */
#define MINI_LEVELS 5

typedef enum {
    Corner_Ring,
    Corner_Tilt,
    Corner_Panels,
    Corner_Size,
    Corner_COUNT
} CornerButton;

/* where the disc is on the screen, and how the map is scaled onto it */
typedef struct {
    f32 cx, cy, r;
    f32 x, y, w, h; /* the map's part of it */
    f64 k;          /* minimap pixels per map unit */
    Box64 root;     /* the whole map */
} MiniMap;

/* the disc's radius, by what the panel of lines and layers above it leaves; 0: there is no place for it */
internal f32 mini_radius(View *v) {
    if (v->W < U(v, v->editor.open && v->editor.place == Place_Right ? 520 : 760) || v->H < U(v, 420))
        return 0;
    f32 top = v->look.panels_hidden ? 0 : v->layers_bottom;
    f32 room = v->H - top - U(v, MINI_FOOT + MINI_AROUND * 2 + 10);
    /* beside the panel of the selection, with the buttons at its left */
    f32 beside = v->W - left_w(v) - U(v, MINI_RIGHT + MINI_AROUND + MINI_BUTTON * 2 + 32);
    f32 r = Min(U(v, v->look.mini_size == 1 ? MINI_BIG : MINI_SMALL), Min(room, beside) / 2);
    return r >= U(v, MINI_LEAST) ? r : 0;
}

internal b32 mini_shown(View *v) {
    return v->look.mini_size != 2 && mini_radius(v) > 0;
}

internal MiniMap mini_geo(View *v) {
    MiniMap m = { .r = mini_radius(v), .root = v->box[v->ix->root] };
    m.cx = v->W - U(v, MINI_RIGHT + MINI_AROUND) - m.r;
    m.cy = v->H - U(v, MINI_FOOT + MINI_AROUND) - m.r;
    m.k = m.r * 1.24 / Max(1.0, Max(m.root.w, m.root.h));
    m.w = (f32)(m.root.w * m.k);
    m.h = (f32)(m.root.h * m.k);
    m.x = m.cx - m.w / 2;
    m.y = m.cy - m.h / 2 - m.r * 0.1f; /* (its name stands under it) */
    return m;
}

/* the buttons: along the disc's lower left, or, without it, in a row */
internal void corner_at(View *v, CornerButton which, f32 *x, f32 *y) {
    if (!mini_shown(v)) {
        *x = v->W - U(v, MINI_RIGHT + MINI_BUTTON) - (Corner_COUNT - 1 - which) * U(v, MINI_BUTTON * 2 + 6);
        *y = v->H - U(v, MINI_BUTTON + 8);
        return;
    }
    MiniMap m = mini_geo(v);
    f32 out = m.r + U(v, 32), step = 50.5f * U(v, 1) / out; /* as far apart on a disc of any size */
    f32 a = 2.985f - (f32)which * step;
    *x = m.cx + cosf(a) * out;
    *y = m.cy + sinf(a) * out;
}

/* where the line at the bottom ends: left of the buttons that stand as low */
internal f32 corner_left(View *v) {
    f32 left = v->W;
    for (u32 b = 0; b < Corner_COUNT; b++) {
        f32 x, y;
        corner_at(v, b, &x, &y);
        if (y + U(v, MINI_BUTTON) > v->H - U(v, 36))
            left = Min(left, x - U(v, MINI_BUTTON));
    }
    return left;
}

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

/* ---- round shapes ---- */

/* part of a circle, its edges soft; angles as cos and sin have them, y down */
internal void draw_arc(Gfx *g, f32 cx, f32 cy, f32 r, f32 a0, f32 a1, f32 thick, Color c) {
    enum {
        ARC_STEPS = 48
    };
    f32 p[(ARC_STEPS + 1) * 2];
    for (u32 round = 0; round < 2; round++) { /* in two halves: finer than one polyline can be */
        f32 from = a0 + (a1 - a0) * 0.5f * round;
        for (u32 k = 0; k <= ARC_STEPS; k++) {
            f32 a = from + (a1 - a0) * 0.5f * k / ARC_STEPS;
            p[k * 2] = cx + cosf(a) * r;
            p[k * 2 + 1] = cy + sinf(a) * r;
        }
        Gfx_Polyline(g, p, ARC_STEPS, thick, 0, c);
    }
}

/* a disc as round as it looks, whatever its size (Gfx_Disc is for dots) */
internal void draw_round(Gfx *g, f32 cx, f32 cy, f32 r, Color c) {
    enum {
        ROUND_STEPS = 48
    };
    f32 turn = 6.2831853f;
    for (u32 k = 0; k < ROUND_STEPS; k++) {
        f32 a = turn * k / ROUND_STEPS, half = turn * 0.5f / ROUND_STEPS;
        f32 q[8] = { cx,
                     cy,
                     cx + cosf(a) * r,
                     cy + sinf(a) * r,
                     cx + cosf(a + half) * r,
                     cy + sinf(a + half) * r,
                     cx + cosf(a + half * 2) * r,
                     cy + sinf(a + half * 2) * r };
        g->quad(g->ctx, q, c);
    }
    draw_arc(g, cx, cy, r, 0, turn, 1, c); /* its edge, soft */
}

/* ---- the buttons ---- */

/* a line of a button's picture, which is 20 units a side with its middle at (cx, cy) */
internal void icon_line(View *v, f32 cx, f32 cy, f32 const *at, u32 points, Color c) {
    f32 p[16];
    for (u32 k = 0; k < points * 2; k++)
        p[k] = (k % 2 ? cy : cx) + U(v, at[k] - 10);
    Gfx_Polyline(v->g, p, (int)points - 1, U(v, 1.5f), 0, c);
}

internal void draw_corner_button(View *v, CornerButton which) {
    static u32 const kinds[Corner_COUNT] = { Hot_Ring, Hot_Tilt, Hot_Panels, Hot_MiniSize };
    String8 tips[Corner_COUNT] = { TR("Map or ring"), v->ring.asked ? TR(RING_FLAT) : TR("The map in 3D"),
                                   TR("Show or hide the panels"), TR("The minimap's size") };
    Gfx *g = v->g;
    f32 x, y, r = U(v, MINI_BUTTON);
    corner_at(v, which, &x, &y);
    hot_add(v, x - r, y - r, r * 2, r * 2, Hot_Panel, 0); /* what is under it isn't pointed at */
    b32 over = mouse_in(v, x - r, y - r, r * 2, r * 2);
    b32 on = (which == Corner_Ring && v->ring.asked) || (which == Corner_Tilt && v->look.tilted && !v->ring.asked);
    draw_round(g, x, y, r, on ? v->pal.turn : v->pal.panel);
    draw_arc(g, x, y, r - 0.5f, 0, 6.2831853f, 1, on ? v->pal.turn : v->pal.panel_line);
    Color c = on ? v->pal.panel : over ? v->pal.ink : v->pal.dim;
    if (which == Corner_Tilt && v->ring.asked)
        c = Fade(v->pal.dim, 0.4f); /* not here */
    if (over)
        tip_ask(v, x - r, r * 2, y - r, r * 2, tips[which]);
    f32 line = U(v, 1.5f);
    switch (which) {
    case Corner_Ring: {
        f32 const up[] = { 10, 2, 10, 5.4f }, right[] = { 17, 14, 14, 12.3f }, left[] = { 3, 14, 6, 12.3f };
        draw_arc(g, x, y, U(v, 8), 0, 6.2831853f, line, c);
        draw_arc(g, x, y, U(v, 4.6f), 0, 6.2831853f, line, c);
        icon_line(v, x, y, up, 2, c);
        icon_line(v, x, y, right, 2, c);
        icon_line(v, x, y, left, 2, c);
    } break;
    case Corner_Tilt: {
        f32 const cube[] = { 3, 7, 10, 3, 17, 7, 17, 14, 10, 18, 3, 14, 3, 7 };
        f32 const front[] = { 3, 7, 10, 11, 17, 7 }, edge[] = { 10, 11, 10, 18 };
        icon_line(v, x, y, cube, 7, c);
        icon_line(v, x, y, front, 3, c);
        icon_line(v, x, y, edge, 2, c);
    } break;
    case Corner_Panels: {
        f32 const window[] = { 10, 4, 17, 4, 17, 16, 3, 16, 3, 4, 10, 4 }, side[] = { 8, 4, 8, 16 };
        icon_line(v, x, y, window, 6, c);
        icon_line(v, x, y, side, 2, c);
    } break;
    case Corner_Size: {
        f32 const out[] = { 12, 4, 16, 4, 16, 8 }, in[] = { 8, 16, 4, 16, 4, 12 };
        icon_line(v, x, y, out, 3, c);
        icon_line(v, x, y, in, 3, c);
    } break;
    case Corner_COUNT:
        break;
    }
    hot_add(v, x - r, y - r, r * 2, r * 2, kinds[which], 0);
}

/* ---- the disc ---- */

/* is it in a file? Too small for the minimap. (A map without files has all its boxes there, as deep as they are drawn) */
internal b32 mini_in_file(View *v, u32 i) {
    for (u32 up = N(v, i)->parent; up != NONE; up = N(v, up)->parent)
        if (v->cls[up] == 1)
            return b_true;
    return b_false;
}

/* Directories and files, a few levels deep, enough to recognise the shape;
 * the layers that are on, as on the map (a directory deeper than the
 * minimap goes shows what is inside it). What changed is drawn last: it wins. */
internal void draw_mini_places(View *v, MiniMap *m) {
    Gfx *g = v->g;
    Index *ix = v->ix;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        if (n->depth == 0 || n->depth > 3 || (v->cls[i] == 2 && mini_in_file(v, i))) {
            continue;
        }
        Box64 b = v->box[i];
        f32 bx = mini_x(m, b.x), by = mini_y(m, b.y), bw = mini_len(m, b.w), bh = mini_len(m, b.h);
        if (bw < 1.5f || bh < 1.5f) {
            continue;
        }
        b32 is_file = v->cls[i] == 1, is_dir = !is_file && (v->cls[i] == 0 || n->first_child != NONE);
        g->rect(g->ctx, bx, by, bw, bh, Fade(v->pal.mini, is_dir ? 0.28f : 0.8f));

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
                Max(3, mini_len(m, b.h) + 2), v->pal.turn);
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
    Gfx_Frame(g, fx0, fy0, fx1 - fx0, fy1 - fy0, U(v, 2), v->pal.out);
}

/* How far in one is, 0 to 4: the whole of it, then even steps to as near as it goes. By the scale alone, not by what is
 * in the middle: so it never goes back while one zooms in, and holds for the ring, too */
internal u32 mini_level(View *v) {
    f64 whole = whole_scale(v) * 1.1, nearest = nearest_scale(v);
    if (v->s <= whole || nearest <= whole)
        return 0;
    f64 in = log(v->s / whole) / log(nearest / whole);
    return 1 + Min((u32)(in * (MINI_LEVELS - 1)), MINI_LEVELS - 2);
}

/* what the window shows: the innermost box around its middle that is large in it */
internal String8 mini_name(View *v) {
    if (v->ring.asked)
        return TR("whole map");
    Box64 root = v->box[v->ix->root];
    f64 wide = Max(root.w, 1.0), high = Max(root.h, 1.0);
    f64 x0 = clamp01((-v->ox / v->s - root.x) / wide), x1 = clamp01(((v->W - v->ox) / v->s - root.x) / wide);
    f64 y0 = clamp01((-v->oy / v->s - root.y) / high), y1 = clamp01(((v->H - v->oy) / v->s - root.y) / high);
    if ((x1 - x0) * (y1 - y0) >= 0.8)
        return TR("whole map");
    f64 mx = (v->W / 2 - v->ox) / v->s, my = (v->H / 2 - v->oy) / v->s;
    u32 at = v->ix->root;
    for (b32 in = b_true; in;) {
        in = b_false;
        for (u32 c = N(v, at)->first_child; c != NONE && !in; c = N(v, c)->next_sibling) {
            Box64 b = v->box[c];
            in = mx >= b.x && my >= b.y && mx < b.x + b.w && my < b.y + b.h && b.w * v->s > v->W * 0.3;
            if (in)
                at = c;
        }
    }
    return display_name(v, at);
}

/* the disc, if there is room, and the buttons, which are always there */
internal void draw_mini(View *v) {
    Gfx *g = v->g;
    if (mini_shown(v)) {
        MiniMap m = mini_geo(v);
        draw_round(g, m.cx, m.cy, m.r, v->pal.disc);
        hot_add(v, m.cx - m.r, m.cy - m.r, m.r * 2, m.r * 2, Hot_Panel, 0);
        hot_add(v, m.cx - m.r, m.cy - m.r, m.r * 2, m.r * 2, Hot_Mini, 0);
        draw_mini_places(v, &m);
        draw_mini_marks(v, &m);
        if (!v->ring.asked)
            draw_mini_window(v, &m);
        String8 name = mini_name(v), shown;
        u32 level = mini_level(v);
        f32 half = 3.14159265f, each = half / MINI_LEVELS;
        for (u32 k = 0; k < MINI_LEVELS; k++)
            draw_arc(g, m.cx, m.cy, m.r + U(v, 9), half + k * each + 0.05f, half + (k + 1) * each - 0.05f,
                     U(v, k == level ? 3 : 1), k == level ? v->pal.ink : v->pal.dim);
        u8 buf[200];
        f32 fs = U(v, 11), w = text_fit(v, Font_Sans, fs, name, m.r * 1.35f, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs, m.cx - w / 2, m.cy + m.r * 0.72f, shown, v->pal.ink, 0);
    }
    for (u32 b = 0; b < Corner_COUNT; b++)
        draw_corner_button(v, b);
}
