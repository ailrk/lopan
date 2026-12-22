/* The operating system on Linux, macOS and the other Unix-likes. Watching
 * files: inotify on Linux, FSEvents on macOS, nothing elsewhere (a refresh
 * then looks at every file). */
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE

#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <limits.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#if __has_include(<sys/inotify.h>)
#include <sys/inotify.h>
#define HAVE_INOTIFY 1
#endif
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <stdarg.h>
#include <stdio.h>   /* vsnprintf, rename */
#include <dlfcn.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>     /* _NSGetExecutablePath */
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#define HAVE_FSEVENTS 1
#endif
#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0
#endif
#include <stdatomic.h>

/* after the system's headers: base_types.h has short names of its own (internal, Min) */
#include "os.h"

/* the OS wants NUL-terminated paths; build them on scratch */
#define WithCPath(var, path, body) do {                         \
        ArenaTemp scratch_ = ScratchGet(0, 0);                  \
        char *var = Str8CStr(scratch_.arena, (path));           \
        body;                                                   \
        ScratchRelease(scratch_);                               \
    } while (0)

void OS_WriteAll(i32 fd, String8 s) {
    usize written = 0;
    while (written < s.size) {
        isize n = write(fd, s.str + written, s.size - written);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        written += (usize)n;
    }
}

void OS_Die(String8 msg) {
    OS_WriteAll(OS_STDERR, Str8Lit("fatal: "));
    OS_WriteAll(OS_STDERR, msg);
    OS_WriteAll(OS_STDERR, Str8Lit("\n"));
    _exit(128);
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

OS_Stat OS_StatPath(String8 path) {
    OS_Stat result = {0};
    struct stat st;
    int rc;
    WithCPath(p, path, rc = lstat(p, &st));
    if (rc != 0) return result;
    if      (S_ISREG(st.st_mode)) result.kind = OS_Kind_File;
    else if (S_ISDIR(st.st_mode)) result.kind = OS_Kind_Dir;
    else                          result.kind = OS_Kind_Other;
    result.size = (u64)st.st_size;
#if defined(__APPLE__)
    result.mtime = (u64)st.st_mtimespec.tv_sec * 1000000000ull + (u64)st.st_mtimespec.tv_nsec;
#else
    result.mtime = (u64)st.st_mtim.tv_sec * 1000000000ull + (u64)st.st_mtim.tv_nsec;
#endif
    return result;
}

String8 OS_FileRead(Arena *arena, String8 path) {
    String8 result = Str8(0, 0);
    i32 fd;
    WithCPath(p, path, fd = open(p, O_RDONLY | O_CLOEXEC));
    if (fd < 0) return result;
    struct stat st;
    if (fstat(fd, &st) == 0) {
        usize size = (usize)st.st_size;
        u8   *buf  = (u8*)ArenaPushAligned(arena, size + 1, 1);
        usize got  = 0;
        while (got < size) {
            isize n = read(fd, buf + got, size - got);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            got += (usize)n;
        }
        buf[got] = 0;
        result = Str8(buf, got);
    }
    close(fd);
    return result;
}

/* the arena must not be pushed by anyone else meanwhile: the result grows in place */
String8 OS_ReadAll(Arena *arena, i32 fd) {
    u8   *base = (u8*)ArenaPushAligned(arena, 0, 1);
    usize got  = 0;
    for (;;) {
        u8 *buf = (u8*)ArenaPushAligned(arena, 65536, 1);
        isize n = read(fd, buf, 65536);
        if (n < 0 && errno == EINTR) { ArenaPopTo(arena, ArenaPos(arena) - 65536); continue; }
        if (n <= 0) { ArenaPopTo(arena, ArenaPos(arena) - 65536); break; }
        ArenaPopTo(arena, ArenaPos(arena) - (65536 - (usize)n));
        got += (usize)n;
    }
    *(u8*)ArenaPushAligned(arena, 1, 1) = 0;
    return Str8(base, got);
}

b32 OS_FileAppend(String8 path, String8 data) {
    ArenaTemp scratch = ScratchGet(0, 0);
    b32 ok = b_false;
    i32 fd = open(Str8CStr(scratch.arena, path), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd >= 0) {
        usize done = 0;
        ok = b_true;
        while (done < data.size) {
            isize n = write(fd, data.str + done, data.size - done);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { ok = b_false; break; }
            done += (usize)n;
        }
        close(fd);
    }
    ScratchRelease(scratch);
    return ok;
}

b32 OS_FileWrite(String8 path, String8 data) {
    ArenaTemp scratch = ScratchGet(0, 0);
    char *tmp = Str8CStr(scratch.arena, Str8F(scratch.arena, "%.*s.tmp%d", Str8Expand(path), (int)getpid()));
    char *dst = Str8CStr(scratch.arena, path);
    b32 ok = b_false;
    i32 fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        usize done = 0;
        ok = b_true;
        while (done < data.size) {
            isize n = write(fd, data.str + done, data.size - done);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { ok = b_false; break; }
            done += (usize)n;
        }
        close(fd);
        ok = ok && rename(tmp, dst) == 0;
        if (!ok) unlink(tmp);
    }
    ScratchRelease(scratch);
    return ok;
}

