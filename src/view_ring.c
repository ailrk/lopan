/*
 * The map as a ring (lopan_ring.h says where each piece is): the same boxes, links, layers and selection, drawn around a
 * circle, with nothing of what is in the boxes. The round button by the minimap turns one into the other.
 *
 * Map and ring have a camera each. The one in use is the view's own (v->s, ox, oy), so moving, zooming, flying and the
 * way back work on the ring as on the map; the other is kept (v->ring.other). The ring is measured in the map's units,
 * around the middle of the map.
 *
 * On its way from one to the other (v->ring.shape, 0 the map, 1 the ring) each box is an outline between the two: its
 * upper edge becomes the outer side of its piece, its lower edge the inner one.
 *
 * What is too thin to be seen is drawn with its neighbours as one, so a map of any size costs what the window can show.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

internal void draw_pins(View *v);

#define RING_SECONDS       0.9
#define RING_BEND          0.86f     /* how far a line is drawn to the middle on its way */
#define RING_THIN          1.0f      /* pixels: what is thinner is drawn with its neighbours */
#define RING_SLIM          14.0      /* pixels: a piece not wider than this is drawn as a stroke */
#define RING_OPENS         4.0       /* pixels of the turn that a band has at least to show what is in it */
#define RING_HAZE          5000      /* so many lines at most behind the selection's: the strongest */
#define RING_HELD_MOST     4096      /* pixels a side of the held picture */
#define RING_PAIRS         (1 << 20) /* places for the pairs of files with a link between them, while they are counted */
#define RING_STRENGTHS     256       /* how many links a pair has, told apart up to here */
#define RING_EDGES_AT_ONCE 40000     /* a map with no more links than this is gathered in one frame */
#define RING_EDGES_A_FRAME 10000     /* of a larger one so many: a few milliseconds, where memory is far apart */
#define RING_SEEN          120000    /* pieces of one frame, at most */

/* ---- where it is ---- */

/* how many of the map's units one of the ring's is: the ring is about as large as the map */
internal f64 ring_unit(View *v) {
    Box64 b = v->box[v->ix->root];
    return Max(1.0, Max(b.w, b.h)) / (2 * RING_EDGE);
}

/* is all of the ring in a window of that size? */
internal b32 ring_all_seen(View *v, f64 w, f64 h) {
    Box64 b = v->box[v->ix->root];
    f64 x = (b.x + b.w / 2) * v->s + v->ox, y = (b.y + b.h / 2) * v->s + v->oy;
    f64 r = ring_unit(v) * RING_TIPS * v->s - 1; /* (a pixel over the edge is still all of it) */
    return v->ring.on && x >= r && y >= r && x + r <= w && y + r <= h;
}

/* the box the camera is fitted to: the ring's is a little smaller than the ring, as that needs less air around it */
internal Box64 whole_box(View *v) {
    Box64 b = v->box[v->ix->root];
    if (!v->ring.on)
        return b;
    f64 r = ring_unit(v) * RING_EDGE * 0.9;
    return (Box64){ b.x + b.w / 2 - r, b.y + b.h / 2 - r, r * 2, r * 2 };
}

internal RingPiece *ring_piece(View *v, u32 i) {
    if (!v->ring.laid.pieces || v->ring.laid.count != v->ix->node_count) {
        v->ring.laid = Ring_Lay(v->ix_arena, v->ix);
        v->ring.laid_no++;
    }
    return &v->ring.laid.pieces[i];
}

/* how the ring, and the map it comes from, lie on the screen in this frame */
typedef struct {
    f32 shape;
    f64 cx, cy, k;    /* the ring's middle, and pixels for one of its units */
    f64 ms, mox, moy; /* the map's camera */
    /* the part of it in the window, once it is a ring: so far around `middle`, from `near` to `far` */
    Angle middle, around;
    f64 near, far;
} RingSight;

internal Angle angle_at(f64 dx, f64 dy) {
    return atan2(dx, -dy);
}

/* an angle as the nearest one to `about` that points the same way */
internal Angle angle_near(Angle a, Angle about) {
    return a - RING_TURN * floor((a - about) / RING_TURN + 0.5);
}

/* what of the ring is in a window of that size */
internal void ring_look_through(RingSight *r, f64 w, f64 h) {
    f64 xs[2] = { -r->cx, w - r->cx }, ys[2] = { -r->cy, h - r->cy };
    f64 dx = xs[0] > 0 ? xs[0] : xs[1] < 0 ? xs[1] : 0, dy = ys[0] > 0 ? ys[0] : ys[1] < 0 ? ys[1] : 0;
    r->near = sqrt(dx * dx + dy * dy) / r->k;
    r->middle = angle_at(xs[0] + xs[1], ys[0] + ys[1]);
    r->far = 0;
    f64 widest = 0;
    for (u32 c = 0; c < 4; c++) {
        f64 x = xs[c & 1], y = ys[c >> 1];
        r->far = Max(r->far, sqrt(x * x + y * y) / r->k);
        widest = Max(widest, fabs(angle_near(angle_at(x, y), r->middle) - r->middle));
    }
    r->around = r->near > 0 ? widest : RING_TURN / 2;
}

internal RingSight ring_sight(View *v) {
    Box64 b = v->box[v->ix->root];
    Camera o = v->ring.other;
    f64 other_ox = v->W / 2 - o.cx * o.s, other_oy = v->H / 2 - o.cy * o.s;
    b32 on = v->ring.on;
    f64 s = on ? v->s : o.s, ox = on ? v->ox : other_ox, oy = on ? v->oy : other_oy;
    RingSight r = { .shape = v->ring.shape,
                    .cx = (b.x + b.w / 2) * s + ox,
                    .cy = (b.y + b.h / 2) * s + oy,
                    .k = s * ring_unit(v),
                    .ms = on ? o.s : v->s,
                    .mox = on ? other_ox : v->ox,
                    .moy = on ? other_oy : v->oy };
    ring_look_through(&r, v->W, v->H);
    return r;
}

/* the part of a piece's turn that is in the window; false if none of it is */
internal b32 ring_part(RingSight const *r, Angle a0, Angle a1, Angle *from, Angle *to) {
    *from = a0;
    *to = a1;
    if (r->shape < 1 || r->around >= RING_TURN / 2)
        return b_true;
    Angle lo = 0, hi = 0;
    b32 any = b_false;
    for (int turn = -1; turn <= 1; turn++) {
        Angle s0 = r->middle - r->around + turn * RING_TURN, s1 = r->middle + r->around + turn * RING_TURN;
        Angle x = Max(a0, s0), y = Min(a1, s1);
        if (x >= y)
            continue;
        lo = any ? Min(lo, x) : x;
        hi = any ? Max(hi, y) : y;
        any = b_true;
    }
    *from = lo;
    *to = hi;
    return any;
}

internal b32 ring_in_sight(RingSight const *r, RingPiece const *p) {
    Angle from, to;
    if (r->shape < 1)
        return b_true;
    f32 out = p->part == Ring_Band ? RING_TIPS : p->tall; /* (what is in a band goes with it) */
    return p->r0 <= r->far && out >= r->near && ring_part(r, p->a0, p->a1, &from, &to);
}

/* pixels of the turn it takes, where the files are */
internal f64 ring_width(RingSight const *r, RingPiece const *p) {
    return (p->a1 - p->a0) * RING_FILES * r->k;
}

/* does the ring show what is in it? */
internal b32 ring_opens(View *v, RingSight const *r, u32 i) {
    Node *n = N(v, i);
    if (n->first_child == NONE)
        return b_false;
    RingPiece *p = ring_piece(v, i);
    if (p->part == Ring_Whole)
        return b_true;
    return ring_width(r, p) >= (p->part == Ring_Band ? RING_OPENS : RING_THIN * 2);
}

/* the same, as the map asks it (is_open) */
internal b32 ring_shows_inside(View *v, u32 i) {
    RingSight r = ring_sight(v);
    return ring_opens(v, &r, i);
}

/* a point of a box on its way: `u` along its upper edge or, at the foot, its lower one; at `dist` from the middle as a ring */
internal void ring_point(RingSight const *r, Box64 const *b, Angle a, f64 u, RingDist dist, b32 foot, f32 *x, f32 *y) {
    f64 rx = r->cx + sin(a) * dist * r->k, ry = r->cy - cos(a) * dist * r->k;
    if (r->shape < 1) {
        f64 mx = (b->x + b->w * u) * r->ms + r->mox, my = (b->y + (foot ? b->h : 0)) * r->ms + r->moy;
        rx = mx + (rx - mx) * r->shape;
        ry = my + (ry - my) * r->shape;
    }
    *x = (f32)rx;
    *y = (f32)ry;
}

