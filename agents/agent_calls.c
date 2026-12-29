/*
 * What takes many searches with grep and one look at the map: who calls a thing, over several levels; how one place leads to
 * another; what nobody uses (docs/agents.md). By the links that the index has, which are matched by name.
 *
 * Part of lopan_agent.c: included there, and not compiled by itself.
 */

#define DEPTH_MOST 8

/* ---- the links ---- */

internal b32 is_function(Node const *n) {
    char const *const kinds[] = { "fn", "method", "function", "func", "def" };
    for (u32 i = 0; i < ArrayCount(kinds); i++)
        if (Str8Match(n->kind, Str8C(kinds[i])))
            return b_true;
    return b_false;
}

/* `more` are the mentions of a name with several definitions where it isn't known which is meant (`unclear`, docs/format.md): a
 * link to each of them */
typedef struct {
    Index *ix;
    Arena *arena;
    b32 files;     /* between files */
    b32 *callable; /* something calls it, or it is a function that calls something */
    u32 *first;    /* the links of place i, and of what is in it: list[first[i]] to list[first[i + 1]] */
    u32 *list;     /* edges; from edge_count on, `more` */
    b32 back;      /* those that lead to it, else those from it */
    Ref *more;
    u32 more_count;
} Links;

typedef struct {
    u32 src, dst;
    u8 type_id;
} Link;

internal Link link_at(Links const *l, u32 i) {
    if (i < l->ix->edge_count) {
        Edge *e = &l->ix->edges[i];
        return (Link){ e->src, e->dst, e->type_id };
    }
    Ref *r = &l->more[i - l->ix->edge_count];
    return (Link){ r->src, r->dst, Edge_Call };
}

internal void more_read(Links *l) {
    Index *ix = l->ix;
    u32 most = 0;
    for (u32 pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i < ix->attr_count; i++) {
            Attr *a = &ix->attrs[i];
            if (a->node == NODE_NONE || !Str8Match(a->key, Str8Lit("unclear")))
                continue;
            String8 text = a->value;
            Str8Eat(&text, '\n'); /* how many, and the language */
            while (text.size) {
                String8 places = Str8Eat(&text, '\n'), file = Str8Eat(&places, '\t');
                while (places.size) {
                    String8 place = Str8Eat(&places, ' '), line = Str8Eat(&place, ':');
                    if (!pass) {
                        most++;
                        continue;
                    }
                    u32 src = Idx_Place(ix, Str8F(l->arena, "%.*s:%.*s", Str8Expand(file), Str8Expand(line)));
                    if (src != NODE_NONE)
                        l->more[l->more_count++] =
                            (Ref){ .src = src, .dst = a->node, .line = (u32)Str8ToU64(line, 10), .guess = b_true };
                }
            }
        }
        if (!pass)
            l->more = PushArray(l->arena, Ref, most + 1);
    }
}

/* the definition a link's end stands in; NODE_NONE: in none, at a file's top. Between files: the file */
internal u32 end_of(Links const *l, u32 n) {
    Index *ix = l->ix;
    while (n != NODE_NONE && (l->files ? ix->nodes[n].kind_id != Kind_File : is_between(&ix->nodes[n])))
        n = ix->nodes[n].parent;
    return n;
}

typedef enum {
    Links_Calls, /* calls, and a function that is given on by its name */
    Links_Uses,  /* and uses of types, macros, variables */
    Links_All,   /* and what a file imports */
} LinkKinds;

internal b32 link_is(Links const *l, Link e, LinkKinds kinds) {
    if (e.src == NODE_NONE || e.dst == NODE_NONE)
        return b_false;
    if (e.type_id == Edge_Call)
        return b_true;
    if (e.type_id == Edge_Use)
        return kinds != Links_Calls || l->callable[e.dst];
    return e.type_id == Edge_Import && kinds == Links_All;
}

