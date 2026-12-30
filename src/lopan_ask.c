#include "lopan.h"
#include <stdlib.h>

/*
 * What a map answers an agent (docs/agents.md): the questions of Ask_Map, as text to be read by a model.
 *
 * It knows of no source and no language: what there is comes from the index, and from the pages a source has (Proj_Page,
 * Proj_Find). An answer is short, since whoever asks pays for each line: ASK_ROWS rows or ASK_BYTES, what matters most first,
 * and a last line with what is missing and how to go on. A source's pages come in the source's order: only it knows what
 * matters there.
 *
 *   [key]          at a line's end: a cell the panel has more on (read with key=...)
 *   -> id          a link, and where it leads
 */

#define LINE_BYTES 600 /* of one line: the rest is counted */
#define LINE_KEYS  3

/* the first `n` bytes of a text at most, never ending inside a character */
internal String8 cut_at(String8 s, usize n) {
    if (s.size <= n)
        return s;
    while (n > 0 && (s.str[n] & 0xc0) == 0x80)
        n--;
    return Str8Prefix(s, n);
}

/* a text as one line, with how much of it was left out */
internal void out_line(Out *o, String8 s, usize most) {
    String8 kept = cut_at(s, most);
    for (usize i = 0; i < kept.size; i++) {
        u8 c = kept.str[i];
        OutStr(o, c == '\n' || c == '\r' || c == '\t' ? Str8Lit(" ") : Str8(&kept.str[i], 1));
    }
    if (kept.size < s.size)
        OutF(o, " (and %llu bytes more)", (unsigned long long)(s.size - kept.size));
}

internal String8 name_of(Node *n) {
    return n->name.size ? n->name : n->id;
}

/* kind, name, id: how every answer names a node */
internal void out_node(Out *o, Node *n) {
    out_line(o, n->kind, 60);
    OutStr(o, Str8Lit("  "));
    out_line(o, name_of(n), 160);
    if (!Str8Match(name_of(n), n->id)) {
        OutStr(o, Str8Lit("  id "));
        out_line(o, n->id, n->id.size); /* (whole, as it is what one asks by; and on this line) */
    }
}

/* `row` put with the rest, if there is room; one there is always, or nobody would get any further */
internal b32 out_row(Out *o, Out *row, b32 first) {
    b32 fits = first || OutString(o).size + OutString(row).size <= ASK_BYTES;
    if (fits)
        OutStr(o, OutString(row));
    ArenaRelease(row->arena);
    return fits;
}

#include "ask_changes.c"

/* the node a question is about; NODE_NONE, said in o, if there is none such */
internal u32 ask_node(Index *ix, MapAsk const *ask, Out *o) {
    if (!Str8Trim(ask->place).size) {
        OutStr(o, Str8Lit("`place` is missing: the id of something on the map, as find or inside give it."));
        return NODE_NONE;
    }
    u32 at = Idx_Find(ix, ask->place);
    if (at == NODE_NONE)
        at = Idx_Find(ix, Str8Trim(ask->place));
    /* the map's root has its name in every answer, and an id that nobody would guess */
    if (at == NODE_NONE && ix->node_count && Str8Match(ix->nodes[0].name, Str8Trim(ask->place)))
        at = 0;
    if (at == NODE_NONE)
        OutF(o, "%.*s is not on this map now. It may have gone since: use find to look for it.",
             Str8Expand(ask->place));
    return at;
}

/* which page or list an answer is a part of */
internal u64 part_of(char const *tool, String8 id, String8 tab, u32 k, MapAsk const *ask) {
    Out o = OutMake();
    OutF(&o, "%s\t%u\t%u\t", tool, k, ask ? ask->nth : 0);
    String8 none = { 0 };
    String8 fields[] = { id, tab, ask ? ask->key : none, ask ? ask->part : none, ask ? ask->words : none };
    for (u32 i = 0; i < ArrayCount(fields); i++) {
        OutField(&o, fields[i]);
        OutStr(&o, Str8Lit("\t"));
    }
    u64 what = Str8Hash(OutString(&o)) | 1;
    ArenaRelease(o.arena);
    return what;
}

/* ---- inside ---- */

typedef struct {
    u32 node;
    b32 has;
    f64 value; /* by which they are put in order */
    String8 word;
    u32 of; /* whose value it is: its own, or that of something in it */
} AskRow;

internal int cmp_row(void const *a, void const *b, void *ctx) {
    b32 lowest = *(b32 const *)ctx;
    AskRow const *x = a, *y = b;
    if (x->has != y->has)
        return x->has ? -1 : 1;
    if (x->value != y->value)
        return (x->value > y->value) != lowest ? -1 : 1;
    return (x->node > y->node) - (x->node < y->node);
}

