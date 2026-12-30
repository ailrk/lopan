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
#include <sys/file.h> /* flock */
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
#include <stdio.h> /* vsnprintf, rename */
#include <dlfcn.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h> /* _NSGetExecutablePath */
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
#include "../third_party/cbelt/cbelt.h"

/* the OS wants NUL-terminated paths; build them on scratch */
#define WithCPath(var, path, body)                                                                                     \
    do {                                                                                                               \
        ArenaTemp scratch_ = ScratchGet(0, 0);                                                                         \
        char *var = Str8CStr(scratch_.arena, (path));                                                                  \
        body;                                                                                                          \
        ScratchRelease(scratch_);                                                                                      \
    } while (0)

#define sys_read     read
#define sys_write    write
#define OS_IS_SEP(c) ((c) == '/')
#include "os_shared.c"

/* here and below: what the system gives and takes are bare pointers and numbers. What each function promises stands in
 * os.cbelt all the same, and what needs no exemption stands outside of it */
#define CBELT_UNSAFE "calls of the system"

void OS_WriteAll(i32 fd, String8 s) {
    usize written = 0;
    while (written < s.size) {
        isize n = write(fd, s.str + written, s.size - written);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        written += (usize)n;
    }
}

OS_Stat OS_StatPath(String8 path) {
    OS_Stat result = { 0 };
    struct stat st;
    int rc;
    WithCPath(p, path, rc = lstat(p, &st));
    if (rc != 0)
        return result;
    if (S_ISREG(st.st_mode))
        result.kind = OS_Kind_File;
    else if (S_ISDIR(st.st_mode))
        result.kind = OS_Kind_Dir;
    else
        result.kind = OS_Kind_Other;
    result.size = (u64)st.st_size;
    result.mode = (u32)(st.st_mode & (result.kind == OS_Kind_Dir ? 03777 : 0777));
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
    if (fd < 0)
        return result;
    struct stat st;
    if (fstat(fd, &st) == 0) {
        usize size = (usize)st.st_size;
        u8 *buf = (u8 *)ArenaPushAlignedNoZero(arena, size + 1, 1);
        usize got = 0;
        while (got < size) {
            isize n = read(fd, buf + got, size - got);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            got += (usize)n;
        }
        buf[got] = 0;
        result = Str8(buf, got);
    }
    close(fd);
    return result;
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
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0) {
                ok = b_false;
                break;
            }
            done += (usize)n;
        }
        close(fd);
    }
    ScratchRelease(scratch);
    return ok;
}

isize OS_LockTake(String8 path, u32 wait_ms) {
    i32 fd;
    WithCPath(p, path, fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0644));
    if (fd < 0)
        return -1;
    /* asked again and again, not waited for: whoever holds it may have been stopped */
    for (u32 waited = 0; flock(fd, LOCK_EX | LOCK_NB) != 0; waited++) {
        b32 held = errno == EWOULDBLOCK || errno == EINTR;
        if (!held || waited >= wait_ms) {
            close(fd);
            return -1;
        }
        struct timespec moment = { 0, 1000000 };
        nanosleep(&moment, 0);
    }
    return fd;
}

void OS_LockDrop(isize lock) {
    if (lock >= 0)
        close((i32)lock);
}

b32 OS_SetMode(String8 path, u32 mode) {
    int rc;
    WithCPath(p, path, rc = chmod(p, (mode_t)(mode & 03777)));
    if (rc != 0 && (mode & 03000)) /* those two may be refused: who may enter is set all the same */
        WithCPath(p, path, rc = chmod(p, (mode_t)(mode & 0777)));
    return rc == 0;
}

internal b32 file_write(String8 path, String8 data, b32 is_private) {
    ArenaTemp scratch = ScratchGet(0, 0);
    /* a link is followed: it is the file it names that is replaced, and the
     * link stays (a file kept elsewhere and linked into place) */
    struct stat link_st;
    if (lstat(Str8CStr(scratch.arena, path), &link_st) == 0 && S_ISLNK(link_st.st_mode)) {
        String8 real = OS_RealPath(scratch.arena, path);
        if (real.size)
            path = real;
    }
    char *tmp = Str8CStr(scratch.arena, Str8F(scratch.arena, "%.*s.tmp%d", Str8Expand(path), (int)getpid()));
    char *dst = Str8CStr(scratch.arena, path);

    /* the file there now: one that may not be written is not replaced
     * (the rename would do it all the same), and the new one keeps its mode */
    struct stat old_st;
    b32 had = stat(dst, &old_st) == 0;
    if (had && access(dst, W_OK) != 0) {
        ScratchRelease(scratch);
        return b_false;
    }
    mode_t mode = is_private ? 0600 : had ? (old_st.st_mode & 0777) : 0644;

    b32 ok = b_false;
    i32 fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd >= 0) {
        if (had)
            fchmod(fd, mode); /* whatever the umask says */
        usize done = 0;
        ok = b_true;
        while (done < data.size) {
            isize n = write(fd, data.str + done, data.size - done);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0) {
                ok = b_false;
                break;
            }
            done += (usize)n;
        }
        close(fd);
        ok = ok && rename(tmp, dst) == 0;
        if (!ok)
            unlink(tmp);
    }
    ScratchRelease(scratch);
    return ok;
}

#undef CBELT_UNSAFE

b32 OS_FileWrite(String8 path, String8 data) {
    return file_write(path, data, b_false);
}

