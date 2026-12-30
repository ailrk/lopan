/*
 * The agents that the window hears of, and writes to: on this computer, and on the machine the map is of a place on. Each has a
 * lopan-agent of its own that says so (lopan_agents.c, docs/agents-wire.md), and here the two are put together: one list of
 * sessions, one log. The window reads and writes no file of the agents'.
 *
 * Whatever comes from a machine is known here by that machine, too: its mailboxes begin with THERE, its sessions' numbers and
 * its askers' have the machine in them. So none there can be taken for one here.
 *
 * Part of app_sdl.c: included there, and not compiled by itself.
 */

#define THERE            '+' /* before the id of a mailbox on the map's machine */
#define SESSIONS_LOOK_MS 1000
#define SCRIPT_WAITS_MS  5000

/* ---- who is meant ---- */

/* the side whose machine the map is of a place on: of its agents the card speaks */
internal u32 side_main(App *a) {
    return a->sides[1].way ? 1 : 0;
}

internal u32 side_of(String8 box) {
    return box.size && box.str[0] == THERE;
}

internal String8 side_box(Arena *arena, u32 side, String8 box) {
    return side ? Str8F(arena, "%c%.*s", THERE, Str8Expand(box)) : box;
}

/* (its first letters stay: they are what is shown of it) */
internal String8 side_session(App *a, Arena *arena, u32 side, String8 session) {
    u64 salt = a->sides[side].salt;
    return salt && session.size
               ? Str8F(arena, "%.*s" VIEW_SESSION_ON "%llx", Str8Expand(session), (unsigned long long)salt)
               : session;
}

/* ---- the map it is open for ---- */

internal void side_open(App *a, u32 k, WayMap map) {
    AgentSide *s = &a->sides[k];
    s->files = map.files;
    /* (a window that a script drives has no desk, unless it says so: nobody could say yes there but the script) */
    map.desk = map.files || (a->scripted && !a->desk_wanted) ? Str8(0, 0) : Str8Lit("new");
    if (Way_Open(s->way, &map))
        return; /* the same again: its sessions stand there until it says more */
    if (s->arena)
        ArenaClear(s->arena);
    s->all = 0;
    s->count = s->left_out = 0;
}

internal void side_close(App *a, u32 k) {
    AgentSide *s = &a->sides[k];
    Way_Close(s->way, a->scripted || a->quit); /* (at the end nobody else could end one that hangs on a dead line) */
    if (s->arena)
        ArenaRelease(s->arena);
    *s = (AgentSide){ 0 };
}

/* what was allowed for the last map is not for the next */
internal void agents_forget(App *a) {
    readers_end(a);
    if (a->news_held)
        ArenaClear(a->news_held);
    a->held = a->held_last = 0;
    a->connecting = Connecting_No;
    a->next_sessions = a->next_start = 0;
}

internal void agents_open(App *a) {
    /* (in a page what is reserved is gone: more is taken only when there is something to put there) */
    if (!a->news_arena)
        a->news_arena = ArenaAlloc(GB(1));
    agents_forget(a);
    ArenaTemp t = ScratchGet(0, 0);
    WayMap there = { 0 },
           here = { .key = Proj_Root(a->proj), .folders = Proj_Folders(a->proj), .files = Proj_FilesHere(a->proj) };
    b32 is_there = Proj_There(a->proj, t.arena, &there.key, &there.folders, &there.files);
    String8 host = Proj_RemoteHost(a->proj);
    if (a->sides[1].way && !(is_there && Str8Match(Way_Host(a->sides[1].way), host)))
        side_close(a, 1);
    if (!a->sides[0].way)
        a->sides[0].way = Way_Make(Str8(0, 0));
    if (is_there && !a->sides[1].way)
        a->sides[1].way = Way_Make(host);
    side_open(a, 0, here);
    if (is_there)
        side_open(a, 1, there);
    ScratchRelease(t);
}

/* no map any more: what is written goes, and nothing is heard */
internal void agents_close(App *a) {
    if (!a->news_arena)
        return;
    agents_forget(a);
    for (u32 k = 0; k < 2; k++)
        side_close(a, k);
}

