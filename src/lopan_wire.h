#ifndef LOPAN_WIRE_H
#define LOPAN_WIRE_H

/*
 * How a program that asks for a map and one that has it talk (docs/remote.md): messages over a pipe, each a word and what
 * goes with it. Both ends have it: lopan asks (lopan_remote.c), lopan-code answers.
 */
#include "lopan_index.h"

/* the most a message may say it brings: more is not one of ours, and the
 * connection ends rather than the program (a whole index of a big project is
 * a few hundred MB at most) */
#define WIRE_MAX_MESSAGE GB(1)

/* one end of the conversation: reading is buffered, writing is not */
typedef struct {
    i32 fd;
    usize at, len;
    u64 until; /* no reading waits longer than to here (OS_NowMs); 0: as long as it takes */
    u64 most;  /* no message is longer than this; 0: WIRE_MAX_MESSAGE */
    u8 buf[1 << 16];
} Wire;

b32 Wire_Waiting(Wire *w); /* is there something to read already? It does not wait */
b32 Wire_Read(Wire *w, Arena *arena, String8 *word,
              String8 *body); /* the next message; false: it ended, or is no message */
void Wire_Write(i32 fd, String8 word, String8 body);
u32 Wire_Fields(Arena *arena, String8 body, String8 *out,
                u32 max);                                /* a body's fields, those missing empty; how many it had */
void Wire_Put(Out *o, String8 const *fields, u32 count); /* and written */
/* Of a text for people from another program: does this character change how others are shown, or not show at all? Controls,
 * marks of direction, of no width */
b32 Wire_HidesOrTurns(u32 character);
u32 Wire_Letter(String8 text, usize at,
                usize *next); /* the letter that begins at text[at], and where the next one does */
/* What another program says for people: a line of so many letters at most, without those that would hide or turn what stands
 * beside it. False if it can't be shown */
b32 Wire_TextForPeople(String8 text, u32 most, Arena *arena, String8 *out);
u32 Wire_Lines(String8 text); /* its lines, and one more: room for as many records */
/* ---- how a project is opened ---- */

/* grain: how fine the map is cut: "file" (files are the places, links between
 * them), "interface" (definitions, a function drawn as its doc comment and
 * signature), "" or "def" (definitions), "block" (and blocks inside them) */
/* Proj_Quiet: say nothing on stderr (a window says it its own way) */
/* What the frontends say is kept in the user's cache (Proj_CachePath) and
 * used again for files that have not changed, so opening a second time
 * does not parse them. Proj_NoCache: neither read nor write it.
 * Proj_NoColours: keep no colours (a program that never shows code: the agent). */
enum {
    Proj_Quiet = 1,
    Proj_NoCache = 2,
    Proj_NoColours = 4
};

/* ---- questions answered in the same program ---- */

/* Where no program can be started (a browser), the one that answers is linked in and asked by a call: what it remembers is made,
 * a question goes in with its word and body, the answer's word comes back and its body is written into `o`, and at the end it
 * is over. lopan-code offers itself so (Code_ByCall) */
typedef struct {
    void *(*make)(u32 flags); /* Proj_Quiet and so on */
    String8 (*ask)(void *state, Arena *arena, String8 word, String8 body, Out *o);
    void (*over)(void *state);
} CodeByCall;

#endif /* LOPAN_WIRE_H */
