/* lopan_places.c: what could be opened (lopan_places.h) */
#include "lopan_places.h"
#include "lopan_wire.h"

/* ---- an answer read ---- */

/* Can it go into a place and a command that is shown? Nothing in it may break the line, or hide or turn a part of it */
internal b32 shows_whole(String8 s) {
    usize next;
    for (usize at = 0; at < s.size; at = next)
        if (Wire_HidesOrTurns(Wire_Letter(s, at, &next)))
            return b_false;
    return b_true;
}

/* Would lopan take it for HOST:path? By its spelling alone: what is on the disk may be gone when it is clicked */
internal b32 names_machine(String8 place) {
    for (usize i = 0; i < place.size; i++) {
        u8 c = place.str[i];
        if (c == '/' || c == '\\')
            return b_false;
        if (c == ':')
            return i != 1; /* one letter is a drive, or a machine in the settings: Proj_PlaceIsRemote knows */
    }
    return b_false;
}

/* a word of the command as it is typed: in quotes if the shell would make something else of it */
internal void put_word(Out *o, Arena *arena, String8 word) {
    b32 plain = word.size > 0;
    for (usize i = 0; i < word.size && plain; i++) {
        u8 c = word.str[i];
        b32 letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 0x80;
        plain = letter || Str8FindByte(Str8Lit("/._-+:,@%="), c) != STR8_NOT_FOUND;
    }
    OutStr(o, plain ? word : Sh_Quoted(arena, word));
}

internal b32 row_opens(String8 word, PlaceOpens *out) {
    if (!word.size)
        *out = Opens_Reads;
    else if (Str8Match(word, Str8Lit("starts")))
        *out = Opens_Starts;
    else if (Str8Match(word, Str8Lit("attaches")))
        *out = Opens_Attaches;
    else
        return b_false; /* a click would do what the row can't say */
    return b_true;
}

/* NAME SAYS OPENS PLACE [ARG...] */
internal b32 row_read(SourceName with, String8 line, Arena *arena, PlaceRow *out) {
    String8 name = Str8Unescape(arena, Str8Eat(&line, '\t')), says = Str8Unescape(arena, Str8Eat(&line, '\t'));
    if (!row_opens(Str8Eat(&line, '\t'), &out->opens))
        return b_false;
    String8 place = Str8Unescape(arena, Str8Eat(&line, '\t'));
    if (!Wire_TextForPeople(name, PLACES_TEXT, arena, &out->name) || out->name.str[0] == '-')
        return b_false;
    if (!Wire_TextForPeople(says, PLACES_TEXT, arena, &out->says))
        out->says = Str8(0, 0);
    if (!place.size || place.str[0] == '-' || !shows_whole(place) || names_machine(place))
        return b_false;

    Out kept = OutMake(), typed = OutMake();
    OutF(&kept, "--with=%.*s\t", Str8Expand(with));
    OutStr(&kept, place);
    OutStr(&typed, Str8Lit("lopan "));
    put_word(&typed, arena, place);
    OutStr(&typed, Str8Lit(" --with "));
    put_word(&typed, arena, with);
    b32 good = b_true;
    for (u32 n = 0; line.size && good; n++) {
        String8 arg = Str8Unescape(arena, Str8Eat(&line, '\t'));
        good = shows_whole(arg);
        OutStr(&kept, Str8Lit("\t"));
        OutField(&kept, arg);
        OutStr(&typed, n ? Str8Lit(" ") : Str8Lit(" -- "));
        put_word(&typed, arena, arg);
    }
    out->place = Str8Copy(arena, OutString(&kept));
    out->command = Str8Copy(arena, OutString(&typed));
    ArenaRelease(kept.arena);
    ArenaRelease(typed.arena);

    /* whatever stands in it, a click leads to this program on this machine */
    String8 opener, machine;
    return good && out->place.size <= PLACES_PLACE && Proj_PlaceIsRemote(out->place, &opener, &machine, 0) &&
           Str8Match(opener, with) && !machine.size;
}

u32 Places_Read(SourceName with, String8 answer, Arena *arena, PlaceRow rows[PLACES_MOST]) {
    u32 count = 0;
    while (answer.size && count < PLACES_MOST)
        count += row_read(with, Str8Eat(&answer, '\n'), arena, &rows[count]) ? 1 : 0;
    return count;
}

/* ---- who is asked ---- */

b32 Places_MayStart(String8 program) {
    if (!program.size || program.str[0] == '-')
        return b_false;
    b32 a_path = Str8FindByte(program, '/') != STR8_NOT_FOUND || Str8FindByte(program, '\\') != STR8_NOT_FOUND;
    return !a_path || OS_IsAbsolute(program);
}

/* its place in the memory; count if it has none */
internal u32 memory_at(PlacesMemory const *memory, u64 program) {
    u32 i = 0;
    while (i < memory->count && memory->v[i].program != program)
        i++;
    return i;
}

