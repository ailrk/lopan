/*
 * A new index for the view (View_SetIndex, View_Relaid): measured against
 * the one before it, so boxes move from where they were and changes light
 * up; what is computed once per index (kinds of node, hubs, the order of
 * mentions, the log of changes).
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

internal int cmp_u64v(void const *a, void const *b, void *ctx) {
    (void)ctx;
    u64 x = *(u64 const *)a, y = *(u64 const *)b;
    return (x > y) - (x < y);
}

/* within one file: by position, and of two at one place the one first in the index */
internal int cmp_ref_idx(void const *a, void const *b, void *ctx) {
    View *v = (View *)ctx;
    u32 i = *(u32 const *)a, j = *(u32 const *)b;
    Ref *x = &v->ix->refs[i], *y = &v->ix->refs[j];
    if (x->line != y->line)
        return x->line < y->line ? -1 : 1;
    if (x->col != y->col)
        return x->col < y->col ? -1 : 1;
    return (i > j) - (i < j);
}

/* a new index, measured against the one before it (of the same project) */
typedef struct {
    Box64 *box;   /* each node's box now */
    Box64 *from;  /* where it glides from: its old box, or the middle of its parent's */
    f64 *changed; /* when it last changed */
    u8 *change;   /* and what kind of change it was */
    u32 *was_at;  /* its number in the old index (NONE: it is new) */
    b32 any_moved;
    u32 recent[64]; /* the smallest changed places, to visit with `c` */
    u8 recent_new[64];
    u32 recent_count;
    f64 glow_until; /* when what changed now goes dark */
} Arrival;

internal f64 box_distance(Box64 a, Box64 b) {
    return fabs(a.x - b.x) + fabs(a.y - b.y) + fabs(a.w - b.w) + fabs(a.h - b.h);
}

/* each node's box, and for the same project: where it was, and when it changed */
internal void arrival_compare(View *v, Index *old, Index *ix, b32 same_project, f64 now, Arrival *a) {
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *nd = &ix->nodes[i];
        a->box[i].x = nd->x;
        a->box[i].y = nd->y;
        a->box[i].w = nd->w;
        a->box[i].h = nd->h;
        /* where it was is for the glide from an old layout to this one: a
         * project just opened has none, and the pages are not touched
         * (View_Relaid fills them when there is one) */
        if (!same_project) {
            continue;
        }
        a->from[i] = a->box[i];
        u32 was = a->was_at[i] = Idx_Find(old, nd->id);
        if (was == NONE) {
            a->changed[i] = now;
            continue;
        }
        a->from[i] = v->box[was];
        a->changed[i] = v->changed[was];
        a->change[i] = v->change[was];
        if (!Str8Match(old->nodes[was].hash, nd->hash)) {
            a->changed[i] = now;
            a->change[i] = Change_Plain;
        }
        if (box_distance(a->from[i], a->box[i]) > 0.01) {
            a->any_moved = b_true;
        }
    }
}

/* what kind of change a source said a node had: lit now in that kind's
 * colour, its records changed or not (busy: the same, again and again) */
internal void arrival_kinds(Index *ix, f64 now, Arrival *a) {
    for (String8 rest = ix->kinds; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        String8 id = Str8Eat(&line, '\t');
        u32 at = id.size ? Idx_Find(ix, id) : NONE;
        if (at == NONE)
            continue;
        a->changed[at] = now;
        a->change[at] = (u8)change_kind(line);
    }
}

/* when what changed now goes dark, the latest of their kinds */
internal void arrival_glow(Index *ix, f64 now, Arrival *a) {
    a->glow_until = 0;
    for (u32 i = 0; i < ix->node_count; i++)
        if (a->changed[i] == now)
            a->glow_until = Max(a->glow_until, now + change_seconds(a->change[i]));
}

/* nodes that only came into sight (a source that builds what is in view): no
 * change, so no glow and nothing for follow or c */