/* the measures this map has: its layers with a value for a node */
internal void out_measures(Index *ix, Out *o) {
    u32 count = 0;
    for (u32 i = 0; ix->root != NODE_NONE && i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (a->node != ix->root || !Str8HasPrefix(a->key, Str8Lit("layer:")) || Str8Match(a->value, Str8Lit("lines")))
            continue;
        OutF(o, "%s%.*s", count++ ? ", " : "", Str8Expand(Str8Skip(a->key, 6)));
    }
    OutF(o, "%schanges (since you last asked)", count ? ", " : "");
}

internal String8 drawing_of(Index *ix, Arena *arena, String8 layer) {
    return ix->root == NODE_NONE ? Str8(0, 0) : Idx_Attr(ix, ix->root, Str8Cat2(arena, Str8Lit("layer:"), layer));
}

/* Each node's value; and where values are numbers, of one without the first in this order that is in it, and whose that is: what
 * holds others often has none, and who asks is led down to the place */
internal AskRow *values_of(Index *ix, Arena *arena, String8 by, b32 numbers, b32 lowest) {
    AskRow *all = PushArray(arena, AskRow, ix->node_count + 1);
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (a->node == NODE_NONE || !a->value.size || !Str8Match(a->key, by))
            continue;
        all[a->node] = (AskRow){ .has = b_true, .of = a->node, .word = a->value };
        all[a->node].value = strtod(Str8CStr(arena, a->value), 0);
    }
    u32 *order = Idx_PreOrder(ix, arena);
    for (u32 i = ix->node_count; numbers && i-- > 0;) {
        AskRow *r = &all[order[i]];
        u32 parent = ix->nodes[order[i]].parent;
        if (!r->has || parent == NODE_NONE)
            continue;
        AskRow *up = &all[parent];
        b32 own = up->has && up->of == parent;
        if (!own && (!up->has || (lowest ? r->value < up->value : r->value > up->value)))
            *up = *r;
    }
    return all;
}

internal void ask_inside(Project *p, Index *ix, MapAsk const *ask, Seen *seen, Arena *arena, AskPart *part, Out *o) {
    u32 at = ask->place.size ? ask_node(ix, ask, o) : ix->root;
    if (at == NODE_NONE)
        return;
    if (Str8Match(ask->by, Str8Lit("changes"))) {
        Seen_Changes(seen, ix, at, Proj_Grain(p), Proj_Source(p), ask->line, arena, o);
        return;
    }
    String8 drawing = ask->by.size ? drawing_of(ix, arena, ask->by) : Str8(0, 0);
    if (ask->by.size && (!drawing.size || Str8Match(drawing, Str8Lit("lines")))) {
        OutF(o, "Nothing is measured by %.*s on this map. There is: ", Str8Expand(ask->by));
        out_measures(ix, o);
        OutStr(o, Str8Lit("."));
        return;
    }
    Node *n = &ix->nodes[at];
    b32 lowest = Str8Match(drawing, Str8Lit("fade"));
    b32 numbers = lowest || Str8Match(drawing, Str8Lit("tint")) || Str8Match(drawing, Str8Lit("scale"));
    AskRow *all_rows = ask->by.size ? values_of(ix, arena, ask->by, numbers, lowest) : 0;
    AskRow *rows = PushArray(arena, AskRow, n->child_count + 1);
    u32 count = 0;
    for (u32 c = n->first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling) {
        Node *child = &ix->nodes[c];
        AskRow *r = &rows[count++];
        if (all_rows)
            *r = all_rows[c];
        r->node = c;
        if (!all_rows && child->has_box) {
            r->has = b_true;
            r->value = child->w * child->h;
        }
    }
    Sort(rows, count, sizeof(AskRow), cmp_row, &lowest);
    Out all = OutMake();
    for (u32 i = 0; i < count; i++)
        OutF(&all, "%.*s\t%.*s\n", Str8Expand(ix->nodes[rows[i].node].id), Str8Expand(rows[i].word));
    *part = (AskPart){ part_of("inside", n->id, ask->by, 0, 0), Str8Hash(OutString(&all)) };
    ArenaRelease(all.arena);

    out_node(o, n);
    OutF(o, ": %u inside", count);
    if (count > 1 && ask->by.size)
        OutF(o, "; %s %.*s first", lowest ? "lowest" : "highest", Str8Expand(ask->by));
    else if (count > 1)
        OutStr(o, Str8Lit("; the largest box first"));
    /* what the numbers are: only the map's own words say their unit */
    String8 about = Str8(0, 0);
    if (ask->by.size && ix->root != NODE_NONE)
        about = Idx_Attr(ix, ix->root, Str8Cat2(arena, Str8Lit("layer-about:"), ask->by));
    if (count && about.size) {
        OutF(o, " (%.*s: ", Str8Expand(ask->by));
        out_line(o, about, 200);
        OutStr(o, Str8Lit(")"));
    }
    OutStr(o, Str8Lit("\n"));
    u32 k = ask->line > 1 ? Min(ask->line - 1, count) : 0, first = k;
    if (k == count && count)
        OutF(o, "There is no number %u: the last is %u.\n", ask->line, count);
    for (; k < count && k - first < ASK_ROWS; k++) {
        Node *child = &ix->nodes[rows[k].node];
        Out row = OutMake();
        OutStr(&row, Str8Lit("  "));
        out_node(&row, child);
        if (ask->by.size && !rows[k].has)
            OutF(&row, "  no %.*s known", Str8Expand(ask->by));
        else if (ask->by.size) {
            OutF(&row, "  %.*s ", Str8Expand(ask->by));
            out_line(&row, rows[k].word, 80);
            if (rows[k].of != rows[k].node) {
                OutStr(&row, Str8Lit(" (in it: "));
                out_node(&row, &ix->nodes[rows[k].of]);
                OutStr(&row, Str8Lit(")"));
            }
        }
        if (child->label.size) {
            OutStr(&row, Str8Lit("  "));
            out_line(&row, child->label, 100);
        }
        if (child->child_count)
            OutF(&row, "  (%u inside)", child->child_count);
        OutStr(&row, Str8Lit("\n"));
        if (!out_row(o, &row, k == first))
            break;
    }
    if (k < count)
        OutF(o, "and %u more; go on with from=%u\n", count - k, k + 1);
}

