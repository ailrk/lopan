/* ---- a project on another machine (docs/remote.md) ----
 *
 * lopan runs there, next to the files (`lopan serve`), and the window here
 * talks to it through any program that joins a stdin and a stdout to that
 * machine: ssh, tssh, docker exec -i, kubectl exec -i, wsl. The project's
 * work (listing, parsing, matching, git, edits) is done there; the window
 * asks for the index, a file's text and colours, its changes, and sends
 * the edits. What lopan keeps about the map (layout, labels, pins) stays
 * here, in a directory of this machine's own for that remote project.
 *
 * Each message, both ways, is a word and what goes with it:
 *
 *   WORD \t SIZE \n  SIZE bytes
 *
 * Fields in what goes with it are separated by tabs and escaped as in the
 * index format. The window asks, lopan there answers `ok` or `no` (and
 * why); one question at a time. */

#define REMOTE_PROTOCOL 1

/* one end of the conversation: reading is buffered, writing is not */
typedef struct {
    i32 fd;
    usize at, len;
    u8 buf[1 << 16];
} Wire;

internal b32 wire_fill(Wire *w) {
    if (w->at < w->len)
        return b_true;
    isize n = OS_ReadSome(w->fd, w->buf, sizeof(w->buf));
    if (n <= 0)
        return b_false;
    w->at = 0;
    w->len = (usize)n;
    return b_true;
}

/* the next message: its word and what goes with it (in `arena`) */
internal b32 wire_read(Wire *w, Arena *arena, String8 *word, String8 *body) {
    /* the header: WORD \t SIZE \n */
    char head[256];
    usize n = 0;
    for (;;) {
        if (!wire_fill(w))
            return b_false;
        u8 c = w->buf[w->at++];
        if (c == '\n')
            break;
        if (n + 1 >= sizeof(head))
            return b_false; /* not one of ours */
        head[n++] = (char)c;
    }
    String8 line = Str8(head, n);
    String8 got_word = Str8Eat(&line, '\t');
    u64 size = Str8ToU64(line, 10);

    /* what goes with it: what is buffered first, then straight from the pipe */
    u8 *bytes = PushArrayNoZero(arena, u8, size + 1);
    u64 have = 0;
    while (have < size) {
        if (w->at < w->len) {
            usize take = (usize)Min((u64)(w->len - w->at), size - have);
            MemCopy(bytes + have, w->buf + w->at, take);
            w->at += take;
            have += take;
            continue;
        }
        isize got = OS_ReadSome(w->fd, bytes + have, (usize)Min(size - have, (u64)1 << 30));
        if (got <= 0)
            return b_false;
        have += (u64)got;
    }
    bytes[size] = 0;
    *word = Str8Copy(arena, got_word);
    *body = Str8(bytes, size);
    return b_true;
}

internal void wire_write(i32 fd, String8 word, String8 body) {
    char head[96];
    int n = snprintf(head, sizeof(head), "%.*s\t%llu\n", Str8Expand(word), (unsigned long long)body.size);
    OS_WriteAll(fd, Str8(head, n));
    OS_WriteAll(fd, body);
}

/* the fields of a body (unescaped, in `arena`); how many there were */
internal u32 wire_fields(Arena *arena, String8 body, String8 *out, u32 max) {
    u32 n = 0;
    while (n < max && (body.size || n == 0)) {
        out[n++] = Str8Unescape(arena, Str8Eat(&body, '\t'));
        if (!body.size)
            break;
    }
    for (u32 i = n; i < max; i++)
        out[i] = Str8(0, 0);
    return n;
}

internal void out_fields(Out *o, String8 *fields, u32 count) {
    for (u32 i = 0; i < count; i++) {
        if (i)
            OutStr(o, Str8Lit("\t"));
        OutField(o, fields[i]);
    }
}

/* ---- there: lopan serve ---- */

