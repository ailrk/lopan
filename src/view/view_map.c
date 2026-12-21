/*
 * Drawing the map: boxes, names, text, at every zoom.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- drawing: the map ---- */

internal f32 text_fit(View *v, FontId font, f32 size, String8 s, f32 room, String8 *out, u8 *buf, usize buf_size) {
    /* the text, cut with an ellipsis if it is wider than `room` */
    Gfx *g = v->g;
    f32 w = g->text_width(g->ctx, font, size, s);
    *out = s;
    if (w <= room) return w;
    usize n = Min(s.size, buf_size - 4);
    while (n > 1) {
        n--;
        while (n > 1 && (s.str[n] & 0xc0) == 0x80) n--;
        MemCopy(buf, s.str, n);
        buf[n] = 0xe2; buf[n+1] = 0x80; buf[n+2] = 0xa6;
        *out = Str8(buf, n + 3);
        w = g->text_width(g->ctx, font, size, *out);
        if (w <= room) return w;
    }
    *out = Str8(0, 0);
    return 0;
}

internal String8 chain_name(View *v, u32 i, u8 *buf, usize size);

internal void draw_name(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, f32 alpha, b32 with_label) {
    Gfx *g = v->g;
    /* a directory reached through directories that hold nothing else is named with the way to it */
    u8 chain[512];
    String8 name = v->cls[i] == 0 ? chain_name(v, i, chain, sizeof(chain)) : display_name(v, i);
    /* the part of the box that is on screen */
    f32 x0 = Max(x, 0), y0 = Max(y, 0), x1 = Min(x + w, v->W), y1 = Min(y + h, v->H);
    f32 vw = x1 - x0, vh = y1 - y0;
    if (vw < U(v, 24) || vh < U(v, 12)) return;
    f32 fs = Min(vh * 0.3f, U(v, 44));
    f32 tw = g->text_width(g->ctx, Font_Bold, fs, name);
    if (tw > vw * 0.88f) { fs *= vw * 0.88f / tw; }
    u8 cut_buf[300];
    if (fs < U(v, 8.5f)) {
        /* too long to fit at a readable size: its beginning, on a box wide
         * enough for that to say something */
        if (vw < U(v, 54) || vh < U(v, 14) || alpha < 1) return;
        fs = U(v, 9.5f);
        String8 shown;
        text_fit(v, Font_Bold, fs, name, vw * 0.9f, &shown, cut_buf, sizeof(cut_buf));
        if (shown.size < 5) return;
        name = shown;
    }
    fs = floorf(fs);
    tw = g->text_width(g->ctx, Font_Bold, fs, name);
    String8 label = with_label ? N(v, i)->label : Str8(0, 0);
    f32 fs2 = Clamp(U(v, 10.5f), fs * 0.46f, U(v, 15));
    b32 sub = label.size && vh > fs + fs2 * 3 && vw > U(v, 110);
    f32 cx = x0 + vw / 2, cy = y0 + vh / 2 - (sub ? fs2 * 0.9f : 0);
    g->text(g->ctx, Font_Bold, fs, cx - tw / 2, cy + fs * 0.35f, name, Fade(v->pal.ink, alpha), 0);
    if (sub) {
        /* up to three lines of the label, wrapped at words */
        f32 room = vw * 0.84f, ly = cy + fs * 0.75f + fs2;
        u32 max_lines = (u32)Min(3, (vh / 2 - fs) / (fs2 * 1.3f));
        String8 rest = label;
        for (u32 line = 0; line < max_lines && rest.size; line++) {
            usize cut = 0, best = 0;
            while (cut < rest.size) {
                usize next = cut;
                while (next < rest.size && rest.str[next] != ' ') next++;
                if (g->text_width(g->ctx, Font_Sans, fs2, Str8Prefix(rest, next)) > room && best) break;
                best = next;
                cut = next + 1;
            }
            String8 part = Str8Prefix(rest, best ? best : rest.size);
            u8 buf[512]; String8 shown;
            b32 last = line + 1 == max_lines && best < rest.size;
            f32 pw = text_fit(v, Font_Sans, fs2, part, last ? room * 0.9f : room * 1.2f, &shown, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, fs2, cx - pw / 2, ly, shown, Fade(v->pal.dim, alpha), 0);
            ly += fs2 * 1.3f;
            rest = Str8Skip(rest, Min(rest.size, best + 1));
        }
    }
}

/* a directory whose only child is a directory is not named on its own:
 * the child is named with the whole way down to it (server/NoodleOS/Server) */
internal b32 chain_link(View *v, u32 i) {
    Node *n = N(v, i);
    return v->cls[i] == 0 && n->child_count == 1 && v->cls[n->first_child] == 0 && n->parent != NONE;
}

