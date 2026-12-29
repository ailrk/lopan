/*
 * The grain a place was last cut at by its reader, kept for the next time
 * it is opened. Part of app_sdl.c.
 *
 * A file in the state directory, the newest first, a line each:
 *
 *     GRAIN  HASH           (a tab between them; HASH of the place)
 *
 * The place itself is not in it: it may be typed with a password in it, and
 * all that is ever asked is whether it is the same one.
 *
 * Only what the reader picks (g, the menu) is kept, never what a map came
 * at by itself: a pick that a source can't show this time stays kept for
 * the time it can. A program is one place whatever its arguments are.
 *
 * What a map opens at: the grain of the command line, for the place named
 * there; else the one kept; else the setting's.
 */

#define GRAINS_KEPT_MAX 400

internal String8 grains_path(Arena *arena) {
    String8 state = OS_UserDir(arena, OS_Dir_State);
    return state.size ? Str8PathJoin(arena, state, Str8Lit("lopan/grains")) : Str8(0, 0);
}

/* What a place is kept by: it without the arguments, and one on this machine by
 * its real path, so that ./a.out in two folders is two places; hashed. */
internal String8 grain_place(Arena *arena, String8 place) {
    String8 with, host, dir;
    if (!Proj_PlaceIsRemote(place, &with, &host, &dir)) {
        String8 real = OS_RealPath(arena, place);
        return HashToHex(arena, HashBytes(real.size ? real : place));
    }
    dir = Str8Eat(&dir, '\t');
    if (!host.size) {
        String8 real = OS_RealPath(arena, dir);
        if (real.size)
            dir = real;
    }
    String8 whole = Str8F(arena, "%.*s\t%.*s:%.*s", Str8Expand(with), Str8Expand(host), Str8Expand(dir));
    return HashToHex(arena, HashBytes(whole));
}

/* the lines there are now: another window may have written since. A script reads the file once, and never writes it */
internal String8 grains_kept(App *a, Arena *arena) {
    if (a->scripted && a->grains_read)
        return OutString(&a->grains);
    String8 path = grains_path(arena);
    String8 kept = path.size ? OS_FileRead(arena, path) : Str8(0, 0);
    if (!a->scripted)
        return kept;
    a->grains = OutMake();
    a->grains_read = b_true;
    OutStr(&a->grains, kept);
    return OutString(&a->grains);
}

/* the grain the reader last picked there; empty: none */
internal String8 grain_kept(App *a, Arena *arena, String8 place) {
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 key = grain_place(t.arena, place);
    String8 found = Str8(0, 0);
    for (String8 rest = grains_kept(a, t.arena); rest.size && !found.size;) {
        String8 line = Str8Eat(&rest, '\n');
        String8 grain = Str8Eat(&line, '\t');
        if (Str8Match(line, key))
            found = Str8Copy(arena, grain);
    }
    ScratchRelease(t);
    return found;
}

/* The reader picked this grain. `place` is what was asked for, `again` what
 * the source answered that it is: the two are often written differently,
 * and either may be what is opened next. */
internal void grain_keep(App *a, String8 place, String8 again, String8 grain) {
    ArenaTemp t = ScratchGet(0, 0);
    String8 keys[2] = { grain_place(t.arena, place), grain_place(t.arena, again) };
    u32 key_count = Str8Match(keys[0], keys[1]) ? 1 : 2;

    Out o = OutMake();
    u32 lines = 0;
    for (; lines < key_count; lines++)
        OutF(&o, "%.*s\t%.*s\n", Str8Expand(grain), Str8Expand(keys[lines]));
    for (String8 rest = grains_kept(a, t.arena); rest.size && lines < GRAINS_KEPT_MAX;) {
        String8 line = Str8Eat(&rest, '\n');
        String8 about = line;
        Str8Eat(&about, '\t');
        if (!about.size || Str8Match(about, keys[0]) || Str8Match(about, keys[1]))
            continue;
        OutF(&o, "%.*s\n", Str8Expand(line));
        lines++;
    }

    String8 path = grains_path(t.arena);
    if (a->scripted) {
        ArenaClear(a->grains.arena);
        OutStr(&a->grains, OutString(&o));
    } else if (path.size) {
        OS_MakeDirs(Str8PathDir(path));
        OS_FileWritePrivate(path, OutString(&o));
    }
    ArenaRelease(o.arena);
    ScratchRelease(t);
}

/* what a place is to be opened at, when nobody has just picked a grain for it */
internal String8 grain_to_open(App *a, String8 place) {
    if (a->grain_said.size) { /* on the command line: for the first place alone */
        String8 said = a->grain_said;
        a->grain_said = Str8(0, 0);
        return said;
    }
    String8 kept = grain_kept(a, a->arena, place);
    return kept.size ? kept : Str8Copy(a->arena, Settings_Get("grain"));
}
