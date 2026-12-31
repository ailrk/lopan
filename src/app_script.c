/*
 * Pictures and scripts: `--script "goto ID; click X Y; shot FILE"` drives
 * the window as a hand would, for tests and for pictures of the map. Each
 * command is a function in the table below; the loop runs them in order,
 * drawing a frame before each so sizes and click areas are those of the
 * state it acts on.
 *
 * Part of app_sdl.c (included in place).
 */

/* ---- pictures ---- */

/* A PNG without compression: enough for pictures of the map, and it asks
 * nothing of the SDL version (SDL_SavePNG is newer than some SDL3s). */
internal u32 crc_of(u32 crc, u8 const *p, usize n) {
    static u32 table[256];
    if (!table[1])
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    crc = ~crc;
    for (usize i = 0; i < n; i++)
        crc = table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
    return ~crc;
}

internal void png_chunk(Out *o, char const *type, u8 const *data, usize n) {
    u8 len[4] = { (u8)(n >> 24), (u8)(n >> 16), (u8)(n >> 8), (u8)n };
    OutStr(o, Str8(len, 4));
    OutStr(o, Str8(type, 4));
    OutStr(o, Str8(data, n));
    u32 crc = crc_of(crc_of(0, (u8 const *)type, 4), data, n);
    u8 c[4] = { (u8)(crc >> 24), (u8)(crc >> 16), (u8)(crc >> 8), (u8)crc };
    OutStr(o, Str8(c, 4));
}

internal b32 save_png(SDL_Surface *shot, String8 path) {
    SDL_Surface *rgba = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA32);
    if (!rgba)
        return b_false;
    u32 w = (u32)rgba->w, h = (u32)rgba->h;
    Out raw = OutMake(), z = OutMake(), png = OutMake();
    for (u32 y = 0; y < h; y++) { /* each row: filter byte 0, then RGB */
        u8 *row = (u8 *)rgba->pixels + (usize)y * rgba->pitch;
        u8 *dst = (u8 *)ArenaPushPackedNoZero(raw.arena, 1 + (usize)w * 3, 1);
        *dst++ = 0;
        for (u32 x = 0; x < w; x++) {
            *dst++ = row[x * 4];
            *dst++ = row[x * 4 + 1];
            *dst++ = row[x * 4 + 2];
        }
    }
    String8 data = OutString(&raw);
    u8 zhead[2] = { 0x78, 0x01 };
    OutStr(&z, Str8(zhead, 2));
    u32 s1 = 1, s2 = 0;
    for (usize at = 0; at < data.size || at == 0;) { /* stored blocks of up to 65535 bytes */
        usize n = Min(data.size - at, 65535);
        u8 bh[5] = { (u8)(at + n >= data.size), (u8)n, (u8)(n >> 8), (u8)~n, (u8)(~n >> 8) };
        OutStr(&z, Str8(bh, 5));
        OutStr(&z, Str8(data.str + at, n));
        for (usize i = 0; i < n; i++) {
            s1 = (s1 + data.str[at + i]) % 65521;
            s2 = (s2 + s1) % 65521;
        }
        at += n;
        if (!n)
            break;
    }
    u8 adler[4] = { (u8)(s2 >> 8), (u8)s2, (u8)(s1 >> 8), (u8)s1 };
    OutStr(&z, Str8(adler, 4));
    u8 sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    u8 ihdr[13] = { (u8)(w >> 24),
                    (u8)(w >> 16),
                    (u8)(w >> 8),
                    (u8)w,
                    (u8)(h >> 24),
                    (u8)(h >> 16),
                    (u8)(h >> 8),
                    (u8)h,
                    8,
                    2,
                    0,
                    0,
                    0 };
    OutStr(&png, Str8(sig, 8));
    png_chunk(&png, "IHDR", ihdr, 13);
    png_chunk(&png, "IDAT", OutString(&z).str, OutString(&z).size);
    png_chunk(&png, "IEND", (u8 const *)"", 0);
    b32 ok = OS_FileWrite(path, OutString(&png));
    ArenaRelease(raw.arena);
    ArenaRelease(z.arena);
    ArenaRelease(png.arena);
    SDL_DestroySurface(rgba);
    return ok;
}

internal b32 screenshot(App *a, String8 path) {
    draw(a);
    if (fetch_seen(a))
        draw(a); /* with the texts it lacked */
    SDL_Surface *shot = SDL_RenderReadPixels(a->renderer, 0);
    if (!shot)
        return b_false;
    ArenaTemp scratch = ScratchGet(0, 0);
    char *file = Str8CStr(scratch.arena, path);
    b32 ok = Str8Match(Str8Suffix(path, 4), Str8Lit(".bmp")) ? SDL_SaveBMP(shot, file) : save_png(shot, path);
    ScratchRelease(scratch);
    SDL_DestroySurface(shot);
    SDL_RenderPresent(a->renderer);
    return ok;
}

/* ---- the hand: keys, clicks, drags ---- */

internal u32 key_named(String8 s) {
    struct {
        char const *name;
        u32 key;
    } keys[] = {
        { "escape", VKey_Escape },     { "enter", VKey_Enter }, { "backspace", VKey_Backspace },
        { "delete", VKey_Delete },     { "tab", VKey_Tab },     { "up", VKey_Up },
        { "down", VKey_Down },         { "left", VKey_Left },   { "right", VKey_Right },
        { "home", VKey_Home },         { "end", VKey_End },     { "pageup", VKey_PageUp },
        { "pagedown", VKey_PageDown }, { "f2", VKey_F2 },       { "f5", VKey_F5 },
    };
    for (u32 i = 0; i < ArrayCount(keys); i++)
        if (Str8Match(s, Str8C(keys[i].name)))
            return keys[i].key;
    return VKey_None;
}

/* a click (`clicks` of them at once) and a drag, as a hand would make them */
internal void press(View *v, u32 button, f32 x, f32 y, u32 clicks, u32 mods) {
    View_MouseMove(v, x, y);
    View_MouseDown(v, button, x, y, clicks, mods);
    View_MouseUp(v, button, x, y);
}

internal void drag(View *v, u32 button, f32 x0, f32 y0, f32 x1, f32 y1) {
    View_MouseMove(v, x0, y0);
    View_MouseDown(v, button, x0, y0, 1, 0);
    View_MouseMove(v, x1, y1);
    View_MouseUp(v, button, x1, y1);
}

