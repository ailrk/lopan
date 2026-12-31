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
    for (u32 a = i; a != NONE && depth < ArrayCount(path); a = N(v, a)->parent)
        path[depth++] = a;
    for (u32 k = depth; k-- > 1;)
        if (!is_open(v, path[k]) || off_screen(v, path[k]))
            return path[k];
    return path[0];
}

internal void pill(View *v, FontId font, f32 size, f32 cx, f32 cy, String8 s, Color ink) {
    Gfx *g = v->g;
    f32 w = g->text_width(g->ctx, font, size, s), pad = size * 0.45f;
    Gfx_Round(g, cx - w / 2 - pad, cy - size * 0.75f, w + pad * 2, size * 1.5f, size * 0.4f, Fade(v->pal.panel, 0.92f));
    g->text(g->ctx, font, size, cx - w / 2, cy + size * 0.35f, s, ink, 0);
}

/* ---- the uses: where, in the code, the selection's lines begin and end ---- */

internal Ref *use_ref(View *v, u32 k) {
    return &v->ix->refs[v->ref_order[v->uses[k]]];
}
internal b32 use_on(View *v, u32 k) {
    return v->type_on[v->use_type[k]];
}
internal b32 use_in(View *v, u32 k) {
    return inside(v, use_ref(v, k)->dst, v->sel.at);
} /* it uses the selection */

/* the smallest piece of code that holds a mention's line: what draws it */
internal u32 use_leaf(View *v, Ref *r) {
    u32 at = r->src;
    for (;;) {
        u32 c = N(v, at)->first_child;
        for (; c != NONE; c = N(v, c)->next_sibling) {
            Node *m = N(v, c);
            if (m->line0 && m->line0 <= r->line && r->line <= m->line1)
                break;
        }
        if (c == NONE)
            break;
        at = c;
    }
    Node *n = N(v, at);
    if (n->first_child != NONE || !n->ncol || !n->line1 || r->line < n->line0 || r->line > n->line1)
        return NONE;
    if (inside(v, at, v->sel.at) != inside(v, r->src, v->sel.at) || v->file_of[at] == NONE)
        return NONE;
    return at;
}

/* where a mention is drawn now: the piece of code that holds its line, if
 * that is open on screen with its lines in sight */
typedef struct {
    u32 leaf, row, col, c, from;
    TextGeo t;
    f32 colx, ly;
    b32 real, named;
    FileText *ft;
} UseGeo; /* from: where in its line the row starts */

internal b32 use_geo(View *v, Ref *r, UseGeo *u) {
    u32 at = use_leaf(v, r);
    if (at == NONE || rep(v, at) != at)
        return b_false;
    u->leaf = at;
    u->ft = file_text(v, v->file_of[at]);
    if (!u->ft)
        return b_false;
    u->t = text_geo(v, at, cur_box(v, at));
    if (u->t.lh < 1.3f || !u->t.rows)
        return b_false;
    /* the name's column in its line, tabs counted as they are drawn */
    String8 line = geo_line(&u->t, u->ft, r->line - 1); /* (a prototype: cut where its body opens) */
    u->named = r->col >= 1 && r->col - 1 + r->name.size <= line.size;
    u32 col = u->named ? line_col(line, r->col - 1) : 0;
    TextAt a = text_at(&u->t, r->line, col);
    u->c = a.c;
    u->row = a.row;
    u->col = a.col;
    u->from = col - a.col;
    if (u->t.head_only && u->row >= u->t.total)
        u->named = b_false; /* in a body left out: its line is the one saying so */
    u->colx = u->t.x + (2 + u->c * (u->t.colw + 4)) * u->t.cell;
    u->ly = u->t.top + u->row * u->t.lh;
    if (u->ly + u->t.lh < 0 || u->ly > v->H || u->colx > v->W || u->colx + u->t.colw * u->t.cell < 0)
        return b_false;
    u->real = u->t.lh >= TEXT_PX * v->window.ui;
    if (u->col + name_cols(r->name) > u->t.colw)
        u->named = b_false; /* cut, or over the end of a wrapped row */
    return b_true;
}

/* where on the map the line of a use is written, in the leaf that holds it; *name_end: where the name in it ends */
internal Box64 use_line_box(View *v, Ref *r, u32 leaf, f64 *name_end) {
    Node *n = N(v, leaf);
    Box64 b = v->box[leaf];
    TextGeo t = text_geo(v, leaf, b); /* only its rows and columns are used here, not the screen */
    FileText *ft = file_text(v, v->file_of[leaf]);
    String8 text = ft ? file_line(ft, r->line - 1) : Str8(0, 0);
    TextAt a = text_at(&t, r->line, r->col >= 1 ? line_col(text, r->col - 1) : 0);
    Box64 line = { b.x + 2 + a.c * (n->colw + 4.0), b.y + 1 + a.row * 2.0, n->colw, 2 };
    *name_end = Min(line.x + a.col + name_cols(r->name), line.x + line.w);
    return line;
}

/* To a line of code, in the middle of the window. One too wide to be read whole is read from its beginning, or
 * from as far on as brings the name in it into sight */
