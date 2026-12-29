/* The AI emulation 'GAIE' (0x4a1150, created by 0x4a26b0 event 0xb with priority 0x63; 0x4a0f60 - 0x4a17d7).
 * Ported from the disassembly (scripts\disasm.py 0x4a0e20 0x4a17d8) and the callbacks of the classes.
 *
 * Level objects register an entry {owner, active, predicate, reset, period} (0x4a0f60, at most 100; removed by
 * 0x4a0fe0). Every frame (message 0x80, 0x4a12c0; not while the gmp is idle) the racing AI cars (the scene's '$CAR'
 * instances of mode 1 whose controller's state is 1, 0x4a1470) are listed and each entry's timer runs down; when
 * it is over it starts again from the period and, if the entry is active, every listed car the predicate accepts
 * gets the reset (logged "GMAIEMU: reset AI-car: %s by AI object: %s-%d"). Settings\AIEmu: ProbAccum1 .. 6 and
 * ProbCheck1 .. 6 (percent, taken as they are) by the car's AI rank modulo 6 (car data + 0x4390, the AI cars sorted by
 * their path's lap time, 0x4f2290), DistCam x 0.1 (0x4a1050: a point counts as unseen when it is at least DistCam
 * from every view's camera, half that behind it). The map's start (0x6b, 0x4a13f0) clears the list and reads the
 * settings (the original's "decide not to initialize" branch is dead: the flag is set just before its test); its
 * end (0x6c, 0x4a1460) clears it.
 *
 * The registrations rebuilt (owner: the object's instance; "active": the object is hidden, its data + 4 is 0,
 * 0x517970):
 *  - People 0x510a60 (period 0.7): 0x510ab0 (aiEmuNearCheck, car data + 0x44bc, 20 s) -> chat line 0x4e87;
 *  - RoadCar 0x517940 (0.7): 0x5179b0 (+ 0x44c4, 10 s) -> chat line 0x4e88;
 *  - Dog 0x51a390 (1.1): 0x51a3c0 (+ 0x44c0, 20 s) -> chat line 0x4e8d;
 *  - Guard 0x51afd0 (1.2): 0x51b000 (+ 0x44c8, 40 s, the car in the watcher's volume B 0x535a30, ProbCheck) ->
 *    0x51b090 (aiEmuResetCar, chat line 0x4e86).
 * Interim / not rebuilt:
 *  - the `car_reset` volumes' entry of GSYS (0x5097c0: 0x5098e0 / 0x509a50, ProbAccum over the time an unseen AI car
 *    is within 1.41 of a volume's nearest point, 0x481d10 -> 0x482170 -> 0x412830 / 0x412970 / 0x412d70 /
 *    0x412cd0, then a reset with the chat line 0x4e8b): the volumes' nearest-point functions are not rebuilt;
 *  - the water's entry of WTRL (0x51d1d0: 0x51d330 / 0x51d4a0, an unseen AI car within 2.5 of a coast point,
 *    ProbAccum, at most once a minute, reset with the chat line 0x4e89): its points are water.c's records (another
 *    agent's file); not registered;
 *  - the frame runs from the cars' frame (racers.c, after the class-pair collisions) in place of the broadcast 0x80;
 *  - the network clock of game mode 8 (0x4a0e90 returns 0x1499a5c there). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "settings.h"
#include "gmview.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collreg.h"
#include "carphys.h"
#include "racers.h"
#include "racelogic.h"
#include "chat.h"
#include "aiemu.h"

void mtxGetPos(const float *m, float *out);                         /* 0x40cbb0 */
void mtxGetAxisZ(const float *m, float *out);                       /* 0x40cbf0 */

#define AIEMU_MAX 100

typedef struct AIEMUENTRY {         /* 0x18 bytes at 0x1499ce0 */
    void *owner;                    /* +0x00 (the original: the object's gmp address) */
    AIEMUACTIVE active;             /* +0x04 */
    AIEMUPRED pred;                 /* +0x08 */
    AIEMURESET reset;               /* +0x0c */
    float period;                   /* +0x10 */
    float timer;                    /* +0x14 */
} AIEMUENTRY;

