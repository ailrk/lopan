#include "lopan_ring.h"
#include "base_sort.h"

#include <math.h>

#define RING_GAP       0.012 /* between two of the outermost boxes */
#define RING_GAPS      0.15  /* ... and all of these together take no more of the turn */
#define RING_LEAST     0.15  /* a file has at least so much of what one has on average: the smallest are still seen */
#define RING_BAR_FILL  0.86  /* of its place a bar takes so much: the next stands apart */
#define RING_LOOKED_AT 20000 /* so many nodes, to find how large a bar can be */
#define RING_BAND_W    19.0f /* how thick a band is from the second on, if there is room for all */

typedef f64 Weight; /* how much of the turn a piece asks for, against the others */

internal f64 area_of(Node const *n) {
    return Max(0.0, n->w) * Max(0.0, n->h);
}

internal int cmp_f64(void const *a, void const *b, void *ctx) {
    (void)ctx;
    f64 x = *(f64 const *)a, y = *(f64 const *)b;
    return (x > y) - (x < y);
}

/* Is it a band, a piece of its own, or a bar? A directory is a band and a file a piece, if the map has these. Of
 * anything else: what holds things that hold things is a band, and what is outside all pieces is one itself */
internal RingPart part_of(Node const *n, u32 height, RingPart around) {
    if (around == Ring_File || around == Ring_Bar)
        return Ring_Bar;
    if (n->kind_id == Kind_File)
        return Ring_File;
    if (n->kind_id == Kind_Dir || n->kind_id == Kind_Group)
        return Ring_Band;
    return height >= 2 ? Ring_Band : Ring_File;
}

/* The size that makes a bar as long as they get: all but the largest are smaller, so that one giant doesn't press the rest
 * flat. Of very many some are looked at, evenly over all */
internal f64 longest_bar(Arena *arena, Index *ix, RingPiece const *pieces) {
    u32 every = ix->node_count / RING_LOOKED_AT + 1, n = 0;
    f64 *areas = PushArrayNoZero(arena, f64, ix->node_count / every + 2);
    for (u32 i = 0; i < ix->node_count; i += every)
        if (pieces[i].part == Ring_Bar && !pieces[i].blank)
            areas[n++] = area_of(&ix->nodes[i]);
    if (!n)
        return 0;
    Sort(areas, n, sizeof(*areas), cmp_f64, 0);
    return areas[(u32)((n - 1) * 0.98)];
}

/* the children of a band around its part of the turn: its own files first, then what holds more */
internal void lay_in_band(Index *ix, RingPiece *pieces, Weight const *weights, u32 band, f64 unit, f64 gap) {
    Angle at = pieces[band].a0;
    b32 any = b_false;
    for (u32 pass = Ring_File; pass >= Ring_Band; pass--) {
        for (u32 c = ix->nodes[band].first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling) {
            if (pieces[c].part != pass)
                continue;
            pieces[c].a0 = at;
            pieces[c].a1 = at = at + weights[c] * unit;
            any = b_true;
            if (pass == Ring_Band)
                at += gap;
        }
        if (any && pass == Ring_File)
            at += gap;
    }
}

/* what is in a piece or a bar, side by side over it, by size */
internal void lay_in_file(Index *ix, RingPiece *pieces, u32 around, f64 longest) {
    f64 all = 0;
    for (u32 c = ix->nodes[around].first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling)
        all += area_of(&ix->nodes[c]);
    Angle at = pieces[around].a0, room = pieces[around].a1 - at;
    for (u32 c = ix->nodes[around].first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling) {
        f64 size = area_of(&ix->nodes[c]),
            span = all > 0 ? room * size / all : 0; /* (without a size it is there, and nothing of it seen) */
        pieces[c].a0 = at;
        pieces[c].a1 = at + span * RING_BAR_FILL;
        pieces[c].r0 = RING_BARS;
        pieces[c].r1 = RING_BARS + (f32)sqrt(longest > 0 ? Min(1.0, size / longest) : 0) * (RING_TIPS - RING_BARS);
        at += span;
    }
}

