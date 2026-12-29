/* The environment's effects set up at GMP_INIT_MAP by the game system 'GSYS' (0x4a3c90, case 0x6b at 0x4a4135:
 * 0x52b610, 0x52c520, 0x52b8c0, 0x52b950, 0x52c280, 0x5350a0) and animated by its GMP_TIMER (0x4a3d1a / 0x4a3d26:
 * 0x52b9d0, 0x52c2f0, not while the gmp is idle), ended by its GMP_TERM_MAP (0x52b9b0, 0x52c2e0). Rebuilt:
 *  - the tyre marks (0x52b610 / 0x52b630; the colours 0x52b6b0 are in lvlmath.c);
 *  - the trees (0x52c520 / 0x52c540 / 0x52c590): an environment object drawn blended (draw bit 1) whose first face's
 *    first layer (0x46fa50, BAS1) is a texture named flora_.. gets the collision's NC flag 0x200000 on its tree;
 *  - the hatch smoke (0x52b8c0 / 0x52b910, 0x530dd0 .. 0x531160): unless VIDEO / VIDEO_HatchSmokeEff is 0, a smoke
 *    emitter (texture `dust`, sliders HATCH_SMOKE of Settings\hatch_smoke.ini) above every object whose name holds
 *    KOOLER (beach_4 4, country_4 2, urban_1 2, urban_2 2);
 *  - the turning radars (0x52b950 / 0x52baa0 / 0x52bbc0, frame 0x52b9d0): unless Video / VIDEO_AnimObj is 0, the
 *    objects under every radar_ZRK object (beach_4, urban_2) turn about the vertical through the middle of its
 *    `center` child, 60 degrees a second of the race clock (0x4a0e90);
 *  - the submarines (0x52c280 / 0x52c3c0 / 0x52c460, frame 0x52c2f0): unless Video / VIDEO_AnimObj is 0, every
 *    object whose name holds SUBMARINE (beach_4 SUBMARINE_NC) rises and sinks: y = cos(clock x T) x DY + Y0 with
 *    the sliders Submarine / Y0 (negated), DY, T (all / 100) of Settings\submarine.ini.
 * The animated objects' vertices are in world space (flag 0x10); the animation clears the flag and writes their
 * world matrix (the draw then takes it as the object's transform, drv3d.c), as the original.
 * Interim: 'GSYS' itself is not rebuilt; these are called from the scene's GMP_INIT_MAP / GMP_TERM_MAP (gmscene.c,
 * after the environment's conversion like the original's) and the race's GMP_TIMER (race.c, before the race clock
 * advances like GSYS's). The hatch smoke's view test (0x5350f0: the object's view mask + 0xc) reads the mask of the
 * visibility zones (0x481700 / 0x481860), which the rebuild does not keep (always -1): the smoke is emitted
 * whatever the view zone. Not rebuilt of the sequence: 0x5350a0 / 0x5350d0 (a 200 x 5000 query buffer of the
 * collision, 0x452f10 / 0x453040). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "drv.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "lvlobj.h"
#include "gmview.h"
#include "settings.h"
#include "racelogic.h"
#include "carsfx.h"
#include "part.h"
#include "burst.h"
#include "wspl.h"

double x87_cos(double x);
void mtxSetRotY(float *m, float deg);                           /* 0x40cc60 */
void mtxTranslate(float *m, float x, float y, float z, int mode);  /* 0x40c880 */

/* @ 0x52b630  an object whose name holds "_trace" (0x576078): with Video / RenderQual above 1 its children get
 * the marks' colours, else its tree is hidden (flags 0x200004: 4 is skipped by the draw's test 0x457650, 0x200000
 * no collision); other objects: their children are looked at */
static int traceObj(R3DOBJ *o, void *param)
{
    int qual = 0;
    if (!strstr(o->name, "_trace"))
        return objForAllChild(o, traceObj, param);
    if (cfgGetInt("Video", "RenderQual", &qual) && (unsigned)qual > 1) {     /* (an unsigned compare) */
        objForAllChild(o, traceColors, NULL);
        return 1;
    }
    objOrFlags(o, 0x200004);
    return 1;
}

/* @ 0x52b610 */
void envTraceInit(void)
{
    if (g_scene)                        /* (the original reads the scene without a test) */
        objForAllChild(g_scene->env, traceObj, NULL);
}

/* ---- the trees ---- */

