/*
 * lopan-ts: the tree-sitter frontend, a lopan plugin.
 *
 *   lopan-ts LANG [--grain def|block]      paths on stdin, one per line
 *   lopan-ts LANG --serve                       the same, staying for more
 *
 * It knows no language. A language is two files in lopan's language
 * directory: LANG.so, a tree-sitter grammar, and LANG.scm, a tree-sitter
 * query that says which syntax nodes are definitions, references and
 * imports (docs/frontends.md lists the capture names). For each path it
 * prints what the query found, in the frontend protocol (same document).
 *
 * The language directory is $LOPAN_HOME, else `lang` next to this
 * program, else ../share/lopan from it.
 */

#include "../../src/base_types.h"
#include "../../src/base_string.h"
#include "../../src/os.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tree_sitter/api.h>

/* what a capture name means */
typedef enum {
    Cap_None,    /* @_anything: only for predicates */
    Cap_Def,     /* @def.KIND    a definition; the node is its extent */
    Cap_Name,    /* @name        its name, resolvable from elsewhere */
    Cap_Label,   /* @label       its name on the map only (an instance, a test) */
    Cap_Private, /* @private     the definition at this node is not visible outside its file */
    Cap_Public,  /* @public      the definition at this node is seen from other files (export, pub);
                       @public.name a name the file exports (an export list). A file that says either
                       of something keeps the rest of its top-level definitions to itself */
    Cap_Member,  /* @member      the definition at this node is a member of something (a method) */
    Cap_Entry, /* @entry       the definition at this node is called from outside the code (at the start, by a test runner) */
    Cap_Skip, /* @skip        the definition at this node is not one after all; nor is a mention there one */
    Cap_Open, /* @open        the definition at this node runs on to the next definition (a label, a lemma and its proof) */
    Cap_Alias,     /* @alias       another name for the definition around it */
    Cap_Ref,       /* @ref.TYPE    a mention of a name */
    Cap_Scan,      /* @scan.TYPE   unparsed text: every identifier in it is a mention */
    Cap_Import,    /* @import.path, @import.module; @import.alias: the name it is given here */
    Cap_Export,    /* @export.path, @export.module: an import passed on to whoever imports this file;
                       @export.name: the module, or the alias of one, that is passed on */
    Cap_Doc,       /* @doc         a comment; one directly above a definition belongs to it */
    Cap_Paint,     /* @paint.CLASS how to colour this node: comment, string, number, keyword, type */
    Cap_Local,     /* @local       a name bound here (parameter, local variable) */
    Cap_Scope,     /* @scope       where such names end */
    Cap_Qualified, /* @qualified   the import on this node's line gives its names only through its alias */
    Cap_Object,    /* @object      in a pattern with a @ref: what the name is written after (x in x.name) */
    Cap_Module,    /* @module.name the module or package this file says it is (dots become slashes) */
} CapKind;

typedef struct {
    CapKind kind;
    String8 arg;
} Cap;

typedef struct {
    TSNode node;
    u32 byte0, byte1, line0, line1, pattern, name_byte, name_line, name_col;
    String8 kind, name;
    b32 anon, private, skip, seq, member, open, entry;
} Def;

typedef struct {
    u32 byte, line, col, pattern;
    String8 type, name, object;
    b32 member;
} Ref;
typedef struct {
    u32 byte0, byte1;
    String8 name;
} Local;
typedef struct {
    u32 byte0, byte1;
} Range;
typedef struct {
    u32 line0, line1;
} Lines;

#define VEC(T)                                                                                                         \
    struct {                                                                                                           \
        T *v;                                                                                                          \
        u32 count, cap;                                                                                                \
    }
#define vec_push(arena, vec, T)                                                                                        \
    ((vec)->count == (vec)->cap ? vec_grow((arena), (void **)&(vec)->v, &(vec)->cap, sizeof(T)) : (void)0,             \
     &(vec)->v[(vec)->count++])

internal void vec_grow(Arena *arena, void **v, u32 *cap, usize size) {
    u32 ncap = *cap ? *cap * 2 : 64;
    void *grown = ArenaPushNoZero(arena, size * ncap);
    if (*cap)
        MemCopy(grown, *v, size * *cap);
    *v = grown;
    *cap = ncap;
}

typedef VEC(Def) Defs;
typedef VEC(Ref) Refs;
typedef VEC(Local) Locals;
typedef VEC(Range) Ranges;
typedef VEC(Lines) LineRanges;

typedef struct {
    const TSLanguage *lang;
    TSQuery *query;
    Cap *caps;
    u32 grain; /* 0 def, 1 block */
} Lang;

internal void die(char const *fmt, String8 a, String8 b) {
    fprintf(stderr, "lopan-ts: ");
    fprintf(stderr, fmt, Str8Expand(a), Str8Expand(b));
    fprintf(stderr, "\n");
    exit(1);
}

internal String8 exe_dir(Arena *arena) {
    String8 exe = OS_ExePath(arena);
    return Str8PathDir(exe);
}

internal String8 find_home(Arena *arena, String8 lang) {
    String8 tried[3];
    u32 n = 0;
    char *env = getenv("LOPAN_HOME");
    if (env && *env)
        tried[n++] = Str8C(env);
    String8 dir = exe_dir(arena);
    tried[n++] = Str8PathJoin(arena, dir, Str8Lit("lang"));
    tried[n++] = Str8PathJoin(arena, dir, Str8Lit("../share/lopan"));
    for (u32 i = 0; i < n; i++) {
        String8 scm = Str8F(arena, "%.*s/%.*s.scm", Str8Expand(tried[i]), Str8Expand(lang));
        if (OS_StatPath(scm).kind == OS_Kind_File)
            return tried[i];
    }
    if (getenv("LOPAN_DEBUG"))
        fprintf(stderr, "lopan-ts: no %.*s.scm in $LOPAN_HOME, lang/ or ../share/lopan next to lopan-ts\n",
                Str8Expand(lang));
    exit(3);
    return Str8(0, 0);
}

/* one top-level form of a query file: from `start` up to where its
 * brackets close, with the captures and quantifiers after them; `any`
 * if it has a pattern at all (not only comments) */
typedef struct {
    usize start, end;
    b32 any, dropped;
} QueryForm;

internal QueryForm next_form(String8 src, usize at) {
    QueryForm f = { .start = at };
    i32 depth = 0;
    while (at < src.size) {
        u8 c = src.str[at];
        if (c == ';') {
            while (at < src.size && src.str[at] != '\n')
                at++;
            continue;
        }
        if (c == '"') {
            at++;
            while (at < src.size && src.str[at] != '"')
                at += src.str[at] == '\\' ? 2 : 1;
            at++;
            /* a string at the top is a form of its own: "if" @paint.keyword */
            if (depth == 0) {
                f.any = b_true;
                while (at < src.size && src.str[at] != '\n' && src.str[at] != ';')
                    at++;
                break;
            }
            continue;
        }
        if (c == '(' || c == '[') {
            depth++;
            f.any = b_true;
        }
        if (c == ')' || c == ']')
            depth--;
        at++;
        if (f.any && depth <= 0) {
            /* captures and quantifiers after the closing bracket belong to it */
            while (at < src.size && src.str[at] != '\n' && src.str[at] != '(' && src.str[at] != '[' &&
                   src.str[at] != ';')
                at++;
            break;
        }
    }
    f.end = Min(at, src.size);
    return f;
}