/* ---- what is drawn ---- */

/* a piece in this frame; or several, each too thin to be seen, as one */
typedef struct {
    u32 node; /* NONE: several */
    u32 box;  /* the node whose box it is on the map: its own; of several, the first */
    RingPiece p;
    b32 on_map; /* the map shows it, too: it is there all the way; the others come and go with the ring */
    b32 open;
} RingSeen;

Slice(RingRels, u8);
typedef struct {
    RingSight at;
    u32 count;
    RingSeen *all COUNTED(count); /* there is room for RING_SEEN */
    RingRels rel; /* per node: the selection depends on it, it uses the selection, it is in the selection */
} RingFrame;

enum {
    Rel_Out = 1,
    Rel_In = 2,
    Rel_Own = 4,  /* the selection, or in it */
    Rel_Holds = 8 /* the selection is in it */
};

internal void ring_add(RingFrame *f, RingSeen seen) {
    if (f->count >= RING_SEEN)
        return;
    f->count++; /* first: the count says how far one may write */
    f->all[f->count - 1] = seen;
}

/* the pieces of what is in `i` that are in sight, what holds others first */
internal void ring_collect(View *v, RingFrame *f, u32 i, b32 on_map) {
    RingSeen run = { .node = NONE };
    b32 running = b_false;
    for (u32 c = N(v, i)->first_child; c != NONE; c = N(v, c)->next_sibling) {
        RingPiece *p = ring_piece(v, c);
        if (p->blank || !ring_in_sight(&f->at, p))
            continue;
        b32 mapped = on_map;
        if (mapped) {
            Box64 b = cur_box(v, c);
            mapped = f->at.shape < 1 && b.x * f->at.ms + f->at.mox < v->W && b.y * f->at.ms + f->at.moy < v->H &&
                     (b.x + b.w) * f->at.ms + f->at.mox > 0 && (b.y + b.h) * f->at.ms + f->at.moy > 0;
        }
        if (!mapped && ring_width(&f->at, p) < RING_THIN) {
            if (running && (run.p.part != p->part || (p->a0 - run.p.a0) * RING_FILES * f->at.k > RING_THIN * 1.5f)) {
                ring_add(f, run);
                running = b_false;
            }
            if (!running) {
                run.p = *p;
                run.box = c;
            }
            running = b_true;
            run.p.a1 = p->a1;
            run.p.r1 = Max(run.p.r1, p->r1);
            run.p.tall = Max(run.p.tall, p->tall);
            continue;
        }
        if (running)
            ring_add(f, run);
        running = b_false;
        Box64 b = cur_box(v, c);
        b32 opens_ring = ring_opens(v, &f->at, c);
        b32 opens_map = mapped && N(v, c)->first_child != NONE && sqrt(b.w * b.h) * f->at.ms >= OPEN_PX * v->window.ui;
        ring_add(f, (RingSeen){ c, c, *p, mapped, opens_ring || opens_map });
        if (opens_ring || opens_map)
            ring_collect(v, f, c, opens_map);
    }
    if (running)
        ring_add(f, run);
}

internal Color mix(Color a, Color b, f32 t) {
    return (Color){ (u8)(a.r + (b.r - a.r) * t), (u8)(a.g + (b.g - a.g) * t), (u8)(a.b + (b.b - a.b) * t),
                    (u8)(a.a + (b.a - a.a) * t) };
}

enum {
    RING_POINTS = 257
};

/* the points along one side of a piece; how many */
internal u32 ring_side(RingFrame *f, RingSeen const *seen, Box64 const *b, Angle from, Angle to, RingDist dist,
                       b32 foot, u32 count, f32 *xy) {
    f64 span = seen->p.a1 - seen->p.a0;
    for (u32 k = 0; k < count; k++) {
        Angle a = from + (to - from) * k / (count - 1);
        ring_point(&f->at, b, a, span > 0 ? (a - seen->p.a0) / span : 0, dist, foot, &xy[k * 2], &xy[k * 2 + 1]);
    }
    return count;
}

/* in how many steps a part of the turn looks round: a third of a pixel off at the most */
internal u32 ring_steps(RingSight const *r, Angle span, RingDist dist) {
    f64 px = Max(1.0, dist * r->k), step = 2 * acos(1 - Min(1.0, 0.3 / px));
    u32 most = r->shape < 1 ? 48 : RING_POINTS;
    return Clamp(2u, (u32)Min(1e6, ceil(span / step) + 1), most);
}

internal Box64 ring_box_of(View *v, RingFrame *f, RingSeen const *seen) {
    if (f->at.shape >= 1)
        return (Box64){ 0 };
    return cur_box(v, seen->box);
}

internal void ring_stroke(Gfx *g, f32 const *xy, u32 points, f32 thick, Color c) {
    for (u32 k = 0; k + 1 < points; k += 63) /* (as many as a polyline has) */
        Gfx_Polyline(g, &xy[k * 2], (int)Min(63u, points - 1 - k), thick, 0, c);
}

internal void ring_fill(View *v, RingFrame *f, RingSeen const *seen, RingDist r0, RingDist r1, Color c) {
    Angle from, to;
    if (!c.a || !ring_part(&f->at, seen->p.a0, seen->p.a1, &from, &to))
        return;
    f32 out[RING_POINTS * 2], in[RING_POINTS * 2];
    Box64 b = ring_box_of(v, f, seen);
    f64 wide = (seen->p.a1 - seen->p.a0) * (r0 + r1) / 2 * f->at.k;
    if (f->at.shape >= 1 && wide < RING_SLIM) { /* a stroke, with its soft edges: as a shape it would be a stair */
        Angle a = (seen->p.a0 + seen->p.a1) / 2;
        ring_point(&f->at, &b, a, 0, r0, b_false, &in[0], &in[1]);
        ring_point(&f->at, &b, a, 0, r1, b_false, &out[0], &out[1]);
        Gfx_Line(v->g, in[0], in[1], out[0], out[1], (f32)wide, c);
        return;
    }
    u32 n = ring_steps(&f->at, to - from, r1);
    ring_side(f, seen, &b, from, to, r1, b_false, n, out);
    ring_side(f, seen, &b, from, to, r0, b_true, n, in);
    for (u32 k = 0; k + 1 < n; k++) {
        f32 *o = &out[k * 2], *i = &in[k * 2];
        f32 q[8] = { o[0], o[1], o[2], o[3], i[2], i[3], i[0], i[1] };
        v->g->quad(v->g->ctx, q, c);
    }
    if (f->at.shape < 1 || c.a < 255)
        return;
    /* the edges of a shape are stairs: a line along them, which is soft, hides that */
    ring_stroke(v->g, out, n, 1, c);
    if (r0 > 0)
        ring_stroke(v->g, in, n, 1, c);
    if (seen->p.a1 - seen->p.a0 < RING_TURN) {
        Gfx_Line(v->g, out[0], out[1], in[0], in[1], 1, c);
        Gfx_Line(v->g, out[n * 2 - 2], out[n * 2 - 1], in[n * 2 - 2], in[n * 2 - 1], 1, c);
    }
}

internal void ring_outline(View *v, RingFrame *f, RingSeen const *seen, RingDist r0, RingDist r1, f32 thick, Color c) {
    Angle from, to;
    if (!c.a || !ring_part(&f->at, seen->p.a0, seen->p.a1, &from, &to))
        return;
    f32 out[RING_POINTS * 2], in[RING_POINTS * 2];
    Box64 b = ring_box_of(v, f, seen);
    u32 n = ring_steps(&f->at, to - from, r1);
    ring_side(f, seen, &b, from, to, r1, b_false, n, out);
    ring_side(f, seen, &b, from, to, r0, b_true, n, in);
    ring_stroke(v->g, out, n, thick, c);
    ring_stroke(v->g, in, n, thick, c);
    f32 *a = &out[(n - 1) * 2], *z = &in[(n - 1) * 2];
    if (from <= seen->p.a0)
        Gfx_Line(v->g, out[0], out[1], in[0], in[1], thick, c);
    if (to >= seen->p.a1)
        Gfx_Line(v->g, a[0], a[1], z[0], z[1], thick, c);
}