static int s_on;                    /* 0x149a644 */
static int s_n;                     /* 0x149a648 */
static AIEMUENTRY s_entry[AIEMU_MAX];   /* 0x1499ce0 */
static float s_probAccum[6];        /* 0x1499cb0 */
static float s_probCheck[6];        /* 0x1499cc8 */
static float s_distCam;             /* 0x149a640 DistCam x 0.1 */

/* @ 0x40c4c0 */
static int randPercent(float percent)
{
    return (double)rand() * 3.051851e-05f * 100.0f < percent;
}

/* @ 0x4a1530  Settings\AIEmu (the sliders' raw values) */
static void aiEmuSettings(void)
{
    static const char *const acc[6] = {"ProbAccum1", "ProbAccum2", "ProbAccum3", "ProbAccum4", "ProbAccum5",
                                       "ProbAccum6"};
    static const char *const chk[6] = {"ProbCheck1", "ProbCheck2", "ProbCheck3", "ProbCheck4", "ProbCheck5",
                                       "ProbCheck6"};
    int i, v;
    for (i = 0; i < 6; i++) {
        if (setGetInt("AIEmu", acc[i], &v))
            s_probAccum[i] = (float)(unsigned)v;
    }
    for (i = 0; i < 6; i++) {
        if (setGetInt("AIEmu", chk[i], &v))
            s_probCheck[i] = (float)(unsigned)v;
    }
    if (setGetInt("AIEmu", "DistCam", &v))
        s_distCam = (float)((double)(unsigned)v * 0.1f);
    logLevel(5, "AIEMU: DistCam %.1f, ProbCheck %.0f %.0f %.0f %.0f %.0f %.0f, ProbAccum %.0f %.0f %.0f %.0f %.0f %.0f\n",
             s_distCam, s_probCheck[0], s_probCheck[1], s_probCheck[2], s_probCheck[3], s_probCheck[4],
             s_probCheck[5], s_probAccum[0], s_probAccum[1], s_probAccum[2], s_probAccum[3], s_probAccum[4],
             s_probAccum[5]);
}

/* @ 0x4a0f60 */
int aiEmuRegister(void *owner, AIEMUACTIVE active, AIEMUPRED pred, AIEMURESET reset, float period)
{
    AIEMUENTRY *e;
    if (!s_on)
        return 1;
    if (s_n >= AIEMU_MAX) {
        logLevel(5, "gmAIEmuInit(): too many registrations\n");
        return 0;
    }
    e = &s_entry[s_n++];
    e->owner = owner;
    e->active = active;
    e->pred = pred;
    e->reset = reset;
    e->period = period;
    e->timer = 0.0f;
    return 1;
}

/* @ 0x4a0fe0 (0x4a14e0 finds the entry) */
void aiEmuUnregister(void *owner)
{
    int i;
    for (i = 0; i < s_n; i++)
        if (s_entry[i].owner == owner) {
            if (i < s_n - 1)
                memmove(&s_entry[i], &s_entry[i + 1], (size_t)(s_n - 1 - i) * sizeof(AIEMUENTRY));
            s_n--;
            return;
        }
}

/* @ 0x4a1050  1 when no view's camera is within DistCam of the point (half that for a point behind it) */
int aiEmuUnseen(const float *pos)
{
    int i, n = viewCount();
    for (i = 0; i < n; i++) {
        R3D_CAMERA *v = viewGet(i);
        float c[3], z[3], d0, d1, d2, r = s_distCam;
        if (!v)
            continue;
        mtxGetPos(v->world, c);
        mtxGetAxisZ(v->world, z);
        d0 = pos[0] - c[0];
        d1 = pos[1] - c[1];
        d2 = pos[2] - c[2];
        if (((double)z[2] * d2 + (double)z[1] * d1) + (double)z[0] * d0 < 0.0f)     /* behind the camera */
            r = r * 0.5f;
        if ((double)r * r > ((double)d2 * d2 + (double)d1 * d1) + (double)d0 * d0)
            return 0;
    }
    return 1;
}

