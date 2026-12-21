#include "gfx.h"

#include <math.h>

void Gfx_Frame(Gfx *g, f32 x, f32 y, f32 w, f32 h, f32 t, Color c) {
    if (w <= 0 || h <= 0) return;
    if (t * 2 >= w || t * 2 >= h) { g->rect(g->ctx, x, y, w, h, c); return; }
    g->rect(g->ctx, x, y, w, t, c);
    g->rect(g->ctx, x, y + h - t, w, t, c);
    g->rect(g->ctx, x, y + t, t, h - 2 * t, c);
    g->rect(g->ctx, x + w - t, y + t, t, h - 2 * t, c);
}

/* A stroke along points p[0..n] with unit normals m[0..n], `t` wide.
 * Its edges are a pixel of fade, so a line looks as wide as it is wherever
 * it falls on the pixels (without, a line a pixel or two wide comes out
 * one pixel here and two there, and thin ones break up). Thinner than a
 * pixel: a pixel, as faint as it is thin. dash > 0: in dashes that long. */
internal void stroke_piece(Gfx *g, f32 ax, f32 ay, f32 bx, f32 by, f32 amx, f32 amy, f32 bmx, f32 bmy, f32 in, f32 out, f32 t, Color c) {
    if (in > 0) {
        f32 q[8] = { ax + amx * in, ay + amy * in, bx + bmx * in, by + bmy * in, bx - bmx * in, by - bmy * in, ax - amx * in, ay - amy * in };
        g->quad(g->ctx, q, c);
    }
    if (!g->quad_shade) return;
    Color clear = c; clear.a = 0;
    for (int side = -1; side <= 1; side += 2) {
        f32 i0 = side * Max(in, 0), o = side * out;
        f32 q[8] = { ax + amx * i0, ay + amy * i0, bx + bmx * i0, by + bmy * i0, bx + bmx * o, by + bmy * o, ax + amx * o, ay + amy * o };
        Color cs[4] = { c, c, clear, clear };
        if (in < 0) cs[0].a = cs[1].a = (u8)(c.a * (t * 0.5f + 0.5f));      /* under a pixel at the middle too */
        g->quad_shade(g->ctx, q, cs);
    }
}

/* A stroke along points p[0..n] with unit normals m[0..n], `t` wide.
 * Its edges are a pixel of fade, so a line looks as wide as it is wherever
 * it falls on the pixels (without, a line a pixel or two wide comes out
 * one pixel here and two there, and thin ones break up). Thinner than a
 * pixel: a pixel, as faint as it is thin. dash > 0: in dashes that long. */
internal void stroke(Gfx *g, f32 const *p, f32 const *m, int n, f32 t, f32 dash, Color c) {
    if (t < 1) { c.a = (u8)(c.a * Max(t, 0)); t = 1; }
    if (!c.a) return;
    f32 in = t * 0.5f - 0.5f, out = t * 0.5f + 0.5f;
    if (!g->quad_shade) in = out = t * 0.5f;
    f32 along = 0;
    for (int i = 0; i < n; i++) {
        f32 ax = p[i*2], ay = p[i*2+1], bx = p[i*2+2], by = p[i*2+3];
        f32 amx = m[i*2], amy = m[i*2+1], bmx = m[i*2+2], bmy = m[i*2+3];
        f32 seg = sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
        if (dash <= 0) { stroke_piece(g, ax, ay, bx, by, amx, amy, bmx, bmy, in, out, t, c); continue; }
        /* cut where the dashes begin and end */
        f32 u = 0;
        while (u < 1 && seg > 1e-4f) {
            f32 at = along + u * seg, phase = fmodf(at, dash * 2);
            b32 on = phase < dash;
            f32 next = Min(1, u + ((on ? dash : dash * 2) - phase) / seg);
            if (next <= u) next = Min(1, u + 1e-3f);
            if (on) {
                f32 x0 = ax + (bx - ax) * u, y0 = ay + (by - ay) * u, x1 = ax + (bx - ax) * next, y1 = ay + (by - ay) * next;
                f32 m0x = amx + (bmx - amx) * u, m0y = amy + (bmy - amy) * u, m1x = amx + (bmx - amx) * next, m1y = amy + (bmy - amy) * next;
                stroke_piece(g, x0, y0, x1, y1, m0x, m0y, m1x, m1y, in, out, t, c);
            }
            u = next;
        }
        along += seg;
    }
}

