/*
 * The window, in a page: app_sdl.c as it is, with three things done the
 * browser's way.
 *
 *   waiting   natively the loop sleeps in SDL_WaitEventTimeout until an
 *             event or a timeout. In a page nothing sleeps unless the page
 *             is given back: here the wait gives it back until the browser
 *             delivers input (or the time is up). Idle, the module does
 *             nothing at all; no timer ticks.
 *   frames    one per animation frame of the browser (requestAnimationFrame):
 *             paced to the screen while something moves, and none at all
 *             while the tab is hidden.
 *   the page  the window fills it and follows its size; there is no folder
 *             dialog (the project comes with the page).
 *   talking   the page and the map talk as other programs and the map do
 *             on a desktop (docs/inbox.md), both ways:
 *               Module.lopanTell(kind, place, text, from)
 *                 an inbox line from the page: kind is say, focus, prompt
 *                 or act, place a node id, path:line or path (focus: the
 *                 map goes there, as the `agents` setting allows)
 *               window 'lopan-select' event, detail { id, path, kind,
 *                 name, line0, line1 }
 *                 the selection, whenever it changes (id '': none)
 *               window 'lopan-places' event, detail { count }
 *                 the map is drawn (again): every place on it is in
 *                 /tmp/lopan-places, a line each: id, kind, name, line0,
 *                 line1, tab-separated (so a page knows what it can show)
 */
#include <emscripten.h>
#include <SDL3/SDL.h>
#include <string.h>
#include "../src/lopan/lopan.h"
#include "../src/view/view.h"

/* until the browser delivers input, or `ms` pass. Resolved a turn later,
 * so SDL's own listeners have queued the event by the time we look. */
EM_ASYNC_JS(void, web_wait_input, (int ms), {
    await new Promise(resolve = > {
        let done = false, timer = 0;
        const kinds = [
            'pointerdown', 'pointerup', 'pointermove', 'mousedown', 'mouseup', 'mousemove', 'wheel', 'keydown', 'keyup',
            'touchstart', 'touchmove', 'touchend', 'resize', 'focus', 'blur', 'contextmenu', 'drop', 'lopan-tell'
        ];
        const finish = () => {
            if (done)
                return;
            done = true;
            clearTimeout(timer);
            for (const k of kinds)
                window.removeEventListener(k, finish, true);
            document.removeEventListener('visibilitychange', finish, true);
            setTimeout(resolve, 0);
        };
        for (const k of kinds)
            window.addEventListener(k, finish, true);
        document.addEventListener('visibilitychange', finish, true);
        timer = setTimeout(finish, ms);
    });
});

/* the next frame the browser will show (none while the tab is hidden) */
EM_ASYNC_JS(void, web_next_frame, (void), { await new Promise(resolve = > requestAnimationFrame(() = > resolve())); });

static bool web_wait(SDL_Event *e, Sint32 ms) {
    double end = emscripten_get_now() + ms;
    for (;;) {
        if (SDL_PollEvent(e))
            return true;
        double left = end - emscripten_get_now();
        if (left <= 0)
            return false;
        web_wait_input((int)left + 1);
    }
}

/* what the page says: inbox lines it appends to WEB_TELL (Module.lopanTell,
 * which also wakes the wait above), read with the project's own inbox */
#define WEB_TELL "/tmp/lopan-tell"
static u64 web_tell_at;

EM_JS(void, web_tell_install, (void), {
    if (Module['lopanTell'])
        return;
    const B = String.fromCharCode(92), TAB = String.fromCharCode(9), NL = String.fromCharCode(10),
          CR = String.fromCharCode(13);
    const esc = s = > String(s == null ? '' : s)
                          .split(B)
                          .join(B + B)
                          .split(TAB)
                          .join(B + 't')
                          .split(NL)
                          .join(B + 'n')
                          .split(CR)
                          .join(B + 'r');
    Module['lopanTell'] = (kind, place, text, from) => {
        const FS = Module['FS'], path = '/tmp/lopan-tell';
        let old = '';
        try {
            old = FS.readFile(path, { encoding : 'utf8' });
        }
        catch(e) {
        }
        FS.writeFile(
            path,
            old + [ kind, Math.floor(Date.now() / 1000), esc(from || 'page'), esc(place), esc(text) ].join(TAB) + NL);
        window.dispatchEvent(new Event('lopan-tell'));
    };
});

static b32 web_told(void) {
    OS_Stat st = OS_StatPath(Str8Lit(WEB_TELL));
    return st.kind == OS_Kind_File && st.size > web_tell_at;
}

static u32 web_inbox_read(Arena *arena, String8 path, u64 *offset, InboxMsg **out) {
    InboxMsg *mine, *page;
    u32 n = Inbox_Read(arena, path, offset, &mine);
    u32 m = Inbox_Read(arena, Str8Lit(WEB_TELL), &web_tell_at, &page);
    /* all of it read: emptied, so it never grows */
    if (web_tell_at && OS_StatPath(Str8Lit(WEB_TELL)).size == web_tell_at) {
        OS_FileWrite(Str8Lit(WEB_TELL), Str8(0, 0));
        web_tell_at = 0;
    }
    if (!m) {
        *out = mine;
        return n;
    }
    if (!n) {
        *out = page;
        return m;
    }
    InboxMsg *all = PushArray(arena, InboxMsg, n + m);
    memcpy(all, mine, sizeof(InboxMsg) * n);
    memcpy(all + n, page, sizeof(InboxMsg) * m);
    *out = all;
    return n + m;
}

/* after each frame drawn: the selection, if it changed, to the page */
static void web_after_frame(void *app);

