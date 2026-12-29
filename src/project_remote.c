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

/* the most a message may say it brings: more is not one of ours, and the
 * connection ends rather than the program (a whole index of a big project is
 * a few hundred MB at most) */
#define WIRE_MAX_MESSAGE GB(1)

/* one end of the conversation: reading is buffered, writing is not */
typedef struct {
    i32 fd;
    usize at, len;
    u64 until; /* no reading waits longer than to here (OS_NowMs); 0: as long as it takes */
    u64 most;  /* no message is longer than this; 0: WIRE_MAX_MESSAGE */
    u8 buf[1 << 16];
} Wire;

/* wait for something to read, or its end; false if the time was up before */
internal b32 wire_wait(Wire *w) {
    if (!w->until)
        return b_true;
    u64 now = OS_NowMs();
    return OS_ReadWithin(w->fd, now < w->until ? (u32)(w->until - now) : 0);
}

internal b32 wire_fill(Wire *w) {
    if (w->at < w->len)
        return b_true;
    if (!wire_wait(w))
        return b_false;
    isize n = OS_ReadSome(w->fd, w->buf, sizeof(w->buf));
    if (n <= 0)
        return b_false;
    w->at = 0;
    w->len = (usize)n;
    return b_true;
}

/* is there something to read already? It does not wait */
internal b32 wire_waiting(Wire *w) {
    return w->at < w->len || OS_ReadWaits(w->fd);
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
    if (size > (w->most ? w->most : WIRE_MAX_MESSAGE))
        return b_false;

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
        if (!wire_wait(w))
            return b_false;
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

/* the nodes of an index, in the order of their ids, each with numbers made from its records */
typedef struct {
    String8 *ids;
    u64 *sums;
    /* of what layers say of it, a number of its own: when only this is another, nothing of the project changed */
    u64 *layers;
    u32 count;
} Sums;

/* what lopan serve remembers between questions */
typedef struct {
    Project *p;
    u32 flags;         /* a project is opened with these (Proj_Quiet and so on) */
    Arena *sent_arena; /* what the index as last sent was */
    Sums sent;
    u64 version; /* of the index as last sent; 0: none sent */
    /* an index too long for one answer, of which parts are still to be asked for (index-part); 0: none */
    Index *rest;
    IdxAt rest_at;
    u64 rest_most;
    /* the next of them, written while the window still reads the one before: neither end waits for the other then */
    Out ahead;
    b32 ahead_made, ahead_last;
    b32 edited; /* it changed the files itself and looked again: the next refresh says so, though that look finds nothing new */
    u32 edited_parsed; /* ... and how many files that look read, said with it */
    Served *layers;    /* those asked for */
    b32 greeted; /* what it has to say of itself (no frontends, languages it can't read) is said: once, in its first refresh */
} Serving;

internal u64 sum_with(u64 h, u64 v) {
    h = (h ^ v) * 0xff51afd7ed558ccdull;
    return h ^ (h >> 32);
}

/* each node's records as one number, from the index in memory: its text is hundreds of MB in a big project, and nearly
 * none of it is new. The index is linked, so its nodes are in the order of their ids */
internal Sums index_sums(Index *ix, Served *layers, Arena *arena) {
    Sums s = { PushArrayNoZero(arena, String8, ix->node_count + 1), PushArrayNoZero(arena, u64, ix->node_count + 1),
               PushArray(arena, u64, ix->node_count + 1), ix->node_count };
    /* the ids that edges and mentions lead to: each hashed once, not each time it is named */
    ArenaTemp t = ScratchGet(&arena, 1);
    u64 *ids = PushArrayNoZero(t.arena, u64, ix->node_count + 1);
    for (u32 i = 0; i < ix->node_count; i++) {
        Node *n = &ix->nodes[i];
        ids[i] = Str8Hash(n->id);
        s.ids[i] = Str8Copy(arena, n->id);
        u64 h = sum_with(Str8Hash(n->parent_id), Str8Hash(n->kind));
        h = sum_with(h, Str8Hash(n->hash));
        h = sum_with(h, (u64)n->line0 << 32 | n->line1);
        s.sums[i] = sum_with(h, Str8Hash(n->name));
    }
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr *a = &ix->attrs[i];
        b32 of_layer = Served_Owns(layers, a->key) || (a->node == ix->root && Str8HasPrefix(a->key, Str8Lit("layer")));
        u64 *sum = of_layer ? &s.layers[a->node] : &s.sums[a->node];
        *sum = sum_with(sum_with(*sum, Str8Hash(a->key)), Str8Hash(a->value));
    }
    for (u32 i = 0; i < ix->edge_count; i++) {
        Edge *e = &ix->edges[i];
        u64 *sum = Served_Owns(layers, e->type) ? &s.layers[e->src] : &s.sums[e->src];
        u64 h = sum_with(sum_with(*sum, Str8Hash(e->type)), ids[e->dst]);
        *sum = sum_with(sum_with(h, e->count), Str8Hash(e->how));
    }
    for (u32 i = 0; i < ix->ref_count; i++) {
        Ref *r = &ix->refs[i];
        u64 h = sum_with(sum_with(s.sums[r->src], Str8Hash(r->type)), (u64)r->line << 32 | r->col);
        h = sum_with(sum_with(h, Str8Hash(r->name)), ids[r->dst]);
        s.sums[r->src] = sum_with(h, r->guess ? 1 : 2);
    }
    ScratchRelease(t);
    return s;
}

enum {
    SENT_OF_INDEX = Idx_Nodes | Idx_Edges | Idx_Attrs | Idx_Refs
};

internal void serve_rest_over(Serving *st) {
    if (st->rest)
        Idx_Release(st->rest);
    st->rest = 0;
    if (st->ahead.arena)
        ArenaRelease(st->ahead.arena);
    st->ahead = (Out){ 0 };
    st->ahead_made = b_false;
}

/* the next part of the whole index is written, if there is one and it isn't yet */
internal void serve_ahead(Serving *st) {
    if (!st->rest || st->ahead_made)
        return;
    if (st->ahead.arena)
        ArenaClear(st->ahead.arena);
    else
        st->ahead = OutMake();
    st->ahead_last = Idx_WritePart(st->rest, &st->ahead, SENT_OF_INDEX, 0, &st->rest_at, st->rest_most);
    st->ahead_made = b_true;
}

/* the next part of the whole index: its version, and ` more` if it isn't the last */
internal void serve_part(Serving *st, Out *o) {
    serve_ahead(st);
    OutF(o, "%llu%s\n", (unsigned long long)st->version, st->ahead_last ? "" : " more");
    OutStr(o, OutString(&st->ahead));
    st->ahead_made = b_false;
    if (st->ahead_last)
        serve_rest_over(st);
}

/* what changed since the index sent last (`now` is what this one is), as a delta's lines; false if they come to more than
 * `most` bytes (0: no limit) */
internal b32 serve_changes(Serving *st, Index *ix, Sums now, u64 most, Out *o) {
    /* those gone, then those that changed or are new: both lists are in the order of the ids */
    ArenaTemp t = ScratchGet(&o->arena, 1);
    Sums was = st->sent;
    u8 *changed = PushArray(t.arena, u8, now.count + 1);
    Out nodes = OutMake();
    for (u32 a = 0, b = 0; a < was.count || b < now.count;) {
        int c = a == was.count ? 1 : b == now.count ? -1 : Str8Cmp(was.ids[a], now.ids[b]);
        if (c < 0) {
            OutStr(o, Str8Lit("drop\t"));
            OutField(o, was.ids[a]);
            OutStr(o, Str8Lit("\n"));
        } else if (c > 0 || was.sums[a] != now.sums[b] || was.layers[a] != now.layers[b]) {
            b32 only_layers = c == 0 && was.sums[a] == now.sums[b]; /* what is said of it, and not what it is */
            changed[b] = 1;
            OutStr(&nodes, Str8Lit("node\t"));
            OutField(&nodes, now.ids[b]);
            OutStr(&nodes, only_layers ? Str8Lit("\tshown\n") : Str8Lit("\n"));
        }
        a += c <= 0;
        b += c >= 0;
    }
    OutStr(o, OutString(&nodes));
    ArenaRelease(nodes.arena);
    b32 all = b_true;
    if (OutString(o).size) {
        Out records = OutMake();
        IdxAt at = { 0 };
        all = Idx_WritePart(ix, &records, SENT_OF_INDEX, changed, &at, most);
        String8 text = OutString(&records);
        Str8Eat(&text, '\n'); /* (not its first line, which says what it is) */
        if (all)
            OutStr(o, text);
        ArenaRelease(records.arena);
    }
    ScratchRelease(t);
    return all && (!most || OutString(o).size <= most);
}

/* index-delta HAVE [MOST]: the index, whole (`full V`) or, when the window has
 * version HAVE of it, what changed since (`delta HAVE V`). An answer of
 * more than some MOST bytes is given in parts (`full V more`, index-part) */