/* what the layers that are on, a change and the uncommitted say of a piece, over its colour (as draw_node does on the map) */
internal void ring_layers(View *v, RingFrame *f, RingSeen const *seen, RingDist r0, RingDist r1) {
    u32 i = seen->node;
    if (i == NONE)
        return;
    b32 inside_shown = seen->open;
    if (v->heat && v->heat[i] >= 0 && (v->heat_own[i] || !inside_shown)) {
        f32 t = v->heat[i];
        Color c = v->heat_style != 2 ? v->pal.heat : t < 0.5f ? v->pal.kinds[0] : v->pal.kinds[5];
        ring_fill(v, f, seen, r0, r1,
                  Fade(c, v->heat_style == 2 ? 0.08f + 1.10f * fabsf(t - 0.5f) : 0.05f + 0.62f * t * t));
    }
    if (v->kind_of && v->kind_of[i] && (v->kind_own[i] || !inside_shown)) {
        if (!v->kind_own[i] && kind_words_in(v, i) > 1) {
            /* a stripe for each word in it, by its share */
            u8 *share = &v->kind_share[(usize)i * KIND_WORDS];
            u32 all = 0;
            for (u32 q = 0; q < KIND_WORDS; q++)
                all += share[q];
            RingSeen stripe = *seen;
            stripe.node = NONE;
            Angle span = seen->p.a1 - seen->p.a0, at = seen->p.a0;
            for (u32 q = 0; q < KIND_WORDS && f->at.shape >= 1; q++) {
                stripe.p.a0 = at;
                stripe.p.a1 = at = at + span * share[q] / all;
                if (share[q])
                    ring_fill(v, f, &stripe, r0, r1, Fade(kind_color(v, q), 0.30f));
            }
        } else {
            ring_fill(v, f, seen, r0, r1, Fade(kind_color(v, v->kind_of[i] - 1u), 0.30f));
        }
    }
    if (v->marked && v->marked[i] && !(v->marked[i] == 2 && inside_shown))
        ring_outline(v, f, seen, r0, r1, U(v, 2), v->pal.mark);
    if (!inside_shown && v->mod[i])
        ring_fill(v, f, seen, r0, r0 + (r1 - r0) * 0.06f, v->pal.glow);
    f32 a;
    Color lit;
    if (!inside_shown && change_lit(v, i, &a, &lit))
        ring_fill(v, f, seen, r0, r1, Fade(lit, a * 0.8f));
}

/* ---- lines ---- */

/* where the lines of a node end */
internal void ring_anchor(View *v, RingFrame *f, u32 i, f32 *x, f32 *y) {
    RingPiece *p = ring_piece(v, i);
    Box64 b = cur_box(v, i);
    b.y += b.h / 2; /* from its middle, on the map */
    ring_point(&f->at, &b, (p->a0 + p->a1) / 2, 0.5, RING_LINES, b_false, x, y);
}

/* the way of a line, a curve that bends to the middle, more so the more it is a ring */
internal Link ring_way(View *v, RingFrame *f, u32 from, u32 to) {
    Link l = { .node = to };
    ring_anchor(v, f, from, &l.ax, &l.ay);
    ring_anchor(v, f, to, &l.bx, &l.by);
    f32 t = f->at.shape, c = RING_BEND * t, flat = 0.12f * (1 - t);
    f32 mx = (l.ax + l.bx) / 2 + (l.by - l.ay) * flat, my = (l.ay + l.by) / 2 - (l.bx - l.ax) * flat;
    l.cx = mx + ((f32)f->at.cx - mx) * c;
    l.cy = my + ((f32)f->at.cy - my) * c;
    return l;
}

/* two numbers as one, another for any other two */
internal u64 ring_mix(u64 a, u64 b) {
    u64 h = (a ^ (b + 0x9e3779b97f4a7c15ull)) * 0xff51afd7ed558ccdull;
    return h ^ h >> 32;
}

/* the types of line that are switched on, as a number */
internal u64 ring_types(View *v) {
    u64 h = v->show_hubs ? 2 : 1;
    for (u32 t = 0; t < v->type_count; t++)
        h = h * 31 + (v->type_on[t] ? 7 : 3) + t;
    return h;
}

/* All the links of the map, each pair of files once: gathered when a type of line is switched or the map is another, not
 * for a zoom (a band too small to be open is a few pixels wide: a line to its middle would end at the same place). There
 * may be millions, so each frame does a part of them, and until all are there the lines from before stand */
enum {
    Gather_No,
    Gather_Edges,
    Gather_Best /* the strongest are picked out */
};

/* the file, or what stands as one, that a node is in; the node itself, if it is in none */
internal u32 ring_file(View *v, u32 i) {
    for (u32 at = i; at != NONE; at = N(v, at)->parent)
        if (ring_piece(v, at)->part == Ring_File)
            return at;
    return i;
}

internal void ring_gather_edge(View *v, RingGather *w, Edge const *edge) {
    if (edge->src == NODE_NONE || edge->dst == NODE_NONE || (v->hub[edge->dst] && !v->show_hubs))
        return;
    u32 type = 0;
    while (type < v->type_count && !Str8Match(v->types[type], edge->type))
        type++;
    if (type == v->type_count || !v->type_on[type])
        return;
    u32 from = ring_file(v, edge->src), to = ring_file(v, edge->dst);
    if (from == to || inside(v, from, to) || inside(v, to, from))
        return;
    u32 at = (from * 2654435761u ^ to * 40503u) & (u32)(w->table.count - 1);
    while (w->table.v[at].count && (w->table.v[at].from != from || w->table.v[at].to != to))
        at = (at + 1) & (u32)(w->table.count - 1);
    if (!w->table.v[at].count) {
        if (w->used * 2 >= w->table.count)
            return; /* (more pairs than can be shown by far: the strong ones are in it by now) */
        w->used++;
    }
    w->table.v[at].from = from;
    w->table.v[at].to = to;
    w->table.v[at].count += Max(1u, edge->count);
}

internal u32 ring_strength(RingTie const *t) {
    return Min(t->count, (u32)RING_STRENGTHS - 1);
}

/* the strongest of what was gathered, as many as are shown */
internal void ring_gather_best(View *v, RingGather *w) {
    u32 many[RING_STRENGTHS] = { 0 }, least = RING_STRENGTHS - 1, over = 0;
    for (u32 k = 0; k < w->table.count; k++)
        many[ring_strength(&w->table.v[k])]++;
    while (least > 1 && over + many[least] <= RING_HAZE)
        over += many[least--];
    u32 room = RING_HAZE - over; /* for those of the least strength: any of them */
    RingTieSlice best = v->ring.haze_buf[v->ring.haze_no & 1];
    u32 n = 0;
    for (u32 k = 0; k < w->table.count && n < best.count; k++) {
        u32 strength = w->table.v[k].count ? ring_strength(&w->table.v[k]) : 0;
        if (strength > least || (strength == least && room && room--))
            best.v[n++] = w->table.v[k];
    }
    v->ring.haze = RingTieSliceSub(best, 0, n);
    v->ring.haze_all = w->used;
    v->ring.haze_no++;
    v->ring.haze_of = w->of;
    v->ring.haze_types = w->types;
}

/* a frame's part of it */
internal void ring_gather(View *v) {
    Index *ix = v->ix;
    RingGather *w = &v->ring.gather;
    u64 types = ring_types(v);
    if (v->ring.haze_of != v->ring.laid_no)
        v->ring.haze.count = v->ring.haze_all = 0; /* they were another map's */
    if (v->ring.haze_of == v->ring.laid_no && v->ring.haze_types == types) {
        w->doing = Gather_No;
        return;
    }
    if (!w->doing || w->of != v->ring.laid_no || w->types != types) {
        if (!v->ring.arena) {
            v->ring.arena = ArenaAlloc(MB(256));
            for (u32 b = 0; b < 2; b++)
                v->ring.haze_buf[b] = RingTieSliceMakeNoZero(v->ring.arena, RING_HAZE);
            v->ring.haze_end = ArenaPos(v->ring.arena);
        }
        ArenaPopTo(v->ring.arena, v->ring.haze_end);
        u32 cap = 1024;
        while (cap < ix->edge_count * 2 && cap < RING_PAIRS)
            cap *= 2;
        *w = (RingGather){ .doing = Gather_Edges, .of = v->ring.laid_no, .types = types };
        w->table = RingTieSliceMake(v->ring.arena, cap);
    }
    if (w->doing == Gather_Edges) {
        b32 small = ix->edge_count <= RING_EDGES_AT_ONCE;
        for (u32 n = 0; (small || n < RING_EDGES_A_FRAME) && w->next < ix->edge_count; n++)
            ring_gather_edge(v, w, &ix->edges[w->next++]);
        if (w->next < ix->edge_count)
            return;
        w->doing = Gather_Best;
        if (!small)
            return;
    }
    ring_gather_best(v, w);
    w->doing = Gather_No;
    ArenaPopTo(v->ring.arena, v->ring.haze_end);
}