/* @ 0x52c590  drawn blended (draw bit 1) and the first face's first layer (BAS1 of 0x46fa50) is a flora_ texture */
static int isTree(R3DOBJ *o)
{
    LAYERSETUP ls;
    int i, n;
    if (!(o->draw & 1))
        return 0;
    n = o->nFaces > 0 ? 1 : o->nFaces;
    for (i = 0; i < n; i++) {
        const R3DFACE *f = &o->faces[i];
        memset(&ls, 0, sizeof(ls));
        matSortLayers(f->nLayers, f->tex, (const unsigned *)f->slot, &ls);
        if (ls.tex[0] && strstr(ls.tex[0]->name, "flora_"))       /* 0x5761a4 */
            return 1;
    }
    return 0;
}

static int s_trees;                 /* rebuild only: the count for the log */

/* @ 0x52c540 */
static int treeObj(R3DOBJ *o, void *param)
{
    if (isTree(o)) {
        logLevel(5, "think that object '%s' is a tree node: reset collision\n", o->name);  /* 0x57616c */
        objOrFlags(o, 0x200000);
        s_trees++;
    }
    objForAllChild(o, treeObj, param);
    return 1;
}

/* @ 0x52c520 */
void envTreesInit(void)
{
    s_trees = 0;
    if (g_scene && g_scene->env)
        objForAllChild(g_scene->env, treeObj, NULL);
}

/* ---- the hatch smoke ---- */

static HATCHSET s_hatch = {1.08f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 5.0f, 5.0f};    /* 0x5765dc .. (data defaults) */
static float s_hatchIntensity = 1.0f;   /* 0x5765c4 */
static float s_hatchDX, s_hatchDY;      /* 0x5765d4, 0x5765d8 */
static float s_hatchRGBA[4];            /* 0x165caa8 .. 0x165cab4 */
static float s_hatchShiftY;             /* 0x165cab8 */
static float s_hatchZOffset;            /* 0x165cac0 ZOffset - 2 */
static int s_nHatch;                    /* rebuild only: the count for the log */

typedef struct HATCHUSER {              /* the emitter's user data (0x402ab0(1, 4)) */
    R3DOBJ *obj;
} HATCHUSER;

/* @ 0x531160  the sliders HATCH_SMOKE and the emitter's part of them: size, colour, z bias, life; the place the
 * middle of the object's box raised by ShiftY */
static void hatchSettings(EMITTER *e, int reload)
{
    const HATCHUSER *u = (const HATCHUSER *)e->user;
    s_hatchIntensity = sfxSlider(reload, "HATCH_SMOKE", "Intensity", 1, 1.0f);
    s_hatch.timePart = sfxSlider(reload, "HATCH_SMOKE", "TimePart", 1, 100.0f);
    s_hatch.timePartDisp = sfxSlider(reload, "HATCH_SMOKE", "TimePartDisp", 1, 100.0f);
    s_hatch.speedY = sfxSlider(reload, "HATCH_SMOKE", "SpeedY", 1, 100.0f);
    s_hatch.speedDecay = sfxSlider(reload, "HATCH_SMOKE", "SpeedDecay", 1, 100.0f);
    s_hatchDX = sfxSlider(reload, "HATCH_SMOKE", "DX", 1, 10.0f);
    s_hatchDY = sfxSlider(reload, "HATCH_SMOKE", "DY", 1, 10.0f);
    s_hatch.twist = sfxSlider(reload, "HATCH_SMOKE", "TwistSpeed", 1, 100.0f);
    s_hatch.dynScale = sfxSlider(reload, "HATCH_SMOKE", "DynamicScale", 1, 10.0f);
    s_hatch.dynScaleTime = sfxSlider(reload, "HATCH_SMOKE", "DynamicScaleTime", 1, 100.0f);
    s_hatchRGBA[0] = sfxSlider(reload, "HATCH_SMOKE", "ColorR", 1, 1.0f);
    s_hatchRGBA[1] = sfxSlider(reload, "HATCH_SMOKE", "ColorG", 1, 1.0f);
    s_hatchRGBA[2] = sfxSlider(reload, "HATCH_SMOKE", "ColorB", 1, 1.0f);
    s_hatchRGBA[3] = sfxSlider(reload, "HATCH_SMOKE", "ColorA", 1, 1.0f);
    s_hatchShiftY = sfxSlider(reload, "HATCH_SMOKE", "ShiftY", 1, 100.0f);
    s_hatch.shiftXZ = sfxSlider(reload, "HATCH_SMOKE", "ShiftXZ", 1, 100.0f);
    s_hatchZOffset = (float)((double)sfxSlider(reload, "HATCH_SMOKE", "ZOffset", 1, 100.0f) - 2.0);
    e->sizeXMin = s_hatchDX;
    e->sizeYMin = s_hatchDY;
    e->r = s_hatchRGBA[0];
    e->g = s_hatchRGBA[1];
    e->b = s_hatchRGBA[2];
    e->alpha = s_hatchRGBA[3];
    e->bias = s_hatchZOffset;
    partLifeSet(e, s_hatch.timePart, s_hatch.timePartDisp);
    if (u && u->obj) {
        const float *b = u->obj->bbox;
        e->pos[0] = (b[0] + b[3]) * 0.5f;
        e->pos[1] = (b[4] + b[1]) * 0.5f;
        e->pos[2] = (b[5] + b[2]) * 0.5f;
        e->pos[1] = s_hatchShiftY + e->pos[1];
    }
}

