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
internal u32 side_main(MapTab *tab) {
    return tab->sides[1].way ? 1 : 0;
}

internal u32 side_of(String8 box) {
    return box.size && box.str[0] == THERE;
}

internal String8 side_box(Arena *arena, u32 side, String8 box) {
    return side ? Str8F(arena, "%c%.*s", THERE, Str8Expand(box)) : box;
}

/* (its first letters stay: they are what is shown of it) */
internal String8 side_session(MapTab *tab, Arena *arena, u32 side, String8 session) {
    u64 salt = tab->sides[side].salt;
    return salt && session.size
               ? Str8F(arena, "%.*s" VIEW_SESSION_ON "%llx", Str8Expand(session), (unsigned long long)salt)
               : session;
}

/* ---- the map it is open for ---- */

internal void side_open(MapTab *tab, u32 k, WayMap map) {
    AgentSide *s = &tab->sides[k];
    s->files = map.files;
    /* (a window that a script drives has no desk, unless it says so: nobody could say yes there but the script) */
    map.desk = map.files || (tab->app->scripted && !tab->desk_wanted) ? Str8(0, 0) : Str8Lit("new");
    if (Way_Open(s->way, &map))
        return; /* the same again: its sessions stand there until it says more */
    if (s->arena)
        ArenaClear(s->arena);
    s->all = 0;
    s->count = s->left_out = 0;
}

internal void side_close(MapTab *tab, u32 k) {
    AgentSide *s = &tab->sides[k];
    Way_Close(s->way, tab->app->scripted ||
                          tab->app->quit); /* (at the end nobody else could end one that hangs on a dead line) */
    if (s->arena)
        ArenaRelease(s->arena);
    *s = (AgentSide){ 0 };
}

/* what was allowed for the last map is not for the next */
internal void agents_forget(MapTab *tab) {
    readers_end(tab);
    if (tab->news_held)
        ArenaClear(tab->news_held);
    tab->held = tab->held_last = 0;
    tab->connecting = Connecting_No;
    tab->next_sessions = tab->next_start = 0;
}

internal void agents_open(MapTab *tab) {
    /* (in a page what is reserved is gone: more is taken only when there is something to put there) */
    if (!tab->app->news_arena)
        tab->app->news_arena = ArenaAlloc(GB(1));
    agents_forget(tab);
    ArenaTemp t = ScratchGet(0, 0);
    WayMap there = { 0 }, here = { .key = Proj_Root(tab->proj),
                                   .folders = Proj_Folders(tab->proj),
                                   .files = Proj_FilesHere(tab->proj) };
    b32 is_there = Proj_There(tab->proj, t.arena, &there.key, &there.folders, &there.files);
    String8 host = Proj_RemoteHost(tab->proj);
    if (tab->sides[1].way && !(is_there && Str8Match(Way_Host(tab->sides[1].way), host)))
        side_close(tab, 1);
    if (!tab->sides[0].way)
        tab->sides[0].way = Way_Make(Str8(0, 0));
    if (is_there && !tab->sides[1].way)
        tab->sides[1].way = Way_Make(host);
    side_open(tab, 0, here);
    if (is_there)
        side_open(tab, 1, there);
    ScratchRelease(t);
}

/* no map any more: what is written goes, and nothing is heard */
internal void agents_close(MapTab *tab) {
    if (!tab->app->news_arena)
        return;
    agents_forget(tab);
    for (u32 k = 0; k < 2; k++)
        side_close(tab, k);
}

/* The name in the settings leads to this very computer: one way is enough, and it is the one that knows the map by its own
 * folder, as the agents do */
internal void sides_join(MapTab *tab) {
    ArenaTemp t = ScratchGet(0, 0);
    WayMap map = { 0 };
    Proj_There(tab->proj, t.arena, &map.key, &map.folders, &map.files);
    side_close(tab, 1);
    readers_end(tab);
    side_open(tab, 0, map);
    Way_Look(tab->sides[0].way); /* (a script waits for that) */
    ScratchRelease(t);
}