internal Lang load_lang(Arena *arena, String8 name) {
    Lang l = { 0 };
    String8 home = find_home(arena, name);
    String8 so = Str8F(arena, "%.*s/%.*s.so", Str8Expand(home), Str8Expand(name));
    String8 scm = Str8F(arena, "%.*s/%.*s.scm", Str8Expand(home), Str8Expand(name));
    void *lib = OS_LibOpen(so);
    if (!lib) {
        /* not installed is not an error: exit 3 tells lopan to show these
         * files as text and not to ask again */
        if (getenv("LOPAN_DEBUG"))
            fprintf(stderr, "lopan-ts: no grammar %.*s (%s)\n", Str8Expand(so), OS_LibError());
        exit(3);
    }
    char *sym = Str8CStr(arena, Str8F(arena, "tree_sitter_%.*s", Str8Expand(name)));
    const TSLanguage *(*fn)(void) = (const TSLanguage *(*)(void))OS_LibSymbol(lib, sym);
    if (!fn)
        die("%.*s has no %.*s", so, Str8C(sym));
    l.lang = fn();

    String8 src = OS_FileRead(arena, scm);
    u32 err_at = 0;
    TSQueryError err = TSQueryErrorNone;
    l.query = ts_query_new(l.lang, (char *)src.str, (u32)src.size, &err_at, &err);
    if (!l.query && (err == TSQueryErrorNodeType || err == TSQueryErrorField || err == TSQueryErrorStructure)) {
        /* Grammars change between versions: a node is renamed, a field
         * added. A pattern this grammar does not know is left out, so one
         * query file can serve several versions (write both spellings).
         * The error says where: the form there goes, and the rest is
         * compiled again, once for each such form (compiling each form
         * alone took seconds for a big grammar) */
        u32 count = 0, cap = 64;
        QueryForm *forms = PushArray(arena, QueryForm, cap);
        for (usize at = 0; at < src.size;) {
            if (count == cap) {
                QueryForm *more = PushArray(arena, QueryForm, cap * 2);
                MemCopy(more, forms, sizeof(*forms) * count);
                forms = more;
                cap *= 2;
            }
            forms[count] = next_form(src, at);
            at = forms[count].end;
            count++;
        }
        u8 *kept = (u8 *)ArenaPushAlignedNoZero(arena, src.size + count + 16, 1);
        usize *where = PushArray(arena, usize, count + 1); /* each form's place in what is compiled */
        for (u32 tries = 0; tries <= count && !l.query; tries++) {
            usize kept_n = 0;
            for (u32 k = 0; k < count; k++) {
                where[k] = kept_n;
                if (forms[k].dropped)
                    continue;
                MemCopy(kept + kept_n, src.str + forms[k].start, forms[k].end - forms[k].start);
                kept_n += forms[k].end - forms[k].start;
                kept[kept_n++] = '\n';
            }
            l.query = ts_query_new(l.lang, (char *)kept, (u32)kept_n, &err_at, &err);
            if (l.query)
                src = Str8(kept, kept_n);
            if (l.query || !(err == TSQueryErrorNodeType || err == TSQueryErrorField || err == TSQueryErrorStructure))
                break;
            /* the form the error is in */
            u32 bad = count;
            for (u32 k = 0; k < count && bad == count; k++)
                if (!forms[k].dropped && forms[k].any && err_at >= where[k] &&
                    err_at < where[k] + (forms[k].end - forms[k].start) + 1)
                    bad = k;
            if (bad == count)
                break;
            forms[bad].dropped = b_true;
            if (getenv("LOPAN_DEBUG"))
                fprintf(stderr, "lopan-ts: %.*s: a pattern this grammar does not know is left out:%.*s\n",
                        Str8Expand(scm), (int)(forms[bad].end - forms[bad].start), (char *)src.str + forms[bad].start);
        }
        if (!l.query)
            src = Str8(kept, 0); /* for the line in the message below: none */
    }
    if (!l.query) {
        u32 line = 1;
        for (u32 i = 0; i < err_at && i < src.size; i++)
            if (src.str[i] == '\n')
                line++;
        char const *what[] = { "", "syntax", "node type", "field", "capture", "structure", "language" };
        fprintf(stderr, "lopan-ts: %.*s:%u: bad query (%s)\n", Str8Expand(scm), line, what[err]);
        exit(1);
    }

    u32 n = ts_query_capture_count(l.query);
    l.caps = PushArray(arena, Cap, n ? n : 1);
    for (u32 i = 0; i < n; i++) {
        u32 len;
        char const *p = ts_query_capture_name_for_id(l.query, i, &len);
        String8 s = Str8(p, len);
        usize dot = Str8FindByte(s, '.');
        String8 head = dot == STR8_NOT_FOUND ? s : Str8Prefix(s, dot);
        String8 arg = dot == STR8_NOT_FOUND ? Str8(0, 0) : Str8Skip(s, dot + 1);
        Cap *c = &l.caps[i];
        c->arg = arg;
        if (s.size && s.str[0] == '_')
            c->kind = Cap_None;
        else if (Str8Match(head, Str8Lit("def")))
            c->kind = Cap_Def;
        else if (Str8Match(head, Str8Lit("name")))
            c->kind = Cap_Name;
        else if (Str8Match(head, Str8Lit("label")))
            c->kind = Cap_Label;
        else if (Str8Match(head, Str8Lit("private")))
            c->kind = Cap_Private;
        else if (Str8Match(head, Str8Lit("public")))
            c->kind = Cap_Public;
        else if (Str8Match(head, Str8Lit("member")))
            c->kind = Cap_Member;
        else if (Str8Match(head, Str8Lit("entry")))
            c->kind = Cap_Entry;
        else if (Str8Match(head, Str8Lit("skip")))
            c->kind = Cap_Skip;
        else if (Str8Match(head, Str8Lit("open")))
            c->kind = Cap_Open;
        else if (Str8Match(head, Str8Lit("alias")))
            c->kind = Cap_Alias;
        else if (Str8Match(head, Str8Lit("ref")))
            c->kind = Cap_Ref;
        else if (Str8Match(head, Str8Lit("scan")))
            c->kind = Cap_Scan;
        else if (Str8Match(head, Str8Lit("import")))
            c->kind = Cap_Import;
        else if (Str8Match(head, Str8Lit("export")))
            c->kind = Cap_Export;
        else if (Str8Match(head, Str8Lit("doc")))
            c->kind = Cap_Doc;
        else if (Str8Match(head, Str8Lit("paint")))
            c->kind = Cap_Paint;
        else if (Str8Match(head, Str8Lit("local")))
            c->kind = Cap_Local;
        else if (Str8Match(head, Str8Lit("scope")))
            c->kind = Cap_Scope;
        else if (Str8Match(head, Str8Lit("qualified")))
            c->kind = Cap_Qualified;
        else if (Str8Match(head, Str8Lit("object")))
            c->kind = Cap_Object;
        else if (Str8Match(head, Str8Lit("module")))
            c->kind = Cap_Module;
        else
            die("%.*s: unknown capture @%.*s", scm, s);
        if ((c->kind == Cap_Def || c->kind == Cap_Ref || c->kind == Cap_Scan || c->kind == Cap_Import ||
             c->kind == Cap_Export) &&
            !arg.size)
            die("%.*s: @%.*s needs a kind after a dot", scm, s);
    }
    return l;
}

/* ---- predicates: #eq? #not-eq? #any-of? #not-any-of? #match? #not-match? ---- */

