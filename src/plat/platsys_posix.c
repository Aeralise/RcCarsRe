/* The platform layer's files, paths, time, environment and threads on Linux (new code, not in the original;
 * 2026-11-17; include\plat.h). The game keeps Windows paths inside (backslashes, any letter case); here they become
 * POSIX paths: '\' -> '/', and every part of the path that does not exist with its exact name is looked up
 * case-insensitively in its folder (the DVD and Steam data are mixed case, ext4 is case-sensitive). A part that is
 * not found at all keeps its name (a file about to be created). The exe's path is returned with backslashes, so the
 * game's own path code (strrchr '\\' ...) works unchanged. Not compiled into the Windows builds. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <iconv.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <SDL3/SDL.h>
#include "plat.h"
#include "sha256.h"
#include "pathfold.h"

#undef fopen                        /* (compat\linux\msvc.h maps the game's fopen / _access to the functions here) */
#undef _access

#define PATHMAX 1024

unsigned g_rcreRandSeed = 1;        /* compat\linux\msvc.h: the MSVC CRT's rand() state (its start value is 1) */
const char *volatile g_platStage = "start";     /* plat.h PLAT_STAGE: the last breadcrumb (crash_posix.c logs it) */

/* the file system for pathfold.c: stat and readdir */
static int fsExists(void *user, const char *path)
{
    struct stat st;
    (void)user;
    return !stat(path, &st);
}

static int fsList(void *user, const char *dir, int (*fn)(void *ctx, const char *name), void *ctx)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    (void)user;
    if (!d)
        return 0;
    while ((e = readdir(d)) != NULL)
        if (fn(ctx, e->d_name))
            break;
    closedir(d);
    return 1;
}

/* the game's path -> a POSIX path whose parts exist with their real letter case (as far as they exist): pathfold.c */
static void resolve(const char *in, char *out, size_t size)
{
    static const PATHFOLDFS fs = {NULL, fsExists, fsList};
    pathFold(in, out, size, &fs);
}

unsigned platFileAttr(const char *path)
{
    char p[PATHMAX];
    struct stat st;
    resolve(path, p, sizeof(p));
    if (stat(p, &st))
        return PLAT_ATTR_NONE;
    return S_ISDIR(st.st_mode) ? PLAT_ATTR_DIR : 0x20u;     /* FILE_ATTRIBUTE_ARCHIVE, as Windows reports files */
}

typedef struct FINDH {
    DIR *d;
    char dir[PATHMAX], pattern[260];
} FINDH;

static int findFill(FINDH *h, PLATFINDDATA *fd)
{
    struct dirent *e;
    while ((e = readdir(h->d)) != NULL) {
        char full[PATHMAX];
        struct stat st;
        unsigned long long ft;
        if (fnmatch(h->pattern, e->d_name, FNM_CASEFOLD))
            continue;
        snprintf(full, sizeof(full), "%s/%s", h->dir, e->d_name);
        if (stat(full, &st))
            continue;
        fd->dwFileAttributes = S_ISDIR(st.st_mode) ? PLAT_ATTR_DIR : 0x20u;
        fd->nFileSizeLow = (uint32_t)st.st_size;
        ft = ((unsigned long long)st.st_mtim.tv_sec + 11644473600ull) * 10000000ull +
             (unsigned long long)st.st_mtim.tv_nsec / 100;
        fd->ftLastWriteTime.dwLowDateTime = (uint32_t)ft;
        fd->ftLastWriteTime.dwHighDateTime = (uint32_t)(ft >> 32);
        snprintf(fd->cFileName, sizeof(fd->cFileName), "%s", e->d_name);
        return 1;
    }
    return 0;
}

