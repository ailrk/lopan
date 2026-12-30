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
internal void readers_end(MapTab *tab) {
    for (u32 k = 0; k < tab->desk_reader_count; k++) {
        Seen_Release(tab->desk_readers[k].seen);
        View_ReaderGone(tab->view, tab->desk_readers[k].key);
    }
    for (u32 k = 0; k < tab->ask_count; k++)
        ArenaRelease(tab->asks[k].arena);
    tab->desk_reader_count = tab->pass_count = tab->ask_count = 0;
    tab->ask_turn++; /* (an answer that is being made is for nobody now) */
}

/* ---- the yes that goes along with a message (view_reader.c) ---- */

internal void pass_drop(MapTab *tab, u64 number) {
    for (u32 k = tab->pass_count; k-- > 0;)
        if (tab->passes[k].number == number)
            tab->passes[k] = tab->passes[--tab->pass_count];
}

/* the user said No to that session, or took the leave out (0: to any): what was written to it gives nothing any more */
internal void pass_end(MapTab *tab, u64 session) {
    for (u32 k = tab->pass_count; k-- > 0;)
        if (!session || tab->passes[k].session == session)
            tab->passes[k] = tab->passes[--tab->pass_count];
}

/* the word for that message; the same again when it is sent once more */
internal String8 pass_make(MapTab *tab, u64 number, String8 session) {
    for (u32 k = 0; k < tab->pass_count; k++)
        if (tab->passes[k].number == number)
            return Str8(tab->passes[k].word, sizeof(tab->passes[k].word));
    if (tab->pass_count == ArrayCount(tab->passes)) {
        u32 oldest = 0;
        for (u32 k = 1; k < tab->pass_count; k++)
            if (tab->passes[k].number < tab->passes[oldest].number)
                oldest = k;
        pass_drop(tab, tab->passes[oldest].number);
    }
    ArenaTemp t = ScratchGet(0, 0);
    DeskPass *p = &tab->passes[tab->pass_count++];
    *p = (DeskPass){ .number = number, .session = Str8Hash(session) };
    MemCopy(p->word, Desk_Word(t.arena).str, sizeof(p->word));
    ScratchRelease(t);
    return Str8(p->word, sizeof(p->word));
}

/* what the session's program says of a message: only one that was handed on gives anything */
internal void pass_said(MapTab *tab, InboxMsg const *m) {
    if (Str8Match(m->kind, Str8Lit("dropped")))
        pass_drop(tab, m->number);
    for (u32 k = 0; k < tab->pass_count; k++)
        if (Str8Match(m->kind, Str8Lit("got")) && tab->passes[k].number == m->number)
            tab->passes[k].got = b_true;
}

/* does the question come from the session that a message was for, with its word? That word is then used up. (That the message
 * was handed on is said before the question comes) */
