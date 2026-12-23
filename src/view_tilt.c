/*
 * view_tilt.c: the map seen at a slant (the 3D view).
 *
 * The map is drawn as it always is, flat, and the renderer tilts every
 * corner on its way to the screen (Gfx.project): the far side of the map
 * goes up and gets smaller, as a sheet of paper on a table seen from a
 * chair. Over that, a few things stand up from the sheet: a place no
 * one has opened is a block, as tall as what the tint layer that is on
 * says of it (level, steps, churn, ...); and the lines of the selection
 * arch over the map from block to block.
 *
 * It is a way to look over a project, not to read it: zoomed in far
 * enough to read code, the map lies flat again, and the code, its uses,
 * its diff and its arrows are as they always are.
 *
 * "Flat screen" below is where something would be on the screen untilted
 * (x * s + ox); the tilt turns that, with a height, into where it is seen.
 */

internal b32 mouse_in(View *v, f32 x, f32 y, f32 w, f32 h);
internal void square_button(View *v, f32 x, f32 y, f32 s, b32 over, b32 dim);

#define TILT_ANGLE 0.56f  /* radians at full tilt: about 32 degrees */
#define TILT_RAISE 110.0f /* how tall the tallest block is, in interface pixels */
#define TILT_BASE  5.0f   /* the height of a block with nothing to say */

/* how far it is tilted now, and so how the flat screen turns into the screen */
internal void tilt_basis(View *v, f32 *c, f32 *sn, f32 *d0) {
    f32 a = v->tilt * TILT_ANGLE;
    *c = cosf(a);
    *sn = sinf(a);
    *d0 = 2.2f * Max(v->W, v->H); /* how far off the eye is: a little perspective */
}

/* a point of the flat screen, `z` pixels up from the map, where it is seen */
internal void tilt_project(View *v, f32 x, f32 y, f32 z, f32 *sx, f32 *sy) {
    if (v->tilt <= 0) {
        *sx = x;
        *sy = y;
        return;
    }
    f32 c, sn, d0;
    tilt_basis(v, &c, &sn, &d0);
    f32 X = x - v->W / 2, Y = y - v->H / 2, Z = z * v->tilt;
    f32 ty = Y * c - Z * sn, tz = Y * sn + Z * c;
    f32 p = d0 / Max(d0 - tz, d0 * 0.05f);
    *sx = v->W / 2 + X * p;
    *sy = v->H / 2 + ty * p;
}

/* a point seen on the screen, back to the flat screen, on the map itself (height 0) */
internal void tilt_unproject(View *v, f32 sx, f32 sy, f32 *x, f32 *y) {
    if (v->tilt <= 0) {
        *x = sx;
        *y = sy;
        return;
    }
    f32 c, sn, d0;
    tilt_basis(v, &c, &sn, &d0);
    f32 X = sx - v->W / 2, Y = sy - v->H / 2;
    f32 den = Max(c * d0 + Y * sn, d0 * 0.05f);
    f32 fy = Y * d0 / den; /* the flat Y that is seen at Y */
    f32 p = d0 / (d0 - fy * sn);
    *x = v->W / 2 + X / p;
    *y = v->H / 2 + fy;
}

/* the renderer's hook: what is drawn now stands at v->tilt_z */
internal void tilt_hook(void *user, f32 *x, f32 *y) {
    View *v = user;
    tilt_project(v, *x, *y, v->tilt_z, x, y);
}

/* the map point under a point of the screen */
internal void map_point(View *v, f32 px, f32 py, f64 *mx, f64 *my) {
    f32 fx, fy;
    tilt_unproject(v, px, py, &fx, &fy);
    *mx = (fx - v->ox) / v->s;
    *my = (fy - v->oy) / v->s;
}

/* close enough to read code: the map lies flat for it */
internal b32 tilt_reading(View *v) {
    return 2 * v->s >= TEXT_PX * v->ui;
}