void *platFindFirst(const char *mask, PLATFINDDATA *fd)
{
    char m[PATHMAX], *slash;
    FINDH *h = (FINDH *)calloc(1, sizeof(*h));
    size_t n;
    if (!h)
        return PLAT_FIND_NONE;
    snprintf(m, sizeof(m), "%s", mask);
    for (n = 0; m[n]; n++)
        if (m[n] == '\\')
            m[n] = '/';
    slash = strrchr(m, '/');
    if (slash) {
        *slash = 0;
        resolve(m[0] ? m : "/", h->dir, sizeof(h->dir));
        snprintf(h->pattern, sizeof(h->pattern), "%s", slash + 1);
    } else {
        snprintf(h->dir, sizeof(h->dir), ".");
        snprintf(h->pattern, sizeof(h->pattern), "%s", m);
    }
    n = strlen(h->pattern);
    if (n >= 3 && !strcmp(h->pattern + n - 3, "*.*"))
        h->pattern[n - 2] = 0;      /* Windows' "*.*" matches names without a dot too */
    h->d = opendir(h->dir);
    if (!h->d || !findFill(h, fd)) {
        if (h->d)
            closedir(h->d);
        free(h);
        return PLAT_FIND_NONE;
    }
    return h;
}

int platFindNext(void *hp, PLATFINDDATA *fd)
{
    FINDH *h = (FINDH *)hp;
    return h && h != PLAT_FIND_NONE && findFill(h, fd);
}

void platFindClose(void *hp)
{
    FINDH *h = (FINDH *)hp;
    if (!h || h == PLAT_FIND_NONE)
        return;
    closedir(h->d);
    free(h);
}

int platCopyFile(const char *from, const char *to, int failIfExists)
{
    char a[PATHMAX], b[PATHMAX], buf[65536];
    FILE *in, *out;
    size_t n;
    int ok = 1;
    resolve(from, a, sizeof(a));
    resolve(to, b, sizeof(b));
    if (failIfExists && !access(b, F_OK))
        return 0;
    if (!(in = fopen(a, "rb")))
        return 0;
    if (!(out = fopen(b, "wb"))) {
        fclose(in);
        return 0;
    }
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) {
            ok = 0;
            break;
        }
    fclose(in);
    if (fclose(out))
        ok = 0;
    return ok;
}

int platDeleteFile(const char *path)
{
    char p[PATHMAX];
    resolve(path, p, sizeof(p));
    return !unlink(p);
}

int platMoveReplace(const char *from, const char *to)
{
    char a[PATHMAX], b[PATHMAX];
    resolve(from, a, sizeof(a));
    resolve(to, b, sizeof(b));
    return !rename(a, b);
}

int platMkdir(const char *path)
{
    char p[PATHMAX];
    resolve(path, p, sizeof(p));
    return !mkdir(p, 0755);
}

int platRmdir(const char *path)
{
    char p[PATHMAX];
    resolve(path, p, sizeof(p));
    return !rmdir(p);
}

/* GetFullPathNameA: absolute (the working directory in front), "." and ".." folded, backslashes */
unsigned platFullPath(const char *path, char *out, unsigned size)
{
    char tmp[PATHMAX], res[PATHMAX], *part, *save = NULL;
    size_t n;
    if (path[0] == '/' || path[0] == '\\')
        snprintf(tmp, sizeof(tmp), "%s", path);
    else {
        char cwd[PATHMAX];
        if (!getcwd(cwd, sizeof(cwd)))
            return 0;
        snprintf(tmp, sizeof(tmp), "%s/%s", cwd, path);
    }
    for (n = 0; tmp[n]; n++)
        if (tmp[n] == '\\')
            tmp[n] = '/';
    res[0] = 0;
    for (part = strtok_r(tmp, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
        if (!strcmp(part, "."))
            continue;
        if (!strcmp(part, "..")) {
            char *s = strrchr(res, '\\');
            if (s)
                *s = 0;
            continue;
        }
        n = strlen(res);
        snprintf(res + n, sizeof(res) - n, "\\%s", part);
    }
    n = strlen(path);
    if (n && (path[n - 1] == '\\' || path[n - 1] == '/'))
        snprintf(res + strlen(res), sizeof(res) - strlen(res), "\\");
    if (!res[0])
        snprintf(res, sizeof(res), "\\");
    if (strlen(res) + 1 > size)
        return (unsigned)strlen(res) + 1;
    snprintf(out, size, "%s", res);
    return (unsigned)strlen(res);
}

unsigned platExePath(char *out, unsigned size)
{
    ssize_t n;
    unsigned i;
    if (!size)
        return 0;
    n = readlink("/proc/self/exe", out, size - 1);
    if (n <= 0)
        return 0;
    out[n] = 0;
    for (i = 0; i < (unsigned)n; i++)
        if (out[i] == '/')
            out[i] = '\\';
    return (unsigned)n;
}

FILE *platFopen(const char *path, const char *mode)
{
    char p[PATHMAX];
    resolve(path, p, sizeof(p));
    return fopen(p, mode);
}

int platAccess(const char *path, int mode)
{
    char p[PATHMAX];
    resolve(path, p, sizeof(p));
    return access(p, mode);
}

unsigned platTickCount(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned)((unsigned long long)t.tv_sec * 1000ull + (unsigned long long)t.tv_nsec / 1000000ull);
}