/* one question answered: into `o`, and the word to answer with */
internal String8 serve_one(Project **pp, Arena *arena, String8 word, String8 body, Out *o) {
    Project *p = *pp;
    String8 f[4];

    if (Str8Match(word, Str8Lit("open"))) {
        /* open DIR GRAIN: ok ROOT NAME PROTOCOL FRONTENDS MISSING */
        wire_fields(arena, body, f, 2);
        if (p)
            Proj_Close(p);
        *pp = p = Proj_Open(f[0], f[1], Proj_Quiet);
        if (!p) {
            OutF(o, "%.*s is not a directory there", Str8Expand(f[0]));
            return Str8Lit("no");
        }
        Proj_KeepRunning(p);
        String8 answer[5] = { p->root, p->name, Str8F(arena, "%u", REMOTE_PROTOCOL),
                              Str8F(arena, "%u", Proj_FrontendCount(p)), Proj_Missing(p, arena) };
        out_fields(o, answer, 5);
        return Str8Lit("ok");
    }
    if (!p) {
        OutStr(o, Str8Lit("no project open (ask `open` first)"));
        return Str8Lit("no");
    }

    if (Str8Match(word, Str8Lit("changed"))) {
        OutStr(o, Proj_Changed(p) ? Str8Lit("1") : Str8Lit("0"));
    } else if (Str8Match(word, Str8Lit("touch"))) {
        Proj_Touch(p);
    } else if (Str8Match(word, Str8Lit("refresh"))) {
        /* refresh: CHANGED MS PARSED */
        b32 changed = Proj_Refresh(p);
        OutF(o, "%u\t%llu\t%u", changed ? 1 : 0, (unsigned long long)Proj_LastMs(p), Proj_LastParsed(p));
    } else if (Str8Match(word, Str8Lit("index"))) {
        Index *ix = Idx_Make();
        Proj_Index(p, ix);
        Idx_Write(ix, o, Idx_Nodes | Idx_Edges | Idx_Attrs | Idx_Refs);
        Idx_Release(ix);
    } else if (Str8Match(word, Str8Lit("text"))) {
        wire_fields(arena, body, f, 1);
        OutStr(o, Proj_Text(p, f[0]));
    } else if (Str8Match(word, Str8Lit("paint"))) {
        /* a line each: LINE COL LEN CLASS */
        wire_fields(arena, body, f, 1);
        u32 count = 0;
        Paint *paints = Proj_Paint(p, f[0], &count);
        for (u32 i = 0; i < count; i++)
            OutF(o, "%u\t%u\t%u\t%u\n", paints[i].line, paints[i].col, paints[i].len, paints[i].cls);
    } else if (Str8Match(word, Str8Lit("hunks"))) {
        /* a line each: LINE0 LINE1 ONLY_REMOVED OLD */
        wire_fields(arena, body, f, 1);
        u32 count = 0;
        ProjHunk *hunks = Proj_Hunks(p, arena, f[0], &count);
        for (u32 i = 0; i < count; i++) {
            OutF(o, "%u\t%u\t%u\t", hunks[i].line0, hunks[i].line1, hunks[i].only_removed ? 1 : 0);
            OutField(o, hunks[i].old);
            OutStr(o, Str8Lit("\n"));
        }
    } else if (Str8Match(word, Str8Lit("edit"))) {
        /* edit OP: DONE UNDO MESSAGE NOW */
        Index *ix = Idx_Make();
        Proj_Index(p, ix);
        Out undo = OutMake(), message = OutMake(), now = OutMake();
        b32 done = Edit_Apply(p, ix, body, &undo, &message, &now);
        String8 answer[4] = { done ? Str8Lit("1") : Str8Lit("0"), OutString(&undo), OutString(&message),
                              OutString(&now) };
        out_fields(o, answer, 4);
        ArenaRelease(undo.arena);
        ArenaRelease(message.arena);
        ArenaRelease(now.arena);
        Idx_Release(ix);
    } else {
        OutF(o, "lopan here does not know `%.*s` (protocol %u)", Str8Expand(word), REMOTE_PROTOCOL);
        return Str8Lit("no");
    }
    return Str8Lit("ok");
}

