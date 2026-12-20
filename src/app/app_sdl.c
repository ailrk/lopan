/*
 * lopan-app: the map as a window (SDL3).
 *
 *   lopan-app [DIR] [--grain def|block|line] [--dark|--light] [--size WxH]
 *             [--script "COMMANDS"]
 *
 * It opens a project, keeps looking at the disk, and shows what changed.
 * Everything about the map itself is in src/view; this file is the window,
 * the fonts, the clock and the few things the view asks the outside world
 * to do (open an editor, write the page, pick a directory).
 *
 * --script runs without a screen, for tests and pictures: commands
 * separated by `;` (see script_run), time standing still between them.
 */

#include "../lopan/lopan.h"
#include "../view/view.h"
#include "../gfx/gfx_sdl.h"

#pragma push_macro("internal")
#undef internal
#include <SDL3/SDL_main.h>
#pragma pop_macro("internal")
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define REFRESH_MS 800

typedef struct {
    Arena        *arena;
    SDL_Window   *window;
    SDL_Renderer *renderer;
    Gfx          *gfx;
    char         *copied;           /* a script has no clipboard: what would have gone there */
    b32           dirty;            /* the picture is not what is on the screen: draw */
    /* the inbox (docs/inbox.md): messages from other programs, watched like the files */
    String8       inbox_path;
    u64           inbox_at;         /* read up to here */
    OS_Watch     *inbox_watch;
    SDL_Cursor   *cursors[3];       /* arrow, pointing hand, move */
    u32           cursor;
    View         *view;
    Project      *proj;
    String8       grain;
    String8       recent[12]; u32 recent_count;
    f32           density;          /* pixels per window unit */
    b32           scripted, quit, dark, fullscreen;
    f64           clock;            /* scripted: the time we pretend it is */
    u64           next_refresh;
    /* edits done here, as what undoes them (and what redoes them) */
    Out           groups;           /* the groups in force, as a lopan file; empty: none */
    Layers       *layers;           /* the layers this project can show */
    String8       layers_on[32];    /* the ones switched on: run again whenever the index changes */
    u32           layers_on_count;
    String8       undo[64], redo[64];
    u32           undo_count, redo_count;
    char         *pending_dir;      /* picked in the folder dialog, to open on the main thread */
    SDL_AtomicInt has_pending;
    /* start screen */
    f32           mx, my;
    /* slow work (opening a project) on a thread of its own, the window turning a spinner meanwhile */
    b32           busy;
    String8       busy_label;
    f64           busy_t0;
    void * volatile busy_stage;     /* what it is at, as a C string the work sets (SDL_SetAtomicPointer) */
    SDL_AtomicInt busy_done;
    void        (*busy_fn)(void *job);
    void         *busy_job;
} App;

internal f64 app_now(App *a) {
    return a->scripted ? a->clock : (f64)SDL_GetTicksNS() / 1e9;
}

/* ---- fonts ---- */

internal String8 fc_match(Arena *arena, char const *pattern) {
    String8 argv[] = { Str8Lit("fc-match"), Str8Lit("-f"), Str8Lit("%{file}"), Str8C(pattern) };
    i32 code;
    String8 out = OS_RunCapture(arena, argv, ArrayCount(argv), &code);
    return code == 0 ? Str8Trim(out) : Str8(0, 0);
}

internal b32 usable_font(String8 path) {
    if (!path.size) return b_false;
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 real = OS_RealPath(scratch.arena, path);        /* it may be a link */
    b32 there = real.size && OS_StatPath(real).kind == OS_Kind_File;
    ScratchRelease(scratch);
    if (!there) return b_false;
    return Str8Match(Str8Suffix(path, 4), Str8Lit(".ttf")) || Str8Match(Str8Suffix(path, 4), Str8Lit(".otf"))
        || Str8Match(Str8Suffix(path, 4), Str8Lit(".ttc"));
}

/* $LOPAN_FONT_SANS/_BOLD/_MONO, else fonts/ in lopan's directory, else
 * what fontconfig offers */
internal void find_fonts(Arena *arena, String8 *paths) {
    char const *env[Font_Count]   = { "LOPAN_FONT_SANS", "LOPAN_FONT_BOLD", "LOPAN_FONT_MONO" };
    char const *file[Font_Count]  = { "fonts/sans.ttf", "fonts/bold.ttf", "fonts/mono.ttf" };
    char const *fc[Font_Count][3] = {
        { "DejaVu Sans:style=Book", "sans-serif", 0 },
        { "DejaVu Sans:bold", "sans-serif:bold", 0 },
        { "DejaVu Sans Mono:style=Book", "monospace", 0 },
    };
    String8 home = Lopan_Home(arena);
    for (int i = 0; i < Font_Count; i++) {
        String8 p = OS_Env(env[i]);
        if (!usable_font(p) && home.size) p = Str8PathJoin(arena, home, Str8C(file[i]));
        for (int k = 0; k < 3 && fc[i][k] && !usable_font(p); k++) p = fc_match(arena, fc[i][k]);
        paths[i] = usable_font(p) ? p : Str8(0, 0);
    }
}

/* ---- recent projects ---- */

internal String8 recent_path(Arena *arena) {
    String8 state = OS_UserDir(arena, OS_Dir_State);
    if (!state.size) return Str8(0, 0);
    return Str8PathJoin(arena, state, Str8Lit("lopan/recent"));
}

internal void recent_load(App *a) {
    String8 text = OS_FileRead(a->arena, recent_path(a->arena));
    a->recent_count = 0;
    while (text.size && a->recent_count < ArrayCount(a->recent)) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        if (line.size && OS_StatPath(line).kind == OS_Kind_Dir) a->recent[a->recent_count++] = line;
    }
}

internal void recent_add(App *a, String8 dir) {
    if (a->scripted) return;
    String8 path = recent_path(a->arena);
    if (!path.size) return;
    Out o = OutMake();
    OutStr(&o, dir); OutStr(&o, Str8Lit("\n"));
    u32 kept = 1;
    for (u32 i = 0; i < a->recent_count && kept < ArrayCount(a->recent); i++) {
        if (Str8Match(a->recent[i], dir)) continue;
        OutStr(&o, a->recent[i]); OutStr(&o, Str8Lit("\n"));
        kept++;
    }
    OS_MakeDirs(Str8PathDir(path));
    OS_FileWrite(path, OutString(&o));
    ArenaRelease(o.arena);
    recent_load(a);
}

/* ---- the project ---- */

/* A script does not write into the user's state directory, but does keep
 * a layout the project itself asks for (a .lopan directory in it). */
internal b32 saves_for(App *a, Project *p) {
    if (!a->scripted) return b_true;
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 path = Proj_DataPath(p, scratch.arena, "layout");
    b32 local = Str8FindSubstr(path, Str8Lit("/.lopan/")) != STR8_NOT_FOUND;
    ScratchRelease(scratch);
    return local;
}
internal b32 saves(App *a) { return saves_for(a, a->proj); }

internal String8 path_base(String8 p) { usize k = Str8FindByteRev(p, '/'); return k == STR8_NOT_FOUND ? p : Str8Skip(p, k + 1); }

internal void busy_stage(App *a, char const *what) { SDL_SetAtomicPointer((void**)&a->busy_stage, (void*)what); }

/* The index of a project, laid out: no view in it, so it can be made on
 * the worker thread. `old`: the index shown now (none when it is new);
 * `msg`: what the last layer that ran said. */
