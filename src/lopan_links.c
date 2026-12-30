/*
 * Links between two maps, all of it that needs no window (lopan_links.h).
 */
#include "lopan_links.h"
#include "lopan_wire.h"

/* ---- addresses ---- */

internal b32 has_control(String8 s) {
    for (usize i = 0; i < s.size; i++)
        if (s.str[i] < 0x20 || s.str[i] == 0x7f)
            return b_true;
    return b_false;
}

/* what an escaped field stands for has one: `\n`, `\t` and `\r` are the ones an escape can bring */
internal b32 field_has_control(String8 field) {
    for (usize i = 0; i + 1 < field.size; i++) {
        if (field.str[i] != '\\')
            continue;
        i++; /* the letter is part of the escape: in `\\n` there is no line's end */
        if (field.str[i] == 'n' || field.str[i] == 't' || field.str[i] == 'r')
            return b_true;
    }
    return has_control(field);
}

b32 Address_Read(String8 line, Address *out) {
    *out = (Address){ 0 };
    if (line.size > ADDRESS_MOST)
        return b_false;
    for (String8 rest = line; rest.size;)
        if (field_has_control(Str8Eat(&rest, '\t')))
            return b_false;

    String8 rest = line, kind = Str8Eat(&rest, '\t');
    if (!kind.size || Str8FindByte(kind, ' ') != STR8_NOT_FOUND || Str8FindByte(kind, '\\') != STR8_NOT_FOUND)
        return b_false;
    *out = (Address){ kind, rest };
    return b_true;
}

/* digits and nothing else, nine of them at most; false if it is no such number */
internal b32 whole_number(String8 digits, u32 *out) {
    if (!digits.size || digits.size > 9)
        return b_false;
    for (usize i = 0; i < digits.size; i++)
        if (digits.str[i] < '0' || digits.str[i] > '9')
            return b_false;
    *out = (u32)Str8ToU64(digits, 10);
    return b_true;
}

/* no empty part, no `.` and no `..`: so that two spellings of one file are one text */
internal b32 path_is_plain(String8 path) {
    if (path.size && path.str[0] == '/')
        path = Str8Skip(path, 1);
    if (!path.size || path.str[path.size - 1] == '/')
        return b_false;
    while (path.size) {
        String8 part = Str8Eat(&path, '/');
        if (!part.size || Str8Match(part, Str8Lit(".")) || Str8Match(part, Str8Lit("..")))
            return b_false;
    }
    return b_true;
}

b32 Address_File(Address const *address, Arena *arena, FileThere *out) {
    *out = (FileThere){ 0 };
    if (!Str8Match(address->kind, Str8Lit("file")))
        return b_false;
    String8 field[4];
    Wire_Fields(arena, address->fields, field, 4);
    LineNo line0, line1;
    if (!path_is_plain(field[0]) || !whole_number(field[1], &line0) || !whole_number(field[2], &line1))
        return b_false;
    b32 all_of_it = !line0 && !line1;
    if (!all_of_it && (!line0 || line1 < line0))
        return b_false;
    *out = (FileThere){ { field[0] }, { line0, line1, field[3] } };
    return b_true;
}

internal Address file_address(String8 path, FilePart const *part, Arena *arena) {
    ArenaTemp t = ScratchGet(&arena, 1);
    Out o = { .arena = t.arena };
    u8 *start = t.arena->base + t.arena->pos;
    OutField(&o, path);
    OutF(&o, "\t%u\t%u", part->line0, part->line1);
    if (part->name.size) {
        OutStr(&o, Str8Lit("\t"));
        OutField(&o, part->name);
    }
    String8 fields = Str8(start, (usize)(t.arena->base + t.arena->pos - start));
    Address address = { Str8Lit("file"), Str8Copy(arena, fields) };
    ScratchRelease(t);
    return address;
}

Address Address_OfFile(FileThere const *file, Arena *arena) {
    return file_address(file->path.s, &file->part, arena);
}