OS_DirEntries OS_DirListKinds(Arena *arena, String8 dir) {
    OS_DirEntries result = {0};
    DIR *d;
    WithCPath(p, dir, d = opendir(p));
    if (!d) return result;
    u32 cap = 64;
    result.names = PushArrayNoZero(arena, String8, cap);
    result.kinds = PushArrayNoZero(arena, u8, cap);
    struct dirent *e;
    while ((e = readdir(d)) != 0) {
        String8 name = Str8C(e->d_name);
        if (Str8Match(name, Str8Lit(".")) || Str8Match(name, Str8Lit(".."))) continue;
        if (result.count == cap) {
            String8 *nn = PushArrayNoZero(arena, String8, cap * 2);
            u8 *nk = PushArrayNoZero(arena, u8, cap * 2);
            MemCopy(nn, result.names, sizeof(String8) * cap);
            MemCopy(nk, result.kinds, cap);
            result.names = nn; result.kinds = nk; cap *= 2;
        }
        u8 k = e->d_type == DT_REG ? OS_Kind_File : e->d_type == DT_DIR ? OS_Kind_Dir
             : e->d_type == DT_UNKNOWN ? OS_Kind_None : OS_Kind_Other;
        result.names[result.count] = Str8Copy(arena, name);
        result.kinds[result.count++] = k;
    }
    closedir(d);
    return result;
}

internal u64 dir_usage(char *path, usize len, usize cap, u32 depth) {
    struct stat st;
    if (lstat(path, &st) != 0) return 0;
    u64 total = (u64)st.st_blocks * 512;
    if (!S_ISDIR(st.st_mode) || depth > 64) return total;
    DIR *d = opendir(path);
    if (!d) return total;
    struct dirent *e;
    while ((e = readdir(d)) != 0) {
        if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2]))) continue;
        usize n = Str8C(e->d_name).size;
        if (len + 1 + n + 1 > cap) continue;
        path[len] = '/'; MemCopy(path + len + 1, e->d_name, n + 1);
        total += dir_usage(path, len + 1 + n, cap, depth + 1);
        path[len] = 0;
    }
    closedir(d);
    return total;
}

u64 OS_DirUsage(String8 dir) {
    char path[PATH_MAX];
    if (!dir.size || dir.size >= sizeof(path)) return 0;
    MemCopy(path, dir.str, dir.size); path[dir.size] = 0;
    return dir_usage(path, dir.size, sizeof(path), 0);
}