/* ---- the commands ----
 *
 * Each takes the rest of its line (and that rest read as up to four
 * numbers) and says whether it went as asked; a failure is counted, and the
 * script's exit status says how many there were. */

typedef struct {
    App *a;
    String8 rest; /* the line after the command's word */
    f32 n[4];     /* the rest as numbers, where it is numbers */
} ScriptArgs;

typedef b32 ScriptFn(ScriptArgs *s);

internal b32 sc_fail(char const *what, String8 rest) {
    fprintf(stderr, "script: %s %.*s\n", what, Str8Expand(rest));
    return b_false;
}

/* where the map looks, and what is selected */
internal b32 sc_goto(ScriptArgs *s) {
    return View_Goto(s->a->tab->view, s->rest) || sc_fail("no node", s->rest);
}
internal b32 sc_pick(ScriptArgs *s) {
    return View_Pick(s->a->tab->view, s->rest) || sc_fail("no node", s->rest);
}
internal b32 sc_fit(ScriptArgs *s) {
    View_Fit(s->a->tab->view);
    return b_true;
}
internal b32 sc_zoom(ScriptArgs *s) {
    View_Zoom(s->a->tab->view, s->n[0]);
    return b_true;
}
internal b32 sc_search(ScriptArgs *s) {
    View_Search(s->a->tab->view, s->rest);
    return b_true;
}

/* keys: a name (escape, enter, ...), shift+ or ctrl+ before it or not, ctrl+x, or space (which types) */
internal b32 sc_key(ScriptArgs *s) {
    static struct {
        char const *name;
        u32 mod;
    } const held[] = { { "ctrl+", VMod_Ctrl }, { "shift+", VMod_Shift }, { "alt+", VMod_Alt } };
    String8 r = s->rest;
    u32 mods = 0;
    for (u32 i = 0; i < ArrayCount(held); i++)
        if (Str8HasPrefix(r, Str8C(held[i].name))) {
            r = Str8Skip(r, strlen(held[i].name));
            mods |= held[i].mod;
            i = ~0u; /* another may follow, in any order */
        }
    u32 key = r.size == 1 && (mods & VMod_Ctrl) ? r.str[0] : key_named(r);
    if (window_key(s->a, key, mods))
        return b_true;
    if (!s->a->tab->proj)
        return sc_fail("no map for it:", s->rest);
    if (Str8Match(r, Str8Lit("space")))
        View_Text(s->a->tab->view, Str8Lit(" "));
    else
        View_Key(s->a->tab->view, key, mods);
    return b_true;
}
internal b32 sc_type(ScriptArgs *s) {
    for (usize i = 0, next; i < s->rest.size; i = next) { /* a character at a time */
        for (next = i + 1; next < s->rest.size && (s->rest.str[next] & 0xc0) == 0x80;)
            next++;
        View_Text(s->a->tab->view, Str8Substr(s->rest, i, next));
    }
    return b_true;
}

/* the trail: the selection's link to a place, taken as a click on its line would */
internal b32 sc_step(ScriptArgs *s) {
    return View_TakeLink(s->a->tab->view, s->rest) || sc_fail("no such place:", s->rest);
}

/* the editor */
internal b32 sc_unfold(ScriptArgs *s) {
    View_Unfold(s->a->tab->view);
    return b_true;
}
internal b32 sc_page(ScriptArgs *s) {
    View_PageGo(s->a->tab->view, s->rest);
    return b_true;
}

/* the mouse */
internal b32 sc_move(ScriptArgs *s) {
    View_MouseMove(s->a->tab->view, s->n[0], s->n[1]);
    return b_true;
}
internal b32 sc_click(ScriptArgs *s) {
    press(s->a->tab->view, VButton_Left, s->n[0], s->n[1], 1, 0);
    return b_true;
}
internal b32 sc_sclick(ScriptArgs *s) {
    press(s->a->tab->view, VButton_Left, s->n[0], s->n[1], 1, VMod_Shift);
    return b_true;
}
internal b32 sc_dclick(ScriptArgs *s) {
    press(s->a->tab->view, VButton_Left, s->n[0], s->n[1], 2, 0);
    return b_true;
}
internal b32 sc_rclick(ScriptArgs *s) {
    press(s->a->tab->view, VButton_Right, s->n[0], s->n[1], 1, 0);
    return b_true;
}
internal b32 sc_drag(ScriptArgs *s) {
    drag(s->a->tab->view, VButton_Left, s->n[0], s->n[1], s->n[2], s->n[3]);
    return b_true;
}
/* what the view holds of its index: the list of it; and `hold NAME ID` makes one entry hold a node (a test's way in) */
internal b32 sc_held(ScriptArgs *s) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 list = View_Held(s->a->tab->view, t.arena);
    fwrite(list.str, 1, list.size, stdout);
    ScratchRelease(t);
    return b_true;
}
internal b32 sc_hold(ScriptArgs *s) {
    String8 what = s->rest;
    String8 name = Str8Eat(&what, ' ');
    return View_HeldSet(s->a->tab->view, name, Str8Trim(what)) ||
           sc_fail("nothing to hold, or no such entry:", s->rest);
}
/* the left button down and left down, then up: what happens between is the script's to say */
internal b32 sc_press(ScriptArgs *s) {
    View_MouseMove(s->a->tab->view, s->n[0], s->n[1]);
    View_MouseDown(s->a->tab->view, VButton_Left, s->n[0], s->n[1], 1, 0);
    return b_true;
}
internal b32 sc_release(ScriptArgs *s) {
    View_MouseUp(s->a->tab->view, VButton_Left, s->n[0], s->n[1]);
    return b_true;
}
internal b32 sc_mdrag(ScriptArgs *s) {
    drag(s->a->tab->view, VButton_Middle, s->n[0], s->n[1], s->n[2], s->n[3]);
    return b_true;
}
internal b32 sc_wheel(ScriptArgs *s) {
    View_Wheel(s->a->tab->view, s->n[0], s->n[1], s->n[2], 0, app_now(s->a));
    return b_true;
}
/* wheels X Y DY TIMES: turned so many times in one go, twenty a second (each `wheel` is a second after the last) */
internal b32 sc_wheels(ScriptArgs *s) {
    for (u32 k = 0; k < (u32)s->n[3]; k++) {
        View_Wheel(s->a->tab->view, s->n[0], s->n[1], s->n[2], 0, app_now(s->a));
        draw(s->a);
        s->a->clock += 0.05;
    }
    return b_true;
}
internal b32 sc_cwheel(ScriptArgs *s) {
    View_Wheel(s->a->tab->view, s->n[0], s->n[1], s->n[2], VMod_Ctrl, app_now(s->a));
    return b_true;
}
internal b32 sc_swheel(ScriptArgs *s) {
    View_Wheel(s->a->tab->view, s->n[0], s->n[1], s->n[2], VMod_Shift, app_now(s->a));
    return b_true;
}
internal b32 sc_menu(ScriptArgs *s) {
    return View_MenuPick(s->a->tab->view, s->rest) || sc_fail("no such row in the menu:", s->rest);
}

