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

#include "../../src/base/base_types.h"
#include "../../src/base/base_arena.h"
#include "../../src/base/base_string.h"
#include "../../src/os/os.h"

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
    Cap_Skip,    /* @skip        the definition at this node is not one after all; nor is a mention there one */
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
    b32 anon, private, skip, seq, member, open;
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

internal void sort_(void *v, usize count, usize size, int (*cmp)(void const *, void const *)) {
    if (count > 1)
        qsort(v, count, size, cmp);
}

internal void vec_grow(Arena *arena, void **v, u32 *cap, usize size) {
    u32 ncap = *cap ? *cap * 2 : 64;
    void *grown = ArenaPush(arena, size * ncap);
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
         * query file can serve several versions (write both spellings). */
        u8 *kept = (u8 *)ArenaPushAligned(arena, src.size * 2 + 16, 1);
        usize kept_n = 0, at = 0;
        while (at < src.size) {
            /* one top-level form: up to where the brackets close */
            usize start = at;
            i32 depth = 0;
            b32 any = b_false;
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
                        any = b_true;
                        while (at < src.size && src.str[at] != '\n' && src.str[at] != ';')
                            at++;
                        break;
                    }
                    continue;
                }
                if (c == '(' || c == '[') {
                    depth++;
                    any = b_true;
                }
                if (c == ')' || c == ']')
                    depth--;
                at++;
                if (any && depth <= 0) {
                    /* captures and quantifiers after the closing bracket belong to it */
                    while (at < src.size && src.str[at] != '\n' && src.str[at] != '(' && src.str[at] != '[' &&
                           src.str[at] != ';')
                        at++;
                    break;
                }
            }
            String8 form = Str8Substr(src, start, at);
            u32 e_at;
            TSQueryError e = TSQueryErrorNone;
            TSQuery *one = any ? ts_query_new(l.lang, (char *)form.str, (u32)form.size, &e_at, &e) : 0;
            if (one || !any) {
                MemCopy(kept + kept_n, form.str, form.size);
                kept_n += form.size;
            } else if (getenv("LOPAN_DEBUG"))
                fprintf(stderr, "lopan-ts: %.*s: a pattern this grammar does not know is left out:%.*s\n",
                        Str8Expand(scm), Str8Expand(form));
            if (one)
                ts_query_delete(one);
            kept[kept_n++] = '\n';
        }
        src = Str8(kept, kept_n);
        l.query = ts_query_new(l.lang, (char *)src.str, (u32)src.size, &err_at, &err);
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

internal int cmp_def(void const *a, void const *b) {
    Def const *x = a, *y = b;
    if (x->byte0 != y->byte0)
        return x->byte0 < y->byte0 ? -1 : 1;
    if (x->byte1 != y->byte1)
        return x->byte1 > y->byte1 ? -1 : 1;
    return (x->pattern > y->pattern) - (x->pattern < y->pattern);
}

internal int cmp_ref(void const *a, void const *b) {
    Ref const *x = a, *y = b;
    if (x->byte != y->byte)
        return x->byte < y->byte ? -1 : 1;
    return (x->pattern > y->pattern) - (x->pattern < y->pattern);
}

internal int cmp_u32(void const *a, void const *b) {
    u32 x = *(u32 const *)a, y = *(u32 const *)b;
    return (x > y) - (x < y);
}

internal int cmp_local(void const *a, void const *b) {
    Local const *x = a, *y = b;
    return Str8Cmp(x->name, y->name);
}

