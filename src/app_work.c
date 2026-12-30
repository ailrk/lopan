/*
 * Slow work, away from the window. Part of app_sdl.c (included in place).
 *
 * A worker thread for each map, one job at a time in each. A job has two halves:
 *
 *   work   on the worker: the project and indexes, never the view
 *   done   on the main thread, when the work is over: the view
 *
 * While a job is under way the view reads nothing new from the project
 * (View_SetBusy), and commands that need the project wait their turn
 * (run_commands). The map can still be moved, searched and followed. The
 * worker wakes the main loop with an SDL event when it is done, so a
 * window asleep in SDL_WaitEventTimeout wakes for it.
 *
 * One thread for a map is enough: its jobs all touch its project, which is not made
 * to be shared, so they take turns anyway; what is slow inside a job (the
 * frontends) already runs in processes of its own, side by side.
 *
 * Opening a project is modal: a card turns over its map until it is open, and what is typed and clicked there goes nowhere.
 * But the window goes on: it can be closed, agents are heard. The rest is not modal: a small note at the top says what is
 * going on.
 *
 * Without threads (a script, a page) the work is done in place, at once. A script that has asked for the worker waits as if it
 * had none, where it would otherwise go on before its map is there.
 */

typedef struct Job Job;
struct Job {
    Job *next; /* one that waits for it */
    void (*work)(MapTab *tab, Job *j);
    void (*done)(MapTab *tab, Job *j);
    String8 label; /* said while it runs, after a moment; empty: nothing */
    b32 modal;
    b32 any_map;   /* waiting, it is still wanted when another project was opened meanwhile */
    b32 let_go;    /* quitting: its source is no longer waited for */
    b32 quiet;     /* a look: it asks for a frame only if it found something */
    Arena *arena;  /* the job's own strings */
    Project *proj; /* this and the next two: as they are when it begins (job_begin) */
    Layers *layers;
    Index *ix;  /* what the work made */
    Index *old; /* the index shown when it started: read, not changed */
    String8 root, grain, text, name, answer;
    f64 wx, wy;
    b32 ok, changed, flag;
    b32 halt;         /* pause_project: and what is shown is to stand still */
    b32 read_changed; /* the map is as it was, but what is being read of it is not */
    u64 t0, cost;     /* cost: what the work took here and at the source, not on the network */
    ProjView view;    /* what the window showed when it started (a look at a source elsewhere) */
    String8 *ids;     /* the files to fetch (fetch_wanted) */
    ProjOpening opening;
    b32 cut_anew;    /* the user picked this grain: what was selected (`name`) is looked for in the map that comes */
    b32 cut_back;    /* and went back to it */
    PageAsk ask;     /* what the editor asks for (page_ask) ... */
    PageAnswer page; /* ... and its answer */
    u32 id_count;
    /* for a link to another map (app_links.c) */
    u64 link_turn;
    u32 link_late, link_count;
    Address *link_at;
    LinkIs link_is;
    LinkWhere link_where;
    LinkPaths link_paths;
    MapNo link_on; /* what was clicked there (offer_picked), and what came of it */
    Offer link_offer;
    LinkDone link_done;
    FindAnswer found; /* what the source has (find_ask) */
    MapAsk map_ask;   /* an agent's question (ask_start) */
    Seen *seen;       /* what who asks has seen of the map */
    u32 ask_side;     /* whose it is, and when it was asked */
    u64 ask_key, ask_turn;
    AskPart part; /* and what its answer is a part of */
    Out undo, msg, now;
    Out rest; /* of a set that failed half way: what is not done */
};

internal Job *job_new(void (*work)(MapTab *, Job *), void (*done)(MapTab *, Job *), String8 label) {
    Arena *arena = ArenaAlloc(GB(1));
    Job *j = PushStruct(arena, Job);
    j->arena = arena;
    j->work = work;
    j->done = done;
    j->label = Str8Copy(arena, label);
    j->msg = OutMake();
    j->t0 = OS_NowMs();
    return j;
}

/* one that changes files says more: only it has what that is written into, as a page pays for each */
internal Job *job_edits(Job *j) {
    j->undo = OutMake();
    j->rest = OutMake();
    j->now = OutMake();
    return j;
}

internal void job_free(Job *j) {
    if (j->undo.arena) {
        ArenaRelease(j->undo.arena);
        ArenaRelease(j->rest.arena);
        ArenaRelease(j->now.arena);
    }
    ArenaRelease(j->msg.arena);
    ArenaRelease(j->arena);
}

/* ---- the worker ---- */

internal int SDLCALL worker_main(void *data) {
    MapTab *tab = data;
    SDL_LockMutex(tab->worker_lock);
    for (;;) {
        while (!tab->worker_has && !tab->worker_quit)
            SDL_WaitCondition(tab->worker_wake, tab->worker_lock);
        if (tab->worker_quit)
            break;
        tab->worker_has = b_false;
        Job *j = tab->job;
        SDL_UnlockMutex(tab->worker_lock);
        j->work(tab, j);
        __atomic_store_n(&tab->job_done, 1, __ATOMIC_RELEASE);
        SDL_Event wake = { 0 };
        wake.type = SDL_EVENT_USER;
        SDL_PushEvent(&wake);
        SDL_LockMutex(tab->worker_lock);
    }
    SDL_UnlockMutex(tab->worker_lock);
    ScratchThreadFree();
    return 0;
}

internal void worker_start(MapTab *tab) {
    tab->worker_lock = SDL_CreateMutex();
    tab->worker_wake = SDL_CreateCondition();
    if (tab->worker_lock && tab->worker_wake)
        tab->worker = SDL_CreateThread(worker_main, "lopan-work", tab);
}

/* ---- what the window shows meanwhile ---- */

/* twelve dots round a circle, the bright one going round once a second */
internal void spinner(App *a, f32 x, f32 y, f32 r, f32 dot, f64 t) {
    for (int i = 0; i < 12; i++) {
        f64 ang = i / 12.0 * 6.283185307;
        f64 phase = fmod(t - i / 12.0 + 10.0, 1.0);
        f32 alpha = (f32)(0.15 + 0.85 * (1.0 - phase));
        f32 dx = x + (f32)sin(ang) * r, dy = y - (f32)cos(ang) * r;
        Gfx_Round(a->gfx, dx - dot, dy - dot, dot * 2, dot * 2, dot,
                  a->dark ? Rgba(0x6fc7a6, alpha) : Rgba(0x0f5c46, alpha));
    }
}

/* The job that keeps the user from this map: under way, or waiting for its turn. 0: none. At the end of the program it is any */
internal Job *job_modal(MapTab *tab) {
    if (tab->job && (tab->job->modal || tab->app->quit))
        return tab->job;
    for (Job *j = tab->waiting; j; j = j->next)
        if (j->modal)
            return j;
    return 0;
}

internal Color map_background(MapTab *tab) {
    return tab->proj ? View_Background(tab->view) : (tab->app->dark ? Rgb(0x0d1512) : Rgb(0xdce7e0));
}

#define CARD_MS 150 /* what is over by then is not worth a card */

internal b32 card_due(MapTab *tab) {
    Job *j = job_modal(tab);
    return j && OS_NowMs() - j->t0 >= CARD_MS;
}

/* modal: the map (or the plain window) under a card that turns */
internal void draw_card(MapTab *tab) {
    Gfx *g = tab->app->gfx;
    f32 ui = tab->app->density;
    Job *j = job_modal(tab);
    f64 t = (f64)(OS_NowMs() - j->t0) / 1000;
    if (tab->proj)
        g->rect(g->ctx, 0, 0, g->w, g->h, tab->app->dark ? Rgba(0x000000, 0.35f) : Rgba(0xffffff, 0.35f));
    Color ink = tab->app->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = tab->app->dark ? Rgb(0x90a69b) : Rgb(0x4b6156);
    char const *stage = __atomic_load_n(&tab->busy_stage, __ATOMIC_RELAXED);
    char line2[96];
    int n2 = snprintf(line2, sizeof(line2), "%s", stage ? TrC(stage) : "");
    if (t >= 1)
        n2 += snprintf(line2 + n2, sizeof(line2) - (usize)n2, "%s%.0f s", n2 ? "  \xc2\xb7  " : "", t);
    f32 w1 = g->text_width(g->ctx, Font_Bold, 15 * ui, j->label),
        w2 = g->text_width(g->ctx, Font_Sans, 13 * ui, Str8(line2, (usize)n2));
    f32 cw = Max(w1, w2) + 104 * ui, ch = 76 * ui;
    f32 cx = g->w * 0.5f - cw * 0.5f, cy = g->h * 0.5f - ch * 0.5f;
    Gfx_Round(g, cx - 1, cy - 1, cw + 2, ch + 2, 0, tab->app->dark ? Rgb(0x34493f) : Rgb(0x8aa497));
    Gfx_Round(g, cx, cy, cw, ch, 0, tab->app->dark ? Rgb(0x15211c) : Rgb(0xfbfdfb));
    spinner(tab->app, cx + 38 * ui, cy + ch * 0.5f, 13 * ui, 2.6f * ui, t);
    f32 tx = cx + 72 * ui;
    g->text(g->ctx, Font_Bold, 15 * ui, tx, cy + 32 * ui, j->label, ink, 0);
    if (n2)
        g->text(g->ctx, Font_Sans, 13 * ui, tx, cy + 54 * ui, Str8(line2, (usize)n2), dim, 0);
}