Address Address_OfPlace(FileHere const *file, Arena *arena) {
    return file_address(file->path.s, &file->part, arena);
}

void Address_Write(Out *o, Address const *address) {
    OutStr(o, address->kind);
    if (address->fields.size) {
        OutStr(o, Str8Lit("\t"));
        OutStr(o, address->fields);
    }
}

internal b32 lines_meet(FilePart a, FilePart b) {
    b32 whole = !a.line0 || !b.line0;
    return whole || (a.line0 <= b.line1 && b.line0 <= a.line1);
}

b32 Address_Meets(Address const *a, Address const *b) {
    if (!Str8Match(a->kind, b->kind))
        return b_false;
    if (!Str8Match(a->kind, Str8Lit("file")))
        return Str8Match(a->fields, b->fields);

    ArenaTemp t = ScratchGet(0, 0);
    FileThere x, y;
    b32 meets = Address_File(a, t.arena, &x) && Address_File(b, t.arena, &y) && Str8Match(x.path.s, y.path.s) &&
                lines_meet(x.part, y.part);
    ScratchRelease(t);
    return meets;
}

/* ---- folders ---- */

/* what is left of a path under a folder; false: it isn't under it. `/`: the top. Empty: where paths begin that have no `/` */
internal b32 path_under(String8 folder, String8 path, String8 *rest) {
    b32 from_top = path.size && path.str[0] == '/';
    if (!folder.size) {
        *rest = path;
        return !from_top;
    }
    if (Str8Match(folder, Str8Lit("/"))) {
        *rest = from_top ? Str8Skip(path, 1) : path;
        return from_top;
    }
    if (!Str8HasPrefix(path, folder) || path.size <= folder.size + 1 || path.str[folder.size] != '/')
        return b_false;
    *rest = Str8Skip(path, folder.size + 1);
    return b_true;
}

internal String8 path_joined(Arena *arena, String8 folder, String8 rest) {
    if (!folder.size)
        return Str8Copy(arena, rest);
    b32 ends_so = folder.str[folder.size - 1] == '/';
    return Str8F(arena, "%.*s%s%.*s", Str8Expand(folder), ends_so ? "" : "/", Str8Expand(rest));
}

b32 Folder_Here(Folder const *folder, PathThere path, Arena *arena, PathHere *out) {
    String8 rest;
    *out = (PathHere){ 0 };
    if (!path_under(folder->there.s, path.s, &rest))
        return b_false;
    out->s = path_joined(arena, folder->here.s, rest);
    return b_true;
}

b32 Folder_There(Folder const *folder, PathHere path, Arena *arena, PathThere *out) {
    String8 rest;
    *out = (PathThere){ 0 };
    if (!path_under(folder->here.s, path.s, &rest))
        return b_false;
    out->s = path_joined(arena, folder->there.s, rest);
    return b_true;
}

/* A name that so many files here have (index.js, mod.rs) says little, and each path of that name would be held against all of
 * them: it isn't counted, for a folder or against it */
#define NAMESAKES_MOST 200
/* A folder is taken if at least so many files are found by it, and they are at least half of the paths under it; and if no
 * other one for the same paths has half as many. Read off a trial with six programs: the right one had 90 of 100 paths and more, the
 * best wrong one 14 */
#define FOLDER_FILES_LEAST 3

typedef struct {
    Folder folder;
    u32 count;
} Vote;

/* the two folders left when what the paths share at their end is taken off, part by part. Their last parts are the same */
internal Folder folders_left(PathThere there, PathHere here) {
    String8 a = there.s, b = here.s;
    for (;;) {
        usize cut_a = Str8FindByteRev(a, '/'), cut_b = Str8FindByteRev(b, '/');
        String8 last_a = cut_a == STR8_NOT_FOUND ? a : Str8Skip(a, cut_a + 1);
        String8 last_b = cut_b == STR8_NOT_FOUND ? b : Str8Skip(b, cut_b + 1);
        if (!last_a.size || !Str8Match(last_a, last_b))
            break;
        b32 at_top = cut_a == 0; /* the `/` in front is kept: it is the top, and not nothing */
        a = cut_a == STR8_NOT_FOUND ? Str8(a.str, 0) : Str8Prefix(a, at_top ? 1 : cut_a);
        b = cut_b == STR8_NOT_FOUND ? Str8(b.str, 0) : Str8Prefix(b, cut_b);
        if (!a.size || at_top || !b.size)
            break;
    }
    return (Folder){ { a }, { b } };
}