void platLocalTime(PLATTIME *t)
{
    struct timespec ts;
    struct tm tm;
    clock_gettime(CLOCK_REALTIME, &ts);
    localtime_r(&ts.tv_sec, &tm);
    t->wYear = (uint16_t)(tm.tm_year + 1900);
    t->wMonth = (uint16_t)(tm.tm_mon + 1);
    t->wDayOfWeek = (uint16_t)tm.tm_wday;
    t->wDay = (uint16_t)tm.tm_mday;
    t->wHour = (uint16_t)tm.tm_hour;
    t->wMinute = (uint16_t)tm.tm_min;
    t->wSecond = (uint16_t)tm.tm_sec;
    t->wMilliseconds = (uint16_t)(ts.tv_nsec / 1000000);
}

unsigned platGetEnv(const char *name, char *out, unsigned size)
{
    const char *v = getenv(name);
    size_t n;
    if (!v)
        return 0;
    n = strlen(v);
    if (n + 1 > size)
        return (unsigned)n + 1;     /* (GetEnvironmentVariableA: the size needed) */
    memcpy(out, v, n + 1);
    return (unsigned)n;
}

void *platMutexCreate(void)
{
    pthread_mutex_t *m = (pthread_mutex_t *)malloc(sizeof(*m));
    pthread_mutexattr_t a;
    if (!m)
        return NULL;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);    /* (a CRITICAL_SECTION is recursive) */
    pthread_mutex_init(m, &a);
    pthread_mutexattr_destroy(&a);
    return m;
}

void platMutexLock(void *m)
{
    if (m)
        pthread_mutex_lock((pthread_mutex_t *)m);
}

void platMutexUnlock(void *m)
{
    if (m)
        pthread_mutex_unlock((pthread_mutex_t *)m);
}

void platMutexDestroy(void *m)
{
    if (m) {
        pthread_mutex_destroy((pthread_mutex_t *)m);
        free(m);
    }
}

typedef struct THREADARG {
    unsigned (*fn)(void *);
    void *arg;
    pthread_t t;
} THREADARG;

static void *threadMain(void *p)
{
    THREADARG *a = (THREADARG *)p;
    a->fn(a->arg);
    return NULL;
}

void *platThreadCreate(unsigned (*fn)(void *), void *arg)
{
    THREADARG *a = (THREADARG *)malloc(sizeof(*a));
    if (!a)
        return NULL;
    a->fn = fn;
    a->arg = arg;
    if (pthread_create(&a->t, NULL, threadMain, a)) {
        free(a);
        return NULL;
    }
    return a;
}

void platThreadJoin(void *t)
{
    THREADARG *a = (THREADARG *)t;
    if (!a)
        return;
    pthread_join(a->t, NULL);
    free(a);
}

void platSleep(unsigned ms)
{
    struct timespec t;
    t.tv_sec = ms / 1000;
    t.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&t, NULL);
}

void *platCondCreate(void)
{
    pthread_cond_t *c = (pthread_cond_t *)malloc(sizeof(*c));
    if (c && pthread_cond_init(c, NULL)) {
        free(c);
        c = NULL;
    }
    return c;
}

void platCondWait(void *c, void *m)
{
    if (c && m)                     /* (the recursive mutex must be locked exactly once) */
        pthread_cond_wait((pthread_cond_t *)c, (pthread_mutex_t *)m);
}

void platCondWakeAll(void *c)
{
    if (c)
        pthread_cond_broadcast((pthread_cond_t *)c);
}

void platCondDestroy(void *c)
{
    if (c) {
        pthread_cond_destroy((pthread_cond_t *)c);
        free(c);
    }
}