internal String8 chain_name(View *v, u32 i, u8 *buf, usize size) {
    u32 path[16], depth = 0;
    for (u32 a = i; depth < ArrayCount(path); a = N(v, a)->parent) {
        path[depth++] = a;
        u32 up = N(v, a)->parent;
        if (up == NONE || !chain_link(v, up)) break;
    }
    if (depth == 1) return display_name(v, i);
    usize len = 0;
    for (u32 k = depth; k-- > 0;) {
        String8 name = N(v, path[k])->name;
        if (len + name.size + 1 >= size) break;
        MemCopy(buf + len, name.str, name.size);
        len += name.size;
        if (k) buf[len++] = '/';
    }
    return Str8(buf, len);
}

/* the name of an open container, in its title strip. While the strip is
 * too low for it the name is drawn anyway, small, on a backing: a region
 * you can see into should never be nameless. */
internal void draw_head(View *v, u32 i, f32 x, f32 y, f32 w, f32 hh) {
    Gfx *g = v->g;
    if (chain_link(v, i)) return;
    b32 cramped = hh < U(v, 15);
    f32 fs = floorf(Clamp(U(v, 10.5f), hh * 0.6f, U(v, 17)));
    f32 tx = Max(x, 0) + Max(U(v, 6), fs * 0.6f);
    f32 room = Min(x + w, v->W) - tx - U(v, 8);
    if (room < U(v, 30) || y + Max(hh, fs * 1.4f) < 0) return;
    u8 buf[512], name_buf[512]; String8 shown;
    f32 used = text_fit(v, Font_Bold, fs, chain_name(v, i, name_buf, sizeof(name_buf)), room, &shown, buf, sizeof(buf));
    if (!shown.size) return;
    f32 base = y + hh * 0.56f + fs * 0.35f;
    if (cramped) {
        base = y + fs * 1.15f;
        Color back = v->cls[i] == 0 ? v->pal.dir[N(v, i)->depth % 3] : v->pal.file;
        g->rect(g->ctx, tx - fs * 0.3f, y + 1, used + fs * 0.6f, fs * 1.5f, Fade(back, 0.86f));
    }
    g->text(g->ctx, Font_Bold, fs, tx, base, shown, cramped ? v->pal.dim : v->pal.ink, 0);
    String8 label = N(v, i)->label;
    if (!cramped && label.size && room - used > U(v, 60)) {
        text_fit(v, Font_Sans, fs * 0.86f, label, room - used - fs * 0.8f, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs * 0.86f, tx + used + fs * 0.8f, base, shown, v->pal.dim, 0);
    }
}

/* A name matched by guess (others in the project have it too): a row of
 * faint dots under it, the only sign. */
internal void guess_dots(View *v, f32 x, f32 base, f32 w, f32 cell, Color c) {
    Gfx *g = v->g;
    f32 d = Max(1, cell * 0.16f), step = Max(d * 2.5f, cell * 0.5f);
    for (f32 at = x + step * 0.25f; at + d <= x + w; at += step) g->rect(g->ctx, at, base, d, d, Fade(c, 0.55f));
}

internal b32 comment_line(String8 line) {
    String8 t = Str8Trim(line);
    if (t.size >= 2) {
        u8 a = t.str[0], b = t.str[1];
        if ((a == '/' && (b == '/' || b == '*')) || (a == '*' && (b == ' ' || b == '/')) || (a == '-' && b == '-') || (a == '{' && b == '-')) return b_true;
    }
    return t.size == 1 && t.str[0] == '*';
}

/* where on screen a text leaf puts its lines */
typedef struct { f32 x, top, lh, cell; u32 rows, ncol, colw, total; } TextGeo;

internal TextGeo text_geo(View *v, u32 i, Box64 b) {
    Node *n = N(v, i);
    TextGeo t;
    t.cell = (f32)v->s; t.lh = (f32)(2 * v->s);
    t.x = (f32)(b.x * v->s + v->ox); t.top = (f32)(b.y * v->s + v->oy) + t.cell;
    t.ncol = n->ncol; t.colw = n->colw;
    t.total = n->line1 - n->line0 + 1;
    t.rows = t.ncol ? (t.total + t.ncol - 1) / t.ncol : 0;
    return t;
}

