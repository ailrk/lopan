/*
 * Links between two maps of the window, all of it that has to do with the window; what an address is, and how it is asked for,
 * is in lopan_links.c.
 *
 * Something is chosen on one map. What does it stand for outside of that? A file's lines, or whatever its source says (`is`).
 * And which boxes of the other map are that (`where`)? Those are lit there. Neither source hears of the other, and an answer never
 * sets off another question: only what the user chose does.
 *
 * It happens by itself for the two that are seen side by side, once a choice has stood for a moment; for a map behind only when
 * the user picks "Show in ..." in the menu. Both have to be of this machine. Each question is asked on its map's worker, and a
 * slow one holds up only that. An answer that comes when something else was chosen meanwhile is dropped (`turn`).
 *
 * A program knows its files by the paths it was built with. Which folder there is which folder here is found from its list of files
 * (Folder_Find), once for each two maps, and again when that list or the files are others.
 *
 * Part of app_sdl.c: included there, and not compiled by itself.
 */

#define LINK_REST_MS 200 /* so long a choice stands before anything is asked */

internal b32 links_on(void) {
    return !Str8Match(Settings_Get("links"), Str8Lit("off"));
}

/* a map of files answers by itself: its boxes have files and lines */
internal b32 links_files(MapTab *tab) {
    return (Proj_Can(tab->proj) & Source_Files) != 0;
}

/* can it be asked what its boxes stand for (`says`), or which are something (else)? */
internal b32 links_may(MapTab *tab, b32 says) {
    if (!tab->proj || !View_Index(tab->view) || Proj_RemoteHost(tab->proj).size || Proj_Gone(tab->proj))
        return b_false;
    return links_files(tab) || (Proj_Source(tab->proj) & (says ? Source_Is : Source_Where)) != 0;
}

/* ---- the folder ---- */

/* the files of that map, as a number: another one, and the folder is looked for anew */
internal u64 links_files_hash(MapTab *files) {
    Index *ix = View_Index(files->view);
    if (files->files_of == ix)
        return files->files_hash;
    u64 hash = 1;
    for (u32 i = 0; i < ix->node_count; i++)
        if (ix->nodes[i].kind_id == Kind_File)
            hash = hash * 1099511628211ull ^ Str8Hash(ix->nodes[i].id);
    files->files_of = ix;
    files->files_hash = hash;
    return hash;
}

/* Its path is a file of the map beside it, whole and as it is: the program was built here, and nothing has to be found out */
internal b32 links_same_paths(LinkPaths const *paths, MapTab *files, Arena *arena, Folder *out) {
    String8 top = Str8Cat2(arena, Proj_Root(files->proj), Str8Lit("/"));
    for (u32 i = 0; i < paths->count; i++)
        if (Str8HasPrefix(paths->paths[i].s, top) &&
            Idx_Find(View_Index(files->view), Str8Skip(paths->paths[i].s, top.size)) != NODE_NONE) {
            *out = (Folder){ .there = { Proj_Root(files->proj) } };
            return b_true;
        }
    return b_false;
}

internal void links_go_on(App *a);
internal void links_light(App *a, MapTab *to, ViewLinked const *hits, u32 count, String8 note);
internal b32 link_folder_kept(App *a, Arena *arena, MapTab *there, MapTab *files, Folder *out);

/* what is known of those two; 0: nothing was asked yet */
internal LinkFolder *folder_of(App *a, MapNo there, MapNo here) {
    for (u32 i = 0; i < ArrayCount(a->links.folders); i++) {
        LinkFolder *f = &a->links.folders[i];
        if (f->there && f->there == there && f->here == here)
            return f;
    }
    return 0;
}

/* a place for those two: one of a map that is closed, or the one not used for longest */
internal LinkFolder *folder_new(App *a, MapNo there, MapNo here) {
    LinkFolder *f = &a->links.folders[0];
    for (u32 i = 0; i < ArrayCount(a->links.folders); i++) {
        LinkFolder *at = &a->links.folders[i];
        if (!at->there || !tab_of(a, at->there) || !tab_of(a, at->here)) {
            f = at;
            break;
        }
        if (at->used < f->used)
            f = at;
    }
    *f = (LinkFolder){ .there = there, .here = here, .arena = f->arena };
    return f;
}

