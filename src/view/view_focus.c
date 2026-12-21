/*
 * The selection: its lines to what it touches, the way between two places.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- drawing: the selection ---- */

/* the box that stands for a node now: its outermost ancestor that is not
 * showing its children, or that is wholly off screen */
internal u32 rep(View *v, u32 i) {
    u32 path[128], depth = 0;
    for (u32 a = i; a != NONE && depth < ArrayCount(path); a = N(v, a)->parent) path[depth++] = a;
    for (u32 k = depth; k-- > 1;) if (!is_open(v, path[k]) || off_screen(v, path[k])) return path[k];
    return path[0];
}

internal void pill(View *v, FontId font, f32 size, f32 cx, f32 cy, String8 s, Color ink) {
    Gfx *g = v->g;
    f32 w = g->text_width(g->ctx, font, size, s), pad = size * 0.45f;
    Gfx_Round(g, cx - w / 2 - pad, cy - size * 0.75f, w + pad * 2, size * 1.5f, size * 0.4f, Fade(v->pal.panel, 0.92f));
    g->text(g->ctx, font, size, cx - w / 2, cy + size * 0.35f, s, ink, 0);
}

/* ---- the uses: where, in the code, the selection's lines begin and end ---- */

/* where a mention is drawn now: the piece of code that holds its line, if
 * that is open on screen with its lines in sight */
typedef struct { u32 leaf, row, col, c; TextGeo t; f32 colx, ly; b32 real, named; FileText *ft; } UseGeo;

internal b32 use_geo(View *v, Ref *r, UseGeo *u) {
    u32 at = r->src;
    for (;;) {                              /* down to the smallest piece that holds the line */
        u32 c = N(v, at)->first_child;
        for (; c != NONE; c = N(v, c)->next_sibling) {
            Node *m = N(v, c);
            if (m->line0 && m->line0 <= r->line && r->line <= m->line1) break;
        }
        if (c == NONE) break;
        at = c;
    }
    Node *n = N(v, at);
    if (n->first_child != NONE || !n->ncol || !n->line1 || r->line < n->line0 || r->line > n->line1) return b_false;
    if (inside(v, at, v->sel) != inside(v, r->src, v->sel)) return b_false;
    if (rep(v, at) != at || v->file_of[at] == NONE) return b_false;
    u->leaf = at;
    u->t = text_geo(v, at, cur_box(v, at));
    if (u->t.lh < 1.3f || !u->t.rows) return b_false;
    u32 rel = r->line - n->line0;
    u->c = rel / u->t.rows; u->row = rel % u->t.rows;
    u->colx = u->t.x + (2 + u->c * (u->t.colw + 4)) * u->t.cell;
    u->ly = u->t.top + u->row * u->t.lh;
    if (u->ly + u->t.lh < 0 || u->ly > v->H || u->colx > v->W || u->colx + u->t.colw * u->t.cell < 0) return b_false;
    u->real = u->t.lh >= TEXT_PX * v->ui;
    u->ft = file_text(v, v->file_of[at]);
    if (!u->ft) return b_false;
    /* the column of the name, tabs counted as they are drawn */
    String8 line = file_line(u->ft, r->line - 1);
    u->named = r->col >= 1 && r->col - 1 + r->name.size <= line.size;
    u32 col = 0;
    for (usize q = 0; u->named && q + 1 < r->col; q++) {
        u8 ch = line.str[q];
        if (ch == '\t') col = (col / 4 + 1) * 4; else if ((ch & 0xc0) != 0x80) col++;
    }
    u->col = col;
    if (col + r->name.size > u->t.colw) u->named = b_false;
    return b_true;
}

/* the first use of the selection in sight in each piece of code: where its blue line ends */
internal void collect_spots(View *v) {
    v->spot_count = 0;
    for (u32 k = 0; k < v->use_count && v->spot_count < ArrayCount(v->spot); k++) {
        Ref *r = &v->ix->refs[v->ref_order[v->uses[k]]];
        if (!inside(v, r->dst, v->sel)) continue;
        UseGeo u;
        if (!use_geo(v, r, &u)) continue;
        u32 j = 0;
        while (j < v->spot_count && v->spot[j].leaf != u.leaf) j++;
        if (j < v->spot_count) continue;
        v->spot[v->spot_count].leaf = u.leaf;
        v->spot[v->spot_count].x = u.colx - u.t.cell;
        v->spot[v->spot_count].y = u.ly + u.t.lh / 2;
        v->spot_count++;
    }
}

