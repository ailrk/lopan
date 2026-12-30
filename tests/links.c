/* links.c: links between two maps (src/lopan_links.c), without a window. The sources are tests/test-source.c, each with a map
 * made up here. Two of them are trees whose addresses are of a kind that lopan has never heard of, example.org/tree: if a leaf
 * of the one finds the leaf of the other, lopan does nothing for anybody in particular */
#define _GNU_SOURCE /* mkdtemp, setenv */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "../src/lopan_links.h"

static int g_checks, g_failed;
static char g_home[] = "/tmp/lopan-links-XXXXXX";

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

static Address address(char const *line) {
    Address a;
    CHECK(Address_Read(Str8C(line), &a));
    return a;
}

static b32 is_address(String8 line) {
    Address a;
    return Address_Read(line, &a);
}

/* ---- addresses ---- */

static void test_addresses(Arena *arena) {
    Address a = address("example.org/tree\toak\tleaf 1");
    CHECK_STR(a.kind, "example.org/tree");
    CHECK_STR(a.fields, "oak\tleaf 1");
    CHECK(is_address(Str8Lit("tick"))); /* a kind without fields */

    /* it is passed on as it came, letter by letter */
    char const *lines[] = { "example.org/tree\toak\ta\\\\nb", "tick", "file\t/a.c\t1\t2\tf\tmore" };
    for (u32 i = 0; i < ArrayCount(lines); i++) {
        Address each = address(lines[i]);
        Out o = OutMake();
        Address_Write(&o, &each);
        CHECK_STR(OutString(&o), lines[i]);
        ArenaRelease(o.arena);
    }

    CHECK(!is_address(Str8Lit("")));
    CHECK(!is_address(Str8Lit("\toak")));
    CHECK(!is_address(Str8Lit("two words\toak")));
    CHECK(!is_address(Str8Lit("tree\toak\x1b[2J")));
    CHECK(!is_address(Str8Lit("tree\ta\\nb"))); /* a line's end, once it is read */
    CHECK(!is_address(Str8Lit("tree\ta\\\\\\nb")));
    CHECK(is_address(Str8Lit("tree\ta\\\\nb"))); /* a backslash and an n */
    u8 *lots = PushArray(arena, u8, ADDRESS_MOST + 1);
    MemSet(lots, 'a', ADDRESS_MOST + 1);
    CHECK(is_address(Str8(lots, ADDRESS_MOST)));
    CHECK(!is_address(Str8(lots, ADDRESS_MOST + 1)));
}

static b32 is_file(char const *line, Arena *arena, FileThere *out) {
    Address a;
    return Address_Read(Str8C(line), &a) && Address_File(&a, arena, out);
}

static void test_file_addresses(Arena *arena) {
    FileThere f;
    CHECK(is_file("file\t/src/a\\\\b.c\t40\t71\tput\tand more", arena, &f));
    CHECK_STR(f.path.s, "/src/a\\b.c");
    CHECK(f.part.line0 == 40 && f.part.line1 == 71);
    CHECK_STR(f.part.name, "put");
    Address again = Address_OfFile(&f, arena);
    CHECK_STR(again.fields, "/src/a\\\\b.c\t40\t71\tput");
    CHECK(is_file("file\tShop/Cart.hs\t0\t0", arena, &f) && !f.part.line0 && !f.part.name.size);
    CHECK_STR(Address_OfFile(&f, arena).fields, "Shop/Cart.hs\t0\t0");

    char const *wrong[] = { "tree\t/a.c\t1\t2",
                            "file",
                            "file\t/a.c",
                            "file\t/a.c\t1",
                            "file\t\t1\t2",
                            "file\t/a.c\t0\t2",
                            "file\t/a.c\t3\t2",
                            "file\t/a.c\t3\t0",
                            "file\t/a.c\t-1\t2",
                            "file\t/a.c\t1\t2x",
                            "file\t/a.c\t1\t99999999999",
                            "file\t/x/../etc/passwd\t1\t2",
                            "file\t./a.c\t1\t2",
                            "file\t//a.c\t1\t2",
                            "file\t/a/\t1\t2",
                            "file\t/\t1\t2" };
    for (u32 i = 0; i < ArrayCount(wrong); i++)
        if (is_file(wrong[i], arena, &f)) {
            fprintf(stderr, "taken for a file: %s\n", wrong[i]);
            CHECK(!"no address of a file is taken for one");
        }
}

static b32 meets(char const *x, char const *y) {
    Address a = address(x), b = address(y);
    b32 one = Address_Meets(&a, &b), other = Address_Meets(&b, &a);
    CHECK(one == other);
    return one;
}

static void test_meets(void) {
    CHECK(meets("file\t/a.c\t1\t5", "file\t/a.c\t5\t9"));
    CHECK(!meets("file\t/a.c\t1\t5", "file\t/a.c\t6\t9"));
    CHECK(!meets("file\t/a.c\t1\t5", "file\t/b.c\t1\t5"));
    CHECK(meets("file\t/a.c\t0\t0", "file\t/a.c\t6\t9"));
    CHECK(meets("file\t/a.c\t1\t5\tput", "file\t/a.c\t1\t5\tget")); /* a name alone parts nothing */
    CHECK(!meets("file\t/a.c\t1\tx", "file\t/a.c\t1\tx"));          /* no address of a file */
    CHECK(meets("example.org/tree\toak\t1", "example.org/tree\toak\t1"));
    CHECK(!meets("example.org/tree\toak\t1", "example.org/tree\toak\t2"));
    CHECK(!meets("example.org/tree\toak\t1", "example.com/tree\toak\t1"));
}

/* ---- folders ---- */

static FolderFound find(char const *const *paths, u32 path_count, char const *const *files, u32 file_count,
                        Arena *arena) {
    PathThere *there = PushArray(arena, PathThere, path_count + 1);
    PathHere *here = PushArray(arena, PathHere, file_count + 1);
    for (u32 i = 0; i < path_count; i++)
        there[i].s = Str8C(paths[i]);
    for (u32 i = 0; i < file_count; i++)
        here[i].s = Str8C(files[i]);
    return Folder_Find(there, path_count, here, file_count);
}
#define FIND(paths, files) find(paths, ArrayCount(paths), files, ArrayCount(files), arena)