/* the tilt glides to what is asked: tilted while asked for and not reading */
internal void tilt_step(View *v, f64 dt) {
    f32 want = v->tilt_on && !tilt_reading(v) ? 1.0f : 0.0f;
    if (v->tilt == want)
        return;
    f32 k = (f32)(1 - exp(-dt * 9.0));
    v->tilt += (want - v->tilt) * k;
    if (fabsf(want - v->tilt) < 0.004f)
        v->tilt = want;
}

/* the part of the flat screen in sight: with the tilt, more than the window,
 * most of all at the far side; and below it, what stands up into sight */
internal void tilt_view_bounds(View *v) {
    if (v->tilt <= 0) {
        v->vx0 = 0;
        v->vy0 = 0;
        v->vx1 = v->W;
        v->vy1 = v->H;
        return;
    }
    f32 xs[4], ys[4];
    tilt_unproject(v, 0, 0, &xs[0], &ys[0]);
    tilt_unproject(v, v->W, 0, &xs[1], &ys[1]);
    tilt_unproject(v, 0, v->H, &xs[2], &ys[2]);
    tilt_unproject(v, v->W, v->H, &xs[3], &ys[3]);
    v->vx0 = Min(Min(xs[0], xs[1]), Min(xs[2], xs[3]));
    v->vx1 = Max(Max(xs[0], xs[1]), Max(xs[2], xs[3]));
    v->vy0 = Min(ys[0], ys[1]);
    v->vy1 = Max(ys[2], ys[3]) + U(v, TILT_RAISE) * 1.3f;
}

/* drawing the map at a slant from here, or not */
internal void tilt_begin(View *v) {
    tilt_view_bounds(v);
    v->block_count = 0;
    v->pick_count = 0;
    v->tilt_z = 0;
    v->g->project = v->tilt > 0 ? tilt_hook : 0;
    v->g->project_user = v;
}

internal void tilt_end(View *v) {
    v->g->project = 0;
    v->tilt_z = 0;
}

/* drawn as a block: tilted, and not opened (what is inside is not drawn) */
internal b32 is_block(View *v, u32 i) {
    return v->tilt > 0 && !(N(v, i)->first_child != NONE && is_open(v, i));
}

/* how tall a block is, before the tilt: what the tint layer says, or a little */
internal f32 block_height(View *v, u32 i) {
    if (v->heat && v->heat[i] >= 0)
        return U(v, TILT_BASE) + v->heat[i] * U(v, TILT_RAISE);
    return U(v, TILT_BASE);
}

/* the height something on the map stands at: a block's top, or the map */
internal f32 stand_z(View *v, u32 i) {
    return i != NONE && is_block(v, i) ? block_height(v, i) : 0;
}

internal Color shade(Color c, f32 k) {
    c.r = (u8)(c.r * k);
    c.g = (u8)(c.g * k);
    c.b = (u8)(c.b * k);
    return c;
}

/* blocks are drawn far to near, so the nearer stand in front */
internal View *g_tilt_view;
internal int cmp_block(void const *a, void const *b, void *ctx) {
    (void)ctx;
    View *v = g_tilt_view;
    Box64 x = cur_box(v, *(u32 const *)a), y = cur_box(v, *(u32 const *)b);
    f64 ex = x.y + x.h, ey = y.y + y.h;
    if (ex != ey)
        return ex < ey ? -1 : 1;
    return (*(u32 const *)a > *(u32 const *)b) - (*(u32 const *)a < *(u32 const *)b);
}

internal void draw_node(View *v, u32 i);