/* time, the disk, the shell */
/* lopan's own window made another size, as if drawn at its edge */
internal b32 sc_size(ScriptArgs *s) {
    SDL_SetWindowSize(s->a->window, (int)s->n[0], (int)s->n[1]);
    SDL_SyncWindow(s->a->window);
    return b_true;
}
internal b32 sc_wait(ScriptArgs *s) {
    s->a->clock += s->n[0];
    return b_true;
}
internal b32 sc_refresh(ScriptArgs *s) {
    /* a script's refresh looks now: a watch may be told what changed only
     * a moment later (FSEvents on macOS), and the script would not wait */
    if (s->a->tab->proj)
        Proj_Touch(s->a->tab->proj);
    refresh(s->a->tab);
    agents_sync(s->a->tab);
    return b_true;
}
internal b32 sc_sh(ScriptArgs *s) {
    agents_sync(s->a->tab); /* what was written before is there, and what is said now is heard */
    ArenaTemp t = ScratchGet(0, 0);
    b32 ok = system(Str8CStr(t.arena, s->rest)) == 0;
    ScratchRelease(t);
    return ok;
}

/* how long a frame takes here: the best of a few, to stderr */
internal b32 sc_time(ScriptArgs *s) {
    App *a = s->a;
    u64 best = ~(u64)0, best_ours = ~(u64)0;
    for (u32 k = 0; k < 5; k++) {
        u64 t0 = SDL_GetTicksNS();
        draw(a);
        best_ours = Min(best_ours, SDL_GetTicksNS() - t0);
        SDL_Rect one = { 0, 0, 1, 1 }; /* (a pixel read back is there only when all of the picture is) */
        SDL_DestroySurface(SDL_RenderReadPixels(a->renderer, &one));
        SDL_RenderPresent(a->renderer); /* the renderer's part too: what a frame costs is both */
        best = Min(best, SDL_GetTicksNS() - t0);
    }
    fprintf(stderr, "frame %llu ms\nframe_us %llu, up to the renderer %llu\n", (unsigned long long)best / 1000000,
            (unsigned long long)best / 1000, (unsigned long long)best_ours / 1000);
    return b_true;
}

/* what is to be seen, on stdout */
internal b32 sc_way(ScriptArgs *s) {
    u32 count = View_WayCount(s->a->tab->view);
    for (u32 k = 0; k < count; k++)
        printf("%s%.*s", k ? " -> " : "", Str8Expand(View_WayAt(s->a->tab->view, k)));
    printf("\n");
    return b_true;
}
internal b32 sc_related(ScriptArgs *s) {
    printf("%u %u\n", View_Related(s->a->tab->view, b_false), View_Related(s->a->tab->view, b_true));
    return b_true;
}
internal b32 sc_lit(ScriptArgs *s) {
    printf("%.*s", Str8Expand(View_Lit(s->a->tab->view, s->a->arena)));
    return b_true;
}
/* what g offers: the grain shown first, then the pale ones, each with what would make it possible */
internal b32 sc_grains(ScriptArgs *s) {
    printf("%.*s\n%.*s", Str8Expand(s->a->tab->grain), Str8Expand(View_GrainsMissing(s->a->tab->view, s->a->arena)));
    return b_true;
}
internal b32 sc_pins(ScriptArgs *s) {
    printf("%u\n", View_PinCount(s->a->tab->view));
    return b_true;
}
internal b32 sc_state(ScriptArgs *s) {
    printf("%.*s", Str8Expand(View_State(s->a->tab->view, s->a->arena)));
    return b_true;
}
/* as if copied elsewhere: \n and \t in it are a line's end and a tab */
internal b32 sc_clipboard(ScriptArgs *s) {
    ArenaTemp t = ScratchGet(0, 0);
    cmd_copy(s->a, Str8Unescape(t.arena, s->rest));
    ScratchRelease(t);
    return b_true;
}
/* reader NAME|SESSION|TITLE|WHY: as if an agent asked to read this map. (No agent reaches a script's window: nobody could say
 * yes there but the script) */
internal b32 sc_reader(ScriptArgs *s) {
    String8 rest = s->rest, name = Str8Eat(&rest, '|'), session = Str8Eat(&rest, '|'), title = Str8Eat(&rest, '|');
    return View_ReaderAsks(s->a->tab->view, Str8Hash(s->rest) | 1, name, session, title, Str8(0, 0), rest);
}
/* older: sessions of a lopan before 0.11 on this machine are in the list, too, from the next `refresh` on */
internal b32 sc_older(ScriptArgs *s) {
    s->a->older_too = b_true;
    return b_true;
}
/* desk: agents' questions are taken here, as in a window nobody drives; one is waited for, a while */
/* agent-here none|unset|set|stale none|unknown|runs|connected [copilot]: what there is of agents, as the window would find it */
internal b32 sc_agent_here(ScriptArgs *s) {
    char const *claude[] = { "none", "unset", "set", "stale" }, *runs[] = { "none", "unknown", "runs", "connected" };
    String8 rest = s->rest, first = Str8Eat(&rest, ' '), second = Str8Eat(&rest, ' ');
    agents_sync(s->a->tab); /* (which machine the card is about is known then) */
    AgentHere here = { .copilot = Str8Match(rest, Str8Lit("copilot")),
                       .folder = Proj_Folders(s->a->tab->proj).size != 0 };
    here.history = Proj_FilesHere(s->a->tab->proj) && under_git(Proj_Root(s->a->tab->proj));
    for (u32 i = 0; i < ArrayCount(claude); i++)
        if (Str8Match(first, Str8C(claude[i])))
            here.claude = (ClaudeThere)i;
    for (u32 i = 0; i < ArrayCount(runs); i++)
        if (Str8Match(second, Str8C(runs[i])))
            here.runs = (AgentThere)i;
    View_SetAgentHere(s->a->tab->view, here, app_now(s->a));
    return b_true;
}

