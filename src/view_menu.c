/*
 * The menu of a right click.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- the menu of a right click ---- */

enum {
    Act_None,
    Act_CopyPos,
    Act_CopyId,
    Act_CopyCode,
    Act_CopyName,
    Act_CopyWhat,
    Act_ShowIn,
    Act_Offer,
    Act_LinkForget,
    Act_Edit,
    Act_GoTo,
    Act_GoOut,
    Act_GoOutMore, /* the list of those further out */
    Act_Reach,
    Act_Way,
    Act_Rename,
    Act_NewFile,
    Act_Remove,
    Act_Move,
    Act_LinkEnd,
    Act_Whole,
    Act_Search,
    Act_Settings,
    Act_Export,
    Act_Afresh,
    Act_Help,
    Act_Grain,
    Act_Rescan,
    Act_History,
    Act_Pin,
    Act_PinNote,
    Act_Pins,
    Act_Close
};

internal void menu_add(View *v, u8 act, char const *fmt, ...) {
    if (v->menu_count == ArrayCount(v->menu))
        return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf((char *)v->menu[v->menu_count].label, sizeof(v->menu[0].label), TrC(fmt), ap);
    va_end(ap);
    v->menu[v->menu_count].label_len = (u32)Min(n, (int)sizeof(v->menu[0].label) - 1);
    v->menu[v->menu_count].act = act;
    v->menu[v->menu_count].rule = b_false;
    v->menu_count++;
}
internal void menu_rule(View *v) {
    if (v->menu_count)
        v->menu[v->menu_count - 1].rule = b_true;
}

/* What the source says a node can be copied as (`a NODE copy:WHAT VALUE`, docs/remote.md): a row for each, at the
 * most six. A node's id and name are the map's; a path, an address or a command that other programs take is the
 * source's to know. True if one of them is its name, which then stands for the one on the map */
enum {
    COPY_ROWS = 6
};

/* one line, and nothing in it that a terminal would take for more than letters: what is copied gets pasted into one,
 * and a source may be another machine. A value that has more is not offered, rather than a part of it */
internal b32 one_plain_line(String8 s) {
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        if (c < 0x20 || c == 0x7f || (c == 0xc2 && i + 1 < s.size && s.str[i + 1] < 0xa0)) /* C0, DEL, C1 */
            return b_false;
    }
    return b_true;
}

internal b32 menu_add_copies(View *v, u32 at) {
    Index *ix = v->ix;
    String8 lead = Str8Lit("copy:");
    b32 name = b_false;
    u32 lo = 0, hi = ix->attr_count; /* sorted by node: the first of this one */
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        if (ix->attrs[mid].node < at)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (u32 rows = 0; lo < ix->attr_count && ix->attrs[lo].node == at && rows < COPY_ROWS; lo++) {
        Attr *a = &ix->attrs[lo];
        if (!Str8HasPrefix(a->key, lead) || !a->value.size || !one_plain_line(a->value) || !one_plain_line(a->key))
            continue;
        String8 what = Str8Skip(a->key, lead.size);
        if (!what.size || what.size > sizeof(v->menu[0].what) || v->menu_count == ArrayCount(v->menu))
            continue;
        name = name || Str8Match(what, Str8Lit("name"));
        /* a phrase lopan has itself ("Copy path") is in its language whole; else the source's word as it is, in ours */
        char row[64];
        String8 whole = Str8((u8 *)row, (usize)snprintf(row, sizeof(row), "Copy %.*s", Str8Expand(what)));
        String8 said = Tr(whole);
        if (Str8Match(said, whole))
            menu_add(v, Act_CopyWhat, "Copy %.*s", Str8Expand(what));
        else
            menu_add(v, Act_CopyWhat, "%.*s", Str8Expand(said));
        MemCopy(v->menu[v->menu_count - 1].what, what.str, what.size);
        v->menu[v->menu_count - 1].what_len = (u32)what.size;
        rows++;
    }
    return name;
}

/* a row for each that may have what this box stands for */
internal void menu_add_others(View *v) {
    for (u32 k = 0; k < v->other_count && k < 6; k++) {
        menu_add(v, Act_ShowIn, "Show in %.*s", (int)v->others[k].name_len, (char *)v->others[k].name);
        v->menu[v->menu_count - 1].other = v->others[k].no;
    }
    if (v->other_count)
        menu_rule(v);
}

u64 View_MenuTurn(View *v, u32 *node) {
    if (!v->menu_open || !v->menu_of_box || v->menu_node.at == NONE)
        return 0;
    *node = v->menu_node.at;
    return v->menu_turn;
}

