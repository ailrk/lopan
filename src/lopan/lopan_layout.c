#include "lopan.h"

#include <math.h>
#include <stdlib.h>

/*
 * Layout: a box for every node, children inside their parent.
 *
 * Units are character cells: a character is 1 wide, a line of text 2 high.
 *
 * Bottom up. A leaf with text is as big as its text, set in as many columns
 * as make it roughly page-shaped. A container is laid out from its
 * children alone: the edges of the whole project are lifted to the level of
 * these children (an edge between two functions counts between the two
 * files, the two directories... that hold them), and the children are
 * placed one at a time:
 *
 *   - first the child the others depend on most, in the middle;
 *   - then, each time, the child most connected to what is placed, at the
 *     free spot nearest to what it is connected to (and to the middle).
 *
 * So the foundation of every region is at its centre, what uses it is
 * around it, and a change inside one container moves nothing outside it
 * except by changing that container's size.
 *
 * Given the layout before (Lay_Run's `prev`, or boxes already on the
 * nodes), places are kept: in a
 * container that was there, every child that was there starts where it
 * was. One that grew pushes what was below it down and what was right of
 * it right, by just as much. Only new children are placed afresh, in the
 * free spot nearest to what they are connected to. Nothing is ever
 * compacted, so a region can grow loose over many edits; laying out
 * without `prev` packs it again.
 *
 * A container whose children are steps (attribute flow = seq) is not
 * packed: its children are stacked top to bottom in source order.
 */

#define LAY_DENSE_MAX  300 /* children placed by edges; more are placed in rows */
#define LAY_COL_GAP    4.0 /* between columns of text */
#define LAY_TEXT_PAD_X 2.0
#define LAY_TEXT_PAD_Y 1.0
#define LAY_LINE_H     2.0
#define LAY_ASPECT     1.5 /* a region grows this much wider than tall */

typedef struct {
    u32 c, a, b;
    f64 w;
    b32 directed;
} LEdge;
typedef struct {
    f64 x, y, w, h;
} Rect;

typedef struct {
    Index *ix;
    LEdge *ledges;
    u32 ledge_count;
    u32 *first; /* per node: its first lifted edge (ledge_count if none) */
    u32 *local; /* per node: its position among its siblings */
    Rect *old;  /* per node: its box in the layout before, if old_has */
    f64 *old_head;
    u8 *old_has, *old_kids;
    Index *prev; /* the index laid out before, when there is one: to see what vanished */
} Layout;

internal int cmp_ledge(void const *x, void const *y) {
    LEdge const *a = (LEdge const *)x, *b = (LEdge const *)y;
    if (a->c != b->c)
        return (a->c > b->c) - (a->c < b->c);
    if (a->a != b->a)
        return (a->a > b->a) - (a->a < b->a);
    return (a->b > b->b) - (a->b < b->b);
}

/* A piece of code is as big as its text: as wide as its widest line (up to
 * LOPAN_WRAP, or LOPAN_FULL when lines are shown whole), as tall as its
 * lines (and the rows they wrap onto), in columns when it is long. */
internal void lay_leaf(Node *n, LongLines mode, b32 iface) {
    u32 lines = (n->line0 && n->line1 >= n->line0) ? n->line1 - n->line0 + 1 : 0;
    n->head = 0;
    if (iface) {
        /* interfaces: the code between definitions is not one; a function is its head and a line saying how much is left out */
        if (Str8Match(n->kind, Str8Lit("text")) && !n->name.size) {
            n->w = 2;
            n->h = 1;
            n->ncol = 0;
            n->colw = 0;
            return;
        }
        if (n->sig) {
            u32 colw = Clamp(20, n->cols ? n->cols : 80, mode == Lines_Full ? LOPAN_FULL : LOPAN_WRAP);
            n->ncol = 1;
            n->colw = colw;
            n->w = colw + 2 * LAY_TEXT_PAD_X;
            b32 more = n->line1 - n->line0 + 1 > n->sig; /* a line under it saying how much is left out */
            n->h = (n->sig + more) * LAY_LINE_H + 2 * LAY_TEXT_PAD_Y;
            return;
        }
    }
    if (!lines) {
        n->w = 30;
        n->h = 12;
        n->ncol = 0;
        n->colw = 0;
        return;
    }
    u32 colw = Clamp(20, n->cols ? n->cols : 80, mode == Lines_Full ? LOPAN_FULL : LOPAN_WRAP);
    if (mode == Lines_Wrap)
        lines += n->wraps;
    if (mode == Lines_Full)
        lines += n->wraps_full; /* longer than LOPAN_FULL: wrapped there */
    u32 best = 1;
    f64 best_score = 1e300;
    for (u32 k = 1; k <= 64; k++) {
        u32 rows = (lines + k - 1) / k;
        if (k > 1 && rows < 25)
            break; /* short columns read badly */
        f64 w = k * colw + (k - 1) * LAY_COL_GAP, h = rows * LAY_LINE_H;
        f64 score = fabs(log(w / (h * 1.3)));
        if (score < best_score) {
            best_score = score;
            best = k;
        }
    }
    u32 rows = (lines + best - 1) / best;
    n->ncol = best;
    n->colw = colw;
    n->w = best * colw + (best - 1) * LAY_COL_GAP + 2 * LAY_TEXT_PAD_X;
    n->h = rows * LAY_LINE_H + 2 * LAY_TEXT_PAD_Y;
}