void *OS_MemReserve(usize size) {
    void *mem = mmap(0, size, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (mem == MAP_FAILED) OS_Die(Str8Lit("mmap reserve failed"));
    return mem;
}

void OS_MemCommit(void *ptr, usize size) { (void)ptr; (void)size; }     /* a touched page is backed */

void OS_MemRelease(void *ptr, usize size) { munmap(ptr, size); }

#if defined(__APPLE__)
void OS_MemDecommit(void *ptr, usize size) { if (size) madvise(ptr, size, MADV_FREE); }      /* MADV_DONTNEED keeps the pages there */
#else
void OS_MemDecommit(void *ptr, usize size) { if (size) madvise(ptr, size, MADV_DONTNEED); }
#endif

String8 OS_RunCapture(Arena *arena, String8 *argv, u32 argc, i32 *exit_code) {
    String8 result = Str8(0, 0);
    *exit_code = 127;
    int out[2];
    if (pipe(out) != 0) return result;
    ArenaTemp scratch = ScratchGet(&arena, 1);
    char **v = PushArray(scratch.arena, char*, argc + 1);
    for (u32 i = 0; i < argc; i++) v[i] = Str8CStr(scratch.arena, argv[i]);
    pid_t pid = fork();
    if (pid == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 2); }
        dup2(out[1], 1);
        close(out[0]); close(out[1]);
        execvp(v[0], v);
        _exit(127);
    }
    ScratchRelease(scratch);
    close(out[1]);
    if (pid < 0) { close(out[0]); return result; }
    result = OS_ReadAll(arena, out[0]);
    close(out[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    *exit_code = WIFEXITED(st) ? WEXITSTATUS(st) : 128;
    return result;
}

String8 OS_GetCwd(Arena *arena) {
    char buf[4096];
    if (!getcwd(buf, sizeof(buf))) OS_Die(Str8Lit("getcwd failed"));
    return Str8Copy(arena, Str8C(buf));
}

String8 OS_RealPath(Arena *arena, String8 path) {
    char buf[PATH_MAX];
    char *r;
    WithCPath(p, path, r = realpath(p, buf));
    return r ? Str8Copy(arena, Str8C(buf)) : Str8(0, 0);
}

String8 OS_Run(Arena *arena, String8 *argv, u32 argc, String8 cwd, String8 input, b32 quiet, i32 *exit_code) {
    String8 result = Str8(0, 0);
    *exit_code = 127;
    int out[2], in[2];
    if (pipe(out) != 0) return result;
    if (pipe(in) != 0) { close(out[0]); close(out[1]); return result; }
    ArenaTemp scratch = ScratchGet(&arena, 1);
    char **v = PushArray(scratch.arena, char*, argc + 1);
    for (u32 i = 0; i < argc; i++) v[i] = Str8CStr(scratch.arena, argv[i]);
    char *dir = cwd.size ? Str8CStr(scratch.arena, cwd) : 0;
    signal(SIGPIPE, SIG_IGN);
    pid_t pid = fork();
    if (pid == 0) {
        if (dir && chdir(dir) != 0) _exit(127);
        dup2(in[0], 0);
        dup2(out[1], 1);
        if (quiet) { int nul = open("/dev/null", O_RDWR); if (nul >= 0) dup2(nul, 2); }
        close(in[0]); close(in[1]); close(out[0]); close(out[1]);
        execvp(v[0], v);
        _exit(127);
    }
    ScratchRelease(scratch);
    close(out[1]); close(in[0]);
    if (pid < 0) { close(out[0]); close(in[1]); return result; }

    /* feed its stdin and drain its stdout together, so neither pipe fills */
    fcntl(in[1], F_SETFL, fcntl(in[1], F_GETFL) | O_NONBLOCK);
    u8   *base = (u8*)ArenaPushAligned(arena, 0, 1);
    usize got = 0, sent = 0;
    int   wfd = in[1];
    if (!input.size) { close(wfd); wfd = -1; }
    for (;;) {
        struct pollfd fds[2] = { { out[0], POLLIN, 0 }, { wfd, POLLOUT, 0 } };
        if (poll(fds, wfd >= 0 ? 2 : 1, -1) < 0) { if (errno == EINTR) continue; break; }
        if (wfd >= 0 && (fds[1].revents & (POLLOUT | POLLERR | POLLHUP))) {
            isize n = write(wfd, input.str + sent, input.size - sent);
            if (n > 0) sent += (usize)n;
            if ((n < 0 && errno != EAGAIN && errno != EINTR) || sent == input.size) { close(wfd); wfd = -1; }
        }
        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            u8 *buf = (u8*)ArenaPushAligned(arena, 65536, 1);
            isize n = read(out[0], buf, 65536);
            if (n < 0 && errno == EINTR) { ArenaPopTo(arena, ArenaPos(arena) - 65536); continue; }
            if (n <= 0) { ArenaPopTo(arena, ArenaPos(arena) - 65536); break; }
            ArenaPopTo(arena, ArenaPos(arena) - (65536 - (usize)n));
            got += (usize)n;
        }
    }
    if (wfd >= 0) close(wfd);
    close(out[0]);
    *(u8*)ArenaPushAligned(arena, 1, 1) = 0;
    result = Str8(base, got);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    *exit_code = WIFEXITED(st) ? WEXITSTATUS(st) : 128;
    return result;
}

b32 OS_Spawn(String8 *argv, u32 argc, String8 cwd) {
    ArenaTemp scratch = ScratchGet(0, 0);
    char **v = PushArray(scratch.arena, char*, argc + 1);
    for (u32 i = 0; i < argc; i++) v[i] = Str8CStr(scratch.arena, argv[i]);
    char *dir = cwd.size ? Str8CStr(scratch.arena, cwd) : 0;
    pid_t pid = fork();
    if (pid == 0) {
        /* twice, so the child is nobody's to wait for */
        if (fork() != 0) _exit(0);
        if (dir && chdir(dir) != 0) _exit(127);
        setsid();
        execvp(v[0], v);
        _exit(127);
    }
    ScratchRelease(scratch);
    if (pid < 0) return b_false;
    int st;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return b_true;
}

