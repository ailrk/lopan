#include "gfx.h"

#include <math.h>

internal void polyline(Gfx *g, f32 const *p, int n, f32 t, f32 dash, Color c);

void Gfx_Frame(Gfx *g, f32 x, f32 y, f32 w, f32 h, f32 t, Color c) {
    if (w <= 0 || h <= 0)
        return;
    if (g->project && t * 2 < w && t * 2 < h) {
        /* tilted: a stroke around its middle line, as wide on the screen as asked */
        f32 a = x + t / 2, b = y + t / 2, r = x + w - t / 2, d = y + h - t / 2;
        f32 p[12] = { (a + r) / 2, b, r, b, r, d, a, d, a, b, (a + r) / 2, b };
        polyline(g, p, 5, t, 0, c);
        return;
    }
    if (t * 2 >= w || t * 2 >= h) {
        g->rect(g->ctx, x, y, w, h, c);
        return;
    }
    g->rect(g->ctx, x, y, w, t, c);
    g->rect(g->ctx, x, y + h - t, w, t, c);
    g->rect(g->ctx, x, y + t, t, h - 2 * t, c);
    g->rect(g->ctx, x + w - t, y + t, t, h - 2 * t, c);
}

/* one straight piece of a stroke (below): its core, `in` each side of the
 * middle, then a fade out to `out` */
internal void stroke_piece(Gfx *g, f32 ax, f32 ay, f32 bx, f32 by, f32 amx, f32 amy, f32 bmx, f32 bmy, f32 in, f32 out,
                           f32 t, Color c) {
    if (in > 0) {
        f32 q[8] = { ax + amx * in, ay + amy * in, bx + bmx * in, by + bmy * in,
                     bx - bmx * in, by - bmy * in, ax - amx * in, ay - amy * in };
        g->quad(g->ctx, q, c);
    }
    if (!g->quad_shade)
        return;
    Color clear = c;
    clear.a = 0;
    for (int side = -1; side <= 1; side += 2) {
        f32 i0 = side * Max(in, 0), o = side * out;
        f32 q[8] = { ax + amx * i0, ay + amy * i0, bx + bmx * i0, by + bmy * i0,
                     bx + bmx * o,  by + bmy * o,  ax + amx * o,  ay + amy * o };
        Color cs[4] = { c, c, clear, clear };
        if (in < 0)
            cs[0].a = cs[1].a = (u8)(c.a * (t * 0.5f + 0.5f)); /* under a pixel at the middle too */
        g->quad_shade(g->ctx, q, cs);
    }
}

/* The part of a line from a to b that is in the window, or nearly (`pad`
 * beyond its edges), as shares of its length: *from to *to. False if none is */
internal b32 in_window(Gfx const *g, f32 ax, f32 ay, f32 bx, f32 by, f32 pad, f64 *from, f64 *to) {
    f64 dx = (f64)bx - ax, dy = (f64)by - ay;
    f64 const step[4] = { -dx, dx, -dy, dy };
    f64 const room[4] = { (f64)ax + pad, (f64)g->w + pad - ax, (f64)ay + pad, (f64)g->h + pad - ay };
    f64 u0 = 0, u1 = 1;
    for (int side = 0; side < 4; side++) {
        if (step[side] == 0) {
            if (room[side] < 0)
                return b_false; /* along that side, and beyond it */
            continue;
        }
        f64 u = room[side] / step[side];
        if (step[side] < 0)
            u0 = Max(u0, u);
        else
            u1 = Min(u1, u);
    }
    *from = u0;
    *to = u1;
    return u0 < u1;
}

/* A stroke along points p[0..n] with unit normals m[0..n], `t` wide.
 * Its edges are a pixel of fade, so a line looks as wide as it is wherever
 * it falls on the pixels (without, a line a pixel or two wide comes out
 * one pixel here and two there, and thin ones break up). Thinner than a
 * pixel: a pixel, as faint as it is thin. dash > 0: in dashes that long. */
