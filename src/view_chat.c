/*
 * The chat: the log with a line at its foot, to write in to one agent's
 * session. Which one the user says; the log then has that session's words,
 * and the others are a number. lopan never goes to another by itself, also
 * not when that one ends.
 *
 * A session that works takes what comes in from outside for no order of the
 * user's. So a message waits here until the session rests, one at a time and
 * in the order they were written, and can be taken back so long. It counts as
 * sent only when the session shows that it has it: by a prompt with its
 * number (a hook says so), or by an answer. Until then its words stay here.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

#define CHAT_SIGN_SECONDS 10  /* given to a session, and no sign of it for so long: that is said */
#define CHAT_BUSY_SECONDS 300 /* it may have been stopped (Esc), of which nobody hears: it can be sent all the same */
#define CHAT_LINES        5   /* the line to write in grows to so many */

internal b32 chat_on(View *v) {
    return v->chat.to.id_len != 0;
}

/* is there somebody who would get what is written? */
internal b32 chat_writes(View *v) {
    return chat_on(v) && !v->chat.ended;
}

/* is there anything of it to be seen: a session to write to, or one that could be? */
internal b32 chat_any(View *v) {
    return chat_on(v) || v->chat.count || v->chat.wait_count;
}

internal b32 log_shown(View *v) {
    return v->follow || chat_on(v) || v->chat.menu;
}

internal void chat_clear(View *v) {
    MemZero(&v->chat, sizeof(v->chat));
}

/* as the user named it; else who it is, and the beginning of its number */
internal String8 chat_name(ChatSession const *s) {
    return Str8((u8 *)s->name, s->name_len);
}

internal b32 chat_is(ChatSession const *s, u8 const *id, u32 len) {
    return s->id_len == len && MemMatch(s->id, id, len);
}

internal ChatSession *chat_find(View *v, u8 const *id, u32 len) {
    for (u32 k = 0; k < v->chat.count; k++)
        if (chat_is(&v->chat.all[k], id, len))
            return &v->chat.all[k];
    return 0;
}

/* ---- what of the log is shown ---- */

/* another session's words, while one is written to */
internal b32 chat_hides(View *v, LogEntry const *e) {
    return chat_on(v) && e->kind != Log_Change && e->session && e->session != v->chat.to.hash;
}

/* the session's own name for what it says, when it is the one written to */
internal String8 chat_says(View *v, LogEntry *e) {
    b32 its = chat_on(v) && (e->kind == Log_Say || e->kind == Log_Act) && e->session == v->chat.to.hash;
    return its ? chat_name(&v->chat.to) : e->who;
}

/* ---- what comes from the sessions ---- */

internal void chat_wait_drop(View *v, u32 k) {
    Chat *c = &v->chat;
    c->wait_count--;
    for (; k < c->wait_count; k++)
        c->waits[k] = c->waits[k + 1];
}

/* The session has it: from here on it is in the log, as the user's own words */
internal b32 chat_taken(View *v, u64 number, u64 session, f64 now) {
    Chat *c = &v->chat;
    for (u32 k = 0; number && k < c->wait_count; k++) {
        ChatMsg *m = &c->waits[k];
        if (m->number != number)
            continue;
        LogEntry *e = log_push(v, Log_Prompt, Str8Lit("you"), session, Str8(m->place, m->place_len),
                               Str8(m->text, m->text_len), now);
        e->number = number;
        chat_wait_drop(v, k);
        return b_true;
    }
    return b_false;
}

/* What a hook says was asked, when it was asked here: the message in its
 * wrapping, <channel source="lopan" number="N" ...>. Its number, and the words */
internal u64 chat_unwrap(String8 *text) {
    String8 s = Str8Trim(*text), head = Str8Lit("<channel source=\"lopan\""), end = Str8Lit("</channel>");
    if (!Str8HasPrefix(s, head))
        return 0;
    usize close = Str8FindByte(s, '>');
    if (close == STR8_NOT_FOUND)
        return 0;
    String8 tag = Str8Prefix(s, close), number = Str8Lit(" number=\"");
    u64 n = 0;
    for (usize i = 0; i + number.size < tag.size && !n; i++)
        if (MemMatch(tag.str + i, number.str, number.size)) {
            String8 rest = Str8Skip(tag, i + number.size);
            n = Str8ToU64(Str8Eat(&rest, '"'), 10);
        }
    s = Str8Skip(s, close + 1);
    if (s.size >= end.size && MemMatch(s.str + s.size - end.size, end.str, end.size))
        s.size -= end.size;
    *text = Str8Trim(s);
    return n;
}

/* The words a session ends its turn with, when it has answered in that turn
 * already: they mostly say the same again. Kept with the answer, a click away */
internal b32 chat_same_turn(View *v, u64 session, String8 text) {
    for (LogNo no = v->log.next; session && no-- > v->log.first;) {
        LogEntry *e = log_entry(v, no);
        if (e->session != session || e->kind == Log_Act || e->kind == Log_Change)
            continue;
        if (e->kind != Log_Say)
            return b_false;
        if (!e->number)
            continue;
        log_tidy(v);
        usize was = e->text.size;
        log_text_add(v, e, text);
        String8 more = Str8Trim(Str8Skip(e->text, Min(e->text.size, was + 2)));
        if (Str8Match(more, Str8Trim(Str8Prefix(e->text, was)))) {
            v->log.live -= 2 * (e->text.size - was);
            e->text.size = was; /* the same words */
            return b_true;
        }
        if (!e->first)
            e->first = was;
        log_links(v, e, was);
        return b_true;
    }
    return b_false;
}