internal Links links_of(Index *ix, Arena *arena, b32 files, b32 back, LinkKinds kinds) {
    Links l = { .ix = ix, .arena = arena, .files = files, .back = back };
    more_read(&l);
    u32 all = ix->edge_count + l.more_count;
    l.callable = PushArray(arena, b32, ix->node_count + 1);
    for (u32 i = 0; i < all; i++) {
        Link e = link_at(&l, i);
        if (e.type_id == Edge_Call && e.src != NODE_NONE && e.dst != NODE_NONE)
            l.callable[e.dst] = b_true, l.callable[e.src] |= is_function(&ix->nodes[e.src]);
    }
    l.first = PushArray(arena, u32, ix->node_count + 2);
    for (u32 pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i < all; i++) {
            Link e = link_at(&l, i);
            if (!link_is(&l, e, kinds))
                continue;
            for (u32 at = back ? e.dst : e.src; at != NODE_NONE; at = ix->nodes[at].parent)
                if (pass)
                    l.list[l.first[at]++] = i;
                else
                    l.first[at + 1]++;
        }
        if (!pass) {
            for (u32 i = 0; i < ix->node_count; i++)
                l.first[i + 1] += l.first[i];
            l.list = PushArray(arena, u32, l.first[ix->node_count] + 1);
        } else { /* (each was moved on to where the next begins) */
            for (u32 i = ix->node_count; i > 0; i--)
                l.first[i] = l.first[i - 1];
            l.first[0] = 0;
        }
    }
    return l;
}

/* ---- from place to place ---- */

typedef struct {
    u32 node, by; /* reached from the row `by` (NODE_NONE: it is one of those asked about) */
    u32 level;
    u32 line, count; /* where the link stands first, and how many mentions there are */
    b32 at_top;      /* not in a definition, but at its file's top, as in a table: nothing leads on */
    b32 sure;        /* one of the mentions is no guess */
} Step;

typedef struct {
    Links links;
    Step *steps;
    u32 count;
    u32 *step_of; /* a node's step, + 1 */
} Walk;

/* every place reached from `from` within so many levels, each once, by the shortest way. until: ends as soon as one of these is */
internal Walk walk_from(Links links, Names const *from, u32 levels, Names const *until, u32 *found) {
    Index *ix = links.ix;
    Arena *arena = links.arena;
    Walk w = { .links = links };
    w.steps = PushArray(arena, Step, ix->node_count + NAMES_MOST + 1);
    w.step_of = PushArray(arena, u32, ix->node_count + 1);
    for (u32 i = 0; i < from->count; i++) {
        w.steps[w.count] = (Step){ .node = from->at[i], .by = NODE_NONE };
        w.step_of[from->at[i]] = ++w.count;
    }
    for (u32 k = 0; k < w.count; k++) {
        Step s = w.steps[k];
        if (s.level >= levels || s.at_top)
            continue;
        for (u32 i = links.first[s.node]; i < links.first[s.node + 1]; i++) {
            Link e = link_at(&links, links.list[i]);
            u32 to = end_of(&links, links.back ? e.src : e.dst);
            if (to == NODE_NONE || w.step_of[to] || inside_of(ix, to, s.node) || inside_of(ix, s.node, to))
                continue;
            b32 theirs = b_false;
            for (u32 n = 0; n < from->count && !theirs; n++)
                theirs = inside_of(ix, to, from->at[n]);
            if (theirs)
                continue;
            b32 top = !links.files && ix->nodes[to].kind_id == Kind_File;
            w.steps[w.count] = (Step){ .node = to, .by = k, .level = s.level + 1, .at_top = top };
            w.step_of[to] = ++w.count;
            for (u32 n = 0; until && n < until->count; n++)
                if (inside_of(ix, to, until->at[n])) {
                    *found = w.count - 1;
                    return w;
                }
        }
    }
    return w;
}

