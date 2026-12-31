/*
 * The log: what changed, what was said, and what agents do, the newest at the
 * foot. While one writes to an agent's session it is the chat (view_chat.c has
 * the sessions and the line to write in).
 *
 * Four things, kept apart:
 *   the entries     what there is to read, each by a number that is never given
 *                   twice. The text is whole; when there is too much of it, the
 *                   oldest go
 *   what is open    by the entry's number. Only a click on it changes that
 *   the layout      how each is broken into lines and how tall it is, kept until
 *                   its text, the width, the letters or its fold are others; where
 *                   each stands is the sum of those before it. Drawing, the
 *                   wheel, the bar and clicks all ask this one
 *   the place       how far down the reader is, in pixels, held by an entry they
 *                   see: whatever comes, goes, opens or folds elsewhere, that one
 *                   stays where it is. At the foot it stays with the newest
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* A place named by someone else (an agent, the inbox): a node id, path:line
 * (the smallest place over that line), or a path. NONE if there is none. */
internal u32 place_find(View *v, String8 place) {
    return v->ix ? Idx_Place(v->ix, place) : NONE;
}

/* ---- what agents write: a little markdown ---- */

enum {
    Md_Plain,
    Md_Bold,
    Md_Code,
    Md_Em,
    Md_Link,  /* code that names one place on the map */
    Md_Block, /* code on lines of its own, their ends too */
    Md_Cell   /* what stands between two cells of a table */
};

internal b32 md_word(u8 c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 0x80;
}

/* the marker `m` (1 or 2 bytes) closes again on this line, after some text */
internal b32 md_closes(String8 s, usize from, String8 m) {
    for (usize k = from + 1; k + m.size <= s.size && s.str[k] != '\n'; k++)
        if (MemMatch(s.str + k, m.str, m.size) && s.str[k - 1] != ' ')
            return b_true;
    return b_false;
}

/* the line that parts a table's head from its rows: |---|:--:| */
internal b32 md_table_rule(String8 line) {
    b32 dash = b_false, bar = b_false;
    for (usize i = 0; i < line.size; i++) {
        u8 c = line.str[i];
        if (c != '-' && c != '|' && c != ':' && c != ' ' && c != '\r')
            return b_false;
        dash |= c == '-';
        bar |= c == '|';
    }
    return dash && bar;
}

/* Markdown, as agents write it, to plain text and a style per byte: **bold**,
 * *em* and _em_ (not the _ in snake_case), `code`, # headings (bold), - and
 * * lists (a bullet), > quotes (em), ``` blocks (code), [links](url) (the
 * words only), and tables: each row a line, its cells apart, the head bold; a panel is seldom as wide as
 * their columns. What does not close is left as it was written. */
internal u32 md_plain(String8 s, u8 *out, u8 *style, u32 cap) {
    u32 n = 0;
    b32 bold = b_false, em = b_false, fence = b_false;
    b32 table = b_false, row = b_false, head = b_false; /* in one; in a row of it; in the first */
#define PUT(c, st)                                                                                                     \
    do {                                                                                                               \
        if (n < cap) {                                                                                                 \
            out[n] = (c);                                                                                              \
            style[n] = (st);                                                                                           \
            n++;                                                                                                       \
        }                                                                                                              \
    } while (0)
    for (usize i = 0; i < s.size;) {
        b32 line_start = i == 0 || s.str[i - 1] == '\n';
        if (line_start) {
            usize j = i;
            while (j < s.size && s.str[j] == ' ')
                j++;
            String8 rest = Str8Skip(s, j);
            if (Str8HasPrefix(rest, Str8Lit("```"))) { /* a fence: the line itself goes */
                fence = !fence;
                while (j < s.size && s.str[j] != '\n')
                    j++;
                i = j < s.size ? j + 1 : j;
                continue;
            }
            if (fence) {
                for (; i < s.size && s.str[i] != '\n'; i++)
                    PUT(s.str[i], Md_Block);
                if (i < s.size) {
                    PUT('\n', Md_Block);
                    i++;
                }
                continue;
            }
            String8 after = rest, line = Str8Eat(&after, '\n');
            b32 cells = Str8FindByte(line, '|') != STR8_NOT_FOUND;
            head = cells && !table && after.size &&
                   md_table_rule(Str8Prefix(after, Min(after.size, Str8FindByte(after, '\n'))));
            row = head || (table && cells);
            table = row;
            if (row && !head && md_table_rule(line)) {
                i = Min(s.size, j + line.size + 1);
                continue;
            }
            if (row) {
                i = j;
                while (i < s.size && (s.str[i] == '|' || s.str[i] == ' '))
                    i++;
                if (i >= s.size)
                    break;
            }
            usize h = j;
            while (h < s.size && s.str[h] == '#')
                h++;
            if (h > j && h - j <= 6 && h < s.size && s.str[h] == ' ') { /* a heading: the line in bold */
                for (i = h + 1; i < s.size && s.str[i] != '\n'; i++)
                    PUT(s.str[i], Md_Bold);
                continue;
            }
            if (j + 1 < s.size && (s.str[j] == '-' || s.str[j] == '*' || s.str[j] == '+') && s.str[j + 1] == ' ') {
                for (usize k = i; k < j; k++)
                    PUT(' ', Md_Plain);
                PUT(0xe2, Md_Plain);
                PUT(0x80, Md_Plain);
                PUT(0xa2, Md_Plain);
                PUT(' ', Md_Plain); /* • */
                i = j + 2;
                continue;
            }
            if (j < s.size && s.str[j] == '>') {
                i = j + 1;
                if (i < s.size && s.str[i] == ' ')
                    i++;
                em = b_true;
            }
        }
        u8 c = s.str[i];
        if (row && c == '|') { /* the next cell, if there is one */
            while (n && out[n - 1] == ' ')
                n--;
            i++;
            while (i < s.size && (s.str[i] == ' ' || s.str[i] == '\r'))
                i++;
            if (i < s.size && s.str[i] != '\n')
                for (char const *k = "  \xc2\xb7  "; *k; k++)
                    PUT((u8)*k, Md_Cell);
            continue;
        }
        if (c == '\n') {
            PUT('\n', Md_Plain);
            i++;
            row = head = b_false;
            em = b_false;
            bold = b_false;
            continue;
        }
        if (c == '`') {
            usize e = i + 1;
            while (e < s.size && s.str[e] != '`' && s.str[e] != '\n')
                e++;
            if (e < s.size && s.str[e] == '`' && e > i + 1) {
                for (usize k = i + 1; k < e; k++)
                    PUT(s.str[k], Md_Code);
                i = e + 1;
                continue;
            }
        }
        if ((c == '*' || c == '_') && i + 1 < s.size && s.str[i + 1] == c) {
            String8 m = Str8(s.str + i, 2);
            if (bold || md_closes(s, i + 1, m)) {
                bold = !bold;
                i += 2;
                continue;
            }
        }
        if (c == '*' || c == '_') {
            b32 inside_word = c == '_' && i && md_word(s.str[i - 1]) && i + 1 < s.size && md_word(s.str[i + 1]);
            if (!inside_word &&
                (em || (i + 1 < s.size && s.str[i + 1] != ' ' && md_closes(s, i, Str8(s.str + i, 1))))) {
                em = !em;
                i++;
                continue;
            }
        }
        if (c == '[') {
            usize e = i + 1;
            while (e < s.size && s.str[e] != ']' && s.str[e] != '\n')
                e++;
            if (e + 1 < s.size && s.str[e] == ']' && s.str[e + 1] == '(') {
                usize u = e + 2;
                while (u < s.size && s.str[u] != ')' && s.str[u] != '\n')
                    u++;
                if (u < s.size && s.str[u] == ')') {
                    for (usize k = i + 1; k < e; k++)
                        PUT(s.str[k], bold || head ? Md_Bold : em ? Md_Em : Md_Plain);
                    i = u + 1;
                    continue;
                }
            }
        }
        PUT(c, bold || head ? Md_Bold : em ? Md_Em : Md_Plain);
        i++;
    }
#undef PUT
    while (n && (out[n - 1] == '\n' || out[n - 1] == ' '))
        n--;
    return n;
}

/* A place as an agent writes it in a sentence: what place_find knows, or a
 * name that only one place on the map has, also with () behind it */
