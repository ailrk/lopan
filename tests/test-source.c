/* test-source.c: a source (docs/remote.md) whose map is a file, for lopan's own tests. It is never installed. It has nothing
 * of lopan's code in it: a mistake in the format would be made at both ends then, and no test would see it.
 *
 *   lopan-app MAP --with test-source -- WORD...
 *
 * MAP is a file of records as docs/format.md and docs/remote.md write them, a line each, without the format's first line:
 *   n a b l e r            the index
 *   t ID TEXT SPANS HUNKS  a node's text; with K, TAB, panel KEY and so on behind them that page, that panel, that answer
 *   say, warn, kind        what a refresh has to say, and any other word that isn't here: once, when the line is new in the file
 *   stat                   the stats panel, with each refresh
 *   node ID KIND           what kind of change it is: with each delta, as long as the line is there; drop ID hidden the same,
 *                          when the node is gone
 *   find WORDS LINE        a line of the answer to who looks for WORDS (find), the first of them MORE; without any, nothing is found
 *   edit WHAT ANSWER NEXT  the answer to the edit WHAT, just that; MAP.NEXT is the map from then on, or MAP again if NEXT is left out
 *   of ID ADDRESS          the node ID stands for ADDRESS (a kind and its fields), the nearest first: the answer to `is`, and by it
 *                          `where` is answered. By any but its first address a node is found `through` something nearer
 *   nothing TEXT ADDRESS   that place is known, and nothing is there: TEXT says so to who asks where it is
 *   path PATH              one of the files its addresses may name (paths)
 *   does WORD ANSWER NEXT  the answer to `do WORD`, whatever the address; NEXT as for an edit
 * It is read again at each refresh, and what changed is worked out from it. So a test changes the map by changing the file:
 * written beside it and then renamed, or half of it may be read.
 *
 * The words, all left out if not said:
 *   flags=WORDS     flags in the answer to `open`, beside layout-given, which it says if the map has boxes (b)
 *   grains=A,B      its grains. MAP.A is the map at grain A, if there is such a file
 *   missing=LINE    a grain that can't be had, and what it needs; one word for each
 *   folder=PATH     a folder its map belongs to; one word for each
 *   whole           the index is whole each time (full), and says no changes
 *   --ANYTHING      nothing: it is there to be seen in MAP.asked
 *   push            a node's text comes with the index, not when it is asked for
 * The environment has what comes before `open`: TEST_SOURCE_HELLO is the answer to `hello`, its word, a space, its body.
 * TEST_SOURCE_PLACES=FILE: what could be opened. FILE is the answer to `places`, just that; FILE.asked and FILE.answer are as
 * MAP's below, until there is a map. Without it the word is not known, as to any source from before there was one.
 * TEST_SOURCE_LATE=MS: a slow machine. Each answer comes MS late, and its body MS after its first line.
 *
 * Beside the map:
 *   MAP.asked       if it is there, each question is written into it: its word, a tab, its body, with | for a line's end
 *   MAP.paused      what it has while the window is paused: what the view opens still comes then. Without it, nothing changes
 *   MAP.answer      an answer said literally, for what a source should never send: WORD HOW in its first line, for the next
 *                   question WORD. HOW is ok or no (the rest of the file is the body), raw (it is all that is said),
 *                   cut (the same, and the source ends), silent (never answered) or gone (the source ends without a word).
 *                   The file is removed when it is used. An edit is answered so, too: the map is read again then, as it was made
 */
#define _POSIX_C_SOURCE 200809L /* nanosleep */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
__declspec(dllimport) void __stdcall Sleep(unsigned long ms); /* (windows.h brings names that are used here) */
#endif

/* Nothing is freed: a test is short, and its maps are small */
typedef struct {
    char const *at;
    size_t size;
} Piece;

typedef struct {
    char *at;
    size_t size, room;
} Text;

typedef struct {
    Piece *lines;
    size_t count;
} Map;

/* a node, and a number for all that its records say, in whatever order */
typedef struct {
    Piece id;
    unsigned long long says;
} Node;

typedef struct {
    Node *at;
    size_t count;
} Nodes;