internal void arrival_shown(Index *ix, Arrival *a) {
    for (String8 rest = ix->shown; rest.size;) {
        String8 id = Str8Eat(&rest, '\n');
        u32 at = id.size ? Idx_Find(ix, id) : NONE;
        if (at != NONE)
            a->changed[at] = 0;
    }
}

u32 View_TakeWanted(View *v, Arena *arena, String8 **ids) {
    u32 count = 0;
    *ids = PushArray(arena, String8, v->wanted_count + 1);
    for (u32 k = 0; k < v->wanted_count; k++)
        if (v->ix && v->wanted[k] < v->ix->node_count)
            (*ids)[count++] = Str8Copy(arena, N(v, v->wanted[k])->id);
    v->wanted_count = 0;
    return count;
}

/* a node that is new starts from the middle of where its nearest old parent was */
internal void arrival_new_from_parents(Index *ix, Arrival *a) {
    for (u32 i = 0; i < ix->node_count; i++) {
        if (a->was_at[i] != NONE) {
            continue;
        }
        u32 up = ix->nodes[i].parent;
        while (up != NONE && a->was_at[up] == NONE) {
            up = ix->nodes[up].parent;
        }
        if (up == NONE) {
            continue;
        }
        Box64 pb = a->from[up];
        a->from[i].x = pb.x + pb.w / 2;
        a->from[i].y = pb.y + pb.h / 2;
        a->from[i].w = 0;
        a->from[i].h = 0;
        a->any_moved = b_true;
    }
}

/* the smallest places that changed now: none of their children did. Busy
 * is no change here: nothing to go to, nothing for the log */
internal void arrival_recent(Index *ix, f64 now, Arrival *a) {
    for (u32 i = 0; i < ix->node_count && a->recent_count < ArrayCount(a->recent); i++) {
        if (a->changed[i] != now || a->change[i] == Change_Busy) {
            continue;
        }
        b32 finer = b_false;
        for (u32 c = ix->nodes[i].first_child; c != NONE && !finer; c = ix->nodes[c].next_sibling) {
            finer = a->changed[c] == now && a->change[c] != Change_Busy;
        }
        if (!finer) {
            a->recent_new[a->recent_count] = a->was_at[i] == NONE;
            a->recent[a->recent_count++] = i;
        }
    }
}

/* What each node is drawn as (cls: 0 a directory, 1 a file, 2 what is in a
 * file), and the file it is in. Parents come before children. */
internal void classify_nodes(View *v, Index *ix) {
    u32 *order = Idx_PreOrder(ix, v->ix_arena);
    for (u32 k = 0; k < ix->node_count; k++) {
        u32 i = order[k];
        Node *nd = &ix->nodes[i];
        b32 is_dir = nd->kind_id == Kind_Dir;
        b32 is_file = nd->kind_id == Kind_File;
        v->cls[i] = is_dir ? 0 : is_file ? 1 : 2;
        /* a group among files and directories is drawn and treated as a directory */
        if (nd->kind_id == Kind_Group) {
            v->grp[i] = 1;
            if (nd->parent == NONE || v->cls[nd->parent] == 0) {
                v->cls[i] = 0;
                is_dir = b_true;
            }
        }
        if (is_file) {
            v->file_of[i] = i;
        } else if (nd->parent != NONE && !is_dir) {
            v->file_of[i] = v->file_of[nd->parent];
        } else {
            v->file_of[i] = NONE;
        }
    }
}

/* the edge types there are, each on unless switched off before (changed together: off at first) */
internal void edge_types_again(View *v, Index *ix) {
    String8 was[32];
    b32 was_on[32];
    u32 was_count = v->type_count;
    for (u32 i = 0; i < was_count; i++) {
        was[i] = v->types[i];
        was_on[i] = v->type_on[i];
    }
    v->type_count = 0;
    for (u32 i = 0; i < ix->edge_count && v->type_count < ArrayCount(v->types); i++) {
        String8 t = ix->edges[i].type;
        b32 known = b_false;
        for (u32 k = 0; k < v->type_count && !known; k++) {
            known = Str8Match(v->types[k], t);
        }
        if (known) {
            continue;
        }
        b32 on = !Str8Match(t, Str8Lit("cochange"));
        for (u32 q = 0; q < was_count; q++) {
            if (Str8Match(was[q], t)) {
                on = was_on[q];
            }
        }
        v->types[v->type_count] = Str8Copy(v->arena, t);
        v->type_on[v->type_count++] = on;
    }
}

