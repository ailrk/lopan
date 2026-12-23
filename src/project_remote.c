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

/* ---- what changed, node by node (index-delta) ----
 *
 * Every record of an index belongs to one node: n, a, b and l to the node
 * they name, e and r to their source. A delta names the nodes whose
 * records changed (`node ID`) or are gone (`drop ID`), then the records
 * of the changed ones; the window drops those nodes' old records, adds the
 * new ones, and has the index as it is now. */

/* the node a record belongs to, as written (escaped); empty for the header */
internal String8 record_owner(String8 line) {
    String8 rest = line;
    String8 tag = Str8Eat(&rest, '\t');
    if (tag.size != 1)
        return Str8(0, 0);
    switch (tag.str[0]) {
    case 'n':
    case 'a':
    case 'b':
    case 'l':
        return Str8Eat(&rest, '\t');
    case 'e':
    case 'r':
        Str8Eat(&rest, '\t');
        return Str8Eat(&rest, '\t');
    }
    return Str8(0, 0);
}

/* nodes by their id as written, each with a number (a hash of its records) */
typedef struct {
    String8 *keys;
    u64 *vals;
    u8 *used;
    u32 cap;
} Owners;

internal void owners_make(Owners *t, Arena *arena, u32 expect) {
    t->cap = 64;
    while (t->cap < expect * 2 + 16)
        t->cap *= 2;
    t->keys = PushArray(arena, String8, t->cap);
    t->vals = PushArray(arena, u64, t->cap);
    t->used = PushArray(arena, u8, t->cap);
}

/* its number; made (with `fresh`, the key copied into `arena`) when `arena` is given; 0 if absent */
internal u64 *owners_at(Owners *t, Arena *arena, String8 key, u64 fresh) {
    if (!t->cap)
        return 0;
    u32 at = (u32)(Str8Hash(key) & (t->cap - 1));
    while (t->used[at]) {
        if (Str8Match(t->keys[at], key))
            return &t->vals[at];
        at = (at + 1) & (t->cap - 1);
    }
    if (!arena)
        return 0;
    t->used[at] = 1;
    t->keys[at] = Str8Copy(arena, key);
    t->vals[at] = fresh;
    return &t->vals[at];
}

internal u32 count_lines(String8 text) {
    u32 n = 0;
    for (usize i = 0; i < text.size; i++)
        n += text.str[i] == '\n';
    return n + 1;
}

#define FNV_START 1469598103934665603ull

internal u64 fnv_line(u64 h, String8 line) {
    for (usize i = 0; i < line.size; i++)
        h = (h ^ line.str[i]) * 1099511628211ull;
    return (h ^ '\n') * 1099511628211ull;
}

/* ---- there: lopan serve ---- */

/* what lopan serve remembers between questions */
typedef struct {
    Project *p;
    Arena *owners_arena; /* the owners of the index as last sent */
    Owners owners;
    u64 version; /* of the index as last sent; 0: none sent */
} Serving;

internal int cmp_mark(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(*(String8 const *)a, *(String8 const *)b);
}

/* index-delta HAVE: the index, whole (`full V`) or, when the window has
 * version HAVE of it, what changed since (`delta HAVE V`) */
