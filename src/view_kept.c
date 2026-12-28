/*
 * What the view holds of an index, and what becomes of it when another
 * index comes. Part of view.c.
 *
 * A node is a number in one index. The next index (a file saved, a row
 * added at a source) gives the same things other numbers, so a number kept
 * from before means another node, or none. Four faults came of that in one
 * day: a drag that ended, a value written to another row, a rename of
 * another function, a search that emptied itself.
 *
 * So nothing of an index is held by its number across indexes but through
 * here:
 *
 *   NodeRef    a node held: its number in the index there is, and its id,
 *              name and hash, by which it is found in the next (hold sets
 *              it; nothing else writes one)
 *   held[]     every field of the View that is of an index: a NodeRef, an
 *              array of them, a place in a list of the index, or the count
 *              of a list that the last frame or the last index made. Each
 *              says what becomes of it
 *   held_again at a new index, each of them in turn. View_SetIndex calls
 *              it and does nothing of the kind by hand
 *
 * A field of the View that is of an index and is not in held[] is a fault.
 * tests/run.sh holds the two against each other (`held` in a script lists
 * the table), and sets every one of them before an index that changes.
 *
 * What an id promises. An id is a path and a name (src/a.c#yak, or
 * a.js#A.close for a method of a class): it finds the same thing again
 * while no second thing of that name comes before it in what it is in.
 * Then the id names the newcomer. So a node is found by its id first, and
 * if its content is the same that is the end of it. If the content
 * differs, the one node of that name in the same parent that has the old
 * content is it. When neither tells (it was edited, and it has or had a
 * namesake beside it), what only looks goes by the id; what writes to
 * files (a rename, the menu) is let go with a word, not guessed. Namesakes
 * are only ever looked for among the children of the same parent: two
 * classes that each have the same `close()` are two ids, and never each
 * other's. Pins, the trail and the history keep an id alone (they are
 * saved as text): they go by the id.
 */

enum {
    NODE_REF_ID = 1024,
    NODE_REF_NAME = 160,
    NODE_REF_HASH = 128, /* (a source's hashes are its own: longer than the 32 of lopan's) */
};

/* (the type is before the View, which has them: view.c) */

internal String8 ref_id(NodeRef *r) {
    return Str8(r->id, r->id_len);
}

/* how many children of `parent` have this name; *alike: the one among them
 * with this hash, if exactly one has it (NONE if none, or more than one) */
internal u32 namesakes_in(Index *ix, u32 parent, String8 name, String8 hash, u32 *alike) {
    u32 count = 0;
    u32 with_hash = 0;
    *alike = NONE;
    for (u32 c = ix->nodes[parent].first_child; c != NONE; c = ix->nodes[c].next_sibling) {
        Node *n = &ix->nodes[c];
        if (!Str8Match(n->name, name))
            continue;
        count++;
        if (hash.size && Str8Match(n->hash, hash)) {
            with_hash++;
            *alike = c;
        }
    }
    if (with_hash != 1)
        *alike = NONE;
    return count;
}

/* The node an id that was kept names in this index. One that fitted is looked up; one that was cut is the node
 * whose id is as long as it was, begins as it did and hashes the same: looked for among all, which only a
 * source with ids past NODE_REF_ID pays, and only for what is held */
internal u32 kept_find(Index *ix, u8 const *start, u32 len, u32 size, u64 hash) {
    if (size <= len)
        return Idx_Find(ix, Str8((u8 *)start, len));
    for (u32 i = 0; i < ix->node_count; i++) {
        String8 id = ix->nodes[i].id;
        if (id.size == size && MemMatch(id.str, start, len) && Str8Hash(id) == hash)
            return i;
    }
    return NONE;
}