static char place[4096], flags[1024], grains[1024], grain[64], next[64]; /* next: of MAP.NEXT, after an edit */
static Text missing, folders;
static int whole, push, paused;
static Map now, sent, told; /* as the file is; as the index was sent last; as a refresh saw it last */
static unsigned long long version;

static void *room_for(size_t size) {
    void *p = calloc(1, size + 1);
    if (!p)
        exit(1);
    return p;
}

static void put_piece(Text *t, Piece p) {
    if (t->size + p.size + 1 > t->room) {
        t->room = (t->size + p.size + 1) * 2;
        char *more = room_for(t->room);
        if (t->size)
            memcpy(more, t->at, t->size);
        t->at = more;
    }
    if (p.size)
        memcpy(t->at + t->size, p.at, p.size);
    t->size += p.size;
    t->at[t->size] = 0;
}

static Piece piece(char const *s) {
    return (Piece){ s, strlen(s) };
}

static void put(Text *t, char const *s) {
    put_piece(t, piece(s));
}

static int same(Piece a, Piece b) {
    return a.size == b.size && (!a.size || !memcmp(a.at, b.at, a.size));
}

static int is(Piece a, char const *s) {
    return same(a, piece(s));
}

/* what stands before the next `end`, which is passed over */
static Piece eat(Piece *rest, char end) {
    char const *stop = rest->size ? memchr(rest->at, end, rest->size) : 0;
    size_t size = stop ? (size_t)(stop - rest->at) : rest->size, past = stop ? size + 1 : size;
    Piece p = { rest->at, size };
    rest->at += past;
    rest->size -= past;
    return p;
}

/* what is left of a line behind its first n fields */
static Piece behind(Piece line, int n) {
    while (n--)
        eat(&line, '\t');
    return line;
}

static Piece field(Piece line, int n) {
    line = behind(line, n);
    return eat(&line, '\t');
}

/* a field as it was before it was written: \t, \n, \r and \\ */
static void unescape(char *to, size_t room, Piece p) {
    size_t n = 0;
    for (size_t i = 0; i < p.size && n + 1 < room; i++) {
        char c = p.at[i];
        if (c == '\\' && i + 1 < p.size) {
            c = p.at[++i];
            c = c == 't' ? '\t' : c == 'n' ? '\n' : c == 'r' ? '\r' : c;
        }
        to[n++] = c;
    }
    to[n] = 0;
}

/* a file, whole; 0: it isn't there */
static int read_file(char const *path, Text *out) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    char some[4096];
    size_t n;
    put(out, "");
    while ((n = fread(some, 1, sizeof(some), f)) > 0)
        put_piece(out, (Piece){ some, n });
    fclose(f);
    return 1;
}

static char *beside(char const *end) {
    Text path = { 0 };
    put(&path, place);
    put(&path, end);
    return path.at;
}

/* ---- the map ---- */

static int read_map_at(Map *map, char const *path) {
    Text all = { 0 };
    if (!read_file(path, &all))
        return 0;
    Piece rest = { all.at, all.size };
    size_t most = 1;
    for (size_t i = 0; i < all.size; i++)
        most += all.at[i] == '\n';
    map->lines = room_for(most * sizeof(Piece));
    map->count = 0;
    while (rest.size) {
        Piece line = eat(&rest, '\n');
        if (line.size)
            map->lines[map->count++] = line;
    }
    return 1;
}

static int read_map(Map *map) {
    Text name = { 0 };
    put(&name, ".");
    put(&name, next[0] ? next : grain);
    return (name.size > 1 && read_map_at(map, beside(name.at))) || read_map_at(map, place);
}

static int is_text(Piece line) {
    return is(field(line, 0), "t");
}

/* of a page, a panel or what was looked for: not the node's own text */
static int is_page(Piece line) {
    return is_text(line) && behind(line, 5).size;
}

/* the node a record of the index belongs to; a node's own text counts, as the window drops it with the node */
static Piece owner(Piece line) {
    Piece type = field(line, 0);
    if (type.size != 1 || !strchr("nabltre", type.at[0]) || is_page(line))
        return (Piece){ 0 };
    return field(line, type.at[0] == 'e' || type.at[0] == 'r' ? 2 : 1);
}

static int by_id(void const *a, void const *b) {
    Piece x = ((Node const *)a)->id, y = ((Node const *)b)->id;
    int c = memcmp(x.at, y.at, x.size < y.size ? x.size : y.size);
    return c ? c : (x.size > y.size) - (x.size < y.size);
}

