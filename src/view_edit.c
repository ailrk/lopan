/*
 * What is under the pointer, and moving a place by hand.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- picking ---- */

internal u32 node_at(View *v, f32 px, f32 py) {
    if (!v->ix || v->ix->root == NONE)
        return NONE;
    if (v->ring.on)
        return ring_at(v, px, py);
    u32 at = v->ix->root;
    /* tilted: a block's top under the point, if one is; else what is on the map under it */
    u32 top = tilt_pick(v, px, py);
    if (top != NONE)
        return top;
    Box64 b = cur_box(v, at);
    f64 mx, my;
    map_point(v, px, py, &mx, &my);
    if (mx < b.x || my < b.y || mx >= b.x + b.w || my >= b.y + b.h)
        return NONE;
    for (;;) {
        if (!is_open(v, at))
            return at;
        u32 hit = NONE;
        for (u32 c = N(v, at)->first_child; c != NONE; c = N(v, c)->next_sibling) {
            Box64 cb = cur_box(v, c);
            if (mx >= cb.x && my >= cb.y && mx < cb.x + cb.w && my < cb.y + cb.h) {
                hit = c;
                break;
            }
        }
        if (hit == NONE)
            return at;
        at = hit;
    }
}

/* the hunk whose mark in the gutter (the two cells left of a column of text)
 * is under a point, or NONE; its code in *node */
internal u32 diff_at(View *v, u32 node, f32 px, f32 py) {
    if (node == NONE || v->ring.on)
        return NONE;
    Node *n = N(v, node);
    u32 file = v->file_of[node];
    if (n->first_child != NONE || !n->ncol || file == NONE)
        return NONE;
    FileText *ft = file_text(v, file);
    if (!ft || !ft->hunk_count)
        return NONE;
    TextGeo t = text_geo(v, node, cur_box(v, node));
    if (t.lh < TEXT_PX * v->window.ui)
        return NONE;
    f32 rel_x = (px - t.x) / t.cell, rel_y = (py - t.top) / t.lh;
    if (rel_x < 0 || rel_y < 0)
        return NONE;
    u32 c = (u32)(rel_x / (t.colw + 4));
    f32 within = rel_x - c * (t.colw + 4);
    if (c >= t.ncol || within >= 2)
        return NONE;
    u32 row = (u32)rel_y, line, from;
    if (row >= t.rows || !text_line_of(&t, c, row, &line, &from))
        return NONE;
    for (u32 h = 0; h < ft->hunk_count; h++) {
        ProjHunk *hk = &ft->hunks[h];
        if (!hk->line0)
            continue;
        if (hk->only_removed ? (line == hk->line0 || line == hk->line0 + 1) : (line >= hk->line0 && line <= hk->line1))
            return h;
    }
    return NONE;
}

/* A cut line under the point, near its end (where it is cut, or its last
 * columns): the line, for a card with the rest of it; 0 if none. */
/* ---- text picked out of the code ---- */

/* The line, and the byte in it, of the code under a point of a piece, when
 * its code can be read. `clamp`: a point off the piece goes to its nearest
 * edge (a drag that has left it still picks to there). */
internal b32 text_point(View *v, u32 node, f32 px, f32 py, b32 clamp, u32 *line, u32 *byte) {
    if (node == NONE)
        return b_false;
    Node *n = N(v, node);
    u32 file = v->file_of[node];
    if (n->first_child != NONE || !n->ncol || file == NONE || v->tilt > 0 || v->ring.on)
        return b_false;
    TextGeo t = text_geo(v, node, cur_box(v, node));
    if (t.lh < TEXT_PX * v->window.ui || !t.rows)
        return b_false;
    FileText *ft = file_text(v, file);
    if (!ft)
        return b_false;
    f32 rel_x = (px - t.x) / t.cell - 2, rel_y = (py - t.top) / t.lh;
    i32 c = (i32)floorf(rel_x / (t.colw + 4));
    if (!clamp && (rel_x < -1 || rel_y < 0 || c < 0 || c >= (i32)t.ncol || rel_y >= t.rows))
        return b_false;
    c = Clamp(0, c, (i32)t.ncol - 1);
    f32 col = rel_x - c * (t.colw + 4.0f);
    i32 row = (i32)floorf(rel_y);
    if (!clamp && (col < -1 || col > t.colw + 1))
        return b_false;
    /* off the top: the start of the column; off the bottom: its end */
    b32 before = row < 0, after = row >= (i32)t.rows;
    row = Clamp(0, row, (i32)t.rows - 1);
    u32 from;
    while (!text_line_of(&t, (u32)c, (u32)row, line, &from)) { /* the last column ends early */
        if (row > 0)
            row--;
        else if (c > 0) {
            c--;
            row = (i32)t.rows - 1;
        } else
            return b_false;
        after = b_true;
    }
    if (*line < 1 || *line > ft->lines)
        return b_false;
    String8 text = file_line(ft, *line - 1);
    if (before) {
        *byte = 0;
        return b_true;
    }
    if (after) {
        *byte = (u32)text.size;
        return b_true;
    }
    /* the column on the screen, back to a byte of the line (tabs are several columns) */
    u32 want = from + (u32)Clamp(0, (i32)floorf(col + 0.5f), (i32)(t.wrap ? t.width : 100000));
    u32 b = 0, at = 0;
    while (b < text.size) {
        u32 next = text.str[b] == '\t' ? (at / 4 + 1) * 4 : at + Utf8Cells(text.str + b, text.size - b);
        if (next > want && want - at < next - want)
            break; /* nearer its start */
        if (next > want) {
            b++;
            while (b < text.size && (text.str[b] & 0xc0) == 0x80)
                b++;
            break;
        }
        b++;
        while (b < text.size && (text.str[b] & 0xc0) == 0x80)
            b++;
        at = next;
    }
    *byte = b;
    return b_true;
}