/* The name in the settings leads to this very computer: one way is enough, and it is the one that knows the map by its own
 * folder, as the agents do */
internal void sides_join(App *a) {
    ArenaTemp t = ScratchGet(0, 0);
    WayMap map = { 0 };
    Proj_There(a->proj, t.arena, &map.key, &map.folders, &map.files);
    side_close(a, 1);
    readers_end(a);
    side_open(a, 0, map);
    Way_Look(a->sides[0].way); /* (a script waits for that) */
    ScratchRelease(t);
}

/* F5: a line that is gone is tried again now, by the settings as the file has them */
internal void agents_again(App *a) {
    for (u32 k = 0; k < 2; k++)
        if (a->sides[k].way && Way_State(a->sides[k].way) != Way_On) {
            Settings_Load();
            Way_Again(a->sides[k].way);
        }
}

/* ---- what is said ---- */

internal String8 wants_to_show(Arena *arena, String8 place) {
    u32 count = 1;
    for (usize i = 0; i < place.size; i++)
        count += place.str[i] == '\n';
    return count > 1 ? Str8F(arena, TRF("wants to show %u places"), count)
                     : Str8F(arena, TRF("wants to show %.*s"), Str8Expand(place));
}

/* An agent asks for a place, or several: the map goes there if the settings let it, else the log says where it pointed.
 * False: the map did not move */
internal b32 agent_shows(App *a, InboxMsg const *m) {
    String8 allow = Settings_Get("agents"); /* move (the default), follow, show */
    b32 may = !Str8Match(allow, Str8Lit("show")) && (!Str8Match(allow, Str8Lit("follow")) || View_Following(a->view));
    b32 moved = may && View_Show(a->view, m->place, m->from, m->session, app_now(a));
    ArenaTemp t = ScratchGet(0, 0);
    if (m->text.size || !moved)
        View_Message(a->view, Str8Lit("say"), m->from, m->session, m->number, m->place,
                     m->text.size ? m->text : wants_to_show(t.arena, m->place), app_now(a));
    ScratchRelease(t);
    return moved;
}

internal void message_show(App *a, InboxMsg const *m) {
    if (Str8Match(m->kind, Str8Lit("focus")))
        agent_shows(a, m);
    else
        View_Message(a->view, m->kind, m->from, m->session, m->number, m->place, m->text, app_now(a));
    a->dirty = b_true;
}

/* paused, the window shows what is said when that ends, all at once */
internal void message_came(App *a, u32 side, InboxMsg m) {
    m.session = side_session(a, a->news_arena, side, m.session);
    pass_said(a, &m);
    if (!View_Paused(a->view)) {
        message_show(a, &m);
        return;
    }
    if (!a->news_held)
        a->news_held = ArenaAlloc(MB(64));
    Arena *arena = a->news_held;
    HeldMsg *h = PushStruct(arena, HeldMsg);
    h->msg = (InboxMsg){ .kind = Str8Copy(arena, m.kind),
                         .time = m.time,
                         .from = Str8Copy(arena, m.from),
                         .session = Str8Copy(arena, m.session),
                         .number = m.number,
                         .place = Str8Copy(arena, m.place),
                         .text = Str8Copy(arena, m.text) };
    if (a->held_last)
        a->held_last->next = h;
    else
        a->held = h;
    a->held_last = h;
}

internal void held_show(App *a) {
    if (!a->held || View_Paused(a->view))
        return;
    for (HeldMsg *h = a->held; h; h = h->next)
        message_show(a, &h->msg);
    a->held = a->held_last = 0;
    ArenaClear(a->news_held);
}

/* ---- the sessions ---- */