static unsigned long long number_of(Piece line) {
    unsigned long long h = 14695981039346656037ull; /* FNV-1a */
    for (size_t i = 0; i < line.size; i++)
        h = (h ^ (unsigned char)line.at[i]) * 1099511628211ull;
    return h * (h | 1);
}

static Nodes nodes_of(Map const *map) {
    Nodes all = { room_for(map->count * sizeof(Node)), 0 };
    size_t n = 0;
    for (size_t i = 0; i < map->count; i++) {
        Piece id = owner(map->lines[i]);
        if (id.size)
            all.at[n++] = (Node){ id, number_of(map->lines[i]) };
    }
    qsort(all.at, n, sizeof(Node), by_id);
    for (size_t i = 0; i < n; i++) {
        if (all.count && same(all.at[all.count - 1].id, all.at[i].id))
            all.at[all.count - 1].says += all.at[i].says;
        else
            all.at[all.count++] = all.at[i];
    }
    return all;
}

static Node const *node_at(Nodes const *all, Piece id) {
    Node key = { .id = id };
    return all->count ? bsearch(&key, all->at, all->count, sizeof(Node), by_id) : 0;
}

/* the kind a mark in the file gives a node: `node ID KIND`, `drop ID KIND` */
static Piece kind_of(char const *mark, Piece id) {
    for (size_t i = 0; i < now.count; i++) {
        if (is(field(now.lines[i], 0), mark) && same(field(now.lines[i], 1), id))
            return behind(now.lines[i], 2);
    }
    return (Piece){ 0 };
}

static void put_mark(Text *out, char const *mark, Piece id) {
    Piece kind = kind_of(mark, id);
    put(out, mark);
    put(out, "\t");
    put_piece(out, id);
    if (kind.size) {
        put(out, "\t");
        put_piece(out, kind);
    }
    put(out, "\n");
}

/* what a delta from the index sent last says, its first line apart. Empty: nothing changed */
static Text changes(void) {
    Text marks = { 0 };
    Nodes old = nodes_of(&sent), new = nodes_of(&now);
    char *marked = room_for(new.count);
    put(&marks, "");
    for (size_t i = 0; i < new.count; i++) {
        Node const *was = node_at(&old, new.at[i].id);
        marked[i] = !was || was->says != new.at[i].says || kind_of("node", new.at[i].id).size;
        if (marked[i])
            put_mark(&marks, "node", new.at[i].id);
    }
    for (size_t i = 0; i < old.count; i++) {
        if (!node_at(&new, old.at[i].id))
            put_mark(&marks, "drop", old.at[i].id);
    }
    for (size_t i = 0; i < now.count; i++) {
        Node const *of = node_at(&new, owner(now.lines[i]));
        if (of && marked[of - new.at] && (push || !is_text(now.lines[i]))) {
            put_piece(&marks, now.lines[i]);
            put(&marks, "\n");
        }
    }
    return marks;
}

/* to be said with a refresh: whatever is no record of the map. So a word that lopan doesn't know is said, too */
static int is_news(Piece type) {
    return type.size != 1 && !is(type, "stat") && !is(type, "node") && !is(type, "drop") && !is(type, "find") &&
           !is(type, "edit") && !is(type, "halt") && !is(type, "halts") && !is(type, "of") && !is(type, "nothing") &&
           !is(type, "path") && !is(type, "does");
}

static int has_line(Map const *map, Piece line) {
    for (size_t i = 0; i < map->count; i++) {
        if (same(map->lines[i], line))
            return 1;
    }
    return 0;
}

/* ---- the questions ---- */

static void be_late(void) {
    char const *ms = getenv("TEST_SOURCE_LATE");
    if (!ms)
        return;
    fflush(stdout);
#ifdef _WIN32
    Sleep(strtoul(ms, 0, 10));
#else
    long n = atol(ms);
    nanosleep(&(struct timespec){ n / 1000, n % 1000 * 1000000 }, 0);
#endif
}

static void answer(char const *word, Text body) {
    be_late();
    printf("%s\t%llu\n", word, (unsigned long long)body.size);
    be_late();
    fwrite(body.size ? body.at : "", 1, body.size, stdout);
    fflush(stdout);
}