/* what is picked, from its earlier end to its later */
internal b32 tsel_range(View *v, u32 *l0, u32 *b0, u32 *l1, u32 *b1) {
    if (v->tsel_node.at == NONE)
        return b_false;
    b32 swap = v->tsel_b_line < v->tsel_a_line || (v->tsel_b_line == v->tsel_a_line && v->tsel_b_byte < v->tsel_a_byte);
    *l0 = swap ? v->tsel_b_line : v->tsel_a_line;
    *b0 = swap ? v->tsel_b_byte : v->tsel_a_byte;
    *l1 = swap ? v->tsel_a_line : v->tsel_b_line;
    *b1 = swap ? v->tsel_a_byte : v->tsel_b_byte;
    return *l0 != *l1 || *b0 != *b1;
}

/* the text picked, as it is in the file */
internal String8 tsel_text(View *v, Arena *arena) {
    u32 l0, b0, l1, b1;
    if (!tsel_range(v, &l0, &b0, &l1, &b1))
        return Str8(0, 0);
    FileText *ft = file_text(v, v->file_of[v->tsel_node.at]);
    if (!ft)
        return Str8(0, 0);
    Out o = OutMake();
    for (u32 l = l0; l <= l1 && l <= ft->lines; l++) {
        String8 line = file_line(ft, l - 1);
        usize s = l == l0 ? Min(b0, line.size) : 0, e = l == l1 ? Min(b1, line.size) : line.size;
        if (e > s)
            OutStr(&o, Str8Substr(line, s, e));
        if (l < l1)
            OutStr(&o, Str8Lit("\n"));
    }
    String8 text = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return text;
}

/* Ctrl+C: the text picked, or else (as before) nothing */
internal void text_copy(View *v) {
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 text = tsel_text(v, scratch.arena);
    if (text.size) {
        command(v, VCmd_Copy, Str8(0, 0), 0, text);
        u32 lines = 1;
        for (usize i = 0; i < text.size; i++)
            lines += text.str[i] == '\n';
        char msg[80];
        int n = snprintf(msg, sizeof(msg), lines > 1 ? TRF("copied %u lines") : TRF("copied"), lines);
        View_Toast(v, Str8(msg, n), v->now);
    }
    ScratchRelease(scratch);
}

/* behind a row of code that is picked: a band over the picked part of it */
internal void draw_tsel_row(View *v, TextGeo *t, u32 file, u32 line, u32 from, String8 text, f32 cx, f32 ly) {
    u32 l0, b0, l1, b1;
    if (!tsel_range(v, &l0, &b0, &l1, &b1) || v->file_of[v->tsel_node.at] != file || line < l0 || line > l1)
        return;
    u32 cs = line == l0 ? line_col(text, b0) : 0;
    u32 ce = line == l1 ? line_col(text, b1) : line_col(text, text.size) + 1; /* a line that goes on: its end too */
    u32 cap = t->wrap ? t->width : t->colw;
    u32 x0 = Max(cs, from), x1 = Min(ce, from + cap);
    if (x1 <= x0)
        return;
    v->g->rect(v->g->ctx, cx + (x0 - from) * t->cell, ly, (x1 - x0) * t->cell, t->lh, Fade(v->pal.in, 0.22f));
}