/* children that are steps of their parent: one under the other, in source order */
internal Index *g_sort_ix;
internal int cmp_kid_line(void const *a, void const *b) {
    Node *x = &g_sort_ix->nodes[*(u32 const *)a], *y = &g_sort_ix->nodes[*(u32 const *)b];
    if (x->line0 != y->line0)
        return x->line0 < y->line0 ? -1 : 1;
    return Str8Cmp(x->id, y->id);
}

/* interfaces: what others can use first, then what is the file's own; each in source order */
internal int cmp_kid_iface(void const *a, void const *b) {
    Node *x = &g_sort_ix->nodes[*(u32 const *)a], *y = &g_sort_ix->nodes[*(u32 const *)b];
    if (x->private != y->private)
        return x->private ? 1 : -1;
    return cmp_kid_line(a, b);
}

internal b32 is_gap_text(Node *n) {
    return !n->child_count && !n->name.size && Str8Match(n->kind, Str8Lit("text"));
}

/* Parts read top to bottom, set in columns like a page. `iface`: a file's
 * interface: its public parts first, a gap, then its private ones; the
 * code between them left out; and a strip at the top for its name. */
internal void lay_stack_as(Layout *L, u32 at, b32 iface) {
    Index *ix = L->ix;
    Node *c = &ix->nodes[at];
    ArenaTemp scratch = ScratchGet(0, 0);
    u32 *kids = PushArrayNoZero(scratch.arena, u32, c->child_count);
    u32 n = 0;
    for (u32 ch = c->first_child; ch != NODE_NONE; ch = ix->nodes[ch].next_sibling) {
        if (iface && is_gap_text(&ix->nodes[ch])) {
            ix->nodes[ch].x = 0;
            ix->nodes[ch].y = 0;
            continue;
        } /* not drawn */
        kids[n++] = ch;
    }
    g_sort_ix = ix;
    if (n > 1)
        qsort(kids, n, sizeof(u32), iface ? cmp_kid_iface : cmp_kid_line);
    f64 pad = 1.0, between = iface ? 1.0 : 0.5, col_gap = 3.0, total = 0, w = 0, tallest_kid = 0;
    f64 group_gap = 3.0, head = iface ? 4.0 : 0;
    for (u32 k = 0; k < n; k++) {
        if (iface && k && ix->nodes[kids[k]].private != ix->nodes[kids[k - 1]].private)
            total += group_gap;
        Node *ch = &ix->nodes[kids[k]];
        /* a step is one column of text: it is the stack that is set in columns */
        if (!ch->child_count && ch->ncol > 1) {
            ch->ncol = 1;
            ch->w = ch->colw + 2 * LAY_TEXT_PAD_X;
            ch->h = (ch->line1 - ch->line0 + 1) * LAY_LINE_H + 2 * LAY_TEXT_PAD_Y;
        }
        total += ch->h + between;
        w = Max(w, ch->w);
        tallest_kid = Max(tallest_kid, ch->h);
    }
    /* a long one is set in columns, like a page: down the first, then the next */
    u32 cols = 1;
    f64 best = 1e300;
    for (u32 k = 1; k <= 12; k++) {
        if (k > 1 && total / k < 60)
            break;
        f64 score = fabs(log((k * w + (k - 1) * col_gap) / (total / k * 1.3)));
        if (score < best) {
            best = score;
            cols = k;
        }
    }
    /* not more columns than its biggest part allows: one part taller than
     * a column would leave the others nearly empty */
    while (cols > 1 && tallest_kid > total / cols * 1.15)
        cols--;
    f64 top = pad + head, target = total / cols, x = pad, y = top, tallest = top;
    u32 col = 0;
    for (u32 k = 0; k < n; k++) {
        Node *ch = &ix->nodes[kids[k]];
        /* where the public ones end and the private begin: a gap, so the two read apart */
        if (iface && k && ch->private != ix->nodes[kids[k - 1]].private && y > top)
            y += group_gap;
        if (y > top && y - top + ch->h / 2 > target && col < cols - 1) {
            x += w + col_gap;
            y = top;
            col++;
        }
        ch->x = x;
        ch->y = y;
        y += ch->h + between;
        tallest = Max(tallest, y - between);
        if (!ch->child_count)
            ch->w = w; /* steps are as wide as the widest: they read as one column */
    }
    c->head = head;
    c->w = x + w + pad;
    c->h = tallest + pad;
    c->ncol = c->colw = 0;
    ScratchRelease(scratch);
}