/* who said something: for the number of the others, and the list */
internal void chat_heard(View *v, String8 from, u64 session, String8 text) {
    Chat *c = &v->chat;
    if (!session)
        return;
    for (u32 k = 0; k < c->count; k++)
        if (c->all[k].hash == session) {
            ChatSession *s = &c->all[k];
            s->last_len = (u32)text_cut(text, sizeof(s->last));
            MemCopy(s->last, text.str, s->last_len);
            for (u32 i = 0; i < s->last_len; i++)
                if (s->last[i] < ' ')
                    s->last[i] = ' ';
            s->unread += chat_on(v) && !chat_is(&c->to, s->id, s->id_len);
            return;
        }
    for (u32 k = 0; k < c->other_count; k++)
        if (c->others[k].hash == session)
            return;
    if (c->other_count == ArrayCount(c->others))
        MemMove(c->others, c->others + 1, sizeof(c->others[0]) * --c->other_count);
    c->others[c->other_count].hash = session;
    c->others[c->other_count].name_len = (u32)text_cut(from, sizeof(c->others[0].name));
    MemCopy(c->others[c->other_count].name, from.str, c->others[c->other_count].name_len);
    c->other_count++;
}

/* ---- the sessions there are ---- */

internal ChatDoes chat_does(String8 state) {
    return Str8Match(state, Str8Lit("rests"))   ? Chat_Rests
           : Str8Match(state, Str8Lit("works")) ? Chat_Works
           : Str8Match(state, Str8Lit("asks"))  ? Chat_Asks
                                                : Chat_Unknown;
}

/* would it take a message now, as one of the user's? */
internal b32 chat_free(ChatSession const *s) {
    return s->does == Chat_Rests && !s->handed;
}

/* line: as VCmd_Write has it */
internal void chat_give(View *v, ChatMsg *m, u32 line) {
    ViewCmd *c = command(v, VCmd_Write, Str8(m->box, m->box_len), line, Str8(m->text, m->text_len));
    c->key = Str8Copy(v->cmd_arena, Str8(m->place, m->place_len));
    c->number = m->number;
    if (!m->sent)
        m->sent_at = v->now;
    m->sent = b_true;
}

/* the first that waits for a session goes when that is free, the next when that one has been taken */
internal void chat_give_next(View *v) {
    Chat *c = &v->chat;
    for (u32 k = 0; k < c->wait_count; k++) {
        ChatMsg *m = &c->waits[k];
        b32 first = b_true;
        for (u32 j = 0; j < k; j++)
            first &= !(c->waits[j].box_len == m->box_len && MemMatch(c->waits[j].box, m->box, m->box_len));
        ChatSession *s = chat_find(v, m->box, m->box_len);
        if (!first || m->sent || m->failed || !s || !chat_free(s))
            continue;
        s->handed = b_true;
        s->handed_at = s->since;
        chat_give(v, m, 0);
    }
}

void View_SetSessions(View *v, AgentSession const *all, u32 count, u32 left_out, u64 unix_now, u64 number) {
    Chat *c = &v->chat;
    if (!v->ix)
        return;
    c->unix_now = unix_now;
    c->next_number = number;
    c->left_out = left_out;
    ArenaTemp t = ScratchGet(0, 0);
    ChatSession *was = PushArray(t.arena, ChatSession, ArrayCount(c->all));
    u32 was_count = c->count;
    MemCopy(was, c->all, sizeof(c->all));
    c->count = 0;
    for (u32 k = 0; k < count && c->count < ArrayCount(c->all); k++) {
        AgentSession const *a = &all[k];
        if (a->why_not.size)
            continue; /* (not shown yet) */
        ChatSession s = { 0 };
        for (u32 j = 0; j < was_count; j++)
            if (chat_is(&was[j], a->id.str, (u32)a->id.size))
                s = was[j];
        u64 hash = a->session.size ? Str8Hash(a->session) : 0;
        /* cleared, it has another number, and is the same to the user */
        if (s.hash && s.hash != hash)
            log_session_is(v, s.hash, hash);
        s.hash = hash;
        s.id_len = (u32)Min(a->id.size, sizeof(s.id));
        MemCopy(s.id, a->id.str, s.id_len);
        String8 name = a->name.size
                           ? a->name
                           : Str8F(t.arena, "%.*s %.*s", Str8Expand(a->from), Str8Expand(Str8Prefix(a->session, 4)));
        s.name_len = (u32)text_cut(name, sizeof(s.name));
        MemCopy(s.name, name.str, s.name_len);
        s.does = chat_does(a->state);
        s.since = a->since;
        if (s.handed && (s.does != Chat_Rests || s.since != s.handed_at))
            s.handed = b_false; /* its turn began */
        c->all[c->count++] = s;
        /* it can be written to after all: heard before its mailbox was seen */
        for (u32 j = 0; j < c->other_count; j++)
            if (c->others[j].hash == hash) {
                c->other_count--;
                MemMove(&c->others[j], &c->others[j + 1], sizeof(c->others[0]) * (c->other_count - j));
                break;
            }
    }
    ScratchRelease(t);
    if (chat_on(v)) {
        ChatSession *to = chat_find(v, c->to.id, c->to.id_len);
        c->ended = !to;
        if (to)
            c->to = *to;
    }
    chat_give_next(v);
}

