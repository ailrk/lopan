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
b32 Wire_Read(Wire *w, Arena *arena, String8 *word, String8 *body); /* the next message; false: it ended, or is no message */
void Wire_Write(i32 fd, String8 word, String8 body);
u32 Wire_Fields(Arena *arena, String8 body, String8 *out, u32 max); /* a body's fields, those missing empty; how many it had */
void Wire_Put(Out *o, String8 const *fields, u32 count);            /* and written */
u32 Wire_Lines(String8 text); /* its lines, and one more: room for as many records */

#endif /* LOPAN_WIRE_H */
