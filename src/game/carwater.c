/* The car's water effects (config VIDEO / VIDEO_WaterTrace; research\reimpl\car_effects.md section 5), driven by
 * the effects' hub (carsfx.c) and reading the car's water records (0x531c80: carPhysWaterRecFull). Ported from the
 * disassembly; the arithmetic is in src\game\sfxmath.c (compared with the original by harness\sfx3test.c).
 *
 *  - The spray (0x527f90, 0x5280e0, 0x528390, 0x5288f0, 0x528b60; sliders WATER_SPRAY, spline wspr_int): a
 *    particle emitter per water record (0x5317c0: the records 0 .. 5 of a player's car, 2 and 3 of the others):
 *    flags 0, flags2 0x880 (the size by the distance line: here a constant DX x DY on the screen), rate 1, life
 *    2e6, the default texture `particle`, view -1, 200 s x rate 1 = 203 particles with 0x18 extra bytes; the life
 *    module, an emit module and a particle module of its own (id 0x3e9), the exhaust's emit function 0x530ce0
 *    (every particle at the emitter's place) and an update function. While a wheel cuts the surface and the car is
 *    faster than 15 km/h, drops are thrown up and to the wheel's outer side from the wheel's chord at the surface.
 *  - The wake (0x528e50, 0x528f10, 0x529040, 0x528fa0, 0x529a10, 0x529b90; sliders wtr_trace, spline wtr_text;
 *    players only): a quad on the water at the rear wheels (records 2, 3) and the body (record nWheels), attached
 *    to the car, narrow at the front and wide behind, its texture running with the speed.
 *  - The waterline (0x526190, 0x5262b0, 0x526450, 0x526350, 0x526b40, 0x526c40; sliders whr_horse; players only):
 *    a quad on the water where each wheel and the body's lower half (record nWheels + 1) cut the surface.
 *
 * The wake's and the waterline's material has two layers (wtr_trace + wtr_trace_alpha, whr_horse +
 * whr_horse_alpha, slot codes 0 and 1) and the flags 0x80000003 (sorted, alpha blended), drawn through 0x45b300,
 * which sends a world polygon of two layers to the driver's own function 0x461ff0 (0x45be10, the second world list
 * drawn at the camera pass's end 0x45bf60): colour = texture 0 x the vertex colour, alpha = texture 0's x the
 * vertex alpha x the second texture's alpha on the second coordinate set (the unit quad): the `_alpha` texture
 * cuts the quad's shape (rend.c worldLayers2, drv.c drvDrawPolyLayers2).
 *
 * Interim: the water records' height and normal come from water.c's stand-in ray; "a player's car" is the
 * rebuild's player racer (no second player). A missing wake texture drops the block (the original returns 0 from
 * the create and keeps the block). The particle module's message 2 branch of 0x528390 (a copy of the update
 * 0x5288f0) is not ported: the particle system never sends it (0x477180 is only called with 5). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "rend.h"
#include "geom.h"
#include "spline.h"
#include "splfile.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "r3d_camera.h"
#include "rbody.h"
#include "players.h"
#include "carphys.h"
#include "carsfx.h"
#include "part.h"
#include "carwater.h"

/* ---- the spray ---- */

static float s_colA = 200.0f;       /* 0x575dac */
static float s_colR = 200.0f;       /* 0x575db0 */
static float s_colG = 200.0f;       /* 0x575db4 */
static float s_colB = 200.0f;       /* 0x575db8 */
static float s_dx = 15.0f;          /* 0x575dbc */
static float s_dy = 15.0f;          /* 0x575dc0 */
static float s_life = 1.0f;         /* 0x575dc4 */
static float s_lifeDisp = 0.5f;     /* 0x575dc8 */
static SPRAYSET s_spray = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f};    /* 0x165b6e0 .., 0x575dcc */
static SPLENTRY *s_sprayInt;        /* 0x165b700 wspr_int */
static int s_sprayLogged, s_sprayOn;

/* @ 0x50b810  the car's speed in km/h, unrounded */
static double speedKmh(const CARPHYS *c)
{
    return sfxSpeedKmh(c->rb.vel);
}

/* @ 0x528b60  the sliders WATER_SPRAY and the spline; then the emitter's part: alpha and colour, the size (min =
 * max = DX / DY, the distances 0 and DX: a constant size), the life module's values */