internal ChatMsg *chat_msg(View *v, u64 number) {
    for (u32 k = 0; number && k < v->chat.wait_count; k++)
        if (v->chat.waits[k].number == number)
            return &v->chat.waits[k];
    return 0;
}

void View_NotWritten(View *v, u64 number) {
    ChatMsg *m = chat_msg(v, number);
    if (!m)
        return;
    ChatSession *s = chat_find(v, m->box, m->box_len);
    if (s)
        s->handed = b_false; /* it was given nothing */
    m->sent = b_false;
    m->failed = b_true;
    m->back = Back_No;
}

/* its words into the line again, before what stands there */
internal b32 chat_words_back(View *v, ChatMsg const *m) {
    Chat *c = &v->chat;
    u32 more = m->text_len + (c->text_len ? 1 : 0);
    if (c->text_len + more > sizeof(c->text))
        return b_false;
    MemMove(c->text + more, c->text, c->text_len);
    if (c->text_len) {
        c->text[m->text_len] = '\n';
    } else {
        c->place_len = m->place_len; /* and what they were about */
        MemCopy(c->place, m->place, m->place_len);
        c->no_place = 0;
    }
    MemCopy(c->text, m->text, m->text_len);
    c->text_len += more;
    return b_true;
}

/* what the session's program says of a message: it handed it on, or dropped it as the user asked */
internal void chat_mail_said(View *v, u64 number, b32 dropped, f64 now) {
    ChatMsg *m = chat_msg(v, number);
    if (!m)
        return;
    if (!dropped) {
        m->got = b_true;
        m->sent_at = now;
        m->back = Back_No; /* too late */
        return;
    }
    ChatSession *s = chat_find(v, m->box, m->box_len);
    if (s)
        s->handed = b_false;
    if (m->back == Back_Line && !chat_words_back(v, m)) {
        m->sent = b_false; /* no room for them: they stay here */
        m->failed = b_true;
        m->back = Back_No;
        return;
    }
    chat_wait_drop(v, (u32)(m - v->chat.waits));
}

/* The user takes one back. What lies in the mailbox may be handed on at any
 * moment: it is taken back when the session's program says so */
internal void chat_take_back(View *v, u32 k, b32 into_line) {
    ChatMsg *m = &v->chat.waits[k];
    if (m->sent && !m->got && chat_find(v, m->box, m->box_len)) {
        m->back = into_line ? Back_Line : Back_Away;
        chat_give(v, m, 2);
        return;
    }
    if (into_line && !chat_words_back(v, m)) {
        View_ToastBad(v, TR("too long for one message (32 KB at most): nothing was added"), v->now);
        return;
    }
    chat_wait_drop(v, k);
}

b32 View_ChatWaits(View *v) {
    return v->ix && v->chat.wait_count != 0;
}

/* ---- the line ---- */

/* What goes along: what was selected when the first letter was written, and
 * after that only what the user selects. The selection moves by itself, too
 * (follow mode, an agent's `show`), and may go; the words are of what it was */
internal String8 chat_about(View *v) {
    Chat *c = &v->chat;
    String8 id = { 0 };
    if (c->text_len)
        id = Str8(c->place, c->place_len);
    else if (v->sel.at != NONE && N(v, v->sel.at)->parent != NONE)
        id = N(v, v->sel.at)->id;
    return id.size && Str8Hash(id) == c->no_place ? Str8(0, 0) : id;
}

/* the selection is what the line is about, now that its first letter is written or the user selected something */
internal void chat_place_settle(View *v) {
    Chat *c = &v->chat;
    String8 id = v->sel.at != NONE && N(v, v->sel.at)->parent != NONE ? N(v, v->sel.at)->id : Str8(0, 0);
    c->place_len = id.size <= sizeof(c->place) ? (u32)id.size : 0;
    MemCopy(c->place, id.str, c->place_len);
}

internal void chat_line_leave(View *v) {
    v->chat.typing = b_false;
}

internal void chat_line_take(View *v) {
    v->searching = b_false;
    v->editor.focused = b_false;
    v->chat.menu = b_false;
    v->chat.typing = b_true;
}

/* i, or a click on the line: to write; first of all, to whom */
internal void chat_begin(View *v) {
    Chat *c = &v->chat;
    if (!chat_any(v) && !c->other_count) {
        View_Toast(v, TR("no agent's session is open here that can be written to"), v->now);
        return;
    }
    if (v->panels_hidden)
        panels_toggle(v);
    v->log.folded = b_false;
    if (chat_on(v) && !c->ended) {
        chat_line_take(v);
        return;
    }
    c->menu = b_true;
    c->menu_at = 0;
}

internal void chat_attach(View *v, u32 k) {
    Chat *c = &v->chat;
    c->menu = b_false;
    c->ended = b_false;
    log_reads(v, c->to.hash, k < c->count ? c->all[k].hash : 0);
    if (k >= c->count) {
        MemZero(&c->to, sizeof(c->to));
        c->typing = b_false;
        return;
    }
    c->all[k].unread = 0;
    c->to = c->all[k];
    chat_line_take(v);
}