/* ---- describe ---- */

typedef struct {
    u32 node, count;
    String8 type;
} AskTie;

internal int cmp_ask_tie(void const *a, void const *b, void *ctx) {
    (void)ctx;
    AskTie const *x = a, *y = b;
    int type = Str8Cmp(x->type, y->type);
    if (type)
        return type;
    if (x->count != y->count)
        return x->count > y->count ? -1 : 1;
    return (x->node > y->node) - (x->node < y->node);
}

internal int cmp_same_tie(void const *a, void const *b, void *ctx) {
    (void)ctx;
    AskTie const *x = a, *y = b;
    int type = Str8Cmp(x->type, y->type);
    return type ? type : (x->node > y->node) - (x->node < y->node);
}

/* is n that node, or in it? */
internal b32 within(Index *ix, u32 n, u32 what) {
    while (n != NODE_NONE && n != what)
        n = ix->nodes[n].parent;
    return n != NODE_NONE;
}

/* its links one way, by type, those with the most first */
internal void out_ties(Index *ix, u32 at, b32 in, Arena *arena, Out *o) {
    AskTie *ties = PushArray(arena, AskTie, ix->edge_count + 1);
    u32 count = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        u32 own = in ? e->dst : e->src, other = in ? e->src : e->dst;
        if (own != NODE_NONE && other != NODE_NONE && within(ix, own, at) && !within(ix, other, at))
            ties[count++] = (AskTie){ other, e->count, e->type };
    }
    Sort(ties, count, sizeof(AskTie), cmp_same_tie, 0);
    u32 kept = 0;
    for (u32 i = 0; i < count; i++) {
        if (kept && ties[kept - 1].node == ties[i].node && Str8Match(ties[kept - 1].type, ties[i].type))
            ties[kept - 1].count += ties[i].count;
        else
            ties[kept++] = ties[i];
    }
    Sort(ties, kept, sizeof(AskTie), cmp_ask_tie, 0);
    for (u32 i = 0; i < kept;) {
        u32 end = i;
        while (end < kept && Str8Match(ties[end].type, ties[i].type))
            end++;
        if (OutString(o).size > ASK_BYTES) {
            OutStr(o, Str8Lit("and links of other types\n"));
            return;
        }
        OutF(o, "%s %.*s (%u):\n", in ? "from others, by" : "to others, by", Str8Expand(ties[i].type), end - i);
        for (u32 k = i; k < end && k - i < 8; k++) {
            OutStr(o, Str8Lit("  "));
            out_node(o, &ix->nodes[ties[k].node]);
            if (ties[k].count > 1)
                OutF(o, "  x%u", ties[k].count);
            OutStr(o, Str8Lit("\n"));
        }
        if (end - i > 8)
            OutF(o, "  and %u more\n", end - i - 8);
        i = end;
    }
}

/* attributes that are for the window, not for who reads them */
internal b32 is_plumbing(Index *ix, String8 key) {
    char const *words[] = { "tabs", "pages", "cols", "bytes", "head", "flow", "scope", "view", "what" };
    for (u32 i = 0; i < ArrayCount(words); i++)
        if (Str8Match(key, Str8C(words[i])))
            return b_true;
    (void)ix;
    /* (offers are for a person's click, and who can't click isn't told of them) */
    char const *leads[] = { "layer", "copy:", "offer:", "mark:" };
    for (u32 i = 0; i < ArrayCount(leads); i++)
        if (Str8HasPrefix(key, Str8C(leads[i])))
            return b_true;
    return b_false;
}

