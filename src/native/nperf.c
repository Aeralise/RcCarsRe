/* The frame-time recorder of the native renderer (RC_NATIVE_RENDER). New code, not in the original game; a test aid, off unless the
 * environment has RCCARSRE_FRAMELOG=1 (added 2026-12-29 for the loading and stutter work).
 *
 * - every frame over 12 ms or 3 x the median of the last 120 gets a log line "frame:": its game, present and drawing
 *   parts and what was made in it (shaders compiled, shader objects, textures, companions, meshes, level data: count,
 *   ms and the names of the dearest);
 * - a load's time line: "load:" lines in ms since gmLoadMap (gmload.c's steps, the bar's end, the first drawn race
 *   frame, the first of 60 frames in a row under 20 ms);
 * - RCCARSRE_FRAMELOG=2 also samples the main thread's stack every millisecond; at the exit the samples of the slow
 *   frames and of the loads go to <exe folder>\framelog_<pid>.txt as module + offset (tools\framelog.py names them from the
 *   linker's map). */
#define _WIN32_WINNT 0x0602
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "race.h"
#include "nperf.h"

#define NP_NAMES 6
#define NP_DEPTH 24
#define NP_SAMPLES 300000

int g_nperf;

typedef struct NPKIND { int n; double ms; struct { char name[72]; double ms; } top[NP_NAMES]; } NPKIND;
typedef struct NPSAMPLE { unsigned frame; unsigned char n; void *ip[NP_DEPTH]; } NPSAMPLE;
typedef struct NPSLOW { unsigned frame; float ms, at; } NPSLOW;

static const char *const s_kind[NP_N] = {"compiled", "shader objects", "textures", "companions", "meshes", "level data"};
static NPKIND s_now[NP_N];
static DWORD s_mainId;
static HANDLE s_mainThread, s_thread;
static volatile long s_frame, s_quit;
static double s_freq;
static float s_ring[120];
static int s_ringN, s_ringAt, s_sinceMed;
static float s_median;
static long long s_loadT0;
static int s_loading, s_smooth, s_first;
static double s_smoothAt;
static NPSAMPLE *s_smp;
static volatile long s_smpN;
static NPSLOW *s_slow;
static int s_slowN, s_slowCap;

long long nperfNow(void)
{
    return g_nperf ? platCounter() : 0;
}

static double msOf(long long t)
{
    return (double)t * 1000.0 / s_freq;
}

void nperfAdd(int kind, const char *name, long long t0)
{
    NPKIND *k;
    double ms;
    int i, at = -1;
    if (!g_nperf || !t0 || GetCurrentThreadId() != s_mainId)
        return;
    ms = msOf(platCounter() - t0);
    k = &s_now[kind];
    k->n++;
    k->ms += ms;
    for (i = 0; i < NP_NAMES; i++)
        if (at < 0 || k->top[i].ms < k->top[at].ms)
            at = i;
    if (ms > k->top[at].ms) {
        k->top[at].ms = ms;
        lstrcpynA(k->top[at].name, name ? name : "?", sizeof(k->top[at].name));
    }
}

static void raceSummary(void);

void nperfExit(const char *what)
{
    static long long t0, last;
    long long t = platCounter();
    if (!g_nperf)
        return;
    if (!what) {
        raceSummary();
        t0 = last = t;
    } else if (msOf(t - last) > 20.0)
        logMsg("exit: %7.0f ms, %.0f of them: %s", msOf(t - t0), msOf(t - last), what);
    last = t;
}

void nperfMark(const char *what)
{
    static const char *last;        /* (a step that takes many frames: its first one only) */
    if (g_nperf && s_loadT0 && what != last)
        logMsg("load: %7.0f ms %s", msOf(platCounter() - s_loadT0), what);
    last = what;
}

/* every frame of the race that runs (whole, and without the wait in Present), for its summary */
typedef struct NPRACE { float ms, own, at; } NPRACE;
static NPRACE *s_race;
static int s_raceN, s_raceCap;

