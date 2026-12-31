/*
 * What of the window each map has. One map is seen, under the row of tabs if there is one; or two, side by side. Those two are a
 * pair until the user takes them apart: when either is in front, both are seen, and when a third one is, neither.
 *
 * One of the two is worked on (App.tab): keys go there, and it is the one that was clicked last. The pointer talks to the one it is
 * over; while a button is down, or fingers are, to the one where that began (App.hand).
 *
 * Part of app_sdl.c: included there, and not compiled by itself.
 */

#define PANE_GAP   6 /* between the two, in the settings' units: it can be dragged */
#define PANE_LEAST 0.2f

/* the pair, if both are open still */
internal b32 pair_of(App *a, MapTab **left, MapTab **right) {
    *left = tab_of(a, a->beside[0]);
    *right = tab_of(a, a->beside[1]);
    return *left && *right;
}

internal b32 paired(App *a, MapTab *tab) {
    MapTab *left, *right;
    return pair_of(a, &left, &right) && (tab == left || tab == right);
}

/* who is seen, and where */
internal void panes_lay(App *a) {
    f32 top = row_h(a), w = a->gfx->w, h = a->gfx->h - top;
    MapTab *left, *right;
    if (!pair_of(a, &left, &right) || (a->tab != left && a->tab != right)) {
        a->pane_count = 1;
        a->panes[0] = (Pane){ .tab = a->tab, .y = top, .w = w, .h = h };
        return;
    }
    f32 gap = Max(2, roundf(PANE_GAP * a->ui)), first = roundf((w - gap) * a->share);
    a->pane_count = 2;
    a->panes[0] = (Pane){ .tab = left, .y = top, .w = first, .h = h };
    a->panes[1] = (Pane){ .tab = right, .x = first + gap, .y = top, .w = w - gap - first, .h = h };
}

/* what that map has; 0: it isn't seen */
internal Pane *pane_of(App *a, MapTab *tab) {
    for (u32 i = 0; i < a->pane_count; i++)
        if (a->panes[i].tab == tab)
            return &a->panes[i];
    return 0;
}

/* the views are told, and the chat, which is about the one that is worked on */
internal void panes_say(App *a) {
    panes_lay(a);
    Talk_Show(a->talk, a->panes[0].tab->no, a->pane_count > 1 ? a->panes[1].tab->no : 0, a->tab->no);
    if (!pane_of(a, a->hand))
        a->hand = a->tab;
    a->dirty = b_true;
}

/* What each map says of itself to the others, as it is now: before one of them is drawn, works or gets a key. Nothing else goes
 * from one map to another in this window, but what one asks of another by a command (ViewCmd.map), and links (app_links.c) */
internal void maps_tell(App *a) {
    for (u32 i = 0; i < a->tab_count; i++)
        View_Tell(a->tabs[i]->view);
}

/* ---- two side by side ---- */

/* in the row they stand together, the left one first */
internal void pair_together(App *a) {
    MapTab *left, *right;
    if (!pair_of(a, &left, &right))
        return;
    u32 n = 0;
    MapTab *order[TABS_MOST];
    for (u32 i = 0; i < a->tab_count; i++) {
        if (a->tabs[i] == right)
            continue;
        order[n++] = a->tabs[i];
        if (a->tabs[i] == left)
            order[n++] = right;
    }
    MemCopy(a->tabs, order, sizeof(order[0]) * n);
}

internal void pair_make(App *a, MapTab *left, MapTab *right) {
    if (!left || !right || left == right)
        return;
    a->beside[0] = left->no;
    a->beside[1] = right->no;
    if (a->share <= 0)
        a->share = 0.5f;
    pair_together(a);
    if (a->tab != left && a->tab != right)
        tab_show(right);
    View_RoomShared(left->view);
    View_RoomShared(right->view);
    panes_say(a);
}

internal void pair_part(App *a) {
    a->beside[0] = a->beside[1] = 0;
    panes_say(a);
}

internal void pair_swap(App *a) {
    MapTab *left, *right;
    if (pair_of(a, &left, &right))
        pair_make(a, right, left);
}

/* ---- the pointer ---- */

/* the one a place in the window belongs to; between the two, or on the row: the nearer one */
internal Pane *pane_at(App *a, f32 x) {
    return a->pane_count > 1 && x >= a->panes[1].x ? &a->panes[1] : &a->panes[0];
}

