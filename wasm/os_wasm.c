/*
 * The operating system, for a page in a browser: os.h as os_posix.c gives
 * it (Emscripten has files, time and the rest), except what a page does
 * not have.
 *
 *   memory      no address space to reserve: malloc (arena_wasm.c asks for
 *               sizes a page can afford)
 *   watching    no inotify: but in a page files change only through
 *               lopan itself (an edit), so a write through here is what
 *               is watched. Writes to its own state and cache are not.
 *   processes   none. A frontend is a function in this module (ts_wasm.c);
 *               running `lopan-ts LANG` calls it, with its stdin and
 *               stdout as files. Anything else (git, a layer's script)
 *               is "not found", which lopan already takes in its stride.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

#define OS_MemReserve  OS_MemReserve_native
#define OS_MemRelease  OS_MemRelease_native
#define OS_MemSpare    OS_MemSpare_native
#define OS_RunCapture  OS_RunCapture_native
#define OS_Run         OS_Run_native
#define OS_RunMany     OS_RunMany_native
#define OS_RunOf       OS_RunOf_native
#define OS_RunEnd      OS_RunEnd_native
#define OS_ThreadStart OS_ThreadStart_native
#define OS_ProcStart   OS_ProcStart_native
#define OS_ProcAsk     OS_ProcAsk_native
#define OS_ProcStop    OS_ProcStop_native
#define OS_ProcKill    OS_ProcKill_native
#define OS_Spawn       OS_Spawn_native
#define OS_Exec        OS_Exec_native
#define OS_CpuCount    OS_CpuCount_native
#define OS_FileWrite   OS_FileWrite_native
#define OS_FileAppend  OS_FileAppend_native
#define OS_Remove      OS_Remove_native
#define OS_Rename      OS_Rename_native
#define OS_WatchMake   OS_WatchMake_native
#define OS_WatchDirs   OS_WatchDirs_native
#define OS_WatchPoll   OS_WatchPoll_native
#define OS_WatchFree   OS_WatchFree_native
#include "../src/os_posix.c"
#undef OS_MemReserve
#undef OS_MemRelease
#undef OS_MemSpare
#undef OS_RunCapture
#undef OS_Run
#undef OS_RunMany
#undef OS_RunOf
#undef OS_RunEnd
#undef OS_ThreadStart
#undef OS_ProcStart
#undef OS_ProcAsk
#undef OS_ProcStop
#undef OS_ProcKill
#undef OS_Spawn
#undef OS_Exec
#undef OS_CpuCount
#undef OS_FileWrite
#undef OS_FileAppend
#undef OS_Remove
#undef OS_Rename
#undef OS_WatchMake
#undef OS_WatchDirs
#undef OS_WatchPoll
#undef OS_WatchFree

/* os.h declared these under the names given to the native ones above: here they are again */
b32 OS_FileWrite(String8 path, String8 data);
b32 OS_FileAppend(String8 path, String8 data);
b32 OS_Remove(String8 path);
b32 OS_Rename(String8 from, String8 to);

int  Web_RunTs(int argc, char **argv);
void Web_ArenaNote(b32 on);
void Web_ArenaReleaseNoted(void);

void *OS_MemReserve(usize size) {
    /* usize is 64 bits, a page's addresses 32: more than that cannot be had, and must not be cut short silently */
    if (size > (usize)0xffffffffu) OS_Die(Str8Lit("out of memory: asked for more than a page can address"));
    void *mem = malloc(size);
    if (!mem) OS_Die(Str8Lit("out of memory: the page has no more to give"));
    return mem;
}
void OS_MemRelease(void *ptr, usize size) { (void)size; free(ptr); }
u32 OS_CpuCount(void) { return 1; }

String8 OS_RunCapture(Arena *arena, String8 *argv, u32 argc, i32 *exit_code) {
    (void)arena; (void)argv; (void)argc;
    *exit_code = 127;       /* as a shell says: not found */
    return Str8(0, 0);
}
/* a page's memory is malloc's: nobody else can have it */
void OS_MemSpare(void *ptr, usize size) {
    (void)ptr, (void)size;
}

static b32 is_ts(String8 cmd) {
    usize at = cmd.size;
    while (at > 0 && cmd.str[at-1] != '/') at--;
    return Str8Match(Str8Skip(cmd, at), Str8Lit("lopan-ts"));
}