static int cmpF(const void *a, const void *b);

static void raceAdd(double ms, double own, double at)
{
    if (s_raceN == s_raceCap) {
        int cap = s_raceCap ? s_raceCap * 2 : 16384;
        NPRACE *q = (NPRACE *)realloc(s_race, (size_t)cap * sizeof(NPRACE));
        if (!q)
            return;
        s_race = q;
        s_raceCap = cap;
    }
    s_race[s_raceN].ms = (float)ms;
    s_race[s_raceN].own = (float)own;
    s_race[s_raceN++].at = (float)at;
}

/* the race's frames from its first one on, and those after its first 3 s */
static void raceSummary(void)
{
    int part, i;
    float *t = s_raceN ? (float *)malloc((size_t)s_raceN * 2 * sizeof(float)) : NULL;
    for (part = 0; t && part < 2; part++) {
        float *o = t + s_raceN, worst = 0.0f, worstAt = 0.0f;
        int n, o12 = 0, o20 = 0;
        for (i = 0; i < s_raceN; i++) {
            NPRACE *f = &s_race[i];
            if (part && f->at < s_race[0].at + 3.0f)
                continue;
            o12 += f->ms > 12.0f;
            o20 += f->ms > 20.0f;
            if (f->ms > worst)
                worst = f->ms, worstAt = f->at;
        }
        for (i = n = 0; i < s_raceN; i++)
            if (!part || s_race[i].at >= s_race[0].at + 3.0f)
                t[n] = s_race[i].ms, o[n++] = s_race[i].own;
        if (n < 10)
            continue;
        qsort(t, (size_t)n, sizeof(float), cmpF);
        qsort(o, (size_t)n, sizeof(float), cmpF);
        logMsg("race frames (%s): %i; median %.2f, 99%% %.2f, 99.9%% %.2f, worst %.1f ms at %.1f s; over 12 ms %i, over 20 ms %i; "
               "own work: median %.2f, 99%% %.2f, worst %.1f ms", part ? "after 3 s" : "all", n, t[n / 2], t[n * 99 / 100],
               t[(int)(n * 0.999)], t[n - 1], worstAt, o12, o20, o[n / 2], o[n * 99 / 100], o[n - 1]);
    }
    free(t);
    s_raceN = 0;
}

void nperfLoadStart(const char *level)
{
    if (!g_nperf)
        return;
    raceSummary();
    s_loadT0 = platCounter();
    s_loading = 1;
    s_smooth = s_first = 0;
    logMsg("load:       0 ms %s", level);
}

/* one stack of the main thread: only its registers and the top of its stack are copied while it is suspended (no call
 * that could wait for a lock it holds), the copy is unwound after it runs again by the image's unwind data; an address
 * into the stack is turned into one into the copy after each step */
#define NP_STACK (64 * 1024)
static ULONG_PTR s_stackHigh;
static unsigned char *s_copy;

static void toCopy(CONTEXT *c, ULONG_PTR low, ULONG_PTR high)
{
    DWORD64 *r[] = {&c->Rsp, &c->Rbp, &c->Rbx, &c->Rsi, &c->Rdi, &c->R12, &c->R13, &c->R14, &c->R15};
    int i;
    for (i = 0; i < (int)(sizeof(r) / sizeof(r[0])); i++)
        if (*r[i] >= low && *r[i] < high)
            *r[i] = *r[i] - low + (ULONG_PTR)s_copy;
}

