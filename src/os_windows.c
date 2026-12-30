/* The operating system on Windows (os.h; os_posix.c is the others).
 *
 * Built with clang or gcc for MinGW (MSYS2's clang64 or ucrt64, or
 * llvm-mingw): the rest of lopan uses their extensions, so not with MSVC.
 * Paths come and go as UTF-8 with / between parts; the wide-character
 * calls take them, so any name works. Programs are started with
 * CreateProcess; a .cmd or .bat one through cmd.exe. */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00 /* Windows 10 */
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <tlhelp32.h>
#include <io.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "os.h"

#define sys_read(fd, buf, n)  _read((fd), (buf), (unsigned)(n))
#define sys_write(fd, buf, n) _write((fd), (buf), (unsigned)(n))
#define OS_IS_SEP(c)          ((c) == '/' || (c) == '\\')
#include "os_shared.c"

/* ---- text: UTF-8 here, UTF-16 for the system ---- */

internal wchar_t *wide(Arena *arena, String8 s) {
    int n = s.size ? MultiByteToWideChar(CP_UTF8, 0, (char const *)s.str, (int)s.size, 0, 0) : 0;
    wchar_t *w = PushArrayNoZero(arena, wchar_t, n + 1);
    if (n)
        MultiByteToWideChar(CP_UTF8, 0, (char const *)s.str, (int)s.size, w, n);
    w[n] = 0;
    return w;
}

/* \ turned into /, in place */
internal String8 slashes_forward(String8 s) {
    for (usize i = 0; i < s.size; i++)
        if (s.str[i] == '\\')
            s.str[i] = '/';
    return s;
}

/* a path as lopan writes them: / between parts, no \\?\ in front */
internal String8 from_wide(Arena *arena, wchar_t const *w, int len, b32 path) {
    if (len < 0)
        len = (int)wcslen(w);
    if (path && len >= 8 && wcsncmp(w, L"\\\\?\\UNC\\", 8) == 0) {
        w += 6;
        len -= 6;
    } /* \\?\UNC\srv -> \\srv */
    else if (path && len >= 4 && wcsncmp(w, L"\\\\?\\", 4) == 0) {
        w += 4;
        len -= 4;
    }
    int n = len ? WideCharToMultiByte(CP_UTF8, 0, w, len, 0, 0, 0, 0) : 0;
    u8 *s = PushArrayNoZero(arena, u8, n + 1);
    if (n)
        WideCharToMultiByte(CP_UTF8, 0, w, len, (char *)s, n, 0, 0);
    s[n] = 0;
    return path ? slashes_forward(Str8(s, n)) : Str8(s, n);
}

internal b32 same_nocase(String8 a, String8 b) {
    if (a.size != b.size)
        return b_false;
    for (usize i = 0; i < a.size; i++) {
        u8 x = a.str[i], y = b.str[i];
        if (x >= 'A' && x <= 'Z')
            x += 32;
        if (y >= 'A' && y <= 'Z')
            y += 32;
        if (x != y)
            return b_false;
    }
    return b_true;
}

#define WithWPath(var, path, body)                                                                                     \
    do {                                                                                                               \
        ArenaTemp scratch_ = ScratchGet(0, 0);                                                                         \
        wchar_t *var = wide(scratch_.arena, (path));                                                                   \
        body;                                                                                                          \
        ScratchRelease(scratch_);                                                                                      \
    } while (0)

/* ---- at start: bytes in and out as they are ---- */

/* The C library would turn \n into \r\n on the way out and stop reading at
 * ^Z on the way in: the frontends' protocol is bytes. The console shows
 * UTF-8. */
__attribute__((constructor)) internal void os_start(void) {
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
    _setmode(2, _O_BINARY);
    SetConsoleOutputCP(CP_UTF8);
}

/* ---- raw I/O ---- */

void OS_WriteAll(i32 fd, String8 s) {
    usize written = 0;
    while (written < s.size) {
        usize chunk = Min(s.size - written, (usize)1 << 30);
        int n = _write(fd, s.str + written, (unsigned)chunk);
        if (n <= 0)
            break;
        written += (usize)n;
    }
}

/* ---- files ---- */

internal u64 filetime_ns(FILETIME t) {
    return (((u64)t.dwHighDateTime << 32) | t.dwLowDateTime) * 100;
}

/* Windows has no such bits: nothing to set */
b32 OS_SetMode(String8 path, u32 mode) {
    (void)path;
    (void)mode;
    return b_true;
}

OS_Stat OS_StatPath(String8 path) {
    OS_Stat result = { 0 };
    WIN32_FILE_ATTRIBUTE_DATA d;
    BOOL ok;
    WithWPath(p, path, ok = GetFileAttributesExW(p, GetFileExInfoStandard, &d));
    if (!ok)
        return result;
    /* a link (or a junction) is not followed, as lstat does not */
    if (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
        result.kind = OS_Kind_Other;
    else if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        result.kind = OS_Kind_Dir;
    else
        result.kind = OS_Kind_File;
    result.size = ((u64)d.nFileSizeHigh << 32) | d.nFileSizeLow;
    result.mtime = filetime_ns(d.ftLastWriteTime);
    return result;
}

internal HANDLE open_read(String8 path) {
    HANDLE h;
    WithWPath(p, path,
              h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, 0));
    return h;
}

String8 OS_FileRead(Arena *arena, String8 path) {
    String8 result = Str8(0, 0);
    HANDLE h = open_read(path);
    if (h == INVALID_HANDLE_VALUE)
        return result;
    LARGE_INTEGER size;
    if (GetFileSizeEx(h, &size)) {
        usize n = (usize)size.QuadPart, got = 0;
        u8 *buf = (u8 *)ArenaPushAlignedNoZero(arena, n + 1, 1);
        while (got < n) {
            DWORD want = (DWORD)Min(n - got, (usize)1 << 30), read = 0;
            if (!ReadFile(h, buf + got, want, &read, 0) || !read)
                break;
            got += read;
        }
        buf[got] = 0;
        result = Str8(buf, got);
    }
    CloseHandle(h);
    return result;
}

internal b32 write_handle(HANDLE h, String8 data) {
    usize done = 0;
    while (done < data.size) {
        DWORD n = 0, want = (DWORD)Min(data.size - done, (usize)1 << 30);
        if (!WriteFile(h, data.str + done, want, &n, 0) || !n)
            return b_false;
        done += n;
    }
    return b_true;
}

