/*
 * The first minute with an agent: one runs in the map's folder, and lopan is not connected with it. A card says so and offers
 * to do it, says when it has to be started again, and, asked for, how to begin with none. Once the session can be written
 * to the card goes, and the chat has the session and what one could ask it.
 *
 * It never comes by itself: only while changes are followed (f), if an agent runs here; or for i, which is to write to one.
 * Its x puts it away for good, but for i.
 *
 * It is about one machine: this computer, or the one the project is on, which it then names. Is there no line to the lopan-agent
 * there, asked for it says why, and what to do.
 *
 * What there is of agents the app looks up (View_SetAgentHere), and only while the card could be shown (View_StartAsks); it
 * runs lopan-agent, too (VCmd_Connect).
 *
 * Part of view.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

#define START_WAIT 15.0 /* an agent that was open before comes in by itself within that, or not at all */

void View_SetAgentWord(View *v, String8 word) {
    v->talk->start.word_len = word.size <= sizeof(v->talk->start.word) ? (u32)word.size : 0;
    MemCopy(v->talk->start.word, word.str, v->talk->start.word_len);
}

/* a text that names a command of lopan-agent, with what calls it here */
internal String8 with_agent_word(View *v, Arena *arena, String8 text) {
    String8 name = Str8Lit("lopan-agent");
    usize at = Str8FindSubstr(text, name);
    if (!v->talk->start.word_len || at == STR8_NOT_FOUND)
        return text;
    return Str8F(arena, "%.*s%.*s%.*s", Str8Expand(Str8Prefix(text, at)),
                 Str8Expand(Str8(v->talk->start.word, v->talk->start.word_len)),
                 Str8Expand(Str8Skip(text, at + name.size)));
}

/* a command that is shown, and copied by a click */
internal String8 start_command_text(View *v, Arena *arena, u32 which) {
    String8 host = Str8(v->talk->start.host, v->talk->start.host_len);
    if (which == StartDo_AgentLine)
        return Str8F(arena, "remote.%.*s.agent /path/to/lopan-agent", Str8Expand(host));
    if (which == StartDo_ShareLogin)
        return Str8F(arena, "Host %.*s\n    ControlMaster auto\n    ControlPath ~/.ssh/%%C\n    ControlPersist 1h\n",
                     Str8Expand(host));
    return with_agent_word(v, arena, Str8C(start_commands[Min(which, (u32)ArrayCount(start_commands) - 1)]));
}

/* the machine it is about; empty: this one */
internal String8 start_machine(View *v) {
    return Str8(v->talk->start.name, v->talk->start.name_len);
}

/* why there is no line to the lopan-agent of that machine */
internal String8 start_line_said(View *v, Arena *arena) {
    Start *s = &v->talk->start;
    String8 at = start_machine(v), more = Str8(0, 0);
    char const *said;
    if (!at.size && s->line == Way_None)
        return TR("lopan-agent is missing. It comes in lopan's folder: copy the whole folder, not lopan alone.");
    if (!at.size && (s->line == Way_Older || s->line == Way_Newer))
        return TR("The lopan-agent beside lopan is of another version. Copy the whole folder of lopan.");
    if (!at.size)
        return TR("The program that speaks with the agents has ended. F5 starts it again.");
    switch (s->line) {
    case Way_None:
        said = TRF("There is no lopan-agent on %.*s. Copy the whole folder of lopan there.");
        more = TR("If it is there already, add this line to lopan's settings here, with its path. Then press F5.");
        break;
    case Way_Older:
        said = TRF("lopan-agent on %.*s is older than this lopan. Update lopan there, then press F5.");
        break;
    case Way_Newer:
        said = TRF("lopan-agent on %.*s is newer than this lopan. Update lopan on this computer.");
        break;
    case Way_Login:
        said = TRF("lopan asks for the password of %.*s only once, for the map.");
        more = TR("Add these lines to ~/.ssh/config here, so the agents can use the same login. Then press F5.");
        break;
    case Way_Off:
        said = TRF("lopan-agent is switched off for %.*s in your settings.");
        break;
    case Way_Starting:
        said = TRF("Connecting to the agents on %.*s\xe2\x80\xa6");
        break;
    default:
        if (s->never) {
            said = TRF("lopan could not connect to the agents on %.*s.");
            more = TR("F5 tries again.");
            if (s->line_why_len)
                more = Str8F(arena, "%.*s %.*s",
                             Str8Expand(Str8F(arena, TRF("The command that leads there said: \"%.*s\""),
                                              (int)s->line_why_len, (char *)s->line_why)),
                             Str8Expand(more));
            break;
        }
        said = TRF("The connection to the agents on %.*s is gone. They keep working.");
        more = TR("lopan tries again by itself; F5 tries now.");
    }
    String8 first = Str8F(arena, said, Str8Expand(at));
    return more.size ? Str8Cat3(arena, first, Str8Lit(" "), more) : first;
}