/* the menus of its maps have a row for taking back what the user picked */
internal void folders_say(App *a) {
    for (u32 i = 0; i < a->tab_count; i++) {
        b32 picked = b_false;
        for (u32 k = 0; k < ArrayCount(a->links.folders); k++) {
            LinkFolder *f = &a->links.folders[k];
            picked |= f->picked && (f->there == a->tabs[i]->no || f->here == a->tabs[i]->no);
        }
        View_SetLinkChosen(a->tabs[i]->view, picked);
    }
}

internal void folder_work(MapTab *tab, Job *j) {
    Unused(tab);
    LinkEnd end = { .project = j->proj, .late = j->link_late };
    j->link_paths = Link_AskPaths(&end, j->arena);
    j->link_late = end.late;
}

internal void folder_done(MapTab *tab, Job *j) {
    App *a = tab->app;
    Links *l = &a->links;
    tab->link_late = j->link_late;
    LinkFolder *f = 0;
    for (u32 i = 0; i < ArrayCount(l->folders); i++)
        if (l->folders[i].there == tab->no && l->folders[i].turn == j->link_turn)
            f = &l->folders[i];
    MapTab *files = f ? tab_of(a, f->here) : 0;
    if (!files || !View_Index(files->view))
        return;
    /* (kept here: what is found points into both lists) */
    if (!f->arena)
        f->arena = ArenaAlloc(MB(32));
    ArenaClear(f->arena);
    f->found = (FolderFound){ 0 };
    f->known = b_true;
    ArenaTemp t = ScratchGet(0, 0);
    if (j->link_paths.state == Link_Answered) {
        Folder same;
        if (link_folder_kept(a, f->arena, tab, files, &f->found.folder)) {
            f->found.state = Folder_Found;
            f->picked = b_true;
        } else if (links_same_paths(&j->link_paths, files, t.arena, &same)) {
            f->found.state = Folder_Found;
            f->found.folder.there.s = Str8Copy(f->arena, same.there.s);
        } else {
            u32 count;
            PathHere *here = Files_Of(View_Index(files->view), t.arena, &count);
            f->found = Folder_Find(j->link_paths.paths, j->link_paths.count, here, count);
            String8 *own[] = { &f->found.folder.there.s, &f->found.folder.here.s, &f->found.other.there.s,
                               &f->found.other.here.s };
            for (u32 i = 0; i < ArrayCount(own); i++)
                *own[i] = Str8Copy(f->arena, *own[i]);
        }
    }
    f->paths = j->link_paths;
    f->paths.paths = PushArray(f->arena, PathThere, f->paths.count + 1);
    for (u32 i = 0; i < f->paths.count; i++)
        f->paths.paths[i].s = Str8Copy(f->arena, j->link_paths.paths[i].s);
    ScratchRelease(t);
    folders_say(a);
    if (l->waits && ((l->from == f->there && l->to == f->here) || (l->from == f->here && l->to == f->there)))
        links_go_on(a);
}

/* Is that still being asked, or does it wait for its turn? What waits goes when its map opens a place (jobs_drop), and nobody is told */
internal b32 folder_asked(MapTab *there, LinkFolder *f) {
    Job *j = there->job;
    if (j && j->work == folder_work && j->link_turn == f->turn)
        return b_true;
    for (j = there->waiting; j; j = j->next)
        if (j->work == folder_work && j->link_turn == f->turn)
            return b_true;
    return b_false;
}