/* where nothing would turn it (a page has no threads): one still picture, before the work */
internal void card_alone(MapTab *tab) {
    App *a = tab->app;
    Gfx *g = a->gfx;
    GfxSdl_Begin(g, map_background(tab));
    if (tab->proj)
        View_Draw(tab->view, g, app_now(a));
    draw_card(tab);
    GfxSdl_End(g);
    SDL_RenderPresent(a->renderer);
}

/* not modal: a small note at the top of the map, once it has taken a moment */
internal void draw_working(MapTab *tab) {
    Job *j = tab->job;
    if (!j || job_modal(tab) || !j->label.size)
        return;
    f64 t = app_now(tab->app) - tab->job_t0;
    if (t < 0.3)
        return;
    Gfx *g = tab->app->gfx;
    f32 ui = tab->app->density;
    char text[96];
    int n = snprintf(text, sizeof(text), "%.*s", (int)Min(j->label.size, 60), (char *)j->label.str);
    if (t >= 1)
        n += snprintf(text + n, sizeof(text) - (usize)n, TRF("  \xc2\xb7  %.0f s"), t);
    f32 tw = g->text_width(g->ctx, Font_Sans, 13 * ui, Str8(text, (usize)n));
    f32 w = tw + 46 * ui, h = 30 * ui, x = g->w * 0.5f - w * 0.5f, y = 14 * ui;
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, 0, tab->app->dark ? Rgb(0x34493f) : Rgb(0x8aa497));
    Gfx_Round(g, x, y, w, h, 0, tab->app->dark ? Rgb(0x15211c) : Rgb(0xfbfdfb));
    spinner(tab->app, x + 17 * ui, y + h * 0.5f, 6.5f * ui, 1.4f * ui, t);
    g->text(g->ctx, Font_Sans, 13 * ui, x + 32 * ui, y + h * 0.66f, Str8(text, (usize)n),
            tab->app->dark ? Rgb(0xc3d0c9) : Rgb(0x33453d), 0);
}

/* ---- starting, waiting, finishing ----
 *
 * A job that is started while another is under way waits for its turn. These are few: what the view asks for, and needs the
 * project, is not even taken from it then (needs_project) */

internal void job_begin(MapTab *tab, Job *j);
internal void open_work(MapTab *tab, Job *j);
internal void open_unwanted(MapTab *tab, Job *j);

/* those that wait, let go of; `all`: also what any map would do for */
internal void jobs_drop(MapTab *tab, b32 all) {
    Job *kept = 0, **last = &kept;
    for (Job *j = tab->waiting, *next; j; j = next) {
        next = j->next;
        j->next = 0;
        if (all || !j->any_map) {
            job_free(j);
        } else {
            *last = j;
            last = &j->next;
        }
    }
    tab->waiting = kept;
}

internal void job_finish(MapTab *tab) {
    Job *j = tab->job;
    tab->job = 0;
    View_SetBusy(tab->view, b_false);
    if (tab->closing && j->work == open_work)
        open_unwanted(tab, j);
    else
        j->done(tab, j);
    /* (a frame drawn meanwhile did without the texts that are not here yet: file_text, fetch_wanted) */
    if (!j->quiet || tab->drew_at_work)
        tab->app->dirty = b_true;
    tab->drew_at_work = b_false;
    job_free(j);
    if (tab->app->quit)
        jobs_drop(tab, b_true);
    Job *next = tab->waiting;
    if (next && !tab->job) { /* (what is over may have begun one itself) */
        tab->waiting = next->next;
        job_begin(tab, next);
    }
}

#define QUIT_EDIT_MS 10000

/* Quitting, or its map is closed: a source that went quiet is not waited for. But an edit is, while it is written: for good if a lopan of ours writes it
 * here, else for a while */
internal void job_let_go(MapTab *tab) {
    if (!tab->end_ms)
        tab->end_ms = OS_NowMs();
    if (!tab->job || tab->job->let_go)
        return;
    Project *p = __atomic_load_n(&tab->job->proj, __ATOMIC_ACQUIRE);
    b32 edits = tab->job->undo.arena != 0;
    if (edits && (Proj_WrittenHere(p) || OS_NowMs() - tab->end_ms < QUIT_EDIT_MS))
        return;
    tab->job->let_go = b_true;
    Proj_Interrupt(p);
    Proj_InterruptOpening(&tab->job->opening); /* nor one that is quiet while it is opened */
}

/* Shift, Ctrl and the like at an event. SDL_GetModState has them as they are by now: after a slow frame a key and its Ctrl have
 * both been let go of when the key is handled. 0: every event is handled, and so it is right */
internal void mods_follow(App *a, SDL_Event const *e) {
    if (!e)
        a->mods = SDL_GetModState();
    else if (e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_KEY_UP)
        a->mods = e->key.mod;
}

internal b32 is_quit_key(SDL_Event const *e) {
    return e->type == SDL_EVENT_KEY_DOWN && e->key.key == SDLK_Q && (e->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI));
}

internal b32 script_waits(App *a) {
    return a->scripted && !a->goes_on;
}

/* The job under way, to its end. Only a script waits so: a window goes on meanwhile (app_loop) */
internal void job_wait(MapTab *tab) {
    while (tab->job && tab->worker && !__atomic_load_n(&tab->job_done, __ATOMIC_ACQUIRE))
        SDL_Delay(1);
    if (tab->job)
        job_finish(tab);
}

internal void job_poll(MapTab *tab) {
    if (tab->job && __atomic_load_n(&tab->job_done, __ATOMIC_ACQUIRE))
        job_finish(tab);
}

internal void job_begin(MapTab *tab, Job *j) {
    j->next = 0;
    j->proj = tab->proj;
    j->layers = tab->layers;
    j->old = View_Index(tab->view);
    tab->job = j;
    tab->job_t0 = app_now(tab->app);
    busy_stage(tab, 0);
    __atomic_store_n(&tab->job_done, 0, __ATOMIC_RELEASE);
    View_SetBusy(tab->view, b_true);
    if (!tab->worker) {
        if (j->modal && !tab->app->scripted)
            card_alone(tab);
        j->work(tab, j);
        job_finish(tab);
        return;
    }
    SDL_LockMutex(tab->worker_lock);
    tab->worker_has = b_true;
    SDL_SignalCondition(tab->worker_wake);
    SDL_UnlockMutex(tab->worker_lock);
    if (!j->quiet) /* (else nothing is said of it) */
        tab->app->dirty = b_true;
    if (j->modal && script_waits(tab->app))
        job_wait(tab); /* its next command is about what comes */
}

internal void job_start(MapTab *tab, Job *j) {
    if (tab->job && script_waits(tab->app))
        job_wait(tab);
    if (!tab->job) {
        job_begin(tab, j);
        return;
    }
    Job **last = &tab->waiting;
    while (*last)
        last = &(*last)->next;
    *last = j;
    tab->app->dirty = b_true;
}

internal void worker_stop(MapTab *tab) {
    if (!tab->worker)
        return;
    job_wait(tab);
    SDL_LockMutex(tab->worker_lock);
    tab->worker_quit = b_true;
    SDL_SignalCondition(tab->worker_wake);
    SDL_UnlockMutex(tab->worker_lock);
    SDL_WaitThread(tab->worker, 0);
    tab->worker = 0;
    SDL_DestroyCondition(tab->worker_wake);
    SDL_DestroyMutex(tab->worker_lock);
    tab->worker_wake = 0;
    tab->worker_lock = 0;
}