/* the command that helps then; NONE: there is none */
internal u32 start_line_helps(View *v) {
    if (!v->talk->start.name_len)
        return NONE;
    return v->talk->start.line == Way_None    ? StartDo_AgentLine
           : v->talk->start.line == Way_Login ? StartDo_ShareLogin
                                              : NONE;
}

/* the sessions of this map's folder; can: only those that can be written to. *at: the last of them */
internal u32 start_sessions(View *v, b32 can, u32 *at) {
    Chat *c = &v->talk->chat;
    u32 n = 0;
    for (u32 k = 0; k < c->count + (can ? 0 : c->pale_count); k++)
        if (c->all[k].belongs) {
            n++;
            *at = k;
        }
    return n;
}

/* what is to be said now */
internal StartCard start_card(View *v, f64 now) {
    Start *s = &v->talk->start;
    u32 at;
    b32 runs = s->here == Agent_Runs;
    if (!v->ix || chat_on(v) || start_sessions(v, b_true, &at))
        return Start_Nothing;
    if (s->no_line) /* (the map is as good without: nothing is said unasked) */
        return s->asked && (s->name_len || s->line != Way_Starting) ? Start_Line : Start_Nothing;
    if (s->here == Agent_Connected)
        return Start_Nothing;
    if (!s->asked && !(v->look.follow && !s->away && runs))
        return Start_Nothing;
    if (s->connect == Connect_Runs)
        return Start_Connecting;
    if (s->connect == Connect_Failed)
        return Start_Failed;
    if (s->connect == Connect_Done || (s->claude == Claude_SetUp && runs)) {
        if (now - s->since >= START_WAIT)
            return Start_Again;
        /* (one that has just been started comes in at once: nothing is said of it unasked) */
        return s->connect == Connect_Done || s->asked ? Start_Waiting : Start_Nothing;
    }
    b32 can_connect = s->claude == Claude_NotSetUp || s->claude == Claude_Stale;
    return can_connect && s->here != Agent_None ? Start_Connect : Start_NoAgent;
}

/* seconds until it says something else by itself; < 0: it doesn't */
internal f64 start_next(View *v, f64 now) {
    f64 left = START_WAIT - (now - v->talk->start.since);
    return left > 0 && (v->look.follow || v->talk->start.asked) ? left : -1;
}

/* could the card be shown, if an agent ran here? */
b32 View_StartAsks(View *v) {
    return v->ix && !chat_on(v) && !v->look.panels_hidden &&
           (v->talk->start.asked || (v->look.follow && !v->talk->start.away));
}

void View_SetStartAway(View *v, b32 away) {
    v->talk->start.away = away;
}