/* the faint lines, drawn where `f` has the ring */
internal void ring_haze_draw(View *v, RingFrame *f, Color c) {
    Gfx *g = v->g;
    for (u32 k = 0; k < v->ring.haze.count; k++) {
        Link l = ring_way(v, f, v->ring.haze.v[k].from, v->ring.haze.v[k].to);
        if (Max(Max(l.ax, l.bx), l.cx) < 0 || Max(Max(l.ay, l.by), l.cy) < 0 || Min(Min(l.ax, l.bx), l.cx) > g->w ||
            Min(Min(l.ay, l.by), l.cy) > g->h)
            continue;
        enum {
            HAZE_STEPS = 14
        };
        f32 p[(HAZE_STEPS + 1) * 2];
        for (u32 q = 0; q <= HAZE_STEPS; q++) {
            f32 u = (f32)q / HAZE_STEPS, w = 1 - u;
            p[q * 2] = w * w * l.ax + 2 * w * u * l.cx + u * u * l.bx;
            p[q * 2 + 1] = w * w * l.ay + 2 * w * u * l.cy + u * u * l.by;
        }
        Gfx_Polyline(g, p, HAZE_STEPS, U(v, 0.9f), 0, c);
    }
}

/* all links, behind the selection's; the more there are, the fainter each */
internal void ring_haze(View *v, RingFrame *f) {
    if (f->at.near > RING_LINES)
        return;
    f32 each = v->sel.at != NONE ? 0.09f : 0.16f;
    if (v->ring.haze.count > 2000)
        each = Max(0.035f, each * sqrtf(2000.0f / (f32)v->ring.haze.count));
    ring_haze_draw(v, f, Fade(v->pal.ink, each));
}

/* ---- the picture that is held ---- */

typedef void RingDraw(View *v, RingFrame *f);

/* What `draw` draws of the ring, out to `edge`, from a picture held of it: that is moved with the ring, and is larger or
 * smaller with it while it is on its way there. It is drawn anew when that stops, when `of` is another, or when more of
 * the ring comes into sight than it has. Without a renderer that can hold one, it is drawn as it is */
internal void ring_show(View *v, RingFrame const *frame, RingDist edge, u64 of, RingDraw *draw, f32 alpha) {
    if (alpha <= 0 || frame->at.near > edge)
        return;
    Gfx *g = v->g;
    RingFrame f = *frame;
    f.at.shape = 1;
    /* what of it is in the window, in the ring's measure */
    f64 k = f.at.k, x0 = Max(-edge, -f.at.cx / k), x1 = Min(edge, (v->W - f.at.cx) / k);
    f64 y0 = Max(-edge, -f.at.cy / k), y1 = Min(edge, (v->H - f.at.cy) / k);
    if (x0 >= x1 || y0 >= y1)
        return;
    RingHeld *h = &v->ring.held;
    f64 hair = 0.01 / k;
    b32 same = h->k > 0 && h->of == of && h->lost == g->held_lost && g->has(g->ctx, h->no);
    b32 covers = h->x0 <= x0 + hair && h->y0 <= y0 + hair && h->x1 >= x1 - hair && h->y1 >= y1 - hair;
    b32 on_its_way = v->zoom_to > 0 || v->flying || v->ring.scaling;
    b32 good = same && covers && (h->k == k || (on_its_way && h->k < k * 2 && h->k > k / 2));
    if (!good && g->hold) {
        /* with a margin, for the next steps; no larger than a renderer's pictures can be */
        f64 more_x = Max(0.0, Min(v->W / 2, (RING_HELD_MOST - 2 - (x1 - x0) * k) / 2)) / k;
        f64 more_y = Max(0.0, Min(v->H / 2, (RING_HELD_MOST - 2 - (y1 - y0) * k) / 2)) / k;
        x0 = Max(-edge, x0 - more_x);
        y0 = Max(-edge, y0 - more_y);
        x1 = Min(edge, x1 + more_x);
        y1 = Min(edge, y1 + more_y);
        /* its pixels are the window's */
        x0 = (floor(f.at.cx + x0 * k) - f.at.cx) / k;
        y0 = (floor(f.at.cy + y0 * k) - f.at.cy) / k;
        u32 w = (u32)ceil((x1 - x0) * k), high = (u32)ceil((y1 - y0) * k);
        h->k = 0;
        if (w <= RING_HELD_MOST && high <= RING_HELD_MOST)
            h->no = g->hold(g->ctx, h->no, w, high);
        else
            h->no = 0;
        if (h->no) {
            RingFrame into = f;
            into.at.cx = -x0 * k;
            into.at.cy = -y0 * k;
            ring_look_through(&into.at, w, high);
            draw(v, &into);
            g->held(g->ctx);
            *h = (RingHeld){ k, x0, y0, x0 + w / k, y0 + high / k, of, g->held_lost, h->no };
            good = b_true;
        }
    }
    if (!good) {
        draw(v, &f);
        return;
    }
    f64 x = f.at.cx + h->x0 * k, y = f.at.cy + h->y0 * k;
    if (h->k == k) { /* (moved by parts of a pixel it would blur) */
        x = floor(x + 0.5);
        y = floor(y + 0.5);
    }
    g->show(g->ctx, h->no, (f32)x, (f32)y, (f32)((h->x1 - h->x0) * k), (f32)((h->y1 - h->y0) * k), alpha);
}

/* all that the ring at rest is drawn from, but for the pointer: another, and it is drawn anew */
internal u64 ring_drawn_from(View *v) {
    u64 h = ring_mix(ring_mix(v->ring.laid_no, v->ring.haze_no), ring_types(v));
    h = ring_mix(h, v->sel.at);
    h = ring_mix(h, (u64)v->in_count << 32 | v->out_count);
    h = ring_mix(h, (u64)(v->way_count > 1) << 2 | (u64)trail_alone(v) << 1 | (u64)v->window.dark);
    h = ring_mix(h, (u64)(v->window.ui * 1000));
    h = ring_mix(h, (usize)v->heat ^ v->heat_style);
    h = ring_mix(h, (usize)v->kind_of);
    return ring_mix(h, (usize)v->marked);
}

/* one side of the selection's links: a line to each place */
internal void ring_links(View *v, RingFrame *f, Rel const *reps, u32 count, Color color) {
    for (u32 k = 0; k < count && k < MAX_FAINT; k++) {
        Link l = ring_way(v, f, v->sel.at, reps[k].node);
        b32 strong = k < MAX_STRONG;
        Color c = Fade(color, strong ? 0.9f : 0.16f);
        f32 thick = U(v, strong ? 1.4f : 1);
        if (reps[k].far)
            Gfx_CurveDashed(v->g, l.ax, l.ay, l.cx, l.cy, l.bx, l.by, thick, U(v, 7), c);
        else
            Gfx_Curve(v->g, l.ax, l.ay, l.cx, l.cy, l.bx, l.by, thick, c);
        if (strong)
            Gfx_Disc(v->g, l.bx, l.by, U(v, 2.4f), c);
    }
}

/* ---- names ---- */

typedef struct {
    f32 x, y, c, s;
} Turned;

/* the renderer's hook: what is drawn is turned about a point */
internal void turned_hook(void *user, f32 *x, f32 *y) {
    Turned *t = user;
    f32 dx = *x - t->x, dy = *y - t->y;
    *x = t->x + dx * t->c - dy * t->s;
    *y = t->y + dx * t->s + dy * t->c;
}