internal void lay_stack(Layout *L, u32 at) {
    lay_stack_as(L, at, b_false);
}

/* the best free spot for child i next to the `step` children in seq */
internal void lay_place(Rect *r, f64 *W, u32 n, u32 *seq, u32 step, u32 i, f64 gap, Rect const *want) {
    /* the placed ones it is tied to: usually a few of many */
    f64 sumw = 0;
    ArenaTemp scratch = ScratchGet(0, 0);
    u32 *tied = PushArrayNoZero(scratch.arena, u32, step + 1);
    u32 tied_count = 0;
    if (W)
        for (u32 s = 0; s < step; s++) {
            f64 w = W[(usize)i * n + seq[s]];
            if (w == 0)
                continue;
            sumw += w;
            tied[tied_count++] = seq[s];
        }
    f64 best = 1e300, bx = 0, by = 0;
    /* the box around what is placed: growing it costs */
    f64 ox0 = 1e300, oy0 = 1e300, ox1 = -1e300, oy1 = -1e300;
    for (u32 z = 0; z < step; z++) {
        Rect *o = &r[seq[z]];
        ox0 = Min(ox0, o->x);
        oy0 = Min(oy0, o->y);
        ox1 = Max(ox1, o->x + o->w);
        oy1 = Max(oy1, o->y + o->h);
    }
    f64 mx = (ox0 + ox1) / 2, my = (oy0 + oy1) / 2;
    f64 extent = Max(ox1 - ox0, LAY_ASPECT * (oy1 - oy0));
    /* A grid over what is placed, each box in every cell it reaches (with
     * the gap around it): whether a spot is free is asked thousands of
     * times, and only the boxes near the spot can say no. */
    f64 eps = gap - 1e-6;
    u32 G = 1;
    while (G * G < step && G < 64)
        G++;
    f64 gx0 = ox0 - gap, gy0 = oy0 - gap;
    f64 cw = step ? (ox1 - ox0 + 2 * gap) / G : 1, chh = step ? (oy1 - oy0 + 2 * gap) / G : 1;
    if (cw <= 0)
        cw = 1;
    if (chh <= 0)
        chh = 1;
    f64 icw = 1 / cw, ich = 1 / chh, gmax = (f64)(G - 1);
#define CELL_X(v) ((v) <= gx0 ? 0 : ((v) - gx0) * icw >= gmax ? G - 1 : (u32)(((v) - gx0) * icw))
#define CELL_Y(v) ((v) <= gy0 ? 0 : ((v) - gy0) * ich >= gmax ? G - 1 : (u32)(((v) - gy0) * ich))
    u32 *cell_first = PushArray(scratch.arena, u32, G * G + 2);
    for (u32 z = 0; z < step; z++) {
        Rect *o = &r[seq[z]];
        u32 a0 = CELL_X(o->x - eps), a1 = CELL_X(o->x + o->w + eps), b0 = CELL_Y(o->y - eps),
            b1 = CELL_Y(o->y + o->h + eps);
        for (u32 b = b0; b <= b1; b++)
            for (u32 a = a0; a <= a1; a++)
                cell_first[b * G + a + 1]++;
    }
    for (u32 k = 0; k < G * G; k++)
        cell_first[k + 1] += cell_first[k];
    u32 *cell_fill = PushArrayNoZero(scratch.arena, u32, G * G + 1);
    MemCopy(cell_fill, cell_first, sizeof(u32) * G * G);
    u32 *cell_list = PushArrayNoZero(scratch.arena, u32, cell_first[G * G] + 1);
    for (u32 z = 0; z < step; z++) {
        Rect *o = &r[seq[z]];
        u32 a0 = CELL_X(o->x - eps), a1 = CELL_X(o->x + o->w + eps), b0 = CELL_Y(o->y - eps),
            b1 = CELL_Y(o->y + o->h + eps);
        for (u32 b = b0; b <= b1; b++)
            for (u32 a = a0; a <= a1; a++)
                cell_list[cell_fill[b * G + a]++] = seq[z];
    }
    for (u32 s = 0; s < step; s++) {
        Rect *p = &r[seq[s]];
        f64 xs[12], ys[12];
        f64 right = p->x + p->w + gap, left = p->x - gap - r[i].w;
        f64 below = p->y + p->h + gap, above = p->y - gap - r[i].h;
        f64 ay[3] = { p->y, p->y + p->h - r[i].h, p->y + (p->h - r[i].h) / 2 };
        f64 ax[3] = { p->x, p->x + p->w - r[i].w, p->x + (p->w - r[i].w) / 2 };
        for (u32 q = 0; q < 3; q++) {
            xs[q] = right;
            ys[q] = ay[q];
            xs[3 + q] = left;
            ys[3 + q] = ay[q];
            xs[6 + q] = ax[q];
            ys[6 + q] = below;
            xs[9 + q] = ax[q];
            ys[9 + q] = above;
        }
        for (u32 q = 0; q < 12; q++) {
            f64 x = xs[q], y = ys[q];
            f64 cx = x + r[i].w / 2, cy = y + r[i].h / 2;
            f64 nx0 = Min(ox0, x), ny0 = Min(oy0, y), nx1 = Max(ox1, x + r[i].w), ny1 = Max(oy1, y + r[i].h);
            f64 grow = Max(nx1 - nx0, LAY_ASPECT * (ny1 - ny0)) - extent;
            f64 cost = grow + 0.2 * sqrt((cx - mx) * (cx - mx) + LAY_ASPECT * LAY_ASPECT * (cy - my) * (cy - my));
            if (want) {
                /* it had a place: stay near it */
                f64 dx = x - want->x, dy = y - want->y;
                cost += 2.0 * sqrt(dx * dx + dy * dy);
            }
            if (cost >= best)
                continue;
            if (sumw > 0) {
                /* distance to what it is connected to: between the boxes' edges, and a little between centres */
                f64 att = 0;
                for (u32 z = 0; z < tied_count; z++) {
                    f64 w = W[(usize)i * n + tied[z]];
                    Rect *o = &r[tied[z]];
                    f64 gx = Max(0.0, Max(o->x - (x + r[i].w), x - (o->x + o->w)));
                    f64 gy = Max(0.0, Max(o->y - (y + r[i].h), y - (o->y + o->h)));
                    f64 dx = cx - (o->x + o->w / 2), dy = cy - (o->y + o->h / 2);
                    att += w * (sqrt(gx * gx + gy * gy) + 0.2 * sqrt(dx * dx + dy * dy));
                }
                cost += att / sumw;
                if (cost >= best)
                    continue;
            }
            b32 free_spot = b_true;
            u32 a0 = CELL_X(x), a1 = CELL_X(x + r[i].w), b0 = CELL_Y(y), b1 = CELL_Y(y + r[i].h);
            for (u32 b = b0; b <= b1 && free_spot; b++)
                for (u32 a = a0; a <= a1 && free_spot; a++) {
                    for (u32 z = cell_first[b * G + a]; z < cell_first[b * G + a + 1]; z++) {
                        Rect *o = &r[cell_list[z]];
                        if (x < o->x + o->w + eps && o->x < x + r[i].w + eps && y < o->y + o->h + eps &&
                            o->y < y + r[i].h + eps) {
                            free_spot = b_false;
                            break;
                        }
                    }
                }
            if (!free_spot)
                continue;
            best = cost;
            bx = x;
            by = y;
        }
    }
    r[i].x = bx;
    r[i].y = by;
#undef CELL_X
#undef CELL_Y
    ScratchRelease(scratch);
}

