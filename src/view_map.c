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
    if (w <= room)
        return w;
    usize n = Min(s.size, buf_size - 4);
    while (n > 1) {
        n--;
        while (n > 1 && (s.str[n] & 0xc0) == 0x80)
            n--;
        MemCopy(buf, s.str, n);
        buf[n] = 0xe2;
        buf[n + 1] = 0x80;
        buf[n + 2] = 0xa6;
        *out = Str8(buf, n + 3);
        w = g->text_width(g->ctx, font, size, *out);
        if (w <= room)
            return w;
    }
    *out = Str8(0, 0);
    return 0;
}

internal String8 chain_name(View *v, u32 i, u8 *buf, usize size);

/* A name as a source writes it may go on after two spaces with what is less
 * than a name: `Node  x40,000  1.2 MB`. That is parted from it, and drawn as
 * the label is. Names of code are left whole */
internal String8 name_part(View *v, String8 whole, String8 *more) {
    *more = Str8(0, 0);
    usize at = !of_files(v) ? Str8FindSubstr(whole, Str8Lit("  ")) : STR8_NOT_FOUND;
    if (at == STR8_NOT_FOUND || !at)
        return whole;
    *more = Str8Trim(Str8Skip(whole, at));
    return Str8Prefix(whole, at);
}

/* On a layer's colour the dim of the plain map would hardly be seen: nearer to the ink there */
internal Color under_name_color(View *v) {
    return v->heat || v->kind_of ? Fade(v->pal.ink, 0.8f) : v->pal.dim;
}

/* a text under a box's name, dim, centred on cx, in lines no wider than `room`, `most` of them */
internal void draw_under_name(View *v, String8 rest, f32 cx, f32 y, f32 fs, f32 room, u32 most, f32 alpha) {
    Gfx *g = v->g;
    for (u32 line = 0; line < most && rest.size; line++) {
        usize cut = 0, best = 0;
        while (cut < rest.size) {
            usize next = cut;
            while (next < rest.size && rest.str[next] != ' ')
                next++;
            if (g->text_width(g->ctx, Font_Sans, fs, Str8Prefix(rest, next)) > room && best)
                break;
            best = next;
            cut = next + 1;
        }
        String8 part = Str8Prefix(rest, best ? best : rest.size);
        u8 buf[512];
        String8 shown;
        b32 last = line + 1 == most && best < rest.size;
        f32 pw = text_fit(v, Font_Sans, fs, part, last ? room * 0.9f : room * 1.2f, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs, cx - pw / 2, y, shown, Fade(under_name_color(v), alpha), 0);
        y += fs * 1.3f;
        rest = Str8Trim(Str8Skip(rest, Min(rest.size, best + 1)));
    }
}

internal void draw_name(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, f32 alpha, b32 with_label) {
    Gfx *g = v->g;
    /* a directory reached through directories that hold nothing else is named with the way to it */
    u8 chain[512];
    String8 more,
        name = name_part(v, v->cls[i] == 0 ? chain_name(v, i, chain, sizeof(chain)) : display_name(v, i), &more);
    /* the part of the box that is on screen */
    f32 x0 = Max(x, v->vx0), y0 = Max(y, v->vy0), x1 = Min(x + w, v->vx1), y1 = Min(y + h, v->vy1);
    f32 vw = x1 - x0, vh = y1 - y0;
    if (vw < U(v, 24) || vh < U(v, 12))
        return;
    f32 fs = Min(vh * 0.3f, U(v, 44));
    f32 tw = g->text_width(g->ctx, Font_Bold, fs, name);
    if (tw > vw * 0.88f) {
        fs *= vw * 0.88f / tw;
    }
    u8 cut_buf[300];
    if (fs < U(v, 8.5f)) {
        /* too long to fit at a readable size: its beginning, on a box wide
         * enough for that to say something */
        if (vw < U(v, 54) || vh < U(v, 14) || alpha < 1)
            return;
        fs = U(v, 9.5f);
        String8 shown;
        text_fit(v, Font_Bold, fs, name, vw * 0.9f, &shown, cut_buf, sizeof(cut_buf));
        /* a short name that is there whole says enough, once its numbers are parted from it */
        b32 whole = more.size && shown.size == name.size;
        if (shown.size < 5 && !whole)
            return;
        name = shown;
    }
    fs = floorf(fs);
    tw = g->text_width(g->ctx, Font_Bold, fs, name);
    String8 label = with_label ? N(v, i)->label : Str8(0, 0);
    f32 fs2 = Clamp(U(v, 10.5f), fs * 0.46f, U(v, 15));
    b32 sub = label.size && vh > fs + fs2 * 3 && vw > U(v, 110);
    /* what follows the name has one line, and goes first where there is not room for both */
    b32 add = more.size && vh > fs + fs2 * 1.9f && vw > U(v, 54);
    f32 under = add && sub ? 1.6f : add || sub ? 0.9f : 0;
    f32 cx = x0 + vw / 2, cy = y0 + vh / 2 - under * fs2;
    g->text(g->ctx, Font_Bold, fs, cx - tw / 2, cy + fs * 0.35f, name, Fade(v->pal.ink, alpha), 0);
    f32 room = vw * 0.84f, ly = cy + fs * 0.75f + fs2;
    u32 lines = (u32)Clamp(0.0f, (vh / 2 - fs) / (fs2 * 1.3f), 3.0f);
    if (add) {
        u8 buf[512];
        String8 shown;
        f32 pw = text_fit(v, Font_Sans, fs2, more, vw * 0.9f, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs2, cx - pw / 2, ly, shown, Fade(under_name_color(v), alpha), 0);
        ly += fs2 * 1.3f;
        /* the lines that end inside the box */
        f32 left = y1 - fs2 * 0.4f - ly;
        lines = left < 0 ? 0 : (u32)Min(2.0f, 1 + left / (fs2 * 1.3f));
    }
    if (sub)
        draw_under_name(v, label, cx, ly, fs2, room, lines, alpha);
}

/* a directory whose only child is a directory is not named on its own:
 * the child is named with the whole way down to it (server/Shop/Server) */