internal void out_tabs(Out *o, Tab const *tabs, u32 count) {
    OutStr(o, Str8Lit("tabs: "));
    for (u32 i = 0; i < count; i++) {
        OutStr(o, i ? Str8Lit("; ") : Str8(0, 0));
        out_line(o, tabs[i].name, TAB_NAME_MAX);
        if (tabs[i].says.size) {
            OutStr(o, Str8Lit(" ("));
            out_line(o, tabs[i].says, 40);
            OutStr(o, Str8Lit(")"));
        }
        if (tabs[i].pages > 1)
            OutF(o, " %u pages", tabs[i].pages);
    }
    OutStr(o, Str8Lit("\n"));
}

internal void ask_describe(Project *p, Index *ix, MapAsk const *ask, Arena *arena, Out *o) {
    u32 at = ask_node(ix, ask, o);
    if (at == NODE_NONE)
        return;
    Node *n = &ix->nodes[at];
    out_node(o, n);
    OutStr(o, Str8Lit("\n"));
    if (n->parent != NODE_NONE) {
        OutStr(o, Str8Lit("in "));
        out_node(o, &ix->nodes[n->parent]);
        OutStr(o, Str8Lit("\n"));
    }
    if (n->label.size) {
        OutStr(o, Str8Lit("about: "));
        out_line(o, n->label, 300);
        OutStr(o, Str8Lit("\n"));
    }
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (a->node != at || is_plumbing(ix, a->key))
            continue;
        OutF(o, "%.*s: ", Str8Expand(a->key));
        out_line(o, a->value, 200);
        OutStr(o, Str8Lit("\n"));
    }
    if (n->child_count)
        OutF(o, "%u inside (see inside)\n", n->child_count);
    Tab *tabs;
    u32 tab_count = Tabs_Read(Idx_Attr(ix, at, Str8Lit("tabs")), arena, &tabs);
    if (tab_count) {
        out_tabs(o, tabs, tab_count);
        OutStr(o, Str8Lit("(read shows a tab)\n"));
    } else if (Idx_Attr(ix, at, Str8Lit("pages")).size)
        OutStr(o, Str8Lit("it has pages (see read)\n"));

    /* its text, the beginning: as the box shows it */
    if (n->line0 && Proj_Fetch(p, &n->id, 1)) {
        String8 text = Proj_Text(p, n->id);
        for (u32 l = 0; l < 20 && text.size; l++) {
            OutStr(o, Str8Lit("  | "));
            out_line(o, Str8Eat(&text, '\n'), 200);
            OutStr(o, Str8Lit("\n"));
        }
        if (text.size)
            OutF(o, "  and %llu bytes more\n", (unsigned long long)text.size);
    }
    out_ties(ix, at, b_false, arena, o);
    out_ties(ix, at, b_true, arena, o);
}

/* ---- find ---- */

/* does s have q in it, letters' case aside (of ASCII)? 0 no; more: at its start; it is q */
internal u32 has_words(String8 s, String8 q) {
    for (usize i = 0; q.size && i + q.size <= s.size; i++) {
        usize k = 0;
        for (; k < q.size; k++) {
            u8 a = s.str[i + k], b = q.str[k];
            a = a >= 'A' && a <= 'Z' ? a + 32 : a;
            b = b >= 'A' && b <= 'Z' ? b + 32 : b;
            if (a != b)
                break;
        }
        if (k == q.size)
            return i ? 1 : s.size == q.size ? 3 : 2;
    }
    return 0;
}