/* F5: a line that is gone is tried again now, by the settings as the file has them */
internal void agents_again(MapTab *tab) {
    for (u32 k = 0; k < 2; k++)
        if (tab->sides[k].way && Way_State(tab->sides[k].way) != Way_On) {
            Settings_Load();
            Way_Again(tab->sides[k].way);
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
internal b32 agent_shows(MapTab *tab, InboxMsg const *m) {
    String8 allow = Settings_Get("agents"); /* move (the default), follow, show */
    b32 may = !job_modal(tab) && !Str8Match(allow, Str8Lit("show")) &&
              (!Str8Match(allow, Str8Lit("follow")) || View_Following(tab->view));
    b32 moved = may && View_Show(tab->view, m->place, m->from, m->session, app_now(tab->app));
    ArenaTemp t = ScratchGet(0, 0);
    if (m->text.size || !moved)
        View_Message(tab->view, Str8Lit("say"), m->from, m->session, m->number, m->place,
                     m->text.size ? m->text : wants_to_show(t.arena, m->place), app_now(tab->app));
    ScratchRelease(t);
    return moved;
}

/* Does another map of this window hear the same? Then what is said stands in the log once, by the one in front, else the first of
 * them */
internal b32 heard_twice(MapTab *tab, u32 k) {
    App *a = tab->app;
    b32 before = b_true; /* those that stand before this one */
    for (u32 i = 0; i < a->tab_count; i++) {
        if (a->tabs[i] == tab)
            before = b_false;
        b32 goes_first = a->tabs[i] == a->tab || (before && a->tab != tab);
        for (u32 j = 0; j < 2 && goes_first && a->tabs[i] != tab; j++) {
            AgentWay *mine = tab->sides[k].way, *way = a->tabs[i]->sides[j].way;
            if (way && mine && Way_State(way) == Way_On && Way_Same(way, mine) &&
                Str8Match(Way_Key(way), Way_Key(mine)))
                return b_true;
        }
    }
    return b_false;
}

internal void message_show(MapTab *tab, InboxMsg const *m) {
    if (Str8Match(m->kind, Str8Lit("focus")))
        agent_shows(tab, m);
    else
        View_Message(tab->view, m->kind, m->from, m->session, m->number, m->place, m->text, app_now(tab->app));
    tab->app->dirty = b_true;
}

/* paused, the window shows what is said when that ends, all at once */
internal void message_came(MapTab *tab, u32 side, InboxMsg m) {
    m.session = side_session(tab, tab->app->news_arena, side, m.session);
    pass_said(tab, &m);
    if (heard_twice(tab, side))
        return;
    if (!View_Paused(tab->view)) {
        message_show(tab, &m);
        return;
    }
    if (!tab->news_held)
        tab->news_held = ArenaAlloc(MB(64));
    Arena *arena = tab->news_held;
    HeldMsg *h = PushStruct(arena, HeldMsg);
    h->msg = (InboxMsg){ .kind = Str8Copy(arena, m.kind),
                         .time = m.time,
                         .from = Str8Copy(arena, m.from),
                         .session = Str8Copy(arena, m.session),
                         .number = m.number,
                         .place = Str8Copy(arena, m.place),
                         .text = Str8Copy(arena, m.text) };
    if (tab->held_last)
        tab->held_last->next = h;
    else
        tab->held = h;
    tab->held_last = h;
}

internal void held_show(MapTab *tab) {
    if (!tab->held || View_Paused(tab->view))
        return;
    for (HeldMsg *h = tab->held; h; h = h->next)
        message_show(tab, &h->msg);
    tab->held = tab->held_last = 0;
    ArenaClear(tab->news_held);
}

/* ---- the sessions ---- */

internal void sessions_came(MapTab *tab, u32 k, AgentNews const *n) {
    AgentSide *s = &tab->sides[k];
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
    tab->next_sessions = 0;
}

internal void waiting_came(MapTab *tab, u32 k, AgentNews const *n) {
    for (u32 i = 0; i < n->count; i++)
        n->waits[i].session = side_box(tab->app->news_arena, k, n->waits[i].session);
    if (View_SetWaiting(tab->view, k ? Str8Lit("+") : Str8(0, 0), n->waits, n->count, app_now(tab->app)))
        tab->app->dirty = b_true;
}

/* a session's folder as it is shown: from the home folder on, and nothing in it that could turn or hide what stands beside it */
internal String8 folder_said(Arena *arena, String8 folder) {
    String8 home = OS_Env("HOME");
    if (home.size > 1 && Str8HasPrefix(folder, home) && (folder.size == home.size || folder.str[home.size] == '/'))
        folder = Str8Cat2(arena, Str8Lit("~"), Str8Skip(folder, home.size));
    return View_Said(arena, folder);
}

/* one of them, as it is to stand in the list */
internal AgentSession session_said(MapTab *tab, Arena *arena, u32 k, AgentSession s) {
    AgentSide *side = &tab->sides[k];
    s.id = side_box(arena, k, s.id);
    s.session = side_session(tab, arena, k, s.session);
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

/* is it one of another map's machine? */
internal b32 session_elsewhere(MapTab *tab, String8 box) {
    App *a = tab->app;
    for (u32 i = 0; i < a->tab_count && box.size; i++)
        for (u32 k = 0; k < 2 && a->tabs[i] != tab; k++)
            for (u32 n = 0; n < a->tabs[i]->sides[k].count; n++)
                if (side_of(box) == k && Str8Match(a->tabs[i]->sides[k].all[n].id, Str8Skip(box, k)))
                    return b_true;
    return b_false;
}

/* the list is the one of the map in front */
internal void sessions_show(MapTab *tab, b32 look) {
    if (tab->app->tab != tab)
        return;
    if (!look && OS_NowMs() < tab->next_sessions)
        return;
    tab->next_sessions = OS_NowMs() + SESSIONS_LOOK_MS;
    ArenaTemp t = ScratchGet(0, 0);
    AgentSession *all = PushArray(t.arena, AgentSession, SESSIONS_MOST);
    u32 n = 0, left_out = 0;
    for (u32 rank = 0; rank < 5; rank++)
        for (u32 k = 0; k < 2; k++)
            for (u32 i = 0; i < tab->sides[k].count; i++) {
                AgentSession const *s = &tab->sides[k].all[i];
                if (session_rank(s) != rank)
                    continue;
                if (n < SESSIONS_MOST)
                    all[n++] = session_said(tab, t.arena, k, *s);
                else
                    left_out++;
            }
    left_out += tab->sides[0].left_out + tab->sides[1].left_out;
    /* two windows on one project hear the same inbox: what each writes has a number of its own. (Where this is in memory
     * differs from one window to the next, also where two are opened at the same moment) */
    if (!tab->app->window_number)
        tab->app->window_number = Str8Hash(Str8F(t.arena, "%p %llu %llu", (void *)tab->app,
                                                 (unsigned long long)OS_UnixTime(), (unsigned long long)OS_NowMs())) %
                                  CHAT_WINDOW_DIGITS;
    u64 ms = (OS_UnixTime() * 1000 + OS_NowMs() % 1000) % 10000000000ull;
    String8 to = View_ChatTo(tab->view);
    b32 here = b_false;
    for (u32 i = 0; i < n && !here; i++)
        here = Str8Match(all[i].id, to);
    View_SetElsewhere(tab->view, !here && session_elsewhere(tab, to));
    if (View_SetSessions(tab->view, all, n, left_out, OS_UnixTime(), ms * CHAT_WINDOW_DIGITS + tab->app->window_number))
        tab->app->dirty = b_true;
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

internal void connect_said(MapTab *tab, i32 exit, b32 set_up) {
    tab->connecting = Connecting_No;
    View_SetOtherServer(tab->view, exit == SETUP_OTHER_SERVER);
    if (exit == SETUP_OTHER_SERVER)
        exit = 0;
    String8 why = exit == SETUP_NO_CLAUDE ? TR("`claude` was not found. Run this in the terminal you start it from:")
                  : exit                  ? TR("That didn't work. In a terminal, this says why:")
                  : set_up                ? Str8(0, 0)
                                          : TR("This needs Claude Code 2.1.287 or later. Update it, then try again.");
    View_Connected(tab->view, why, exit != 0, app_now(tab->app));
    tab->next_start = 0;
    tab->app->dirty = b_true;
}

/* The user's click, and nothing else, changes their settings, on the machine that the card names. It takes seconds: how it ended
 * comes with the news. A script is not the user: it is only shown how it would go */
internal void connect_begin(MapTab *tab) {
    if (tab->connecting)
        return;
    if (!Way_Setup(tab->sides[side_main(tab)].way, Str8Lit("claude"), tab->app->scripted)) {
        connect_said(tab, 127, b_false);
        return;
    }
    tab->connecting = Connecting_Runs;
    for (u64 end = OS_NowMs() + 3 * SCRIPT_WAITS_MS; tab->app->scripted && tab->connecting && OS_NowMs() < end;
         OS_SleepMs(5))
        agents_step(tab);
}

internal void setup_came(MapTab *tab, i32 exit) {
    if (!tab->connecting)
        return;
    if (tab->app->scripted) {
        connect_said(tab, exit, b_true);
        return;
    }
    tab->connecting = Connecting_Looks; /* is it so now? */
    tab->connect_exit = exit;
    Way_AskHere(tab->sides[side_main(tab)].way);
}

internal void here_came(MapTab *tab, WayHere const *h) {
    char const *claude[] = { "none", "not", "yes", "stale" }, *runs[] = { "none", "unknown", "runs", "connected" };
    String8 root = Proj_Root(tab->proj);
    b32 here = !side_main(tab);
    AgentHere now = { .copilot = h->copilot,
                      .folder = tab->sides[side_main(tab)].files || Proj_Folders(tab->proj).size };
    now.history = here && Proj_FilesHere(tab->proj) && under_git(root);
    for (u32 i = 0; i < ArrayCount(claude); i++)
        if (Str8Match(h->setup, Str8C(claude[i])))
            now.claude = (ClaudeThere)i;
    for (u32 i = 0; i < ArrayCount(runs); i++)
        if (Str8Match(h->runs, Str8C(runs[i])))
            now.runs = (AgentThere)i;
    now.state_dir = h->state_dir;
    now.claude_dir = h->claude_dir;
    if (tab->app->tab == tab)
        View_SetAgentWord(tab->view, h->word);
    if (tab->app->tab == tab && View_SetAgentHere(tab->view, now, app_now(tab->app)))
        tab->app->dirty = b_true;
    if (tab->connecting == Connecting_Looks)
        connect_said(tab, tab->connect_exit, now.claude == Claude_SetUp);
}

/* (a window that a script drives is told by it, `agent-here`: what runs on this machine is none of the test's) */
internal void start_look(MapTab *tab) {
    if (tab->app->tab != tab)
        return;
    AgentWay *way = tab->sides[side_main(tab)].way;
    ArenaTemp t = ScratchGet(0, 0);
    ViewMachine at = { .state = Way_State(way),
                       .never = !Way_Version(way).size,
                       .why = View_Said(t.arena, Way_Why(way)) };
    if (side_main(tab)) {
        at.name = View_Said(t.arena, Way_Machine(way));
        at.host = Way_Host(way);
    }
    if (View_SetMachine(tab->view, &at))
        tab->app->dirty = b_true;
    ScratchRelease(t);
    if (tab->app->scripted || !(View_StartAsks(tab->view) || View_ChatChooses(tab->view)) ||
        OS_NowMs() < tab->next_start)
        return;
    tab->next_start = OS_NowMs() + 1000;
    Way_AskHere(way);
}

/* ---- the news, one after the other ---- */

internal void side_came(MapTab *tab, u32 k) {
    AgentSide *s = &tab->sides[k];
    ArenaTemp t = ScratchGet(0, 0);
    u64 is = k ? Str8Hash(Str8Cat3(t.arena, Way_Id(s->way), Str8Lit("\n"), Way_Machine(s->way))) | 1 : 0;
    ScratchRelease(t);
    if (s->salt && s->salt != is)
        readers_end(tab); /* the same name leads to another machine now: a yes was not for that one */
    s->salt = is;
    tab->next_start = 0;
    if (tab->connecting == Connecting_Runs && k == side_main(tab)) { /* the line went away meanwhile: how did it end? */
        tab->connecting = Connecting_Looks;
        tab->connect_exit = 0;
        Way_AskHere(s->way);
    }
}

internal void news_take(MapTab *tab, u32 k, AgentNews *n) {
    switch (n->kind) {
    case News_On:
        side_came(tab, k);
        /* fall through */
    case News_Off:
        tab->next_sessions = 0;
        tab->app->dirty = b_true;
        break;
    case News_Cut:
        View_Message(tab->view, Str8Lit("say"), Str8Lit("lopan"), Str8(0, 0), 0, Str8(0, 0),
                     TR("Some of what was said before this is missing: it was too much to keep"), app_now(tab->app));
        tab->app->dirty = b_true;
        break;
    case News_Msg:
        message_came(tab, k, n->msg);
        break;
    case News_Sessions:
        sessions_came(tab, k, n);
        break;
    case News_Waiting:
        waiting_came(tab, k, n);
        break;
    case News_Refused:
        pass_drop(tab, n->msg.number);
        View_NotWritten(tab->view, n->msg.number);
        tab->app->dirty = b_true;
        break;
    case News_Setup:
        setup_came(tab, n->exit);
        break;
    case News_Here:
        if (k == side_main(tab))
            here_came(tab, &n->here);
        break;
    case News_Gone:
        reader_ended(tab, k, n->text);
        break;
    case News_Ask:
        ask_came(tab, k, n);
        break;
    }
}

/* can agents ask for it? */
internal b32 agents_ask(MapTab *tab) {
    b32 asked = b_false;
    for (u32 k = 0; k < 2; k++)
        asked |= tab->sides[k].way && Way_Desk(tab->sides[k].way).size;
    return asked;
}

/* It came in front: the chat's list of sessions, the card and what a message lets its session read are about it from now on, and not
 * from the next look on */
internal void agents_front(MapTab *tab) {
    tab->next_sessions = tab->next_start = 0;
    View_SetAsked(tab->view, agents_ask(tab));
    sessions_show(tab, b_true);
}

/* between frames: what has come, and what is due */
internal void agents_step(MapTab *tab) {
    if (!tab->sides[0].way)
        return;
    held_show(tab);
    for (u32 k = 0; k < 2; k++) {
        AgentSide *s = &tab->sides[k];
        if (!s->way)
            continue;
        ArenaClear(tab->app->news_arena);
        for (AgentNews *n = Way_Step(s->way, tab->app->news_arena); n; n = n->next)
            news_take(tab, k, n);
    }
    if (tab->sides[1].way && Way_State(tab->sides[1].way) == Way_On && Way_State(tab->sides[0].way) == Way_On &&
        Way_Same(tab->sides[0].way, tab->sides[1].way))
        sides_join(tab);
    b32 older = tab->app->tab == tab && View_ChatChooses(tab->view) && !tab->app->scripted;
    for (u32 k = 0; k < 2; k++)
        if (tab->sides[k].way) {
            Way_Older_Too(tab->sides[k].way, older || tab->app->older_too);
        }
    if (tab->app->tab == tab)
        View_SetAsked(tab->view, agents_ask(tab));
    readers_look(tab);
    sessions_show(tab, b_false);
    start_look(tab);
}

/* a script waits for all that there is by now */
internal void agents_sync(MapTab *tab) {
    if (!tab->sides[0].way)
        return;
    for (u32 k = 0; k < 2; k++)
        if (tab->sides[k].way)
            Way_Look(tab->sides[k].way);
    for (u64 end = OS_NowMs() + SCRIPT_WAITS_MS; OS_NowMs() < end;) {
        agents_step(tab);
        b32 all = b_true;
        i32 fd = -1;
        for (u32 k = 0; k < 2; k++)
            if (tab->sides[k].way && !Way_Looked(tab->sides[k].way)) {
                all = b_false;
                fd = Way_Fd(tab->sides[k].way);
            }
        if (all)
            break;
        if (fd >= 0)
            OS_ReadWithin(fd, 5);
        else
            OS_SleepMs(5);
    }
    sessions_show(tab, b_true);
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
internal i64 agents_wake(MapTab *tab) {
    i64 most = 1000;
#ifndef _WIN32
    for (u32 k = 0; k < 2; k++) {
        AgentWake *w = &tab->wakes[k];
        i32 fd = tab->sides[k].way ? Way_Fd(tab->sides[k].way) : -1;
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
    if (tab->sides[0].way)
        most = 100;
#endif
    if (tab->sides[0].way && tab->app->tab == tab) /* (the list is of the map in front: sessions_show) */
        most = Min(most, Max(0, (i64)tab->next_sessions - (i64)OS_NowMs()));
    return most;
}

/* ---- the user's words ---- */

internal void session_write(MapTab *tab, ViewCmd const *c) {
    char const *kinds[] = { "write", "now", "drop" };
    u32 kind = Min(c->line, 2u), k = side_of(c->path);
    AgentSide *s = &tab->sides[k];
    String8 box = Str8Skip(c->path, k), pass = Str8(0, 0);
    ArenaTemp t = ScratchGet(0, 0);
    for (u32 i = 0; i < s->count && c->may_read && kind != 2; i++)
        if (Str8Match(s->all[i].id, box) && Way_Desk(s->way).size)
            pass = pass_make(tab, c->number, side_session(tab, t.arena, k, s->all[i].session));
    if (!s->way || !Way_Write(s->way, box, c->number, kinds[kind], c->key, c->text, pass)) {
        pass_drop(tab, c->number);
        View_NotWritten(tab->view, c->number);
    }
    ScratchRelease(t);
}
