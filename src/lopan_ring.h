#ifndef LOPAN_RING_H
#define LOPAN_RING_H

/*
 * The map as a ring: the same boxes, laid around a circle instead of side by side. What holds others is innermost, a
 * band for each level; around it what they hold in the end (a file, a table); outside, as bars, what is in that. Where
 * the map says how large a thing is by its area, the ring says it by how much of the turn it takes, and a bar by its
 * length, too.
 *
 * Only where each piece is, in the ring's own measure; view_ring.c draws it. Nothing here knows what the map is of: a
 * node is a band, a piece or a bar by where it stands in the tree.
 */

#include "lopan_index.h"

typedef f64 Angle;    /* radians from the top, clockwise */
typedef f32 RingDist; /* from the ring's middle, in the measure of RING_EDGE */

#define RING_TURN  6.283185307179586
#define RING_EDGE  968.0f /* all of it, with a little air */
#define RING_LINES 462.0f /* where the lines begin and end */
#define RING_BANDS 470.0f /* the first band; within it is the disc the lines cross */
#define RING_BAND2 528.0f /* the second, and those after it, thinner */
#define RING_FILES 584.0f
#define RING_BARS  782.0f
#define RING_TIPS  960.0f /* as far as the longest bar goes */

typedef enum {
    Ring_Whole, /* the root: it is the ring */
    Ring_Band,
    Ring_File,
    Ring_Bar
} RingPart;

typedef struct {
    Angle a0, a1;
    RingDist r0, r1;
    RingDist tall; /* as far out as the tallest bar in it goes; r1 without any */
    u8 part;       /* RingPart */
    b32 blank;     /* it keeps its place and isn't drawn: text between two things, without a name */
} RingPiece;

typedef struct {
    u32 count;
    RingPiece *pieces COUNTED(count); /* as the index's nodes; those not under its root are blank */
} Ring;

/* of an index whose boxes are laid out */
Ring Ring_Lay(Arena *arena, Index *ix);

#endif