/* where each link stands in the code, and how often: from the mentions */
internal void walk_lines(Walk *w) {
    Index *ix = w->links.ix;
    for (u32 i = 0; i < ix->ref_count + w->links.more_count; i++) {
        Ref *r = i < ix->ref_count ? &ix->refs[i] : &w->links.more[i - ix->ref_count];
        if (r->src == NODE_NONE || r->dst == NODE_NONE)
            continue;
        u32 end = end_of(&w->links, w->links.back ? r->src : r->dst);
        u32 k = end == NODE_NONE ? 0 : w->step_of[end];
        if (!k || w->steps[k - 1].by == NODE_NONE)
            continue;
        Step *s = &w->steps[k - 1];
        if (!inside_of(ix, w->links.back ? r->dst : r->src, w->steps[s->by].node))
            continue;
        s->line = s->line ? Min(s->line, r->line) : r->line;
        s->count++;
        s->sure |= !r->guess;
    }
}

internal String8 file_of(Index *ix, u32 n) {
    while (n != NODE_NONE && ix->nodes[n].kind_id != Kind_File)
        n = ix->nodes[n].parent;
    return n == NODE_NONE ? Str8Lit("?") : ix->nodes[n].id;
}

internal String8 short_name(Index *ix, u32 n) {
    Node *nd = &ix->nodes[n];
    return nd->name.size && nd->kind_id != Kind_File && nd->kind_id != Kind_Dir ? nd->name : nd->id;
}

/* the rows of an answer from number `from` on, and what is missing */
internal void out_rows(String8 const *rows, u32 count, u64 from, Out *o) {
    u32 k = from > 1 ? (u32)Min(from - 1, count) : 0, first = k;
    if (k == count && count)
        OutF(o, "There is no number %llu: the last is %u.\n", (unsigned long long)from, count);
    for (; k < count && k - first < INSIDE_ROWS; k++) {
        if (k > first && OutString(o).size + rows[k].size > INSIDE_BYTES)
            break;
        OutStr(o, rows[k]);
    }
    if (k < count)
        OutF(o, "and %u more; go on with from=%u\n", count - k, k + 1);
}

internal int cmp_step(void const *a, void const *b, void *ctx) {
    (void)ctx;
    Step const *x = *(Step *const *)a, *y = *(Step *const *)b;
    if (x->level != y->level)
        return (x->level > y->level) - (x->level < y->level);
    return (x->node > y->node) - (x->node < y->node);
}

/* ---- callers ---- */

