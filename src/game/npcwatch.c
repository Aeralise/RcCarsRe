/* What the Seagull and the Crab ask of the cars and of the level: "is a racing car inside this volume" (0x5359b0),
 * the Crab's car watcher (0x535890 - 0x535c00: the car it reacts to, chosen among the cars inside its view
 * prism) and the ray down to the ground (0x5124a0). See research\reimpl\npc_animation.md, sections 3 and 4.
 *
 * Interim: the original walks the scene's '$CAR' instances (0x452520) and keeps instance pointers; the rebuild's
 * cars are reached through racerCar (racers.c) and the watcher keeps their collision objects (COLLOBJ). */
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "r3dscene.h"
#include "collide.h"
#include "collreg.h"
#include "racers.h"
#include "volume.h"
#include "npcbody.h"
#include "lvlobj.h"

void mtxGetPos(const float *m, float *out);                         /* 0x40cbb0 */

struct NPCWATCH {
    COLLOBJ *car;                   /* [0] the car being watched */
    COLLOBJ *carNow;                /* [1] the car of this step (0x535940) */
    COLLOBJ *carPrev;               /* [2] the car watched before */
    float time;                     /* [3] how long the car has been watched */
    int count;                      /* [4] the full watch times spent on it */
    R3DINST *owner;                 /* [5] */
    VOLUME a;                       /* +0x18 a racing car in here wakes the watcher */
    int maxCount;                   /* [0x32] */
    float time1, time2;             /* [0x33] / [0x34] the watch time: the first, the later ones */
    VOLUME b;                       /* +0xd4 the cars in here can be chosen */
    float angle;                    /* [0x61] (not read by the rebuilt code) */
};

/* @ 0x5359b0  1 when a car that races (its mode, car data + 0x50, is neither 1 nor 2) is inside the volume */
int npcCarInVolume(const VOLUME *v)
{
    const float *m;
    float p[3];
    int i, mode;
    for (i = 0; racerCar(i, &m, &mode, NULL, NULL); i++) {
        if (mode == 1 || mode == 2)
            continue;
        mtxGetPos(m, p);
        if (volHasPoint(p, v))
            return 1;
    }
    return 0;
}

/* @ 0x5124a0  the ray straight down ((0, -1, 0) 0x55e9d0) from pos against the level (query flag 4: no
 * instances); the record is written only on a hit */
int npcGroundRay(const float *pos, float len, NPCGROUND *out)
{
    static const float down[3] = {0.0f, -1.0f, 0.0f};
    COLLHIT hit;
    if (!collRay(g_scene, pos, down, len, COLLQ_NO_INST, &hit))
        return 0;
    memset(out, 0, sizeof(*out));
    out->point[0] = hit.point[0], out->point[1] = hit.point[1], out->point[2] = hit.point[2];
    out->dist = hit.dist;
    out->flags = hit.flags;
    return 1;
}

/* @ 0x535890 */
NPCWATCH *npcWatchCreate(R3DINST *owner, const VOLUME *a, float t1, float t2, const VOLUME *b, int maxCount,
                         float angle)
{
    NPCWATCH *w = (NPCWATCH *)memCalloc(1, sizeof(NPCWATCH));
    if (!w)
        return NULL;
    w->owner = owner;
    w->car = NULL;
    w->maxCount = maxCount;
    w->a = *a;
    w->time1 = t1;
    w->time2 = t2;
    w->b = *b;
    w->angle = angle;
    return w;
}

/* @ 0x535900 */
void npcWatchSetVolumes(NPCWATCH *w, const VOLUME *a, const VOLUME *b)
{
    w->a = *a;
    w->b = *b;
}

/* @ 0x535930 */
void npcWatchFree(NPCWATCH *w)
{
    if (w)
        memFree(w);
}

/* @ 0x535940 */
COLLOBJ *npcWatchCar(const NPCWATCH *w)
{
    return w->carNow;
}

/* @ 0x535a30  the car's place is inside the watcher's volume B */
int npcWatchInB(const NPCWATCH *w, const COLLOBJ *car)
{
    float p[3];
    if (!w || !car)
        return 0;
    mtxGetPos(car->matrix, p);
    return volHasPoint(p, &w->b) != 0;
}

/* @ 0x535a90  the watched car: 0 none; else *res: 1 it left volume B (dropped), 2 still within its watch time,
 * 3 the time is up (it becomes the previous car; dropped after maxCount such times) */
static int watchKeep(NPCWATCH *w, float dt, int *res)
{
    float p[3], limit;
    *res = 1;
    if (!w->car)
        return 0;
    mtxGetPos(w->car->matrix, p);
    if (!volHasPoint(p, &w->b)) {
        w->car = NULL;
        return 1;
    }
    w->carNow = w->car;
    w->time = dt + w->time;
    limit = w->count == 0 ? w->time1 : w->time2;
    if (w->time < limit) {
        *res = 2;
        return 1;
    }
    *res = 3;
    w->carPrev = w->car;
    w->count++;
    if (w->maxCount < w->count)
        w->car = NULL;
    w->time = 0.0f;
    return 1;
}

/* @ 0x535b60  the nearest car (mode not 2) inside volume B (0x535a30) becomes the watched one; the previous
 * car counts with twice its squared distance */
static int watchPick(NPCWATCH *w)
{
    COLLOBJ *best = NULL, *obj;
    const float *m;
    float o[3], p[3], bestD = 2e+06f, d;
    int i, mode;
    mtxGetPos(w->owner->matrix, o);
    for (i = 0; racerCar(i, &m, &mode, NULL, &obj); i++) {
        if (mode == 2)
            continue;
        mtxGetPos(m, p);
        if (!volHasPoint(p, &w->b))         /* 0x535a30 */
            continue;
        d = (p[0] - o[0]) * (p[0] - o[0]) + (p[1] - o[1]) * (p[1] - o[1]) + (p[2] - o[2]) * (p[2] - o[2]);
        if (obj == w->carPrev)
            d = d + d;
        if (!best || d < bestD) {
            best = obj;
            bestD = d;
        }
    }
    if (!best)
        return 0;
    w->car = best;
    w->carNow = best;
    w->time = 0.0f;
    w->count = 0;
    return 1;
}

/* @ 0x535950  one step: 0 when no racing car is inside volume A (0x535a70; skipped with noVolumeTest); else
 * the watched car is kept (its result 1 .. 3) or a new one is picked (2 picked, 1 none): never 0 */
int npcWatchStep(NPCWATCH *w, int noVolumeTest, float dt)
{
    int res;
    w->carNow = NULL;
    if (!noVolumeTest && !npcCarInVolume(&w->a))
        return 0;
    if (watchKeep(w, dt, &res))
        return res;
    return (watchPick(w) != 0) + 1;
}
