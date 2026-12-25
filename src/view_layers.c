/*
 * Layers on the map: what the index says there are, and how each is painted.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- layers ---- */

enum {
    Draw_Tint = 1,
    Draw_Kind,
    Draw_Mark,
    Draw_Lines
};

internal String8 layer_name(View *v, u32 k) {
    return Str8(v->layers[k].name, v->layers[k].name_len);
}

internal int cmp_f64_(void const *a, void const *b, void *ctx) {
    (void)ctx;
    f64 x = *(f64 const *)a, y = *(f64 const *)b;
    return (x > y) - (x < y);
}

/* The layers the index names (attributes of the root), keeping which were
 * on; then, per node, what the ones that are on say. */
/* text at most `cap` bytes long into a fixed field */
internal u32 copy_field(u8 *field, usize cap, String8 text) {
    u32 len = (u32)Min(text.size, cap);
    MemCopy(field, text.str, len);
    return len;
}

/* layer-NAME attributes of the root, which say how a layer is drawn and named */
internal String8 layer_attr(Index *ix, Arena *arena, char const *what, String8 name) {
    return Idx_Attr(ix, ix->root, Str8Cat2(arena, Str8C(what), name));
}

/* how a layer is drawn, from what the index says: tint, fade, scale, kind, mark or lines */
internal void layer_drawing(ViewLayer *l, String8 how) {
    l->style = 0;
    if (Str8Match(how, Str8Lit("fade"))) {
        l->style = 1;
    } else if (Str8Match(how, Str8Lit("scale"))) {
        l->style = 2;
    }
    if (Str8Match(how, Str8Lit("tint")) || l->style) {
        l->drawing = Draw_Tint;
    } else if (Str8Match(how, Str8Lit("kind"))) {
        l->drawing = Draw_Kind;
    } else if (Str8Match(how, Str8Lit("mark"))) {
        l->drawing = Draw_Mark;
    } else {
        l->drawing = Draw_Lines;
    }
}

/* the layers the index lists (layer:NAME on the root); one that was on stays on, if it ran */
internal void layers_read(View *v) {
    Index *ix = v->ix;
    ViewLayer was[32];
    u32 was_count = v->layer_count;
    MemCopy(was, v->layers, sizeof(ViewLayer) * was_count);

    v->layer_count = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        b32 a_layer = a->node == ix->root && Str8HasPrefix(a->key, Str8Lit("layer:"));
        if (!a_layer || v->layer_count == ArrayCount(v->layers)) {
            continue;
        }
        String8 name = Str8Skip(a->key, 6);
        if (!name.size || name.size > 47) {
            continue;
        }
        ViewLayer *l = &v->layers[v->layer_count++];
        MemZero(l, sizeof(*l));
        MemCopy(l->name, name.str, name.size);
        l->name_len = (u32)name.size;
        layer_drawing(l, a->value);

        ArenaTemp scratch = ScratchGet(0, 0);
        l->ran = layer_attr(ix, scratch.arena, "layer-ran:", name).size != 0;
        /* in English: translated when drawn */
        l->about_len = copy_field(l->about, sizeof(l->about), layer_attr(ix, scratch.arena, "layer-about:", name));
        l->low_len = copy_field(l->low, sizeof(l->low), layer_attr(ix, scratch.arena, "layer-low:", name));
        l->high_len = copy_field(l->high, sizeof(l->high), layer_attr(ix, scratch.arena, "layer-high:", name));
        ScratchRelease(scratch);

        for (u32 w = 0; w < was_count; w++) {
            b32 same = was[w].name_len == name.size && memcmp(was[w].name, name.str, name.size) == 0;
            if (same) {
                l->on = was[w].on && l->ran;
            }
        }
    }
}

/* the numbers a layer gives, sorted, each once */
internal u32 layer_values(Index *ix, Arena *arena, String8 name, f64 **out) {
    f64 *vals = PushArrayNoZero(arena, f64, ix->attr_count + 1);
    u32 count = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        if (Str8Match(ix->attrs[i].key, name)) {
            vals[count++] = strtod((char *)Str8CStr(arena, ix->attrs[i].value), 0);
        }
    }
    Sort(vals, count, sizeof(f64), cmp_f64_, 0);
    u32 distinct = 0;
    for (u32 i = 0; i < count; i++) {
        if (!i || vals[i] != vals[i - 1]) {
            vals[distinct++] = vals[i];
        }
    }
    *out = vals;
    return distinct;
}