/* picked [DIR]: as if the folder dialog had ended with that; none: it could not be shown; `-`: the user left it; `--`: the same,
 * as zenity says it, with an empty name */
internal b32 sc_picked(ScriptArgs *s) {
    char dir[1024] = { 0 };
    char const *list[] = { dir, 0 }, *left[] = { 0 };
    if (!Str8Match(s->rest, Str8Lit("--")))
        MemCopy(dir, s->rest.str, Min(s->rest.size, sizeof(dir) - 1));
    folder_picked(s->a, !s->rest.size ? 0 : Str8Match(s->rest, Str8Lit("-")) ? left : list, 0);
    folder_take(s->a);
    return b_true;
}

internal b32 sc_desk(ScriptArgs *s) {
    App *a = s->a;
    if (!a->tab->desk_wanted) {
        agents_sync(a->tab);
        a->tab->desk_wanted = b_true;
        agents_open(a->tab);
    }
    agents_sync(a->tab);
    for (u64 end = OS_NowMs() + 4000; !ask_next(a->tab) && OS_NowMs() < end;) {
        SDL_Delay(5);
        agents_step(a->tab);
    }
    agents_step(a->tab); /* (what was answered goes) */
    return b_true;
}
/* the look a window takes by itself at once, as something is awaited (VCmd_Look); none was asked for: no look */
internal b32 sc_due(ScriptArgs *s) {
    App *a = s->a;
    if (a->tab->next_refresh)
        return b_true;
    a->tab->next_refresh = OS_NowMs() + REFRESH_MS;
    refresh(a->tab);
    return b_true;
}
internal b32 sc_typed(ScriptArgs *s) {
    printf("%.*s\n", Str8Expand(View_Typed(s->a->tab->view)));
    return b_true;
}
internal b32 sc_copied(ScriptArgs *s) {
    printf("%s\n", s->a->copied ? s->a->copied : "");
    return b_true;
}
internal b32 sc_value(ScriptArgs *s) {
    printf("%.*s\n", Str8Expand(View_LayerValue(s->a->tab->view, s->rest)));
    return b_true;
}
internal b32 sc_print(ScriptArgs *s) {
    printf("%.*s\n", Str8Expand(View_Selection(s->a->tab->view)));
    return b_true;
}

/* settings and layers */
internal b32 sc_set(ScriptArgs *s) {
    String8 r = s->rest;
    String8 key = Str8Eat(&r, ' ');
    /* set KEY [VALUE]: no value, the next one */
    if (Look_Has(key))
        View_ChangeLook(s->a->tab->view, key, r.size != 0, r);
    else
        setting_change(s->a, key, r.size != 0, r);
    return b_true;
}
internal b32 sc_layer(ScriptArgs *s) {
    View_ToggleLayer(s->a->tab->view, s->rest);
    return b_true;
}

/* may the screen go dark and lock by itself while the window is open */
internal b32 sc_blanks(ScriptArgs *s) {
    Unused(s);
    puts(SDL_ScreenSaverEnabled() ? "yes" : "no");
    return b_true;
}

/* the project, and pictures */
internal b32 sc_close(ScriptArgs *s) {
    close_project(s->a->tab);
    return b_true;
}
/* from here on slow work is done on a thread of its own; what the script says next still waits for a map that is being opened.
 * `worker window`: it doesn't, as a window's user goes on, too */
internal b32 sc_worker(ScriptArgs *s) {
    s->a->goes_on = Str8Match(s->rest, Str8Lit("window"));
    if (!s->a->tab->worker)
        worker_start(s->a->tab);
    return s->a->tab->worker != 0;
}
/* turns SECONDS: the window's own loop, that long, by the clock on the wall */
internal b32 sc_turns(ScriptArgs *s) {
    App *a = s->a;
    u64 from = OS_NowMs(), last = from;
    while (last - from < (u64)(s->n[0] * 1000)) {
        app_work(a);
        draw(a);
        SDL_RenderPresent(a->renderer);
        fetch_seen(a);
        SDL_Delay(5);
        u64 now = OS_NowMs();
        a->clock += (f64)(now - last) / 1000;
        last = now;
    }
    return b_true;
}
/* what the card over the map says; `-`: there is none */
internal b32 sc_card(ScriptArgs *s) {
    Job *j = card_due(s->a->tab) ? job_modal(s->a->tab) : 0;
    printf("%.*s\n", Str8Expand(j ? j->label : Str8Lit("-")));
    return b_true;
}
/* `tab PLACE`: opened as one more map, in front; `tab N`: the Nth comes in front; `tab close`: the one in front goes */
internal b32 sc_tab(ScriptArgs *s) {
    App *a = s->a;
    if (Str8Match(s->rest, Str8Lit("close"))) {
        tab_close(a->tab);
        return b_true;
    }
    u32 n = (u32)Str8ToU64(s->rest, 10);
    if (n) {
        if (n <= a->tab_count)
            tab_show(a->tabs[n - 1]);
        return n <= a->tab_count || sc_fail("no such map:", s->rest);
    }
    MapTab *tab = tab_add(a);
    if (!tab)
        return sc_fail("no room for one more map:", s->rest);
    tab_show(tab);
    open_project(tab, s->rest);
    return tab->proj || job_modal(tab);
}
/* the maps, a line each: `*` the one in front, its place; `-`: none yet. `whole`: all of the place, as the recent ones keep it */
internal b32 sc_tabs(ScriptArgs *s) {
    b32 whole = Str8Match(s->rest, Str8Lit("whole"));
    for (u32 i = 0; i < s->a->tab_count; i++) {
        MapTab *tab = s->a->tabs[i];
        printf("%s%.*s\n", tab == s->a->tab ? "* " : "",
               Str8Expand(!tab->proj ? Str8Lit("-")
                          : whole    ? tab->place
                                     : Str8PathBase(tab->place)));
    }
    return b_true;
}
/* the row of tabs: where the middle of each is, then `+`; and the pointer on it, as a hand would have it (all other places of a
 * script are in the map in front) */
