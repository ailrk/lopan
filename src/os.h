#ifndef OS_H
#define OS_H

#include "base_types.h"
#include "base_string.h"
#include "base_sort.h"

/* Everything that touches the operating system (a subset of gyt's os.h).
 * os_posix.c: Linux, macOS and the like; os_windows.c: Windows. Paths are
 * UTF-8 with / between parts everywhere (on Windows too: C:/Users/...). */

#if defined(_WIN32)
#define OS_EXE      ".exe" /* what a program's file name ends in */
#define OS_LIST_SEP ';'    /* between paths in one variable (PATH) */
#else
#define OS_EXE      ""
#define OS_LIST_SEP ':'
#endif

#define OS_STDIN  0
#define OS_STDOUT 1
#define OS_STDERR 2

typedef enum {
    OS_Kind_None = 0, /* does not exist */
    OS_Kind_File,
    OS_Kind_Dir,
    OS_Kind_Other, /* symlink, fifo, device... */
} OS_Kind;

typedef struct {
    OS_Kind kind;
    u64 size;
    u64 mtime; /* nanoseconds; only to notice a change */
    u32 mode;  /* who may read, write and run it: the nine bits (0755), a directory's sticky and group
                * bit too (01000, 02000); 0 where the system has none */
} OS_Stat;