internal u32 cut_at(View *v, u32 node, f32 px, f32 py) {
    if (node == NONE || v->lines == Lines_Wrap || v->ring.on)
        return 0;
    Node *n = N(v, node);
    u32 file = v->file_of[node];
    if (n->first_child != NONE || !n->ncol || file == NONE)
        return 0;
    TextGeo t = text_geo(v, node, cur_box(v, node));
    if (t.lh < TEXT_PX * v->window.ui)
        return 0;
    f32 rel_x = (px - t.x) / t.cell - 2, rel_y = (py - t.top) / t.lh;
    if (rel_x < 0 || rel_y < 0)
        return 0;
    u32 c = (u32)(rel_x / (t.colw + 4)), row = (u32)rel_y, line, from;
    f32 col = rel_x - c * (t.colw + 4);
    if (c >= t.ncol || row >= t.rows || col < (f32)t.colw - 12 || col > t.colw + 2)
        return 0;
    if (!text_line_of(&t, c, row, &line, &from) || line > n->line1)
        return 0;
    FileText *ft = file_text(v, file);
    if (!ft)
        return 0;
    String8 text = file_line(ft, line - 1);
    return line_col(text, text.size) > t.colw ? line : 0;
}

/* the mention under a point of a text leaf shown as real text, or NONE */
internal u32 ref_at(View *v, u32 node, f32 px, f32 py) {
    if (node == NONE || v->ring.on)
        return NONE;
    Node *n = N(v, node);
    u32 file = v->file_of[node];
    if (n->first_child != NONE || !n->ncol || file == NONE || v->ref_start[file] == NONE)
        return NONE;
    TextGeo t = text_geo(v, node, cur_box(v, node));
    if (t.lh < TEXT_PX * v->window.ui)
        return NONE;
    f32 rel_x = (px - t.x) / t.cell - 2, rel_y = (py - t.top) / t.lh;
    if (rel_x < 0 || rel_y < 0)
        return NONE;
    u32 c = (u32)(rel_x / (t.colw + 4)), row = (u32)rel_y;
    u32 col = (u32)(rel_x - c * (t.colw + 4)), line, from;
    if (c >= t.ncol || row >= t.rows || col >= t.colw)
        return NONE;
    if (!text_line_of(&t, c, row, &line, &from) || line > n->line1)
        return NONE;
    col += from; /* the column in the whole line */
    FileText *ft = file_text(v, file);
    if (!ft)
        return NONE;
    String8 text = file_line(ft, line - 1);
    Index *ix = v->ix;
    u32 lo = v->ref_start[file], hi = ix->ref_count;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        Ref *r = &ix->refs[v->ref_order[mid]];
        if (v->file_of[r->src] == file && r->line < line)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (u32 k = lo; k < ix->ref_count; k++) {
        Ref *r = &ix->refs[v->ref_order[k]];
        if (v->file_of[r->src] != file || r->line != line)
            break;
        if (r->src == r->dst)
            continue;
        if (r->col < 1 || r->col - 1 > text.size)
            continue;
        u32 dc = line_col(text, r->col - 1);
        if (col >= dc && col < dc + name_cols(r->name))
            return v->ref_order[k];
    }
    return NONE;
}

internal Hot *hot_at(View *v, f32 x, f32 y) {
    for (u32 i = v->hot_count; i-- > 0;) {
        Hot *h = &v->hot[i];
        if (x >= h->x && y >= h->y && x < h->x + h->w && y < h->y + h->h)
            return h;
    }
    return 0;
}

internal Link *link_at(View *v, f32 x, f32 y) {
    /* How far the pointer is from each line: from the pieces between points
     * along it, not from the points (on a long line they are far apart, and
     * the pointer could sit on the line between two and miss). The nearest
     * within reach wins; the full lines before the faint ones at equal distance. */
    f32 best = U(v, 12);
    Link *hit = 0;
    for (u32 i = 0; i < v->link_count; i++) {
        Link *l = &v->links[i];
        /* nowhere near its box: not this one */
        f32 x0 = Min(l->ax, Min(l->bx, l->cx)) - best, x1 = Max(l->ax, Max(l->bx, l->cx)) + best;
        f32 y0 = Min(l->ay, Min(l->by, l->cy)) - best, y1 = Max(l->ay, Max(l->by, l->cy)) + best;
        if (x < x0 || x > x1 || y < y0 || y > y1)
            continue;
        f32 px = l->ax, py = l->ay;
        for (int k = 1; k <= 24; k++) {
            f32 u = k / 24.0f, w = 1 - u;
            f32 qx = w * w * l->ax + 2 * w * u * l->cx + u * u * l->bx;
            f32 qy = w * w * l->ay + 2 * w * u * l->cy + u * u * l->by;
            f32 dx = qx - px, dy = qy - py, len2 = dx * dx + dy * dy;
            f32 t = len2 > 0 ? Clamp(0, ((x - px) * dx + (y - py) * dy) / len2, 1) : 0;
            f32 ex = px + dx * t - x, ey = py + dy * t - y;
            f32 d = sqrtf(ex * ex + ey * ey);
            if (d < best) {
                best = d;
                hit = l;
            }
            px = qx;
            py = qy;
        }
    }
    return hit;
}