internal b32 pass_shown(MapTab *tab, MapAsk const *ask) {
    if (!ask->pass.size)
        return b_false;
    for (u32 k = 0; k < tab->pass_count; k++) {
        DeskPass *p = &tab->passes[k];
        if (p->got && Str8Match(ask->pass, Str8(p->word, sizeof(p->word))) && p->session == Str8Hash(ask->session)) {
            pass_drop(tab, p->number);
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

internal void readers_say(MapTab *tab, u32 side) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 all = Str8(0, 0);
    for (u32 k = 0; k < tab->desk_reader_count; k++)
        if (tab->desk_readers[k].side == side)
            all = Str8F(t.arena, "%.*s%.*s\n", Str8Expand(all), 12, (char *)tab->desk_readers[k].id);
    if (tab->app->sides[side].way)
        Way_Readers(tab->app->sides[side].way, all);
    ScratchRelease(t);
}

internal void desk_reader_gone(MapTab *tab, u32 k) {
    DeskReader *r = &tab->desk_readers[k];
    u32 side = r->side;
    if (r->told && tab->app->sides[side].way)
        Way_Forget(tab->app->sides[side].way, Str8(r->id, sizeof(r->id)));
    View_ReaderGone(tab->view, r->key);
    Seen_Release(r->seen);
    *r = tab->desk_readers[--tab->desk_reader_count];
    readers_say(tab, side);
    tab->app->dirty = b_true;
}

/* that program has ended */
internal void reader_ended(MapTab *tab, u32 side, String8 id) {
    for (u32 k = tab->desk_reader_count; k-- > 0;)
        if (tab->desk_readers[k].side == side &&
            Str8Match(id, Str8(tab->desk_readers[k].id, sizeof(tab->desk_readers[k].id))))
            desk_reader_gone(tab, k);
}

/* The agent's program, to notice when it ends. In another session now, it is no longer who was asked about: that line, that
 * yes or no and its sign go */
internal void desk_reader(MapTab *tab, u32 side, MapAsk const *ask, u64 key) {
    u64 program = asker_key(tab->app, side, Desk_Program(ask));
    for (u32 k = tab->desk_reader_count; k-- > 0;) {
        if (tab->desk_readers[k].key == key)
            return;
        if (tab->desk_readers[k].program == program)
            desk_reader_gone(tab, k);
    }
    if (tab->desk_reader_count == ArrayCount(tab->desk_readers))
        return;
    DeskReader *r = &tab->desk_readers[tab->desk_reader_count++];
    *r = (DeskReader){ .key = key, .program = program, .side = side };
    MemCopy(r->id, ask->reader.str, Min(ask->reader.size, sizeof(r->id)));
    readers_say(tab, side);
}

/* one whose yes was taken back: what was answered and not fetched yet is taken away */
internal void readers_look(MapTab *tab) {
    for (u32 k = 0; k < tab->desk_reader_count; k++) {
        DeskReader *r = &tab->desk_readers[k];
        if (!r->told || View_ReaderMay(tab->view, r->key) == Read_Yes)
            continue;
        r->told = b_false;
        Way_Forget(tab->app->sides[r->side].way, Str8(r->id, sizeof(r->id)));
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

internal void ask_work(MapTab *tab, Job *j) {
    (void)tab;
    if (Str8Match(j->map_ask.tool, Str8Lit("maps")))
        ask_maps(j);
    else
        j->part = Ask_Map(j->proj, j->old, &j->map_ask, &j->seen, j->arena, &j->msg);
}

/* the reader of that key; 0: it is gone */
internal DeskReader *reader_of(MapTab *tab, u64 key) {
    for (u32 k = 0; k < tab->desk_reader_count; k++)
        if (tab->desk_readers[k].key == key)
            return &tab->desk_readers[k];
    return 0;
}

internal void ask_answer(App *a, u32 side, MapAsk const *ask, char const *how, AskPart part, String8 text) {
    if (a->sides[side].way)
        Way_Answer(a->sides[side].way, ask->number, how, part, text);
}

internal void ask_done(MapTab *tab, Job *j) {
    DeskReader *r = tab->ask_turn == j->ask_turn ? reader_of(tab, j->ask_key) : 0;
    if (r && !r->seen)
        r->seen = j->seen;
    else
        Seen_Release(j->seen);
    if (!r)
        return;
    b32 may = View_ReaderMay(tab->view, j->ask_key) == Read_Yes;
    r->told |= may;
    ask_answer(tab->app, j->ask_side, &j->map_ask, may ? "ok" : "no", may ? j->part : (AskPart){ 0 },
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

internal void ask_start(MapTab *tab, u32 side, MapAsk const *ask, u64 key) {
    Job *j = job_new(tab, ask_work, ask_done, Str8(0, 0)); /* quiet: the log says what is read */
    j->map_ask = ask_copy(j->arena, *ask);
    j->grain = Str8Copy(j->arena, tab->grain);
    j->name = Str8Copy(j->arena, View_Place(tab->view));
    j->ask_side = side;
    j->ask_key = key;
    j->ask_turn = tab->ask_turn;
    DeskReader *r = reader_of(tab, key);
    if (r) {
        j->seen = r->seen;
        r->seen = 0;
    }
    job_start(tab, j);
}

/* each question is one quiet line in the log, as the files are that an agent reads */
internal void ask_told(MapTab *tab, MapAsk const *ask) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 what = ask->place.size ? ask->place : Str8Lit("this map"), said;
    u32 at = Idx_Find(View_Index(tab->view), ask->place);
    if (at != NODE_NONE && View_Index(tab->view)->nodes[at].name.size)
        what = View_Index(tab->view)->nodes[at].name;
    if (Str8Match(ask->tool, Str8Lit("find")))
        said = Str8F(t.arena, "searching this map for \xe2\x80\x98%.*s\xe2\x80\x99", Str8Expand(ask->words));
    else if (ask->tab.size && ask->key.size)
        said = Str8F(t.arena, "reading %.*s, %.*s, %.*s", Str8Expand(what), Str8Expand(ask->tab), Str8Expand(ask->key));
    else if (ask->tab.size)
        said = Str8F(t.arena, "reading %.*s, %.*s", Str8Expand(what), Str8Expand(ask->tab));
    else
        said = Str8F(t.arena, "reading %.*s", Str8Expand(what));
    View_Message(tab->view, Str8Lit("act"), ask->from, ask->session, 0, ask->place, said, app_now(tab->app));
    ScratchRelease(t);
}

/* A place on this map that the agent points at, or several (a line each). Answered at once: the window has it all. Which of
 * them are none is said, and nothing else of the map */
internal void ask_show(MapTab *tab, u32 side, MapAsk const *ask) {
    ArenaTemp t = ScratchGet(0, 0);
    InboxMsg m = { .from = ask->from, .session = ask->session, .text = ask->why };
    String8 none = Str8(0, 0), answer;
    for (String8 rest = ask->place; rest.size;) {
        String8 place = Str8Eat(&rest, '\n');
        Index *ix = View_Index(tab->view);
        if (Idx_Place(ix, place) == NODE_NONE && ix->node_count && Str8Match(ix->nodes[0].name, place))
            place = ix->nodes[0].id; /* the root by its name, as ask_node has it */
        b32 there = Idx_Place(ix, place) != NODE_NONE;
        String8 *to = there ? &m.place : &none;
        *to = to->size ? Str8Cat3(t.arena, *to, there ? Str8Lit("\n") : Str8Lit(", "), place) : place;
    }
    if (!m.place.size)
        answer = Str8F(t.arena, "No place %.*s on this map. Use find with this map to look one up.", Str8Expand(none));
    else {
        b32 moved = agent_shows(tab, &m);
        answer =
            moved ? Str8Lit("Shown to the user.")
                  : Str8Lit("The user's settings don't let agents move the map: they see in the log where you point.");
        if (none.size)
            answer = Str8F(t.arena, "%.*s No places here, and left out: %.*s.", Str8Expand(answer), Str8Expand(none));
    }
    ask_answer(tab->app, side, ask, "ok", (AskPart){ 0 }, answer);
    ScratchRelease(t);
}

/* a question came: it waits until nothing else is under way */
internal void ask_came(MapTab *tab, u32 side, AgentNews const *n) {
    if (tab->ask_count == ArrayCount(tab->asks))
        return; /* (it asks again) */
    Arena *arena = ArenaAlloc(MB(4));
    MapAsk ask;
    if (!Ask_Read(arena, n->text, &ask)) {
        ArenaRelease(arena);
        return;
    }
    ask.number = n->question;
    ask.session = side_session(tab->app, arena, side, ask.session);
    ask = ask_copy(arena, ask);
    tab->asks[tab->ask_count++] = (AskWaits){ .arena = arena, .side = side, .ask = ask };
}

/* the first of them, if nothing else is under way. True: there was one */
internal b32 ask_next(MapTab *tab) {
    if (!tab->ask_count || tab->job)
        return b_false;
    AskWaits w = tab->asks[0];
    MapAsk *ask = &w.ask;
    MemMove(tab->asks, tab->asks + 1, sizeof(tab->asks[0]) * --tab->ask_count);
    u64 key = asker_key(tab->app, w.side, Desk_Key(ask));
    tab->app->dirty = b_true;
    desk_reader(tab, w.side, ask, key);
    String8 machine = w.side ? Way_Machine(tab->app->sides[w.side].way) : Str8(0, 0);
    b32 known = View_ReaderAsks(tab->view, key, ask->from, ask->session, ask->title, machine, ask->why);
    if (known && pass_shown(tab, ask))
        View_ReaderGiven(tab->view, key);
    ReadMay may = known ? View_ReaderMay(tab->view, key) : Read_No;
    if (may != Read_Yes)
        ask_answer(tab->app, w.side, ask,
                   !known           ? "full"
                   : may == Read_No ? "no"
                                    : "asked",
                   (AskPart){ 0 }, Str8(0, 0));
    else if (View_Index(tab->view) && Str8Match(ask->tool, Str8Lit("show")))
        ask_show(tab, w.side, ask);
    else if (View_Index(tab->view) && !Proj_Gone(tab->proj)) {
        ask_told(tab, ask);
        ask_start(tab, w.side, ask, key);
    } else
        ask_answer(tab->app, w.side, ask, "ok", (AskPart){ 0 }, Str8Lit("The program behind this map has ended."));
    ArenaRelease(w.arena);
    return b_true;
}