b32 OS_MakeDirs(String8 path) {
    ArenaTemp scratch = ScratchGet(0, 0);
    char *p = Str8CStr(scratch.arena, path);
    b32 ok = b_true;
    for (char *c = p + 1; ; c++) {
        if (*c == '/' || *c == 0) {
            char keep = *c;
            *c = 0;
            if (mkdir(p, 0755) != 0 && errno != EEXIST) ok = b_false;
            *c = keep;
            if (!keep) break;
        }
    }
    ScratchRelease(scratch);
    return ok;
}

b32 OS_Remove(String8 path) {
    int rc;
    WithCPath(p, path, rc = remove(p));
    return rc == 0;
}

b32 OS_Rename(String8 from, String8 to) {
    ArenaTemp scratch = ScratchGet(0, 0);
    int rc = rename(Str8CStr(scratch.arena, from), Str8CStr(scratch.arena, to));
    ScratchRelease(scratch);
    return rc == 0;
}

String8 OS_ExePath(Arena *arena) {
#if defined(__APPLE__)
    char buf[PATH_MAX];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) != 0) return Str8(0, 0);
    return OS_RealPath(arena, Str8C(buf));
#else
    return OS_RealPath(arena, Str8Lit("/proc/self/exe"));
#endif
}

b32 OS_IsAbsolute(String8 path) { return path.size && path.str[0] == '/'; }

String8 OS_FindProgram(Arena *arena, String8 name) {
    if (!name.size) return Str8(0, 0);
    if (Str8FindByte(name, '/') != STR8_NOT_FOUND) {
        ArenaTemp t = ScratchGet(&arena, 1);
        int ok = access(Str8CStr(t.arena, name), X_OK) == 0;
        ScratchRelease(t);
        return ok ? Str8Copy(arena, name) : Str8(0, 0);
    }
    String8 path = OS_Env("PATH");
    while (path.size) {
        String8 dir = Str8Eat(&path, ':');
        if (!dir.size) dir = Str8Lit(".");
        ArenaTemp t = ScratchGet(&arena, 1);
        String8 full = Str8PathJoin(t.arena, dir, name);
        struct stat st;
        char *c = Str8CStr(t.arena, full);
        if (stat(c, &st) == 0 && S_ISREG(st.st_mode) && access(c, X_OK) == 0) {
            String8 r = Str8Copy(arena, full);
            ScratchRelease(t);
            return r;
        }
        ScratchRelease(t);
    }
    return Str8(0, 0);
}

void *OS_LibOpen(String8 path) {
    void *lib = 0;
    /* not there: say so without asking the loader (in a browser it would go
     * looking for the file on the server) */
    WithCPath(p, path, lib = access(p, F_OK) == 0 ? dlopen(p, RTLD_NOW) : 0);
    return lib;
}
void *OS_LibSymbol(void *lib, char const *name) { return lib ? dlsym(lib, name) : 0; }
char const *OS_LibError(void) { char const *e = dlerror(); return e ? e : "not found"; }

String8 OS_Env(char const *name) {
    char *v = getenv(name);
    return v ? Str8C(v) : Str8(0, 0);
}

internal u8    g_user_dir[3][1024];
internal usize g_user_dir_len[3];

void OS_SetUserDir(OS_DirKind kind, String8 path) {
    if ((u32)kind > 2 || path.size >= sizeof(g_user_dir[0])) return;
    /* ~ is the home directory, as it would be in a shell */
    usize n = 0;
    if (path.size && path.str[0] == '~' && (path.size == 1 || path.str[1] == '/')) {
        String8 home = OS_Env("HOME");
        if (home.size + path.size < sizeof(g_user_dir[0])) { MemCopy(g_user_dir[kind], home.str, home.size); n = home.size; path = Str8Skip(path, 1); }
    }
    MemCopy(g_user_dir[kind] + n, path.str, path.size);
    g_user_dir_len[kind] = n + path.size;
}

String8 OS_UserDir(Arena *arena, OS_DirKind kind) {
    if ((u32)kind <= 2 && g_user_dir_len[kind] && g_user_dir[kind][0] == '/') return Str8Copy(arena, Str8(g_user_dir[kind], g_user_dir_len[kind]));
    String8 set = OS_Env(kind == OS_Dir_Cache ? "XDG_CACHE_HOME" : kind == OS_Dir_State ? "XDG_STATE_HOME" : "XDG_CONFIG_HOME");
    if (set.size && set.str[0] == '/') return Str8Copy(arena, set);
    String8 home = OS_Env("HOME");
    if (!home.size) return Str8(0, 0);
#if defined(__APPLE__)
    return Str8PathJoin(arena, home, kind == OS_Dir_Cache ? Str8Lit("Library/Caches") : Str8Lit("Library/Application Support"));
#else
    return Str8PathJoin(arena, home, kind == OS_Dir_Cache ? Str8Lit(".cache") : kind == OS_Dir_State ? Str8Lit(".local/state") : Str8Lit(".config"));
#endif
}