internal b32 chain_link(View *v, u32 i) {
    Node *n = N(v, i);
    return v->cls[i] == 0 && n->child_count == 1 && v->cls[n->first_child] == 0 && n->parent != NONE;
}

internal String8 chain_name(View *v, u32 i, u8 *buf, usize size) {
    u32 path[16], depth = 0;
    for (u32 a = i; depth < ArrayCount(path); a = N(v, a)->parent) {
        path[depth++] = a;
        u32 up = N(v, a)->parent;
        if (up == NONE || !chain_link(v, up))
            break;
    }
    if (depth == 1)
        return display_name(v, i);
    usize len = 0;
    for (u32 k = depth; k-- > 0;) {
        String8 more, name = N(v, path[k])->name;
        if (k) /* the way is told in names alone: what follows one is of that box, not of this */
            name = name_part(v, name, &more);
        if (len + name.size + 1 >= size)
            break;
        MemCopy(buf + len, name.str, name.size);
        len += name.size;
        if (k)
            buf[len++] = '/';
    }
    return Str8(buf, len);
}

/* ---- the names of open boxes ----
 *
 * An open box is named in its title strip. While the strip is too low for
 * the name (seen from far), the name is drawn anyway, small, on a backing
 * that hangs a little below the strip: a region you can see into should
 * never be nameless.
 *
 * Such a name can run into the name of a box inside it, when their corners
 * are close. So names are placed from the outermost box inwards: a box
 * knows the names of the boxes it is in (v->head_spot), and tries its own
 * at its top left corner, then further along its top edge, past the name
 * in its way. With no room left on its edge it goes without; closer, there
 * is room, and it appears. */

#define HEAD_MORE     0.86f /* what stands beside the name, in heights of the name's letters: its own ... */
#define HEAD_MORE_GAP 0.8f  /* ... and the space before it */

typedef struct {
    b32 shown;
    b32 cramped; /* the strip is too low: small, on a backing */
    f32 fs;
    f32 x, base;     /* where its text starts, and its baseline */
    f32 used, room;  /* the width of the text, and what it could have had */
    f32 top, tall;   /* of the place it takes (the strip, or the backing) */
    String8 text;    /* cut to fit */
    String8 more;    /* what follows the name (name_part) */
    f32 more_w;      /* of that, where the strip is too low and it fits beside the name whole; else 0 */
    u8 cut_buf[512]; /* what `text` may point into */
    u8 name_buf[512];
} HeadName;

/* the name of a box this one is in, that a name at (x, y, w, h) would run into */
internal HeadSpot *head_in_the_way(View *v, f32 x, f32 y, f32 w, f32 h) {
    for (u32 k = 0; k < v->head_spots; k++) {
        HeadSpot *spot = &v->head_spot[k];
        b32 apart = x >= spot->x + spot->w || x + w <= spot->x || y >= spot->y + spot->h || y + h <= spot->y;
        if (!apart)
            return spot;
    }
    return 0;
}

/* Where the name of open box i goes, if anywhere; then known to the boxes inside it. */
internal void head_place(View *v, u32 i, f32 x, f32 y, f32 w, f32 h, f32 hh, HeadName *name) {
    name->shown = b_false;
    if (chain_link(v, i))
        return;

    b32 cramped = hh < U(v, 15);
    f32 fs = floorf(Clamp(U(v, 10.5f), hh * 0.6f, U(v, 17)));
    f32 top = cramped ? y + 1 : y;
    f32 tall = cramped ? fs * 1.5f : hh;

    /* a box small on the screen doesn't try: its name would be most of it */
    b32 small = cramped && (h < fs * 3.5f || w < U(v, 60));
    b32 above_the_window = y + Max(hh, fs * 1.4f) < v->vy0;
    if (small || above_the_window)
        return;

    f32 pad = Max(U(v, 6), fs * 0.6f);
    f32 left = Max(x, v->vx0) + pad;
    f32 right = Min(x + w, v->vx1) - U(v, 8);
    String8 whole = name_part(v, chain_name(v, i, name->name_buf, sizeof(name->name_buf)), &name->more);

    /* at its corner, then past each name in its way */
    b32 found = b_false;
    for (u32 attempt = 0; attempt < 4 && !found; attempt++) {
        name->room = right - left;
        if (name->room < U(v, 30))
            return;
        name->used = text_fit(v, Font_Bold, fs, whole, name->room, &name->text, name->cut_buf, sizeof(name->cut_buf));
        if (!name->text.size)
            return;
        HeadSpot *other = head_in_the_way(v, left - fs * 0.3f, top, name->used + fs * 0.6f, tall);
        if (other)
            left = other->x + other->w + pad;
        else
            found = b_true;
    }
    if (!found)
        return;

    /* small, too, what follows the name stands beside it where there is room: it goes before the name does */
    name->more_w = 0;
    if (cramped && name->more.size) {
        f32 more_w = fs * HEAD_MORE_GAP + v->g->text_width(v->g->ctx, Font_Sans, fs * HEAD_MORE, name->more);
        b32 fits = name->used + more_w <= name->room;
        if (fits && !head_in_the_way(v, left - fs * 0.3f, top, name->used + more_w + fs * 0.6f, tall))
            name->more_w = more_w;
    }

    name->shown = b_true;
    name->cramped = cramped;
    name->fs = fs;
    name->x = left;
    name->base = cramped ? y + fs * 1.15f : y + hh * 0.56f + fs * 0.35f;
    name->top = top;
    name->tall = tall;

    if (v->head_spots < ArrayCount(v->head_spot))
        v->head_spot[v->head_spots++] =
            (HeadSpot){ left - fs * 0.3f, top, name->used + name->more_w + fs * 0.6f, tall };
}