/* commands that need the project wait while a job has it */
internal b32 needs_project(ViewCmdKind k) {
    switch (k) {
    case VCmd_Export:
    case VCmd_Rescan:
    case VCmd_Op:
    case VCmd_Undo:
    case VCmd_Redo:
    case VCmd_Grain:
    case VCmd_Layer:
    case VCmd_Group:
    case VCmd_Label:
    case VCmd_Pause:
    case VCmd_Page:
    case VCmd_Panel:
    case VCmd_Find:
    case VCmd_Arrange:
    case VCmd_CloseProject:
        return b_true;
    default:
        return b_false;
    }
}

/* ---- opening ---- */

/* a project that could not be opened: said over the map that is open, or on the start screen, and where the command
 * was typed (a script shows nothing) */
internal void open_refused(MapTab *tab, String8 place, String8 why) {
    if (tab->proj) {
        View_Toast(tab->view, why, app_now(tab->app));
    } else {
        tab->refused_place_len = (u32)Min(place.size, sizeof(tab->refused_place));
        MemCopy(tab->refused_place, place.str, tab->refused_place_len);
        tab->refused_why_len = (u32)Min(why.size, sizeof(tab->refused_why));
        while (tab->refused_why_len < why.size && tab->refused_why_len &&
               (why.str[tab->refused_why_len] & 0xc0) == 0x80)
            tab->refused_why_len--; /* not inside a character */
        MemCopy(tab->refused_why, why.str, tab->refused_why_len);
    }
    fprintf(stderr, "lopan: %.*s\n", Str8Expand(why));
}

/* a project and the program that serves it, let go of: that may take seconds to end (OS_ProcStop), and nobody waits for it */
typedef struct {
    App *app;
    Project *proj;
} Closing;

internal int SDLCALL closing_main(void *data) {
    Closing c = *(Closing *)data;
    SDL_free(data);
    Proj_Close(c.proj);
    ScratchThreadFree();
    SDL_AddAtomicInt(&c.app->closing, -1); /* the last of it: the program may end now */
    return 0;
}

internal void proj_let_go(App *a, Project *p) {
    /* (what a call answers knows of one thread only) */
    Closing *c = a->scripted || Code_InHere ? 0 : SDL_malloc(sizeof(Closing));
    if (c) {
        *c = (Closing){ .app = a, .proj = p };
        SDL_AddAtomicInt(&a->closing, 1);
        SDL_Thread *thread = SDL_CreateThread(closing_main, "lopan-close", c);
        if (thread) {
            SDL_DetachThread(thread);
            return;
        }
        SDL_AddAtomicInt(&a->closing, -1);
        SDL_free(c);
    }
    Proj_Close(p);
}

/* the map is there at the grain the user picked, or could not be made so (`came`) */
internal void cut_done(MapTab *tab, Job *j, b32 came) {
    if (came) {
        char msg[120];
        int n = snprintf(msg, sizeof(msg), TRF("detail: %.*s"), Str8Expand(j->grain));
        View_Toast(tab->view, Str8(msg, n), app_now(tab->app));
    }
    if (!View_GrainCame(tab->view, j->name) && j->name.size && !j->cut_back)
        View_SetChosen(tab->view, j->name);
}

internal void open_work(MapTab *tab, Job *j) {
    busy_stage(tab, "reading the files");
    String8 with, host, dir;
    Project *p;
    if (Proj_PlaceIsRemote(j->root, &with, &host, &dir)) {
        /* served by a source, here or on another machine (docs/remote.md); why not, in j->answer */
        p = Proj_OpenRemote(with, host, dir, j->grain, Proj_Quiet, &j->opening, j->arena, &j->answer);
    } else {
        /* asked for as one elsewhere is, of a lopan-code started for it, or by a call where that is linked in */
        p = Proj_OpenHere(j->root, j->grain, Proj_Quiet, &j->opening, j->arena, &j->answer);
    }
    /* the window reads it meanwhile, if it is closed now (job_let_go) */
    __atomic_store_n(&j->proj, p, __ATOMIC_RELEASE);
    if (!p)
        return; /* gone since it was chosen: open_done says so */
    j->layers = Layers_Load(j->proj);
    j->ix = build_index(tab, j->proj, j->layers, b_true, Str8(0, 0), 0, 0, 0, &j->msg, 0);
}

/* its map was closed before it was there */
internal void open_unwanted(MapTab *tab, Job *j) {
    if (!j->proj)
        return;
    Idx_Release(j->ix);
    if (j->layers)
        Layers_Release(j->layers);
    proj_let_go(tab->app, j->proj);
}

internal void open_done(MapTab *tab, Job *j) {
    if (!j->proj) {
        if (j->cut_anew)
            cut_done(tab, j, b_false);
        open_refused(tab, j->root, j->answer.size ? j->answer : TR("not a directory"));
        return;
    }
    String8 real = Str8Copy(tab->arena, j->root);
    Project *old = tab->proj;
    Layers *old_layers = tab->layers;
    String8 was = old ? opened_as(tab) : Str8(0, 0);
    jobs_drop(tab, b_false); /* (they were for the map that goes) */
    tab->layers_on_count = tab->layers_there_count = 0;
    tab->layer_awaited = Str8(0, 0);
    tab->proj = j->proj;
    b32 same = Str8Match(was, opened_as(tab));
    if (!same) {
        tab->place =
            real; /* (the same opened again is asked for as its source answered: the reader's words are kept) */
        View_PageGo(tab->view, Str8Lit("close")); /* what is read there is of the project that goes */
    } else {
        View_SamePlace(tab->view, Str8Match(j->grain, tab->grain));
    }
    {
        /* how the map is named to the user when an agent asks to read it: as they opened it */
        ArenaTemp t = ScratchGet(0, 0);
        String8 with = Str8(0, 0), place = Str8Copy(t.arena, tab->place);
        if (Proj_PlaceIsRemote(place, &with, 0, 0) && with.size)
            Str8Eat(&place, '\t');
        for (usize i = 0; i < place.size; i++) /* (between them the arguments for the source) */
            if (place.str[i] == '\t')
                place.str[i] = ' ';
        View_SetPlace(tab->view, place, with);
        halts_apply(tab);
        ScratchRelease(t);
    }
    tab->layers = j->layers;
    {
        ArenaTemp t = ScratchGet(0, 0);
        String8 path = Proj_DataPath(tab->proj, t.arena, "searched");
        View_SetSearched(tab->view, path.size ? OS_FileRead(t.arena, path) : Str8(0, 0));
        path = Proj_DataPath(tab->proj, t.arena, "pins");
        pins_show(tab, path.size ? OS_FileRead(t.arena, path) : Str8(0, 0));
        ScratchRelease(t);
    }
    String8 chosen = same ? Str8Copy(j->arena, View_Selection(tab->view)) : Str8(0, 0);
    if (!same && tab->app->tab_count == 1) /* (else it is of the other maps, too) */
        View_TalkClear(tab->view);
    View_SetIndex(tab->view, tab->proj, j->ix, app_now(tab->app)); /* lets go of the old index */
    if (chosen.size)
        View_Select(tab->view, chosen); /* what was selected before its source ended still is */
    if (old)
        proj_let_go(tab->app, old);
    if (old_layers)
        Layers_Release(old_layers);
    /* F5 after what served it had ended: what was done to its files can still be undone (each is held against what the
     * file is by then), at any detail level. Not of a source of anything else: a program that runs again is another one */
    if (!same || !(Proj_Can(tab->proj) & Source_Files))
        tab->undo_count = tab->redo_count = 0;
    recent_add(tab->app, real, Str8Match(real, tab->passing));
    if (tab->app->tab == tab)
        window_title(tab->app);
    /* a source's own grains, if it has them; the one shown is one of them */
    String8 grains = Proj_Grains(tab->proj);
    View_SetGrains(tab->view, grains);
    View_SetGrainsMissing(tab->view, Proj_GrainsMissing(tab->proj));
    tab->grain = Str8Copy(tab->arena, j->grain);
    if (grains.size) {
        b32 known = b_false;
        for (String8 rest = grains; rest.size && !known;)
            known = Str8Match(Str8Eat(&rest, ' '), tab->grain);
        if (!known) {
            String8 rest = grains;
            tab->grain = Str8Copy(tab->arena, Str8Eat(&rest, ' '));
        }
    }
    View_SetGrain(tab->view, tab->grain);
    View_SetCan(tab->view, Proj_Can(tab->proj));
    agents_open(tab); /* what other programs say from now on (what they said before is history) */
    tab->next_refresh = OS_NowMs() + REFRESH_MS;
    /* the first look comes in its time: what one costs at this source isn't known yet */
    tab->looked_at = OS_NowMs();
    tab->look_cost = REFRESH_MS / 10;
    tab->sel_told = 0;
    tab->link_late = 0;
    tab->files_of = 0;
    if (j->cut_anew)
        cut_done(tab, j, b_true);
}

