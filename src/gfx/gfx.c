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

void Gfx_Line(Gfx *g, f32 x0, f32 y0, f32 x1, f32 y1, f32 t, Color c) {
    f32 dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-4f) return;
    f32 nx = -dy / len * t * 0.5f, ny = dx / len * t * 0.5f;
    f32 q[8] = { x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny };
    g->quad(g->ctx, q, c);
}

void Gfx_Curve(Gfx *g, f32 x0, f32 y0, f32 cx, f32 cy, f32 x1, f32 y1, f32 t, Color c) {
    enum { N = 28 };
    f32 lx[N + 1], ly[N + 1], rx[N + 1], ry[N + 1];
    for (int i = 0; i <= N; i++) {
        f32 u = (f32)i / N, v = 1 - u;
        f32 px = v * v * x0 + 2 * v * u * cx + u * u * x1;
        f32 py = v * v * y0 + 2 * v * u * cy + u * u * y1;
        f32 tx = 2 * v * (cx - x0) + 2 * u * (x1 - cx);
        f32 ty = 2 * v * (cy - y0) + 2 * u * (y1 - cy);
        f32 len = sqrtf(tx * tx + ty * ty);
        if (len < 1e-4f) { tx = x1 - x0; ty = y1 - y0; len = sqrtf(tx * tx + ty * ty); if (len < 1e-4f) return; }
        f32 nx = -ty / len * t * 0.5f, ny = tx / len * t * 0.5f;
        lx[i] = px + nx; ly[i] = py + ny; rx[i] = px - nx; ry[i] = py - ny;
    }
    for (int i = 0; i < N; i++) {
        f32 q[8] = { lx[i], ly[i], lx[i+1], ly[i+1], rx[i+1], ry[i+1], rx[i], ry[i] };
        g->quad(g->ctx, q, c);
    }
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