/* Answer questions on stdin, on stdout, until stdin ends or `quit`.
 * Nothing else may write to stdout meanwhile. */
void Proj_Serve(void) {
    Wire *in = (Wire *)calloc(1, sizeof(Wire));
    in->fd = OS_STDIN;
    Project *p = 0;
    for (;;) {
        ArenaTemp t = ScratchGet(0, 0);
        String8 word, body;
        if (!wire_read(in, t.arena, &word, &body) || Str8Match(word, Str8Lit("quit"))) {
            ScratchRelease(t);
            break;
        }
        Out o = OutMake();
        String8 answer = serve_one(&p, t.arena, word, body, &o);
        wire_write(OS_STDOUT, answer, OutString(&o));
        ArenaRelease(o.arena);
        ScratchRelease(t);
    }
    Proj_Close(p);
    free(in);
}

/* ---- here: the window's side ---- */

typedef struct Remote {
    OS_Proc proc;
    Wire wire;
    String8 name, via, dir; /* its name (remote.NAME), how it is reached, and the directory there */
    u32 frontends;
    String8 missing;
    /* what was asked already, until the next refresh that changes something */
    Arena *kept;
    String8 index; /* empty: ask again */
    u32 file_count;
    struct RemoteFile {
        String8 path, text;
        Paint *paints;
        u32 paint_count;
        b32 has_text, has_paints;
    } *files;
    u32 file_cap;
    u64 asked_ms; /* when it was last asked whether anything changed */
    b32 changed, dead;
    String8 flags; /* what it says of itself in its answer to open: words (Proj_SourceSays) */
} Remote;

/* ask, and wait for the answer. False if it says no (`answer` says why)
 * or is gone (then it stays gone) */
internal b32 remote_ask(Remote *r, Arena *arena, char const *word, String8 body, String8 *answer) {
    *answer = Str8(0, 0);
    if (r->dead) {
        *answer = Str8Lit("the connection is gone");
        return b_false;
    }
    wire_write(r->proc.in, Str8C(word), body);
    String8 got;
    if (!wire_read(&r->wire, arena, &got, answer)) {
        r->dead = b_true;
        *answer = Str8Lit("the connection is gone");
        return b_false;
    }
    return Str8Match(got, Str8Lit("ok"));
}

internal String8 one_field(Arena *arena, String8 s) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutField(&o, s);
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* what was asked of a file before (made if not) */
internal struct RemoteFile *remote_file(Remote *r, String8 path) {
    for (u32 i = 0; i < r->file_count; i++)
        if (Str8Match(r->files[i].path, path))
            return &r->files[i];
    if (r->file_count == r->file_cap) {
        u32 cap = r->file_cap ? r->file_cap * 2 : 64;
        struct RemoteFile *files = PushArray(r->kept, struct RemoteFile, cap);
        if (r->file_count)
            MemCopy(files, r->files, sizeof(*files) * r->file_count);
        r->files = files;
        r->file_cap = cap;
    }
    struct RemoteFile *f = &r->files[r->file_count++];
    MemZero(f, sizeof(*f));
    f->path = Str8Copy(r->kept, path);
    return f;
}

/* what was asked before is out of date */
internal void remote_forget(Remote *r) {
    ArenaClear(r->kept);
    r->index = Str8(0, 0);
    r->files = 0;
    r->file_count = r->file_cap = 0;
}

b32 Proj_IsRemote(Project *p) {
    return p && p->remote;
}

/* does the source say this of itself (a word of the flags in its answer to open) */
b32 Proj_SourceSays(Project *p, char const *flag) {
    if (!p || !p->remote)
        return b_false;
    for (String8 said = p->remote->flags; said.size;) {
        String8 word = Str8Eat(&said, ' ');
        if (Str8Match(word, Str8C(flag)))
            return b_true;
    }
    return b_false;
}

b32 Proj_LayoutGiven(Project *p) {
    return Proj_SourceSays(p, "layout-given");
}