/* The old project stays on screen, under the card, until the new one is ready. A grain nobody just picked: empty. `cut`: the job
 * that found that the source must be opened again for the grain it was to have */
internal void open_project_as(MapTab *tab, String8 dir, String8 grain, Job const *cut) {
    /* on another machine: as written (host:path); it is looked at there */
    b32 remote = Proj_PlaceIsRemote(dir, 0, 0, 0);
    String8 real = remote ? Str8Copy(tab->arena, dir) : OS_RealPath(tab->arena, dir);
    tab->refused_why_len = 0;
    if (!remote && (!real.size || OS_StatPath(real).kind != OS_Kind_Dir)) {
        if (cut)
            cut_done(tab, (Job *)cut, b_false);
        open_refused(tab, dir, TR("not a directory"));
        return;
    }
    String8 label = cut ? cut->label
                        : Str8F(tab->arena, TRF("opening %.*s"), Str8Expand(Proj_PlaceSaid(tab->arena, real, b_false)));
    Job *j = job_new(open_work, open_done, label);
    j->modal = j->any_map = b_true;
    j->root = Str8Copy(j->arena, real);
    j->grain = Str8Copy(j->arena, grain.size ? grain : grain_to_open(tab->app, real));
    if (cut) {
        j->t0 = cut->t0; /* one wait for the user, and one card */
        j->cut_anew = b_true;
        j->cut_back = cut->cut_back;
        j->name = Str8Copy(j->arena, cut->name);
    }
    job_start(tab, j);
}

/* ---- another grain ----
 *
 * A source that keeps its state cuts itself another way on its connection, and the map is made again from it. Else (lopan on
 * disk, a source that does not know grain) it is opened again */

internal void grain_work(MapTab *tab, Job *j) {
    j->ok = Proj_SetGrain(j->proj, j->grain, j->name, &j->view);
    if (!j->ok)
        return;
    busy_stage(tab, "building the map");
    j->ix = build_index(tab, j->proj, j->layers, b_true, Str8(0, 0), 0, 0, 0, &j->msg, 0);
}

internal void grain_done(MapTab *tab, Job *j) {
    if (!j->ok) {
        if (!tab->app->quit && !tab->closing)
            open_project_as(tab, j->root, j->grain, j);
        return;
    }
    tab->grain = Str8Copy(tab->arena, j->grain);
    View_CutAnew(tab->view);
    View_SetIndex(tab->view, tab->proj, j->ix, app_now(tab->app)); /* the same project: nothing to close */
    View_SetGrain(tab->view, tab->grain);
    if (!(Proj_Can(tab->proj) & Source_Files)) /* (an undo of files says whole files, at any detail level) */
        tab->undo_count = tab->redo_count = 0;
    tab->next_refresh = OS_NowMs() + REFRESH_MS;
    cut_done(tab, j, b_true);
}

/* The same project, cut at another grain. What was selected stays selected, or
 * where it is now is lit (view_lit.c); and the grain is kept for the next time. */
internal void cmd_grain(MapTab *tab, String8 grain) {
    String8 root = opened_as(tab);
    String8 said = Str8F(tab->arena, TRF("indexing %.*s by %s"), Str8Expand(Proj_PlaceSaid(tab->arena, root, b_false)),
                         grain_said(tab, grain));
    Job *j = job_new(grain_work, grain_done, said);
    j->modal = b_true;
    j->root = Str8Copy(j->arena, root);
    j->grain = Str8Copy(j->arena, grain);
    j->cut_back = View_CutFor(tab->view).size > 0; /* the reader goes back ([) to what they saw at that grain */
    String8 chosen = j->cut_back ? View_CutFor(tab->view) : View_Selection(tab->view);
    if (!chosen.size) /* nothing since the last grain: still what was selected before that */
        chosen = View_Chosen(tab->view);
    j->name = Str8Copy(j->arena, chosen);
    /* with what the window shows now: the selection may be a moment old, and not yet told */
    ProjView *v = &j->view;
    View_Viewport(tab->view, &v->x0, &v->y0, &v->x1, &v->y1, &v->scale, &v->open_px);
    v->selection = Str8Copy(j->arena, View_Selection(tab->view));
    grain_keep(tab->app, tab->place, root, grain);
    job_start(tab, j);
}

internal void open_project(MapTab *tab, String8 dir) {
    open_project_as(tab, dir, Str8(0, 0), 0);
}

/* ---- refreshing: what changed on disk ---- */

internal void refresh_done(MapTab *tab, Job *j) {
    u64 took = OS_NowMs() - j->t0;
    /* a slow look is not repeated at once */
    tab->looked_at = OS_NowMs();
    tab->look_cost = j->cost;
    tab->next_refresh = tab->looked_at + Max(REFRESH_MS, j->cost * 10);
    if (j->read_changed)
        View_ReadChanged(tab->view);
    if (!j->changed)
        return;
    View_SetIndex(tab->view, tab->proj, j->ix, app_now(tab->app));
    if (OS_Env("LOPAN_DEBUG").size)
        OS_EPrintF("refresh %llu ms (read %u files), in all %llu ms\n", (unsigned long long)Proj_LastMs(tab->proj),
                   Proj_LastParsed(tab->proj), (unsigned long long)took);
    if (!j->ok)
        return; /* what changed at the source did not come: the map is the one from before, and no update */
    if (Proj_OnlyShown(tab->proj))
        return; /* (a layer turned on: nothing was changed) */
    char text[200];
    u32 read = Proj_LastParsed(tab->proj);
    int n;
    if (!(Proj_Can(tab->proj) & Source_Files)) {
        /* a map that is not of files: how many were read says nothing there (a heap, a cluster, a plan) */
        n = snprintf(text, sizeof(text), TRF("updated in %llu ms  \xc2\xb7  c to see what changed"),
                     (unsigned long long)took);
    } else {
        n = snprintf(text, sizeof(text),
                     read == 1 ? TRF("updated in %llu ms  \xc2\xb7  %u file read  \xc2\xb7  c to see what changed")
                               : TRF("updated in %llu ms  \xc2\xb7  %u files read  \xc2\xb7  c to see what changed"),
                     (unsigned long long)took, read);
    }
    View_ToastNews(tab->view, Str8(text, n), app_now(tab->app));
}

/* A source elsewhere is looked at on the worker, every time: each question
 * waits on the network, which the window should not (Proj_Look) */
internal void look_work(MapTab *tab, Job *j) {
    j->changed = Proj_Look(j->proj, &j->view, j->arena, &j->answer, &j->text);
    u64 t = OS_NowMs();
    if (j->changed)
        j->ix = build_index(tab, j->proj, j->layers, b_false, Str8(0, 0), 0, 0, j->old, &j->msg, 0);
    j->ok = Proj_IndexCame(j->proj);
    j->read_changed = Proj_ReadChanged(j->proj);
    j->cost = Proj_LastMs(j->proj) + (OS_NowMs() - t);
}

/* warn PLACE TEXT [ARG]: said once on the map, as lopan's own notices are.
 * TEXT is given in the window's language when it is a phrase it knows;
 * `%.*s` in it stands for ARG (put there as text: nothing is formatted) */
internal void source_warning(MapTab *tab, Arena *arena, String8 text, String8 arg) {
    String8 said = Tr(text);
    usize at = Str8FindSubstr(said, Str8Lit("%.*s"));
    if (at != STR8_NOT_FOUND)
        said = Str8Cat3(arena, Str8Prefix(said, at), arg, Str8Skip(said, at + 4));
    View_Toast(tab->view, said, app_now(tab->app));
}