internal u64 folder_key(Folder const *f) {
    u64 there = Str8Hash(f->there.s), here = Str8Hash(f->here.s);
    return there * 0x9e3779b97f4a7c15ull ^ here;
}

/* do two folders there have paths in common: the same, or one in the other? */
internal b32 folders_overlap(PathThere a, PathThere b) {
    String8 rest;
    return Str8Match(a.s, b.s) || path_under(a.s, b.s, &rest) || path_under(b.s, a.s, &rest);
}

FolderFound Folder_Find(PathThere const *paths, u32 path_count, PathHere const *files, u32 file_count) {
    FolderFound found = { .state = Folder_None };
    ArenaTemp t = ScratchGet(0, 0);

    /* the files here by their name: the last one of each, and before each the one before */
    Str8HashMap by_name = { .arena = t.arena };
    Str8HashMapReserve(&by_name, file_count);
    u32 *before = PushArray(t.arena, u32, file_count + 1);
    u32 *namesakes = PushArray(t.arena, u32, file_count + 1); /* up to each one, with it */
    for (u32 i = 0; i < file_count; i++) {
        b32 is_new;
        u64 *last = Str8HashMapAdd(&by_name, Str8PathBase(files[i].s), &is_new);
        before[i] = is_new ? NODE_NONE : (u32)*last;
        namesakes[i] = is_new ? 1 : namesakes[*last] + 1;
        *last = i;
    }

    /* the votes */
    Arena *grows = ArenaAlloc(GB(1));
    Vote *votes = GrowFrom(grows, Vote);
    u32 vote_count = 0;
    HashMap vote_of = { .arena = t.arena };
    b32 *counts = PushArray(t.arena, b32, path_count + 1); /* by path: its name isn't one that too many have */
    for (u32 i = 0; i < path_count; i++) {
        u64 *last = Str8HashMapFind(&by_name, Str8PathBase(paths[i].s));
        counts[i] = !last || namesakes[*last] <= NAMESAKES_MOST;
        if (!last || !counts[i])
            continue;
        for (u32 file = (u32)*last; file != NODE_NONE; file = before[file]) {
            Folder folder = folders_left(paths[i], files[file]);
            b32 is_new;
            u64 *vote = HashMapAdd(&vote_of, folder_key(&folder), &is_new);
            if (is_new) {
                *vote = vote_count++;
                GrowStruct(grows, Vote)->folder = folder;
            }
            votes[*vote].count++;
        }
    }

    /* the most, and whether that is enough */
    u32 best = 0;
    for (u32 i = 1; i < vote_count; i++)
        if (votes[i].count > votes[best].count)
            best = i;
    if (vote_count) {
        found.folder = votes[best].folder;
        found.matched = votes[best].count;
        for (u32 i = 0; i < path_count; i++) {
            String8 rest;
            found.under += counts[i] && path_under(found.folder.there.s, paths[i].s, &rest);
        }
        if (found.matched >= FOLDER_FILES_LEAST && 2 * found.matched >= found.under)
            found.state = Folder_Found;
    }

    /* another that would do as well? The one with the most of them */
    u32 other = NODE_NONE;
    for (u32 i = 0; i < vote_count && found.state == Folder_Found; i++) {
        b32 close = i != best && 2 * votes[i].count >= found.matched &&
                    folders_overlap(votes[i].folder.there, found.folder.there);
        if (close && (other == NODE_NONE || votes[i].count > votes[other].count))
            other = i;
    }
    if (other != NODE_NONE) {
        found.state = Folder_Alike;
        found.other = votes[other].folder;
    }
    ArenaRelease(grows);
    ScratchRelease(t);
    return found;
}

