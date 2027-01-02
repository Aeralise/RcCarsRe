/* The generated shaders of native renderer made by worker threads (included by nrd3d11.c after its generators; new code, not in
 * the original game, 2026-12-29). research\reimpl\loading_stutter.md.
 *
 * - At the start every key the shader cache's file knows and every key of nshkeys.h (collected from races on many tracks,
 *   weathers and settings) that the settings can use is put in the background queue: its source is made, looked up in
 *   the cache or compiled, and its object made. A new exe whose shader text changed compiles again from the keys
 *   alone, while the menus show.
 * - A draw whose shader is not there yet (nrShaderMode):
 *     NRSH_SYNC  (the menus, the loading screen)  made now by the main thread, as before;
 *     NRSH_WARM  (nload.c's hidden views while the bar shows)  put in front of the queue, the draw left out, counted: the
 *                view is drawn again until nothing is missing;
 *     NRSH_RACE  put in front of the queue; until it is there the draw has the nearest shader there is: the same
 *                stages, the most of its features. None: the one without features is made now.
 * A shader is the same whoever makes it: same source, same compiler flags. */
#include "nshkeys.h"

static void flush2D(void);

typedef struct SHJOB {
    volatile long state;            /* 0 waits, 1 is made, 2 done */
    volatile long refs;             /* the entry's and the queue's */
    volatile long asked;            /* a draw waits for it (s_shAsked) */
    volatile long thread;           /* who makes it (state 1) */
    volatile long hurried;
    volatile DWORD begun;           /* GetTickCount when state 1 began */
    int told;                       /* shTell */
    DWORD toldAt;
    volatile DWORD doneAt;          /* GetTickCount when state 2 began */
    int kind, ahead;                /* 1 vertex, 2 pixel; ahead: a guess, no draw asked for it yet */
    VSKEY vk;
    PSKEY pk;
    ID3D11VertexShader *vs;
    ID3D11InputLayout *il;
    ID3D11PixelShader *ps;
} SHJOB;

static int s_shMode;                /* NRSH_* */
static int s_shMissed, s_shNear, s_shNow;   /* draws left out (WARM), draws with a near one, shaders made at once in a race */
static volatile long s_shBusy;      /* the jobs not done */
static int s_shAskedAll;            /* the main thread's count of all it ever asked for */
static volatile long s_shAsked;     /* ... of them those a draw asked for */

static int vsBuild(const VSKEY *k, ID3D11VertexShader **vs, ID3D11InputLayout **il)
{
    D3D11_INPUT_ELEMENT_DESC el[8];
    SBUF b = {0};
    ID3DBlob *code;
    int nEl = genVS(k, &b, el);
    code = b.p ? compileKeyed(b.p, b.n, "vsmain", "vs_4_0", 1, k, sizeof(*k)) : NULL;
    free(b.p);
    if (!code)
        return 0;
    if (FAILED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code),
                                               NULL, vs)) ||
        FAILED(ID3D11Device_CreateInputLayout(s_dev, el, (UINT)nEl, ID3D10Blob_GetBufferPointer(code),
                                              ID3D10Blob_GetBufferSize(code), il))) {
        if (!s_shQuiet)
            logErr("native: no vertex shader for FVF 0x%x", k->fvf);
        RELEASE(*vs, ID3D11VertexShader);
        RELEASE(*il, ID3D11InputLayout);
    }
    ID3D10Blob_Release(code);
    return *vs != NULL;
}

static int psBuild(const PSKEY *k, ID3D11PixelShader **ps)
{
    SBUF b = {0};
    ID3DBlob *code;
    genPS(k, &b);
    code = b.p ? compileKeyed(b.p, b.n, "psmain", psTarget(k), 2, k, sizeof(*k)) : NULL;
    free(b.p);
    if (!code)
        return 0;
    if (FAILED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code),
                                              NULL, ps)))
        *ps = NULL;
    ID3D10Blob_Release(code);
    return *ps != NULL;
}

