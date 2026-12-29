/* The mods' Lua scripts' local scene effects (modern, not in the original, which has no scripting; the user's wish
 * 2026-11-15; include\luafx.h). The scripts (src\modern\luamod.c: rc.camera, rc.fog, rc.sun, rc.lights, rc.water)
 * set an override here; the game's code takes it at the one place each effect is made:
 *  - the camera: carcam.c carCamApply (0x5008d0), after the game's race camera is written for the view: player 1's
 *    view only, blended from / back to the game's camera, its field of view saved and given back exactly. Ignored
 *    (a warning once) in VR and for player 2's view of the split screen; the menus' cameras are never touched (they
 *    do not go through carCamApply).
 *  - the fog: fog.c fogFrame (0x532c10): the values handed to the renderer, not the faded state of 'FOG$' (so its
 *    next fade starts from the level's values again). The game's fog is EXP table fog (drv.c 0x461970); an override
 *    with near / far and no density switches the table mode to LINEAR (drvSetFogTableMode), back to EXP at the reset.
 *  - the sun: rtshadow.c (the realtime shadow's direction to the light) and carenv.c carLightDraw (0x507950, the
 *    car light's AngleAzimuth / AngleElevation: the same convention, 0x4f9c10 / carLightCalc's z row of rotY(az)
 *    turned up by el = rtshadow's dirFromAngles).
 *  - the point lights: ptlight.c ptLightView ([Lighting] PointLights=1 only): their colour and strength.
 *  - the water: water.c writeMesh (0x5250f0): the sea vertices' grey tinted, their alpha scaled; reflect.c: WaterFx's
 *    shallow tint.
 * Everything is reset at the race's end (luamod.c, before onRaceEnd), when the race screen is left, and at a mod
 * reload (the camera: at leaving the race and at a reload). Nothing here is sent anywhere or changes the race. */
#include <windows.h>
#include <math.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "r3d_camera.h"
#include "racers.h"
#include "racelogic.h"
#include "modern.h"
#include "vr.h"
#include "drv.h"
#include "gamepad.h"
#include "gmnet.h"
#include "gmrwidget.h"
#include "players.h"
#include "devmode.h"
#include "d3d8emu.h"
#include "rtshadow.h"
#ifdef _WIN32
#include <psapi.h>
#endif
#include "luafx.h"
#include <stdlib.h>

void camSetFrame(R3D_CAMERA *cam, const float *pos, const float *dir, const float *upIn);  /* 0x406870 */
void camGetBasis(const R3D_CAMERA *cam, float *pos, float *up, float *right, float *dir);  /* 0x4067a0 */
void camSetFovY(R3D_CAMERA *cam, float fovYDeg, float aspect);                             /* 0x405e80 */

/* ---- the camera ---- */

typedef struct CAMFOV {             /* the camera fields a field of view writes (0x405e80 / 0x405dc0 / 0x405e20) */
    float fovY, fovX, sinHalfY, cosHalfY, sinHalfX, cosHalfX;  /* 0x140 .. 0x154 */
    int nCorners;                   /* 0x164 */
    float corners[4][2];            /* 0x168 */
    float winX, winY, winW, winH;   /* 0x208 */
    float scaleX, scaleY;           /* 0x228 */
} CAMFOV;

static struct {
    int on;                         /* an override is set (or still blending back) */
    int releasing;                  /* rc.camera(nil): blending back to the game's camera */
    LUACAMREQ req;
    float k;                        /* the blend: 0 the game's camera .. 1 the override */
    R3D_CAMERA *cam;                /* the camera whose field of view was saved */
    CAMFOV saved;
    int fovTouched;
    int warnedVr, warnedSplit;
    int infoOk;                     /* the last camera of player 1 */
    float infoPos[3], infoDir[3], infoFov;
} s_cam;

static void fovSave(const R3D_CAMERA *c, CAMFOV *f)
{
    f->fovY = c->fovY, f->fovX = c->fovX;
    f->sinHalfY = c->sinHalfY, f->cosHalfY = c->cosHalfY, f->sinHalfX = c->sinHalfX, f->cosHalfX = c->cosHalfX;
    f->nCorners = c->nCorners;
    memcpy(f->corners, c->corners, sizeof(f->corners));
    f->winX = c->winX, f->winY = c->winY, f->winW = c->winW, f->winH = c->winH;
    f->scaleX = c->scaleX, f->scaleY = c->scaleY;
}

static void fovRestore(R3D_CAMERA *c, const CAMFOV *f)
{
    c->fovY = f->fovY, c->fovX = f->fovX;
    c->sinHalfY = f->sinHalfY, c->cosHalfY = f->cosHalfY, c->sinHalfX = f->sinHalfX, c->cosHalfX = f->cosHalfX;
    c->nCorners = f->nCorners;
    memcpy(c->corners, f->corners, sizeof(f->corners));
    c->winX = f->winX, c->winY = f->winY, c->winW = f->winW, c->winH = f->winH;
    c->scaleX = f->scaleX, c->scaleY = f->scaleY;
}

