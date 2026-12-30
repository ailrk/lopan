/* Drawn into a part of the window (GfxSdl_Pane) a picture is the one there would be in a window of that size, point for
 * point, and the rest of the window keeps what it had. No window and no screen: SDL's software renderer, onto surfaces.
 *
 *   just gfx-pane */

#include "../src/lopan.h"
#include "../src/gfx_sdl.h"

#pragma push_macro("internal")
#undef internal
#include <SDL3/SDL_main.h>
#pragma pop_macro("internal")
#include <stdio.h>
#include <string.h>

#define WINDOW_W 640
#define WINDOW_H 400
#define AROUND   0x3366ccu /* what the window has where nothing is drawn */

typedef struct {
    SDL_Surface *surface;
    SDL_Renderer *renderer;
    Gfx *gfx;
} Canvas;

/* a part of the window */
typedef struct {
    char const *what;
    int x, y, w, h;
} Pane;

global int fails;

internal void check(b32 holds, char const *pane, char const *what) {
    if (holds)
        return;
    fails++;
    fprintf(stderr, "FAIL  %s: %s\n", pane, what);
}

internal b32 canvas_make(Canvas *c, int w, int h, String8 font) {
    String8 fonts[Font_Count] = { 0 };
    fonts[Font_Sans] = fonts[Font_Mono] = font;
    c->surface = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    c->renderer = c->surface ? SDL_CreateSoftwareRenderer(c->surface) : 0;
    c->gfx = c->renderer ? GfxSdl_Make(c->renderer, fonts) : 0;
    return c->gfx != 0;
}

/* what lies further down is smaller and nearer to the middle, as in the 3D view */
internal void slant(void *user, f32 *x, f32 *y) {
    Gfx *g = user;
    f32 part = 0.7f + 0.3f * *y / g->h;
    *x = g->w / 2 + (*x - g->w / 2) * part;
    *y = g->h * 0.1f + *y * 0.8f;
}

/* a bit of all a map draws, over every edge of the room it has */
internal void scene(Gfx *g) {
    g->rect(g->ctx, 0, 0, g->w, g->h, Rgb(0xdce7e0));
    g->rect(g->ctx, -500, 40, 3000, 12, Rgb(0xc0410f));
    g->rect(g->ctx, 60, -500, 12, 3000, Rgb(0x1f6fd0));
    Gfx_Curve(g, -200, -100, g->w, 0, g->w + 300, g->h + 200, 5, Rgba(0x0f5c46, 0.6f));

    g->clip(g->ctx, 100, 60, 90, 50);
    g->text(g->ctx, Font_Sans, 22, 90, 90, Str8Lit("cut on both sides"), Rgb(0x13231d), 0);
    g->unclip(g->ctx);
    g->clip(g->ctx, g->w - 40, 120, 400, 400); /* further than there is room */
    g->rect(g->ctx, 0, 0, 3000, 3000, Rgb(0x8aa497));
    g->unclip(g->ctx);
    g->text(g->ctx, Font_Sans, 17, g->w - 60, g->h - 8, Str8Lit("over the corner"), Rgb(0x13231d), 0);

    g->project = slant;
    g->project_user = g;
    g->clip(g->ctx, 20, 130, 150, 60);
    g->rect(g->ctx, 0, 0, 3000, 3000, Rgb(0xffe2a8));
    g->text(g->ctx, Font_Sans, 20, 30, 170, Str8Lit("on a slant"), Rgb(0x13231d), 0);
    g->unclip(g->ctx);
    g->project = 0;
    g->rect(g->ctx, 4, 4, 30, 6, Rgb(0x13231d)); /* the last thing waits to be sent out */
}

/* what the window has itself: a frame along its edge before the pane is drawn, a line within that after it */
#define FRAME  3
#define BEFORE 0xffcc00u
#define AFTER  0x9944ccu

internal void frame(Gfx *g, int in, u32 colour) {
    f32 w = g->w - 2 * (f32)in, h = g->h - 2 * (f32)in;
    Gfx_Frame(g, (f32)in, (f32)in, w, h, FRAME, Rgb(colour));
}

/* how far a point is from the window's edge */
internal int from_edge(int x, int y) {
    return Min(Min(x, y), Min(WINDOW_W - 1 - x, WINDOW_H - 1 - y));
}