internal b32 sc_row(ScriptArgs *s) {
    App *a = s->a;
    if (row_h(a) <= 0) {
        printf("no row\n");
        return b_true;
    }
    row_lay(a);
    for (u32 i = 0; i < a->row.shown; i++) {
        ArenaTemp t = ScratchGet(0, 0);
        MapTab *tab = a->tabs[a->row.first + i];
        printf("%s%.*s %d %d\n", tab == a->tab ? "* " : "", Str8Expand(tab_name(t.arena, tab)),
               (int)(a->row.left + a->row.tab_w * ((f32)i + 0.5f)), (int)(row_h(a) / 2));
        ScratchRelease(t);
    }
    printf("+ %d %d\n", (int)(a->row.plus_x + ROW_PLUS_W * a->ui / 2), (int)(row_h(a) / 2));
    return b_true;
}
internal b32 sc_row_click(ScriptArgs *s) {
    row_move(s->a, s->n[0], s->n[1]);
    row_press(s->a, Str8Match(Str8Suffix(s->rest, 6), Str8Lit("middle")) ? VButton_Middle : VButton_Left, s->n[0],
              s->n[1]);
    row_release(s->a);
    return b_true;
}
internal b32 sc_row_drag(ScriptArgs *s) {
    row_move(s->a, s->n[0], s->n[1]);
    row_press(s->a, VButton_Left, s->n[0], s->n[1]);
    row_move(s->a, s->n[2], s->n[3]);
    draw(s->a);
    row_release(s->a);
    return b_true;
}
/* beside N: that map to the right of the one in front; beside off, beside swap */
internal b32 sc_beside(ScriptArgs *s) {
    App *a = s->a;
    u32 n = (u32)s->n[0];
    if (Str8Match(s->rest, Str8Lit("off")))
        pair_part(a);
    else if (Str8Match(s->rest, Str8Lit("swap")))
        pair_swap(a);
    else if (n >= 1 && n <= a->tab_count && a->tabs[n - 1] != a->tab)
        pair_make(a, a->tab, a->tabs[n - 1]);
    else
        return sc_fail("no such map to stand beside:", s->rest);
    return b_true;
}
/* the maps that are seen: name, corner, size; `*` the one worked on */
internal b32 sc_panes(ScriptArgs *s) {
    App *a = s->a;
    draw(a);
    for (u32 i = 0; i < a->pane_count; i++) {
        ArenaTemp t = ScratchGet(0, 0);
        Pane *p = &a->panes[i];
        printf("%s%.*s %d %d %d %d\n", p->tab == a->tab ? "* " : "", Str8Expand(tab_name(t.arena, p->tab)), (int)p->x,
               (int)p->y, (int)p->w, (int)p->h);
        ScratchRelease(t);
    }
    return b_true;
}
/* hand X Y [down|up|move|right|middle|wheel]: the mouse at that place of the window, as the system would tell it; without a word a
 * click */
internal b32 sc_hand(ScriptArgs *s) {
    App *a = s->a;
    String8 rest = s->rest;
    Str8Eat(&rest, ' ');
    Str8Eat(&rest, ' ');
    String8 how = Str8Trim(rest);
    f32 x = s->n[0], y = s->n[1];
    b32 click = !how.size || Str8Match(how, Str8Lit("right")) || Str8Match(how, Str8Lit("middle"));
    SDL_Event e = { .motion = { .type = SDL_EVENT_MOUSE_MOTION, .x = x, .y = y } };
    handle(a, &e);
    draw(a);
    u8 button = Str8Match(how, Str8Lit("right"))    ? SDL_BUTTON_RIGHT
                : Str8Match(how, Str8Lit("middle")) ? SDL_BUTTON_MIDDLE
                                                    : SDL_BUTTON_LEFT;
    if (click || Str8Match(how, Str8Lit("down"))) {
        e = (SDL_Event){ .button = {
                             .type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = button, .clicks = 1, .x = x, .y = y } };
        handle(a, &e);
        draw(a);
    }
    if (click || Str8Match(how, Str8Lit("up"))) {
        e = (SDL_Event){ .button = {
                             .type = SDL_EVENT_MOUSE_BUTTON_UP, .button = button, .clicks = 1, .x = x, .y = y } };
        handle(a, &e);
    }
    if (Str8Match(how, Str8Lit("wheel"))) {
        e = (SDL_Event){ .wheel = { .type = SDL_EVENT_MOUSE_WHEEL, .y = 1, .mouse_x = x, .mouse_y = y } };
        handle(a, &e);
    }
    return b_true;
}
/* pinch X Y FACTOR: two fingers put down around that place of the window, moved apart so far, and taken away */
internal b32 sc_pinch(ScriptArgs *s) {
    App *a = s->a;
    f32 w = a->gfx->w, h = a->gfx->h, apart = 60, to = apart * s->n[2];
    struct {
        u32 type, finger;
        f32 x;
    } const steps[] = { { SDL_EVENT_FINGER_DOWN, 1, -apart }, { SDL_EVENT_FINGER_DOWN, 2, apart },
                        { SDL_EVENT_FINGER_MOTION, 1, -to },  { SDL_EVENT_FINGER_MOTION, 2, to },
                        { SDL_EVENT_FINGER_UP, 1, -to },      { SDL_EVENT_FINGER_UP, 2, to } };
    for (u32 i = 0; i < ArrayCount(steps); i++) {
        SDL_Event e = { .tfinger = { .type = steps[i].type,
                                     .fingerID = steps[i].finger,
                                     .x = (s->n[0] + steps[i].x) / w,
                                     .y = s->n[1] / h } };
        handle(a, &e);
        draw(a);
    }
    return b_true;
}
/* linked: what is lit on the map beside the one worked on, or on it: a line each; `-`: nothing */
internal b32 sc_linked(ScriptArgs *s) {
    App *a = s->a;
    MapTab *to = tab_of(a, a->links.to);
    ArenaTemp t = ScratchGet(0, 0);
    String8 all = to ? View_Linked(to->view, t.arena) : Str8(0, 0);
    printf("%.*s", Str8Expand(all.size ? all : Str8Lit("-\n")));
    ScratchRelease(t);
    return b_true;
}
/* recent keep: what is opened from here on is kept among the recent places, as in any window; else a script's window keeps none */
internal b32 sc_recent(ScriptArgs *s) {
    s->a->recent_kept = Str8Match(s->rest, Str8Lit("keep"));
    return s->a->recent_kept || sc_fail("recent keep, not", s->rest);
}
/* buttons: those in sight on the map worked on, a line each: its kind (Hot_*) and which of its kind it is. button KIND NTH: that one,
 * clicked as a mouse does it; it is said if there is none */
