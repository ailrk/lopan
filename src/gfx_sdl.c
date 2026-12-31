#include "gfx_sdl.h"
#include "os.h"

#include <math.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "../third_party/stb_truetype.h"
#pragma GCC diagnostic pop

#define ATLAS       2048
#define GLYPH_SLOTS 32768 /* a power of two */
#define MAX_VERTS   60000

typedef struct {
    u64 key; /* 0 = empty */
    u16 x, y, w, h;
    i16 ox, oy;
    f32 advance;
} Glyph;

typedef struct {
    SDL_Texture *texture;
    u32 w, h; /* so much of it is in use */
    PictureNo no;
    u32 used; /* GfxSdl.kept_turn */
} Kept;

typedef struct {
    Gfx gfx;
    SDL_Renderer *renderer;
    SDL_Texture *texture;
    u8 *pixels; /* ATLAS x ATLAS, RGBA */
    b32 dirty;
    int dirty_y0, dirty_y1;
    int pen_x, pen_y, row_h;
    Glyph *glyphs;
    u32 glyph_count;
    stbtt_fontinfo fonts[Font_Count];
    b32 has_font[Font_Count];
    /* fonts for what the others have no glyph for (Chinese, Japanese...): read the first time one is needed */
    struct {
        String8 path;
        stbtt_fontinfo info;
        b32 tried, ok;
    } fallback[4];
    u32 fallback_count;
    void (*finder)(Gfx *g); /* asked for fallbacks the first time a glyph is missing */
    b32 found;
    Arena *arena;
    f32 mono_adv;
    SDL_Vertex *verts;
    int vert_count;
    int *indices;
    int index_count;
    b32 smooth;         /* the texture is read between its pixels, for text that is turned (Gfx.turned) */
    Kept kept[2];       /* the pictures that are held (Gfx.hold): as many as maps are seen side by side */
    PictureNo kept_no;  /* the last one's */
    u32 kept_turn;      /* counted up whenever one is used */
    f32 full_w, full_h; /* the surface, while that is drawn into */
} GfxSdl;

internal void flush(GfxSdl *s) {
    if (s->dirty) {
        SDL_Rect r = { 0, s->dirty_y0, ATLAS, s->dirty_y1 - s->dirty_y0 };
        SDL_UpdateTexture(s->texture, &r, s->pixels + (usize)s->dirty_y0 * ATLAS * 4, ATLAS * 4);
        s->dirty = b_false;
    }
    if (s->vert_count)
        SDL_RenderGeometry(s->renderer, s->texture, s->verts, s->vert_count, s->indices, s->index_count);
    s->vert_count = s->index_count = 0;
}

internal void atlas_reset(GfxSdl *s) {
    MemZero(s->pixels, (usize)ATLAS * ATLAS * 4);
    MemZero(s->glyphs, sizeof(Glyph) * GLYPH_SLOTS);
    s->glyph_count = 0;
    /* the white spot plain shapes are drawn from */
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            u8 *p = s->pixels + ((usize)y * ATLAS + x) * 4;
            p[0] = p[1] = p[2] = p[3] = 255;
        }
    s->pen_x = 6;
    s->pen_y = 0;
    s->row_h = 6;
    s->dirty = b_true;
    s->dirty_y0 = 0;
    s->dirty_y1 = ATLAS;
}

internal void push_quad4(GfxSdl *s, f32 const *xy, f32 u0, f32 v0, f32 u1, f32 v1, Color const *c4) {
    f32 moved[8];
    if (s->gfx.project) {
        /* tilted: the corners where they are seen; nothing drawn that is all off one side */
        for (int i = 0; i < 4; i++) {
            moved[i * 2] = xy[i * 2];
            moved[i * 2 + 1] = xy[i * 2 + 1];
            s->gfx.project(s->gfx.project_user, &moved[i * 2], &moved[i * 2 + 1]);
        }
        xy = moved;
        b32 l = b_true, r = b_true, t = b_true, b = b_true;
        for (int i = 0; i < 4; i++) {
            if (xy[i * 2] >= 0)
                l = b_false;
            if (xy[i * 2] <= s->gfx.w)
                r = b_false;
            if (xy[i * 2 + 1] >= 0)
                t = b_false;
            if (xy[i * 2 + 1] <= s->gfx.h)
                b = b_false;
        }
        if (l || r || t || b)
            return;
    }
    if (s->vert_count + 4 > MAX_VERTS)
        flush(s);
    SDL_Vertex *v = &s->verts[s->vert_count];
    f32 uv[8] = { u0, v0, u1, v0, u1, v1, u0, v1 };
    for (int i = 0; i < 4; i++) {
        v[i].position.x = xy[i * 2];
        v[i].position.y = xy[i * 2 + 1];
        v[i].color = (SDL_FColor){ c4[i].r / 255.0f, c4[i].g / 255.0f, c4[i].b / 255.0f, c4[i].a / 255.0f };
        v[i].tex_coord.x = uv[i * 2];
        v[i].tex_coord.y = uv[i * 2 + 1];
    }
    int *ix = &s->indices[s->index_count];
    int b = s->vert_count;
    ix[0] = b;
    ix[1] = b + 1;
    ix[2] = b + 2;
    ix[3] = b;
    ix[4] = b + 2;
    ix[5] = b + 3;
    s->vert_count += 4;
    s->index_count += 6;
}