/* Is this place on another machine? `name:path`, where name is a remote
 * the settings describe (remote.NAME), or a host ssh reaches as it is
 * (`host:path`, `user@host:path`). Not a Windows drive (C:\x), nor a
 * local path with a colon further on. *name and *dir: the two parts
 * (either may be 0), slices of `place`. */
b32 Proj_PlaceIsRemote(String8 place, String8 *name, String8 *dir) {
    usize colon = Str8FindByte(place, ':');
    if (colon == STR8_NOT_FOUND || colon == 0)
        return b_false;
    String8 host = Str8Prefix(place, colon);
    if (host.size == 1)
        return b_false; /* C:\ or C:/ */
    if (Str8FindByte(host, '/') != STR8_NOT_FOUND || Str8FindByte(host, '\\') != STR8_NOT_FOUND)
        return b_false;
    if (name)
        *name = host;
    if (dir) {
        *dir = Str8Skip(place, colon + 1);
        if (!dir->size)
            *dir = Str8Lit("."); /* host: alone is the home directory there */
    }
    return b_true;
}

/* one of a remote's settings: remote.NAME, or remote.NAME.WHAT; empty if not set */
String8 Proj_RemoteSetting(Arena *arena, String8 name, char const *what) {
    String8 key =
        what ? Str8F(arena, "remote.%.*s.%s", Str8Expand(name), what) : Str8F(arena, "remote.%.*s", Str8Expand(name));
    return Settings_Get((char const *)key.str);
}

/* where this machine keeps what it has of a remote project: the root the
 * rest of lopan sees (its saved layout, labels, an export, the inbox) */
internal String8 remote_home(Arena *arena, String8 remote, String8 root, String8 name) {
    String8 state = OS_UserDir(arena, OS_Dir_State);
    if (!state.size)
        state = Str8Lit(".");
    /* by the remote's name, not its command: reached another way (tssh for
     * ssh), it is the same project with the same map */
    String8 key = HashToHex(arena, HashBytes(Str8Cat3(arena, remote, Str8Lit("\n"), root)));
    String8 home =
        Str8F(arena, "%.*s/lopan/remote/%.*s-%.*s", Str8Expand(state), Str8Expand(name), 12, (char *)key.str);
    OS_MakeDirs(home);
    return home;
}

/* Open the project in `dir` on the remote `name`. It is reached by the
 * command in remote.NAME (a command the shell reads: `ssh host`, `docker
 * exec -i box`), else `ssh NAME`; lopan there is remote.NAME.lopan, else
 * `lopan` on its PATH. 0 if not; *error says why. */