static void camRelease(void)
{
    if (s_cam.cam && s_cam.fovTouched)
        fovRestore(s_cam.cam, &s_cam.saved);
    s_cam.on = 0;
    s_cam.releasing = 0;
    s_cam.k = 0.0f;
    s_cam.cam = NULL;
    s_cam.fovTouched = 0;
}

void luaFxCamSet(const LUACAMREQ *req)
{
    if (!req) {
        if (s_cam.on && !s_cam.releasing) {
            s_cam.releasing = 1;
            if (!(s_cam.req.blend > 0.0f))
                camRelease();               /* (the next carCamApply writes the game's camera alone) */
        }
        return;
    }
    if (!s_cam.on)
        s_cam.k = 0.0f;
    s_cam.req = *req;
    s_cam.on = 1;
    s_cam.releasing = 0;
    if (!(req->blend > 0.0f))
        s_cam.k = 1.0f;
}

static int carPos(int i, float *p, const float **m)
{
    RACECAR *c = i >= 0 ? racersCar(i) : NULL;
    if (!c || !c->matrix)
        return 0;
    p[0] = c->matrix[12], p[1] = c->matrix[13], p[2] = c->matrix[14];
    if (m)
        *m = c->matrix;
    return 1;
}

static void norm3(float *v)
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-6f)
        v[0] /= l, v[1] /= l, v[2] /= l;
}

void luaFxCamApply(R3D_CAMERA *cam, int padPlayer, float dt)
{
    float gp[3], gu[3], gd[3], P[3], D[3], T[3], pos[3], dir[3], k, s;
    const float *cm = NULL;
    int i, haveT = 0;
    if (!cam || padPlayer < 0)
        return;
    if (padPlayer == 1) {                   /* the split screen's player 2: the game's camera */
        if (s_cam.on && !s_cam.warnedSplit) {
            s_cam.warnedSplit = 1;
            logWarn("Lua: rc.camera: split screen: only player 1's view takes the script camera, player 2's keeps the "
                    "game's");
        }
        return;
    }
    if (s_cam.on && g_modern.vr && vrRunning()) {
        if (!s_cam.warnedVr) {
            s_cam.warnedVr = 1;
            logWarn("Lua: rc.camera is ignored in VR (the headset moves the camera)");
        }
        camRelease();
    }
    if (s_cam.on) {
        if (s_cam.cam != cam) {             /* (another view: its own field of view saved) */
            if (s_cam.cam && s_cam.fovTouched)
                fovRestore(s_cam.cam, &s_cam.saved);
            s_cam.cam = cam;
            fovSave(cam, &s_cam.saved);
            s_cam.fovTouched = 0;
        }
        if (s_cam.releasing) {
            s_cam.k -= s_cam.req.blend > 0.0f ? dt / s_cam.req.blend : 1.0f;
            if (s_cam.k <= 0.0f)
                camRelease();
        } else if (s_cam.k < 1.0f)
            s_cam.k += s_cam.req.blend > 0.0f ? dt / s_cam.req.blend : 1.0f;
        if (s_cam.k > 1.0f)
            s_cam.k = 1.0f;
    }
    if (s_cam.on) {
        const LUACAMREQ *r = &s_cam.req;
        camGetBasis(cam, gp, gu, NULL, gd);
        memcpy(P, gp, sizeof(P));
        memcpy(D, gd, sizeof(D));
        if (r->car >= 0 && carPos(r->car, T, &cm))
            haveT = 1;
        if (r->hasPos)
            memcpy(P, r->pos, sizeof(P));
        else if (r->hasOffset && cm)
            for (i = 0; i < 3; i++)
                P[i] = cm[12 + i] + cm[i] * r->offset[0] + cm[4 + i] * r->offset[1] + cm[8 + i] * r->offset[2];
        if (r->hasTarget) {
            memcpy(T, r->target, sizeof(T));
            haveT = 1;
        }
        if (haveT) {
            for (i = 0; i < 3; i++)
                D[i] = T[i] - P[i];
            if (D[0] * D[0] + D[1] * D[1] + D[2] * D[2] < 1e-8f)
                memcpy(D, gd, sizeof(D));
            norm3(D);
        }
        k = s_cam.k;
        s = k * k * (3.0f - 2.0f * k);      /* (smoothstep: no jerk at the ends) */
        for (i = 0; i < 3; i++) {
            pos[i] = gp[i] + (P[i] - gp[i]) * s;
            dir[i] = gd[i] + (D[i] - gd[i]) * s;
        }
        norm3(dir);
        {
            float up[3] = {0.0f, 1.0f, 0.0f};
            if (fabsf(dir[1]) > 0.999f)     /* (straight up / down: the game's up) */
                memcpy(up, gu, sizeof(up));
            if (r->roll != 0.0f) {          /* (API 1.2 roll: up turned about the view direction, Rodrigues) */
                float a = r->roll * s * 0.017453292f, c = cosf(a), sn = sinf(a), d, x[3];
                float kx = dir[1] * up[2] - dir[2] * up[1], ky = dir[2] * up[0] - dir[0] * up[2],
                      kz = dir[0] * up[1] - dir[1] * up[0];
                d = dir[0] * up[0] + dir[1] * up[1] + dir[2] * up[2];
                x[0] = up[0] * c + kx * sn + dir[0] * d * (1.0f - c);
                x[1] = up[1] * c + ky * sn + dir[1] * d * (1.0f - c);
                x[2] = up[2] * c + kz * sn + dir[2] * d * (1.0f - c);
                memcpy(up, x, sizeof(up));
            }
            camSetFrame(cam, pos, dir, up);
        }
        if (r->fov > 0.0f) {
            float fy = s_cam.saved.fovY * 57.29578f, ty = tanf(s_cam.saved.fovY * 0.5f);
            float tx = tanf(s_cam.saved.fovX * 0.5f), aspect = tx > 1e-6f ? ty / tx : 0.75f;
            camSetFovY(cam, fy + (r->fov - fy) * s, aspect);     /* (the view's shape kept) */
            s_cam.fovTouched = 1;
        } else if (s_cam.fovTouched) {
            fovRestore(cam, &s_cam.saved);
            s_cam.fovTouched = 0;
        }
    }
    camGetBasis(cam, s_cam.infoPos, NULL, NULL, s_cam.infoDir);
    s_cam.infoFov = cam->fovY * 57.29578f;
    s_cam.infoOk = 1;
}