/* Which folder of `there` is which of `files`? 0: it is asked for now, and folder_done has the answer */
internal LinkFolder *links_folder(App *a, MapTab *there, MapTab *files) {
    Links *l = &a->links;
    Index *ix = View_Index(there->view);
    /* (with its place: another program opened in that tab may have the same word, or none) */
    u64 word = Str8Hash(Idx_Attr(ix, ix->root, Str8Lit("paths"))) * 1099511628211ull ^ Str8Hash(there->place);
    u64 of = links_files_hash(files);
    LinkFolder *f = folder_of(a, there->no, files->no);
    b32 same = f && f->word == word && f->files == of;
    if (!f)
        f = folder_new(a, there->no, files->no);
    f->used = ++l->folder_turns;
    if (same && f->known)
        return f;
    if (same && folder_asked(there, f))
        return 0;
    f->known = f->picked = b_false;
    f->word = word;
    f->files = of;
    f->turn = ++l->folder_turns;
    Job *j = job_new(folder_work, folder_done, Str8(0, 0));
    j->quiet = b_true;
    j->link_turn = f->turn;
    j->link_late = there->link_late;
    job_start(there, j);
    return 0;
}

/* ---- the user says which it is ----
 *
 * What they picked is kept for these two together, that program and this folder, not for the path: many builds use the same one.
 * A file in the state directory, the newest first, a line each: HASH, the folder there, the folder here. The hash is of the two.
 * (A script keeps what it picks for as long as it runs) */

#define LINK_FOLDERS_KEPT 200

internal String8 link_folders_path(App *a, Arena *arena) {
    String8 state = a->scripted ? Str8(0, 0) : OS_UserDir(arena, OS_Dir_State);
    return state.size ? Str8PathJoin(arena, state, Str8Lit("lopan/link-folders")) : Str8(0, 0);
}

internal String8 link_folders_key(Arena *arena, MapTab *there, MapTab *files) {
    return HashToHex(
        arena, HashBytes(Str8Cat3(arena, grain_place(arena, there->place), Str8Lit("\n"), Proj_Root(files->proj))));
}

/* what was picked for them before; false: nothing */
internal b32 link_folder_kept(App *a, Arena *arena, MapTab *there, MapTab *files, Folder *out) {
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 path = link_folders_path(a, t.arena), key = link_folders_key(t.arena, there, files);
    b32 found = b_false;
    for (String8 rest = path.size ? OS_FileRead(t.arena, path) : Str8(0, 0); rest.size && !found;) {
        String8 line = Str8Eat(&rest, '\n');
        found = Str8Match(Str8Eat(&line, '\t'), key);
        if (found) {
            out->there.s = Str8Unescape(arena, Str8Eat(&line, '\t'));
            out->here.s = Str8Unescape(arena, line);
        }
    }
    ScratchRelease(t);
    return found;
}

/* folder 0: what was picked is forgotten */
internal void link_folder_keep(App *a, MapTab *there, MapTab *files, Folder const *folder) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 path = link_folders_path(a, t.arena), key = link_folders_key(t.arena, there, files);
    if (path.size) {
        Out o = OutMake();
        u32 lines = 0;
        if (folder) {
            String8 fields[] = { key, folder->there.s, folder->here.s };
            Wire_Put(&o, fields, ArrayCount(fields));
            OutStr(&o, Str8Lit("\n"));
            lines++;
        }
        for (String8 rest = OS_FileRead(t.arena, path); rest.size && lines < LINK_FOLDERS_KEPT;) {
            String8 line = Str8Eat(&rest, '\n'), about = line;
            if (!line.size || Str8Match(Str8Eat(&about, '\t'), key))
                continue;
            OutF(&o, "%.*s\n", Str8Expand(line));
            lines++;
        }
        OS_MakeDirs(Str8PathDir(path));
        OS_FileWritePrivate(path, OutString(&o));
        ArenaRelease(o.arena);
    }
    ScratchRelease(t);
}

/* What the user picked for the map worked on isn't so any more: it is found out, or asked, anew */
internal void links_folder_forget(App *a) {
    for (u32 i = 0; i < ArrayCount(a->links.folders); i++) {
        LinkFolder *f = &a->links.folders[i];
        MapTab *there = tab_of(a, f->there), *files = tab_of(a, f->here);
        if (!f->picked || !there || !files || (there != a->tab && files != a->tab))
            continue;
        link_folder_keep(a, there, files, 0);
        f->there = f->here = 0;
        f->picked = b_false;
    }
    folders_say(a);
    a->links.key = 0; /* (what is chosen is asked about anew) */
}