static void shUnref(SHJOB *j)
{
    if (InterlockedDecrement(&j->refs) == 0)
        free(j);
}

/* the job done by whoever comes first (a worker, or the main thread that needs it) */
static void shBuild(SHJOB *j)
{
    int prio = GetThreadPriority(GetCurrentThread());
    if (InterlockedCompareExchange(&j->state, 1, 0) != 0)
        return;
    j->begun = GetTickCount();
    InterlockedExchange(&j->thread, (long)GetCurrentThreadId());
    s_shQuiet = j->ahead;
    if (j->kind == 1)
        vsBuild(&j->vk, &j->vs, &j->il);
    else
        psBuild(&j->pk, &j->ps);
    s_shQuiet = 0;
    InterlockedExchange(&j->thread, 0);
    if (j->hurried)                 /* (shHurry: its own priority again) */
        SetThreadPriority(GetCurrentThread(), prio);
    if (g_nperf && GetTickCount() - j->begun > 300)     /* (RCCARSRE_FRAMELOG) */
        logMsg("native: shader features 0x%x n %i at %i made in %lu ms, %li to go", j->kind == 2 ? j->pk.fx : 0, j->kind == 2 ? j->pk.n : j->vk.n,
               j->kind == 2 ? j->pk.at : 0, (unsigned long)(GetTickCount() - j->begun), s_shBusy - 1);
    InterlockedDecrement(&s_shBusy);
    j->doneAt = GetTickCount();
    InterlockedExchange(&j->state, 2);
    if (InterlockedExchange(&j->asked, 0))
        InterlockedDecrement(&s_shAsked);
}

/* somebody waits for a job that a thread of the background already makes: that thread runs with the usual priority until it is
 * done (a busy PC gives the lowest one next to nothing: 7.7 s for one shader, measured) */
static void shHurry(SHJOB *j)
{
    long id = j->thread;
    HANDLE h;
    if (j->state != 1 || !id || (DWORD)id == GetCurrentThreadId() || InterlockedExchange(&j->hurried, 1))
        return;
    if ((h = OpenThread(THREAD_SET_INFORMATION, FALSE, (DWORD)id)) != NULL) {
        SetThreadPriority(h, THREAD_PRIORITY_NORMAL);
        CloseHandle(h);
    }
}

static void shJob(void *arg)
{
    shBuild((SHJOB *)arg);
    shUnref((SHJOB *)arg);
}

static void shQueue(SHJOB *j, int prio)
{
    InterlockedIncrement(&j->refs);
    njobsPush(prio, NULL, shJob, j);
}

static SHJOB *shNew(int kind)
{
    SHJOB *j = (SHJOB *)calloc(1, sizeof(SHJOB));
    if (j) {
        j->kind = kind;
        j->refs = 1;
        InterlockedIncrement(&s_shBusy);
    }
    return j;
}

/* an entry's job at the device's end */
static void shDrop(SHJOB **job)
{
    SHJOB *j = *job;
    if (!j)
        return;
    RELEASE(j->vs, ID3D11VertexShader);
    RELEASE(j->il, ID3D11InputLayout);
    RELEASE(j->ps, ID3D11PixelShader);
    if (j->state == 0)
        InterlockedDecrement(&s_shBusy);
    free(j);                        /* (the queue was emptied before, njobsStop) */
    *job = NULL;
}