static void spraySettings(EMITTER *e, int reload)
{
    s_colA = sfxSlider(reload, "WATER_SPRAY", "ColorA", 1, 1.0f);
    s_colB = sfxSlider(reload, "WATER_SPRAY", "ColorB", 1, 1.0f);
    s_colG = sfxSlider(reload, "WATER_SPRAY", "ColorG", 1, 1.0f);
    s_colR = sfxSlider(reload, "WATER_SPRAY", "ColorR", 1, 1.0f);
    s_dx = sfxSlider(reload, "WATER_SPRAY", "DX", 1, 10.0f);
    s_dy = sfxSlider(reload, "WATER_SPRAY", "DY", 1, 10.0f);
    s_life = sfxSlider(reload, "WATER_SPRAY", "TimeLife", 1, 100.0f);
    s_lifeDisp = sfxSlider(reload, "WATER_SPRAY", "TimeLifeDisp", 1, 100.0f);
    s_spray.shiftX = (float)((double)sfxSlider(reload, "WATER_SPRAY", "ShiftX", 1, 1000.0f) - 0.5f);
    s_spray.angInc = sfxSlider(reload, "WATER_SPRAY", "AngleIncidence", 1, 1.0f);
    s_spray.angIncDisp = sfxSlider(reload, "WATER_SPRAY", "AngleIncidenceDisp", 1, 1.0f);
    s_spray.angSpan = sfxSlider(reload, "WATER_SPRAY", "AngleSpan", 1, 1.0f);
    s_spray.velLen = sfxSlider(reload, "WATER_SPRAY", "VelLen", 1, 100.0f);
    s_spray.velLenDisp = sfxSlider(reload, "WATER_SPRAY", "VelLenDisp", 1, 100.0f);
    s_spray.scale = sfxSlider(reload, "WATER_SPRAY", "Scale", 1, 10.0f);
    s_spray.timeScale = sfxSlider(reload, "WATER_SPRAY", "TimeScale", 1, 100.0f);
    s_spray.oscLen = sfxSlider(reload, "WATER_SPRAY", "OscillationLen", 1, 100.0f);
    s_spray.speedDecay = sfxSlider(reload, "WATER_SPRAY", "SpeedDecay", 1, 100.0f);
    s_sprayInt = splFind("wspr_int");
    e->alpha = s_colA;
    e->r = s_colR;
    e->g = s_colG;
    e->b = s_colB;
    e->unk090 = 0.0f;
    e->sizeXMin = s_dx;
    e->sizeYMin = s_dy;
    e->sizeXMax = s_dx;
    e->sizeYMax = s_dy;
    e->distMin = 0.0f;
    e->distMax = 1.0f;
    e->distMax = s_dx;
    partLifeSet(e, s_life, s_lifeDisp);
    if (!s_sprayLogged) {           /* rebuild only */
        s_sprayLogged = 1;
        logLevel(5, "SPRAY: colour %.0f %.0f %.0f alpha %.0f, size %.2f x %.2f, life %.2f +- %.2f, ShiftX %.3f, "
                 "incidence %.0f +- %.0f, span %.0f, speed %.2f +- %.2f, scale %.2f over %.2f s, shake %.3f, "
                 "decay %.2f; spline wspr_int %s\n", s_colR, s_colG, s_colB, s_colA, s_dx, s_dy, s_life, s_lifeDisp,
                 s_spray.shiftX, s_spray.angInc, s_spray.angIncDisp, s_spray.angSpan, s_spray.velLen,
                 s_spray.velLenDisp, s_spray.scale, s_spray.timeScale, s_spray.oscLen, s_spray.speedDecay,
                 s_sprayInt && s_sprayInt->spline ? "ok" : "missing");
    }
}

/* @ 0x5280e0  the emit module. Message 5 (an object is destroyed): 0 for the emitter's car. Message 2 (a step):
 * the rate is 0 unless the record is in water (0x531c80, which also gives the record's point, the water's height
 * and the depth), the centre is not further than the wheel's radius (car data + 0x5934 + record x 0x68) from the
 * surface and the car is faster than 15 km/h; then the rate by the spline and the chord (sprayRate), the spray's
 * frame (sprayFrame) and the emitter at the record's point on the water's height. */
