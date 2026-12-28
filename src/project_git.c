/*
 * What git knows: which files changed together, what is not committed.
 *
 * Part of lopan_project.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- git: which files changed together ---- */

internal void cochange_in(Project *p, String8 prefix) {
    Arena *arena = p->arena;
    String8 where = prefix.size ? Str8PathJoin(arena, p->root, prefix) : p->root;
    String8 argv[] = {
        Str8Lit("git"),
        Str8Lit("-C"),
        where,
        Str8Lit("-c"),
        Str8Lit("core.quotepath=off"),
        Str8Lit("log"),
        Str8Lit("--no-merges"),
        Str8Lit("--name-only"),
        Str8Lit("--format=%x01"),
        Str8Lit("-n"),
        Str8Lit(PROJ_MAX_COMMITS),
        /* a directory inside a repository: its commits only, its files named from it */
        Str8Lit("--relative"),
        Str8Lit("--"),
        Str8Lit("."),
    };
    i32 code;
    Arena *log_arena = ArenaAlloc(GB(4));
    String8 log = OS_RunCapture(log_arena, argv, ArrayCount(argv), &code);
    if (code != 0) {
        ArenaRelease(log_arena);
        return;
    }

    Arena *pair_arena = ArenaAlloc(GB(4));
    u64 *pairs = (u64 *)pair_arena->base;
    u64 pair_count = 0;
    u32 files[PROJ_MAX_COMMIT_FILES];
    u32 n = 0;
    b32 too_many = b_false;
    for (;;) {
        b32 end = log.size == 0;
        String8 line = Str8Eat(&log, '\n');
        if (end || (line.size && line.str[0] == 1)) {
            if (!too_many)
                for (u32 i = 0; i < n; i++)
                    for (u32 j = i + 1; j < n; j++) {
                        u32 a = Min(files[i], files[j]), b = Max(files[i], files[j]);
                        if (a == b)
                            continue;
                        *(u64 *)ArenaPushPackedNoZero(pair_arena, sizeof(u64), 8) = (u64)a << 32 | b;
                        pair_count++;
                    }
            n = 0;
            too_many = b_false;
            if (end)
                break;
            continue;
        }
        if (!line.size)
            continue;
        u32 at = file_find(p, prefix.size ? Str8PathJoin(log_arena, prefix, line) : line);
        if (at == NONE)
            continue;
        if (n == PROJ_MAX_COMMIT_FILES)
            too_many = b_true;
        else
            files[n++] = at;
    }
    Sort(pairs, pair_count, sizeof(u64), cmp_u64, 0);
    for (u64 i = 0; i < pair_count;) {
        u64 j = i;
        while (j < pair_count && pairs[j] == pairs[i])
            j++;
        if (j - i >= 2) {
            PUSH_GROW(arena, p->pairs, p->pair_count, p->pair_cap, CoPair);
            CoPair *cp = &p->pairs[p->pair_count++];
            cp->a = Str8Copy(arena, p->files[pairs[i] >> 32].path);
            cp->b = Str8Copy(arena, p->files[pairs[i] & 0xffffffffu].path);
            cp->count = (u32)(j - i);
        }
        i = j;
    }
    ArenaRelease(pair_arena);
    ArenaRelease(log_arena);
}

internal void cochange(Project *p) {
    for (u32 i = 0; i < p->repo_count; i++)
        cochange_in(p, p->repos[i]);
}

/* ---- git: what is not committed ---- */

/* The lines that differ from the last commit, from `git diff -U0 HEAD`,
 * and files git does not know yet. Kept per refresh; the index marks the
 * smallest nodes over those lines (attribute `changed`). */
