#include "lopan.h"

#include <math.h>
#include <stdlib.h>

/*
 * Grouping without being told: the parts of a flat directory or a long
 * file that hang together, found from the edges alone.
 *
 * For every directory and file with many children, the edges between
 * those children (an edge between two functions counts between the files
 * that hold them, and so on up) are looked at as a graph, and each child
 * takes, again and again, the group most of its neighbours are in, until
 * nothing changes. Children that nearly everything is tied to are left
 * out: they would pull all into one. What comes out is written as `group`
 * attributes (docs/format.md), which the index turns into boxes.
 *
 * A group is named after its most tied-in member. That is a guess at a
 * name, not a description; a labeller can do better, and anyone can write
 * the attributes by hand.
 */

#define GROUP_MAX 600 /* children; more are left as they are */

typedef struct {
    u32 c, a, b;
    f32 w;
} GEdge;

internal int cmp_gedge(void const *x, void const *y) {
    GEdge const *a = x, *b = y;
    if (a->c != b->c)
        return a->c < b->c ? -1 : 1;
    if (a->a != b->a)
        return a->a < b->a ? -1 : 1;
    return (a->b > b->b) - (a->b < b->b);
}

internal f32 edge_weight(String8 type) {
    if (Str8Match(type, Str8Lit("call")) || Str8Match(type, Str8Lit("import")))
        return 1.0f;
    if (Str8Match(type, Str8Lit("use")) || Str8Match(type, Str8Lit("declare")))
        return 0.6f;
    /* changed in the same commits ties a .gitignore to a makefile: true,
     * but not the kind of part this looks for */
    if (Str8Match(type, Str8Lit("cochange")))
        return 0;
    return 0.5f;
}

u32 Group_Auto(Index *ix, u32 min_children, Out *o) {
    if (!ix->node_count)
        return 0;
    if (min_children < 6)
        min_children = 6;
    Arena *arena = ArenaAlloc(GB(8));
    u32 made = 0;

    /* each edge, at the container where its two ends part ways */
    GEdge *edges = PushArrayNoZero(arena, GEdge, ix->edge_count + 1);
    u32 edge_count = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        u32 px, py, x = Idx_PartWays(ix, e->src, e->dst, &px, &py);
        if (px == NODE_NONE || py == NODE_NONE)
            continue;
        f32 w = Idx_IsLayer(ix, e->type) ? 0 : edge_weight(e->type);
        if (w <= 0)
            continue;
        GEdge *g = &edges[edge_count++];
        g->c = x;
        g->a = px;
        g->b = py;
        g->w = w * (1.0f + log2f((f32)Max(e->count, 1u)));
    }
    if (edge_count > 1)
        qsort(edges, edge_count, sizeof(GEdge), cmp_gedge);

    u32 *local = PushArrayNoZero(arena, u32, ix->node_count);
    for (u32 at = 0, e0 = 0; at < ix->node_count; at++) {
        Node *c = &ix->nodes[at];
        while (e0 < edge_count && edges[e0].c < at)
            e0++;
        b32 is_dir = Str8Match(c->kind, Str8Lit("dir")), is_file = Str8Match(c->kind, Str8Lit("file"));
        if ((!is_dir && !is_file) || c->child_count < min_children || c->child_count > GROUP_MAX)
            continue;

        ArenaTemp scratch = ArenaTempBegin(arena);
        u32 n = 0;
        u32 *kids = PushArrayNoZero(arena, u32, c->child_count);
        b32 grouped = b_false;
        for (u32 k = c->first_child; k != NODE_NONE; k = ix->nodes[k].next_sibling) {
            local[k] = NODE_NONE;
            if (Str8Match(ix->nodes[k].kind, Str8Lit("group")))
                grouped = b_true;
            if (Str8Match(ix->nodes[k].kind, Str8Lit("text")) || !ix->nodes[k].name.size)
                continue; /* loose text stays loose */
            local[k] = n;
            kids[n++] = k;
        }
        if (grouped || n < min_children) {
            ArenaTempEnd(scratch);
            continue;
        }

        f32 *W = PushArray(arena, f32, (usize)n * n);
        for (u32 e = e0; e < edge_count && edges[e].c == at; e++) {
            u32 a = local[edges[e].a], b = local[edges[e].b];
            if (a == NODE_NONE || b == NODE_NONE || a == b)
                continue;
            W[(usize)a * n + b] += edges[e].w;
            W[(usize)b * n + a] += edges[e].w;
        }
        /* what nearly everything is tied to belongs to no part */
        u8 *hub = PushArray(arena, u8, n);
        u32 *label = PushArrayNoZero(arena, u32, n);
        for (u32 i = 0; i < n; i++) {
            u32 ties = 0;
            for (u32 k = 0; k < n; k++)
                if (W[(usize)i * n + k] > 0)
                    ties++;
            hub[i] = n >= 10 && ties * 10 > (n - 1) * 4;
            label[i] = i;
        }
        f32 *score = PushArray(arena, f32, n);
        for (u32 round = 0; round < 30; round++) {
            b32 changed = b_false;
            for (u32 i = 0; i < n; i++) {
                if (hub[i])
                    continue;
                for (u32 k = 0; k < n; k++)
                    score[k] = 0;
                for (u32 k = 0; k < n; k++)
                    if (!hub[k] && W[(usize)i * n + k] > 0)
                        score[label[k]] += W[(usize)i * n + k];
                u32 best = label[i];
                f32 best_score = score[best] > 0 ? score[best] : -1;
                /* (what is tied to nothing keeps to itself) */
                for (u32 k = 0; k < n; k++)
                    if (score[k] > 0 && score[k] > best_score + 1e-6f) {
                        best = k;
                        best_score = score[k];
                    }
                if (best != label[i]) {
                    label[i] = best;
                    changed = b_true;
                }
            }
            if (!changed)
                break;
        }
        /* parts of three or more; at least two of them, or it is no division */
        u32 *size = PushArray(arena, u32, n);
        for (u32 i = 0; i < n; i++)
            if (!hub[i])
                size[label[i]]++;
        u32 parts = 0, covered = 0;
        for (u32 k = 0; k < n; k++)
            if (size[k] >= 3) {
                parts++;
                covered += size[k];
            }
        if (parts >= 2 && covered * 10 >= n * 3) {
            for (u32 k = 0; k < n; k++) {
                if (size[k] < 3)
                    continue;
                /* named after the member most tied to the others in it */
                u32 centre = NODE_NONE;
                f32 centre_w = -1;
                for (u32 i = 0; i < n; i++) {
                    if (hub[i] || label[i] != k)
                        continue;
                    f32 w = 0;
                    for (u32 j = 0; j < n; j++)
                        if (!hub[j] && label[j] == k)
                            w += W[(usize)i * n + j];
                    if (w > centre_w) {
                        centre = i;
                        centre_w = w;
                    }
                }
                String8 name = ix->nodes[kids[centre]].name;
                for (u32 i = 0; i < n; i++) {
                    if (hub[i] || label[i] != k)
                        continue;
                    OutStr(o, Str8Lit("a\t"));
                    OutField(o, ix->nodes[kids[i]].id);
                    OutStr(o, Str8Lit("\tgroup\t"));
                    OutField(o, name);
                    OutStr(o, Str8Lit("\n"));
                }
                made++;
            }
        }
        ArenaTempEnd(scratch);
    }
    ArenaRelease(arena);
    return made;
}