/* ---- a map of files ---- */

PathHere *Files_Of(Index *ix, Arena *arena, u32 *count) {
    u32 n = 0;
    for (u32 i = 0; i < ix->node_count; i++)
        n += ix->nodes[i].kind_id == Kind_File;
    PathHere *files = PushArray(arena, PathHere, n + 1);
    *count = 0;
    for (u32 i = 0; i < ix->node_count; i++)
        if (ix->nodes[i].kind_id == Kind_File)
            files[(*count)++] = (PathHere){ ix->nodes[i].id };
    return files;
}

/* the file a node is in, or is; NODE_NONE: it is in none */
internal u32 file_around(Index *ix, u32 node) {
    while (node != NODE_NONE && ix->nodes[node].kind_id != Kind_File)
        node = ix->nodes[node].parent;
    return node;
}

/* something with a name in the code: not the rest of the text between, nor a group that lopan made */
internal b32 is_definition(Node const *n) {
    b32 no_name = n->kind_id == Kind_Text || n->kind_id == Kind_Group || n->kind_id == Kind_File;
    return !no_name && n->name.size && n->line0;
}

/* `Shop::load` is `load` */
internal String8 last_name(String8 name) {
    for (usize i = name.size; i >= 2; i--)
        if (name.str[i - 1] == ':' && name.str[i - 2] == ':')
            return i < name.size ? Str8Skip(name, i) : name;
    return name;
}

b32 Files_Is(Index *ix, u32 node, FileHere *out) {
    *out = (FileHere){ 0 };
    u32 file = file_around(ix, node);
    if (file == NODE_NONE)
        return b_false;
    out->path.s = ix->nodes[file].id;
    if (node == file)
        return b_true;
    if (!ix->nodes[node].line0)
        return b_false; /* a group: its lines are here and there */
    out->part.line0 = ix->nodes[node].line0;
    out->part.line1 = ix->nodes[node].line1;
    /* a piece of text is of the definition around it */
    u32 named = node;
    while (named != file && !is_definition(&ix->nodes[named]))
        named = ix->nodes[named].parent;
    if (named != file)
        out->part.name = last_name(ix->nodes[named].name);
    return b_true;
}

/* the next node of all that is in `top`, a parent before its children; NODE_NONE after the last */
internal u32 next_within(Index *ix, u32 top, u32 node) {
    if (ix->nodes[node].first_child != NODE_NONE)
        return ix->nodes[node].first_child;
    while (node != top && ix->nodes[node].next_sibling == NODE_NONE)
        node = ix->nodes[node].parent;
    return node == top ? NODE_NONE : ix->nodes[node].next_sibling;
}

/* is it in a definition of that name, or one itself? */
internal b32 in_named(Index *ix, u32 file, u32 node, String8 name) {
    for (; node != file; node = ix->nodes[node].parent)
        if (is_definition(&ix->nodes[node]) && Str8Match(last_name(ix->nodes[node].name), name))
            return b_true;
    return b_false;
}

