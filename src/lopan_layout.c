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
    LongLines lines;
} Layout;

internal int cmp_ledge(void const *x, void const *y, void *ctx) {
    (void)ctx;
    LEdge const *a = (LEdge const *)x, *b = (LEdge const *)y;
    if (a->c != b->c)
        return (a->c > b->c) - (a->c < b->c);
    if (a->a != b->a)
        return (a->a > b->a) - (a->a < b->a);
    return (a->b > b->b) - (a->b < b->b);
}

/* the rows its text takes, with those its long lines wrap onto */
internal u32 text_rows(Node *n, LongLines mode) {
    u32 rows = (n->line0 && n->line1 >= n->line0) ? n->line1 - n->line0 + 1 : 0;
    if (rows && mode == Lines_Wrap)
        rows += n->wraps;
    if (rows && mode == Lines_Full)
        rows += n->wraps_full; /* longer than LOPAN_FULL: wrapped there */
    return rows;
}

/* A piece of code is as big as its text: as wide as its widest line (up to
 * LOPAN_WRAP, or LOPAN_FULL when lines are shown whole), as tall as its
 * lines (and the rows they wrap onto), in columns when it is long. */
internal void lay_leaf(Node *n, LongLines mode, b32 iface) {
    u32 lines = text_rows(n, mode);
    n->head = 0;
    if (iface) {
        /* interfaces: the code between definitions is not one; a function is its head and a line saying how much is left out */
        if (n->kind_id == Kind_Text && !n->name.size) {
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
internal int cmp_kid_line(void const *a, void const *b, void *ctx) {
    Index *ix = (Index *)ctx;
    Node *x = &ix->nodes[*(u32 const *)a], *y = &ix->nodes[*(u32 const *)b];
    if (x->line0 != y->line0)
        return x->line0 < y->line0 ? -1 : 1;
    return Str8Cmp(x->id, y->id);
}

/* interfaces: what others can use first, then what is the file's own; each in source order */
internal int cmp_kid_iface(void const *a, void const *b, void *ctx) {
    Index *ix = (Index *)ctx;
    Node *x = &ix->nodes[*(u32 const *)a], *y = &ix->nodes[*(u32 const *)b];
    if (x->private != y->private)
        return x->private ? 1 : -1;
    return cmp_kid_line(a, b, ctx);
}

internal b32 is_gap_text(Node *n) {
    return !n->child_count && !n->name.size && n->kind_id == Kind_Text;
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
    if (n > 1)
        Sort(kids, n, sizeof(u32), iface ? cmp_kid_iface : cmp_kid_line, ix);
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
            ch->h = text_rows(ch, L->lines) * LAY_LINE_H + 2 * LAY_TEXT_PAD_Y;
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

/* a box's bounds: least and most x and y */
typedef struct {
    f64 x0, y0, x1, y1;
} Bounds;

/* A grid over the boxes placed so far, each box listed in every cell it
 * reaches (with the gap around it): whether a spot is free is asked
 * thousands of times, and only the boxes near the spot can say no. */
typedef struct {
    u32 G;             /* cells a side */
    f64 x0, y0;        /* the grid's corner */
    f64 icw, ich;      /* 1 / a cell's width, height */
    f64 eps;           /* the gap, as close as two boxes may come */
    u32 *first, *list; /* the boxes in cell c: list[first[c] .. first[c + 1]] */
} Grid;

/* the column a coordinate falls in, kept inside the grid */
internal u32 grid_col(Grid *g, f64 v) {
    if (v <= g->x0) {
        return 0;
    }
    f64 at = (v - g->x0) * g->icw;
    return at >= (f64)(g->G - 1) ? g->G - 1 : (u32)at;
}

internal u32 grid_row(Grid *g, f64 v) {
    if (v <= g->y0) {
        return 0;
    }
    f64 at = (v - g->y0) * g->ich;
    return at >= (f64)(g->G - 1) ? g->G - 1 : (u32)at;
}

/* The grid for the placed boxes r[seq[0 .. step]], whose bounds are b. Two
 * passes: how many boxes each cell has, then which. */
internal Grid grid_make(Arena *arena, Rect *r, u32 *seq, u32 step, Bounds b, f64 gap) {
    Grid g = { 0 };
    g.eps = gap - 1e-6;
    g.G = 1;
    while (g.G * g.G < step && g.G < 64) {
        g.G++;
    }
    u32 G = g.G;
    g.x0 = b.x0 - gap;
    g.y0 = b.y0 - gap;
    f64 cw = step ? (b.x1 - b.x0 + 2 * gap) / G : 1;
    f64 ch = step ? (b.y1 - b.y0 + 2 * gap) / G : 1;
    if (cw <= 0) {
        cw = 1;
    }
    if (ch <= 0) {
        ch = 1;
    }
    g.icw = 1 / cw;
    g.ich = 1 / ch;

    g.first = PushArray(arena, u32, G * G + 2);
    for (u32 z = 0; z < step; z++) {
        Rect *o = &r[seq[z]];
        u32 a0 = grid_col(&g, o->x - g.eps), a1 = grid_col(&g, o->x + o->w + g.eps);
        u32 b0 = grid_row(&g, o->y - g.eps), b1 = grid_row(&g, o->y + o->h + g.eps);
        for (u32 row = b0; row <= b1; row++) {
            for (u32 col = a0; col <= a1; col++) {
                g.first[row * G + col + 1]++;
            }
        }
    }
    for (u32 k = 0; k < G * G; k++) {
        g.first[k + 1] += g.first[k];
    }

    u32 *fill = PushArrayNoZero(arena, u32, G * G + 1);
    MemCopy(fill, g.first, sizeof(u32) * G * G);
    g.list = PushArrayNoZero(arena, u32, g.first[G * G] + 1);
    for (u32 z = 0; z < step; z++) {
        Rect *o = &r[seq[z]];
        u32 a0 = grid_col(&g, o->x - g.eps), a1 = grid_col(&g, o->x + o->w + g.eps);
        u32 b0 = grid_row(&g, o->y - g.eps), b1 = grid_row(&g, o->y + o->h + g.eps);
        for (u32 row = b0; row <= b1; row++) {
            for (u32 col = a0; col <= a1; col++) {
                g.list[fill[row * G + col]++] = seq[z];
            }
        }
    }
    return g;
}

/* is a w by h box at x, y clear of every placed box (by the gap) */
internal b32 grid_free(Grid *g, Rect *r, f64 x, f64 y, f64 w, f64 h) {
    u32 a0 = grid_col(g, x), a1 = grid_col(g, x + w);
    u32 b0 = grid_row(g, y), b1 = grid_row(g, y + h);
    for (u32 row = b0; row <= b1; row++) {
        for (u32 col = a0; col <= a1; col++) {
            u32 cell = row * g->G + col;
            for (u32 z = g->first[cell]; z < g->first[cell + 1]; z++) {
                Rect *o = &r[g->list[z]];
                b32 overlaps = x < o->x + o->w + g->eps && o->x < x + w + g->eps && y < o->y + o->h + g->eps &&
                               o->y < y + h + g->eps;
                if (overlaps) {
                    return b_false;
                }
            }
        }
    }
    return b_true;
}

/* The twelve spots for a w by h box beside the placed box p: to its right,
 * left, below and above, each lined up with p's start, end and middle. */
internal void spots_beside(Rect *p, f64 w, f64 h, f64 gap, f64 *xs, f64 *ys) {
    f64 right = p->x + p->w + gap, left = p->x - gap - w;
    f64 below = p->y + p->h + gap, above = p->y - gap - h;
    f64 ay[3] = { p->y, p->y + p->h - h, p->y + (p->h - h) / 2 };
    f64 ax[3] = { p->x, p->x + p->w - w, p->x + (p->w - w) / 2 };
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
}

/* how far box i at x, y is from what it is tied to, weighed by how strongly:
 * between the boxes' edges, and a little between their centres */
internal f64 tie_cost(Rect *r, f64 *W, u32 n, u32 i, u32 *tied, u32 tied_count, f64 x, f64 y) {
    f64 cx = x + r[i].w / 2, cy = y + r[i].h / 2;
    f64 cost = 0;
    for (u32 z = 0; z < tied_count; z++) {
        f64 w = W[(usize)i * n + tied[z]];
        Rect *o = &r[tied[z]];
        f64 gx = Max(0.0, Max(o->x - (x + r[i].w), x - (o->x + o->w)));
        f64 gy = Max(0.0, Max(o->y - (y + r[i].h), y - (o->y + o->h)));
        f64 dx = cx - (o->x + o->w / 2), dy = cy - (o->y + o->h / 2);
        cost += w * (sqrt(gx * gx + gy * gy) + 0.2 * sqrt(dx * dx + dy * dy));
    }
    return cost;
}

/* Box i placed beside one of the placed ones r[seq[0 .. step]], at the spot
 * that costs least: growing the whole costs, being far from the middle a
 * little, being far from what it is tied to (W) more, and when it had a
 * place before (want), being far from that. The spot must be free. */
internal void lay_place(Rect *r, f64 *W, u32 n, u32 *seq, u32 step, u32 i, f64 gap, Rect const *want) {
    ArenaTemp scratch = ScratchGet(0, 0);
    f64 bw = r[i].w, bh = r[i].h;

    /* the placed ones it is tied to: usually a few of many */
    f64 sumw = 0;
    u32 *tied = PushArrayNoZero(scratch.arena, u32, step + 1);
    u32 tied_count = 0;
    if (W) {
        for (u32 s = 0; s < step; s++) {
            f64 w = W[(usize)i * n + seq[s]];
            if (w == 0) {
                continue;
            }
            sumw += w;
            tied[tied_count++] = seq[s];
        }
    }

    /* the box around what is placed: growing it costs */
    Bounds b = { 1e300, 1e300, -1e300, -1e300 };
    for (u32 z = 0; z < step; z++) {
        Rect *o = &r[seq[z]];
        b.x0 = Min(b.x0, o->x);
        b.y0 = Min(b.y0, o->y);
        b.x1 = Max(b.x1, o->x + o->w);
        b.y1 = Max(b.y1, o->y + o->h);
    }
    f64 mx = (b.x0 + b.x1) / 2, my = (b.y0 + b.y1) / 2;
    f64 extent = Max(b.x1 - b.x0, LAY_ASPECT * (b.y1 - b.y0));
    Grid grid = grid_make(scratch.arena, r, seq, step, b, gap);

    f64 best = 1e300, best_x = 0, best_y = 0;
    for (u32 s = 0; s < step; s++) {
        f64 xs[12], ys[12];
        spots_beside(&r[seq[s]], bw, bh, gap, xs, ys);
        for (u32 q = 0; q < 12; q++) {
            f64 x = xs[q], y = ys[q];
            f64 cx = x + bw / 2, cy = y + bh / 2;

            /* how much the whole grows, and how far from its middle */
            f64 nx0 = Min(b.x0, x), ny0 = Min(b.y0, y), nx1 = Max(b.x1, x + bw), ny1 = Max(b.y1, y + bh);
            f64 grow = Max(nx1 - nx0, LAY_ASPECT * (ny1 - ny0)) - extent;
            f64 off_middle = sqrt((cx - mx) * (cx - mx) + LAY_ASPECT * LAY_ASPECT * (cy - my) * (cy - my));
            f64 cost = grow + 0.2 * off_middle;
            if (want) {
                /* it had a place: stay near it */
                f64 dx = x - want->x, dy = y - want->y;
                cost += 2.0 * sqrt(dx * dx + dy * dy);
            }
            if (cost >= best) {
                continue;
            }
            if (sumw > 0) {
                cost += tie_cost(r, W, n, i, tied, tied_count, x, y) / sumw;
                if (cost >= best) {
                    continue;
                }
            }
            if (!grid_free(&grid, r, x, y, bw, bh)) {
                continue;
            }
            best = cost;
            best_x = x;
            best_y = y;
        }
    }
    r[i].x = best_x;
    r[i].y = best_y;
    ScratchRelease(scratch);
}

internal f64 lay_round(f64 v) {
    return floor(v * 100 + 0.5) / 100;
}

/* closer than the gap between them should be: for places kept from
 * before, which are in hundredths, so two of them can have come a
 * hundredth closer by rounding (not too close for that) */
internal b32 too_close(Rect *a, Rect *b, f64 gap) {
    f64 eps = gap - 0.011;
    return a->x < b->x + b->w + eps && b->x < a->x + a->w + eps && a->y < b->y + b->h + eps && b->y < a->y + a->h + eps;
}

internal int cmp_f64(void const *a, void const *b, void *ctx) {
    (void)ctx;
    f64 x = *(f64 const *)a, y = *(f64 const *)b;
    return (x > y) - (x < y);
}

/* whether any two of the boxes r[seq[0..n)] are too close: by their left
 * edges, each looked at only beside those that start before it ends */
internal int cmp_left(void const *a, void const *b, void *ctx) {
    Rect *r = (Rect *)ctx;
    f64 x = r[*(u32 const *)a].x, y = r[*(u32 const *)b].x;
    return (x > y) - (x < y);
}
internal b32 any_too_close(Rect *r, u32 *seq, u32 n, f64 gap) {
    ArenaTemp scratch = ScratchGet(0, 0);
    u32 *by_x = PushArrayNoZero(scratch.arena, u32, n + 1);
    MemCopy(by_x, seq, sizeof(u32) * n);
    if (n > 1)
        Sort(by_x, n, sizeof(u32), cmp_left, r);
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

/* ---- packing a container's children ----
 *
 * Children are boxes of a given size; packing them gives each a place in
 * their container. What was there before keeps its place; new ones go by
 * what they are tied to (or in rows, when there are too many to weigh). */

/* one container's children being packed */
typedef struct {
    u32 n;
    u32 *kids; /* the children, in order */
    Rect *r;   /* where each goes (sizes known, places being found) */
    Rect *was; /* where each was, relative to the container */
    u8 *had;   /* it was here before */
    u32 known; /* how many of them were (0: a fresh packing) */
    f64 area;  /* of all of them together */
    f64 gap;   /* the space between two of them */

    f64 *W;    /* how strongly each pair is tied: W[a * n + b] (when few enough to weigh) */
    f64 *inw;  /* how strongly each is depended on */
    f64 *conn; /* how strongly each is tied to those already placed */
    u32 *seq;  /* the order they were placed in */
    u8 *done;  /* placed */
    u32 step;  /* how many are placed */
} Pack;

/* drawn as a list down a page, not packed: what is read top to bottom
 * (flow seq), and at the interfaces grain a file or class of definitions */
internal b32 pack_as_list(Layout *L, u32 at) {
    Index *ix = L->ix;
    Node *c = &ix->nodes[at];
    if (Str8Match(Idx_Attr(ix, at, Str8Lit("flow")), Str8Lit("seq"))) {
        lay_stack(L, at);
        return b_true;
    }
    if (!ix->interface || c->kind_id == Kind_Dir) {
        return b_false;
    }
    for (u32 ch = c->first_child; ch != NODE_NONE; ch = ix->nodes[ch].next_sibling) {
        b32 a_part = !ix->nodes[ch].child_count && !is_gap_text(&ix->nodes[ch]);
        if (a_part) {
            lay_stack_as(L, at, b_true);
            return b_true;
        }
    }
    return b_false;
}

/* The space between boxes, by the area they take. A file of many small
 * things (eight hundred #defines) is big, and its things are not: the space
 * between them goes by them, or they float far apart. No more than twice
 * the height of the middle one. */
internal f64 pack_gap(Pack *P, Arena *scratch) {
    u32 n = P->n;
    f64 gap = Max(2.0, floor(0.03 * sqrt(P->area) * 4 + 0.5) / 4);
    if (n >= 8) {
        f64 *heights = PushArrayNoZero(scratch, f64, n);
        for (u32 k = 0; k < n; k++) {
            heights[k] = P->r[k].h;
        }
        Sort(heights, n, sizeof(f64), cmp_f64, 0);
        gap = Max(2.0, Min(gap, floor(2 * heights[n / 2] * 4 + 0.5) / 4));
    }
    return gap;
}

internal b32 rect_inside(Rect *o, Rect *outer) {
    return !(o->x < outer->x - 0.01 || o->y < outer->y - 0.01 || o->x + o->w > outer->x + outer->w + 0.01 ||
             o->y + o->h > outer->y + outer->h + 0.01);
}

/* child k had its place at o (absolute), within the container at po */
internal void pack_had(Pack *P, u32 k, Rect *po, f64 x, f64 y, f64 w, f64 h, f64 *old_area) {
    /* in hundredths, as it was placed: the difference of two absolute
     * places is off by a hair, which would tip a later rounding */
    P->was[k].x = lay_round(x - po->x);
    P->was[k].y = lay_round(y - po->y);
    P->was[k].w = w;
    P->was[k].h = h;
    P->had[k] = 1;
    P->known++;
    *old_area += w * h;
}

/* A new child of exactly the size of one that vanished from here is taken
 * to be that one under a new name, and gets its place. */
internal void pack_recall_renamed(Layout *L, Pack *P, u32 at, Rect *po, f64 *old_area) {
    Index *ix = L->ix;
    u32 pc = Idx_Find(L->prev, ix->nodes[at].id);
    if (pc == NODE_NONE) {
        return;
    }
    for (u32 o = L->prev->nodes[pc].first_child; o != NODE_NONE; o = L->prev->nodes[o].next_sibling) {
        Node *on = &L->prev->nodes[o];
        b32 vanished = on->has_box && Idx_Find(ix, on->id) == NODE_NONE;
        if (!vanished) {
            continue;
        }
        for (u32 k = 0; k < P->n; k++) {
            b32 same_size = fabs(P->r[k].w - on->w) <= 0.01 && fabs(P->r[k].h - on->h) <= 0.01;
            if (P->had[k] || !same_size || !Str8Match(ix->nodes[P->kids[k]].kind, on->kind)) {
                continue;
            }
            pack_had(P, k, po, on->x, on->y, on->w, on->h, old_area);
            break;
        }
    }
}

/* the layout before: what was in this container keeps its place */
internal void pack_recall(Layout *L, Pack *P, u32 at) {
    if (!L->old_has[at] || !L->old_kids[at]) {
        return;
    }
    Rect *po = &L->old[at];
    f64 old_area = 0;
    for (u32 k = 0; k < P->n; k++) {
        u32 ch = P->kids[k];
        /* it was inside this container (not moved here from elsewhere) */
        if (!L->old_has[ch] || !rect_inside(&L->old[ch], po)) {
            continue;
        }
        Rect *o = &L->old[ch];
        pack_had(P, k, po, o->x, o->y, o->w, o->h, &old_area);
    }
    if (L->prev && P->known < P->n) {
        pack_recall_renamed(L, P, at, po, &old_area);
    }

    /* the same spacing, unless the region is now of another size altogether */
    b32 similar = P->area < old_area * 2.5 && P->area > old_area * 0.4;
    if (P->known && L->old_head[at] >= 4.0 && similar) {
        P->gap = L->old_head[at] / 2;
    }
    if (P->known * 2 < P->n) {
        P->known = 0; /* mostly new: start over */
    }
}

/* how strongly the children are tied, pair by pair, from the edges lifted to this container */
internal void pack_weigh(Layout *L, Pack *P, u32 at, Arena *scratch) {
    u32 n = P->n;
    if (n > LAY_DENSE_MAX) {
        return;
    }
    P->W = PushArray(scratch, f64, (usize)n * n);
    for (u32 e = L->first[at]; e < L->ledge_count && L->ledges[e].c == at; e++) {
        LEdge *le = &L->ledges[e];
        u32 a = L->local[le->a], b = L->local[le->b];
        P->W[(usize)a * n + b] += le->w;
        P->W[(usize)b * n + a] += le->w;
        if (le->directed) {
            P->inw[b] += le->w;
        }
    }
}

/* j gives way to i, which grew or was put on it, by how they stood before:
 * what was below moves down, what was right moves right. True if j moved. */
internal b32 give_way(Pack *P, u32 i, u32 j) {
    Rect *r = P->r, *was = P->was;
    f64 gap = P->gap;
    if (was[j].y >= was[i].y + was[i].h - 1e-6) {
        r[j].y = r[i].y + r[i].h + gap;
        return b_true;
    }
    if (was[j].x >= was[i].x + was[i].w - 1e-6) {
        r[j].x = r[i].x + r[i].w + gap;
        return b_true;
    }
    b32 i_below_or_right = was[i].y >= was[j].y + was[j].h - 1e-6 || was[i].x >= was[j].x + was[j].w - 1e-6;
    if (i_below_or_right) {
        return b_false; /* i gives way to j, when their turn comes */
    }
    /* they were already on top of each other (one was put there by hand):
     * the one further down or right gives way, by the shorter way */
    f64 right = r[i].x + r[i].w + gap - r[j].x, down = r[i].y + r[i].h + gap - r[j].y;
    f64 ci = (was[i].x + was[i].w / 2) + (was[i].y + was[i].h / 2);
    f64 cj = (was[j].x + was[j].w / 2) + (was[j].y + was[j].h / 2);
    if (cj < ci || (cj == ci && j < i)) {
        return b_false;
    }
    if (down <= right) {
        r[j].y += down;
    } else {
        r[j].x += right;
    }
    return b_true;
}

/* Which boxes are near a spot, while they move: each is listed in every cell
 * it reaches. One that moved is listed in the cells it came to, and taken
 * off those it left when they are next looked at. The cells are hashed, so
 * they have no edge. */
typedef struct NearBox NearBox;
struct NearBox {
    NearBox *next;
    i64 x, y; /* the cell: others can share its list */
    u32 at;   /* its position in seq */
};
typedef struct {
    i64 x0, y0, x1, y1;
} Cells;
typedef struct {
    Arena *arena;
    Cells *reach; /* per box, the cells it is in now */
    f64 cell;
    u32 mask;
    NearBox **cells;
    NearBox *spare;          /* taken off a cell, to be used again */
    u32 *found, found_count; /* what was asked for, in the order of seq */
    u32 *asked, ask;         /* per box, the last question it was found for */
    u64 looks;
} Near;

internal i64 near_cell(f64 v, f64 cell) {
    f64 at = v / cell;
    /* (what is no number is not above the least) */
    return !(at > -1e9) ? -1000000000 : at < 1e9 ? (i64)floor(at) : 1000000000;
}

internal Cells near_cells(Near *g, Rect *r, f64 gap) {
    return (Cells){ near_cell(r->x - gap, g->cell), near_cell(r->y - gap, g->cell),
                    near_cell(r->x + r->w + gap, g->cell), near_cell(r->y + r->h + gap, g->cell) };
}

internal NearBox **near_at(Near *g, i64 x, i64 y) {
    u64 h = ((u64)x * 0x9e3779b97f4a7c15ull) ^ ((u64)y * 0xc2b2ae3d27d4eb4full);
    return &g->cells[(h >> 32) & g->mask];
}

internal b32 in_cells(Cells *c, i64 x, i64 y) {
    return x >= c->x0 && x <= c->x1 && y >= c->y0 && y <= c->y1;
}

internal void near_add(Near *g, Rect *r, u32 at) {
    Cells c = near_cells(g, r, 0), had = g->reach[at];
    g->reach[at] = c;
    for (i64 y = c.y0; y <= c.y1; y++) {
        for (i64 x = c.x0; x <= c.x1; x++) {
            if (in_cells(&had, x, y)) {
                continue;
            }
            NearBox **cell = near_at(g, x, y);
            NearBox *box = g->spare;
            if (box)
                g->spare = box->next;
            else
                box = PushStruct(g->arena, NearBox);
            box->x = x;
            box->y = y;
            box->at = at;
            box->next = *cell;
            *cell = box;
        }
    }
}

internal int cmp_at(void const *a, void const *b, void *ctx) {
    (void)ctx;
    u32 x = *(u32 const *)a, y = *(u32 const *)b;
    return (x > y) - (x < y);
}

internal void near_find(Near *g, Rect *r, f64 gap) {
    g->found_count = 0;
    g->ask++;
    Cells c = near_cells(g, r, gap);
    for (i64 y = c.y0; y <= c.y1; y++) {
        for (i64 x = c.x0; x <= c.x1; x++) {
            for (NearBox **link = near_at(g, x, y); *link;) {
                NearBox *box = *link;
                g->looks++;
                if (!in_cells(&g->reach[box->at], box->x, box->y)) {
                    *link = box->next;
                    box->next = g->spare;
                    g->spare = box;
                    continue;
                }
                link = &box->next;
                if (box->x == x && box->y == y && g->asked[box->at] != g->ask) {
                    g->asked[box->at] = g->ask;
                    g->found[g->found_count++] = box->at;
                }
            }
        }
    }
    if (g->found_count > 1) {
        Sort(g->found, g->found_count, sizeof(u32), cmp_at, 0);
    }
}

internal Near near_make(Arena *arena, Pack *P) {
    Near g = { .arena = arena };
    /* about a box to a cell; but a layout can ask for any gap, and a box be of any length: neither
     * reaches over more than some cells */
    f64 longest = 0;
    for (u32 a = 0; a < P->step; a++) {
        Rect *b = &P->r[P->seq[a]];
        longest = Max(longest, Max(b->w, b->h));
    }
    g.cell = Max(Max(1.0, sqrt(P->area / P->n)), Max(P->gap, longest / 256));
    u32 cells = 16;
    while (cells < 2 * P->step) {
        cells *= 2;
    }
    g.mask = cells - 1;
    g.cells = PushArray(arena, NearBox *, cells);
    g.found = PushArrayNoZero(arena, u32, P->step);
    g.asked = PushArray(arena, u32, P->step);
    g.reach = PushArrayNoZero(arena, Cells, P->step);
    for (u32 a = 0; a < P->step; a++) {
        g.reach[a] = (Cells){ 0, 0, -1, -1 }; /* none yet */
        near_add(&g, &P->r[P->seq[a]], a);
    }
    return g;
}

/* Those too close to one another give way, until none is. Boxes that a
 * layout has all on one spot are near each other, all of them: that ends
 * after so many looks, and leaves some too close. */
#define LAY_LOOKS_MAX 100000000ull

internal void pack_make_room(Pack *P) {
    ArenaTemp scratch = ScratchGet(0, 0);
    Near near = near_make(scratch.arena, P);
    b32 moved = b_true;
    for (u32 round = 0; round < 64 && moved; round++) {
        moved = b_false;
        for (u32 a = 0; a < P->step && near.looks < LAY_LOOKS_MAX; a++) {
            u32 i = P->seq[a];
            near_find(&near, &P->r[i], P->gap);
            for (u32 f = 0; f < near.found_count; f++) {
                u32 b = near.found[f], j = P->seq[b];
                if (i != j && too_close(&P->r[i], &P->r[j], P->gap) && give_way(P, i, j)) {
                    near_add(&near, &P->r[j], b);
                    moved = b_true;
                }
            }
        }
    }
    ScratchRelease(scratch);
}

/* What was here goes where it was. Something grew: what was below it moves
 * down, what was right of it moves right (usually nothing did: that is
 * seen first, without trying every pair). */
internal void pack_keep_old(Pack *P) {
    for (u32 k = 0; k < P->n; k++) {
        if (P->had[k]) {
            P->r[k].x = P->was[k].x;
            P->r[k].y = P->was[k].y;
            P->done[k] = 1;
            P->seq[P->step++] = k;
        }
    }
    if (any_too_close(P->r, P->seq, P->step, P->gap)) {
        pack_make_room(P);
    }
    if (P->W) {
        for (u32 s = 0; s < P->step; s++) {
            for (u32 k = 0; k < P->n; k++) {
                if (!P->done[k]) {
                    P->conn[k] += P->W[(usize)P->seq[s] * P->n + k];
                }
            }
        }
    }
}

/* the next to place: the most tied to those placed, then the most depended on, then the biggest */
internal u32 pack_next(Pack *P) {
    u32 i = NODE_NONE;
    for (u32 k = 0; k < P->n; k++) {
        if (P->done[k]) {
            continue;
        }
        if (i == NODE_NONE) {
            i = k;
            continue;
        }
        f64 ak = P->r[k].w * P->r[k].h, ai = P->r[i].w * P->r[i].h;
        if (P->conn[k] != P->conn[i]) {
            if (P->conn[k] > P->conn[i]) {
                i = k;
            }
        } else if (P->inw[k] != P->inw[i]) {
            if (P->inw[k] > P->inw[i]) {
                i = k;
            }
        } else if (ak > ai) {
            i = k;
        }
    }
    return i;
}

/* the rest placed one by one, each next to what it is tied to; the first in the middle */
internal void pack_by_ties(Pack *P) {
    for (; P->step < P->n; P->step++) {
        u32 i = pack_next(P);
        if (P->step == 0) {
            P->r[i].x = -P->r[i].w / 2;
            P->r[i].y = -P->r[i].h / 2;
        } else {
            lay_place(P->r, P->W, P->n, P->seq, P->step, i, P->gap, 0);
        }
        P->done[i] = 1;
        P->seq[P->step] = i;
        for (u32 k = 0; k < P->n; k++) {
            if (!P->done[k]) {
                P->conn[k] += P->W[(usize)i * P->n + k];
            }
        }
    }
}

/* too many to weigh every pair: rows, in id order; new ones in rows under the old */
internal void pack_in_rows(Pack *P) {
    Rect *r = P->r;
    f64 x0 = 0, y = 0;
    if (P->known) {
        f64 bottom = -1e300;
        x0 = 1e300;
        for (u32 s = 0; s < P->step; s++) {
            bottom = Max(bottom, r[P->seq[s]].y + r[P->seq[s]].h);
            x0 = Min(x0, r[P->seq[s]].x);
        }
        y = bottom + P->gap;
    }
    f64 row_w = sqrt(P->area * 1.6), x = 0, row_h = 0;
    for (u32 k = 0; k < P->n; k++) {
        if (P->done[k]) {
            continue;
        }
        if (x > 0 && x + r[k].w > row_w) {
            x = 0;
            y += row_h + P->gap;
            row_h = 0;
        }
        r[k].x = x0 + x;
        r[k].y = y;
        x += r[k].w + P->gap;
        row_h = Max(row_h, r[k].h);
    }
}

internal Bounds pack_bounds(Pack *P) {
    Bounds b = { 1e300, 1e300, -1e300, -1e300 };
    for (u32 k = 0; k < P->n; k++) {
        b.x0 = Min(b.x0, P->r[k].x);
        b.y0 = Min(b.y0, P->r[k].y);
        b.x1 = Max(b.x1, P->r[k].x + P->r[k].w);
        b.y1 = Max(b.y1, P->r[k].y + P->r[k].h);
    }
    return b;
}

/* How far box i can slide along an axis (0 across, 1 down) toward `goal`,
 * before it meets a box in its way on the other axis. */
internal f64 slide_room(Pack *P, u32 i, u32 axis, f64 goal) {
    Rect *r = P->r;
    f64 gap = P->gap;
    f64 pos = axis ? r[i].y : r[i].x, size = axis ? r[i].h : r[i].w;
    f64 dir = goal > pos ? 1 : -1, reach = fabs(goal - pos);
    for (u32 k = 0; k < P->n; k++) {
        if (k == i) {
            continue;
        }
        /* only what is in its way on the other axis */
        f64 a0 = axis ? r[i].x : r[i].y, a1 = a0 + (axis ? r[i].w : r[i].h);
        f64 b0 = axis ? r[k].x : r[k].y, b1 = b0 + (axis ? r[k].w : r[k].h);
        b32 in_the_way = !(a0 >= b1 + gap - 1e-6 || b0 >= a1 + gap - 1e-6);
        if (!in_the_way) {
            continue;
        }
        f64 kp = axis ? r[k].y : r[k].x, ks = axis ? r[k].h : r[k].w;
        f64 room = dir > 0 ? kp - gap - (pos + size) : pos - (kp + ks + gap);
        if (room < -1e-6) {
            continue; /* it is on the other side */
        }
        if (room < reach) {
            reach = room;
        }
    }
    return dir * reach;
}

/* a fresh packing is pulled together: each box slides toward the middle,
 * across then down, as far as the others let it */
internal void pack_pull_together(Pack *P) {
    Rect *r = P->r;
    for (u32 round = 0; round < 6; round++) {
        Bounds b = pack_bounds(P);
        f64 mx = (b.x0 + b.x1) / 2, my = (b.y0 + b.y1) / 2;
        b32 moved = b_false;
        for (u32 axis = 0; axis < 2; axis++) {
            for (u32 s = 0; s < P->n; s++) {
                u32 i = P->seq[s];
                f64 pos = axis ? r[i].y : r[i].x, size = axis ? r[i].h : r[i].w;
                f64 goal = (axis ? my : mx) - size / 2; /* centred on the middle */
                if (fabs(goal - pos) < 0.5) {
                    continue;
                }
                f64 by = slide_room(P, i, axis, goal);
                if (fabs(by) > 0.5) {
                    if (axis) {
                        r[i].y += by;
                    } else {
                        r[i].x += by;
                    }
                    moved = b_true;
                }
            }
        }
        if (!moved) {
            break;
        }
    }
}

/* the container's size from what is in it, and their places within it (in
 * hundredths, which is how boxes are written: a layout read back from a
 * file is then exactly the layout that was written) */
internal void pack_finish(Layout *L, Pack *P, u32 at) {
    Index *ix = L->ix;
    Node *c = &ix->nodes[at];
    Bounds b = pack_bounds(P);
    c->head = 2 * P->gap;
    c->ncol = c->colw = 0;
    /* each child's place first, rounded; the container as big as those
     * rounded places make it, so that laying out again from them (a
     * layout read back) comes to the same size */
    f64 right = 0, bottom = 0;
    for (u32 k = 0; k < P->n; k++) {
        Node *kid = &ix->nodes[P->kids[k]];
        kid->x = lay_round(P->r[k].x - b.x0 + P->gap); /* relative to the container for now */
        kid->y = lay_round(P->r[k].y - b.y0 + P->gap + c->head);
        right = Max(right, kid->x + P->r[k].w);
        bottom = Max(bottom, kid->y + P->r[k].h);
    }
    c->w = lay_round(right + P->gap);
    c->h = lay_round(bottom + P->gap);
}

internal void lay_pack(Layout *L, u32 at) {
    if (pack_as_list(L, at)) {
        return;
    }
    Index *ix = L->ix;
    Node *c = &ix->nodes[at];
    u32 n = c->child_count;
    ArenaTemp scratch = ScratchGet(0, 0);
    Arena *arena = scratch.arena;

    Pack P = { .n = n };
    P.kids = PushArrayNoZero(arena, u32, n);
    P.r = PushArray(arena, Rect, n);
    P.was = PushArray(arena, Rect, n);
    P.had = PushArray(arena, u8, n);
    u32 k = 0;
    for (u32 ch = c->first_child; ch != NODE_NONE; ch = ix->nodes[ch].next_sibling, k++) {
        P.kids[k] = ch;
        L->local[ch] = k;
        P.r[k].w = ix->nodes[ch].w;
        P.r[k].h = ix->nodes[ch].h;
        P.area += P.r[k].w * P.r[k].h;
    }
    P.gap = pack_gap(&P, arena);
    pack_recall(L, &P, at);

    P.seq = PushArrayNoZero(arena, u32, n);
    P.done = PushArray(arena, u8, n);
    P.inw = PushArray(arena, f64, n);
    P.conn = PushArray(arena, f64, n);
    pack_weigh(L, &P, at, arena);

    if (P.known) {
        pack_keep_old(&P);
    }
    if (n == 1) {
        if (!P.known) {
            P.r[0].x = P.r[0].y = 0;
        }
    } else if (P.W) {
        pack_by_ties(&P);
    } else {
        pack_in_rows(&P);
    }
    if (!P.known && P.W && n > 2) {
        pack_pull_together(&P);
    }

    pack_finish(L, &P, at);
    ScratchRelease(scratch);
}

internal f64 type_weight(EdgeType type) {
    switch (type) {
    case Edge_Call:
    case Edge_Import:
        return 1.0;
    case Edge_Use:
    case Edge_Declare: /* a header and what it declares belong together */
        return 0.6;
    case Edge_Cochange:
        return 0.4;
    default:
        return 0.5;
    }
}

void Lay_Run(Index *ix, Index *prev, LongLines lines) {
    if (!ix->node_count)
        return;
    ArenaTemp scratch = ScratchGet(0, 0);
    Layout L = { 0 };
    L.ix = ix;
    L.prev = prev;
    L.lines = lines;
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
        le->w =
            (Idx_IsLayer(ix, e->type) ? 0 : type_weight((EdgeType)e->type_id)) * (1.0 + log2((f64)Max(e->count, 1u)));
        le->directed = e->type_id != Edge_Cochange;
    }
    Sort(L.ledges, L.ledge_count, sizeof(LEdge), cmp_ledge, 0);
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

LongLines Lines_Parse(String8 s) {
    return Str8Match(s, Str8Lit("wrap")) ? Lines_Wrap : Str8Match(s, Str8Lit("cut")) ? Lines_Cut : Lines_Full;
}
