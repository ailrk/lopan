/* Preloaded into lopan by tests/run.sh (LD_PRELOAD, Linux): the disk refuses
 * what the file $REFUSE says, a line each: `remove END` or `write END`, END the
 * end of a path (a file is written by a rename into its place). It is how a
 * set of edits is made to fail half way, and its way back too. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int refused(char const *what, char const *path) {
    char const *rules = getenv("REFUSE");
    FILE *f = rules ? fopen(rules, "r") : 0;
    if (!f)
        return 0;
    char word[16], end[256];
    int hit = 0;
    while (!hit && fscanf(f, "%15s %255s", word, end) == 2) {
        size_t n = strlen(path), m = strlen(end);
        hit = !strcmp(word, what) && n >= m && !strcmp(path + n - m, end);
    }
    fclose(f);
    if (hit)
        errno = EACCES;
    return hit;
}

int unlink(char const *path) {
    int (*real)(char const *) = (int (*)(char const *))dlsym(RTLD_NEXT, "unlink");
    return refused("remove", path) ? -1 : real(path);
}

int remove(char const *path) {
    int (*real)(char const *) = (int (*)(char const *))dlsym(RTLD_NEXT, "remove");
    return refused("remove", path) ? -1 : real(path);
}

int rename(char const *from, char const *to) {
    int (*real)(char const *, char const *) = (int (*)(char const *, char const *))dlsym(RTLD_NEXT, "rename");
    return refused("write", to) ? -1 : real(from, to);
}
