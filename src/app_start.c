/*
 * The start page: what a map's place in the window shows while no project is open in it. Where to begin, the projects opened
 * last, and what could not be opened, and why.
 *
 * Part of app_sdl.c: included there, and not compiled by itself.
 */

/* A place of the list, said for a reader: its name in bold, then where it
 * is, the source that serves it if not lopan, and that source's arguments;
 * all of it within `room`. What doesn't fit is cut at the start, where
 * paths are most alike: the end says which one it is */
internal void recent_row(App *a, String8 place, f32 x, f32 base, f32 room, Color ink, Color dim) {
    Gfx *g = a->gfx;
    f32 ui = a->density;
    String8 rest = place;
    String8 with = Str8(0, 0);
    if (Str8HasPrefix(rest, Str8Lit("--with=")))
        with = Str8Skip(Str8Eat(&rest, '\t'), 7);
    String8 location = Str8Eat(&rest, '\t');
    f32 w = g->text(g->ctx, Font_Bold, 14 * ui, x, base, Str8PathBase(location), ink, 0);

    u8 said[600];
    usize len = 0;
    String8 parts[3] = { location, with, rest };
    for (u32 k = 0; k < 3; k++) {
        if (!parts[k].size)
            continue;
        char const *before = !len ? "" : k == 1 ? "  \xc2\xb7  " : "  ";
        int n = snprintf((char *)said + len, sizeof(said) - len, "%s%.*s", before, (int)Min(parts[k].size, 250),
                         (char *)parts[k].str);
        len += n > 0 ? Min((usize)n, sizeof(said) - len - 1) : 0;
    }
    for (usize k = 0; k < len; k++)
        if (said[k] == '\t')
            said[k] = ' '; /* between a source's arguments */
    String8 text = Str8(said, len);
    f32 fs = 12.5f * ui;
    f32 left = x + w + 12 * ui;
    f32 fits = room - (w + 12 * ui);
    if (g->text_width(g->ctx, Font_Sans, fs, text) > fits) {
        f32 dots = g->text_width(g->ctx, Font_Sans, fs, Str8Lit("\xe2\x80\xa6"));
        usize from = 0;
        while (from < text.size && g->text_width(g->ctx, Font_Sans, fs, Str8Skip(text, from)) + dots > fits) {
            from++;
            while (from < text.size && (text.str[from] & 0xc0) == 0x80)
                from++; /* not inside a character */
        }
        f32 at = g->text(g->ctx, Font_Sans, fs, left, base, Str8Lit("\xe2\x80\xa6"), dim, 0);
        left += at;
        text = Str8Skip(text, from);
    }
    g->text(g->ctx, Font_Sans, fs, left, base, text, dim, 0);
}

/* as many bytes of `text` as fit in `room`, at least a character: up to a
 * line's end, else a space, else (a long word, a language without spaces)
 * wherever it is full */
internal usize line_fits(Gfx *g, f32 fs, String8 text, f32 room) {
    usize at = 0, space = 0;
    while (at < text.size && text.str[at] != '\n') {
        usize next = at + 1;
        while (next < text.size && (text.str[next] & 0xc0) == 0x80)
            next++; /* not inside a character */
        if (at && g->text_width(g->ctx, Font_Sans, fs, Str8Prefix(text, next)) > room)
            return space ? space : at;
        if (text.str[at] == ' ')
            space = at;
        at = next;
    }
    return at;
}

/* What could not be opened, and why, whole: there is no map here for a
 * toast to be over. Under the list, or over its end in a low window */
