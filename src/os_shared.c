/* What the OS layers have in common: os_posix.c and os_windows.c include
 * this after their own headers. They give it sys_read and sys_write, the
 * system's read and write on a file descriptor. */

#include "../third_party/cbelt/cbelt.h"

/* ---- errors ---- */

#define CBELT_UNSAFE "calls of the system, and text it formats into a buffer"
void OS_Die(String8 msg) {
    OS_WriteAll(OS_STDERR, Str8Lit("fatal: "));
    OS_WriteAll(OS_STDERR, msg);
    OS_WriteAll(OS_STDERR, Str8Lit("\n"));
    _exit(128);
}

/* cbelt ends the program where it can't go on (no memory, an arena that is full): as lopan does, in every program */
internal void die_of(char const *msg) {
    OS_Die(Str8C(msg));
}
__attribute__((constructor)) internal void die_as_lopan(void) {
    CbeltSetDieHook(die_of);
}

void OS_EPrintF(char const *fmt, ...) {
    char buf[8192];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    OS_WriteAll(OS_STDERR, Str8(buf, Clamp(0, n, (int)sizeof(buf) - 1)));
}

void OS_DieF(char const *fmt, ...) {
    char buf[4096];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    OS_Die(Str8(buf, Clamp(0, n, (int)sizeof(buf) - 1)));
}
#undef CBELT_UNSAFE

/* ---- reading a pipe ---- */

#define CBELT_UNSAFE "bytes that a system's call writes, one behind the other on the arena"
/* What fd has now, read onto the end of the arena (which then holds it):
 * how many bytes, 0 at its end, below 0 on an error (EINTR: ask again). */
internal isize read_onto(Arena *arena, i32 fd) {
    u8 *buf = (u8 *)ArenaPushPackedNoZero(arena, 65536, 1);
    isize n = sys_read(fd, buf, 65536);
    ArenaPopTo(arena, ArenaPos(arena) - 65536 + (n > 0 ? (usize)n : 0));
    return n;
}

/* the arena must not be pushed by anyone else meanwhile: the result grows in place */
String8 OS_ReadAll(Arena *arena, i32 fd) {
    u8 *base = (u8 *)ArenaPushPackedNoZero(arena, 0, 1);
    usize got = 0;
    for (;;) {
        isize n = read_onto(arena, fd);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        got += (usize)n;
    }
    *(u8 *)ArenaPushPackedNoZero(arena, 1, 1) = 0;
    return Str8(base, got);
}

isize OS_ReadSome(i32 fd, void *buf, usize cap) {
    for (;;) {
        isize n = sys_read(fd, buf, Min(cap, (usize)1 << 30));
        if (n < 0 && errno == EINTR)
            continue;
        return n;
    }
}

b32 OS_ProcAsk(OS_Proc *proc, Arena *arena, String8 input, String8 end, String8 *answer) {
    *answer = Str8(0, 0);
    if (!proc->pid)
        return b_false;
    usize sent = 0;
    while (sent < input.size) {
        isize n = sys_write(proc->in, input.str + sent, Min(input.size - sent, (usize)1 << 30));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return b_false;
        sent += (usize)n;
    }
    u8 *base = (u8 *)ArenaPushPackedNoZero(arena, 0, 1);
    usize got = 0;
    for (;;) {
        isize n = read_onto(arena, proc->out);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return b_false;
        got += (usize)n;
        /* the last line is `end` alone */
        if (got >= end.size + 1 && base[got - 1] == '\n' && MemMatch(base + got - 1 - end.size, end.str, end.size) &&
            (got == end.size + 1 || base[got - 2 - end.size] == '\n')) {
            *answer = Str8(base, got - 1 - end.size);
            return b_true;
        }
    }
}
#undef CBELT_UNSAFE

/* ---- where things are kept ---- */

#define USER_DIR_MOST 1024

/* The directories the user chose. Workers read them while the window sets them anew: a path that is there is never changed,
 * another one takes its place */
internal String8 const *g_user_dir[3];
internal Arena *g_user_dir_arena; /* only for the one thread that sets them */

void OS_SetUserDir(OS_DirKind kind, String8 path) {
    if ((u32)kind >= ArrayCount(g_user_dir) || path.size >= USER_DIR_MOST)
        return;
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 dir = Str8Copy(scratch.arena, path);
    /* ~ is the home directory, as it would be in a shell */
    if (path.size && path.str[0] == '~' && (path.size == 1 || path.str[1] == '/' || OS_IS_SEP(path.str[1]))) {
        String8 home = OS_Env("HOME");
        if (home.size + path.size < USER_DIR_MOST)
            dir = Str8Cat2(scratch.arena, home, Str8Skip(path, 1));
    }
    for (usize i = 0; i < dir.size; i++)
        if (OS_IS_SEP(dir.str[i]))
            dir.str[i] = '/';

    String8 const *now = __atomic_load_n(&g_user_dir[kind], __ATOMIC_ACQUIRE);
    if (!Str8Match(now ? *now : (String8){ 0 }, dir)) {
        if (!g_user_dir_arena)
            g_user_dir_arena = ArenaForever(MB(1));
        String8 *next = PushStruct(g_user_dir_arena, String8);
        *next = Str8Copy(g_user_dir_arena, dir);
        __atomic_store_n(&g_user_dir[kind], next, __ATOMIC_RELEASE);
    }
    ScratchRelease(scratch);
}

/* the directory the user chose (a setting), else the one $XDG_..._HOME names; empty if neither */
internal String8 user_dir_chosen(Arena *arena, OS_DirKind kind) {
    String8 const *chosen = 0;
    if ((u32)kind < ArrayCount(g_user_dir))
        chosen = __atomic_load_n(&g_user_dir[kind], __ATOMIC_ACQUIRE);
    if (chosen && OS_IsAbsolute(*chosen))
        return Str8Copy(arena, *chosen);
    String8 set = OS_Env(kind == OS_Dir_Cache   ? "XDG_CACHE_HOME"
                         : kind == OS_Dir_State ? "XDG_STATE_HOME"
                                                : "XDG_CONFIG_HOME");
    return OS_IsAbsolute(set) ? Str8Copy(arena, set) : (String8){ 0 };
}

/* ---- watching ---- */

/* Is a change to `name` (in a directory named .git, or not) a change to the
 * project? Not a name starting with a dot (an editor's swap file), nor
 * "4913" (vim checks it can write a directory by making it); in .git only
 * index and HEAD are. */
internal b32 change_counts(b32 in_git, String8 name) {
    if (in_git)
        return Str8Match(name, Str8Lit("index")) || Str8Match(name, Str8Lit("HEAD"));
    return !(name.size && name.str[0] == '.') && !Str8Match(name, Str8Lit("4913"));
}

#define CBELT_UNSAFE "sorted as an array of so many"
/* the directories asked to be watched, sorted, so a change's directory is found among them quickly */
internal int cmp_dir(void const *a, void const *b, void *ctx) {
    (void)ctx;
    return Str8Cmp(*(String8 const *)a, *(String8 const *)b);
}
internal void dirs_sort(String8 *dirs, u32 count) {
    Sort(dirs, count, sizeof(String8), cmp_dir, 0);
}

internal b32 dirs_have(String8 const *dirs, u32 count, String8 dir) {
    u32 lo = 0, hi = count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        int c = Str8Cmp(dirs[mid], dir);
        if (c == 0)
            return b_true;
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return b_false;
}
#undef CBELT_UNSAFE
