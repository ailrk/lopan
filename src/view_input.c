/*
 * Input: the mouse (press, move, release, the wheel), keys and typed text,
 * turned into what the view does. The panels' and the editor's own parts are
 * theirs (click_hot hands them on).
 *
 * Part of view.c: included there, last, and not
 * compiled by itself (it uses what comes before it in that file).
 */

internal void toggle_layer(View *v, u32 k) {
    if (k >= v->layer_count)
        return;
    String8 name = layer_name(v, k);
    if (!v->layers[k].ran) {
        /* not asked yet: the application runs it, and says when it has */
        command(v, VCmd_Layer, Str8(0, 0), 1, name);
        return;
    }
    b32 on = !v->layers[k].on;
    /* one layer at a time: two say less than one */
    if (on)
        for (u32 o = 0; o < v->layer_count; o++) {
            if (o == k)
                continue;
            if (v->layers[o].on)
                command(v, VCmd_Layer, Str8(0, 0), 0, layer_name(v, o));
            v->layers[o].on = b_false;
        }
    v->layers[k].on = on;
    command(v, VCmd_Layer, Str8(0, 0), on ? 2 : 0, name); /* 2: on again, nothing to run */
    layers_rebuild(v);
    select_node(v, v->sel.at);
}

/* the scroll bar of the panel, held, follows the pointer */
internal void bar_move(View *v, f32 y) {
    f32 room = v->bar_track - v->bar_h;
    if (room <= 0 || v->info_over <= 0)
        return;
    v->info_scroll = Clamp(0, (y - v->bar_grab - v->bar_top) / room * v->info_over, v->info_over);
}

internal void help_scroll_by(View *v, f32 px) {
    Scrolled *rows = &v->help_rows;
    rows->at = Clamp(0, rows->at + px, rows->over);
}

/* the scroll bar of the shortcuts, held, follows the pointer */
internal void help_bar_move(View *v, f32 y) {
    Scrolled *rows = &v->help_rows;
    f32 way = rows->bar_track - rows->bar_h;
    if (way > 0)
        rows->at = Clamp(0, (y - rows->bar_grab - rows->bar_top) / way * rows->over, rows->over);
}

/* the keys that scroll the shortcuts, while there are more than show; false: it is none of them */
internal b32 help_key(View *v, u32 key) {
    Scrolled *rows = &v->help_rows;
    if (rows->over <= 0)
        return b_false;
    f32 row = U(v, HELP_ROW), page = Max(row, rows->room - row); /* (a row of the last page stays) */
    switch (key) {
    case VKey_Up:
        help_scroll_by(v, -row);
        return b_true;
    case VKey_Down:
        help_scroll_by(v, row);
        return b_true;
    case VKey_PageUp:
        help_scroll_by(v, -page);
        return b_true;
    case VKey_PageDown:
        help_scroll_by(v, page);
        return b_true;
    case VKey_Home:
        rows->at = 0;
        return b_true;
    case VKey_End:
        rows->at = rows->over;
        return b_true;
    default:
        return b_false;
    }
}

internal void mini_move(View *v, f32 x, f32 y) {
    MiniMap m = mini_geo(v);
    if (v->ring.on)
        return; /* (what a click there does is done: ring_mini_click) */
    camera_set(v, v->s, m.root.x + (x - m.x) / m.k, m.root.y + (y - m.y) / m.k);
    v->flying = b_false;
}

void View_MouseMove(View *v, f32 x, f32 y) {
    f32 dx = x - v->mx, dy = y - v->my;
    v->mx = x;
    v->my = y;
    if (!v->ix)
        return;
    if (v->tilt > 0) {
        /* tilted: the map point under the pointer follows it */
        f32 ax, ay, bx, by;
        tilt_unproject(v, x - dx, y - dy, &ax, &ay);
        tilt_unproject(v, x, y, &bx, &by);
        dx = bx - ax;
        dy = by - ay;
    }
    if (v->mid_pan) {
        v->ox += dx;
        v->oy += dy;
        v->flying = b_false;
        return;
    }
    TextBox box;
    if (box_with_keys(v, &box) && box_drag(v, &box, x, y))
        return;
    if (v->down) {
        if (v->mini_drag) {
            mini_move(v, x, y);
            return;
        }
        if (v->bar_drag) {
            bar_move(v, y);
            return;
        }
        if (v->help_rows.held) {
            help_bar_move(v, y);
            return;
        }
        if (v->talk->log.bar_drag) {
            log_bar_to(v, y);
            return;
        }
        if (editor_move(v, x, y))
            return; /* dragged by its title, or a selection on it */
        if (v->split_drag) {
            f32 avail = left_room(v);
            if (avail > 1)
                v->look.split = Clamp(0.15f, (y - left_top(v)) / avail, 0.85f);
            return;
        }
        /* a finger is not as steady as a mouse: a tap may wander further */
        if (fabsf(x - v->down_x) + fabsf(y - v->down_y) > U(v, v->touch ? 12 : 4))
            v->dragged = b_true;
        if (v->tsel_drag) {
            /* picking out text: its end follows the pointer, held to the piece it began in */
            u32 l, b;
            if (v->dragged && text_point(v, v->tsel_node.at, x, y, b_true, &l, &b)) {
                v->tsel_b_line = l;
                v->tsel_b_byte = b;
            }
            return;
        }
        b32 armed = !v->ring.on && (v->edit_mode || ((v->down_mods & VMod_Alt) && map_can(v, Source_Move)));
        if (v->dragged && armed && v->moving.at == NONE && v->down_node.at != NONE &&
            N(v, v->down_node.at)->parent != NONE) {
            hold(v, &v->moving, v->down_node.at);
            Box64 b = v->box[v->moving.at];
            f64 gx, gy;
            map_point(v, v->down_x, v->down_y, &gx, &gy);
            v->grab_x = gx - b.x;
            v->grab_y = gy - b.y;
        }
        if (v->moving.at != NONE) {
            u32 under;
            hold(v, &v->drop, drop_target(v, x, y, &under));
            return;
        }
        if (v->dragged && !armed) {
            v->ox += dx;
            v->oy += dy;
            v->flying = b_false;
        }
        return;
    }
    hover_again(v);
}