internal f64 lay_round(f64 v) {
    return floor(v * 100 + 0.5) / 100;
}

internal b32 too_close(Rect *a, Rect *b, f64 gap) {
    f64 eps = gap - 1e-6;
    return a->x < b->x + b->w + eps && b->x < a->x + a->w + eps && a->y < b->y + b->h + eps && b->y < a->y + a->h + eps;
}

internal int cmp_f64(void const *a, void const *b) {
    f64 x = *(f64 const *)a, y = *(f64 const *)b;
    return (x > y) - (x < y);
}

/* whether any two of the boxes r[seq[0..n)] are too close: by their left
 * edges, each looked at only beside those that start before it ends */
internal Rect *g_sweep_r;
internal int cmp_left(void const *a, void const *b) {
    f64 x = g_sweep_r[*(u32 const *)a].x, y = g_sweep_r[*(u32 const *)b].x;
    return (x > y) - (x < y);
}
internal b32 any_too_close(Rect *r, u32 *seq, u32 n, f64 gap) {
    ArenaTemp scratch = ScratchGet(0, 0);
    u32 *by_x = PushArrayNoZero(scratch.arena, u32, n + 1);
    MemCopy(by_x, seq, sizeof(u32) * n);
    g_sweep_r = r;
    if (n > 1)
        qsort(by_x, n, sizeof(u32), cmp_left);
    b32 any = b_false;
    f64 eps = gap - 1e-6;
    for (u32 a = 0; a < n && !any; a++) {
        Rect *p = &r[by_x[a]];
        for (u32 b = a + 1; b < n && r[by_x[b]].x < p->x + p->w + eps; b++)
            if (too_close(p, &r[by_x[b]], gap)) {
                any = b_true;
                break;
            }
    }
    ScratchRelease(scratch);
    return any;
}

