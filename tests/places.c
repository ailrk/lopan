/* places.c: what could be opened (src/lopan_places.c), without a window. The programs are tests/test-source.c behind small
 * scripts, which is how each gets an answer of its own */
#define _GNU_SOURCE /* mkdtemp, setenv */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../src/lopan_places.h"

static int g_checks, g_failed;
static char g_home[] = "/tmp/lopan-places-XXXXXX";
static String8 g_here; /* the repository */

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        g_checks++;                                                                                                    \
        if (!(cond)) {                                                                                                 \
            g_failed++;                                                                                                \
            fprintf(stderr, "FAIL  %s:%d  %s\n", __FILE__, __LINE__, #cond);                                           \
        }                                                                                                              \
    } while (0)
#define CHECK_STR(a, b)                                                                                                \
    do {                                                                                                               \
        String8 a_ = (a);                                                                                              \
        char const *b_ = (b);                                                                                          \
        g_checks++;                                                                                                    \
        if (!Str8Match(a_, Str8C(b_))) {                                                                               \
            g_failed++;                                                                                                \
            fprintf(stderr, "FAIL  %s:%d  %s is \"%.*s\", not \"%s\"\n", __FILE__, __LINE__, #a, Str8Expand(a_), b_);  \
        }                                                                                                              \
    } while (0)

/* ---- an answer read ---- */

static PlaceRow g_rows[PLACES_MOST];

static u32 read_rows(Arena *arena, char const *answer) {
    MemZero(g_rows, sizeof(g_rows));
    return Places_Read(Str8Lit("mapper"), Str8C(answer), arena, g_rows);
}

static void test_rows(Arena *arena) {
    CHECK(read_rows(arena, "shop\tup for 3 h\tattaches\t1234\n"
                           "staging\t\t\t/\t--context\tmy staging\n"
                           "/bin/shop\t\tstarts\t/bin/shop\n") == 3);
    CHECK_STR(g_rows[0].name, "shop");
    CHECK_STR(g_rows[0].says, "up for 3 h");
    CHECK(g_rows[0].opens == Opens_Attaches && g_rows[1].opens == Opens_Reads && g_rows[2].opens == Opens_Starts);
    CHECK_STR(g_rows[0].place, "--with=mapper\t1234");
    CHECK_STR(g_rows[0].command, "lopan 1234 --with mapper");
    CHECK(!g_rows[1].says.size);
    CHECK_STR(g_rows[1].place, "--with=mapper\t/\t--context\tmy staging");
    CHECK_STR(g_rows[1].command, "lopan / --with mapper -- --context 'my staging'");

    CHECK(read_rows(arena, "") == 0);
    CHECK(read_rows(arena, "\n\nshop\t\t\t1\n\n") == 1);
    CHECK(read_rows(arena, "shop") == 0);           /* no place */
    CHECK(read_rows(arena, "shop\tsays\t\t") == 0); /* an empty one */
    CHECK(read_rows(arena, "\tsays\t\t1") == 0);
    CHECK(read_rows(arena, "shop\t\terases\t1") == 0); /* the row couldn't say what a click does */
    CHECK(read_rows(arena, "a\t\t\tb\\\\c") == 1);     /* escaped on the way, and as it is afterwards */
    CHECK_STR(g_rows[0].place, "--with=mapper\tb\\c");
}

/* A click leads to the program that said the row, on this machine, or nowhere */
static void test_led_astray(Arena *arena) {
    CHECK(read_rows(arena, "a\t\t\tevil.org:/x") == 0);
    CHECK(read_rows(arena, "a\t\t\tme@evil.org:") == 0);
    CHECK(read_rows(arena, "a\t\t\t:x") == 0);
    CHECK(read_rows(arena, "a\t\t\t/tmp/with:colon") == 1);
    Settings_Set("remote.b", Str8Lit("ssh evil.org"));
    CHECK(read_rows(arena, "a\t\t\tb:/x") == 0); /* no drive: a machine in the settings */
    CHECK(read_rows(arena, "a\t\t\tc:/x") == 1);
    /* even if there is such a file now: when the row is clicked it may be gone */
    CHECK(chdir(g_home) == 0);
    OS_FileWrite(Str8Lit("evil.org:x"), Str8Lit("-"));
    CHECK(read_rows(arena, "a\t\t\tevil.org:x") == 0);
    CHECK(chdir((char *)Str8CStr(arena, g_here)) == 0);

    CHECK(read_rows(arena, "a\t\t\t--with=other") == 0);
    CHECK(read_rows(arena, "a\t\t\t-x") == 0);
    CHECK(read_rows(arena, "-a\t\t\tx") == 0);
    CHECK(read_rows(arena, "\xe2\x80\x8b-a\t\t\tx") == 0); /* what isn't seen before it doesn't hide it */
    CHECK(read_rows(arena, "a\t\t\t1\t--with=other\t--with\tother") == 1);
    String8 with, host, dir;
    CHECK(Proj_PlaceIsRemote(g_rows[0].place, &with, &host, &dir));
    CHECK_STR(with, "mapper");
    CHECK(!host.size);
    CHECK_STR(dir, "1\t--with=other\t--with\tother");
}

static void test_shown(Arena *arena) {
    CHECK(read_rows(arena, "a\t\t\tx\\ty") == 0);
    CHECK(read_rows(arena, "a\t\t\tx\\ny") == 0);
    CHECK(read_rows(arena, "a\t\t\tx\t\\n--with=other") == 0);
    CHECK(read_rows(arena, "a\t\t\tx\xe2\x80\xaey") == 0); /* turned round */
    CHECK(read_rows(arena, "a\t\t\tx\ty\xe2\x80\x8b") == 0);
    CHECK(read_rows(arena, "a\x1b[31m\t\t\tx") == 0);
    CHECK(read_rows(arena, "a\xe2\x80\xae"
                           "b\tup\x1b[2J\t\tx") == 1); /* said without it, or not at all */
    CHECK_STR(g_rows[0].name, "ab");
    CHECK(!g_rows[0].says.size);
    CHECK(read_rows(arena, "a\t\t\tit's $HOME") == 1);
    CHECK_STR(g_rows[0].command, "lopan 'it'\\''s $HOME' --with mapper");

    Out o = OutMake();
    for (u32 i = 0; i < PLACES_TEXT + 5; i++)
        OutStr(&o, Str8Lit("\xc3\xa4"));
    OutStr(&o, Str8Lit("\t\t\tx"));
    CHECK(read_rows(arena, (char *)Str8CStr(arena, OutString(&o))) == 1 && g_rows[0].name.size == 2 * PLACES_TEXT);
    ArenaRelease(o.arena);

    o = OutMake();
    for (u32 i = 0; i < PLACES_MOST + 5; i++)
        OutF(&o, "n%u\t\t\t%u\n", i, i);
    CHECK(read_rows(arena, (char *)Str8CStr(arena, OutString(&o))) == PLACES_MOST);
    CHECK_STR(g_rows[PLACES_MOST - 1].name, "n19");
    ArenaRelease(o.arena);

    char most[PLACES_PLACE + 8] = "a\t\t\t";
    usize lead = strlen("--with=mapper\t"), at = 4;
    while (at < 4 + PLACES_PLACE - lead)
        most[at++] = 'x';
    CHECK(read_rows(arena, most) == 1);
    most[at] = 'x';
    CHECK(read_rows(arena, most) == 0);
}

/* ---- programs that are asked ---- */

static void test_may_start(void) {
    CHECK(Places_MayStart(Str8Lit("mapper")));
    CHECK(Places_MayStart(Str8Lit("/usr/bin/mapper")));
    CHECK(!Places_MayStart(Str8Lit("dist/mapper")));
    CHECK(!Places_MayStart(Str8Lit("./mapper")));
    CHECK(!Places_MayStart(Str8Lit("-x")));
    CHECK(!Places_MayStart(Str8Lit("")));
}

/* a program whose answer to `places` is `says`; 0: it doesn't know the word. Its path */
static String8 program(Arena *arena, char const *name, char const *says, char const *more) {
    String8 path = Str8F(arena, "%s/%s", g_home, name), list = Str8F(arena, "%s/%s.list", g_home, name);
    if (says)
        OS_FileWrite(list, Str8C(says));
    OS_FileWrite(Str8F(arena, "%s/%s.list.asked", g_home, name), Str8(0, 0));
    OS_FileWrite(
        path,
        Str8F(arena,
              "#!/bin/sh\necho x >> '%s/%s.runs'\n%s\nexport TEST_SOURCE_PLACES='%.*s'\nexec '%.*s/dist/test-source'\n",
              g_home, name, more, Str8Expand(list), Str8Expand(g_here)));
    CHECK(system((char *)Str8CStr(arena, Str8F(arena, "chmod +x '%.*s'", Str8Expand(path)))) == 0);
    return path;
}

static u32 runs(Arena *arena, char const *name) {
    return (u32)(OS_FileRead(arena, Str8F(arena, "%s/%s.runs", g_home, name)).size / 2);
}

static void recent(Arena *arena, char const *lines) {
    OS_MakeDirs(Str8F(arena, "%s/lopan", g_home));
    OS_FileWrite(Str8F(arena, "%s/lopan/recent", g_home), Str8C(lines));
}

static void wait_for_all(PlacesRun *run, PlacesMemory *memory) {
    for (u32 i = 0; i < 600 && Places_Waiting(run); i++) {
        Places_Look(run, memory);
        usleep(10000);
    }
    CHECK(!Places_Waiting(run));
}

static PlacesGroup const *group(PlacesRun *run, String8 with) {
    for (u32 i = 0; i < Places_Count(run); i++)
        if (Str8Match(Places_At(run, i)->with, with))
            return Places_At(run, i);
    return 0;
}

static void test_nobody(Arena *arena) {
    PlacesMemory memory = { 0 };
    CHECK(!Places_Start(&memory)); /* nothing was ever opened */
    recent(arena, "/home/me/shop\n--with=dist/mapper\t/x\n--with=mapper\tbox:/x\n");
    CHECK(!Places_Start(&memory)); /* files; a relative path; a program on another machine */
    Places_End(0);
}

static void test_asked(Arena *arena) {
    String8 good = program(arena, "good", "shop\tup\tattaches\t1\nbad\t\t\tevil.org:x\n", "");
    String8 old = program(arena, "old", 0, ""), empty = program(arena, "empty", "", "");
    String8 newer = program(arena, "newer", "x\t\t\ty\n", "export TEST_SOURCE_HELLO='ok 99'");
    String8 none = program(arena, "none", "x\t\t\ty\n", "echo hallo; exit 0");
    String8 much = program(arena, "much", "", "");
    u8 *lots = PushArray(arena, u8, KB(65));
    MemSet(lots, 'a', KB(65));
    OS_FileWrite(Str8F(arena, "%s/much.list", g_home), Str8(lots, KB(65)));
    Settings_Set("source.empty", empty);
    OS_FileWrite(Str8F(arena, "%s/settings", g_home), Str8F(arena, "source.empty %.*s\n", Str8Expand(empty)));
    Settings_Load();
    recent(arena, (char *)Str8CStr(arena, Str8F(arena,
                                                "--with=%.*s\t/x\n--with=%.*s\t/y\n--with=%.*s\t/x\n--with=%.*s\t/x\n"
                                                "--with=%.*s\t/x\n--with=%.*s\t/x\n--with=%s/not-there\t/x\n",
                                                Str8Expand(good), Str8Expand(good), Str8Expand(old), Str8Expand(newer),
                                                Str8Expand(none), Str8Expand(much), g_home)));
    PlacesMemory memory = { 0 };
    PlacesRun *run = Places_Start(&memory);
    CHECK(run && Places_Count(run) == 7);
    CHECK(Places_Waiting(run) && Places_At(run, 0)->state == Places_Waited);
    wait_for_all(run, &memory);
    CHECK(!Places_Look(run, &memory)); /* nothing new any more */
    PlacesGroup const *g = group(run, good);
    CHECK(g && g->state == Places_Came && g->count == 1);
    CHECK_STR(g->rows[0].name, "shop");
    CHECK_STR(g->rows[0].place, (char *)Str8CStr(arena, Str8F(arena, "--with=%.*s\t1", Str8Expand(good))));
    CHECK(group(run, Str8Lit("empty"))->state == Places_Came && !group(run, Str8Lit("empty"))->count);
    CHECK(group(run, old)->state == Places_Never);
    CHECK(group(run, newer)->state == Places_Never);
    CHECK(group(run, none)->state == Places_Never);
    CHECK(group(run, much)->state == Places_Never);
    CHECK(group(run, Str8F(arena, "%s/not-there", g_home))->state == Places_Never);
    Places_End(run);

    /* nothing was opened, and it was let go of in words */
    CHECK_STR(OS_FileRead(arena, Str8F(arena, "%s/good.list.asked", g_home)), "hello\t3\nplaces\t20\nquit\t\n");
    CHECK_STR(OS_FileRead(arena, Str8F(arena, "%s/newer.list.asked", g_home)), "hello\t3\nquit\t\n");

    /* the next page: who can't answer isn't even started */
    run = Places_Start(&memory);
    CHECK(run && Places_Count(run) == 2);
    wait_for_all(run, &memory);
    Places_End(run);
    CHECK(runs(arena, "good") == 2 && runs(arena, "old") == 1 && runs(arena, "none") == 1);
    OS_FileWrite(Str8F(arena, "%s/settings", g_home), Str8(0, 0));
    Settings_Load();
}

static void test_late(Arena *arena) {
    String8 good = program(arena, "good", "shop\t\t\t1\n", ""), slow = program(arena, "slow", "a\t\t\t1\n", "");
    recent(arena, (char *)Str8CStr(
                      arena, Str8F(arena, "--with=%.*s\t/x\n--with=%.*s\t/x\n", Str8Expand(slow), Str8Expand(good))));
    OS_FileWrite(Str8F(arena, "%s/slow.list.answer", g_home), Str8Lit("places silent\n"));
    PlacesMemory memory = { 0 };
    u64 t0 = OS_NowMs();
    PlacesRun *run = Places_Start(&memory);
    CHECK(OS_NowMs() - t0 < 500);
    while (!group(run, good) && OS_NowMs() - t0 < 5000) {
        Places_Look(run, &memory);
        usleep(10000);
    }
    CHECK(OS_NowMs() - t0 < PLACES_WAITS_MS - 200); /* it waits for no other */
    CHECK(Places_Waiting(run));
    wait_for_all(run, &memory);
    u64 took = OS_NowMs() - t0;
    CHECK(took >= PLACES_WAITS_MS - 100 && took < PLACES_WAITS_MS + 1500);
    CHECK(group(run, slow)->state == Places_Late);
    Places_End(run);

    /* once late is forgiven when it answers; three times in a row is not */
    for (u32 i = 0; i < memory.count; i++)
        memory.v[i].late = memory.v[i].late ? PLACES_LATE_MOST - 1 : 0;
    run = Places_Start(&memory);
    CHECK(Places_Count(run) == 2);
    wait_for_all(run, &memory);
    CHECK(group(run, slow)->state == Places_Came);
    Places_End(run);
    for (u32 i = 0; i < memory.count; i++) {
        CHECK(!memory.v[i].late);
        memory.v[i].late = memory.v[i].program == Str8Hash(slow) ? PLACES_LATE_MOST : 0;
    }
    run = Places_Start(&memory);
    CHECK(Places_Count(run) == 1 && !group(run, slow));
    wait_for_all(run, &memory);
    Places_End(run);
}

/* the page goes while one is being asked: nobody waits, and what its thread still writes to is there */
static void test_page_gone(Arena *arena) {
    String8 slow = program(arena, "slow", "a\t\t\t1\n", "");
    recent(arena, (char *)Str8CStr(arena, Str8F(arena, "--with=%.*s\t/x\n", Str8Expand(slow))));
    OS_FileWrite(Str8F(arena, "%s/slow.list.answer", g_home), Str8Lit("places silent\n"));
    PlacesMemory memory = { 0 };
    u64 t0 = OS_NowMs();
    Places_End(Places_Start(&memory));
    CHECK(OS_NowMs() - t0 < 500);
    usleep((PLACES_WAITS_MS + 500) * 1000);
    CHECK(!memory.count);
}

/* the address space it holds, in pages; 0 where that can't be read (it isn't Linux) */
static u64 pages_held(void) {
    unsigned long pages = 0;
    FILE *f = fopen("/proc/self/statm", "r"); /* (its size is said to be 0: OS_FileRead gets nothing) */
    if (!f)
        return 0;
    CHECK(fscanf(f, "%lu", &pages) == 1 && pages);
    fclose(f);
    return pages;
}

/* page after page, and nothing is left of them. An arena is no matter for the leak sanitizer */
static void test_let_go(Arena *arena) {
    recent(arena, (char *)Str8CStr(arena, Str8F(arena, "--with=%s/not-there\t/x\n", g_home)));
    u64 before = 0;
    for (u32 i = 0; i < 24; i++) {
        PlacesMemory memory = { 0 };
        PlacesRun *run = Places_Start(&memory);
        wait_for_all(run, &memory);
        Places_End(run);
        if (i == 3) /* (what is made once is there by now) */
            before = pages_held();
    }
    usleep(100000); /* the last thread lets go of it a moment after it has answered */
    CHECK(pages_held() <= before + MB(200) / 4096);
}

static void test_too_many(Arena *arena) {
    Out o = OutMake();
    for (u32 i = 0; i < PLACES_SOURCES + 3; i++)
        OutF(&o, "--with=%s/not-there-%u\t/x\n", g_home, i);
    recent(arena, (char *)Str8CStr(arena, OutString(&o)));
    ArenaRelease(o.arena);
    PlacesMemory memory = { 0 };
    PlacesRun *run = Places_Start(&memory);
    CHECK(Places_Count(run) == PLACES_SOURCES);
    wait_for_all(run, &memory);
    Places_End(run);
}

int main(void) {
    Arena *arena = ArenaAlloc(GB(1));
    if (!mkdtemp(g_home)) {
        fprintf(stderr, "cannot make a directory for the run\n");
        return 1;
    }
    setenv("LOPAN_SETTINGS", (char *)Str8CStr(arena, Str8F(arena, "%s/settings", g_home)), 1);
    setenv("XDG_CONFIG_HOME", g_home, 1);
    setenv("XDG_STATE_HOME", g_home, 1);
    setenv("XDG_CACHE_HOME", g_home, 1);
    Settings_Load();
    g_here = OS_RealPath(arena, Str8Lit("."));
    test_rows(arena);
    test_led_astray(arena);
    test_shown(arena);
    test_may_start();
    test_nobody(arena);
    test_asked(arena);
    test_late(arena);
    test_page_gone(arena);
    test_let_go(arena);
    test_too_many(arena);
    printf("%d checks of what could be opened, %d failed\n", g_checks, g_failed);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_home);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", g_home);
    return g_failed ? 1 : 0;
}