/* what a NodeRef keeps of a node, written from the node as it is in this index */
internal void ref_keep(Index *ix, NodeRef *r, u32 node) {
    Node *n = &ix->nodes[node];
    r->at = node;
    r->id_len = (u32)Min(n->id.size, (usize)NODE_REF_ID);
    MemCopy(r->id, n->id.str, r->id_len);
    r->id_size = (u32)n->id.size;
    r->id_hash = r->id_size > r->id_len ? Str8Hash(n->id) : 0;
    r->name_len = (u32)Min(n->name.size, (usize)NODE_REF_NAME);
    MemCopy(r->name, n->name.str, r->name_len);
    r->hash_len = (u32)Min(n->hash.size, (usize)NODE_REF_HASH);
    MemCopy(r->hash, n->hash.str, r->hash_len);

    r->parent_len = r->parent_size = 0;
    r->parent_hash = 0;
    r->namesakes = 1;
    if (n->parent == NONE)
        return;
    String8 parent_id = ix->nodes[n->parent].id;
    r->parent_len = (u32)Min(parent_id.size, (usize)NODE_REF_ID);
    MemCopy(r->parent, parent_id.str, r->parent_len);
    r->parent_size = (u32)parent_id.size;
    r->parent_hash = r->parent_size > r->parent_len ? Str8Hash(parent_id) : 0;
    u32 unused;
    r->namesakes = namesakes_in(ix, n->parent, n->name, Str8(0, 0), &unused);
}

/* this node, from now: held by what will find it again */
internal void hold(View *v, NodeRef *r, u32 node) {
    r->at = node;
    r->id_len = r->name_len = r->hash_len = r->parent_len = 0;
    r->id_size = r->parent_size = 0;
    r->namesakes = 0;
    r->sure = b_true;
    if (node == NONE || !v->ix)
        return;
    ref_keep(v->ix, r, node);
}

/* A node held, found in the index that came: its number there, or NONE.
 * r->sure says whether it is certainly the same thing.
 *
 *   1. The node its id names, if its content is the same: that is it, and
 *      nothing else is looked at (two methods alike to the byte in two
 *      classes are each their own id).
 *   2. Else, in the same parent, the one node of its name that has the old
 *      content: the id came to name a newcomer above it. Only if there is
 *      exactly one such.
 *   3. Else, if there are fewer of its name than there were, it is gone.
 *   4. Else the node its id names, changed. Sure only if it was the one
 *      of its name in its parent and still is: with a namesake, now or
 *      before, the id may have passed to the other. */
internal void ref_again(Index *ix, NodeRef *r) {
    if (r->at == NONE)
        return;
    String8 name = Str8(r->name, r->name_len);
    String8 hash = Str8(r->hash, r->hash_len);
    u32 by_id = kept_find(ix, r->id, r->id_len, r->id_size, r->id_hash);
    u32 namesakes_before = r->namesakes;

    b32 unchanged = by_id != NONE && hash.size && Str8Match(ix->nodes[by_id].hash, hash);
    if (unchanged) {
        ref_keep(ix, r, by_id);
        r->sure = b_true;
        return;
    }

    u32 parent = r->parent_len ? kept_find(ix, r->parent, r->parent_len, r->parent_size, r->parent_hash) : NONE;
    u32 alike = NONE;
    u32 namesakes_now = 0;
    if (parent != NONE)
        namesakes_now = namesakes_in(ix, parent, name, hash, &alike);
    else if (!r->parent_len && by_id != NONE)
        namesakes_now = 1; /* the outermost: it is in nothing, and there is one of it */
    if (alike != NONE) {
        ref_keep(ix, r, alike);
        r->sure = b_true;
        return;
    }

    /* fewer of its name than there were, and none has its content: it is the
     * one that went, and its id has passed to another (the first of two f
     * deleted: the second is called f now). But an id that is there under
     * another name has passed to nobody: it isn't made from the name, and
     * the name says what changes (a count, a size, a state) */
    b32 same_name = by_id != NONE && Str8Match(Str8Prefix(ix->nodes[by_id].name, NODE_REF_NAME), name);
    b32 it_went = same_name && namesakes_now < namesakes_before;
    if (by_id == NONE || it_went) {
        r->at = NONE;
        return;
    }
    ref_keep(ix, r, by_id);
    r->sure = !same_name || (namesakes_before <= 1 && namesakes_now <= 1);
}

/* ---- the table ---- */

typedef enum {
    Held_Node,  /* a NodeRef */
    Held_Nodes, /* an array of them, with its count: all found again, or the whole let go */
    Held_Place, /* a u32 that is a place in a list of the index (a mention, a hunk): NONE at a new one */
    Held_Count, /* the count of a list the last frame, or the last index, made: 0 at a new one */
    Held_Asked, /* the length of an id asked for that is no node yet (v->asked_id): gone to when it has come */
} HeldKind;