static void answer_text(char const *word, char const *body) {
    Text t = { 0 };
    put(&t, body);
    answer(word, t);
}

/* one of the words after `--`; 0: not known */
static int take_word(char *word) {
    if (!strncmp(word, "flags=", 6)) {
        snprintf(flags, sizeof(flags), "%s", word + 6);
    } else if (!strncmp(word, "grains=", 7)) {
        snprintf(grains, sizeof(grains), "%s", word + 7);
        for (char *c = grains; *c; c++)
            *c = *c == ',' ? ' ' : *c;
    } else if (!strncmp(word, "missing=", 8)) {
        put(&missing, missing.size ? "\\n" : "");
        put(&missing, word + 8);
    } else if (!strncmp(word, "folder=", 7)) {
        put(&folders, folders.size ? "\\n" : "");
        put(&folders, word + 7);
    } else if (!strcmp(word, "whole")) {
        whole = 1;
    } else if (!strcmp(word, "push")) {
        push = 1;
    } else {
        return !strncmp(word, "--", 2);
    }
    return 1;
}

/* DIR GRAIN WORD... */
static void open_map(Piece body) {
    char word[1024];
    unescape(word, sizeof(word), field(body, 1));
    for (Piece rest = behind(body, 2); rest.size;) {
        char one[1024], says[1200];
        unescape(one, sizeof(one), eat(&rest, '\t'));
        if (!take_word(one)) {
            snprintf(says, sizeof(says), "the test source doesn't know the word %s", one);
            answer_text("no", says);
            return;
        }
    }
    /* (its first grain is the one that shows most: for whoever asks for none that it has) */
    Piece all = piece(grains);
    snprintf(grain, sizeof(grain), "%.*s", (int)strcspn(grains, " "), grains);
    while (all.size) {
        if (is(eat(&all, ' '), word))
            snprintf(grain, sizeof(grain), "%.63s", word);
    }
    if (!read_map(&now)) {
        answer_text("no", "the test source finds no map there");
        return;
    }
    Text out = { 0 };
    Piece name = { 0 };
    int boxes = 0;
    for (size_t i = 0; i < now.count; i++) {
        Piece type = field(now.lines[i], 0);
        boxes |= is(type, "b");
        if (is(type, "n") && !field(now.lines[i], 2).size)
            name = field(now.lines[i], 7);
    }
    put_piece(&out, field(body, 0));
    put(&out, "\t");
    put_piece(&out, name);
    put(&out, boxes ? "\tlayout-given " : "\t");
    put(&out, flags);
    put(&out, "\t");
    put(&out, grains);
    put(&out, "\t");
    put_piece(&out, (Piece){ missing.at, missing.size });
    put(&out, folders.size ? "\t" : "");
    put_piece(&out, (Piece){ folders.at, folders.size });
    answer("ok", out);
}

/* `halt SAID` of the map: what is answered to `halt`. `halts WHY PLACE`: it halted by itself, and says so asked or not */
static void put_halt(Text *says, int asked) {
    for (size_t i = 0; i < now.count; i++)
        if (is(field(now.lines[i], 0), "halts")) {
            put(says, "\thalted\t");
            put_piece(says, field(now.lines[i], 1));
            put(says, "\t");
            put_piece(says, field(now.lines[i], 2));
            return;
        }
    if (!asked)
        return;
    put(says, "\t");
    for (size_t i = 0; i < now.count; i++)
        if (is(field(now.lines[i], 0), "halt")) {
            put_piece(says, field(now.lines[i], 1));
            return;
        }
    put(says, "halted");
}

