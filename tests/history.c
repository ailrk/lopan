/*
 * The way back ([ and ], src/view_history.c). Part of tests/unit.c.
 *
 * A reader does this and that at random on a map that changes all the time,
 * and what is in the window is noted at each step. Then [ all the way back
 * has to show it all again in reverse, and ] forward again, and twice the
 * same.
 */

#define WAY_BOXES 24
#define WAY_LINES 90

static u64 way_rng;
static u32 way_dice(u32 n) {
    way_rng ^= way_rng << 13;
    way_rng ^= way_rng >> 7;
    way_rng ^= way_rng << 17;
    return (u32)((way_rng >> 11) % n);
}

static void way_quad(void *ctx, f32 const *q, Color c) {
    Unused(ctx), Unused(q), Unused(c);
}
static void way_rect(void *ctx, f32 x, f32 y, f32 w, f32 h, Color c) {
    Unused(ctx), Unused(x), Unused(y), Unused(w), Unused(h), Unused(c);
}
static f32 way_width(void *ctx, FontId font, f32 size, String8 s) {
    Unused(ctx), Unused(font);
    return (f32)s.size * size * 0.6f;
}
static f32 way_text(void *ctx, FontId font, f32 size, f32 x, f32 y, String8 s, Color c, f32 advance) {
    Unused(x), Unused(y), Unused(c), Unused(advance);
    return way_width(ctx, font, size, s);
}
static void way_clip(void *ctx, f32 x, f32 y, f32 w, f32 h) {
    Unused(ctx), Unused(x), Unused(y), Unused(w), Unused(h);
}
static void way_unclip(void *ctx) {
    Unused(ctx);
}

/* Four folders of six boxes. Each index lays them out anew, and has them as other nodes: `gone` (a bit for each box)
 * are not on it. Boxes 5, 11, ... have nothing to read, the others two tabs, one with a panel in parts */
static b32 way_fine; /* the finer of two grains: every other box is only on the coarser map */
static Index *way_index(u32 gone) {
    if (way_fine)
        gone |= 0xaaaaaa;
    Index *ix = Idx_Make();
    char id[40], in[40];
    Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), Str8Lit("p"), Str8(0, 0), 0, 0);
    for (u32 k = 0; k < WAY_BOXES; k++) {
        snprintf(in, sizeof(in), "d%u", k / 6);
        if (k % 6 == 0)
            Idx_AddNode(ix, Str8C(in), Str8Lit("."), Str8Lit("dir"), Str8C(in), Str8(0, 0), 0, 0);
        if (gone >> k & 1)
            continue;
        snprintf(id, sizeof(id), "d%u/b%u", k / 6, k);
        Idx_AddNode(ix, Str8C(id), Str8C(in), Str8Lit("file"), Str8C(id), Str8(0, 0), 1, 9);
        if (k % 6 != 5)
            Idx_AddAttr(ix, Str8C(id), Str8Lit("tabs"), Str8Lit("rows\t4\t\tpanel parts\nlog\t3\t\tend"));
    }
    Idx_Link(ix);
    f64 size = 60 + way_dice(100), air = 5 + way_dice(20), wide = 6 * (size + air) + air;
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        u32 d = 0, b = 0;
        int depth = sscanf((char *)Str8CStr(ix->arena, n->id), "d%u/b%u", &d, &b);
        n->w = n->h = size;
        if (depth < 1) {
            n->x = n->y = 0;
            n->w = wide + 2 * air;
            n->h = 4 * (size + 3 * air) + air;
        } else {
            n->x = air;
            n->y = air + d * (size + 3 * air);
            n->w = wide;
            n->h = size + 2 * air;
        }
        if (depth == 2) {
            n->x += air + (b % 6) * (size + air);
            n->y += air;
            n->w = n->h = size;
        }
    }
    return ix;
}

