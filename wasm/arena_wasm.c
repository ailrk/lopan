/*
 * The arenas, for the web. The sources are compiled as they are; this file
 * stands around cbelt.c and changes one thing.
 *
 * lopan reserves address space generously (ArenaAlloc(GB(64))) and lets
 * the system back only what is touched. A page in a browser has 4 GB of
 * address space in all and nothing to reserve with, so here a reservation
 * is cut down to a size a page can afford, and the arena is told its real
 * size: one that fills up stops with a message instead of writing past
 * its end.
 *
 * What is cut is still had in full, used or not: malloc takes it out of
 * the page's 4 GB. lopan holds some twenty arenas while a map is up and
 * takes half a dozen more for a layer or a refresh, so the cut is what
 * decides whether a page gets through its day: at a 32nd they came to
 * 2.4 GB at rest, and a layer asked for after a zoom found none left.
 *
 * Arenas made while a frontend runs in-process (os_wasm.c) are noted, so
 * they can be given back when it returns: natively they go with the
 * process.
 */
#include "../src/base_types.h"
#include "../src/os.h"

usize Web_ArenaCap(usize cap) {
    if (cap <= MB(64))
        return cap;
    usize cut = cap / 128;
    if (cut < MB(32))
        cut = MB(32);
    if (cut > MB(384))
        cut = MB(384);
    return cut;
}

/* the scratch arenas are made inside cbelt.c, past the cut below:
 * their reservation is given here (8 GB is not a size a page has) */
#define SCRATCH_RESERVE MB(256)
/* the cut is made here: cbelt's own would cut a second time */
#define ARENA_CUT(cap) (cap)
#define ArenaAlloc   ArenaAlloc_asked
#define ArenaRelease ArenaRelease_asked
#include "../third_party/cbelt/cbelt.c"
#undef ArenaAlloc
#undef ArenaRelease

static Arena *g_noted[256];
static u32    g_noted_count;
static b32    g_noting;

Arena *ArenaAlloc(usize cap) {
    Arena *a = ArenaAlloc_asked(Web_ArenaCap(cap));
    if (g_noting && g_noted_count < 256) g_noted[g_noted_count++] = a;
    return a;
}

void ArenaRelease(Arena *arena) {
    for (u32 i = 0; i < g_noted_count; i++) if (g_noted[i] == arena) { g_noted[i] = g_noted[--g_noted_count]; break; }
    ArenaRelease_asked(arena);
}

void Web_ArenaNote(b32 on) { g_noting = on; if (on) g_noted_count = 0; }

void Web_ArenaReleaseNoted(void) {
    g_noting = b_false;
    while (g_noted_count) ArenaRelease_asked(g_noted[--g_noted_count]);
}
