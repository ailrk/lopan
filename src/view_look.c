/*
 * How the user has set one map (MapLook): in 3D, with a large small map, without its panels. It is that map's alone. What it is
 * set to goes to the app as well, in words, so that the next new map begins with it; the maps that are open keep theirs.
 *
 * Part of view.c: included there, and not compiled by itself.
 */

char const *const look_keys[LOOK_KEYS] = { "view", "minimap", "panels", "panel", "info", "stats", "follow", "split" };

internal char const *const mini_words[] = { "", "big", "off" };

MapLook Look_Fresh(void) {
    return (MapLook){ .info_folded = b_true, .stats_folded = b_true, .split = 0.45f };
}

b32 Look_Has(String8 key) {
    for (u32 i = 0; i < LOOK_KEYS; i++)
        if (Str8Match(key, Str8C(look_keys[i])))
            return b_true;
    return b_false;
}

/* what is only on or off: where it stands, and the word for what it isn't by itself. 0: it is no such one */
internal b32 *look_switch(MapLook *look, String8 key, char const **word) {
    struct {
        char const *key, *word;
        b32 *at;
    } const all[] = {
        { "view", "3d", &look->tilted },
        { "panels", "hidden", &look->panels_hidden },
        { "panel", "folded", &look->panel_folded },
        { "info", "open", &look->info_folded },
        { "stats", "open", &look->stats_folded },
        { "follow", "on", &look->follow },
    };
    for (u32 i = 0; i < ArrayCount(all); i++)
        if (Str8Match(key, Str8C(all[i].key))) {
            *word = all[i].word;
            return all[i].at;
        }
    return 0;
}

void Look_Put(MapLook *look, String8 key, String8 value) {
    MapLook fresh = Look_Fresh();
    char const *word;
    b32 *at = look_switch(look, key, &word);
    if (at) {
        b32 other = Str8Match(value, Str8C(word)), by_itself = *look_switch(&fresh, key, &word);
        *at = other ? !by_itself : by_itself;
    } else if (Str8Match(key, Str8Lit("minimap"))) {
        look->mini_size = 0;
        for (u32 i = 1; i < ArrayCount(mini_words); i++)
            if (Str8Match(value, Str8C(mini_words[i])))
                look->mini_size = i;
    } else if (Str8Match(key, Str8Lit("split"))) {
        char number[16];
        snprintf(number, sizeof(number), "%.*s", (int)Min(value.size, 15), (char *)value.str);
        f32 split = (f32)strtod(number, 0);
        look->split = split >= 0.15f && split <= 0.85f ? split : fresh.split;
    }
}

String8 Look_Said(MapLook const *look, String8 key, Arena *arena) {
    MapLook is = *look, fresh = Look_Fresh();
    char const *word;
    b32 *at = look_switch(&is, key, &word);
    if (at)
        return *at != *look_switch(&fresh, key, &word) ? Str8C(word) : Str8(0, 0);
    if (Str8Match(key, Str8Lit("minimap")))
        return Str8C(mini_words[look->mini_size]);
    return Str8F(arena, "%.2f", (f64)look->split);
}

void View_SetLook(View *v, MapLook const *look) {
    v->look = *look;
}

/* the user has set it so, on this map: the next new one begins with it */
internal void look_keep(View *v, char const *key) {
    ArenaTemp t = ScratchGet(0, 0);
    command(v, VCmd_Begins, Str8C(key), 1, Look_Said(&v->look, Str8C(key), t.arena));
    ScratchRelease(t);
}

void View_ChangeLook(View *v, String8 key, b32 typed, String8 value) {
    char const *word;
    b32 *at = look_switch(&v->look, key, &word);
    if (typed)
        Look_Put(&v->look, key, value);
    else if (at)
        *at = !*at;
    else if (Str8Match(key, Str8Lit("minimap")))
        v->look.mini_size = (v->look.mini_size + 1) % ArrayCount(mini_words);
    for (u32 i = 0; i < LOOK_KEYS; i++)
        if (Str8Match(key, Str8C(look_keys[i])))
            look_keep(v, look_keys[i]);
}
