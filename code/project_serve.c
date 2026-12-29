/*
 * The end that answers (docs/remote.md).
 *
 * A window, a command or an agent asks, one question at a time; the project is read, matched and changed here.
 *
 * Part of lopan_project.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- what changed, node by node (index-delta) ----
 *
 * Every record of an index belongs to one node: n, a, b and l to the node
 * they name, e and r to their source. A delta names the nodes whose
 * records changed (`node ID`) or are gone (`drop ID`), then the records
 * of the changed ones; the window drops those nodes' old records, adds the
 * new ones, and has the index as it is now. */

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
    Idx_Spare(st->rest, &st->rest_at); /* whoever asked takes these in now, and both are on one machine as a rule */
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
    Code_Index(st->p, ix);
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
    Paint *paints = Code_Paint(p, path, &count);
    for (u32 i = 0; i < count; i++)
        OutF(o, "%u\t%u\t%u\t%u\n", paints[i].line, paints[i].col, paints[i].len, paints[i].cls);
}

/* a file's changes, a line each: LINE0 LINE1 ONLY_REMOVED OLD */
internal void serve_hunks(Project *p, Arena *arena, String8 path, Out *o) {
    u32 count = 0;
    ProjHunk *hunks = Code_Hunks(p, arena, path, &count);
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
    if (!Code_FrontendCount(p)) {
        OutStr(o, Str8Lit("\nwarn\t\tno language frontends found"));
        return;
    }
    String8 missing = Code_Missing(p, arena);
    if (missing.size) {
        OutStr(o, Str8Lit("\nwarn\t\tno grammar installed for: %.*s  (shown as text)\t"));
        OutField(o, missing);
    }
}

/* layer NAME 1 [WORDS], layer NAME 0: a layer that needs the files is made here from now on, or not any more. What it says
 * comes with a later index. Among WORDS `user`: a person asked for it; those not known here are passed over */
internal b32 serve_layer(Serving *st, Arena *arena, String8 body, Out *o) {
    String8 f[3];
    Wire_Fields(arena, body, f, 3);
    return Served_Want(st->layers, f[0], Str8Match(f[1], Str8Lit("1")), refresh_flag(f[2], "user"), o);
}

