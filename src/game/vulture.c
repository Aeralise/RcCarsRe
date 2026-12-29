/* The Vulture class ('VULT' 0x51b0f0, registered by 0x4a37a0 with priority 0x36): the four vultures of country_2.
 * Each one flies a recorded path (Profiles\vlt_<level>_1.gpf / _2.gpf of the owner "ZEROCAM", 9 channels: position,
 * direction, up), the vultures taking the two files in turn and the third and later ones starting half way along
 * theirs. The path's time runs at FlyVel times the race clock and starts again at its end; the position is ShiftY
 * higher than recorded and the matrix is scaled by Scale (Settings\vulture.ini). Always shown (0x5098d0 returns 1);
 * no collisions, no sounds. Read from the disassembly 0x51b0f0 - 0x51b7ab and the decompiles of the same functions.
 *
 * Rebuilt: the handler 0x51b0f0, the class's init 0x51b360 (0x51b6d0 the settings), init map 0x51b380 / term map
 * 0x51b3c0, create 0x51b400, destroy 0x51b520, init 0x51b570, the tick 0x51b5a0 / 0x51b5c0.
 *
 * Interim (not rebuilt):
 *  - the handler is not the original's dispatch table; the game's post procedure part is lvlObjPost (lvlobj.c);
 *  - 0x47b0a0("vulture", 0, 0) (a debug variable).
 * The AI emulation's callback 0x51b090 (chat line 0x4e86 and a reset) lies next to the class but is registered by
 * none of its functions. No projected shadow in the original; with [Lighting] Shadows=realtime a vulture is a caster
 * of the shadow map (src\modern\rtshadow.c). */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "rend.h"
#include "geom.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "gmload.h"
#include "racelogic.h"
#include "settings.h"
#include "lvlobj.h"
#include "roadcar.h"
#include "vulture.h"

void mtxScale(float *m, float x, float y, float z, int mode);       /* 0x40c9a0 */

typedef struct VULTURE {            /* 0x10 bytes in the original (0x51b400) */
    int ready;                      /* +0x00 set by the init */
    int visible;                    /* +0x04 always 1 after the first tick (0x5098d0) */
    float last;                     /* +0x08 the race clock of the last tick */
    GPF *path;                      /* +0x0c its own path record and arrays */
    int logged;                     /* (rebuild only) */
} VULTURE;

static char s_level[0x400];         /* 0x14ef60c */
static int s_count;                 /* 0x14efa0c the vultures made in this level */
static float s_flyVel;              /* 0x14efa10 FlyVel x 0.01 */
static float s_scale;               /* 0x14efa14 Scale x 0.01 */
static float s_shiftY;              /* 0x14efa18 (ShiftY - 100) x 0.1 */

/* @ 0x51b6d0 */
static void vultureSettings(void)
{
    int v;
    if (setGetInt("Vulture", "FlyVel", &v))
        s_flyVel = (float)(unsigned)v * 0.01f;
    if (setGetInt("Vulture", "Scale", &v))
        s_scale = (float)(unsigned)v * 0.01f;
    if (setGetInt("Vulture", "ShiftY", &v))
        s_shiftY = ((float)(unsigned)v - 100.0f) * 0.1f;
}

/* @ 0x51b400  the data and the path: vlt_<level>_<1 / 2 in turn>.gpf (required); from the third vulture on the
 * path starts at half its length */