internal void fly_to_line(View *v, Box64 line, f64 name_end) {
    f64 s, cx, cy;
    fit_box(v, line, reading_scale(v), &s, &cx, &cy);
    if (2 * s < READ_PX * v->window.ui) {
        f64 left, right, air = U(v, 24);
        s = READ_PX / 2 * v->window.ui;
        free_span(v, b_true, v->W, &left, &right);
        f64 from = Max(line.x, name_end - (v->W - left - right - 2 * air) / s);
        cx = from + (v->W / 2 - left - air) / s;
    }
    v->zoom_to = 0;
    fly_to(v, s, cx, cy);
}

/* To a use: its line in the middle of the window, at a size to read, lit
 * for a moment. The selection stays. */
internal void go_to_use(View *v, u32 k) {
    if (k >= v->use_count)
        return;
    Ref *r = use_ref(v, k);
    u32 leaf = use_leaf(v, r);
    Camera was = camera_goal(v);
    if (leaf == NONE) {
        u32 to = use_in(v, k) ? r->src : r->dst;
        fly_to_box(v, focus_box(v, to), reading_scale(v));
        history_viewed(v, was);
        return;
    }
    f64 name_end;
    Box64 line = use_line_box(v, r, leaf, &name_end);
    fly_to_line(v, line, name_end);
    history_viewed(v, was);
    v->flash_ref = v->ref_order[v->uses[k]];
    v->flash_t0 = v->now;
}

/* the first use of the selection from inside a place: where its blue line leads */
internal u32 first_use_in(View *v, u32 node) {
    for (u32 k = 0; k < v->use_count; k++)
        if (use_on(v, k) && use_in(v, k) && inside(v, use_ref(v, k)->src, node))
            return k;
    return NONE;
}

/* j, k: the next or the one before of the places that use the selection, through the whole project */
internal void step_use(View *v, int dir) {
    if (v->sel.at == NONE) {
        View_Toast(v, TR("select something first"), v->now);
        return;
    }
    u32 total = 0, at = 0;
    for (u32 k = 0; k < v->use_count; k++)
        if (use_on(v, k) && use_in(v, k))
            total++;
    if (!total) {
        View_Toast(v, TR("nothing uses the selection"), v->now);
        return;
    }
    /* the n-th of them, counting from the one gone to last */
    u32 now = NONE;
    for (u32 k = 0, n = 0; k < v->use_count; k++) {
        if (!use_on(v, k) || !use_in(v, k))
            continue;
        if (k == v->use_at)
            now = n;
        n++;
    }
    at = now == NONE ? (dir > 0 ? 0 : total - 1) : (now + total + (u32)dir) % total;
    for (u32 k = 0, n = 0; k < v->use_count; k++) {
        if (!use_on(v, k) || !use_in(v, k))
            continue;
        if (n++ != at)
            continue;
        v->use_at = k;
        go_to_use(v, k);
        Ref *r = use_ref(v, k);
        char msg[200];
        int len = snprintf(msg, sizeof(msg), TRF("use %u of %u"), at + 1, total);
        String8 name = display_name(v, r->src);
        len += snprintf(msg + len, sizeof(msg) - len, "  \xc2\xb7  %.*s:%u", (int)text_cut(name, 60), (char *)name.str,
                        r->line);
        View_Toast(v, Str8(msg, Min(len, (int)sizeof(msg) - 1)), v->now);
        break;
    }
}

/* Where the blue lines meet the code, for those in sight: each ends beside
 * the first use of the selection in its piece of code. */
internal void collect_spots(View *v) {
    v->spot_count = 0;
    for (u32 k = 0; k < v->use_count && v->spot_count < ArrayCount(v->spot); k++) {
        if (!use_on(v, k))
            continue;
        if (!use_in(v, k))
            continue;
        Ref *r = use_ref(v, k);
        UseGeo u;
        if (!use_geo(v, r, &u))
            continue;
        u32 j = 0;
        while (j < v->spot_count && v->spot[j].key != u.leaf)
            j++;
        if (j < v->spot_count)
            continue;
        v->spot[j].key = u.leaf;
        v->spot[j].x = u.colx - u.t.cell;
        v->spot[j].y = u.ly + u.t.lh / 2;
        v->spot_count++;
    }
}

internal b32 spot_of(View *v, u32 key, f32 *x, f32 *y) {
    for (u32 j = 0; j < v->spot_count; j++)
        if (v->spot[j].key == key) {
            *x = v->spot[j].x;
            *y = v->spot[j].y;
            return b_true;
        }
    return b_false;
}

/* Each use marked where it is written. Uses of the selection, out under
 * the veil, get their line lifted back to full strength, a bar beside it
 * and the name in blue; what the selection uses is named in orange in its
 * own text. Zoomed out too far for letters, the bar and a stroke where the
 * name would be. */
