/* The parallel texture decoding (not in the original game; added 2026-12-03 at the user's request: the users of 4K
 * mod packs waited long at a track's start, "Párhuzamos dekódolás legyen és automatikusan ismerje fel hogy max hány
 * szál van").
 *
 * The original loads a map's textures one by one on the main thread (tex.c texLoadAll 0x46df90 -> texLoad: find the
 * file, read it, upload it). With mods every PNG / DDS / HDR / EXR picture is also decoded on the CPU and its mip
 * chain made (modfs.c modsLoad), which for a 4096 x 4096 picture is far longer than the upload. Here texLoadAll
 * first lists the paths texLoad will ask for, in the same order (texParBegin); worker threads take them in that
 * order and make each picture exactly as the serial path does (modfs.c modsTexLoad = modsLoad's bytes, then
 * csi.c csiLoadPictureMem); texLoad (loadPicture) takes the picture of its path (texParTake), waiting while a worker
 * still decodes it, and uploads it on the main thread as before (the Direct3D 11 / Vulkan device is the main
 * thread's). The game's own files and everything else stay on the main thread.
 *
 * Kept as the serial path gives it:
 *  - the same file serves the path: the mod file is looked up on the main thread when the job is made, and again
 *    when it is taken; when they differ (an earlier file was taken out of the lookup since) the picture is dropped
 *    and the path loaded the serial way;
 *  - a failure (a file that can't be read or decoded) is not logged or marked by the worker: the main thread loads
 *    the path the serial way, which logs it, takes the file out of the lookup and reads the game's own file;
 *  - the textures are uploaded in the original order. Only the log's "decoded" lines (level 5) come in the order
 *    the workers finish.
 *
 * Threads: [Graphics] TexThreads=auto (default) uses every logical processor (platCpuCount: every processor group
 * on Windows): the main thread and TexThreads - 1 workers, at most 64. Memory: a 4096 x 4096 picture is about 85 MB
 * as a .csi with its mips and a worker holds up to about twice that while it works, so the workers are also
 * limited by the free memory (about 200 MB each from half of it), the finished pictures not yet taken by a budget
 * (a quarter of the free memory, at most 1 GB), and the jobs running or waiting to be taken by twice the workers.
 * TexThreads=1: the original serial loading. Thread safety (checked 2026-12-03): memAlloc is the C heap, the log
 * locks (log.c), WIC is free-threaded (each worker joins the multithreaded COM apartment), stb_image's error is
 * thread-local, the DDS decoder's tables are constant, inflate's built tables are made before the workers start
 * (infInit); csiLoadPictureMem sets g_csiError, which nothing reads. */
#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#endif
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "csi.h"
#include "modern.h"
#include "modfs.h"
#include "inflate.h"
#include "texpar.h"

#define TP_MAX_WORKERS 64
#define TP_WORKER_MEM (200ull << 20)        /* what a worker may hold while it makes a 4K picture */
#define TP_READY_MAX (1ull << 30)           /* the finished pictures not taken yet, at most */

enum { JOB_WAIT, JOB_RUN, JOB_DONE, JOB_GONE };

typedef struct TPJOB {
    char *path;
    MODTEXREF ref;
    int state;                      /* JOB_* */
    int drop;                       /* (JOB_RUN) passed over: the worker frees its picture */
    csiPICTURE *pic;                /* (JOB_DONE) the picture, NULL: it failed */
    size_t bytes;
} TPJOB;

static TPJOB *s_job;
static int s_nJobs;
static int s_active;
static int s_next;                  /* no job before it is still waiting */
static int s_cursor;                /* no job before it can still be taken */
static int s_outstanding;           /* running or finished, not taken */
static int s_window;                /* s_outstanding at most */
static size_t s_ready, s_budget;    /* the finished pictures' bytes not taken, and their limit */
static int s_stop;
static void *s_mtx, *s_cv;
static void *s_thr[TP_MAX_WORKERS];
static int s_nThr;
static int64_t s_t0, s_waited;      /* platCounter: the start, the main thread's wait in texParTake */
static int s_taken, s_failed, s_changed, s_dropped, s_serial;

int texParThreads(void)
{
    int n = g_modern.texThreads > 0 ? g_modern.texThreads : platCpuCount() > 3 ? platCpuCount() - 2 : platCpuCount();   /* (two stay
                                     * free for the sound, the driver and the rest of the PC, 2026-12-29) */
    if (n > TP_MAX_WORKERS + 1)
        n = TP_MAX_WORKERS + 1;
    return n < 1 ? 1 : n;
}