internal b32 sc_buttons(ScriptArgs *s) {
    u32 kind, nth;
    f32 x, y;
    for (u32 k = 0; View_Button(s->a->tab->view, k, &kind, &nth, &x, &y); k++)
        printf("button %u %u\n", kind, nth);
    return b_true;
}
internal b32 sc_button(ScriptArgs *s) {
    App *a = s->a;
    Pane *p = pane_of(a, a->tab);
    u32 kind = 0, nth = 0;
    f32 x = 0, y = 0;
    b32 there = b_false;
    for (u32 k = 0; p && !there && View_Button(a->tab->view, k, &kind, &nth, &x, &y); k++)
        there = kind == (u32)s->n[0] && nth == (u32)s->n[1];
    printf("%s %.*s\n", there ? "pressed" : "missed", Str8Expand(s->rest));
    if (!there)
        return b_true;
    SDL_Event e = { .motion = { .type = SDL_EVENT_MOUSE_MOTION, .x = p->x + x, .y = p->y + y } };
    handle(a, &e);
    draw(a);
    for (u32 up = 0; up < 2; up++) {
        e = (SDL_Event){ .button = { .type = up ? SDL_EVENT_MOUSE_BUTTON_UP : SDL_EVENT_MOUSE_BUTTON_DOWN,
                                     .button = SDL_BUTTON_LEFT,
                                     .clicks = 1,
                                     .x = p->x + x,
                                     .y = p->y + y } };
        handle(a, &e);
    }
    return b_true;
}

/* ---- are the maps apart? ---- */

/* what of a map's state is its own: the log and the chat are the window's, whichever map says what is in them */
internal String8 state_own(MapTab *tab, Arena *arena) {
    char const *talk[] = { "sessions", "chat_", "start", "feed", "last ", "reads_at" };
    Out o = { .arena = arena };
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 all = View_State(tab->view, t.arena);
    while (all.size) {
        String8 line = Str8Eat(&all, '\n');
        b32 of_window = b_false;
        for (u32 k = 0; k < ArrayCount(talk); k++)
            of_window |= Str8HasPrefix(line, Str8C(talk[k]));
        if (!of_window)
            OutF(&o, "%.*s\n", Str8Expand(line));
    }
    ScratchRelease(t);
    return OutString(&o);
}

/* as it is drawn, or would be if it were seen: alone, where it stands or in the whole room for maps */
internal SDL_Surface *map_picture(MapTab *tab) {
    App *a = tab->app;
    Pane *seen = pane_of(a, tab);
    f32 top = row_h(a);
    Pane p = seen ? *seen : (Pane){ .tab = tab, .y = top, .w = a->gfx->w, .h = a->gfx->h - top };
    SDL_Rect r = { (int)p.x, (int)p.y, (int)p.w, (int)p.h };
    draw(a);
    for (u32 k = 0; k < 2; k++) { /* (what the first lacked is there in the second) */
        GfxSdl_Pane(a->gfx, r.x, r.y, r.w, r.h);
        a->gfx->rect(a->gfx->ctx, 0, 0, p.w, p.h, map_background(tab));
        draw_pane(tab);
        GfxSdl_WholeWindow(a->gfx);
        fetch_wanted(tab);
    }
    GfxSdl_End(a->gfx);
    SDL_Surface *shot = SDL_RenderReadPixels(a->renderer, &r), *rgba = 0;
    if (shot)
        rgba = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(shot);
    draw(a);
    return rgba;
}

/* apart keep: how each map but the one worked on looks, and its state. apart same WHAT: are they all still so? If not it says which
 * isn't, after WHAT, and by what. (Time stands still between the two: nothing but WHAT can have changed them) */
internal struct {
    MapNo no;
    SDL_Surface *picture;
    String8 state;
} apart_kept[TABS_MOST];
internal f64 apart_clock;

internal void apart_look(MapTab *tab, u32 i, String8 what) {
    ArenaTemp t = ScratchGet(0, 0);
    SDL_Surface *was = apart_kept[i].picture, *now = map_picture(tab);
    String8 before = apart_kept[i].state, after = state_own(tab, t.arena);
    while (before.size || after.size) {
        String8 one = Str8Eat(&before, '\n'), other = Str8Eat(&after, '\n');
        if (Str8Match(one, other))
            continue;
        printf("%.*s: map %u was `%.*s`, is `%.*s`\n", Str8Expand(what), i + 1, Str8Expand(one), Str8Expand(other));
        break;
    }
    u32 points = 0, x0 = 0, y0 = 0;
    b32 same_size = was && now && was->w == now->w && was->h == now->h;
    for (int y = 0; same_size && y < now->h; y++)
        for (int x = 0; x < now->w; x++) {
            usize at = (usize)y * now->pitch + (usize)x * 4;
            if (MemMatch((u8 *)was->pixels + at, (u8 *)now->pixels + at, 4))
                continue;
            if (!points++) {
                x0 = (u32)x;
                y0 = (u32)y;
            }
        }
    if (!same_size)
        printf("%.*s: map %u has another size\n", Str8Expand(what), i + 1);
    else if (points)
        printf("%.*s: map %u looks different at %u points, from %u %u on\n", Str8Expand(what), i + 1, points, x0, y0);
    SDL_DestroySurface(now);
    ScratchRelease(t);
}

internal b32 sc_apart(ScriptArgs *s) {
    App *a = s->a;
    String8 what = s->rest, how = Str8Eat(&what, ' ');
    b32 keep = Str8Match(how, Str8Lit("keep"));
    if (!keep && !Str8Match(how, Str8Lit("same")))
        return sc_fail("apart keep, or apart same WHAT:", s->rest);
    f64 clock = a->clock;
    if (keep)
        apart_clock = clock;
    a->clock = apart_clock;
    for (u32 i = 0; i < a->tab_count; i++) {
        MapTab *tab = a->tabs[i];
        if (!tab->proj || (keep && tab == a->tab))
            apart_kept[i].no = 0;
        else if (keep) {
            SDL_DestroySurface(apart_kept[i].picture);
            free(apart_kept[i].state.str);
            ArenaTemp t = ScratchGet(0, 0);
            apart_kept[i].picture = map_picture(tab);
            String8 state = state_own(tab, t.arena);
            apart_kept[i].state = Str8((u8 *)malloc(state.size + 1), state.size);
            memcpy(apart_kept[i].state.str, state.str, state.size);
            apart_kept[i].no = tab->no;
            ScratchRelease(t);
        } else if (apart_kept[i].no == tab->no)
            apart_look(tab, i, what);
    }
    a->clock = clock;
    return b_true;
}