void View_SetMenuOffers(View *v, ViewOffer const *offers, u32 count) {
    u32 at = v->menu_offers, behind = v->menu_count - at;
    count = Min(count, (u32)ArrayCount(v->menu) - v->menu_count);
    if (!count)
        return;
    MemMove(&v->menu[at + count], &v->menu[at], sizeof(v->menu[0]) * behind);
    v->menu_count = at;
    for (u32 k = 0; k < count; k++) {
        menu_add(v, Act_Offer, "%.*s  \xc2\xb7  %.*s", (int)text_cut(offers[k].text, 160), (char *)offers[k].text.str,
                 (int)text_cut(offers[k].program, 60), (char *)offers[k].program.str);
        v->menu[v->menu_count - 1].what_len = k;
    }
    menu_rule(v);
    v->menu_count += behind;
}

/* What is offered goes by what is under the pointer: a line of the
 * selection, a place (with what the layers that are on say of it, to
 * read), or the map itself. */
internal void menu_open_at(View *v, f32 x, f32 y) {
    v->menu_count = 0;
    v->menu_open = b_true;
    v->menu_of_box = b_false;
    v->menu_x = x;
    v->menu_y = y;
    hold(v, &v->menu_node, NONE);
    Link *l = v->sel.at != NONE && v->way_count < 2 ? link_at(v, x, y) : 0;
    if (l) {
        hold(v, &v->menu_node, l->node);
        String8 name = display_name(v, l->node);
        menu_add(v, Act_LinkEnd, "Go to %.*s", (int)text_cut(name, 40), (char *)name.str);
        menu_add(v, Act_Way, "Path from the selection to it");
        if (of_files(v))
            menu_add(v, Act_CopyPos, "Copy location  (file:line)");
        return;
    }
    u32 at = node_at(v, x, y);
    if (at != NONE && at != v->ix->root) {
        hold(v, &v->menu_node, at);
        Node *n = N(v, at);
        b32 in_file = v->file_of[at] != NONE;
        String8 name = display_name(v, at);
        menu_add(v, Act_None, "%.*s", (int)text_cut(name, 60), (char *)name.str);
        /* what the layers say of it, to read */
        for (u32 k = 0; k < v->layer_count; k++) {
            if (!v->layers[k].ran)
                continue;
            String8 val = Idx_Attr(v->ix, at, layer_name(v, k));
            if (val.size)
                menu_add(v, Act_None, "%.*s  %.*s", (int)v->layers[k].name_len, (char *)v->layers[k].name,
                         (int)Min(val.size, 30), (char *)val.str);
        }
        menu_rule(v);
        menu_add(v, Act_GoTo, "Go there");
        if (in_file && of_files(v))
            menu_add(v, Act_Edit, "Open in editor");
        if (v->sel.at != NONE && v->sel.at != at && !inside(v, at, v->sel.at) && !inside(v, v->sel.at, at))
            menu_add(v, Act_Way, "Path from the selection to here");
        menu_add(v, Act_Reach, "Everything it reaches, and what reaches it");
        menu_rule(v);
        menu_add_others(v);
        v->menu_offers = v->menu_count;
        v->menu_of_box = b_true;
        v->menu_turn++;
        if (of_files(v))
            menu_add(v, Act_CopyPos, in_file && v->file_of[at] != at ? "Copy location  (file:line)" : "Copy path");
        if (!menu_add_copies(v, at) && n->name.size)
            menu_add(v, Act_CopyName, "Copy name");
        if (in_file && n->line1)
            menu_add(v, Act_CopyCode, n->line1 == n->line0 ? "Copy text  (%u line)" : "Copy text  (%u lines)",
                     n->line1 - n->line0 + 1);
        menu_add(v, Act_CopyId, "Copy id");
        menu_rule(v);
        menu_add(v, Act_Pin, pin_find(v, at) != NONE ? "Unpin" : "Pin");
        menu_add(v, Act_PinNote, pin_find(v, at) != NONE ? "Edit note\xe2\x80\xa6" : "Pin with a note\xe2\x80\xa6");
        if ((v->cannot & Source_Edits) != Source_Edits)
            menu_rule(v);
        if (n->name.size && map_can(v, Source_Rename))
            menu_add(v, Act_Rename, "Rename\xe2\x80\xa6");
        if (map_can(v, Source_Move))
            menu_add(v, Act_Move, "Move  (then drag)");
        if (map_can(v, Source_New))
            menu_add(v, Act_NewFile, "New file here\xe2\x80\xa6");
        if (map_can(v, Source_Remove))
            menu_add(v, Act_Remove, "Remove");
        return;
    }
    if (at != NONE) { /* the root is the map itself; what its source says of it can be copied all the same */
        u32 before = v->menu_count;
        menu_add_copies(v, at);
        if (v->menu_count > before) {
            hold(v, &v->menu_node, at);
            menu_rule(v);
        }
    }
    menu_add(v, Act_Whole, "Whole map");
    menu_add(v, Act_Search, "Search\xe2\x80\xa6");
    menu_add(v, Act_History, "History\xe2\x80\xa6");
    menu_add(v, Act_Pins, "Pins\xe2\x80\xa6");
    menu_rule(v);
    menu_add(v, Act_Grain, "Detail level\xe2\x80\xa6");
    menu_add(v, Act_Afresh, "Redo the layout");
    menu_add(v, Act_Rescan, "Rescan files");
    if (v->link_chosen)
        menu_add(v, Act_LinkForget, "Forget the folder you picked for links");
    menu_rule(v);
    menu_add(v, Act_Export, "Export as HTML");
    menu_add(v, Act_Settings, "Settings\xe2\x80\xa6");
    menu_add(v, Act_Help, "Keyboard shortcuts");
    menu_rule(v);
    menu_add(v, Act_Close, "Close the project  (Ctrl+W)");
}

