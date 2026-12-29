/* The cars' effects hub (0x5317c0 - 0x531c20; research\reimpl\car_effects.md section 0): the record at car data
 * + 0x5d40 (0x18 bytes: + 0 tyre traces, + 4 wake, + 8 waterline, + 0xc water records, + 0x10 dirt level, + 0x14
 * burst smoke) that the car's messages drive: 0x6d create (0x4fd150 -> 0x5317c0), 0x27b per frame from the water's
 * tick (0x531b90), 0x68 draw (0x507640 -> 0x531c20), 0x27e race reset (0x4fcbd0), 0x6e destroy (0x4fd4e0 ->
 * 0x531ad0).
 *
 * Rebuilt here: the tyre traces (cartrace.c), the dust emitters (cardust.c, on the particle system part.c), the
 * dirt level they keep, the exhaust emitter (carexh.c), the dirt textures' choice (cardirt.c) and the water
 * effects (carwater.c: the spray emitters, the wake, the waterline). The water records (+ 0xc) and the light map
 * value (0x532160) stay where they were rebuilt (carphys.c carPhysWaterCreate / Update, lmtint.c), called by the
 * car's handler around this hub. The burst smoke (0x52d100 -> + 0x14, started by a bullet hit 0x5086d0) is
 * src\game\burst.c's. */
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "settings.h"
#include "carphys.h"
#include "carsfx.h"
#include "cardust.h"
#ifdef RC_NATIVE_RENDER
#include "ndirt.h"
#include "nrain.h"
#endif
#include "carexh.h"
#include "carwater.h"
#include "part.h"
#include "burst.h"
#include "modern.h"

/* @ 0x532580  a slider of group 3 divided by div. With reload the variable is found or created first (0x4043a0)
 * and given the default (0x404700 -> 0x404570: a variable that the slider files did not set takes it), so a
 * missing key gives def / div; without reload a missing key gives 0. */
float sfxSlider(int reload, const char *section, const char *key, int def, float div)
{
    int v = 0;
    if (!setGetInt(section, key, &v)) {
        if (!reload)
            return 0.0f;
        v = def;
    }
    return (float)((double)(unsigned)v / (double)div);
}

/* @ 0x5317c0  the car's record: (the water records: carPhysWaterCreate, before this call) the dust emitters of
 * the wheels 0 .. 3 of a player's car, 2 and 3 of the others (0x52e170); the spray emitters of the water records
 * 0 .. 5 of a player's car, 2 and 3 of the others (0x527f90); a player's exhaust (0x5302f0); the dirt level 0; the
 * tyre traces (0x52f1c0); a player's wake (0x528e50) and waterline (0x526190); every car's burst smoke (0x52d100
 * -> + 0x14). */
CARSFX *carSfxCreate(CARPHYS *c, int player)
{
    CARSFX *s = (CARSFX *)memCalloc(1, sizeof(CARSFX));
    int i;
    c->sfx = s;
    if (!s)
        return NULL;
    for (i = player ? 0 : 2; i < 4; i++)        /* 0x531965: the wheels' dust emitters */
        dustCreateEmitter(c, player, i);
    for (i = player ? 0 : 2; i < (player ? 6 : 4); i++)     /* 0x5319c5: the spray emitters */
        sprayCreateEmitter(c, player, i);
    if (player)                                 /* 0x531a39: the exhaust, a player's car only */
        exhaustCreateEmitter(c, 1);
    else if (g_modern.aiExhaust)                /* modern ([Graphics] AiExhaust): the AI cars smoke too */
        exhaustCreateEmitter(c, 0);
    s->dirt = 0.0f;
    s->trace = traceCreate(c, player);
    if (player) {                               /* 0x531a79 */
        s->wake = wakeCreate(c);
        s->waterline = wlineCreate(c);
    }
    s->burst = burstSmokeCreate(c);             /* 0x531aa5: every car's burst smoke (src\game\burst.c) */
    return s;
}

/* @ 0x531ad0  (the dust, spray and exhaust emitters are particle objects of their own: they end when their car's
 * object is destroyed, PART message 0x7d -> the emit module's callback 5; here dustCarGone) */
void carSfxDestroy(CARPHYS *c)
{
    CARSFX *s = c->sfx;
    if (!s)
        return;
    dustCarGone(c);                             /* (also the burst smoke: its follow module answers 0) */
    s->burst = NULL;
    wakeDestroy(s->wake);                       /* 0x529000 */
    s->wake = NULL;
    wlineDestroy(s->waterline);                 /* 0x526410 */
    s->waterline = NULL;
    traceDestroy(s->trace);
    s->trace = NULL;
    memFree(s);
    c->sfx = NULL;
}

/* @ 0x531b90  the car's message 0x27b: (0x531f60 the water records and 0x532160 the light map value are called by
 * the car's handler before this) the tyre traces 0x52f310, the dirt textures by the level 0x531d90, and for a
 * player's car the wake 0x528f10 and the waterline 0x5262b0 */
void carSfxFrame(CARPHYS *c, int player, float dt)
{
    CARSFX *s = c->sfx;
    if (!s)
        return;
    traceFrame(s->trace, c, player, dt);
    carDirtUpdate(c, player);                   /* 0x531bc1: 0x531d90, the dirt textures by the level */
#ifdef RC_NATIVE_RENDER
    ndirtFrame(c, player, dt);                  /* (native renderer DepthDirt, not in the original: ndirt.c) */
#endif
    if (player) {
        wakeFrame(s->wake, c, dt);              /* 0x531be4 */
        wlineFrame(s->waterline, c, dt);        /* 0x531c0a */
    }
}

/* @ 0x531c20  the car's part of a view's pass (0x507640, after the antenna): the tyre traces 0x52f3c0, and for a
 * player's car the wake 0x528fa0 and the waterline 0x526350. own: the car is the view's player's. */
void carSfxDraw(CARPHYS *c, struct R3D_CAMERA *cam, int own, int player)
{
    CARSFX *s = c->sfx;
    if (!s)
        return;
    traceDraw(s->trace, cam, own);
    if (player) {
        wakeDraw(s->wake, c, cam);
        wlineDraw(s->waterline, c, cam);
    }
}

/* @ 0x4fcbd0 (the hub's part)  the race reset: the burst smoke stopped (0x52d260), the dirt level 0 */
void carSfxRaceReset(CARPHYS *c)
{
    if (c->sfx) {
        burstSmokeStop((EMITTER *)c->sfx->burst);
        c->sfx->dirt = 0.0f;
#ifdef RC_NATIVE_RENDER
        traceRaceReset(c->sfx->trace);
        ndirtRaceReset(c);          /* (native renderer: DepthDirt, Snow3D, CarWater; every car starts clean) */
        nrainCarReset(c);
#endif
    }
}
