/*
 * Pins, and the lists of pins and of places looked at.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- pins ---- */

internal u32 pin_find(View *v, u32 node) {
    String8 id = N(v, node)->id;
    for (u32 k = 0; k < v->pin_count; k++)
        if (Str8Match(Str8(v->pins[k].id, v->pins[k].id_len), id))
            return k;
    return NONE;
}

/* all of them, for the application to keep with the project */
String8 View_Pins(View *v, Arena *arena) {
    Out o = OutMake();
    for (u32 k = 0; k < v->pin_count; k++) {
        OutStr(&o, Str8(v->pins[k].id, v->pins[k].id_len));
        OutStr(&o, Str8Lit("\t"));
        OutStr(&o, Str8(v->pins[k].note, v->pins[k].note_len));
        OutStr(&o, Str8Lit("\n"));
    }
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return text;
}

internal void pins_changed(View *v) {
    ArenaTemp t = ScratchGet(0, 0);
    command(v, VCmd_Pins, Str8(0, 0), 0, View_Pins(v, t.arena));
    ScratchRelease(t);
}

internal void pin_set(View *v, u32 node, String8 note, b32 keep_note) {
    u32 k = pin_find(v, node);
    if (k == NONE) {
        if (v->pin_count == ArrayCount(v->pins)) {
            View_Toast(v, TR("pin limit reached"), v->now);
            return;
        }
        String8 id = N(v, node)->id;
        if (id.size > sizeof(v->pins[0].id))
            return;
        k = v->pin_count++;
        MemCopy(v->pins[k].id, id.str, id.size);
        v->pins[k].id_len = (u32)id.size;
        v->pins[k].note_len = 0;
    }
    if (!keep_note) {
        v->pins[k].note_len = (u32)Min(note.size, sizeof(v->pins[k].note));
        MemCopy(v->pins[k].note, note.str, v->pins[k].note_len);
    }
    pins_changed(v);
}

internal void pin_remove(View *v, u32 k) {
    if (k >= v->pin_count)
        return;
    for (u32 i = k; i + 1 < v->pin_count; i++)
        v->pins[i] = v->pins[i + 1];
    v->pin_count--;
    pins_changed(v);
}

/* p: the selection gets a pin, or loses the one it has */
internal void pin_toggle(View *v, u32 node) {
    if (node == NONE) {
        View_Toast(v, TR("select a place to pin"), v->now);
        return;
    }
    u32 k = pin_find(v, node);
    if (k != NONE) {
        pin_remove(v, k);
        View_Toast(v, TR("unpinned"), v->now);
    } else {
        pin_set(v, node, Str8(0, 0), b_false);
        View_Toast(v, TR("pinned  \xc2\xb7  p lists pins"), v->now);
    }
}

internal void pin_note(View *v, u32 node) {
    if (node == NONE)
        return;
    u32 k = pin_find(v, node);
    hold(v, &v->prompt_node, node);
    v->searching = b_true;
    v->prompt = Prompt_Note;
    v->hit_count = 0;
    v->query_len = k != NONE ? Min(v->pins[k].note_len, (u32)sizeof(v->query) - 1) : 0;
    if (v->query_len)
        MemCopy(v->query, v->pins[k].note, v->query_len);
    TextBox b = query_box(v);
    box_anew(&b);
}

void View_SetPins(View *v, String8 pins) {
    v->pin_count = 0;
    while (pins.size && v->pin_count < ArrayCount(v->pins)) {
        String8 line = Str8Eat(&pins, '\n');
        String8 id = Str8Eat(&line, '\t');
        if (!id.size || id.size > sizeof(v->pins[0].id))
            continue;
        u32 k = v->pin_count++;
        MemCopy(v->pins[k].id, id.str, id.size);
        v->pins[k].id_len = (u32)id.size;
        v->pins[k].note_len = (u32)Min(line.size, sizeof(v->pins[k].note));
        MemCopy(v->pins[k].note, line.str, v->pins[k].note_len);
    }
}