static int sprayEmitCb(int msg, PARTMOD *m, EMITTER *e, void *arg)
{
    SPRAYUSER *u = (SPRAYUSER *)e->user;
    CARPHYS *c = u->car;
    float pos[3], y, z[3], radius;
    double speed;
    (void)m;
    if (msg == 5)
        return u->car == (CARPHYS *)arg ? 0 : 1;
    if (msg != 2)
        return 1;
    e->rate = 0.0f;
    if (!carPhysWaterRecFull(c, u->rec, NULL, pos, NULL, &y, &u->depth))
        return 1;
    if (!c->inst || u->rec < 0 || u->rec > 5)
        return 1;
    radius = c->w[u->rec].radius;
    speed = speedKmh(c);
    if (!sprayGate(u, radius, speed))
        return 1;
    if (!s_sprayInt || !s_sprayInt->spline)
        return 1;
    e->rate = sprayRate(splEvalD(s_sprayInt->spline, (float)speed, NULL), u->chord, radius);
    mtxGetAxisZ(c->inst->matrix, z);
    sprayFrame(u, z);
    e->pos[0] = pos[0];
    e->pos[1] = y;
    e->pos[2] = pos[2];
    if (!s_sprayOn && e->rate > 0.0f) {         /* rebuild only */
        s_sprayOn = 1;
        logLevel(5, "SPRAY: first spray: record %d, rate %.1f at %.1f km/h, depth %.3f of radius %.3f (chord "
                 "%.3f), at %.2f %.2f %.2f, direction %.2f %.2f %.2f, side %.2f %.2f %.2f\n", u->rec, e->rate,
                 speed, u->depth, radius, u->chord, e->pos[0], e->pos[1], e->pos[2], u->dir[0], u->dir[1],
                 u->dir[2], u->side[0], u->side[1], u->side[2]);
    }
    return 1;
}

/* the extra bytes of a spray particle (particle + 0x70 in the original: the record's last dword is their first) */
static float *sprayExt(PARTICLE *p)
{
    return (float *)&p->unk70;
}

/* @ 0x528390  the particle module, message 5 (a new particle): sprayParticle. (Message 2: see the file header.) */
static int sprayInitCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)
{
    (void)m, (void)arg;
    if (msg != 5)
        return 1;
    sprayParticle(p, sprayExt(p), (const SPRAYUSER *)e->user, e->pos, &s_spray, rand);
    return 1;
}

/* @ 0x5288f0  the update function */
static int sprayUpdateCb(EMITTER *e, PARTICLE *p, float *dt)
{
    const SPRAYUSER *u = (const SPRAYUSER *)e->user;
    return sprayUpdate(p, sprayExt(p), u->dir, u->car->rb.vel, *dt, &s_spray, rand, gsGetMode());
}

/* @ 0x530ce0  the exhaust's emit function, which the spray shares: nothing with a rate under 1e-6; else the count
 * of the default one (0x4776e0), every particle at the emitter's place. (carexh.c keeps its own copy static.) */
static int sprayEmitFn(EMITTER *e, float dt)
{
    int n, i;
    if (e->rate < 1e-06f)
        return 1;
    n = partEmitCount(e->rate, dt, &e->frac, e->timeLeft);
    e->emitted = n;
    for (i = 0; i < n; i++) {
        PARTICLE t;
        memset(&t, 0, sizeof(t));
        memcpy(t.pos, e->pos, 12);
        if (!partSpawn(e, &t))
            return 0;
    }
    return 1;
}

/* @ 0x527f90  the spray emitter of a car's water record: nothing with VIDEO / VIDEO_WaterTrace present and 0 */
int sprayCreateEmitter(CARPHYS *c, int player, int rec)
{
    EMITTER d;
    SPRAYUSER *u;
    PARTMOD *m;
    int v;
    if (cfgGetInt("VIDEO", "VIDEO_WaterTrace", &v) && !v)
        return 1;
    memset(&d, 0, sizeof(d));
    d.flags = 0;
    d.flags2 = 0x880;
    d.life = 2000000.0f;
    d.rate = 1.0f;
    d.tex = NULL;
    d.emitFn = sprayEmitFn;
    u = (SPRAYUSER *)memCalloc(1, sizeof(SPRAYUSER));
    if (!u)
        return 0;
    d.user = u;
    d.view = -1;
    u->rec = rec;
    u->car = c;
    u->player = player;
    if ((m = partLifeModule(&d, 0.0f, 0.0f)) != NULL)
        partPartModAdd(&d, m);
    if ((m = partEmitModCreate(&d, 0x3e9, sprayEmitCb, 0, NULL)) != NULL)
        partEmitModAdd(&d, m);
    if ((m = partPartModCreate(&d, 0x3e9, sprayInitCb, 0, NULL)) != NULL)
        partPartModAdd(&d, m);
    d.update = sprayUpdateCb;
    spraySettings(&d, 1);
    return partCreate(&d, 200.0f, SPRAY_EXTRA) != NULL;
}