FilesHit Files_Where(Index *ix, FileHere const *asked) {
    FilesHit hit = { Files_Unknown, NODE_NONE };
    u32 file = Idx_Find(ix, asked->path.s);
    if (file == NODE_NONE || ix->nodes[file].kind_id != Kind_File)
        return hit;
    FilePart const *part = &asked->part;
    if (!part->line0)
        return (FilesHit){ Files_There, file };

    /* the smallest node with all of the lines, or, if none has, with the first of them; and what has the name */
    u32 all_of_them = NODE_NONE, first_of_them = NODE_NONE, namesake = NODE_NONE, namesakes = 0;
    for (u32 i = next_within(ix, file, file); i != NODE_NONE; i = next_within(ix, file, i)) {
        Node const *n = &ix->nodes[i];
        if (is_definition(n) && part->name.size && Str8Match(last_name(n->name), part->name)) {
            namesakes++;
            namesake = i;
        }
        if (!n->line0 || part->line0 < n->line0 || part->line0 > n->line1)
            continue;
        u32 *smallest = part->line1 <= n->line1 ? &all_of_them : &first_of_them;
        if (*smallest == NODE_NONE || n->line1 - n->line0 <= ix->nodes[*smallest].line1 - ix->nodes[*smallest].line0)
            *smallest = i;
    }
    u32 at_lines = all_of_them != NODE_NONE ? all_of_them : first_of_them;

    b32 as_named = at_lines != NODE_NONE && part->name.size && in_named(ix, file, at_lines, part->name);
    if (!as_named && namesakes == 1)
        return (FilesHit){ Files_Moved, namesake };
    if (at_lines != NODE_NONE)
        return (FilesHit){ Files_There, at_lines };
    return (FilesHit){ Files_Changed, NODE_NONE };
}

/* ---- the questions ---- */

/* asks, and counts whether it came in time. Link_Answered: the answer is there */
internal LinkState link_ask(LinkEnd *end, Arena *arena, char const *word, String8 body, u32 ms, String8 *answer) {
    *answer = Str8(0, 0);
    if (end->late >= LINK_LATE_MOST)
        return Link_Not;
    switch (Proj_Ask(end->project, arena, word, body, ms, answer)) {
    case Asked_Yes:
        end->late = 0;
        return Link_Answered;
    case Asked_Late:
        end->late++;
        return Link_Late;
    case Asked_No:
        end->late = 0;
        return Link_Refused;
    case Asked_Gone:
        break;
    }
    return Link_Refused;
}

/* the letter that begins at text[at], and where the next one does */
internal u32 letter_at(String8 text, usize at, usize *next) {
    u8 first = text.str[at];
    u32 letter = first < 0x80 ? first : first < 0xe0 ? first & 0x1f : first < 0xf0 ? first & 0x0f : first & 0x07;
    for (*next = at + 1; *next < text.size && (text.str[*next] & 0xc0) == 0x80; (*next)++)
        letter = letter << 6 | (text.str[*next] & 0x3f);
    return letter;
}

/* What a source says for people: a line of so many letters at most, without those that would hide or turn what stands beside
 * it. False if it can't be shown */
internal b32 text_for_people(String8 text, u32 most, Arena *arena, String8 *out) {
    if (has_control(text))
        return b_false;
    u8 *shown = PushArrayNoZero(arena, u8, text.size + 1);
    usize size = 0, next;
    u32 letters = 0;
    for (usize at = 0; at < text.size && letters < most; at = next) {
        if (Wire_HidesOrTurns(letter_at(text, at, &next)))
            continue;
        MemCopy(shown + size, text.str + at, next - at);
        size += next - at;
        letters++;
    }
    *out = Str8(shown, size);
    return size > 0;
}

LinkIs Link_AskIs(LinkEnd *end, LinkAsk const *ask, Arena *arena) {
    LinkIs is = { .state = Link_Not };
    if (!(Proj_Source(end->project) & Source_Is))
        return is;

    Out body = OutMake();
    OutField(&body, ask->id);
    if (ask->tab.size) {
        OutStr(&body, Str8Lit("\t"));
        OutField(&body, ask->tab);
        OutF(&body, "\t%u\t", ask->k);
        OutField(&body, ask->key);
    }
    String8 answer;
    is.state = link_ask(end, arena, "is", OutString(&body), LINK_WAITS_MS, &answer);
    ArenaRelease(body.arena);
    if (is.state != Link_Answered)
        return is;

    is.addresses = PushArray(arena, Address, LINK_ADDRESSES);
    while (answer.size && is.count < LINK_ADDRESSES) {
        String8 line = Str8Eat(&answer, '\n');
        Address address;
        if (!Address_Read(line, &address))
            continue;
        if (Str8Match(address.kind, Str8Lit("none")))
            text_for_people(Str8Unescape(arena, Str8Eat(&address.fields, '\t')), LINK_TEXT, arena, &is.none);
        else
            is.addresses[is.count++] = address;
    }
    if (is.count)
        is.none = Str8(0, 0); /* there is one */
    return is;
}