/* @ 0x5350f0  a view may see the object (its view mask + 0xc; see the file header) */
static int objSeenByAView(const R3DOBJ *o)
{
    int i;
    if (!o)
        return 0;
    for (i = 0; i < viewCount(); i++)
        if ((unsigned)o->id & (1u << (i & 0x1f)))
            return 1;
    return 0;
}

/* @ 0x530fb0  the emit module: message 2 (a step): Intensity particles a second while a view may see the object */
static int hatchEmitCb(int msg, PARTMOD *m, EMITTER *e, void *arg)
{
    const HATCHUSER *u = (const HATCHUSER *)e->user;
    (void)m, (void)arg;
    if (msg == 2) {
        e->rate = 0.0f;
        if (u && objSeenByAView(u->obj))
            e->rate = s_hatchIntensity;
    }
    return 1;
}

/* @ 0x530ff0  the particle module: message 5 (a new particle) */
static int hatchInitCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)
{
    (void)m, (void)e, (void)arg;
    if (msg == 5)
        hatchParticle(p, &s_hatch, rand);
    return 1;
}

/* @ 0x530f00  the draw callback: the size grows */
static int hatchDrawCb(EMITTER *e, PARTICLE *p, float *hx, float *hy, unsigned *color)
{
    double f = hatchGrow(p->life, p->lifeLeft, &s_hatch);
    (void)e, (void)color;
    *hx = (float)(f * *hx);
    *hy = (float)(f * *hy);
    return 1;
}

/* @ 0x5310b0  the update: the twist, the place by the velocity, the velocity x SpeedDecay (= 0x52c860) */
static int hatchUpdateCb(EMITTER *e, PARTICLE *p, float *dt)
{
    (void)e;
    burstDustStep(p, *dt, s_hatch.speedDecay);
    return 1;
}

/* @ 0x530ce0  the exhaust's emit function (shared; see wspl.c) */
static int hatchEmitFn(EMITTER *e, float dt)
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

/* @ 0x530dd0  the smoke emitter of a KOOLER object: flags 0, flags2 0x800, life 2e6, texture `dust`, every view;
 * the emit module, the life module, the particle module; 1000 s of pool at rate 1 */
static int hatchCreate(R3DOBJ *obj)
{
    EMITTER d;
    HATCHUSER *u;
    PARTMOD *m;
    memset(&d, 0, sizeof(d));
    d.flags = 0;
    d.flags2 = 0x800;
    d.life = 2000000.0f;            /* 0x49f42400 */
    d.tex = texFind("dust");        /* 0x5761e0 */
    d.drawCb = hatchDrawCb;
    d.emitFn = hatchEmitFn;
    d.view = -1;
    u = (HATCHUSER *)memCalloc(1, sizeof(HATCHUSER));
    if (!u)
        return 0;
    u->obj = obj;
    d.user = u;
    if ((m = partEmitModCreate(&d, 0x3e9, hatchEmitCb, 0, NULL)) != NULL)
        partEmitModAdd(&d, m);
    if ((m = partLifeModule(&d, 0.0f, 0.0f)) != NULL)
        partPartModAdd(&d, m);
    if ((m = partPartModCreate(&d, 0x3e9, hatchInitCb, 0, NULL)) != NULL)
        partPartModAdd(&d, m);
    d.update = hatchUpdateCb;
    hatchSettings(&d, 1);
    d.rate = 1.0f;
    if (!partCreate(&d, 1000.0f, 0))
        return 0;
    s_nHatch++;
    logLevel(5, "HATCH: smoke above %s at %.2f %.2f %.2f (0x530dd0)\n", obj->name, d.pos[0], d.pos[1], d.pos[2]);
    return 1;
}