/* on the map, once: the source's layout was given up, and for which node (layout_given_up) */
internal void layout_given_up_notice(MapTab *tab) {
    if (!tab->no_box_new)
        return;
    tab->no_box_new = b_false;
    char msg[320];
    int n = snprintf(msg, sizeof(msg), TRF("the source's layout is not used: %s has no box"), tab->no_box);
    View_Toast(tab->view, Str8(msg, n), app_now(tab->app));
}

internal void layer_awaited_look(MapTab *tab);

internal void look_done(MapTab *tab, Job *j) {
    /* what the source has to say (says): in the log, from it */
    ArenaTemp t = ScratchGet(0, 0);
    String8 place = Proj_RemotePlace(tab->proj, t.arena);
    String8 from = Str8Eat(&place, '\t');
    String8 warning = { 0 }, warning_arg = { 0 };
    for (String8 news = j->answer; news.size;) {
        String8 line = Str8Eat(&news, '\n');
        if (!line.size)
            continue;
        String8 kind = Str8Unescape(t.arena, Str8Eat(&line, '\t'));
        String8 where = Str8Unescape(t.arena, Str8Eat(&line, '\t'));
        String8 text = Str8Unescape(t.arena, Str8Eat(&line, '\t'));
        String8 arg = Str8Unescape(t.arena, line);
        if (Str8Match(kind, Str8Lit("warn"))) {
            if (Str8Match(text, Str8Lit("layer %.*s failed")) && Str8Match(arg, tab->layer_awaited))
                tab->layer_awaited = Str8(0, 0);
            warning = text; /* said after the note of the refresh itself, which would take its place */
            warning_arg = arg;
            continue;
        }
        if (Str8Match(kind, Str8Lit("kind"))) {
            View_SetKindMeaning(tab->view, where, text); /* kind KIND TEXT: what that kind of change means here */
            continue;
        }
        View_Message(tab->view, Str8Match(kind, Str8Lit("say")) ? kind : Str8Lit("say"), from, Str8(0, 0), 0, where,
                     text, app_now(tab->app));
    }
    if (j->text.size)
        View_SetStats(tab->view, from, j->text); /* its stats panel, when it sent one */
    if (j->changed || j->read_changed || j->answer.size || j->text.size || tab->no_box_new)
        tab->app->dirty = b_true;
    refresh_done(tab, j);
    String8 why, at_place;
    b32 leaving;
    String8 halt = Proj_HaltSaid(tab->proj, &why, &at_place, &leaving);
    if (View_SetHalted(tab->view, halt, why, at_place, leaving))
        tab->app->dirty = b_true;
    if (j->changed)
        layer_awaited_look(tab);
    layout_given_up_notice(tab);
    if (warning.size)
        source_warning(tab, t.arena, warning, warning_arg);
    if (!Proj_Gone(tab->proj) && View_Looked(tab->view, app_now(tab->app)))
        tab->app->dirty = b_true;
    ScratchRelease(t);
}

/* ---- a page for the editor ---- */

internal void page_work(MapTab *tab, Job *j) {
    (void)tab;
    j->ok = Proj_Page(j->proj, &j->ask, j->arena, &j->page); /* in the job's arena till done */
}

/* What the reader had shown to them is for nobody else. A script, and an agent that runs one, sees that it came, and how
 * long it is: neither `state` nor `copied` nor a picture has it */
internal void page_mask(PageAnswer *page) {
    for (usize i = 0; i < page->text.size; i++)
        if (page->text.str[i] > ' ')
            page->text.str[i] = '*';
    for (u32 k = 0; k < page->span_count; k++) {
        TextSpan *sp = &page->spans[k];
        sp->key = sp->note = sp->dst = sp->edit = sp->tab = sp->at = Str8(0, 0);
    }
}

internal void page_done(MapTab *tab, Job *j) {
    if (j->ok && j->ask.shown && tab->app->scripted)
        page_mask(&j->page);
    if (j->ok)
        View_SetPage(tab->view, &j->ask, &j->page);
    else
        View_NoPage(tab->view, &j->ask);
}

internal void page_ask(MapTab *tab, PageAsk const *ask) {
    Job *j = job_new(page_work, page_done, Str8(0, 0)); /* quiet: one round trip */
    j->ask = *ask;
    j->ask.id = Str8Copy(j->arena, ask->id);
    j->ask.tab = Str8Copy(j->arena, ask->tab);
    j->ask.key = Str8Copy(j->arena, ask->key);
    j->ask.find = Str8Copy(j->arena, ask->find);
    job_start(tab, j);
}

/* ---- a search that asks the source ---- */

internal void find_work(MapTab *tab, Job *j) {
    (void)tab;
    Proj_Find(j->proj, j->text, (u32)j->wx, j->arena, &j->found);
}

internal void find_done(MapTab *tab, Job *j) {
    View_SetFound(tab->view, j->text, &j->found);
}

internal void find_ask(MapTab *tab, String8 words, u32 max) {
    Job *j = job_new(find_work, find_done, Str8(0, 0)); /* quiet: the box says that it asks */
    j->text = Str8Copy(j->arena, words);
    j->wx = max;
    job_start(tab, j);
}

/* ---- paused (space) ---- */

internal void pause_work(MapTab *tab, Job *j) {
    (void)tab;
    Proj_Pause(j->proj, j->flag, j->halt);
}

internal void pause_done(MapTab *tab, Job *j) {
    if (!j->flag || j->halt)
        tab->next_refresh = 0; /* going on: what came meanwhile, now; or to stand still, now */
}

/* paused or going on: the kinds of project differ only in what they are told */
internal void pause_project(MapTab *tab, b32 on, b32 halt) {
    ProjKind kind = Proj_Kind(tab->proj);
    if (halt || Proj_Halting(tab->proj))
        kind = Proj_InSight; /* (told, and asked again and again, however it builds its map) */
    switch (kind) {
    case Proj_Whole:
        if (!on)
            tab->next_refresh = 0; /* nothing was looked at meanwhile: look now */
        break;
    case Proj_InSight: {
        /* said with its refreshes from now; set on the worker, which asks them */
        Job *j = job_new(pause_work, pause_done, Str8(0, 0));
        j->flag = on;
        j->halt = halt;
        job_start(tab, j);
    } break;
    }
}

/* ---- the files the map lacks (a project elsewhere): fetched together ---- */

internal void fetch_work(MapTab *tab, Job *j) {
    (void)tab;
    Proj_Fetch(j->proj, j->ids, j->id_count);
}

internal void fetch_done(MapTab *tab, Job *j) {
    (void)tab;
    (void)j; /* the map is drawn again (job_finish), with the texts now here */
}

/* after a frame: what it would have drawn but had no text for, asked in
 * one question on the worker. True if it was asked (a script then draws again) */
internal b32 fetch_wanted(MapTab *tab) {
    if (!tab->proj || tab->job)
        return b_false;
    Job *j = job_new(fetch_work, fetch_done, Str8(0, 0)); /* quiet: one round trip */
    j->id_count = View_TakeWanted(tab->view, j->arena, &j->ids);
    if (!j->id_count) {
        job_free(j);
        return b_false;
    }
    job_start(tab, j);
    return b_true;
}

/* when the watch says something may have changed (cheap to ask) */
internal void refresh(MapTab *tab) {
    if (!tab->proj || tab->job)
        return;
    /* paused (space): the map stays as it is. A source that builds what is
     * in sight is still looked at, paused too: what the view opens comes */
    if (View_Paused(tab->view) && Proj_Kind(tab->proj) != Proj_InSight && !Proj_Halting(tab->proj))
        return;
    /* quiet: no note for a look that finds nothing */
    Job *j = job_new(look_work, look_done, Str8(0, 0));
    ProjView *v = &j->view;
    View_Viewport(tab->view, &v->x0, &v->y0, &v->x1, &v->y1, &v->scale, &v->open_px);
    v->selection = Str8Copy(j->arena, View_Sought(tab->view));
    tab->sel_told = Str8Hash(v->selection);
    j->quiet = b_true;
    job_start(tab, j);
}

/* A source that builds what is in sight says some things only of what is selected (its links): so a new selection brings the next
 * look forward, to now. Of those that follow each other quickly, as when the keys go from box to box, only the first and, once it
 * has rested, the last. After a slow look the pause is as long as ever; and while one runs nothing is asked: the one after it takes
 * the newest selection */