/* ---- moving a place by hand ---- */

internal b32 can_hold(View *v, u32 target, u32 moving) {
    if (target == NONE)
        return b_false;
    if (v->cls[moving] < 2)
        return v->cls[target] == 0 && !v->grp[target]; /* files and directories go into directories */
    if (v->grp[target])
        return b_false; /* a group is not in the code: what it is in is asked */
    if (v->cls[target] == 1)
        return N(v, target)->line1 > 0;                              /* definitions go into a file with text */
    return v->cls[target] == 2 && N(v, target)->first_child != NONE; /* or into a definition that has parts */
}

/* where the dragged place would go if dropped at a point: the innermost
 * thing under it that can hold it; NONE if nothing can */
internal u32 drop_target(View *v, f32 px, f32 py, u32 *under) {
    u32 m = v->moving.at;
    *under = NONE;
    if (!v->ix || m == NONE)
        return NONE;
    f64 mx, my;
    map_point(v, px, py, &mx, &my);
    u32 at = v->ix->root;
    Box64 rb = v->box[at];
    if (mx < rb.x || my < rb.y || mx >= rb.x + rb.w || my >= rb.y + rb.h)
        return NONE;
    for (;;) {
        u32 hit = NONE;
        if (is_open(v, at))
            for (u32 c = N(v, at)->first_child; c != NONE; c = N(v, c)->next_sibling) {
                if (c == m)
                    continue;
                Box64 cb = v->box[c];
                if (mx >= cb.x && my >= cb.y && mx < cb.x + cb.w && my < cb.y + cb.h) {
                    hit = c;
                    break;
                }
            }
        if (hit == NONE)
            break;
        at = hit;
    }
    u32 target = at;
    while (target != NONE && !can_hold(v, target, m)) {
        *under = target;
        target = N(v, target)->parent;
    }
    if (target == NONE || N(v, *under == NONE ? target : *under)->parent != target) {
        if (*under != NONE && N(v, *under)->parent != target)
            *under = NONE;
    }
    return target;
}

internal b32 is_stack(View *v, u32 i) {
    return v->cls[i] == 2 && !v->grp[i] && N(v, i)->first_child != NONE;
}

internal void draw_moving(View *v) {
    Gfx *g = v->g;
    u32 m = v->moving.at;
    if (m == NONE)
        return;
    Box64 b = v->box[m];
    f32 w = (f32)(b.w * v->s), h = (f32)(b.h * v->s);
    f32 x = v->mx - (f32)(v->grab_x * v->s), y = v->my - (f32)(v->grab_y * v->s);
    u32 t = v->drop.at;
    char msg[400];
    int n;
    Color tone = v->pal.out;
    if (t == NONE) {
        n = snprintf(msg, sizeof(msg), "%s", TRF("can't drop it here"));
        tone = v->pal.dim;
    } else {
        Box64 tb = v->box[t];
        Gfx_Frame(g, (f32)(tb.x * v->s + v->ox) - 2, (f32)(tb.y * v->s + v->oy) - 2, (f32)(tb.w * v->s) + 4,
                  (f32)(tb.h * v->s) + 4, U(v, 3), tone);
        String8 tn = display_name(v, t);
        if (t == N(v, m)->parent && !is_stack(v, t))
            n = snprintf(msg, sizeof(msg), "%s", TRF("place it here (the code doesn't change)"));
        else if (t == N(v, m)->parent)
            n = snprintf(msg, sizeof(msg), TRF("reorder inside %.*s"), (int)Min(tn.size, 200), (char *)tn.str);
        else
            n = snprintf(msg, sizeof(msg), TRF("move into %.*s"), (int)Min(tn.size, 200), (char *)tn.str);
    }
    g->rect(g->ctx, x, y, w, h, Fade(tone, 0.16f));
    Gfx_Frame(g, x, y, w, h, U(v, 2), tone);
    String8 name = display_name(v, m);
    f32 fs = U(v, 12);
    f32 tw = g->text_width(g->ctx, Font_Bold, fs, name), pad = U(v, 8);
    f32 px = v->mx + U(v, 14), py = v->my + U(v, 18);
    f32 mw = g->text_width(g->ctx, Font_Sans, fs, Str8(msg, n));
    Gfx_Round(g, px, py, Max(tw, mw) + pad * 2, fs * 3.4f, U(v, CORNER), Fade(v->pal.panel, 0.95f));
    g->text(g->ctx, Font_Bold, fs, px + pad, py + fs * 1.35f, name, v->pal.ink, 0);
    g->text(g->ctx, Font_Sans, fs, px + pad, py + fs * 2.75f, Str8(msg, n), tone, 0);
}