/* path:line of a node (its file's path, the line it starts at), or the path of a file or directory */
internal String8 node_position(View *v, u32 at, u8 *buf, usize size) {
    u32 f = v->file_of[at];
    if (f == NONE || f == at || !N(v, at)->line0)
        return N(v, f == NONE ? at : f)->id;
    int n = snprintf((char *)buf, size, "%.*s:%u", (int)Min(N(v, f)->id.size, size - 16), (char *)N(v, f)->id.str,
                     N(v, at)->line0);
    return Str8(buf, n);
}

internal void show_way(View *v);
internal void start_rename(View *v);
internal void edit_selection(View *v);
internal void op_send(View *v, char const *verb, u32 node, String8 a, String8 b, b32 has_pos, f64 x, f64 y);

/* the node's text, copied */
internal void copy_code(View *v, u32 at) {
    FileText *ft = file_text(v, v->file_of[at]);
    if (!ft) {
        View_Toast(v, TR("text not available"), v->now);
        return;
    }
    ArenaTemp scratch = ScratchGet(0, 0);
    Out o = { .arena = scratch.arena };
    u8 *start = scratch.arena->base + scratch.arena->pos;
    for (u32 li = N(v, at)->line0; li <= N(v, at)->line1; li++) {
        OutStr(&o, file_line(ft, li - 1));
        OutStr(&o, Str8Lit("\n"));
    }
    String8 text = Str8(start, (usize)(scratch.arena->base + scratch.arena->pos - start));
    command(v, VCmd_Copy, Str8(0, 0), 0, text);
    View_Toast(v, TR("copied text"), v->now);
    ScratchRelease(scratch);
}

internal void copy_said(View *v, String8 text, String8 said) {
    command(v, VCmd_Copy, Str8(0, 0), 0, text);
    View_Toast(v, said, v->now);
}

/* every link of the node shown, the indirect ones too */
internal void show_reach(View *v, u32 at) {
    if (at != v->sel.at) {
        select_node(v, at);
    }
    if (!v->reach) {
        v->reach = b_true;
        select_node(v, at);
    }
}

/* the way from the selection to the node */
internal void way_to(View *v, u32 at) {
    if (v->sel.at == NONE || at == v->sel.at)
        return;
    u32 from = v->sel.at;
    v->multi_count = 0;
    hold(v, &v->multi[v->multi_count++], from);
    hold(v, &v->multi[v->multi_count++], at);
    select_node(v, at);
    v->hist.moves = b_true; /* (that was the step) */
    show_way(v);
    v->hist.moves = b_false;
}

/* a row that acts on the node the menu was opened on; false if the row is not one of those. what: of Act_CopyWhat */
internal b32 menu_do_node(View *v, u32 act, String8 what, u32 at) {
    u8 buf[1200];
    switch (act) {
    case Act_ShowIn:
        command(v, VCmd_ShowIn, N(v, at)->id, 0, Str8(0, 0))->number = v->menu_other;
        break;
    case Act_CopyWhat: {
        char key[40];
        int n = snprintf(key, sizeof(key), "copy:%.*s", Str8Expand(what));
        String8 value = Idx_Attr(v->ix, at, Str8(key, (usize)n)); /* as it is now: the map may have changed meanwhile */
        if (value.size && one_plain_line(value)) {
            char said[64];
            int m = snprintf(said, sizeof(said), TRF("copied %.*s"), Str8Expand(what));
            copy_said(v, value, Str8(said, (usize)Min(m, (int)sizeof(said) - 1)));
        } else {
            View_Toast(v, TR("text not available"), v->now); /* it was there when the menu opened */
        }
    } break;
    case Act_CopyPos:
        copy_said(v, node_position(v, at, buf, sizeof(buf)), TR("copied location"));
        break;
    case Act_CopyId:
        copy_said(v, N(v, at)->id, TR("copied id"));
        break;
    case Act_CopyName:
        copy_said(v, N(v, at)->name, TR("copied name"));
        break;
    case Act_CopyCode:
        copy_code(v, at);
        break;
    case Act_Edit: {
        u32 f = v->file_of[at];
        if (f != NONE)
            command(v, VCmd_Edit, N(v, f)->id, N(v, at)->line0 ? N(v, at)->line0 : 1, Str8(0, 0));
    } break;
    case Act_GoTo:
        go_to(v, at, b_true);
        break;
    case Act_LinkEnd:
        trail_take(v, at);
        break;
    case Act_Reach:
        show_reach(v, at);
        break;
    case Act_Way:
        way_to(v, at);
        break;
    case Act_Rename:
        select_node(v, at);
        start_rename(v);
        break;
    case Act_NewFile:
        new_file_prompt(v, at);
        break;
    case Act_Remove:
        if (N(v, at)->parent != NONE)
            op_send(v, "remove", at, Str8(0, 0), Str8(0, 0), b_false, 0, 0);
        break;
    case Act_Move:
        select_node(v, at);
        v->edit_mode = b_true;
        View_Toast(v, TR("moving: drag a place  \xc2\xb7  m to stop"), v->now);
        break;
    case Act_Pin:
        pin_toggle(v, at);
        break;
    case Act_PinNote:
        pin_note(v, at);
        break;
    default:
        return b_false;
    }
    return b_true;
}

