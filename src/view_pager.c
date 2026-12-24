/*
 * The pager: a node with more than its box shows (an attribute `pages`,
 * docs/remote.md) is read page by page in a window over the map, at screen
 * size whatever the zoom, that the reader drags by its title. Its pages are
 * asked of the source one at a time (VCmd_Page), and only the one shown is
 * kept.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

#define PAGER_W    640
#define PAGER_H    460
#define PAGER_HEAD 32
#define PAGER_CODE 12.5f /* the page's text, in UI units */

/* as wide as the page's longest line (and no less than PAGER_W), as tall as PAGER_H, inside the window */
internal void pager_size(View *v, f32 *w, f32 *h) {
    f32 adv = v->g->mono_advance(v->g->ctx) * U(v, PAGER_CODE);
    *w = Min(Max(U(v, PAGER_W), v->pager.widest * adv + U(v, 30)), v->W - U(v, 24));
    *h = Min(U(v, PAGER_H), v->H - U(v, 24));
}

/* how many pages a node has beyond what its text shows; 0: none */
internal u32 node_pages(View *v, u32 i) {
    if (!v->ix || i == NONE)
        return 0;
    return (u32)Str8ToU64(Idx_Attr(v->ix, i, Str8Lit("pages")), 10);
}

internal String8 pager_id(View *v) {
    return Str8(v->pager.id, v->pager.id_len);
}

/* page k asked for (the answer comes to View_SetPage); the one shown until then stays */
internal void pager_go(View *v, u32 k) {
    if (!v->pager.open || k < 1 || (v->pager.pages && k > v->pager.pages))
        return;
    v->pager.page = k;
    v->pager.waiting = b_true;
    v->pager.scroll = v->pager.across = 0;
    command(v, VCmd_Page, pager_id(v), k, Str8(0, 0));
}

internal void pager_close(View *v) {
    v->pager.open = v->pager.waiting = v->pager.dragging = b_false;
    if (v->pager.arena)
        ArenaRelease(v->pager.arena);
    v->pager.arena = 0;
    v->pager.text = Str8(0, 0);
    v->pager.paints = 0;
    v->pager.paint_count = v->pager.lines = 0;
    v->pager.links = 0;
    v->pager.link_count = 0;
}

/* The pager as a magnifier, pointed at another node, where it is: its
 * pages from the first, or, with none, its own text when that is here.
 * Neither: what it showed stays. */
internal void pager_aim(View *v, u32 at) {
    String8 id = N(v, at)->id;
    if (id.size > sizeof(v->pager.id))
        return;
    u32 pages = node_pages(v, at);
    FileText *ft = 0;
    if (!pages && v->file_of[at] == at)
        ft = file_text(v, at);
    if (!pages && !(ft && ft->text.size))
        return;
    MemCopy(v->pager.id, id.str, id.size);
    v->pager.id_len = (u32)id.size;
    v->pager.pages = pages;
    if (pages) {
        v->pager.page = 0;
        pager_go(v, 1);
        return;
    }
    /* its own text, as it is in its box: the one page there is */
    v->pager.page = 0;
    v->pager.scroll = v->pager.across = 0;
    v->pager.waiting = b_false;
    View_SetPage(v, id, 0, ft->text, ft->paints, ft->paint_count, 0, 0);
}

/* a link on the page clicked: to the node it leads to, on the map, and the pager with it */
internal void pager_follow(View *v, u32 k) {
    if (k >= v->pager.link_count)
        return;
    u32 at = Idx_Find(v->ix, v->pager.links[k].dst);
    if (at == NONE) {
        View_Toast(v, TR("not on the map now"), v->now);
        return;
    }
    go_to(v, at, b_true);
    pager_aim(v, at);
}