internal void sessions_came(App *a, u32 k, AgentNews const *n) {
    AgentSide *s = &a->sides[k];
    if (!s->arena)
        s->arena = ArenaAlloc(MB(16));
    Arena *arena = s->arena;
    ArenaClear(arena);
    s->all = PushArray(arena, AgentSession, n->count + 1);
    s->count = n->count;
    s->left_out = n->left_out;
    for (u32 i = 0; i < n->count; i++) {
        AgentSession *to = &s->all[i];
        *to = n->sessions[i];
        String8 *own[] = { &to->id, &to->session, &to->name, &to->from, &to->root, &to->state };
        for (u32 f = 0; f < ArrayCount(own); f++)
            *own[f] = Str8Copy(arena, *own[f]);
    }
    a->next_sessions = 0;
}

internal void waiting_came(App *a, u32 k, AgentNews const *n) {
    for (u32 i = 0; i < n->count; i++)
        n->waits[i].session = side_box(a->news_arena, k, n->waits[i].session);
    if (View_SetWaiting(a->view, k ? Str8Lit("+") : Str8(0, 0), n->waits, n->count, app_now(a)))
        a->dirty = b_true;
}

/* a session's folder as it is shown: from the home folder on, and nothing in it that could turn or hide what stands beside it */
internal String8 folder_said(Arena *arena, String8 folder) {
    String8 home = OS_Env("HOME");
    if (home.size > 1 && Str8HasPrefix(folder, home) && (folder.size == home.size || folder.str[home.size] == '/'))
        folder = Str8Cat2(arena, Str8Lit("~"), Str8Skip(folder, home.size));
    return View_Said(arena, folder);
}

/* one of them, as it is to stand in the list */
internal AgentSession session_said(App *a, Arena *arena, u32 k, AgentSession s) {
    AgentSide *side = &a->sides[k];
    s.id = side_box(arena, k, s.id);
    s.session = side_session(a, arena, k, s.session);
    s.folder = k ? View_Said(arena, s.root) : folder_said(arena, s.root);
    s.name = View_Said(arena, s.name);
    s.from = View_Said(arena, s.from);
    s.machine = k ? View_Said(arena, Way_Machine(side->way)) : Str8(0, 0);
    s.away = Way_State(side->way) != Way_On;
    s.has_files = side->files;
    if (s.can == Session_TakesNone)
        s.why_not = Str8Match(s.from, Str8Lit("claude"))    ? TR("start it again")
                    : Str8Match(s.from, Str8Lit("copilot")) ? TR("connect it with `lopan-agent setup copilot`")
                                                            : TR("lopan has no way to this agent yet");
    else if (s.can == Session_OtherLopan)
        s.why_not = TR("runs with another version of lopan: start it again");
    else if (s.can == Session_NotSetUp)
        s.why_not = TR("not set up yet: see below");
    else if (s.can == Session_Older)
        s.why_not = TR("Started with an older lopan: start them again");
    return s;
}

/* where it stands: those of the map's folder first, those that can't be written to last */
internal u32 session_rank(AgentSession const *s) {
    return s->can == Session_Can ? (s->belongs ? 0 : s->last ? 1 : 2) : s->can == Session_Older ? 4 : 3;
}

internal void sessions_show(App *a, b32 look) {
    if (!look && OS_NowMs() < a->next_sessions)
        return;
    a->next_sessions = OS_NowMs() + SESSIONS_LOOK_MS;
    ArenaTemp t = ScratchGet(0, 0);
    AgentSession *all = PushArray(t.arena, AgentSession, SESSIONS_MOST);
    u32 n = 0, left_out = 0;
    for (u32 rank = 0; rank < 5; rank++)
        for (u32 k = 0; k < 2; k++)
            for (u32 i = 0; i < a->sides[k].count; i++) {
                AgentSession const *s = &a->sides[k].all[i];
                if (session_rank(s) != rank)
                    continue;
                if (n < SESSIONS_MOST)
                    all[n++] = session_said(a, t.arena, k, *s);
                else
                    left_out++;
            }
    left_out += a->sides[0].left_out + a->sides[1].left_out;
    /* two windows on one project hear the same inbox: what each writes has a number of its own. (Where this is in memory
     * differs from one window to the next, also where two are opened at the same moment) */
    if (!a->window_number)
        a->window_number = Str8Hash(Str8F(t.arena, "%p %llu %llu", (void *)a, (unsigned long long)OS_UnixTime(),
                                          (unsigned long long)OS_NowMs())) %
                           CHAT_WINDOW_DIGITS;
    u64 ms = (OS_UnixTime() * 1000 + OS_NowMs() % 1000) % 10000000000ull;
    if (View_SetSessions(a->view, all, n, left_out, OS_UnixTime(), ms * CHAT_WINDOW_DIGITS + a->window_number))
        a->dirty = b_true;
    ScratchRelease(t);
}