typedef enum {
    Then_Follow,  /* found again; let go only if it is gone */
    Then_Let_Go,  /* always let go: it was of that moment (what the pointer is over, a box in the hand) */
    Then_If_Same, /* followed only if the thing did not change at all (text picked out of it) */
} HeldThen;

typedef struct {
    char const *name;
    HeldKind kind;
    usize at;       /* where in the View */
    usize count_at; /* Held_Nodes: where its count is */
    u32 stride;     /* Held_Nodes: sizeof one (a NodeRef) */
    HeldThen then;
    b32 writes;                             /* it is what an edit will be made to: followed only when sure */
    char const *said;                       /* what the reader is told when theirs is let go; 0: nothing */
    void (*let_go)(View *v, b32 held_some); /* what else goes with it; 0: nothing */
} Held;

internal void prompt_let_go(View *v, b32 held_some) {
    if (held_some)
        v->searching = b_false; /* the box at the top was about it */
}

internal void menu_let_go(View *v, b32 held_some) {
    if (held_some)
        v->menu_open = b_false;
}

internal void text_let_go(View *v, b32 held_some) {
    Unused(held_some);
    v->tsel_drag = b_false;
}

#define HELD_AT(field) offsetof(View, field)

internal Held held[] = {
    /* what the reader chose: found again */
    { "sel", Held_Node, HELD_AT(sel), 0, 0, Then_Follow, b_false, 0, 0 },
    { "multi", Held_Nodes, HELD_AT(multi), HELD_AT(multi_count), sizeof(NodeRef), Then_Follow, b_false,
      "a place that was picked is no longer there", 0 },
    { "way", Held_Nodes, HELD_AT(way), HELD_AT(way_count), sizeof(NodeRef), Then_Follow, b_false,
      "the path shown is no longer there", 0 },
    { "down_node", Held_Node, HELD_AT(down_node), 0, 0, Then_Follow, b_false, 0, 0 },

    /* what an edit is about to be made to: found again when it is sure which, else let go and said */
    { "prompt_node", Held_Node, HELD_AT(prompt_node), 0, 0, Then_Follow, b_true,
      "what this was about is no longer there", prompt_let_go },
    { "menu_node", Held_Node, HELD_AT(menu_node), 0, 0, Then_Follow, b_true, 0, menu_let_go },
    { "moving", Held_Node, HELD_AT(moving), 0, 0, Then_Let_Go, b_true, "the map changed: the move was let go", 0 },
    { "drop", Held_Node, HELD_AT(drop), 0, 0, Then_Let_Go, b_false, 0, 0 },

    /* text picked out of a piece of code: its lines and bytes are of that text */
    { "tsel_node", Held_Node, HELD_AT(tsel_node), 0, 0, Then_If_Same, b_false,
      "the text changed: nothing is picked out", text_let_go },

    /* what the pointer is over: found again by the pointer at its next move */
    { "hover", Held_Node, HELD_AT(hover), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "hover_cut", Held_Node, HELD_AT(hover_cut), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "hover_diff_node", Held_Node, HELD_AT(hover_diff_node), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "hover_ref", Held_Place, HELD_AT(hover_ref), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "hover_diff", Held_Place, HELD_AT(hover_diff), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "flash_ref", Held_Place, HELD_AT(flash_ref), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "use_at", Held_Place, HELD_AT(use_at), 0, 0, Then_Let_Go, b_false, 0, 0 },

    /* lists of node numbers that a frame leaves for the next input, or an index for its frames */
    { "hot_count", Held_Count, HELD_AT(hot_count), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "link_count", Held_Count, HELD_AT(link_count), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "arrow_count", Held_Count, HELD_AT(arrow_count), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "turn_count", Held_Count, HELD_AT(turn_count), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "spot_count", Held_Count, HELD_AT(spot_count), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "pick_count", Held_Count, HELD_AT(pick_count), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "block_count", Held_Count, HELD_AT(block_count), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "head_spots", Held_Count, HELD_AT(head_spots), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "touched_count", Held_Count, HELD_AT(touched_count), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "wanted_count", Held_Count, HELD_AT(wanted_count), 0, 0, Then_Let_Go, b_false, 0, 0 },
    { "lit_count", Held_Count, HELD_AT(lit_count), 0, 0, Then_Let_Go, b_false, 0, 0 }, /* (found again: view_lit.c) */
    { "hit_count", Held_Count, HELD_AT(hit_count), 0, 0, Then_Let_Go, b_false, 0, 0 }, /* (searched again: view.c) */

    /* a place a source found that is not on the map yet: held by its id alone, until the source brings it */
    { "asked_id_len", Held_Asked, HELD_AT(asked_id_len), 0, 0, Then_Follow, b_false, 0, 0 },
};