internal void selection_look(MapTab *tab) {
    if (tab->early_refresh && tab->next_refresh == tab->early_refresh)
        tab->next_refresh = tab->regular_refresh; /* worked out anew: the selection may be another by now */
    tab->early_refresh = 0;
    String8 sel = View_Sought(tab->view);
    u64 hash = Str8Hash(sel), now = OS_NowMs();
    if (hash != tab->sel_seen) {
        tab->sel_seen = hash;
        tab->sel_quick = now - tab->sel_since < REST_MS;
        tab->sel_since = now;
    }
    if (!sel.size || hash == tab->sel_told || tab->job || job_modal(tab) || View_Paused(tab->view) ||
        Proj_Kind(tab->proj) != Proj_InSight)
        return;
    u64 at = Max(tab->sel_since + (tab->sel_quick ? REST_MS : 0), tab->looked_at + tab->look_cost * 10);
    if (at >= tab->next_refresh)
        return;
    tab->regular_refresh = tab->next_refresh;
    tab->next_refresh = tab->early_refresh = at;
}

/* F5: look at everything, whatever the watch says */
#define QUIET_MS 5000 /* an answer that takes longer is said to be missing */

/* A source that has ended, or owes an answer too long: said over the map for
 * as long as it is so, as the map is then what it was and not what is.
 * One that owes an answer may only be slow, and may run a program of the user's,
 * here or on the other machine, that ends with it: so F5 doesn't end it at once
 * but says so, and a second F5 does. An edit is never ended: half of it may be done.
 * The word goes when the answer comes. */
internal void rescan(MapTab *tab);

internal void source_trouble(MapTab *tab) {
    if (!tab->proj)
        return; /* closed by the command just before */
    ArenaTemp t = ScratchGet(0, 0);
    String8 said = { 0 };
    b32 gone = !tab->job && Proj_Gone(tab->proj); /* (the worker may be at it: seen when it is done) */
    b32 quiet = !gone && Proj_WaitedMs(tab->proj) >= QUIET_MS;
    b32 may_end = quiet && !Proj_WrittenHere(tab->proj) && tab->job && !tab->job->undo.arena;
    if (may_end && !tab->end_said && View_TakeCommand(tab->view, VCmd_Rescan)) {
        if (tab->end_asked)
            Proj_Interrupt(tab->proj);
        tab->end_said = tab->end_asked;
        tab->end_asked = b_true;
    }
    if (gone && tab->end_said) { /* it is ended: the same place anew */
        tab->end_asked = tab->end_said = b_false;
        rescan(tab);
    } else if (gone || quiet) {
        String8 place = Proj_RemotePlace(tab->proj, t.arena);
        String8 name = Str8Eat(&place, '\t');
        if (quiet && Proj_WrittenHere(tab->proj)) {
            said = TR("updating"); /* (a big project takes its time) */
        } else {
            char const *words =
                may_end && tab->end_asked ? TRF("%.*s is not answering  \xc2\xb7  F5 again ends it, and what it runs")
                : quiet                   ? TRF("%.*s is not answering")
                : Proj_RemoteHost(tab->proj).size ? TRF("the connection to %.*s is gone  \xc2\xb7  F5 connects again")
                                                  : TRF("%.*s has ended  \xc2\xb7  F5 starts it again");
            said = Str8F(t.arena, words, Str8Expand(name));
        }
    } else if (!tab->job) {
        tab->end_asked = tab->end_said = b_false;
    }
    b32 other = !Str8Match(said, Str8(tab->trouble, tab->trouble_len));
    if (other && (said.size || !tab->job)) {
        tab->trouble_len = (u32)Min(said.size, sizeof(tab->trouble));
        MemCopy(tab->trouble, said.str, tab->trouble_len);
        View_SetTrouble(tab->view, said);
        tab->app->dirty = b_true;
    }
    ScratchRelease(t);
}

internal void rescan(MapTab *tab) {
    if (!tab->proj)
        return;
    agents_again(tab);
    if (Proj_Gone(tab->proj)) { /* its source ended: opened again, the map there was stays till it is */
        open_project_as(tab, opened_as(tab), tab->grain, 0);
        return;
    }
    Proj_Touch(tab->proj);
    refresh(tab);
}

/* ---- the index again, after something here changed what it is made of ---- */

internal void reindex_work(MapTab *tab, Job *j) {
    j->ix = build_index(tab, j->proj, j->layers, b_false, Str8Lit("-"), 0, 0, j->old, &j->msg, 0);
}

internal void reindex_done(MapTab *tab, Job *j) {
    View_SetIndex(tab->view, tab->proj, j->ix, app_now(tab->app));
    if (j->text.size)
        View_Toast(tab->view, j->text, app_now(tab->app));
}

internal void reindex(MapTab *tab, String8 label, String8 toast) {
    Job *j = job_new(reindex_work, reindex_done, label);
    j->text = Str8Copy(j->arena, toast);
    job_start(tab, j);
}

/* ---- edits ---- */

internal void stack_push(MapTab *tab, String8 *stack, u32 *count, String8 ops) {
    if (*count == 64) {
        for (u32 i = 1; i < 64; i++)
            stack[i - 1] = stack[i];
        (*count)--;
    }
    stack[(*count)++] = Str8Copy(tab->arena, ops);
}

/* The next operation of several, a line each. An undo is written in file operations, one for each file: as many as can be are
 * taken together, as one edit, which is done whole or not at all, and looked at once. Not two of one path, nor one of a
 * place inside another's: there the order counts */
internal String8 step_eat(Project *p, String8 *ops) {
    String8 all = *ops, line = Str8Eat(ops, '\n');
    if (!(Proj_Source(p) & Source_EditMany) || !line.size)
        return line;
    ArenaTemp t = ScratchGet(0, 0);
    Str8HashMap paths = { .arena = t.arena };
    usize end = 0; /* of what is taken */
    for (String8 rest = all; rest.size;) {
        String8 whole = Str8Eat(&rest, '\n'), f = whole, verb = Str8Eat(&f, '\t');
        b32 plain = Str8Match(verb, Str8Lit("put")) || Str8Match(verb, Str8Lit("del")) ||
                    Str8Match(verb, Str8Lit("mkdir")) || Str8Match(verb, Str8Lit("rmdir"));
        String8 path = Str8Unescape(t.arena, Str8Eat(&f, '\t'));
        b32 brings = Str8Match(verb, Str8Lit("put")) || Str8Match(verb, Str8Lit("mkdir"));
        b32 clashes = Str8HashMapFind(&paths, path) != 0;
        for (String8 up = Str8PathDir(path); brings && up.size && !clashes; up = Str8PathDir(up)) {
            u64 *goes = Str8HashMapFind(&paths, up);
            clashes = goes && *goes;
        }
        if (!plain || clashes)
            break;
        *Str8HashMapAdd(&paths, path, 0) = !brings; /* 1: it goes */
        end = (usize)(whole.str + whole.size - all.str);
    }
    ScratchRelease(t);
    if (end > line.size) {
        line = Str8Prefix(all, end);
        *ops = Str8Skip(all, Min(end + 1, all.size));
    }
    return line;
}

/* An operation of a set that then failed, taken back by the undo it answered
 * with. The lines of it that are refused are added to `left`: a file's text
 * may be nowhere else by now. True if all of it is taken back. */
internal b32 take_back(Project *p, String8 undo_ops, Out *left) {
    b32 all_back = b_true;
    while (undo_ops.size) {
        String8 line = step_eat(p, &undo_ops);
        if (!line.size)
            continue;
        Out unused_undo = OutMake(), unused_message = OutMake();
        if (!Edit_Apply(p, line, &unused_undo, &unused_message, 0)) {
            all_back = b_false;
            OutStr(left, line);
            OutStr(left, Str8Lit("\n"));
        }
        ArenaRelease(unused_undo.arena);
        ArenaRelease(unused_message.arena);
        Proj_Touch(p);
        Proj_Refresh(p);
    }
    return all_back;
}

/* What of a step that was refused is to be tried again. Several file operations in one (step_eat) may have stopped half way with
 * a part that could not be put back: its undo names the paths of these, and they are done */