internal void serve_index_delta(Serving *st, String8 have, Out *o) {
    Index *ix = Idx_Make();
    Proj_Index(st->p, ix);
    Out full = OutMake();
    Idx_Write(ix, &full, Idx_Nodes | Idx_Edges | Idx_Attrs | Idx_Refs);
    Idx_Release(ix);
    String8 text = OutString(&full);

    /* each node's records, as one number */
    Arena *next = ArenaAlloc(GB(1));
    Owners now = { 0 };
    owners_make(&now, next, count_lines(text));
    for (String8 rest = text; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        if (Str8HasPrefix(line, Str8Lit("lopan\t")))
            continue;
        u64 *h = owners_at(&now, next, record_owner(line), FNV_START);
        *h = fnv_line(*h, line);
    }

    b32 can_delta = st->version && Str8ToU64(have, 10) == st->version && have.size;
    if (!can_delta) {
        st->version++;
        OutF(o, "full %llu\n", (unsigned long long)st->version);
        OutStr(o, text);
    } else {
        /* the nodes that changed or are new, and those gone: in name order,
         * the same on every machine (a table's order is not) */
        ArenaTemp mt = ScratchGet(&next, 1);
        String8 *mark = PushArrayNoZero(mt.arena, String8, now.cap + st->owners.cap + 1);
        u32 mark_count = 0;
        for (u32 i = 0; i < now.cap; i++) {
            if (!now.used[i])
                continue;
            u64 *was = owners_at(&st->owners, 0, now.keys[i], 0);
            if (!was || *was != now.vals[i])
                mark[mark_count++] = Str8F(mt.arena, "node\t%.*s", Str8Expand(now.keys[i]));
        }
        for (u32 i = 0; i < st->owners.cap; i++) {
            if (st->owners.used[i] && !owners_at(&now, 0, st->owners.keys[i], 0))
                mark[mark_count++] = Str8F(mt.arena, "drop\t%.*s", Str8Expand(st->owners.keys[i]));
        }
        Sort(mark, mark_count, sizeof(String8), cmp_mark, 0);
        Out marks = OutMake(), records = OutMake();
        b32 any = mark_count > 0;
        for (u32 i = 0; i < mark_count; i++) {
            OutStr(&marks, mark[i]);
            OutStr(&marks, Str8Lit("\n"));
        }
        ScratchRelease(mt);
        /* the records of the changed ones */
        for (String8 rest = text; rest.size && any;) {
            String8 line = Str8Eat(&rest, '\n');
            if (Str8HasPrefix(line, Str8Lit("lopan\t")))
                continue;
            String8 owner = record_owner(line);
            u64 *was = owners_at(&st->owners, 0, owner, 0);
            if (!was || *was != *owners_at(&now, 0, owner, 0)) {
                OutStr(&records, line);
                OutStr(&records, Str8Lit("\n"));
            }
        }
        u64 from = st->version;
        if (any)
            st->version++;
        OutF(o, "delta %llu %llu\n", (unsigned long long)from, (unsigned long long)st->version);
        OutStr(o, OutString(&marks));
        OutStr(o, OutString(&records));
        ArenaRelease(marks.arena);
        ArenaRelease(records.arena);
    }
    if (st->owners_arena)
        ArenaRelease(st->owners_arena);
    st->owners_arena = next;
    st->owners = now;
    ArenaRelease(full.arena);
}

/* a file's colours, a line each: LINE COL LEN CLASS */
internal void serve_paints(Project *p, String8 path, Out *o) {
    u32 count = 0;
    Paint *paints = Proj_Paint(p, path, &count);
    for (u32 i = 0; i < count; i++)
        OutF(o, "%u\t%u\t%u\t%u\n", paints[i].line, paints[i].col, paints[i].len, paints[i].cls);
}

/* a file's changes, a line each: LINE0 LINE1 ONLY_REMOVED OLD */
internal void serve_hunks(Project *p, Arena *arena, String8 path, Out *o) {
    u32 count = 0;
    ProjHunk *hunks = Proj_Hunks(p, arena, path, &count);
    for (u32 i = 0; i < count; i++) {
        OutF(o, "%u\t%u\t%u\t", hunks[i].line0, hunks[i].line1, hunks[i].only_removed ? 1 : 0);
        OutField(o, hunks[i].old);
        OutStr(o, Str8Lit("\n"));
    }
}

