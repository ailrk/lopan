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

/* an agent's program that asked this window something */
typedef struct {
    u64 key, program; /* Desk_Key, Desk_Program */
    u8 id[12];
    Seen *seen; /* what it has seen of this map; with the job that answers it, while one runs */
} DeskReader;

/* The user wrote to a session and let it read this map: the word that lay with the message. The first program that brings it
 * gets the yes, once the message was handed on */
typedef struct {
    u64 number, session; /* the message's; the session's number, hashed */
    u8 word[12];
    b32 got;
} DeskPass;

typedef struct {
    Arena *arena;
    SDL_Window *window;
    SDL_Renderer *renderer;
    Gfx *gfx;
    char *copied;      /* a script has no clipboard: what would have gone there */
    SDL_Rect caret_at; /* as the system was told last */
    int caret_in;
    b32 drew_at_work; /* a frame was drawn while a job ran: it may lack something */
    b32 dirty;        /* the picture is not what is on the screen: draw */
    /* the inbox (docs/inbox.md): messages from other programs, watched like the files */
    String8 inbox_path;
    u64 inbox_at; /* read up to here */
    OS_Watch *inbox_watch;
    SDL_Cursor *cursors[8]; /* as View_Cursor counts them */
    u32 cursor;
    View *view;
    Project *proj;
    String8 grain;      /* the map shown is cut at this one */
    String8 grain_said; /* on the command line, for the first place opened; empty once that is */
    String8 place;      /* the project shown, as it was asked for (opened_as: as its source answered) */
    Out grains;         /* a script's own copy of the grains kept (app_grains.c) */
    b32 grains_read;
    String8 recent[12];
    u32 recent_count;
    f32 density; /* pixels per window unit */
    b32 scripted, quit, dark, fullscreen;
    u64 quit_ms;     /* since when it is quitting */
    SDL_Keymod mods; /* Shift, Ctrl and the like, as they were at the event being handled (mods_follow) */
    b32 let_go;      /* and its source is no longer waited for */
    /* a source said it places every box, and one had none: its layout was
     * given up for lopan's. Which node (the first), to say so once */
    char no_box[200], no_box_said[200];
    b32 no_box_new;
    f64 clock; /* scripted: the time we pretend it is */
    u64 next_refresh;
    u64 window_number;       /* its own, for what is written to a session */
    u64 next_sessions;       /* when to look which agents' sessions there are */
    b32 agent_word;          /* what calls lopan-agent in a terminal is settled (say_agent_word) */
    b32 older_too;           /* those of an older lopan as well: the list of them is open */
    u64 next_start;          /* when to look what there is of agents, for who begins with one */
    SDL_Thread *connect;     /* runs `lopan-agent setup claude`; 0: it doesn't */
    SDL_AtomicInt connected; /* it has ended */
    i32 connect_exit;
    String8 last_session; /* the one last written to from this map, by the agent's number */
    /* agents' questions for this map (app_reader.c) */
    Desk desk;
    OS_Watch *desk_watch;
    DeskReader desk_readers[16];
    u32 desk_reader_count;
    DeskPass passes[16];
    u32 pass_count;
    u64 desk_look, desk_tidy;
    b32 desk_waits; /* there may be questions */
    /* edits done here, as what undoes them (and what redoes them) */
    Out groups;            /* the groups in force, as a lopan file; empty: none */
    Layers *layers;        /* the layers this project can show */
    String8 layers_on[32]; /* the ones switched on: run again whenever the index changes */
    u32 layers_on_count;
    String8 layers_there[32]; /* those asked of the source, which makes them (layer-ask): not run here */
    u32 layers_there_count;
    String8 layer_awaited; /* the one of these that is shown when it comes; empty: none */
    String8 undo[64], redo[64];
    u32 undo_count, redo_count;
    char *pending_dir; /* picked in the folder dialog, to open on the main thread; 0: there was no dialog */
    SDL_AtomicInt has_pending;
    /* start screen */
    f32 mx, my;
    u8 refused_place[1100], refused_why[600]; /* what could not be opened from it, and why: until the next is opened */
    u32 refused_place_len, refused_why_len;
    f32 refused_y; /* where that begins: a row under it can't be clicked */
    /* touch: one finger is the mouse (SDL makes it so); two pinch and pan */
    struct {
        SDL_FingerID id;
        f32 x, y;
    } fingers[2];
    u32 finger_count;
    WheelKind wheel; /* a touchpad or a wheel */
    b32 pinching;    /* since the second finger came, until the last one goes: no mouse from touch */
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
    i32 job_done;    /* the worker is done: written with release, read with acquire */
    u8 trouble[256]; /* what was last said to be wrong with the source (source_trouble) */
    u32 trouble_len;
    b32 end_asked,
        end_said; /* F5 on a source that owes an answer: once, and it is said what a second does; and that it was done */
    Out pins_was;           /* the pins as this window last had them from the file (pins_show) */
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
    { "%WINDIR%/Fonts/consolab.ttf", "%WINDIR%/Fonts/courbd.ttf", 0 },
};
static char const *system_fallback[] = { "%WINDIR%/Fonts/msyh.ttc", "%WINDIR%/Fonts/YuGothR.ttc",
                                         "%WINDIR%/Fonts/malgun.ttf", 0 };
#elif defined(__APPLE__)
static char const *system_font[Font_Count][3] = {
    { "/System/Library/Fonts/Supplemental/Arial.ttf", "/Library/Fonts/Arial.ttf", 0 },
    { "/System/Library/Fonts/Supplemental/Arial Bold.ttf", "/Library/Fonts/Arial Bold.ttf", 0 },
    { "/System/Library/Fonts/Menlo.ttc", "/System/Library/Fonts/Monaco.ttf", 0 },
    { 0 }, /* (its bold is another face in Menlo's own file) */
};
static char const *system_fallback[] = { "/System/Library/Fonts/Hiragino Sans GB.ttc",
                                         "/System/Library/Fonts/AppleSDGothicNeo.ttc",
                                         "/System/Library/Fonts/Supplemental/Arial Unicode.ttf", 0 };
