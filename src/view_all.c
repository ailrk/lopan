/*
 * Every link of the map at once: faint lines under the selection's own.
 * Part of view.c.
 *
 * Usually only the selection's links are drawn. Some maps are a shape worth
 * seeing whole (a list, a tree, a plan's dependencies), so all the links
 * can be drawn: the reader turns that on and off (a row of the lines panel,
 * or L), and whoever made the index can ask for it, with a line of the root
 * for each type of link to draw whole:
 *
 *     a  .  all-links:TYPE  1        (all-links:* for every type)
 *
 * The source's lines say how a map starts: they count when the map is
 * opened and when its grain changes. In between they are followed for as
 * long as the reader has not pressed L (a live map may cross a source's
 * limit back and forth); once pressed, the reader's choice holds until
 * the next grain or map.
 *
 * A node in a closed box is stood for by the box. Links inside one closed
 * box are not drawn, and those between the same two boxes are one line.
 * None is left out: the more there are in sight, the fainter each.
 */

/* what the root's all-links lines say, as one number: 0 with none. A change of it is the source speaking */
internal u64 all_links_wish(View *v) {
    Index *ix = v->ix;
    String8 lead = Str8Lit("all-links:");
    u64 wish = 0;

    v->all_star = b_false;
    MemZero(v->all_type, sizeof(v->all_type));

    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (a->node != ix->root || !Str8HasPrefix(a->key, lead))
            continue;
        String8 type = Str8Skip(a->key, lead.size);
        if (!type.size)
            continue;

        if (Str8Match(type, Str8Lit("*")))
            v->all_star = b_true;
        for (u32 t = 0; t < v->type_count; t++) {
            if (Str8Match(v->types[t], type))
                v->all_type[t] = b_true;
        }

        /* (the order of the lines is the index's own, so this is the same number for the same lines) */
        u64 h = 1469598103934665603ull;
        for (usize k = 0; k < type.size; k++)
            h = (h ^ type.str[k]) * 1099511628211ull;
        wish = wish * 31 + (h | 1);
    }
    return wish;
}

/* a new index: what stands for each node is found afresh; and the source may have changed its mind */
internal void all_links_index_came(View *v, b32 same_project) {
    u32 n = v->ix->node_count;
    v->rep_memo = PushArrayNoZero(v->ix_arena, u32, n + 1);
    v->rep_memo_frame = PushArray(v->ix_arena, u32, n + 1);
    v->all_frame = 0;

    u64 wish = all_links_wish(v);
    if (!same_project)
        v->all_by_reader = b_false; /* another map: it starts as its source says */
    b32 source_changed_its_mind = wish != v->all_wish;
    b32 followed = !same_project || (source_changed_its_mind && !v->all_by_reader);
    if (followed)
        v->all_links = wish != 0;
    v->all_wish = wish;
}

/* another grain of the same map: as its source says, whatever the reader had set at the one before */
internal void all_links_grain_came(View *v) {
    v->all_by_reader = b_false;
    v->all_links = v->all_wish != 0;
}

internal void all_links_toggle(View *v) {
    if (!v->ix || !v->ix->edge_count) {
        View_Toast(v, TR("this map has no links"), v->now);
        return;
    }
    v->all_links = !v->all_links;
    v->all_by_reader = b_true;
    View_Toast(v, v->all_links ? TR("every link of the map") : TR("only the links of the selection"), v->now);
}

/* is this type of link among those drawn whole? (the reader's own switch, with no line of the source's: all) */
internal b32 all_links_type(View *v, u32 t) {
    if (!v->type_on[t])
        return b_false; /* turned off in the panel: off here too */
    if (!v->all_wish || v->all_star)
        return b_true;
    return v->all_type[t];
}

/* what stands for a node on screen (rep), found once a frame for each node */
internal u32 rep_this_frame(View *v, u32 i) {
    if (v->rep_memo_frame[i] != v->all_frame) {
        v->rep_memo[i] = rep(v, i);
        v->rep_memo_frame[i] = v->all_frame;
    }
    return v->rep_memo[i];
}

/* the links between two boxes on screen, as one */
typedef struct {
    u32 from_plus_1; /* 0: an empty place of the table */
    u32 to;
    u32 count;
} AllPair;

/* a box on the screen, and where the straight way from its middle to a point leaves it */
typedef struct {
    f32 x, y, w, h;
} AllBox;