/* true: a frame is due */
b32 View_SetAgentHere(View *v, AgentHere here, f64 now) {
    Start *s = &v->talk->start;
    b32 other = here.claude != s->claude || here.runs != s->here || here.copilot != s->copilot ||
                here.folder != s->folder || here.history != s->history;
    s->state_dir_len = here.state_dir.size <= sizeof(s->state_dir) ? (u32)here.state_dir.size : 0;
    MemCopy(s->state_dir, here.state_dir.str, s->state_dir_len);
    s->claude_dir_len = here.claude_dir.size <= sizeof(s->claude_dir) ? (u32)here.claude_dir.size : 0;
    MemCopy(s->claude_dir, here.claude_dir.str, s->claude_dir_len);
    if (here.claude != s->claude || here.runs != s->here)
        s->since = now;
    s->claude = here.claude;
    s->here = here.runs;
    s->copilot = here.copilot;
    s->folder = here.folder;
    s->history = here.history;
    return other;
}

b32 View_SetMachine(View *v, ViewMachine const *at) {
    Start *s = &v->talk->start;
    b32 no_line = at->state != Way_On;
    if (s->no_line == no_line && s->line == at->state && s->never == at->never &&
        Str8Match(Str8(s->line_why, s->line_why_len), Str8Prefix(at->why, text_cut(at->why, sizeof(s->line_why)))) &&
        Str8Match(at->name, start_machine(v)) && Str8Match(at->host, Str8(s->host, s->host_len)))
        return b_false;
    s->no_line = no_line;
    s->line = at->state;
    s->never = at->never;
    s->line_why_len = (u32)text_cut(at->why, sizeof(s->line_why));
    MemCopy(s->line_why, at->why.str, s->line_why_len);
    s->name_len = (u32)text_cut(at->name, sizeof(s->name));
    MemCopy(s->name, at->name.str, s->name_len);
    s->host_len = at->host.size <= sizeof(s->host) ? (u32)at->host.size : 0;
    MemCopy(s->host, at->host.str, s->host_len);
    return b_true;
}

void View_SetOtherServer(View *v, b32 other) {
    v->talk->start.other_server = other;
}

/* lopan-agent setup has ended; why not: empty, and it is done. by_hand: the command stands under that, for a terminal */
void View_Connected(View *v, String8 why_not, b32 by_hand, f64 now) {
    Start *s = &v->talk->start;
    s->connect = why_not.size ? Connect_Failed : Connect_Done;
    s->since = now;
    s->by_hand = by_hand;
    s->why_len = (u32)text_cut(why_not, sizeof(s->why));
    MemCopy(s->why, why_not.str, s->why_len);
    if (!chat_on(v))
        return;
    /* its session was quicker, and is chosen already: no card any more */
    s->connect = Connect_No;
    s->said = !why_not.size && !log_count(v);
    if (why_not.size)
        View_ToastBad(v, why_not, now);
}

/* The only session that works in this map's folder is the one to write to, without being chosen; but not once the user has
 * chosen, nor in place of one with words on their way */
internal void start_choose(View *v) {
    Start *s = &v->talk->start;
    Chat *c = &v->talk->chat;
    u32 at = 0;
    b32 free = !chat_on(v) || (c->ended && !c->wait_count && !c->text_len);
    if (!free || s->chose || c->menu || !(v->look.follow || s->asked))
        return;
    if (start_sessions(v, b_false, &at) != 1 || at >= c->count)
        return;
    s->said = s->connect == Connect_Done;
    chat_attach(v, at);
    c->typing = s->asked; /* (who pressed i wants to write) */
    s->asked = b_false;
    s->connect = Connect_No;
}

/* i, and nobody to write to: true, the card has the word */
internal b32 start_ask(View *v) {
    if (v->talk->chat.count ||
        v->talk->start.card != Start_Nothing) { /* (i once more: the list, with those that can't be written to) */
        v->talk->start.asked = b_false;
        return b_false;
    }
    v->talk->start.asked = b_true;
    v->talk->start.since = v->now;
    return b_true;
}

internal void start_put_away(View *v) {
    Start *s = &v->talk->start;
    b32 unasked = !s->asked;
    s->asked = b_false;
    if (s->connect == Connect_Failed)
        s->connect = Connect_No;
    if (unasked || (v->look.follow && s->here == Agent_Runs)) {
        s->away = b_true;
        command(v, VCmd_Setting, Str8Lit("agent-card"), 1, Str8Lit("away"));
    }
}