#else
static char const *system_font[Font_Count][3] = { { 0 }, { 0 }, { 0 }, { 0 } };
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
    char const *env[Font_Count] = { "LOPAN_FONT_SANS", "LOPAN_FONT_BOLD", "LOPAN_FONT_MONO", "LOPAN_FONT_MONO_BOLD" };
    char const *file[Font_Count] = { "fonts/sans.ttf", "fonts/bold.ttf", "fonts/mono.ttf", "fonts/mono-bold.ttf" };
    /* (spacing 0: letters of their own widths. Without it a system that has neither may offer one for code. charset: the
     * plain letters, as fontconfig always offers something, perhaps a font for another script alone) */
    char const *fc[Font_Count][3] = {
        { "DejaVu Sans:style=Book:spacing=0:charset=20-7e", "sans-serif:spacing=0", 0 },
        { "DejaVu Sans:bold:spacing=0:charset=20-7e", "sans-serif:bold:spacing=0", 0 },
        { "DejaVu Sans Mono:style=Book", "monospace", 0 },
        { "DejaVu Sans Mono:bold", "monospace:bold", 0 },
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
    if (Str8Match(paths[Font_MonoBold], paths[Font_Mono]))
        paths[Font_MonoBold].size = 0; /* fontconfig had no bold one, and offers what there is */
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
        b32 there = OS_StatPath(line).kind == OS_Kind_Dir || Proj_PlaceIsRemote(line, 0, 0, 0);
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
    OS_FileWritePrivate(path, OutString(&o)); /* (a place may be typed with a password in it) */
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
/* A source that places every box sent a node without one (`id`), so the
 * whole map is laid out by lopan; or it didn't (id empty). Told where the
 * command was typed at once, and on the map when the index is shown
 * (layout_given_up_notice): once for a node, not at every refresh. */
internal void layout_given_up(App *a, String8 id) {
    if (!id.size) {
        a->no_box_said[0] = 0; /* sound again: a next time is said again */
        return;
    }
    usize n = Min(id.size, sizeof(a->no_box) - 1);
    b32 said = strlen(a->no_box_said) == n && !memcmp(a->no_box_said, id.str, n);
    if (said)
        return;
    MemCopy(a->no_box, id.str, n);
    a->no_box[n] = 0;
    MemCopy(a->no_box_said, a->no_box, n + 1);
    a->no_box_new = b_true;
    fprintf(stderr,
            "lopan: the source places every box (layout-given), but %s has none: its layout is given up, and "
            "lopan lays the map out\n",
            a->no_box);
}

internal Index *build_index(App *a, Project *p, Layers *layers, b32 first, String8 wish, f64 wx, f64 wy, Index *old,
                            Out *msg, u64 *ms) {
    u64 t0 = OS_NowMs();
    busy_stage(a, "building the map");
    Index *ix = Proj_IndexNew(p, old);
    /* a source that places every box itself: its boxes, as they come */
    b32 given = (Proj_Source(p) & Source_LayoutGiven) != 0;
    /* what the layers that are on say (the layout does not look at it: a layer moves nothing) */
    if (layers) {
        Layers_List(layers, ix);
        Out one = OutMake();
        for (u32 i = 0; i < a->layers_on_count; i++) {
            ArenaClear(one.arena);
            Layers_Run(layers, ix, a->layers_on[i], &one);
            if (OutString(&one).size && msg) {
                ArenaClear(msg->arena);
                OutStr(msg, OutString(&one));
            }
        }
        ArenaRelease(one.arena);
        Idx_LinkAttrs(ix); /* (a layer with lines has linked them itself: Layers_Take) */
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
    u32 first_without = NODE_NONE;
    for (u32 i = 0; i < ix->node_count && all_boxes; i++) {
        all_boxes = ix->nodes[i].has_box;
        if (!all_boxes)
            first_without = i;
    }
    if (given)
        layout_given_up(a, first_without == NODE_NONE ? Str8(0, 0) : ix->nodes[first_without].id);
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
internal String8 opened_as(App *a);
internal void pins_show(App *a, String8 pins);

#include "app_grains.c"
internal void desk_open(App *a);                     /* app_reader.c, which needs the jobs of app_work.c */
internal b32 agent_shows(App *a, InboxMsg const *m); /* here, for app_reader.c */
internal void read_inbox(App *a, b32 look);
#include "app_work.c"
#include "app_reader.c"

internal void close_project(App *a) {
    if (!a->proj)
        return;
    View_Clear(a->view);
    Proj_Close(a->proj);
    a->proj = 0;
    if (a->layers)
        Layers_Release(a->layers);
    a->layers = 0;
    a->layers_on_count = a->layers_there_count = 0;
    a->layer_awaited = Str8(0, 0);
    a->inbox_path = Str8(0, 0);
    a->last_session = Str8(0, 0);
    desk_close(a);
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

internal String8 wants_to_show(Arena *arena, String8 place) {
    u32 count = 1;
    for (usize i = 0; i < place.size; i++)
        count += place.str[i] == '\n';
    return count > 1 ? Str8F(arena, TRF("wants to show %u places"), count)
                     : Str8F(arena, TRF("wants to show %.*s"), Str8Expand(place));
}

/* An agent asks for a place, or several: the map goes there if the settings let it, else the log says where it pointed.
 * False: the map did not move */
internal b32 agent_shows(App *a, InboxMsg const *m) {
    String8 allow = Settings_Get("agents"); /* move (the default), follow, show */
    b32 may = !Str8Match(allow, Str8Lit("show")) && (!Str8Match(allow, Str8Lit("follow")) || View_Following(a->view));
    b32 moved = may && View_Show(a->view, m->place, m->from, m->session, app_now(a));
    ArenaTemp t = ScratchGet(0, 0);
    if (m->text.size || !moved)
        View_Message(a->view, Str8Lit("say"), m->from, m->session, m->number, m->place,
                     m->text.size ? m->text : wants_to_show(t.arena, m->place), app_now(a));
    ScratchRelease(t);
    return moved;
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
    for (u32 i = 0; i < n; i++) {
        InboxMsg *m = &msgs[i];
        pass_said(a, m);
        if (Str8Match(m->kind, Str8Lit("focus")))
            agent_shows(a, m);
        else
            View_Message(a->view, m->kind, m->from, m->session, m->number, m->place, m->text, app_now(a));
        a->dirty = b_true;
    }
    ScratchRelease(t);
}

/* a session's folder as it is shown: from the home folder on, and nothing in it that could turn or hide what stands beside it */
internal String8 folder_said(Arena *arena, String8 folder) {
    String8 home = OS_Env("HOME");
    if (home.size > 1 && Str8HasPrefix(folder, home) && (folder.size == home.size || folder.str[home.size] == '/'))
        folder = Str8Cat2(arena, Str8Lit("~"), Str8Skip(folder, home.size));
    return View_Said(arena, folder);
}

/* the agents' sessions that run, as they are now: looked at more often while something waits for one */
internal void say_agent_word(App *a);
internal void read_sessions(App *a, b32 look) {
    if (!a->proj || !a->inbox_path.size)
        return;
    /* (a window that a script drives doesn't look for them by itself: they are this machine's, and none of the test's) */
    b32 older = View_ChatChooses(a->view) && !a->scripted;
    if (!look && older == a->older_too && OS_NowMs() < a->next_sessions)
        return;
    if (!a->scripted)
        a->older_too = older;
    a->next_sessions = OS_NowMs() + (View_ChatWaits(a->view) ? 200 : 1000);
    ArenaTemp t = ScratchGet(0, 0);
    /* (not its root: elsewhere that is lopan's own folder, or one on another machine, which may be called as one here) */
    SessionsOf map = { .folders = Proj_Folders(a->proj), .last = a->last_session };
    AgentSession *all;
    u32 left_out, n = Sessions_List(t.arena, &map, &all, &left_out);
    if (a->older_too)
        say_agent_word(a);
    if (a->older_too) { /* (all the user's programs are gone through: only while someone looks) */
        AgentSession *more = PushArray(t.arena, AgentSession, SESSIONS_MOST);
        MemCopy(more, all, sizeof(*all) * n);
        all = more;
        n = Sessions_Older(t.arena, all, n, SESSIONS_MOST);
    }
    for (u32 i = 0; i < n; i++) {
        AgentSession *s = &all[i];
        s->folder = folder_said(t.arena, s->root);
        s->name = View_Said(t.arena, s->name);
        s->from = View_Said(t.arena, s->from);
        if (s->can == Session_TakesNone)
            s->why_not = Str8Match(s->from, Str8Lit("claude"))    ? TR("start it again")
                         : Str8Match(s->from, Str8Lit("copilot")) ? TR("connect it with `lopan-agent setup copilot`")
                                                                  : TR("lopan has no way to this agent yet");
        else if (s->can == Session_OtherLopan)
            s->why_not = TR("runs with another version of lopan: start it again");
        else if (s->can == Session_NotSetUp)
            s->why_not = TR("not set up yet: see below");
        else if (s->can == Session_Older)
            s->why_not = TR("Started with an older lopan: start them again");
    }
    /* two windows on one project hear the same inbox: what each writes has a number of its own. (Where this is in memory
     * differs from one window to the next, also where two are opened at the same moment) */
    if (!a->window_number)
        a->window_number = Str8Hash(Str8F(t.arena, "%p %llu %llu", (void *)a, (unsigned long long)OS_UnixTime(),
                                          (unsigned long long)OS_NowMs())) %
                           CHAT_WINDOW_DIGITS;
    u64 ms = (OS_UnixTime() * 1000 + OS_NowMs() % 1000) % 10000000000ull;
    if (View_SetSessions(a->view, all, n, left_out, OS_UnixTime(), ms * CHAT_WINDOW_DIGITS + a->window_number))
        a->dirty = b_true;
    ScratchRelease(t);
}

/* ---- the first minute with an agent (view_start.c) ---- */

internal b32 under_git(String8 folder) {
    ArenaTemp t = ScratchGet(0, 0);
    b32 found = b_false;
    for (String8 dir = folder; dir.size > 1 && !found;) {
        found = OS_StatPath(Str8PathJoin(t.arena, dir, Str8Lit(".git"))).kind != OS_Kind_None;
        String8 up = Str8PathDir(dir);
        if (up.size >= dir.size)
            break;
        dir = up;
    }
    ScratchRelease(t);
    return found;
}

internal String8 agent_program(Arena *arena);
/* What calls it in a terminal: settled once, and only when a text could name it, as it is asked for its version */
internal void say_agent_word(App *a) {
    if (a->scripted || a->agent_word)
        return;
    a->agent_word = b_true;
    if (Agent_KnowsWait(Str8Lit("lopan-agent")))
        return;
    ArenaTemp t = ScratchGet(0, 0);
    String8 path = agent_program(t.arena);
    b32 plain = b_true;
    for (usize i = 0; i < path.size; i++) {
        u8 c = path.str[i];
        plain &= (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '.' ||
                 c == '-' || c == '_' || c == ':';
    }
    if (Agent_KnowsWait(path))
        View_SetAgentWord(a->view, plain ? path : Str8F(t.arena, "\"%.*s\"", Str8Expand(path)));
    ScratchRelease(t);
}

/* (a window that a script drives is told by it, `agent-here`: what runs on this machine is none of the test's) */
internal void read_start(App *a) {
    if (a->scripted || !View_StartAsks(a->view) || OS_NowMs() < a->next_start)
        return;
    a->next_start = OS_NowMs() + 1000;
    say_agent_word(a);
    ArenaTemp t = ScratchGet(0, 0);
    AgentHere here = { .claude = Claude_There(), .runs = Agent_None };
    for (String8 rest = Proj_Folders(a->proj); rest.size;) {
        String8 folder = Str8Eat(&rest, '\n');
        here.folder = b_true;
        here.runs = Max(here.runs, Agent_RunsIn(folder));
    }
    here.copilot = OS_FindProgram(t.arena, Str8Lit("copilot")).size != 0;
    here.history = Proj_FilesHere(a->proj) && under_git(Proj_Root(a->proj));
    if (View_SetAgentHere(a->view, here, app_now(a)))
        a->dirty = b_true;
    ScratchRelease(t);
}

/* lopan-agent, beside this program or on the PATH */
internal String8 agent_program(Arena *arena) {
#ifdef _WIN32
    String8 name = Str8Lit("lopan-agent.exe");
#else
    String8 name = Str8Lit("lopan-agent");
#endif
    String8 beside = Str8PathJoin(arena, Str8PathDir(OS_ExePath(arena)), name);
    return OS_StatPath(beside).kind == OS_Kind_File ? beside : OS_FindProgram(arena, Str8Lit("lopan-agent"));
}

internal i32 connect_run(b32 dry) {
    Arena *arena = ArenaAlloc(MB(64));
    String8 argv[] = { agent_program(arena), Str8Lit("setup"), Str8Lit("claude"), Str8Lit("--dry-run") };
    i32 exit = 127;
    if (argv[0].size)
        OS_Run(arena, argv, dry ? 4 : 3, Str8(0, 0), Str8(0, 0), b_true, &exit);
    ArenaRelease(arena);
    return exit;
}

internal int SDLCALL connect_work(void *data) {
    App *a = data;
    a->connect_exit = connect_run(b_false);
    SDL_SetAtomicInt(&a->connected, 1);
    SDL_Event wake = { .type = SDL_EVENT_USER };
    SDL_PushEvent(&wake);
    return 0;
}

/* lopan-agent setup claude ends with that if it finds no `claude`: a window has not a shell's PATH */
#define SETUP_NO_CLAUDE    3
#define SETUP_OTHER_SERVER 4 /* all is done, but a server called lopan was there that isn't ours: it is left as it is */

internal void connect_said(App *a, i32 exit, b32 set_up) {
    View_SetOtherServer(a->view, exit == SETUP_OTHER_SERVER);
    if (exit == SETUP_OTHER_SERVER)
        exit = 0;
    String8 why = exit == SETUP_NO_CLAUDE ? TR("`claude` was not found. Run this in the terminal you start it from:")
                  : exit                  ? TR("That didn't work. In a terminal, this says why:")
                  : set_up                ? Str8(0, 0)
                                          : TR("This needs Claude Code 2.1.287 or later. Update it, then try again.");
    View_Connected(a->view, why, exit != 0, app_now(a));
    a->next_start = 0;
    a->dirty = b_true;
}

/* The user's click, and nothing else, changes their settings: it takes seconds, so a thread of its own does it. A script is
 * not the user: it is only shown how it would go */
internal void connect_begin(App *a) {
    if (a->scripted) {
        connect_said(a, connect_run(b_true), b_true);
        return;
    }
    if (a->connect)
        return;
    SDL_SetAtomicInt(&a->connected, 0);
    a->connect = SDL_CreateThread(connect_work, "connect", a);
    if (!a->connect)
        connect_said(a, 127, b_false);
}

internal void connect_poll(App *a) {
    if (!a->connect || !SDL_GetAtomicInt(&a->connected))
        return;
    SDL_WaitThread(a->connect, 0);
    a->connect = 0;
    connect_said(a, a->connect_exit, Claude_There() == Claude_SetUp);
}

internal void session_write(App *a, ViewCmd *c) {
    UserMsg m = { .number = c->number,
                  .root = Proj_Root(a->proj),
                  .desk = Proj_FilesHere(a->proj) ? Str8(0, 0)
                          : a->desk.arena         ? a->desk.id
                                                  : Str8Lit("-"),
                  .place = c->key,
                  .text = c->text,
                  .kind = c->line == 1   ? Mail_Now
                          : c->line == 2 ? Mail_Drop
                                         : Mail_Write };
    String8 session = Session_Number(a->arena, c->path);
    if (c->may_read && m.kind != Mail_Drop)
        m.pass = pass_make(a, c->number, session);
    if (!Session_Write(c->path, m)) {
        pass_drop(a, c->number);
        View_NotWritten(a->view, c->number);
        return;
    }
    /* the next time this map is open it stands high in the list */
    if (session.size && !Str8Match(session, a->last_session)) {
        a->last_session = session;
        if (saves(a))
            Session_SetLast(Proj_Root(a->proj), session);
    }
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
    View_SetStatsFolded(a->view,
                        !Str8Match(Settings_Get("stats"), Str8Lit("open"))); /* folded unless the card was opened */
    View_SetFeedFolded(a->view, Str8Match(Settings_Get("log"), Str8Lit("folded")));
    View_SetStartAway(a->view, Str8Match(Settings_Get("agent-card"), Str8Lit("away")));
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
        /* a file that is read only, as one a package manager made: said, with where it is */
        String8 path = Settings_Path(a->arena);
        char msg[300];
        int n = snprintf(msg, sizeof(msg), TRF("couldn't save the settings: %.*s can't be written"),
                         (int)Min(path.size, 200), (char *)path.str);
        View_Toast(a->view, Str8(msg, n), app_now(a));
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
    if (!Proj_FilesHere(a->proj)) {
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
        View_Toast(a->view, TR("could not start the editor (set LOPAN_EDITOR)"), app_now(a));
}

/* The folder dialog has ended, on whatever thread. No list: it could not be shown; an empty one: the user left it,
 * for which SDL gives an empty name where the dialog is zenity */
internal void SDLCALL folder_picked(void *userdata, const char *const *list, int filter) {
    App *a = userdata;
    Unused(filter);
    if (list && (!list[0] || !list[0][0]))
        return;
    a->pending_dir = list ? SDL_strdup(list[0]) : 0;
    SDL_SetAtomicInt(&a->has_pending, 1);
    SDL_Event wake = { 0 };
    wake.type = SDL_EVENT_USER;
    SDL_PushEvent(&wake);
}

internal void folder_take(App *a) {
    if (!SDL_GetAtomicInt(&a->has_pending) || a->job)
        return;
    SDL_SetAtomicInt(&a->has_pending, 0);
#if defined(_WIN32) || defined(__APPLE__)
    String8 none = TR("The folder dialog did not open. `lopan DIR` in a terminal opens a folder.");
#else
    String8 none =
        TR("No folder dialog here: it needs xdg-desktop-portal or zenity. `lopan DIR` in a terminal opens a folder.");
#endif
    if (a->pending_dir)
        open_project(a, Str8C(a->pending_dir));
    else
        open_refused(a, Str8(0, 0), none);
    SDL_free(a->pending_dir);
    a->pending_dir = 0;
    a->dirty = b_true;
}

/* a file of the project's own data (pins, searches), written; with no text, removed when `empty_removes` */
internal void save_data(App *a, char const *name, String8 text, b32 empty_removes) {
    if (!saves(a))
        return;
    ArenaTemp t = ScratchGet(0, 0);
    String8 path = Proj_DataPath(a->proj, t.arena, name);
    if (path.size) {
        OS_MakeDirs(Str8PathDir(path));
        if (text.size || !empty_removes)
            OS_FileWrite(path, text);
        else
            OS_Remove(path);
    }
    ScratchRelease(t);
}

/* the line of `pins` that is about `id` (an id, a tab, a note), without its end; empty if none is */
internal String8 pin_line(String8 pins, String8 id) {
    while (pins.size) {
        String8 line = Str8Eat(&pins, '\n'), rest = line;
        if (line.size && Str8Match(Str8Eat(&rest, '\t'), id))
            return line;
    }
    return Str8(0, 0);
}

/* Pins, a line each, put together: `kept` is what the file has now, `was` what
 * this window last knew of it, `mine` what it has. Another window on the project
 * may have written since. So what this one added, changed or took away is done
 * to the file, and the rest of it stays. */
internal String8 pins_merged(Arena *arena, String8 kept, String8 was, String8 mine) {
    Out o = OutMake();
    for (String8 rest = kept; rest.size;) {
        String8 line = Str8Eat(&rest, '\n'), after = line;
        String8 id = Str8Eat(&after, '\t');
        if (!id.size)
            continue;
        String8 here = pin_line(mine, id), before = pin_line(was, id);
        if (!here.size && before.size)
            continue; /* taken away here */
        b32 changed_here = here.size && !Str8Match(here, before);
        OutStr(&o, changed_here ? here : line);
        OutStr(&o, Str8Lit("\n"));
    }
    for (String8 rest = mine; rest.size;) {
        String8 line = Str8Eat(&rest, '\n'), after = line;
        String8 id = Str8Eat(&after, '\t');
        b32 added = id.size && !pin_line(kept, id).size && !Str8Match(line, pin_line(was, id));
        if (!added)
            continue; /* there already, or taken away by the other */
        OutStr(&o, line);
        OutStr(&o, Str8Lit("\n"));
    }
    String8 merged = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return merged;
}

/* The project's pins, to the view, and remembered for the next time
 * (pins_merged): those the view has of them. If the file has more than it
 * holds, the rest were never here, and so are not taken away here either. */
internal void pins_show(App *a, String8 pins) {
    View_SetPins(a->view, pins);
    if (!a->pins_was.arena)
        a->pins_was = OutMake();
    ArenaTemp t = ScratchGet(0, 0);
    String8 shown = View_Pins(a->view, t.arena);
    ArenaClear(a->pins_was.arena);
    OutStr(&a->pins_was, shown);
    ScratchRelease(t);
}

/* the view's pins changed: kept with those another window kept meanwhile, and shown with them */
internal void pins_save(App *a, String8 mine) {
    if (!saves(a))
        return;
    ArenaTemp t = ScratchGet(0, 0);
    String8 path = Proj_DataPath(a->proj, t.arena, "pins");
    String8 kept = path.size ? OS_FileRead(t.arena, path) : Str8(0, 0);
    String8 was = a->pins_was.arena ? OutString(&a->pins_was) : Str8(0, 0);
    String8 pins = pins_merged(t.arena, kept, was, mine);
    save_data(a, "pins", pins, b_true);
    pins_show(a, pins);
    ScratchRelease(t);
}

/* a grain as it is said: a source's own by its name, lopan's in words */
internal char const *grain_said(App *a, String8 grain) {
    if (Proj_Grains(a->proj).size)
        return (char const *)Str8CStr(a->arena, grain);
    if (Str8Match(grain, Str8Lit("file")))
        return TRF("files");
    if (Str8Match(grain, Str8Lit("interface")))
        return TRF("interfaces");
    if (Str8Match(grain, Str8Lit("block")))
        return TRF("blocks");
    return TRF("definitions");
}

/* what the project was opened as: a directory, or the place of one a
 * source serves (whose root here is only where its map is kept) */
internal String8 opened_as(App *a) {
    return Proj_PlaceAgain(a->proj, a->arena);
}

/* The same project, cut at another grain. What was selected stays selected, or
 * where it is now is lit (view_lit.c); and the grain is kept for the next time. */
internal void cmd_grain(App *a, String8 grain) {
    String8 next = Str8Copy(a->arena, grain);
    String8 root = opened_as(a);
    b32 back = View_CutFor(a->view).size > 0; /* the reader goes back ([) to what they saw at that grain */
    String8 chosen = Str8Copy(a->arena, back ? View_CutFor(a->view) : View_Selection(a->view));
    if (!chosen.size) /* nothing since the last grain: still what was selected before that */
        chosen = Str8Copy(a->arena, View_Chosen(a->view));
    grain_keep(a, a->place, root, next);
    String8 label = Str8F(a->arena, TRF("indexing %.*s by %s"), Str8Expand(Proj_PlaceSaid(a->arena, root, b_false)),
                          grain_said(a, next));
    /* a source that keeps its state cuts itself another way on its connection;
     * else (lopan on disk, a source that does not know grain) it is opened again */
    if (!grain_in_place(a, next, chosen, label))
        open_project_as(a, root, next, label);
    char msg[120];
    int n = snprintf(msg, sizeof(msg), TRF("detail: %.*s"), Str8Expand(next));
    View_Toast(a->view, Str8(msg, n), app_now(a));
    if (!View_GrainCame(a->view, chosen) && chosen.size && !back)
        View_SetChosen(a->view, chosen);
}

/* a layer on or off, kept for the next index. how: 1 on, and not run yet; 2 on again; 0 off */
internal void cmd_layer(App *a, String8 name, u32 how) {
    if (layer_is_there(a, name)) {
        layer_there_set(a, name, how != 0);
        return;
    }
    u32 at = 0;
    while (at < a->layers_on_count && !Str8Match(a->layers_on[at], name))
        at++;
    b32 listed = at < a->layers_on_count;
    if (how == 0) {
        if (listed)
            a->layers_on[at] = a->layers_on[--a->layers_on_count];
        return;
    }
    if (!listed && at < ArrayCount(a->layers_on))
        a->layers_on[a->layers_on_count++] = Str8Copy(a->arena, name);
    if (how == 1)
        layer_on(a, name); /* onto the map that is open: nothing is read or laid out again */
}

/* groups: made when there are none, removed when there are */
internal void cmd_group(App *a) {
    Index *ix = View_Index(a->view);
    b32 has = b_false;
    for (u32 i = 0; i < ix->node_count && !has; i++)
        has = ix->nodes[i].kind_id == Kind_Group;
    Out groups = OutMake();
    u32 made = 0;
    if (!has) {
        OutStr(&groups, Str8Lit("lopan\t1\n"));
        made = Group_Auto(ix, 16, &groups);
    }
    /* none on the map and none made: those kept are of what is not on the map just now, and stay */
    if (has || made) {
        ArenaClear(a->groups.arena);
        if (made)
            OutStr(&a->groups, OutString(&groups));
        if (saves(a))
            Proj_SaveGroups(a->proj, OutString(&a->groups));
    }
    ArenaRelease(groups.arena);
    char msg[120];
    int n;
    if (has)
        n = snprintf(msg, sizeof(msg), "%s", TRF("groups removed  \xc2\xb7  G to group again"));
    else if (made)
        n = snprintf(msg, sizeof(msg), TRF("%u groups  \xc2\xb7  G to remove them"), made);
    else
        n = snprintf(msg, sizeof(msg), "%s", TRF("nothing here is big enough to group"));
    reindex(a, TR("grouping"), Str8(msg, n));
}

/* labels from the labeller: LOPAN_LABELLER, or `head` */
internal void cmd_label(App *a) {
    String8 with = OS_Env("LOPAN_LABELLER");
    if (!with.size)
        with = Str8Lit("head");
    Index *ix = View_Index(a->view);
    u32 added = Label_Run(ix, with, Proj_Root(a->proj), b_true);
    if (saves(a))
        Proj_Save(a->proj, ix, Idx_Labels);
    char const *f = added == 1 ? TRF("%u new label from `%.*s`") : TRF("%u new labels from `%.*s`");
    char msg[160];
    int n = snprintf(msg, sizeof(msg), f, added, (int)Min(with.size, 80), (char *)with.str);
    View_Toast(a->view, Str8(msg, n), app_now(a));
}

/* from the clipboard; a script has what it copied, or was given (clipboard) */
internal void cmd_paste(App *a) {
    if (a->scripted) {
        if (a->copied)
            View_Paste(a->view, Str8C(a->copied));
        return;
    }
    char *text = SDL_GetClipboardText();
    if (text)
        View_Paste(a->view, Str8C(text));
    SDL_free(text);
}

/* onto the clipboard; a script keeps it to print (copied) */
internal void cmd_copy(App *a, String8 text) {
    if (!a->scripted) {
        ArenaTemp t = ScratchGet(0, 0);
        SDL_SetClipboardText((char *)Str8CStr(t.arena, text));
        ScratchRelease(t);
        return;
    }
    free(a->copied);
    a->copied = (char *)malloc(text.size + 1);
    memcpy(a->copied, text.str, text.size);
    a->copied[text.size] = 0;
}

/* what the view asked for since the last frame, in order; those that need
 * the project wait while a job has it */
internal void run_commands(App *a) {
    for (;;) {
        if (a->job && needs_project(View_PeekCommand(a->view)))
            return; /* its turn comes when the job is done */
        ViewCmd c = View_NextCommand(a->view);
        if (c.kind == VCmd_None)
            return;
        a->dirty = b_true;
        switch (c.kind) {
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
        case VCmd_Panel: {
            PageAsk ask = { .id = c.path, .tab = c.text, .k = c.line, .panel = c.kind == VCmd_Panel };
            if (ask.panel) {
                ask.key = c.key;
                ask.nth = c.nth;
                ask.shown = c.shown;
            } else {
                ask.find = c.key;
            }
            page_ask(a, &ask);
        } break;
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
        case VCmd_Grain:
            cmd_grain(a, c.text);
            break;
        case VCmd_Setting:
            setting_change(a, Str8Copy(a->arena, c.path), c.line == 1, Str8Copy(a->arena, c.text));
            break;
        case VCmd_Write:
            session_write(a, &c);
            break;
        case VCmd_Connect:
            connect_begin(a);
            break;
        case VCmd_NoRead:
            pass_end(a, c.number);
            break;
        case VCmd_Pins:
            pins_save(a, c.text);
            break;
        case VCmd_Searched:
            save_data(a, "searched", c.text, b_false);
            break;
        case VCmd_Layer:
            cmd_layer(a, c.text, c.line);
            break;
        case VCmd_Group:
            cmd_group(a);
            break;
        case VCmd_Label:
            cmd_label(a);
            break;
        case VCmd_Find:
            find_ask(a, c.text, c.line);
            break;
        case VCmd_Look:
            a->next_refresh = 0;
            break;
        case VCmd_Paste:
            cmd_paste(a);
            break;
        case VCmd_Copy:
            cmd_copy(a, c.text);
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
internal void draw_refused(App *a, f32 x, f32 y) {
    Gfx *g = a->gfx;
    f32 ui = a->density, room = 520 * ui, fs = 14 * ui, lh = 20 * ui;
    Color ink = a->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = a->dark ? Rgb(0x90a69b) : Rgb(0x4b6156);
    String8 lines[8];
    u32 count = 0;
    String8 rest = Str8(a->refused_why, a->refused_why_len);
    while (rest.size && count < ArrayCount(lines)) {
        usize end = line_fits(g, fs, rest, room);
        lines[count++] = Str8Prefix(rest, end);
        b32 dropped = end < rest.size && (rest.str[end] == ' ' || rest.str[end] == '\n');
        rest = Str8Skip(rest, end + (dropped ? 1 : 0));
    }

    u32 above = a->refused_place_len ? 1 : 0; /* (it may be about no place) */
    f32 h = (count + above) * lh + 16 * ui;
    y = Max(0, Min(y, g->h - h - 8 * ui));
    a->refused_y = y;
    g->rect(g->ctx, x - 10 * ui, y, room + 20 * ui, h, a->dark ? Rgb(0x0d1512) : Rgb(0xdce7e0));
    g->rect(g->ctx, x - 10 * ui, y + 4 * ui, 3 * ui, h - 8 * ui, ink);
    if (above)
        recent_row(a, Str8(a->refused_place, a->refused_place_len), x, y + lh, room, ink, dim);
    for (u32 i = 0; i < count; i++)
        g->text(g->ctx, Font_Sans, fs, x, y + (i + 1 + above) * lh, lines[i], ink, 0);
}

internal void draw_start(App *a) {
    /* no project yet: where to begin */
    Gfx *g = a->gfx;
    f32 ui = a->density;
    Color ink = a->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = a->dark ? Rgb(0x90a69b) : Rgb(0x4b6156);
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
                Gfx_Round(g, x - 10 * ui, y, 530 * ui, rh, 0, a->dark ? Rgba(0xffffff, 0.08f) : Rgba(0x000000, 0.07f));
            recent_row(a, a->recent[i], x, y + rh * 0.68f, 520 * ui, ink, dim);
            y += rh;
        }
    }
    if (a->refused_why_len)
        draw_refused(a, x, y + 16 * ui);
}

internal i32 start_hit(App *a, f32 mx, f32 my) {
    if (a->refused_why_len && my >= a->refused_y)
        return -1;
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
        a->cursors[4] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
        a->cursors[5] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NS_RESIZE);
        a->cursors[6] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NWSE_RESIZE);
        a->cursors[7] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NESW_RESIZE);
    }
    u32 want = View_Cursor(a->view);
    if (want >= ArrayCount(a->cursors))
        want = 0;
    if (want != a->cursor && a->cursors[want]) {
        SDL_SetCursor(a->cursors[want]);
        a->cursor = want;
    }
}

internal void draw(App *a) {
    GfxSdl_Begin(a->gfx, a->proj ? View_Background(a->view) : (a->dark ? Rgb(0x0d1512) : Rgb(0xdce7e0)));
    if (a->proj) {
        View_Draw(a->view, a->gfx, app_now(a));
        draw_working(a);
    } else
        draw_start(a);
    show_cursor(a);
    GfxSdl_End(a->gfx);
}

#include "app_script.c"

/* ---- events ---- */

internal u32 mods_held(App *a) {
    SDL_Keymod m = a->mods;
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

/* a mouse event SDL made from a finger; false for any other event */
internal b32 mouse_from_finger(SDL_Event *e) {
    switch (e->type) {
    case SDL_EVENT_MOUSE_MOTION:
        return e->motion.which == SDL_TOUCH_MOUSEID;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return e->button.which == SDL_TOUCH_MOUSEID;
    default:
        return b_false;
    }
}

internal u32 view_button(u8 button) {
    switch (button) {
    case SDL_BUTTON_LEFT:
        return VButton_Left;
    case SDL_BUTTON_MIDDLE:
        return VButton_Middle;
    case SDL_BUTTON_RIGHT:
        return VButton_Right;
    case SDL_BUTTON_X1:
        return VButton_Back;
    default:
        return VButton_Forward;
    }
}

/* the view's name for a key; a letter with Ctrl or Alt is itself; VKey_None for the rest */
internal u32 view_key(SDL_Keycode key, u32 mods) {
    static struct {
        SDL_Keycode sdl;
        u32 key;
    } const keys[] = {
        { SDLK_ESCAPE, VKey_Escape },  { SDLK_RETURN, VKey_Enter },
        { SDLK_KP_ENTER, VKey_Enter }, { SDLK_BACKSPACE, VKey_Backspace },
        { SDLK_DELETE, VKey_Delete },  { SDLK_TAB, VKey_Tab },
        { SDLK_UP, VKey_Up },          { SDLK_DOWN, VKey_Down },
        { SDLK_LEFT, VKey_Left },      { SDLK_RIGHT, VKey_Right },
        { SDLK_HOME, VKey_Home },      { SDLK_END, VKey_End },
        { SDLK_PAGEUP, VKey_PageUp },  { SDLK_PAGEDOWN, VKey_PageDown },
        { SDLK_F2, VKey_F2 },          { SDLK_F5, VKey_F5 },
    };
    for (u32 i = 0; i < ArrayCount(keys); i++)
        if (keys[i].sdl == key)
            return keys[i].key;
    if ((mods & (VMod_Ctrl | VMod_Alt)) && key >= 'a' && key <= 'z')
        return (u32)key;
    return VKey_None;
}

internal void handle_key(App *a, SDL_KeyboardEvent *k) {
    u32 mods = mods_held(a);
    if (k->key == SDLK_F11) {
        View_Text(a->view, Str8Lit("F")); /* full screen, as F does */
        return;
    }
    u32 key = view_key(k->key, mods);
    if (a->proj) {
#ifdef __APPLE__
        f32 at[5];
        if (View_CaretAt(a->view, &at[0], &at[1], &at[2], &at[3], &at[4]))
            View_MacKey(&key, &mods, (a->mods & SDL_KMOD_GUI) != 0);
#endif
        if (key != VKey_None)
            View_Key(a->view, key, mods);
        return;
    }
    /* the start screen */
    if (key == 'o' && (mods & VMod_Ctrl))
        SDL_ShowOpenFolderDialog(folder_picked, a, a->window, 0, false);
    if (key == 'q' && (mods & VMod_Ctrl))
        a->quit = b_true;
}

internal void handle_mouse_down(App *a, SDL_MouseButtonEvent *b) {
    f32 d = a->density;
    u32 button = view_button(b->button);
    if (a->proj) {
        View_MouseDown(a->view, button, b->x * d, b->y * d, b->clicks, mods_held(a));
        return;
    }
    /* the start screen: a recent project, clicked */
    if (button != VButton_Left)
        return;
    i32 hit = start_hit(a, b->x * d, b->y * d);
    if (hit >= 0)
        open_project(a, a->recent[hit]);
}

internal void handle(App *a, SDL_Event *e) {
    f32 d = a->density;
    mods_follow(a, e);
    b32 finger = mouse_from_finger(e);
    /* the mouse a finger makes, or a real one: a finger's tap may wander further */
    if (a->proj && (e->type == SDL_EVENT_MOUSE_MOTION || e->type == SDL_EVENT_MOUSE_BUTTON_DOWN))
        View_SetTouch(a->view, finger);
    /* while two fingers pinch, the mouse SDL makes of the first one is not listened to */
    if (a->pinching && finger)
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
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        handle_mouse_down(a, &e->button);
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        u32 button = view_button(e->button.button);
        if (a->proj && (button == VButton_Left || button == VButton_Middle))
            View_MouseUp(a->view, button, e->button.x * d, e->button.y * d);
    } break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (a->proj) {
            b32 on_pad =
                View_WheelIsPad(&a->wheel, e->wheel.which, e->wheel.x, e->wheel.y, (f64)e->wheel.timestamp / 1e9);
            if (e->wheel.y != 0 &&
                !(on_pad && View_WheelFinger(a->view, e->wheel.mouse_x * d, e->wheel.mouse_y * d, e->wheel.y * 10 * d)))
                /* (as it was turned, and not as it is heard: a slow frame between two turns is no pause of the wheel) */
                View_Wheel(a->view, e->wheel.mouse_x * d, e->wheel.mouse_y * d, e->wheel.y, mods_held(a),
                           (f64)e->wheel.timestamp / 1e9);
            if (e->wheel.x != 0)
                View_WheelAcross(a->view, e->wheel.mouse_x * d, e->wheel.mouse_y * d, e->wheel.x);
        }
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (a->proj && !(a->mods & (SDL_KMOD_CTRL | SDL_KMOD_ALT)))
            View_Text(a->view, Str8C(e->text.text));
        break;
    case SDL_EVENT_KEY_DOWN:
        handle_key(a, &e->key);
        break;
    default:
        break;
    }
}

/* what the command line asks */
typedef struct {
    String8 dir, script, grain;
    int width, height;
    int theme; /* 1 dark, 0 light, -1 the settings' */
} Args;

/* 0: run; else the exit status (help printed, or an argument not known) */
internal int args_read(int argc, char **argv, Args *args) {
    *args = (Args){ .width = 1400, .height = 900, .theme = -1 };
    String8 with = { 0 };
    Out source_args = OutMake(); /* what follows --: the source's, a tab before each, escaped as fields */
    for (int i = 1; i < argc; i++) {
        String8 s = Str8C(argv[i]);
        b32 more = i + 1 < argc;
        if (Str8Match(s, Str8Lit("--grain")) && more)
            args->grain = Str8C(argv[++i]);
        else if (Str8Match(s, Str8Lit("--script")) && more)
            args->script = Str8C(argv[++i]);
        else if (Str8Match(s, Str8Lit("--size")) && more)
            sscanf(argv[++i], "%dx%d", &args->width, &args->height);
        else if (Str8Match(s, Str8Lit("--with")) && more)
            with = Str8C(argv[++i]);
        else if (Str8Match(s, Str8Lit("--dark")))
            args->theme = 1;
        else if (Str8Match(s, Str8Lit("--light")))
            args->theme = 0;
        else if (Str8Match(s, Str8Lit("-h")) || Str8Match(s, Str8Lit("--help"))) {
            printf("lopan-app [PLACE] [--grain file|interface|def|block] [--dark|--light] [--size WxH] [--script "
                   "COMMANDS]\n"
                   "          [--with PROGRAM] [-- ARG...]\n"
                   "  PLACE           a directory, or HOST:path for one on another machine\n"
                   "  --with PROGRAM  the source that serves it in lopan's place (a program on the PATH, or a path)\n"
                   "  -- ARG...       arguments for that source\n");
            return -1;
        } else if (Str8Match(s, Str8Lit("--"))) {
            for (i++; i < argc; i++) {
                OutStr(&source_args, Str8Lit("\t"));
                OutField(&source_args, Str8C(argv[i]));
            }
        } else if (!args->dir.size)
            args->dir = s;
        else {
            fprintf(stderr, "lopan-app: unexpected argument %s\n", argv[i]);
            return 2;
        }
    }
    if (with.size && !args->dir.size) {
        fprintf(stderr, "lopan-app: --with %s needs what it should show (a path, or HOST:path)\n", argv[argc - 1]);
        return 2;
    }
    b32 has_args = OutString(&source_args).size != 0;
    if (!with.size && !has_args)
        return 0; /* a place as it is */
    if (!with.size && !Proj_PlaceIsRemote(args->dir, 0, 0, 0)) {
        fprintf(stderr, "lopan-app: arguments after -- are for a source (--with PROGRAM, or HOST:path)\n");
        return 2;
    }
    /* the place as the window keeps it: its source before it, its arguments after (Proj_PlaceIsRemote) */
    ArenaTemp t = ScratchGet(0, 0);
    String8 location = args->dir;
    b32 here = with.size && !Proj_PlaceIsRemote(args->dir, 0, 0, 0);
    if (here && OS_StatPath(location).kind != OS_Kind_None)
        location = OS_RealPath(t.arena, location); /* a file here: found again from any directory */
    Out place = OutMake();                         /* kept for the run */
    if (with.size)
        OutF(&place, "--with=%.*s\t", Str8Expand(with));
    OutStr(&place, location);
    OutStr(&place, OutString(&source_args));
    args->dir = OutString(&place);
    ScratchRelease(t);
    return 0;
}

internal b32 sdl_failed(void) {
    fprintf(stderr, "lopan-app: %s\n", SDL_GetError());
    return b_false;
}

/* SDL, the window, its renderer and fonts, and the view. A script's window
 * is hidden, on SDL's dummy driver, drawn by the software renderer */
internal b32 window_open(App *a, int width, int height) {
    if (a->scripted) /* also where the environment names a driver (SDL_VIDEODRIVER): that screen may be asleep */
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    if (a->scripted)
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");  /* there is nobody to ask: it ends at once */
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1"); /* SDL is for games: else no screen goes dark or locks */
    SDL_SetAppMetadata("lopan", LOPAN_VERSION, "lopan");
    if (!SDL_Init(SDL_INIT_VIDEO))
        return sdl_failed();
    OS_SecondSignalEnds();
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
    flags |= a->scripted ? SDL_WINDOW_HIDDEN : SDL_WINDOW_HIGH_PIXEL_DENSITY;
    a->window = SDL_CreateWindow("lopan", width, height, flags);
    if (!a->window)
        return sdl_failed();
#ifndef __EMSCRIPTEN__
    /* the window's icon (a page has its own). A desktop may take it from lopan.desktop instead: both are the logo */
    SDL_Surface *icon = SDL_LoadBMP_IO(SDL_IOFromConstMem(icon_bmp, icon_bmp_len), true);
    if (icon) {
        SDL_SetWindowIcon(a->window, icon);
        SDL_DestroySurface(icon);
    }
#endif
    a->renderer = SDL_CreateRenderer(a->window, a->scripted ? "software" : 0);
    if (!a->renderer)
        return sdl_failed();
    if (!a->scripted)
        SDL_SetRenderVSync(a->renderer, 1);
    String8 fonts[Font_Count];
    find_fonts(a->arena, fonts);
    a->gfx = GfxSdl_Make(a->renderer, fonts);
    if (!a->gfx) {
        fprintf(stderr, "lopan-app: no usable font. Set LOPAN_FONT_SANS and LOPAN_FONT_MONO to .ttf files.\n");
        return b_false;
    }
    GfxSdl_SetFallbackFinder(a->gfx, find_fallbacks);
    a->view = View_Make();
    a->density = a->scripted ? 1 : SDL_GetWindowPixelDensity(a->window);
    if (a->density <= 0)
        a->density = 1;
    return b_true;
}

/* something moves on its own: frames back to back */
internal b32 app_moving(App *a) {
    b32 animating = a->proj && View_Animating(a->view);
    b32 turning = a->job && a->job->label.size; /* the busy note turns */
    return animating || turning;
}

/* Asleep until something happens: an event, the next look at the disk, the
 * picture changing by itself (a caret blinks), a held finger becoming a
 * menu. True with an event in e */
internal b32 wait_event(App *a, SDL_Event *e) {
    if (app_moving(a) || a->dirty)
        return SDL_PollEvent(e);
    u64 now = OS_NowMs();
    i64 wait = a->proj ? (i64)a->next_refresh - (i64)now : 1000;
    if (a->job)
        wait = 1000;                   /* no look before it is done, and then it wakes this */
    if (a->proj && a->inbox_path.size) /* (or what a session does would be seen only with the look after that) */
        wait = Min(wait, Max(0, (i64)a->next_sessions - (i64)now));
    if (a->proj && !a->scripted && View_StartAsks(a->view))
        wait = Min(wait, Max(0, (i64)a->next_start - (i64)now));
    f64 change = a->proj ? View_NextChange(a->view, app_now(a)) : -1;
    if (change >= 0 && change * 1000 < wait)
        wait = (i64)(change * 1000) + 1;
    i64 press = a->proj ? long_press(a) : -1;
    if (press >= 0 && press < wait)
        wait = press + 1;
    if (a->proj && View_ChatWaits(a->view))
        wait = Min(wait, 200);
    if (a->desk_reader_count) /* an agent reads this map: its next question comes soon */
        wait = Min(wait, DESK_LOOK_MS);
    b32 got = SDL_WaitEventTimeout(e, (i32)Clamp(1, wait, 1000));
    if (change >= 0 && OS_NowMs() >= now + (u64)(change * 1000))
        a->dirty = b_true;
    return got;
}

/* between frames: jobs done, a folder picked, what the view asked, the inbox, the disk */
internal void app_work(App *a) {
    if (a->proj)
        long_press(a);
    job_poll(a);
    folder_take(a);
    if (!a->proj)
        return;
    View_FindTick(a->view, app_now(a));
    View_PanelTick(a->view, app_now(a));
    run_commands(a);
    source_trouble(a);
    read_inbox(a, b_false);
    read_sessions(a, b_false);
    connect_poll(a);
    read_start(a);
    read_asks(a);
    if (!a->job && OS_NowMs() >= a->next_refresh) {
        a->next_refresh = OS_NowMs() + REFRESH_MS;
        refresh(a); /* on the worker, if the watch says anything changed */
    }
}

/* an input method (Chinese, Japanese) opens at the cursor of what is typed into */
internal void caret_follow(App *a) {
    f32 x, y, w, h, cursor, d = a->density;
    if (!a->proj || !View_CaretAt(a->view, &x, &y, &w, &h, &cursor))
        return;
    SDL_Rect at = { (int)(x / d), (int)(y / d), (int)(w / d), (int)(h / d) };
    int in = (int)(cursor / d);
    if (in == a->caret_in && !memcmp(&at, &a->caret_at, sizeof(at)))
        return;
    a->caret_at = at;
    a->caret_in = in;
    SDL_SetTextInputArea(a->window, &at, in);
}

/* a frame, if anything changed and someone can see it */
internal void app_frame(App *a) {
    if (!a->dirty && !app_moving(a))
        return;
    a->dirty = b_false;
    /* nobody can see it: drawn when it is shown again */
    if (SDL_GetWindowFlags(a->window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN))
        return;
    a->drew_at_work = a->job != 0;
    draw(a);
    caret_follow(a);
    SDL_RenderPresent(a->renderer);
    fetch_wanted(a); /* what that frame lacked: drawn again when it comes */
}

internal void app_loop(App *a) {
    SDL_StartTextInput(a->window);
    a->dirty = b_true;
    while (!a->quit) {
        SDL_Event e;
        for (b32 got = wait_event(a, &e); got; got = SDL_PollEvent(&e)) {
            /* a wake-up (the worker is done, a folder was picked) draws nothing by itself */
            if (e.type != SDL_EVENT_USER) {
                handle(a, &e);
                a->dirty = b_true;
            }
        }
        mods_follow(a, 0);
        app_work(a);
        app_frame(a);
    }
    job_let_go(a);
    worker_stop(a);
    desk_close(a);
}

int main(int argc, char **argv) {
    OS_PrintToTerminal();
    if (argc > 1 && (!strcmp(argv[1], "--version") || !strcmp(argv[1], "-V"))) {
        fputs("lopan-app " LOPAN_VERSION_LINE, stdout);
        return 0;
    }
    Args args;
    int status = args_read(argc, argv, &args);
    if (status)
        return status < 0 ? 0 : status;

    App app = { 0 };
    App *a = &app;
    a->arena = ArenaAlloc(GB(1));
    Settings_Load();
    Tr_Load(Settings_Get("language"));
    a->groups = OutMake();
    a->grain_said = args.grain;
    a->scripted = args.script.size != 0;
    if (!window_open(a, args.width, args.height))
        return 1;
    settings_apply(a, b_true);
    /* at the start only: from then on the window knows better than the file, which may not take what is drawn */
    View_SetEditorLayout(a->view, Settings_Get("editor-place"), Settings_Get("editor-size"),
                         Settings_Get("editor-split"), Settings_Get("editor-panel"));
    if (args.theme >= 0) { /* --dark and --light say it for this run */
        a->dark = args.theme;
        View_SetDark(a->view, a->dark);
    }
    recent_load(a);
    if (!a->scripted)
        worker_start(a); /* before anything is opened: the window hears its user meanwhile */
    if (args.dir.size)
        open_project(a, args.dir);

    if (a->scripted) {
        if (!a->proj) {
            fprintf(stderr, "lopan-app: --script needs a directory\n");
            return 2;
        }
        status = script_run(a, args.script) ? 1 : 0;
        worker_stop(a);
        desk_close(a);
    } else
        app_loop(a);
    if (a->proj)
        Proj_Close(a->proj); /* a remote's connection ends with quit */
    SDL_Quit();
    return status;
}