void OS_SetEnv(char const *name, String8 value) {
    WithCPath(p, value, setenv(name, p, 1));
}

u64 OS_UnixTime(void) { return (u64)time(0); }

u64 OS_NowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000 + (u64)ts.tv_nsec / 1000000;
}

void OS_SleepMs(u32 ms) {
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000 };
    nanosleep(&ts, 0);
}

void OS_Exec(String8 *argv, u32 argc) {
    ArenaTemp scratch = ScratchGet(0, 0);
    char **v = PushArray(scratch.arena, char*, argc + 1);
    for (u32 i = 0; i < argc; i++) v[i] = Str8CStr(scratch.arena, argv[i]);
    execvp(v[0], v);
    ScratchRelease(scratch);
}

u32 OS_CpuCount(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n < 1 ? 1 : (u32)n;
}

u32 OS_RunMany(String8 *argv, u32 argc, String8 cwd, b32 quiet, u32 n, String8 *inputs, String8 *outputs, Arena **arenas, i32 *codes) {
    ArenaTemp scratch = ScratchGet(0, 0);
    char **v = PushArray(scratch.arena, char*, argc + 1);
    for (u32 i = 0; i < argc; i++) v[i] = Str8CStr(scratch.arena, argv[i]);
    char *dir = cwd.size ? Str8CStr(scratch.arena, cwd) : 0;
    pid_t *pids = PushArray(scratch.arena, pid_t, n);
    int   *rfd  = PushArray(scratch.arena, int, n), *wfd = PushArray(scratch.arena, int, n);
    usize *sent = PushArray(scratch.arena, usize, n), *got = PushArray(scratch.arena, usize, n);
    struct pollfd *fds = PushArray(scratch.arena, struct pollfd, n * 2);
    signal(SIGPIPE, SIG_IGN);
    for (u32 i = 0; i < n; i++) {
        arenas[i] = ArenaAlloc(GB(4));
        outputs[i] = Str8(arenas[i]->base, 0);
        rfd[i] = wfd[i] = -1;
        int out[2], in[2];
        if (pipe(out) != 0) continue;
        if (pipe(in) != 0) { close(out[0]); close(out[1]); continue; }
        pids[i] = fork();
        if (pids[i] == 0) {
            if (dir && chdir(dir) != 0) _exit(127);
            dup2(in[0], 0);
            dup2(out[1], 1);
            if (quiet) { int nul = open("/dev/null", O_RDWR); if (nul >= 0) dup2(nul, 2); }
            /* not the pipes of the runs started before this one */
            for (int fd = 3; fd < 1024; fd++) close(fd);
            execvp(v[0], v);
            _exit(127);
        }
        close(out[1]); close(in[0]);
        if (pids[i] < 0) { close(out[0]); close(in[1]); continue; }
        rfd[i] = out[0]; wfd[i] = in[1];
        fcntl(wfd[i], F_SETFL, fcntl(wfd[i], F_GETFL) | O_NONBLOCK);
        if (!inputs[i].size) { close(wfd[i]); wfd[i] = -1; }
    }
    for (;;) {
        u32 nf = 0;
        for (u32 i = 0; i < n; i++) {
            if (rfd[i] >= 0) { fds[nf].fd = rfd[i]; fds[nf].events = POLLIN; fds[nf++].revents = 0; }
            if (wfd[i] >= 0) { fds[nf].fd = wfd[i]; fds[nf].events = POLLOUT; fds[nf++].revents = 0; }
        }
        if (!nf) break;
        if (poll(fds, nf, -1) < 0) { if (errno == EINTR) continue; break; }
        for (u32 k = 0; k < nf; k++) {
            if (!fds[k].revents) continue;
            for (u32 i = 0; i < n; i++) {
                if (fds[k].fd == wfd[i] && wfd[i] >= 0) {
                    isize w = write(wfd[i], inputs[i].str + sent[i], inputs[i].size - sent[i]);
                    if (w > 0) sent[i] += (usize)w;
                    if ((w < 0 && errno != EAGAIN && errno != EINTR) || sent[i] == inputs[i].size) { close(wfd[i]); wfd[i] = -1; }
                } else if (fds[k].fd == rfd[i] && rfd[i] >= 0) {
                    u8 *buf = (u8*)ArenaPushAligned(arenas[i], 65536, 1);
                    isize r = read(rfd[i], buf, 65536);
                    if (r < 0 && errno == EINTR) { ArenaPopTo(arenas[i], ArenaPos(arenas[i]) - 65536); continue; }
                    if (r <= 0) { ArenaPopTo(arenas[i], ArenaPos(arenas[i]) - 65536); close(rfd[i]); rfd[i] = -1; continue; }
                    ArenaPopTo(arenas[i], ArenaPos(arenas[i]) - (65536 - (usize)r));
                    got[i] += (usize)r;
                }
            }
        }
    }
    u32 ok = 0;
    for (u32 i = 0; i < n; i++) {
        if (wfd[i] >= 0) close(wfd[i]);
        outputs[i] = Str8(arenas[i]->base, got[i]);
        codes[i] = 127;
        if (pids[i] <= 0) continue;
        int st = 0;
        while (waitpid(pids[i], &st, 0) < 0 && errno == EINTR) {}
        codes[i] = WIFEXITED(st) ? WEXITSTATUS(st) : 128;
        if (codes[i] == 0) ok++;
    }
    ScratchRelease(scratch);
    return ok;
}