/* what of the map is under the pointer, if nothing lies over it there */
internal void hover_again(View *v) {
    f32 x = v->mx, y = v->my;
    Hot *on = hot_at(v, x, y);
    /* one row of the open list is lit: by the pointer or the arrows, whichever moved last */
    if (on && on->kind == Hot_ChatPick)
        v->talk->chat.menu_at = on->arg;
    else if (v->talk->chat.menu_pointed)
        v->talk->chat.menu_at = NONE;
    v->talk->chat.menu_pointed = on && on->kind == Hot_ChatPick;
    if (on) {
        hold(v, &v->hover, NONE);
        v->hover_ref = NONE;
        v->hover_diff = NONE;
        return;
    }
    hold(v, &v->hover, node_at(v, x, y));
    v->hover_ref = ref_at(v, v->hover.at, x, y);
    v->hover_diff = diff_at(v, v->hover.at, x, y);
    hold(v, &v->hover_diff_node, v->hover.at);
    v->hover_cut_line = v->hover_ref == NONE ? cut_at(v, v->hover.at, x, y) : 0;
    hold(v, &v->hover_cut, v->hover.at);
}

/* a scroll bar taken at y: where it is held, or on its track, by its middle */
internal f32 bar_grab_at(f32 y, f32 bar_y, f32 bar_h) {
    return y >= bar_y && y < bar_y + bar_h ? y - bar_y : bar_h / 2;
}

internal void grab_info_bar(View *v, f32 y) {
    f32 by = v->bar_top + (v->bar_track - v->bar_h) * (v->info_over > 0 ? v->info_scroll / v->info_over : 0);
    v->bar_grab = bar_grab_at(y, by, v->bar_h);
    v->down = b_true;
    v->bar_drag = b_true;
    bar_move(v, y);
}

internal void grab_help_bar(View *v, f32 y) {
    Scrolled *rows = &v->help_rows;
    f32 bar_y = rows->bar_top + (rows->over > 0 ? (rows->bar_track - rows->bar_h) * rows->at / rows->over : 0);
    rows->bar_grab = bar_grab_at(y, bar_y, rows->bar_h);
    v->down = b_true;
    rows->held = b_true;
    help_bar_move(v, y);
}

/* a left click on something drawn to be clicked: a row, a button, a bar */
internal void click_hot(View *v, Hot *h, f32 x, f32 y) {
    if (chat_click(v, h))
        return;
    switch (h->kind) {
    case Hot_Node:
        go_to(v, h->arg, b_true);
        break;
    case Hot_Rel:
        trail_take(v, h->arg);
        break;
    case Hot_TrailStep:
        trail_goto(v, h->arg);
        break;
    case Hot_TrailOnly:
        trail_only_toggle(v);
        break;
    case Hot_Layer:
        if (h->arg == v->type_count) {
            v->show_hubs = !v->show_hubs;
            select_node(v, v->sel.at);
            break;
        }
        if (h->arg == v->type_count + 1) {
            if (!v->ring.asked)
                all_links_toggle(v);
            break;
        }
        v->type_on[h->arg] = !v->type_on[h->arg];
        v->out_top_count = top_rels(v, v->out, v->out_count, v->out_top, &v->out_distinct);
        v->in_top_count = top_rels(v, v->in, v->in_count, v->in_top, &v->in_distinct);
        break;
    case Hot_VLayer:
        toggle_layer(v, h->arg);
        break;
    case Hot_Setting:
        pick_setting(v, h->arg);
        break;
    case Hot_Hist:
        list_take(v, h->arg);
        break;
    case Hot_Use:
        go_to_use(v, h->arg);
        break;
    case Hot_Arrow:
        arrow_take(v, h->arg);
        break;
    case Hot_Turn:
        turn_take(v, h->arg);
        break;
    case Hot_Tilt:
        tilt_toggle(v);
        break;
    case Hot_Ring:
        ring_turn(v, !v->ring.asked, b_false);
        break;
    case Hot_InfoTurn:
        ring_turn(v, !v->ring.asked, b_true);
        break;
    case Hot_Log:
        log_click(v, h->arg);
        break;
    case Hot_LogStep:
        log_click_step(v, h->arg);
        break;
    case Hot_Pin: {
        v->pins_open = b_false;
        u32 at = h->arg < v->pin_count ? Idx_Find(v->ix, Str8(v->pins[h->arg].id, v->pins[h->arg].id_len)) : NONE;
        if (at != NONE)
            go_to(v, at, b_true);
    } break;
    case Hot_More:
        v->rel_open[h->arg & 1] = !v->rel_open[h->arg & 1];
        break;
    case Hot_LogLink:
        log_click_link(v, h->arg);
        break;
    case Hot_LogMore:
        log_click_more(v, h->arg);
        break;
    case Hot_LogNewest:
        log_click_newest(v);
        break;
    case Hot_LogFold:
        v->talk->log.folded = !v->talk->log.folded;
        command(v, VCmd_Setting, Str8Lit("log"), 1, v->talk->log.folded ? Str8Lit("folded") : Str8(0, 0));
        break;
    case Hot_InfoFold:
        v->look.info_folded = !v->look.info_folded;
        look_keep(v, "info");
        break;
    case Hot_StatFold:
        v->look.stats_folded = !v->look.stats_folded;
        look_keep(v, "stats");
        break;
    case Hot_Kind:
        kind_step(v, h->arg);
        break;
    case Hot_Unfold:
    case Hot_OpenTab:
    case Hot_PagerPos:
    case Hot_EditorTitle:
    case Hot_EditorPath:
    case Hot_PanelBody:
    case Hot_PanelLink:
    case Hot_EditorTab:
    case Hot_EditorTabStep:
    case Hot_FindBox:
    case Hot_FindOnly:
    case Hot_FindStep:
    case Hot_FindClose:
    case Hot_FindAll:
    case Hot_EditorSplit:
    case Hot_EditorResize:
    case Hot_EditorPlace:
    case Hot_TextBar:
    case Hot_ValueField:
    case Hot_PanelPart:
    case Hot_PanelFold:
    case Hot_PanelClose:
    case Hot_PanelOpen:
    case Hot_PagerPrev:
    case Hot_PagerNext:
    case Hot_EditorClose:
    case Hot_EditorBody:
    case Hot_EditorLink:
        editor_press_hot(v, h, x, y, v->down_clicks);
        break;
    case Hot_Stat: {
        u32 at = h->arg < v->stat_count && v->stats[h->arg].place.size ? Idx_Find(v->ix, v->stats[h->arg].place) : NONE;
        if (at != NONE)
            go_to(v, at, b_true);
    } break;
    case Hot_Fold:
        v->look.panel_folded = !v->look.panel_folded;
        look_keep(v, "panel");
        break;
    case Hot_Grain:
        pick_grain(v, h->arg);
        break;
    case Hot_Hit:
        hit_pick(v, h->arg);
        break;
    case Hot_Search: {
        TextBox b = query_box(v);
        if (v->searching) { /* it is typed into: the cursor goes there */
            box_press(v, &b, x, y, v->down_clicks, (v->down_mods & VMod_Shift) != 0);
            break;
        }
        chat_line_leave(v);
        v->searching = b_true;
        v->prompt = Prompt_Search;
        run_search(v);
    } break;
    case Hot_Mini:
        v->down = b_true;
        v->mini_drag = b_true;
        if (v->ring.on)
            ring_mini_click(v, x, y);
        mini_move(v, x, y);
        break;
    case Hot_Split:
        v->down = b_true;
        v->split_drag = b_true;
        break;
    case Hot_Panels:
        panels_toggle(v);
        break;
    case Hot_LogBar:
        log_grab_bar(v, y);
        break;
    case Hot_InfoBar:
        grab_info_bar(v, y);
        break;
    case Hot_MiniSize:
        View_ChangeLook(v, Str8Lit("minimap"), b_false, Str8(0, 0));
        break;
    default:
        break;
    }
}

