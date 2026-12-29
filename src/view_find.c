/*
 * The search box and a source that has more than the map shows. Part of view.c.
 *
 * What is typed is looked for in the index first, at once (run_search). A
 * source that says it can be asked (docs/remote.md, find) is then asked for
 * the same words, a moment after the last key, and what it has that is not
 * among the hits stands under them, set apart.
 *
 *   Ask_Typed     words are there, not asked yet: more may be typed
 *   Ask_Out       asked, no answer yet
 *   Ask_Answered  the answer to these very words is in v->found
 *   Ask_Late      no answer in time: it is said, and what comes yet is dropped
 *
 * One question is out at a time (find_out). An answer to words that have
 * changed since is dropped, and the new words are asked. While the source owes
 * that answer too long, the new words have none to hope for either, and that is
 * said (find_overdue).
 *
 * Going to one of them: it is no node here yet, so nothing can be selected.
 * It is asked for by its id (View_AskFor, view_kept.c): told to the source as if
 * it were the selection, until the node comes and the map goes there. It is let
 * go when the reader selects anything else, and with a word when it doesn't come.
 */

#define FIND_AFTER   0.3 /* seconds after the last key */
#define FIND_WAIT    5.0 /* and for an answer */
#define FIND_LETTERS 2   /* fewer than this say too little to ask for */
#define SEEK_LOOKS   3   /* answered looks for it to come in */

internal b32 source_finds(View *v) {
    return v->proj && (Proj_Source(v->proj) & Source_Finds) != 0;
}

/* what the source is called, for a word about it */
internal String8 source_name(View *v, Arena *arena) {
    String8 place = Proj_RemotePlace(v->proj, arena);
    return Str8Eat(&place, '\t');
}

/* the source owes an answer, to these words or to the ones before them, longer than one waits */
internal b32 find_overdue(View *v) {
    return v->find_out && v->now - v->find_asked >= FIND_WAIT;
}

/* are they the same letter, small or not? A space typed is any sign between two words, as in fuzzy() */
internal b32 letter_typed(u8 typed, u8 c) {
    u8 small = c >= 'A' && c <= 'Z' ? c + 32 : c;
    if (typed == ' ')
        return c < 0x80 && !(small >= 'a' && small <= 'z') && !(c >= '0' && c <= '9');
    return small == (typed >= 'A' && typed <= 'Z' ? typed + 32 : typed);
}

/* do the words stand in it as they were typed, and not their letters alone? */
internal b32 stands_whole(String8 words, String8 s) {
    for (usize at = 0; words.size && at + words.size <= s.size; at++) {
        usize n = 0;
        while (n < words.size && letter_typed(words.str[n], s.str[at + n]))
            n++;
        if (n == words.size)
            return b_true;
    }
    return b_false;
}

/* The view's own hits stand above the source's rows. But where one of those has the words whole, only the hits that have
 * them whole, too: the others, which have no more than their letters, go below */
internal void hits_part(View *v) {
    String8 words = Str8(v->query, v->query_len);
    b32 whole = b_false;
    for (u32 i = 0; i < v->find_row_count && !whole; i++) {
        FindHit const *hit = &v->found.hits[v->find_rows[i]];
        whole = stands_whole(words, hit->name) || stands_whole(words, hit->where);
    }
    v->hits_above = v->hit_count;
    if (!whole)
        return;
    u32 below[MAX_HITS], below_count = 0;
    v->hits_above = 0;
    for (u32 k = 0; k < v->hit_count; k++) {
        if (stands_whole(words, searched_in(N(v, v->hits[k]), words)))
            v->hits[v->hits_above++] = v->hits[k];
        else
            below[below_count++] = v->hits[k];
    }
    MemCopy(v->hits + v->hits_above, below, below_count * sizeof(below[0]));
}

/* The ones the view has not listed itself. That may be one that is on the map: the source knows more of it than its
 * name, or the view's list was full before it came to it. A row on a page is never in the view's list */
internal void find_rows_again(View *v) {
    v->find_row_count = 0;
    v->hits_above = v->hit_count;
    if (v->find_state != Ask_Answered)
        return;
    for (u32 i = 0; i < v->found.count && i < FIND_MAX; i++) {
        u32 node = Idx_Find(v->ix, v->found.hits[i].id);
        b32 listed = b_false;
        for (u32 k = 0; k < v->hit_count && !listed && !v->found.hits[i].tab.size; k++)
            listed = v->hits[k] == node;
        if (!listed)
            v->find_rows[v->find_row_count++] = i;
    }
    hits_part(v);
}