/* ---- the two-layer quad of the wake and the waterline ---- */

/* @ 0x529a10 / 0x526b40 (the draw)  the record's quad: the second layer's coordinates are the unit quad; the
 * material 0x80000003 with the two textures in the slots 0 and 1, through 0x45b300 (the sorted queue) */
static void waterQuadDraw(R3D_CAMERA *cam, TEXTURE *const *tex, WATERVERT *wv)
{
    RENDVERTEX v[4];
    RENDMAT m;
    int i;
    memset(&m, 0, sizeof(m));
    m.flags = 0x80000003u;
    m.nLayers = 2;
    m.layer[0] = tex[0];
    m.layer[1] = tex[1];
    wv[0].u1 = 0.0f, wv[0].v1 = 0.0f;
    wv[1].u1 = 1.0f, wv[1].v1 = 0.0f;
    wv[2].u1 = 1.0f, wv[2].v1 = 1.0f;
    wv[3].u1 = 0.0f, wv[3].v1 = 1.0f;
    m.slot[0] = 0;
    m.slot[1] = 1;
    memset(v, 0, sizeof(v));
    for (i = 0; i < 4; i++) {
        v[i].x = wv[i].pos[0];
        v[i].y = wv[i].pos[1];
        v[i].z = wv[i].pos[2];
        v[i].color = wv[i].color;
        v[i].u0 = wv[i].u0;
        v[i].v0 = wv[i].v0;
        v[i].u1 = wv[i].u1;
        v[i].v1 = wv[i].v1;
    }
    rendPolyWorld(cam, 4, v, 0, &m);
}

/* ---- the wake ---- */

typedef struct WAKEBLOCK {          /* 0xda0 bytes in the original */
    TEXTURE *tex[2];                /* +0x00 wtr_trace, wtr_trace_alpha */
    WAKEREC rec[10];                /* +0x08 by the water record's index */
} WAKEBLOCK;

static WAKESET s_wake = {0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0, 0, 0.0f, 0.51f, 1.99f};
static SPLENTRY *s_wakeText;        /* 0x165b71c wtr_text */
static int s_wakeLogged, s_wakeOn;

/* @ 0x529b90  the sliders wtr_trace (RenderY and BodyScale of the file are not read) and the spline */
static void wakeSettings(int reload)
{
    s_wake.forwZ = sfxSlider(reload, "wtr_trace", "ForwZ", 1, 100.0f);
    s_wake.backZ = sfxSlider(reload, "wtr_trace", "BackZ", 1, 100.0f);
    s_wake.forwX = sfxSlider(reload, "wtr_trace", "ForwX", 1, 100.0f);
    s_wake.backX = sfxSlider(reload, "wtr_trace", "BackX", 1, 100.0f);
    s_wake.forwZBody = sfxSlider(reload, "wtr_trace", "ForwZBody", 1, 100.0f);
    s_wake.backZBody = sfxSlider(reload, "wtr_trace", "BackZBody", 1, 100.0f);
    s_wake.forwXBody = sfxSlider(reload, "wtr_trace", "ForwXBody", 1, 100.0f);
    s_wake.backXBody = sfxSlider(reload, "wtr_trace", "BackXBody", 1, 100.0f);
    s_wake.forwA = (unsigned char)(int)sfxSlider(reload, "wtr_trace", "ForwA", 1, 1.0f);
    s_wake.backA = (unsigned char)(int)sfxSlider(reload, "wtr_trace", "BackA", 1, 1.0f);
    s_wake.duvSpeed = sfxSlider(reload, "wtr_trace", "AnimDUVSpeed", 1, 100.0f);
    s_wake.duvMin = sfxSlider(reload, "wtr_trace", "AnimDUVMin", 1, 100.0f);
    s_wake.duvMax = sfxSlider(reload, "wtr_trace", "AnimDUVMax", 1, 100.0f);
    s_wakeText = splFind("wtr_text");
    if (!s_wakeLogged) {            /* rebuild only */
        s_wakeLogged = 1;
        logLevel(5, "WAKE: ForwZ %.2f BackZ %.2f ForwX %.2f BackX %.2f, body %.2f %.2f %.2f %.2f, alpha %d / %d, "
                 "v length %.2f .. %.2f at %.2f / s; spline wtr_text %s\n", s_wake.forwZ, s_wake.backZ, s_wake.forwX,
                 s_wake.backX, s_wake.forwZBody, s_wake.backZBody, s_wake.forwXBody, s_wake.backXBody, s_wake.forwA,
                 s_wake.backA, s_wake.duvMin, s_wake.duvMax, s_wake.duvSpeed,
                 s_wakeText && s_wakeText->spline ? "ok" : "missing");
    }
}

