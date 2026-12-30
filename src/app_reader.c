/*
 * An agent's questions for the map that is shown (docs/agents.md): brought by the lopan-agent of its machine (app_agents.c),
 * answered if the user allowed that agent this map (view_reader.c), and only then.
 *
 * Only for what another program serves, or another machine: the code of a project beside it lopan-agent reads by itself. The
 * answer is worked out on the worker, as a page the user opens is, one at a time and after what they asked for themselves;
 * and the yes is looked at again when it is sent.
 *
 * A window that a script drives has no desk, unless the script says so (`desk`): there nobody could say yes but the script.
 *
 * Part of app_sdl.c: included there, and not compiled by itself.
 */

/* what was allowed is over, and so is what is asked: another map, or another machine */
internal void readers_end(App *a) {
    for (u32 k = 0; k < a->desk_reader_count; k++) {
        Seen_Release(a->desk_readers[k].seen);
        View_ReaderGone(a->view, a->desk_readers[k].key);
    }
    for (u32 k = 0; k < a->ask_count; k++)
        ArenaRelease(a->asks[k].arena);
    a->desk_reader_count = a->pass_count = a->ask_count = 0;
    a->ask_turn++; /* (an answer that is being made is for nobody now) */
}

/* ---- the yes that goes along with a message (view_reader.c) ---- */

internal void pass_drop(App *a, u64 number) {
    for (u32 k = a->pass_count; k-- > 0;)
        if (a->passes[k].number == number)
            a->passes[k] = a->passes[--a->pass_count];
}

/* the user said No to that session, or took the leave out (0: to any): what was written to it gives nothing any more */
internal void pass_end(App *a, u64 session) {
    for (u32 k = a->pass_count; k-- > 0;)
        if (!session || a->passes[k].session == session)
            a->passes[k] = a->passes[--a->pass_count];
}

/* the word for that message; the same again when it is sent once more */
internal String8 pass_make(App *a, u64 number, String8 session) {
    for (u32 k = 0; k < a->pass_count; k++)
        if (a->passes[k].number == number)
            return Str8(a->passes[k].word, sizeof(a->passes[k].word));
    if (a->pass_count == ArrayCount(a->passes)) {
        u32 oldest = 0;
        for (u32 k = 1; k < a->pass_count; k++)
            if (a->passes[k].number < a->passes[oldest].number)
                oldest = k;
        pass_drop(a, a->passes[oldest].number);
    }
    ArenaTemp t = ScratchGet(0, 0);
    DeskPass *p = &a->passes[a->pass_count++];
    *p = (DeskPass){ .number = number, .session = Str8Hash(session) };
    MemCopy(p->word, Desk_Word(t.arena).str, sizeof(p->word));
    ScratchRelease(t);
    return Str8(p->word, sizeof(p->word));
}

/* what the session's program says of a message: only one that was handed on gives anything */
internal void pass_said(App *a, InboxMsg const *m) {
    if (Str8Match(m->kind, Str8Lit("dropped")))
        pass_drop(a, m->number);
    for (u32 k = 0; k < a->pass_count; k++)
        if (Str8Match(m->kind, Str8Lit("got")) && a->passes[k].number == m->number)
            a->passes[k].got = b_true;
}

/* does the question come from the session that a message was for, with its word? That word is then used up. (That the message
 * was handed on is said before the question comes) */
internal b32 pass_shown(App *a, MapAsk const *ask) {
    if (!ask->pass.size)
        return b_false;
    for (u32 k = 0; k < a->pass_count; k++) {
        DeskPass *p = &a->passes[k];
        if (p->got && Str8Match(ask->pass, Str8(p->word, sizeof(p->word))) && p->session == Str8Hash(ask->session)) {
            pass_drop(a, p->number);
            return b_true;
        }
    }
    return b_false;
}

/* ---- who asks ---- */

/* a program in its session of now, and that program alone, each with its machine: never 0 */
internal u64 asker_key(App *a, u32 side, u64 of) {
    u64 salt = a->sides[side].salt;
    return salt ? (of ^ salt) | 1 : of;
}

internal void readers_say(App *a, u32 side) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 all = Str8(0, 0);
    for (u32 k = 0; k < a->desk_reader_count; k++)
        if (a->desk_readers[k].side == side)
            all = Str8F(t.arena, "%.*s%.*s\n", Str8Expand(all), 12, (char *)a->desk_readers[k].id);
    if (a->sides[side].way)
        Way_Readers(a->sides[side].way, all);
    ScratchRelease(t);
}

internal void desk_reader_gone(App *a, u32 k) {
    DeskReader *r = &a->desk_readers[k];
    u32 side = r->side;
    if (r->told && a->sides[side].way)
        Way_Forget(a->sides[side].way, Str8(r->id, sizeof(r->id)));
    View_ReaderGone(a->view, r->key);
    Seen_Release(r->seen);
    *r = a->desk_readers[--a->desk_reader_count];
    readers_say(a, side);
    a->dirty = b_true;
}