internal void draw_uses(View *v) {
    Gfx *g = v->g;
    u32 last_leaf = NONE, last_line = 0;
    f64 flash = v->flash_ref != NONE ? (v->now - v->flash_t0) / FLASH_SECONDS : 2;
    for (u32 k = 0; k < v->use_count; k++) {
        if (!use_on(v, k))
            continue;
        Ref *r = use_ref(v, k);
        UseGeo u;
        if (!use_geo(v, r, &u))
            continue;
        b32 in = use_in(v, k);
        Color c = in ? v->pal.in : v->pal.out;
        TextGeo *t = &u.t;
        f32 size = t->cell / g->mono_advance(g->ctx);
        b32 again = u.leaf == last_leaf && r->line == last_line;
        last_leaf = u.leaf;
        last_line = r->line;
        f32 bx = u.colx - 0.5f * t->cell, bw = (t->colw + 1) * t->cell;
        if (in && !again) {
            if (u.real)
                g->rect(g->ctx, bx, u.ly, bw, t->lh, leaf_color(v, N(v, u.leaf)->kind));
            g->rect(g->ctx, bx, u.ly, bw, t->lh, Fade(c, 0.10f));
            g->rect(g->ctx, u.colx - 1.6f * t->cell, u.ly, Max(2, 0.55f * t->cell), t->lh, c);
            if (u.real)
                draw_code_line(v, u.ft, r->line - 1, u.from, u.colx, u.ly, t, size);
        }
        /* the one just gone to: a frame that fades */
        if (v->ref_order[v->uses[k]] == v->flash_ref && flash < 1) {
            f32 a = (f32)(1 - flash);
            Gfx_Frame(g, bx - 2, u.ly - 2, bw + 4, t->lh + 4, U(v, 2.5f), Fade(v->pal.sel, a));
            g->rect(g->ctx, bx, u.ly, bw, t->lh, Fade(c, 0.22f * a));
        }
        if (!u.named)
            continue;
        f32 x = u.colx + u.col * t->cell, w = name_cols(r->name) * t->cell;
        if (u.real) {
            Gfx_Round(g, x - 0.2f * t->cell, u.ly + t->lh * 0.08f, w + 0.4f * t->cell, t->lh * 0.84f, t->lh * 0.2f,
                      Fade(c, 0.22f));
            g->text(g->ctx, Font_Mono, size, x, u.ly + t->lh * 0.74f, r->name, c, t->cell);
            if (r->guess)
                guess_dots(v, x, u.ly + t->lh * 0.86f, w, t->cell, c);
        } else {
            g->rect(g->ctx, x, u.ly + t->lh * 0.22f, w, Max(t->lh * 0.56f, 1), c);
        }
    }
}

/* ---- the far ends that are out of the window: arrows on its edge ---- */

internal void arrow_add(View *v, f32 tx, f32 ty, u32 node, b32 out) {
    f32 cx = v->W / 2, cy = v->H / 2, dx = tx - cx, dy = ty - cy, m = U(v, 34);
    f32 t = Min((v->W / 2 - m) / (fabsf(dx) + 1e-6f), (v->H / 2 - m) / (fabsf(dy) + 1e-6f));
    f32 x = cx + dx * t, y = Min(cy + dy * t, v->H - U(v, 52)); /* above the line of status at the bottom */
    /* near ones of the same side become one, with a count */
    for (u32 i = 0; i < v->arrow_count; i++) {
        if (v->arrow[i].out != out)
            continue;
        f32 ex = v->arrow[i].x - x, ey = v->arrow[i].y - y;
        if (ex * ex + ey * ey < U(v, 60) * U(v, 60)) {
            v->arrow[i].count++;
            return;
        }
    }
    if (v->arrow_count == ArrayCount(v->arrow) || v->tilt > 0)
        return; /* tilted: what is off the window is not where a flat arrow would say */
    f32 len = sqrtf(dx * dx + dy * dy) + 1e-6f;
    v->arrow[v->arrow_count++] = (Arrow){ x, y, dx / len, dy / len, node, 1, (u8)out };
}