/* @ 0x4a1260 / 0x4a1290  by the AI rank (car data + 0x4390) modulo 6 */
float aiEmuProbAccum(COLLOBJ *car)
{
    return s_probAccum[(unsigned)racerPhys(car)->aiRank % 6];
}

float aiEmuProbCheck(COLLOBJ *car)
{
    return s_probCheck[(unsigned)racerPhys(car)->aiRank % 6];
}

/* @ 0x510ab0 / 0x5179b0 / 0x51a3c0 (their common body) */
int aiEmuNearCheck(R3DINST *inst, COLLOBJ *car, float *last, float wait)
{
    float c[3], p[3], d0, d1, d2;
    if (raceClock() - *last < wait)
        return 0;
    mtxGetPos(car->matrix, c);
    mtxGetPos(inst->matrix, p);
    d0 = c[0] - p[0];
    d1 = c[1] - p[1];
    d2 = c[2] - p[2];
    if (!(((double)d2 * d2 + (double)d1 * d1) + (double)d0 * d0 < 12.25f))
        return 0;
    if (!randPercent(aiEmuProbCheck(car)))
        return 0;
    *last = raceClock();
    return 1;
}

/* @ 0x51b090 / 0x509a50 / 0x51d4a0 (their common body)  the car's racer record (0x4ea310; none: nothing): with its
 * + 0x1c above -30 the car is put back (0x508ca0(car, -1)); then the chat line */
int aiEmuResetCar(COLLOBJ *car, unsigned line)
{
    CARPHYS *c = racerPhys(car);
    RACERREC *rec = c->race ? raceFindRacer(c->race) : NULL;
    if (!rec)
        return 1;
    if (rec->gap > -30.0f) {
        carPhysResetReason("aiemu");    /* (modern game modes: the cause) */
        carPhysResetToCheckpoint(c);
    }
    chatLine(1, line, racerName(car));
    return 1;
}

/* @ 0x4a12c0 (with 0x4a1470 the list and 0x4a1330 each entry's step) */
void aiEmuFrame(float dt)
{
    COLLOBJ *cars[8], *obj;
    int n = 0, i, k, mode;
    if (gmpIsGMPIdle() || !s_on || s_n <= 0)
        return;
    for (i = 0; n < 8 && racerCar(i, NULL, &mode, NULL, &obj); i++) {
        CARPHYS *c = racerPhys(obj);
        if (mode == 1 && c->race && c->race->state == 1)
            cars[n++] = obj;
    }
    if (n <= 0)
        return;
    for (i = 0; i < s_n; i++) {
        AIEMUENTRY *e = &s_entry[i];
        if (!e->active || !e->pred || !e->reset)
            continue;
        e->timer = e->timer - dt;
        if (!(e->timer < 0.0f))
            continue;
        e->timer = e->period;
        if (!e->active(e->owner))
            continue;
        for (k = 0; k < n; k++)
            if (e->pred(e->owner, cars[k])) {
                logLevel(5, "GMAIEMU: reset AI-car: %s by AI object: %s\n", racerName(cars[k]),
                         e->owner ? ((R3DINST *)e->owner)->name : "-");
                e->reset(e->owner, cars[k]);
            }
    }
}

/* @ 0x4a1150 'GAIE' */
static int aiEmuProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_INIT_MAP:              /* 0x4a13f0 */
        s_on = 1;
        aiEmuSettings();
        s_n = 0;
        return 1;
    case GMP_TERM_MAP:              /* 0x4a1460 */
        s_n = 0;
        s_on = 0;
        return 1;
    case 0x80:
        aiEmuFrame(g_gmp.dt);
        return 1;
    case GMP_CREATE:
    case GMP_DESTROY:
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    }
    return 0;
}

/* the part of 0x4a26b0 event 0xb: 0x43e2c0('GAIE', 0, 1, 0x4a1150, 0, 0x63) */
int aiEmuCreateAddress(void)
{
    return gmpCreateAddress(GMP_FOURCC('G', 'A', 'I', 'E'), 0, GMPA_CLASS_TICK, aiEmuProc, NULL, 0x63) != NULL;
}
