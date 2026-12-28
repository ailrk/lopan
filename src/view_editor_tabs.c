/*
 * The editor's tabs: a node that can be read by topics says which (an
 * attribute `tabs`, docs/remote.md), and each has pages of its own. Here
 * they are read off the node, one is opened, and their row is drawn. The
 * window stays on a topic from node to node, as far as they have it.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

typedef struct {
    String8 name, says; /* says: a few letters beside the name */
    u32 pages;
    b32 first; /* a window opened on the node opens here */
    b32 end;   /* it opens at its end, and stays there while the reader does */
    b32 panel; /* there is more to say about what is on it */
    b32 parts; /* and that is in parts */
    b32 tint;  /* its cells stand on a ground, a tone for each KEY */
    b32 aside; /* its titles stand beside what they are over, where there is room */
    b32 find;  /* the source can look through all of it */
} Tab;

/* a word among FLAGS, which are parted by spaces */
internal b32 tab_flag(String8 flags, String8 word) {
    while (flags.size) {
        if (Str8Match(Str8Eat(&flags, ' '), word))
            return b_true;
    }
    return b_false;
}

/* a line of `tabs`: NAME PAGES [SAYS [FLAGS]]. The fields unescaped in `arena`; false if it names nothing */
internal b32 tab_read(Arena *arena, String8 line, Tab *tab) {
    MemZero(tab, sizeof(*tab));
    tab->name = Str8Unescape(arena, Str8Eat(&line, '\t'));
    u64 pages = Str8ToU64(Str8Eat(&line, '\t'), 10);
    tab->pages = (u32)Clamp((u64)1, pages, (u64)0xffffffff);
    tab->says = Str8Unescape(arena, Str8Eat(&line, '\t'));
    String8 flags = Str8Unescape(arena, Str8Eat(&line, '\t'));
    tab->first = tab_flag(flags, Str8Lit("first"));
    tab->end = tab_flag(flags, Str8Lit("end"));
    tab->panel = tab_flag(flags, Str8Lit("panel"));
    tab->parts = tab->panel && tab_flag(flags, Str8Lit("parts"));
    tab->tint = tab_flag(flags, Str8Lit("tint"));
    tab->aside = tab_flag(flags, Str8Lit("aside"));
    tab->find = tab_flag(flags, Str8Lit("find"));
    return tab->name.size > 0 && tab->name.size <= sizeof(((EditorTab *)0)->name);
}

internal u32 tab_named(Tab const *tabs, u32 count, String8 name) {
    for (u32 i = 0; i < count; i++) {
        if (Str8Match(tabs[i].name, name))
            return i;
    }
    return NONE;
}

/* a node's tabs, in `arena`, in the order of their row; how many: 0 if it has none */
internal u32 tabs_read(String8 lines, Arena *arena, Tab **out) {
    *out = 0;
    if (!lines.size)
        return 0;
    u32 most = 1;
    for (usize i = 0; i < lines.size; i++)
        most += lines.str[i] == '\n';
    Tab *tabs = PushArray(arena, Tab, most);
    u32 count = 0;
    while (lines.size) {
        Tab tab;
        /* a name that was there already is no other topic: it could not be asked for */
        if (tab_read(arena, Str8Eat(&lines, '\n'), &tab) && tab_named(tabs, count, tab.name) == NONE)
            tabs[count++] = tab;
    }
    *out = tabs;
    return count;
}

internal u32 node_tabs(View *v, u32 node, Arena *arena, Tab **out) {
    b32 there = v->ix && node != NONE;
    return tabs_read(there ? Idx_Attr(v->ix, node, Str8Lit("tabs")) : Str8(0, 0), arena, out);
}

/* the tabs of the node the editor is on; gone from the map, those it had */
internal u32 editor_tabs(View *v, Arena *arena, Tab **out) {
    u32 node = Idx_Find(v->ix, editor_id(v));
    if (node != NONE)
        return node_tabs(v, node, arena, out);
    return tabs_read(Str8(v->editor.kept_tabs, v->editor.kept_tabs_len), arena, out);
}

/* the tab a window opened on the node opens on */
internal u32 tab_first(Tab const *tabs, u32 count) {
    for (u32 i = 0; i < count; i++) {
        if (tabs[i].first)
            return i;
    }
    return 0;
}

internal String8 editor_tab(View *v) {
    return Str8(v->editor.tab.name, v->editor.tab.name_len);
}

/* is there anything to open the editor for: tabs, or pages */
internal b32 node_opens(View *v, u32 node) {
    ArenaTemp t = ScratchGet(0, 0);
    Tab *tabs;
    b32 opens = node_tabs(v, node, t.arena, &tabs) > 0 || node_pages(v, node) > 0;
    ScratchRelease(t);
    return opens;
}

internal void tab_none(View *v) {
    panel_drop(v);
    MemZero(&v->editor.tab, sizeof(v->editor.tab));
}