internal String8 node_text(String8 text, TSNode n) {
    return Str8Substr(text, ts_node_start_byte(n), ts_node_end_byte(n));
}

internal b32 capture_text(String8 text, TSQueryMatch *m, u32 id, String8 *out) {
    for (u32 i = 0; i < m->capture_count; i++)
        if (m->captures[i].index == id) {
            *out = node_text(text, m->captures[i].node);
            return b_true;
        }
    return b_false;
}

/* ---- #match?: a small regular expression matcher ----
 *
 * What the queries use of the extended syntax, without the system's regex
 * (Windows has none): ^ $ . [abc] [a-z] [^...] \x, groups with ( | ),
 * and * + ? after a character, a class or a group. Like regexec, a match
 * may start anywhere in the subject. */

typedef struct ReNext ReNext;
/* what is left to match after a group: [p, e), then up. A group under * or +
 * also says where its inside is (bp, be) and where this round of it began */
struct ReNext {
    u8 const *p, *e;
    ReNext const *up;
    u8 const *bp, *be, *at;
};
typedef struct {
    u8 const *start, *end;
    u32 steps;
} ReCtx;

internal b32 re_seq(ReCtx *c, u8 const *p, u8 const *e, u8 const *s, ReNext const *k);

/* the end of the atom at p: one character, an escape, a class or a group */
internal u8 const *re_atom_end(u8 const *p, u8 const *e) {
    if (*p == '\\')
        return Min(p + 2, e);
    if (*p == '[') {
        u8 const *q = p + 1;
        if (q < e && *q == '^')
            q++;
        if (q < e && *q == ']')
            q++;
        while (q < e && *q != ']')
            q += (*q == '\\' && q + 1 < e) ? 2 : 1;
        return Min(q + 1, e);
    }
    if (*p == '(') {
        u32 depth = 0;
        for (u8 const *q = p; q < e; q++) {
            if (*q == '\\') {
                q++;
                continue;
            }
            if (*q == '(')
                depth++;
            else if (*q == ')' && --depth == 0)
                return q + 1;
        }
        return e;
    }
    return p + 1;
}

/* does the one-character atom [p, a) take ch */
internal b32 re_one(u8 const *p, u8 const *a, u8 ch) {
    if (*p == '.')
        return b_true;
    if (*p == '\\')
        return p + 1 < a && p[1] == ch;
    if (*p != '[')
        return *p == ch;
    u8 const *q = p + 1, *end = a - 1; /* end: the closing ] */
    b32 neg = q < end && *q == '^';
    if (neg)
        q++;
    b32 in = b_false;
    for (b32 first = b_true; q < end; first = b_false) {
        u8 lo = *q;
        if (lo == '\\' && q + 1 < end)
            lo = *++q;
        else if (lo == ']' && !first)
            break;
        q++;
        u8 hi = lo;
        if (q + 1 < end && *q == '-') {
            hi = q[1];
            q += 2;
        }
        if (ch >= lo && ch <= hi)
            in = b_true;
    }
    return in != neg;
}

/* the alternatives of [p, e), each followed by k */
internal b32 re_alts(ReCtx *c, u8 const *p, u8 const *e, u8 const *s, ReNext const *k) {
    u8 const *from = p;
    for (u8 const *q = p; q <= e;) {
        if (q == e || *q == '|') {
            if (re_seq(c, from, q, s, k))
                return b_true;
            if (q == e)
                break;
            from = ++q;
            continue;
        }
        q = re_atom_end(q, e);
    }
    return b_false;
}

internal b32 re_seq(ReCtx *c, u8 const *p, u8 const *e, u8 const *s, ReNext const *k) {
    if (++c->steps > 100000)
        return b_false; /* a pattern that backtracks forever matches nothing */
    if (p == e) {
        if (!k)
            return b_true;
        if (k->bp && s != k->at) { /* a round of a repeated group ended: another, or the rest */
            ReNext again = { k->p, k->e, k->up, k->bp, k->be, s };
            if (re_alts(c, k->bp, k->be, s, &again))
                return b_true;
        }
        return re_seq(c, k->p, k->e, s, k->up);
    }
    if (*p == '^')
        return s == c->start && re_seq(c, p + 1, e, s, k);
    if (*p == '$')
        return s == c->end && re_seq(c, p + 1, e, s, k);
    u8 const *a = re_atom_end(p, e);
    u8 q = a < e ? *a : 0;
    b32 quant = q == '*' || q == '+' || q == '?';
    u8 const *rest = quant ? a + 1 : a;
    u32 min = (!quant || q == '+') ? 1 : 0, max = (!quant || q == '?') ? 1 : 0xffffffffu;
    if (*p == '(') {
        u8 const *bp = p + 1, *be = a - 1; /* inside the parentheses */
        ReNext after = { rest, e, k, 0, 0, 0 };
        if (max != 1)
            after.bp = bp, after.be = be, after.at = s;
        if (re_alts(c, bp, be, s, &after))
            return b_true;
        return min == 0 && re_seq(c, rest, e, s, k);
    }
    u32 n = 0;
    while (n < max && s + n < c->end && re_one(p, a, s[n]))
        n++;
    for (;;) {
        if (n < min)
            return b_false;
        if (re_seq(c, rest, e, s + n, k))
            return b_true;
        if (n == 0)
            return b_false;
        n--;
    }
}

internal b32 re_search(String8 pattern, String8 subject) {
    ReCtx c = { subject.str, subject.str + subject.size, 0 };
    u8 const *p = pattern.str, *e = pattern.str + pattern.size;
    for (u8 const *s = c.start;; s++) {
        if (re_alts(&c, p, e, s, 0))
            return b_true;
        if (s == c.end)
            return b_false;
    }
}

internal b32 predicates_hold(Lang *l, String8 text, TSQueryMatch *m) {
    u32 count;
    const TSQueryPredicateStep *s = ts_query_predicates_for_pattern(l->query, m->pattern_index, &count);
    for (u32 i = 0; i < count;) {
        u32 end = i;
        while (end < count && s[end].type != TSQueryPredicateStepTypeDone)
            end++;
        u32 len;
        String8 op = Str8(ts_query_string_value_for_id(l->query, s[i].value_id, &len), 0);
        op.size = len;
        b32 negate = Str8HasPrefix(op, Str8Lit("#not-")) || Str8HasPrefix(op, Str8Lit("not-"));
        if (op.size && op.str[0] == '#')
            op = Str8Skip(op, 1);
        if (negate)
            op = Str8Skip(op, 4);
        String8 subject;
        b32 have = end - i >= 2 && s[i + 1].type == TSQueryPredicateStepTypeCapture &&
                   capture_text(text, m, s[i + 1].value_id, &subject);
        if (have) {
            b32 hit = b_false, known = b_true;
            for (u32 k = i + 2; k < end && !hit; k++) {
                String8 arg;
                if (s[k].type == TSQueryPredicateStepTypeCapture) {
                    if (!capture_text(text, m, s[k].value_id, &arg))
                        continue;
                } else {
                    arg = Str8(ts_query_string_value_for_id(l->query, s[k].value_id, &len), 0);
                    arg.size = len;
                }
                if (Str8Match(op, Str8Lit("eq?")) || Str8Match(op, Str8Lit("any-of?"))) {
                    hit = Str8Match(subject, arg);
                } else if (Str8Match(op, Str8Lit("match?"))) {
                    hit = re_search(arg, subject);
                } else {
                    known = b_false; /* #set! and friends: not a condition */
                }
            }
            if (known && hit == negate)
                return b_false;
        }
        i = end + 1;
    }
    return b_true;
}

