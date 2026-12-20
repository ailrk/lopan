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
 */
#include <emscripten.h>
#include <SDL3/SDL.h>

/* until the browser delivers input, or `ms` pass. Resolved a turn later,
 * so SDL's own listeners have queued the event by the time we look. */
EM_ASYNC_JS(void, web_wait_input, (int ms), {
    await new Promise(resolve => {
        let done = false, timer = 0;
        const kinds = ['pointerdown', 'pointerup', 'pointermove', 'mousedown', 'mouseup', 'mousemove', 'wheel', 'keydown', 'keyup',
                       'touchstart', 'touchmove', 'touchend', 'resize', 'focus', 'blur', 'contextmenu', 'drop'];
        const finish = () => {
            if (done) return;
            done = true;
            clearTimeout(timer);
            for (const k of kinds) window.removeEventListener(k, finish, true);
            document.removeEventListener('visibilitychange', finish, true);
            setTimeout(resolve, 0);
        };
        for (const k of kinds) window.addEventListener(k, finish, true);
        document.addEventListener('visibilitychange', finish, true);
        timer = setTimeout(finish, ms);
    });
});

/* the next frame the browser will show (none while the tab is hidden) */
EM_ASYNC_JS(void, web_next_frame, (void), {
    await new Promise(resolve => requestAnimationFrame(() => resolve()));
});

static bool web_wait(SDL_Event *e, Sint32 ms) {
    double end = emscripten_get_now() + ms;
    for (;;) {
        if (SDL_PollEvent(e)) return true;
        double left = end - emscripten_get_now();
        if (left <= 0) return false;
        web_wait_input((int)left + 1);
    }
}

static bool web_present(SDL_Renderer *r) {
    bool ok = SDL_RenderPresent(r);
    web_next_frame();
    return ok;
}

/* the window is the page: it fills it, and follows it when it is resized */
static SDL_Window *web_window(const char *title, int w, int h, SDL_WindowFlags flags) {
    return SDL_CreateWindow(title, w, h, flags | SDL_WINDOW_FILL_DOCUMENT);
}

/* a page has no folder dialog: the project comes with the page */
static void web_no_dialog(SDL_DialogFileCallback cb, void *data, SDL_Window *w, const char *where, bool many) {
    (void)w; (void)where; (void)many;
    if (cb) cb(data, 0, -1);
}

#define SDL_WaitEventTimeout     web_wait
#define SDL_RenderPresent        web_present
#define SDL_CreateWindow         web_window
#define SDL_ShowOpenFolderDialog web_no_dialog
#include "../src/app/app_sdl.c"
