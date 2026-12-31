/* A car's look (0x50bcd0 - 0x50c5xx): its upgrades on the model and its paint. A car model has four alternative
 * parts of each upgrade: booster_1 .. booster_4 (the engine's resonators, with booster_<n>_end where the flames
 * come out) and compressor_1 .. compressor_4 (the boosters); only the chosen one stays visible, the others get the
 * hidden flag 4 (the renderer skips their trees). The tires change the tires' texture (the faces whose base texture
 * starts with "tire3", the 2nd car "tire2", get tire<..>_<n>) and the wheels' width (0x50bfb0), the paint the
 * car_askin / car_bskin textures (car_askin<car><paint>).
 * The numbers come from the player's profile (PLAYER.cars[car]: owned, booster, engine, tires, paint; 0x4acb20)
 * when the player has the car, else every upgrade 0 (the menus' default look). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "rc_base.h"
#include "tex.h"
#include "rend.h"
#include "drv.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "players.h"
#include "gmrapv.h"
#include "carsetup.h"
#include "carparts.h"
#include "modcars.h"
#include "rbody.h"

void mtxScale(float *m, float x, float y, float z, int mode);      /* 0x40c9a0 */

typedef struct CARUPG {             /* 0xb0 bytes: the game car's +0xe454 + model * 0xb0, else on the stack */
    unsigned engine;                /* +0x00 the resonator: booster_<n> */
    unsigned booster;               /* +0x04 compressor_<n> */
    unsigned tire;                  /* +0x08 */
    unsigned paint;                 /* +0x0c */
    float endPos[4][3];             /* +0x10 the resonators' ends in the car's space (the race's flames) */
    float endDir[4][3];             /* +0x40 */
    TEXTURE *tireTex[4];            /* +0x70 */
    R3DOBJ *resonator[4];           /* +0x80 booster_<n> */
    R3DOBJ *resonatorEnd[4];        /* +0x90 booster_<n>_end */
    R3DOBJ *compressor[4];          /* +0xa0 compressor_<n> */
} CARUPG;

static const char *const s_resonators[4] = {"booster_1", "booster_2", "booster_3", "booster_4"};    /* 0x573c6c */
static const char *const s_resonatorEnds[4] = {"booster_1_end", "booster_2_end", "booster_3_end",
                                               "booster_4_end"};                                     /* 0x573c7c */
static const char *const s_compressors[4] = {"compressor_1", "compressor_2", "compressor_3",
                                             "compressor_4"};                                        /* 0x573c8c */
static const char *const s_tires[3][5] = {                                                          /* 0x573c30 */
    {"tire3", "tire3_1", "tire3_2", "tire3_3", "tire3_4"},
    {"tire2", "tire2_1", "tire2_2", "tire2_3", "tire2_4"},
    {"tire3", "tire3_1", "tire3_2", "tire3_3", "tire3_4"},
};
static const char *const s_wheels[6] = {"WHEEL_FRONT_LEFT", "WHEEL_FRONT_RIGHT", "WHEEL_REAR_LEFT",
                                        "WHEEL_REAR_RIGHT", "WHEEL_MIDDLE_LEFT", "WHEEL_MIDDLE_RIGHT"};
static const float s_tireWidth[4] = {0.95f, 1.07f, 1.25f, 1.35f};                                  /* 0x573c20 */

/* ---- tree helpers ---- */

typedef struct NAMEFIND {
    const char *name;               /* 0x7228ec */
    R3DOBJ *found;
} NAMEFIND;

/* @ 0x451460 */
static int findName(R3DOBJ *o, void *param)
{
    NAMEFIND *f = (NAMEFIND *)param;
    if (!strcmp(o->name, f->name)) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, findName, param);
}

/* @ 0x4513e0  an object of the tree by its name */
static R3DOBJ *objFindName(R3DOBJ *root, const char *name)
{
    NAMEFIND f;
    f.name = name;
    f.found = NULL;
    if (!root)
        return NULL;
    findName(root, &f);
    return f.found;
}

static int orEnv(R3DOBJ *o, void *param)
{
    o->env |= *(unsigned *)param;
    objForAll(o, orEnv, param);
    return 1;
}