internal void serve_index_delta(Serving *st, String8 body, Out *o) {
    String8 most_said = body, have = Str8Eat(&most_said, '\t');
    u64 most = Str8ToU64(Str8Eat(&most_said, '\t'), 10);
    serve_rest_over(st);
    Index *ix = Idx_Make();
    Proj_Index(st->p, ix);
    Served_Into(st->layers, ix);
    Arena *next = ArenaAlloc(GB(1));
    Sums now = index_sums(ix, st->layers, next);

    Out changes = OutMake();
    if (st->version && have.size && Str8ToU64(have, 10) == st->version && serve_changes(st, ix, now, most, &changes)) {
        u64 from = st->version;
        if (OutString(&changes).size)
            st->version++;
        OutF(o, "delta %llu %llu\n", (unsigned long long)from, (unsigned long long)st->version);
        OutStr(o, OutString(&changes));
        Served_Take(st->layers, st->p, ix);
    } else {
        st->version++;
        st->rest = ix;
        st->rest_at = (IdxAt){ 0 };
        st->rest_most = most;
        OutStr(o, Str8Lit("full "));
        serve_part(st, o);
    }
    ArenaRelease(changes.arena);
    if (st->sent_arena)
        ArenaRelease(st->sent_arena);
    st->sent_arena = next;
    st->sent = now;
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

/* is `word` among the words of a refresh's flags? */
internal b32 refresh_flag(String8 flags, char const *word) {
    while (flags.size)
        if (Str8Match(Str8Eat(&flags, ' '), Str8C(word)))
            return b_true;
    return b_false;
}

/* what lopan here has to warn of, as a line after a refresh's first
 * (warn PLACE TEXT ARG): that it has no frontends, or the languages it
 * cannot read. The phrases are the window's own, so it can translate them */
internal void serve_greeting(Project *p, Arena *arena, Out *o) {
    if (!Proj_FrontendCount(p)) {
        OutStr(o, Str8Lit("\nwarn\t\tno language frontends found"));
        return;
    }
    String8 missing = Proj_Missing(p, arena);
    if (missing.size) {
        OutStr(o, Str8Lit("\nwarn\t\tno grammar installed for: %.*s  (shown as text)\t"));
        OutField(o, missing);
    }
}

/* layer NAME 1 [WORDS], layer NAME 0: a layer that needs the files is made here from now on, or not any more. What it says
 * comes with a later index. Among WORDS `user`: a person asked for it; those not known here are passed over */
internal b32 serve_layer(Serving *st, Arena *arena, String8 body, Out *o) {
    String8 f[3];
    wire_fields(arena, body, f, 3);
    return Served_Want(st->layers, f[0], Str8Match(f[1], Str8Lit("1")), refresh_flag(f[2], "user"), o);
}

/* one question answered: into `o`, and the word to answer with */
internal String8 serve_one(Serving *st, Arena *arena, String8 word, String8 body, Out *o) {
    Project **pp = &st->p;
    Project *p = *pp;
    String8 f[4];

    if (Str8Match(word, Str8Lit("hello"))) {
        /* hello N: the protocol spoken here, and who says so. Whether N is it is the asker's to judge */
        String8 answer[2] = { Str8F(arena, "%u", REMOTE_PROTOCOL), Str8Lit("lopan " LOPAN_VERSION) };
        out_fields(o, answer, 2);
        return Str8Lit("ok");
    }
    if (Str8Match(word, Str8Lit("open"))) {
        /* open DIR GRAIN: ok ROOT NAME FLAGS GRAINS */
        wire_fields(arena, body, f, 2);
        serve_rest_over(st);
        Served_Release(st->layers);
        st->layers = 0;
        if (p)
            Proj_Close(p);
        *pp = p = Proj_Open(f[0], f[1], st->flags);
        st->version = 0; /* another project: the next index is whole */
        st->greeted = b_false;
        if (!p) {
            OutF(o, "%.*s is not a directory there", Str8Expand(f[0]));
            return Str8Lit("no");
        }
        Proj_KeepRunning(p);
        st->layers = Served_Make(p, (st->flags & Proj_Quiet) != 0);
        /* its grains. For one that isn't among them the map is cut by `def`, and says so by putting that first */
        char const *const own[] = { "file", "interface", "def", "block" };
        b32 known = b_false;
        for (u32 i = 0; i < ArrayCount(own); i++)
            known = known || Str8Match(p->grain, Str8C(own[i]));
        String8 grains = known ? Str8Lit("file interface def block") : Str8Lit("def file interface block");
        String8 answer[4] = { p->root, p->name, Str8Lit("index-parts files edit-move edit-rename edit-remove edit-new"),
                              grains };
        out_fields(o, answer, 4);
        return Str8Lit("ok");
    }
    if (!p) {
        OutStr(o, Str8Lit("no project open (ask `open` first)"));
        return Str8Lit("no");
    }

    if (Str8Match(word, Str8Lit("refresh"))) {
        /* refresh, FLAGS, VIEW: CHANGED MS PARSED. lopan builds the whole
         * map, so the view changes nothing here, nor does `paused` (the
         * window doesn't ask while it is). `all`: every file is looked at */
        String8 rest = body;
        if (refresh_flag(Str8Eat(&rest, '\n'), "all"))
            Proj_Touch(p);
        b32 changed = Proj_Refresh(p);
        u32 parsed = Proj_LastParsed(p);
        if (st->edited) {
            changed = b_true;
            parsed += st->edited_parsed;
        }
        st->edited = b_false;
        st->edited_parsed = 0;
        changed |= Served_Look(st->layers, p, changed);
        OutF(o, "%u\t%llu\t%u", changed ? 1 : 0, (unsigned long long)Proj_LastMs(p), parsed);
        String8 name, said = st->greeted ? Served_Warning(st->layers, arena, &name) : Str8(0, 0);
        if (!st->greeted)
            serve_greeting(p, arena, o);
        else if (said.size) {
            OutStr(o, Str8Lit("\nwarn\t\t"));
            OutField(o, said);
            OutStr(o, Str8Lit("\t"));
            OutField(o, name);
        }
        st->greeted = b_true;
    } else if (Str8Match(word, Str8Lit("grain"))) {
        /* grain NAME: the same project, cut another way, on this connection */
        wire_fields(arena, body, f, 1);
        Project *q = Proj_Open(p->root, f[0], st->flags);
        if (!q) {
            OutStr(o, Str8Lit("the project could not be opened again"));
            return Str8Lit("no");
        }
        Proj_KeepRunning(q);
        serve_rest_over(st);
        Proj_Close(p);
        *pp = q;
        Served_Stale(st->layers);
        st->version = 0; /* another index: the next is whole */
    } else if (Str8Match(word, Str8Lit("index-delta"))) {
        serve_index_delta(st, body, o);
    } else if (Str8Match(word, Str8Lit("index-part"))) {
        if (!st->rest || Str8ToU64(body, 10) != st->version) {
            OutStr(o, Str8Lit("no part of that index is left"));
            return Str8Lit("no");
        }
        serve_part(st, o);
    } else if (Str8Match(word, Str8Lit("files"))) {
        /* files, a line each ID or ID K: a t record each (t ID TEXT SPANS HUNKS
         * [K]), as a delta has them. lopan's files have no pages: asked for
         * one, the record is empty, with its K */
        Arena *more_arena = ArenaAlloc(GB(4));
        for (String8 rest = body; rest.size;) {
            String8 asked = Str8Eat(&rest, '\n');
            if (!asked.size)
                continue;
            String8 of_page = asked;
            String8 path = Str8Unescape(arena, Str8Eat(&of_page, '\t'));
            if (of_page.size) {
                String8 page_k = Str8Eat(&of_page, '\t');
                String8 none[5] = { path, Str8(0, 0), Str8(0, 0), Str8(0, 0), page_k };
                OutStr(o, Str8Lit("t\t"));
                out_fields(o, none, 5);
                OutStr(o, Str8Lit("\n"));
                continue;
            }
            Out more = { .arena = more_arena }; /* its colours, then what changed */
            ArenaClear(more_arena);
            serve_paints(p, path, &more);
            usize paints = OutString(&more).size;
            serve_hunks(p, arena, path, &more);
            String8 record[4] = { path, Proj_Text(p, path), Str8Prefix(OutString(&more), paints),
                                  Str8Skip(OutString(&more), paints) };
            OutStr(o, Str8Lit("t\t"));
            out_fields(o, record, 4);
            OutStr(o, Str8Lit("\n"));
        }
        ArenaRelease(more_arena);
    } else if (Str8Match(word, Str8Lit("edit"))) {
        /* edit OP: DONE UNDO MESSAGE NOW */
        Index *ix = Idx_Make();
        Proj_Index(p, ix);
        Out undo = OutMake(), message = OutMake(), now = OutMake();
        b32 done = Edit_Apply(p, ix, body, &undo, &message, &now);
        if (done || OutString(&undo).size) {
            /* Looked at again at once: an edit is held against what the files
             * were when the map was made, and the next edit, sent before any
             * refresh, would else be refused for this one's own change. */
            Proj_Touch(p);
            Proj_Refresh(p);
            st->edited = b_true;
            st->edited_parsed += Proj_LastParsed(p);
        }
        String8 answer[4] = { done ? Str8Lit("1") : Str8Lit("0"), OutString(&undo), OutString(&message),
                              OutString(&now) };
        out_fields(o, answer, 4);
        ArenaRelease(undo.arena);
        ArenaRelease(message.arena);
        ArenaRelease(now.arena);
        Idx_Release(ix);
    } else if (Str8Match(word, Str8Lit("layer"))) {
        return serve_layer(st, arena, body, o) ? Str8Lit("ok") : Str8Lit("no");
    } else {
        OutF(o, "lopan here does not know `%.*s` (protocol %u)", Str8Expand(word), REMOTE_PROTOCOL);
        return Str8Lit("no");
    }
    return Str8Lit("ok");
}

internal void serve_over(Serving *st) {
    serve_rest_over(st);
    Served_Release(st->layers);
    Proj_Close(st->p);
    if (st->sent_arena)
        ArenaRelease(st->sent_arena);
}

/* Answer questions on stdin, on stdout, until stdin ends or `quit`.
 * Nothing else may write to stdout meanwhile. */
void Proj_Serve(void) {
    Wire *in = (Wire *)calloc(1, sizeof(Wire));
    in->fd = OS_STDIN;
    Serving st = { .flags = Proj_Quiet };
    b32 writes = b_false; /* an edit was asked for a moment ago */
    for (;;) {
        /* (what was done in the window may be several edits: the next comes at once) */
        if (writes && in->at == in->len && !OS_ReadWithin(in->fd, 1000)) {
            OS_EndWaits(b_false);
            writes = b_false;
        }
        /* A frontend that stays is ended when nothing was asked for a while: a refresh does that, but a window that is
         * paused, or behind a connection that sleeps, asks for none. Without one this waits as long as it takes */
        while (in->at == in->len && Proj_FrontendsRunning(st.p) &&
               !OS_ReadWithin(in->fd, (u32)Min(front_idle_ms(), 60 * 60 * 1000)))
            Proj_EndIdle(st.p);
        ArenaTemp t = ScratchGet(0, 0);
        String8 word, body;
        if (!wire_read(in, t.arena, &word, &body) || Str8Match(word, Str8Lit("quit"))) {
            ScratchRelease(t);
            break;
        }
        if (Str8Match(word, Str8Lit("edit"))) { /* begun, it is finished, whoever ends this program meanwhile */
            if (!writes)
                OS_EndWaits(b_true);
            writes = b_true;
        }
        Out o = OutMake();
        String8 answer = serve_one(&st, t.arena, word, body, &o);
        wire_write(OS_STDOUT, answer, OutString(&o));
        ArenaRelease(o.arena);
        ScratchRelease(t);
        serve_ahead(&st);
    }
    serve_over(&st);
    free(in);
    if (writes)
        OS_EndWaits(b_false);
}

/* ---- here: the window's side ---- */

typedef struct Remote {
    /* how a question gets there: over a pipe to a program that serves, or by a call, answered in this one */
    OS_Proc proc;
    Wire wire;
    Serving *here;          /* 0: over the pipe */
    String8 name, via, dir; /* what it is called here, how it is reached, and the directory there */
    String8 with, host;     /* the program that serves it (empty: lopan), the machine (empty: this one) */
    /* the files asked or sent already: kept while their node's records stay the same */
    Arena *kept;
    /* the index as it was last sent, whole, as read and not linked (0: none, or one with nothing in it), its
     * version (index-delta), and whether it is out of date: something changed
     * since, or it was asked for and did not come. ask_whole: the source's
     * versions and the one held have parted, so the next is asked for whole */
    Index *held;
    usize held_packed; /* what its strings took when it was last made anew */
    u64 version;
    b32 index_stale, ask_whole;
    b32 lean;         /* the index goes to the window as it came, and isn't held beside it (Proj_Lean) */
    b32 told;         /* what changed in the index being fetched is known by name already */
    b32 only_shown;   /* the last delta named nodes only to show them another way or bring them into sight: no change */
    b32 read_changed; /* the last refresh said that what is being read changed, though not the map */
    /* the nodes the last delta brought into sight (shown): not changes. Their
     * ids, a line each, given to the next index made (Index.shown); and the
     * kinds of change it said (Index.kinds) */
    String8 shown, kinds, named;
    /* what the source said after a refresh answer, until the window takes
     * it: say lines (news), and its stats panel (stat lines; the last answer
     * that had any) */
    Arena *news_arena, *stats_arena;
    String8 news, stats;
    String8 args;      /* the source's arguments, as fields (open): kept to open it again */
    b32 paused;        /* the window is paused: said in each refresh's flags */
    u8 view_sent[256]; /* the last view told, to tell only a change */
    usize view_sent_size;
    u32 file_count;
    struct RemoteFile {
        String8 path, text, hunks; /* hunks: as the source said them */
        Paint *paints;
        u32 paint_count;
        b32 held; /* text, colours and changes: they come together */
        b32 lost; /* held empty, as no answer came: the source ended, or refused */
    } *files;
    u32 file_cap;
    /* each file's number + 1, by its path's hash (open addressing; 0: empty):
     * a delta can bring thousands, and the map asks for some every frame */
    u32 *file_slots;
    u32 slot_cap;
    b32 dead;
    u64 asked_ms;      /* since when an answer is waited for (OS_NowMs), 0: none is; read from the window's thread */
    String8 last_word; /* the first word of the last answer: `ok` or `no`, from a source that keeps to the protocol */
    u32 flags;         /* what it says of itself in its answer to open (Source_...) */
    String8 grains;    /* the grains it offers, words; empty: lopan's own */
    String8 missing;   /* those it can't show this time, a line each: the name, what would make it possible */
} Remote;

/* the question answered in this program, with no pipe between. The answer is written apart and then copied: what answers
 * takes scratch arenas of its own, and `arena` may be one of them */
internal b32 remote_call(Remote *r, Arena *arena, String8 word, String8 body, String8 *answer) {
    ArenaTemp t = ScratchGet(&arena, 1);
    Out o = OutMake();
    b32 writes = Str8Match(word, Str8Lit("edit")); /* (begun, it is finished: Ctrl+C under `lopan edit`) */
    if (writes)
        OS_EndWaits(b_true);
    r->last_word = serve_one(r->here, t.arena, word, body, &o); /* `ok` or `no`: words of the program itself */
    if (writes)
        OS_EndWaits(b_false);
    *answer = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    ScratchRelease(t);
    return Str8Match(r->last_word, Str8Lit("ok"));
}

/* ask, and wait for the answer. False if it says no (`answer` says why)
 * or is gone (then it stays gone) */
internal b32 remote_ask(Remote *r, Arena *arena, char const *word, String8 body, String8 *answer) {
    *answer = Str8(0, 0);
    if (r->dead) {
        *answer = Str8Lit("the connection is gone");
        return b_false;
    }
    if (r->here)
        return remote_call(r, arena, Str8C(word), body, answer);
    /* What is on the wire before the question is asked is no answer to it: the
     * source gave one too many to the last. Taken for this one's, every answer
     * from here on would be of the question before. (Before the first question
     * it is no answer at all, and that is told: a source printing.) */
    b32 one_too_many = r->last_word.size && wire_waiting(&r->wire);

    __atomic_store_n(&r->asked_ms, OS_NowMs(), __ATOMIC_RELAXED);
    wire_write(r->proc.in, Str8C(word), body);
    String8 got;
    b32 came = b_true;
    if (one_too_many) {
        ArenaTemp t = ScratchGet(&arena, 1);
        String8 dropped;
        came = wire_read(&r->wire, t.arena, &got, &dropped);
        ScratchRelease(t);
    }
    came = came && wire_read(&r->wire, arena, &got, answer);
    __atomic_store_n(&r->asked_ms, 0, __ATOMIC_RELAXED);
    if (!came) {
        r->dead = b_true;
        *answer = Str8Lit("the connection is gone");
        return b_false;
    }
    r->last_word = got;
    return Str8Match(got, Str8Lit("ok"));
}

internal String8 one_field(Arena *arena, String8 s) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutField(&o, s);
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* the slot where `path` is, or the empty one where it would go */
internal u32 remote_file_slot(Remote *r, String8 path) {
    u32 mask = r->slot_cap - 1, at = (u32)fnv_line(FNV_START, path) & mask;
    while (r->file_slots[at] && !Str8Match(r->files[r->file_slots[at] - 1].path, path))
        at = (at + 1) & mask;
    return at;
}

/* what was asked of a file before; 0 if nothing */
internal struct RemoteFile *remote_file_find(Remote *r, String8 path) {
    if (!r->slot_cap)
        return 0;
    u32 got = r->file_slots[remote_file_slot(r, path)];
    return got ? &r->files[got - 1] : 0;
}

/* what was asked of a file before (made if not) */
internal struct RemoteFile *remote_file(Remote *r, String8 path) {
    struct RemoteFile *known = remote_file_find(r, path);
    if (known)
        return known;
    if (r->file_count == r->file_cap) {
        u32 cap = r->file_cap ? r->file_cap * 2 : 64;
        struct RemoteFile *files = PushArray(r->kept, struct RemoteFile, cap);
        if (r->file_count)
            MemCopy(files, r->files, sizeof(*files) * r->file_count);
        r->files = files;
        r->file_cap = cap;
        /* the slots, twice as many as files can be: put again */
        r->slot_cap = cap * 2;
        r->file_slots = PushArray(r->kept, u32, r->slot_cap);
        for (u32 i = 0; i < r->file_count; i++)
            r->file_slots[remote_file_slot(r, r->files[i].path)] = i + 1;
    }
    struct RemoteFile *f = &r->files[r->file_count++];
    MemZero(f, sizeof(*f));
    f->path = Str8Copy(r->kept, path);
    r->file_slots[remote_file_slot(r, f->path)] = r->file_count;
    return f;
}

/* the texts and colours asked before are all out of date */
internal void remote_forget(Remote *r) {
    ArenaClear(r->kept);
    r->files = 0;
    r->file_count = r->file_cap = 0;
    r->file_slots = 0;
    r->slot_cap = 0;
}

/* one file's text and colours are out of date (its node's records changed) */
internal void remote_forget_file(Remote *r, String8 path) {
    struct RemoteFile *f = remote_file_find(r, path);
    if (f)
        f->held = b_false; /* asked again; what it was stays till then (Proj_Stale) */
}

internal int cmp_ids(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(*(String8 const *)a, *(String8 const *)b);
}

/* where `id` is among sorted ids; `count` if it isn't */
internal u32 id_among(String8 *ids, u32 count, String8 id) {
    u32 lo = 0, hi = count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        int c = Str8Cmp(ids[mid], id);
        if (c == 0)
            return mid;
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return count;
}

/* what an index's strings take: those of the nodes that changed stay in it until it is packed again */
internal usize held_strings(Index *ix) {
    return Intern_Bytes(&ix->strings) + ix->arena->pos;
}

/* the most of an index that is asked for at once, in bytes: it takes a big project's in parts, which are read as they
 * come, so neither end holds the whole of its text. LOPAN_PART: another size, for the tests */
internal u64 index_part_size(void) {
    u64 said = Str8ToU64(OS_Env("LOPAN_PART"), 10);
    return said ? said : MB(16);
}

/* a line of a delta that is not a record: a node named (node, drop, shown,
 * hidden), or a file's text (t); 0 for a record. *id: what follows the mark */
typedef enum {
    Mark_None,
    Mark_Node,
    Mark_Drop,
    Mark_File
} DeltaMark;

internal DeltaMark delta_mark(String8 line, String8 *id) {
    static struct {
        char const *word;
        DeltaMark mark;
    } const marks[] = { { "node", Mark_Node }, { "drop", Mark_Drop }, { "t", Mark_File } };
    String8 rest = line, word = Str8Eat(&rest, '\t');
    if (rest.size == 0 && line.size == word.size)
        return Mark_None; /* no tab: not a mark */
    for (u32 k = 0; k < ArrayCount(marks); k++) {
        if (Str8Match(word, Str8C(marks[k].word))) {
            *id = rest;
            return marks[k].mark;
        }
    }
    return Mark_None;
}

/* A node that is only shown another way (a layer was turned on): its text is the one held, if its hash is the same as
 * before, and it has one. `shown`: the ids of such nodes; the texts of the others among them are asked for again */
internal void remote_keep_texts(Remote *r, String8 delta, String8 *shown, u32 count) {
    ArenaTemp t = ScratchGet(0, 0);
    Sort(shown, count, sizeof(String8), cmp_ids, 0);
    String8 *was = PushArray(t.arena, String8, count + 1);
    u8 *same = PushArray(t.arena, u8, count + 1);
    for (u32 i = 0; i < r->held->node_count; i++) {
        u32 at = id_among(shown, count, r->held->nodes[i].id);
        if (at < count)
            was[at] = r->held->nodes[i].hash;
    }
    for (String8 rest = delta; rest.size;) {
        /* n ID PARENT KIND HASH ... */
        String8 line = Str8Eat(&rest, '\n');
        if (!Str8Match(Str8Eat(&line, '\t'), Str8Lit("n")))
            continue;
        u32 at = id_among(shown, count, Str8Unescape(t.arena, Str8Eat(&line, '\t')));
        Str8Eat(&line, '\t');
        Str8Eat(&line, '\t');
        String8 hash = Str8Eat(&line, '\t');
        if (at < count)
            same[at] = hash.size && Str8Match(hash, was[at]);
    }
    for (u32 i = 0; i < count; i++)
        if (!same[i])
            remote_forget_file(r, shown[i]);
    ScratchRelease(t);
}

/* a delta on the index: the old records of the nodes it names go, its own come */
internal void remote_index_apply(Remote *r, String8 delta) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 *gone = PushArrayNoZero(t.arena, String8, count_lines(delta));
    String8 *only_shown = PushArrayNoZero(t.arena, String8, count_lines(delta));
    u32 gone_count = 0, only_shown_count = 0;
    Out shown = OutMake(), kinds = OutMake(), named = OutMake();
    for (String8 rest = delta; rest.size;) {
        String8 after, line = Str8Eat(&rest, '\n');
        DeltaMark mark = delta_mark(line, &after);
        /* node brings a node's records anew, drop takes them away. A mark may
         * say what kind of change it was (node ID KIND); the kinds shown and
         * hidden are only into or out of sight, which is no change */
        String8 id = Str8Eat(&after, '\t');
        String8 kind = after;
        if (mark == Mark_None || mark == Mark_File || !id.size)
            continue;
        String8 raw = Str8Unescape(t.arena, id);
        gone[gone_count++] = raw;
        if (mark == Mark_Node && Str8Match(kind, Str8Lit("shown")))
            only_shown[only_shown_count++] = raw;
        else
            remote_forget_file(r, raw); /* its text is asked again */
        if (mark != Mark_Node)
            continue;
        OutF(&named, "%.*s\n", Str8Expand(raw));
        if (!kind.size)
            continue;
        if (Str8Match(kind, Str8Lit("shown"))) {
            OutStr(&shown, raw);
            OutStr(&shown, Str8Lit("\n"));
        } else
            OutF(&kinds, "%.*s\t%.*s\n", Str8Expand(raw), Str8Expand(kind));
    }
    r->shown = Str8Copy(r->kept, OutString(&shown));
    r->kinds = Str8Copy(r->kept, OutString(&kinds));
    r->named = Str8Copy(r->kept, OutString(&named));
    ArenaRelease(shown.arena);
    ArenaRelease(kinds.arena);
    ArenaRelease(named.arena);
    r->only_shown = gone_count == only_shown_count;
    if (only_shown_count && !r->held) {
        for (u32 i = 0; i < only_shown_count; i++)
            remote_forget_file(r, only_shown[i]);
    } else if (only_shown_count)
        remote_keep_texts(r, delta, only_shown, only_shown_count);
    if (!r->held) {
        ScratchRelease(t);
        return; /* (what they are now comes with the whole index: Proj_Lean) */
    }
    Idx_Drop(r->held, gone, gone_count);
    Out o = OutMake();
    OutStr(&o, Str8Lit("lopan\t1\n"));
    for (String8 rest = delta; rest.size;) {
        String8 id, line = Str8Eat(&rest, '\n');
        if (!line.size || Str8HasPrefix(line, Str8Lit("lopan\t")) || delta_mark(line, &id) != Mark_None)
            continue;
        OutStr(&o, line);
        OutStr(&o, Str8Lit("\n"));
    }
    Idx_Parse(r->held, OutString(&o), Str8Lit("the remote project"));
    ArenaRelease(o.arena);
    /* a source that says something new each second must not fill the memory with what it said before */
    if (held_strings(r->held) > 2 * r->held_packed + MB(1)) {
        r->held = Idx_Repack(r->held);
        r->held_packed = held_strings(r->held);
    }
    ScratchRelease(t);
}