internal void pager_open(View *v, u32 i) {
    u32 pages = node_pages(v, i);
    String8 id = N(v, i)->id;
    if (!pages || id.size > sizeof(v->pager.id))
        return;
    pager_close(v);
    v->pager.open = b_true;
    MemCopy(v->pager.id, id.str, id.size);
    v->pager.id_len = (u32)id.size;
    v->pager.pages = pages;
    /* right of the middle, where the map's own panels are not */
    f32 w, h;
    pager_size(v, &w, &h);
    v->pager.x = Max(U(v, 12), v->W * 0.55f - w / 2);
    v->pager.y = Max(U(v, 12), (v->H - h) / 2);
    pager_go(v, 1);
}

void View_SetPage(View *v, String8 id, u32 k, String8 text, Paint *paints, u32 paint_count, PageLink *links,
                  u32 link_count) {
    if (!v->pager.open || k != v->pager.page || !Str8Match(id, pager_id(v)))
        return; /* closed, or another page asked for since */
    Arena *next = ArenaAlloc(GB(1));
    v->pager.text = Str8Copy(next, text);
    v->pager.paints = PushArray(next, Paint, paint_count + 1);
    if (paint_count)
        MemCopy(v->pager.paints, paints, sizeof(Paint) * paint_count);
    v->pager.paint_count = paint_count;
    v->pager.links = PushArray(next, PageLink, link_count + 1);
    for (u32 k2 = 0; k2 < link_count; k2++) {
        v->pager.links[k2] = links[k2];
        v->pager.links[k2].dst = Str8Copy(next, links[k2].dst);
    }
    v->pager.link_count = link_count;
    if (v->pager.arena)
        ArenaRelease(v->pager.arena);
    v->pager.arena = next;
    v->pager.lines = 1;
    v->pager.widest = 0;
    for (String8 rest = text; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        v->pager.widest = Max(v->pager.widest, (u32)line.size);
        v->pager.lines += rest.size > 0;
    }
    v->pager.waiting = b_false;
}

void View_Unfold(View *v) {
    if (v->sel != NONE)
        pager_open(v, v->sel);
}

void View_PageGo(View *v, String8 how) {
    if (Str8Match(how, Str8Lit("close")))
        pager_close(v);
    else if (Str8Match(how, Str8Lit("next")))
        pager_go(v, v->pager.page + 1);
    else if (Str8Match(how, Str8Lit("prev")))
        pager_go(v, v->pager.page - 1);
    else
        pager_go(v, (u32)Str8ToU64(how, 10));
}

/* the wheel over the pager reads down its page, or with Shift across it
 * (a line wider than the window); true if it was over it */
internal b32 pager_wheel(View *v, f32 x, f32 y, f32 dy, b32 across) {
    if (!v->pager.open)
        return b_false;
    f32 w, h;
    pager_size(v, &w, &h);
    if (x < v->pager.x || y < v->pager.y || x >= v->pager.x + w || y >= v->pager.y + h)
        return b_false;
    if (across)
        v->pager.across = Max(0.0f, v->pager.across - dy * 6); /* columns */
    else
        v->pager.scroll = Max(0.0f, v->pager.scroll - dy * 3); /* lines */
    return b_true;
}

/* in the selection's panel, on its first line: the way into its pages */
internal void draw_unfold(View *v, u32 i, f32 right, f32 baseline) {
    u32 pages = node_pages(v, i);
    if (!pages)
        return;
    Gfx *g = v->g;
    char buf[48];
    int n = snprintf(buf, sizeof(buf), pages == 1 ? TRF("Unfold %u page") : TRF("Unfold %u pages"), pages);
    f32 fs = U(v, 12), tw = g->text_width(g->ctx, Font_Sans, fs, Str8(buf, n)), pad = U(v, 8), h = U(v, 20);
    f32 x = right - tw - pad * 2, y = baseline - h * 0.72f;
    b32 over = mouse_in(v, x, y, tw + pad * 2, h);
    Gfx_Round(g, x, y, tw + pad * 2, h, h / 2, over ? v->pal.hover : v->pal.panel);
    Gfx_Frame(g, x, y, tw + pad * 2, h, 1, v->pal.panel_line);
    g->text(g->ctx, Font_Sans, fs, x + pad, baseline, Str8(buf, n), v->pal.link, 0);
    hot_add(v, x, y, tw + pad * 2, h, Hot_Unfold, i);
}