internal Index *build_index(App *a, Project *p, Layers *layers, b32 first, String8 wish, f64 wx, f64 wy, Index *old, Out *msg, u64 *ms) {
    u64 t0 = OS_NowMs();
    busy_stage(a, "making the map");
    Index *ix = Idx_Make();
    Proj_Index(p, ix);
    /* what the layers that are on say (the layout does not look at it: a layer moves nothing) */
    if (layers) {
        Layers_List(layers, ix);
        Out one = OutMake();
        for (u32 i = 0; i < a->layers_on_count; i++) {
            one.arena->pos = 0;
            Layers_Run(layers, p, ix, a->layers_on[i], &one);
            if (OutString(&one).size) { msg->arena->pos = 0; OutStr(msg, OutString(&one)); }
        }
        ArenaRelease(one.arena);
        Idx_Link(ix);
    }
    if (saves_for(a, p)) Proj_LoadSaved(p, ix);      /* the layout of last time (first), labels, groups */
    else if (OutString(&a->groups).size) { Idx_Parse(ix, OutString(&a->groups), Str8Lit("groups")); Idx_Link(ix); }
    if (!first) for (u32 i = 0; i < ix->node_count; i++) ix->nodes[i].has_box = b_false;   /* the view's layout is newer */
    if (wish.size && !first) {
        u32 at = Idx_Find(ix, wish);
        if (at != NODE_NONE) {
            /* inside its parent, wherever that is now: relative to the parent's old corner */
            Node *n = &ix->nodes[at];
            n->x = wx; n->y = wy; n->w = 1; n->h = 1; n->has_box = b_true;
        }
    }
    u64 t1 = OS_NowMs();
    busy_stage(a, "laying it out");
    Lay_Run(ix, first ? 0 : old);
    u64 t2 = OS_NowMs();
    if (saves_for(a, p)) Proj_Save(p, ix, Idx_Boxes);
    if (ms) { ms[0] = t1 - t0; ms[1] = t2 - t1; }
    return ix;
}

/* `wish`: a node (by id) that should land at a place on the map, or empty */
internal void show_index(App *a, b32 first, String8 wish, f64 wx, f64 wy) {
    u64 t0 = OS_NowMs(), ms[2] = {0};
    Out msg = OutMake();
    Index *ix = build_index(a, a->proj, a->layers, first, wish, wx, wy, View_Index(a->view), &msg, ms);
    if (OutString(&msg).size && first) View_Toast(a->view, OutString(&msg), app_now(a));
    ArenaRelease(msg.arena);
    u64 t2 = OS_NowMs();
    View_SetIndex(a->view, a->proj, ix, app_now(a));
    if (OS_Env("LOPAN_DEBUG").size)
        OS_EPrintF("refresh %llu ms (read %u files), index %llu ms, layout %llu ms, view %llu ms\n", (unsigned long long)Proj_LastMs(a->proj),
                   Proj_LastParsed(a->proj), (unsigned long long)ms[0], (unsigned long long)ms[1], (unsigned long long)(OS_NowMs() - t2));
    if (!first && !wish.size) {
        char text[200];
        int n = snprintf(text, sizeof(text), "updated in %llu ms  ·  %u file%s read  ·  c to see what changed",
                         (unsigned long long)(Proj_LastMs(a->proj) + OS_NowMs() - t0), Proj_LastParsed(a->proj),
                         Proj_LastParsed(a->proj) == 1 ? "" : "s");
        View_Toast(a->view, Str8(text, n), app_now(a));
    }
}

/* ---- slow work, with a spinner ---- */

internal void draw_start(App *a);
internal void show_cursor(App *a);
internal void settings_apply(App *a, b32 theme_too);

/* the picture while busy: the map (or the plain window) under a card that turns */
internal void busy_frame(App *a) {
    Gfx *g = a->gfx;
    f32 ui = a->density;
    f64 now = app_now(a), t = now - a->busy_t0;
    Color bg = a->proj ? View_Background(a->view) : (a->dark ? Rgb(0x121416) : Rgb(0xe8e4da));
    GfxSdl_Begin(g, bg);
    if (a->proj) {
        View_Draw(a->view, g, now);
        g->rect(g->ctx, 0, 0, g->w, g->h, a->dark ? Rgba(0x000000, 0.35f) : Rgba(0xffffff, 0.35f));
    }
    Color ink = a->dark ? Rgb(0xe3e6ea) : Rgb(0x23211c), dim = a->dark ? Rgb(0x939aa3) : Rgb(0x6f6a5f);
    char const *stage = (char const*)SDL_GetAtomicPointer((void**)&a->busy_stage);
    char line2[96];
    int n2 = snprintf(line2, sizeof(line2), "%s", stage ? stage : "");
    if (t >= 1) n2 += snprintf(line2 + n2, sizeof(line2) - (usize)n2, "%s%.0f s", n2 ? "  \xc2\xb7  " : "", t);
    f32 w1 = g->text_width(g->ctx, Font_Bold, 15 * ui, a->busy_label), w2 = g->text_width(g->ctx, Font_Sans, 13 * ui, Str8(line2, (usize)n2));
    f32 cw = Max(w1, w2) + 104 * ui, ch = 76 * ui;
    f32 cx = g->w * 0.5f - cw * 0.5f, cy = g->h * 0.5f - ch * 0.5f;
    Gfx_Round(g, cx + 2 * ui, cy + 3 * ui, cw, ch, 12 * ui, Rgba(0x000000, a->dark ? 0.35f : 0.12f));
    Gfx_Round(g, cx, cy, cw, ch, 12 * ui, a->dark ? Rgb(0x1d2024) : Rgb(0xfbfaf6));
    /* twelve dots round a circle, the bright one going round once a second */
    f32 sx = cx + 38 * ui, sy = cy + ch * 0.5f, r = 13 * ui;
    for (int i = 0; i < 12; i++) {
        f64 ang = i / 12.0 * 6.283185307;
        f64 phase = fmod(t * 1.0 - i / 12.0 + 10.0, 1.0);           /* 0: the bright one */
        f32 alpha = (f32)(0.15 + 0.85 * (1.0 - phase));
        f32 dx = sx + (f32)sin(ang) * r, dy = sy - (f32)cos(ang) * r, dr = 2.6f * ui;
        Gfx_Round(g, dx - dr, dy - dr, dr * 2, dr * 2, dr, a->dark ? Rgba(0x8ab4f8, alpha) : Rgba(0x3b6fd4, alpha));
    }
    f32 tx = cx + 72 * ui;
    g->text(g->ctx, Font_Bold, 15 * ui, tx, cy + 32 * ui, a->busy_label, ink, 0);
    if (n2) g->text(g->ctx, Font_Sans, 13 * ui, tx, cy + 54 * ui, Str8(line2, (usize)n2), dim, 0);
    GfxSdl_End(g);
    SDL_RenderPresent(a->renderer);
}

internal int SDLCALL busy_thread(void *data) {
    App *a = data;
    a->busy_fn(a->busy_job);
    ScratchThreadFree();
    SDL_SetAtomicInt(&a->busy_done, 1);
    return 0;
}

/* Run fn(job) and come back when it is done. Natively on a thread of its
 * own, the window drawing a spinner (after a moment: quick work shows
 * nothing) and staying alive; the map underneath is only drawn, nothing
 * reaches it. Without threads (a page), one still picture, then the work. */
internal void busy_run(App *a, String8 label, void (*fn)(void *job), void *job) {
    busy_stage(a, 0);
    if (a->scripted) { fn(job); return; }
    a->busy = b_true;
    a->busy_label = label;
    a->busy_t0 = app_now(a);
    a->busy_fn = fn; a->busy_job = job;
    SDL_SetAtomicInt(&a->busy_done, 0);
    SDL_Thread *t = SDL_CreateThread(busy_thread, "lopan-work", a);
    if (!t) {
        busy_frame(a);
        fn(job);
        a->busy = b_false;
        return;
    }
    while (!SDL_GetAtomicInt(&a->busy_done)) {
        b32 show = app_now(a) - a->busy_t0 > 0.15;
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, show ? 1 : 10)) do {
            if (e.type == SDL_EVENT_QUIT) a->quit = b_true;      /* once the work is done */
            else if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || e.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) {
                a->density = SDL_GetWindowPixelDensity(a->window);
                settings_apply(a, b_false);
            }
        } while (SDL_PollEvent(&e));
        if (show && !(SDL_GetWindowFlags(a->window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN))) busy_frame(a);
    }
    SDL_WaitThread(t, 0);
    a->busy = b_false;
    a->dirty = b_true;
}

typedef struct {
    App     *a;
    String8  root, grain;
    Project *proj;
    Layers  *layers;
    Index   *ix;
} OpenJob;

/* everything slow about opening, touching nothing the window draws */
internal void open_work(void *data) {
    OpenJob *j = data;
    busy_stage(j->a, "reading the files");
    j->proj = Proj_Open(j->root, j->grain, Proj_Quiet);
    Proj_KeepRunning(j->proj);
    j->layers = Layers_Load(j->proj);
    Out msg = OutMake();
    j->ix = build_index(j->a, j->proj, j->layers, b_true, Str8(0, 0), 0, 0, 0, &msg, 0);
    ArenaRelease(msg.arena);
}