/* a left press on the map itself: what a drag would move, or text it would pick out; two clicks go there */
internal void press_map(View *v, f32 x, f32 y, u32 clicks, u32 mods) {
    if (v->searching)
        v->searching = b_false;
    v->down = b_true;
    v->dragged = b_false;
    v->mini_drag = b_false;
    v->down_x = x;
    v->down_y = y;
    v->down_mods = mods;
    /* what a drag would move: the selection if the pointer is on it, else what is under it */
    hold(v, &v->down_node, node_at(v, x, y));
    /* on code that can be read, a drag picks out text (unless left drags pan, or it is a finger, or a move) */
    v->tsel_drag = b_false;
    if (!v->window.left_pans && !v->touch && clicks < 2 && !v->edit_mode && !(mods & VMod_Alt)) {
        u32 l, b;
        if (v->down_node.at != NONE && text_point(v, v->down_node.at, x, y, b_false, &l, &b)) {
            v->tsel_drag = b_true;
            hold(v, &v->tsel_node, v->down_node.at);
            v->tsel_a_line = v->tsel_b_line = l;
            v->tsel_a_byte = v->tsel_b_byte = b;
        } else
            hold(v, &v->tsel_node, NONE);
    }
    if (v->sel.at != NONE && v->down_node.at != NONE && inside(v, v->down_node.at, v->sel.at))
        hold(v, &v->down_node, v->sel.at);
    if (clicks >= 2) {
        u32 at = node_at(v, x, y);
        if (at != NONE && v->ring.on) { /* to read it: on the map */
            select_node(v, at);
            ring_turn(v, b_false, b_true);
            v->down = b_false;
        } else if (at != NONE) {
            f64 spot[2]; /* on a text, the column and the line aimed at */
            f32 fx, fy;
            tilt_unproject_at(v, x, y, stand_z(v, at), &fx, &fy);
            spot[0] = (fx - v->ox) / v->s;
            spot[1] = (fy - v->oy) / v->s;
            go_to_spot(v, at, spot, b_true);
            v->down = b_false;
        }
    }
}

internal void take_mousedown(View *v, u32 button, f32 x, f32 y, u32 clicks, u32 mods) {
    v->mx = x;
    v->my = y;
    v->fling_vx = v->fling_vy = 0; /* a touch stops a gliding map */
    if (!v->ix)
        return;
    if (button == VButton_Back) {
        history_go(v, -1);
        return;
    }
    if (button == VButton_Forward) {
        history_go(v, 1);
        return;
    }
    /* the middle button pans, over anything: nothing is picked or moved */
    if (button == VButton_Middle) {
        v->mid_pan = b_true;
        v->flying = b_false;
        v->zoom_to = 0;
        return;
    }
    if (button == VButton_Right) {
        /* over a panel there is nothing to ask about */
        Hot *over = v->menu_open ? 0 : hot_at(v, x, y);
        if (!over && !v->help && !v->grain_menu && !v->settings_open)
            menu_open_at(v, x, y);
        else
            v->menu_open = b_false;
        return;
    }
    if (button != VButton_Left)
        return;
    if (reader_press(v, hot_at(v, x, y)) || halt_press(v, hot_at(v, x, y)) || link_press(v, hot_at(v, x, y)))
        return; /* (whatever else is open stays as it is) */
    v->down_clicks = clicks;
    v->down_mods = mods;
    editor_click_focus(v, hot_at(v, x, y)); /* the editor keeps the keys while it is what is clicked */
    /* the line keeps the keys while the chat is what is clicked; elsewhere they are the map's again, and the words stay */
    if ((v->editor.open && v->editor.focused) || surface_at(v, x, y) != v->surface.log)
        chat_line_leave(v);
    if (v->talk->chat.menu) {
        Hot *on = hot_at(v, x, y);
        v->talk->chat.menu = on && (on->kind == Hot_ChatMenu || on->kind == Hot_ChatPick);
    }
    if (v->help) {
        Hot *on = hot_at(v, x, y);
        if (on && on->kind == Hot_HelpBar)
            grab_help_bar(v, y);
        else
            v->help = b_false;
        return;
    }
    if (v->pins_open || v->hist_open) {
        Hot *m = hot_at(v, x, y);
        if (m && m->kind == Hot_PinDel) {
            pin_remove(v, m->arg);
        } else if (m && (m->kind == Hot_Pin || m->kind == Hot_Hist))
            list_take(v, m->arg);
        else if (!m || m->kind != Hot_Panel)
            v->pins_open = v->hist_open = b_false;
        return;
    }
    if (v->menu_open) {
        Hot *m = hot_at(v, x, y);
        if (m && m->kind == Hot_Menu)
            menu_do(v, m->arg);
        else
            v->menu_open = b_false;
        return;
    }
    Hot *h = hot_at(v, x, y);
    if (h) {
        click_hot(v, h, x, y);
        return;
    }
    if (v->grain_menu) {
        v->grain_menu = b_false;
        return;
    }
    press_map(v, x, y, clicks, mods);
}