int luaFxCamInfo(float *pos, float *dir, float *fovDeg, int *overridden, float *blend)
{
    if (!s_cam.infoOk)
        return 0;
    memcpy(pos, s_cam.infoPos, sizeof(s_cam.infoPos));
    memcpy(dir, s_cam.infoDir, sizeof(s_cam.infoDir));
    *fovDeg = s_cam.infoFov;
    *overridden = s_cam.on;
    *blend = s_cam.on ? s_cam.k : 0.0f;
    return 1;
}

/* ---- the fog ---- */

static int s_fogOn;
static LUAFOGREQ s_fog;

void luaFxFogSet(const LUAFOGREQ *req)
{
    if (!req) {
        if (s_fogOn)
            drvSetFogTableMode(1);
        s_fogOn = 0;
        return;
    }
    s_fog = *req;
    s_fogOn = 1;
    drvSetFogTableMode(!req->hasDensity && (req->hasNear || req->hasFar) ? 3 : 1);
}

void luaFxFog(unsigned *color, float *start, float *end, float *density)
{
    if (!s_fogOn)
        return;
    if (s_fog.hasColor)
        *color = (*color & 0xff000000u) | (s_fog.color & 0xffffffu);
    if (s_fog.hasNear)
        *start = s_fog.nearZ;
    if (s_fog.hasFar)
        *end = s_fog.farZ;
    if (s_fog.hasDensity)
        *density = s_fog.density;
}

/* ---- the sun ---- */

static int s_sunOn;
static float s_sun[3];

void luaFxSunSet(const float *toLight)
{
    s_sunOn = toLight != NULL;
    if (toLight) {
        memcpy(s_sun, toLight, sizeof(s_sun));
        norm3(s_sun);
    }
}

const float *luaFxSunDir(void)
{
    return s_sunOn ? s_sun : NULL;
}

void luaFxSunAngles(float *azimuthDeg, float *elevationDeg)
{
    float y;
    if (!s_sunOn)
        return;
    y = s_sun[1] < -1.0f ? -1.0f : s_sun[1] > 1.0f ? 1.0f : s_sun[1];
    *azimuthDeg = atan2f(s_sun[0], s_sun[2]) * 57.29578f;
    *elevationDeg = asinf(y) * 57.29578f;
}

/* ---- the point lights ---- */

static int s_lightI, s_lightC;
static float s_lightK, s_lightCol[3];

void luaFxLightsSet(int hasIntensity, float intensity, int hasColor, unsigned color)
{
    s_lightI = hasIntensity;
    s_lightK = intensity < 0.0f ? 0.0f : intensity > 8.0f ? 8.0f : intensity;
    s_lightC = hasColor;
    s_lightCol[0] = (float)(color >> 16 & 0xff) / 255.0f;
    s_lightCol[1] = (float)(color >> 8 & 0xff) / 255.0f;
    s_lightCol[2] = (float)(color & 0xff) / 255.0f;
}