internal void tool_callers(Mcp *m, Arena *arena, JVal *args, Out *o) {
    Index *ix = m->ix;
    Names names = names_arg(ix, args, "place", o);
    if (!names.count)
        return;
    b32 down = j_true(args, "down");
    u32 depth = j_number(args, "depth");
    depth = depth ? Min(depth, (u32)DEPTH_MOST) : 2;
    LinkKinds kinds = names.files ? Links_All : down ? Links_Calls : Links_Uses;
    /* (a level more than asked for, to say whether there is one) */
    Walk w = walk_from(links_of(ix, arena, names.files, !down, kinds), &names, depth + 1, 0, 0);
    walk_lines(&w);

    Step **order = PushArray(arena, Step *, w.count + 1);
    u32 count = 0, beyond = 0, level[DEPTH_MOST + 2] = { 0 };
    for (u32 i = 0; i < w.count; i++) {
        Step *s = &w.steps[i];
        if (s->by == NODE_NONE)
            continue;
        if (s->level > depth) {
            beyond++;
            continue;
        }
        level[s->level]++;
        order[count++] = s;
    }
    Sort(order, count, sizeof(*order), cmp_step, 0);
    out_names(ix, arena, &names, o);
    String8 what = short_name(ix, names.at[0]);
    if (!count) {
        if (down)
            OutF(o, "%.*s calls nothing that is defined here.\n", Str8Expand(what));
        else
            OutF(o,
                 "Nothing here calls, uses or imports %.*s by its name. A use through a macro that builds the name, or "
                 "a "
                 "string, isn't seen.\n",
                 Str8Expand(what));
        return;
    }
    OutF(o, "%s %.*s, each once, at its nearest level:",
         down          ? "Called from"
         : names.files ? "What uses"
                       : "Callers of",
         Str8Expand(what));
    for (u32 k = 1; k <= depth && level[k]; k++)
        OutF(o, "%s %u at level %u", k > 1 ? "," : "", level[k], k);
    OutF(o, ". A row: level, name, file:line of the %s%s\n", names.files ? "first use" : "first call",
         depth > 1 ? ", -> what it calls" : "");
    String8 *rows = PushArray(arena, String8, count + 1);
    for (u32 i = 0; i < count; i++) {
        Step *s = order[i];
        u32 by = w.steps[s->by].node, stands = down ? by : s->node;
        b32 asked_all = names.count > 1 && w.steps[s->by].by == NODE_NONE; /* (whichever is meant, it was asked for) */
        Out row = OutMake();
        String8 name = s->at_top ? Str8Lit("(at the file's top)") : short_name(ix, s->node);
        OutF(&row, "%u  %.*s", s->level, Str8Expand(name));
        if (!names.files || down)
            OutF(&row, "  %.*s", Str8Expand(file_of(ix, stands)));
        if (s->line)
            OutF(&row, ":%u", s->line);
        if (s->count > 1)
            OutF(&row, "  x%u", s->count);
        if (s->level > 1)
            OutF(&row, "  %s %.*s", down ? "from" : "->", Str8Expand(short_name(ix, by)));
        if (s->count && !s->sure && !asked_all)
            OutStr(&row, Str8Lit("  (maybe: several definitions have that name)"));
        OutStr(&row, Str8Lit("\n"));
        rows[i] = Str8Copy(arena, OutString(&row));
        ArenaRelease(row.arena);
    }
    out_rows(rows, count, j_number(args, "from"), o);
    if (beyond)
        OutF(o, "%u more at level %u: depth=%u\n", beyond, depth + 1, depth + 1);
}

/* ---- path_between ---- */

/* the way that ends at step k, from its beginning */
internal void out_way(Walk *w, Arena *arena, u32 k, Out *o) {
    Index *ix = w->links.ix;
    u32 way[256], n = 0;
    for (u32 at = k; at != NODE_NONE && n < ArrayCount(way); at = w->steps[at].by)
        way[n++] = at;
    for (u32 i = n; i-- > 0;) {
        Step *s = &w->steps[way[i]];
        OutF(o, "  %.*s  %.*s", Str8Expand(short_name(ix, s->node)), Str8Expand(where_of(ix, s->node, arena)));
        if (i && w->steps[way[i - 1]].line)
            OutF(o, "  next at line %u", w->steps[way[i - 1]].line);
        if (s->count && !s->sure)
            OutStr(o, Str8Lit("  (maybe: several definitions have that name)"));
        OutStr(o, Str8Lit("\n"));
    }
}

/* The shortest way from any of a to any of b. Several have the name of a: one from each of the two nearest, and how far it is from the
 * others */