/* where x stands among the sorted values: its index */
internal u32 rank_of(f64 *vals, u32 count, f64 x) {
    u32 lo = 0, hi = count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (vals[mid] < x) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

/* A tint: each node pale to strong by the rank of its value among those
 * there are (one file changed a thousand times does not leave the rest
 * pale). What holds them shows the most of what is inside, while closed. */
internal void layer_tint(View *v, ViewLayer *l, String8 name) {
    Index *ix = v->ix;
    u32 n = ix->node_count;
    v->heat_style = l->style;
    v->heat = PushArrayNoZero(v->ix_arena, f32, n + 1);
    v->heat_own = PushArray(v->ix_arena, u8, n + 1);
    for (u32 i = 0; i < n; i++) {
        v->heat[i] = -1;
    }

    ArenaTemp scratch = ScratchGet(0, 0);
    f64 *vals;
    u32 distinct = layer_values(ix, scratch.arena, name, &vals);
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, name) || a->node == NONE) {
            continue;
        }
        f64 x = strtod((char *)Str8CStr(scratch.arena, a->value), 0);
        u32 rank = rank_of(vals, distinct, x);
        f32 heat = distinct > 1 ? (f32)rank / (f32)(distinct - 1) : 1;
        v->heat[a->node] = l->style == 1 ? 1 - heat : heat; /* fade: the lowest is the strongest */
        v->heat_own[a->node] = 1;
    }
    if (distinct) {
        f64 lowest = vals[0], highest = vals[distinct - 1];
        snprintf(l->range, sizeof(l->range), "%g \xe2\x80\x93 %g", lowest, highest);
        snprintf(l->lo, sizeof(l->lo), "%g", lowest);
        snprintf(l->hi, sizeof(l->hi), "%g", highest);
    }
    ScratchRelease(scratch);

    for (u32 i = n; i-- > 1;) {
        u32 up = N(v, i)->parent;
        if (up != NONE && !v->heat_own[up] && v->heat[i] > v->heat[up]) {
            v->heat[up] = v->heat[i];
        }
    }
}

/* the number of a word of a kind layer (1 to 7), made if new; past seven words the rest share 8 */
internal u8 kind_word(View *v, String8 word) {
    u32 len = (u32)Min(word.size, 39);
    for (u32 w = 0; w < v->kind_count; w++) {
        if (v->kind_lens[w] == len && memcmp(v->kind_words[w], word.str, len) == 0) {
            return (u8)(w + 1);
        }
    }
    if (v->kind_count == 8) {
        return 8;
    }
    u32 w = v->kind_count++;
    v->kind_lens[w] = len;
    MemCopy(v->kind_words[w], word.str, len);
    return (u8)(w + 1);
}

/* How much of what a box holds has each word, for the stripes of a closed
 * box: a part of 255 for each of the eight words, at least 1 for a word
 * that is there at all (one among a thousand is still to be seen). */
internal void kind_shares_of(u32 *votes, u8 *share) {
    u32 all = 0;
    for (u32 q = 1; q <= KIND_WORDS; q++) {
        all += votes[q];
    }
    for (u32 q = 1; q <= KIND_WORDS; q++) {
        u32 part = all ? (u32)((u64)votes[q] * 255 / all) : 0;
        if (votes[q] && !part) {
            part = 1;
        }
        share[q - 1] = (u8)part;
    }
}

/* A kind: each node coloured by its word. What holds them has no word of
 * its own: closed, it shows the words of what is in it, each by its share
 * (draw_kind_stripes). Each node's votes, word by word, are gathered from
 * the bottom up, through every box on the way: a word deep inside is
 * still counted at the top. kind_of of such a box is the word most have. */
