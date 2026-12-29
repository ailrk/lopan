/*
 * What changed on a map since an agent last asked (docs/agents.md: inside, by changes).
 *
 * Of each node it has seen its id is kept, whose child it was, and what it said, as checksums: no index is. What is told are
 * the innermost places that differ, since what holds them says another hash, too; and of what came or went the outermost.
 *
 * Part of lopan_ask.c: included there, and not compiled by itself.
 */

typedef struct {
    u64 key, parent; /* checksums of ids; parent 0: it is the root */
    u64 says, text;  /* of all that counts as a change, and of its hash alone (0: it has none) */
    String8 id, kind, name;
    b32 way; /* it was not seen: it holds a place that was, and is kept to know where that was */
} SeenNode;

struct Seen {
    Arena *arena;
    SeenNode *nodes; /* by key */
    u32 count;
    String8 grain;
    u64 since;           /* when it asked last, or saw this map first */
    b32 asked, in_parts; /* in_parts: some of it was asked for later than the rest */
    Arena *rows_arena;   /* the last answer, to go on in */
    String8 place, head;
    String8 *rows;
    u32 row_count;
};

typedef struct {
    u32 node; /* on the map now; NODE_NONE: gone */
    SeenNode const *was;
    char const *what;
    b32 dropped; /* told in another row */
} ChangeRow;

internal int cmp_seen(void const *a, void const *b, void *ctx) {
    (void)ctx;
    SeenNode const *x = a, *y = b;
    return (x->key > y->key) - (x->key < y->key);
}

internal u64 id_key(String8 id) {
    return Str8Hash(id) | 1; /* (0 is none) */
}

/* what it says now. Strings are the index's own */
internal SeenNode seen_node(Index *ix, u32 at) {
    Node *n = &ix->nodes[at];
    SeenNode s = { .key = id_key(n->id), .id = n->id, .kind = n->kind, .name = n->name };
    s.parent = n->parent == NODE_NONE ? 0 : id_key(ix->nodes[n->parent].id);
    s.text = n->hash.size ? id_key(n->hash) : 0;
    u64 all[] = { Str8Hash(n->kind), Str8Hash(n->name), n->hash.size ? s.text : Str8Hash(n->label) };
    s.says = Str8Hash(Str8((u8 *)all, sizeof(all)));
    return s;
}

internal SeenNode *seen_find(Seen *s, u64 key) {
    u32 from = 0, to = s->count;
    while (from < to) {
        u32 mid = from + (to - from) / 2;
        if (s->nodes[mid].key < key)
            from = mid + 1;
        else
            to = mid;
    }
    return from < s->count && s->nodes[from].key == key ? &s->nodes[from] : 0;
}

/* was it in the place `key`, or that place itself? */
internal b32 seen_within(Seen *s, SeenNode const *n, u64 key) {
    for (u32 deep = 0; n && deep < 4096; deep++) {
        if (n->key == key)
            return b_true;
        n = n->parent ? seen_find(s, n->parent) : 0;
    }
    return b_false;
}

/* these nodes are what was seen, their strings copied */
internal void seen_keep(Seen *s, SeenNode const *nodes, u32 count) {
    Arena *arena = ArenaAlloc(GB(4));
    SeenNode *kept = PushArray(arena, SeenNode, count + 1);
    String8 kind = { 0 };
    for (u32 i = 0; i < count; i++) {
        kept[i] = nodes[i];
        kept[i].id = Str8Copy(arena, nodes[i].id);
        b32 in_id = Str8Match(Str8Suffix(kept[i].id, nodes[i].name.size), nodes[i].name);
        kept[i].name =
            in_id ? Str8Skip(kept[i].id, kept[i].id.size - nodes[i].name.size) : Str8Copy(arena, nodes[i].name);
        if (!Str8Match(kind, nodes[i].kind))
            kind = Str8Copy(arena, nodes[i].kind);
        kept[i].kind = kind;
    }
    Sort(kept, count, sizeof(SeenNode), cmp_seen, 0);
    if (s->arena)
        ArenaRelease(s->arena);
    s->arena = arena;
    s->nodes = kept;
    s->count = count;
}

