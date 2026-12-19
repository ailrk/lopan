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
 */

#define LAY_DENSE_MAX   300     /* children placed by edges; more are placed in rows */
#define LAY_COL_GAP     4.0     /* between columns of text */
#define LAY_TEXT_PAD_X  2.0
#define LAY_TEXT_PAD_Y  1.0
#define LAY_LINE_H      2.0
#define LAY_ASPECT      1.5     /* a region grows this much wider than tall */

typedef struct { u32 c, a, b; f64 w; b32 directed; } LEdge;

typedef struct {
    Index *ix;
    LEdge *ledges; u32 ledge_count;
    u32   *first;       /* per node: its first lifted edge (ledge_count if none) */
    u32   *local;       /* per node: its position among its siblings */
} Layout;

internal int cmp_ledge(void const *x, void const *y) {
    LEdge const *a = (LEdge const*)x, *b = (LEdge const*)y;
    if (a->c != b->c) return (a->c > b->c) - (a->c < b->c);
    if (a->a != b->a) return (a->a > b->a) - (a->a < b->a);
    return (a->b > b->b) - (a->b < b->b);
}

internal void lay_leaf(Node *n) {
    u32 lines = (n->line0 && n->line1 >= n->line0) ? n->line1 - n->line0 + 1 : 0;
    n->head = 0;
    if (!lines) { n->w = 30; n->h = 12; n->ncol = 0; n->colw = 0; return; }
    u32 colw = Clamp(20, n->cols ? n->cols : 80, 100);
    u32 best = 1;
    f64 best_score = 1e300;
    for (u32 k = 1; k <= 64; k++) {
        u32 rows = (lines + k - 1) / k;
        if (k > 1 && rows < 25) break;              /* short columns read badly */
        f64 w = k * colw + (k - 1) * LAY_COL_GAP, h = rows * LAY_LINE_H;
        f64 score = fabs(log(w / (h * 1.3)));
        if (score < best_score) { best_score = score; best = k; }
    }
    u32 rows = (lines + best - 1) / best;
    n->ncol = best;
    n->colw = colw;
    n->w = best * colw + (best - 1) * LAY_COL_GAP + 2 * LAY_TEXT_PAD_X;
    n->h = rows * LAY_LINE_H + 2 * LAY_TEXT_PAD_Y;
}

typedef struct { f64 x, y, w, h; } Rect;

