/*
 * The trail on the map: links taken by hand, one after another, each kept
 * (lopan_trail.c holds the steps; this is taking them, and drawing them).
 * Part of view.c.
 *
 * A link taken from the selection selects its other end and adds a step:
 * the place left stays framed and numbered, with the one link that was
 * taken; the place arrived at shows all of its links, as any selection.
 */

internal b32 trail_on(View *v) {
    return v->trail.count > 1;
}

/* the ids of what a node is in, nearest first, a newline between */
internal String8 trail_within(View *v, u32 node, Arena *arena) {
    Out o = OutMake();
    for (u32 p = N(v, node)->parent; p != NONE; p = N(v, p)->parent) {
        OutStr(&o, N(v, p)->id);
        OutStr(&o, Str8Lit("\n"));
    }
    String8 made = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return made;
}

internal u32 trail_find_node(void *ctx, String8 id) {
    View *v = ctx;
    return Idx_Find(v->ix, id);
}

/* where step k is on the map now: its node, or what is left of where it was (*gone) */
internal u32 trail_node(View *v, u32 k, b32 *gone) {
    return Trail_Where(&v->trail, k, trail_find_node, v, gone);
}

/* How the selection is tied to `to`: the type of the link, and whether it
 * is `to` that uses the selection. False if no link of the selection's
 * leads there. */
internal b32 trail_link_to(View *v, u32 to, String8 *type, b32 *against) {
    u32 want = rep(v, to);
    for (u32 side = 0; side < 2; side++) {
        Rel *list = side == 0 ? v->out : v->in;
        u32 count = side == 0 ? v->out_count : v->in_count;
        for (u32 i = 0; i < count; i++) {
            if (!v->type_on[list[i].type])
                continue;
            if (list[i].node != to && rep(v, list[i].node) != want)
                continue;
            *type = v->types[list[i].type];
            *against = side == 1;
            return b_true;
        }
    }
    return b_false;
}

/* a step from one place to another, by a link of `type`; then there */
internal void trail_step(View *v, u32 from, u32 to, String8 type, b32 against) {
    if (from == NONE || to == NONE || from == to)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    TrailTook took = Trail_Take(&v->trail, N(v, from)->id, trail_within(v, from, t.arena), N(v, to)->id,
                                trail_within(v, to, t.arena), type, against);
    ScratchRelease(t);

    if (took == Trail_Full) {
        char msg[120];
        int n = snprintf(msg, sizeof(msg), TRF("the trail is full at %u steps: Backspace goes back, Esc ends it"),
                         (u32)TRAIL_MAX);
        View_Toast(v, Str8(msg, n), v->now);
        return;
    }

    go_to(v, to, b_true); /* the selection is the trail's current step: the trail stays */

    if (took == Trail_Ring) {
        u32 ring_steps = v->trail.ring_from - v->trail.ring_to + 1;
        char msg[120];
        int n = snprintf(msg, sizeof(msg), TRF("back at step %u: a ring of %u"), v->trail.at + 1, ring_steps);
        View_Toast(v, Str8(msg, n), v->now);
    }
}

/* a link of the selection's taken, to its other end */
internal void trail_take(View *v, u32 to) {
    if (v->sel.at == NONE)
        return;
    String8 type = Str8(0, 0);
    b32 against = b_false;
    trail_link_to(v, to, &type, &against);

    /* to a place that uses the selection: the line where it does is what
     * the reader came for. Found now, while the uses are the selection's */
    b32 has_line = b_false;
    Box64 line = { 0 };
    f64 name_end = 0;
    u32 lit = NONE;
    u32 use = against ? first_use_in(v, to) : NONE;
    if (use != NONE) {
        Ref *r = use_ref(v, use);
        u32 leaf = use_leaf(v, r);
        if (leaf != NONE) {
            has_line = b_true;
            line = use_line_box(v, r, leaf, &name_end);
            lit = v->ref_order[v->uses[use]];
        }
    }

    trail_step(v, v->sel.at, to, type, against);

    /* the place is selected; its using line in the middle, lit for a moment */
    if (has_line && v->sel.at == to) {
        fly_to_line(v, line, name_end);
        v->flash_ref = lit;
        v->flash_t0 = v->now;
    }
}

