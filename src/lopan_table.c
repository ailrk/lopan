#include "lopan_table.h"
#include "../third_party/cbelt/cbelt.h"

#define CBELT_UNSAFE "a table is made with room for LAYERS_MAX, and Table_Read asks before it adds one"
Layers *Table_Make(void) {
    Arena *arena = ArenaAlloc(MB(16));
    Layers *l = PushStruct(arena, Layers);
    l->arena = arena;
    l->v = PushArray(arena, LayerDef, LAYERS_MAX);
    return l;
}

/* one more, empty */
internal LayerDef *layer_add(Layers *l) {
    l->count++;
    return &l->v[l->count - 1];
}
#undef CBELT_UNSAFE

void Table_Release(Layers *l) {
    ArenaRelease(l->arena);
}

internal b32 drawing_known(String8 d) {
    return Str8Match(d, Str8Lit("tint")) || Str8Match(d, Str8Lit("fade")) || Str8Match(d, Str8Lit("scale")) ||
           Str8Match(d, Str8Lit("kind")) || Str8Match(d, Str8Lit("mark")) || Str8Match(d, Str8Lit("lines"));
}

internal String8 word_eat(String8 *s) {
    *s = Str8Trim(*s);
    usize k = 0;
    while (k < s->size && s->str[k] != ' ' && s->str[k] != '\t')
        k++;
    String8 w = Str8Prefix(*s, k);
    *s = Str8Trim(Str8Skip(*s, k));
    return w;
}

/* a table's layers, after those there are; the first `kept` of these are not replaced by one of the same name.
 * own: the table is lopan's */
void Table_Read(Layers *l, String8 text, String8 exe_dir, u32 kept, b32 own) {
    Arena *arena = l->arena;
    while (text.size) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        if (!line.size || line.str[0] == '#')
            continue;
        String8 name = word_eat(&line), drawing = word_eat(&line), about = { 0 };
        /* then, in quotes, a line for whoever wonders what it shows */
        if (line.size && line.str[0] == '"') {
            usize end = 1;
            while (end < line.size && line.str[end] != '"')
                end++;
            about = Str8Substr(line, 1, end);
            line = Str8Trim(Str8Skip(line, Min(line.size, end + 1)));
        }
        /* then low="…" and high="…": what the two ends of its colours mean, for the legend */
        String8 low = { 0 }, high = { 0 };
        for (;;) {
            b32 lo = Str8HasPrefix(line, Str8Lit("low=\"")), hi = Str8HasPrefix(line, Str8Lit("high=\""));
            if (!lo && !hi)
                break;
            usize from = lo ? 5 : 6, end = from;
            while (end < line.size && line.str[end] != '"')
                end++;
            if (lo)
                low = Str8Substr(line, from, end);
            else
                high = Str8Substr(line, from, end);
            line = Str8Trim(Str8Skip(line, Min(line.size, end + 1)));
        }
        if (!line.size || !drawing_known(drawing) || l->count == LAYERS_MAX)
            continue;
        /* a layer of the same name said again replaces the first */
        u32 at = 0;
        while (at < l->count && !Str8Match(l->v[at].name, name))
            at++;
        if (at < kept) {
            LayerDef *d = &l->v[at];
            /* but for one of lopan's: a project may come from anyone, and a click on `churn` would run its command.
             * Said where that layer is described */
            String8 left_out = Str8Lit(" (Another of this name in .lopan/layers is left out.)");
            if (!Str8Match(Str8Suffix(d->about, left_out.size), left_out))
                d->about = Str8Cat2(arena, d->about, left_out);
            continue;
        }
        LayerDef *d = at == l->count ? layer_add(l) : &l->v[at];
        *d = (LayerDef){ 0 };
        d->own = own;
        d->name = Str8Copy(arena, name);
        d->drawing = Str8Copy(arena, drawing);
        d->line = Str8Copy(arena, line);
        d->about = Str8Copy(arena, about);
        d->low = Str8Copy(arena, low);
        d->high = Str8Copy(arena, high);
        String8 rest = d->line;
        while (rest.size && d->argc < 32)
            d->argv[d->argc++] = word_eat(&rest);
        /* a command shipped next to lopan is found without PATH */
        if (Str8FindByte(d->argv[0], '/') == STR8_NOT_FOUND) {
            String8 near = Str8PathJoin(arena, exe_dir, Str8Cat2(arena, d->argv[0], Str8Lit(OS_EXE)));
            if (OS_StatPath(near).kind == OS_Kind_File)
                d->argv[0] = near;
        }
    }
}

/* one of lopan's own that reads nothing but the index: made wherever the map is */
b32 Table_ByIndex(LayerDef const *d) {
    String8 const names[] = { Str8Lit("level"), Str8Lit("steps"), Str8Lit("cycle"), Str8Lit("coupling") };
    b32 of_lopan = d->own && d->argc == 3 && Str8Match(d->argv[1], Str8Lit("layer")) &&
                   Str8Match(Str8PathBase(d->argv[0]), Str8Lit("lopan" OS_EXE));
    for (u32 i = 0; i < ArrayCount(names) && of_lopan; i++)
        if (Str8Match(d->argv[2], names[i]))
            return b_true;
    return b_false;
}

