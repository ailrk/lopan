#include "lopan.h"

/*
 * The interface in the user's language.
 *
 * The English text is its own key: TR("Search   /") is that text in the
 * language chosen, or as it is when there is no translation of it (so a
 * translation that is not finished still works, and English needs no
 * file). A printf format is translated whole, with TRF, and must keep its
 * % fields in the same order.
 *
 * A language is a file, lang/i18n/<code>.txt in lopan's directory:
 *
 *   # 简体中文                      (the first line: its name, in itself)
 *   Search   /<TAB>搜索   /
 *   %u picked<TAB>已选 %u 个
 *
 * a line an entry, the English, a tab, the translation; \t and \n written
 * so. Lines starting with # are notes. The code is what the setting
 * `language` holds; empty, it is the system's (LC_ALL, LC_MESSAGES, LANG:
 * zh_CN.UTF-8 is zh-CN if there is such a file, else zh).
 */

typedef struct { String8 en, tr; } TrEntry;

global Arena   *tr_arena;
global TrEntry *tr_table;       /* open addressing by the hash of the English */
global u32      tr_cap;
global u8       tr_code[16];
global u32      tr_code_len;

internal u64 tr_hash(String8 s) {
    u64 h = 1469598103934665603ull;
    for (usize i = 0; i < s.size; i++) { h ^= s.str[i]; h *= 1099511628211ull; }
    return h;
}

internal String8 tr_unescape(Arena *arena, String8 s) {
    /* with a NUL after it: TrC hands it to printf */
    u8 *out = PushArrayNoZero(arena, u8, s.size + 1);
    usize n = 0;
    for (usize i = 0; i < s.size; i++) {
        u8 c = s.str[i];
        if (c == '\\' && i + 1 < s.size) {
            u8 d = s.str[++i];
            c = d == 't' ? '\t' : d == 'n' ? '\n' : d;
        }
        out[n++] = c;
    }
    out[n] = 0;
    return Str8(out, n);
}

internal String8 tr_dir(Arena *arena) {
    String8 home = Lopan_Home(arena);
    return home.size ? Str8PathJoin(arena, home, Str8Lit("i18n")) : Str8(0, 0);
}

/* the system's language, as a code: "zh-CN", "de"; "" when it says none (C, POSIX) */
internal String8 tr_system(Arena *arena) {
    char const *vars[] = { "LC_ALL", "LC_MESSAGES", "LANG", "LANGUAGE" };
    for (u32 i = 0; i < ArrayCount(vars); i++) {
        String8 v = OS_Env(vars[i]);
        if (!v.size) continue;
        usize colon = Str8FindByte(v, ':');                /* LANGUAGE=zh_CN:en */
        if (colon != STR8_NOT_FOUND) v = Str8Prefix(v, colon);
        usize dot = Str8FindByte(v, '.');                  /* .UTF-8 */
        if (dot != STR8_NOT_FOUND) v = Str8Prefix(v, dot);
        usize at = Str8FindByte(v, '@');
        if (at != STR8_NOT_FOUND) v = Str8Prefix(v, at);
        if (!v.size || Str8Match(v, Str8Lit("C")) || Str8Match(v, Str8Lit("POSIX"))) return Str8(0, 0);
        u8 *out = PushArrayNoZero(arena, u8, v.size);
        for (usize k = 0; k < v.size; k++) out[k] = v.str[k] == '_' ? '-' : v.str[k];
        return Str8(out, v.size);
    }
    return Str8(0, 0);
}

internal String8 tr_file_of(Arena *arena, String8 dir, String8 code) {
    return Str8F(arena, "%.*s/%.*s.txt", Str8Expand(dir), Str8Expand(code));
}

