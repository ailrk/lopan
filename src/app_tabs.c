/*
 * The maps that are open in the window. Each has a slot, which is used again when its map is closed; so whoever remembers one
 * (a dialog, a line of the log) remembers its number, which is never given twice (tab_of).
 *
 * One is in front: what is typed and clicked goes to it. The others go on as if they were seen: their sources are looked at,
 * agents are heard and answered. They are only not drawn.
 *
 * Part of app_sdl.c: included there, and not compiled by itself.
 */

/* that map; 0: it is closed */
internal MapTab *tab_of(App *a, MapNo no) {
    MapTab *tab = &a->slots[no % TABS_MOST];
    return no && tab->no == no && !tab->closing ? tab : 0;
}

/* what the window's title says: the map in front */
internal void window_title(App *a) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 place = a->tab->proj ? Proj_PlaceSaid(t.arena, a->tab->place, b_true) : Str8(0, 0);
    if (a->window)
        SDL_SetWindowTitle(a->window,
                           place.size ? Str8CStr(t.arena, Str8F(t.arena, "%.*s - lopan", Str8Expand(place))) : "lopan");
    ScratchRelease(t);
}

/* A place for one more map, behind the others and with no project in it yet. 0: there are as many as can be */
internal MapTab *tab_add(App *a) {
    u32 slot = 0;
    while (slot < TABS_MOST && a->slots[slot].no)
        slot++;
    if (slot == TABS_MOST)
        return 0;
    MapTab *tab = &a->slots[slot];
    Arena *arena = ArenaAlloc(GB(1));
    *tab = (MapTab){ .app = a, .arena = arena, .wakes = a->wakes[slot] };
    tab->no = slot + TABS_MOST * ++a->tabs_made;
    tab->view = a->tab_count ? View_MakeBeside(a->tabs[0]->view) : View_Make();
    View_SetMapNo(tab->view, tab->no);
    tab->groups = OutMake();
    a->tabs[a->tab_count++] = tab;
    if (a->tab_count == 1)
        return tab;             /* (the window's settings are not there yet) */
    settings_apply(a, b_false); /* (the list of them, too, with what is kept on the disk by now) */
    look_begin(tab);
    if (a->tabs[0]->worker)
        worker_start(tab);
    return tab;
}

internal void tab_show(MapTab *tab) {
    App *a = tab->app;
    if (a->tab == tab)
        return;
    View_MouseCancel(a->tab->view); /* (what was held there is let go of) */
    a->finger_count = 0;
    a->pinching = a->press.held = b_false;
    a->before = a->tab->no;
    a->tab = tab;
    a->caret_in = -1;
    panes_say(a);
    agents_front(tab);
    window_title(a);
    a->dirty = b_true;
}

/* all that is its own given back, once nothing works for it any more */
internal void tab_free(MapTab *tab) {
    App *a = tab->app;
    worker_stop(tab);
    start_over(tab);
    agents_close(tab);
    if (tab->proj)
        proj_let_go(a, tab->proj);
    if (tab->layers)
        Layers_Release(tab->layers);
    View_Release(tab->view);
    if (tab->news_held)
        ArenaRelease(tab->news_held);
    if (tab->pins_was.arena)
        ArenaRelease(tab->pins_was.arena);
    ArenaRelease(tab->groups.arena);
    if (tab->says.arena)
        ArenaRelease(tab->says.arena);
    ArenaRelease(tab->arena);
    *tab = (MapTab){ 0 };
}

/* Those that were closed while something was still being done for them: an edit is written to its end, all else is let go of */
internal void tabs_closing(App *a) {
    for (u32 slot = 0; slot < TABS_MOST; slot++) {
        MapTab *tab = &a->slots[slot];
        if (!tab->closing)
            continue;
        job_let_go(tab);
        job_poll(tab);
        if (!tab->job)
            tab_free(tab);
    }
}

/* The last one leaves its place to the start screen; another goes, and the one beside it comes in front */
internal void tab_close(MapTab *tab) {
    App *a = tab->app;
    if (a->tab_count == 1 && !tab->job) {
        close_project(tab);
        return;
    }
    if (a->tab_count == 1) {
        tab_show(tab_add(a)); /* (nobody waits for what is under way: it ends out of sight) */
        View_TalkClear(tab->view);
        recent_load(a);
    }
    u32 at = 0;
    while (a->tabs[at] != tab)
        at++;
    if (a->tab == tab) {
        MapTab *left, *right; /* (the one that stood beside it is still seen) */
        if (pair_of(a, &left, &right) && (tab == left || tab == right))
            tab_show(tab == left ? right : left);
        else
            tab_show(a->tabs[at + 1 < a->tab_count ? at + 1 : at - 1]);
    }
    if (a->row.held == tab)
        a->row.held = 0;
    if (a->hand == tab)
        a->hand = a->tab;
    a->tab_count--;
    MemMove(a->tabs + at, a->tabs + at + 1, sizeof(a->tabs[0]) * (a->tab_count - at));
    tab->closing = b_true;
    panes_say(a); /* (one beside it has all the window now) */
    jobs_drop(tab, b_true);
    tabs_closing(a);
}