u32 View_PinCount(View *v) {
    return v->pin_count;
}

internal String8 toast_shown(View *v, u8 *buf, usize size);

/* What the window shows that a test can check, `key value` a line, and where
 * to point to work it (the script's `state`). */
String8 View_State(View *v, Arena *arena) {
    Out o = OutMake();
    if (v->ix) {
        u32 total = 0, at = 0;
        for (u32 k = 0; k < v->use_count; k++) {
            if (!use_on(v, k) || !use_in(v, k))
                continue;
            total++;
            if (k == v->use_at)
                at = total;
        }
        OutF(&o, "uses %u\nuse_at %u\n", total, at);
        if (v->sel.at != NONE) {
            OutF(&o, "selected %.*s\n", Str8Expand(N(v, v->sel.at)->id));
            Node *sn = N(v, v->sel.at); /* its box in the index: as laid out, or as a source gave it */
            OutF(&o, "sel_box %.2f %.2f %.2f %.2f\n", sn->x, sn->y, sn->w, sn->h);
            /* where its middle is in the window */
            Box64 sb = cur_box(v, v->sel.at);
            f32 sel_x = (f32)((sb.x + sb.w / 2) * v->s + v->ox), sel_y = (f32)((sb.y + sb.h / 2) * v->s + v->oy);
            if (v->ring.on)
                ring_middle_at(v, v->sel.at, &sel_x, &sel_y);
            OutF(&o, "sel_at %d %d\n", (int)sel_x, (int)sel_y);
            if (v->heat && v->heat[v->sel.at] >= 0) /* with a tint on: how strong it is painted, 0 to 1 */
                OutF(&o, "sel_tint %.2f\n", v->heat[v->sel.at]);
            /* with a kind layer on, a box with no word of its own: the words in it, as its stripes are */
            if (v->kind_of && !v->kind_own[v->sel.at] && kind_words_in(v, v->sel.at)) {
                OutStr(&o, Str8Lit("sel_kinds"));
                u8 *share = &v->kind_share[(usize)v->sel.at * KIND_WORDS];
                for (u32 q = 0; q < KIND_WORDS && q < v->kind_count; q++) {
                    if (share[q])
                        OutF(&o, " %.*s", (int)v->kind_lens[q], (char *)v->kind_words[q]);
                }
                OutStr(&o, Str8Lit("\n"));
            }
        }
        /* the rows of line types, in their order; one the map has none of now ends in a dash */
        if (v->type_count) {
            OutStr(&o, Str8Lit("line_types"));
            for (u32 t = 0; t < v->type_count; t++)
                OutF(&o, " %.*s%s", Str8Expand(v->types[t]), v->type_here[t] ? "" : "-");
            OutStr(&o, Str8Lit("\n"));
        }
        /* by the last index, from the one before it: unchanged files, and changed ones as what they were */
        OutF(&o, "texts_carried %u %u\n", v->texts_carried, v->texts_old);
        OutF(&o, "layers_offered %u\n", v->layer_count);
        /* a tint that is on: the two ends of its legend, as they are written there */
        for (u32 k = 0; k < v->layer_count; k++) {
            if (v->layers[k].on && v->layers[k].drawing == Draw_Tint)
                OutF(&o, "layer_range %s%s%s\n", v->layers[k].lo, v->layers[k].hi[0] ? " " : "", v->layers[k].hi);
        }
        if (v->all_links)
            OutF(&o, "all_links %u\n", v->all_pairs); /* on: how many lines of them the last frame drew */
        /* with a kind layer on: its legend, each word and the colour it has */
        for (u32 q = 0; v->kind_of && q < v->kind_count; q++) {
            OutF(&o, "kind %.*s\t%s\n", (int)v->kind_lens[q], (char *)v->kind_words[q],
                 kind_colour_names[v->kind_colour[q] % KIND_WORDS]);
        }
        if (v->searching && v->prompt == Prompt_Search && v->query_len && !v->hit_count)
            OutF(&o, "search_none\nsearch_said %.*s\n", Str8Expand(no_hit_said(v)));
        find_state_said(v, &o);
        if (v->trouble_len)
            OutF(&o, "trouble %.*s\n", (int)v->trouble_len, (char *)v->trouble);
        if (v->tip.lines)
            OutF(&o, "tip %d %d %d %d %u\n", (int)v->tip.at_x, (int)v->tip.at_y, (int)v->tip.at_w, (int)v->tip.at_h,
                 v->tip.lines);
        if (v->toast_len) {
            OutF(&o, "refusal %d\n", v->toast_bad);
            OutF(&o, "toast %.*s\n", (int)v->toast_len, v->toast);
            u8 cut[sizeof(v->toast) + 4];
            String8 shown = v->g ? toast_shown(v, cut, sizeof(cut)) : Str8(0, 0);
            OutF(&o, "shown_toast %.0f of %.0f: %.*s\n",
                 v->g ? v->g->text_width(v->g->ctx, Font_Sans, U(v, 13), shown) : 0, v->W, Str8Expand(shown));
        }
        trail_state(v, &o);
        {
            u32 l0, b0, l1, b1;
            if (tsel_range(v, &l0, &b0, &l1, &b1)) {
                ArenaTemp t = ScratchGet(&arena, 1);
                String8 txt = tsel_text(v, t.arena);
                OutF(&o, "text_sel %u:%u %u:%u %llu\n", l0, b0, l1, b1, (unsigned long long)txt.size);
                ScratchRelease(t);
            }
            /* where the selection's code starts on the screen, and a row and a column's size */
            if (v->sel.at != NONE && N(v, v->sel.at)->first_child == NONE && N(v, v->sel.at)->ncol) {
                TextGeo tg = text_geo(v, v->sel.at, cur_box(v, v->sel.at));
                OutF(&o, "code %d %d %.2f %.2f\n", (int)(tg.x + 2 * tg.cell), (int)tg.top, tg.cell, tg.lh);
                OutF(&o, "text_columns %u %.2f %u\n", tg.ncol, (tg.colw + 4) * tg.cell, tg.rows);
            }
        }
        InfoShape f = { 0 }; /* nothing selected: info_shape leaves it as it is */
        info_shape(v, &f);
        if (f.h > 0)
            OutF(&o, "info_box %d %d\ninfo_right %d\n", (int)v->info_y, (int)v->info_h, (int)(v->info_x + v->info_w));
        for (u32 side = 0; f.sel && side < 2; side++) {
            char title[96];
            if (f.rows[side]) {
                side_title(v, side, side ? v->in_distinct : v->out_distinct, NONE, title, sizeof(title));
                OutF(&o, "info_count %s\n", title);
            }
        }
        if (f.none_in) {
            ArenaTemp t = ScratchGet(&o.arena, 1);
            OutF(&o, "info_said %.*s\n", Str8Expand(none_in_said(v, t.arena, b_false)));
            ScratchRelease(t);
        }
        OutF(&o, "info_rows %u\ninfo_code_rows %u\ninfo_folded %d\ninfo_over %d\ninfo_scroll %d\n", f.lists,
             f.code_rows, v->look.info_folded, (int)v->info_over, (int)v->info_scroll);
        if (v->info_over > 0)
            OutF(&o, "info_bar %d %d %d\n", (int)(v->info_x + v->info_w - U(v, 7)), (int)v->bar_top,
                 (int)(v->bar_top + v->bar_track));
        chat_state(v, &o);
        reader_state(v, &o);
        log_state(v, &o);
        halt_state(v, &o);
        /* what of the selection's file differs from the last commit, and where the first mark is */
        if (v->sel.at != NONE && v->file_of[v->sel.at] != NONE) {
            FileText *ft = file_text(v, v->file_of[v->sel.at]);
            OutF(&o, "hunks %u\n", ft ? ft->hunk_count : 0);
            Node *n = N(v, v->sel.at);
            for (u32 h = 0; ft && h < ft->hunk_count; h++) {
                ProjHunk *hk = &ft->hunks[h];
                if (!hk->line0 || n->first_child != NONE || !n->ncol || hk->line0 < n->line0 || hk->line0 > n->line1)
                    continue;
                TextGeo t = text_geo(v, v->sel.at, cur_box(v, v->sel.at));
                if (!t.rows)
                    break;
                TextAt a = text_at(&t, hk->line0, 0);
                OutF(&o, "gutter %d %d\nold %u\n", (int)(t.x + (a.c * (t.colw + 4) + 1) * t.cell),
                     (int)(t.top + a.row * t.lh + t.lh / 2), (u32)hk->old.size);
                break;
            }
        }
        OutF(&o, "hover_diff %d\nhover_card %d\n", v->hover_diff != NONE, v->hover_ref != NONE);
        OutF(&o, "hover_cut %u\nlines %d\n", v->hover_cut.at != NONE ? v->hover_cut_line : 0, (int)v->lines);
        /* the arrows between columns: which way, to what line, where to click; and where the view is */
        for (u32 k = 0; k < v->turn_count; k++) {
            char text[64];
            int len;
            f32 lx, ly, w, h;
            turn_rect(v, k, &lx, &ly, &w, &h, text, &len);
            OutF(&o, "turn %s %u %d %d\n", v->turn[k].up ? "up" : "down", v->turn[k].line, (int)(lx + w / 2),
                 (int)(ly + h / 2));
        }
        if (v->sel.at != NONE) {
            char meta[400];
            int n = info_meta(v, v->sel.at, meta, sizeof(meta));
            OutF(&o, "info_meta %.*s\n", n, meta);
        }
        f32 corner[Corner_COUNT][2];
        for (u32 b = 0; b < Corner_COUNT; b++)
            corner_at(v, b, &corner[b][0], &corner[b][1]);
        OutF(&o, "tilt %.2f\ntilt_asked %d\ntilt_button %d %d\nblocks %u\n", v->tilt, v->look.tilted,
             (int)corner[Corner_Tilt][0], (int)corner[Corner_Tilt][1], v->pick_count);
        OutF(&o, "ring %.2f\nring_button %d %d\nminimap_button %d %d\n", v->ring.shape, (int)corner[Corner_Ring][0],
             (int)corner[Corner_Ring][1], (int)corner[Corner_Size][0], (int)corner[Corner_Size][1]);
        if (v->ring.on)
            OutF(&o, "ring_pieces %u\nring_lines %u of %u\n", v->ring.seen, (u32)v->ring.haze.count, v->ring.haze_all);
        if (v->pick_count) {
            /* the selection's block, else the nearest, and the middle of its top: a click there picks it */
            u32 k = v->pick_count - 1;
            for (u32 b = 0; b < v->pick_count; b++) {
                if (v->pick[b] == v->sel.at)
                    k = b;
            }
            f32 face[3][8], *q = face[0], *wall = face[1];
            block_faces(v, v->pick[k], face);
            OutF(&o, "block %.*s %d %d\n", Str8Expand(N(v, v->pick[k])->id), (int)((q[0] + q[2] + q[4] + q[6]) / 4),
                 (int)((q[1] + q[3] + q[5] + q[7]) / 4));
            OutF(&o, "block_wall %d %d\n", (int)((wall[0] + wall[2] + wall[4] + wall[6]) / 4),
                 (int)((wall[1] + wall[3] + wall[5] + wall[7]) / 4));
        }
        if (v->link_count) {
            Link *l = &v->links[0]; /* a point on the first line of the selection, halfway along */
            OutF(&o, "link_mid %d %d\n", (int)((l->ax + 2 * l->cx + l->bx) / 4),
                 (int)((l->ay + 2 * l->cy + l->by) / 4));
        }
        if (v->s > 0) /* (before the first frame there is no camera) */
            OutF(&o, "camera %d %d\n", (int)((v->W / 2 - v->ox) / v->s), (int)((v->H / 2 - v->oy) / v->s));
        if (v->sel.at != NONE) {
            f32 lit_a;
            Color lit_c;
            if (change_lit(v, v->sel.at, &lit_a, &lit_c))
                OutF(&o, "sel_change %s\n",
                     change_words[v->change[v->sel.at] < Change_Count ? v->change[v->sel.at] : 0]);
        }
        {
            /* the legend of change kinds: its rows, and where the first is */
            u32 rows = 0;
            for (u32 k = 0; k < Change_Count; k++)
                rows += kind_shown(v, k);
            if (rows)
                OutF(&o, "legend %u\n", rows);
            for (u32 k = 0; k < v->hot_count && rows; k++)
                if (v->hot[k].kind == Hot_Kind) {
                    OutF(&o, "legend_row %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2),
                         (int)(v->hot[k].y + v->hot[k].h / 2));
                    break;
                }
        }
        history_state(v, &o);
        editor_state(v, &o);
        if (v->stat_count) {
            /* a source's stats panel: its rows, the first's chart, and where that row is */
            OutF(&o, "stats %u\nstat_history %u\nstats_over %d\n", v->stat_count, v->stats[0].history_count,
                 (int)v->stats_over);
            for (u32 k = 0; k < v->hot_count; k++)
                if (v->hot[k].kind == Hot_Stat) {
                    OutF(&o, "stat_row %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2),
                         (int)(v->hot[k].y + v->hot[k].h / 2));
                    break;
                }
        }
        if (mini_shown(v)) {
            MiniMap m = mini_geo(v);
            OutF(&o, "minimap %d %d %d %d\n", (int)m.x, (int)m.y, (int)m.w, (int)m.h);
        }
        OutF(&o, "panels_hidden %d\npanels_button %d %d\n", v->look.panels_hidden, (int)corner[Corner_Panels][0],
             (int)corner[Corner_Panels][1]);
    }
    String8 s = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return s;
}