internal void uncommitted(Project *p) {
    if (!p->hunk_arena)
        p->hunk_arena = ArenaAlloc(GB(1));
    ArenaClear(p->hunk_arena);
    p->hunks = (Hunk *)p->hunk_arena->base;
    p->hunk_count = 0;
    if (!p->in_git)
        return;
    Arena *arena = ArenaAlloc(GB(2));
    Arena *strings = ArenaAlloc(GB(1));
    Hunk *list = GrowStruct(arena, Hunk);
    u32 count = 0;
    for (u32 rp = 0; rp < p->repo_count; rp++) {
        String8 prefix = p->repos[rp];
        String8 where = prefix.size ? Str8PathJoin(strings, p->root, prefix) : p->root;
        {
            String8 argv[] = {
                Str8Lit("git"),
                Str8Lit("-C"),
                where,
                Str8Lit("-c"),
                Str8Lit("core.quotepath=off"),
                Str8Lit("diff"),
                Str8Lit("-U0"),
                Str8Lit("--no-color"),
                Str8Lit("--no-ext-diff"),
                Str8Lit("--relative"),
                Str8Lit("HEAD"),
                Str8Lit("--"),
                Str8Lit(".")
            }; /* (. : git looks at this directory only, not the whole repository around it) */
            i32 code;
            Arena *out_arena = ArenaAlloc(GB(2));
            String8 out = OS_RunCapture(out_arena, argv, ArrayCount(argv), &code);
            String8 path = { 0 };
            /* the lines each hunk removed, gathered as they come: "-" lines after its @@ */
            Out old = OutMake();
            u32 cur = NONE;
#define OLD_END()                                                                                                      \
    do {                                                                                                               \
        if (cur != NONE)                                                                                               \
            list[cur].old = Str8Copy(strings, OutString(&old));                                                        \
        ArenaClear(old.arena);                                                                                         \
        cur = NONE;                                                                                                    \
    } while (0)
            while (code == 0 && out.size) {
                String8 line = Str8Eat(&out, '\n');
                if (cur != NONE && line.size && line.str[0] == '-' && !Str8HasPrefix(line, Str8Lit("--- "))) {
                    OutStr(&old, Str8Skip(line, 1));
                    OutStr(&old, Str8Lit("\n"));
                    continue;
                }
                if (Str8HasPrefix(line, Str8Lit("@@ ")) || Str8HasPrefix(line, Str8Lit("diff ")))
                    OLD_END();
                if (Str8HasPrefix(line, Str8Lit("+++ "))) {
                    path = Str8Skip(line, 4);
                    if (Str8HasPrefix(path, Str8Lit("b/")))
                        path = prefix.size ? Str8PathJoin(strings, prefix, Str8Skip(path, 2))
                                           : Str8Copy(strings, Str8Skip(path, 2));
                    else
                        path = Str8(0, 0); /* /dev/null: the file is gone */
                } else if (Str8HasPrefix(line, Str8Lit("@@ ")) && path.size) {
                    /* @@ -a,b +c,d @@ : d lines from c are new (d = 0: lines were only removed, before c + 1) */
                    usize plus = Str8FindByte(line, '+');
                    if (plus == STR8_NOT_FOUND)
                        continue;
                    String8 rest = Str8Skip(line, plus + 1);
                    String8 nums = Str8Eat(&rest, ' ');
                    String8 start = Str8Eat(&nums, ',');
                    u32 c = (u32)Str8ToU64(start, 10), d = nums.size ? (u32)Str8ToU64(nums, 10) : 1;
                    Hunk *h = GrowStruct(arena, Hunk);
                    Unused(h);
                    list[count].path = path;
                    list[count].line0 = d ? c : (c ? c : 1);
                    list[count].line1 = d ? c + d - 1 : (c ? c : 1);
                    list[count].only_removed = d == 0;
                    list[count].old = Str8(0, 0);
                    cur = count;
                    count++;
                }
            }
            OLD_END();
#undef OLD_END
            ArenaRelease(old.arena);
            ArenaRelease(out_arena);
        }
        {
            String8 argv[] = { Str8Lit("git"),
                               Str8Lit("-C"),
                               where,
                               Str8Lit("ls-files"),
                               Str8Lit("-z"),
                               Str8Lit("--others"),
                               Str8Lit("--exclude-standard") };
            i32 code;
            Arena *out_arena = ArenaAlloc(GB(1));
            String8 out = OS_RunCapture(out_arena, argv, ArrayCount(argv), &code);
            while (code == 0 && out.size) {
                String8 path = Str8Eat(&out, 0);
                if (!path.size)
                    continue;
                GrowStruct(arena, Hunk);
                list[count].path = prefix.size ? Str8PathJoin(strings, prefix, path) : Str8Copy(strings, path);
                list[count].line0 = list[count].line1 = 0;
                list[count].only_removed = b_false;
                list[count].old = Str8(0, 0);
                count++;
            }
            ArenaRelease(out_arena);
        }
    }
    /* the array first, then its strings behind it */
    for (u32 i = 0; i < count; i++)
        *GrowStruct(p->hunk_arena, Hunk) = list[i];
    for (u32 i = 0; i < count; i++) {
        p->hunks[i].path = Str8Copy(p->hunk_arena, list[i].path);
        p->hunks[i].old = Str8Copy(p->hunk_arena, list[i].old);
    }
    p->hunk_count = count;
    ArenaRelease(arena);
    ArenaRelease(strings);
}
