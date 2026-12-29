/*
 * Unit tests of lopan-code: a project that stays open and is told what changes.
 *
 *   just code-unit        (just test runs it too)
 *
 * Each check prints nothing when it holds; a failure says what and where,
 * and the program ends with how many failed.
 */
#define _POSIX_C_SOURCE  200809L
#define _DARWIN_C_SOURCE /* macOS: mkdtemp, which the line above would hide */
#include "code.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <signal.h>
#include <sys/stat.h>
#if !defined(_WIN32)
#include <sys/wait.h>
#endif

static int g_checks, g_failed;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        g_checks++;                                                                                                    \
        if (!(cond)) {                                                                                                 \
            g_failed++;                                                                                                \
            fprintf(stderr, "FAIL  %s:%d  %s\n", __FILE__, __LINE__, #cond);                                           \
        }                                                                                                              \
    } while (0)
static void test_metrics(void) {
    {
        u32 lines, cols;
        Scan_TextMetrics(Str8Lit("ab\xe4\xb8\xad\xe6\x96\x87\n"), &lines, &cols);
        CHECK(lines == 1 && cols == 6); /* two letters, two wide characters */
    }
}

/* ---- a project that stays open: refreshing is free until something changes ---- */

static void test_project_watch(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    String8 root = Str8C(dir);
    OS_MakeDirs(Str8PathJoin(arena, root, Str8Lit("src")));
    OS_FileWrite(Str8PathJoin(arena, root, Str8Lit("src/notes.txt")), Str8Lit("one\n"));
    Project *p = Code_Open(root, Str8(0, 0), Proj_Quiet | Proj_NoCache);
    Code_KeepRunning(p);
    CHECK(!Code_Refresh(p)); /* nothing changed */
    CHECK(!Code_Refresh(p));
    OS_FileWrite(Str8PathJoin(arena, root, Str8Lit("src/notes.txt")), Str8Lit("one\ntwo\n"));
    CHECK(Code_Refresh(p)); /* a file changed */
    OS_FileWrite(Str8PathJoin(arena, root, Str8Lit("src/more.txt")), Str8Lit("x\n"));
    CHECK(Code_Refresh(p)); /* a file came */
    OS_MakeDirs(Str8PathJoin(arena, root, Str8Lit("src/deep/er")));
    OS_FileWrite(Str8PathJoin(arena, root, Str8Lit("src/deep/er/new.txt")), Str8Lit("x\n"));
    Code_Refresh(p);
    OS_FileWrite(Str8PathJoin(arena, root, Str8Lit("src/deep/er/new.txt")), Str8Lit("y\n"));
    CHECK(Code_Refresh(p)); /* and is watched in its new directory */
    OS_FileWrite(Str8PathJoin(arena, root, Str8Lit("src/.notes.txt.swp")), Str8Lit("x"));
    CHECK(!Code_Refresh(p)); /* an editor's swap file is not a change */
    Index *ix = Idx_Make();
    Code_Index(p, ix);
    CHECK(Idx_Find(ix, Str8Lit("src/deep/er/new.txt")) != NODE_NONE);
    Idx_Release(ix);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", dir);
}

