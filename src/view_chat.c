/*
 * The chat: the log with a line at its foot, to write in to one agent's
 * session. Which one the user says; the log then has that session's words,
 * and the others are a number. lopan never goes to another by itself, also
 * not when that one ends.
 *
 * A session that works takes what comes in from outside for no order of the
 * user's. So a message waits until the session rests, one at a time and in the
 * order they were written, and can be taken back so long. It waits in the
 * session's mailbox, on its machine, and when it may be handed on is decided
 * there (lopan_session.c). It counts as sent only when the session shows that it has it: by a
 * prompt with its number (a hook says so), or by an answer. Until then its
 * words stay here, too.
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

#define CHAT_SIGN_SECONDS 10  /* its session was free for it, or got it, and no sign of it for so long: that is said */
#define CHAT_BUSY_SECONDS 300 /* it may have been stopped (Esc), of which nobody hears: it can be sent all the same */
#define CHAT_LINES        5   /* the line to write in grows to so many */
#define CHAT_HAND_SECONDS 2   /* its session is free: it is with it before that, and nothing is said of it so long */
#define CHAT_ABOUT_H      19  /* what goes along */
#define CHAT_READS_LINES  12  /* the sentence that it may read the map: more than it ever has */

internal b32 chat_on(View *v) {
    return v->talk->chat.to.id_len != 0;
}

/* is there somebody who would get what is written? */
internal b32 chat_writes(View *v) {
    return chat_on(v) && !v->talk->chat.ended && !v->talk->chat.elsewhere;
}

/* is there anything of it to be seen: a session to write to, or one that could be? */
internal b32 chat_any(View *v) {
    return chat_on(v) || v->talk->chat.count || v->talk->chat.pale_count || v->talk->chat.wait_count ||
           v->talk->chat.menu;
}

/* what is written is about the map that the user works on, though the line may stand on the one beside it */
internal MapSaid const *chat_map(View *v) {
    MapSaid const *of = map_said(v, v->talk->works);
    return of ? of : map_said(v, v->no);
}

/* is a map followed whose log would stand on this one? */
internal b32 follows(View *v) {
    return v->look.follow || (v->talk->front == v->no && chat_map(v)->follow);
}

/* does the map in front, whichever it is, have the log on it? */
internal b32 log_on(View *v) {
    MapSaid const *front = map_said(v, v->talk->front);
    return front && (front->follow || chat_map(v)->follow || chat_on(v) || v->talk->chat.menu);
}

internal b32 log_shown(View *v) {
    return v->talk->front == v->no && log_on(v);
}

internal void chat_wait_drop(View *v, u32 k);

/* That map is closed. What lies in a mailbox waits there on, and stands here again once the map is opened; what could not be
 * sent stays, to be taken back into the line */
internal void chat_map_goes(View *v) {
    Chat *c = &v->talk->chat;
    for (u32 k = c->wait_count; k-- > 0;)
        if (c->waits[k].map == v->no && !c->waits[k].failed)
            chat_wait_drop(v, k);
}

String8 View_ChatTo(View *v) {
    return Str8(v->talk->chat.to.id, v->talk->chat.to.id_len);
}

void View_SetElsewhere(View *v, b32 elsewhere) {
    v->talk->chat.elsewhere = elsewhere;
}

internal void chat_clear(View *v) {
    b32 asked = v->talk->chat.asked; /* (said before the map's index comes) */
    box_free(&v->talk->chat.caret);
    MemZero(&v->talk->chat, sizeof(v->talk->chat));
    v->talk->chat.asked = asked;
}

/* a session's number without its machine */
internal String8 session_shown(String8 session) {
    return Str8Prefix(session, Min(session.size, Str8FindSubstr(session, Str8Lit(VIEW_SESSION_ON))));
}

/* as the user named it; else who it is, and the beginning of its number */
internal String8 chat_name(ChatSession const *s) {
    return Str8((u8 *)s->name, s->name_len);
}

internal b32 chat_is(ChatSession const *s, u8 const *id, u32 len) {
    return s->id_len == len && MemMatch(s->id, id, len);
}

internal ChatSession *chat_find(View *v, u8 const *id, u32 len) {
    for (u32 k = 0; k < v->talk->chat.count; k++)
        if (chat_is(&v->talk->chat.all[k], id, len))
            return &v->talk->chat.all[k];
    return 0;
}

/* ---- what of the log is shown ---- */

internal b32 chat_wait_shown(View *v, u32 k);

/* another session's words, while one is written to */
internal b32 chat_hides(View *v, LogEntry const *e) {
    if (e->kind == Log_Change) { /* what changed is shown of a map that is seen */
        MapSaid const *of = said_by(v->talk, e->map);
        if (!of || !of->seen)
            return b_true;
    }
    if (log_waits(e->no) && chat_wait_of(v, e) != NONE)
        return chat_on(v) && !chat_wait_shown(v, chat_wait_of(v, e));
    return chat_on(v) && e->kind != Log_Change && e->session && e->session != v->talk->chat.to.hash;
}

/* the session's own name for what it says, when it is the one written to */
internal String8 chat_says(View *v, LogEntry *e) {
    b32 its = chat_on(v) && (e->kind == Log_Say || e->kind == Log_Act) && e->session == v->talk->chat.to.hash;
    return its ? chat_name(&v->talk->chat.to) : e->who;
}

/* ---- what comes from the sessions ---- */

internal void chat_wait_drop(View *v, u32 k) {
    Chat *c = &v->talk->chat;
    c->done[c->done_count++ % ArrayCount(c->done)] = c->waits[k].number;
    c->wait_count--;
    log_wait_drop(v, c->waits[k].entry);
    for (; k < c->wait_count; k++)
        c->waits[k] = c->waits[k + 1];
}

