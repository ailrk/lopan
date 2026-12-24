/*
 * lopan-app: the map as a window (SDL3).
 *
 *   lopan-app [DIR] [--grain file|interface|def|block] [--dark|--light] [--size WxH]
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

#include "lopan.h"
#include "view.h"
#include "gfx_sdl.h"

#pragma push_macro("internal")
#undef internal
#include <SDL3/SDL_main.h>
#ifndef __EMSCRIPTEN__
#include "icon_bmp.h" /* generated from src/icon.bmp (see the justfile) */
#endif
#pragma pop_macro("internal")
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define REFRESH_MS 800

typedef struct {
    Arena *arena;
    SDL_Window *window;
    SDL_Renderer *renderer;
    Gfx *gfx;
    char *copied; /* a script has no clipboard: what would have gone there */
    b32 dirty;    /* the picture is not what is on the screen: draw */
    /* the inbox (docs/inbox.md): messages from other programs, watched like the files */
    String8 inbox_path;
    u64 inbox_at; /* read up to here */
    OS_Watch *inbox_watch;
    SDL_Cursor *cursors[4]; /* arrow, pointing hand, move, text */
    u32 cursor;
    View *view;
    Project *proj;
    String8 grain;
    String8 recent[12];
    u32 recent_count;
    f32 density; /* pixels per window unit */
    b32 scripted, quit, dark, fullscreen;
    f64 clock; /* scripted: the time we pretend it is */
    u64 next_refresh;
    /* edits done here, as what undoes them (and what redoes them) */
    Out groups;            /* the groups in force, as a lopan file; empty: none */
    Layers *layers;        /* the layers this project can show */
    String8 layers_on[32]; /* the ones switched on: run again whenever the index changes */
    u32 layers_on_count;
    String8 undo[64], redo[64];
    u32 undo_count, redo_count;
    char *pending_dir; /* picked in the folder dialog, to open on the main thread */
    SDL_AtomicInt has_pending;
    /* start screen */
    f32 mx, my;
    /* touch: one finger is the mouse (SDL makes it so); two pinch and pan */
    struct {
        SDL_FingerID id;
        f32 x, y;
    } fingers[2];
    u32 finger_count;
    b32 pinching; /* since the second finger came, until the last one goes: no mouse from touch */
    /* one finger: where and when it came down, how far it went, how fast it last moved (a flick) */
    struct {
        u64 t0, last;
        f32 x0, y0, moved, vx, vy;
        b32 held;
    } press;
    /* two fingers: when the second came, how much they moved (a tap of two is a zoom out) */
    struct {
        u64 t0;
        f32 mx, my, moved;
    } pair;
    /* slow work on the worker thread (app_work.c) */
    struct Job *job; /* the one under way; 0: none */
    f64 job_t0;
    i32 job_done;           /* the worker is done: written with release, read with acquire */
    char const *busy_stage; /* what it is at, as a C string the work sets (atomically) */
    SDL_Thread *worker;     /* 0: no threads (a script, a page): work is done in place */
    SDL_Mutex *worker_lock;
    SDL_Condition *worker_wake;
    b32 worker_has, worker_quit;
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
    if (!path.size)
        return b_false;
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 real = OS_RealPath(scratch.arena, path); /* it may be a link */
    b32 there = real.size && OS_StatPath(real).kind == OS_Kind_File;
    ScratchRelease(scratch);
    if (!there)
        return b_false;
    return Str8Match(Str8Suffix(path, 4), Str8Lit(".ttf")) || Str8Match(Str8Suffix(path, 4), Str8Lit(".otf")) ||
           Str8Match(Str8Suffix(path, 4), Str8Lit(".ttc"));
}

/* fonts every copy of the system has, where there is no fontconfig;
 * %WINDIR% stands for the Windows folder */
#if defined(_WIN32)
static char const *system_font[Font_Count][3] = {
    { "%WINDIR%/Fonts/segoeui.ttf", "%WINDIR%/Fonts/arial.ttf", 0 },
    { "%WINDIR%/Fonts/segoeuib.ttf", "%WINDIR%/Fonts/arialbd.ttf", 0 },
    { "%WINDIR%/Fonts/consola.ttf", "%WINDIR%/Fonts/cour.ttf", 0 },
};
static char const *system_fallback[] = { "%WINDIR%/Fonts/msyh.ttc", "%WINDIR%/Fonts/YuGothR.ttc",
                                         "%WINDIR%/Fonts/malgun.ttf", 0 };
#elif defined(__APPLE__)
static char const *system_font[Font_Count][3] = {
    { "/System/Library/Fonts/Supplemental/Arial.ttf", "/Library/Fonts/Arial.ttf", 0 },
    { "/System/Library/Fonts/Supplemental/Arial Bold.ttf", "/Library/Fonts/Arial Bold.ttf", 0 },
    { "/System/Library/Fonts/Menlo.ttc", "/System/Library/Fonts/Monaco.ttf", 0 },
};
static char const *system_fallback[] = { "/System/Library/Fonts/Hiragino Sans GB.ttc",
                                         "/System/Library/Fonts/AppleSDGothicNeo.ttc",
                                         "/System/Library/Fonts/Supplemental/Arial Unicode.ttf", 0 };
#else
static char const *system_font[Font_Count][3] = { { 0 }, { 0 }, { 0 } };
static char const *system_fallback[] = { 0 };
#endif

internal String8 system_path(Arena *arena, char const *path) {
    String8 p = Str8C(path);
    if (Str8HasPrefix(p, Str8Lit("%WINDIR%"))) {
        String8 win = OS_Env("WINDIR");
        if (!win.size)
            win = Str8Lit("C:/Windows");
        p = Str8Cat2(arena, win, Str8Skip(p, 8));
    }
    return p;
}

/* $LOPAN_FONT_SANS/_BOLD/_MONO, else fonts/ in lopan's directory, else
 * what fontconfig offers, else the system's own */
internal void find_fonts(Arena *arena, String8 *paths) {
    char const *env[Font_Count] = { "LOPAN_FONT_SANS", "LOPAN_FONT_BOLD", "LOPAN_FONT_MONO" };
    char const *file[Font_Count] = { "fonts/sans.ttf", "fonts/bold.ttf", "fonts/mono.ttf" };
    char const *fc[Font_Count][3] = {
        { "DejaVu Sans:style=Book", "sans-serif", 0 },
        { "DejaVu Sans:bold", "sans-serif:bold", 0 },
        { "DejaVu Sans Mono:style=Book", "monospace", 0 },
    };
    String8 home = Lopan_Home(arena);
    for (int i = 0; i < Font_Count; i++) {
        String8 p = OS_Env(env[i]);
        if (!usable_font(p) && home.size)
            p = Str8PathJoin(arena, home, Str8C(file[i]));
        for (int k = 0; k < 3 && fc[i][k] && !usable_font(p); k++)
            p = fc_match(arena, fc[i][k]);
        for (int k = 0; k < 3 && system_font[i][k] && !usable_font(p); k++)
            p = system_path(arena, system_font[i][k]);
        paths[i] = usable_font(p) ? p : Str8(0, 0);
    }
}

/* Fonts for what DejaVu has no glyph for: Chinese, Japanese, Korean...
 * Asked for only the first time such a character is drawn. In order:
 * $LOPAN_FONT_FALLBACK (paths, : between), fonts/fallback.* in lopan's
 * directory (the page puts one there), then what fontconfig has for those
 * languages. One the renderer cannot read (a variable CFF2 font) is
 * passed over for the next. */
internal void find_fallbacks(Gfx *g) {
    ArenaTemp t = ScratchGet(0, 0);
    Arena *arena = t.arena;
    String8 env = OS_Env("LOPAN_FONT_FALLBACK");
    while (env.size) {
        String8 p = Str8Eat(&env, OS_LIST_SEP);
        if (usable_font(p))
            GfxSdl_AddFallback(g, p);
    }
    String8 home = Lopan_Home(arena);
    char const *own[] = { "fonts/fallback.ttf", "fonts/fallback.ttc", "fonts/fallback.otf" };
    for (u32 i = 0; i < ArrayCount(own) && home.size; i++) {
        String8 p = Str8PathJoin(arena, home, Str8C(own[i]));
        if (usable_font(p))
            GfxSdl_AddFallback(g, p);
    }
    for (u32 i = 0; system_fallback[i]; i++) {
        String8 p = system_path(arena, system_fallback[i]);
        if (usable_font(p))
            GfxSdl_AddFallback(g, p);
    }
    char const *langs[] = { ":lang=zh-cn", ":lang=ja", ":lang=ko" };
    for (u32 i = 0; i < ArrayCount(langs); i++) {
        String8 p = fc_match(arena, langs[i]);
        if (usable_font(p))
            GfxSdl_AddFallback(g, p);
    }
    String8 argv[] = { Str8Lit("fc-list"), Str8Lit(":lang=zh"), Str8Lit("-f"), Str8Lit("%{file}\n") };
    i32 code;
    String8 list = OS_RunCapture(arena, argv, ArrayCount(argv), &code);
    while (code == 0 && list.size) {
        String8 p = Str8Trim(Str8Eat(&list, '\n'));
        if (Str8FindSubstr(p, Str8Lit("Serif")) == STR8_NOT_FOUND &&
            Str8FindSubstr(p, Str8Lit("Mono")) == STR8_NOT_FOUND && usable_font(p))
            GfxSdl_AddFallback(g, p);
    }
    ScratchRelease(t);
}

