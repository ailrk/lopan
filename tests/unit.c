/*
 * Unit tests: the parts that can be checked by themselves, without a
 * project on disk or a window (tests/run.sh does those, end to end).
 *
 *   just unit        (just test runs it too)
 *
 * Each check prints nothing when it holds; a failure says what and where,
 * and the program ends with how many failed.
 */
#define _POSIX_C_SOURCE  200809L
#define _DARWIN_C_SOURCE /* macOS: mkdtemp, which the line above would hide */
#include "../src/lopan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <signal.h>
#include <pthread.h>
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
#define CHECK_STR(a, b)                                                                                                \
    do {                                                                                                               \
        String8 a_ = (a);                                                                                              \
        char const *b_ = (b);                                                                                          \
        g_checks++;                                                                                                    \
        if (!Str8Match(a_, Str8C(b_))) {                                                                               \
            g_failed++;                                                                                                \
            fprintf(stderr, "FAIL  %s:%d  %s is \"%.*s\", not \"%s\"\n", __FILE__, __LINE__, #a, (int)a_.size,         \
                    (char *)a_.str, b_);                                                                               \
        }                                                                                                              \
    } while (0)

static String8 hex_full(Arena *arena, Hash h) {
    static char const d[] = "0123456789abcdef";
    u8 *out = PushArrayNoZero(arena, u8, 64);
    for (int i = 0; i < 32; i++) {
        out[2 * i] = d[h.b[i] >> 4];
        out[2 * i + 1] = d[h.b[i] & 15];
    }
    return Str8(out, 64);
}

/* ---- SHA-256 ---- */

static void test_hash(Arena *arena) {
    for (int portable = 1; portable >= 0; portable--) {
        HashUsePortable(portable);
        /* FIPS 180-2 vectors */
        CHECK_STR(hex_full(arena, HashBytes(Str8Lit(""))),
                  "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        CHECK_STR(hex_full(arena, HashBytes(Str8Lit("abc"))),
                  "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        CHECK_STR(hex_full(arena, HashBytes(Str8Lit("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"))),
                  "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
        u8 *a = PushArrayNoZero(arena, u8, 1000000);
        memset(a, 'a', 1000000);
        CHECK_STR(hex_full(arena, HashBytes(Str8(a, 1000000))),
                  "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
        /* fed in pieces of every size, the same */
        HashCtx ctx;
        HashBegin(&ctx);
        for (usize at = 0, k = 1; at < 1000000; at += k, k = k % 97 + 1)
            HashUpdate(&ctx, Str8(a + at, Min(k, 1000000 - at)));
        CHECK_STR(hex_full(arena, HashEnd(&ctx)), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    }
    /* the processor's instructions and the portable code agree on every length */
    u8 data[4096];
    u32 x = 12345;
    for (int i = 0; i < 4096; i++) {
        x = x * 1103515245 + 12345;
        data[i] = (u8)(x >> 16);
    }
    b32 same = b_true;
    for (usize n = 0; n <= 4096 && same; n += (n < 300 ? 1 : 61)) {
        HashUsePortable(b_true);
        Hash p = HashBytes(Str8(data, n));
        HashUsePortable(b_false);
        Hash h = HashBytes(Str8(data, n));
        same = memcmp(p.b, h.b, 32) == 0;
    }
    CHECK(same);
    HashUsePortable(b_false);
}

/* ---- strings ---- */

static void test_strings(Arena *arena) {
    String8 s = Str8Lit("a\tbb\t\tccc");
    CHECK_STR(Str8Eat(&s, '\t'), "a");
    CHECK_STR(Str8Eat(&s, '\t'), "bb");
    CHECK_STR(Str8Eat(&s, '\t'), "");
    CHECK_STR(Str8Eat(&s, '\t'), "ccc");
    CHECK(s.size == 0);
    CHECK_STR(Str8Trim(Str8Lit("  x y \n")), "x y");
    CHECK_STR(Str8PathDir(Str8Lit("a/b/c.c")), "a/b");
    CHECK_STR(Str8PathDir(Str8Lit("c.c")), "");
    CHECK_STR(Str8PathJoin(arena, Str8Lit("a/b"), Str8Lit("c")), "a/b/c");
    CHECK(Str8FindSubstr(Str8Lit("hello world"), Str8Lit("o w")) == 4);
    CHECK(Str8FindSubstr(Str8Lit("hello"), Str8Lit("xyz")) == STR8_NOT_FOUND);
    CHECK(Str8Cmp(Str8Lit("ab"), Str8Lit("abc")) < 0);
    /* on a grid of code a wide character takes two cells: CJK, kana, Hangul, fullwidth; others one */
    CHECK(Utf8Cells((u8 const *)"a", 1) == 1);
    CHECK(Utf8Cells((u8 const *)"\xc3\xa9", 2) == 1);     /* é */
    CHECK(Utf8Cells((u8 const *)"\xe4\xb8\xad", 3) == 2); /* 中 */
    CHECK(Utf8Cells((u8 const *)"\xe3\x81\x82", 3) == 2); /* あ */
    CHECK(Utf8Cells((u8 const *)"\xea\xb0\x80", 3) == 2); /* 가 */
    CHECK(Utf8Cells((u8 const *)"\xe2\x80\xa6", 3) == 1); /* … */
    CHECK(Utf8Cells((u8 const *)"\xef\xbc\x81", 3) == 2); /* ！ fullwidth */
    CHECK(Utf8Cells((u8 const *)"\xe4\xb8", 2) == 1);     /* cut short: no reading past the end */
    CHECK(Str8Cmp(Str8Lit("b"), Str8Lit("abc")) > 0);
    CHECK(Str8ToU64(Str8Lit("1234"), 10) == 1234);
    CHECK(Str8ToU64(Str8Lit("ff"), 16) == 255);
    CHECK_STR(Str8F(arena, "%d-%s", 7, "x"), "7-x");
}

/* ---- arenas ---- */

static void test_arena(void) {
    /* a file of any size is read whole into scratch: more room than cbelt gives by itself (src/base_cbelt.c) */
    ArenaTemp big = ScratchGet(0, 0);
    CHECK(big.arena->cap >= GB(8));
    ScratchRelease(big);
    Arena *a = ArenaAlloc(MB(64));
    u8 *p = PushArray(a, u8, 1000);
    b32 zero = b_true;
    for (int i = 0; i < 1000; i++)
        zero = zero && p[i] == 0;
    CHECK(zero);
    usize mark = a->pos;
    ArenaTemp t = ArenaTempBegin(a);
    PushArray(a, u8, 5000);
    ArenaTempEnd(t);
    CHECK(a->pos == mark);
    /* scratch: two at once are two different arenas */
    ArenaTemp s1 = ScratchGet(0, 0);
    ArenaTemp s2 = ScratchGet(&s1.arena, 1);
    CHECK(s1.arena != s2.arena);
    ScratchRelease(s2);
    ScratchRelease(s1);
    ArenaRelease(a);
}

/* ---- the index: written and read back, the same ---- */

static void test_index(Arena *arena) {
    Index *ix = Idx_Make();
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("p"), Str8(0, 0), 0, 0);
    Idx_AddNode(ix, Str8Lit("a.c"), Str8Lit("."), Str8Lit("file"), Str8Lit("a.c"),
                Str8Lit("00112233445566778899aabbccddeeff"), 1, 10);
    Idx_AddNode(ix, Str8Lit("a.c#f"), Str8Lit("a.c"), Str8Lit("fn"), Str8Lit("f"), Str8(0, 0), 2, 4);
    Idx_AddNode(ix, Str8Lit("a.c#g"), Str8Lit("a.c"), Str8Lit("fn"), Str8Lit("g"), Str8(0, 0), 6, 9);
    Idx_AddNode(ix, Str8Lit("b\tc.c"), Str8Lit("."), Str8Lit("file"), Str8Lit("b\tc.c"), Str8(0, 0), 1,
                1); /* a tab in a name */
    Idx_AddEdge(ix, Str8Lit("call"), Str8Lit("a.c#f"), Str8Lit("a.c#g"), 2, Str8Lit("name"));
    Idx_AddEdge(ix, Str8Lit("call"), Str8Lit("a.c#f"), Str8Lit("a.c#g"), 1, Str8Lit("name"));
    Idx_AddEdge(ix, Str8Lit("use"), Str8Lit("a.c#g"), Str8Lit("nowhere"), 1, Str8Lit("name")); /* to nothing: dropped */
    Idx_AddAttr(ix, Str8Lit("a.c"), Str8Lit("churn"), Str8Lit("7"));
    Idx_Link(ix);
    CHECK(ix->node_count == 5);
    CHECK(ix->edge_count == 1);
    u32 f = Idx_Find(ix, Str8Lit("a.c#f")), g = Idx_Find(ix, Str8Lit("a.c#g"));
    CHECK(f != NODE_NONE && g != NODE_NONE);
    CHECK(ix->nodes[f].parent == Idx_Find(ix, Str8Lit("a.c")));
    CHECK(ix->edge_count == 1 && ix->edges[0].count == 3); /* the same edge twice: counts add */
    CHECK_STR(Idx_Attr(ix, Idx_Find(ix, Str8Lit("a.c")), Str8Lit("churn")), "7");
    CHECK(Idx_Find(ix, Str8Lit("b\tc.c")) != NODE_NONE);
    /* attributes added after linking are seen once linked again */
    Idx_AddAttr(ix, Str8Lit("a.c#g"), Str8Lit("level"), Str8Lit("3"));
    Idx_LinkAttrs(ix);
    CHECK_STR(Idx_Attr(ix, g, Str8Lit("level")), "3");

    Out o = OutMake();
    Idx_Write(ix, &o, Idx_All);
    String8 text = Str8Copy(arena, OutString(&o));
    Index *back = Idx_Make();
    Idx_Parse(back, text, Str8Lit("test"));
    Idx_Link(back);
    Out o2 = OutMake();
    Idx_Write(back, &o2, Idx_All);
    CHECK(Str8Match(text, OutString(&o2)));
    CHECK(Idx_Find(back, Str8Lit("b\tc.c")) != NODE_NONE);
    ArenaRelease(o.arena);
    ArenaRelease(o2.arena);
    Idx_Release(ix);
    Idx_Release(back);
}

/* an index as text, once linked */
static String8 linked_text(Arena *arena, Index *ix) {
    Idx_Link(ix);
    Out o = OutMake();
    Idx_Write(ix, &o, Idx_All);
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return text;
}

/* An index held, not linked, and changed as a remote's delta changes it: what is made from it is what its text would give */
static void test_index_held(Arena *arena) {
    char const *first =
        "lopan\t1\nn\t.\t\tdir\t\t0\t0\tp\nn\ta\t.\tfile\th1\t1\t9\ta\nn\tb\\tc\t.\tfile\th2\t1\t3\tb\\tc\n"
        "n\td\t.\tfile\t\t1\t3\td\ne\tcall\ta\tb\\tc\t2\tname\ne\tcall\tb\\tc\ta\t1\tname\n"
        "r\tcall\ta\t4\t2\tf\tb\\tc\nr\tcall\tb\\tc\t1\t1\tg\ta\tg\na\ta\tcols\t80\na\tb\\tc\tcols\t40\n"
        "l\ta\th1\tthe first\nl\tb\\tc\th2\tthe "
        "second\nb\ta\t1\t2\t30\t40\t2\t1\t80\nb\tb\\tc\t50\t2\t30\t40\t2\t1\t40\n";
    char const *kept =
        "lopan\t1\nn\t.\t\tdir\t\t0\t0\tp\nn\ta\t.\tfile\th1\t1\t9\ta\ne\tcall\ta\tb\\tc\t2\tname\n"
        "r\tcall\ta\t4\t2\tf\tb\\tc\na\ta\tcols\t80\nl\ta\th1\tthe first\nb\ta\t1\t2\t30\t40\t2\t1\t80\n";
    char const *more =
        "lopan\t1\nn\tb\\tc\t.\tfile\th3\t1\t5\tb\\tc\ne\tuse\tb\\tc\tnew\t1\tname\nn\tnew\t.\tfile\th4\t1\t1\tnew\n"
        "l\tb\\tc\th3\tthe second, anew\nb\tb\\tc\t60\t2\t30\t40\t2\t1\t40\n";
    Index *held = Idx_Make(), *whole = Idx_Make(), *from_text = Idx_Make();
    Idx_Parse(held, Str8C(first), Str8Lit("test"));
    Idx_Parse(whole, Str8C(first), Str8Lit("test"));
    Index *copy = Idx_Make();
    Idx_Copy(copy, held);
    CHECK(Str8Match(linked_text(arena, copy), linked_text(arena, whole)));

    /* b changed, d is gone; one that never was is no harm. The copy made before has nothing of it */
    String8 before = linked_text(arena, copy);
    String8 gone[] = { Str8Lit("b\tc"), Str8Lit("d"), Str8Lit("never") };
    Idx_Drop(held, gone, ArrayCount(gone));
    Idx_Parse(held, Str8C(more), Str8Lit("test"));
    Idx_Parse(from_text, Str8C(kept), Str8Lit("test"));
    Idx_Parse(from_text, Str8C(more), Str8Lit("test"));
    String8 want = linked_text(arena, from_text);
    CHECK(Str8Match(linked_text(arena, copy), before));
    Index *after = Idx_Make();
    Idx_Copy(after, held);
    CHECK(Str8Match(linked_text(arena, after), want));

    /* packed: the same, without what only the records that went had */
    usize had = held->arena->pos + Intern_Bytes(&held->strings);
    u32 strings = held->strings.count;
    held = Idx_Repack(held);
    CHECK(held->strings.count < strings && held->arena->pos + Intern_Bytes(&held->strings) < had);
    Index *packed = Idx_Make();
    Idx_Copy(packed, held);
    CHECK(Str8Match(linked_text(arena, packed), want));

    /* written in parts of a few records, each an index by itself: read one after the other they are the same again */
    IdxAt at = { 0 };
    u32 parts = 0;
    Index *joined = Idx_Make();
    for (b32 last = b_false; !last; parts++) {
        Out part = OutMake();
        last = Idx_WritePart(after, &part, Idx_All, 0, &at, 40);
        CHECK(Str8HasPrefix(OutString(&part), Str8Lit("lopan\t1\n")));
        Idx_Parse(joined, OutString(&part), Str8Lit("test"));
        ArenaRelease(part.arena);
    }
    CHECK(parts > 3 && !Idx_Error(joined).size);
    CHECK(Str8Match(linked_text(arena, joined), want));

    /* records taken off the end by the count alone: the next goes where they were, and none is lost */
    Index *cut = Idx_Make();
    Idx_AddAttr(cut, Str8Lit("a"), Str8Lit("one"), Str8Lit("1"));
    Idx_AddAttr(cut, Str8Lit("a"), Str8Lit("two"), Str8Lit("2"));
    cut->attr_count = 1;
    Idx_AddAttr(cut, Str8Lit("a"), Str8Lit("three"), Str8Lit("3"));
    CHECK(cut->attr_count == 2 && Str8Match(cut->attrs[1].key, Str8Lit("three")));

    /* with nothing left in it */
    String8 all[] = { Str8Lit("."), Str8Lit("a"), Str8Lit("b\tc"), Str8Lit("new") };
    Idx_Drop(held, all, ArrayCount(all));
    CHECK(!held->node_count && !held->edge_count && !held->ref_count && !held->attr_count && !held->label_count &&
          !held->box_count);
    Index *each[] = { held, whole, from_text, copy, after, packed, joined, cut };
    for (u32 i = 0; i < ArrayCount(each); i++)
        Idx_Release(each[i]);
}

/* ---- layout: every box inside its parent, siblings apart ---- */

static void test_layout(void) {
    Index *ix = Idx_Make();
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("p"), Str8(0, 0), 0, 0);
    ArenaTemp t = ScratchGet(0, 0);
    for (int d = 0; d < 4; d++) {
        String8 dir = Str8F(t.arena, "d%d", d);
        Idx_AddNode(ix, dir, Str8Lit("."), Str8Lit("dir"), dir, Str8(0, 0), 0, 0);
        for (int i = 0; i < 9; i++) {
            String8 file = Str8F(t.arena, "d%d/f%d.c", d, i);
            Idx_AddNode(ix, file, dir, Str8Lit("file"), file, Str8(0, 0), 1, 5 + 11 * i);
            if (i)
                Idx_AddEdge(ix, Str8Lit("call"), file, Str8F(t.arena, "d%d/f%d.c", (d + i) % 4, i - 1), 1,
                            Str8Lit("name"));
        }
    }
    ScratchRelease(t);
    Idx_Link(ix);
    Lay_Run(ix, 0, Lines_Cut);
    b32 boxed = b_true, inside = b_true, apart = b_true;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        boxed = boxed && n->has_box && n->w > 0 && n->h > 0;
        if (n->parent != NODE_NONE) {
            Node *p = &ix->nodes[n->parent];
            inside = inside && n->x >= p->x - 0.01 && n->y >= p->y - 0.01 && n->x + n->w <= p->x + p->w + 0.01 &&
                     n->y + n->h <= p->y + p->h + 0.01;
        }
        for (u32 j = n->next_sibling; j != NODE_NONE; j = ix->nodes[j].next_sibling) {
            Node *m = &ix->nodes[j];
            b32 overlap = n->x < m->x + m->w - 0.01 && m->x < n->x + n->w - 0.01 && n->y < m->y + m->h - 0.01 &&
                          m->y < n->y + n->h - 0.01;
            apart = apart && !overlap;
        }
    }
    CHECK(boxed);
    CHECK(inside);
    CHECK(apart);
    /* laid out again from where it was: nothing moves */
    Out before = OutMake();
    Idx_Write(ix, &before, Idx_Boxes);
    Lay_Run(ix, 0, Lines_Cut);
    Out after = OutMake();
    Idx_Write(ix, &after, Idx_Boxes);
    CHECK(Str8Match(OutString(&before), OutString(&after)));
    ArenaRelease(before.arena);
    ArenaRelease(after.arena);
    Idx_Release(ix);
}

/* ---- watching: told what changes, and nothing else ---- */

static void test_watch(Arena *arena) {
    OS_Watch *w = OS_WatchMake();
    if (!w) {
        fprintf(stderr, "note  no file watching on this system: skipped\n");
        return;
    }
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    CHECK(dir != 0);
    if (!dir)
        return;
    String8 root = Str8C(dir), git = Str8PathJoin(arena, root, Str8Lit(".git"));
    OS_MakeDirs(git);
    String8 dirs[2] = { root, git };
    OS_WatchDirs(w, dirs, 2);
    CHECK(OS_WatchPoll(w) == 0);
    OS_FileWrite(Str8PathJoin(arena, root, Str8Lit("a.c")), Str8Lit("int a;\n"));
    CHECK(OS_WatchPoll(w) == 1);
    CHECK(OS_WatchPoll(w) == 0);                                                /* told once */
    OS_FileWrite(Str8PathJoin(arena, root, Str8Lit(".a.c.swp")), Str8Lit("x")); /* an editor's swap file */
    CHECK(OS_WatchPoll(w) == 0);
    OS_FileWrite(Str8PathJoin(arena, git, Str8Lit("COMMIT_EDITMSG")), Str8Lit("x")); /* git's own work */
    CHECK(OS_WatchPoll(w) == 0);
    OS_FileWrite(Str8PathJoin(arena, git, Str8Lit("index")), Str8Lit("x")); /* what is staged changed */
    CHECK(OS_WatchPoll(w) == 1);
    OS_Remove(Str8PathJoin(arena, root, Str8Lit("a.c")));
    CHECK(OS_WatchPoll(w) == 1);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", dir);
}

/* ---- the inbox: what is appended is read back, once ---- */

static void test_inbox(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    Settings_Set("state", Str8C(dir));
    String8 root = Str8Lit("/some/project");
    String8 path = Inbox_Path(arena, root);
    CHECK(Str8HasPrefix(path, Str8C(dir)));
    u64 at = Inbox_End(path);
    CHECK(at == 0);
    InboxMsg m = { Str8Lit("say"), 0, Str8Lit("claude"), Str8Lit("src/a.c:3"), Str8Lit("two\tparts\nand a line\\") };
    CHECK(Inbox_Append(root, m));
    InboxMsg f = { Str8Lit("focus"), 0, Str8Lit("tests"), Str8Lit("src/a.c#main"), Str8(0, 0) };
    CHECK(Inbox_Append(root, f));
    InboxMsg *got;
    u32 n = Inbox_Read(arena, path, &at, &got);
    CHECK(n == 2);
    if (n == 2) {
        CHECK_STR(got[0].kind, "say");
        CHECK_STR(got[0].from, "claude");
        CHECK_STR(got[0].place, "src/a.c:3");
        CHECK_STR(got[0].text, "two\tparts\nand a line\\");
        CHECK(got[0].time > 1700000000);
        CHECK_STR(got[1].kind, "focus");
    }
    CHECK(Inbox_Read(arena, path, &at, &got) == 0); /* read once */
    /* every kind that is written comes through, also what the window alone is told; one nobody knows doesn't */
    char const *kinds[] = { "prompt", "act", "got", "dropped", "unheard" };
    for (u32 i = 0; i < ArrayCount(kinds); i++)
        CHECK(Inbox_Append(root, (InboxMsg){ .kind = Str8C(kinds[i]), .from = Str8Lit("claude"), .number = 7 }));
    n = Inbox_Read(arena, path, &at, &got);
    CHECK(n == 4);
    for (u32 i = 0; i < n && i < 4; i++)
        CHECK(Str8Match(got[i].kind, Str8C(kinds[i])) && got[i].number == 7);
    /* half a line (a writer at work) waits for its end */
    OS_FileAppend(path, Str8Lit("say\t1\tx\t\thalf"));
    CHECK(Inbox_Read(arena, path, &at, &got) == 0);
    OS_FileAppend(path, Str8Lit(" done\n"));
    n = Inbox_Read(arena, path, &at, &got);
    CHECK(n == 1 && Str8Match(got[0].text, Str8Lit("half done")));
    Settings_Set("state", Str8(0, 0));
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", dir);
}

/* ---- the mailbox: what the window writes reaches one session, and only it ---- */

/* what is printed comes whole, however long: at the buffer's size, one before and one after, and far beyond it */
static void test_out_long(Arena *arena) {
    /* a JSON string: what has to be escaped is, UTF-8 passes, a byte that is none is a ? */
    Out json = OutMake();
    OutJson(&json, Str8Lit("a\"\\\n\t\a<\x7f\xc3\xa9\xff"));
    CHECK(Str8Match(OutString(&json), Str8Lit("\"a\\\"\\\\\\n\\t\\u0007\\u003c\\u007f\xc3\xa9?\"")));
    ArenaRelease(json.arena);

    u8 *a = PushArrayNoZero(arena, u8, 100000);
    memset(a, 'a', 100000);
    u32 sizes[] = { 0, 509, 510, 511, 512, 513, 100000 };
    for (u32 i = 0; i < ArrayCount(sizes); i++) {
        Out o = OutMake();
        OutF(&o, "%.*s|", (int)sizes[i], (char *)a);
        String8 s = OutString(&o);
        CHECK(s.size == sizes[i] + 1 && s.str[sizes[i]] == '|');
        ArenaRelease(o.arena);
    }
}

/* an agent's question on its way to a window and back, and what must not come through */
static void test_desk(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    Settings_Set("state", Str8C(dir));
    Desk one, two;
    MapReader me, other;
    CHECK(Desk_Open(&one) && Desk_Open(&two) && Reader_Open(&me, arena) && Reader_Open(&other, arena));
    CHECK(!Str8Match(one.id, two.id) && !Str8Match(me.id, other.id) && !Str8Match(me.word, other.word));
    CHECK((OS_StatPath(Desk_Dir(arena)).mode & 077) == 0);
    u32 count;
    Desks_List(arena, me.id, &count);
    CHECK(count == 2);

    /* it comes whole, to the window it was for, once */
    MapAsk ask = { .reader = me.id,
                   .word = me.word,
                   .from = Str8Lit("claude"),
                   .tool = Str8Lit("read"),
                   .place = Str8Lit("a\tb\nc"),
                   .key = Str8Lit("k\\"),
                   .pass = Str8Lit("ba9876543210"),
                   .page = 3 };
    MapAsk got;
    String8 how = { 0 }, text = { 0 };
    AskPart part = { 0xfedcba9876543210, 7 };
    CHECK(!Desk_Next(&one, arena, &got));
    String8 number = Desk_Ask(arena, one.id, &ask);
    CHECK(number.size && !Desk_Took(one.id, number) && !Desk_Next(&two, arena, &got));
    CHECK(Desk_Next(&one, arena, &got) && Desk_Took(one.id, number) && !Desk_Next(&one, arena, &ask));
    CHECK_STR(got.place, "a\tb\nc");
    CHECK_STR(got.key, "k\\");
    CHECK_STR(got.pass, "ba9876543210");
    CHECK(got.page == 3 && got.line == 0 && Str8Match(got.number, number) && !got.why.size);
    CHECK(!Desk_Fetch(arena, one.id, number, &how, &part, &text));
    CHECK(Desk_Answer(&one, &got, "ok", part, Str8Lit("two\nlines")));
    CHECK(!Desk_Fetch(arena, two.id, number, &how, &part, &text));
    part = (AskPart){ 0 };
    CHECK(Desk_Fetch(arena, one.id, number, &how, &part, &text) &&
          !Desk_Fetch(arena, one.id, number, &how, &part, &text));

    CHECK(part.what == 0xfedcba9876543210 && part.says == 7);

    /* another's word, or another's id, is somebody else: nobody's yes is for them */
    ask = got;
    u64 mine = Desk_Key(&ask);
    ask.word = other.word;
    CHECK(Desk_Key(&ask) != mine);
    ask = got;
    ask.reader = other.id;
    CHECK(Desk_Key(&ask) != mine);
    /* nor is it for another session of the same program (/clear), which the window knows to be the same program */
    ask = got;
    ask.session = Str8Lit("another");
    CHECK(Desk_Key(&ask) != mine && Desk_Program(&ask) == Desk_Program(&got));

    /* a yes taken back takes the answers with it that were not fetched: his that had it, and only what says something */
    ask = got;
    MapAsk his = got;
    his.reader = other.id;
    his.word = other.word;
    his.number = Desk_Ask(arena, one.id, &his);
    ask.number = Desk_Ask(arena, one.id, &ask);
    MapAsk refused = got;
    refused.number = Desk_Ask(arena, one.id, &refused);
    Desk_Answer(&one, &ask, "ok", part, Str8Lit("secret"));
    Desk_Answer(&one, &his, "ok", part, Str8Lit("his"));
    Desk_Answer(&one, &refused, "no", part, Str8(0, 0));
    Desk_Sweep(&one, 0); /* none is old */
    CHECK(one.answer_count == 4);
    Desk_Sweep(&one, mine);
    CHECK(!Desk_Fetch(arena, one.id, ask.number, &how, &part, &text));
    CHECK(Desk_Fetch(arena, one.id, refused.number, &how, &part, &text) && Str8Match(how, Str8Lit("no")));
    CHECK(Desk_Fetch(arena, one.id, his.number, &how, &part, &text) && Str8Match(text, Str8Lit("his")));

    /* what is no question, or is of a program that doesn't run, is taken away and not answered */
    String8 stray = Str8F(arena, "%.*s/%.*s.q-0123456789ab", Str8Expand(Desk_Dir(arena)), Str8Expand(two.id));
    char const *bad[] = { "", "ask\t1\n", "ask\t2\ntool\tmaps\n",
                          "ask\t1\nreader\t../../../../x\nword\t0123456789ab\ntool\tmaps\n",
                          "ask\t1\nreader\t0123456789ab\nword\t0123456789ab\ntool\tmaps\n" };
    for (u32 i = 0; i < ArrayCount(bad); i++) {
        CHECK(OS_FileWritePrivate(stray, Str8C(bad[i])) && !Desk_Next(&two, arena, &got));
        CHECK(OS_StatPath(stray).kind == OS_Kind_None);
    }
    CHECK(!Desk_Ask(arena, Str8Lit("../inbox"), &ask).size);

    /* the agent's program ends, and so does what was allowed to it (the window asks this) */
    CHECK(Reader_Runs(me.id));
    Reader_Close(&me);
    CHECK(!Reader_Runs(me.id) && Reader_Runs(other.id));

    /* a window killed with an answer and a question unread: whoever looks next takes them away */
    ask = his;
    Desk_Ask(arena, one.id, &ask);
    ask.number = Str8Lit("aaaaaaaaaaaa");
    Desk_Answer(&one, &ask, "ok", part, Str8Lit("left behind"));
    OS_LockDrop(one.lock);
    String8 *ids = Desks_List(arena, other.id, &count);
    CHECK(count == 1 && Str8Match(ids[0], two.id));
    Desk_Close(&two);
    Desk_Close(&two); /* twice is once */
    Reader_Close(&other);
    CHECK(OS_DirListKinds(arena, Desk_Dir(arena)).count == 0);
    ArenaRelease(one.arena);
    Settings_Set("state", Str8(0, 0));
}

/* a stand-in for lopan-agent, which says only its version */
static void agent_that_says(Arena *arena, String8 path, char const *version) {
    OS_MakeDirs(Str8PathDir(path));
    OS_Remove(path); /* (another file, as after an update) */
    CHECK(OS_FileWrite(path, Str8F(arena, "#!/bin/sh\necho 'lopan-agent %s (protocol 3)'\n", version)));
    CHECK(chmod((char *)Str8CStr(arena, path), 0755) == 0);
}

/* setup has been run: that counts only as long as the program its hook names is there, and can wait */
static void test_claude_there(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    String8 path_was = Str8Copy(arena, OS_Env("PATH")), conf_was = Str8Copy(arena, OS_Env("CLAUDE_CONFIG_DIR"));
    String8 settings = Str8F(arena, "%s/settings.json", dir), bin = Str8F(arena, "%s/bin", dir);
    setenv("CLAUDE_CONFIG_DIR", dir, 1);
    setenv("PATH", (char *)Str8CStr(arena, Str8F(arena, "%.*s:/usr/bin:/bin", Str8Expand(bin))), 1);
    CHECK(Claude_There() == Claude_NotSetUp);
    OS_FileWrite(settings,
                 Str8Lit("{\"hooks\":{\"Stop\":[{\"hooks\":[{\"command\":\"lopan-agent hook --from claude\"}]}]}}"));
    CHECK(Claude_There() == Claude_NotSetUp); /* (its older hooks alone) */

    /* the program as setup writes it: the word, a path, one the shell needs quotes for */
    char const *files[] = { "bin/lopan-agent", "here/lopan-agent", "it's \"mine\"/lopan-agent" };
    char const *words[] = { "lopan-agent", "%s/here/lopan-agent", "'%s/it'\\\\''s \\\"mine\\\"/lopan-agent'" };
    for (u32 i = 0; i < ArrayCount(files); i++) {
        String8 file = Str8F(arena, "%s/%s", dir, files[i]), word = Str8C(words[i]);
        usize at = Str8FindSubstr(word, Str8Lit("%s"));
        if (at != STR8_NOT_FOUND)
            word =
                Str8F(arena, "%.*s%s%.*s", Str8Expand(Str8Prefix(word, at)), dir, Str8Expand(Str8Skip(word, at + 2)));
        OS_FileWrite(
            settings,
            Str8F(
                arena,
                "{\"a\":\"b\",\"hooks\":{\"Stop\":[{\"hooks\":[{\"command\": \"%.*s hook --wait --from claude\"}]}]}}",
                Str8Expand(word)));
        CHECK(Claude_There() == Claude_Stale); /* gone */
        agent_that_says(arena, file, "0.9.0");
        CHECK(Claude_There() == Claude_Stale); /* too old */
        agent_that_says(arena, file, "0.11.0");
        CHECK(Claude_There() == Claude_SetUp && Claude_There() == Claude_SetUp);
        agent_that_says(arena, file, "0.10.1");
        CHECK(Claude_There() == Claude_Stale);
        agent_that_says(arena, file, "1.0.0");
        CHECK(Claude_There() == Claude_SetUp);
        agent_that_says(arena, file, LOPAN_VERSION);
        CHECK(Claude_There() == Claude_SetUp);
        OS_Remove(file);
        CHECK(Claude_There() == Claude_Stale);
    }
    setenv("PATH", (char *)Str8CStr(arena, path_was), 1);
    if (conf_was.size)
        setenv("CLAUDE_CONFIG_DIR", (char *)Str8CStr(arena, conf_was), 1);
    else
        unsetenv("CLAUDE_CONFIG_DIR");
}

/* the mailbox of a session whose hooks read it one after the other: it began when the first did, whatever they say */
static void test_mailbox_stays(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    Settings_Set("state", Str8C(dir));
    SessionsOf map = { .folders = Str8Lit("/p") };
    AgentSession s = {
        .from = Str8Lit("claude"), .root = Str8Lit("/p"), .started = 50, .pid = (u32)getpid(), .takes = b_true
    };
    for (u32 k = 0; k < 3; k++, s.started += 10) {
        Mailbox box;
        CHECK(Mailbox_Stay(&box, arena, &s));
        s.stays = b_true;
        for (u32 again = 0; again < 2; again++) {
            AgentSession *all;
            u32 left_out, n = Sessions_List(arena, &map, &all, &left_out);
            CHECK(n == 1 && all[0].started == 50 && all[0].can == Session_Can);
            CHECK(Mailbox_Whose(&box, &s)); /* (it does something else now) */
        }
        Mailbox_Leave(&box);
    }
    Settings_Set("state", Str8(0, 0));
}

/* only one that ran long before its first hook, with no lopan-agent under it, or that may be its own, has no tools */
static void test_no_tools(void) {
    AgentSession s = { .pid = 10, .started = 1000, .root = Str8Lit("/p"), .stays = b_true, .takes = b_true };
    OS_Program before[] = { { 10, 1, 500, Str8Lit("/p") }, { 20, 1, 900, Str8Lit("/p") } };
    OS_Program with[] = { { 10, 1, 101, Str8Lit("/p") }, { 20, 1, 900, Str8Lit("/p") } };
    CHECK(Session_HasNoTools(&s, before, 2, 0, 0, 1100));
    CHECK(!Session_HasNoTools(&s, with, 2, 0, 0, 1100));       /* its hook came as it started: the tools may be late */
    CHECK(!Session_HasNoTools(&s, before + 1, 1, 0, 0, 1100)); /* it isn't seen */
    CHECK(!Session_HasNoTools(&s, 0, 0, 0, 0, 1100));
    OS_Program own = { 11, 10, 499, Str8Lit("/elsewhere") }, others = { 21, 20, 499, Str8Lit("/p") },
               nobodys = { 31, 30, 499, Str8Lit("/p") }, far = { 31, 30, 499, Str8Lit("/q") };
    CHECK(!Session_HasNoTools(&s, before, 2, &own, 1, 1100)); /* an older one, which is not in the list */
    CHECK(Session_HasNoTools(&s, before, 2, &others, 1, 1100));
    CHECK(!Session_HasNoTools(&s, before, 2, &nobodys, 1, 1100)); /* (started by a script: may be its own) */
    CHECK(Session_HasNoTools(&s, before, 2, &far, 1, 1100));
}

static void test_sessions(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    Settings_Set("state", Str8C(dir));
    AgentSession one = { .session = Str8Lit("s-1"),
                         .name = Str8Lit("the inbox\tand more"),
                         .from = Str8Lit("claude"),
                         .root = Str8Lit("/some/project"),
                         .started = 10,
                         .takes = b_true };
    AgentSession two = {
        .from = Str8Lit("claude"), .root = Str8Lit("/some/project/src"), .started = 20, .takes = b_true
    };
    AgentSession else_where = {
        .from = Str8Lit("claude"), .root = Str8Lit("/some/project-2"), .started = 30, .takes = b_true
    };
    Mailbox a, b, c;
    CHECK(Mailbox_Open(&a, arena, &one) && Mailbox_Open(&b, arena, &two) && Mailbox_Open(&c, arena, &else_where));
    AgentSession *all;
    SessionsOf map = { .folders = Str8Lit("/some/project") };
    u32 left_out, n = Sessions_List(arena, &map, &all, &left_out);
    CHECK(n == 3 && !left_out);
    if (n == 3) { /* all of them, its own first; a project whose name begins the same is another */
        CHECK(all[0].belongs && all[1].belongs && !all[2].belongs && Str8Match(all[2].id, c.id));
        CHECK(Str8Match(all[0].id, b.id) && Str8Match(all[1].id, a.id)); /* the last one started first */
        CHECK_STR(all[1].session, "s-1");
        CHECK_STR(all[1].name, "the inbox\tand more");
        CHECK_STR(all[1].root, "/some/project");
    }
    /* who runs in a folder, or under it, for who only asks that */
    CHECK(Agent_RunsIn(Str8Lit("/some/project")) == Agent_Connected &&
          Agent_RunsIn(Str8Lit("/some")) == Agent_Connected);
    CHECK(Agent_RunsIn(Str8Lit("/some/proj")) < Agent_Runs &&
          Agent_RunsIn(Str8Lit("/some/project/src/deep")) < Agent_Runs);
    map.folders = Str8Lit("/some/project/src/deep");
    CHECK(Sessions_List(arena, &map, &all, &left_out) == 3 && all[1].belongs &&
          !all[2].belongs); /* they work around it */
    /* a map of something else: nobody belongs to it, or to the folders it names; the one last written to comes next */
    map.folders = Str8(0, 0);
    CHECK(Sessions_List(arena, &map, &all, &left_out) == 3 && !all[0].belongs && Str8Match(all[0].id, c.id));
    map.last = Str8Lit("s-1");
    CHECK(Sessions_List(arena, &map, &all, &left_out) == 3 && all[0].last && Str8Match(all[0].id, a.id) &&
          !all[1].last);
    map.folders = Str8Lit("/\n/other\n/some/project-2");
    CHECK(Sessions_List(arena, &map, &all, &left_out) == 3 && all[0].belongs && Str8Match(all[0].id, c.id) &&
          !all[1].belongs && all[1].last); /* (`/` says nothing) */
    CHECK(!Session_Last(arena, Str8Lit("/some/map")).size);
    Session_SetLast(Str8Lit("/some/map"), Str8Lit("s-1"));
    CHECK_STR(Session_Last(arena, Str8Lit("/some/map")), "s-1");
    CHECK(!Session_Last(arena, Str8Lit("/some/map2")).size);
    CHECK_STR(Session_Number(arena, a.id), "s-1");
    CHECK_STR(Mailbox_Of(arena, Str8Lit("s-1")), (char *)Str8CStr(arena, a.id));
    CHECK(!Mailbox_Of(arena, Str8Lit("s-9")).size && !Mailbox_Of(arena, Str8(0, 0)).size);
    /* one that takes no mail is there, after those that do, and nothing is written to it; but not beside one that the same
     * agent runs and that does */
    Mailbox d, e;
    AgentSession none = { .from = Str8Lit("other"), .root = Str8Lit("/some/project"), .started = 90, .pid = 77 };
    AgentSession takes = none;
    takes.takes = b_true;
    map = (SessionsOf){ .folders = Str8Lit("/some/project") };
    CHECK(Mailbox_Open(&d, arena, &none));
    n = Sessions_List(arena, &map, &all, &left_out);
    CHECK(n == 4 && Str8Match(all[3].id, d.id) && all[3].can == Session_TakesNone && all[3].belongs &&
          all[0].can == Session_Can);
    CHECK(!Session_Write(d.id, (UserMsg){ .number = 1, .text = Str8Lit("no") }));
    CHECK(Mailbox_Open(&e, arena, &takes));
    n = Sessions_List(arena, &map, &all, &left_out);
    CHECK(n == 4 && Str8Match(all[0].id, e.id));
    Mailbox_Close(&d);
    Mailbox_Close(&e);

    UserMsg m = {
        .number = 7, .root = Str8Lit("/some"), .place = Str8Lit("src/a.c#main"), .text = Str8Lit("why\nis this\there?")
    };
    CHECK(Session_Write(a.id, m));
    UserMsg got;
    CHECK(!Mailbox_Next(&b, b_true, &got) && !Mailbox_Next(&c, b_true, &got));
    b32 came = Mailbox_Next(&a, b_true, &got);
    CHECK(came);
    if (came) {
        CHECK(got.number == 7 && got.time > 1700000000);
        CHECK_STR(got.root, "/some");
        CHECK_STR(got.place, "src/a.c#main");
        CHECK_STR(got.text, "why\nis this\there?");
        CHECK(!got.desk.size);
    }
    UserMsg found;
    CHECK(Mail_Find(arena, a.id, 7, &found) &&
          Str8Match(found.root, Str8Lit("/some"))); /* handed on, it is still known */
    CHECK(!Mail_Find(arena, a.id, 6, &found) && !found.root.size && !Mail_Find(arena, b.id, 7, &found) &&
          !Mail_Find(arena, a.id, 0, &found) && !Mail_Find(arena, Str8Lit("../../../etc"), 7, &found));
    CHECK(!Mailbox_Next(&a, b_true, &got));                         /* once */
    OS_FileAppend(a.mail, Str8Lit("write\t1\t8\t/some\t\t\t\tha")); /* half a line waits for its end */
    CHECK(!Mailbox_Next(&a, b_true, &got));
    OS_FileAppend(a.mail, Str8Lit("lf\t.\nsay\t1\tclaude\t\tno mail\t.\n"));
    CHECK(Mailbox_Next(&a, b_true, &got) && got.number == 8 && Str8Match(got.text, Str8Lit("half")));
    CHECK(!Mailbox_Next(&a, b_true, &got)); /* that one was no mail */
    m.number = 9;
    CHECK(Session_Write(a.id, m) && !Mailbox_Next(&a, b_false, &got)); /* it waits while the session works */
    CHECK(Mailbox_Next(&a, b_true, &got) && got.number == 9 && got.kind == Mail_Write);
    m.kind = Mail_Now;
    m.number = 10;
    CHECK(Session_Write(a.id, m) && Mailbox_Next(&a, b_false, &got) && got.kind == Mail_Now); /* this one doesn't */

    /* one that is held is taken back, and that is said; another sent all the same after all, before the first */
    m.kind = Mail_Write;
    for (m.number = 20; m.number < 23; m.number++)
        CHECK(Session_Write(a.id, m));
    CHECK(!Mailbox_Next(&a, b_false, &got));
    m.kind = Mail_Drop;
    m.number = 21;
    CHECK(Session_Write(a.id, m) && Mailbox_Next(&a, b_false, &got) && got.kind == Mail_Drop && got.number == 21);
    CHECK_STR(got.root, "/some"); /* to whom that is said */
    m.kind = Mail_Now;
    m.number = 22;
    CHECK(Session_Write(a.id, m) && Mailbox_Next(&a, b_false, &got) && got.kind == Mail_Now && got.number == 22);
    CHECK(!Mailbox_Next(&a, b_false, &got) && Mailbox_Next(&a, b_true, &got) && got.number == 20);
    m.kind = Mail_Drop;
    CHECK(Session_Write(a.id, m) && !Mailbox_Next(&a, b_true, &got)); /* handed on already */
    m.kind = Mail_Now;                                                /* clicked just as it was: not twice */
    CHECK(Session_Write(a.id, m) && !Mailbox_Next(&a, b_true, &got));
    CHECK(Session_Write(a.id, m) && !Mailbox_Next(&a, b_true, &got));
    m.kind = Mail_Write;
    m.number = 31;
    /* what a full disk cut short is no message, and no part of the next */
    OS_FileAppend(a.mail, Str8Lit("write\t1\t30\t/some\t\t\tplease do not dele"));
    CHECK(Session_Write(a.id, m) && Mailbox_Next(&a, b_true, &got) && got.number == 31);
    CHECK_STR(got.text, "why\nis this\there?");
    CHECK(!Mailbox_Next(&a, b_true, &got));
    UserMsg *waits;
    CHECK(Mail_Waiting(arena, a.id, Str8Lit("/r"), &waits) == 0);
    /* sent again after a lost connection, while the first is still held: one message, with the words it had first */
    m = (UserMsg){ .number = 33, .root = Str8Lit("/r"), .text = Str8Lit("once") };
    CHECK(Session_Write(a.id, m) && !Mailbox_Next(&a, b_false, &got));
    CHECK(Session_Write(a.id, m) && Mail_Waiting(arena, a.id, Str8Lit("/r"), &waits) == 1);
    CHECK(waits[0].number == 33 && Str8Match(waits[0].text, Str8Lit("once")));
    CHECK(Mail_Waiting(arena, a.id, Str8Lit("/elsewhere"), &waits) == 0);
    CHECK(Mailbox_Next(&a, b_true, &got) && got.number == 33);
    Mailbox_Handed(&a, 33, 1);
    CHECK(Mail_Waiting(arena, a.id, Str8Lit("/r"), &waits) == 0);
    CHECK(!Mailbox_Next(&a, b_true, &got));
    /* a lopan-agent of another version, that reads its mail otherwise, isn't written to */
    String8 about = Str8Cat2(arena, Str8Prefix(a.mail, a.mail.size - 5), Str8Lit(".about"));
    String8 was = OS_FileRead(arena, about);
    usize at_format = was.size - Str8Lit("2\t1\t0\n").size;
    OS_FileWrite(about, Str8Cat2(arena, Str8Prefix(was, at_format), Str8Lit("1\n")));
    CHECK(Sessions_List(arena, &map, &all, &left_out) == 3 && Str8Match(all[2].id, a.id) &&
          all[2].can == Session_OtherLopan && all[2].belongs);
    OS_FileWrite(about, was);
    CHECK(Sessions_List(arena, &map, &all, &left_out) == 3 && all[2].can == Session_Can);
    /* what was never whole goes, with the words in it */
    String8 half = Str8PathJoin(arena, Str8PathDir(a.mail), Str8Lit("0123456789ab.mail"));
    OS_FileAppend(half, Str8Lit("words"));
    Sessions_List(arena, &map, &all, &left_out);
    CHECK(OS_StatPath(half).kind == OS_Kind_None);

    /* another id, as after /clear: the mailbox is the same */
    one.session = Str8Lit("s-2");
    one.state = Str8Lit("rests");
    one.since = 40;
    m.number = 32;
    m.desk = Str8Lit("0123456789ab");
    m.pass = Str8Lit("ba9876543210");
    CHECK(Mailbox_Whose(&a, &one) && Session_Write(a.id, m) && Mailbox_Next(&a, b_true, &got));
    CHECK_STR(got.desk, "0123456789ab");
    CHECK_STR(got.pass, "ba9876543210");
    CHECK(Mail_Find(arena, a.id, 32, &found) && Str8Match(found.desk, m.desk));
    n = Sessions_List(arena, &map, &all, &left_out);
    CHECK(n == 3 && Str8Match(all[1].session, Str8Lit("s-2")) && Str8Match(all[1].state, Str8Lit("rests")) &&
          all[1].since == 40 && Str8Match(all[1].root, Str8Lit("/some/project")) && !all[0].state.size);
#if !defined(_WIN32)
    CHECK(OS_StatPath(a.mail).mode == 0600 && OS_StatPath(Str8PathDir(a.mail)).mode == 0700);
#endif

    /* ended: nothing is written to it, and nothing of it stays. One that ended without a word is found out by its lock */
    String8 gone = a.id;
    Mailbox_Close(&a);
    CHECK(!Session_Write(gone, m) && OS_StatPath(a.mail).kind == OS_Kind_None);
    OS_LockDrop(b.lock);
    CHECK(Sessions_List(arena, &map, &all, &left_out) == 1 && OS_StatPath(b.mail).kind == OS_Kind_None);
    CHECK(!Session_Write(Str8Lit("../../../etc"), m));
    Mailbox_Close(&c);
    OS_DirEntries left = OS_DirListKinds(arena, Str8PathDir(c.mail));
    CHECK(left.count == 1 &&
          Str8HasPrefix(left.names[0], Str8Lit("last-"))); /* which map was written from last stays */
    Settings_Set("state", Str8(0, 0));
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", dir);
}

/* the settings, config, state and cache of this run: never the user's own */
static char g_home[] = "/tmp/lopan-unit-home-XXXXXX";
static char g_settings_file[128];

/* ---- settings: kept in a file, read back ---- */

static void test_settings(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    String8 file = Str8PathJoin(arena, Str8C(dir), Str8Lit("settings"));
    setenv("LOPAN_SETTINGS", (char *)Str8CStr(arena, file), 1);
    Settings_Load();
    CHECK(Settings_Get("theme").size == 0);
    Settings_Set("theme", Str8Lit("dark"));
    Settings_Set("editor", Str8Lit("vi +{line} {file}"));
    Settings_Load();
    CHECK_STR(Settings_Get("theme"), "dark");
    CHECK_STR(Settings_Get("editor"), "vi +{line} {file}");
    Settings_Set("theme", Str8(0, 0));
    Settings_Load();
    CHECK(Settings_Get("theme").size == 0);
    /* the cache is where the settings say */
    Settings_Set("cache", Str8Lit("/tmp/lopan-unit-cache"));
    ArenaTemp t = ScratchGet(0, 0);
    CHECK_STR(OS_UserDir(t.arena, OS_Dir_Cache), "/tmp/lopan-unit-cache");
    ScratchRelease(t);
    Settings_Set("cache", Str8(0, 0));
    /* back to the run's own file (never unset: the next Settings_Set would write the user's) */
    setenv("LOPAN_SETTINGS", g_settings_file, 1);
    Settings_Load();
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", dir);
}

/* A worker reads the settings, the folders and the language while the window's thread reads them anew, again and again: it
 * finds them as they were or as they are, and never half of it. (A theme that is in both files is always there) */
typedef struct {
    i32 over;
    u32 reads, no_theme, other_dir, other_words;
} AnewReader;

static void *anew_reader(void *data) {
    AnewReader *r = data;
    while (!__atomic_load_n(&r->over, __ATOMIC_ACQUIRE)) {
        ArenaTemp t = ScratchGet(0, 0);
        r->no_theme += !Str8Match(Settings_Get("theme"), Str8Lit("dark"));
        String8 dir = OS_UserDir(t.arena, OS_Dir_Cache);
        r->other_dir += !Str8Match(dir, Str8Lit("/tmp/one")) && !Str8Match(dir, Str8Lit("/tmp/another/longer"));
        String8 word = TR("Search   /");
        r->other_words += !Str8Match(word, Str8Lit("one")) && !Str8Match(word, Str8Lit("another"));
        r->reads++;
        ScratchRelease(t);
    }
    ScratchThreadFree();
    return 0;
}

static void test_read_while_set_anew(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    String8 file = Str8F(arena, "%s/settings", dir);
    String8 said[2] = { Str8Lit("left select\ncache /tmp/one\ntheme dark\n"),
                        Str8Lit("cache /tmp/another/longer\nscale 1\nlines cut\ntheme dark\n") };
    OS_FileWrite(file, said[0]);
    OS_MakeDirs(Str8F(arena, "%s/i18n", dir));
    OS_FileWrite(Str8F(arena, "%s/i18n/xx.txt", dir), Str8Lit("# Xish\nSearch   /\tone\n"));
    OS_FileWrite(Str8F(arena, "%s/i18n/yy.txt", dir), Str8Lit("# Yish\nSearch   /\tanother\n"));
    setenv("LOPAN_HOME", dir, 1);
    setenv("LOPAN_SETTINGS", (char *)Str8CStr(arena, file), 1);
    Settings_Load();
    Tr_Load(Str8Lit("xx"));

    AnewReader r = { 0 };
    pthread_t thread;
    if (pthread_create(&thread, 0, anew_reader, &r) == 0) {
        for (u32 i = 1; i <= 300; i++) {
            OS_FileWrite(file, said[i % 2]);
            Settings_Load();
            Tr_Load(i % 2 ? Str8Lit("yy") : Str8Lit("xx"));
        }
        __atomic_store_n(&r.over, 1, __ATOMIC_RELEASE);
        pthread_join(thread, 0);
        CHECK(r.reads > 0);
        CHECK(r.no_theme == 0);
        CHECK(r.other_dir == 0);
        CHECK(r.other_words == 0);
    }
    unsetenv("LOPAN_HOME");
    Tr_Load(Str8Lit("en"));
    setenv("LOPAN_SETTINGS", g_settings_file, 1);
    Settings_Load();
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", dir);
}

/* ---- the window's words in another language ---- */

static void test_i18n(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir)
        return;
    String8 i18n = Str8F(arena, "%s/i18n", dir);
    OS_MakeDirs(i18n);
    OS_FileWrite(
        Str8F(arena, "%.*s/xx.txt", Str8Expand(i18n)),
        Str8Lit("# Xish\n# a note\nSearch   /\tXearch   /\n%u picked\tpicked: %u\nline one\\nand two\tL\\tT\n"));
    OS_FileWrite(Str8F(arena, "%.*s/yy.txt", Str8Expand(i18n)), Str8Lit("# Yish\n"));
    OS_FileWrite(Str8F(arena, "%.*s/aa.txt", Str8Expand(i18n)), Str8Lit("# Aish\n"));
    OS_FileWrite(Str8F(arena, "%.*s/order", Str8Expand(i18n)), Str8Lit("# order\nen\nyy\nxx\n"));
    setenv("LOPAN_HOME", dir, 1);
    Tr_Load(Str8Lit("xx"));
    CHECK(Str8Match(Tr_Language(), Str8Lit("xx")));
    CHECK(Str8Match(TR("Search   /"), Str8Lit("Xearch   /")));
    CHECK(Str8Match(TR("not in the file"), Str8Lit("not in the file"))); /* missing: as it is */
    char buf[64];
    snprintf(buf, sizeof(buf), TRF("%u picked"), 3u);
    CHECK(strcmp(buf, "picked: 3") == 0);
    CHECK(Str8Match(TR("line one\nand two"), Str8Lit("L\tT"))); /* \n and \t written so */
    /* the system's: xx_ZZ.UTF-8 is xx-ZZ, and failing that xx */
    setenv("LANG", "xx_ZZ.UTF-8", 1);
    unsetenv("LC_ALL");
    unsetenv("LC_MESSAGES");
    unsetenv("LANGUAGE");
    Tr_Load(Str8(0, 0));
    CHECK(Str8Match(Tr_Language(), Str8Lit("xx")));
    setenv("LANG", "C.UTF-8", 1);
    Tr_Load(Str8(0, 0));
    CHECK(Str8Match(Tr_Language(), Str8Lit("en")));
    CHECK(Str8Match(TR("Search   /"), Str8Lit("Search   /")));
    /* English first, then as the order says, then the rest by code */
    String8 codes[8], names[8];
    u32 n = Tr_Languages(arena, codes, names, 8);
    CHECK(n == 4);
    if (n == 4) {
        CHECK(Str8Match(codes[0], Str8Lit("en")) && Str8Match(codes[1], Str8Lit("yy")) &&
              Str8Match(codes[2], Str8Lit("xx")) && Str8Match(codes[3], Str8Lit("aa")));
        CHECK(Str8Match(names[2], Str8Lit("Xish")));
    }
    unsetenv("LOPAN_HOME");
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", dir);
}

/* ---- a source elsewhere that goes quiet: ending its connection ends the wait ---- */

/* the project that tests/test-source.c has for a map written here, on the remote `name`. `words`: its own, a tab before each */
static Project *open_made_up(Arena *arena, char const *dir, char const *name, char const *words, String8 map) {
    char setting[80];
    String8 at = Str8PathJoin(arena, Str8C(dir), Str8C(name)), error;
    OS_FileWrite(at, map);
    Out place = OutMake();
    OutStr(&place, at);
    OutStr(&place, Str8C(words));
    snprintf(setting, sizeof(setting), "remote.%s", name);
    Settings_Set(setting, Str8Lit("env"));
    snprintf(setting, sizeof(setting), "remote.%s.lopan", name);
    Settings_Set(setting, Str8Lit("dist/test-source"));
    Project *p = Proj_OpenRemote(Str8(0, 0), Str8C(name), OutString(&place), Str8(0, 0), Proj_Quiet, 0, arena, &error);
    ArenaRelease(place.arena);
    return p;
}

static Project *g_quiet;

static void on_alarm(int sig) {
    (void)sig;
    Proj_Interrupt(g_quiet); /* only kill(): fine in a signal handler */
}

static void test_remote_interrupt(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX", cmd[64];
    char *dir = mkdtemp(tmpl);
    CHECK(dir != 0);
    if (!dir)
        return;
    g_quiet = open_made_up(arena, dir, "quiet", "", Str8Lit("n\t.\t\tdir\t\t0\t0\tquiet\n"));
    CHECK(g_quiet != 0);
    if (!g_quiet)
        return;
    OS_FileWrite(Str8PathJoin(arena, Str8C(dir), Str8Lit("quiet.answer")), Str8Lit("refresh silent\n"));
    signal(SIGALRM, on_alarm);
    alarm(1);
    u64 t0 = OS_NowMs();
    b32 changed = Proj_Refresh(g_quiet); /* never answered: until the alarm ends it */
    u64 waited = OS_NowMs() - t0;
    CHECK(!changed);
    CHECK(waited < 10000);
    Proj_Close(g_quiet);
    Settings_Set("remote.quiet", Str8(0, 0));
    Settings_Set("remote.quiet.lopan", Str8(0, 0));
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    CHECK(system(cmd) == 0);
}

/* ---- a page (lopan_page) ---- */

static PagePos pos(u32 line, u32 col) {
    PagePos p = { line, col };
    return p;
}

#define S8(s)              { .size = sizeof(s) - 1, .str = (u8 *)(s) } /* a String8 in a static initializer */
#define CHECK_POS(p, l, c) CHECK((p).line == (l) && (p).col == (c))

/* a hex page, as a source of memory might send one: a header with no cells, two rows
 * of two bytes each (hex, then the character), a folded line between */
static void make_hex_page(Arena *arena, Page *page) {
    /* a span that is a cell: its place, key and note */
#define CELL(l, c, n, k, text)                                                                                         \
    {                                                                                                                  \
        .line = l, .col = c, .len = n, .key = S8(k), .note = S8(text)                                                  \
    }
    static TextSpan spans[] = {
        /* sent out of order, as a source may; a byte's note only on its hex cell */
        CELL(4, 4, 2, "+2", "byte 2"),  CELL(2, 1, 2, "+0", "byte 0"), CELL(2, 7, 1, "+0", ""),
        CELL(2, 4, 2, "f1", "a field"), CELL(2, 8, 1, "f1", ""),       CELL(4, 1, 2, "+1", "byte 1"),
        CELL(4, 7, 1, "+1", ""),        CELL(4, 8, 1, "+2", ""),       CELL(9, 1, 2, "past", "off the page"),
    };
#undef CELL
    PageAnswer a = { 0 };
    a.text = Str8Lit("head\n41 42 AB\n* folded\n43 44 CD\n");
    a.spans = spans;
    a.span_count = ArrayCount(spans);
    Page_Make(page, arena, &a);
}

/* ---- a trail: links taken by hand, one after another ---- */

/* the index a trail is looked for in, in these tests: the ids that are there */
typedef struct {
    char const *ids[8];
    u32 count;
} TrailIndex;

static u32 trail_index_find(void *ctx, String8 id) {
    TrailIndex *ix = ctx;
    for (u32 i = 0; i < ix->count; i++)
        if (Str8Match(Str8C(ix->ids[i]), id))
            return i;
    return NODE_NONE;
}

static void test_trail(void) {
    Trail trail = { 0 };
    Trail *t = &trail;
#define TAKE(from, to) Trail_Take(t, Str8Lit(from), Str8Lit("d\n."), Str8Lit(to), Str8Lit("d\n."), Str8Lit("calls"), 0)

    /* the first link taken starts it: where it was taken from is step 0 */
    CHECK(TAKE("a", "b") == Trail_Stepped);
    CHECK(t->count == 2 && t->at == 1);
    CHECK_STR(t->steps[0].id, "a");
    CHECK_STR(t->steps[0].link, "");
    CHECK_STR(t->steps[1].id, "b");
    CHECK_STR(t->steps[1].link, "calls");
    TAKE("b", "c");
    TAKE("c", "d");
    CHECK(t->at == 3);
    CHECK(Trail_Find(t, Str8Lit("c")) == 2);
    CHECK(Trail_Find(t, Str8Lit("zz")) == NODE_NONE);

    /* back: the steps gone back from stay; the next one taken again is just gone to */
    CHECK(Trail_Back(t) && t->at == 2 && t->count == 4);
    CHECK(Trail_Back(t) && t->at == 1);
    CHECK(TAKE("b", "c") == Trail_Stepped);
    CHECK(t->at == 2 && t->count == 4);
    /* another way taken from there: what came after is replaced */
    CHECK(Trail_Back(t) && t->at == 1);
    CHECK(TAKE("b", "x") == Trail_Stepped);
    CHECK(t->count == 3 && t->at == 2);
    CHECK_STR(t->steps[2].id, "x");
    CHECK(Trail_Find(t, Str8Lit("d")) == NODE_NONE);

    /* to a step by its place in the list, the others kept */
    CHECK(Trail_Go(t, 0) && t->at == 0 && t->count == 3);
    CHECK(!Trail_Go(t, 3));
    CHECK(!Trail_Back(t)); /* at its start */
    CHECK(Trail_Go(t, 2));

    /* a ring: a link to an earlier step goes there, every step is kept, and its link with them */
    CHECK(TAKE("x", "a") == Trail_Ring);
    CHECK(t->count == 3 && t->at == 0);
    CHECK(t->ring && t->ring_from == 2 && t->ring_to == 0);
    CHECK_STR(t->ring_link, "calls");
    /* back from a ring: to where its link was taken, then step by step */
    CHECK(Trail_Back(t) && t->at == 2);
    CHECK(Trail_Back(t) && t->at == 1);
    /* another way from before the ring's start: the ring goes with what is replaced */
    CHECK(TAKE("b", "y") == Trail_Stepped);
    CHECK(!t->ring && t->count == 3);

    /* a link taken from somewhere that is not the current step starts another trail */
    CHECK(TAKE("q", "r") == Trail_Stepped);
    CHECK(t->count == 2 && t->at == 1);
    CHECK_STR(t->steps[0].id, "q");

    /* a step gone back from, further on than the next one: a link to it is a new step, not a ring.
     * (It is ahead on a way that was left, and goes with what the new step replaces.) */
    Trail_Clear(t);
    TAKE("a", "b");
    TAKE("b", "c");
    TAKE("c", "d");
    CHECK(Trail_Go(t, 0) && t->at == 0 && t->count == 4);
    CHECK(TAKE("a", "c") == Trail_Stepped);
    CHECK(!t->ring);
    CHECK(t->count == 2 && t->at == 1);
    CHECK_STR(t->steps[1].id, "c");

    /* full: said, and nothing changes */
    Trail_Clear(t);
    CHECK(t->count == 0);
    char names[TRAIL_MAX + 4][8];
    for (u32 i = 0; i < TRAIL_MAX + 4; i++)
        snprintf(names[i], sizeof(names[i]), "n%u", i);
    TrailTook took = Trail_Stepped;
    for (u32 i = 0; i + 1 < TRAIL_MAX + 4; i++) {
        String8 from = t->count ? t->steps[t->at].id : Str8C(names[0]);
        took = Trail_Take(t, from, Str8(0, 0), Str8C(names[i + 1]), Str8(0, 0), Str8Lit("uses"), 0);
    }
    CHECK(took == Trail_Full);
    CHECK(t->count == TRAIL_MAX && t->at == TRAIL_MAX - 1);
    CHECK_STR(t->steps[0].id, names[0]);
    CHECK_STR(t->steps[t->at].id, names[TRAIL_MAX - 1]);

    /* a step whose place is gone from the index is where what it was in is; back, it is itself again */
    Trail_Clear(t);
    Trail_Take(t, Str8Lit("d/a#f"), Str8Lit("d/a\nd\n."), Str8Lit("d/b#g"), Str8Lit("d/b\nd\n."), Str8Lit("calls"), 1);
    CHECK(t->steps[1].against);
    b32 gone;
    TrailIndex all = { { ".", "d", "d/a", "d/a#f", "d/b", "d/b#g" }, 6 };
    CHECK(Trail_Where(t, 0, trail_index_find, &all, &gone) == 3 && !gone);
    TrailIndex dropped = { { ".", "d", "d/b", "d/b#g" }, 4 };
    CHECK(Trail_Where(t, 0, trail_index_find, &dropped, &gone) == 1 && gone); /* d: the nearest still there */
    CHECK(Trail_Where(t, 1, trail_index_find, &dropped, &gone) == 3 && !gone);
    TrailIndex empty = { { 0 }, 0 };
    CHECK(Trail_Where(t, 0, trail_index_find, &empty, &gone) == NODE_NONE && gone);
    CHECK(Trail_Where(t, 0, trail_index_find, &all, &gone) == 3 && !gone);
    CHECK(Trail_Where(t, 9, trail_index_find, &all, &gone) == NODE_NONE);
#undef TAKE
}

/* the settings file with one key changed: the rest stays as its owner wrote it */
static void test_settings_edit(Arena *arena) {
    char const *file = "# mine\n"
                       "\n"
                       "  theme\t  dark   \n"
                       "editor    nvim +{line} {file}\n"
                       "# a note\n"
                       "odd.key  what lopan doesn't know\n"
                       "theme light\n";
    String8 text = Str8C(file);
#define EDIT(key, value) Settings_Edit(arena, text, Str8Lit(key), Str8Lit(value))

    /* a value replaced on its own line, with its indent and the gap after the key */
    CHECK_STR(EDIT("editor", "vi"), "# mine\n"
                                    "\n"
                                    "  theme\t  dark   \n"
                                    "editor    vi\n"
                                    "# a note\n"
                                    "odd.key  what lopan doesn't know\n"
                                    "theme light\n");
    /* there twice: the first is the one read, so the one changed */
    CHECK_STR(EDIT("theme", "system"), "# mine\n"
                                       "\n"
                                       "  theme\t  system\n"
                                       "editor    nvim +{line} {file}\n"
                                       "# a note\n"
                                       "odd.key  what lopan doesn't know\n"
                                       "theme light\n");
    /* already so: the same text, the spaces after the value too */
    CHECK_STR(EDIT("theme", "dark"), file);
    /* a new one at the end */
    CHECK_STR(EDIT("scale", "1.5"), "# mine\n"
                                    "\n"
                                    "  theme\t  dark   \n"
                                    "editor    nvim +{line} {file}\n"
                                    "# a note\n"
                                    "odd.key  what lopan doesn't know\n"
                                    "theme light\n"
                                    "scale 1.5\n");
    /* taken away: its lines, and nothing else */
    CHECK_STR(EDIT("theme", ""), "# mine\n"
                                 "\n"
                                 "editor    nvim +{line} {file}\n"
                                 "# a note\n"
                                 "odd.key  what lopan doesn't know\n");
    CHECK_STR(EDIT("scale", ""), file);
    /* a comment that names the key is not the key */
    text = Str8Lit("#theme dark\n");
    CHECK_STR(EDIT("theme", "light"), "#theme dark\ntheme light\n");

    /* line ends as the file has them; a last line without one gets one before what is added */
    text = Str8Lit("a 1\r\nb 2\r\n");
    CHECK_STR(EDIT("b", "3"), "a 1\r\nb 3\r\n");
    CHECK_STR(EDIT("c", "4"), "a 1\r\nb 2\r\nc 4\r\n");
    /* a lone \r at the file's end ends no line: what is added stands on a line of its own; one too many is a space */
    text = Str8Lit("# a note\r");
    CHECK_STR(EDIT("c", "4"), "# a note\r\nc 4\n");
    text = Str8Lit("a 1\r\nb\r\r\n");
    CHECK_STR(EDIT("b", "3"), "a 1\r\nb 3\r\n");
    text = Str8Lit("a 1\n\rb 2\n");
    CHECK_STR(EDIT("b", "3"), "a 1\n\rb 3\n");
    text = Str8Lit("a 1\nb 2");
    CHECK_STR(EDIT("b", "3"), "a 1\nb 3");
    CHECK_STR(EDIT("c", "4"), "a 1\nb 2\nc 4\n");

    /* a file that was not there says what it is; taking away from nothing makes nothing */
    text = Str8(0, 0);
    CHECK(Str8HasPrefix(EDIT("a", "1"), Str8Lit("# lopan's settings")));
    CHECK(Str8FindSubstr(EDIT("a", "1"), Str8Lit("\na 1\n")) != STR8_NOT_FOUND);
    CHECK(EDIT("a", "").size == 0);
#undef EDIT
}

static void test_page(Arena *arena) {
    Page page;
    make_hex_page(arena, &page);

    /* lines: a last newline ends the last line */
    CHECK(page.lines == 4);
    CHECK(page.widest == 8);
    CHECK_STR(Page_Line(&page, 1), "head");
    CHECK_STR(Page_Line(&page, 4), "43 44 CD");
    CHECK(Page_Line(&page, 5).size == 0);
    CHECK(Page_Line(&page, 0).size == 0);

    /* cells: in order, the one off the page left out, notes shared by key */
    CHECK(page.cell_count == 8);
    CHECK_POS(pos(page.cells[0].line, page.cells[0].col), 2, 1);
    CHECK_POS(pos(page.cells[7].line, page.cells[7].col), 4, 8);
    CHECK(page.cells_from[1] == 0 && page.cells_from[2] == 0 && page.cells_from[3] == 4 && page.cells_from[4] == 4);
    u32 a_char = Page_CellAt(&page, pos(2, 7));
    CHECK(a_char != NODE_NONE);
    CHECK_STR(page.cells[a_char].note, "byte 0");
    CHECK_STR(page.cells[Page_CellAt(&page, pos(2, 8))].note, "a field");
    CHECK(Page_CellAt(&page, pos(2, 3)) == NODE_NONE);                     /* the space between */
    CHECK(Page_CellAt(&page, pos(1, 1)) == NODE_NONE);                     /* the header */
    CHECK(Page_CellAt(&page, pos(2, 2)) == Page_CellAt(&page, pos(2, 1))); /* inside a cell */
    u32 near = Page_CellNear(&page, 2, 12);
    CHECK(near != NODE_NONE && page.cells[near].col == 8);
    near = Page_CellNear(&page, 2, 6); /* as near 4-5 as 7: the first */
    CHECK(near != NODE_NONE && page.cells[near].col == 4);
    CHECK(Page_CellNear(&page, 3, 1) == NODE_NONE);

    /* the cursor: home, across, down over the folded line, off the ends */
    PagePos cur = Page_Home(&page, b_false);
    CHECK_POS(cur, 2, 1);
    CHECK_POS(Page_Home(&page, b_true), 4, 8);
    CHECK(Page_Step(&page, &cur, 1, 0) == 0);
    CHECK_POS(cur, 2, 4);
    CHECK(Page_Step(&page, &cur, 0, 1) == 0);
    CHECK_POS(cur, 4, 4);                     /* line 3 has no cells: passed over */
    CHECK(Page_Step(&page, &cur, 0, 1) == 1); /* past the last line: the next page */
    CHECK_POS(cur, 4, 4);
    cur = pos(2, 1);
    CHECK(Page_Step(&page, &cur, -1, 0) == -1);
    CHECK(Page_Step(&page, &cur, 0, -1) == -1); /* the header has none either */
    cur = pos(2, 8);
    CHECK(Page_Step(&page, &cur, 1, 0) == 0);
    CHECK_POS(cur, 4, 1); /* across, on to the next line with cells */

    /* selections: in either order, a cell at the end whole, lines joined */
    CHECK_STR(Page_Slice(&page, arena, pos(2, 1), pos(2, 4)), "41 42");
    CHECK_STR(Page_Slice(&page, arena, pos(2, 4), pos(2, 1)), "41 42");
    CHECK_STR(Page_Slice(&page, arena, pos(2, 1), pos(2, 3)), "41 "); /* the end on no cell: as it is */
    CHECK_STR(Page_Slice(&page, arena, pos(2, 7), pos(4, 2)), "AB\n* folded\n43");
    CHECK_STR(Page_Slice(&page, arena, pos(1, 3), pos(1, 99)), "ad");
    PagePos from, to;
    CHECK(Page_Word(&page, pos(3, 5), &from, &to));
    CHECK_POS(from, 3, 3);
    CHECK_POS(to, 3, 8);
    CHECK(!Page_Word(&page, pos(3, 2), &from, &to)); /* a space */
    CHECK_POS(Page_Clamp(&page, pos(9, 40)), 4, 8);

    /* spans that overlap: a pointer over two bytes is one span that leads
     * somewhere and says what it is; the bytes under it are cells with no
     * note of their own key, and take the pointer's. The narrowest cell at
     * a place is the one the cursor is on; a colour's span is only a colour */
    static TextSpan over[] = {
        { .line = 1, .col = 1, .len = 5, .note = S8("a pointer"), .dst = S8("there"), .page = 3 },
        { .line = 1, .col = 1, .len = 5, .key = S8("field"), .edit = S8("f:0") },
        { .line = 1, .col = 1, .len = 2, .key = S8("+0"), .has_class = 1, .cls = 4 },
        { .line = 1, .col = 4, .len = 2, .key = S8("+1"), .note = S8("its own") },
        { .line = 1, .col = 7, .len = 2, .has_class = 1, .cls = 2 },
    };
    PageAnswer overlapping = { .text = Str8Lit("41 42 AB"), .spans = over, .span_count = ArrayCount(over) };
    Page_Make(&page, arena, &overlapping);
    CHECK(page.cell_count == 3 && page.link_count == 1 && page.paint_count == 2);
    CHECK(page.links[0].len == 5 && page.links[0].page == 3);
    CHECK_STR(page.links[0].dst, "there");
    u32 byte0 = Page_CellAt(&page, pos(1, 1));
    CHECK_STR(page.cells[byte0].key, "+0"); /* the byte, not the field over it */
    CHECK_STR(page.cells[byte0].note, "a pointer");
    CHECK_STR(page.cells[Page_CellAt(&page, pos(1, 4))].note, "its own");
    u32 between = Page_CellAt(&page, pos(1, 3)); /* in the field, on no byte */
    CHECK_STR(page.cells[between].key, "field");
    CHECK_STR(page.cells[between].edit, "f:0");
    CHECK_STR(page.cells[between].note, ""); /* the pointer's span is no wider than the field */
    CHECK(Page_CellAt(&page, pos(1, 7)) == NODE_NONE);

    /* a page without cells: a letter across, a line down */
    PageAnswer plain = { .text = Str8Lit("ab\n\nxyz") };
    Page_Make(&page, arena, &plain);
    CHECK(page.lines == 3 && page.cell_count == 0);
    cur = Page_Home(&page, b_false);
    CHECK_POS(cur, 1, 1);
    Page_Step(&page, &cur, 1, 0);
    Page_Step(&page, &cur, 1, 0);
    CHECK_POS(cur, 1, 2); /* no further than its last letter */
    Page_Step(&page, &cur, 0, 1);
    CHECK_POS(cur, 2, 1); /* an empty line: column 1 */
    Page_Step(&page, &cur, 0, 1);
    CHECK(Page_Step(&page, &cur, 0, 1) == 1);
    CHECK_POS(Page_Home(&page, b_true), 3, 1);

    /* an empty page: one empty line */
    PageAnswer empty = { 0 };
    Page_Make(&page, arena, &empty);
    CHECK(page.lines == 1 && Page_Line(&page, 1).size == 0);
}

static void heard(int sig) {
    (void)sig;
}

/* A program started from here keeps nothing of ours but its stdin, stdout
 * and stderr: a descriptor left open in the parent, with no mark on it, is
 * not there in the child, by each way of starting one. */
static void test_children(Arena *arena) {
    int left_open = dup(1); /* not close-on-exec: as a library might leave one */
    CHECK(left_open > 2);
    char probe[200]; /* says whether it can write to that descriptor */
    snprintf(probe, sizeof(probe), "if (: >&%d) 2>/dev/null; then echo open; else echo closed; fi", left_open);

    /* run and waited for */
    String8 run_argv[] = { Str8Lit("sh"), Str8Lit("-c"), Str8C(probe) };
    i32 code = -1;
    String8 said = OS_Run(arena, run_argv, 3, Str8(0, 0), Str8(0, 0), b_true, &code);
    CHECK_STR(Str8Trim(said), "closed");

    /* it hears each signal that ends a program, whatever we do with ours: also from a thread that has them blocked */
    int const signals[] = { SIGTERM, SIGINT, SIGHUP, SIGPIPE };
    char const *const names[] = { "TERM", "INT", "HUP", "PIPE" };
    sigset_t all, mask_before;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &mask_before);
    for (u32 i = 0; i < ArrayCount(signals); i++) {
        void (*was)(int) = signal(signals[i], signals[i] == SIGPIPE ? SIG_IGN : heard);
        String8 ask[] = { Str8Lit("sh"), Str8Lit("-c"), Str8F(arena, "kill -%s $$; echo lives", names[i]) };
        CHECK_STR(OS_Run(arena, ask, 3, Str8(0, 0), Str8(0, 0), b_true, &code), "");
        CHECK(code != 0);
        signal(signals[i], was);
    }
    pthread_sigmask(SIG_SETMASK, &mask_before, 0);

    /* kept running, and talked to: its pipes are marked from the start, and it has not our descriptor */
    char probe_then_dot[260];
    snprintf(probe_then_dot, sizeof(probe_then_dot), "%s; echo .", probe);
    String8 proc_argv[] = { Str8Lit("sh"), Str8Lit("-c"), Str8C(probe_then_dot) };
    OS_Proc proc = OS_ProcStart(proc_argv, 3, Str8(0, 0), b_true);
    CHECK(proc.pid != 0);
    CHECK(fcntl(proc.in, F_GETFD) & FD_CLOEXEC);
    CHECK(fcntl(proc.out, F_GETFD) & FD_CLOEXEC);
    String8 answer = { 0 };
    CHECK(OS_ProcAsk(&proc, arena, Str8(0, 0), Str8Lit("."), &answer));
    CHECK_STR(Str8Trim(answer), "closed");

    /* started and not waited for (an editor): it writes what it found to a file */
    char found[300], probe_to_file[600];
    snprintf(found, sizeof(found), "%s/spawned", g_home);
    snprintf(probe_to_file, sizeof(probe_to_file), "(%s) > '%s.part' && mv '%s.part' '%s'", probe, found, found, found);
    String8 spawn_argv[] = { Str8Lit("sh"), Str8Lit("-c"), Str8C(probe_to_file) };
    CHECK(OS_Spawn(spawn_argv, 3, Str8(0, 0)));
    String8 wrote = { 0 };
    for (int tries = 0; tries < 200 && !wrote.size; tries++) {
        wrote = OS_FileRead(arena, Str8C(found));
        if (!wrote.size) {
            struct timespec a_moment = { 0, 10 * 1000 * 1000 };
            nanosleep(&a_moment, 0);
        }
    }
    CHECK_STR(Str8Trim(wrote), "closed");
    /* and it has neither end of the pipes to the program that is still running */
    OS_ProcStop(&proc);
    close(left_open);
}

/* the sender's session and the number answered stand beside the time: a reader of before reads the time as ever, and a line
 * of before has none */
static void test_inbox_session(Arena *arena) {
    String8 root = Str8F(arena, "%s/inbox-session", g_home);
    String8 path = Inbox_Path(arena, root);
    Inbox_Open(path);
    u64 at = Inbox_End(path);
    struct {
        char const *session, *read;
        u64 number;
    } is[] = { { "0f0b41c8-720b", "0f0b41c8-720b", 0 }, { "", "", 0 },          { "", "", 7 },
               { "0f0b41c8-720b", "0f0b41c8-720b", 7 }, { "two words", "", 0 }, { "a\tb", "", 9 } };
    for (u32 i = 0; i < ArrayCount(is); i++)
        CHECK(Inbox_Append(root, (InboxMsg){ .kind = Str8Lit("say"),
                                             .time = 1798502094,
                                             .from = Str8Lit("claude"),
                                             .text = Str8Lit("hello"),
                                             .session = Str8C(is[i].session),
                                             .number = is[i].number }));
    String8 lines = OS_FileRead(arena, path);
    CHECK_STR(Str8Eat(&lines, '\n'), "say\t1798502094 0f0b41c8-720b\tclaude\t\thello");
    CHECK_STR(Str8Eat(&lines, '\n'), "say\t1798502094\tclaude\t\thello");
    CHECK_STR(Str8Eat(&lines, '\n'), "say\t1798502094 - 7\tclaude\t\thello");
    CHECK(Str8ToU64(Str8Lit("1798502094 0f0b41c8-720b 7"), 10) == 1798502094); /* (0.9.0 and 0.10 read it so) */
    InboxMsg *got;
    CHECK(Inbox_Read(arena, path, &at, &got) == ArrayCount(is));
    for (u32 i = 0; i < ArrayCount(is); i++) {
        CHECK(got[i].time == 1798502094 && got[i].number == is[i].number);
        CHECK_STR(got[i].session, is[i].read);
        CHECK_STR(got[i].text, "hello");
    }
}

/* a message about several places: those after the first stand beside the time, where a reader of before doesn't look */
static void test_inbox_places(Arena *arena) {
    String8 root = Str8F(arena, "%s/inbox-places", g_home);
    String8 path = Inbox_Path(arena, root);
    Inbox_Open(path);
    u64 at = Inbox_End(path);
    char const *places[] = { "src/a.c#one\nsrc/b.c:12", "a file\nin my docs/b c.md\na\\s b\\", "a.c\n\n\nb.c" };
    char const *read[] = { "src/a.c#one\nsrc/b.c:12", "a file\nin my docs/b c.md\na\\s b\\", "a.c\nb.c" };
    for (u32 i = 0; i < ArrayCount(places); i++)
        CHECK(Inbox_Append(root, (InboxMsg){ .kind = Str8Lit("focus"),
                                             .time = 1798502094,
                                             .from = Str8Lit("claude"),
                                             .place = Str8C(places[i]),
                                             .text = Str8Lit("both"),
                                             .number = i }));
    String8 lines = OS_FileRead(arena, path);
    CHECK_STR(Str8Eat(&lines, '\n'), "focus\t1798502094 - 0 src/b.c:12\tclaude\tsrc/a.c#one\tboth");
    Out many = OutMake();
    for (u32 i = 0; i < INBOX_PLACES + 5; i++)
        OutF(&many, "%sp%u", i ? "\n" : "", i);
    CHECK(Inbox_Append(root, (InboxMsg){ .kind = Str8Lit("focus"), .place = OutString(&many) }));
    ArenaRelease(many.arena);
    InboxMsg *got;
    CHECK(Inbox_Read(arena, path, &at, &got) == ArrayCount(places) + 1);
    for (u32 i = 0; i < ArrayCount(places); i++) {
        CHECK(got[i].time == 1798502094 && got[i].number == i && !got[i].session.size);
        CHECK_STR(got[i].place, read[i]);
        CHECK_STR(got[i].text, "both");
    }
    u32 count = 0;
    for (String8 rest = got[ArrayCount(places)].place; rest.size; count++)
        Str8Eat(&rest, '\n');
    CHECK(count == INBOX_PLACES);
}

/* the inbox is cut to its newer half as it grows: whoever reads along still
 * gets each message once, and one who comes later gets none of the old */
static void test_inbox_cut(Arena *arena) {
    char root_c[256];
    snprintf(root_c, sizeof(root_c), "%s/chatty", g_home);
    String8 root = Str8C(root_c);
    String8 path = Inbox_Path(arena, root);
    Inbox_Open(path);

    u64 at = Inbox_End(path);
    u32 next = 0, wrong = 0, cuts = 0;
    u64 size = 0;
    InboxMsg *got;
    for (u32 sent = 0; sent < 12000; sent++) {
        ArenaTemp t = ScratchGet(&arena, 1);
        /* some 200 bytes each: more than two times what the file may hold */
        String8 text = Str8F(t.arena, "%u %0180d", sent, 0);
        Inbox_Append(root, (InboxMsg){ Str8Lit("say"), 0, Str8Lit("tests"), Str8(0, 0), text });
        u64 now = OS_StatPath(path).size;
        cuts += now < size;
        size = now;
        if (sent % 7 == 0) {
            u32 n = Inbox_Read(t.arena, path, &at, &got);
            for (u32 i = 0; i < n; i++)
                wrong += Str8ToU64(got[i].text, 10) != next++;
        }
        ScratchRelease(t);
    }
    u32 rest = Inbox_Read(arena, path, &at, &got);
    CHECK(cuts >= 2);
    CHECK(wrong == 0);
    CHECK(next + rest == 12000);
    CHECK(Inbox_End(path) == at);

    /* a file that was made anew by something else: what is in it is not known to be new */
    OS_FileWrite(path, Str8Lit("focus\t1\told\tz.c\t\n"));
    CHECK(Inbox_Read(arena, path, &at, &got) == 0);
    Inbox_Append(root, (InboxMsg){ Str8Lit("say"), 0, Str8Lit("tests"), Str8(0, 0), Str8Lit("after") });
    CHECK(Inbox_Read(arena, path, &at, &got) == 1);
}

/* one message of any size: cut to what a person can read, and the next still arrives */
static void test_inbox_huge(Arena *arena) {
    char root_c[256];
    snprintf(root_c, sizeof(root_c), "%s/loud", g_home);
    String8 root = Str8C(root_c);
    String8 path = Inbox_Path(arena, root);
    Inbox_Open(path);
    u64 at = Inbox_End(path);

    /* characters of three bytes, so that a cut by bytes alone would break one */
    String8 huge = Str8(PushArrayNoZero(arena, u8, MB(66)), MB(66));
    for (usize i = 0; i + 3 <= huge.size; i += 3)
        MemCopy(huge.str + i, "\xe6\xbc\xa2", 3);
    CHECK(Inbox_Append(root, (InboxMsg){ Str8Lit("say"), 0, Str8Lit("tests"), Str8(0, 0), huge }));
    CHECK(OS_StatPath(path).size < MB(1));
    InboxMsg *got;
    CHECK(Inbox_Read(arena, path, &at, &got) == 1);
    CHECK(got[0].text.size % 3 == 0);
    CHECK(Str8HasPrefix(Str8Suffix(got[0].text, 3), Str8Lit("\xe2\x80\xa6"))); /* it says that it was cut */

    /* and one that another program wrote whole, by itself */
    Out line = OutMake();
    OutStr(&line, Str8Lit("say\t1\tother\t\t"));
    OutStr(&line, huge);
    OutStr(&line, Str8Lit("\n"));
    OS_FileAppend(path, OutString(&line));
    ArenaRelease(line.arena);
    CHECK(Inbox_Append(root, (InboxMsg){ Str8Lit("say"), 0, Str8Lit("tests"), Str8(0, 0), Str8Lit("after") }));
    CHECK(OS_StatPath(path).size < MB(1));
    CHECK(Inbox_Read(arena, path, &at, &got) == 1);
    CHECK_STR(got[0].text, "after");
}

/* a search that asks the source: what comes of each answer it can give */
static void test_remote_find(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX", cmd[64];
    char *dir = mkdtemp(tmpl);
    CHECK(dir != 0);
    if (!dir)
        return;
    String8 map = Str8Lit("n\t.\t\tdir\t\t0\t0\tseek\nn\td\t.\tdir\t\t0\t0\td\nn\td/a.txt\td\tfile\t\t1\t1\ta.txt\n"
                          "find\tfar\t0\nfind\tfar\td/far.txt\tfar.txt\tfile\td > the far end\n"
                          "find\tfar\td/a.txt\ta.txt\tfile\td\n"
                          "find\trow\t0\nfind\trow\td/a.txt\tan event\trow\td > a.txt\tlog\t1\tk40\n"
                          "find\trow\td/a.txt\tan event\trow\td > a.txt\tlog\t2\tk50\n"
                          "find\tmany\t1\nfind\tmany\td/1\t1\tfile\td\nfind\tmany\td/2\t2\tfile\td\n"
                          "find\tmany\td/3\t3\tfile\td\nfind\tmany\td/4\t4\tfile\td\nfind\tmany\td/5\t5\tfile\td\n"
                          "find\tlost\t?\nfind\tlost\td/lost.txt\tlost.txt\tfile\tnowhere\n");
    Project *p = open_made_up(arena, dir, "seek", "\tflags=find", map);
    CHECK(p != 0);
    if (p) {
        CHECK(Proj_Source(p) & Source_Finds);
        FindAnswer found;
        Proj_Find(p, Str8Lit("far"), 12, arena, &found);
        CHECK(found.result == Find_All && found.count == 2);
        if (found.count == 2) {
            CHECK_STR(found.hits[0].id, "d/far.txt");
            CHECK_STR(found.hits[0].name, "far.txt");
            CHECK_STR(found.hits[0].kind, "file");
            CHECK_STR(found.hits[0].where, "d > the far end");
            CHECK(!found.hits[0].tab.size && !found.hits[0].at.size && !found.hits[0].tab_page);
        }
        Proj_Find(p, Str8Lit("row"), 12, arena, &found);
        CHECK(found.count == 2);
        if (found.count == 2) {
            CHECK_STR(found.hits[1].where, "d > a.txt");
            CHECK_STR(found.hits[1].tab, "log");
            CHECK(found.hits[1].tab_page == 2);
            CHECK_STR(found.hits[1].at, "k50");
        }
        Proj_Find(p, Str8Lit("many"), 5, arena, &found);
        CHECK(found.result == Find_More && found.count == 5);
        Proj_Find(p, Str8Lit("lost"), 5, arena, &found);
        CHECK(found.result == Find_Unsaid && found.count == 1);
        Proj_Find(p, Str8Lit("nothing\tof the kind"), 5, arena, &found);
        CHECK(found.result == Find_All && found.count == 0);
        OS_FileWrite(Str8PathJoin(arena, Str8C(dir), Str8Lit("seek.answer")), Str8Lit("find no\nstill reading"));
        Proj_Find(p, Str8Lit("busy"), 5, arena, &found);
        CHECK(found.result == Find_Refused);
        CHECK_STR(found.refusal, "still reading");
        Proj_Close(p);
    }

    /* a source that does not say it can is not asked: it would find it */
    p = open_made_up(arena, dir, "plain", "", map);
    CHECK(p != 0);
    if (p) {
        FindAnswer found;
        Proj_Find(p, Str8Lit("far"), 12, arena, &found);
        CHECK(found.result == Find_Refused && !found.refusal.size);
        Proj_Close(p);
    }
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    CHECK(system(cmd) == 0);
}

/* ---- a rounded box is whole (src/gfx.c) ----
 * Gfx_Round is put together from parts. It is drawn here into a counter of how often each pixel is covered,
 * by the rule renderers fill triangles with: a pixel is in a triangle if its centre is, and one on an edge
 * belongs to the triangle whose top or left edge that is. Over places and sizes that aren't whole pixels:
 * no pixel twice (a dark line, in a colour that lets through), no hole in a row or a column (a light one). */
#include "../src/gfx.c"

enum {
    ROUND_W = 160,
    ROUND_H = 80,
};
static u8 round_hits[ROUND_H][ROUND_W];

static f64 round_edge(f64 ax, f64 ay, f64 bx, f64 by, f64 px, f64 py) {
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

static b32 round_owns(f64 e, f32 const *a, f32 const *b) {
    return e > 0 || (e == 0 && ((a[1] == b[1] && b[0] < a[0]) || b[1] < a[1]));
}

static void round_triangle(f32 const *a, f32 const *b, f32 const *c) {
    f64 area = round_edge(a[0], a[1], b[0], b[1], c[0], c[1]);
    if (area == 0)
        return;
    if (area < 0) {
        f32 const *swap = b;
        b = c;
        c = swap;
    }
    for (int y = 0; y < ROUND_H; y++)
        for (int x = 0; x < ROUND_W; x++) {
            f64 px = x + 0.5, py = y + 0.5;
            if (round_owns(round_edge(a[0], a[1], b[0], b[1], px, py), a, b) &&
                round_owns(round_edge(b[0], b[1], c[0], c[1], px, py), b, c) &&
                round_owns(round_edge(c[0], c[1], a[0], a[1], px, py), c, a))
                round_hits[y][x]++;
        }
}

static void round_quad(void *ctx, f32 const *q, Color c) {
    (void)ctx;
    (void)c;
    round_triangle(q, q + 2, q + 4);
    round_triangle(q, q + 4, q + 6);
}

static void round_rect(void *ctx, f32 x, f32 y, f32 w, f32 h, Color c) {
    f32 q[8] = { x, y, x + w, y, x + w, y + h, x, y + h };
    if (w > 0 && h > 0)
        round_quad(ctx, q, c);
}

static void test_round(void) {
    Gfx g = { 0 };
    g.rect = round_rect;
    g.quad = round_quad;
    g.w = ROUND_W;
    g.h = ROUND_H;
    u64 rng = 88172645463325252ull;
    u32 twice = 0, holes = 0;
    f32 const parts[] = { 0, 0.5f, 0.25f, 1 / 3.0f, 0.1f, 0.7f, 0.9375f };
    for (int n = 0; n < 1500; n++) {
        rng ^= rng << 13;
        rng ^= rng >> 7;
        rng ^= rng << 17;
        f32 x = 5 + (f32)(rng % 20) + parts[(rng >> 8) % 7], y = 5 + (f32)((rng >> 12) % 10) + parts[(rng >> 20) % 7];
        f32 w = 8 + (f32)((rng >> 24) % 100) + parts[(rng >> 32) % 7];
        f32 h = 6 + (f32)((rng >> 36) % 40) + parts[(rng >> 44) % 7];
        f32 const radii[] = { h / 2, 4, 7.5f, h, 2.3f, w / 2 }; /* a pill, a card, more than fits */
        memset(round_hits, 0, sizeof(round_hits));
        Gfx_Round(&g, x, y, w, h, radii[(rng >> 48) % 6], (Color){ 0 });
        u32 two = 0, hole = 0;
        for (int yy = 0; yy < ROUND_H; yy++) {
            int first = -1, last = -1, count = 0;
            for (int xx = 0; xx < ROUND_W; xx++) {
                two += round_hits[yy][xx] > 1;
                if (round_hits[yy][xx]) {
                    first = first < 0 ? xx : first;
                    last = xx;
                    count++;
                }
            }
            hole += count && count != last - first + 1;
        }
        for (int xx = 0; xx < ROUND_W; xx++) {
            int first = -1, last = -1, count = 0;
            for (int yy = 0; yy < ROUND_H; yy++)
                if (round_hits[yy][xx]) {
                    first = first < 0 ? yy : first;
                    last = yy;
                    count++;
                }
            hole += count && count != last - first + 1;
        }
        twice += two != 0;
        holes += hole != 0;
    }
    CHECK(twice == 0); /* boxes with a pixel covered by two of its parts */
    CHECK(holes == 0); /* boxes with a pixel inside that none of its parts covers */
}

/* ---- a dashed line costs what is seen of it, however long it is (src/gfx.c) ---- */
static u32 dash_quads, dash_off_beat;
static f32 dash_from; /* where the line starts: its dashes begin at even multiples of their length from there */

static void dash_quad(void *ctx, f32 const *q, Color c) {
    (void)ctx;
    (void)c;
    dash_quads++;
    f64 beat = fmod((f64)Min(q[0], q[2]) - dash_from, 8.0);
    b32 begins_in_sight = Min(q[0], q[2]) > 1;
    dash_off_beat += begins_in_sight && beat > 0.2 && beat < 7.8;
}

static void test_dashes(void) {
    Gfx g = { 0 };
    g.quad = dash_quad;
    g.rect = round_rect;
    g.w = ROUND_W;
    g.h = ROUND_H;
    Color ink = { 0, 0, 0, 255 };
    f32 const lengths[] = { 200, 20000, 2e6f };
    for (u32 i = 0; i < ArrayCount(lengths); i++) {
        dash_from = -lengths[i] / 2;
        f32 line[4] = { dash_from, 40, lengths[i] / 2, 40 };
        dash_quads = dash_off_beat = 0;
        Gfx_Polyline(&g, line, 1, 2, 4, ink);
        CHECK(dash_quads >= 9 && dash_quads <= 24); /* a dash and a gap are 8, the window is 160 */
        CHECK(dash_off_beat == 0);
    }
    /* one that never comes near the window costs nothing */
    dash_quads = 0;
    f32 away[4] = { -1e6f, -500, 1e6f, -400 };
    Gfx_Polyline(&g, away, 1, 2, 4, ink);
    CHECK(dash_quads == 0);
}

/* ---- what the view holds of an index, at the next one (src/view_kept.c) ----
 * tests/run.sh has the nodes. Lists and places it cannot see: a script draws a frame before each command, and
 * the frame fills them again. Here no frame comes between: a click in that moment finds them as they are left. */
#include "../src/view.c"

/* a file with two functions, `b` of them there or not */
static Index *held_index(b32 with_b) {
    Index *ix = Idx_Make();
    Idx_Parse(ix,
              Str8Lit("lopan\t1\nn\t.\t\tdir\th0\t0\t0\tp\nn\tm.c\t.\tfile\th1\t1\t9\tm.c\n"
                      "n\tm.c#a\tm.c\tfn\th2\t1\t3\ta\n"),
              Str8Lit("the test"));
    if (with_b)
        Idx_Parse(ix, Str8Lit("lopan\t1\nn\tm.c#b\tm.c\tfn\th3\t4\t6\tb\n"), Str8Lit("the test"));
    Idx_Link(ix);
    return ix;
}

static View *held_view(void) {
    View *v = View_Make();
    View_SetIndex(v, 0, held_index(b_true), 1);
    return v;
}

/* the outermost box is in nothing, so nothing beside it can be taken for it: as long as there is one of its id, it is
 * that one, whatever changed in it. One of another id is another */
static Index *root_index(char const *id, char const *hash) {
    Index *ix = Idx_Make();
    Idx_AddNode(ix, Str8C(id), Str8(0, 0), Str8Lit("dir"), Str8Lit("p"), Str8C(hash), 0, 0);
    Idx_AddNode(ix, Str8Lit("a"), Str8C(id), Str8Lit("file"), Str8Lit("p"), Str8Lit("h"), 1, 2);
    Idx_Link(ix);
    return ix;
}

static void test_held_root(void) {
    View *v = View_Make();
    View_SetIndex(v, 0, root_index(".", "h0"), 1);
    hold(v, &v->sel, v->ix->root);
    hold(v, &v->menu_node, v->ix->root);
    v->menu_open = b_true;
    View_SetIndex(v, 0, root_index(".", "h1"), 2);
    CHECK(v->sel.at == v->ix->root);
    CHECK(v->menu_node.at == v->ix->root && v->menu_open);
    View_SetIndex(v, 0, root_index(".", ""), 3);
    View_SetIndex(v, 0, root_index(".", ""), 4);
    CHECK(v->sel.at == v->ix->root);
    View_SetIndex(v, 0, root_index("other", "h1"), 5);
    CHECK(v->sel.at == NONE);
}

/* what one agent does stands in one line, but two sessions of it have a line each */
static void test_feed_sessions(void) {
    View *v = held_view();
    char const *sessions[] = { "a", "a", "b", "b", "a", "", "" };
    for (u32 i = 0; i < ArrayCount(sessions); i++)
        View_Message(v, Str8Lit("act"), Str8Lit("claude"), Str8C(sessions[i]), 0, Str8(0, 0), Str8Lit("reading"),
                     1 + i);
    CHECK(log_count(v) == 4);
}

/* the messages of the user the session was given, in the order they went */
internal u32 chat_given(View *v, u64 *numbers, b32 *now) {
    u32 n = 0;
    for (ViewCmd c; (c = View_NextCommand(v)).kind != VCmd_None;)
        if (c.kind == VCmd_Write) {
            *now = c.line == 1;
            numbers[n++] = c.number;
        }
    return n;
}

internal void chat_says_to(View *v, char const *session, u64 answers, char const *text) {
    View_Message(v, Str8Lit("say"), Str8Lit("claude"), Str8C(session), answers, Str8(0, 0), Str8C(text), 1);
}

/* several places shown at once: lit, none selected or picked, till something is selected; a new index keeps them */
internal void test_lit_show(void) {
    View *v = held_view();
    u32 a = Idx_Find(v->ix, Str8Lit("m.c#a")), file = Idx_Find(v->ix, Str8Lit("m.c"));
    CHECK(a != NONE && file != NONE);
    select_node(v, file);
    CHECK(!lit_show(v, Str8Lit("no\nsuch")) && v->sel.at == file && !v->lit_count);
    CHECK(lit_show(v, Str8Lit("m.c#a\nno\nm.c\nm.c#a")) == 2);
    CHECK(v->sel.at == NONE && !v->multi_count && v->lit_count == 2 && v->flying);
    CHECK(v->lit[0].node == a && v->lit[1].node == file);
    View_SetIndex(v, 0, held_index(b_true), 9);
    CHECK(v->lit_count == 2 && Str8Match(N(v, v->lit[0].node)->id, Str8Lit("m.c#a")));
    select_node(v, Idx_Find(v->ix, Str8Lit("m.c")));
    CHECK(!v->lit_count && !v->shown_len);
    CHECK(lit_show(v, Str8Lit("no\nm.c#a")) == 1 && !v->lit_count);
    CHECK(v->sel.at == Idx_Find(v->ix, Str8Lit("m.c#a"))); /* one alone is selected */
    CHECK(lit_show(v, Str8Lit("m.c#a\nm.c")) == 2);
    map_escape(v);
    CHECK(!v->lit_count);
}

/* what the user writes goes to the mailbox of one session, at once and in order, and is theirs until the session has it */
internal void test_chat(void) {
    ArenaTemp t = ScratchGet(0, 0);
    View *v = held_view();
    AgentSession s[2] = { { .id = Str8Lit("0123456789ab"), .session = Str8Lit("one"), .name = Str8Lit("first") },
                          { .id = Str8Lit("ba9876543210"), .session = Str8Lit("two"), .from = Str8Lit("claude") } };
    s[0].state = Str8Lit("works");
    s[0].since = 900;
    View_SetSessions(v, s, 2, 0, 1000, 1 + (1000) * CHAT_WINDOW_DIGITS);
    chat_says_to(v, "two", 0, "before");
    View_Text(v, Str8Lit("i"));
    CHECK(v->talk->chat.menu && !v->talk->chat.typing); /* nobody is chosen but by the user */
    View_Key(v, VKey_Enter, 0);
    CHECK(v->talk->chat.typing && v->talk->chat.to.id_len == 12 && chat_hides(v, log_entry(v, v->talk->log.first)));

    u64 given[8];
    b32 now = b_false;
    View_Text(v, Str8Lit("why?"));
    View_Key(v, VKey_Enter, 0);
    View_Paste(v, Str8Lit("two\nlines"));
    View_Key(v, VKey_Enter, 0);
    CHECK(v->talk->chat.wait_count == 2 && chat_given(v, given, &now) == 2 && !now && given[1] > given[0]);
    b32 may, bad;
    CHECK_STR(chat_wait_said(v, t.arena, 0, &may, &bad), "waits: busy");
    CHECK_STR(chat_wait_said(v, t.arena, 1, &may, &bad), "waits for the one before it");
    s[0].state = Str8(0, 0);
    View_SetSessions(v, s, 2, 0, 1000, 1 + (1000) * CHAT_WINDOW_DIGITS);
    chat_wait_said(v, t.arena, 0, &may, &bad);
    CHECK(may && bad);
    s[0].state = Str8Lit("rests");
    s[0].since = 1001;
    View_SetSessions(v, s, 2, 0, 1001, 1 + (1001) * CHAT_WINDOW_DIGITS);
    CHECK(!chat_given(v, given + 2, &now) && v->talk->chat.wait_count == 2); /* (each is given once) */
    /* no sign of it: that counts from when the session was free, however long it had waited before */
    f64 rests = v->now;
    CHECK_STR(chat_wait_said(v, t.arena, 0, &may, &bad), "on its way");
    CHECK(!chat_note(v, t.arena, 0, &may, &bad).size && chat_next(v, rests + 1) == CHAT_HAND_SECONDS - 1);
    v->now = rests + CHAT_SIGN_SECONDS + 1;
    chat_wait_said(v, t.arena, 0, &may, &bad);
    CHECK(bad);
    CHECK_STR(chat_wait_said(v, t.arena, 1, &may, &bad), "waits for the one before it");
    v->now = rests;

    String8 back = Str8F(t.arena, "<channel source=\"lopan\" number=\"%llu\" place=\"a\">\nwhy?\n</channel>",
                         (unsigned long long)given[0]);
    View_Message(v, Str8Lit("prompt"), Str8Lit("you"), Str8Lit("one"), 0, Str8(0, 0), back, 1);
    LogNo q = v->talk->log.next - 1;
    CHECK(v->talk->chat.wait_count == 1 && log_entry(v, q)->kind == Log_Prompt); /* now it has it */
    CHECK_STR(log_entry(v, q)->text, "why?");
    chat_says_to(v, "one", given[0], "so that it ends");
    chat_says_to(v, "one", 0, "so that it **ends**"); /* the same again */
    CHECK(!log_newest(v)->first);
    chat_says_to(v, "one", 0, "It is so that it **ends**.");
    q = v->talk->log.next - 1;
    CHECK(log_entry(v, q)->number == given[0] && log_entry(v, q)->first == 15 &&
          log_entry(v, q)->text.size > 30); /* once, with the rest */
    s[0].since = 1005;
    View_SetSessions(v, s, 2, 0, 1005, 1 + (1005) * CHAT_WINDOW_DIGITS);
    chat_says_to(v, "one", given[1], "both"); /* no hook said so: the answer does */
    CHECK(!v->talk->chat.wait_count && v->talk->log.next == q + 3);
    CHECK_STR(log_entry(v, q + 1)->text, "two\nlines");

    /* busy for so long that it may have been stopped: the user may send it all the same */
    s[0].state = Str8Lit("works");
    s[0].since = 1010;
    View_SetSessions(v, s, 2, 0, 1010 + 400, 1 + (1010 + 400) * CHAT_WINDOW_DIGITS);
    View_Text(v, Str8Lit("now"));
    View_Key(v, VKey_Enter, 0);
    chat_wait_said(v, t.arena, 0, &may, &bad);
    CHECK(may && !bad && chat_given(v, given, &now) == 1 && !now);
    Hot all_the_same = { .kind = Hot_ChatNow };
    CHECK(chat_click(v, &all_the_same) && chat_given(v, given, &now) == 1 && now);

    /* what lies in its mailbox is taken back when its program says so; the words come before what is written since */
    CHECK_STR(chat_wait_said(v, t.arena, 0, &may, &bad), "looks busy for 6 min");
    View_Text(v, Str8Lit("more"));
    Hot into_line = { .kind = Hot_ChatBack };
    chat_click(v, &into_line);
    CHECK(v->talk->chat.wait_count == 1 && v->cmds[v->cmd_head].line == 2 && chat_given(v, given + 1, &now) == 1);
    CHECK_STR(chat_wait_said(v, t.arena, 0, &may, &bad), "being taken back");
    View_Message(v, Str8Lit("dropped"), Str8Lit("claude"), Str8Lit("one"), given[0], Str8(0, 0), Str8(0, 0), 1);
    CHECK(!v->talk->chat.wait_count);
    CHECK_STR(View_Typed(v), "");
    CHECK_STR(Str8(v->talk->chat.text, v->talk->chat.text_len), "now\nmore");
    View_Key(v, VKey_Enter, 0);
    /* a long one goes whole, tabs and all; one with no room for it is refused whole */
    String8 log = Str8Copy(t.arena, Str8(PushArray(t.arena, u8, 20000), 20000));
    MemSet(log.str, 'x', log.size);
    log.str[1] = '\t';
    log.str[19000] = '\n';
    View_Paste(v, log);
    CHECK(Str8Match(Str8(v->talk->chat.text, v->talk->chat.text_len), log));
    v->toast_len = 0;
    View_Paste(v, log);
    CHECK(v->talk->chat.text_len == log.size && v->toast_len && v->toast_bad);
    v->talk->chat.text_len = 0;
    /* a `say` in the user's wrapping is no word of theirs */
    chat_says_to(v, "one", 0, "<channel source=\"lopan\" number=\"5\">\nyes\n</channel>");
    CHECK(log_newest(v)->kind == Log_Say);
    /* no other window has this number */
    CHECK(v->talk->chat.waits[0].number % CHAT_WINDOW_DIGITS == 1);

    /* what goes along is settled with the first letter, whatever moves the selection then; but for the user */
    u32 file = Idx_Find(v->ix, Str8Lit("m.c")), other = Idx_Find(v->ix, Str8Lit("m.c#a"));
    CHECK(file != NONE && other != NONE);
    select_node(v, file);
    View_Text(v, Str8Lit("this"));
    CHECK(View_Show(v, Str8Lit("m.c#a"), Str8Lit("claude"), Str8Lit("one"), 1) && v->sel.at == other);
    CHECK_STR(chat_about(v), "m.c");
    user_selects(v, NONE);
    CHECK_STR(chat_about(v), "m.c#a");
    View_Key(v, VKey_Backspace, VMod_Ctrl);

    /* ended: its words stay, and nobody else gets them */
    s[1].state = Str8Lit("rests");
    View_SetSessions(v, s + 1, 1, 0, 1500, 1 + (1500) * CHAT_WINDOW_DIGITS);
    CHECK(v->talk->chat.ended && v->talk->chat.wait_count == 1);
    ScratchRelease(t);
}

/* what waits outlives the window; and a session on another machine */
internal void test_chat_elsewhere(void) {
    ArenaTemp t = ScratchGet(0, 0);
    View *v = held_view();
    String8 there = Str8Lit("+0123456789ab"), here = Str8Lit("0123456789ab");
    AgentSession s[2] = {
        { .id = here, .session = Str8Lit("one"), .name = Str8Lit("a"), .state = Str8Lit("works"), .since = 900 },
        { .id = there,
          .session = Str8Lit("one@77"),
          .name = Str8Lit("b"),
          .state = Str8Lit("works"),
          .since = 900,
          .machine = Str8Lit("workshop"),
          .has_files = b_true },
    };
    View_SetSessions(v, s, 2, 0, 1000, 1);
    CHECK(v->talk->chat.count == 2 &&
          v->talk->chat.all[0].hash != v->talk->chat.all[1].hash); /* the same number on two machines */

    /* one from before this window was opened stands in the log, and can be taken back */
    WayWait old = { .session = there, .place = Str8Lit("m.c"), .text = Str8Lit("from before"), .number = 700 };
    CHECK(View_SetWaiting(v, Str8Lit("+"), &old, 1, 1) && v->talk->chat.wait_count == 1);
    CHECK(!View_SetWaiting(v, Str8Lit("+"), &old, 1, 1) && v->talk->chat.wait_count == 1);
    CHECK(!View_SetWaiting(v, Str8(0, 0), 0, 0, 1) && v->talk->chat.wait_count == 1); /* (the other machine's list) */
    CHECK_STR(log_entry(v, v->talk->chat.waits[0].entry)->text, "from before");
    chat_attach(v, 1);
    u64 given[8];
    b32 now = b_false, may, bad;
    chat_take_back(v, 0, b_true);
    CHECK(chat_given(v, given, &now) == 1 && given[0] == 700 && v->talk->chat.waits[0].back == Back_Line);
    View_Message(v, Str8Lit("dropped"), Str8Lit("claude"), Str8Lit("one@77"), 700, Str8(0, 0), Str8(0, 0), 1);
    CHECK(!v->talk->chat.wait_count);
    CHECK_STR(Str8(v->talk->chat.text, v->talk->chat.text_len), "from before");
    CHECK(!View_SetWaiting(v, Str8Lit("+"), &old, 1, 1)); /* a list from just before that */
    v->talk->chat.text_len = 0;

    /* another window took one back: it goes here, too. One of a session that has ended stays */
    WayWait two[2] = { { .session = there, .text = Str8Lit("x"), .number = 701 },
                       { .session = there, .text = Str8Lit("y"), .number = 702 } };
    View_SetWaiting(v, Str8Lit("+"), two, 2, 1);
    CHECK(v->talk->chat.wait_count == 2 && View_SetWaiting(v, Str8Lit("+"), two + 1, 1, 1) &&
          v->talk->chat.wait_count == 1);
    View_SetSessions(v, s, 1, 0, 1000, 1);
    View_SetWaiting(v, Str8Lit("+"), 0, 0, 1);
    CHECK(v->talk->chat.wait_count == 1);
    chat_take_back(v, 0, b_false);
    /* (gone at once; and said there too, should it only not have been seen) */
    CHECK(!v->talk->chat.wait_count && chat_given(v, given, &now) == 1 && given[0] == 702);

    /* no connection: that is said, and what is written waits for it */
    View_SetSessions(v, s, 2, 0, 1000, 1);
    View_Text(v, Str8Lit("hello"));
    View_Key(v, VKey_Enter, 0);
    ViewCmd c = View_NextCommand(v);
    CHECK(c.kind == VCmd_Write && Str8Match(c.path, there));
    s[1].away = b_true;
    s[1].state = Str8Lit("rests");
    CHECK(View_SetSessions(v, s, 2, 0, 1000, 1));
    CHECK_STR(chat_wait_said(v, t.arena, 0, &may, &bad), "waits: no connection to workshop");
    CHECK(!bad && !v->talk->chat.waits[0].free);
    s[1].away = b_false;
    View_SetSessions(v, s, 2, 0, 1000, 1);
    CHECK_STR(chat_wait_said(v, t.arena, 0, &may, &bad), "on its way");

    /* its machine has the map's files: it needs no leave. One here does, as the map isn't of files here */
    View_SetAsked(v, b_true);
    CHECK(View_ChatMayRead(v) == ChatRead_Nothing);
    chat_attach(v, 0);
    CHECK(View_ChatMayRead(v) == ChatRead_May);
    CHECK(View_ReaderAsks(v, 5, Str8Lit("claude"), Str8Lit("0f0b41c8@77"), Str8(0, 0), Str8Lit("workshop"),
                          Str8Lit("why")));
    CHECK_STR(reader_name(t.arena, &v->readers[0]), "claude 0f0b on workshop");
    ScratchRelease(t);
}

static f32 one_wide(void *ctx);

/* a surface that draws nothing: for what a frame leaves behind (hot places, times) */
static void no_rect(void *ctx, f32 x, f32 y, f32 w, f32 h, Color c) {
    (void)ctx, (void)x, (void)y, (void)w, (void)h, (void)c;
}
static void no_quad(void *ctx, f32 const *xy8, Color c) {
    (void)ctx, (void)xy8, (void)c;
}
static f32 even_width(void *ctx, FontId font, f32 size, String8 s) {
    (void)ctx, (void)font;
    return (f32)s.size * size * 0.5f;
}
static f32 no_text(void *ctx, FontId font, f32 size, f32 x, f32 y, String8 s, Color c, f32 advance) {
    (void)x, (void)y, (void)c;
    return advance > 0 ? (f32)s.size * advance : even_width(ctx, font, size, s);
}
static void no_clip(void *ctx, f32 x, f32 y, f32 w, f32 h) {
    (void)ctx, (void)x, (void)y, (void)w, (void)h;
}
static void no_unclip(void *ctx) {
    (void)ctx;
}

/* a hot place of that kind and argument, clicked in its middle; false: there is none */
static b32 click_reader(View *v, u32 kind, u32 arg) {
    for (u32 i = v->hot_count; i-- > 0;) {
        Hot h = v->hot[i];
        if (h.kind == kind && h.arg == arg) {
            View_MouseDown(v, VButton_Left, h.x + h.w / 2, h.y + h.h / 2, 1, 0);
            View_MouseUp(v, VButton_Left, h.x + h.w / 2, h.y + h.h / 2);
            return b_true;
        }
    }
    return b_false;
}

/* an agent wants to read the map: a click on a button that has stood still allows it, and nothing else does */
/* ---- the log's layout and place, by themselves (src/view_log.c) ---- */

static Gfx measured(f32 w, f32 h) {
    Gfx g = { .w = w,
              .h = h,
              .rect = no_rect,
              .quad = no_quad,
              .text = no_text,
              .text_width = even_width,
              .mono_advance = one_wide,
              .clip = no_clip,
              .unclip = no_unclip };
    return g;
}

/* every byte of an opened message is on a line, but for what a line ends with */
static b32 log_text_whole(View *v, LogNo no) {
    LogEntry *e = log_entry(v, no);
    LogLaid *laid = &v->talk->log.laid[log_slot(no)];
    usize at = 0;
    for (u32 k = 0; k < laid->count; k++) {
        for (; at < laid->lines[k].at; at++)
            if (e->text.str[at] != ' ' && e->text.str[at] != '\n')
                return b_false;
        at += laid->lines[k].size;
    }
    return at == e->text.size;
}

/* tables are rows, their cells apart and the head bold; code is one block, its empty lines too; a list hangs; each piece is
 * measured in its own letters, and a fold ends on nothing empty and on no head */
static void test_md_lines(void) {
    View *v = held_view();
    Gfx g = measured(1200, 800);
    v->g = &g;
    u8 out[2000], style[2000];
    String8 table = Str8Lit("so:\n\n| a | **b** |\n|---|:-:|\n| one | `x` |\n| | two\\n |\n\nafter | this");
    u32 n = md_plain(table, out, style, sizeof(out));
    CHECK_STR(Str8(out, n), "so:\n\na  \xc2\xb7  b\none  \xc2\xb7  x\ntwo\\n\n\nafter | this");
    CHECK(style[5] == Md_Bold && style[6] == Md_Cell && style[12] == Md_Bold && style[14] == Md_Plain);
    n = md_plain(Str8Lit("```\na\n\n  b | c\n```\nd"), out, style, sizeof(out));
    CHECK_STR(Str8(out, n), "a\n\n  b | c\nd");
    CHECK(style[0] == Md_Block && style[1] == Md_Block && style[2] == Md_Block && style[n - 1] == Md_Plain);

    LogLine lines[40];
    f32 h, one = md_width(v, 10, Str8Lit("x"), Md_Plain), lh = log_line_h(v);
    String8 list = Str8Lit("aa bb\n\n\n\xe2\x80\xa2 cc dd ee");
    MemZero(style, sizeof(style));
    u32 count = md_lines(v, 10, list, style, 2 * one, 6.5f * one, lines, 40, &h);
    CHECK(count == 6 && lines[0].x == 2 * one && lines[0].size == 2 && lines[1].x == 0 && !lines[2].size);
    CHECK(lines[3].x == 0 && lines[4].x == 4 * one && lines[5].x == 4 * one && h == lh * 5 + roundf(lh / 2));

    /* the head of a table, or of a part, isn't the last thing of a fold */
    chat_says_to(v, "one", 0, "a\nb\nc\n\n# head\n\nd\ne\nf\ng");
    log_layout(v, 600, 400);
    LogLaid *laid = &v->talk->log.laid[log_slot(v->talk->log.next - 1)];
    CHECK(laid->more && laid->count == 3);
    v->g = 0;
}

/* what is laid out holds together: one under another, both ends to be reached, nothing empty below the newest */
static b32 log_sound(View *v) {
    Log *l = &v->talk->log;
    f32 y = 0;
    for (u32 k = 0; k < l->count; k++) {
        if (l->rows[k].y != y || l->rows[k].h <= 0 || (k && l->rows[k].no <= l->rows[k - 1].no))
            return b_false;
        if (l->laid[log_slot(l->rows[k].no)].size != log_entry(v, l->rows[k].no)->text.size)
            return b_false; /* of a text that has grown since */
        y += l->rows[k].h;
    }
    return y == l->total && l->top >= 0 && l->top <= Max(0, l->total - l->room);
}

static f32 log_seen_at(View *v, LogNo no) {
    LogRow *r = log_row_of(v, no);
    return r && r->no == no ? r->y - v->talk->log.top : -1e9f;
}

/* Entries come, go, open and fold, the width changes, the reader turns the wheel, and goes to other sessions. What they look
 * at stays where it is unless they move, and only a click opens or folds */
static void test_log(void) {
    char text[6000];
    char const *sessions[] = { "one", "two", "" };
    for (u32 seed = 1; seed <= 60; seed++) {
        View *v = held_view();
        Gfx g = measured(1200, 800);
        v->g = &g;
        u64 x = seed * 0x9e3779b97f4a7c15ull;
#define DICE(n) (x ^= x << 13, x ^= x >> 7, x ^= x << 17, (u32)((x >> 11) % (n)))
        static b32 open[4000];
        MemZero(open, sizeof(open));
        f32 w = 320, room = 300;
        for (u32 step = 0; step < 400; step++) {
            log_layout(v, w, room);
            /* the entry they look at: the first that begins in sight */
            LogNo eye = 0;
            for (u32 k = 0; k < v->talk->log.count && !eye; k++)
                if (v->talk->log.rows[k].y >= v->talk->log.top && v->talk->log.rows[k].y < v->talk->log.top + room)
                    eye = v->talk->log.rows[k].no;
            f32 at = eye ? log_seen_at(v, eye) : 0;
            b32 away = v->talk->log.place.away, moved = b_false;
            LogEntry *last = log_newest(v);
            if (last && last->style && !DICE(6))
                log_text_add(v, last, Str8Lit("and more of it, said later")); /* (chat_same_turn) */
            switch (DICE(9)) {
            case 0:
            case 1:
            case 2: {
                u32 n = DICE(5) ? DICE(300) : DICE(sizeof(text) - 1);
                for (u32 k = 0; k < n; k++)
                    text[k] = " \nabcdefghijk`*"[DICE(15)];
                text[n] = 0;
                text[0] = 'x';
                View_Message(v, DICE(4) ? Str8Lit("say") : Str8Lit("prompt"), Str8Lit("claude"),
                             Str8C(sessions[DICE(3)]), 0, Str8(0, 0), Str8Lit("x"), step);
                log_text_add(v, log_newest(v), Str8(text, n + !n));
            } break;
            case 3:
                View_Message(v, Str8Lit("act"), Str8Lit("claude"), Str8C(sessions[DICE(3)]), 0, Str8Lit("m.c"),
                             Str8Lit("reading m.c"), step);
                break;
            case 4:
                log_scroll_by(v, (f32)DICE(400) - 200);
                moved = b_true;
                break;
            case 5:
                log_wheel(v, (f32)DICE(5) - 2);
                while (v->talk->log.glide != 0)
                    log_glide_step(v, 0.016);
                moved = b_true;
                break;
            case 6:
                if (v->talk->log.count) { /* one that is seen is opened, or folded */
                    LogRow *r = &v->talk->log.rows[DICE(v->talk->log.count)];
                    LogNo no = r->no;
                    f32 was = log_seen_at(v, no);
                    if (was + r->h < 0 || was > room || no >= ArrayCount(open))
                        break;
                    log_fold(v, no);
                    open[no] = !open[no];
                    log_layout(v, w, room);
                    f32 is = log_seen_at(v, no);
                    /* opened, its first line stays; folded, that is in sight. But at the ends there is no room beyond */
                    f32 want = open[no] ? was : Max(0, was);
                    b32 end = v->talk->log.top == 0 || v->talk->log.top == log_over(v);
                    CHECK(is == want || end);
                    CHECK(!open[no] || log_text_whole(v, no) || log_entry(v, no)->kind == Log_Act);
                    if (open[no]) { /* what comes meanwhile takes it nowhere */
                        View_Message(v, Str8Lit("prompt"), Str8Lit("you"), Str8Lit(""), 0, Str8(0, 0), Str8Lit("and?"),
                                     step);
                        log_layout(v, w, room);
                        CHECK(log_seen_at(v, no) == is);
                    }
                    moved = b_true;
                }
                break;
            case 7:
                w = 200 + (f32)DICE(400);
                room = 60 + (f32)DICE(500);
                moved = b_true;
                break;
            case 8: {
                u64 to[] = { 0, Str8Hash(Str8Lit("one")), Str8Hash(Str8Lit("two")) };
                u32 k = DICE(3);
                LogPlace was = v->talk->log.place;
                u64 from = v->talk->chat.to.hash;
                log_reads(v, from, to[k]);
                v->talk->chat.to.hash = to[k];
                v->talk->chat.to.id_len = k ? 3 : 0;
                log_layout(v, w, room);
                log_reads(v, to[k], from); /* and back: where they were */
                v->talk->chat.to.hash = from;
                v->talk->chat.to.id_len = from ? 3 : 0;
                CHECK(v->talk->log.place.at == was.at && v->talk->log.place.off == was.off &&
                      v->talk->log.place.away == was.away);
                if (DICE(2)) {
                    log_reads(v, from, to[k]);
                    v->talk->chat.to.hash = to[k];
                    v->talk->chat.to.id_len = k ? 3 : 0;
                    moved = b_true;
                }
            } break;
            }
            log_layout(v, w, room);
            CHECK(log_sound(v));
            if (!moved && away && eye)
                CHECK(log_seen_at(v, eye) == at);
            if (!moved && !away)
                CHECK(v->talk->log.top == log_over(v)); /* at the foot it stays with the newest */
            for (LogNo no = v->talk->log.first; no < v->talk->log.next && no < ArrayCount(open); no++)
                if (log_open(v, no) != open[no]) {
                    CHECK(!"only a click opens or folds");
                    break;
                }
        }
        log_scroll_by(v, -1e7f);
        CHECK(v->talk->log.top == 0);
        log_scroll_by(v, 1e7f);
        CHECK(v->talk->log.top == log_over(v) && !v->talk->log.place.away);
#undef DICE
        v->g = 0;
    }
}

/* full, the oldest go, and the reader stays with what they read; it is all in as much memory as it says */
static void test_log_full(void) {
    View *v = held_view();
    Gfx g = measured(1200, 800);
    v->g = &g;
    static u8 big[40000];
    MemSet(big, 'b', sizeof(big));
    for (u32 i = 0; i < LOG_ROOM + 500; i++) {
        View_Message(v, Str8Lit("prompt"), Str8Lit("you"), Str8Lit("one"), 0, Str8(0, 0), Str8Lit("a word or two"), i);
        if (i == LOG_ROOM + 300) {
            log_layout(v, 300, 400);
            log_scroll_by(v, -3000);
        }
        if (i > LOG_ROOM + 300) {
            LogNo eye = v->talk->log.place.at;
            f32 at = log_seen_at(v, eye);
            log_layout(v, 300, 400);
            CHECK(log_seen_at(v, eye) == at && log_sound(v));
        }
    }
    CHECK(log_count(v) == LOG_ROOM && v->talk->log.next == LOG_ROOM + 501);
    for (u32 i = 0; i < 600; i++)
        View_Message(v, Str8Lit("prompt"), Str8Lit("you"), Str8Lit("one"), 0, Str8(0, 0), Str8(big, sizeof(big)), i);
    log_layout(v, 300, 400);
    CHECK(log_sound(v) && v->talk->log.live <= LOG_TEXT_MOST && log_count(v) < 110);
    CHECK(ArenaPos(v->talk->log.arena) < 3 * LOG_TEXT_MOST);
    usize live = 0;
    for (LogNo no = v->talk->log.first; no < v->talk->log.next; no++)
        live += log_bytes(log_entry(v, no));
    CHECK(live == v->talk->log.live);
    v->g = 0;
}

/* the wheel, fingers and keys over the log, in a window that is drawn */
static void test_log_used(void) {
    View *v = held_view();
    Gfx g = measured(1200, 800);
    AgentSession all[30];
    char ids[30][13];
    for (u32 i = 0; i < ArrayCount(all); i++) {
        snprintf(ids[i], sizeof(ids[i]), "%012u", i);
        all[i] = (AgentSession){ .id = Str8C(ids[i]), .session = Str8C(ids[i]), .name = Str8C(ids[i]) };
        all[i].state = Str8Lit("rests");
    }
    View_SetSessions(v, all, 16, 0, 1000, 1);
    chat_attach(v, 0);
    for (u32 i = 0; i < 80; i++)
        View_Message(v, Str8Lit("say"), Str8Lit("claude"), all[0].session, 0, Str8(0, 0), Str8Lit("a word"), 1);
    View_Draw(v, &g, 10);
    f32 x = v->talk->log.x + 100, y = v->talk->log.view_y + 60, foot = v->talk->log.top;
    CHECK(foot > 500 && foot == log_over(v));

    /* fingers move it by as much as they move; a notch is three lines, gone a little in each frame */
    CHECK(View_WheelFinger(v, x, y, 7.5f) && v->talk->log.top == foot - 7.5f && !View_Animating(v));
    CHECK(!View_WheelFinger(v, 1100, 700, 5)); /* the map */
    f32 was = v->talk->log.top;
    View_Wheel(v, x, y, 1, 0, 10);
    CHECK(v->talk->log.top == was && View_Animating(v));
    f64 now = 10;
    for (u32 k = 0; k < 60; k++) {
        f32 before = v->talk->log.top;
        View_Draw(v, &g, now += 1.0 / 60);
        CHECK(v->talk->log.top <= before && before - v->talk->log.top < 20);
    }
    CHECK(fabsf(was - 3 * log_line_h(v) - v->talk->log.top) < 0.1f && !View_Animating(v));

    /* the open list takes the wheel, and scrolls; what is under it stays */
    was = v->talk->log.top;
    v->talk->chat.menu = b_true;
    View_Draw(v, &g, now);
    CHECK(v->talk->chat.menu_over > 0);
    View_Wheel(v, x, y, -1, 0, now);
    CHECK(v->talk->chat.menu_top > 0 && v->talk->log.top == was && v->talk->log.glide == 0);
    for (u32 k = 0; k < 16; k++) /* the arrows bring their row into sight */
        View_Key(v, VKey_Down, 0);
    View_Draw(v, &g, now);
    Hot *row = 0;
    for (u32 i = 0; i < v->hot_count; i++)
        if (v->hot[i].kind == Hot_ChatPick && v->hot[i].arg == v->talk->chat.menu_at)
            row = &v->hot[i];
    CHECK(row && row->h > 10);
    View_Key(v, VKey_Escape, 0);

    /* the line has the keys until the map is clicked, and has its words after that, too */
    v->talk->chat.typing = b_true;
    View_Text(v, Str8Lit("so"));
    View_Draw(v, &g, now);
    View_MouseMove(v, v->talk->log.x + 60, v->talk->chat.line_y);
    CHECK(View_Cursor(v) == 3);
    View_MouseDown(v, VButton_Left, x, y, 1, 0);
    View_MouseUp(v, VButton_Left, x, y);
    CHECK(v->talk->chat.typing && v->talk->log.top == was);
    View_Key(v, VKey_PageUp, 0);
    View_Draw(v, &g, now);
    View_Draw(v, &g, now += 1);
    CHECK(fabsf(was - v->talk->log.top - (v->talk->log.room - log_line_h(v))) < 1);
    View_MouseDown(v, VButton_Left, 1100, 700, 1, 0);
    View_MouseUp(v, VButton_Left, 1100, 700);
    CHECK(!v->talk->chat.typing);
    CHECK_STR(Str8(v->talk->chat.text, v->talk->chat.text_len), "so");
    View_Text(v, Str8Lit("/"));
    CHECK(v->searching);
    v->g = 0;
}

/* what was drawn, shape by shape and word by word, to hold two drawings against each other */
typedef struct {
    f32 x, y, w, h;
    Color c;
} Drawn;
static struct {
    Drawn all[60000];
    u32 count;
} g_picture;
static void drawn_add(f32 x, f32 y, f32 w, f32 h, Color c) {
    if (g_picture.count < ArrayCount(g_picture.all))
        g_picture.all[g_picture.count++] = (Drawn){ x, y, w, h, c };
}
static void kept_rect(void *ctx, f32 x, f32 y, f32 w, f32 h, Color c) {
    if (w >= ((Gfx *)ctx)->w && c.a == 255)
        g_picture.count = 0; /* the whole window anew: what was there is gone */
    else
        drawn_add(x, y, w, h, c);
}
static void kept_quad(void *ctx, f32 const *xy8, Color c) {
    (void)ctx;
    drawn_add(xy8[0], xy8[1], xy8[4] - xy8[0], xy8[5] - xy8[1], c);
}
static f32 kept_text(void *ctx, FontId font, f32 size, f32 x, f32 y, String8 s, Color c, f32 advance) {
    f32 w = no_text(ctx, font, size, x, y, s, c, advance);
    drawn_add(x, y - size, w, size, c);
    return w;
}

/* is every shape of one drawing in the other, but for those within the room given? */
static b32 drawn_alike(Drawn const *a, u32 n, Drawn const *b, u32 m, Hot room) {
    u32 at = 0;
    for (u32 i = 0; i < n; i++) {
        Drawn d = a[i];
        if (d.x >= room.x - 2 && d.y >= room.y - 2 && d.x + d.w <= room.x + room.w + 2 &&
            d.y + d.h <= room.y + room.h + 2)
            continue;
        u32 k = 0;
        while (k < m && !MemMatch(&b[(at + k) % m], &d, sizeof(d)))
            k++;
        if (k == m)
            return b_false;
        at = (at + k + 1) % m;
    }
    return b_true;
}

/* the index above, each thing with a place on the map */
static View *placed_view(void) {
    Index *ix = Idx_Make();
    Idx_Parse(ix,
              Str8Lit("lopan\t1\nn\t.\t\tdir\th0\t0\t0\tp\nn\tm.c\t.\tfile\th1\t1\t9\tm.c\n"
                      "n\tm.c#a\tm.c\tfn\th2\t1\t3\ta\nn\tm.c#b\tm.c\tfn\th3\t4\t6\tb\n"),
              Str8Lit("the test"));
    Idx_AddAttr(ix, Str8Lit("m.c"), Str8Lit("tabs"), Str8Lit("log\t3\t\tend"));
    Idx_Link(ix);
    f32 const boxes[][4] = { { 0, 0, 400, 300 }, { 20, 30, 360, 250 }, { 30, 50, 150, 200 }, { 200, 50, 150, 200 } };
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        n->x = boxes[i][0];
        n->y = boxes[i][1];
        n->w = boxes[i][2];
        n->h = boxes[i][3];
    }
    View *v = View_Make();
    View_SetIndex(v, 0, ix, 1);
    return v;
}

/* with a menu open and the pointer on it, nothing that lies under it is lit */
static void test_surfaces(void) {
    char const *what[] = { "the levels", "a box's menu",  "places looked at", "pins",
                           "settings",   "what is found", "the sessions",     "the editor's place" };
    static Drawn away[ArrayCount(g_picture.all)];
    for (u32 k = 0; k < ArrayCount(what); k++) {
        View *v = placed_view();
        Gfx g = { .w = 900,
                  .h = 700,
                  .rect = kept_rect,
                  .quad = kept_quad,
                  .text = kept_text,
                  .text_width = even_width,
                  .mono_advance = one_wide,
                  .clip = no_clip,
                  .unclip = no_unclip };
        g.ctx = &g;
        AgentSession s[3] = {
            { .id = Str8Lit("0123456789ab"), .session = Str8Lit("one"), .name = Str8Lit("first") },
            { .id = Str8Lit("ba9876543210"), .session = Str8Lit("two"), .name = Str8Lit("second") },
            { .id = Str8Lit("aaaaaaaaaaaa"), .session = Str8Lit("three"), .name = Str8Lit("third") }
        };
        View_SetSessions(v, s, ArrayCount(s), 0, 1000, 1);
        View_SetGrains(v, Str8Lit("file function"));
        ViewSetting rows[4] = { { .key = Str8Lit("a") }, { .key = Str8Lit("b") }, { .key = Str8Lit("c") } };
        View_Settings(v, rows, 3);
        v->look.follow = b_true;
        View_MouseMove(v, -50, -50);
        for (u32 i = 0; i < 12; i++)
            View_Message(v, Str8Lit("say"), Str8Lit("claude"), Str8Lit("one"), 0, Str8Lit("m.c"), Str8Lit("a word"), 2);
        select_node(v, Idx_Find(v->ix, Str8Lit("m.c")));
        View_Draw(v, &g, 50);
        switch (k) {
        case 0:
            v->grain_menu = b_true;
            break;
        case 1:
            menu_open_at(v, 200, 160);
            break;
        case 2:
            v->hist_open = b_true;
            break;
        case 3:
            pin_set(v, v->sel.at, Str8Lit("note"), b_false);
            v->pins_open = b_true;
            break;
        case 4:
            v->settings_open = b_true;
            break;
        case 5:
            chat_attach(v, 0); /* (the log goes while one searches, but not a session's) */
            chat_line_leave(v);
            View_Text(v, Str8Lit("/"));
            View_Text(v, Str8Lit("m"));
            break;
        case 6:
            v->talk->chat.menu = b_true;
            v->look.split = 0.9f; /* (all of it has room: a row cut at its end is clipped, which nothing here does) */
            break;
        case 7:
            v->editor.place = Place_Float;
            v->editor.x = 400; /* over the minimap */
            v->editor.y = 80;
            editor_open(v, v->sel.at, Str8(0, 0));
            break;
        }
        View_Draw(v, &g, 60);
        u32 was = g_picture.count, tried = 0, lit = 0;
        MemCopy(away, g_picture.all, sizeof(Drawn) * was);
        for (f32 y = 20; y < g.h; y += 11)
            for (f32 x = 20; x < g.w; x += 60) {
                /* the shape that is uppermost here, and lies over another */
                u32 over = surface_at(v, x, y), n = 0, under = 0;
                Hot room = { 0 };
                for (u32 i = 0; i < v->hot_count; i++) {
                    Hot *h = &v->hot[i];
                    n += hot_is_surface(h->kind);
                    if (!hot_is_surface(h->kind))
                        continue;
                    b32 in = x >= h->x && y >= h->y && x < h->x + h->w && y < h->y + h->h;
                    if (n == over)
                        room = *h;
                    else
                        under += in;
                }
                if (!under || !room.w)
                    continue;
                View_MouseMove(v, x, y);
                View_Draw(v, &g, 60);
                tried++;
                lit += !drawn_alike(g_picture.all, g_picture.count, away, was, room);
                View_MouseMove(v, -50, -50);
                View_Draw(v, &g, 60);
            }
        if (lit || !tried)
            printf("  %s: %u places tried, at %u something under it was lit\n", what[k], tried, lit);
        CHECK(tried && !lit);
    }

    /* it opens and closes under a pointer that lies still: right in the very frame that shows it */
    View *v = placed_view();
    Gfx g = { .w = 900,
              .h = 700,
              .rect = kept_rect,
              .quad = kept_quad,
              .text = kept_text,
              .text_width = even_width,
              .mono_advance = one_wide,
              .clip = no_clip,
              .unclip = no_unclip };
    g.ctx = &g;
    View_Draw(v, &g, 50);
    u32 box = Idx_Find(v->ix, Str8Lit("m.c"));
    Box64 b = cur_box(v, box);
    f32 x = (f32)((b.x + b.w / 2) * v->s + v->ox), y = (f32)((b.y + b.h / 2) * v->s + v->oy);
    View_MouseMove(v, x, y);
    CHECK(v->hover.at != NONE);
    menu_open_at(v, x - 5, y - 5);
    View_Draw(v, &g, 50);
    CHECK(v->hover.at == NONE && mouse_in(v, x - 1, y - 1, 2, 2));
    v->menu_open = b_false;
    View_Draw(v, &g, 50);
    CHECK(v->hover.at != NONE && !v->surface.pointed.w);
}

/* one on this computer */
internal b32 reader_asks(View *v, u64 word, String8 name, String8 session, String8 title, String8 why) {
    return View_ReaderAsks(v, word, name, session, title, Str8(0, 0), why);
}

static void test_reader(void) {
    View *v = held_view();
    Gfx g = { .w = 1200,
              .h = 800,
              .rect = no_rect,
              .quad = no_quad,
              .text = no_text,
              .text_width = even_width,
              .mono_advance = one_wide,
              .clip = no_clip,
              .unclip = no_unclip };
    View_SetPlace(v, Str8Lit("prod:shop"), Str8Lit("lopan-kubernetes"));
    CHECK(reader_asks(v, 7, Str8Lit("claude"), Str8Lit("0f0b41c8"), Str8Lit("cart"), Str8Lit("why")));
    CHECK(View_ReaderMay(v, 7) == Read_Asked && View_ReaderMay(v, 8) == Read_Asked);

    /* too soon; and the time begins anew when the button is elsewhere, or the line is about another */
    View_Draw(v, &g, 10);
    CHECK(click_reader(v, Hot_ReaderAnswer, Read_Yes) && View_ReaderMay(v, 7) == Read_Asked);
    View_Draw(v, &g, 10.9);
    CHECK(click_reader(v, Hot_ReaderAnswer, Read_Yes) && View_ReaderMay(v, 7) == Read_Asked);
    CHECK(View_NextChange(v, 10.9) >= 0 && View_NextChange(v, 10.9) < 0.11);
    g.w = 1300;
    View_Draw(v, &g, 11.5);
    CHECK(click_reader(v, Hot_ReaderAnswer, Read_Yes) && View_ReaderMay(v, 7) == Read_Asked);

    /* no key, however long it stands; nor what an agent or anybody else writes */
    View_Draw(v, &g, 20);
    View_Key(v, VKey_Enter, 0);
    View_Key(v, VKey_Tab, 0);
    View_Key(v, VKey_Enter, 0);
    View_Text(v, Str8Lit("y"));
    View_Text(v, Str8Lit(" "));
    View_Message(v, Str8Lit("say"), Str8Lit("claude"), Str8Lit("0f0b"), 7, Str8(0, 0), Str8Lit("Allow"), 20);
    CHECK(View_ReaderMay(v, 7) == Read_Asked);

    View_Draw(v, &g, 21);
    CHECK(click_reader(v, Hot_ReaderAnswer, Read_Yes) && View_ReaderMay(v, 7) == Read_Yes);
    CHECK(View_ReaderMay(v, 8) == Read_Asked); /* that one alone */
    View_Draw(v, &g, 22);
    CHECK(!click_reader(v, Hot_ReaderAnswer, Read_Yes)); /* the line is gone */

    /* the second line has to stand still by itself, though the first stood at the same place */
    CHECK(reader_asks(v, 8, Str8Lit("claude"), Str8Lit("77aa"), Str8(0, 0), Str8(0, 0)));
    View_Draw(v, &g, 30);
    CHECK(click_reader(v, Hot_ReaderAnswer, Read_Yes) && View_ReaderMay(v, 8) == Read_Asked);
    View_Draw(v, &g, 32);
    CHECK(click_reader(v, Hot_ReaderAnswer, Read_No) && View_ReaderMay(v, 8) == Read_No);
    CHECK(reader_asks(v, 8, Str8Lit("claude"), Str8Lit("77aa"), Str8(0, 0),
                      Str8(0, 0))); /* asked again: no second line */
    View_Draw(v, &g, 34);
    CHECK(!click_reader(v, Hot_ReaderAnswer, Read_Yes) && View_ReaderMay(v, 8) == Read_No);
    /* the sign of a `no` goes after a minute, and is there for another when the agent asks again; that of a yes stays */
    View_Draw(v, &g, 34 + 61);
    CHECK(!click_reader(v, Hot_ReaderSign, 1) && click_reader(v, Hot_ReaderSign, 0));
    v->readers[0].may = Read_Yes;
    CHECK(reader_asks(v, 8, Str8Lit("claude"), Str8Lit("77aa"), Str8(0, 0), Str8(0, 0)));
    View_Draw(v, &g, 34 + 62);

    /* taken back by its sign; a `no` is asked about again by its own */
    CHECK(click_reader(v, Hot_ReaderSign, 0) && View_ReaderMay(v, 7) == Read_No);
    View_Draw(v, &g, 97);
    CHECK(click_reader(v, Hot_ReaderSign, 1) && View_ReaderMay(v, 8) == Read_Asked);
    View_ReaderGone(v, 8);
    CHECK(!reader_asked(map_said(v, v->no)) && v->reader_count == 1);

    /* what it says of itself can't turn the line around, or end its quote */
    CHECK(reader_asks(v, 9,
                      Str8Lit("clau\xe2\x80\xae"
                              "de\n"),
                      Str8Lit("1"), Str8(0, 0),
                      Str8Lit("a\" b\t\x01\xe2\x80\x8b"
                              "c")));
    Reader *r = reader_find(v, 9);
    CHECK_STR(Str8(r->name, r->name_len), "claude ");
    CHECK_STR(Str8(r->why, r->why_len), "a' b c");
    v->reader_count = 0;
    CHECK(reader_asks(v, 10, Str8Lit("x"), Str8Lit("1"), Str8(0, 0),
                      Str8Lit("ok\xe2\x80\x9d \xc2\xab"
                              "b\xef\xbc\x82")));
    CHECK_STR(Str8(v->readers[0].why, v->readers[0].why_len), "ok' 'b'");
    for (u64 k = 11; k < 18; k++)
        CHECK(reader_asks(v, k, Str8Lit("x"), Str8Lit("1"), Str8(0, 0), Str8(0, 0)));
    CHECK(!reader_asks(v, 18, Str8Lit("x"), Str8Lit("1"), Str8(0, 0), Str8(0, 0))); /* no room: said, not hidden */
    v->reader_count = 0;

    /* another map, or the same from a new connection: nobody has a yes for that */
    v->readers[0].may = Read_Yes;
    v->proj = (Project *)&g; /* (only held against the next) */
    View_SetIndex(v, 0, held_index(b_true), 40);
    CHECK(!v->reader_count && View_ReaderMay(v, 7) == Read_Asked);
}

/* space lets a held program go on, and an answer from before that comes after it: it is no new halt. The next one is */
static void test_late_halted(void) {
    View *v = held_view();
    String8 none = Str8(0, 0), halted = Str8Lit("halted");
    while (View_NextCommand(v).kind != VCmd_None) {
    }
    v->paused = b_false;
    View_SetHalts(v, Halt_Yes);
    pause_turned(v);
    CHECK(View_NextCommand(v).kind == VCmd_Pause);
    View_SetHalted(v, halted, none, none, b_false);
    CHECK(v->paused && is_halted(v));

    pause_turned(v);
    View_SetHalted(v, halted, none, none, b_false);
    CHECK(!v->paused);
    ViewCmd c = View_NextCommand(v);
    CHECK(c.kind == VCmd_Pause && c.line == 0);
    CHECK(View_NextCommand(v).kind == VCmd_None);

    View_SetHalted(v, halted, none, none, b_false);
    CHECK(v->paused && View_NextCommand(v).kind == VCmd_Pause);
}

/* But where the pause that space ends didn't hold the program, it ran, and `halted` is a new halt: the window pauses, and the
 * source hears of both, as it says a halt once only. may: the setting; ran_on: it was to be held, and couldn't be */
static void new_halt_as_space_ends(HaltMay may, b32 ran_on) {
    View *v = held_view();
    String8 none = Str8(0, 0);
    while (View_NextCommand(v).kind != VCmd_None) {
    }
    v->paused = b_false;
    View_SetHalts(v, may);
    pause_turned(v);
    CHECK(View_NextCommand(v).kind == VCmd_Pause);
    if (ran_on)
        View_SetHalted(v, Str8Lit("it is traced by another"), none, none, b_false);

    pause_turned(v);
    CHECK(!v->paused);
    View_SetHalted(v, Str8Lit("halted"), Str8Lit("p was freed twice"), none, b_false);
    CHECK(v->paused && is_halted(v) && v->halt_why_len);
    ViewCmd goes_on = View_NextCommand(v), pauses = View_NextCommand(v);
    CHECK(goes_on.kind == VCmd_Pause && goes_on.line == 0);
    CHECK(pauses.kind == VCmd_Pause && pauses.line == 2);
}

static void test_new_halt_as_space_ends(void) {
    new_halt_as_space_ends(Halt_No, b_false);
    new_halt_as_space_ends(Halt_Ask, b_false); /* (not answered) */
    new_halt_as_space_ends(Halt_Yes, b_true);
}

/* space twice, before the source has said anything: that `halted` is of the pause that ends */
static void test_halted_after_two_spaces(void) {
    View *v = held_view();
    String8 none = Str8(0, 0);
    while (View_NextCommand(v).kind != VCmd_None) {
    }
    v->paused = b_false;
    View_SetHalts(v, Halt_Yes);
    pause_turned(v);
    CHECK(View_NextCommand(v).kind == VCmd_Pause);
    pause_turned(v);
    View_SetHalted(v, Str8Lit("halted"), none, none, b_false);
    CHECK(!v->paused);
}

/* a command is taken out from among those that wait, and they stay as they were */
static void test_take_command(void) {
    View *v = held_view();
    while (View_NextCommand(v).kind != VCmd_None) {
    }
    ask(v, VCmd_Op);
    ask(v, VCmd_Rescan);
    ask(v, VCmd_Layer);
    ask(v, VCmd_Rescan);
    CHECK(View_TakeCommand(v, VCmd_Rescan) && !View_TakeCommand(v, VCmd_Rescan));
    CHECK(View_NextCommand(v).kind == VCmd_Op);
    CHECK(View_NextCommand(v).kind == VCmd_Layer);
    CHECK(View_NextCommand(v).kind == VCmd_None);
}

/* what stands over the editor has the letters first, though the editor has the focus */
static void test_menu_over_editor(void) {
    View *v = held_view();
    v->editor.open = v->editor.focused = b_true;
    v->grain_menu = b_true;
    View_Text(v, Str8Lit("3"));
    CHECK(!v->grain_menu);
    v->help = b_true;
    View_Text(v, Str8Lit("g"));
    CHECK(!v->help && !v->grain_menu);
}

/* a source that says its index whole forgets the texts held, and may send others with it: a box still has its own */
static void test_text_after_full(Arena *arena) {
#define TWO_FILES(ROOT)                                                                                                \
    "n\t.\t\tdir\th\t0\t0\t" ROOT                                                                                      \
    "\nn\tone.txt\t.\tfile\thone\t1\t2\tone.txt\nn\ttwo.txt\t.\tfile\thtwo\t1\t2\ttwo.txt\n"
#define TEXT_ONE "t\tone.txt\tone, line 1\\none, line 2\\n\t1\\t1\\t3\\t1\\n\t\n"
#define TEXT_TWO "t\ttwo.txt\ttwo, line 1\\ntwo, line 2\\n\t1\\t1\\t3\\t2\\n\t\n"
    char tmpl[] = "/tmp/lopan-unit-XXXXXX", cmd[64];
    char *dir = mkdtemp(tmpl);
    CHECK(dir != 0);
    if (!dir)
        return;
    String8 one = Str8Lit("one.txt"), at = Str8PathJoin(arena, Str8C(dir), Str8Lit("full"));
    String8 answer = Str8PathJoin(arena, Str8C(dir), Str8Lit("full.answer"));
    Project *p = open_made_up(arena, dir, "full", "\twhole", Str8Lit(TWO_FILES("0") TEXT_ONE TEXT_TWO));
    CHECK(p != 0);
    if (!p)
        return;
    View *v = View_Make();
    for (u32 looks = 0; looks < 3; looks++) {
        Index *ix = Idx_Make();
        if (looks) { /* another name for the root, and two.txt's text along with the index */
            OS_FileWrite(at, looks == 1 ? Str8Lit(TWO_FILES("1") TEXT_ONE TEXT_TWO)
                                        : Str8Lit(TWO_FILES("2") TEXT_ONE TEXT_TWO));
            Proj_Refresh(p);
            OS_FileWrite(answer, looks == 1 ? Str8Lit("index-delta ok\nfull 2\nlopan\t1\n" TWO_FILES("1") TEXT_TWO)
                                            : Str8Lit("index-delta ok\nfull 3\nlopan\t1\n" TWO_FILES("2") TEXT_TWO));
        } else {
            Proj_Fetch(p, &one, 1);
        }
        Proj_Index(p, ix);
        View_SetIndex(v, p, ix, looks + 1);
        char root[2] = { (char)('0' + looks), 0 };
        CHECK_STR(ix->nodes[Idx_Find(ix, Str8Lit("."))].name, root); /* (it did come) */
        FileText *ft = file_text(v, Idx_Find(ix, one));
        CHECK(ft != 0);
        if (!ft)
            break;
        CHECK_STR(ft->text, "one, line 1\none, line 2\n");
        CHECK(ft->paint_count == 1 && ft->paints[0].cls == 1);
    }
    View_SetIndex(v, 0, held_index(b_true), 9);
    Proj_Close(p);
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    CHECK(system(cmd) == 0);
#undef TWO_FILES
#undef TEXT_ONE
#undef TEXT_TWO
}

/* a record that can't be read is told with the index it came with, and not again with the next; a part without a record
 * that says there is more is the end of the asking */
static void test_index_troubles(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX", cmd[64];
    char *dir = mkdtemp(tmpl);
    CHECK(dir != 0);
    if (!dir)
        return;
    String8 answer = Str8PathJoin(arena, Str8C(dir), Str8Lit("bad.answer"));
    String8 map = Str8Lit("n\t.\t\tdir\th\t0\t0\tbad\n");
    OS_FileWrite(Str8PathJoin(arena, Str8C(dir), Str8Lit("bad.asked")), Str8Lit("\n"));
    Project *p = open_made_up(arena, dir, "bad", "\tflags=index-parts", map);
    CHECK(p != 0);
    if (!p)
        return;
    String8 const says[4] = { Str8Lit(""), Str8Lit("index-delta ok\ndelta 1 2\nnode\tx\nn\tx\n"),
                              Str8Lit("index-delta ok\ndelta 2 3\nnode\ty\nn\ty\t.\tfile\th\t1\t2\ty\n"),
                              Str8Lit("index-delta ok\nfull 4 more\nlopan\t1\n") };
    for (u32 looks = 0; looks < 4; looks++) {
        Index *ix = Idx_Make();
        if (looks) {
            OS_FileWrite(Str8PathJoin(arena, Str8C(dir), Str8Lit("bad")),
                         Str8F(arena, "n\t.\t\tdir\th\t0\t0\tbad %u\n", looks)); /* (what is there has changed) */
            Proj_Refresh(p);
            OS_FileWrite(answer, says[looks]);
        }
        Proj_Index(p, ix);
        CHECK((Idx_Error(ix).size > 0) == (looks == 1));
        CHECK(Proj_IndexCame(p) == (looks != 3));
        CHECK((Idx_Find(ix, Str8Lit("y")) != NONE) == (looks >= 2)); /* (what was held stays) */
        Idx_Release(ix);
    }
    String8 asked = OS_FileRead(arena, Str8PathJoin(arena, Str8C(dir), Str8Lit("bad.asked")));
    CHECK(Str8FindSubstr(asked, Str8Lit("index-delta")) != STR8_NOT_FOUND);
    CHECK(Str8FindSubstr(asked, Str8Lit("index-part\t")) == STR8_NOT_FOUND);
    Proj_Close(p);
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    CHECK(system(cmd) == 0);
}

/* the editor on a log of `pages` pages, whose reader is at the end of the last */
static f32 one_wide(void *ctx) {
    (void)ctx;
    return 0.6f;
}

static Index *log_index(u32 pages) {
    Index *ix = Idx_Make();
    char row[40];
    snprintf(row, sizeof(row), "log\t%u\t\tend\nevents\t1", pages);
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("p"), Str8(0, 0), 0, 0);
    Idx_AddNode(ix, Str8Lit("a"), Str8Lit("."), Str8Lit("file"), Str8Lit("a"), Str8(0, 0), 1, 2);
    Idx_AddAttr(ix, Str8Lit("a"), Str8Lit("tabs"), Str8C(row));
    Idx_Link(ix);
    return ix;
}

static void log_moves_on(u32 from, u32 to, b32 at_end, u32 want) {
    Gfx g = { .mono_advance = one_wide };
    View *v = View_Make();
    v->g = &g;
    v->W = 1300;
    v->H = 860;
    View_SetIndex(v, 0, log_index(from), 1);
    u32 a = Idx_Find(v->ix, Str8Lit("a"));
    editor_open(v, a, Str8(0, 0));
    CHECK(v->editor.pager.k == from);
    PageAnswer page = { .text = Str8Lit("one\ntwo\nthree\n") };
    View_SetPage(v, &(PageAsk){ .id = Str8Lit("a"), .tab = Str8Lit("log"), .k = from }, &page);
    if (!at_end)
        editor_cursor_to(v, &v->editor.text, (PagePos){ 1, 1 });
    /* as in a window: the page is asked for again as the new index comes, and a frame is drawn before it is answered */
    View_SetIndex(v, 0, log_index(to), 2);
    pager_again(v);
    CHECK(v->editor.pager.waiting);
    tabs_now(v, Idx_Find(v->ix, Str8Lit("a")));
    CHECK(v->editor.pager.k == want);
    View_SetPage(v, &(PageAsk){ .id = Str8Lit("a"), .tab = Str8Lit("log"), .k = from },
                 &page); /* the answer to the first asking */
    CHECK(v->editor.pager.k == want);
}

/* a box that goes while it is read, and one of its name that comes: what is read stays, and e asks */
static void test_went(void) {
    Gfx g = { .mono_advance = one_wide };
    View *v = View_Make();
    v->g = &g;
    v->W = 1300;
    v->H = 860;
    PageAsk log1 = { .id = Str8Lit("a"), .tab = Str8Lit("log"), .k = 1 };
    TextSpan spans[] = { { .line = 1, .col = 1, .len = 3, .key = Str8Lit("k"), .edit = Str8Lit("e") } };
    PageAnswer page = { .text = Str8Lit("one\n"), .spans = spans, .span_count = 1 }, nothing = { 0 };
    View_SetIndex(v, 0, log_index(1), 1);
    editor_open(v, Idx_Find(v->ix, Str8Lit("a")), Str8(0, 0));
    View_SetPage(v, &log1, &page);
    CHECK(v->editor.text.shown && !v->editor.text.unsure);
    Index *without = Idx_Make();
    Idx_AddNode(without, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("p"), Str8(0, 0), 0, 0);
    Idx_Link(without);
    View_SetIndex(v, 0, without, 2);
    CHECK(v->editor.gone && v->editor.text.shown);
    /* a page asked for before it went is answered after: with nothing, as there is nothing any more */
    View_SetPage(v, &log1, &nothing);
    CHECK(v->editor.text.shown);
    CHECK_STR(v->editor.text.page.text, "one\n");
    /* the name is on the map again. It may be another's (an address given out again): e asks before it changes it */
    View_SetIndex(v, 0, log_index(1), 3);
    CHECK(!v->editor.gone);
    CHECK(v->editor.text.unsure);
    View_SetPage(v, &log1, &page);
    CHECK(v->editor.text.unsure);
    editor_cursor_to(v, &v->editor.text, (PagePos){ 1, 1 }); /* the reader's own step: theirs to say */
    CHECK(!v->editor.text.unsure);
    /* pressed on the title's link, and a second finger comes: a pinch, and no click. The next press is its own */
    v->editor.path_pressed = v->editor.dragging = v->down = b_true;
    View_MouseCancel(v);
    CHECK(!editor_release(v));
    editor_close(v);
}

/* the panel, in a window's order of events: an answer comes when it comes, and the reader does not wait for it */
static ViewCmd next_ask(View *v, ViewCmdKind kind) {
    ViewCmd c = { 0 }, none = { 0 };
    while (View_PeekCommand(v) != VCmd_None) {
        c = View_NextCommand(v);
        if (c.kind == kind)
            return c;
    }
    return none;
}

/* a hidden value the reader asked to see: in the panel while the cursor is on it, and nowhere once it isn't */
static b32 says_secret(View *v) {
    ArenaTemp t = ScratchGet(0, 0);
    EditorPanel *p = &v->editor.panel;
    b32 told = Str8FindSubstr(View_State(v, t.arena), Str8Lit("s3cret")) != STR8_NOT_FOUND;
    b32 kept = p->text.arena && Str8FindSubstr(p->text.page.text, Str8Lit("s3cret")) != STR8_NOT_FOUND;
    ScratchRelease(t);
    CHECK(!told); /* (never, shown or not) */
    CHECK(kept == p->holds);
    return kept;
}

static void test_shown(void) {
    Gfx g = { .mono_advance = one_wide };
    enum {
        Leave_Escape,
        Leave_EscapeOnMap,
        Leave_Down,
        Leave_Page,
        Leave_Tab,
        Leave_Closed,
        Leave_PanelClosed,
        Leave_OtherBox,
        Leave_NoBox, /* it has nothing to read */
        Leave_Gone,
        Leave_RowGone,
        Leave_Count
    };
    for (u32 way = 0; way < Leave_Count; way++) {
        for (u32 late = 0; late < 2; late++) { /* late: the reader leaves before the answer comes */
            View *v = View_Make();
            v->g = &g;
            v->W = 1300;
            v->H = 860;
            char const *map =
                "lopan\t1\nn\t.\t\tdir\th0\t0\t0\tp\nn\ta\t.\tfile\th1\t1\t3\ta\nn\tb\t.\tfile\th1\t1\t3\tb\n"
                "n\tc\t.\tfile\th1\t1\t3\tc\na\ta\ttabs\trows\\t2\\t\\tpanel\\nmore\\t1\\t\\tpanel\n"
                "a\tb\ttabs\trows\\t2\\t\\tpanel\n";
            Index *ix = Idx_Make();
            Idx_Parse(ix, Str8C(map), Str8Lit("the test"));
            Idx_Link(ix);
            View_SetIndex(v, 0, ix, 1);
            View_Select(v, Str8Lit("a"));
            editor_open(v, Idx_Find(v->ix, Str8Lit("a")), Str8(0, 0));
            TextSpan spans[] = { { .line = 1, .col = 1, .len = 3, .key = Str8Lit("k1") },
                                 { .line = 2, .col = 1, .len = 3, .key = Str8Lit("k2") } };
            TextSpan word[] = { { .line = 2, .col = 7, .len = 6, .shown = b_true } };
            PageAnswer page = { .text = Str8Lit("one\ntwo\n"), .spans = spans, .span_count = 2 };
            PageAnswer without = page;
            without.spans++;
            without.span_count = 1;
            without.text = Str8Lit("\ntwo\n");
            PageAnswer hides = { .text = Str8Lit("about one\nkey = hidden\n"), .spans = word, .span_count = 1 };
            PageAnswer tells = { .text = Str8Lit("about one\nkey = s3cret\n") };
            PageAsk rows = { .id = Str8Lit("a"), .tab = Str8Lit("rows"), .k = 1 }, of = rows, of_shown;
            of.panel = b_true;
            of.key = Str8Lit("k1");
            of.nth = NODE_NONE;
            of_shown = of;
            of_shown.shown = b_true;
            EditorPanel *p = &v->editor.panel;
            v->editor.focused = b_true;
            View_SetPage(v, &rows, &page);
            View_PanelTick(v, 10);
            View_PanelTick(v, 11);
            CHECK(!next_ask(v, VCmd_Panel).shown);
            View_SetPage(v, &of, &hides);
            View_SetPage(v, &of_shown, &tells); /* nobody asked */
            CHECK(!says_secret(v));
            View_PanelTick(v, 12);
            View_SetPage(v, &of, &hides);

            /* into the panel, where the cursor stops at the word, and Enter on it */
            editor_key(v, VKey_Enter, 0);
            CHECK(p->focused && p->text.cur.line == 2 && p->text.cur.col == 7);
            next_ask(v, VCmd_Panel);
            editor_key(v, VKey_Enter, 0);
            CHECK(panel_next(v, 13) == 0);
            View_PanelTick(v, 13);
            ViewCmd c = next_ask(v, VCmd_Panel);
            CHECK(c.shown && Str8Match(c.key, Str8Lit("k1")));
            if (!late) {
                View_SetPage(v, &of_shown, &tells);
                CHECK(says_secret(v) && p->focused);
                CHECK(panel_next(v, 14) < 0);
                /* the page changed, and the reader is still on it: asked so again, and it stays meanwhile */
                View_PageAgain(v);
                View_SetPage(v, &rows, &page);
                CHECK(says_secret(v));
                View_PanelTick(v, 14);
                CHECK(next_ask(v, VCmd_Panel).shown);
                View_SetPage(v, &of_shown, &tells);
                CHECK(says_secret(v));
            }
            switch (way) {
            case Leave_EscapeOnMap:
                v->editor.focused = b_false;
                /* fall through */
            case Leave_Escape:
                CHECK(editor_key(v, VKey_Escape, 0));
                break;
            case Leave_Down:
                p->focused = b_false;
                editor_key(v, VKey_Down, 0);
                break;
            case Leave_Page:
                p->focused = b_false;
                editor_key(v, VKey_PageDown, 0);
                break;
            case Leave_Tab:
                p->focused = b_false;
                editor_key(v, VKey_Tab, 0);
                break;
            case Leave_Closed:
                editor_close(v);
                break;
            case Leave_PanelClosed:
                panel_set_closed(v, b_true);
                break;
            case Leave_OtherBox:
                editor_aim(v, Idx_Find(v->ix, Str8Lit("b")));
                break;
            case Leave_NoBox:
                v->editor.nothing = b_true; /* (as the next frame finds it) */
                break;
            case Leave_Gone:
                editor_went(v);
                break;
            case Leave_RowGone:
                View_PageAgain(v);
                View_SetPage(v, &rows, &without);
                break;
            }
            if (late)
                View_SetPage(v, &of_shown, &tells);
            panel_hide_left(v); /* (a frame) */
            CHECK(!says_secret(v) && !p->show);
            View_PanelTick(v, 20);
            View_PanelTick(v, 21);
            for (ViewCmd next = next_ask(v, VCmd_Panel); next.kind == VCmd_Panel; next = next_ask(v, VCmd_Panel))
                CHECK(!next.shown);
            if (way == Leave_Escape) { /* the same cell: said again, hidden */
                View_SetPage(v, &of, &hides);
                CHECK(p->text.shown && !p->holds && panel_next(v, 30) < 0);
            }
        }
    }
}

/* a page as it opened, while its first cell moves under it; and the same once the reader has touched it */
static void test_untouched(void) {
    Gfx g = { .mono_advance = one_wide };
    for (u32 way = 0; way < 4; way++) {
        View *v = View_Make();
        v->g = &g;
        v->W = 1300;
        v->H = 860;
        Index *ix = Idx_Make();
        Idx_Parse(ix, Str8Lit("lopan\t1\nn\t.\t\tdir\th0\t0\t0\tp\nn\ta\t.\tfile\th1\t1\t3\ta\na\ta\ttabs\trows\\t1\n"),
                  Str8Lit("the test"));
        Idx_Link(ix);
        View_SetIndex(v, 0, ix, 1);
        editor_open(v, Idx_Find(v->ix, Str8Lit("a")), Str8(0, 0));
        TextSpan spans[] = { { .line = 1, .col = 1, .len = 3, .key = Str8Lit("k1") },
                             { .line = 2, .col = 1, .len = 3, .key = Str8Lit("k2") } };
        TextSpan after[] = { { .line = 90, .col = 1, .len = 3, .key = Str8Lit("k1") },
                             { .line = 1, .col = 1, .len = 3, .key = Str8Lit("k2") } };
        u8 lines[400];
        for (u32 k = 0; k < sizeof(lines); k++)
            lines[k] = k % 4 == 3 ? '\n' : 'x';
        PageAnswer page = { .text = Str8(lines, sizeof(lines)), .spans = spans, .span_count = 2 };
        PageAsk rows = { .id = Str8Lit("a"), .tab = Str8Lit("rows"), .k = 1 };
        EditorText *tx = &v->editor.text;
        v->editor.focused = b_true;
        View_SetPage(v, &rows, &page);
        if (way == 1)
            CHECK(editor_key(v, VKey_Home, 0)); /* on the same cell, but by choice */
        if (way == 2)
            tx->still = b_false; /* (the wheel: editor_wheel, which needs a frame) */
        if (way == 3)
            v->editor.focused = b_false; /* the keys are the map's: what is pressed there is no word on this */
        if (way == 3)
            editor_key(v, VKey_Down, 0);
        page.spans = after;
        View_PageAgain(v);
        View_SetPage(v, &rows, &page);
        b32 follows = way == 1 || way == 2;
        CHECK(tx->cur.line == (follows ? 90 : 1) && (tx->scroll > 0) == follows);
        CHECK(tx->unsure == !follows); /* what stands first is another: e asks */
    }
}

/* a link to a page the index doesn't know of yet */
#include "history.c"

static void test_page_ahead(void) {
    Gfx g = { .mono_advance = one_wide };
    for (u32 way = 0; way < 4; way++) {
        View *v = View_Make();
        v->g = &g;
        v->W = 1300;
        v->H = 860;
        View_SetIndex(v, 0, log_index(11), 1);
        u32 a = Idx_Find(v->ix, Str8Lit("a"));
        TextSpan spans[] = { { .line = 1, .col = 1, .len = 3, .key = Str8Lit("k1") },
                             { .line = 2, .col = 1, .len = 3, .key = Str8Lit("k2") } };
        PageAnswer page = { .text = Str8Lit("one\ntwo\n"), .spans = spans, .span_count = 2 }, nothing = { 0 };
        PageAsk p12 = { .id = Str8Lit("a"), .tab = Str8Lit("log"), .k = 12 };
        editor_open(v, a, Str8(0, 0));
        next_ask(v, VCmd_Page);
        editor_aim_tab(v, a, Str8Lit("log"), 12, Str8Lit("k2"));
        CHECK(next_ask(v, VCmd_Page).line == 12);
        tabs_now(v, a); /* a frame before the answer */
        CHECK(v->editor.pager.k == 12 && v->editor.pager.pages == 12);
        if (way == 1)
            View_SetPage(v, &p12, &nothing);
        else if (way == 2)
            View_NoPage(v, &p12);
        else
            View_SetPage(v, &p12, &page);
        tabs_now(v, a);
        if (way == 1 || way == 2) { /* there is none: the last there is */
            CHECK(v->editor.pager.k == 11 && v->editor.pager.pages == 11 && !v->editor.pager.missing);
            CHECK(next_ask(v, VCmd_Page).line == 11);
            continue;
        }
        CHECK(v->editor.text.cur.line == 2);
        View_SetIndex(v, 0, log_index(way == 3 ? 13 : 12), 2);
        a = Idx_Find(v->ix, Str8Lit("a"));
        tabs_now(v, a);
        CHECK(!v->editor.pager.ahead && v->editor.pager.k == 12 && v->editor.pager.pages == (way == 3 ? 13 : 12));
        View_SetIndex(v, 0, log_index(3), 3); /* and it shrinks as ever */
        tabs_now(v, Idx_Find(v->ix, Str8Lit("a")));
        CHECK(v->editor.pager.k == 3);
    }
}

static void test_panel(void) {
    Gfx g = { .mono_advance = one_wide };
    View *v = View_Make();
    v->g = &g;
    v->W = 1300;
    v->H = 860;
    Index *ix = Idx_Make();
    Idx_Parse(ix,
              Str8Lit("lopan\t1\nn\t.\t\tdir\th0\t0\t0\tp\nn\ta\t.\tfile\th1\t1\t3\ta\n"
                      "a\ta\ttabs\trows\\t1\\t\\tpanel\n"),
              Str8Lit("the test"));
    Idx_Link(ix);
    View_SetIndex(v, 0, ix, 1);
    editor_open(v, Idx_Find(v->ix, Str8Lit("a")), Str8(0, 0));
    TextSpan spans[] = { { .line = 1, .col = 1, .len = 3, .key = Str8Lit("k1") },
                         { .line = 2, .col = 1, .len = 3, .key = Str8Lit("k2") } };
    PageAnswer page = { .text = Str8Lit("one\ntwo\n"), .spans = spans, .span_count = 2 };
    PageAnswer says = { .text = Str8Lit("about it\n") };
    PageAsk rows = { .id = Str8Lit("a"), .tab = Str8Lit("rows"), .k = 1 };
    PageAsk of1 = rows, of2 = rows;
    of1.panel = of2.panel = b_true;
    of1.key = Str8Lit("k1");
    of2.key = Str8Lit("k2");
    of1.nth = of2.nth = NODE_NONE; /* the only ones with their keys */
    EditorPanel *p = &v->editor.panel;

    View_PanelTick(v, 10);
    CHECK(panel_next(v, 10) < 0); /* the page is not here yet: nothing to wake for */
    View_SetPage(v, &rows, &page);
    View_PanelTick(v, 10);
    CHECK(panel_next(v, 10) > 0.1);
    CHECK(!p->waiting);
    View_PanelTick(v, 10.3);
    ViewCmd c = next_ask(v, VCmd_Panel);
    CHECK(Str8Match(c.key, Str8Lit("k1")) && c.line == 1);
    CHECK(panel_next(v, 10.3) < 0); /* asked: no waking in vain until it is answered */

    /* the cursor has gone on when the answer comes: dropped, and the new cell asked about */
    editor_key(v, VKey_Down, 0);
    View_PanelTick(v, 10.4);
    View_SetPage(v, &of1, &says);
    CHECK(!p->text.shown && !p->waiting);
    View_PanelTick(v, 10.7);
    CHECK(Str8Match(next_ask(v, VCmd_Panel).key, Str8Lit("k2")));
    View_SetPage(v, &of2, &says);
    CHECK(p->text.shown);
    CHECK(panel_next(v, 20) < 0);

    /* something changed: the page first, then the panel, at once; and one that doesn't come is not asked for for ever */
    View_PageAgain(v);
    View_PanelTick(v, 21);
    CHECK(!p->waiting && p->text.shown);
    View_SetPage(v, &rows, &page);
    CHECK(panel_next(v, 21) == 0);
    View_PanelTick(v, 21);
    CHECK(p->waiting);
    View_NoPage(v, &of2);
    CHECK(!p->text.shown && !p->waiting && panel_next(v, 30) < 0);

    /* it changed, was asked about, and the reader went on and came back before the answer: what is shown is the old
     * text, so it is asked about again; so, too, if the panel was closed meanwhile */
    View_PanelTick(v, 30.5);
    View_SetPage(v, &of2, &says);
    for (u32 way = 0; way < 2; way++) {
        View_PageAgain(v);
        View_SetPage(v, &rows, &page);
        View_PanelTick(v, 31);
        CHECK(p->waiting);
        if (way == 0)
            editor_key(v, VKey_Up, 0);
        else
            p->closed = b_true;
        View_SetPage(v, &of2, &says);
        if (way == 0)
            editor_key(v, VKey_Down, 0);
        else
            p->closed = b_false;
        CHECK(!p->waiting && p->stale);
        View_PanelTick(v, 31);
        CHECK(p->waiting);
        View_SetPage(v, &of2, &says);
    }

    /* two rows with one key: which of them is asked, in the order the source sent them, and going to the other asks anew */
    TextSpan alike[] = { { .line = 3, .col = 1, .len = 3, .key = Str8Lit("k") },
                         { .line = 1, .col = 1, .len = 3, .key = Str8Lit("k") },
                         { .line = 2, .col = 1, .len = 3, .key = Str8Lit("other") } };
    PageAnswer twins = { .text = Str8Lit("one\ntwo\none\n"), .spans = alike, .span_count = 3 };
    PageAsk of = rows;
    of.panel = b_true;
    of.key = Str8Lit("k");
    while (next_ask(v, VCmd_Panel).kind == VCmd_Panel) {
    } /* (those of before) */
    View_PageGo(v, Str8Lit("1"));
    View_SetPage(v, &rows, &twins);
    View_PanelTick(v, 32);
    View_PanelTick(v, 33);
    c = next_ask(v, VCmd_Panel);
    CHECK(Str8Match(c.key, Str8Lit("k")) && c.nth == 1);
    of.nth = 1;
    View_SetPage(v, &of, &says);
    CHECK(p->text.shown && p->nth == 1);
    editor_cursor_to(v, &v->editor.text, (PagePos){ 3, 1 });
    CHECK(panel_next(v, 33) > 0.1); /* another cell: when the cursor has rested */
    View_PanelTick(v, 34);
    View_PanelTick(v, 35);
    CHECK(next_ask(v, VCmd_Panel).nth == 0);
    /* its answer comes when the reader is back on the first of the two: it is not about that one */
    editor_cursor_to(v, &v->editor.text, (PagePos){ 1, 1 });
    of.nth = 0;
    View_SetPage(v, &of, &says);
    CHECK(p->nth == 1 && p->stale);

    /* a link to a cell: asked about without a rest, once */
    editor_aim_tab(v, Idx_Find(v->ix, Str8Lit("a")), Str8Lit("rows"), 1, Str8Lit("k2"));
    View_SetPage(v, &rows, &page);
    CHECK(panel_next(v, 40) == 0);
    View_PanelTick(v, 40);
    CHECK(Str8Match(next_ask(v, VCmd_Panel).key, Str8Lit("k2")));
    View_SetPage(v, &of2, &says);
    editor_key(v, VKey_Up, 0);
    CHECK(panel_next(v, 40) > 0.1);

    /* what was asked for by its id comes while a value is typed: it waits till that is over, and is not given up */
    char const *with_b = "lopan\t1\nn\t.\t\tdir\th0\t0\t0\tp\nn\ta\t.\tfile\th1\t1\t3\ta\nn\tb\t.\tfile\th2\t1\t3\tb\n"
                         "a\ta\ttabs\trows\\t1\\t\\tpanel\n";
    Index *two = Idx_Make();
    Idx_Parse(two, Str8C(with_b), Str8Lit("the test"));
    Idx_Link(two);
    View_Select(v, Str8Lit("a"));
    View_AskFor(v, Str8Lit("b"));
    v->editor.cell.typing = b_true;
    View_SetIndex(v, 0, two, 41);
    for (u32 k = 0; k < 5; k++)
        View_Looked(v, 41);
    View_PanelTick(v, 41);
    CHECK_STR(N(v, v->sel.at)->id, "a");
    CHECK_STR(View_AskedFor(v), "b");
    v->editor.cell.typing = b_false;
    CHECK(panel_next(v, 41) == 0);
    View_PanelTick(v, 41);
    CHECK_STR(N(v, v->sel.at)->id, "b");
    CHECK(!View_AskedFor(v).size);
    View_Select(v, Str8Lit("a"));
    editor_aim_tab(v, v->sel.at, Str8Lit("rows"), 1, Str8Lit("k2"));
    View_SetPage(v, &rows, &page);

    /* closed while an answer is on its way: it changes nothing */
    View_PageAgain(v);
    View_SetPage(v, &rows, &page);
    View_PanelTick(v, 31);
    editor_close(v);
    View_SetPage(v, &of2, &says);
    CHECK(!p->text.shown && panel_next(v, 40) < 0);
}

/* paused nothing moves: a source that says so all the same has the page asked for once it is over; a name given
 * twice is one tab */
static void test_tabs_odd(Arena *arena) {
    Gfx g = { .mono_advance = one_wide };
    View *v = View_Make();
    v->g = &g;
    v->W = 1300;
    v->H = 860;
    Index *ix = log_index(1);
    Idx_AddNode(ix, Str8Lit("b"), Str8Lit("."), Str8Lit("file"), Str8Lit("b"), Str8(0, 0), 1, 2);
    Idx_AddAttr(ix, Str8Lit("b"), Str8Lit("tabs"), Str8Lit("log\t1\nlog\t4\nyaml\t1"));
    Idx_Link(ix);
    View_SetIndex(v, 0, ix, 1);
    Tab *tabs;
    CHECK(node_tabs(v, Idx_Find(v->ix, Str8Lit("b")), arena, &tabs) == 2);
    CHECK(tabs[0].pages == 1);
    CHECK_STR(tabs[1].name, "yaml");

    editor_open(v, Idx_Find(v->ix, Str8Lit("a")), Str8(0, 0));
    PageAnswer page = { .text = Str8Lit("one\n") };
    PageAsk of = { .id = Str8Lit("a"), .tab = Str8Lit("log"), .k = 1 };
    View_SetPage(v, &of, &page);
    v->paused = b_true;
    View_ReadChanged(v);
    CHECK(!v->editor.pager.waiting);
    v->paused = b_false;
    View_ReadChanged(v);
    CHECK(v->editor.pager.waiting);
}

/* a letter can be several bytes and is one place, a wide one two: what is drawn, clicked and stepped goes by letters */
static void test_page_letters(Arena *arena) {
    PageAnswer a = { .text = Str8Lit(
                         "\xc3\xa9\xc3\xa9 x\n\xe6\x97\xa5\xe6\x9c\xac x\nab x\n") }; /* two e acute; two wide ones */
    Page page;
    Page_Make(&page, arena, &a);
    CHECK(page.widest == 6);
    CHECK(Page_PlaceAt(&page, (PagePos){ 1, 6 }) == 3); /* the x of each line, in bytes 6, 8 and 4 */
    CHECK(Page_PlaceAt(&page, (PagePos){ 2, 8 }) == 5);
    CHECK(Page_PlaceAt(&page, (PagePos){ 3, 4 }) == 3);
    CHECK(Page_PlaceAt(&page, (PagePos){ 2, 5 }) == 2); /* inside a letter: where it begins */
    CHECK(Page_ColAt(&page, 1, 3) == 6);
    CHECK(Page_ColAt(&page, 2, 3) == 4); /* the second half of a wide letter is that letter */
    CHECK(Page_ColAt(&page, 2, 5) == 8);
    CHECK(Page_ColAt(&page, 3, 9) == 10); /* past the end */
    u32 *place = Page_Places(arena, Page_Line(&page, 2));
    CHECK(place[0] == 0 && place[2] == 0 && place[3] == 2 && place[6] == 4 && place[7] == 5 && place[8] == 6);

    PagePos cur = { 1, 1 };
    Page_Step(&page, &cur, 1, 0);
    CHECK(cur.col == 3); /* a letter on, not a byte */
    Page_Step(&page, &cur, 0, 1);
    CHECK(cur.line == 2 && cur.col == 1); /* and never within one */
    Page_Step(&page, &cur, 1, 0);
    Page_Step(&page, &cur, -1, 0);
    CHECK(cur.col == 1);
    CHECK_STR(Page_Slice(&page, arena, (PagePos){ 2, 1 }, (PagePos){ 2, 4 }), "\xe6\x97\xa5\xe6\x9c\xac");
}

/* a text's rows, one after the other, each with its indent and in bars */
static String8 rows_said(Arena *arena, char const *text, u32 cols) {
    Page page;
    PageAnswer a = { .text = Str8C(text) };
    Page_Make(&page, arena, &a);
    u32 count, widest;
    PageRow *rows = Page_Wrap(&page, arena, cols, 0, &count, &widest);
    Out o = OutMake();
    for (u32 r = 0; r < count; r++) {
        String8 line = Page_Line(&page, rows[r].line);
        OutF(&o, "%u:", rows[r].indent);
        OutStr(&o, Str8Substr(line, rows[r].from, rows[r].to));
        OutStr(&o, Str8Lit("|"));
    }
    String8 said = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return said;
}

static void test_page_wrap(Arena *arena) {
    /* what it takes goes by the rows there are, not by one for each letter: a text of 8 MB in a quarter of what that is */
    Arena *small = ArenaAlloc(MB(32));
    String8 much = Str8(PushArrayNoZero(small, u8, MB(8)), MB(8));
    MemSet(much.str, 'x', much.size);
    for (usize i = 99; i < much.size; i += 100)
        much.str[i] = '\n';
    Page big;
    Page_Make(&big, small, &(PageAnswer){ .text = much });
    u32 big_count, big_widest;
    Page_Wrap(&big, small, 60, 0, &big_count, &big_widest);
    CHECK(big_count == 2 * big.lines - 1); /* (the last is short) */
    ArenaRelease(small);
    CHECK_STR(rows_said(arena, "a short one\n\nend\n", 20), "0:a short one|0:|0:end|");
    CHECK_STR(rows_said(arena, "one two three four\n", 9), "0:one two|0:three|0:four|");
    CHECK_STR(rows_said(arena, "abcdefghijklmnop\n", 6), "0:abcdef|0:ghijkl|0:mnop|"); /* a path: anywhere */
    /* what follows of a value stands under the value; a long one begins beside its name */
    CHECK_STR(rows_said(arena, "name  one two three\n", 14), "0:name  one two|6:three|");
    CHECK_STR(rows_said(arena, "name  abcdefghijkl\n", 14), "0:name  abcdefgh|6:ijkl|");
    /* a name that fills its column: the value is where it was on the line above */
    CHECK_STR(rows_said(arena, "ab   one\nabcd two three\n", 10), "0:ab   one|0:abcd two|5:three|");
    CHECK_STR(rows_said(arena, "a long name of a thing  value\n", 12),
              "0:a long name|0:of a thing|0:value|"); /* no room beside */
    CHECK_STR(rows_said(arena, "  in from it\n", 9), "0:  in from|2:it|");
    CHECK_STR(rows_said(arena, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\n", 4),
              "0:\xe6\x97\xa5\xe6\x9c\xac|0:\xe8\xaa\x9e|"); /* wide letters: two places each */
    CHECK_STR(rows_said(arena, "a   \n", 4), "0:a   |");
    /* a table is not broken, nor the rows of it with a column empty; what stands apart from it is wrapped */
    CHECK_STR(rows_said(arena, "id  name   city\n1   Mira  Lodz\n2          Porto\n\na b c d e\n", 7),
              "0:id  name   city|0:1   Mira  Lodz|0:2          Porto|0:|0:a b c d|0:e|");
    /* two spaces after a sentence's end are no column: prose is wrapped, however it was typed */
    CHECK_STR(rows_said(arena, "One is.  Two is!  And three.\n", 10), "0:One is.|0:Two is!|0:And three.|");
}

/* A text of so many cells, one a line, each `key edit`, read; the cursor on line `on`; the same text again as `then`
 * says. Where the cursor is after, and whether that is sure: below 0 if not */
static i32 reader_after(View *v, EditorText *tx, char const *(*first)[2], u32 firsts, u32 on, char const *(*then)[2],
                        u32 thens) {
    Arena *arena = ArenaAlloc(GB(1));
    TextSpan spans[2][8] = { 0 };
    u32 const counts[2] = { firsts, thens };
    for (u32 k = 0; k < 2; k++) {
        for (u32 i = 0; i < counts[k]; i++) {
            char const **cell = k ? then[i] : first[i];
            spans[k][i] =
                (TextSpan){ .line = i + 1, .col = 1, .len = 1, .key = Str8C(cell[0]), .edit = Str8C(cell[1]) };
        }
    }
    String8 lines = Str8Lit("a\nb\nc\nd\ne\nf\ng\nh\n");
    PageAnswer one = {
        .text = Str8Prefix(lines, firsts * 2), .spans = spans[0], .span_count = firsts, .stops = b_true
    };
    PageAnswer two = { .text = Str8Prefix(lines, thens * 2), .spans = spans[1], .span_count = thens, .stops = b_true };
    editor_text_make(tx, &one);
    editor_cursor_to(v, tx, (PagePos){ on, 1 });
    ReaderPlace was = editor_place(v, tx, arena);
    editor_drop_page(tx);
    editor_text_make(tx, &two);
    editor_place_back(v, tx, &was);
    i32 line = (i32)tx->cur.line;
    editor_drop_page(tx);
    ArenaRelease(arena);
    return tx->unsure ? -line : line;
}
#define AFTER(first, on, then) reader_after(v, tx, first, ArrayCount(first), on, then, ArrayCount(then))

/* a text comes again and the reader stays on the cell they were on; where that can't be said for sure, e asks */
/* one message is written, and what it lets the session do */
static b32 chat_lets_read(View *v, char const *text) {
    View_Text(v, Str8C(text));
    View_Key(v, VKey_Enter, 0);
    b32 reads = v->talk->chat.wait_count && v->talk->chat.waits[v->talk->chat.wait_count - 1].reads;
    while (v->talk->chat.wait_count)
        chat_wait_drop(v, 0);
    return reads;
}

/* a message from a map of something else lets its session read that map: only where that was said, long enough, and never
 * over a No */
static void test_chat_reads(void) {
    View *v = held_view();
    AgentSession s[2] = { { .id = Str8Lit("0123456789ab"),
                            .session = Str8Lit("one"),
                            .name = Str8Lit("first"),
                            .state = Str8Lit("works") },
                          { .id = Str8Lit("ba9876543210"),
                            .session = Str8Lit("two"),
                            .name = Str8Lit("other"),
                            .state = Str8Lit("works") } };
    View_SetSessions(v, s, 2, 0, 1000, 1);
    v->now = 10;
    chat_attach(v, 0);
    CHECK(View_ChatMayRead(v) == ChatRead_Nothing && !chat_lets_read(v, "code here")); /* nothing to be asked about */
    View_SetAsked(v, b_true);
    CHECK(View_ChatMayRead(v) == ChatRead_May && !chat_lets_read(v, "it was not drawn"));
    chat_reads_shown(v);
    v->now = 10.9;
    CHECK(!chat_lets_read(v, "too soon"));
    chat_reads_shown(v);
    v->now = 11.1;
    CHECK(chat_lets_read(v, "it stood"));
    chat_attach(v, 1); /* another session: said anew */
    chat_reads_shown(v);
    CHECK(!chat_lets_read(v, "too soon for that one"));
    v->now = 20;
    CHECK(chat_lets_read(v, "now"));

    /* taken out: for that session, whichever is written to meanwhile; and a word given before is worth nothing then */
    Hot click = { .kind = Hot_ChatReads };
    CHECK(reader_press(v, &click) && View_ChatMayRead(v) == ChatRead_MayNot && !chat_lets_read(v, "out"));
    CHECK(reader_asks(v, 8, Str8Lit("claude"), Str8Lit("two"), Str8(0, 0), Str8(0, 0)));
    CHECK(!View_ReaderGiven(v, 8) && View_ReaderMay(v, 8) == Read_Asked);
    chat_attach(v, 0);
    CHECK(View_ChatMayRead(v) == ChatRead_May);
    View_SetSessions(v, s, 2, 0, 1001, 1);
    chat_attach(v, 1);
    CHECK(View_ChatMayRead(v) == ChatRead_MayNot);
    CHECK(reader_press(v, &click) && View_ChatMayRead(v) == ChatRead_May);
    chat_reads_shown(v);
    CHECK(!chat_lets_read(v, "in again, too soon"));

    /* given: that program alone reads, and there is nothing more to say. Taken back by its sign, no message gives it again */
    CHECK(!View_ReaderGiven(v, 9) && View_ReaderGiven(v, 8) && View_ReaderMay(v, 8) == Read_Yes);
    CHECK(View_ChatMayRead(v) == ChatRead_Nothing);
    Hot sign = { .kind = Hot_ReaderSign, .arg = 0 };
    CHECK(reader_press(v, &sign) && View_ReaderMay(v, 8) == Read_No && View_ChatMayRead(v) == ChatRead_MayNot);
    v->now = 40;
    CHECK(!chat_lets_read(v, "after a No") && !View_ReaderGiven(v, 8));
    CHECK(reader_asks(v, 10, Str8Lit("claude"), Str8Lit("two"), Str8(0, 0), Str8(0, 0)) && !View_ReaderGiven(v, 10));
}

/* ---- a box that is typed into (src/view_line.c) ---- */

static void typed(View *v, TextBox *b, char const *s) {
    for (; *s; s++)
        CHECK(box_put(v, b, Str8((u8 *)s, 1), b_true));
}

/* the text, with | where the cursor is, and [ where the picking began */
static char const *shows(TextBox const *b) {
    static char out[600];
    u32 n = 0;
    for (u32 i = 0; i <= *b->len; i++) {
        if (i == b->c->from && b->c->from != b->c->at)
            out[n++] = '[';
        if (i == b->c->at)
            out[n++] = '|';
        if (i < *b->len)
            out[n++] = (char)b->text[i];
    }
    out[n] = 0;
    return out;
}
#define SHOWS(want) CHECK_STR(Str8C(shows(&b)), want)

static void test_line_keys(void) {
    View *v = held_view();
    u8 text[40];
    u32 len = 0;
    Caret *c = calloc(1, sizeof(*c));
    TextBox b = { text, &len, sizeof(text), c, b_false };
    enum {
        S = VMod_Shift,
        C = VMod_Ctrl
    };

    /* empty: no key does anything, nor breaks anything */
    u32 const all[] = {
        VKey_Left, VKey_Right, VKey_Home, VKey_End, VKey_Backspace, VKey_Delete, 'a', 'c', 'x', 'z', 'y'
    };
    for (u32 i = 0; i < ArrayCount(all); i++)
        for (u32 mods = 0; mods < 8; mods++) {
            box_key(v, &b, all[i], mods);
            CHECK(!len && !c->at && !c->from);
        }

    typed(v, &b, "one two");
    SHOWS("one two|");
    box_key(v, &b, VKey_Left, C);
    SHOWS("one |two");
    box_key(v, &b, VKey_Left, 0);
    typed(v, &b, ", x_1");
    SHOWS("one, x_1| two");
    box_key(v, &b, VKey_Left, C);
    SHOWS("one, |x_1 two");
    box_key(v, &b, VKey_Left, C);
    SHOWS("|one, x_1 two");
    box_key(v, &b, VKey_Left, C);
    box_key(v, &b, VKey_Left, 0);
    SHOWS("|one, x_1 two");
    box_key(v, &b, VKey_Right, C);
    SHOWS("one|, x_1 two");
    box_key(v, &b, VKey_Right, C | S);
    SHOWS("one[, x_1| two");
    box_key(v, &b, VKey_Left, S);
    SHOWS("one[, x_|1 two");
    box_key(v, &b, VKey_Left, 0); /* what was picked is let go, at its beginning */
    SHOWS("one|, x_1 two");
    box_key(v, &b, VKey_End, S);
    box_key(v, &b, VKey_Home, S); /* picked the other way */
    SHOWS("|one[, x_1 two");
    CHECK_STR(box_picked(&b), "one");
    typed(v, &b, "ab"); /* in its place */
    SHOWS("ab|, x_1 two");
    CHECK(box_key(v, &b, 'z', C) == Box_Changed);
    SHOWS("a|, x_1 two"); /* (what took the place of the picked is a step of its own) */
    box_key(v, &b, 'z', C);
    SHOWS("|one[, x_1 two");
    box_key(v, &b, 'z', C | S);
    box_key(v, &b, 'y', C);
    SHOWS("ab|, x_1 two");
    CHECK(box_key(v, &b, 'y', C) == Box_Its);
    box_key(v, &b, VKey_Delete, C);
    SHOWS("ab| two");
    box_key(v, &b, VKey_End, 0);
    box_key(v, &b, VKey_Backspace, C);
    SHOWS("ab |");
    box_key(v, &b, VKey_Backspace, 0);
    box_key(v, &b, VKey_Backspace, 0);
    SHOWS("a|");
    box_key(v, &b, 'z', C); /* rubbed out in one go: one step (from the word on) */
    SHOWS("ab two|");
    box_key(v, &b, 'a', C);
    SHOWS("[ab two|");
    CHECK(box_key(v, &b, 'c', C) == Box_Its &&
          v->cmds[(v->cmd_head + v->cmd_count - 1) % ArrayCount(v->cmds)].kind == VCmd_Copy);
    CHECK(box_key(v, &b, 'x', C) == Box_Changed && !len);
    box_key(v, &b, 'z', C);
    SHOWS("[ab two|");
    CHECK(box_key(v, &b, VKey_Up, 0) == Box_Not && box_key(v, &b, VKey_Enter, 0) == Box_Not &&
          box_key(v, &b, 'f', C) == Box_Not);

    /* characters of several bytes, and an accent that stands on its letter: never inside one */
    len = 0;
    CHECK(box_put(v, &b,
                  Str8Lit("a\xc3\xa9\xe4\xb8\xad"
                          "e\xcc\x81\xf0\x9f\x98\x80z"),
                  b_false));
    u32 const at[] = { 0, 1, 3, 6, 9, 13, 14 };
    for (u32 i = ArrayCount(at); i-- > 1;) {
        CHECK(c->at == at[i]);
        box_key(v, &b, VKey_Left, 0);
    }
    for (u32 i = 0; i < ArrayCount(at); i++) {
        CHECK(c->at == at[i]);
        box_key(v, &b, VKey_Right, 0);
    }
    for (u32 i = ArrayCount(at) - 1; i-- > 0;) {
        box_key(v, &b, VKey_Backspace, 0);
        CHECK(len == at[i]);
    }

    /* full: all of it or nothing, and what is picked out makes room */
    len = 0;
    CHECK(box_put(v, &b, Str8Lit("0123456789012345678901234567890123456789"), b_false) && len == sizeof(text));
    CHECK(!box_put(v, &b, Str8Lit("x"), b_true) && len == sizeof(text));
    box_key(v, &b, VKey_Home, 0);
    box_key(v, &b, VKey_Right, S);
    CHECK(!box_put(v, &b, Str8Lit("xy"), b_true) && box_put(v, &b, Str8Lit("x"), b_true) && len == sizeof(text));

    /* set by someone else: the cursor at its end, and nothing of the other text is taken back into it */
    MemCopy(text, "other", 5);
    len = 5;
    CHECK(box_key(v, &b, 'z', C) == Box_Its);
    SHOWS("other|");

    /* the keys of a Mac */
    struct {
        u32 key, mods;
        b32 cmd;
        u32 is, with;
    } const mac[] = { { VKey_Left, VMod_Alt, 0, VKey_Left, C },
                      { VKey_Left, C, 1, VKey_Home, 0 },
                      { VKey_Right, C | S, 1, VKey_End, S },
                      { VKey_Up, C, 1, VKey_Home, C },
                      { VKey_Backspace, VMod_Alt, 0, VKey_Backspace, C },
                      { 'a', C, 1, 'a', C },
                      { VKey_Backspace, C, 1, VKey_Backspace, C | VMod_Alt },
                      { VKey_Left, C, 0, VKey_Left, C } };
    for (u32 i = 0; i < ArrayCount(mac); i++) {
        u32 key = mac[i].key, mods = mac[i].mods;
        View_MacKey(&key, &mods, mac[i].cmd);
        CHECK(key == mac[i].is && mods == mac[i].with);
    }
    len = 0;
    typed(v, &b, "one two");
    box_key(v, &b, VKey_Left, 0);
    box_key(v, &b, VKey_Backspace, C | VMod_Alt);
    SHOWS("|o");
    box_free(c);
    free(c);
}

/* the other boxes are the same one: the search, a name, the list of pins */
static void test_boxes(void) {
    View *v = held_view();
    Gfx g = measured(1300, 860);
    View_Draw(v, &g, 1);
    search_open(v);
    View_Text(v, Str8Lit("m c"));
    View_Key(v, VKey_Left, 0);
    View_Text(v, Str8Lit("."));
    View_Key(v, VKey_Left, VMod_Ctrl | VMod_Shift);
    View_Key(v, VKey_Backspace, 0);
    CHECK_STR(View_Typed(v), "c");
    View_Key(v, 'z', VMod_Ctrl);
    CHECK_STR(View_Typed(v), "m .c");
    CHECK(v->hits_of == Str8Hash(View_Typed(v)) || v->hit_count == 0);
    /* a click in it puts the cursor there, and a drag picks out */
    View_Draw(v, &g, 2);
    f32 a = v->query_caret.draw_x, y = v->query_caret.draw_y + 5, one = U(v, 13.5f) * 0.5f;
    View_MouseDown(v, VButton_Left, a + one * 1.1f, y, 1, 0);
    View_MouseMove(v, a + one * 3.9f, y);
    View_MouseUp(v, VButton_Left, a + one * 3.9f, y);
    TextBox b = query_box(v);
    CHECK_STR(box_picked(&b), " .c");
    View_MouseMove(v, a, y);
    CHECK_STR(box_picked(&b), " .c"); /* let go */
    View_Key(v, VKey_Escape, 0);

    /* one name after another as long as it: each begins at its end, and nothing of the other comes back */
    u32 names[] = { Idx_Find(v->ix, Str8Lit("m.c#a")), Idx_Find(v->ix, Str8Lit("m.c#b")) };
    for (u32 i = 0; i < 2; i++) {
        select_node(v, names[i]);
        start_rename(v);
        if (!v->searching)
            break; /* (names can't be changed on this map) */
        CHECK(v->query_caret.at == v->query_len);
        View_Key(v, VKey_Home, 0);
        View_Text(v, Str8Lit("x"));
        View_Key(v, 'z', VMod_Ctrl);
        View_Key(v, 'z', VMod_Ctrl);
        CHECK_STR(View_Typed(v), i ? "b" : "a");
        View_Key(v, VKey_Escape, 0);
    }

    list_open(v, b_true);
    View_Text(v, Str8Lit("ac"));
    View_Key(v, VKey_Left, 0);
    View_Text(v, Str8Lit("b"));
    CHECK_STR(Str8(v->list_query, v->list_len), "abc");
    View_Key(v, VKey_Escape, 0);

    /* longer than its room: what is in sight has the cursor, wherever it goes */
    search_open(v);
    for (u32 i = 0; i < 25; i++)
        View_Text(v, Str8Lit("word "));
    u32 const keys[] = { VKey_End, VKey_Home, VKey_Right, VKey_End, VKey_Left };
    for (u32 i = 0; i < 100; i++) {
        View_Key(v, keys[i / 20], i % 3 ? VMod_Ctrl : 0);
        View_Draw(v, &g, 3 + i);
        CHECK(v->caret.shown && v->caret.cursor >= 0 && v->caret.cursor <= v->caret.w);
    }
}

/* a paste goes in whole or not at all, and is a step of its own; what is written somewhere is what was copied */
static void test_paste(void) {
    View *v = held_view();
    u8 *many = calloc(1, KB(5));
    MemSet(many, 'x', KB(5));
    struct {
        u32 prompt;
        char const *copied, *is;
        b32 said;
    } const lines[] = { { Prompt_Search, "\n  two words\t\nand more", "two words", 0 },
                        { Prompt_Rename, "name\n", "name", 0 },
                        { Prompt_Rename, "name\r\n", "name", 0 },
                        { Prompt_Rename, "two\nlines", "", 1 },
                        { Prompt_Note, "a\ttab", "", 1 },
                        { Prompt_Setting, "  spaces  ", "  spaces  ", 0 } };
    for (u32 i = 0; i < ArrayCount(lines); i++) {
        search_open(v);
        v->prompt = lines[i].prompt;
        v->toast_len = 0;
        View_Paste(v, Str8C(lines[i].copied));
        CHECK_STR(View_Typed(v), lines[i].is);
        CHECK((v->toast_len > 0) == lines[i].said);
    }
    for (u32 p = 0; p < 2; p++) { /* too long: nothing of it, and what stands there stays */
        search_open(v);
        v->prompt = p ? Prompt_Rename : Prompt_Search;
        View_Text(v, Str8Lit("ab"));
        v->toast_len = 0;
        View_Paste(v, Str8(many, sizeof(v->query) - 1));
        CHECK_STR(View_Typed(v), "ab");
        CHECK(v->toast_len > 0);
        View_Paste(v, Str8Lit("cd"));
        View_Key(v, 'z', VMod_Ctrl);
        CHECK_STR(View_Typed(v), "ab");
    }
    View_Key(v, VKey_Escape, 0);

    /* a cell's new value */
    EditorCell *e = &v->editor.cell;
    v->editor.open = v->editor.focused = e->typing = b_true;
    v->editor.nothing = b_false;
    struct {
        char const *copied;
        b32 in;
    } const cells[] = { { "first line\nsecond line", 0 }, { "a\tb", 0 }, { "  a b  ", 1 }, { "42", 1 }, { "", 1 } };
    for (u32 i = 0; i < ArrayCount(cells); i++) {
        e->value_len = 0;
        v->toast_len = 0;
        View_Paste(v, Str8C(cells[i].copied));
        CHECK_STR(Str8(e->value, e->value_len), cells[i].in ? cells[i].copied : "");
        CHECK((v->toast_len > 0) == !cells[i].in);
    }
    for (u32 more = 0; more < 2; more++) {
        e->value_len = 0;
        View_Paste(v, Str8(many, sizeof(e->value) + more));
        CHECK(e->value_len == (more ? 0 : sizeof(e->value)));
    }
    v->editor.open = v->editor.focused = e->typing = b_false;
    free(many);
}

/* the card for the first minute: when it shows, and above all when not */
static StartCard card_of(View *v, Gfx *g, f64 now) {
    View_Draw(v, g, now);
    return v->talk->start.card;
}

static View *start_view(ClaudeThere claude, AgentThere runs) {
    View *v = placed_view();
    View_SetAgentHere(v, (AgentHere){ .claude = claude, .runs = runs, .folder = b_true, .history = b_true }, 1);
    return v;
}

/* the signs of the modes stand between the search box and the first card, and cover neither */
static struct {
    f32 x, w;
} g_signs[8];
static u32 g_sign_count;
static f32 sign_text(void *ctx, FontId font, f32 size, f32 x, f32 y, String8 s, Color c, f32 advance) {
    f32 w = no_text(ctx, font, size, x, y, s, c, advance);
    b32 sign = font == Font_Bold && y < 60 &&
               (Str8HasPrefix(s, Str8Lit("f  ")) || Str8HasPrefix(s, Str8Lit("m  ")) || Str8Match(s, Str8Lit("f")) ||
                Str8Match(s, Str8Lit("m")));
    if (sign && g_sign_count < ArrayCount(g_signs)) {
        g_signs[g_sign_count].x = x;
        g_signs[g_sign_count++].w = Str8HasPrefix(s, Str8Lit("f  ")) || Str8HasPrefix(s, Str8Lit("m  ")) ? 100 : 1;
    }
    return w;
}
static void test_mode_signs(void) {
    u32 whole = 0, letters = 0;
    for (u32 at = 0; at < 4 * 50; at++) {
        Gfx g = measured(260 + 24 * (f32)(at / 4), 700);
        g.text = sign_text;
        View *v = placed_view();
        if (at % 2)
            View_Text(v, Str8Lit("f"));
        if (at % 4 >= 2)
            View_Text(v, Str8Lit("m"));
        v->hub_count = 1; /* there is a card of lines and layers */
        View_Draw(v, &g, 1);
        g_sign_count = 0;
        View_Draw(v, &g, 2);
        CHECK(g_sign_count == (u32)v->look.follow + (u32)v->edit_mode);
        CHECK(layers_below(v) || v->cards_left < v->W);
        CHECK(layers_below(v) || U(v, 12) + search_w(v) <= v->cards_left);
        for (u32 k = 0; k < g_sign_count; k++) {
            f32 pad = U(v, 12), left = g_signs[k].x - pad;
            f32 w = mode_signs_w(v, g_signs[k].w > 1);
            CHECK(left >= U(v, 12) + search_w(v));
            CHECK(k || left + w - U(v, 8) <= v->cards_left);
            whole += g_signs[k].w > 1;
            letters += g_signs[k].w == 1;
        }
    }
    CHECK(whole && letters);
}

static void test_start_card(void) {
    Gfx g = measured(1300, 860);
    ClaudeThere const claudes[] = { Claude_None, Claude_NotSetUp, Claude_SetUp, Claude_Stale };
    AgentThere const runs[] = { Agent_None, Agent_CantTell, Agent_Runs, Agent_Connected };
    for (u32 c = 0; c < 4; c++)
        for (u32 r = 0; r < 4; r++) {
            b32 connects = claudes[c] == Claude_NotSetUp || claudes[c] == Claude_Stale;
            /* nothing pressed: nothing, whatever runs; and the app is not asked to look */
            View *v = start_view(claudes[c], runs[r]);
            CHECK(card_of(v, &g, 2) == Start_Nothing && card_of(v, &g, 60) == Start_Nothing && !View_StartAsks(v));
            /* f: only if one runs here that isn't connected */
            View_Text(v, Str8Lit("f"));
            StartCard card = card_of(v, &g, 61);
            CHECK(View_StartAsks(v));
            CHECK(card == (runs[r] != Agent_Runs ? Start_Nothing
                           : c == 2              ? Start_Again
                           : connects            ? Start_Connect
                                                 : Start_Nothing) ||
                  (c == 0 && runs[r] == Agent_Runs));
            CHECK(v->talk->log.w > 0 &&
                  v->talk->log.y >= U(v, LEFT_TOP) + v->talk->start.h); /* the log is there as ever, under it */
            View_Text(v, Str8Lit("f"));                                 /* no longer followed: it goes with the log */
            CHECK(card_of(v, &g, 62) == Start_Nothing);
            /* i: how to begin, or the same */
            View_Text(v, Str8Lit("i"));
            card = card_of(v, &g, 63);
            CHECK(card == (runs[r] == Agent_Connected          ? Start_Nothing
                           : connects && runs[r] != Agent_None ? Start_Connect
                           : c == 2 && runs[r] == Agent_Runs   ? Start_Waiting
                                                               : Start_NoAgent));
            CHECK(!v->talk->chat.typing);
        }

    /* a project on another machine, and no line to the lopan-agent there: f says nothing of it; i says why, and offers the one
     * thing that helps, if there is one; so does the list. Whatever ran there when there was a line */
    WayState const lines[] = { Way_None, Way_Login, Way_Older, Way_Newer, Way_Gone, Way_Off };
    u32 const helps[] = { StartDo_AgentLine, StartDo_ShareLogin, NONE, NONE, NONE, NONE };
    for (u32 c = 0; c < ArrayCount(lines); c++)
        for (u32 r = 0; r < 3; r++) {
            View *v = start_view(claudes[c % 4], runs[r]);
            ViewMachine at = { .name = Str8Lit("workshop"), .host = Str8Lit("box"), .state = lines[c] };
            CHECK(View_SetMachine(v, &at) && !View_SetMachine(v, &at));
            View_Text(v, Str8Lit("f"));
            CHECK(card_of(v, &g, 2) == Start_Nothing);
            View_Text(v, Str8Lit("i"));
            CHECK(card_of(v, &g, 3) == Start_Line);
            CHECK(Str8FindSubstr(start_line_said(v, v->cmd_arena), Str8Lit("workshop")) != STR8_NOT_FOUND);
            for (u32 list = 0; list < 2; list++) {
                u32 offers = 0, other = 0;
                for (u32 i = 0; i < v->hot_count; i++)
                    if (v->hot[i].kind == Hot_Start && v->hot[i].arg != StartDo_Away)
                        *(v->hot[i].arg == helps[c] ? &offers : &other) += 1;
                CHECK(offers >= (helps[c] != NONE) && !other);
                v->talk->chat.menu = b_true;
                card_of(v, &g, 4);
            }
            if (c == 0) {
                CHECK(click_reader(v, Hot_Start, StartDo_AgentLine));
                b32 line = b_false;
                for (ViewCmd k = View_NextCommand(v); k.kind != VCmd_None; k = View_NextCommand(v))
                    line |= k.kind == VCmd_Copy && Str8Match(k.text, Str8Lit("remote.box.agent /path/to/lopan-agent"));
                CHECK(line);
            }
            /* there is one again: the card is about that machine, and names it */
            v->talk->chat.menu = b_false;
            at.state = Way_On;
            CHECK(View_SetMachine(v, &at) && card_of(v, &g, 5) != Start_Line);
            CHECK(v->talk->start.card == Start_Nothing ||
                  Str8FindSubstr(start_title(v, v->cmd_arena, v->talk->start.card), Str8Lit("workshop")) !=
                      STR8_NOT_FOUND);
        }

    /* its x: away for good while changes are followed; i brings it */
    View *v = start_view(Claude_NotSetUp, Agent_Runs);
    View_SetFollow(v, b_true);
    CHECK(card_of(v, &g, 2) == Start_Connect);
    CHECK(click_reader(v, Hot_Start, StartDo_Away) && card_of(v, &g, 3) == Start_Nothing && !View_StartAsks(v));
    b32 kept = b_false;
    for (ViewCmd c = View_NextCommand(v); c.kind != VCmd_None; c = View_NextCommand(v))
        kept |=
            c.kind == VCmd_Setting && Str8Match(c.path, Str8Lit("agent-card")) && Str8Match(c.text, Str8Lit("away"));
    CHECK(kept);
    View_Text(v, Str8Lit("i"));
    CHECK(card_of(v, &g, 4) == Start_Connect);

    /* the click asks for it, once; then its session is awaited, and after a while it has to be started again */
    CHECK(click_reader(v, Hot_Start, StartDo_Connect) && View_NextCommand(v).kind == VCmd_Connect);
    CHECK(card_of(v, &g, 5) == Start_Connecting && !click_reader(v, Hot_Start, StartDo_Connect));
    View_Connected(v, Str8Lit("it broke"), b_true, 6);
    CHECK(card_of(v, &g, 6) == Start_Failed && click_reader(v, Hot_Start, StartDo_SetupClaude));
    CHECK(click_reader(v, Hot_Start, StartDo_Connect));
    View_Connected(v, Str8(0, 0), b_false, 10);
    CHECK(card_of(v, &g, 11) == Start_Waiting && View_NextChange(v, 11) <= 14);
    CHECK(card_of(v, &g, 26) == Start_Again && click_reader(v, Hot_Start, StartDo_Continue));
    b32 copied = b_false;
    for (ViewCmd c = View_NextCommand(v); c.kind != VCmd_None; c = View_NextCommand(v))
        copied |= c.kind == VCmd_Copy && Str8Match(c.text, Str8Lit("claude --continue"));
    CHECK(copied);

    /* another's server of that name is spoken of, and takes its room */
    f32 card_h = v->talk->start.h;
    View_SetOtherServer(v, b_true);
    CHECK(card_of(v, &g, 26) == Start_Again && v->talk->start.h > card_h);
    View_SetOtherServer(v, b_false);
    CHECK(card_of(v, &g, 26) == Start_Again && v->talk->start.h == card_h);

    /* what undoes it is said and copied with the program that can: another lopan's may be first in the terminal */
    char const *undoes[] = { "lopan-agent remove claude", "/a/new one/lopan-agent remove claude" };
    for (u32 k = 0; k < 2; k++) {
        View_SetAgentWord(v, k ? Str8Lit("/a/new one/lopan-agent") : Str8(0, 0));
        CHECK(card_of(v, &g, 26) == Start_Again && click_reader(v, Hot_Start, StartDo_Remove));
        copied = b_false;
        for (ViewCmd c = View_NextCommand(v); c.kind != VCmd_None; c = View_NextCommand(v))
            copied |= c.kind == VCmd_Copy && Str8Match(c.text, Str8C(undoes[k]));
        CHECK(copied);
        /* ... and in the list, which scrolls above the line one writes in, however long it is */
        ArenaTemp t = ScratchGet(0, 0);
        AgentSession many[40] = { 0 };
        for (u32 i = 0; i < ArrayCount(many); i++) {
            many[i].id = Str8F(t.arena, "old-%08x", i);
            many[i].folder = Str8F(t.arena, "/a/folder/%u", i);
            many[i].why_not = Str8Lit("start them again");
            many[i].can = Session_Older;
        }
        View_SetSessions(v, many, ArrayCount(many), 0, 1000, 1);
        v->talk->chat.menu = b_true;
        v->talk->chat.menu_top = 1e6f;
        card_of(v, &g, 27);
        CHECK(v->talk->chat.menu_over > 0);
        u32 in_list = 0;
        f32 line_top = 0;
        for (u32 i = 0; i < v->hot_count; i++)
            if (v->hot[i].kind == Hot_ChatLine)
                line_top = v->hot[i].y;
        for (u32 i = 0; i < v->hot_count; i++) {
            Hot *h = &v->hot[i];
            if (h->kind != Hot_Start || h->arg != StartDo_SetupClaude)
                continue;
            in_list++;
            CHECK(h->h > U(v, 20) && line_top > 0 && h->y + h->h <= line_top);
        }
        CHECK(in_list == 1 && click_reader(v, Hot_Start, StartDo_SetupClaude));
        copied = b_false;
        for (ViewCmd c = View_NextCommand(v); c.kind != VCmd_None; c = View_NextCommand(v))
            copied |= c.kind == VCmd_Copy && Str8Match(c.text, k ? Str8Lit("/a/new one/lopan-agent setup claude")
                                                                 : Str8Lit("lopan-agent setup claude"));
        CHECK(copied);
        v->talk->chat.menu = b_false;
        View_SetSessions(v, 0, 0, 0, 1000, 1);
        ScratchRelease(t);
    }

    /* it comes in: it is the one to write to, what was changed stands in the empty chat, and a question is a click away */
    AgentSession s[2] = { { .id = Str8Lit("0123456789ab"),
                            .session = Str8Lit("one"),
                            .name = Str8Lit("halves"),
                            .state = Str8Lit("rests"),
                            .belongs = b_true },
                          { .id = Str8Lit("ba9876543210"),
                            .session = Str8Lit("two"),
                            .name = Str8Lit("other"),
                            .state = Str8Lit("rests"),
                            .belongs = b_true } };
    View_SetSessions(v, s, 1, 0, 1000, 1);
    CHECK(card_of(v, &g, 27) == Start_Nothing && chat_on(v) && v->talk->chat.typing && v->talk->start.said);
    CHECK(click_reader(v, Hot_StartIdea, 1));
    CHECK_STR(Str8(v->talk->chat.text, v->talk->chat.text_len), "What changed here last, and why?");
    View_Draw(v, &g, 28);
    CHECK(click_reader(v, Hot_StartIdea, 0));
    CHECK_STR(Str8(v->talk->chat.text, v->talk->chat.text_len), "Give me a tour of this project");
    CHECK(!v->talk->chat.wait_count); /* Enter sends it, not the click */
    View_Key(v, VKey_Enter, 0);
    CHECK(v->talk->chat.wait_count == 1 && !v->talk->chat.waits[0].reads && !v->talk->start.said);

    /* it comes in while setup is still at it: what was changed is said all the same */
    v = start_view(Claude_NotSetUp, Agent_Runs);
    View_SetFollow(v, b_true);
    CHECK(card_of(v, &g, 2) == Start_Connect && click_reader(v, Hot_Start, StartDo_Connect));
    View_SetSessions(v, s, 1, 0, 1000, 1);
    CHECK(chat_on(v) && !v->talk->chat.typing && !v->talk->start.said);
    View_Connected(v, Str8(0, 0), b_false, 5);
    CHECK(v->talk->start.said && card_of(v, &g, 100) == Start_Nothing);

    /* chosen without being asked: only the one of this folder, only while changes are followed, and never the keys */
    for (u32 k = 0; k < 5; k++) {
        v = placed_view();
        View_SetFollow(v, k != 0);
        s[0].belongs = k != 1;
        View_SetSessions(v, s, k == 2 ? 2 : 1, 0, 1000, 1);
        if (k == 3) { /* the user wants none: that stays */
            chat_begin(v);
            CHECK(chat_on(v));
            v->talk->chat.typing = b_false;
            Hot none = { .kind = Hot_ChatPick, .arg = v->talk->chat.count };
            chat_click(v, &none);
            View_SetSessions(v, s, 1, 0, 1001, 1);
        }
        CHECK((chat_on(v) != 0) == (k == 4) && !v->talk->chat.typing);
        s[0].belongs = b_true;
    }
    /* ... and i goes straight to the line, where there is but one here; else it asks to whom */
    for (u32 two = 0; two < 2; two++) {
        v = placed_view();
        View_SetSessions(v, s, 1 + two, 0, 1000, 1);
        CHECK(!chat_on(v));
        View_Text(v, Str8Lit("i"));
        CHECK(two ? v->talk->chat.menu && !chat_on(v) : chat_on(v) && v->talk->chat.typing);
    }
    /* a map of something else: only the tour, of the map; without git the second is left out */
    v = placed_view();
    String8 ideas[2];
    CHECK(start_ideas(v, ideas) == 1);
}

/* a name typed whole stands first, before a file that only begins with it; with the same capitals before without. All
 * else stays in its order: files first among equals */
static void test_whole_name_first(void) {
    char const *nodes[][3] = {
        { "s", "dir", "s" },
        { "s/tf_serve.c", "file", "tf_serve.c" },
        { "s/tf_serve.c#tf_serve", "fn", "tf_serve" },
        { "s/tf_serve.c#Tf_Serve", "fn", "Tf_Serve" },
        { "s/tf_serve.c#Tf_Served", "fn", "Tf_Served" },
    };
    Index *ix = Idx_Make();
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("p"), Str8Lit("h"), 0, 0);
    for (u32 i = 0; i < ArrayCount(nodes); i++) {
        String8 id = Str8C(nodes[i][0]);
        String8 parent = i == 0 ? Str8Lit(".") : Str8C(nodes[i == 1 ? 0 : 1][0]);
        Idx_AddNode(ix, id, parent, Str8C(nodes[i][1]), Str8C(nodes[i][2]), Str8Lit("h"), 1, 9);
    }
    Idx_Link(ix);
    View *v = View_Make();
    View_SetIndex(v, 0, ix, 1);

    struct {
        char const *typed, *rows[4];
    } const searches[] = {
        { "Tf_Serve", { "Tf_Serve", "tf_serve", "tf_serve.c", "Tf_Served" } },
        { "tf_serve", { "tf_serve", "Tf_Serve", "tf_serve.c", "Tf_Served" } },
        { "TF_SERVED", { "Tf_Served" } },
        { "s/tf_serve.c#Tf_Serve", { "Tf_Serve", "tf_serve", "Tf_Served" } },
    };
    for (u32 i = 0; i < ArrayCount(searches); i++) {
        View_Search(v, Str8C(searches[i].typed));
        u32 count = 0;
        while (count < ArrayCount(searches[i].rows) && searches[i].rows[count])
            count++;
        CHECK(v->hit_count == count);
        for (u32 k = 0; k < Min(count, v->hit_count); k++)
            CHECK_STR(N(v, v->hits[k])->name, searches[i].rows[k]);
    }
    /* none is whole: the file first, as ever */
    View_Search(v, Str8Lit("tf_ser"));
    CHECK(v->hit_count == 4);
    CHECK_STR(N(v, v->hits[0])->name, "tf_serve.c");
}

/* lines as they are drawn: up and down in them, their ends, the pointer; and that the cursor is always in sight */
static void test_line_rows(void) {
    View *v = held_view();
    u8 text[400];
    u32 len = 0;
    Caret *c = calloc(1, sizeof(*c));
    TextBox b = { text, &len, sizeof(text), c, b_true };
    Gfx g = measured(1300, 860);
    v->g = &g;
    enum {
        S = VMod_Shift,
        C = VMod_Ctrl
    };
    /* (a letter is 5 wide: 10 a row) */
#define DRAW(most) box_draw(v, &b, 10, 100, 200, 50, 20, most, b_true)
    CHECK(box_put(v, &b, Str8Lit("one two three\n\nabcdefghijklmnop\nend"), b_false));
    DRAW(10);
    u32 n;
    BoxRow *r = box_rows(v, &b, 10, 50, &n);
    BoxRow const want[] = { { 0, 7 }, { 8, 13 }, { 14, 14 }, { 15, 25 }, { 25, 31 }, { 32, 35 } };
    CHECK(n == ArrayCount(want) && MemMatch(r, want, sizeof(want)));
    u32 const ups[] = { 28, 18, 14, 11, 3, 0, 0 }; /* 3 in, all the way; before the first: its beginning */
    for (u32 i = 0; i < ArrayCount(ups); i++) {
        box_key(v, &b, VKey_Up, 0);
        CHECK(c->at == ups[i]);
    }
    for (u32 i = 0; i < 10; i++)
        box_key(v, &b, VKey_Down, 0);
    CHECK(c->at == len);
    /* the ends of a row, where a word was broken too */
    box_go(v, &b, 17, b_false);
    box_key(v, &b, VKey_End, 0);
    CHECK(c->at == 25 && box_row_of(r, n, c->at, c->tail) == 3);
    box_key(v, &b, VKey_Home, S);
    CHECK(c->at == 15 && c->from == 25);
    box_key(v, &b, VKey_End, C);
    CHECK(c->at == len);
    box_key(v, &b, VKey_Home, C | S);
    CHECK(!c->at && c->from == len);
    /* the pointer: between two letters, right of a line, over and under all; held, twice, three times */
    DRAW(10);
    box_press(v, &b, 100 + 11, 200 + 5, 1, b_false);
    CHECK(c->at == 2 && c->drag);
    CHECK(box_drag(v, &b, 100 + 14, 200 + 25) && c->at == 11 && c->from == 2);
    CHECK(box_drag(v, &b, 900, 900) && c->at == len && box_drag(v, &b, -900, -900) && !c->at && c->from == 2);
    box_press(v, &b, 100 + 22, 200 + 5, 2, b_false);
    CHECK_STR(box_picked(&b), "two");
    box_press(v, &b, 100 + 22, 200 + 5, 3, b_false);
    CHECK_STR(box_picked(&b), "one two three");
    box_press(v, &b, 100, 200, 1, b_true); /* with Shift: from where the picking began */
    CHECK(!c->at && !c->from);
    /* two rows in sight: the cursor's is one of them, whatever is done */
    u64 x = 88172645463325252ull;
    u32 const keys[] = { VKey_Left, VKey_Right,     VKey_Up,     VKey_Down, VKey_Home,
                         VKey_End,  VKey_Backspace, VKey_Delete, 'z',       'y' };
    for (u32 i = 0; i < 20000; i++) {
        x ^= x << 13, x ^= x >> 7, x ^= x << 17;
        char const *in[] = { "a", " ", "\n", "\xc3\xa9", "word ", "\xe4\xb8\xad", "longerthanarow", "e\xcc\x81" };
        if (x % 3)
            box_key(v, &b, keys[(x >> 8) % ArrayCount(keys)], (u32)(x >> 20) % 4);
        else
            box_put(v, &b, Str8C(in[(x >> 8) % ArrayCount(in)]), (x >> 30) % 2);
        v->caret.shown = b_false;
        DRAW(2);
        CHECK(v->caret.shown && v->caret.y >= 200 && v->caret.y <= 220);
        CHECK(c->at <= len && c->from <= len && len <= sizeof(text));
        CHECK((c->at == len || (text[c->at] & 0xc0) != 0x80) && (c->from == len || (text[c->from] & 0xc0) != 0x80));
    }
    /* taken back to the first, and on again to the last, it is the same text */
    u8 last[400];
    u32 last_len = len;
    MemCopy(last, text, len);
    while (box_undo(v, &b, b_true)) {
    }
    last_len = len;
    MemCopy(last, text, len);
    u32 back = 0;
    while (box_undo(v, &b, b_false))
        back++;
    while (box_undo(v, &b, b_true))
        back--;
    CHECK(!back && len == last_len && MemMatch(text, last, len));
#undef DRAW
    box_free(c);
    free(c);
}

/* where an entry's words stand in the window, as drawn last; -1: it isn't shown */
static f32 stands_at(View *v, LogNo no) {
    LogRow *r = log_row_of(v, no);
    return r && r->no == no ? v->talk->log.view_y + r->y - v->talk->log.top : -1;
}

/* What is sent is in the log at once, and stays where it is when the session has it: it is one entry, not two. What
 * waits stands at the foot, and what the session says meanwhile over it */
static void test_chat_in_log(void) {
    View *v = placed_view();
    Chat *c = &v->talk->chat;
    Log *l = &v->talk->log;
    Gfx g = measured(1300, 860);
    AgentSession s = { .id = Str8Lit("0123456789ab"),
                       .session = Str8Lit("one"),
                       .name = Str8Lit("called one"),
                       .state = Str8Lit("rests") };
    ArenaTemp t = ScratchGet(0, 0);
    View_SetSessions(v, &s, 1, 0, 1000, 1);
    chat_attach(v, 0);
    for (u32 k = 0; k < 40; k++)
        chat_says_to(v, "one", 0, "said before");
    View_Draw(v, &g, 10);
    View_Text(v, Str8Lit("why?"));
    View_Key(v, VKey_Enter, 0);
    View_Draw(v, &g, 10.1);
    CHECK(c->wait_count == 1 && l->count == 41 && l->rows[40].no == c->waits[0].entry);
    CHECK(!chat_can_back(v, 0) && !l->laid[log_slot(c->waits[0].entry)].note); /* it is on its way: nothing to say */
    f32 at = stands_at(v, c->waits[0].entry), before = stands_at(v, 1 + 39);
    u64 number = c->waits[0].number;
    String8 back =
        Str8F(t.arena, "<channel source=\"lopan\" number=\"%llu\">\nwhy?\n</channel>", (unsigned long long)number);
    s.state = Str8Lit("works"); /* that is heard first */
    s.since = 1001;
    View_SetSessions(v, &s, 1, 0, 1001, 1);
    View_Draw(v, &g, 10.4);
    CHECK(!l->laid[log_slot(c->waits[0].entry)].note);
    for (u32 twice = 0; twice < 2; twice++) {
        View_Message(v, Str8Lit("prompt"), Str8Lit("you"), Str8Lit("one"), 0, Str8(0, 0), back, 10.5);
        View_Draw(v, &g, 10.5);
        CHECK(!c->wait_count && l->count == 41 && l->rows[40].no == l->next - 1);
        CHECK(stands_at(v, l->next - 1) == at && stands_at(v, 40) == before);
        CHECK(log_newest(v)->number == number && log_newest(v)->kind == Log_Prompt);
        CHECK_STR(log_newest(v)->text, "why?");
    }

    /* it works: two wait, a long one opened; what comes stands over them */
    View_Text(v, Str8Lit("first"));
    View_Key(v, VKey_Enter, 0);
    View_Paste(v, Str8Lit("1\n2\n3\n4\n5\n6\n7\n8\n9\n10"));
    View_Key(v, VKey_Enter, 0);
    View_Draw(v, &g, 11);
    CHECK(c->wait_count == 2 && chat_can_back(v, 0) && chat_can_back(v, 1));
    CHECK(l->laid[log_slot(c->waits[0].entry)].note == 1);
    log_fold(v, c->waits[1].entry);
    chat_says_to(v, "one", number, "Because.");
    View_Draw(v, &g, 12);
    CHECK(l->count == 44 && l->rows[42].no == c->waits[0].entry && l->rows[43].no == c->waits[1].entry);
    CHECK(l->laid[log_slot(c->waits[1].entry)].open && !l->laid[log_slot(c->waits[1].entry - 1)].open);

    /* the first is taken: nothing moves, though it waits for nothing now; its line goes when the answer comes */
    log_to_newest(v);
    View_Draw(v, &g, 12.5);
    at = stands_at(v, c->waits[0].entry), before = stands_at(v, c->waits[1].entry);
    s.state = Str8Lit("rests");
    s.since = 1002;
    View_SetSessions(v, &s, 1, 0, 1002, 1);
    View_Draw(v, &g, 13);
    CHECK(c->waits[0].sent && !chat_can_back(v, 0));
    CHECK(stands_at(v, c->waits[0].entry) == at);
    chat_taken(v, c->waits[0].number, Str8Hash(s.session));
    View_Draw(v, &g, 13.1);
    CHECK(c->wait_count == 1 && l->count == 44 && stands_at(v, l->next - 1) == at);
    CHECK(stands_at(v, c->waits[0].entry) == before);
    f32 h = l->laid[log_slot(l->next - 1)].h;
    LogNo first = l->next - 1;
    chat_says_to(v, "one", 0, "Well.");
    View_Draw(v, &g, 14);
    CHECK(l->laid[log_slot(first)].h == h - log_line_h(v));

    /* the one that was opened stays so once it is taken; and one taken back is gone */
    chat_taken(v, c->waits[0].number, Str8Hash(s.session));
    View_Draw(v, &g, 15);
    CHECK(log_open(v, l->next - 1) && l->laid[log_slot(l->next - 1)].open);
    u32 rows = l->count;
    s.state = Str8Lit("works");
    View_SetSessions(v, &s, 1, 0, 1003, 1);
    for (u32 k = 0; k < 30; k++) { /* (their places in the table are used again and again, and never twice) */
        View_Text(v, Str8Lit("no"));
        View_Key(v, VKey_Enter, 0);
        View_Draw(v, &g, 16 + k);
        CHECK(l->count == rows + 1 + Min(k, 2u));
        if (k >= 2) {
            u64 number = c->waits[k % 3].number;
            chat_take_back(v, k % 3, b_false);
            CHECK(c->wait_count == 3); /* its session's program has to say so */
            View_Message(v, Str8Lit("dropped"), Str8Lit("claude"), Str8Lit("one"), number, Str8(0, 0), Str8(0, 0), 16);
        }
    }
    usize live = 0;
    for (u32 k = 0; k < ArrayCount(l->all); k++)
        live += log_bytes(&l->all[k]);
    CHECK(live == l->live);
    ScratchRelease(t);
}

/* how many shapes as large as a session's dot are drawn in just this colour, left in the panels */
static u32 dots_drawn(View *v, Gfx *g, f64 now, Color c) {
    g_picture.count = 0;
    View_Draw(v, g, now);
    u32 n = 0;
    for (u32 i = 0; i < g_picture.count; i++) {
        Drawn *d = &g_picture.all[i];
        n += d->w > 0 && d->w <= 9 && d->h <= 9 && d->x >= v->talk->log.x + 12 && d->x <= v->talk->log.x + 21 &&
             MemMatch(&d->c, &c, sizeof(c));
    }
    return n;
}

/* A session that works: the dot of one that rests, blinking, in the head and in the list, on a dark ground and a light
 * one; the window wakes when the dot changes, and only while one is in sight */
static void test_chat_blinks(void) {
    char const *does[] = { "rests", "works", "asks" };
    for (u32 at = 0; at < 12; at++) {
        View *v = placed_view();
        b32 list = at / 6, works = at % 3 == 1;
        Gfx g = { .w = 1300,
                  .h = 860,
                  .rect = kept_rect,
                  .quad = kept_quad,
                  .text = kept_text,
                  .text_width = even_width,
                  .mono_advance = one_wide,
                  .clip = no_clip,
                  .unclip = no_unclip };
        g.ctx = &g;
        View_SetWindow(v, &(ViewWindow){ .dark = at / 3 % 2, .ui = v->window.ui, .left_pans = v->window.left_pans });
        AgentSession s = { .id = Str8Lit("0123456789ab"),
                           .session = Str8Lit("one"),
                           .name = Str8Lit("called one"),
                           .state = Str8C(does[at % 3]) };
        View_SetSessions(v, &s, 1, 0, 1000, 1);
        if (list)
            v->talk->chat.menu = v->look.follow = b_true;
        else
            chat_attach(v, 0);
        v->talk->chat.typing = b_false;
        View_Draw(v, &g, 20);
        Color green = v->pal.turn;
        u32 on = dots_drawn(v, &g, 30.1, green), off = dots_drawn(v, &g, 30.7, green);
        CHECK((on > 0) == (at % 3 != 2));
        CHECK(works ? off == 0 : off == on);
        CHECK(v->talk->chat.blinks == works);
        f64 next = View_NextChange(v, 30.1);
        CHECK(works ? next > 0.44 && next < 0.46 : next < 0 || next > 0.8);
        v->talk->chat.menu = b_false;
        if (list) { /* out of sight: nothing wakes for it */
            View_Draw(v, &g, 31);
            CHECK(!v->talk->chat.blinks);
        }
    }
}

/* large letters, small windows, many that wait: all under the log stays in its panel */
static void test_chat_foot_room(void) {
    f32 const windows[][2] = { { 1300, 860 }, { 800, 600 }, { 1200, 800 }, { 500, 400 }, { 700, 300 } },
              uis[] = { 1, 1.5f, 2 };
    for (u32 at = 0; at < ArrayCount(windows) * ArrayCount(uis) * 2; at++) {
        f32 const *window = windows[at / 2 % ArrayCount(windows)];
        View *v = placed_view();
        Chat *c = &v->talk->chat;
        Gfx g = { .w = window[0],
                  .h = window[1],
                  .rect = kept_rect,
                  .quad = kept_quad,
                  .text = kept_text,
                  .text_width = even_width,
                  .mono_advance = one_wide,
                  .clip = no_clip,
                  .unclip = no_unclip };
        g.ctx = &g;
        v->window.ui = uis[at / 2 / ArrayCount(windows)];
        AgentSession s = { .id = Str8Lit("0123456789ab"),
                           .session = Str8Lit("one"),
                           .name = Str8Lit("called one"),
                           .state = Str8Lit("works") };
        s.no_tools = at % 2;
        View_SetOtherServer(v, at % 4 == 3);
        View_SetSessions(v, &s, 1, 0, 1000, 1);
        View_SetAsked(v, b_true);
        chat_attach(v, 0);
        if (at % 2) /* with a panel of what is selected, which goes along */
            select_node(v, Idx_Find(v->ix, Str8Lit("m.c")));
        for (u32 n = 0; n <= ArrayCount(c->waits); n++) {
            View_Draw(v, &g, 10 + 5 * n);
            View_Draw(v, &g, 12 + 5 * n);
            f32 top = v->talk->log.y + U(v, 30), end = v->talk->log.y + v->talk->log.h;
            u32 lines = 0;
            for (u32 i = 0; i < v->hot_count; i++) {
                Hot *h = &v->hot[i];
                if (h->kind != Hot_ChatBack && h->kind != Hot_ChatDrop && h->kind != Hot_ChatLine &&
                    h->kind != Hot_ChatReads && h->kind != Hot_ChatAbout)
                    continue;
                CHECK(h->y >= top && h->y + h->h <= end);
                lines += h->kind == Hot_ChatLine;
            }
            ChatFoot f = chat_foot(v, v->talk->log.w, v->talk->log.h - U(v, 30) - LOG_LEAST(v));
            CHECK(lines == 1 && end <= g.h);
            CHECK(v->talk->log.count == n &&
                  v->talk->log.room >= U(v, 46)); /* all that wait are in the log, which scrolls */
            CHECK(chat_reads_said(v) == (c->reads_h > 0 && f.reads));
            CHECK(at % 4 == 1 ? f.tools || g.h < 700 : !f.tools);
            CHECK(f.reads || g.h < 700); /* it has its room, but in a very small window */
            View_Text(v, Str8Lit("one more"));
            View_Key(v, VKey_Enter, 0);
            CHECK(c->wait_count == Min(n + 1, (u32)ArrayCount(c->waits)));
        }
    }
}

/* the texts drawn, one after the other, and whether each was within the window from left to right */
static struct {
    char said[60000];
    usize size;
    b32 beside;
} g_read;
static f32 read_text(void *ctx, FontId font, f32 size, f32 x, f32 y, String8 s, Color c, f32 advance) {
    Gfx *g = ctx;
    f32 w = no_text(ctx, font, size, x, y, s, c, advance);
    g_read.beside |= x < 0 || x + w > g->w + 0.01f;
    if (s.size && y > 0 && y < g->h && g_read.size + s.size + 2 < sizeof(g_read.said)) {
        memcpy(g_read.said + g_read.size, s.str, s.size);
        g_read.size += s.size;
        g_read.said[g_read.size++] = ' ';
        g_read.said[g_read.size] = 0;
    }
    return w;
}

/* the shortcuts can be read whole in a window of any size: what isn't in sight is scrolled to */
static void test_help_fits(void) {
    struct {
        f32 w, h, ui;
        b32 scrolls;
    } const windows[] = { { 1300, 900, 1, b_false }, { 800, 600, 1, b_true },  { 800, 600, 2, b_true },
                          { 1300, 900, 2, b_true },  { 1300, 300, 1, b_true }, { 420, 300, 1.5f, b_true } };
    for (u32 at = 0; at < ArrayCount(windows); at++) {
        View *v = placed_view();
        Gfx g = measured(windows[at].w, windows[at].h);
        g.ctx = &g;
        g.text = read_text;
        v->window.ui = windows[at].ui;
        View_Draw(v, &g, 10);
        View_Text(v, Str8Lit("?"));
        v->g = &g;
        v->W = g.w;
        v->H = g.h;
        Scrolled *rows = &v->help_rows;
        g_read.size = 0;
        g_read.beside = b_false;
        draw_help(v);
        CHECK((rows->over > 0) == windows[at].scrolls);
        for (u32 page = 0; page < 100 && rows->at < rows->over; page++) {
            View_Key(v, VKey_PageDown, 0);
            draw_help(v);
        }
        CHECK(v->help && rows->at == rows->over && !g_read.beside);
        u32 shown[ArrayCount(help_lines) / 2], n = help_shown(v, shown), missing = 0;
        for (u32 i = 0; i < n; i++)
            missing +=
                !strstr(g_read.said, help_lines[shown[i] * 2]) || !strstr(g_read.said, help_lines[shown[i] * 2 + 1]);
        CHECK(n > 20 && missing == 0);

        /* the keys that scroll do only that, where there is something to scroll; the others close it */
        if (windows[at].scrolls) {
            View_Key(v, VKey_PageDown, 0);
            CHECK(v->help && rows->at == rows->over);
            View_Key(v, VKey_Home, 0);
            CHECK(v->help && rows->at == 0);
            View_Key(v, VKey_Down, 0);
            CHECK(rows->at > 0);
            View_Key(v, VKey_Up, 0);
            CHECK(rows->at == 0);

            /* the wheel, wherever it is turned, and fingers; the map stays */
            f64 s = v->s;
            View_Wheel(v, 2, 2, -1, 0, 11);
            CHECK(rows->at > 0 && v->s == s && v->zoom_to == 0);
            View_Wheel(v, 2, 2, 1, 0, 12);
            CHECK(rows->at == 0 && View_WheelFinger(v, 2, 2, -5) && rows->at == 5);

            /* the bar: taken at its handle nothing jumps, and it goes with the pointer */
            draw_help(v);
            Hot bar = { 0 };
            for (u32 i = 0; i < v->hot_count; i++)
                if (v->hot[i].kind == Hot_HelpBar)
                    bar = v->hot[i];
            f32 bx = bar.x + bar.w / 2;
            CHECK(bar.w > 0);
            View_MouseDown(v, VButton_Left, bx, bar.y + rows->bar_h / 2, 1, 0);
            CHECK(v->help && fabsf(rows->at - 5) < 0.1f);
            View_MouseMove(v, bx, g.h);
            CHECK(rows->at == rows->over);
            View_MouseUp(v, VButton_Left, bx, g.h);
            View_MouseMove(v, bx, 0);
            CHECK(v->help && rows->at == rows->over);
            View_MouseDown(v, VButton_Left, bar.x - 60, bar.y + 20, 1, 0);
            CHECK(!v->help);
        } else {
            View_Key(v, VKey_PageDown, 0);
            CHECK(!v->help);
        }
        View_Text(v, Str8Lit("?"));
        CHECK(v->help && rows->at == 0);
        draw_help(v);
        View_Key(v, VKey_Escape, 0);
        CHECK(!v->help);
        v->g = 0;
    }
}

/* fingers and a wheel are told apart by the steps around one that could be of either */
static void test_wheel_kind(void) {
    WheelKind k = { 0 };
    f64 t = 1;
    for (u32 i = 0; i < 40; i++) /* a wheel: notches, and eighths of one */
        CHECK(!View_WheelIsPad(&k, 1, 0, i % 2 ? 1 : -0.125f, t += 0.1));
    CHECK(View_WheelIsPad(&k, 1, 0, 0.3f, t += 1));
    f32 const steps[] = { 0.5f, 1, 0.25f, 0.125f, -0.5f, 2 }; /* of 5 points, 10, ... in the middle of it */
    for (u32 i = 0; i < ArrayCount(steps); i++)
        CHECK(View_WheelIsPad(&k, 1, 0, steps[i], t += 0.012));
    CHECK(View_WheelIsPad(&k, 1, 0, 0.5f, t += 5)); /* fingers again, though it begins with such a step */
    CHECK(View_WheelIsPad(&k, 1, 0.3f, 1, t += 5)); /* a little sideways: fingers */
    CHECK(!View_WheelIsPad(&k, 1, 0, 1, t += 5));   /* a notch after a pause: a wheel, and it stays one */
    CHECK(!View_WheelIsPad(&k, 1, 0, 1, t += 0.05));
    CHECK(View_WheelIsPad(&k, 1, 0, 0.7f, t += 5));
    CHECK(!View_WheelIsPad(&k, 2, 0, 0.5f, t += 0.1)); /* another device */
    CHECK(View_WheelIsPad(&k, 1, 0, 0.7f, t += 5));
    u32 n = 0;
    while (n < 100 && View_WheelIsPad(&k, 1, 0, 0.125f, t += 0.05))
        n++;
    CHECK(n > 8 && n < 20); /* a wheel in eighths after fingers: found out */
}

/* a No is for all that was written before it: what still waits gives no leave any more, whatever comes after */
static void test_chat_reads_ended(void) {
    AgentSession s[2] = { { .id = Str8Lit("0123456789ab"), .session = Str8Lit("one"), .state = Str8Lit("works") },
                          { .id = Str8Lit("ba9876543210"), .session = Str8Lit("two"), .state = Str8Lit("works") } };
    for (u32 how = 0; how < 6; how++) {
        View *v = held_view();
        View_SetAsked(v, b_true);
        s[1].session = Str8Lit("two");
        View_SetSessions(v, s, 2, 0, 1000, 1);
        for (u32 k = 0; k < 2; k++) { /* one waits for each */
            v->now += 10;
            chat_attach(v, k);
            chat_reads_shown(v);
            v->now += 2;
            View_Text(v, Str8Lit("read it"));
            View_Key(v, VKey_Enter, 0);
        }
        ChatMsg *m = v->talk->chat.waits;
        CHECK(v->talk->chat.wait_count == 2 && m[0].reads && m[1].reads);
        CHECK(reader_asks(v, 8, Str8Lit("claude"), Str8Lit("two"), Str8(0, 0), Str8(0, 0)));
        while (View_NextCommand(v).kind != VCmd_None)
            ;
        Hot sign = { .kind = Hot_ReaderSign }, no = { .kind = Hot_ReaderAnswer, .arg = Read_No };
        Hot leave = { .kind = Hot_ChatReads };
        if (how == 0 || how == 3) { /* No, on the line; also when it was cleared while the line stood */
            if (how == 3) {
                s[1].session = Str8Lit("cleared");
                View_SetSessions(v, s, 2, 0, 1001, 1);
            }
            v->reader_line = 1;
            v->reader_of = v->no;
            v->reader_word = 8;
            v->reader_since = v->now - 2;
            CHECK(reader_press(v, &no));
        } else if (how == 1) { /* it read, and is stopped */
            CHECK(View_ReaderGiven(v, 8) && reader_press(v, &sign));
        } else if (how == 2) { /* the leave taken out, and put in again: for the next message */
            CHECK(reader_press(v, &leave) && reader_press(v, &leave) && View_ChatMayRead(v) == ChatRead_May);
        } else if (how == 4) { /* another map: for nobody */
            View_ReadersGone(v);
            CHECK(!m[0].reads && !m[1].reads && !chat_reads_said(v));
            continue;
        } else { /* another's No */
            CHECK(reader_asks(v, 9, Str8Lit("claude"), Str8Lit("three"), Str8(0, 0), Str8(0, 0)));
            v->readers[1].may = Read_Yes;
            sign.arg = 1;
            CHECK(reader_press(v, &sign) && m[0].reads && m[1].reads);
            continue;
        }
        CHECK(m[0].reads && !m[1].reads);
        ViewCmd c = View_NextCommand(v);
        CHECK(c.kind == VCmd_NoRead && c.number == Str8Hash(Str8Lit("two")));
        /* sent once more, it gives nothing either */
        Hot all_the_same = { .kind = Hot_ChatNow, .arg = 1 };
        chat_click(v, &all_the_same);
        while ((c = View_NextCommand(v)).kind != VCmd_Write && c.kind != VCmd_None)
            ;
        CHECK(c.kind == VCmd_Write && !c.may_read);
        s[1].state = Str8Lit("works");
    }

    /* "may not" stands, and the session is cleared: "may" has to stand for its second, too */
    View *v = held_view();
    View_SetAsked(v, b_true);
    s[1].session = Str8Lit("two");
    View_SetSessions(v, s, 2, 0, 1000, 1);
    chat_attach(v, 1);
    CHECK(reader_asks(v, 8, Str8Lit("claude"), Str8Lit("two"), Str8(0, 0), Str8(0, 0)));
    v->readers[0].may = Read_No;
    chat_reads_shown(v);
    v->now += 10;
    chat_reads_shown(v);
    s[1].session = Str8Lit("cleared");
    View_SetSessions(v, s, 2, 0, 1001, 1);
    CHECK(View_ChatMayRead(v) == ChatRead_May && !chat_reads_said(v));
    chat_reads_shown(v);
    CHECK(!chat_reads_said(v));
    v->now += 1.1;
    chat_reads_shown(v);
    CHECK(chat_reads_said(v));

    /* the same when the No goes because the program it was said to has ended */
    CHECK(reader_asks(v, 9, Str8Lit("claude"), Str8Lit("cleared"), Str8(0, 0), Str8(0, 0)));
    v->readers[1].may = Read_No;
    chat_reads_shown(v);
    v->now += 10;
    View_ReaderGone(v, 9);
    chat_reads_shown(v);
    CHECK(View_ChatMayRead(v) == ChatRead_May && !chat_reads_said(v));
}

/* a place shown is in the log under its session's name; and what another moved the map to isn't hidden */
static void test_show_signed(void) {
    View *v = held_view();
    AgentSession s = { .id = Str8Lit("0123456789ab"), .session = Str8Lit("two"), .name = Str8Lit("second") };
    View_SetSessions(v, &s, 1, 0, 1000, 1);
    CHECK(View_Show(v, Str8Lit("m.c#a"), Str8Lit("claude"), Str8Lit("one"), 1));
    CHECK(log_newest(v)->session == Str8Hash(Str8Lit("one")));
    chat_attach(v, 0);
    CHECK(View_Show(v, Str8Lit("m.c#a"), Str8Lit("claude"), Str8Lit("one"), 2) && !chat_hides(v, log_newest(v)));
    CHECK_STR(chat_says(v, log_newest(v)), "claude");
    CHECK(View_Show(v, Str8Lit("m.c#a"), Str8Lit("claude"), Str8Lit("two"), 3));
    CHECK_STR(chat_says(v, log_newest(v)), "second");
}

/* the whole map lies beside the log, not under it: from the start, and when the log comes to a map nobody has moved */
static void test_fit_beside_log(void) {
    Gfx g = { .w = 1300,
              .h = 800,
              .rect = kept_rect,
              .quad = kept_quad,
              .text = kept_text,
              .text_width = even_width,
              .mono_advance = one_wide,
              .clip = no_clip,
              .unclip = no_unclip };
    g.ctx = &g;
    for (u32 k = 0; k < 3; k++) { /* there at the start; coming later; coming to a map that was moved */
        View *v = placed_view();
        AgentSession s = { .id = Str8Lit("0123456789ab"), .session = Str8Lit("one"), .name = Str8Lit("first") };
        View_SetSessions(v, &s, 1, 0, 1000, 1);
        if (!k)
            chat_attach(v, 0);
        View_Draw(v, &g, 10);
        f64 whole = v->ox;
        if (k) {
            if (k == 2) {
                View_PanBy(v, 30, 0);
                whole = v->ox;
            }
            chat_attach(v, 0);
            for (u32 i = 0; i < 100; i++)
                View_Draw(v, &g, 20 + i / 60.0);
        }
        Box64 b = v->box[v->ix->root];
        f64 left = b.x * v->s + v->ox;
        if (k == 2) {
            CHECK(v->ox == whole);
            continue;
        }
        CHECK(left >= v->talk->log.x + v->talk->log.w && left + b.w * v->s <= g.w && camera_as_fitted(v));
        chat_attach(v, NONE); /* none: the map has the room again */
        for (u32 i = 0; i < 100; i++)
            View_Draw(v, &g, 30 + i / 60.0);
        CHECK(!k || fabs(v->ox - whole) < 1e-6);
    }
}

/* the sentence counts only while all of it is there to be read, in any width, and a click on it is on nothing else */
static void test_chat_reads_drawn(void) {
    View *v = placed_view();
    Gfx g = { .w = 900,
              .h = 700,
              .rect = kept_rect,
              .quad = kept_quad,
              .text = kept_text,
              .text_width = even_width,
              .mono_advance = one_wide,
              .clip = no_clip,
              .unclip = no_unclip };
    g.ctx = &g;
    AgentSession s = { .id = Str8Lit("0123456789ab"),
                       .session = Str8Lit("one"),
                       .name = Str8Lit("a session with quite a long name, so that it has to be cut somewhere in it"),
                       .state = Str8Lit("works") };
    Chat *c = &v->talk->chat;
    View_SetSessions(v, &s, 1, 0, 1000, 1);
    View_SetAsked(v, b_true);
    v->look.follow = b_true;
    View_Draw(v, &g, 10);
    CHECK(!c->reads_h && !c->reads_of); /* nobody is written to */
    chat_attach(v, 0);
    f32 widths[] = { 1400, 900, 500, 320 };
    for (u32 i = 0; i < ArrayCount(widths); i++) {
        g.w = widths[i];
        View_Draw(v, &g, 20 + 10 * i);
        CHECK(c->reads_h > 0 && c->reads_of && c->reads_x >= 0 && c->reads_x + c->reads_w <= g.w);
        View_Draw(v, &g, 22 + 10 * i);
        CHECK(chat_reads_said(v));
        Hot *h = hot_at(v, c->reads_x + c->reads_w / 2, c->reads_y + c->reads_h / 2);
        CHECK(h && h->kind == Hot_ChatReads);
    }
    g.w = 900;
    View_Draw(v, &g, 70);

    /* something over it, the log folded, the panels away: and it has to stand anew afterwards */
    for (u32 k = 0; k < 4; k++) {
        b32 *what[] = { &v->talk->log.folded, &v->look.panels_hidden, &v->settings_open, &c->menu };
        f64 now = 80 + 10 * k;
        *what[k] = b_true;
        View_Draw(v, &g, now);
        View_Draw(v, &g, now + 2);
        b32 over = b_false;
        for (u32 i = c->reads_hot; c->reads_h > 0 && i < v->hot_count; i++) {
            Hot *h = &v->hot[i];
            over |= h->kind != Hot_ChatReads && h->x < c->reads_x + c->reads_w && c->reads_x < h->x + h->w &&
                    h->y < c->reads_y + c->reads_h && c->reads_y < h->y + h->h;
        }
        CHECK(chat_reads_said(v) == (c->reads_h > 0 && !over));
        CHECK(k > 1 || !chat_reads_said(v));
        *what[k] = b_false;
        View_Draw(v, &g, now + 3);
        CHECK(k > 1 || !chat_reads_said(v));
        View_Draw(v, &g, now + 5);
        CHECK(chat_reads_said(v));
    }
    hot_add(v, c->reads_x + c->reads_w - 1, c->reads_y, 50, 50, Hot_Panel, 0); /* its last letter covered */
    chat_reads_look(v);
    CHECK(!chat_reads_said(v));
    View_Draw(v, &g, 130);
    View_Draw(v, &g, 132);

    /* out by a click, in again by another in the same spot, as nothing moves */
    Hot click = { .kind = Hot_ChatReads };
    f32 was_y = c->reads_y, was_h = c->reads_h;
    CHECK(reader_press(v, &click));
    View_Draw(v, &g, 134);
    CHECK(c->reads_y == was_y && c->reads_h == was_h);
    CHECK(c->reads_h > 0 && View_ChatMayRead(v) == ChatRead_MayNot && !chat_reads_said(v));
    CHECK(reader_press(v, &click) && View_ChatMayRead(v) == ChatRead_May);
    CHECK(reader_asks(v, 8, Str8Lit("claude"), Str8Lit("one"), Str8(0, 0), Str8(0, 0)));
    v->readers[0].may = Read_No;
    View_Draw(v, &g, 300); /* (its sign has long gone) */
    f32 x = c->reads_x + c->reads_w / 2, y = c->reads_y + c->reads_h / 2;
    Hot *h = hot_at(v, x, y);
    CHECK(h && h->kind == Hot_ChatReads && reader_press(v, h));

    /* the question is up again, and that click has given nothing: no message does, nor another click there */
    CHECK(reader_asked(map_said(v, v->no)) && View_ChatMayRead(v) == ChatRead_MayNot && !View_ReaderGiven(v, 8));
    View_Draw(v, &g, 302);
    View_Draw(v, &g, 304);
    h = hot_at(v, x, y);
    CHECK(c->reads_h > 0 && (!h || h->kind != Hot_ChatReads) && !chat_reads_said(v));
    CHECK(reader_press(v, &click) && View_ChatMayRead(v) == ChatRead_MayNot);
    Hot no = { .kind = Hot_ReaderAnswer, .arg = Read_No }, allow = { .kind = Hot_ReaderAnswer, .arg = Read_Yes };
    CHECK(reader_press(v, &no) && View_ReaderMay(v, 8) == Read_No && reader_press(v, &click));
    View_Draw(v, &g, 306);
    View_Draw(v, &g, 308);
    CHECK(reader_press(v, &allow) && View_ReaderMay(v, 8) == Read_Yes && View_ChatMayRead(v) == ChatRead_Nothing);
}

static void test_reader_after(void) {
    View *v = View_Make();
    Gfx g = { .mono_advance = one_wide };
    v->g = &g;
    v->W = 1300;
    v->H = 860;
    EditorText *tx = &v->editor.text;

    /* a page without tabs: its keys are lines' numbers, and say nothing; what a cell changes does */
    char const *rows[][2] = { { "1", "a=1" }, { "2", "b=2" }, { "3", "c=3" } };
    char const *above[][2] = { { "1", "z=0" }, { "2", "a=1" }, { "3", "b=2" }, { "4", "c=3" } };
    char const *gone[][2] = { { "1", "a=1" }, { "2", "c=3" } };
    char const *changed[][2] = { { "1", "a=1" }, { "2", "b=9" }, { "3", "c=3" } };
    CHECK(AFTER(rows, 2, rows) == 2);
    CHECK(AFTER(rows, 2, above) == 3);
    CHECK(AFTER(rows, 2, gone) == -2);
    CHECK(AFTER(rows, 2, changed) == -2);
    /* the reader changed it: its undo names the id it has since. That says nothing of another cell */
    View_Wrote(v, Str8Lit("write\tb=2\t\t9"), Str8Lit("write\tb=9\t\t2"));
    CHECK(AFTER(rows, 2, changed) == 2);
    CHECK(AFTER(rows, 2, gone) == -2);
    CHECK(AFTER(rows, 1, gone) == 1);
    View_Wrote(v, Str8Lit("move\tx\t\ty"), Str8Lit("move\ty\t\tx")); /* no write: nothing learnt, nothing lost */
    CHECK(AFTER(rows, 2, changed) == 2);

    /* a tab: a key is the cell's own, whatever its value */
    MemCopy(v->editor.tab.name, "t", 1);
    v->editor.tab.name_len = 1;
    char const *keyed[][2] = { { "a", "a=1" }, { "b", "b=2" }, { "c", "c=3" } };
    char const *other[][2] = { { "c", "c=3" }, { "b", "b=9" }, { "a", "a=1" } };
    char const *less[][2] = { { "a", "a=1" }, { "c", "c=3" } };
    CHECK(AFTER(keyed, 2, other) == 2);
    CHECK(AFTER(keyed, 3, other) == 1);
    CHECK(AFTER(keyed, 2, less) == -2);
    /* one key for all cells of a row, and a column less or its value changed */
    char const *row[][2] = { { "r", "r.x=1" }, { "r", "r.y=2" }, { "r", "r.z=3" } };
    char const *column[][2] = { { "r", "r.x=1" }, { "r", "r.z=3" } };
    char const *value[][2] = { { "r", "r.x=1" }, { "r", "r.y=9" }, { "r", "r.z=3" } };
    CHECK(AFTER(row, 3, column) == 2);
    CHECK(AFTER(row, 2, column) < 0);
    CHECK(AFTER(row, 2, value) == -2); /* y changed, or it went and another column came */
    /* cells without a key, in another order */
    char const *bare[][2] = { { "", "a" }, { "", "b" }, { "", "c" } };
    char const *turned[][2] = { { "", "c" }, { "", "b" }, { "", "a" } };
    CHECK(AFTER(bare, 1, turned) == 3);

    /* at the end of what grows the reader stays at the end, but that is another cell */
    v->editor.tab.end = b_true;
    char const *more[][2] = { { "a", "a=1" }, { "b", "b=2" }, { "c", "c=3" }, { "d", "d=4" } };
    CHECK(AFTER(keyed, 3, keyed) == 3);
    CHECK(AFTER(keyed, 3, more) == -4);
}

static void test_log_moves_on(void) {
    log_moves_on(2, 3, b_true, 3);  /* followed to the page that is new */
    log_moves_on(2, 3, b_false, 2); /* the reader is not at the end: left there */
    log_moves_on(3, 2, b_true, 2);  /* fewer pages than there were */
}

static void test_held_lists(void) {
    u32 looked_at = 0;
    for (u32 k = 0; k < ArrayCount(held); k++) {
        Held *h = &held[k];
        if (h->kind != Held_Count && h->kind != Held_Place)
            continue;
        View *v = held_view();
        u32 *field = (u32 *)((u8 *)v + h->at);
        CHECK(View_HeldSet(v, Str8C(h->name), Str8Lit("1")) && *field == 1);
        View_SetIndex(v, 0, held_index(b_true), 2);
        if (*field != (h->kind == Held_Count ? 0 : NONE))
            fprintf(stderr, "%s holds %u of the index before\n", h->name, *field);
        CHECK(*field == (h->kind == Held_Count ? 0 : NONE));
        View_Clear(v);
        looked_at++;
    }
    CHECK(looked_at >= 15);
}

/* what goes with a thing that is let go, and stays while the thing is there */
static void test_held_let_go(void) {
    for (b32 there = b_false; there <= b_true; there++) {
        View *v = held_view();
        v->searching = b_true;
        v->prompt = Prompt_Rename;
        CHECK(View_HeldSet(v, Str8Lit("prompt_node"), Str8Lit("m.c#b")));
        View_SetIndex(v, 0, held_index(there), 2);
        CHECK(v->searching == there); /* the box at the top */
        View_Clear(v);

        v = held_view();
        v->menu_open = b_true;
        CHECK(View_HeldSet(v, Str8Lit("menu_node"), Str8Lit("m.c#b")));
        View_SetIndex(v, 0, held_index(there), 2);
        CHECK(v->menu_open == there);
        View_Clear(v);

        v = held_view();
        v->tsel_drag = b_true;
        CHECK(View_HeldSet(v, Str8Lit("tsel_node"), Str8Lit("m.c#b")));
        View_SetIndex(v, 0, held_index(there), 2);
        CHECK(v->tsel_drag == there); /* text being picked out of it */
        View_Clear(v);
    }
}

/* a place on another machine, or one here */
static void test_place_said(Arena *arena) {
    CHECK_STR(Proj_PlaceSaid(arena, Str8Lit("/home/me/src/proj"), b_true), "/home/me/src/proj");
    CHECK_STR(Proj_PlaceSaid(arena, Str8Lit("/home/me/src/proj"), b_false), "proj");
    CHECK_STR(Proj_PlaceSaid(arena, Str8Lit("box:/src/proj"), b_true), "box:/src/proj");
    CHECK_STR(Proj_PlaceSaid(arena, Str8Lit("--with=/opt/bin/mapper\t./program\t-v\tfile"), b_true),
              "./program (mapper)");
    CHECK_STR(Proj_PlaceSaid(arena, Str8Lit("--with=lopan-database\tdata/shop.db"), b_false),
              "shop.db (lopan-database)");
    CHECK_STR(Proj_PlaceSaid(arena, Str8Lit("--with=/opt/bin/monitor\t/"), b_false), "/ (monitor)");
}

static void test_place_is_remote(void) {
    String8 host;
    CHECK(Proj_PlaceIsRemote(Str8Lit("box:/x"), 0, &host, 0) && Str8Match(host, Str8Lit("box")));
    CHECK(!Proj_PlaceIsRemote(Str8Lit("C:/x"), 0, &host, 0));
    CHECK(!Proj_PlaceIsRemote(Str8Lit("/x:y"), 0, &host, 0));
    Settings_Set("remote.b", Str8Lit("ssh somewhere"));
    CHECK(Proj_PlaceIsRemote(Str8Lit("b:/x"), 0, &host, 0) && Str8Match(host, Str8Lit("b")));
    CHECK(!Proj_PlaceIsRemote(Str8Lit("C:/x"), 0, &host, 0));
    Settings_Set("remote.b", Str8(0, 0));
}

/* ---- the 3D view: which block is drawn over which ---- */

/* what the eye at (ex, ey), below them all, sees of two boxes apart from each other: -1 `a` hides some of `b`,
 * 1 `b` of `a`, 0 neither. By the angles they are seen under, and not by how tilt_order goes about it */
static int hides(Box64 a, Box64 b, f64 ex, f64 ey) {
    f64 lo[2] = { 1e9, 1e9 }, hi[2] = { -1e9, -1e9 };
    Box64 both[2] = { a, b };
    for (int k = 0; k < 2; k++) {
        for (int c = 0; c < 4; c++) {
            f64 x = both[k].x + (c & 1 ? both[k].w : 0) - ex, y = ey - both[k].y - (c & 2 ? both[k].h : 0);
            lo[k] = Min(lo[k], x / y);
            hi[k] = Max(hi[k], x / y);
        }
    }
    if (hi[0] <= lo[1] + 1e-9 || hi[1] <= lo[0] + 1e-9)
        return 0;
    if (a.y >= b.y + b.h)
        return -1;
    if (b.y >= a.y + a.h)
        return 1;
    f64 from_a = fabs(a.x + a.w / 2 - ex), from_b = fabs(b.x + b.w / 2 - ex);
    /* apart in width, on one side of the eye, or one of them before it */
    if (a.x < ex && a.x + a.w > ex)
        return -1;
    if (b.x < ex && b.x + b.w > ex)
        return 1;
    return from_a < from_b ? -1 : 1;
}

/* how many pairs are drawn the wrong way round */
static u32 wrongly_drawn(Box64 const *boxes, u32 count, f64 ex) {
    static u32 order[4096];
    f64 foot = 0;
    for (u32 i = 0; i < count; i++) {
        foot = Max(foot, boxes[i].y + boxes[i].h);
        order[i] = NONE;
    }
    tilt_order(boxes, count, ex, order);
    u32 wrong = 0;
    for (u32 i = 0; i < count; i++) {
        if (order[i] >= count)
            return NONE; /* one is missing */
        for (u32 k = i + 1; k < count; k++)
            wrong += hides(boxes[order[i]], boxes[order[k]], ex, foot + 50) < 0;
    }
    return wrong;
}

static void test_tilt_order(void) {
    /* a row, their lower edges one: the nearer to the middle, the nearer to the eye, on both sides of it */
    Box64 row[5] = { { 0, 5, 10, 10 }, { 12, 0, 10, 15 }, { 24, 8, 10, 7 }, { 36, 0, 10, 15 }, { 48, 3, 10, 12 } };
    CHECK(wrongly_drawn(row, 5, 29) == 0);
    CHECK(wrongly_drawn(row, 5, -20) == 0);
    CHECK(wrongly_drawn(row, 5, 90) == 0);
    /* a tall one beside two short ones, nearer to the middle and further from it, its edge above and below theirs */
    Box64 tall[3] = { { 20, 0, 10, 30 }, { 32, 2, 10, 12 }, { 32, 16, 10, 12 } };
    CHECK(wrongly_drawn(tall, 3, 0) == 0);
    CHECK(wrongly_drawn(tall, 3, 60) == 0);
    tall[0].h = 26;
    CHECK(wrongly_drawn(tall, 3, 0) == 0);
    CHECK(wrongly_drawn(tall, 3, 60) == 0);
    /* touching, their edges a last bit over each other: a row without gaps, of thirds */
    Box64 close[9];
    for (u32 i = 0; i < 9; i++)
        close[i] = (Box64){ i * (1.0 / 3) + 0.1, i % 2 * 0.2, 1.0 / 3, 1 + i % 3 * 0.1 };
    static u32 order[9];
    tilt_order(close, 9, -5, order);
    for (u32 i = 0; i + 1 < 9; i++)
        CHECK(order[i] == 8 - i); /* the eye is left of them all: the rightmost first */
    /* and any: each pair looked at */
    static Box64 boxes[400];
    u64 seed = 7;
#define ROLL(n) (((seed = seed * 6364136223846793005ull + 1442695040888963407ull) >> 33) % (u64)(n))
    u32 bad = 0;
    for (u32 round = 0; round < 300; round++) {
        u32 count = 0, want = 2 + (u32)ROLL(60);
        for (u32 tries = 0; tries < 2000 && count < want; tries++) {
            Box64 b = { (f64)ROLL(300), (f64)ROLL(300), 1 + (f64)(ROLL(4) ? ROLL(40) : ROLL(200)),
                        1 + (f64)(ROLL(4) ? ROLL(40) : ROLL(200)) };
            b32 free = b_true;
            for (u32 k = 0; k < count && free; k++)
                free = b.x >= boxes[k].x + boxes[k].w || boxes[k].x >= b.x + b.w || b.y >= boxes[k].y + boxes[k].h ||
                       boxes[k].y >= b.y + b.h;
            if (free)
                boxes[count++] = b;
        }
        bad += wrongly_drawn(boxes, count, (f64)ROLL(400) - 50) != 0;
    }
#undef ROLL
    CHECK(bad == 0);
}

/* ---- the kinds of change are told apart without their colours (src/view_change.c) ----
 * What is drawn for each kind, shapes alone, is noted down: no two may be the same, on a box with room for a sign, on
 * one without, and in the legend. Written and plain are one thing to the reader, and one colour. */
static f32 g_shape[4096];
static u32 g_shapes;
static Color g_ground; /* the ground's colour: a shape in it is a hole in what is under it */
static void note_rect(void *ctx, f32 x, f32 y, f32 w, f32 h, Color c) {
    (void)ctx;
    b32 hole = c.r == g_ground.r && c.g == g_ground.g && c.b == g_ground.b;
    f32 all[6] = { x, y, w, h, c.a, (f32)hole }; /* how strong counts, which colour doesn't */
    for (u32 k = 0; k < 6 && g_shapes < ArrayCount(g_shape); k++)
        g_shape[g_shapes++] = all[k];
}
static void note_quad(void *ctx, f32 const *xy, Color c) {
    (void)ctx, (void)c;
    for (u32 k = 0; k < 8 && g_shapes < ArrayCount(g_shape); k++)
        g_shape[g_shapes++] = xy[k];
}

static void test_change_signs(void) {
    View *v = View_Make();
    Gfx g = { .rect = note_rect, .quad = note_quad };
    v->g = &g;
    v->vx1 = v->vy1 = 1000;
    v->pal = palette(b_false);
    g_ground = v->pal.panel;
    static f32 const box[4][2] = { { 200, 90 }, { 60, 16 }, { 14, 7 }, { 8, 4 } }; /* near, low, small, smaller */
    for (u32 b = 0; b < 5; b++) {
        static f32 was[Change_Count][ArrayCount(g_shape)];
        u32 count[Change_Count], same = 0;
        for (u32 k = 0; k < Change_Count; k++) {
            g_shapes = 0;
            if (b == 4)
                draw_change_sign(v, k, 10, 10, 14, v->pal.panel);
            else
                draw_change(v, k, 100, 100, box[b][0], box[b][1], 0, 1, v->pal.change[k]);
            count[k] = g_shapes;
            CHECK(g_shapes > 0 && g_shapes < ArrayCount(g_shape));
            memcpy(was[k], g_shape, sizeof(g_shape));
        }
        for (u32 k = 0; k < Change_Count; k++)
            for (u32 o = k + 1; o < Change_Count; o++)
                if (!(k == Change_Plain && o == Change_Written))
                    same += count[k] == count[o] && memcmp(was[k], was[o], count[k] * sizeof(f32)) == 0;
        CHECK(same == 0);
    }
    /* a dashed frame far larger than the window costs what is seen of it */
    g_shapes = 0;
    draw_dashed_frame(v, -4e6f, 100, 8e6f, 5000, 3, v->pal.removed);
    CHECK(g_shapes > 0 && g_shapes < ArrayCount(g_shape));
    v->g = 0;
}

/* ---- the map as a ring (src/lopan_ring.c, src/view_ring.c) ---- */

static u64 g_ring_seed;
static u32 ring_roll(u32 n) {
    g_ring_seed = g_ring_seed * 6364136223846793005ull + 1442695040888963407ull;
    return (u32)((g_ring_seed >> 33) % n);
}

/* a node's children side by side in its box, now across and now down, as large as chance has it */
static void ring_boxes(Index *ix, u32 at, b32 across) {
    Node *n = &ix->nodes[at];
    f64 done = 0;
    for (u32 c = n->first_child, k = 0; c != NODE_NONE; c = ix->nodes[c].next_sibling, k++) {
        f64 left = 1 - done, part = k + 1 == n->child_count ? left : left * (0.05 + ring_roll(80) / 100.0);
        Node *child = &ix->nodes[c];
        child->x = n->x + (across ? n->w * done : 0);
        child->y = n->y + (across ? 0 : n->h * done);
        child->w = across ? n->w * part : n->w;
        child->h = across ? n->h : n->h * part;
        done += part;
        ring_boxes(ix, c, !across);
    }
}

/* any tree: of directories and files, or of things that are neither */
static Index *ring_tree(u32 nodes, b32 of_files, u32 deep) {
    static char const *const others[] = { "thing", "table", "text", "group", "pod" };
    Index *ix = Idx_Make();
    ArenaTemp t = ScratchGet(0, 0);
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("all"), Str8(0, 0), 0, 0);
    char const **kinds = PushArray(t.arena, char const *, nodes + 1);
    kinds[0] = "dir";
    for (u32 i = 1; i <= nodes; i++) {
        /* `deep` of 100 hang on the one before: a long chain */
        u32 up = ring_roll(100) < deep ? i - 1 : ring_roll(i);
        b32 in_dir = !strcmp(kinds[up], "dir");
        kinds[i] = !of_files ? others[ring_roll(5)] : !in_dir ? "fn" : ring_roll(3) ? "file" : "dir";
        String8 parent = up ? Str8F(t.arena, "n%u", up) : Str8Lit(".");
        String8 name = ring_roll(9) ? Str8F(t.arena, "name%u", i) : Str8(0, 0);
        Idx_AddNode(ix, Str8F(t.arena, "n%u", i), parent, Str8C(kinds[i]), name, Str8(0, 0), 0, 0);
    }
    for (u32 i = 0; i < nodes; i++)
        Idx_AddEdge(ix, Str8Lit("call"), Str8F(t.arena, "n%u", 1 + ring_roll(nodes)),
                    Str8F(t.arena, "n%u", 1 + ring_roll(nodes)), 1 + ring_roll(5), Str8Lit("name"));
    Idx_Link(ix);
    ScratchRelease(t);
    Node *root = &ix->nodes[ix->root];
    root->w = 1000;
    root->h = 700;
    ring_boxes(ix, ix->root, b_true);
    return ix;
}

/* each piece in the turn of what it is in, none over the next, in the band that is its own */
static void test_ring_laid(Arena *arena) {
    g_ring_seed = 11;
    for (u32 round = 0; round < 200; round++) {
        ArenaTemp t = ArenaTempBegin(arena);
        Index *ix = ring_tree(round % 50 ? 1 + ring_roll(150) : round / 50, round & 1, round % 7 == 0 ? 95 : 20);
        Ring ring = Ring_Lay(arena, ix);
        u32 bad = 0;
        CHECK(ring.count == ix->node_count);
        for (u32 i = 0; i < ix->node_count; i++) {
            RingPiece *p = &ring.pieces[i];
            Node *n = &ix->nodes[i];
            if (n->parent == NODE_NONE)
                continue;
            RingPiece *up = &ring.pieces[n->parent];
            f64 hair = 1e-9;
            bad += !(p->a0 >= up->a0 - hair && p->a1 <= up->a1 + hair && p->a1 >= p->a0); /* (not a number: bad, too) */
            bad += !(p->r1 > p->r0 || p->blank || n->w * n->h <= 0) || p->tall < p->r1;
            if (p->part == Ring_Band)
                bad += up->part > Ring_Band || p->r0 < RING_BANDS || p->r1 > RING_FILES + 0.01f || p->a1 <= p->a0;
            else if (p->part == Ring_File)
                bad += up->part > Ring_Band || p->r0 != RING_FILES || p->a1 <= p->a0;
            else
                bad += p->part != Ring_Bar || up->part < Ring_File || p->r0 != RING_BARS || p->r1 > RING_TIPS;
            bad += p->part == Ring_Bar && up->part == Ring_Bar && p->r1 > up->r1; /* no longer than what it is in */
            for (u32 o = ix->nodes[n->parent].first_child; o != NODE_NONE; o = ix->nodes[o].next_sibling)
                bad += o != i && p->a0 < ring.pieces[o].a1 - hair && ring.pieces[o].a0 < p->a1 - hair;
        }
        CHECK(bad == 0);
        Idx_Release(ix);
        ArenaTempEnd(t);
    }
}

static u32 g_held, g_shown;
static PictureNo g_held_no; /* there is room for one */
static PictureNo ring_hold(void *ctx, PictureNo instead, u32 w, u32 h) {
    (void)ctx, (void)instead;
    CHECK(w && h && w <= RING_HELD_MOST && h <= RING_HELD_MOST);
    g_held++;
    return ++g_held_no;
}
static b32 ring_has(void *ctx, PictureNo no) {
    (void)ctx;
    return no && no == g_held_no;
}
static void ring_let_go(void *ctx) {
    (void)ctx;
}
static void ring_put(void *ctx, PictureNo no, f32 x, f32 y, f32 w, f32 h, f32 alpha) {
    (void)ctx, (void)x, (void)y, (void)w, (void)h, (void)alpha;
    CHECK(no == g_held_no); /* no picture that is gone, or another map's */
    g_shown++;
}

/* draws until nothing moves any more; how many of these drew the ring anew */
static u32 ring_rests(View *v, Gfx *g, f64 *now) {
    u32 held_before = g_held;
    for (u32 k = 0; k < 400; k++) {
        View_Draw(v, g, *now += 0.02);
        if (k > 2 && !View_Animating(v))
            break;
    }
    CHECK(!View_Animating(v));
    return g_held - held_before;
}

static void ring_press(View *v, f32 x, f32 y, u32 clicks) {
    View_MouseMove(v, x, y);
    View_MouseDown(v, VButton_Left, x, y, clicks, 0);
    View_MouseUp(v, VButton_Left, x, y);
}

/* seen as a ring, what is under the pointer is the piece that is drawn there; into it and back; and at rest it isn't
 * drawn anew */
static void test_ring_seen(void) {
    Gfx g = { .w = 1400,
              .h = 900,
              .rect = kept_rect,
              .quad = kept_quad,
              .text = kept_text,
              .text_width = even_width,
              .mono_advance = one_wide,
              .clip = no_clip,
              .unclip = no_unclip,
              .hold = ring_hold,
              .held = ring_let_go,
              .has = ring_has,
              .show = ring_put };
    g.ctx = &g;
    g_ring_seed = 5;
    for (u32 round = 0; round < 24; round++) {
        View *v = View_Make();
        f64 now = 1;
        Index *ix = ring_tree(round < 2 ? round : 5 + ring_roll(120), round & 1, round % 5 == 0 ? 90 : 20);
        View_SetIndex(v, 0, ix, now);
        ring_rests(v, &g, &now);
        Camera map = camera_goal(v);
        f32 bx, by;
        corner_at(v, Corner_Ring, &bx, &by);
        ring_press(v, bx, by, 1);
        ring_rests(v, &g, &now);
        CHECK(v->ring.on && v->ring.shape == 1);

        /* the middle of each piece picks it: a bar, or one that stands in it */
        u32 wrong = 0, last = NONE;
        for (u32 i = 0; i < ix->node_count; i++) {
            RingPiece *p = ring_piece(v, i);
            f32 x, y;
            if (p->part == Ring_Whole || p->blank || (p->a1 - p->a0) * RING_FILES * ring_sight(v).k < 1)
                continue;
            ring_middle_at(v, i, &x, &y);
            u32 at = node_at(v, x, y);
            wrong += at == NONE || (p->part == Ring_Bar ? !inside(v, at, i) : at != i);
            last = i;
        }
        CHECK(wrong == 0);
        CHECK(node_at(v, (f32)ring_sight(v).cx, (f32)ring_sight(v).cy) == NONE); /* the disc is of nothing */

        /* at rest, and moved by a little, it is the picture there is; another selection makes a new one */
        CHECK(ring_rests(v, &g, &now) == 0);
        View_PanBy(v, 30, -20);
        CHECK(ring_rests(v, &g, &now) == 0);
        if (last != NONE) {
            select_node(v, last);
            CHECK(ring_rests(v, &g, &now) == 1);
            /* the wheel: while it glides the picture grows, and is drawn anew where it stops */
            View_Wheel(v, 700, 450, 1, 0, now);
            CHECK(ring_rests(v, &g, &now) <= 3);
            Camera ring = camera_goal(v);
            /* Enter: on the map, and on to it; [ : the ring, as it was */
            View_Key(v, VKey_Enter, 0);
            ring_rests(v, &g, &now);
            CHECK(!v->ring.on && v->ring.shape == 0 && v->sel.at == last);
            View_Text(v, Str8Lit("["));
            ring_rests(v, &g, &now);
            CHECK(v->ring.on && v->sel.at == last && camera_same(camera_goal(v), ring));
        }
        /* each keeps the place it was left at: the map moved, the ring moved, and there and back again */
        if (last != NONE) {
            Camera left[2];
            for (u32 k = 0; k < 5; k++) {
                if (k < 2) {
                    View_PanBy(v, 40 + 10 * k, 25);
                    View_Wheel(v, 600, 400, 2, 0, now);
                    ring_rests(v, &g, &now);
                    left[v->ring.on] = camera_goal(v);
                } else
                    CHECK(camera_same(camera_goal(v), left[v->ring.on]));
                corner_at(v, Corner_Ring, &bx, &by);
                ring_press(v, bx, by, 1);
                ring_rests(v, &g, &now);
            }
        }
        /* the button again: the map, where it was left, if nobody moved it */
        if (last == NONE) {
            corner_at(v, Corner_Ring, &bx, &by);
            ring_press(v, bx, by, 1);
            ring_rests(v, &g, &now);
            CHECK(!v->ring.on && v->ring.shape == 0 && camera_same(camera_goal(v), map));
        }
        View_Clear(v);
    }
}

/* a name too long for its room loses the words that one beside it begins with, too, and its end only without any */
static void test_ring_names(void) {
    static char const *const files[] = { "heap.h",       "heap_dwarf_short.c", "heap_dwarf_types.c",
                                         "heap_elf.c",   "heap_elf.h",         "zebra_crossing.c",
                                         "zigzagging.c", "ViewPanels.c",       "ViewStats.c" };
    static struct {
        u32 file, room; /* so many letters */
        char const *want;
    } const cases[] = {
        { 2, 18, "heap_dwarf_types.c" },
        { 2, 17,
          "\xe2\x80\xa6"
          "dwarf_types.c" },
        { 2, 15,
          "\xe2\x80\xa6"
          "types.c" },
        { 2, 9,
          "\xe2\x80\xa6"
          "typ\xe2\x80\xa6" },
        { 3, 9,
          "\xe2\x80\xa6"
          "elf.c" }, /* (not only the .c, though all before it is its neighbour's, too) */
        { 5, 9, "zebra_\xe2\x80\xa6" },
        { 6, 9, "zigzag\xe2\x80\xa6" },
        { 7, 11,
          "\xe2\x80\xa6"
          "Panels.c" },
    };
    Index *ix = Idx_Make();
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("all"), Str8(0, 0), 0, 0);
    for (u32 k = 0; k < ArrayCount(files); k++)
        Idx_AddNode(ix, Str8C(files[k]), Str8Lit("."), Str8Lit("file"), Str8C(files[k]), Str8(0, 0), 0, 0);
    Idx_Link(ix);
    View *v = View_Make();
    Gfx g = { .text_width = even_width };
    View_SetIndex(v, 0, ix, 1);
    v->g = &g;
    for (u32 k = 0; k < ArrayCount(cases); k++) {
        u8 buf[200];
        String8 out;
        u32 at = Idx_Find(ix, Str8C(files[cases[k].file]));
        f32 w = ring_name_fit(v, Font_Sans, 2, at, (f32)cases[k].room, &out, buf, sizeof(buf));
        CHECK(Str8Match(out, Str8C(cases[k].want)));
        CHECK(w == (f32)out.size);
    }
    v->g = 0;
    View_Clear(v);
}

/* The window grows and shrinks: all of the ring in sight stays so, and fits; nearer than that, it stays as near as it is.
 * Two fingers: it is drawn anew when they rest, not at each step */
static void test_ring_window(void) {
    Gfx g = { .w = 1000,
              .h = 700,
              .rect = kept_rect,
              .quad = kept_quad,
              .text = kept_text,
              .text_width = even_width,
              .mono_advance = one_wide,
              .clip = no_clip,
              .unclip = no_unclip,
              .hold = ring_hold,
              .held = ring_let_go,
              .has = ring_has,
              .show = ring_put };
    g.ctx = &g;
    f64 now = 1;
    g_ring_seed = 8;
    View *v = View_Make();
    View_SetIndex(v, 0, ring_tree(60, 1, 20), now);
    ring_rests(v, &g, &now);
    f32 bx, by;
    corner_at(v, Corner_Ring, &bx, &by);
    ring_press(v, bx, by, 1);
    ring_rests(v, &g, &now);
    f64 small = v->s;
    g.w = 1900;
    g.h = 1100;
    ring_rests(v, &g, &now);
    CHECK(v->ring.on && v->s > small * 1.4 && camera_as_fitted(v));
    View_ZoomBy(v, 900, 500, 0.8); /* moved by hand, and still all of it there */
    ring_rests(v, &g, &now);
    g.w = 1000;
    g.h = 700;
    ring_rests(v, &g, &now);
    CHECK(camera_as_fitted(v) && fabs(v->s - small) < small * 1e-9);

    u32 held_before = g_held;
    f64 before = v->s;
    for (u32 k = 0; k < 30; k++) {
        View_ZoomBy(v, 500, 350, 1.02);
        View_Draw(v, &g, now += 0.016);
        CHECK(View_Animating(v)); /* (the last of them is still to be drawn sharp) */
    }
    CHECK(g_held - held_before <= 3);
    ring_rests(v, &g, &now);
    CHECK(v->ring.held.k == ring_sight(v).k && fabs(v->s / before - pow(1.02, 30)) < 1e-9);

    View_ZoomBy(v, 500, 350, 3);
    ring_rests(v, &g, &now);
    f64 near = v->s;
    g.w = 1400;
    ring_rests(v, &g, &now);
    CHECK(v->s == near);
    View_Clear(v);
}

/* Two maps of a window, both as a ring: each draws its own picture again when the other's took its place. And what is chosen on
 * one is framed on the other, which goes to where all of it is seen if that isn't in sight */
static u32 g_linked_quads;
static Color g_linked_ink;
static void linked_quad(void *ctx, f32 const *xy, Color c) {
    (void)ctx, (void)xy;
    g_linked_quads += c.r == g_linked_ink.r && c.g == g_linked_ink.g && c.b == g_linked_ink.b && c.a;
}
static void test_ring_beside(void) {
    Gfx g = { .w = 900,
              .h = 800,
              .rect = kept_rect,
              .quad = linked_quad,
              .text = kept_text,
              .text_width = even_width,
              .mono_advance = one_wide,
              .clip = no_clip,
              .unclip = no_unclip,
              .hold = ring_hold,
              .held = ring_let_go,
              .has = ring_has,
              .show = ring_put };
    g.ctx = &g;
    f64 now = 1;
    View *v[2];
    for (u32 k = 0; k < 2; k++) {
        v[k] = View_Make();
        g_ring_seed = 8; /* the same: nothing but the number tells their pictures apart */
        View_SetIndex(v[k], 0, ring_tree(60, 1, 20), now);
        ring_rests(v[k], &g, &now);
        f32 bx, by;
        corner_at(v[k], Corner_Ring, &bx, &by);
        ring_press(v[k], bx, by, 1);
        ring_rests(v[k], &g, &now);
        CHECK(v[k]->ring.on);
    }
    CHECK(ring_rests(v[1], &g, &now) == 0);
    CHECK(ring_rests(v[0], &g, &now) == 1);
    CHECK(ring_rests(v[1], &g, &now) == 1);

    View *a = v[0];
    u32 file = NONE;
    for (u32 i = 0; i < a->ix->node_count && file == NONE; i++)
        if (ring_piece(a, i)->part == Ring_File && !ring_piece(a, i)->blank)
            file = i;
    CHECK(file != NONE);
    g_linked_ink = a->pal.linked;
    g_linked_quads = 0;
    View_Draw(a, &g, now += 0.02);
    CHECK(!g_linked_quads);
    ViewLinked hit = { .id = N(a, file)->id, .share = 1 };
    Camera all = camera_goal(a);
    View_SetLinked(a, &hit, 1, Str8(0, 0), b_false);
    CHECK(camera_same(camera_goal(a), all)); /* all of the ring is in sight */
    View_Draw(a, &g, now += 0.02);
    CHECK(g_linked_quads);
    f32 x, y;
    ring_middle_at(a, file, &x, &y);
    View_ZoomBy(a, a->W - x, a->H - y, 12); /* far in, on the other side of it */
    ring_rests(a, &g, &now);
    View_SetLinked(a, &hit, 1, Str8(0, 0), b_false);
    ring_rests(a, &g, &now);
    CHECK(a->s < all.s * 2 && ring_middle_seen(a, file));
    /* close to a piece it stays, wherever the box of that is on the map */
    u32 went = 0, tried = 0;
    for (u32 i = 0; i < a->ix->node_count; i++) {
        if (ring_piece(a, i)->part == Ring_Whole || ring_piece(a, i)->blank)
            continue;
        hit.id = N(a, i)->id;
        View_SetLinked(a, &hit, 1, Str8(0, 0), b_true);
        ring_rests(a, &g, &now);
        ring_middle_at(a, i, &x, &y);
        View_ZoomBy(a, x, y, 6);
        ring_rests(a, &g, &now);
        Camera close = camera_goal(a);
        View_SetLinked(a, &hit, 1, Str8(0, 0), b_false);
        went += !camera_same(camera_goal(a), close);
        tried++;
    }
    CHECK(tried > 10);
    CHECK(went == 0);
    for (u32 k = 0; k < 2; k++)
        View_Clear(v[k]);
}

/* the arcs say how far in one is: zooming in, over whatever it is, they never go back, leave none out, and end at the last */
static void test_mini_level(void) {
    Gfx g = { .w = 1400,
              .h = 900,
              .rect = kept_rect,
              .quad = kept_quad,
              .text = kept_text,
              .text_width = even_width,
              .mono_advance = one_wide,
              .clip = no_clip,
              .unclip = no_unclip,
              .hold = ring_hold,
              .held = ring_let_go,
              .has = ring_has,
              .show = ring_put };
    g.ctx = &g;
    f64 now = 1;
    for (u32 of_files = 0; of_files < 2; of_files++) {
        g_ring_seed = 21 + of_files;
        View *v = View_Make();
        View_SetIndex(v, 0, ring_tree(80, of_files, 20), now);
        ring_rests(v, &g, &now);
        Index *ix = v->ix;
        /* over a box that holds others, over one that holds none, over a file, and where none is */
        f64 at[4][2];
        b32 there[4] = { b_false, b_false, b_false, b_true };
        for (u32 i = 0; i < ix->node_count; i++) {
            Box64 b = v->box[i];
            u32 k = v->cls[i] == 1 ? 2 : ix->nodes[i].first_child == NODE_NONE ? 1 : 0;
            if (i == ix->root || there[k] || b.w <= 0 || b.h <= 0)
                continue;
            there[k] = b_true;
            at[k][0] = b.x + b.w / 2;
            at[k][1] = b.y + b.h / 2;
        }
        Box64 root = v->box[ix->root];
        at[3][0] = root.x + root.w * 0.001;
        at[3][1] = root.y + root.h * 0.001;
        CHECK(there[0] && there[1] && there[2] == (b32)of_files);
        for (u32 ring = 0; ring < 2; ring++) {
            if (ring) {
                f32 bx, by;
                corner_at(v, Corner_Ring, &bx, &by);
                ring_press(v, bx, by, 1);
                ring_rests(v, &g, &now);
                CHECK(v->ring.on);
            }
            for (u32 k = 0; k < 4; k++) {
                if (!there[k])
                    continue;
                View_Fit(v);
                u32 level = mini_level(v), back = 0, left_out = 0;
                CHECK(level == 0);
                for (u32 step = 0; step < 400; step++) {
                    camera_set(v, v->s, at[k][0], at[k][1]);
                    View_ZoomBy(v, v->W / 2, v->H / 2, 1.05);
                    u32 next = mini_level(v);
                    back += next < level;
                    left_out += next > level + 1;
                    level = next;
                }
                CHECK(!back && !left_out);
                CHECK(level == 4);
            }
        }
        View_Clear(v);
    }
}

/* the round buttons are pressed wherever they are seen, along the disc or in a row, and nothing lies over one */
static void test_corner_buttons(void) {
    static f32 const sizes[][2] = { { 1400, 900 }, { 900, 700 }, { 700, 500 }, { 420, 800 }, { 320, 480 } };
    static u32 const kinds[Corner_COUNT] = { Hot_Ring, Hot_Tilt, Hot_Panels, Hot_MiniSize };
    for (u32 k = 0; k < ArrayCount(sizes) * 6; k++) {
        View *v = placed_view();
        Gfx g = { .w = sizes[k / 6][0],
                  .h = sizes[k / 6][1],
                  .rect = kept_rect,
                  .quad = kept_quad,
                  .text = kept_text,
                  .text_width = even_width,
                  .mono_advance = one_wide,
                  .clip = no_clip,
                  .unclip = no_unclip };
        g.ctx = &g;
        View_ChangeLook(v, Str8Lit("minimap"), b_true, Str8C(mini_words[k % 3]));
        View_ChangeLook(v, Str8Lit("panels"), b_true, k % 6 >= 3 ? Str8Lit("hidden") : Str8(0, 0));
        View_Draw(v, &g, 60);
        for (u32 b = 0; b < Corner_COUNT; b++) {
            f32 x, y, r = U(v, MINI_BUTTON) * 0.7f;
            corner_at(v, b, &x, &y);
            for (u32 at = 0; at < 5; at++) {
                f32 px = x + (at == 1 ? r : at == 2 ? -r : 0), py = y + (at == 3 ? r : at == 4 ? -r : 0);
                Hot *h = hot_at(v, px, py);
                CHECK(px > 0 && py > 0 && px < g.w && py < g.h && h && h->kind == kinds[b]);
            }
        }
    }
}

/* only the matching lines are shown, and none matches: no key goes round for ever for a line to stand on. On a page
 * without cells a step can stay where it is, at a line's end */
static void test_none_left(void) {
    View *v = View_Make();
    Gfx g = { .mono_advance = one_wide };
    v->g = &g;
    v->W = v->full_w = 1300;
    v->H = v->full_h = 860;
    EditorText *tx = &v->editor.text;
    PageAnswer plain = { .text = Str8Lit("one\ntwo\n\nthree") };
    editor_text_make(tx, &plain);
    tx->shown = b_true;
    CHECK(tx->page.cell_count == 0);
    for (u32 some = 0; some < 2; some++) {
        PageRow row = { .line = 2, .to = 3 };
        tx->filtered = b_true;
        tx->rows = some ? &row : 0; /* none, or `two` alone */
        tx->row_count = some;
        for (u32 at = 1; at <= 4; at++)
            for (u32 way = 0; way < 4; way++)
                for (u32 n = 0; n < 12; n++) {
                    tx->cur = n ? tx->cur : (PagePos){ some ? 2 : at, 1 };
                    editor_step(v, tx, way == 0 ? -1 : way == 1, way == 2 ? -1 : way == 3);
                    CHECK(!some || tx->cur.line == 2);
                }
    }
    tx->filtered = b_false;
    tx->rows = 0;
    tx->row_count = 0;
    v->g = 0;
}

/* ---- a panel in parts, and rows that hold others ---- */

static void test_page_parts(Arena *arena) {
    String8 text = Str8Lit("said with each\n"                 /* 1 */
                           "fields\n"                         /* 2: a part */
                           "name    size  type\n"             /* 3: its table's head */
                           "name    16    char\n"             /* 4 */
                           "home    16    Address\n"          /* 5: holds 6 to 8 */
                           "  city  12    char\n"             /* 6 */
                           "  zip   4     Zip\n"              /* 7: holds 8 */
                           "    no  4     int\n"              /* 8 */
                           "next    8     int\n"              /* 9 */
                           "\n"                               /* 10 */
                           "  not of a table  any more  so\n" /* 11 */
                           "nothing\n"                        /* 12: a part that says nothing */
                           "\n"                               /* 13 */
                           "read as\n"                        /* 14: a part */
                           "plain\n"                          /* 15 */
                           "  deeper, but no table\n");       /* 16 */
    TextSpan spans[5] = { 0 };
    u32 heads[4] = { 2, 3, 12, 14 };
    for (u32 k = 0; k < 4; k++)
        spans[k] = (TextSpan){ .line = heads[k], .col = 1, .len = 40, .has_class = b_true, .cls = Paint_Heading };
    spans[4] =
        (TextSpan){ .line = 15, .col = 2, .len = 2, .has_class = b_true, .cls = Paint_Heading }; /* not at its first */
    PageAnswer answer = { .text = text, .spans = spans, .span_count = 5 };
    Page page;
    Page_Make(&page, arena, &answer);
    PagePart *parts;
    CHECK(Page_Parts(&page, arena, &parts) == 3);
    CHECK_STR(parts[0].name, "fields");
    CHECK(parts[0].line == 2 && parts[0].to == 11 && parts[0].filled);
    CHECK_STR(parts[1].name, "nothing");
    CHECK(parts[1].line == 12 && parts[1].to == 13 && !parts[1].filled);
    CHECK_STR(parts[2].name, "read as");
    CHECK(parts[2].line == 14 && parts[2].filled);
    u32 *inner = Page_Inner(&page, arena);
    u32 kept = 0;
    for (u32 l = 1; l <= page.lines; l++)
        kept += inner[l] > 0;
    CHECK(kept == 2 && inner[5] == 3 && inner[7] == 1);
    /* rows without what is left out */
    u8 *hide = PushArray(arena, u8, page.lines + 2);
    hide[6] = hide[7] = hide[8] = 1;
    u32 count, widest, all, wide_all;
    Page_Wrap(&page, arena, 60, 0, &all, &wide_all);
    PageRow *rows = Page_Wrap(&page, arena, 60, hide, &count, &widest);
    CHECK(count == all - 3 && rows[4].line == 5 && rows[5].line == 9);
}

/* the ground cells stand on: one tone a key, wherever it is, and another beside it */
static void test_tones(Arena *arena) {
    /* four things of 8, 4 and 4 bytes, in rows of 16, the bytes' letters behind them with the same keys */
    TextSpan spans[4 * 16 * 2];
    char keys[4 * 3][8];
    u32 n = 0;
    for (u32 row = 0; row < 4; row++)
        for (u32 half = 0; half < 2; half++)
            for (u32 b = 0; b < 16; b++) {
                u32 key = row * 3 + (b < 8 ? 0 : b < 12 ? 1 : 2);
                snprintf(keys[key], sizeof(keys[key]), "f%u", key);
                spans[n++] = (TextSpan){
                    .line = row + 1, .col = half ? 50 + b : 1 + b * 3, .len = half ? 1 : 2, .key = Str8C(keys[key])
                };
            }
    char text[4 * 66 + 1];
    memset(text, 'x', sizeof(text));
    for (u32 row = 1; row <= 4; row++)
        text[row * 66 - 1] = '\n';
    PageAnswer a = { .text = Str8((u8 *)text, 4 * 66), .spans = spans, .span_count = n };
    Page page;
    Page_Make(&page, arena, &a);
    CHECK(page.cell_count == n && Page_Tone(&page, Str8Lit("f0")) == 0); /* nobody asked for them */
    Page_Tones(&page, arena);
    CHECK(page.tone_count == 12);
    for (u32 key = 0; key < 12; key++) {
        u32 tone = Page_Tone(&page, Str8C(keys[key]));
        CHECK(tone >= 1 && tone <= PAGE_TONES);
        CHECK(!key || tone != Page_Tone(&page, Str8C(keys[key - 1]))); /* beside it */
    }
    CHECK(Page_Tone(&page, Str8Lit("none")) == 0 && Page_Tone(&page, Str8Lit("")) == 0);

    /* two of a kind, each under its heading, the first with one thing more: what they share has one tone in both */
    TextSpan twice[] = { { .line = 1, .col = 1, .len = 4, .has_class = b_true, .cls = Paint_Heading },
                         { .line = 2, .col = 1, .len = 2, .key = Str8Lit("a1") },
                         { .line = 2, .col = 4, .len = 2, .key = Str8Lit("b1") },
                         { .line = 3, .col = 1, .len = 5, .key = Str8Lit("c1") },
                         { .line = 4, .col = 1, .len = 5, .key = Str8Lit("d1") },
                         { .line = 5, .col = 1, .len = 4, .has_class = b_true, .cls = Paint_Heading },
                         { .line = 6, .col = 1, .len = 2, .key = Str8Lit("a2") },
                         { .line = 6, .col = 4, .len = 2, .key = Str8Lit("b2") },
                         { .line = 7, .col = 1, .len = 5, .key = Str8Lit("c2") } };
    PageAnswer two = { .text = Str8Lit("type\n00 00\n00 00\n00 00\ntype\n00 00\n00 00\n"),
                       .spans = twice,
                       .span_count = ArrayCount(twice) };
    Page_Make(&page, arena, &two);
    Page_Tones(&page, arena);
    CHECK(Page_Tone(&page, Str8Lit("a1")) == Page_Tone(&page, Str8Lit("a2")));
    CHECK(Page_Tone(&page, Str8Lit("b1")) == Page_Tone(&page, Str8Lit("b2")));
    CHECK(Page_Tone(&page, Str8Lit("c1")) == Page_Tone(&page, Str8Lit("c2")) && Page_Tone(&page, Str8Lit("c2")));

    /* a key for each byte under one heading: nothing to tell apart, no tone; under the next a field of two bytes, and
     * there the one of one byte beside it has one, too */
    TextSpan raw[] = { { .line = 1, .col = 1, .len = 4, .has_class = b_true, .cls = Paint_Heading },
                       { .line = 2, .col = 1, .len = 2, .key = Str8Lit("r1") },
                       { .line = 2, .col = 4, .len = 2, .key = Str8Lit("r2") },
                       { .line = 2, .col = 8, .len = 1, .key = Str8Lit("r1") },
                       { .line = 2, .col = 9, .len = 1, .key = Str8Lit("r2") },
                       { .line = 3, .col = 1, .len = 4, .has_class = b_true, .cls = Paint_Heading },
                       { .line = 4, .col = 1, .len = 2, .key = Str8Lit("int") },
                       { .line = 4, .col = 4, .len = 2, .key = Str8Lit("int") },
                       { .line = 4, .col = 7, .len = 2, .key = Str8Lit("bool") } };
    PageAnswer bytes = { .text = Str8Lit("heap\n00 00  ..\ntype\n00 00 00\n"),
                         .spans = raw,
                         .span_count = ArrayCount(raw) };
    Page_Make(&page, arena, &bytes);
    Page_Tones(&page, arena);
    CHECK(!Page_Tone(&page, Str8Lit("r1")) && !Page_Tone(&page, Str8Lit("r2")));
    CHECK(Page_Tone(&page, Str8Lit("int")) && Page_Tone(&page, Str8Lit("bool")));
    CHECK(Page_Tone(&page, Str8Lit("int")) != Page_Tone(&page, Str8Lit("bool")));

    /* A table of what two chunks have: a column has one tone in every row, though a row leaves a value out, the first
     * cell, which only names the row, none; and a field the same as among the bytes under a chunk's own heading */
    TextSpan both[] = {
        { .line = 1, .col = 1, .len = 26, .has_class = b_true, .cls = Paint_Heading },
        { .line = 2, .col = 1, .len = 4, .key = Str8Lit("n1"), .dst = Str8Lit("x") },
        { .line = 2, .col = 9, .len = 4, .key = Str8Lit("a1"), .dst = Str8Lit("y"), .edit = Str8Lit("e") },
        { .line = 2, .col = 17, .len = 1, .key = Str8Lit("b1") },
        { .line = 2, .col = 23, .len = 4, .key = Str8Lit("c1") },
        { .line = 3, .col = 1, .len = 4, .key = Str8Lit("n2"), .dst = Str8Lit("x") },
        { .line = 3, .col = 20, .len = 1, .key = Str8Lit("b2") }, /* a number, to the right */
        { .line = 3, .col = 23, .len = 4, .key = Str8Lit("c2") },
        { .line = 4, .col = 1, .len = 4, .key = Str8Lit("n3"), .dst = Str8Lit("x") },
        { .line = 4, .col = 9, .len = 4, .key = Str8Lit("a3") },
        { .line = 4, .col = 23, .len = 4, .key = Str8Lit("c3") },
        { .line = 6, .col = 1, .len = 5, .has_class = b_true, .cls = Paint_Heading },
        { .line = 7, .col = 1, .len = 2, .key = Str8Lit("a4") },
        { .line = 7, .col = 4, .len = 2, .key = Str8Lit("a4") },
        { .line = 7, .col = 7, .len = 2, .key = Str8Lit("b4") },
        { .line = 7, .col = 10, .len = 2, .key = Str8Lit("c4") }
    };
    PageAnswer rows = { .text = Str8Lit(
                            "chunk   before  day   what\n0x10    0x20    1     rent\n0x11               2  food\n"
                            "0x12    0x30          rent\n\nChunk\n00 00 00 00\n"),
                        .spans = both,
                        .span_count = ArrayCount(both) };
    Page_Make(&page, arena, &rows);
    Page_Tones(&page, arena);
    static char const *const column[3][4] = { { "a1", "a3", "a4", "a4" },
                                              { "b1", "b2", "b4", "b4" },
                                              { "c1", "c2", "c3", "c4" } };
    for (u32 c = 0; c < 3; c++)
        for (u32 row = 0; row < 4; row++)
            CHECK(Page_Tone(&page, Str8C(column[c][row])) == c + 1);
    CHECK(!Page_Tone(&page, Str8Lit("n1")) && !Page_Tone(&page, Str8Lit("n2")) && !Page_Tone(&page, Str8Lit("n3")));
}

/* a small map of one file */
static Index *small_map(char const *name) {
    Index *ix = Idx_Make();
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("p"), Str8Lit("h"), 0, 0);
    Idx_AddNode(ix, Str8C(name), Str8Lit("."), Str8Lit("file"), Str8C(name), Str8Lit("h"), 1, 9);
    Idx_Link(ix);
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        n->x = n->y = i * 10;
        n->w = 200 - i * 40;
        n->h = 150 - i * 40;
    }
    return ix;
}

/* two maps in one window: what is said, and what is being written, is there once. It stays when one of them is closed or another
 * project comes into it, until the window says so; and the places looked at are each map's own */
static void test_two_maps_one_talk(void) {
    View *left = View_Make(), *right = View_MakeIn(left->talk, 2), *other = View_Make();
    View_SetIndex(left, 0, small_map("l.c"), 1);
    View_SetIndex(right, 0, small_map("r.c"), 1);
    View_SetIndex(other, 0, small_map("o.c"), 1);
    View_Message(left, Str8Lit("say"), Str8Lit("claude"), Str8Lit("s"), 0, Str8Lit("l.c"), Str8Lit("from the left"), 1);
    View_Message(right, Str8Lit("say"), Str8Lit("claude"), Str8Lit("s"), 0, Str8Lit("r.c"), Str8Lit("and the right"),
                 2);
    CHECK(log_count(left) == log_count(right) && log_count(other) == 0);
    u32 said = log_count(left);
    CHECK(said > 0);
    left->talk->chat.text_len = 3;
    CHECK(right->talk->chat.text_len == 3 && other->talk->chat.text_len == 0);
    View_Select(left, Str8Lit("l.c"));
    CHECK_STR(View_Selection(left), "l.c");
    CHECK(View_Selection(right).size == 0);

    View_Clear(right);
    CHECK(log_count(left) == said && left->talk->chat.text_len == 3);
    View_SetIndex(right, 0, small_map("r2.c"), 3);
    CHECK(log_count(left) == said && left->talk->chat.text_len == 3);
    View_TalkClear(right);
    CHECK(log_count(left) == 0 && left->talk->chat.text_len == 0);
}

/* the next command of that kind; what stands before it goes */
static ViewCmd told(View *v, ViewCmdKind kind) {
    ViewCmd c;
    do
        c = View_NextCommand(v);
    while (c.kind != VCmd_None && c.kind != kind);
    return c;
}

/* the window hands on what one map asked of another */
static void handed(View *from, ViewCmdKind kind, View *to, f64 now) {
    ViewCmd c = told(from, kind);
    CHECK(c.kind == kind && c.map == to->no);
    View_Handed(to, &c, now);
    View_Tell(from);
    View_Tell(to);
}

/* An agent reads the map that the user allowed it, and no other one of the same window: neither by the same program's number, nor by
 * the time that a line or a sentence stood for the other map, nor by a message that was written on it */
static void test_yes_for_one_map(void) {
    Gfx g = measured(1200, 800);
    Talk *talk = Talk_Make();
    View *a = View_MakeIn(talk, 33), *b = View_MakeIn(talk, 34);
    View_SetIndex(a, 0, small_map("a.c"), 1);
    View_SetIndex(b, 0, small_map("b.c"), 1);
    View_SetPlace(a, Str8Lit("prod:shop"), Str8(0, 0));
    View_SetPlace(b, Str8Lit("prod:bank"), Str8(0, 0));

    /* the same program asks for both: the line for the second is about another map, though it says nearly the same */
    CHECK(reader_asks(a, 7, Str8Lit("claude"), Str8Lit("one"), Str8(0, 0), Str8(0, 0)));
    CHECK(reader_asks(b, 7, Str8Lit("claude"), Str8Lit("one"), Str8(0, 0), Str8(0, 0)));
    View_Tell(b);
    View_Draw(a, &g, 10);
    View_Draw(a, &g, 12);
    CHECK(click_reader(a, Hot_ReaderAnswer, Read_Yes));
    CHECK(View_ReaderMay(a, 7) == Read_Yes && View_ReaderMay(b, 7) == Read_Asked);
    /* (with the first in front, too: what is asked about the other is not hidden, and says that it is another) */
    g_read.size = 0;
    g.ctx = &g;
    g.text = read_text;
    View_Draw(a, &g, 12.05);
    CHECK(strstr(g_read.said, "another map of this window") && strstr(g_read.said, "prod:bank") &&
          !strstr(g_read.said, "prod:shop"));
    g_read.size = 0;
    Talk_Show(talk, 34, 0, 34);
    View_Draw(b, &g, 12.06);
    Talk_Show(talk, 33, 0, 33);
    CHECK(strstr(g_read.said, "wants to read this map") && !strstr(g_read.said, "another map"));
    View_Draw(a, &g, 12.1);
    CHECK(click_reader(a, Hot_ReaderAnswer, Read_Yes) && told(a, VCmd_ReaderAnswer).kind == VCmd_None);
    View_Draw(a, &g, 14);
    CHECK(click_reader(a, Hot_ReaderAnswer, Read_No));
    handed(a, VCmd_ReaderAnswer, b, 14);
    CHECK(View_ReaderMay(b, 7) == Read_No && View_ReaderMay(a, 7) == Read_Yes);

    /* the sentence beside the line one writes in stood long enough for the first map, and not for the second */
    View_ReadersGone(a);
    View_ReadersGone(b);
    AgentSession s = { .id = Str8Lit("0123456789ab"), .session = Str8Lit("two"), .state = Str8Lit("works") };
    View_SetSessions(a, &s, 1, 0, 1000, 1);
    View_SetAsked(a, b_true);
    a->now = b->now = 20;
    chat_attach(a, 0);
    chat_reads_shown(a);
    a->now = b->now = 22;
    View_Text(a, Str8Lit("on the first"));
    View_Key(a, VKey_Enter, 0);
    ViewCmd c = told(a, VCmd_Write);
    u64 first = c.number;
    CHECK(first && c.may_read);
    Talk_Show(talk, 34, 0, 34);
    chat_line_take(b);
    chat_reads_shown(b);
    View_Text(b, Str8Lit("on the second"));
    View_Key(b, VKey_Enter, 0);
    c = told(b, VCmd_Write);
    CHECK(c.number && c.number != first && !c.may_read);

    /* the first one sent at once, with the second map in front: by the way of the map it was written on */
    chat_give(b, chat_msg(b, first), 1);
    CHECK(told(a, VCmd_Write).kind == VCmd_None);
    c = told(b, VCmd_Write);
    CHECK(c.map == 33 && c.number == first && c.may_read);
    /* a No on the second map ends what was given there, and not on the first; and no message outlives its map */
    reads_end(b, chat_msg(b, first)->of);
    CHECK(chat_msg(b, first)->reads);
    chat_msg(b, first)->failed = b_true;
    View_Release(a);
    chat_give(b, chat_msg(b, first), 1);
    CHECK(told(b, VCmd_Write).kind == VCmd_None && chat_msg(b, first)->failed);
}

/* A No holds from the click on: over a yes that came before it, by a click or by a session's word, and however much the map it is
 * clicked on has asked for before */
static void test_no_holds(void) {
    Gfx g = measured(1200, 800);
    for (u32 how = 0; how < 5; how++) {
        Talk *talk = Talk_Make();
        View *a = View_MakeIn(talk, 33), *b = View_MakeIn(talk, 34);
        View_SetIndex(a, 0, small_map("a.c"), 1);
        View_SetIndex(b, 0, small_map("b.c"), 1);
        CHECK(reader_asks(b, 7, Str8Lit("claude"), Str8Lit("two"), Str8(0, 0), Str8(0, 0)));
        View_Tell(b);
        View_Draw(a, &g, 10);
        View_Draw(a, &g, 12);
        if (how == 0) { /* the session's word is quicker */
            CHECK(click_reader(a, Hot_ReaderAnswer, Read_No) && View_ReaderGiven(b, 7));
        } else if (how == 1 ||
                   how == 2) { /* Allow, and No before the next frame. (2: another one asks, too: it isn't meant) */
            if (how == 2)
                CHECK(reader_asks(b, 8, Str8Lit("claude"), Str8Lit("three"), Str8(0, 0), Str8(0, 0)));
            CHECK(click_reader(a, Hot_ReaderAnswer, Read_Yes));
            handed(a, VCmd_ReaderAnswer, b, 12);
            CHECK(View_ReaderMay(b, 7) == Read_Yes && click_reader(a, Hot_ReaderAnswer, Read_No));
        } else if (how == 3) { /* the queue is full of what waits for the project */
            for (u32 k = 0; k < 200; k++)
                ask(a, VCmd_Rescan);
            CHECK(click_reader(a, Hot_ReaderAnswer, Read_No));
        } else { /* an Allow that comes after the No */
            CHECK(click_reader(a, Hot_ReaderAnswer, Read_No));
            handed(a, VCmd_ReaderAnswer, b, 12);
            CHECK(click_reader(a, Hot_ReaderAnswer, Read_Yes));
        }
        handed(a, VCmd_ReaderAnswer, b, 12);
        CHECK(View_ReaderMay(b, 7) == Read_No && !View_ReaderGiven(b, 7) && View_ReaderMay(b, 7) == Read_No);
        CHECK(View_ReaderMay(b, 8) == Read_Asked);
        CHECK(told(b, VCmd_NoRead).number == Str8Hash(Str8Lit("two")));
        View_Release(a);
        View_Release(b);
    }
}

/* Two maps are seen: the log and the chat stand on the left one, and are about the one that is worked on. The sentence that a session
 * may read says which of the two, and holds for that one alone */
static void test_two_maps_seen(void) {
    Gfx g = measured(1000, 800);
    g.ctx = &g;
    g.text = read_text;
    Talk *talk = Talk_Make();
    View *a = View_MakeIn(talk, 33), *b = View_MakeIn(talk, 34), *behind = View_MakeIn(talk, 35);
    View_SetIndex(a, 0, small_map("a.c"), 1);
    View_SetIndex(b, 0, small_map("b.c"), 1);
    View_SetIndex(behind, 0, small_map("c.c"), 1);
    View_SetPlace(b, Str8Lit("prod:bank"), Str8(0, 0));
    View_SetPlace(behind, Str8Lit("prod:shop"), Str8(0, 0));
    AgentSession s = { .id = Str8Lit("0123456789ab"), .session = Str8Lit("two"), .state = Str8Lit("works") };
    View_SetSessions(a, &s, 1, 0, 1000, 1);
    View_SetAsked(a, b_true);
    Talk_Show(talk, 33, 34, 34);
    chat_attach(b, 0);
    View_Select(a, Str8Lit("a.c"));
    View_Select(b, Str8Lit("b.c"));

    View_Tell(b);
    g_read.size = 0;
    View_Draw(b, &g, 20);
    CHECK(!strstr(g_read.said, "may then read"));
    View_Draw(a, &g, 20);
    CHECK(strstr(g_read.said, "the map on the right"));
    View_Draw(b, &g, 22);
    View_Draw(a, &g, 22);
    chat_line_take(b);
    View_Text(b, Str8Lit("about the right one"));
    View_Key(b, VKey_Enter, 0);
    CHECK(told(a, VCmd_Write).kind == VCmd_None);
    ViewCmd c = told(b, VCmd_Write);
    CHECK(c.number && c.may_read);
    CHECK_STR(c.key, "b.c");

    /* the left one is clicked: it is about that now, and the sentence has to stand anew */
    Talk_Show(talk, 33, 34, 33);
    g_read.size = 0;
    View_Draw(a, &g, 22.1);
    CHECK(strstr(g_read.said, "the map on the left"));
    chat_line_take(a);
    View_Text(a, Str8Lit("about the left one"));
    View_Key(a, VKey_Enter, 0);
    CHECK(told(b, VCmd_Write).kind == VCmd_None);
    c = told(a, VCmd_Write);
    CHECK(c.number && !c.may_read);
    CHECK_STR(c.key, "a.c");

    /* who asks for the right one is asked about there; for one behind, on the left, once */
    reader_asks(b, 7, Str8Lit("claude"), Str8Lit("x"), Str8(0, 0), Str8(0, 0));
    View_Tell(b);
    g_read.size = 0;
    View_Draw(a, &g, 23);
    CHECK(!strstr(g_read.said, "wants to read"));
    View_Draw(b, &g, 23);
    CHECK(strstr(g_read.said, "wants to read this map") && strstr(g_read.said, "prod:bank"));
    View_ReadersGone(b);
    reader_asks(behind, 7, Str8Lit("claude"), Str8Lit("x"), Str8(0, 0), Str8(0, 0));
    View_Tell(b);
    View_Tell(behind);
    g_read.size = 0;
    View_Draw(b, &g, 24);
    CHECK(!strstr(g_read.said, "wants to read"));
    View_Draw(a, &g, 24);
    CHECK(strstr(g_read.said, "another map of this window") && strstr(g_read.said, "prod:shop"));
}

/* what an agent points at is on the map it means: a click on it in the log shows it there, and brings that map in front */
static void test_log_of_two_maps(void) {
    Talk *talk = Talk_Make();
    View *a = View_MakeIn(talk, 33), *b = View_MakeIn(talk, 34);
    View_SetIndex(a, 0, small_map("same.c"), 1);
    View_SetIndex(b, 0, small_map("same.c"), 1);
    View_Message(b, Str8Lit("say"), Str8Lit("claude"), Str8Lit("s"), 0, Str8Lit("same.c"), Str8Lit("look"), 1);
    CHECK(log_newest(a)->leads);
    log_click(a, log_slot(log_newest(a)->no));
    CHECK(View_Selection(a).size == 0 && View_Selection(b).size == 0);
    handed(a, VCmd_ShowMap, b, 2);
    CHECK(View_Selection(a).size == 0);
    CHECK_STR(View_Selection(b), "same.c");
    /* what is on it now decides whether there is anything to click */
    View_SetIndex(b, 0, small_map("other.c"), 2);
    CHECK(!log_entry(a, a->talk->log.first)->leads);
    View_SetIndex(b, 0, small_map("same.c"), 2);
    CHECK(log_entry(a, a->talk->log.first)->leads);
    /* a change is of a map that is seen, or stands there not at all */
    log_add_change(b, 1, b_false, 0, 2);
    CHECK(chat_hides(a, log_newest(a)));
    Talk_Show(talk, 33, 34, 33);
    CHECK(!chat_hides(a, log_newest(a)));
    View_Select(b, Str8Lit("."));
    View_Release(b);
    CHECK(!log_newest(a)->leads);
    log_click(a, log_slot(log_newest(a)->no));
    CHECK(View_Selection(a).size == 0 && told(a, VCmd_ShowMap).kind == VCmd_None);
}

/* a table: a heading of three columns or more and what is under it, to an empty line; its heading stays in sight, in the
 * panel, whose lines are rows, and where the search leaves lines out, too */
static void test_tables(Arena *arena) {
    (void)arena;
    View *v = View_Make();
    Gfx g = { .mono_advance = one_wide };
    v->g = &g;
    v->W = v->full_w = 1300;
    v->H = v->full_h = 860;
    TextSpan spans[] = { { .line = 1, .col = 1, .len = 5, .has_class = b_true, .cls = Paint_Heading },
                         { .line = 2, .col = 1, .len = 16, .has_class = b_true, .cls = Paint_Heading },
                         { .line = 7, .col = 6, .len = 13, .has_class = b_true, .cls = Paint_Heading },
                         { .line = 9, .col = 1, .len = 4, .has_class = b_true, .cls = Paint_Heading } };
    PageAnswer a = { .text = Str8Lit("parts\nname  size  type\na  1  int\n  b  2  int\nc  3  int\n\n     00 01  08 "
                                     "09\n0000  a0\nChunk  0x10  48 B\n0000  a0\n"),
                     .spans = spans,
                     .span_count = 4 };
    /* a heading alone is none, nor is one of two columns, nor one that goes on as text */
    u32 const of[] = { 0, 2, 2, 2, 2, 0, 0, 0, 0, 0 };
    for (u32 way = 0; way < 3; way++) {
        EditorText *tx = way == 1 ? &v->editor.panel.text : &v->editor.text;
        editor_text_make(tx, &a);
        for (u32 l = 1; l <= 10; l++)
            CHECK(tx->page.table[l] == of[l - 1]);
        PageRow left[] = { { .line = 2, .to = 16 }, { .line = 4, .to = 11 }, { .line = 5, .to = 9 } };
        if (way == 1) {
            tx->rows = Page_Wrap(&tx->page, tx->arena, 80, 0, &tx->row_count, &tx->rows_widest);
        } else if (way == 2) {
            tx->filtered = b_true;
            tx->rows = left;
            tx->row_count = 3;
        }
        u32 c = way == 2 ? 2 : 4; /* the row of c */
        CHECK(text_row(tx, c).line == 5 && text_head(v, tx, c) == 2);
        tx->head_line = 2;
        CHECK(head_row(tx).line == 2 && head_row(tx).to == 16);
        if (way == 1)
            CHECK(text_head(v, tx, 1) == 0 && text_head(v, tx, 5) == 0 &&
                  text_head(v, tx, 7) == 0); /* it itself, and past it */
        tx->rows = 0;
        tx->filtered = b_false;
        editor_drop_page(tx);
    }
    v->g = 0;
}

/* ---- titles beside what they are over ---- */

static void test_page_aside(Arena *arena) {
    String8 text = Str8Lit("a longer line before them all, which is under no title\n"
                           "Ab  0x1\n"
                           "00 \xc3\xa9\xc3\xa9 02\n"
                           "03\n"
                           "Cde  0x2\n"
                           "04 05\n"
                           "Last\n");
    TextSpan spans[] = {
        { .line = 2, .col = 1, .len = 2, .has_class = b_true, .cls = Paint_Heading },
        { .line = 2, .col = 5, .len = 3, .key = Str8Lit("t1") },
        { .line = 3, .col = 4, .len = 4, .key = Str8Lit("b1") },
        { .line = 5, .col = 1, .len = 3, .has_class = b_true, .cls = Paint_Heading },
        { .line = 5, .col = 6, .len = 3, .key = Str8Lit("t2") },
        { .line = 6, .col = 4, .len = 2, .key = Str8Lit("b2") },
        { .line = 7, .col = 1, .len = 2, .has_class = b_true, .cls = Paint_Heading }, /* a title over nothing */
    };
    PageAnswer answer = { .text = text, .spans = spans, .span_count = ArrayCount(spans) }, aside;
    CHECK(Page_Aside(&answer, arena, &aside) == 8 + 3 + 8);
    CHECK_STR(aside.text, "a longer line before them all, which is under no title\n"
                          "00 \xc3\xa9\xc3\xa9 02   Ab  0x1\n"
                          "03\n"
                          "04 05      Cde  0x2\n"
                          "Last\n");
    Page page;
    Page_Make(&page, arena, &aside);
    /* each cell is on the letters it was on */
    char const *said[] = { "\xc3\xa9\xc3\xa9", "0x1", "05", "0x2" };
    CHECK(page.cell_count == 4);
    for (u32 c = 0; c < 4; c++) {
        PageCell *k = &page.cells[c];
        CHECK_STR(Str8Substr(Page_Line(&page, k->line), k->col - 1, k->col - 1 + k->len), said[c]);
    }
    CHECK(!page.begins[1] && page.begins[2] && !page.begins[3] && page.begins[4] && !page.begins[5]);
    PageAnswer none = { .text = Str8Lit("a\nb\n") };
    CHECK(Page_Aside(&none, arena, &aside) == 0);
}

/* what is written on a ground can be read: 4.5 to 1 at the least, each paint on each of them, in both themes */
static f64 luminance(Color c) {
    f64 of[3] = { c.r / 255.0, c.g / 255.0, c.b / 255.0 };
    for (u32 k = 0; k < 3; k++)
        of[k] = of[k] <= 0.04045 ? of[k] / 12.92 : pow((of[k] + 0.055) / 1.055, 2.4);
    return 0.2126 * of[0] + 0.7152 * of[1] + 0.0722 * of[2];
}

static void test_tint_contrast(void) {
    for (u32 dark = 0; dark < 2; dark++) {
        Palette p = palette(dark != 0);
        u32 bad = 0;
        for (u32 n = 0; n < PAGE_TONES * 2; n++)
            for (u32 k = 0; k < Paint_Count + 1; k++) {
                Color c = !k ? p.code : k == Paint_Count ? p.link : p.tint_paint[k];
                f64 a = luminance(c), b = luminance(p.tint[n / PAGE_TONES][n % PAGE_TONES]);
                bad += (Max(a, b) + 0.05) / (Min(a, b) + 0.05) < 4.49;
            }
        CHECK(bad == 0);
    }
}

/* a table's row whose cells have one KEY is one thing: lit whole, and the pointer anywhere on it is on it */
static void test_row_key(void) {
    View *v = View_Make();
    Gfx g = { .mono_advance = one_wide };
    v->g = &g;
    v->W = v->full_w = 1300;
    v->H = v->full_h = 860;
    TextSpan spans[] = { { .line = 1, .col = 1, .len = 16, .has_class = b_true, .cls = Paint_Heading },
                         { .line = 2, .col = 1, .len = 1, .key = Str8Lit("a") },
                         { .line = 2, .col = 10, .len = 3, .key = Str8Lit("a") },
                         { .line = 3, .col = 1, .len = 1, .key = Str8Lit("k1") },
                         { .line = 3, .col = 10, .len = 3, .key = Str8Lit("k2") },
                         { .line = 4, .col = 1, .len = 1 },
                         { .line = 6, .col = 1, .len = 1, .key = Str8Lit("a") } };
    PageAnswer a = { .text = Str8Lit("name  size  type\na  1     int\nb  2     int\nc  3     int\n\na  4\n"),
                     .spans = spans,
                     .span_count = ArrayCount(spans) };
    EditorText *tx = &v->editor.text;
    editor_text_make(tx, &a);
    CHECK_STR(row_key(tx, 2), "a");
    CHECK(!row_key(tx, 1).size && !row_key(tx, 3).size && !row_key(tx, 4).size);  /* the heading; two things; none */
    CHECK(!row_key(tx, 6).size && !row_key(tx, 0).size && !row_key(tx, 99).size); /* under no heading; no line */
    tx->top = 100;
    tx->line_h = 10;
    tx->first_row = 1;
    tx->head_line = 1;
    CHECK(editor_row_under(tx, 95) == NONE && editor_row_under(tx, 105) == NONE); /* above, and on the heading */
    CHECK(editor_row_under(tx, 115) == 2 && editor_row_under(tx, 500) == NONE);
    tx->head_line = 0;
    /* what lights is kept by itself: the page may go before anybody asks */
    v->editor.open = v->editor.focused = b_true;
    tx->cur = (PagePos){ 3, 1 };
    editor_light(v);
    editor_drop_page(tx);
    CHECK_STR(v->editor.lit_cursor, "k1");
    v->editor.open = v->editor.focused = b_false;
    v->g = 0;
}

/* what was drawn, one text after another, and how large */
static struct {
    char said[400];
    f32 size[8];
    Color color[8];
    u32 count;
} g_drawn;

static f32 drawn_width(void *ctx, FontId font, f32 size, String8 s) {
    (void)ctx, (void)font;
    return size * 0.6f * (f32)s.size;
}

static f32 drawn_text(void *ctx, FontId font, f32 size, f32 x, f32 y, String8 s, Color c, f32 advance) {
    (void)x, (void)y, (void)advance;
    if (g_drawn.count < ArrayCount(g_drawn.size)) {
        usize n = strlen(g_drawn.said);
        snprintf(g_drawn.said + n, sizeof(g_drawn.said) - n, "%s%.*s", n ? "|" : "", Str8Expand(s));
        g_drawn.color[g_drawn.count] = c;
        g_drawn.size[g_drawn.count++] = size;
    }
    return drawn_width(ctx, font, size, s);
}

static void drawn_rect(void *ctx, f32 x, f32 y, f32 w, f32 h, Color c) {
    (void)ctx, (void)x, (void)y, (void)w, (void)h, (void)c;
}

/* what follows two spaces in a source's name is less than its name: small, under it */
/* the detail levels: lopan's own in their order whichever a source puts first, a source's as they come; and which one a
 * name means that isn't among them */
static void test_grains(void) {
    View *v = View_Make();
    CHECK(v->grain_count == 4 && v->grains_known);
    CHECK_STR(grain_name(v), "def");
    View_SetGrain(v, Str8Lit("nothing"));
    CHECK_STR(grain_name(v), "def");
    View_SetGrains(v, Str8Lit("def file interface block"));
    CHECK_STR(v->grains[0], "file");
    CHECK_STR(v->grains[3], "block");
    View_SetGrain(v, Str8Lit("interface"));
    CHECK(v->grain == 1 && v->grains_known);
    View_SetGrains(v, Str8Lit("site def address")); /* one word of lopan's among others is that source's own */
    CHECK(v->grain_count == 3 && !v->grains_known);
    View_SetGrain(v, Str8Lit("nothing"));
    CHECK_STR(grain_name(v), "site");
    View_SetGrains(v, Str8(0, 0));
    CHECK(v->grain_count == 4 && v->grains_known);
}

static void test_name_part(void) {
    View *v = View_Make();
    Gfx g = { .text = drawn_text, .text_width = drawn_width };
    v->g = &g;
    v->vx1 = v->vy1 = 2000;
    String8 more;
    View_SetCan(v, 0);
    View_Key(v, VKey_Tab, 0);
    CHECK(!v->edit_mode); /* nothing can be moved here: no moving mode either */
    CHECK_STR(name_part(v, Str8Lit("Node  x40,000  1.2 MB"), &more), "Node");
    CHECK_STR(more, "x40,000  1.2 MB");
    CHECK_STR(name_part(v, Str8Lit("a name"), &more), "a name");
    CHECK(!more.size);
    CHECK_STR(name_part(v, Str8Lit("  begins so"), &more), "  begins so");
    CHECK(!more.size);
    CHECK_STR(name_part(v, Str8Lit("ends so  "), &more), "ends so");
    CHECK(!more.size);
    View_SetCan(v, Source_Files | Source_Edits);
    CHECK_STR(name_part(v, Str8Lit("of  code"), &more), "of  code");
    CHECK(!more.size);
    View_SetCan(v, 0);

    Node nodes[] = {
        { .parent = NONE, .first_child = 1, .child_count = 1, .name = Str8Lit("all") },
        { .parent = 0, .first_child = 2, .child_count = 1, .name = Str8Lit("heap  15 MB") },
        { .parent = 1, .first_child = NONE, .name = Str8Lit("Main  1.4 MB"), .label = Str8Lit("its own") }
    };
    Index ix = { .nodes = nodes, .node_count = ArrayCount(nodes) };
    u8 cls[ArrayCount(nodes)] = { 0 }, grp[ArrayCount(nodes)] = { 0 };
    v->ix = &ix;
    v->cls = cls;
    v->grp = grp;
    /* the way to it in names alone, and the numbers its own */
    u8 buf[100];
    CHECK_STR(chain_name(v, 2, buf, sizeof(buf)), "heap/Main  1.4 MB");

#define DRAWN(w, h) (MemZero(&g_drawn, sizeof(g_drawn)), draw_name(v, 2, 0, 0, w, h, 1, b_true), g_drawn.said)
    CHECK(!strcmp(DRAWN(400, 200), "heap/Main|1.4 MB|its own"));
    CHECK(g_drawn.size[0] > g_drawn.size[1] * 2);
    Color plain = g_drawn.color[1];
    CHECK(!strcmp(DRAWN(100, 40), "heap/Main|1.4 MB")); /* room for two lines: the numbers before the label */
    CHECK(!strcmp(DRAWN(100, 20), "heap/Main"));        /* for one: the name */
    f32 heat[ArrayCount(nodes)] = { 0 };
    v->heat = heat;
    DRAWN(400, 200);
    CHECK(memcmp(&plain, &g_drawn.color[1], sizeof(plain)) != 0); /* on a layer's colour nearer to the ink */
    v->heat = 0;
    nodes[2].name = Str8Lit("ps  12");
    nodes[1].child_count = 2;
    CHECK(!strcmp(DRAWN(100, 20), "ps")); /* a short name that is whole is shown in a low box, too */
#undef DRAWN

    /* an open box whose strip is low: small, and what follows the name beside it, where that fits whole */
    nodes[2].name = Str8Lit("Main  1.4 MB");
    static HeadName head;
    v->head_spots = 0;
    head_place(v, 2, 0, 0, 400, 100, 4, &head);
    CHECK(head.shown && head.cramped && head.more_w > 0);
    CHECK(v->head_spot[0].w > head.used + head.more_w);
    MemZero(&g_drawn, sizeof(g_drawn));
    g.rect = drawn_rect;
    draw_head(v, 2, &head);
    CHECK(!strcmp(g_drawn.said, "Main|1.4 MB"));
    v->head_spots = 0;
    head_place(v, 2, 0, 0, 70, 100, 4, &head); /* else it goes before the name is cut */
    CHECK(head.shown && !head.more_w);
    CHECK_STR(head.text, "Main");
    v->head_spots = 0;
    v->ix = 0;
    v->cls = v->grp = 0;
    v->g = 0;
}

/* The names over a way find their places wherever they fall on the pixels, at every scale. (A rounded number once put one
 * above the same other name for ever, and the window hung) */
static void test_way_tags(void) {
    f32 const scales[] = { 1, 1.1f, 1.25f, 1.5f, 1.75f, 2, 3 };
    u64 rng = 7;
    u32 wrong = 0, moved = 0;
    for (u32 k = 0; k < ArrayCount(scales); k++)
        for (u32 round = 0; round < 20000; round++) {
            WayTag tag[12];
            f64 high = 19 * scales[k], from = round % 5 ? 0 : 1e9 * (round % 3 - 1.0);
            for (u32 i = 0; i < ArrayCount(tag); i++) {
                rng = rng * 6364136223846793005ull + 1442695040888963407ull;
                f32 x = (f32)(rng >> 40 & 0xff), y = (f32)((f64)(rng >> 48) / 400 - 60 + from);
                f64 at = way_tag_y(tag, i, x, x + 200, y, high);
                wrong += at > y;
                moved += at < y;
                for (u32 q = 0; q < i; q++)
                    wrong += x < tag[q].x1 && x + 200 > tag[q].x0 && fabs(at - tag[q].y) < high;
                tag[i] = (WayTag){ x, x + 200, at };
            }
        }
    CHECK(!wrong && moved > 100000);
}

#if !defined(_WIN32)
static void only_asked(int sig) {
    Unused(sig);
}

/* a window that hangs: the first signal asks it, the second ends it */
static void test_second_signal(void) {
    int const signals[2] = { SIGINT, SIGTERM };
    for (u32 i = 0; i < 2; i++) {
        int ready[2];
        CHECK(pipe(ready) == 0);
        pid_t pid = fork();
        if (!pid) {
            signal(signals[i], only_asked);
            OS_SecondSignalEnds();
            CHECK(write(ready[1], "r", 1) == 1);
            for (;;)
                sleep(1);
        }
        char c;
        CHECK(read(ready[0], &c, 1) == 1);
        int how = 0;
        kill(pid, signals[i]);
        struct timespec a_moment = { 0, 50000000 };
        nanosleep(&a_moment, 0);
        CHECK(waitpid(pid, &how, WNOHANG) == 0);
        kill(pid, signals[i]);
        CHECK(waitpid(pid, &how, 0) == pid && WIFSIGNALED(how) && WTERMSIG(how) == signals[i]);
        close(ready[0]);
        close(ready[1]);
    }
}
#endif

int main(void) {
    Arena *arena = ArenaAlloc(GB(1));
    if (!mkdtemp(g_home)) {
        fprintf(stderr, "cannot make a directory for the run\n");
        return 1;
    }
    snprintf(g_settings_file, sizeof(g_settings_file), "%s/settings", g_home);
    setenv("LOPAN_SETTINGS", g_settings_file, 1);
    setenv("XDG_CONFIG_HOME", g_home, 1);
    setenv("XDG_STATE_HOME", g_home, 1);
    setenv("XDG_CACHE_HOME", g_home, 1);
    Settings_Load();
    test_chat();
    test_chat_elsewhere();
    test_lit_show();
    test_reader();
    test_surfaces();
    test_md_lines();
    test_log();
    test_log_full();
    test_log_used();
    test_round();
    test_dashes();
    test_hash(arena);
    test_strings(arena);
    test_arena();
    test_index(arena);
    test_index_held(arena);
    test_layout();
    test_watch(arena);
    test_settings(arena);
    test_read_while_set_anew(arena);
    test_inbox(arena);
    test_sessions(arena);
    test_mailbox_stays(arena);
    test_no_tools();
    test_claude_there(arena);
    test_desk(arena);
    test_out_long(arena);
    test_i18n(arena);
    test_remote_interrupt(arena);
    test_page(arena);
    test_settings_edit(arena);
    test_trail();
    test_children(arena);
    test_inbox_session(arena);
    test_inbox_places(arena);
    test_inbox_cut(arena);
    test_inbox_huge(arena);
    test_remote_find(arena);
    test_text_after_full(arena);
    test_index_troubles(arena);
    test_place_is_remote();
    test_place_said(arena);
    test_log_moves_on();
    test_page_letters(arena);
    test_page_wrap(arena);
    test_tilt_order();
    test_ring_laid(arena);
    test_ring_seen();
    test_ring_names();
    test_ring_window();
    test_ring_beside();
    test_mini_level();
    test_corner_buttons();
    test_page_parts(arena);
    test_page_aside(arena);
    test_reader_after();
    test_chat_reads();
    test_chat_reads_ended();
    test_chat_reads_drawn();
    test_fit_beside_log();
    test_show_signed();
    test_chat_foot_room();
    test_chat_in_log();
    test_line_keys();
    test_line_rows();
    test_paste();
    test_mode_signs();
    test_start_card();
    test_boxes();
    test_whole_name_first();
    test_two_maps_one_talk();
    test_yes_for_one_map();
    test_no_holds();
    test_two_maps_seen();
    test_log_of_two_maps();
    test_chat_blinks();
    test_help_fits();
    test_wheel_kind();
    test_tabs_odd(arena);
    test_panel();
    test_shown();
    test_untouched();
    test_page_ahead();
    test_went();
    test_held_root();
    test_take_command();
    test_late_halted();
    test_new_halt_as_space_ends();
    test_halted_after_two_spaces();
    test_menu_over_editor();
    test_feed_sessions();
    test_held_lists();
    test_held_let_go();
    test_change_signs();
    test_none_left();
    test_way_back();
    test_way_asked(arena);
    test_tones(arena);
    test_tables(arena);
    test_tint_contrast();
    test_row_key();
    test_way_tags();
#if !defined(_WIN32)
    test_second_signal();
#endif
    test_name_part();
    test_grains();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_home);
    if (system(cmd) != 0)
        fprintf(stderr, "note  could not remove %s\n", g_home);
    return g_failed ? 1 : 0;
}