b32 View_TakeLink(View *v, String8 id) {
    u32 to = v->ix ? Idx_Find(v->ix, id) : NONE;
    if (to == NONE)
        return b_false;
    trail_take(v, to);
    return b_true;
}

/* to step k, which stays on the trail with those after it */
internal void trail_goto(View *v, u32 k) {
    if (!Trail_Go(&v->trail, k))
        return;
    /* its own place, or with that gone, what is left of where it was: the
     * trail stays, and the step is itself again when its place comes back */
    u32 node = trail_node(v, k, 0);
    if (node == NONE)
        return;
    v->trail_kept = b_true;
    go_to(v, node, b_true);
    v->trail_kept = b_false;
}

/* A new index: the step the reader is at may have come back (a source
 * that builds what is looked at had dropped it). Selected then, in place of
 * what stood for it. */
internal void trail_index_came(View *v) {
    if (!v->trail.count)
        return;
    u32 node = Idx_Find(v->ix, v->trail.steps[v->trail.at].id);
    if (node == NONE || node == v->sel.at)
        return;
    b32 stood_for_it = v->sel.at == NONE || inside(v, node, v->sel.at);
    if (!stood_for_it)
        return;
    v->trail_kept = v->hist.moves = b_true;
    select_node(v, node);
    v->trail_kept = v->hist.moves = b_false;
    v->hist.off = b_false;
}

/* one step back; false if there is no trail to go back on */
internal b32 trail_back(View *v) {
    if (!trail_on(v) || !Trail_Back(&v->trail))
        return b_false;
    trail_goto(v, v->trail.at);
    return b_true;
}

/* At the trail's start: back to where the reader was before it. The steps
 * walked, and those gone back over, are in the history too: what is on the
 * trail is passed over there, or back would lead onto the trail again. */
internal void trail_leave(View *v) {
    history_keep(v);
    u32 k = v->hist.at;
    while (k && Trail_Find(&v->trail, place_box(&v->hist.places[k])) != NONE)
        k--;
    b32 before = v->hist.count && Trail_Find(&v->trail, place_box(&v->hist.places[k])) == NONE;
    if (before) /* (else the trail is where the reader began) */
        history_jump(v, k);
}

/* A place selected by other means than a link: on the trail, the reader is
 * at that step now; anywhere else, the trail is over. */
internal void trail_selected(View *v, u32 node) {
    if (!v->trail.count)
        return;
    u32 k = node != NONE ? Trail_Find(&v->trail, N(v, node)->id) : NONE;
    if (k != NONE)
        Trail_Go(&v->trail, k);
    else if (!v->trail_kept)
        Trail_Clear(&v->trail);
}

/* only the trail's lines, or the links of the place with them again */
internal void trail_only_toggle(View *v) {
    if (!trail_on(v)) {
        View_Toast(v, TR("no trail yet: click a line to start one"), v->now);
        return;
    }
    v->trail_only = !v->trail_only;
    View_Toast(v, v->trail_only ? TR("only the trail") : TR("the trail, and the links here"), v->now);
}

/* the links of the selection are not drawn: the trail is all there is to see */
internal b32 trail_alone(View *v) {
    return v->trail_only && trail_on(v);
}

/* all of the trail in sight; false without one */
internal b32 trail_fit(View *v) {
    if (!trail_on(v))
        return b_false;
    f64 x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (u32 k = 0; k < v->trail.count; k++) {
        u32 node = trail_node(v, k, 0);
        if (node == NONE)
            continue;
        Box64 b = v->box[node];
        x0 = Min(x0, b.x);
        y0 = Min(y0, b.y);
        x1 = Max(x1, b.x + b.w);
        y1 = Max(y1, b.y + b.h);
    }
    if (x1 < x0)
        return b_false;
    Box64 all = { x0, y0, x1 - x0, y1 - y0 };
    Camera was = camera_goal(v);
    fly_to_box(v, all, 0);
    history_viewed(v, was);
    return b_true;
}

/* ---- drawing ---- */