/* 1: the entry's job is over (its objects taken), 0 not yet */
static int shTake(VSENT *v, PSENT *p, int now)
{
    SHJOB **slot = v ? &v->job : &p->job, *j = *slot;
    int s;
    if (!j)
        return 1;
    if (now) {
        j->ahead = 0;
        shBuild(j);
        while (j->state != 2) {
            shHurry(j);
            Sleep(0);
        }
    }
    if (j->state != 2)
        return 0;
    if (j->told)
        logLevel(3, "native: race: shader features 0x%x is there after %lu ms\n", j->kind == 2 ? j->pk.fx : 0,
                 (unsigned long)(GetTickCount() - j->toldAt));
    if (v) {
        v->vs = j->vs, v->layout = j->il;
        if (v->vs)
            logLevel(5, "native: vertex shader: FVF 0x%x, %i stage(s), lighting %i, full %i\n", v->k.fvf, v->k.n,
                     v->k.lighting, v->k.full);
    } else {
        p->ps = j->ps;
        if (p->ps) {
            char ops[160];
            int n = 0;
            for (s = 0; s < p->k.n && n < (int)sizeof(ops) - 40; s++)
                n += _snprintf(ops + n, sizeof(ops) - (size_t)n, "%s[%x %x %x / %x %x %x %c]", s ? " " : "", p->k.op[s][0],
                               p->k.op[s][1], p->k.op[s][2], p->k.op[s][3], p->k.op[s][4], p->k.op[s][5],
                               p->k.tk[s] == 2 ? 'C' : p->k.tk[s] ? 'T' : '-');
            ops[sizeof(ops) - 1] = 0;
            logLevel(5, "native: pixel shader: %s fog %i, features 0x%x, alpha test %i\n", n ? ops : "(diffuse)", p->k.fog,
                     p->k.fx, p->k.at);
        }
    }
    *slot = NULL;
    shUnref(j);
    return 1;
}

/* the entry of key k: the one there is, or a new one with a job that is not queued yet (NULL: no room) */
static VSENT *vsSlot(const VSKEY *k)
{
    unsigned h = hashBytes(k, sizeof(*k)) & (SH_SLOTS - 1);
    while (s_vsCache[h].used) {
        if (!memcmp(&s_vsCache[h].k, k, sizeof(*k)))
            return &s_vsCache[h];
        h = (h + 1) & (SH_SLOTS - 1);
    }
    if (s_nVs >= SH_SLOTS - 1 || !(s_vsCache[h].job = shNew(1)))
        return NULL;
    s_vsCache[h].used = 1;
    s_vsCache[h].k = s_vsCache[h].job->vk = *k;
    s_nVs++;
    return &s_vsCache[h];
}

/* k with the arguments its operations do not read taken out (genPS writes the same source for all of them): one entry for
 * one source. The cache file keeps a source once, under the first key that made it, so the list of nshkeys.h never had the
 * others and a race made them again. */
static PSKEY psTidy(const PSKEY *k)
{
    PSKEY t = *k;
    int s, c;
    for (s = 0; s < t.n && s < NR_STAGES; s++)
        for (c = 0; c < 6; c += 3) {
            unsigned char *o = &t.op[s][c];
            if (c && o[0] == NRTOP_DISABLE)
                o[1] = o[2] = 0;
            else if (o[0] == 2)     /* SELECTARG1 */
                o[2] = 0;
            else if (o[0] == 3)     /* SELECTARG2 */
                o[1] = 0;
        }
    return t;
}

static PSENT *psSlot(const PSKEY *key)
{
    const PSKEY tidy = psTidy(key), *k = &tidy;
    unsigned h = hashBytes(k, sizeof(*k)) & (SH_SLOTS - 1);
    while (s_psCache[h].used) {
        if (!memcmp(&s_psCache[h].k, k, sizeof(*k)))
            return &s_psCache[h];
        h = (h + 1) & (SH_SLOTS - 1);
    }
    if (s_nPs >= SH_SLOTS - 1 || !(s_psCache[h].job = shNew(2)))
        return NULL;
    s_psCache[h].used = 1;
    s_psCache[h].k = s_psCache[h].job->pk = *k;
    s_nPs++;
    return &s_psCache[h];
}

/* a draw wants it: in front of the background's queue, once */
static void shAsk(SHJOB *j)
{
    if (!j->asked && j->state != 2) {
        InterlockedIncrement(&s_shAsked);
        s_shAskedAll++;
        InterlockedExchange(&j->asked, 1);
        if (j->state == 2 && InterlockedExchange(&j->asked, 0))     /* (done just now) */
            InterlockedDecrement(&s_shAsked);
    }
    if (j->state == 0 && (j->ahead || j->refs == 1)) {
        j->ahead = 0;
        shQueue(j, NJ_HIGH);
    } else if (j->state == 1)
        shHurry(j);
}

