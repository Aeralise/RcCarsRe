/* The race's loading with the native renderer (RC_NATIVE_RENDER). New code, not in the original game (2026-12-29; the user: "the bar
 * disappears and it goes on loading for long after that; there are hitches during play").
 *
 * The original's steps, messages and loading screen stay (gmload.c, mapevent.c). Changed:
 * - LOAD_TEXTURES takes about 12 ms a frame instead of one long frame, the relief companions are made by workers
 *   (texdepth.c), so the bar moves;
 * - steps that only compute run several a frame, and the 60 fps cap of the menus is off while a level loads;
 * - step 48 (free in the original's list) before HIDESPLASH: WARM_UP. The level is complete and the gmp still idle (as in a
 *   pause: no object moves, no clock runs), so the race's views are really drawn behind the loading screen, from the
 *   player's start and from places all along the track (the checkpoints). Whatever a feature makes on its first draw
 *   is made here: grass, leaves, the rain's maps, windows, sky, shadow maps, meshes, targets. A shader that is not
 *   there yet is given to the workers and its draw left out (nrshpool.h, NRSH_WARM); the place is drawn again when it is
 *   there. The bar ends when every place was drawn whole;
 * - the bar's shares follow the measured times (s_share). */
#include <windows.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "modern.h"
#include "tex.h"
#include "rhw.h"
#include "rend.h"
#include "gmview.h"
#include "gmload.h"
#include "racelogic.h"
#include "racers.h"
#include "nrtread.h"
#include "ngrid.h"
#include "r3d_camera.h"
#include "texdepth.h"
#include "d3d8emu.h"
#include "nr.h"
#include "nperf.h"
#include "njobs.h"
#include "nload.h"

#define PLACES 16                   /* the hidden view's places along the track, and the player's own */
#define WARM_MAX_S 25.0             /* never longer than that */

static int s_busy, s_cold;          /* cold: the menus were too short for the shaders, the warm-up is the long part */
static int s_askedAt;               /* nrShadersAskedAll at the warm-up's begin */
static int s_barAt, s_barSteps;     /* the bar: its last value, its steps, since when it stands, the longest stand */
static long long s_barT;
static double s_barStand;
static float s_texShare, s_warmShare;
static int s_warm;                  /* 0 not begun, 1 the places, 2 the last views from the start */
static int s_place, s_places, s_drawn, s_views, s_hold, s_last, s_tread;
static unsigned s_left;             /* the places not drawn whole yet (bit PLACES: the player's own view) */
static long long s_t0;

static double secSince(long long t)
{
    return (double)(platCounter() - t) / (double)platCounterFreq();
}

void nloadBegin(void)
{
    s_busy = 1;
    s_texShare = s_warmShare = 0.0f;
    s_cold = nrShadersBusy() > 20;
    s_barAt = s_barSteps = 0;
    s_barT = platCounter();
    s_barStand = 0.0;
    s_warm = 0;
    nrShaderMode(NRSH_SYNC);
    njobsRace(0);
}

void nloadClosing(void)
{
    nrShaderMode(NRSH_WARM);        /* (a draw whose shader is not there is left out) */
}

void nloadRace(void)
{
    char v[8];
    s_busy = 0;
    logMsg("load: the bar: %i step(s), the longest stand %.2f s", s_barSteps, s_barStand);
    /* (frame dumps are compared picture by picture: no stand-ins there) */
    nrShaderMode(platGetEnv("RCCARSRE_FRAMEDUMP", v, sizeof(v)) ? NRSH_SYNC : NRSH_RACE);
    njobsRace(1);
}

void nloadLevelGone(int failed)
{
    int nearN, nowN;
    nrShaderMissed(&nearN, &nowN);
    if (nearN || nowN)
        logMsg("load: in this race %i draw(s) had a near shader while theirs was made, %i shader(s) were made at once", nearN,
               nowN);
    if (failed) {
        texLoadAllStop();
    }
    if (failed) {                   /* (else a new level's load may be the reason: it goes on) */
        s_busy = s_warm = 0;
        nrShaderMode(NRSH_SYNC);
    }
    njobsRace(0);
}

int nloadBusy(void)
{
    return s_busy;
}

int nloadStepAlone(int step)
{
    /* (waiting for others, messages to every address, the long ones: a frame of their own, as in the original) */
    return !((step >= 8 && step <= 11) || (step >= 14 && step <= 22) || (step >= 24 && step <= 32) || step == 36 || step == 37 ||
             step == 39 || step == 45 || step == 46 || step == 49 || step >= 50);
}

/* step -> thousandths; the tables: per cent at a step's start (the times measured with everything on: the textures and the warm-up are the long ones) */
int nloadProgress(int step, int last)
{
    static const struct { int step; float at; } share[] = {{0, 0}, {15, 6}, {28, 12}, {33, 22}, {40, 25}, {43, 38},
                                                           {44, 40}, {45, 65}, {48, 70}, {49, 99}};
    static const float cold[] = {0, 3, 5, 10, 12, 18, 19, 32, 35, 99};
    int i, v, n = (int)(sizeof(share) / sizeof(share[0]));
    float a, b;
    if (step >= last)
        return 1000;
    for (i = 0; i + 1 < n && share[i + 1].step <= step; i++)
        ;
    a = s_cold ? cold[i] : share[i].at;
    b = i + 1 < n ? s_cold ? cold[i + 1] : share[i + 1].at : a;
    if (step == 44)
        a += (b - a) * s_texShare;
    else if (step == 48)
        a += (b - a) * s_warmShare;
    else if (i + 1 < n)
        a += (b - a) * (float)(step - share[i].step) / (float)(share[i + 1].step - share[i].step);
    v = (int)(a * 10.0f);
    if (v < s_barAt)                /* (never back) */
        v = s_barAt;
    if (secSince(s_barT) > s_barStand)
        s_barStand = secSince(s_barT);
    if (v != s_barAt) {
        s_barAt = v;
        s_barSteps++;
        s_barT = platCounter();
    }
    return v;
}