/* Each use marked where it is written. Uses of the selection, out under
 * the veil, get their line lifted back to full strength, a bar beside it
 * and the name in blue; what the selection uses is named in orange in its
 * own text. Zoomed out too far for letters, the bar and a stroke where the
 * name would be. */
internal void draw_uses(View *v) {
    Gfx *g = v->g;
    u32 last_leaf = NONE, last_line = 0;
    for (u32 k = 0; k < v->use_count; k++) {
        Ref *r = &v->ix->refs[v->ref_order[v->uses[k]]];
        UseGeo u;
        if (!use_geo(v, r, &u)) continue;
        b32 in = inside(v, r->dst, v->sel);
        Color c = in ? v->pal.in : v->pal.out;
        TextGeo *t = &u.t;
        f32 size = t->cell / g->mono_advance(g->ctx);
        b32 again = u.leaf == last_leaf && r->line == last_line;
        last_leaf = u.leaf; last_line = r->line;
        if (in && !again) {
            if (u.real) g->rect(g->ctx, u.colx - 0.5f * t->cell, u.ly, (t->colw + 1) * t->cell, t->lh, leaf_color(v, N(v, u.leaf)->kind));
            g->rect(g->ctx, u.colx - 0.5f * t->cell, u.ly, (t->colw + 1) * t->cell, t->lh, Fade(c, 0.10f));
            g->rect(g->ctx, u.colx - 1.6f * t->cell, u.ly, Max(2, 0.55f * t->cell), t->lh, c);
            if (u.real) draw_code_line(v, u.ft, r->line - 1, u.colx, u.ly, t, size);
        }
        if (!u.named) continue;
        f32 x = u.colx + u.col * t->cell, w = r->name.size * t->cell;
        if (u.real) {
            Gfx_Round(g, x - 0.2f * t->cell, u.ly + t->lh * 0.08f, w + 0.4f * t->cell, t->lh * 0.84f, t->lh * 0.2f, Fade(c, 0.22f));
            g->text(g->ctx, Font_Mono, size, x, u.ly + t->lh * 0.74f, r->name, c, t->cell);
        } else {
            g->rect(g->ctx, x, u.ly + t->lh * 0.22f, w, Max(t->lh * 0.56f, 1), c);
        }
    }
}