Project *Proj_OpenRemote(String8 name, String8 dir, String8 grain, u32 flags, Arena *arena, String8 *error) {
    *error = Str8(0, 0);
    String8 via = Proj_RemoteSetting(arena, name, 0);
    if (!via.size)
        via = Str8F(arena, "ssh %.*s", Str8Expand(name));
    String8 lopan = Proj_RemoteSetting(arena, name, "lopan");
    if (!lopan.size)
        lopan = Str8Lit("lopan");
    Remote *r = (Remote *)calloc(1, sizeof(Remote));
    r->kept = ArenaAlloc(GB(16));
    String8 command = Str8F(arena, "%.*s %.*s serve", Str8Expand(via), Str8Expand(lopan));
    String8 argv[3] = { Str8Lit("sh"), Str8Lit("-c"), command };
    /* its stderr is the terminal's: ssh may ask for a password there */
    r->proc = OS_ProcStart(argv, 3, Str8(0, 0), b_false);
    r->wire.fd = r->proc.out;
    if (!r->proc.pid) {
        *error = Str8F(arena, "could not run: %.*s", Str8Expand(command));
        ArenaRelease(r->kept);
        free(r);
        return 0;
    }

    String8 ask[2] = { dir, grain }, answer;
    Out o = OutMake();
    out_fields(&o, ask, 2);
    b32 opened = remote_ask(r, arena, "open", OutString(&o), &answer);
    ArenaRelease(o.arena);
    String8 f[6]; /* ROOT NAME PROTOCOL FRONTENDS MISSING [FLAGS] */
    if (opened)
        wire_fields(arena, answer, f, 6);
    if (opened && Str8ToU64(f[2], 10) != REMOTE_PROTOCOL) {
        answer = Str8F(arena, "lopan there speaks protocol %.*s, this one %u: the same version is needed",
                       Str8Expand(f[2]), REMOTE_PROTOCOL);
        opened = b_false;
    }
    if (!opened) {
        i32 code = OS_ProcStop(&r->proc);
        if (!r->dead) {
            *error = Str8Copy(arena, answer);
        } else if (code == 127) {
            /* the shell there (or here) found no such command: an ssh
             * command does not get the login PATH, so a full path is surest */
            *error = Str8F(arena,
                           "`%.*s` was not found on %.*s: set remote.%.*s.lopan to its full path there "
                           "(docs/remote.md)",
                           Str8Expand(lopan), Str8Expand(name), Str8Expand(name));
        } else {
            *error = Str8F(arena, "no lopan answered through `%.*s` (exit %d)", Str8Expand(command), code);
        }
        ArenaRelease(r->kept);
        free(r);
        return 0;
    }

    Arena *parena = ArenaAlloc(GB(64));
    Project *p = PushStruct(parena, Project);
    p->arena = parena;
    p->file_arena = ArenaAlloc(MB(1));
    p->remote = r;
    r->name = Str8Copy(parena, name);
    r->via = Str8Copy(parena, via);
    r->dir = Str8Copy(parena, f[0]);
    r->frontends = (u32)Str8ToU64(f[3], 10);
    r->missing = Str8Copy(parena, f[4]);
    r->flags = Str8Copy(parena, f[5]);
    p->name = Str8Copy(parena, f[1]);
    p->root = remote_home(parena, name, f[0], f[1]);
    p->grain = Str8Copy(parena, grain);
    p->file_grain = Str8Match(grain, Str8Lit("file"));
    p->iface_grain = Str8Match(grain, Str8Lit("interface"));
    p->quiet = (flags & Proj_Quiet) != 0;
    p->home = Lopan_Home(parena);
    r->changed = b_false;
    r->asked_ms = OS_NowMs();
    return p;
}

/* the remote's name and the directory there: "name\tdir"; empty for a local one */
String8 Proj_RemotePlace(Project *p, Arena *arena) {
    if (!Proj_IsRemote(p))
        return Str8(0, 0);
    return Str8F(arena, "%.*s\t%.*s", Str8Expand(p->remote->name), Str8Expand(p->remote->dir));
}

internal void remote_close(Remote *r) {
    if (!r->dead)
        wire_write(r->proc.in, Str8Lit("quit"), Str8(0, 0));
    OS_ProcStop(&r->proc);
    ArenaRelease(r->kept);
    free(r);
}

internal b32 remote_changed(Project *p) {
    Remote *r = p->remote;
    if (p->hinted || r->changed)
        return b_true;
    /* asked at most every half second: each question crosses the network */
    u64 now = OS_NowMs();
    if (now - r->asked_ms < 500)
        return b_false;
    r->asked_ms = now;
    ArenaTemp t = ScratchGet(0, 0);
    String8 answer;
    r->changed = remote_ask(r, t.arena, "changed", Str8(0, 0), &answer) && Str8Match(answer, Str8Lit("1"));
    ScratchRelease(t);
    return r->changed;
}

internal b32 remote_refresh(Project *p) {
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(0, 0);
    String8 answer, f[3];
    b32 changed = b_false;
    if (remote_ask(r, t.arena, "refresh", Str8(0, 0), &answer)) {
        wire_fields(t.arena, answer, f, 3);
        changed = Str8Match(f[0], Str8Lit("1"));
        p->last_ms = Str8ToU64(f[1], 10);
        p->last_parsed = (u32)Str8ToU64(f[2], 10);
    }
    ScratchRelease(t);
    r->changed = p->hinted = b_false;
    if (changed)
        remote_forget(r);
    return changed;
}