/* a row about the map as a whole */
/* the list under the title's "...": the boxes from level `from` out, the outermost first */
internal void menu_path(View *v, u32 from, f32 x, f32 y) {
    u32 end = from;
    while (path_up(v, end) != NONE)
        end++;
    if (end == from)
        return;
    v->menu_count = 0;
    v->menu_open = b_true;
    v->menu_of_box = b_false;
    v->menu_x = x;
    v->menu_y = y;
    hold(v, &v->menu_node, path_up(v, from)); /* the others are found from it */
    /* more than the list has room for: its first row is the way to the rest */
    if (end - from > ArrayCount(v->menu)) {
        end = from + ArrayCount(v->menu) - 1;
        menu_add(v, Act_GoOutMore, "\xe2\x80\xa6");
        v->menu[0].what_len = end;
    }
    while (end-- > from) {
        String8 name = display_name(v, path_up(v, end));
        menu_add(v, Act_GoOut, "%.*s", (int)text_cut(name, sizeof(v->menu[0].label) - 1), (char *)name.str);
        v->menu[v->menu_count - 1].what_len = end - from;
    }
}

internal void menu_do_map(View *v, u32 act) {
    switch (act) {
    case Act_Whole:
        show_all(v);
        break;
    case Act_Search:
        search_open(v);
        break;
    case Act_Settings:
        v->settings_open = b_true;
        break;
    case Act_Export:
        ask(v, VCmd_Export);
        break;
    case Act_Afresh:
        command(v, VCmd_Arrange, Str8(0, 0), 1, Str8(0, 0));
        break;
    case Act_LinkForget:
        command(v, VCmd_LinkFolder, Str8(0, 0), LINK_FORGET, Str8(0, 0));
        break;
    case Act_Rescan:
        ask(v, VCmd_Rescan);
        break;
    case Act_Help:
        help_open(v);
        break;
    case Act_Close:
        ask(v, VCmd_CloseProject);
        break;
    case Act_History:
        list_open(v, b_false);
        break;
    case Act_Pins:
        list_open(v, b_true);
        break;
    case Act_Grain:
        v->grain_menu = b_true;
        break;
    default:
        break;
    }
}

/* row k of the menu, taken */
internal void menu_do(View *v, u32 k) {
    v->menu_open = b_false;
    if (k >= v->menu_count)
        return;
    u32 act = v->menu[k].act;
    v->menu_other = v->menu[k].other;
    String8 what = Str8(v->menu[k].what, act == Act_CopyWhat ? v->menu[k].what_len : 0);
    if (act == Act_Offer) {
        command(v, VCmd_Offer, Str8(0, 0), v->menu[k].what_len, Str8(0, 0))->number = v->menu_turn;
        return;
    }
    if (act == Act_GoOutMore) {
        menu_path(v, v->menu[k].what_len, v->menu_x, v->menu_y);
        return;
    }
    if (act == Act_GoOut) {
        u32 to = v->menu_node.at;
        for (u32 up = v->menu[k].what_len; up && to != NONE; up--)
            to = N(v, to)->parent;
        go_to(v, to, b_true);
        return;
    }
    if (v->menu_node.at != NONE && menu_do_node(v, act, what, v->menu_node.at))
        return;
    menu_do_map(v, act);
}