b32 OS_FileAppend(String8 path, String8 data) {
    HANDLE h;
    WithWPath(p, path,
              h = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0));
    if (h == INVALID_HANDLE_VALUE)
        return b_false;
    b32 ok = write_handle(h, data);
    CloseHandle(h);
    return ok;
}

/* the file open for one alone is the lock: nobody else can open it until it is closed */
isize OS_LockTake(String8 path, u32 wait_ms) {
    HANDLE h;
    u64 end = GetTickCount64() + wait_ms;
    for (;;) {
        DWORD fault;
        WithWPath(p, path, h = CreateFileW(p, GENERIC_WRITE, 0, 0, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
                  fault = GetLastError());
        if (h != INVALID_HANDLE_VALUE)
            return (isize)h;
        if (fault != ERROR_SHARING_VIOLATION || GetTickCount64() >= end)
            return -1;
        Sleep(1);
    }
}

void OS_LockDrop(isize lock) {
    if (lock != -1)
        CloseHandle((HANDLE)lock);
}

b32 OS_FileWrite(String8 path, String8 data) {
    ArenaTemp scratch = ScratchGet(0, 0);
    wchar_t *tmp = wide(scratch.arena,
                        Str8F(scratch.arena, "%.*s.tmp%lu", Str8Expand(path), (unsigned long)GetCurrentProcessId()));
    wchar_t *dst = wide(scratch.arena, path);
    b32 ok = b_false;
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (h != INVALID_HANDLE_VALUE) {
        ok = write_handle(h, data);
        CloseHandle(h);
        /* a virus scanner or an indexer may hold the old one for a moment */
        b32 moved = b_false;
        for (int tries = 0; ok && !moved && tries < 20; tries++) {
            moved = MoveFileExW(tmp, dst, MOVEFILE_REPLACE_EXISTING) != 0;
            if (!moved)
                Sleep(10);
        }
        ok = ok && moved;
        if (!ok)
            DeleteFileW(tmp);
    }
    ScratchRelease(scratch);
    return ok;
}

/* (what is under the user's own folders, others can't read there anyway) */
b32 OS_MakeDirPrivate(String8 path) {
    OS_MakeDirs(path); /* (in the user's own folder, which is theirs alone) */
    return OS_StatPath(path).kind == OS_Kind_Dir;
}

b32 OS_FileWritePrivate(String8 path, String8 data) {
    return OS_FileWrite(path, data);
}

OS_DirEntries OS_DirListKinds(Arena *arena, String8 dir) {
    OS_DirEntries result = { 0 };
    WIN32_FIND_DATAW fd;
    HANDLE h;
    WithWPath(p, Str8PathJoin(scratch_.arena, dir, Str8Lit("*")),
              h = FindFirstFileExW(p, FindExInfoBasic, &fd, FindExSearchNameMatch, 0, FIND_FIRST_EX_LARGE_FETCH));
    if (h == INVALID_HANDLE_VALUE)
        return result;
    u32 cap = 64;
    result.names = PushArrayNoZero(arena, String8, cap);
    result.kinds = PushArrayNoZero(arena, u8, cap);
    do {
        if (fd.cFileName[0] == '.' && (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2])))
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
        DWORD at = fd.dwFileAttributes;
        u8 k = (at & FILE_ATTRIBUTE_REPARSE_POINT) ? OS_Kind_Other
               : (at & FILE_ATTRIBUTE_DIRECTORY)   ? OS_Kind_Dir
                                                   : OS_Kind_File;
        result.names[result.count] = from_wide(arena, fd.cFileName, -1, b_false);
        result.kinds[result.count++] = k;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return result;
}

internal u64 dir_usage(wchar_t *path, usize len, usize cap, u32 depth) {
    if (len + 3 > cap || depth > 64)
        return 0;
    path[len] = '\\';
    path[len + 1] = '*';
    path[len + 2] = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(path, FindExInfoBasic, &fd, FindExSearchNameMatch, 0, FIND_FIRST_EX_LARGE_FETCH);
    path[len] = 0;
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    u64 total = 0;
    do {
        if (fd.cFileName[0] == '.' && (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2])))
            continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
            continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            usize n = wcslen(fd.cFileName);
            if (len + 1 + n + 3 > cap)
                continue;
            path[len] = '\\';
            MemCopy(path + len + 1, fd.cFileName, (n + 1) * sizeof(wchar_t));
            total += dir_usage(path, len + 1 + n, cap, depth + 1);
            path[len] = 0;
        } else {
            u64 size = ((u64)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            total += (size + 4095) & ~(u64)4095; /* in clusters, as the disk counts it */
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return total;
}

u64 OS_DirUsage(String8 dir) {
    if (!dir.size)
        return 0;
    wchar_t path[32768];
    ArenaTemp scratch = ScratchGet(0, 0);
    wchar_t *w = wide(scratch.arena, dir);
    usize n = wcslen(w);
    u64 total = 0;
    if (n + 4 < ArrayCount(path)) {
        MemCopy(path, w, (n + 1) * sizeof(wchar_t));
        total = dir_usage(path, n, ArrayCount(path), 0);
    }
    ScratchRelease(scratch);
    return total;
}

/* ---- memory ---- */

void *OS_MemReserve(usize size) {
    void *mem = VirtualAlloc(0, size, MEM_RESERVE, PAGE_NOACCESS);
    if (!mem)
        OS_Die(Str8Lit("VirtualAlloc reserve failed"));
    return mem;
}

void OS_MemCommit(void *ptr, usize size) {
    if (size && !VirtualAlloc(ptr, size, MEM_COMMIT, PAGE_READWRITE))
        OS_Die(Str8Lit("out of memory"));
}

void OS_MemRelease(void *ptr, usize size) {
    (void)size;
    VirtualFree(ptr, 0, MEM_RELEASE);
}

void OS_MemSpare(void *ptr, usize size) {
    usize page = 4096, from = ((usize)ptr + page - 1) & ~(page - 1), to = ((usize)ptr + size) & ~(page - 1);
    if (from < to) {
        VirtualAlloc((void *)from, to - from, MEM_RESET, PAGE_READWRITE);
        VirtualUnlock((void *)from, to - from); /* (out of what counts as in use, too: says no, and does it) */
    }
}

/* ---- programs ---- */

internal b32 is_file(wchar_t const *p) {
    DWORD at = GetFileAttributesW(p);
    return at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY);
}