/* ---- recent projects ---- */

internal String8 recent_path(Arena *arena) {
    String8 state = OS_UserDir(arena, OS_Dir_State);
    if (!state.size)
        return Str8(0, 0);
    return Str8PathJoin(arena, state, Str8Lit("lopan/recent"));
}

internal void recent_load(App *a) {
    String8 text = OS_FileRead(a->arena, recent_path(a->arena));
    a->recent_count = 0;
    while (text.size && a->recent_count < ArrayCount(a->recent)) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        /* a remote one (host:path) is kept: whether it is there is known only there */
        b32 there = OS_StatPath(line).kind == OS_Kind_Dir || Proj_PlaceIsRemote(line, 0, 0);
        if (line.size && there)
            a->recent[a->recent_count++] = line;
    }
}

internal void recent_add(App *a, String8 dir) {
    if (a->scripted)
        return;
    String8 path = recent_path(a->arena);
    if (!path.size)
        return;
    Out o = OutMake();
    OutStr(&o, dir);
    OutStr(&o, Str8Lit("\n"));
    u32 kept = 1;
    for (u32 i = 0; i < a->recent_count && kept < ArrayCount(a->recent); i++) {
        if (Str8Match(a->recent[i], dir))
            continue;
        OutStr(&o, a->recent[i]);
        OutStr(&o, Str8Lit("\n"));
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
    if (!a->scripted)
        return b_true;
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 path = Proj_DataPath(p, scratch.arena, "layout");
    b32 local = Str8FindSubstr(path, Str8Lit("/.lopan/")) != STR8_NOT_FOUND;
    ScratchRelease(scratch);
    return local;
}
internal b32 saves(App *a) {
    return saves_for(a, a->proj);
}

internal void busy_stage(App *a, char const *what) {
    __atomic_store_n(&a->busy_stage, what, __ATOMIC_RELAXED);
}

/* The index of a project, laid out: no view in it, so it can be made on
 * the worker thread. `old`: the index shown now (none when it is new);
 * `msg`: what the last layer that ran said. */
internal Index *build_index(App *a, Project *p, Layers *layers, b32 first, String8 wish, f64 wx, f64 wy, Index *old,
                            Out *msg, u64 *ms) {
    u64 t0 = OS_NowMs();
    busy_stage(a, "building the map");
    Index *ix = Idx_Make();
    Proj_Index(p, ix);
    /* a source that places every box itself: its boxes, as they come */
    b32 given = (Proj_Source(p) & Source_LayoutGiven) != 0;
    /* what the layers that are on say (the layout does not look at it: a layer moves nothing) */
    if (layers) {
        Layers_List(layers, ix);
        Out one = OutMake();
        for (u32 i = 0; i < a->layers_on_count; i++) {
            one.arena->pos = 0;
            Layers_Run(layers, p, ix, a->layers_on[i], &one);
            if (OutString(&one).size && msg) {
                msg->arena->pos = 0;
                OutStr(msg, OutString(&one));
            }
        }
        ArenaRelease(one.arena);
        Idx_Link(ix);
    }
    if (saves_for(a, p))
        Proj_LoadSaved(p, ix, first && !given); /* the layout of last time (first), labels, groups */
    else if (OutString(&a->groups).size) {
        Idx_Parse(ix, OutString(&a->groups), Str8Lit("groups"));
        Idx_Link(ix);
        if (Idx_Error(ix).size) {
            OS_EPrintF("warning: %.*s\n", Str8Expand(Idx_Error(ix)));
            Idx_ClearError(ix);
        }
    }
    if (!first && !given)
        for (u32 i = 0; i < ix->node_count; i++)
            ix->nodes[i].has_box = b_false; /* the view's layout is newer */
    if (wish.size && !first) {
        u32 at = Idx_Find(ix, wish);
        if (at != NODE_NONE) {
            /* inside its parent, wherever that is now: relative to the parent's old corner */
            Node *n = &ix->nodes[at];
            n->x = wx;
            n->y = wy;
            n->w = 1;
            n->h = 1;
            n->has_box = b_true;
        }
    }
    u64 t1 = OS_NowMs();
    busy_stage(a, "laying it out");
    /* laid out by lopan, unless the source gave every box (one missing,
     * and lopan lays it all out: a map with a hole in it is worse) */
    b32 all_boxes = given;
    for (u32 i = 0; i < ix->node_count && all_boxes; i++)
        all_boxes = ix->nodes[i].has_box;
    if (!all_boxes)
        Lay_Run(ix, first ? 0 : old, Lines_Parse(Settings_Get("lines")));
    u64 t2 = OS_NowMs();
    if (saves_for(a, p) && !given)
        Proj_Save(p, ix, Idx_Boxes);
    if (ms) {
        ms[0] = t1 - t0;
        ms[1] = t2 - t1;
    }
    return ix;
}

internal void draw_start(App *a);
internal void show_cursor(App *a);
internal void settings_apply(App *a, b32 theme_too);
internal void recent_add(App *a, String8 dir);

#include "app_work.c"

internal void close_project(App *a) {
    if (!a->proj)
        return;
    View_Clear(a->view);
    Proj_Close(a->proj);
    a->proj = 0;
    if (a->layers)
        Layers_Release(a->layers);
    a->layers = 0;
    a->layers_on_count = 0;
    a->inbox_path = Str8(0, 0);
    a->undo_count = a->redo_count = 0;
    if (a->window)
        SDL_SetWindowTitle(a->window, "lopan");
    if (!a->scripted && a->cursors[0]) {
        SDL_SetCursor(a->cursors[0]);
        a->cursor = 0;
    }
    recent_load(a);
    a->dirty = b_true;
}

/* What others said since last time: messages to the timeline, and places
 * to show when the settings allow an agent to move the map. */
/* `look`: read it whatever the watch says (a script: the watch may be told
 * later, as FSEvents on macOS is) */
internal void read_inbox(App *a, b32 look) {
    if (!a->proj || !a->inbox_path.size || View_Paused(a->view))
        return; /* paused: read when it ends, all at once */
    /* told nothing changed: nothing to read (a page, or no inotify: look) */
    if (!look && a->inbox_watch && OS_WatchPoll(a->inbox_watch) == 0)
        return;
    ArenaTemp t = ScratchGet(0, 0);
    InboxMsg *msgs;
    u32 n = Inbox_Read(t.arena, a->inbox_path, &a->inbox_at, &msgs);
    String8 allow = Settings_Get("agents"); /* move (the default), follow, show */
    for (u32 i = 0; i < n; i++) {
        InboxMsg *m = &msgs[i];
        if (Str8Match(m->kind, Str8Lit("focus"))) {
            b32 may =
                !Str8Match(allow, Str8Lit("show")) && (!Str8Match(allow, Str8Lit("follow")) || View_Following(a->view));
            if (may && View_Show(a->view, m->place, m->from, app_now(a))) {
                if (m->text.size)
                    View_Message(a->view, Str8Lit("say"), m->from, m->place, m->text, app_now(a));
            } else
                View_Message(a->view, Str8Lit("say"), m->from, m->place,
                             m->text.size ? m->text : Str8F(t.arena, TRF("wants to show %.*s"), Str8Expand(m->place)),
                             app_now(a));
        } else
            View_Message(a->view, m->kind, m->from, m->place, m->text, app_now(a));
        a->dirty = b_true;
    }
    ScratchRelease(t);
}

/* ---- settings ---- */

internal f32 base_scale(App *a) {
    f32 scale = a->scripted ? 1 : SDL_GetWindowDisplayScale(a->window);
    return scale > 0 ? scale : 1;
}

/* the settings as they are, applied to the window and shown in its panel */
/* a size as people read it: 0 B, 812 KB, 4.2 MB, 37 MB, 1.6 GB */
internal String8 size_text(Arena *arena, u64 bytes) {
    char const *units[] = { "B", "KB", "MB", "GB", "TB" };
    f64 x = (f64)bytes;
    u32 u = 0;
    while (x >= 1024 && u < 4) {
        x /= 1024;
        u++;
    }
    return u == 0 || x >= 10 ? Str8F(arena, "%.0f %s", x, units[u]) : Str8F(arena, "%.1f %s", x, units[u]);
}

internal void settings_apply(App *a, b32 theme_too) {
    String8 theme = Settings_Get("theme"), scale = Settings_Get("scale"), follow = Settings_Get("follow");
    if (theme_too) {
        a->dark = Str8Match(theme, Str8Lit("dark")) ? b_true
                  : Str8Match(theme, Str8Lit("light"))
                      ? b_false
                      : (!a->scripted && SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK);
        View_SetDark(a->view, a->dark);
    }
    f64 k = scale.size ? strtod((char *)Str8CStr(a->arena, scale), 0) : 1;
    if (k < 0.5 || k > 4)
        k = 1;
    View_SetScale(a->view, base_scale(a) * (f32)k);
    if (follow.size)
        View_SetFollow(a->view, Str8Match(follow, Str8Lit("on")));
    View_SetFolded(a->view, Str8Match(Settings_Get("panel"), Str8Lit("folded")));
    View_SetInfoFolded(a->view,
                       !Str8Match(Settings_Get("info"), Str8Lit("open"))); /* folded unless the lists were opened */
    View_SetFeedFolded(a->view, Str8Match(Settings_Get("log"), Str8Lit("folded")));
    View_SetPanelsHidden(a->view, Str8Match(Settings_Get("panels"), Str8Lit("hidden")));
    View_SetTilted(a->view, Str8Match(Settings_Get("view"), Str8Lit("3d")));
    /* a left drag pans; on code it picks text when the settings say `left select` */
    View_SetLeftPans(a->view, !Str8Match(Settings_Get("left"), Str8Lit("select")));
    /* how long lines are drawn: as the boxes are laid out. Before a project is
     * open; after, a change lays the map out again and the view follows then */
    if (!a->proj)
        View_SetLines(a->view, Lines_Parse(Settings_Get("lines")));
    {
        String8 sp = Settings_Get("split");
        View_SetSplit(a->view, sp.size ? (f32)strtod((char *)Str8CStr(a->arena, sp), 0) : 0.45f);
    }
    {
        String8 mm = Settings_Get("minimap");
        View_SetMiniSize(a->view, Str8Match(mm, Str8Lit("big")) ? 1 : Str8Match(mm, Str8Lit("off")) ? 2 : 0);
    }
    Arena *arena = a->arena;
    /* the language by its own name; none set: the system's, and which that is */
    String8 language = { 0 };
    {
        String8 codes[32], names[32], in_force = Tr_Language(), chosen = Settings_Get("language"), name = in_force;
        u32 n = Tr_Languages(arena, codes, names, ArrayCount(codes));
        for (u32 i = 0; i < n; i++)
            if (Str8Match(codes[i], in_force))
                name = names[i];
        language =
            chosen.size ? name : Str8F(arena, "%.*s (%.*s)", Str8Expand(Tr(Str8Lit("system"))), Str8Expand(name));
    }
    /* what lopan keeps on this machine, so it can be seen growing */
    String8 cache_dir = Settings_Get("cache").size ? Settings_Get("cache") : OS_UserDir(arena, OS_Dir_Cache);
    String8 state_dir = Settings_Get("state").size ? Settings_Get("state") : OS_UserDir(arena, OS_Dir_State);
    String8 cache_hint =
        Str8F(arena, "%.*s \xc2\xb7 %.*s", Str8Expand(TR("data that can be rebuilt")),
              Str8Expand(size_text(arena, OS_DirUsage(Str8PathJoin(arena, cache_dir, Str8Lit("lopan"))))));
    String8 state_hint =
        Str8F(arena, "%.*s \xc2\xb7 %.*s", Str8Expand(TR("saved layouts, labels and groups")),
              Str8Expand(size_text(arena, OS_DirUsage(Str8PathJoin(arena, state_dir, Str8Lit("lopan"))))));
    ViewSetting rows[] = {
        { Str8Lit("language"), language, TR("interface language"), b_false },
        { Str8Lit("theme"), theme.size ? theme : TR("system"), TR("light, dark or system"), b_false },
        { Str8Lit("grain"), Settings_Get("grain").size ? Settings_Get("grain") : Str8Lit("def"),
          TR("detail level a project opens at"), b_false },
        { Str8Lit("follow"), follow.size ? follow : TR("off"), TR("following mode"), b_false },
        { Str8Lit("agents"), Settings_Get("agents").size ? Settings_Get("agents") : Str8Lit("move"),
          TR("agents: move, follow or show"), b_false },
        { Str8Lit("lines"), Settings_Get("lines").size ? Settings_Get("lines") : Str8Lit("full"),
          TR("long lines: full, cut or wrap"), b_false },
        { Str8Lit("left"), Str8Match(Settings_Get("left"), Str8Lit("select")) ? Str8Lit("select") : Str8Lit("pan"),
          TR("left drag: select or pan"), b_false },
        { Str8Lit("minimap"),
          Str8Match(Settings_Get("minimap"), Str8Lit("big"))   ? Str8Lit("big")
          : Str8Match(Settings_Get("minimap"), Str8Lit("off")) ? Str8Lit("off")
                                                               : Str8Lit("small"),
          TR("minimap: small, big, off"), b_false },
        { Str8Lit("scale"), scale.size ? scale : Str8Lit("1"), TR("interface scale (0.5 to 4)"), b_true },
        { Str8Lit("editor"), Settings_Get("editor"), TR("editor command for e ({file}, {line})"), b_true },
        { Str8Lit("cache"), cache_dir, cache_hint, b_true },
        { Str8Lit("state"), state_dir, state_hint, b_true },
    };
    View_Settings(a->view, rows, ArrayCount(rows));
}

internal void setting_change(App *a, String8 key, b32 typed, String8 text) {
    char name[32];
    snprintf(name, sizeof(name), "%.*s", (int)Min(key.size, 30), (char *)key.str);
    String8 now = Settings_Get(name);
    if (!typed) {
        char const *next = 0;
        if (Str8Match(key, Str8Lit("theme")))
            next = Str8Match(now, Str8Lit("light")) ? "dark" : Str8Match(now, Str8Lit("dark")) ? "system" : "light";
        if (Str8Match(key, Str8Lit("grain")))
            next = Str8Match(now, Str8Lit("file"))        ? "interface"
                   : Str8Match(now, Str8Lit("interface")) ? "def"
                   : Str8Match(now, Str8Lit("block"))     ? "file"
                                                          : "block";
        if (Str8Match(key, Str8Lit("follow")))
            next = Str8Match(now, Str8Lit("on")) ? "off" : "on";
        if (Str8Match(key, Str8Lit("agents")))
            next = Str8Match(now, Str8Lit("follow")) ? "show" : Str8Match(now, Str8Lit("show")) ? "" : "follow";
        if (Str8Match(key, Str8Lit("left")))
            next = Str8Match(now, Str8Lit("select")) ? "" : "select";
        if (Str8Match(key, Str8Lit("lines")))
            next = Str8Match(now, Str8Lit("cut")) ? "wrap" : Str8Match(now, Str8Lit("wrap")) ? "" : "cut";
        if (Str8Match(key, Str8Lit("minimap")))
            next = Str8Match(now, Str8Lit("big")) ? "off" : Str8Match(now, Str8Lit("off")) ? "" : "big";
        if (Str8Match(key, Str8Lit("language"))) {
            /* the system's, then each there is a file for, then the system's again */
            String8 codes[32], names[32];
            u32 n = Tr_Languages(a->arena, codes, names, ArrayCount(codes)), at = n;
            for (u32 i = 0; i < n; i++)
                if (Str8Match(codes[i], now))
                    at = i;
            next = (char const *)Str8CStr(a->arena, at == n ? codes[0] : at + 1 < n ? codes[at + 1] : Str8(0, 0));
        }
        if (!next)
            return;
        text = Str8C(next); /* empty: back to what it is by itself */
    } else if (Str8Match(key, Str8Lit("cache")) || Str8Match(key, Str8Lit("state"))) {
        /* the system's own directory, typed back, is no setting */
        Settings_Set(name, Str8(0, 0));
        if (Str8Match(Str8Trim(text),
                      OS_UserDir(a->arena, Str8Match(key, Str8Lit("cache")) ? OS_Dir_Cache : OS_Dir_State)))
            text = Str8(0, 0);
    }
    if (!Settings_Set(name, text)) {
        View_Toast(a->view, TR("couldn't save the settings"), app_now(a));
    }
    if (Str8Match(key, Str8Lit("language")))
        Tr_Load(Settings_Get("language"));
    settings_apply(a, Str8Match(key, Str8Lit("theme")));
    if (Str8Match(key, Str8Lit("grain")))
        View_Toast(a->view, TR("applies to new projects  \xc2\xb7  g for this one"), app_now(a));
    if (Str8Match(key, Str8Lit("lines")) && a->proj)
        arrange(a, b_false); /* the boxes take the new width or height */
    if (Str8Match(key, Str8Lit("cache")) || Str8Match(key, Str8Lit("state")))
        View_Toast(a->view, TR("used from now on"), app_now(a));
}

/* ---- what the view asks for ---- */

internal void spawn_editor(App *a, String8 tmpl, String8 full, u32 line);

internal void open_editor(App *a, String8 path, u32 line) {
    Arena *arena = a->arena;
    Settings_Load(); /* as the file says now: it may have been edited by hand */
    String8 full = Str8PathJoin(arena, Proj_Root(a->proj), path);
    if (Proj_IsRemote(a->proj)) {
        /* the file is on another machine: an editor that can reach it, as
         * the remote's own setting says (remote.NAME.editor) */
        String8 place = Proj_RemotePlace(a->proj, arena);
        String8 remote = Str8Eat(&place, '\t');
        String8 tmpl = Proj_RemoteSetting(arena, remote, "editor");
        if (!tmpl.size) {
            char msg[240];
            int n = snprintf(msg, sizeof(msg),
                             TRF("the file is on another machine: set remote.%.*s.editor (docs/remote.md)"),
                             (int)Min(remote.size, 120), (char *)remote.str);
            View_Toast(a->view, Str8(msg, n), app_now(a));
            return;
        }
        spawn_editor(a, tmpl, Str8PathJoin(arena, place, path), line);
        return;
    }
    String8 tmpl = Settings_Get("editor");
    if (!tmpl.size)
        tmpl = OS_Env("LOPAN_EDITOR");
    if (!tmpl.size) {
        String8 ed = OS_Env("VISUAL"), term = OS_Env("TERMINAL");
        if (!ed.size)
            ed = OS_Env("EDITOR");
        if (ed.size && term.size)
            tmpl = Str8F(arena, "%.*s -e %.*s +{line} {file}", Str8Expand(term), Str8Expand(ed));
#if defined(_WIN32)
        else
            tmpl = Str8Lit("explorer.exe {file}");
#elif defined(__APPLE__)
        else
            tmpl = Str8Lit("open {file}");
#else
        else
            tmpl = Str8Lit("xdg-open {file}");
#endif
    }
    spawn_editor(a, tmpl, full, line);
}

/* the editor command, its {file} and {line} filled in, started */
internal void spawn_editor(App *a, String8 tmpl, String8 full, u32 line) {
    Arena *arena = a->arena;
    String8 argv[32];
    u32 argc = 0;
    String8 line_s = Str8F(arena, "%u", line);
    while (tmpl.size && argc < ArrayCount(argv)) {
        String8 word = Str8Eat(&tmpl, ' ');
        if (!word.size)
            continue;
        /* {file} and {line} anywhere in a word */
        Out o = OutMake();
        for (usize i = 0; i < word.size;) {
            if (Str8HasPrefix(Str8Skip(word, i), Str8Lit("{file}"))) {
                OutStr(&o, full);
                i += 6;
            } else if (Str8HasPrefix(Str8Skip(word, i), Str8Lit("{line}"))) {
                OutStr(&o, line_s);
                i += 6;
            } else {
                OutStr(&o, Str8(word.str + i, 1));
                i++;
            }
        }
        argv[argc++] = Str8Copy(arena, OutString(&o));
        ArenaRelease(o.arena);
    }
    if (!argc || !OS_Spawn(argv, argc, Proj_Root(a->proj)))
        View_Toast(a->view, Str8Lit("could not start the editor (set LOPAN_EDITOR)"), app_now(a));
}

internal void SDLCALL folder_picked(void *userdata, const char *const *list, int filter) {
    App *a = userdata;
    Unused(filter);
    if (!list || !list[0])
        return;
    a->pending_dir = SDL_strdup(list[0]);
    SDL_SetAtomicInt(&a->has_pending, 1);
    SDL_Event wake = { 0 };
    wake.type = SDL_EVENT_USER;
    SDL_PushEvent(&wake);
}

internal void run_commands(App *a) {
    for (;;) {
        if (a->job && needs_project(View_PeekCommand(a->view)))
            return; /* its turn comes when the job is done */
        ViewCmd c = View_NextCommand(a->view);
        if (c.kind != VCmd_None)
            a->dirty = b_true;
        switch (c.kind) {
        case VCmd_None:
            return;
        case VCmd_Quit:
            a->quit = b_true;
            break;
        case VCmd_CloseProject:
            close_project(a);
            return; /* nothing after it has a project to act on */
        case VCmd_Edit:
            open_editor(a, c.path, c.line);
            break;
        case VCmd_Export:
            export_page(a);
            break;
        case VCmd_Rescan:
            rescan(a);
            break;
        case VCmd_Pause:
            pause_project(a, c.line != 0);
            break;
        case VCmd_Page:
            page_ask(a, c.path, c.line);
            break;
        case VCmd_OpenProject:
            if (!a->scripted)
                SDL_ShowOpenFolderDialog(folder_picked, a, a->window, 0, false);
            break;
        case VCmd_Fullscreen:
            a->fullscreen = !a->fullscreen;
            SDL_SetWindowFullscreen(a->window, a->fullscreen);
            break;
        case VCmd_Op:
            do_op(a, &c);
            break;
        case VCmd_Undo:
            do_undo(a, b_false);
            break;
        case VCmd_Redo:
            do_undo(a, b_true);
            break;
        case VCmd_Grain: {
            /* the same project, cut at another grain */
            String8 next = Str8Copy(a->arena, c.text);
            /* what it was opened as: a directory, or NAME:dir for one on another
             * machine (whose root here is only where its map is kept) */
            String8 root = Str8Copy(a->arena, Proj_Root(a->proj));
            if (Proj_IsRemote(a->proj)) {
                String8 place = Proj_RemotePlace(a->proj, a->arena);
                String8 remote = Str8Eat(&place, '\t');
                root = Str8F(a->arena, "%.*s:%.*s", Str8Expand(remote), Str8Expand(place));
            }
            String8 keep = Str8Copy(a->arena, View_Selection(a->view));
            /* a source's own grain is said by its name */
            char const *by = Proj_Grains(a->proj).size               ? (char const *)Str8CStr(a->arena, next)
                             : Str8Match(next, Str8Lit("file"))      ? TRF("files")
                             : Str8Match(next, Str8Lit("interface")) ? TRF("interfaces")
                             : Str8Match(next, Str8Lit("block"))     ? TRF("blocks")
                                                                     : TRF("definitions");
            String8 label = Str8F(a->arena, TRF("indexing %.*s by %s"), Str8Expand(Str8PathBase(root)), by);
            /* a source that keeps its state cuts itself another way on its connection;
             * else (lopan on disk, a source that does not know grain) it is opened again */
            if (!grain_in_place(a, next, label)) {
                a->grain = next;
                open_project_as(a, root, label);
            }
            if (keep.size)
                View_Goto(a->view, keep);
            char msg[120];
            int n = snprintf(msg, sizeof(msg), TRF("detail: %.*s"), Str8Expand(next));
            View_Toast(a->view, Str8(msg, n), app_now(a));
        } break;
        case VCmd_Setting: {
            String8 key = Str8Copy(a->arena, c.path), text = Str8Copy(a->arena, c.text);
            setting_change(a, key, c.line == 1, text);
        } break;
        case VCmd_Pins:
            if (saves(a)) {
                ArenaTemp t = ScratchGet(0, 0);
                String8 path = Proj_DataPath(a->proj, t.arena, "pins");
                if (path.size) {
                    OS_MakeDirs(Str8PathDir(path));
                    if (c.text.size)
                        OS_FileWrite(path, c.text);
                    else
                        OS_Remove(path);
                }
                ScratchRelease(t);
            }
            break;
        case VCmd_Searched:
            if (saves(a)) {
                ArenaTemp t = ScratchGet(0, 0);
                String8 path = Proj_DataPath(a->proj, t.arena, "searched");
                if (path.size) {
                    OS_MakeDirs(Str8PathDir(path));
                    OS_FileWrite(path, c.text);
                }
                ScratchRelease(t);
            }
            break;
        case VCmd_Layer: {
            /* line 1: on, and not run yet; 2: on again; 0: off */
            u32 at = 0;
            while (at < a->layers_on_count && !Str8Match(a->layers_on[at], c.text))
                at++;
            if (c.line == 0) {
                if (at < a->layers_on_count)
                    a->layers_on[at] = a->layers_on[--a->layers_on_count];
            } else {
                if (at == a->layers_on_count && at < ArrayCount(a->layers_on))
                    a->layers_on[a->layers_on_count++] = Str8Copy(a->arena, c.text);
                if (c.line == 1)
                    layer_on(a, c.text); /* onto the map that is open: nothing is read or laid out again */
            }
        } break;
        case VCmd_Group: {
            /* on when there are none, off when there are */
            Index *ix = View_Index(a->view);
            b32 has = b_false;
            for (u32 i = 0; i < ix->node_count && !has; i++)
                has = ix->nodes[i].kind_id == Kind_Group;
            a->groups.arena->pos = 0;
            u32 made = 0;
            if (!has) {
                OutStr(&a->groups, Str8Lit("lopan\t1\n"));
                made = Group_Auto(ix, 16, &a->groups);
                if (!made)
                    a->groups.arena->pos = 0;
            }
            if (saves(a))
                Proj_SaveGroups(a->proj, OutString(&a->groups));
            char msg[120];
            int n = has    ? snprintf(msg, sizeof(msg), "%s", TRF("groups removed  \xc2\xb7  G to group again"))
                    : made ? snprintf(msg, sizeof(msg), TRF("%u groups  \xc2\xb7  G to remove them"), made)
                           : snprintf(msg, sizeof(msg), "%s", TRF("nothing here is big enough to group"));
            reindex(a, TR("grouping"), Str8(msg, n));
        } break;
        case VCmd_Label: {
            String8 with = OS_Env("LOPAN_LABELLER");
            if (!with.size)
                with = Str8Lit("head");
            Index *ix = View_Index(a->view);
            u32 added = Label_Run(ix, with, Proj_Root(a->proj), b_true);
            if (saves(a))
                Proj_Save(a->proj, ix, Idx_Labels);
            char msg[160];
            int n = snprintf(msg, sizeof(msg),
                             added == 1 ? TRF("%u new label from `%.*s`") : TRF("%u new labels from `%.*s`"), added,
                             (int)Min(with.size, 80), (char *)with.str);
            View_Toast(a->view, Str8(msg, n), app_now(a));
        } break;
        case VCmd_Copy:
            if (!a->scripted) {
                ArenaTemp t = ScratchGet(0, 0);
                SDL_SetClipboardText((char *)Str8CStr(t.arena, c.text));
                ScratchRelease(t);
            } else {
                free(a->copied);
                a->copied = (char *)malloc(c.text.size + 1);
                memcpy(a->copied, c.text.str, c.text.size);
                a->copied[c.text.size] = 0;
            }
            break;
        case VCmd_Arrange:
            arrange(a, c.line == 1); /* 1: afresh, no box kept */
            break;
        default:
            break;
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
    f32 title_w = g->text(g->ctx, Font_Bold, 34 * ui, x, y, Str8Lit("lopan"), ink, 0);
    /* which lopan this is, small beside its name */
    g->text(g->ctx, Font_Sans, 14 * ui, x + title_w + 10 * ui, y, Str8Lit(LOPAN_VERSION), dim, 0);
    g->text(g->ctx, Font_Sans, 15 * ui, x, y + 30 * ui, TR("a map of a code base"), dim, 0);
    y += 84 * ui;
    g->text(g->ctx, Font_Bold, 14 * ui, x, y, Str8Lit("Ctrl+O"), ink, 0);
    g->text(g->ctx, Font_Sans, 14 * ui, x + 70 * ui, y, TR("open a project directory"), ink, 0);
    y += 44 * ui;
    if (a->recent_count) {
        g->text(g->ctx, Font_Sans, 12 * ui, x, y, Str8Lit("recent"), dim, 0);
        y += 12 * ui;
        for (u32 i = 0; i < a->recent_count; i++) {
            f32 rh = 28 * ui;
            b32 over = a->mx >= x - 10 * ui && a->mx < x + 520 * ui && a->my >= y && a->my < y + rh;
            if (over)
                Gfx_Round(g, x - 10 * ui, y, 530 * ui, rh, 6 * ui,
                          a->dark ? Rgba(0xffffff, 0.08f) : Rgba(0x000000, 0.07f));
            String8 p = a->recent[i];
            String8 name = Str8PathBase(p);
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
        if (mx >= x - 10 * ui && mx < x + 520 * ui && my >= y && my < y + rh)
            return (i32)i;
        y += rh;
    }
    return -1;
}

/* the pointer says what a click would do */
internal void show_cursor(App *a) {
    if (a->scripted || !a->proj)
        return;
    if (!a->cursors[0]) {
        a->cursors[0] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
        a->cursors[1] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
        a->cursors[2] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_MOVE);
        a->cursors[3] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
    }
    u32 want = View_Cursor(a->view);
    if (want > 3)
        want = 0;
    if (want != a->cursor && a->cursors[want]) {
        SDL_SetCursor(a->cursors[want]);
        a->cursor = want;
    }
}

internal void draw(App *a) {
    GfxSdl_Begin(a->gfx, a->proj ? View_Background(a->view) : (a->dark ? Rgb(0x121416) : Rgb(0xe8e4da)));
    if (a->proj) {
        View_Draw(a->view, a->gfx, app_now(a));
        draw_working(a);
    } else
        draw_start(a);
    show_cursor(a);
    GfxSdl_End(a->gfx);
}

/* A PNG without compression: enough for pictures of the map, and it asks
 * nothing of the SDL version (SDL_SavePNG is newer than some SDL3s). */
internal u32 crc_of(u32 crc, u8 const *p, usize n) {
    static u32 table[256];
    if (!table[1])
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    crc = ~crc;
    for (usize i = 0; i < n; i++)
        crc = table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
    return ~crc;
}

internal void png_chunk(Out *o, char const *type, u8 const *data, usize n) {
    u8 len[4] = { (u8)(n >> 24), (u8)(n >> 16), (u8)(n >> 8), (u8)n };
    OutStr(o, Str8(len, 4));
    OutStr(o, Str8(type, 4));
    OutStr(o, Str8(data, n));
    u32 crc = crc_of(crc_of(0, (u8 const *)type, 4), data, n);
    u8 c[4] = { (u8)(crc >> 24), (u8)(crc >> 16), (u8)(crc >> 8), (u8)crc };
    OutStr(o, Str8(c, 4));
}

internal b32 save_png(SDL_Surface *shot, String8 path) {
    SDL_Surface *rgba = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA32);
    if (!rgba)
        return b_false;
    u32 w = (u32)rgba->w, h = (u32)rgba->h;
    Out raw = OutMake(), z = OutMake(), png = OutMake();
    for (u32 y = 0; y < h; y++) { /* each row: filter byte 0, then RGB */
        u8 *row = (u8 *)rgba->pixels + (usize)y * rgba->pitch;
        u8 *dst = (u8 *)ArenaPushAligned(raw.arena, 1 + (usize)w * 3, 1);
        *dst++ = 0;
        for (u32 x = 0; x < w; x++) {
            *dst++ = row[x * 4];
            *dst++ = row[x * 4 + 1];
            *dst++ = row[x * 4 + 2];
        }
    }
    String8 data = OutString(&raw);
    u8 zhead[2] = { 0x78, 0x01 };
    OutStr(&z, Str8(zhead, 2));
    u32 s1 = 1, s2 = 0;
    for (usize at = 0; at < data.size || at == 0;) { /* stored blocks of up to 65535 bytes */
        usize n = Min(data.size - at, 65535);
        u8 bh[5] = { (u8)(at + n >= data.size), (u8)n, (u8)(n >> 8), (u8)~n, (u8)(~n >> 8) };
        OutStr(&z, Str8(bh, 5));
        OutStr(&z, Str8(data.str + at, n));
        for (usize i = 0; i < n; i++) {
            s1 = (s1 + data.str[at + i]) % 65521;
            s2 = (s2 + s1) % 65521;
        }
        at += n;
        if (!n)
            break;
    }
    u8 adler[4] = { (u8)(s2 >> 8), (u8)s2, (u8)(s1 >> 8), (u8)s1 };
    OutStr(&z, Str8(adler, 4));
    u8 sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    u8 ihdr[13] = { (u8)(w >> 24),
                    (u8)(w >> 16),
                    (u8)(w >> 8),
                    (u8)w,
                    (u8)(h >> 24),
                    (u8)(h >> 16),
                    (u8)(h >> 8),
                    (u8)h,
                    8,
                    2,
                    0,
                    0,
                    0 };
    OutStr(&png, Str8(sig, 8));
    png_chunk(&png, "IHDR", ihdr, 13);
    png_chunk(&png, "IDAT", OutString(&z).str, OutString(&z).size);
    png_chunk(&png, "IEND", (u8 const *)"", 0);
    b32 ok = OS_FileWrite(path, OutString(&png));
    ArenaRelease(raw.arena);
    ArenaRelease(z.arena);
    ArenaRelease(png.arena);
    SDL_DestroySurface(rgba);
    return ok;
}

internal b32 screenshot(App *a, String8 path) {
    draw(a);
    if (fetch_wanted(a))
        draw(a); /* with the texts it lacked */
    SDL_Surface *shot = SDL_RenderReadPixels(a->renderer, 0);
    if (!shot)
        return b_false;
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
    struct {
        char const *name;
        u32 key;
    } keys[] = {
        { "escape", VKey_Escape },
        { "enter", VKey_Enter },
        { "backspace", VKey_Backspace },
        { "delete", VKey_Delete },
        { "tab", VKey_Tab },
        { "up", VKey_Up },
        { "down", VKey_Down },
        { "left", VKey_Left },
        { "right", VKey_Right },
        { "home", VKey_Home },
        { "f2", VKey_F2 },
        { "f5", VKey_F5 },
        { "pageup", VKey_PageUp },
        { "pagedown", VKey_PageDown },
        { "tab", VKey_Tab },
    };
    for (u32 i = 0; i < ArrayCount(keys); i++)
        if (Str8Match(s, Str8C(keys[i].name)))
            return keys[i].key;
    return VKey_None;
}

/* a script's click (`clicks` of them at once) and drag, as a hand would make them */
internal void press(View *v, u32 button, f32 x, f32 y, u32 clicks, u32 mods) {
    View_MouseMove(v, x, y);
    View_MouseDown(v, button, x, y, clicks, mods);
    View_MouseUp(v, button, x, y);
}
internal void drag(View *v, u32 button, f32 x0, f32 y0, f32 x1, f32 y1) {
    View_MouseMove(v, x0, y0);
    View_MouseDown(v, button, x0, y0, 1, 0);
    View_MouseMove(v, x1, y1);
    View_MouseUp(v, button, x1, y1);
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
        if (!cmd.size)
            continue;
        String8 rest = cmd;
        String8 word = Str8Eat(&rest, ' ');
        rest = Str8Trim(rest);
        f32 n[4] = { 0 };
        {
            String8 r = rest;
            for (int i = 0; i < 4 && r.size; i++) {
                String8 f = Str8Eat(&r, ' ');
                char buf[32];
                usize l = Min(f.size, 31);
                MemCopy(buf, f.str, l);
                buf[l] = 0;
                n[i] = (f32)atof(buf);
            }
        }
        draw(a); /* so that sizes and hot spots are those of this state */
        if (fetch_wanted(a))
            draw(a);                    /* with the texts it lacked (a project elsewhere) */
        SDL_RenderPresent(a->renderer); /* as a window would: else the renderer keeps every frame's work queued */
        if (!a->proj && !Str8Match(word, Str8Lit("open")) && !Str8Match(word, Str8Lit("shot")) &&
            !Str8Match(word, Str8Lit("wait"))) {
            fprintf(stderr, "script: %.*s needs a project (open DIR)\n", Str8Expand(word));
            fails++;
            continue;
        }
        if (Str8Match(word, Str8Lit("goto"))) {
            if (!View_Goto(a->view, rest)) {
                fprintf(stderr, "script: no node %.*s\n", Str8Expand(rest));
                fails++;
            }
        } else if (Str8Match(word, Str8Lit("pick"))) {
            if (!View_Pick(a->view, rest)) {
                fprintf(stderr, "script: no node %.*s\n", Str8Expand(rest));
                fails++;
            }
        } else if (Str8Match(word, Str8Lit("fit")))
            View_Fit(a->view);
        else if (Str8Match(word, Str8Lit("zoom")))
            View_Zoom(a->view, n[0]);
        else if (Str8Match(word, Str8Lit("search")))
            View_Search(a->view, rest);
        else if (Str8Match(word, Str8Lit("key"))) {
            /* ctrl+x: the letter with Ctrl held */
            if (rest.size == 6 && Str8HasPrefix(rest, Str8Lit("ctrl+")))
                View_Key(a->view, rest.str[5], VMod_Ctrl);
            else if (Str8Match(rest, Str8Lit("space")))
                View_Text(a->view, Str8Lit(" ")); /* a key that types, as space does */
            else
                View_Key(a->view, key_named(rest), 0);
        } else if (Str8Match(word, Str8Lit("unfold"))) {
            View_Unfold(a->view);
        } else if (Str8Match(word, Str8Lit("page"))) {
            View_PageGo(a->view, rest);
        } else if (Str8Match(word, Str8Lit("type"))) {
            for (usize i = 0; i < rest.size; i++)
                View_Text(a->view, Str8(rest.str + i, 1));
        } else if (Str8Match(word, Str8Lit("move")))
            View_MouseMove(a->view, n[0], n[1]);
        else if (Str8Match(word, Str8Lit("click")))
            press(a->view, VButton_Left, n[0], n[1], 1, 0);
        else if (Str8Match(word, Str8Lit("sclick")))
            press(a->view, VButton_Left, n[0], n[1], 1, VMod_Shift);
        else if (Str8Match(word, Str8Lit("dclick")))
            press(a->view, VButton_Left, n[0], n[1], 2, 0);
        else if (Str8Match(word, Str8Lit("rclick")))
            press(a->view, VButton_Right, n[0], n[1], 1, 0);
        else if (Str8Match(word, Str8Lit("drag")))
            drag(a->view, VButton_Left, n[0], n[1], n[2], n[3]);
        else if (Str8Match(word, Str8Lit("mdrag")))
            drag(a->view, VButton_Middle, n[0], n[1], n[2], n[3]);
        else if (Str8Match(word, Str8Lit("wheel")))
            View_Wheel(a->view, n[0], n[1], n[2], 0);
        else if (Str8Match(word, Str8Lit("wait")))
            a->clock += n[0];
        else if (Str8Match(word, Str8Lit("refresh"))) {
            /* a script's refresh looks now: a watch may be told what changed only
             * a moment later (FSEvents on macOS), and the script would not wait */
            if (a->proj)
                Proj_Touch(a->proj);
            refresh(a);
            read_inbox(a, b_true);
        } else if (Str8Match(word, Str8Lit("sh"))) {
            ArenaTemp t = ScratchGet(0, 0);
            if (system(Str8CStr(t.arena, rest)) != 0)
                fails++;
            ScratchRelease(t);
        } else if (Str8Match(word, Str8Lit("way"))) {
            u32 c = View_WayCount(a->view);
            for (u32 k = 0; k < c; k++)
                printf("%s%.*s", k ? " -> " : "", Str8Expand(View_WayAt(a->view, k)));
            printf("\n");
        } else if (Str8Match(word, Str8Lit("time"))) {
            /* how long a frame takes here: the best of a few, to stderr */
            u64 best = ~(u64)0;
            for (u32 k = 0; k < 5; k++) {
                u64 t0 = OS_NowMs();
                draw(a);
                u64 t = OS_NowMs() - t0;
                if (t < best)
                    best = t;
            }
            fprintf(stderr, "frame %llu ms\n", (unsigned long long)best);
        } else if (Str8Match(word, Str8Lit("related")))
            printf("%u %u\n", View_Related(a->view, b_false), View_Related(a->view, b_true));
        else if (Str8Match(word, Str8Lit("menu"))) {
            if (!View_MenuPick(a->view, rest)) {
                fprintf(stderr, "script: no such row in the menu: %.*s\n", Str8Expand(rest));
                fails++;
            }
        } else if (Str8Match(word, Str8Lit("pins")))
            printf("%u\n", View_PinCount(a->view));
        else if (Str8Match(word, Str8Lit("state"))) {
            String8 s = View_State(a->view, a->arena);
            printf("%.*s", Str8Expand(s));
        } else if (Str8Match(word, Str8Lit("copied")))
            printf("%s\n", a->copied ? a->copied : "");
        else if (Str8Match(word, Str8Lit("set"))) {
            String8 r = rest;
            String8 key = Str8Eat(&r, ' ');
            setting_change(a, key, r.size != 0, r);
        } /* set KEY [VALUE]: no value, the next one */
        else if (Str8Match(word, Str8Lit("layer")))
            View_ToggleLayer(a->view, rest);
        else if (Str8Match(word, Str8Lit("value"))) {
            String8 s = View_LayerValue(a->view, rest);
            printf("%.*s\n", Str8Expand(s));
        } else if (Str8Match(word, Str8Lit("print"))) {
            String8 s = View_Selection(a->view);
            printf("%.*s\n", Str8Expand(s));
        } else if (Str8Match(word, Str8Lit("close")))
            close_project(a);
        else if (Str8Match(word, Str8Lit("open"))) {
            open_project(a, rest);
            if (!a->proj)
                fails++;
        } else if (Str8Match(word, Str8Lit("shot"))) {
            if (!screenshot(a, rest)) {
                fprintf(stderr, "script: cannot write %.*s\n", Str8Expand(rest));
                fails++;
            }
        } else {
            fprintf(stderr, "script: unknown command %.*s\n", Str8Expand(word));
            fails++;
        }
        if (a->proj)
            run_commands(a);
        if (!Str8Match(word, Str8Lit("wait")) && !Str8Match(word, Str8Lit("refresh")))
            a->clock += 1.0; /* animations end */
    }
    return fails;
}

/* ---- events ---- */

internal u32 mods_now(void) {
    SDL_Keymod m = SDL_GetModState();
    return ((m & SDL_KMOD_SHIFT) ? VMod_Shift : 0) | ((m & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) ? VMod_Ctrl : 0) |
           ((m & SDL_KMOD_ALT) ? VMod_Alt : 0);
}

/* the two fingers: where they are between, how far apart */
internal void finger_pair(App *a, f32 *mx, f32 *my, f32 *dist) {
    *mx = (a->fingers[0].x + a->fingers[1].x) * 0.5f;
    *my = (a->fingers[0].y + a->fingers[1].y) * 0.5f;
    f32 dx = a->fingers[0].x - a->fingers[1].x, dy = a->fingers[0].y - a->fingers[1].y;
    *dist = sqrtf(dx * dx + dy * dy);
}

/* Fingers. One is the mouse (SDL makes it so): a tap selects, a drag pans,
 * and here a flick glides on and a long press opens the menu (there is no
 * right button). Two pinch and pan together; a quick tap of two zooms out. */
#define TAP_SLOP      12 /* pixels a still finger may wander (times the density) */
#define LONG_PRESS_MS 550
#define TWO_TAP_MS    300

internal void handle_finger(App *a, SDL_TouchFingerEvent *f, u32 type) {
    if (!a->proj)
        return;
    f32 x = f->x * a->gfx->w, y = f->y * a->gfx->h; /* given from 0 to 1 across the window */
    u64 now = OS_NowMs();
    i32 at = -1;
    for (u32 i = 0; i < a->finger_count; i++)
        if (a->fingers[i].id == f->fingerID)
            at = (i32)i;
    if (type == SDL_EVENT_FINGER_DOWN) {
        if (at >= 0 || a->finger_count == 2)
            return;
        a->fingers[a->finger_count].id = f->fingerID;
        a->fingers[a->finger_count].x = x;
        a->fingers[a->finger_count].y = y;
        if (++a->finger_count == 2) {
            a->pinching = b_true;
            a->press.held = b_false;
            View_MouseCancel(a->view);
            f32 d;
            finger_pair(a, &a->pair.mx, &a->pair.my, &d);
            a->pair.t0 = now;
            a->pair.moved = 0;
        } else {
            a->press.t0 = a->press.last = now;
            a->press.x0 = x;
            a->press.y0 = y;
            a->press.moved = 0;
            a->press.vx = a->press.vy = 0;
            a->press.held = b_true;
        }
    } else if (type == SDL_EVENT_FINGER_MOTION) {
        if (at < 0)
            return;
        if (a->finger_count == 2) {
            f32 mx0, my0, d0, mx1, my1, d1;
            finger_pair(a, &mx0, &my0, &d0);
            a->fingers[at].x = x;
            a->fingers[at].y = y;
            finger_pair(a, &mx1, &my1, &d1);
            View_PanBy(a->view, mx1 - mx0, my1 - my0);
            if (d0 > 1 && d1 > 1)
                View_ZoomBy(a->view, mx1, my1, d1 / d0);
            a->pair.moved += fabsf(mx1 - mx0) + fabsf(my1 - my0) + fabsf(d1 - d0);
        } else {
            f32 dx = x - a->fingers[at].x, dy = y - a->fingers[at].y;
            a->fingers[at].x = x;
            a->fingers[at].y = y;
            a->press.moved = fmaxf(a->press.moved, fabsf(x - a->press.x0) + fabsf(y - a->press.y0));
            /* how fast, smoothed over the last few moves */
            f32 dt = (f32)(now - a->press.last) / 1000.0f;
            if (dt > 0.001f) {
                a->press.vx = 0.6f * (dx / dt) + 0.4f * a->press.vx;
                a->press.vy = 0.6f * (dy / dt) + 0.4f * a->press.vy;
            }
            a->press.last = now;
        }
    } else { /* up, or taken away */
        if (at < 0)
            return;
        b32 last = a->finger_count == 1;
        if (last && !a->pinching && a->press.moved > TAP_SLOP * a->density && now - a->press.last < 80)
            View_Fling(a->view, a->press.vx, a->press.vy); /* let go while moving: a flick */
        if (a->finger_count == 2 && now - a->pair.t0 < TWO_TAP_MS && a->pair.moved < TAP_SLOP * a->density)
            View_ZoomBy(a->view, a->pair.mx, a->pair.my, 0.5); /* a tap of two fingers: back out */
        a->fingers[at] = a->fingers[--a->finger_count];
        a->press.held = b_false;
        if (a->finger_count == 0)
            a->pinching = b_false;
    }
}

/* a finger held still long enough: the menu, as a right click would open it.
 * Returns how long until it would be (ms), or -1 when no finger is waiting. */
internal i64 long_press(App *a) {
    if (!a->press.held || a->pinching || a->finger_count != 1)
        return -1;
    if (a->press.moved > TAP_SLOP * a->density) {
        a->press.held = b_false;
        return -1;
    }
    u64 now = OS_NowMs();
    if (now - a->press.t0 < LONG_PRESS_MS)
        return (i64)(a->press.t0 + LONG_PRESS_MS - now);
    a->press.held = b_false;
    View_MouseCancel(a->view);
    View_MouseDown(a->view, VButton_Right, a->press.x0, a->press.y0, 1, 0);
    a->dirty = b_true;
    return -1;
}

internal void handle(App *a, SDL_Event *e) {
    f32 d = a->density;
    /* the mouse a finger makes, or a real one: a finger's tap may wander further */
    if (a->proj && (e->type == SDL_EVENT_MOUSE_MOTION || e->type == SDL_EVENT_MOUSE_BUTTON_DOWN))
        View_SetTouch(a->view,
                      (e->type == SDL_EVENT_MOUSE_MOTION ? e->motion.which : e->button.which) == SDL_TOUCH_MOUSEID);
    /* while two fingers pinch, the mouse SDL makes of the first one is not listened to */
    if (a->pinching &&
        (e->type == SDL_EVENT_MOUSE_MOTION || e->type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
         e->type == SDL_EVENT_MOUSE_BUTTON_UP) &&
        (e->type == SDL_EVENT_MOUSE_MOTION ? e->motion.which : e->button.which) == SDL_TOUCH_MOUSEID)
        return;
    switch (e->type) {
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        handle_finger(a, &e->tfinger, e->type);
        break;
#if SDL_VERSION_ATLEAST(3, 4, 0)
    case SDL_EVENT_PINCH_UPDATE: /* a touchpad's pinch, where the system says it is one */
        if (a->proj)
            View_ZoomBy(a->view, a->mx, a->my, e->pinch.scale);
        break;
#endif
    case SDL_EVENT_QUIT:
        a->quit = b_true;
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        a->density = SDL_GetWindowPixelDensity(a->window);
        settings_apply(a, b_false);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        a->mx = e->motion.x * d;
        a->my = e->motion.y * d;
        if (a->proj)
            View_MouseMove(a->view, a->mx, a->my);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        u32 b = e->button.button == SDL_BUTTON_LEFT     ? VButton_Left
                : e->button.button == SDL_BUTTON_MIDDLE ? VButton_Middle
                : e->button.button == SDL_BUTTON_RIGHT  ? VButton_Right
                : e->button.button == SDL_BUTTON_X1     ? VButton_Back
                                                        : VButton_Forward;
        if (a->proj)
            View_MouseDown(a->view, b, e->button.x * d, e->button.y * d, e->button.clicks, mods_now());
        else if (b == VButton_Left) {
            i32 hit = start_hit(a, e->button.x * d, e->button.y * d);
            if (hit >= 0)
                open_project(a, a->recent[hit]);
        }
    } break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (a->proj && e->button.button == SDL_BUTTON_LEFT)
            View_MouseUp(a->view, VButton_Left, e->button.x * d, e->button.y * d);
        if (a->proj && e->button.button == SDL_BUTTON_MIDDLE)
            View_MouseUp(a->view, VButton_Middle, e->button.x * d, e->button.y * d);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (a->proj)
            View_Wheel(a->view, e->wheel.mouse_x * d, e->wheel.mouse_y * d, e->wheel.y, mods_now());
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (a->proj && !(SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT)))
            View_Text(a->view, Str8C(e->text.text));
        else if (!a->proj && e->text.text[0] == 'q')
            a->quit = b_true;
        break;
    case SDL_EVENT_KEY_DOWN: {
        u32 key = VKey_None, mods = mods_now();
        switch (e->key.key) {
        case SDLK_ESCAPE:
            key = VKey_Escape;
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            key = VKey_Enter;
            break;
        case SDLK_BACKSPACE:
            key = VKey_Backspace;
            break;
        case SDLK_DELETE:
            key = VKey_Delete;
            break;
        case SDLK_TAB:
            key = VKey_Tab;
            break;
        case SDLK_UP:
            key = VKey_Up;
            break;
        case SDLK_DOWN:
            key = VKey_Down;
            break;
        case SDLK_LEFT:
            key = VKey_Left;
            break;
        case SDLK_RIGHT:
            key = VKey_Right;
            break;
        case SDLK_HOME:
            key = VKey_Home;
            break;
        case SDLK_PAGEUP:
            key = VKey_PageUp;
            break;
        case SDLK_PAGEDOWN:
            key = VKey_PageDown;
            break;
        case SDLK_END:
            key = VKey_End;
            break;
        case SDLK_F2:
            key = VKey_F2;
            break;
        case SDLK_F5:
            key = VKey_F5;
            break;
        case SDLK_F11:
            View_Text(a->view, Str8Lit("F"));
            break;
        default:
            if ((mods & (VMod_Ctrl | VMod_Alt)) && e->key.key >= 'a' && e->key.key <= 'z')
                key = (u32)e->key.key;
            break;
        }
        if (!a->proj) {
            if (key == 'o' && (mods & VMod_Ctrl))
                SDL_ShowOpenFolderDialog(folder_picked, a, a->window, 0, false);
            if (key == 'q' && (mods & VMod_Ctrl))
                a->quit = b_true;
        } else if (key != VKey_None)
            View_Key(a->view, key, mods);
    } break;
    default:
        break;
    }
}

