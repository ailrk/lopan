#include "lopan.h"

/*
 * Labels: a sentence per file and directory, from a labeller.
 *
 * A labeller is anything that reads jobs and answers with `l` records:
 * an LLM behind a script, a model of another kind, or a few rules. lopan
 * does the rest: it says what needs a label (a node without one written
 * for its current hash), runs the labeller on the files and then on the
 * directories (which can then be named from their files' labels), and
 * keeps only answers to what was asked. One labeller is built in, `head`:
 * the first sentence of the comment a file starts with.
 *
 * Label jobs: what the labeller is asked to name.
 *
 * A job is a directory, a file or a group without a label written for its
 * current hash. It is printed as a few plain lines the tool can paste into a
 * prompt:
 *
 *     @job src/base_arena.c
 *     hash 5f2c...
 *     kind file
 *     name base_arena.c
 *     head Linear allocator over one big virtual reservation ...
 *     has fn ArenaAlloc
 *     has fn ArenaPush
 *
 * `has` lines list the children (with their labels when they have one, so
 * a directory can be named from its files' labels). The tool answers with
 * `l` records carrying the same id and hash (docs/format.md).
 */

#include <stdlib.h>

#define LABEL_MAX_CHILDREN 60
#define LABEL_MAX          96 /* bytes, of a label built in */

internal void one_line(Out *o, String8 s) {
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        OutStr(o, (c == '\n' || c == '\r' || c == '\t') ? Str8Lit(" ") : Str8(&s.str[i], 1));
    }
}

void Label_Jobs(Index *ix, String8 kind, Out *o) {
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        b32 is_dir = n->kind_id == Kind_Dir, is_file = n->kind_id == Kind_File;
        b32 is_group = n->kind_id == Kind_Group;
        if (!is_dir && !is_file && !is_group)
            continue;
        if (kind.size && !Str8Match(kind, n->kind))
            continue;
        if (n->label.size && !n->label_stale)
            continue;
        if (is_file && !n->line1)
            continue; /* nothing to read */

        OutStr(o, Str8Lit("@job "));
        one_line(o, n->id);
        OutStr(o, Str8Lit("\nhash "));
        OutStr(o, n->hash);
        OutStr(o, Str8Lit("\nkind "));
        OutStr(o, n->kind);
        OutStr(o, Str8Lit("\nname "));
        one_line(o, n->name);
        OutStr(o, Str8Lit("\n"));
        String8 head = Idx_Attr(ix, i, Str8Lit("head"));
        if (head.size) {
            OutStr(o, Str8Lit("head "));
            one_line(o, head);
            OutStr(o, Str8Lit("\n"));
        }
        u32 shown = 0;
        for (u32 c = n->first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling) {
            Node *ch = &ix->nodes[c];
            if (!ch->name.size)
                continue;
            if (shown++ == LABEL_MAX_CHILDREN) {
                OutF(o, "has ... %u more\n", n->child_count - LABEL_MAX_CHILDREN);
                break;
            }
            OutStr(o, Str8Lit("has "));
            OutStr(o, ch->kind);
            OutStr(o, Str8Lit(" "));
            one_line(o, ch->name);
            if (ch->label.size) {
                OutStr(o, Str8Lit(": "));
                one_line(o, ch->label);
            }
            OutStr(o, Str8Lit("\n"));
        }
        OutStr(o, Str8Lit("\n"));
    }
}

/* ---- the built-in labeller: what a file says about itself ---- */

internal b32 marker_char(u8 c) {
    return c == '/' || c == '*' || c == '-' || c == '#' || c == '{' || c == '|' || c == '!' || c == ';' || c == '"' ||
           c == '<';
}

/* how a comment starts, and what ends it (0: the line, which can't be told here: a head is all on one) */
typedef struct {
    char const *open, *close;
} CommentKind;

internal CommentKind const comment_kinds[] = {
    { "/*", "*/" }, { "//", 0 },  { "-- ", 0 },      { "{-", "-}" },
    { "# ", 0 },    { ";; ", 0 }, { "<!--", "-->" }, { "\"\"\"", "\"\"\"" },
};

/* what the comment says that a text starts with; empty if it starts with none */
internal String8 opening_comment(String8 text) {
    for (u32 i = 0; i < ArrayCount(comment_kinds); i++) {
        CommentKind const *kind = &comment_kinds[i];
        if (!Str8HasPrefix(text, Str8C(kind->open)))
            continue;
        String8 inside = Str8Skip(text, Str8C(kind->open).size);
        usize end = kind->close ? Str8FindSubstr(inside, Str8C(kind->close)) : STR8_NOT_FOUND;
        return end == STR8_NOT_FOUND ? inside : Str8Prefix(inside, end);
    }
    return Str8(0, 0);
}

/* the full stop, the ! and the ? of Chinese and Japanese, which have no space after them */
internal b32 wide_stop(String8 rest) {
    return Str8HasPrefix(rest, Str8Lit("\xe3\x80\x82")) || Str8HasPrefix(rest, Str8Lit("\xef\xbc\x81")) ||
           Str8HasPrefix(rest, Str8Lit("\xef\xbc\x9f"));
}

/* Where to cut a text that is too long: after a space near its end. Without one, before a wide letter: Chinese and
 * Japanese have no spaces between words. Else after any space; 0 if there is none */
