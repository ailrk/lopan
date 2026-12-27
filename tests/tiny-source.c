/* tiny-source.c: a map of two boxes for the window to open, spoken as docs/remote.md has it, in C, so that it
 * runs wherever lopan is built (tests/editor-opens.sh). The box `list` has a tab `rows` of two pages: a name and a
 * number a line, the number can be changed; it has a panel, and all of it can be looked through. What a source
 * can do besides is in tests/fake-source.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#define ROWS 6 /* three to a page */

static int number[ROWS] = { 11, 12, 13, 14, 15, 16 };

typedef struct {
    char at[8192];
    size_t size;
} Text;

static void put(Text *t, char const *s) {
    size_t n = strlen(s);
    if (t->size + n + 1 > sizeof(t->at))
        exit(1);
    memcpy(t->at + t->size, s, n + 1);
    t->size += n;
}

/* as a field: a tab, a line's end and a backslash are written as two letters */
static void put_field(Text *t, char const *s) {
    for (; *s; s++) {
        char one[2] = { *s, 0 };
        put(t, *s == '\t' ? "\\t" : *s == '\n' ? "\\n" : *s == '\\' ? "\\\\" : one);
    }
}

static void answer(char const *word, char const *body) {
    printf("%s\t%u\n%s", word, (unsigned)strlen(body), body);
    fflush(stdout);
}

/* the next field of a line, ended where its tab was */
static char *field(char **rest) {
    char *f = *rest, *tab = strchr(f, '\t');
    *rest = tab ? tab + 1 : f + strlen(f);
    if (tab)
        *tab = 0;
    return f;
}

/* one line of the page, and what is said of its two pieces */
static void put_row(Text *text, Text *spans, int line, int row) {
    char s[160];
    snprintf(s, sizeof(s), "row%d  %d\n", row + 1, number[row]);
    put(text, s);
    snprintf(s, sizeof(s), "%d\t1\t4\t\tn%d\tits name\n%d\t7\t2\t3\tv%d\tit is %d\t\tv%d\n", line, row + 1, line, row + 1,
             number[row], row + 1);
    put(spans, s);
}

/* ID K NAME [panel KEY | find TEXT] */
static void page(char *asked) {
    static Text text, spans, out;
    text.size = spans.size = out.size = 0;
    put(&text, "");
    put(&spans, "");
    char ends[400], s[400];
    snprintf(ends, sizeof(ends), "%s", asked);
    char *id = field(&asked);
    int k = atoi(field(&asked));
    field(&asked); /* the tab: there is one */
    char *what = field(&asked), *of = field(&asked);
    if (!strcmp(what, "panel")) {
        snprintf(s, sizeof(s), "about %s\n", of);
        put(&text, s);
    } else if (!strcmp(what, "find")) {
        int row = atoi(of) - 11;
        snprintf(s, sizeof(s), "the numbers that are %s\n", of);
        put(&text, s);
        if (row >= 0 && row < ROWS)
            put_row(&text, &spans, 2, row);
    } else {
        for (int n = 0; n < ROWS / 2; n++)
            put_row(&text, &spans, n + 1, (k - 1) * ROWS / 2 + n);
    }
    put(&out, "t\t");
    put(&out, id);
    put(&out, "\t");
    put_field(&out, text.at);
    put(&out, "\t");
    put_field(&out, spans.at);
    put(&out, "\t\t");
    put(&out, ends + strlen(id) + 1); /* K, and the rest as it was asked */
    put(&out, "\n");
    answer("ok", out.at);
}

/* write EDIT HASH TEXT: a number of two digits */
static void edit(char *op) {
    char s[200];
    char *verb = field(&op), *cell = field(&op);
    field(&op);
    char *to = field(&op);
    int row = cell[0] == 'v' ? atoi(cell + 1) - 1 : -1, n = atoi(to);
    if (strcmp(verb, "write") || row < 0 || row >= ROWS || n < 10 || n > 99) {
        answer("ok", "0\t\ta number from 10 to 99\t");
        return;
    }
    snprintf(s, sizeof(s), "1\twrite\\tv%d\\t\\t%d\t\t", row + 1, number[row]);
    number[row] = n;
    answer("ok", s);
}

int main(void) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    static char head[200], body[4096];
    while (fgets(head, sizeof(head), stdin)) {
        char *rest = head, *word = field(&rest);
        size_t size = (size_t)strtoul(rest, 0, 10);
        if (size >= sizeof(body) || fread(body, 1, size, stdin) != size)
            return 1;
        body[size] = 0;
        if (!strcmp(word, "hello"))
            answer("ok", "3\ttiny 1.0");
        else if (!strcmp(word, "open"))
            answer("ok", "/tiny\ttiny\tlayout-given\t");
        else if (!strcmp(word, "refresh"))
            answer("ok", "0\t0\t0");
        else if (!strcmp(word, "index-delta"))
            answer("ok", "full 1\nlopan\t1\n"
                         "n\t.\t\tdir\th0\t0\t0\ttiny\n"
                         "n\tlist\t.\tbox\th1\t0\t0\tlist\n"
                         "n\tother\t.\tbox\th2\t0\t0\tother\n"
                         "a\tlist\ttabs\trows\\t2\\t\\tpanel find\n"
                         "b\t.\t0.00\t0.00\t100.00\t60.00\t6.00\t0\t0\n"
                         "b\tlist\t4.00\t10.00\t40.00\t20.00\t0.00\t0\t0\n"
                         "b\tother\t50.00\t10.00\t40.00\t20.00\t0.00\t0\t0\n");
        else if (!strcmp(word, "files") && strchr(body, '\t')) {
            body[strcspn(body, "\n")] = 0;
            page(body);
        } else if (!strcmp(word, "files"))
            answer("ok", "");
        else if (!strcmp(word, "edit")) {
            body[strcspn(body, "\n")] = 0;
            edit(body);
        } else if (!strcmp(word, "quit"))
            return 0;
        else
            answer("no", "not known here");
    }
    return 0;
}