void Tr_Load(String8 language) {
    if (tr_arena) ArenaRelease(tr_arena);
    tr_arena = ArenaAlloc(MB(64));
    tr_table = 0; tr_cap = 0;
    tr_code_len = 0;
    Arena *arena = tr_arena;
    String8 code = Str8Trim(language);
    if (!code.size) code = tr_system(arena);
    String8 dir = tr_dir(arena);
    String8 text = {0};
    if (code.size && dir.size && !Str8Match(code, Str8Lit("en"))) {
        /* zh-CN, else zh */
        text = OS_FileRead(arena, tr_file_of(arena, dir, code));
        usize dash = Str8FindByte(code, '-');
        if (!text.size && dash != STR8_NOT_FOUND) {
            code = Str8Prefix(code, dash);
            text = OS_FileRead(arena, tr_file_of(arena, dir, code));
        }
    }
    if (!text.size) { MemCopy(tr_code, "en", 2); tr_code_len = 2; return; }
    tr_code_len = (u32)Min(code.size, sizeof(tr_code));
    MemCopy(tr_code, code.str, tr_code_len);
    u32 lines = 1;
    for (usize i = 0; i < text.size; i++) lines += text.str[i] == '\n';
    tr_cap = 16;
    while (tr_cap < lines * 2) tr_cap *= 2;
    tr_table = PushArray(arena, TrEntry, tr_cap);
    while (text.size) {
        String8 line = Str8Eat(&text, '\n');
        if (line.size && line.str[line.size - 1] == '\r') line.size--;
        if (!line.size || line.str[0] == '#') continue;
        usize tab = Str8FindByte(line, '\t');
        if (tab == STR8_NOT_FOUND) continue;
        String8 en = tr_unescape(arena, Str8Prefix(line, tab)), tr = tr_unescape(arena, Str8Skip(line, tab + 1));
        if (!en.size || !tr.size) continue;
        u32 at = (u32)tr_hash(en) & (tr_cap - 1);
        while (tr_table[at].en.size && !Str8Match(tr_table[at].en, en)) at = (at + 1) & (tr_cap - 1);
        tr_table[at].en = en; tr_table[at].tr = tr;
    }
}

internal TrEntry *tr_find(String8 en) {
    if (!tr_cap || !en.size) return 0;
    u32 at = (u32)tr_hash(en) & (tr_cap - 1);
    while (tr_table[at].en.size) {
        if (Str8Match(tr_table[at].en, en)) return &tr_table[at];
        at = (at + 1) & (tr_cap - 1);
    }
    return 0;
}

String8 Tr(String8 en) {
    TrEntry *e = tr_find(en);
    return e ? e->tr : en;
}

char const *TrC(char const *en) {
    TrEntry *e = tr_find(Str8C(en));
    return e ? (char const*)e->tr.str : en;
}

String8 Tr_Language(void) { return Str8(tr_code, tr_code_len); }

/* where a code is in lang/i18n/order; those not in it after all that are */
internal u32 tr_rank(String8 order, String8 code) {
    u32 rank = 0;
    while (order.size) {
        String8 line = Str8Trim(Str8Eat(&order, '\n'));
        if (!line.size || line.str[0] == '#') continue;
        if (Str8Match(line, code)) return rank;
        rank++;
    }
    return 1000;
}

/* the languages there are files for, and each one's name (its first line):
 * English first, then as lang/i18n/order says, then by code */
u32 Tr_Languages(Arena *arena, String8 *codes, String8 *names, u32 max) {
    u32 n = 0;
    if (max) { codes[n] = Str8Lit("en"); names[n] = Str8Lit("English"); n++; }
    String8 dir = tr_dir(arena);
    if (!dir.size) return n;
    String8 order = OS_FileRead(arena, Str8PathJoin(arena, dir, Str8Lit("order")));
    OS_DirEntries list = OS_DirListKinds(arena, dir);
    for (u32 i = 0; i < list.count && n < max; i++) {
        String8 f = list.names[i];
        if (f.size < 5 || !Str8Match(Str8Suffix(f, 4), Str8Lit(".txt"))) continue;
        String8 code = Str8Chop(f, 4);
        String8 first = OS_FileRead(arena, Str8PathJoin(arena, dir, f));
        first = Str8Eat(&first, '\n');
        String8 name = Str8HasPrefix(first, Str8Lit("#")) ? Str8Trim(Str8Skip(first, 1)) : code;
        u32 at = n, rank = tr_rank(order, code);
        while (at > 1) {
            u32 r = tr_rank(order, codes[at - 1]);
            if (r < rank || (r == rank && Str8Cmp(codes[at - 1], code) < 0)) break;
            codes[at] = codes[at - 1]; names[at] = names[at - 1]; at--;
        }
        codes[at] = Str8Copy(arena, code); names[at] = Str8Copy(arena, name);
        n++;
    }
    return n;
}