internal b32 has_extension(String8 name) {
    for (usize i = name.size; i-- > 0;) {
        if (name.str[i] == '.')
            return b_true;
        if (name.str[i] == '/' || name.str[i] == '\\')
            return b_false;
    }
    return b_false;
}

/* name as it is, else with the endings a command may leave out */
internal String8 try_program(Arena *arena, String8 path) {
    static char const *ends[] = { "", ".exe", ".cmd", ".bat", ".com" };
    b32 ext = has_extension(path);
    for (u32 i = 0; i < ArrayCount(ends); i++) {
        if (i > 0 && ext)
            break;
        ArenaTemp t = ScratchGet(&arena, 1);
        String8 full = Str8Cat2(t.arena, path, Str8C(ends[i]));
        b32 there = is_file(wide(t.arena, full));
        if (there) {
            String8 r = Str8Copy(arena, full);
            ScratchRelease(t);
            return r;
        }
        ScratchRelease(t);
    }
    return Str8(0, 0);
}

String8 OS_FindProgram(Arena *arena, String8 name) {
    if (!name.size)
        return Str8(0, 0);
    if (Str8FindByte(name, '/') != STR8_NOT_FOUND || Str8FindByte(name, '\\') != STR8_NOT_FOUND ||
        Str8FindByte(name, ':') != STR8_NOT_FOUND)
        return try_program(arena, name);
    String8 path = OS_Env("PATH");
    while (path.size) {
        String8 dir = Str8Eat(&path, ';');
        if (!dir.size)
            continue;
        ArenaTemp t = ScratchGet(&arena, 1);
        String8 found = try_program(arena, Str8PathJoin(t.arena, dir, name));
        ScratchRelease(t);
        if (found.size)
            return found;
    }
    return Str8(0, 0);
}

/* a command line being written (Windows takes 32767 characters at most) */
typedef struct {
    u8 b[98304];
    usize n;
} Line;
internal void line_put(Line *o, String8 s) {
    usize k = Min(s.size, sizeof(o->b) - o->n);
    MemCopy(o->b + o->n, s.str, k);
    o->n += k;
}

/* one argument as the C library of the program will split it again */
internal void quote_arg(Line *o, String8 a) {
    b32 plain = a.size > 0;
    for (usize i = 0; i < a.size && plain; i++)
        if (a.str[i] == ' ' || a.str[i] == '\t' || a.str[i] == '"' || a.str[i] == '\n')
            plain = b_false;
    if (plain) {
        line_put(o, a);
        return;
    }
    line_put(o, Str8Lit("\""));
    usize slashes = 0;
    for (usize i = 0; i < a.size; i++) {
        u8 c = a.str[i];
        if (c == '\\') {
            slashes++;
            continue;
        }
        if (c == '"') {
            for (usize k = 0; k < slashes * 2 + 1; k++)
                line_put(o, Str8Lit("\\"));
        } else {
            for (usize k = 0; k < slashes; k++)
                line_put(o, Str8Lit("\\"));
        }
        slashes = 0;
        line_put(o, Str8(&a.str[i], 1));
    }
    for (usize k = 0; k < slashes * 2; k++)
        line_put(o, Str8Lit("\\"));
    line_put(o, Str8Lit("\""));
}

internal b32 is_batch(String8 path) {
    String8 end = Str8Suffix(path, 4);
    return same_nocase(end, Str8Lit(".cmd")) || same_nocase(end, Str8Lit(".bat"));
}

internal b32 is_cmd(String8 path) {
    String8 base = path;
    for (usize k = base.size; k-- > 0;)
        if (base.str[k] == '/' || base.str[k] == '\\') {
            base = Str8Skip(base, k + 1);
            break;
        }
    return same_nocase(base, Str8Lit("cmd.exe")) || same_nocase(base, Str8Lit("cmd"));
}

/* The command line: each argument quoted for the C library, except what
 * follows cmd.exe's /c, which cmd reads as it is (between one pair of
 * quotes, which /s takes away). A .cmd or .bat program goes through cmd. */
internal wchar_t *command_line(Arena *arena, String8 program, String8 *argv, u32 argc) {
    Line *line = PushArrayNoZero(arena, Line, 1);
    line->n = 0;
    b32 batch = is_batch(program), cmd = batch || is_cmd(program);
    if (batch)
        line_put(line, Str8Lit("cmd.exe /d /s /c \""));
    for (u32 i = 0; i < argc; i++) {
        if (i)
            line_put(line, Str8Lit(" "));
        String8 a = i == 0 ? program : argv[i];
        if (i == 0) {
            String8 b = Str8Copy(arena, a);
            for (usize k = 0; k < b.size; k++)
                if (b.str[k] == '/')
                    b.str[k] = '\\';
            a = b;
        }
        if (cmd && !batch && i > 0 && same_nocase(argv[i], Str8Lit("/c"))) {
            line_put(line, Str8Lit("/c \""));
            for (u32 k = i + 1; k < argc; k++) {
                if (k > i + 1)
                    line_put(line, Str8Lit(" "));
                line_put(line, argv[k]);
            }
            line_put(line, Str8Lit("\""));
            break;
        }
        quote_arg(line, a);
    }
    if (batch)
        line_put(line, Str8Lit("\""));
    return wide(arena, Str8(line->b, line->n));
}

typedef struct {
    HANDLE proc;
    DWORD pid;
    HANDLE in;  /* its stdin, ours to write (0: none) */
    HANDLE out; /* its stdout, ours to read (0: none) */
} Child;

typedef enum {
    Std_Null,
    Std_Pipe,
    Std_Ours,
    Std_Console /* of a console of its own (all three, with CREATE_NEW_CONSOLE) */
} StdHow;

internal HANDLE inheritable(HANDLE h) {
    HANDLE dup = 0;
    if (!h || h == INVALID_HANDLE_VALUE)
        return 0;
    if (!DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup, 0, TRUE, DUPLICATE_SAME_ACCESS))
        return 0;
    return dup;
}

internal HANDLE open_null(void) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), 0, TRUE };
    return CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0,
                       0);
}

/* Start a program. Only the three handles given to it are inherited, so a
 * run started alongside others does not hold their pipes open. job: it and
 * all that it starts are in it (0: in none of ours). */