internal void take_mouseup(View *v, u32 button, f32 x, f32 y) {
    if (button == VButton_Middle) {
        v->mid_pan = b_false;
        return;
    }
    TextBox box;
    if (button == VButton_Left && box_with_keys(v, &box))
        box.c->drag = b_false;
    if (button != VButton_Left || !v->down)
        return;
    v->down = b_false;
    if (v->tsel_drag) {
        v->tsel_drag = b_false;
        /* text was picked out: that was all. Only a click: nothing picked, and the click is a click */
        if (v->tsel_a_line != v->tsel_b_line || v->tsel_a_byte != v->tsel_b_byte)
            return;
        hold(v, &v->tsel_node, NONE);
    }
    if (v->mini_drag) {
        v->mini_drag = b_false;
        return;
    }
    if (editor_release(v))
        return;
    if (v->bar_drag) {
        v->bar_drag = b_false;
        return;
    }
    if (v->help_rows.held) {
        v->help_rows.held = b_false;
        return;
    }
    if (v->talk->log.bar_drag) {
        v->talk->log.bar_drag = b_false;
        return;
    }
    if (v->split_drag) {
        v->split_drag = b_false;
        look_keep(v, "split");
        return;
    }
    if (v->moving.at != NONE) {
        drop_moving(v, x, y);
        return;
    }
    if (v->dragged || !v->ix)
        return;
    /* a click. A line of the selection: taken to its far end, which is selected */
    if (v->sel.at != NONE) {
        Link *l = link_at(v, x, y);
        if (l) {
            trail_take(v, l->node); /* a step: its other end is where we are now */
            return;
        }
    }
    u32 at = node_at(v, x, y);
    u32 ref = ref_at(v, at, x, y);
    if (ref != NONE) {
        /* a name in the code, taken to what it names: a step from where it is written */
        Ref *r = &v->ix->refs[ref];
        trail_step(v, at, r->dst, r->type, b_false);
        return;
    }
    if ((v->down_mods & VMod_Shift) && at != NONE) {
        /* Shift: pick one more (or one less) */
        if (!v->multi_count && v->sel.at != NONE && v->sel.at != at)
            hold(v, &v->multi[v->multi_count++], v->sel.at);
        u32 k = 0;
        while (k < v->multi_count && v->multi[k].at != at)
            k++;
        if (k < v->multi_count) {
            v->multi[k] = v->multi[--v->multi_count];
            select_node(v, v->multi_count ? v->multi[v->multi_count - 1].at : NONE);
        } else if (v->multi_count < ArrayCount(v->multi)) {
            hold(v, &v->multi[v->multi_count++], at);
            select_node(v, at);
        }
        char msg[96];
        int n = v->multi_count == 2
                    ? snprintf(msg, sizeof(msg), "%s", TRF("2 selected  \xc2\xb7  w shows the path between them"))
                    : snprintf(msg, sizeof(msg), TRF("%u selected"), v->multi_count);
        if (v->multi_count > 1)
            View_Toast(v, Str8(msg, n), v->now);
        return;
    }
    v->multi_count = 0;
    select_node(v, at == v->sel.at ? NONE : at);
}

void View_Wheel(View *v, f32 x, f32 y, f32 dy, u32 mods, f64 when) {
    if (!v->ix || v->s <= 0)
        return;
    if (v->help && v->help_rows.over > 0) { /* over all of the window, and so is its wheel */
        help_scroll_by(v, -dy * U(v, HELP_ROW) * 2);
        return;
    }
    u32 top = surface_at(v, x, y); /* the wheel is for what lies uppermost: an open menu, and not what is under it */
    /* over a source's stats, too tall for their room: they scroll */
    if (top == v->surface.stats && v->stat_count && v->stats_over > 0 && x >= v->stats_x &&
        x < v->stats_x + v->stats_w && y >= v->stats_y && y < v->stats_y + v->stats_h) {
        v->stats_scroll = Clamp(0, v->stats_scroll - dy * U(v, 21) * 2, v->stats_over);
        return;
    }
    /* over the editor the wheel reads down its page */
    if (editor_wheel(v, x, y, dy, (mods & VMod_Shift) != 0))
        return;
    /* over the log of changes the wheel reads back through it */
    if (log_under(v, x, y)) {
        log_wheel(v, dy);
        return;
    }
    if (chat_menu_under(v, x, y)) {
        chat_menu_scroll(v, -dy * U(v, 40));
        return;
    }
    /* over the panel of the selection, too tall for the window: its lists scroll */
    if (top == v->surface.info && v->info_over > 0 && x >= v->info_x && x < v->info_x + v->info_w && y >= v->info_y &&
        y < v->info_y + v->info_h) {
        v->info_scroll = Clamp(0, v->info_scroll - dy * U(v, 44), v->info_over);
        return;
    }
    Hot *h = hot_at(v, x, y);
    if (h && h->kind != Hot_Mini)
        return;
    if (!h && !(mods & VMod_Ctrl) && read_wheel(v, dy, when))
        return;
    f64 min_s = whole_scale(v) * 0.3, max_s = nearest_scale(v);
    /* notches add up while the glide is still on its way */
    f64 from = v->zoom_to > 0 ? v->zoom_to : v->s;
    v->zoom_to = Clamp(min_s, from * exp(dy * 0.2), max_s);
    tilt_unproject(v, x, y, &x, &y); /* about the map point under the pointer */
    v->zoom_x = x;
    v->zoom_y = y;
    v->flying = b_false;
}