/* the words in the box were typed, or looked for again in a new index */
internal void find_typed(View *v) {
    String8 words = Str8(v->query, v->query_len);
    u32 letters = 0;
    for (usize i = 0; i < words.size; i++)
        letters += (words.str[i] & 0xc0) != 0x80;

    if (!source_finds(v) || letters < FIND_LETTERS) {
        v->find_state = Ask_None;
    } else if (v->find_state == Ask_None || !Str8Match(words, Str8(v->find_words, v->find_words_len))) {
        MemCopy(v->find_words, words.str, words.size);
        v->find_words_len = (u32)words.size;
        v->find_state = Ask_Typed;
        v->find_t0 = v->now;
    }
    find_rows_again(v);
}

/* now and then: is it time to ask, or to stop waiting? */
void View_FindTick(View *v, f64 now) {
    v->now = now;
    if (!v->searching || v->prompt != Prompt_Search) {
        v->find_state = Ask_None;
        return;
    }
    if (v->find_state == Ask_Typed && v->now - v->find_t0 >= FIND_AFTER && !v->find_out) {
        command(v, VCmd_Find, Str8(0, 0), FIND_MAX, Str8(v->find_words, v->find_words_len));
        v->find_out = b_true;
        v->find_state = Ask_Out;
        v->find_asked = v->now;
    } else if (v->find_state == Ask_Out && find_overdue(v)) {
        v->find_state = Ask_Late;
    }
}

/* seconds until View_FindTick has something to do; < 0: nothing */
internal f64 find_next(View *v, f64 now) {
    if (v->find_state == Ask_Typed && !v->find_out)
        return Max(0.0, FIND_AFTER - (now - v->find_t0));
    b32 awaited = v->find_state == Ask_Typed || v->find_state == Ask_Out;
    f64 left = FIND_WAIT - (now - v->find_asked);
    return awaited && v->find_out && left > 0 ? left : -1;
}

void View_SetFound(View *v, String8 words, FindAnswer const *answer) {
    v->find_out = b_false;
    b32 awaited = v->find_state == Ask_Out && Str8Match(words, Str8(v->find_words, v->find_words_len));
    if (!v->ix || !awaited)
        return;
    if (!v->find_arena)
        v->find_arena = ArenaAlloc(MB(64));
    ArenaClear(v->find_arena);
    v->found = *answer;
    v->found.refusal = Str8Copy(v->find_arena, answer->refusal);
    v->found.hits = PushArray(v->find_arena, FindHit, answer->count + 1);
    for (u32 i = 0; i < answer->count; i++) {
        FindHit const *hit = &answer->hits[i];
        v->found.hits[i] = (FindHit){ Str8Copy(v->find_arena, hit->id),
                                      Str8Copy(v->find_arena, hit->name),
                                      Str8Copy(v->find_arena, hit->kind),
                                      Str8Copy(v->find_arena, hit->where),
                                      Str8Copy(v->find_arena, hit->tab),
                                      Str8Copy(v->find_arena, hit->at),
                                      hit->tab_page };
    }
    v->find_state = Ask_Answered;
    find_rows_again(v);
    if (!v->hit_at && v->hits_above < v->hit_count)
        v->hit_key = 0; /* nobody has chosen a row yet: the first is another now */
    hit_again(v);
}

/* ---- going to one that is not on the map yet ---- */

/* said when what the source found can't be brought here */
internal void seek_failed(View *v, f64 now) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 name = source_name(v, t.arena);
    View_Toast(v, Str8F(t.arena, TRF("%.*s found it, but did not put it on the map"), Str8Expand(name)), now);
    ScratchRelease(t);
}

/* false: its id is too long to be asked for */
internal b32 seek_id(View *v, String8 id) {
    if (id.size > sizeof(v->asked_id))
        return b_false;
    View_AskFor(v, id);
    v->asked_looks = 0;
    ask(v, VCmd_Look); /* now, and not at the next look's time */
    return b_true;
}

internal PageLink hit_leads(FindHit const *hit) {
    return (PageLink){ .dst = hit->id, .tab = hit->tab, .at = hit->at, .tab_page = hit->tab_page };
}

internal void seek(View *v, FindHit const *hit) {
    PageLink to = hit_leads(hit);
    if (hit->tab.size ? !editor_seeks(v, &to, b_true) : !seek_id(v, hit->id))
        seek_failed(v, v->now);
}

String8 View_Sought(View *v) {
    return v->asked_id_len ? View_AskedFor(v) : v->sel_id;
}

/* (had it come, the index that brought it would have ended the asking) */
b32 View_Looked(View *v, f64 now) {
    if (!v->asked_id_len || !v->ix || asked_waits(v) || ++v->asked_looks < SEEK_LOOKS)
        return b_false;
    b32 by_link = sought_by_link(v);
    u32 back_to = v->hist.to;
    View_AskedDrop(v);
    if (history_asked(v, back_to, b_false))
        return b_true;
    if (by_link)
        View_Toast(v, TR("not on the map now"), now);
    else
        seek_failed(v, now);
    return b_true;
}