internal u32 place_named(View *v, String8 name) {
    if (name.size > 2 && Str8Match(Str8Skip(name, name.size - 2), Str8Lit("()")))
        name.size -= 2;
    u32 at = place_find(v, name);
    if (at != NONE || !v->ix || name.size < 2)
        return at;
    for (u32 i = 0; i < v->ix->node_count; i++) {
        if (N(v, i)->name.size != name.size || !Str8Match(N(v, i)->name, name))
            continue;
        if (at != NONE)
            return NONE; /* which of them is meant isn't known */
        at = i;
    }
    return at;
}

/* ---- the entries ---- */

internal b32 log_waits(LogNo no) {
    return no >= LOG_WAITS_NO;
}

internal u32 log_slot(LogNo no) {
    return log_waits(no) ? LOG_ROOM + (u32)(no % LOG_WAITS) : (u32)(no % LOG_ROOM);
}

internal u32 log_count(View *v) {
    return (u32)(v->talk->log.next - v->talk->log.first);
}

/* the entry of a number; 0 if it has gone */
internal LogEntry *log_entry(View *v, LogNo no) {
    b32 there =
        log_waits(no) ? v->talk->log.all[log_slot(no)].no == no : no >= v->talk->log.first && no < v->talk->log.next;
    return there ? &v->talk->log.all[log_slot(no)] : 0;
}

/* ... of a click: what it was on says the slot, which is its own as long as it is there */
internal LogEntry *log_clicked(View *v, u32 slot) {
    return slot < LOG_ROOM + LOG_WAITS ? log_entry(v, v->talk->log.all[slot].no) : 0;
}

internal LogEntry *log_newest(View *v) {
    return log_count(v) ? log_entry(v, v->talk->log.next - 1) : 0;
}

internal b32 log_open(View *v, LogNo no) {
    return v->talk->log.opened[log_slot(no)] == no;
}

internal usize log_bytes(LogEntry const *e) {
    return e->who.size + e->where.size + e->places.size + e->text.size * (e->style ? 2 : 1);
}

/* its things go; what is left of it is its text, in the arena */
internal void log_empty(Log *l, u32 slot) {
    l->live -= log_bytes(&l->all[slot]);
    l->opened[slot] = l->laid[slot].no = 0;
    MemZero(&l->all[slot], sizeof(l->all[slot]));
}

internal void log_drop_oldest(View *v) {
    Log *l = &v->talk->log;
    u32 slot = log_slot(l->first);
    if (l->place.at == l->first && l->laid[slot].no == l->first) {
        l->place.off += l->laid[slot].h; /* the next takes over, from where it stands */
        l->place.at++;
    }
    log_empty(l, slot);
    l->first++;
}

/* the arena has what is there, and what was: when that is the more, what is there moves to a new one */
internal void log_tidy(View *v) {
    Log *l = &v->talk->log;
    if (l->arena && ArenaPos(l->arena) < 2 * l->live + MB(1))
        return;
    Arena *next = ArenaAlloc(GB(1));
    for (u32 slot = 0; slot < ArrayCount(l->all); slot++) {
        LogEntry *e = &l->all[slot];
        if (!e->no)
            continue;
        e->who = Str8Copy(next, e->who);
        e->where = Str8Copy(next, e->where);
        e->places = Str8Copy(next, e->places);
        e->text = Str8Copy(next, e->text);
        if (e->style)
            e->style = Str8Copy(next, Str8(e->style, e->text.size)).str;
    }
    if (l->arena)
        ArenaRelease(l->arena);
    l->arena = next;
}

internal void log_clear(View *v) {
    Log *l = &v->talk->log;
    while (log_count(v))
        log_drop_oldest(v);
    for (u32 k = 0; k < LOG_WAITS; k++)
        log_empty(l, LOG_ROOM + k);
    MemZero(&l->place, sizeof(l->place));
    MemZero(l->kept, sizeof(l->kept));
    l->count = 0;
    l->glide = 0;
}

/* a text of an agent's, without its markdown; after what the entry has already, if there is something */
internal void log_text_add(View *v, LogEntry *e, String8 md) {
    Log *l = &v->talk->log;
    ArenaTemp t = ScratchGet(&l->arena, 1);
    usize most =
        6 * md.size + 16; /* (a list's sign, and what parts a table's cells, is longer than what is written for it) */
    u8 *plain = PushArrayNoZero(t.arena, u8, most), *style = PushArrayNoZero(t.arena, u8, most);
    usize n = md_plain(md, plain, style, (u32)most), had = e->text.size, gap = had ? 2 : 0;
    u8 *text = PushArrayNoZero(l->arena, u8, had + gap + n + 1), *styles = PushArray(l->arena, u8, had + gap + n + 1);
    MemCopy(text, e->text.str, had);
    if (had)
        MemCopy(styles, e->style, had);
    MemSet(text + had, '\n', gap);
    MemCopy(text + had + gap, plain, n);
    MemCopy(styles + had + gap, style, n);
    l->live -= log_bytes(e);
    e->text = Str8(text, had + gap + n);
    e->style = styles;
    l->live += log_bytes(e);
    ScratchRelease(t);
}

/* what a message has as `code` and is a place on the map is a link there */
internal void log_links(View *v, LogEntry *e, usize from) {
    for (usize a = from, runs = 0; a < e->text.size && runs < 400; a++) {
        if (e->style[a] != Md_Code)
            continue;
        usize b = a;
        while (b < e->text.size && e->style[b] == Md_Code)
            b++;
        if (place_named(v, Str8Substr(e->text, a, b)) != NONE)
            MemSet(e->style + a, Md_Link, b - a);
        a = b;
        runs++;
    }
}

/* a number for one more; so much text is to come */
internal LogNo log_number(View *v, usize more) {
    Log *l = &v->talk->log;
    if (!l->next)
        l->first = l->next = 1; /* (0 is no entry) */
    while (log_count(v) == LOG_ROOM || (log_count(v) && l->live + more > LOG_TEXT_MOST))
        log_drop_oldest(v);
    return l->next++;
}

/* is there a place on this map that it leads to? An agent's steps are asked one by one, as they are clicked */
internal b32 log_leads(View *v, LogEntry const *e) {
    if (e->kind == Log_Act)
        return b_false;
    for (String8 rest = e->places; rest.size;)
        if (place_find(v, Str8Eat(&rest, '\n')) != NONE)
            return b_true;
    return b_false;
}

/* the index of this map is another, or none: which of its entries lead somewhere now */
internal void log_leads_again(View *v) {
    Log *l = &v->talk->log;
    for (u32 slot = 0; slot < ArrayCount(l->all); slot++)
        if (l->all[slot].no && l->all[slot].map == v->no)
            l->all[slot].leads = log_leads(v, &l->all[slot]);
}

/* places: where it leads, a line each */
internal LogEntry *log_put(View *v, LogNo no, u32 kind, String8 who, u64 session, String8 places, String8 text,
                           f64 now) {
    Log *l = &v->talk->log;
    log_tidy(v);
    LogEntry *e = &l->all[log_slot(no)];
    MemZero(e, sizeof(*e));
    e->no = no;
    e->map = v->no;
    e->kind = (u8)kind;
    e->at = now;
    e->session = session;
    e->who = Str8Copy(l->arena, who);
    e->places = Str8Copy(l->arena, places);
    e->leads = log_leads(v, e);
    l->live += log_bytes(e);
    if (text.size)
        log_text_add(v, e, text);
    if (kind == Log_Say)
        log_links(v, e, 0);
    return e;
}

internal LogEntry *log_push(View *v, u32 kind, String8 who, u64 session, String8 places, String8 text, f64 now) {
    LogNo no = log_number(v, 2 * text.size + who.size + places.size);
    return log_put(v, no, kind, who, session, places, text, now);
}

/* The user's own words, which no session has yet: at the foot, under all that comes meanwhile. (There is room: the chat
 * has as many that wait.) */
internal LogNo log_wait(View *v, u64 session, u64 number, String8 place, String8 text, f64 now) {
    LogNo no;
    do
        no = LOG_WAITS_NO + v->talk->log.wait_next++;
    while (v->talk->log.all[log_slot(no)].no);
    log_put(v, no, Log_Prompt, Str8Lit("you"), session, place, text, now)->number = number;
    return no;
}

/* taken back */
internal void log_wait_drop(View *v, LogNo no) {
    if (log_entry(v, no))
        log_empty(&v->talk->log, log_slot(no));
}

/* The session has them: it is one entry with the others from here on, where it stands, and what follows comes under it.
 * To the reader it is the same one, opened if it was */