int platCpuCount(void)
{
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
}

unsigned long long platMemAvail(void)
{
    long pages = sysconf(_SC_AVPHYS_PAGES), size = sysconf(_SC_PAGESIZE);
    return pages > 0 && size > 0 ? (unsigned long long)pages * (unsigned long long)size : 0;
}

void platDebugString(const char *s)
{
    (void)s;                        /* (the log file has every line) */
}

unsigned platLastError(void)
{
    return (unsigned)errno;
}

unsigned platTempDir(char *out, unsigned size)
{
    const char *t = getenv("TMPDIR");
    unsigned i, n;
    if (!t || !*t)
        t = "/tmp";
    n = (unsigned)snprintf(out, size, "%s/", t);
    if (n >= size)
        return 0;
    for (i = 0; i < n; i++)         /* (the game's paths use backslashes) */
        if (out[i] == '/')
            out[i] = '\\';
    return n;
}

unsigned platProcessId(void)
{
    return (unsigned)getpid();
}

/* one code point of UTF-8 (strict, as MB_ERR_INVALID_CHARS): its length, 0 when invalid */
static int utf8Next(const unsigned char *s, unsigned *cp)
{
    int n, i;
    if (s[0] < 0x80) {
        *cp = s[0];
        return 1;
    }
    if (s[0] >= 0xc2 && s[0] < 0xe0)
        n = 2, *cp = s[0] & 0x1f;
    else if (s[0] >= 0xe0 && s[0] < 0xf0)
        n = 3, *cp = s[0] & 0x0f;
    else if (s[0] >= 0xf0 && s[0] < 0xf5)
        n = 4, *cp = s[0] & 0x07;
    else
        return 0;
    for (i = 1; i < n; i++) {
        if ((s[i] & 0xc0) != 0x80)
            return 0;
        *cp = *cp << 6 | (s[i] & 0x3f);
    }
    if ((n == 3 && *cp < 0x800) || (n == 4 && (*cp < 0x10000 || *cp > 0x10ffff)) || (*cp >= 0xd800 && *cp < 0xe000))
        return 0;
    return n;
}

int platUtf8ToCp(unsigned cp, const char *utf8, char *out, int size)
{
    char name[16];
    iconv_t ic;
    const unsigned char *s = (const unsigned char *)utf8;
    int o = 0;
    snprintf(name, sizeof(name), "CP%u", cp);
    ic = iconv_open(name, "UTF-32LE");
    if (ic == (iconv_t)-1)
        return 0;
    while (*s && o < size - 1) {
        unsigned c, k;
        unsigned char in4[4];
        char one[8], *ip = (char *)in4, *op = one;
        size_t il = 4, ol = sizeof(one);
        if (!(k = (unsigned)utf8Next(s, &c))) {
            iconv_close(ic);
            return 0;               /* (not UTF-8) */
        }
        s += k;
        in4[0] = (unsigned char)c, in4[1] = (unsigned char)(c >> 8), in4[2] = (unsigned char)(c >> 16), in4[3] = 0;
        if (iconv(ic, &ip, &il, &op, &ol) == (size_t)-1 || op != one + 1)
            out[o++] = '?';         /* (Windows' default character) */
        else
            out[o++] = one[0];
    }
    iconv_close(ic);
    if (*s)
        return 0;                   /* (WideCharToMultiByte fails when the buffer is too small) */
    out[o] = 0;
    return o + 1;
}

int platCpToUtf8(unsigned cp, const char *in, char *out, int size)
{
    char name[16], *ip = (char *)in, *op = out;
    size_t il = strlen(in) + 1, ol = (size_t)size;
    iconv_t ic;
    snprintf(name, sizeof(name), "CP%u", cp);
    ic = iconv_open("UTF-8", name);
    if (ic == (iconv_t)-1)
        return 0;
    if (iconv(ic, &ip, &il, &op, &ol) == (size_t)-1) {
        iconv_close(ic);
        return 0;
    }
    iconv_close(ic);
    return (int)(op - out);
}

/* ---- the display (SDL3: the Linux build always has it; video is started here when the window is not made yet) */
static int videoUp(void)
{
    return SDL_WasInit(SDL_INIT_VIDEO) || SDL_InitSubSystem(SDL_INIT_VIDEO);
}