internal void push_quad(GfxSdl *s, f32 const *xy, f32 u0, f32 v0, f32 u1, f32 v1, Color c) {
    Color c4[4] = { c, c, c, c };
    push_quad4(s, xy, u0, v0, u1, v1, c4);
}

#define WHITE_UV (2.0f / ATLAS)

internal void sdl_rect(void *ctx, f32 x, f32 y, f32 w, f32 h, Color c) {
    GfxSdl *s = ctx;
    if (w <= 0 || h <= 0 || !c.a)
        return;
    if (!s->gfx.project && (x > s->gfx.w || y > s->gfx.h || x + w < 0 || y + h < 0))
        return;
    f32 q[8] = { x, y, x + w, y, x + w, y + h, x, y + h };
    push_quad(s, q, WHITE_UV, WHITE_UV, WHITE_UV, WHITE_UV, c);
}

internal void sdl_quad(void *ctx, f32 const *xy, Color c) {
    GfxSdl *s = ctx;
    if (!c.a)
        return;
    push_quad(s, xy, WHITE_UV, WHITE_UV, WHITE_UV, WHITE_UV, c);
}

internal void sdl_quad_shade(void *ctx, f32 const *xy, Color const *c4) {
    GfxSdl *s = ctx;
    if (!c4[0].a && !c4[1].a && !c4[2].a && !c4[3].a)
        return;
    push_quad4(s, xy, WHITE_UV, WHITE_UV, WHITE_UV, WHITE_UV, c4);
}

/* The four small triangles, as shapes: their corners in a square of 1 by 1 (x right, y down). False for any
 * other letter. p: six numbers, or 0 to ask only whether it is one */
internal b32 triangle_points(u32 cp, f32 *p) {
    static f32 const shapes[4][6] = {
        { 0.5f, 0.1f, 1.0f, 0.9f, 0.0f, 0.9f }, /* U+25B4, up */
        { 0.1f, 0.0f, 0.9f, 0.5f, 0.1f, 1.0f }, /* U+25B8, right */
        { 0.0f, 0.1f, 1.0f, 0.1f, 0.5f, 0.9f }, /* U+25BE, down */
        { 0.9f, 0.0f, 0.9f, 1.0f, 0.1f, 0.5f }, /* U+25C2, left */
    };
    int which = cp == 0x25b4 ? 0 : cp == 0x25b8 ? 1 : cp == 0x25be ? 2 : cp == 0x25c2 ? 3 : -1;
    if (which < 0)
        return b_false;
    if (p)
        MemCopy(p, shapes[which], sizeof(shapes[which]));
    return b_true;
}

/* that triangle into w by h bytes of coverage: each pixel by sixteen points in it */
internal void triangle_fill(u32 cp, u8 *out, int w, int h) {
    f32 p[6] = { 0 };
    triangle_points(cp, p);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int in = 0;
            for (int k = 0; k < 16; k++) {
                f32 px = ((f32)x + ((f32)(k % 4) + 0.5f) / 4) / (f32)w,
                    py = ((f32)y + ((f32)(k / 4) + 0.5f) / 4) / (f32)h;
                f32 a = (p[2] - p[0]) * (py - p[1]) - (p[3] - p[1]) * (px - p[0]);
                f32 b = (p[4] - p[2]) * (py - p[3]) - (p[5] - p[3]) * (px - p[2]);
                f32 c = (p[0] - p[4]) * (py - p[5]) - (p[1] - p[5]) * (px - p[4]);
                in += (a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0);
            }
            out[y * w + x] = (u8)(in * 255 / 16);
        }
    }
}