internal void layer_kinds(View *v, String8 name) {
    Index *ix = v->ix;
    u32 n = ix->node_count;
    v->kind_of = PushArray(v->ix_arena, u8, n + 1);
    v->kind_own = PushArray(v->ix_arena, u8, n + 1);
    v->kind_share = PushArray(v->ix_arena, u8, (usize)(n + 1) * KIND_WORDS);
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, name) || a->node == NONE || !a->value.size) {
            continue;
        }
        v->kind_of[a->node] = kind_word(v, a->value);
    }
    for (u32 i = 0; i < n; i++) {
        v->kind_own[i] = v->kind_of[i] != 0;
    }

    ArenaTemp scratch = ScratchGet(0, 0);
    enum {
        WORDS = KIND_WORDS + 1
    }; /* votes for words 1 to 8; 0 is none */
    u32 *votes = PushArray(scratch.arena, u32, (usize)(n + 1) * WORDS);
    for (u32 i = n; i-- > 1;) {
        u32 up = N(v, i)->parent;
        if (up == NONE) {
            continue;
        }
        u32 *mine = &votes[(usize)i * WORDS], *theirs = &votes[(usize)up * WORDS];
        if (v->kind_own[i]) {
            theirs[v->kind_of[i]]++;
        } else {
            for (u32 q = 1; q < WORDS; q++) {
                theirs[q] += mine[q];
            }
        }
    }
    for (u32 i = 0; i < n; i++) {
        if (v->kind_own[i]) {
            continue;
        }
        u32 *mine = &votes[(usize)i * WORDS];
        u32 best = 0;
        for (u32 q = 1; q < WORDS; q++) {
            if (mine[q] > mine[best]) {
                best = q;
            }
        }
        if (best && mine[best]) {
            v->kind_of[i] = (u8)best;
        }
        kind_shares_of(mine, &v->kind_share[(usize)i * KIND_WORDS]);
    }
    ScratchRelease(scratch);
}

/* A mark: the nodes that have it (1), and what holds them (2) */
internal void layer_marks(View *v, ViewLayer *l, String8 name) {
    Index *ix = v->ix;
    if (!v->marked) {
        v->marked = PushArray(v->ix_arena, u8, ix->node_count + 1);
    }
    u32 count = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (!Str8Match(a->key, name) || a->node == NONE) {
            continue;
        }
        v->marked[a->node] = 1;
        count++;
        for (u32 up = N(v, a->node)->parent; up != NONE && !v->marked[up]; up = N(v, up)->parent) {
            v->marked[up] = 2;
        }
    }
    snprintf(l->range, sizeof(l->range), "%u", count);
}

/* What the layers that are on paint, worked out again: one tint and one
 * kind at a time, any number of marks. */
internal void layers_rebuild(View *v) {
    if (!v->ix) {
        return;
    }
    layers_read(v);

    /* a lines layer is its edge type, switched with its own row */
    for (u32 k = 0; k < v->layer_count; k++) {
        if (v->layers[k].drawing != Draw_Lines) {
            continue;
        }
        for (u32 t = 0; t < v->type_count; t++) {
            if (Str8Match(v->types[t], layer_name(v, k))) {
                v->type_on[t] = v->layers[k].on;
            }
        }
    }

    v->heat = 0;
    v->kind_of = 0;
    v->marked = 0;
    v->kind_count = 0;
    for (u32 k = 0; k < v->layer_count; k++) {
        ViewLayer *l = &v->layers[k];
        if (!l->on) {
            continue;
        }
        String8 name = layer_name(v, k);
        if (l->drawing == Draw_Tint && !v->heat) {
            layer_tint(v, l, name);
        } else if (l->drawing == Draw_Kind && !v->kind_of) {
            layer_kinds(v, name);
        } else if (l->drawing == Draw_Mark) {
            layer_marks(v, l, name);
        }
    }
}

void View_LayersChanged(View *v, String8 on) {
    if (!v->ix)
        return;
    layers_rebuild(v);
    for (u32 k = 0; k < v->layer_count; k++) {
        if (!on.size || !Str8Match(layer_name(v, k), on) || !v->layers[k].ran)
            continue;
        /* one layer at a time */
        for (u32 o = 0; o < v->layer_count; o++)
            if (o != k) {
                if (v->layers[o].on)
                    command(v, VCmd_Layer, Str8(0, 0), 0, layer_name(v, o));
                v->layers[o].on = b_false;
            }
        v->layers[k].on = b_true;
    }
    layers_rebuild(v);
    /* lines a layer brought are edges like any other: their types may be new */
    u32 sel = v->sel;
    select_node(v, sel);
}

b32 View_MenuPick(View *v, String8 label) {
    if (!v->menu_open)
        return b_false;
    for (u32 k = 0; k < v->menu_count; k++)
        if (v->menu[k].act && Str8HasPrefix(Str8(v->menu[k].label, v->menu[k].label_len), label)) {
            menu_do(v, k);
            return b_true;
        }
    return b_false;
}

void View_ToggleLayer(View *v, String8 name) {
    for (u32 k = 0; k < v->layer_count; k++)
        if (Str8Match(layer_name(v, k), name)) {
            toggle_layer(v, k);
            return;
        }
}