internal void lay_pack(Layout *L, u32 at) {
    Index *ix = L->ix;
    Node *c = &ix->nodes[at];
    u32 n = c->child_count;
    if (Str8Match(Idx_Attr(ix, at, Str8Lit("flow")), Str8Lit("seq"))) {
        lay_stack(L, at);
        return;
    }
    /* interfaces: a file (or a class) of definitions is its interface, read down a page */
    if (ix->interface && !Str8Match(c->kind, Str8Lit("dir"))) {
        b32 parts = b_false;
        for (u32 ch = c->first_child; ch != NODE_NONE && !parts; ch = ix->nodes[ch].next_sibling)
            if (!ix->nodes[ch].child_count && !is_gap_text(&ix->nodes[ch]))
                parts = b_true;
        if (parts) {
            lay_stack_as(L, at, b_true);
            return;
        }
    }
    ArenaTemp scratch = ScratchGet(0, 0);
    u32 *kids = PushArrayNoZero(scratch.arena, u32, n);
    Rect *r = PushArray(scratch.arena, Rect, n);
    Rect *was = PushArray(scratch.arena, Rect, n); /* where it was, relative to the container */
    u8 *had = PushArray(scratch.arena, u8, n);     /* 0 new, 1 was there */
    f64 area = 0;
    {
        u32 k = 0;
        for (u32 ch = c->first_child; ch != NODE_NONE; ch = ix->nodes[ch].next_sibling, k++) {
            kids[k] = ch;
            L->local[ch] = k;
            r[k].w = ix->nodes[ch].w;
            r[k].h = ix->nodes[ch].h;
            area += r[k].w * r[k].h;
        }
    }
    f64 gap = Max(2.0, floor(0.03 * sqrt(area) * 4 + 0.5) / 4);
    /* A file of many small things (eight hundred #defines) is big, and its
     * things are not: the space between them goes by them, or they float
     * far apart. No more than twice the height of the middle one. */
    if (n >= 8) {
        f64 *hs = PushArrayNoZero(scratch.arena, f64, n);
        for (u32 k = 0; k < n; k++)
            hs[k] = r[k].h;
        qsort(hs, n, sizeof(f64), cmp_f64);
        gap = Max(2.0, Min(gap, floor(2 * hs[n / 2] * 4 + 0.5) / 4));
    }

    /* the layout before: what was here keeps its place */
    u32 known = 0;
    if (L->old_has[at] && L->old_kids[at]) {
        Rect *po = &L->old[at];
        f64 old_area = 0;
        for (u32 k = 0; k < n; k++) {
            u32 ch = kids[k];
            if (!L->old_has[ch])
                continue;
            Rect *o = &L->old[ch];
            /* it was inside this container (not moved here from elsewhere) */
            if (o->x < po->x - 0.01 || o->y < po->y - 0.01 || o->x + o->w > po->x + po->w + 0.01 ||
                o->y + o->h > po->y + po->h + 0.01)
                continue;
            was[k].x = o->x - po->x;
            was[k].y = o->y - po->y;
            was[k].w = o->w;
            was[k].h = o->h;
            had[k] = 1;
            known++;
            old_area += o->w * o->h;
        }
        /* A new child of exactly the size of one that vanished from here is
         * taken to be that one under a new name, and gets its place. */
        if (L->prev && known < n) {
            u32 pc = Idx_Find(L->prev, c->id);
            if (pc != NODE_NONE)
                for (u32 o = L->prev->nodes[pc].first_child; o != NODE_NONE; o = L->prev->nodes[o].next_sibling) {
                    Node *on = &L->prev->nodes[o];
                    if (!on->has_box || Idx_Find(ix, on->id) != NODE_NONE)
                        continue;
                    for (u32 k = 0; k < n; k++) {
                        if (had[k] || fabs(r[k].w - on->w) > 0.01 || fabs(r[k].h - on->h) > 0.01)
                            continue;
                        if (!Str8Match(ix->nodes[kids[k]].kind, on->kind))
                            continue;
                        was[k].x = on->x - po->x;
                        was[k].y = on->y - po->y;
                        was[k].w = on->w;
                        was[k].h = on->h;
                        had[k] = 1;
                        known++;
                        old_area += on->w * on->h;
                        break;
                    }
                }
        }
        /* the same spacing, unless the region is now of another size altogether */
        if (known && L->old_head[at] >= 4.0 && area < old_area * 2.5 && area > old_area * 0.4)
            gap = L->old_head[at] / 2;
        if (known * 2 < n)
            known = 0; /* mostly new: start over */
    }

    f64 *W = 0;
    u32 *seq = PushArrayNoZero(scratch.arena, u32, n);
    u8 *done = PushArray(scratch.arena, u8, n);
    f64 *inw = PushArray(scratch.arena, f64, n);
    f64 *conn = PushArray(scratch.arena, f64, n);
    if (n <= LAY_DENSE_MAX) {
        W = PushArray(scratch.arena, f64, (usize)n * n);
        for (u32 e = L->first[at]; e < L->ledge_count && L->ledges[e].c == at; e++) {
            u32 a = L->local[L->ledges[e].a], b = L->local[L->ledges[e].b];
            W[(usize)a * n + b] += L->ledges[e].w;
            W[(usize)b * n + a] += L->ledges[e].w;
            if (L->ledges[e].directed)
                inw[b] += L->ledges[e].w;
        }
    }

    u32 step = 0;
    if (known) {
        for (u32 k = 0; k < n; k++)
            if (had[k]) {
                r[k].x = was[k].x;
                r[k].y = was[k].y;
                done[k] = 1;
                seq[step++] = k;
            }
        /* something grew: what was below it moves down, what was right of it moves right
         * (usually nothing did: that is seen first, without trying every pair) */
        if (step <= 3000 && any_too_close(r, seq, step, gap))
            for (u32 round = 0; round < 64; round++) {
                b32 moved = b_false;
                for (u32 a = 0; a < step; a++)
                    for (u32 b = 0; b < step; b++) {
                        u32 i = seq[a], j = seq[b];
                        if (i == j || !too_close(&r[i], &r[j], gap))
                            continue;
                        if (was[j].y >= was[i].y + was[i].h - 1e-6) {
                            r[j].y = r[i].y + r[i].h + gap;
                            moved = b_true;
                        } else if (was[j].x >= was[i].x + was[i].w - 1e-6) {
                            r[j].x = r[i].x + r[i].w + gap;
                            moved = b_true;
                        } else if (was[i].y >= was[j].y + was[j].h - 1e-6 || was[i].x >= was[j].x + was[j].w - 1e-6)
                            continue;
                        else {
                            /* they were already on top of each other (one was put there by hand):
                     * the one further down or right gives way, by the shorter way */
                            f64 right = r[i].x + r[i].w + gap - r[j].x, down = r[i].y + r[i].h + gap - r[j].y;
                            f64 ci = (was[i].x + was[i].w / 2) + (was[i].y + was[i].h / 2),
                                cj = (was[j].x + was[j].w / 2) + (was[j].y + was[j].h / 2);
                            if (cj < ci || (cj == ci && j < i))
                                continue;
                            if (down <= right)
                                r[j].y += down;
                            else
                                r[j].x += right;
                            moved = b_true;
                        }
                    }
                if (!moved)
                    break;
            }
        if (W)
            for (u32 s = 0; s < step; s++)
                for (u32 k = 0; k < n; k++)
                    if (!done[k])
                        conn[k] += W[(usize)seq[s] * n + k];
    }

    if (n == 1) {
        if (!known)
            r[0].x = r[0].y = 0;
    } else if (W) {
        for (; step < n; step++) {
            u32 i = NODE_NONE;
            for (u32 k = 0; k < n; k++) {
                if (done[k])
                    continue;
                if (i == NODE_NONE) {
                    i = k;
                    continue;
                }
                f64 ak = r[k].w * r[k].h, ai = r[i].w * r[i].h;
                if (conn[k] != conn[i]) {
                    if (conn[k] > conn[i])
                        i = k;
                } else if (inw[k] != inw[i]) {
                    if (inw[k] > inw[i])
                        i = k;
                } else if (ak > ai)
                    i = k;
            }
            if (step == 0) {
                r[i].x = -r[i].w / 2;
                r[i].y = -r[i].h / 2;
            } else
                lay_place(r, W, n, seq, step, i, gap, 0);
            done[i] = 1;
            seq[step] = i;
            for (u32 k = 0; k < n; k++)
                if (!done[k])
                    conn[k] += W[(usize)i * n + k];
        }
    } else {
        /* too many to weigh every pair: rows, in id order; new ones in rows under the old */
        f64 x0 = 0, y = 0;
        if (known) {
            f64 bottom = -1e300;
            x0 = 1e300;
            for (u32 s = 0; s < step; s++) {
                bottom = Max(bottom, r[seq[s]].y + r[seq[s]].h);
                x0 = Min(x0, r[seq[s]].x);
            }
            y = bottom + gap;
        }
        f64 row_w = sqrt(area * 1.6), x = 0, row_h = 0;
        for (u32 k = 0; k < n; k++) {
            if (done[k])
                continue;
            if (x > 0 && x + r[k].w > row_w) {
                x = 0;
                y += row_h + gap;
                row_h = 0;
            }
            r[k].x = x0 + x;
            r[k].y = y;
            x += r[k].w + gap;
            row_h = Max(row_h, r[k].h);
        }
    }

    /* a fresh packing is pulled together: each box slides toward the
     * middle, across then down, as far as the others let it */
    if (!known && W && n > 2) {
        for (u32 round = 0; round < 6; round++) {
            f64 bx0 = 1e300, by0 = 1e300, bx1 = -1e300, by1 = -1e300;
            for (u32 k = 0; k < n; k++) {
                bx0 = Min(bx0, r[k].x);
                by0 = Min(by0, r[k].y);
                bx1 = Max(bx1, r[k].x + r[k].w);
                by1 = Max(by1, r[k].y + r[k].h);
            }
            f64 mx = (bx0 + bx1) / 2, my = (by0 + by1) / 2;
            b32 moved = b_false;
            for (u32 axis = 0; axis < 2; axis++)
                for (u32 s2 = 0; s2 < n; s2++) {
                    u32 i = seq[s2];
                    f64 pos = axis ? r[i].y : r[i].x, size = axis ? r[i].h : r[i].w;
                    f64 goal = (axis ? my : mx) - size / 2; /* centred on the middle */
                    if (fabs(goal - pos) < 0.5)
                        continue;
                    f64 dir = goal > pos ? 1 : -1, reach = fabs(goal - pos);
                    for (u32 k = 0; k < n; k++) {
                        if (k == i)
                            continue;
                        /* only what is in its way on the other axis */
                        f64 a0 = axis ? r[i].x : r[i].y, a1 = a0 + (axis ? r[i].w : r[i].h);
                        f64 b0 = axis ? r[k].x : r[k].y, b1 = b0 + (axis ? r[k].w : r[k].h);
                        if (a0 >= b1 + gap - 1e-6 || b0 >= a1 + gap - 1e-6)
                            continue;
                        f64 kp = axis ? r[k].y : r[k].x, ks = axis ? r[k].h : r[k].w;
                        f64 room = dir > 0 ? kp - gap - (pos + size) : pos - (kp + ks + gap);
                        if (room < -1e-6)
                            continue; /* it is on the other side */
                        if (room < reach)
                            reach = room;
                    }
                    if (reach > 0.5) {
                        if (axis)
                            r[i].y += dir * reach;
                        else
                            r[i].x += dir * reach;
                        moved = b_true;
                    }
                }
            if (!moved)
                break;
        }
    }

    f64 x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (u32 k = 0; k < n; k++) {
        x0 = Min(x0, r[k].x);
        y0 = Min(y0, r[k].y);
        x1 = Max(x1, r[k].x + r[k].w);
        y1 = Max(y1, r[k].y + r[k].h);
    }
    /* in hundredths, which is how boxes are written: a layout read back
     * from a file is then exactly the layout that was written */
    c->head = 2 * gap;
    c->w = lay_round((x1 - x0) + 2 * gap);
    c->h = lay_round((y1 - y0) + 2 * gap + c->head);
    c->ncol = c->colw = 0;
    for (u32 k = 0; k < n; k++) {
        /* relative to the container for now */
        ix->nodes[kids[k]].x = lay_round(r[k].x - x0 + gap);
        ix->nodes[kids[k]].y = lay_round(r[k].y - y0 + gap + c->head);
    }
    ScratchRelease(scratch);
}