/* how much of a node: a number from 0 to 1, or left out for all of it. False if it is something else */
internal b32 share_read(String8 said, f64 *share) {
    *share = 1;
    if (!said.size)
        return b_true;
    f64 value = 0, place = 0;
    for (usize i = 0; i < said.size; i++) {
        u8 c = said.str[i];
        if (c == '.' && !place) {
            place = 1;
        } else if (c >= '0' && c <= '9') {
            value = place ? value + (c - '0') * (place /= 10) : value * 10 + (c - '0');
        } else {
            return b_false;
        }
    }
    *share = Min(value, 1.0);
    return b_true;
}

/* `at N ID SHARE WORDS`, behind the `at` */
internal b32 hit_read(String8 const *field, u32 asked, LinkHit *hit) {
    u32 address;
    if (!whole_number(field[1], &address) || address >= asked || !field[2].size || field[2].size > ADDRESS_MOST)
        return b_false;
    *hit = (LinkHit){ .address = address, .id = field[2] };
    if (!share_read(field[3], &hit->share))
        return b_false;
    for (String8 words = field[4]; words.size;) {
        String8 word = Str8Eat(&words, ' ');
        hit->through |= Str8Match(word, Str8Lit("through"));
        hit->moved |= Str8Match(word, Str8Lit("moved"));
    }
    return b_true;
}

LinkWhere Link_AskWhere(LinkEnd *end, Address const *addresses, u32 count, Arena *arena) {
    LinkWhere where = { .state = Link_Not };
    count = Min(count, (u32)LINK_ADDRESSES);
    if (!count || !(Proj_Source(end->project) & Source_Where))
        return where;

    Out body = OutMake();
    OutF(&body, "%u", LINK_HITS);
    for (u32 i = 0; i < count; i++) {
        OutStr(&body, Str8Lit("\n"));
        Address_Write(&body, &addresses[i]);
    }
    String8 answer;
    where.state = link_ask(end, arena, "where", OutString(&body), LINK_WAITS_MS, &answer);
    ArenaRelease(body.arena);
    if (where.state != Link_Answered)
        return where;

    String8 more = Str8Eat(&answer, '\n');
    where.more = Str8Match(more, Str8Lit("0")) ? Find_All : Str8Match(more, Str8Lit("1")) ? Find_More : Find_Unsaid;
    where.hits = PushArray(arena, LinkHit, LINK_HITS);
    b32 said_none[LINK_ADDRESSES] = { 0 };
    while (answer.size) {
        String8 field[5], line = Str8Eat(&answer, '\n');
        Wire_Fields(arena, line, field, 5);
        if (Str8Match(field[0], Str8Lit("at"))) {
            LinkHit hit;
            if (!hit_read(field, count, &hit))
                continue;
            if (where.count == LINK_HITS) {
                where.more = Find_More; /* more than was asked for */
                break;
            }
            where.hits[where.count++] = hit;
        } else if (Str8Match(field[0], Str8Lit("none"))) {
            LinkNone none;
            u32 of;
            if (!whole_number(field[1], &of) || of >= count || said_none[of] ||
                !text_for_people(field[2], LINK_TEXT, arena, &none.text))
                continue;
            none.address = of;
            said_none[of] = b_true;
            where.nones[where.none_count++] = none;
        }
    }
    return where;
}