internal void ask_find(Project *p, Index *ix, MapAsk const *ask, Arena *arena, Out *o) {
    String8 q = Str8Trim(ask->words);
    if (!q.size || q.size > 160) {
        OutStr(o, Str8Lit("find needs `query`: a name or part of one, 160 bytes at most."));
        return;
    }
    u32 found[ASK_ROWS], count = 0, all = 0;
    for (u32 want = 3; want > 0; want--)
        for (u32 i = 0; i < ix->node_count; i++) {
            Node *n = &ix->nodes[i];
            if (Max(has_words(n->name, q), has_words(n->id, q)) != want)
                continue;
            all++;
            if (count < ArrayCount(found) / 2)
                found[count++] = i;
        }
    if (all)
        OutF(o, "on the map (%u):\n", all);
    for (u32 k = 0; k < count; k++) {
        Node *n = &ix->nodes[found[k]];
        OutStr(o, Str8Lit("  "));
        out_node(o, n);
        if (n->parent != NODE_NONE && n->parent != ix->root) {
            OutStr(o, Str8Lit("  in "));
            out_line(o, name_of(&ix->nodes[n->parent]), 80);
        }
        OutStr(o, Str8Lit("\n"));
    }
    if (all > count)
        OutF(o, "  and %u more: ask for more of the name\n", all - count);

    if (!(Proj_Source(p) & Source_Finds)) {
        if (!all)
            OutF(o, "Nothing on the map is called %.*s. Only names are looked at, not what pages say.", Str8Expand(q));
        return;
    }
    FindAnswer answer;
    Proj_Find(p, q, ASK_ROWS / 2, arena, &answer);
    if (answer.result == Find_Refused) {
        OutStr(o, answer.refusal.size ? Str8Lit("Its program says: ") : Str8Lit("Its program gave no answer."));
        out_line(o, answer.refusal, 300);
        OutStr(o, Str8Lit("\n"));
        return;
    }
    if (answer.count)
        OutStr(o, Str8Lit("found by its program, which looks further than the map:\n"));
    else
        OutF(o, "Its program finds nothing %s %.*s.\n", all ? "more for" : "called", Str8Expand(q));
    u32 k = 0;
    for (; k < answer.count; k++) {
        FindHit *hit = &answer.hits[k];
        Out row = OutMake();
        OutStr(&row, Str8Lit("  "));
        out_line(&row, hit->kind, 60);
        OutStr(&row, Str8Lit("  "));
        out_line(&row, hit->name, 160);
        if (hit->where.size) {
            OutStr(&row, Str8Lit("  "));
            out_line(&row, hit->where, 160);
        }
        OutStr(&row, Str8Lit("  -> "));
        out_line(&row, hit->id, hit->id.size);
        if (hit->tab.size)
            OutF(&row, " tab=%.*s", Str8Expand(hit->tab));
        if (hit->tab_page)
            OutF(&row, " page=%u", hit->tab_page);
        if (hit->at.size)
            OutF(&row, " key=%.*s", Str8Expand(hit->at));
        if (Idx_Find(ix, hit->id) == NODE_NONE)
            OutStr(&row, Str8Lit("  (not on the map now)"));
        OutStr(&row, Str8Lit("\n"));
        if (!out_row(o, &row, b_false))
            break;
    }
    if (k < answer.count || answer.result == Find_More)
        OutStr(o, Str8Lit("  and more: ask for more of the name\n"));
}

/* ---- read ---- */

typedef struct {
    Page page;
    u32 *link_first, *link_next; /* by line, its links; 0: none, else 1 + which */
    b32 keys;                    /* the panel has more on its cells */
    b32 hides;                   /* something hidden stood in what was shown */
} AskPage;

internal void page_make(AskPage *ap, PageAnswer const *answer, b32 keys, Arena *arena) {
    MemZero(ap, sizeof(*ap));
    Page_Make(&ap->page, arena, answer);
    ap->keys = keys;
    ap->link_first = PushArray(arena, u32, ap->page.lines + 2);
    ap->link_next = PushArray(arena, u32, ap->page.link_count + 1);
    for (u32 i = ap->page.link_count; i-- > 0;) {
        u32 l = ap->page.links[i].line;
        if (!l || l > ap->page.lines)
            continue;
        ap->link_next[i] = ap->link_first[l];
        ap->link_first[l] = i + 1;
    }
}

/* the line begins as a heading (CLASS 6) */
internal b32 *headings_of(Page const *page, Arena *arena) {
    b32 *heads = PushArray(arena, b32, page->lines + 2);
    for (u32 i = 0; i < page->paint_count; i++) {
        Paint *paint = &page->paints[i];
        String8 line = Page_Line(page, paint->line);
        usize from = 0;
        while (from < line.size && line.str[from] == ' ')
            from++;
        if (paint->cls == Paint_Heading && paint->line <= page->lines && paint->col <= from + 1)
            heads[paint->line] = b_true;
    }
    return heads;
}

