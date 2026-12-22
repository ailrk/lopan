/*
 * The tree-sitter frontend, inside the page. Natively lopan-ts is a
 * program of its own, started for a list of files; here its source is
 * compiled into the module as it is, with two things given other names
 * from outside:
 *
 *   main      it is called as a function (Web_RunTs)
 *   exit      it comes back to the caller instead of ending the page
 *
 * Grammars are opened as they are on a desktop: dlopen of /lang/NAME.so.
 * Here those are side modules the page fetched for the project's languages
 * (and compiled while it read the files); a language it has none of is
 * not there, and lopan-ts says so as it would anywhere (exit 3: text).
 */
#include <dlfcn.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <tree_sitter/api.h>

static jmp_buf g_ts_out;
static int     g_ts_code;
static void web_ts_exit(int code) { g_ts_code = code; longjmp(g_ts_out, 1); }

/* a grammar the page could not load is not in /lang: dlopen would then go
 * looking for it on the server, and fail with an error the page can't catch */
static void *web_dlopen(const char *path, int flags) { return access(path, F_OK) == 0 ? dlopen(path, flags) : 0; }

#define main    lopan_ts_main
#define exit    web_ts_exit
#define dlopen  web_dlopen
#include "../plugins/ts/lopan_ts.c"
#undef main
#undef exit
#undef dlopen

int Web_RunTs(int argc, char **argv) {
    g_ts_code = 0;
    if (setjmp(g_ts_out)) return g_ts_code;
    return lopan_ts_main(argc, argv);
}