void luaFxLight(float *col)
{
    float m;
    if (s_lightC) {                         /* the colour replaced, the light's strength (its largest part) kept */
        m = col[0] > col[1] ? col[0] : col[1];
        m = m > col[2] ? m : col[2];
        col[0] = s_lightCol[0] * m, col[1] = s_lightCol[1] * m, col[2] = s_lightCol[2] * m;
    }
    if (s_lightI)
        col[0] *= s_lightK, col[1] *= s_lightK, col[2] *= s_lightK;
}

/* ---- the water ---- */

static int s_waterC, s_waterA;
static unsigned s_waterCol;
static float s_waterAlpha;

void luaFxWaterSet(int hasColor, unsigned color, int hasAlpha, float alpha)
{
    s_waterC = hasColor;
    s_waterCol = color & 0xffffffu;
    s_waterA = hasAlpha;
    s_waterAlpha = alpha < 0.0f ? 0.0f : alpha > 1.0f ? 1.0f : alpha;
}

unsigned luaFxWaterVertex(unsigned argb)
{
    unsigned a, r, g, b;
    if (!s_waterC && !s_waterA)
        return argb;
    a = argb >> 24, r = argb >> 16 & 0xff, g = argb >> 8 & 0xff, b = argb & 0xff;
    if (s_waterC) {                         /* the height's grey times the tint */
        r = r * (s_waterCol >> 16 & 0xff) / 255u;
        g = g * (s_waterCol >> 8 & 0xff) / 255u;
        b = b * (s_waterCol & 0xff) / 255u;
    }
    if (s_waterA)
        a = (unsigned)((float)a * s_waterAlpha + 0.5f);
    return a << 24 | r << 16 | g << 8 | b;
}

void luaFxWaterFx(float *tint)
{
    if (!s_waterC)
        return;
    tint[0] *= (float)(s_waterCol >> 16 & 0xff) / 255.0f;
    tint[1] *= (float)(s_waterCol >> 8 & 0xff) / 255.0f;
    tint[2] *= (float)(s_waterCol & 0xff) / 255.0f;
}

/* ---- rc.veil (API 1.21): a colour over the finished 3D view, under the HUD (weather.c weatherViewVeil) ---- */

static unsigned s_veil;                     /* 0xAARRGGBB, alpha 0: none */

void luaFxVeilSet(unsigned argb)
{
    s_veil = argb;
}

unsigned luaFxVeil(void)
{
    return s_veil;
}

void luaFxResetAll(int camera)
{
    int any = s_fogOn || s_sunOn || s_lightI || s_lightC || s_waterC || s_waterA || s_veil || (camera && s_cam.on);
    s_veil = 0;
    luaFxFogSet(NULL);
    luaFxSunSet(NULL);
    luaFxLightsSet(0, 1.0f, 0, 0);
    luaFxWaterSet(0, 0, 0, 1.0f);
    if (camera) {
        camRelease();
        s_cam.infoOk = 0;
        s_cam.warnedVr = s_cam.warnedSplit = 0;
    }
    if (any)
        logLevel(5, "Lua: the scripts' scene overrides reset%s\n", camera ? " (the camera too)" : "");
}

/* ---- API 1.2: pause, time scale, the game's HUD, input capture, the input state, screenshots ----
 * rc.pause: the race frozen as the pause menu does it (0x83 {1, 1} and the gmp idle, as the quick pause 0x4caa60,
 * without its sign or menu); the race clock, physics, AI, water, particles, animations and sounds stand. rc.timeScale:
 * the frame's dt scaled (gmwin.c, after the -dev `timescale`), 0.05 .. 1. Both local only: refused in the network
 * modes 7 / 8 (the host's world can not stop). rc.hud(false): the cockpit, dials, map, chat lines and ShowFps are not
 * drawn (cockpit.c, maprace.c, chat.c, gmwin.c). rc.input.capture(true): the race's player maps and the race screen's
 * Esc (the pause menu) get nothing (gminput.c, racescr.c); the script still reads everything. All of it is released
 * by luaFxReleaseControls: the race's end, leaving the race, a mod reload and a script switched off or closed. */

static int s_paused, s_hudHidden, s_captured;
static float s_timeScale = 1.0f;

static int netMode(void)
{
    return gsGetMode() == 7 || gsGetMode() == 8;
}

int luaFxPause(int on)
{
    int p[2];
    if (on && netMode()) {
        logWarn("Lua: rc.pause is not allowed in a network race (the host's world can not stop)");
        return 0;
    }
    if (on && !s_paused) {
        p[0] = 1, p[1] = 1;
        gmpBroadcastMsg(0x83, p, 0);
        gmpSetGMPIdle();
        s_paused = 1;
        logLevel(5, "Lua: rc.pause on (race clock %.2f)\n", raceClock());
    } else if (!on && s_paused) {
        gmpClearGMPIdle();
        p[0] = 0, p[1] = 1;
        gmpBroadcastMsg(0x83, p, 0);
        s_paused = 0;
        logLevel(5, "Lua: rc.pause off (race clock %.2f)\n", raceClock());
    }
    return 1;
}