internal void log_settle(View *v, LogNo was, u64 session) {
    Log *l = &v->talk->log;
    if (!log_entry(v, was))
        return;
    LogNo no = log_number(v, 0);
    u32 from = log_slot(was), to = log_slot(no);
    l->all[to] = l->all[from];
    l->all[to].no = no;
    l->all[to].session = session;
    l->laid[to] = l->laid[from];
    l->laid[to].no = no;
    l->opened[to] = l->opened[from] ? no : 0;
    if (l->place.at == was)
        l->place.at = no;
    for (u32 k = 0; k < ArrayCount(l->kept); k++)
        if (l->kept[k].place.at == was)
            l->kept[k].place.at = no;
    l->live += log_bytes(&l->all[to]);
    log_empty(l, from);
}

/* one step more of what an agent does: its words and its place, a line each */
internal void log_step(View *v, LogEntry *e, String8 text, String8 place, f64 now) {
    Log *l = &v->talk->log;
    log_tidy(v);
    l->live -= log_bytes(e);
    usize line = Str8FindByte(text, '\n');
    if (line != STR8_NOT_FOUND)
        text.size = line;
    String8 next = Str8Lit("\n");
    e->places = e->steps ? Str8Cat2(l->arena, Str8Cat2(l->arena, e->places, next), place) : Str8Copy(l->arena, place);
    e->text = e->steps ? Str8Cat2(l->arena, Str8Cat2(l->arena, e->text, next), text) : Str8Copy(l->arena, text);
    e->steps++;
    e->at = now;
    l->live += log_bytes(e);
}

/* where an entry leads: the k-th of its places */
internal String8 log_place(LogEntry const *e, u32 k) {
    String8 rest = e->places, place = Str8Eat(&rest, '\n');
    for (; k; k--)
        place = Str8Eat(&rest, '\n');
    return place;
}

/* a change goes on the log of what happened */
internal void log_add_change(View *v, u32 at, b32 fresh, u8 change, f64 now) {
    Node *nd = N(v, at);
    if (!nd->id.size)
        return;
    /* a piece of text between definitions has no name of its own: it is told by its file and line */
    u32 f = v->file_of[at];
    String8 where = Str8(0, 0);
    if (nd->name.size) {
        if (f != NONE && f != at)
            where = N(v, f)->name;
        else if (nd->parent != NONE)
            where = N(v, nd->parent)->id;
    }
    if (Str8Match(where, Str8Lit(".")))
        where.size = 0; /* in the project's own folder: that says nothing */
    LogEntry *e = log_push(v, Log_Change, display_name(v, at), 0, nd->id, Str8(0, 0), now);
    e->where = Str8Copy(v->talk->log.arena, where);
    v->talk->log.live += where.size;
    e->fresh = fresh;
    e->change = change;
}

/* does it stand there already? (the answer came before the hook said what was asked) */
internal b32 log_has_asked(View *v, u64 number) {
    for (LogNo no = v->talk->log.next; no-- > v->talk->log.first;)
        if (log_entry(v, no)->kind == Log_Prompt && log_entry(v, no)->number == number)
            return b_true;
    return b_false;
}

void View_Message(View *v, String8 kind, String8 from, String8 session, u64 answers, String8 place, String8 text,
                  f64 now) {
    if (!v->ix)
        return;
    u64 of = session.size ? Str8Hash(session) : 0;
    /* what an agent is doing: one line, the newest few steps of the same agent
     * in a row (reading pack.c · searching Pack_Stats · running just test) */
    if (Str8Match(kind, Str8Lit("act"))) {
        chat_heard(v, from, of, Str8(0, 0));
        LogEntry *e = log_newest(v);
        if (!(e && e->kind == Log_Act && now - e->at < 120 && e->session == of && e->map == v->no &&
              Str8Match(e->who, from)))
            e = log_push(v, Log_Act, from, of, Str8(0, 0), Str8(0, 0), now);
        log_step(v, e, text, place, now);
        return;
    }
    b32 prompt = Str8Match(kind, Str8Lit("prompt"));
    b32 dropped = Str8Match(kind, Str8Lit("dropped"));
    if (dropped || Str8Match(kind, Str8Lit("got"))) {
        chat_mail_said(v, answers, dropped, now); /* that the session has it is seen by what follows */
        return;
    }
    /* (what only claims to be the user's, a `say`, is shown as it came) */
    u64 number = prompt ? chat_unwrap(&text) : 0;
    if (number) {
        /* the user's words, whoever the hook takes them for: the session has them. Not from this window: from another's */
        if (chat_taken(v, number, of) || log_has_asked(v, number))
            return;
        from = Str8Lit("you");
    } else if (!prompt) {
        chat_taken(v, answers, of); /* no hook said so: the answer does */
        chat_heard(v, from, of, text);
        if (!answers && chat_same_turn(v, of, text))
            return;
    }
    LogEntry *e = log_push(v, prompt ? Log_Prompt : Log_Say, from, of, place, text, now);
    e->number = answers;
    if (text.size > KB(64)) /* (Inbox_Append cut it) */
        log_text_add(v, e, TR("cut here: a message has 64 KB at most"));
    if (chat_hides(v, e))
        return;
    /* not following: the log is not on screen, so it is said once */
    text = e->text; /* without its markdown */
    if (!log_on(v) && text.size) {
        char t[220];
        int n = snprintf(t, sizeof(t), "%.*s: %.*s", (int)Min(from.size, 30), (char *)from.str,
                         (int)Min(text.size, 160), (char *)text.str);
        for (int i = 0; i < n; i++)
            if (t[i] == '\n' || t[i] == '\t')
                t[i] = ' ';
        v->now = Max(v->now, now);
        hand_on(v, v->talk->front, VCmd_ToastOn, 0, 0, Str8(t, Min(n, (int)sizeof(t) - 1)));
    }
}

/* place: one, or several, a line each */
b32 View_Show(View *v, String8 place, String8 from, String8 session, f64 now) {
    char t[160];
    int n;
    if (Str8FindByte(place, '\n') != STR8_NOT_FOUND) {
        u32 named = 0, found = lit_show(v, place);
        for (String8 rest = place; rest.size;)
            named += Str8Eat(&rest, '\n').size != 0;
        if (!found)
            return b_false;
        n = found == named ? snprintf(t, sizeof(t), TRF("showing %u places"), found)
                           : snprintf(t, sizeof(t), TRF("showing %u of %u places"), found, named);
    } else {
        u32 at = place_find(v, place);
        if (at == NONE)
            return b_false;
        select_node(v, at);
        look_at(v, at, 0, b_true);
        String8 name = display_name(v, at);
        n = snprintf(t, sizeof(t), TRF("showing %.*s"), (int)text_cut(name, 100), (char *)name.str);
    }
    /* whose it is; but one that isn't written to moved the map as well, and that is not hidden with its words (chat_hides) */
    u64 of = session.size ? Str8Hash(session) : 0;
    log_push(v, Log_Say, from, chat_on(v) && of != v->talk->chat.to.hash ? 0 : of, place, Str8(t, n), now);
    return b_true;
}

/* ---- the layout ---- */

#define LOG_FOLDED_LINES 6 /* a long message shows its beginning; the rest is a click away */

/* the measures of it, in whole pixels, so that nothing trembles as it moves */
internal f32 log_line_h(View *v) {
    return roundf(U(v, 17));
}
internal f32 log_row_h(View *v) {
    return roundf(U(v, 22));
}
internal f32 log_pad(View *v) {
    return roundf(U(v, 6));
}
/* where the words begin: after how long ago it was, if there is room for that */
internal f32 log_text_x(View *v, f32 w) {
    return U(v, w < U(v, 200) ? 12 : 48);
}
/* the bar stands to the right of them */
internal f32 log_text_w(View *v, f32 w) {
    return Max(U(v, 40), w - log_text_x(v, w) - U(v, 16));
}

internal f32 log_name_w(View *v, LogEntry *e) {
    return Min(U(v, 120), v->g->text_width(v->g->ctx, Font_Bold, U(v, 12.5f), chat_says(v, e))) + U(v, 8);
}

/* what a piece of a message is set in */
internal FontId md_font(u8 style, f32 fs, f32 *size) {
    b32 mono = style == Md_Code || style == Md_Link || style == Md_Block;
    *size = mono ? fs * 0.92f : fs;
    return mono ? Font_Mono : style == Md_Bold ? Font_Bold : Font_Sans;
}

internal f32 md_width(View *v, f32 fs, String8 text, u8 style) {
    f32 size;
    FontId font = md_font(style, fs, &size);
    return v->g->text_width(v->g->ctx, font, size, text);
}