/* a step's box on the screen, as it is drawn now (a closed box stands for what is in it) */
typedef struct {
    u32 node; /* what stands for it on screen; NONE: nothing of it is left */
    b32 gone; /* its own place is not in the index now: this is what it was in */
    f32 x, y, w, h;
} TrailBox;

internal TrailBox trail_box(View *v, u32 k) {
    TrailBox tb = { 0 };
    u32 node = trail_node(v, k, &tb.gone);
    tb.node = node == NONE ? NONE : rep(v, node);
    if (tb.node == NONE)
        return tb;
    Box64 b = cur_box(v, tb.node);
    tb.x = (f32)(b.x * v->s + v->ox);
    tb.y = (f32)(b.y * v->s + v->oy);
    tb.w = (f32)(b.w * v->s);
    tb.h = (f32)(b.h * v->s);
    return tb;
}

/* where the straight way from a box's middle to a point leaves the box */
internal void trail_edge(TrailBox *b, f32 to_x, f32 to_y, f32 *x, f32 *y) {
    f32 cx = b->x + b->w / 2, cy = b->y + b->h / 2;
    f32 dx = to_x - cx, dy = to_y - cy;
    f32 kx = (b->w / 2) / (fabsf(dx) + 1e-6f);
    f32 ky = (b->h / 2) / (fabsf(dy) + 1e-6f);
    f32 k = Min(1, Min(kx, ky));
    *x = cx + dx * k;
    *y = cy + dy * k;
}

/* an arrow's head at (x, y), pointing the way (dx, dy) goes */
internal void trail_head(View *v, f32 x, f32 y, f32 dx, f32 dy, Color c) {
    f32 len = sqrtf(dx * dx + dy * dy);
    if (len < 1)
        return;
    f32 ux = dx / len, uy = dy / len;
    f32 size = U(v, 11), spread = U(v, 5);
    f32 bx = x - ux * size, by = y - uy * size; /* the head's base, behind its point */
    Gfx_Line(v->g, x, y, bx - uy * spread, by + ux * spread, U(v, 3), c);
    Gfx_Line(v->g, x, y, bx + uy * spread, by - ux * spread, U(v, 3), c);
}

/* the link taken from one step to another: a curve between their edges,
 * its head at the end the link itself points to */
internal void draw_trail_link(View *v, u32 from, u32 to, b32 against, f32 strength) {
    TrailBox a = trail_box(v, from);
    TrailBox b = trail_box(v, to);
    if (a.node == NONE || b.node == NONE || a.node == b.node)
        return; /* both in one closed box: no line to draw */

    /* in the selection's colour, not a link's: a step walked is neither "depends on" nor
     * "used by" any more; its arrow says which way the link points */
    Color c = Fade(v->pal.sel, strength);
    f32 ax, ay, bx, by;
    trail_edge(&a, b.x + b.w / 2, b.y + b.h / 2, &ax, &ay);
    trail_edge(&b, a.x + a.w / 2, a.y + a.h / 2, &bx, &by);
    f32 mx = (ax + bx) / 2 - (by - ay) * 0.10f;
    f32 my = (ay + by) / 2 + (bx - ax) * 0.10f;
    Gfx_Curve(v->g, ax, ay, mx, my, bx, by, U(v, 3.5f), c);

    if (against)
        trail_head(v, ax, ay, ax - mx, ay - my, c);
    else
        trail_head(v, bx, by, bx - mx, by - my, c);
}

/* The trail: each link taken, from the edge of one step to the edge of the
 * next, its head at the end the link itself points to (what is used, not
 * what was walked to); each step framed and numbered in the order walked.
 * Steps gone back from are faint: they go when another way is taken. */