internal void draw_arrows(View *v) {
    Gfx *g = v->g;
    for (u32 i = 0; i < v->arrow_count; i++) {
        Arrow *a = &v->arrow[i];
        Color c = a->out ? v->pal.out : v->pal.in;
        f32 px = -a->dy, py = a->dx, tip = U(v, 9), back = U(v, 3), wing = U(v, 7);
        f32 hx = a->x + a->dx * U(v, 14), hy = a->y + a->dy * U(v, 14);
        /* its name, inward of the arrow; how many more lie that way */
        char text[160];
        String8 name = display_name(v, a->node);
        int len = snprintf(text, sizeof(text), a->count > 1 ? "%.*s  +%u" : "%.*s", (int)text_cut(name, 40),
                           (char *)name.str, a->count - 1);
        f32 fs = U(v, 11.5f), w = g->text_width(g->ctx, Font_Bold, fs, Str8(text, len)) + fs * 0.9f, h = fs * 1.5f;
        f32 lx = Clamp(U(v, 4), a->x - w / 2 - a->dx * (w / 2), v->W - w - U(v, 4));
        f32 ly = Clamp(U(v, 4), a->y - h / 2 - a->dy * U(v, 14), v->H - h - U(v, 4));
        /* not over a panel or another arrow's name: along the edge, away from it, or not at all */
        b32 side = fabsf(a->dx) * v->H > fabsf(a->dy) * v->W; /* on the left or right edge */
        f32 x0 = lx, y0 = ly;
        b32 clear = b_false;
        for (u32 tries = 0; tries < 24 && !clear; tries++) {
            f32 shift = (f32)((tries + 1) / 2) * U(v, 30) * (tries % 2 ? 1 : -1);
            lx = side ? x0 : Clamp(U(v, 4), x0 + shift, v->W - w - U(v, 4));
            ly = side ? Clamp(U(v, 4), y0 + shift, v->H - h - U(v, 4)) : y0;
            clear = b_true;
            for (u32 q = 0; q < v->hot_count && clear; q++) {
                Hot *o = &v->hot[q];
                if (lx < o->x + o->w + U(v, 20) && lx + w + U(v, 20) > o->x && ly < o->y + o->h && ly + h > o->y)
                    clear = b_false;
            }
        }
        if (!clear)
            continue;
        hx += lx - x0;
        hy += ly - y0;
        Gfx_Line(g, hx + a->dx * tip, hy + a->dy * tip, hx - a->dx * back + px * wing, hy - a->dy * back + py * wing,
                 U(v, 3), c);
        Gfx_Line(g, hx + a->dx * tip, hy + a->dy * tip, hx - a->dx * back - px * wing, hy - a->dy * back - py * wing,
                 U(v, 3), c);

        b32 over = mouse_in(v, lx, ly, w, h);
        Gfx_Round(g, lx, ly, w, h, fs * 0.4f, Fade(over ? v->pal.sel : v->pal.panel, over ? 0.25f : 0.92f));
        g->text(g->ctx, Font_Bold, fs, lx + fs * 0.45f, ly + h / 2 + fs * 0.35f, Str8(text, len), c, 0);
        hot_add(v, lx, ly, w, h, Hot_Arrow, i);
    }
}

/* a click on an arrow: to the place it points at; one that uses the selection, to the line that does */
internal void trail_take(View *v, u32 to);

internal void arrow_take(View *v, u32 i) {
    if (i >= v->arrow_count)
        return;
    trail_take(v, v->arrow[i].node); /* a step, as a click on its line would be */
}

/* what one side of the selection's links leads to, each place on the screen once, the strongest first */
internal Rel *links_gather(View *v, Arena *arena, Rel const *list, u32 count, u32 *found) {
    v->touched_count = 0;
    for (u32 i = 0; i < count; i++) {
        if (!v->type_on[list[i].type])
            continue;
        u32 r = rep(v, list[i].node);
        if (inside(v, v->sel.at, r))
            continue; /* it contains the selection */
        if (!v->acc[r])
            v->touched[v->touched_count++] = r;
        v->acc[r] += list[i].count;
        if (!list[i].far)
            v->acc_near[r] = 1;
    }
    Rel *reps = PushArrayNoZero(arena, Rel, v->touched_count + 1);
    for (u32 i = 0; i < v->touched_count; i++) {
        reps[i].node = v->touched[i];
        reps[i].count = v->acc[v->touched[i]];
        reps[i].far = !v->acc_near[v->touched[i]];
        v->acc[v->touched[i]] = 0;
        v->acc_near[v->touched[i]] = 0;
    }
    if (v->touched_count > 1)
        Sort(reps, v->touched_count, sizeof(Rel), cmp_rel, 0);
    *found = v->touched_count;
    return reps;
}