internal b32 way_found(Index *ix, Arena *arena, Names const *a, Names const *b, LinkKinds kinds, Out *o,
                       char const *head) {
    Links links = links_of(ix, arena, a->files && b->files, b_false, kinds);
    Walk walks[NAMES_MOST];
    u32 end[NAMES_MOST], steps[NAMES_MOST], found = 0;
    for (u32 i = 0; i < a->count; i++) {
        Names one = { .at = { a->at[i] }, .count = 1 };
        end[i] = steps[i] = NODE_NONE;
        walks[i] = walk_from(links, &one, 0xffffffffu, b, &end[i]);
        if (end[i] != NODE_NONE) {
            steps[i] = walks[i].steps[end[i]].level;
            found++;
        }
    }
    for (u32 said = 0; said < found; said++) {
        u32 best = 0;
        for (u32 i = 1; i < a->count; i++)
            if (steps[i] < steps[best])
                best = i;
        if (said < 2) {
            OutF(o, "%s, the shortest way%s, %u step%s:\n", said ? "Another" : head,
                 found > 1
                     ? Str8CStr(arena, Str8F(arena, " from the one in %.*s", Str8Expand(file_of(ix, a->at[best]))))
                     : "",
                 steps[best], steps[best] == 1 ? "" : "s");
            walk_lines(&walks[best]);
            out_way(&walks[best], arena, end[best], o);
        } else
            OutF(o, "%s%.*s (%u)%s", said == 2 ? "Also from the ones in " : ", ", Str8Expand(file_of(ix, a->at[best])),
                 steps[best], said + 1 == found ? "\n" : "");
        steps[best] = NODE_NONE;
    }
    return found > 0;
}

/* a way found by going back, from step k to what was asked about */
internal void out_way_on(Walk *w, Arena *arena, u32 k, Out *o) {
    Index *ix = w->links.ix;
    for (; k != NODE_NONE; k = w->steps[k].by) {
        Step *s = &w->steps[k];
        OutF(o, "  %.*s  %.*s", Str8Expand(short_name(ix, s->node)), Str8Expand(where_of(ix, s->node, arena)));
        if (s->by != NODE_NONE && s->line)
            OutF(o, "  next at line %u", s->line);
        if (s->by != NODE_NONE && s->count && !s->sure)
            OutStr(o, Str8Lit("  (maybe: several definitions have that name)"));
        OutStr(o, Str8Lit("\n"));
    }
}

/* Neither leads to the other: the nearest place that leads to both, and its two ways. So it is where one puts something into a queue
 * or a table and the other takes it out */
internal b32 way_parts(Index *ix, Arena *arena, Names const *a, Names const *b, Out *o) {
    Links links = links_of(ix, arena, b_false, b_true, Links_Calls);
    Walk wa = walk_from(links, a, 0xffffffffu, 0, 0), wb = walk_from(links, b, 0xffffffffu, 0, 0);
    u32 best = NODE_NONE, least = 0;
    for (u32 i = 0; i < wa.count; i++) {
        Step *s = &wa.steps[i];
        u32 k = wb.step_of[s->node];
        if (!k || s->at_top)
            continue;
        u32 sum = s->level + wb.steps[k - 1].level;
        if (best == NODE_NONE || sum < least) {
            best = i;
            least = sum;
        }
    }
    if (best == NODE_NONE)
        return b_false;
    walk_lines(&wa);
    walk_lines(&wb);
    OutF(o,
         "The nearest place that leads to both is %.*s: one may put something there that the other takes. To %.*s:\n",
         Str8Expand(short_name(ix, wa.steps[best].node)), Str8Expand(short_name(ix, a->at[0])));
    out_way_on(&wa, arena, best, o);
    OutF(o, "To %.*s:\n", Str8Expand(short_name(ix, b->at[0])));
    out_way_on(&wb, arena, wb.step_of[wa.steps[best].node] - 1, o);
    return b_true;
}