internal void chat_send(View *v) {
    Chat *c = &v->chat;
    String8 text = Str8Trim(Str8(c->text, c->text_len));
    if (!text.size)
        return;
    if (!chat_on(v) || c->ended) {
        c->menu = b_true;
        c->menu_at = 0;
        return; /* the words stay in the line */
    }
    if (c->wait_count == ArrayCount(c->waits)) {
        View_Toast(v, TR("that many wait already: take one back, or wait until it's done"), v->now);
        return;
    }
    ChatMsg *m = &c->waits[c->wait_count++];
    MemZero(m, sizeof(*m));
    c->last_number = Max(c->last_number + CHAT_WINDOW_DIGITS, c->next_number);
    m->number = c->last_number;
    m->box_len = c->to.id_len;
    MemCopy(m->box, c->to.id, m->box_len);
    m->text_len = (u32)text.size;
    MemCopy(m->text, text.str, text.size);
    String8 place = chat_about(v);
    if (place.size <= sizeof(m->place)) {
        m->place_len = (u32)place.size;
        MemCopy(m->place, place.str, place.size);
    }
    c->text_len = 0;
    log_to_newest(v);
    chat_give_next(v);
}

internal void chat_menu_key(View *v, u32 key) {
    Chat *c = &v->chat;
    u32 rows = c->count + (chat_on(v) ? 1 : 0);
    c->menu_keyed = b_true;
    if (key == VKey_Escape)
        c->menu = b_false;
    else if (key == VKey_Enter && c->menu_at < rows)
        chat_attach(v, c->menu_at);
    else if ((key == VKey_Down || key == VKey_Tab) && rows)
        c->menu_at = (c->menu_at + 1) % rows;
    else if (key == VKey_Up && rows)
        c->menu_at = (c->menu_at + rows - 1) % rows;
}

internal b32 chat_text(View *v, String8 s);

/* a key, while the line is written in or the list is open; false: neither is */
internal b32 chat_key(View *v, u32 key, u32 mods) {
    Chat *c = &v->chat;
    if (c->menu) {
        chat_menu_key(v, key);
        return b_true;
    }
    if (!c->typing)
        return b_false;
    switch (key) {
    case VKey_Escape:
        chat_line_leave(v); /* the words stay */
        break;
    case VKey_Enter:
        if (!(mods & VMod_Shift))
            chat_send(v);
        else
            chat_text(v, Str8Lit("\n"));
        break;
    case VKey_Backspace:
        text_back(c->text, &c->text_len, (mods & VMod_Ctrl) != 0);
        break;
    case 'v':
        if (mods & VMod_Ctrl)
            ask(v, VCmd_Paste);
        break;
    case VKey_PageUp:
        log_page(v, -1);
        break;
    case VKey_PageDown:
        log_page(v, 1);
        break;
    default:
        break;
    }
    return b_true;
}

/* typed or pasted: its lines and tabs stay. All of it or, when there is no room, nothing: never a part without a word */
internal b32 chat_text(View *v, String8 s) {
    Chat *c = &v->chat;
    if (c->menu)
        return b_true;
    if (!c->typing)
        return b_false;
    if (!c->text_len)
        chat_place_settle(v);
    usize size = 0;
    for (usize i = 0; i < s.size; i++)
        size += s.str[i] >= 0x20 || s.str[i] == '\n' || s.str[i] == '\t';
    if (size > sizeof(c->text) - c->text_len) {
        View_ToastBad(v, TR("too long for one message (32 KB at most): nothing was added"), v->now);
        return b_true;
    }
    for (usize i = 0; i < s.size; i++)
        if (s.str[i] >= 0x20 || s.str[i] == '\n' || s.str[i] == '\t')
            c->text[c->text_len++] = s.str[i];
    return b_true;
}

internal b32 chat_click(View *v, Hot *h) {
    Chat *c = &v->chat;
    switch (h->kind) {
    case Hot_ChatMenu:
        c->menu = !c->menu;
        c->menu_at = 0;
        return b_true;
    case Hot_ChatPick:
        chat_attach(v, h->arg);
        return b_true;
    case Hot_ChatLine:
        chat_begin(v);
        return b_true;
    case Hot_ChatAbout:
        c->no_place = Str8Hash(chat_about(v));
        return b_true;
    case Hot_ChatBack:
        if (h->arg < c->wait_count) {
            chat_take_back(v, h->arg, b_true);
            chat_begin(v);
        }
        return b_true;
    case Hot_ChatDrop:
        if (h->arg < c->wait_count)
            chat_take_back(v, h->arg, b_false);
        return b_true;
    case Hot_ChatNow:
        if (h->arg < c->wait_count && !c->waits[h->arg].got)
            chat_give(v, &c->waits[h->arg], 1);
        return b_true;
    default:
        return b_false;
    }
}

/* ---- drawn ---- */

/* what a session does, as a dot: full when it rests, in another colour when it works, or waits for a yes; else a ring */
internal void chat_dot(View *v, f32 x, f32 cy, ChatDoes does, b32 ended) {
    f32 d = U(v, 9);
    Color c = ended || does == Chat_Unknown ? v->pal.dim
              : does == Chat_Rests          ? v->pal.turn
              : does == Chat_Works          ? v->pal.glow
                                            : v->pal.out;
    Gfx_Round(v->g, x, cy - d / 2, d, d, d / 2, c);
    if (ended || does == Chat_Unknown)
        Gfx_Round(v->g, x + U(v, 1.5f), cy - d / 2 + U(v, 1.5f), d - U(v, 3), d - U(v, 3), d / 2, v->pal.panel);
}