/* drawn after what is in the box: it is over their tops where it hangs below the strip */
internal void draw_head(View *v, u32 i, HeadName *name) {
    Gfx *g = v->g;
    if (!name->shown)
        return;
    f32 fs = name->fs;
    if (name->cramped) {
        Color back = v->cls[i] == 0 ? v->pal.dir[N(v, i)->depth % 3] : v->pal.file;
        g->rect(g->ctx, name->x - fs * 0.3f, name->top, name->used + name->more_w + fs * 0.6f, name->tall,
                Fade(back, 0.86f));
    }
    g->text(g->ctx, Font_Bold, fs, name->x, name->base, name->text, name->cramped ? v->pal.dim : v->pal.ink, 0);
    if (name->more_w > 0)
        g->text(g->ctx, Font_Sans, fs * HEAD_MORE, name->x + name->used + fs * HEAD_MORE_GAP, name->base, name->more,
                v->pal.dim, 0);

    String8 label = N(v, i)->label;
    f32 left_over = name->room - name->used;
    ArenaTemp t = ScratchGet(0, 0);
    if (name->more.size)
        label = label.size ? Str8F(t.arena, "%.*s   %.*s", Str8Expand(name->more), Str8Expand(label)) : name->more;
    if (!name->cramped && label.size && left_over > U(v, 60)) {
        u8 buf[512];
        String8 shown;
        text_fit(v, Font_Sans, fs * HEAD_MORE, label, left_over - fs * HEAD_MORE_GAP, &shown, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs * HEAD_MORE, name->x + name->used + fs * HEAD_MORE_GAP, name->base, shown,
                v->pal.dim, 0);
    }
    ScratchRelease(t);
}

/* The room a closed box has for its own name: what of it is below the
 * names of the boxes it is in, where one hangs over its top. */
internal void below_heads(View *v, f32 x, f32 *y, f32 w, f32 *h) {
    for (u32 k = 0; k < v->head_spots; k++) {
        HeadSpot *spot = &v->head_spot[k];
        b32 beside = x >= spot->x + spot->w || x + w <= spot->x;
        f32 bottom = spot->y + spot->h;
        b32 over_its_top = bottom > *y && spot->y < *y + *h * 0.5f;
        if (beside || !over_its_top)
            continue;
        *h -= bottom - *y;
        *y = bottom;
    }
}

/* A name matched by guess (others in the project have it too): a row of
 * faint dots under it, the only sign. */
internal void guess_dots(View *v, f32 x, f32 base, f32 w, f32 cell, Color c) {
    Gfx *g = v->g;
    f32 d = Max(1, cell * 0.16f), step = Max(d * 2.5f, cell * 0.5f);
    for (f32 at = x + step * 0.25f; at + d <= x + w; at += step)
        g->rect(g->ctx, at, base, d, d, Fade(c, 0.55f));
}

internal b32 comment_line(String8 line) {
    String8 t = Str8Trim(line);
    if (t.size >= 2) {
        u8 a = t.str[0], b = t.str[1];
        if ((a == '/' && (b == '/' || b == '*')) || (a == '*' && (b == ' ' || b == '/')) || (a == '-' && b == '-') ||
            (a == '{' && b == '-'))
            return b_true;
    }
    return t.size == 1 && t.str[0] == '*';
}

/* ---- where a piece of code puts its lines ----
 *
 * Its lines run down columns of `rows` rows (a long piece is set in several
 * columns side by side). A row is one line; with long lines wrapped
 * (Lines_Wrap) it is a stretch of LOPAN_WRAP columns of one. text_at turns
 * a line and a column of it into the column and row of the piece where it
 * is drawn, text_line_of a row back into its line. Everything that finds a
 * line on screen, or what is under the pointer, goes through these two. */

typedef struct {
    f32 x, top, lh, cell;        /* on screen: the piece's corner, a row's height, a column's width */
    u32 rows, ncol, colw, total; /* rows a column, columns, their width, rows in all */
    u32 line0;
    b32 wrap;    /* its long lines wrapped: rows are found in ft's table */
    u32 width;   /* at how many columns (LOPAN_WRAP; LOPAN_FULL for whole lines past it) */
    u32 *row_at; /* the file's rows before each of its lines, at that width */
    FileText *ft;
    u32 base;               /* the file's row where the piece starts (wrapped) */
    u32 cut_line, cut_byte; /* interfaces: this line (1-based in the file) is drawn to that byte, the prototype alone */
    b32 head_only; /* interfaces: the head alone is drawn; a line past it is under it, where the body is said to be */
} TextGeo;

/* a line of the piece as it is drawn: whole, or (a prototype's) cut where its body opens */
internal String8 geo_line(TextGeo *t, FileText *ft, u32 li) {
    String8 s = file_line(ft, li);
    if (t->cut_line == li + 1 && t->cut_byte < s.size)
        s.size = t->cut_byte;
    return s;
}

typedef struct {
    u32 c, row, col;
} TextAt;

/* how wide a line is drawn, in columns, up to its byte `upto` (tabs every 4) */
internal u32 line_col(String8 line, usize upto) {
    u32 col = 0;
    for (usize q = 0; q < upto && q < line.size; q++) {
        u8 ch = line.str[q];
        if (ch == '\t')
            col = (col / 4 + 1) * 4;
        else if ((ch & 0xc0) != 0x80)
            col += Utf8Cells(line.str + q, line.size - q);
    }
    return col;
}

/* how wide a name in the code is drawn, in columns: its bytes are more than that wherever a letter is more than
 * one byte, and a letter may be two columns (Chinese, Japanese). What is lit, linked and clicked goes by this */
internal u32 name_cols(String8 name) {
    return line_col(name, name.size);
}

/* the file's rows with its lines wrapped at `width`: rows before each line, made when first asked for */
internal u32 *file_rows(View *v, FileText *ft, u32 width) {
    u32 **cache = width == LOPAN_WRAP ? &ft->row_at : &ft->row_at_full;
    if (*cache)
        return *cache;
    u32 *rows = PushArrayNoZero(v->ix_arena, u32, ft->lines + 1);
    u32 at = 0;
    for (u32 li = 0; li < ft->lines; li++) {
        rows[li] = at;
        u32 w = line_col(file_line(ft, li), (usize)-1);
        at += w > width ? (w + width - 1) / width : 1;
    }
    rows[ft->lines] = at;
    return *cache = rows;
}

