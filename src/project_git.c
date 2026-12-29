/*
 * What git knows: which files changed together, what is not committed.
 *
 * Part of lopan_project.c: included there, in this place, and not
 * compiled by itself (it uses what comes before it in that file).
 */

/* ---- git, asked ---- */

/* Every question to git goes through here. A repository's own configuration names commands that git runs by itself, and it
 * comes along with a project somebody was given (an archive, a shared folder, a folder in a clone that is a repository by
 * itself): to look at a project must run none of them. What is said with -c goes before what the repository says. (Filters
 * and hooks have names of their own: filters_taken.) */
String8 Git_Ask(Arena *arena, String8 dir, String8 const *args, u32 count, String8 input, i32 *code) {
    char const *const first[] = {
        "-c", "core.fsmonitor=false", "-c", "core.hooksPath=/dev/null", "-c", "log.showSignature=false",
        /* a clone without all of its past fetches what it lacks, by a program that its address may name */
        "-c", "protocol.allow=never", "-c", "protocol.ext.allow=never", "-c", "protocol.fd.allow=never", "-c",
        "protocol.file.allow=never", "-c", "protocol.git.allow=never", "-c", "protocol.ssh.allow=never", "-c",
        "protocol.http.allow=never", "-c", "protocol.https.allow=never", "-c", "protocol.ftp.allow=never", "-c",
        "protocol.ftps.allow=never", "-c", "core.quotepath=off"
    };
    /* (a submodule is compared by its commit: to look into it, git would run what its configuration says) */
    char const *const of_diffs[] = { "--no-ext-diff", "--no-textconv", "--submodule=short",
                                     "--ignore-submodules=dirty" };
    ArenaTemp t = ScratchGet(&arena, 1);
    String8 *argv = PushArray(t.arena, String8, 3 + ArrayCount(first) + count + ArrayCount(of_diffs));
    u32 n = 0;
    argv[n++] = Str8Lit("git");
    argv[n++] = Str8Lit("-C");
    argv[n++] = dir;
    for (u32 i = 0; i < ArrayCount(first); i++)
        argv[n++] = Str8C(first[i]);
    b32 told = b_false; /* the command: the first that is no -c with its value */
    for (u32 i = 0; i < count; i++) {
        argv[n++] = args[i];
        if (told)
            continue;
        if (Str8Match(args[i], Str8Lit("-c")) && i + 1 < count) {
            argv[n++] = args[++i];
            continue;
        }
        told = b_true;
        b32 compares = Str8Match(args[i], Str8Lit("diff")) || Str8Match(args[i], Str8Lit("log"));
        for (u32 k = 0; compares && k < ArrayCount(of_diffs); k++)
            argv[n++] = Str8C(of_diffs[k]);
    }
    String8 answer = OS_Run(arena, argv, n, Str8(0, 0), input, b_true, code);
    ScratchRelease(t);
    return answer;
}

/* The filters (.gitattributes: filter=NAME) that `git diff` may not use, as the project itself says what they run, and not the
 * user's own configuration; and what takes them away, to be said before `diff`. unsure: not all can be taken away, so
 * nothing may be compared. hooks: it names hooks, too. `diff` runs one when it writes down the times of the files it has
 * compared, so it is told not to. (To switch them off, hook.EVENT.enabled=false, isn't enough: git 2.54 doesn't know it, and a
 * later one passes over it if a hook has the event's name.) */
#define FILTERS_MOST 64
typedef struct {
    String8 names[FILTERS_MOST];
    u32 count;
    String8 args[FILTERS_MOST * 6 + 2];
    u32 arg_count;
    b32 unsure, hooks;
} FiltersTaken;

typedef struct {
    b32 own; /* the user's: their configuration, or the system's */
    String8 key, value;
} GitSaid;

internal void filter_take(FiltersTaken *f, Arena *arena, String8 name) {
    for (u32 i = 0; i < f->count; i++)
        if (Str8Match(f->names[i], name))
            return;
    /* (`-c filter.a=b.clean=` would say something of `filter.a`) */
    if (f->count == FILTERS_MOST || Str8FindByte(name, '=') != STR8_NOT_FOUND) {
        f->unsure = b_true;
        return;
    }
    f->names[f->count++] = name;
    char const *const nothing[] = { "clean=", "process=", "required=false" };
    for (u32 i = 0; i < ArrayCount(nothing); i++) {
        f->args[f->arg_count++] = Str8Lit("-c");
        f->args[f->arg_count++] = Str8F(arena, "filter.%.*s.%s", Str8Expand(name), nothing[i]);
    }
}