/* @ 0x528e50  the wake's block of a player's car: nothing with VIDEO / VIDEO_WaterTrace present and 0 */
void *wakeCreate(CARPHYS *c)
{
    WAKEBLOCK *b;
    int v, i;
    (void)c;
    if (cfgGetInt("VIDEO", "VIDEO_WaterTrace", &v) && !v)
        return NULL;
    b = (WAKEBLOCK *)memCalloc(1, sizeof(WAKEBLOCK));
    if (!b)
        return NULL;
    for (i = 0; i < 10; i++)
        b->rec[i].active = 0;
    b->tex[0] = texFind("wtr_trace");
    b->tex[1] = b->tex[0] ? texFind("wtr_trace_alpha") : NULL;
    if (!b->tex[0] || !b->tex[1]) {
        logLevel(5, "WAKE: texture %s not found, no wake\n", b->tex[0] ? "wtr_trace_alpha" : "wtr_trace");
        memFree(b);
        return NULL;
    }
    wakeSettings(1);
    return b;
}

/* @ 0x529000 */
void wakeDestroy(void *block)
{
    if (block)
        memFree(block);
}

/* @ 0x529040  a wake record's frame: the water record (0x531c80), the car's speed (0x50b810), the body's velocity
 * at the record's point (0x474ed0), the car's x and z axes; then wakeGate / wakeStart / wakeQuad */
static void wakeRecUpdate(CARPHYS *c, int recIdx, WAKEREC *rec, float dt)
{
    float radius, pos[3], normal[3], y, depth, vel[3], x[3], z[3];
    const float *m = c->inst->matrix;
    double speed, spl = 0.0;
    int was = rec->active, in, has = 0, rnd[2];
    in = carPhysWaterRecFull(c, recIdx, &radius, pos, normal, &y, &depth);
    speed = speedKmh(c);
    rbPointVelocity(&c->rb, pos, vel);
    x[0] = m[0], x[1] = m[1], x[2] = m[2];      /* 0x406640 */
    mtxGetAxisZ(m, z);
    if (!wakeGate(rec, in, &depth, radius, speed, vel, z))
        return;
    if (!was) {
        rnd[0] = rand();
        rnd[1] = rand();
        wakeStart(rec, &s_wake, rnd);
    }
    if (s_wakeText && s_wakeText->spline) {
        has = 1;
        spl = splEvalD(s_wakeText->spline, (float)speed, NULL);
    }
    wakeQuad(rec, recIdx, depth, radius, (float)speed, pos, normal, y, x, z, has, spl, dt, &s_wake);
    if (!s_wakeOn) {                /* rebuild only */
        s_wakeOn = 1;
        logLevel(5, "WAKE: first quad: record %d, %s, %.1f km/h, depth %.3f of radius %.3f, water y %.3f; corners "
                 "%.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f, alpha %u / %u\n", recIdx,
                 rec->fwd ? "forwards" : "backwards", speed, depth, radius, y, rec->v[0].pos[0], rec->v[0].pos[1],
                 rec->v[0].pos[2], rec->v[1].pos[0], rec->v[1].pos[1], rec->v[1].pos[2], rec->v[2].pos[0],
                 rec->v[2].pos[1], rec->v[2].pos[2], rec->v[3].pos[0], rec->v[3].pos[1], rec->v[3].pos[2],
                 rec->v[0].color >> 24, rec->v[2].color >> 24);
    }
}