/* a text at (x, y), its line's middle there, turned by `a`; from there on to the right, or, `to_left`, up to there */
internal void turned_text(View *v, FontId font, f32 fs, f32 x, f32 y, f32 a, b32 to_left, String8 s, Color c) {
    Gfx *g = v->g;
    Turned t = { x, y, cosf(a), sinf(a) };
    f32 w = to_left ? g->text_width(g->ctx, font, fs, s) : 0;
    g->project = turned_hook;
    g->project_user = &t;
    g->turned = b_true;
    g->text(g->ctx, font, fs, x - w, y + fs * 0.36f, s, c, 0);
    g->project = 0;
    g->turned = b_false;
}

/* a name along its band, letter by letter; if it fits */
internal void ring_band_name(View *v, RingFrame *f, RingSeen const *seen, f32 alpha) {
    Gfx *g = v->g;
    Angle from, to;
    if (!ring_part(&f->at, seen->p.a0, seen->p.a1, &from, &to))
        return;
    String8 name = display_name(v, seen->node);
    f64 dist = (seen->p.r0 + seen->p.r1) / 2 * f->at.k;
    f32 fs = Clamp(U(v, 9), (f32)(30 * f->at.k), U(v, 14));
    f32 w = g->text_width(g->ctx, Font_Bold, fs, name);
    if (w + U(v, 6) > (to - from) * dist || (seen->p.r1 - seen->p.r0) * f->at.k < fs)
        return;
    Angle middle = (from + to) / 2;
    b32 low = cos(middle) < 0; /* in the lower half it is read from inside, else it would stand on its head */
    f32 pen = -w / 2;
    for (usize at = 0; at < name.size;) {
        usize len;
        utf8_at(name, at, &len);
        String8 letter = Str8Substr(name, at, at + len);
        f32 lw = g->text_width(g->ctx, Font_Bold, fs, letter);
        Angle a = middle + (low ? -1 : 1) * (pen + lw / 2) / dist;
        f32 turn = (f32)(a + (low ? RING_TURN / 2 : 0));
        f32 x = (f32)(f->at.cx + sin(a) * dist), y = (f32)(f->at.cy - cos(a) * dist);
        turned_text(v, Font_Bold, fs, x - cosf(turn) * lw / 2, y - sinf(turn) * lw / 2, turn, b_false, letter,
                    Fade(v->pal.panel, alpha));
        pen += lw;
        at += len;
    }
}

/* where the next word of a name begins, after `at`: behind a _, a - or a space, or at a capital after a small letter; its
 * size if none does */
internal usize ring_word_after(String8 s, usize at) {
    for (usize k = at + 1; k < s.size; k++) {
        u8 was = s.str[k - 1], c = s.str[k];
        if (((was == '_' || was == '-' || was == ' ') && c != was) ||
            (was >= 'a' && was <= 'z' && c >= 'A' && c <= 'Z'))
            return k;
    }
    return s.size;
}

/* how much of its beginning a name has in common with one beside it */
internal usize ring_shared(String8 a, String8 b) {
    usize k = 0;
    while (k < a.size && k < b.size && a.str[k] == b.str[k])
        k++;
    return k;
}

/* A name in the room there is for it. Too long, it is cut at its end; but if one beside it begins with the same words, these
 * say nothing here, and as many of them go as have to: `...types.c` */
internal f32 ring_name_fit(View *v, FontId font, f32 fs, u32 i, f32 room, String8 *out, u8 *buf, usize buf_size) {
    Gfx *g = v->g;
    String8 name = display_name(v, i);
    f32 w = text_fit(v, font, fs, name, room, out, buf, buf_size);
    if (out->str == name.str || N(v, i)->parent == NONE || name.size + 4 > buf_size)
        return w;
    usize shared = 0;
    u32 before = NONE;
    for (u32 c = N(v, N(v, i)->parent)->first_child; c != NONE; c = N(v, c)->next_sibling) {
        if (ring_piece(v, c)->part != ring_piece(v, i)->part)
            continue;
        if (c == i && before != NONE)
            shared = ring_shared(name, display_name(v, before));
        if (before == i) {
            shared = Max(shared, ring_shared(name, display_name(v, c)));
            break;
        }
        before = c;
    }
    String8 rest = name;
    for (usize at = ring_word_after(name, 0); at <= shared && at < name.size; at = ring_word_after(name, at)) {
        rest = Str8Substr(name, at, name.size);
        MemCopy(buf, "\xe2\x80\xa6", 3);
        MemCopy(buf + 3, rest.str, rest.size);
        *out = Str8(buf, rest.size + 3);
        w = g->text_width(g->ctx, font, fs, *out);
        if (w <= room)
            return w;
    }
    if (rest.str == name.str)
        return w;
    /* longer than its room without them, too: cut at both ends */
    u8 whole[200];
    String8 both = Str8(whole, Min(out->size, sizeof(whole)));
    MemCopy(whole, out->str, both.size);
    return text_fit(v, font, fs, both, room, out, buf, buf_size);
}

internal b32 cut_at_end(String8 s) {
    return Str8Match(Str8Suffix(s, 3), Str8Lit("\xe2\x80\xa6"));
}

/* a name along its piece, from the inside out, or from the outside in on the left half */
internal void ring_file_name(View *v, RingFrame *f, RingSeen const *seen, Color ink) {
    f64 r0 = seen->p.r0 * f->at.k;
    f32 span = (f32)((seen->p.a1 - seen->p.a0) * r0), fs = Min(U(v, 11), span * 0.92f);
    if (fs < U(v, 7))
        return;
    Angle a = (seen->p.a0 + seen->p.a1) / 2;
    b32 left = sin(a) < 0;
    FontId font = f->rel.v[seen->node] & Rel_Own ? Font_Bold : Font_Sans;
    u8 buf[200];
    String8 shown;
    f32 room = (f32)((seen->p.r1 - seen->p.r0) * f->at.k) - U(v, 8), largest = fs;
    ring_name_fit(v, font, fs, seen->node, room, &shown, buf, sizeof(buf));
    /* rather a little smaller than without its end */
    while (cut_at_end(shown) && fs - U(v, 1) >= U(v, 8)) {
        fs -= U(v, 1);
        ring_name_fit(v, font, fs, seen->node, room, &shown, buf, sizeof(buf));
    }
    if (cut_at_end(shown)) { /* cut all the same: then as large as it can be */
        fs = largest;
        ring_name_fit(v, font, fs, seen->node, room, &shown, buf, sizeof(buf));
    }
    f32 dist = (f32)r0 + U(v, 4), x = (f32)(f->at.cx + sin(a) * dist), y = (f32)(f->at.cy - cos(a) * dist);
    turned_text(v, font, fs, x, y, (f32)(a - RING_TURN / 4 + (left ? RING_TURN / 2 : 0)), left, shown, ink);
}

/* ---- the frame ---- */

/* how a node's piece is drawn if it is in sight; else what is around it and is */
internal RingSeen ring_seen_of(View *v, u32 i) {
    u32 r = rep(v, i);
    return (RingSeen){ r, r, *ring_piece(v, r), b_true, b_false };
}

/* what another map of the window lights here (view_linked.c) */
internal void ring_frame_linked(View *v, void *frame, u32 seen, b32 paler, b32 within) {
    RingSeen at = { seen, seen, *ring_piece(v, seen), b_true, b_false };
    ring_outline(v, frame, &at, at.p.r0, at.p.r1, within ? 1 : U(v, paler ? 1.5f : 3),
                 Fade(v->pal.linked, paler ? 0.4f : 1));
}

/* is a node's piece in the window, by its middle? */
internal b32 ring_middle_seen(View *v, u32 i) {
    RingSight r = ring_sight(v);
    RingPiece *p = ring_piece(v, i);
    r.shape = 1;
    f32 x, y;
    ring_point(&r, &(Box64){ 0 }, (p->a0 + p->a1) / 2, 0.5, (p->r0 + p->r1) / 2, b_false, &x, &y);
    return x >= 0 && y >= 0 && x < v->W && y < v->H;
}

/* the outer end of a node's piece, on the screen: marks stand there */
internal void ring_tip(View *v, RingFrame *f, u32 i, f32 out, f32 *x, f32 *y) {
    RingPiece *p = ring_piece(v, i);
    Box64 b = cur_box(v, i);
    f32 r1 = p->part == Ring_Bar ? p->r1 : p->tall;
    ring_point(&f->at, &b, (p->a0 + p->a1) / 2, 0.5, r1 + (f32)(out / f->at.k), b_false, x, y);
}