/* no way: where the ways to b begin, as the link may be one that no name shows (a table, a queue, a message) */
internal void out_beginnings(Index *ix, Arena *arena, Names const *b, Out *o) {
    Links back = links_of(ix, arena, b_false, b_true, Links_Calls);
    Walk w = walk_from(back, b, 0xffffffffu, 0, 0);
    b32 *leads = PushArray(arena, b32, w.count + 1); /* something calls it */
    for (u32 i = 0; i < w.count; i++)
        if (w.steps[i].by != NODE_NONE)
            leads[w.steps[i].by] = b_true;
    walk_lines(&w);
    u32 said = 0;
    for (u32 i = 0; i < w.count; i++) {
        if (leads[i])
            continue;
        if (said++ == 12)
            break;
        if (said == 1)
            OutF(o, "What leads to %.*s begins here, called by nothing that is known by name:\n",
                 Str8Expand(short_name(ix, b->at[0])));
        Step *s = &w.steps[i];
        OutF(o, "  %.*s  %.*s", Str8Expand(s->at_top ? Str8Lit("(at the file's top)") : short_name(ix, s->node)),
             Str8Expand(file_of(ix, s->node)));
        if (s->line)
            OutF(o, ":%u", s->line);
        OutF(o, "  %u step%s away\n", s->level, s->level == 1 ? "" : "s");
    }
}

internal void tool_path(Mcp *m, Arena *arena, JVal *args, Out *o) {
    Index *ix = m->ix;
    Names a = names_arg(ix, args, "from", o);
    if (!a.count)
        return;
    Names b = names_arg(ix, args, "to", o);
    if (!b.count)
        return;
    out_names(ix, arena, &a, o);
    out_names(ix, arena, &b, o);
    String8 from = short_name(ix, a.at[0]), to = short_name(ix, b.at[0]);
    char *there = Str8CStr(arena, Str8F(arena, "%.*s leads to %.*s", Str8Expand(from), Str8Expand(to)));
    char *back = Str8CStr(
        arena, Str8F(arena, "%.*s doesn't lead to %.*s by calls. The other way round it does: %.*s leads to %.*s",
                     Str8Expand(from), Str8Expand(to), Str8Expand(to), Str8Expand(from)));
    b32 files = a.files && b.files;
    if (way_found(ix, arena, &a, &b, Links_Calls, o, there) ||
        (files && way_found(ix, arena, &a, &b, Links_All, o, there)) ||
        way_found(ix, arena, &b, &a, Links_Calls, o, back))
        return;
    OutF(o,
         "No chain of calls leads from %.*s to %.*s, nor back. Calls are matched by name: one through a pointer, a "
         "queue or a message isn't seen.\n",
         Str8Expand(from), Str8Expand(to));
    if (!way_parts(ix, arena, &a, &b, o))
        out_beginnings(ix, arena, &b, o);
}

/* ---- unused ---- */

typedef struct {
    Index *ix;
    b32 const *named;
} UnusedOrder;

/* what nobody names first, then the longest */
internal int cmp_unused(void const *a, void const *b, void *ctx) {
    UnusedOrder *how = ctx;
    u32 x = *(u32 const *)a, y = *(u32 const *)b;
    if (how->named[x] != how->named[y])
        return how->named[x] ? 1 : -1;
    Node const *nx = &how->ix->nodes[x], *ny = &how->ix->nodes[y];
    u32 lx = nx->line1 - nx->line0, ly = ny->line1 - ny->line0;
    return lx != ly ? (lx > ly ? -1 : 1) : (x > y) - (x < y);
}

