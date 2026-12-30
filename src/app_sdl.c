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
#include "lopan_links.h"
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
#define REST_MS    100 /* selections that follow each other quicker than this are gone past: the last is looked for */

/* an agent's program that asked this window something (app_reader.c) */
typedef struct {
    u64 key, program; /* Desk_Key, Desk_Program, with its machine */
    u32 side;
    u8 id[12];
    b32 told;   /* something of the map was answered: taken away if the yes is taken back */
    Seen *seen; /* what it has seen of this map; with the job that answers it, while one runs */
} DeskReader;

/* a question that waits for its turn */
typedef struct {
    Arena *arena;
    u32 side;
    MapAsk ask;
} AskWaits;

/* the agents of one machine (app_agents.c): sides[0] is this computer, sides[1] the one the map is of a place on */
typedef struct {
    AgentWay *way; /* 0: there is no such machine */
    u64 salt;      /* which machine that is, as a number; 0: this one */
    b32 files;     /* the map is of files there */
    Arena *arena;  /* the sessions it said last */
    AgentSession *all;
    u32 count, left_out;
} AgentSide;

/* a thread that waits for the news of one of them, and wakes the window */
typedef struct {
    SDL_Semaphore *go;
    SDL_AtomicInt fd, waits;
    b32 works;
} AgentWake;

/* what was said while the window is paused */
typedef struct HeldMsg {
    struct HeldMsg *next;
    InboxMsg msg;
} HeldMsg;

/* The user wrote to a session and let it read this map: the word that lay with the message. The first program that brings it
 * gets the yes, once the message was handed on */
typedef struct {
    u64 number, session; /* the message's; the session's number, hashed */
    u8 word[12];
    b32 got;
} DeskPass;

typedef struct App App;

#define TABS_MOST VIEW_MAPS_MOST

/* One map and all that belongs to it. (The editor has tabs of its own: hence the name.) The worker reads what the job under way
 * was given, and of this only what is said to be its */
typedef struct {
    App *app;
    MapNo no;     /* 0: nothing is in this slot */
    b32 closing;  /* it is closed for the user, and something is still being done for it (tabs_closing) */
    u64 end_ms;   /* since when it is to end, or the program */
    Arena *arena; /* goes with it */
    View *view;
    Project *proj;
    String8 place; /* the project shown, as it was asked for (opened_as: as its source answered) */
    String8 grain; /* the map shown is cut at this one */
    u64 next_refresh;
    u32 link_late;   /* so often in a row its source answered too late when it was asked for a link (LinkEnd) */
    Index *files_of; /* its files, of that index, as a number (links_files_hash) */
    u64 files_hash;
    /* a look for what was just selected, before the regular one (selection_look) */
    u64 regular_refresh, early_refresh; /* next_refresh without it; and what it was set to for it, 0: it was not */
    u64 looked_at, look_cost;           /* when the last look was done, and what it cost */
    u64 sel_seen, sel_told; /* hashes: the selection of the last turn, and the one the source was last told */
    u64 sel_since;
    b32 sel_quick; /* it came within REST_MS of the one before */
    /* a source said it places every box, and one had none: its layout was
     * given up for lopan's. Which node (the first), to say so once */
    char no_box[200], no_box_said[200];
    b32 no_box_new;
    u8 trouble[256]; /* what was last said to be wrong with the source (source_trouble) */
    u32 trouble_len;
    b32 end_asked,
        end_said; /* F5 on a source that owes an answer: once, and it is said what a second does; and that it was done */
    u8 refused_place[1100],
        refused_why[600]; /* what could not be opened from the start screen, and why: until the next is */
    u32 refused_place_len, refused_why_len;
    f32 refused_y;      /* where that begins: a row under it can't be clicked */
    AgentSide sides[2]; /* the agents it hears of, here and there (app_agents.c) */
    AgentWake *wakes;   /* its two of App.wakes */
    u64 next_sessions;  /* when the list of the sessions is shown anew: it says for how long one is busy */
    u64 next_start;     /* when to look what there is of agents, for who begins with one */
    enum {
        Connecting_No,
        Connecting_Runs, /* `lopan-agent setup claude` runs */
        Connecting_Looks /* it has ended: is Claude Code connected now? */
    } connecting;
    i32 connect_exit;
    /* agents' questions for this map (app_reader.c) */
    b32 desk_wanted; /* by a script */
    AskWaits asks[32];
    u32 ask_count;
    u64 ask_turn; /* counted up whenever what was asked before is for nobody any more */
    DeskReader desk_readers[16];
    u32 desk_reader_count;
    DeskPass passes[16];
    u32 pass_count;
    Arena *news_held; /* what was said while paused */
    HeldMsg *held, *held_last;
    Out groups;            /* the groups in force, as a lopan file; empty: none */
    Layers *layers;        /* the layers this project can show */
    String8 layers_on[32]; /* the ones switched on: run again whenever the index changes */
    u32 layers_on_count;
    String8 layers_there[32]; /* those asked of the source, which makes them (layer-ask): not run here */
    u32 layers_there_count;
    String8 layer_awaited; /* the one of these that is shown when it comes; empty: none */
    /* edits done here, as what undoes them (and what redoes them) */
    String8 undo[64], redo[64];
    u32 undo_count, redo_count;
    Out pins_was; /* the pins as this window last had them from the file (pins_show) */
    /* slow work on the worker thread (app_work.c) */
    struct Job *job;     /* the one under way; 0: none */
    struct Job *waiting; /* those after it, the next one first */
    f64 job_t0;
    i32 job_done;           /* the worker is done: written with release, read with acquire */
    b32 drew_at_work;       /* a frame was drawn while a job ran: it may lack something */
    char const *busy_stage; /* what it is at, as a C string the work sets (atomically) */
    SDL_Thread *worker;     /* 0: no threads (a script, a page): work is done in place */
    SDL_Mutex *worker_lock;
    SDL_Condition *worker_wake;
    b32 worker_has, worker_quit;
} MapTab;

/* the row of tabs, as it was drawn last (app_row.c) */
typedef struct {
    u32 first, shown; /* those there is room for */
    f32 left;         /* where the first of them begins: before it there is a sign if there are more */
    MapNo laid_for;   /* that one was in front then */
    f32 tab_w, plus_x;
    f32 mx, my; /* the pointer in the window; App.mx, my are in the map */
    i32 drop;   /* it is held over the maps: let go of there, it stands on the left (1) or the right (2) of the other */
    struct {
        MapNo of; /* the menu of a tab; 0: there is none */
        f32 x, y;
    } menu;
    MapTab *held;   /* the button is down on that one, */
    f32 from, grab; /* since there, so far from its left edge; */
    b32 moved;      /* and it has been moved */
} Row;