/* what it does, in words: busy for 2 min */
internal String8 chat_does_said(View *v, Arena *arena, ChatSession const *s, b32 ended) {
    u64 min = v->chat.unix_now > s->since ? (v->chat.unix_now - s->since) / 60 : 0;
    if (ended)
        return TR("ended");
    if (s->does == Chat_Asks)
        return min ? Str8F(arena, TRF("asked for your yes %u min ago"), (u32)min) : TR("asks for your yes");
    if (s->does == Chat_Works)
        return min ? Str8F(arena, TRF("busy for %u min"), (u32)min) : TR("busy");
    return s->does == Chat_Rests ? Str8(0, 0) : TR("what it does is not known");
}

/* over the log: the session's name, what it does, and the others as a number; all of it opens the list of them */
internal void chat_draw_head(View *v, f32 x, f32 y, f32 right) {
    Gfx *g = v->g;
    Chat *c = &v->chat;
    ArenaTemp t = ScratchGet(0, 0);
    f32 fs = U(v, 12.5f), ss = U(v, 11.5f), base = y + U(v, 19), tx = x + U(v, 12);
    u8 buf[160];
    String8 cut;
    right -= U(v, 4); /* (its ground ends before the button that folds the log) */
    spot(v, x + U(v, 4), y + U(v, 4), right - x - U(v, 4), U(v, 22), Hot_ChatMenu, 0,
         c->menu ? Spot_Yes : Spot_Pointer);
    c->head_y = y + U(v, 15);
    u32 others = 0, unread = 0;
    b32 asks = b_false;
    for (u32 k = 0; k < c->count; k++) {
        if (chat_is(&c->all[k], c->to.id, c->to.id_len))
            continue;
        others++;
        unread += c->all[k].unread;
        asks |= c->all[k].does == Chat_Asks;
    }
    String8 note = { 0 };
    if (chat_on(v) && others) {
        note = others == 1 ? TR("1 other") : Str8F(t.arena, TRF("%u others"), others);
        if (unread)
            note = Str8F(t.arena, TRF("%.*s \xc2\xb7 %u new"), Str8Expand(note), unread);
    } else if (!chat_on(v)) {
        note = c->count == 1 ? TR("1 session open") : Str8F(t.arena, TRF("%u sessions open"), c->count);
    }
    f32 nw = note.size ? g->text_width(g->ctx, Font_Sans, ss, note) : 0;
    if (note.size)
        g->text(g->ctx, Font_Sans, ss, right - nw - U(v, 6), base, note, asks ? v->pal.out : v->pal.dim, 0);
    f32 room = right - nw - U(v, 14) - tx;
    if (!chat_on(v)) {
        String8 title = v->follow ? TR("FOLLOWING") : TR("Not attached");
        text_fit(v, Font_Bold, ss, title, room, &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Bold, ss, tx, base, cut, v->follow ? v->pal.in : v->pal.dim, 0);
    } else {
        chat_dot(v, tx, y + U(v, 15), c->to.does, c->ended);
        tx += U(v, 16);
        room -= U(v, 16);
        tx += text_fit(v, Font_Bold, fs, chat_name(&c->to), room - U(v, 16), &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Bold, fs, x + U(v, 28), base, cut, v->pal.in, 0);
        tx += g->text(g->ctx, Font_Sans, ss, tx, base, Str8Lit(" \xe2\x96\xbe"), v->pal.in, 0) + U(v, 8);
        String8 does = chat_does_said(v, t.arena, &c->to, c->ended);
        if (does.size && right - nw - U(v, 14) - tx > U(v, 30)) {
            text_fit(v, Font_Sans, ss, does, right - nw - U(v, 14) - tx, &cut, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, ss, tx, base, cut,
                    c->to.does == Chat_Asks && !c->ended ? v->pal.out : v->pal.dim, 0);
        }
    }
    ScratchRelease(t);
}

/* those of the session written to; and any whose session has ended, wherever one is now: their words are not lost */
internal b32 chat_wait_shown(View *v, u32 k) {
    ChatMsg *m = &v->chat.waits[k];
    return chat_is(&v->chat.to, m->box, m->box_len) || !chat_find(v, m->box, m->box_len);
}

/* the line's text as it stands, the last lines of it */
internal u32 chat_line_wrap(View *v, f32 w, String8 *lines, String8 **from) {
    String8 text = Str8(v->chat.text, v->chat.text_len);
    /* only its end is shown, so only that is broken into lines, each frame. Where that begins goes on by steps, or
     * the lines would break elsewhere with each letter */
    usize step = 1000, from_at = text.size > 2 * step ? text_tail(text, text.size - (text.size / step - 1) * step) : 0;
    u32 ends = 0;
    for (usize i = text.size; i > from_at; i--)
        if (text.str[i - 1] == '\n' && ++ends > CHAT_LINES)
            from_at = i;
    text = Str8Skip(text, from_at);
    u32 n = wrap_text(v, Font_Sans, U(v, 13), text, w - U(v, 34), w - U(v, 34), lines, 127);
    if (!n || text.str[text.size - 1] == '\n')
        lines[n++] = Str8(text.str + text.size, 0); /* where one writes on */
    u32 shown = Min(n, CHAT_LINES);
    *from = lines + (n - shown);
    return shown;
}