internal void seen_all(Seen *s, Index *ix, String8 grain) {
    Arena *arena = ArenaAlloc(GB(4));
    SeenNode *now = PushArray(arena, SeenNode, ix->node_count + 1);
    for (u32 i = 0; i < ix->node_count; i++)
        now[i] = seen_node(ix, i);
    seen_keep(s, now, ix->node_count);
    s->grain = Str8Copy(s->arena, grain);
    s->since = OS_NowMs();
    s->in_parts = b_false;
    ArenaRelease(arena);
}

Seen *Seen_Make(Index *ix, String8 grain) {
    Seen *s = (Seen *)calloc(1, sizeof(Seen));
    s->rows_arena = ArenaAlloc(GB(4));
    seen_all(s, ix, grain);
    return s;
}

void Seen_Release(Seen *s) {
    if (!s)
        return;
    ArenaRelease(s->arena);
    ArenaRelease(s->rows_arena);
    free(s);
}

internal void out_ago(Out *o, u64 ms) {
    u64 s = ms / 1000;
    u64 n = s < 120 ? s : s < 7200 ? s / 60 : s / 3600;
    OutF(o, "%llu %s%s ago", (unsigned long long)n,
         s < 120    ? "second"
         : s < 7200 ? "minute"
                    : "hour",
         n == 1 ? "" : "s");
}

/* Something gone and something new that are the same, one of each: it moved. The new one's row says from where */
internal int cmp_same(void const *a, void const *b, void *ctx) {
    (void)ctx;
    ChangeRow *const *x = a, *const *y = b;
    u64 tx = (*x)->was->text, ty = (*y)->was->text;
    return tx != ty ? (tx > ty ? 1 : -1) : (*x > *y) - (*x < *y);
}

internal void find_moved(Index *ix, ChangeRow *rows, u32 count, Arena *arena) {
    ChangeRow **some = PushArray(arena, ChangeRow *, count + 1);
    SeenNode *now = PushArray(arena, SeenNode, count + 1);
    u32 n = 0;
    for (u32 i = 0; i < count; i++) {
        if (rows[i].node != NODE_NONE && rows[i].was)
            continue; /* (it is there, as it was before) */
        if (!rows[i].was) {
            now[i] = seen_node(ix, rows[i].node);
            rows[i].was = &now[i];
        }
        if (rows[i].was->text)
            some[n++] = &rows[i];
    }
    Sort(some, n, sizeof(*some), cmp_same, 0);
    for (u32 i = 0, end; i < n; i = end) {
        for (end = i + 1; end < n && some[end]->was->text == some[i]->was->text;)
            end++;
        if (end != i + 2 || !Str8Match(some[i]->was->kind, some[i + 1]->was->kind))
            continue;
        b32 first_gone = some[i]->node == NODE_NONE;
        if (first_gone == (some[i + 1]->node == NODE_NONE))
            continue;
        ChangeRow *gone = some[i + !first_gone], *came = some[i + first_gone];
        came->what = "moved";
        came->was = gone->was;
        gone->dropped = b_true;
    }
}

internal b32 in_file(Index *ix, u32 n) {
    while (n != NODE_NONE && ix->nodes[n].kind_id != Kind_File)
        n = ix->nodes[n].parent;
    return n != NODE_NONE;
}

internal void out_change(Index *ix, ChangeRow const *r, Out *o) {
    OutF(o, "  %s  ", r->what);
    if (r->node == NODE_NONE) {
        Node gone = { .kind = r->was->kind, .name = r->was->name, .id = r->was->id };
        out_node(o, &gone);
    } else {
        Node *n = &ix->nodes[r->node];
        out_node(o, n);
        if (n->line0 && in_file(ix, n->parent))
            OutF(o, "  lines %u-%u", n->line0, n->line1);
        if (Str8Match(Str8C(r->what), Str8Lit("moved"))) {
            OutStr(o, Str8Lit("  was "));
            out_line(o, r->was->id, r->was->id.size);
        }
        if (n->label.size) {
            OutStr(o, Str8Lit("  "));
            out_line(o, n->label, 100);
        }
        if (n->child_count)
            OutF(o, "  (%u inside)", n->child_count);
    }
    OutStr(o, Str8Lit("\n"));
}