/* ---- what one could ask ---- */

internal u32 start_ideas(View *v, String8 *ideas) {
    b32 code = v->talk->start.history || can_here(v, Source_Files);
    ideas[0] = code ? TR("Give me a tour of this project") : TR("Give me a tour of this map");
    ideas[1] = TR("What changed here last, and why?");
    return code && v->talk->start.history ? 2 : 1;
}

/* they stand in the empty chat, while nothing else is in the line */
internal b32 start_ideas_shown(View *v) {
    String8 ideas[2], line = Str8(v->talk->chat.text, v->talk->chat.text_len);
    u32 n = start_ideas(v, ideas);
    b32 one = !line.size;
    for (u32 k = 0; k < n; k++)
        one |= Str8Match(line, ideas[k]);
    return chat_writes(v) && one;
}

internal b32 start_click(View *v, Hot const *h) {
    Start *s = &v->talk->start;
    if (h->kind == Hot_StartIdea) {
        String8 ideas[2];
        if (h->arg >= start_ideas(v, ideas) || !start_ideas_shown(v))
            return b_true;
        chat_begin(v);
        v->talk->chat.text_len = 0;
        chat_text(v, ideas[h->arg], b_false);
        return b_true;
    }
    if (h->kind != Hot_Start)
        return b_false;
    switch (h->arg) {
    case StartDo_Away:
        start_put_away(v);
        break;
    case StartDo_Connect:
        s->connect = Connect_Runs;
        ask(v, VCmd_Connect);
        break;
    default: { /* a command, to be copied */
        ArenaTemp t = ScratchGet(0, 0);
        command(v, VCmd_Copy, Str8(0, 0), 0, start_command_text(v, t.arena, h->arg));
        ScratchRelease(t);
        View_Toast(v, TR("copied"), v->now);
    } break;
    }
    return b_true;
}

/* ---- drawn ---- */

/* from the top down: measured first, then drawn */
typedef struct {
    View *v;
    f32 x, w, y;
    b32 draws;
} StartFlow;

internal void start_words(StartFlow *f, f32 size, Color c, String8 text) {
    View *v = f->v;
    String8 lines[10];
    f32 fs = U(v, size), room = f->w - U(v, 24);
    u32 n = wrap_text(v, Font_Sans, fs, text, room, room, lines, ArrayCount(lines));
    for (u32 k = 0; k < n; k++, f->y += U(v, 17))
        if (f->draws)
            v->g->text(v->g->ctx, Font_Sans, fs, f->x + U(v, 12), f->y + U(v, 13), lines[k], c, 0);
    f->y += U(v, 7);
}