static size_t picBytes(const csiPICTURE *p)
{
    size_t n = sizeof(*p), px;
    unsigned i;
    if (!p)
        return 0;
    n += p->paletteSize;
    px = (size_t)p->h.width * p->h.height;
    for (i = 0; i < p->h.mips && i < CSI_MAX_MIPS; i++, px >>= 2)
        n += px * p->h.bpp;
    return n;
}

/* the picture of a job, as csiLoadPicture(path) gives it when a mod serves the path */
static csiPICTURE *makePicture(const TPJOB *j)
{
    unsigned size = 0;
    unsigned char *d = (unsigned char *)modsTexLoad(&j->ref, &size);
    csiPICTURE *p;
    if (!d)
        return NULL;
    p = csiLoadPictureMem(d, size);
    memFree(d);
    return p;
}

/* (the lock held) the next job a worker may start, -1 none now */
static int nextJob(void)
{
    while (s_next < s_nJobs && s_job[s_next].state != JOB_WAIT)
        s_next++;
    if (s_next >= s_nJobs || s_outstanding >= s_window || s_ready >= s_budget)
        return -1;
    return s_next;
}

static unsigned worker(void *arg)
{
#ifdef _WIN32
    HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED);   /* (modimg.c's own CoInitializeEx then only counts) */
#endif
    (void)arg;
    platMutexLock(s_mtx);
    for (;;) {
        int i = -1;
        TPJOB *j;
        csiPICTURE *p;
        while (!s_stop && (i = nextJob()) < 0) {
            if (s_next >= s_nJobs)
                break;              /* nothing left to start */
            platCondWait(s_cv, s_mtx);
        }
        if (s_stop || s_next >= s_nJobs)
            break;
        j = &s_job[i];
        j->state = JOB_RUN;
        s_outstanding++;
        platMutexUnlock(s_mtx);
        p = makePicture(j);
        platMutexLock(s_mtx);
        if (j->drop) {              /* passed over while it was made */
            csiDestroyImage(p);
            j->state = JOB_GONE;
            s_outstanding--;
        } else {
            j->pic = p;
            j->bytes = picBytes(p);
            s_ready += j->bytes;
            j->state = JOB_DONE;
        }
        platCondWakeAll(s_cv);
    }
    platMutexUnlock(s_mtx);
#ifdef _WIN32
    if (SUCCEEDED(co))
        CoUninitialize();
#endif
    return 0;
}

int texParBegin(const char *const *paths, int n)
{
    int threads = texParThreads(), workers, i, maxByMem = TP_MAX_WORKERS;
    unsigned long long avail;
    if (s_active)
        texParEnd();
    if (threads < 2 || n <= 0 || !modsOn())
        return 0;
    s_job = (TPJOB *)memCalloc((size_t)n, sizeof(TPJOB));
    if (!s_job)
        return 0;
    s_nJobs = 0;
    for (i = 0; i < n; i++) {
        TPJOB *j = &s_job[s_nJobs];
        if (!paths[i] || !modsTexRef(paths[i], &j->ref))
            continue;               /* the game's own file: the main thread reads it */
        if (!(j->path = memStrdup(paths[i])))
            break;
        s_nJobs++;
    }
    if (!s_nJobs) {
        memFree(s_job);
        s_job = NULL;
        return 0;
    }
    avail = platMemAvail();
    s_budget = TP_READY_MAX;
    if (avail) {
        if (s_budget > avail / 4)
            s_budget = (size_t)(avail / 4);
        maxByMem = avail / 2 > s_budget ? (int)((avail / 2 - s_budget) / TP_WORKER_MEM) : 1;
    }
    workers = threads - 1;
    if (workers > maxByMem)
        workers = maxByMem;
    if (workers > s_nJobs)
        workers = s_nJobs;
    if (workers < 1)
        workers = 1;
    infInit();                      /* (its tables built before the workers read them) */
    s_mtx = platMutexCreate();
    s_cv = platCondCreate();
    if (!s_mtx || !s_cv) {
        platMutexDestroy(s_mtx);
        platCondDestroy(s_cv);
        s_mtx = s_cv = NULL;
        for (i = 0; i < s_nJobs; i++)
            memFree(s_job[i].path);
        memFree(s_job);
        s_job = NULL;
        s_nJobs = 0;
        return 0;
    }
    s_next = s_cursor = s_outstanding = 0;
    s_ready = 0;
    s_window = workers * 2;
    s_stop = 0;
    s_taken = s_failed = s_changed = s_dropped = s_serial = 0;
    s_waited = 0;
    s_t0 = platCounter();
    s_active = 1;
    for (s_nThr = 0; s_nThr < workers; s_nThr++)
        if (!(s_thr[s_nThr] = platThreadCreate(worker, NULL)))
            break;
    {
        char tt[16];
        if (g_modern.texThreads > 0)
            _snprintf(tt, sizeof(tt), "%i", g_modern.texThreads);
        else
            lstrcpyA(tt, "auto");
        tt[sizeof(tt) - 1] = 0;
        logLevel(2, "Textures: %i mod picture(s) decoded ahead on %i worker thread(s) and the main thread (%i logical "
                    "processor(s), TexThreads=%s; %llu MB free, %u MB for finished pictures)\n",
                 s_nJobs, s_nThr, platCpuCount(), tt, avail >> 20, (unsigned)(s_budget >> 20));
    }
    if (!s_nThr) {                  /* no thread could be made: serial */
        texParEnd();
        return 0;
    }
    return 1;
}