internal TextGeo text_geo(View *v, u32 i, Box64 b) {
    Node *n = N(v, i);
    TextGeo t;
    MemZero(&t, sizeof(t));
    t.cell = (f32)v->s;
    t.lh = (f32)(2 * v->s);
    t.x = (f32)(b.x * v->s + v->ox);
    t.top = (f32)(b.y * v->s + v->oy) + t.cell;
    t.ncol = n->ncol;
    t.colw = n->colw;
    t.line0 = n->line0;
    t.total = n->line1 - n->line0 + 1;
    /* wrapped only where there is something to wrap: the rest is a line a row */
    u32 width = v->lines == Lines_Wrap && n->wraps        ? LOPAN_WRAP
                : v->lines == Lines_Full && n->wraps_full ? LOPAN_FULL
                                                          : 0;
    if (width && v->file_of[i] != NONE) {
        FileText *ft = file_text(v, v->file_of[i]);
        if (ft && n->line1 <= ft->lines) {
            t.row_at = file_rows(v, ft, width);
            t.wrap = b_true;
            t.width = width;
            t.ft = ft;
            t.base = t.row_at[n->line0 - 1];
            t.total = t.row_at[n->line1] - t.base;
        }
    }
    /* interfaces: a function's head alone (the line under it says what is left out) */
    if (v->ix->interface && n->sig) {
        t.total = n->sig;
        t.wrap = b_false;
        t.ncol = 1;
        t.head_only = b_true;
        if (n->sig_line && n->sig_byte) {
            t.cut_line = n->line0 + n->sig_line - 1;
            t.cut_byte = n->sig_byte;
        }
    }
    t.rows = t.ncol ? (t.total + t.ncol - 1) / t.ncol : 0;
    return t;
}

/* where the column `col` of a line is drawn */
internal TextAt text_at(TextGeo *t, u32 line, u32 col) {
    u32 row = line - t->line0;
    if (t->head_only && row >= t->total) {
        TextAt under = { 0, t->total, 0 };
        return under;
    }
    if (t->wrap) {
        row = t->row_at[line - 1] - t->base + col / t->width;
        col %= t->width;
    }
    TextAt a = { t->rows ? row / t->rows : 0, t->rows ? row % t->rows : 0, col };
    return a;
}

/* the line a row of the piece shows, and the column of that line the row starts at */
internal b32 text_line_of(TextGeo *t, u32 c, u32 row, u32 *line, u32 *from) {
    u32 r = c * t->rows + row;
    if (r >= t->total)
        return b_false;
    if (!t->wrap) {
        *line = t->line0 + r;
        *from = 0;
        return b_true;
    }
    u32 want = t->base + r, lo = t->line0 - 1, hi = t->line0 - 1 + t->total; /* a line takes a row at least */
    if (hi > t->ft->lines)
        hi = t->ft->lines;
    while (hi - lo > 1) {
        u32 mid = lo + (hi - lo) / 2;
        if (t->row_at[mid] <= want)
            lo = mid;
        else
            hi = mid;
    }
    *line = lo + 1;
    *from = (want - t->row_at[lo]) * t->width;
    return b_true;
}

/* one row of code: a line from its column `from`, cut to the width of the
 * piece, in the colours its frontend gave */
/* Where paint q falls in the part of the line shown (from column `skip`,
 * `size` long): [*from, *to). The one past the last (q == end) runs to the
 * end, so the plain text after the last paint is drawn too */
internal void paint_span(FileText *ft, u32 q, u32 end, usize skip, usize size, usize *from, usize *to) {
    if (q >= end) {
        *from = *to = size;
        return;
    }
    usize c0 = (usize)ft->paints[q].col - 1;
    usize c1 = c0 + ft->paints[q].len;
    *from = c0 > skip ? Min(c0 - skip, size) : 0;
    *to = c1 > skip ? Min(c1 - skip, size) : 0;
}

internal void draw_code_line(View *v, FileText *ft, u32 li, u32 from, f32 cx, f32 ly, TextGeo *tg, f32 size) {
    Gfx *g = v->g;
    TextGeo t = *tg;
    String8 line = geo_line(&t, ft, li);
    /* from the column `from`, by characters, tabs counted as they are drawn */
    usize skip = 0;
    u32 col = 0;
    while (skip < line.size && col < from) {
        u8 ch = line.str[skip];
        if (ch == '\t')
            col = (col / 4 + 1) * 4;
        else if ((ch & 0xc0) != 0x80)
            col += Utf8Cells(line.str + skip, line.size - skip);
        skip++;
    }
    while (skip < line.size && (line.str[skip] & 0xc0) == 0x80)
        skip++;
    u32 start = col;
    usize cut = skip;
    while (cut < line.size && col - start < t.colw) {
        u8 ch = line.str[cut];
        if (ch == '\t')
            col = (col / 4 + 1) * 4;
        else if ((ch & 0xc0) != 0x80)
            col += Utf8Cells(line.str + cut, line.size - cut);
        cut++;
    }
    while (cut < line.size && (line.str[cut] & 0xc0) == 0x80)
        cut++;
    String8 shown = Str8Substr(line, skip, cut);
    f32 base = ly + t.lh * 0.74f;
    /* the colours a frontend gave for this line, if any (their columns are bytes of the whole line) */
    u32 p0 = 0, p1 = 0;
    if (ft->paint_count) {
        u32 lo = 0, hi = ft->paint_count;
        while (lo < hi) {
            u32 mid = lo + (hi - lo) / 2;
            if (ft->paints[mid].line < li + 1)
                lo = mid + 1;
            else
                hi = mid;
        }
        p0 = p1 = lo;
        while (p1 < ft->paint_count && ft->paints[p1].line == li + 1)
            p1++;
    }
    /* a tab after the indentation would land differently in a piece drawn on its own */
    b32 plain = p0 == p1;
    for (usize k = 0, lead = skip == 0; k < shown.size && !plain; k++) {
        if (shown.str[k] != '\t' && shown.str[k] != ' ')
            lead = 0;
        else if (shown.str[k] == '\t' && !lead)
            plain = b_true;
    }
    if (plain) {
        Color ink = !ft->paint_count && comment_line(line) ? v->pal.comment : v->pal.code;
        g->text(g->ctx, Font_Mono, size, cx, base, shown, ink, t.cell);
    } else {
        /* piece by piece: plain text up to a span, the span in its colour, and on */
        usize at = 0;
        u32 dcol = 0;
        for (u32 q = p0; q <= p1 && at < shown.size; q++) {
            usize s0, s1;
            paint_span(ft, q, p1, skip, shown.size, &s0, &s1);
            if (s0 < at) { /* it starts inside the one before */
                if (s1 <= at)
                    continue;
                s0 = at;
            }
            for (u32 piece = 0; piece < 2; piece++) {
                usize a0 = piece ? s0 : at, a1 = piece ? s1 : s0;
                if (a1 <= a0)
                    continue;
                String8 part = Str8Substr(shown, a0, a1);
                Color ink = piece ? v->pal.paint[ft->paints[q].cls] : v->pal.code;
                /* leading tabs are in the first piece, which starts at column 0 */
                g->text(g->ctx, Font_Mono, size, cx + dcol * t.cell, base, part, ink, t.cell);
                for (usize k = a0; k < a1; k++) {
                    u8 ch = shown.str[k];
                    if (ch == '\t')
                        dcol = (dcol / 4 + 1) * 4;
                    else if ((ch & 0xc0) != 0x80)
                        dcol += Utf8Cells(shown.str + k, shown.size - k);
                }
            }
            at = s1;
        }
    }
}