/* one line of code, cut to its column, in the colours its frontend gave */
internal void draw_code_line(View *v, FileText *ft, u32 li, f32 cx, f32 ly, TextGeo *tg, f32 size) {
    Gfx *g = v->g;
    TextGeo t = *tg;
    String8 line = file_line(ft, li);
    /* cut to the column: by characters, tabs counted as they are drawn */
    usize cut = 0; u32 col = 0;
    while (cut < line.size && col < t.colw) {
        u8 ch = line.str[cut];
        if (ch == '\t') col = (col / 4 + 1) * 4; else if ((ch & 0xc0) != 0x80) col++;
        cut++;
    }
    while (cut < line.size && (line.str[cut] & 0xc0) == 0x80) cut++;
    String8 shown = Str8Prefix(line, cut);
    f32 base = ly + t.lh * 0.74f;
    /* the colours a frontend gave for this line, if any */
    u32 p0 = 0, p1 = 0;
    if (ft->paint_count) {
        u32 lo = 0, hi = ft->paint_count;
        while (lo < hi) { u32 mid = lo + (hi - lo) / 2; if (ft->paints[mid].line < li + 1) lo = mid + 1; else hi = mid; }
        p0 = p1 = lo;
        while (p1 < ft->paint_count && ft->paints[p1].line == li + 1) p1++;
    }
    /* a tab after the indentation would land differently in a piece drawn on its own */
    b32 plain = p0 == p1;
    for (usize k = 0, lead = 1; k < shown.size && !plain; k++) {
        if (shown.str[k] != '\t' && shown.str[k] != ' ') lead = 0;
        else if (shown.str[k] == '\t' && !lead) plain = b_true;
    }
    if (plain) {
        Color ink = !ft->paint_count && comment_line(line) ? v->pal.comment : v->pal.code;
        g->text(g->ctx, Font_Mono, size, cx, base, shown, ink, t.cell);
    } else {
        /* piece by piece: plain text up to a span, the span in its colour, and on */
        usize at = 0; u32 dcol = 0;
        for (u32 q = p0; q <= p1 && at < shown.size; q++) {
            usize s0 = q < p1 ? Min((usize)ft->paints[q].col - 1, shown.size) : shown.size;
            usize s1 = q < p1 ? Min(s0 + ft->paints[q].len, shown.size) : shown.size;
            if (s0 < at) { if (s1 <= at) continue; s0 = at; }      /* inside the one before */
            for (u32 piece = 0; piece < 2; piece++) {
                usize a0 = piece ? s0 : at, a1 = piece ? s1 : s0;
                if (a1 <= a0) continue;
                String8 part = Str8Substr(shown, a0, a1);
                Color ink = piece ? v->pal.paint[ft->paints[q].cls] : v->pal.code;
                /* leading tabs are in the first piece, which starts at column 0 */
                g->text(g->ctx, Font_Mono, size, cx + dcol * t.cell, base, part, ink, t.cell);
                for (usize k = a0; k < a1; k++) {
                    u8 ch = shown.str[k];
                    if (ch == '\t') dcol = (dcol / 4 + 1) * 4; else if ((ch & 0xc0) != 0x80) dcol++;
                }
            }
            at = s1;
        }
    }
}