internal void stroke(Gfx *g, f32 const *p, f32 const *m, int n, f32 t, f32 dash, Color c) {
    if (t < 1) {
        c.a = (u8)(c.a * Max(t, 0));
        t = 1;
    }
    if (!c.a)
        return;
    f32 in = t * 0.5f - 0.5f, out = t * 0.5f + 0.5f;
    if (!g->quad_shade)
        in = out = t * 0.5f;
    f64 along = 0; /* how far along the whole stroke, so that the dashes go on from one piece to the next */
    for (int i = 0; i < n; i++) {
        f32 ax = p[i * 2], ay = p[i * 2 + 1], bx = p[i * 2 + 2], by = p[i * 2 + 3];
        f32 amx = m[i * 2], amy = m[i * 2 + 1], bmx = m[i * 2 + 2], bmy = m[i * 2 + 3];
        f32 seg = sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
        if (dash <= 0) {
            stroke_piece(g, ax, ay, bx, by, amx, amy, bmx, bmy, in, out, t, c);
            continue;
        }
        /* Cut where the dashes begin and end, in the window only: with
         * everything a function reaches shown, close enough to read, there are
         * thousands of lines, each half a million pixels long. */
        f64 from, to;
        if (seg > 1e-4f && in_window(g, ax, ay, bx, by, t + 2, &from, &to)) {
            f64 at = from * seg, end = to * seg;
            while (at < end) {
                f64 phase = fmod(along + at, dash * 2.0);
                b32 on = phase < dash;
                f64 left = (on ? dash : dash * 2.0) - phase;
                f64 next = Min(end, at + Max(left, 1e-3));
                if (on) {
                    f32 u = (f32)(at / seg), w = (f32)(next / seg);
                    f32 x0 = ax + (bx - ax) * u, y0 = ay + (by - ay) * u, x1 = ax + (bx - ax) * w,
                        y1 = ay + (by - ay) * w;
                    f32 m0x = amx + (bmx - amx) * u, m0y = amy + (bmy - amy) * u, m1x = amx + (bmx - amx) * w,
                        m1y = amy + (bmy - amy) * w;
                    stroke_piece(g, x0, y0, x1, y1, m0x, m0y, m1x, m1y, in, out, t, c);
                }
                at = next;
            }
        }
        along += seg;
    }
}

/* a stroke through points. Tilted (Gfx.project), the points are moved
 * first and the stroke drawn where they land, so it is as wide on the
 * screen as asked, near or far, and its edges stay soft: moving the
 * stroke's corners instead would squeeze it, thinner the further back */
internal void polyline(Gfx *g, f32 const *p, int n, f32 t, f32 dash, Color c) {
    enum {
        MAX = 64
    };
    if (n < 1)
        return;
    if (n > MAX)
        n = MAX;
    f32 q[(MAX + 1) * 2], m[(MAX + 1) * 2];
    void (*project)(void *, f32 *, f32 *) = g->project;
    for (int i = 0; i <= n; i++) {
        q[i * 2] = p[i * 2];
        q[i * 2 + 1] = p[i * 2 + 1];
        if (project)
            project(g->project_user, &q[i * 2], &q[i * 2 + 1]);
    }
    for (int i = 0; i <= n; i++) {
        int a = i > 0 ? i - 1 : 0, b = i < n ? i + 1 : n;
        f32 dx = q[b * 2] - q[a * 2], dy = q[b * 2 + 1] - q[a * 2 + 1], len = sqrtf(dx * dx + dy * dy);
        if (len < 1e-4f) {
            m[i * 2] = 0;
            m[i * 2 + 1] = 1;
            continue;
        }
        m[i * 2] = -dy / len;
        m[i * 2 + 1] = dx / len;
    }
    g->project = 0;
    stroke(g, q, m, n, t, dash, c);
    g->project = project;
}

void Gfx_Polyline(Gfx *g, f32 const *p, int n, f32 t, f32 dash, Color c) {
    polyline(g, p, n, t, dash, c);
}

void Gfx_Line(Gfx *g, f32 x0, f32 y0, f32 x1, f32 y1, f32 t, Color c) {
    f32 p[4] = { x0, y0, x1, y1 };
    if ((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0) < 1e-8f)
        return;
    polyline(g, p, 1, t, 0, c);
}