internal void close_project(App *a) {
    if (!a->proj) return;
    View_Clear(a->view);
    Proj_Close(a->proj);
    a->proj = 0;
    if (a->layers) Layers_Release(a->layers);
    a->layers = 0;
    a->layers_on_count = 0;
    a->inbox_path = Str8(0, 0);
    a->undo_count = a->redo_count = 0;
    if (a->window) SDL_SetWindowTitle(a->window, "lopan");
    if (!a->scripted && a->cursors[0]) { SDL_SetCursor(a->cursors[0]); a->cursor = 0; }
    recent_load(a);
    a->dirty = b_true;
}

internal void open_project_as(App *a, String8 dir, String8 label) {
    String8 real = OS_RealPath(a->arena, dir);
    if (!real.size || OS_StatPath(real).kind != OS_Kind_Dir) {
        View_Toast(a->view, Str8Lit("not a directory"), app_now(a));
        return;
    }
    if (!label.size) label = Str8F(a->arena, "opening %.*s", Str8Expand(path_base(real)));
    /* the slow part on a thread; the old project stays on screen until the new one is ready */
    a->layers_on_count = 0;
    OpenJob job = { a, real, a->grain, 0, 0, 0 };
    busy_run(a, label, open_work, &job);
    Project *old = a->proj;
    Layers *old_layers = a->layers;
    a->proj = job.proj;
    a->layers = job.layers;
    /* what other programs say from now on (what they said before is history) */
    a->inbox_path = Str8Copy(a->arena, Inbox_Path(a->arena, Proj_Root(a->proj)));
    a->inbox_at = Inbox_End(a->inbox_path);
    if (a->inbox_path.size) {
        String8 inbox_dir = Str8PathDir(a->inbox_path);
        Inbox_Open(a->inbox_path);
        if (!a->inbox_watch) a->inbox_watch = OS_WatchMake();
        OS_WatchDirs(a->inbox_watch, &inbox_dir, 1);
    }
    {
        ArenaTemp t = ScratchGet(0, 0);
        String8 path = Proj_DataPath(a->proj, t.arena, "searched");
        View_SetSearched(a->view, path.size ? OS_FileRead(t.arena, path) : Str8(0, 0));
        path = Proj_DataPath(a->proj, t.arena, "pins");
        View_SetPins(a->view, path.size ? OS_FileRead(t.arena, path) : Str8(0, 0));
        ScratchRelease(t);
    }
    View_SetIndex(a->view, a->proj, job.ix, app_now(a));     /* lets go of the old index */
    if (old) Proj_Close(old);
    if (old_layers) Layers_Release(old_layers);
    a->undo_count = a->redo_count = 0;
    recent_add(a, real);
    if (a->window) {
        ArenaTemp scratch = ScratchGet(0, 0);
        SDL_SetWindowTitle(a->window, Str8CStr(scratch.arena, Str8F(scratch.arena, "%.*s - lopan", Str8Expand(real))));
        ScratchRelease(scratch);
    }
    View_SetGrain(a->view, a->grain);
    if (!Proj_FrontendCount(a->proj))
        View_Toast(a->view, Str8Lit("no language frontends found: files are shown without their insides"), app_now(a));
    else {
        /* languages the project has and this installation cannot read: said once, on the map */
        String8 missing = Proj_Missing(a->proj, a->arena);
        if (missing.size) {
            char msg[240];
            int n = snprintf(msg, sizeof(msg), "no grammar installed for: %.*s  (shown as text)", (int)Min(missing.size, 160), (char*)missing.str);
            View_Toast(a->view, Str8(msg, n), app_now(a));
        }
    }
    a->next_refresh = OS_NowMs() + REFRESH_MS;
    a->dirty = b_true;
}

internal void open_project(App *a, String8 dir) { open_project_as(a, dir, Str8(0, 0)); }

/* What others said since last time: messages to the timeline, and places
 * to show when the settings allow an agent to move the map. */
internal void read_inbox(App *a) {
    if (!a->proj || !a->inbox_path.size) return;
    /* told nothing changed: nothing to read (a page, or no inotify: look) */
    if (a->inbox_watch && OS_WatchPoll(a->inbox_watch) == 0) return;
    ArenaTemp t = ScratchGet(0, 0);
    InboxMsg *msgs;
    u32 n = Inbox_Read(t.arena, a->inbox_path, &a->inbox_at, &msgs);
    String8 allow = Settings_Get("agents");     /* move (the default), follow, show */
    for (u32 i = 0; i < n; i++) {
        InboxMsg *m = &msgs[i];
        if (Str8Match(m->kind, Str8Lit("focus"))) {
            b32 may = !Str8Match(allow, Str8Lit("show")) && (!Str8Match(allow, Str8Lit("follow")) || View_Following(a->view));
            if (may && View_Show(a->view, m->place, m->from, app_now(a))) {
                if (m->text.size) View_Message(a->view, Str8Lit("say"), m->from, m->place, m->text, app_now(a));
            } else View_Message(a->view, Str8Lit("say"), m->from, m->place,
                                m->text.size ? m->text : Str8F(t.arena, "wants to show %.*s", Str8Expand(m->place)), app_now(a));
        } else View_Message(a->view, m->kind, m->from, m->place, m->text, app_now(a));
        a->dirty = b_true;
    }
    ScratchRelease(t);
}

internal void refresh(App *a) {
    if (!a->proj) return;
    if (Proj_Refresh(a->proj)) { show_index(a, b_false, Str8(0, 0), 0, 0); a->dirty = b_true; }
}

/* ---- settings ---- */

internal f32 base_scale(App *a) {
    f32 scale = a->scripted ? 1 : SDL_GetWindowDisplayScale(a->window);
    return scale > 0 ? scale : 1;
}

/* the settings as they are, applied to the window and shown in its panel */
internal void settings_apply(App *a, b32 theme_too) {
    String8 theme = Settings_Get("theme"), scale = Settings_Get("scale"), follow = Settings_Get("follow");
    if (theme_too) {
        a->dark = Str8Match(theme, Str8Lit("dark")) ? b_true : Str8Match(theme, Str8Lit("light")) ? b_false
                : (!a->scripted && SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK);
        View_SetDark(a->view, a->dark);
    }
    f64 k = scale.size ? strtod((char*)Str8CStr(a->arena, scale), 0) : 1;
    if (k < 0.5 || k > 4) k = 1;
    View_SetScale(a->view, base_scale(a) * (f32)k);
    if (follow.size) View_SetFollow(a->view, Str8Match(follow, Str8Lit("on")));
    View_SetFolded(a->view, Str8Match(Settings_Get("panel"), Str8Lit("folded")));
    {
        String8 mm = Settings_Get("minimap");
        View_SetMiniSize(a->view, Str8Match(mm, Str8Lit("big")) ? 1 : Str8Match(mm, Str8Lit("off")) ? 2 : 0);
    }
    Arena *arena = a->arena;
    ViewSetting rows[] = {
        { Str8Lit("theme"),  theme.size ? theme : Str8Lit("system"), Str8Lit("light, dark, or as the system says"), b_false },
        { Str8Lit("grain"),  Settings_Get("grain").size ? Settings_Get("grain") : Str8Lit("def"), Str8Lit("how fine a project is cut when opened"), b_false },
        { Str8Lit("follow"), follow.size ? follow : Str8Lit("off"), Str8Lit("go to each change as it is written"), b_false },
        { Str8Lit("agents"), Settings_Get("agents").size ? Settings_Get("agents") : Str8Lit("move"), Str8Lit("may an agent move the map: move, follow (only then), show (never)"), b_false },
        { Str8Lit("minimap"), Str8Match(Settings_Get("minimap"), Str8Lit("big")) ? Str8Lit("big") : Str8Match(Settings_Get("minimap"), Str8Lit("off")) ? Str8Lit("off") : Str8Lit("small"), Str8Lit("the small map: small, big, off"), b_false },
        { Str8Lit("scale"),  scale.size ? scale : Str8Lit("1"), Str8Lit("size of the interface (0.5 to 4)"), b_true },
        { Str8Lit("editor"), Settings_Get("editor"), Str8Lit("command for e: {file} and {line} are filled in"), b_true },
        { Str8Lit("cache"),  Settings_Get("cache").size ? Settings_Get("cache") : OS_UserDir(arena, OS_Dir_Cache), Str8Lit("what can be made again is kept here"), b_true },
        { Str8Lit("state"),  Settings_Get("state").size ? Settings_Get("state") : OS_UserDir(arena, OS_Dir_State), Str8Lit("layouts, labels and groups"), b_true },
    };
    View_Settings(a->view, rows, ArrayCount(rows));
}