/* how far in the lines of a paragraph after its first begin: under the words of a list's entry; a table's row */
internal f32 md_hang(View *v, f32 fs, String8 para, u8 const *style) {
    usize at = 0, digits;
    while (at < para.size && para.str[at] == ' ')
        at++;
    if (Str8HasPrefix(Str8Skip(para, at), Str8Lit("\xe2\x80\xa2 ")))
        return md_width(v, fs, Str8Prefix(para, at + 4), Md_Plain);
    for (digits = at; digits < para.size && para.str[digits] >= '0' && para.str[digits] <= '9';)
        digits++;
    if (digits > at && digits - at < 4 && digits + 1 < para.size && para.str[digits] == '.' &&
        para.str[digits + 1] == ' ')
        return md_width(v, fs, Str8Prefix(para, digits + 2), Md_Plain);
    for (usize i = 0; i < para.size; i++)
        if (style[i] == Md_Cell)
            return U(v, 12);
    return 0;
}

/* The end of the line that begins at `at`, and where the next one does: as many words as fit in `room`, each piece as wide
 * as in its own letters. A word longer than a line is cut where the room ends */
internal usize md_line_end(View *v, f32 fs, String8 text, u8 const *style, usize at, usize end, f32 room, usize *next) {
    usize i = at, brk = at, brk_next = at;
    f32 w = 0;
    b32 word = b_false; /* there is one before this */
    while (i < end) {
        usize j = i, len;
        b32 space = text.str[i] == ' ', wide = !space && wide_char(utf8_at(text, i, &len));
        if (wide)
            j += len;
        else
            while (j < end && style[j] == style[i] && (text.str[j] == ' ') == space) {
                u32 cp = utf8_at(text, j, &len);
                if (j > i && wide_char(cp))
                    break;
                j += len;
            }
        j = Min(j, end);
        if (wide && word) {
            brk = brk_next = i;
        }
        f32 more = md_width(v, fs, Str8Substr(text, i, j), style[i]);
        if (w + more > room && (word || !space)) {
            if (space) {
                *next = j;
                return i;
            }
            if (brk > at) {
                *next = brk_next;
                return brk;
            }
            /* no place to break: as many letters as fit, one at least */
            while (i < j) {
                utf8_at(text, i, &len);
                f32 one = md_width(v, fs, Str8Substr(text, i, Min(i + len, j)), style[i]);
                if (w + one > room && i > at)
                    break;
                w += one;
                i = Min(i + len, j);
            }
            *next = i;
            return i;
        }
        if (space && word) {
            brk = i;
            brk_next = j;
        }
        word |= !space;
        w += more;
        i = j;
    }
    *next = end;
    return end;
}

/* a message's text in lines, the first beside the name; `most`: no more than so many. Their height in *h. An empty line is
 * half as tall, and several are one */
internal u32 md_lines(View *v, f32 fs, String8 text, u8 const *style, f32 name_w, f32 room, LogLine *lines, u32 most,
                      f32 *h) {
    f32 lh = log_line_h(v), y = 0;
    u32 n = 0;
    b32 empty = b_true;
    for (usize at = 0; at <= text.size && text.size && n < most; at++) { /* (over the line's end) */
        usize end = at;
        while (end < text.size && text.str[end] != '\n')
            end++;
        b32 block = at < text.size && style[at] == Md_Block;
        if (at == end && !block) {
            if (!empty && end < text.size) {
                lines[n++] = (LogLine){ (u32)at, 0, 0, y };
                y += roundf(lh / 2);
            }
            empty = b_true;
            continue;
        }
        empty = b_false;
        if (block && !n) { /* it begins under the name */
            lines[n++] = (LogLine){ (u32)at, 0, name_w, y };
            y += lh;
        }
        f32 hang = block ? 0 : md_hang(v, fs, Str8Substr(text, at, end), style + at);
        usize from = at;
        do {
            if (n == most)
                break;
            f32 x = n == 0 ? name_w : from > at ? hang : 0;
            usize next, stop = md_line_end(v, fs, text, style, from, end, Max(U(v, 20), room - x), &next);
            lines[n++] = (LogLine){ (u32)from, (u32)(stop - from), x, y };
            y += lh;
            from = next;
        } while (from < end);
        at = end;
    }
    *h = y;
    return n;
}

/* A fold doesn't end on nothing, nor on the head of what comes after it */
internal u32 md_fold_end(LogLine const *lines, u32 n, u8 const *style) {
    while (n > 1) {
        LogLine const *last = &lines[n - 1];
        b32 bold = b_true;
        for (u32 k = 0; k < last->size && bold; k++)
            bold = style[last->at + k] == Md_Bold || style[last->at + k] == Md_Cell;
        if (!bold)
            break;
        n--;
    }
    return n;
}

/* its lines and its height, made anew only if something of what they were made of is another; `note`: so many lines more */
internal LogLaid *log_lay(View *v, LogEntry *e, f32 w, u32 note) {
    Log *l = &v->talk->log;
    LogLaid *laid = &l->laid[log_slot(e->no)];
    b32 message = e->kind == Log_Say || e->kind == Log_Prompt, open = log_open(v, e->no);
    LogLaid is = { .no = e->no, .w = w, .fs = U(v, 12.5f), .size = e->text.size, .open = open, .note = note };
    is.name_w = message ? log_name_w(v, e) : 0;
    if (laid->no == is.no && laid->w == is.w && laid->fs == is.fs && laid->size == is.size && laid->open == is.open &&
        laid->name_w == is.name_w && laid->note == is.note)
        return laid;

    is.h = log_row_h(v);
    if (message) {
        String8 text = e->text;
        if (!open && e->first)
            text.size = e->first;
        ArenaTemp t = ScratchGet(&l->lines, 1);
        u32 most = open ? (u32)text.size + 2 : LOG_FOLDED_LINES + 1;
        LogLine *lines = PushArrayNoZero(t.arena, LogLine, most);
        is.count = md_lines(v, is.fs, text, e->style, is.name_w, log_text_w(v, w), lines, most, &is.lines_h);
        is.more = open || (e->first && e->first < e->text.size) || is.count > LOG_FOLDED_LINES;
        if (is.count > LOG_FOLDED_LINES && !open) {
            is.count = md_fold_end(lines, LOG_FOLDED_LINES, e->style);
            is.lines_h = lines[is.count].y;
        }
        is.lines = PushArrayNoZero(l->lines, LogLine, is.count + 1);
        MemCopy(is.lines, lines, sizeof(LogLine) * is.count);
        ScratchRelease(t);
        is.h = log_pad(v) * 2 + Max(is.lines_h, log_line_h(v)) + log_line_h(v) * (f32)((is.more ? 1 : 0) + note);
    } else if (e->kind == Log_Act && open) {
        is.lines = PushArrayNoZero(l->lines, LogLine, e->steps + 1);
        for (String8 rest = e->text; is.count < e->steps; is.count++) {
            String8 step = Str8Eat(&rest, '\n');
            is.lines[is.count] = (LogLine){ (u32)(step.str - e->text.str), (u32)step.size, 0, is.lines_h };
            is.lines_h += log_line_h(v);
        }
        is.h += is.lines_h + log_pad(v);
    }
    *laid = is;
    return laid;
}

internal LogRow *log_row_of(View *v, LogNo no) {
    /* (their numbers go up) */
    u32 lo = 0, hi = v->talk->log.count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (v->talk->log.rows[mid].no < no)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < v->talk->log.count ? &v->talk->log.rows[lo] : 0; /* that one, or the next there is */
}

internal f32 log_over(View *v) {
    return Max(0, v->talk->log.total - v->talk->log.room);
}

/* The entry that holds the place: the first whose beginning is in sight, or the one that fills all of it */
internal void log_hold(View *v) {
    Log *l = &v->talk->log;
    LogRow *by = 0;
    for (u32 k = 0; k < l->count && l->rows[k].y < l->top + l->room; k++)
        if (l->rows[k].y + l->rows[k].h > l->top) {
            by = &l->rows[k];
            if (by->y >= l->top)
                break;
        }
    if (!by)
        return;
    l->place.at = by->no;
    l->place.off = by->y - l->top;
    l->place.w = l->lay_w;
    l->place.fs = U(v, 12.5f);
    l->place.h = by->h;
}

/* one more that is shown, `note` lines taller */
internal void log_row_add(View *v, LogEntry *e, u32 note) {
    Log *l = &v->talk->log;
    f32 h = log_lay(v, e, l->lay_w, note)->h;
    l->rows[l->count++] = (LogRow){ e->no, l->total, h };
    l->total += h;
}

