#ifndef GFX_H
#define GFX_H

/*
 * What the map view needs from a screen: filled shapes and text. The view
 * draws through this and knows nothing else about where the pixels go;
 * a backend (gfx_sdl.c is the one there is) fills in the functions.
 *
 * Coordinates are pixels, y down. Colors are not premultiplied.
 */

#include "base_types.h"
#include "base_string.h"

typedef struct {
    u8 r, g, b, a;
} Color;

typedef enum {
    Font_Sans,
    Font_Bold,
    Font_Mono,
    Font_MonoBold, /* as wide as Font_Mono, letter for letter; the backend sees to it */
    Font_Count
} FontId;

typedef u32 PictureNo; /* of a held picture (Gfx.hold): counted up, never given twice; 0: none */
typedef struct Gfx Gfx;
struct Gfx {
    void *ctx;
    f32 w, h; /* the surface */

    void (*rect)(void *ctx, f32 x, f32 y, f32 w, f32 h, Color c);
    /* a convex quad, corners in order */
    void (*quad)(void *ctx, f32 const *xy8, Color c);
    /* the same, a colour at each corner, blended between (soft edges); may be absent */
    void (*quad_shade)(void *ctx, f32 const *xy8, Color const *c4);
    /* x is the left edge, y the baseline; returns the width drawn.
     * `advance` > 0 puts every character that far from the last (code,
     * which must line up with the map's cells whatever the font says). */
    f32 (*text)(void *ctx, FontId font, f32 size, f32 x, f32 y, String8 s, Color c, f32 advance);
    f32 (*text_width)(void *ctx, FontId font, f32 size, String8 s);
    /* width of one character of the mono font, as a part of its size */
    f32 (*mono_advance)(void *ctx);
    void (*clip)(void *ctx, f32 x, f32 y, f32 w, f32 h);
    void (*unclip)(void *ctx);

    /* when set, every corner drawn goes through it first, text too, and
     * clipping is to what the clip's corners become (the 3D view tilts the map so) */
    void (*project)(void *user, f32 *x, f32 *y);
    void *project_user;
    /* A picture kept from one frame to the next, for what is much to draw and seldom another. Between hold and held all
     * goes into it, a surface of w by h that begins with nothing on it. hold gives its number, 0 if there can be none, and
     * takes that of the one it is instead of (0: of none). There are few of them, for all maps of the window together: has
     * says whether one is still there, and show draws it. May be absent. held_lost counts how often all were lost (the
     * screen's driver may drop them) */
    PictureNo (*hold)(void *ctx, PictureNo instead, u32 w, u32 h);
    void (*held)(void *ctx);
    b32 (*has)(void *ctx, PictureNo no);
    void (*show)(void *ctx, PictureNo no, f32 x, f32 y, f32 w, f32 h, f32 alpha);
    u32 held_lost;
    b32 turned; /* text stands at an angle: its letters are put between the pixels, not on them */
};

/* shapes made from the above */
void Gfx_Frame(Gfx *g, f32 x, f32 y, f32 w, f32 h, f32 thick, Color c);
void Gfx_Line(Gfx *g, f32 x0, f32 y0, f32 x1, f32 y1, f32 thick, Color c);
/* a quadratic curve from 0 to 1, bent toward c */
void Gfx_Curve(Gfx *g, f32 x0, f32 y0, f32 cx, f32 cy, f32 x1, f32 y1, f32 thick, Color c);
/* a stroke through n + 1 points, dashed if dash > 0 */
void Gfx_Polyline(Gfx *g, f32 const *xy, int n, f32 thick, f32 dash, Color c);
/* the same in dashes `dash` long, as long gaps between */
void Gfx_CurveDashed(Gfx *g, f32 x0, f32 y0, f32 cx, f32 cy, f32 x1, f32 y1, f32 thick, f32 dash, Color c);
void Gfx_Disc(Gfx *g, f32 x, f32 y, f32 r, Color c);
/* a rectangle with its corners cut round */
void Gfx_Round(Gfx *g, f32 x, f32 y, f32 w, f32 h, f32 r, Color c);

internal inline Color Rgb(u32 hex) {
    Color c = { (u8)(hex >> 16), (u8)(hex >> 8), (u8)hex, 255 };
    return c;
}
internal inline Color Rgba(u32 hex, f32 a) {
    Color c = Rgb(hex);
    c.a = (u8)(a < 0 ? 0 : a > 1 ? 255 : a * 255 + 0.5f);
    return c;
}
internal inline Color Fade(Color c, f32 a) {
    c.a = (u8)((a < 0 ? 0 : a > 1 ? 1 : a) * c.a + 0.5f);
    return c;
}

#endif /* GFX_H */
