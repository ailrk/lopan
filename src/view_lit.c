/*
 * What was selected stays lit in another grain. Part of view.c.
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

/* the nodes that are lit in the index there is */
internal void lit_again(View *v) {
    v->lit_count = 0;
    if (!v->chosen_len || !v->ix)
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
 * drawn: a source marks the box too. The one place around something in code
 * has nobody to mark its box, so there the box stands for it. */
internal void draw_lit(View *v) {
    for (u32 i = 0; i < v->lit_count; i++) {
        u32 node = v->lit[i].node;
        u32 seen = rep(v, node);
        if (seen == NONE || (seen != node && !of_files(v)))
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