/* raw I/O */
void OS_WriteAll(i32 fd, String8 s);
isize OS_ReadSome(i32 fd, void *buf, usize cap); /* what is there, up to cap; 0 at the end, < 0 on error */
b32 OS_ReadWithin(i32 fd, u32 ms); /* a pipe: within so long, something to read, or its end? Waits for it */
b32 OS_ReadWaits(i32 fd);          /* a pipe: is there anything to read now? Asks, and does not wait */
void OS_Die(String8 msg) __attribute__((noreturn));
void OS_DieF(char const *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
void OS_EPrintF(char const *fmt, ...) __attribute__((format(printf, 1, 2))); /* plain stderr */

/* files */
OS_Stat OS_StatPath(String8 path);               /* does not follow symlinks */
String8 OS_FileRead(Arena *arena, String8 path); /* empty on error */
String8 OS_ReadAll(Arena *arena, i32 fd);        /* until EOF (stdin, pipes) */
b32 OS_FileWrite(String8 path, String8 data);    /* tmp + rename */
/* the same, for a file that only its owner may read: it may hold a password that somebody typed */
b32 OS_FileWritePrivate(String8 path, String8 data);
b32 OS_MakeDirPrivate(String8 path);    /* and those it is in; nobody else may look into it, also if it was there */
b32 OS_SetMode(String8 path, u32 mode); /* as in OS_Stat; true where the system has none */
b32 OS_FileAppend(String8 path, String8 data); /* at its end; made if missing */

/* Only one holder of a lock at a time, among all programs that take it; `path` is a file for nothing else, made if
 * missing. Waits at most `wait_ms`; -1 if it was not to be had. A program that ends lets go of it. */
isize OS_LockTake(String8 path, u32 wait_ms);
void OS_LockDrop(isize lock);

/* direct children names (not paths) with their kind, excluding . and .. */
typedef struct {
    String8 *names;
    u8 *kinds;
    u32 count;
} OS_DirEntries;
OS_DirEntries OS_DirListKinds(Arena *arena, String8 dir);
/* the disk space a directory and everything under it takes, as du counts it (links not followed) */
u64 OS_DirUsage(String8 dir);

/* memory: reserved address space is not yet memory to use; commit makes
 * it so (Windows asks for that, the others back a page when it is touched) */
void *OS_MemReserve(usize size);
void OS_MemCommit(void *ptr, usize size);
void OS_MemRelease(void *ptr, usize size);
/* what is in it isn't needed any more: the system may have the memory. It stays ours, with anything in it */
void OS_MemSpare(void *ptr, usize size);

/* run argv (argv[0] looked up in PATH), stdin closed, stderr dropped;
 * returns its stdout. *exit_code is 127 if it could not be run. */
String8 OS_RunCapture(Arena *arena, String8 *argv, u32 argc, i32 *exit_code);

/* the same with a working directory (empty = this one) and bytes for its
 * stdin; `quiet` drops its stderr */
String8 OS_Run(Arena *arena, String8 *argv, u32 argc, String8 cwd, String8 input, b32 quiet, i32 *exit_code);
/* The same, and another thread can end the program while it runs (OS_RunEnd): what it said until then is returned. `who` is
 * all 0 before, but for `family`, and has to last until OS_RunOf returns */
typedef struct {
    b32 family; /* set before: what the program starts itself is ended with it. Ctrl+C in a terminal doesn't reach it then */
    i32 pid;
    b32 ended; /* before it was started, too: then it never is */
    void *sys;
} OS_Running;
String8 OS_RunOf(OS_Running *who, Arena *arena, String8 *argv, u32 argc, String8 cwd, String8 input, b32 quiet,
                 i32 *exit_code);
void OS_RunEnd(OS_Running *who);
/* the same command `n` times at once, each with its own stdin bytes;
 * outputs[i] is what run i printed (each in an arena of its own, which
 * the caller owns through arenas[i]); codes[i] is its exit code (127: it
 * could not be run). Returns how many exited with 0. */
u32 OS_RunMany(String8 *argv, u32 argc, String8 cwd, b32 quiet, u32 n, String8 *inputs, String8 *outputs,
               Arena **arenas, i32 *codes);
u32 OS_CpuCount(void);
/* a program kept running, talked to through its stdin and stdout */
typedef struct {
    i32 pid, in, out;
    void *sys;
} OS_Proc;
OS_Proc OS_ProcStart(String8 *argv, u32 argc, String8 cwd, b32 quiet); /* pid 0: could not */
/* write `input`, then read until the output ends with a line that is
 * `end` alone; that line is not part of the result. False if it died. */
b32 OS_ProcAsk(OS_Proc *proc, Arena *arena, String8 input, String8 end, String8 *answer);
/* its pipes closed, its exit code (-1: it was not running). It has OS_STOP_MS to end by itself */
#define OS_STOP_MS 2000
i32 OS_ProcStop(OS_Proc *proc);
/* ended now, from any thread: whoever waits on its output stops waiting.
 * OS_ProcStop is still called after, to collect it */
void OS_ProcKill(OS_Proc *proc);
/* `work` on a thread of its own, to its end; nobody waits for it. False: there was none to be had. (On a web page there are
 * none: it is done here and now) */
b32 OS_ThreadStart(void (*work)(void *arg), void *arg);
/* start it and do not wait (an editor, a browser) */
b32 OS_Spawn(String8 *argv, u32 argc, String8 cwd);

/* for a program with a window, first of all: what it prints goes to the terminal it was started from. On Windows
 * such a program has none of its own, nor is it given its parent's; elsewhere there is nothing to do */
void OS_PrintToTerminal(void);
/* Once whoever draws the window has set what Ctrl+C and SIGTERM do (ask it to close): the second of them ends the program,
 * however long its window hasn't listened. On Windows there is nothing to do */
void OS_SecondSignalEnds(void);
/* on: a signal that would end this program (SIGTERM, SIGINT, SIGHUP: a logout sends one to all there are) waits until it is said
 * that it may come again, and then does what it does. For one that writes files, and would leave half of them */
void OS_EndWaits(b32 on); /* may be said within another: it holds until the last is over */
b32 OS_EndAsked(void);    /* such a signal came, and waits */

/* who started this program, by its number, and whether a program of such a number runs. 0: not known */
u32 OS_ParentPid(void);
b32 OS_PidRuns(u32 pid);
/* was the program of that number started with that word among its arguments? 1, or 0; -1: that can't be told, or its file isn't
 * in a place called `name`. Nothing else of them is looked at (they may hold a secret) */
i32 OS_StartedWith(u32 pid, String8 name, String8 word);
/* the user's programs of that name whose first argument is `verb` (empty: whatever it is): who started each, and the folder it was
 * started for (the argument after a verb, or else where it runs). False: that can't be told here */
typedef struct {
    u32 pid, parent;
    u64 seconds; /* it has run so long */
    String8 folder;
} OS_Program;
b32 OS_RunningAs(Arena *arena, String8 name, String8 verb, OS_Program **out, u32 *count);

/* become it; returns only if it could not be started */
void OS_Exec(String8 *argv, u32 argc);

b32 OS_MakeDirs(String8 path); /* mkdir -p */
b32 OS_Remove(String8 path);   /* a file or an empty directory */
b32 OS_Rename(String8 from, String8 to);
String8 OS_ExePath(Arena *arena); /* this program */
b32 OS_IsAbsolute(String8 path);  /* /x, and on Windows C:/x too */
/* the program a command name means, as running it would find it in PATH; empty if none */
String8 OS_FindProgram(Arena *arena, String8 name);
/* a shared library (a grammar): open it, find a symbol in it; 0 if not */
void *OS_LibOpen(String8 path);
void *OS_LibSymbol(void *lib, char const *name);
char const *OS_LibError(void);    /* why the last open failed */
String8 OS_Env(char const *name); /* empty if unset (HOME on Windows: the user's folder) */
/* Where this user's programs keep things, by what they are; empty if the
 * system does not say. Cache: what can be made again (deleting it costs
 * time, nothing else). State: what the program remembers between runs.
 *   Linux and the like   $XDG_CACHE_HOME or ~/.cache; $XDG_STATE_HOME or ~/.local/state
 *   macOS                ~/Library/Caches; ~/Library/Application Support
 *   Windows              %LOCALAPPDATA%, both; Config: %APPDATA%
 * The XDG variables win everywhere when set. */
typedef enum {
    OS_Dir_Cache,
    OS_Dir_State,
    OS_Dir_Config
} OS_DirKind; /* Config: what the user chose (~/.config) */
String8 OS_UserDir(Arena *arena, OS_DirKind kind);

/* Being told when files change, instead of looking. A watch is given the
 * directories to watch (each by itself, not what is below it); OS_WatchPoll
 * says whether anything in them changed since it was last asked. Names
 * starting with a dot are not changes (an editor's swap file), except in a
 * directory named .git, where only `index` and `HEAD` are. */
typedef struct OS_Watch OS_Watch;
OS_Watch *OS_WatchMake(void);                             /* 0: this system cannot watch */
void OS_WatchDirs(OS_Watch *w, String8 *dirs, u32 count); /* these, from now on (absolute paths) */
i32 OS_WatchPoll(OS_Watch *w);                            /* 1 changed, 0 not, -1 cannot tell (look) */
void OS_WatchFree(OS_Watch *w);                           /* done with it (0: nothing) */
/* the user said where (a setting): that directory from now on; empty: the system's again */
void OS_SetUserDir(OS_DirKind kind, String8 path);
void OS_SetEnv(char const *name, String8 value);
void OS_SleepMs(u32 ms);
u64 OS_NowMs(void);    /* a clock that only goes forward */
u64 OS_UnixTime(void); /* seconds since 1970: the calendar's, not a stopwatch's */

String8 OS_RealPath(Arena *arena, String8 path); /* empty if it does not exist */

#endif /* OS_H */