static void test_folder_spelling(Arena *arena) {
    struct {
        char const *there, *here, *path_there, *path_here;
    } const pairs[] = { { "/build/shop", "", "/build/shop/src/a.c", "src/a.c" },
                        { "/build/shop/src", "", "/build/shop/src/a.c", "a.c" },
                        { "/build", "repos/one", "/build/src/a.c", "repos/one/src/a.c" },
                        { "", "lib", "Shop/Cart.hs", "lib/Shop/Cart.hs" },
                        { "/", "", "/a.c", "a.c" } };
    for (u32 i = 0; i < ArrayCount(pairs); i++) {
        Folder folder = { { Str8C(pairs[i].there) }, { Str8C(pairs[i].here) } };
        PathThere there;
        PathHere here;
        CHECK(Folder_Here(&folder, (PathThere){ Str8C(pairs[i].path_there) }, arena, &here));
        CHECK_STR(here.s, pairs[i].path_here);
        CHECK(Folder_There(&folder, (PathHere){ Str8C(pairs[i].path_here) }, arena, &there));
        CHECK_STR(there.s, pairs[i].path_there);
    }
    Folder folder = { { Str8Lit("/build/shop") }, { Str8Lit("shop") } };
    char const *outside[] = { "/build/shop2/a.c", "/build/shop", "/build/a.c", "build/shop/a.c" };
    for (u32 i = 0; i < ArrayCount(outside); i++) {
        PathHere here;
        CHECK(!Folder_Here(&folder, (PathThere){ Str8C(outside[i]) }, arena, &here));
    }
    PathThere there;
    CHECK(!Folder_There(&folder, (PathHere){ Str8Lit("shopping/a.c") }, arena, &there));

    /* a folder for paths that don't say where they begin has none that begins at the top */
    Folder beginless = { { Str8Lit("") }, { Str8Lit("lib") } };
    PathHere here;
    CHECK(!Folder_Here(&beginless, (PathThere){ Str8Lit("/usr/include/stdio.h") }, arena, &here));
}

static void test_folder_find(Arena *arena) {
    static char const *const files[] = { "README.md", "src/main.c", "src/cache.c", "src/cart.c", "tests/main.c" };
    static char const *const built[] = { "/build/shop/src/main.c",  "/build/shop/src/cache.c", "/build/shop/src/cart.c",
                                         "/build/shop/gen/table.c", "/usr/include/stdio.h",    "/usr/src/libc/main.c" };
    FolderFound f = FIND(built, files);
    CHECK(f.state == Folder_Found && f.matched == 3 && f.under == 4);
    CHECK_STR(f.folder.there.s, "/build/shop");
    CHECK_STR(f.folder.here.s, "");

    /* the map is of a folder inside, or of one around */
    static char const *const inside[] = { "main.c", "cache.c", "cart.c" };
    f = FIND(built, inside);
    CHECK(f.state == Folder_Found);
    CHECK_STR(f.folder.there.s, "/build/shop/src");
    CHECK_STR(f.folder.here.s, "");
    static char const *const around[] = { "work/shop-1.2/src/main.c", "work/shop-1.2/src/cache.c",
                                          "work/shop-1.2/src/cart.c", "work/other/src/main.c" };
    f = FIND(built, around);
    CHECK(f.state == Folder_Found);
    CHECK_STR(f.folder.there.s, "/build/shop");
    CHECK_STR(f.folder.here.s, "work/shop-1.2");

    /* built at the top, as in a container: that folder is `/`, and not none */
    static char const *const at_top[] = { "/main.c", "/cache.c", "/cart.c" };
    f = FIND(at_top, inside);
    CHECK(f.state == Folder_Found && f.under == 3);
    CHECK_STR(f.folder.there.s, "/");

    /* paths that don't say where they begin */
    static char const *const beginless[] = { "Shop/Cart.hs", "Shop/Cache.hs", "Main.hs" };
    static char const *const package[] = { "lib/Shop/Cart.hs", "lib/Shop/Cache.hs", "lib/Main.hs", "app/Main.hs" };
    f = FIND(beginless, package);
    CHECK(f.state == Folder_Found);
    CHECK_STR(f.folder.there.s, "");
    CHECK_STR(f.folder.here.s, "lib");

    /* two files of the same names are no proof, nor is a name alone */
    static char const *const other[] = { "src/main.c", "src/cache.c", "src/else.c" };
    CHECK(FIND(built, other).state == Folder_None);
    static char const *const scattered[] = { "a/main.c", "b/cache.c", "c/cart.c" };
    CHECK(FIND(built, scattered).state == Folder_None);

    /* most of what is in that folder isn't here: another project that has a few files by the same names */
    static char const *const big[] = { "/b/src/main.c", "/b/src/cache.c", "/b/src/cart.c", "/b/src/1.c",
                                       "/b/src/2.c",    "/b/src/3.c",     "/b/src/4.c" };
    f = FIND(big, files);
    CHECK(f.state == Folder_None && f.matched == 3 && f.under == 7);

    /* the project is there twice: neither is taken */
    static char const *const twice[] = { "one/src/main.c", "one/src/cache.c", "one/src/cart.c",
                                         "two/src/main.c", "two/src/cache.c", "two/src/cart.c" };
    f = FIND(built, twice);
    CHECK(f.state == Folder_Alike);
    CHECK(!Str8Match(f.folder.here.s, f.other.here.s) && f.other.here.s.size == 3);
    CHECK_STR(f.other.there.s, "/build/shop");

    CHECK(Folder_Find(0, 0, 0, 0).state == Folder_None);
}

/* a name that hundreds of files have: it counts neither way, and costs nothing */
static void test_folder_namesakes(Arena *arena) {
    enum {
        MANY = 60000,
        ASKED = 2000
    };
    PathHere *here = PushArray(arena, PathHere, MANY + 3);
    PathThere *there = PushArray(arena, PathThere, ASKED + 3);
    for (u32 i = 0; i < MANY; i++)
        here[i].s = Str8F(arena, "src/m%u/index.js", i);
    for (u32 i = 0; i < ASKED; i++)
        there[i].s = Str8F(arena, "/b/src/m%u/index.js", i);
    char const *own[] = { "src/a.js", "src/b.js", "src/c.js" };
    for (u32 i = 0; i < 3; i++) {
        here[MANY + i].s = Str8C(own[i]);
        there[ASKED + i].s = Str8F(arena, "/b/%s", own[i]);
    }
    u64 t0 = OS_NowMs();
    FolderFound f = Folder_Find(there, ASKED + 3, here, MANY + 3);
    CHECK(OS_NowMs() - t0 < 2000);
    CHECK(f.state == Folder_Found && f.matched == 3 && f.under == 3);
    CHECK_STR(f.folder.there.s, "/b");
}

/* ---- a map of files ---- */