/* one operation as a line: verb, id, hash, then up to two more fields.
 * Tabs and newlines cannot be in the ids we send. */
internal void op_line_by(Out *o, char const *verb, String8 id, String8 hash, String8 a, String8 b) {
    String8 fields[] = { Str8C(verb), id, hash, a, b };
    u32 count = b.size ? 5 : 4;
    for (u32 i = 0; i < count; i++) {
        OutStr(o, fields[i]);
        OutStr(o, i + 1 < count ? Str8Lit("\t") : Str8Lit("\n"));
    }
}

internal void op_line(View *v, Out *o, char const *verb, u32 node, String8 a, String8 b) {
    op_line_by(o, verb, N(v, node)->id, N(v, node)->hash, a, b);
}

internal void op_send(View *v, char const *verb, u32 node, String8 a, String8 b, b32 has_pos, f64 x, f64 y) {
    Out o = OutMake();
    op_line(v, &o, verb, node, a, b);
    ViewCmd *c = command(v, VCmd_Op, Str8(0, 0), 0, OutString(&o));
    ArenaRelease(o.arena);
    c->has_pos = has_pos;
    c->x = x;
    c->y = y;
}

internal b32 in_multi(View *v, u32 node) {
    for (u32 i = 0; i < v->multi_count; i++)
        if (v->multi[i].at == node)
            return b_true;
    return b_false;
}

/* Does a picked place take part in what is done to the lead and the rest?
 * The project itself never does. Files and folders move into a folder, what
 * is in a file into a file: one of the other kind can't go along. */
internal b32 takes_part(View *v, u32 node, u32 lead, b32 moving) {
    if (N(v, node)->parent == NONE)
        return b_false;
    return !moving || (v->cls[node] < 2) == (v->cls[lead] < 2);
}

/* what a node's id counts it in: its parent, past the groups, which no id names */
internal u32 named_in(View *v, u32 node) {
    u32 in = N(v, node)->parent;
    while (in != NONE && v->grp[in])
        in = N(v, in)->parent;
    return in;
}

/* Would `node` go by another id once `gone` is no more? Of like names side by side the second is ~2 (make_ids): it, and
 * all in it, count up from the one before. */
internal b32 renames(View *v, u32 gone, u32 node) {
    Node *g = N(v, gone);
    u32 in = named_in(v, gone);
    while (node != NONE && named_in(v, node) != in)
        node = N(v, node)->parent;
    if (node == NONE || node == gone || v->cls[gone] < 2)
        return b_false;
    Node *n = N(v, node);
    b32 alike = Str8Match(n->name, g->name) && (n->name.size || Str8Match(n->kind, g->kind));
    return alike && (n->line0 != g->line0 ? n->line0 > g->line0 : node > gone);
}

/* the named place next to one in the same place, above it or below, but for those that are gone; NONE if there is none */
internal u32 beside(View *v, u32 at, b32 below, u32 const *gone, u32 gone_count) {
    u32 in = named_in(v, at), next = NONE, line = N(v, at)->line0;
    for (u32 k = 0; k < v->ix->node_count; k++) {
        Node *n = N(v, k);
        if (v->grp[k] || v->cls[k] < 2 || !n->name.size || (below ? n->line0 <= line : n->line0 >= line) ||
            named_in(v, k) != in)
            continue;
        b32 there = b_true;
        for (u32 q = 0; q < gone_count && there; q++)
            there = gone[q] != k;
        if (there && (next == NONE || (below ? n->line0 < N(v, next)->line0 : n->line0 > N(v, next)->line0)))
            next = k;
    }
    return next;
}