/* ---- one file ---- */

internal void put_field(String8 s) {
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        if (c == '\\')
            fputs("\\\\", stdout);
        else if (c == '\t')
            fputs("\\t", stdout);
        else if (c == '\n')
            fputs("\\n", stdout);
        else if (c == '\r')
            fputs("\\r", stdout);
        else
            fputc(c, stdout);
    }
}

internal u32 last_line(TSNode n) {
    TSPoint s = ts_node_start_point(n), e = ts_node_end_point(n);
    return e.column == 0 && e.row > s.row ? e.row : e.row + 1;
}

internal int cmp_def(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Def const *x = a, *y = b;
    if (x->byte0 != y->byte0)
        return x->byte0 < y->byte0 ? -1 : 1;
    if (x->byte1 != y->byte1)
        return x->byte1 > y->byte1 ? -1 : 1;
    return (x->pattern > y->pattern) - (x->pattern < y->pattern);
}

internal int cmp_ref(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Ref const *x = a, *y = b;
    if (x->byte != y->byte)
        return x->byte < y->byte ? -1 : 1;
    return (x->pattern > y->pattern) - (x->pattern < y->pattern);
}

internal int cmp_u32(void const *a, void const *b, void *ctx) {
    (void)ctx;
    u32 x = *(u32 const *)a, y = *(u32 const *)b;
    return (x > y) - (x < y);
}

internal int cmp_local(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Local const *x = a, *y = b;
    return Str8Cmp(x->name, y->name);
}

internal int cmp_lines(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Lines const *x = a, *y = b;
    return (x->line1 > y->line1) - (x->line1 < y->line1);
}

internal b32 ident_start(u8 c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80;
}
internal b32 ident_char(u8 c) {
    return ident_start(c) || (c >= '0' && c <= '9');
}

internal String8 strip_quotes(String8 s) {
    s = Str8Trim(s);
    if (s.size >= 2) {
        u8 a = s.str[0], b = s.str[s.size - 1];
        if ((a == '"' && b == '"') || (a == '\'' && b == '\'') || (a == '<' && b == '>') || (a == '`' && b == '`'))
            s = Str8Substr(s, 1, s.size - 1);
    }
    return s;
}

/* finer grains: the syntax nodes inside a definition that own whole lines */
/* per line of the file being read: where its code starts and ends (bytes) */
internal u32 *g_line_first, *g_line_last, g_line_count;

internal void line_table(Arena *arena, String8 text) {
    u32 n = 1;
    for (usize i = 0; i < text.size; i++)
        if (text.str[i] == '\n')
            n++;
    g_line_first = (u32 *)ArenaPushNoZero(arena, sizeof(u32) * (n + 1));
    g_line_last = (u32 *)ArenaPushNoZero(arena, sizeof(u32) * (n + 1));
    g_line_count = n;
    u32 line = 0;
    usize at = 0;
    for (usize i = 0; i <= text.size; i++) {
        if (i < text.size && text.str[i] != '\n')
            continue;
        usize a = at, b = i;
        while (a < b && (text.str[a] == ' ' || text.str[a] == '\t'))
            a++;
        while (b > a && (text.str[b - 1] == ' ' || text.str[b - 1] == '\t' || text.str[b - 1] == '\r'))
            b--;
        g_line_first[line] = (u32)a;
        g_line_last[line] = (u32)b;
        line++;
        at = i + 1;
    }
}

internal void blocks(Arena *arena, Lang *l, String8 text, Defs *defs, TSNode node, u32 up0, u32 up1) {
    /* a cursor: asking a node for its i-th child costs i steps */
    TSTreeCursor cur = ts_tree_cursor_new(node);
    if (!ts_tree_cursor_goto_first_child(&cur)) {
        ts_tree_cursor_delete(&cur);
        return;
    }
    do {
        TSNode c = ts_tree_cursor_current_node(&cur);
        if (!ts_node_is_named(c))
            continue;
        u32 b0 = ts_node_start_byte(c), b1 = ts_node_end_byte(c);
        TSPoint p0 = ts_node_start_point(c), p1 = ts_node_end_point(c);
        u32 l0 = p0.row + 1, l1 = last_line(c);
        u32 in0 = up0, in1 = up1;
        b32 whole = b1 > b0;
        if (whole) {
            u32 end_row = p1.column == 0 && p1.row > p0.row ? p1.row - 1 : p1.row;
            u32 first = p0.row < g_line_count ? g_line_first[p0.row] : b0;
            u32 last = end_row < g_line_count ? g_line_last[end_row] : b1;
            u32 end = b1;
            while (end < last && (text.str[end] == ';' || text.str[end] == ','))
                end++;
            whole = first == b0 && end == last;
        }
        b32 inside = l0 >= up0 && l1 <= up1 && !(l0 == up0 && l1 == up1);
        if (whole && inside && l1 > l0) {
            Def *d = vec_push(arena, defs, Def);
            MemZero(d, sizeof(*d));
            d->node = c;
            d->byte0 = b0;
            d->byte1 = b1;
            d->line0 = l0;
            d->line1 = l1;
            d->pattern = 0xffff;
            d->name_byte = 0xffffffffu;
            d->kind = Str8C(ts_node_type(c));
            d->anon = b_true;
            d->seq = b_true;
            in0 = l0;
            in1 = l1;
        }
        if (l1 > l0)
            blocks(arena, l, text, defs, c, in0, in1);
    } while (ts_tree_cursor_goto_next_sibling(&cur));
    ts_tree_cursor_delete(&cur);
}

/* ---- reading one file ----
 *
 * The query is run over the file's syntax tree, and what its captures
 * caught is gathered into a Scan. Then, step by step: the definitions are
 * settled, given their comments and their extent, the local names are tied
 * to where they live, and everything is written out as lopan's records. */

typedef struct {
    u32 byte, line;
    String8 name;
} Alias;

typedef struct {
    u32 byte0, byte1, line, col;
    String8 cls;
} Paint;

typedef struct {
    u32 line;
    String8 target, raw, alias;
    b32 passed, qualified, text;
} Import;

typedef VEC(String8) Names;
typedef VEC(Alias) Aliases;
typedef VEC(Paint) Paints;
typedef VEC(Import) Imports;

#define NOWHERE 0xffffffffu

/* what a file's captures say, and what is worked out from them */
typedef struct {
    Arena *arena;
    Lang *lang;
    String8 text;

    Defs defs;            /* definitions */
    Refs refs;            /* mentions of names */
    Locals locals;        /* names that live inside something: parameters, local variables */
    Ranges scopes;        /* where a local name lives, when the language says (@scope) */
    Ranges privates;      /* definitions marked private */
    Ranges publics;       /* what a file exports, by where it is */
    Names public_names;   /* ... or by name */
    Ranges skips;         /* nodes that are neither definitions nor mentions */
    Ranges members;       /* definitions that belong to a type (a.name finds them) */
    Ranges entries;       /* definitions that something outside the code calls */
    Ranges opens;         /* definitions that run on to the next one (a section, a label) */
    LineRanges qualified; /* lines whose imports are used as module.name */
    LineRanges docs;      /* comments, which belong to the definition below them */
    Names modules;        /* the modules the file declares itself to be */
    Aliases aliases;      /* other names a definition goes by */
    Paints paints;        /* colours */
    Imports imports;
    Names passed_on; /* names the file exports again */

    u32 top_count; /* definitions before the blocks inside them were added */
    u32 *parent;   /* each of those: the definition around it, or NOWHERE */
    u32 *own;      /* where names of definitions and aliases are written, sorted */
    u32 own_count;
} Scan;