internal void ring_draw_band(View *v, RingFrame *f, RingSeen const *seen) {
    f32 t = f->at.shape, there = seen->on_map ? 1 : t;
    u32 level = seen->p.r0 <= RING_BANDS ? 1 : 2;
    Color ground = seen->node == NONE ? v->pal.dir[1] : v->pal.dir[N(v, seen->node)->depth % 3];
    ground = mix(ground, v->pal.turn, t * (level == 1 ? 1.0f : 0.55f));
    ring_fill(v, f, seen, seen->p.r0, seen->p.r1, Fade(ground, there));
    if (!seen->open && t > 0) { /* what is in it, as one: too small here to be told apart */
        ring_fill(v, f, seen, RING_FILES, RING_BARS - 12, Fade(v->pal.file, there * t));
        if (seen->p.tall > RING_BARS)
            ring_fill(v, f, seen, RING_BARS, seen->p.tall, Fade(v->pal.turn, 0.35f * there * t));
        ring_layers(v, f, seen, RING_FILES, RING_BARS - 12);
    }
    if (seen->node != NONE)
        ring_outline(v, f, seen, seen->p.r0, seen->p.r1, 1, Fade(mix(v->pal.dir_line, v->pal.bg, t), there));
}

internal void ring_draw_file(View *v, RingFrame *f, RingSeen const *seen) {
    f32 t = f->at.shape, there = seen->on_map ? 1 : t;
    u32 i = seen->node;
    u8 rel = i == NONE ? 0 : f->rel.v[i];
    b32 own = (rel & (Rel_Own | Rel_Holds)) != 0;
    ring_fill(v, f, seen, seen->p.r0, seen->p.r1, Fade(own ? v->pal.turn : v->pal.file, there));
    if (!own) {
        if (rel & (Rel_Out | Rel_In))
            ring_fill(v, f, seen, seen->p.r0, seen->p.r1, Fade(rel & Rel_Out ? v->pal.out : v->pal.in, 0.2f * there));
        ring_layers(v, f, seen, seen->p.r0, seen->p.r1);
    }
    if (!seen->open && seen->p.tall > seen->p.r1)
        ring_fill(v, f, seen, RING_BARS, seen->p.tall, Fade(v->pal.turn, 0.62f * there * t));
    if (i != NONE && ring_width(&f->at, &seen->p) > 3)
        ring_outline(v, f, seen, seen->p.r0, seen->p.r1, 1 - 0.4f * t, Fade(v->pal.file_line, there));
}

internal void ring_draw_bar(View *v, RingFrame *f, RingSeen const *seen) {
    f32 t = f->at.shape, there = seen->on_map ? 1 : t;
    u32 i = seen->node;
    u8 rel = i == NONE ? 0 : f->rel.v[i];
    Color c = rel & Rel_Own || rel & Rel_Out ? v->pal.out : rel & Rel_In ? v->pal.in : v->pal.turn;
    b32 pale = i == NONE || N(v, i)->private || (seen->open && !rel);
    c = Fade(c, pale ? 0.62f : 1);
    if (t < 1)
        c = mix(i == NONE ? v->pal.dir[1] : leaf_color(v, N(v, i)->kind), c, t);
    ring_fill(v, f, seen, seen->p.r0, seen->p.r1, Fade(c, there));
    if (!rel)
        ring_layers(v, f, seen, seen->p.r0, seen->p.r1);
    if (t < 1)
        ring_outline(v, f, seen, seen->p.r0, seen->p.r1, 1, Fade(v->pal.file_line, 0.6f * there * (1 - t)));
}

/* the trail, or the way between two places: from step to step, each with its number */
typedef struct {
    u32 node;
    b32 against, faint, plain;
    char word[60];
} RingStep;

internal void ring_steps_draw(View *v, RingFrame *f, RingStep const *steps, u32 count, Color c) {
    for (u32 k = 1; k < count; k++) {
        u32 a = steps[k - 1].node, b = steps[k].node;
        if (a == NONE || b == NONE || a == b)
            continue;
        Link l = ring_way(v, f, a, b);
        Color ink = Fade(c, steps[k].faint ? 0.3f : 0.9f);
        if (steps[k].plain)
            Gfx_Curve(v->g, l.ax, l.ay, l.cx, l.cy, l.bx, l.by, U(v, 3), ink);
        else
            Gfx_CurveDashed(v->g, l.ax, l.ay, l.cx, l.cy, l.bx, l.by, U(v, 2), U(v, 7), ink);
        if (steps[k].against)
            trail_head(v, l.ax, l.ay, l.ax - l.cx, l.ay - l.cy, ink);
        else
            trail_head(v, l.bx, l.by, l.bx - l.cx, l.by - l.cy, ink);
    }
    for (u32 k = 0; k < count; k++) {
        if (steps[k].node == NONE)
            continue;
        f32 x, y;
        RingSeen seen = ring_seen_of(v, steps[k].node);
        f32 r1 = seen.p.part == Ring_Bar ? seen.p.r1 : Max(seen.p.r1, seen.p.r0);
        ring_outline(v, f, &seen, seen.p.r0, r1, U(v, 2), Fade(c, steps[k].faint ? 0.35f : 1));
        ring_tip(v, f, seen.node, U(v, 14), &x, &y);
        pill(v, Font_Bold, U(v, 12), x, y, Str8C(steps[k].word), Fade(c, steps[k].faint ? 0.35f : 1));
    }
}

internal RingStep ring_step_of(View *v, u32 k, u32 node) {
    RingStep s = { .node = node == NONE ? NONE : rep(v, node), .plain = b_true };
    String8 name = node == NONE ? Str8(0, 0) : display_name(v, node);
    snprintf(s.word, sizeof(s.word), "%u  %.*s", k + 1, (int)text_cut(name, 40), (char *)name.str);
    return s;
}

internal void ring_trail(View *v, RingFrame *f) {
    if (!trail_on(v)) {
        v->trail_only = b_false;
        return;
    }
    RingStep steps[TRAIL_MAX];
    for (u32 k = 0; k < v->trail.count; k++) {
        steps[k] = ring_step_of(v, k, trail_node(v, k, 0));
        steps[k].against = v->trail.steps[k].against;
        steps[k].faint = k > v->trail.at;
    }
    ring_steps_draw(v, f, steps, v->trail.count, v->pal.sel);
}

internal void ring_draw_way(View *v, RingFrame *f) {
    RingStep steps[ArrayCount(v->way)];
    for (u32 k = 0; k < v->way_count; k++) {
        steps[k] = ring_step_of(v, k, v->way[k].at);
        steps[k].plain = k == 0 || v->way_by[k] == Way_Plain;
    }
    ring_steps_draw(v, f, steps, v->way_count, v->pal.out);
}

/* what the pointer is on, in words beside it */
internal void ring_tell(View *v) {
    if (v->hover.at == NONE || v->down || v->ring.turning || mouse_covered(v))
        return;
    Gfx *g = v->g;
    u32 file = v->hover.at == NONE ? NONE : ring_file(v, v->hover.at);
    String8 name = display_name(v, v->hover.at), in = file != v->hover.at ? display_name(v, file) : Str8(0, 0);
    char meta[400], text[700];
    int n = info_meta(v, v->hover.at, meta, sizeof(meta));
    int len = snprintf(text, sizeof(text), "%.*s%s%.*s  \xc2\xb7  %.*s", (int)text_cut(name, 80), (char *)name.str,
                       in.size ? "  \xc2\xb7  " : "", (int)text_cut(in, 80), (char *)in.str, n, meta);
    f32 fs = U(v, 12.5f), pad = U(v, 8), h = U(v, 26);
    u8 buf[700];
    String8 shown;
    f32 w = text_fit(v, Font_Sans, fs, Str8(text, Min(len, (int)sizeof(text) - 1)), Min(U(v, 420), v->W * 0.8f), &shown,
                     buf, sizeof(buf)) +
            pad * 2;
    f32 x = Clamp(U(v, 4), v->mx + U(v, 14), v->W - w - U(v, 4)),
        y = Clamp(U(v, 4), v->my + U(v, 16), v->H - h - U(v, 4));
    g->rect(g->ctx, x, y, w, h, v->pal.panel);
    Gfx_Frame(g, x, y, w, h, 1, v->pal.panel_line);
    g->text(g->ctx, Font_Sans, fs, x + pad, y + h * 0.66f, shown, v->pal.ink, 0);
}