/* @ 0x52b910 */
static int hatchObj(R3DOBJ *o, void *param)
{
    if (strstr(o->name, "KOOLER")) {    /* 0x576080 */
        hatchCreate(o);
        return 1;
    }
    return objForAllChild(o, hatchObj, param);
}

/* @ 0x52b8c0 */
int envHatchSmokeInit(void)
{
    int v;
    s_nHatch = 0;
    if (cfgGetInt("VIDEO", "VIDEO_HatchSmokeEff", &v) && v == 0)
        return 1;
    if (!g_scene || !g_scene->env)
        return 1;
    return objForAllChild(g_scene->env, hatchObj, NULL);
}

/* ---- the radars ---- */

#define RADAR_MAX 10

typedef struct RADAR {              /* 0x165c558: 0x10 bytes */
    R3DOBJ *obj;
    float centre[3];
} RADAR;

static RADAR s_radar[RADAR_MAX];
static float s_radarAngle;          /* 0x165c5f8 */
static int s_nRadar;                /* 0x165c5fc */

/* @ 0x52bbc0 */
static int radarAdd(R3DOBJ *o, const float *c)
{
    if (s_nRadar > 9) {
        logErr("too many radars is found");                 /* 0x5760d8 */
        return 0;
    }
    s_radar[s_nRadar].obj = o;
    s_radar[s_nRadar].centre[0] = c[0];
    s_radar[s_nRadar].centre[1] = c[1];
    s_radar[s_nRadar].centre[2] = c[2];
    s_nRadar++;
    return 1;
}

/* @ 0x52baa0  a radar_ZRK object: its first child must be named center..; the middle of that child's box is the
 * axis; the turning objects are the first child of the center's next sibling and that child's next sibling (or,
 * without children, the center's next sibling itself) */
static int radarObj(R3DOBJ *o, void *param)
{
    R3DOBJ *center, *t;
    float c[3];
    if (!strstr(o->name, "radar_ZRK"))                      /* 0x5760cc */
        return objForAllChild(o, radarObj, param);
    center = o->child;
    if (!center || !strstr(center->name, "center") || !(t = center->next)) {   /* 0x5760c4 */
        logErr("bad radar format - no radar initializing"); /* 0x576088 */
        return 1;
    }
    c[0] = (center->bbox[0] + center->bbox[3]) * 0.5f;
    c[1] = (center->bbox[4] + center->bbox[1]) * 0.5f;
    c[2] = (center->bbox[5] + center->bbox[2]) * 0.5f;
    if (t->child) {
        radarAdd(t->child, c);
        t = t->child->next;
    }
    if (t)
        radarAdd(t, c);
    logLevel(5, "find radar: %s\n", o->name);              /* 0x5760b4 */
    logLevel(5, "RADAR: %s turns about x %.2f z %.2f (y %.2f)\n", o->name, c[0], c[2], c[1]);  /* rebuild only */
    return 1;
}

/* @ 0x52b950 */
int envRadarInit(void)
{
    int v;
    s_radarAngle = 0.0f;
    s_nRadar = 0;
    if (cfgGetInt("Video", "VIDEO_AnimObj", &v) && v == 0)
        return 1;
    if (!g_scene || !g_scene->env)
        return 1;
    return objForAllChild(g_scene->env, radarObj, NULL);
}

/* @ 0x52b9d0  the radars' frame: the angle = race clock x 60 degrees; each object's world matrix the turn about
 * the vertical through the centre (0x40c550's wrapped angle is computed and not used) */
static void radarFrame(void)
{
    float m[16];
    int i;
    s_radarAngle = (float)((double)raceClock() * 60.0f);   /* 0x554558 */
    mtxSetRotY(m, s_radarAngle);
    for (i = 0; i < s_nRadar; i++) {
        R3DOBJ *o = s_radar[i].obj;
        o->flags &= ~0x10u;
        memcpy(o->world, m, sizeof(m));
        mtxTranslate(o->world, -s_radar[i].centre[0], 0.0f, -s_radar[i].centre[2], MTX_PRE);
        mtxTranslate(o->world, s_radar[i].centre[0], 0.0f, s_radar[i].centre[2], MTX_POST);
    }
}