internal void draw_links(View *v, Rel *list, u32 count, Color color, f32 bend, b32 to_uses) {
    Gfx *g = v->g;
    f64 s = v->s;
    Box64 sb = cur_box(v, v->sel);
    f32 fx = (f32)((sb.x + sb.w / 2) * s + v->ox), fy = (f32)((sb.y + sb.h / 2) * s + v->oy);
    v->touched_count = 0;
    for (u32 i = 0; i < count; i++) {
        if (!v->type_on[list[i].type]) continue;
        u32 r = rep(v, list[i].node);
        if (inside(v, v->sel, r)) continue;         /* it contains the selection */
        if (!v->acc[r]) v->touched[v->touched_count++] = r;
        v->acc[r] += list[i].count;
    }
    ArenaTemp scratch = ScratchGet(0, 0);
    Rel *reps = PushArrayNoZero(scratch.arena, Rel, v->touched_count + 1);
    for (u32 i = 0; i < v->touched_count; i++) {
        reps[i].node = v->touched[i]; reps[i].count = v->acc[v->touched[i]];
        v->acc[v->touched[i]] = 0;
    }
    if (v->touched_count > 1) qsort(reps, v->touched_count, sizeof(Rel), cmp_rel);
    u32 tags = 0;
    for (u32 i = 0; i < v->touched_count; i++) {
        u32 r = reps[i].node;
        Box64 rb = cur_box(v, r);
        f32 tx = (f32)((rb.x + rb.w / 2) * s + v->ox), ty = (f32)((rb.y + rb.h / 2) * s + v->oy);
        /* a use of the selection in sight: the line ends beside it */
        for (u32 j = 0; to_uses && j < v->spot_count; j++)
            if (v->spot[j].leaf == r) { tx = v->spot[j].x; ty = v->spot[j].y; break; }
        f32 dx = tx - fx, dy = ty - fy;
        /* start where the way to it leaves the selection, so its inside stays clear */
        f32 k = Min(1, Min((f32)(sb.w * s / 2) / (fabsf(dx) + 1e-6f), (f32)(sb.h * s / 2) / (fabsf(dy) + 1e-6f)));
        f32 ax = fx + dx * k, ay = fy + dy * k;
        f32 cx = (ax + tx) / 2 - (ty - ay) * bend, cy = (ay + ty) / 2 + (tx - ax) * bend;
        /* the strongest ties are drawn in full; past those, a faint line
         * each, so a place tied to a thousand others still shows where they
         * are without burying the map */
        if (i >= MAX_STRONG) {
            if (i < MAX_FAINT) {
                Gfx_Curve(g, ax, ay, cx, cy, tx, ty, U(v, 1), Fade(color, 0.16f));
                /* faint, and still a line that leads somewhere */
                if (v->link_count < MAX_LINKS) {
                    Link *l = &v->links[v->link_count++];
                    l->ax = ax; l->ay = ay; l->cx = cx; l->cy = cy; l->bx = tx; l->by = ty; l->node = r;
                }
            }
            continue;
        }
        f32 thick = Min(U(v, 6), U(v, 1.2f) + 0.9f * log2f((f32)reps[i].count + 1));
        Gfx_Curve(g, ax, ay, cx, cy, tx, ty, thick, Fade(color, 0.72f));
        Gfx_Frame(g, (f32)(rb.x * s + v->ox), (f32)(rb.y * s + v->oy), (f32)(rb.w * s), (f32)(rb.h * s), U(v, 2), color);
        Gfx_Disc(g, tx, ty, U(v, 3.5f), color);
        if (v->link_count < MAX_LINKS) {
            Link *l = &v->links[v->link_count++];
            l->ax = ax; l->ay = ay; l->cx = cx; l->cy = cy; l->bx = tx; l->by = ty; l->node = r;
        }
        /* a name tag, unless the place is big enough to be read as it is */
        b32 readable = N(v, r)->first_child == NONE && 2 * s >= TEXT_PX * v->ui;
        if (tags < 24 && !readable && N(v, r)->name.size && tx > 0 && ty > 0 && tx < v->W && ty < v->H) {
            pill(v, Font_Bold, U(v, 11.5f), tx, ty - U(v, 16), N(v, r)->name, color);
            tags++;
        }
    }
    ScratchRelease(scratch);
}

/* The shortest chain from a to b along what is switched on (calls, uses,
 * and, if asked, imports), each step from a place, or from something
 * inside it, to the next. Its places are written to v->way; false if
 * there is none. */