/* a line of a page: its text, its first keys, where its links lead */
internal void out_page_line(AskPage *ap, u32 l, Out *o) {
    Page *page = &ap->page;
    out_line(o, Page_Line(page, l), LINE_BYTES);
    String8 shown[LINE_KEYS];
    u32 keys = 0, more = 0;
    for (u32 c = page->cells_from[l]; ap->keys && c < page->cells_from[l + 1]; c++) {
        PageCell *cell = &page->cells[c];
        b32 had = !cell->key.size;
        for (u32 k = 0; k < keys && !had; k++)
            had = Str8Match(shown[k], cell->key);
        if (had)
            continue;
        if (keys == LINE_KEYS) {
            more++;
            continue;
        }
        shown[keys++] = cell->key;
        OutF(o, "%s[%.*s", keys == 1 ? "  " : " ", Str8Expand(cell->key));
        if (cell->nth != NODE_NONE)
            OutF(o, " n=%u", cell->nth + 1);
        OutStr(o, Str8Lit("]"));
    }
    if (more)
        OutF(o, " and %u keys more", more);
    u32 links = 0;
    for (u32 i = ap->link_first[l]; i; i = ap->link_next[i - 1]) {
        PageLink *link = &page->links[i - 1];
        if (++links > LINE_KEYS)
            continue;
        OutF(o, "  -> %.*s", Str8Expand(link->dst));
        if (link->tab.size)
            OutF(o, " tab=%.*s", Str8Expand(link->tab));
        if (link->tab_page || link->page)
            OutF(o, " page=%u", link->tab_page ? link->tab_page : link->page);
        if (link->at.size)
            OutF(o, " key=%.*s", Str8Expand(link->at));
    }
    if (links > LINE_KEYS)
        OutF(o, " and %u links more", links - LINE_KEYS);
    for (u32 i = 0; i < page->hidden_count; i++)
        ap->hides |= page->hidden[i].line == l;
    OutStr(o, Str8Lit("\n"));
}

/* Lines start..to of a page (from 1), from `from` on, as many as there is room for. from 0: where they start, or, at_end, as
 * many of the last as fit. Then what is missing, and how to go on */
internal void out_page(AskPage *ap, u32 start, u32 from, u32 to, b32 at_end, Arena *arena, Out *o) {
    Page *page = &ap->page;
    if (from > to) {
        OutF(o, "There is no line %u: the last is %u.\n", from, to);
        return;
    }
    b32 *heads = headings_of(page, arena);
    if (!from && at_end) {
        usize room = ASK_BYTES > OutString(o).size + 400 ? ASK_BYTES - OutString(o).size - 400 : 0, took = 0;
        for (from = to; from > start; from--) {
            Out row = OutMake();
            out_page_line(ap, from - 1, &row);
            took += OutString(&row).size;
            ArenaRelease(row.arena);
            if (took > room)
                break;
        }
    }
    from = Max(from, start);
    /* what stands over these lines: without it their columns have no names */
    u32 head = from;
    while (head > start && !heads[head])
        head--;
    if (head < from && heads[head]) {
        out_page_line(ap, head, o);
        OutStr(o, Str8Lit("...\n"));
    }
    u32 l = from;
    for (; l <= to; l++) {
        Out row = OutMake();
        out_page_line(ap, l, &row);
        if (!out_row(o, &row, l == from))
            break;
    }
    if (from > start || l <= to)
        OutF(o, "lines %u to %u of %u", from, l - 1, to);
    if (l <= to) {
        u32 below = 0;
        for (u32 k = l; k <= to && below < 12; k++) {
            if (!heads[k] || page->table[k] == k)
                continue; /* (the head of a table says no more than its columns) */
            OutF(o, "%s", below++ ? ", " : "; headings below: ");
            out_line(o, Str8Trim(Page_Line(page, k)), 60);
            OutF(o, " (line %u)", k);
        }
        OutF(o, "; go on with from=%u", l);
    }
    if (from > start && at_end)
        OutStr(o, Str8Lit("; the older ones: from=1, or any line"));
    if (from > start || l <= to)
        OutStr(o, Str8Lit("\n"));
}

/* The lines with `words` in them, from line `from` on: of a page that is all there is, so that its program needn't look. In it
 * is only what is shown, and nobody finds here what is hidden. Over them, once, the heading they stand under */
internal void out_page_found(AskPage *ap, String8 words, u32 from, Arena *arena, Out *o) {
    Page *page = &ap->page;
    b32 *heads = headings_of(page, arena);
    u32 *found = PushArray(arena, u32, page->lines + 1);
    u32 count = 0, k = 0;
    for (u32 l = 1; l <= page->lines; l++)
        if (has_words(Page_Line(page, l), words))
            found[count++] = l;
    OutF(o, "%u of its %u lines ha%s ", count, page->lines, count == 1 ? "s" : "ve");
    out_line(o, words, 160);
    if (count)
        OutStr(o, Str8Lit(":\n"));
    else if (Str8FindSubstr(page->text, Str8Lit("\u2026")) != STR8_NOT_FOUND)
        OutStr(
            o,
            Str8Lit(". There is only this page, but values on it are cut short (\u2026): one of them may have it.\n"));
    else
        OutStr(o, Str8Lit(". That is all there is: it has one page.\n"));
    while (k < count && found[k] < from)
        k++;
    if (k && k == count)
        OutF(o, "None of them from line %u on: the last is line %u.\n", from, found[count - 1]);
    u32 over = 0, first = k;
    for (; k < count && k - first < ASK_ROWS; k++) {
        u32 l = found[k], head = l;
        while (head > 1 && !heads[head])
            head--;
        Out row = OutMake();
        if (heads[head] && head != l && head != over) {
            OutF(&row, "line %u: ", head);
            out_page_line(ap, head, &row);
        }
        OutF(&row, "line %u: ", l);
        String8 line = Page_Line(page, l);
        out_page_line(ap, l, &row);
        if (!has_words(Str8Prefix(line, LINE_BYTES), words)) { /* it stands in what was left out */
            usize at = LINE_BYTES - Min(words.size, LINE_BYTES);
            while (!has_words(Str8Prefix(Str8Skip(line, at), words.size), words))
                at++;
            at -= Min(at, 80);
            while (at < line.size && (line.str[at] & 0xc0) == 0x80)
                at++;
            OutF(&row, "  further on in it, at byte %llu: ", (unsigned long long)at + 1);
            out_line(&row, cut_at(Str8Skip(line, at), 160 + words.size), LINE_BYTES);
            OutStr(&row, Str8Lit("\n"));
        }
        if (!out_row(o, &row, k == first))
            break;
        over = head;
    }
    if (k < count)
        OutF(o, "and %u more; go on with from=%u\n", count - k, found[k]);
}