internal f32 chat_foot_h(View *v, f32 w) {
    if (!chat_any(v))
        return 0;
    String8 lines[128], *from;
    f32 h = U(v, 7 + 5 + 5 + 8) + U(v, 17) * (f32)(chat_on(v) ? chat_line_wrap(v, w, lines, &from) : 1);
    if (chat_on(v) && chat_about(v).size)
        h += U(v, 19);
    for (u32 k = 0; k < v->chat.wait_count; k++)
        if (chat_wait_shown(v, k))
            h += U(v, 43);
    return h;
}

/* why a message isn't with the session yet; `may`: it can be sent all the same; `bad`: something is wrong */
internal String8 chat_wait_said(View *v, Arena *arena, u32 k, b32 *may, b32 *bad) {
    Chat *c = &v->chat;
    ChatMsg *m = &c->waits[k];
    ChatSession *s = chat_find(v, m->box, m->box_len);
    *may = *bad = b_false;
    b32 long_ago = m->sent && v->now - m->sent_at > CHAT_SIGN_SECONDS && !v->paused;
    if (!s) {
        *bad = b_true;
        return m->got ? TR("its session ended, and gave no sign that it has this")
                      : TR("not sent: its session has ended");
    }
    if (m->failed) {
        *bad = b_true;
        return TR("not sent: it could not be written");
    }
    if (m->back)
        return TR("being taken back");
    if (m->got) {
        *bad = long_ago;
        return *bad ? TR("no sign that it has this: was it started so that lopan can write to it?") : TR("on its way");
    }
    if (m->sent && s->does == Chat_Rests) {
        *bad = long_ago;
        return *bad ? TR("not taken: its lopan-agent does not answer") : TR("on its way");
    }
    for (u32 j = 0; j < k; j++)
        if (c->waits[j].box_len == m->box_len && MemMatch(c->waits[j].box, m->box, m->box_len))
            return TR("waits for the one before it");
    if (s->does == Chat_Unknown) {
        *may = *bad = b_true;
        return TR("not sent: nobody says if it is busy");
    }
    u64 busy = c->unix_now > s->since ? c->unix_now - s->since : 0;
    if (s->does != Chat_Rests && busy >= CHAT_BUSY_SECONDS) {
        *may = b_true;
        return s->does == Chat_Asks ? chat_does_said(v, arena, s, b_false)
                                    : Str8F(arena, TRF("looks busy for %u min"), (u32)(busy / 60));
    }
    if (s->does == Chat_Asks)
        return TR("waits: it asked for your yes in its terminal");
    return TR("waits until it's done");
}

/* the x that takes something away */
internal void chat_cross(View *v, f32 x, f32 y, f32 s, u32 kind, u32 arg) {
    b32 over = spot(v, x, y, s, s, kind, arg, Spot_Pointer);
    String8 cross = Str8Lit("\xc3\x97");
    f32 fs = U(v, 14), w = v->g->text_width(v->g->ctx, Font_Sans, fs, cross);
    v->g->text(v->g->ctx, Font_Sans, fs, x + (s - w) / 2, y + s * 0.74f, cross, over ? v->pal.out : v->pal.dim, 0);
}

/* one that waits: its words, and under them why, and what can be done */
internal void chat_draw_wait(View *v, u32 k, f32 x, f32 y, f32 w) {
    Gfx *g = v->g;
    ChatMsg *m = &v->chat.waits[k];
    ArenaTemp t = ScratchGet(0, 0);
    b32 may, bad;
    String8 why = chat_wait_said(v, t.arena, k, &may, &bad), cut;
    u8 buf[400];
    f32 fs = U(v, 12.5f), ss = U(v, 11.5f), tx = x + U(v, 12), right = x + w - U(v, 12);
    b32 here = !m->back && (!m->got || bad); /* once handed on it can't be taken back */
    if (here) {
        f32 bs = U(v, 20), bx = x + w - bs - U(v, 6);
        spot(v, x + U(v, 4), y, bx - x - U(v, 6), bs, Hot_ChatBack, k, Spot_Pointer);
        chat_cross(v, bx, y, bs, Hot_ChatDrop, k);
        right = bx - U(v, 4);
    }
    f32 at = tx + g->text(g->ctx, Font_Bold, fs, tx, y + U(v, 14), Str8Lit("you"), v->pal.out, 0) + U(v, 8);
    String8 words = Str8(m->text, m->text_len);
    words = Str8Copy(t.arena, Str8Prefix(words, text_cut(words, 1000))); /* one line of it is shown */
    for (usize i = 0; i < words.size; i++)
        if (words.str[i] == '\n')
            words.str[i] = ' ';
    text_fit(v, Font_Sans, fs, words, right - at, &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, fs, at, y + U(v, 14), cut, v->pal.dim, 0);

    f32 end = x + w - U(v, 12);
    if (may) {
        String8 all = TR("send anyway");
        f32 aw = g->text_width(g->ctx, Font_Bold, ss, all);
        end -= aw;
        spot(v, end - U(v, 6), y + U(v, 19), aw + U(v, 12), U(v, 18), Hot_ChatNow, k, Spot_Pointer);
        g->text(g->ctx, Font_Bold, ss, end, y + U(v, 32), all, v->pal.link, 0);
        end -= U(v, 10);
    }
    text_fit(v, Font_Sans, ss, why, end - tx, &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, ss, tx, y + U(v, 32), cut, bad ? v->pal.out : v->pal.dim, 0);
    ScratchRelease(t);
}