/* ---- the first minute with an agent (view_start.c) ---- */

internal b32 under_git(String8 folder) {
    ArenaTemp t = ScratchGet(0, 0);
    b32 found = b_false;
    for (String8 dir = folder; dir.size > 1 && !found;) {
        found = OS_StatPath(Str8PathJoin(t.arena, dir, Str8Lit(".git"))).kind != OS_Kind_None;
        String8 up = Str8PathDir(dir);
        if (up.size >= dir.size)
            break;
        dir = up;
    }
    ScratchRelease(t);
    return found;
}

/* `lopan-agent setup claude` ends with that if it finds no `claude`: a window has not a shell's PATH */
#define SETUP_NO_CLAUDE    3
#define SETUP_OTHER_SERVER 4 /* all is done, but a server called lopan was there that isn't ours: it is left as it is */

internal void connect_said(App *a, i32 exit, b32 set_up) {
    a->connecting = Connecting_No;
    View_SetOtherServer(a->view, exit == SETUP_OTHER_SERVER);
    if (exit == SETUP_OTHER_SERVER)
        exit = 0;
    String8 why = exit == SETUP_NO_CLAUDE ? TR("`claude` was not found. Run this in the terminal you start it from:")
                  : exit                  ? TR("That didn't work. In a terminal, this says why:")
                  : set_up                ? Str8(0, 0)
                                          : TR("This needs Claude Code 2.1.287 or later. Update it, then try again.");
    View_Connected(a->view, why, exit != 0, app_now(a));
    a->next_start = 0;
    a->dirty = b_true;
}

/* The user's click, and nothing else, changes their settings, on the machine that the card names. It takes seconds: how it ended
 * comes with the news. A script is not the user: it is only shown how it would go */
internal void connect_begin(App *a) {
    if (a->connecting)
        return;
    if (!Way_Setup(a->sides[side_main(a)].way, Str8Lit("claude"), a->scripted)) {
        connect_said(a, 127, b_false);
        return;
    }
    a->connecting = Connecting_Runs;
    for (u64 end = OS_NowMs() + 3 * SCRIPT_WAITS_MS; a->scripted && a->connecting && OS_NowMs() < end; OS_SleepMs(5))
        agents_step(a);
}

internal void setup_came(App *a, i32 exit) {
    if (!a->connecting)
        return;
    if (a->scripted) {
        connect_said(a, exit, b_true);
        return;
    }
    a->connecting = Connecting_Looks; /* is it so now? */
    a->connect_exit = exit;
    Way_AskHere(a->sides[side_main(a)].way);
}

internal void here_came(App *a, WayHere const *h) {
    char const *claude[] = { "none", "not", "yes", "stale" }, *runs[] = { "none", "unknown", "runs", "connected" };
    String8 root = Proj_Root(a->proj);
    b32 here = !side_main(a);
    AgentHere now = { .copilot = h->copilot, .folder = a->sides[side_main(a)].files || Proj_Folders(a->proj).size };
    now.history = here && Proj_FilesHere(a->proj) && under_git(root);
    for (u32 i = 0; i < ArrayCount(claude); i++)
        if (Str8Match(h->setup, Str8C(claude[i])))
            now.claude = (ClaudeThere)i;
    for (u32 i = 0; i < ArrayCount(runs); i++)
        if (Str8Match(h->runs, Str8C(runs[i])))
            now.runs = (AgentThere)i;
    now.state_dir = h->state_dir;
    now.claude_dir = h->claude_dir;
    View_SetAgentWord(a->view, h->word);
    if (View_SetAgentHere(a->view, now, app_now(a)))
        a->dirty = b_true;
    if (a->connecting == Connecting_Looks)
        connect_said(a, a->connect_exit, now.claude == Claude_SetUp);
}