LayerDef *Table_Find(Layers *l, String8 name) {
    for (u32 i = 0; i < l->count; i++)
        if (Str8Match(l->v[i].name, name))
            return &l->v[i];
    return 0;
}

internal void root_says(Index *ix, char const *what, String8 name, String8 value) {
    ArenaTemp scratch = ScratchGet(0, 0);
    Idx_AddAttr(ix, Str8Lit("."), Str8Cat2(scratch.arena, Str8Literal(what), name), value);
    ScratchRelease(scratch);
}

/* a layer, as attributes of the root. asked: its values aren't here, but can be asked for */
void Table_Say(LayerDef const *d, Index *ix, b32 asked) {
    ArenaTemp scratch = ScratchGet(0, 0);
    if (asked)
        root_says(ix, "layer-ask:", d->name,
                  d->own ? d->drawing : Str8Cat2(scratch.arena, d->drawing, Str8Lit(" own")));
    else
        root_says(ix, "layer:", d->name, d->drawing);
    if (d->about.size)
        root_says(ix, "layer-about:", d->name, d->about);
    if (d->low.size)
        root_says(ix, "layer-low:", d->name, d->low);
    if (d->high.size)
        root_says(ix, "layer-high:", d->name, d->high);
    ScratchRelease(scratch);
}

/* what a layer answered, into the index (linked again, so the next can read it) */
void Table_Take(LayerDef const *d, Index *ix, String8 answer, Out *message) {
    Arena *arena = ArenaAlloc(GB(1));
    /* only what it says under its own name is taken */
    Out o = OutMake();
    OutStr(&o, Str8Lit("lopan\t1\n"));
    u32 taken = 0, lines = 0;
    String8 note = { 0 };
    while (answer.size) {
        String8 line = Str8Eat(&answer, '\n');
        /* `! text`: something for the person looking, not for the map */
        if (line.size > 2 && line.str[0] == '!' && (line.str[1] == '\t' || line.str[1] == ' ')) {
            if (!note.size)
                note = Str8Trim(Str8Skip(line, 2));
            continue;
        }
        if (line.size < 3 || line.str[1] != '\t' || (line.str[0] != 'a' && line.str[0] != 'e'))
            continue;
        String8 rest = Str8Skip(line, 2);
        String8 f1 = Str8Eat(&rest, '\t'), f2 = Str8Eat(&rest, '\t');
        /* (and, of the root, the colours of its own words: layer-colour:NAME:WORD) */
        String8 colour_of = Str8Cat3(arena, Str8Lit("layer-colour:"), d->name, Str8Lit(":"));
        b32 own_colour = line.str[0] == 'a' && Str8Match(f1, Str8Lit(".")) && Str8HasPrefix(f2, colour_of);
        if (!Str8Match(line.str[0] == 'e' ? f1 : f2, d->name) && !own_colour)
            continue;
        /* a record cut short is completed or left out, never a reason to stop */
        if (line.str[0] == 'a') {
            if (!f1.size)
                continue;
            OutStr(&o, Str8Lit("a\t"));
            OutStr(&o, f1);
            OutStr(&o, Str8Lit("\t"));
            OutStr(&o, f2);
            OutStr(&o, Str8Lit("\t"));
            OutStr(&o, Str8Eat(&rest, '\t'));
            OutStr(&o, Str8Lit("\n"));
        } else {
            String8 dst = Str8Eat(&rest, '\t'), count = Str8Eat(&rest, '\t');
            if (!f2.size || !dst.size)
                continue;
            lines++;
            OutF(&o, "e\t%.*s\t%.*s\t%.*s\t%llu\tlayer\n", Str8Expand(f1), Str8Expand(f2), Str8Expand(dst),
                 (unsigned long long)Max((u64)1, Str8ToU64(count, 10)));
        }
        taken++;
    }
    if (taken)
        Idx_Parse(ix, OutString(&o), d->name);
    ArenaRelease(o.arena);
    note = Str8Prefix(note, 200);
    if (message && note.size)
        OutF(message, "%.*s: %.*s", Str8Expand(d->name), Str8Expand(note));
    else if (message && !taken)
        OutF(message, "%.*s: nothing to show here", Str8Expand(d->name));
    /* it ran, whatever it found: said on the root, so an empty answer is not taken for one not asked */
    Idx_AddAttr(ix, Str8Lit("."), Str8Cat2(arena, Str8Lit("layer-ran:"), d->name), Str8F(arena, "%u", taken));
    if (lines)
        Idx_Link(ix);
    else
        Idx_LinkAttrs(ix);
    ArenaRelease(arena);
}