internal b32 asked_no_more(PlacesMemory const *memory, u64 program) {
    u32 i = memory_at(memory, program);
    return i < memory->count && (memory->v[i].never || memory->v[i].late >= PLACES_LATE_MOST);
}

internal void remember(PlacesMemory *memory, u64 program, PlacesState state) {
    u32 i = memory_at(memory, program);
    if (i == ArrayCount(memory->v))
        return; /* (it is asked again, no more than that) */
    if (i == memory->count)
        memory->count++;
    memory->v[i].program = program;
    memory->v[i].late = state == Places_Late ? memory->v[i].late + 1 : 0;
    memory->v[i].never = state == Places_Never;
}

/* ---- all are asked at once ---- */

typedef struct {
    PlacesRun *run;
    Arena *arena; /* its thread's, until it has come */
    String8 program;
    PlacesGroup group; /* its thread's, until it has come */
    i32 came;          /* set by its thread, last */
    b32 seen;          /* by a look */
} PlacesAsk;

struct PlacesRun {
    Arena *arena;
    PlacesAsk *asks;
    u32 count;
    i32 holders; /* the page and each thread: the last one lets go of it all */
};

internal void run_let_go(PlacesRun *run) {
    if (__atomic_sub_fetch(&run->holders, 1, __ATOMIC_ACQ_REL))
        return;
    for (u32 i = 0; i < run->count; i++)
        ArenaRelease(run->asks[i].arena);
    ArenaRelease(run->arena);
}

internal void ask_thread(void *arg) {
    PlacesAsk *ask = (PlacesAsk *)arg;
    PlacesGroup *g = &ask->group;
    String8 answer;
    PlacesState state = Places_Never;
    switch (Proj_AskUnopened(ask->program, "places", Str8F(ask->arena, "%d", PLACES_MOST), PLACES_WAITS_MS, ask->arena,
                             &answer)) {
    case Asked_Yes:
        g->rows = PushArray(ask->arena, PlaceRow, PLACES_MOST);
        g->count = Places_Read(g->with, answer, ask->arena, g->rows);
        state = Places_Came;
        break;
    case Asked_Late:
        state = Places_Late;
        break;
    case Asked_No:
    case Asked_Gone:
        break;
    }
    g->state = state;
    __atomic_store_n(&ask->came, 1, __ATOMIC_RELEASE);
    run_let_go(ask->run);
}

PlacesRun *Places_Start(PlacesMemory const *memory) {
    Arena *arena = ArenaAlloc(MB(16));
    PlacesRun *run = PushStruct(arena, PlacesRun);
    run->arena = arena;
    run->asks = PushArray(arena, PlacesAsk, PLACES_SOURCES);
    run->holders = 1;
    u32 known_count;
    SourceName *known = Proj_SourcesKnown(arena, &known_count);
    for (u32 i = 0; i < known_count && run->count < PLACES_SOURCES; i++) {
        String8 program = Proj_SourceProgram(arena, known[i]);
        if (!Places_MayStart(program) || asked_no_more(memory, Str8Hash(program)))
            continue;
        PlacesAsk *ask = &run->asks[run->count++];
        ask->run = run;
        ask->arena = ArenaAlloc(MB(16));
        ask->program = Str8Copy(arena, program); /* (a setting's own text goes when the settings are read again) */
        ask->group.with = known[i];
    }
    if (!run->count) {
        ArenaRelease(arena);
        return 0;
    }
    run->holders += (i32)run->count;
    for (u32 i = 0; i < run->count; i++) {
        if (OS_ThreadStart(ask_thread, &run->asks[i]))
            continue;
        run->asks[i].group.state = Places_Late;
        run->asks[i].came = 1;
        run_let_go(run);
    }
    return run;
}

b32 Places_Look(PlacesRun *run, PlacesMemory *memory) {
    b32 any = b_false;
    for (u32 i = 0; i < run->count; i++) {
        PlacesAsk *ask = &run->asks[i];
        if (ask->seen || !__atomic_load_n(&ask->came, __ATOMIC_ACQUIRE))
            continue;
        ask->seen = any = b_true;
        remember(memory, Str8Hash(ask->program), ask->group.state);
    }
    return any;
}

b32 Places_Waiting(PlacesRun const *run) {
    for (u32 i = 0; i < run->count; i++)
        if (!run->asks[i].seen)
            return b_true;
    return b_false;
}

u32 Places_Count(PlacesRun const *run) {
    return run->count;
}

PlacesGroup const *Places_At(PlacesRun const *run, u32 i) {
    static PlacesGroup const waited = { .state = Places_Waited };
    return run->asks[i].seen ? &run->asks[i].group : &waited;
}

void Places_End(PlacesRun *run) {
    if (run)
        run_let_go(run);
}