#define WHEEL_APART  0.4 /* seconds: fingers that were lifted may come back as another hand on the wheel */
#define WHEEL_UNSURE 16  /* a wheel in eighths, after fingers: so many steps, two notches, tell it */

internal b32 wheel_step_is_whole(f32 d) {
    f32 eighths = d * 8;
    return fabsf(eighths - roundf(eighths)) <= 0.001f;
}

b32 View_WheelIsPad(WheelKind *k, u32 device, f32 dx, f32 dy, f64 when) {
    b32 apart = when - k->when > WHEEL_APART;
    if (device != k->device)
        *k = (WheelKind){ .device = device };
    k->when = when;
    if (!wheel_step_is_whole(dx) || !wheel_step_is_whole(dy)) {
        k->pad = b_true;
        k->unsure = 0;
    } else if (k->pad) {
        /* a whole notch after a pause is a wheel's: fingers begin slower */
        f32 most = Max(fabsf(dx), fabsf(dy));
        if (++k->unsure >= WHEEL_UNSURE || (apart && most >= 1 && most == roundf(most)))
            k->pad = b_false;
    }
    return k->pad;
}

b32 View_WheelFinger(View *v, f32 x, f32 y, f32 px) {
    if (v->ix && v->help && v->help_rows.over > 0) {
        help_scroll_by(v, -px);
        return b_true;
    }
    if (!v->ix || !log_under(v, x, y))
        return b_false;
    log_scroll_by(v, -px);
    return b_true;
}

void View_ZoomBy(View *v, f32 x, f32 y, f64 factor) {
    if (!v->ix || v->s <= 0 || factor <= 0)
        return;
    f64 min_s = whole_scale(v) * 0.3, max_s = nearest_scale(v);
    f64 s = Clamp(min_s, v->s * factor, max_s), k = s / v->s;
    v->ox = x - (x - v->ox) * k;
    v->oy = y - (y - v->oy) * k;
    v->s = s;
    v->zoom_to = 0;
    v->flying = b_false;
}

void View_PanBy(View *v, f32 dx, f32 dy) {
    v->ox += dx;
    v->oy += dy;
    v->flying = b_false;
}

void View_MouseCancel(View *v) {
    v->surface.held.spot = b_false;
    v->down = b_false;
    v->dragged = b_false;
    v->mini_drag = b_false;
    v->bar_drag = b_false;
    v->help_rows.held = b_false;
    v->split_drag = b_false;
    v->talk->log.bar_drag = b_false;
    editor_let_go(v);
    hold(v, &v->moving, NONE);
}

internal void edit_selection(View *v) {
    if (!can_here(v, Source_Files))
        return;
    u32 i = v->sel.at != NONE ? v->sel.at : v->hover.at;
    if (i == NONE)
        return;
    u32 f = v->file_of[i];
    if (f == NONE) {
        View_Toast(v, TR("select a file, or something in a file"), v->now);
        return;
    }
    command(v, VCmd_Edit, N(v, f)->id, N(v, i)->line0 ? N(v, i)->line0 : 1, Str8(0, 0));
}

internal void start_rename(View *v) {
    if (!can_here(v, Source_Rename))
        return;
    u32 i = v->sel.at;
    if (i == NONE) {
        View_Toast(v, TR("select something to rename first"), v->now);
        return;
    }
    Node *n = N(v, i);
    if (!n->name.size || n->parent == NONE) {
        View_Toast(v, TR("this can't be renamed"), v->now);
        return;
    }
    v->searching = b_true;
    v->prompt = Prompt_Rename;
    hold(v, &v->prompt_node, i);
    v->query_len = (u32)Min(n->name.size, sizeof(v->query));
    MemCopy(v->query, n->name.str, v->query_len);
    TextBox b = query_box(v);
    box_anew(&b);
    v->hit_count = 0;
}

/* a key while the list of pins or of places looked at is open */
internal void list_key(View *v, u32 key, u32 mods) {
    u32 rows[24];
    u32 count = list_rows(v, rows, ArrayCount(rows));
    switch (key) {
    case VKey_Escape:
        v->hist_open = v->pins_open = b_false;
        break;
    case VKey_Enter:
        if (v->list_at < count)
            list_take(v, rows[v->list_at]);
        break;
    case VKey_Down:
    case VKey_Tab:
        if (count)
            v->list_at = (v->list_at + 1) % count;
        break;
    case VKey_Up:
        if (count)
            v->list_at = (v->list_at + count - 1) % count;
        break;
    case VKey_Delete: /* (in what is typed there is Backspace) */
        if (v->pins_open && v->list_at < count)
            pin_remove(v, rows[v->list_at]);
        break;
    default: {
        TextBox b = list_box(v);
        if (box_key(v, &b, key, mods) == Box_Changed)
            v->list_at = 0;
    } break;
    }
}