/* what is chosen on one map, and lit on another (app_links.c) */
typedef struct {
    u64 turn;       /* counted up with each question: the answer to an older one is for nobody */
    MapNo from, to; /* 0: nothing is lit */
    b32 show;       /* the user asked for it in the menu: `to` comes in front */
    Arena *arena;   /* what was chosen stands for: */
    Address *addresses;
    u32 count;
    String8 none; /* or why for nothing */
    /* the choice on the map worked on, since when, and whether it was asked about */
    u64 key, since;
    b32 asked;
    /* which folder of the one is which of the other, the one that is a map of files; and what that was worked out from */
    b32 folder_known, folder_picked; /* picked: by the user */
    MapNo folder_there, folder_here;
    u64 folder_word, folder_files;
    Arena *folder_arena;
    FolderFound folder;
} Links;

/* a map that is seen, and where in the window (app_panes.c) */
typedef struct {
    MapTab *tab;
    f32 x, y, w, h;
} Pane;

/* the window, and what there is once whatever it shows */
struct App {
    Arena *arena;
    SDL_Window *window;
    SDL_Renderer *renderer;
    Gfx *gfx;
    MapTab slots[TABS_MOST]; /* the maps (app_tabs.c), */
    u64 tabs_made;
    MapTab *tabs[TABS_MOST]; /* and in the order they are shown */
    u32 tab_count;           /* at least one, also with no project open */
    MapTab *tab;             /* the one in front: what is typed and clicked goes to it */
    MapNo before;            /* and the one that was before it */
    char *copied;            /* a script has no clipboard: what would have gone there */
    SDL_Rect caret_at;       /* as the system was told last */
    int caret_in;
    b32 dirty;              /* the picture is not what is on the screen: draw */
    SDL_Cursor *cursors[8]; /* as View_Cursor counts them */
    u32 cursor;
    String8 grain_said; /* on the command line, for the first place opened; empty once that is */
    Out grains;         /* a script's own copy of the grains kept (app_grains.c) */
    b32 grains_read;
    String8 recent[12];
    u32 recent_count;
    f32 density; /* pixels per window unit */
    f32 ui;      /* and how large all is drawn, by the settings, too */
    b32 scripted, quit, dark, fullscreen;
    SDL_Keymod mods;   /* Shift, Ctrl and the like, as they were at the event being handled (mods_follow) */
    f64 clock;         /* scripted: the time we pretend it is */
    b32 goes_on;       /* a script's window that goes on beside its jobs, as one without a script (`worker window`) */
    u64 window_number; /* its own, for what is written to a session */
    AgentWake wakes[TABS_MOST][2]; /* (the threads stay: they serve the next map in that slot) */
    Arena *news_arena;             /* what came last */
    b32 older_too;                 /* a script wants the sessions of an older lopan in the list */
    Row row;
    MapNo close_asked; /* closing that one was asked for, and said what would be lost (tab_close_asked) */
    f64 close_asked_at;
    MapNo dialog_for;  /* the map the folder dialog was opened from */
    char *pending_dir; /* picked in the folder dialog, to open on the main thread; 0: there was no dialog */
    SDL_AtomicInt has_pending;
    SDL_AtomicInt closing; /* projects that are being closed, each on a thread of its own (proj_let_go) */
    f32 mx, my;            /* the pointer, in the map in front */
    Pane panes[2];         /* the maps that are seen, as they were drawn last */
    u32 pane_count;
    MapNo beside[2]; /* the two that are seen side by side; 0: none are */
    f32 share;       /* so much of the window the left one has */
    b32 gap_held;
    MapTab *hand; /* the map the pointer talks to */
    Links links;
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
};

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
internal b32 saves(MapTab *tab) {
    return saves_for(tab->app, tab->proj);
}

internal void busy_stage(MapTab *tab, char const *what) {
    __atomic_store_n(&tab->busy_stage, what, __ATOMIC_RELAXED);
}

/* The index of a project, laid out: no view in it, so it can be made on
 * the worker thread. `old`: the index shown now (none when it is new);
 * `msg`: what the last layer that ran said. */
/* A source that places every box sent a node without one (`id`), so the
 * whole map is laid out by lopan; or it didn't (id empty). Told where the
 * command was typed at once, and on the map when the index is shown
 * (layout_given_up_notice): once for a node, not at every refresh. */
internal void layout_given_up(MapTab *tab, String8 id) {
    if (!id.size) {
        tab->no_box_said[0] = 0; /* sound again: a next time is said again */
        return;
    }
    usize n = Min(id.size, sizeof(tab->no_box) - 1);
    b32 said = strlen(tab->no_box_said) == n && !memcmp(tab->no_box_said, id.str, n);
    if (said)
        return;
    MemCopy(tab->no_box, id.str, n);
    tab->no_box[n] = 0;
    MemCopy(tab->no_box_said, tab->no_box, n + 1);
    tab->no_box_new = b_true;
    fprintf(stderr,
            "lopan: the source places every box (layout-given), but %s has none: its layout is given up, and "
            "lopan lays the map out\n",
            tab->no_box);
}