/* start: what stands on the start page: where, what kind of thing, and what a click there opens */
internal b32 sc_start(ScriptArgs *s) {
    MapTab *tab = s->a->tab;
    Pane *p = pane_of(s->a, tab);
    if (tab->proj || !p)
        return sc_fail("no start page", s->rest);
    ArenaTemp t = ScratchGet(0, 0);
    StartLaid l;
    start_lay(tab, p->w, p->h, &l);
    for (u32 i = 0; i < l.count; i++) {
        StartItem const *it = &l.v[i];
        printf("%.0f %.0f  ", (f64)it->x, (f64)(it->y + it->h * 0.5f));
        if (it->kind == Start_RecentHead)
            printf("recent\n");
        else if (it->kind == Start_Recent)
            printf("- %.*s\n", Str8Expand(it->place));
        else if (it->kind == Start_GroupHead)
            printf("from %.*s\n", Str8Expand(group_name(tab->start.places, it->group, t.arena)));
        else
            printf("%.*s: %.*s\n", Str8Expand(Places_At(tab->start.places, it->group)->rows[it->row].name),
                   Str8Expand(it->place));
    }
    ScratchRelease(t);
    return b_true;
}
internal b32 sc_open(ScriptArgs *s) {
    open_project(s->a->tab, s->rest);
    return s->a->tab->proj || job_modal(s->a->tab);
}
internal b32 sc_shot(ScriptArgs *s) {
    return screenshot(s->a, s->rest) || sc_fail("cannot write", s->rest);
}
/* film SECONDS [NAME]: what is seen from here on, 25 pictures a second: NAME000.bmp, NAME001.bmp, ...; and how long the
 * frames took, without the writing (stderr) */
internal b32 sc_film(ScriptArgs *s) {
    String8 name = s->rest;
    Str8Eat(&name, ' ');
    ArenaTemp t = ScratchGet(0, 0);
    b32 ok = b_true;
    u64 slowest = 0, all = 0;
    u32 frames = (u32)(s->n[0] * 25);
    for (u32 k = 0; k < frames && ok; k++) {
        u64 t0 = SDL_GetTicksNS();
        draw(s->a);
        SDL_Rect one = { 0, 0, 1, 1 };
        SDL_DestroySurface(SDL_RenderReadPixels(s->a->renderer, &one));
        u64 took = SDL_GetTicksNS() - t0;
        slowest = Max(slowest, took);
        all += took;
        ok = !name.size || screenshot(s->a, Str8F(t.arena, "%.*s%03u.bmp", Str8Expand(name), k));
        s->a->clock += 0.04;
    }
    fprintf(stderr, "film_us slowest %llu, on average %llu\n", (unsigned long long)slowest / 1000,
            (unsigned long long)all / 1000 / Max(1u, frames));
    ScratchRelease(t);
    return ok || sc_fail("cannot write", name);
}

enum {
    Sc_NoProject = 1, /* runs on the start screen too */
    Sc_OwnClock = 2,  /* moves the clock itself; after the others, time passes so animations end */
};

/*
 *   goto ID        select a node and fit it        pick ID        one more picked, as Shift+click
 *   fit            the whole map                   zoom F         scale by F around the centre
 *   search TEXT    open the search with TEXT       menu ROW       a row of the open menu
 *   key NAME       escape enter ... shift+tab ctrl+x space   type TEXT      as if typed
 *   click X Y      press and release               dclick X Y     twice
 *   sclick X Y     with Shift held                 rclick X Y     the right button
 *   move X Y       the pointer                     wheel X Y D    D notches at X Y
 *   cwheel X Y D   with Ctrl held; swheel: with Shift
 *   drag X Y X Y   press, move, release            mdrag ...      with the middle button
 *   press X Y      the left button down, and held  release X Y    let go there
 *   held           what the view holds of its index   hold NAME ID   one of them made to hold a node
 *   worker         slow work from here on on a thread of its own; `worker window`: and the script goes on beside it
 *   tab PLACE      opened as one more map, in front; tab N: the Nth comes in front; tab close: the one in front goes
 *   tabs [whole]   the maps, a line each, * before the one in front
 *   beside N       that map to the right of the one in front, both seen; beside swap, beside off
 *   panes          the maps that are seen: name, corner, size; * the one worked on
 *   linked         what is lit by a choice on another map: share, id; and what is said at its foot
 *   hand X Y [HOW] the mouse in the window, as the system tells it: a click; or down, up, move, right, middle, wheel
 *   pinch X Y F    two fingers there in the window, moved F times as far apart
 *   row            where each tab stands in the row, and `+`      row-click X Y [middle], row-drag X Y X Y   on it
 *   turns SECONDS  the window's own loop, that long              card   what the card over the map says, - without one
 *   unfold         the selection's pages           page next|prev|K|close
 *   step ID        the selection's link to ID, taken (a step of the trail)
 *   size W H       lopan's window made that size
 *   wait SECONDS   let time pass                   refresh        look at the disk now
 *   due            the look asked for just now, if one was (a window takes it by itself)
 *   sh COMMAND     run it (no `;` in it), e.g. to change a file before `refresh`
 *   set KEY [V]    a setting                       layer NAME     a layer on or off
 *   print          the selection's id              state          what is on screen, line by line
 *   way            the way between two places      related        how many lines each way
 *   pins           how many pins                   value NAME     a layer's value at the selection
 *   clipboard TEXT as if TEXT (\n, \t) were copied elsewhere   typed   what is in the box at the top
 *   reader NAME|SESSION|TITLE|WHY   as if an agent asked to read this map: the line stands there, and no agent hears of it
 *   desk           an agent's question for this map, taken and answered as a window does; waited for up to 4 seconds
 *   older          this machine's sessions of a lopan before 0.11 are in the list, too, from the next `refresh` on
 *   copied         what was last copied            time           how long a frame takes (stderr)
 *   shot FILE      a picture (.png or .bmp)        close / open DIR   the project
 *   film SECONDS [NAME]   25 pictures a second of what moves: NAME000.bmp and on; how long they took (stderr)
 *   picked [DIR]   as if the folder dialog had ended with that; none: it could not be shown; -, --: the user left it
 *   start          the start page: each thing on it, where, and what a click there opens
 *   recent keep    from here on what is opened is kept among the recent places, which a script's window else doesn't do
 *   buttons        those in sight on the map worked on: kind (Hot_*, its number), which of its kind
 *   button KIND N  that one, clicked with the mouse
 *   apart keep     how the other maps look, and their state; apart same WHAT: whatever of that is another now
 *   blanks         may the screen go dark and lock by itself while the window is open
 */