int luaFxPaused(void)
{
    return s_paused;
}

int luaFxSetTimeScale(float s)
{
    if (netMode() && s < 1.0f) {
        logWarn("Lua: rc.timeScale is not allowed in a network race");
        return 0;
    }
    s_timeScale = s < 0.05f ? 0.05f : s > 1.0f ? 1.0f : s;
    return 1;
}

float luaFxTimeScale(void)
{
    return s_timeScale;
}

void luaFxHud(int show)
{
    s_hudHidden = !show;
}

int luaFxHudHidden(void)
{
    return s_hudHidden;
}

void luaFxCapture(int on)
{
    s_captured = on;
}

int luaFxInputCaptured(void)
{
    return s_captured;
}

/* ---- API 1.3: rc.graphics - Shadows / Reflections switched at runtime, this session only (the ini is not written;
 * back to its values by luaFxReleaseControls). Shadows=realtime: the pixel shader's SH_ARRAY variant is made at the
 * start beside the plain one (d3d8emu.c), the level's set-up is made on the first switch (rtshadow.c
 * rtShadowRuntime), the shadow map's textures by the first view (made once, then kept). Reflections=realtime: the
 * cubes and the water's mirror are made by their first frame (reflect.c) and kept. Allowed in network races (only
 * this machine's picture changes). ---- */

static int s_gfxSet, s_gfxShadows, s_gfxRefl;     /* the ini's values while a script's are on */

static const char *gfxName(int which, int v)
{
    if (which == 0)
        return v == SHADOWS_REALTIME ? "realtime" : v == SHADOWS_OFF ? "off" : "original";
    return v == REFL_REALTIME ? "realtime" : v == REFL_OFF ? "off" : "original";
}

/* the log: the switch and the process's counts (a leak shows as a growing number over switches) */
static void gfxLog(const char *what)
{
#ifndef _WIN32                      /* (Linux: without the process's Windows counters) */
    logMsg("Lua: rc.graphics %s: Shadows=%s Reflections=%s", what, gfxName(0, g_modern.shadows),
           gfxName(1, g_modern.reflections));
#else
    PROCESS_MEMORY_COUNTERS_EX pm;
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    memset(&pm, 0, sizeof(pm));
    pm.cb = sizeof(pm);
    K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof(pm));
    logMsg("Lua: rc.graphics %s: Shadows=%s Reflections=%s (process: %lu KB private, %lu handles, %lu GDI objects)",
           what, gfxName(0, g_modern.shadows), gfxName(1, g_modern.reflections),
           (unsigned long)(pm.PrivateUsage >> 10), (unsigned long)handles,
           (unsigned long)GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS));
#endif
}

/* shadows / reflections: SHADOWS_* / REFL_*, -1 keeps; 1 done */
int luaFxGraphics(int shadows, int reflections)
{
    if (!s_gfxSet) {
        s_gfxSet = 1;
        s_gfxShadows = g_modern.shadows;
        s_gfxRefl = g_modern.reflections;
    }
    if (shadows >= 0)
        g_modern.shadows = shadows;
    if (reflections >= 0)
        g_modern.reflections = reflections;
    if (g_modern.shadows == SHADOWS_REALTIME)
        rtShadowRuntime();
    d8ShaderRefresh();
    gfxLog("set");
    return 1;
}

void luaFxGraphicsGet(int *shadows, int *reflections)
{
    *shadows = g_modern.shadows;
    *reflections = g_modern.reflections;
}

static void gfxRestore(void)
{
    if (!s_gfxSet)
        return;
    s_gfxSet = 0;
    g_modern.shadows = s_gfxShadows;
    g_modern.reflections = s_gfxRefl;
    d8ShaderRefresh();
    gfxLog("back to the ini");
}

void luaFxReleaseControls(void)
{
    if (s_paused || s_hudHidden || s_captured || s_timeScale != 1.0f)
        logLevel(5, "Lua: the scripts' pause / HUD / input capture / time scale released\n");
    luaFxPause(0);
    s_hudHidden = 0;
    s_captured = 0;
    s_timeScale = 1.0f;
    gfxRestore();                           /* (API 1.3: Shadows / Reflections back to the ini's) */
}

/* gmwin.c, the views: while the race is paused carCamApply (0x5008d0) is not called (the car's 0x66 waits for the
 * gmp), so a script camera is applied here to view 0 */