static bool web_present(SDL_Renderer *r, void *app) {
    bool ok = SDL_RenderPresent(r);
    web_after_frame(app);
    web_next_frame();
    return ok;
}

/* A touchpad's pinch, as browsers give it, made a zoom. Chrome, Firefox
 * and Edge send it as a wheel with ctrlKey set (and zoom the whole page
 * unless told not to); its steps are a fifth of a mouse wheel's, so they
 * are passed on to SDL five times bigger. Safari sends gesture events
 * with a scale instead: turned into wheel steps of the same zoom. Two
 * fingers on a touch screen need none of this: SDL has them as fingers. */
EM_JS(void, web_pinch_install, (void), {
    const canvas = Module['canvas'];
    if (!canvas || canvas.lopanPinch)
        return;
    canvas.lopanPinch = true;
    const wheel = (target, x, y, deltaY) =
        >
        target.dispatchEvent(new WheelEvent(
            'wheel', { deltaY : deltaY, deltaMode : 0, clientX : x, clientY : y, bubbles : true, cancelable : true }));
    window.addEventListener('wheel',
                            e = >
                                {
                                    if (!e.ctrlKey || e.target != = canvas)
                                        return;
                                    e.preventDefault();
                                    e.stopImmediatePropagation();
                                    wheel(canvas, e.clientX, e.clientY,
                                          (e.deltaMode == = 1 ? e.deltaY * 33 : e.deltaY) * 5);
                                },
                            { capture : true, passive : false });
    let last = 1, gx = 0, gy = 0;
    canvas.addEventListener('gesturestart',
                            e = >
                                {
                                    e.preventDefault();
                                    last = 1;
                                    gx = e.clientX;
                                    gy = e.clientY;
                                },
                            { passive : false });
    canvas.addEventListener('gesturechange',
                            e = >
                                {
                                    e.preventDefault();
                                    if (!(e.scale > 0))
                                        return;
                                    /* a zoom by r is a wheel of -500 ln r here (100 to a step, a step zooms by e^0.2) */
                                    wheel(canvas, gx, gy, -500 * Math.log(e.scale / last));
                                    last = e.scale;
                                },
                            { passive : false });
    canvas.addEventListener('gestureend', e = > e.preventDefault(), { passive : false });
});

/* the window is the page: it fills it, and follows it when it is resized */
static SDL_Window *web_window(const char *title, int w, int h, SDL_WindowFlags flags) {
    SDL_Window *win = SDL_CreateWindow(title, w, h, flags | SDL_WINDOW_FILL_DOCUMENT);
    web_pinch_install();
    web_tell_install();
    return win;
}

/* a page has no folder dialog: the project comes with the page */
static void web_no_dialog(SDL_DialogFileCallback cb, void *data, SDL_Window *w, const char *where, bool many) {
    (void)w;
    (void)where;
    (void)many;
    if (cb)
        cb(data, 0, -1);
}

#define SDL_WaitEventTimeout     web_wait
#define SDL_RenderPresent(r)     web_present((r), a) /* each call has its App as `a` */
#define SDL_CreateWindow         web_window
#define SDL_ShowOpenFolderDialog web_no_dialog
#define Inbox_Read               web_inbox_read
#define OS_WatchPoll(w)          (web_told() ? 1 : OS_WatchPoll(w))
#include "../src/app/app_sdl.c"

EM_JS(void, web_selected, (const char *id, const char *kind, const char *name, int line0, int line1), {
    const i = UTF8ToString(id), at = i.indexOf('#');
    window.dispatchEvent(new CustomEvent('lopan-select', {
        detail : {
            id : i,
            path : at < 0 ? i : i.slice(0, at),
            kind : UTF8ToString(kind),
            name : UTF8ToString(name),
            line0 : line0,
            line1 : line1
        }
    }));
});

EM_JS(void, web_placed, (int count),
      { window.dispatchEvent(new CustomEvent('lopan-places', { detail : { count : count } })); });

/* every place of a new index, for the page */
static void web_places(Index *ix) {
    Out o = OutMake();
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        OutStr(&o, n->id);
        OutStr(&o, Str8Lit("\t"));
        OutStr(&o, n->kind);
        OutStr(&o, Str8Lit("\t"));
        OutStr(&o, n->name);
        OutF(&o, "\t%u\t%u\n", n->line0, n->line1);
    }
    OS_FileWrite(Str8Lit("/tmp/lopan-places"), OutString(&o));
    ArenaRelease(o.arena);
    web_placed((int)ix->node_count);
}

static void web_after_frame(void *app) {
    static char last[4096];
    static usize last_size = (usize)-1;
    static Index *placed;
    App *a = app;
    if (!a->proj || !a->view)
        return;
    Index *now = View_Index(a->view);
    if (now && now != placed && now->node_count) {
        placed = now;
        web_places(now);
    }
    String8 sel = View_Selection(a->view);
    if (sel.size == last_size && !memcmp(sel.str, last, sel.size))
        return;
    last_size = Min(sel.size, sizeof(last));
    memcpy(last, sel.str, last_size);
    ArenaTemp t = ScratchGet(0, 0);
    Index *ix = View_Index(a->view);
    u32 n = ix && sel.size ? Idx_Find(ix, sel) : NODE_NONE;
    Node *node = n != NODE_NONE ? &ix->nodes[n] : 0;
    web_selected(Str8CStr(t.arena, sel), Str8CStr(t.arena, node ? node->kind : Str8(0, 0)),
                 Str8CStr(t.arena, node ? node->name : Str8(0, 0)), node ? (int)node->line0 : 0,
                 node ? (int)node->line1 : 0);
    ScratchRelease(t);
}