internal b32 child_start(String8 *argv, u32 argc, String8 cwd, StdHow in_how, StdHow out_how, StdHow err_how,
                         DWORD flags, HANDLE job, Child *c) {
    MemZero(c, sizeof(*c));
    if (!argc)
        return b_false;
    ArenaTemp scratch = ScratchGet(0, 0);
    Arena *arena = scratch.arena;
    String8 program = OS_FindProgram(arena, argv[0]);
    if (!program.size) {
        ScratchRelease(scratch);
        return b_false;
    }
    wchar_t *line = command_line(arena, program, argv, argc);
    wchar_t *dir = cwd.size ? wide(arena, cwd) : 0;

    HANDLE std[3] = { 0 }, mine[3] = { 0 };
    StdHow how[3] = { in_how, out_how, err_how };
    DWORD ours[3] = { STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
    b32 ok = b_true;
    for (int i = 0; i < 3 && ok; i++) {
        if (how[i] == Std_Pipe) {
            HANDLE r, w;
            SECURITY_ATTRIBUTES sa = { sizeof(sa), 0, FALSE };
            if (!CreatePipe(&r, &w, &sa, 1 << 20)) {
                ok = b_false;
                break;
            }
            HANDLE theirs = i == 0 ? r : w;
            mine[i] = i == 0 ? w : r;
            SetHandleInformation(theirs, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
            std[i] = theirs;
        } else if (how[i] == Std_Ours) {
            std[i] = inheritable(GetStdHandle(ours[i]));
        }
        if (!std[i] && how[i] != Std_Console)
            std[i] = open_null();
    }

    /* the list of what it inherits, each once */
    HANDLE list[3];
    u32 nlist = 0;
    for (int i = 0; i < 3; i++) {
        b32 seen = b_false;
        for (u32 k = 0; k < nlist; k++)
            if (list[k] == std[i])
                seen = b_true;
        if (!seen && std[i] && std[i] != INVALID_HANDLE_VALUE)
            list[nlist++] = std[i];
    }
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(0, 1, 0, &attr_size);
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)ArenaPush(arena, attr_size);
    b32 have_attrs =
        ok && nlist && InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size) &&
        UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, list, nlist * sizeof(HANDLE), 0, 0);

    STARTUPINFOEXW si;
    MemZero(&si, sizeof(si));
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = in_how == Std_Console ? 0 : STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = std[0];
    si.StartupInfo.hStdOutput = std[1];
    si.StartupInfo.hStdError = std[2];
    si.lpAttributeList = have_attrs ? attrs : 0;
    PROCESS_INFORMATION pi;
    MemZero(&pi, sizeof(pi));
    if (job)
        flags |= CREATE_SUSPENDED; /* (it starts nothing before it is in there) */
    if (ok)
        ok = CreateProcessW(0, line, 0, 0, in_how != Std_Console,
                            flags | CREATE_UNICODE_ENVIRONMENT | (have_attrs ? EXTENDED_STARTUPINFO_PRESENT : 0), 0,
                            dir, &si.StartupInfo, &pi) != 0;
    if (have_attrs)
        DeleteProcThreadAttributeList(attrs);
    for (int i = 0; i < 3; i++)
        if (std[i] && std[i] != INVALID_HANDLE_VALUE) {
            b32 dup = b_false;
            for (int k = 0; k < i; k++)
                if (std[k] == std[i])
                    dup = b_true;
            if (!dup)
                CloseHandle(std[i]);
        }
    if (!ok) {
        for (int i = 0; i < 3; i++)
            if (mine[i])
                CloseHandle(mine[i]);
        ScratchRelease(scratch);
        return b_false;
    }
    if (job) {
        AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread);
    }
    CloseHandle(pi.hThread);
    c->proc = pi.hProcess;
    c->pid = pi.dwProcessId;
    c->in = mine[0];
    c->out = mine[1];
    ScratchRelease(scratch);
    return b_true;
}

internal i32 child_wait(Child *c) {
    DWORD code = 128;
    WaitForSingleObject(c->proc, INFINITE);
    GetExitCodeProcess(c->proc, &code);
    CloseHandle(c->proc);
    c->proc = 0;
    return (i32)code;
}

/* a run's two pipes, each served by a thread of its own so neither fills
 * while the other waits */
typedef struct {
    Child child;
    String8 input;
    Arena *arena;
    usize got;
    HANDLE threads[2];
} Run;

internal DWORD WINAPI run_feed(void *arg) {
    Run *r = (Run *)arg;
    write_handle(r->child.in, r->input);
    CloseHandle(r->child.in);
    r->child.in = 0;
    return 0;
}

internal DWORD WINAPI run_drain(void *arg) {
    Run *r = (Run *)arg;
    for (;;) {
        u8 *buf = (u8 *)ArenaPushPackedNoZero(r->arena, 65536, 1);
        DWORD n = 0;
        if (!ReadFile(r->child.out, buf, 65536, &n, 0) || !n) {
            ArenaPopTo(r->arena, ArenaPos(r->arena) - 65536);
            break;
        }
        ArenaPopTo(r->arena, ArenaPos(r->arena) - (65536 - (usize)n));
        r->got += n;
    }
    CloseHandle(r->child.out);
    r->child.out = 0;
    return 0;
}

/* start it, with its stdin fed and its stdout read on threads of their own */
internal b32 run_start(Run *r, String8 *argv, u32 argc, String8 cwd, b32 quiet, HANDLE job) {
    if (!child_start(argv, argc, cwd, Std_Pipe, Std_Pipe, quiet ? Std_Null : Std_Ours, CREATE_NO_WINDOW, job,
                     &r->child))
        return b_false;
    r->threads[0] = CreateThread(0, 0, run_feed, r, 0, 0);
    r->threads[1] = CreateThread(0, 0, run_drain, r, 0, 0);
    return b_true;
}

/* all of its input is fed and all it says is read: it has ended, or closed both */
internal void run_drained(Run *r) {
    for (int i = 0; i < 2; i++)
        if (r->threads[i]) {
            WaitForSingleObject(r->threads[i], INFINITE);
            CloseHandle(r->threads[i]);
        }
}

internal i32 run_finish(Run *r) {
    run_drained(r);
    return child_wait(&r->child);
}

/* A job that all of a family is in. It ends with its last handle, which is ours: also when we are ended ourselves */
internal HANDLE family_job(void) {
    HANDLE job = CreateJobObjectW(0, 0);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION how;
    MemZero(&how, sizeof(how));
    how.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job)
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &how, sizeof(how));
    return job;
}

/* over a start and its handle, so that nothing is started after its end; and once it is waited for, the handle is closed */
internal SRWLOCK g_running_lock = SRWLOCK_INIT;

