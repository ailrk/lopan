/*
 * The window, in a page: app_sdl.c as it is. Natively showing a frame
 * waits for the screen; in a browser nothing waits unless asked to, and a
 * loop that never lets go of the page freezes it. So after each frame the
 * page gets its turn.
 */
#include <emscripten.h>
#include <SDL3/SDL.h>

static bool web_present(SDL_Renderer *r) {
    bool ok = SDL_RenderPresent(r);
    emscripten_sleep(0);
    return ok;
}
/* a page has no folder dialog: the project comes with the page */
static void web_no_dialog(SDL_DialogFileCallback cb, void *data, SDL_Window *w, const char *where, bool many) {
    (void)w; (void)where; (void)many;
    if (cb) cb(data, 0, -1);
}
/* the window is the page: it fills it, and follows it when it is resized */
static SDL_Window *web_window(const char *title, int w, int h, SDL_WindowFlags flags) {
    return SDL_CreateWindow(title, w, h, flags | SDL_WINDOW_FILL_DOCUMENT);
}
#define SDL_RenderPresent web_present
#define SDL_CreateWindow web_window
#define SDL_ShowOpenFolderDialog web_no_dialog
#include "../src/app/app_sdl.c"