static Index *shop(void) {
    Index *ix = Idx_Make();
    Idx_Parse(ix,
              Str8Lit("lopan\t1\n"
                      "n\t.\t\tdir\t\t0\t0\tshop\n"
                      "n\tsrc\t.\tdir\t\t0\t0\tsrc\n"
                      "n\tsrc/cache.c\tsrc\tfile\t\t1\t90\tcache.c\n"
                      "n\tsrc/cache.c#@head\tsrc/cache.c\ttext\t\t1\t9\t\n"
                      "n\tsrc/cache.c#Cache\tsrc/cache.c\tstruct\t\t10\t20\tCache\n"
                      "n\tsrc/cache.c#Cache.@head\tsrc/cache.c#Cache\ttext\t\t10\t12\t\n"
                      "n\tsrc/cache.c#Cache.size\tsrc/cache.c#Cache\tmethod\t\t13\t15\tsize\n"
                      "n\tsrc/cache.c#put\tsrc/cache.c\tfn\t\t30\t50\tShop::put\n"
                      "n\tsrc/cache.c#get\tsrc/cache.c\tfn\t\t60\t70\tget\n"
                      "n\tsrc/cache.c#get~2\tsrc/cache.c\tfn\t\t72\t80\tget\n"
                      "n\tsrc/cache.c#(doing)\tsrc/cache.c\tgroup\t\t0\t0\tdoing\n"
                      "a\tsrc/cache.c#put\tgroup\tdoing\n"
                      "a\tsrc/cache.c#get\tgroup\tdoing\n"),
              Str8Lit("shop"));
    Idx_Link(ix);
    CHECK(!Idx_Error(ix).size);
    return ix;
}

static void check_is(Index *ix, char const *id, LineNo line0, LineNo line1, char const *name) {
    FileHere f;
    u32 node = Idx_Find(ix, Str8C(id));
    CHECK(node != NODE_NONE);
    if (node == NODE_NONE)
        return;
    CHECK(Files_Is(ix, node, &f));
    CHECK_STR(f.path.s, "src/cache.c");
    CHECK(f.part.line0 == line0 && f.part.line1 == line1);
    CHECK_STR(f.part.name, name);
}

static void check_where(Index *ix, LineNo line0, LineNo line1, char const *name, FilesState state, char const *id) {
    FileHere f = { { Str8Lit("src/cache.c") }, { line0, line1, Str8C(name) } };
    FilesHit hit = Files_Where(ix, &f);
    if (hit.state != state)
        fprintf(stderr, "lines %u to %u, %s: %d\n", line0, line1, name, hit.state);
    CHECK(hit.state == state);
    CHECK((hit.node == NODE_NONE) == !*id);
    if (hit.node != NODE_NONE)
        CHECK_STR(ix->nodes[hit.node].id, id);
}

static void test_files(Arena *arena) {
    Index *ix = shop();
    u32 count;
    PathHere *files = Files_Of(ix, arena, &count);
    CHECK(count == 1);
    CHECK_STR(files[0].s, "src/cache.c");

    check_is(ix, "src/cache.c#put", 30, 50, "put");
    check_is(ix, "src/cache.c#Cache.@head", 10, 12, "Cache");
    check_is(ix, "src/cache.c#@head", 1, 9, "");
    check_is(ix, "src/cache.c", 0, 0, "");
    FileHere f;
    CHECK(!Files_Is(ix, Idx_Find(ix, Str8Lit("src")), &f));
    u32 group = Idx_Find(ix, Str8Lit("src/cache.c#(doing)"));
    CHECK(group != NODE_NONE && !Files_Is(ix, group, &f)); /* its lines are here and there */

    check_where(ix, 40, 40, "put", Files_There, "src/cache.c#put");
    check_where(ix, 40, 40, "", Files_There, "src/cache.c#put");
    check_where(ix, 11, 11, "Cache", Files_There, "src/cache.c#Cache.@head"); /* the smallest */
    check_where(ix, 11, 14, "", Files_There, "src/cache.c#Cache");            /* that has all of it */
    check_where(ix, 14, 14, "Cache", Files_There, "src/cache.c#Cache.size");  /* in what has the name */
    check_where(ix, 0, 0, "", Files_There, "src/cache.c");
    /* the lines have moved */
    check_where(ix, 5, 5, "put", Files_Moved, "src/cache.c#put");
    check_where(ix, 65, 65, "put", Files_Moved, "src/cache.c#put");
    check_where(ix, 500, 500, "put", Files_Moved, "src/cache.c#put");
    /* two of that name: which one isn't known, so the lines count */
    check_where(ix, 40, 40, "get", Files_There, "src/cache.c#put");
    check_where(ix, 500, 500, "get", Files_Changed, "");
    check_where(ix, 40, 40, "gone", Files_There, "src/cache.c#put");
    check_where(ix, 500, 500, "", Files_Changed, "");
    /* nothing but what the map has */
    FileHere other[] = { { { Str8Lit("src/none.c") }, { 1, 1, { 0 } } },
                         { { Str8Lit("src") }, { 1, 1, { 0 } } },
                         { { Str8Lit("src/cache.c#put") }, { 1, 1, { 0 } } } };
    for (u32 i = 0; i < ArrayCount(other); i++)
        CHECK(Files_Where(ix, &other[i]).state == Files_Unknown);
    Idx_Release(ix);
}

/* ---- sources ---- */

/* a map that tests/test-source.c has: its file, and the project it is opened as */
static LinkEnd open_source(Arena *arena, char const *name, char const *words, String8 map) {
    char setting[80];
    String8 at = Str8F(arena, "%s/%s", g_home, name), error;
    OS_FileWrite(at, map);
    OS_FileWrite(Str8F(arena, "%s/%s.asked", g_home, name), Str8(0, 0));
    snprintf(setting, sizeof(setting), "remote.%s", name);
    Settings_Set(setting, Str8Lit("env"));
    snprintf(setting, sizeof(setting), "remote.%s.lopan", name);
    Settings_Set(setting, Str8Lit("dist/test-source"));
    Project *p = Proj_OpenRemote(Str8(0, 0), Str8C(name), Str8F(arena, "%.*s%s", Str8Expand(at), words), Str8(0, 0),
                                 Proj_Quiet, 0, arena, &error);
    if (!p)
        fprintf(stderr, "%s: %.*s\n", name, Str8Expand(error));
    CHECK(p != 0);
    if (!p)
        exit(1);
    return (LinkEnd){ .project = p };
}

/* what it says next to `word`, whatever it is asked: HOW, a line's end, the body */
static void says_next(Arena *arena, char const *name, char const *literally) {
    OS_FileWrite(Str8F(arena, "%s/%s.answer", g_home, name), Str8C(literally));
}

static b32 was_asked(Arena *arena, char const *name, char const *line) {
    String8 asked = OS_FileRead(arena, Str8F(arena, "%s/%s.asked", g_home, name));
    return Str8FindSubstr(asked, Str8C(line)) != STR8_NOT_FOUND;
}

#define OAK                                                                                                            \
    "n\t.\t\tdir\t\t0\t0\toak\nn\tb1\t.\tleaf\t\t0\t0\tone\nn\tb2\t.\tleaf\t\t0\t0\ttwo\nn\tb3\t."                     \
    "\tleaf\t\t0\t0\tthree\n"
#define ELM "n\t.\t\tdir\t\t0\t0\telm\nn\tx\t.\ttwig\t\t0\t0\tx\nn\ty\t.\ttwig\t\t0\t0\ty\n"