/* one block: the sides that face the eye, then the top, with all a closed box shows on it */
internal void draw_block(View *v, u32 i) {
    Gfx *g = v->g;
    Box64 b = cur_box(v, i);
    f32 x = (f32)(b.x * v->s + v->ox), y = (f32)(b.y * v->s + v->oy), w = (f32)(b.w * v->s), h = (f32)(b.h * v->s);
    f32 z = block_height(v, i);
    Node *n = N(v, i);
    Color fill = v->cls[i] == 0 || v->grp[i] ? v->pal.dir[n->depth % 3]
                 : n->first_child != NONE    ? v->pal.file
                                             : leaf_color(v, n->kind);
    if (v->heat && v->heat[i] >= 0) {
        /* the sides take the layer's colour too, darker */
        f32 t = v->heat[i];
        Color hc = v->heat_style == 2 ? (t < 0.5f ? v->pal.kinds[0] : v->pal.kinds[5]) : v->pal.heat;
        f32 a = v->heat_style == 2 ? 0.08f + 0.55f * fabsf(t - 0.5f) * 2 : 0.05f + 0.62f * t * t;
        fill.r = (u8)(fill.r + (hc.r - fill.r) * a);
        fill.g = (u8)(fill.g + (hc.g - fill.g) * a);
        fill.b = (u8)(fill.b + (hc.b - fill.b) * a);
    }
    /* corners at the foot and at the top, where they are seen */
    f32 fx[4], fy[4], tx[4], ty[4];
    f32 cx[4] = { x, x + w, x + w, x }, cy[4] = { y, y, y + h, y + h };
    for (int k = 0; k < 4; k++) {
        tilt_project(v, cx[k], cy[k], 0, &fx[k], &fy[k]);
        tilt_project(v, cx[k], cy[k], z, &tx[k], &ty[k]);
    }
    g->project = 0;
    /* the near side always faces the eye; of the two others, the one toward the middle */
    f32 front[8] = { fx[3], fy[3], fx[2], fy[2], tx[2], ty[2], tx[3], ty[3] };
    g->quad(g->ctx, front, shade(fill, 0.80f));
    if (x + w < v->W / 2) {
        f32 q[8] = { fx[1], fy[1], fx[2], fy[2], tx[2], ty[2], tx[1], ty[1] };
        g->quad(g->ctx, q, shade(fill, 0.89f));
    } else if (x > v->W / 2) {
        f32 q[8] = { fx[0], fy[0], fx[3], fy[3], tx[3], ty[3], tx[0], ty[0] };
        g->quad(g->ctx, q, shade(fill, 0.89f));
    }
    Color edge = Fade(v->pal.ink, 0.25f);
    Gfx_Line(g, fx[3], fy[3], fx[2], fy[2], 1, edge);
    /* the top, and on it what the box shows */
    g->project = tilt_hook;
    v->tilt_z = z;
    v->in_block = b_true;
    draw_node(v, i);
    v->in_block = b_false;
    v->tilt_z = 0;
    /* where its top is seen, for a click */
    if (v->pick_count < ArrayCount(v->pick)) {
        v->pick[v->pick_count].node = i;
        for (int k = 0; k < 4; k++) {
            v->pick[v->pick_count].q[k * 2] = tx[k];
            v->pick[v->pick_count].q[k * 2 + 1] = ty[k];
        }
        v->pick_count++;
    }
}

/* after the map's floor: the blocks, far to near */
internal void draw_blocks(View *v) {
    if (!v->block_count)
        return;
    g_tilt_view = v;
    Sort(v->blocks, v->block_count, sizeof(u32), cmp_block, 0);
    for (u32 k = 0; k < v->block_count; k++)
        draw_block(v, v->blocks[k]);
}

internal b32 in_quad(f32 const *q, f32 x, f32 y) {
    b32 pos = b_false, neg = b_false;
    for (int k = 0; k < 4; k++) {
        f32 ax = q[k * 2], ay = q[k * 2 + 1], bx = q[((k + 1) % 4) * 2], by = q[((k + 1) % 4) * 2 + 1];
        f32 cr = (bx - ax) * (y - ay) - (by - ay) * (x - ax);
        if (cr > 0)
            pos = b_true;
        else if (cr < 0)
            neg = b_true;
    }
    return !(pos && neg);
}

/* the block whose top is under a point of the screen, the nearest first; NONE if none */
internal u32 tilt_pick(View *v, f32 x, f32 y) {
    if (v->tilt <= 0)
        return NONE;
    for (u32 k = v->pick_count; k-- > 0;)
        if (in_quad(v->pick[k].q, x, y))
            return v->pick[k].node;
    return NONE;
}