/* May `node` go now, those in `gone` having gone and those in `left` to go after it, without one of these getting
 * another id? It counts them down if it has their name; and if it stands between two like names, they are one place
 * without it, and those of that name from there on count anew */
internal b32 goes_now(View *v, u32 node, u32 const *gone, u32 gone_count, u32 const *left, u32 left_count) {
    for (u32 k = 0; k < left_count; k++)
        if (renames(v, node, left[k]))
            return b_false;
    if (v->cls[node] < 2)
        return b_true;
    u32 above = beside(v, node, b_false, gone, gone_count), below = beside(v, node, b_true, gone, gone_count);
    if (above == NONE || below == NONE || !Str8Match(N(v, above)->name, N(v, below)->name))
        return b_true;
    for (u32 k = 0; k < left_count; k++) {
        u32 at = left[k];
        while (at != NONE && named_in(v, at) != named_in(v, node))
            at = N(v, at)->parent;
        if (at != NONE && left[k] != node && N(v, at)->line0 >= N(v, above)->line0 &&
            Str8Match(N(v, at)->name, N(v, above)->name))
            return b_false;
    }
    return b_true;
}

/* The definitions right in a place, in the order they stand in, as it changes while places go and come one by one */
typedef struct {
    u32 in;
    u32 *at, count;
} Siblings;

internal b32 alike(View *v, u32 a, u32 b) {
    Node *x = N(v, a), *y = N(v, b);
    return Str8Match(x->name, y->name) && (x->name.size || Str8Match(x->kind, y->kind));
}

internal b32 is_gap(View *v, u32 node) {
    return Str8Match(N(v, node)->kind, Str8Lit("text"));
}

internal Siblings siblings_of(View *v, Arena *arena, u32 in, u32 room) {
    Siblings s = { in, 0, 0 };
    for (u32 pass = 0; pass < 2; pass++) {
        s.count = 0;
        for (u32 k = 0; k < v->ix->node_count; k++) {
            if (v->grp[k] || v->cls[k] < 2 || is_gap(v, k) || named_in(v, k) != in)
                continue;
            u32 to = s.count++;
            if (!pass)
                continue;
            for (; to && N(v, s.at[to - 1])->line0 > N(v, k)->line0; to--)
                s.at[to] = s.at[to - 1];
            s.at[to] = k;
        }
        if (!pass)
            s.at = PushArray(arena, u32, s.count + room + 1);
    }
    return s;
}

internal u32 sibling_index(Siblings const *s, u32 node) {
    for (u32 i = 0; i < s->count; i++)
        if (s->at[i] == node)
            return i;
    return NONE;
}

/* the id one of them goes by where it stands now (make_ids counts the same way) */
internal String8 sibling_id(View *v, Arena *arena, Siblings const *s, u32 node) {
    Node *n = N(v, node);
    u32 nth = 1;
    for (u32 i = 0; i < s->count && s->at[i] != node; i++)
        nth += alike(v, s->at[i], node);
    String8 id = Str8F(arena, "%.*s%s%s%.*s", Str8Expand(N(v, s->in)->id), v->cls[s->in] == 1 ? "#" : ".",
                       n->name.size ? "" : "@", Str8Expand(n->name.size ? n->name : n->kind));
    return nth > 1 ? Str8F(arena, "%.*s~%u", Str8Expand(id), nth) : id;
}

/* do two of one name stand side by side at a place? They may be one to the map then, and the rest counts anew */
internal b32 two_as_one(View *v, Siblings const *s, u32 i) {
    return i && i < s->count && alike(v, s->at[i - 1], s->at[i]);
}

/* Several definitions of one place go behind `after` in `to`, together and in the order they stand in: each behind the
 * one before it, by the ids they have by then. The lead goes last, as it is the one that is selected and placed. False,
 * and nothing written, where the ids can't be foretold: another program's map, or two of one name that would meet. */