/* @ 0x528f10  the records of the rear wheels 2 and 3 and of the body (index nWheels); not while the gmp is idle */
int wakeFrame(void *block, CARPHYS *c, float dt)
{
    WAKEBLOCK *b = (WAKEBLOCK *)block;
    if (gmpIsGMPIdle())
        return 1;
    if (!b || !c->inst)
        return 1;
    wakeRecUpdate(c, 2, &b->rec[2], dt);
    wakeRecUpdate(c, 3, &b->rec[3], dt);
    if (c->nWheels >= 0 && c->nWheels < 10)
        wakeRecUpdate(c, c->nWheels, &b->rec[c->nWheels], dt);
    return 1;
}

/* @ 0x528fa0  the car's wake in a view: the body's record first, then the rear wheels' (0x529a10 each) */
void wakeDraw(void *block, const CARPHYS *c, R3D_CAMERA *cam)
{
    WAKEBLOCK *b = (WAKEBLOCK *)block;
    if (!b)
        return;
    if (c->nWheels >= 0 && c->nWheels < 10 && b->rec[c->nWheels].active)
        waterQuadDraw(cam, b->tex, b->rec[c->nWheels].v);
    if (b->rec[2].active)
        waterQuadDraw(cam, b->tex, b->rec[2].v);
    if (b->rec[3].active)
        waterQuadDraw(cam, b->tex, b->rec[3].v);
}

/* ---- the waterline ---- */

typedef struct WLINEBLOCK {         /* 0xd00 bytes in the original */
    TEXTURE *tex[2];                /* +0x00 whr_horse, whr_horse_alpha */
    WLINEREC rec[10];               /* +0x08 by the water record's index */
} WLINEBLOCK;

static WLINESET s_wline = {0.0f, 1.0f, 0.0f, 1.0f, 0, 0.0f, 0.0f};
static const float s_tyreWidth[4] = {0.95f, 1.07f, 1.25f, 1.35f};  /* 0x573c20 (0x50bf50; as cartrace.c) */
static int s_wlineLogged, s_wlineOn;

/* @ 0x526c40  the sliders whr_horse (BackZ / BackX / BackA and their Body ones of the file are not read) */
static void wlineSettings(int reload)
{
    s_wline.forwZ = sfxSlider(reload, "whr_horse", "ForwZ", 1, 100.0f);
    s_wline.forwX = sfxSlider(reload, "whr_horse", "ForwX", 1, 100.0f);
    s_wline.forwZBody = sfxSlider(reload, "whr_horse", "ForwZBody", 1, 100.0f);
    s_wline.forwXBody = sfxSlider(reload, "whr_horse", "ForwXBody", 1, 100.0f);
    s_wline.forwA = (unsigned char)(int)sfxSlider(reload, "whr_horse", "ForwA", 1, 1.0f);
    s_wline.normalOffset = sfxSlider(reload, "whr_horse", "NormalOffset", 1, 1000.0f);
    s_wline.animDelay = sfxSlider(reload, "whr_horse", "AnimDelay", 1, 100.0f);
    if (!s_wlineLogged) {           /* rebuild only */
        s_wlineLogged = 1;
        logLevel(5, "WATERLINE: ForwZ %.2f ForwX %.2f, body %.2f %.2f, alpha %d, normal offset %.3f, step every "
                 "%.2f s\n", s_wline.forwZ, s_wline.forwX, s_wline.forwZBody, s_wline.forwXBody, s_wline.forwA,
                 s_wline.normalOffset, s_wline.animDelay);
    }
}

/* @ 0x526190  the waterline's block of a player's car: nothing with VIDEO / VIDEO_WaterTrace present and 0; a
 * missing texture frees the block */