/* Enter in the box at the top: what was typed is taken, as the prompt says */
internal void prompt_enter(View *v) {
    String8 typed = Str8(v->query, v->query_len);
    b32 has_node = v->prompt_node.at != NONE && v->prompt_node.at < v->ix->node_count;
    if (v->prompt == Prompt_Search && hit_awaited(v))
        return;
    v->searching = b_false;
    switch (v->prompt) {
    case Prompt_Search:
        hit_pick(v, v->hit_at);
        break;
    case Prompt_Note:
        if (has_node)
            pin_set(v, v->prompt_node.at, typed, b_false);
        break;
    case Prompt_Setting: {
        String8 key = Str8(v->settings[v->setting_at].key, v->settings[v->setting_at].key_len);
        command(v, VCmd_Setting, key, 1, typed);
    } break;
    case Prompt_Rename:
        if (typed.size && has_node)
            op_send(v, "rename", v->prompt_node.at, typed, Str8(0, 0), b_false, 0, 0);
        break;
    default: { /* a new file, in the directory the prompt was opened on */
        if (!typed.size || !has_node)
            break;
        u8 buf[900];
        String8 d = prompt_dir(v);
        int len = snprintf((char *)buf, sizeof(buf), "new\tfile\t%.*s%s%.*s", (int)Min(d.size, 500), (char *)d.str,
                           d.size ? "/" : "", (int)typed.size, (char *)typed.str);
        command(v, VCmd_Op, Str8(0, 0), 0, Str8(buf, len));
    } break;
    }
}

/* a key while the box at the top is typed into (a search, a name, a note, a setting) */
internal void prompt_key(View *v, u32 key, u32 mods) {
    switch (key) {
    case VKey_Escape:
        v->searching = b_false;
        break;
    case VKey_Enter:
        prompt_enter(v);
        break;
    case VKey_Down:
    case VKey_Tab:
        hit_step(v, b_true);
        break;
    case VKey_Up:
        hit_step(v, b_false);
        break;
    default: {
        TextBox b = query_box(v);
        if (box_key(v, &b, key, mods) == Box_Changed && v->prompt == Prompt_Search)
            run_search(v);
    } break;
    }
}

/* Esc on the map: what is most in the way goes first */
internal void map_escape(View *v) {
    if (v->tsel_node.at != NONE)
        hold(v, &v->tsel_node, NONE); /* the text picked out */
    else if (v->moving.at != NONE) {
        hold(v, &v->moving, NONE);
        hold(v, &v->drop, NONE);
        v->down = b_false;
    } else if (v->edit_mode)
        v->edit_mode = b_false;
    else {
        v->multi_count = 0;
        select_node(v, NONE);
    }
}

internal void remove_selection(View *v) {
    if (!can_here(v, Source_Remove))
        return;
    if (v->sel.at == NONE)
        View_Toast(v, TR("select something to remove first"), v->now);
    else if (v->multi_count > 1)
        op_send_all(v, "remove", v->sel.at, Str8(0, 0), Str8(0, 0), b_false, 0, 0);
    else if (N(v, v->sel.at)->parent != NONE)
        op_send(v, "remove", v->sel.at, Str8(0, 0), Str8(0, 0), b_false, 0, 0);
}

/* a letter with Ctrl held, on the map */
internal void map_ctrl_key(View *v, u32 key, u32 mods) {
    switch (key) {
    case 'c':
        text_copy(v);
        break;
    case 'v':
        ask(v, VCmd_Paste);
        break;
    case 'z':
        ask(v, (mods & VMod_Shift) ? VCmd_Redo : VCmd_Undo);
        break;
    case 'y':
        ask(v, VCmd_Redo);
        break;
    case 'p':
        search_open(v);
        break;
    case 'f': /* where there is an editor, in it */
        if (!editor_find_asked(v))
            search_open(v);
        break;
    case 'o':
        ask(v, VCmd_OpenProject);
        break;
    case 'w':
        ask(v, VCmd_CloseProject);
        break;
    case 'q':
        ask(v, VCmd_Quit);
        break;
    default:
        break;
    }
}

/* a key on the map itself, nothing else open */
internal void map_key(View *v, u32 key, u32 mods) {
    f32 step = U(v, 120);
    b32 alt = (mods & VMod_Alt) != 0;
    if (key >= 'a' && key <= 'z') {
        if (mods & VMod_Ctrl)
            map_ctrl_key(v, key, mods);
        return;
    }
    switch (key) {
    case VKey_Escape:
        map_escape(v);
        break;
    case VKey_Delete:
        remove_selection(v);
        break;
    case VKey_F2:
        start_rename(v);
        break;
    case VKey_Tab:
        if (v->ring.asked)
            View_Toast(v, TR(RING_NO_MOVES), v->now);
        else if (can_here(v, Source_Move))
            v->edit_mode = !v->edit_mode;
        break;
    case VKey_Backspace: {
        /* on a trail, a step back along it, and from its start to before it; else back in the history */
        b32 forward = (mods & VMod_Shift) != 0;
        if (forward || !trail_on(v))
            history_go(v, forward ? 1 : -1);
        else if (!trail_back(v))
            trail_leave(v);
    } break;
    case VKey_Left:
        if (alt)
            history_go(v, -1);
        else
            v->ox += step;
        break;
    case VKey_Right:
        if (alt)
            history_go(v, 1);
        else
            v->ox -= step;
        break;
    case VKey_Up:
        v->oy += step;
        break;
    case VKey_Down:
        v->oy -= step;
        break;
    case VKey_Home:
        show_all(v);
        break;
    case VKey_Enter:
        if (v->sel.at != NONE && v->ring.on) {
            ring_turn(v, b_false, b_true);
        } else if (v->sel.at != NONE) {
            Camera was = camera_goal(v);
            look_at(v, v->sel.at, 0, b_true);
            history_viewed(v, was);
        }
        break;
    case VKey_F5:
        ask(v, VCmd_Rescan);
        break;
    default:
        break;
    }
}