internal void step_rest(String8 lines, String8 undo, Out *rest) {
    ArenaTemp t = ScratchGet(&rest->arena, 1);
    Str8HashMap done = { .arena = t.arena };
    while (undo.size) {
        String8 line = Str8Eat(&undo, '\n');
        Str8Eat(&line, '\t');
        *Str8HashMapAdd(&done, Str8Eat(&line, '\t'), 0) = 1;
    }
    b32 several = Str8FindByte(lines, '\n') != STR8_NOT_FOUND;
    while (lines.size) {
        String8 line = Str8Eat(&lines, '\n'), path = line;
        Str8Eat(&path, '\t');
        if (several && Str8HashMapFind(&done, Str8Eat(&path, '\t')))
            continue;
        OutStr(rest, line);
        OutStr(rest, Str8Lit("\n"));
    }
    ScratchRelease(t);
}

/* one operation of a set */
typedef struct {
    String8 line; /* as it was asked */
    String8 undo; /* what undoes it, once it is done */
    b32 done;
} Step;

/* One or more operations, one per line; what undoes them all, last first,
 * is added to `undo`. They are one thing to the reader (an undo of a
 * rename over four files is four of them): if one is refused, those done
 * before it are taken back, so that all of it happened or none. What can't
 * be taken back stays done: then `undo` has what undoes that, and `rest`
 * the operations that are not done, to be tried again without the others. */
internal b32 apply_ops(Project *p, String8 ops, Out *undo, Out *rest, Out *message, Out *now) {
    ArenaTemp scratch = ScratchGet(0, 0);
    Arena *arena = ArenaAlloc(GB(4)); /* the undos: the texts of all that is removed */
    u32 cap = 1, count = 0;
    for (usize i = 0; i < ops.size; i++)
        cap += ops.str[i] == '\n';
    Step *steps = PushArray(scratch.arena, Step, cap);
    while (ops.size) {
        String8 line = step_eat(p, &ops);
        if (line.size)
            steps[count++].line = line;
    }

    b32 ok = b_true;
    for (u32 i = 0; i < count && ok; i++) {
        Out one = OutMake(), said = OutMake();
        if (now)
            ArenaClear(now->arena);
        ok = Edit_Apply(p, steps[i].line, &one, &said, now);
        if (message && OutString(&said).size) {
            if (!ok)
                ArenaClear(message->arena); /* why it was refused, not what went well before */
            else if (OutString(message).size)
                OutStr(message, Str8Lit("; "));
            OutStr(message, OutString(&said));
        }
        ArenaRelease(said.arena);
        String8 back = OutString(&one);
        if (back.size && back.str[back.size - 1] != '\n')
            OutStr(&one, Str8Lit("\n"));                  /* a source may leave it out; the next one's undo follows */
        steps[i].undo = Str8Copy(arena, OutString(&one)); /* refused, it may have one: of what stays done of it */
        if (ok)
            steps[i].done = b_true;
        if (ok || steps[i].undo.size) {
            Proj_Touch(p);
            Proj_Refresh(p);
        }
        ArenaRelease(one.arena);
    }

    b32 all_back = b_true;
    for (u32 i = count; i-- > 0;) {
        if (ok || !steps[i].done)
            OutStr(undo, steps[i].undo); /* the refused one was put back as far as it could be */
        else if (take_back(p, steps[i].undo, undo))
            steps[i].done = b_false;
        else
            all_back = b_false;
    }
    if (!ok && OutString(undo).size) {
        for (u32 i = 0; i < count; i++) {
            if (steps[i].done)
                continue;
            step_rest(steps[i].line, steps[i].undo, rest);
        }
        if (message && !all_back)
            OutStr(message, Str8Lit("; and part of it was done already and could not be taken back"));
    }
    ArenaRelease(arena);
    ScratchRelease(scratch);
    return ok;
}

/* flag: the command placed it (wx, wy) */
internal void op_work(MapTab *tab, Job *j) {
    j->ok = apply_ops(j->proj, j->text, &j->undo, &j->rest, &j->msg, &j->now);
    if (!j->ok)
        return;
    String8 id = OutString(&j->now);
    j->ix = build_index(tab, j->proj, j->layers, b_false, j->flag ? id : Str8Lit("-"), j->wx, j->wy, j->old, 0, 0);
}

internal void op_done(MapTab *tab, Job *j) {
    if (!j->ok) {
        /* refused: why, or at least that it was */
        String8 why = OutString(&j->msg);
        String8 half = OutString(&j->undo);
        if (half.size) { /* part of it stays done: that can be undone */
            stack_push(tab, tab->undo, &tab->undo_count, half);
            tab->redo_count = 0;
            why = Str8Cat2(j->arena, why, TR("  \xc2\xb7  u to undo"));
            View_PageAgain(tab->view);
        }
        View_Refused(tab->view, j->text, why.size ? why : TR("that could not be done"));
        return;
    }
    stack_push(tab, tab->undo, &tab->undo_count, OutString(&j->undo));
    tab->redo_count = 0;
    View_Wrote(tab->view, j->text, OutString(&j->undo));
    View_SetIndex(tab->view, tab->proj, j->ix, app_now(tab->app));
    View_PageAgain(tab->view); /* a page shown may be of what was changed */
    String8 id = OutString(&j->now);
    if (id.size)
        View_Select(tab->view, id);
    String8 verb = j->text;
    verb = Str8Eat(&verb, '\t');
    verb = Str8Match(verb, Str8Lit("new")) ? TR("new file") : Tr(verb);
    char text[260];
    String8 also = OutString(&j->msg);
    usize cut = Min(also.size, (usize)160);
    while (cut && cut < also.size && (also.str[cut] & 0xc0) == 0x80)
        cut--; /* never inside a character: it may end in a folder's name */
    int n = also.size ? snprintf(text, sizeof(text), TRF("%.*s done  \xc2\xb7  %.*s  \xc2\xb7  u to undo"),
                                 (int)Min(verb.size, 40), (char *)verb.str, (int)cut, (char *)also.str)
                      : snprintf(text, sizeof(text), TRF("%.*s done  \xc2\xb7  u to undo"), (int)Min(verb.size, 40),
                                 (char *)verb.str);
    View_Toast(tab->view, Str8(text, n), app_now(tab->app));
}

internal void do_op(MapTab *tab, ViewCmd *c) {
    Job *j = job_edits(job_new(op_work, op_done, TR("changing the files")));
    j->text = Str8Copy(j->arena, c->text);
    j->flag = c->has_pos;
    j->wx = c->x;
    j->wy = c->y;
    job_start(tab, j);
}

/* flag: redo */
internal void undo_work(MapTab *tab, Job *j) {
    j->ok = apply_ops(j->proj, j->text, &j->undo, &j->rest, &j->msg, 0);
    if (j->ok)
        j->ix = build_index(tab, j->proj, j->layers, b_false, Str8Lit("-"), 0, 0, j->old, 0, 0);
}

internal void undo_done(MapTab *tab, Job *j) {
    if (!j->ok) {
        /* refused (a file was changed by something else since): it stays to be
         * tried again, once the reader has looked or saved what is there. If
         * part of it stays done, only the rest is tried again, and that part
         * is undone from the other side */
        String8 half = OutString(&j->undo), why = OutString(&j->msg);
        String8 again = half.size ? OutString(&j->rest) : j->text;
        if (j->flag) {
            stack_push(tab, tab->redo, &tab->redo_count, again);
            if (half.size)
                stack_push(tab, tab->undo, &tab->undo_count, half);
        } else {
            stack_push(tab, tab->undo, &tab->undo_count, again);
            if (half.size)
                stack_push(tab, tab->redo, &tab->redo_count, half);
        }
        if (half.size) {
            why = Str8Cat2(j->arena, why, j->flag ? TR("  \xc2\xb7  u to undo") : TR("  \xc2\xb7  u to undo the rest"));
            View_PageAgain(tab->view);
        }
        View_ToastBad(tab->view, why, app_now(tab->app));
        return;
    }
    String8 back = OutString(&j->undo); /* (nothing: it had been broken off, and what was there is not known) */
    if (j->flag && back.size)
        stack_push(tab, tab->undo, &tab->undo_count, back);
    else if (back.size)
        stack_push(tab, tab->redo, &tab->redo_count, back);
    else if (!j->flag)
        tab->redo_count = 0;
    View_Wrote(tab->view, j->text, OutString(&j->undo));
    View_SetIndex(tab->view, tab->proj, j->ix, app_now(tab->app));
    View_PageAgain(tab->view);
    View_Toast(tab->view, j->flag ? TR("redone") : TR("undone"), app_now(tab->app));
}

