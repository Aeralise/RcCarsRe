/* The cars' environment map, the game's part (see carenv.h; the driver's passes are in src\render\drv3d.c):
 *  - 0x4f9c10: the sliders of Settings\carEnvMap.ini (section CarEnvMap): EnvMapGRE1 / EnvMapGRE2 / EnvMapBody /
 *    EnvMapUpgrades, their low bytes (DVD: 255 / 137 / 112 / 156);
 *  - 0x5072a0 (the car's creation): the body ENVIR_CAR_BODY_body (else ENVIR_CAR_BODY) of the main model and of
 *    LOD 0 gets env field 1, object flag 0x40000000 and draw flag 0x4000 (the database's MESH flag 0x20000 has
 *    already given most of it), the slider strengths go onto the models' objects (0x508220 / 0x507ef0);
 *  - 0x507d10 (every view, before the drawn model): with Video/VIDEO_EnvMap the strengths x the car's light value
 *    (car data + 0xe824), for LOD 0 also faded out between the LOD distances (0x14c51c8 / 0x14c51cc);
 *  - 0x507640: around the car's draw the environment stage's texture matrix (D3DTS_TEXTURE1) turns the reflection
 *    with the car's heading and rolls it with the distance driven; the identity again after it.
 *  - 0x507950 (around the drawn model's draw 0x459cd0): the car light, Direct3D's fixed-function lighting with the
 *    CarLight sliders of Settings\carLight.ini (AmbientI / DirectI / AngleAzimuth / AngleElevation, 0x4f9c10; the
 *    colour keys are not read): AMBIENT and one directional light scaled by the light value, LOD 0 faded (ambient
 *    to 255, the directional light to 0), off for LOD >= 1, without Video/VIDEO_Light and after the draw.
 * Called by racers.c ('$CAR': the creation 0x4fd150 -> 0x5072a0, the settings 0x4f78d0 -> 0x4f9c10 / 0x4f9a50,
 * the draw 0x68 -> 0x507640). */
#include <string.h>
#include "gm.h"
#include "settings.h"
#include "geom.h"
#include "d3d8emu.h"
#include "drv.h"
#include "rend.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "carenv.h"
#include "modern.h"
#include "reflect.h"
#include "luafx.h"

int mtxInverse(const float *m, float *out);                             /* 0x40b1f0 (src\phys\rbody.c) */

unsigned g_carEnvRec[8];            /* 0x14ee6a0 (5 used; an env kind 5 .. 7 reads past it, as the original) */
float g_carLodDist[3];              /* 0x14c51c8 / 0x14c51cc / 0x14c51d0 (0x4f9a50) */
unsigned char g_carEnvBody = 0xff, g_carEnvGre1 = 0xff, g_carEnvGre2 = 0xff, g_carEnvUpgrades = 0xff;
static int s_texMatrix;             /* the texture matrix of stage 1 is not the identity (0xe2ad9c == 0) */

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
static int s_lightAmbI, s_lightDirI;        /* 0x14c5000 / 0x14c51d4 CarLight AmbientI / DirectI */
static float s_lightAz, s_lightEl;          /* 0x14c4f08 / 0x14c5380 AngleAzimuth / AngleElevation (degrees) */

/* @ 0x4f9c10 (the CarEnvMap part) */
void carEnvLoadSettings(void)
{
    int v = 0;
    setGetInt("CarEnvMap", "EnvMapGRE1", &v);
    g_carEnvGre1 = (unsigned char)v;
    setGetInt("CarEnvMap", "EnvMapGRE2", &v);
    g_carEnvGre2 = (unsigned char)v;
    setGetInt("CarEnvMap", "EnvMapBody", &v);
    g_carEnvBody = (unsigned char)v;
    setGetInt("CarEnvMap", "EnvMapUpgrades", &v);
    g_carEnvUpgrades = (unsigned char)v;
    logLevel(5, "carenv: strengths body %i, GRE1 %i, GRE2 %i, upgrades %i (CarEnvMap)\n", g_carEnvBody, g_carEnvGre1,
             g_carEnvGre2, g_carEnvUpgrades);
}