internal void draw_links(View *v, Rel *list, u32 count, Color color, f32 bend, b32 to_uses) {
    Gfx *g = v->g;
    f64 s = v->s;
    Box64 sb = cur_box(v, v->sel.at);
    f32 fx = (f32)((sb.x + sb.w / 2) * s + v->ox), fy = (f32)((sb.y + sb.h / 2) * s + v->oy);
    ArenaTemp scratch = ScratchGet(0, 0);
    u32 places;
    Rel *reps = links_gather(v, scratch.arena, list, count, &places);
    u32 tags = 0;
    for (u32 i = 0; i < places; i++) {
        u32 r = reps[i].node;
        Box64 rb = cur_box(v, r);
        f32 tx = (f32)((rb.x + rb.w / 2) * s + v->ox), ty = (f32)((rb.y + rb.h / 2) * s + v->oy);
        /* a use of the selection in sight: the line ends beside it */
        if (to_uses)
            spot_of(v, r, &tx, &ty);
        /* off the window: an arrow on its edge says where */
        b32 away = off_screen(v, r);
        if (away && i < MAX_STRONG)
            arrow_add(v, tx, ty, r, !to_uses);
        f32 dx = tx - fx, dy = ty - fy;
        /* start where the way to it leaves the selection, so its inside stays clear */
        f32 k = Min(1, Min((f32)(sb.w * s / 2) / (fabsf(dx) + 1e-6f), (f32)(sb.h * s / 2) / (fabsf(dy) + 1e-6f)));
        f32 ax = fx + dx * k, ay = fy + dy * k;
        f32 cx = (ax + tx) / 2 - (ty - ay) * bend, cy = (ay + ty) / 2 + (tx - ax) * bend;
        f32 seen[6] = { ax, ay, cx, cy, tx, ty }; /* where the line is seen: tilted, tilt_arc says */
        /* the strongest ties are drawn in full; past those, a faint line
         * each, so a place tied to a thousand others still shows where they
         * are without burying the map */
        if (i >= MAX_STRONG) {
            if (i < MAX_FAINT) {
                if (v->tilt > 0)
                    tilt_arc(v, ax, ay, stand_z(v, v->sel.at), cx, cy, tx, ty, stand_z(v, r), U(v, 1),
                             reps[i].far ? U(v, 4) : 0, Fade(color, 0.16f), seen);
                else if (reps[i].far)
                    Gfx_CurveDashed(g, ax, ay, cx, cy, tx, ty, U(v, 1), U(v, 4), Fade(color, 0.16f));
                else
                    Gfx_Curve(g, ax, ay, cx, cy, tx, ty, U(v, 1), Fade(color, 0.16f));
                /* faint, and still a line that leads somewhere */
                if (v->link_count < MAX_LINKS) {
                    Link *l = &v->links[v->link_count++];
                    l->ax = seen[0];
                    l->ay = seen[1];
                    l->cx = seen[2];
                    l->cy = seen[3];
                    l->bx = seen[4];
                    l->by = seen[5];
                    l->node = r;
                }
            }
            continue;
        }
        f32 za = stand_z(v, v->sel.at), zb = stand_z(v, r);
        v->tilt_z = zb; /* the frame and the dot on top of the block it reaches */
        if (reps[i].far) {
            /* reached only through something else: the same colour, dashed and lighter */
            if (v->tilt > 0)
                tilt_arc(v, ax, ay, za, cx, cy, tx, ty, zb, U(v, 2), U(v, 7), Fade(color, 0.6f), seen);
            else
                Gfx_CurveDashed(g, ax, ay, cx, cy, tx, ty, U(v, 2), U(v, 7), Fade(color, 0.6f));
            Gfx_Frame(g, (f32)(rb.x * s + v->ox), (f32)(rb.y * s + v->oy), (f32)(rb.w * s), (f32)(rb.h * s), U(v, 1),
                      Fade(color, 0.7f));
            Gfx_Disc(g, tx, ty, U(v, 2.5f), Fade(color, 0.8f));
        } else {
            f32 thick = Min(U(v, 6), U(v, 2) + 0.8f * log2f((f32)reps[i].count + 1));
            if (v->tilt > 0)
                tilt_arc(v, ax, ay, za, cx, cy, tx, ty, zb, thick, 0, Fade(color, 0.72f), seen);
            else
                Gfx_Curve(g, ax, ay, cx, cy, tx, ty, thick, Fade(color, 0.72f));
            Gfx_Frame(g, (f32)(rb.x * s + v->ox), (f32)(rb.y * s + v->oy), (f32)(rb.w * s), (f32)(rb.h * s), U(v, 2),
                      color);
            Gfx_Disc(g, tx, ty, U(v, 3.5f), color);
        }
        if (v->link_count < MAX_LINKS) {
            Link *l = &v->links[v->link_count++];
            l->ax = seen[0];
            l->ay = seen[1];
            l->cx = seen[2];
            l->cy = seen[3];
            l->bx = seen[4];
            l->by = seen[5];
            l->node = r;
        }
        /* a name tag, unless the place is big enough to be read as it is */
        b32 readable = N(v, r)->first_child == NONE && 2 * s >= TEXT_PX * v->window.ui;
        v->tilt_z = 0;
        /* tilted: upright over the block, where it is seen */
        f32 px = tx, py = ty;
        if (v->tilt > 0)
            tilt_project(v, tx, ty, zb, &px, &py);
        if (tags < 24 && !readable && N(v, r)->name.size && px > 0 && py > 0 && px < v->W && py < v->H) {
            void (*was)(void *, f32 *, f32 *) = g->project;
            g->project = 0;
            pill(v, Font_Bold, U(v, 11.5f), px, py - U(v, 16), N(v, r)->name, color);
            g->project = was;
            tags++;
        }
    }
    ScratchRelease(scratch);
}

/* How a step of a way goes. On another program's map every line is what its source says, and all are plain */
enum {
    Way_Plain, /* a call */
    Way_Named, /* only its name stands there: put into a table, given on, a type that is used */
    Way_Imported
};

internal u8 way_kind(View *v, Edge const *e) {
    if (!of_files(v) || e->type_id == Edge_Call)
        return Way_Plain;
    return e->type_id == Edge_Import ? Way_Imported : Way_Named;
}

/* The shortest chain from a to b along what is switched on (calls, uses,
 * and, if asked, imports), each step from a place, or from something
 * inside it, to the next. Its places are written to v->way; false if there
 * is none, or it has more than a way can hold: *too_long is then its steps,
 * unless a way asked for before was too long already. */