/* the log: a shader a race waits for or has a stand-in for, once each (the list in nshkeys.h does not know it, or the menus
 * were too short) */
static void shTell(SHJOB *j, const char *how)
{
    if (j->told)
        return;
    j->told = 1;
    j->toldAt = GetTickCount();
    if (j->kind == 1)
        logLevel(3, "native: race: vertex shader FVF 0x%x n %i full %i dfx %i, %s: %s\n", j->vk.fvf, j->vk.n, j->vk.full, j->vk.dfx,
                 j->ahead || j->refs > 1 ? "in the queue" : "new or being made", how);
    else
        logLevel(3, "native: race: pixel shader features 0x%x n %i fog %i at %i, %s: %s\n", j->pk.fx, j->pk.n, j->pk.fog, j->pk.at,
                 j->ahead || j->refs > 1 ? "in the queue" : "new or being made", how);
}

static VSENT *vsFind(const VSKEY *k)
{
    VSENT *e = vsSlot(k);
    if (!e)
        return NULL;
    if (e->job && !shTake(e, NULL, 0)) {
        if (s_shMode == NRSH_WARM) {
            shAsk(e->job);
            s_shMissed++;
            return NULL;
        }
        if (s_shMode == NRSH_RACE) {
            shTell(e->job, "made at once");
            s_shNow++;
        }
        shTake(e, NULL, 1);         /* (10 .. 30 ms at the most; a near one would put the vertices elsewhere) */
    }
    return e->vs ? e : NULL;
}

static int bitsOf(unsigned v)
{
    int n = 0;
    for (; v; v &= v - 1)
        n++;
    return n;
}

/* the nearest pixel shader there is for key k: the same stages, alpha test, fog and interpolants, no feature that
 * the draw does not bind, the shadow map read the same way; the snow, the shadow and the relief count most */
/* a race's shader with a stand-in is not used at once when it is finished: the display driver still translates it, and its
 * first draw would wait for that (up to 400 ms in Present, measured with the wet ground's) */
#define SH_REST_MS 1500
static int shFresh(const SHJOB *j)
{
    return s_shMode == NRSH_RACE && j->told && j->state == 2 && GetTickCount() - j->doneAt < SH_REST_MS;
}

static PSENT *psNear(const PSKEY *k)
{
    PSENT *best = NULL;
    int i, most = -1;
    for (i = 0; i < SH_SLOTS; i++) {
        PSENT *e = &s_psCache[i];
        PSKEY t;
        unsigned fx = e->k.fx;
        int v;
        if (e->used && e->job && e->job->state == 2 && !shFresh(e->job))
            shTake(NULL, e, 0);     /* (finished by the background, no draw had it yet) */
        if (!e->used || !e->ps || (fx & ~(unsigned)k->fx) || e->k.gb > k->gb || ((fx ^ k->fx) & (PF_FULL | PF_FUR)) ||
            ((fx & (PF_SH | PF_PL | PF_PART | PF_SSS)) && ((fx ^ k->fx) & PF_SHA)))
            continue;
        t = e->k;
        t.fx = k->fx, t.gb = k->gb;
        if (memcmp(&t, k, sizeof(t)))
            continue;
        v = bitsOf(fx) + e->k.gb + ((fx & PF_SN) ? 64 : 0) + ((fx & PF_SH) ? 32 : 0) + ((fx & PF_TD) ? 16 : 0) + ((fx & PF_PL) ? 8 : 0);
        if (v > most)
            most = v, best = e;
    }
    return best;
}