internal void lay_pack(Layout *L, u32 at) {
    Index *ix = L->ix;
    Node  *c  = &ix->nodes[at];
    u32    n  = c->child_count;
    ArenaTemp scratch = ScratchGet(0, 0);
    u32  *kids = PushArrayNoZero(scratch.arena, u32, n);
    Rect *r    = PushArray(scratch.arena, Rect, n);
    f64   area = 0;
    {
        u32 k = 0;
        for (u32 ch = c->first_child; ch != NODE_NONE; ch = ix->nodes[ch].next_sibling, k++) {
            kids[k] = ch;
            L->local[ch] = k;
            r[k].w = ix->nodes[ch].w; r[k].h = ix->nodes[ch].h;
            area += r[k].w * r[k].h;
        }
    }
    f64 gap = Max(2.0, 0.03 * sqrt(area));

    if (n == 1) {
        r[0].x = r[0].y = 0;
    } else if (n <= LAY_DENSE_MAX) {
        f64 *W    = PushArray(scratch.arena, f64, (usize)n * n);
        f64 *inw  = PushArray(scratch.arena, f64, n);
        f64 *conn = PushArray(scratch.arena, f64, n);
        u8  *done = PushArray(scratch.arena, u8, n);
        u32 *seq  = PushArrayNoZero(scratch.arena, u32, n);
        for (u32 e = L->first[at]; e < L->ledge_count && L->ledges[e].c == at; e++) {
            u32 a = L->local[L->ledges[e].a], b = L->local[L->ledges[e].b];
            W[(usize)a * n + b] += L->ledges[e].w;
            W[(usize)b * n + a] += L->ledges[e].w;
            if (L->ledges[e].directed) inw[b] += L->ledges[e].w;
        }
        for (u32 step = 0; step < n; step++) {
            u32 i = NODE_NONE;
            for (u32 k = 0; k < n; k++) {
                if (done[k]) continue;
                if (i == NODE_NONE) { i = k; continue; }
                f64 ak = r[k].w * r[k].h, ai = r[i].w * r[i].h;
                if (conn[k] != conn[i]) { if (conn[k] > conn[i]) i = k; }
                else if (inw[k] != inw[i]) { if (inw[k] > inw[i]) i = k; }
                else if (ak > ai) i = k;
            }
            if (step == 0) {
                r[i].x = -r[i].w / 2; r[i].y = -r[i].h / 2;
            } else {
                f64 sumw = 0;
                for (u32 s = 0; s < step; s++) sumw += W[(usize)i * n + seq[s]];
                f64 best = 1e300, bx = 0, by = 0;
                /* the box around what is placed: growing it costs */
                f64 ox0 = 1e300, oy0 = 1e300, ox1 = -1e300, oy1 = -1e300;
                for (u32 z = 0; z < step; z++) {
                    Rect *o = &r[seq[z]];
                    ox0 = Min(ox0, o->x); oy0 = Min(oy0, o->y);
                    ox1 = Max(ox1, o->x + o->w); oy1 = Max(oy1, o->y + o->h);
                }
                f64 extent = Max(ox1 - ox0, LAY_ASPECT * (oy1 - oy0));
                for (u32 s = 0; s < step; s++) {
                    Rect *p = &r[seq[s]];
                    f64 xs[12], ys[12];
                    f64 right = p->x + p->w + gap, left = p->x - gap - r[i].w;
                    f64 below = p->y + p->h + gap, above = p->y - gap - r[i].h;
                    f64 ay[3] = { p->y, p->y + p->h - r[i].h, p->y + (p->h - r[i].h) / 2 };
                    f64 ax[3] = { p->x, p->x + p->w - r[i].w, p->x + (p->w - r[i].w) / 2 };
                    for (u32 q = 0; q < 3; q++) {
                        xs[q]     = right;  ys[q]     = ay[q];
                        xs[3 + q] = left;   ys[3 + q] = ay[q];
                        xs[6 + q] = ax[q];  ys[6 + q] = below;
                        xs[9 + q] = ax[q];  ys[9 + q] = above;
                    }
                    for (u32 q = 0; q < 12; q++) {
                        f64 x = xs[q], y = ys[q];
                        f64 cx = x + r[i].w / 2, cy = y + r[i].h / 2;
                        f64 nx0 = Min(ox0, x), ny0 = Min(oy0, y), nx1 = Max(ox1, x + r[i].w), ny1 = Max(oy1, y + r[i].h);
                        f64 grow = Max(nx1 - nx0, LAY_ASPECT * (ny1 - ny0)) - extent;
                        f64 cost = grow + 0.2 * sqrt(cx * cx + LAY_ASPECT * LAY_ASPECT * cy * cy);
                        if (cost >= best) continue;
                        if (sumw > 0) {
                            /* distance to what it is connected to: between the boxes' edges, and a little between centres */
                            f64 att = 0;
                            for (u32 z = 0; z < step; z++) {
                                f64 w = W[(usize)i * n + seq[z]];
                                if (w == 0) continue;
                                Rect *o = &r[seq[z]];
                                f64 gx = Max(0.0, Max(o->x - (x + r[i].w), x - (o->x + o->w)));
                                f64 gy = Max(0.0, Max(o->y - (y + r[i].h), y - (o->y + o->h)));
                                f64 dx = cx - (o->x + o->w / 2), dy = cy - (o->y + o->h / 2);
                                att += w * (sqrt(gx * gx + gy * gy) + 0.2 * sqrt(dx * dx + dy * dy));
                            }
                            cost += att / sumw;
                            if (cost >= best) continue;
                        }
                        b32 free_spot = b_true;
                        f64 eps = gap - 1e-6;
                        for (u32 z = 0; z < step && free_spot; z++) {
                            Rect *o = &r[seq[z]];
                            if (x < o->x + o->w + eps && o->x < x + r[i].w + eps &&
                                y < o->y + o->h + eps && o->y < y + r[i].h + eps) free_spot = b_false;
                        }
                        if (!free_spot) continue;
                        best = cost; bx = x; by = y;
                    }
                }
                r[i].x = bx; r[i].y = by;
            }
            done[i] = 1;
            seq[step] = i;
            for (u32 k = 0; k < n; k++) if (!done[k]) conn[k] += W[(usize)i * n + k];
        }
    } else {
        /* too many to weigh every pair: rows, in id order */
        f64 row_w = sqrt(area * 1.6), x = 0, y = 0, row_h = 0;
        for (u32 k = 0; k < n; k++) {
            if (x > 0 && x + r[k].w > row_w) { x = 0; y += row_h + gap; row_h = 0; }
            r[k].x = x; r[k].y = y;
            x += r[k].w + gap;
            row_h = Max(row_h, r[k].h);
        }
    }

    f64 x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (u32 k = 0; k < n; k++) {
        x0 = Min(x0, r[k].x); y0 = Min(y0, r[k].y);
        x1 = Max(x1, r[k].x + r[k].w); y1 = Max(y1, r[k].y + r[k].h);
    }
    c->head = Max(4.0, 1.6 * gap);
    c->w = (x1 - x0) + 2 * gap;
    c->h = (y1 - y0) + 2 * gap + c->head;
    c->ncol = c->colw = 0;
    for (u32 k = 0; k < n; k++) {
        /* relative to the container for now */
        ix->nodes[kids[k]].x = r[k].x - x0 + gap;
        ix->nodes[kids[k]].y = r[k].y - y0 + gap + c->head;
    }
    ScratchRelease(scratch);
}