b32 OS_MakeDirPrivate(String8 path) {
    OS_MakeDirs(path);
    ArenaTemp scratch = ScratchGet(0, 0);
    b32 ok = chmod(Str8CStr(scratch.arena, path), 0700) == 0;
    ScratchRelease(scratch);
    return ok;
}

b32 OS_FileWritePrivate(String8 path, String8 data) {
    return file_write(path, data, b_true);
}

#define CBELT_UNSAFE "calls of the system"

OS_DirEntries OS_DirListKinds(Arena *arena, String8 dir) {
    OS_DirEntries result = { 0 };
    DIR *d;
    WithCPath(p, dir, d = opendir(p));
    if (!d)
        return result;
    u32 cap = 64;
    result.names = PushArrayNoZero(arena, String8, cap);
    result.kinds = PushArrayNoZero(arena, u8, cap);
    struct dirent *e;
    while ((e = readdir(d)) != 0) {
        String8 name = Str8C(e->d_name);
        if (Str8Match(name, Str8Lit(".")) || Str8Match(name, Str8Lit("..")))
            continue;
        if (result.count == cap) {
            String8 *nn = PushArrayNoZero(arena, String8, cap * 2);
            u8 *nk = PushArrayNoZero(arena, u8, cap * 2);
            MemCopy(nn, result.names, sizeof(String8) * cap);
            MemCopy(nk, result.kinds, cap);
            result.names = nn;
            result.kinds = nk;
            cap *= 2;
        }
        u8 k = e->d_type == DT_REG       ? OS_Kind_File
               : e->d_type == DT_DIR     ? OS_Kind_Dir
               : e->d_type == DT_UNKNOWN ? OS_Kind_None
                                         : OS_Kind_Other;
        result.names[result.count] = Str8Copy(arena, name);
        result.kinds[result.count++] = k;
    }
    closedir(d);
    return result;
}

internal u64 dir_usage(char *path, usize len, usize cap, u32 depth) {
    struct stat st;
    if (lstat(path, &st) != 0)
        return 0;
    u64 total = (u64)st.st_blocks * 512;
    if (!S_ISDIR(st.st_mode) || depth > 64)
        return total;
    DIR *d = opendir(path);
    if (!d)
        return total;
    struct dirent *e;
    while ((e = readdir(d)) != 0) {
        if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2])))
            continue;
        usize n = Str8C(e->d_name).size;
        if (len + 1 + n + 1 > cap)
            continue;
        path[len] = '/';
        MemCopy(path + len + 1, e->d_name, n + 1);
        total += dir_usage(path, len + 1 + n, cap, depth + 1);
        path[len] = 0;
    }
    closedir(d);
    return total;
}

u64 OS_DirUsage(String8 dir) {
    char path[PATH_MAX];
    if (!dir.size || dir.size >= sizeof(path))
        return 0;
    MemCopy(path, dir.str, dir.size);
    path[dir.size] = 0;
    return dir_usage(path, dir.size, sizeof(path), 0);
}

/* Reserved without access, and given access as it is committed: a system
 * that counts every writable mapping against its memory (overcommit off,
 * vm.overcommit_memory=2) then counts only what is used, not the gigabytes
 * there is room for */
void *OS_MemReserve(usize size) {
    void *mem = mmap(0, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (mem == MAP_FAILED)
        OS_Die(Str8Lit("mmap reserve failed"));
    return mem;
}

internal usize page_size(void) {
    static usize size;
    if (!size)
        size = (usize)sysconf(_SC_PAGESIZE);
    return size;
}

/* whole pages: from the one `ptr` is in, through the one its end is in */
void OS_MemCommit(void *ptr, usize size) {
    if (!size)
        return;
    usize page = page_size(), from = (usize)ptr & ~(page - 1), to = ((usize)ptr + size + page - 1) & ~(page - 1);
    if (mprotect((void *)from, to - from, PROT_READ | PROT_WRITE) != 0)
        OS_Die(Str8Lit("out of memory"));
}

void OS_MemRelease(void *ptr, usize size) {
    munmap(ptr, size);
}

/* Linux takes it at once; macOS when it needs it */
#ifdef __linux__
#define OS_SPARE MADV_DONTNEED
#else
#define OS_SPARE MADV_FREE
#endif

void OS_MemSpare(void *ptr, usize size) {
    /* the whole pages in it */
    usize page = page_size(), from = ((usize)ptr + page - 1) & ~(page - 1), to = ((usize)ptr + size) & ~(page - 1);
    if (from < to)
        madvise((void *)from, to - from, OS_SPARE);
}

String8 OS_RealPath(Arena *arena, String8 path) {
    char buf[PATH_MAX];
    char *r;
    WithCPath(p, path, r = realpath(p, buf));
    return r ? Str8Copy(arena, Str8C(buf)) : Str8(0, 0);
}

/* ---- programs ---- */

/* argv as exec wants it */
internal char **c_argv(Arena *arena, String8 *argv, u32 argc) {
    char **v = PushArray(arena, char *, argc + 1);
    for (u32 i = 0; i < argc; i++)
        v[i] = Str8CStr(arena, argv[i]);
    return v;
}

/* ---- what a program we start may keep of ours: nothing ----
 *
 * A program started keeps every descriptor that is open and not marked
 * close-on-exec at the moment of its exec. Two things follow, in a program
 * with more than one thread (the window's worker, a source's):
 *
 *   - A pipe to one child must be marked from the moment it exists. Marked
 *     a moment later, a second child started by another thread in between
 *     keeps its writing end, and our read from the first never ends.
 *     Linux makes the pipe marked (pipe2). Elsewhere (macOS has no pipe2) it
 *     is made and marked under a lock that every fork here takes too, so no
 *     child of ours is forked between the two.
 *   - Each child closes all it was given above its three, before its exec:
 *     for what was opened without the mark, by us or by a library. */

#include <pthread.h>

internal pthread_mutex_t g_start_lock = PTHREAD_MUTEX_INITIALIZER;

/* a pipe no program started from here keeps an end of, unless it is given one (dup2 onto 0, 1 or 2) */
internal b32 pipe_ours(int ends[2]) {
#if defined(__linux__)
    return pipe2(ends, O_CLOEXEC) == 0;
#else
    pthread_mutex_lock(&g_start_lock);
    b32 made = pipe(ends) == 0;
    if (made) {
        fcntl(ends[0], F_SETFD, FD_CLOEXEC);
        fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    }
    pthread_mutex_unlock(&g_start_lock);
    return made;
#endif
}

/* fork, with no pipe of ours half made (see above) */
internal pid_t fork_ours(void) {
    pthread_mutex_lock(&g_start_lock);
    /* no signal gets through until the child has the handlers off: one of ours would take it there, and what is started then
     * would never hear that it was to end */
    sigset_t all, before;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &before);
    pid_t pid = fork();
    if (pid != 0) {
        pthread_sigmask(SIG_SETMASK, &before, 0);
        pthread_mutex_unlock(&g_start_lock); /* (the child never takes it: it execs or exits) */
        return pid;
    }
    int const ends[3] = { SIGTERM, SIGINT, SIGHUP };
    for (u32 i = 0; i < ArrayCount(ends); i++) {
        struct sigaction now;
        if (sigaction(ends[i], 0, &now) == 0 && now.sa_handler != SIG_IGN)
            signal(ends[i], SIG_DFL);
    }
    signal(SIGPIPE, SIG_DFL); /* (we don't want it, child_start; one that writes for nobody ends by it) */
    /* A thread of the window's has its signals blocked (SDL does that), and
     * a program started from there would be too: SIGTERM could not end it */
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, 0);
    return pid;
}