/* what the editor knows of the tab it is on, as the node says it now */
internal void tab_take(View *v, Tab const *tab) {
    MemCopy(v->editor.tab.name, tab->name.str, tab->name.size);
    v->editor.tab.name_len = (u32)tab->name.size;
    v->editor.tab.end = tab->end;
    v->editor.tab.panel = tab->panel;
    v->editor.tab.parts = tab->parts;
    v->editor.tab.tint = tab->tint;
    v->editor.tab.aside = tab->aside;
    v->editor.tab.find = tab->find;
    if (!tab->panel && v->editor.panel.text.shown && !v->editor.gone) {
        if (v->editor.cell.in_panel)
            editor_value_drop(v);
        panel_drop(v);
    }
    if (v->editor.pager.ahead <= tab->pages)
        v->editor.pager.ahead = 0;
    v->editor.pager.pages = v->editor.find.all_len ? v->editor.find.all_pages : Max(tab->pages, v->editor.pager.ahead);
}

/* Tab `tab` of the node the editor is on, opened: at its page k, or where
 * it opens by itself (k 0: its first page, or its end). `most` 0: as many
 * pages as the index says it has. A link may know of one that came since:
 * that is asked for, and it is there if the source sends it. If not, the last
 * there is is shown (page_not_ahead) */
internal void tab_open_of(View *v, Tab const *tab, u32 k, u32 most) {
    editor_value_drop(v); /* another topic: a value being typed was for the one before */
    v->editor.find.all_len = 0;
    v->editor.pager.typing = b_false;
    if (!Str8Match(tab->name, editor_tab(v))) {
        panel_ask_anew(v);
        v->editor.text.across = 0;
    }
    v->editor.pager.ahead = most;
    tab_take(v, tab);
    if (!k)
        k = tab->end ? tab->pages : 1;
    pager_go(v, Min(k, v->editor.pager.pages));
}

internal void tab_open(View *v, Tab const *tab, u32 k) {
    tab_open_of(v, tab, k, 0);
}

/* the page a link led to isn't there: tabs_now goes to the last. False if none was awaited */
internal b32 page_not_ahead(View *v) {
    Pager *pager = &v->editor.pager;
    if (!pager->ahead || pager->k != pager->ahead)
        return b_false;
    pager->ahead = 0;
    pager->waiting = pager->again = b_false;
    return b_true;
}

/* the tab `by` places along the row, round at its ends; false if the node has no tabs at all */
internal b32 tab_step(View *v, i32 by) {
    ArenaTemp t = ScratchGet(0, 0);
    Tab *tabs;
    u32 count = editor_tabs(v, t.arena, &tabs);
    u32 at = tab_named(tabs, count, editor_tab(v));
    if (count > 1 && at != NONE)
        tab_open(v, &tabs[(at + count + (u32)by) % count], 0);
    ScratchRelease(t);
    return count > 0;
}

/* the tab of that name, opened (for scripts) */
internal void tab_go(View *v, String8 name) {
    ArenaTemp t = ScratchGet(0, 0);
    Tab *tabs;
    u32 count = editor_tabs(v, t.arena, &tabs);
    u32 at = tab_named(tabs, count, name);
    if (at != NONE && !Str8Match(name, editor_tab(v)))
        tab_open(v, &tabs[at], 0);
    ScratchRelease(t);
}

/* the tab of that place in the row, opened */
internal void tab_pick(View *v, u32 which) {
    ArenaTemp t = ScratchGet(0, 0);
    Tab *tabs;
    u32 count = editor_tabs(v, t.arena, &tabs);
    if (which < count && !Str8Match(tabs[which].name, editor_tab(v)))
        tab_open(v, &tabs[which], 0);
    ScratchRelease(t);
}

/* The node as it is now: the tab's pages may be others, and the tab itself
 * may have gone (then the one the node opens on). Said by whether it has tabs */
internal b32 tabs_now(View *v, u32 node) {
    ArenaTemp t = ScratchGet(0, 0);
    Tab *tabs;
    u32 count = node_tabs(v, node, t.arena, &tabs);
    if (count) {
        u32 at = tab_named(tabs, count, editor_tab(v));
        Pager *pager = &v->editor.pager;
        /* the page shown is the one read, though it may be asked for again just now (a new index does that) */
        b32 settled = !pager->waiting || pager->again;
        b32 own = !v->editor.find.all_len; /* a page of the tab's, not of what was found in it */
        /* (not from a page that a link led to before the index had it: the reader wants that one) */
        b32 follows = own && at != NONE && !pager->ahead && tabs[at].end && tabs[at].pages > pager->pages &&
                      pager->k == pager->pages && settled && editor_at_end(v, &v->editor.text);
        b32 fewer = own && at != NONE && pager->k > Max(tabs[at].pages, pager->ahead);
        if (at != NONE && !follows && !fewer) {
            tab_take(v, &tabs[at]);
        } else {
            /* the tab went; or there is a page more, and the reader was at the end of what there was; or
             * fewer than there were: the last there is */
            if (at == NONE)
                tab_open(v, &tabs[tab_first(tabs, count)], 0);
            else
                tab_open(v, &tabs[at], follows ? 0 : tabs[at].pages);
            pager->moved_on = b_true;
        }
    }
    ScratchRelease(t);
    return count > 0;
}