OS_Proc OS_ProcStart(String8 *argv, u32 argc, String8 cwd, b32 quiet) {
    OS_Proc proc = {0};
    int out[2], in[2];
    if (pipe(out) != 0) return proc;
    if (pipe(in) != 0) { close(out[0]); close(out[1]); return proc; }
    ArenaTemp scratch = ScratchGet(0, 0);
    char **v = PushArray(scratch.arena, char*, argc + 1);
    for (u32 i = 0; i < argc; i++) v[i] = Str8CStr(scratch.arena, argv[i]);
    char *dir = cwd.size ? Str8CStr(scratch.arena, cwd) : 0;
    signal(SIGPIPE, SIG_IGN);
    pid_t pid = fork();
    if (pid == 0) {
        if (dir && chdir(dir) != 0) _exit(127);
        dup2(in[0], 0);
        dup2(out[1], 1);
        if (quiet) { int nul = open("/dev/null", O_RDWR); if (nul >= 0) dup2(nul, 2); }
        for (int fd = 3; fd < 1024; fd++) close(fd);
        execvp(v[0], v);
        _exit(127);
    }
    ScratchRelease(scratch);
    close(out[1]); close(in[0]);
    if (pid < 0) { close(out[0]); close(in[1]); return proc; }
    fcntl(out[0], F_SETFD, FD_CLOEXEC);
    fcntl(in[1], F_SETFD, FD_CLOEXEC);
    proc.pid = (i32)pid; proc.in = in[1]; proc.out = out[0];
    return proc;
}

b32 OS_ProcAsk(OS_Proc *proc, Arena *arena, String8 input, String8 end, String8 *answer) {
    *answer = Str8(0, 0);
    if (!proc->pid) return b_false;
    usize sent = 0;
    while (sent < input.size) {
        isize n = write(proc->in, input.str + sent, input.size - sent);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return b_false;
        sent += (usize)n;
    }
    u8   *base = (u8*)ArenaPushAligned(arena, 0, 1);
    usize got = 0;
    for (;;) {
        u8 *buf = (u8*)ArenaPushAligned(arena, 65536, 1);
        isize n = read(proc->out, buf, 65536);
        if (n < 0 && errno == EINTR) { ArenaPopTo(arena, ArenaPos(arena) - 65536); continue; }
        if (n <= 0) { ArenaPopTo(arena, ArenaPos(arena) - 65536); return b_false; }
        ArenaPopTo(arena, ArenaPos(arena) - (65536 - (usize)n));
        got += (usize)n;
        /* the last line is `end` alone */
        if (got >= end.size + 1 && base[got-1] == '\n'
            && __builtin_memcmp(base + got - 1 - end.size, end.str, end.size) == 0
            && (got == end.size + 1 || base[got - 2 - end.size] == '\n')) {
            *answer = Str8(base, got - 1 - end.size);
            return b_true;
        }
    }
}

void OS_ProcStop(OS_Proc *proc) {
    if (!proc->pid) return;
    close(proc->in); close(proc->out);
    int st;
    while (waitpid(proc->pid, &st, 0) < 0 && errno == EINTR) {}
    proc->pid = 0;
}

/* ---- watching: inotify ---- */