/* a line of the selection, arching from the top of one block to the top of another */
internal void tilt_arc(View *v, f32 ax, f32 ay, f32 za, f32 cx, f32 cy, f32 bx, f32 by, f32 zb, f32 thick, f32 dash,
                       Color c, f32 *seen) {
    enum {
        ARC_STEPS = 32 /* (N would hide the node accessor N()) */
    };
    f32 pts[(ARC_STEPS + 1) * 2];
    f32 len = sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
    f32 rise = Clamp(U(v, 24), len * 0.35f, U(v, 260));
    for (int k = 0; k <= ARC_STEPS; k++) {
        f32 u = (f32)k / ARC_STEPS, w = 1 - u;
        f32 px = w * w * ax + 2 * w * u * cx + u * u * bx, py = w * w * ay + 2 * w * u * cy + u * u * by;
        f32 z = za + (zb - za) * u + rise * 4 * u * w;
        tilt_project(v, px, py, z, &pts[k * 2], &pts[k * 2 + 1]);
    }
    void (*was)(void *, f32 *, f32 *) = v->g->project;
    v->g->project = 0;
    Gfx_Polyline(v->g, pts, ARC_STEPS, thick, dash, c);
    v->g->project = was;
    /* where it is seen, as a curve through its ends and its middle: for a click on it */
    if (seen) {
        seen[0] = pts[0];
        seen[1] = pts[1];
        seen[2] = 2 * pts[ARC_STEPS] - (pts[0] + pts[ARC_STEPS * 2]) / 2;
        seen[3] = 2 * pts[ARC_STEPS + 1] - (pts[1] + pts[ARC_STEPS * 2 + 1]) / 2;
        seen[4] = pts[ARC_STEPS * 2];
        seen[5] = pts[ARC_STEPS * 2 + 1];
    }
}

/* the button beside the corner one: the map at a slant, or flat */
internal void draw_tilt_button(View *v) {
    Gfx *g = v->g;
    f32 s = U(v, PANELS_BUTTON), x = v->W - 2 * s - U(v, 14 + 8), y = v->H - s - U(v, 6);
    b32 over = mouse_in(v, x, y, s, s);
    square_button(v, x, y, s, over, !v->tilt_on);
    /* a block seen from above at a slant: its top, its front, its side */
    Color ic = over || v->tilt_on ? v->pal.ink : v->pal.dim;
    f32 l = x + s * 0.26f, r = x + s * 0.62f, t = y + s * 0.26f, m = y + s * 0.44f, d = s * 0.14f;
    f32 lw = Max(1, U(v, 1.4f));
    Gfx_Line(g, l + d, t, r + d, t, lw, ic); /* the top */
    Gfx_Line(g, l, m, r, m, lw, ic);
    Gfx_Line(g, l + d, t, l, m, lw, ic);
    Gfx_Line(g, r + d, t, r, m, lw, ic);
    Gfx_Line(g, l, m, l, m + s * 0.28f, lw, ic); /* the front */
    Gfx_Line(g, r, m, r, m + s * 0.28f, lw, ic);
    Gfx_Line(g, l, m + s * 0.28f, r, m + s * 0.28f, lw, ic);
    Gfx_Line(g, r + d, t, r + d, t + s * 0.28f, lw, ic); /* the side */
    Gfx_Line(g, r + d, t + s * 0.28f, r, m + s * 0.28f, lw, ic);
    if (v->tilt_on)
        g->rect(g->ctx, l + lw, m + lw, r - l - 2 * lw, s * 0.28f - 2 * lw, Fade(ic, 0.25f));
    hot_add(v, x, y, s, s, Hot_Tilt, 0);
}

internal void tilt_toggle(View *v) {
    v->tilt_on = !v->tilt_on;
    if (v->tilt_on && tilt_reading(v))
        View_Toast(v, TR("zoom out to see 3D"), v->now);
    command(v, VCmd_Setting, Str8Lit("view"), 1, v->tilt_on ? Str8Lit("3d") : Str8(0, 0));
}