b32 View_Button(View *v, u32 k, u32 *kind, u32 *nth, f32 *x, f32 *y) {
    u32 seen = 0, of_kind[Hot_COUNT] = { 0 };
    for (u32 i = 0; i < v->hot_count; i++) {
        Hot *h = &v->hot[i];
        *x = h->x + h->w / 2;
        *y = h->y + h->h / 2;
        /* (nothing may lie over it) */
        b32 inside = *x >= 0 && *y >= 0 && *x < v->full_w && *y < v->full_h;
        if (!inside || hot_at(v, *x, *y) != h || h->kind == Hot_Panel)
            continue;
        *kind = h->kind;
        *nth = of_kind[h->kind]++;
        if (seen++ == k)
            return b_true;
    }
    return b_false;
}

/* A key goes to whoever has the keys: the editor when it has focus and
 * nothing else is open, then what is open over the map, then the map */
internal void take_key(View *v, u32 key, u32 mods) {
    if (!v->ix)
        return;
    b32 other =
        v->searching || v->pins_open || v->hist_open || v->menu_open || v->grain_menu || v->help || v->settings_open;
    if (!other && key != VKey_F5 && chat_key(v, key, mods))
        return;
    if (!other && editor_key(v, key, mods))
        return;
    if (v->grain_menu) {
        if (key == VKey_Escape)
            v->grain_menu = b_false;
        return;
    }
    /* help and the menu close on any key, and Esc does no more than that. Help that is too tall is scrolled by some */
    if (v->help && help_key(v, key))
        return;
    if (v->help) {
        v->help = b_false;
        if (key == VKey_Escape)
            return;
    }
    if (v->menu_open) {
        v->menu_open = b_false;
        if (key == VKey_Escape)
            return;
    }
    if (v->hist_open || v->pins_open) {
        list_key(v, key, mods);
        return;
    }
    if (v->settings_open && !v->searching && key == VKey_Escape) {
        v->settings_open = b_false;
        return;
    }
    if (v->searching) {
        prompt_key(v, key, mods);
        return;
    }
    map_key(v, key, mods);
}

/* typed text put into a box of one line, what is not a letter left out */
internal void type_into(View *v, TextBox *b, String8 s) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 in = Str8(PushArrayNoZero(t.arena, u8, s.size + 1), 0);
    usize room = b->room - (*b->len - box_picked(b).size);
    for (usize i = 0; i < s.size;) {
        /* a character whole, or not at all: a paste can be longer than the box */
        usize next = i + 1;
        while (next < s.size && (s.str[next] & 0xc0) == 0x80)
            next++;
        if (in.size + (next - i) > room)
            break;
        if (s.str[i] >= 0x20) {
            MemCopy(in.str + in.size, s.str + i, next - i);
            in.size += next - i;
        }
        i = next;
    }
    if (in.size)
        box_put(v, b, in, b_true);
    ScratchRelease(t);
}

/* a letter while the menu of grains is open: one by its number or first letter; anything else closes it */
internal void grain_menu_char(View *v, u8 c) {
    u32 which = c >= '1' && c <= '9' ? (u32)(c - '1') : ~0u;
    for (u32 i = 0; i < v->grain_count && which == ~0u; i++)
        if (v->grains[i].str[0] == c)
            which = i;
    pick_grain(v, which);
}

/* c: to what changed while the map was open, one after another; else to what is not committed */
internal void visit_change(View *v) {
    if (v->recent_count) {
        go_to(v, v->recent[v->recent_at % v->recent_count], b_true);
        v->recent_at++;
    } else if (v->pending_count) {
        go_to(v, v->pending[v->pending_at % v->pending_count], b_true);
        v->pending_at++;
    } else
        View_Toast(v, TR("no changes"), v->now);
}

/* a letter on the map itself: its shortcuts (? lists them) */
internal void map_char(View *v, u8 c) {
    switch (c) {
    case '/':
        search_open(v);
        break;
    case 'm':
        if (v->ring.asked)
            View_Toast(v, TR(RING_NO_MOVES), v->now);
        else if (can_here(v, Source_Move))
            v->edit_mode = !v->edit_mode;
        break;
    case 'r':
        start_rename(v);
        break;
    case 'n':
        if (can_here(v, Source_New))
            new_file_prompt(v, v->sel.at != NONE ? v->sel.at : v->ix->root);
        break;
    case 'u':
        ask(v, VCmd_Undo);
        break;
    case 'o':
        editor_toggle(v);
        break;
    case 'g':
        v->grain_menu = b_true;
        break;
    case 'G':
        if (can_here(v, Source_Files))
            ask(v, VCmd_Group);
        break;
    case 'l':
        if (can_here(v, Source_Files))
            ask(v, VCmd_Label);
        break;
    case '0':
        show_all(v);
        break;
    case '+':
    case '=':
        View_Zoom(v, 1.3);
        break;
    case '-':
        View_Zoom(v, 1 / 1.3);
        break;
    case '?':
        help_open(v);
        break;
    case '\\':
        panels_toggle(v);
        break;
    case ',':
        v->settings_open = !v->settings_open;
        break;
    case 'h':
        list_open(v, b_false);
        break;
    case 's': /* near the hand; again on a pinned place takes the pin away */
        pin_toggle(v, v->sel.at);
        break;
    case 'p':
        list_open(v, b_true);
        break;
    case '[':
        history_go(v, -1);
        break;
    case ']':
        history_go(v, 1);
        break;
    case 'w':
        /* with a trail and no second place picked: all of the trail in sight */
        if (v->multi_count == 2 || !trail_fit(v))
            show_way(v);
        break;
    case 'j':
        step_use(v, 1);
        break;
    case 'k':
        step_use(v, -1);
        break;
    case 'a':
        v->reach = !v->reach;
        select_node(v, v->sel.at);
        View_Toast(v, v->reach ? TR("all links, indirect too") : TR("direct links only"), v->now);
        break;
    case 'e':
        edit_selection(v);
        break;
    case 'x':
        ask(v, VCmd_Export);
        break;
    case 't':
        ask(v, VCmd_Dark);
        break;
    case 'T':
        trail_only_toggle(v);
        break;
    case 'L':
        if (v->ring.asked)
            View_Toast(v, TR(RING_ALL_LINKS), v->now);
        else
            all_links_toggle(v);
        break;
    case ' ':
        pause_turned(v);
        break;
    case 'f':
        v->look.follow = !v->look.follow;
        look_keep(v, "follow");
        View_Toast(v, v->look.follow ? TR("following changes") : TR("stopped following"), v->now);
        break;
    case 'i':
        chat_begin(v);
        break;
    case 'F':
        ask(v, VCmd_Fullscreen);
        break;
    case 'c':
        visit_change(v);
        break;
    default:
        break;
    }
}