/* one line of the page, its colours on it (paints are by line and column, from 1) */
internal void pager_line(View *v, String8 line, u32 li, f32 x, f32 base, f32 fs, f32 adv, u32 *at) {
    Gfx *g = v->g;
    g->text(g->ctx, Font_Mono, fs, x, base, line, v->pal.code, adv);
    while (*at < v->pager.paint_count && v->pager.paints[*at].line < li)
        (*at)++;
    for (u32 q = *at; q < v->pager.paint_count && v->pager.paints[q].line == li; q++) {
        Paint *p = &v->pager.paints[q];
        usize c0 = p->col ? (usize)p->col - 1 : 0;
        if (c0 >= line.size)
            continue;
        String8 piece = Str8Substr(line, c0, Min(c0 + p->len, line.size));
        f32 px = x + c0 * adv;
        /* over the plain text: the piece again, in its colour, on the page's background */
        g->rect(g->ctx, px, base - fs, piece.size * adv, fs * 1.3f, v->pal.panel);
        g->text(g->ctx, Font_Mono, fs, px, base, piece, v->pal.paint[p->cls < ArrayCount(v->pal.paint) ? p->cls : 0],
                adv);
    }
    /* its links: in the link colour, underlined, a click away */
    for (u32 k = 0; k < v->pager.link_count; k++) {
        PageLink *l = &v->pager.links[k];
        if (l->line != li || l->col == 0 || l->col - 1 >= line.size)
            continue;
        usize c0 = l->col - 1;
        String8 piece = Str8Substr(line, c0, Min(c0 + l->len, line.size));
        f32 px = x + c0 * adv, pw = piece.size * adv;
        b32 over = mouse_in(v, px, base - fs, pw, fs * 1.3f);
        g->rect(g->ctx, px, base - fs, pw, fs * 1.3f, over ? v->pal.hover : v->pal.panel);
        g->text(g->ctx, Font_Mono, fs, px, base, piece, v->pal.link, adv);
        g->rect(g->ctx, px, base + fs * 0.15f, pw, 1, v->pal.link);
        hot_add(v, px, base - fs, pw, fs * 1.3f, Hot_PagerLink, k);
    }
}