/* under the log: what waits, what goes along, and the line */
internal void chat_draw_foot(View *v, f32 x, f32 y, f32 w) {
    Gfx *g = v->g;
    Chat *c = &v->chat;
    u8 buf[400];
    String8 cut;
    f32 lh = U(v, 17), fs = U(v, 13), tx = x + U(v, 12);
    /* (what waits stands between two lines) */
    g->rect(g->ctx, x, y, w, Max(1, U(v, 1)), v->pal.panel_line);
    for (u32 k = 0; k < c->wait_count; k++)
        if (chat_wait_shown(v, k)) {
            chat_draw_wait(v, k, x, y + U(v, 3), w);
            y += U(v, 43);
        }
    g->rect(g->ctx, x, y, w, Max(1, U(v, 1)), v->pal.panel_line);
    y += U(v, 7);
    String8 about = chat_on(v) ? chat_about(v) : Str8(0, 0);
    c->about_y = 0;
    if (about.size) {
        f32 bs = U(v, 18), bx = x + w - bs - U(v, 6), ss = U(v, 11.5f);
        f32 at = tx + g->text(g->ctx, Font_Sans, ss, tx, y + U(v, 12), TR("about "), v->pal.dim, 0);
        u32 node = Idx_Find(v->ix, about); /* it may have gone meanwhile: then its whole id says what it was */
        text_fit(v, Font_Sans, ss, node != NONE ? display_name(v, node) : about, bx - at - U(v, 6), &cut, buf,
                 sizeof(buf));
        g->text(g->ctx, Font_Sans, ss, at, y + U(v, 12), cut, node != NONE ? v->pal.ink : v->pal.dim, 0);
        chat_cross(v, bx, y - U(v, 1), bs, Hot_ChatAbout, 0);
        c->about_y = y + bs / 2;
        y += U(v, 19);
    }
    /* the line stands in a frame, which says who has the keys as the editor's does: in this colour it has */
    u32 n = 1;
    String8 lines[128], *from = 0;
    if (chat_on(v) && (c->typing || c->text_len))
        n = chat_line_wrap(v, w, lines, &from);
    f32 fx = x + U(v, 8), fw = w - U(v, 16), fh = lh * (f32)n + U(v, 10), edge = c->typing ? Max(1, U(v, 1.5f)) : 1;
    Gfx_Round(g, fx - edge, y - edge, fw + 2 * edge, fh + 2 * edge, U(v, CORNER), c->typing ? v->pal.in : v->pal.dim);
    Gfx_Round(g, fx, y, fw, fh, U(v, CORNER), v->pal.panel);
    hot_add(v, fx, y, fw, fh, Hot_ChatLine, 0);
    y += U(v, 5);
    tx = fx + U(v, 8);
    c->line_y = y + lh / 2;
    ArenaTemp t = ScratchGet(0, 0);
    String8 hint = Str8(0, 0); /* while nothing is written */
    if (!chat_writes(v))
        hint = TR("Choose a session to write to   i");
    else if (!c->text_len)
        hint =
            Str8F(t.arena, c->typing ? TRF("Write to %.*s") : TRF("Write to %.*s   i"), Str8Expand(chat_name(&c->to)));
    f32 end = 0;
    for (u32 k = 0; from && k < n; k++)
        end = g->text(g->ctx, Font_Sans, fs, tx, y + lh * ((f32)k + 0.78f), from[k],
                      c->typing ? v->pal.ink : v->pal.dim, 0);
    if (!from || !c->text_len) {
        text_fit(v, Font_Sans, fs, hint, fw - U(v, 16), &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs, tx, y + lh * 0.78f, cut, v->pal.dim, 0);
    }
    if (c->typing && fmod(v->now, 1.0) < 0.55)
        g->rect(g->ctx, tx + end + (end > 0 ? U(v, 1) : -U(v, 2.5f)), y + lh * ((f32)n - 1) + U(v, 1),
                Max(1, U(v, 1.5f)), lh - U(v, 1), v->pal.ink);
    ScratchRelease(t);
}

/* one that has said nothing yet has one line */
internal f32 chat_row_h(View *v, ChatSession const *s) {
    return U(v, s->last_len ? 40 : 26);
}