/* ---- the submarines ---- */

#define SUB_MAX 10

typedef struct SUBMARINE {          /* 0x165c608: 0x1c bytes */
    R3DOBJ *obj;
    float bbox[6];                  /* its box at the start */
} SUBMARINE;

static SUBMARINE s_sub[SUB_MAX];
static int s_nSub;                  /* 0x165c72c */
static float s_subDY;               /* 0x165c720 DY / 100 */
static float s_subY0;               /* 0x165c724 -Y0 / 100 */
static float s_subT;                /* 0x165c728 T / 100 */

/* @ 0x52c460  the sliders Submarine (group 3, Settings\submarine.ini); a missing key keeps the value */
static void subSettings(void)
{
    int v;
    if (setGetInt("Submarine", "Y0", &v))                   /* 0x57615c / 0x576168 */
        s_subY0 = (float)((double)(unsigned)v * -0.01);
    if (setGetInt("Submarine", "DY", &v))
        s_subDY = (float)((double)(unsigned)v * 0.01);
    if (setGetInt("Submarine", "T", &v))
        s_subT = (float)((double)v * 0.01);
}

/* @ 0x52c3c0 */
static int subObj(R3DOBJ *o, void *param)
{
    if (!strstr(o->name, "SUBMARINE"))                      /* 0x57614c */
        return objForAllChild(o, subObj, param);
    if (s_nSub > 9) {
        logErr("too many Submarines is found");             /* 0x57612c */
        return 0;
    }
    s_sub[s_nSub].obj = o;
    memcpy(s_sub[s_nSub].bbox, o->bbox, sizeof(s_sub[s_nSub].bbox));
    s_nSub++;
    logLevel(5, "find Submarine: %s\n", o->name);           /* 0x576118 */
    logLevel(5, "SUBMARINE: %s box %.1f %.1f %.1f .. %.1f %.1f %.1f\n", o->name, o->bbox[0], o->bbox[1], o->bbox[2],
             o->bbox[3], o->bbox[4], o->bbox[5]);           /* rebuild only */
    return 1;
}

/* @ 0x52c280 */
int envSubmarineInit(void)
{
    int v;
    s_nSub = 0;
    if (cfgGetInt("Video", "VIDEO_AnimObj", &v) && v == 0)
        return 1;
    subSettings();
    if (!g_scene || !g_scene->env)
        return 1;
    objForAllChild(g_scene->env, subObj, NULL);
    if (s_nSub)                     /* rebuild only */
        logLevel(5, "SUBMARINE: y = cos(clock x %.2f) x %.2f + %.2f (Settings\\submarine.ini)\n", s_subT, s_subDY,
                 s_subY0);
    return 1;
}

/* @ 0x52c2f0  the submarines' frame: the world matrix a lift by y, the box the start one lifted by y */
static void subFrame(void)
{
    static const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};     /* 0x55e940 */
    int i;
    for (i = 0; i < s_nSub; i++) {
        R3DOBJ *o = s_sub[i].obj;
        float y = (float)(x87_cos((double)raceClock() * s_subT) * s_subDY + s_subY0);
        o->flags &= ~0x10u;
        memcpy(o->world, ident, sizeof(ident));
        mtxTranslate(o->world, 0.0f, y, 0.0f, MTX_POST);
        memcpy(o->bbox, s_sub[i].bbox, sizeof(o->bbox));
        o->bbox[1] = y + o->bbox[1];
        o->bbox[4] = y + o->bbox[4];
    }
}

/* ---- GSYS's other messages ---- */

/* @ 0x52b9b0 + 0x52c2e0  GMP_TERM_MAP */
void envAnimTerm(void)
{
    s_radarAngle = 0.0f;
    s_nRadar = 0;
    s_nSub = 0;
}

/* @ 0x4a3d0b .. 0x4a3d2b  GSYS GMP_TIMER while the gmp is not idle: 0x52b9d0, 0x52c2f0 */
void envAnimFrame(void)
{
    if (gmpIsGMPIdle())
        return;
    radarFrame();
    subFrame();
}

#ifdef RC_NATIVE_RENDER
/* (native renderer DepthParticles, not in the original) a hatch's steam */
int hatchOwns(const EMITTER *e)
{
    return e->drawCb == hatchDrawCb;
}
#endif
