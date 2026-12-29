/* Preloaded into a program by tests/run.sh (LD_PRELOAD, Linux): two ways of a Mac that Linux doesn't have.
 *   LATE_WATCH=MS   a file watch (inotify) tells what changed only MS after it did, as FSEvents does
 *   OTHER_GROUP=1   each folder is of a group this user isn't in, as those in a Mac's /tmp are: chmod leaves the
 *                   group's bit (2000) out, and says nothing of it */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int watch[256];       /* by descriptor: 1, it is a file watch (one beyond these is told at once) */
static long long since[256]; /* when something was first seen waiting in it; 0: nothing is */

static long long now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000ll + t.tv_nsec / 1000000 + 1;
}

int inotify_init1(int flags) {
    int (*real)(int) = (int (*)(int))dlsym(RTLD_NEXT, "inotify_init1");
    int fd = real(flags);
    if (fd >= 0 && fd < 256) {
        watch[fd] = getenv("LATE_WATCH") != 0;
        since[fd] = 0;
    }
    return fd;
}

int close(int fd) {
    int (*real)(int) = (int (*)(int))dlsym(RTLD_NEXT, "close");
    if (fd >= 0 && fd < 256)
        watch[fd] = 0;
    return real(fd);
}

/* What waits is told MS after it was first asked for: the kernel doesn't say when it came. So a program that asks once
 * and never again is never told, which is what a Mac does to it, too */
ssize_t read(int fd, void *to, size_t size) {
    ssize_t (*real)(int, void *, size_t) = (ssize_t (*)(int, void *, size_t))dlsym(RTLD_NEXT, "read");
    if (fd >= 0 && fd < 256 && watch[fd]) {
        struct pollfd waits = { .fd = fd, .events = POLLIN };
        if (poll(&waits, 1, 0) == 1) {
            if (!since[fd])
                since[fd] = now_ms();
            if (now_ms() - since[fd] < atoll(getenv("LATE_WATCH"))) {
                errno = EAGAIN;
                return -1;
            }
        } else {
            since[fd] = 0;
        }
    }
    return real(fd, to, size);
}

static mode_t kept(mode_t mode, int is_folder) {
    return is_folder && getenv("OTHER_GROUP") ? mode & ~(mode_t)S_ISGID : mode;
}

int chmod(char const *path, mode_t mode) {
    int (*real)(char const *, mode_t) = (int (*)(char const *, mode_t))dlsym(RTLD_NEXT, "chmod");
    struct stat st;
    return real(path, kept(mode, stat(path, &st) == 0 && S_ISDIR(st.st_mode)));
}