internal String8 str8_one_line(Arena *arena, String8 s) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    for (usize i = 0; i < s.size; i++) {
        b32 space = s.str[i] == '\n' || s.str[i] == ' ';
        if (!space)
            OutStr(&o, Str8(s.str + i, 1));
        else if (i + 1 < s.size && s.str[i + 1] != ' ' && s.str[i + 1] != '\n')
            OutStr(&o, Str8Lit(" "));
    }
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* a command, to be copied by a click */
internal void start_command(StartFlow *f, u32 which) {
    View *v = f->v;
    Gfx *g = v->g;
    f32 h = U(v, 28), x = f->x + U(v, 12), w = f->w - U(v, 24), fs = U(v, 12.5f), ss = U(v, 11.5f);
    if (f->draws) {
        String8 copy = TR("Copy"), cut;
        u8 buf[700];
        f32 cw = g->text_width(g->ctx, Font_Bold, ss, copy) + U(v, 20);
        g->rect(g->ctx, x, f->y, w, h, Fade(v->pal.dim, 0.13f));
        spot(v, x, f->y, w, h, Hot_Start, which, Spot_Pointer);
        ArenaTemp t = ScratchGet(0, 0);
        String8 said = start_command_text(v, t.arena, which);
        if (which == StartDo_ShareLogin) /* on one line, and copied as it is */
            said = str8_one_line(t.arena, said);
        f32 room = w - cw - U(v, 10);
        usize dir =
            which >= StartDo_AgentLine
                ? STR8_NOT_FOUND
                : Str8FindByteRev(said, said.str[0] == '/' || Str8FindByte(said, '\\') == STR8_NOT_FOUND ? '/' : '\\');
        if (dir != STR8_NOT_FOUND && g->text_width(g->ctx, Font_Mono, fs, said) > room) { /* (it is copied whole) */
            said = Str8Skip(said, dir);
            usize quote = Str8FindByte(said, '"');
            String8 name = quote == STR8_NOT_FOUND ? said : Str8Prefix(said, quote);
            said = Str8F(t.arena, "\xe2\x80\xa6%.*s%.*s", Str8Expand(name),
                         Str8Expand(Str8Skip(said, Min(said.size, name.size + 1))));
            if (quote == STR8_NOT_FOUND)
                said = Str8Cat2(t.arena, Str8Lit("\xe2\x80\xa6"), name);
        }
        text_fit(v, Font_Mono, fs, said, room, &cut, buf, sizeof(buf));
        g->text(g->ctx, Font_Mono, fs, x + U(v, 10), f->y + h * 0.66f, cut, v->pal.code, 0);
        ScratchRelease(t);
        g->text(g->ctx, Font_Bold, ss, x + w - cw + U(v, 10), f->y + h * 0.65f, copy, v->pal.link, 0);
    }
    f->y += h + U(v, 9);
}

internal void draw_command(View *v, u32 which, f32 x, f32 y, f32 w) {
    StartFlow f = { v, x, w, y, b_true };
    start_command(&f, which);
}

internal void start_button(StartFlow *f, String8 word) {
    View *v = f->v;
    Gfx *g = v->g;
    f32 h = U(v, 28), fs = U(v, 13), w = g->text_width(g->ctx, Font_Bold, fs, word) + U(v, 32), x = f->x + U(v, 12);
    if (f->draws) {
        Gfx_Round(g, x, f->y, w, h, U(v, CORNER), v->pal.turn);
        spot(v, x, f->y, w, h, Hot_Start, StartDo_Connect, Spot_No);
        if (mouse_in(v, x, f->y, w, h)) /* (its ground is the button's own) */
            Gfx_Round(g, x, f->y, w, h, U(v, CORNER), Fade(v->pal.ink, 0.18f));
        g->text(g->ctx, Font_Bold, fs, x + U(v, 16), f->y + h * 0.66f, word, v->pal.panel, 0);
    }
    f->y += h + U(v, 9);
}

/* what was changed, and what undoes it */
internal void start_said_changed(StartFlow *f) {
    Color dim = f->v->pal.dim;
    String8 at = start_machine(f->v);
    ArenaTemp t = ScratchGet(0, 0);
    start_words(f, 11.5f, dim,
                at.size ? Str8F(t.arena, TRF("Your Claude settings on %.*s were changed. There, this undoes it:"),
                                Str8Expand(at))
                        : TR("Changed: ~/.claude/settings.json and ~/.claude.json. This undoes it:"));
    ScratchRelease(t);
    start_command(f, StartDo_Remove);
    if (f->v->talk->start.other_server)
        start_words(f, 11.5f, dim,
                    TR("Another server called lopan was there, and was left: it may show nothing on the map."));
}