void platMonitorRect(int *left, int *top, int *right, int *bottom)
{
    SDL_Rect r;
    if (videoUp() && SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r)) {
        *left = r.x, *top = r.y, *right = r.x + r.w, *bottom = r.y + r.h;
        return;
    }
    *left = *top = 0, *right = 1280, *bottom = 800;     /* (the Steam Deck's screen) */
}

int platWindowDpi(void *hwnd)
{
    float s = 1.0f;
    SDL_Window *w = (SDL_Window *)platSdlWindow();
    (void)hwnd;
    if (videoUp())
        s = w ? SDL_GetWindowDisplayScale(w) : SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    return s > 0.0f ? (int)(s * 96.0f + 0.5f) : 96;
}

int platDisplayMode(int index, int *w, int *h, int *bpp, int *hz)
{
    const SDL_DisplayMode *m = NULL;
    SDL_DisplayMode **list;
    int n = 0;
    if (!videoUp())
        return 0;
    if (index < 0)
        m = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    else {
        list = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), &n);
        if (list && index < n) {
            static SDL_DisplayMode copy;
            copy = *list[index];
            m = &copy;
        }
        SDL_free(list);
    }
    if (!m)
        return 0;
    *w = m->w;
    *h = m->h;
    *bpp = (int)SDL_BITSPERPIXEL(m->format) >= 24 ? 32 : 16;
    *hz = (int)(m->refresh_rate + 0.5f);
    return 1;
}

void platErrorBoxGame(const char *text)
{
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Error", text, (SDL_Window *)platSdlWindow());
}

/* ---- the network ids' system data ---- */
int platSha256(const void *data, unsigned size, unsigned char out[32])
{
    sha256(data, size, out);
    return 1;
}

void platRandom(void *out, unsigned size)
{
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f || fread(out, 1, size, f) != size)
        memset(out, 0, size);       /* (the caller mixes in the clock) */
    if (f)
        fclose(f);
}

static int macCompare(const void *a, const void *b)
{
    return memcmp(a, b, 6);
}

/* the adapters of /sys/class/net with a device behind them (physical; not lo, bridges, tunnels, VPNs) and a
 * universally administered MAC, as the Windows filter */
int platPhysicalMacs(unsigned char macs[][6], int max)
{
    DIR *d = opendir("/sys/class/net");
    struct dirent *e;
    int n = 0;
    if (!d)
        return 0;
    while ((e = readdir(d)) != NULL && n < max) {
        char p[PATHMAX], line[64];
        unsigned m[6];
        struct stat st;
        FILE *f;
        if (e->d_name[0] == '.')
            continue;
        snprintf(p, sizeof(p), "/sys/class/net/%s/device", e->d_name);
        if (stat(p, &st))
            continue;
        snprintf(p, sizeof(p), "/sys/class/net/%s/address", e->d_name);
        if (!(f = fopen(p, "rb")))
            continue;
        if (fgets(line, sizeof(line), f) &&
            sscanf(line, "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6 && !(m[0] & 2)) {
            int k;
            for (k = 0; k < 6; k++)
                macs[n][k] = (unsigned char)m[k];
            n++;
        }
        fclose(f);
    }
    closedir(d);
    qsort(macs, (size_t)n, 6, macCompare);
    return n;
}

unsigned platSystemVolumeSerial(void)
{
    return 0;                       /* (no such serial on Linux; the machine id carries the machine) */
}

int platMachineGuid(char *out, int size)
{
    FILE *f = fopen("/etc/machine-id", "rb");
    out[0] = 0;
    if (f) {
        if (fgets(out, size, f))
            out[strcspn(out, "\r\n")] = 0;
        fclose(f);
    }
    return out[0] != 0;
}

unsigned platGetCwd(char *out, unsigned size)
{
    unsigned i, n;
    if (!getcwd(out, size))
        return 0;
    n = (unsigned)strlen(out);
    for (i = 0; i < n; i++)         /* (the game's paths use backslashes) */
        if (out[i] == '/')
            out[i] = '\\';
    return n;
}

int platSetCwd(const char *dir)
{
    char p[PATHMAX];
    resolve(dir, p, sizeof(p));
    return !chdir(p);
}
