#ifndef LOPAN_PLACES_H
#define LOPAN_PLACES_H

/*
 * What the programs that draw maps could open now, for the page of a new tab (docs/remote.md, What could be opened). Each is
 * asked `places` in place of `open`, on a thread of its own, so none waits for another and the window for none.
 *
 * Only a program the reader has opened a map with, or has named in the settings, is ever started. What one says is words to be
 * shown: nothing is opened until somebody picks a row, and then by the program that said it, on this machine.
 */
#include "lopan.h"

#define PLACES_SOURCES   8    /* asked for one page */
#define PLACES_MOST      20   /* rows of each */
#define PLACES_TEXT      60   /* letters of a name, and of what is said beside it */
#define PLACES_PLACE     1000 /* bytes of a place with its arguments; a longer one is left out */
#define PLACES_WAITS_MS  2000 /* then the program is ended */
#define PLACES_LATE_MOST 3    /* late so often in a row, it isn't asked any more */

/* A program as the reader gave it (`--with`), or its name in the settings */
typedef String8 SourceName;

/* what comes of a click, so that the row can say it */
typedef enum {
    Opens_Reads,    /* it only looks */
    Opens_Starts,   /* it starts a program */
    Opens_Attaches, /* it takes hold of one that runs */
} PlaceOpens;

typedef struct {
    String8 name, says; /* says: may be empty */
    PlaceOpens opens;
    String8 place;   /* as the window keeps one (Proj_PlaceIsRemote) */
    String8 command; /* what one would type for it: to be shown */
} PlaceRow;

typedef enum {
    Places_Waited, /* no answer yet */
    Places_Came,
    Places_Late,
    Places_Never, /* it doesn't know the word, or is no source for this lopan */
} PlacesState;
typedef struct {
    SourceName with;
    PlacesState state;
    PlaceRow *rows;
    u32 count;
} PlacesGroup;

/* the rows in a source's answer, those that can't be shown or opened left out */
u32 Places_Read(SourceName with, String8 answer, Arena *arena, PlaceRow rows[PLACES_MOST]);
/* May it be started from here? A relative path was meant from another folder, and would be another program */
b32 Places_MayStart(String8 program);

/* how each program kept to it, as long as the window runs. Of one thread, as all below */
typedef struct {
    struct {
        u64 program; /* its hash */
        u32 late;    /* so many times in a row */
        b32 never;
    } v[64];
    u32 count;
} PlacesMemory;

typedef struct PlacesRun PlacesRun;
PlacesRun *Places_Start(PlacesMemory const *memory);   /* 0: there is nobody to ask */
b32 Places_Look(PlacesRun *run, PlacesMemory *memory); /* has anything come since the last look? */
b32 Places_Waiting(PlacesRun const *run);
u32 Places_Count(PlacesRun const *run);
PlacesGroup const *Places_At(PlacesRun const *run, u32 i); /* as of the last look */
/* the page goes. It waits for nobody: who is still being asked is ended when its time is over, and nobody hears its answer */
void Places_End(PlacesRun *run);

#endif /* LOPAN_PLACES_H */
