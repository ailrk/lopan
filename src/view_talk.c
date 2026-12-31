/*
 * What the maps of a window know of each other: nothing but this. The log, the chat and who asks to read a map are the window's
 * (Talk), and stand on the map in front, whichever that is. What they need of the others stands in the talk as values, a row for
 * each map, which that map alone writes (View_Tell). And what one wants of another, as to go to a place that was clicked in the
 * log, is a command with that one's number: the window hands it on (hand_on, View_Handed) right after the click,
 * whatever this map's program is at, and says nothing if that one is closed.
 *
 * So no function here has two Views, and none gets from one to another (tests/maps-source.py, tests/maps-apart.py). What two maps show of the same thing goes
 * another way: by what their programs say (app_links.c, docs/remote.md).
 *
 * Part of view.c: included there, in this place, and not compiled by itself (it uses what comes before it in that file).
 */

void Talk_Show(Talk *talk, MapNo front, MapNo beside, MapNo works) {
    for (u32 k = 0; k < talk->map_count; k++)
        talk->maps[k].seen = talk->maps[k].no == front || talk->maps[k].no == beside;
    if (talk->works != works)
        talk->chat.menu = talk->chat.typing = b_false; /* (the words stay) */
    talk->front = front;
    talk->works = works;
}

internal MapSaid *said_by(Talk *talk, MapNo no) {
    for (u32 k = 0; k < talk->map_count; k++)
        if (talk->maps[k].no == no)
            return &talk->maps[k];
    return 0;
}

void View_Tell(View *v) {
    MapSaid *said = said_by(v->talk, v->no);
    said->follow = v->look.follow;
    Node *sel = v->ix && v->sel.at != NONE ? N(v, v->sel.at) : 0;
    b32 whole = !sel || sel->parent == NONE || sel->id.size > sizeof(said->sel);
    said->sel_len = whole ? 0 : (u32)sel->id.size;
    if (said->sel_len)
        MemCopy(said->sel, sel->id.str, said->sel_len);
    said->reader_count = v->reader_count;
    MemCopy(said->readers, v->readers, sizeof(v->readers[0]) * v->reader_count);
    said->place_len = v->place_len;
    MemCopy(said->place, v->place, v->place_len);
    said->program_len = v->program_len;
    MemCopy(said->program, v->program, v->program_len);
}

/* What the map of that number says of itself; 0: it is closed. Of this one, how it is now */
internal MapSaid const *map_said(View *v, MapNo no) {
    if (no == v->no)
        View_Tell(v);
    return said_by(v->talk, no);
}

/* Something is asked of a map: of this one, it is done; of another one, the window hands it on */
internal void hand_on(View *v, MapNo to, ViewCmdKind kind, u64 number, u32 line, String8 text) {
    if (to == v->no) {
        View_Handed(v, &(ViewCmd){ .kind = kind, .map = to, .number = number, .line = line, .text = text }, v->now);
        return;
    }
    command_to(v, to, kind, Str8(0, 0), line, text)->number = number;
}

/* the keys go to the chat: what was typed into here lets go of them. What stands there stays */
internal void keys_let_go(View *v) {
    v->searching = b_false;
    v->editor.focused = b_false;
}

void View_Handed(View *v, ViewCmd const *c, f64 now) {
    v->now = now;
    switch (c->kind) {
    case VCmd_ShowMap:
        log_goes(v, (LogGoal)c->line, c->text);
        break;
    case VCmd_KeysToChat:
        keys_let_go(v);
        break;
    case VCmd_PanelsBack:
        if (v->look.panels_hidden)
            panels_toggle(v);
        break;
    case VCmd_ToastOn:
        View_Toast(v, c->text, now);
        break;
    case VCmd_ReaderAnswer:
        reader_answer(v, c->number, (ReadMay)c->line);
        break;
    case VCmd_ChatReads:
        chat_reads_click(v);
        break;
    default:
        break;
    }
}