/* The app's part when the map is cut at another grain: on the same connection, or the project opened again */
static void way_cut(View *v, Arena *arena, b32 fine) {
    String8 chosen = Str8Copy(arena, View_CutFor(v).size ? View_CutFor(v) : View_Selection(v));
    way_fine = fine;
    if (way_dice(2)) {
        v->proj = (Project *)v; /* (another than the next: it is only compared) */
        View_SamePlace(v, b_true);
    } else {
        View_CutAnew(v);
    }
    View_SetIndex(v, 0, way_index(0), v->now);
    View_SetGrain(v, fine ? Str8Lit("block") : Str8Lit("def"));
    View_GrainCame(v, chosen);
}

/* what the editor asks for, answered. Every line has a cell, whose key says where it is */
static void way_serve(View *v, Arena *arena) {
    while (View_PeekCommand(v) != VCmd_None) {
        ViewCmd c = View_NextCommand(v);
        if (c.kind == VCmd_Grain)
            way_cut(v, arena, Str8Match(c.text, Str8Lit("block")));
        if (c.kind != VCmd_Page && c.kind != VCmd_Panel)
            continue;
        u32 heads = c.kind == VCmd_Panel ? 3 : 0;
        String8 of =
            Str8F(arena, "%.*s %.*s %u %.*s", Str8Expand(c.path), Str8Expand(c.text), c.line, Str8Expand(c.key));
        PageAsk ask = { .id = Str8Copy(arena, c.path),
                        .tab = Str8Copy(arena, c.text),
                        .k = c.line,
                        .panel = c.kind == VCmd_Panel,
                        .key = Str8Copy(arena, c.key),
                        .nth = c.nth };
        PageAnswer page = { .spans = PushArray(arena, TextSpan, WAY_LINES) };
        String8List lines = { 0 };
        for (u32 l = 1; l <= WAY_LINES; l++) {
            b32 head = heads && l % (WAY_LINES / heads) == 1;
            String8 line = head ? Str8F(arena, "part %u", l) : Str8F(arena, "line %u", l);
            Str8ListPush(arena, &lines, line);
            TextSpan *sp = &page.spans[page.span_count++];
            sp->line = l;
            sp->col = 1;
            sp->len = (u32)line.size;
            sp->has_class = head;
            sp->cls = Paint_Heading;
            if (!head)
                sp->key = Str8F(arena, "%.*s %u", Str8Expand(of), l);
        }
        page.text = Str8ListJoin(arena, &lines, Str8Lit("\n"));
        View_SetPage(v, &ask, &page);
    }
}

/* frames, till all has come and nothing moves */
static void way_settle(View *v, Gfx *g, f64 *now) {
    ArenaTemp t = ScratchGet(0, 0);
    for (u32 k = 0; k < 8; k++) {
        *now += 0.5;
        View_Draw(v, g, *now);
        View_PanelTick(v, *now);
        way_serve(v, t.arena);
    }
    *now += 0.5;
    View_Draw(v, g, *now);
    ScratchRelease(t);
}

/* What is in the window, in words. The view is said by where the selected box is in it (the whole map, if none is
 * selected), in hundredths of its size: on a map laid out anew (`moved`) only if it is a view of that box */
static b32 way_moved;
static String8 way_said(View *v, Arena *arena) {
    Editor *e = &v->editor;
    EditorPanel *p = &e->panel;
    Box64 b = v->box[v->sel.at != NONE ? v->sel.at : v->ix->root];
    f64 w = b.w * v->s, x = (v->W / 2 - (b.x * v->s + v->ox)) / w, y = (v->H / 2 - (b.y * v->s + v->oy)) / w;
    b32 of_it = v->sel.at != NONE && x >= 0 && x <= 1 && y >= 0 && y <= 1 && w >= v->H / 4;
    if (way_moved && (!of_it || v->sel.at == v->ix->root)) /* (the outermost has other proportions on each map) */
        w = x = y = 0;
    String8 s = Str8F(arena, "%s%.*s | %.0f wide, at %.0f,%.0f | editor %d", way_fine ? "fine " : "",
                      Str8Expand(v->sel_id), w / 5 + 0.21, 100 * x + 0.21, 100 * y + 0.21, e->open);
    if (!e->open)
        return s;
    if (e->nothing)
        return Str8Cat2(arena, s, Str8Lit(" nothing to read"));
    s = Str8F(arena, "%.*s %.*s %.*s %u, at %u from %.0f", Str8Expand(s), Str8Expand(editor_id(v)),
              Str8Expand(editor_tab(v)), e->pager.k, e->text.cur.line, e->text.scroll);
    if (!e->tab.panel || !p->text.shown)
        return s;
    u32 part = part_shown(p);
    return Str8F(arena, "%.*s | panel %d %.*s %u, at %u from %.0f", Str8Expand(s), p->focused,
                 Str8Expand(Str8(p->key, p->key_len)), part, p->text.cur.line, p->text.scroll);
}