internal FiltersTaken filters_taken(Arena *arena, String8 where) {
    FiltersTaken f = { 0 };
    String8 ask[] = { Str8Lit("config"),       Str8Lit("-z"),           Str8Lit("--includes"),
                      Str8Lit("--show-scope"), Str8Lit("--get-regexp"), Str8Lit("^(filter|lfs\\.extension|hook)\\.") };
    i32 code;
    String8 said = Git_Ask(arena, where, ask, ArrayCount(ask), Str8(0, 0), &code);
    b32 scopes = code != 129;
    if (!scopes) { /* a git before 2.26 doesn't say whose they are: all are taken for the project's */
        ask[3] = ask[2];
        said = Git_Ask(arena, where, ask, ArrayCount(ask), Str8(0, 0), &code);
    }
    f.unsure = code != 0 && code != 1; /* (1: there are none) */

    /* SCOPE \0 KEY \n VALUE \0, for each */
    u32 most = 1, count = 0;
    for (usize i = 0; i < said.size; i++)
        most += said.str[i] == 0;
    GitSaid *all = PushArray(arena, GitSaid, most);
    while (said.size) {
        String8 scope = scopes ? Str8Eat(&said, 0) : Str8(0, 0), value = Str8Eat(&said, 0), key = Str8Eat(&value, '\n');
        b32 own = Str8Match(scope, Str8Lit("system")) || Str8Match(scope, Str8Lit("global"));
        all[count++] = (GitSaid){ own, key, value };
    }
    String8 filter = Str8Lit("filter.");
    for (u32 i = 0; i < count; i++) {
        GitSaid *g = &all[i];
        b32 known = g->own; /* or the same is said by the user */
        for (u32 k = 0; k < count && !known; k++)
            known = all[k].own && Str8Match(all[k].key, g->key) && Str8Match(all[k].value, g->value);
        if (known)
            continue;
        if (Str8HasPrefix(g->key, Str8Lit("hook."))) {
            f.hooks = b_true;
            continue;
        }
        if (!Str8HasPrefix(g->key, filter)) {
            filter_take(&f, arena, Str8Lit("lfs")); /* git-lfs runs what lfs.extension.NAME.clean says */
            continue;
        }
        usize last = Str8FindByteRev(g->key, '.');
        String8 what = Str8Skip(g->key, last + 1);
        b32 runs = Str8Match(what, Str8Lit("clean")) || Str8Match(what, Str8Lit("process"));
        if (runs && last > filter.size)
            filter_take(&f, arena, Str8Skip(Str8Prefix(g->key, last), filter.size));
    }
    if (f.hooks) {
        f.args[f.arg_count++] = Str8Lit("-c");
        f.args[f.arg_count++] = Str8Lit("diff.autoRefreshIndex=false");
    }
    return f;
}

/* Of the files compared without their filter nothing is known: how they are kept is not how they lie there. The hunks of
 * such files, from list[from] on, are taken out; so many are left */
internal u32 hunks_unfiltered(FiltersTaken const *f, String8 where, String8 prefix, Hunk *list, u32 from, u32 count) {
    if (!f->count || from == count)
        return count;
    Arena *arena = ArenaAlloc(GB(1));
    Out paths = OutMake();
    for (u32 i = from; i < count; i++) {
        String8 path = prefix.size ? Str8Skip(list[i].path, prefix.size + 1) : list[i].path;
        OutStr(&paths, path);
        OutStr(&paths, Str8("\0", 1));
    }
    String8 ask[] = { Str8Lit("check-attr"), Str8Lit("-z"), Str8Lit("--stdin"), Str8Lit("filter") };
    i32 code;
    String8 said = Git_Ask(arena, where, ask, ArrayCount(ask), OutString(&paths), &code);
    u32 kept = from;
    for (u32 i = from; i < count; i++) {
        Str8Eat(&said, 0); /* PATH \0 filter \0 VALUE \0, in the order asked */
        Str8Eat(&said, 0);
        String8 value = Str8Eat(&said, 0);
        b32 taken = code != 0;
        for (u32 k = 0; k < f->count && !taken; k++)
            taken = Str8Match(f->names[k], value);
        if (!taken)
            list[kept++] = list[i];
    }
    ArenaRelease(paths.arena);
    ArenaRelease(arena);
    return kept;
}

/* ---- git: which files changed together ---- */

internal void cochange_in(Project *p, String8 prefix) {
    Arena *arena = p->arena;
    String8 where = prefix.size ? Str8PathJoin(arena, p->root, prefix) : p->root;
    String8 ask[] = {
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
    String8 log = Git_Ask(log_arena, where, ask, ArrayCount(ask), Str8(0, 0), &code);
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
            FiltersTaken *filters = PushStruct(strings, FiltersTaken);
            *filters = filters_taken(strings, where);
            String8 diff[] = {
                Str8Lit("diff"), Str8Lit("-U0"), Str8Lit("--no-color"), Str8Lit("--relative"),
                Str8Lit("HEAD"), Str8Lit("--"),  Str8Lit(".")
            }; /* (. : git looks at this directory only, not the whole repository around it) */
            String8 ask[ArrayCount(filters->args) + ArrayCount(diff)];
            u32 n = 0;
            for (u32 i = 0; i < filters->arg_count; i++)
                ask[n++] = filters->args[i];
            for (u32 i = 0; i < ArrayCount(diff); i++)
                ask[n++] = diff[i];
            i32 code = 1;
            u32 first = count;
            Arena *out_arena = ArenaAlloc(GB(2));
            String8 out = { 0 };
            if (!filters->unsure)
                out = Git_Ask(out_arena, where, ask, n, Str8(0, 0), &code);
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
            count = hunks_unfiltered(filters, where, prefix, list, first, count);
        }
        {
            String8 ask[] = { Str8Lit("ls-files"), Str8Lit("-z"), Str8Lit("--others"), Str8Lit("--exclude-standard") };
            i32 code;
            Arena *out_arena = ArenaAlloc(GB(1));
            String8 out = Git_Ask(out_arena, where, ask, ArrayCount(ask), Str8(0, 0), &code);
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
