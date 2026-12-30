/*
 * The start page: what a map's place in the window shows while no project is open in it. Where to begin, the projects opened
 * last, what the installed programs could open now (lopan_places.h), and what could not be opened, and why.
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
    String8 name = Str8PathBase(location);
    if (!name.size)
        name = location; /* the whole machine: `/` */
    f32 w = g->text(g->ctx, Font_Bold, 14 * ui, x, base, name, ink, 0);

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
    tab->start.refused_h = h;
    g->rect(g->ctx, x - 10 * ui, y, room + 20 * ui, h, tab->app->dark ? Rgb(0x0d1512) : Rgb(0xdce7e0));
    g->rect(g->ctx, x - 10 * ui, y + 4 * ui, 3 * ui, h - 8 * ui, ink);
    if (above)
        recent_row(tab->app, Str8(tab->refused_place, tab->refused_place_len), x, y + lh, room, ink, dim);
    for (u32 i = 0; i < count; i++)
        g->text(g->ctx, Font_Sans, fs, x, y + (i + 1 + above) * lh, lines[i], ink, 0);
}

/* ---- where each thing stands ----
 *
 * On the left what there is without asking, as it always was; the groups of the installed programs beside it, or under it where
 * there is no room. Nothing that stands there already moves when an answer comes: somebody may be about to click it */

typedef enum {
    Start_RecentHead,
    Start_Recent,
    Start_GroupHead,
    Start_Place,
} StartKind;
typedef struct {
    StartKind kind;
    f32 x, y, h;
    String8 place;  /* what a click opens; empty: it is a heading */
    u32 group, row; /* of the run that asked: which program, which of its rows */
} StartItem;
typedef struct {
    StartItem v[2 + 12 + PLACES_SOURCES * (PLACES_MOST + 1)];
    u32 count;
    f32 x, y;        /* the page's name */
    f32 list_end;    /* under the recent ones */
    f32 room;        /* the width of a row */
    f32 scroll_most; /* so far it can be moved up */
} StartLaid;

internal StartItem *start_item(StartLaid *l, StartKind kind, f32 x, f32 *y, f32 h) {
    StartItem *it = &l->v[l->count++];
    *it = (StartItem){ .kind = kind, .x = x, .y = *y, .h = h };
    *y += h;
    return it;
}

internal void start_lay(MapTab *tab, f32 w, f32 h, StartLaid *l) {
    App *a = tab->app;
    StartPage const *page = &tab->start;
    f32 ui = a->density;
    b32 beside = page->places && w >= 1160 * ui;
    l->count = 0;
    l->room = 520 * ui;
    l->x = w * 0.5f - (beside ? 540 : 260) * ui;
    /* (in a low window it begins at the top, and is moved) */
    l->y = Max(h * 0.5f - (120 + a->recent_count * 14) * ui, 48 * ui) - page->scroll;
    f32 top = l->y + 128 * ui, y = top;
    if (a->recent_count) {
        start_item(l, Start_RecentHead, l->x, &y, 12 * ui);
        for (u32 i = 0; i < a->recent_count; i++)
            start_item(l, Start_Recent, l->x, &y, 28 * ui)->place = a->recent[i];
    }
    l->list_end = y;
    f32 end = y;
    if (tab->refused_why_len)
        end += 16 * ui + page->refused_h;

    f32 x = beside ? l->x + 560 * ui : l->x;
    y = beside ? top : end + (a->recent_count || tab->refused_why_len ? 32 * ui : 0);
    for (u32 i = 0; i < page->came_count; i++) {
        u32 of = page->came[i];
        PlacesGroup const *g = Places_At(page->places, of);
        StartItem *head = start_item(l, Start_GroupHead, x, &y, 12 * ui);
        head->group = of;
        for (u32 k = 0; k < g->count; k++) {
            StartItem *it = start_item(l, Start_Place, x, &y, 28 * ui);
            it->place = g->rows[k].place;
            it->group = of;
            it->row = k;
        }
        y += 32 * ui;
    }
    f32 most = Max(end, y) + page->scroll + 48 * ui - h;
    l->scroll_most = Max(most, 0);
}

/* the item there that a click opens; 0: none */
internal StartItem const *start_at(MapTab *tab, StartLaid const *l, f32 mx, f32 my) {
    f32 ui = tab->app->density;
    b32 refused_there = tab->refused_why_len && my >= tab->refused_y && my < tab->refused_y + tab->start.refused_h &&
                        mx >= l->x - 10 * ui && mx < l->x + l->room + 10 * ui;
    if (refused_there)
        return 0;
    for (u32 i = 0; i < l->count; i++) {
        StartItem const *it = &l->v[i];
        if (it->place.size && mx >= it->x - 10 * ui && mx < it->x + l->room && my >= it->y && my < it->y + it->h)
            return it;
    }
    return 0;
}

/* ---- the groups ---- */

/* Is it time to ask? Once for each time the page comes up, and only when it is seen */
internal b32 start_to_ask(MapTab *tab) {
    return !tab->proj && !tab->job && !tab->start.asked && pane_of(tab->app, tab);
}