/* one question answered: into `o`, and the word to answer with */
internal String8 serve_one(Serving *st, Arena *arena, String8 word, String8 body, Out *o) {
    Project **pp = &st->p;
    Project *p = *pp;
    String8 f[4];

    if (Str8Match(word, Str8Lit("hello"))) {
        /* hello N: the protocol spoken here, and who says so. Whether N is it is the asker's to judge */
        String8 answer[2] = { Str8F(arena, "%u", REMOTE_PROTOCOL), Str8Lit("lopan-code " LOPAN_VERSION) };
        Wire_Put(o, answer, 2);
        return Str8Lit("ok");
    }
    if (Str8Match(word, Str8Lit("open"))) {
        /* open DIR GRAIN: ok ROOT NAME FLAGS GRAINS */
        Wire_Fields(arena, body, f, 2);
        serve_rest_over(st);
        Served_Release(st->layers);
        st->layers = 0;
        if (p)
            Code_Close(p);
        *pp = p = Code_Open(f[0], f[1], st->flags);
        st->version = 0; /* another project: the next index is whole */
        st->greeted = b_false;
        if (!p) {
            OutF(o, "%.*s is not a directory there", Str8Expand(f[0]));
            return Str8Lit("no");
        }
        Code_KeepRunning(p);
        st->layers = Served_Make(p, (st->flags & Proj_Quiet) != 0);
        /* its grains. For one that isn't among them the map is cut by `def`, and says so by putting that first */
        char const *const own[] = { "file", "interface", "def", "block" };
        b32 known = b_false;
        for (u32 i = 0; i < ArrayCount(own); i++)
            known = known || Str8Match(p->grain, Str8C(own[i]));
        String8 grains = known ? Str8Lit("file interface def block") : Str8Lit("def file interface block");
        String8 answer[4] = { p->root, p->name,
                              Str8Lit("index-parts files edit-move edit-rename edit-remove edit-new edit-many"),
                              grains };
        Wire_Put(o, answer, 4);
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
            Code_Touch(p);
        b32 changed = Code_Refresh(p);
        u32 parsed = Code_LastParsed(p);
        if (st->edited) {
            changed = b_true;
            parsed += st->edited_parsed;
        }
        st->edited = b_false;
        st->edited_parsed = 0;
        changed |= Served_Look(st->layers, p, changed);
        OutF(o, "%u\t%llu\t%u", changed ? 1 : 0, (unsigned long long)Code_LastMs(p), parsed);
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
        Wire_Fields(arena, body, f, 1);
        Project *q = Code_Open(p->root, f[0], st->flags);
        if (!q) {
            OutStr(o, Str8Lit("the project could not be opened again"));
            return Str8Lit("no");
        }
        Code_KeepRunning(q);
        serve_rest_over(st);
        Code_Close(p);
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
                Wire_Put(o, none, 5);
                OutStr(o, Str8Lit("\n"));
                continue;
            }
            Out more = { .arena = more_arena }; /* its colours, then what changed */
            ArenaClear(more_arena);
            serve_paints(p, path, &more);
            usize paints = OutString(&more).size;
            serve_hunks(p, arena, path, &more);
            String8 record[4] = { path, Code_Text(p, path), Str8Prefix(OutString(&more), paints),
                                  Str8Skip(OutString(&more), paints) };
            OutStr(o, Str8Lit("t\t"));
            Wire_Put(o, record, 4);
            OutStr(o, Str8Lit("\n"));
        }
        ArenaRelease(more_arena);
    } else if (Str8Match(word, Str8Lit("edit"))) {
        /* edit OP: DONE UNDO MESSAGE NOW */
        Index *ix = Idx_Make();
        Code_Index(p, ix);
        Out undo = OutMake(), message = OutMake(), now = OutMake();
        b32 done = Code_Edit(p, ix, body, &undo, &message, &now);
        if (done || OutString(&undo).size) {
            /* Looked at again at once: an edit is held against what the files
             * were when the map was made, and the next edit, sent before any
             * refresh, would else be refused for this one's own change. */
            Code_Touch(p);
            Code_Refresh(p);
            st->edited = b_true;
            st->edited_parsed += Code_LastParsed(p);
        }
        String8 answer[4] = { done ? Str8Lit("1") : Str8Lit("0"), OutString(&undo), OutString(&message),
                              OutString(&now) };
        Wire_Put(o, answer, 4);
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
    Code_Close(st->p);
    if (st->sent_arena)
        ArenaRelease(st->sent_arena);
}

/* Answer questions on stdin, on stdout, until stdin ends or `quit`.
 * Nothing else may write to stdout meanwhile. */
void Code_Serve(u32 flags) {
    Wire *in = (Wire *)calloc(1, sizeof(Wire));
    in->fd = OS_STDIN;
    Serving st = { .flags = flags };
    b32 writes = b_false; /* an edit was asked for a moment ago */
    for (;;) {
        /* (what was done in the window may be several edits: the next comes at once) */
        if (writes && in->at == in->len && !OS_ReadWithin(in->fd, 1000)) {
            OS_EndWaits(b_false);
            writes = b_false;
        }
        /* A frontend that stays is ended when nothing was asked for a while: a refresh does that, but a window that is
         * paused, or behind a connection that sleeps, asks for none. Without one this waits as long as it takes */
        while (in->at == in->len && Code_FrontendsRunning(st.p) &&
               !OS_ReadWithin(in->fd, (u32)Min(front_idle_ms(), 60 * 60 * 1000)))
            Code_EndIdle(st.p);
        ArenaTemp t = ScratchGet(0, 0);
        String8 word, body;
        if (!Wire_Read(in, t.arena, &word, &body) || Str8Match(word, Str8Lit("quit"))) {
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
        Wire_Write(OS_STDOUT, answer, OutString(&o));
        ArenaRelease(o.arena);
        ScratchRelease(t);
        serve_ahead(&st);
    }
    serve_over(&st);
    free(in);
    if (writes)
        OS_EndWaits(b_false);
}

/* ---- the same, by a call ---- */

internal void *call_make(u32 flags) {
    Serving *st = (Serving *)calloc(1, sizeof(Serving));
    st->flags = flags;
    return st;
}

internal String8 call_ask(void *state, Arena *arena, String8 word, String8 body, Out *o) {
    return serve_one(state, arena, word, body, o);
}

internal void call_over(void *state) {
    serve_over(state);
    free(state);
}

CodeByCall const Code_ByCall = { call_make, call_ask, call_over };