/* ---- a place asked for by its id (View_AskFor) ----
 *
 * A search can find what the map does not have: a source that builds only
 * what is looked at knows of more (docs/remote.md, find). What it found is
 * an id and no node, so no NodeRef can hold it. It is kept as text. While
 * it is, whoever tells the source what is selected tells it this id
 * (View_AskedFor), and the source brings the place with what it is in.
 * When an index has it, it is selected and gone to, and is asked for no
 * more. Nothing is drawn as selected before that. Whoever asked lets it go
 * when it is given up (View_AskedDrop: a click, Esc, looks that brought
 * nothing); another project lets it go by itself. */

void View_AskFor(View *v, String8 id) {
    v->editor.sought.on = b_false;
    v->hist.to = NONE;
    v->asked_id_len = (u32)Min(id.size, sizeof(v->asked_id));
    MemCopy(v->asked_id, id.str, v->asked_id_len);
}

String8 View_AskedFor(View *v) {
    return Str8(v->asked_id, v->asked_id_len);
}

void View_AskedDrop(View *v) {
    v->editor.sought.on = b_false;
    v->hist.to = NONE;
    v->asked_id_len = 0;
}

/* A value is being typed: whatever comes waits till that is written or given up (View_AskedTick) */
internal b32 asked_waits(View *v) {
    return v->editor.open && v->editor.cell.typing;
}

/* at a new index: it has come (selected, and v->asked_came says to go there), or it is still asked for */
internal void asked_again(View *v, Index *ix, b32 same_project) {
    v->asked_came = b_false;
    if (!v->asked_id_len)
        return;
    if (!same_project) {
        v->asked_id_len = 0;
        return;
    }
    u32 node = Idx_Find(ix, View_AskedFor(v));
    if (node == NONE || asked_waits(v))
        return;
    hold(v, &v->sel, node);
    v->asked_came = b_true;
    v->asked_id_len = 0;
}

/* one node of the table, at a new index: where it is now, or let go. True if it is still held */
internal b32 held_node_again(Held *h, NodeRef *r, Index *ix, b32 same_project) {
    if (r->at == NONE)
        return b_false;
    b32 follow = same_project && h->then != Then_Let_Go;
    if (follow) {
        u8 hash_before[NODE_REF_HASH];
        u32 hash_before_len = r->hash_len;
        MemCopy(hash_before, r->hash, r->hash_len);

        ref_again(ix, r);

        b32 changed = r->at != NONE && !Str8Match(Str8(hash_before, hash_before_len), Str8(r->hash, r->hash_len));
        if (h->writes && !r->sure)
            r->at = NONE;
        if (h->then == Then_If_Same && changed)
            r->at = NONE;
    } else {
        r->at = NONE;
    }
    if (r->at == NONE)
        r->id_len = r->name_len = r->hash_len = r->parent_len = 0;
    return r->at != NONE;
}

/* Everything the view holds of an index, at a new one. What the reader had
 * made and is let go is said, once (the first such word). */