internal void draw_pager(View *v) {
    if (!v->pager.open)
        return;
    Gfx *g = v->g;
    /* the node it reads: its page count may have changed with the index */
    u32 at_node = Idx_Find(v->ix, pager_id(v));
    if (at_node != NONE && node_pages(v, at_node))
        v->pager.pages = node_pages(v, at_node);
    f32 w, h, head = U(v, PAGER_HEAD);
    pager_size(v, &w, &h);
    /* dragged anywhere, but its title stays in the window */
    v->pager.x = Clamp(U(v, 40) - w, v->pager.x, v->W - U(v, 40));
    v->pager.y = Clamp(0, v->pager.y, v->H - head);
    f32 x = v->pager.x, y = v->pager.y;
    Gfx_Round(g, x + 2, y + 4, w, h, U(v, 9), Rgba(0x000000, v->dark ? 0.35f : 0.14f));
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, 10), v->pal.panel_line);
    Gfx_Round(g, x, y, w, h, U(v, 9), v->pal.panel);
    hot_add(v, x, y, w, h, Hot_PagerBody, 0);

    /* the title: what it reads, which page, the way to the others */
    f32 fs = U(v, 13), bw = U(v, 26), right = x + w - U(v, 8);
    g->rect(g->ctx, x + U(v, 1), y + head, w - U(v, 2), 1, v->pal.panel_line);
    f32 cx = right - bw; /* close */
    if (mouse_in(v, cx, y + U(v, 3), bw, head - U(v, 6)))
        Gfx_Round(g, cx, y + U(v, 3), bw, head - U(v, 6), U(v, 6), v->pal.hover);
    g->text(g->ctx, Font_Sans, U(v, 15), cx + U(v, 8), y + head * 0.7f, Str8Lit("\xc3\x97"), v->pal.dim, 0);
    hot_add(v, cx, y, bw, head, Hot_PagerClose, 0);
    char pos[64];
    int pn = v->pager.pages ? snprintf(pos, sizeof(pos), TRF("page %u of %u"), v->pager.page, v->pager.pages)
                            : snprintf(pos, sizeof(pos), "%s", TRF("its text"));
    f32 pw = g->text_width(g->ctx, Font_Sans, U(v, 12), Str8(pos, pn));
    f32 nx = cx - U(v, 6) - bw, tx = nx - U(v, 6) - pw, px = tx - U(v, 6) - bw;
    b32 can_prev = v->pager.page > 1, can_next = v->pager.page < v->pager.pages;
    for (u32 k = 0; k < 2; k++) {
        f32 bx = k ? nx : px;
        b32 can = k ? can_next : can_prev;
        if (can && mouse_in(v, bx, y + U(v, 3), bw, head - U(v, 6)))
            Gfx_Round(g, bx, y + U(v, 3), bw, head - U(v, 6), U(v, 6), v->pal.hover);
        g->text(g->ctx, Font_Bold, U(v, 15), bx + U(v, 8), y + head * 0.7f,
                k ? Str8Lit("\xe2\x80\xba") : Str8Lit("\xe2\x80\xb9"), can ? v->pal.ink : v->pal.panel_line, 0);
        if (can)
            hot_add(v, bx, y, bw, head, k ? Hot_PagerNext : Hot_PagerPrev, 0);
    }
    g->text(g->ctx, Font_Sans, U(v, 12), tx, y + head * 0.66f, Str8(pos, pn), v->pal.dim, 0);
    u8 nb[300];
    String8 name;
    String8 full = at_node != NONE ? display_name(v, at_node) : pager_id(v);
    text_fit(v, Font_Bold, fs, full, px - x - U(v, 20), &name, nb, sizeof(nb));
    g->text(g->ctx, Font_Bold, fs, x + U(v, 12), y + head * 0.66f, name, v->pal.ink, 0);
    hot_add(v, x, y, px - x - U(v, 4), head, Hot_PagerTitle, 0); /* the title bar: held to drag */

    /* the page */
    f32 top = y + head + U(v, 8), bottom = y + h - U(v, 8), left = x + U(v, 14);
    if (v->pager.waiting && !v->pager.text.size) {
        g->text(g->ctx, Font_Sans, fs, left, top + fs, TR("reading\xe2\x80\xa6"), v->pal.dim, 0);
        return;
    }
    f32 cs = U(v, PAGER_CODE), lh = cs * 1.35f, adv = g->mono_advance(g->ctx) * cs;
    u32 fit = (u32)Max(1.0f, (bottom - top) / lh);
    f32 most = v->pager.lines > fit ? (f32)(v->pager.lines - fit) : 0;
    v->pager.scroll = Clamp(0, v->pager.scroll, most);
    f32 cols = (w - U(v, 28)) / adv; /* what fits across; the rest by Shift and the wheel */
    v->pager.across = Clamp(0, v->pager.across, Max(0.0f, v->pager.widest - cols));
    left -= (f32)(u32)v->pager.across * adv;
    u32 first = (u32)v->pager.scroll;
    g->clip(g->ctx, x, top - U(v, 4), w, bottom - top + U(v, 8));
    String8 rest = v->pager.text;
    u32 li = 0, at = 0;
    while (rest.size || li == 0) {
        String8 line = Str8Eat(&rest, '\n');
        li++;
        if (li - 1 < first)
            continue;
        f32 base = top + (li - first) * lh - lh * 0.25f;
        if (base > bottom + lh)
            break;
        pager_line(v, line, li, left, base, cs, adv, &at);
        if (!rest.size)
            break;
    }
    g->unclip(g->ctx);
    if (v->pager.waiting) /* the next page is coming: the one shown stays meanwhile */
        g->text(g->ctx, Font_Sans, U(v, 11), x + w - U(v, 80), y + h - U(v, 10), TR("reading\xe2\x80\xa6"), v->pal.dim,
                0);
}