/* the page is gone, or its map is */
internal void start_over(MapTab *tab) {
    Places_End(tab->start.places);
    tab->start = (StartPage){ 0 };
}

internal void start_step(MapTab *tab) {
    App *a = tab->app;
    StartPage *page = &tab->start;
    if (tab->proj) {
        if (page->asked)
            start_over(tab);
        return;
    }
    if (start_to_ask(tab)) {
        page->asked = b_true;
        page->places = Places_Start(&a->places_known);
        a->dirty = b_true;
    }
    if (!page->places || !Places_Look(page->places, &a->places_known))
        return;
    /* who came first stands first, so that no other is pushed down by it */
    for (u32 i = 0; i < Places_Count(page->places); i++) {
        b32 there = !Places_At(page->places, i)->count;
        for (u32 k = 0; k < page->came_count; k++)
            there |= page->came[k] == i;
        if (!there)
            page->came[page->came_count++] = i;
    }
    a->dirty = b_true;
}

/* in how many milliseconds the page has something to do */
internal i64 start_waits(MapTab *tab) {
    if (start_to_ask(tab))
        return 1;
    return !tab->proj && tab->start.places && Places_Waiting(tab->start.places) ? 50 : 1000;
}

/* what the program is called: as the reader calls it, and its whole path if two are called the same */
internal String8 group_name(PlacesRun const *run, u32 of, Arena *arena) {
    String8 with = Places_At(run, of)->with, name = Str8PathBase(with), shown;
    for (u32 i = 0; i < Places_Count(run); i++)
        if (i != of && Str8Match(Str8PathBase(Places_At(run, i)->with), name))
            name = with;
    return Wire_TextForPeople(name, 80, arena, &shown) ? shown : Str8Lit("?");
}

/* as much of a text as there is room for, and a sign that there is more */
internal f32 text_within(Gfx *g, FontId font, f32 size, f32 x, f32 base, String8 text, f32 room, Color c) {
    String8 dots = Str8Lit("\xe2\x80\xa6");
    if (g->text_width(g->ctx, font, size, text) <= room)
        return g->text(g->ctx, font, size, x, base, text, c, 0);
    room -= g->text_width(g->ctx, font, size, dots);
    while (text.size && g->text_width(g->ctx, font, size, text) > room) {
        text.size--;
        while (text.size && (text.str[text.size] & 0xc0) == 0x80)
            text.size--; /* not inside a character */
    }
    if (!text.size)
        return 0;
    f32 w = g->text(g->ctx, font, size, x, base, text, c, 0);
    return w + g->text(g->ctx, font, size, x + w, base, dots, c, 0);
}

/* What a click does to a program that runs, or that will, stands in the row itself: a finger has no tooltip. It has its room
 * before the program's own words have theirs */
internal void place_row(App *a, PlaceRow const *row, f32 x, f32 base, f32 room, Color ink, Color dim, Color mark) {
    Gfx *g = a->gfx;
    f32 ui = a->density, fs = 12.5f * ui, right = x + room - 10 * ui;
    String8 does = row->opens == Opens_Attaches ? TR("attaches to it")
                   : row->opens == Opens_Starts ? TR("starts it")
                                                : Str8(0, 0);
    if (does.size) {
        f32 w = g->text_width(g->ctx, Font_Sans, fs, does);
        g->text(g->ctx, Font_Sans, fs, right - w, base, does, mark, 0);
        right -= w + 16 * ui;
    }
    f32 w = text_within(g, Font_Bold, 14 * ui, x, base, row->name, right - x, ink);
    x += w + 12 * ui;
    text_within(g, Font_Sans, fs, x, base, row->says, right - x, dim);
}

/* what one would type for the row under the pointer, whole, at the end of the page that is away from it */
internal void draw_command(App *a, String8 command, b32 at_top) {
    Gfx *g = a->gfx;
    f32 ui = a->density, fs = 12.5f * ui, lh = 18 * ui, room = g->w - 32 * ui;
    String8 lines[4];
    u32 count = 0;
    while (command.size && count < ArrayCount(lines)) {
        usize end = line_fits(g, fs, command, room);
        lines[count++] = Str8Prefix(command, end);
        command = Str8Skip(command, end + (end < command.size && command.str[end] == ' ' ? 1 : 0));
    }
    f32 h = count * lh + 12 * ui, y = at_top ? 0 : g->h - h;
    g->rect(g->ctx, 0, y, g->w, h, a->dark ? Rgb(0x0d1512) : Rgb(0xdce7e0));
    for (u32 i = 0; i < count; i++)
        g->text(g->ctx, Font_Sans, fs, 16 * ui, y + (i + 1) * lh, lines[i], a->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), 0);
}

/* ---- drawn ---- */