static int orFlags(R3DOBJ *o, void *param)
{
    o->flags |= *(unsigned *)param;
    objForAllChild(o, orFlags, param);
    return 1;
}

static int orDraw(R3DOBJ *o, void *param)
{
    o->draw |= *(unsigned *)param;
    objForAllChild(o, orDraw, param);
    return 1;
}

typedef struct TEXSWAP {
    const char *prefix;
    unsigned unk;
    TEXTURE *tex;
} TEXSWAP;

/* @ 0x535440  the faces whose base texture's name starts with the prefix get the texture; the shaders again.
 * The prefix is compared without case (0x5489d0 = _strnicmp). */
static int swapTex(R3DOBJ *o, void *param)
{
    TEXSWAP *s = (TEXSWAP *)param;
    LAYERSETUP ls;
    size_t n = strlen(s->prefix);
    int i;
    for (i = 0; i < o->nFaces; i++) {
        R3DFACE *f = &o->faces[i];
        matSortLayers(f->nLayers, f->tex, (const unsigned *)f->slot, &ls);
        if (ls.tex[0] && !_strnicmp(ls.tex[0]->name, s->prefix, n))
            f->tex[ls.layer[0]] = s->tex;
    }
    rendObjMark(o, 0x40000000u);
    return objForAllChild(o, swapTex, param);
}

/* @ 0x535410  (also the Dog's init 0x518f90) */
void instSwapTex(R3DINST *inst, const char *prefix, TEXTURE *tex)
{
    TEXSWAP s;
    s.prefix = prefix;
    s.unk = 0;
    s.tex = tex;
    objForAllChild(inst->root, swapTex, &s);
}

/* ---- the upgrades ---- */

/* @ 0x50c250  the parts of the four upgrades (hidden flag 4 in env, environment mapped, draw flags 0x4100) and the
 * tires' textures. The resonators' ends in the car's space (+0x10 / +0x40, from the instance's inverse matrix) are
 * not filled in here: the race's flames ask carSetupExhaust for them. */
static int carInitUpgrades(R3DINST *inst, R3DINST *inst2, int car, CARUPG *u)
{
    static const unsigned env4 = 4, envMap = 0x40000000u, drawFlags = 0x4100;
    int k;
    (void)inst;
    if (car < 0 || car > 2) {
        logErr("Car: wrong number of type car");
        return 0;
    }
    for (k = 0; k < 4; k++) {
        R3DOBJ *o = objFindName(inst2->root, s_resonators[k]);
        u->resonator[k] = o;
        if (!o) {
            logErr("Car: ani object not found (see next line)");
            logErr("%s", s_resonators[k]);
            return 0;
        }
        orEnv(o, (void *)&env4);
        orFlags(o, (void *)&envMap);
        orDraw(o, (void *)&drawFlags);
        o = objFindName(inst2->root, s_compressors[k]);
        u->compressor[k] = o;
        if (!o) {
            logErr("Car: ani object not found (see next line)");
            logErr("%s", s_compressors[k]);
            return 0;
        }
        orEnv(o, (void *)&env4);
        orFlags(o, (void *)&envMap);
        orDraw(o, (void *)&drawFlags);
        o = objFindName(inst2->root, s_resonatorEnds[k]);
        u->resonatorEnd[k] = o;
        if (!o) {
            logErr("Car: ani object not found (see next line)");
            logErr("%s", s_resonatorEnds[k]);
            return 0;
        }
        u->tireTex[k] = texFind(s_tires[car][k + 1]);
        if (!u->tireTex[k]) {
            logErr("Car: texture for tires (see next line)");
            logErr("%s", s_tires[car][k]);
            return 0;
        }
    }
    return 1;
}

/* @ 0x49fd70  the paint's textures (car_askin<car><paint>, the 2nd and 3rd cars also car_bskin..): 4, else 0 */
static int paintTextures(int car, int paint, TEXTURE **a, TEXTURE **b)
{
    char an[0x20], bn[0x20];
    if (car < 0 || car > 2 || paint < 0 || paint > 3)
        return 0;
    sprintf(an, "car_askin%i%i", car + 1, paint + 1);
    sprintf(bn, "car_bskin%i%i", car + 1, paint + 1);
    *a = texFind(an);
    *b = car == 0 ? NULL : texFind(bn);
    if (*a && (car == 0 || *b))
        return 4;
    return 0;
}