internal void range_add(Arena *arena, Ranges *ranges, u32 byte0, u32 byte1) {
    Range *r = vec_push(arena, ranges, Range);
    r->byte0 = byte0;
    r->byte1 = byte1;
}

internal void lines_add(Arena *arena, LineRanges *lines, TSNode n) {
    Lines *x = vec_push(arena, lines, Lines);
    x->line0 = ts_node_start_point(n).row + 1;
    x->line1 = last_line(n);
}

/* a.b.c as a path: a/b/c */
internal String8 dots_to_slashes(Arena *arena, String8 s) {
    u8 *buf = (u8 *)ArenaPushAlignedNoZero(arena, s.size + 1, 1);
    for (usize k = 0; k < s.size; k++) {
        buf[k] = s.str[k] == '.' ? '/' : s.str[k];
    }
    return Str8(buf, s.size);
}

internal Ref *ref_add(Scan *s, u32 byte, u32 line, u32 col, u32 pattern, String8 type, String8 name) {
    Ref *r = vec_push(s->arena, &s->refs, Ref);
    r->byte = byte;
    r->line = line;
    r->col = col;
    r->pattern = pattern;
    r->type = type;
    r->name = name;
    r->member = b_false;
    r->object = Str8(0, 0);
    return r;
}

/* @scan: every name in the node is a mention (a macro's body, a string of code) */
internal void names_in(Scan *s, TSNode n, u32 pattern, String8 type) {
    String8 text = s->text;
    u32 end = ts_node_end_byte(n);
    TSPoint start = ts_node_start_point(n);
    u32 line = start.row + 1;
    u32 col = start.column + 1;

    for (u32 k = ts_node_start_byte(n); k < end;) {
        u8 ch = text.str[k];

        if (ch == '\n') {
            line++;
            col = 1;
            k++;
            continue;
        }

        /* a string: passed over whole */
        if (ch == '"' || ch == '\'') {
            u32 q = k + 1;
            while (q < end && text.str[q] != ch && text.str[q] != '\n') {
                q += text.str[q] == '\\' ? 2 : 1;
            }
            if (q < end && text.str[q] == ch) {
                q++;
            }
            col += q - k;
            k = q;
            continue;
        }

        if (ident_start(ch)) {
            u32 q = k;
            while (q < end && ident_char(text.str[q])) {
                q++;
            }
            ref_add(s, k, line, col, pattern, type, Str8Substr(text, k, q));
            col += q - k;
            k = q;
            continue;
        }

        /* a number (0x1f, 10u): not a name */
        if (ch >= '0' && ch <= '9') {
            while (k < end && ident_char(text.str[k])) {
                k++;
                col++;
            }
            continue;
        }

        k++;
        col++;
    }
}

/* what one match of the query caught, added to the scan */
internal void take_match(Scan *s, TSQueryMatch *m) {
    Arena *arena = s->arena;
    String8 text = s->text;

    Def *def = 0;
    String8 name = { 0 }, label = { 0 };
    u32 name_byte = NOWHERE, name_line = 0, name_col = 0;
    u32 ref_at = NOWHERE;    /* the mention it caught, if any */
    String8 object = { 0 };  /* x, of x.name */
    u32 import_at = NOWHERE; /* the import it caught, if any */
    String8 import_alias = { 0 };

    for (u32 i = 0; i < m->capture_count; i++) {
        TSNode n = m->captures[i].node;
        Cap *c = &s->lang->caps[m->captures[i].index];
        u32 b0 = ts_node_start_byte(n);
        u32 b1 = ts_node_end_byte(n);
        TSPoint p0 = ts_node_start_point(n);

        switch (c->kind) {
        case Cap_Def:
            def = vec_push(arena, &s->defs, Def);
            MemZero(def, sizeof(*def));
            def->node = n;
            def->byte0 = b0;
            def->byte1 = b1;
            def->line0 = p0.row + 1;
            def->line1 = last_line(n);
            def->pattern = m->pattern_index;
            def->kind = c->arg;
            break;

        case Cap_Name:
            name = node_text(text, n);
            name_byte = b0;
            name_line = p0.row + 1;
            name_col = p0.column + 1;
            /* a label is named without its colon */
            while (name.size > 1 && name.str[name.size - 1] == ':') {
                name.size--;
            }
            break;

        case Cap_Label:
            if (label.size) {
                label = Str8Cat3(arena, label, Str8Lit(" "), node_text(text, n));
            } else {
                label = node_text(text, n);
            }
            break;

        case Cap_Private:
            range_add(arena, &s->privates, b0, b1);
            break;

        case Cap_Public:
            if (Str8Match(c->arg, Str8Lit("name"))) {
                *vec_push(arena, &s->public_names, String8) = node_text(text, n);
            } else {
                range_add(arena, &s->publics, b0, b1);
            }
            break;

        case Cap_Skip:
            range_add(arena, &s->skips, b0, b1);
            break;

        case Cap_Member:
            range_add(arena, &s->members, b0, b1);
            break;

        case Cap_Entry:
            range_add(arena, &s->entries, b0, b1);
            break;

        case Cap_Open:
            range_add(arena, &s->opens, b0, b1);
            break;

        case Cap_Scope:
            range_add(arena, &s->scopes, b0, b1);
            break;

        case Cap_Module: {
            String8 raw = node_text(text, n);
            if (raw.size) {
                *vec_push(arena, &s->modules, String8) = dots_to_slashes(arena, raw);
            }
        } break;

        case Cap_Alias: {
            Alias *a = vec_push(arena, &s->aliases, Alias);
            a->byte = b0;
            a->line = p0.row + 1;
            a->name = node_text(text, n);
        } break;

        case Cap_Ref: {
            Ref *r = ref_add(s, b0, p0.row + 1, p0.column + 1, m->pattern_index, c->arg, node_text(text, n));
            /* @ref.call.member: the name after a dot */
            usize dot = Str8FindByte(r->type, '.');
            if (dot != STR8_NOT_FOUND) {
                r->member = Str8Match(Str8Skip(r->type, dot + 1), Str8Lit("member"));
                r->type = Str8Prefix(r->type, dot);
            }
            ref_at = s->refs.count - 1;
        } break;

        case Cap_Object:
            /* the name alone: some grammars give `M.` for the M of M.name */
            object = node_text(text, n);
            while (object.size && (object.str[object.size - 1] == '.' || object.str[object.size - 1] == ':')) {
                object.size--;
            }
            break;

        case Cap_Qualified:
            lines_add(arena, &s->qualified, n);
            break;

        case Cap_Scan:
            names_in(s, n, m->pattern_index, c->arg);
            break;

        case Cap_Import:
        case Cap_Export: {
            String8 raw = node_text(text, n);
            if (Str8Match(c->arg, Str8Lit("alias"))) {
                import_alias = raw;
                break;
            }
            if (Str8Match(c->arg, Str8Lit("name"))) {
                *vec_push(arena, &s->passed_on, String8) = raw;
                break;
            }
            String8 target = strip_quotes(raw);
            if (Str8Match(c->arg, Str8Lit("module"))) {
                target = dots_to_slashes(arena, target);
            }
            if (!target.size) {
                break;
            }
            import_at = s->imports.count;
            Import *im = vec_push(arena, &s->imports, Import);
            im->line = p0.row + 1;
            im->target = target;
            im->raw = raw;
            im->alias = Str8(0, 0);
            im->passed = c->kind == Cap_Export;
            im->qualified = b_false;
            im->text = Str8Match(c->arg, Str8Lit("text"));
        } break;

        case Cap_Doc:
            lines_add(arena, &s->docs, n);
            break;

        case Cap_Paint: {
            Paint *pt = vec_push(arena, &s->paints, Paint);
            pt->byte0 = b0;
            pt->byte1 = b1;
            pt->line = p0.row + 1;
            pt->col = p0.column + 1;
            pt->cls = c->arg;
        } break;

        case Cap_Local: {
            Local *lc = vec_push(arena, &s->locals, Local);
            lc->byte0 = b0;
            lc->byte1 = b1;
            lc->name = node_text(text, n);
        } break;

        case Cap_None:
            break;
        }
    }

    /* the parts of one match that belong together */
    if (ref_at != NOWHERE) {
        s->refs.v[ref_at].object = object;
    }
    if (import_at != NOWHERE && import_alias.size) {
        s->imports.v[import_at].alias = import_alias;
    }
    if (def) {
        def->name_byte = name_byte;
        def->name_line = name_line;
        def->name_col = name_col;
        if (name.size) {
            def->name = name;
        } else {
            /* no name: anonymous, though a label may say what it is */
            def->anon = b_true;
            if (label.size) {
                def->name = label;
            }
        }
    }
}