/* A pin stands on its place at any zoom: on the place itself, or on what
 * holds it while that is closed. Its note is beside it when there is one. */
internal void draw_pins(View *v) {
    Gfx *g = v->g;
    Color c = v->pal.kinds[5];
    for (u32 k = 0; k < v->pin_count; k++) {
        u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
        if (at == NONE)
            continue;
        u32 r = rep(v, at);
        Box64 b = cur_box(v, r);
        f32 x = (f32)((b.x + b.w) * v->s + v->ox), y = (f32)(b.y * v->s + v->oy), wide = (f32)(b.w * v->s);
        if (v->ring.shape > 0) {
            ring_mark_at(v, r, &x, &y);
            wide = 0;
        }
        if (x < -40 || y < -40 || x > v->W + 40 || y > v->H + 40)
            continue;
        /* a head and a point, standing on the top right corner */
        f32 rr = U(v, 7), px = x - Min(rr * 1.4f, wide / 2), py = y - rr * 0.4f;
        f32 thick = U(v, 2.5f);
        Gfx_Curve(g, px, py, px, py + rr, px, py + rr * 2.2f, thick, c);
        Gfx_Disc(g, px, py - rr * 0.2f, rr, c);
        Gfx_Disc(g, px, py - rr * 0.2f, rr * 0.38f, v->pal.panel);
        b32 over = mouse_in(v, px - rr * 1.4f, py - rr * 1.4f, rr * 2.8f, rr * 3.6f);
        hot_add(v, px - rr * 1.4f, py - rr * 1.4f, rr * 2.8f, rr * 3.6f, Hot_Pin, k);
        /* the note, or under the pointer the name of what is pinned */
        String8 text = Str8(v->pins[k].note, v->pins[k].note_len);
        if (!text.size && (over || r != at))
            text = display_name(v, at);
        if (text.size && (over || v->pins[k].note_len)) {
            f32 fs = U(v, 11.5f);
            u8 buf[140];
            String8 shown;
            f32 tw = text_fit(v, Font_Bold, fs, text, U(v, 220), &shown, buf, sizeof(buf));
            f32 lx = px + rr * 1.5f, ly = py - rr * 0.2f;
            Gfx_Round(g, lx, ly - fs * 0.8f, tw + fs, fs * 1.6f, fs * 0.4f, Fade(v->pal.panel, 0.94f));
            g->text(g->ctx, Font_Bold, fs, lx + fs * 0.5f, ly + fs * 0.36f, shown, c, 0);
        }
    }
}