static PSENT *psFind(const PSKEY *key)
{
    const PSKEY tidy = psTidy(key), *k = &tidy;
    PSENT *e = psSlot(k), *q;
    if (!e)
        return NULL;
    if (e->job && (shFresh(e->job) || !shTake(NULL, e, 0))) {
        if (s_shMode == NRSH_WARM) {
            shAsk(e->job);
            s_shMissed++;
            return NULL;
        }
        if (s_shMode == NRSH_RACE) {
            SHJOB *j = e->job;
            if ((q = psNear(k)) != NULL) {
                shTell(j, "a near one stands in");
                shAsk(j);
                s_shNear++;
                return q;
            }
            shTell(j, k->fx & PF_FUR ? "left out until it is there" : "made at once, or its plain form");
            shAsk(j);
            if (k->fx & PF_FUR)     /* (the hair's shells come when their shader is there: no other fits them) */
                return NULL;
            s_shNow++;
            if ((k->fx & ~PF_FULL) || k->gb) { /* (the plain one, some 5 ms, stands in: the whole one can take a second) */
                PSKEY t = *k;
                t.fx &= PF_FULL, t.gb = 0;
                if ((q = psSlot(&t)) != NULL) {
                    shTake(NULL, q, 1);
                    if (q->ps)
                        return q;
                }
            }
        }
        shTake(NULL, e, 1);
    }
    return e->ps ? e : NULL;
}

/* the feature blocks a pixel shader can have with the settings as they are */
static unsigned shFeatures(void)
{
    unsigned f = PF_FULL | PF_EM;
    if (g_modern.shadows == SHADOWS_REALTIME)
        f |= PF_SH | PF_SHA;
    if (g_modern.pointLights || g_modern.weather)
        f |= PF_PL;
    if (d8TexDepthEnabled())
        f |= PF_TD | (g_modern.materials ? PF_MAT : 0);
    if (g_modern.weather)
        f |= PF_SN;
    if (g_modern.ssao)
        f |= PF_AO;
    if (g_modern.depthParticles)
        f |= PF_PART;
    if (g_modern.sky)
        f |= PF_SKY;
    if (g_modern.depthGrids)
        f |= PF_GRID;
    if (g_modern.subsurface)
        f |= PF_SSS;
    if (g_modern.foliage)
        f |= PF_FOL;
    if (g_modern.rain3d)
        f |= PF_RP;
    if (g_modern.fur3d)
        f |= PF_FUR;
    return f;
}

static int shAhead(int kind, const void *key, unsigned fx)
{
    if (kind == 1) {
        VSENT *e = vsSlot((const VSKEY *)key);
        if (!e || !e->job || e->job->refs != 1)
            return 0;
        e->job->ahead = 1;
        shQueue(e->job, NJ_LOW);
    } else {
        PSENT *e;
        if ((((const PSKEY *)key)->fx & ~fx) || (((const PSKEY *)key)->gb && !g_modern.groundBlend && !g_modern.snow3d))
            return 0;
        e = psSlot((const PSKEY *)key);
        if (!e || !e->job || e->job->refs != 1)
            return 0;
        e->job->ahead = 1;
        shQueue(e->job, NJ_LOW);
    }
    return 1;
}

/* Fur3D's two shaders (nrFurDraw): what a body with one stage has, the hair's block instead of the relief's. The dogs hide
 * until a car is near, so no hidden view draws them. */
static int furAhead(int kind, const void *key, unsigned fx)
{
    if (!g_modern.fur3d)
        return 0;
    if (kind == 1) {
        VSKEY v = *(const VSKEY *)key;
        if (v.n != 1 || !v.full || (v.dfx & 4))
            return 0;
        v.dfx |= 4;
        return shAhead(1, &v, fx);
    } else {
        PSKEY p = *(const PSKEY *)key;
        if (p.n != 1 || !(p.fx & PF_FULL) || p.at || (p.fx & PF_FUR))
            return 0;
        p.fx = (unsigned short)((p.fx & ~(PF_TD | PF_MAT | PF_RP | PF_GRID | PF_EM)) | PF_FUR | PF_FULL);
        return shAhead(2, &p, fx);
    }
}