internal void draw_menu(View *v) {
    Gfx *g = v->g;
    f32 rh = U(v, 25), w = U(v, 150), pad = U(v, 14);
    for (u32 i = 0; i < v->menu_count; i++)
        w = Max(w, g->text_width(g->ctx, v->menu[i].act ? Font_Sans : Font_Bold, U(v, 13),
                                 Str8(v->menu[i].label, v->menu[i].label_len)) +
                       pad * 2);
    w = Min(w, U(v, 460));
    u32 rules = 0;
    for (u32 i = 0; i + 1 < v->menu_count; i++)
        if (v->menu[i].rule)
            rules++;
    f32 h = v->menu_count * rh + rules * U(v, 9) + U(v, 10);
    /* inside the window, wherever it was asked for */
    f32 x = Min(v->menu_x, v->W - w - U(v, 8)), y = Min(v->menu_y, v->H - h - U(v, 8));
    if (x < U(v, 8))
        x = U(v, 8);
    if (y < U(v, 8))
        y = U(v, 8);
    panel(v, x, y, w, h);
    f32 ry = y + U(v, 5);
    for (u32 i = 0; i < v->menu_count; i++) {
        b32 can = v->menu[i].act != Act_None;
        if (can && mouse_in(v, x, ry, w, rh))
            g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
        u8 buf[200];
        String8 shown;
        b32 title = !can && i == 0;
        text_fit(v, title ? Font_Bold : Font_Sans, U(v, 13), Str8(v->menu[i].label, v->menu[i].label_len), w - pad * 2,
                 &shown, buf, sizeof(buf));
        g->text(g->ctx, title ? Font_Bold : Font_Sans, U(v, 13), x + pad, ry + rh * 0.68f, shown,
                can || title ? v->pal.ink : v->pal.dim, 0);
        if (can)
            hot_add(v, x, ry, w, rh, Hot_Menu, i);
        ry += rh;
        if (v->menu[i].rule && i + 1 < v->menu_count) {
            g->rect(g->ctx, x + pad, ry + U(v, 4), w - pad * 2, 1, v->pal.panel_line);
            ry += U(v, 9);
        }
    }
}

internal void pick_grain(View *v, u32 which) {
    v->grain_menu = b_false;
    if (which >= v->grain_count || which == v->grain)
        return;
    command(v, VCmd_Grain, Str8(0, 0), 0, v->grains[which]);
}

/* what stands beside a grain's name, as much of it as there is room for */
internal void grain_about(View *v, f32 x, f32 base, f32 right, String8 text, Color colour) {
    String8 fits;
    u8 buf[256];
    text_fit(v, Font_Sans, U(v, 12.5f), text, right - x, &fits, buf, sizeof(buf));
    v->g->text(v->g->ctx, Font_Sans, U(v, 12.5f), x, base, fits, colour, 0);
}

/* how fine the map is cut: chosen directly, since the finest is slow to make */
internal void draw_grain_menu(View *v) {
    Gfx *g = v->g;
    /* lopan's own (grain_words), on a map of files: the letter, the name, what it is. A source's are its words, by number */
    char const *rows[] = {
        "f", "files",       "each file whole, and the links between files",
        "i", "interfaces",  "each function as its doc comment and signature; what others can use is marked",
        "d", "definitions", "functions and types: the usual map",
        "b", "blocks",      "plus the blocks inside them: ifs, loops, where clauses",
    };
    b32 known = v->grains_known && of_files(v);
    f32 rh = U(v, 30), w = U(v, 640), h = (v->grain_count + v->missing_count) * rh + U(v, 52);
    f32 x = (v->W - w) / 2, y = U(v, 70);
    panel(v, x, y, w, h);
    g->text(g->ctx, Font_Sans, U(v, 12), x + U(v, 18), y + U(v, 24), TR("Detail level"), v->pal.dim, 0);
    for (u32 i = 0; i < v->grain_count; i++) {
        f32 ry = y + U(v, 38) + i * rh, base = ry + rh * 0.66f;
        b32 current = i == v->grain;
        if (current || mouse_in(v, x, ry, w, rh))
            g->rect(g->ctx, x, ry, w, rh, v->pal.hover);
        if (current)
            g->rect(g->ctx, x, ry, U(v, 3), rh, v->pal.in);
        hot_add(v, x, ry, w, rh, Hot_Grain, i);
        char number[12];
        snprintf(number, sizeof(number), "%u", i + 1);
        char const **row = known ? &rows[grain_word(v->grains[i]) * 3] : 0;
        String8 name = known ? Str8C(TrC(row[1])) : v->grains[i];
        g->text(g->ctx, Font_Bold, U(v, 13), x + U(v, 18), base, Str8C(known ? row[0] : number), v->pal.ink, 0);
        f32 nw = g->text(g->ctx, Font_Bold, U(v, 13), x + U(v, 46), base, name, v->pal.ink, 0);
        if (known)
            grain_about(v, x + U(v, 58) + nw, base, x + w - U(v, 18), Str8C(TrC(row[2])), v->pal.dim);
    }
    /* those it can't show this time, pale: no number, no click, and what would make each possible */
    for (u32 i = 0; i < v->missing_count; i++) {
        f32 base = y + U(v, 38) + (v->grain_count + i) * rh + rh * 0.66f;
        f32 nw = g->text(g->ctx, Font_Sans, U(v, 13), x + U(v, 46), base, v->missing[i].name, v->pal.dim, 0);
        grain_about(v, x + U(v, 58) + nw, base, x + w - U(v, 18), v->missing[i].needs, Fade(v->pal.dim, 0.75f));
    }
}

/* The corner button: every panel put away, or back. Always in the same
 * place, and big enough for a finger: on a phone the panels leave little
 * of the map. */
internal void panels_toggle(View *v) {
    v->panels_hidden = !v->panels_hidden;
    command(v, VCmd_Setting, Str8Lit("panels"), 1, v->panels_hidden ? Str8Lit("hidden") : Str8(0, 0));
}