/* few files, each at the end of a long way of its own, as in Java: more directories than files. A change is seen in each */
static void test_watch_long_ways(Arena *arena) {
    enum {
        FILES = 12
    };
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    String8 root = Str8C(dir), files[FILES];
    for (u32 i = 0; i < FILES; i++) {
        String8 in = Str8F(arena, "part%u/src/main/java/org/example/shop/part%u/store/inner/most", i, i);
        OS_MakeDirs(Str8PathJoin(arena, root, in));
        files[i] = Str8PathJoin(arena, Str8PathJoin(arena, root, in), Str8Lit("notes.txt"));
        OS_FileWrite(files[i], Str8Lit("one\n"));
    }
    Project *p = Code_Open(root, Str8(0, 0), Proj_Quiet | Proj_NoCache);
    Code_KeepRunning(p);
    CHECK(!Code_Refresh(p));
    u32 seen = 0;
    for (u32 i = 0; i < FILES; i++) {
        OS_FileWrite(files[i], Str8Lit("one\ntwo\n"));
        for (u32 waits = 0; waits < 50 && !Code_Changed(p); waits++)
            nanosleep(&(struct timespec){ 0, 10000000 }, 0); /* (some systems tell of it a moment later) */
        seen += Code_Refresh(p) != 0;
        Code_Touch(p); /* (one that wasn't seen is not to be found with the next) */
        Code_Refresh(p);
        for (u32 looks = 0; looks < 5 && Code_Changed(p); looks++)
            Code_Refresh(p);
    }
    CHECK(seen == FILES);
    Code_Close(p);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", dir);
}

/* ---- what changes while lopan is still reading what changed before ---- */

/* A script stands in for git, and writes another file when it is asked for
 * the diff: a change in the middle of a refresh, every time. */
static void test_change_while_refreshing(Arena *arena) {
#ifdef _WIN32
    (void)arena; /* no sh to stand in for git */
#else
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    String8 bin = Str8F(arena, "%s/bin", dir), root = Str8F(arena, "%s/p", dir);
    String8 a = Str8PathJoin(arena, root, Str8Lit("a.txt")), b = Str8PathJoin(arena, root, Str8Lit("b.txt"));
    String8 git = Str8PathJoin(arena, bin, Str8Lit("git"));
    OS_MakeDirs(bin);
    OS_MakeDirs(root);
    OS_FileWrite(a, Str8Lit("one\n"));
    OS_FileWrite(b, Str8Lit("one\n"));
    OS_FileWrite(git, Str8F(arena,
                            "#!/bin/sh\n"
                            "case \"$*\" in\n"
                            "*--cached*) printf 'a.txt\\0b.txt\\0' ;;\n"
                            "*diff*) [ -e '%s/armed' ] && rm '%s/armed' && echo two >> '%s/p/b.txt'; true ;;\n"
                            "*) exit 1 ;;\n"
                            "esac\n",
                            dir, dir, dir));
    chmod(Str8CStr(arena, git), 0755);
    String8 path = Str8Copy(arena, OS_Env("PATH"));
    setenv("PATH", Str8CStr(arena, Str8F(arena, "%.*s:%.*s", Str8Expand(bin), Str8Expand(path))), 1);

    Project *p = Code_Open(root, Str8(0, 0), Proj_Quiet | Proj_NoCache);
    /* between the first look and the watch */
    OS_FileWrite(b, Str8Lit("one\nand\n"));
    Code_KeepRunning(p);
    for (u32 looks = 0; looks < 5 && Code_Changed(p); looks++)
        Code_Refresh(p);
    CHECK(Code_FileAsMapped(p, Str8Lit("b.txt"), OS_FileRead(arena, b)));

    /* and in the middle of a refresh */
    OS_FileWrite(Str8F(arena, "%s/armed", dir), Str8Lit("x"));
    OS_FileWrite(a, Str8Lit("one\ntwo\n"));
    for (u32 looks = 0; looks < 5 && Code_Changed(p); looks++)
        Code_Refresh(p);
    CHECK(OS_StatPath(Str8F(arena, "%s/armed", dir)).kind == OS_Kind_None); /* it was written */
    CHECK(Code_FileAsMapped(p, Str8Lit("b.txt"), OS_FileRead(arena, b)));
    CHECK(!Code_Changed(p)); /* and then it is quiet */
    Code_Close(p);

    setenv("PATH", Str8CStr(arena, path), 1);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", dir);
#endif
}

int main(void) {
    Arena *arena = ArenaAlloc(GB(1));
    test_metrics();
    test_project_watch(arena);
    test_watch_long_ways(arena);
    test_change_while_refreshing(arena);
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