internal void draw_text(View *v, u32 i, Box64 b) {
    Gfx *g = v->g;
    Node *n = N(v, i);
    FileText *ft = file_text(v, v->file_of[i]);
    if (!ft || !n->ncol || !n->line1) return;
    TextGeo t = text_geo(v, i, b);
    b32 real = t.lh >= TEXT_PX * v->ui;
    f32 size = t.cell / g->mono_advance(g->ctx);
    i32 r0 = (i32)floorf(-t.top / t.lh), r1 = (i32)ceilf((v->H - t.top) / t.lh);
    if (r0 < 0) r0 = 0;
    if (r1 > (i32)t.rows) r1 = (i32)t.rows;
    u32 file = v->file_of[i];
    for (u32 c = 0; c < t.ncol; c++) {
        f32 cx = t.x + (2 + c * (t.colw + 4)) * t.cell;
        if (cx > v->W || cx + t.colw * t.cell < 0) continue;
        for (i32 r = r0; r < r1; r++) {
            u32 li = n->line0 - 1 + c * t.rows + (u32)r;
            if (li > n->line1 - 1 || li >= ft->lines) break;
            f32 ly = t.top + r * t.lh;
            /* what differs from the last commit: new or changed lines tinted with a
             * bar beside them; where lines were taken out, a thin mark under the line before */
            for (u32 h = 0; h < ft->hunk_count; h++) {
                ProjHunk *hk = &ft->hunks[h];
                if (!hk->line0) continue;
                b32 lit = v->hover_diff == h && v->hover_diff_node == i;
                if (!hk->only_removed && li + 1 >= hk->line0 && li + 1 <= hk->line1) {
                    g->rect(g->ctx, cx - 0.5f * t.cell, ly, (t.colw + 1) * t.cell, t.lh, Fade(v->pal.added, lit ? 0.26f : 0.15f));
                    g->rect(g->ctx, cx - 1.1f * t.cell, ly, Max(2, 0.4f * t.cell), t.lh, Fade(v->pal.added, lit ? 1 : 0.85f));
                    if (hk->old.size && li + 1 == hk->line0)        /* it replaced something: a red tick at its top */
                        g->rect(g->ctx, cx - 1.1f * t.cell, ly, Max(2, 0.4f * t.cell), Max(1, t.lh * 0.25f), v->pal.removed);
                } else if (hk->only_removed && li + 1 == hk->line0) {
                    g->rect(g->ctx, cx - 1.4f * t.cell, ly + t.lh - Max(1, t.lh * 0.1f), (t.colw + 1.9f) * t.cell, Max(lit ? 2 : 1.5f, t.lh * 0.1f), Fade(v->pal.removed, lit ? 1 : 0.8f));
                    g->rect(g->ctx, cx - 1.4f * t.cell, ly + t.lh * 0.6f, Max(2, 0.4f * t.cell), t.lh * 0.8f, v->pal.removed);
                }
            }
            String8 line = file_line(ft, li);
            if (!line.size) continue;
            if (real) {
                draw_code_line(v, ft, li, cx, ly, &t, size);
            } else {
                u32 ind = 0, len = 0;
                for (usize k = 0; k < line.size; k++) {
                    u8 ch = line.str[k];
                    if (ch == '\t') len = (len / 4 + 1) * 4; else if ((ch & 0xc0) != 0x80) len++;
                    if (ind == (u32)k && (ch == ' ' || ch == '\t')) ind = ch == '\t' ? len : ind + 1;
                }
                /* `ind` counted bytes until the first non-blank; turn into columns */
                u32 lead = 0;
                for (usize k = 0; k < line.size && (line.str[k] == ' ' || line.str[k] == '\t'); k++)
                    lead = line.str[k] == '\t' ? (lead / 4 + 1) * 4 : lead + 1;
                if (len > t.colw) len = t.colw;
                if (len > lead) g->rect(g->ctx, cx + lead * t.cell, ly + t.lh * 0.28f, (len - lead) * t.cell, Max(t.lh * 0.44f, 0.7f), v->pal.greek);
            }
        }
    }
    /* names that lead somewhere, over the text in the link colour */
    if (real && file != NONE && v->ref_start[file] != NONE) {
        Index *ix = v->ix;
        u32 at = v->ref_start[file];
        /* first mention at or after the node's first line */
        u32 lo = at, hi = ix->ref_count;
        while (lo < hi) {
            u32 mid = lo + (hi - lo) / 2;
            Ref *r = &ix->refs[v->ref_order[mid]];
            if (v->file_of[r->src] == file && r->line < n->line0) lo = mid + 1; else hi = mid;
        }
        /* the thing named under the pointer: all its names in sight are lit */
        u32 lit = v->hover_ref != NONE ? ix->refs[v->hover_ref].dst : NONE;
        for (u32 k = lo; k < ix->ref_count; k++) {
            Ref *r = &ix->refs[v->ref_order[k]];
            if (v->file_of[r->src] != file || r->line > n->line1) break;
            b32 own = r->src == r->dst;                 /* the definition's own name */
            if (own && r->dst != lit) continue;
            u32 rel = r->line - n->line0, c = rel / t.rows, row = rel % t.rows;
            if ((i32)row < r0 || (i32)row >= r1) continue;
            String8 line = file_line(ft, r->line - 1);
            if (r->col < 1 || r->col - 1 + r->name.size > line.size) continue;
            u32 col = 0;
            for (usize q = 0; q + 1 < r->col; q++) {
                u8 ch = line.str[q];
                if (ch == '\t') col = (col / 4 + 1) * 4; else if ((ch & 0xc0) != 0x80) col++;
            }
            if (col + r->name.size > t.colw) continue;
            f32 x = t.x + (2 + c * (t.colw + 4) + col) * t.cell, ly = t.top + row * t.lh;
            b32 hot = v->hover_ref == v->ref_order[k];
            if (lit != NONE && r->dst == lit)
                Gfx_Round(g, x - 0.2f * t.cell, ly + t.lh * 0.08f, (r->name.size + 0.4f) * t.cell, t.lh * 0.84f, t.lh * 0.2f, Fade(v->pal.link, 0.18f));
            if (own) continue;
            g->text(g->ctx, Font_Mono, size, x, ly + t.lh * 0.74f, r->name, v->pal.link, t.cell);
            if (r->guess && !hot) guess_dots(v, x, ly + t.lh * 0.86f, r->name.size * t.cell, t.cell, v->pal.link);
            if (hot) g->rect(g->ctx, x, ly + t.lh * 0.86f, r->name.size * t.cell, Max(1, t.lh * 0.06f), v->pal.link);
        }
    }
}