internal Index *build_index(MapTab *tab, Project *p, Layers *layers, b32 first, String8 wish, f64 wx, f64 wy,
                            Index *old, Out *msg, u64 *ms) {
    u64 t0 = OS_NowMs();
    busy_stage(tab, "building the map");
    Index *ix = Proj_IndexNew(p, old);
    /* a source that places every box itself: its boxes, as they come */
    b32 given = (Proj_Source(p) & Source_LayoutGiven) != 0;
    /* what the layers that are on say (the layout does not look at it: a layer moves nothing) */
    if (layers) {
        Layers_List(layers, ix);
        Out one = OutMake();
        /* (those of the map that is there, not of one being opened) */
        u32 on = p == tab->proj ? tab->layers_on_count : 0;
        for (u32 i = 0; i < on; i++) {
            ArenaClear(one.arena);
            Layers_Run(layers, ix, tab->layers_on[i], &one);
            if (OutString(&one).size && msg) {
                ArenaClear(msg->arena);
                OutStr(msg, OutString(&one));
            }
        }
        ArenaRelease(one.arena);
        Idx_LinkAttrs(ix); /* (a layer with lines has linked them itself: Layers_Take) */
    }
    if (saves_for(tab->app, p))
        Proj_LoadSaved(p, ix, first && !given); /* the layout of last time (first), labels, groups */
    else if (OutString(&tab->groups).size) {
        Idx_Parse(ix, OutString(&tab->groups), Str8Lit("groups"));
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
    busy_stage(tab, "laying it out");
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
        layout_given_up(tab, first_without == NODE_NONE ? Str8(0, 0) : ix->nodes[first_without].id);
    if (!all_boxes)
        Lay_Run(ix, first ? 0 : old, Lines_Parse(Settings_Get("lines")));
    u64 t2 = OS_NowMs();
    if (saves_for(tab->app, p) && !given)
        Proj_Save(p, ix, Idx_Boxes);
    if (ms) {
        ms[0] = t1 - t0;
        ms[1] = t2 - t1;
    }
    return ix;
}

internal void draw_start(MapTab *tab);
internal void window_title(App *a);
internal char const *grain_said(MapTab *tab, String8 grain);
internal void show_cursor(App *a);
internal void settings_apply(App *a, b32 theme_too);
internal void recent_add(App *a, String8 dir);
internal String8 opened_as(MapTab *tab);
internal void pins_show(MapTab *tab, String8 pins);

#include "app_grains.c"
internal void agents_open(MapTab *tab); /* app_agents.c */
internal void agents_again(MapTab *tab);
internal void agents_step(MapTab *tab);
internal void agents_front(MapTab *tab);
internal f32 row_h(App *a); /* app_row.c */
internal void draw_row(App *a);
internal void panes_say(App *a);                                                   /* app_panes.c */
internal void links_begin(App *a, MapTab *from, MapTab *to, String8 id, b32 show); /* app_links.c */
internal void links_folder_picked(App *a, u32 k);
internal Pane *pane_of(App *a, MapTab *tab);
internal b32 pair_of(App *a, MapTab **left, MapTab **right);
internal void tab_close_asked(MapTab *tab);
internal b32 agent_shows(MapTab *tab, InboxMsg const *m);
internal String8 side_session(MapTab *tab, Arena *arena, u32 side, String8 session);
internal void halts_apply(MapTab *tab);
#include "app_work.c"
#include "app_reader.c"
#include "app_agents.c"

internal void close_project(MapTab *tab) {
    if (!tab->proj)
        return;
    View_Clear(tab->view);
    View_TalkClear(tab->view);
    proj_let_go(tab->app, tab->proj);
    tab->proj = 0;
    if (tab->layers)
        Layers_Release(tab->layers);
    tab->layers = 0;
    tab->layers_on_count = tab->layers_there_count = 0;
    tab->layer_awaited = Str8(0, 0);
    agents_close(tab);
    tab->undo_count = tab->redo_count = 0;
    if (tab->app->tab == tab)
        window_title(tab->app);
    if (!tab->app->scripted && tab->app->cursors[0]) {
        SDL_SetCursor(tab->app->cursors[0]);
        tab->app->cursor = 0;
    }
    recent_load(tab->app);
    tab->app->dirty = b_true;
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

/* what space does to the program that is shown, if it can be held at all (the setting `pause`) */
internal void halts_apply(MapTab *tab) {
    u32 source = Proj_Source(tab->proj);
    b32 wanted = Str8Match(Settings_Get("pause"), Str8Lit("program"));
    View_SetHalts(tab->view, !wanted || !(source & Source_Halts) ? Halt_No
                             : source & Source_HaltAsks          ? Halt_Ask
                                                                 : Halt_Yes);
}

/* as they are, to one map; ui: how large all is */
internal void settings_to(MapTab *tab, f32 ui) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 follow = Settings_Get("follow");
    View_SetDark(tab->view, tab->app->dark);
    View_SetScale(tab->view, ui);
    if (follow.size)
        View_SetFollow(tab->view, Str8Match(follow, Str8Lit("on")));
    View_SetFolded(tab->view, Str8Match(Settings_Get("panel"), Str8Lit("folded")));
    View_SetInfoFolded(tab->view,
                       !Str8Match(Settings_Get("info"), Str8Lit("open"))); /* folded unless the lists were opened */
    View_SetStatsFolded(tab->view,
                        !Str8Match(Settings_Get("stats"), Str8Lit("open"))); /* folded unless the card was opened */
    View_SetFeedFolded(tab->view, Str8Match(Settings_Get("log"), Str8Lit("folded")));
    View_SetStartAway(tab->view, Str8Match(Settings_Get("agent-card"), Str8Lit("away")));
    View_SetPanelsHidden(tab->view, Str8Match(Settings_Get("panels"), Str8Lit("hidden")));
    View_SetTilted(tab->view, Str8Match(Settings_Get("view"), Str8Lit("3d")));
    /* a left drag pans; on code it picks text when the settings say `left select` */
    View_SetLeftPans(tab->view, !Str8Match(Settings_Get("left"), Str8Lit("select")));
    /* how long lines are drawn: as the boxes are laid out. Before a project is
     * open; after, a change lays the map out again and the view follows then */
    if (!tab->proj)
        View_SetLines(tab->view, Lines_Parse(Settings_Get("lines")));
    {
        String8 sp = Settings_Get("split");
        View_SetSplit(tab->view, sp.size ? (f32)strtod((char *)Str8CStr(t.arena, sp), 0) : 0.45f);
    }
    {
        String8 mm = Settings_Get("minimap");
        View_SetMiniSize(tab->view, Str8Match(mm, Str8Lit("big")) ? 1 : Str8Match(mm, Str8Lit("off")) ? 2 : 0);
    }
    ScratchRelease(t);
}

internal void settings_apply(App *a, b32 theme_too) {
    String8 theme = Settings_Get("theme"), scale = Settings_Get("scale"), follow = Settings_Get("follow");
    if (theme_too) {
        a->dark = Str8Match(theme, Str8Lit("dark")) ? b_true
                  : Str8Match(theme, Str8Lit("light"))
                      ? b_false
                      : (!a->scripted && SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK);
    }
    f64 k = scale.size ? strtod((char *)Str8CStr(a->arena, scale), 0) : 1;
    if (k < 0.5 || k > 4)
        k = 1;
    a->ui = base_scale(a) * (f32)k;
    for (u32 i = 0; i < a->tab_count; i++)
        settings_to(a->tabs[i], a->ui);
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
        { Str8Lit("links"), Str8Match(Settings_Get("links"), Str8Lit("off")) ? Str8Lit("off") : Str8Lit("on"),
          TR("what you choose is lit on the map beside it"), b_false },
        { Str8Lit("scale"), scale.size ? scale : Str8Lit("1"), TR("interface scale (0.5 to 4)"), b_true },
        { Str8Lit("editor"), Settings_Get("editor"), TR("editor command for e ({file}, {line})"), b_true },
        { Str8Lit("cache"), cache_dir, cache_hint, b_true },
        { Str8Lit("state"), state_dir, state_hint, b_true },
        { Str8Lit("pause"), Str8Match(Settings_Get("pause"), Str8Lit("program")) ? Str8Lit("program") : Str8Lit("view"),
          TR("space stops the view, or the program too"), b_false }, /* (the last: only where it can be) */
    };
    for (u32 i = 0; i < a->tab_count; i++) {
        MapTab *tab = a->tabs[i];
        b32 can_halt = (Proj_Source(tab->proj) & Source_Halts) != 0;
        View_Settings(tab->view, rows, ArrayCount(rows) - !can_halt);
        halts_apply(tab);
    }
}