internal b32 find_way(View *v, u32 a, u32 b, b32 imports, u32 *too_long) {
    Index *ix = v->ix;
    u32 n = ix->node_count;
    ArenaTemp scratch = ScratchGet(0, 0);
    Arena *arena = scratch.arena;
    /* every edge under the place it leaves and under all that place is in */
    u32 *first = PushArray(arena, u32, n + 2);
    u8 *usable = PushArray(arena, u8, ix->edge_count + 1);
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        if (e->type_id == Edge_Cochange || e->src == NONE || e->dst == NONE)
            continue;
        if (!imports && (e->type_id == Edge_Import || e->type_id == Edge_Declare))
            continue;
        u32 type = 0;
        while (type < v->type_count && !Str8Match(v->types[type], e->type))
            type++;
        if (type == v->type_count || !v->type_on[type])
            continue;
        /* what everything uses leads everywhere; unless it is where the way is to end */
        if (v->hub[e->dst] && !v->show_hubs && !inside(v, e->dst, b))
            continue;
        usable[i] = 1;
        for (u32 at = e->src; at != NONE; at = N(v, at)->parent)
            first[at + 1]++;
    }
    for (u32 i = 0; i < n; i++)
        first[i + 1] += first[i];
    u32 *fill = PushArrayNoZero(arena, u32, n + 1);
    MemCopy(fill, first, sizeof(u32) * n);
    u32 *list = PushArrayNoZero(arena, u32, first[n] + 1);
    for (u32 i = 0; i < ix->edge_count; i++) {
        if (!usable[i])
            continue;
        for (u32 at = ix->edges[i].src; at != NONE; at = N(v, at)->parent)
            list[fill[at]++] = i;
    }
    u32 *prev = PushArrayNoZero(arena, u32, n + 1);
    u8 *seen = PushArray(arena, u8, n + 1);
    u32 *queue = PushArrayNoZero(arena, u32, n + 1);
    u32 head = 0, tail = 0, goal = NONE;
    queue[tail++] = a;
    seen[a] = 1;
    prev[a] = NONE;
    while (head < tail && goal == NONE) {
        u32 x = queue[head++];
        for (u32 k = first[x]; k < first[x + 1]; k++) {
            u32 d = ix->edges[list[k]].dst;
            if (seen[d] || inside(v, d, x) || inside(v, x, d))
                continue;
            seen[d] = 1;
            prev[d] = x;
            if (inside(v, d, b)) {
                goal = d;
                break;
            }
            queue[tail++] = d;
        }
    }
    b32 found = b_false;
    if (goal != NONE) {
        u32 len = 0;
        for (u32 at = goal; at != NONE; at = prev[at])
            len++;
        if (len <= ArrayCount(v->way)) {
            v->way_count = len;
            for (u32 at = goal; at != NONE; at = prev[at]) {
                hold(v, &v->way[--len], at);
                /* (called and named as well: it is a call) */
                u32 from = prev[at];
                v->way_by[len] = from == NONE ? Way_Plain : Way_Imported;
                for (u32 k = from == NONE ? 0 : first[from]; from != NONE && k < first[from + 1]; k++)
                    if (ix->edges[list[k]].dst == at)
                        v->way_by[len] = Min(v->way_by[len], way_kind(v, &ix->edges[list[k]]));
            }
            found = b_true;
        } else if (!*too_long) {
            *too_long = len - 1;
        }
    }
    ScratchRelease(scratch);
    return found;
}

/* what stands between two places of a way */
internal char const *way_word(View *v, u32 i) {
    if (v->way_by[i] == Way_Plain)
        return "  \xe2\x86\x92  ";
    return v->way_by[i] == Way_Imported ? TRF("  imports  ") : TRF("  mentions  ");
}