internal void setting_change(App *a, String8 key, b32 typed, String8 text) {
    char name[32];
    snprintf(name, sizeof(name), "%.*s", (int)Min(key.size, 30), (char*)key.str);
    String8 now = Settings_Get(name);
    if (!typed) {
        char const *next = 0;
        if (Str8Match(key, Str8Lit("theme")))  next = Str8Match(now, Str8Lit("light")) ? "dark" : Str8Match(now, Str8Lit("dark")) ? "system" : "light";
        if (Str8Match(key, Str8Lit("grain")))  next = Str8Match(now, Str8Lit("block")) ? "line" : Str8Match(now, Str8Lit("line")) ? "def" : "block";
        if (Str8Match(key, Str8Lit("follow"))) next = Str8Match(now, Str8Lit("on")) ? "off" : "on";
        if (Str8Match(key, Str8Lit("agents"))) next = Str8Match(now, Str8Lit("follow")) ? "show" : Str8Match(now, Str8Lit("show")) ? "" : "follow";
        if (Str8Match(key, Str8Lit("minimap"))) next = Str8Match(now, Str8Lit("big")) ? "off" : Str8Match(now, Str8Lit("off")) ? "" : "big";
        if (!next) return;
        text = Str8C(next);     /* empty: back to what it is by itself */
    } else if (Str8Match(key, Str8Lit("cache")) || Str8Match(key, Str8Lit("state"))) {
        /* the system's own directory, typed back, is no setting */
        Settings_Set(name, Str8(0, 0));
        if (Str8Match(Str8Trim(text), OS_UserDir(a->arena, Str8Match(key, Str8Lit("cache")) ? OS_Dir_Cache : OS_Dir_State))) text = Str8(0, 0);
    }
    if (!Settings_Set(name, text)) { View_Toast(a->view, Str8Lit("the settings could not be written"), app_now(a)); }
    settings_apply(a, Str8Match(key, Str8Lit("theme")));
    if (Str8Match(key, Str8Lit("grain")))
        View_Toast(a->view, Str8Lit("the next project opens cut that way  \xc2\xb7  g changes this one"), app_now(a));
    if (Str8Match(key, Str8Lit("cache")) || Str8Match(key, Str8Lit("state")))
        View_Toast(a->view, Str8Lit("used from now on; what is in the old place stays there"), app_now(a));
}

/* ---- what the view asks for ---- */

internal void open_editor(App *a, String8 path, u32 line) {
    Arena *arena = a->arena;
    String8 tmpl = Settings_Get("editor");
    if (!tmpl.size) tmpl = OS_Env("LOPAN_EDITOR");
    if (!tmpl.size) {
        String8 ed = OS_Env("VISUAL"), term = OS_Env("TERMINAL");
        if (!ed.size) ed = OS_Env("EDITOR");
        if (ed.size && term.size) tmpl = Str8F(arena, "%.*s -e %.*s +{line} {file}", Str8Expand(term), Str8Expand(ed));
        else tmpl = Str8Lit("xdg-open {file}");
    }
    String8 argv[32];
    u32 argc = 0;
    String8 full = Str8PathJoin(arena, Proj_Root(a->proj), path);
    String8 line_s = Str8F(arena, "%u", line);
    while (tmpl.size && argc < ArrayCount(argv)) {
        String8 word = Str8Eat(&tmpl, ' ');
        if (!word.size) continue;
        /* {file} and {line} anywhere in a word */
        Out o = OutMake();
        for (usize i = 0; i < word.size;) {
            if (Str8HasPrefix(Str8Skip(word, i), Str8Lit("{file}"))) { OutStr(&o, full); i += 6; }
            else if (Str8HasPrefix(Str8Skip(word, i), Str8Lit("{line}"))) { OutStr(&o, line_s); i += 6; }
            else { OutStr(&o, Str8(word.str + i, 1)); i++; }
        }
        argv[argc++] = Str8Copy(arena, OutString(&o));
        ArenaRelease(o.arena);
    }
    if (!argc || !OS_Spawn(argv, argc, Proj_Root(a->proj)))
        View_Toast(a->view, Str8Lit("could not start the editor (set LOPAN_EDITOR)"), app_now(a));
}

internal void export_page(App *a) {
    Index *ix = View_Index(a->view);
    if (!ix || !a->proj) return;
    Out o = OutMake();
    Html_Write(ix, Proj_Root(a->proj), a->proj, &o);
    String8 dest = Str8PathJoin(a->arena, Proj_Root(a->proj), Str8Lit("map.html"));
    char msg[1200];
    int n = OS_FileWrite(dest, OutString(&o)) ? snprintf(msg, sizeof(msg), "wrote %.*s", Str8Expand(dest))
                                              : snprintf(msg, sizeof(msg), "could not write %.*s", Str8Expand(dest));
    View_Toast(a->view, Str8(msg, n), app_now(a));
    ArenaRelease(o.arena);
}

/* ---- edits ---- */

internal void stack_push(App *a, String8 *stack, u32 *count, String8 ops) {
    if (*count == 64) { for (u32 i = 1; i < 64; i++) stack[i-1] = stack[i]; (*count)--; }
    stack[(*count)++] = Str8Copy(a->arena, ops);
}

/* one or more operations, one per line; what undoes them all, last first, is added to `undo` */
internal b32 apply_ops(App *a, String8 ops, Out *undo, Out *message, Out *now) {
    b32 ok = b_true;
    Out total = OutMake();
    while (ops.size && ok) {
        String8 line = Str8Eat(&ops, '\n');
        if (!line.size) continue;
        Index *ix = Idx_Make();
        Proj_Index(a->proj, ix);
        Out one = OutMake();
        if (now) now->arena->pos = 0;
        ok = Edit_Apply(a->proj, ix, line, &one, message, now);
        if (ok) {
            Out joined = OutMake();
            OutStr(&joined, OutString(&one)); OutStr(&joined, OutString(&total));
            ArenaRelease(total.arena);
            total = joined;
            Proj_Refresh(a->proj);
        }
        ArenaRelease(one.arena);
        Idx_Release(ix);
    }
    OutStr(undo, OutString(&total));
    ArenaRelease(total.arena);
    return ok;
}

internal void do_op(App *a, ViewCmd *c) {
    Out undo = OutMake(), msg = OutMake(), now = OutMake();
    if (apply_ops(a, c->text, &undo, &msg, &now)) {
        stack_push(a, a->undo, &a->undo_count, OutString(&undo));
        a->redo_count = 0;
        String8 id = Str8Copy(a->arena, OutString(&now));
        show_index(a, b_false, c->has_pos ? id : Str8Lit("-"), c->x, c->y);
        if (id.size) View_Select(a->view, id);
        String8 verb = c->text;
        verb = Str8Eat(&verb, '\t');
        char text[260];
        String8 also = OutString(&msg);
        int n = also.size
            ? snprintf(text, sizeof(text), "%.*s done  \xc2\xb7  %.*s  \xc2\xb7  u to undo", (int)Min(verb.size, 40), (char*)verb.str, (int)Min(also.size, 80), (char*)also.str)
            : snprintf(text, sizeof(text), "%.*s done  \xc2\xb7  u to undo", (int)Min(verb.size, 40), (char*)verb.str);
        View_Toast(a->view, Str8(text, n), app_now(a));
    } else {
        View_Toast(a->view, OutString(&msg), app_now(a));
    }
    ArenaRelease(undo.arena); ArenaRelease(msg.arena); ArenaRelease(now.arena);
}