int main(int argc, char **argv) {
    if (argc > 1 && (!strcmp(argv[1], "--version") || !strcmp(argv[1], "-V"))) {
        printf("lopan-app " LOPAN_VERSION "\n");
        return 0;
    }
    App app = { 0 };
    App *a = &app;
    a->arena = ArenaAlloc(GB(1));
    Settings_Load();
    Tr_Load(Settings_Get("language"));
    a->groups = OutMake();
    String8 dir = { 0 }, script = { 0 };
    int width = 1400, height = 900;
    int theme = -1;
    for (int i = 1; i < argc; i++) {
        String8 s = Str8C(argv[i]);
        if (Str8Match(s, Str8Lit("--grain")) && i + 1 < argc)
            a->grain = Str8C(argv[++i]);
        else if (Str8Match(s, Str8Lit("--script")) && i + 1 < argc)
            script = Str8C(argv[++i]);
        else if (Str8Match(s, Str8Lit("--size")) && i + 1 < argc) {
            sscanf(argv[++i], "%dx%d", &width, &height);
        } else if (Str8Match(s, Str8Lit("--dark")))
            theme = 1;
        else if (Str8Match(s, Str8Lit("--light")))
            theme = 0;
        else if (Str8Match(s, Str8Lit("-h")) || Str8Match(s, Str8Lit("--help"))) {
            printf("lopan-app [DIR] [--grain def|block|line] [--dark|--light] [--size WxH] [--script COMMANDS]\n");
            return 0;
        } else if (!dir.size)
            dir = s;
        else {
            fprintf(stderr, "lopan-app: unexpected argument %s\n", argv[i]);
            return 2;
        }
    }
    a->scripted = script.size != 0;
    if (a->scripted)
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetAppMetadata("lopan", LOPAN_VERSION, "lopan");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "lopan-app: %s\n", SDL_GetError());
        return 1;
    }

    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
    flags |= a->scripted ? SDL_WINDOW_HIDDEN : SDL_WINDOW_HIGH_PIXEL_DENSITY;
    a->window = SDL_CreateWindow("lopan", width, height, flags);
    if (!a->window) {
        fprintf(stderr, "lopan-app: %s\n", SDL_GetError());
        return 1;
    }