internal usize cut_at_word(String8 text) {
    usize near = text.size * 2 / 3;
    for (usize at = text.size; at > near; at--) {
        if (text.str[at - 1] == ' ')
            return at;
    }
    for (usize at = text.size; at > 0; at--) {
        if (text.str[at - 1] == ' ')
            return at;
        if (Utf8Cells(text.str + at - 1, text.size - (at - 1)) == 2)
            return at - 1;
    }
    return 0;
}

/* the first sentence of the comment a text starts with; empty if there is none */
internal String8 first_sentence(Arena *arena, String8 head) {
    head = Str8Trim(opening_comment(Str8Trim(head)));
    u8 *buf = (u8 *)ArenaPushAlignedNoZero(arena, head.size + 1, 1);
    usize n = 0;
    b32 word_start = b_true;
    for (usize i = 0; i < head.size && n < LABEL_MAX; i++) {
        u8 c = head.str[i];
        if (word_start && marker_char(c)) { /* comment furniture between words */
            usize k = i;
            while (k < head.size && marker_char(head.str[k]))
                k++;
            if (k == head.size || head.str[k] == ' ') {
                i = k;
                continue;
            }
        }
        if (c == ' ') {
            if (n && buf[n - 1] != ' ')
                buf[n++] = ' ';
            word_start = b_true;
            continue;
        }
        if (wide_stop(Str8Skip(head, i)))
            break;
        word_start = b_false;
        buf[n++] = c;
        if ((c == '.' || c == ':') && n > 12 && (i + 1 == head.size || head.str[i + 1] == ' ')) {
            n--;
            break;
        }
    }
    if (n == LABEL_MAX)
        n = cut_at_word(Str8(buf, n));
    while (n && (buf[n - 1] == ' ' || buf[n - 1] == '*' || buf[n - 1] == '/' || buf[n - 1] == '-' || buf[n - 1] == ','))
        n--;
    if (n < 8)
        return Str8(0, 0);
    return Str8(buf, n);
}

internal void label_head(String8 jobs, Out *o) {
    ArenaTemp scratch = ScratchGet(&o->arena, 1);
    String8 id = { 0 }, hash = { 0 };
    while (jobs.size) {
        String8 line = Str8Eat(&jobs, '\n');
        if (Str8HasPrefix(line, Str8Lit("@job ")))
            id = Str8Skip(line, 5);
        else if (Str8HasPrefix(line, Str8Lit("hash ")))
            hash = Str8Skip(line, 5);
        else if (Str8HasPrefix(line, Str8Lit("head ")) && id.size) {
            String8 text = first_sentence(scratch.arena, Str8Skip(line, 5));
            if (text.size) {
                OutStr(o, Str8Lit("l\t"));
                OutField(o, id);
                OutStr(o, Str8Lit("\t"));
                OutStr(o, hash);
                OutStr(o, Str8Lit("\t"));
                OutField(o, text);
                OutStr(o, Str8Lit("\n"));
            }
            id = Str8(0, 0);
        }
    }
    ScratchRelease(scratch);
}

/* ---- running a labeller ---- */

u32 Label_Run(Index *ix, String8 command, String8 cwd, b32 quiet) {
    u32 added = 0;
    /* groups before directories: a directory can then be named from them */
    char const *kinds[] = { "file", "group", "dir" };
    for (u32 pass = 0; pass < ArrayCount(kinds); pass++) {
        Out jobs = OutMake(), answer = OutMake();
        Label_Jobs(ix, Str8C(kinds[pass]), &jobs);
        String8 asked = OutString(&jobs);
        if (!asked.size) {
            ArenaRelease(jobs.arena);
            ArenaRelease(answer.arena);
            continue;
        }
        String8 out;
        if (Str8Match(command, Str8Lit("head"))) {
            label_head(asked, &answer);
            out = OutString(&answer);
        } else {
#if defined(_WIN32)
            String8 argv[] = { Str8Lit("cmd.exe"), Str8Lit("/d"), Str8Lit("/s"), Str8Lit("/c"), command };
#else
            String8 argv[] = { Str8Lit("sh"), Str8Lit("-c"), command };
#endif
            i32 code;
            out = OS_Run(answer.arena, argv, ArrayCount(argv), cwd, asked, b_false, &code);
            if (code != 0) {
                OS_EPrintF("the labeller `%.*s` failed (exit %d)\n", Str8Expand(command), code);
                ArenaRelease(jobs.arena);
                ArenaRelease(answer.arena);
                break;
            }
        }
        /* only answers to what was asked: this node, this version of it */
        u32 got = 0;
        while (out.size) {
            String8 line = Str8Eat(&out, '\n');
            if (line.size && line.str[line.size - 1] == '\r')
                line.size--;
            String8 rec = Str8Eat(&line, '\t');
            if (!Str8Match(rec, Str8Lit("l")))
                continue;
            String8 id = Str8Unescape(ix->arena, Str8Eat(&line, '\t'));
            String8 hash = Str8Eat(&line, '\t');
            String8 text = Str8Trim(Str8Unescape(ix->arena, Str8Eat(&line, '\t')));
            u32 at = Idx_Find(ix, id);
            if (at == NODE_NONE || !text.size || !Str8Match(hash, ix->nodes[at].hash))
                continue;
            if (ix->nodes[at].label.size && !ix->nodes[at].label_stale)
                continue;
            Idx_AddLabel(ix, id, hash, text);
            got++;
        }
        if (!quiet)
            OS_EPrintF("%u %s label%s\n", got, kinds[pass], got == 1 ? "" : "s");
        added += got;
        ArenaRelease(jobs.arena);
        ArenaRelease(answer.arena);
        Idx_Link(ix);
    }
    return added;
}