#ifdef HAVE_INOTIFY

struct OS_Watch {
    i32  fd;
    b32  blind;                 /* a directory could not be watched (too many): only looking tells */
    i32  wds[8192];
    u8   git[8192];             /* the directory is a .git one */
    u32  count;
};

OS_Watch *OS_WatchMake(void) {
    i32 fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0) return 0;
    OS_Watch *w = (OS_Watch*)OS_MemReserve(sizeof(OS_Watch));     /* zeroed; lives as long as the program, as arenas do */
    w->fd = fd;
    return w;
}

void OS_WatchFree(OS_Watch *w) {
    if (!w) return;
    close(w->fd);               /* its watches go with it */
    OS_MemRelease(w, sizeof(OS_Watch));
}

void OS_WatchDirs(OS_Watch *w, String8 *dirs, u32 count) {
    if (!w) return;
    for (u32 i = 0; i < w->count; i++) inotify_rm_watch(w->fd, w->wds[i]);
    w->count = 0; w->blind = b_false;
    char path[PATH_MAX];
    for (u32 i = 0; i < count; i++) {
        if (w->count == ArrayCount(w->wds) || dirs[i].size >= sizeof(path)) { w->blind = b_true; break; }
        MemCopy(path, dirs[i].str, dirs[i].size); path[dirs[i].size] = 0;
        String8 base = dirs[i];
        for (usize k = base.size; k-- > 0;) if (base.str[k] == '/') { base = Str8Skip(base, k + 1); break; }
        i32 wd = inotify_add_watch(w->fd, path, IN_CREATE | IN_DELETE | IN_CLOSE_WRITE | IN_MODIFY | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF | IN_ONLYDIR);
        if (wd < 0) { if (errno == ENOSPC || errno == ENOMEM) w->blind = b_true; continue; }      /* gone: no matter */
        w->wds[w->count] = wd;
        w->git[w->count++] = Str8Match(base, Str8Lit(".git"));
    }
    /* what came before the new set is not news */
    char buf[4096];
    while (read(w->fd, buf, sizeof(buf)) > 0) {}
}

i32 OS_WatchPoll(OS_Watch *w) {
    if (!w) return -1;
    b32 changed = b_false;
    char buf[16384] __attribute__((aligned(__alignof__(struct inotify_event))));
    for (;;) {
        isize n = read(w->fd, buf, sizeof(buf));
        if (n <= 0) break;
        for (char *at = buf; at < buf + n;) {
            struct inotify_event *ev = (struct inotify_event*)at;
            at += sizeof(*ev) + ev->len;
            if (ev->mask & IN_Q_OVERFLOW) { changed = b_true; continue; }
            if (ev->mask & IN_IGNORED) continue;
            b32 git = b_false;
            for (u32 i = 0; i < w->count; i++) if (w->wds[i] == ev->wd) { git = w->git[i]; break; }
            String8 name = ev->len ? Str8C(ev->name) : Str8(0, 0);
            if (git) { if (Str8Match(name, Str8Lit("index")) || Str8Match(name, Str8Lit("HEAD"))) changed = b_true; continue; }
            if (name.size && name.str[0] == '.') continue;
            /* vim checks it can write a directory by making "4913" */
            if (Str8Match(name, Str8Lit("4913"))) continue;
            changed = b_true;
        }
    }
    if (w->blind) return -1;
    return changed ? 1 : 0;
}

#elif defined(HAVE_FSEVENTS)

/* FSEvents watches a directory and everything below it, so the stream is
 * given the outermost of the directories, and a change counts when the
 * directory it happened in is one of them (not dist/, not node_modules/). */
struct OS_Watch {
    FSEventStreamRef stream;
    dispatch_queue_t queue;
    _Atomic int      changed;
    Arena           *arena;         /* the directories, sorted */
    String8         *dirs;
    u32              count;
};

internal int cmp_dir(void const *a, void const *b) { return Str8Cmp(*(String8 const*)a, *(String8 const*)b); }

internal b32 watch_has(OS_Watch *w, String8 dir) {
    u32 lo = 0, hi = w->count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        int c = Str8Cmp(w->dirs[mid], dir);
        if (c == 0) return b_true;
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return b_false;
}