#ifndef __EMSCRIPTEN__
    /* the window's icon (a page has its own). A desktop may take it from lopan.desktop instead: both are the logo */
    SDL_Surface *icon = SDL_LoadBMP_IO(SDL_IOFromConstMem(icon_bmp, icon_bmp_len), true);
    if (icon) {
        SDL_SetWindowIcon(a->window, icon);
        SDL_DestroySurface(icon);
    }
#endif
    a->renderer = SDL_CreateRenderer(a->window, a->scripted ? "software" : 0);
    if (!a->renderer) {
        fprintf(stderr, "lopan-app: %s\n", SDL_GetError());
        return 1;
    }
    if (!a->scripted)
        SDL_SetRenderVSync(a->renderer, 1);

    String8 fonts[Font_Count];
    find_fonts(a->arena, fonts);
    a->gfx = GfxSdl_Make(a->renderer, fonts);
    if (!a->gfx) {
        fprintf(stderr, "lopan-app: no usable font. Set LOPAN_FONT_SANS and LOPAN_FONT_MONO to .ttf files.\n");
        return 1;
    }
    GfxSdl_SetFallbackFinder(a->gfx, find_fallbacks);
    a->view = View_Make();
    a->density = a->scripted ? 1 : SDL_GetWindowPixelDensity(a->window);
    if (a->density <= 0)
        a->density = 1;
    settings_apply(a, b_true);
    if (theme >= 0) {
        a->dark = theme;
        View_SetDark(a->view, a->dark);
    } /* --dark and --light say it for this run */
    if (!a->grain.size)
        a->grain = Str8Copy(a->arena, Settings_Get("grain"));
    recent_load(a);

    if (dir.size)
        open_project(a, dir);

    if (a->scripted) {
        if (!a->proj) {
            fprintf(stderr, "lopan-app: --script needs a directory\n");
            return 2;
        }
        int fails = script_run(a, script);
        if (a->proj)
            Proj_Close(a->proj); /* a remote's connection ends with quit */
        SDL_Quit();
        return fails ? 1 : 0;
    }

    SDL_StartTextInput(a->window);
    worker_start(a);
    a->dirty = b_true;
    while (!a->quit) {
        /* Asleep until something happens: an event, the next look at the
         * disk, or the picture changing by itself (a caret blinks). Frames
         * are drawn back to back only while something moves. */
        b32 moving = (a->proj && View_Animating(a->view)) || (a->job && a->job->label.size); /* the note turns */
        SDL_Event e;
        b32 got;
        if (moving || a->dirty)
            got = SDL_PollEvent(&e);
        else {
            u64 now = OS_NowMs();
            i64 wait = a->proj ? (i64)a->next_refresh - (i64)now : 1000;
            f64 change = a->proj ? View_NextChange(a->view, app_now(a)) : -1;
            if (change >= 0 && change * 1000 < wait)
                wait = (i64)(change * 1000) + 1;
            i64 press = a->proj ? long_press(a) : -1; /* awake when a held finger becomes a menu */
            if (press >= 0 && press < wait)
                wait = press + 1;
            got = SDL_WaitEventTimeout(&e, (i32)Clamp(1, wait, 1000));
            if (change >= 0 && OS_NowMs() >= now + (u64)(change * 1000))
                a->dirty = b_true;
        }
        while (got) {
            /* a wake-up (the worker is done, a folder was picked) draws nothing by itself */
            if (e.type != SDL_EVENT_USER) {
                handle(a, &e);
                a->dirty = b_true;
            }
            got = SDL_PollEvent(&e);
        }
        if (a->proj)
            long_press(a);
        job_poll(a);
        if (SDL_GetAtomicInt(&a->has_pending) && !a->job) {
            SDL_SetAtomicInt(&a->has_pending, 0);
            open_project(a, Str8C(a->pending_dir));
            SDL_free(a->pending_dir);
            a->dirty = b_true;
        }
        if (a->proj)
            run_commands(a);
        if (a->proj)
            read_inbox(a, b_false);
        if (a->proj && !a->job && OS_NowMs() >= a->next_refresh) {
            a->next_refresh = OS_NowMs() + REFRESH_MS;
            refresh(a); /* on the worker, if the watch says anything changed */
        }
        if (!a->dirty && !(a->proj && View_Animating(a->view)) && !(a->job && a->job->label.size))
            continue;
        /* nobody can see it: drawn when it is shown again */
        if (SDL_GetWindowFlags(a->window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN)) {
            a->dirty = b_false;
            continue;
        }
        a->dirty = b_false;
        draw(a);
        SDL_RenderPresent(a->renderer);
        fetch_wanted(a); /* what that frame lacked: drawn again when it comes */
    }
    if (a->job)
        Proj_Interrupt(a->job->proj); /* quitting: a question to a source that went quiet is not waited for */
    worker_stop(a);
    if (a->proj)
        Proj_Close(a->proj); /* a remote's connection ends with quit */
    SDL_Quit();
    return 0;
}
