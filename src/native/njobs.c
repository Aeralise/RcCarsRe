/* The worker threads of the native renderer's loading (RC_NATIVE_RENDER). New code, not in the original game (2026-12-29).
 * One pool for everything that need not be done on the main thread: two queues in the order of their coming, the high
 * one first. At least two logical processors stay free (the main thread's and one for the sound, the driver, the rest of the
 * PC). A background job runs at the lowest usual priority. Nothing here touches the immediate context: jobs may use the
 * device only (it is free-threaded). */
#include <windows.h>
#include <stdlib.h>
#include "gm.h"
#include "plat.h"
#include "njobs.h"

typedef struct NJOB { struct NJOB *next; NJGROUP *g; NJOBFN fn; void *arg; } NJOB;

#define NJ_MAX 24
static CRITICAL_SECTION s_cs;
static CONDITION_VARIABLE s_work, s_doneCv;
static NJOB *s_head[2], *s_tail[2];
static int s_made, s_n, s_lowRun, s_run, s_race;
static int s_left;

/* the processor's cores (0 not known): two shader compilers on one core are slower together than one after the other (24 shaders:
 * 9.3 s with 12 threads on 12 cores / 24 logical processors, 11.4 s with 16) */
static int coreCount(void)
{
    DWORD len = 0;
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION *p;
    int i, n = 0;
    GetLogicalProcessorInformation(NULL, &len);
    if (!len || !(p = (SYSTEM_LOGICAL_PROCESSOR_INFORMATION *)malloc(len)))
        return 0;
    if (GetLogicalProcessorInformation(p, &len))
        for (i = 0; i < (int)(len / sizeof(*p)); i++)
            n += p[i].Relationship == RelationProcessorCore;
    free(p);
    return n;
}

int njobsThreads(void)
{
    int n = platCpuCount() - 2, c = coreCount();
    if (c > 0 && n > c)
        n = c;
    return n < 1 ? 1 : n > NJ_MAX ? NJ_MAX : n;
}

/* (locked) the next job this thread may start: 0 none */
/* (the background leaves a quarter of the threads to what is waited for) */
static NJOB *take(int highOnly, int *prio)
{
    int k;
    for (k = 0; k < (highOnly ? 1 : 2); k++) {
        NJOB *j = s_head[k];
        if (!j || (k && s_lowRun >= (s_race ? 2 : s_n - s_n / 4)))
            continue;
        s_head[k] = j->next;
        if (!s_head[k])
            s_tail[k] = NULL;
        *prio = k;
        s_run++;
        s_lowRun += k;
        return j;
    }
    return NULL;
}

/* (locked, left and entered again) */
static void run(NJOB *j, int prio)
{
    LeaveCriticalSection(&s_cs);
    j->fn(j->arg);
    EnterCriticalSection(&s_cs);
    s_run--;
    s_lowRun -= prio;
    if (j->g)
        j->g->left--;
    free(j);
    WakeAllConditionVariable(&s_doneCv);
    if (prio && s_head[1])
        WakeConditionVariable(&s_work);
}

static HANDLE s_thread[24];

static DWORD WINAPI worker(LPVOID arg)
{
    int low = -1;
    (void)arg;
    EnterCriticalSection(&s_cs);
    for (;;) {
        int prio;
        NJOB *j = take(0, &prio);
        if (!j) {
            SleepConditionVariableCS(&s_work, &s_cs, INFINITE);
            continue;
        }
        if (prio != low) {          /* (what is waited for: the main thread's own priority, else a busy PC starves it) */
            low = prio;
            SetThreadPriority(GetCurrentThread(), prio ? THREAD_PRIORITY_LOWEST : THREAD_PRIORITY_NORMAL);
        }
        run(j, prio);
    }
}

void njobsPush(int prio, NJGROUP *g, NJOBFN fn, void *arg)
{
    NJOB *j;
    if (!s_made) {                  /* (the first push is the main thread's, before any worker) */
        int n = njobsThreads();
        s_made = 1;
        InitializeCriticalSection(&s_cs);
        InitializeConditionVariable(&s_work);
        InitializeConditionVariable(&s_doneCv);
        for (s_n = 0; s_n < n; s_n++) {
            HANDLE h = CreateThread(NULL, 0, worker, NULL, 0, NULL);
            if (!h)
                break;
            s_thread[s_n] = h;
        }
        logMsg("jobs: %i worker thread(s) (%i logical processors)", s_n, platCpuCount());
    }
    j = s_n ? (NJOB *)malloc(sizeof(NJOB)) : NULL;
    if (!j) {                       /* (no thread, no memory: at once) */
        fn(arg);
        return;
    }
    j->next = NULL;
    j->g = g;
    j->fn = fn;
    j->arg = arg;
    EnterCriticalSection(&s_cs);
    if (g)
        g->left++;
    if (s_tail[prio])
        s_tail[prio]->next = j;
    else
        s_head[prio] = j;
    s_tail[prio] = j;
    LeaveCriticalSection(&s_cs);
    WakeConditionVariable(&s_work);
}

int njobsDone(NJGROUP *g)
{
    return g->left <= 0;
}

void njobsWait(NJGROUP *g)
{
    if (!s_made || g->left <= 0)
        return;
    EnterCriticalSection(&s_cs);
    while (g->left > 0) {
        int prio;
        NJOB *j = take(1, &prio);
        if (j)
            run(j, prio);
        else
            SleepConditionVariableCS(&s_doneCv, &s_cs, 50);
    }
    LeaveCriticalSection(&s_cs);
}

void njobsRace(int on)
{
    if (s_race == on)
        return;
    s_race = on;
    if (s_made && !on)
        WakeAllConditionVariable(&s_work);
}

int njobsLeft(void)
{
    return s_left;
}

int njobsStop(int leave)
{
    int k;
    if (!s_made)
        return 0;
    EnterCriticalSection(&s_cs);
    for (k = 0; k < 2; k++) {
        while (s_head[k]) {
            NJOB *j = s_head[k];
            s_head[k] = j->next;
            if (j->g)
                j->g->left--;
            free(j);
        }
        s_tail[k] = NULL;
    }
    if (s_run > 0 && !leave)        /* (a busy PC gives the background's threads next to nothing: the exit waits for them) */
        for (k = 0; k < s_n; k++)
            SetThreadPriority(s_thread[k], THREAD_PRIORITY_NORMAL);
    while (s_run > 0 && !leave)
        SleepConditionVariableCS(&s_doneCv, &s_cs, 50);
    s_left = s_run;
    LeaveCriticalSection(&s_cs);
    return s_left;
}
