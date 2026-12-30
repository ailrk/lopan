#ifndef GFX_SDL_H
#define GFX_SDL_H

/* The SDL3 backend of gfx.h: everything is drawn as triangles from one
 * texture that holds the glyphs (rasterised here with stb_truetype) and a
 * white spot for plain shapes, so a frame is a handful of draw calls. */

#include "gfx.h"
/* SDL has a struct member called `internal`, which is a macro here */
#pragma push_macro("internal")
#undef internal
#include <SDL3/SDL.h>
#pragma pop_macro("internal")

/* font files in FontId order; a missing one falls back to the first */
Gfx *GfxSdl_Make(SDL_Renderer *renderer, String8 const *font_paths);
void GfxSdl_Begin(Gfx *g, Color clear); /* reads the output size */
/* From now on all is drawn into this part of the window, in pixels: its corner is 0, 0, g->w and g->h are its size, and nothing
 * leaves it. Between Begin and End, with no clip and no projection set */
void GfxSdl_Pane(Gfx *g, int x, int y, int w, int h);
void GfxSdl_WholeWindow(Gfx *g);               /* and back; Begin does that, too */
void GfxSdl_End(Gfx *g);                       /* draws what is batched; the caller presents */
void GfxSdl_AddFallback(Gfx *g, String8 path); /* a font for glyphs the others lack, read when first needed */
void GfxSdl_SetFallbackFinder(Gfx *g, void (*finder)(Gfx *g)); /* called (once) the first time a glyph is missing */

#endif