internal void held_again(View *v, Index *ix, b32 same_project, f64 now) {
    char const *said = 0;
    for (u32 k = 0; k < ArrayCount(held); k++) {
        Held *h = &held[k];
        u8 *field = (u8 *)v + h->at;
        b32 held_some = b_false;
        b32 kept = b_true;

        switch (h->kind) {
        case Held_Node: {
            NodeRef *r = (NodeRef *)field;
            held_some = r->at != NONE;
            kept = held_node_again(h, r, ix, same_project);
        } break;
        case Held_Nodes: {
            u32 *count = (u32 *)((u8 *)v + h->count_at);
            held_some = *count != 0;
            for (u32 i = 0; i < *count; i++) {
                NodeRef *r = (NodeRef *)(field + (usize)i * h->stride);
                if (!held_node_again(h, r, ix, same_project))
                    kept = b_false;
            }
            if (!kept)
                *count = 0; /* a path with a step gone is no path */
        } break;
        case Held_Place:
            *(u32 *)field = NONE;
            continue;
        case Held_Count:
            *(u32 *)field = 0;
            continue;
        case Held_Asked:
            asked_again(v, ix, same_project);
            continue;
        }

        if (kept || !held_some)
            continue;
        if (h->let_go)
            h->let_go(v, held_some);
        if (h->said && same_project && !said)
            said = h->said;
    }
    if (said)
        View_Toast(v, Tr(Str8C(said)), now);
}

/* ---- for a script (tests/run.sh): the table as it stands, and a way to make any of it hold something ---- */

/* A line for each entry: `held NAME KIND`, then what it holds. A node: the
 * id it was held by, the id and the hash of the node it is at now (the
 * two ids differ only where the id came to name another). `-`: nothing. */
String8 View_Held(View *v, Arena *arena) {
    Out o = OutMake();
    char const *kinds[] = { "node", "nodes", "place", "count", "asked" };
    for (u32 k = 0; k < ArrayCount(held); k++) {
        Held *h = &held[k];
        u8 *field = (u8 *)v + h->at;
        OutF(&o, "held %s %s", h->name, kinds[h->kind]);
        u32 count = 1;
        if (h->kind == Held_Nodes)
            count = *(u32 *)((u8 *)v + h->count_at);
        if (h->kind == Held_Asked) {
            if (v->asked_id_len)
                OutF(&o, " %.*s", Str8Expand(View_AskedFor(v)));
            else
                OutStr(&o, Str8Lit(" -"));
            count = 0;
        } else if (h->kind == Held_Place || h->kind == Held_Count) {
            u32 value = *(u32 *)field;
            if (value == NONE)
                OutStr(&o, Str8Lit(" -"));
            else
                OutF(&o, " %u", value);
            count = 0;
        }
        if (h->kind == Held_Nodes && !count)
            OutStr(&o, Str8Lit(" -"));
        for (u32 i = 0; i < count; i++) {
            NodeRef *r = (NodeRef *)(field + (usize)i * (h->kind == Held_Nodes ? h->stride : 0));
            if (r->at == NONE || !v->ix || r->at >= v->ix->node_count) {
                OutStr(&o, r->at == NONE ? Str8Lit(" -") : Str8Lit(" OUT-OF-THE-INDEX"));
                continue;
            }
            Node *n = N(v, r->at);
            OutF(&o, " %.*s %.*s %.*s", Str8Expand(ref_id(r)), Str8Expand(n->id), Str8Expand(n->hash));
        }
        OutStr(&o, Str8Lit("\n"));
    }
    String8 made = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return made;
}

/* entry NAME made to hold the node ID (a list gets one more), or the number given. False if there is no such entry or node */
b32 View_HeldSet(View *v, String8 name, String8 what) {
    if (!v->ix)
        return b_false;
    for (u32 k = 0; k < ArrayCount(held); k++) {
        Held *h = &held[k];
        if (!Str8Match(Str8C(h->name), name))
            continue;
        u8 *field = (u8 *)v + h->at;
        if (h->kind == Held_Asked) {
            View_AskFor(v, what); /* an id that need not be a node: that is the point of it */
            return b_true;
        }
        if (h->kind == Held_Place || h->kind == Held_Count) {
            *(u32 *)field = (u32)Str8ToU64(what, 10);
            return b_true;
        }
        u32 node = Idx_Find(v->ix, what);
        if (node == NONE)
            return b_false;
        if (h->kind == Held_Node) {
            hold(v, (NodeRef *)field, node);
            return b_true;
        }
        u32 *count = (u32 *)((u8 *)v + h->count_at);
        hold(v, (NodeRef *)(field + (usize)*count * h->stride), node);
        (*count)++;
        return b_true;
    }
    return b_false;
}