/* the plain form of a pixel key (psFind's last stand-in, 5 .. 13 ms each): made before all others, so a race never makes it */
static int plainAhead(const void *key, unsigned fx)
{
    PSKEY p = *(const PSKEY *)key;
    if (p.fx & PF_FUR)
        return 0;
    p.fx &= PF_FULL;
    return shAhead(2, &p, fx);
}

/* the start: see the top. The file's newest keys first. */
static void shPrewarm(void)
{
    unsigned fx = shFeatures();
    int i, n, own = 0, more = 0;
    struct { unsigned kind; unsigned char key[40]; } *q;
    EnterCriticalSection(&s_scCs);
    scLoad();
    n = s_scN;
    if ((q = malloc((size_t)(n ? n : 1) * sizeof(*q))) != NULL)
        for (i = 0; i < n; i++) {
            q[i].kind = s_sc[i].keyLen == (s_sc[i].kind == 1 ? sizeof(VSKEY) : sizeof(PSKEY)) ? s_sc[i].kind : 0;
            memcpy(q[i].key, s_sc[i].key, sizeof(q[i].key));
        }
    LeaveCriticalSection(&s_scCs);
    for (i = n - 1; q && i >= 0; i--)
        if (q[i].kind == 2)
            more += plainAhead(q[i].key, fx);
#if NSHK_VS_N > 0
    for (i = 0; NSHK_PS_LEN == sizeof(PSKEY) && i < NSHK_PS_N; i++)
        more += plainAhead(s_nshPs[i], fx);
#endif
    for (i = n - 1; q && i >= 0; i--)
        if (q[i].kind)
            own += shAhead((int)q[i].kind, q[i].key, fx);
    free(q);
#if NSHK_VS_N > 0
    if (NSHK_VS_LEN == sizeof(VSKEY) && NSHK_PS_LEN == sizeof(PSKEY)) {     /* (else the keys changed: make the list again) */
        for (i = 0; i < NSHK_VS_N; i++)
            more += shAhead(1, s_nshVs[i], fx) + furAhead(1, s_nshVs[i], fx);
        for (i = 0; i < NSHK_PS_N; i++)
            more += shAhead(2, s_nshPs[i], fx) + furAhead(2, s_nshPs[i], fx);
    }
#endif
    logMsg("native: shader cache %s: %i record(s); %i shader(s) of its keys and %i of the exe's list are made in the "
           "background", s_scPath, n, own, more);
}

void nrShaderMode(int mode)
{
    flush2D();
    s_shMode = mode;
}

/* since the last call: the draws left out in NRSH_WARM; near / now: a race's stand-ins and shaders made at once */
int nrShaderMissed(int *nearN, int *nowN)
{
    int n = s_shMissed;
    s_shMissed = 0;
    if (nearN)
        *nearN = s_shNear;
    if (nowN)
        *nowN = s_shNow;
    if (nearN || nowN)
        s_shNear = s_shNow = 0;
    return n;
}

int nrShadersBusy(void)
{
    return (int)s_shBusy;
}

int nrShadersAskedAll(void)
{
    return s_shAskedAll;
}

/* the work left in the shaders draws wait for, in shaders: one that is being made counts less the longer it runs (0.1 at the
 * end), so the loading bar also moves while the last big ones compile */
float nrShadersAskedWork(void)
{
    float w = 0.0f;
    DWORD now = GetTickCount();
    int i, k;
    if (!s_shAsked)
        return 0.0f;
    for (i = 0; i < SH_SLOTS; i++)
        for (k = 0; k < 2; k++) {
            const SHJOB *j = k ? s_psCache[i].job : s_vsCache[i].job;
            if (j && j->asked && j->state != 2)
                w += j->state == 1 && j->begun ? 0.1f + 0.9f * expf(-(float)(now - j->begun) / 1500.0f) : 1.0f;
        }
    return w;
}

/* the shaders draws wait for */
int nrShadersAsked(void)
{
    return (int)s_shAsked;
}