/* is what was asked for on the map already, having waited for a value being typed? */
internal b32 asked_due(View *v) {
    return v->asked_id_len && v->ix && !asked_waits(v) && Idx_Find(v->ix, View_AskedFor(v)) != NONE;
}

/* there now, as at the index that brought it */
internal void asked_go(View *v) {
    u32 node = Idx_Find(v->ix, View_AskedFor(v));
    history_keep(v);
    if (history_asked(v, v->hist.to, b_true))
        return;
    b32 into_page = v->editor.sought.on;
    if (!sought_by_link(v))
        searched_add(v, node);
    go_to(v, node, b_true); /* (nothing is asked for any more) */
    v->editor.sought.on = into_page;
    editor_sought_came(v);
}

/* ---- the rows under the search box ---- */

/* how many there are to pick from: the view's own hits, and the source's among them (hits_part) */
internal u32 hits_all(View *v) {
    return v->hit_count + v->find_row_count;
}

/* the source's hit in that row; 0: the row is one of the view's own */
internal FindHit const *hit_found(View *v, u32 k) {
    u32 above = Min(v->hits_above, v->hit_count);
    return k < above || k - above >= v->find_row_count ? 0 : &v->found.hits[v->find_rows[k - above]];
}

/* ... and the node of one of the view's own */
internal u32 hit_node(View *v, u32 k) {
    return v->hits[k < v->hits_above ? k : k - v->find_row_count];
}

internal String8 hit_id(View *v, u32 k) {
    FindHit const *hit = hit_found(v, k);
    return hit ? hit->id : N(v, hit_node(v, k))->id;
}

/* what the row is, as a number: of two rows of one page the ids are the same */
internal u64 hit_key(View *v, u32 k) {
    FindHit const *hit = hit_found(v, k);
    u64 key = Str8Hash(hit_id(v, k));
    if (hit && hit->tab.size)
        key = ((key * 31 + Str8Hash(hit->tab)) * 31 + hit->tab_page) * 31 + Str8Hash(hit->at);
    return key;
}

/* The row that Enter takes is held by what it is, and not by its place: the
 * list is made again at each index, and something may have come above it. */
internal void hit_hold(View *v, u32 k) {
    v->hit_at = k;
    v->hit_key = k < hits_all(v) ? hit_key(v, k) : 0;
}

/* a new list: the row held, where it is now; no row if it is gone; the first if none was held */
internal void hit_again(View *v) {
    if (!v->hit_key) {
        hit_hold(v, 0);
        return;
    }
    v->hit_at = NONE;
    for (u32 k = 0; k < hits_all(v) && v->hit_at == NONE; k++)
        if (hit_key(v, k) == v->hit_key)
            v->hit_at = k;
}

/* up or down the list, round its ends; from no row to the first, or the last */
internal void hit_step(View *v, b32 down) {
    u32 all = hits_all(v);
    if (!all)
        return;
    if (v->hit_at >= all)
        hit_hold(v, down ? 0 : all - 1);
    else
        hit_hold(v, (v->hit_at + (down ? 1 : all - 1)) % all);
}

/* the k-th of them is picked: gone to, or sought */
internal void hit_pick(View *v, u32 k) {
    u32 node = k < hits_all(v) ? Idx_Find(v->ix, hit_id(v, k)) : NONE;
    if (node != NONE) {
        FindHit const *hit = hit_found(v, k);
        searched_add(v, node);
        if (hit && hit->tab.size) {
            PageLink to = hit_leads(hit);
            editor_go(v, node, &to, b_true);
        } else {
            go_to(v, node, b_true);
        }
        /* the search may have given it more to open (a tab for what was found): that comes with a look */
        if (source_finds(v))
            ask(v, VCmd_Look);
    } else if (k < hits_all(v)) {
        seek(v, hit_found(v, k));
    }
    v->searching = b_false;
}

/* Enter when there is no row for it to take: the source is still to be heard, or the row held has gone */
internal b32 hit_awaited(View *v) {
    if (hits_all(v))
        return v->hit_at >= hits_all(v);
    return (v->find_state == Ask_Typed || v->find_state == Ask_Out) && !find_overdue(v);
}