/* the map's own names, going as it becomes a ring */
internal void ring_map_names(View *v, RingFrame *f, f32 alpha) {
    for (u32 k = 0; k < f->count; k++) {
        RingSeen *seen = &f->all[k];
        if (!seen->on_map || seen->node == NONE)
            continue;
        Box64 b = cur_box(v, seen->node);
        b32 open = sqrt(b.w * b.h) * f->at.ms >= OPEN_PX * v->window.ui && N(v, seen->node)->first_child != NONE;
        f32 h = (f32)(open ? N(v, seen->node)->head * f->at.ms : b.h * f->at.ms), w = (f32)(b.w * f->at.ms);
        if (h < U(v, 7) || w < U(v, 20))
            continue;
        draw_name(v, seen->node, (f32)(b.x * f->at.ms + f->at.mox), (f32)(b.y * f->at.ms + f->at.moy), w, h, alpha,
                  !open);
    }
}

/* what the selection is tied to, each side's places, and what that makes of each piece (Rel_*) */
typedef struct {
    Rel *reps[2]; /* what uses it; what it depends on */
    u32 counts[2];
} RingTies;

internal b32 ring_linked(View *v) {
    return v->sel.at != NONE && v->way_count < 2 && !trail_alone(v);
}

internal RingTies ring_ties(View *v, Arena *arena) {
    RingTies t = { 0 };
    if (!ring_linked(v))
        return t;
    t.reps[0] = links_gather(v, arena, v->in, v->in_count, &t.counts[0]);
    t.reps[1] = links_gather(v, arena, v->out, v->out_count, &t.counts[1]);
    return t;
}

/* the links of the selection, both sides */
internal void ring_ties_draw(View *v, RingFrame *f) {
    if (!ring_linked(v))
        return;
    ArenaTemp scratch = ScratchGet(0, 0);
    b32 layered = layer_lines_type(v) != NONE; /* a layer's lines have its colour, and no direction */
    RingTies ties = ring_ties(v, scratch.arena);
    ring_links(v, f, ties.reps[0], ties.counts[0], v->pal.in);
    ring_links(v, f, ties.reps[1], ties.counts[1], layered ? v->pal.mark : v->pal.out);
    ScratchRelease(scratch);
}

/* where they are in this frame, to be clicked as on the map; the one under the pointer says so */
internal void ring_ties_point(View *v, RingFrame *f) {
    if (!ring_linked(v) || f->at.shape < 1)
        return;
    ArenaTemp scratch = ScratchGet(0, 0);
    RingTies ties = ring_ties(v, scratch.arena);
    for (u32 side = 0; side < 2; side++)
        for (u32 k = 0; k < ties.counts[side] && k < MAX_FAINT && v->link_count < MAX_LINKS; k++)
            v->links[v->link_count++] = ring_way(v, f, v->sel.at, ties.reps[side][k].node);
    Link *l = !v->down && !mouse_covered(v) ? link_at(v, v->mx, v->my) : 0;
    if (l) {
        Gfx_Curve(v->g, l->ax, l->ay, l->cx, l->cy, l->bx, l->by, U(v, 6), Fade(v->pal.sel, 0.55f));
        Gfx_Disc(v->g, l->bx, l->by, U(v, 6), v->pal.sel);
    }
    ScratchRelease(scratch);
}

/* the pieces in sight, and their names */
internal void ring_pieces(View *v, RingFrame *f) {
    ArenaTemp scratch = ScratchGet(0, 0);
    f32 t = f->at.shape, map_a = Max(0, 1 - t * 2.2f), ring_a = (f32)clamp01(t * 2.2 - 1.2);
    Box64 whole = v->box[v->ix->root];
    f->count = 0;
    f->all = PushArrayNoZero(scratch.arena, RingSeen, RING_SEEN);
    f->rel = RingRelsMake(scratch.arena, v->ix->node_count);
    RingTies ties = ring_ties(v, scratch.arena);
    for (u32 side = 0; side < 2; side++)
        for (u32 k = 0; k < ties.counts[side]; k++) {
            u8 what = side ? Rel_Out : Rel_In;
            f->rel.v[ties.reps[side][k].node] |= what;
            f->rel.v[ring_file(v, ties.reps[side][k].node)] |= what;
        }
    ring_collect(v, f, v->ix->root, t < 1 && sqrt(whole.w * whole.h) * f->at.ms >= OPEN_PX * v->window.ui);
    if (v->sel.at != NONE) {
        for (u32 k = 0; k < f->count; k++)
            if (f->all[k].node != NONE && inside(v, f->all[k].node, v->sel.at))
                f->rel.v[f->all[k].node] |= Rel_Own;
        if (ring_piece(v, v->sel.at)->part >= Ring_File)
            f->rel.v[ring_file(v, v->sel.at)] |= Rel_Holds;
    }

    /* what holds others under what is in it */
    for (u32 part = Ring_Band; part <= Ring_Bar; part++)
        for (u32 k = 0; k < f->count; k++) {
            RingSeen *seen = &f->all[k];
            if (seen->p.part != part)
                continue;
            if (part == Ring_Band)
                ring_draw_band(v, f, seen);
            else if (part == Ring_File)
                ring_draw_file(v, f, seen);
            else
                ring_draw_bar(v, f, seen);
        }
    if (map_a > 0)
        ring_map_names(v, f, map_a);
    for (u32 k = 0; k < f->count && ring_a > 0; k++) {
        RingSeen *seen = &f->all[k];
        if (seen->node == NONE)
            continue;
        if (seen->p.part == Ring_Band)
            ring_band_name(v, f, seen, ring_a);
        else if (seen->p.part == Ring_File)
            ring_file_name(v, f, seen,
                           Fade(f->rel.v[seen->node] & (Rel_Own | Rel_Holds) ? v->pal.panel : v->pal.ink, ring_a));
    }
    v->ring.seen = f->count;
    ScratchRelease(scratch);
}

/* the ground the lines cross */
internal void ring_disc(View *v, RingFrame *f, f32 alpha) {
    RingFrame still = *f;
    still.at.shape = 1; /* (it was no box: it comes where it is) */
    RingSeen disc = { .node = NONE, .box = v->ix->root, .p = { .a1 = RING_TURN } };
    ring_fill(v, &still, &disc, 0, RING_BANDS, Fade(v->pal.file, alpha));
}

/* the ring at rest, without what the pointer and the selection put over it */
internal void ring_body(View *v, RingFrame *f) {
    ring_disc(v, f, 1);
    ring_pieces(v, f);
    ring_haze(v, f);
    ring_ties_draw(v, f);
}

internal void draw_ring(View *v) {
    Gfx *g = v->g;
    ring_piece(v, v->ix->root); /* laid, if it isn't */
    RingFrame f = { .at = ring_sight(v) };
    f32 t = f.at.shape, map_a = Max(0, 1 - t * 2.2f), ring_a = (f32)clamp01(t * 2.2 - 1.2);
    v->link_count = v->arrow_count = 0;
    v->ring.scaling = t >= 1 && v->ring.last_k > 0 && v->ring.last_k != f.at.k;
    v->ring.last_k = f.at.k;
    ring_gather(v);

    if (t < 1) { /* on its way */
        Box64 b = v->box[v->ix->root];
        f32 x = (f32)(b.x * f.at.ms + f.at.mox), y = (f32)(b.y * f.at.ms + f.at.moy);
        g->rect(g->ctx, x, y, (f32)(b.w * f.at.ms), (f32)(b.h * f.at.ms), Fade(v->pal.dir[0], map_a));
        Gfx_Frame(g, x, y, (f32)(b.w * f.at.ms), (f32)(b.h * f.at.ms), 1, Fade(v->pal.dir_line, map_a));
        ring_disc(v, &f, ring_a);
        ring_pieces(v, &f);
        ring_show(v, &f, RING_LINES, ring_mix(ring_drawn_from(v), 1), ring_haze, ring_a);
        ring_ties_draw(v, &f);
    } else if (v->now < v->glow_until) { /* a change fades on it */
        ring_disc(v, &f, 1);
        ring_pieces(v, &f);
        ring_show(v, &f, RING_LINES, ring_mix(ring_drawn_from(v), 1), ring_haze, 1);
        ring_ties_draw(v, &f);
    } else {
        ring_show(v, &f, RING_EDGE, ring_drawn_from(v), ring_body, 1);
    }

    /* what the pointer is on */
    if (v->hover.at != NONE && t >= 1) {
        RingPiece *p = ring_piece(v, v->hover.at);
        RingSeen seen = { v->hover.at, v->hover.at, *p, b_false, b_false };
        ring_fill(v, &f, &seen, p->r0, p->r1, Fade(v->pal.ink, 0.12f));
    }

    ring_ties_point(v, &f);

    /* what is picked, lit or pinned, as on the map */
    if (v->sel.at != NONE) {
        RingSeen seen = ring_seen_of(v, v->sel.at);
        if (seen.p.part == Ring_Band || seen.p.part == Ring_Bar)
            ring_outline(v, &f, &seen, seen.p.r0, seen.p.r1, U(v, 2), v->pal.sel);
        for (u32 k = 0; k < v->multi_count; k++) {
            if (v->multi[k].at == v->sel.at)
                continue;
            seen = ring_seen_of(v, v->multi[k].at);
            ring_outline(v, &f, &seen, seen.p.r0, seen.p.r1, U(v, 2), v->pal.sel);
        }
    }
    for (u32 k = 0; k < v->lit_count; k++) {
        RingSeen seen = ring_seen_of(v, v->lit[k].node);
        ring_outline(v, &f, &seen, seen.p.r0, seen.p.r1, U(v, 2), Fade(v->pal.sel, 0.35f + 0.65f * v->lit[k].share));
    }
    linked_each(v, ring_frame_linked, &f);
    if (v->way_count > 1)
        ring_draw_way(v, &f);
    ring_trail(v, &f);
    if (v->pin_count)
        draw_pins(v);
}