/* what there is to say about one cell: the page's line with it, then the panel, a part at a time if it has parts */
internal void ask_panel(Project *p, MapAsk const *ask, PageAsk of, Tab const *tab, AskPage *on, Arena *arena,
                        AskPart *whole, Out *o) {
    if (!tab || !tab->panel) {
        OutStr(o, Str8Lit("On this tab there is nothing more to say about a key: the page is all.\n"));
        return;
    }
    PageCell *cell = 0;
    u32 with_key = 0;
    for (u32 i = 0; i < on->page.cell_count; i++) {
        PageCell *c = &on->page.cells[i];
        if (!Str8Match(c->key, ask->key))
            continue;
        with_key++;
        b32 meant = c->nth == NODE_NONE || c->nth + 1 == Max(ask->nth, 1);
        if (meant && !cell)
            cell = c;
    }
    if (!cell) {
        /* Nor is its program asked about a key that isn't here: a key may say something of the row, and one that was guessed
         * would be answered */
        if (with_key)
            OutF(o, "There are only %u with the key %.*s on this page.\n", with_key, Str8Expand(ask->key));
        else
            OutF(o,
                 "The key %.*s isn't on this page. Name the page, or the find, where it stood; or it has gone since.\n",
                 Str8Expand(ask->key));
        return;
    }
    OutF(o, "line %u: ", cell->line);
    out_page_line(on, cell->line, o);
    of.panel = b_true;
    of.key = ask->key;
    of.nth = cell->nth;
    of.find = Str8(0, 0); /* (its keys mean what they mean on the tab's own pages) */
    PageAnswer answer;
    if (!Proj_Page(p, &of, arena, &answer)) {
        OutStr(o, Str8Lit("Its program gave no answer about this key.\n"));
        return;
    }
    whole->says = Str8Hash(answer.text);
    AskPage panel;
    page_make(&panel, &answer, b_false, arena);
    if (!Str8Trim(answer.text).size) {
        OutStr(o, Str8Lit("There is nothing more to say about it.\n"));
        return;
    }
    PagePart *parts = 0;
    u32 count = tab->parts ? Page_Parts(&panel.page, arena, &parts) : 0;
    u32 which = NODE_NONE;
    for (u32 i = 0; i < count && which == NODE_NONE; i++)
        if (ask->part.size ? Str8Match(parts[i].name, ask->part) : parts[i].filled)
            which = i;
    if (ask->part.size && which == NODE_NONE)
        OutF(o, "There is no part %.*s here.\n", Str8Expand(ask->part));
    if (which == NODE_NONE)
        out_page(&panel, 1, ask->line, panel.page.lines, b_false, arena, o);
    else {
        for (u32 l = 1; l < parts[0].line && !ask->part.size && !ask->line; l++) /* what is seen with each */
            out_page_line(&panel, l, o);
        out_page(&panel, parts[which].line, ask->line, parts[which].to, b_false, arena, o);
        u32 others = 0;
        for (u32 i = 0; i < count; i++)
            if (i != which && parts[i].filled) {
                OutF(o, "%s", others++ ? ", " : "other parts (part=...): ");
                out_line(o, parts[i].name, 60);
                OutF(o, " (%u line%s)", parts[i].to - parts[i].line, parts[i].to - parts[i].line == 1 ? "" : "s");
            }
        OutStr(o, others ? Str8Lit("\n") : Str8(0, 0));
    }
    on->hides |= panel.hides;
}