static void refresh(Piece body) {
    Text says = { 0 };
    int halt = 0;
    int was_paused = paused, changed = 0;
    Piece words = eat(&body, '\n');
    paused = 0;
    while (words.size) {
        Piece word = eat(&words, ' ');
        paused |= is(word, "paused");
        halt |= is(word, "halt");
    }
    if (paused) {
        changed = read_map_at(&now, beside(".paused")) && changes().size;
    } else {
        read_map(&now); /* (not there for a moment: as it was) */
        if (changes().size || was_paused)
            changed = 1;
        for (size_t i = 0; i < now.count && !changed; i++)
            changed = is_page(now.lines[i]) && !has_line(&told, now.lines[i]) ? 2 : 0;
    }
    put(&says, changed == 0 ? "0\t0\t0" : changed == 1 ? "1\t0\t0" : "2\t0\t0");
    put_halt(&says, halt);
    for (size_t i = 0; i < now.count; i++) {
        Piece line = now.lines[i], type = field(line, 0);
        if (is(type, "stat") || (is_news(type) && !paused && !has_line(&told, line))) {
            put(&says, "\n");
            put_piece(&says, line);
        }
    }
    if (!paused)
        told = now;
    answer("ok", says);
}

static void index_since(Piece have) {
    char head[80], is_now[32];
    Text out = { 0 };
    snprintf(is_now, sizeof(is_now), "%llu", version);
    if (!whole && version && is(have, is_now)) {
        Text what = changes();
        snprintf(head, sizeof(head), "delta %llu %llu\n", version, version + 1);
        put(&out, head);
        put_piece(&out, (Piece){ what.at, what.size });
    } else {
        snprintf(head, sizeof(head), "full %llu\nlopan\t1\n", version + 1);
        put(&out, head);
        for (size_t i = 0; i < now.count; i++) {
            if (owner(now.lines[i]).size && (push || !is_text(now.lines[i]))) {
                put_piece(&out, now.lines[i]);
                put(&out, "\n");
            }
        }
    }
    version++;
    sent = now;
    answer("ok", out);
}

/* the record of the node that has `end` behind its three parts. What was looked for may say one thing more, how many pages there
 * are */
static int put_record(Text *out, Piece id, Piece end, int looked) {
    for (size_t i = 0; i < now.count; i++) {
        Piece line = now.lines[i], has = behind(line, 5);
        if (!is_text(line) || !same(field(line, 1), id))
            continue;
        if (same(has, end) ||
            (looked && has.size > end.size && has.at[end.size] == '\t' && same((Piece){ has.at, end.size }, end))) {
            put_piece(out, line);
            put(out, "\n");
            return 1;
        }
    }
    return 0;
}

/* ID [K [TAB [panel KEY [N [shown]] | find TEXT]]]. A panel in the file without N is about any of the rows with that KEY */
static void put_text(Text *out, Piece asked) {
    Piece id = field(asked, 0), end = behind(asked, 1), nth = field(asked, 5);
    if (put_record(out, id, end, is(field(asked, 3), "find")))
        return;
    if (is(field(asked, 3), "panel") && nth.size && !behind(asked, 6).size &&
        put_record(out, id, (Piece){ end.at, end.size - nth.size - 1 }, 0))
        return;
    put(out, "t\t");
    put_piece(out, id);
    put(out, "\t\t\t");
    if (end.size) {
        put(out, "\t");
        put_piece(out, end);
    }
    put(out, "\n");
}

/* MAX WORDS: how many at the most is not looked at, the file has what is to be said */
static void find(Piece words) {
    Text out = { 0 };
    for (size_t i = 0; i < now.count; i++) {
        if (is(field(now.lines[i], 0), "find") && same(field(now.lines[i], 1), words)) {
            put(&out, out.size ? "\n" : "");
            put_piece(&out, behind(now.lines[i], 2));
        }
    }
    put(&out, out.size ? "" : "0");
    answer("ok", out);
}

/* ---- links to another map ---- */

static unsigned long number(Piece p) {
    char digits[24];
    unescape(digits, sizeof(digits), p);
    return strtoul(digits, 0, 10);
}

/* are they the same place? Lines of a file: if they have one in common. Of any other kind: if the one asked about begins as
 * the one in the map does, as there may be more fields behind than are known */
static int same_place(Piece ours, Piece asked) {
    if (!is(field(ours, 0), "file") || !is(field(asked, 0), "file"))
        return asked.size >= ours.size && same(ours, (Piece){ asked.at, ours.size }) &&
               (asked.size == ours.size || asked.at[ours.size] == '\t');
    int whole_file = !number(field(ours, 2)) || !number(field(asked, 2));
    return same(field(ours, 1), field(asked, 1)) && (whole_file || (number(field(ours, 2)) <= number(field(asked, 3)) &&
                                                                    number(field(asked, 2)) <= number(field(ours, 3))));
}