/* where a node's mark stands on the screen, for what is drawn with it (a pin, the way into its pages) */
internal void ring_mark_at(View *v, u32 i, f32 *x, f32 *y) {
    RingFrame f = { .at = ring_sight(v) };
    ring_tip(v, &f, i, U(v, 4), x, y);
}

/* ... and the middle of its piece, where a click picks it */
internal void ring_middle_at(View *v, u32 i, f32 *x, f32 *y) {
    RingSight r = ring_sight(v);
    RingPiece *p = ring_piece(v, i);
    Box64 b = cur_box(v, i);
    ring_point(&r, &b, (p->a0 + p->a1) / 2, 0.5, (p->r0 + p->r1) / 2, b_false, x, y);
}

/* ---- the pointer ---- */

/* what is under a point of the screen */
internal u32 ring_at(View *v, f32 px, f32 py) {
    RingSight r = ring_sight(v);
    f64 dx = px - r.cx, dy = py - r.cy, dist = sqrt(dx * dx + dy * dy) / r.k;
    Angle a = angle_at(dx, dy);
    if (a < 0)
        a += RING_TURN;
    if (dist < RING_BANDS || dist > RING_TIPS)
        return NONE;
    u32 at = v->ix->root, found = NONE;
    for (b32 deeper = b_true; deeper;) {
        deeper = b_false;
        for (u32 c = N(v, at)->first_child; c != NONE && !deeper; c = N(v, c)->next_sibling) {
            RingPiece *p = ring_piece(v, c);
            if (p->blank || a < p->a0 || a >= p->a1)
                continue;
            at = c;
            deeper = b_true;
            b32 here = p->part == Ring_Band   ? dist >= p->r0 && (dist < RING_FILES || !ring_opens(v, &r, c))
                       : p->part == Ring_File ? dist >= p->r0
                                              : dist >= p->r0 && dist <= p->r1;
            if (here)
                found = c;
        }
    }
    if (found != NONE && dist >= RING_BARS && ring_piece(v, found)->part == Ring_File &&
        dist > ring_piece(v, found)->tall)
        return NONE; /* beyond all that is in it */
    return found;
}

/* ---- going to it, and back ---- */

/* the view on a node's piece: as it is, if the piece can be seen there; else near enough to read its name */
internal void ring_look_at(View *v, u32 node, b32 animate) {
    RingPiece *p = ring_piece(v, node);
    f64 unit = ring_unit(v), s, cx, cy;
    fit_box(v, whole_box(v), 0, &s, &cx, &cy); /* all of it */
    Angle a = (p->a0 + p->a1) / 2;
    Box64 root = v->box[v->ix->root];
    f64 out =
        (p->part == Ring_Bar ? RING_BARS : 690) * unit; /* (where a bar begins: the end of its file is in sight, too) */
    f64 x = root.x + root.w / 2 + sin(a) * out, y = root.y + root.h / 2 - cos(a) * out;
    f64 px = x * v->s + v->ox, py = y * v->s + v->oy, edge = U(v, 40);
    f64 need =
        p->part == Ring_Band ? 0 : U(v, p->part == Ring_Bar ? 3 : 9) / Max(1e-12, (p->a1 - p->a0) * RING_FILES * unit);
    b32 seen = px > edge && py > edge && px < v->W - edge && py < v->H - edge;
    if (seen && v->s >= need * 0.75)
        return;
    f64 most = nearest_scale(v);
    if (need > s) {
        s = Min(need * 1.4, most);
        cx = x;
        cy = y;
    }
    v->zoom_to = 0;
    if (animate)
        fly_to(v, s, cx, cy);
    else {
        camera_set(v, s, cx, cy);
        v->flying = b_false;
    }
}

/* The other of the two takes the camera. What is seen of the change is drawn over RING_SECONDS */
internal void ring_switch(View *v) {
    Camera was = camera_goal(v);
    b32 back = v->ring.has_other && !v->ring.other_fitted;
    Camera to = v->ring.other;
    v->ring.other = (Camera){ v->s, (v->W / 2 - v->ox) / v->s, (v->H / 2 - v->oy) / v->s, v->ring.on };
    v->ring.other_fitted = camera_as_fitted(v);
    v->ring.has_other = b_true;
    v->ring.on = v->ring.asked;
    v->flying = b_false;
    v->read.on = b_false;
    v->zoom_to = v->fling_vx = v->fling_vy = 0;
    hold(v, &v->hover, NONE);
    v->hover_ref = v->hover_diff = NONE;
    v->hover_cut_line = 0;
    if (back)
        camera_set(v, to.s, to.cx, to.cy);
    else
        View_Fit(v);
    v->ring.from = v->ring.shape;
    v->ring.t0 = v->now;
    v->ring.turning = b_true;
    history_viewed(v, was);
}

/* map or ring, as asked; and, back on the map, on to the selection to read it */
internal void ring_turn(View *v, b32 ring, b32 to_selection) {
    v->ring.asked = ring;
    v->ring.go = to_selection && !ring;
    if (ring) {
        v->edit_mode = b_false; /* boxes are moved on the map */
        hold(v, &v->moving, NONE);
    }
}

/* between frames: it turns, once the map lies flat */
internal void ring_step(View *v) {
    if (v->ring.asked != v->ring.on && v->tilt <= 0)
        ring_switch(v);
    if (!v->ring.turning)
        return;
    f64 q = clamp01((v->now - v->ring.t0) / RING_SECONDS);
    f64 e = q < 0.5 ? 4 * q * q * q : 1 - pow(-2 * q + 2, 3) / 2;
    f32 to = v->ring.on ? 1 : 0;
    v->ring.shape = v->ring.from + (to - v->ring.from) * (f32)e;
    if (q < 1)
        return;
    v->ring.shape = to;
    v->ring.turning = b_false;
    if (v->ring.go && !v->ring.on && v->sel.at != NONE) {
        look_at(v, v->sel.at, 0, b_true);
    }
    v->ring.go = b_false;
}

/* another map, or its boxes laid out anew */
internal void ring_anew(View *v, b32 same_project) {
    v->ring.laid = (Ring){ 0 };
    if (!same_project)
        v->ring.has_other = b_false;
}

/* a click on the minimap while the ring is shown: the place there is selected */
internal void ring_mini_click(View *v, f32 x, f32 y) {
    MiniMap m = mini_geo(v);
    f64 mx = (x - m.x) / m.k + m.root.x, my = (y - m.y) / m.k + m.root.y;
    u32 at = v->ix->root;
    for (b32 in = b_true; in && ring_piece(v, at)->part != Ring_File;) {
        in = b_false;
        for (u32 c = N(v, at)->first_child; c != NONE && !in; c = N(v, c)->next_sibling) {
            Box64 b = v->box[c];
            in = mx >= b.x && my >= b.y && mx < b.x + b.w && my < b.y + b.h;
            if (in)
                at = c;
        }
    }
    if (ring_piece(v, at)->part == Ring_File)
        select_node(v, at);
}