/* a leaf chosen in the one is found in the other, and lopan knows nothing of trees */
static void test_two_maps(Arena *arena) {
    LinkEnd oak =
        open_source(arena, "oak", "\tflags=is",
                    Str8Lit(OAK "of\tb1\texample.org/tree\twood\tleaf 1\nof\tb1\texample.org/tree\twood\tbranch\n"
                                "of\tb2\texample.org/tree\twood\tleaf 2\n"));
    LinkEnd elm =
        open_source(arena, "elm", "\tflags=where find",
                    Str8Lit(ELM "of\tx\texample.org/tree\twood\tleaf 1\n"
                                "of\ty\texample.org/tree\twood\tleaf 9\nof\ty\texample.org/tree\twood\tbranch\n"
                                "nothing\tno such leaf this year\texample.org/tree\twood\tleaf 2\n"));

    LinkIs is = Link_AskIs(&oak, &(LinkAsk){ .id = Str8Lit("b1") }, arena);
    CHECK(is.state == Link_Answered && is.count == 2 && !is.none.size);
    CHECK_STR(is.addresses[0].fields, "wood\tleaf 1");
    LinkWhere where = Link_AskWhere(&elm, is.addresses, is.count, arena);
    CHECK(where.state == Link_Answered && where.more == Find_All && where.count == 2 && !where.none_count);
    if (where.count == 2) {
        CHECK_STR(where.hits[0].id, "x");
        CHECK(where.hits[0].address == 0 && where.hits[0].share == 1 && !where.hits[0].through);
        CHECK_STR(where.hits[1].id, "y");
        CHECK(where.hits[1].address == 1 && where.hits[1].through && !where.hits[1].moved);
    }

    is = Link_AskIs(&oak, &(LinkAsk){ .id = Str8Lit("b2") }, arena);
    where = Link_AskWhere(&elm, is.addresses, is.count, arena);
    CHECK(is.count == 1 && !where.count && where.none_count == 1);
    CHECK_STR(where.nones[0].text, "no such leaf this year");

    is = Link_AskIs(&oak, &(LinkAsk){ .id = Str8Lit("b3") }, arena);
    CHECK(is.state == Link_Answered && !is.count);
    CHECK_STR(is.none, "it stands for nothing outside this map");

    /* a cell on a page, and what is asked letter by letter */
    is = Link_AskIs(&oak, &(LinkAsk){ .id = Str8Lit("b1"), .tab = Str8Lit("a\tb"), .k = 3, .key = Str8Lit("row 7") },
                    arena);
    CHECK(is.count == 2);
    CHECK(was_asked(arena, "oak", "\nis\tb1\ta\\tb\t3\trow 7\n"));
    CHECK(was_asked(arena, "oak", "\nis\tb1\n"));
    CHECK(was_asked(arena, "elm", "\nwhere\t500|example.org/tree\twood\tleaf 1|example.org/tree\twood\tbranch\n"));

    /* each says only one of the two, so it isn't asked the other */
    Address leaf = address("example.org/tree\twood\tleaf 1");
    CHECK(Link_AskWhere(&oak, &leaf, 1, arena).state == Link_Not);
    CHECK(Link_AskIs(&elm, &(LinkAsk){ .id = Str8Lit("x") }, arena).state == Link_Not);
    CHECK(!was_asked(arena, "oak", "\nwhere\t") && !was_asked(arena, "elm", "\nis\t"));
    /* nothing to ask about: no question */
    CHECK(Link_AskWhere(&elm, &leaf, 0, arena).state == Link_Not);
    Proj_Close(oak.project);
    Proj_Close(elm.project);
}

/* words and fields it doesn't know, too many, wrong ones: what can be used is, and the rest is left */
static void test_odd_answers(Arena *arena) {
    LinkEnd odd = open_source(arena, "odd", "\tflags=is where", Str8Lit(OAK));
    LinkAsk b1 = { .id = Str8Lit("b1") };
    Address asked[] = { address("example.org/tree\ta"), address("example.org/tree\tb") };

    says_next(
        arena, "odd",
        "where ok\n?\nat\t1\tb1\t0.25\tthrough shiny moved\tmore\nat\t0\tb2\nat\t2\tb3\t1\nat\tx\tb3\nat\t0\t\t1\n"
        "at\t0\tb3\tnan\nat\t0\tb3\t-1\nat\t1\tb2\t7.5\nsparkle\t0\tb3\nnone\t0\tnot here\nnone\t0\tsaid twice\n"
        "none\t5\tof none\nnone\t1\t\x1b[31mred\nnone\t1\ta\\nb");
    LinkWhere where = Link_AskWhere(&odd, asked, 2, arena);
    CHECK(where.state == Link_Answered && where.more == Find_Unsaid && where.count == 3 && where.none_count == 1);
    if (where.count == 3) {
        CHECK(where.hits[0].address == 1 && where.hits[0].share == 0.25 && where.hits[0].through &&
              where.hits[0].moved);
        CHECK(where.hits[1].share == 1 && !where.hits[1].through);
        CHECK(where.hits[2].share == 1);
    }
    CHECK_STR(where.nones[0].text, "not here");

    /* one node more than was asked for */
    Out o = OutMake();
    OutStr(&o, Str8Lit("where ok\n0"));
    for (u32 i = 0; i <= LINK_HITS; i++)
        OutF(&o, "\nat\t0\tn%u\t1", i);
    OS_FileWrite(Str8F(arena, "%s/odd.answer", g_home), OutString(&o));
    ArenaRelease(o.arena);
    where = Link_AskWhere(&odd, asked, 2, arena);
    CHECK(where.count == LINK_HITS && where.more == Find_More);

    /* more addresses than are looked at; some that are none */
    o = OutMake();
    OutStr(&o, Str8Lit("is ok\ntwo words\ttree\nexample.org/tree\t\x07\nexample.org/tree\t"));
    for (u32 i = 0; i <= ADDRESS_MOST; i++)
        OutStr(&o, Str8Lit("a"));
    for (u32 i = 0; i <= LINK_ADDRESSES; i++)
        OutF(&o, "\nexample.org/tree\t%u", i);
    OutStr(&o, Str8Lit("\nnone\tnothing"));
    OS_FileWrite(Str8F(arena, "%s/odd.answer", g_home), OutString(&o));
    ArenaRelease(o.arena);
    LinkIs is = Link_AskIs(&odd, &b1, arena);
    CHECK(is.count == LINK_ADDRESSES && !is.none.size);
    if (is.count)
        CHECK_STR(is.addresses[0].fields, "0");
    /* no more than those are asked about */
    Address many[LINK_ADDRESSES + 2];
    for (u32 i = 0; i < ArrayCount(many); i++)
        many[i] = address((char *)Str8CStr(arena, Str8F(arena, "example.org/tree\t%u", i)));
    CHECK(Link_AskWhere(&odd, many, ArrayCount(many), arena).state == Link_Answered);
    CHECK(was_asked(arena, "odd", "tree\t15") && !was_asked(arena, "odd", "tree\t16"));

    /* a reason why there is none, and then one */
    says_next(arena, "odd", "is ok\nnone\tnothing\nexample.org/tree\t1");
    is = Link_AskIs(&odd, &b1, arena);
    CHECK(is.count == 1 && !is.none.size);

    /* a text is cut between two letters */
    says_next(arena, "odd", "is ok\nnone\tééééééééééééééééééééééééééééééééééééééééééééééééééééééééééééééééé");
    is = Link_AskIs(&odd, &b1, arena);
    CHECK(is.none.size == 2 * LINK_TEXT);

    says_next(arena, "odd", "is ok\n");
    is = Link_AskIs(&odd, &b1, arena);
    CHECK(is.state == Link_Answered && !is.count && !is.none.size);
    says_next(arena, "odd", "is no\nnot now");
    CHECK(Link_AskIs(&odd, &b1, arena).state == Link_Refused);
    says_next(arena, "odd", "is gone\n");
    CHECK(Link_AskIs(&odd, &b1, arena).state == Link_Refused);
    CHECK(Proj_Gone(odd.project));
    Proj_Close(odd.project);
}