String8 OS_Run(Arena *arena, String8 *argv, u32 argc, String8 cwd, String8 input, b32 quiet, i32 *exit_code) {
    (void)quiet;
    *exit_code = 127;
    if (!argc || !is_ts(argv[0])) return Str8(0, 0);
    /* scratch arenas are made on first use: before the noting, so they stay */
    { ArenaTemp t = ScratchGet(0, 0); ScratchRelease(t); }
    char *args[40];
    u32 n = 0;
    for (; n < argc && n < 39; n++) args[n] = Str8CStr(arena, argv[n]);
    args[n] = 0;
    char was[1024];
    if (!getcwd(was, sizeof(was))) was[0] = 0;
    if (cwd.size && chdir(Str8CStr(arena, cwd)) != 0) return Str8(0, 0);
    /* its stdin and stdout are files for the length of the call */
    OS_FileWrite(Str8Lit("/tmp/lopan-in"), input);
    fflush(stdout);
    int keep_in = dup(0), keep_out = dup(1);
    if (!freopen("/tmp/lopan-in", "r", stdin) || !freopen("/tmp/lopan-out", "w", stdout)) return Str8(0, 0);
    Web_ArenaNote(b_true);
    *exit_code = Web_RunTs((int)n, args);
    Web_ArenaReleaseNoted();
    fflush(stdout);
    dup2(keep_in, 0); dup2(keep_out, 1);
    close(keep_in); close(keep_out);
    clearerr(stdin); clearerr(stdout);
    if (was[0]) { int r = chdir(was); (void)r; }
    return OS_FileRead(arena, Str8Lit("/tmp/lopan-out"));
}

String8 OS_RunOf(OS_Running *who, Arena *arena, String8 *argv, u32 argc, String8 cwd, String8 input, b32 quiet, i32 *exit_code) {
    (void)who;
    return OS_Run(arena, argv, argc, cwd, input, quiet, exit_code);
}
void OS_RunEnd(OS_Running *who) { (void)who; }
b32 OS_ThreadStart(void (*work)(void *arg), void *arg) { work(arg); return b_true; }

u32 OS_RunMany(String8 *argv, u32 argc, String8 cwd, b32 quiet, u32 n, String8 *inputs, String8 *outputs, Arena **arenas, i32 *codes) {
    u32 ok = 0;
    for (u32 i = 0; i < n; i++) {
        arenas[i] = ArenaAlloc(GB(4));
        i32 code = 127;
        outputs[i] = OS_Run(arenas[i], argv, argc, cwd, inputs[i], quiet, &code);
        if (codes) codes[i] = code;
        if (code == 0) ok++;
    }
    return ok;
}

/* nothing stays running, nothing is started */
OS_Proc OS_ProcStart(String8 *argv, u32 argc, String8 cwd, b32 quiet) { (void)argv; (void)argc; (void)cwd; (void)quiet; OS_Proc p = {0}; return p; }
b32  OS_ProcAsk(OS_Proc *p, Arena *arena, String8 input, String8 end, String8 *out) { (void)p; (void)arena; (void)input; (void)end; (void)out; return b_false; }
i32 OS_ProcStop(OS_Proc *p) { (void)p; return -1; }
void OS_ProcKill(OS_Proc *p) { (void)p; }
b32  OS_Spawn(String8 *argv, u32 argc, String8 cwd) { (void)argv; (void)argc; (void)cwd; return b_false; }
void OS_Exec(String8 *argv, u32 argc) { (void)argv; (void)argc; }

/* ---- watching: a page's files change only when lopan writes them ---- */

static b32 g_written;

static void written(String8 path) {
    /* its own settings, state and cache are not the project */
    if (!Str8HasPrefix(path, Str8Lit("/home/web/")) && !Str8HasPrefix(path, Str8Lit("/tmp/"))) g_written = b_true;
}
b32 OS_FileWrite(String8 path, String8 data)  { written(path); return OS_FileWrite_native(path, data); }
b32 OS_FileAppend(String8 path, String8 data) { written(path); return OS_FileAppend_native(path, data); }
b32 OS_Remove(String8 path)                   { written(path); return OS_Remove_native(path); }
b32 OS_Rename(String8 from, String8 to)       { written(from); written(to); return OS_Rename_native(from, to); }

static int g_watch_mark;
#define g_watch (*(OS_Watch*)&g_watch_mark)
OS_Watch *OS_WatchMake(void) { return &g_watch; }
void      OS_WatchDirs(OS_Watch *w, String8 *dirs, u32 count) { (void)w; (void)dirs; (void)count; g_written = b_false; }
i32       OS_WatchPoll(OS_Watch *w) { (void)w; b32 c = g_written; g_written = b_false; return c ? 1 : 0; }
void      OS_WatchFree(OS_Watch *w) { (void)w; }