static int vultureCreate(R3DINST *inst)
{
    VULTURE *d = (VULTURE *)memCalloc(1, sizeof(VULTURE));
    char name[0x400], path[MAX_PATH];
    float tmp[9];
    int k;
    if (!d)
        return 0;
    inst->data = d;
    k = s_count % 2;                /* (the signed remainder: s_count is never negative) */
    _snprintf(name, sizeof(name), "vlt_%s_%d.gpf", s_level, k + 1);    /* (0x41a9c0 adds the extension) */
    name[sizeof(name) - 1] = 0;
    pathMake("Profiles", name, path);                                   /* 0x4893d0("ProfilesPath", name) */
    if (!(d->path = gpfLoad(path, "ZEROCAM"))) {
        logErr("can't load vulture profile: %s", name);
        return 0;
    }
    if (1 < s_count)
        gpfEval(d->path, 9, tmp, d->path->end * 0.5f);
    s_count++;
    logLevel(5, "VULTURE: %s: path %s, %i keys, %.2f s, starts at %.2f s\n", inst->name, name, d->path->nKeys,
             d->path->end, d->path->time);
    return 1;
}

/* @ 0x51b5c0  shown; the path's time advanced by FlyVel x the clock's step (from 0 again after its end); the
 * matrix from the record's position (ShiftY higher), direction and up, scaled by Scale */
static void vultureTick(R3DINST *inst, VULTURE *d)
{
    float rec[9], pos[3], now;
    if (!d->visible)
        d->visible = 1;             /* 0x5098d0 */
    if (!d->path)
        return;
    now = raceClock();
    {
        float last = d->last;
        d->last = now;
        gpfRunning(d->path, 1);
        if (!gpfEval(d->path, 9, rec, s_flyVel * (now - last)))
            return;                 /* (rebuild only: the original goes on with stale values) */
    }
    pos[0] = rec[0];
    pos[1] = s_shiftY + rec[1];
    pos[2] = rec[2];
    mtxFromAxes(pos, NULL, rec + 6, rec + 3, inst->matrix);     /* 0x44c960 */
    instMark(inst, 0x144);
    mtxScale(inst->matrix, s_scale, s_scale, s_scale, MTX_PRE);
    if (!d->logged) {               /* (rebuild only: the log) */
        logLevel(5, "VULTURE: %s flies at %.2f %.2f %.2f\n", inst->name, pos[0], pos[1], pos[2]);
        d->logged = 1;
    }
}

/* @ 0x51b0f0 'VULT' */
int vultureProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    VULTURE *d;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case 5:
    case 6:
    case GMP_TIMER_CLASS:
        return 1;
    case GMP_INIT_APP:              /* 0x51b360 (its 0x47b0a0("vulture", 0, 0) is not rebuilt) */
        vultureSettings();
        return 1;
    case GMP_TERM_APP:              /* 0x4fce40: empty */
        return 1;
    case GMP_INIT_MAP: {            /* 0x51b380: the level model's name, the count from 0 */
        GMMAP *map = (GMMAP *)param;
        strncpy(s_level, map && map->model ? map->model->name : "", sizeof(s_level) - 1);
        s_level[sizeof(s_level) - 1] = 0;
        s_count = 0;
        return 1;
    }
    case GMP_TERM_MAP:              /* 0x51b3c0 */
        s_count = 0;
        s_level[0] = 0;
        return 1;
    }
    if (!self)
        return 0;
    d = g_scene ? (VULTURE *)inst->data : NULL;      /* (rebuild only) not after the scene went */
    switch (msg) {
    case GMP_CREATE:
        return vultureCreate(inst);
    case GMP_DESTROY:               /* 0x51b520 */
        if (g_scene && inst->magic && d) {
            gpfFree(d->path);
            memFree(d);
            inst->data = NULL;
        }
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TIMER:                 /* 0x51b5a0 */
        if (d && d->ready && !gmpIsGMPIdle())
            vultureTick(inst, d);
        return 1;
    case 0x68:
        if (d && d->visible)
            rendInstDraw(inst, NULL);
        return 1;
    case GMP_INIT:                  /* 0x51b570 */
        if (d) {
            d->ready = 1;
            d->last = raceClock();
        }
        return lvlObjPost(msg, self, inst, d != NULL);
    case GMP_TERM:                  /* 0x4fce40: empty */
        return lvlObjPost(msg, self, inst, 1);
    case 0x85:
        vultureSettings();
        return 1;
    }
    return 0;
}