internal b32 find_way(View *v, u32 a, u32 b, b32 imports) {
    Index *ix = v->ix;
    u32 n = ix->node_count;
    ArenaTemp scratch = ScratchGet(0, 0);
    Arena *arena = scratch.arena;
    /* every edge under the place it leaves and under all that place is in */
    u32 *first = PushArray(arena, u32, n + 2);
    u8 *usable = PushArray(arena, u8, ix->edge_count + 1);
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (Str8Match(e->type, Str8Lit("cochange")) || e->src == NONE || e->dst == NONE) continue;
        if (!imports && (Str8Match(e->type, Str8Lit("import")) || Str8Match(e->type, Str8Lit("declare")))) continue;
        u32 type = 0;
        while (type < v->type_count && !Str8Match(v->types[type], e->type)) type++;
        if (type == v->type_count || !v->type_on[type]) continue;
        /* what everything uses leads everywhere; unless it is where the way is to end */
        if (v->hub[e->dst] && !v->show_hubs && !inside(v, e->dst, b)) continue;
        usable[i] = 1;
        for (u32 at = e->src; at != NONE; at = N(v, at)->parent) first[at + 1]++;
    }
    for (u32 i = 0; i < n; i++) first[i + 1] += first[i];
    u32 *fill = PushArrayNoZero(arena, u32, n + 1);
    MemCopy(fill, first, sizeof(u32) * n);
    u32 *list = PushArrayNoZero(arena, u32, first[n] + 1);
    for (u32 i = 0; i < ix->edge_count; i++) {
        if (!usable[i]) continue;
        for (u32 at = ix->edges[i].src; at != NONE; at = N(v, at)->parent) list[fill[at]++] = ix->edges[i].dst;
    }
    u32 *prev = PushArrayNoZero(arena, u32, n + 1);
    u8 *seen = PushArray(arena, u8, n + 1);
    u32 *queue = PushArrayNoZero(arena, u32, n + 1);
    u32 head = 0, tail = 0, goal = NONE;
    queue[tail++] = a; seen[a] = 1; prev[a] = NONE;
    while (head < tail && goal == NONE) {
        u32 x = queue[head++];
        for (u32 k = first[x]; k < first[x + 1]; k++) {
            u32 d = list[k];
            if (seen[d] || inside(v, d, x) || inside(v, x, d)) continue;
            seen[d] = 1; prev[d] = x;
            if (inside(v, d, b)) { goal = d; break; }
            queue[tail++] = d;
        }
    }
    b32 found = b_false;
    if (goal != NONE) {
        u32 len = 0;
        for (u32 at = goal; at != NONE; at = prev[at]) len++;
        if (len <= ArrayCount(v->way)) {
            v->way_count = len;
            for (u32 at = goal; at != NONE; at = prev[at]) v->way[--len] = at;
            found = b_true;
        }
    }
    ScratchRelease(scratch);
    return found;
}

/* w: from the first place picked to the second, or the other way round */
internal void show_way(View *v) {
    if (v->multi_count != 2) {
        View_Toast(v, TR("select two places (click one, Shift+click the other), then press w for the path between them"), v->now);
        return;
    }
    u32 a = v->multi[0], b = v->multi[1];
    if (inside(v, a, b) || inside(v, b, a)) { View_Toast(v, TR("one is inside the other"), v->now); return; }
    v->way_count = 0;
    /* who calls and uses whom says more than who includes whom: imports
     * are walked only when there is no way without them */
    if (!find_way(v, a, b, b_false) && !find_way(v, b, a, b_false) && !find_way(v, a, b, b_true) && !find_way(v, b, a, b_true)) {
        View_Toast(v, TR("no path between them through the lines that are on"), v->now);
        return;
    }
    /* all of it on screen */
    f64 x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (u32 i = 0; i < v->way_count; i++) {
        Box64 bx = v->box[v->way[i]];
        x0 = Min(x0, bx.x); y0 = Min(y0, bx.y); x1 = Max(x1, bx.x + bx.w); y1 = Max(y1, bx.y + bx.h);
    }
    Box64 all = { x0, y0, x1 - x0, y1 - y0 };
    history_push(v);
    fly_to_box(v, all, 0);
    char msg[240];
    int len = snprintf(msg, sizeof(msg), v->way_count == 2 ? TRF("%u step:  ") : TRF("%u steps:  "), v->way_count - 1);
    for (u32 i = 0; i < v->way_count && len < (int)sizeof(msg) - 40; i++) {
        String8 name = display_name(v, v->way[i]);
        len += snprintf(msg + len, sizeof(msg) - len, "%s%.*s", i ? "  \xe2\x86\x92  " : "", (int)Min(name.size, 28), (char*)name.str);
    }
    View_Toast(v, Str8(msg, Min(len, (int)sizeof(msg) - 1)), v->now);
}