internal AllBox all_box(View *v, u32 node) {
    Box64 b = cur_box(v, node);
    AllBox on_screen = { (f32)(b.x * v->s + v->ox), (f32)(b.y * v->s + v->oy), (f32)(b.w * v->s), (f32)(b.h * v->s) };
    return on_screen;
}

internal void all_box_exit(AllBox *b, f32 to_x, f32 to_y, f32 *x, f32 *y) {
    f32 cx = b->x + b->w / 2, cy = b->y + b->h / 2;
    f32 dx = to_x - cx, dy = to_y - cy;
    f32 kx = (b->w / 2) / (fabsf(dx) + 1e-6f);
    f32 ky = (b->h / 2) / (fabsf(dy) + 1e-6f);
    f32 k = Min(1, Min(kx, ky));
    *x = cx + dx * k;
    *y = cy + dy * k;
}

/* could a line between these two boxes cross the window? (by the box around both their middles) */
internal b32 all_in_sight(View *v, AllBox *a, AllBox *b) {
    f32 ax = a->x + a->w / 2, ay = a->y + a->h / 2;
    f32 bx = b->x + b->w / 2, by = b->y + b->h / 2;
    f32 margin = U(v, 40); /* the curve bends a little out of that box */
    b32 left = Max(ax, bx) < v->vx0 - margin;
    b32 right = Min(ax, bx) > v->vx1 + margin;
    b32 above = Max(ay, by) < v->vy0 - margin;
    b32 below = Min(ay, by) > v->vy1 + margin;
    return !(left || right || above || below);
}

/* The part of a straight piece that is in the window (and a little around
 * it); false if none is. A link may run to a box a hundred windows away:
 * only what can be seen of it is drawn. */
internal b32 all_clip(View *v, f32 *x0, f32 *y0, f32 *x1, f32 *y1) {
    f32 margin = U(v, 8);
    f32 left = v->vx0 - margin, right = v->vx1 + margin;
    f32 top = v->vy0 - margin, bottom = v->vy1 + margin;

    /* along the piece from 0 to 1: where it enters the window, and where it leaves */
    f32 enter = 0, leave = 1;
    f32 dx = *x1 - *x0, dy = *y1 - *y0;
    f32 step[4] = { -dx, dx, -dy, dy };
    f32 room[4] = { *x0 - left, right - *x0, *y0 - top, bottom - *y0 };
    for (u32 side = 0; side < 4; side++) {
        if (step[side] == 0) {
            if (room[side] < 0)
                return b_false; /* along that side, and outside it */
            continue;
        }
        f32 at = room[side] / step[side];
        if (step[side] < 0)
            enter = Max(enter, at);
        else
            leave = Min(leave, at);
    }
    if (enter > leave)
        return b_false;

    f32 from_x = *x0, from_y = *y0;
    *x0 = from_x + dx * enter;
    *y0 = from_y + dy * enter;
    *x1 = from_x + dx * leave;
    *y1 = from_y + dy * leave;
    return b_true;
}

/* one line: from the edge of one box to the edge of the other, a small head where it points */
internal void draw_all_pair(View *v, AllPair *pair, f32 alpha, b32 heads, u32 pieces) {
    Gfx *g = v->g;
    AllBox a = all_box(v, pair->from_plus_1 - 1);
    AllBox b = all_box(v, pair->to);

    f32 ax, ay, bx, by;
    all_box_exit(&a, b.x + b.w / 2, b.y + b.h / 2, &ax, &ay);
    all_box_exit(&b, a.x + a.w / 2, a.y + a.h / 2, &bx, &by);

    /* bent to one side of its way: the link back, if there is one, bends to the other */
    f32 mx = (ax + bx) / 2 - (by - ay) * 0.08f;
    f32 my = (ay + by) / 2 + (bx - ax) * 0.08f;

    /* more links between the two: a little stronger */
    f32 weight = 0;
    for (u32 c = pair->count; c > 1 && weight < 0.2f; c /= 2)
        weight += 0.04f;
    Color ink = Fade(v->pal.ink, Min(0.6f, alpha + weight));

    /* the curve in a few straight pieces: it bends little, and there may be very many */
    enum {
        PIECES_MAX = 8
    };
    f32 way[(PIECES_MAX + 1) * 2];
    f32 across = fabsf(bx - ax) + fabsf(by - ay);
    if (across < U(v, 60))
        pieces = Min(pieces, 2u);
    pieces = Clamp(1u, pieces, (u32)PIECES_MAX);
    for (u32 k = 0; k <= pieces; k++) {
        f32 u = (f32)k / (f32)pieces;
        f32 w = 1 - u;
        way[k * 2] = w * w * ax + 2 * w * u * mx + u * u * bx;
        way[k * 2 + 1] = w * w * ay + 2 * w * u * my + u * u * by;
    }
    for (u32 k = 0; k < pieces; k++) {
        f32 x0 = way[k * 2], y0 = way[k * 2 + 1];
        f32 x1 = way[k * 2 + 2], y1 = way[k * 2 + 3];
        if (all_clip(v, &x0, &y0, &x1, &y1))
            Gfx_Line(g, x0, y0, x1, y1, U(v, 1.1f), ink);
    }

    b32 head_in_sight = bx > v->vx0 && bx < v->vx1 && by > v->vy0 && by < v->vy1;
    if (!head_in_sight)
        return;

    f32 dx = bx - mx, dy = by - my;
    f32 len = sqrtf(dx * dx + dy * dy);
    if (!heads || len < U(v, 10))
        return;
    f32 ux = dx / len, uy = dy / len;
    f32 size = U(v, 6), spread = U(v, 2.6f);
    f32 hx = bx - ux * size, hy = by - uy * size; /* the head's base, behind its point */
    Gfx_Line(g, bx, by, hx - uy * spread, hy + ux * spread, U(v, 1.1f), ink);
    Gfx_Line(g, bx, by, hx + uy * spread, hy - ux * spread, U(v, 1.1f), ink);
}