/* is there a range in `ranges` exactly over d */
internal b32 marks(Ranges *ranges, Def *d) {
    for (u32 k = 0; k < ranges->count; k++) {
        if (ranges->v[k].byte0 == d->byte0 && ranges->v[k].byte1 == d->byte1) {
            return b_true;
        }
    }
    return b_false;
}

/* one definition per syntax node, in order, without the skipped, marked as their captures say */
internal void settle_defs(Scan *s) {
    Defs *defs = &s->defs;
    Sort(defs->v, defs->count, sizeof(Def), cmp_def, 0);
    u32 kept = 0;
    for (u32 i = 0; i < defs->count; i++) {
        Def *d = &defs->v[i];
        b32 same_as_last = kept && defs->v[kept - 1].byte0 == d->byte0 && defs->v[kept - 1].byte1 == d->byte1;
        if (same_as_last) {
            continue;
        }
        if (marks(&s->skips, d)) {
            continue;
        }
        if (marks(&s->privates, d)) {
            d->private = b_true;
        }
        if (marks(&s->members, d)) {
            d->member = b_true;
        }
        if (marks(&s->entries, d)) {
            d->entry = b_true;
        }
        if (marks(&s->opens, d)) {
            d->open = b_true;
        }
        defs->v[kept++] = *d;
    }
    defs->count = kept;
}

/* is definition i inside another one */
internal b32 inside_another(Defs *defs, u32 i) {
    Def *d = &defs->v[i];
    for (u32 k = 0; k < defs->count; k++) {
        Def *o = &defs->v[k];
        b32 around = o->byte0 <= d->byte0 && d->byte1 <= o->byte1;
        b32 same = o->byte0 == d->byte0 && o->byte1 == d->byte1;
        if (k != i && around && !same) {
            return b_true;
        }
    }
    return b_false;
}

internal b32 exported(Scan *s, Def *d) {
    for (u32 k = 0; k < s->publics.count; k++) {
        if (s->publics.v[k].byte0 <= d->byte0 && d->byte1 <= s->publics.v[k].byte1) {
            return b_true;
        }
    }
    for (u32 k = 0; k < s->public_names.count; k++) {
        if (Str8Match(s->public_names.v[k], d->name)) {
            return b_true;
        }
    }
    return b_false;
}

/* does it export the very module it is (`module M (module M, ...)`)? Then all that it defines */
internal b32 exports_itself(Scan *s) {
    for (u32 i = 0; i < s->passed_on.count; i++) {
        String8 passed = dots_to_slashes(s->arena, s->passed_on.v[i]);
        for (u32 k = 0; k < s->modules.count; k++) {
            if (Str8Match(passed, s->modules.v[k])) {
                return b_true;
            }
        }
    }
    return b_false;
}

/* a file that says what it exports keeps the rest of its top-level
 * definitions (those inside no other) to itself */
internal void private_unless_exported(Scan *s) {
    if ((!s->publics.count && !s->public_names.count) || exports_itself(s)) {
        return;
    }
    for (u32 i = 0; i < s->defs.count; i++) {
        Def *d = &s->defs.v[i];
        if (d->private || inside_another(&s->defs, i)) {
            continue;
        }
        if (!exported(s, d)) {
            d->private = b_true;
        }
    }
}

/* the comment that ends on the line just above `line`: its index in docs (sorted), or NOWHERE */
internal u32 comment_above(LineRanges *docs, u32 line) {
    u32 lo = 0, hi = docs->count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (docs->v[mid].line1 < line - 1) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    b32 found = lo < docs->count && docs->v[lo].line1 == line - 1 && docs->v[lo].line0 < line;
    return found ? lo : NOWHERE;
}

/* a definition starts at the comments directly above it (not a comment at
 * the end of the line of code before) */
internal void take_doc_comments(Scan *s) {
    Defs *defs = &s->defs;
    LineRanges *docs = &s->docs;
    Sort(docs->v, docs->count, sizeof(Lines), cmp_lines, 0);
    for (u32 i = 0; i < defs->count; i++) {
        Def *d = &defs->v[i];
        for (;;) {
            u32 c = comment_above(docs, d->line0);
            if (c == NOWHERE) {
                break;
            }
            u32 comment_line = docs->v[c].line0;

            /* is the comment on a line of its own: no earlier definition's code ends on its line
             * (one that is all on that line too: `#define A 1  // a`) */
            b32 own_line = b_true;
            for (u32 k = 0; k < i && own_line; k++) {
                Def *e = &defs->v[k];
                b32 before_d = e->line1 < d->line0;
                b32 ends_on_it = e->line0 <= comment_line && e->line1 == comment_line;
                if (before_d && ends_on_it) {
                    own_line = b_false;
                }
            }
            if (!own_line) {
                break;
            }
            d->line0 = comment_line;
        }
    }
}

internal u32 lines_in(String8 text) {
    u32 lines = 1;
    for (usize k = 0; k < text.size; k++) {
        if (text.str[k] == '\n') {
            lines++;
        }
    }
    if (text.size && text.str[text.size - 1] == '\n') {
        lines--;
    }
    return lines;
}

/* the last line from `from` to `until` with more than blanks on it; `from - 1` if none */
internal u32 last_code_line(String8 text, u32 from, u32 until) {
    usize line_start = 0;
    u32 line = 1;
    u32 last = from - 1;
    for (usize k = 0; k <= text.size && line <= until; k++) {
        b32 line_end = k == text.size || text.str[k] == '\n';
        if (!line_end) {
            continue;
        }
        if (line >= from) {
            b32 blank = b_true;
            for (usize q = line_start; q < k; q++) {
                if (text.str[q] != ' ' && text.str[q] != '\t' && text.str[q] != '\r') {
                    blank = b_false;
                }
            }
            if (!blank) {
                last = line;
            }
        }
        line++;
        line_start = k + 1;
    }
    return last;
}

/* an open definition runs on to the line before the next definition (or
 * the end of the file), less the blank lines at its end */