/* The editor as it was left, for a map that comes into the window: from then on that knows better than the file, which may not take
 * what is drawn */
internal void editor_as_set(MapTab *tab) {
    View_SetEditorLayout(tab->view, Settings_Get("editor-place"), Settings_Get("editor-size"),
                         Settings_Get("editor-split"), Settings_Get("editor-panel"));
}

#include "app_tabs.c"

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
        if (Str8Match(key, Str8Lit("pause")))
            next = Str8Match(now, Str8Lit("program")) ? "" : "program";
        if (Str8Match(key, Str8Lit("links")))
            next = Str8Match(now, Str8Lit("off")) ? "" : "off";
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
        View_Toast(a->tab->view, Str8(msg, n), app_now(a));
    }
    if (Str8Match(key, Str8Lit("language")))
        Tr_Load(Settings_Get("language"));
    settings_apply(a, Str8Match(key, Str8Lit("theme")));
    if (Str8Match(key, Str8Lit("grain")))
        View_Toast(a->tab->view, TR("applies to new projects  \xc2\xb7  g for this one"), app_now(a));
    for (u32 i = 0; i < a->tab_count && Str8Match(key, Str8Lit("lines")); i++)
        if (a->tabs[i]->proj)
            arrange(a->tabs[i], b_false); /* the boxes take the new width or height */
    if (Str8Match(key, Str8Lit("cache")) || Str8Match(key, Str8Lit("state")))
        View_Toast(a->tab->view, TR("used from now on"), app_now(a));
}

/* ---- what the view asks for ---- */

internal void spawn_editor(MapTab *tab, String8 tmpl, String8 full, u32 line);