/* w: from the first place picked to the second, or the other way round */
internal void show_way(View *v) {
    if (v->multi_count != 2) {
        View_Toast(v, TR("Shift+click a second place, then w"), v->now);
        return;
    }
    u32 a = v->multi[0].at, b = v->multi[1].at;
    if (inside(v, a, b) || inside(v, b, a)) {
        View_Toast(v, TR("one is inside the other"), v->now);
        return;
    }
    v->way_count = 0;
    /* who calls and uses whom says more than who includes whom: imports
     * are walked only when there is no way without them */
    u32 too_long = 0;
    if (!find_way(v, a, b, b_false, &too_long) && !find_way(v, b, a, b_false, &too_long) &&
        !find_way(v, a, b, b_true, &too_long) && !find_way(v, b, a, b_true, &too_long)) {
        char why[200];
        int n = snprintf(why, sizeof(why), TRF("the path between them has %u steps: too long to show (%u at most)"),
                         too_long, (u32)ArrayCount(v->way) - 1);
        View_Toast(v,
                   too_long ? Str8(why, Min(n, (int)sizeof(why) - 1))
                   : of_files(v) && Idx_Unclear(v->ix, NONE)
                       ? TR("no path found (a name with several definitions isn't followed)")
                       : TR("no path between them"),
                   v->now);
        return;
    }
    /* all of it on screen */
    f64 x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (u32 i = 0; i < v->way_count; i++) {
        Box64 bx = v->box[v->way[i].at];
        x0 = Min(x0, bx.x);
        y0 = Min(y0, bx.y);
        x1 = Max(x1, bx.x + bx.w);
        y1 = Max(y1, bx.y + bx.h);
    }
    Box64 all = { x0, y0, x1 - x0, y1 - y0 };
    Camera was = camera_goal(v);
    fly_to_box(v, all, reading_scale(v)); /* (beside the cards: a place under one of them isn't seen) */
    history_viewed(v, was);
    /* steps that are no call are said to be none: nothing need ever run along them */
    u32 steps = v->way_count - 1, no_calls = 0;
    for (u32 i = 1; i < v->way_count; i++)
        no_calls += v->way_by[i] != Way_Plain;
    char msg[sizeof(v->toast)];
    int head = no_calls ? snprintf(msg, sizeof(msg), TRF("steps: %u, without a call: %u  \xc2\xb7  "), steps, no_calls)
                        : snprintf(msg, sizeof(msg), steps == 1 ? TRF("%u step:  ") : TRF("%u steps:  "), steps);
    /* every place by its name; of more than there is room for, those in the middle are left out */
    f32 room = v->W - U(v, 60);
    for (u32 named = v->way_count; named >= 2; named--) {
        int len = head;
        for (u32 i = 0; i < v->way_count && len < (int)sizeof(msg); i++) {
            if (i >= (named + 1) / 2 && i < v->way_count - named / 2) {
                if (i == (named + 1) / 2)
                    len += snprintf(msg + len, sizeof(msg) - len, "  \xe2\x80\xa6");
                continue;
            }
            String8 name = display_name(v, v->way[i].at);
            len += snprintf(msg + len, sizeof(msg) - len, "%s%.*s", i ? way_word(v, i) : "", (int)text_cut(name, 28),
                            (char *)name.str);
        }
        String8 said = Str8(msg, Min(len, (int)sizeof(msg) - 1));
        if (named > 2 && (len >= (int)sizeof(msg) || v->g->text_width(v->g->ctx, Font_Sans, U(v, 13), said) > room))
            continue;
        View_Toast(v, said, v->now);
        break;
    }
}

/* a name written over the way: from x0 to x1, and the middle of its line */
typedef struct {
    f64 x0, x1, y;
} WayTag;

/* Where a name can stand so that it lies over none of those there are: at y, or as far above it as it has to. A little more
 * than `high` above another, not just as much: rounded, that can come out under it, and the name was put above the same one
 * for ever */
internal f64 way_tag_y(WayTag const *tag, u32 tags, f64 x0, f64 x1, f64 y, f64 high) {
    for (u32 q = 0; q < tags;) {
        b32 covers = x0 < tag[q].x1 && x1 > tag[q].x0 && fabs(y - tag[q].y) < high;
        f64 above = tag[q].y - (high + 0.5);
        if (covers && above < y) {
            y = above;
            q = 0; /* (and there it may lie over one that was passed) */
        } else {
            q++;
        }
    }
    return y;
}

internal void draw_way(View *v) {
    Gfx *g = v->g;
    f64 s = v->s;
    g->rect(g->ctx, 0, 0, v->W, v->H, v->pal.veil);
    f32 px = 0, py = 0;
    for (u32 i = 0; i < v->way_count; i++) {
        u32 r = rep(v, v->way[i].at);
        Box64 b = cur_box(v, r);
        f32 x = (f32)(b.x * s + v->ox), y = (f32)(b.y * s + v->oy), w = (f32)(b.w * s), h = (f32)(b.h * s);
        f32 cx = x + w / 2, cy = y + h / 2;
        if (i) {
            /* from the edge of the one before to the edge of this one */
            f32 dx = cx - px, dy = cy - py;
            f32 mx = (px + cx) / 2 - dy * 0.10f, my = (py + cy) / 2 + dx * 0.10f;
            if (v->way_by[i] == Way_Plain)
                Gfx_Curve(g, px, py, mx, my, cx, cy, U(v, 3), Fade(v->pal.out, 0.85f));
            else
                Gfx_CurveDashed(g, px, py, mx, my, cx, cy, U(v, 2), U(v, 7), Fade(v->pal.out, 0.7f));
            Gfx_Disc(g, cx, cy, U(v, 4.5f), v->pal.out);
        }
        b32 end = r == rep(v, v->way[0].at) || r == rep(v, v->way[v->way_count - 1].at);
        Gfx_Frame(g, x - 1, y - 1, w + 2, h + 2, U(v, 2.5f), end ? v->pal.sel : v->pal.out);
        px = cx;
        py = cy;
    }
    /* names over the lines, numbered in the order of the way; steps that
     * fall in one box on screen (it is closed) share one tag. One that would
     * lie over another goes above it */
    WayTag tag[ArrayCount(v->way)];
    u32 tags = 0;
    f32 high = U(v, 19);
    f64 left, right;
    free_span(v, b_true, v->W, &left, &right);
    for (u32 i = 0; i < v->way_count;) {
        u32 r = rep(v, v->way[i].at);
        Box64 b = cur_box(v, r);
        f32 cx = (f32)((b.x + b.w / 2) * s + v->ox);
        char text[200];
        int len = snprintf(text, sizeof(text), "%u%s", i + 1, i && v->way_by[i] != Way_Plain ? way_word(v, i) : "  ");
        u32 k = i;
        for (; k < v->way_count && rep(v, v->way[k].at) == r; k++) {
            String8 name = display_name(v, v->way[k].at);
            if (len < (int)sizeof(text) - 50)
                len += snprintf(text + len, sizeof(text) - len, "%s%.*s", k > i ? way_word(v, k) : "",
                                (int)text_cut(name, 40), (char *)name.str);
        }
        b32 end = i == 0 || k == v->way_count;
        /* (all of it between the cards, if it fits: a word on a step is in it) */
        f32 half = g->text_width(g->ctx, Font_Bold, U(v, 12), Str8(text, len)) / 2 + U(v, 10);
        f32 lo = cx > left ? (f32)left : 0, hi = cx < v->W - right ? (f32)(v->W - right) : v->W;
        if (cx > 0 && cx < v->W && half * 2 < hi - lo)
            cx = Clamp(lo + half, cx, hi - half);
        f64 cy = way_tag_y(tag, tags, cx - half, cx + half, b.y * s + v->oy - U(v, 12), high);
        tag[tags++] = (WayTag){ cx - half, cx + half, cy };
        pill(v, Font_Bold, U(v, 12), cx, (f32)cy, Str8(text, len), end ? v->pal.sel : v->pal.out);
        i = k;
    }
}