/* the highest descriptor there can be, plus one: asked before a fork, as the child may not ask */
internal int descriptors_end(void) {
    long most = sysconf(_SC_OPEN_MAX);
    if (most < 1024)
        most = 1024;
    if (most > 1 << 20)
        most = 1 << 20; /* "unlimited": what follows is a loop */
    return (int)most;
}

/* in a child, before its exec: everything above stdin, stdout and stderr is closed */
internal void close_all_above_2(int end) {
#if defined(__linux__) && defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 34))
    if (close_range(3, ~0u, 0) == 0)
        return; /* (a kernel too old for it: the loop) */
#endif
    for (int fd = 3; fd < end; fd++)
        close(fd);
}

/* A program started with a pipe to its stdin (*in, ours to write) and one
 * from its stdout (*out, ours to read), its stderr dropped when `quiet`;
 * it keeps none of our other files open. family: it leads a group of its
 * own, with all that it starts. Its pid, or 0 if it could not be
 * started (one that cannot be run exits with 127). */
internal pid_t child_start(String8 *argv, u32 argc, String8 cwd, b32 quiet, b32 family, i32 *in, i32 *out) {
    int to[2], from[2];
    if (!pipe_ours(to))
        return 0;
    if (!pipe_ours(from)) {
        close(to[0]);
        close(to[1]);
        return 0;
    }
    ArenaTemp scratch = ScratchGet(0, 0);
    char **v = c_argv(scratch.arena, argv, argc);
    char *dir = cwd.size ? Str8CStr(scratch.arena, cwd) : 0;
    signal(SIGPIPE, SIG_IGN);
    int end = descriptors_end();
    pid_t pid = fork_ours();
    if (pid == 0) {
        if (family)
            setpgid(0, 0);
        if (dir && chdir(dir) != 0)
            _exit(127);
        dup2(to[0], 0); /* (the copies at 0 and 1 are not marked: those it keeps) */
        dup2(from[1], 1);
        if (quiet) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0)
                dup2(nul, 2);
        }
        close_all_above_2(end);
        execvp(v[0], v);
        _exit(127);
    }
    ScratchRelease(scratch);
    close(to[0]);
    close(from[1]);
    if (pid < 0) {
        close(to[1]);
        close(from[0]);
        return 0;
    }
    if (family)
        setpgid(pid, pid); /* (here, too: it may be ended before it came to that itself) */
    *in = to[1];
    *out = from[0];
    return pid;
}

internal i32 child_wait(pid_t pid) {
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128;
}

/* a run under way: what it is fed, and what it said so far (in its arena) */
typedef struct {
    pid_t pid;
    i32 in, out;
    String8 input;
    usize sent;
    Arena *arena;
    usize got;
} Run;

internal void run_start(Run *r, String8 *argv, u32 argc, String8 cwd, b32 quiet, b32 family) {
    r->in = r->out = -1;
    r->pid = child_start(argv, argc, cwd, quiet, family, &r->in, &r->out);
    if (!r->pid)
        return;
    fcntl(r->in, F_SETFL, fcntl(r->in, F_GETFL) | O_NONBLOCK);
    if (!r->input.size) {
        close(r->in);
        r->in = -1;
    }
}