/* A piece set in several columns is read down one and on at the top of the
 * next, a long way up. Where a column ends in sight, an arrow below the gap
 * beside it points up to where the text goes on, and where one starts, an
 * arrow above it points down to where it came from; a click goes there.
 * Found while the text is drawn, drawn over the whole map (draw_turns). */
internal void turn_add(View *v, u32 i, u32 c, b32 up, f32 x, f32 x1, f32 y, u32 line) {
    if (v->turn_count == ArrayCount(v->turn))
        return;
    v->turn[v->turn_count].node = i;
    v->turn[v->turn_count].c = c;
    v->turn[v->turn_count].up = up;
    v->turn[v->turn_count].x = x;
    v->turn[v->turn_count].x1 = x1;
    v->turn[v->turn_count].y = y;
    v->turn[v->turn_count].line = line;
    v->turn_count++;
}

internal void turns_find(View *v, u32 i, TextGeo *t) {
    f32 bottom = t->top + t->rows * t->lh;
    for (u32 c = 0; c < t->ncol; c++) {
        f32 cx = t->x + (2 + c * (t->colw + 4)) * t->cell;
        if (cx > v->W || cx + t->colw * t->cell < 0)
            continue;
        u32 line, from;
        /* the end of this column in sight: where the next one starts */
        if (c + 1 < t->ncol && bottom > 0 && bottom < v->H && text_line_of(t, c + 1, 0, &line, &from))
            turn_add(v, i, c, b_true, cx, cx + t->colw * t->cell, bottom, line);
        /* the top of this column in sight: where the one before ends */
        if (c > 0 && t->top > 0 && t->top < v->H && text_line_of(t, c - 1, t->rows - 1, &line, &from))
            turn_add(v, i, c, b_false, cx, cx + t->colw * t->cell, t->top, line);
    }
}

/* where a turn's pill is: under the end of its column or over its top, at
 * the column's left where its lines start and the eye is, kept in sight
 * while any of the column is */
internal void turn_rect(View *v, u32 k, f32 *lx, f32 *ly, f32 *w, f32 *h, char *text, int *len) {
    Gfx *g = v->g;
    b32 up = v->turn[k].up;
    *len = up ? snprintf(text, 64, TRF("line %u at the top"), v->turn[k].line)
              : snprintf(text, 64, TRF("from line %u"), v->turn[k].line);
    *len = Min(*len, 63);
    f32 fs = U(v, 11.5f);
    *w = g->text_width(g->ctx, Font_Bold, fs, Str8(text, *len)) + fs * 0.9f + U(v, 12);
    *h = fs * 1.6f;
    f32 clear = !v->look.panels_hidden && v->W > 900 * v->window.ui ? (LEFT_W + 24) * v->window.ui
                                                                    : U(v, 4); /* the panel on the left */
    f32 x = Max(v->turn[k].x, clear);
    if (x + *w > v->turn[k].x1)
        x = Max(v->turn[k].x, v->turn[k].x1 - *w);
    *lx = x;
    *ly = up ? v->turn[k].y + U(v, 5) : v->turn[k].y - *h - U(v, 5);
}

internal void draw_turns(View *v) {
    Gfx *g = v->g;
    Color col = v->pal.turn;
    for (u32 k = 0; k < v->turn_count; k++) {
        b32 up = v->turn[k].up;
        char text[64];
        int len;
        f32 fs = U(v, 11.5f), aw = U(v, 12), lx, ly, w, h;
        turn_rect(v, k, &lx, &ly, &w, &h, text, &len);
        if (lx + w < 0 || lx > v->W || ly + h < 0 || ly > v->H)
            continue;
        b32 over = mouse_in(v, lx, ly, w, h);
        Gfx_Round(g, lx, ly, w, h, h * 0.4f, over ? Fade(col, 0.18f) : v->pal.panel);
        Gfx_Frame(g, lx, ly, w, h, Max(1, U(v, 1)), col);
        /* the arrow at the pill's left, the way the text goes: up and right to
         * the top of the next column, down and left to the end of the one before */
        f32 ax = lx + fs * 0.45f + aw * 0.4f, ay = ly + h / 2, r = h * 0.26f, wing = r * 1.1f;
        f32 tx = up ? ax + r : ax - r, ty = up ? ay - r : ay + r;
        Gfx_Line(g, up ? ax - r : ax + r, up ? ay + r : ay - r, tx, ty, U(v, 2), col);
        Gfx_Line(g, tx, ty, up ? tx - wing : tx + wing, ty, U(v, 2), col);
        Gfx_Line(g, tx, ty, tx, up ? ty + wing : ty - wing, U(v, 2), col);
        g->text(g->ctx, Font_Bold, fs, lx + fs * 0.45f + aw, ly + h / 2 + fs * 0.35f, Str8(text, len), col, 0);
        hot_add(v, lx, ly, w, h, Hot_Turn, k);
    }
}