internal void watch_event(ConstFSEventStreamRef stream, void *info, size_t n, void *paths, FSEventStreamEventFlags const *flags, FSEventStreamEventId const *ids) {
    (void)stream; (void)ids;
    OS_Watch *w = (OS_Watch*)info;
    char **list = (char**)paths;
    for (size_t i = 0; i < n; i++) {
        if (flags[i] & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagRootChanged)) { w->changed = 1; continue; }
        String8 path = Str8C(list[i]);
        while (path.size > 1 && path.str[path.size - 1] == '/') path.size--;
        String8 dir = Str8PathDir(path), name = Str8Skip(path, dir.size + (dir.size ? 1 : 0));
        if (!watch_has(w, dir)) continue;
        String8 base = Str8Skip(dir, Str8Match(dir, Str8Lit("/")) ? 1 : 0);
        for (usize k = base.size; k-- > 0;) if (base.str[k] == '/') { base = Str8Skip(base, k + 1); break; }
        if (Str8Match(base, Str8Lit(".git"))) { if (Str8Match(name, Str8Lit("index")) || Str8Match(name, Str8Lit("HEAD"))) w->changed = 1; continue; }
        if (name.size && name.str[0] == '.') continue;
        if (Str8Match(name, Str8Lit("4913"))) continue;
        w->changed = 1;
    }
}

internal void watch_drain(void *unused) { (void)unused; }

internal void watch_stop(OS_Watch *w) {
    if (!w->stream) return;
    FSEventStreamStop(w->stream);
    FSEventStreamInvalidate(w->stream);
    dispatch_sync_f(w->queue, 0, watch_drain);         /* no callback is still running */
    FSEventStreamRelease(w->stream);
    w->stream = 0;
}

OS_Watch *OS_WatchMake(void) {
    OS_Watch *w = (OS_Watch*)OS_MemReserve(sizeof(OS_Watch));
    w->queue = dispatch_queue_create("lopan.watch", DISPATCH_QUEUE_SERIAL);
    return w;
}

void OS_WatchFree(OS_Watch *w) {
    if (!w) return;
    watch_stop(w);
    dispatch_release(w->queue);
    if (w->arena) ArenaRelease(w->arena);
    OS_MemRelease(w, sizeof(OS_Watch));
}

void OS_WatchDirs(OS_Watch *w, String8 *dirs, u32 count) {
    if (!w) return;
    watch_stop(w);
    if (w->arena) ArenaRelease(w->arena);
    w->arena = ArenaAlloc(MB(256));
    w->dirs = PushArray(w->arena, String8, count + 1);
    w->count = 0;
    for (u32 i = 0; i < count; i++) {
        String8 d = dirs[i];
        while (d.size > 1 && d.str[d.size - 1] == '/') d.size--;
        w->dirs[w->count++] = Str8Copy(w->arena, d);
    }
    qsort(w->dirs, w->count, sizeof(String8), cmp_dir);
    /* the outermost: those not inside another (sorted, a parent comes before its children) */
    CFMutableArrayRef roots = CFArrayCreateMutable(0, 0, &kCFTypeArrayCallBacks);
    String8 last = {0};
    for (u32 i = 0; i < w->count; i++) {
        String8 d = w->dirs[i];
        if (last.size && Str8HasPrefix(d, last) && (d.size == last.size || d.str[last.size] == '/')) continue;
        last = d;
        ArenaTemp t = ScratchGet(0, 0);
        CFStringRef s = CFStringCreateWithCString(0, Str8CStr(t.arena, d), kCFStringEncodingUTF8);
        ScratchRelease(t);
        if (s) { CFArrayAppendValue(roots, s); CFRelease(s); }
    }
    w->changed = 0;
    if (CFArrayGetCount(roots)) {
        FSEventStreamContext ctx = { 0, w, 0, 0, 0 };
        w->stream = FSEventStreamCreate(0, watch_event, &ctx, roots, kFSEventStreamEventIdSinceNow, 0.05,
                                        kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagNoDefer);
        if (w->stream) {
            FSEventStreamSetDispatchQueue(w->stream, w->queue);
            if (!FSEventStreamStart(w->stream)) { FSEventStreamInvalidate(w->stream); FSEventStreamRelease(w->stream); w->stream = 0; }
        }
    }
    CFRelease(roots);
}

i32 OS_WatchPoll(OS_Watch *w) {
    if (!w || !w->stream) return -1;
    return atomic_exchange(&w->changed, 0) ? 1 : 0;
}

#else   /* no inotify here: nothing can be watched, and refreshing looks every time */
struct OS_Watch { int unused; };
void      OS_WatchFree(OS_Watch *w) { (void)w; }
OS_Watch *OS_WatchMake(void) { return 0; }
void      OS_WatchDirs(OS_Watch *w, String8 *dirs, u32 count) { (void)w; (void)dirs; (void)count; }
i32       OS_WatchPoll(OS_Watch *w) { (void)w; return -1; }
#endif
