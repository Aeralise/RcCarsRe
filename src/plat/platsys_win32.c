/* The platform layer's files, paths, time, environment and threads on Windows (new code, not in the original;
 * 2026-11-17; include\plat.h). Each function is the Win32 / CRT call it replaced at the call sites, with the same
 * arguments and results, so both Windows builds (Win32 and SDL3) behave exactly as before. */
#include <windows.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"

const char *volatile g_platStage = "start";     /* plat.h PLAT_STAGE (read only by the Linux crash handler) */

static void findCopy(const WIN32_FIND_DATAA *w, PLATFINDDATA *fd)
{
    fd->dwFileAttributes = w->dwFileAttributes;
    fd->ftLastWriteTime.dwLowDateTime = w->ftLastWriteTime.dwLowDateTime;
    fd->ftLastWriteTime.dwHighDateTime = w->ftLastWriteTime.dwHighDateTime;
    fd->nFileSizeLow = w->nFileSizeLow;
    memcpy(fd->cFileName, w->cFileName, sizeof(fd->cFileName));
}

unsigned platFileAttr(const char *path)
{
    return GetFileAttributesA(path);
}

void *platFindFirst(const char *mask, PLATFINDDATA *fd)
{
    WIN32_FIND_DATAA w;
    HANDLE h = FindFirstFileA(mask, &w);
    if (h == INVALID_HANDLE_VALUE)
        return PLAT_FIND_NONE;
    findCopy(&w, fd);
    return h;
}

int platFindNext(void *h, PLATFINDDATA *fd)
{
    WIN32_FIND_DATAA w;
    if (!FindNextFileA((HANDLE)h, &w))
        return 0;
    findCopy(&w, fd);
    return 1;
}

void platFindClose(void *h)
{
    FindClose((HANDLE)h);
}

int platCopyFile(const char *from, const char *to, int failIfExists)
{
    return CopyFileA(from, to, failIfExists ? TRUE : FALSE) != 0;
}

int platDeleteFile(const char *path)
{
    return DeleteFileA(path) != 0;
}

int platMoveReplace(const char *from, const char *to)
{
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) != 0;
}

int platMkdir(const char *path)
{
    return CreateDirectoryA(path, NULL) != 0;
}

int platRmdir(const char *path)
{
    return RemoveDirectoryA(path) != 0;
}

unsigned platFullPath(const char *path, char *out, unsigned size)
{
    return GetFullPathNameA(path, size, out, NULL);
}

unsigned platExePath(char *out, unsigned size)
{
    return GetModuleFileNameA(NULL, out, size);
}

FILE *platFopen(const char *path, const char *mode)
{
    return fopen(path, mode);
}

int platAccess(const char *path, int mode)
{
    return _access(path, mode);
}

unsigned platTickCount(void)
{
    return GetTickCount();
}

void platLocalTime(PLATTIME *t)
{
    SYSTEMTIME s;
    GetLocalTime(&s);
    t->wYear = s.wYear;
    t->wMonth = s.wMonth;
    t->wDayOfWeek = s.wDayOfWeek;
    t->wDay = s.wDay;
    t->wHour = s.wHour;
    t->wMinute = s.wMinute;
    t->wSecond = s.wSecond;
    t->wMilliseconds = s.wMilliseconds;
}

unsigned platGetEnv(const char *name, char *out, unsigned size)
{
    return GetEnvironmentVariableA(name, out, size);
}

void *platMutexCreate(void)
{
    CRITICAL_SECTION *c = (CRITICAL_SECTION *)malloc(sizeof(*c));
    if (c)
        InitializeCriticalSection(c);
    return c;
}

void platMutexLock(void *m)
{
    if (m)
        EnterCriticalSection((CRITICAL_SECTION *)m);
}

void platMutexUnlock(void *m)
{
    if (m)
        LeaveCriticalSection((CRITICAL_SECTION *)m);
}

void platMutexDestroy(void *m)
{
    if (m) {
        DeleteCriticalSection((CRITICAL_SECTION *)m);
        free(m);
    }
}

typedef struct THREADARG {
    unsigned (*fn)(void *);
    void *arg;
} THREADARG;

static DWORD WINAPI threadMain(LPVOID p)
{
    THREADARG a = *(THREADARG *)p;
    free(p);
    return a.fn(a.arg);
}

void *platThreadCreate(unsigned (*fn)(void *), void *arg)
{
    THREADARG *a = (THREADARG *)malloc(sizeof(*a));
    HANDLE h;
    if (!a)
        return NULL;
    a->fn = fn;
    a->arg = arg;
    h = CreateThread(NULL, 0, threadMain, a, 0, NULL);
    if (!h)
        free(a);
    return h;
}

void platThreadJoin(void *t)
{
    if (!t)
        return;
    WaitForSingleObject((HANDLE)t, INFINITE);
    CloseHandle((HANDLE)t);
}

void platSleep(unsigned ms)
{
    Sleep(ms);
}

void *platCondCreate(void)
{
    CONDITION_VARIABLE *c = (CONDITION_VARIABLE *)malloc(sizeof(*c));
    if (c)
        InitializeConditionVariable(c);
    return c;
}

void platCondWait(void *c, void *m)
{
    if (c && m)
        SleepConditionVariableCS((CONDITION_VARIABLE *)c, (CRITICAL_SECTION *)m, INFINITE);
}

void platCondWakeAll(void *c)
{
    if (c)
        WakeAllConditionVariable((CONDITION_VARIABLE *)c);
}

void platCondDestroy(void *c)
{
    free(c);                        /* (a condition variable needs no clean-up) */
}

int platCpuCount(void)
{
    DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);    /* (above 64: more than one group) */
    if (!n) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        n = si.dwNumberOfProcessors;
    }
    return n ? (int)n : 1;
}

unsigned long long platMemAvail(void)
{
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    return GlobalMemoryStatusEx(&ms) ? ms.ullAvailPhys : 0;
}

void platDebugString(const char *s)
{
    OutputDebugStringA(s);
}

unsigned platLastError(void)
{
    return GetLastError();
}

unsigned platTempDir(char *out, unsigned size)
{
    return GetTempPathA(size, out);
}

unsigned platProcessId(void)
{
    return GetCurrentProcessId();
}

int platUtf8ToCp(unsigned cp, const char *utf8, char *out, int size)
{
    WCHAR w[1024];
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, w, 1024);
    return n > 0 ? WideCharToMultiByte(cp, 0, w, -1, out, size, "?", NULL) : 0;
}

int platCpToUtf8(unsigned cp, const char *in, char *out, int size)
{
    WCHAR w[1024];
    int n = MultiByteToWideChar(cp, 0, in, -1, w, 1024);
    return n > 0 ? WideCharToMultiByte(CP_UTF8, 0, w, -1, out, size, NULL, NULL) : 0;
}


unsigned platGetCwd(char *out, unsigned size)
{
    return GetCurrentDirectoryA(size, out);
}

int platSetCwd(const char *dir)
{
    return SetCurrentDirectoryA(dir) != 0;
}