internal f64 type_weight(String8 type) {
    if (Str8Match(type, Str8Lit("call")))
        return 1.0;
    if (Str8Match(type, Str8Lit("import")))
        return 1.0;
    if (Str8Match(type, Str8Lit("use")))
        return 0.6;
    if (Str8Match(type, Str8Lit("declare")))
        return 0.6; /* a header and what it declares belong together */
    if (Str8Match(type, Str8Lit("cochange")))
        return 0.4;
    return 0.5;
}

void Lay_Run(Index *ix, Index *prev, LongLines lines) {
    if (!ix->node_count)
        return;
    ArenaTemp scratch = ScratchGet(0, 0);
    Layout L = { 0 };
    L.ix = ix;
    L.prev = prev;
    L.old = PushArray(scratch.arena, Rect, ix->node_count);
    L.old_head = PushArray(scratch.arena, f64, ix->node_count);
    L.old_has = PushArray(scratch.arena, u8, ix->node_count);
    L.old_kids = PushArray(scratch.arena, u8, ix->node_count);
    for (u32 i = 0; i < ix->node_count; i++) {
        /* a box already on the node is a wish (it was put there by hand);
         * else where it was in the layout before */
        Node *n = &ix->nodes[i], *o = n;
        if (prev && !n->has_box) {
            u32 at = Idx_Find(prev, n->id);
            o = at == NODE_NONE ? 0 : &prev->nodes[at];
        }
        if (!o || !o->has_box)
            continue;
        L.old[i].x = o->x;
        L.old[i].y = o->y;
        L.old[i].w = o->w;
        L.old[i].h = o->h;
        L.old_head[i] = o->head;
        L.old_has[i] = 1;
        if (n->parent != NODE_NONE)
            L.old_kids[n->parent] = 1;
    }
    L.local = PushArray(scratch.arena, u32, ix->node_count);
    L.first = PushArrayNoZero(scratch.arena, u32, ix->node_count);
    L.ledges = PushArrayNoZero(scratch.arena, LEdge, ix->edge_count + 1);

    /* lift each edge to the container where its two ends part ways */
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        u32 px, py, x = Idx_PartWays(ix, e->src, e->dst, &px, &py);
        if (px == NODE_NONE || py == NODE_NONE)
            continue; /* one contains the other */
        LEdge *le = &L.ledges[L.ledge_count++];
        le->c = x;
        le->a = px;
        le->b = py;
        le->w = (Idx_IsLayer(ix, e->type) ? 0 : type_weight(e->type)) * (1.0 + log2((f64)Max(e->count, 1u)));
        le->directed = !Str8Match(e->type, Str8Lit("cochange"));
    }
    qsort(L.ledges, L.ledge_count, sizeof(LEdge), cmp_ledge);
    for (u32 i = 0; i < ix->node_count; i++)
        L.first[i] = L.ledge_count;
    for (u32 i = L.ledge_count; i-- > 0;)
        L.first[L.ledges[i].c] = i;

    /* sizes, children before parents */
    u32 *order = Idx_PreOrder(ix, scratch.arena);
    for (u32 k = ix->node_count; k-- > 0;) {
        Node *n = &ix->nodes[order[k]];
        n->has_box = b_true;
        if (n->child_count)
            lay_pack(&L, order[k]);
        else
            lay_leaf(n, lines, ix->interface);
    }
    /* positions, parents before children */
    ix->nodes[ix->root].x = ix->nodes[ix->root].y = 0;
    for (u32 k = 1; k < ix->node_count; k++) {
        Node *n = &ix->nodes[order[k]];
        n->x = lay_round(n->x + ix->nodes[n->parent].x);
        n->y = lay_round(n->y + ix->nodes[n->parent].y);
    }
    ScratchRelease(scratch);
}