internal void ask_read_page(Project *p, Index *ix, MapAsk const *ask, Arena *arena, AskPart *part, Out *o) {
    u32 at = Idx_Find(ix, ask->place);
    if (at == NODE_NONE && !(ask->place.size && ask->tab.size)) { /* (a search may lead to what isn't on the map) */
        ask_node(ix, ask, o);
        return;
    }
    Tab *tabs = 0;
    u32 count = at == NODE_NONE ? 0 : Tabs_Read(Idx_Attr(ix, at, Str8Lit("tabs")), arena, &tabs);
    u32 pages = at == NODE_NONE ? 0 : (u32)Str8ToU64(Idx_Attr(ix, at, Str8Lit("pages")), 10);
    Tab *tab = 0;
    if (count) {
        u32 which = ask->tab.size ? Tab_Named(tabs, count, ask->tab) : 0;
        for (u32 i = 0; i < count && !ask->tab.size; i++)
            if (tabs[i].first) {
                which = i;
                break;
            }
        if (which == NODE_NONE) {
            OutF(o, "There is no tab %.*s here. ", Str8Expand(ask->tab));
            out_tabs(o, tabs, count);
            return;
        }
        tab = &tabs[which];
        pages = tab->pages;
    } else if (at != NODE_NONE && !pages) {
        out_node(o, &ix->nodes[at]);
        OutStr(o, Str8Lit("\nIt has no pages: describe shows its text and its links.\n"));
        return;
    }
    /* (without the word the source may find by what it hides: whether a guess is right would be the answer) */
    b32 finds = Str8Trim(ask->words).size > 0, by_source = finds && tab && tab->find_seen;
    b32 here = finds && !by_source && pages == 1; /* the page is all of it: looked through here */
    if (finds && !by_source && !here) {
        OutStr(o, Str8Lit("An agent can't look through all of this tab: read its pages.\n"));
        return;
    }
    PageAsk of = { .id = ask->place, .tab = tab ? tab->name : ask->tab, .nth = NODE_NONE };
    if (by_source)
        of.find = cut_at(ask->words, 120);
    b32 at_end = tab && tab->end && !finds;
    of.k = here ? 1 : ask->page ? ask->page : at_end ? pages : 1;
    /* (a page more than the map knows of may have come since; the source says) */
    PageAnswer answer;
    if (!Proj_Page(p, &of, arena, &answer)) {
        OutF(o, "Its program gave no answer for page %u.", of.k);
        if (pages)
            OutF(o, " The map knows of %u.", pages);
        OutStr(o, Str8Lit("\n"));
        return;
    }
    if (of.find.size)
        pages = answer.pages;
    *part = (AskPart){ part_of("read", of.id, of.tab, of.k, ask), Str8Hash(answer.text) };
    AskPage page;
    page_make(&page, &answer, tab && tab->panel, arena);

    if (at != NODE_NONE) {
        out_node(o, &ix->nodes[at]);
        OutStr(o, Str8Lit("\n"));
    }
    if (count && !ask->tab.size && !ask->key.size)
        out_tabs(o, tabs, count);
    if (of.tab.size || pages > 1) {
        if (of.tab.size) {
            OutStr(o, Str8Lit("tab "));
            out_line(o, of.tab, TAB_NAME_MAX);
            OutStr(o, Str8Lit(", "));
        }
        OutF(o, "page %u of %u", of.k, Max(pages, of.k));
        if (of.find.size)
            OutF(o, " of what was found for %.*s", Str8Expand(of.find));
        if (page.keys && !ask->key.size)
            OutStr(o, Str8Lit("; [key]: read it with key= for more"));
        OutStr(o, Str8Lit("\n"));
    }
    if (ask->key.size)
        ask_panel(p, ask, of, tab, &page, arena, part, o);
    else if (here)
        out_page_found(&page, ask->words, ask->line, arena, o);
    else
        out_page(&page, 1, ask->line, page.page.lines, at_end, arena, o);
    if (page.hides)
        OutStr(o, Str8Lit("Something here is hidden. Only the user can have it shown, in lopan.\n"));
}

AskPart Ask_Map(Project *p, Index *ix, MapAsk const *ask, Seen **seen, Arena *arena, Out *o) {
    AskPart part = { 0 };
    if (!*seen)
        *seen = Seen_Make(ix, Proj_Grain(p));
    if (Str8Match(ask->tool, Str8Lit("inside")))
        ask_inside(p, ix, ask, *seen, arena, &part, o);
    else if (Str8Match(ask->tool, Str8Lit("describe")))
        ask_describe(p, ix, ask, arena, o);
    else if (Str8Match(ask->tool, Str8Lit("find")))
        ask_find(p, ix, ask, arena, o);
    else if (Str8Match(ask->tool, Str8Lit("read")))
        ask_read_page(p, ix, ask, arena, &part, o);
    else
        OutStr(o, Str8Lit("This window doesn't know that question."));
    return part;
}