/* the skins the paint put on the car (0x50c100 keeps them in the game car's data + 0x5cc8 / + 0x5cd4, where the
 * dirt pass reads them): 0x49fd70 for the race's cars. 0: no such paint, both NULL */
int carSetupSkins(int car, int paint, TEXTURE **a, TEXTURE **b)
{
    *a = *b = NULL;
    if (paintTextures(car, paint, a, b))
        return 1;
    *a = *b = NULL;
    return 0;
}

/* @ 0x49fd70 (its count)  4 when paint `paint` of the car has its skins (the garage's "Next skin" cycles through
 * that many), else 0 */
int carPaintCount(int car, int paint)
{
    TEXTURE *a, *b;
    return paintTextures(car, paint, &a, &b);
}

/* @ 0x50c100  the chosen parts visible, the others hidden (all of them with hideAll > 0: 0x503e60 passes the LOD,
 * so LOD2 / LOD3 show no upgrade), the tires' texture, the paint; the textures go onto inst2 (the model being set
 * up: the main instance or a LOD instance, 0x50c100's third argument) */
static void carApplyUpgrades(int hideAll, R3DINST *inst, R3DINST *inst2, int car, CARUPG *u)
{
    TEXTURE *a, *b;
    int k;
    (void)inst;
    if (car < 0 || car > 2)
        return;
    for (k = 0; k < 4; k++) {
        if (!u->compressor[k])
            return;
        if ((unsigned)k == u->booster)
            u->compressor[k]->flags &= ~4u;
        else
            u->compressor[k]->flags |= 4;
        if (hideAll > 0)
            u->compressor[k]->flags |= 4;
        if ((unsigned)k == u->engine)
            u->resonator[k]->flags &= ~4u;
        else
            u->resonator[k]->flags |= 4;
        if (hideAll > 0)
            u->resonator[k]->flags |= 4;
        if (!u->tireTex[k])
            return;
        if ((unsigned)k == u->tire)
            instSwapTex(inst2, s_tires[car][0], u->tireTex[k]);
    }
    if (paintTextures(car, (int)u->paint, &a, &b)) {
        instSwapTex(inst2, "car_askin", a);
        if (b)
            instSwapTex(inst2, "car_bskin", b);
        /* (the game car's +0x5cc8 / +0x5cd4 keep them; the menus' cars have no game car) */
    }
}

/* @ 0x50bfb0  the wheels' width (their local z scale) by the tires */
static void carTireWidth(R3DINST *inst, int car, int tire)
{
    R3DOBJ *w[6];
    float target = tire >= 0 && tire < 4 ? s_tireWidth[tire] : 100.0f;     /* 0x50bf50 */
    int i, n = car == 2 ? 6 : car == 0 || car == 1 ? 4 : 0;
    for (i = 0; i < n; i++) {
        w[i] = objFindName(inst->root, s_wheels[i]);
        if (!w[i])
            return;
    }
    for (i = 0; i < n; i++) {
        const float *m = w[i]->local;
        float sz = (float)sqrt((double)m[8] * m[8] + (double)m[9] * m[9] + (double)m[10] * m[10]);  /* 0x407200 */
        if (sz > 0.1f && sz < 10.0f)
            mtxScale(w[i]->local, 1.0f, 1.0f, 1.0f / sz * target, MTX_PRE);
    }
}

/* @ 0x50bcd0  the look of a car model (0 .. 2): engine (resonator), booster, tires 0 .. 3, paint; the tires' width
 * too with scaleTires */