/* (a window that a script drives is told by it, `agent-here`: what runs on this machine is none of the test's) */
internal void start_look(App *a) {
    AgentWay *way = a->sides[side_main(a)].way;
    ArenaTemp t = ScratchGet(0, 0);
    ViewMachine at = { .state = Way_State(way),
                       .never = !Way_Version(way).size,
                       .why = View_Said(t.arena, Way_Why(way)) };
    if (side_main(a)) {
        at.name = View_Said(t.arena, Way_Machine(way));
        at.host = Way_Host(way);
    }
    if (View_SetMachine(a->view, &at))
        a->dirty = b_true;
    ScratchRelease(t);
    if (a->scripted || !(View_StartAsks(a->view) || View_ChatChooses(a->view)) || OS_NowMs() < a->next_start)
        return;
    a->next_start = OS_NowMs() + 1000;
    Way_AskHere(way);
}

/* ---- the news, one after the other ---- */

internal void side_came(App *a, u32 k) {
    AgentSide *s = &a->sides[k];
    ArenaTemp t = ScratchGet(0, 0);
    u64 is = k ? Str8Hash(Str8Cat3(t.arena, Way_Id(s->way), Str8Lit("\n"), Way_Machine(s->way))) | 1 : 0;
    ScratchRelease(t);
    if (s->salt && s->salt != is)
        readers_end(a); /* the same name leads to another machine now: a yes was not for that one */
    s->salt = is;
    a->next_start = 0;
    if (a->connecting == Connecting_Runs && k == side_main(a)) { /* the line went away meanwhile: how did it end? */
        a->connecting = Connecting_Looks;
        a->connect_exit = 0;
        Way_AskHere(s->way);
    }
}

internal void news_take(App *a, u32 k, AgentNews *n) {
    switch (n->kind) {
    case News_On:
        side_came(a, k);
        /* fall through */
    case News_Off:
        a->next_sessions = 0;
        a->dirty = b_true;
        break;
    case News_Cut:
        View_Message(a->view, Str8Lit("say"), Str8Lit("lopan"), Str8(0, 0), 0, Str8(0, 0),
                     TR("Some of what was said before this is missing: it was too much to keep"), app_now(a));
        a->dirty = b_true;
        break;
    case News_Msg:
        message_came(a, k, n->msg);
        break;
    case News_Sessions:
        sessions_came(a, k, n);
        break;
    case News_Waiting:
        waiting_came(a, k, n);
        break;
    case News_Refused:
        pass_drop(a, n->msg.number);
        View_NotWritten(a->view, n->msg.number);
        a->dirty = b_true;
        break;
    case News_Setup:
        setup_came(a, n->exit);
        break;
    case News_Here:
        if (k == side_main(a))
            here_came(a, &n->here);
        break;
    case News_Gone:
        reader_ended(a, k, n->text);
        break;
    case News_Ask:
        ask_came(a, k, n);
        break;
    }
}

/* between frames: what has come, and what is due */
internal void agents_step(App *a) {
    if (!a->sides[0].way)
        return;
    held_show(a);
    for (u32 k = 0; k < 2; k++) {
        AgentSide *s = &a->sides[k];
        if (!s->way)
            continue;
        ArenaClear(a->news_arena);
        for (AgentNews *n = Way_Step(s->way, a->news_arena); n; n = n->next)
            news_take(a, k, n);
    }
    if (a->sides[1].way && Way_State(a->sides[1].way) == Way_On && Way_State(a->sides[0].way) == Way_On &&
        Way_Same(a->sides[0].way, a->sides[1].way))
        sides_join(a);
    b32 older = View_ChatChooses(a->view) && !a->scripted;
    b32 asked = b_false;
    for (u32 k = 0; k < 2; k++)
        if (a->sides[k].way) {
            Way_Older_Too(a->sides[k].way, older || a->older_too);
            asked |= Way_Desk(a->sides[k].way).size != 0;
        }
    View_SetAsked(a->view, asked);
    readers_look(a);
    sessions_show(a, b_false);
    start_look(a);
}