internal void start_flow(StartFlow *f, StartCard card) {
    View *v = f->v;
    Start *s = &v->talk->start;
    Color ink = v->pal.ink, dim = v->pal.dim;
    String8 at = start_machine(v);
    ArenaTemp t = ScratchGet(0, 0);
    f->y += U(v, 34);
    switch (card) {
    case Start_Connect:
        if (s->claude == Claude_Stale)
            start_words(f, 12.5f, ink,
                        TR("It was connected with a lopan that is gone now, or too old. Connect it again:"));
        else
            start_words(f, 12.5f, ink,
                        TR("Connect it, and you can write to it here, and it can show you on the map what it means."));
        /* (a command over ssh may lack what the terminal there sets, and then they are not the folders that Claude Code reads) */
        if (!at.size)
            start_words(
                f, 11.5f, dim,
                TR("This changes your Claude settings: ~/.claude/settings.json and ~/.claude.json. It can be undone."));
        else
            start_words(
                f, 11.5f, dim,
                Str8F(t.arena,
                      TRF("This changes your Claude settings on %.*s (%.*s and .claude.json). It can be undone."),
                      Str8Expand(at), (int)s->claude_dir_len, (char *)s->claude_dir));
        if (at.size)
            start_words(f, 11.5f, dim,
                        Str8F(t.arena, TRF("lopan keeps its messages there in %.*s."), (int)s->state_dir_len,
                              (char *)s->state_dir));
        start_button(f, TR("Connect it"));
        break;
    case Start_Connecting:
        start_words(f, 12.5f, ink, TR("This takes some seconds\xe2\x80\xa6"));
        break;
    case Start_Waiting:
        start_words(f, 12.5f, ink, TR("Waiting for the session to answer\xe2\x80\xa6"));
        if (s->connect == Connect_Done) {
            start_said_changed(f);
        }
        break;
    case Start_Again:
        start_words(f, 12.5f, ink,
                    TR("It was open before, and needs a new start. Leave it with /exit, then go on where you were:"));
        start_command(f, StartDo_Continue);
        if (s->connect == Connect_Done) {
            start_said_changed(f);
        }
        break;
    case Start_Failed:
        start_words(f, 12.5f, ink, Str8(s->why, s->why_len));
        if (s->by_hand)
            start_command(f, StartDo_SetupClaude);
        start_button(f, TR("Try again"));
        break;
    case Start_Line:
        start_words(f, 12.5f, ink, start_line_said(v, t.arena));
        if (start_line_helps(v) != NONE)
            start_command(f, start_line_helps(v));
        break;
    default:
        if (s->claude == Claude_None && s->copilot) {
            start_words(f, 12.5f, ink, TR("Connect Copilot, once:"));
            start_command(f, StartDo_SetupCopilot);
        }
        start_words(
            f, 12.5f, ink,
            at.size && s->folder
                ? Str8F(t.arena, TRF("Start one in a terminal on %.*s, in this project's folder:"), Str8Expand(at))
            : at.size   ? Str8F(t.arena, TRF("Start one in a terminal on %.*s:"), Str8Expand(at))
            : s->folder ? TR("Start one in a terminal, in this project's folder:")
                        : TR("Start one in a terminal:"));
        start_command(f, s->claude == Claude_None && s->copilot ? StartDo_Copilot : StartDo_Claude);
        start_words(f, 11.5f, dim, TR("It appears here by itself, and you can write to it."));
        break;
    }
    ScratchRelease(t);
}

internal String8 start_title(View *v, Arena *arena, StartCard card) {
    String8 at = start_machine(v), here;
    char const *there;
    switch (card) {
    case Start_Connect:
        if (v->talk->start.here == Agent_Runs) {
            here = TR("Claude Code is running here");
            there = TRF("Claude Code is running on %.*s");
        } else {
            here = TR("Claude Code is not connected");
            there = TRF("Claude Code on %.*s is not connected");
        }
        break;
    case Start_Connecting:
        here = TR("Connecting\xe2\x80\xa6");
        there = TRF("Connecting on %.*s\xe2\x80\xa6");
        break;
    case Start_Waiting:
    case Start_Again:
        if (v->talk->start.connect == Connect_Done) {
            here = TR("Connected");
            there = TRF("Connected on %.*s");
        } else {
            here = TR("Claude Code is running here");
            there = TRF("Claude Code is running on %.*s");
        }
        break;
    case Start_Failed:
        here = TR("Not connected");
        there = TRF("Not connected on %.*s");
        break;
    case Start_Line:
        here = TR("Agents can't be reached");
        there = TRF("No connection to agents on %.*s");
        break;
    default:
        here = TR("No agent is running here");
        there = TRF("No agent is running on %.*s");
    }
    return at.size ? Str8F(arena, there, Str8Expand(at)) : here;
}