internal String8 remote_take_files(Remote *r, Arena *arena, String8 text);

/* the whole index, version r->version, whose first part has come: the parts after it are asked for, each read before the
 * next takes its place in `t`. False if one didn't come: the index held stays then */
internal b32 remote_index_whole(Remote *r, ArenaTemp t, String8 part, b32 more) {
    Index *next = Idx_Make();
    b32 any = b_false, came = b_true;
    if (!r->told) /* (else those that changed are forgotten already) */
        remote_forget(r);
    for (;;) {
        String8 records = remote_take_files(r, t.arena, part);
        if (records.size)
            Idx_Parse(next, records, Str8Lit("the remote project"));
        any = any || records.size;
        if (!more)
            break;
        /* no record in it, only the line that says what it is: a source that goes on like this never ends */
        if (Str8FindSubstr(part, Str8Lit("\n")) + 1 >= part.size) {
            came = b_false;
            break;
        }
        ArenaPopTo(t.arena, t.pos);
        String8 answer, version = Str8F(t.arena, "%llu", (unsigned long long)r->version);
        came = remote_ask(r, t.arena, "index-part", version, &answer);
        String8 head = Str8Eat(&answer, '\n');
        came = came && Str8ToU64(Str8Eat(&head, ' '), 10) == r->version;
        if (!came)
            break;
        part = answer;
        more = Str8Match(head, Str8Lit("more"));
    }
    if (came) {
        if (r->held)
            Idx_Release(r->held);
        r->held = any ? next : 0; /* (nothing in it: none is held) */
        r->held_packed = held_strings(next);
    }
    if (!came || !any)
        Idx_Release(next);
    return came;
}