/* row `k` of what was asked about the two maps was picked */
internal void links_folder_picked(App *a, u32 k) {
    Links *l = &a->links;
    LinkFolder *f = folder_of(a, l->from, l->to);
    if (!f)
        f = folder_of(a, l->to, l->from);
    MapTab *there = f ? tab_of(a, f->there) : 0, *files = f ? tab_of(a, f->here) : 0;
    if (!there || !files || !there->proj || !files->proj || !f->known || f->found.state == Folder_Found || k > 1)
        return;
    if (k == 1)
        f->found.folder = f->found.other;
    f->found.state = Folder_Found;
    f->picked = b_true;
    link_folder_keep(a, there, files, &f->found.folder);
    folders_say(a);
    l->key = 0;
}

/* a row for a folder that it may be: as a question that a click answers with yes */
internal String8 links_ask_row(Arena *arena, MapTab *files, Folder const *folder) {
    String8 here = folder->here.s.size ? folder->here.s : Str8PathBase(Proj_Root(files->proj));
    String8 there = folder->there.s.size ? folder->there.s : Str8Lit(".");
    return Str8F(arena, TRF("%.*s here is %.*s there"), Str8Expand(View_Said(arena, here)),
                 Str8Expand(View_Said(arena, there)));
}

/* It can't be told which folder is which: that is said, and where there is a guess, asked */
internal void links_ask(App *a, MapTab *to, MapTab *files, FolderFound const *f) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 rows[LINK_ASKS];
    u32 count = 0;
    if (f->state == Folder_Alike || f->matched)
        rows[count++] = links_ask_row(t.arena, files, &f->folder);
    if (f->state == Folder_Alike)
        rows[count++] = links_ask_row(t.arena, files, &f->other);
    if (count == 1)
        rows[0] = Str8F(t.arena, TRF("%.*s  \xc2\xb7  %u of %u files fit"), Str8Expand(rows[0]), f->matched, f->under);
    char const *said = TRF("The program knows its files by other paths, and none is like the files here.");
    if (count == 1)
        said = TRF("The program knows its files by other paths. Is this right? A click says yes.");
    else if (count)
        said = TRF("The program knows its files by other paths, and two folders are alike. Click the right one.");
    links_light(a, to, 0, 0, Str8C(said));
    View_SetLinkAsk(to->view, rows, count);
    ScratchRelease(t);
}

/* ---- the other map is asked ---- */

/* what was found, on the map it is on. note: said at its foot */
internal void links_light(App *a, MapTab *to, ViewLinked const *hits, u32 count, String8 note) {
    Links *l = &a->links;
    if (l->show && (count || note.size) && to != a->tab)
        tab_show(to);
    else if (l->show && !count && !note.size)
        View_Toast(a->tab->view, TR("nothing there stands for this"), app_now(a));
    View_SetLinked(to->view, hits, count, note, l->show);
    l->show = b_false;
    a->dirty = b_true;
}

/* which boxes of a map of files: the first address that is one of its files */
internal void links_where_files(App *a, MapTab *to, Folder const *folder) {
    Links *l = &a->links;
    Index *ix = View_Index(to->view);
    ArenaTemp t = ScratchGet(0, 0);
    ViewLinked hit = { .share = 1 };
    String8 note = l->none;
    for (u32 i = 0; i < l->count; i++) {
        FileThere there;
        FileHere here;
        if (!folder || !Address_File(&l->addresses[i], t.arena, &there) ||
            !Folder_Here(folder, there.path, t.arena, &here.path))
            continue;
        here.part = there.part;
        FilesHit found = Files_Where(ix, &here);
        if (found.state == Files_Unknown)
            continue;
        if (found.state == Files_Changed) {
            note =
                Str8F(t.arena, TRF("Not found in %.*s: the code has changed"), Str8Expand(Str8PathBase(here.path.s)));
            break;
        }
        Node *n = &ix->nodes[found.node];
        hit.id = n->id;
        if (found.state == Files_Moved)
            note = Str8F(t.arena, TRF("The line has moved: it is %.*s, now at %u"), Str8Expand(n->name), n->line0);
        break;
    }
    links_light(a, to, &hit, hit.id.size ? 1 : 0, note);
    ScratchRelease(t);
}