/* over the log, as tall as its words; how much of the left side it takes is v->talk->start.h */
internal void draw_start(View *v) {
    if (v->talk->front != v->no)
        return;
    v->talk->start.h = 0;
    v->talk->start.card = v->searching ? Start_Nothing : start_card(v, v->now);
    if (v->talk->start.card == Start_Nothing)
        return;
    StartCard card = v->talk->start.card;
    f32 w = left_w(v), x = U(v, 12), y = U(v, LEFT_TOP), bs = U(v, 22);
    StartFlow f = { v, x, w, y, b_false };
    start_flow(&f, card);
    f32 h = f.y - y + U(v, 3);
    panel(v, x, y, w, h);
    u8 buf[160];
    String8 cut;
    ArenaTemp t = ScratchGet(0, 0);
    text_fit(v, Font_Bold, U(v, 13), start_title(v, t.arena, card), w - U(v, 24) - bs, &cut, buf, sizeof(buf));
    v->g->text(v->g->ctx, Font_Bold, U(v, 13), x + U(v, 12), y + U(v, 21), cut, v->pal.in, 0);
    ScratchRelease(t);
    chat_cross(v, x + w - bs - U(v, 4), y + U(v, 4), bs, Hot_Start, StartDo_Away);
    f = (StartFlow){ v, x, w, y, b_true };
    start_flow(&f, card);
    v->talk->start.h = h + U(v, LEFT_GAP);
}

/* in the empty chat, from y on: what was changed to have it, and what one could ask */
internal void draw_start_ideas(View *v, f32 x, f32 y, f32 w) {
    Gfx *g = v->g;
    String8 ideas[2];
    u32 n = start_ideas(v, ideas);
    StartFlow f = { v, x, w, y + U(v, 6), b_true };
    if (v->talk->start.said) {
        start_said_changed(&f);
    }
    start_words(&f, 12.5f, v->pal.ink, TR("Ask it something, for example:"));
    for (u32 k = 0; k < n; k++) {
        u8 buf[200];
        String8 cut;
        f32 h = U(v, 28), bx = x + U(v, 12);
        f32 tw = text_fit(v, Font_Sans, U(v, 12.5f), ideas[k], w - U(v, 48), &cut, buf, sizeof(buf)) + U(v, 24);
        spot(v, bx, f.y, tw, h, Hot_StartIdea, k, Spot_Pointer);
        Gfx_Frame(g, bx, f.y, tw, h, Max(1, U(v, 1)), v->pal.panel_line);
        g->text(g->ctx, Font_Sans, U(v, 12.5f), bx + U(v, 12), f.y + h * 0.66f, cut, v->pal.link, 0);
        f.y += h + U(v, 6);
    }
}

/* for a script: which card there is, and where to click */
internal void start_state(View *v, Out *o) {
    char const *cards[] = { "none", "connect", "connecting", "waiting", "again", "failed", "no-agent", "no-line" };
    OutF(o, "start %s\n", cards[v->talk->start.card]);
    if (v->talk->start.card == Start_Line) {
        ArenaTemp t = ScratchGet(&o->arena, 1);
        OutF(o, "start_line %.*s\n", Str8Expand(start_line_said(v, t.arena)));
        ScratchRelease(t);
    } else if (v->talk->start.card != Start_Nothing && v->talk->start.name_len) {
        OutF(o, "start_there %.*s\n", (int)v->talk->start.name_len, (char *)v->talk->start.name);
    }
    for (u32 k = 0; k < v->hot_count; k++) {
        Hot *h = &v->hot[k];
        if (h->kind == Hot_Start || h->kind == Hot_StartIdea)
            OutF(o, "%s %u %d %d\n", h->kind == Hot_Start ? "start_at" : "idea_at", h->arg, (int)(h->x + h->w / 2),
                 (int)(h->y + h->h / 2));
    }
}