/* what is told of a place, worked out into the rows of the last answer; and from now on it counts as seen */
internal void seen_compare(Seen *s, Index *ix, u32 at, u32 source, Arena *arena) {
    b32 in_sight = (source & Source_InSight) != 0;
    u32 *order = Idx_PreOrder(ix, arena);
    b32 *within = PushArray(arena, b32, ix->node_count + 1), *told = PushArray(arena, b32, ix->node_count + 1);
    /* new; but what was only on the way to a place that was seen is so if something in it is */
    b32 *is_new = PushArray(arena, b32, ix->node_count + 1), *holds_new = PushArray(arena, b32, ix->node_count + 1);
    SeenNode *now = PushArray(arena, SeenNode, ix->node_count + s->count + 1); /* what will have been seen */
    SeenNode const **was = PushArray(arena, SeenNode const *, ix->node_count + 1);
    ChangeRow *rows = PushArray(arena, ChangeRow, ix->node_count + s->count + 1);
    u32 kept = 0, count = 0;
    u64 place = id_key(ix->nodes[at].id);

    for (u32 i = 0; i < ix->node_count; i++) {
        u32 n = order[i], parent = ix->nodes[n].parent;
        within[n] = n == at || (parent != NODE_NONE && within[parent]);
        SeenNode is = seen_node(ix, n);
        SeenNode const *there = seen_find(s, is.key);
        was[n] = there && !there->way ? there : 0;
        if (within[n])
            now[kept++] = is;
        else if (there)
            now[kept++] = *there;
    }
    for (u32 up = ix->nodes[at].parent; up != NODE_NONE; up = ix->nodes[up].parent)
        if (!seen_find(s, id_key(ix->nodes[up].id))) {
            now[kept] = seen_node(ix, up);
            now[kept++].way = b_true;
        }
    /* gone: the outermost, and what held it is told by that */
    for (u32 i = 0; i < s->count; i++) {
        SeenNode const *n = &s->nodes[i];
        if (Idx_Find(ix, n->id) != NODE_NONE)
            continue;
        if (in_sight || (at != ix->root && !seen_within(s, n, place))) {
            now[kept++] = *n;
            continue;
        }
        if (n->way)
            continue;
        SeenNode const *up = n->parent ? seen_find(s, n->parent) : 0;
        while (up && up->way && Idx_Find(ix, up->id) == NODE_NONE)
            up = up->parent ? seen_find(s, up->parent) : 0;
        u32 held_by = up ? Idx_Find(ix, up->id) : NODE_NONE;
        if (up && held_by == NODE_NONE)
            continue;
        rows[count++] = (ChangeRow){ .node = NODE_NONE, .was = n, .what = "gone" };
        if (held_by != NODE_NONE)
            told[held_by] = b_true;
    }
    u32 gone = count;
    for (u32 i = ix->node_count; i-- > 0;) {
        u32 n = order[i], parent = ix->nodes[n].parent;
        is_new[n] = !was[n] && (holds_new[n] || !seen_find(s, id_key(ix->nodes[n].id)));
        if (parent != NODE_NONE)
            holds_new[parent] |= is_new[n];
    }
    /* from the inside out: the last of the order first */
    for (u32 i = ix->node_count; i-- > 0;) {
        u32 n = order[i], parent = ix->nodes[n].parent;
        if (!within[n])
            continue;
        /* (a directory's hash is of what is in it, and that may have been told when it was asked for by itself) */
        b32 sum = (source & Source_Files) && ix->nodes[n].kind_id == Kind_Dir;
        b32 tells = is_new[n] ? !in_sight && (n == at || parent == NODE_NONE || !is_new[parent])
                              : was[n] && !told[n] && !sum && seen_node(ix, n).says != was[n]->says;
        if (tells)
            rows[count++] = (ChangeRow){ .node = n, .was = was[n], .what = is_new[n] ? "new" : "different" };
        if ((tells || told[n]) && parent != NODE_NONE)
            told[parent] = b_true;
    }
    find_moved(ix, rows, count, arena);

    ArenaClear(s->rows_arena);
    s->place = Str8Copy(s->rows_arena, ix->nodes[at].id);
    s->rows = PushArray(s->rows_arena, String8, count + 1);
    s->row_count = 0;
    char const *const kinds[] = { "new", "gone", "moved", "different" };
    u32 of_kind[ArrayCount(kinds)] = { 0 };
    for (u32 i = 0; i < count; i++) {
        /* (in the map's order, and what is gone last) */
        ChangeRow *r = i < count - gone ? &rows[count - 1 - i] : &rows[i - (count - gone)];
        if (r->dropped)
            continue;
        for (u32 k = 0; k < ArrayCount(kinds); k++)
            of_kind[k] += Str8Match(Str8C(r->what), Str8C(kinds[k]));
        Out row = OutMake();
        out_change(ix, r, &row);
        s->rows[s->row_count++] = Str8Copy(s->rows_arena, OutString(&row));
        ArenaRelease(row.arena);
    }

    Out head = OutMake();
    OutF(&head, "Since you %s", s->asked ? "last asked" : "first looked at this map");
    if (!s->in_parts) {
        OutStr(&head, Str8Lit(", "));
        out_ago(&head, OS_NowMs() - s->since);
    }
    OutStr(&head, Str8Lit(": "));
    if (!s->row_count)
        OutStr(&head, Str8Lit("nothing changed"));
    for (u32 k = 0, before = 0; k < ArrayCount(kinds); k++)
        if (of_kind[k])
            OutF(&head, "%s%u %s", before++ ? ", " : "", of_kind[k], kinds[k]);
    if (at != ix->root)
        OutF(&head, " in %.*s", Str8Expand(ix->nodes[at].id));
    OutStr(&head, Str8Lit(".\n"));
    if (in_sight)
        OutStr(&head, Str8Lit("This map holds only what the user looks at: what came or went isn't told.\n"));
    s->head = Str8Copy(s->rows_arena, OutString(&head));
    ArenaRelease(head.arena);

    String8 grain = Str8Copy(arena, s->grain);
    seen_keep(s, now, kept);
    s->grain = Str8Copy(s->arena, grain);
    s->in_parts = at != ix->root;
    if (!s->in_parts)
        s->since = OS_NowMs();
    s->asked = b_true;
}