internal void where_work(MapTab *tab, Job *j) {
    Unused(tab);
    LinkEnd end = { .project = j->proj, .late = j->link_late };
    j->link_where = Link_AskWhere(&end, j->link_at, j->link_count, j->arena);
    j->link_late = end.late;
}

internal void where_done(MapTab *tab, Job *j) {
    App *a = tab->app;
    tab->link_late = j->link_late;
    if (j->link_turn != a->links.turn)
        return;
    LinkWhere *w = &j->link_where;
    /* what the first address has that it knows something of */
    u32 first = NODE_NONE;
    for (u32 i = 0; i < w->count; i++)
        first = Min(first, w->hits[i].address);
    ViewLinked *hits = PushArray(j->arena, ViewLinked, w->count + 1);
    u32 count = 0;
    for (u32 i = 0; i < w->count; i++)
        if (w->hits[i].address == first)
            hits[count++] = (ViewLinked){ w->hits[i].id, (f32)w->hits[i].share, w->hits[i].through };
    String8 note = w->state == Link_Answered && !count && w->none_count ? w->nones[0].text : Str8(0, 0);
    links_light(a, tab, hits, count, note);
}

/* what was chosen is known by its addresses: on to the other map */
internal void links_go_on(App *a) {
    Links *l = &a->links;
    MapTab *from = tab_of(a, l->from), *to = tab_of(a, l->to);
    if (!from || !to || !links_may(from, b_true) || !links_may(to, b_false))
        return;
    b32 from_files = links_files(from), to_files = links_files(to);
    if (!l->count) {
        links_light(a, to, 0, 0, l->none);
        return;
    }
    b32 paths = b_false; /* (addresses of another kind need no folder) */
    for (u32 i = 0; i < l->count; i++)
        paths |= Str8Match(l->addresses[i].kind, Str8Lit("file"));
    Folder two = { .there = { Proj_Root(to->proj) } }, *folder = 0;
    if (from_files && to_files) {
        folder = &two;
    } else if (paths && from_files != to_files) {
        LinkFolder *known = links_folder(a, from_files ? to : from, from_files ? from : to);
        l->waits = !known;
        if (!known)
            return;
        folder = &known->found.folder;
        if (known->found.state != Folder_Found) {
            links_ask(a, to, from_files ? from : to, &known->found);
            return;
        }
    }
    if (to_files) {
        links_where_files(a, to, folder);
        return;
    }
    Job *j = job_new(where_work, where_done, Str8(0, 0));
    j->quiet = b_true;
    j->link_turn = l->turn;
    j->link_late = to->link_late;
    j->link_at = PushArray(j->arena, Address, l->count);
    for (u32 i = 0; i < l->count; i++) {
        FileThere file;
        Address at = l->addresses[i];
        if (from_files) { /* (written with this map's own paths: as the source there spells them) */
            FileHere here;
            if (!folder || !Address_File(&at, j->arena, &file))
                continue;
            here = (FileHere){ { Str8Skip(file.path.s, Proj_Root(from->proj).size + 1) }, file.part };
            if (!Folder_There(folder, here.path, j->arena, &file.path))
                continue;
            at = Address_OfFile(&file, j->arena);
        }
        j->link_at[j->link_count++] = (Address){ Str8Copy(j->arena, at.kind), Str8Copy(j->arena, at.fields) };
    }
    if (!j->link_count) {
        job_free(j);
        links_light(a, to, 0, 0, l->none);
        return;
    }
    job_start(to, j);
}

/* ---- what was chosen ---- */

internal void is_work(MapTab *tab, Job *j) {
    Unused(tab);
    LinkEnd end = { .project = j->proj, .late = j->link_late };
    LinkAsk ask = { .id = j->name };
    j->link_is = Link_AskIs(&end, &ask, j->arena);
    j->link_late = end.late;
}