internal Glyph *glyph_get(GfxSdl *s, FontId font, u32 size, u32 cp) {
    u64 key = ((u64)(font + 1) << 56) | ((u64)size << 32) | cp;
    u32 mask = GLYPH_SLOTS - 1;
    u32 at = (u32)((key * 0x9e3779b97f4a7c15ull) >> 40) & mask;
    for (;; at = (at + 1) & mask) {
        if (s->glyphs[at].key == key)
            return &s->glyphs[at];
        if (!s->glyphs[at].key)
            break;
    }
    stbtt_fontinfo *f = &s->fonts[s->has_font[font] ? font : Font_Sans];
    int gi = stbtt_FindGlyphIndex(f, (int)cp);
    if (!gi && cp > 0x7f && !s->found && s->finder) {
        s->found = b_true;
        s->finder(&s->gfx);
    }
    for (u32 k = 0; !gi && cp > 0x7f && k < s->fallback_count; k++) {
        if (!s->fallback[k].tried) {
            s->fallback[k].tried = b_true;
            String8 data = OS_FileRead(s->arena, s->fallback[k].path);
            int off = data.size ? stbtt_GetFontOffsetForIndex(data.str, 0) : -1;
            s->fallback[k].ok = off >= 0 && stbtt_InitFont(&s->fallback[k].info, data.str, off);
        }
        if (!s->fallback[k].ok)
            continue;
        int fgi = stbtt_FindGlyphIndex(&s->fallback[k].info, (int)cp);
        if (fgi) {
            f = &s->fallback[k].info;
            gi = fgi;
        }
    }
    /* in neither this font nor a fallback: from another of lopan's own that has it. The monospace one has no
     * Hebrew, the sans one has: a name in code is then drawn as it is in its title, not as U+FFFD */
    for (u32 k = 0; !gi && cp > 0x7f && k < Font_Count; k++) {
        if (!s->has_font[k] || &s->fonts[k] == f)
            continue;
        int own = stbtt_FindGlyphIndex(&s->fonts[k], (int)cp);
        if (own) {
            f = &s->fonts[k];
            gi = own;
        }
    }
    /* the small triangles that fold and unfold (a panel's, a card's, a list's): where no font here has them
     * (Liberation alone) they are drawn as the shape they are, not as the empty box of a missing letter */
    b32 drawn = !gi && triangle_points(cp, 0);
    if (!gi && !drawn && cp != '?' && cp > 0x20)
        gi = stbtt_FindGlyphIndex(f, 0xfffd);
    f32 scale = stbtt_ScaleForMappingEmToPixels(f, (f32)size);
    int x0, y0, x1, y1, adv, lsb;
    if (drawn) {
        /* half an em wide and high, standing on the middle of a small letter; as wide a step as DejaVu's own */
        int side = Max((int)(size * 0.5f + 0.5f), 3);
        x0 = (int)(size * 0.06f + 0.5f);
        y0 = -(int)(size * 0.62f + 0.5f);
        x1 = x0 + side;
        y1 = y0 + side;
        adv = (int)(0.6f * (f32)size / scale);
    } else {
        stbtt_GetGlyphBitmapBox(f, gi, scale, scale, &x0, &y0, &x1, &y1);
        stbtt_GetGlyphHMetrics(f, gi, &adv, &lsb);
    }
    int w = x1 - x0, h = y1 - y0;
    if (w < 0)
        w = 0;
    if (h < 0)
        h = 0;
    if (w > 512 || h > 512) {
        w = h = 0;
    }
    if (s->pen_x + w + 1 > ATLAS) {
        s->pen_x = 0;
        s->pen_y += s->row_h + 1;
        s->row_h = 0;
    }
    if (s->pen_y + h + 1 > ATLAS || s->glyph_count > GLYPH_SLOTS / 2) {
        /* full: draw what refers to it, start over */
        flush(s);
        atlas_reset(s);
        return glyph_get(s, font, size, cp);
    }
    Glyph g = { 0 };
    g.key = key;
    g.x = (u16)s->pen_x;
    g.y = (u16)s->pen_y;
    g.w = (u16)w;
    g.h = (u16)h;
    g.ox = (i16)x0;
    g.oy = (i16)y0;
    g.advance = adv * scale;
    if (w && h) {
        static u8 tmp[512 * 512];
        if (drawn)
            triangle_fill(cp, tmp, w, h);
        else
            stbtt_MakeGlyphBitmap(f, tmp, w, h, w, scale, scale, gi);
        for (int y = 0; y < h; y++) {
            u8 *row = s->pixels + (((usize)s->pen_y + y) * ATLAS + s->pen_x) * 4;
            for (int x = 0; x < w; x++) {
                row[x * 4] = row[x * 4 + 1] = row[x * 4 + 2] = 255;
                row[x * 4 + 3] = tmp[y * w + x];
            }
        }
        if (!s->dirty) {
            s->dirty = b_true;
            s->dirty_y0 = s->pen_y;
            s->dirty_y1 = s->pen_y + h;
        } else {
            if (s->pen_y < s->dirty_y0)
                s->dirty_y0 = s->pen_y;
            if (s->pen_y + h > s->dirty_y1)
                s->dirty_y1 = s->pen_y + h;
        }
        s->pen_x += w + 1;
        if (h > s->row_h)
            s->row_h = h;
    }
    at = (u32)((key * 0x9e3779b97f4a7c15ull) >> 40) & mask;
    while (s->glyphs[at].key)
        at = (at + 1) & mask;
    s->glyphs[at] = g;
    s->glyph_count++;
    return &s->glyphs[at];
}