/* the sessions open on this project, over the log */
internal void chat_draw_menu(View *v, f32 x, f32 y, f32 w, f32 room) {
    Gfx *g = v->g;
    Chat *c = &v->chat;
    if (!c->menu)
        return;
    u32 rows = c->count + (chat_on(v) ? 1 : 0);
    if (c->menu_at >= rows)
        c->menu_at = 0;
    f32 ss = U(v, 11.5f), fs = U(v, 12.5f), lh = U(v, 20);
    f32 h = U(v, 30) + (chat_on(v) ? U(v, 28) : 0) + lh * (f32)c->other_count;
    for (u32 k = 0; k < c->count; k++)
        h += chat_row_h(v, &c->all[k]);
    f32 all = h;
    h = Min(h, Max(room, U(v, 70)));
    c->menu_over = all - h;
    ArenaTemp t = ScratchGet(0, 0);
    panel(v, x, y, w, h);
    c->menu_surface = v->surface.now;
    /* the row that the arrows chose is brought into sight */
    if (c->menu_keyed) {
        f32 a = U(v, 26), b = a;
        for (u32 k = 0; k < rows && k <= c->menu_at; k++) {
            a = b;
            b += k < c->count ? chat_row_h(v, &c->all[k]) : lh * (f32)c->other_count + U(v, 28);
        }
        c->menu_top = Clamp(b - h, c->menu_top, a - U(v, 26));
        c->menu_keyed = b_false;
    }
    c->menu_top = Clamp(0, c->menu_top, c->menu_over);
    u32 first_hot = v->hot_count;
    g->clip(g->ctx, x, y, w, h);
    u8 buf[400];
    String8 cut;
    f32 ry = y - roundf(c->menu_top), ground = x + U(v, 4), ground_w = w - U(v, 8);
    text_fit(v, Font_Sans, ss, c->count ? TR("Sessions open on this project") : TR("No session here can be written to"),
             w - U(v, 24), &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, ss, x + U(v, 12), ry + U(v, 18), cut, v->pal.dim, 0);
    ry += U(v, 26);
    c->menu_y = ry + U(v, 13);
    for (u32 k = 0; k < c->count; k++) {
        ChatSession *s = &c->all[k];
        f32 rh = chat_row_h(v, s);
        spot(v, ground, ry, ground_w, rh, Hot_ChatPick, k, k == c->menu_at ? Spot_Yes : Spot_No);
        chat_dot(v, x + U(v, 12), ry + U(v, 13), s->does, b_false);
        String8 does = chat_is(&c->to, s->id, s->id_len) ? TR("attached") : chat_does_said(v, t.arena, s, b_false);
        f32 dw = g->text_width(g->ctx, Font_Sans, ss, does);
        g->text(g->ctx, Font_Sans, ss, x + w - U(v, 12) - dw, ry + U(v, 17), does,
                s->does == Chat_Asks ? v->pal.out : v->pal.dim, 0);
        text_fit(v, Font_Bold, fs, chat_name(s), w - dw - U(v, 48), &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Bold, fs, x + U(v, 28), ry + U(v, 17), cut, v->pal.ink, 0);
        text_fit(v, Font_Sans, ss, Str8(s->last, s->last_len), w - U(v, 40), &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, ss, x + U(v, 28), ry + U(v, 33), cut, v->pal.dim, 0);
        ry += rh;
    }
    for (u32 k = 0; k < c->other_count; k++, ry += lh) {
        String8 said = Str8F(t.arena, TRF("%.*s: can't be written to from here"),
                             Str8Expand(Str8(c->others[k].name, c->others[k].name_len)));
        text_fit(v, Font_Sans, ss, said, w - U(v, 40), &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, ss, x + U(v, 28), ry + U(v, 13), cut, v->pal.dim, 0);
    }
    if (chat_on(v)) {
        spot(v, ground, ry, ground_w, U(v, 24), Hot_ChatPick, c->count, c->menu_at == c->count ? Spot_Yes : Spot_No);
        g->text(g->ctx, Font_Sans, fs, x + U(v, 28), ry + U(v, 16), TR("none"), v->pal.ink, 0);
    }
    g->unclip(g->ctx);
    hots_within(v, first_hot, y, h);
    ScratchRelease(t);
}

/* is it what lies uppermost there? */
internal b32 chat_menu_under(View *v, f32 x, f32 y) {
    return v->chat.menu && surface_at(v, x, y) == v->chat.menu_surface;
}

internal void chat_menu_scroll(View *v, f32 px) {
    v->chat.menu_top = Clamp(0, v->chat.menu_top + px, v->chat.menu_over);
}

/* for a script: what there is of it, and where to click */
internal void chat_state(View *v, Out *o) {
    Chat *c = &v->chat;
    char const *does[] = { "unknown", "rests", "works", "asks" };
    OutF(o, "sessions %u\nchat_others %u\n", c->count, c->other_count);
    if (chat_on(v))
        OutF(o, "chat_to %.*s\nchat_does %s\n", Str8Expand(chat_name(&c->to)), c->ended ? "ended" : does[c->to.does]);
    OutF(o, "chat_typing %d\nchat_menu %d\nchat_text %.*s\nchat_about %.*s\n", c->typing, c->menu, (int)c->text_len,
         (char *)c->text, Str8Expand(chat_about(v)));
    for (u32 k = 0; k < c->wait_count; k++) {
        ArenaTemp t = ScratchGet(&o->arena, 1);
        b32 may, bad;
        String8 why = chat_wait_said(v, t.arena, k, &may, &bad);
        OutF(o, "chat_waits %.*s: %.*s%s\n", (int)c->waits[k].text_len, (char *)c->waits[k].text, Str8Expand(why),
             may ? " +" : "");
        ScratchRelease(t);
    }
    if (v->log.w > 0 && !v->log.folded && chat_any(v))
        OutF(o, "chat_at %d %d %d %d %d\n", (int)(v->log.x + U(v, 40)), (int)c->head_y, (int)c->line_y, (int)c->about_y,
             (int)(c->menu ? c->menu_y : 0));
}