/* An answer that doesn't come in time isn't waited for, and when it comes it isn't taken for that to another question */
static void test_late(Arena *arena) {
    setenv("TEST_SOURCE_LATE", "1300", 1); /* and once more within the answer: opened, it takes some seconds */
    LinkEnd slow =
        open_source(arena, "slow", "\tflags=is where", Str8Lit(OAK "of\tb1\ttree\tone\nof\tb2\ttree\ttwo\n"));
    unsetenv("TEST_SOURCE_LATE");
    String8 answer;
    u64 t0 = OS_NowMs();
    CHECK(Proj_Ask(slow.project, arena, "is", Str8Lit("b1"), 200, &answer) == Asked_Late);
    CHECK(OS_NowMs() - t0 < 1000);
    CHECK(!Proj_Gone(slow.project));
    CHECK(!Proj_WaitedMs(slow.project));
    CHECK(Proj_Ask(slow.project, arena, "is", Str8Lit("b1"), 200, &answer) == Asked_Late); /* two are owed now */
    CHECK(Proj_Ask(slow.project, arena, "is", Str8Lit("b2"), 0, &answer) == Asked_Yes);
    CHECK_STR(answer, "tree\ttwo");
    Proj_Close(slow.project);
}

/* A program that is held goes on at once: a refresh is written while the last question is still out (Proj_GoOnNow). If that one is
 * late, too, two answers are on their way, and neither is the next question's */
static void go_on(void *project) {
    for (u32 i = 0; i < 100 && !Proj_GoOnNow(project); i++) /* (once something is asked) */
        usleep(1000);
}

static void test_late_and_ahead(Arena *arena) {
    setenv("TEST_SOURCE_LATE", "150", 1); /* (an answer begins so late, and ends so long after) */
    LinkEnd held = open_source(arena, "held", "\tflags=is can-halt",
                               Str8Lit(OAK "halt\thalted\nof\tb1\ttree\tone\ttwo\tnot a halt\nof\tb2\ttree\ttwo\n"));
    unsetenv("TEST_SOURCE_LATE");
    String8 answer;
    for (u32 round = 0; round < 3; round++) {
        Proj_Pause(held.project, b_true, b_true);
        CHECK(OS_ThreadStart(go_on, held.project));
        CHECK(Proj_Ask(held.project, arena, "is", Str8Lit("b1"), 100, &answer) == Asked_Late);
        CHECK(!Proj_Halting(held.project)); /* it was written ahead */
        if (round == 1)                     /* not even through with those in time: this one isn't asked */
            CHECK(Proj_Ask(held.project, arena, "is", Str8Lit("b1"), 20, &answer) == Asked_Late);
        CHECK(Proj_Ask(held.project, arena, "is", Str8Lit("b2"), 0, &answer) == Asked_Yes);
        CHECK_STR(answer, "tree\ttwo");
        String8 why, place;
        b32 leaving;
        CHECK_STR(Proj_HaltSaid(held.project, &why, &place, &leaving),
                  ""); /* nor was one of them taken for the refresh's */
        CHECK(!leaving);
    }
    Proj_Close(held.project);
}

static void test_late_too_often(Arena *arena) {
    LinkEnd mute = open_source(arena, "mute", "\tflags=is", Str8Lit(OAK));
    LinkAsk b1 = { .id = Str8Lit("b1") };
    says_next(arena, "mute", "is silent\n");
    u64 t0 = OS_NowMs();
    CHECK(Link_AskIs(&mute, &b1, arena).state == Link_Late);
    u64 took = OS_NowMs() - t0;
    CHECK(took >= LINK_WAITS_MS - 100 && took < LINK_WAITS_MS + 1500);
    mute.late = LINK_LATE_MOST - 1;
    CHECK(Link_AskIs(&mute, &b1, arena).state == Link_Late);
    t0 = OS_NowMs();
    CHECK(Link_AskIs(&mute, &b1, arena).state == Link_Not); /* three times: not asked any more */
    CHECK(OS_NowMs() - t0 < 500);
    Proj_Interrupt(mute.project);
    Proj_Close(mute.project);

    /* one answer in time, and it is forgiven */
    LinkEnd oak = open_source(arena, "oak", "\tflags=is", Str8Lit(OAK));
    oak.late = LINK_LATE_MOST - 1;
    CHECK(Link_AskIs(&oak, &b1, arena).state == Link_Answered && !oak.late);
    Proj_Close(oak.project);
}