internal f64 type_weight(String8 type) {
    if (Str8Match(type, Str8Lit("call")))     return 1.0;
    if (Str8Match(type, Str8Lit("import")))  return 1.0;
    if (Str8Match(type, Str8Lit("use")))      return 0.6;
    if (Str8Match(type, Str8Lit("cochange"))) return 0.4;
    return 0.5;
}

void Lay_Run(Index *ix) {
    if (!ix->node_count) return;
    ArenaTemp scratch = ScratchGet(0, 0);
    Layout L = {0};
    L.ix = ix;
    L.local  = PushArray(scratch.arena, u32, ix->node_count);
    L.first  = PushArrayNoZero(scratch.arena, u32, ix->node_count);
    L.ledges = PushArrayNoZero(scratch.arena, LEdge, ix->edge_count + 1);

    /* lift each edge to the container where its two ends part ways */
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        u32 x = e->src, y = e->dst, px = NODE_NONE, py = NODE_NONE;
        while (ix->nodes[x].depth > ix->nodes[y].depth) { px = x; x = ix->nodes[x].parent; }
        while (ix->nodes[y].depth > ix->nodes[x].depth) { py = y; y = ix->nodes[y].parent; }
        while (x != y) { px = x; x = ix->nodes[x].parent; py = y; y = ix->nodes[y].parent; }
        if (px == NODE_NONE || py == NODE_NONE) continue;       /* one contains the other */
        LEdge *le = &L.ledges[L.ledge_count++];
        le->c = x; le->a = px; le->b = py;
        le->w = type_weight(e->type) * (1.0 + log2((f64)Max(e->count, 1u)));
        le->directed = !Str8Match(e->type, Str8Lit("cochange"));
    }
    qsort(L.ledges, L.ledge_count, sizeof(LEdge), cmp_ledge);
    for (u32 i = 0; i < ix->node_count; i++) L.first[i] = L.ledge_count;
    for (u32 i = L.ledge_count; i-- > 0;) L.first[L.ledges[i].c] = i;

    /* sizes, children before parents */
    u32 *order = Idx_PreOrder(ix, scratch.arena);
    for (u32 k = ix->node_count; k-- > 0;) {
        Node *n = &ix->nodes[order[k]];
        n->has_box = b_true;
        if (n->child_count) lay_pack(&L, order[k]);
        else lay_leaf(n);
    }
    /* positions, parents before children */
    ix->nodes[ix->root].x = ix->nodes[ix->root].y = 0;
    for (u32 k = 1; k < ix->node_count; k++) {
        Node *n = &ix->nodes[order[k]];
        n->x += ix->nodes[n->parent].x;
        n->y += ix->nodes[n->parent].y;
    }
    ScratchRelease(scratch);
}