internal void do_undo(App *a, b32 redo) {
    String8 *from = redo ? a->redo : a->undo, *to = redo ? a->undo : a->redo;
    u32 *from_n = redo ? &a->redo_count : &a->undo_count, *to_n = redo ? &a->undo_count : &a->redo_count;
    if (!*from_n) { View_Toast(a->view, redo ? Str8Lit("nothing to redo") : Str8Lit("nothing to undo"), app_now(a)); return; }
    String8 ops = from[--*from_n];
    Out back = OutMake(), msg = OutMake();
    if (apply_ops(a, ops, &back, &msg, 0)) {
        stack_push(a, to, to_n, OutString(&back));
        show_index(a, b_false, Str8Lit("-"), 0, 0);
        View_Toast(a->view, redo ? Str8Lit("redone") : Str8Lit("undone"), app_now(a));
    } else {
        View_Toast(a->view, OutString(&msg), app_now(a));
    }
    ArenaRelease(back.arena); ArenaRelease(msg.arena);
}

internal void SDLCALL folder_picked(void *userdata, const char * const *list, int filter) {
    App *a = userdata;
    Unused(filter);
    if (!list || !list[0]) return;
    a->pending_dir = SDL_strdup(list[0]);
    SDL_SetAtomicInt(&a->has_pending, 1);
    SDL_Event wake = {0};
    wake.type = SDL_EVENT_USER;
    SDL_PushEvent(&wake);
}

internal void run_commands(App *a) {
    for (;;) {
        ViewCmd c = View_NextCommand(a->view);
        if (c.kind != VCmd_None) a->dirty = b_true;
        switch (c.kind) {
        case VCmd_None: return;
        case VCmd_Quit: a->quit = b_true; break;
        case VCmd_CloseProject: close_project(a); return;      /* nothing after it has a project to act on */
        case VCmd_Edit: open_editor(a, c.path, c.line); break;
        case VCmd_Export: export_page(a); break;
        case VCmd_Rescan: refresh(a); break;
        case VCmd_OpenProject:
            if (!a->scripted) SDL_ShowOpenFolderDialog(folder_picked, a, a->window, 0, false);
            break;
        case VCmd_Fullscreen:
            a->fullscreen = !a->fullscreen;
            SDL_SetWindowFullscreen(a->window, a->fullscreen);
            break;
        case VCmd_Op:   do_op(a, &c); break;
        case VCmd_Undo: do_undo(a, b_false); break;
        case VCmd_Redo: do_undo(a, b_true); break;
        case VCmd_Grain: {
            /* the same project, cut at another grain */
            String8 next = Str8Copy(a->arena, c.text);
            String8 root = Str8Copy(a->arena, Proj_Root(a->proj));
            String8 keep = Str8Copy(a->arena, View_Selection(a->view));
            a->grain = next;
            open_project_as(a, root, Str8F(a->arena, "cutting %.*s at %s", Str8Expand(path_base(root)),
                                           Str8Match(next, Str8Lit("line")) ? "lines" : Str8Match(next, Str8Lit("block")) ? "blocks" : "definitions"));
            if (keep.size) View_Goto(a->view, keep);
            char msg[120];
            int n = snprintf(msg, sizeof(msg), "cut at: %.*s", Str8Expand(next));
            View_Toast(a->view, Str8(msg, n), app_now(a));
        } break;
        case VCmd_Setting: { String8 key = Str8Copy(a->arena, c.path), text = Str8Copy(a->arena, c.text); setting_change(a, key, c.line == 1, text); } break;
        case VCmd_Pins:
            if (saves(a)) {
                ArenaTemp t = ScratchGet(0, 0);
                String8 path = Proj_DataPath(a->proj, t.arena, "pins");
                if (path.size) { OS_MakeDirs(Str8PathDir(path)); if (c.text.size) OS_FileWrite(path, c.text); else OS_Remove(path); }
                ScratchRelease(t);
            }
            break;
        case VCmd_Searched:
            if (saves(a)) {
                ArenaTemp t = ScratchGet(0, 0);
                String8 path = Proj_DataPath(a->proj, t.arena, "searched");
                if (path.size) { OS_MakeDirs(Str8PathDir(path)); OS_FileWrite(path, c.text); }
                ScratchRelease(t);
            }
            break;
        case VCmd_Layer: {
            /* line 1: on, and not run yet; 2: on again; 0: off */
            u32 at = 0;
            while (at < a->layers_on_count && !Str8Match(a->layers_on[at], c.text)) at++;
            if (c.line == 0) {
                if (at < a->layers_on_count) a->layers_on[at] = a->layers_on[--a->layers_on_count];
            } else {
                if (at == a->layers_on_count && at < ArrayCount(a->layers_on)) a->layers_on[a->layers_on_count++] = Str8Copy(a->arena, c.text);
                if (c.line == 1) {
                    /* onto the map that is open: nothing is read or laid out again */
                    String8 name = Str8Copy(a->arena, c.text);
                    Index *vi = View_Index(a->view);
                    Out msg = OutMake();
                    u64 t0 = OS_NowMs();
                    u32 edges = vi->edge_count;
                    b32 ok = Layers_Run(a->layers, a->proj, vi, name, &msg);
                    /* lines are edges: the view counts them again. Values on nodes need nothing of the kind */
                    if (vi->edge_count != edges) View_SetIndex(a->view, a->proj, vi, app_now(a));
                    if (ok) View_LayersChanged(a->view, name);
                    if (OS_Env("LOPAN_DEBUG").size) OS_EPrintF("layer %.*s %llu ms\n", Str8Expand(name), (unsigned long long)(OS_NowMs() - t0));
                    if (OutString(&msg).size) View_Toast(a->view, OutString(&msg), app_now(a));
                    ArenaRelease(msg.arena);
                }
            }
        } break;
        case VCmd_Group: {
            /* on when there are none, off when there are */
            Index *ix = View_Index(a->view);
            b32 has = b_false;
            for (u32 i = 0; i < ix->node_count && !has; i++) has = Str8Match(ix->nodes[i].kind, Str8Lit("group"));
            a->groups.arena->pos = 0;
            u32 made = 0;
            if (!has) {
                OutStr(&a->groups, Str8Lit("lopan\t1\n"));
                made = Group_Auto(ix, 16, &a->groups);
                if (!made) a->groups.arena->pos = 0;
            }
            if (saves(a)) Proj_SaveGroups(a->proj, OutString(&a->groups));
            show_index(a, b_false, Str8Lit("-"), 0, 0);
            char msg[120];
            int n = has ? snprintf(msg, sizeof(msg), "groups taken away  \xc2\xb7  G to make them again")
                  : made ? snprintf(msg, sizeof(msg), "%u groups  \xc2\xb7  G to take them away", made)
                  : snprintf(msg, sizeof(msg), "nothing here is big and loose enough to divide");
            View_Toast(a->view, Str8(msg, n), app_now(a));
        } break;
        case VCmd_Label: {
            String8 with = OS_Env("LOPAN_LABELLER");
            if (!with.size) with = Str8Lit("head");
            Index *ix = View_Index(a->view);
            u32 added = Label_Run(ix, with, Proj_Root(a->proj), b_true);
            if (saves(a)) Proj_Save(a->proj, ix, Idx_Labels);
            char msg[160];
            int n = snprintf(msg, sizeof(msg), "%u new label%s from `%.*s`", added, added == 1 ? "" : "s", (int)Min(with.size, 80), (char*)with.str);
            View_Toast(a->view, Str8(msg, n), app_now(a));
        } break;
        case VCmd_Copy:
            if (!a->scripted) { ArenaTemp t = ScratchGet(0, 0); SDL_SetClipboardText((char*)Str8CStr(t.arena, c.text)); ScratchRelease(t); }
            else { free(a->copied); a->copied = (char*)malloc(c.text.size + 1); memcpy(a->copied, c.text.str, c.text.size); a->copied[c.text.size] = 0; }
            break;
        case VCmd_Arrange:
            /* afresh: no box is kept */
            if (c.line == 1) { Index *vi = View_Index(a->view); for (u32 i = 0; i < vi->node_count; i++) vi->nodes[i].has_box = b_false; }
            Lay_Run(View_Index(a->view), 0);
            if (saves(a)) Proj_Save(a->proj, View_Index(a->view), Idx_Boxes);
            View_Relaid(a->view, app_now(a));
            break;
        default: break;
        }
    }
}

/* ---- drawing ---- */