/* that program has ended */
internal void reader_ended(App *a, u32 side, String8 id) {
    for (u32 k = a->desk_reader_count; k-- > 0;)
        if (a->desk_readers[k].side == side &&
            Str8Match(id, Str8(a->desk_readers[k].id, sizeof(a->desk_readers[k].id))))
            desk_reader_gone(a, k);
}

/* The agent's program, to notice when it ends. In another session now, it is no longer who was asked about: that line, that
 * yes or no and its sign go */
internal void desk_reader(App *a, u32 side, MapAsk const *ask, u64 key) {
    u64 program = asker_key(a, side, Desk_Program(ask));
    for (u32 k = a->desk_reader_count; k-- > 0;) {
        if (a->desk_readers[k].key == key)
            return;
        if (a->desk_readers[k].program == program)
            desk_reader_gone(a, k);
    }
    if (a->desk_reader_count == ArrayCount(a->desk_readers))
        return;
    DeskReader *r = &a->desk_readers[a->desk_reader_count++];
    *r = (DeskReader){ .key = key, .program = program, .side = side };
    MemCopy(r->id, ask->reader.str, Min(ask->reader.size, sizeof(r->id)));
    readers_say(a, side);
}

/* one whose yes was taken back: what was answered and not fetched yet is taken away */
internal void readers_look(App *a) {
    for (u32 k = 0; k < a->desk_reader_count; k++) {
        DeskReader *r = &a->desk_readers[k];
        if (!r->told || View_ReaderMay(a->view, r->key) == Read_Yes)
            continue;
        r->told = b_false;
        Way_Forget(a->sides[r->side].way, Str8(r->id, sizeof(r->id)));
    }
}

/* ---- the answer ---- */

/* the map as the user opened it, and what stands at its top: what `maps` says of it */
internal void ask_maps(Job *j) {
    Out *o = &j->msg;
    MapAsk top = { .tool = Str8Lit("inside") };
    OutF(o, "%.*s", Str8Expand(j->name));
    if (j->grain.size)
        OutF(o, ", detail level %.*s", Str8Expand(j->grain));
    OutF(o, ", %u things\n", j->old->node_count);
    Ask_Map(j->proj, j->old, &top, &j->seen, j->arena, o);
}

internal void ask_work(App *a, Job *j) {
    (void)a;
    if (Str8Match(j->map_ask.tool, Str8Lit("maps")))
        ask_maps(j);
    else
        j->part = Ask_Map(j->proj, j->old, &j->map_ask, &j->seen, j->arena, &j->msg);
}

/* the reader of that key; 0: it is gone */
internal DeskReader *reader_of(App *a, u64 key) {
    for (u32 k = 0; k < a->desk_reader_count; k++)
        if (a->desk_readers[k].key == key)
            return &a->desk_readers[k];
    return 0;
}

internal void ask_answer(App *a, u32 side, MapAsk const *ask, char const *how, AskPart part, String8 text) {
    if (a->sides[side].way)
        Way_Answer(a->sides[side].way, ask->number, how, part, text);
}

internal void ask_done(App *a, Job *j) {
    DeskReader *r = a->ask_turn == j->ask_turn ? reader_of(a, j->ask_key) : 0;
    if (r && !r->seen)
        r->seen = j->seen;
    else
        Seen_Release(j->seen);
    if (!r)
        return;
    b32 may = View_ReaderMay(a->view, j->ask_key) == Read_Yes;
    r->told |= may;
    ask_answer(a, j->ask_side, &j->map_ask, may ? "ok" : "no", may ? j->part : (AskPart){ 0 },
               may ? OutString(&j->msg) : Str8(0, 0));
}

/* its texts, in an arena of its own */
internal MapAsk ask_copy(Arena *arena, MapAsk ask) {
    String8 *fields[] = { &ask.number, &ask.reader, &ask.word, &ask.tool,    &ask.place, &ask.tab, &ask.key, &ask.part,
                          &ask.words,  &ask.by,     &ask.from, &ask.session, &ask.title, &ask.why, &ask.pass };
    for (u32 i = 0; i < ArrayCount(fields); i++)
        *fields[i] = Str8Copy(arena, *fields[i]);
    return ask;
}

internal void ask_start(App *a, u32 side, MapAsk const *ask, u64 key) {
    Job *j = job_new(a, ask_work, ask_done, Str8(0, 0)); /* quiet: the log says what is read */
    j->map_ask = ask_copy(j->arena, *ask);
    j->grain = Str8Copy(j->arena, a->grain);
    j->name = Str8Copy(j->arena, View_Place(a->view));
    j->ask_side = side;
    j->ask_key = key;
    j->ask_turn = a->ask_turn;
    DeskReader *r = reader_of(a, key);
    if (r) {
        j->seen = r->seen;
        r->seen = 0;
    }
    job_start(a, j);
}