/* ---- the lists (pins, where you have been): typing narrows them ---- */

internal i32 fuzzy(String8 q, String8 s);

/* how well what was typed is found in a row's words; below zero: not at all */
internal i32 list_score(View *v, String8 a, String8 b) {
    if (!v->list_len)
        return 0;
    u8 q[64], text[400];
    for (u32 i = 0; i < v->list_len; i++) {
        u8 c = v->list_query[i];
        q[i] = c >= 'A' && c <= 'Z' ? c + 32 : c;
    }
    usize n = Min(a.size, 250);
    MemCopy(text, a.str, n);
    text[n++] = ' ';
    usize m = Min(b.size, sizeof(text) - n);
    MemCopy(text + n, b.str, m);
    return fuzzy(Str8(q, v->list_len), Str8(text, n + m));
}

/* row `at` with score `sc` into the first `cap` rows: by score when `by_score`
 * (something is typed), else in the order they come */
internal void rank_in(u32 *rows, i32 *scores, u32 *count, u32 cap, u32 at, i32 sc, b32 by_score) {
    u32 pos = *count;
    while (by_score && pos > 0 && scores[pos - 1] < sc)
        pos--;
    if (pos >= cap)
        return;
    for (u32 j = Min(*count, cap - 1); j > pos; j--) {
        rows[j] = rows[j - 1];
        scores[j] = scores[j - 1];
    }
    rows[pos] = at;
    scores[pos] = sc;
    if (*count < cap)
        (*count)++;
}