internal void draw_start(App *a) {
    /* no project yet: where to begin */
    Gfx *g = a->gfx;
    f32 ui = a->density;
    Color ink = a->dark ? Rgb(0xe3e6ea) : Rgb(0x23211c), dim = a->dark ? Rgb(0x939aa3) : Rgb(0x6f6a5f);
    f32 x = g->w * 0.5f - 260 * ui, y = g->h * 0.5f - (120 + a->recent_count * 14) * ui;
    g->text(g->ctx, Font_Bold, 34 * ui, x, y, Str8Lit("lopan"), ink, 0);
    g->text(g->ctx, Font_Sans, 15 * ui, x, y + 30 * ui, Str8Lit("a map of a code base"), dim, 0);
    y += 84 * ui;
    g->text(g->ctx, Font_Bold, 14 * ui, x, y, Str8Lit("Ctrl+O"), ink, 0);
    g->text(g->ctx, Font_Sans, 14 * ui, x + 70 * ui, y, Str8Lit("open a project directory"), ink, 0);
    y += 44 * ui;
    if (a->recent_count) {
        g->text(g->ctx, Font_Sans, 12 * ui, x, y, Str8Lit("recent"), dim, 0);
        y += 12 * ui;
        for (u32 i = 0; i < a->recent_count; i++) {
            f32 rh = 28 * ui;
            b32 over = a->mx >= x - 10 * ui && a->mx < x + 520 * ui && a->my >= y && a->my < y + rh;
            if (over) Gfx_Round(g, x - 10 * ui, y, 530 * ui, rh, 6 * ui, a->dark ? Rgba(0xffffff, 0.08f) : Rgba(0x000000, 0.07f));
            String8 p = a->recent[i];
            usize slash = Str8FindByteRev(p, '/');
            String8 name = slash == STR8_NOT_FOUND ? p : Str8Skip(p, slash + 1);
            f32 w = g->text(g->ctx, Font_Bold, 14 * ui, x, y + rh * 0.68f, name, ink, 0);
            g->text(g->ctx, Font_Sans, 12.5f * ui, x + w + 12 * ui, y + rh * 0.68f, p, dim, 0);
            y += rh;
        }
    }
}

internal i32 start_hit(App *a, f32 mx, f32 my) {
    Gfx *g = a->gfx;
    f32 ui = a->density;
    f32 x = g->w * 0.5f - 260 * ui, y = g->h * 0.5f - (120 + a->recent_count * 14) * ui + 84 * ui + 44 * ui + 12 * ui;
    for (u32 i = 0; i < a->recent_count; i++) {
        f32 rh = 28 * ui;
        if (mx >= x - 10 * ui && mx < x + 520 * ui && my >= y && my < y + rh) return (i32)i;
        y += rh;
    }
    return -1;
}

/* the pointer says what a click would do */
internal void show_cursor(App *a) {
    if (a->scripted || !a->proj) return;
    if (!a->cursors[0]) {
        a->cursors[0] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
        a->cursors[1] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
        a->cursors[2] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_MOVE);
    }
    u32 want = View_Cursor(a->view);
    if (want > 2) want = 0;
    if (want != a->cursor && a->cursors[want]) { SDL_SetCursor(a->cursors[want]); a->cursor = want; }
}

internal void draw(App *a) {
    GfxSdl_Begin(a->gfx, a->proj ? View_Background(a->view) : (a->dark ? Rgb(0x121416) : Rgb(0xe8e4da)));
    if (a->proj) View_Draw(a->view, a->gfx, app_now(a));
    else draw_start(a);
    show_cursor(a);
    GfxSdl_End(a->gfx);
}

/* A PNG without compression: enough for pictures of the map, and it asks
 * nothing of the SDL version (SDL_SavePNG is newer than some SDL3s). */
internal u32 crc_of(u32 crc, u8 const *p, usize n) {
    static u32 table[256];
    if (!table[1]) for (u32 i = 0; i < 256; i++) { u32 c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1; table[i] = c; }
    crc = ~crc;
    for (usize i = 0; i < n; i++) crc = table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
    return ~crc;
}

internal void png_chunk(Out *o, char const *type, u8 const *data, usize n) {
    u8 len[4] = { (u8)(n >> 24), (u8)(n >> 16), (u8)(n >> 8), (u8)n };
    OutStr(o, Str8(len, 4));
    OutStr(o, Str8(type, 4));
    OutStr(o, Str8(data, n));
    u32 crc = crc_of(crc_of(0, (u8 const*)type, 4), data, n);
    u8 c[4] = { (u8)(crc >> 24), (u8)(crc >> 16), (u8)(crc >> 8), (u8)crc };
    OutStr(o, Str8(c, 4));
}

internal b32 save_png(SDL_Surface *shot, String8 path) {
    SDL_Surface *rgba = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA32);
    if (!rgba) return b_false;
    u32 w = (u32)rgba->w, h = (u32)rgba->h;
    Out raw = OutMake(), z = OutMake(), png = OutMake();
    for (u32 y = 0; y < h; y++) {           /* each row: filter byte 0, then RGB */
        u8 *row = (u8*)rgba->pixels + (usize)y * rgba->pitch;
        u8 *dst = (u8*)ArenaPushAligned(raw.arena, 1 + (usize)w * 3, 1);
        *dst++ = 0;
        for (u32 x = 0; x < w; x++) { *dst++ = row[x*4]; *dst++ = row[x*4+1]; *dst++ = row[x*4+2]; }
    }
    String8 data = OutString(&raw);
    u8 zhead[2] = { 0x78, 0x01 };
    OutStr(&z, Str8(zhead, 2));
    u32 s1 = 1, s2 = 0;
    for (usize at = 0; at < data.size || at == 0;) {     /* stored blocks of up to 65535 bytes */
        usize n = Min(data.size - at, 65535);
        u8 bh[5] = { (u8)(at + n >= data.size), (u8)n, (u8)(n >> 8), (u8)~n, (u8)(~n >> 8) };
        OutStr(&z, Str8(bh, 5));
        OutStr(&z, Str8(data.str + at, n));
        for (usize i = 0; i < n; i++) { s1 = (s1 + data.str[at + i]) % 65521; s2 = (s2 + s1) % 65521; }
        at += n;
        if (!n) break;
    }
    u8 adler[4] = { (u8)(s2 >> 8), (u8)s2, (u8)(s1 >> 8), (u8)s1 };
    OutStr(&z, Str8(adler, 4));
    u8 sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    u8 ihdr[13] = { (u8)(w >> 24), (u8)(w >> 16), (u8)(w >> 8), (u8)w, (u8)(h >> 24), (u8)(h >> 16), (u8)(h >> 8), (u8)h, 8, 2, 0, 0, 0 };
    OutStr(&png, Str8(sig, 8));
    png_chunk(&png, "IHDR", ihdr, 13);
    png_chunk(&png, "IDAT", OutString(&z).str, OutString(&z).size);
    png_chunk(&png, "IEND", (u8 const*)"", 0);
    b32 ok = OS_FileWrite(path, OutString(&png));
    ArenaRelease(raw.arena); ArenaRelease(z.arena); ArenaRelease(png.arena);
    SDL_DestroySurface(rgba);
    return ok;
}

internal b32 screenshot(App *a, String8 path) {
    draw(a);
    SDL_Surface *shot = SDL_RenderReadPixels(a->renderer, 0);
    if (!shot) return b_false;
    ArenaTemp scratch = ScratchGet(0, 0);
    char *file = Str8CStr(scratch.arena, path);
    b32 ok = Str8Match(Str8Suffix(path, 4), Str8Lit(".bmp")) ? SDL_SaveBMP(shot, file) : save_png(shot, path);
    ScratchRelease(scratch);
    SDL_DestroySurface(shot);
    SDL_RenderPresent(a->renderer);
    return ok;
}

/* ---- scripts ---- */

internal u32 key_named(String8 s) {
    struct { char const *name; u32 key; } keys[] = {
        { "escape", VKey_Escape }, { "enter", VKey_Enter }, { "backspace", VKey_Backspace }, { "delete", VKey_Delete },
        { "tab", VKey_Tab }, { "up", VKey_Up }, { "down", VKey_Down }, { "left", VKey_Left }, { "right", VKey_Right },
        { "home", VKey_Home }, { "f2", VKey_F2 }, { "f5", VKey_F5 }, { "tab", VKey_Tab },
    };
    for (u32 i = 0; i < ArrayCount(keys); i++) if (Str8Match(s, Str8C(keys[i].name))) return keys[i].key;
    return VKey_None;
}

