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

internal int cmp_f64_(void const *a, void const *b) {
    f64 x = *(f64 const *)a, y = *(f64 const *)b;
    return (x > y) - (x < y);
}

/* The layers the index names (attributes of the root), keeping which were
 * on; then, per node, what the ones that are on say. */
internal void layers_rebuild(View *v) {
    Index *ix = v->ix;
    if (!ix)
        return;
    u8 was_name[32][48];
    u32 was_len[32];
    b32 was_on[32];
    u32 was_count = v->layer_count;
    for (u32 k = 0; k < was_count; k++) {
        MemCopy(was_name[k], v->layers[k].name, 48);
        was_len[k] = v->layers[k].name_len;
        was_on[k] = v->layers[k].on;
    }
    v->layer_count = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        if (a->node != ix->root || !Str8HasPrefix(a->key, Str8Lit("layer:")) || v->layer_count == ArrayCount(v->layers))
            continue;
        String8 name = Str8Skip(a->key, 6);
        if (!name.size || name.size > 47)
            continue;
        u32 k = v->layer_count++;
        MemZero(&v->layers[k], sizeof(v->layers[k]));
        MemCopy(v->layers[k].name, name.str, name.size);
        v->layers[k].name_len = (u32)name.size;
        v->layers[k].style = Str8Match(a->value, Str8Lit("fade")) ? 1 : Str8Match(a->value, Str8Lit("scale")) ? 2 : 0;
        v->layers[k].drawing = Str8Match(a->value, Str8Lit("tint")) || v->layers[k].style ? Draw_Tint
                               : Str8Match(a->value, Str8Lit("kind"))                     ? Draw_Kind
                               : Str8Match(a->value, Str8Lit("mark"))                     ? Draw_Mark
                                                                                          : Draw_Lines;
        ArenaTemp scratch = ScratchGet(0, 0);
        v->layers[k].ran = Idx_Attr(ix, ix->root, Str8Cat2(scratch.arena, Str8Lit("layer-ran:"), name)).size != 0;
        String8 about =
            Idx_Attr(ix, ix->root,
                     Str8Cat2(scratch.arena, Str8Lit("layer-about:"), name)); /* in English: translated when drawn */
        v->layers[k].about_len = (u32)Min(about.size, sizeof(v->layers[k].about));
        MemCopy(v->layers[k].about, about.str, v->layers[k].about_len);
        String8 low = Idx_Attr(ix, ix->root, Str8Cat2(scratch.arena, Str8Lit("layer-low:"), name)),
                high = Idx_Attr(ix, ix->root, Str8Cat2(scratch.arena, Str8Lit("layer-high:"), name));
        v->layers[k].low_len = (u32)Min(low.size, sizeof(v->layers[k].low));
        MemCopy(v->layers[k].low, low.str, v->layers[k].low_len);
        v->layers[k].high_len = (u32)Min(high.size, sizeof(v->layers[k].high));
        MemCopy(v->layers[k].high, high.str, v->layers[k].high_len);
        ScratchRelease(scratch);
        for (u32 w = 0; w < was_count; w++)
            if (was_len[w] == name.size && memcmp(was_name[w], name.str, name.size) == 0)
                v->layers[k].on = was_on[w] && v->layers[k].ran;
    }
    /* a lines layer is its edge type, switched with its own row */
    for (u32 k = 0; k < v->layer_count; k++) {
        if (v->layers[k].drawing != Draw_Lines)
            continue;
        for (u32 t = 0; t < v->type_count; t++)
            if (Str8Match(v->types[t], layer_name(v, k)))
                v->type_on[t] = v->layers[k].on;
    }
    u32 n = ix->node_count;
    v->heat = 0;
    v->kind_of = 0;
    v->marked = 0;
    v->kind_count = 0;
    for (u32 k = 0; k < v->layer_count; k++) {
        if (!v->layers[k].on)
            continue;
        String8 name = layer_name(v, k);
        if (v->layers[k].drawing == Draw_Tint && !v->heat) {
            v->heat_style = v->layers[k].style;
            v->heat = PushArrayNoZero(v->ix_arena, f32, n + 1);
            v->heat_own = PushArray(v->ix_arena, u8, n + 1);
            for (u32 i = 0; i < n; i++)
                v->heat[i] = -1;
            ArenaTemp scratch = ScratchGet(0, 0);
            f64 *vals = PushArrayNoZero(scratch.arena, f64, ix->attr_count + 1);
            u32 count = 0;
            for (u32 i = 0; i < ix->attr_count; i++)
                if (Str8Match(ix->attrs[i].key, name))
                    vals[count++] = strtod((char *)Str8CStr(scratch.arena, ix->attrs[i].value), 0);
            qsort(vals, count, sizeof(f64), cmp_f64_);
            /* by rank among the values there are: one file changed a thousand times does not leave the rest pale */
            u32 distinct = 0;
            for (u32 i = 0; i < count; i++)
                if (!i || vals[i] != vals[i - 1])
                    vals[distinct++] = vals[i];
            for (u32 i = 0; i < ix->attr_count; i++) {
                Attr *a = &ix->attrs[i];
                if (!Str8Match(a->key, name) || a->node == NONE)
                    continue;
                f64 x = strtod((char *)Str8CStr(scratch.arena, a->value), 0);
                u32 lo = 0, hi = distinct;
                while (lo < hi) {
                    u32 mid = (lo + hi) / 2;
                    if (vals[mid] < x)
                        lo = mid + 1;
                    else
                        hi = mid;
                }
                v->heat[a->node] = distinct > 1 ? (f32)lo / (f32)(distinct - 1) : 1;
                if (v->layers[k].style == 1)
                    v->heat[a->node] = 1 - v->heat[a->node]; /* the lowest is the strongest */
                v->heat_own[a->node] = 1;
            }
            if (distinct)
                snprintf(v->layers[k].range, sizeof(v->layers[k].range), "%g \xe2\x80\x93 %g", vals[0],
                         vals[distinct - 1]);
            if (distinct) {
                snprintf(v->layers[k].lo, sizeof(v->layers[k].lo), "%g", vals[0]);
                snprintf(v->layers[k].hi, sizeof(v->layers[k].hi), "%g", vals[distinct - 1]);
            }
            ScratchRelease(scratch);
            /* what holds them shows the most of what is inside, while it is closed */
            for (u32 i = n; i-- > 1;) {
                u32 up = N(v, i)->parent;
                if (up != NONE && !v->heat_own[up] && v->heat[i] > v->heat[up])
                    v->heat[up] = v->heat[i];
            }
        } else if (v->layers[k].drawing == Draw_Kind && !v->kind_of) {
            v->kind_of = PushArray(v->ix_arena, u8, n + 1);
            v->kind_own = PushArray(v->ix_arena, u8, n + 1);
            for (u32 i = 0; i < ix->attr_count; i++) {
                Attr *a = &ix->attrs[i];
                if (!Str8Match(a->key, name) || a->node == NONE || !a->value.size)
                    continue;
                u32 w = 0;
                while (w < v->kind_count && !(v->kind_lens[w] == Min(a->value.size, 39) &&
                                              memcmp(v->kind_words[w], a->value.str, v->kind_lens[w]) == 0))
                    w++;
                if (w == v->kind_count) {
                    if (w == 8) {
                        v->kind_of[a->node] = 8;
                        continue;
                    } /* past seven words: the rest share the last colour */
                    v->kind_lens[w] = (u32)Min(a->value.size, 39);
                    MemCopy(v->kind_words[w], a->value.str, v->kind_lens[w]);
                    v->kind_count++;
                }
                v->kind_of[a->node] = (u8)(w + 1);
            }
            for (u32 i = 0; i < n; i++)
                v->kind_own[i] = v->kind_of[i] != 0;
            /* closed, what holds them shows the word most of them have */
            {
                ArenaTemp scratch = ScratchGet(0, 0);
                u32 *tally = PushArray(scratch.arena, u32, (usize)(n + 1) * 9);
                for (u32 i = n; i-- > 1;) {
                    u32 up = N(v, i)->parent;
                    if (up == NONE)
                        continue;
                    if (v->kind_own[i])
                        tally[(usize)up * 9 + v->kind_of[i]]++;
                    else
                        for (u32 q = 1; q < 9; q++)
                            tally[(usize)up * 9 + q] += tally[(usize)i * 9 + q];
                }
                for (u32 i = 0; i < n; i++) {
                    if (v->kind_own[i])
                        continue;
                    u32 best = 0;
                    for (u32 q = 1; q < 9; q++)
                        if (tally[(usize)i * 9 + q] > tally[(usize)i * 9 + best])
                            best = q;
                    if (best && tally[(usize)i * 9 + best])
                        v->kind_of[i] = (u8)best;
                }
                ScratchRelease(scratch);
            }
        } else if (v->layers[k].drawing == Draw_Mark) {
            if (!v->marked)
                v->marked = PushArray(v->ix_arena, u8, n + 1);
            u32 count = 0;
            for (u32 i = 0; i < ix->attr_count; i++) {
                Attr *a = &ix->attrs[i];
                if (!Str8Match(a->key, name) || a->node == NONE)
                    continue;
                v->marked[a->node] = 1;
                count++;
                for (u32 up = N(v, a->node)->parent; up != NONE && !v->marked[up]; up = N(v, up)->parent)
                    v->marked[up] = 2;
            }
            snprintf(v->layers[k].range, sizeof(v->layers[k].range), "%u", count);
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

/* what the layers that are on paint over a node's own colour */
internal void draw_layer_paint(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, b32 open) {
    Gfx *g = v->g;
    if (v->heat && v->heat[i] >= 0 && (v->heat_own[i] || !open)) {
        f32 t = v->heat[i];
        if (v->heat_style == 2) {
            /* two colours, so both ends are seen: blue low, red high, pale between */
            Color lo = v->pal.kinds[0], hi = v->pal.kinds[5];
            Color c = t < 0.5f ? lo : hi;
            g->rect(g->ctx, x, y, w, h, Fade(c, 0.08f + 0.55f * fabsf(t - 0.5f) * 2));
        } else {
            g->rect(g->ctx, x, y, w, h, Fade(v->pal.heat, 0.05f + 0.62f * t * t));
        }
    }
    if (v->kind_of && v->kind_of[i] && (v->kind_own[i] || !open))
        g->rect(g->ctx, x, y, w, h, Fade(v->pal.kinds[(v->kind_of[i] - 1) % 8], 0.30f));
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
    if (v->ix->interface && n->first_child == NONE && !n->name.size && Str8Match(n->kind, Str8Lit("text")))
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
    if (v->heat || v->kind_of)
        draw_layer_paint(v, i, x, y, w, h, open);
    if (w > 5 && h > 5) {
        Color line = cls == 0 ? v->pal.dir_line : container ? v->pal.file_line : v->pal.leaf_line;
        Gfx_Frame(g, x, y, w, h, 1, line);
    }
    if (container) {
        if (open) {
            for (u32 c = n->first_child; c != NONE; c = N(v, c)->next_sibling)
                draw_node(v, c);
            /* one read top to bottom has no title strip: its first line names it */
            if (n->head > 0)
                draw_head(v, i, x, y, w, (f32)(n->head * s));
        } else {
            draw_name(v, i, x, y, w, h, 1, b_true);
        }
    } else {
        f32 lh = (f32)(2 * s);
        if (n->ncol && lh >= 1.3f)
            draw_text(v, i, b);
        if (n->name.size || cls == 1) {
            f32 a = (f32)clamp01((TEXT_PX * v->ui + 1 - lh) / 4);
            if (a > 0.03f)
                draw_name(v, i, x, y, w, h, a, b_false);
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
    if (!open && v->changed[i] > 0) {
        f64 age = v->now - v->changed[i];
        if (age < GLOW_SECONDS) {
            f32 a = (f32)(1 - age / GLOW_SECONDS);
            f32 t = Max(2, U(v, 2.5f));
            Gfx_Frame(g, x - t, y - t, w + 2 * t, h + 2 * t, t, Fade(v->pal.glow, a));
            g->rect(g->ctx, x, y, w, h, Fade(v->pal.glow, a * 0.10f));
        }
    }
}
