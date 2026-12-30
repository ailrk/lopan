/*
 * What another map of the window has to do with this one: the boxes that stand for what was chosen there are lit (the window
 * finds them out: app_links.c). Part of view.c.
 *
 * They are lit in a colour of their own, not as what is picked here: it is the other map that says so, and nothing here is
 * selected by it. What comes only by way of something nearer is paler. It is kept by id, so it stays through a new index, and
 * goes when the window says so, or when something is chosen here.
 */

#define LINKED_MOST 500

internal void linked_clear(View *v) {
    v->linked_count = v->linked_note_len = 0;
}

/* where they are in the index there is */
internal u32 linked_at(View *v, u32 k) {
    return v->ix ? Idx_Find(v->ix, v->linked[k].id) : NONE;
}

/* the box on the screen that stands for one: itself, or the closed one it is in. False: none is there */
internal b32 linked_box(View *v, u32 k, f32 *x, f32 *y, f32 *w, f32 *h, u32 *seen) {
    u32 node = linked_at(v, k);
    *seen = node == NONE ? NONE : rep(v, node);
    if (*seen == NONE || *seen == v->ix->root)
        return b_false;
    Box64 b = cur_box(v, *seen);
    *x = (f32)(b.x * v->s + v->ox), *y = (f32)(b.y * v->s + v->oy);
    *w = (f32)(b.w * v->s), *h = (f32)(b.h * v->s);
    return *x + *w > 0 && *y + *h > 0 && *x < v->W && *y < v->H;
}

/* to where they are: the ones that aren't only `through`, if there are any */
internal void linked_go(View *v) {
    b32 near_ones = b_false;
    for (u32 k = 0; k < v->linked_count; k++)
        near_ones |= !v->linked[k].through && linked_at(v, k) != NONE;
    f64 x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (u32 k = 0; k < v->linked_count; k++) {
        u32 node = linked_at(v, k);
        if (node == NONE || (near_ones && v->linked[k].through))
            continue;
        Box64 b = v->box[node];
        x0 = Min(x0, b.x);
        y0 = Min(y0, b.y);
        x1 = Max(x1, b.x + b.w);
        y1 = Max(y1, b.y + b.h);
    }
    if (x0 > x1)
        return;
    Camera was = camera_goal(v);
    fly_to_box(v, (Box64){ x0, y0, x1 - x0, y1 - y0 }, reading_scale(v));
    history_viewed(v, was);
}

void View_SetLinked(View *v, ViewLinked const *hits, u32 count, String8 note, b32 go) {
    if (!v->linked_arena) {
        if (!count && !note.size)
            return;
        v->linked_arena = ArenaAlloc(MB(64));
    }
    ArenaClear(v->linked_arena);
    linked_clear(v);
    v->linked = PushArray(v->linked_arena, ViewLinked, Min(count, (u32)LINKED_MOST) + 1);
    for (u32 k = 0; k < count && v->linked_count < LINKED_MOST; k++) {
        ViewLinked *to = &v->linked[v->linked_count++];
        *to = hits[k];
        to->id = Str8Copy(v->linked_arena, hits[k].id);
    }
    v->linked_note_len = (u32)text_cut(note, sizeof(v->linked_note));
    MemCopy(v->linked_note, note.str, v->linked_note_len);
    if (!v->ix || !v->linked_count || v->W <= 0)
        return;
    b32 in_sight = b_false;
    for (u32 k = 0; k < v->linked_count && !in_sight; k++) {
        f32 x, y, w, h;
        u32 seen;
        in_sight = linked_box(v, k, &x, &y, &w, &h, &seen) && !v->linked[k].through;
    }
    if (go || !in_sight)
        linked_go(v);
}

internal void draw_linked(View *v) {
    ArenaTemp t = ScratchGet(0, 0);
    /* one box may stand for many that are in it: drawn once, by the strongest */
    Str8HashMap done = { .arena = t.arena };
    for (u32 pass = 0; pass < 2; pass++)
        for (u32 k = 0; k < v->linked_count; k++) {
            f32 x, y, w, h;
            u32 seen;
            if (v->linked[k].through != (pass == 1) || !linked_box(v, k, &x, &y, &w, &h, &seen))
                continue;
            u64 *had = Str8HashMapFind(&done, N(v, seen)->id);
            if (had)
                continue;
            *Str8HashMapAdd(&done, N(v, seen)->id, 0) = 1;
            f32 strong = pass ? 0.4f : 1;
            v->tilt_z = stand_z(v, seen);
            v->g->rect(v->g->ctx, x, y, w, h, Fade(v->pal.linked, 0.10f * strong));
            Gfx_Frame(v->g, x - 2, y - 2, w + 4, h + 4, U(v, pass ? 1.5f : 3), Fade(v->pal.linked, strong));
            v->tilt_z = 0;
        }
    ScratchRelease(t);
}

/* one line at the foot: why nothing is lit, or what is to be known of it */
internal void draw_linked_note(View *v) {
    if (!v->linked_note_len)
        return;
    Gfx *g = v->g;
    f32 fs = U(v, 12), h = U(v, 22);
    u8 buf[sizeof(v->linked_note) + 4];
    String8 said;
    text_fit(v, Font_Sans, fs, Str8(v->linked_note, v->linked_note_len), v->W - U(v, 40), &said, buf, sizeof(buf));
    f32 w = g->text_width(g->ctx, Font_Sans, fs, said) + U(v, 20), x = (v->W - w) / 2, y = v->H - h;
    g->rect(g->ctx, x, y, w, h, v->pal.panel);
    g->text(g->ctx, Font_Sans, fs, x + U(v, 10), y + h * 0.68f, said, v->pal.dim, 0);
}

/* for a script: `SHARE ID`, `through` behind it; and the note */
String8 View_Linked(View *v, Arena *arena) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    for (u32 k = 0; k < v->linked_count; k++)
        OutF(&o, "%.2f %.*s%s\n", (f64)v->linked[k].share, Str8Expand(v->linked[k].id),
             v->linked[k].through ? " through" : "");
    if (v->linked_note_len)
        OutF(&o, "note %.*s\n", (int)v->linked_note_len, (char *)v->linked_note);
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* ---- the other maps, for the menu ---- */

void View_SetOtherMaps(View *v, ViewOther const *all, u32 count) {
    v->other_count = Min(count, (u32)ArrayCount(v->others));
    for (u32 k = 0; k < v->other_count; k++) {
        v->others[k].no = all[k].no;
        v->others[k].name_len = (u32)text_cut(all[k].name, sizeof(v->others[k].name));
        MemCopy(v->others[k].name, all[k].name.str, v->others[k].name_len);
    }
}