/* the index as it is now: what changed since the version held (index-delta);
 * what only came into sight is told once, to the next index made (remote_index). False if it did not come:
 * the connection ended, the source refused, or it told what changed since a
 * version not held. The index held then stays, out of date (index_stale). */
internal b32 remote_index_fetch(Remote *r) {
    ArenaTemp t = ScratchGet(0, 0);
    if (r->kept->pos > Min((usize)MB(512), r->kept->cap / 2)) /* (a page's arenas are smaller) */
        remote_forget(r);                                     /* texts asked again and again: start over */
    r->shown = r->kinds = r->named = Str8(0, 0);
    r->only_shown = r->told = b_false;
    r->index_stale = b_true;
    /* the version the window has isn't held here (Proj_Lean): what changed since is asked for its names, then all of it */
    b32 names = r->lean && !r->held && r->version && !r->ask_whole;
    for (u32 tries = 0; tries < 2 && r->index_stale; tries++) {
        b32 whole = !names && (r->ask_whole || !r->held);
        String8 have = whole ? Str8(0, 0) : Str8F(t.arena, "%llu", (unsigned long long)r->version);
        String8 answer;
        if (r->flags & Source_Parts)
            have = Str8F(t.arena, "%.*s\t%llu", Str8Expand(have), (unsigned long long)index_part_size());
        if (!remote_ask(r, t.arena, "index-delta", have, &answer))
            break;
        String8 rest = answer, head = Str8Eat(&rest, '\n');
        String8 kind = Str8Eat(&head, ' ');
        if (Str8Match(kind, Str8Lit("full"))) {
            r->version = Str8ToU64(Str8Eat(&head, ' '), 10);
            r->ask_whole = b_true; /* until all of it is here */
            if (!remote_index_whole(r, t, rest, Str8Match(head, Str8Lit("more"))))
                break;
            r->ask_whole = b_false;
            r->index_stale = b_false;
        } else if (Str8Match(kind, Str8Lit("delta"))) {
            u64 from = Str8ToU64(Str8Eat(&head, ' '), 10);
            if (whole || from != r->version) {
                r->ask_whole = b_true; /* not the version held */
                continue;
            }
            remote_index_apply(r, rest); /* forgets the texts of the nodes it names */
            remote_take_files(r, t.arena, rest);
            r->version = Str8ToU64(head, 10);
            r->index_stale = r->told = names;
            if (names)
                tries--;
        } else {
            break; /* no answer the protocol has */
        }
        names = b_false;
    }
    ScratchRelease(t);
    return !r->index_stale;
}

internal b32 layer_want(Project *p, String8 name, b32 on, b32 by_user, Arena *arena, String8 *why) {
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 body[3] = { name, on ? Str8Lit("1") : Str8Lit("0"), Str8Lit("user") };
    Out o = OutMake();
    out_fields(&o, body, on && by_user ? 3 : 2);
    String8 answer;
    b32 done = remote_ask(p->remote, t.arena, "layer", OutString(&o), &answer);
    *why = Str8Copy(arena, answer);
    ArenaRelease(o.arena);
    ScratchRelease(t);
    return done;
}

b32 Proj_LayerWant(Project *p, String8 name, b32 on, Arena *arena, String8 *why) {
    return layer_want(p, name, on, b_true, arena, why);
}

/* what the root of the index held says under `key`; that index isn't linked */
internal String8 held_root_says(Remote *r, String8 key) {
    for (u32 i = 0; r->held && i < r->held->attr_count; i++) {
        Attr *a = &r->held->attrs[i];
        if (Str8Match(a->key, key) && Str8Match(Idx_Id(r->held, a->id), Str8Lit(".")))
            return a->value;
    }
    return Str8(0, 0);
}

String8 Proj_LayersAsked(Project *p, Arena *arena) {
    Index *held = p->remote ? p->remote->held : 0;
    String8 names = { 0 }, lead = Str8Lit("layer-ask:");
    for (u32 i = 0; held && i < held->attr_count; i++) {
        Attr *a = &held->attrs[i];
        if (Str8HasPrefix(a->key, lead) && Str8Match(Idx_Id(held, a->id), Str8Lit(".")))
            names = Str8Cat3(arena, names, Str8Skip(a->key, lead.size), Str8Lit("\n"));
    }
    return names;
}

/* what the source said of a layer since the last look (warn, a phrase, the layer's name), as a sentence. False: it failed */
internal b32 layer_news(String8 news, String8 name, Arena *arena, Out *message) {
    while (news.size) {
        String8 line = Str8Eat(&news, '\n');
        if (!Str8Match(Str8Eat(&line, '\t'), Str8Lit("warn")))
            continue;
        Str8Eat(&line, '\t');
        String8 said = Str8Unescape(arena, Str8Eat(&line, '\t'));
        usize at = Str8FindSubstr(said, Str8Lit("%.*s"));
        if (at == STR8_NOT_FOUND || !Str8Match(Str8Unescape(arena, line), name))
            continue;
        OutF(message, "%.*s%.*s%.*s", Str8Expand(Str8Prefix(said, at)), Str8Expand(name),
             Str8Expand(Str8Skip(said, at + 4)));
        if (Str8Match(said, Str8Lit("layer %.*s failed")))
            return b_false;
    }
    return b_true;
}

b32 Proj_LayerGet(Project *p, String8 name, b32 by_user, Out *message) {
    Remote *r = p->remote;
    Arena *arena = ArenaAlloc(GB(1));
    String8 ran = Str8Cat2(arena, Str8Lit("layer-ran:"), name), why, news, stats;
    if (Proj_Look(p, 0, arena, &news,
                  &stats)) /* (what it has to say of itself comes first: not taken for the layer's) */
        remote_index_fetch(r);
    b32 here = held_root_says(r, ran).size != 0, ok = here || layer_want(p, name, b_true, by_user, arena, &why);
    if (!ok)
        OutStr(message, why);
    while (ok && !here) {
        ArenaTemp t = ArenaTempBegin(arena);
        b32 changed = Proj_Look(p, 0, arena, &news, &stats);
        ok = layer_news(news, name, arena, message);
        if (ok && changed) {
            remote_index_fetch(r);
            here = held_root_says(r, ran).size != 0;
        }
        if (ok && r->dead) {
            OutStr(message, Str8Lit("the connection is gone"));
            ok = b_false;
        }
        ArenaTempEnd(t);
        if (ok && !here)
            OS_SleepMs(10);
    }
    ArenaRelease(arena);
    return ok;
}

b32 Proj_IndexCame(Project *p) {
    return !p->remote || !p->remote->index_stale;
}

b32 Proj_OnlyShown(Project *p) {
    return p->remote && p->remote->only_shown;
}

b32 Proj_ReadChanged(Project *p) {
    return p->remote && p->remote->read_changed;
}

b32 Proj_IsRemote(Project *p) {
    return p && p->remote;
}

b32 Proj_FilesHere(Project *p) {
    return p && (!p->remote || p->files_here);
}

u32 Proj_Can(Project *p) {
    u32 all = Source_Files | Source_Edits;
    if (!Proj_IsRemote(p))
        return all;
    /* (`lopan serve` of before 0.11 says none of it, and can do it all) */
    if (!p->remote->with.size && !(p->remote->flags & Source_Files))
        return all;
    return p->remote->flags & all;
}

/* what a source elsewhere says of itself: the words of the flags in its answer to open */
internal u32 source_flags(String8 words) {
    static struct {
        char const *word;
        u32 flag;
    } const known[] = { { "layout-given", Source_LayoutGiven },
                        { "boxes-relative", Source_BoxesRelative },
                        { "in-sight", Source_InSight },
                        { "find", Source_Finds },
                        { "index-parts", Source_Parts },
                        { "lit", Source_Lights },
                        { "files", Source_Files },
                        { "edit-move", Source_Move },
                        { "edit-rename", Source_Rename },
                        { "edit-remove", Source_Remove },
                        { "edit-new", Source_New } };
    u32 flags = 0;
    for (String8 said = words; said.size;) {
        String8 word = Str8Eat(&said, ' ');
        for (u32 k = 0; k < ArrayCount(known); k++)
            if (Str8Match(word, Str8C(known[k].word)))
                flags |= known[k].flag;
    }
    return flags; /* a word it doesn't know: ignored */
}

u32 Proj_Source(Project *p) {
    return p && p->remote ? p->remote->flags : 0;
}

ProjKind Proj_Kind(Project *p) {
    if (!Proj_IsRemote(p))
        return Proj_Local;
    return (p->remote->flags & Source_InSight) ? Proj_InSight : Proj_Whole;
}

/* paused or not: said with each refresh from now (the word `paused` in its
 * flags), to a source that builds what is in sight; the others are simply
 * not asked meanwhile */
void Proj_Pause(Project *p, b32 on) {
    if (Proj_Kind(p) == Proj_InSight)
        p->remote->paused = on;
}

/* A place is where a project is, as the window keeps it (one line, its
 * parts separated by tabs):
 *
 *   [--with=PROGRAM]  LOCATION  [ARG...]
 *
 * LOCATION is a path here, or HOST:path on another machine (as scp writes
 * it; HOST is a remote the settings describe, remote.HOST, or a host ssh
 * reaches as it is). What is there on this machine under that very name
 * (a folder with a colon in it) is a path here: what exists beats a guess. PROGRAM, when given, is the source that serves it in
 * lopan's place (`lopan --with PROGRAM`); the ARGs are that source's, each
 * escaped as a field.
 *
 * Is it served by a source (lopan elsewhere, or another program), not read
 * here as a directory? *with, *host and *dir (any may be 0): the program
 * (empty: lopan), the machine (empty: this one), and the path with its
 * arguments after it. Slices of `place`. */
b32 Proj_PlaceIsRemote(String8 place, String8 *with, String8 *host, String8 *dir) {
    String8 program = Str8(0, 0);
    if (Str8HasPrefix(place, Str8Lit("--with="))) {
        program = Str8Skip(Str8Eat(&place, '\t'), 7);
    }
    String8 location = place;
    location = Str8Eat(&location, '\t');
    /* HOST:path. Not a Windows drive (C:\x), nor a path with a colon further on */
    String8 machine = Str8(0, 0);
    usize colon = Str8FindByte(location, ':');
    b32 named = colon != STR8_NOT_FOUND && colon > 1;
    if (colon == 1) {
        /* one letter is a drive, unless the settings say how that machine is reached */
        ArenaTemp t = ScratchGet(0, 0);
        named = Proj_RemoteSetting(t.arena, Str8Prefix(location, 1), 0).size != 0;
        ScratchRelease(t);
    }
    if (named) {
        String8 before = Str8Prefix(location, colon);
        b32 a_path = Str8FindByte(before, '/') != STR8_NOT_FOUND || Str8FindByte(before, '\\') != STR8_NOT_FOUND;
        if (!a_path)
            machine = before;
    }
    /* a file or folder here by that whole name: no other machine is meant */
    if (machine.size && OS_StatPath(location).kind != OS_Kind_None)
        machine = Str8(0, 0);
    if (!program.size && !machine.size)
        return b_false;
    if (with)
        *with = program;
    if (host)
        *host = machine;
    if (dir) {
        *dir = machine.size ? Str8Skip(place, colon + 1) : place;
        if (!dir->size || dir->str[0] == '\t')
            *dir = Str8Lit("."); /* HOST: alone is the home directory there */
    }
    return b_true;
}

/* one of a remote's settings: remote.NAME, or remote.NAME.WHAT; empty if not set */
String8 Proj_RemoteSetting(Arena *arena, String8 name, char const *what) {
    String8 key =
        what ? Str8F(arena, "remote.%.*s.%s", Str8Expand(name), what) : Str8F(arena, "remote.%.*s", Str8Expand(name));
    return Settings_Get((char const *)key.str);
}

/* A place as people read it: what is looked at, and who draws it if that is a
 * program of its own: "./program (mapper)", "box:/src". Not how it is
 * kept, with an option and tabs between its arguments. `whole`: the path as it
 * was given; else its last part */