/* ID [TAB K KEY]: a cell stands for what its node does */
static void is_what(Piece id) {
    Text out = { 0 };
    for (size_t i = 0; i < now.count; i++) {
        if (is(field(now.lines[i], 0), "of") && same(field(now.lines[i], 1), id)) {
            put(&out, out.size ? "\n" : "");
            put_piece(&out, behind(now.lines[i], 2));
        }
    }
    put(&out, out.size ? "" : "none\tit stands for nothing outside this map");
    answer("ok", out);
}

/* MOST, and an address a line. Each node is said once of each address, by the first of its own that is that place */
static void where(Piece asked) {
    Text out = { 0 };
    unsigned long most = number(eat(&asked, '\n')), said = 0, nth = 0;
    int more = 0;
    for (; asked.size; nth++) {
        Piece address = eat(&asked, '\n'), last = { 0 };
        char line[80];
        for (size_t i = 0; i < now.count; i++) {
            Piece ours = now.lines[i];
            if (is(field(ours, 0), "nothing") && same_place(behind(ours, 2), address)) {
                snprintf(line, sizeof(line), "\nnone\t%lu\t", nth);
                put(&out, line);
                put_piece(&out, field(ours, 1));
            }
            if (!is(field(ours, 0), "of") || same(field(ours, 1), last) || !same_place(behind(ours, 2), address))
                continue;
            last = field(ours, 1);
            if (said == most) {
                more = 1;
                continue;
            }
            int first = 1;
            for (size_t before = 0; before < i; before++)
                first &= !(is(field(now.lines[before], 0), "of") && same(field(now.lines[before], 1), last));
            snprintf(line, sizeof(line), "\nat\t%lu\t", nth);
            put(&out, line);
            put_piece(&out, last);
            put(&out, first ? "\t1" : "\t1\tthrough");
            said++;
        }
    }
    Text all = { 0 };
    put(&all, more ? "1" : "0");
    put_piece(&all, (Piece){ out.at, out.size });
    answer("ok", all);
}

/* MOST: how many there are, and the first so many */
static void paths(Piece asked) {
    Text list = { 0 }, all = { 0 };
    unsigned long most = number(asked), count = 0;
    char head[40];
    for (size_t i = 0; i < now.count; i++) {
        if (!is(field(now.lines[i], 0), "path") || count++ >= most)
            continue;
        put(&list, "\n");
        put_piece(&list, field(now.lines[i], 1));
    }
    snprintf(head, sizeof(head), "%lu", count);
    put(&all, head);
    put_piece(&all, (Piece){ list.at, list.size });
    answer("ok", all);
}

/* OP ARGUMENTS, as the map has it */
static void edit(Piece op) {
    for (size_t i = 0; i < now.count; i++) {
        Piece what = field(now.lines[i], 1), says = field(now.lines[i], 2);
        char *plain = room_for(what.size + 1);
        unescape(plain, what.size + 1, what);
        if (!is(field(now.lines[i], 0), "edit") || !is(op, plain))
            continue;
        plain = room_for(says.size + 1);
        unescape(plain, says.size + 1, says);
        unescape(next, sizeof(next), field(now.lines[i], 3));
        read_map(&now);
        answer_text("ok", plain);
        return;
    }
    answer_text("ok", "0\t\tthe map says nothing of this edit\t");
}

/* WORD, and an address on the next line */
static void do_word(Piece word) {
    for (size_t i = 0; i < now.count; i++) {
        Piece line = now.lines[i], says = field(line, 2);
        if (!is(field(line, 0), "does") || !same(field(line, 1), word))
            continue;
        char *plain = room_for(says.size + 1);
        unescape(plain, says.size + 1, says);
        unescape(next, sizeof(next), field(line, 3));
        answer_text("ok", plain);
        return;
    }
    answer_text("no", "nothing of that word is done here");
}