void OS_RunEnd(OS_Running *who) {
    AcquireSRWLockExclusive(&g_running_lock);
    who->ended = b_true;
    if (who->sys && who->family)
        TerminateJobObject((HANDLE)who->sys, 1);
    else if (who->sys)
        TerminateProcess((HANDLE)who->sys, 1);
    ReleaseSRWLockExclusive(&g_running_lock);
}

String8 OS_Run(Arena *arena, String8 *argv, u32 argc, String8 cwd, String8 input, b32 quiet, i32 *exit_code) {
    OS_Running who = { 0 };
    return OS_RunOf(&who, arena, argv, argc, cwd, input, quiet, exit_code);
}

typedef struct {
    void (*work)(void *arg);
    void *arg;
} ThreadWork;

internal DWORD WINAPI thread_main(void *arg) {
    ThreadWork w = *(ThreadWork *)arg;
    free(arg);
    w.work(w.arg);
    ScratchThreadFree();
    return 0;
}

b32 OS_ThreadStart(void (*work)(void *arg), void *arg) {
    ThreadWork *w = (ThreadWork *)malloc(sizeof(*w));
    if (!w)
        return b_false;
    *w = (ThreadWork){ work, arg };
    HANDLE thread = CreateThread(0, MB(8), thread_main, w, 0, 0);
    if (!thread) {
        free(w);
        return b_false;
    }
    CloseHandle(thread);
    return b_true;
}

String8 OS_RunOf(OS_Running *who, Arena *arena, String8 *argv, u32 argc, String8 cwd, String8 input, b32 quiet,
                 i32 *exit_code) {
    *exit_code = 127;
    Run r;
    MemZero(&r, sizeof(r));
    r.input = input;
    r.arena = arena;
    u8 *base = (u8 *)ArenaPushPackedNoZero(arena, 0, 1);
    HANDLE job = who->family ? family_job() : 0;
    AcquireSRWLockExclusive(&g_running_lock);
    b32 started = !who->ended && run_start(&r, argv, argc, cwd, quiet, job);
    who->pid = started ? (i32)r.child.pid : 0;
    who->sys = !started ? 0 : who->family ? job : r.child.proc;
    ReleaseSRWLockExclusive(&g_running_lock);
    if (started)
        run_drained(&r);
    AcquireSRWLockExclusive(&g_running_lock);
    who->pid = 0;
    who->sys = 0;
    ReleaseSRWLockExclusive(&g_running_lock);
    if (!started) {
        if (job)
            CloseHandle(job);
        return Str8(0, 0);
    }
    *exit_code = child_wait(&r.child);
    if (job)
        CloseHandle(job); /* (what it left running in the background goes, too) */
    *(u8 *)ArenaPushPackedNoZero(arena, 1, 1) = 0;
    return Str8(base, r.got);
}

String8 OS_RunCapture(Arena *arena, String8 *argv, u32 argc, i32 *exit_code) {
    return OS_Run(arena, argv, argc, Str8(0, 0), Str8(0, 0), b_true, exit_code);
}

u32 OS_RunMany(String8 *argv, u32 argc, String8 cwd, b32 quiet, u32 n, String8 *inputs, String8 *outputs,
               Arena **arenas, i32 *codes) {
    ArenaTemp scratch = ScratchGet(0, 0);
    Run *runs = PushArray(scratch.arena, Run, n);
    b32 *started = PushArray(scratch.arena, b32, n);
    for (u32 i = 0; i < n; i++) {
        arenas[i] = ArenaAlloc(GB(4));
        runs[i].arena = arenas[i];
        runs[i].input = inputs[i];
        started[i] = run_start(&runs[i], argv, argc, cwd, quiet, 0);
    }
    u32 ok = 0;
    for (u32 i = 0; i < n; i++) {
        codes[i] = started[i] ? run_finish(&runs[i]) : 127;
        outputs[i] = Str8(arenas[i]->base, runs[i].got);
        if (codes[i] == 0)
            ok++;
    }
    ScratchRelease(scratch);
    return ok;
}

u32 OS_CpuCount(void) {
    DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return n < 1 ? 1 : (u32)n;
}

OS_Proc OS_ProcStart(String8 *argv, u32 argc, String8 cwd, b32 quiet) {
    OS_Proc proc = { 0 };
    Child c;
    if (!child_start(argv, argc, cwd, Std_Pipe, Std_Pipe, quiet ? Std_Null : Std_Ours, CREATE_NO_WINDOW, 0, &c))
        return proc;
    /* as the C library's descriptors, so asking reads and writes as on the others */
    proc.in = _open_osfhandle((intptr_t)c.in, _O_BINARY | _O_WRONLY);
    proc.out = _open_osfhandle((intptr_t)c.out, _O_BINARY | _O_RDONLY);
    proc.pid = (i32)c.pid;
    proc.sys = c.proc;
    return proc;
}

/* is there something to read, or is the other end closed (then this fails)? */
internal b32 pipe_ready(HANDLE pipe) {
    DWORD waiting = 0;
    return !PeekNamedPipe(pipe, 0, 0, 0, &waiting, 0) || waiting > 0;
}

/* reading nothing takes nothing out of a pipe, but comes back only when there is something, or its end */
internal DWORD WINAPI pipe_wait(void *pipe) {
    u8 none;
    DWORD n = 0;
    ReadFile((HANDLE)pipe, &none, 0, &n, 0);
    return 0;
}

/* A pipe made for plain reading can't be waited for with a time limit. So a thread reads, and this waits for the thread.
 * When the time is up its reading is ended: while one is under way, no other thread can as much as close the pipe. */
b32 OS_ReadWithin(i32 fd, u32 ms) {
    u64 until = OS_NowMs() + ms;
    HANDLE pipe = (HANDLE)_get_osfhandle(fd);
    for (;;) {
        if (pipe_ready(pipe))
            return b_true;
        u64 now = OS_NowMs();
        if (now >= until)
            return b_false;
        HANDLE reads = CreateThread(0, 65536, pipe_wait, pipe, STACK_SIZE_PARAM_IS_A_RESERVATION, 0);
        if (reads) {
            WaitForSingleObject(reads, (DWORD)(until - now));
            /* (again and again: it may not have begun to read when it is told to stop) */
            while (WaitForSingleObject(reads, 0) == WAIT_TIMEOUT) {
                CancelSynchronousIo(reads);
                WaitForSingleObject(reads, 1);
            }
            CloseHandle(reads);
        }
        if (OS_NowMs() < until && !pipe_ready(pipe))
            Sleep(5); /* no thread, or it came back for nothing: then by asking again and again */
    }
}