/* The place where the reader is, noted. Of a map laid out anew under a view they didn't move, that is still the view */
static Camera way_camera;
static String8 way_note(View *v, Arena *arena, String8 was) {
    String8 is = way_said(v, arena), box = Str8Eat(&is, '|');
    Camera now = camera_goal(v);
    b32 stood = way_moved && camera_same(way_camera, now) && Str8Match(box, Str8Eat(&was, '|'));
    way_camera = now;
    if (!stood)
        return way_said(v, arena);
    String8 view = Str8Eat(&was, '|');
    Str8Eat(&is, '|');
    return Str8F(arena, "%.*s|%.*s|%.*s", Str8Expand(box), Str8Expand(view), Str8Expand(is));
}

/* does it show what it did? A view that wasn't one of the box alone may have become one on another map */
static b32 way_same(String8 is, String8 was) {
    String8 whole = Str8Eat(&was, '|');
    if (!Str8Match(Str8Eat(&is, '|'), whole))
        return b_false;
    b32 bare = Str8Match(whole, Str8Lit(" ")) || Str8Match(whole, Str8Lit("fine  "));
    if (way_moved && bare)
        return b_true; /* (what the editor read last may be on the map no more) */
    String8 none = Str8Lit(" 0 wide, at 0,0 ");
    if (way_moved && Str8HasPrefix(was, none)) {
        Str8Eat(&is, '|');
        Str8Eat(&was, '|');
    }
    return Str8Match(is, was);
}

static u32 way_box(View *v) {
    for (;;) {
        char id[40];
        u32 k = way_dice(WAY_BOXES);
        snprintf(id, sizeof(id), "d%u/b%u", k / 6, k);
        /* (the outermost box is one as any other) */
        u32 at = way_dice(12) ? Idx_Find(v->ix, Str8C(id)) : v->ix->root;
        if (at != NONE && at != v->sel.at)
            return at;
    }
}

/* something that belongs to the place: a page, a row, the panel, the view by hand */
static void way_linger(View *v) {
    Editor *e = &v->editor;
    v->editor.focused = e->open;
    switch (way_dice(9)) {
    case 0:
        View_PanBy(v, (f32)way_dice(90) - 45, (f32)way_dice(90) - 45);
        break;
    case 1:
        View_Zoom(v, way_dice(2) ? 1.2 : 1 / 1.2);
        break;
    case 2:
        if (v->sel.at != NONE)
            editor_toggle(v);
        break;
    case 3:
        if (e->open && !e->nothing)
            tab_step(v, 1);
        break;
    case 4:
        if (e->open && !e->nothing)
            pager_turn(v, way_dice(2) ? 1 : -1, b_false);
        break;
    case 5:
        if (e->open && !e->nothing && part_shown(&e->panel) != NONE)
            part_step(v, 1);
        break;
    case 6:
        if (e->open && !e->nothing && e->panel.text.shown) {
            panel_enter(v);
            for (u32 n = way_dice(12); n; n--)
                editor_key(v, VKey_Down, 0);
        }
        break;
    default:
        if (e->open && !e->nothing && !e->panel.focused)
            for (u32 n = way_dice(70); n; n--)
                editor_key(v, VKey_Down, 0);
    }
}

static Gfx const way_gfx = { .w = 1300,
                             .h = 860,
                             .rect = way_rect,
                             .quad = way_quad,
                             .text = way_text,
                             .text_width = way_width,
                             .mono_advance = one_wide,
                             .clip = way_clip,
                             .unclip = way_unclip };