internal b32 move_together(View *v, Out *o, u32 const *picked, u32 count, u32 lead, u32 to, u32 after,
                           b32 *lead_moved) {
    u32 from_in = named_in(v, picked[0]);
    for (u32 i = 0; i < count; i++) {
        if (v->cls[picked[i]] < 2 || is_gap(v, picked[i]) || named_in(v, picked[i]) != from_in ||
            renames(v, picked[i], to))
            return b_false;
        for (u32 up = from_in; up != NONE && up != to; up = named_in(v, up)) /* what they come out of counts on, too */
            if (named_in(v, up) == to && alike(v, up, picked[i]))
                return b_false;
    }
    ArenaTemp scratch = ScratchGet(&o->arena, 1);
    Arena *arena = scratch.arena;
    Siblings here = siblings_of(v, arena, from_in, 0), there = siblings_of(v, arena, to, count);
    Siblings *dst = to == from_in ? &here : &there;
    b32 ok = b_true;
    for (u32 i = 0; i < here.count; i++)
        ok = ok && Str8Match(sibling_id(v, arena, &here, here.at[i]), N(v, here.at[i])->id);
    for (u32 i = 0; i < there.count; i++)
        ok = ok && Str8Match(sibling_id(v, arena, &there, there.at[i]), N(v, there.at[i])->id);

    /* the picked by where they stand */
    u32 *order = PushArray(arena, u32, count + 1), n = 0;
    for (u32 i = 0; i < here.count; i++)
        for (u32 k = 0; k < count; k++)
            if (picked[k] == here.at[i])
                order[n++] = picked[k];
    ok = ok && n == count;

    /* `after` may be the lines between two of them, or one that goes itself: then it is what stands before that */
    u32 gap = is_gap(v, after) ? after : NONE, first = after;
    if (gap != NONE) {
        first = NONE;
        for (u32 i = 0; i < dst->count && N(v, dst->at[i])->line0 < N(v, gap)->line0; i++)
            first = dst->at[i];
    }
    for (u32 i = sibling_index(dst, first); i != NONE && in_multi(v, first); i--) {
        gap = NONE;
        first = i ? dst->at[i - 1] : NONE;
        if (!i)
            break;
    }
    if (first == NONE && gap == NONE) { /* the opening lines, if there are any */
        for (u32 c = N(v, to)->first_child; c != NONE && gap == NONE; c = N(v, c)->next_sibling)
            if (is_gap(v, c) && N(v, c)->id.size == N(v, to)->id.size + 6 &&
                Str8Match(Str8Skip(N(v, c)->id, N(v, to)->id.size + 1), Str8Lit("@head")))
                gap = c;
        ok = ok && gap != NONE;
    }

    usize begun = OutString(o).size;
    b32 met = b_false; /* two of one name stand side by side now: nothing more can be named for sure */
    *lead_moved = b_false;
    for (u32 k = 0; k <= count && ok; k++) { /* the lead's turn is the last */
        u32 i = k < count ? k : 0;
        while (k == count && i < count && order[i] != lead)
            i++;
        if (i == count)
            break; /* (it goes with one that it is in) */
        u32 node = order[i];
        if (k < count && node == lead)
            continue;
        u32 behind = i ? order[i - 1] : first;
        if (k < count && i && behind == lead)
            behind = i > 1 ? order[i - 2] : first;

        u32 was = sibling_index(&here, node), at = behind == NONE ? 0 : sibling_index(dst, behind) + 1;
        if (dst == &here && was == at)
            continue; /* there already */
        ok = !met;
        if (!ok)
            break;
        String8 anchor = behind != NONE ? sibling_id(v, arena, dst, behind) : Str8(0, 0);
        if (behind == first && gap != NONE)
            anchor = first == NONE
                         ? N(v, gap)->id
                         : Str8F(arena, "%.*s%s@after:%.*s", Str8Expand(N(v, to)->id), v->cls[to] == 1 ? "#" : ".",
                                 Str8Expand(Str8Skip(anchor, N(v, to)->id.size + 1)));
        op_line_by(o, "move", sibling_id(v, arena, &here, node), N(v, node)->hash, N(v, to)->id, anchor);
        for (u32 q = was; q + 1 < here.count; q++)
            here.at[q] = here.at[q + 1];
        here.count--;
        met = met || two_as_one(v, &here, was);
        at -= dst == &here && was < at;
        for (u32 q = dst->count++; q > at; q--)
            dst->at[q] = dst->at[q - 1];
        dst->at[at] = node;
        met = met || two_as_one(v, dst, at) || two_as_one(v, dst, at + 1);
        if (node == lead)
            *lead_moved = b_true;
    }
    ok = ok && OutString(o).size > begun;
    ScratchRelease(scratch);
    return ok;
}

/* the same operation on every place picked, as one command (and one undo).
 * A place inside another that takes part goes with it and is not named. */