/* a script waits for all that there is by now */
internal void agents_sync(App *a) {
    if (!a->sides[0].way)
        return;
    for (u32 k = 0; k < 2; k++)
        if (a->sides[k].way)
            Way_Look(a->sides[k].way);
    for (u64 end = OS_NowMs() + SCRIPT_WAITS_MS; OS_NowMs() < end;) {
        agents_step(a);
        b32 all = b_true;
        i32 fd = -1;
        for (u32 k = 0; k < 2; k++)
            if (a->sides[k].way && !Way_Looked(a->sides[k].way)) {
                all = b_false;
                fd = Way_Fd(a->sides[k].way);
            }
        if (all)
            break;
        if (fd >= 0)
            OS_ReadWithin(fd, 5);
        else
            OS_SleepMs(5);
    }
    sessions_show(a, b_true);
}

/* ---- woken by what comes ---- */

#ifndef _WIN32
/* waits for one line at a time, and reads nothing of it */
internal int SDLCALL wake_work(void *data) {
    AgentWake *w = data;
    for (;;) {
        SDL_WaitSemaphore(w->go);
        i32 fd = SDL_GetAtomicInt(&w->fd);
        while (SDL_GetAtomicInt(&w->fd) == fd && !OS_ReadWithin(fd, 1000)) {
        }
        SDL_SetAtomicInt(&w->waits, 0);
        SDL_Event wake = { .type = SDL_EVENT_USER };
        SDL_PushEvent(&wake);
    }
    return 0;
}
#endif

/* before the window sleeps: it is woken when something comes from an agent. How long it may sleep at most, in ms */
internal i64 agents_wake(App *a) {
    i64 most = 1000;
#ifndef _WIN32
    for (u32 k = 0; k < 2; k++) {
        AgentWake *w = &a->wakes[k];
        i32 fd = a->sides[k].way ? Way_Fd(a->sides[k].way) : -1;
        SDL_SetAtomicInt(&w->fd, fd);
        if (fd < 0 || SDL_GetAtomicInt(&w->waits))
            continue;
        if (!w->go) {
            w->go = SDL_CreateSemaphore(0);
            SDL_Thread *thread = w->go ? SDL_CreateThread(wake_work, "agents", w) : 0;
            if (thread)
                SDL_DetachThread(thread);
            w->works = thread != 0;
        }
        if (!w->works) {
            most = 100;
            continue;
        }
        SDL_SetAtomicInt(&w->waits, 1);
        SDL_SignalSemaphore(w->go);
    }
#else
    /* (a pipe that one thread waits for can't be read by another there) */
    if (a->sides[0].way)
        most = 100;
#endif
    if (a->sides[0].way)
        most = Min(most, Max(0, (i64)a->next_sessions - (i64)OS_NowMs()));
    return most;
}

/* ---- the user's words ---- */

internal void session_write(App *a, ViewCmd *c) {
    char const *kinds[] = { "write", "now", "drop" };
    u32 kind = Min(c->line, 2u), k = side_of(c->path);
    AgentSide *s = &a->sides[k];
    String8 box = Str8Skip(c->path, k), pass = Str8(0, 0);
    ArenaTemp t = ScratchGet(0, 0);
    for (u32 i = 0; i < s->count && c->may_read && kind != 2; i++)
        if (Str8Match(s->all[i].id, box) && Way_Desk(s->way).size)
            pass = pass_make(a, c->number, side_session(a, t.arena, k, s->all[i].session));
    if (!s->way || !Way_Write(s->way, box, c->number, kinds[kind], c->key, c->text, pass)) {
        pass_drop(a, c->number);
        View_NotWritten(a->view, c->number);
    }
    ScratchRelease(t);
}