/* those that are shown, and where: all, but for other sessions' words while one is written to */
internal void log_layout(View *v, f32 w, f32 room) {
    Log *l = &v->talk->log;
    if (!l->lines)
        l->lines = ArenaAlloc(GB(1));
    if (ArenaPos(l->lines) > MB(8)) { /* mostly of what is no more: all is laid out anew, once */
        ArenaClear(l->lines);
        for (u32 k = 0; k < ArrayCount(l->laid); k++)
            l->laid[k].no = 0;
    }
    l->lay_w = w;
    l->room = room;
    l->count = 0;
    l->total = 0;
    LogEntry *before = 0;
    for (LogNo no = l->first; no < l->next; no++) {
        LogEntry *e = log_entry(v, no);
        if (chat_hides(v, e))
            continue;
        if (before)
            log_row_add(v, before, 0);
        before = e;
    }
    if (before) /* what it waited for is no more; its lines go when something follows, so that it stays where it is */
        log_row_add(v, before, before->noted);
    for (u32 k = 0; k < v->talk->chat.wait_count; k++) {
        LogEntry *e = log_entry(v, v->talk->chat.waits[k].entry);
        if (!e || chat_hides(v, e))
            continue;
        ArenaTemp t = ScratchGet(&l->lines, 1);
        String8 lines[CHAT_NOTE_LINES];
        u32 note = chat_note_lines(v, t.arena, k, w, lines);
        e->noted = note ? note : e->noted;
        log_row_add(v, e, e->noted);
        ScratchRelease(t);
    }

    LogPlace *p = &l->place;
    LogRow *by = p->away ? log_row_of(v, p->at) : 0;
    if (!by) {
        p->away = p->holds = b_false;
        l->top = log_over(v);
        return;
    }
    /* another width, or larger letters, breaks the one that fills all into other lines: as far into it as before */
    if (by->no == p->at && p->off < 0 && p->h > 0 && (p->w != w || p->fs != U(v, 12.5f)))
        p->off = roundf(p->off * by->h / p->h);
    f32 top = by->y - p->off;
    l->top = Clamp(0, top, log_over(v));
    if (!p->holds && l->top >= log_over(v) - 0.5f)
        p->away = b_false; /* nothing below it: at the foot */
    p->at = by->no;
    p->off = by->y - l->top;
    p->w = w;
    p->fs = U(v, 12.5f);
    p->h = by->h;
}

/* ---- the place ---- */

/* the reader goes to another place: `top` is what stands at the upper edge, in pixels from the oldest */
internal void log_go(View *v, f32 top) {
    Log *l = &v->talk->log;
    l->top = Clamp(0, top, log_over(v));
    l->place.away = l->top < log_over(v) - 0.5f;
    l->place.holds = b_false;
    log_hold(v);
}

internal void log_scroll_by(View *v, f32 px) {
    v->talk->log.glide = 0;
    log_go(v, v->talk->log.top + px);
}

/* the same, but gliding there; more of it adds up, and the other way ends it */
internal void log_glide_by(View *v, f32 px) {
    Log *l = &v->talk->log;
    if (l->glide * px <= 0)
        l->glide = 0;
    l->glide_began = l->glide == 0;
    l->glide = Clamp(0, l->top + l->glide + px, log_over(v)) - l->top;
}

internal void log_to_newest(View *v) {
    v->talk->log.glide = 0;
    v->talk->log.place.away = v->talk->log.place.holds = b_false;
}

/* a frame of the glide, dt after the last one */
internal void log_glide_step(View *v, f64 dt) {
    Log *l = &v->talk->log;
    if (l->glide == 0)
        return;
    f32 left = l->glide * (1 - (f32)glide_part(l->glide_began ? 1.0 / 60 : dt));
    if (fabsf(left) < 0.5f)
        left = 0;
    l->glide_began = b_false;
    log_go(v, l->top + l->glide - left);
    l->glide = left;
}

/* Opened, its first line stays where it is, and it is held there: what an agent says meanwhile must not take it away.
 * Folded from its end, its first line comes back into sight */
internal void log_fold(View *v, LogNo no) {
    Log *l = &v->talk->log;
    LogRow *row = log_row_of(v, no);
    if (!log_entry(v, no))
        return;
    b32 open = !log_open(v, no);
    l->opened[log_slot(no)] = open ? no : 0;
    if (!row || row->no != no)
        return;
    f32 off = row->y - l->top;
    l->glide = 0;
    l->place = (LogPlace){ .at = no, .off = open ? off : Max(0, off), .away = b_true, .holds = open };
}

/* which session's words are read: each has its own place, and that is there again when one comes back to it */
internal void log_reads(View *v, u64 was, u64 now) {
    Log *l = &v->talk->log;
    if (was == now)
        return;
    u32 k = 0;
    while (k < ArrayCount(l->kept) && l->kept[k].used && l->kept[k].of != was)
        k++;
    if (k == ArrayCount(l->kept)) {
        MemMove(l->kept, l->kept + 1, sizeof(l->kept[0]) * --k);
    }
    l->kept[k].used = b_true;
    l->kept[k].of = was;
    l->kept[k].place = l->place;
    MemZero(&l->place, sizeof(l->place));
    for (k = 0; k < ArrayCount(l->kept); k++)
        if (l->kept[k].used && l->kept[k].of == now)
            l->place = l->kept[k].place;
    l->glide = 0;
}

/* a session has another number, and is the same to the user */
internal void log_session_is(View *v, u64 was, u64 now) {
    for (LogNo no = v->talk->log.first; no < v->talk->log.next; no++)
        if (log_entry(v, no)->session == was)
            log_entry(v, no)->session = now;
    for (u32 slot = LOG_ROOM; slot < LOG_ROOM + LOG_WAITS; slot++)
        if (v->talk->log.all[slot].no && v->talk->log.all[slot].session == was)
            v->talk->log.all[slot].session = now;
    for (u32 k = 0; k < ArrayCount(v->talk->log.kept); k++)
        if (v->talk->log.kept[k].of == was)
            v->talk->log.kept[k].of = now;
}

/* the bar, held: at the top the oldest, at the foot the newest */
internal void log_bar_to(View *v, f32 y) {
    Log *l = &v->talk->log;
    f32 room = l->bar_track - l->bar_h;
    if (room > 0)
        log_scroll_by(v, Clamp(0, (y - l->bar_grab - l->bar_top) / room, 1) * log_over(v) - l->top);
}

/* ---- drawn ---- */

/* Something to point at: its ground, lit under the pointer and darker while the button is down on it, is the very shape
 * that takes the click. What is added later lies on it. True if the pointer is on it, and
 * on nothing that lies over it */
internal b32 spot(View *v, f32 x, f32 y, f32 w, f32 h, u32 kind, u32 arg, SpotLit lit) {
    Gfx *g = v->g;
    Hot *hot = hot_add(v, x, y, w, h, kind, arg);
    if (hot)
        hot->spot = b_true;
    Hot *on = &v->surface.on, *down = &v->surface.held;
    b32 over = mouse_in(v, x, y, w, h) && on->kind == kind && on->arg == arg && on->spot;
    f32 r = Min(U(v, CORNER), h / 2);
    if (lit == Spot_Yes || (lit == Spot_Pointer && over))
        Gfx_Round(g, x, y, w, h, r, v->pal.hover);
    if (over && down->spot && down->kind == kind && down->arg == arg)
        Gfx_Round(g, x, y, w, h, r, Fade(v->pal.ink, 0.12f));
    return over;
}

/* the button in the corner of the panel that folds it up, or opens it again */
internal void log_fold_button(View *v, f32 bx, f32 by, f32 bs, b32 folded) {
    b32 over = spot(v, bx, by, bs, bs, Hot_LogFold, 0, Spot_Pointer);
    String8 arrow = folded ? Str8Lit("\xe2\x96\xbe") : Str8Lit("\xe2\x96\xb4");
    f32 fs = U(v, 12.5f), aw = v->g->text_width(v->g->ctx, Font_Sans, fs, arrow);
    v->g->text(v->g->ctx, Font_Sans, fs, bx + (bs - aw) / 2, by + bs * 0.7f, arrow, over ? v->pal.ink : v->pal.dim, 0);
}

/* how long ago: now, 12s, 3m, 2h */
internal void age_text(f64 age, char *buf, usize size) {
    if (age < 5) {
        snprintf(buf, size, "%s", TRF("now"));
    } else if (age < 60) {
        snprintf(buf, size, TRF("%ds"), (int)age);
    } else if (age < 5400) {
        snprintf(buf, size, TRF("%dm"), (int)(age / 60));
    } else {
        snprintf(buf, size, TRF("%dh"), (int)(age / 3600));
    }
}