void Seen_Changes(Seen *s, Index *ix, u32 at, String8 grain, u32 source, u32 from, Arena *arena, Out *o) {
    if (!Str8Match(grain, s->grain)) {
        OutStr(o, Str8Lit("The user changed the map's detail level since: its places have other names now, so nothing "
                          "can be compared. From now on it can.\n"));
        ArenaClear(s->rows_arena);
        s->row_count = 0;
        s->place = Str8(0, 0);
        seen_all(s, ix, grain);
        s->asked = b_true;
        return;
    }
    if (from > 1 && !Str8Match(s->place, ix->nodes[at].id)) {
        OutStr(o, Str8Lit("There is no answer for this place to go on in: ask without from.\n"));
        return;
    }
    if (from <= 1)
        seen_compare(s, ix, at, source, arena);
    OutStr(o, s->head);
    u32 k = from > 1 ? Min(from - 1, s->row_count) : 0, first = k;
    if (from > 1 && k == s->row_count)
        OutF(o, "There is no number %u: the last is %u.\n", from, s->row_count);
    for (; k < s->row_count && k - first < ASK_ROWS; k++) {
        if (k > first && OutString(o).size + s->rows[k].size > ASK_BYTES)
            break;
        OutStr(o, s->rows[k]);
    }
    if (k < s->row_count)
        OutF(o, "and %u more; go on with from=%u\n", s->row_count - k, k + 1);
}