internal void remote_index(Project *p, Index *ix) {
    Remote *r = p->remote;
    if (!r->index.size) {
        String8 answer;
        if (remote_ask(r, r->kept, "index", Str8(0, 0), &answer))
            r->index = answer;
    }
    if (r->index.size) {
        Idx_Parse(ix, r->index, Str8Lit("the remote project"));
        Idx_Link(ix);
    } else {
        /* gone: the root alone, so there is still a map to show */
        Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), p->name, Str8(0, 0), 0, 0);
        Idx_Link(ix);
    }
}

internal String8 remote_text(Project *p, String8 path) {
    Remote *r = p->remote;
    struct RemoteFile *f = remote_file(r, path);
    if (!f->has_text) {
        String8 answer;
        ArenaTemp t = ScratchGet(&r->kept, 1);
        if (remote_ask(r, r->kept, "text", one_field(t.arena, path), &answer))
            f->text = answer;
        ScratchRelease(t);
        f->has_text = b_true;
    }
    return f->text;
}

internal Paint *remote_paint(Project *p, String8 path, u32 *count) {
    Remote *r = p->remote;
    struct RemoteFile *f = remote_file(r, path);
    if (!f->has_paints) {
        ArenaTemp t = ScratchGet(&r->kept, 1);
        String8 answer;
        if (remote_ask(r, t.arena, "paint", one_field(t.arena, path), &answer)) {
            u32 lines = 0;
            for (usize i = 0; i < answer.size; i++)
                lines += answer.str[i] == '\n';
            f->paints = PushArray(r->kept, Paint, lines + 1);
            while (answer.size) {
                String8 line = Str8Eat(&answer, '\n');
                Paint *one = &f->paints[f->paint_count++];
                one->line = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
                one->col = (u16)Str8ToU64(Str8Eat(&line, '\t'), 10);
                one->len = (u16)Str8ToU64(Str8Eat(&line, '\t'), 10);
                one->cls = (u8)Str8ToU64(line, 10);
            }
        }
        ScratchRelease(t);
        f->has_paints = b_true;
    }
    *count = f->paint_count;
    return f->paints;
}

internal ProjHunk *remote_hunks(Project *p, Arena *arena, String8 path, u32 *count) {
    Remote *r = p->remote;
    *count = 0;
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 answer;
    ProjHunk *hunks = 0;
    if (remote_ask(r, t.arena, "hunks", one_field(t.arena, path), &answer)) {
        u32 lines = 0;
        for (usize i = 0; i < answer.size; i++)
            lines += answer.str[i] == '\n';
        hunks = PushArray(arena, ProjHunk, lines + 1);
        while (answer.size) {
            String8 line = Str8Eat(&answer, '\n');
            ProjHunk *h = &hunks[(*count)++];
            h->line0 = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
            h->line1 = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
            h->only_removed = Str8Match(Str8Eat(&line, '\t'), Str8Lit("1"));
            String8 old = Str8Unescape(arena, line);
            h->old = old;
        }
    }
    ScratchRelease(t);
    return hunks;
}

/* Edit_Apply for a remote project: the edit is made there */
b32 Proj_RemoteEdit(Project *p, String8 op, Out *undo, Out *message, Out *now) {
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(0, 0);
    String8 answer, f[4];
    b32 done = b_false;
    if (remote_ask(r, t.arena, "edit", op, &answer)) {
        wire_fields(t.arena, answer, f, 4);
        done = Str8Match(f[0], Str8Lit("1"));
        OutStr(undo, f[1]);
        OutStr(message, f[2]);
        if (now)
            OutStr(now, f[3]);
    } else {
        OutStr(message, answer);
    }
    ScratchRelease(t);
    r->changed = b_true; /* the caller refreshes */
    return done;
}