internal void extend_open_defs(Scan *s) {
    Defs *defs = &s->defs;
    u32 total_lines = lines_in(s->text);
    for (u32 i = 0; i < defs->count; i++) {
        Def *d = &defs->v[i];
        if (!d->open) {
            continue;
        }
        u32 until = total_lines;
        for (u32 k = i + 1; k < defs->count; k++) {
            if (defs->v[k].line0 > d->line1) {
                until = defs->v[k].line0 - 1;
                break;
            }
        }
        u32 last = last_code_line(s->text, d->line1 + 1, until);
        if (last > d->line1) {
            d->line1 = last;
        }
    }
}

/* each top-level definition's parent: the nearest one around it */
internal void find_parents(Scan *s) {
    Defs *defs = &s->defs;
    s->parent = (u32 *)ArenaPushNoZero(s->arena, sizeof(u32) * (s->top_count + 1));
    u32 *stack = PushArrayNoZero(s->arena, u32, s->top_count + 1), depth = 0;
    for (u32 k = 0; k < s->top_count; k++) {
        while (depth && defs->v[stack[depth - 1]].byte1 <= defs->v[k].byte0) {
            depth--;
        }
        s->parent[k] = depth ? stack[depth - 1] : NOWHERE;
        stack[depth++] = k;
    }
}

/* the innermost definition around a byte, or NOWHERE: from the last one
 * that starts before it, out through its parents */
internal u32 def_around(Scan *s, u32 at) {
    Defs *defs = &s->defs;
    u32 lo = 0, hi = s->top_count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (defs->v[mid].byte0 <= at) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    u32 k = lo ? lo - 1 : NOWHERE;
    while (k != NOWHERE && defs->v[k].byte1 <= at) {
        k = s->parent[k];
    }
    return k;
}

/* Each local name gets the bytes it lives in: the smallest @scope around
 * it, else the innermost definition around it (a parameter of a method is
 * the method's, not the whole class's), else nowhere. */
internal void place_locals(Scan *s) {
    for (u32 i = 0; i < s->locals.count; i++) {
        Local *lc = &s->locals.v[i];
        u32 at = lc->byte0;

        b32 found = b_false;
        u32 best0 = 0, best1 = 0;
        for (u32 k = 0; k < s->scopes.count; k++) {
            Range *sc = &s->scopes.v[k];
            b32 around = sc->byte0 <= at && at < sc->byte1;
            b32 smaller = !found || sc->byte1 - sc->byte0 < best1 - best0;
            if (around && smaller) {
                best0 = sc->byte0;
                best1 = sc->byte1;
                found = b_true;
            }
        }
        if (!found) {
            u32 k = def_around(s, at);
            if (k != NOWHERE) {
                best0 = s->defs.v[k].byte0;
                best1 = s->defs.v[k].byte1;
                found = b_true;
            }
        }

        lc->byte0 = found ? best0 : 0;
        lc->byte1 = found ? best1 : 0;
    }
}

/* where the names of definitions and aliases are written (they are caught as mentions too) */
internal void own_names(Scan *s) {
    s->own = (u32 *)ArenaPushNoZero(s->arena, sizeof(u32) * (s->top_count + s->aliases.count + 1));
    s->own_count = 0;
    for (u32 k = 0; k < s->top_count; k++) {
        if (s->defs.v[k].name_byte != NOWHERE) {
            s->own[s->own_count++] = s->defs.v[k].name_byte;
        }
    }
    for (u32 k = 0; k < s->aliases.count; k++) {
        s->own[s->own_count++] = s->aliases.v[k].byte;
    }
    Sort(s->own, s->own_count, sizeof(u32), cmp_u32, 0);
}

internal b32 is_own_name(Scan *s, u32 byte) {
    u32 lo = 0, hi = s->own_count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (s->own[mid] < byte) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < s->own_count && s->own[lo] == byte;
}