String8 View_LayerValue(View *v, String8 name) {
    if (!v->ix || v->sel == NONE)
        return Str8(0, 0);
    return Idx_Attr(v->ix, v->sel, name);
}

/* one colour of a layer on a box: filled, or (code being read) a border,
 * so the code stays on its own background; `reading` goes from 0 to 1 */
internal void layer_wash(View *v, f32 x, f32 y, f32 w, f32 h, Color c, f32 alpha, f32 reading) {
    Gfx *g = v->g;
    if (reading < 1)
        g->rect(g->ctx, x, y, w, h, Fade(c, alpha * (1 - reading)));
    if (reading > 0 && w > 6 && h > 6) {
        f32 t = Clamp(1.5f, Min(w, h) * 0.02f, U(v, 3));
        Gfx_Frame(g, x, y, w, h, t, Fade(c, Min(1, 0.25f + alpha * 1.4f) * reading));
    }
}

/* how many of the words of the kind layer there are in a box with no word of its own */
internal u32 kind_words_in(View *v, u32 i) {
    u8 *share = &v->kind_share[(usize)i * KIND_WORDS];
    u32 count = 0;
    for (u32 q = 0; q < KIND_WORDS; q++) {
        if (share[q])
            count++;
    }
    return count;
}

/* A closed box that holds more than one word: a stripe for each, in the
 * order of the legend, as wide as its share. No stripe is thinner than a
 * few pixels (or its even part of a narrow box), so the one rare word
 * among many is seen as far out as the box has a colour at all. */
internal void draw_kind_stripes(View *v, u32 i, f32 x, f32 y, f32 w, f32 h) {
    Gfx *g = v->g;
    u8 *share = &v->kind_share[(usize)i * KIND_WORDS];
    u32 count = kind_words_in(v, i);

    u32 all = 0;
    for (u32 q = 0; q < KIND_WORDS; q++)
        all += share[q];

    f32 least = Min(U(v, 4), w / (f32)count);
    f32 by_share = w - least * (f32)count; /* what is left to hand out by share */

    f32 at = x;
    for (u32 q = 0; q < KIND_WORDS; q++) {
        if (!share[q])
            continue;
        f32 stripe = least + by_share * (f32)share[q] / (f32)all;
        g->rect(g->ctx, at, y, stripe, h, Fade(v->pal.kinds[q % 8], 0.30f));
        at += stripe;
    }
}

/* what the layers that are on paint over a node's own colour. `reading`:
 * how far a piece of code is zoomed in to read, 0 to 1 (its colour moves
 * from the whole box to its border) */
internal void draw_layer_paint(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, b32 open, f32 reading) {
    if (v->heat && v->heat[i] >= 0 && (v->heat_own[i] || !open)) {
        f32 t = v->heat[i];
        if (v->heat_style == 2) {
            /* two colours, so both ends are seen: blue low, red high, pale between */
            Color lo = v->pal.kinds[0], hi = v->pal.kinds[5];
            Color c = t < 0.5f ? lo : hi;
            layer_wash(v, x, y, w, h, c, 0.08f + 0.55f * fabsf(t - 0.5f) * 2, reading);
        } else {
            layer_wash(v, x, y, w, h, v->pal.heat, 0.05f + 0.62f * t * t, reading);
        }
    }
    if (v->kind_of && v->kind_of[i] && (v->kind_own[i] || !open)) {
        if (!v->kind_own[i] && kind_words_in(v, i) > 1)
            draw_kind_stripes(v, i, x, y, w, h);
        else
            layer_wash(v, x, y, w, h, v->pal.kinds[(v->kind_of[i] - 1) % 8], 0.30f, reading);
    }
}

internal void draw_layer_mark(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, b32 open) {
    Gfx *g = v->g;
    if (!v->marked || !v->marked[i] || (v->marked[i] == 2 && open))
        return;
    if (w < 6 || h < 6)
        return;
    f32 t = Clamp(1.5f, w * 0.02f, U(v, 3));
    Gfx_Frame(g, x, y, w, h, t, v->pal.mark);
    f32 r = Clamp(2, Min(w, h) * 0.07f, U(v, 6));
    Gfx_Disc(g, x + w - r * 1.6f, y + r * 1.6f, r, v->pal.mark);
}