/*
 *   goto ID        select a node and fit it        fit            the whole map
 *   zoom F         scale by F around the centre    search TEXT    open the search with TEXT
 *   key NAME       escape enter backspace ...      type TEXT      as if typed
 *   click X Y      press and release               dclick X Y     twice
 *   sclick X Y     with Shift held                 pick ID        one more picked, as Shift+click on it
 *   move X Y       the pointer                     wheel X Y D    D notches at X Y
 *   drag X Y X Y   press, move, release
 *   wait SECONDS   let time pass                   refresh        look at the disk now
 *   shot FILE      a picture (.png or .bmp)        print          the selection's id on stdout
 *   sh COMMAND     run it (no `;` in it), e.g. to change a file before `refresh`
 *   close          back to the start screen     open DIR       open a project
 */
internal int script_run(App *a, String8 script) {
    int fails = 0;
    while (script.size) {
        String8 cmd = Str8Trim(Str8Eat(&script, ';'));
        if (!cmd.size) continue;
        String8 rest = cmd;
        String8 word = Str8Eat(&rest, ' ');
        rest = Str8Trim(rest);
        f32 n[4] = {0};
        {
            String8 r = rest;
            for (int i = 0; i < 4 && r.size; i++) {
                String8 f = Str8Eat(&r, ' ');
                char buf[32]; usize l = Min(f.size, 31);
                MemCopy(buf, f.str, l); buf[l] = 0;
                n[i] = (f32)atof(buf);
            }
        }
        draw(a);                /* so that sizes and hot spots are those of this state */
        if (!a->proj && !Str8Match(word, Str8Lit("open")) && !Str8Match(word, Str8Lit("shot")) && !Str8Match(word, Str8Lit("wait"))) {
            fprintf(stderr, "script: %.*s needs a project (open DIR)\n", Str8Expand(word)); fails++; continue;
        }
        if      (Str8Match(word, Str8Lit("goto")))   { if (!View_Goto(a->view, rest)) { fprintf(stderr, "script: no node %.*s\n", Str8Expand(rest)); fails++; } }
        else if (Str8Match(word, Str8Lit("pick")))   { if (!View_Pick(a->view, rest)) { fprintf(stderr, "script: no node %.*s\n", Str8Expand(rest)); fails++; } }
        else if (Str8Match(word, Str8Lit("fit")))    View_Fit(a->view);
        else if (Str8Match(word, Str8Lit("zoom")))   View_Zoom(a->view, n[0]);
        else if (Str8Match(word, Str8Lit("search"))) View_Search(a->view, rest);
        else if (Str8Match(word, Str8Lit("key")))    View_Key(a->view, key_named(rest), 0);
        else if (Str8Match(word, Str8Lit("type")))   { for (usize i = 0; i < rest.size; i++) View_Text(a->view, Str8(rest.str + i, 1)); }
        else if (Str8Match(word, Str8Lit("move")))   View_MouseMove(a->view, n[0], n[1]);
        else if (Str8Match(word, Str8Lit("click")))  { View_MouseMove(a->view, n[0], n[1]); View_MouseDown(a->view, VButton_Left, n[0], n[1], 1, 0); View_MouseUp(a->view, VButton_Left, n[0], n[1]); }
        else if (Str8Match(word, Str8Lit("sclick"))) { View_MouseMove(a->view, n[0], n[1]); View_MouseDown(a->view, VButton_Left, n[0], n[1], 1, VMod_Shift); View_MouseUp(a->view, VButton_Left, n[0], n[1]); }
        else if (Str8Match(word, Str8Lit("dclick"))) { View_MouseMove(a->view, n[0], n[1]); View_MouseDown(a->view, VButton_Left, n[0], n[1], 2, 0); View_MouseUp(a->view, VButton_Left, n[0], n[1]); }
        else if (Str8Match(word, Str8Lit("drag")))   { View_MouseMove(a->view, n[0], n[1]); View_MouseDown(a->view, VButton_Left, n[0], n[1], 1, 0); View_MouseMove(a->view, n[2], n[3]); View_MouseUp(a->view, VButton_Left, n[2], n[3]); }
        else if (Str8Match(word, Str8Lit("wheel")))  View_Wheel(a->view, n[0], n[1], n[2], 0);
        else if (Str8Match(word, Str8Lit("wait")))   a->clock += n[0];
        else if (Str8Match(word, Str8Lit("refresh"))) { refresh(a); read_inbox(a); }
        else if (Str8Match(word, Str8Lit("sh")))     { ArenaTemp t = ScratchGet(0, 0); if (system(Str8CStr(t.arena, rest)) != 0) fails++; ScratchRelease(t); }
        else if (Str8Match(word, Str8Lit("way")))    { u32 c = View_WayCount(a->view); for (u32 k = 0; k < c; k++) printf("%s%.*s", k ? " -> " : "", Str8Expand(View_WayAt(a->view, k))); printf("\n"); }
        else if (Str8Match(word, Str8Lit("time")))   {
            /* how long a frame takes here: the best of a few, to stderr */
            u64 best = ~(u64)0;
            for (u32 k = 0; k < 5; k++) { u64 t0 = OS_NowMs(); draw(a); u64 t = OS_NowMs() - t0; if (t < best) best = t; }
            fprintf(stderr, "frame %llu ms\n", (unsigned long long)best);
        }
        else if (Str8Match(word, Str8Lit("related"))) printf("%u %u\n", View_Related(a->view, b_false), View_Related(a->view, b_true));
        else if (Str8Match(word, Str8Lit("rclick"))) { View_MouseMove(a->view, n[0], n[1]); View_MouseDown(a->view, VButton_Right, n[0], n[1], 1, 0); View_MouseUp(a->view, VButton_Right, n[0], n[1]); }
        else if (Str8Match(word, Str8Lit("menu")))   { if (!View_MenuPick(a->view, rest)) { fprintf(stderr, "script: no such row in the menu: %.*s\n", Str8Expand(rest)); fails++; } }
        else if (Str8Match(word, Str8Lit("pins")))   printf("%u\n", View_PinCount(a->view));
        else if (Str8Match(word, Str8Lit("copied"))) printf("%s\n", a->copied ? a->copied : "");
        else if (Str8Match(word, Str8Lit("set")))    { String8 r = rest; String8 key = Str8Eat(&r, ' '); setting_change(a, key, r.size != 0, r); }   /* set KEY [VALUE]: no value, the next one */
        else if (Str8Match(word, Str8Lit("layer")))  View_ToggleLayer(a->view, rest);
        else if (Str8Match(word, Str8Lit("value")))  { String8 s = View_LayerValue(a->view, rest); printf("%.*s\n", Str8Expand(s)); }
        else if (Str8Match(word, Str8Lit("print")))  { String8 s = View_Selection(a->view); printf("%.*s\n", Str8Expand(s)); }
        else if (Str8Match(word, Str8Lit("close")))  close_project(a);
        else if (Str8Match(word, Str8Lit("open")))   { open_project(a, rest); if (!a->proj) fails++; }
        else if (Str8Match(word, Str8Lit("shot")))   { if (!screenshot(a, rest)) { fprintf(stderr, "script: cannot write %.*s\n", Str8Expand(rest)); fails++; } }
        else { fprintf(stderr, "script: unknown command %.*s\n", Str8Expand(word)); fails++; }
        if (a->proj) run_commands(a);
        if (!Str8Match(word, Str8Lit("wait")) && !Str8Match(word, Str8Lit("refresh"))) a->clock += 1.0;   /* animations end */
    }
    return fails;
}

/* ---- events ---- */

internal u32 mods_now(void) {
    SDL_Keymod m = SDL_GetModState();
    return ((m & SDL_KMOD_SHIFT) ? VMod_Shift : 0) | ((m & SDL_KMOD_CTRL) ? VMod_Ctrl : 0) | ((m & SDL_KMOD_ALT) ? VMod_Alt : 0);
}