/* @ 0x4f9c10 (the CarLight part, 0x4f9dd3 .. 0x4f9e85; read before the CarEnvMap keys) */
void carLightLoadSettings(void)
{
    int v = 0;
    setGetInt("CarLight", "AmbientI", &v);
    s_lightAmbI = v;
    setGetInt("CarLight", "DirectI", &v);
    s_lightDirI = v;
    setGetInt("CarLight", "AngleAzimuth", &v);
    s_lightAz = (float)v;
    setGetInt("CarLight", "AngleElevation", &v);
    s_lightEl = (float)v;
    logLevel(5, "carenv: car light ambient %i, directional %i, azimuth %.0f, elevation %.0f (CarLight)\n",
             s_lightAmbI, s_lightDirI, s_lightAz, s_lightEl);
}

/* @ 0x507950  the car light around the drawn model's draw (on 1 before it, 0 after it): with Video/VIDEO_Light and
 * lod < 1 the ambient and light 0 (directional, carLightCalc) through the driver (0x457150 -> 0x460e30 AMBIENT,
 * 0x457110 -> 0x460be0 SetLight), then light 0 and LIGHTING switched to on (0x457130 -> 0x460dc0, which keeps
 * LIGHTING off without the mode option VIDEO_Light) */
int carLightDraw(const R3D_CAMERA *cam, const R3DINST *car, int lod, int on, float light)
{
    int v = 0;
    if (!cfgGetInt("Video", "VIDEO_Light", &v) || !v)
        on = 0;
    if (lod >= 1)
        on = 0;
    else if (on) {
        float camPos[3], carPos[3], dir[3], az = s_lightAz, el = s_lightEl;
        unsigned amb, dif, desc[17];
        luaFxSunAngles(&az, &el);   /* (modern Lua rc.sun; the CarLight angles without a script's) */
        if (cam)
            mtxGetPos(cam->world, camPos);
        mtxGetPos(car->matrix, carPos);
        carLightCalc(cam ? camPos : NULL, carPos, light, lod, s_lightAmbI, s_lightDirI, az, el,
                     g_carLodDist[0], g_carLodDist[1], &amb, &dif, dir);
        drvLightAmbient(amb);
        memset(desc, 0, sizeof(desc));
        desc[0] = 2;                /* directional */
        desc[1] = dif;
        memcpy(&desc[7], dir, sizeof(dir));
        drvLightSet(0, desc);
        /* (not in the original) the light value the ambient carries, for the realtime shadow's ShadowSelf rule */
        g_drvLitValue = s_lightAmbI > 0 ? (float)(amb & 0xff) / (float)s_lightAmbI : 1.0f;
    }
    drvLightCtl(0, on);
    drvLightCtl(-1, on);
    return 1;
}

/* @ 0x507ef0  an environment mapped object with an env kind (+8 & 7) takes the record's strength as its +0x304 and
 * is marked for the shaders' colour (0x20); then its children */
static int applyRec(R3DOBJ *o, void *param)
{
    const unsigned *rec = (const unsigned *)param;
    if ((o->flags & R3DF_ENV) && (o->env & 7)) {
        o->unk304 = (int)rec[o->env & 7];
        rendObjMark(o, 0x20);
    }
    return objForAllChild(o, applyRec, param);
}

typedef struct ENVFIND {
    const char *name;
    R3DOBJ *found;
} ENVFIND;

static int findName(R3DOBJ *o, void *param)     /* 0x451460 */
{
    ENVFIND *f = (ENVFIND *)param;
    if (!strcmp(o->name, f->name)) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, findName, param);
}

static R3DOBJ *findBody(R3DOBJ *root)            /* 0x4513e0 twice */
{
    ENVFIND f;
    f.found = NULL;
    if (!root)
        return NULL;
    f.name = "ENVIR_CAR_BODY_body";
    findName(root, &f);
    if (!f.found) {
        f.name = "ENVIR_CAR_BODY";
        findName(root, &f);
    }
    return f.found;
}

static void markBody(R3DOBJ *b)
{
    b->env |= 1;
    b->flags |= R3DF_ENV;
    b->draw |= 0x4000;
    rendObjMark(b, 0xffffffffu);
}

/* @ 0x5072a0 (the environment part): the record cleared, the bodies marked, the strengths on the models */
void carEnvSetup(CARENV *e, R3DOBJ *root, R3DOBJ *const *lodRoots)
{
    R3DOBJ *b;
    int i;
    memset(e, 0, sizeof(*e));
    if ((b = findBody(root)) != NULL)
        markBody(b);
    carEnvPack(g_carEnvRec, g_carEnvBody, g_carEnvGre1, g_carEnvGre2, g_carEnvUpgrades);
    if (root)
        applyRec(root, g_carEnvRec);
    for (i = 0; lodRoots && i < 3; i++) {
        if (!lodRoots[i])
            continue;
        if (i == 0 && (b = findBody(lodRoots[i])) != NULL)
            markBody(b);
        applyRec(lodRoots[i], g_carEnvRec);
    }
}