void luaFxCamPaused(struct R3D_CAMERA *cam, int view)
{
    static LARGE_INTEGER last;
    LARGE_INTEGER f, c;
    float dt;
    if (!cam || view != 0 || !gmpIsGMPIdle() || !s_cam.on)
        return;
    f.QuadPart = platCounterFreq();
    c.QuadPart = platCounter();
    dt = last.QuadPart ? (float)((double)(c.QuadPart - last.QuadPart) / (double)f.QuadPart) : 0.016f;
    last = c;
    luaFxCamApply(cam, 0, dt > 0.1f ? 0.1f : dt);
}

/* ---- the input state (rc.input) ---- */

static unsigned char s_keyNow[256], s_keyPrev[256];
static volatile LONG s_mDx, s_mDy, s_mWheel;
static int s_mFrameDx, s_mFrameDy, s_mFrameWheel, s_rawOk;
static unsigned s_padPrev[2], s_padNow[2];
static int s_okLast = 1;            /* the input was allowed in the last frame */
static PADSTATE s_padState[2];
static int s_padKind[2], s_padOk[2];
typedef struct FEED {
    double t;
    int vk, down, player;           /* down: 1 down, 0 up, 2 a tap */
    unsigned pad;
} FEED;
static FEED s_feed[32];
static int s_nFeed = -1, s_feedNext;
static unsigned char s_feedKey[256];        /* 1 held, 2 tapped (this frame only) */
static unsigned s_feedPad[2], s_feedTap[2];
static double s_feedT0;

static const struct { const char *name; int vk; } s_keys[] = {
    {"Space", VK_SPACE}, {"Enter", VK_RETURN}, {"Return", VK_RETURN}, {"Esc", VK_ESCAPE}, {"Escape", VK_ESCAPE},
    {"Tab", VK_TAB}, {"Backspace", VK_BACK}, {"Shift", VK_SHIFT}, {"Ctrl", VK_CONTROL}, {"Control", VK_CONTROL},
    {"Alt", VK_MENU}, {"Up", VK_UP}, {"Down", VK_DOWN}, {"Left", VK_LEFT}, {"Right", VK_RIGHT},
    {"PageUp", VK_PRIOR}, {"PageDown", VK_NEXT}, {"Home", VK_HOME}, {"End", VK_END}, {"Insert", VK_INSERT},
    {"Delete", VK_DELETE}, {"Plus", VK_OEM_PLUS}, {"Minus", VK_OEM_MINUS}, {"Comma", VK_OEM_COMMA},
    {"Period", VK_OEM_PERIOD}, {"MouseLeft", VK_LBUTTON}, {"MouseRight", VK_RBUTTON}, {"MouseMiddle", VK_MBUTTON},
    {NULL, 0}};

/* a key's name as a virtual key: letters, digits, F1 .. F24, the names above; 0 unknown */
static int vkOf(const char *n)
{
    int i;
    if (!n || !n[0])
        return 0;
    if (!n[1] && ((n[0] >= 'A' && n[0] <= 'Z') || (n[0] >= '0' && n[0] <= '9')))
        return n[0];
    if (!n[1] && n[0] >= 'a' && n[0] <= 'z')
        return n[0] - 'a' + 'A';
    if ((n[0] == 'F' || n[0] == 'f') && n[1] >= '1' && n[1] <= '9' && atoi(n + 1) >= 1 && atoi(n + 1) <= 24)
        return VK_F1 + atoi(n + 1) - 1;
    for (i = 0; s_keys[i].name; i++)
        if (!_stricmp(s_keys[i].name, n))
            return s_keys[i].vk;
    return 0;
}

static const struct { const char *name; unsigned bit; } s_padButtons[] = {
    {"a", PADB_A}, {"cross", PADB_A}, {"b", PADB_B}, {"circle", PADB_B}, {"x", PADB_X}, {"square", PADB_X},
    {"y", PADB_Y}, {"triangle", PADB_Y}, {"lb", PADB_LB}, {"l1", PADB_LB}, {"rb", PADB_RB}, {"r1", PADB_RB},
    {"back", PADB_BACK}, {"view", PADB_BACK}, {"share", PADB_BACK}, {"create", PADB_BACK}, {"select", PADB_BACK},
    {"start", PADB_START}, {"menu", PADB_START}, {"options", PADB_START}, {"ls", PADB_LS}, {"l3", PADB_LS},
    {"rs", PADB_RS}, {"r3", PADB_RS}, {"guide", PADB_GUIDE}, {"ps", PADB_GUIDE}, {"touchpad", PADB_PAD},
    {"mute", PADB_MUTE}, {NULL, 0}};

unsigned luaFxPadButton(const char *name)
{
    int i;
    for (i = 0; name && s_padButtons[i].name; i++)
        if (!_stricmp(s_padButtons[i].name, name))
            return s_padButtons[i].bit;
    return 0;
}

