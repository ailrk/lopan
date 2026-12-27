/* The marks of a change on a box (part of view.c). Each kind has its colour (v->pal.change); not everybody sees those
 * apart, so each has a sign as well, in the box's corner and in the legend, and what was removed is dashed. On a box
 * too small for a sign, how much of it is filled says the most: new all of it, removed hollow. */

#define SIGN_MIN 9.0  /* the least side of a sign's square */
#define SIGN_MAX 15.0 /* and the most */
#define SIGN_BOX 14.0 /* a box lower or narrower has no room for one */

/* the sign of a kind, in a square of side `s`: + new, - removed, a triangle up or down for a size, three dots for busy,
 * a dot for what was changed in place */
internal void draw_change_sign(View *v, u32 kind, f32 x, f32 y, f32 s, Color c) {
    Gfx *g = v->g;
    /* on whole pixels, so that its bars meet and are as thick as each other */
    f32 t = Max(2, floorf(s * 0.16f)), r = Max(2, floorf(s * 0.3f - t / 2)) + t / 2;
    f32 cx = floorf(x + s / 2 - t / 2 + 0.5f) + t / 2, cy = floorf(y + s / 2 - t / 2 + 0.5f) + t / 2;
    switch (kind) {
    case Change_New: /* (three bars that don't lie on each other: it may be seen through) */
        g->rect(g->ctx, cx - t / 2, cy - r, t, 2 * r, c);
        g->rect(g->ctx, cx - r, cy - t / 2, r - t / 2, t, c);
        g->rect(g->ctx, cx + t / 2, cy - t / 2, r - t / 2, t, c);
        break;
    case Change_Removed:
        g->rect(g->ctx, cx - r, cy - t / 2, 2 * r, t, c);
        break;
    case Change_Grew:
    case Change_Shrank: {
        f32 d = kind == Change_Grew ? -1.0f : 1.0f, base = cy - d * r * 0.7f;
        f32 tip[8] = { cx, cy + d * r, cx + r, base, cx, base, cx - r, base };
        g->quad(g->ctx, tip, c);
        break;
    }
    case Change_Busy:
        for (i32 k = -1; k <= 1; k++)
            g->rect(g->ctx, cx + (f32)k * 2 * t - t / 2, cy - t / 2, t, t, c);
        break;
    default:
        g->rect(g->ctx, cx - r * 0.65f, cy - r * 0.65f, r * 1.3f, r * 1.3f, c);
        break;
    }
}

/* one side of a dashed frame, `len` long: a dash at each end. Only what is in sight, from `lo` to `hi` along it */
internal void draw_dashes(View *v, f32 x, f32 y, f32 len, f32 t, b32 across, f32 lo, f32 hi, Color c) {
    Gfx *g = v->g;
    f32 n = Max(1, floorf(len / (2 * Max(U(v, 5), 2 * t)) + 0.5f)); /* so many gaps */
    f32 dash = len / (2 * n + 1);
    for (f32 k = Max(0, floorf(lo / (2 * dash))); k <= n && 2 * k * dash < hi; k++) {
        f32 at = 2 * k * dash;
        g->rect(g->ctx, across ? x + at : x, across ? y : y + at, across ? dash : t, across ? t : dash, c);
    }
}

internal void draw_dashed_frame(View *v, f32 x, f32 y, f32 w, f32 h, f32 t, Color c) {
    draw_dashes(v, x, y, w, t, b_true, v->vx0 - x, v->vx1 - x, c);
    draw_dashes(v, x, y + h - t, w, t, b_true, v->vx0 - x, v->vx1 - x, c);
    /* (the corners are the other two's) */
    draw_dashes(v, x, y + t, h - 2 * t, t, b_false, v->vy0 - y - t, v->vy1 - y - t, c);
    draw_dashes(v, x + w - t, y + t, h - 2 * t, t, b_false, v->vy0 - y - t, v->vy1 - y - t, c);
}

/* the side of the sign on a box of that size; 0: no room for one */
internal f32 change_sign_side(View *v, f32 w, f32 h) {
    f32 small = Min(w, h);
    return small < U(v, SIGN_BOX) ? 0 : floorf(Clamp(U(v, SIGN_MIN), small * 0.4f, U(v, SIGN_MAX)));
}

/* A box without room for a sign: how much of it is filled. `strong`: how much of the colour a filled part has */
internal void draw_change_small(View *v, u32 kind, f32 x, f32 y, f32 w, f32 h, f32 strong, Color lit) {
    Gfx *g = v->g;
    Color c = Fade(lit, strong);
    f32 half = h / 2;
    switch (kind) {
    case Change_New:
        g->rect(g->ctx, x, y, w, h, c);
        break;
    case Change_Removed:
        g->rect(g->ctx, x, y, w, h, Fade(v->pal.panel, strong));
        break;
    case Change_Grew:
        g->rect(g->ctx, x, y, w, half, c);
        break;
    case Change_Shrank:
        g->rect(g->ctx, x, y + half, w, half, c);
        break;
    case Change_Busy:
        break;
    default: /* a bar across its middle */
        g->rect(g->ctx, x + w * 0.3f, y, w * 0.4f, h, c);
        break;
    }
}

/* a change on a box: its frame, its sign. `line`: how high a line of the code is that can be read in it, down to its
 * corner; the sign hangs under the frame then, in the gap to the next box, which is a line high. 0: nothing is */
internal void draw_change(View *v, u32 kind, f32 x, f32 y, f32 w, f32 h, f32 line, f32 a, Color lit) {
    Gfx *g = v->g;
    f32 t = Max(2, U(v, 2.5f)), s = change_sign_side(v, w, h);
    Color c = Fade(lit, a);
    if (kind == Change_Removed && s > 0)
        draw_dashed_frame(v, x - t, y - t, w + 2 * t, h + 2 * t, t, c);
    else
        Gfx_Frame(g, x - t, y - t, w + 2 * t, h + 2 * t, t, c);
    if (s <= 0) {
        draw_change_small(v, kind, x, y, w, h, a * 0.35f, lit);
        return;
    }
    g->rect(g->ctx, x, y, w, h, Fade(lit, a * 0.10f));
    f32 sx = x + w - s, sy = y + h - s;
    if (line > 0) {
        s = floorf(Clamp(U(v, SIGN_MIN), line - t, s));
        sx = x + w + t - s;
        sy = y + h + t;
    }
    g->rect(g->ctx, sx, sy, s, s, c);
    draw_change_sign(v, kind, sx, sy, s, Fade(v->pal.panel, a));
}

/* the room a box's name has beside its sign: a low box has it at the name's height, a higher one under it */
internal f32 change_name_w(View *v, u32 i, f32 w, f32 h) {
    f32 a;
    Color lit;
    return h < U(v, 30) && change_lit(v, i, &a, &lit) ? w - change_sign_side(v, w, h) : w;
}