internal void draw_focus(View *v) {
    v->arrow_count = 0;
    if (v->way_count > 1) {
        v->link_count = 0;
        draw_way(v);
        return;
    }
    Gfx *g = v->g;
    Box64 b = cur_box(v, v->sel.at);
    f32 x = (f32)(b.x * v->s + v->ox), y = (f32)(b.y * v->s + v->oy), w = (f32)(b.w * v->s), h = (f32)(b.h * v->s);
    /* veil everything but the selection */
    /* on whole pixels, or the four pieces show seams between them */
    /* (tilted: over all that is in sight, at the height of the selection's top) */
    f32 L = v->vx0, T = v->vy0, R = v->vx1, B = v->vy1;
    v->tilt_z = stand_z(v, v->sel.at);
    f32 x0 = floorf(Clamp(L, x, R)), x1 = floorf(Clamp(L, x + w, R)), y0 = floorf(Clamp(T, y, B)),
        y1 = floorf(Clamp(T, y + h, B));
    g->rect(g->ctx, L, T, R - L, y0 - T, v->pal.veil);
    g->rect(g->ctx, L, y1, R - L, B - y1, v->pal.veil);
    g->rect(g->ctx, L, y0, x0 - L, y1 - y0, v->pal.veil);
    g->rect(g->ctx, x1, y0, R - x1, y1 - y0, v->pal.veil);
    v->tilt_z = 0;
    v->link_count = 0;
    /* a layer's lines have the layer's colour, and no direction */
    b32 layered = layer_lines_type(v) != NONE;
    collect_spots(v);
    /* the lines that use it, marked in their code, under the lines to them: those stay whole */
    /* (not with the trail alone: then only the links taken are drawn, by draw_trail) */
    if (!trail_alone(v)) {
        draw_uses(v);
        draw_links(v, v->in, v->in_count, v->pal.in, 0.12f, b_true);
        draw_links(v, v->out, v->out_count, layered ? v->pal.mark : v->pal.out, -0.12f, b_false);
    }
    /* the line under the pointer says it can be clicked: it leads to its other end */
    if (!v->down && !mouse_covered(v)) {
        Link *l = link_at(v, v->mx, v->my);
        if (l) {
            /* (its points are where it is seen already: not tilted again) */
            void (*was)(void *, f32 *, f32 *) = g->project;
            g->project = 0;
            Gfx_Curve(g, l->ax, l->ay, l->cx, l->cy, l->bx, l->by, U(v, 6), Fade(v->pal.sel, 0.55f));
            Gfx_Disc(g, l->bx, l->by, U(v, 6), v->pal.sel);
            g->project = was;
        }
    }
    v->tilt_z = stand_z(v, v->sel.at);
    Gfx_Frame(g, x - 1, y - 1, w + 2, h + 2, U(v, 2.5f), v->pal.sel);
    v->tilt_z = 0;
    /* the others picked with it */
    for (u32 i = 0; i < v->multi_count; i++) {
        if (v->multi[i].at == v->sel.at)
            continue;
        Box64 mb = cur_box(v, v->multi[i].at);
        Gfx_Frame(g, (f32)(mb.x * v->s + v->ox) - 1, (f32)(mb.y * v->s + v->oy) - 1, (f32)(mb.w * v->s) + 2,
                  (f32)(mb.h * v->s) + 2, U(v, 2), v->pal.sel);
    }
}