LinkPaths Link_AskPaths(LinkEnd *end, Arena *arena) {
    LinkPaths paths = { .state = Link_Not };
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 answer, most = Str8F(t.arena, "%u", LINK_PATHS);
    paths.state = link_ask(end, arena, "paths", most, LINK_PATHS_MS, &answer);
    ScratchRelease(t);
    if (paths.state != Link_Answered)
        return paths;

    paths.all = Str8ToU64(Str8Eat(&answer, '\n'), 10);
    paths.paths = PushArray(arena, PathThere, LINK_PATHS);
    while (answer.size && paths.count < LINK_PATHS) {
        String8 line = Str8Eat(&answer, '\n');
        if (line.size > ADDRESS_MOST || field_has_control(line))
            continue;
        String8 path = Str8Unescape(arena, line);
        if (path_is_plain(path))
            paths.paths[paths.count++] = (PathThere){ path };
    }
    paths.all = Max(paths.all, (u64)paths.count);
    return paths;
}

b32 Link_MayHave(LinkPaths const *paths, PathThere path) {
    if (paths->all > paths->count)
        return b_true;
    for (u32 i = 0; i < paths->count; i++)
        if (Str8Match(paths->paths[i].s, path.s))
            return b_true;
    return b_false;
}

/* ---- offers and marks ---- */

/* a word that goes over the wire as it is: letters, digits and a few signs */
internal b32 is_word(String8 word, usize most) {
    if (!word.size || word.size > most)
        return b_false;
    for (usize i = 0; i < word.size; i++) {
        u8 c = word.str[i];
        b32 letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (!letter && c != '-' && c != '_' && c != '.')
            return b_false;
    }
    return b_true;
}

/* KIND TEXT [ONLY] */
internal b32 offer_read(String8 word, String8 value, Arena *arena, Offer *out) {
    *out = (Offer){ .word = word };
    if (!is_word(word, OFFER_WORD_MOST))
        return b_false;
    out->kind = Str8Eat(&value, '\t');
    Address none_of_it;
    if (!Address_Read(out->kind, &none_of_it))
        return b_false;
    if (!text_for_people(Str8Unescape(arena, Str8Eat(&value, '\t')), OFFER_TEXT, arena, &out->text))
        return b_false;
    String8 only = Str8Eat(&value, '\t');
    if (!only.size)
        return b_true;
    out->without = only.str[0] == '!';
    out->only = out->without ? Str8Skip(only, 1) : only;
    return is_word(out->only, OFFER_WORD_MOST); /* a condition that can't be read is not passed over */
}

/* SIGN TEXT ADDRESS */
internal b32 mark_read(String8 name, String8 value, Arena *arena, Mark *out) {
    *out = (Mark){ .name = name, .sign = Str8Eat(&value, '\t') };
    if (!name.size || !is_word(out->sign, OFFER_WORD_MOST))
        return b_false;
    return text_for_people(Str8Unescape(arena, Str8Eat(&value, '\t')), LINK_TEXT, arena, &out->text) &&
           Address_Read(value, &out->address);
}

/* the root's attribute at `i`, if its key begins so: what is behind that. (They are in the index by their key) */
internal b32 of_root(Index *ix, u32 i, String8 lead, String8 *rest) {
    Attr const *a = &ix->attrs[i];
    if (ix->root == NODE_NONE || a->node != ix->root || !Str8HasPrefix(a->key, lead))
        return b_false;
    *rest = Str8Skip(a->key, lead.size);
    return b_true;
}

Offers Offers_Of(Index *ix, Arena *arena) {
    Offers offers = { .count = 0 };
    for (u32 i = 0; i < ix->attr_count; i++) {
        String8 word;
        Offer offer;
        if (!of_root(ix, i, Str8Lit("offer:"), &word) || !offer_read(word, ix->attrs[i].value, arena, &offer))
            continue;
        offers.all++;
        if (offers.count < OFFERS_MOST)
            offers.v[offers.count++] = offer;
    }
    return offers;
}