/* The session has it: from here on it waits for nothing, and what the session says comes under it */
internal b32 chat_taken(View *v, u64 number, u64 session) {
    Chat *c = &v->talk->chat;
    for (u32 k = 0; number && k < c->wait_count; k++)
        if (c->waits[k].number == number) {
            log_settle(v, c->waits[k].entry, session);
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
    for (LogNo no = v->talk->log.next; session && no-- > v->talk->log.first;) {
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
            v->talk->log.live -= 2 * (e->text.size - was);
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
    Chat *c = &v->talk->chat;
    if (!session)
        return;
    for (u32 k = 0; k < c->count; k++)
        if (c->all[k].hash == session) {
            ChatSession *s = &c->all[k];
            /* its beginning, without its markdown, on one line */
            u8 plain[6 * sizeof(s->last) + 16], style[sizeof(plain)];
            String8 begins = Str8Prefix(text, text_cut(text, sizeof(s->last)));
            begins.size = md_plain(begins, plain, style, sizeof(plain));
            begins.str = plain;
            s->last_len = (u32)text_cut(begins, sizeof(s->last));
            MemCopy(s->last, plain, s->last_len);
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

/* view_reader.c */
internal b32 chat_reads_said(View *v);
internal b32 chat_reads_no(View *v);
internal b32 chat_reads_asked(View *v);
internal void chat_reads_shown(View *v);
/* a command that a click copies (view_start.c) */
internal void draw_command(View *v, u32 which, f32 x, f32 y, f32 w);
internal String8 start_machine(View *v);
internal String8 start_line_said(View *v, Arena *arena);
internal u32 start_line_helps(View *v);
internal String8 start_title(View *v, Arena *arena, StartCard card);
internal String8 middle_cut(View *v, Arena *arena, FontId font, f32 size, String8 s, f32 room);

/* line: as VCmd_Write has it */
internal void chat_give(View *v, ChatMsg *m, u32 line) {
    if (!map_said(v, m->map)) { /* (that map is closed, and with it its way to the session) */
        m->sent = b_false;
        m->failed = b_true;
        return;
    }
    /* (by the way of the map it was written on, whichever is in front now) */
    ViewCmd *c = command_to(v, m->map, VCmd_Write, Str8(m->box, m->box_len), line, Str8(m->text, m->text_len));
    c->key = Str8Copy(v->cmd_arena, Str8(m->place, m->place_len));
    c->number = m->number;
    c->may_read = m->reads;
    m->sent = b_true;
}

/* is there one before it for the same session? */
internal b32 chat_after(View *v, u32 k) {
    ChatMsg const *all = v->talk->chat.waits;
    for (u32 j = 0; j < k; j++)
        if (all[j].box_len == all[k].box_len && MemMatch(all[j].box, all[k].box, all[k].box_len))
            return b_true;
    return b_false;
}

/* whose turn it is, and since when: no sign of one counts from there on, not from when it was written */
internal void chat_look(View *v) {
    Chat *c = &v->talk->chat;
    for (u32 k = 0; k < c->wait_count; k++) {
        ChatMsg *m = &c->waits[k];
        ChatSession *s = chat_find(v, m->box, m->box_len);
        if (m->got)
            continue;
        b32 free = s && !s->away && s->does == Chat_Rests && !chat_after(v, k);
        if (free && (!m->free || m->free_since != s->since)) {
            m->free_since = s->since;
            m->free_at = v->now;
        }
        if (m->free && !free) {
            m->began = b_true;
            m->began_at = v->now;
        }
        m->free = free;
    }
}

/* so long nobody has said that it has it; < 0: it isn't its turn */
internal f64 chat_silent(View *v, ChatMsg const *m) {
    return m->got ? v->now - m->got_at : m->free ? v->now - m->free_at : -1;
}

/* it may just be on its way into the session: nothing is said of it then */
internal b32 chat_handed(View *v, ChatMsg const *m) {
    f64 silent = chat_silent(v, m);
    return !m->back && !m->failed &&
           ((silent >= 0 && silent < CHAT_HAND_SECONDS) ||
            (m->began && !m->got && !m->free && v->now - m->began_at < CHAT_HAND_SECONDS));
}

/* seconds until something else is said of one that waits; < 0: nothing is to come */
internal f64 chat_next(View *v, f64 now) {
    f64 next = -1;
    for (u32 k = 0; k < v->talk->chat.wait_count; k++) {
        ChatMsg const *m = &v->talk->chat.waits[k];
        if (!m->got && !m->free && !m->began)
            continue;
        f64 since = m->got    ? m->got_at
                    : m->free ? m->free_at
                              : m->began_at,
            at[] = { CHAT_HAND_SECONDS, CHAT_SIGN_SECONDS };
        for (u32 i = 0; i < ArrayCount(at); i++) {
            f64 left = since + at[i] - now;
            if (left > 0 && (next < 0 || left < next))
                next = left;
        }
    }
    return next;
}

/* what is seen of them, as a number: another one, and a frame is due */
internal u64 sessions_seen(AgentSession const *all, u32 count, u32 left_out, u64 unix_now) {
    u64 seen = left_out;
    for (u32 k = 0; k < count; k++) {
        AgentSession const *a = &all[k];
        String8 said[] = { a->id, a->session, a->name, a->from, a->state, a->folder, a->why_not, a->machine };
        for (u32 i = 0; i < ArrayCount(said); i++)
            seen = seen * 1099511628211ull ^ Str8Hash(said[i]);
        u64 minutes = unix_now > a->since ? (unix_now - a->since) / 60 : 0; /* "busy for 2 min" */
        seen = ((seen * 1099511628211ull ^ a->since) * 1099511628211ull ^ minutes) + a->belongs +
               (a->no_tools ? 2 : 0) + (a->away ? 4 : 0) + (a->has_files ? 8 : 0);
    }
    return seen;
}

/* true: something of them is to be seen that was not */
b32 View_SetSessions(View *v, AgentSession const *all, u32 count, u32 left_out, u64 unix_now, u64 number) {
    Chat *c = &v->talk->chat;
    if (!v->ix)
        return b_false;
    c->unix_now = unix_now;
    c->next_number = number;
    c->left_out = left_out;
    ArenaTemp t = ScratchGet(0, 0);
    ChatSession *was = PushArray(t.arena, ChatSession, ArrayCount(c->all));
    u32 was_count = c->count;
    MemCopy(was, c->all, sizeof(c->all));
    c->count = c->pale_count = 0;
    for (u32 k = 0; k < count && c->count + c->pale_count < ArrayCount(c->all); k++) {
        AgentSession const *a = &all[k];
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
        String8 name = a->name.size ? a->name
                                    : Str8F(t.arena, "%.*s %.*s", Str8Expand(a->from),
                                            Str8Expand(Str8Prefix(session_shown(a->session), 4)));
        s.name_len = (u32)text_cut(name, sizeof(s.name));
        MemCopy(s.name, name.str, s.name_len);
        s.older = a->can == Session_Older;
        s.does = chat_does(a->state);
        s.since = a->since;
        s.away = a->away;
        s.has_files = a->has_files;
        s.machine_len = (u32)text_cut(a->machine, sizeof(s.machine));
        MemCopy(s.machine, a->machine.str, s.machine_len);
        s.belongs = a->belongs;
        s.no_tools = a->no_tools;
        s.folder_len = (u32)text_cut(a->folder, sizeof(s.folder));
        MemCopy(s.folder, a->folder.str, s.folder_len);
        s.why_len = (u32)text_cut(a->why_not, sizeof(s.why_not));
        MemCopy(s.why_not, a->why_not.str, s.why_len);
        c->all[c->count + c->pale_count] = s;
        /* (they come after all that can be written to) */
        if (s.why_len)
            c->pale_count++;
        else
            c->count++;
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
        c->ended = !to && !c->elsewhere;
        if (to)
            c->to = *to;
    }
    start_choose(v);
    chat_look(v);
    u64 seen = sessions_seen(all, count, left_out, unix_now);
    b32 other = seen != c->seen;
    c->seen = seen;
    return other;
}

internal ChatMsg *chat_msg(View *v, u64 number) {
    for (u32 k = 0; number && k < v->talk->chat.wait_count; k++)
        if (v->talk->chat.waits[k].number == number)
            return &v->talk->chat.waits[k];
    return 0;
}

void View_NotWritten(View *v, u64 number) {
    ChatMsg *m = chat_msg(v, number);
    if (!m)
        return;
    m->sent = b_false;
    m->failed = b_true;
    m->back = Back_No;
}

/* one that lies in a mailbox, and this window knows nothing of */
internal b32 chat_keep(View *v, WayWait const *w, f64 now) {
    Chat *c = &v->talk->chat;
    b32 done = b_false;
    for (u32 k = 0; k < Min(c->done_count, (u32)ArrayCount(c->done)); k++)
        done |= c->done[k] == w->number; /* (the list was made before it was handed on) */
    if (done || !w->number || c->wait_count == ArrayCount(c->waits) || w->text.size > CHAT_TEXT ||
        w->session.size > sizeof(c->waits[0].box) || log_has_asked(v, w->number))
        return b_false;
    ChatMsg *m = &c->waits[c->wait_count++];
    MemZero(m, sizeof(*m));
    m->number = w->number;
    m->map = v->no;
    m->box_len = (u32)w->session.size;
    MemCopy(m->box, w->session.str, m->box_len);
    m->text_len = (u32)w->text.size;
    MemCopy(m->text, w->text.str, m->text_len);
    m->place_len = w->place.size <= sizeof(m->place) ? (u32)w->place.size : 0;
    MemCopy(m->place, w->place.str, m->place_len);
    m->sent = m->kept = b_true;
    ChatSession *s = chat_find(v, m->box, m->box_len);
    m->of = s ? s->hash : 0;
    m->entry = log_wait(v, m->of, m->number, Str8(m->place, m->place_len), Str8(m->text, m->text_len), now);
    return b_true;
}

b32 View_SetWaiting(View *v, String8 machine, WayWait const *waits, u32 count, f64 now) {
    Chat *c = &v->talk->chat;
    b32 other = b_false;
    if (!v->ix)
        return b_false;
    /* gone from there without a word that this window heard: another one took it back, or it was handed on. (If its session has
     * ended, its words stay here) */
    for (u32 k = c->wait_count; k-- > 0;) {
        ChatMsg *m = &c->waits[k];
        b32 there = m->box_len > 12, listed = b_false;
        for (u32 i = 0; i < count; i++)
            listed |= waits[i].number == m->number;
        if (m->map != v->no || !m->kept || m->got || listed || there != (machine.size != 0) ||
            !chat_find(v, m->box, m->box_len))
            continue;
        chat_wait_drop(v, k);
        other = b_true;
    }
    for (u32 i = 0; i < count; i++)
        if (!chat_msg(v, waits[i].number))
            other |= chat_keep(v, &waits[i], now);
    chat_look(v);
    return other;
}

/* its words into the line again, before what stands there */
internal b32 chat_words_back(View *v, ChatMsg const *m) {
    Chat *c = &v->talk->chat;
    u32 more = m->text_len + (c->text_len ? 1 : 0);
    if (c->text_len + more > sizeof(c->text))
        return b_false;
    MemMove(c->text + more, c->text, c->text_len);
    if (c->text_len) {
        c->text[m->text_len] = '\n';
    } else {
        c->place_len = m->place_len; /* and what they were about */
        MemCopy(c->place, m->place, m->place_len);
        c->place_map = m->map;
        c->no_place = 0;
    }
    MemCopy(c->text, m->text, m->text_len);
    c->text_len += more;
    TextBox b = chat_box(v);
    box_anew(&b);
    return b_true;
}

/* what the session's program says of a message: it handed it on, or dropped it as the user asked */
internal void chat_mail_said(View *v, u64 number, b32 dropped, f64 now) {
    ChatMsg *m = chat_msg(v, number);
    if (!m)
        return;
    if (!dropped) {
        m->got = b_true;
        m->got_at = now;
        m->back = Back_No; /* too late */
        return;
    }
    if (m->back == Back_Line && !chat_words_back(v, m)) {
        m->sent = b_false; /* no room for them: they stay here */
        m->failed = b_true;
        m->back = Back_No;
        return;
    }
    chat_wait_drop(v, (u32)(m - v->talk->chat.waits));
}

/* The user takes one back. What lies in the mailbox may be handed on at any
 * moment: it is taken back when the session's program says so */
internal void chat_take_back(View *v, u32 k, b32 into_line) {
    ChatMsg *m = &v->talk->chat.waits[k];
    if (m->sent && !m->got && chat_find(v, m->box, m->box_len)) {
        m->back = into_line ? Back_Line : Back_Away;
        chat_give(v, m, 2);
        return;
    }
    if (into_line && !chat_words_back(v, m)) {
        View_ToastBad(v, TR("too long for one message (32 KB at most): nothing was added"), v->now);
        return;
    }
    if (m->sent &&
        !m->got) /* (its session isn't seen, and most likely has ended; if it hasn't, it is taken back there, too) */
        chat_give(v, m, 2);
    chat_wait_drop(v, k);
}

b32 View_ChatChooses(View *v) {
    return v->talk->chat.menu && !v->look.panels_hidden;
}

b32 View_ChatWaits(View *v) {
    return v->ix && v->talk->chat.wait_count != 0;
}

/* ---- the line ---- */

/* What goes along: what was selected when the first letter was written, and
 * after that only what the user selects. The selection moves by itself, too
 * (follow mode, an agent's `show`), and may go; the words are of what it was */
internal String8 chat_about(View *v) {
    MapSaid const *of = chat_map(v);
    Chat *c = &v->talk->chat;
    String8 id = Str8((u8 *)of->sel, of->sel_len);
    if (c->text_len)
        id = c->place_map == of->no ? Str8(c->place, c->place_len) : Str8(0, 0);
    return id.size && Str8Hash(id) == c->no_place ? Str8(0, 0) : id;
}

/* the selection is what the line is about, now that its first letter is written or the user selected something */
internal void chat_place_settle(View *v) {
    if (v->talk->works != v->no)
        return; /* (what an agent selects on the other one is not meant) */
    Chat *c = &v->talk->chat;
    String8 id = v->sel.at != NONE && N(v, v->sel.at)->parent != NONE ? N(v, v->sel.at)->id : Str8(0, 0);
    c->place_len = id.size <= sizeof(c->place) ? (u32)id.size : 0;
    MemCopy(c->place, id.str, c->place_len);
    c->place_map = v->no;
}

internal void chat_line_leave(View *v) {
    v->talk->chat.typing = b_false;
}

internal void chat_line_take(View *v) {
    hand_on(v, v->talk->works, VCmd_KeysToChat, 0, 0, Str8(0, 0));
    v->talk->chat.menu = b_false;
    v->talk->chat.typing = b_true;
}

/* i, or a click on the line: to write; first of all, to whom */
internal void chat_begin(View *v) {
    Chat *c = &v->talk->chat;
    hand_on(v, v->talk->front, VCmd_PanelsBack, 0, 0, Str8(0, 0));
    v->talk->log.folded = b_false;
    if (chat_writes(v)) {
        chat_line_take(v);
        return;
    }
    b32 asked = v->talk->start.asked;
    v->talk->start.asked = b_true;
    start_choose(v);
    if (chat_writes(v))
        return; /* there is but one here */
    v->talk->start.asked = asked;
    if (start_ask(v))
        return;
    c->menu = b_true;
    c->menu_at = 0;
    c->menu_top = 0;
}

internal void chat_attach(View *v, u32 k) {
    Chat *c = &v->talk->chat;
    c->menu = b_false;
    c->ended = c->elsewhere = b_false;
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
    if (v->talk->works != v->no)
        return; /* (keys go to the one worked on, and it is that one's way it goes by) */
    Chat *c = &v->talk->chat;
    String8 text = Str8Trim(Str8(c->text, c->text_len));
    if (!text.size)
        return;
    if (!chat_writes(v)) {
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
    m->map = v->no;
    m->box_len = c->to.id_len;
    MemCopy(m->box, c->to.id, m->box_len);
    m->text_len = (u32)text.size;
    MemCopy(m->text, text.str, text.size);
    m->reads = chat_reads_said(v);
    m->of = c->to.hash;
    String8 place = chat_about(v);
    if (place.size <= sizeof(m->place)) {
        m->place_len = (u32)place.size;
        MemCopy(m->place, place.str, place.size);
    }
    m->entry = log_wait(v, c->to.hash, m->number, Str8(m->place, m->place_len), Str8(m->text, m->text_len), v->now);
    c->text_len = 0;
    v->talk->start.said = b_false;
    TextBox line = chat_box(v);
    box_anew(&line);
    log_to_newest(v);
    chat_give(v, m, 0);
    chat_look(v);
}

internal void chat_menu_key(View *v, u32 key) {
    Chat *c = &v->talk->chat;
    u32 rows = c->count + (chat_on(v) ? 1 : 0);
    c->menu_keyed = b_true;
    if (key == VKey_Escape)
        c->menu = b_false;
    else if (key == VKey_Enter && c->menu_at < rows) {
        v->talk->start.chose = b_true;
        chat_attach(v, c->menu_at);
    } else if ((key == VKey_Down || key == VKey_Tab) && rows)
        c->menu_at = c->menu_at < rows ? (c->menu_at + 1) % rows : 0;
    else if (key == VKey_Up && rows)
        c->menu_at = c->menu_at < rows ? (c->menu_at + rows - 1) % rows : rows - 1;
}

internal b32 chat_text(View *v, String8 s, b32 typed);

/* a key, while the line is written in or the list is open; false: neither is */
internal b32 chat_key(View *v, u32 key, u32 mods) {
    Chat *c = &v->talk->chat;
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
            chat_text(v, Str8Lit("\n"), b_true);
        break;
    case VKey_PageUp:
        log_page(v, -1);
        break;
    case VKey_PageDown:
        log_page(v, 1);
        break;
    default: {
        TextBox b = chat_box(v);
        box_key(v, &b, key, mods);
    } break;
    }
    return b_true;
}

/* typed, or pasted at once: its lines and tabs stay. All of it or, when there is no room, nothing: never a part without a word */
internal b32 chat_text(View *v, String8 s, b32 typed) {
    Chat *c = &v->talk->chat;
    if (c->menu)
        return b_true;
    if (!c->typing)
        return b_false;
    if (!c->text_len)
        chat_place_settle(v);
    ArenaTemp t = ScratchGet(0, 0);
    String8 in = Str8(PushArrayNoZero(t.arena, u8, s.size + 1), 0);
    for (usize i = 0; i < s.size; i++)
        if (s.str[i] >= 0x20 || s.str[i] == '\n' || s.str[i] == '\t')
            in.str[in.size++] = s.str[i];
    TextBox b = chat_box(v);
    if (!box_put(v, &b, in, typed))
        View_ToastBad(v, TR("too long for one message (32 KB at most): nothing was added"), v->now);
    ScratchRelease(t);
    return b_true;
}

internal b32 chat_click(View *v, Hot *h) {
    Chat *c = &v->talk->chat;
    if (start_click(v, h))
        return b_true;
    switch (h->kind) {
    case Hot_ChatMenu:
        c->menu = !c->menu;
        c->menu_top = 0;
        c->menu_at = NONE; /* a row is lit once the pointer or the arrows are on it */
        return b_true;
    case Hot_ChatPick:
        v->talk->start.chose = b_true;
        chat_attach(v, h->arg);
        return b_true;
    case Hot_ChatLine:
        chat_begin(v);
        if (c->typing) {
            TextBox b = chat_box(v);
            box_press(v, &b, v->mx, v->my, v->down_clicks, (v->down_mods & VMod_Shift) != 0);
        }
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

/* What a session does, as a dot: full when it rests; the same, and it blinks, when it works; in another colour when it
 * waits for a yes; else a ring */
internal void chat_dot(View *v, f32 x, f32 cy, ChatDoes does, b32 ended) {
    f32 d = U(v, 9);
    Color c = ended || does == Chat_Unknown ? v->pal.dim : does == Chat_Asks ? v->pal.out : v->pal.turn;
    if (!ended && does == Chat_Works) {
        v->talk->chat.blinks = b_true;
        if (!blink_on(v))
            c = Fade(c, 0.2f);
    }
    Gfx_Round(v->g, x, cy - d / 2, d, d, d / 2, c);
    if (ended || does == Chat_Unknown)
        Gfx_Round(v->g, x + U(v, 1.5f), cy - d / 2 + U(v, 1.5f), d - U(v, 3), d - U(v, 3), d / 2, v->pal.panel);
}

/* what it does, in words: busy for 2 min; in a narrow row (`since` false) without the time */
internal String8 chat_does_said(View *v, Arena *arena, ChatSession const *s, b32 ended, b32 since) {
    u64 min = since && v->talk->chat.unix_now > s->since ? (v->talk->chat.unix_now - s->since) / 60 : 0;
    if (ended)
        return TR("ended");
    if (v->talk->chat.elsewhere && s == &v->talk->chat.to)
        return TR("reached from another map");
    if (s->away)
        return TR("no connection");
    if (s->does == Chat_Asks)
        return min ? Str8F(arena, TRF("asked for your yes %u min ago"), (u32)min) : TR("asks for your yes");
    if (s->does == Chat_Works)
        return min ? Str8F(arena, TRF("busy for %u min"), (u32)min) : TR("busy");
    return s->does == Chat_Rests ? Str8(0, 0) : TR("what it does is not known");
}

/* over the log: the session's name, what it does, and the others as a number; all of it opens the list of them */
internal void chat_draw_head(View *v, f32 x, f32 y, f32 right) {
    Gfx *g = v->g;
    Chat *c = &v->talk->chat;
    ArenaTemp t = ScratchGet(0, 0);
    f32 fs = U(v, 12.5f), ss = U(v, 11.5f), base = y + U(v, 19), tx = x + U(v, 12);
    u8 buf[160];
    String8 cut;
    right -= U(v, 4); /* (its ground ends before the button that folds the log) */
    spot(v, x + U(v, 4), y + U(v, 4), right - x - U(v, 4), U(v, 22), Hot_ChatMenu, 0, Spot_Pointer);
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
    } else if (!chat_on(v) && c->count) {
        note = c->count == 1 ? TR("1 session open") : Str8F(t.arena, TRF("%u sessions open"), c->count);
    }
    f32 nw = note.size ? g->text_width(g->ctx, Font_Sans, ss, note) : 0;
    if (note.size)
        g->text(g->ctx, Font_Sans, ss, right - nw - U(v, 6), base, note, asks ? v->pal.out : v->pal.dim, 0);
    f32 room = right - nw - U(v, 14) - tx;
    if (!chat_on(v)) {
        String8 title = follows(v) ? TR("FOLLOWING") : TR("Not attached");
        text_fit(v, Font_Bold, ss, title, room, &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Bold, ss, tx, base, cut, follows(v) ? v->pal.in : v->pal.dim, 0);
    } else {
        chat_dot(v, tx, y + U(v, 15), c->to.away ? Chat_Unknown : c->to.does, c->ended);
        tx += U(v, 16);
        room -= U(v, 16);
        /* what it does goes before the end of a long name: it may be a question to the user */
        f32 sign = g->text_width(g->ctx, Font_Sans, ss, Str8Lit(" \xe2\x96\xbe")) + U(v, 8), least = U(v, 60);
        f32 name_w = g->text_width(g->ctx, Font_Bold, fs, chat_name(&c->to));
        String8 does = chat_does_said(v, t.arena, &c->to, c->ended, b_true);
        if (does.size && name_w + sign + g->text_width(g->ctx, Font_Sans, ss, does) > room)
            does = chat_does_said(v, t.arena, &c->to, c->ended, b_false);
        f32 does_w = does.size ? g->text_width(g->ctx, Font_Sans, ss, does) : 0;
        tx += text_fit(v, Font_Bold, fs, chat_name(&c->to), Max(Min(name_w, least), room - sign - does_w), &cut, buf,
                       sizeof(buf));
        g->text(g->ctx, Font_Bold, fs, x + U(v, 28), base, cut, v->pal.in, 0);
        tx += g->text(g->ctx, Font_Sans, ss, tx, base, Str8Lit(" \xe2\x96\xbe"), v->pal.in, 0) + U(v, 8);
        f32 left = right - nw - U(v, 14) - tx;
        if (does.size && left > U(v, 30)) {
            text_fit(v, Font_Sans, ss, does, left + 1, &cut, buf, sizeof(buf));
            g->text(g->ctx, Font_Sans, ss, tx, base, cut,
                    c->to.does == Chat_Asks && !c->ended ? v->pal.out : v->pal.dim, 0);
        }
    }
    ScratchRelease(t);
}

/* those of the session written to; and any whose session has ended, wherever one is now: their words are not lost */
internal b32 chat_wait_shown(View *v, u32 k) {
    ChatMsg *m = &v->talk->chat.waits[k];
    return chat_is(&v->talk->chat.to, m->box, m->box_len) || !chat_find(v, m->box, m->box_len);
}

/* how wide its words may be, and in how many lines they are shown: more are a turn of the arrows away */
internal f32 chat_line_w(View *v, f32 w) {
    return w - U(v, 34);
}
internal u32 chat_line_rows(View *v, f32 w) {
    TextBox b = chat_box(v);
    u32 n;
    box_rows(v, &b, U(v, 13), chat_line_w(v, w), &n);
    return Clamp(1, n, CHAT_LINES);
}

/* On a map of something else than code here: what a message to that session lets it do. Whole, however narrow the log is,
 * as it is a yes; only a very long name is cut in its middle */
internal u32 chat_reads_wrap(View *v, Arena *arena, ChatRead may, f32 w, String8 *lines, u32 most) {
    f32 ss = U(v, 11.5f), room = w - U(v, 24 + 15);
    String8 name = middle_cut(v, arena, Font_Sans, ss, chat_name(&v->talk->chat.to), room);
    b32 can = may == ChatRead_May;
    char const *words = can ? TRF("%.*s may then read this map. What it reads may be sent to its maker.")
                            : TRF("%.*s may not read this map");
    u32 seen = 0;
    for (u32 k = 0; k < v->talk->map_count; k++)
        seen += v->talk->maps[k].seen;
    if (seen > 1 && v->talk->works != v->talk->front) /* `this` would be the one that the line stands on */
        words = can ? TRF("%.*s may then read the map on the right. What it reads may be sent to its maker.")
                    : TRF("%.*s may not read the map on the right");
    else if (seen > 1)
        words = can ? TRF("%.*s may then read the map on the left. What it reads may be sent to its maker.")
                    : TRF("%.*s may not read the map on the left");
    String8 says = Str8F(arena, words, Str8Expand(name));
    return wrap_text(v, Font_Sans, ss, says, room, room, lines, most);
}

/* the lines it has room for: as many as the longer of the two sentences, so that a click moves nothing under the pointer */
internal u32 chat_reads_rows(View *v, f32 w) {
    if (View_ChatMayRead(v) == ChatRead_Nothing)
        return 0;
    ArenaTemp t = ScratchGet(0, 0);
    String8 lines[CHAT_READS_LINES];
    u32 may = chat_reads_wrap(v, t.arena, ChatRead_May, w, lines, ArrayCount(lines));
    u32 not = chat_reads_wrap(v, t.arena, ChatRead_MayNot, w, lines, ArrayCount(lines));
    ScratchRelease(t);
    return Max(may, not);
}

/* The session was open before lopan was set up: what it can't do yet, and what helps */
internal u32 chat_tools_wrap(View *v, f32 w, String8 *lines, u32 most) {
    /* (with another's server in the place of ours a new start brings none) */
    if (!chat_on(v) || v->talk->chat.ended || !v->talk->chat.to.no_tools || v->talk->start.other_server)
        return 0;
    return wrap_text(v, Font_Sans, U(v, 11.5f),
                     TR("It can show nothing on the map until it is started again: /exit, then `claude --continue`"),
                     w - U(v, 24), w - U(v, 24), lines, most);
}

/* What stands under the log, in the room there is for it. The line comes first, then the sentence, whole or not at all,
 * and what goes along */
internal ChatFoot chat_foot(View *v, f32 w, f32 room) {
    ChatFoot f = { 0 };
    if (!chat_any(v))
        return f;
    f32 lh = U(v, 17);
    f.h = U(v, 7 + 5 + 5 + 8);
    f.lines = chat_on(v) ? chat_line_rows(v, w) : 1;
    while (f.lines > 1 && f.h + lh * (f32)f.lines > room)
        f.lines--;
    f.h += lh * (f32)f.lines;
    u32 rows = chat_reads_rows(v, w);
    f32 reads = rows ? U(v, 16) * (f32)rows + U(v, 8) : 0;
    f.reads = rows && f.h + reads <= room;
    f.h += f.reads ? reads : 0;
    String8 lines[CHAT_READS_LINES];
    u32 tools = chat_tools_wrap(v, w, lines, ArrayCount(lines));
    f32 tools_h = tools ? U(v, 16) * (f32)tools + U(v, 6) : 0;
    f.tools = tools && f.h + tools_h <= room;
    f.h += f.tools ? tools_h : 0;
    f.about = chat_on(v) && chat_about(v).size && f.h + U(v, CHAT_ABOUT_H) <= room;
    f.h += f.about ? U(v, CHAT_ABOUT_H) : 0;
    return f;
}

/* why a message isn't with the session yet; `may`: it can be sent all the same; `bad`: something is wrong */
internal String8 chat_wait_said(View *v, Arena *arena, u32 k, b32 *may, b32 *bad) {
    Chat *c = &v->talk->chat;
    ChatMsg *m = &c->waits[k];
    ChatSession *s = chat_find(v, m->box, m->box_len);
    *may = *bad = b_false;
    b32 long_ago = chat_silent(v, m) > CHAT_SIGN_SECONDS && !v->paused;
    if (!s && m->map != v->no && !m->failed)
        return TR("written on another map"); /* (whose sessions are not in the list of this one) */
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
    if (s->away)
        return Str8F(arena, TRF("waits: no connection to %.*s"),
                     Str8Expand(s->machine_len ? Str8(s->machine, s->machine_len) : Str8Lit("lopan-agent")));
    if (chat_after(v, k))
        return TR("waits for the one before it");
    if (s->does == Chat_Rests) {
        *bad = long_ago;
        return *bad ? TR("not taken: its lopan-agent does not answer") : TR("on its way");
    }
    if (s->does == Chat_Unknown) {
        *may = *bad = b_true;
        return TR("not sent: nobody says if it is busy");
    }
    u64 busy = c->unix_now > s->since ? c->unix_now - s->since : 0;
    if (s->does != Chat_Rests && busy >= CHAT_BUSY_SECONDS) {
        *may = b_true;
        return s->does == Chat_Asks ? chat_does_said(v, arena, s, b_false, b_true)
                                    : Str8F(arena, TRF("looks busy for %u min"), (u32)(busy / 60));
    }
    if (s->does == Chat_Asks)
        return TR("waits: it asked for your yes in its terminal");
    return TR("waits: busy");
}

/* the x that takes something away */
internal void chat_cross(View *v, f32 x, f32 y, f32 s, u32 kind, u32 arg) {
    b32 over = spot(v, x, y, s, s, kind, arg, Spot_Pointer);
    String8 cross = Str8Lit("\xc3\x97");
    f32 fs = U(v, 14), w = v->g->text_width(v->g->ctx, Font_Sans, fs, cross);
    v->g->text(v->g->ctx, Font_Sans, fs, x + (s - w) / 2, y + s * 0.74f, cross, over ? v->pal.out : v->pal.dim, 0);
}

/* ... of those that are told so in the log: nothing while it is just being handed on */
internal String8 chat_note(View *v, Arena *arena, u32 k, b32 *may, b32 *bad) {
    ChatMsg *m = &v->talk->chat.waits[k];
    String8 why = chat_wait_said(v, arena, k, may, bad);
    return chat_handed(v, m) && !*bad ? Str8(0, 0) : why;
}

internal u32 chat_wait_of(View *v, LogEntry const *e) {
    for (u32 k = 0; k < v->talk->chat.wait_count; k++)
        if (v->talk->chat.waits[k].entry == e->no)
            return k;
    return NONE;
}

/* once handed on it can't be taken back; and what can be done is said, or it isn't there */
internal b32 chat_can_back(View *v, u32 k) {
    ArenaTemp t = ScratchGet(0, 0);
    b32 may, bad, said = chat_note(v, t.arena, k, &may, &bad).size != 0;
    ScratchRelease(t);
    ChatMsg *m = &v->talk->chat.waits[k];
    return said && !m->back && (!m->got || bad);
}

/* what stands to the right of a note: the x, and `send anyway` */
internal f32 chat_note_right(View *v, b32 may) {
    return U(v, 24) + (may ? v->g->text_width(v->g->ctx, Font_Bold, U(v, 11.5f), TR("send anyway")) + U(v, 14) : 0);
}

/* what is said under one that waits, in lines */
internal u32 chat_note_lines(View *v, Arena *arena, u32 k, f32 w, String8 *lines) {
    b32 may, bad;
    String8 why = chat_note(v, arena, k, &may, &bad);
    f32 room = Max(U(v, 60), log_text_w(v, w) - chat_note_right(v, may));
    return why.size ? wrap_text(v, Font_Sans, U(v, 11.5f), why, room, room, lines, CHAT_NOTE_LINES) : 0;
}

/* ... at y, and what can be done */
internal void chat_draw_note(View *v, u32 k, f32 x, f32 w, f32 tx, f32 y) {
    Gfx *g = v->g;
    ArenaTemp t = ScratchGet(0, 0);
    String8 lines[CHAT_NOTE_LINES];
    b32 may, bad;
    chat_wait_said(v, t.arena, k, &may, &bad);
    u32 n = chat_note_lines(v, t.arena, k, w, lines);
    f32 ss = U(v, 11.5f), lh = log_line_h(v), end = x + log_text_x(v, w) + log_text_w(v, w);
    for (u32 i = 0; i < n; i++)
        g->text(g->ctx, Font_Sans, ss, tx, y + lh * ((f32)i + 0.76f), lines[i], bad ? v->pal.out : v->pal.dim, 0);
    if (n && chat_can_back(v, k))
        chat_cross(v, end - lh, y, lh, Hot_ChatDrop, k);
    if (n && may) {
        String8 all = TR("send anyway");
        f32 aw = g->text_width(g->ctx, Font_Bold, ss, all), at = end - U(v, 24) - aw;
        spot(v, at - U(v, 6), y, aw + U(v, 12), lh, Hot_ChatNow, k, Spot_Pointer);
        g->text(g->ctx, Font_Bold, ss, at, y + lh * 0.76f, all, v->pal.link, 0);
    }
    ScratchRelease(t);
}

/* The sentence, with a dot as the signs of those who read have it: in its colour, it may. A click takes that out, or
 * puts it back. How high it is */
internal f32 chat_draw_reads(View *v, f32 x, f32 y, f32 w) {
    u32 rows = chat_reads_rows(v, w);
    if (!rows)
        return 0;
    Gfx *g = v->g;
    Chat *c = &v->talk->chat;
    ArenaTemp t = ScratchGet(0, 0);
    String8 lines[CHAT_READS_LINES];
    ChatRead may = View_ChatMayRead(v);
    u32 n = chat_reads_wrap(v, t.arena, may, w, lines, ArrayCount(lines));
    f32 lh = U(v, 16), h = lh * (f32)rows + U(v, 4), dot = U(v, 7);
    c->reads_x = x + U(v, 4);
    c->reads_y = y - U(v, 2);
    c->reads_w = w - U(v, 8);
    c->reads_h = h;
    c->reads_hot = v->hot_count;
    if (!chat_reads_asked(v) && spot(v, c->reads_x, c->reads_y, c->reads_w, c->reads_h, Hot_ChatReads, 0, Spot_Pointer))
        tip_ask(v, x, w, y, h,
                may == ChatRead_May ? TR("Click to take that out: it then gets your message, and not the map.")
                : chat_reads_no(v)  ? TR("Click to be asked again.")
                                    : TR("Click to let it read this map, with your next message."));
    f32 top = y + lh * (f32)(rows - n) / 2; /* (the shorter one stands in the middle) */
    Gfx_Round(g, x + U(v, 12), top + (lh - dot) / 2, dot, dot, dot / 2, may == ChatRead_May ? v->pal.in : v->pal.dim);
    for (u32 k = 0; k < n; k++)
        g->text(g->ctx, Font_Sans, U(v, 11.5f), x + U(v, 12 + 15), top + lh * ((f32)k + 0.75f), lines[k], v->pal.dim,
                0);
    ScratchRelease(t);
    return h + U(v, 4);
}

/* When all is drawn: does the sentence stand there whole, with nothing over it? Else it is as if it had not been said */
internal void chat_reads_look(View *v) {
    Chat *c = &v->talk->chat;
    f32 x = c->reads_x, y = c->reads_y, w = c->reads_w, h = c->reads_h;
    f32 top = v->talk->log.y + U(v, 30); /* in its panel, under the session's name */
    b32 seen = h > 0 && x >= 0 && y >= top && x + w <= v->W && y + h <= Min(v->H, v->talk->log.y + v->talk->log.h) &&
               v->hot_count < MAX_HOT;
    for (u32 k = c->reads_hot; seen && k < v->hot_count; k++) {
        Hot *over = &v->hot[k];
        if (over->kind != Hot_ChatReads && over->x < x + w && x < over->x + over->w && over->y < y + h &&
            y < over->y + over->h)
            seen = b_false;
    }
    if (seen)
        chat_reads_shown(v);
    else
        c->reads_of = 0;
}

/* under the log: what goes along, whether it may read the map, and the line */
internal void chat_draw_foot(View *v, ChatFoot const *f, f32 x, f32 y, f32 w) {
    Gfx *g = v->g;
    Chat *c = &v->talk->chat;
    u8 buf[400];
    String8 cut;
    f32 lh = U(v, 17), fs = U(v, 13), tx = x + U(v, 12);
    g->rect(g->ctx, x, y, w, Max(1, U(v, 1)), v->pal.panel_line);
    y += U(v, 7);
    String8 about = f->about ? chat_about(v) : Str8(0, 0);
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
        y += U(v, CHAT_ABOUT_H);
    }
    if (f->tools) {
        String8 lines[CHAT_READS_LINES];
        u32 n = chat_tools_wrap(v, w, lines, ArrayCount(lines));
        for (u32 k = 0; k < n; k++, y += U(v, 16))
            g->text(g->ctx, Font_Sans, U(v, 11.5f), tx, y + U(v, 12), lines[k], v->pal.dim, 0);
        y += U(v, 6);
    }
    if (f->reads)
        y += chat_draw_reads(v, x, y, w);
    /* the line stands in a frame, which says who has the keys as the editor's does: in this colour it has */
    u32 n = f->lines;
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
    if (!c->text_len) {
        text_fit(v, Font_Sans, fs, hint, fw - U(v, 16), &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs, tx, y + lh * 0.78f, cut, v->pal.dim, 0);
    }
    TextBox line = chat_box(v);
    box_draw(v, &line, fs, tx, y, chat_line_w(v, w), lh, n, c->typing);
    ScratchRelease(t);
}

/* ---- the list of the sessions, over the log ---- */

/* what the list has, from the top: a heading, a session, `none`, one that can't be written to, or a sentence */
typedef enum {
    ChatRow_Heading,
    ChatRow_Session,
    ChatRow_None,
    ChatRow_Pale,
    ChatRow_Command, /* to be copied by a click: StartDo_*, `at` */
    ChatRow_Said
} ChatRowKind;

typedef struct {
    ChatRowKind kind;
    u32 at; /* the session; `none` is the one after the last */
    String8 text;
    f32 h;
} ChatRow;

#define CHAT_ROWS (SESSIONS_MOST + 48)

/* a folder in the room there is: what is at its end tells it from others, so its beginning goes first */
internal f32 folder_fit(View *v, f32 fs, String8 folder, f32 room, String8 *cut, Arena *arena) {
    Gfx *g = v->g;
    String8 rest = folder, shown = folder;
    f32 w = g->text_width(g->ctx, Font_Sans, fs, shown);
    while (w > room) {
        usize slash = Str8FindByte(Str8Skip(rest, 1), '/');
        if (slash == STR8_NOT_FOUND) {
            u8 *buf = PushArrayNoZero(arena, u8, shown.size + 8);
            return text_fit(v, Font_Sans, fs, shown, room, cut, buf, (u32)shown.size + 8);
        }
        rest = Str8Skip(rest, slash + 1);
        shown = Str8Cat2(arena, Str8Lit("\xe2\x80\xa6"), rest);
        w = g->text_width(g->ctx, Font_Sans, fs, shown);
    }
    *cut = shown;
    return w;
}

/* a sentence, in as many rows as it takes */
internal void chat_rows_words(View *v, String8 text, f32 w, f32 h, ChatRow *rows, u32 *n) {
    String8 lines[8];
    u32 count = wrap_text(v, Font_Sans, U(v, 11.5f), text, w - U(v, 24), w - U(v, 24), lines, ArrayCount(lines));
    for (u32 k = 0; k < count; k++)
        rows[(*n)++] = (ChatRow){ ChatRow_Said, 0, lines[k], U(v, h) };
}

internal u32 chat_rows(View *v, Arena *arena, f32 w, ChatRow *rows) {
    Chat *c = &v->talk->chat;
    u32 n = 0;
#define ROW(kind_, at_, text_, h_)                                                                                     \
    rows[n++] = (ChatRow) {                                                                                            \
        kind_, at_, text_, U(v, h_)                                                                                    \
    }
    for (u32 k = 0; k < c->count; k++) {
        ChatSession *s = &c->all[k];
        if (!k || s->belongs != c->all[k - 1].belongs)
            ROW(ChatRow_Heading, 0, s->belongs ? TR("Sessions open on this project") : TR("Sessions in other folders"),
                26);
        ROW(ChatRow_Session, k, Str8(0, 0), s->last_len || !s->belongs || s->machine_len ? 40 : 26);
    }
    if (chat_on(v))
        ROW(ChatRow_None, c->count, Str8(0, 0), 26);
    /* why no session of the map's machine is there, and what helps */
    if (v->talk->start.no_line && v->talk->start.name_len) {
        ROW(ChatRow_Heading, 0, start_title(v, arena, Start_Line), 26);
        chat_rows_words(v, start_line_said(v, arena), w, 17, rows, &n);
        if (start_line_helps(v) != NONE)
            ROW(ChatRow_Command, start_line_helps(v), Str8(0, 0), 28 + 9);
    }
    ChatSession *pale = c->all + c->count;
    u32 older = 0;
    for (u32 k = 0; k < c->pale_count; k++)
        older += pale[k].older;
    if (c->pale_count > older || c->other_count)
        ROW(ChatRow_Heading, 0, TR("Can't be written to"), 26);
    for (u32 k = 0; k < c->pale_count; k++)
        if (!pale[k].older)
            ROW(ChatRow_Pale, c->count + k, Str8(0, 0), 40);
    for (u32 k = 0; k < c->other_count; k++)
        ROW(ChatRow_Said, 0,
            Str8F(arena, TRF("%.*s: can't be written to from here"),
                  Str8Expand(Str8(c->others[k].name, c->others[k].name_len))),
            20);
    for (u32 k = 0, before = 0; k < c->pale_count; k++) { /* (often many: a line for each folder) */
        if (!pale[k].older)
            continue;
        if (!before++)
            ROW(ChatRow_Heading, 0, Str8(pale[k].why_not, pale[k].why_len), 26);
        String8 folder = Str8(pale[k].folder, pale[k].folder_len);
        u32 same = 0, first = NONE;
        for (u32 j = 0; j < c->pale_count; j++)
            if (pale[j].older && Str8Match(folder, Str8(pale[j].folder, pale[j].folder_len)) &&
                pale[j].machine_len == pale[k].machine_len) {
                first = Min(first, j);
                same++;
            }
        if (first != k)
            continue;
        String8 at = pale[k].machine_len
                         ? Str8F(arena, "    %.*s:  ", (int)pale[k].machine_len, (char *)pale[k].machine)
                         : Str8Lit("    ");
        f32 at_w = v->g->text_width(v->g->ctx, Font_Sans, U(v, 11.5f), at) - U(v, 16);
        folder_fit(v, U(v, 11.5f), folder, w - U(v, same > 1 ? 70 : 40) - Max(0, at_w), &folder, arena);
        ROW(ChatRow_Said, 0,
            same > 1 ? Str8F(arena, "%.*s%.*s  \xc3\x97 %u", Str8Expand(at), Str8Expand(folder), same)
                     : Str8Cat2(arena, at, folder),
            18);
    }
    if (c->left_out)
        ROW(ChatRow_Said, 0, Str8F(arena, TRF("%u more run, too many for this list"), c->left_out), 20);
    /* what to do, then; or where one looks for a session that isn't here. (Without a line to the map's machine nothing that is
     * set up there would bring one: that was said) */
    if (v->talk->start.no_line && v->talk->start.name_len)
        return n;
    ROW(ChatRow_Heading, 0,
        c->count || c->pale_count || c->other_count ? TR("Is one missing?")
                                                    : TR("No agent's session runs that lopan knows of"),
        26);
    if (v->talk->start.no_line) {
        chat_rows_words(v, start_line_said(v, arena), w, 17, rows, &n);
        return n;
    }
    String8 machine = start_machine(v);
    chat_rows_words(v,
                    machine.size ? Str8F(arena, TRF("Claude Code on %.*s needs this, once:"), Str8Expand(machine))
                                 : TR("Claude Code needs this, once:"),
                    w, 21, rows, &n);
    ROW(ChatRow_Command, StartDo_SetupClaude, Str8(0, 0), 28 + 9);
    chat_rows_words(v, TR("A session that was open before that, or before lopan was updated: start it again."), w, 17,
                    rows, &n);
#undef ROW
    return n;
}

/* what stands in a session's row: who it is and what it does; under that where it works, or what it said last */
internal void chat_draw_session(View *v, Arena *arena, ChatSession *s, f32 x, f32 y, f32 w) {
    Gfx *g = v->g;
    Chat *c = &v->talk->chat;
    b32 pale = s->why_len != 0, here = chat_is(&c->to, s->id, s->id_len);
    f32 ss = U(v, 11.5f), fs = U(v, 12.5f), tx = x + U(v, 28), right = x + w - U(v, 12);
    u8 buf[400];
    String8 cut;
    chat_dot(v, x + U(v, 12), y + U(v, 13), pale || s->away ? Chat_Unknown : s->does, b_false);
    String8 does = here ? TR("attached") : pale ? Str8(0, 0) : chat_does_said(v, arena, s, b_false, b_true);
    /* (the name goes first: the time is left out where they don't both fit) */
    f32 name_w = g->text_width(g->ctx, Font_Bold, fs, chat_name(s));
    if (!here && !pale && name_w + U(v, 10) + g->text_width(g->ctx, Font_Sans, ss, does) > right - tx)
        does = chat_does_said(v, arena, s, b_false, b_false);
    f32 dw = text_fit(v, Font_Sans, ss, does, (right - tx) * 0.5f, &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, ss, right - dw, y + U(v, 17), cut,
            s->does == Chat_Asks && !here ? v->pal.out : v->pal.dim, 0);
    text_fit(v, Font_Bold, fs, chat_name(s), right - tx - dw - U(v, 10), &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Bold, fs, tx, y + U(v, 17), cut, pale || s->away ? v->pal.dim : v->pal.ink, 0);

    String8 why = Str8(s->why_not, s->why_len), last = pale ? why : Str8(s->last, s->last_len);
    f32 at = tx, base = y + U(v, 33);
    if (s->machine_len) {
        text_fit(v, Font_Sans, ss, Str8(s->machine, s->machine_len), (right - tx) * 0.4f, &cut, buf, sizeof(buf));
        at += g->text(g->ctx, Font_Sans, ss, at, base, cut, v->pal.ink, 0);
        if ((!s->belongs && s->folder_len) || last.size)
            at += g->text(g->ctx, Font_Sans, ss, at, base, Str8Lit("  \xc2\xb7  "), v->pal.dim, 0);
    }
    if (!s->belongs && s->folder_len) {
        f32 most = (right - at) * (last.size ? 0.5f : 1);
        folder_fit(v, ss, Str8(s->folder, s->folder_len), most, &cut, arena);
        at += g->text(g->ctx, Font_Sans, ss, at, base, cut, v->pal.dim, 0);
        if (last.size)
            at += g->text(g->ctx, Font_Sans, ss, at, base, Str8Lit("  \xc2\xb7  "), v->pal.dim, 0);
    }
    text_fit(v, Font_Sans, ss, last, right - at, &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, ss, at, base, cut, v->pal.dim, 0);
}

internal void chat_draw_menu(View *v, f32 x, f32 y, f32 w, f32 room) {
    Gfx *g = v->g;
    Chat *c = &v->talk->chat;
    if (!c->menu)
        return;
    if (c->menu_at >= c->count + (chat_on(v) ? 1 : 0))
        c->menu_at = NONE;
    ArenaTemp t = ScratchGet(0, 0);
    ChatRow *rows = PushArray(t.arena, ChatRow, CHAT_ROWS);
    u32 n = chat_rows(v, t.arena, w, rows);
    f32 all = U(v, 6), h;
    for (u32 k = 0; k < n; k++) {
        b32 chosen = (rows[k].kind == ChatRow_Session || rows[k].kind == ChatRow_None) && rows[k].at == c->menu_at;
        if (chosen && c->menu_keyed) /* the row that the arrows chose is brought into sight, a heading over it too */
            c->menu_top = Clamp(all + rows[k].h + U(v, 6) - Max(room, U(v, 70)), c->menu_top, Max(0, all - U(v, 32)));
        all += rows[k].h;
    }
    c->menu_keyed = b_false;
    h = Min(all, Max(room, U(v, 70)));
    c->menu_over = all - h;
    c->menu_top = Clamp(0, c->menu_top, c->menu_over);

    panel(v, x, y, w, h);
    c->menu_surface = v->surface.now;
    u32 first_hot = v->hot_count;
    g->clip(g->ctx, x, y, w, h);
    f32 ry = y - roundf(c->menu_top), ground = x + U(v, 4), ground_w = w - U(v, 8) - (c->menu_over > 0 ? U(v, 8) : 0);
    c->menu_y = ry + U(v, 26 + 13);
    for (u32 k = 0; k < n; ry += rows[k++].h) {
        ChatRow *r = &rows[k];
        if (ry + r->h <= y || ry >= y + h)
            continue;
        if (r->kind == ChatRow_Session || r->kind == ChatRow_None)
            spot(v, ground, ry, ground_w, r->h, Hot_ChatPick, r->at, r->at == c->menu_at ? Spot_Yes : Spot_No);
        if (r->kind == ChatRow_Session || r->kind == ChatRow_Pale) {
            b32 blinks = c->blinks;
            chat_draw_session(v, t.arena, &c->all[r->at], x, ry, ground_w + U(v, 8));
            if (ry + U(v, 18) <= y || ry + U(v, 8) >= y + h)
                c->blinks = blinks; /* its dot is out of the list's sight */
            continue;
        }
        if (r->kind == ChatRow_Command) {
            draw_command(v, r->at, x, ry, ground_w + U(v, 8));
            continue;
        }
        u8 buf[600];
        String8 cut;
        b32 none = r->kind == ChatRow_None;
        text_fit(v, Font_Sans, U(v, none ? 12.5f : 11.5f), none ? TR("none") : r->text, w - U(v, none ? 40 : 24), &cut,
                 buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, U(v, none ? 12.5f : 11.5f), x + U(v, none ? 28 : 12),
                ry + (r->kind == ChatRow_Said ? U(v, 13) : U(v, 18)), cut, none ? v->pal.ink : v->pal.dim, 0);
    }
    g->unclip(g->ctx);
    hots_within(v, first_hot, y, h);
    if (c->menu_over > 0) { /* how far down it is */
        f32 bar = Max(U(v, 24), h * h / all), top = y + (h - bar) * c->menu_top / c->menu_over;
        Gfx_Round(g, x + w - U(v, 7), top, U(v, 3), bar, U(v, 1.5f), Fade(v->pal.dim, 0.55f));
    }
    ScratchRelease(t);
}

/* is it what lies uppermost there? */
internal b32 chat_menu_under(View *v, f32 x, f32 y) {
    return v->talk->chat.menu && surface_at(v, x, y) == v->talk->chat.menu_surface;
}

internal void chat_menu_scroll(View *v, f32 px) {
    v->talk->chat.menu_top = Clamp(0, v->talk->chat.menu_top + px, v->talk->chat.menu_over);
}

/* for a script: what there is of it, and where to click */
internal void chat_state(View *v, Out *o) {
    Chat *c = &v->talk->chat;
    char const *does[] = { "unknown", "rests", "works", "asks" };
    OutF(o, "sessions %u\nchat_others %u\n", c->count, c->other_count);
    start_state(v, o);
    for (u32 k = c->count; k < c->count + c->pale_count; k++)
        OutF(o, "chat_pale %.*s: %.*s\n", (int)c->all[k].folder_len, (char *)c->all[k].folder, (int)c->all[k].why_len,
             (char *)c->all[k].why_not);
    for (u32 k = 0; k < c->count; k++)
        if (c->all[k].machine_len || c->all[k].away)
            OutF(o, "chat_there %.*s on %.*s%s\n", Str8Expand(chat_name(&c->all[k])), (int)c->all[k].machine_len,
                 (char *)c->all[k].machine, c->all[k].away ? ", no connection" : "");
    if (chat_on(v))
        OutF(o, "chat_to %.*s\nchat_does %s\n", Str8Expand(chat_name(&c->to)), c->ended ? "ended" : does[c->to.does]);
    OutF(o, "chat_typing %d\nchat_menu %d\nchat_text %.*s\nchat_about %.*s\n", c->typing, c->menu, (int)c->text_len,
         (char *)c->text, Str8Expand(chat_about(v)));
    OutF(o, "chat_cursor %u %u\n", c->caret.at, c->caret.from);
    for (u32 k = 0; k < c->wait_count; k++) {
        ArenaTemp t = ScratchGet(&o->arena, 1);
        b32 may, bad;
        String8 why = chat_wait_said(v, t.arena, k, &may, &bad);
        OutF(o, "chat_waits %.*s: %.*s%s\n", (int)c->waits[k].text_len, (char *)c->waits[k].text, Str8Expand(why),
             may ? " +" : "");
        ScratchRelease(t);
    }
    for (u32 k = 0; k < v->hot_count; k++) /* what takes one back */
        if (v->hot[k].kind == Hot_ChatDrop && v->hot[k].h > 0)
            OutF(o, "chat_drop_at %d %d\n", (int)(v->hot[k].x + v->hot[k].w / 2), (int)(v->hot[k].y + v->hot[k].h / 2));
    if (v->talk->log.w > 0 && !v->talk->log.folded && chat_any(v))
        OutF(o, "chat_at %d %d %d %d %d\n", (int)(v->talk->log.x + U(v, 40)), (int)c->head_y, (int)c->line_y,
             (int)c->about_y, (int)(c->menu ? c->menu_y : 0));
    if (c->reads_h > 0)
        OutF(o, "reads_at %d %d\n", (int)(c->reads_x + c->reads_w / 2), (int)(c->reads_y + c->reads_h / 2));
}