/* the rows of an open list that what was typed leaves, the best first: indices of pins, or of history places */
internal u32 list_rows(View *v, u32 *rows, u32 cap) {
    u32 count = 0;
    i32 scores[64];
    if (cap > 64)
        cap = 64;
    if (v->pins_open) {
        for (u32 k = 0; k < v->pin_count; k++) {
            u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
            String8 name = at != NONE ? display_name(v, at) : Str8(v->pins[k].id, v->pins[k].id_len);
            i32 sc = list_score(v, name, Str8(v->pins[k].note, v->pins[k].note_len));
            if (sc >= 0)
                rank_in(rows, scores, &count, cap, k, sc, v->list_len > 0);
        }
    } else if (v->hist_open) {
        String8 last = { 0 };
        for (u32 i = v->hist.count; i-- > 0;) {
            String8 box = place_box(&v->hist.places[i]);
            if (!box.size || Str8Match(last, box))
                continue; /* the same place twice in a row is one row */
            u32 at = Idx_Find(v->ix, box);
            if (at == NONE)
                continue;
            last = box;
            i32 sc = list_score(v, display_name(v, at), where_of(v, at));
            if (sc >= 0)
                rank_in(rows, scores, &count, cap, i, sc, v->list_len > 0);
        }
    }
    return count;
}