/* a line of a message, run by run in the style of each piece; cut with an
 * ellipsis at `right`. `where`: the line's own place for its links, as Hot_LogLink has it */
internal void md_line(View *v, f32 fs, f32 x, f32 base, f32 right, String8 line, u8 const *style, Color ink,
                      u32 where) {
    Gfx *g = v->g;
    for (usize a = 0; a < line.size && x < right;) {
        usize b = a;
        while (b < line.size && style[b] == style[a])
            b++;
        u8 st = style[a];
        f32 size;
        FontId font = md_font(st, fs, &size);
        Color c = st == Md_Em || st == Md_Cell      ? v->pal.dim
                  : st == Md_Code || st == Md_Block ? v->pal.code
                  : st == Md_Link                   ? v->pal.link
                                                    : ink;
        u8 buf[400];
        String8 shown;
        f32 tw = text_fit(v, font, size, Str8Substr(line, a, b), right - x, &shown, buf, sizeof(buf));
        if (st == Md_Code && shown.size)
            Gfx_Round(g, x - size * 0.15f, base - size * 0.95f, tw + size * 0.3f, size * 1.3f, size * 0.25f,
                      Fade(v->pal.dim, 0.15f));
        if (st == Md_Link)
            spot(v, x - size * 0.15f, base - size * 0.95f, tw + size * 0.3f, size * 1.3f, Hot_LogLink, where + (u32)a,
                 b_false);
        g->text(g->ctx, font, size, x, base, shown, c, 0);
        if (st == Md_Link)
            g->rect(g->ctx, x, base + size * 0.24f, tw, Max(1, U(v, 1)), Fade(c, 0.6f));
        if (shown.size < b - a)
            break; /* cut: nothing fits after it */
        x += tw;
        a = b;
    }
}

/* a change: "new" if the file is, its name, and where it is if there is room */
internal void log_draw_change(View *v, LogEntry *e, f32 tx, f32 right, f32 baseline) {
    Gfx *g = v->g;
    f32 fs = U(v, 12.5f);
    u8 buf[160];
    String8 cut;
    /* what kind of change, in its colour: new, a size that went up or down, something gone */
    String8 word = e->change == Change_Grew              ? TR("grew ")
                   : e->change == Change_Shrank          ? TR("shrank ")
                   : e->change == Change_Removed         ? TR("removed ")
                   : e->fresh || e->change == Change_New ? TR("new ")
                                                         : Str8(0, 0);
    if (word.size) {
        Color c = e->change != Change_Plain && e->change < Change_Count ? v->pal.change[e->change] : v->pal.out;
        tx += g->text(g->ctx, Font_Bold, U(v, 11), tx, baseline, word, c, 0);
    }
    f32 name_w = text_fit(v, Font_Bold, fs, e->who, right - tx, &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Bold, fs, tx, baseline, cut, v->pal.ink, 0);
    f32 left = right - tx - name_w - U(v, 8); /* what is left for where it is */
    if (left > U(v, 30) && e->where.size) {
        text_fit(v, Font_Sans, fs * 0.94f, e->where, left, &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, fs * 0.94f, tx + name_w + U(v, 8), baseline, cut, v->pal.dim, 0);
    }
}

/* an agent's steps folded: on one line joined with dots; too long, whole
 * steps go from the front first, and only the newest alone is ever cut, at its end */
internal void log_draw_steps_folded(View *v, LogEntry *e, f32 at, f32 baseline, f32 right) {
    Gfx *g = v->g;
    f32 afs = U(v, 12.5f) * 0.94f;
    String8 dot = Str8Lit("  \xc2\xb7  "), sign = Str8Lit("  \xe2\x96\xb8"), more = Str8Lit("\xe2\x80\xa6 ");
    f32 dot_w = g->text_width(g->ctx, Font_Sans, afs, dot);
    f32 fit = right - at - (e->steps > 1 ? g->text_width(g->ctx, Font_Sans, afs, sign) : 0);
    f32 more_w = g->text_width(g->ctx, Font_Sans, afs, more);
    /* from the newest back, as many as there is room for */
    usize from = e->text.size;
    f32 used = 0;
    while (from > 0) {
        usize a = from - (from < e->text.size);
        usize end = a;
        while (a > 0 && e->text.str[a - 1] != '\n')
            a--;
        f32 w = g->text_width(g->ctx, Font_Sans, afs, Str8Substr(e->text, a, end)) + (used > 0 ? dot_w : 0);
        if (used > 0 && used + w + (a > 0 ? more_w : 0) > fit)
            break;
        used += w;
        from = a;
        if (used > fit)
            break;
    }
    if (from > 0) {
        at += g->text(g->ctx, Font_Sans, afs, at, baseline, more, v->pal.dim, 0);
        fit -= more_w;
    }
    String8 rest = Str8Skip(e->text, from);
    while (rest.size) {
        u8 buf[400];
        String8 cut, step = Str8Eat(&rest, '\n');
        fit -= text_fit(v, Font_Sans, afs, step, fit, &cut, buf, sizeof(buf)); /* (the newest alone: its beginning) */
        at += g->text(g->ctx, Font_Sans, afs, at, baseline, cut, v->pal.dim, 0);
        if (rest.size) {
            at += g->text(g->ctx, Font_Sans, afs, at, baseline, dot, v->pal.dim, 0);
            fit -= dot_w;
        }
    }
    if (e->steps > 1)
        g->text(g->ctx, Font_Sans, afs, at, baseline, sign, v->pal.dim, 0);
}

/* what an agent is doing, quiet: its name, then its steps on one line, or how many and each on a line of its own, a
 * click from its place */
internal void log_draw_act(View *v, LogEntry *e, LogLaid *laid, f32 x, f32 tx, f32 right, f32 ry) {
    Gfx *g = v->g;
    f32 rh = log_row_h(v), lh = log_line_h(v), afs = U(v, 12.5f) * 0.94f, baseline = ry + rh * 0.68f;
    u8 buf[400];
    String8 cut;
    f32 name_w = text_fit(v, Font_Sans, afs, chat_says(v, e), U(v, 100), &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Sans, afs, tx, baseline, cut, v->pal.dim, 0);
    f32 at = tx + name_w + U(v, 8);
    if (!laid->open) {
        log_draw_steps_folded(v, e, at, baseline, right);
        return;
    }
    char count[32];
    int n = snprintf(count, sizeof(count), "\xe2\x96\xbe  %u", e->steps);
    g->text(g->ctx, Font_Sans, afs, at, baseline, Str8(count, n), v->pal.dim, 0);
    f32 step_x = tx + U(v, 12), top = v->talk->log.view_y;
    for (u32 k = 0; k < laid->count; k++) {
        f32 sy = ry + rh + lh * (f32)k;
        if (sy + lh <= top || sy >= top + v->talk->log.room)
            continue;
        if (log_place(e, k).size)
            spot(v, x + U(v, 4), sy, right - x, lh, Hot_LogStep, log_slot(e->no) << 20 | Min(k, 0xfffffu),
                 Spot_Pointer);
        String8 step = Str8Substr(e->text, laid->lines[k].at, laid->lines[k].at + laid->lines[k].size);
        text_fit(v, Font_Sans, afs, step, right - step_x, &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Sans, afs, step_x, sy + lh * 0.72f, cut, v->pal.dim, 0);
    }
}

/* a message: who (an agent in its colour, what someone asked in the other),
 * then the text, wrapped; under it `more` or `less` */