/* each question is one quiet line in the log, as the files are that an agent reads */
internal void ask_told(App *a, MapAsk const *ask) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 what = ask->place.size ? ask->place : Str8Lit("this map"), said;
    u32 at = Idx_Find(View_Index(a->view), ask->place);
    if (at != NODE_NONE && View_Index(a->view)->nodes[at].name.size)
        what = View_Index(a->view)->nodes[at].name;
    if (Str8Match(ask->tool, Str8Lit("find")))
        said = Str8F(t.arena, "searching this map for \xe2\x80\x98%.*s\xe2\x80\x99", Str8Expand(ask->words));
    else if (ask->tab.size && ask->key.size)
        said = Str8F(t.arena, "reading %.*s, %.*s, %.*s", Str8Expand(what), Str8Expand(ask->tab), Str8Expand(ask->key));
    else if (ask->tab.size)
        said = Str8F(t.arena, "reading %.*s, %.*s", Str8Expand(what), Str8Expand(ask->tab));
    else
        said = Str8F(t.arena, "reading %.*s", Str8Expand(what));
    View_Message(a->view, Str8Lit("act"), ask->from, ask->session, 0, ask->place, said, app_now(a));
    ScratchRelease(t);
}

/* A place on this map that the agent points at, or several (a line each). Answered at once: the window has it all. Which of
 * them are none is said, and nothing else of the map */
internal void ask_show(App *a, u32 side, MapAsk const *ask) {
    ArenaTemp t = ScratchGet(0, 0);
    InboxMsg m = { .from = ask->from, .session = ask->session, .text = ask->why };
    String8 none = Str8(0, 0), answer;
    for (String8 rest = ask->place; rest.size;) {
        String8 place = Str8Eat(&rest, '\n');
        Index *ix = View_Index(a->view);
        if (Idx_Place(ix, place) == NODE_NONE && ix->node_count && Str8Match(ix->nodes[0].name, place))
            place = ix->nodes[0].id; /* the root by its name, as ask_node has it */
        b32 there = Idx_Place(ix, place) != NODE_NONE;
        String8 *to = there ? &m.place : &none;
        *to = to->size ? Str8Cat3(t.arena, *to, there ? Str8Lit("\n") : Str8Lit(", "), place) : place;
    }
    if (!m.place.size)
        answer = Str8F(t.arena, "No place %.*s on this map. Use find with this map to look one up.", Str8Expand(none));
    else {
        b32 moved = agent_shows(a, &m);
        answer =
            moved ? Str8Lit("Shown to the user.")
                  : Str8Lit("The user's settings don't let agents move the map: they see in the log where you point.");
        if (none.size)
            answer = Str8F(t.arena, "%.*s No places here, and left out: %.*s.", Str8Expand(answer), Str8Expand(none));
    }
    ask_answer(a, side, ask, "ok", (AskPart){ 0 }, answer);
    ScratchRelease(t);
}

/* a question came: it waits until nothing else is under way */
internal void ask_came(App *a, u32 side, AgentNews const *n) {
    if (a->ask_count == ArrayCount(a->asks))
        return; /* (it asks again) */
    Arena *arena = ArenaAlloc(MB(4));
    MapAsk ask;
    if (!Ask_Read(arena, n->text, &ask)) {
        ArenaRelease(arena);
        return;
    }
    ask.number = n->question;
    ask.session = side_session(a, arena, side, ask.session);
    ask = ask_copy(arena, ask);
    a->asks[a->ask_count++] = (AskWaits){ .arena = arena, .side = side, .ask = ask };
}

/* the first of them, if nothing else is under way. True: there was one */
internal b32 ask_next(App *a) {
    if (!a->ask_count || a->job)
        return b_false;
    AskWaits w = a->asks[0];
    MapAsk *ask = &w.ask;
    MemMove(a->asks, a->asks + 1, sizeof(a->asks[0]) * --a->ask_count);
    u64 key = asker_key(a, w.side, Desk_Key(ask));
    a->dirty = b_true;
    desk_reader(a, w.side, ask, key);
    String8 machine = w.side ? Way_Machine(a->sides[w.side].way) : Str8(0, 0);
    b32 known = View_ReaderAsks(a->view, key, ask->from, ask->session, ask->title, machine, ask->why);
    if (known && pass_shown(a, ask))
        View_ReaderGiven(a->view, key);
    ReadMay may = known ? View_ReaderMay(a->view, key) : Read_No;
    if (may != Read_Yes)
        ask_answer(a, w.side, ask, !known ? "full" : may == Read_No ? "no" : "asked", (AskPart){ 0 }, Str8(0, 0));
    else if (View_Index(a->view) && Str8Match(ask->tool, Str8Lit("show")))
        ask_show(a, w.side, ask);
    else if (View_Index(a->view) && !Proj_Gone(a->proj)) {
        ask_told(a, ask);
        ask_start(a, w.side, ask, key);
    } else
        ask_answer(a, w.side, ask, "ok", (AskPart){ 0 }, Str8Lit("The program behind this map has ended."));
    ArenaRelease(w.arena);
    return b_true;
}