/* every run fed and drained at once, so that none waits on a full pipe */
internal void runs_pump(Run *runs, u32 n) {
    ArenaTemp scratch = ScratchGet(&runs[0].arena, 1);
    struct pollfd *fds = PushArray(scratch.arena, struct pollfd, n * 2);
    for (;;) {
        u32 nf = 0;
        for (u32 i = 0; i < n; i++) {
            if (runs[i].out >= 0)
                fds[nf++] = (struct pollfd){ runs[i].out, POLLIN, 0 };
            if (runs[i].in >= 0)
                fds[nf++] = (struct pollfd){ runs[i].in, POLLOUT, 0 };
        }
        if (!nf)
            break;
        if (poll(fds, nf, -1) < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        for (u32 k = 0; k < nf; k++) {
            if (!fds[k].revents)
                continue;
            for (u32 i = 0; i < n; i++) {
                Run *r = &runs[i];
                if (fds[k].fd == r->in && r->in >= 0) {
                    isize w = write(r->in, r->input.str + r->sent, r->input.size - r->sent);
                    if (w > 0)
                        r->sent += (usize)w;
                    if ((w < 0 && errno != EAGAIN && errno != EINTR) || r->sent == r->input.size) {
                        close(r->in);
                        r->in = -1;
                    }
                } else if (fds[k].fd == r->out && r->out >= 0) {
                    isize got = read_onto(r->arena, r->out);
                    if (got < 0 && errno == EINTR)
                        continue;
                    if (got <= 0) {
                        close(r->out);
                        r->out = -1;
                        continue;
                    }
                    r->got += (usize)got;
                }
            }
        }
    }
    ScratchRelease(scratch);
}

/* over a start and its number, so that nothing is started after its end; and once a program is waited for, its number may be
 * another's */
internal pthread_mutex_t g_running_lock = PTHREAD_MUTEX_INITIALIZER;

void OS_RunEnd(OS_Running *who) {
    pthread_mutex_lock(&g_running_lock);
    who->ended = b_true;
    if (who->pid)
        kill(who->family ? -who->pid : who->pid, SIGTERM);
    pthread_mutex_unlock(&g_running_lock);
}

String8 OS_RunOf(OS_Running *who, Arena *arena, String8 *argv, u32 argc, String8 cwd, String8 input, b32 quiet,
                 i32 *exit_code) {
    Run r = { .input = input, .arena = arena };
    u8 *base = (u8 *)ArenaPushPackedNoZero(arena, 0, 1);
    pthread_mutex_lock(&g_running_lock);
    if (!who->ended)
        run_start(&r, argv, argc, cwd, quiet, who->family);
    who->pid = (i32)r.pid;
    pthread_mutex_unlock(&g_running_lock);
    if (!r.pid) {
        *exit_code = 127;
        return Str8(0, 0);
    }
    runs_pump(&r, 1);
    pthread_mutex_lock(&g_running_lock);
    who->pid = 0;
    pthread_mutex_unlock(&g_running_lock);
    *exit_code = child_wait(r.pid);
    *(u8 *)ArenaPushPackedNoZero(arena, 1, 1) = 0;
    return Str8(base, r.got);
}

String8 OS_Run(Arena *arena, String8 *argv, u32 argc, String8 cwd, String8 input, b32 quiet, i32 *exit_code) {
    OS_Running who = { 0 };
    return OS_RunOf(&who, arena, argv, argc, cwd, input, quiet, exit_code);
}

typedef struct {
    void (*work)(void *arg);
    void *arg;
} ThreadWork;

internal void *thread_main(void *arg) {
    ThreadWork w = *(ThreadWork *)arg;
    free(arg);
    w.work(w.arg);
    ScratchThreadFree();
    return 0;
}

b32 OS_ThreadStart(void (*work)(void *arg), void *arg) {
    ThreadWork *w = (ThreadWork *)malloc(sizeof(*w));
    pthread_attr_t how;
    if (!w || pthread_attr_init(&how) != 0) {
        free(w);
        return b_false;
    }
    *w = (ThreadWork){ work, arg };
    pthread_attr_setdetachstate(&how, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&how, MB(8)); /* (macOS gives half a megabyte) */
    pthread_t thread;
    b32 started = pthread_create(&thread, &how, thread_main, w) == 0;
    pthread_attr_destroy(&how);
    if (!started)
        free(w);
    return started;
}

String8 OS_RunCapture(Arena *arena, String8 *argv, u32 argc, i32 *exit_code) {
    return OS_Run(arena, argv, argc, Str8(0, 0), Str8(0, 0), b_true, exit_code);
}

u32 OS_RunMany(String8 *argv, u32 argc, String8 cwd, b32 quiet, u32 n, String8 *inputs, String8 *outputs,
               Arena **arenas, i32 *codes) {
    ArenaTemp scratch = ScratchGet(0, 0);
    Run *runs = PushArray(scratch.arena, Run, n);
    for (u32 i = 0; i < n; i++) {
        arenas[i] = runs[i].arena = ArenaAlloc(GB(4));
        runs[i].input = inputs[i];
        run_start(&runs[i], argv, argc, cwd, quiet, b_false);
    }
    runs_pump(runs, n);
    u32 ok = 0;
    for (u32 i = 0; i < n; i++) {
        outputs[i] = Str8(arenas[i]->base, runs[i].got);
        codes[i] = runs[i].pid ? child_wait(runs[i].pid) : 127;
        if (codes[i] == 0)
            ok++;
    }
    ScratchRelease(scratch);
    return ok;
}

#undef CBELT_UNSAFE

OS_Proc OS_ProcStart(String8 *argv, u32 argc, String8 cwd, b32 quiet) {
    OS_Proc proc = { 0 };
    i32 in, out;
    pid_t pid = child_start(argv, argc, cwd, quiet, b_false, &in, &out);
    if (pid) {
        proc.pid = (i32)pid;
        proc.in = in;
        proc.out = out;
    }
    return proc;
}

b32 OS_ReadWithin(i32 fd, u32 ms) {
    u64 until = OS_NowMs() + ms;
    for (;;) {
        u64 now = OS_NowMs();
        struct pollfd p = { fd, POLLIN, 0 };
        int n = poll(&p, 1, now < until ? (int)(until - now) : 0);
        if (n >= 0 || errno != EINTR)
            return n > 0;
    }
}

b32 OS_ReadWaits(i32 fd) {
    struct pollfd p = { fd, POLLIN, 0 };
    return poll(&p, 1, 0) > 0 && (p.revents & POLLIN) != 0;
}

#define CBELT_UNSAFE "calls of the system"

b32 OS_Spawn(String8 *argv, u32 argc, String8 cwd) {
    ArenaTemp scratch = ScratchGet(0, 0);
    char **v = c_argv(scratch.arena, argv, argc);
    char *dir = cwd.size ? Str8CStr(scratch.arena, cwd) : 0;
    int end = descriptors_end();
    pid_t pid = fork_ours();
    if (pid == 0) {
        /* twice, so the child is nobody's to wait for */
        if (fork() != 0)
            _exit(0);
        if (dir && chdir(dir) != 0)
            _exit(127);
        setsid();
        close_all_above_2(end); /* an editor has no business with our files, nor with a source's pipe */
        execvp(v[0], v);
        _exit(127);
    }
    ScratchRelease(scratch);
    if (pid < 0)
        return b_false;
    child_wait(pid);
    return b_true;
}

b32 OS_MakeDirs(String8 path) {
    ArenaTemp scratch = ScratchGet(0, 0);
    char *p = Str8CStr(scratch.arena, path);
    b32 ok = b_true;
    for (char *c = p + 1;; c++) {
        if (*c == '/' || *c == 0) {
            char keep = *c;
            *c = 0;
            if (mkdir(p, 0755) != 0 && errno != EEXIST)
                ok = b_false;
            *c = keep;
            if (!keep)
                break;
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

#undef CBELT_UNSAFE

String8 OS_ExePath(Arena *arena) {
#if defined(__APPLE__)
    char buf[PATH_MAX];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) != 0)
        return Str8(0, 0);
    return OS_RealPath(arena, Str8C(buf));
#else
    return OS_RealPath(arena, Str8Lit("/proc/self/exe"));
#endif
}

b32 OS_IsAbsolute(String8 path) {
    return path.size && path.str[0] == '/';
}

#define CBELT_UNSAFE "calls of the system"

String8 OS_FindProgram(Arena *arena, String8 name) {
    if (!name.size)
        return Str8(0, 0);
    if (Str8FindByte(name, '/') != STR8_NOT_FOUND) {
        ArenaTemp t = ScratchGet(&arena, 1);
        int ok = access(Str8CStr(t.arena, name), X_OK) == 0;
        ScratchRelease(t);
        return ok ? Str8Copy(arena, name) : Str8(0, 0);
    }
    String8 path = OS_Env("PATH");
    while (path.size) {
        String8 dir = Str8Eat(&path, ':');
        if (!dir.size)
            dir = Str8Lit(".");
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
void *OS_LibSymbol(void *lib, char const *name) {
    return lib ? dlsym(lib, name) : 0;
}
char const *OS_LibError(void) {
    char const *e = dlerror();
    return e ? e : "not found";
}

String8 OS_Env(char const *name) {
    char *v = getenv(name);
    return v ? Str8C(v) : Str8(0, 0);
}

String8 OS_UserDir(Arena *arena, OS_DirKind kind) {
    String8 chosen = user_dir_chosen(arena, kind);
    if (chosen.size)
        return chosen;
    String8 home = OS_Env("HOME");
    if (!home.size)
        return Str8(0, 0);
#if defined(__APPLE__)
    return Str8PathJoin(arena, home,
                        kind == OS_Dir_Cache ? Str8Lit("Library/Caches") : Str8Lit("Library/Application Support"));
#else
    return Str8PathJoin(arena, home,
                        kind == OS_Dir_Cache   ? Str8Lit(".cache")
                        : kind == OS_Dir_State ? Str8Lit(".local/state")
                                               : Str8Lit(".config"));
#endif
}

void OS_SetEnv(char const *name, String8 value) {
    WithCPath(p, value, setenv(name, p, 1));
}

u64 OS_UnixTime(void) {
    return (u64)time(0);
}

u64 OS_NowMs(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000 + (u64)ts.tv_nsec / 1000000;
}

void OS_PrintToTerminal(void) {
}

u32 OS_ParentPid(void) {
    return (u32)getppid();
}

b32 OS_PidRuns(u32 pid) {
    return pid && (kill((pid_t)pid, 0) == 0 || errno != ESRCH);
}

#ifdef __linux__
/* a file of /proc, which tells no size */
internal String8 proc_read(Arena *arena, u32 pid, char const *what) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%u/%s", pid, what);
    i32 fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return Str8(0, 0);
    usize cap = KB(64), size = 0;
    u8 *buf = PushArrayNoZero(arena, u8, cap);
    for (isize n; size < cap && ((n = read(fd, buf + size, cap - size)) > 0 || (n < 0 && errno == EINTR));)
        size += n > 0 ? (usize)n : 0;
    close(fd);
    return Str8(buf, size);
}

internal String8 proc_link(Arena *arena, u32 pid, char const *what) {
    char path[64], to[PATH_MAX];
    snprintf(path, sizeof(path), "/proc/%u/%s", pid, what);
    isize n = readlink(path, to, sizeof(to));
    return n > 0 && n < (isize)sizeof(to) ? Str8Copy(arena, Str8((u8 *)to, (usize)n)) : Str8(0, 0);
}

i32 OS_StartedWith(u32 pid, String8 name, String8 word) {
    ArenaTemp t = ScratchGet(0, 0);
    /* (a script's program is node, which may write over its arguments: only one of its own can be believed) */
    String8 file = proc_link(t.arena, pid, "exe"), args = proc_read(t.arena, pid, "cmdline"), base = file;
    for (usize i = 0; i < file.size; i++)
        if (file.str[i] == '/')
            base = Str8Skip(file, i + 1);
    i32 has = !args.size || Str8FindSubstr(file, name) == STR8_NOT_FOUND || Str8HasPrefix(base, Str8Lit("node")) ||
                      Str8HasPrefix(base, Str8Lit("bun"))
                  ? -1
                  : 0;
    while (has == 0 && args.size)
        has = Str8Match(Str8Eat(&args, 0), word);
    ScratchRelease(t);
    return has;
}

b32 OS_RunningAs(Arena *arena, String8 name, String8 verb, OS_Program **out, u32 *count) {
    *out = 0;
    *count = 0;
    DIR *all = opendir("/proc");
    if (!all)
        return b_false;
    ArenaTemp t = ScratchGet(&arena, 1);
    u64 up = Str8ToU64(proc_read(t.arena, (u32)getpid(), "../uptime"), 10), tick = (u64)Max(1, sysconf(_SC_CLK_TCK));
    OS_Program found[256];
    u32 n = 0;
    for (struct dirent *e; n < ArrayCount(found) && (e = readdir(all));) {
        u32 pid = (u32)strtoul(e->d_name, 0, 10);
        struct stat st;
        if (!pid || fstatat(dirfd(all), e->d_name, &st, 0) != 0 || st.st_uid != getuid())
            continue;
        usize before = ArenaPos(t.arena);
        if (Str8Match(Str8Trim(proc_read(t.arena, pid, "comm")), Str8Prefix(name, 15))) { /* (the kernel keeps 15) */
            String8 args = proc_read(t.arena, pid, "cmdline");
            Str8Eat(&args, 0);
            b32 is = !verb.size || Str8Match(Str8Eat(&args, 0), verb);
            String8 folder = verb.size ? Str8Eat(&args, 0) : Str8(0, 0), at = proc_link(t.arena, pid, "cwd");
            if (!folder.size)
                folder = at;
            else if (folder.str[0] != '/')
                folder = Str8PathJoin(t.arena, at, folder);
            /* after the name, which may have anything in it: the state, the parent, and as the 20th when it began */
            String8 stat = proc_read(t.arena, pid, "stat");
            for (usize k = stat.size; k-- > 0;)
                if (stat.str[k] == ')') {
                    stat = Str8Skip(stat, k + 2);
                    break;
                }
            u32 parent = 0;
            u64 began = 0;
            for (u32 k = 0; k < 20; k++) {
                String8 field = Str8Eat(&stat, ' ');
                if (k == 1)
                    parent = (u32)Str8ToU64(field, 10);
                if (k == 19)
                    began = Str8ToU64(field, 10) / tick;
            }
            if (is && folder.size)
                found[n++] = (OS_Program){ pid, parent, up > began ? up - began : 0, Str8Copy(arena, folder) };
        }
        ArenaPopTo(t.arena, before);
    }
    closedir(all);
    ScratchRelease(t);
    *out = PushArray(arena, OS_Program, n + 1);
    MemCopy(*out, found, sizeof(found[0]) * n);
    *count = n;
    return b_true;
}
#else
i32 OS_StartedWith(u32 pid, String8 name, String8 word) {
    (void)pid, (void)name, (void)word;
    return -1;
}

b32 OS_RunningAs(Arena *arena, String8 name, String8 verb, OS_Program **out, u32 *count) {
    (void)arena, (void)name, (void)verb;
    *out = 0;
    *count = 0;
    return b_false;
}
#endif

global void (*g_asked[2])(int); /* what SIGINT and SIGTERM did before */

internal void asked_to_end(int sig) {
    signal(sig, SIG_DFL);
    void (*before)(int) = g_asked[sig == SIGTERM];
    if (before != SIG_DFL && before != SIG_IGN)
        before(sig);
}

void OS_SecondSignalEnds(void) {
    int const signals[2] = { SIGINT, SIGTERM };
    for (u32 i = 0; i < 2; i++) {
        struct sigaction now;
        if (sigaction(signals[i], 0, &now) != 0 || now.sa_flags & SA_SIGINFO || now.sa_handler == SIG_DFL ||
            now.sa_handler == SIG_IGN)
            continue; /* (it ends the program as it is, or isn't to be listened to) */
        g_asked[i] = now.sa_handler;
        now.sa_handler = asked_to_end;
        sigaction(signals[i], &now, 0);
    }
}

global int const g_end_signals[3] = { SIGTERM, SIGINT, SIGHUP };
global struct sigaction g_end_before[3];
global volatile sig_atomic_t g_end_asked;

internal void end_waits(int sig) {
    g_end_asked = sig;
}

b32 OS_EndAsked(void) {
    return g_end_asked != 0;
}

void OS_EndWaits(b32 on) {
    static u32 deep;
    if (on ? deep++ : !deep || --deep)
        return;
    for (u32 i = 0; i < ArrayCount(g_end_signals); i++) {
        if (!on) {
            sigaction(g_end_signals[i], &g_end_before[i], 0);
            continue;
        }
        struct sigaction now = { 0 };
        now.sa_handler = end_waits;
        now.sa_flags = SA_RESTART;
        sigemptyset(&now.sa_mask);
        sigaction(g_end_signals[i], 0, &g_end_before[i]);
        if (g_end_before[i].sa_handler != SIG_IGN)
            sigaction(g_end_signals[i], &now, 0);
    }
    int asked = g_end_asked;
    if (!on && asked) {
        g_end_asked = 0;
        raise(asked);
    }
}

void OS_Exec(String8 *argv, u32 argc) {
    ArenaTemp scratch = ScratchGet(0, 0);
    char **v = c_argv(scratch.arena, argv, argc);
    execvp(v[0], v);
    ScratchRelease(scratch);
}

#undef CBELT_UNSAFE

u32 OS_CpuCount(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n < 1 ? 1 : (u32)n;
}

void OS_ProcKill(OS_Proc *proc) {
    if (proc->pid)
        kill(proc->pid, SIGTERM);
}

/* has it ended within `ms`? Its status in *st then */
internal b32 child_ends_within(pid_t pid, u64 ms, int *st) {
    u64 until = OS_NowMs() + ms;
    for (;;) {
        pid_t ended = waitpid(pid, st, WNOHANG);
        if (ended != 0 && !(ended < 0 && errno == EINTR))
            return b_true; /* it has, or there is none such */
        if (OS_NowMs() >= until)
            return b_false;
        struct timespec moment = { 0, 5 * 1000 * 1000 };
        nanosleep(&moment, 0);
    }
}

/* It is told by its pipes closing, and has time to put things in order. One
 * that stays is asked by a signal, and then ended: whoever waits here is
 * perhaps a window that was closed. */
i32 OS_ProcStop(OS_Proc *proc) {
    if (!proc->pid)
        return -1;
    close(proc->in);
    close(proc->out);
    int st = 0;
    b32 ended = child_ends_within(proc->pid, OS_STOP_MS, &st);
    if (!ended) {
        kill(proc->pid, SIGTERM);
        ended = child_ends_within(proc->pid, OS_STOP_MS / 2, &st);
    }
    if (!ended) {
        kill(proc->pid, SIGKILL);
        while (waitpid(proc->pid, &st, 0) < 0 && errno == EINTR) {
        }
    }
    i32 code = WIFEXITED(st) ? WEXITSTATUS(st) : 128;
    proc->pid = 0;
    return code;
}

#define CBELT_UNSAFE "calls of the system"

/* ---- watching: inotify ---- */

#ifdef HAVE_INOTIFY

struct OS_Watch {
    i32 fd;
    b32 blind; /* a directory could not be watched (too many): only looking tells */
    i32 wds[8192];
    u8 git[8192]; /* the directory is a .git one */
    u32 count;
};

OS_Watch *OS_WatchMake(void) {
    i32 fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0)
        return 0;
    OS_Watch *w = (OS_Watch *)OS_MemReserve(sizeof(OS_Watch)); /* zeroed; lives as long as the program, as arenas do */
    OS_MemCommit(w, sizeof(OS_Watch));
    w->fd = fd;
    return w;
}

void OS_WatchFree(OS_Watch *w) {
    if (!w)
        return;
    close(w->fd); /* its watches go with it */
    OS_MemRelease(w, sizeof(OS_Watch));
}

void OS_WatchDirs(OS_Watch *w, String8 *dirs, u32 count) {
    if (!w)
        return;
    for (u32 i = 0; i < w->count; i++)
        inotify_rm_watch(w->fd, w->wds[i]);
    w->count = 0;
    w->blind = b_false;
    char path[PATH_MAX];
    for (u32 i = 0; i < count; i++) {
        if (w->count == ArrayCount(w->wds) || dirs[i].size >= sizeof(path)) {
            w->blind = b_true;
            break;
        }
        MemCopy(path, dirs[i].str, dirs[i].size);
        path[dirs[i].size] = 0;
        i32 wd = inotify_add_watch(w->fd, path,
                                   IN_CREATE | IN_DELETE | IN_CLOSE_WRITE | IN_MODIFY | IN_MOVED_FROM | IN_MOVED_TO |
                                       IN_DELETE_SELF | IN_ONLYDIR);
        if (wd < 0) {
            if (errno == ENOSPC || errno == ENOMEM)
                w->blind = b_true;
            continue;
        } /* gone: no matter */
        w->wds[w->count] = wd;
        w->git[w->count++] = Str8Match(Str8PathBase(dirs[i]), Str8Lit(".git"));
    }
    /* what came before the new set is not news */
    char buf[4096];
    while (read(w->fd, buf, sizeof(buf)) > 0) {
    }
}

i32 OS_WatchPoll(OS_Watch *w) {
    if (!w)
        return -1;
    b32 changed = b_false;
    char buf[16384] __attribute__((aligned(__alignof__(struct inotify_event))));
    for (;;) {
        isize n = read(w->fd, buf, sizeof(buf));
        if (n <= 0)
            break;
        for (char *at = buf; at < buf + n;) {
            struct inotify_event *ev = (struct inotify_event *)at;
            at += sizeof(*ev) + ev->len;
            if (ev->mask & IN_Q_OVERFLOW) {
                changed = b_true;
                continue;
            }
            if (ev->mask & IN_IGNORED)
                continue;
            b32 git = b_false;
            for (u32 i = 0; i < w->count; i++)
                if (w->wds[i] == ev->wd) {
                    git = w->git[i];
                    break;
                }
            String8 name = ev->len ? Str8C(ev->name) : Str8(0, 0);
            if (change_counts(git, name))
                changed = b_true;
        }
    }
    if (w->blind)
        return -1;
    return changed ? 1 : 0;
}

#elif defined(HAVE_FSEVENTS)

/* FSEvents watches a directory and everything below it, so the stream is
 * given the outermost of the directories, and a change counts when the
 * directory it happened in is one of them (not dist/, not node_modules/). */
struct OS_Watch {
    FSEventStreamRef stream;
    dispatch_queue_t queue;
    _Atomic int changed;
    Arena *arena; /* the directories, sorted */
    String8 *dirs;
    u32 count;
};

internal void watch_event(ConstFSEventStreamRef stream, void *info, size_t n, void *paths,
                          FSEventStreamEventFlags const *flags, FSEventStreamEventId const *ids) {
    (void)stream;
    (void)ids;
    OS_Watch *w = (OS_Watch *)info;
    char **list = (char **)paths;
    for (size_t i = 0; i < n; i++) {
        if (flags[i] & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagRootChanged)) {
            w->changed = 1;
            continue;
        }
        String8 path = Str8C(list[i]);
        while (path.size > 1 && path.str[path.size - 1] == '/')
            path.size--;
        String8 dir = Str8PathDir(path), name = Str8PathBase(path);
        if (!dirs_have(w->dirs, w->count, dir))
            continue;
        if (change_counts(Str8Match(Str8PathBase(dir), Str8Lit(".git")), name))
            w->changed = 1;
    }
}

internal void watch_drain(void *unused) {
    (void)unused;
}

internal void watch_stop(OS_Watch *w) {
    if (!w->stream)
        return;
    FSEventStreamStop(w->stream);
    FSEventStreamInvalidate(w->stream);
    dispatch_sync_f(w->queue, 0, watch_drain); /* no callback is still running */
    FSEventStreamRelease(w->stream);
    w->stream = 0;
}

OS_Watch *OS_WatchMake(void) {
    OS_Watch *w = (OS_Watch *)OS_MemReserve(sizeof(OS_Watch));
    OS_MemCommit(w, sizeof(OS_Watch));
    w->queue = dispatch_queue_create("lopan.watch", DISPATCH_QUEUE_SERIAL);
    return w;
}

void OS_WatchFree(OS_Watch *w) {
    if (!w)
        return;
    watch_stop(w);
    dispatch_release(w->queue);
    if (w->arena)
        ArenaRelease(w->arena);
    OS_MemRelease(w, sizeof(OS_Watch));
}

void OS_WatchDirs(OS_Watch *w, String8 *dirs, u32 count) {
    if (!w)
        return;
    watch_stop(w);
    if (w->arena)
        ArenaRelease(w->arena);
    w->arena = ArenaAlloc(MB(256));
    w->dirs = PushArray(w->arena, String8, count + 1);
    w->count = 0;
    for (u32 i = 0; i < count; i++) {
        String8 d = dirs[i];
        while (d.size > 1 && d.str[d.size - 1] == '/')
            d.size--;
        w->dirs[w->count++] = Str8Copy(w->arena, d);
    }
    dirs_sort(w->dirs, w->count);
    /* the outermost: those not inside another (sorted, a parent comes before its children) */
    CFMutableArrayRef roots = CFArrayCreateMutable(0, 0, &kCFTypeArrayCallBacks);
    String8 last = { 0 };
    for (u32 i = 0; i < w->count; i++) {
        String8 d = w->dirs[i];
        if (last.size && Str8HasPrefix(d, last) && (d.size == last.size || d.str[last.size] == '/'))
            continue;
        last = d;
        ArenaTemp t = ScratchGet(0, 0);
        CFStringRef s = CFStringCreateWithCString(0, Str8CStr(t.arena, d), kCFStringEncodingUTF8);
        ScratchRelease(t);
        if (s) {
            CFArrayAppendValue(roots, s);
            CFRelease(s);
        }
    }
    w->changed = 0;
    if (CFArrayGetCount(roots)) {
        FSEventStreamContext ctx = { 0, w, 0, 0, 0 };
        w->stream = FSEventStreamCreate(0, watch_event, &ctx, roots, kFSEventStreamEventIdSinceNow, 0.05,
                                        kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagNoDefer);
        if (w->stream) {
            FSEventStreamSetDispatchQueue(w->stream, w->queue);
            if (!FSEventStreamStart(w->stream)) {
                FSEventStreamInvalidate(w->stream);
                FSEventStreamRelease(w->stream);
                w->stream = 0;
            }
        }
    }
    CFRelease(roots);
}

i32 OS_WatchPoll(OS_Watch *w) {
    if (!w || !w->stream)
        return -1;
    return atomic_exchange(&w->changed, 0) ? 1 : 0;
}

#else /* no inotify here: nothing can be watched, and refreshing looks every time */
struct OS_Watch {
    int unused;
};
void OS_WatchFree(OS_Watch *w) {
    (void)w;
}
OS_Watch *OS_WatchMake(void) {
    return 0;
}
void OS_WatchDirs(OS_Watch *w, String8 *dirs, u32 count) {
    (void)w;
    (void)dirs;
    (void)count;
}
i32 OS_WatchPoll(OS_Watch *w) {
    (void)w;
    return -1;
}
#endif

void OS_SleepMs(u32 ms) {
    struct timespec moment = { ms / 1000, (long)(ms % 1000) * 1000000 };
    nanosleep(&moment, 0);
}
