/*
 * The row of tabs over the map, one for each map that is open in the window, and the keys that are the window's and no map's.
 *
 * It is there from the second map on: with one, the window looks as if there were no such thing. What is under it is the maps'
 * (app_panes.c).
 *
 * Part of app_sdl.c: included there, and not compiled by itself.
 */

#define ROW_H         34 /* these are in the settings' units, as the panels are */
#define ROW_TAB_MOST  210
#define ROW_TAB_LEAST 56
#define ROW_PLUS_W    34
#define ROW_CROSS_W   22

internal f32 row_h(App *a) {
    return a->tab_count > 1 ? roundf(ROW_H * a->ui) : 0;
}

/* ---- what stands on it ---- */

/* what the map was opened as, while that is still under way, too; empty: nothing was chosen yet */
internal String8 tab_place(MapTab *tab) {
    if (tab->proj)
        return tab->place;
    Job *j = job_modal(tab);
    return j ? j->root : Str8(0, 0);
}

/* the end of a path, so many of its names */
internal String8 path_end(String8 path, u32 names) {
    usize at = path.size;
    while (at && names) {
        at--;
        String8 after = Str8Skip(path, at + 1);
        if (!after.size || Str8HasPrefix(after, Str8Lit(" (")))
            continue; /* (`/` itself, or HOST:/, has no last name) */
        if (path.str[at] == '/' && --names == 0)
            return Str8Skip(path, at + 1);
    }
    return path;
}

/* Its folder or file, and the program that draws it if that isn't lopan. Where another reads the same, as much of the path before
 * it as tells the two apart */
internal String8 tab_name(Arena *arena, MapTab *tab) {
    App *a = tab->app;
    String8 place = tab_place(tab);
    if (!place.size)
        return TR("new");
    String8 whole = Proj_PlaceSaid(arena, place, b_true);
    u32 names = 1;
    for (u32 i = 0; i < a->tab_count; i++) {
        String8 other = tab_place(a->tabs[i]);
        if (a->tabs[i] == tab || !other.size || Str8Match(other, place))
            continue;
        other = Proj_PlaceSaid(arena, other, b_true);
        while (names < 32 && Str8Match(path_end(whole, names), path_end(other, names)))
            names++;
    }
    return path_end(whole, names);
}

/* so much of it as there is room for: of a name its beginning, of a path its end, which says which one it is */
internal String8 row_cut(Gfx *g, Arena *arena, FontId font, f32 fs, String8 s, f32 room) {
    if (g->text_width(g->ctx, font, fs, s) <= room)
        return s;
    char const *dots = "\xe2\x80\xa6";
    b32 path = Str8FindByte(s, '/') != STR8_NOT_FOUND;
    for (usize cut = 1; cut < s.size; cut++) {
        usize at = path ? cut : s.size - cut;
        if ((s.str[at] & 0xc0) == 0x80)
            continue; /* not inside a character */
        String8 said = path ? Str8F(arena, "%s%.*s", dots, Str8Expand(Str8Skip(s, at)))
                            : Str8F(arena, "%.*s%s", Str8Expand(Str8Prefix(s, at)), dots);
        if (g->text_width(g->ctx, font, fs, said) <= room)
            return said;
    }
    return Str8C(dots);
}

#define ROW_MORE_W 26 /* at either end: there are more that way */

/* Where each stands: all as wide as each other. If there are too many, so many as there is room for, and signs at the ends that
 * there are more. The one that comes in front comes into sight; else the row stays as the user moved it */
internal void row_lay(App *a) {
    Row *r = &a->row;
    f32 ui = a->ui, room = a->gfx->w - ROW_PLUS_W * ui, least = ROW_TAB_LEAST * ui, more = roundf(ROW_MORE_W * ui);
    b32 all = room / least >= (f32)a->tab_count;
    r->left = all ? 0 : more;
    room -= all ? 0 : 2 * more;
    r->shown = Clamp(1, (u32)Max(room / least, 1), a->tab_count);
    r->tab_w = floorf(Min(ROW_TAB_MOST * ui, room / (f32)r->shown));
    u32 front = 0;
    while (a->tabs[front] != a->tab)
        front++;
    if (r->laid_for != a->tab->no && front < r->first)
        r->first = front;
    if (r->laid_for != a->tab->no && front >= r->first + r->shown)
        r->first = front + 1 - r->shown;
    r->laid_for = a->tab->no;
    r->first = Min(r->first, a->tab_count - r->shown);
    r->plus_x = r->left * 2 + r->tab_w * (f32)r->shown;
}

/* so many tabs on, or back */
internal void row_go(App *a, i32 by) {
    Row *r = &a->row;
    row_lay(a);
    i32 last = (i32)(a->tab_count - r->shown);
    r->first = (u32)Clamp(0, (i32)r->first + by, last);
    a->dirty = b_true;
}