static void way_random(u64 seed, u32 steps, b32 changes) {
    Gfx g = { .w = 1300,
              .h = 860,
              .rect = way_rect,
              .quad = way_quad,
              .text = way_text,
              .text_width = way_width,
              .mono_advance = one_wide,
              .clip = way_clip,
              .unclip = way_unclip };
    way_moved = changes;
    way_fine = b_false;
    way_rng = seed * 0x9e3779b97f4a7c15ull + 1;
    f64 now = 1;
    Arena *arena = ArenaAlloc(MB(64));
    View *v = View_Make();
    View_SetIndex(v, 0, way_index(0), now);
    View_SetGrain(v, Str8Lit("def"));
    way_settle(v, &g, &now);
    String8 *was = PushArray(arena, String8, steps + 2);
    u32 count = 0;
    was[count++] = way_said(v, arena);
    b32 none = b_false;
    for (u32 n = 0; n < steps; n++) {
        for (u32 k = way_dice(4); k; k--) {
            if (!none)
                way_linger(v);
            way_settle(v, &g, &now);
        }
        if (changes && way_dice(3) == 0) { /* the map changes by itself: no step, and nothing of the place is another */
            if (!none)
                was[count - 1] = way_note(v, arena, was[count - 1]);
            View_SetIndex(v, 0, way_index(0), now);
            way_settle(v, &g, &now);
        }
        if (!none)
            was[count - 1] = way_note(v, arena, was[count - 1]);
        u32 what = way_dice(10);
        if (what == 0 && v->sel.at != NONE) { /* nothing selected is no place */
            map_escape(v);
            none = b_true;
        } else if (what == 1) { /* the whole map: a step, if it isn't in sight already */
            Camera at = camera_goal(v);
            show_all(v);
            if (!camera_same(at, camera_goal(v))) {
                count++;
                none = b_false;
            }
        } else if (what == 2 && changes) { /* another grain, on a map of another layout as well */
            way_cut(v, arena, !way_fine);
            count++;
            none = b_false;
        } else {
            u32 to = way_box(v);
            String8 same = Str8F(arena, "%s%.*s ", way_fine ? "fine " : "", Str8Expand(N(v, to)->id));
            b32 again = none && Str8HasPrefix(was[count - 1], same);
            go_to(v, to, b_true);
            count += !again;
            none = b_false;
        }
        way_settle(v, &g, &now);
        if (!none)
            was[count - 1] = way_note(v, arena, Str8(0, 0));
    }
    /* as many as are kept, the oldest gone */
    u32 first = count > MAX_HISTORY ? count - MAX_HISTORY : 0;
    CHECK(v->hist.count == count - first);
    if (changes) {
        View_SetIndex(v, 0, way_index(0), now);
        way_settle(v, &g, &now);
        if (!none)
            was[count - 1] = way_note(v, arena, was[count - 1]);
    }
    u32 wrong = 0;
    for (u32 round = 0; round < 2; round++) {
        for (u32 k = none && !round ? count : count - 1; k-- > first;) {
            history_go(v, -1);
            way_settle(v, &g, &now);
            String8 is = way_said(v, arena);
            if (!way_same(is, was[k]) && !wrong++)
                fprintf(stderr, "seed %llu, back to %u of %u\n  was %.*s\n  is  %.*s\n", (unsigned long long)seed, k,
                        count, Str8Expand(was[k]), Str8Expand(is));
            if (changes) { /* and the map goes on changing: that holds nobody where they are */
                View_SetIndex(v, 0, way_index(0), now);
                way_settle(v, &g, &now);
            }
        }
        String8 end = way_said(v, arena);
        history_go(v, -1); /* there is no more, and that is said */
        CHECK(Str8Match(Str8(v->toast, v->toast_len), Str8Lit("nothing further back")));
        way_settle(v, &g, &now);
        CHECK(Str8Match(way_said(v, arena), end));
        for (u32 k = first + 1; k < count; k++) {
            history_go(v, 1);
            way_settle(v, &g, &now);
            String8 is = way_said(v, arena);
            if (!way_same(is, was[k]) && !wrong++)
                fprintf(stderr, "seed %llu, on to %u of %u\n  was %.*s\n  is  %.*s\n", (unsigned long long)seed, k,
                        count, Str8Expand(was[k]), Str8Expand(is));
            if (changes) { /* and the map goes on changing: that holds nobody where they are */
                View_SetIndex(v, 0, way_index(0), now);
                way_settle(v, &g, &now);
            }
        }
        history_go(v, 1);
        CHECK(Str8Match(Str8(v->toast, v->toast_len), Str8Lit("nothing further on")));
    }
    CHECK(wrong == 0);
    ArenaRelease(arena);
}