void Gfx_Polyline(Gfx *g, f32 const *p, int n, f32 t, f32 dash, Color c) {
    enum { MAX = 64 };
    if (n < 1) return;
    if (n > MAX) n = MAX;
    f32 m[(MAX + 1) * 2];
    for (int i = 0; i <= n; i++) {
        int a = i > 0 ? i - 1 : 0, b = i < n ? i + 1 : n;
        f32 dx = p[b*2] - p[a*2], dy = p[b*2+1] - p[a*2+1], len = sqrtf(dx * dx + dy * dy);
        if (len < 1e-4f) { m[i*2] = 0; m[i*2+1] = 1; continue; }
        m[i*2] = -dy / len; m[i*2+1] = dx / len;
    }
    stroke(g, p, m, n, t, dash, c);
}

void Gfx_Line(Gfx *g, f32 x0, f32 y0, f32 x1, f32 y1, f32 t, Color c) {
    f32 dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-4f) return;
    f32 p[4] = { x0, y0, x1, y1 }, nx = -dy / len, ny = dx / len, m[4] = { nx, ny, nx, ny };
    stroke(g, p, m, 1, t, 0, c);
}

internal void curve(Gfx *g, f32 x0, f32 y0, f32 cx, f32 cy, f32 x1, f32 y1, f32 t, f32 dash, Color c) {
    enum { N = 28 };
    f32 p[(N + 1) * 2], m[(N + 1) * 2];
    for (int i = 0; i <= N; i++) {
        f32 u = (f32)i / N, v = 1 - u;
        p[i*2]   = v * v * x0 + 2 * v * u * cx + u * u * x1;
        p[i*2+1] = v * v * y0 + 2 * v * u * cy + u * u * y1;
        f32 tx = 2 * v * (cx - x0) + 2 * u * (x1 - cx);
        f32 ty = 2 * v * (cy - y0) + 2 * u * (y1 - cy);
        f32 len = sqrtf(tx * tx + ty * ty);
        if (len < 1e-4f) { tx = x1 - x0; ty = y1 - y0; len = sqrtf(tx * tx + ty * ty); if (len < 1e-4f) return; }
        m[i*2] = -ty / len; m[i*2+1] = tx / len;
    }
    stroke(g, p, m, N, t, dash, c);
}

void Gfx_Curve(Gfx *g, f32 x0, f32 y0, f32 cx, f32 cy, f32 x1, f32 y1, f32 t, Color c) {
    curve(g, x0, y0, cx, cy, x1, y1, t, 0, c);
}

void Gfx_CurveDashed(Gfx *g, f32 x0, f32 y0, f32 cx, f32 cy, f32 x1, f32 y1, f32 t, f32 dash, Color c) {
    curve(g, x0, y0, cx, cy, x1, y1, t, dash, c);
}

internal void fan(Gfx *g, f32 x, f32 y, f32 r, f32 a0, f32 a1, int steps, Color c) {
    for (int i = 0; i < steps; i++) {
        f32 u = a0 + (a1 - a0) * (f32)i / steps, v = a0 + (a1 - a0) * (f32)(i + 1) / steps;
        f32 m = (u + v) / 2;
        f32 q[8] = { x, y, x + cosf(u) * r, y + sinf(u) * r, x + cosf(m) * r, y + sinf(m) * r, x + cosf(v) * r, y + sinf(v) * r };
        g->quad(g->ctx, q, c);
    }
}

void Gfx_Disc(Gfx *g, f32 x, f32 y, f32 r, Color c) {
    fan(g, x, y, r, 0, 6.2831853f, r < 6 ? 12 : 24, c);
}

void Gfx_Round(Gfx *g, f32 x, f32 y, f32 w, f32 h, f32 r, Color c) {
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r < 1) { g->rect(g->ctx, x, y, w, h, c); return; }
    g->rect(g->ctx, x + r, y, w - 2 * r, r, c);
    g->rect(g->ctx, x, y + r, w, h - 2 * r, c);
    g->rect(g->ctx, x + r, y + h - r, w - 2 * r, r, c);
    f32 const pi = 3.14159265f;
    fan(g, x + r,     y + r,     r, pi,        pi * 1.5f, 6, c);
    fan(g, x + w - r, y + r,     r, pi * 1.5f, pi * 2,    6, c);
    fan(g, x + w - r, y + h - r, r, 0,         pi * 0.5f, 6, c);
    fan(g, x + r,     y + h - r, r, pi * 0.5f, pi,        6, c);
}