internal void draw_footer(View *v) {
    Gfx *g = v->g;
    String8 hint = TR("?  for shortcuts");
    f32 fs = U(v, 12);
    f32 w = g->text_width(g->ctx, Font_Sans, fs, hint) + v->W - corner_left(v); /* left of the corner buttons */
    f32 base = v->H - U(v, 21) + fs * 0.35f;
    f32 left = v->W - w - U(v, 16);
    g->text(g->ctx, Font_Sans, fs, left, base, hint, v->pal.dim, 0);
    if (v->pending_count) {
        char buf[96];
        int n = snprintf(buf, sizeof(buf), TRF("%u%s not committed  \xc2\xb7  c to visit"), v->pending_count,
                         v->pending_count == ArrayCount(v->pending) ? "+" : "");
        f32 pw = g->text_width(g->ctx, Font_Sans, fs, Str8(buf, n));
        f32 px = v->W - w - U(v, 16) - pw - U(v, 26), py = base;
        g->rect(g->ctx, px - U(v, 9), py - fs * 0.8f, U(v, 3), fs, v->pal.glow);
        g->text(g->ctx, Font_Sans, fs, px, py, Str8(buf, n), v->pal.dim, 0);
        left = px - U(v, 12);
    }
    /* a place of its own: the arrows' names at the edge keep off it */
    hot_add(v, left, base - fs, corner_left(v) - left, fs * 1.5f, Hot_Panel, 0);
}

/* a note at the top middle, the `at`-th from the top, with a dot before its words */
internal void draw_note(View *v, u32 at, String8 t, Color dot_colour) {
    Gfx *g = v->g;
    f32 ts = U(v, 13), tw = g->text_width(g->ctx, Font_Sans, ts, t), pad = U(v, 14), h = U(v, 30);
    f32 dot = U(v, 7), gap = U(v, 8);
    f32 w = pad + dot + gap + tw + pad, x = (v->W - w) / 2, y = U(v, 14) + v->reader_h + at * (h + U(v, 8));
    f32 clear = U(v, 12) + search_w(v) + U(v, 12); /* beside the search box, not over it, while there is room */
    if (!v->panels_hidden && x < clear && clear + w < v->W)
        x = clear;
    Gfx_Round(g, x - 1, y - 1, w + 2, h + 2, U(v, CORNER), v->pal.panel_line);
    Gfx_Round(g, x, y, w, h, U(v, CORNER), v->pal.panel);
    Gfx_Round(g, x + pad, y + (h - dot) / 2, dot, dot, dot / 2, dot_colour);
    g->text(g->ctx, Font_Sans, ts, x + pad + dot + gap, y + h * 0.66f, t, v->pal.ink, 0);
}

/* What lasts, said while it lasts, the panels away too: a source that ended or
 * does not answer (the map is then as it was), and paused (space) */
internal void draw_notes(View *v) {
    u32 at = 0;
    if (v->trouble_len)
        draw_note(v, at++, Str8(v->trouble, v->trouble_len), v->pal.removed);
    if (v->paused || v->halt_leaves)
        draw_pause(v, at);
}

void View_SetTrouble(View *v, String8 text) {
    v->trouble_len = (u32)Min(text.size, sizeof(v->trouble));
    while (v->trouble_len < text.size && v->trouble_len && (text.str[v->trouble_len] & 0xc0) == 0x80)
        v->trouble_len--; /* not inside a character */
    MemCopy(v->trouble, text.str, v->trouble_len);
}

/* What is drawn of the toast: cut at its end where it is wider than the window, so that its beginning is read.
 * Centred as it is, a longer one would lose both */
internal String8 toast_shown(View *v, u8 *buf, usize size) {
    String8 shown;
    text_fit(v, Font_Sans, U(v, 13), Str8(v->toast, v->toast_len), v->W - U(v, 14 + 12) * 2, &shown, buf, size);
    return shown;
}

/* what was just done or found, a moment over the bottom middle; shown with the panels away too */
internal void draw_toast(View *v) {
    Gfx *g = v->g;
    if (v->toast_len) {
        f64 age = v->now - v->toast_t0;
        if (age < 4.0) {
            f32 a = (f32)clamp01((4.0 - age) / 0.6);
            u8 cut[sizeof(v->toast) + 4];
            String8 t = toast_shown(v, cut, sizeof(cut));
            f32 ts = U(v, 13), tw = g->text_width(g->ctx, Font_Sans, ts, t), pad = U(v, 14);
            f32 bx = (v->W - tw) / 2 - pad, by = v->H - U(v, 56);
            Gfx_Round(g, bx, by, tw + pad * 2, U(v, 32), U(v, CORNER),
                      v->toast_bad ? Fade(v->pal.removed, a) : Fade(v->pal.ink, 0.88f * a));
            g->text(g->ctx, Font_Sans, ts, bx + pad, by + U(v, 21), t, Fade(v->pal.bg, a), 0);
        } else
            v->toast_len = 0;
    }
}