#define WAY_BIT(k) (1u << (k))

static u32 way_find(View *v, char const *id) {
    return Idx_Find(v->ix, Str8C(id));
}

static b32 way_told(View *v, char const *words) {
    return Str8FindSubstr(Str8(v->toast, v->toast_len), Str8C(words)) != STR8_NOT_FOUND;
}

#define CHECK_WAY(was)                                                                                                 \
    do {                                                                                                               \
        String8 is = way_said(v, t.arena);                                                                             \
        CHECK(way_same(is, was));                                                                                      \
        if (!way_same(is, was))                                                                                        \
            fprintf(stderr, "  was %.*s\n  is  %.*s\n", Str8Expand(was), Str8Expand(is));                              \
    } while (0)

/* A box of the way that is not on the map. Its source may be able to bring it (`asks`), and does so late, or never. The
 * reader comes from b1 (its page 2, row 7) to b8 to b13, and b1 goes */
static void way_gone(Project *p, b32 asks) {
    Gfx g = way_gfx;
    way_rng = 77;
    way_moved = b_true;
    f64 now = 1;
    ArenaTemp t = ScratchGet(0, 0);
    View *v = View_Make();
    Project *of = asks ? p : 0;
    View_SetIndex(v, of, way_index(0), now);
    way_settle(v, &g, &now);
    go_to(v, way_find(v, "d0/b1"), b_true);
    editor_toggle(v);
    way_settle(v, &g, &now);
    v->editor.focused = b_true;
    pager_turn(v, 1, b_false);
    way_settle(v, &g, &now);
    for (u32 k = 0; k < 6; k++)
        editor_key(v, VKey_Down, 0);
    way_settle(v, &g, &now);
    String8 b1 = way_said(v, t.arena);
    CHECK(Str8FindSubstr(b1, Str8Lit("rows 2, at 7")) != STR8_NOT_FOUND);
    go_to(v, way_find(v, "d1/b8"), b_true);
    way_settle(v, &g, &now);
    String8 b8 = way_said(v, t.arena);
    go_to(v, way_find(v, "d2/b13"), b_true);
    way_settle(v, &g, &now);
    String8 b13 = way_said(v, t.arena);
    View_SetIndex(v, of, way_index(WAY_BIT(1)), now);
    way_settle(v, &g, &now);
    history_go(v, -1);
    way_settle(v, &g, &now);
    CHECK_WAY(b8);
    history_go(v, -1);
    if (!asks) { /* what it was in, and that is said; on from there the way is as it was */
        CHECK_STR(v->sel_id, "d0");
        CHECK(way_told(v, "d0/b1 is not on the map now"));
        way_settle(v, &g, &now);
        history_go(v, -1);
        CHECK(v->sel.at == NONE);
        history_go(v, 1);
        CHECK_STR(v->sel_id, "d0");
        history_go(v, 1);
        way_settle(v, &g, &now);
        CHECK_WAY(b8);
        history_go(v, -1);
        /* it is there again: with its page and its row */
        View_SetIndex(v, of, way_index(0), now);
        history_go(v, 1);
        history_go(v, -1);
        way_settle(v, &g, &now);
        CHECK_WAY(b1);
        ScratchRelease(t);
        return;
    }
    for (u32 how = 0; how < 4; how++) {
        /* asked for, and meanwhile the reader is where they were */
        CHECK_STR(View_AskedFor(v), "d0/b1");
        CHECK_STR(v->sel_id, "d1/b8");
        View_SetIndex(v, of, way_index(WAY_BIT(1)), now);
        way_settle(v, &g, &now);
        CHECK_STR(v->sel_id, "d1/b8");
        if (how == 0) { /* it comes. The box that is left may go with the same index: it is kept */
            View_SetIndex(v, of, way_index(WAY_BIT(8)), now);
            way_settle(v, &g, &now);
            CHECK_WAY(b1);
            history_go(v, 1);
            CHECK_STR(View_AskedFor(v), "d1/b8");
            View_SetIndex(v, of, way_index(WAY_BIT(1)), now);
            way_settle(v, &g, &now);
            CHECK_WAY(b8);
        } else if (how == 1) { /* the reader goes on before it does: it moves nobody */
            history_go(v, 1);
            way_settle(v, &g, &now);
            CHECK_WAY(b8); /* ([ undone) */
            CHECK(!View_AskedFor(v).size);
            history_go(v, 1);
            way_settle(v, &g, &now);
            CHECK_WAY(b13);
            View_SetIndex(v, of, way_index(0), now);
            way_settle(v, &g, &now);
            CHECK_STR(v->sel_id, "d2/b13");
            View_SetIndex(v, of, way_index(WAY_BIT(1)), now);
            history_go(v, -1);
            way_settle(v, &g, &now);
            CHECK_WAY(b8);
        } else if (how == 2) { /* back once more without waiting */
            history_go(v, -1);
            CHECK(v->sel.at == NONE && !View_AskedFor(v).size);
            way_settle(v, &g, &now);
            history_go(v, 1);
            View_SetIndex(v, of, way_index(0), now);
            way_settle(v, &g, &now);
            CHECK_WAY(b1);
            history_go(v, 1);
            View_SetIndex(v, of, way_index(WAY_BIT(1)), now);
            way_settle(v, &g, &now);
        } else { /* it never comes */
            for (u32 k = 0; k < SEEK_LOOKS; k++)
                View_Looked(v, now);
            CHECK_STR(v->sel_id, "d0");
            CHECK(way_told(v, "d0/b1 is not on the map now"));
            history_go(v, 1);
            way_settle(v, &g, &now);
            CHECK_WAY(b8);
        }
        history_go(v, -1);
    }
    ScratchRelease(t);
}

