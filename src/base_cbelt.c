/* cbelt's library, built as lopan needs it: a file of a project is read whole into scratch, to be hashed, whatever its
 * size. With cbelt's own 1 GB lopan would end at a disk image of more than that (reserved only: what isn't touched
 * costs no memory). The browser has a file of its own for this: wasm/arena_wasm.c */
#define SCRATCH_RESERVE GB(8)
#include "../third_party/cbelt/cbelt.c"