/* one question answered: into `o`, and the word to answer with */
internal String8 serve_one(Serving *st, Arena *arena, String8 word, String8 body, Out *o) {
    Project **pp = &st->p;
    Project *p = *pp;
    String8 f[4];

    if (Str8Match(word, Str8Lit("open"))) {
        /* open DIR GRAIN: ok ROOT NAME PROTOCOL FRONTENDS MISSING */
        wire_fields(arena, body, f, 2);
        if (p)
            Proj_Close(p);
        *pp = p = Proj_Open(f[0], f[1], Proj_Quiet);
        st->version = 0; /* another project: the next index is whole */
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
    } else if (Str8Match(word, Str8Lit("grain"))) {
        /* grain NAME: the same project, cut another way, on this connection */
        wire_fields(arena, body, f, 1);
        Project *q = Proj_Open(p->root, f[0], Proj_Quiet);
        if (!q) {
            OutStr(o, Str8Lit("the project could not be opened again"));
            return Str8Lit("no");
        }
        Proj_KeepRunning(q);
        Proj_Close(p);
        *pp = q;
        st->version = 0; /* another index: the next is whole */
    } else if (Str8Match(word, Str8Lit("index-delta"))) {
        serve_index_delta(st, body, o);
    } else if (Str8Match(word, Str8Lit("text"))) {
        wire_fields(arena, body, f, 1);
        OutStr(o, Proj_Text(p, f[0]));
    } else if (Str8Match(word, Str8Lit("paint"))) {
        wire_fields(arena, body, f, 1);
        serve_paints(p, f[0], o);
    } else if (Str8Match(word, Str8Lit("hunks"))) {
        wire_fields(arena, body, f, 1);
        serve_hunks(p, arena, f[0], o);
    } else if (Str8Match(word, Str8Lit("file"))) {
        /* file ID: text, colours and changes in one: their sizes on a line, then each */
        wire_fields(arena, body, f, 1);
        String8 text = Proj_Text(p, f[0]);
        Out paints = OutMake(), hunks = OutMake();
        serve_paints(p, f[0], &paints);
        serve_hunks(p, arena, f[0], &hunks);
        OutF(o, "%llu %llu %llu\n", (unsigned long long)text.size, (unsigned long long)OutString(&paints).size,
             (unsigned long long)OutString(&hunks).size);
        OutStr(o, text);
        OutStr(o, OutString(&paints));
        OutStr(o, OutString(&hunks));
        ArenaRelease(paints.arena);
        ArenaRelease(hunks.arena);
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
    Serving st = { 0 };
    for (;;) {
        ArenaTemp t = ScratchGet(0, 0);
        String8 word, body;
        if (!wire_read(in, t.arena, &word, &body) || Str8Match(word, Str8Lit("quit"))) {
            ScratchRelease(t);
            break;
        }
        Out o = OutMake();
        String8 answer = serve_one(&st, t.arena, word, body, &o);
        wire_write(OS_STDOUT, answer, OutString(&o));
        ArenaRelease(o.arena);
        ScratchRelease(t);
    }
    Proj_Close(st.p);
    if (st.owners_arena)
        ArenaRelease(st.owners_arena);
    free(in);
}

/* ---- here: the window's side ---- */

typedef struct Remote {
    OS_Proc proc;
    Wire wire;
    String8 name, via, dir; /* its name (remote.NAME), how it is reached, and the directory there */
    u32 frontends;
    String8 missing;
    /* the texts and colours asked already: kept while their node's records stay the same */
    Arena *kept;
    /* the index as it was last sent, whole (in an arena of its own), its
     * version (index-delta), and whether it is out of date */
    Arena *index_arena;
    String8 index;
    u64 version;
    b32 index_stale, no_delta; /* no_delta: the source does not know index-delta: whole each time */
    b32 no_file;               /* the source does not know `file`: text, paint and hunks asked apart */
    String8 view_sent;         /* the last view told (wants-view), to tell only a change */
    Arena *view_arena;
    /* one-look: what the source said after a refresh answer, until the window takes it */
    Arena *news_arena;
    String8 news;
    /* the nodes the last delta brought into sight (shown): not changes, the
     * window is told (Proj_Shown); their ids, a line each */
    Arena *shown_arena;
    String8 shown;
    u32 file_count;
    struct RemoteFile {
        String8 path, text, hunks; /* hunks: as the source said them */
        Paint *paints;
        u32 paint_count;
        b32 has_text, has_paints, has_hunks;
    } *files;
    u32 file_cap;
    u64 asked_ms; /* when it was last asked whether anything changed */
    b32 changed, dead;
    String8 flags;  /* what it says of itself in its answer to open: words (Proj_SourceSays) */
    String8 grains; /* the grains it offers, words; empty: lopan's own */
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

/* the texts and colours asked before are all out of date */
internal void remote_forget(Remote *r) {
    ArenaClear(r->kept);
    r->files = 0;
    r->file_count = r->file_cap = 0;
}

/* one file's text and colours are out of date (its node's records changed) */
internal void remote_forget_file(Remote *r, String8 path) {
    for (u32 i = 0; i < r->file_count; i++) {
        if (Str8Match(r->files[i].path, path)) {
            r->files[i].has_text = r->files[i].has_paints = r->files[i].has_hunks = b_false;
            r->files[i].paint_count = 0;
        }
    }
}

/* the index, whole, as it is now: in a fresh arena */
internal void remote_index_set(Remote *r, String8 text) {
    Arena *next = ArenaAlloc(GB(16));
    String8 copy = Str8Copy(next, text);
    if (r->index_arena)
        ArenaRelease(r->index_arena);
    r->index_arena = next;
    r->index = copy;
}

/* a delta on the index: the old records of the nodes it names go, its own come */
internal void remote_index_apply(Remote *r, String8 delta) {
    ArenaTemp t = ScratchGet(0, 0);
    Owners gone = { 0 };
    owners_make(&gone, t.arena, count_lines(delta));
    Out shown = OutMake();
    for (String8 rest = delta; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        String8 mark = Str8Eat(&line, '\t');
        /* node and shown bring a node's records anew, drop and hidden take them
         * away; shown and hidden only into or out of sight, which is no change */
        b32 known = Str8Match(mark, Str8Lit("node")) || Str8Match(mark, Str8Lit("drop")) ||
                    Str8Match(mark, Str8Lit("shown")) || Str8Match(mark, Str8Lit("hidden"));
        if (!known || !line.size)
            continue;
        owners_at(&gone, t.arena, line, 0);
        String8 id = Str8Unescape(t.arena, line);
        remote_forget_file(r, id); /* its text is asked again */
        if (Str8Match(mark, Str8Lit("shown"))) {
            OutStr(&shown, id);
            OutStr(&shown, Str8Lit("\n"));
        }
    }
    if (!r->shown_arena)
        r->shown_arena = ArenaAlloc(GB(1));
    ArenaClear(r->shown_arena);
    r->shown = Str8Copy(r->shown_arena, OutString(&shown));
    ArenaRelease(shown.arena);
    Out o = OutMake();
    OutStr(&o, Str8Lit("lopan\t1\n"));
    for (String8 rest = r->index; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        if (!line.size || Str8HasPrefix(line, Str8Lit("lopan\t")) || owners_at(&gone, 0, record_owner(line), 0))
            continue;
        OutStr(&o, line);
        OutStr(&o, Str8Lit("\n"));
    }
    for (String8 rest = delta; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        b32 mark = Str8HasPrefix(line, Str8Lit("node\t")) || Str8HasPrefix(line, Str8Lit("drop\t")) ||
                   Str8HasPrefix(line, Str8Lit("shown\t")) || Str8HasPrefix(line, Str8Lit("hidden\t")) ||
                   Str8HasPrefix(line, Str8Lit("t\t")); /* a file's text, not the index's */
        if (!line.size || mark)
            continue;
        OutStr(&o, line);
        OutStr(&o, Str8Lit("\n"));
    }
    remote_index_set(r, OutString(&o));
    ArenaRelease(o.arena);
    ScratchRelease(t);
}

internal String8 remote_take_files(Remote *r, Arena *arena, String8 text);

/* the index as it is now: what changed since the version held (index-delta),
 * or whole from a source that does not know that */
internal void remote_index_fetch(Remote *r) {
    ArenaTemp t = ScratchGet(0, 0);
    if (r->kept->pos > MB(512))
        remote_forget(r); /* texts asked again and again: start over */
    for (u32 tries = 0; tries < 2 && !r->no_delta; tries++) {
        String8 have = r->index.size ? Str8F(t.arena, "%llu", (unsigned long long)r->version) : Str8(0, 0);
        String8 answer;
        b32 ok = remote_ask(r, t.arena, "index-delta", have, &answer);
        String8 rest = answer, head = Str8Eat(&rest, '\n');
        String8 kind = Str8Eat(&head, ' ');
        if (ok && Str8Match(kind, Str8Lit("full"))) {
            r->shown = Str8(0, 0);
            r->version = Str8ToU64(head, 10);
            remote_forget(r);
            remote_index_set(r, remote_take_files(r, t.arena, rest));
            break;
        }
        if (ok && Str8Match(kind, Str8Lit("delta"))) {
            u64 from = Str8ToU64(Str8Eat(&head, ' '), 10);
            if (from != r->version || !r->index.size) {
                r->index = Str8(0, 0); /* not the version held: ask for it whole */
                continue;
            }
            remote_index_apply(r, rest); /* forgets the texts of the nodes it names */
            remote_take_files(r, t.arena, rest);
            r->version = Str8ToU64(head, 10);
            break;
        }
        if (r->dead)
            break;
        r->no_delta = b_true; /* an answer that is neither: a source that does not know index-delta */
    }
    if (r->no_delta && !r->dead) {
        String8 answer;
        if (remote_ask(r, t.arena, "index", Str8(0, 0), &answer)) {
            remote_index_set(r, answer);
            remote_forget(r);
        }
    }
    r->index_stale = b_false;
    ScratchRelease(t);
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
    String8 f[7]; /* ROOT NAME PROTOCOL FRONTENDS MISSING [FLAGS [GRAINS]] */
    if (opened)
        wire_fields(arena, answer, f, 7);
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
    r->grains = Str8Copy(parena, f[6]);
    p->name = Str8Copy(parena, f[1]);
    p->root = remote_home(parena, name, f[0], f[1]);
    p->grain = Str8Copy(parena, grain);
    p->file_grain = Str8Match(grain, Str8Lit("file"));
    p->iface_grain = Str8Match(grain, Str8Lit("interface"));
    p->quiet = (flags & Proj_Quiet) != 0;
    p->home = Lopan_Home(parena);
    r->changed = b_false;
    r->index_stale = b_true;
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
    if (r->index_arena)
        ArenaRelease(r->index_arena);
    if (r->view_arena)
        ArenaRelease(r->view_arena);
    if (r->shown_arena)
        ArenaRelease(r->shown_arena);
    if (r->news_arena)
        ArenaRelease(r->news_arena);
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

/* what a source said after a refresh answer (one-look), kept until
 * Proj_Look hands it to the window */
internal void remote_keep_news(Remote *r, String8 more) {
    if (!more.size)
        return;
    if (!r->news_arena)
        r->news_arena = ArenaAlloc(GB(1));
    if (!r->news.size)
        ArenaClear(r->news_arena);
    r->news = Str8F(r->news_arena, "%.*s%.*s\n", Str8Expand(r->news), Str8Expand(more));
}

/* refresh: CHANGED MS PARSED. To a source that says one-look the view goes
 * with the question (or nothing, if it is the one told last), and what the
 * source has to say comes after the answer's first line */
internal b32 remote_refresh_view(Project *p, String8 view) {
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(0, 0);
    String8 answer, f[3];
    b32 changed = b_false;
    if (remote_ask(r, t.arena, "refresh", view, &answer)) {
        String8 first = Str8Eat(&answer, '\n');
        wire_fields(t.arena, first, f, 3);
        changed = Str8Match(f[0], Str8Lit("1"));
        p->last_ms = Str8ToU64(f[1], 10);
        p->last_parsed = (u32)Str8ToU64(f[2], 10);
        if (Proj_SourceSays(p, "one-look"))
            remote_keep_news(r, answer);
    }
    ScratchRelease(t);
    r->changed = p->hinted = b_false;
    if (changed)
        r->index_stale = b_true; /* asked for at the next Proj_Index: what changed only */
    return changed;
}

internal b32 remote_refresh(Project *p) {
    return remote_refresh_view(p, Str8(0, 0));
}

/* boxes-relative: a box's corner is from its parent's corner; made
 * absolute, parents first, on the nodes and on the boxes read (which a
 * later Idx_Link puts on the nodes again) */
internal void boxes_absolute(Index *ix) {
    ArenaTemp t = ScratchGet(0, 0);
    u32 *order = Idx_PreOrder(ix, t.arena);
    for (u32 k = 0; k < ix->node_count; k++) {
        if (order[k] == NODE_NONE)
            continue;
        Node *n = &ix->nodes[order[k]];
        if (n->parent == NODE_NONE || !n->has_box)
            continue;
        Node *up = &ix->nodes[n->parent];
        if (!up->has_box)
            continue;
        n->x += up->x;
        n->y += up->y;
    }
    for (u32 b = 0; b < ix->box_count; b++) {
        u32 at = Idx_Find(ix, ix->boxes[b].id);
        if (at == NODE_NONE)
            continue;
        ix->boxes[b].x = ix->nodes[at].x;
        ix->boxes[b].y = ix->nodes[at].y;
    }
    ScratchRelease(t);
}

internal void remote_index(Project *p, Index *ix) {
    Remote *r = p->remote;
    if (r->index_stale || !r->index.size)
        remote_index_fetch(r);
    if (r->index.size) {
        Idx_Parse(ix, r->index, Str8Lit("the remote project"));
        Idx_Link(ix);
        if (Proj_SourceSays(p, "boxes-relative"))
            boxes_absolute(ix);
    } else {
        /* gone: the root alone, so there is still a map to show */
        Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), p->name, Str8(0, 0), 0, 0);
        Idx_Link(ix);
    }
}

/* a file's text, colours (lines LINE COL LEN CLASS) and changes, kept */
internal void remote_file_set(Remote *r, struct RemoteFile *f, String8 text, String8 paint, String8 hunks) {
    f->text = Str8Copy(r->kept, text);
    u32 lines = 0;
    for (usize i = 0; i < paint.size; i++)
        lines += paint.str[i] == '\n';
    f->paints = PushArray(r->kept, Paint, lines + 1);
    f->paint_count = 0;
    while (paint.size) {
        String8 line = Str8Eat(&paint, '\n');
        Paint *one = &f->paints[f->paint_count++];
        one->line = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        one->col = (u16)Str8ToU64(Str8Eat(&line, '\t'), 10);
        one->len = (u16)Str8ToU64(Str8Eat(&line, '\t'), 10);
        one->cls = (u8)Str8ToU64(line, 10);
    }
    f->hunks = Str8Copy(r->kept, hunks);
    f->has_text = f->has_paints = f->has_hunks = b_true;
}

/* file ID: all three in one round trip; false if the source does not know
 * it (asked apart from then on) */
internal b32 remote_file_fetch(Remote *r, struct RemoteFile *f) {
    if (r->no_file || r->dead)
        return b_false;
    ArenaTemp t = ScratchGet(&r->kept, 1);
    String8 answer;
    b32 ok = remote_ask(r, t.arena, "file", one_field(t.arena, f->path), &answer);
    String8 rest = answer, head = Str8Eat(&rest, '\n');
    u64 sizes[3] = { 0 };
    for (u32 k = 0; k < 3; k++)
        sizes[k] = Str8ToU64(Str8Eat(&head, ' '), 10);
    /* an answer that is not three sizes and what they say: not understood */
    b32 fits = ok && answer.size > rest.size && sizes[0] + sizes[1] + sizes[2] == rest.size;
    if (fits) {
        remote_file_set(r, f, Str8Prefix(rest, sizes[0]), Str8Substr(rest, sizes[0], sizes[0] + sizes[1]),
                        Str8Skip(rest, sizes[0] + sizes[1]));
    } else if (!r->dead) {
        r->no_file = b_true;
    }
    ScratchRelease(t);
    return fits;
}

/* t records (a source sends what it just showed): kept as if asked; the
 * text without them, the rest of the index */
internal String8 remote_take_files(Remote *r, Arena *arena, String8 text) {
    if (Str8FindSubstr(text, Str8Lit("\nt\t")) == STR8_NOT_FOUND && !Str8HasPrefix(text, Str8Lit("t\t")))
        return text;
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    ArenaTemp t = ScratchGet(&arena, 1);
    for (String8 rest = text; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        if (!Str8HasPrefix(line, Str8Lit("t\t"))) {
            OutStr(&o, line);
            OutStr(&o, Str8Lit("\n"));
            continue;
        }
        String8 fields = Str8Skip(line, 2), part[4];
        for (u32 k = 0; k < 4; k++)
            part[k] = Str8Unescape(t.arena, Str8Eat(&fields, '\t'));
        remote_file_set(r, remote_file(r, part[0]), part[1], part[2], part[3]);
    }
    ScratchRelease(t);
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

internal String8 remote_text(Project *p, String8 path) {
    Remote *r = p->remote;
    struct RemoteFile *f = remote_file(r, path);
    if (!f->has_text)
        remote_file_fetch(r, f);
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
    if (!f->has_paints)
        remote_file_fetch(r, f);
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
    struct RemoteFile *f = remote_file(r, path);
    if (!f->has_hunks)
        remote_file_fetch(r, f);
    if (!f->has_hunks) {
        ArenaTemp t = ScratchGet(&r->kept, 1);
        String8 answer;
        f->hunks = remote_ask(r, r->kept, "hunks", one_field(t.arena, path), &answer) ? answer : Str8(0, 0);
        f->has_hunks = b_true;
        ScratchRelease(t);
    }
    String8 answer = f->hunks;
    u32 lines = 0;
    for (usize i = 0; i < answer.size; i++)
        lines += answer.str[i] == '\n';
    ProjHunk *hunks = PushArray(arena, ProjHunk, lines + 1);
    while (answer.size) {
        String8 line = Str8Eat(&answer, '\n');
        ProjHunk *h = &hunks[(*count)++];
        h->line0 = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        h->line1 = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        h->only_removed = Str8Match(Str8Eat(&line, '\t'), Str8Lit("1"));
        h->old = Str8Unescape(arena, line);
    }
    return hunks;
}

/* the nodes the last delta brought into sight (shown, not changed), an id a line */
String8 Proj_Shown(Project *p) {
    return Proj_IsRemote(p) ? p->remote->shown : Str8(0, 0);
}

/* the grains the source offers, as words ("" for lopan's own) */
String8 Proj_Grains(Project *p) {
    return Proj_IsRemote(p) ? p->remote->grains : Str8(0, 0);
}

/* Cut the same project another way on the connection there is (grain): a
 * source with state (an attached process, what it learned) keeps it. False
 * if it does not do that: the window opens it again instead. */
b32 Proj_SetGrain(Project *p, String8 grain) {
    if (!Proj_IsRemote(p))
        return b_false;
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(0, 0);
    String8 answer;
    Out o = { .arena = t.arena };
    u8 *start = t.arena->base + t.arena->pos;
    OutField(&o, grain);
    String8 body = Str8(start, (usize)(t.arena->base + t.arena->pos - start));
    b32 done = remote_ask(r, t.arena, "grain", body, &answer);
    ScratchRelease(t);
    if (!done)
        return b_false;
    p->grain = Str8Copy(p->arena, grain);
    p->file_grain = Str8Match(grain, Str8Lit("file"));
    p->iface_grain = Str8Match(grain, Str8Lit("interface"));
    r->index_stale = b_true;
    remote_forget(r); /* every text is another one now */
    return b_true;
}

/* says: what the source has to say, asked at each look for changes: a line
 * each, KIND PLACE TEXT (fields as in the index); empty if nothing */
internal String8 remote_news(Project *p, Arena *arena) {
    if (!Proj_SourceSays(p, "says"))
        return Str8(0, 0);
    String8 answer;
    if (!remote_ask(p->remote, arena, "news", Str8(0, 0), &answer))
        return Str8(0, 0);
    return answer;
}

/* wants-view: what the window shows, as told (X0 Y0 X1 Y1 SCALE SEL OPEN);
 * empty when it is what was told last, as only a change is told */
internal String8 remote_view_change(Remote *r, Arena *arena, ProjView const *v) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutF(&o, "%.2f\t%.2f\t%.2f\t%.2f\t%.4f\t", v->x0, v->y0, v->x1, v->y1, v->scale);
    OutField(&o, v->selection);
    OutF(&o, "\t%.1f", v->open_px); /* a container this big on screen (sqrt(w*h)*SCALE) shows its children */
    String8 view = Str8(start, (usize)(arena->base + arena->pos - start));
    if (Str8Match(view, r->view_sent))
        return Str8(0, 0);
    if (!r->view_arena)
        r->view_arena = ArenaAlloc(MB(1));
    ArenaClear(r->view_arena);
    r->view_sent = Str8Copy(r->view_arena, view);
    return view;
}

/* A look for changes at a source elsewhere: what is in sight told
 * (wants-view), what it has to say (says), and a refresh if anything may
 * have changed. A source that says one-look is asked once, `refresh` with
 * the view; others are asked view, news, changed and refresh, as they
 * come. It all waits on the network: the window asks on another thread. */
b32 Proj_Look(Project *p, ProjView const *v, Arena *arena, String8 *news) {
    *news = Str8(0, 0);
    if (!Proj_IsRemote(p))
        return Proj_Changed(p) && Proj_Refresh(p);
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 view = Proj_SourceSays(p, "wants-view") ? remote_view_change(r, t.arena, v) : Str8(0, 0);
    b32 changed;
    if (Proj_SourceSays(p, "one-look")) {
        changed = remote_refresh_view(p, view);
    } else {
        String8 answer;
        if (view.size && remote_ask(r, t.arena, "view", view, &answer) && Str8Match(answer, Str8Lit("1")))
            r->changed = b_true; /* it has something else to show: refreshed now */
        remote_keep_news(r, remote_news(p, t.arena));
        changed = Proj_Changed(p) && Proj_Refresh(p);
    }
    *news = Str8Copy(arena, r->news);
    r->news = Str8(0, 0);
    ScratchRelease(t);
    return changed;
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