internal void is_done(MapTab *tab, Job *j) {
    Links *l = &tab->app->links;
    tab->link_late = j->link_late;
    if (j->link_turn != l->turn)
        return;
    l->none = Str8Copy(l->arena, j->link_is.none);
    l->addresses = PushArray(l->arena, Address, j->link_is.count + 1);
    for (u32 i = 0; i < j->link_is.count; i++)
        l->addresses[l->count++] = (Address){ Str8Copy(l->arena, j->link_is.addresses[i].kind),
                                              Str8Copy(l->arena, j->link_is.addresses[i].fields) };
    links_go_on(tab->app);
}

/* `id` of `from`, on `to`. show: the user asked for it in the menu */
internal void links_begin(App *a, MapTab *from, MapTab *to, String8 id, b32 show) {
    Links *l = &a->links;
    if (!l->arena)
        l->arena = ArenaAlloc(MB(16));
    ArenaClear(l->arena);
    l->turn++;
    l->from = from->no;
    l->to = to->no;
    l->show = show;
    l->waits = b_false;
    l->addresses = 0;
    l->count = 0;
    l->none = Str8(0, 0);
    if (!links_files(from)) {
        Job *j = job_new(is_work, is_done, Str8(0, 0));
        j->quiet = b_true;
        j->name = Str8Copy(j->arena, id);
        j->link_turn = l->turn;
        j->link_late = from->link_late;
        job_start(from, j);
        return;
    }
    Index *ix = View_Index(from->view);
    u32 node = Idx_Find(ix, id);
    FileHere here;
    if (node != NODE_NONE && Files_Is(ix, node, &here)) {
        FileThere file = { { Str8Cat3(l->arena, Proj_Root(from->proj), Str8Lit("/"), here.path.s) }, here.part };
        l->addresses = PushArray(l->arena, Address, 1);
        l->addresses[l->count++] = Address_OfFile(&file, l->arena);
    }
    links_go_on(a);
}

/* nothing is lit by another map any more */
internal void links_out(App *a) {
    Links *l = &a->links;
    MapTab *to = tab_of(a, l->to);
    if (to)
        View_SetLinked(to->view, 0, 0, Str8(0, 0), b_false);
    l->turn++; /* (an answer on its way is for nobody) */
    l->to = 0;
    a->dirty = b_true;
}

/* ---- by itself, for the two that are seen ---- */

/* What is chosen on the map worked on, lit on the one beside it once it has stood for a moment. In ms: when it is to be looked at
 * again; -1: nothing is to come */
internal i64 links_step(App *a) {
    Links *l = &a->links;
    MapTab *from = a->tab, *to = 0;
    for (u32 i = 0; i < a->pane_count; i++)
        if (a->panes[i].tab != from)
            to = a->panes[i].tab;
    if (!to || !links_on() || !links_may(from, b_true) || !links_may(to, b_false) || job_modal(from) || job_modal(to)) {
        if (l->key && l->to)
            links_out(a);
        l->key = 0;
        return -1;
    }
    String8 id = View_Selection(from->view);
    u64 key = (Str8Hash(id) ^ (u64)from->no << 32 ^ to->no) | 1, now = OS_NowMs();
    if (key != l->key) {
        /* (what was lit by the choice before stays till the new one is asked about: else it would flicker) */
        if (l->to == from->no)
            links_out(a);
        l->key = key;
        l->since = now;
        l->asked = b_false;
    }
    if (l->asked)
        return -1;
    if (now - l->since < LINK_REST_MS)
        return (i64)(l->since + LINK_REST_MS - now);
    l->asked = b_true;
    if (id.size)
        links_begin(a, from, to, id, b_false);
    else if (l->to)
        links_out(a);
    return -1;
}

/* for the menu of each map: the others that may have what it shows */
internal void links_others(App *a) {
    ArenaTemp t = ScratchGet(0, 0);
    ViewOther *all = PushArray(t.arena, ViewOther, a->tab_count);
    u32 n = 0;
    for (u32 i = 0; i < a->tab_count; i++)
        if (a->tabs[i] != a->tab && links_on() && links_may(a->tab, b_true) && links_may(a->tabs[i], b_false))
            all[n++] = (ViewOther){ a->tabs[i]->no, tab_name(t.arena, a->tabs[i]) };
    View_SetOtherMaps(a->tab->view, all, n);
    ScratchRelease(t);
}

