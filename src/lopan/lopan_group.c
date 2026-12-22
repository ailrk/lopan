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

internal int cmp_gedge(void const *x, void const *y, void *ctx) {
    (void)ctx;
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

/* each edge, at the container where its two ends part ways, between the two children of it they are under */
internal GEdge *lifted_edges(Index *ix, Arena *arena, u32 *count) {
    GEdge *edges = PushArrayNoZero(arena, GEdge, ix->edge_count + 1);
    u32 n = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        u32 px, py, x = Idx_PartWays(ix, e->src, e->dst, &px, &py);
        if (px == NODE_NONE || py == NODE_NONE) {
            continue; /* one holds the other */
        }
        f32 w = Idx_IsLayer(ix, e->type) ? 0 : edge_weight(e->type);
        if (w <= 0) {
            continue;
        }
        GEdge *g = &edges[n++];
        g->c = x;
        g->a = px;
        g->b = py;
        g->w = w * (1.0f + log2f((f32)Max(e->count, 1u)));
    }
    if (n > 1) {
        Sort(edges, n, sizeof(GEdge), cmp_gedge, 0);
    }
    *count = n;
    return edges;
}

/* one container's children, and the parts they fall into */
typedef struct {
    u32 n;
    u32 *kids;  /* the children taking part (not loose text) */
    f32 *W;     /* how strongly each pair is tied: tie(P, i, k) */
    u8 *hub;    /* tied to nearly everything: in no part */
    u32 *label; /* the part each is in, by the number of a member */
    u32 *size;  /* how many each part has */
} Parts;

internal f32 tie(Parts *P, u32 i, u32 k) {
    return P->W[(usize)i * P->n + k];
}

/* the children of c to group: those with a name (loose text stays loose),
 * numbered in local; false if c was grouped already */
internal b32 parts_children(Index *ix, Arena *arena, u32 at, u32 *local, Parts *P) {
    Node *c = &ix->nodes[at];
    P->n = 0;
    P->kids = PushArrayNoZero(arena, u32, c->child_count);
    b32 grouped = b_false;
    for (u32 k = c->first_child; k != NODE_NONE; k = ix->nodes[k].next_sibling) {
        local[k] = NODE_NONE;
        if (Str8Match(ix->nodes[k].kind, Str8Lit("group"))) {
            grouped = b_true;
        }
        if (Str8Match(ix->nodes[k].kind, Str8Lit("text")) || !ix->nodes[k].name.size) {
            continue;
        }
        local[k] = P->n;
        P->kids[P->n++] = k;
    }
    return !grouped;
}

/* the ties between the children, from the edges lifted to c (edges[first ..]) */
internal void parts_weigh(Parts *P, Arena *arena, GEdge *edges, u32 first, u32 edge_count, u32 at, u32 *local) {
    u32 n = P->n;
    P->W = PushArray(arena, f32, (usize)n * n);
    for (u32 e = first; e < edge_count && edges[e].c == at; e++) {
        u32 a = local[edges[e].a], b = local[edges[e].b];
        if (a == NODE_NONE || b == NODE_NONE || a == b) {
            continue;
        }
        P->W[(usize)a * n + b] += edges[e].w;
        P->W[(usize)b * n + a] += edges[e].w;
    }
}

/* what nearly everything is tied to belongs to no part (it would pull all into one); each starts in a part of its own */
internal void parts_hubs(Parts *P, Arena *arena) {
    u32 n = P->n;
    P->hub = PushArray(arena, u8, n);
    P->label = PushArrayNoZero(arena, u32, n);
    for (u32 i = 0; i < n; i++) {
        u32 ties = 0;
        for (u32 k = 0; k < n; k++) {
            if (tie(P, i, k) > 0) {
                ties++;
            }
        }
        P->hub[i] = n >= 10 && ties * 10 > (n - 1) * 4;
        P->label[i] = i;
    }
}

/* each takes, again and again, the part most of its ties are in, until
 * nothing changes (what is tied to nothing keeps to itself) */