/* is an agent allowed to read a map that isn't seen? Its own sign stands on that map alone */
internal void row_tab(App *a, u32 at, f32 x) {
    Gfx *g = a->gfx;
    Row *r = &a->row;
    MapTab *tab = a->tabs[at];
    b32 works = tab == a->tab, front = pane_of(a, tab) != 0,
        over = !r->held && r->my < row_h(a) && r->my >= 0 && r->mx >= x && r->mx < x + r->tab_w;
    f32 ui = a->ui, h = row_h(a), fs = 13 * ui, pad = (r->tab_w > 2 * ROW_TAB_LEAST * ui ? 12 : 6) * ui,
        right = x + r->tab_w - pad;
    Color ink = a->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = a->dark ? Rgb(0x90a69b) : Rgb(0x4b6156),
          line = a->dark ? Rgb(0x34493f) : Rgb(0x8aa497), reads = a->dark ? Rgb(0x6fc7a6) : Rgb(0x0f5c46);
    if (front) {
        g->rect(g->ctx, x, 0, r->tab_w, h, map_background(tab));
        if (works)
            g->rect(g->ctx, x, 0, r->tab_w, Max(2, roundf(2 * ui)), reads);
    } else if (over) {
        g->rect(g->ctx, x, 0, r->tab_w, h - 1, a->dark ? Rgba(0xffffff, 0.06f) : Rgba(0x000000, 0.05f));
    }
    g->rect(g->ctx, x + r->tab_w - 1, 0, 1, h, line);
    if ((front || over) && r->tab_w > 2 * ROW_TAB_LEAST * ui) {
        f32 cx = x + r->tab_w - (ROW_CROSS_W + 4) * ui;
        b32 on = over && r->mx >= cx;
        g->text(g->ctx, Font_Sans, 15 * ui, cx + 6 * ui, h * 0.66f, Str8Lit("\xc3\x97"), on ? ink : dim, 0);
        right = cx;
    }
    if (!front && View_IsRead(tab->view)) {
        Gfx_Round(g, right - 7 * ui, (h - 7 * ui) / 2, 7 * ui, 7 * ui, 3.5f * ui, reads);
        right -= 12 * ui;
    }
    ArenaTemp t = ScratchGet(0, 0);
    FontId font = works ? Font_Bold : Font_Sans;
    String8 name = tab_name(t.arena, tab);
    g->text(g->ctx, font, fs, x + pad, h * 0.64f, row_cut(g, t.arena, font, fs, name, right - x - pad),
            front ? ink : dim, 0);
    ScratchRelease(t);
}

/* ---- the menu of a tab ---- */

typedef enum {
    Row_Beside, /* next to the one that is worked on */
    Row_Swap,
    Row_Part,
    Row_Close
} RowAct;

typedef struct {
    RowAct act;
    char const *said;
} RowItem;

/* what can be done with it; how many that is */
internal u32 row_items(App *a, MapTab *tab, RowItem *items) {
    u32 n = 0;
    if (paired(a, tab)) {
        items[n++] = (RowItem){ Row_Swap, TRF("Swap the two sides") };
        items[n++] = (RowItem){ Row_Part, TRF("Not side by side any more") };
    } else if (tab != a->tab) {
        items[n++] = (RowItem){ Row_Beside, TRF("Show beside the map you see") };
    }
    items[n++] = (RowItem){ Row_Close, TRF("Close") };
    return n;
}

#define ROW_MENU_W   260
#define ROW_MENU_ROW 28
#define ROW_ITEMS    4

/* which row of it is there; NODE_NONE: none */
internal u32 row_menu_at(App *a, f32 x, f32 y, u32 count) {
    Row *r = &a->row;
    f32 rh = ROW_MENU_ROW * a->ui, top = r->menu.y + 4 * a->ui;
    b32 on = x >= r->menu.x && x < r->menu.x + ROW_MENU_W * a->ui && y >= top && y < top + rh * (f32)count;
    return on ? (u32)((y - top) / rh) : NODE_NONE;
}