const char *luaFxPadButtonName(int i, unsigned *bit)
{
    if (i < 0 || !s_padButtons[i].name)
        return NULL;
    *bit = s_padButtons[i].bit;
    return s_padButtons[i].name;
}

/* test aid (rebuild only, default off): RCCARSRE_LUAINPUT="<s>:<key|pad1.button|pad2.button>[+|-][,...]" - at <s>
 * seconds after the first rc.input frame a key (a name as rc.input.key's) or a pad button (rc.input.pad's names) goes
 * down (+), up (-) or is tapped (no sign: down for one frame); fed at the rc.input layer only (no OS input, the game
 * itself does not see it), the focus rule not applied to it */
static void feedFrame(void)
{
    double t;
    LARGE_INTEGER f, c;
    int i;
    if (s_nFeed < 0) {
        char v[512], *p;
        s_nFeed = 0;
        if (platGetEnv("RCCARSRE_LUAINPUT", v, sizeof(v)) && v[0]) {
            for (p = strtok(v, ","); p && s_nFeed < 32; p = strtok(NULL, ",")) {
                char *c2 = strchr(p, ':'), name[32];
                size_t l;
                if (!c2)
                    continue;
                lstrcpynA(name, c2 + 1, sizeof(name));
                l = strlen(name);
                s_feed[s_nFeed].down = 2;
                if (l && (name[l - 1] == '+' || name[l - 1] == '-')) {
                    s_feed[s_nFeed].down = name[l - 1] == '+';
                    name[l - 1] = 0;
                }
                s_feed[s_nFeed].t = atof(p);
                if (!_strnicmp(name, "pad1.", 5) || !_strnicmp(name, "pad2.", 5)) {
                    s_feed[s_nFeed].player = name[3] - '1';
                    s_feed[s_nFeed].pad = luaFxPadButton(name + 5);
                } else
                    s_feed[s_nFeed].vk = vkOf(name);
                s_nFeed++;
            }
            logMsg("Lua: test aid RCCARSRE_LUAINPUT: %i step(s)", s_nFeed);
        }
        f.QuadPart = platCounterFreq();
        c.QuadPart = platCounter();
        s_feedT0 = (double)c.QuadPart / (double)f.QuadPart;
    }
    for (i = 0; i < 256; i++)               /* (a tap is up again a frame later) */
        if (s_feedKey[i] == 2)
            s_feedKey[i] = 0;
    s_feedTap[0] = s_feedTap[1] = 0;
    if (!s_nFeed)
        return;
    f.QuadPart = platCounterFreq();
    c.QuadPart = platCounter();
    t = (double)c.QuadPart / (double)f.QuadPart - s_feedT0;
    while (s_feedNext < s_nFeed && s_feed[s_feedNext].t <= t) {
        const FEED *e = &s_feed[s_feedNext++];
        if (e->pad) {
            if (e->down == 1)
                s_feedPad[e->player] |= e->pad;
            else if (e->down == 0)
                s_feedPad[e->player] &= ~e->pad;
            else
                s_feedTap[e->player] |= e->pad;
        } else if (e->vk)
            s_feedKey[e->vk] = (unsigned char)(e->down == 2 ? 2 : e->down);
        logLevel(5, "Lua: test aid RCCARSRE_LUAINPUT at %.2f s: %s %s\n", t, e->pad ? "pad button" : "key",
                 e->down == 2 ? "tapped" : e->down ? "down" : "up");
    }
}

/* the input may be read now: this game in front, no text field of a menu or the race chat taking keys */
static int inputAllowed(void)
{
    GMPGROUP *top;
    if (!platAppInForeground())     /* (the foreground window is one of ours, plat_win32.c) */
        return 0;
    if (netChatTyping())
        return 0;
    if ((top = gmpGetTopScreen()) != NULL) {
        GMPADDR *fa = gmpGroupGetFocus(top, NULL, NULL);
        if (fa && fa->proc == gmrEditProc)
            return 0;
    }
    return 1;
}