/* ---- reading a text ----
 *
 * A text too long to be read when all of it is in the window is opened at
 * its beginning instead, and the wheel then reads on in it: down its column,
 * and from the foot of one to the head of the next. It stops at the foot:
 * only a new turn, begun there after the wheel was still, goes on, so that
 * one that ran too far leaves the reader in the column. That lasts while the
 * camera is where reading put it. Moved by anything else (a drag, a key, a
 * pinch, Ctrl and the wheel), the wheel zooms again. */

/* where the camera's middle is for the column read: its left edge clear of
 * the panel on the left, and down it anywhere from *top to *foot */
internal void read_span(View *v, u32 node, f64 s, f64 *cx, f64 *top, f64 *foot) {
    Box64 b = v->box[node];
    TextGeo t = text_geo(v, node, b); /* only its rows and columns are used here, not the screen */
    f64 left, right;
    free_span(v, b_true, v->W, &left, &right);
    f64 rows_h = (t.rows + (t.head_only ? 1 : 0)) * 2.0 + 2, x = b.x + v->read.col * (t.colw + 4.0);
    *cx = x + (v->W / 2 - left - U(v, 24)) / s;
    if (rows_h * s <= v->H - 2 * U(v, 64)) { /* wide, and not long: all of it is in sight, in the middle */
        *top = *foot = b.y + rows_h / 2;
        return;
    }
    *top = b.y + (v->H / 2 - U(v, 64)) / s;
    *foot = Max(*top, b.y + rows_h - (v->H / 2 - U(v, 64)) / s);
}

#define AIM_PX 16.0 /* a column of text narrower than this can't be aimed at */

internal void look_at(View *v, u32 node, f64 const *spot, b32 animate) {
    if (v->ring.on) {
        ring_look_at(v, node, animate);
        return;
    }
    Node *n = N(v, node);
    f64 s, cx, cy;
    fit_box(v, focus_box(v, node), reading_scale(v), &s, &cx, &cy);
    v->read.on = n->first_child == NONE && n->ncol && v->W > 1 && 2 * s < READ_PX * v->window.ui;
    if (v->read.on) {
        /* as large as lets a column be seen whole, if that can be read */
        f64 left, right, foot;
        free_span(v, b_true, v->W, &left, &right);
        s = Clamp(READ_PX / 2 * v->window.ui, (v->W - left - right - 2 * U(v, 24)) / (n->colw + 4.0), reading_scale(v));
        v->read.col = 0;
        v->read.told = b_false;
        Box64 b = v->box[node];
        TextGeo t = text_geo(v, node, b);
        b32 aimed = spot && t.ncol > 0 && spot[1] >= b.y && (t.colw + 4.0) * v->s >= AIM_PX * v->window.ui;
        if (aimed) /* (between two columns: the nearer) */
            v->read.col = (u32)Clamp(0.0, floor((spot[0] - b.x) / (t.colw + 4.0)), t.ncol - 1.0);
        read_span(v, node, s, &cx, &cy, &foot);
        if (aimed) /* the line in the middle, but no further than the column's ends */
            cy = Clamp(cy, spot[1], foot);
        v->read.s = s;
        v->read.cx = cx;
        v->read.cy = cy;
        v->read.box = v->box[node];
    }
    v->zoom_to = 0;
    if (animate) {
        fly_to(v, s, cx, cy);
    } else {
        camera_set(v, s, cx, cy);
        v->flying = b_false;
    }
}

/* is the text that was opened still being read: the selection, where it was, and the camera where reading left it? */
internal b32 read_goes_on(View *v) {
    if (!v->read.on || v->sel.at == NONE || v->zoom_to > 0)
        return b_false;
    Box64 a = v->box[v->sel.at], b = v->read.box;
    if (a.x != b.x || a.y != b.y || a.w != b.w || a.h != b.h)
        return b_false;
    f64 s = v->flying ? v->fly_s1 : v->s;
    f64 cx = v->flying ? v->fly_cx1 : (v->W / 2 - v->ox) / v->s,
        cy = v->flying ? v->fly_cy1 : (v->H / 2 - v->oy) / v->s;
    return fabs(s - v->read.s) < 1e-6 * s && fabs(cx - v->read.cx) * s < 0.5 && fabs(cy - v->read.cy) * s < 0.5;
}

/* on in the text that is read: the camera there, at once or in a flight (to another column) */
internal void read_to(View *v, f64 cx, f64 cy, b32 fly) {
    v->read.cx = cx;
    v->read.cy = cy;
    if (fly) {
        fly_to(v, v->read.s, cx, cy);
    } else if (v->flying) {
        /* still on its way (a trackpad sends many small turns): it goes on, to there */
        v->fly_cx1 = cx;
        v->fly_cy1 = cy;
    } else {
        camera_set(v, v->read.s, cx, cy);
    }
}

#define WHEEL_STILL 0.3 /* seconds without a turn: the next is a new one, and not what a trackpad runs out */

/* may the wheel leave the column by the end it is at? With a turn begun there, and of more than one notch */
internal b32 read_passes(View *v, f32 dy) {
    v->read.past += dy;
    if (!v->read.may_pass || fabsf(v->read.past) <= 1)
        return b_false;
    v->read.may_pass = b_false;
    return b_true;
}

/* the wheel while a text is read: three lines a notch; false if none is, and it zooms */
internal b32 read_wheel(View *v, f32 dy, f64 when) {
    if (!read_goes_on(v)) {
        v->read.on = b_false;
        return b_false;
    }
    if (!v->read.told) {
        v->read.told = b_true;
        View_Toast(v, TR("Ctrl+wheel zooms"), v->now);
    }
    u32 node = v->sel.at, col = v->read.col;
    f64 s = v->read.s, cx, top, foot;
    read_span(v, node, s, &cx, &top, &foot);
    f64 cy = v->read.cy - dy * 3 * 2.0;
    u32 cols = text_geo(v, node, v->box[node]).ncol;
    b32 down = cy > foot && v->read.cy >= foot, up = cy < top && v->read.cy <= top;
    if (when - v->read.wheel_t >= WHEEL_STILL) {
        /* (one notch at a time, slowly: the second there goes on) */
        b32 again = v->read.may_pass && (down || up) && v->read.past * dy > 0;
        v->read.may_pass = down || up;
        if (!again)
            v->read.past = 0;
    } else if ((!down && !up) || v->read.past * dy < 0) {
        v->read.may_pass = b_false; /* (turned back, or on its way to an end) */
        v->read.past = 0;
    }
    v->read.wheel_t = when;
    if (down && col + 1 < cols && read_passes(v, dy))
        v->read.col++;
    else if (up && col && read_passes(v, dy))
        v->read.col--;
    if (v->read.col != col) {
        /* the head of the next column, or the foot of the one before */
        read_span(v, node, s, &cx, &top, &foot);
        cy = v->read.col > col ? top : foot;
    }
    read_to(v, cx, Clamp(top, cy, foot), v->read.col != col);
    return b_true;
}