int carSetup(int scaleTires, int hideAll, R3DINST *inst, R3DINST *inst2, int car, unsigned engine, unsigned booster,
             unsigned tire, unsigned paint)
{
    CARUPG local, *u;
    const char *err;
    {   /* rebuild only, a test aid (default off): RCCARSRE_CARPARTS=<engine><booster><tires>, three digits 0 .. 3: every
         * car shows (and the race's exhaust takes) those upgrades */
        const char *e = getenv("RCCARSRE_CARPARTS");
        if (e && strlen(e) == 3 && strspn(e, "0123") == 3)
            engine = (unsigned)(e[0] - '0'), booster = (unsigned)(e[1] - '0'), tire = (unsigned)(e[2] - '0');
    }
    if (car < 0 || car > 2)
        err = "Car: wrong type of car model";
    else if (!inst || !inst2)
        err = "Car: wrong input data";
    else if (engine >= 4)
        err = "Car: wrong resonator number";
    else if (booster >= 4)
        err = "Car: wrong booster number";
    else if (tire >= 4)
        err = "Car: wrong tire number";
    else {
        memset(&local, 0, sizeof(local));
        u = &local;                 /* (a game car, +0xe8, keeps them at +0xe454 + car * 0xb0) */
        if (carInitUpgrades(inst, inst2, car, u)) {
            u->booster = booster;
            u->engine = engine;
            u->tire = tire;
            u->paint = paint;
            carApplyUpgrades(hideAll, inst, inst2, car, u);
            carPartsApply(inst2);   /* (modern: a mod's placing of the parts, src\modern\carparts.c) */
            modCarTiresApply(inst2, (int)tire);     /* (modern: an added car's own tyre textures, modcars.c) */
            if (scaleTires)
                carTireWidth(inst2, car, (int)tire);
            return 1;
        }
        err = "Car: carInitUpgrades returns FALSE";
    }
    logErr("%s", err);
    return 0;
}

/* @ 0x4acb20  the menu's car with the player's upgrades (when the player has it), its buffers again */
int carSetupPlayer(PLAYER *p, int car)
{
    PLAYERCAR *c;
    if (!p && !(p = plrGetCurrent()))
        return 0;
    if (car < 0 || car > 2)
        return 0;
    c = &p->cars[car];
    if (c->owned)
        carSetup(1, -1, g_menuCar[car], g_menuCar[car], car, (unsigned)c->value[1], (unsigned)c->value[0],
                 (unsigned)c->value[2], (unsigned)c->value[3]);
    if (g_menuCar[car])
        objSetDirty(g_menuCar[car]->root, 0xffffffffu);
    return 1;
}

/* @ 0x50c250 (0x50c33c .. 0x50c41a)  the end of a resonator in the car's frame, for the exhaust (0x50be30): the
 * world position of booster_<n>_end (0x44e610) and its world z axis (0x44e6e0), normalised (unless shorter than
 * 1e-6 or already of length 1), through the instance's inverse matrix (+ 0x138 after 0x448d50(inst, 0x40)).
 * The original fills all four in the game car's record (car data + 0xe454 + model * 0xb0: + 0x10 / + 0x40); the
 * rebuild's carSetup keeps no record, so the race asks for the chosen one here. */
int carSetupExhaust(R3DINST *inst, unsigned engine, float *endPos, float *endDir)
{
    R3DOBJ *o;
    float inv[16], p[3], d[3], len;
    int i;
    if (!inst || engine >= 4 || !(o = objFindName(inst->root, s_resonatorEnds[engine])))
        return 0;
    instUpdate(inst, 0x44);
    if (!mtxInverse(inst->matrix, inv))
        return 0;
    p[0] = o->world[12], p[1] = o->world[13], p[2] = o->world[14];
    for (i = 0; i < 3; i++) {
        float v = inv[i] * p[0];
        v = inv[4 + i] * p[1] + v;
        v = inv[8 + i] * p[2] + v;
        endPos[i] = inv[12 + i] + v;
    }
    d[0] = o->world[8], d[1] = o->world[9], d[2] = o->world[10];
    len = (float)sqrt((double)d[0] * d[0] + (double)d[1] * d[1] + (double)d[2] * d[2]);
    if (1e-06f <= len && 1e-06f <= (float)fabs(len - 1.0f)) {
        len = 1.0f / len;
        d[0] = len * d[0];
        d[1] = d[1] * len;
        d[2] = d[2] * len;
    }
    for (i = 0; i < 3; i++) {
        float v = inv[i] * d[0];
        v = inv[4 + i] * d[1] + v;
        endDir[i] = inv[8 + i] * d[2] + v;
    }
    return 1;
}
