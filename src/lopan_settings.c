#include "lopan_index.h"
#include "../third_party/cbelt/cbelt.h"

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
Slice(SettingSlice, Setting);

/* What the file said when it was read. Never changed once it is there: workers read it while the window's thread reads the
 * file anew, so that makes another one, and what was read from the old one stays */
typedef struct {
    String8 text; /* the file, in which the settings are */
    SettingSlice all;
} SettingTable;

internal Arena *g_arena;                     /* only for the one thread that loads and sets */
internal SettingTable const *g_settings_now; /* written with release, read with acquire; 0: not read yet */

internal SettingTable const *settings_now(void) {
    return __atomic_load_n(&g_settings_now, __ATOMIC_ACQUIRE);
}

String8 Settings_Path(Arena *arena) {
    String8 named = OS_Env("LOPAN_SETTINGS");
    if (named.size)
        return Str8Copy(arena, named);
    String8 dir = OS_UserDir(arena, OS_Dir_Config);
    return dir.size ? Str8PathJoin(arena, dir, Str8Lit("lopan/settings")) : (String8){ 0 };
}

internal void settings_apply(void) {
    OS_SetUserDir(OS_Dir_Cache, Settings_Get("cache"));
    OS_SetUserDir(OS_Dir_State, Settings_Get("state"));
}

/* the settings in the text of a file, which lies in g_arena, too */
internal SettingTable const *settings_read(String8 text) {
    u32 lines = 1;
    for (usize i = 0; i < text.size; i++)
        lines += text.str[i] == '\n';

    SettingTable *t = PushStruct(g_arena, SettingTable);
    t->text = text;
    SettingSlice all = SettingSliceMake(g_arena, lines);
    u32 count = 0;
    while (text.size) {
        String8 line = Str8Trim(Str8Eat(&text, '\n'));
        if (!line.size || line.str[0] == '#')
            continue;
        usize k = 0;
        while (k < line.size && line.str[k] != ' ' && line.str[k] != '\t')
            k++;
        Setting *setting = &all.v[count++];
        setting->key = Str8Prefix(line, k);
        setting->value = Str8Trim(Str8Skip(line, k));
    }
    t->all = SettingSliceSub(all, 0, count);
    return t;
}

void Settings_Load(void) {
    if (!g_arena)
        g_arena = ArenaForever(MB(16));
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 path = Settings_Path(scratch.arena);
    String8 text = path.size ? OS_FileRead(scratch.arena, path) : (String8){ 0 };

    /* (read often, and seldom another: only then does it take room) */
    SettingTable const *now = settings_now();
    if (!now || !Str8Match(now->text, text))
        __atomic_store_n(&g_settings_now, settings_read(Str8Copy(g_arena, text)), __ATOMIC_RELEASE);
    ScratchRelease(scratch);
    settings_apply();
}

/* from any thread; what it gives stays as long as the program runs */
String8 Settings_Get(char const *key) {
    SettingTable const *now = settings_now();
    for (u32 i = 0; now && i < now->all.count; i++)
        if (Str8Match(now->all.v[i].key, Str8Literal(key)))
            return now->all.v[i].value;
    return (String8){ 0 };
}

/* A line of the file, taken apart. Every byte of it is in one of the parts,
 * in this order: indent, key, gap, value, tail (spaces after the value),
 * end (its line end: \n, \r\n, or nothing on a last line without one). */
typedef struct {
    String8 indent, key, gap, value, tail, end;
    b32 is_setting; /* not blank, not a comment */
} SettingLine;

internal b32 is_blank(u8 c) {
    return c == ' ' || c == '\t';
}

/* the next line of `text`, which moves past it */
internal SettingLine setting_line_eat(String8 *text) {
    SettingLine l = { 0 };
    String8 t = *text;

    /* the line and its end */
    usize len = 0;
    while (len < t.size && t.str[len] != '\n')
        len++;
    usize end_at = len;
    if (end_at > 0 && t.str[end_at - 1] == '\r')
        end_at--;
    usize next = len < t.size ? len + 1 : len;
    l.end = Str8Substr(t, end_at, next);
    String8 line = Str8Prefix(t, end_at);
    *text = Str8Skip(t, next);

    /* what trails it: as Settings_Load reads it, a \r at either end is a space */
    usize last = line.size;
    while (last > 0 && (is_blank(line.str[last - 1]) || line.str[last - 1] == '\r'))
        last--;
    String8 body = Str8Prefix(line, last);

    /* indent, key, gap, value, tail */
    usize i = 0;
    while (i < body.size && (is_blank(body.str[i]) || body.str[i] == '\r'))
        i++;
    l.indent = Str8Prefix(body, i);

    usize key_end = i;
    while (key_end < body.size && !is_blank(body.str[key_end]))
        key_end++;
    l.key = Str8Substr(body, i, key_end);

    usize value_at = key_end;
    while (value_at < body.size && is_blank(body.str[value_at]))
        value_at++;
    l.gap = Str8Substr(body, key_end, value_at);

    l.value = Str8Skip(body, value_at);
    l.tail = Str8Skip(line, last);

    l.is_setting = l.key.size && l.key.str[0] != '#';
    return l;
}