/* a click on one: the view slides to the top of the next column, or the end of the one before, at the same zoom */
internal void turn_take(View *v, u32 k) {
    if (k >= v->turn_count)
        return;
    u32 i = v->turn[k].node, c = v->turn[k].c;
    Box64 b = v->box[i];
    TextGeo t = text_geo(v, i, b);
    u32 to = v->turn[k].up ? c + 1 : c - 1;
    Camera was = camera_goal(v);
    if (i == v->sel.at && read_goes_on(v)) {
        /* in a text that is read: the wheel reads on from there */
        f64 x, head, foot;
        v->read.col = to;
        read_span(v, i, v->read.s, &x, &head, &foot);
        read_to(v, x, v->turn[k].up ? head : foot, b_true);
        history_viewed(v, was);
        return;
    }
    /* where that column is, not where the view is now plus a column: the
     * view may be off to one side, or still on its way from the last click */
    f64 s = v->s, top = b.y + 1, end = top + t.rows * 2.0, margin = (v->H / 2 - U(v, 70)) / s;
    f64 inset = !v->look.panels_hidden && v->W > 900 * v->window.ui ? (LEFT_W + 24) * v->window.ui
                                                                    : 0; /* the panel on the left */
    f64 left = b.x + 2 + to * (t.colw + 4.0);
    f64 cx = left + t.colw / 2.0 - inset / (2 * s);
    /* wider than the room: its left, where the lines start, just clear of the panel */
    if (t.colw * s > v->W - inset - 2 * U(v, 40))
        cx = left + (v->W / 2 - inset - U(v, 40)) / s;
    f64 cy = v->turn[k].up ? top + margin : end - margin;
    if ((end - top) * s < v->H - 2 * U(v, 70))
        cy = (top + end) / 2; /* all of it fits: in the middle */
    v->zoom_to = 0;
    v->fly_s0 = s;
    v->fly_cx0 = (v->W / 2 - v->ox) / s;
    v->fly_cy0 = (v->H / 2 - v->oy) / s;
    v->fly_s1 = s;
    v->fly_cx1 = cx;
    v->fly_cy1 = cy;
    v->fly_t0 = v->now;
    v->flying = b_true;
    history_viewed(v, was);
}

internal void draw_tsel_row(View *v, TextGeo *t, u32 file, u32 line, u32 from, String8 text, f32 cx, f32 ly);

/* What differs from the last commit, on one row: new or changed lines
 * tinted with a bar beside them (a red tick on top when they replaced
 * something); where lines were taken out, a thin mark under the line before. */
internal void draw_change_marks(View *v, TextGeo *t, FileText *ft, u32 node, u32 line, u32 from, b32 last_row, f32 cx,
                                f32 ly) {
    Gfx *g = v->g;
    f32 bar_w = Max(2, 0.4f * t->cell);
    for (u32 h = 0; h < ft->hunk_count; h++) {
        ProjHunk *hk = &ft->hunks[h];
        if (!hk->line0) {
            continue;
        }
        b32 lit = v->hover_diff == h && v->hover_diff_node.at == node;
        b32 in_it = line >= hk->line0 && line <= hk->line1;
        if (!hk->only_removed && in_it) {
            g->rect(g->ctx, cx - 0.5f * t->cell, ly, (t->colw + 1) * t->cell, t->lh,
                    Fade(v->pal.added, lit ? 0.26f : 0.15f));
            g->rect(g->ctx, cx - 1.1f * t->cell, ly, bar_w, t->lh, Fade(v->pal.added, lit ? 1 : 0.85f));
            b32 replaced = hk->old.size && line == hk->line0 && from == 0;
            if (replaced) {
                g->rect(g->ctx, cx - 1.1f * t->cell, ly, bar_w, Max(1, t->lh * 0.25f), v->pal.removed);
            }
        } else if (hk->only_removed && line == hk->line0 && last_row) {
            f32 thick = Max(1, t->lh * 0.1f);
            g->rect(g->ctx, cx - 1.4f * t->cell, ly + t->lh - thick, (t->colw + 1.9f) * t->cell,
                    Max(lit ? 2 : 1.5f, t->lh * 0.1f), Fade(v->pal.removed, lit ? 1 : 0.8f));
            g->rect(g->ctx, cx - 1.4f * t->cell, ly + t->lh * 0.6f, bar_w, t->lh * 0.8f, v->pal.removed);
        }
    }
}

/* text too small to read: a bar where it is, from its indentation to its end */
internal void draw_greek_row(View *v, TextGeo *t, String8 text, u32 width, u32 from, f32 cx, f32 ly) {
    u32 lead = 0;
    for (usize k = 0; k < text.size && (text.str[k] == ' ' || text.str[k] == '\t'); k++) {
        lead = text.str[k] == '\t' ? (lead / 4 + 1) * 4 : lead + 1;
    }
    u32 a0 = from > lead ? 0 : lead - from;
    u32 a1 = width > from ? Min(width - from, t->colw) : 0;
    if (a1 > a0) {
        v->g->rect(v->g->ctx, cx + a0 * t->cell, ly + t->lh * 0.28f, (a1 - a0) * t->cell, Max(t->lh * 0.44f, 0.7f),
                   v->pal.greek);
    }
}