/* @ 0x4f9a50  the LOD distances of Settings\LOD (sliders 1 .. 100): DistLOD1SwitchOn -> 2 .. 12, then Delta12 and
 * Delta23 (0 .. 10) added on; the values outside 1 .. 100 clamped as the original (single precision) */
static float lodSlider(const char *key, float lo, float hi, float base)
{
    int v = 0;
    float f, r;
    setGetInt("LOD", key, &v);
    f = (float)v;
    if (f < 1.0f)
        r = lo;
    else if (f <= 100.0f)
        r = (float)((f - 1.0f) * 1.010101f + base);
    else
        r = hi;
    return r;
}

void carLodLoadSettings(void)
{
    g_carLodDist[0] = (float)(lodSlider("DistLOD1SwitchOn", 20.0f, 120.0f, 20.0f) * 0.1f);
    g_carLodDist[1] = (float)(lodSlider("Delta12", 0.0f, 100.0f, 0.0f) * 0.1f + g_carLodDist[0]);
    g_carLodDist[2] = (float)(lodSlider("Delta23", 0.0f, 100.0f, 0.0f) * 0.1f + g_carLodDist[1]);
    /* (modern CarDetail=1, the user 2026-12-29: the simple models from 8 m on were too coarse for today's screens. The
     * light and the reflection, which fade by the same distances, go with them) */
    if (g_modern.carDetail)
        g_carLodDist[1] *= 5.0f, g_carLodDist[2] = g_carLodDist[1] + (g_carLodDist[2] - g_carLodDist[1] / 5.0f);
    logLevel(5, "carenv: LOD distances %.3f %.3f %.3f (LOD)\n", g_carLodDist[0], g_carLodDist[1], g_carLodDist[2]);
}

/* @ 0x507d10  the strengths of this view on the drawn model (lod < 1; the original returns 1 for lod >= 1 without
 * a change, 0 without VIDEO_EnvMap) */
int carEnvView(const R3D_CAMERA *cam, const R3DINST *car, R3DOBJ *drawnRoot, float light, int lod, float lodNear,
               float lodFar)
{
    float camPos[3], carPos[3];
    double f;
    int v = 0;
    if (!cfgGetInt("Video", "VIDEO_EnvMap", &v) || !v)
        return 0;
    if (lod >= 1)
        return 1;
    if (cam)
        mtxGetPos(cam->world, camPos);
    mtxGetPos(car->matrix, carPos);
    f = carEnvFactor(cam ? camPos : NULL, carPos, light, lodNear, lodFar, lod);
    carEnvPack(g_carEnvRec, carEnvScale(g_carEnvBody, f), carEnvScale(g_carEnvGre1, f), carEnvScale(g_carEnvGre2, f),
               carEnvScale(g_carEnvUpgrades, f));
    if (drawnRoot)
        applyRec(drawnRoot, g_carEnvRec);
    return 1;
}

/* @ 0x507640 (before the draw, with VIDEO_EnvMap): stage 1's texture matrix */
void carEnvDrawBegin(CARENV *e, const R3DINST *car)
{
    float inv[16], m[16];
    int v = 0;
    g_drvEnvCube = NULL;
    if (!cfgGetInt("Video", "VIDEO_EnvMap", &v) || !v)
        return;
    g_drvEnvCube = reflCubeFor(car);    /* (not in the original: Reflections=realtime, the player's car) */
    mtxInverse(car->matrix, inv);
    carEnvTexMatrix(e, car->matrix, inv, m);
    d8SetTransform(D8TS_TEXTURE0 + 1, m);
    s_texMatrix = 1;
    g_drvCarTexMatrix = 1;
}

/* @ 0x507640 (after the draw): the identity again (0x5078d2) */
void carEnvDrawEnd(void)
{
    g_drvEnvCube = NULL;
    if (!s_texMatrix)
        return;
    s_texMatrix = 0;
    g_drvCarTexMatrix = 0;
    d8SetTransform(D8TS_TEXTURE0 + 1, s_ident);
}