Ring Ring_Lay(Arena *arena, Index *ix) {
    u32 count = ix->node_count;
    Ring ring = { 0 };
    MakeCounted(arena, ring.pieces, ring.count, count);
    RingPiece *pieces = ring.pieces;
    for (u32 i = 0; i < count; i++)
        pieces[i].blank = b_true;
    if (ix->root == NODE_NONE || !count)
        return ring;

    ArenaTemp scratch = ScratchGet(&arena, 1);
    u32 *order = Idx_PreOrder(ix, scratch.arena); /* what holds others first */
    u32 *heights = PushArray(scratch.arena, u32, count + 1);
    for (u32 k = count; k-- > 0;) {
        u32 up = order[k] == NODE_NONE ? NODE_NONE : ix->nodes[order[k]].parent;
        if (up != NODE_NONE)
            heights[up] = Max(heights[up], heights[order[k]] + 1);
    }

    u32 *levels = PushArray(scratch.arena, u32, count + 1); /* how many bands it is in, with its own */
    u32 deepest = 1, files = 0;
    b32 any_bar = b_false;
    f64 all = 0;
    for (u32 k = 0; k < count; k++) {
        u32 i = order[k];
        if (i == NODE_NONE)
            continue;
        Node *n = &ix->nodes[i];
        RingPiece *p = &pieces[i];
        p->blank = n->kind_id == Kind_Text && !n->name.size && n->first_child == NODE_NONE;
        if (n->parent == NODE_NONE)
            continue; /* the root */
        p->part = (u8)part_of(n, heights[i], pieces[n->parent].part);
        levels[i] = levels[n->parent] + (p->part == Ring_Band);
        deepest = Max(deepest, levels[i]);
        any_bar = any_bar || (p->part == Ring_Bar && !p->blank);
        if (p->part == Ring_File) {
            files++;
            all += area_of(n);
        }
    }

    /* what each asks for: a piece by its size, a band by what is in it */
    Weight *weights = PushArray(scratch.arena, Weight, count + 1), total = 0;
    f64 least = files ? all / files * RING_LEAST : 0;
    if (least <= 0)
        least = 1;
    for (u32 k = count; k-- > 0;) {
        u32 i = order[k];
        if (i == NODE_NONE || pieces[i].part == Ring_Bar)
            continue;
        if (pieces[i].part == Ring_File || (pieces[i].part == Ring_Band && weights[i] <= 0))
            weights[i] = Max(least, area_of(&ix->nodes[i])); /* (a band with nothing in it is one, too) */
        if (ix->nodes[i].parent != NODE_NONE)
            weights[ix->nodes[i].parent] += weights[i];
        else
            total = weights[i];
    }
    u32 gaps = 0;
    b32 loose = b_false;
    for (u32 c = ix->nodes[ix->root].first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling) {
        gaps += pieces[c].part == Ring_Band;
        loose = loose || pieces[c].part == Ring_File;
    }
    gaps += loose;
    f64 gap = gaps > 1 ? Min(RING_GAP, RING_TURN * RING_GAPS / gaps) : 0;
    f64 unit = total > 0 ? (RING_TURN - gap * gaps) / total : 0;

    /* where each is, from the outermost box in */
    f64 longest = longest_bar(scratch.arena, ix, pieces);
    f32 band_w = Min(RING_BAND_W, (RING_FILES - RING_BAND2) / (f32)Max(1u, deepest - 1));
    pieces[ix->root].a1 = RING_TURN;
    pieces[ix->root].r1 = RING_EDGE;
    for (u32 k = 0; k < count; k++) {
        u32 i = order[k];
        if (i == NODE_NONE)
            continue;
        RingPiece *p = &pieces[i];
        if (p->part == Ring_Band) {
            p->r0 = levels[i] == 1 ? RING_BANDS : RING_BAND2 + (levels[i] - 2) * band_w;
            p->r1 = levels[i] == 1 ? RING_BAND2 : p->r0 + band_w;
        } else if (p->part == Ring_File) {
            p->r0 = RING_FILES;
            p->r1 = any_bar ? RING_BARS - 12 : RING_TIPS - 60; /* (with nothing outside, they are longer) */
        }
        p->tall = p->r1;
        if (p->part == Ring_Whole || p->part == Ring_Band)
            lay_in_band(ix, pieces, weights, i, unit, p->part == Ring_Whole ? gap : 0);
        else
            lay_in_file(ix, pieces, i, longest);
    }
    for (u32 k = count; k-- > 0;) {
        u32 i = order[k], up = i == NODE_NONE ? NODE_NONE : ix->nodes[i].parent;
        if (up != NODE_NONE && !pieces[i].blank)
            pieces[up].tall = Max(pieces[up].tall, pieces[i].tall);
    }
    ScratchRelease(scratch);
    return ring;
}