String8 Proj_PlaceSaid(Arena *arena, String8 place, b32 whole) {
    String8 option = Str8Lit("--with="), with = Str8(0, 0), rest = place;
    if (Str8HasPrefix(rest, option))
        with = Str8PathBase(Str8Skip(Str8Eat(&rest, '\t'), option.size));
    String8 location = Str8Eat(&rest, '\t');
    if (!whole)
        location = Str8PathBase(location);
    if (!with.size)
        return Str8Copy(arena, location);
    return Str8F(arena, "%.*s (%.*s)", Str8Expand(location), Str8Expand(with));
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

/* `text` as one word for the shell, whatever is in it */
internal String8 sh_quoted(Arena *arena, String8 text) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutStr(&o, Str8Lit("'"));
    for (usize k = 0; k < text.size; k++) {
        if (text.str[k] == '\'')
            OutStr(&o, Str8Lit("'\\''"));
        else
            OutStr(&o, Str8(text.str + k, 1));
    }
    OutStr(&o, Str8Lit("'"));
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* hello N: the two ends say which protocol they speak, before anything is
 * opened. True if the source speaks this one; else *error says what is the
 * matter and what to do, in words for whoever typed the command. Who that
 * is differs: with a `host` it is somebody whose lopan on another machine
 * is older than the one here, or whose shell there prints a greeting; without
 * one it is who wrote the source. */
internal b32 remote_hello(Remote *r, Arena *arena, String8 with, String8 program, String8 host, String8 *error) {
    String8 answer;
    String8 mine = Str8F(arena, "%u", REMOTE_PROTOCOL);
    r->last_word = Str8(0, 0);
    if (!remote_ask(r, arena, "hello", mine, &answer)) {
        if (r->dead)
            return b_false;
        /* what is neither ok nor no is said where the opening ends (Proj_OpenRemote): the same there for `open` */
        String8 heard = Str8Prefix(answer, Min(answer.size, (usize)120));
        if (!Str8Match(r->last_word, Str8Lit("no")))
            return b_false;
        if (host.size && !with.size) /* (a program of its own there is not lopan) */
            *error = Str8F(arena, TRF("lopan on %.*s is older than this one (%s): update lopan there"),
                           Str8Expand(host), LOPAN_VERSION);
        else
            *error = Str8F(arena,
                           "`%.*s` does not say which protocol it speaks (it answered: %.*s). It may be older "
                           "than protocol %u, or not a source for lopan",
                           Str8Expand(program), Str8Expand(heard), REMOTE_PROTOCOL);
        return b_false;
    }
    String8 f[2]; /* PROTOCOL [WHO] */
    wire_fields(arena, answer, f, 2);
    u64 theirs = Str8ToU64(f[0], 10);
    if (f[0].size && theirs == REMOTE_PROTOCOL)
        return b_true;
    String8 who = f[1].size ? f[1] : program;
    if (host.size)
        who = Str8F(arena, "%.*s (%.*s)", Str8Expand(who), Str8Expand(host));
    if (!f[0].size) {
        *error = Str8F(arena, TRF("%.*s did not say which protocol it speaks; this lopan (%s) speaks %u"),
                       Str8Expand(who), LOPAN_VERSION, REMOTE_PROTOCOL);
        return b_false;
    }
    /* the older of the two is the one to update: said, as the numbers alone tell nobody what to do */
    String8 older = theirs < REMOTE_PROTOCOL ? who : Tr(Str8Lit("this lopan"));
    *error = Str8F(arena, TRF("%.*s speaks protocol %.*s, this lopan (%s) speaks %u. The older one is %.*s: update it"),
                   Str8Expand(who), Str8Expand(f[0]), LOPAN_VERSION, REMOTE_PROTOCOL, Str8Expand(older));
    return b_false;
}

/* The way to a source while it is being opened: there is no project yet by
 * which another thread could end it (Proj_InterruptOpening). One at a time. */
internal OS_Proc opening;
internal i32 opening_set;

internal void opening_starts(OS_Proc proc) {
    opening = proc;
    __atomic_store_n(&opening_set, 1, __ATOMIC_RELEASE);
}

internal void opening_over(void) {
    __atomic_store_n(&opening_set, 0, __ATOMIC_RELEASE);
}

/* what is being opened, ended now, from any thread: its next answer is waited for no more */
void Proj_InterruptOpening(void) {
    if (__atomic_load_n(&opening_set, __ATOMIC_ACQUIRE))
        OS_ProcKill(&opening);
}

/* the program a source is run by: its name's own setting (source.NAME), else as it was given */
internal String8 source_program(Arena *arena, String8 with) {
    String8 named = Settings_Get((char const *)Str8F(arena, "source.%.*s", Str8Expand(with)).str);
    return named.size ? named : with;
}

/* `PROGRAM serve` run here. exec: the shell becomes the source, so ending it ends that */
internal OS_Proc source_start(Arena *arena, String8 program, b32 quiet) {
    String8 command = Str8F(arena, "exec %.*s serve", Str8Expand(sh_quoted(arena, program)));
    String8 argv[3] = { Str8Lit("sh"), Str8Lit("-c"), command };
    OS_Proc proc = OS_ProcStart(argv, 3, Str8(0, 0), quiet);
    if (!proc.pid) {
        /* no sh (Windows without MSYS2 or Git): it is started without one */
        String8 direct[2] = { program, Str8Lit("serve") };
        proc = OS_ProcStart(direct, 2, Str8(0, 0), quiet);
    }
    return proc;
}

/* ---- which sources there are, and whether they fit (lopan sources) ---- */

/* Does the source speak this lopan's protocol? It is asked `hello` alone:
 * nothing is opened. One that says nothing in `ms` is ended */
SourceFit Proj_SourceFit(String8 with, u32 ms, Arena *arena) {
    SourceFit fit = { .state = Fit_NotRun };
    fit.program = source_program(arena, with);
    Remote *r = (Remote *)calloc(1, sizeof(Remote));
    r->kept = ArenaAlloc(MB(64));
    r->proc = source_start(arena, fit.program, b_true);
    r->wire.fd = r->proc.out;
    r->wire.until = OS_NowMs() + ms;
    r->wire.most = KB(64); /* a name and a number: whatever says more is no source */
    if (r->proc.pid) {
        String8 answer, f[2]; /* PROTOCOL [WHO] */
        b32 yes = remote_ask(r, arena, "hello", Str8F(arena, "%u", REMOTE_PROTOCOL), &answer);
        b32 late = r->dead && OS_NowMs() >= r->wire.until;
        if (yes)
            wire_fields(arena, answer, f, 2);
        if (late)
            OS_ProcKill(&r->proc);
        i32 code = OS_ProcStop(&r->proc);
        if (late)
            fit.state = Fit_Silent;
        else if (r->dead)
            fit.state = code == 126 || code == 127 ? Fit_NotRun : Fit_NoSource; /* (the shell's own) */
        else if (!yes)
            /* `no` is what one from before there was a hello says; anything else is no answer */
            fit.state = Str8Match(r->last_word, Str8Lit("no")) ? Fit_Older : Fit_NoSource;
        else {
            fit.protocol = (u32)Min(Str8ToU64(f[0], 10), (u64)0xffffffff);
            fit.who = f[1];
            fit.state = fit.protocol < REMOTE_PROTOCOL   ? Fit_Older
                        : fit.protocol > REMOTE_PROTOCOL ? Fit_Newer
                                                         : Fit_Yes;
        }
    }
    ArenaRelease(r->kept);
    free(r);
    return fit;
}

/* The sources the reader has: those opened with --with on this machine (the
 * recent places tell) and those the settings name (source.NAME). Each once,
 * by the program that is run */
String8 *Proj_SourcesKnown(Arena *arena, u32 *count) {
    String8 state = OS_UserDir(arena, OS_Dir_State), settings = Settings_Path(arena);
    String8 texts[2] = { state.size ? OS_FileRead(arena, Str8PathJoin(arena, state, Str8Lit("lopan/recent"))) : state,
                         settings.size ? OS_FileRead(arena, settings) : settings };
    u32 most = 0;
    for (u32 t = 0; t < 2; t++)
        for (usize i = 0; i <= texts[t].size; i++)
            most += i == texts[t].size || texts[t].str[i] == '\n';
    String8 *known = PushArray(arena, String8, most), lead = Str8Lit("source.");
    *count = 0;
    for (u32 t = 0; t < 2; t++) {
        while (texts[t].size) {
            String8 line = Str8Trim(Str8Eat(&texts[t], '\n')), with = { 0 }, host = { 0 };
            if (t == 0) {
                if (!Proj_PlaceIsRemote(line, &with, &host, 0) || host.size)
                    continue; /* (one on another machine would have to be reached first) */
            } else if (Str8HasPrefix(line, lead)) {
                usize end = lead.size;
                while (end < line.size && line.str[end] != ' ' && line.str[end] != '\t')
                    end++;
                with = Str8Skip(Str8Prefix(line, end), lead.size);
            }
            String8 program = source_program(arena, with);
            b32 there = !with.size;
            for (u32 k = 0; k < *count && !there; k++)
                there = Str8Match(source_program(arena, known[k]), program);
            if (!there)
                known[(*count)++] = with;
        }
    }
    return known;
}

internal void remote_close(Remote *r) {
    if (r->here) {
        serve_over(r->here);
        free(r->here);
    } else {
        if (!r->dead)
            wire_write(r->proc.in, Str8Lit("quit"), Str8(0, 0));
        OS_ProcStop(&r->proc);
    }
    ArenaRelease(r->kept);
    if (r->held)
        Idx_Release(r->held);
    if (r->news_arena)
        ArenaRelease(r->news_arena);
    if (r->stats_arena)
        ArenaRelease(r->stats_arena);
    free(r);
}

/* the project of a source that has answered `open` (f: ROOT NAME [FLAGS [GRAINS [MISSING]]]) and sent its first map. What
 * `r` says of the way there is copied */
internal Project *remote_project(Remote *r, String8 *f, String8 grain, u32 flags) {
    Arena *parena = ArenaAlloc(MB(16)); /* (some names: what is big is kept in `r`) */
    Project *p = PushStruct(parena, Project);
    p->arena = parena;
    p->file_arena = ArenaAlloc(MB(1));
    p->remote = r;
    r->name = Str8Copy(parena, r->name);
    r->with = Str8Copy(parena, r->with);
    r->host = Str8Copy(parena, r->host);
    r->via = Str8Copy(parena, r->via);
    r->dir = Str8Copy(parena, f[0]);
    r->args = Str8Copy(parena, r->args);
    r->grains = Str8Copy(parena, f[3]);
    r->missing = Str8Copy(parena, f[4]);
    p->name = Str8Copy(parena, f[1]);
    /* a directory of this machine is the project's root, whoever answers for it: its places, pins and labels are kept as
     * they always were, and agents and the window find each other by it */
    b32 files_here = !r->host.size && (r->flags & Source_Files) && OS_StatPath(r->dir).kind == OS_Kind_Dir;
    p->files_here = files_here;
    p->root = files_here ? r->dir : remote_home(parena, r->name, f[0], f[1]);
    p->grain = Str8Copy(parena, grain);
    p->file_grain = Str8Match(grain, Str8Lit("file"));
    p->iface_grain = Str8Match(grain, Str8Lit("interface"));
    p->quiet = (flags & Proj_Quiet) != 0;
    p->home = Lopan_Home(parena);
    return p;
}

/* Open the project at `dir` (its arguments after it, a tab before each)
 * with the source `with` on the machine `host`; either may be empty, not
 * both.
 *
 *   host   reached by the command in remote.HOST (one the shell reads:
 *          `ssh host`, `docker exec -i box`), else `ssh HOST`. Empty: the
 *          source is run here
 *   with   the program that serves the project, run as `PROGRAM serve`: a
 *          name the settings give another for (source.NAME), or a program
 *          on the PATH, or a path. Empty: lopan there (remote.HOST.lopan,
 *          else `lopan` on its PATH)
 *
 * 0 if not; *error says why. */
Project *Proj_OpenRemote(String8 with, String8 host, String8 dir, String8 grain, u32 flags, Arena *arena,
                         String8 *error) {
    *error = Str8(0, 0);
    String8 program = with;
    if (with.size) {
        program = source_program(arena, with);
    } else {
        program = Proj_RemoteSetting(arena, host, "lopan");
        if (!program.size)
            program = Str8Lit("lopan");
    }
    /* exec: the shell becomes the way to it, so ending it ends the
     * connection (Proj_Interrupt), not only a shell with ssh still running under it */
    String8 via = Str8(0, 0);
    String8 command;
    if (host.size) {
        /* The way there is the reader's own to write, for the shell
         * (remote.HOST). The host is not: it is whatever stood before a
         * colon, perhaps the name of a folder from somewhere else. It
         * reaches ssh as one word, whatever is in it, and never as an option. */
        via = Proj_RemoteSetting(arena, host, 0);
        if (!via.size && host.str[0] == '-') {
            *error = Str8F(arena, "%.*s is no name for a machine: it starts with a dash", Str8Expand(host));
            return 0;
        }
        if (!via.size)
            via = Str8F(arena, "ssh %.*s", Str8Expand(sh_quoted(arena, host)));
        command = Str8F(arena, "exec %.*s %.*s serve", Str8Expand(via), Str8Expand(program));
    } else {
        command = Str8F(arena, "exec %.*s serve", Str8Expand(sh_quoted(arena, program)));
    }
    Remote *r = (Remote *)calloc(1, sizeof(Remote));
    r->kept = ArenaAlloc(GB(16));
    /* its stderr is the terminal's: ssh may ask for a password there */
    if (host.size) {
        String8 argv[3] = { Str8Lit("sh"), Str8Lit("-c"), command };
        r->proc = OS_ProcStart(argv, 3, Str8(0, 0), b_false);
    } else {
        r->proc = source_start(arena, program, b_false);
    }
    r->wire.fd = r->proc.out;
    if (!r->proc.pid) {
        if (host.size)
            *error = Str8F(arena,
                           "lopan reaches %.*s through `sh`, and there is none on the PATH: on Windows, MSYS2 and "
                           "Git for Windows have one",
                           Str8Expand(host));
        else
            *error = Str8F(arena,
                           "`%.*s` could not be run: is it installed, and on the PATH? A script needs `sh`, which "
                           "MSYS2 and Git for Windows have",
                           Str8Expand(program));
        ArenaRelease(r->kept);
        free(r);
        return 0;
    }

    opening_starts(r->proc);

    /* which protocol, first: nothing is opened (a source may start a program) by one that speaks another */
    String8 answer = Str8(0, 0);
    b32 opened = remote_hello(r, arena, with, program, host, &answer);

    /* open DIR GRAIN [ARG...]: what follows the directory in the place (a tab,
     * then arguments for the source, a field each, as the command line gave them) */
    String8 args = dir;
    dir = Str8Eat(&args, '\t');
    String8 f[5]; /* ROOT NAME [FLAGS [GRAINS [MISSING]]] */
    if (opened) {
        String8 ask[2] = { dir, grain };
        Out o = OutMake();
        out_fields(&o, ask, 2);
        if (args.size) {
            OutStr(&o, Str8Lit("\t"));
            OutStr(&o, args); /* fields already */
        }
        opened = remote_ask(r, arena, "open", OutString(&o), &answer);
        ArenaRelease(o.arena);
        if (opened)
            wire_fields(arena, answer, f, 5);
    }
    if (!opened) {
        opening_over();
        i32 code = OS_ProcStop(&r->proc);
        b32 an_answer = Str8Match(r->last_word, Str8Lit("ok")) || Str8Match(r->last_word, Str8Lit("no"));
        if (!r->dead && !an_answer && host.size) {
            /* on another machine it is seldom the source: a shell's startup file there greets whoever comes */
            *error = Str8F(arena,
                           TRF("%.*s printed something before lopan could speak (%.*s). A shell's startup file "
                               "there does that: make it print nothing when the shell is not interactive"),
                           Str8Expand(host), (int)Min(r->last_word.size, 80), (char *)r->last_word.str);
        } else if (!r->dead && !an_answer) {
            /* neither yes nor no came back, but something else: the likeliest
             * mistake of a new source is a line of its own on stdout */
            *error = Str8F(arena,
                           "`%.*s` answered with something that is no answer: \"%.*s\". A source's stdout is "
                           "the connection, so what it has to say for itself belongs on stderr (docs/remote.md)",
                           Str8Expand(program), (int)Min(r->last_word.size, 80), (char *)r->last_word.str);
        } else if (!r->dead) {
            *error = Str8Copy(arena, answer);
        } else if (code == 127 && !host.size) {
            *error = Str8F(arena, "`%.*s` was not found: is it installed, and on the PATH? (--with takes a path too)",
                           Str8Expand(program));
        } else if (code == 127) {
            /* the shell there found no such command: an ssh command does not
             * get the login PATH, so a full path is surest */
            *error = Str8F(arena,
                           "`%.*s` was not found on %.*s: set remote.%.*s.lopan to its full path there "
                           "(docs/remote.md)",
                           Str8Expand(program), Str8Expand(host), Str8Expand(host));
        } else if (!host.size) {
            *error = Str8F(arena,
                           "`%.*s` is not a source for lopan: run as `%.*s serve` it ended without answering (exit %d)",
                           Str8Expand(program), Str8Expand(program), code);
        } else {
            *error = Str8F(arena, "nothing answered through `%.*s` (exit %d)", Str8Expand(command), code);
        }
        ArenaRelease(r->kept);
        free(r);
        return 0;
    }
    /* The map itself, before the project is taken for open: one that does not
     * come is a project that could not be opened, and no empty map */
    r->flags = source_flags(f[2]);
    b32 map_came = remote_index_fetch(r);
    opening_over();
    if (!map_came) {
        if (r->dead)
            *error = Str8F(arena, "the connection ended before the map came through `%.*s` (exit %d)",
                           Str8Expand(command), OS_ProcStop(&r->proc));
        else {
            *error = Str8F(arena, "`%.*s` opened the project but sent no map of it", Str8Expand(program));
            OS_ProcStop(&r->proc);
        }
        ArenaRelease(r->kept);
        free(r);
        return 0;
    }

    /* what it is called here: the machine, or the program that serves it */
    r->name = host.size ? host : Str8PathBase(with);
    r->with = with;
    r->host = host;
    r->via = via;
    r->args = args;
    return remote_project(r, f, grain, flags);
}

/* a directory of this machine opened over a way that is there, without its map yet; f: what it answered (remote_project).
 * False if it refused; *error says why */
internal b32 remote_opens(Remote *r, String8 dir, String8 grain, Arena *arena, String8 *f, String8 *error) {
    Out ask = OutMake();
    String8 asked[2] = { dir, grain }, answer;
    out_fields(&ask, asked, 2);
    b32 opened = remote_ask(r, arena, "open", OutString(&ask), &answer);
    ArenaRelease(ask.arena);
    if (!opened) {
        *error = Str8Copy(arena, answer);
        return b_false;
    }
    wire_fields(arena, answer, f, 5); /* ROOT NAME [FLAGS [GRAINS [MISSING]]] */
    r->flags = source_flags(f[2]);
    r->name = r->here ? f[1] : Str8Lit("lopan serve"); /* what is said to have ended, if it does */
    return b_true;
}

/* and with its map: `r` goes to the project, or is let go of */
internal Project *open_here(Remote *r, String8 dir, String8 grain, u32 flags, Arena *arena, String8 *error) {
    String8 f[5];
    b32 opened = remote_opens(r, dir, grain, arena, f, error);
    b32 map_came = opened && remote_index_fetch(r);
    opening_over();
    if (map_came)
        return remote_project(r, f, grain, flags);
    if (opened)
        *error = Str8Lit("the program that reads the project ended before the map came");
    remote_close(r);
    return 0;
}

/* questions answered in this program, by a call; flags: a project is opened with these */
internal Remote *remote_by_call(u32 flags) {
    Remote *r = (Remote *)calloc(1, sizeof(Remote));
    r->kept = ArenaAlloc(GB(16));
    r->here = (Serving *)calloc(1, sizeof(Serving));
    r->here->flags = flags;
    r->lean = (flags & Proj_Lean) != 0;
    return r;
}

/* The directory `dir` of this machine, asked the same questions as one elsewhere, but answered in this program, by a
 * call: nothing is started. 0 if not; *error says why */
Project *Proj_OpenHere(String8 dir, String8 grain, u32 flags, Arena *arena, String8 *error) {
    *error = Str8(0, 0);
    return open_here(remote_by_call(flags), dir, grain, flags, arena, error);
}

/* The same, answered by `lopan serve`, started for it: the lopan beside this program. Without one there, by a call */
Project *Proj_OpenServed(String8 dir, String8 grain, u32 flags, Arena *arena, String8 *error) {
    *error = Str8(0, 0);
    String8 near = Str8PathJoin(arena, Str8PathDir(OS_ExePath(arena)), Str8Lit("lopan" OS_EXE));
    OS_Proc proc = { 0 };
    if (OS_StatPath(near).kind == OS_Kind_File) {
        String8 argv[2] = { near, Str8Lit("serve") };
        proc = OS_ProcStart(argv, 2, Str8(0, 0), b_false);
    }
    if (!proc.pid)
        return Proj_OpenHere(dir, grain, flags, arena, error);
    Remote *r = (Remote *)calloc(1, sizeof(Remote));
    r->kept = ArenaAlloc(GB(16));
    r->proc = proc;
    r->wire.fd = proc.out;
    opening_starts(proc);
    if (remote_hello(r, arena, near, near, Str8(0, 0), error))
        return open_here(r, dir, grain, flags, arena, error);
    opening_over();
    if (!error->size)
        *error = Str8F(arena, "`%.*s` ended without answering", Str8Expand(near));
    remote_close(r);
    return 0;
}

/* those records of a part that are wanted (Idx_Nodes and so on), as they stand */
internal void part_print(String8 part, u32 what, Out *o) {
    static struct {
        char const *begins;
        u32 what;
    } const records[] = { { "a\t.\tlayer", 0 }, /* (which layers can be asked for: nobody can ask who reads this) */
                          { "n\t", Idx_Nodes },
                          { "a\t", Idx_Attrs },
                          { "e\t", Idx_Edges },
                          { "r\t", Idx_Refs } };
    while (part.size) {
        String8 line = Str8Eat(&part, '\n');
        for (u32 i = 0; i < ArrayCount(records); i++)
            if (Str8HasPrefix(line, Str8C(records[i].begins))) {
                if (what & records[i].what) {
                    OutStr(o, line);
                    OutStr(o, Str8Lit("\n"));
                }
                break;
            }
    }
}

/* The index of a directory here, written as it comes, a part at a time: it is never read. False, and why, if it did not
 * come whole */
b32 Proj_Print(String8 dir, String8 grain, u32 what, Out *o, Arena *arena, String8 *error) {
    String8 f[5];
    Remote *r = remote_by_call(0);
    if (!remote_opens(r, dir, grain, arena, f, error)) {
        remote_close(r);
        return b_false;
    }
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 answer;
    b32 came =
        remote_ask(r, t.arena, "index-delta", Str8F(t.arena, "\t%llu", (unsigned long long)index_part_size()), &answer);
    OutStr(o, Str8Lit("lopan\t1\n"));
    while (came) {
        String8 head = Str8Eat(&answer, '\n'); /* `full V[ more]`, then `V[ more]` */
        if (Str8HasPrefix(head, Str8Lit("full ")))
            head = Str8Skip(head, 5);
        String8 version = Str8Copy(arena, Str8Eat(&head, ' '));
        part_print(answer, what, o);
        if (!Str8Match(head, Str8Lit("more")))
            break;
        ArenaPopTo(t.arena, t.pos);
        came = remote_ask(r, t.arena, "index-part", version, &answer);
    }
    if (!came)
        *error = Str8Copy(arena, answer);
    ScratchRelease(t);
    remote_close(r);
    return came;
}

internal Paint *paints_parse(Arena *arena, String8 paint, u32 *count);

internal TextSpan *spans_parse(Arena *arena, String8 spans, u32 *count);

/* A node's page K, or that of one of its tabs, asked as a file is (files:
 * ID K [TAB]) and answered with one t record, ID TEXT SPANS HUNKS K [TAB],
 * read here and nowhere else: a page is not the node's text, which stays as
 * it is (docs/remote.md, Pages). The panel is asked for as ID K TAB panel
 * KEY [N [shown]], N only if other cells have that key, and its answer ends in the
 * same; N may be missing there. One with what is hidden, unasked for, is dropped. What the source finds in all of a tab: ID K
 * TAB find TEXT, and the answer ends in the same and in how many pages it has */
b32 Proj_Page(Project *p, PageAsk const *ask, Arena *arena, PageAnswer *page) {
    MemZero(page, sizeof(*page));
    if (!Proj_IsRemote(p))
        return b_false;
    ArenaTemp t = ScratchGet(&arena, 1);
    Out o = { .arena = t.arena };
    u8 *start = t.arena->base + t.arena->pos;
    OutField(&o, ask->id);
    OutF(&o, "\t%u", ask->k);
    if (ask->tab.size) {
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, ask->tab);
    }
    if (ask->panel) {
        OutStr(&o, Str8Lit("\tpanel\t"));
        OutField(&o, ask->key);
        if (ask->nth != NODE_NONE)
            OutF(&o, "\t%u", ask->nth);
        if (ask->shown)
            OutStr(&o, ask->nth != NODE_NONE ? Str8Lit("\tshown") : Str8Lit("\t\tshown"));
    }
    if (ask->find.size) {
        OutStr(&o, Str8Lit("\tfind\t"));
        OutField(&o, ask->find);
    }
    OutStr(&o, Str8Lit("\n"));
    String8 body = Str8(start, (usize)(t.arena->base + t.arena->pos - start));
    String8 answer;
    b32 got = b_false;
    if (remote_ask(p->remote, t.arena, "files", body, &answer)) {
        for (String8 rest = answer; rest.size && !got;) {
            String8 line = Str8Eat(&rest, '\n');
            String8 fields;
            if (delta_mark(line, &fields) != Mark_File)
                continue;
            /* ID (the one asked) TEXT SPANS HUNKS K [TAB [panel KEY [N [shown]] | find TEXT [PAGES]]] */
            String8 part[10];
            wire_fields(t.arena, fields, part, 10);
            String8 what = ask->panel ? Str8Lit("panel") : ask->find.size ? Str8Lit("find") : Str8(0, 0);
            String8 of = ask->panel ? ask->key : ask->find;
            b32 as_asked = Str8Match(part[6], what) && Str8Match(part[7], of);
            if (!Str8Match(part[0], ask->id) || Str8ToU64(part[4], 10) != ask->k || !Str8Match(part[5], ask->tab) ||
                !as_asked)
                continue; /* not what was asked */
            if (ask->panel && part[8].size && Str8ToU64(part[8], 10) != ask->nth)
                continue; /* about another with that key */
            if (ask->panel && part[9].size && !ask->shown)
                continue; /* it was not asked to show anything */
            page->pages = ask->find.size ? (u32)Clamp((u64)1, Str8ToU64(part[8], 10), (u64)0xffffffff) : 0;
            page->text = Str8Copy(arena, part[1]);
            page->spans = spans_parse(arena, part[2], &page->span_count);
            got = b_true;
        }
    }
    ScratchRelease(t);
    return got;
}