internal void op_send_all(View *v, char const *verb, u32 lead, String8 a, String8 b, b32 has_pos, f64 x, f64 y) {
    b32 moving = a.size > 0; /* it has a target */
    u32 all[ArrayCount(v->multi)], n = 0;
    /* the lead last: it is the one that is selected afterwards, and placed */
    for (u32 pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < v->multi_count; i++) {
            u32 node = v->multi[i].at;
            if ((node == lead) != (pass == 1))
                continue;
            if (!takes_part(v, node, lead, moving))
                continue;
            b32 covered = b_false;
            for (u32 k = 0; k < v->multi_count && !covered; k++) {
                u32 other = v->multi[k].at;
                covered = other != node && takes_part(v, other, lead, moving) && inside(v, node, other);
            }
            if (!covered)
                all[n++] = node;
        }

    u32 to = moving ? Idx_Find(v->ix, a) : NONE, after = b.size ? Idx_Find(v->ix, b) : NONE;
    b32 lead_moved = b_true;
    Out o = OutMake();
    if (n > 1 && to != NONE && after != NONE && move_together(v, &o, all, n, lead, to, after, &lead_moved)) {
        n = 0;
    } else {
        ArenaRelease(o.arena);
        o = OutMake();
        lead_moved = b_true;
    }

    /* else each by the id it has now: one that another's going would rename goes before that other. If each would rename
     * another, no order is right */
    u32 gone[ArrayCount(v->multi)], gone_count = 0;
    for (; n; n--) {
        u32 at = 0; /* the first that may */
        while (at < n && !goes_now(v, all[at], gone, gone_count, all, n))
            at++;
        /* (nor if what the lead is to stand behind would go by another id by then) */
        b32 lost = at < n && all[at] != lead && after != NONE && renames(v, all[at], after);
        if (at == n || lost) {
            View_Toast(v, TR("some of these have the same name: delete or move them one after the other"), v->now);
            ArenaRelease(o.arena);
            return;
        }
        op_line(v, &o, verb, all[at], a, all[at] == lead ? b : Str8(0, 0));
        gone[gone_count++] = all[at];
        for (u32 k = at; k + 1 < n; k++)
            all[k] = all[k + 1];
    }
    ViewCmd *c = command(v, VCmd_Op, Str8(0, 0), 0, OutString(&o));
    ArenaRelease(o.arena);
    c->has_pos = has_pos && lead_moved;
    c->x = x;
    c->y = y;
}

internal void drop_moving(View *v, f32 px, f32 py) {
    u32 m = v->moving.at, under;
    u32 t = drop_target(v, px, py, &under);
    hold(v, &v->moving, NONE);
    hold(v, &v->drop, NONE);
    if (t == NONE) {
        View_Toast(v, TR("it can't go there"), v->now);
        return;
    }
    f64 nx, ny;
    map_point(v, px, py, &nx, &ny);
    nx -= v->grab_x;
    ny -= v->grab_y;
    if (t == N(v, m)->parent && !is_stack(v, t)) {
        /* the same container: only the map changes. Its box, and all inside it, move */
        Index *ix = v->ix;
        f64 dx = nx - ix->nodes[m].x, dy = ny - ix->nodes[m].y;
        for (u32 i = 0; i < ix->node_count; i++) {
            if (!inside(v, i, m))
                continue;
            ix->nodes[i].x += dx;
            ix->nodes[i].y += dy;
        }
        ask(v, VCmd_Arrange);
        return;
    }
    /* into a stack: after the part the pointer is below */
    String8 after = Str8(0, 0);
    if (is_stack(v, t)) {
        f64 mx_, my;
        map_point(v, px, py, &mx_, &my);
        u32 best = NONE;
        for (u32 c = N(v, t)->first_child; c != NONE; c = N(v, c)->next_sibling) {
            if (c == m)
                continue;
            Box64 cb = v->box[c];
            if (cb.y + cb.h / 2 <= my && (best == NONE || cb.y > v->box[best].y))
                best = c;
        }
        if (best != NONE)
            after = N(v, best)->id;
        else {
            /* above everything: after the opening line, which is the first text part */
            for (u32 c = N(v, t)->first_child; c != NONE; c = N(v, c)->next_sibling)
                if (c != m && (best == NONE || v->box[c].y < v->box[best].y))
                    best = c;
            if (best != NONE)
                after = N(v, best)->id;
        }
    } else if (v->cls[m] == 2 && under != NONE && under != m) {
        after = N(v, under)->id; /* dropped on a definition of the file: after it in the source */
    }
    if (v->multi_count > 1 && in_multi(v, m))
        op_send_all(v, "move", m, N(v, t)->id, after, b_true, nx, ny);
    else
        op_send(v, "move", m, N(v, t)->id, after, b_true, nx, ny);
}