/* A link in the panel to a box that is not on the map yet: the source is asked, and brings it a few indexes later,
 * without the box the reader came from. One step, and [ leads to where the link was */
static void way_link(Project *p) {
    Gfx g = way_gfx;
    way_rng = 78;
    way_moved = b_true;
    f64 now = 1;
    ArenaTemp t = ScratchGet(0, 0);
    for (u32 round = 0; round < 3; round++) {
        View *v = View_Make();
        View_SetIndex(v, p, way_index(WAY_BIT(20)), now);
        way_settle(v, &g, &now);
        go_to(v, way_find(v, "d0/b2"), b_true);
        editor_toggle(v);
        way_settle(v, &g, &now);
        v->editor.focused = b_true;
        for (u32 k = 0; k < 40; k++)
            editor_key(v, VKey_Down, 0);
        way_settle(v, &g, &now);
        panel_enter(v);
        part_step(v, 1);
        way_settle(v, &g, &now);
        String8 was = way_said(v, t.arena);
        CHECK(v->hist.count == 2);
        editor_seek(v, &(PageLink){ .dst = Str8Lit("d3/b20") });
        for (u32 k = 0; k < round; k++) {
            View_SetIndex(v, p, way_index(WAY_BIT(20) | (round == 2 ? WAY_BIT(2) : 0)), now);
            way_settle(v, &g, &now);
        }
        View_SetIndex(v, p, way_index(WAY_BIT(2)), now);
        way_settle(v, &g, &now);
        CHECK_STR(v->sel_id, "d3/b20");
        CHECK(v->hist.count == 3 && v->hist.at == 2);
        String8 there = way_said(v, t.arena);
        for (u32 again = 0; again < 2; again++) {
            history_go(v, -1);
            View_SetIndex(v, p, way_index(WAY_BIT(20)), now);
            way_settle(v, &g, &now);
            CHECK_WAY(was);
            history_go(v, 1);
            View_SetIndex(v, p, way_index(WAY_BIT(2)), now);
            way_settle(v, &g, &now);
            CHECK_WAY(there);
        }
        /* pressed faster than anything comes */
        View_SetIndex(v, p, way_index(0), now);
        way_settle(v, &g, &now);
        for (u32 k = 0; k < 5; k++)
            history_go(v, k % 2 ? 1 : -1);
        way_settle(v, &g, &now);
        CHECK_WAY(was);
    }
    ScratchRelease(t);
}