internal void open_editor(MapTab *tab, String8 path, u32 line) {
    Arena *arena = tab->arena;
    Settings_Load(); /* as the file says now: it may have been edited by hand */
    String8 full = Str8PathJoin(arena, Proj_Root(tab->proj), path);
    if (!Proj_FilesHere(tab->proj)) {
        /* the file is on another machine: an editor that can reach it, as
         * the remote's own setting says (remote.NAME.editor) */
        String8 place = Proj_RemotePlace(tab->proj, arena);
        String8 remote = Str8Eat(&place, '\t');
        String8 tmpl = Proj_RemoteSetting(arena, remote, "editor");
        if (!tmpl.size) {
            char msg[240];
            int n = snprintf(msg, sizeof(msg),
                             TRF("the file is on another machine: set remote.%.*s.editor (docs/remote.md)"),
                             (int)Min(remote.size, 120), (char *)remote.str);
            View_Toast(tab->view, Str8(msg, n), app_now(tab->app));
            return;
        }
        spawn_editor(tab, tmpl, Str8PathJoin(arena, place, path), line);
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
    spawn_editor(tab, tmpl, full, line);
}

/* the editor command, its {file} and {line} filled in, started */
internal void spawn_editor(MapTab *tab, String8 tmpl, String8 full, u32 line) {
    Arena *arena = tab->arena;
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
    if (!argc || !OS_Spawn(argv, argc, Proj_Root(tab->proj)))
        View_Toast(tab->view, TR("could not start the editor (set LOPAN_EDITOR)"), app_now(tab->app));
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

internal void folder_ask(MapTab *tab) {
    tab->app->dialog_for = tab->no;
    SDL_ShowOpenFolderDialog(folder_picked, tab->app, tab->app->window, 0, false);
}

internal void folder_take(App *a) {
    if (!SDL_GetAtomicInt(&a->has_pending) || a->tab->job)
        return;
    SDL_SetAtomicInt(&a->has_pending, 0);
    MapTab *tab = tab_of(a, a->dialog_for);
    if (!tab)
        tab = a->tab; /* (the one it was opened from is closed) */
#if defined(_WIN32) || defined(__APPLE__)
    String8 none = TR("The folder dialog did not open. `lopan DIR` in a terminal opens a folder.");
#else
    String8 none =
        TR("No folder dialog here: it needs xdg-desktop-portal or zenity. `lopan DIR` in a terminal opens a folder.");
#endif
    if (a->pending_dir)
        open_project(tab, Str8C(a->pending_dir));
    else
        open_refused(tab, Str8(0, 0), none);
    SDL_free(a->pending_dir);
    a->pending_dir = 0;
    a->dirty = b_true;
}

/* a file of the project's own data (pins, searches), written; with no text, removed when `empty_removes` */
internal void save_data(MapTab *tab, char const *name, String8 text, b32 empty_removes) {
    if (!saves(tab))
        return;
    ArenaTemp t = ScratchGet(0, 0);
    String8 path = Proj_DataPath(tab->proj, t.arena, name);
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
internal void pins_show(MapTab *tab, String8 pins) {
    View_SetPins(tab->view, pins);
    if (!tab->pins_was.arena)
        tab->pins_was = OutMake();
    ArenaTemp t = ScratchGet(0, 0);
    String8 shown = View_Pins(tab->view, t.arena);
    ArenaClear(tab->pins_was.arena);
    OutStr(&tab->pins_was, shown);
    ScratchRelease(t);
}

/* the view's pins changed: kept with those another window kept meanwhile, and shown with them */
internal void pins_save(MapTab *tab, String8 mine) {
    if (!saves(tab))
        return;
    ArenaTemp t = ScratchGet(0, 0);
    String8 path = Proj_DataPath(tab->proj, t.arena, "pins");
    String8 kept = path.size ? OS_FileRead(t.arena, path) : Str8(0, 0);
    String8 was = tab->pins_was.arena ? OutString(&tab->pins_was) : Str8(0, 0);
    String8 pins = pins_merged(t.arena, kept, was, mine);
    save_data(tab, "pins", pins, b_true);
    pins_show(tab, pins);
    ScratchRelease(t);
}

/* a grain as it is said: a source's own by its name, lopan's in words */
internal char const *grain_said(MapTab *tab, String8 grain) {
    if (Proj_Grains(tab->proj).size)
        return (char const *)Str8CStr(tab->arena, grain);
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
internal String8 opened_as(MapTab *tab) {
    return Proj_PlaceAgain(tab->proj, tab->arena);
}

/* a layer on or off, kept for the next index. how: 1 on, and not run yet; 2 on again; 0 off */
internal void cmd_layer(MapTab *tab, String8 name, u32 how) {
    if (layer_is_there(tab, name)) {
        layer_there_set(tab, name, how != 0);
        return;
    }
    u32 at = 0;
    while (at < tab->layers_on_count && !Str8Match(tab->layers_on[at], name))
        at++;
    b32 listed = at < tab->layers_on_count;
    if (how == 0) {
        if (listed)
            tab->layers_on[at] = tab->layers_on[--tab->layers_on_count];
        return;
    }
    if (!listed && at < ArrayCount(tab->layers_on))
        tab->layers_on[tab->layers_on_count++] = Str8Copy(tab->arena, name);
    if (how == 1)
        layer_on(tab, name); /* onto the map that is open: nothing is read or laid out again */
}

/* groups: made when there are none, removed when there are */
internal void cmd_group(MapTab *tab) {
    Index *ix = View_Index(tab->view);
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
        ArenaClear(tab->groups.arena);
        if (made)
            OutStr(&tab->groups, OutString(&groups));
        if (saves(tab))
            Proj_SaveGroups(tab->proj, OutString(&tab->groups));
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
    reindex(tab, TR("grouping"), Str8(msg, n));
}

/* labels from the labeller: LOPAN_LABELLER, or `head` */
internal void cmd_label(MapTab *tab) {
    String8 with = OS_Env("LOPAN_LABELLER");
    if (!with.size)
        with = Str8Lit("head");
    Index *ix = View_Index(tab->view);
    u32 added = Label_Run(ix, with, Proj_Root(tab->proj), b_true);
    if (saves(tab))
        Proj_Save(tab->proj, ix, Idx_Labels);
    char const *f = added == 1 ? TRF("%u new label from `%.*s`") : TRF("%u new labels from `%.*s`");
    char msg[160];
    int n = snprintf(msg, sizeof(msg), f, added, (int)Min(with.size, 80), (char *)with.str);
    View_Toast(tab->view, Str8(msg, n), app_now(tab->app));
}

/* from the clipboard; a script has what it copied, or was given (clipboard) */
internal void cmd_paste(MapTab *tab) {
    if (tab->app->scripted) {
        if (tab->app->copied)
            View_Paste(tab->view, Str8C(tab->app->copied));
        return;
    }
    char *text = SDL_GetClipboardText();
    if (text)
        View_Paste(tab->view, Str8C(text));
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
internal void run_commands(MapTab *tab) {
    for (;;) {
        if (tab->job && needs_project(View_PeekCommand(tab->view))) {
            /* its turn comes when the job is done. But a program that is held goes on at once */
            if (View_PeekCommand(tab->view) == VCmd_Pause && !View_Paused(tab->view) && Proj_Halting(tab->proj))
                Proj_GoOnNow(tab->proj);
            return;
        }
        ViewCmd c = View_NextCommand(tab->view);
        if (c.kind == VCmd_None)
            return;
        tab->app->dirty = b_true;
        switch (c.kind) {
        case VCmd_Quit:
            tab->app->quit = b_true;
            break;
        case VCmd_CloseProject:
            tab_close_asked(tab);
            return; /* nothing after it has a project to act on, and the map itself may be gone */
        case VCmd_Edit:
            open_editor(tab, c.path, c.line);
            break;
        case VCmd_Export:
            export_page(tab);
            break;
        case VCmd_Rescan:
            rescan(tab);
            break;
        case VCmd_Pause:
            pause_project(tab, c.line != 0, c.line == 2);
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
            page_ask(tab, &ask);
        } break;
        case VCmd_OpenProject:
            if (!tab->app->scripted)
                folder_ask(tab);
            break;
        case VCmd_Fullscreen:
            tab->app->fullscreen = !tab->app->fullscreen;
            SDL_SetWindowFullscreen(tab->app->window, tab->app->fullscreen);
            break;
        case VCmd_Op:
            do_op(tab, &c);
            break;
        case VCmd_Undo:
            do_undo(tab, b_false);
            break;
        case VCmd_Redo:
            do_undo(tab, b_true);
            break;
        case VCmd_Grain:
            cmd_grain(tab, c.text);
            break;
        case VCmd_Setting:
            setting_change(tab->app, Str8Copy(tab->arena, c.path), c.line == 1, Str8Copy(tab->arena, c.text));
            break;
        case VCmd_Write:
            session_write(tab, &c);
            break;
        case VCmd_Connect:
            connect_begin(tab);
            break;
        case VCmd_LinkFolder:
            links_folder_picked(tab->app, c.line);
            break;
        case VCmd_ShowIn: {
            MapTab *other = tab_of(tab->app, (MapNo)c.number);
            if (other)
                links_begin(tab->app, tab, other, c.path, b_true);
        } break;
        case VCmd_ShowMap: {
            MapTab *other = tab_of(tab->app, (MapNo)c.number);
            if (other)
                tab_show(other);
        } break;
        case VCmd_NoRead:
            pass_end(tab, c.number);
            break;
        case VCmd_Pins:
            pins_save(tab, c.text);
            break;
        case VCmd_Searched:
            save_data(tab, "searched", c.text, b_false);
            break;
        case VCmd_Layer:
            cmd_layer(tab, c.text, c.line);
            break;
        case VCmd_Group:
            cmd_group(tab);
            break;
        case VCmd_Label:
            cmd_label(tab);
            break;
        case VCmd_Find:
            find_ask(tab, c.text, c.line);
            break;
        case VCmd_Look:
            tab->next_refresh = 0;
            break;
        case VCmd_Paste:
            cmd_paste(tab);
            break;
        case VCmd_Copy:
            cmd_copy(tab->app, c.text);
            break;
        case VCmd_Arrange:
            arrange(tab, c.line == 1); /* 1: afresh, no box kept */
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
    g->rect(g->ctx, x - 10 * ui, y, room + 20 * ui, h, tab->app->dark ? Rgb(0x0d1512) : Rgb(0xdce7e0));
    g->rect(g->ctx, x - 10 * ui, y + 4 * ui, 3 * ui, h - 8 * ui, ink);
    if (above)
        recent_row(tab->app, Str8(tab->refused_place, tab->refused_place_len), x, y + lh, room, ink, dim);
    for (u32 i = 0; i < count; i++)
        g->text(g->ctx, Font_Sans, fs, x, y + (i + 1 + above) * lh, lines[i], ink, 0);
}

internal void draw_start(MapTab *tab) {
    /* no project yet: where to begin */
    Gfx *g = tab->app->gfx;
    f32 ui = tab->app->density;
    Color ink = tab->app->dark ? Rgb(0xe0eae5) : Rgb(0x13231d), dim = tab->app->dark ? Rgb(0x90a69b) : Rgb(0x4b6156);
    f32 x = g->w * 0.5f - 260 * ui, y = g->h * 0.5f - (120 + tab->app->recent_count * 14) * ui;
    f32 title_w = g->text(g->ctx, Font_Bold, 34 * ui, x, y, Str8Lit("lopan"), ink, 0);
    /* which lopan this is, small beside its name */
    g->text(g->ctx, Font_Sans, 14 * ui, x + title_w + 10 * ui, y, Str8Lit(LOPAN_VERSION), dim, 0);
    g->text(g->ctx, Font_Sans, 15 * ui, x, y + 30 * ui, TR("a map of a code base"), dim, 0);
    y += 84 * ui;
    g->text(g->ctx, Font_Bold, 14 * ui, x, y, Str8Lit("Ctrl+O"), ink, 0);
    g->text(g->ctx, Font_Sans, 14 * ui, x + 70 * ui, y, TR("open a project directory"), ink, 0);
    y += 44 * ui;
    if (tab->app->recent_count) {
        g->text(g->ctx, Font_Sans, 12 * ui, x, y, Str8Lit("recent"), dim, 0);
        y += 12 * ui;
        for (u32 i = 0; i < tab->app->recent_count; i++) {
            f32 rh = 28 * ui;
            b32 over = tab->app->hand == tab && tab->app->mx >= x - 10 * ui && tab->app->mx < x + 520 * ui &&
                       tab->app->my >= y && tab->app->my < y + rh;
            if (over)
                Gfx_Round(g, x - 10 * ui, y, 530 * ui, rh, 0,
                          tab->app->dark ? Rgba(0xffffff, 0.08f) : Rgba(0x000000, 0.07f));
            recent_row(tab->app, tab->app->recent[i], x, y + rh * 0.68f, 520 * ui, ink, dim);
            y += rh;
        }
    }
    if (tab->refused_why_len)
        draw_refused(tab, x, y + 16 * ui);
}

internal i32 start_hit(MapTab *tab, f32 mx, f32 my) {
    if (tab->refused_why_len && my >= tab->refused_y)
        return -1;
    f32 ui = tab->app->density;
    Pane *p = pane_of(tab->app, tab);
    if (!p)
        return -1;
    f32 x = p->w * 0.5f - 260 * ui,
        y = p->h * 0.5f - (120 + tab->app->recent_count * 14) * ui + 84 * ui + 44 * ui + 12 * ui;
    for (u32 i = 0; i < tab->app->recent_count; i++) {
        f32 rh = 28 * ui;
        if (mx >= x - 10 * ui && mx < x + 520 * ui && my >= y && my < y + rh)
            return (i32)i;
        y += rh;
    }
    return -1;
}

#include "app_panes.c"

/* the pointer says what a click would do */
internal void show_cursor(App *a) {
    if (a->scripted || !a->hand->proj)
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
    u32 want = on_gap(a) ? 4 : View_Cursor(a->hand->view);
    if (want >= ArrayCount(a->cursors))
        want = 0;
    if (want != a->cursor && a->cursors[want]) {
        SDL_SetCursor(a->cursors[want]);
        a->cursor = want;
    }
}

#include "app_row.c"
#include "app_links.c"

internal void draw(App *a) {
    GfxSdl_Begin(a->gfx, map_background(a->tab));
    draw_panes(a);
    show_cursor(a);
    draw_row(a);
    GfxSdl_End(a->gfx);
}

/* what the view asks for, and what its source is at. Under the card it waits until the map is there */
internal void view_step(MapTab *tab) {
    if (!tab->proj || job_modal(tab))
        return;
    View_FindTick(tab->view, app_now(tab->app));
    View_PanelTick(tab->view, app_now(tab->app));
    run_commands(tab);
    source_trouble(tab);
}

internal void app_work(App *a);
internal void handle(App *a, SDL_Event *e);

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
    f32 x = f->x * a->gfx->w, y = f->y * a->gfx->h; /* given from 0 to 1 across the window */
    Pane *p = pane_hand(a, x);
    x -= p->x;
    y -= p->y;
    if (!a->hand->proj || job_modal(a->hand))
        return;
    if (type == SDL_EVENT_FINGER_DOWN && !a->finger_count)
        pane_press(a, p, x, y);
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
            View_MouseCancel(a->hand->view);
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
            View_PanBy(a->hand->view, mx1 - mx0, my1 - my0);
            if (d0 > 1 && d1 > 1)
                View_ZoomBy(a->hand->view, mx1, my1, d1 / d0);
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
            View_Fling(a->hand->view, a->press.vx, a->press.vy); /* let go while moving: a flick */
        if (a->finger_count == 2 && now - a->pair.t0 < TWO_TAP_MS && a->pair.moved < TAP_SLOP * a->density)
            View_ZoomBy(a->hand->view, a->pair.mx, a->pair.my, 0.5); /* a tap of two fingers: back out */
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
    View_MouseCancel(a->hand->view);
    View_MouseDown(a->hand->view, VButton_Right, a->press.x0, a->press.y0, 1, 0);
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
        View_Text(a->tab->view, Str8Lit("F")); /* full screen, as F does */
        return;
    }
    u32 key = view_key(k->key, mods);
    if (a->tab->proj) {
#ifdef __APPLE__
        f32 at[5];
        if (caret_shown(a, &at[0], &at[1], &at[2], &at[3], &at[4]))
            View_MacKey(&key, &mods, (a->mods & SDL_KMOD_GUI) != 0);
#endif
        if (key != VKey_None)
            View_Key(a->tab->view, key, mods);
        return;
    }
    /* the start screen */
    if (key == 'o' && (mods & VMod_Ctrl))
        folder_ask(a->tab);
    if (key == 'q' && (mods & VMod_Ctrl))
        a->quit = b_true;
}

internal void handle_mouse_down(App *a, Pane *p, SDL_MouseButtonEvent *b, f32 x, f32 y) {
    MapTab *tab = p->tab;
    u32 button = view_button(b->button);
    if (tab->proj) {
        View_MouseDown(tab->view, button, x, y, b->clicks, mods_held(a));
        return;
    }
    /* the start screen: a recent project, clicked */
    if (button != VButton_Left)
        return;
    i32 hit = start_hit(tab, x, y);
    if (hit >= 0)
        open_project(tab, a->recent[hit]);
}

/* what the window hears whatever it shows. True: it was that */
internal b32 handle_window(App *a, SDL_Event *e) {
    if (e->type == SDL_EVENT_QUIT) {
        a->quit = b_true;
        return b_true;
    }
    if (e->type != SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED && e->type != SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED)
        return b_false;
    a->density = SDL_GetWindowPixelDensity(a->window);
    settings_apply(a, b_false);
    return b_true;
}

/* what is the row's, the gap's between two maps, or a key of the window: also under the card, and over every map */
internal b32 handle_row(App *a, SDL_Event *e) {
    f32 d = a->density;
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN: {
        u32 mods = mods_held(a), key = view_key(e->key.key, mods);
        if (key == VKey_Escape && a->row.menu.of) {
            a->row.menu.of = 0;
            return b_true;
        }
        if (key == VKey_Tab && !(a->mods & SDL_KMOD_CTRL))
            return b_false; /* (on a Mac the system has Cmd+Tab) */
        return window_key(a, key, mods);
    }
    case SDL_EVENT_MOUSE_MOTION: {
        b32 on_row = row_move(a, e->motion.x * d, e->motion.y * d);
        if (a->hand->proj && View_Dragged(a->hand->view))
            return b_false;
        return gap_move(a, e->motion.x * d) || on_row;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        f32 x = e->button.x * d, y = e->button.y * d;
        return row_press(a, view_button(e->button.button), x, y) || gap_press(a, x, y);
    }
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return row_release(a) | gap_release(a);
    case SDL_EVENT_MOUSE_WHEEL:
        if (e->wheel.mouse_y * d >= row_h(a))
            return b_false;
        row_go(a, e->wheel.y + e->wheel.x > 0 ? -1 : 1);
        return b_true;
    default:
        return b_false;
    }
}

/* a mouse event, for the map it is over: its place in the window is x, y */
internal void handle_mouse(App *a, SDL_Event *e, f32 x, f32 y) {
    Pane *p = pane_hand(a, x);
    x -= p->x;
    y -= p->y;
    View *v = p->tab->view;
    b32 finger = mouse_from_finger(e), proj = p->tab->proj != 0;
    if (job_modal(p->tab))
        return;
    /* the mouse a finger makes, or a real one: a finger's tap may wander further */
    if (proj && (e->type == SDL_EVENT_MOUSE_MOTION || e->type == SDL_EVENT_MOUSE_BUTTON_DOWN))
        View_SetTouch(v, finger);
    switch (e->type) {
    case SDL_EVENT_MOUSE_MOTION:
        a->mx = x;
        a->my = y;
        if (proj)
            View_MouseMove(v, x, y);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        pane_press(a, p, x, y);
        handle_mouse_down(a, p, &e->button, x, y);
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        u32 button = view_button(e->button.button);
        if (proj && (button == VButton_Left || button == VButton_Middle))
            View_MouseUp(v, button, x, y);
    } break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (proj && y >= 0) {
            f32 d = a->density;
            f64 at = (f64)e->wheel.timestamp / 1e9;
            b32 on_pad = View_WheelIsPad(&a->wheel, e->wheel.which, e->wheel.x, e->wheel.y, at);
            if (e->wheel.y != 0 && !(on_pad && View_WheelFinger(v, x, y, e->wheel.y * 10 * d)))
                /* (as it was turned, and not as it is heard: a slow frame between two turns is no pause of the wheel) */
                View_Wheel(v, x, y, e->wheel.y, mods_held(a), at);
            if (e->wheel.x != 0)
                View_WheelAcross(v, x, y, e->wheel.x);
        }
        break;
    default:
        break;
    }
}

internal void handle(App *a, SDL_Event *e) {
    f32 d = a->density;
    mods_follow(a, e);
    if (handle_window(a, e) || handle_row(a, e))
        return;
    b32 card =
        job_modal(a->tab) != 0; /* under it nothing is typed or clicked; and a finger that was down is not waited for */
    if (card && a->hand == a->tab) {
        a->finger_count = 0;
        a->pinching = a->press.held = b_false;
    }
    if (card)
        a->quit |= is_quit_key(e);
    /* while two fingers pinch, the mouse SDL makes of the first one is not listened to */
    if (a->pinching && mouse_from_finger(e))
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
        if (a->hand->proj && !job_modal(a->hand))
            View_ZoomBy(a->hand->view, a->mx, a->my, e->pinch.scale);
        break;
#endif
    case SDL_EVENT_MOUSE_MOTION:
        handle_mouse(a, e, e->motion.x * d, e->motion.y * d);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        handle_mouse(a, e, e->button.x * d, e->button.y * d);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        handle_mouse(a, e, e->wheel.mouse_x * d, e->wheel.mouse_y * d);
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (a->tab->proj && !card && !(a->mods & (SDL_KMOD_CTRL | SDL_KMOD_ALT)))
            View_Text(a->tab->view, Str8C(e->text.text));
        break;
    case SDL_EVENT_KEY_DOWN:
        if (!card)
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

/* SDL, the window, its renderer and fonts, and the first map's place. A script's window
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
    a->tab = tab_add(a);
    a->hand = a->tab;
    a->row.my = -1; /* (nobody has moved the pointer yet) */
    a->density = a->scripted ? 1 : SDL_GetWindowPixelDensity(a->window);
    if (a->density <= 0)
        a->density = 1;
    return b_true;
}

internal b32 window_seen(App *a) {
    return !(SDL_GetWindowFlags(a->window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED | SDL_WINDOW_HIDDEN));
}

/* something moves on its own: frames back to back */
internal b32 app_moving(App *a) {
    if (!window_seen(a))
        return b_false; /* (no frame would hold it up: it would ask without a pause) */
    b32 moving = b_false;
    for (u32 i = 0; i < a->pane_count; i++) {
        MapTab *tab = a->panes[i].tab;
        moving |= tab->proj && View_Animating(tab->view);
        moving |= tab->job && tab->job->label.size; /* the busy note turns */
    }
    return moving;
}

/* Asleep until something happens: an event, the next look at the disk, the
 * picture changing by itself (a caret blinks), a held finger becoming a
 * menu. True with an event in e */
internal b32 wait_event(App *a, SDL_Event *e) {
    if (app_moving(a) || a->dirty)
        return SDL_PollEvent(e);
    u64 now = OS_NowMs();
    i64 wait = 1000;
    for (u32 i = 0; i < a->tab_count; i++) {
        MapTab *tab = a->tabs[i];
        if (tab->proj && !tab->job) /* (with a job no look before it is done, and then it wakes this) */
            wait = Min(wait, (i64)tab->next_refresh - (i64)now);
        if (tab->proj)
            wait = Min(wait, agents_wake(tab));
    }
    f64 change = -1; /* the picture's own */
    for (u32 i = 0; i < a->pane_count; i++) {
        MapTab *tab = a->panes[i].tab;
        f64 next = tab->proj ? View_NextChange(tab->view, app_now(a)) : -1;
        change = next >= 0 && (change < 0 || next < change) ? next : change;
    }
    if (change >= 0 && change * 1000 < wait)
        wait = (i64)(change * 1000) + 1;
    i64 link = links_step(a);
    if (link >= 0)
        wait = Min(wait, link + 1);
    i64 press = a->hand->proj ? long_press(a) : -1;
    if (press >= 0 && press < wait)
        wait = press + 1;
    b32 got = SDL_WaitEventTimeout(e, (i32)Clamp(1, wait, 1000));
    if (change >= 0 && OS_NowMs() >= now + (u64)(change * 1000))
        a->dirty = b_true;
    return got;
}

/* what one map is at between two frames, whether it is in front or not */
internal void tab_work(MapTab *tab) {
    job_poll(tab);
    view_step(tab);
    if (!tab->proj)
        return;
    agents_step(tab);
    ask_next(tab);
    selection_look(tab);
    if (!tab->job && OS_NowMs() >= tab->next_refresh) {
        tab->next_refresh = OS_NowMs() + REFRESH_MS;
        refresh(tab); /* on the worker, if the watch says anything changed */
    }
}

/* between frames: jobs done, a folder picked, what the views asked, the inboxes, the disk */
internal void app_work(App *a) {
    if (a->hand->proj)
        long_press(a);
    tabs_closing(a);
    folder_take(a);
    MapTab *tabs[TABS_MOST]; /* (one may close meanwhile) */
    u32 count = a->tab_count;
    MemCopy(tabs, a->tabs, sizeof(tabs));
    for (u32 i = 0; i < count; i++)
        if (tabs[i]->no && !tabs[i]->closing)
            tab_work(tabs[i]);
    links_step(a);
    links_others(a);
}

/* an input method (Chinese, Japanese) opens at the cursor of what is typed into */
internal void caret_follow(App *a) {
    f32 x, y, w, h, cursor, d = a->density;
    if (!caret_shown(a, &x, &y, &w, &h, &cursor))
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
    if (!window_seen(a))
        return;
    for (u32 i = 0; i < a->pane_count; i++)
        a->panes[i].tab->drew_at_work = a->panes[i].tab->job != 0;
    draw(a);
    caret_follow(a);
    SDL_RenderPresent(a->renderer);
    fetch_seen(a); /* what that frame lacked: drawn again when it comes */
}

/* The window is to be closed: what is under way for its maps is waited for, or let go of (job_let_go). It stays alive meanwhile */
internal void jobs_end(App *a) {
    b32 busy = b_true;
    for (u32 slot = 0; slot < TABS_MOST; slot++)
        if (a->slots[slot].no)
            jobs_drop(&a->slots[slot], b_true);
    while (busy) {
        busy = b_false;
        for (u32 slot = 0; slot < TABS_MOST; slot++) {
            MapTab *tab = &a->slots[slot];
            if (!tab->no || !tab->job)
                continue;
            job_let_go(tab);
            job_poll(tab);
            busy |= tab->job != 0;
        }
        SDL_Event e;
        if (busy && SDL_WaitEventTimeout(&e, 10))
            do
                handle_window(a, &e);
            while (SDL_PollEvent(&e));
        if (card_due(a->tab)) {
            a->dirty = b_true;
            app_frame(a);
        }
    }
}

/* every map closed, with what serves it: all of them are told to end, and then waited for */
internal void tabs_end(App *a) {
    for (u32 slot = 0; slot < TABS_MOST; slot++)
        if (a->slots[slot].no)
            tab_free(&a->slots[slot]);
    a->tab_count = 0;
    a->tab = 0;
    while (SDL_GetAtomicInt(&a->closing))
        SDL_Delay(5);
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
    jobs_end(a);
    SDL_HideWindow(a->window); /* (what it started may take a moment to end) */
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

    Arena *arena = ArenaAlloc(GB(1));
    App *a = PushStruct(arena, App);
    a->arena = arena;
    Settings_Load();
    Tr_Load(Settings_Get("language"));
    a->grain_said = args.grain;
    a->scripted = args.script.size != 0;
    if (!window_open(a, args.width, args.height))
        return 1;
    settings_apply(a, b_true);
    panes_say(a);
    editor_as_set(a->tab);
    if (args.theme >= 0) { /* --dark and --light say it for this run */
        a->dark = args.theme;
        View_SetDark(a->tab->view, a->dark);
    }
    recent_load(a);
    if (!a->scripted)
        worker_start(a->tab); /* before anything is opened: the window hears its user meanwhile */
    if (args.dir.size)
        open_project(a->tab, args.dir);

    if (a->scripted) {
        if (!a->tab->proj) {
            fprintf(stderr, "lopan-app: --script needs a directory\n");
            return 2;
        }
        status = script_run(a, args.script) ? 1 : 0;
        a->quit = b_true;
        jobs_end(a);
    } else
        app_loop(a);
    tabs_end(a); /* (a remote's connection ends with quit) */
    SDL_Quit();
    return status;
}