internal void do_undo(MapTab *tab, b32 redo) {
    String8 *from = redo ? tab->redo : tab->undo;
    u32 *from_n = redo ? &tab->redo_count : &tab->undo_count;
    if (!*from_n) {
        View_Toast(tab->view, redo ? TR("nothing to redo") : TR("nothing to undo"), app_now(tab->app));
        return;
    }
    Job *j = job_edits(job_new(undo_work, undo_done, redo ? TR("redoing") : TR("undoing")));
    j->text = Str8Copy(j->arena, from[--*from_n]);
    j->flag = redo;
    job_start(tab, j);
}

/* ---- laying the map out afresh ---- */

/* flag: nothing kept, every box placed anew. On a copy of the nodes: those the view draws from meanwhile stay as they are, and
 * take the new boxes after */
internal void arrange_work(MapTab *tab, Job *j) {
    if (Proj_Source(j->proj) & Source_LayoutGiven)
        return; /* the source's boxes are the layout */
    Index *ix = j->ix = PushStruct(j->arena, Index);
    *ix = *j->old;
    ix->nodes = PushArrayNoZero(j->arena, Node, ix->node_count);
    MemCopy(ix->nodes, j->old->nodes, sizeof(Node) * ix->node_count);
    if (j->flag)
        for (u32 i = 0; i < ix->node_count; i++)
            ix->nodes[i].has_box = b_false;
    Lay_Run(ix, 0, Lines_Parse(Settings_Get("lines")));
    if (saves_for(tab->app, j->proj))
        Proj_Save(j->proj, ix, Idx_Boxes);
}

internal void arrange_done(MapTab *tab, Job *j) {
    for (u32 i = 0; j->ix && i < j->ix->node_count; i++) {
        Node *to = &j->old->nodes[i], *from = &j->ix->nodes[i];
        to->has_box = from->has_box;
        to->x = from->x;
        to->y = from->y;
        to->w = from->w;
        to->h = from->h;
        to->head = from->head;
        to->ncol = from->ncol;
        to->colw = from->colw;
    }
    View_SetLines(tab->view, Lines_Parse(Settings_Get("lines"))); /* drawn as the boxes were made */
    View_Relaid(tab->view, app_now(tab->app));
}

internal void arrange(MapTab *tab, b32 afresh) {
    Job *j = job_new(arrange_work, arrange_done, TR("laying out the map"));
    j->flag = afresh;
    j->any_map = b_true;
    job_start(tab, j);
}

/* ---- a page of the map ---- */

internal void export_work(MapTab *tab, Job *j) {
    Unused(tab);
    Out o = OutMake();
    b32 whole = Html_Write(j->old, Proj_Root(j->proj), j->proj, &o);
    j->text = Str8PathJoin(j->arena, Proj_Root(j->proj), Str8Lit("map.html"));
    /* without all its texts it is no page: the one that may be there stays */
    j->ok = whole && OS_FileWrite(j->text, OutString(&o));
    ArenaRelease(o.arena);
}

internal void export_done(MapTab *tab, Job *j) {
    char msg[1200];
    int n = snprintf(msg, sizeof(msg), j->ok ? TRF("wrote %.*s") : TRF("could not write %.*s"), Str8Expand(j->text));
    View_Toast(tab->view, Str8(msg, n), app_now(tab->app));
}

internal void export_page(MapTab *tab) {
    if (!View_Index(tab->view) || !tab->proj)
        return;
    job_start(tab, job_new(export_work, export_done, TR("writing map.html")));
}

/* ---- a layer, switched on: what it says is fetched there, taken here ---- */

internal void layer_work(MapTab *tab, Job *j) {
    Unused(tab);
    j->ok = Layers_Fetch(j->layers, j->old, j->name, j->arena, &j->answer, &j->msg);
}

internal void layer_done(MapTab *tab, Job *j) {
    Index *vi = View_Index(tab->view);
    if (j->ok && vi == j->old) {
        /* lines are edges: the view counts them again. Values on nodes need nothing of the kind */
        u32 edges = vi->edge_count;
        b32 taken = Layers_Take(tab->layers, vi, j->name, j->answer, &j->msg);
        if (vi->edge_count != edges)
            View_SetIndex(tab->view, tab->proj, vi, app_now(tab->app));
        if (taken)
            View_LayersChanged(tab->view, j->name);
    }
    if (OS_Env("LOPAN_DEBUG").size)
        OS_EPrintF("layer %.*s %llu ms\n", Str8Expand(j->name), (unsigned long long)(OS_NowMs() - j->t0));
    if (OutString(&j->msg).size)
        View_Toast(tab->view, OutString(&j->msg), app_now(tab->app));
}

/* ---- a layer that is made where the files are: asked for there, it comes with a later look ---- */

/* is it one its source makes when asked? */
internal b32 layer_is_there(MapTab *tab, String8 name) {
    Index *ix = View_Index(tab->view);
    if (!ix || Layers_Has(tab->layers, name))
        return b_false;
    for (u32 i = 0; i < tab->layers_there_count; i++)
        if (Str8Match(tab->layers_there[i], name))
            return b_true; /* asked for before: its values may be here, and then it isn't said that it can be */
    ArenaTemp t = ScratchGet(0, 0);
    b32 can = Idx_Attr(ix, ix->root, Str8Cat2(t.arena, Str8Lit("layer-ask:"), name)).size != 0;
    ScratchRelease(t);
    return can;
}

internal void layer_there_work(MapTab *tab, Job *j) {
    Unused(tab);
    j->ok = Proj_LayerWant(j->proj, j->name, j->flag, j->arena, &j->answer);
}

internal void layer_there_done(MapTab *tab, Job *j) {
    tab->next_refresh = 0; /* one of lopan's own that is kept is there at once */
    if (j->ok)
        return;
    tab->layer_awaited = Str8(0, 0);
    if (j->flag)
        View_Toast(tab->view, j->answer, app_now(tab->app));
}

internal void layer_there(MapTab *tab, String8 name, b32 on) {
    Job *j = job_new(layer_there_work, layer_there_done, Str8F(tab->arena, TRF("layer %.*s"), Str8Expand(name)));
    j->name = Str8Copy(j->arena, name);
    j->flag = on;
    job_start(tab, j);
}

/* on (asked for by a person, or a script of theirs) or off */
internal void layer_there_set(MapTab *tab, String8 name, b32 on) {
    u32 at = 0;
    while (at < tab->layers_there_count && !Str8Match(tab->layers_there[at], name))
        at++;
    b32 awaited = Str8Match(tab->layer_awaited, name);
    if (on && tab->layer_awaited.size && !awaited)
        layer_there(tab, tab->layer_awaited,
                    b_false); /* one at a time: the one that hasn't come yet isn't wanted any more */
    if (on && at == tab->layers_there_count && at < ArrayCount(tab->layers_there))
        tab->layers_there[tab->layers_there_count++] = Str8Copy(tab->arena, name);
    if (on)
        tab->layer_awaited = Str8Copy(tab->arena, name);
    else if (awaited)
        tab->layer_awaited = Str8(0, 0);
    layer_there(tab, name, on);
    /* a script goes on when it is there */
    for (u64 until = OS_NowMs() + 60000; tab->app->scripted && tab->layer_awaited.size && OS_NowMs() < until;) {
        refresh(tab);
        if (Proj_Gone(tab->proj) || View_Paused(tab->view))
            break;
        if (tab->layer_awaited.size)
            SDL_Delay(10);
    }
}

/* the one that is waited for may have come with this look */
internal void layer_awaited_look(MapTab *tab) {
    Index *ix = View_Index(tab->view);
    if (!tab->layer_awaited.size || !ix)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    if (Idx_Attr(ix, ix->root, Str8Cat2(t.arena, Str8Lit("layer-ran:"), tab->layer_awaited)).size) {
        String8 name = tab->layer_awaited;
        tab->layer_awaited = Str8(0, 0);
        View_LayersChanged(tab->view, name);
    }
    ScratchRelease(t);
}

internal void layer_on(MapTab *tab, String8 name) {
    Job *j = job_new(layer_work, layer_done, Str8F(tab->arena, TRF("layer %.*s"), Str8Expand(name)));
    j->name = Str8Copy(j->arena, name);
    job_start(tab, j);
}