/* From a map of files to a program built elsewhere and back, as lopan will do it */
static void test_files_and_program(Arena *arena) {
    LinkEnd program = open_source(
        arena, "program", "\tflags=is where",
        Str8Lit("n\t.\t\tdir\t\t0\t0\tshop\nn\tm1\t.\tblock\t\t0\t0\tm1\na\t.\tpaths\t1\n"
                "path\t/build/shop/src/cache.c\npath\t/build/shop/src/cart.c\npath\t/build/shop/src/main.c\n"
                "path\t/usr/include/stdio.h\npath\t/build/../etc/passwd\npath\t/a\\nb\n"
                "of\tm1\tfile\t/build/shop/src/cache.c\t41\t41\tput\nnothing\tnothing alive from "
                "here\tfile\t/build/shop/src/cache.c\t60\t70\n"));
    LinkPaths paths = Link_AskPaths(&program, arena);
    CHECK(paths.state == Link_Answered && paths.count == 4 && paths.all == 6);

    PathHere files[] = { { Str8Lit("src/cache.c") }, { Str8Lit("src/cart.c") }, { Str8Lit("src/main.c") } };
    FolderFound found = Folder_Find(paths.paths, paths.count, files, ArrayCount(files));
    CHECK(found.state == Folder_Found);

    /* a function is chosen in the code: which blocks are its? */
    Index *ix = shop();
    char const *chosen[] = { "src/cache.c#put", "src/cache.c#get" };
    for (u32 i = 0; i < ArrayCount(chosen); i++) {
        FileHere here;
        FileThere there;
        CHECK(Files_Is(ix, Idx_Find(ix, Str8C(chosen[i])), &here));
        CHECK(Folder_There(&found.folder, here.path, arena, &there.path));
        there.part = here.part;
        Address a = Address_OfFile(&there, arena);
        LinkWhere where = Link_AskWhere(&program, &a, 1, arena);
        CHECK(where.count == (i == 0) && where.none_count == (i == 1));
        if (where.none_count)
            CHECK_STR(where.nones[0].text, "nothing alive from here");
    }

    /* and a block in the program: which function made it? */
    LinkIs is = Link_AskIs(&program, &(LinkAsk){ .id = Str8Lit("m1") }, arena);
    CHECK(is.count == 1);
    if (is.count) {
        FileThere there;
        FileHere here;
        CHECK(Address_File(&is.addresses[0], arena, &there));
        CHECK(Folder_Here(&found.folder, there.path, arena, &here.path));
        here.part = there.part;
        FilesHit hit = Files_Where(ix, &here);
        CHECK(hit.state == Files_There);
        if (hit.node != NODE_NONE)
            CHECK_STR(ix->nodes[hit.node].id, "src/cache.c#put");
    }
    Idx_Release(ix);
    Proj_Close(program.project);
}

/* ---- offers and marks ---- */

/* a map with nothing but these attributes of its root, a line each: KEY, a tab, the value as the wire has it */
static Index *with_attributes(char const *lines) {
    Index *ix = Idx_Make();
    Idx_Parse(ix, Str8F(ix->arena, "lopan\t1\nn\t.\t\tdir\t\t0\t0\tshop\nn\tm1\t.\tblock\t\t0\t0\tm1\n%s", lines),
              Str8Lit("attributes"));
    Idx_Link(ix);
    return ix;
}

static void test_offers_read(Arena *arena) {
    Index *ix = with_attributes("a\t.\toffer:unhalt\tfile\\tDon't halt here any more\\thalt\n"
                                "a\t.\toffer:halt\tfile\\tHalt when this line allocates\\t!halt\\tone more field\n"
                                "a\t.\toffer:show\texample.org/tree\\tShow it\n"
                                "a\tm1\toffer:other\tfile\\tNot the root's\n"
                                "a\t.\toffered\tfile\\tNo offer\n"
                                /* none of these can be used */
                                "a\t.\toffer:\tfile\\tNo word\n"
                                "a\t.\toffer:two words\tfile\\tA space\n"
                                "a\t.\toffer:line\\nquit\tfile\\tAnother line\n"
                                "a\t.\toffer:abcdefghijklmnopqrstuvwxy\tfile\\tToo long a word\n"
                                "a\t.\toffer:nokind\t\\tNo kind\n"
                                "a\t.\toffer:notext\tfile\n"
                                "a\t.\toffer:control\tfile\\tred \x1b[31m\n"
                                "a\t.\toffer:only\tfile\\tA condition that is none\\t!\n"
                                "a\t.\toffer:only2\tfile\\tNor this\\ta b\n");
    Offers offers = Offers_Of(ix, arena);
    CHECK(offers.count == 3 && offers.all == 3);
    if (offers.count == 3) {
        CHECK_STR(offers.v[0].word, "halt");
        CHECK_STR(offers.v[0].kind, "file");
        CHECK_STR(offers.v[0].text, "Halt when this line allocates");
        CHECK_STR(offers.v[0].only, "halt");
        CHECK(offers.v[0].without);
        CHECK_STR(offers.v[1].word, "show");
        CHECK(!offers.v[1].only.size && !offers.v[1].without);
        CHECK_STR(offers.v[2].word, "unhalt");
        CHECK_STR(offers.v[2].only, "halt");
        CHECK(!offers.v[2].without);
    }
    Idx_Release(ix);

    /* what would hide or turn the text beside it is left out, and what is too long is cut between two letters */
    ix = with_attributes(
        "a\t.\toffer:a\tfile\\t\xe2\x80\xaeHalt\xe2\x80\x8b\xd8\x9c here\n"
        "a\t.\toffer:b\tfile\\t\xe2\x80\xae\xe2\x80\x8b\n"
        "a\t.\toffer:c\tfile\\t\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9"
        "1234567890123456789012345678\xe2\x80\x8b\xf0\x9f\x98\x80\xe6\x97\xa5tail\n");
    offers = Offers_Of(ix, arena);
    CHECK(offers.count == 2);
    if (offers.count == 2) {
        CHECK_STR(offers.v[0].text, "Halt here");
        CHECK_STR(offers.v[1].text, "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9"
                                    "1234567890123456789012345678\xf0\x9f\x98\x80\xe6\x97\xa5");
    }
    Idx_Release(ix);

    /* more than there is room for */
    Out many = OutMake();
    for (u32 i = 0; i < OFFERS_MOST + 2; i++)
        OutF(&many, "a\t.\toffer:w%c\tfile\\trow\n", 'j' - (char)i);
    OutStr(&many, Str8("\0", 1));
    ix = with_attributes((char const *)OutString(&many).str);
    offers = Offers_Of(ix, arena);
    CHECK(offers.count == OFFERS_MOST && offers.all == OFFERS_MOST + 2);
    CHECK_STR(offers.v[0].word, "wa");
    Idx_Release(ix);
    ArenaRelease(many.arena);
}

static void test_marks_read(Arena *arena) {
    Index *ix =
        with_attributes("a\t.\tmark:thread-1\there\\tstands here\\tfile\\t/build/shop/src/cache.c\\t58\\t58\\tput\n"
                        "a\t.\tmark:halt-3\thalt\\thalts here\\tfile\\t/a\\\\\\\\b.c\\t12\\t12\n"
                        "a\t.\tmark:odd\tstar\\tshines\\texample.org/tree\\toak\n"
                        "a\tm1\tmark:other\there\\tnot the root's\\ttick\n"
                        "a\t.\tmark:\there\\tno name\\ttick\n"
                        "a\t.\tmark:nosign\t\\tno sign\\ttick\n"
                        "a\t.\tmark:notext\there\\t\\ttick\n"
                        "a\t.\tmark:noplace\there\\tnowhere\n"
                        "a\t.\tmark:badplace\there\\tno address\\ttwo words\\toak\n");
    Marks marks = Marks_Of(ix, arena);
    CHECK(marks.count == 3 && marks.all == 3);
    if (marks.count == 3) {
        CHECK_STR(marks.v[0].name, "halt-3");
        CHECK_STR(marks.v[0].address.fields, "/a\\\\b.c\t12\t12"); /* still escaped, as an address is */
        CHECK_STR(marks.v[1].name, "odd");
        CHECK_STR(marks.v[1].sign, "star");
        CHECK_STR(marks.v[1].address.kind, "example.org/tree");
        CHECK_STR(marks.v[2].sign, "here");
        CHECK_STR(marks.v[2].text, "stands here");
        CHECK_STR(marks.v[2].address.fields, "/build/shop/src/cache.c\t58\t58\tput");
    }
    Idx_Release(ix);

    Out many = OutMake();
    for (u32 i = 0; i < MARKS_MOST + 5; i++)
        OutF(&many, "a\t.\tmark:m%03u\thalt\\thalts\\ttick\n", MARKS_MOST + 4 - i);
    OutStr(&many, Str8("\0", 1));
    ix = with_attributes((char const *)OutString(&many).str);
    marks = Marks_Of(ix, arena);
    CHECK(marks.count == MARKS_MOST && marks.all == MARKS_MOST + 5);
    CHECK_STR(marks.v[0].name, "m000");
    Idx_Release(ix);
    ArenaRelease(many.arena);
}