internal void draw_node(View *v, u32 i) {
    Gfx *g = v->g;
    Node *n = N(v, i);
    Box64 b = cur_box(v, i);
    f64 s = v->s;
    f32 x = (f32)(b.x * s + v->ox), y = (f32)(b.y * s + v->oy), w = (f32)(b.w * s), h = (f32)(b.h * s);
    if (x > v->vx1 || y > v->vy1 || x + w < v->vx0 || y + h < v->vy0)
        return;
    if (w < 1.2f && h < 1.2f)
        return;
    /* interfaces: the code between definitions is not shown */
    if (v->ix->interface && n->first_child == NONE && !n->name.size && n->kind_id == Kind_Text)
        return;
    /* tilted, a box no one opened stands up as a block, drawn after the floor (draw_blocks) */
    if (!v->in_block && is_block(v, i)) {
        v->blocks[v->block_count++] = i;
        return;
    }
    b32 container = n->first_child != NONE;
    u8 cls = v->cls[i];
    Color fill = cls == 0 || v->grp[i] ? v->pal.dir[n->depth % 3] : container ? v->pal.file : leaf_color(v, n->kind);
    g->rect(g->ctx, x, y, w, h, fill);
    b32 open = container && is_open(v, i);
    if (v->heat || v->kind_of) {
        /* code, once its lines show, keeps its own background: the colour goes to its border */
        f32 reading = 0;
        if (!container && n->ncol)
            reading = (f32)clamp01(((f32)(2 * s) - 2.5f * v->ui) / (3.5f * v->ui)); /* lines 2.5 to 6 px high */
        draw_layer_paint(v, i, x, y, w, h, open, reading);
    }
    if (w > 5 && h > 5) {
        Color line = cls == 0 ? v->pal.dir_line : container ? v->pal.file_line : v->pal.leaf_line;
        Gfx_Frame(g, x, y, w, h, 1, line);
    }
    if (container) {
        if (open) {
            /* its name is placed first, so those inside keep clear of it; drawn last, over them.
             * (one read top to bottom has no title strip: its first line names it) */
            HeadName head;
            head.shown = b_false;
            u32 spots_outside = v->head_spots;
            if (n->head > 0)
                head_place(v, i, x, y, w, h, (f32)(n->head * s), &head);

            for (u32 c = n->first_child; c != NONE; c = N(v, c)->next_sibling)
                draw_node(v, c);

            v->head_spots = spots_outside; /* the boxes beside this one are not in it */
            draw_head(v, i, &head);
        } else {
            f32 name_y = y, name_h = h;
            below_heads(v, x, &name_y, w, &name_h);
            draw_name(v, i, x, name_y, w, name_h, 1, b_true);
        }
    } else {
        f32 lh = (f32)(2 * s);
        if (n->ncol && lh >= 1.3f)
            draw_text(v, i, b);
        if (n->name.size || cls == 1) {
            /* the name gives way to the text as its lines become readable;
             * a box with no text (lines 0 0: a library on a map of memory)
             * keeps its name, however close it is seen */
            b32 textless = !n->ncol || n->line1 == 0;
            f32 a = textless ? 1.0f : (f32)clamp01((TEXT_PX * v->ui + 1 - lh) / 4);
            if (a > 0.03f) {
                f32 name_y = y, name_h = h;
                below_heads(v, x, &name_y, w, &name_h);
                draw_name(v, i, x, name_y, w, name_h, a, b_false);
            }
        }
    }
    /* interfaces: what others can use has a bar down its side; what is only its file's own is pale */
    if (v->ix->interface && cls == 2) {
        if (n->private) {
            if (i != v->sel)
                g->rect(g->ctx, x, y, w, h, Fade(v->pal.bg, 0.5f));
        } /* (the one looked at stays readable: it has no bar) */
        else
            g->rect(g->ctx, x, y, Clamp(2, w * 0.025f, U(v, 4)), h, v->pal.in);
    }
    if (v->marked)
        draw_layer_mark(v, i, x, y, w, h, open);
    /* not committed: a bar down its left side, at whatever size it is seen */
    if (!open && v->mod[i]) {
        f32 t = Clamp(2, w * 0.03f, U(v, 4));
        g->rect(g->ctx, x, y, t, h, v->pal.glow);
    }
    f32 a;
    Color lit;
    if (!open && change_lit(v, i, &a, &lit)) {
        f32 t = Max(2, U(v, 2.5f));
        Gfx_Frame(g, x - t, y - t, w + 2 * t, h + 2 * t, t, Fade(lit, a));
        g->rect(g->ctx, x, y, w, h, Fade(lit, a * 0.10f));
    }
}