/* Follow mode goes from change to change: [ leads to where the reader was before the first */
static void test_way_follow(void) {
    Gfx g = way_gfx;
    way_rng = 79;
    way_moved = b_true;
    f64 now = 1;
    ArenaTemp t = ScratchGet(0, 0);
    View *v = View_Make();
    View_SetIndex(v, 0, way_index(WAY_BIT(3) | WAY_BIT(9) | WAY_BIT(15)), now);
    way_settle(v, &g, &now);
    go_to(v, way_find(v, "d3/b19"), b_true);
    way_settle(v, &g, &now);
    String8 was = way_said(v, t.arena);
    v->look.follow = b_true;
    View_SetIndex(v, 0, way_index(WAY_BIT(9) | WAY_BIT(15)), now);
    way_settle(v, &g, &now);
    CHECK_STR(v->sel_id, "d0/b3");
    View_SetIndex(v, 0, way_index(WAY_BIT(15)), now);
    way_settle(v, &g, &now);
    View_SetIndex(v, 0, way_index(0), now);
    way_settle(v, &g, &now);
    CHECK_STR(v->sel_id, "d2/b15");
    CHECK(v->hist.count == 3);
    history_go(v, -1);
    way_settle(v, &g, &now);
    CHECK_WAY(was);
    history_go(v, 1);
    CHECK_STR(v->sel_id, "d2/b15");
    ScratchRelease(t);
}

/* A box that a changing map takes away each time it is shown again: the first [ leads to it, the next one on, and never
 * twice to the same. If the reader let it go, it is where they were */
static void test_way_taken(void) {
    Gfx g = way_gfx;
    way_rng = 80;
    way_moved = b_true;
    f64 now = 1;
    char const *boxes[] = { "d0/b1", "d1/b8", "d2/b13" };
    u32 taken = WAY_BIT(1) | WAY_BIT(8) | WAY_BIT(13);
    View *v = View_Make();
    View_SetIndex(v, 0, way_index(0), now);
    for (u32 k = 0; k < 3; k++) {
        go_to(v, way_find(v, boxes[k]), b_true);
        way_settle(v, &g, &now);
    }
    for (u32 k = 3; k--;) {
        View_SetIndex(v, 0, way_index(taken), now);
        CHECK(v->sel.at == NONE);
        View_SetIndex(v, 0, way_index(0), now);
        way_settle(v, &g, &now);
        history_go(v, -1);
        CHECK_STR(v->sel_id, boxes[k]);
        way_settle(v, &g, &now);
        if (k == 2)
            continue;
        map_escape(v);
        CHECK(v->sel.at == NONE);
        history_go(v, -1);
        CHECK_STR(v->sel_id, boxes[k]);
    }
    View_SetIndex(v, 0, way_index(taken), now);
    View_SetIndex(v, 0, way_index(0), now);
    history_go(v, 1);
    CHECK_STR(v->sel_id, boxes[1]);
    way_settle(v, &g, &now);
}

static void test_way_asked(Arena *arena) {
    char tmpl[] = "/tmp/lopan-unit-XXXXXX", cmd[64];
    char *dir = mkdtemp(tmpl);
    CHECK(dir != 0);
    Project *p = dir ? open_made_up(arena, dir, "brings", "\tflags=find", Str8Lit("n\t.\t\tdir\th\t0\t0\tx\n")) : 0;
    CHECK(p != 0);
    way_gone(0, b_false);
    if (!p)
        return;
    CHECK(Proj_Source(p) & Source_Finds);
    way_gone(p, b_true);
    way_link(p);
    Proj_Close(p);
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    CHECK(system(cmd) == 0);
}

static void test_way_back(void) {
    test_way_follow();
    test_way_taken();
    for (u64 seed = 1; seed <= 60; seed++)
        way_random(seed, seed % 8 ? 25 : 90, seed % 2);
}