/* is r a local name, inside where it lives (locals sorted by name) */
internal b32 is_local(Scan *s, Ref *r) {
    Locals *locals = &s->locals;
    u32 lo = 0, hi = locals->count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (Str8Cmp(locals->v[mid].name, r->name) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    for (; lo < locals->count && Str8Match(locals->v[lo].name, r->name); lo++) {
        if (locals->v[lo].byte0 <= r->byte && r->byte < locals->v[lo].byte1) {
            return b_true;
        }
    }
    return b_false;
}

/* a mention that is not one: @skip on the very node, the name of a definition or alias, a local name */
internal b32 not_a_mention(Scan *s, Ref *r) {
    for (u32 k = 0; k < s->skips.count; k++) {
        if (s->skips.v[k].byte0 == r->byte) {
            return b_true;
        }
    }
    return is_own_name(s, r->byte) || is_local(s, r);
}

internal void write_defs(Scan *s, String8 path) {
    printf("f\t");
    put_field(path);
    printf("\n");
    for (u32 i = 0; i < s->modules.count; i++) {
        printf("m\t");
        put_field(s->modules.v[i]);
        printf("\n");
    }
    for (u32 i = 0; i < s->defs.count; i++) {
        Def *d = &s->defs.v[i];
        printf("d\t");
        put_field(d->kind);
        printf("\t%u\t%u\t", d->line0, d->line1);
        put_field(d->name);
        printf("\t%s%s%s%s%s", d->anon ? "a" : "", d->private ? "p" : "", d->seq ? "s" : "", d->member ? "m" : "",
               d->entry ? "e" : "");
        if (d->name_line) {
            printf("\t%u\t%u", d->name_line, d->name_col);
        }
        printf("\n");
    }
    for (u32 i = 0; i < s->aliases.count; i++) {
        printf("a\t%u\t", s->aliases.v[i].line);
        put_field(s->aliases.v[i].name);
        printf("\n");
    }
}

internal void write_refs(Scan *s) {
    for (u32 i = 0; i < s->refs.count; i++) {
        Ref *r = &s->refs.v[i];
        b32 same_place_as_last = i && s->refs.v[i - 1].byte == r->byte;
        if (same_place_as_last || not_a_mention(s, r)) {
            continue;
        }
        printf("r\t");
        put_field(r->type);
        printf("\t%u\t%u\t", r->line, r->col);
        put_field(r->name);
        /* what it is written after, when that is a plain name: x of x.name */
        if (r->member || r->object.size) {
            printf("\t%s", r->member ? "m" : "");
        }
        if (r->object.size) {
            printf("\t");
            put_field(r->object);
        }
        printf("\n");
    }
}

/* colours, a record per line a node covers */
internal void write_paints(Scan *s) {
    String8 text = s->text;
    for (u32 i = 0; i < s->paints.count; i++) {
        Paint *pt = &s->paints.v[i];
        u32 line = pt->line, col = pt->col, at = pt->byte0;
        while (at < pt->byte1) {
            u32 end = at;
            while (end < pt->byte1 && text.str[end] != '\n') {
                end++;
            }
            u32 len = end - at;
            while (len && text.str[at + len - 1] == '\r') {
                len--;
            }
            if (len) {
                printf("p\t");
                put_field(pt->cls);
                printf("\t%u\t%u\t%u\n", line, col, len);
            }
            at = end + 1;
            line++;
            col = 1;
        }
    }
}

internal void write_imports(Scan *s) {
    Imports *imports = &s->imports;

    /* an import is passed on when the file exports its module, or the name it gave it */
    for (u32 i = 0; i < imports->count; i++) {
        Import *im = &imports->v[i];
        for (u32 k = 0; k < s->passed_on.count && !im->passed; k++) {
            im->passed = Str8Match(s->passed_on.v[k], im->raw) || Str8Match(s->passed_on.v[k], im->alias);
        }
    }
    for (u32 i = 0; i < imports->count; i++) {
        Import *im = &imports->v[i];
        for (u32 k = 0; k < s->qualified.count; k++) {
            if (s->qualified.v[k].line0 <= im->line && im->line <= s->qualified.v[k].line1) {
                im->qualified = b_true;
            }
        }
    }

    for (u32 i = 0; i < imports->count; i++) {
        Import *im = &imports->v[i];

        /* one pattern with the alias and one without may both have matched it: written once, with what each knew */
        b32 again = b_false;
        b32 passed = im->passed, qual = im->qualified, as_text = im->text;
        String8 alias = im->alias;
        for (u32 k = 0; k < imports->count; k++) {
            Import *other = &imports->v[k];
            b32 same = k != i && other->line == im->line && Str8Match(other->target, im->target);
            if (!same) {
                continue;
            }
            if (k < i) {
                again = b_true;
            }
            passed = passed || other->passed;
            qual = qual || other->qualified;
            as_text = as_text || other->text;
            if (!alias.size) {
                alias = other->alias;
            }
        }
        if (again) {
            continue;
        }

        /* qualified without a name of its own: its names are written after the module's */
        if (qual && !alias.size) {
            alias = im->raw;
        }

        printf("i\t%u\t", im->line);
        put_field(im->target);
        if (passed || qual || as_text || alias.size) {
            printf("\t%s%s%s", passed ? "x" : "", qual ? "q" : "", as_text ? "t" : "");
        }
        if (alias.size) {
            printf("\t");
            put_field(alias);
        }
        printf("\n");
    }
}

internal void scan_file(Arena *arena, Lang *l, TSParser *parser, TSQueryCursor *cursor, String8 path, String8 text) {
    TSTree *tree = ts_parser_parse_string(parser, 0, (char *)text.str, (u32)text.size);
    if (!tree) {
        return;
    }
    Scan s = { .arena = arena, .lang = l, .text = text };

    /* what the query catches */
    ts_query_cursor_exec(cursor, l->query, ts_tree_root_node(tree));
    TSQueryMatch m;
    while (ts_query_cursor_next_match(cursor, &m)) {
        if (predicates_hold(l, text, &m)) {
            take_match(&s, &m);
        }
    }

    /* the definitions, as they will be written */
    settle_defs(&s);
    private_unless_exported(&s);
    take_doc_comments(&s);
    extend_open_defs(&s);

    /* finer grains: the blocks inside each definition */
    s.top_count = s.defs.count;
    if (l->grain >= 1) {
        line_table(arena, text);
        for (u32 i = 0; i < s.top_count; i++) {
            Def d = s.defs.v[i];
            blocks(arena, l, text, &s.defs, d.node, d.line0, d.line1);
        }
    }

    /* which mentions are not mentions */
    find_parents(&s);
    place_locals(&s);
    own_names(&s);
    Sort(s.locals.v, s.locals.count, sizeof(Local), cmp_local, 0);
    Sort(s.refs.v, s.refs.count, sizeof(Ref), cmp_ref, 0);

    write_defs(&s, path);
    write_refs(&s);
    write_paints(&s);
    write_imports(&s);
    ts_tree_delete(tree);
}

/* a path from the list: scanned if it is a file */
internal void scan_path(Arena *arena, Lang *l, TSParser *parser, TSQueryCursor *cursor, String8 path) {
    ArenaClear(arena);
    if (OS_StatPath(path).kind != OS_Kind_File)
        return;
    scan_file(arena, l, parser, cursor, path, OS_FileRead(arena, path));
}

int main(int argc, char **argv) {
    Arena *arena = ArenaAlloc(GB(1));
    String8 lang_name = { 0 };
    u32 grain = 0;
    b32 serve = b_false;
    String8 tree_of = { 0 };
    for (int i = 1; i < argc; i++) {
        String8 a = Str8C(argv[i]);
        if (Str8Match(a, Str8Lit("--grain")) && i + 1 < argc) {
            String8 g = Str8C(argv[++i]);
            if (Str8Match(g, Str8Lit("def")))
                grain = 0;
            else if (Str8Match(g, Str8Lit("block")))
                grain = 1;
            else
                die("unknown grain %.*s (def, block)%.*s", g, Str8Lit(""));
        } else if (Str8Match(a, Str8Lit("--version"))) {
            printf("lopan-ts " LOPAN_VERSION "\n");
            return 0;
        } else if (Str8Match(a, Str8Lit("--serve")))
            serve = b_true;
        else if (Str8Match(a, Str8Lit("--tree")) && i + 1 < argc)
            tree_of = Str8C(argv[++i]);
        else if (!lang_name.size)
            lang_name = a;
        else
            die("unexpected argument %.*s%.*s", a, Str8Lit(""));
    }
    if (!lang_name.size) {
        fprintf(stderr,
                "usage: lopan-ts LANG [--grain def|block] [--serve]   (paths on stdin)\n"
                "       lopan-ts LANG --tree FILE                         the syntax tree, to write queries against\n");
        return 2;
    }
    Lang l = load_lang(arena, lang_name);
    l.grain = grain;
    TSParser *parser = ts_parser_new();
    if (!ts_parser_set_language(parser, l.lang))
        die("the grammar %.*s was built for another tree-sitter%.*s", lang_name, Str8Lit(""));
    TSQueryCursor *cursor = ts_query_cursor_new();
    if (tree_of.size) {
        String8 text = OS_FileRead(arena, tree_of);
        TSTree *tree = ts_parser_parse_string(parser, 0, (char *)text.str, (u32)text.size);
        char *s = ts_node_string(ts_tree_root_node(tree));
        /* one node a line, indented by depth: easier to read than one long line */
        int depth = 0;
        for (char *c = s; *c; c++) {
            if (*c == '(') {
                if (c != s) {
                    putchar('\n');
                    for (int k = 0; k < depth; k++)
                        fputs("  ", stdout);
                }
                depth++;
            }
            if (*c == ')')
                depth--;
            putchar(*c);
        }
        putchar('\n');
        free(s);
        return 0;
    }

    static char out_buf[1 << 16];
    setvbuf(stdout, out_buf, _IOFBF, sizeof(out_buf));
    printf("lopan-front\t1\n");

    Arena *file_arena = ArenaAlloc(GB(4));
    if (serve) {
        /* stay: batches of paths, each ended by an empty line and answered
         * with the records and then a line that is a dot */
        char line[8192];
        while (fgets(line, sizeof(line), stdin)) {
            String8 path = Str8C(line);
            while (path.size && (path.str[path.size - 1] == '\n' || path.str[path.size - 1] == '\r'))
                path.size--;
            if (!path.size) {
                printf(".\n");
                fflush(stdout);
                continue;
            }
            scan_path(file_arena, &l, parser, cursor, path);
        }
    } else {
        String8 paths = OS_ReadAll(arena, OS_STDIN);
        while (paths.size) {
            String8 path = Str8Eat(&paths, '\n');
            if (!path.size)
                continue;
            scan_path(file_arena, &l, parser, cursor, path);
        }
    }
    fflush(stdout);
    ts_query_cursor_delete(cursor);
    ts_parser_delete(parser);
    ts_query_delete(l.query);
    return 0;
}