/* ---- what a program offers to do at a place of another map ----
 *
 * A debugger can halt at a line, whichever map shows it. The offer is a row in the menu of the box, with the program's name.
 *
 * Only the user's own click on that row sends anything (offer_picked, the one place that does). A window that a script drives shows
 * the row and sends nothing, and says so; no agent is told what is offered, nor has a word for it.
 *
 * A row keeps what it was made of when the menu opened: the program's map, its word, the address as that program spells it. If the
 * program doesn't offer just that any more, nothing is sent.
 *
 * Offered so far on maps of files: what their boxes stand for is known at once. Any other map would have to be asked first, and a
 * menu doesn't wait. */

/* what its source offers and marks, as the index it has now says */
internal SourceSays *source_says(MapTab *tab) {
    SourceSays *s = &tab->says;
    u64 turn = View_IndexTurn(tab->view);
    if (s->arena && s->of == turn)
        return s;
    if (!s->arena)
        s->arena = ArenaAlloc(MB(16));
    ArenaClear(s->arena);
    s->of = turn;
    s->offers = Offers_Of(View_Index(tab->view), s->arena);
    s->marks = Marks_Of(View_Index(tab->view), s->arena);
    return s;
}

/* may what this one says be shown on a map of files? */
internal b32 says_something(MapTab *tab) {
    if (!tab->proj || !View_Index(tab->view) || Proj_RemoteHost(tab->proj).size || Proj_Gone(tab->proj) ||
        links_files(tab))
        return b_false;
    SourceSays *s = source_says(tab);
    return s->offers.count || s->marks.count;
}

/* A menu can't wait for a program to name its files: they are asked for as soon as it has something to say about a map that is seen */
internal void offers_ready(App *a) {
    if (!links_on())
        return;
    for (u32 p = 0; p < a->pane_count; p++) {
        MapTab *files = a->panes[p].tab;
        if (!files->proj || !View_Index(files->view) || !links_may(files, b_true) || !links_files(files))
            continue;
        for (u32 i = 0; i < a->tab_count; i++)
            if (a->tabs[i] != files && says_something(a->tabs[i]))
                links_folder(a, a->tabs[i], files);
    }
}

/* the rows of one program for a box, whose lines are `here` */
internal void offers_of(App *a, MapTab *from, MapTab *files, FileHere const *here, Arena *arena) {
    Offering *o = &a->offering;
    SourceSays *says = source_says(from);
    LinkFolder *f = says->offers.count ? links_folder(a, from, files) : 0;
    if (!f || f->found.state != Folder_Found)
        return;
    Folder const *folder = &f->found.folder;
    Address at = Address_OfPlace(here, arena), *marked = PushArray(arena, Address, says->marks.count + 1);
    for (u32 i = 0; i < says->marks.count; i++) {
        MarkPlace place = Mark_Place(&says->marks.v[i], View_Index(files->view), folder, arena);
        if (place.node != NODE_NONE)
            marked[i] = Address_OfPlace(&place.at, arena);
    }
    FileThere there = { .part = here->part };
    if (!Folder_There(folder, here->path, arena, &there.path) || !Link_MayHave(&f->paths, there.path))
        return;
    OfferRow rows[OFFERS_MOST];
    u32 count = Offers_At(&says->offers, &at, 1, &says->marks, marked, rows);
    for (u32 i = 0; i < count && o->count < ArrayCount(o->rows); i++) {
        Offer const *offer = &says->offers.v[rows[i].offer];
        o->rows[o->count++] = (Offered){
            .from = from->no,
            .offer = { .word = Str8Copy(o->arena, offer->word),
                       .kind = Str8Copy(o->arena, offer->kind),
                       .text = Str8Copy(o->arena, offer->text) },
            .there = Address_OfFile(&there, o->arena),
        };
    }
}

internal String8 program_name(Arena *arena, MapTab *tab) {
    String8 name = Proj_With(arena, tab->place);
    return name.size ? name : tab_name(arena, tab);
}