b32 OS_ReadWaits(i32 fd) {
    DWORD waiting = 0;
    HANDLE pipe = (HANDLE)_get_osfhandle(fd);
    return PeekNamedPipe(pipe, 0, 0, 0, &waiting, 0) && waiting > 0;
}

void OS_ProcKill(OS_Proc *proc) {
    if (proc->pid && proc->sys)
        TerminateProcess((HANDLE)proc->sys, 1);
}

i32 OS_ProcStop(OS_Proc *proc) {
    if (!proc->pid)
        return -1;
    _close(proc->in);
    _close(proc->out);
    DWORD code = (DWORD)-1;
    if (proc->sys) {
        /* told by its pipes closing; one that stays is ended */
        if (WaitForSingleObject((HANDLE)proc->sys, OS_STOP_MS) == WAIT_TIMEOUT)
            TerminateProcess((HANDLE)proc->sys, 128);
        WaitForSingleObject((HANDLE)proc->sys, INFINITE);
        GetExitCodeProcess((HANDLE)proc->sys, &code);
        CloseHandle((HANDLE)proc->sys);
    }
    proc->pid = 0;
    proc->sys = 0;
    return (i32)code;
}

/* Is it a program for the console (vim, nano)? Its header says so. A script (.cmd) says nothing: most that stand for
 * an editor only start one with a window, as code.cmd does */
internal b32 is_console_program(String8 path) {
    HANDLE h;
    WithWPath(p, path, h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0));
    if (h == INVALID_HANDLE_VALUE)
        return b_false;
    u8 head[4096];
    DWORD got = 0;
    ReadFile(h, head, sizeof(head), &got, 0);
    CloseHandle(h);
    if (got < 64 || head[0] != 'M' || head[1] != 'Z')
        return b_false;
    /* where the PE header is, and in it the subsystem: 2 windows, 3 the console */
    u32 at = head[60] | head[61] << 8 | head[62] << 16 | (u32)head[63] << 24;
    return at <= got && got - at >= 94 && head[at + 92] == IMAGE_SUBSYSTEM_WINDOWS_CUI && !head[at + 93];
}

b32 OS_Spawn(String8 *argv, u32 argc, String8 cwd) {
    Child c;
    ArenaTemp scratch = ScratchGet(0, 0);
    b32 console = argc && is_console_program(OS_FindProgram(scratch.arena, argv[0]));
    ScratchRelease(scratch);
    if (console) {
        /* an editor for the terminal gets one, to be seen and typed in */
        if (!child_start(argv, argc, cwd, Std_Console, Std_Console, Std_Console, CREATE_NEW_CONSOLE, 0, &c))
            return b_false;
        CloseHandle(c.proc);
        return b_true;
    }
    /* a console nobody sees, and not none: without one, each console program it starts in turn (a .cmd does) would
     * open a window for its own */
    if (!child_start(argv, argc, cwd, Std_Null, Std_Null, Std_Null, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, 0, &c))
        return b_false;
    CloseHandle(c.proc);
    return b_true;
}

/* one of the C library's three, opened as `name`, if what the program was given for it is no file and no pipe
 * (those stay: a test reads them) */
internal void std_open(FILE *f, int fd, DWORD which, char const *name) {
    HANDLE given = GetStdHandle(which);
    DWORD type = given && given != INVALID_HANDLE_VALUE ? GetFileType(given) : FILE_TYPE_UNKNOWN;
    if (type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE)
        return;
    if (!freopen(name, fd ? "w" : "r", f))
        return;
    if (_fileno(f) != fd)
        _dup2(_fileno(f), fd); /* what is written by number (OS_WriteAll) goes there too */
    SetStdHandle(which, (HANDLE)_get_osfhandle(fd));
    if (fd)
        setvbuf(f, 0, _IONBF, 0);
}

/* (There are no such signals: who logs out has the system end the programs, which asks none of those without a window) */
void OS_EndWaits(b32 on) {
    Unused(on);
}

b32 OS_EndAsked(void) {
    return b_false;
}

void OS_SecondSignalEnds(void) {
}

/* (another program's arguments and folder can't be had here in a plain way) */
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

u32 OS_ParentPid(void) {
    HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE)
        return 0;
    u32 parent = 0;
    PROCESSENTRY32W one = { .dwSize = sizeof(one) };
    for (BOOL more = Process32FirstW(all, &one); more && !parent; more = Process32NextW(all, &one))
        if (one.th32ProcessID == GetCurrentProcessId())
            parent = (u32)one.th32ParentProcessID;
    CloseHandle(all);
    return parent;
}

b32 OS_PidRuns(u32 pid) {
    HANDLE h = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : 0;
    if (!h)
        return pid && GetLastError() == ERROR_ACCESS_DENIED; /* there, and somebody else's */
    /* (one that has ended is found as long as anybody holds it) */
    b32 runs = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return runs;
}

void OS_PrintToTerminal(void) {
    /* without a terminal, from Explorer: to nowhere, but to something that can be written */
    b32 there = GetConsoleWindow() || AttachConsole(ATTACH_PARENT_PROCESS);
    std_open(stdin, 0, STD_INPUT_HANDLE, "NUL");
    std_open(stdout, 1, STD_OUTPUT_HANDLE, there ? "CONOUT$" : "NUL");
    std_open(stderr, 2, STD_ERROR_HANDLE, there ? "CONOUT$" : "NUL");
}

/* Windows has no exec: run it in this console, and end with its exit code */
void OS_Exec(String8 *argv, u32 argc) {
    Child c;
    if (!child_start(argv, argc, Str8(0, 0), Std_Ours, Std_Ours, Std_Ours, 0, 0, &c))
        return;
    ExitProcess((UINT)child_wait(&c));
}

/* ---- paths ---- */