internal void draw_trail(View *v) {
    if (!trail_on(v)) {
        v->trail_only = b_false; /* the next trail starts with the links in sight */
        return;
    }
    Gfx *g = v->g;
    Trail *t = &v->trail;

    for (u32 k = 1; k < t->count; k++)
        draw_trail_link(v, k - 1, k, t->steps[k].against, k <= t->at ? 0.9f : 0.3f);
    if (t->ring)
        draw_trail_link(v, t->ring_from, t->ring_to, t->ring_against, 0.9f);

    /* frames and numbers over the lines; steps in one closed box share a tag */
    for (u32 k = 0; k < t->count;) {
        TrailBox b = trail_box(v, k);
        u32 last = k;
        while (last + 1 < t->count && b.node != NONE && trail_box(v, last + 1).node == b.node)
            last++;
        if (b.node == NONE) {
            k = last + 1;
            continue;
        }
        b32 current = k <= t->at && t->at <= last;
        b32 ahead = k > t->at;
        f32 strength = ahead ? 0.35f : b.gone ? 0.5f : 1.0f;
        Color c = Fade(v->pal.sel, strength);
        if (!current)
            Gfx_Frame(g, b.x - 1, b.y - 1, b.w + 2, b.h + 2, U(v, 2), c);

        char text[120];
        int len = last > k ? snprintf(text, sizeof(text), "%u\xe2\x80\x93%u", k + 1, last + 1)
                           : snprintf(text, sizeof(text), "%u", k + 1);
        if (!current) {
            String8 name = display_name(v, trail_node(v, k, 0));
            len += snprintf(text + len, sizeof(text) - len, "  %.*s", (int)text_cut(name, 40), (char *)name.str);
        }
        pill(v, Font_Bold, U(v, 12), b.x + b.w / 2, b.y - U(v, 12), Str8(text, len), c);
        k = last + 1;
    }
}

/* a step as the list at the top words it: its number and its name, a long name cut in its middle */
internal int trail_bar_word(View *v, u32 k, char *text, usize size) {
    u32 node = trail_node(v, k, 0);
    String8 name = node != NONE ? display_name(v, node) : v->trail.steps[k].id;
    if (name.size <= 22)
        return snprintf(text, size, "%u %.*s", k + 1, (int)name.size, (char *)name.str);

    /* both ends tell; each cut where a character ends, not inside one */
    usize head = text_cut(name, 10);
    usize tail_at = text_tail(name, 10);
    return snprintf(text, size, "%u %.*s\xe2\x80\xa6%.*s", k + 1, (int)head, (char *)name.str,
                    (int)(name.size - tail_at), (char *)name.str + tail_at);
}

/* The steps as a list across the top, between the search and the cards:
 * each a number and a name, a click away. The current one stands out;
 * those gone back from are faint. Too many for the room: the first stays,
 * then a gap, then as many of the last as fit. */