/* find: MAX WORDS, answered MORE and then a line a hit, ID NAME KIND WHERE */
void Proj_Find(Project *p, String8 words, u32 max, Arena *arena, FindAnswer *found) {
    MemZero(found, sizeof(*found));
    found->result = Find_Refused;
    if (!(Proj_Source(p) & Source_Finds))
        return;

    ArenaTemp t = ScratchGet(&arena, 1);
    Out o = OutMake();
    OutF(&o, "%u\t", max);
    OutField(&o, words);
    String8 answer;
    b32 looked = remote_ask(p->remote, t.arena, "find", OutString(&o), &answer);
    ArenaRelease(o.arena);
    if (!looked) {
        found->refusal = Str8Copy(arena, answer);
        ScratchRelease(t);
        return;
    }

    String8 more = Str8Eat(&answer, '\n');
    found->result = Str8Match(more, Str8Lit("0")) ? Find_All : Str8Match(more, Str8Lit("1")) ? Find_More : Find_Unsaid;
    found->hits = PushArray(arena, FindHit, max);
    while (answer.size) {
        String8 field[7], line = Str8Eat(&answer, '\n');
        wire_fields(arena, line, field, 7);
        if (!field[0].size)
            continue; /* nothing to go to */
        if (found->count == max) {
            found->result = Find_More; /* more than was asked for */
            break;
        }
        FindHit *hit = &found->hits[found->count++];
        *hit = (FindHit){ field[0], field[1].size ? field[1] : field[0], field[2], field[3], .tab = field[4] };
        if (hit->tab.size) { /* (a page and a cell are of a tab) */
            hit->tab_page = (u32)Str8ToU64(field[5], 10);
            hit->at = field[6];
        }
    }
    ScratchRelease(t);
}