internal void list_open(View *v, b32 pins) {
    if (!pins)
        history_keep(v); /* where one is now is in it */
    v->pins_open = pins;
    v->hist_open = !pins;
    v->list_len = 0;
    v->list_at = 0;
    TextBox b = list_box(v);
    box_anew(&b);
}

/* the row Enter takes (or the one clicked): go there */
internal void list_take(View *v, u32 row) {
    b32 pins = v->pins_open;
    v->pins_open = v->hist_open = b_false;
    if (pins) {
        u32 at = row < v->pin_count ? Idx_Find(v->ix, Str8(v->pins[row].id, v->pins[row].id_len)) : NONE;
        if (at != NONE)
            go_to(v, at, b_true);
    } else
        history_jump(v, row);
}

internal void draw_list(View *v) {
    Gfx *g = v->g;
    b32 pins = v->pins_open;
    u32 rows[24];
    u32 count = list_rows(v, rows, ArrayCount(rows));
    if (v->list_at >= count)
        v->list_at = count ? count - 1 : 0;
    f32 rh = U(v, 24), w = U(v, 460), h = Max(count, 1u) * rh + U(v, 96);
    f32 x = (v->W - w) / 2, y = Max(U(v, 60), (v->H - h) / 2);
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    panel(v, x, y, w, h);
    g->text(g->ctx, Font_Bold, U(v, 14), x + U(v, 16), y + U(v, 26), pins ? TR("Pins") : TR("History"), v->pal.ink, 0);
    /* what is typed */
    f32 qy = y + U(v, 36), qh = U(v, 26);
    Gfx_Round(g, x + U(v, 12), qy, w - U(v, 24), qh, U(v, CORNER), v->pal.hover);
    f32 tx = x + U(v, 24);
    TextBox b = list_box(v);
    if (!v->list_len)
        g->text(g->ctx, Font_Sans, U(v, 13), tx, qy + qh * 0.68f, TR("type to filter"), v->pal.dim, 0);
    tx = box_draw_line(v, &b, U(v, 13), tx, qy + qh * 0.22f, qh * 0.56f, qy + qh * 0.68f, w - U(v, 48), v->pal.ink);
    if (caret_lit(v, &v->list_caret))
        g->rect(g->ctx, tx + 1, qy + qh * 0.22f, Max(1, U(v, 1.5f)), qh * 0.56f, v->pal.ink);
    f32 ry = qy + qh + U(v, 6);
    if (!count) {
        String8 none = v->list_len ? TR("no matches")
                       : pins      ? TR("no pins yet  \xc2\xb7  s pins a place")
                                   : TR("empty");
        g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 24), ry + rh * 0.68f, none, v->pal.dim, 0);
    }
    /* the rows stand under the box: their words begin where its words do, and they end where it ends */
    f32 rx = x + U(v, 12), rw = w - U(v, 24);
    for (u32 q = 0; q < count; q++) {
        u32 k = rows[q];
        b32 on = q == v->list_at;
        f32 del = pins ? U(v, 26) : 0;
        if (pins) {
            u32 at = Idx_Find(v->ix, Str8(v->pins[k].id, v->pins[k].id_len));
            String8 note = Str8(v->pins[k].note, v->pins[k].note_len);
            if (at == NONE)
                row(v, rx, ry, rw - del, Str8(v->pins[k].id, v->pins[k].id_len), TR("missing"), Hot_Pin, k, on);
            else
                row(v, rx, ry, rw - del, display_name(v, at), note.size ? note : where_of(v, at), Hot_Pin, k, on);
            /* take the pin away */
            f32 dx = rx + rw - del;
            b32 over = mouse_in(v, dx, ry, del, U(v, 22));
            if (on || over)
                g->rect(g->ctx, dx, ry, del, U(v, 22), v->pal.hover);
            f32 xw = g->text_width(g->ctx, Font_Sans, U(v, 14), Str8Lit("\xc3\x97"));
            g->text(g->ctx, Font_Sans, U(v, 14), dx + (del - xw) / 2, ry + U(v, 22) * 0.70f, Str8Lit("\xc3\x97"),
                    over ? v->pal.kinds[5] : v->pal.dim, 0);
            hot_add(v, dx, ry, del, U(v, 22), Hot_PinDel, k);
        } else {
            u32 at = Idx_Find(v->ix, place_box(&v->hist.places[k]));
            b32 here = k == v->hist.at && !v->hist.off;
            if (here)
                g->rect(g->ctx, rx, ry, U(v, 3), U(v, 22), v->pal.in);
            row(v, rx, ry, rw, display_name(v, at), where_of(v, at), Hot_Hist, k, on);
        }
        ry += rh;
    }
    g->text(g->ctx, Font_Sans, U(v, 12), x + U(v, 16), y + h - U(v, 12),
            pins ? TR("Enter or click: go  \xc2\xb7  Delete or \xc3\x97: unpin  \xc2\xb7  Esc: close")
                 : TR("Enter or click: go  \xc2\xb7  Esc: close"),
            v->pal.dim, 0);
}