/* what is not committed (attribute `changed`: mod 1), and what holds such (mod 2) */
internal void uncommitted_again(View *v, Index *ix) {
    v->mod = PushArray(v->ix_arena, u8, ix->node_count + 1);
    v->pending_count = 0;
    v->pending_at = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, Str8Lit("changed")) || a->node == NONE) {
            continue;
        }
        v->mod[a->node] |= 1;
        if (v->pending_count < ArrayCount(v->pending)) {
            v->pending[v->pending_count++] = a->node;
        }
        for (u32 up = ix->nodes[a->node].parent; up != NONE && !(v->mod[up] & 2); up = ix->nodes[up].parent) {
            v->mod[up] |= 2;
        }
    }
}

/* Everyday things: what a quarter of the files with code mention (their
 * lines are hidden, or everything would point at them). Each line from
 * another file to something in a file is a (what, from which file) pair;
 * sorted, each thing's pairs are together and its files are counted. */
internal void find_hubs(View *v, Index *ix) {
    Arena *arena = v->ix_arena;
    u32 n = ix->node_count;
    v->hub = PushArray(arena, u8, n + 1);
    v->hub_count = 0;
    u64 *pairs = PushArrayNoZero(arena, u64, ix->edge_count + 1);
    u8 *is_src = PushArray(arena, u8, n + 1);
    u32 pair_count = 0, src_files = 0;
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        u32 from_file = v->file_of[e->src], to_file = v->file_of[e->dst];
        b32 counts = from_file != NONE && to_file != NONE && from_file != to_file && e->type_id != Edge_Cochange &&
                     v->cls[e->dst] == 2;
        if (!counts) {
            continue;
        }
        pairs[pair_count++] = (u64)e->dst << 32 | from_file;
        if (!is_src[from_file]) {
            is_src[from_file] = 1;
            src_files++;
        }
    }
    if (pair_count > 1) {
        Sort(pairs, pair_count, sizeof(u64), cmp_u64v, 0);
    }

    u32 need = Max(6, src_files / 4);
    for (u32 i = 0; i < pair_count;) {
        u32 what = (u32)(pairs[i] >> 32);
        u32 files = 0;
        u64 last = ~(u64)0;
        u32 j = i;
        for (; j < pair_count && (u32)(pairs[j] >> 32) == what; j++) {
            if (pairs[j] != last) {
                files++;
                last = pairs[j];
            }
        }
        if (files >= need) {
            v->hub[what] = 1;
            v->hub_count++;
        }
        i = j;
    }
}

/* Mentions by file and position: dealt out by file first (in file order,
 * those of no file last), then each file's sorted by position, many short
 * sorts and not one long. ref_start[f]: where file f's begin. */
internal void order_mentions(View *v, Index *ix) {
    Arena *next = v->ix_arena;
    u32 n = ix->node_count;
    v->ref_order = PushArrayNoZero(next, u32, ix->ref_count + 1);
    v->ref_start = PushArrayNoZero(next, u32, n + 2);
    v->uses = PushArrayNoZero(next, u32, ix->ref_count + 1);
    v->use_type = PushArrayNoZero(next, u8, ix->ref_count + 1);
    v->use_count = 0;

    ArenaTemp t = ScratchGet(&next, 1);
    u32 *file = PushArrayNoZero(t.arena, u32, ix->ref_count + 1); /* the file each is in; no file is n */
    for (u32 i = 0; i < ix->ref_count; i++) {
        u32 f = v->file_of[ix->refs[i].src];
        file[i] = f == NONE ? n : f;
    }
    Buckets by_file = Bucket(t.arena, file, 0, ix->ref_count, n + 1);
    u32 *at = by_file.first; /* file f's run: at[f] .. at[f + 1] */
    MemCopy(v->ref_order, by_file.list, sizeof(u32) * ix->ref_count);
    for (u32 f = 0; f <= n; f++) {
        u32 count = at[f + 1] - at[f];
        if (count > 1) {
            Sort(v->ref_order + at[f], count, sizeof(u32), cmp_ref_idx, v);
        }
    }
    ScratchRelease(t);

    for (u32 i = 0; i <= n; i++) {
        v->ref_start[i] = NONE;
    }
    for (u32 i = ix->ref_count; i-- > 0;) {
        u32 f = v->file_of[ix->refs[v->ref_order[i]].src];
        if (f != NONE) {
            v->ref_start[f] = i;
        }
    }
}