internal u32 utf8_next(String8 s, usize *at) {
    u8 c = s.str[*at];
    u32 n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
    if (!n || *at + n > s.size) {
        (*at)++;
        return 0xfffd;
    }
    u32 cp = n == 1 ? c : c & (0xff >> (n + 1));
    for (u32 i = 1; i < n; i++) {
        u8 d = s.str[*at + i];
        if ((d & 0xc0) != 0x80) {
            (*at)++;
            return 0xfffd;
        }
        cp = cp << 6 | (d & 0x3f);
    }
    *at += n;
    return cp;
}

internal u32 font_px(f32 size) {
    int px = (int)(size + 0.5f);
    return (u32)(px < 4 ? 4 : px > 200 ? 200 : px);
}

internal f32 sdl_text(void *ctx, FontId font, f32 size, f32 x, f32 y, String8 str, Color c, f32 advance) {
    GfxSdl *s = ctx;
    if (font == Font_MonoBold && !s->has_font[font]) { /* no bold cut: twice, a whole pixel apart, sharp as the other */
        sdl_text(ctx, Font_Mono, size, x + 1, y, str, c, advance);
        font = Font_Mono;
    }
    if (s->gfx.turned != s->smooth) {
        flush(s);
        s->smooth = s->gfx.turned;
        SDL_SetTextureScaleMode(s->texture, s->smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    }
    u32 px = font_px(size);
    f32 pen = x;
    f32 by = s->smooth ? y : floorf(y + 0.5f);
    u32 col = 0;
    for (usize at = 0; at < str.size;) {
        u32 cp = utf8_next(str, &at);
        if (cp == '\t') {
            if (advance > 0) {
                u32 to = (col / 4 + 1) * 4;
                pen += (to - col) * advance;
                col = to;
                continue;
            }
            cp = ' ';
        }
        Glyph *g = glyph_get(s, font, px, cp);
        u32 cells = advance > 0 ? CodepointCells(cp) : 1;
        if (g->w && c.a) {
            /* on a grid, a wide character in the middle of its two cells */
            f32 centre = cells > 1 ? (advance * cells - g->advance) / 2 : 0;
            f32 gx = (s->smooth ? pen + centre : floorf(pen + centre + 0.5f)) + g->ox, gy = by + g->oy;
            if (s->gfx.project || (gx < s->gfx.w && gx + g->w > 0 && gy < s->gfx.h && gy + g->h > 0)) {
                f32 q[8] = { gx, gy, gx + g->w, gy, gx + g->w, gy + g->h, gx, gy + g->h };
                push_quad(s, q, (f32)g->x / ATLAS, (f32)g->y / ATLAS, (f32)(g->x + g->w) / ATLAS,
                          (f32)(g->y + g->h) / ATLAS, c);
            }
        }
        /* on a grid, a wide character (CJK) takes two cells */
        pen += advance > 0 ? advance * cells : g->advance;
        col += cells;
    }
    return pen - x;
}

internal f32 sdl_text_width(void *ctx, FontId font, f32 size, String8 str) {
    GfxSdl *s = ctx;
    u32 px = font_px(size);
    f32 w = 0;
    for (usize at = 0; at < str.size;) {
        u32 cp = utf8_next(str, &at);
        w += glyph_get(s, font, px, cp == '\t' ? ' ' : cp)->advance;
    }
    return w;
}

internal f32 sdl_mono_advance(void *ctx) {
    return ((GfxSdl *)ctx)->mono_adv;
}

internal void sdl_clip(void *ctx, f32 x, f32 y, f32 w, f32 h) {
    GfxSdl *s = ctx;
    flush(s);
    if (s->gfx.project) {
        /* tilted: around what its corners become */
        f32 cx[4] = { x, x + w, x + w, x }, cy[4] = { y, y, y + h, y + h };
        f32 x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (int i = 0; i < 4; i++) {
            s->gfx.project(s->gfx.project_user, &cx[i], &cy[i]);
            x0 = Min(x0, cx[i]);
            y0 = Min(y0, cy[i]);
            x1 = Max(x1, cx[i]);
            y1 = Max(y1, cy[i]);
        }
        x = x0;
        y = y0;
        w = x1 - x0;
        h = y1 - y0;
    }
    SDL_Rect r = { (int)x, (int)y, (int)ceilf(w), (int)ceilf(h) };
    SDL_SetRenderClipRect(s->renderer, &r);
}

internal void sdl_unclip(void *ctx) {
    GfxSdl *s = ctx;
    flush(s);
    SDL_SetRenderClipRect(s->renderer, 0);
}

internal Kept *kept_find(GfxSdl *s, PictureNo no) {
    for (u32 k = 0; no && k < ArrayCount(s->kept); k++)
        if (s->kept[k].no == no)
            return &s->kept[k];
    return 0;
}

internal b32 sdl_has(void *ctx, PictureNo no) {
    return kept_find(ctx, no) != 0;
}

internal PictureNo sdl_hold(void *ctx, PictureNo instead, u32 w, u32 h) {
    GfxSdl *s = ctx;
    flush(s);
    Kept *to = kept_find(s, instead);
    if (!to) { /* the one that was not used for longest: another map's, that isn't seen any more */
        to = &s->kept[0];
        for (u32 k = 1; k < ArrayCount(s->kept); k++)
            if (s->kept[k].used < to->used)
                to = &s->kept[k];
    }
    to->no = 0;
    f32 tw = 0, th = 0;
    if (to->texture)
        SDL_GetTextureSize(to->texture, &tw, &th);
    if (!to->texture || w > tw ||
        h > th) { /* (one that was larger does for a smaller: a zoom makes a new one each time) */
        if (to->texture)
            SDL_DestroyTexture(to->texture);
        to->texture = SDL_CreateTexture(s->renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, (int)w, (int)h);
        if (!to->texture)
            return 0;
        /* what is blended onto nothing has its colour times its alpha */
        SDL_SetTextureBlendMode(to->texture, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
        SDL_SetTextureScaleMode(to->texture, SDL_SCALEMODE_LINEAR);
    }
    if (!SDL_SetRenderTarget(s->renderer, to->texture))
        return 0;
    SDL_SetRenderClipRect(s->renderer, 0);
    SDL_SetRenderDrawColor(s->renderer, 0, 0, 0, 0);
    SDL_RenderClear(s->renderer);
    *to = (Kept){ to->texture, w, h, ++s->kept_no, ++s->kept_turn };
    s->full_w = s->gfx.w;
    s->full_h = s->gfx.h;
    s->gfx.w = (f32)w;
    s->gfx.h = (f32)h;
    return to->no;
}

internal void sdl_held(void *ctx) {
    GfxSdl *s = ctx;
    flush(s);
    SDL_SetRenderTarget(s->renderer, 0);
    s->gfx.w = s->full_w;
    s->gfx.h = s->full_h;
}

internal void sdl_show(void *ctx, PictureNo no, f32 x, f32 y, f32 w, f32 h, f32 alpha) {
    GfxSdl *s = ctx;
    Kept *it = kept_find(s, no);
    if (!it)
        return;
    it->used = ++s->kept_turn;
    flush(s);
    SDL_FRect from = { 0, 0, (f32)it->w, (f32)it->h }, to = { x, y, w, h };
    SDL_SetTextureColorModFloat(it->texture, alpha, alpha, alpha);
    SDL_SetTextureAlphaModFloat(it->texture, alpha);
    SDL_RenderTexture(s->renderer, it->texture, &from, &to);
}

Gfx *GfxSdl_Make(SDL_Renderer *renderer, String8 const *font_paths) {
    Arena *arena = ArenaAlloc(GB(1));
    GfxSdl *s = PushStruct(arena, GfxSdl);
    s->arena = arena;
    s->renderer = renderer;
    s->pixels = (u8 *)ArenaPushNoZero(arena, (usize)ATLAS * ATLAS * 4);
    s->glyphs = PushArray(arena, Glyph, GLYPH_SLOTS);
    s->verts = PushArrayNoZero(arena, SDL_Vertex, MAX_VERTS);
    s->indices = PushArrayNoZero(arena, int, MAX_VERTS / 4 * 6);
    for (int i = 0; i < Font_Count; i++) {
        String8 data = font_paths[i].size ? OS_FileRead(arena, font_paths[i]) : Str8(0, 0);
        if (!data.size)
            continue;
        int off = stbtt_GetFontOffsetForIndex(data.str, 0);
        if (off >= 0 && stbtt_InitFont(&s->fonts[i], data.str, off))
            s->has_font[i] = b_true;
    }
    if (!s->has_font[Font_Sans]) {
        for (int i = 0; i < Font_Count; i++)
            if (s->has_font[i]) {
                s->fonts[Font_Sans] = s->fonts[i];
                s->has_font[Font_Sans] = b_true;
                break;
            }
    }
    if (!s->has_font[Font_Sans])
        return 0;
    {
        stbtt_fontinfo *f = &s->fonts[s->has_font[Font_Mono] ? Font_Mono : Font_Sans];
        int adv, lsb;
        stbtt_GetCodepointHMetrics(f, 'M', &adv, &lsb);
        s->mono_adv = adv * stbtt_ScaleForMappingEmToPixels(f, 1.0f);
        if (s->has_font[Font_MonoBold]) { /* of another width it would not stand in the columns: then it is none */
            f = &s->fonts[Font_MonoBold];
            stbtt_GetCodepointHMetrics(f, 'M', &adv, &lsb);
            f32 bold = adv * stbtt_ScaleForMappingEmToPixels(f, 1.0f);
            s->has_font[Font_MonoBold] = s->has_font[Font_Mono] && fabsf(bold - s->mono_adv) < 0.002f;
        }
    }
    s->texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, ATLAS, ATLAS);
    if (!s->texture)
        return 0;
    SDL_SetTextureBlendMode(s->texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(s->texture, SDL_SCALEMODE_NEAREST);
    atlas_reset(s);

    s->gfx.ctx = s;
    s->gfx.rect = sdl_rect;
    s->gfx.quad = sdl_quad;
    s->gfx.quad_shade = sdl_quad_shade;
    s->gfx.text = sdl_text;
    s->gfx.text_width = sdl_text_width;
    s->gfx.mono_advance = sdl_mono_advance;
    s->gfx.clip = sdl_clip;
    s->gfx.unclip = sdl_unclip;
    s->gfx.hold = sdl_hold;
    s->gfx.held = sdl_held;
    s->gfx.has = sdl_has;
    s->gfx.show = sdl_show;
    return &s->gfx;
}

void GfxSdl_Pane(Gfx *g, int x, int y, int w, int h) {
    GfxSdl *s = g->ctx;
    flush(s); /* what waits belongs where it was drawn */
    SDL_Rect pane = { x, y, w, h };
    SDL_SetRenderViewport(s->renderer, &pane);
    g->w = (f32)w;
    g->h = (f32)h;
}

void GfxSdl_WholeWindow(Gfx *g) {
    GfxSdl *s = g->ctx;
    int w = 0, h = 0;
    flush(s);
    SDL_SetRenderViewport(s->renderer, 0);
    SDL_GetCurrentRenderOutputSize(s->renderer, &w, &h);
    g->w = (f32)w;
    g->h = (f32)h;
}

void GfxSdl_Begin(Gfx *g, Color clear) {
    GfxSdl *s = g->ctx;
    GfxSdl_WholeWindow(g);
    SDL_SetRenderClipRect(s->renderer, 0);
    SDL_SetRenderDrawColor(s->renderer, clear.r, clear.g, clear.b, 255);
    SDL_RenderClear(s->renderer);
}

void GfxSdl_End(Gfx *g) {
    flush(g->ctx);
}

void GfxSdl_AddFallback(Gfx *g, String8 path) {
    GfxSdl *s = (GfxSdl *)g->ctx;
    if (!path.size || s->fallback_count == ArrayCount(s->fallback))
        return;
    for (u32 k = 0; k < s->fallback_count; k++)
        if (Str8Match(s->fallback[k].path, path))
            return;
    s->fallback[s->fallback_count++].path = Str8Copy(s->arena, path);
}

void GfxSdl_SetFallbackFinder(Gfx *g, void (*finder)(Gfx *g)) {
    ((GfxSdl *)g->ctx)->finder = finder;
}