/* ---- drawing ---- */

/* The room for a name that is bold while it is the chosen one: as wide either way, so that nothing beside it moves
 * when another is chosen. The name begins at its left edge, where its first letters stand still */
internal f32 choice_width(View *v, f32 fs, String8 name) {
    Gfx *g = v->g;
    return Max(g->text_width(g->ctx, Font_Bold, fs, name), g->text_width(g->ctx, Font_Sans, fs, name));
}

/* a tab's place in the row: its name, and what is said beside it */
internal f32 tab_width(View *v, Tab const *tab) {
    Gfx *g = v->g;
    f32 w = choice_width(v, U(v, 12.5f), tab->name) + U(v, 24);
    if (tab->says.size)
        w += g->text_width(g->ctx, Font_Sans, U(v, 12), tab->says) + U(v, 6);
    return w;
}

/* The row of tabs, and right of them the pager if the tab has more than a
 * page. More than there is room for: the row is moved when the open one isn't
 * wholly in sight, so far that a piece of its neighbour is, too, and stands
 * still else. Two arrows at its end go to the one before and after */
internal void draw_tabs(View *v, Tab const *tabs, u32 count, f32 x, f32 y, f32 w) {
    Gfx *g = v->g;
    f32 h = U(v, EDITOR_TABS);
    u32 open = tab_named(tabs, count, editor_tab(v));
    g->rect(g->ctx, x, y, w, h, Fade(v->pal.panel_line, 0.18f));
    f32 right = x + w - U(v, 8);
    if (v->editor.pager.pages > 1)
        right = draw_pager(v, right + U(v, 6), y, h);

    f32 all = 0, open_at = 0, open_w = 0;
    for (u32 i = 0; i < count; i++) {
        f32 tw = tab_width(v, &tabs[i]);
        if (i == open) {
            open_at = all;
            open_w = tw;
        }
        all += tw;
    }
    f32 room = right - x;
    f32 bw = U(v, 20);
    b32 tight = all > room;
    if (tight) {
        room -= bw * 2;
        for (u32 k = 0; k < 2; k++) {
            f32 bx = x + room + bw * k;
            if (mouse_in(v, bx, y, bw, h))
                g->rect(g->ctx, bx, y, bw, h, v->pal.hover);
            g->text(g->ctx, Font_Bold, U(v, 14), bx + U(v, 7), y + h * 0.68f,
                    k ? Str8Lit("\xe2\x80\xba") : Str8Lit("\xe2\x80\xb9"), v->pal.dim, 0);
            hot_add(v, bx, y, bw, h, Hot_EditorTabStep, k);
        }
    }
    f32 moved = tight ? v->editor.tabs_moved : 0, beside = Min(U(v, 30), Max(0.0f, (room - open_w) / 2));
    if (open_at < moved)
        moved = open_at - beside;
    else if (open_at + open_w > moved + room)
        moved = open_at + open_w + beside - room;
    moved = v->editor.tabs_moved = tight ? Clamp(0.0f, moved, all - room) : 0;

    g->clip(g->ctx, x, y, room, h + 1);
    f32 tx = x - moved;
    for (u32 i = 0; i < count; i++) {
        b32 on = i == open;
        f32 tw = tab_width(v, &tabs[i]);
        f32 from = Max(tx, x), to = Min(tx + tw, x + room); /* as far as it is in sight */
        if (on) {
            g->rect(g->ctx, tx, y, tw, h + 1, v->pal.panel); /* open towards the page */
            g->rect(g->ctx, tx, y, 1, h, v->pal.panel_line);
            g->rect(g->ctx, tx + tw - 1, y, 1, h, v->pal.panel_line);
        } else if (to > from && mouse_in(v, from, y, to - from, h)) {
            g->rect(g->ctx, tx, y, tw, h, v->pal.hover);
        }
        f32 base = y + h * 0.67f;
        f32 nx = tx + U(v, 12);
        g->text(g->ctx, on ? Font_Bold : Font_Sans, U(v, 12.5f), nx, base, tabs[i].name, on ? v->pal.ink : v->pal.dim,
                0);
        nx += choice_width(v, U(v, 12.5f), tabs[i].name);
        if (tabs[i].says.size)
            g->text(g->ctx, Font_Sans, U(v, 12), nx + U(v, 6), base, tabs[i].says, Fade(v->pal.dim, 0.75f), 0);
        if (to > from)
            hot_add(v, from, y, to - from, h, Hot_EditorTab, i);
        tx += tw;
    }
    g->unclip(g->ctx);
    /* the line under the row, but for the open tab */
    f32 a = Clamp(x, x - moved + open_at, x + room), b = Clamp(x, x - moved + open_at + open_w, x + room);
    g->rect(g->ctx, x, y + h, a - x, 1, v->pal.panel_line);
    g->rect(g->ctx, b, y + h, x + w - b, 1, v->pal.panel_line);
}
