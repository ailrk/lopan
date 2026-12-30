#ifndef LOPAN_TABLE_H
#define LOPAN_TABLE_H

/*
 * The table of layers (docs/layers.md, lang/layers): what each is called, how it is drawn, and the command that makes it;
 * and how its answer goes into an index. lopan makes those that go by the index alone, lopan-code those that need the files.
 */
#include "lopan_index.h"

typedef struct {
    String8 name, drawing, line, about, low, high; /* low, high: what the two ends of a tint mean */
    String8 argv[34];
    u32 argc;
    b32 own; /* lopan's own, and not the project's: its answer can be kept */
} LayerDef;

enum {
    LAYERS_MAX = 64 /* what one table holds: those after it are left out */
};
typedef struct Layers {
    Arena *arena;
    u32 count;
    LayerDef *v COUNTED(count);
} Layers;

Layers *Table_Make(void);
void Table_Release(Layers *l);
/* a table's layers, after those there are; the first `kept` of these are not replaced by one of the same name. own: the table
 * is lopan's. exe_dir: a command without a slash is looked for there first */
void Table_Read(Layers *l, String8 text, String8 exe_dir, u32 kept, b32 own);
b32 Table_ByIndex(
    LayerDef const *d); /* one of lopan's own that reads nothing but the index: made wherever the map is */
LayerDef *Table_Find(Layers *l, String8 name);
void Table_Say(LayerDef const *d, Index *ix,
               b32 asked); /* on the root. asked: its values aren't here, but can be asked for */
void Table_Take(LayerDef const *d, Index *ix, String8 answer,
                Out *message); /* what it printed, into the index, linked */

#endif /* LOPAN_TABLE_H */