internal void log_draw_message(View *v, LogEntry *e, LogLaid *laid, f32 tx, f32 right, f32 ry) {
    Gfx *g = v->g;
    f32 lh = log_line_h(v), fs = U(v, 12.5f), first_y = ry + log_pad(v) + lh * 0.78f, top = v->talk->log.view_y;
    u8 buf[160];
    String8 cut, who = chat_says(v, e);
    text_fit(v, Font_Bold, fs, who.size ? who : Str8Lit("?"), U(v, 120), &cut, buf, sizeof(buf));
    g->text(g->ctx, Font_Bold, fs, tx, first_y, cut, e->kind == Log_Prompt ? v->pal.out : v->pal.in, 0);
    for (u32 k = 0; k < laid->count; k++) {
        LogLine line = laid->lines[k];
        f32 y = ry + log_pad(v) + line.y;
        if (y + lh <= top || y >= top + v->talk->log.room)
            continue; /* (a long one has thousands) */
        /* code on lines of its own has one ground, as wide as the text */
        if (line.at < e->text.size && e->style[line.at] == Md_Block && line.x == 0)
            g->rect(g->ctx, tx - U(v, 5), y, right - tx + U(v, 8), lh, Fade(v->pal.dim, 0.13f));
        md_line(v, fs, tx + line.x, y + lh * 0.78f, right, Str8Substr(e->text, line.at, line.at + line.size),
                e->style + line.at, v->pal.ink, log_slot(e->no) << 20 | (line.at & 0xfffff));
    }
    if (laid->more) {
        String8 word = laid->open ? TR("\xe2\x96\xbe  less") : TR("\xe2\x96\xb8  more");
        f32 ss = U(v, 11.5f), y = ry + log_pad(v) + Max(laid->lines_h, lh);
        f32 ww = g->text_width(g->ctx, Font_Sans, ss, word);
        b32 over = spot(v, tx - U(v, 6), y, ww + U(v, 12), lh, Hot_LogMore, log_slot(e->no), Spot_Pointer);
        g->text(g->ctx, Font_Sans, ss, tx, y + lh * 0.74f, word, over ? v->pal.ink : v->pal.dim, 0);
    }
}

/* one entry, at ry */
internal void log_draw_entry(View *v, LogEntry *e, LogLaid *laid, f32 x, f32 w, f32 ry) {
    Gfx *g = v->g;
    f32 tx = x + log_text_x(v, w), right = tx + log_text_w(v, w), base = ry + log_row_h(v) * 0.68f;
    b32 message = e->kind == Log_Say || e->kind == Log_Prompt;
    /* what it leads to is a click away; an agent's steps open and fold by their first line */
    b32 act = e->kind == Log_Act;
    u32 waits = log_waits(e->no) ? chat_wait_of(v, e) : NONE;
    if (waits != NONE && chat_can_back(v, waits))
        spot(v, x + U(v, 4), ry, right - x, laid->h, Hot_ChatBack, waits, Spot_Pointer);
    else if (e->leads || (act && e->steps))
        spot(v, x + U(v, 4), ry, right - x, act ? log_row_h(v) : laid->h, Hot_Log, log_slot(e->no), Spot_Pointer);
    /* new: a glow at its edge */
    f64 age = v->now - e->at, lit = e->kind == Log_Change ? change_seconds(e->change) : GLOW_SECONDS;
    if (age < lit) {
        Color c = e->kind == Log_Change && e->change < Change_Count ? v->pal.change[e->change] : v->pal.glow;
        g->rect(g->ctx, x, ry, U(v, 3), laid->h, Fade(c, (f32)(1 - age / lit)));
    }
    if (tx - x > U(v, 40)) {
        char when[24];
        age_text(age, when, sizeof(when));
        f32 when_y = message ? ry + log_pad(v) + log_line_h(v) * 0.78f : base; /* level with the words */
        g->text(g->ctx, Font_Mono, U(v, 11), x + U(v, 12), when_y, Str8C(when), v->pal.dim, 0);
    }
    if (e->kind == Log_Change)
        log_draw_change(v, e, tx, right, base);
    else if (act)
        log_draw_act(v, e, laid, x, tx, right, ry);
    else
        log_draw_message(v, e, laid, tx, right, ry);
    if (waits != NONE)
        chat_draw_note(v, waits, x, w, tx, ry + laid->h - log_pad(v) - log_line_h(v) * (f32)laid->note);
}

/* the gap under the panel: dragged, it sets how the two panels share the side */
internal void split_gap(View *v, f32 x, f32 gy, f32 w) {
    Gfx *g = v->g;
    f32 gh = U(v, LEFT_GAP);
    b32 on = v->split_drag || mouse_in(v, x, gy - U(v, 2), w, gh + U(v, 4));
    if (on) {
        Color c = Fade(v->pal.dim, v->split_drag ? 0.9f : 0.6f);
        Gfx_Round(g, x + w / 2 - U(v, 22), gy + gh / 2 - U(v, 2), U(v, 44), U(v, 4), U(v, 2), c);
    }
    hot_add(v, x, gy - U(v, 2), w, gh + U(v, 4), Hot_Split, 0);
}

/* as long, in its track, as what is in sight is of all there is; held, it is dragged, or its track clicked */
internal void log_draw_bar(View *v, f32 x, f32 y, f32 w) {
    Log *l = &v->talk->log;
    f32 over = log_over(v), hx = x + w - U(v, 12);
    l->bar_h = 0;
    if (over <= 0)
        return;
    l->bar_top = y;
    l->bar_track = l->room;
    l->bar_h = Max(U(v, 24), l->room * l->room / l->total);
    b32 on = l->bar_drag || mouse_in(v, hx, y, U(v, 12), l->room);
    f32 bw = on ? U(v, 6) : U(v, 3), top = y + (l->bar_track - l->bar_h) * l->top / over;
    Gfx_Round(v->g, x + w - U(v, 4) - bw, top, bw, l->bar_h, bw / 2,
              Fade(v->pal.dim, l->bar_drag ? 1
                               : on        ? 0.8f
                                           : 0.55f));
    hot_add(v, hx, y, U(v, 12), l->room, Hot_LogBar, 0);
}

/* how many messages begin below what is in sight; what agents only did is not counted */
internal u32 log_newer(View *v) {
    Log *l = &v->talk->log;
    u32 n = 0;
    for (u32 k = l->count; k-- > 0 && l->rows[k].y >= l->top + l->room;)
        n += log_entry(v, l->rows[k].no)->kind != Log_Act;
    return n;
}

/* over the lower edge, while the newest is not in sight: the way there */
internal void log_draw_newer(View *v, f32 x, f32 y, f32 w) {
    Log *l = &v->talk->log;
    Gfx *g = v->g;
    if (l->top >= log_over(v) - log_line_h(v))
        return;
    char note[80];
    u32 newer = log_newer(v);
    int n = newer ? snprintf(note, sizeof(note), TRF("%u newer below  \xe2\x86\x93"), newer)
                  : snprintf(note, sizeof(note), "\xe2\x86\x93");
    f32 fs = U(v, 11.5f), tw = g->text_width(g->ctx, Font_Bold, fs, Str8(note, n)), h = U(v, 22), nw = tw + U(v, 22);
    f32 nx = roundf(x + (w - nw) / 2), ny = y + l->room - h - U(v, 8);
    Gfx_Round(g, nx - 1, ny - 1, nw + 2, h + 2, U(v, CORNER), v->pal.panel_line);
    Gfx_Round(g, nx, ny, nw, h, U(v, CORNER), v->pal.panel);
    spot(v, nx, ny, nw, h, Hot_LogNewest, 0, Spot_Pointer);
    g->text(g->ctx, Font_Bold, fs, nx + (nw - tw) / 2, ny + h * 0.68f, Str8(note, n), v->pal.out, 0);
}

/* what was added since `from` is clicked only where it is in sight: in h from y */
internal void hots_within(View *v, u32 from, f32 y, f32 h) {
    for (u32 i = from; i < v->hot_count; i++) {
        Hot *hot = &v->hot[i];
        f32 a = Max(hot->y, y), b = Min(hot->y + hot->h, y + h);
        hot->y = a;
        hot->h = Max(0, b - a);
    }
}

/* what is in sight of it, whole or in part, in w by the room there is at y */
internal void log_draw_entries(View *v, f32 x, f32 y, f32 w) {
    Log *l = &v->talk->log;
    Gfx *g = v->g;
    l->view_y = y;
    /* what sticks out above and below neither lights up nor takes a click there */
    f32 my = v->my;
    u32 from = v->hot_count;
    if (v->my < y || v->my >= y + l->room)
        v->my = -1e6f;
    g->clip(g->ctx, x, y, w, l->room);
    f32 top = roundf(l->top);
    for (u32 k = 0; k < l->count; k++) {
        LogRow *r = &l->rows[k];
        if (r->y + r->h <= top)
            continue;
        if (r->y >= top + l->room)
            break;
        LogEntry *e = log_entry(v, r->no);
        log_draw_entry(v, e, &l->laid[log_slot(r->no)], x, w, y + r->y - top);
    }
    g->unclip(g->ctx);
    v->my = my;
    hots_within(v, from, y, l->room);
    if (l->top > 0.5f) /* there is more above */
        g->rect(g->ctx, x, y, w, Max(1, U(v, 1)), v->pal.panel_line);
}

/* under the search box, as wide as that */
#define LOG_LEAST(v) U(v, 46) /* so much of what was said is always there: a line of it, and what it waits for */