internal void draw_all_links(View *v) {
    v->all_pairs = 0;
    Index *ix = v->ix;
    if (!v->all_links || !ix->edge_count)
        return;
    v->all_frame++;

    ArenaTemp scratch = ScratchGet(0, 0);

    /* which types are drawn: by the place of a type among the index's types (asked once for each) */
    enum {
        RANKS = 256,
        Rank_Unasked = 0,
        Rank_Drawn,
        Rank_Not
    };
    u8 rank_drawn[RANKS] = { 0 };

    /* the pairs of boxes with a link between them, each once: a table by both their numbers */
    u32 cap = 64;
    while (cap < ix->edge_count * 2)
        cap *= 2;
    AllPair *table = PushArray(scratch.arena, AllPair, cap);
    u32 *filled = PushArrayNoZero(scratch.arena, u32, ix->edge_count + 1);
    u32 pairs = 0;

    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (e->src == NODE_NONE || e->dst == NODE_NONE || e->type_rank >= RANKS)
            continue;

        if (rank_drawn[e->type_rank] == Rank_Unasked) {
            rank_drawn[e->type_rank] = Rank_Not;
            for (u32 t = 0; t < v->type_count; t++) {
                if (Str8Match(v->types[t], e->type) && all_links_type(v, t))
                    rank_drawn[e->type_rank] = Rank_Drawn;
            }
        }
        if (rank_drawn[e->type_rank] != Rank_Drawn)
            continue;

        u32 from = rep_this_frame(v, e->src);
        u32 to = rep_this_frame(v, e->dst);
        b32 in_one_box = from == to || inside(v, from, to) || inside(v, to, from);
        if (in_one_box)
            continue;

        AllBox a = all_box(v, from);
        AllBox b = all_box(v, to);
        if (!all_in_sight(v, &a, &b))
            continue;

        u32 at = (from * 2654435761u ^ to * 40503u) & (cap - 1);
        while (table[at].from_plus_1 && (table[at].from_plus_1 != from + 1 || table[at].to != to))
            at = (at + 1) & (cap - 1);
        if (!table[at].from_plus_1) {
            table[at].from_plus_1 = from + 1;
            table[at].to = to;
            filled[pairs++] = at;
        }
        table[at].count += Max(1u, (u32)e->count);
    }

    /* the more in sight, the fainter each: a few are plain to see, thousands a haze that still shows the shape */
    f32 alpha = 0.38f;
    if (pairs > 60)
        alpha = Max(0.07f, 0.38f * sqrtf(60.0f / (f32)pairs));
    b32 heads = pairs <= 4000; /* past that a head is smaller than the tangle it is in */

    /* how finely each bends: fewer pieces as there are more lines, straight in a haze */
    u32 pieces = pairs <= 400 ? 8 : pairs <= 4000 ? 4 : 1;

    for (u32 k = 0; k < pairs; k++)
        draw_all_pair(v, &table[filled[k]], alpha, heads, pieces);

    v->all_pairs = pairs;
    ScratchRelease(scratch);
}