/* The map has more or less room than it had, as the editor came, went or is
 * another size. What is looked at stays where it is on the screen; a map
 * that was fitted is fitted again; and the selection comes into sight, the
 * shortest way */
internal void map_room_changed(View *v, b32 was_fitted) {
    if (was_fitted) {
        View_Fit(v);
        return;
    }
    if (v->sel.at == NONE || v->flying || v->ring.on)
        return;
    Box64 b = cur_box(v, v->sel.at);
    f64 lo[2] = { b.x * v->s + v->ox, b.y * v->s + v->oy }, size[2] = { b.w * v->s, b.h * v->s };
    f64 room[2] = { v->W, v->H }, by[2] = { 0, 0 }, edge = U(v, 24);
    for (int k = 0; k < 2; k++) {
        f64 first = edge - lo[k],
            last = room[k] - edge - (lo[k] + size[k]); /* what would bring either end to its edge */
        if (size[k] <= room[k] - 2 * edge)
            by[k] = first > 0 ? first : last < 0 ? last : 0; /* all of it */
        else if (lo[k] > room[k] - edge || lo[k] + size[k] < edge)
            by[k] = lo[k] > room[k] - edge ? first : last; /* too big for that, and out of sight: it fills the room */
    }
    if (by[0] != 0 || by[1] != 0)
        fly_to(v, v->s, (v->W / 2 - v->ox - by[0]) / v->s, (v->H / 2 - v->oy - by[1]) / v->s);
}

/* all there is, over the window's plain ground */
internal void draw_all(View *v) {
    v->hot_count = v->surface.now = 0;
    v->surface.reached = b_false;
    v->link_count = 0;
    if (v->talk->front == v) {
        v->talk->chat.reads_h = 0;
        v->talk->chat.blinks = b_false;
        v->talk->start.h = 0;
        v->talk->start.card = Start_Nothing;
    }
    v->caret.shown = b_false;
    v->turn_count = 0;

    /* the map, at a slant if asked: its floor, then the blocks on it, then the lines over them */
    if (v->ring.shape > 0) {
        tilt_view_bounds(v);
        draw_ring(v);
    } else {
        tilt_begin(v);
        draw_node(v, v->ix->root);
        draw_blocks(v);
        draw_all_links(v); /* under the selection's own, which are the strong ones */
        if (v->sel.at != NONE)
            draw_focus(v);
        draw_lit(v);
        draw_linked(v);
        draw_trail(v);
        if (v->pin_count)
            draw_pins(v);
        draw_moving(v);
        tilt_end(v);
        draw_turns(v);
    }
    draw_box_unfold(v); /* by the selected box, the way into its pages: on the map, under the panels */
    v->cards_left = v->W;
    draw_mini(v); /* (it stays with its buttons when the panels go) */
    if (!v->panels_hidden) {
        draw_layers(v);
        draw_stats(v);
        draw_change_legend(v);
        draw_start(v);
        draw_log(v); /* before the panel of the selection: it takes what the log leaves */
        draw_info(v);
        draw_search(v);
        draw_trail_bar(v);
        draw_footer(v);
        if (v->sel.at != NONE)
            draw_arrows(v); /* over the panels: they say where to go */
    } else {
        /* put away: nothing of them answers the wheel or a click either */
        if (v->talk->front == v)
            v->talk->log.w = 0;
        v->info_over = 0;
        v->arrow_count = 0;
    }
    if (v->ring.on)
        ring_tell(v);
    draw_editor(v); /* over the map and its panels, wherever it was dragged */
    draw_linked_note(v);
    draw_toast(v);
    draw_notes(v);
    draw_ref_card(v);
    draw_diff_card(v);
    draw_cut_card(v);
    /* these are over all of the window, the editor too */
    f32 map_w = v->W, map_h = v->H;
    v->W = v->full_w;
    v->H = v->full_h;
    if (v->hist_open || v->pins_open)
        draw_list(v);
    if (v->settings_open)
        draw_settings(v);
    if (v->menu_open)
        draw_menu(v);
    if (v->grain_menu)
        draw_grain_menu(v);
    if (v->help)
        draw_help(v);
    draw_reader_line(v); /* over all else: nothing hides who asks */
    draw_reader_signs(v);
    if (v->talk->front == v)
        chat_reads_look(v);
    v->W = map_w;
    v->H = map_h;
    draw_tip_asked(v); /* over everything: a tip is the last word */
}