static Mark mark(char const *name, char const *sign, char const *at) {
    return (Mark){ .name = Str8C(name), .sign = Str8C(sign), .text = Str8Lit("t"), .address = address(at) };
}

static void test_marks_arrived(void) {
    Mark was[] = { mark("a", "here", "tick\t1"), mark("b", "halt", "tick\t2"), mark("c", "here", "tick\t3") };
    Marks none = { 0 }, before = { was, 3, 3 };
    CHECK(Marks_Arrived(&none, &none) == 0);
    CHECK(Marks_Arrived(&none, &before) == &was[0]);
    CHECK(Marks_Arrived(&before, &before) == 0);
    CHECK(Marks_Arrived(&before, &none) == 0); /* it went on */

    Mark now[3];
    MemCopy(now, was, sizeof(now));
    Marks after = { now, 3, 3 };
    now[2] = mark("c", "here", "tick\t4"); /* moved */
    CHECK(Marks_Arrived(&before, &after) == &now[2]);
    now[2] = mark("c", "here", "tock\t3"); /* the same fields, and another kind */
    CHECK(Marks_Arrived(&before, &after) == &now[2]);
    now[2] = mark("d", "here", "tick\t3"); /* another thread, at the same place */
    CHECK(Marks_Arrived(&before, &after) == &now[2]);
    now[2] = mark("d", "halt", "tick\t9"); /* a halt is set somewhere: no reason to go there */
    CHECK(Marks_Arrived(&before, &after) == 0);
    now[1] = mark("b", "here", "tick\t2"); /* it halts there now */
    CHECK(Marks_Arrived(&before, &after) == &now[1]);
}

/* the rows for one place, their words with a space between; where the marks are is spelled as the place is */
static String8 rows_at(Arena *arena, Offers const *offers, char const *const *at, u32 at_count, Marks const *marks) {
    Address addresses[4], marked[8];
    for (u32 i = 0; i < at_count; i++)
        addresses[i] = address(at[i]);
    for (u32 i = 0; i < marks->count; i++)
        marked[i] = marks->v[i].address;
    OfferRow rows[OFFERS_MOST];
    u32 count = Offers_At(offers, addresses, at_count, marks, marked, rows);
    String8 all = Str8(0, 0);
    for (u32 i = 0; i < count; i++)
        all = Str8F(arena, "%.*s%s%.*s:%u", Str8Expand(all), i ? " " : "", Str8Expand(offers->v[rows[i].offer].word),
                    rows[i].address);
    return all;
}

static void test_offers_at(Arena *arena) {
    Offers offers = { .count = 3 };
    offers.v[0] =
        (Offer){ .word = Str8Lit("halt"), .kind = Str8Lit("file"), .only = Str8Lit("halt"), .without = b_true };
    offers.v[1] = (Offer){ .word = Str8Lit("show"), .kind = Str8Lit("tree") };
    offers.v[2] = (Offer){ .word = Str8Lit("unhalt"), .kind = Str8Lit("file"), .only = Str8Lit("halt") };

    Mark set[] = { mark("h", "halt", "file\ta.c\t12\t12"), mark("t", "here", "file\ta.c\t30\t30") };
    Marks marks = { set, 2, 2 }, none = { 0 };
#define ROWS(marks_, ...)                                                                                              \
    rows_at(arena, &offers, (char const *[]){ __VA_ARGS__ },                                                           \
            sizeof((char const *[]){ __VA_ARGS__ }) / sizeof(char const *), marks_)
    CHECK_STR(ROWS(&marks, "file\ta.c\t12\t12"), "unhalt:0");
    CHECK_STR(ROWS(&marks, "file\ta.c\t10\t20"), "unhalt:0"); /* a box with the mark somewhere in it */
    CHECK_STR(ROWS(&marks, "file\ta.c\t13\t20"), "halt:0");
    CHECK_STR(ROWS(&marks, "file\ta.c\t30\t30"), "halt:0"); /* another sign is there */
    CHECK_STR(ROWS(&marks, "file\tb.c\t12\t12"), "halt:0");
    CHECK_STR(ROWS(&none, "file\ta.c\t12\t12"), "halt:0");
    /* the nearest of the kind is sent, and it is the one that is looked at */
    CHECK_STR(ROWS(&marks, "tree\toak", "file\ta.c\t40\t40", "file\ta.c\t12\t12"), "halt:1 show:0");
    CHECK_STR(ROWS(&marks, "tick"), "");
    CHECK(rows_at(arena, &offers, 0, 0, &marks).size == 0);

    /* a mark that isn't on this map */
    Address at = address("file\ta.c\t12\t12"), marked[2] = { 0 };
    OfferRow rows[OFFERS_MOST];
    CHECK(Offers_At(&offers, &at, 1, &marks, marked, rows) == 1 && rows[0].offer == 0);
}

static void test_mark_place(Arena *arena) {
    Index *ix = shop();
    Folder folder = { { Str8Lit("/build/shop") }, { Str8(0, 0) } };
    u32 put = Idx_Find(ix, Str8Lit("src/cache.c#put"));
    LineNo first = ix->nodes[put].line0, last = ix->nodes[put].line1;

    Mark there = mark("a", "here", "file\t/build/shop/src/cache.c\t41\t41\tput");
    MarkPlace place = Mark_Place(&there, ix, &folder, arena);
    CHECK(place.node == put && place.at.part.line0 == 41 && place.at.part.line1 == 41);
    CHECK_STR(place.at.path.s, "src/cache.c");
    CHECK_STR(Address_OfPlace(&place.at, arena).fields, "src/cache.c\t41\t41\tput");

    /* the code has moved since: it is where the name is, and its lines are the ones here */
    Mark moved = mark("a", "here", "file\t/build/shop/src/cache.c\t900\t900\tput");
    place = Mark_Place(&moved, ix, &folder, arena);
    CHECK(place.node == put && place.at.part.line0 == first && place.at.part.line1 == last);

    char const *nowhere[] = { "file\t/build/shop/src/cache.c\t900\t900\tgone", "file\t/build/shop/src/none.c\t1\t1",
                              "file\t/usr/include/stdio.h\t1\t1", "example.org/tree\toak" };
    for (u32 i = 0; i < ArrayCount(nowhere); i++) {
        Mark lost = mark("a", "here", nowhere[i]);
        CHECK(Mark_Place(&lost, ix, &folder, arena).node == NODE_NONE);
    }
    Idx_Release(ix);
}