b32 OS_MakeDirs(String8 path) {
    ArenaTemp scratch = ScratchGet(0, 0);
    String8 p = slashes_forward(Str8Copy(scratch.arena, path));
    /* the part that is not made: C:/ or //server/share/ */
    usize at = 0;
    if (p.size >= 2 && p.str[1] == ':')
        at = 3;
    else if (p.size >= 2 && p.str[0] == '/' && p.str[1] == '/') {
        u32 parts = 0;
        for (at = 2; at < p.size && parts < 2; at++)
            if (p.str[at] == '/')
                parts++;
    } else if (p.size && p.str[0] == '/')
        at = 1;
    b32 ok = b_true;
    for (usize i = at; i <= p.size; i++) {
        if (i < p.size && p.str[i] != '/')
            continue;
        if (i == 0)
            continue;
        wchar_t *w = wide(scratch.arena, Str8Prefix(p, i));
        if (!CreateDirectoryW(w, 0) && GetLastError() != ERROR_ALREADY_EXISTS)
            ok = b_false;
    }
    ScratchRelease(scratch);
    return ok;
}

b32 OS_Remove(String8 path) {
    ArenaTemp scratch = ScratchGet(0, 0);
    wchar_t *p = wide(scratch.arena, path);
    DWORD at = GetFileAttributesW(p);
    BOOL ok = at != INVALID_FILE_ATTRIBUTES && ((at & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(p) : DeleteFileW(p));
    ScratchRelease(scratch);
    return ok != 0;
}

b32 OS_Rename(String8 from, String8 to) {
    ArenaTemp scratch = ScratchGet(0, 0);
    BOOL ok = MoveFileExW(wide(scratch.arena, from), wide(scratch.arena, to), MOVEFILE_REPLACE_EXISTING);
    ScratchRelease(scratch);
    return ok != 0;
}

String8 OS_ExePath(Arena *arena) {
    wchar_t buf[32768];
    DWORD n = GetModuleFileNameW(0, buf, ArrayCount(buf));
    if (!n || n >= ArrayCount(buf))
        return Str8(0, 0);
    return from_wide(arena, buf, (int)n, b_true);
}

b32 OS_IsAbsolute(String8 p) {
    if (p.size >= 1 && (p.str[0] == '/' || p.str[0] == '\\'))
        return b_true;
    return p.size >= 3 && p.str[1] == ':' && (p.str[2] == '/' || p.str[2] == '\\');
}

/* the path with links followed and its case as the disk has it; empty if it does not exist */
String8 OS_RealPath(Arena *arena, String8 path) {
    HANDLE h;
    WithWPath(p, path,
              h = CreateFileW(p, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS, 0));
    if (h == INVALID_HANDLE_VALUE)
        return Str8(0, 0);
    wchar_t buf[32768];
    DWORD n = GetFinalPathNameByHandleW(h, buf, ArrayCount(buf), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    CloseHandle(h);
    if (!n || n >= ArrayCount(buf))
        return Str8(0, 0);
    String8 r = from_wide(arena, buf, (int)n, b_true);
    if (r.size >= 2 && r.str[0] == '/' && r.str[1] != '/')
        r = Str8Cat2(arena, Str8Lit("/"), r); /* \\?\UNC\srv came out as \srv */
    return r;
}

/* ---- shared libraries ---- */

internal char g_lib_error[256];

void *OS_LibOpen(String8 path) {
    HMODULE lib;
    WithWPath(p, path, lib = is_file(p) ? LoadLibraryExW(p, 0, LOAD_WITH_ALTERED_SEARCH_PATH) : 0);
    if (!lib) {
        DWORD e = GetLastError();
        if (!FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, 0, e, 0, g_lib_error,
                            sizeof(g_lib_error), 0))
            snprintf(g_lib_error, sizeof(g_lib_error), "error %lu", (unsigned long)e);
    }
    return (void *)lib;
}

void *OS_LibSymbol(void *lib, char const *name) {
    return lib ? (void *)GetProcAddress((HMODULE)lib, name) : 0;
}
char const *OS_LibError(void) {
    return g_lib_error[0] ? g_lib_error : "not found";
}

/* ---- the environment ---- */

/* OS_Env hands out strings that stay: each name's value is kept once, and
 * again when OS_SetEnv changes it */
typedef struct {
    char name[64];
    String8 value;
    b32 set;
} EnvSlot;
internal EnvSlot g_env[128];
internal u32 g_env_count;
internal Arena *g_env_arena;
internal SRWLOCK g_env_lock = SRWLOCK_INIT;

internal String8 env_read(char const *name) {
    wchar_t wname[64], buf[32767];
    MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, ArrayCount(wname));
    DWORD n = GetEnvironmentVariableW(wname, buf, ArrayCount(buf));
    if (!n || n >= ArrayCount(buf))
        return Str8(0, 0);
    if (!g_env_arena)
        g_env_arena = ArenaAlloc(MB(64));
    return from_wide(g_env_arena, buf, (int)n, b_false);
}

String8 OS_Env(char const *name) {
    if (strlen(name) >= sizeof(g_env[0].name))
        return Str8(0, 0);
    AcquireSRWLockExclusive(&g_env_lock);
    String8 v = Str8(0, 0);
    b32 found = b_false;
    for (u32 i = 0; i < g_env_count; i++)
        if (strcmp(g_env[i].name, name) == 0) {
            v = g_env[i].value;
            found = b_true;
            break;
        }
    if (!found) {
        v = env_read(name);
        /* HOME, which Windows calls USERPROFILE */
        if (!v.size && strcmp(name, "HOME") == 0) {
            v = slashes_forward(env_read("USERPROFILE"));
        }
        if (g_env_count < ArrayCount(g_env)) {
            EnvSlot *s = &g_env[g_env_count++];
            MemCopy(s->name, name, strlen(name) + 1);
            s->value = v;
        }
    }
    ReleaseSRWLockExclusive(&g_env_lock);
    return v;
}

void OS_SetEnv(char const *name, String8 value) {
    ArenaTemp scratch = ScratchGet(0, 0);
    SetEnvironmentVariableW(wide(scratch.arena, Str8C(name)), wide(scratch.arena, value));
    ScratchRelease(scratch);
    AcquireSRWLockExclusive(&g_env_lock);
    for (u32 i = 0; i < g_env_count; i++)
        if (strcmp(g_env[i].name, name) == 0) {
            g_env[i] = g_env[--g_env_count]; /* read again when asked */
            break;
        }
    ReleaseSRWLockExclusive(&g_env_lock);
}

String8 OS_UserDir(Arena *arena, OS_DirKind kind) {
    String8 dir = user_dir_chosen(arena, kind);
    if (!dir.size) {
        String8 set = OS_Env(kind == OS_Dir_Config ? "APPDATA" : "LOCALAPPDATA");
        if (OS_IsAbsolute(set))
            dir = Str8Copy(arena, set);
    }
    return slashes_forward(dir);
}