/* the connection ended now, from any thread: a question waiting on it
 * returns (the window quits while the network has gone quiet) */
void Proj_Interrupt(Project *p) {
    if (Proj_IsRemote(p) && !p->remote->here)
        OS_ProcKill(&p->remote->proc);
}

b32 Proj_WrittenHere(Project *p) {
    return p && (!p->remote || (!p->remote->host.size && !p->remote->with.size));
}

b32 Proj_Gone(Project *p) {
    return Proj_IsRemote(p) && p->remote->dead;
}

u64 Proj_WaitedMs(Project *p) {
    if (!Proj_IsRemote(p))
        return 0;
    u64 asked = __atomic_load_n(&p->remote->asked_ms, __ATOMIC_RELAXED);
    u64 now = OS_NowMs();
    return asked && now > asked ? now - asked : 0;
}

/* the machine it is on; empty: this one */
String8 Proj_RemoteHost(Project *p) {
    return Proj_IsRemote(p) ? p->remote->host : Str8(0, 0);
}

/* the remote's name and the directory there: "name\tdir"; empty for a local one */
String8 Proj_RemotePlace(Project *p, Arena *arena) {
    if (!Proj_IsRemote(p))
        return Str8(0, 0);
    return Str8F(arena, "%.*s\t%.*s", Str8Expand(p->remote->name), Str8Expand(p->remote->dir));
}

/* the place that opens this project again (Proj_PlaceIsRemote): its source,
 * its machine and the root it answered, its arguments; empty for a local one */