Marks Marks_Of(Index *ix, Arena *arena) {
    Marks marks = { .v = PushArray(arena, Mark, MARKS_MOST) };
    for (u32 i = 0; i < ix->attr_count; i++) {
        String8 name;
        Mark mark;
        if (!of_root(ix, i, Str8Lit("mark:"), &name) || !mark_read(name, ix->attrs[i].value, arena, &mark))
            continue;
        marks.all++;
        if (marks.count < MARKS_MOST)
            marks.v[marks.count++] = mark;
    }
    return marks;
}

internal b32 is_here(Mark const *mark) {
    return Str8Match(mark->sign, Str8Lit("here"));
}

Mark const *Marks_Arrived(Marks const *before, Marks const *now) {
    for (u32 i = 0; i < now->count; i++) {
        Mark const *mark = &now->v[i];
        if (!is_here(mark))
            continue;
        b32 stood_there = b_false;
        for (u32 k = 0; k < before->count && !stood_there; k++) {
            Mark const *was = &before->v[k];
            stood_there = is_here(was) && Str8Match(was->name, mark->name) &&
                          Str8Match(was->address.kind, mark->address.kind) &&
                          Str8Match(was->address.fields, mark->address.fields);
        }
        if (!stood_there)
            return mark;
    }
    return 0;
}

MarkPlace Mark_Place(Mark const *mark, Index *files, Folder const *folder, Arena *arena) {
    MarkPlace place = { .node = NODE_NONE };
    FileThere there;
    if (!Address_File(&mark->address, arena, &there) || !Folder_Here(folder, there.path, arena, &place.at.path))
        return place;
    place.at.part = there.part;
    FilesHit hit = Files_Where(files, &place.at);
    place.node = hit.node;
    if (hit.state == Files_Moved) {
        place.at.part.line0 = files->nodes[hit.node].line0;
        place.at.part.line1 = files->nodes[hit.node].line1;
    }
    return place;
}

u32 Offers_At(Offers const *offers, Address const *at, u32 at_count, Marks const *marks, Address const *marked,
              OfferRow rows[OFFERS_MOST]) {
    u32 count = 0;
    for (u32 i = 0; i < offers->count; i++) {
        Offer const *offer = &offers->v[i];
        u32 nearest = 0;
        while (nearest < at_count && !Str8Match(at[nearest].kind, offer->kind))
            nearest++;
        if (nearest == at_count)
            continue;

        b32 has_mark = b_false;
        for (u32 k = 0; k < marks->count && offer->only.size && !has_mark; k++)
            has_mark = Str8Match(marks->v[k].sign, offer->only) && marked[k].kind.size &&
                       Address_Meets(&at[nearest], &marked[k]);
        if (offer->only.size && has_mark == offer->without)
            continue;
        rows[count++] = (OfferRow){ .offer = i, .address = nearest };
    }
    return count;
}

LinkDone Link_Do(LinkEnd *end, Offer const *offer, Address const *there, Arena *arena) {
    LinkDone done = { .state = Do_Not };
    if (Proj_Gone(end->project))
        return done; /* it can't have heard */

    Out body = OutMake();
    OutStr(&body, offer->word);
    OutStr(&body, Str8Lit("\n"));
    Address_Write(&body, there);
    /* (not by link_ask: a click is asked however late the source was before, and says nothing of how fast it answers `is`) */
    String8 answer;
    AskResult asked = Proj_Ask(end->project, arena, "do", OutString(&body), LINK_DO_MS, &answer);
    ArenaRelease(body.arena);
    if (asked == Asked_Late || asked == Asked_Gone) {
        done.state = Do_Unknown;
        return done;
    }
    if (asked == Asked_Yes) {
        String8 word = Str8Eat(&answer, '\t');
        b32 yes = Str8Match(word, Str8Lit("1")), no = Str8Match(word, Str8Lit("0"));
        done.state = yes ? Do_Done : no ? Do_Not : Do_Unknown;
        answer = yes || no ? Str8Unescape(arena, Str8Eat(&answer, '\t')) : Str8(0, 0);
    }
    if (!text_for_people(answer, LINK_DO_TEXT, arena, &done.says))
        done.says = Str8(0, 0);
    return done;
}
