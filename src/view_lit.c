/*
 * What was selected stays lit in another grain, and what an agent wants to
 * show together is lit. Part of view.c.
 *
 * A type's chunks, by address, are in a hundred places: there is no node to
 * select any more, but it is still what the reader is looking at. So the id
 * that was selected is kept (chosen), and the nodes it is in now are drawn
 * with the outline that places picked together have:
 *
 *   a source's map   the nodes it marks, `a ID lit SHARE` (docs/remote.md),
 *                    fainter where only a part of the node is it
 *   a map of code    the nearest place around it that this grain has: a
 *                    function's file, at the grain of files
 *
 * Several places that somebody shows at once (the inbox) have that outline,
 * too (shown). They aren't picked together, as with Shift: Delete is for what
 * the reader picked, not for what an agent points at.
 *
 * It ends when the reader selects anything, or presses Esc (select_node).
 * Going back to a grain that has the id selects it again (cmd_grain).
 */

/* the nearest place around a definition that this map has: its id cut at the
 * last dot or # of its name, till one is found (src/a.c#A.run, #A, src/a.c) */
internal u32 lit_around(View *v, String8 id) {
    usize name_at = id.size;
    while (name_at > 0 && id.str[name_at - 1] != '#')
        name_at--;
    if (!name_at)
        return NONE; /* a file or a folder: it has no name of a definition */
    for (usize end = id.size; end >= name_at; end--) {
        b32 cut = end + 1 == name_at || (end < id.size && id.str[end] == '.');
        u32 node = cut ? Idx_Find(v->ix, Str8Prefix(id, end)) : NONE;
        if (node != NONE)
            return node;
    }
    return Idx_Find(v->ix, Str8Prefix(id, name_at - 1));
}

/* the places shown together, as far as this index has them; in another grain, the nearest around each */
internal void lit_shown(View *v) {
    v->lit = PushArrayNoZero(v->ix_arena, Lit, INBOX_PLACES);
    for (String8 rest = Str8(v->shown, v->shown_len); rest.size && v->lit_count < INBOX_PLACES;) {
        String8 id = Str8Eat(&rest, '\n');
        u32 node = Idx_Find(v->ix, id);
        if (node == NONE && of_files(v))
            node = lit_around(v, id);
        b32 had = node == NONE;
        for (u32 i = 0; i < v->lit_count; i++)
            had |= v->lit[i].node == node;
        if (!had)
            v->lit[v->lit_count++] = (Lit){ node, 1 };
    }
}

/* Places named by somebody else, a line each: lit together, and the map goes to where all of them are in view. One alone
 * is selected. How many there are on this map; with none, nothing happens */
internal u32 lit_show(View *v, String8 places) {
    u32 nodes[INBOX_PLACES], count = 0;
    while (places.size && count < INBOX_PLACES) {
        u32 node = place_find(v, Str8Eat(&places, '\n'));
        b32 had = node == NONE;
        for (u32 i = 0; i < count; i++)
            had |= nodes[i] == node;
        if (!had)
            nodes[count++] = node;
    }
    if (!count)
        return 0;
    if (count == 1) {
        go_to(v, nodes[0], b_true);
        return 1;
    }
    Camera was = camera_goal(v);
    select_node(v, NONE);
    f64 x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (u32 i = 0; i < count; i++) {
        String8 id = N(v, nodes[i])->id;
        if (v->shown_len + id.size + 1 <= sizeof(v->shown)) {
            MemCopy(v->shown + v->shown_len, id.str, id.size);
            v->shown_len += (u32)id.size;
            v->shown[v->shown_len++] = '\n';
        }
        Box64 b = v->box[nodes[i]];
        x0 = Min(x0, b.x);
        y0 = Min(y0, b.y);
        x1 = Max(x1, b.x + b.w);
        y1 = Max(y1, b.y + b.h);
    }
    lit_again(v);
    fly_to_box(v, (Box64){ x0, y0, x1 - x0, y1 - y0 }, reading_scale(v));
    history_viewed(v, was);
    return count;
}

/* the nodes that are lit in the index there is */
internal void lit_again(View *v) {
    v->lit_count = 0;
    if (!v->ix)
        return;
    if (v->shown_len) {
        lit_shown(v);
        return;
    }
    if (!v->chosen_len)
        return;
    Index *ix = v->ix;
    String8 key = Str8Lit("lit");
    u32 marked = 0;
    for (u32 i = 0; i < ix->attr_count; i++)
        marked += Str8Match(ix->attrs[i].key, key);
    v->lit = PushArrayNoZero(v->ix_arena, Lit, marked + 1);

    ArenaTemp t = ScratchGet(0, 0);
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, key) || a->node == NONE || a->node == ix->root)
            continue;
        f32 share = (f32)atof((char *)Str8CStr(t.arena, a->value));
        if (share > 0)
            v->lit[v->lit_count++] = (Lit){ a->node, Min(share, 1) };
    }
    ScratchRelease(t);
    if (v->lit_count || !of_files(v))
        return;
    u32 around = lit_around(v, View_Chosen(v));
    if (around != NONE)
        v->lit[v->lit_count++] = (Lit){ around, 1 };
}

void View_SetChosen(View *v, String8 id) {
    /* (one longer than that would be cut, and name another thing) */
    v->chosen_len = id.size <= sizeof(v->chosen) ? (u32)id.size : 0;
    MemCopy(v->chosen, id.str, v->chosen_len);
    lit_again(v);
}

String8 View_Chosen(View *v) {
    return Str8(v->chosen, v->chosen_len);
}

/* for a script: a line for each node lit, `SHARE ID` */
String8 View_Lit(View *v, Arena *arena) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    for (u32 i = 0; i < v->lit_count; i++)
        OutF(&o, "%.2f %.*s\n", (f64)v->lit[i].share, Str8Expand(N(v, v->lit[i].node)->id));
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* Each lit node that is itself on screen. One inside a closed box is not
 * drawn: a source marks the box too. The one place around something in code,
 * and what somebody shows, have nobody to mark their box: it stands for them. */
internal void draw_lit(View *v) {
    for (u32 i = 0; i < v->lit_count; i++) {
        u32 node = v->lit[i].node;
        u32 seen = rep(v, node);
        if (seen == NONE || (seen != node && !of_files(v) && !v->shown_len))
            continue;
        Box64 b = cur_box(v, seen);
        f32 x = (f32)(b.x * v->s + v->ox), y = (f32)(b.y * v->s + v->oy);
        f32 w = (f32)(b.w * v->s), h = (f32)(b.h * v->s);
        if (x + w < v->vx0 || y + h < v->vy0 || x > v->vx1 || y > v->vy1)
            continue;
        f32 strong = 0.35f + 0.65f * v->lit[i].share;
        v->tilt_z = stand_z(v, seen);
        Gfx_Frame(v->g, x - 1, y - 1, w + 2, h + 2, U(v, 2), Fade(v->pal.sel, strong));
        v->tilt_z = 0;
    }
}