internal struct {
    char const *word;
    ScriptFn *fn;
    u32 flags;
} script_cmds[] = {
    { "goto", sc_goto, 0 },
    { "pick", sc_pick, 0 },
    { "fit", sc_fit, 0 },
    { "zoom", sc_zoom, 0 },
    { "search", sc_search, 0 },
    { "menu", sc_menu, 0 },
    { "key", sc_key, Sc_NoProject },
    { "type", sc_type, 0 },
    { "click", sc_click, 0 },
    { "sclick", sc_sclick, 0 },
    { "dclick", sc_dclick, 0 },
    { "rclick", sc_rclick, 0 },
    { "move", sc_move, 0 },
    { "wheel", sc_wheel, 0 },
    { "wheels", sc_wheels, 0 },
    { "cwheel", sc_cwheel, 0 },
    { "swheel", sc_swheel, 0 },
    { "drag", sc_drag, 0 },
    { "press", sc_press, 0 },
    { "held", sc_held, 0 },
    { "hold", sc_hold, 0 },
    { "size", sc_size, 0 },
    { "release", sc_release, 0 },
    { "mdrag", sc_mdrag, 0 },
    { "step", sc_step, 0 },
    { "unfold", sc_unfold, 0 },
    { "page", sc_page, 0 },
    { "wait", sc_wait, Sc_NoProject | Sc_OwnClock },
    { "refresh", sc_refresh, Sc_OwnClock },
    { "due", sc_due, Sc_OwnClock },
    { "sh", sc_sh, 0 },
    { "set", sc_set, 0 },
    { "layer", sc_layer, 0 },
    { "print", sc_print, 0 },
    { "state", sc_state, 0 },
    { "way", sc_way, 0 },
    { "related", sc_related, 0 },
    { "lit", sc_lit, 0 },
    { "grains", sc_grains, 0 },
    { "pins", sc_pins, 0 },
    { "value", sc_value, 0 },
    { "clipboard", sc_clipboard, 0 },
    { "reader", sc_reader, Sc_OwnClock },
    { "desk", sc_desk, Sc_OwnClock },
    { "agent-here", sc_agent_here, 0 },
    { "older", sc_older, 0 },
    { "copied", sc_copied, 0 },
    { "typed", sc_typed, 0 },
    { "time", sc_time, 0 },
    { "shot", sc_shot, Sc_NoProject },
    { "film", sc_film, Sc_OwnClock },
    { "close", sc_close, 0 },
    { "open", sc_open, Sc_NoProject },
    { "picked", sc_picked, Sc_NoProject },
    { "blanks", sc_blanks, Sc_NoProject },
    { "buttons", sc_buttons, 0 },
    { "button", sc_button, 0 },
    { "apart", sc_apart, Sc_NoProject | Sc_OwnClock },
    { "start", sc_start, Sc_NoProject },
    { "recent", sc_recent, Sc_NoProject },
    { "worker", sc_worker, Sc_NoProject },
    { "turns", sc_turns, Sc_NoProject | Sc_OwnClock },
    { "tab", sc_tab, Sc_NoProject },
    { "tabs", sc_tabs, Sc_NoProject },
    { "row", sc_row, Sc_NoProject },
    { "beside", sc_beside, Sc_NoProject },
    { "panes", sc_panes, Sc_NoProject },
    { "linked", sc_linked, Sc_NoProject },
    { "hand", sc_hand, Sc_NoProject },
    { "pinch", sc_pinch, Sc_NoProject },
    { "row-click", sc_row_click, Sc_NoProject },
    { "row-drag", sc_row_drag, Sc_NoProject },
    { "card", sc_card, Sc_NoProject },
};

/* the rest of a line, read as up to four numbers */
internal void script_numbers(String8 rest, f32 *n) {
    for (int i = 0; i < 4 && rest.size; i++) {
        String8 f = Str8Eat(&rest, ' ');
        char buf[32];
        usize l = Min(f.size, sizeof(buf) - 1);
        MemCopy(buf, f.str, l);
        buf[l] = 0;
        n[i] = (f32)atof(buf);
    }
}

/* the script's commands in order (`;` between them); how many failed */
internal int script_run(App *a, String8 script) {
    int fails = 0;
    while (script.size) {
        String8 line = Str8Trim(Str8Eat(&script, ';'));
        if (!line.size)
            continue;
        ScriptArgs args = { .a = a };
        args.rest = line;
        String8 word = Str8Eat(&args.rest, ' ');
        args.rest = Str8Trim(args.rest);
        script_numbers(args.rest, args.n);

        draw(a); /* so that sizes and hot spots are those of this state */
        if (fetch_seen(a))
            draw(a);                    /* with the texts it lacked (a project elsewhere) */
        SDL_RenderPresent(a->renderer); /* as a window would: else the renderer keeps every frame's work queued */

        u32 c = 0;
        while (c < ArrayCount(script_cmds) && !Str8Match(word, Str8C(script_cmds[c].word)))
            c++;
        if (c == ArrayCount(script_cmds)) {
            fails += !sc_fail("unknown command", word);
            continue;
        }
        u32 flags = script_cmds[c].flags;
        if (!a->tab->proj && !(flags & Sc_NoProject)) {
            fprintf(stderr, "script: %.*s needs a project (open DIR)\n", Str8Expand(word));
            fails++;
            continue;
        }
        fails += !script_cmds[c].fn(&args);
        hand_over(a);
        view_step(a->tab);
        if (a->tab->proj && View_Glides(a->tab->view))
            draw(a); /* (a glide begins with the frame after the wheel, and ends with the next) */
        if (!(flags & Sc_OwnClock))
            a->clock += 1.0; /* animations end */
    }
    return fails;
}