internal void draw_start(MapTab *tab) {
    App *a = tab->app;
    Gfx *g = a->gfx;
    f32 ui = a->density;
    Color ink = a->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = a->dark ? Rgb(0x90a69b) : Rgb(0x4b6156),
          mark = a->dark ? Rgb(0x6fc7a6) : Rgb(0x0f5c46);
    StartLaid l;
    start_lay(tab, g->w, g->h, &l);
    f32 x = l.x, y = l.y;
    f32 title_w = g->text(g->ctx, Font_Bold, 34 * ui, x, y, Str8Lit("lopan"), ink, 0);
    /* which lopan this is, small beside its name */
    g->text(g->ctx, Font_Sans, 14 * ui, x + title_w + 10 * ui, y, Str8Lit(LOPAN_VERSION), dim, 0);
    g->text(g->ctx, Font_Sans, 15 * ui, x, y + 30 * ui, TR("a map of a code base"), dim, 0);
    y += 84 * ui;
    g->text(g->ctx, Font_Bold, 14 * ui, x, y, Str8Lit("Ctrl+O"), ink, 0);
    g->text(g->ctx, Font_Sans, 14 * ui, x + 70 * ui, y, TR("open a project directory"), ink, 0);

    ArenaTemp t = ScratchGet(0, 0);
    StartItem const *over = a->hand == tab ? start_at(tab, &l, a->mx, a->my) : 0;
    for (u32 i = 0; i < l.count; i++) {
        StartItem const *it = &l.v[i];
        if (it->y > g->h || it->y + it->h < -20 * ui)
            continue;
        if (it == over)
            Gfx_Round(g, it->x - 10 * ui, it->y, l.room + 10 * ui, it->h, 0,
                      a->dark ? Rgba(0xffffff, 0.08f) : Rgba(0x000000, 0.07f));
        f32 base = it->y + it->h * 0.68f;
        switch (it->kind) {
        case Start_RecentHead:
            g->text(g->ctx, Font_Sans, 12 * ui, it->x, it->y, TR("recent"), dim, 0);
            break;
        case Start_Recent:
            recent_row(a, it->place, it->x, base, l.room, ink, dim);
            break;
        case Start_GroupHead: {
            /* a line down the group's side: these are that program's words, and not lopan's */
            f32 h = it->h + 28 * ui * Places_At(tab->start.places, it->group)->count;
            g->rect(g->ctx, it->x - 14 * ui, it->y - 12 * ui, 2 * ui, h + 12 * ui, mark);
            String8 name = group_name(tab->start.places, it->group, t.arena);
            text_within(g, Font_Sans, 12 * ui, it->x, it->y, Str8F(t.arena, TRF("from %.*s"), Str8Expand(name)), l.room,
                        dim);
        } break;
        case Start_Place:
            place_row(a, &Places_At(tab->start.places, it->group)->rows[it->row], it->x, base, l.room, ink, dim, mark);
            break;
        }
    }
    if (tab->refused_why_len)
        draw_refused(tab, x, l.list_end + 16 * ui);
    if (over && over->kind == Start_Place)
        draw_command(a, Places_At(tab->start.places, over->group)->rows[over->row].command, over->y > g->h - 100 * ui);
    ScratchRelease(t);
}

/* ---- the hand ----
 *
 * A click opens when it is let go, on the row where it began: with a finger the same movement moves the page */

internal void start_scroll(MapTab *tab, f32 to) {
    Pane *p = pane_of(tab->app, tab);
    if (!p)
        return;
    StartLaid l;
    start_lay(tab, p->w, p->h, &l);
    tab->start.scroll = Clamp(0, to, l.scroll_most);
}

internal void start_down(MapTab *tab, f32 x, f32 y) {
    StartPage *page = &tab->start;
    page->held = b_true;
    page->moved = b_false;
    page->from_x = x;
    page->from_y = y;
    page->from_scroll = page->scroll;
}

internal void start_move(MapTab *tab, f32 x, f32 y) {
    StartPage *page = &tab->start;
    if (!page->held)
        return;
    page->moved |= fabsf(x - page->from_x) + fabsf(y - page->from_y) > TAP_SLOP * tab->app->density;
    if (page->moved)
        start_scroll(tab, page->from_scroll + page->from_y - y);
}

internal void start_up(MapTab *tab, f32 x, f32 y) {
    StartPage *page = &tab->start;
    Pane *p = pane_of(tab->app, tab);
    b32 click = page->held && !page->moved && p;
    page->held = b_false;
    if (!click)
        return;
    StartLaid l;
    start_lay(tab, p->w, p->h, &l);
    StartItem const *it = start_at(tab, &l, x, y);
    if (it)
        open_project(tab, it->place);
}

internal void start_key(MapTab *tab, u32 key) {
    Pane *p = pane_of(tab->app, tab);
    f32 step = p ? p->h * 0.8f : 0, now = tab->start.scroll;
    if (key == VKey_PageDown || key == VKey_PageUp)
        start_scroll(tab, now + (key == VKey_PageDown ? step : -step));
    else if (key == VKey_Down || key == VKey_Up)
        start_scroll(tab, now + (key == VKey_Down ? 28 : -28) * tab->app->density);
    else if (key == VKey_Home || key == VKey_End)
        start_scroll(tab, key == VKey_End ? 1e6f : 0);
}
