/* The car's shadow (research\graphics\shadows.md section 3): a blob texture projected under the car by the shd
 * module (src\render\shd.c). Each frame's timer step of a local player's car adds one type 3 source (0x507460 from
 * 0x4fd550, '$CAR' message 3); the sliders of Settings\carRender.ini give its radius and its shift along the car
 * (0x4f9c10), 0x5072a0 finds the three textures. AI cars cast nothing (0x507460 returns unless the car is
 * 0x4870c0(0) or 0x4870c0(1)).
 * `Video/VIDEO_CarShadow` is set by 0x4acec0 from `Video/SFXQual` (>= 1; menuoptvideo.c gmrVideoQuality, run at
 * the start). Rebuild only: should the variable still be missing it is taken from SFXQual here, and as 1 (the
 * default of 0x4e27d0, SFXQual 2) without it. */
#include <string.h>
#include "gm.h"
#include "tex.h"
#include "geom.h"
#include "settings.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "shd.h"

void mtxSetRotZ(float *m, float deg);                                   /* 0x40ccb0 (src\math\vec.c) */
void mtxTranslate(float *m, float x, float y, float z, int mode);       /* 0x40c880 (src\math\mtx.c) */

static float s_size[3];             /* 0x14c4f2c ShadowSize1 .. 3 x 0.01: the source's radius by the car's model */
static float s_shift[3];            /* 0x14c5198 ShadowShift1 .. 3 x 0.01 - 0.5: along the car's direction */
static TEXTURE *s_tex[3];           /* 0x14ee690 shadows2, shadows3, shadows1 by the car's model */

static const float s_axisX[3] = {1.0f, 0.0f, 0.0f};         /* 0x55e990 */
static const float s_axisY[3] = {0.0f, 1.0f, 0.0f};         /* 0x55e9a0 */
static const float s_turn[3] = {90.0f, 90.0f, 90.0f};       /* 0x57384c by the car's model */

/* @ 0x4f9c10 (the shadow sliders of section CarRender; FrameSkipNmb, TextureSizePow2, ShadowDensity and
 * FilterSpeed are read into 0x14c4f40 / 0x14c5384 / 0x14c4f38 / 0x14c54c8 there and have no reader; the CarLight
 * and CarEnvMap parts come with the car light and the environment map) */
void carShadowLoadSettings(void)
{
    static const char *const sizeKey[3] = {"ShadowSize1", "ShadowSize2", "ShadowSize3"};
    static const char *const shiftKey[3] = {"ShadowShift1", "ShadowShift2", "ShadowShift3"};
    int i, v;
    for (i = 0; i < 3; i++) {
        v = 0;
        setGetInt("CarRender", sizeKey[i], &v);
        s_size[i] = (float)((double)(unsigned)v * 0.01f);
    }
    for (i = 0; i < 3; i++) {
        v = 0;
        setGetInt("CarRender", shiftKey[i], &v);
        s_shift[i] = (float)((double)(unsigned)v * 0.01f - 0.5f);
    }
    logLevel(5, "carshadow: size %.2f %.2f %.2f, shift %.2f %.2f %.2f (CarRender)\n", s_size[0], s_size[1],
             s_size[2], s_shift[0], s_shift[1], s_shift[2]);
}

/* @ 0x5072a0 (its end: the shadow textures; the rest is the car's environment map setup) */
void carShadowFindTextures(void)
{
    s_tex[0] = texFind("shadows2");
    s_tex[1] = texFind("shadows3");
    s_tex[2] = texFind("shadows1");
}

/* Video/VIDEO_CarShadow (see the file's comment) */
static int shadowOption(void)
{
    static int logged;
    int v = 0, found = cfgGetInt("Video", "VIDEO_CarShadow", &v);
    if (!found) {                   /* (rebuild only: a missing variable) */
        int q;
        v = cfgGetInt("Video", "SFXQual", &q) ? q >= 1 : 1;
    }
    if (!logged) {
        logged = 1;
        logLevel(5, "carshadow: Video/VIDEO_CarShadow %s -> %i\n", found ? "set" : "not set", v);
    }
    return v;
}

/* @ 0x507460  the car's shadow source of this frame. car: the car's instance (matrix + 0xf8), model: car data
 * + 0x54, player: the car is the active one of player 0 or 1 (0x4870c0), heading: car data + 0x5cb0.
 * The heading is the signed x / z angle from the world's X to (the car's x axis) x (the world's Y); the texture
 * coordinates turn by 90 - heading degrees about (0.5, 0.5); the source sits at the car's position moved along
 * its direction by the shift, with the model's radius, white, type 3, the model's texture. */
void carShadowTimer(const R3DINST *car, int model, int player, float *heading)
{
    float dir[3], x[3], v[3], pos[3], uv[16], shift;
    double h;
    if (!shadowOption())
        return;
    if (!player)
        return;
    if (model < 0 || model > 2)     /* (the rebuild's guard) */
        return;
    mtxGetAxisZ(car->matrix, dir);                  /* 0x40cbf0 */
    vecYawAngle(s_axisX, dir);                      /* (computed and dropped in the original) */
    /* (0x448d50(car, 0x40) here: the instance's inverse matrix, not read by this function) */
    x[0] = car->matrix[0], x[1] = car->matrix[1], x[2] = car->matrix[2];    /* 0x406640 */
    v[0] = s_axisY[2] * x[1] - s_axisY[1] * x[2];
    v[1] = s_axisY[0] * x[2] - s_axisY[2] * x[0];
    v[2] = s_axisY[1] * x[0] - s_axisY[0] * x[1];
    h = vecYawAngle(s_axisX, v);
    if (heading)
        *heading = (float)h;
    mtxSetRotZ(uv, (float)((double)s_turn[model] - h));
    mtxTranslate(uv, 0.5f, 0.5f, 0.0f, 2);
    mtxTranslate(uv, -0.5f, -0.5f, 0.0f, 1);
    mtxGetPos(car->matrix, pos);                    /* 0x40cbb0 */
    shift = s_shift[model];
    pos[0] = dir[0] * shift + pos[0];
    pos[1] = dir[1] * shift + pos[1];
    pos[2] = dir[2] * shift + pos[2];
    shdAddSource(NULL, pos, s_size[model], 0xffffffffu, SHD_SHADOW, 0, s_tex[model], uv);
}