int nloadTextures(void)
{
    static int res = -1;            /* the textures' answer, while the grids' fields are still in work */
    int r = res;
    nrWarmJoin();
    if (r < 0 && (r = texLoadAllStep(gmTexCheck, 0, 12, &s_texShare)) < 0)
        return -1;
    if (ngridPending()) {
        res = r;
        s_texShare = 0.98f;
        platSleep(1);
        return -1;
    }
    res = -1;
    return r > 0 ? 0 : 1;
}

/* ---- WARM_UP ---- */

static int popCount(unsigned v)
{
    int n = 0;
    for (; v; v &= v - 1)
        n++;
    return n;
}

/* a car's tyre treads measured (else at each tyre's first print, 45 ms a picture); one car a call, 0: none left. Twice
 * round: a full table starts again. */
static int warmTreads(int i)
{
    int k, mode, n = racersCarCount();
    struct COLLOBJ *o = NULL;
    const float *m, *v;
    const struct CARPHYS *c;
    TREAD t;
    if (!g_modern.depthTracks || !g_modern.materials || i >= n * 2)
        return 0;
    c = racerCar(i % n, &m, &mode, &v, &o) && o ? racerPhys(o) : NULL;
    for (k = 0; c && k < 6; k++)
        treadMeasure(c, k, &t);
    return 1;
}

/* the order: the player's own view (PLACES), then along the track */
static int orderOf(int place)
{
    return (place + 1) % (PLACES + 1);
}

/* the bar's part of the warm-up: the shaders the hidden views asked for (each one moves it while it is made and when it is finished), the places
 * looked at and the places drawn whole */
static void warmShare(void)
{
    int all = nrShadersAskedAll() - s_askedAt, seen = s_views < s_places ? s_views : s_places;
    float done = all > 0 ? 1.0f - nrShadersAskedWork() / (float)all : 1.0f, v = (float)seen / (float)s_places, f;
    f = v * (0.1f + 0.7f * done) + 0.2f * (1.0f - (float)popCount(s_left) / (float)s_places);
    if (f > s_warmShare)
        s_warmShare = f < 1.0f ? f : 1.0f;
}

int nloadWarm(void)
{
    if (!s_warm) {
        int i, n = raceCpValid() ? raceCpCount() : 0;
        s_warm = 1;
        s_t0 = platCounter();
        s_views = s_drawn = s_last = s_hold = 0;
        s_left = 1u << PLACES;
        for (i = 0; i < PLACES && i < n; i++)
            s_left |= 1u << i;
        s_places = popCount(s_left);
        s_place = PLACES;
        s_askedAt = nrShadersAskedAll();
        nrWarmJoin();
        s_tread = 0;
        nrShaderMissed(NULL, NULL);
        nperfMark("warm-up: the features' start work is there");
        return -1;
    }
    if (s_tread >= 0) {
        s_tread = warmTreads(s_tread) ? s_tread + 1 : -1;
        return -1;
    }
    if (s_drawn) {                  /* the last frame's hidden view */
        int missed = nrShaderMissed(NULL, NULL);
        s_drawn = 0;
        s_views++;
        if (!missed)
            s_left &= ~(1u << s_place);
        if (s_warm == 2) {
            if (missed) {
                s_left |= 1u << PLACES;
                s_warm = 1;
            } else if (++s_last >= 3) {
                logMsg("load: warm-up: %i place(s), %i hidden view(s), %.2f s; %i shader(s) left to the background", s_places,
                       s_views, secSince(s_t0), nrShadersBusy());
                return 1;
            } else
                return -1;
        }
    }
    if (secSince(s_t0) > WARM_MAX_S) {
        logMsg("load: warm-up: %i place(s) not whole after %.0f s, the race starts", popCount(s_left), WARM_MAX_S);
        return 1;
    }
    warmShare();
    if (!s_left) {                  /* everything there: the start's view again, as the race draws it */
        s_warm = 2;
        s_place = PLACES;
        s_hold = 0;
        return -1;
    }
    {
        int k = s_place;
        do
            k = k == PLACES ? 0 : k + 1;
        while (!(s_left & (1u << k)));
        /* a round over: its shaders are waited for (the bar and the messages go on) */
        s_hold = orderOf(k) <= orderOf(s_place) && nrShadersAsked() > 0;
        if (s_hold)
            platSleep(2);
        else
            s_place = k;
    }
    return -1;
}

int nloadCamera(R3D_CAMERA *cam, int view)
{
    float p[3], q[3];
    int n, i;
    (void)view;
    if (!s_busy || s_warm != 1 || !cam || s_place == PLACES || (n = raceCpCount()) < 1)
        return 0;
    i = n > PLACES ? s_place * n / PLACES : s_place;
    if (!raceCpGet(i, p, NULL) || !raceCpGet((i + 1) % n, q, NULL))
        return 0;
    p[1] += 0.7f;
    q[1] += 0.3f;
    camSetPos(cam, p[0], p[1], p[2]);
    camLookAt(cam, q);
    camUpdate(cam);
    return 1;
}

void nloadDraw(void)
{
    static const float full[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    if (!s_busy || !s_warm || s_hold || s_tread >= 0)
        return;
    nrShaderMode(NRSH_WARM);
    gmSceneWarmDraw();
    nrShaderMode(NRSH_SYNC);
    s_drawn = 1;
    if (g_devMode)                  /* (-dev has no loading screen: nothing of it is seen all the same) */
        r2dRect(full, 0xff000000u, 0);
}
