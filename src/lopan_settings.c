#include "lopan.h"

/*
 * Settings: what the user chose once and wants every time. `key value`
 * lines in a file in the user's configuration directory
 * (~/.config/lopan/settings; $LOPAN_SETTINGS names another file).
 *
 *   theme   light | dark | system
 *   grain   file | interface | def | block   how fine a project is cut when opened
 *   view    3d                        the map at a slant (the button beside the corner one)
 *   left    select                    a left drag on code picks text (else it pans, like everywhere)
 *   scale   1.0                       size of the interface, times the display's
 *   follow  on | off                  go to each change as it is written
 *   editor  COMMAND                   {file} and {line} are filled in
 *   cache   DIR                       where what can be made again is kept
 *   state   DIR                       where layouts, labels and groups are kept
 *
 * The file is read by every lopan program, since `cache` and `state`
 * concern them all.
 */

typedef struct {
    String8 key, value;
} Setting;

internal Arena *g_arena;
internal Setting g_settings[64];
internal u32 g_setting_count;

String8 Settings_Path(Arena *arena) {
    String8 named = OS_Env("LOPAN_SETTINGS");
    if (named.size)
        return Str8Copy(arena, named);
    String8 dir = OS_UserDir(arena, OS_Dir_Config);
    return dir.size ? Str8PathJoin(arena, dir, Str8Lit("lopan/settings")) : Str8(0, 0);
}

internal void settings_apply(void) {
    OS_SetUserDir(OS_Dir_Cache, Settings_Get("cache"));
    OS_SetUserDir(OS_Dir_State, Settings_Get("state"));
}

void Settings_Load(void) {
    if (!g_arena)
        g_arena = ArenaAlloc(MB(16));
    g_setting_count = 0;
    String8 path = Settings_Path(g_arena);
    String8 text = path.size ? OS_FileRead(g_arena, path) : Str8(0, 0);
    while (text.size) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        if (!line.size || line.str[0] == '#')
            continue;
        usize k = 0;
        while (k < line.size && line.str[k] != ' ' && line.str[k] != '\t')
            k++;
        if (g_setting_count == ArrayCount(g_settings))
            break;
        g_settings[g_setting_count].key = Str8Prefix(line, k);
        g_settings[g_setting_count++].value = Str8Trim(Str8Skip(line, k));
    }
    settings_apply();
}

String8 Settings_Get(char const *key) {
    for (u32 i = 0; i < g_setting_count; i++)
        if (Str8Match(g_settings[i].key, Str8C(key)))
            return g_settings[i].value;
    return Str8(0, 0);
}

/* set (an empty value: back to what lopan does by itself) and write the file.
 * The file is read again first: only this key changes, and what someone else
 * wrote there since (an edit by hand, another lopan) stays. */
b32 Settings_Set(char const *key, String8 value) {
    Settings_Load();
    value = Str8Trim(value);
    u32 at = 0;
    while (at < g_setting_count && !Str8Match(g_settings[at].key, Str8C(key)))
        at++;
    if (!value.size) {
        if (at < g_setting_count)
            g_settings[at] = g_settings[--g_setting_count];
    } else {
        if (at == g_setting_count) {
            if (at == ArrayCount(g_settings))
                return b_false;
            g_settings[g_setting_count++].key = Str8Copy(g_arena, Str8C(key));
        }
        g_settings[at].value = Str8Copy(g_arena, value);
    }
    settings_apply();
    String8 path = Settings_Path(g_arena);
    if (!path.size)
        return b_false;
    Out o = OutMake();
    OutStr(&o, Str8Lit("# lopan's settings: `key value` a line. The window writes this file (the , key).\n"));
    for (u32 i = 0; i < g_setting_count; i++)
        OutF(&o, "%.*s %.*s\n", Str8Expand(g_settings[i].key), Str8Expand(g_settings[i].value));
    OS_MakeDirs(Str8PathDir(path));
    b32 ok = OS_FileWrite(path, OutString(&o));
    ArenaRelease(o.arena);
    return ok;
}