internal void curve(Gfx *g, f32 x0, f32 y0, f32 cx, f32 cy, f32 x1, f32 y1, f32 t, f32 dash, Color c) {
    enum {
        N = 28
    };
    f32 p[(N + 1) * 2];
    for (int i = 0; i <= N; i++) {
        f32 u = (f32)i / N, v = 1 - u;
        p[i * 2] = v * v * x0 + 2 * v * u * cx + u * u * x1;
        p[i * 2 + 1] = v * v * y0 + 2 * v * u * cy + u * u * y1;
    }
    if ((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0) < 1e-8f && (cx - x0) * (cx - x0) + (cy - y0) * (cy - y0) < 1e-8f)
        return;
    polyline(g, p, N, t, dash, c);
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
        f32 q[8] = {
            x, y, x + cosf(u) * r, y + sinf(u) * r, x + cosf(m) * r, y + sinf(m) * r, x + cosf(v) * r, y + sinf(v) * r
        };
        g->quad(g->ctx, q, c);
    }
}

void Gfx_Disc(Gfx *g, f32 x, f32 y, f32 r, Color c) {
    fan(g, x, y, r, 0, 6.2831853f, r < 6 ? 12 : 24, c);
}

/* a quarter of a disc, for a corner of a rounded box: from the point (ax, ay) round to (bx, by), which are
 * given and not reckoned from the angle, so that they are the very numbers the box's straight parts end at */
internal void corner(Gfx *g, f32 x, f32 y, f32 r, f32 a0, f32 ax, f32 ay, f32 bx, f32 by, Color c) {
    enum {
        Steps = 6
    };
    f32 const quarter = 3.14159265f / 2;
    f32 px = ax, py = ay;
    for (int i = 0; i < Steps; i++) {
        f32 m = a0 + quarter * ((f32)i + 0.5f) / Steps, v = a0 + quarter * (f32)(i + 1) / Steps;
        f32 nx = i + 1 == Steps ? bx : x + cosf(v) * r, ny = i + 1 == Steps ? by : y + sinf(v) * r;
        f32 q[8] = { x, y, px, py, x + cosf(m) * r, y + sinf(m) * r, nx, ny };
        g->quad(g->ctx, q, c);
        px = nx;
        py = ny;
    }
}

/* A rounded box is put together from three bands and four corners. Where two of them meet they must have
 * the very same edge: (x + r) + (w - 2r) and x + w - r are not the same number in floats, and a pixel whose
 * centre lies between the two is drawn by neither (a light line down a message) or by both (a dark one, in a
 * colour that lets through). So each edge is reckoned once, here, and every part is given it */
void Gfx_Round(Gfx *g, f32 x, f32 y, f32 w, f32 h, f32 r, Color c) {
    if (r * 2 > w)
        r = w / 2;
    if (r * 2 > h)
        r = h / 2;
    if (r < 1) {
        g->rect(g->ctx, x, y, w, h, c);
        return;
    }
    f32 x0 = x, x1 = x + r, x2 = x + w - r, x3 = x + w;
    f32 y0 = y, y1 = y + r, y2 = y + h - r, y3 = y + h;
    if (x2 < x1)
        x2 = x1; /* as wide as its two ends: they meet in one line */
    if (y2 < y1)
        y2 = y1;
    f32 top[8] = { x1, y0, x2, y0, x2, y1, x1, y1 };
    f32 middle[8] = { x0, y1, x3, y1, x3, y2, x0, y2 };
    f32 bottom[8] = { x1, y2, x2, y2, x2, y3, x1, y3 };
    if (x2 > x1) {
        g->quad(g->ctx, top, c);
        g->quad(g->ctx, bottom, c);
    }
    if (y2 > y1)
        g->quad(g->ctx, middle, c);
    f32 const pi = 3.14159265f;
    corner(g, x1, y1, r, pi, x0, y1, x1, y0, c);
    corner(g, x2, y1, r, pi * 1.5f, x2, y0, x3, y1, c);
    corner(g, x2, y2, r, 0, x3, y2, x2, y3, c);
    corner(g, x1, y2, r, pi * 0.5f, x1, y3, x0, y2, c);
}
