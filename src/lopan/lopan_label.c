#include "lopan.h"

/*
 * Label jobs: what an outside tool (an LLM) is asked to name.
 *
 * A job is a directory or a file without a label written for its current
 * hash. It is printed as a few plain lines the tool can paste into a
 * prompt:
 *
 *     @job src/base/base_arena.c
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

#define LABEL_MAX_CHILDREN 60

internal void one_line(Out *o, String8 s) {
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        OutStr(o, (c == '\n' || c == '\r' || c == '\t') ? Str8Lit(" ") : Str8(&s.str[i], 1));
    }
}

void Label_Jobs(Index *ix, String8 kind, Out *o) {
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        b32 is_dir = Str8Match(n->kind, Str8Lit("dir")), is_file = Str8Match(n->kind, Str8Lit("file"));
        if (!is_dir && !is_file) continue;
        if (kind.size && !Str8Match(kind, n->kind)) continue;
        if (n->label.size && !n->label_stale) continue;
        if (is_file && !n->line1) continue;             /* nothing to read */

        OutStr(o, Str8Lit("@job ")); one_line(o, n->id);
        OutStr(o, Str8Lit("\nhash ")); OutStr(o, n->hash);
        OutStr(o, Str8Lit("\nkind ")); OutStr(o, n->kind);
        OutStr(o, Str8Lit("\nname ")); one_line(o, n->name);
        OutStr(o, Str8Lit("\n"));
        String8 head = Idx_Attr(ix, i, Str8Lit("head"));
        if (head.size) { OutStr(o, Str8Lit("head ")); one_line(o, head); OutStr(o, Str8Lit("\n")); }
        u32 shown = 0;
        for (u32 c = n->first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling) {
            Node *ch = &ix->nodes[c];
            if (!ch->name.size) continue;
            if (shown++ == LABEL_MAX_CHILDREN) { OutF(o, "has ... %u more\n", n->child_count - LABEL_MAX_CHILDREN); break; }
            OutStr(o, Str8Lit("has ")); OutStr(o, ch->kind);
            OutStr(o, Str8Lit(" "));    one_line(o, ch->name);
            if (ch->label.size) { OutStr(o, Str8Lit(": ")); one_line(o, ch->label); }
            OutStr(o, Str8Lit("\n"));
        }
        OutStr(o, Str8Lit("\n"));
    }
}