/* (the lock held) a job given up: its picture freed, or freed by its worker when it is still made */
static void dropJob(TPJOB *j)
{
    if (j->state == JOB_WAIT)
        j->state = JOB_GONE;
    else if (j->state == JOB_RUN)
        j->drop = 1;
    else if (j->state == JOB_DONE) {
        csiDestroyImage(j->pic);
        j->pic = NULL;
        s_ready -= j->bytes;
        s_outstanding--;
        j->state = JOB_GONE;
    }
}

csiPICTURE *texParTake(const char *path)
{
    csiPICTURE *p = NULL;
    TPJOB *j;
    int i;
    if (!s_active || !path)
        return NULL;
    platMutexLock(s_mtx);
    for (i = s_cursor; i < s_nJobs; i++)
        if (s_job[i].state != JOB_GONE && !s_job[i].drop && !_stricmp(s_job[i].path, path))
            break;
    if (i >= s_nJobs) {             /* not a job (the game's own file, or asked again): the serial way */
        platMutexUnlock(s_mtx);
        return NULL;
    }
    for (; s_cursor < i; s_cursor++)    /* the jobs before it were not asked for (a texture that failed earlier) */
        if (s_job[s_cursor].state != JOB_GONE) {
            dropJob(&s_job[s_cursor]);
            s_dropped++;
        }
    s_cursor = i + 1;
    j = &s_job[i];
    if (j->state == JOB_WAIT) {      /* not started yet: the main thread reads it itself */
        j->state = JOB_GONE;
        s_serial++;
        platCondWakeAll(s_cv);
        platMutexUnlock(s_mtx);
        return NULL;
    }
    if (j->state == JOB_RUN) {
        int64_t t = platCounter();
        while (j->state == JOB_RUN)
            platCondWait(s_cv, s_mtx);
        s_waited += platCounter() - t;
    }
    p = j->pic;
    j->pic = NULL;
    s_ready -= j->bytes;
    s_outstanding--;
    j->state = JOB_GONE;
    platCondWakeAll(s_cv);
    platMutexUnlock(s_mtx);
    if (!p) {
        s_failed++;                 /* the serial way logs why and reads the game's file */
        return NULL;
    }
    {
        MODTEXREF now;
        if (!modsTexRef(path, &now) || now.entry != j->ref.entry || now.face != j->ref.face ||
            now.kind != j->ref.kind) {
            csiDestroyImage(p);     /* another file serves the path now: the serial way */
            s_changed++;
            return NULL;
        }
    }
    s_taken++;
    return p;
}

void texParEnd(void)
{
    int i;
    int64_t f;
    if (!s_active)
        return;
    platMutexLock(s_mtx);
    s_stop = 1;
    platCondWakeAll(s_cv);
    platMutexUnlock(s_mtx);
    for (i = 0; i < s_nThr; i++)
        platThreadJoin(s_thr[i]);
    for (i = 0; i < s_nJobs; i++) {
        if (s_job[i].state == JOB_DONE && s_job[i].pic) {
            csiDestroyImage(s_job[i].pic);
            s_dropped++;
        }
        memFree(s_job[i].path);
    }
    f = platCounterFreq();
    logLevel(2, "Textures: decoded ahead: %i taken, %i failed (read the serial way), %i changed, %i not asked for, "
                "%i read by the main thread; it waited %i ms of %i ms\n",
             s_taken, s_failed, s_changed, s_dropped, s_serial, f ? (int)(s_waited * 1000 / f) : 0,
             f ? (int)((platCounter() - s_t0) * 1000 / f) : 0);
    memFree(s_job);
    s_job = NULL;
    s_nJobs = s_nThr = 0;
    platCondDestroy(s_cv);
    platMutexDestroy(s_mtx);
    s_cv = s_mtx = NULL;
    s_active = 0;
}