/* a click on a row: one of a few values takes its next; one that is typed opens the box with what it is now */
internal void pick_setting(View *v, u32 k) {
    if (k >= v->setting_count)
        return;
    String8 key = Str8(v->settings[k].key, v->settings[k].key_len);
    if (Look_Has(key)) {
        View_ChangeLook(v, key, b_false, Str8(0, 0));
        return;
    }
    if (!v->settings[k].text) {
        command(v, VCmd_Setting, key, 0, Str8(0, 0));
        return;
    }
    v->setting_at = k;
    v->searching = b_true;
    v->prompt = Prompt_Setting;
    v->query_len = Min(v->settings[k].value_len, (u32)sizeof(v->query) - 1);
    MemCopy(v->query, v->settings[k].value, v->query_len);
    TextBox b = query_box(v);
    box_anew(&b);
    v->hit_count = 0;
}

internal void draw_settings(View *v) {
    Gfx *g = v->g;
    f32 rh = U(v, 30), w = U(v, 640), h = v->setting_count * rh + U(v, 78);
    f32 x = (v->W - w) / 2, y = Max(U(v, 60), (v->H - h) / 2);
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    panel(v, x, y, w, h);
    g->text(g->ctx, Font_Bold, U(v, 14), x + U(v, 18), y + U(v, 28), TR("Settings"), v->pal.ink, 0);
    /* the values start after the longest name, in whatever language it is: a fixed place ran into them */
    f32 names_w = U(v, 72);
    for (u32 i = 0; i < v->setting_count; i++)
        names_w = Max(names_w,
                      g->text_width(g->ctx, Font_Bold, U(v, 13), Tr(Str8(v->settings[i].key, v->settings[i].key_len))) +
                          U(v, 16));
    f32 vx = x + U(v, 18) + names_w;
    for (u32 i = 0; i < v->setting_count; i++) {
        f32 ry = y + U(v, 44) + i * rh;
        if (mouse_in(v, x, ry, w, rh))
            g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
        String8 key = Str8(v->settings[i].key, v->settings[i].key_len);
        String8 val = Str8(v->settings[i].value, v->settings[i].value_len); /* of this map's own: as it is by itself */
        ArenaTemp t = ScratchGet(0, 0);
        String8 own = Look_Has(key) ? Look_Said(&v->look, key, t.arena) : Str8(0, 0);
        val = own.size ? own : val;
        g->text(g->ctx, Font_Bold, U(v, 13), x + U(v, 18), ry + rh * 0.66f,
                Tr(Str8(v->settings[i].key, v->settings[i].key_len)), v->pal.ink, 0);
        if (!v->settings[i].text)
            val = Tr(val);
        u8 buf[260];
        String8 shown;
        f32 used = text_fit(v, Font_Mono, U(v, 12.5f), val.size ? val : Str8Lit("\xe2\x80\x94"), U(v, 230), &shown, buf,
                            sizeof(buf));
        g->text(g->ctx, Font_Mono, U(v, 12.5f), vx, ry + rh * 0.66f, shown, val.size ? v->pal.link : v->pal.dim, 0);
        ScratchRelease(t);
        f32 hx = vx + Max(used + U(v, 14), U(v, 120));
        text_fit(v, Font_Sans, U(v, 12.5f), Str8(v->settings[i].hint, v->settings[i].hint_len), x + w - hx - U(v, 14),
                 &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, U(v, 12.5f), hx, ry + rh * 0.66f, shown, v->pal.dim, 0);
        hot_add(v, x, ry, w, rh, Hot_Setting, i);
    }
    g->text(g->ctx, Font_Sans, U(v, 12), x + U(v, 18), y + h - U(v, 14), TR("click to change  \xc2\xb7  Esc to close"),
            v->pal.dim, 0);
}