static void sample(void)
{
    CONTEXT c;
    NPSAMPLE *s;
    long at = s_smpN, frame;
    int n = 0;
    size_t len = 0;
    ULONG_PTR low = 0;
    if (at >= NP_SAMPLES)
        return;
    s = &s_smp[at];
    memset(&c, 0, sizeof(c));
    c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    if (SuspendThread(s_mainThread) == (DWORD)-1)
        return;
    if (GetThreadContext(s_mainThread, &c) && c.Rsp < s_stackHigh) {
        low = c.Rsp;
        len = s_stackHigh - low > NP_STACK ? NP_STACK : (size_t)(s_stackHigh - low);
        memcpy(s_copy, (void *)low, len);
    }
    frame = s_frame;
    ResumeThread(s_mainThread);
    if (!len)
        return;
    toCopy(&c, low, low + len);
    __try {
        while (n < NP_DEPTH && c.Rip && c.Rsp >= (ULONG_PTR)s_copy && c.Rsp + 64 < (ULONG_PTR)s_copy + len) {
            DWORD64 base = 0, est = 0;
            PVOID hd = NULL;
            PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, NULL);
            s->ip[n++] = (void *)c.Rip;
            if (!f) {
                c.Rip = *(DWORD64 *)c.Rsp;
                c.Rsp += 8;
            } else
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &hd, &est, NULL);
            toCopy(&c, low, low + len);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    s->frame = (unsigned)frame;
    s->n = (unsigned char)n;
    s_smpN = at + 1;
}

static DWORD WINAPI sampler(LPVOID arg)
{
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    while (!s_quit) {
        Sleep(1);
        sample();
    }
    return 0;
}

static void writeSamples(void)
{
    char path[MAX_PATH], *slash;
    FILE *f;
    long i;
    int k = 0, d;
    s_quit = 1;
    if (s_thread)
        WaitForSingleObject(s_thread, 1000);
    if (!s_smp || !GetModuleFileNameA(NULL, path, MAX_PATH) || !(slash = strrchr(path, '\\')))
        return;
    _snprintf(slash + 1, (size_t)(path + MAX_PATH - slash - 2), "framelog_%lu.txt", GetCurrentProcessId());
    if (!(f = fopen(path, "w")))
        return;
    for (k = 0; k < s_slowN; k++)
        fprintf(f, "F %u %.2f %.2f\n", s_slow[k].frame, s_slow[k].ms, s_slow[k].at);
    k = 0;
    for (i = 0; i < s_smpN; i++) {
        NPSAMPLE *s = &s_smp[i];
        while (k < s_slowN && s_slow[k].frame < s->frame)
            k++;
        if (k >= s_slowN)
            break;
        if (s_slow[k].frame != s->frame)
            continue;
        fprintf(f, "S %u", s->frame);
        for (d = 0; d < s->n; d++) {
            HMODULE m = NULL;
            char name[MAX_PATH], *b;
            if (!GetModuleHandleExA(6 /* FROM_ADDRESS | UNCHANGED_REFCOUNT */, (LPCSTR)s->ip[d], &m) || !m ||
                !GetModuleFileNameA(m, name, MAX_PATH)) {
                fprintf(f, " ?+0");
                continue;
            }
            b = strrchr(name, '\\');
            fprintf(f, " %s+%llx", m == GetModuleHandleA(NULL) ? "exe" : b ? b + 1 : name,
                    (unsigned long long)((char *)s->ip[d] - (char *)m));
        }
        fputc('\n', f);
    }
    fclose(f);
}

void nperfInit(void)
{
    char v[16];
    if (g_nperf || !platGetEnv("RCCARSRE_FRAMELOG", v, sizeof(v)) || atoi(v) < 1)
        return;
    s_freq = (double)platCounterFreq();
    s_mainId = GetCurrentThreadId();
    g_nperf = 1;
    if (platGetEnv("RCCARSRE_DEVLOAD", v, sizeof(v)) && atoi(v) > 0)
        g_devMode = 0;              /* (with -dev's commands, but the loading screen and the rest as a player has them) */
    logMsg("frame log: RCCARSRE_FRAMELOG: frames over 12 ms or 3 x the median are logged");
    platGetEnv("RCCARSRE_FRAMELOG", v, sizeof(v));
    {
        ULONG_PTR lo, hi;
        GetCurrentThreadStackLimits(&lo, &hi);
        s_stackHigh = hi;
    }
    if (atoi(v) >= 2 && (s_copy = (unsigned char *)malloc(NP_STACK)) != NULL && (s_smp = (NPSAMPLE *)malloc(NP_SAMPLES * sizeof(NPSAMPLE))) != NULL &&
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_mainThread,
                        THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0)) {
        timeBeginPeriod(1);
        s_thread = CreateThread(NULL, 0, sampler, NULL, 0, NULL);
        atexit(writeSamples);
    }
}