internal int cmp_lines(void const *a, void const *b) {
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
    g_line_first = (u32 *)ArenaPush(arena, sizeof(u32) * (n + 1));
    g_line_last = (u32 *)ArenaPush(arena, sizeof(u32) * (n + 1));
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

internal void scan_file(Arena *arena, Lang *l, TSParser *parser, TSQueryCursor *cursor, String8 path, String8 text) {
    TSTree *tree = ts_parser_parse_string(parser, 0, (char *)text.str, (u32)text.size);
    if (!tree)
        return;
    TSNode root = ts_tree_root_node(tree);

    Defs defs = { 0 };
    Refs refs = { 0 };
    Locals locals = { 0 };
    Ranges scopes = { 0 };
    LineRanges qualified = { 0 };
    Ranges privates = { 0 }, skips = { 0 }, members = { 0 }, opens = { 0 }, publics = { 0 };
    VEC(String8) public_names = { 0 };
    VEC(String8) modules = { 0 };
    LineRanges docs = { 0 };
    typedef struct {
        u32 byte, line;
        String8 name;
    } Alias;
    VEC(Alias) aliases = { 0 };
    typedef struct {
        u32 byte0, byte1, line, col;
        String8 cls;
    } Paint;
    VEC(Paint) paints = { 0 };
    typedef struct {
        u32 line;
        String8 target, raw, alias;
        b32 passed, qualified, text;
    } Import;
    VEC(Import) imports = { 0 };
    VEC(String8) passed_on = { 0 };

    ts_query_cursor_exec(cursor, l->query, root);
    TSQueryMatch m;
    while (ts_query_cursor_next_match(cursor, &m)) {
        if (!predicates_hold(l, text, &m))
            continue;
        Def *def = 0;
        u32 ref_at = 0xffffffffu;
        String8 object = { 0 };
        u32 import_at = 0xffffffffu;
        String8 import_alias = { 0 };
        String8 name = { 0 }, label = { 0 };
        u32 name_byte = 0xffffffffu, name_line = 0, name_col = 0;
        for (u32 i = 0; i < m.capture_count; i++) {
            TSNode n = m.captures[i].node;
            Cap *c = &l->caps[m.captures[i].index];
            u32 b0 = ts_node_start_byte(n), b1 = ts_node_end_byte(n);
            TSPoint p0 = ts_node_start_point(n);
            switch (c->kind) {
            case Cap_Def:
                def = vec_push(arena, &defs, Def);
                MemZero(def, sizeof(*def));
                def->node = n;
                def->byte0 = b0;
                def->byte1 = b1;
                def->line0 = p0.row + 1;
                def->line1 = last_line(n);
                def->pattern = m.pattern_index;
                def->kind = c->arg;
                break;
            case Cap_Name:
                name = node_text(text, n);
                name_byte = b0;
                name_line = p0.row + 1;
                name_col = p0.column + 1;
                while (name.size > 1 && name.str[name.size - 1] == ':')
                    name.size--; /* a label is named without its colon */
                break;
            case Cap_Label:
                label = label.size ? Str8Cat3(arena, label, Str8Lit(" "), node_text(text, n)) : node_text(text, n);
                break;
            case Cap_Private: {
                Range *r = vec_push(arena, &privates, Range);
                r->byte0 = b0;
                r->byte1 = b1;
            } break;
            case Cap_Module: {
                String8 raw = node_text(text, n);
                u8 *buf = (u8 *)ArenaPushAligned(arena, raw.size + 1, 1);
                for (usize k = 0; k < raw.size; k++)
                    buf[k] = raw.str[k] == '.' ? '/' : raw.str[k];
                if (raw.size)
                    *vec_push(arena, &modules, String8) = Str8(buf, raw.size);
            } break;
            case Cap_Public:
                if (Str8Match(c->arg, Str8Lit("name")))
                    *vec_push(arena, &public_names, String8) = node_text(text, n);
                else {
                    Range *r = vec_push(arena, &publics, Range);
                    r->byte0 = b0;
                    r->byte1 = b1;
                }
                break;
            case Cap_Skip: {
                Range *r = vec_push(arena, &skips, Range);
                r->byte0 = b0;
                r->byte1 = b1;
            } break;
            case Cap_Member: {
                Range *r = vec_push(arena, &members, Range);
                r->byte0 = b0;
                r->byte1 = b1;
            } break;
            case Cap_Open: {
                Range *r = vec_push(arena, &opens, Range);
                r->byte0 = b0;
                r->byte1 = b1;
            } break;
            case Cap_Scope: {
                Range *r = vec_push(arena, &scopes, Range);
                r->byte0 = b0;
                r->byte1 = b1;
            } break;
            case Cap_Alias: {
                Alias *a = vec_push(arena, &aliases, Alias);
                a->byte = b0;
                a->line = p0.row + 1;
                a->name = node_text(text, n);
            } break;
            case Cap_Ref: {
                Ref *r = vec_push(arena, &refs, Ref);
                r->byte = b0;
                r->line = p0.row + 1;
                r->col = p0.column + 1;
                r->pattern = m.pattern_index;
                r->type = c->arg;
                r->name = node_text(text, n);
                /* @ref.call.member: the name after a dot */
                r->member = b_false;
                usize dot = Str8FindByte(r->type, '.');
                if (dot != STR8_NOT_FOUND) {
                    r->member = Str8Match(Str8Skip(r->type, dot + 1), Str8Lit("member"));
                    r->type = Str8Prefix(r->type, dot);
                }
                r->object = Str8(0, 0);
                ref_at = refs.count - 1;
            } break;
            case Cap_Object:
                /* the name alone: some grammars give `M.` for the M of M.name */
                object = node_text(text, n);
                while (object.size && (object.str[object.size - 1] == '.' || object.str[object.size - 1] == ':'))
                    object.size--;
                break;
            case Cap_Qualified: {
                Lines *q = vec_push(arena, &qualified, Lines);
                q->line0 = p0.row + 1;
                q->line1 = last_line(n);
            } break;
            case Cap_Scan: {
                u32 line = p0.row + 1, col = p0.column + 1;
                for (u32 k = b0; k < b1;) {
                    u8 ch = text.str[k];
                    if (ch == '\n') {
                        line++;
                        col = 1;
                        k++;
                        continue;
                    }
                    if (ch == '"' || ch == '\'') {
                        u32 q = k + 1;
                        while (q < b1 && text.str[q] != ch && text.str[q] != '\n')
                            q += text.str[q] == '\\' ? 2 : 1;
                        if (q < b1 && text.str[q] == ch)
                            q++;
                        col += q - k;
                        k = q;
                        continue;
                    }
                    if (ident_start(ch)) {
                        u32 q = k;
                        while (q < b1 && ident_char(text.str[q]))
                            q++;
                        Ref *r = vec_push(arena, &refs, Ref);
                        r->byte = k;
                        r->line = line;
                        r->col = col;
                        r->pattern = m.pattern_index;
                        r->type = c->arg;
                        r->name = Str8Substr(text, k, q);
                        r->member = b_false;
                        r->object = Str8(0, 0);
                        col += q - k;
                        k = q;
                        continue;
                    }
                    if (ch >= '0' && ch <= '9') { /* 0x1f, 10u: not names */
                        while (k < b1 && ident_char(text.str[k])) {
                            k++;
                            col++;
                        }
                        continue;
                    }
                    k++;
                    col++;
                }
            } break;
            case Cap_Import:
            case Cap_Export: {
                String8 raw = node_text(text, n);
                if (Str8Match(c->arg, Str8Lit("alias"))) {
                    import_alias = raw;
                    break;
                }
                if (Str8Match(c->arg, Str8Lit("name"))) {
                    *vec_push(arena, &passed_on, String8) = raw;
                    break;
                }
                String8 target = strip_quotes(raw);
                if (Str8Match(c->arg, Str8Lit("module"))) {
                    u8 *buf = (u8 *)ArenaPushAligned(arena, target.size + 1, 1);
                    for (usize k = 0; k < target.size; k++)
                        buf[k] = target.str[k] == '.' ? '/' : target.str[k];
                    target = Str8(buf, target.size);
                }
                if (target.size) {
                    import_at = imports.count;
                    Import *im = vec_push(arena, &imports, Import);
                    im->line = p0.row + 1;
                    im->target = target;
                    im->raw = raw;
                    im->alias = Str8(0, 0);
                    im->passed = c->kind == Cap_Export;
                    im->qualified = b_false;
                    im->text = Str8Match(c->arg, Str8Lit("text"));
                }
            } break;
            case Cap_Doc: {
                Lines *d = vec_push(arena, &docs, Lines);
                d->line0 = p0.row + 1;
                d->line1 = last_line(n);
            } break;
            case Cap_Paint: {
                Paint *pt = vec_push(arena, &paints, Paint);
                pt->byte0 = b0;
                pt->byte1 = b1;
                pt->line = p0.row + 1;
                pt->col = p0.column + 1;
                pt->cls = c->arg;
            } break;
            case Cap_Local: {
                Local *lc = vec_push(arena, &locals, Local);
                lc->byte0 = b0;
                lc->byte1 = b1;
                lc->name = node_text(text, n);
            } break;
            case Cap_None:
                break;
            }
        }
        if (ref_at != 0xffffffffu)
            refs.v[ref_at].object = object;
        if (import_at != 0xffffffffu && import_alias.size)
            imports.v[import_at].alias = import_alias;
        if (def) {
            def->name_byte = name_byte;
            def->name_line = name_line;
            def->name_col = name_col;
            if (name.size)
                def->name = name;
            else if (label.size) {
                def->name = label;
                def->anon = b_true;
            } else
                def->anon = b_true;
        }
    }

    /* definitions: one per syntax node, minus the skipped */
    sort_(defs.v, defs.count, sizeof(Def), cmp_def);
    u32 kept = 0;
    for (u32 i = 0; i < defs.count; i++) {
        Def *d = &defs.v[i];
        if (kept && defs.v[kept - 1].byte0 == d->byte0 && defs.v[kept - 1].byte1 == d->byte1)
            continue;
        for (u32 k = 0; k < skips.count; k++)
            if (skips.v[k].byte0 == d->byte0 && skips.v[k].byte1 == d->byte1)
                d->skip = b_true;
        if (d->skip)
            continue;
        for (u32 k = 0; k < privates.count; k++)
            if (privates.v[k].byte0 == d->byte0 && privates.v[k].byte1 == d->byte1)
                d->private = b_true;
        for (u32 k = 0; k < members.count; k++)
            if (members.v[k].byte0 == d->byte0 && members.v[k].byte1 == d->byte1)
                d->member = b_true;
        for (u32 k = 0; k < opens.count; k++)
            if (opens.v[k].byte0 == d->byte0 && opens.v[k].byte1 == d->byte1)
                d->open = b_true;
        defs.v[kept++] = *d;
    }
    defs.count = kept;

    /* a file that says what it exports keeps the rest of its top-level
     * definitions (those inside no other) to itself */
    if (publics.count || public_names.count) {
        for (u32 i = 0; i < defs.count; i++) {
            Def *d = &defs.v[i];
            b32 top = b_true;
            for (u32 k = 0; k < defs.count && top; k++)
                if (k != i && defs.v[k].byte0 <= d->byte0 && d->byte1 <= defs.v[k].byte1 &&
                    (defs.v[k].byte0 != d->byte0 || defs.v[k].byte1 != d->byte1))
                    top = b_false;
            if (!top || d->private)
                continue;
            b32 pub = b_false;
            for (u32 k = 0; k < publics.count && !pub; k++)
                pub = publics.v[k].byte0 <= d->byte0 && d->byte1 <= publics.v[k].byte1;
            for (u32 k = 0; k < public_names.count && !pub; k++)
                pub = Str8Match(public_names.v[k], d->name);
            if (!pub)
                d->private = b_true;
        }
    }

    /* a definition starts at the comment directly above it */
    sort_(docs.v, docs.count, sizeof(Lines), cmp_lines);
    for (u32 i = 0; i < defs.count; i++) {
        Def *d = &defs.v[i];
        for (;;) {
            u32 lo = 0, hi = docs.count;
            while (lo < hi) {
                u32 mid = (lo + hi) / 2;
                if (docs.v[mid].line1 < d->line0 - 1)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            if (lo == docs.count || docs.v[lo].line1 != d->line0 - 1 || docs.v[lo].line0 >= d->line0)
                break;
            /* not a comment at the end of a line of code */
            b32 own_line = b_true;
            for (u32 k = 0; k < i && own_line; k++)
                if (defs.v[k].line1 >= docs.v[lo].line0 && defs.v[k].line0 < docs.v[lo].line0 &&
                    defs.v[k].line1 < d->line0)
                    own_line = defs.v[k].line1 < docs.v[lo].line0;
            if (!own_line)
                break;
            d->line0 = docs.v[lo].line0;
        }
    }

    /* an open definition runs on to the line before the next definition
     * (or the end of the file), less the blank lines at its end */
    {
        u32 total_lines = 1;
        for (usize k = 0; k < text.size; k++)
            if (text.str[k] == '\n')
                total_lines++;
        if (text.size && text.str[text.size - 1] == '\n')
            total_lines--;
        for (u32 i = 0; i < defs.count; i++) {
            Def *d = &defs.v[i];
            if (!d->open)
                continue;
            u32 until = total_lines;
            for (u32 k = i + 1; k < defs.count; k++)
                if (defs.v[k].line0 > d->line1) {
                    until = defs.v[k].line0 - 1;
                    break;
                }
            /* back over blank lines */
            usize at = 0;
            u32 line = 1;
            u32 last_code = d->line1;
            for (usize k = 0; k <= text.size && line <= until; k++) {
                if (k == text.size || text.str[k] == '\n') {
                    if (line > d->line1) {
                        b32 blank = b_true;
                        for (usize q = at; q < k; q++)
                            if (text.str[q] != ' ' && text.str[q] != '\t' && text.str[q] != '\r')
                                blank = b_false;
                        if (!blank)
                            last_code = line;
                    }
                    line++;
                    at = k + 1;
                }
            }
            if (last_code > d->line1)
                d->line1 = last_code;
        }
    }

    u32 top_count = defs.count;
    if (l->grain >= 1) {
        line_table(arena, text);
        for (u32 i = 0; i < top_count; i++) {
            Def d = defs.v[i];
            blocks(arena, l, text, &defs, d.node, d.line0, d.line1);
        }
    }

    /* each definition's parent (the nearest one around it): for finding the
     * innermost definition around a byte, from the last one that starts before it */
    u32 *dparent = (u32 *)ArenaPush(arena, sizeof(u32) * (top_count + 1));
    {
        u32 stack[256], depth = 0;
        for (u32 k = 0; k < top_count; k++) {
            while (depth && defs.v[stack[depth - 1]].byte1 <= defs.v[k].byte0)
                depth--;
            dparent[k] = depth ? stack[depth - 1] : 0xffffffffu;
            if (depth < ArrayCount(stack))
                stack[depth++] = k;
        }
    }
    /* a mention is dropped when it is the name being defined, or a local name */
    for (u32 i = 0; i < locals.count; i++) {
        Local *lc = &locals.v[i];
        u32 at = lc->byte0, best0 = 0, best1 = 0;
        b32 found = b_false;
        for (u32 k = 0; k < scopes.count; k++) {
            Range *s = &scopes.v[k];
            if (s->byte0 <= at && at < s->byte1 && (!found || s->byte1 - s->byte0 < best1 - best0)) {
                best0 = s->byte0;
                best1 = s->byte1;
                found = b_true;
            }
        }
        if (!found) {
            /* the innermost definition around it: a parameter of a method is the
             * method's, not the whole class's */
            u32 lo = 0, hi = top_count;
            while (lo < hi) {
                u32 mid = (lo + hi) / 2;
                if (defs.v[mid].byte0 <= at)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            u32 k = lo ? lo - 1 : 0xffffffffu;
            while (k != 0xffffffffu && defs.v[k].byte1 <= at)
                k = dparent[k];
            if (k != 0xffffffffu) {
                best0 = defs.v[k].byte0;
                best1 = defs.v[k].byte1;
                found = b_true;
            }
        }
        if (found) {
            lc->byte0 = best0;
            lc->byte1 = best1;
        } else {
            lc->byte0 = lc->byte1 = 0;
        }
    }
    /* where names of definitions and aliases are written, sorted */
    u32 *own = (u32 *)ArenaPush(arena, sizeof(u32) * (top_count + aliases.count + 1));
    u32 own_count = 0;
    for (u32 k = 0; k < top_count; k++)
        if (defs.v[k].name_byte != 0xffffffffu)
            own[own_count++] = defs.v[k].name_byte;
    for (u32 k = 0; k < aliases.count; k++)
        own[own_count++] = aliases.v[k].byte;
    sort_(own, own_count, sizeof(u32), cmp_u32);
    sort_(locals.v, locals.count, sizeof(Local), cmp_local);
    sort_(refs.v, refs.count, sizeof(Ref), cmp_ref);

    printf("f\t");
    put_field(path);
    printf("\n");
    for (u32 i = 0; i < modules.count; i++) {
        printf("m\t");
        put_field(modules.v[i]);
        printf("\n");
    }
    for (u32 i = 0; i < defs.count; i++) {
        Def *d = &defs.v[i];
        printf("d\t");
        put_field(d->kind);
        printf("\t%u\t%u\t", d->line0, d->line1);
        put_field(d->name);
        printf("\t%s%s%s%s", d->anon ? "a" : "", d->private ? "p" : "", d->seq ? "s" : "", d->member ? "m" : "");
        if (d->name_line)
            printf("\t%u\t%u", d->name_line, d->name_col);
        printf("\n");
    }
    for (u32 i = 0; i < aliases.count; i++) {
        printf("a\t%u\t", aliases.v[i].line);
        put_field(aliases.v[i].name);
        printf("\n");
    }
    for (u32 i = 0; i < refs.count; i++) {
        Ref *r = &refs.v[i];
        if (i && refs.v[i - 1].byte == r->byte)
            continue;
        b32 drop = b_false;
        /* @skip on the very node: not a mention, whatever else caught it */
        for (u32 k = 0; k < skips.count && !drop; k++)
            drop = skips.v[k].byte0 == r->byte;
        if (drop)
            continue;
        /* names of definitions and aliases are captured as mentions too */
        {
            u32 lo = 0, hi = own_count;
            while (lo < hi) {
                u32 mid = (lo + hi) / 2;
                if (own[mid] < r->byte)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            drop = lo < own_count && own[lo] == r->byte;
        }
        if (!drop && locals.count) {
            u32 lo = 0, hi = locals.count;
            while (lo < hi) {
                u32 mid = (lo + hi) / 2;
                if (Str8Cmp(locals.v[mid].name, r->name) < 0)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            for (; lo < locals.count && Str8Match(locals.v[lo].name, r->name) && !drop; lo++)
                drop = locals.v[lo].byte0 <= r->byte && r->byte < locals.v[lo].byte1;
        }
        if (drop)
            continue;
        printf("r\t");
        put_field(r->type);
        printf("\t%u\t%u\t", r->line, r->col);
        put_field(r->name);
        /* what it is written after, when that is a plain name: x of x.name */
        if (r->member || r->object.size)
            printf("\t%s", r->member ? "m" : "");
        if (r->object.size) {
            printf("\t");
            put_field(r->object);
        }
        printf("\n");
    }
    /* colours, a record per line a node covers */
    for (u32 i = 0; i < paints.count; i++) {
        Paint *pt = &paints.v[i];
        u32 line = pt->line, col = pt->col, at = pt->byte0;
        while (at < pt->byte1) {
            u32 end = at;
            while (end < pt->byte1 && text.str[end] != '\n')
                end++;
            u32 len = end - at;
            while (len && text.str[at + len - 1] == '\r')
                len--;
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
    /* an import is passed on when the file exports its module, or the name it gave it */
    for (u32 i = 0; i < imports.count; i++)
        for (u32 k = 0; k < passed_on.count && !imports.v[i].passed; k++)
            imports.v[i].passed =
                Str8Match(passed_on.v[k], imports.v[i].raw) || Str8Match(passed_on.v[k], imports.v[i].alias);
    for (u32 i = 0; i < imports.count; i++)
        for (u32 k = 0; k < qualified.count; k++)
            if (qualified.v[k].line0 <= imports.v[i].line && imports.v[i].line <= qualified.v[k].line1)
                imports.v[i].qualified = b_true;
    for (u32 i = 0; i < imports.count; i++) {
        /* one pattern with the alias and one without may both have matched it */
        b32 again = b_false, passed = imports.v[i].passed, qual = imports.v[i].qualified, as_text = imports.v[i].text;
        String8 alias = imports.v[i].alias;
        for (u32 k = 0; k < imports.count; k++) {
            if (k == i || imports.v[k].line != imports.v[i].line ||
                !Str8Match(imports.v[k].target, imports.v[i].target))
                continue;
            if (k < i)
                again = b_true;
            passed = passed || imports.v[k].passed;
            qual = qual || imports.v[k].qualified;
            as_text = as_text || imports.v[k].text;
            if (!alias.size)
                alias = imports.v[k].alias;
        }
        if (again)
            continue;
        /* qualified without a name of its own: its names are written after the module's */
        if (qual && !alias.size)
            alias = imports.v[i].raw;
        printf("i\t%u\t", imports.v[i].line);
        put_field(imports.v[i].target);
        if (passed || qual || as_text || alias.size)
            printf("\t%s%s%s", passed ? "x" : "", qual ? "q" : "", as_text ? "t" : "");
        if (alias.size) {
            printf("\t");
            put_field(alias);
        }
        printf("\n");
    }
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