/* interfaces: under the head, how much of the body is left out (none: all of it on the prototype's line) */
internal void draw_left_out(View *v, Node *n, TextGeo *t, f32 size) {
    u32 left = v->ix->interface && n->sig ? n->line1 - n->line0 + 1 - n->sig : 0;
    if (!left) {
        return;
    }
    f32 ly = t->top + t->rows * t->lh;
    if (ly <= v->vy0 - t->lh || ly >= v->vy1) {
        return;
    }
    char more[64];
    int len = snprintf(more, sizeof(more), TRF("\xe2\x80\xa6 %u more lines"), left);
    v->g->text(v->g->ctx, Font_Mono, size, t->x + 2 * t->cell, ly + t->lh * 0.74f, Str8(more, len),
               Fade(v->pal.dim, 0.8f), t->cell);
}

/* the first mention, in the order of mentions, of `file` at or after `line` */
internal u32 first_mention_from(View *v, u32 file, u32 line) {
    Index *ix = v->ix;
    u32 lo = v->ref_start[file], hi = ix->ref_count;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        Ref *r = &ix->refs[v->ref_order[mid]];
        if (v->file_of[r->src] == file && r->line < line) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

/* Names that lead somewhere, over the text in the link colour: underlined
 * under the pointer, dotted when a guess. The thing named under the
 * pointer has all its names in sight lit (its own definition's name too). */
internal void draw_names(View *v, Node *n, u32 file, FileText *ft, TextGeo *t, i32 r0, i32 r1, f32 size) {
    Gfx *g = v->g;
    Index *ix = v->ix;
    u32 lit = v->hover_ref != NONE ? ix->refs[v->hover_ref].dst : NONE;
    for (u32 k = first_mention_from(v, file, n->line0); k < ix->ref_count; k++) {
        Ref *r = &ix->refs[v->ref_order[k]];
        if (v->file_of[r->src] != file || r->line > n->line1) {
            break;
        }
        b32 own = r->src == r->dst; /* the definition's own name */
        if (own && r->dst != lit) {
            continue;
        }

        /* where it is in the box: on a row in sight, and whole (not cut, nor over the end of a wrapped row) */
        String8 line = geo_line(t, ft, r->line - 1);
        if (r->col < 1 || r->col - 1 + r->name.size > line.size) {
            continue;
        }
        TextAt a = text_at(t, r->line, line_col(line, r->col - 1));
        if ((i32)a.row < r0 || (i32)a.row >= r1 || a.col + name_cols(r->name) > t->colw) {
            continue;
        }
        f32 x = t->x + (2 + a.c * (t->colw + 4) + a.col) * t->cell;
        f32 ly = t->top + a.row * t->lh;
        f32 name_w = name_cols(r->name) * t->cell;

        if (lit != NONE && r->dst == lit) {
            Gfx_Round(g, x - 0.2f * t->cell, ly + t->lh * 0.08f, name_w + 0.4f * t->cell, t->lh * 0.84f, t->lh * 0.2f,
                      Fade(v->pal.link, 0.18f));
        }
        if (own) {
            continue;
        }
        b32 hot = v->hover_ref == v->ref_order[k];
        g->text(g->ctx, Font_Mono, size, x, ly + t->lh * 0.74f, r->name, v->pal.link, t->cell);
        if (r->guess && !hot) {
            guess_dots(v, x, ly + t->lh * 0.86f, name_w, t->cell, v->pal.link);
        }
        if (hot) {
            g->rect(g->ctx, x, ly + t->lh * 0.86f, name_w, Max(1, t->lh * 0.06f), v->pal.link);
        }
    }
}

/* the code of node i in its box b, the rows in sight: readable, or as bars when too small */
internal void draw_text(View *v, u32 i, Box64 b) {
    Gfx *g = v->g;
    Node *n = N(v, i);
    FileText *ft = file_text(v, v->file_of[i]);
    if (!ft || !n->ncol || !n->line1) {
        return;
    }
    TextGeo t = text_geo(v, i, b);
    b32 real = t.lh >= TEXT_PX * v->window.ui; /* big enough to read */
    f32 size = t.cell / g->mono_advance(g->ctx);
    u32 file = v->file_of[i];

    /* the rows in sight */
    i32 r0 = (i32)floorf((v->vy0 - t.top) / t.lh), r1 = (i32)ceilf((v->vy1 - t.top) / t.lh);
    if (r0 < 0) {
        r0 = 0;
    }
    if (r1 > (i32)t.rows) {
        r1 = (i32)t.rows;
    }

    for (u32 c = 0; c < t.ncol; c++) {
        f32 cx = t.x + (2 + c * (t.colw + 4)) * t.cell;
        if (cx > v->vx1 || cx + t.colw * t.cell < v->vx0) {
            continue; /* the column is out of sight */
        }
        for (i32 r = r0; r < r1; r++) {
            u32 line, from;
            if (!text_line_of(&t, c, (u32)r, &line, &from) || line - 1 >= ft->lines) {
                break;
            }
            u32 li = line - 1;
            String8 text = geo_line(&t, ft, li);
            u32 width = line_col(text, text.size);
            b32 last_row = !t.wrap || from + t.width >= width; /* of its line */
            f32 ly = t.top + r * t.lh;

            draw_change_marks(v, &t, ft, i, line, from, last_row, cx, ly);
            if (real && v->tsel_node.at != NONE) {
                draw_tsel_row(v, &t, file, line, from, text, cx, ly);
            }
            if (!text.size) {
                continue;
            }
            if (!real) {
                draw_greek_row(v, &t, text, width, from, cx, ly);
                continue;
            }
            draw_code_line(v, ft, li, from, cx, ly, &t, size);
            /* more of it than the piece is wide, not wrapped: a mark at the edge (the rest on a card) */
            if (!t.wrap && width > t.colw) {
                g->text(g->ctx, Font_Mono, size, cx + t.colw * t.cell, ly + t.lh * 0.74f, Str8Lit("\xe2\x80\xba"),
                        v->pal.dim, t.cell);
            }
        }
    }

    if (!real) {
        return;
    }
    if (t.ncol > 1 && v->grains_known && Str8Match(grain_name(v), Str8Lit("file"))) {
        turns_find(v, i, &t); /* at the grain of files only: there a file is read like a page */
    }
    draw_left_out(v, n, &t, size);
    if (file != NONE && v->ref_start[file] != NONE) {
        draw_names(v, n, file, ft, &t, r0, r1, size);
    }
}
