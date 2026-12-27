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

/* a point seen on the screen, back to the flat screen, on what stands `z` high there */
internal void tilt_unproject_at(View *v, f32 sx, f32 sy, f32 z, f32 *x, f32 *y) {
    if (v->tilt <= 0) {
        *x = sx;
        *y = sy;
        return;
    }
    f32 c, sn, d0;
    tilt_basis(v, &c, &sn, &d0);
    f32 X = sx - v->W / 2, Y = sy - v->H / 2;
    f32 den = Max(c * d0 + Y * sn, d0 * 0.05f);
    f32 fy = (Y * (d0 - z * c) + z * sn * d0) / den; /* the flat Y that is seen at Y */
    f32 p = d0 / Max(d0 - fy * sn - z * c, d0 * 0.05f);
    *x = v->W / 2 + X / p;
    *y = v->H / 2 + fy;
}

/* ... on the map itself (height 0) */
internal void tilt_unproject(View *v, f32 sx, f32 sy, f32 *x, f32 *y) {
    tilt_unproject_at(v, sx, sy, 0, x, y);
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

/* ---- which block stands in front ----
 *
 * The eye is over the middle of the screen's width, nearer than the whole
 * map. Of two blocks apart in depth (y) the lower one is nearer. Of two
 * that share some depth, stand on the same side of the eye and are apart in
 * width, it is the one nearer to the middle, however far down either goes:
 * a tall box beside two short ones is behind both or in front of both. Two
 * on different sides never hide each other.
 *
 * That is no order a sort could be given (it says nothing of most pairs), but
 * it has no circles, as no two boxes share a place. So: far to near by the
 * lower edge, and before each block those that are behind it and would come
 * later. */

/* `a` stands beside `b`, further from the eye at eye_x. Two that touch are
 * apart, though the last bits of their edges say otherwise */
internal b32 beside_behind(Box64 const *a, Box64 const *b, f64 eye_x) {
    f64 hair = 1e-6 * (a->w + b->w), deep = 1e-6 * (a->h + b->h);
    if (a->y >= b->y + b->h - deep || b->y >= a->y + a->h - deep)
        return b_false; /* apart in depth */
    b32 right = b->x + b->w > eye_x + hair && a->x >= b->x + b->w - hair;
    b32 left = b->x < eye_x - hair && a->x + a->w <= b->x + hair;
    return right || left;
}

typedef struct {
    Box64 box;
    f64 foot; /* its lower edge */
    f64 off;  /* how far from the eye's x its middle is */
    u32 which;
    u32 state; /* 0 to come, 1 waiting for those behind it, 2 in the order */
} TiltBlock;

internal int cmp_tilt_block(void const *a, void const *b, void *ctx) {
    (void)ctx;
    TiltBlock const *x = a, *y = b;
    if (x->foot != y->foot)
        return x->foot < y->foot ? -1 : 1;
    if (x->off != y->off)
        return x->off > y->off ? -1 : 1; /* (in one row, the outer ones first) */
    return (x->which > y->which) - (x->which < y->which);
}

/* the boxes' numbers, far to near for an eye at eye_x: order[count] */
internal void tilt_order(Box64 const *boxes, u32 count, f64 eye_x, u32 *order) {
    ArenaTemp t = ScratchGet(0, 0);
    TiltBlock *b = PushArray(t.arena, TiltBlock, count);
    for (u32 i = 0; i < count; i++) {
        Box64 box = boxes[i];
        b[i] = (TiltBlock){ .box = box, .foot = box.y + box.h, .off = fabs(box.x + box.w / 2 - eye_x), .which = i };
    }
    Sort(b, count, sizeof(*b), cmp_tilt_block, 0);
    /* the topmost edge among each TILT_GROUP of them: most groups begin below a box, and are passed over whole */
    enum {
        TILT_GROUP = 64
    };
    f64 *top = PushArray(t.arena, f64, count / TILT_GROUP + 1);
    for (u32 i = 0; i < count; i++)
        top[i / TILT_GROUP] = i % TILT_GROUP ? Min(top[i / TILT_GROUP], b[i].box.y) : b[i].box.y;
    /* those that wait, each with how far it has looked for one behind it */
    struct {
        u32 at, next;
    } *stack = (void *)PushArray(t.arena, u64, count);
    u32 done = 0;
    for (u32 first = 0; first < count; first++) {
        if (b[first].state)
            continue;
        u32 depth = 0;
        stack[depth].at = first;
        stack[depth++].next = first + 1;
        b[first].state = 1;
        while (depth) {
            u32 at = stack[depth - 1].at, k = stack[depth - 1].next;
            while (k < count) {
                if (k % TILT_GROUP == 0 && top[k / TILT_GROUP] >= b[at].foot)
                    k += TILT_GROUP;
                else if (b[k].state || !beside_behind(&b[k].box, &b[at].box, eye_x))
                    k++;
                else
                    break;
            }
            if (k < count) {
                stack[depth - 1].next = k + 1;
                b[k].state = 1;
                stack[depth].at = k;
                stack[depth++].next = first + 1; /* (what is before the first is drawn) */
                continue;
            }
            b[at].state = 2;
            order[done++] = b[at].which;
            depth--;
        }
    }
    ScratchRelease(t);
}

internal void draw_node(View *v, u32 i);

/* A block as it is seen: its top, its near wall, which always faces the eye,
 * and of the two others the one toward the middle, if it shows. The corners
 * of a face, x and y each; how many faces */
internal u32 block_faces(View *v, u32 i, f32 face[3][8]) {
    Box64 b = cur_box(v, i);
    f32 x = (f32)(b.x * v->s + v->ox), y = (f32)(b.y * v->s + v->oy), w = (f32)(b.w * v->s), h = (f32)(b.h * v->s);
    f32 z = block_height(v, i);
    f32 fx[4], fy[4], tx[4], ty[4]; /* at the foot and at the top */
    f32 cx[4] = { x, x + w, x + w, x }, cy[4] = { y, y, y + h, y + h };
    for (int k = 0; k < 4; k++) {
        tilt_project(v, cx[k], cy[k], 0, &fx[k], &fy[k]);
        tilt_project(v, cx[k], cy[k], z, &tx[k], &ty[k]);
        face[0][k * 2] = tx[k];
        face[0][k * 2 + 1] = ty[k];
    }
    b32 left = x + w < v->W / 2, sided = left || x > v->W / 2;
    u32 walls[2][2] = { { 3, 2 }, { left ? 1 : 0, left ? 2 : 3 } };
    for (u32 k = 0; k < 2; k++) {
        u32 p = walls[k][0], q = walls[k][1];
        f32 wall[8] = { fx[p], fy[p], fx[q], fy[q], tx[q], ty[q], tx[p], ty[p] };
        MemCopy(face[k + 1], wall, sizeof(wall));
    }
    return sided ? 3 : 2;
}

/* one block: the sides that face the eye, then the top, with all a closed box shows on it */
internal void draw_block(View *v, u32 i) {
    Gfx *g = v->g;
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
    f32 face[3][8];
    u32 faces = block_faces(v, i, face);
    g->project = 0;
    g->quad(g->ctx, face[1], shade(fill, 0.80f));
    if (faces == 3)
        g->quad(g->ctx, face[2], shade(fill, 0.89f));
    Color edge = Fade(v->pal.ink, 0.25f);
    Gfx_Line(g, face[1][0], face[1][1], face[1][2], face[1][3], 1, edge);
    /* the top, and on it what the box shows */
    g->project = tilt_hook;
    v->tilt_z = z;
    v->in_block = b_true;
    draw_node(v, i);
    v->in_block = b_false;
    v->tilt_z = 0;
    v->pick[v->pick_count++] = i;
}

/* after the map's floor: the blocks, far to near */
internal void draw_blocks(View *v) {
    if (!v->block_count)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    Box64 *boxes = PushArray(t.arena, Box64, v->block_count);
    u32 *order = PushArray(t.arena, u32, v->block_count);
    for (u32 k = 0; k < v->block_count; k++)
        boxes[k] = cur_box(v, v->blocks[k]);
    tilt_order(boxes, v->block_count, (v->W / 2 - v->ox) / v->s, order);
    for (u32 k = 0; k < v->block_count; k++)
        draw_block(v, v->blocks[order[k]]);
    ScratchRelease(t);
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

/* the block that is seen at a point of the screen, its top or a wall; NONE if none */
internal u32 tilt_pick(View *v, f32 x, f32 y) {
    if (v->tilt <= 0)
        return NONE;
    for (u32 k = v->pick_count; k-- > 0;) {
        f32 face[3][8];
        u32 faces = block_faces(v, v->pick[k], face);
        for (u32 f = 0; f < faces; f++) {
            if (in_quad(face[f], x, y))
                return v->pick[k];
        }
    }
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