/* a change goes on the log of what happened, the oldest dropped when it is full */
internal void feed_add_change(View *v, u32 at, b32 fresh, u8 change, f64 now) {
    Node *nd = N(v, at);
    if (!nd->id.size || nd->id.size > sizeof(v->feed[0].id)) {
        return;
    }
    if (v->feed_count == ArrayCount(v->feed)) {
        for (u32 k = 1; k < v->feed_count; k++) {
            v->feed[k - 1] = v->feed[k];
        }
        v->feed_count--;
    }
    if (v->feed_up) {
        v->feed_up++; /* reading further back: stay on the same lines */
    }

    /* a piece of text between definitions has no name of its own: it is told by its file and line */
    String8 name = display_name(v, at);
    u32 f = v->file_of[at];
    String8 where = Str8(0, 0);
    if (nd->name.size) {
        if (f != NONE && f != at) {
            where = N(v, f)->name;
        } else if (nd->parent != NONE) {
            where = N(v, nd->parent)->id;
        }
    }

    FeedEntry *e = &v->feed[v->feed_count++];
    MemCopy(e->id, nd->id.str, nd->id.size);
    e->id_len = (u32)nd->id.size;
    e->name_len = (u32)Min(name.size, sizeof(e->name));
    MemCopy(e->name, name.str, e->name_len);
    e->where_len = (u32)Min(where.size, sizeof(e->where));
    MemCopy(e->where, where.str, e->where_len);
    e->at = now;
    e->fresh = fresh;
    e->change = change;
    e->kind = Feed_Change;
    e->text_len = 0;
}

/* of what changed, the biggest: one place to look at */
internal u32 biggest_of(Index *ix, u32 *nodes, u32 count) {
    u32 best = nodes[0];
    for (u32 i = 1; i < count; i++) {
        Node *a = &ix->nodes[nodes[i]], *b = &ix->nodes[best];
        if (a->line1 - a->line0 > b->line1 - b->line0) {
            best = nodes[i];
        }
    }
    return best;
}