internal void tool_unused(Mcp *m, Arena *arena, JVal *args, Out *o) {
    Index *ix = m->ix;
    String8 place = main_field(args, "place", "path"), kind = j_str(args, "kind");
    Names in = { .at = { ix->root }, .count = 1 };
    if (Str8Trim(place).size) {
        in = names_arg(ix, args, "place", o);
        if (!in.count)
            return;
    }
    /* Used is what can be reached from what isn't asked about: main, a file's top, a table. So what only calls each other is found,
     * too */
    b32 *used = PushArray(arena, b32, ix->node_count + 1), *asked = PushArray(arena, b32, ix->node_count + 1);
    b32 *named =
        PushArray(arena, b32, ix->node_count + 1); /* something else has its name, though maybe nothing that is used */
    u32 *found = PushArray(arena, u32, ix->node_count + 1), count = 0;
    Links links = links_of(ix, arena, b_false, b_false, Links_Uses);
    u32 *queue = PushArray(arena, u32, ix->node_count + 1), head = 0, tail = 0;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        b32 is = kind.size ? Str8Match(n->kind, kind) : is_function(n);
        asked[i] = is && n->name.size && !Str8Match(n->name, Str8Lit("main"));
    }
    /* (what lies in one that is asked about lives with it) */
    b32 *within = PushArray(arena, b32, ix->node_count + 1);
    u32 *order = Idx_PreOrder(ix, arena);
    for (u32 i = 0; i < ix->node_count; i++) {
        u32 n = order[i], parent = ix->nodes[n].parent;
        within[n] = asked[n] || (parent != NODE_NONE && within[parent]);
        if (!within[n]) {
            used[n] = b_true;
            queue[tail++] = n;
        }
    }
    for (u32 i = 0; i < ix->edge_count + links.more_count; i++) {
        Link e = link_at(&links, i);
        for (u32 at = e.dst; link_is(&links, e, Links_Uses) && at != NODE_NONE; at = ix->nodes[at].parent)
            named[at] |= !inside_of(ix, e.src, at);
    }
    while (head < tail) {
        u32 n = queue[head++];
        for (u32 k = links.first[n]; k < links.first[n + 1]; k++) {
            Link e = link_at(&links, links.list[k]);
            if (!used[e.src] && e.src != n && !inside_of(ix, e.src, n))
                continue;
            /* (a file's links are also those of what is in it: only its own count, unless that is used) */
            b32 lives = b_true;
            for (u32 at = e.src; at != NODE_NONE && lives; at = ix->nodes[at].parent)
                lives = used[at] || !within[at];
            for (u32 at = e.dst; lives && at != NODE_NONE; at = ix->nodes[at].parent)
                if (!used[at] && !inside_of(ix, e.src, at)) {
                    used[at] = b_true;
                    queue[tail++] = at;
                }
        }
        for (u32 c = ix->nodes[n].first_child; c != NODE_NONE; c = ix->nodes[c].next_sibling)
            if (!used[c] && !asked[c]) {
                used[c] = b_true;
                queue[tail++] = c;
            }
    }
    u32 all = 0;
    for (u32 i = 0; i < ix->node_count; i++) {
        b32 here = b_false;
        for (u32 k = 0; k < in.count && !here; k++)
            here = inside_of(ix, i, in.at[k]);
        all += here && asked[i];
        if (here && asked[i] && !used[i])
            found[count++] = i;
    }
    UnusedOrder how = { ix, named };
    Sort(found, count, sizeof(u32), cmp_unused, &how);
    u32 nobodys = 0;
    while (nobodys < count && !named[found[nobodys]])
        nobodys++;
    char *of = kind.size ? Str8CStr(arena, kind) : "functions";
    if (!count) {
        OutF(o, "Each of the %u %s is called or named somewhere here.\n", all, of);
        return;
    }
    OutF(o, "Of %u %s nothing here calls or names %u", all, of, nobodys);
    if (count > nobodys)
        OutF(o, ", and %u more are named only by those or by each other", count - nobodys);
    OutStr(o, Str8Lit("; the longest first:\n"));
    String8 *rows = PushArray(arena, String8, count + 1);
    for (u32 i = 0; i < count; i++) {
        Node *n = &ix->nodes[found[i]];
        rows[i] = Str8F(arena, "  %.*s  %.*s  %u line%s%s\n", Str8Expand(n->name),
                        Str8Expand(where_of(ix, found[i], arena)), n->line1 - n->line0 + 1,
                        n->line1 == n->line0 ? "" : "s", named[found[i]] ? "  (named only by others of these)" : "");
    }
    out_rows(rows, count, j_number(args, "from"), o);
    OutStr(o, Str8Lit("Matched by name, comments left out. Look at each before it goes: a name built by a macro, one "
                      "in a string or "
                      "a script, and what is there for others to call aren't seen as uses.\n"));
}