/* MAP.answer, if it is for this question: 1, and all is said */
static int said_literally(char const *word) {
    Text all = { 0 };
    char *path = beside(".answer");
    if (!place[0] || !read_file(path, &all))
        return 0;
    Piece rest = { all.at, all.size }, head = eat(&rest, '\n');
    if (!is(eat(&head, ' '), word))
        return 0;
    remove(path);
    if (is(head, "gone"))
        exit(0);
    if (is(head, "silent")) {
        while (getchar() != EOF) {
        }
        exit(0);
    }
    be_late();
    int cut = is(head, "cut");
    if (!cut && !is(head, "raw"))
        printf("%.*s\t%llu\n", (int)head.size, head.at, (unsigned long long)rest.size);
    fwrite(rest.at, 1, rest.size, stdout);
    fflush(stdout);
    if (cut)
        exit(0);
    return 1;
}

/* what is asked before `open` says where the map is (hello) is written with that */
static void note_question(char const *word, Text body) {
    static Text asked;
    put(&asked, word);
    put(&asked, "\t");
    size_t from = asked.size;
    put_piece(&asked, (Piece){ body.at, body.size });
    for (size_t i = from; i < asked.size; i++)
        asked.at[i] = asked.at[i] == '\n' ? '|' : asked.at[i];
    put(&asked, "\n");
    if (!place[0])
        return;
    char *path = beside(".asked");
    FILE *f = fopen(path, "rb");
    if (f) {
        fclose(f);
        f = fopen(path, "ab");
    }
    if (f) {
        fwrite(asked.at, 1, asked.size, f);
        fclose(f);
    }
    asked.size = 0;
}

static void places(void) {
    Text list = { 0 };
    if (getenv("TEST_SOURCE_PLACES") && read_file(getenv("TEST_SOURCE_PLACES"), &list))
        answer("ok", list);
    else
        answer_text("no", "not known to the test source");
}

static void hello(void) {
    char const *says = getenv("TEST_SOURCE_HELLO");
    char word[32];
    if (!says) {
        answer_text("ok", "3\ttest-source 1.0");
        return;
    }
    size_t n = strcspn(says, " ");
    snprintf(word, sizeof(word), "%.*s", (int)n, says);
    answer_text(word, says[n] ? says + n + 1 : "");
}

int main(void) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    char head[200];
    if (getenv("TEST_SOURCE_PLACES"))
        snprintf(place, sizeof(place), "%s", getenv("TEST_SOURCE_PLACES"));
    while (fgets(head, sizeof(head), stdin)) {
        size_t n = strcspn(head, "\t");
        size_t size = head[n] ? (size_t)strtoull(head + n + 1, 0, 10) : 0;
        char const *word = head;
        head[n] = 0;
        Text body = { room_for(size), size, size + 1 };
        if (fread(body.at, 1, size, stdin) != size)
            return 1;
        Piece asked = { body.at, body.size };
        if (!strcmp(word, "open"))
            unescape(place, sizeof(place), field(asked, 0));
        note_question(word, body);
        if (said_literally(word)) {
            if (!strcmp(word, "edit"))
                read_map(&now);
            continue;
        }
        if (!strcmp(word, "hello")) {
            hello();
        } else if (!strcmp(word, "places")) {
            places();
        } else if (!strcmp(word, "open")) {
            open_map(asked);
        } else if (!strcmp(word, "refresh")) {
            refresh(asked);
        } else if (!strcmp(word, "index-delta")) {
            index_since(asked);
        } else if (!strcmp(word, "files")) {
            Text out = { 0 };
            while (asked.size) {
                Piece line = eat(&asked, '\n');
                if (line.size)
                    put_text(&out, line);
            }
            answer("ok", out);
        } else if (!strcmp(word, "grain") && grains[0]) {
            unescape(grain, sizeof(grain), field(asked, 0));
            read_map(&now);
            version++; /* (the next index is whole) */
            sent = (Map){ 0 };
            answer_text("ok", "");
        } else if (!strcmp(word, "find")) {
            find(field(asked, 1));
        } else if (!strcmp(word, "is")) {
            is_what(field(asked, 0));
        } else if (!strcmp(word, "where")) {
            where(asked);
        } else if (!strcmp(word, "paths")) {
            paths(asked);
        } else if (!strcmp(word, "do")) {
            do_word(eat(&asked, '\n'));
        } else if (!strcmp(word, "edit")) {
            edit(eat(&asked, '\n'));
        } else if (!strcmp(word, "quit")) {
            return 0;
        } else {
            answer_text("no", "not known to the test source");
        }
    }
    return 0;
}