static int cmpF(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

void nperfFrame(long long a, long long b, long long c, long long d)
{
    double ms;
    int i, j, slow;
    if (!g_nperf)
        return;
    ms = msOf(d - a);
    s_ring[s_ringAt] = (float)ms;
    s_ringAt = (s_ringAt + 1) % 120;
    if (s_ringN < 120)
        s_ringN++;
    if (++s_sinceMed >= 30) {
        float t[120];
        memcpy(t, s_ring, sizeof(t));
        qsort(t, (size_t)s_ringN, sizeof(float), cmpF);
        s_median = t[s_ringN / 2];
        s_sinceMed = 0;
    }
    /* (the menus and the loading run at 60 fps by modernPace, whose wait is not in these times) */
    if (!s_loadT0) {                /* (the start and the menus: not asked about) */
        memset(s_now, 0, sizeof(s_now));
        InterlockedIncrement(&s_frame);
        return;
    }
    slow = (s_loading && !gmRaceScreen()) ? ms > 25.0 : ms > 12.0 || (s_median > 0.0f && ms > 3.0 && ms > 3.0 * s_median);
    if (slow) {
        char line[900];
        int n = 0;
        line[0] = 0;
        for (i = 0; i < NP_N; i++) {
            NPKIND *k = &s_now[i];
            if (!k->n || n > (int)sizeof(line) - 500)
                continue;
            n += _snprintf(line + n, sizeof(line) - (size_t)n - 1, "; %s %i in %.1f ms (", s_kind[i], k->n, k->ms);
            for (j = 0; j < NP_NAMES; j++)
                if (k->top[j].ms > 0.3)
                    n += _snprintf(line + n, sizeof(line) - (size_t)n - 1, "%s %.1f, ", k->top[j].name, k->top[j].ms);
            n += _snprintf(line + n, sizeof(line) - (size_t)n - 1, ")");
        }
        line[sizeof(line) - 1] = 0;
        logMsg("frame: %li at %.2f s%s: %.1f ms (median %.1f; game %.1f, present %.1f, drawing %.1f)%s", s_frame,
               s_loadT0 ? msOf(d - s_loadT0) / 1000.0 : 0.0, s_loading ? " loading" : "", ms, (double)s_median, msOf(b - a),
               msOf(c - b), msOf(d - c), line);
        if (s_slowN == s_slowCap) {
            int cap = s_slowCap ? s_slowCap * 2 : 1024;
            NPSLOW *q = (NPSLOW *)realloc(s_slow, (size_t)cap * sizeof(NPSLOW));
            if (q) {
                s_slow = q;
                s_slowCap = cap;
            }
        }
        if (s_slowN < s_slowCap) {
            s_slow[s_slowN].frame = (unsigned)s_frame;
            s_slow[s_slowN].ms = (float)ms;
            s_slow[s_slowN++].at = s_loadT0 ? (float)(msOf(d - s_loadT0) / 1000.0) : 0.0f;
        }
    }
    if (s_loading && gmRaceScreen()) {
        if (!s_first++)
            nperfMark("the first race frame is drawn");
        if (ms >= 20.0)
            s_smooth = 0;
        else if (!s_smooth++)
            s_smoothAt = msOf(a - s_loadT0);
        if (s_smooth >= 60) {
            logMsg("load: %7.0f ms the first of 60 frames in a row under 20 ms", s_smoothAt);
            s_loading = 0;
        }
    }
    if (s_first && gmRaceScreen())
        raceAdd(ms, ms - msOf(c - b), msOf(d - s_loadT0) / 1000.0);
    else if (s_raceN && !gmRaceScreen())
        raceSummary();
    memset(s_now, 0, sizeof(s_now));
    InterlockedIncrement(&s_frame);
}