/* luamod.c, once a frame before the scripts' onFrame */
void luaFxInputFrame(void)
{
    static int only = -1;
    int i, ok = inputAllowed(), p;
    if (only < 0) {     /* test aid (rebuild only): RCCARSRE_LUAINPUTONLY=1 - rc.input sees the fed input alone (the
                         * keyboard, mouse and pads of a PC in use do not reach the script) */
        char v[8];
        only = platGetEnv("RCCARSRE_LUAINPUTONLY", v, sizeof(v)) && v[0] == '1';
        if (only)
            logMsg("Lua: test aid RCCARSRE_LUAINPUTONLY: the real keyboard, mouse and pads are not read by rc.input");
    }
    if (only)
        ok = 0;
    feedFrame();
    memcpy(s_keyPrev, s_keyNow, sizeof(s_keyPrev));
    for (i = 1; i < 256; i++)
        s_keyNow[i] = (unsigned char)((ok && platKeyDown((unsigned)i)) || s_feedKey[i]);
    s_mFrameDx = (int)InterlockedExchange(&s_mDx, 0);
    s_mFrameDy = (int)InterlockedExchange(&s_mDy, 0);
    s_mFrameWheel = (int)InterlockedExchange(&s_mWheel, 0);
    if (!ok)
        s_mFrameDx = s_mFrameDy = s_mFrameWheel = 0;
    for (p = 0; p < 2; p++) {
        s_padPrev[p] = s_padNow[p];
        s_padOk[p] = g_modern.gamepad && padState(modernPadSlot(p), &s_padState[p], &s_padKind[p]);
        if (!ok)
            memset(&s_padState[p], 0, sizeof(s_padState[p])), s_padState[p].dpad = -1;
        s_padNow[p] = s_padState[p].buttons | s_feedPad[p] | s_feedTap[p];
        s_padState[p].buttons = s_padNow[p];
        if (s_feedPad[p] || s_feedTap[p])
            s_padOk[p] = 1;
    }
    if (ok && !s_okLast) {                  /* (the focus back: what is held now is no new press) */
        memcpy(s_keyPrev, s_keyNow, sizeof(s_keyPrev));
        s_padPrev[0] = s_padNow[0], s_padPrev[1] = s_padNow[1];
    }
    s_okLast = ok;
}

int luaFxKey(const char *name, int edge)
{
    int vk = vkOf(name);
    if (!vk)
        return -1;
    return edge ? s_keyNow[vk] && !s_keyPrev[vk] : s_keyNow[vk] != 0;
}

/* gmwin.c WM_INPUT: the mouse's relative motion and wheel (registered at the first rc.input.mouse) */
void luaFxRawInput(__int64 lp)
{
#ifdef _WIN32
    RAWINPUT ri;
    UINT size = sizeof(ri);
    if (!s_rawOk)
        return;
    if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) == (UINT)-1)
        return;
    if (ri.header.dwType != RIM_TYPEMOUSE)
        return;
    if (!(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
        InterlockedExchangeAdd(&s_mDx, ri.data.mouse.lLastX);
        InterlockedExchangeAdd(&s_mDy, ri.data.mouse.lLastY);
    }
    if (ri.data.mouse.usButtonFlags & RI_MOUSE_WHEEL)
        InterlockedExchangeAdd(&s_mWheel, (short)ri.data.mouse.usButtonData);
#else
    (void)lp;                       /* (interim on Linux: rc.input.mouse has no relative motion yet) */
#endif
}

void luaFxMouse(int *dx, int *dy, int *wheel, int *buttons)
{
#ifdef _WIN32
    if (!s_rawOk) {                         /* (the raw mouse for this window; MouseCamera may have done it already) */
        RAWINPUTDEVICE rid;
        rid.usUsagePage = 1;
        rid.usUsage = 2;
        rid.dwFlags = 0;
        rid.hwndTarget = g_hWnd;
        s_rawOk = RegisterRawInputDevices(&rid, 1, sizeof(rid)) != 0;
    }
#endif
    *dx = s_mFrameDx;
    *dy = s_mFrameDy;
    *wheel = s_mFrameWheel;
    *buttons = (s_keyNow[VK_LBUTTON] ? 1 : 0) | (s_keyNow[VK_RBUTTON] ? 2 : 0) | (s_keyNow[VK_MBUTTON] ? 4 : 0);
}

int luaFxPad(int player, PADSTATE *st, unsigned *pressed, int *kind)
{
    if (player < 0 || player > 1 || !s_padOk[player])
        return 0;
    *st = s_padState[player];
    *pressed = s_padNow[player] & ~s_padPrev[player];
    *kind = s_padKind[player];
    return 1;
}

/* rc.screenshot: the next presented frame as a PNG (devmode.c's screenshot); hide: the scripts' HUD items are not
 * drawn in that frame (luamod.c asks luaFxShotHidesHud) */
static int s_shotHide, s_shotPending;

/* the file's name made now; the shot itself is of the frame drawn in this tick (luaFxShotHidesHud arms it after the
 * scripts' HUD would be drawn, and the next tick's swap presents that frame) */
const char *luaFxScreenshot(int hideScriptHud)
{
    s_shotHide = hideScriptHud;
    s_shotPending = 1;
    return devScreenshot(0);
}

int luaFxShotHidesHud(void)
{
    int h = s_shotPending && s_shotHide;
    if (s_shotPending) {
        devScreenshotArm();
        logLevel(5, "Lua: rc.screenshot armed after frame %i was drawn%s\n", d8FrameNo(),
                 h ? " without the scripts' HUD" : "");
    }
    s_shotPending = 0;
    s_shotHide = 0;
    return h;
}
