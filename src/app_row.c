/*
 * The row of tabs over the map, one for each map that is open in the window, and the keys that are the window's and no map's.
 *
 * It is there from the second map on: with one, the window looks as if there were no such thing. The map in front has what is under
 * the row, and thinks that is the window (GfxSdl_Pane); so whatever comes with a place in it goes through pane_y.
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

/* a height in the window, as the map in front has it */
internal f32 pane_y(App *a, f32 y) {
    return y - row_h(a);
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

/* where each stands: all as wide as each other, and if there are too many, those around the one in front */
internal void row_lay(App *a) {
    Row *r = &a->row;
    f32 ui = a->ui, room = a->gfx->w - ROW_PLUS_W * ui, least = ROW_TAB_LEAST * ui;
    r->shown = Clamp(1, (u32)Max(room / least, 1), a->tab_count);
    r->tab_w = floorf(Min(ROW_TAB_MOST * ui, room / (f32)r->shown));
    u32 front = 0;
    while (a->tabs[front] != a->tab)
        front++;
    if (front < r->first)
        r->first = front;
    if (front >= r->first + r->shown)
        r->first = front + 1 - r->shown;
    r->first = Min(r->first, a->tab_count - r->shown);
    r->plus_x = r->tab_w * (f32)r->shown;
}

/* is an agent allowed to read a map that isn't seen? Its own sign stands on that map alone */
internal void row_tab(App *a, u32 at, f32 x) {
    Gfx *g = a->gfx;
    Row *r = &a->row;
    MapTab *tab = a->tabs[at];
    b32 front = tab == a->tab, over = !r->held && r->my < row_h(a) && r->my >= 0 && r->mx >= x && r->mx < x + r->tab_w;
    f32 ui = a->ui, h = row_h(a), fs = 13 * ui, pad = (r->tab_w > 2 * ROW_TAB_LEAST * ui ? 12 : 6) * ui,
        right = x + r->tab_w - pad;
    Color ink = a->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = a->dark ? Rgb(0x90a69b) : Rgb(0x4b6156),
          line = a->dark ? Rgb(0x34493f) : Rgb(0x8aa497), reads = a->dark ? Rgb(0x6fc7a6) : Rgb(0x0f5c46);
    if (front) {
        g->rect(g->ctx, x, 0, r->tab_w, h, map_background(tab));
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
    FontId font = front ? Font_Bold : Font_Sans;
    String8 name = tab_name(t.arena, tab);
    g->text(g->ctx, font, fs, x + pad, h * 0.64f, row_cut(g, t.arena, font, fs, name, right - x - pad),
            front ? ink : dim, 0);
    ScratchRelease(t);
}

internal void draw_row(App *a) {
    f32 h = row_h(a), ui = a->ui;
    if (h <= 0)
        return;
    Gfx *g = a->gfx;
    Row *r = &a->row;
    row_lay(a);
    Color line = a->dark ? Rgb(0x34493f) : Rgb(0x8aa497);
    g->rect(g->ctx, 0, 0, g->w, h, a->dark ? Rgb(0x15211c) : Rgb(0xc9d8cf));
    g->rect(g->ctx, 0, h - 1, g->w, 1, line);
    for (u32 i = 0; i < r->shown; i++)
        if (!r->moved || a->tabs[r->first + i] != r->held)
            row_tab(a, r->first + i, r->tab_w * (f32)i);
    for (u32 i = 0; i < r->shown && r->moved; i++) /* the one that is held goes with the pointer, over the others */
        if (a->tabs[r->first + i] == r->held)
            row_tab(a, r->first + i, Clamp(0, r->mx - r->grab, r->plus_x - r->tab_w));
    b32 over = r->my >= 0 && r->my < h && r->mx >= r->plus_x && r->mx < r->plus_x + ROW_PLUS_W * ui;
    Color ink = a->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = a->dark ? Rgb(0x90a69b) : Rgb(0x4b6156);
    g->text(g->ctx, Font_Sans, 18 * ui, r->plus_x + 12 * ui, h * 0.68f, Str8Lit("+"), over ? ink : dim, 0);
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
    u32 at = x >= 0 && r->tab_w > 0 ? (u32)(x / r->tab_w) : r->shown;
    return at < r->shown ? r->first + at : NODE_NONE;
}

/* true: the press was on the row, and is no map's */
internal b32 row_press(App *a, u32 button, f32 x, f32 y) {
    Row *r = &a->row;
    if (y >= row_h(a))
        return b_false;
    row_lay(a);
    u32 at = row_at(a, x);
    a->dirty = b_true;
    if (at == NODE_NONE) {
        if (button == VButton_Left && x < r->plus_x + ROW_PLUS_W * a->ui)
            tab_new(a);
        return b_true;
    }
    MapTab *tab = a->tabs[at];
    f32 in = x - r->tab_w * (f32)(at - r->first);
    b32 cross = r->tab_w > 2 * ROW_TAB_LEAST * a->ui && in >= r->tab_w - (ROW_CROSS_W + 4) * a->ui;
    if (button == VButton_Middle || (button == VButton_Left && cross)) {
        tab_close_asked(tab);
    } else if (button == VButton_Left) {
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
    a->dirty |= was_over || over;
    if (!r->held)
        return over;
    r->moved |= fabsf(x - r->from) > 6 * a->ui;
    f32 left = Clamp(0, x - r->grab, r->plus_x - r->tab_w);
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
    r->held = 0;
    r->moved = b_false;
    a->dirty = b_true;
    return b_true;
}
