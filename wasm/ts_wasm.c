/*
 * The tree-sitter frontend, inside the page. Natively lopan-ts is a
 * program of its own, started for a list of files; here its source is
 * compiled into the module as it is, with three things given other names
 * from outside:
 *
 *   main      it is called as a function (Web_RunTs)
 *   exit      it comes back to the caller instead of ending the page
 *   dlopen    grammars are linked in, and found by name
 */
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <tree_sitter/api.h>

static jmp_buf g_ts_out;
static int     g_ts_code;
static void web_ts_exit(int code) { g_ts_code = code; longjmp(g_ts_out, 1); }

/* the grammars this build has: GRAMMARS(X), written by build.sh */
#include "grammars.h"
#define DECLARE(name) const TSLanguage *tree_sitter_##name(void);
GRAMMARS(DECLARE)
typedef const TSLanguage *(*GrammarFn)(void);
static void *web_dlopen(char const *path, int mode) {
    (void)mode;
#define OPEN(name) if (strstr(path, "/" #name ".so")) return (void*)tree_sitter_##name;
    GRAMMARS(OPEN)
    return 0;
}
static void *web_dlsym(void *lib, char const *name) { (void)name; return lib; }
static char *web_dlerror(void) { return "not in this build"; }

#define main    lopan_ts_main
#define exit    web_ts_exit
#define dlopen  web_dlopen
#define dlsym   web_dlsym
#define dlerror web_dlerror
#include "../plugins/ts/lopan_ts.c"
#undef main
#undef exit

int Web_RunTs(int argc, char **argv) {
    g_ts_code = 0;
    if (setjmp(g_ts_out)) return g_ts_code;
    return lopan_ts_main(argc, argv);
}