internal void draw_trail_bar(View *v) {
    if (!trail_on(v))
        return;
    Gfx *g = v->g;
    Trail *t = &v->trail;
    f32 fs = U(v, 12.5f);
    f32 h = U(v, 28);
    f32 pad = U(v, 10);
    f32 gap = U(v, 6); /* between two steps, where the arrow is */
    f32 arrow_w = g->text_width(g->ctx, Font_Sans, fs, Str8Lit("\xe2\x86\x92")) + gap * 2;

    f32 top;
    f32 left = U(v, 12) + search_w(v) + U(v, 10);
    f32 right = top_row_left(v, b_true, &top) - U(v, 10);
    if (v->edit_mode || v->look.follow)
        top += U(v, 36); /* the chips of those modes are there */
    /* at the end of the list, the switch for seeing the trail alone */
    String8 only = TR("only");
    f32 only_w = g->text_width(g->ctx, Font_Bold, fs, only) + gap * 4;

    f32 room = right - left - pad * 2 - only_w;
    if (room < U(v, 160))
        return;

    /* each step's words and their width */
    char text[TRAIL_MAX][40];
    int len[TRAIL_MAX];
    f32 width[TRAIL_MAX];
    for (u32 k = 0; k < t->count; k++) {
        len[k] = trail_bar_word(v, k, text[k], sizeof(text[k]));
        width[k] = choice_width(v, fs, Str8(text[k], len[k]));
    }

    /* which are shown: all, or the first and the last that fit after a gap */
    f32 dots_w = g->text_width(g->ctx, Font_Sans, fs, Str8Lit("\xe2\x80\xa6")) + arrow_w;
    f32 all = 0;
    for (u32 k = 0; k < t->count; k++)
        all += width[k] + (k ? arrow_w : 0);
    u32 tail_from = 1; /* the first step shown after step 0 */
    if (all > room) {
        f32 used = width[0] + dots_w;
        tail_from = t->count;
        while (tail_from > 1 && used + width[tail_from - 1] + arrow_w <= room) {
            used += width[tail_from - 1] + arrow_w;
            tail_from--;
        }
        all = used;
    }
    b32 cut = tail_from > 1;

    panel(v, left, top, all + pad * 2 + only_w, h);
    f32 x = left + pad;
    f32 base = top + h * 0.66f;
    for (u32 k = 0; k < t->count; k++) {
        if (k >= 1 && k < tail_from)
            continue;
        if (k) {
            if (cut && k == tail_from) {
                x +=
                    g->text(g->ctx, Font_Sans, fs, x + gap, base, Str8Lit("\xe2\x86\x92 \xe2\x80\xa6"), v->pal.dim, 0) +
                    gap;
                x += gap;
            }
            g->text(g->ctx, Font_Sans, fs, x + gap, base, Str8Lit("\xe2\x86\x92"), v->pal.dim, 0);
            x += arrow_w;
        }
        b32 current = k == t->at;
        b32 ahead = k > t->at;
        b32 over = mouse_in(v, x - gap / 2, top, width[k] + gap, h);
        if (over && !current)
            Gfx_Round(g, x - gap / 2, top + U(v, 4), width[k] + gap, h - U(v, 8), U(v, CORNER), v->pal.hover);
        Color ink = current ? v->pal.ink : ahead ? Fade(v->pal.dim, 0.6f) : v->pal.dim;
        g->text(g->ctx, current ? Font_Bold : Font_Sans, fs, x, base, Str8(text[k], len[k]), ink, 0);
        hot_add(v, x - gap / 2, top, width[k] + gap, h, Hot_TrailStep, k);
        x += width[k];
    }

    /* the switch: a line apart from the steps, lit while the trail is alone */
    f32 switch_x = x + gap;
    f32 switch_w = only_w - gap;
    g->rect(g->ctx, switch_x, top + U(v, 6), 1, h - U(v, 12), v->pal.panel_line);
    b32 over_switch = mouse_in(v, switch_x, top, switch_w, h);
    if (v->trail_only)
        Gfx_Round(g, switch_x + gap / 2, top + U(v, 4), switch_w - gap, h - U(v, 8), U(v, CORNER),
                  Fade(v->pal.turn, 0.22f));
    else if (over_switch)
        Gfx_Round(g, switch_x + gap / 2, top + U(v, 4), switch_w - gap, h - U(v, 8), U(v, CORNER), v->pal.hover);
    g->text(g->ctx, v->trail_only ? Font_Bold : Font_Sans, fs, switch_x + gap * 1.5f, base, only,
            v->trail_only ? v->pal.ink : v->pal.dim, 0);
    hot_add(v, switch_x, top, switch_w, h, Hot_TrailOnly, 0);
}

/* for a script: the steps, the current one marked, those whose place is gone said so */
internal void trail_state(View *v, Out *o) {
    if (!v->trail.count)
        return;
    OutF(o, "trail %u at %u\n", v->trail.count, v->trail.at + 1);
    for (u32 k = 0; k < v->trail.count; k++) {
        TrailStep *s = &v->trail.steps[k];
        b32 gone = b_false;
        trail_node(v, k, &gone);
        OutF(o, "trail_step %u %.*s %s%.*s%s\n", k + 1, Str8Expand(s->id), s->against ? "<" : ">", Str8Expand(s->link),
             gone ? " gone" : "");
        char word[40];
        int word_len = trail_bar_word(v, k, word, sizeof(word));
        OutF(o, "trail_word %.*s\n", word_len, word); /* as the list at the top has it */
    }
    if (trail_alone(v))
        OutStr(o, Str8Lit("trail_only\n"));
    if (v->trail.ring)
        OutF(o, "trail_ring %u %u\n", v->trail.ring_from + 1, v->trail.ring_to + 1);
}