internal void draw_row_menu(App *a) {
    Row *r = &a->row;
    MapTab *tab = tab_of(a, r->menu.of);
    if (!tab)
        return;
    Gfx *g = a->gfx;
    RowItem items[ROW_ITEMS];
    u32 count = row_items(a, tab, items), at = row_menu_at(a, r->mx, r->my, count);
    f32 ui = a->ui, rh = ROW_MENU_ROW * ui, w = ROW_MENU_W * ui, h = rh * (f32)count + 8 * ui, x = r->menu.x,
        y = r->menu.y;
    Color ink = a->dark ? Rgb(0xe0eae5) : Rgb(0x13231d);
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, 0, a->dark ? Rgb(0x34493f) : Rgb(0x8aa497));
    Gfx_Round(g, x, y, w, h, 0, a->dark ? Rgb(0x15211c) : Rgb(0xfbfdfb));
    for (u32 i = 0; i < count; i++) {
        f32 ry = y + 4 * ui + rh * (f32)i;
        if (i == at)
            g->rect(g->ctx, x, ry, w, rh, a->dark ? Rgba(0xffffff, 0.08f) : Rgba(0x000000, 0.07f));
        g->text(g->ctx, Font_Sans, 13 * ui, x + 12 * ui, ry + rh * 0.66f, Str8C(items[i].said), ink, 0);
    }
}

internal void draw_row(App *a) {
    f32 h = row_h(a), ui = a->ui;
    if (h <= 0)
        return;
    GfxSdl_WholeWindow(a->gfx);
    Gfx *g = a->gfx;
    Row *r = &a->row;
    row_lay(a);
    Color line = a->dark ? Rgb(0x34493f) : Rgb(0x8aa497);
    g->rect(g->ctx, 0, 0, g->w, h, a->dark ? Rgb(0x15211c) : Rgb(0xc9d8cf));
    g->rect(g->ctx, 0, h - 1, g->w, 1, line);
    for (u32 i = 0; i < r->shown; i++)
        if (!r->moved || a->tabs[r->first + i] != r->held)
            row_tab(a, r->first + i, r->left + r->tab_w * (f32)i);
    for (u32 i = 0; i < r->shown && r->moved; i++) /* the one that is held goes with the pointer, over the others */
        if (a->tabs[r->first + i] == r->held)
            row_tab(a, r->first + i, Clamp(r->left, r->mx - r->grab, r->plus_x - r->left - r->tab_w));
    b32 over = r->my >= 0 && r->my < h && r->mx >= r->plus_x && r->mx < r->plus_x + ROW_PLUS_W * ui;
    Color ink = a->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = a->dark ? Rgb(0x90a69b) : Rgb(0x4b6156);
    g->text(g->ctx, Font_Sans, 18 * ui, r->plus_x + 12 * ui, h * 0.68f, Str8Lit("+"), over ? ink : dim, 0);
    for (u32 end = 0; end < 2 && r->left > 0; end++) { /* more that way: pale if there are none */
        f32 x = end ? r->plus_x - r->left : 0;
        b32 is = end ? r->first + r->shown < a->tab_count : r->first > 0;
        b32 on = is && r->my >= 0 && r->my < h && r->mx >= x && r->mx < x + r->left;
        g->text(g->ctx, Font_Bold, 17 * ui, x + 9 * ui, h * 0.66f,
                end ? Str8Lit("\xe2\x80\xba") : Str8Lit("\xe2\x80\xb9"),
                on   ? ink
                : is ? dim
                     : line,
                0);
    }
    if (r->held && r->drop) { /* it would stand there */
        f32 half = roundf(g->w / 2), at = r->drop == 1 ? 0 : half;
        g->rect(g->ctx, at, h, half, g->h - h, a->dark ? Rgba(0x6fc7a6, 0.22f) : Rgba(0x0f5c46, 0.18f));
    }
    draw_row_menu(a);
}

/* ---- one more, the next, and closing ---- */

internal void tab_new(App *a) {
    MapTab *tab = tab_add(a);
    if (tab)
        tab_show(tab);
    else
        View_Toast(a->tab->view, TR("no more maps fit into one window"), app_now(a));
}

internal void tab_step(App *a, i32 by) {
    u32 at = 0;
    while (a->tabs[at] != a->tab)
        at++;
    tab_show(a->tabs[(at + a->tab_count + (u32)by) % a->tab_count]);
}

/* Closed by the user. What is being written there would be lost: that is said first, and a second time closes it */
internal void tab_close_asked(MapTab *tab) {
    App *a = tab->app;
    f64 now = app_now(a);
    b32 again = a->close_asked == tab->no && now - a->close_asked_at < 5;
    if (!again && View_Writes(tab->view, a->tab_count == 1)) {
        a->close_asked = tab->no;
        a->close_asked_at = now;
        tab_show(tab);
        View_ToastBad(tab->view, TR("What you are writing is not sent or saved. Close again to drop it."), now);
        a->dirty = b_true;
        return;
    }
    a->close_asked = 0;
    tab_close(tab);
}

/* the keys that are the window's, wherever else one is typing. True: it was one */
internal b32 window_key(App *a, u32 key, u32 mods) {
    if (!(mods & VMod_Ctrl) || (mods & VMod_Alt))
        return b_false;
    b32 shift = (mods & VMod_Shift) != 0;
    if (key == VKey_Tab)
        tab_step(a, shift ? -1 : 1);
    else if (key == 't' && !shift)
        tab_new(a);
    else if (key == 'w' && !shift && (a->tab_count > 1 || a->tab->proj || a->tab->job))
        tab_close_asked(a->tab);
    else
        return b_false;
    a->dirty = b_true;
    return b_true;
}