/* The text of a settings file with one key set to `value` (empty: taken
 * away), and everything else as it was, byte for byte: comments, blank
 * lines, the order, the spacing, other keys, the line ends.
 *
 *   the key is there      its value alone is replaced, on its own line
 *   there twice           the first is the one read, so the one changed
 *   not there             a line `key value` at the end
 *   taken away            its lines go (all of them: a second would
 *                         otherwise start to count)
 *   already so            the very same text
 *
 * A file that was empty gets a first line saying what it is. */
String8 Settings_Edit(Arena *arena, String8 text, String8 key, String8 value) {
    Out o = OutMake();
    String8 rest = text;
    String8 line_end = Str8Lit("\n"); /* as the file's first line ends */
    b32 first_line = b_true;
    b32 found = b_false;

    while (rest.size) {
        String8 before = rest;
        SettingLine l = setting_line_eat(&rest);
        String8 whole = Str8Prefix(before, before.size - rest.size);

        if (first_line && Str8Match(l.end, Str8Lit("\r\n"))) /* (a lone \r at the file's end ends no line) */
            line_end = l.end;
        first_line = b_false;

        b32 ours = l.is_setting && Str8Match(l.key, key);
        if (!ours) {
            OutStr(&o, whole);
            continue;
        }
        if (!value.size)
            continue; /* taken away: this line, and any other of the key */
        if (found) {
            OutStr(&o, whole); /* a second one: never read, left alone */
            continue;
        }
        found = b_true;
        if (Str8Match(l.value, value)) {
            OutStr(&o, whole); /* already so */
            continue;
        }
        OutStr(&o, l.indent);
        OutStr(&o, l.key);
        OutStr(&o, l.gap.size ? l.gap : Str8Lit(" "));
        OutStr(&o, value);
        OutStr(&o, l.end); /* what trailed the old value goes with it */
    }

    if (value.size && !found) {
        if (!text.size)
            OutStr(&o, Str8Lit("# lopan's settings: `key value` a line. The window writes this file (the , key).\n"));
        else if (text.str[text.size - 1] != '\n')
            OutStr(&o, line_end); /* the last line had no end */
        OutStr(&o, key);
        OutStr(&o, Str8Lit(" "));
        OutStr(&o, value);
        OutStr(&o, line_end);
    }

    String8 made = Str8Copy(arena, OutString(&o));
    ArenaRelease(o.arena);
    return made;
}

/* set (an empty value: back to what lopan does by itself) and write the file.
 * The file is read again first, and only the line of this key is changed in
 * it (Settings_Edit): what its owner wrote there stays as they wrote it.
 * Nothing is written when the file already says so. False if it could not
 * be written (a file that is read only, as one a package manager made). */
b32 Settings_Set(char const *key, String8 value) {
    ArenaTemp scratch = ScratchGet(0, 0);
    Settings_Load();
    value = Str8Trim(value);
    String8 path = Settings_Path(scratch.arena);
    String8 was = path.size ? OS_FileRead(scratch.arena, path) : (String8){ 0 };
    String8 now = Settings_Edit(scratch.arena, was, Str8Literal(key), value);

    b32 ok = path.size != 0;
    if (ok && !Str8Match(was, now)) {
        OS_MakeDirs(Str8PathDir(path));
        ok = OS_FileWrite(path, now);
        Settings_Load(); /* as the file says now */
    }
    ScratchRelease(scratch);
    return ok;
}

/* ---- where things are ---- */

String8 Lopan_Home(Arena *arena) {
    String8 env = OS_Env("LOPAN_HOME");
    if (env.size)
        return Str8Copy(arena, env);
    String8 dir = Str8PathDir(OS_ExePath(arena));
    String8 a = Str8PathJoin(arena, dir, Str8Lit("lang"));
    if (OS_StatPath(a).kind == OS_Kind_Dir)
        return a;
    String8 b = OS_RealPath(arena, Str8PathJoin(arena, dir, Str8Lit("../share/lopan")));
    return b;
}

String8 Lopan_CachePath(Arena *arena, String8 root, String8 name, String8 grain, char const *file) {
    String8 cache = OS_UserDir(arena, OS_Dir_Cache);
    if (!cache.size)
        return (String8){ 0 };
    String8 key = HashToHex(arena, HashBytes(Str8Cat3(arena, root, Str8Lit("\n"), grain)));
    key = Str8Prefix(key, 12);
    return Str8F(arena, "%.*s/lopan/%.*s-%.*s/%s", Str8Expand(cache), Str8Expand(name), Str8Expand(key), file);
}