internal void draw_log(View *v) {
    Gfx *g = v->g;
    Log *l = &v->talk->log;
    if (v->talk->front != v->no) {
        v->surface.log = NONE;
        return;
    }
    l->w = 0;
    if (!log_shown(v) || (v->searching && !chat_on(v)))
        return;
    f32 w = left_w(v), x = U(v, 12), y = left_top(v), head = roundf(U(v, 30));
    f32 bs = U(v, 22), bx = x + w - bs - U(v, 4), by = y + U(v, 4); /* the fold button */

    /* A fixed share of the left side (see left_room), whatever it holds, so
     * nothing moves as entries come; the user sets it by dragging the gap
     * below it. The panel of the selection has the rest; folded, it is as
     * tall as its lines, and it is the log that has the rest. */
    f32 avail = left_room(v);
    f32 h = l->folded             ? head
            : v->look.info_folded ? Max(U(v, 90), avail - info_folded_h(v) - U(v, LEFT_GAP))
                                  : Clamp(U(v, 90), avail * v->look.split, Max(U(v, 90), avail - U(v, 140)));
    /* large letters in a small window: what one writes to has its room all the same, before the panel of the selection */
    if (!l->folded && chat_any(v))
        h = Max(h, Min(avail - reader_signs_h(v), head + LOG_LEAST(v) + chat_foot(v, w, 1e9f).h));
    panel(v, x, y, w, h);
    v->surface.log = v->surface.now;
    l->x = x;
    l->y = y;
    l->w = w;
    l->h = h;
    if (!l->folded && !v->look.info_folded)
        split_gap(v, x, y + h, w);
    if (chat_any(v))
        chat_draw_head(v, x, y, bx);
    else
        g->text(g->ctx, Font_Bold, U(v, 11.5f), x + U(v, 12), y + U(v, 19), TR("FOLLOWING"), v->pal.in, 0);
    log_fold_button(v, bx, by, bs, l->folded);
    if (l->folded) {
        char note[32];
        int n = log_count(v) && !chat_any(v) ? snprintf(note, sizeof(note), "%u", log_count(v)) : 0;
        f32 fs = U(v, 11.5f), nw = g->text_width(g->ctx, Font_Sans, fs, Str8(note, n));
        g->text(g->ctx, Font_Sans, fs, bx - nw - U(v, 6), y + U(v, 19), Str8(note, n), v->pal.dim, 0);
        chat_draw_menu(v, x, y + head + U(v, 4), w, left_room(v) - head - U(v, 4));
        return;
    }

    ChatFoot under = chat_foot(v, w, h - head - LOG_LEAST(v));
    f32 foot = under.h;
    log_layout(v, w, roundf(Max(LOG_LEAST(v), h - head - foot)));
    log_draw_entries(v, x, y + head, w);
    if (!l->count && start_ideas_shown(v))
        draw_start_ideas(v, x, y + head, w);
    else if (!l->count)
        g->text(g->ctx, Font_Sans, U(v, 12.5f), x + U(v, 12), y + head + log_pad(v) + log_line_h(v) * 0.78f,
                chat_on(v) ? TR("Nothing said here yet.") : TR("waiting for the first change\xe2\x80\xa6"), v->pal.dim,
                0);
    log_draw_bar(v, x, y + head, w);
    log_draw_newer(v, x, y + head, w);
    if (foot > 0)
        chat_draw_foot(v, &under, x, y + h - foot, w);
    chat_draw_menu(v, x, y + head, w, h - head - foot); /* (what one writes in stays in sight) */
}

/* ---- used ---- */

/* what a click on the log has in its hand */
typedef enum {
    Log_Places, /* places, a line each: one alone is gone to, several are shown */
    Log_Place,
    Log_Name /* as an agent wrote it */
} LogGoal;

/* there, on the map that the entry is of, which comes in front */
internal void log_go_to(View *v, LogEntry const *e, LogGoal goal, String8 what) {
    if (what.size && map_said(v, e->map))
        hand_on(v, e->map, VCmd_ShowMap, 0, goal, what);
}

/* ... on that map */
internal void log_goes(View *v, LogGoal goal, String8 what) {
    if (goal == Log_Places) {
        lit_show(v, what);
        return;
    }
    u32 at = goal == Log_Name ? place_named(v, what) : place_find(v, what);
    if (at != NONE)
        go_to(v, at, b_true);
}

/* a click on an entry: what an agent did opens or folds; anything else goes to its place, or shows its places */
internal void log_click(View *v, u32 slot) {
    LogEntry *e = log_clicked(v, slot);
    if (!e)
        return;
    if (e->kind == Log_Act) {
        log_fold(v, e->no);
        return;
    }
    log_go_to(v, e, Log_Places, e->places);
}

/* a name in a message that is a place on the map (its slot << 20 | where in its text) */
internal void log_click_link(View *v, u32 arg) {
    LogEntry *e = log_clicked(v, arg >> 20);
    usize a = arg & 0xfffff, b = a;
    if (!e || !e->style || a >= e->text.size || e->style[a] != Md_Link)
        return;
    while (a && e->style[a - 1] == Md_Link)
        a--;
    while (b < e->text.size && e->style[b] == Md_Link)
        b++;
    log_go_to(v, e, Log_Name, Str8Substr(e->text, a, b));
}

/* one step of what an agent did (its slot << 20 | which): to its place */
internal void log_click_step(View *v, u32 arg) {
    LogEntry *e = log_clicked(v, arg >> 20);
    if (e)
        log_go_to(v, e, Log_Place, log_place(e, arg & 0xfffff));
}

internal void log_click_more(View *v, u32 slot) {
    LogEntry *e = log_clicked(v, slot);
    if (e)
        log_fold(v, e->no);
}

/* the way to the newest, gliding, but never through all of a long log */
internal void log_click_newest(View *v) {
    Log *l = &v->talk->log;
    if (log_over(v) - l->top > 2 * l->room)
        log_go(v, log_over(v) - 2 * l->room);
    log_glide_by(v, log_over(v));
}

internal void log_grab_bar(View *v, f32 y) {
    Log *l = &v->talk->log;
    f32 over = log_over(v), at = l->bar_top + (over > 0 ? (l->bar_track - l->bar_h) * l->top / over : 0);
    l->bar_grab = bar_grab_at(y, at, l->bar_h);
    l->bar_drag = v->down = b_true;
    log_bar_to(v, y);
}

/* is it what lies uppermost there? */
internal b32 log_under(View *v, f32 x, f32 y) {
    Log *l = &v->talk->log;
    return l->w > 0 && !l->folded && x >= l->x && x < l->x + l->w && y >= l->y && y < l->y + l->h &&
           surface_at(v, x, y) == v->surface.log;
}

/* a notch of the wheel is three lines, and glides; a finger moves it one to one (View_WheelFinger) */
internal void log_wheel(View *v, f32 dy) {
    log_glide_by(v, -dy * 3 * log_line_h(v));
}

/* a page back or on, a line of the last one kept */
internal void log_page(View *v, i32 way) {
    log_glide_by(v, (f32)way * Max(log_line_h(v), v->talk->log.room - log_line_h(v)));
}

/* for a script: what there is of it, and where to click */
internal void log_state(View *v, Out *o) {
    Log *l = &v->talk->log;
    b32 drawn = l->w > 0 && !l->folded;
    OutF(o, "feed %u\nfeed_folded %d\nfeed_up %d\nfeed_newer %u\nsplit %.2f\n", log_count(v), l->folded,
         drawn ? (int)(log_over(v) - l->top + 0.5f) : 0, drawn ? log_newer(v) : 0, v->look.split);
    if (drawn) {
        if (!v->look.info_folded)
            OutF(o, "split_at %d %d\n", (int)(l->x + l->w / 2), (int)(l->y + l->h + U(v, LEFT_GAP) / 2));
        OutF(o, "feed_row %d %d\nfeed_h %d\n", (int)(l->x + U(v, 120)), (int)(l->view_y + U(v, 11)), (int)l->h);
        if (l->bar_h > 0)
            OutF(o, "feed_bar %d %d %d\n", (int)(l->x + l->w - U(v, 6)), (int)l->bar_top,
                 (int)(l->bar_top + l->bar_track));
    }
    LogEntry *e = log_newest(v);
    if (e) {
        char const *kinds[] = { "change", "say", "prompt", "act" };
        u32 lines = 1;
        for (usize k = 0; k < e->text.size; k++)
            lines += e->text.str[k] == '\n';
        OutF(o, "last %s %u %d\n", kinds[e->kind & 3], lines, log_open(v, e->no));
    }
}