/* ---- the pointer on it ---- */

/* which one is there; NODE_NONE: none */
internal u32 row_at(App *a, f32 x) {
    Row *r = &a->row;
    u32 at = x >= r->left && r->tab_w > 0 ? (u32)((x - r->left) / r->tab_w) : r->shown;
    return at < r->shown ? r->first + at : NODE_NONE;
}

/* a press while the menu of a tab is open: it does what the row under it says, or puts it away */
internal b32 row_menu_press(App *a, f32 x, f32 y) {
    MapTab *tab = tab_of(a, a->row.menu.of);
    a->row.menu.of = 0;
    if (!tab)
        return b_false;
    RowItem items[ROW_ITEMS];
    u32 count = row_items(a, tab, items), at = row_menu_at(a, x, y, count);
    a->dirty = b_true;
    if (at == NODE_NONE)
        return b_true;
    switch (items[at].act) {
    case Row_Beside:
        pair_make(a, a->tab, tab);
        break;
    case Row_Swap:
        pair_swap(a);
        break;
    case Row_Part:
        pair_part(a);
        break;
    case Row_Close:
        tab_close_asked(tab);
        break;
    }
    return b_true;
}

/* true: the press was on the row, and is no map's */
internal b32 row_press(App *a, u32 button, f32 x, f32 y) {
    Row *r = &a->row;
    if (row_menu_press(a, x, y))
        return b_true;
    if (y >= row_h(a))
        return b_false;
    row_lay(a);
    u32 at = row_at(a, x);
    a->dirty = b_true;
    if (at == NODE_NONE) {
        if (x < r->left)
            row_go(a, -1);
        else if (x < r->plus_x)
            row_go(a, 1);
        else if (button == VButton_Left && x < r->plus_x + ROW_PLUS_W * a->ui)
            tab_new(a);
        return b_true;
    }
    MapTab *tab = a->tabs[at];
    f32 in = x - r->left - r->tab_w * (f32)(at - r->first);
    b32 cross = r->tab_w > 2 * ROW_TAB_LEAST * a->ui && in >= r->tab_w - (ROW_CROSS_W + 4) * a->ui;
    if (button == VButton_Middle || (button == VButton_Left && cross)) {
        tab_close_asked(tab);
    } else if (button == VButton_Right) {
        r->menu.of = tab->no;
        r->menu.x = Clamp(0, x, Max(0, a->gfx->w - ROW_MENU_W * a->ui));
        r->menu.y = row_h(a);
    } else if (button == VButton_Left) {
        r->drop = 0;
        tab_show(tab);
        r->held = tab;
        r->grab = in;
        r->from = x;
        r->moved = b_false;
    }
    return b_true;
}

/* one that is held is moved among the others. True: the pointer is the row's */
internal b32 row_move(App *a, f32 x, f32 y) {
    Row *r = &a->row;
    b32 was_over = r->my < row_h(a), over = y < row_h(a);
    r->mx = x;
    r->my = y;
    a->dirty |= was_over || over || r->menu.of;
    if (!r->held)
        return over || r->menu.of;
    /* pulled down over the maps: it is to stand beside the one that was in front, or beside another that is seen */
    r->drop = y < 2 * row_h(a) || paired(a, r->held) ? 0 : x < a->gfx->w / 2 ? 1 : 2;
    r->moved |= fabsf(x - r->from) > 6 * a->ui;
    f32 left = Clamp(r->left, x - r->grab, r->plus_x - r->left - r->tab_w) - r->left;
    u32 to = r->first + (u32)((left + r->tab_w / 2) / r->tab_w), at = 0;
    while (at < a->tab_count && a->tabs[at] != r->held)
        at++;
    for (; r->moved && at < to && to < a->tab_count; at++)
        a->tabs[at] = a->tabs[at + 1];
    for (; r->moved && at > to && at < a->tab_count; at--)
        a->tabs[at] = a->tabs[at - 1];
    if (at < a->tab_count)
        a->tabs[at] = r->held;
    return b_true;
}

internal b32 row_release(App *a) {
    Row *r = &a->row;
    if (!r->held)
        return b_false;
    MapTab *other = tab_of(a, a->before);
    if (r->drop && other && other != r->held)
        pair_make(a, r->drop == 1 ? r->held : other, r->drop == 1 ? other : r->held);
    pair_together(a);
    r->drop = 0;
    r->held = 0;
    r->moved = b_false;
    a->dirty = b_true;
    return b_true;
}