/* a box's menu was opened: what is offered there */
internal void offers_step(App *a) {
    offers_ready(a);
    MapTab *files = a->tab;
    Offering *o = &a->offering;
    u32 node;
    u64 turn = files->proj ? View_MenuTurn(files->view, &node) : 0;
    if (!turn || (o->on == files->no && o->turn == turn))
        return;
    o->on = files->no;
    o->turn = turn;
    o->count = 0;
    if (!o->arena)
        o->arena = ArenaAlloc(MB(16));
    ArenaClear(o->arena);
    FileHere here;
    if (!links_on() || !links_may(files, b_true) || !links_files(files) ||
        !Files_Is(View_Index(files->view), node, &here))
        return;
    ArenaTemp t = ScratchGet(0, 0);
    for (u32 i = 0; i < a->tab_count; i++)
        if (a->tabs[i] != files && says_something(a->tabs[i]))
            offers_of(a, a->tabs[i], files, &here, t.arena);
    ViewOffer said[ArrayCount(o->rows)];
    for (u32 i = 0; i < o->count; i++)
        said[i] = (ViewOffer){ o->rows[i].offer.text, program_name(t.arena, tab_of(a, o->rows[i].from)) };
    View_SetMenuOffers(files->view, said, o->count);
    ScratchRelease(t);
}

internal void do_work(MapTab *tab, Job *j) {
    Unused(tab);
    LinkEnd end = { .project = j->proj };
    j->link_done = Link_Do(&end, &j->link_offer, j->link_at, j->arena);
}

/* what came of it, on the map where it was clicked */
internal void do_done(MapTab *tab, Job *j) {
    App *a = tab->app;
    MapTab *on = tab_of(a, j->link_on);
    View *v = on ? on->view : a->tab->view;
    LinkDone *d = &j->link_done;
    ArenaTemp t = ScratchGet(0, 0);
    String8 says = d->says.size             ? d->says
                   : d->state == Do_Done    ? TR("done")
                   : d->state == Do_Unknown ? TR("no answer came: it isn't known whether it was done")
                                            : TR("it was not done");
    says = Str8F(t.arena, "%.*s: %.*s", Str8Expand(program_name(t.arena, tab)), Str8Expand(says));
    if (d->state == Do_Done)
        View_Toast(v, says, app_now(a));
    else
        View_ToastBad(v, says, app_now(a));
    ScratchRelease(t);
    tab->next_refresh = 0; /* (what it marks now) */
    a->dirty = b_true;
}

/* does that program offer just this now? */
internal b32 still_offered(MapTab *from, Offer const *offer) {
    if (!from || !says_something(from))
        return b_false;
    Offers const *now = &source_says(from)->offers;
    for (u32 i = 0; i < now->count; i++)
        if (Str8Match(now->v[i].word, offer->word))
            return Str8Match(now->v[i].kind, offer->kind) && Str8Match(now->v[i].text, offer->text);
    return b_false;
}

/* The user clicked on row `k` of the menu opened as `turn`: from nowhere else is anything done */
internal void offer_picked(MapTab *on, u32 k, u64 turn) {
    App *a = on->app;
    Offering *o = &a->offering;
    if (o->on != on->no || o->turn != turn || k >= o->count)
        return;
    Offered *row = &o->rows[k];
    MapTab *from = tab_of(a, row->from);
    if (a->scripted) {
        View_ToastBad(on->view, TR("only a person's click does this: a script sent nothing"), app_now(a));
        return;
    }
    if (!still_offered(from, &row->offer)) {
        View_ToastBad(on->view, TR("this isn't offered any more"), app_now(a));
        return;
    }
    Job *j = job_new(do_work, do_done, Str8(0, 0));
    j->quiet = b_true;
    j->link_on = on->no;
    j->link_offer = (Offer){ .word = Str8Copy(j->arena, row->offer.word) };
    j->link_at = PushArray(j->arena, Address, 1);
    *j->link_at = (Address){ Str8Copy(j->arena, row->there.kind), Str8Copy(j->arena, row->there.fields) };
    job_start(from, j);
}