void View_Draw(View *v, Gfx *g, f64 now) {
    v->g = g;
    v->now = now;
    b32 resized = v->full_w != g->w || v->full_h != g->h;
    b32 was_fitted = camera_as_fitted(v);
    f64 cx = 0, cy = 0;
    if (resized && v->fitted && v->W > 0) {
        cx = (v->W / 2 - v->ox) / v->s;
        cy = (v->H / 2 - v->oy) / v->s;
    }
    f32 old_w = v->W, old_h = v->H;
    v->full_w = g->w;
    v->full_h = g->h;
    editor_map_room(v, &v->W, &v->H);
    v->hot_count = 0; /* (without a map nothing is there to click) */
    if (!v->ix || v->ix->root == NONE) {
        String8 msg = TR("no project");
        f32 w = g->text_width(g->ctx, Font_Sans, U(v, 16), msg);
        g->text(g->ctx, Font_Sans, U(v, 16), (v->W - w) / 2, v->H / 2, msg, v->pal.dim, 0);
        return;
    }
    if (!v->fitted)
        View_Fit(v);
    else if (resized && old_w > 0 && !v->flying && ring_all_seen(v, old_w, old_h)) {
        v->zoom_to = 0;
        View_Fit(v); /* all of the ring was in sight, and is again */
    } else if (resized && old_w > 0)
        camera_set(v, v->s, cx, cy);
    else if (v->W != old_w || v->H != old_h)
        map_room_changed(v, was_fitted);
    else if (was_fitted && has_log(v) != v->had_log)
        fit_glide(v); /* the log came or went, by the user's hand: nobody has moved the map since it was fitted */
    if (v->room_shared && resized && old_w > 0)
        map_room_changed(v, was_fitted);
    v->room_shared = b_false;
    v->had_log = has_log(v);

    if (v->flying) {
        f64 t = ease((now - v->fly_t0) / FLY_SECONDS);
        f64 s = exp(log(v->fly_s0) + (log(v->fly_s1) - log(v->fly_s0)) * t);
        camera_set(v, s, v->fly_cx0 + (v->fly_cx1 - v->fly_cx0) * t, v->fly_cy0 + (v->fly_cy1 - v->fly_cy0) * t);
        if (now - v->fly_t0 >= FLY_SECONDS) {
            camera_set(v, v->fly_s1, v->fly_cx1, v->fly_cy1); /* (to the last digit) */
            v->flying = b_false;
        }
    }
    if (v->morphing && now - v->morph_t0 >= 0.35)
        v->morphing = b_false;
    /* flicked: the map glides on, slowing, until it is all but still */
    if (v->fling_vx != 0 || v->fling_vy != 0) {
        f64 dt = Clamp(0.0, now - v->last_draw, 0.05);
        v->ox += v->fling_vx * dt;
        v->oy += v->fling_vy * dt;
        f32 keep = (f32)exp(-dt * 4.5);
        v->fling_vx *= keep;
        v->fling_vy *= keep;
        if (v->fling_vx * v->fling_vx + v->fling_vy * v->fling_vy < U(v, 15) * U(v, 15))
            v->fling_vx = v->fling_vy = 0;
    }
    if (v->zoom_to > 0) {
        /* most of the way in a tenth of a second, the point under the pointer staying put */
        f64 dt = Clamp(0.0, now - v->last_draw, 0.1);
        f64 left = log(v->zoom_to / v->s);
        f64 step = fabs(left) < 0.004 || v->flying ? 1.0 : glide_part(dt);
        if (v->flying)
            v->zoom_to = 0;
        else {
            f64 ns = step >= 1.0 ? v->zoom_to : v->s * exp(left * step), k = ns / v->s;
            v->ox = v->zoom_x - (v->zoom_x - v->ox) * k;
            v->oy = v->zoom_y - (v->zoom_y - v->oy) * k;
            v->s = ns;
            if (step >= 1.0)
                v->zoom_to = 0;
            hold(v, &v->hover, node_at(v, v->mx, v->my));
            v->hover_ref = ref_at(v, v->hover.at, v->mx, v->my);
            v->hover_diff = diff_at(v, v->hover.at, v->mx, v->my);
            hold(v, &v->hover_diff_node, v->hover.at);
            v->hover_cut_line = v->hover_ref == NONE ? cut_at(v, v->hover.at, v->mx, v->my) : 0;
            hold(v, &v->hover_cut, v->hover.at);
        }
    }
    if (v->talk->front == v)
        log_glide_step(v, Max(0.0, now - v->last_draw));
    tilt_step(v, Clamp(0.0, now - v->last_draw, 0.1)); /* the tilt glides by the time since the last frame */
    ring_step(v);
    v->last_draw = now;

    draw_all(v);
    /* something else is under the pointer now, as when a menu opened there: drawn anew, by what this drawing found. Once
     * at the most: a thing that comes and goes with the pointer on it would never end */
    Hot pointed = surface_pointed(v), *at = hot_at(v, v->mx, v->my), on = at ? *at : (Hot){ 0 };
    b32 other = !hot_same(&pointed, &v->surface.pointed);
    b32 lit = (on.spot || v->surface.on.spot) && (on.kind != v->surface.on.kind || on.arg != v->surface.on.arg);
    v->surface.pointed = pointed;
    v->surface.on = on;
    if (other && !v->down)
        hover_again(v);
    if (other || lit) {
        g->rect(g->ctx, 0, 0, g->w, g->h, View_Background(v));
        draw_all(v);
    }
}