internal void handle(App *a, SDL_Event *e) {
    f32 d = a->density;
    switch (e->type) {
    case SDL_EVENT_QUIT: a->quit = b_true; break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        a->density = SDL_GetWindowPixelDensity(a->window);
        settings_apply(a, b_false);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        a->mx = e->motion.x * d; a->my = e->motion.y * d;
        if (a->proj) View_MouseMove(a->view, a->mx, a->my);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        u32 b = e->button.button == SDL_BUTTON_LEFT ? VButton_Left : e->button.button == SDL_BUTTON_MIDDLE ? VButton_Middle
              : e->button.button == SDL_BUTTON_RIGHT ? VButton_Right : e->button.button == SDL_BUTTON_X1 ? VButton_Back : VButton_Forward;
        if (a->proj) View_MouseDown(a->view, b, e->button.x * d, e->button.y * d, e->button.clicks, mods_now());
        else if (b == VButton_Left) {
            i32 hit = start_hit(a, e->button.x * d, e->button.y * d);
            if (hit >= 0) open_project(a, a->recent[hit]);
        }
    } break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (a->proj && e->button.button == SDL_BUTTON_LEFT) View_MouseUp(a->view, VButton_Left, e->button.x * d, e->button.y * d);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (a->proj) View_Wheel(a->view, e->wheel.mouse_x * d, e->wheel.mouse_y * d, e->wheel.y, mods_now());
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (a->proj && !(SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) View_Text(a->view, Str8C(e->text.text));
        else if (!a->proj && e->text.text[0] == 'q') a->quit = b_true;
        break;
    case SDL_EVENT_KEY_DOWN: {
        u32 key = VKey_None, mods = mods_now();
        switch (e->key.key) {
        case SDLK_ESCAPE: key = VKey_Escape; break;
        case SDLK_RETURN: case SDLK_KP_ENTER: key = VKey_Enter; break;
        case SDLK_BACKSPACE: key = VKey_Backspace; break;
        case SDLK_DELETE: key = VKey_Delete; break;
        case SDLK_TAB: key = VKey_Tab; break;
        case SDLK_UP: key = VKey_Up; break;
        case SDLK_DOWN: key = VKey_Down; break;
        case SDLK_LEFT: key = VKey_Left; break;
        case SDLK_RIGHT: key = VKey_Right; break;
        case SDLK_HOME: key = VKey_Home; break;
        case SDLK_END: key = VKey_End; break;
        case SDLK_F2: key = VKey_F2; break;
        case SDLK_F5: key = VKey_F5; break;
        case SDLK_F11: View_Text(a->view, Str8Lit("F")); break;
        default:
            if ((mods & (VMod_Ctrl | VMod_Alt)) && e->key.key >= 'a' && e->key.key <= 'z') key = (u32)e->key.key;
            break;
        }
        if (!a->proj) {
            if (key == 'o' && (mods & VMod_Ctrl)) SDL_ShowOpenFolderDialog(folder_picked, a, a->window, 0, false);
            if (key == 'q' && (mods & VMod_Ctrl)) a->quit = b_true;
        } else if (key != VKey_None) View_Key(a->view, key, mods);
    } break;
    default: break;
    }
}

int main(int argc, char **argv) {
    App app = {0};
    App *a = &app;
    a->arena = ArenaAlloc(GB(1));
    Settings_Load();
    a->groups = OutMake();
    String8 dir = {0}, script = {0};
    int width = 1400, height = 900;
    int theme = -1;
    for (int i = 1; i < argc; i++) {
        String8 s = Str8C(argv[i]);
        if      (Str8Match(s, Str8Lit("--grain")) && i + 1 < argc)  a->grain = Str8C(argv[++i]);
        else if (Str8Match(s, Str8Lit("--script")) && i + 1 < argc) script = Str8C(argv[++i]);
        else if (Str8Match(s, Str8Lit("--size")) && i + 1 < argc)   { sscanf(argv[++i], "%dx%d", &width, &height); }
        else if (Str8Match(s, Str8Lit("--dark")))  theme = 1;
        else if (Str8Match(s, Str8Lit("--light"))) theme = 0;
        else if (Str8Match(s, Str8Lit("-h")) || Str8Match(s, Str8Lit("--help"))) {
            printf("lopan-app [DIR] [--grain def|block|line] [--dark|--light] [--size WxH] [--script COMMANDS]\n");
            return 0;
        }
        else if (!dir.size) dir = s;
        else { fprintf(stderr, "lopan-app: unexpected argument %s\n", argv[i]); return 2; }
    }
    a->scripted = script.size != 0;
    if (a->scripted) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetAppMetadata("lopan", "0.2", "lopan");
    if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "lopan-app: %s\n", SDL_GetError()); return 1; }

    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
    flags |= a->scripted ? SDL_WINDOW_HIDDEN : SDL_WINDOW_HIGH_PIXEL_DENSITY;
    a->window = SDL_CreateWindow("lopan", width, height, flags);
    if (!a->window) { fprintf(stderr, "lopan-app: %s\n", SDL_GetError()); return 1; }
    a->renderer = SDL_CreateRenderer(a->window, a->scripted ? "software" : 0);
    if (!a->renderer) { fprintf(stderr, "lopan-app: %s\n", SDL_GetError()); return 1; }
    if (!a->scripted) SDL_SetRenderVSync(a->renderer, 1);

    String8 fonts[Font_Count];
    find_fonts(a->arena, fonts);
    a->gfx = GfxSdl_Make(a->renderer, fonts);
    if (!a->gfx) {
        fprintf(stderr, "lopan-app: no usable font. Set LOPAN_FONT_SANS and LOPAN_FONT_MONO to .ttf files.\n");
        return 1;
    }
    a->view = View_Make();
    a->density = a->scripted ? 1 : SDL_GetWindowPixelDensity(a->window);
    if (a->density <= 0) a->density = 1;
    settings_apply(a, b_true);
    if (theme >= 0) { a->dark = theme; View_SetDark(a->view, a->dark); }      /* --dark and --light say it for this run */
    if (!a->grain.size) a->grain = Str8Copy(a->arena, Settings_Get("grain"));
    recent_load(a);

    if (dir.size) open_project(a, dir);

    if (a->scripted) {
        if (!a->proj) { fprintf(stderr, "lopan-app: --script needs a directory\n"); return 2; }
        int fails = script_run(a, script);
        SDL_Quit();
        return fails ? 1 : 0;
    }

    SDL_StartTextInput(a->window);
    a->dirty = b_true;
    while (!a->quit) {
        /* Asleep until something happens: an event, the next look at the
         * disk, or the picture changing by itself (a caret blinks). Frames
         * are drawn back to back only while something moves. */
        b32 moving = a->proj && View_Animating(a->view);
        SDL_Event e;
        b32 got;
        if (moving || a->dirty) got = SDL_PollEvent(&e);
        else {
            u64 now = OS_NowMs();
            i64 wait = a->proj ? (i64)a->next_refresh - (i64)now : 1000;
            f64 change = a->proj ? View_NextChange(a->view, app_now(a)) : -1;
            if (change >= 0 && change * 1000 < wait) wait = (i64)(change * 1000) + 1;
            got = SDL_WaitEventTimeout(&e, (i32)Clamp(1, wait, 1000));
            if (change >= 0 && OS_NowMs() >= now + (u64)(change * 1000)) a->dirty = b_true;
        }
        while (got) {
            handle(a, &e);
            a->dirty = b_true;
            got = SDL_PollEvent(&e);
        }
        if (SDL_GetAtomicInt(&a->has_pending)) {
            SDL_SetAtomicInt(&a->has_pending, 0);
            open_project(a, Str8C(a->pending_dir));
            SDL_free(a->pending_dir);
            a->dirty = b_true;
        }
        if (a->proj) run_commands(a);
        if (a->proj) read_inbox(a);
        if (a->proj && OS_NowMs() >= a->next_refresh) {
            refresh(a);
            /* a slow look at the disk is not repeated at once */
            a->next_refresh = OS_NowMs() + Max(REFRESH_MS, Proj_LastMs(a->proj) * 10);
        }
        if (!a->dirty && !(a->proj && View_Animating(a->view))) continue;
        /* nobody can see it: drawn when it is shown again */
        if (SDL_GetWindowFlags(a->window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN)) { a->dirty = b_false; continue; }
        a->dirty = b_false;
        draw(a);
        SDL_RenderPresent(a->renderer);
    }
    SDL_Quit();
    return 0;
}
