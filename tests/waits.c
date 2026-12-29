/* waits.c: how a program waits for another's words (OS_ReadWithin), on any system: as long as it was told and no longer, an
 * answer is seen when it comes, the end too, and what came is all there. The other is this program again: as `lopan serve`
 * does, it waits for its input with a limit. It answers `N;` after N milliseconds with a dot, and ends N after `N!`. */
#include <stdio.h>
#include <string.h>

#include "os.h"

internal u32 bad;

internal void check(char const *what, b32 ok, u64 took) {
    printf("%s  waiting: %s (%llu ms)\n", ok ? "ok  " : "FAIL", what, (unsigned long long)took);
    bad += !ok;
}

internal int answers(void) {
    for (u32 n = 0;;) {
        u8 c;
        while (!OS_ReadWithin(OS_STDIN, 60 * 60 * 1000))
            ;
        if (OS_ReadSome(OS_STDIN, &c, 1) != 1)
            return 7;
        if (c != ';' && c != '!') {
            n = n * 10 + (c - '0');
            continue;
        }
        if (n)
            OS_ReadWithin(OS_STDIN, n); /* (nothing comes: so it is a pause) */
        if (c == '!')
            return 8;
        OS_WriteAll(OS_STDOUT, Str8Lit("."));
        n = 0;
    }
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "answers"))
        return answers();
    setvbuf(stdout, 0, _IONBF, 0);
    Arena *arena = ArenaAlloc(MB(64));
    String8 self[2] = { OS_ExePath(arena), Str8Lit("answers") };
    OS_Proc p = OS_ProcStart(self, 2, Str8(0, 0), b_false);
    if (!p.pid) {
        printf("FAIL  waiting: %.*s could not be started\n", Str8Expand(self[0]));
        return 1;
    }
    u8 got[16];
    /* the first answer, however long the program takes to start */
    OS_WriteAll(p.in, Str8Lit("0;"));
    b32 came = OS_ReadWithin(p.out, 30000) && OS_ReadSome(p.out, got, sizeof(got)) == 1;

    u64 t = OS_NowMs();
    b32 none = !OS_ReadWithin(p.out, 300);
    u64 took = OS_NowMs() - t;
    check("nothing comes: as long as it was told", came && none && took >= 280 && took < 2000, took);
    t = OS_NowMs();
    none = !OS_ReadWithin(p.out, 0);
    took = OS_NowMs() - t;
    check("with no time at all it only looks", none && took < 200, took);

    OS_WriteAll(p.in, Str8Lit("300;"));
    t = OS_NowMs();
    came = OS_ReadWithin(p.out, 30000);
    took = OS_NowMs() - t;
    check("an answer is seen when it comes", came && took >= 250 && took < 2000, took);
    check("and is still there to be read", OS_ReadSome(p.out, got, sizeof(got)) == 1 && got[0] == '.', 0);

    /* the time is up again and again just as an answer comes: none is lost, and none is there twice */
    u32 dots = 0;
    t = OS_NowMs();
    for (u32 i = 0; i < 400; i++) {
        OS_WriteAll(p.in, Str8Lit("5;"));
        while (!OS_ReadWithin(p.out, i % 7))
            ;
        dots += OS_ReadSome(p.out, got, sizeof(got)) == 1;
    }
    none = !OS_ReadWithin(p.out, 50);
    check("no answer is lost where the time is just up", dots == 400 && none, OS_NowMs() - t);

    t = OS_NowMs();
    for (u32 i = 0; i < 200; i++) {
        OS_WriteAll(p.in, Str8Lit("0;"));
        came = OS_ReadWithin(p.out, 30000) && OS_ReadSome(p.out, got, sizeof(got)) == 1 && came;
    }
    took = OS_NowMs() - t;
    check("200 questions and answers", came && took < 10000, took);

    /* (it has just waited in vain: that must not hold up the closing) */
    OS_ReadWithin(p.out, 20);
    t = OS_NowMs();
    i32 code = OS_ProcStop(&p);
    took = OS_NowMs() - t;
    check("it ends when its input is closed", code == 7 && took < OS_STOP_MS, took);

    p = OS_ProcStart(self, 2, Str8(0, 0), b_false);
    OS_WriteAll(p.in, Str8Lit("0;"));
    came = OS_ReadWithin(p.out, 30000) && OS_ReadSome(p.out, got, sizeof(got)) == 1;
    OS_WriteAll(p.in, Str8Lit("300!"));
    t = OS_NowMs();
    came = came && OS_ReadWithin(p.out, 30000);
    took = OS_NowMs() - t;
    check("the other's end is seen while it waits",
          came && OS_ReadSome(p.out, got, sizeof(got)) <= 0 && took >= 250 && took < 2000, took);
    check("and it ended by itself", OS_ProcStop(&p) == 8, 0);
    return bad != 0;
}