/* What is said of the source, in the line above its rows; empty: nothing */
internal String8 find_said(View *v, Arena *arena) {
    if (v->find_state == Ask_None)
        return Str8(0, 0);
    String8 name = source_name(v, arena);
    char const *said;
    if (v->find_state == Ask_Late || (v->find_state == Ask_Typed && find_overdue(v)))
        said = TRF("%.*s did not answer");
    else if (v->find_state != Ask_Answered)
        said = TRF("asking %.*s\xe2\x80\xa6");
    else if (v->found.result == Find_Refused && v->found.refusal.size)
        return Str8F(arena, "%.*s: %.*s", Str8Expand(name), Str8Expand(v->found.refusal));
    else if (v->found.result == Find_Refused)
        said = TRF("%.*s did not answer");
    else if (v->found.result == Find_More)
        said = TRF("%.*s has more than these: type more");
    else if (v->find_row_count)
        said = TRF("%.*s also has");
    else if (v->hit_count)
        said = TRF("nothing more at %.*s");
    else
        said = TRF("nothing by that name, here or at %.*s");
    return Str8F(arena, said, Str8Expand(name));
}

/* what is said when the view itself has no hit, and no source is asked */
internal String8 no_hit_said(View *v) {
    if (v->proj && Proj_Kind(v->proj) == Proj_InSight)
        return TR("nothing loaded by that name; zoom in first");
    /* on code only names are looked through: a word that stands in a file's text is not "not there" */
    if (of_files(v))
        return TR("no name like that; the text in files isn't searched");
    return TR("nothing by that name");
}

internal f32 find_rows_h(View *v) {
    if (v->find_state == Ask_None)
        return 0;
    f32 rule = v->hits_above < v->hit_count ? U(v, 6) : 0; /* and under them, if any stand there */
    return (1 + v->find_row_count) * U(v, 22) + U(v, 6) + rule;
}

/* those of the view's own from the k-th row to the one before `end`; where the next one goes */
internal f32 draw_own_rows(View *v, f32 x, f32 y, f32 w, u32 k, u32 end) {
    for (; k < end; k++) {
        u32 node = hit_node(v, k);
        y = row(v, x, y, w, display_name(v, node), where_of(v, node), Hot_Hit, k, k == v->hit_at);
    }
    return y;
}

/* all of them, in the order of hit_found() */
internal void draw_hits(View *v, f32 x, f32 y, f32 w) {
    y = draw_own_rows(v, x, y, w, 0, v->hits_above);
    if (v->find_state == Ask_None)
        return;
    Gfx *g = v->g;
    f32 rh = U(v, 22), pad = U(v, 12), fs = U(v, 12);
    if (v->hits_above)
        g->rect(g->ctx, x + pad, y + U(v, 2), w - pad * 2, 1, v->pal.panel_line);

    ArenaTemp t = ScratchGet(0, 0);
    u8 cut[512];
    String8 shown;
    text_fit(v, Font_Sans, fs, find_said(v, t.arena), w - pad * 2, &shown, cut, sizeof(cut));
    g->text(g->ctx, Font_Sans, fs, x + pad, y + rh * 0.72f, shown, v->pal.dim, 0);
    y += rh;
    for (u32 i = 0; i < v->find_row_count; i++) {
        FindHit const *hit = &v->found.hits[v->find_rows[i]];
        u32 k = v->hits_above + i;
        y = row(v, x, y, w, hit->name, hit->where, Hot_Hit, k, k == v->hit_at);
    }
    if (v->hits_above < v->hit_count) {
        g->rect(g->ctx, x + pad, y + U(v, 2), w - pad * 2, 1, v->pal.panel_line);
        draw_own_rows(v, x, y + U(v, 6), w, v->hits_above + v->find_row_count, hits_all(v));
    }
    ScratchRelease(t);
}

internal void own_rows_said(View *v, Out *o, u32 k, u32 end) {
    for (; v->searching && v->prompt == Prompt_Search && k < end; k++) {
        String8 name = display_name(v, hit_node(v, k)), where = where_of(v, hit_node(v, k));
        OutF(o, "search_row %.*s\t%.*s\n", Str8Expand(name), Str8Expand(where));
    }
}

/* for a script (state) */
internal void find_state_said(View *v, Out *o) {
    own_rows_said(v, o, 0, v->hits_above);
    if (v->asked_id_len)
        OutF(o, "seeking %.*s\n", Str8Expand(View_AskedFor(v)));
    if (v->find_state == Ask_None)
        return;
    ArenaTemp t = ScratchGet(&o->arena, 1);
    OutF(o, "find %.*s\n", Str8Expand(find_said(v, t.arena)));
    for (u32 i = 0; i < v->find_row_count; i++) {
        FindHit const *hit = &v->found.hits[v->find_rows[i]];
        OutF(o, "find_row %.*s", Str8Expand(hit->id));
        if (hit->tab.size)
            OutF(o, " %.*s %u %.*s", Str8Expand(hit->tab), hit->tab_page, Str8Expand(hit->at));
        OutStr(o, Str8Lit("\n"));
    }
    own_rows_said(v, o, v->hits_above + v->find_row_count, hits_all(v));
    ScratchRelease(t);
}