String8 Proj_PlaceAgain(Project *p, Arena *arena) {
    if (!Proj_IsRemote(p))
        return Str8(0, 0);
    Remote *r = p->remote;
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    if (r->with.size)
        OutF(&o, "--with=%.*s\t", Str8Expand(r->with));
    if (r->host.size)
        OutF(&o, "%.*s:", Str8Expand(r->host));
    OutStr(&o, r->dir);
    if (r->args.size)
        OutF(&o, "\t%.*s", Str8Expand(r->args));
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* might a refresh find something? Only a refresh can tell: it is asked
 * each time the window looks (Proj_Look) */
internal b32 remote_changed(Project *p) {
    (void)p;
    return b_true;
}

/* what a source said after a refresh answer, kept until Proj_Look hands
 * it to the window: say lines added to those not taken yet; stat lines,
 * when there are any, in place of the panel there was */
internal void remote_keep_news(Remote *r, String8 more) {
    Out says = OutMake(), stats = OutMake();
    for (String8 rest = more; rest.size;) {
        String8 line = Str8Eat(&rest, '\n');
        b32 stat = Str8Match(line, Str8Lit("stat")) || Str8HasPrefix(line, Str8Lit("stat\t"));
        if (!line.size)
            continue;
        OutStr(stat ? &stats : &says, line);
        OutStr(stat ? &stats : &says, Str8Lit("\n"));
    }
    if (OutString(&says).size) {
        if (!r->news_arena)
            r->news_arena = ArenaAlloc(GB(1));
        if (!r->news.size)
            ArenaClear(r->news_arena);
        r->news = Str8F(r->news_arena, "%.*s%.*s", Str8Expand(r->news), Str8Expand(OutString(&says)));
    }
    if (OutString(&stats).size) {
        if (!r->stats_arena)
            r->stats_arena = ArenaAlloc(GB(1));
        ArenaClear(r->stats_arena);
        r->stats = Str8Copy(r->stats_arena, OutString(&stats));
    }
    ArenaRelease(says.arena);
    ArenaRelease(stats.arena);
}

/* refresh, FLAGS, VIEW: CHANGED MS PARSED, then what the source has to
 * say, a line each. FLAGS are words: `paused` while the window is, `all`
 * when every file is to be looked at (Proj_Touch). The view goes with it
 * when it changed (else an empty line: as last said). With neither flags
 * nor view, the body is empty */
internal b32 remote_refresh_view(Project *p, String8 view) {
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(0, 0);
    String8 answer, f[3];
    b32 changed = b_false;
    r->read_changed = b_false;
    String8 flags = Str8(0, 0);
    if (r->paused && p->hinted)
        flags = Str8Lit("paused all");
    else if (r->paused)
        flags = Str8Lit("paused");
    else if (p->hinted)
        flags = Str8Lit("all");
    String8 body = Str8(0, 0);
    if (flags.size || view.size)
        body = Str8F(t.arena, "%.*s\n%.*s", Str8Expand(flags), Str8Expand(view));
    if (remote_ask(r, t.arena, "refresh", body, &answer)) {
        String8 first = Str8Eat(&answer, '\n');
        wire_fields(t.arena, first, f, 3);
        /* 2: the map is as it was, but not what is being read of it */
        changed = Str8Match(f[0], Str8Lit("1"));
        r->read_changed = Str8Match(f[0], Str8Lit("2"));
        p->last_ms = Str8ToU64(f[1], 10);
        p->last_parsed = (u32)Str8ToU64(f[2], 10);
        remote_keep_news(r, answer);
    }
    ScratchRelease(t);
    p->hinted = b_false;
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

internal void index_fetch_due(Remote *r) {
    if (r->index_stale || !r->held)
        remote_index_fetch(r);
}

/* what was said of the changes it came with is for this index alone */
internal void index_told(Remote *r, Index *ix) {
    ix->shown = Str8Copy(ix->arena, r->shown);
    ix->kinds = Str8Copy(ix->arena, r->kinds);
    ix->named = Str8Copy(ix->arena, r->named);
    r->shown = r->kinds = r->named = Str8(0, 0);
}

internal void remote_index(Project *p, Index *ix) {
    Remote *r = p->remote;
    index_fetch_due(r);
    index_told(r, ix);
    /* in sight only: an edge's other end may be out of sight, and is no mistake */
    ix->open_edges = (r->flags & Source_InSight) != 0;
    if (r->held) {
        Idx_Copy(ix, r->held);
        Idx_ClearError(r->held); /* told once: the record may be put right, and a later one has its own */
        Idx_Link(ix);
        if (r->flags & Source_BoxesRelative)
            boxes_absolute(ix);
    } else {
        /* it came, with nothing in it: the root alone, so there is still a map to show */
        Idx_AddNode(ix, Str8Lit("."), Str8(0, 0), Str8Lit("dir"), p->name, Str8(0, 0), 0, 0);
        Idx_Link(ix);
    }
}

/* An index given away: nobody can ask for a layer any more who has it. Those that could be asked for (layer-ask:NAME DRAWING
 * [WORDS]) are listed as all are (layer:NAME DRAWING), or go */
internal void layers_not_asked(Index *ix, b32 listed) {
    String8 lead = Str8Lit("layer-ask:");
    u32 kept = 0;
    for (u32 i = 0; i < ix->attr_count; i++) {
        Attr a = ix->attrs[i];
        if (Str8HasPrefix(a.key, lead) && Str8Match(Idx_Id(ix, a.id), Str8Lit("."))) {
            if (!listed)
                continue;
            a.key = Str8Cat2(ix->arena, Str8Lit("layer:"), Str8Skip(a.key, lead.size));
            a.value = Str8Eat(&a.value, ' ');
        }
        ix->attrs[kept++] = a;
    }
    ix->attr_count = kept;
}

Index *Proj_IndexNew(Project *p) {
    Remote *r = p->remote;
    if (r && r->lean)
        index_fetch_due(r);
    if (r && r->lean && r->held) {
        Index *ix = r->held;
        r->held = 0;
        index_told(r, ix);
        Idx_Link(ix);
        return ix;
    }
    Index *ix = Idx_Make();
    Proj_Index(p, ix);
    return ix;
}

Index *Proj_TakeIndex(Project *p, b32 layers) {
    Remote *r = p->remote;
    b32 as_it_stands = r && r->held && !r->index_stale && !(r->flags & (Source_InSight | Source_BoxesRelative));
    if (!as_it_stands) {
        Index *ix = Idx_Make();
        Proj_Index(p, ix);
        layers_not_asked(ix, layers);
        Idx_Link(ix);
        return ix;
    }
    Index *ix = r->held;
    r->held = 0; /* (the next look asks for all of it) */
    layers_not_asked(ix, layers);
    Idx_Link(ix);
    return ix;
}

/* The colours among a text's spans (LINE COL LEN CLASS ...): what a node's
 * own text shows of them. What else a span says is for pages (spans_parse) */
internal Paint *paints_parse(Arena *arena, String8 spans, u32 *count) {
    Paint *paints = PushArray(arena, Paint, count_lines(spans) + 1);
    *count = 0;
    while (spans.size) {
        String8 line = Str8Eat(&spans, '\n');
        if (!line.size)
            continue;
        Paint one = { 0 };
        one.line = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        one.col = (u16)Str8ToU64(Str8Eat(&line, '\t'), 10);
        one.len = (u16)Str8ToU64(Str8Eat(&line, '\t'), 10);
        String8 cls = Str8Eat(&line, '\t');
        if (!cls.size)
            continue; /* a span that says something else, and no colour */
        u64 code = Str8ToU64(cls, 10);
        one.cls = code < Paint_Count ? (u8)code : 0; /* one of a newer source: plain */
        paints[(*count)++] = one;
    }
    return paints;
}

/* The spans of a text, a line each: LINE COL LEN CLASS [KEY [NOTE [DST
 * [EDIT [PAGE [TAB [K [AT]]]]]]]], each field escaped as an index field (`spans` is the
 * t record's field, already unescaped once). In `arena` */
internal TextSpan *spans_parse(Arena *arena, String8 spans, u32 *count) {
    TextSpan *out = PushArray(arena, TextSpan, count_lines(spans) + 1);
    *count = 0;
    while (spans.size) {
        String8 line = Str8Eat(&spans, '\n');
        if (!line.size)
            continue;
        String8 f[13];
        wire_fields(arena, line, f, 13);
        TextSpan *sp = &out[(*count)++];
        sp->line = (u32)Str8ToU64(f[0], 10);
        sp->col = (u32)Str8ToU64(f[1], 10);
        sp->len = (u32)Str8ToU64(f[2], 10);
        sp->has_class = f[3].size != 0;
        sp->cls = (u8)Min(Str8ToU64(f[3], 10), (u64)Paint_Count); /* (past those there are: drawn plain) */
        sp->key = f[4];
        sp->note = f[5];
        sp->dst = f[6];
        sp->edit = f[7];
        sp->page = (u32)Str8ToU64(f[8], 10);
        sp->tab = f[9];
        sp->tab_page = (u32)Str8ToU64(f[10], 10);
        sp->at = f[11];
        sp->shown = Str8Match(f[12], Str8Lit("shown"));
    }
    return out;
}

/* a file's text, colours and changes, kept */
internal void remote_file_set(Remote *r, struct RemoteFile *f, String8 text, String8 paint, String8 hunks) {
    f->text = Str8Copy(r->kept, text);
    f->paints = paints_parse(r->kept, paint, &f->paint_count);
    f->hunks = Str8Copy(r->kept, hunks);
    f->held = b_true;
    f->lost = b_false;
}

/* files, an id a line: those not held, in one question; each comes as a t record.
 * One the source sends nothing for is held empty, so it is not asked again. False if one of them was asked for,
 * now or before, and no answer came */
internal b32 remote_files_fetch(Remote *r, String8 *paths, u32 count) {
    ArenaTemp t = ScratchGet(&r->kept, 1);
    Out o = { .arena = t.arena };
    u8 *start = t.arena->base + t.arena->pos;
    u32 asked = 0;
    for (u32 i = 0; i < count; i++) {
        struct RemoteFile *f = remote_file_find(r, paths[i]);
        if (paths[i].size && !(f && f->held)) {
            OutField(&o, paths[i]); /* escaped: a tab after it would be a page's number */
            OutStr(&o, Str8Lit("\n"));
            asked++;
        }
    }
    if (asked) {
        String8 body = Str8(start, (usize)(t.arena->base + t.arena->pos - start)), answer;
        b32 answered = remote_ask(r, t.arena, "files", body, &answer);
        if (answered)
            remote_take_files(r, t.arena, answer);
        for (u32 i = 0; i < count; i++) {
            struct RemoteFile *f = paths[i].size ? remote_file(r, paths[i]) : 0;
            if (f && !f->held) {
                remote_file_set(r, f, Str8(0, 0), Str8(0, 0), Str8(0, 0));
                f->lost = !answered;
            }
        }
    }
    ScratchRelease(t);
    b32 all = b_true;
    for (u32 i = 0; i < count && all; i++) {
        struct RemoteFile *f = remote_file_find(r, paths[i]);
        all = !(f && f->lost);
    }
    return all;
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
        String8 fields, line = Str8Eat(&rest, '\n');
        if (delta_mark(line, &fields) != Mark_File) {
            OutStr(&o, line);
            OutStr(&o, Str8Lit("\n"));
            continue;
        }
        String8 part[5]; /* ID TEXT SPANS HUNKS [K] */
        wire_fields(t.arena, fields, part, 5);
        if (part[4].size)
            continue; /* a page: not the node's text */
        remote_file_set(r, remote_file(r, part[0]), part[1], part[2], part[3]);
    }
    ScratchRelease(t);
    return Str8(start, (usize)(arena->base + arena->pos - start));
}

/* a file, asked for alone if it isn't held (the map asks for what it
 * lacks all at once, on the worker: Proj_Fetch) */
internal struct RemoteFile *remote_held(Project *p, String8 path) {
    Remote *r = p->remote;
    struct RemoteFile *f = remote_file(r, path);
    if (!f->held)
        remote_files_fetch(r, &path, 1);
    return f;
}

internal String8 remote_text(Project *p, String8 path) {
    return remote_held(p, path)->text;
}

internal Paint *remote_paint(Project *p, String8 path, u32 *count) {
    struct RemoteFile *f = remote_held(p, path);
    *count = f->paint_count;
    return f->paints;
}

internal ProjHunk *remote_hunks(Project *p, Arena *arena, String8 path, u32 *count) {
    String8 answer = remote_held(p, path)->hunks;
    ProjHunk *hunks = PushArray(arena, ProjHunk, count_lines(answer) + 1);
    *count = 0;
    while (answer.size) {
        String8 line = Str8Eat(&answer, '\n');
        if (!line.size)
            continue;
        ProjHunk *h = &hunks[(*count)++];
        h->line0 = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        h->line1 = (u32)Str8ToU64(Str8Eat(&line, '\t'), 10);
        h->only_removed = Str8Match(Str8Eat(&line, '\t'), Str8Lit("1"));
        h->old = Str8Unescape(arena, line);
    }
    return hunks;
}

b32 Proj_Held(Project *p, String8 path) {
    if (!Proj_IsRemote(p))
        return b_true;
    struct RemoteFile *f = remote_file_find(p->remote, path);
    return f && f->held;
}

b32 Proj_Stale(Project *p, String8 path, String8 *text, Paint **paints, u32 *paint_count) {
    if (!Proj_IsRemote(p))
        return b_false;
    struct RemoteFile *f = remote_file_find(p->remote, path);
    if (!f || f->held || !f->text.size)
        return b_false;
    *text = f->text;
    *paints = f->paints;
    *paint_count = f->paint_count;
    return b_true;
}

b32 Proj_Fetch(Project *p, String8 *paths, u32 count) {
    return !Proj_IsRemote(p) || !count || remote_files_fetch(p->remote, paths, count);
}

/* the grains the source offers, as words ("" for lopan's own) */
String8 Proj_Grain(Project *p) {
    return p->grain;
}

String8 Proj_Grains(Project *p) {
    return Proj_IsRemote(p) ? p->remote->grains : Str8(0, 0);
}

String8 Proj_GrainsMissing(Project *p) {
    return Proj_IsRemote(p) ? p->remote->missing : Str8(0, 0);
}

/* Cut the same project another way on the connection there is (grain): a
 * source with state (an attached process, what it learned) keeps it. False
 * if it does not do that: the window opens it again instead. */
internal String8 remote_view_change(Remote *r, Arena *arena, ProjView const *v);

/* The source cuts its map another way, on the connection there is. It is
 * told what the window shows first, if that changed since it was last told
 * (a refresh, as any other): a source that builds its map around what is
 * looked at would else cut it for a selection a second old. */
b32 Proj_SetGrain(Project *p, String8 grain, String8 chosen, ProjView const *view) {
    if (!Proj_IsRemote(p))
        return b_false;
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(0, 0);
    if (view) {
        String8 change = remote_view_change(r, t.arena, view);
        if (change.size)
            remote_refresh_view(p, change); /* what it says in answer is kept for the next look */
    }
    String8 answer;
    Out o = { .arena = t.arena };
    u8 *start = t.arena->base + t.arena->pos;
    OutField(&o, grain);
    if (r->flags & Source_Lights) {
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, chosen);
    }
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

/* what the window shows, as told (X0 Y0 X1 Y1 SCALE SEL OPEN); empty when
 * it is what was told last, as only a change is told */
internal String8 remote_view_change(Remote *r, Arena *arena, ProjView const *v) {
    Out o = { .arena = arena };
    u8 *start = arena->base + arena->pos;
    OutF(&o, "%.2f\t%.2f\t%.2f\t%.2f\t%.4f\t", v->x0, v->y0, v->x1, v->y1, v->scale);
    OutField(&o, v->selection);
    OutF(&o, "\t%.1f", v->open_px); /* a container this big on screen (sqrt(w*h)*SCALE) shows its children */
    String8 view = Str8(start, (usize)(arena->base + arena->pos - start));
    if (Str8Match(view, Str8(r->view_sent, r->view_sent_size)))
        return Str8(0, 0);
    r->view_sent_size = Min(view.size, sizeof(r->view_sent));
    MemCopy(r->view_sent, view.str, r->view_sent_size);
    return view;
}

/* A look for changes: at a source elsewhere one question, refresh, with
 * what is in sight when it changed; what the source has to say comes in its
 * answer. It waits on the network: the window asks on another thread. */
b32 Proj_Look(Project *p, ProjView const *v, Arena *arena, String8 *news, String8 *stats) {
    *news = *stats = Str8(0, 0);
    if (!Proj_IsRemote(p))
        return Proj_Changed(p) && Proj_Refresh(p);
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(&arena, 1);
    b32 changed = remote_refresh_view(p, v ? remote_view_change(r, t.arena, v) : Str8(0, 0));
    *news = Str8Copy(arena, r->news);
    *stats = Str8Copy(arena, r->stats);
    r->news = r->stats = Str8(0, 0);
    ScratchRelease(t);
    if (r->index_stale && !r->dead)
        changed = b_true; /* what changed before did not come: asked for again */
    return changed;
}

/* Edit_Apply for a remote project: the edit is made there */
b32 Proj_RemoteEdit(Project *p, String8 op, Out *undo, Out *message, Out *now) {
    Remote *r = p->remote;
    ArenaTemp t = ScratchGet(0, 0);
    String8 answer, f[4];
    b32 done = b_false;
    b32 was_there = !r->dead;
    if (remote_ask(r, t.arena, "edit", op, &answer)) {
        wire_fields(t.arena, answer, f, 4);
        done = Str8Match(f[0], Str8Lit("1"));
        OutStr(undo, f[1]);
        OutStr(message, f[2]);
        if (now)
            OutStr(now, f[3]);
    } else if (was_there && r->dead) {
        /* asked, and no answer: it may have been done all the same, and the undo went with the answer */
        OutStr(message, Str8Lit("the connection ended before the answer came: this may have been done"));
    } else {
        OutStr(message, answer);
    }
    ScratchRelease(t);
    return done; /* the caller refreshes */
}