void View_SetIndex(View *v, Project *p, Index *ix, f64 now) {
    Index *old = v->ix;
    v->wanted_count = 0; /* nodes of the index before */
    if (v->proj != p)
        View_SetStats(v, Str8(0, 0), Str8(0, 0)); /* another project: none of the last one's stats */
    b32 same_project = old && v->proj == p;
    Arena *next = ArenaAlloc(GB(16));
    u32 n = ix->node_count;

    /* what changed since the index before */
    Arrival a = { 0 };
    a.box = PushArrayNoZero(next, Box64, n + 1);
    a.from = PushArrayNoZero(next, Box64, n + 1);
    a.changed = PushArray(next, f64, n + 1);
    a.change = PushArray(next, u8, n + 1);
    a.was_at = PushArrayNoZero(next, u32, n + 1);
    arrival_compare(v, old, ix, same_project, now, &a);
    arrival_kinds(ix, now, &a);
    arrival_shown(ix, &a);
    arrival_glow(ix, now, &a);
    if (same_project) {
        arrival_new_from_parents(ix, &a);
        arrival_recent(ix, now, &a);
    }

    /* the selection, by its id: found again in the new index */
    u8 keep_sel[1024];
    usize keep_n = v->sel_id.size;
    MemCopy(keep_sel, v->sel_id.str, keep_n);

    /* the old index goes (unless it is this one again: it got more records, as a layer ran) */
    if (old && old != ix) {
        Idx_Release(old);
    }
    if (v->ix_arena) {
        ArenaRelease(v->ix_arena);
    }
    v->ix_arena = next;
    v->ix = ix;
    v->proj = p;
    v->box = a.box;
    v->from = a.from;
    v->changed = a.changed;
    v->change = a.change;
    if (same_project) {
        v->glow_until = Max(v->glow_until, a.glow_until);
        for (u32 i = 0; i < n; i++)
            if (a.changed[i] == now && a.change[i] < Change_Count)
                v->kind_seen[a.change[i]] = now; /* for the legend */
    } else {
        MemZero(v->kind_seen, sizeof(v->kind_seen));
        MemZero(v->kind_meaning_len, sizeof(v->kind_meaning_len));
    }
    v->file_of = PushArrayNoZero(next, u32, n + 1);
    v->cls = PushArray(next, u8, n + 1);
    v->grp = PushArray(next, u8, n + 1);
    v->text = PushArray(next, FileText *, n + 1);
    v->acc = PushArray(next, u32, n + 1);
    v->acc_near = PushArray(next, u8, n + 1);
    v->blocks = PushArrayNoZero(next, u32, n + 1);
    v->touched = PushArrayNoZero(next, u32, n + 1);
    v->out = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    v->in = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    v->out_top = PushArrayNoZero(next, Rel, ix->edge_count + 1);
    v->in_top = PushArrayNoZero(next, Rel, ix->edge_count + 1);

    /* what is derived from it */
    classify_nodes(v, ix);
    edge_types_again(v, ix);
    uncommitted_again(v, ix);
    find_hubs(v, ix);
    order_mentions(v, ix);

    /* nothing under the pointer or being dragged any more */
    v->hover = v->hover_ref = v->flash_ref = v->hover_diff = v->tsel_node = NONE;
    v->moving = v->drop = v->down_node = NONE;
    v->down = b_false;
    v->multi_count = 0;
    v->hit_count = 0;
    if (!same_project) {
        v->layer_count = 0;
        v->feed_count = 0;
        v->feed_up = 0;
    }
    layers_rebuild(v);
    select_node(v, keep_n && same_project ? Idx_Find(ix, Str8(keep_sel, keep_n)) : NONE);

    if (!same_project) {
        v->morphing = b_false;
        v->recent_count = 0;
        v->hist_count = v->hist_at = 0;
        v->fitted = b_false;
        v->now = now;
        return;
    }

    /* the same project: boxes glide to their new places, and what changed goes on the log */
    v->morphing = a.any_moved;
    v->morph_t0 = now;
    for (u32 q = 0; q < a.recent_count; q++) {
        feed_add_change(v, a.recent[q], a.recent_new[q], a.change[a.recent[q]], now);
    }
    if (a.recent_count) {
        MemCopy(v->recent, a.recent, sizeof(u32) * a.recent_count);
        v->recent_count = a.recent_count;
        v->recent_at = 0;
        if (v->follow && !v->down) {
            go_to(v, biggest_of(ix, a.recent, a.recent_count), v->W > 0);
            v->recent_at = 1;
        }
    } else {
        v->recent_count = 0; /* node numbers are those of the old index */
    }
    v->now = now;
}

void View_Relaid(View *v, f64 now) {
    Index *ix = v->ix;
    if (!ix)
        return;
    for (u32 i = 0; i < ix->node_count; i++) {
        v->from[i] = cur_box(v, i);
        Node *n = &ix->nodes[i];
        v->box[i].x = n->x;
        v->box[i].y = n->y;
        v->box[i].w = n->w;
        v->box[i].h = n->h;
    }
    v->morphing = b_true;
    v->morph_t0 = now;
    v->now = now;
}
