/*
 * What another map of the window has to do with this one: the boxes that stand for what was chosen there are lit (the window
 * finds them out: app_links.c). Part of view.c.
 *
 * They are lit in a colour of their own, not as what is picked here: it is the other map that says so, and nothing here is
 * selected by it. What comes only by way of something nearer is paler. It is kept by id, so it stays through a new index, and
 * goes when the window says so, or when something is chosen here.
 */

#define LINKED_MOST 500

/* draws one box that is lit (linked_each) */
typedef void LinkedFrame(View *v, void *to, u32 seen, b32 paler, b32 within);

internal void linked_clear(View *v) {
    v->linked_count = v->linked_note_len = v->link_ask_count = 0;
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

/* Is enough of it in sight to be recognised? Half of it; or, of one that is larger than the map's part of the window, so much that
 * it fills a good part of that. A sliver at the edge is not */
internal b32 linked_recognised(View *v, u32 k) {
    if (v->ring.on) {
        u32 node = linked_at(v, k), at = node == NONE ? NONE : rep(v, node);
        return at != NONE && at != v->ix->root && ring_middle_seen(v, at);
    }
    f32 x, y, w, h;
    u32 seen;
    if (!linked_box(v, k, &x, &y, &w, &h, &seen))
        return b_false;
    f32 across = Min(x + w, v->W) - Max(x, 0), down = Min(y + h, v->H) - Max(y, 0), part = across * down;
    return part >= w * h / 2 || part >= v->W * v->H / 3;
}

/* does it lie in another one that is lit? */
internal b32 linked_within(View *v, u32 node, Str8HashMap *lit) {
    for (u32 up = N(v, node)->parent; up != NONE; up = N(v, up)->parent)
        if (Str8HashMapFind(lit, N(v, up)->id))
            return b_true;
    return b_false;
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
    for (u32 k = 0; k < v->linked_count && !in_sight; k++)
        in_sight = !v->linked[k].through && linked_recognised(v, k);
    if (go || !in_sight)
        linked_go(v);
}

/* Each box that stands for something that is lit, once, as the strongest of what is in it; `within`: it lies in another of them */
internal void linked_each(View *v, LinkedFrame *frame, void *to) {
    enum {
        Paler = 1,
        Strong,
        Drawn
    };
    ArenaTemp t = ScratchGet(0, 0);
    Str8HashMap how = { .arena = t.arena };
    for (u32 k = 0; k < v->linked_count; k++) {
        u32 node = linked_at(v, k), seen = node == NONE ? NONE : rep(v, node);
        if (seen == NONE || seen == v->ix->root)
            continue;
        u64 *is = Str8HashMapAdd(&how, N(v, seen)->id, 0);
        *is = Max(*is, v->linked[k].through ? Paler : Strong);
    }
    for (u32 k = 0; k < v->linked_count; k++) {
        u32 node = linked_at(v, k), seen = node == NONE ? NONE : rep(v, node);
        if (seen == NONE || seen == v->ix->root)
            continue;
        u64 *is = Str8HashMapFind(&how, N(v, seen)->id);
        if (*is == Drawn)
            continue;
        b32 paler = *is == Paler;
        *is = Drawn;
        frame(v, to, seen, paler, linked_within(v, seen, &how));
    }
    ScratchRelease(t);
}

/* Only framed, so that each keeps its own colours; and what lies in one that is framed already has a thin line */
internal void linked_frame(View *v, void *to, u32 seen, b32 paler, b32 within) {
    (void)to;
    Box64 b = cur_box(v, seen);
    f32 x = (f32)(b.x * v->s + v->ox), y = (f32)(b.y * v->s + v->oy), w = (f32)(b.w * v->s), h = (f32)(b.h * v->s);
    if (x + w <= 0 || y + h <= 0 || x >= v->W || y >= v->H)
        return;
    f32 thick = within ? 1 : U(v, paler ? 1.5f : 3), out = within ? 0 : 2;
    v->tilt_z = stand_z(v, seen);
    Gfx_Frame(v->g, x - out, y - out, w + 2 * out, h + 2 * out, thick, Fade(v->pal.linked, paler ? 0.4f : 1));
    v->tilt_z = 0;
}

internal void draw_linked(View *v) {
    linked_each(v, linked_frame, 0);
}

void View_SetLinkAsk(View *v, String8 const *rows, u32 count) {
    v->link_ask_count = Min(count, (u32)LINK_ASKS);
    for (u32 k = 0; k < v->link_ask_count; k++) {
        v->link_ask_len[k] = (u32)text_cut(rows[k], sizeof(v->link_ask[k]));
        MemCopy(v->link_ask[k], rows[k].str, v->link_ask_len[k]);
    }
}

void View_SetLinkChosen(View *v, b32 chosen) {
    v->link_chosen = chosen;
}

/* a press on one of those rows; false: it was on none */
internal b32 link_press(View *v, Hot *h) {
    if (!h || h->kind != Hot_LinkFolder)
        return b_false;
    command(v, VCmd_LinkFolder, Str8(0, 0), h->arg, Str8(0, 0));
    return b_true;
}

/* At the foot, over the notes there and beside the panel of the selection: why nothing is lit, or what is to be known of it; and
 * what the user is asked about it, a row each */
internal void draw_linked_note(View *v) {
    if (!v->linked_note_len)
        return;
    Gfx *g = v->g;
    f32 fs = U(v, 12), lh = U(v, 17), rh = U(v, 24), left = U(v, 12), pad = U(v, 10);
    if (v->sel.at != NONE && !v->look.panels_hidden && v->info_w > 0 && v->W - (v->info_x + v->info_w) > U(v, 220))
        left = v->info_x + v->info_w + pad;
    f32 room = Min(v->W - left - U(v, 12), U(v, 520)), inner = room - 2 * pad, w = 0;
    String8 lines[4];
    u32 n =
        wrap_text(v, Font_Sans, fs, Str8(v->linked_note, v->linked_note_len), inner, inner, lines, ArrayCount(lines));
    for (u32 i = 0; i < n; i++)
        w = Max(w, g->text_width(g->ctx, Font_Sans, fs, lines[i]));
    w = v->link_ask_count ? room : w + 2 * pad;
    f32 h = lh * (f32)n + rh * (f32)v->link_ask_count + U(v, 8), x = left + (v->W - left - U(v, 12) - w) / 2,
        y = v->H - U(v, 62) - h;
    g->rect(g->ctx, x, y, w, h, v->pal.panel);
    if (v->link_ask_count) { /* (it is to be clicked: a panel as the others are) */
        Gfx_Frame(g, x, y, w, h, 1, v->pal.panel_line);
        hot_add(v, x, y, w, h, Hot_Panel, 0);
    }
    for (u32 i = 0; i < n; i++)
        g->text(g->ctx, Font_Sans, fs, x + pad, y + U(v, 4) + lh * ((f32)i + 0.76f), lines[i], v->pal.dim, 0);
    for (u32 k = 0; k < v->link_ask_count; k++) {
        f32 ry = y + U(v, 4) + lh * (f32)n + rh * (f32)k;
        spot(v, x + U(v, 4), ry, w - U(v, 8), rh, Hot_LinkFolder, k, Spot_Pointer);
        ArenaTemp t = ScratchGet(0, 0);
        String8 said = middle_cut(v, t.arena, Font_Sans, fs, Str8(v->link_ask[k], v->link_ask_len[k]), inner);
        g->text(g->ctx, Font_Sans, fs, x + pad, ry + rh * 0.68f, said, v->pal.link, 0);
        ScratchRelease(t);
    }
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
    for (u32 k = 0; k < v->link_ask_count; k++)
        OutF(&o, "ask %.*s\n", (int)v->link_ask_len[k], (char *)v->link_ask[k]);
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