internal void parts_spread(Parts *P, Arena *arena) {
    u32 n = P->n;
    f32 *score = PushArray(arena, f32, n);
    for (u32 round = 0; round < 30; round++) {
        b32 changed = b_false;
        for (u32 i = 0; i < n; i++) {
            if (P->hub[i]) {
                continue;
            }
            for (u32 k = 0; k < n; k++) {
                score[k] = 0;
            }
            for (u32 k = 0; k < n; k++) {
                if (!P->hub[k] && tie(P, i, k) > 0) {
                    score[P->label[k]] += tie(P, i, k);
                }
            }
            u32 best = P->label[i];
            f32 best_score = score[best] > 0 ? score[best] : -1;
            for (u32 k = 0; k < n; k++) {
                if (score[k] > 0 && score[k] > best_score + 1e-6f) {
                    best = k;
                    best_score = score[k];
                }
            }
            if (best != P->label[i]) {
                P->label[i] = best;
                changed = b_true;
            }
        }
        if (!changed) {
            break;
        }
    }
}

internal b32 in_part(Parts *P, u32 i, u32 part) {
    return !P->hub[i] && P->label[i] == part;
}

/* the member of a part most tied to the others in it: the part is named after it */
internal u32 part_centre(Parts *P, u32 part) {
    u32 centre = NODE_NONE;
    f32 centre_w = -1;
    for (u32 i = 0; i < P->n; i++) {
        if (!in_part(P, i, part)) {
            continue;
        }
        f32 w = 0;
        for (u32 j = 0; j < P->n; j++) {
            if (in_part(P, j, part)) {
                w += tie(P, i, j);
            }
        }
        if (w > centre_w) {
            centre = i;
            centre_w = w;
        }
    }
    return centre;
}

/* each member of a part: a `group` attribute with the part's name */
internal void part_write(Index *ix, Parts *P, u32 part, Out *o) {
    String8 name = ix->nodes[P->kids[part_centre(P, part)]].name;
    for (u32 i = 0; i < P->n; i++) {
        if (!in_part(P, i, part)) {
            continue;
        }
        OutStr(o, Str8Lit("a\t"));
        OutField(o, ix->nodes[P->kids[i]].id);
        OutStr(o, Str8Lit("\tgroup\t"));
        OutField(o, name);
        OutStr(o, Str8Lit("\n"));
    }
}

/* Parts of three or more, written; at least two of them, covering three in
 * ten of the children, or it is no division. How many were written. */
internal u32 parts_write(Index *ix, Parts *P, Arena *arena, Out *o) {
    u32 n = P->n;
    P->size = PushArray(arena, u32, n);
    for (u32 i = 0; i < n; i++) {
        if (!P->hub[i]) {
            P->size[P->label[i]]++;
        }
    }
    u32 parts = 0, covered = 0;
    for (u32 k = 0; k < n; k++) {
        if (P->size[k] >= 3) {
            parts++;
            covered += P->size[k];
        }
    }
    if (parts < 2 || covered * 10 < n * 3) {
        return 0;
    }
    u32 made = 0;
    for (u32 k = 0; k < n; k++) {
        if (P->size[k] >= 3) {
            part_write(ix, P, k, o);
            made++;
        }
    }
    return made;
}

u32 Group_Auto(Index *ix, u32 min_children, Out *o) {
    if (!ix->node_count) {
        return 0;
    }
    if (min_children < 6) {
        min_children = 6;
    }
    Arena *arena = ArenaAlloc(GB(8));
    u32 edge_count;
    GEdge *edges = lifted_edges(ix, arena, &edge_count);
    u32 *local = PushArrayNoZero(arena, u32, ix->node_count);

    u32 made = 0;
    for (u32 at = 0, e0 = 0; at < ix->node_count; at++) {
        Node *c = &ix->nodes[at];
        while (e0 < edge_count && edges[e0].c < at) {
            e0++; /* the edges lifted to this container start here */
        }
        b32 is_dir = Str8Match(c->kind, Str8Lit("dir")), is_file = Str8Match(c->kind, Str8Lit("file"));
        b32 worth_it = c->child_count >= min_children && c->child_count <= GROUP_MAX;
        if ((!is_dir && !is_file) || !worth_it) {
            continue;
        }

        ArenaTemp scratch = ArenaTempBegin(arena);
        Parts P = { 0 };
        if (parts_children(ix, arena, at, local, &P) && P.n >= min_children) {
            parts_weigh(&P, arena, edges, e0, edge_count, at, local);
            parts_hubs(&P, arena);
            parts_spread(&P, arena);
            made += parts_write(ix, &P, arena, o);
        }
        ArenaTempEnd(scratch);
    }
    ArenaRelease(arena);
    return made;
}