/* ---- time ---- */

u64 OS_UnixTime(void) {
    return (u64)time(0);
}
u64 OS_NowMs(void) {
    return (u64)GetTickCount64();
}

/* ---- watching: ReadDirectoryChangesW ----
 *
 * One watch on the directory all the others are in, with what is below it;
 * a change counts when the directory it happened in is one of those asked
 * for (so not dist/ or node_modules/), with the same rules as elsewhere:
 * names starting with a dot are not changes, except index and HEAD in .git. */

struct OS_Watch {
    HANDLE dir;
    OVERLAPPED ov;
    b32 pending;
    String8 root; /* with / between parts, no / at its end */
    Arena *arena;
    String8 *dirs; /* the directories asked for, relative to root, sorted, lower case */
    u32 count;
    DWORD buf[16384]; /* 64 KB, as the system wants it: aligned */
};

internal String8 lower_copy(Arena *arena, String8 s) {
    String8 r = Str8Copy(arena, s);
    for (usize i = 0; i < r.size; i++) {
        if (r.str[i] == '\\')
            r.str[i] = '/';
        else if (r.str[i] >= 'A' && r.str[i] <= 'Z')
            r.str[i] += 32;
    }
    return r;
}

internal void watch_arm(OS_Watch *w) {
    HANDLE ev = w->ov.hEvent;
    if (!ev)
        ev = CreateEventW(0, TRUE, FALSE, 0);
    MemZero(&w->ov, sizeof(w->ov));
    ResetEvent(ev);
    w->ov.hEvent = ev;
    w->pending = ReadDirectoryChangesW(w->dir, w->buf, sizeof(w->buf), TRUE,
                                       FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                           FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE,
                                       0, &w->ov, 0) != 0;
}

internal void watch_close(OS_Watch *w) {
    if (!w->dir)
        return;
    CancelIoEx(w->dir, &w->ov);
    DWORD n;
    if (w->pending)
        GetOverlappedResult(w->dir, &w->ov, &n, TRUE);
    CloseHandle(w->dir);
    w->dir = 0;
    w->pending = b_false;
    if (w->ov.hEvent) {
        CloseHandle(w->ov.hEvent);
        w->ov.hEvent = 0;
    }
}

OS_Watch *OS_WatchMake(void) {
    OS_Watch *w = (OS_Watch *)OS_MemReserve(sizeof(OS_Watch));
    OS_MemCommit(w, sizeof(OS_Watch));
    return w;
}

void OS_WatchFree(OS_Watch *w) {
    if (!w)
        return;
    watch_close(w);
    if (w->arena)
        ArenaRelease(w->arena);
    OS_MemRelease(w, sizeof(OS_Watch));
}

void OS_WatchDirs(OS_Watch *w, String8 *dirs, u32 count) {
    if (!w)
        return;
    watch_close(w);
    if (w->arena)
        ArenaRelease(w->arena);
    w->arena = ArenaAlloc(MB(256));
    w->count = 0;
    if (!count)
        return;
    /* the directory they are all in */
    String8 root = lower_copy(w->arena, dirs[0]);
    while (root.size > 1 && root.str[root.size - 1] == '/')
        root.size--;
    for (u32 i = 1; i < count; i++) {
        String8 d = lower_copy(w->arena, dirs[i]);
        usize n = 0, last = 0;
        while (n < root.size && n < d.size && root.str[n] == d.str[n]) {
            if (root.str[n] == '/')
                last = n;
            n++;
        }
        if (n == root.size && (n == d.size || d.str[n] == '/'))
            continue; /* d is in root */
        if (n == d.size && root.str[n] == '/') {
            root.size = n;
            continue;
        } /* root is in d */
        root.size = last;
    }
    if (root.size == 2 && root.str[1] == ':')
        root.size = 3; /* C: alone is "where C: is now"; C:/ */
    if (!root.size)
        return;
    w->root = root;
    w->dirs = PushArray(w->arena, String8, count);
    for (u32 i = 0; i < count; i++) {
        String8 d = lower_copy(w->arena, dirs[i]);
        while (d.size > root.size && d.str[d.size - 1] == '/')
            d.size--;
        String8 rel = Str8Skip(d, root.size);
        if (rel.size && rel.str[0] == '/')
            rel = Str8Skip(rel, 1);
        w->dirs[w->count++] = rel;
    }
    dirs_sort(w->dirs, w->count);
    ArenaTemp scratch = ScratchGet(&w->arena, 1);
    w->dir = CreateFileW(wide(scratch.arena, root), FILE_LIST_DIRECTORY,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, 0);
    ScratchRelease(scratch);
    if (w->dir == INVALID_HANDLE_VALUE) {
        w->dir = 0;
        return;
    }
    watch_arm(w);
}

i32 OS_WatchPoll(OS_Watch *w) {
    if (!w || !w->dir || !w->pending)
        return -1;
    b32 changed = b_false;
    for (;;) {
        DWORD n = 0;
        if (!GetOverlappedResult(w->dir, &w->ov, &n, FALSE)) {
            if (GetLastError() == ERROR_IO_INCOMPLETE)
                break;
            changed = b_true; /* it stopped: say so, and watch again */
            watch_arm(w);
            if (!w->pending)
                return -1;
            break;
        }
        if (n == 0)
            changed = b_true; /* too much at once: the system kept no list */
        ArenaTemp scratch = ScratchGet(&w->arena, 1);
        for (u8 *at = (u8 *)w->buf; n;) {
            FILE_NOTIFY_INFORMATION *ev = (FILE_NOTIFY_INFORMATION *)at;
            String8 rel = from_wide(scratch.arena, ev->FileName, (int)(ev->FileNameLength / sizeof(wchar_t)), b_true);
            String8 dir = lower_copy(scratch.arena, Str8PathDir(rel)); /* as the list of directories has them */
            if (dirs_have(w->dirs, w->count, dir) &&
                change_counts(Str8Match(Str8PathBase(dir), Str8Lit(".git")), Str8PathBase(rel)))
                changed = b_true;
            if (!ev->NextEntryOffset)
                break;
            at += ev->NextEntryOffset;
        }
        ScratchRelease(scratch);
        watch_arm(w);
        if (!w->pending)
            return -1;
    }
    return changed ? 1 : 0;
}

void OS_SleepMs(u32 ms) {
    Sleep(ms);
}
