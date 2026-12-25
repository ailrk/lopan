#include "lopan.h"

/*
 * A trail: the places gone through by taking one link after another, in
 * order, each with the link that led to it. The reader makes it by hand, a
 * step at a time, and can go back along it and set off another way.
 *
 * Nothing here knows the map or the window. A step is kept by its id, with
 * the ids of what it is in: whoever draws it finds the node again in each
 * new index, and where it is gone (a source that builds only what is in
 * sight drops the rest) draws what it was in.
 *
 *   steps   0 .. count-1, in the order they were gone through
 *   at      the one the reader is at. Those after it are still there
 *           (gone back from, not forgotten) until another link is taken
 */

void Trail_Clear(Trail *t) {
    if (t->arena)
        ArenaClear(t->arena);
    t->count = 0;
    t->at = 0;
    t->ring = b_false;
    t->has_back = b_false;
}

u32 Trail_Find(Trail const *t, String8 id) {
    for (u32 k = 0; k < t->count; k++)
        if (Str8Match(t->steps[k].id, id))
            return k;
    return NODE_NONE;
}

internal void trail_put(Trail *t, u32 k, String8 id, String8 within, String8 link, b32 against) {
    if (!t->arena)
        t->arena = ArenaAlloc(MB(16));
    TrailStep *s = &t->steps[k];
    s->id = Str8Copy(t->arena, id);
    s->within = Str8Copy(t->arena, within);
    s->link = Str8Copy(t->arena, link);
    s->against = against;
}

/* the steps after `at` go: another way is taken from there. A ring that
 * started in them goes with them */
internal void trail_cut(Trail *t) {
    t->count = t->at + 1;
    if (t->ring && t->ring_from >= t->count)
        t->ring = b_false;
    t->has_back = b_false;
}

/* A link taken, from the place the reader is at to another.
 *
 *   from, to   their ids, each with the ids of what it is in (nearest
 *              first, a newline between)
 *   link       its type; against: taken from its far end to its near one
 *              (to what uses the place, not to what it uses)
 *
 * With no trail yet, or the reader somewhere that is not its current step,
 * it starts here: `from` is step 0.
 *
 *   Trail_Stepped   one more step, or the next one again after going back.
 *                   Steps gone back from, that this is not, are dropped
 *   Trail_Ring      `to` is an earlier step: the reader is there now, and
 *                   every step stays. The link that closes the ring is
 *                   kept (ring_from, ring_to, ring_link); Trail_Back
 *                   returns to where it was taken
 *   Trail_Full      no room for another step: nothing changed
 */
TrailTook Trail_Take(Trail *t, String8 from, String8 from_within, String8 to, String8 to_within, String8 link,
                     b32 against) {
    b32 on_it = t->count && Str8Match(t->steps[t->at].id, from);
    if (!on_it) {
        Trail_Clear(t);
        trail_put(t, 0, from, from_within, Str8(0, 0), b_false);
        t->count = 1;
        t->at = 0;
    }

    /* the step gone back from, taken again */
    b32 next_again = t->at + 1 < t->count && Str8Match(t->steps[t->at + 1].id, to);
    if (next_again) {
        t->at++;
        t->has_back = b_false;
        return Trail_Stepped;
    }

    u32 seen = Trail_Find(t, to);
    if (seen != NODE_NONE && seen < t->at) {
        trail_cut(t);
        t->ring = b_true;
        t->ring_from = t->at;
        t->ring_to = seen;
        t->ring_link = Str8Copy(t->arena, link);
        t->ring_against = against;
        t->has_back = b_true;
        t->back_to = t->at;
        t->at = seen;
        return Trail_Ring;
    }

    if (t->at + 1 == TRAIL_MAX)
        return Trail_Full;
    trail_cut(t);
    trail_put(t, t->count, to, to_within, link, against);
    t->at = t->count;
    t->count++;
    return Trail_Stepped;
}

/* One step back: to the step before, or after a ring was closed, to where
 * its link was taken. False at the start. */
b32 Trail_Back(Trail *t) {
    if (!t->count)
        return b_false;
    if (t->has_back && t->back_to < t->count) {
        t->at = t->back_to;
        t->has_back = b_false;
        return b_true;
    }
    if (t->at == 0)
        return b_false;
    t->at--;
    return b_true;
}

/* to step k, the others kept; false if there is none */
b32 Trail_Go(Trail *t, u32 k) {
    if (k >= t->count)
        return b_false;
    t->at = k;
    t->has_back = b_false;
    return b_true;
}

/* Where a step is in the index as it is now: its own node (*gone false), or
 * with that gone, the nearest of what it was in that is still there (*gone
 * true). `find` says which node an id is, NODE_NONE for none. NONE if nothing of
 * it is left. */
u32 Trail_Where(Trail const *t, u32 k, u32 (*find)(void *ctx, String8 id), void *ctx, b32 *gone) {
    if (gone)
        *gone = b_false;
    if (k >= t->count)
        return NODE_NONE;
    TrailStep const *s = &t->steps[k];
    u32 node = find(ctx, s->id);
    if (node != NODE_NONE)
        return node;

    if (gone)
        *gone = b_true;
    String8 within = s->within;
    while (within.size) {
        String8 id = Str8Eat(&within, '\n');
        if (!id.size)
            continue;
        node = find(ctx, id);
        if (node != NODE_NONE)
            return node;
    }
    return NODE_NONE;
}