void *wlineCreate(CARPHYS *c)
{
    WLINEBLOCK *b;
    int v, i;
    (void)c;
    if (cfgGetInt("VIDEO", "VIDEO_WaterTrace", &v) && !v)
        return NULL;
    b = (WLINEBLOCK *)memCalloc(1, sizeof(WLINEBLOCK));
    if (!b)
        return NULL;
    for (i = 0; i < 10; i++)
        b->rec[i].active = 0;
    b->tex[0] = texFind("whr_horse");
    b->tex[1] = b->tex[0] ? texFind("whr_horse_alpha") : NULL;
    if (!b->tex[0] || !b->tex[1]) {
        logLevel(5, "WATERLINE: texture %s not found, no waterline\n", b->tex[0] ? "whr_horse_alpha" : "whr_horse");
        memFree(b);
        return NULL;
    }
    wlineSettings(1);
    return b;
}

/* @ 0x526410 */
void wlineDestroy(void *block)
{
    if (block)
        memFree(block);
}

/* @ 0x526450  a waterline record's frame: the water record (0x531c80); for the body's lower half (index nWheels +
 * 1) the car's z and y axes, for a wheel its rolling direction and axle (0x4efb20) and the tyres' width (0x50bca0
 * -> 0x50bf50: 100 for an unknown tyre set); then wlineUpdate */
static void wlineRecUpdate(CARPHYS *c, int idx, WLINEREC *rec, float dt)
{
    float radius, pos[3], normal[3], y, depth, dir[3], aux[3], width = 0.0f;
    int body = idx == c->nWheels + 1, in;
    in = carPhysWaterRecFull(c, idx, &radius, pos, normal, &y, &depth);
    if (body) {
        mtxGetAxisZ(c->inst->matrix, dir);
        mtxGetAxisY(c->inst->matrix, aux);
    } else {
        carPhysWheelDirAxis(c, idx, dir, aux);
        width = c->tyres >= 0 && c->tyres <= 3 ? s_tyreWidth[c->tyres] : 100.0f;
    }
    if (!wlineUpdate(rec, body, in, depth, radius, pos, normal, y, dir, aux, width, dt, &s_wline))
        return;
    if (!s_wlineOn) {               /* rebuild only */
        s_wlineOn = 1;
        logLevel(5, "WATERLINE: first quad: record %d%s, depth %.3f of radius %.3f, water y %.3f; corners %.2f %.2f "
                 "%.2f / %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f, alpha %u\n", idx, body ? " (body)" : "",
                 depth, radius, y, rec->v[0].pos[0], rec->v[0].pos[1], rec->v[0].pos[2], rec->v[1].pos[0],
                 rec->v[1].pos[1], rec->v[1].pos[2], rec->v[2].pos[0], rec->v[2].pos[1], rec->v[2].pos[2],
                 rec->v[3].pos[0], rec->v[3].pos[1], rec->v[3].pos[2], rec->v[0].color >> 24);
    }
}

/* @ 0x5262b0  the records of the wheels 0 .. 3 (4 and 5 of a car with more than four) and of the body's lower
 * half (index nWheels + 1) */
int wlineFrame(void *block, CARPHYS *c, float dt)
{
    WLINEBLOCK *b = (WLINEBLOCK *)block;
    int i;
    if (!b || !c->inst)
        return 1;
    for (i = 0; i < 4; i++)
        wlineRecUpdate(c, i, &b->rec[i], dt);
    if (c->nWheels > 4) {
        wlineRecUpdate(c, 4, &b->rec[4], dt);
        wlineRecUpdate(c, 5, &b->rec[5], dt);
    }
    if (c->nWheels + 1 >= 0 && c->nWheels + 1 < 10)
        wlineRecUpdate(c, c->nWheels + 1, &b->rec[c->nWheels + 1], dt);
    return 1;
}

/* @ 0x526350  the car's waterline in a view: the wheels' records, then the body's (0x526b40 each) */
void wlineDraw(void *block, const CARPHYS *c, R3D_CAMERA *cam)
{
    WLINEBLOCK *b = (WLINEBLOCK *)block;
    int i;
    if (!b)
        return;
    for (i = 0; i < 4; i++)
        if (b->rec[i].active)
            waterQuadDraw(cam, b->tex, b->rec[i].v);
    if (c->nWheels > 4) {
        if (b->rec[4].active)
            waterQuadDraw(cam, b->tex, b->rec[4].v);
        if (b->rec[5].active)
            waterQuadDraw(cam, b->tex, b->rec[5].v);
    }
    i = c->nWheels + 1;
    if (i >= 0 && i < 10 && b->rec[i].active)
        waterQuadDraw(cam, b->tex, b->rec[i].v);
}