internal void draw_way(View *v) {
    Gfx *g = v->g;
    f64 s = v->s;
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    f32 px = 0, py = 0;
    for (u32 i = 0; i < v->way_count; i++) {
        u32 r = rep(v, v->way[i]);
        Box64 b = cur_box(v, r);
        f32 x = (f32)(b.x * s + v->ox), y = (f32)(b.y * s + v->oy), w = (f32)(b.w * s), h = (f32)(b.h * s);
        f32 cx = x + w / 2, cy = y + h / 2;
        if (i) {
            /* from the edge of the one before to the edge of this one */
            f32 dx = cx - px, dy = cy - py;
            f32 mx = (px + cx) / 2 - dy * 0.10f, my = (py + cy) / 2 + dx * 0.10f;
            Gfx_Curve(g, px, py, mx, my, cx, cy, U(v, 3), Fade(v->pal.out, 0.85f));
            Gfx_Disc(g, cx, cy, U(v, 4.5f), v->pal.out);
        }
        b32 end = r == rep(v, v->way[0]) || r == rep(v, v->way[v->way_count - 1]);
        Gfx_Frame(g, x - 1, y - 1, w + 2, h + 2, U(v, 2.5f), end ? v->pal.sel : v->pal.out);
        px = cx; py = cy;
    }
    /* names over the lines, numbered in the order of the way; steps that
     * fall in one box on screen (it is closed) share one tag */
    for (u32 i = 0; i < v->way_count;) {
        u32 r = rep(v, v->way[i]);
        Box64 b = cur_box(v, r);
        f32 cx = (f32)((b.x + b.w / 2) * s + v->ox), top = (f32)(b.y * s + v->oy);
        char text[200];
        int len = snprintf(text, sizeof(text), "%u  ", i + 1);
        u32 k = i;
        for (; k < v->way_count && rep(v, v->way[k]) == r; k++) {
            String8 name = display_name(v, v->way[k]);
            if (len < (int)sizeof(text) - 50)
                len += snprintf(text + len, sizeof(text) - len, "%s%.*s", k > i ? "  \xe2\x86\x92  " : "", (int)Min(name.size, 40), (char*)name.str);
        }
        b32 end = i == 0 || k == v->way_count;
        pill(v, Font_Bold, U(v, 12), cx, top - U(v, 12), Str8(text, len), end ? v->pal.sel : v->pal.out);
        i = k;
    }
}

internal void draw_focus(View *v) {
    if (v->way_count > 1) { v->link_count = 0; draw_way(v); return; }
    Gfx *g = v->g;
    Box64 b = cur_box(v, v->sel);
    f32 x = (f32)(b.x * v->s + v->ox), y = (f32)(b.y * v->s + v->oy), w = (f32)(b.w * v->s), h = (f32)(b.h * v->s);
    /* veil everything but the selection */
    /* on whole pixels, or the four pieces show seams between them */
    f32 x0 = floorf(Clamp(0, x, v->W)), x1 = floorf(Clamp(0, x + w, v->W)), y0 = floorf(Clamp(0, y, v->H)), y1 = floorf(Clamp(0, y + h, v->H));
    g->rect(g->ctx, 0, 0, v->W, y0, v->pal.veil);
    g->rect(g->ctx, 0, y1, v->W, v->H - y1, v->pal.veil);
    g->rect(g->ctx, 0, y0, x0, y1 - y0, v->pal.veil);
    g->rect(g->ctx, x1, y0, v->W - x1, y1 - y0, v->pal.veil);
    v->link_count = 0;
    /* a layer's lines have the layer's colour, and no direction */
    b32 layered = layer_lines_type(v) != NONE;
    collect_spots(v);
    draw_links(v, v->in,  v->in_count,  v->pal.in,  0.12f, b_true);
    draw_links(v, v->out, v->out_count, layered ? v->pal.mark : v->pal.out, -0.12f, b_false);
    draw_uses(v);
    /* the line under the pointer says it can be clicked: it leads to its other end */
    if (!v->down && !hot_at(v, v->mx, v->my)) {
        Link *l = link_at(v, v->mx, v->my);
        if (l) {
            Gfx_Curve(g, l->ax, l->ay, l->cx, l->cy, l->bx, l->by, U(v, 6), Fade(v->pal.sel, 0.55f));
            Gfx_Disc(g, l->bx, l->by, U(v, 6), v->pal.sel);
        }
    }
    Gfx_Frame(g, x - 1, y - 1, w + 2, h + 2, U(v, 2.5f), v->pal.sel);
    /* the others picked with it */
    for (u32 i = 0; i < v->multi_count; i++) {
        if (v->multi[i] == v->sel) continue;
        Box64 mb = cur_box(v, v->multi[i]);
        Gfx_Frame(g, (f32)(mb.x * v->s + v->ox) - 1, (f32)(mb.y * v->s + v->oy) - 1, (f32)(mb.w * v->s) + 2, (f32)(mb.h * v->s) + 2, U(v, 2), v->pal.sel);
    }
}