internal void draw_refused(MapTab *tab, f32 x, f32 y) {
    Gfx *g = tab->app->gfx;
    f32 ui = tab->app->density, room = 520 * ui, fs = 14 * ui, lh = 20 * ui;
    Color ink = tab->app->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = tab->app->dark ? Rgb(0x90a69b) : Rgb(0x4b6156);
    String8 lines[8];
    u32 count = 0;
    String8 rest = Str8(tab->refused_why, tab->refused_why_len);
    while (rest.size && count < ArrayCount(lines)) {
        usize end = line_fits(g, fs, rest, room);
        lines[count++] = Str8Prefix(rest, end);
        b32 dropped = end < rest.size && (rest.str[end] == ' ' || rest.str[end] == '\n');
        rest = Str8Skip(rest, end + (dropped ? 1 : 0));
    }

    u32 above = tab->refused_place_len ? 1 : 0; /* (it may be about no place) */
    f32 h = (count + above) * lh + 16 * ui;
    y = Max(0, Min(y, g->h - h - 8 * ui));
    tab->refused_y = y;
    g->rect(g->ctx, x - 10 * ui, y, room + 20 * ui, h, tab->app->dark ? Rgb(0x0d1512) : Rgb(0xdce7e0));
    g->rect(g->ctx, x - 10 * ui, y + 4 * ui, 3 * ui, h - 8 * ui, ink);
    if (above)
        recent_row(tab->app, Str8(tab->refused_place, tab->refused_place_len), x, y + lh, room, ink, dim);
    for (u32 i = 0; i < count; i++)
        g->text(g->ctx, Font_Sans, fs, x, y + (i + 1 + above) * lh, lines[i], ink, 0);
}

internal void draw_start(MapTab *tab) {
    /* no project yet: where to begin */
    Gfx *g = tab->app->gfx;
    f32 ui = tab->app->density;
    Color ink = tab->app->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = tab->app->dark ? Rgb(0x90a69b) : Rgb(0x4b6156);
    f32 x = g->w * 0.5f - 260 * ui, y = g->h * 0.5f - (120 + tab->app->recent_count * 14) * ui;
    f32 title_w = g->text(g->ctx, Font_Bold, 34 * ui, x, y, Str8Lit("lopan"), ink, 0);
    /* which lopan this is, small beside its name */
    g->text(g->ctx, Font_Sans, 14 * ui, x + title_w + 10 * ui, y, Str8Lit(LOPAN_VERSION), dim, 0);
    g->text(g->ctx, Font_Sans, 15 * ui, x, y + 30 * ui, TR("a map of a code base"), dim, 0);
    y += 84 * ui;
    g->text(g->ctx, Font_Bold, 14 * ui, x, y, Str8Lit("Ctrl+O"), ink, 0);
    g->text(g->ctx, Font_Sans, 14 * ui, x + 70 * ui, y, TR("open a project directory"), ink, 0);
    y += 44 * ui;
    if (tab->app->recent_count) {
        g->text(g->ctx, Font_Sans, 12 * ui, x, y, Str8Lit("recent"), dim, 0);
        y += 12 * ui;
        for (u32 i = 0; i < tab->app->recent_count; i++) {
            f32 rh = 28 * ui;
            b32 over = tab->app->hand == tab && tab->app->mx >= x - 10 * ui && tab->app->mx < x + 520 * ui &&
                       tab->app->my >= y && tab->app->my < y + rh;
            if (over)
                Gfx_Round(g, x - 10 * ui, y, 530 * ui, rh, 0,
                          tab->app->dark ? Rgba(0xffffff, 0.08f) : Rgba(0x000000, 0.07f));
            recent_row(tab->app, tab->app->recent[i], x, y + rh * 0.68f, 520 * ui, ink, dim);
            y += rh;
        }
    }
    if (tab->refused_why_len)
        draw_refused(tab, x, y + 16 * ui);
}

internal i32 start_hit(MapTab *tab, f32 mx, f32 my) {
    if (tab->refused_why_len && my >= tab->refused_y)
        return -1;
    f32 ui = tab->app->density;
    Pane *p = pane_of(tab->app, tab);
    if (!p)
        return -1;
    f32 x = p->w * 0.5f - 260 * ui,
        y = p->h * 0.5f - (120 + tab->app->recent_count * 14) * ui + 84 * ui + 44 * ui + 12 * ui;
    for (u32 i = 0; i < tab->app->recent_count; i++) {
        f32 rh = 28 * ui;
        if (mx >= x - 10 * ui && mx < x + 520 * ui && my >= y && my < y + rh)
            return (i32)i;
        y += rh;
    }
    return -1;
}