static void test_may_have(void) {
    PathThere some[] = { { Str8Lit("/b/a.c") }, { Str8Lit("/b/b.c") } };
    LinkPaths paths = { .paths = some, .count = 2, .all = 2 };
    CHECK(Link_MayHave(&paths, (PathThere){ Str8Lit("/b/b.c") }));
    CHECK(!Link_MayHave(&paths, (PathThere){ Str8Lit("/b/c.c") }));
    paths.all = 3; /* one that it didn't name */
    CHECK(Link_MayHave(&paths, (PathThere){ Str8Lit("/b/c.c") }));
}

/* a click, from the row to what is said of it; and every way it can go wrong */
static void test_do(Arena *arena) {
#define SHOP "n\t.\t\tdir\t\t0\t0\tshop\n"
    LinkEnd program = open_source(arena, "halting", "",
                                  Str8Lit(SHOP "a\t.\toffer:halt\tfile\\tHalt here\\t!halt\n"
                                               "does\thalt\t1\\thalts in put\n"
                                               "does\tno\t0\\tno code from this line\\tand a field\n"
                                               "does\tbare\t1\ndoes\todd\tyes\\tof course\n"
                                               "does\tred\t1\\tred \x1b[31m\n"));
    Address there = address("file\t/build/a\\\\b.c\t40\t71\tput");
    Offer halt = { .word = Str8Lit("halt") }, no = { .word = Str8Lit("no") }, bare = { .word = Str8Lit("bare") },
          odd = { .word = Str8Lit("odd") }, red = { .word = Str8Lit("red") }, other = { .word = Str8Lit("other") };

    program.late = LINK_LATE_MOST; /* however late it was before */
    LinkDone done = Link_Do(&program, &halt, &there, arena);
    CHECK(done.state == Do_Done);
    CHECK_STR(done.says, "halts in put");
    CHECK(was_asked(arena, "halting", "\ndo\thalt|file\t/build/a\\\\b.c\t40\t71\tput\n"));
    CHECK(program.late == LINK_LATE_MOST);

    done = Link_Do(&program, &no, &there, arena);
    CHECK(done.state == Do_Not);
    CHECK_STR(done.says, "no code from this line");
    done = Link_Do(&program, &bare, &there, arena);
    CHECK(done.state == Do_Done && !done.says.size);
    done = Link_Do(&program, &odd, &there, arena);
    CHECK(done.state == Do_Unknown && !done.says.size);
    done = Link_Do(&program, &red, &there, arena);
    CHECK(done.state == Do_Done && !done.says.size);
    done = Link_Do(&program, &other, &there, arena);
    CHECK(done.state == Do_Not);
    CHECK_STR(done.says, "nothing of that word is done here");

    /* it ends without a word: it may have been done. After that it can't hear any more */
    says_next(arena, "halting", "do gone\n");
    CHECK(Link_Do(&program, &halt, &there, arena).state == Do_Unknown);
    CHECK(Link_Do(&program, &halt, &there, arena).state == Do_Not);
    Proj_Close(program.project);
}

static void test_do_unanswered(Arena *arena) {
    LinkEnd mute = open_source(arena, "unanswered", "", Str8Lit(SHOP));
    says_next(arena, "unanswered", "do silent\n");
    Address there = address("tick");
    u64 t0 = OS_NowMs();
    CHECK(Link_Do(&mute, &(Offer){ .word = Str8Lit("halt") }, &there, arena).state == Do_Unknown);
    u64 took = OS_NowMs() - t0;
    CHECK(took >= LINK_DO_MS - 100 && took < LINK_DO_MS + 3000);
    CHECK(!mute.late);
    String8 asked = OS_FileRead(arena, Str8F(arena, "%s/unanswered.asked", g_home));
    usize first = Str8FindSubstr(asked, Str8Lit("\ndo\t"));
    CHECK(first != STR8_NOT_FOUND);
    CHECK(Str8FindSubstr(Str8Skip(asked, first + 1), Str8Lit("\ndo\t")) == STR8_NOT_FOUND); /* asked once */
    Proj_Interrupt(mute.project);
    Proj_Close(mute.project);
}

/* an agent that reads the map isn't told what a click could do, nor of the marks */
static void test_agents_not_told(Arena *arena) {
    LinkEnd program = open_source(arena, "told", "",
                                  Str8Lit(SHOP "a\t.\toffer:halt\tfile\\tHalt here\n"
                                               "a\t.\tmark:t\there\\tstands here\\ttick\na\t.\tolder\tyes\n"));
    Index *ix = Proj_IndexNew(program.project, 0);
    Idx_Link(ix);
    Out o = OutMake();
    Seen *seen = 0;
    MapAsk ask = { .tool = Str8Lit("describe"), .place = Str8Lit(".") };
    Ask_Map(program.project, ix, &ask, &seen, arena, &o);
    String8 told = OutString(&o);
    CHECK(Str8FindSubstr(told, Str8Lit("older: yes")) != STR8_NOT_FOUND);
    CHECK(Str8FindSubstr(told, Str8Lit("alt here")) == STR8_NOT_FOUND);
    CHECK(Str8FindSubstr(told, Str8Lit("stands here")) == STR8_NOT_FOUND);
    ArenaRelease(o.arena);
    Seen_Release(seen);
    Idx_Release(ix);
    Proj_Close(program.project);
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
    test_addresses(arena);
    test_file_addresses(arena);
    test_meets();
    test_folder_spelling(arena);
    test_folder_find(arena);
    test_folder_namesakes(arena);
    test_files(arena);
    test_two_maps(arena);
    test_odd_answers(arena);
    test_late(arena);
    test_late_and_ahead(arena);
    test_late_too_often(arena);
    test_files_and_program(arena);
    test_offers_read(arena);
    test_marks_read(arena);
    test_marks_arrived();
    test_offers_at(arena);
    test_mark_place(arena);
    test_may_have();
    test_do(arena);
    test_do_unanswered(arena);
    test_agents_not_told(arena);
    printf("%d checks of links, %d failed\n", g_checks, g_failed);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_home);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", g_home);
    return g_failed ? 1 : 0;
}