/* the one the pointer talks to, being at x */
internal Pane *pane_hand(App *a, f32 x) {
    b32 holds = a->hand->proj && (a->finger_count || View_Dragged(a->hand->view));
    Pane *p = holds ? pane_of(a, a->hand) : 0;
    if (p)
        return p;
    p = pane_at(a, x);
    if (a->hand != p->tab) {
        if (a->hand->proj)
            View_MouseMove(a->hand->view, -1e6f, -1e6f); /* (nothing is lit there any more) */
        a->hand = p->tab;
    }
    return p;
}

/* a button goes down there: keys go to that map from now on. But the log, the chat and an agent's question, which stand on one of
 * them, are of the window: a click there changes nothing about who is worked on */
internal void pane_press(App *a, Pane *p, f32 x, f32 y) {
    MapTab *tab = p->tab;
    if (tab == a->tab || (tab->proj && View_OnTalk(tab->view, x, y)))
        return;
    tab_show(tab);
    a->hand = tab;
}

/* the gap between the two: taken, dragged, let go of. True: the event is its own */
internal b32 gap_press(App *a, f32 x, f32 y) {
    if (a->pane_count < 2 || y < a->panes[0].y || x < a->panes[0].w || x >= a->panes[1].x)
        return b_false;
    a->gap_held = b_true;
    return b_true;
}
internal b32 gap_move(App *a, f32 x) {
    if (!a->gap_held)
        return b_false;
    a->share = Clamp(PANE_LEAST, x / Max(a->gfx->w, 1), 1 - PANE_LEAST);
    panes_say(a);
    return b_true;
}
internal b32 gap_release(App *a) {
    b32 held = a->gap_held;
    a->gap_held = b_false;
    return held;
}
internal b32 on_gap(App *a) {
    return a->gap_held ||
           (a->pane_count > 1 && a->row.my >= a->panes[0].y && a->row.mx >= a->panes[0].w && a->row.mx < a->panes[1].x);
}

/* where something is typed, in the window: on the map worked on, or in the chat, which may stand on the other */
internal b32 caret_shown(App *a, f32 *x, f32 *y, f32 *w, f32 *h, f32 *cursor) {
    for (u32 i = 0; i < a->pane_count; i++) {
        Pane *p = &a->panes[i];
        if (p->tab->proj && View_CaretAt(p->tab->view, x, y, w, h, cursor)) {
            *x += p->x;
            *y += p->y;
            return b_true;
        }
    }
    return b_false;
}

/* what the maps that are seen lacked in the last frame, asked for (fetch_wanted). True: a script draws again */
internal b32 fetch_seen(App *a) {
    b32 any = b_false;
    for (u32 i = 0; i < a->pane_count; i++)
        any |= fetch_wanted(a->panes[i].tab);
    return any;
}

/* ---- drawn ---- */

/* one map in what it has of the window, whose corner is 0, 0 now */
internal void draw_pane(MapTab *tab) {
    App *a = tab->app;
    b32 card = card_due(tab);
    if (tab->proj) {
        View_Draw(tab->view, a->gfx, app_now(a));
        draw_working(tab);
    } else if (!card)
        draw_start(tab);
    if (card)
        draw_card(tab);
}

internal void draw_panes(App *a) {
    panes_lay(a);
    f32 all_h = a->gfx->h;
    b32 whole = a->pane_count == 1 && a->panes[0].h == all_h;
    for (u32 i = 0; i < a->pane_count; i++) {
        Pane *p = &a->panes[i];
        if (!whole)
            GfxSdl_Pane(a->gfx, (int)p->x, (int)p->y, (int)p->w, (int)p->h);
        if (a->pane_count > 1)
            a->gfx->rect(a->gfx->ctx, 0, 0, p->w, p->h, map_background(p->tab));
        draw_pane(p->tab);
    }
    if (whole)
        return;
    GfxSdl_WholeWindow(a->gfx);
    if (a->pane_count == 1)
        return;
    Gfx *g = a->gfx;
    Pane *left = &a->panes[0], *right = &a->panes[1], *p = pane_of(a, a->tab);
    Color line = a->dark ? Rgb(0x34493f) : Rgb(0x8aa497), mark = a->dark ? Rgb(0x6fc7a6) : Rgb(0x0f5c46);
    g->rect(g->ctx, left->w, left->y, right->x - left->w, left->h, on_gap(a) ? mark : line);
    g->rect(g->ctx, p->x, p->y, p->w, Max(2, roundf(2 * a->ui)), mark); /* keys go there */
}
