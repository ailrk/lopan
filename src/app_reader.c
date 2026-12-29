/*
 * An agent's questions for the map that is shown (docs/agents.md): taken from the window's desk (lopan_desk.c), answered if
 * the user allowed that agent this map (view_reader.c), and only then.
 *
 * Only for what another program serves, or another machine: the code of a project here lopan-agent reads by itself. The
 * answer is worked out on the worker, as a page the user opens is, one at a time and after what they asked for themselves;
 * and the yes is looked at again when it is written.
 *
 * A window that a script drives has no desk, unless the script says so (`desk`): there nobody could say yes but the script.
 *
 * Part of app_sdl.c: included there, and not compiled by itself.
 */

#define DESK_LOOK_MS                                                                                                   \
    250 /* the folder is looked into as often, where nothing tells of a change; and while someone reads */
#define DESK_TIDY_MS 1000

internal void desk_close(App *a) {
    Desk_Close(&a->desk);
    for (u32 k = 0; k < a->desk_reader_count; k++)
        Seen_Release(a->desk_readers[k].seen);
    a->desk_reader_count = a->pass_count = 0;
    if (a->view)
        View_SetAsked(a->view, b_false);
}

/* anew for each project: what was allowed for the last one is not for this */
internal void desk_open(App *a) {
    desk_close(a);
    if (!a->proj || Proj_FilesHere(a->proj) || !Desk_Open(&a->desk)) /* (code here needs no yes) */
        return;
    View_SetAsked(a->view, b_true);
    ArenaTemp t = ScratchGet(0, 0);
    String8 dir = Desk_Dir(t.arena);
    if (!a->desk_watch)
        a->desk_watch = OS_WatchMake();
    if (a->desk_watch)
        OS_WatchDirs(a->desk_watch, &dir, 1);
    ScratchRelease(t);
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
    if (!a->desk.arena)
        return Str8(0, 0);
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

/* does the question come from the session that a message was for, with its word? That word is then used up */
internal b32 pass_shown(App *a, MapAsk const *ask) {
    if (!ask->pass.size)
        return b_false;
    read_inbox(a, b_true); /* (that it was handed on is said there, just before) */
    for (u32 k = 0; k < a->pass_count; k++) {
        DeskPass *p = &a->passes[k];
        if (p->got && Str8Match(ask->pass, Str8(p->word, sizeof(p->word))) && p->session == Str8Hash(ask->session)) {
            pass_drop(a, p->number);
            return b_true;
        }
    }
    return b_false;
}

internal void desk_reader_gone(App *a, u32 k) {
    Desk_Sweep(&a->desk, a->desk_readers[k].key);
    View_ReaderGone(a->view, a->desk_readers[k].key);
    Seen_Release(a->desk_readers[k].seen);
    a->desk_readers[k] = a->desk_readers[--a->desk_reader_count];
    a->dirty = b_true;
}

/* The agent's program, to notice when it ends. In another session now, it is no longer who was asked about: that line, that
 * yes or no and its sign go */
internal void desk_reader(App *a, MapAsk const *ask, u64 key) {
    u64 program = Desk_Program(ask);
    for (u32 k = a->desk_reader_count; k-- > 0;) {
        if (a->desk_readers[k].key == key)
            return;
        if (a->desk_readers[k].program == program)
            desk_reader_gone(a, k);
    }
    if (a->desk_reader_count == ArrayCount(a->desk_readers))
        return;
    DeskReader *r = &a->desk_readers[a->desk_reader_count++];
    r->key = key;
    r->program = program;
    r->seen = 0;
    MemCopy(r->id, ask->reader.str, sizeof(r->id));
}

/* answers nobody came for, programs that ended, answers for one whose yes was taken back */
internal void desk_tidy(App *a) {
    Desk_Sweep(&a->desk, 0);
    for (u32 k = a->desk_reader_count; k-- > 0;) {
        DeskReader *r = &a->desk_readers[k];
        if (!Reader_Runs(Str8(r->id, sizeof(r->id))))
            desk_reader_gone(a, k);
        else if (View_ReaderMay(a->view, r->key) != Read_Yes)
            Desk_Sweep(&a->desk, r->key);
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

/* the reader of that key, of the desk that is open; 0: it is gone */
internal DeskReader *reader_of(App *a, u64 key) {
    for (u32 k = 0; k < a->desk_reader_count; k++)
        if (a->desk_readers[k].key == key)
            return &a->desk_readers[k];
    return 0;
}

internal void ask_done(App *a, Job *j) {
    DeskReader *r = a->desk.arena && Str8Match(a->desk.id, j->desk) ? reader_of(a, Desk_Key(&j->map_ask)) : 0;
    if (r && !r->seen)
        r->seen = j->seen;
    else
        Seen_Release(j->seen);
    b32 may = View_ReaderMay(a->view, Desk_Key(&j->map_ask)) == Read_Yes;
    Desk_Answer(&a->desk, &j->map_ask, may ? "ok" : "no", may ? j->part : (AskPart){ 0 },
                may ? OutString(&j->msg) : Str8(0, 0));
}

internal void ask_start(App *a, MapAsk const *ask) {
    Job *j = job_new(a, ask_work, ask_done, Str8(0, 0)); /* quiet: the log says what is read */
    MapAsk *own = &j->map_ask;
    *own = *ask;
    String8 *fields[] = { &own->number, &own->reader, &own->word, &own->tool, &own->place,   &own->tab,   &own->key,
                          &own->part,   &own->words,  &own->by,   &own->from, &own->session, &own->title, &own->why };
    for (u32 i = 0; i < ArrayCount(fields); i++)
        *fields[i] = Str8Copy(j->arena, *fields[i]);
    j->grain = Str8Copy(j->arena, a->grain);
    j->name = Str8Copy(j->arena, View_Place(a->view));
    j->desk = Str8Copy(j->arena, a->desk.id);
    DeskReader *r = reader_of(a, Desk_Key(ask));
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
internal void ask_show(App *a, MapAsk const *ask) {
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
    Desk_Answer(&a->desk, ask, "ok", (AskPart){ 0 }, answer);
    ScratchRelease(t);
}

/* one question taken from the desk, if there is one and nothing else is under way. True: there was one */
internal b32 desk_serve(App *a) {
    if (!a->desk.arena || a->job)
        return b_false;
    ArenaTemp t = ScratchGet(0, 0);
    MapAsk ask;
    b32 got = Desk_Next(&a->desk, t.arena, &ask);
    if (got) {
        u64 key = Desk_Key(&ask);
        a->dirty = b_true;
        desk_reader(a, &ask, key);
        b32 known = View_ReaderAsks(a->view, key, ask.from, ask.session, ask.title, ask.why);
        if (known && pass_shown(a, &ask))
            View_ReaderGiven(a->view, key);
        ReadMay may = known ? View_ReaderMay(a->view, key) : Read_No;
        if (may != Read_Yes)
            Desk_Answer(&a->desk, &ask, !known ? "full" : may == Read_No ? "no" : "asked", (AskPart){ 0 }, Str8(0, 0));
        else if (View_Index(a->view) && Str8Match(ask.tool, Str8Lit("show")))
            ask_show(a, &ask);
        else if (View_Index(a->view) && !Proj_Gone(a->proj)) {
            ask_told(a, &ask);
            ask_start(a, &ask);
        } else
            Desk_Answer(&a->desk, &ask, "ok", (AskPart){ 0 }, Str8Lit("The program behind this map has ended."));
    }
    ScratchRelease(t);
    return got;
}

/* between frames */
internal void read_asks(App *a) {
    if (!a->desk.arena)
        return;
    u64 now = OS_NowMs();
    if (now >= a->desk_tidy) {
        a->desk_tidy = now + DESK_TIDY_MS;
        desk_tidy(a);
    }
    i32 told = a->desk_watch ? OS_WatchPoll(a->desk_watch) : -1;
    if (told > 0)
        a->desk_waits = b_true;
    if (told < 0 && now >= a->desk_look) {
        a->desk_look = now + DESK_LOOK_MS;
        a->desk_waits = b_true;
    }
    /* (while a job runs they wait: looked at again when it is done) */
    if (a->desk_waits && !a->job)
        a->desk_waits = desk_serve(a);
}
