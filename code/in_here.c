/*
 * Linked into a program that has both parts, lopan's and this one: what is asked of a folder of code is then answered in it,
 * by a call. That is the page, as a browser starts no program (wasm/build.sh), and a window for tests (`just one`).
 */
#include "code.h"

extern CodeByCall const *Code_InHere;

__attribute__((constructor)) static void answers_in_here(void) {
    Code_InHere = &Code_ByCall;
}