/* Typed text goes to the box being typed into, if one is; else, a letter
 * at a time, to whoever has the keys (as View_Key) */
internal void take_text(View *v, String8 s) {
    if (!v->ix)
        return;
    if (v->searching) {
        TextBox b = query_box(v);
        type_into(v, &b, s);
        if (v->prompt == Prompt_Search)
            run_search(v);
        return;
    }
    if (v->pins_open || v->hist_open) {
        TextBox b = list_box(v);
        type_into(v, &b, s);
        v->list_at = 0;
        return;
    }
    if (!v->help && !v->grain_menu && chat_text(v, s, b_true))
        return;
    if (editor_value_text(v, s) || editor_find_text(v, s))
        return;
    if (s.size != 1)
        return;
    u8 c = s.str[0];
    /* (these are over the editor, too) */
    if (v->help) {
        v->help = b_false;
        return;
    }
    if (v->grain_menu) {
        grain_menu_char(v, c);
        return;
    }
    if (editor_char(v, c))
        return;
    map_char(v, c);
}

/* the first line of a text that has something to read in it; empty if none has */
internal String8 first_line_with_text(String8 s) {
    while (s.size) {
        String8 line = Str8Trim(Str8Eat(&s, '\n'));
        for (usize i = 0; i < line.size; i++)
            if (line.str[i] > ' ')
                return line;
    }
    return Str8(0, 0);
}

/* are the keys the map's: nothing is over it that takes them? */
internal b32 map_has_keys(View *v) {
    b32 editor = v->editor.open && v->editor.focused;
    b32 list = v->pins_open || v->hist_open || v->grain_menu;
    return !editor && !list && !v->menu_open && !v->help && !v->settings_open;
}

/* the end of a line that came along with it, as from a terminal, is no part of what was copied */
internal String8 line_without_end(String8 s) {
    if (s.size && s.str[s.size - 1] == '\n')
        s.size--;
    if (s.size && s.str[s.size - 1] == '\r')
        s.size--;
    return s;
}

/* a box has other words in it: who it is for hears of that */
internal void box_typed(View *v, TextBox const *b) {
    if (b->text == v->query && v->prompt == Prompt_Search)
        run_search(v);
    else if (b->text == v->list_query)
        v->list_at = 0;
    else if (b->text == v->editor.find.words)
        find_changed(v);
    else if (b->text == v->editor.cell.value)
        v->editor.cell.why_len = 0;
}

/* What is on the clipboard, whole or not at all, and if not, why; on the map itself into a search opened for it. What is
 * only looked for is one line, the first with something in it: a name copied from elsewhere often brings the end of its
 * line along, or lines after it. What is written somewhere (a value, a name, a note) is what was copied, or nothing */
void View_Paste(View *v, String8 s) {
    if (!v->ix)
        return;
    if (v->talk->chat.typing && !v->searching) {
        chat_text(v, s, b_false);
        return;
    }
    TextBox b;
    b32 open = box_with_keys(v, &b), looks = !open || b.text != v->editor.cell.value;
    if (open && v->searching)
        looks = v->prompt == Prompt_Search;
    if (!open && !map_has_keys(v))
        return;
    ArenaTemp t = ScratchGet(0, 0);
    String8 in = looks ? Str8Copy(t.arena, first_line_with_text(s)) : line_without_end(s);
    char const *why = 0;
    if (looks) { /* a tab was between two words: a space is, too */
        for (usize i = 0; i < in.size; i++)
            in.str[i] = in.str[i] < 0x20 ? ' ' : in.str[i];
    } else {
        for (usize i = 0; i < in.size && !why; i++)
            why = in.str[i] < 0x20 ? TRF("what was copied has several lines, or tabs: nothing was added") : 0;
    }
    if (in.size && !why) {
        if (!open) {
            search_open(v);
            b = query_box(v);
        }
        if (box_put(v, &b, in, b_false))
            box_typed(v, &b);
        else
            why = TRF("too long for this box: nothing was added");
    }
    if (why)
        View_ToastBad(v, Str8C(why), v->now);
    ScratchRelease(t);
}

String8 View_Typed(View *v) {
    return v->searching ? Str8(v->query, v->query_len) : Str8(0, 0);
}

/* ---- what the user does, told by the application ----
 * Each of these may select something: then that is what goes along with the
 * words in the chat's line, if there are any (chat_about) */

internal void user_selects(View *v, u32 was) {
    if (v->ix && v->sel.at != was)
        chat_place_settle(v);
}

void View_MouseDown(View *v, u32 button, f32 x, f32 y, u32 clicks, u32 mods) {
    u32 was = v->sel.at;
    Hot *on = button == VButton_Left ? hot_at(v, x, y) : 0;
    v->surface.held = on ? *on : (Hot){ 0 };
    take_mousedown(v, button, x, y, clicks, mods);
    user_selects(v, was);
}

void View_MouseUp(View *v, u32 button, f32 x, f32 y) {
    u32 was = v->sel.at;
    v->surface.held.spot = b_false;
    take_mouseup(v, button, x, y);
    user_selects(v, was);
}

void View_Key(View *v, u32 key, u32 mods) {
    u32 was = v->sel.at;
    take_key(v, key, mods);
    user_selects(v, was);
}

void View_Text(View *v, String8 s) {
    u32 was = v->sel.at;
    take_text(v, s);
    user_selects(v, was);
}