internal u32 pixel(SDL_Surface *s, int x, int y) {
    u32 p;
    memcpy(&p, (u8 *)s->pixels + (usize)y * (usize)s->pitch + (usize)x * 4, 4);
    return p;
}

internal u32 rgb_pixel(u32 colour) {
    Color c = Rgb(colour);
    u32 p;
    memcpy(&p, &c, 4);
    return p;
}

internal b32 in_pane(Pane const *p, int x, int y) {
    return x >= p->x && x < p->x + p->w && y >= p->y && y < p->y + p->h;
}

internal void check_pane(Canvas *window, Pane const *p, String8 font) {
    Canvas alone = { 0 };
    if (!canvas_make(&alone, p->w, p->h, font)) {
        check(b_false, p->what, SDL_GetError());
        return;
    }
    GfxSdl_Begin(alone.gfx, Rgb(AROUND));
    scene(alone.gfx);
    GfxSdl_End(alone.gfx);
    SDL_FlushRenderer(alone.renderer);

    GfxSdl_Begin(window->gfx, Rgb(AROUND));
    f32 whole_w = window->gfx->w, whole_h = window->gfx->h;
    frame(window->gfx, 0, BEFORE);
    GfxSdl_Pane(window->gfx, p->x, p->y, p->w, p->h);
    check(window->gfx->w == (f32)p->w && window->gfx->h == (f32)p->h, p->what, "it says another size");
    scene(window->gfx);
    GfxSdl_WholeWindow(window->gfx);
    frame(window->gfx, FRAME, AFTER);
    check(window->gfx->w == whole_w && window->gfx->h == whole_h, p->what, "the window's size isn't back");
    GfxSdl_End(window->gfx);
    SDL_FlushRenderer(window->renderer);

    u32 other = 0, beside = 0, after = 0;
    for (int y = 0; y < WINDOW_H; y++)
        for (int x = 0; x < WINDOW_W; x++) {
            u32 is = pixel(window->surface, x, y);
            int edge = from_edge(x, y);
            if (edge >= FRAME && edge < 2 * FRAME)
                after += is != rgb_pixel(AFTER);
            else if (in_pane(p, x, y))
                other += is != pixel(alone.surface, x - p->x, y - p->y);
            else
                beside += is != rgb_pixel(edge < FRAME ? BEFORE : AROUND);
        }
    check(other == 0, p->what, "its picture is another than in a window of its own");
    check(beside == 0, p->what, "beside it the window is not as it was");
    check(after == 0, p->what, "what the window drew after it is not where it belongs");

    SDL_DestroyRenderer(alone.renderer);
    SDL_DestroySurface(alone.surface);
}

int main(int argc, char **argv) {
    /* the font named, else one that a system has */
    char const *fonts[] = { argc > 1 ? argv[1] : "", "/System/Library/Fonts/Supplemental/Arial.ttf",
                            "C:/Windows/Fonts/arial.ttf" };
    String8 font = { 0 };
    Arena *arena = ArenaAlloc(MB(1));
    for (u32 i = 0; i < ArrayCount(fonts) && !font.size; i++) {
        String8 real = OS_RealPath(arena, Str8C(fonts[i])); /* (it may be a link) */
        if (real.size && OS_StatPath(real).kind == OS_Kind_File)
            font = real;
    }
    if (!font.size) {
        puts("gfx-pane: not checked, there is no font here");
        return 0;
    }

    Canvas window = { 0 };
    if (!canvas_make(&window, WINDOW_W, WINDOW_H, font)) {
        fprintf(stderr, "gfx-pane: %s\n", SDL_GetError());
        return 1;
    }
    Pane const panes[] = { { "the left half", 0, 0, 320, 400 },
                           { "the right half", 320, 0, 320, 400 },
                           { "under a row of tabs", 0, 34, 640, 366 },
                           { "in the middle", 101, 57, 333, 211 } };
    for (u32 i = 0; i < ArrayCount(panes); i++)
        check_pane(&window, &panes[i], font);
    printf("gfx-pane: %d parts of a window, %d failed\n", (int)ArrayCount(panes), fails);
    SDL_DestroyRenderer(window.renderer);
    SDL_DestroySurface(window.surface);
    ArenaRelease(arena);
    return fails != 0;
}
