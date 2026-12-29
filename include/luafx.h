/* The mods' Lua scripts' local scene effects (modern, not in the original; src\modern\luafx.c): the race camera's
 * override (rc.camera), the fog (rc.fog), the sun / light direction (rc.sun), the point lights (rc.lights) and the
 * water's tint (rc.water). The scripts set them through luamod.c; the game's code calls the hooks below at the one
 * place each effect is made. Without an override every hook leaves the game's values as they are. Nothing here
 * reaches the race's state or the network: it changes only what this machine draws. */
#ifndef LUAFX_H
#define LUAFX_H

struct R3D_CAMERA;

/* ---- rc.camera ---- */
typedef struct LUACAMREQ {
    int hasPos;                     /* pos given (world) */
    float pos[3];
    int hasOffset;                  /* offset given: pos = the car's position + offset in the car's own axes */
    float offset[3];
    int hasTarget;                  /* target given (world) */
    float target[3];
    int car;                        /* the racer looked at (and offset from), 0 ..; -1 none */
    float fov;                      /* the vertical field of view in degrees; 0: the game's */
    float blend;                    /* seconds from the game's camera to this one (and back at the release) */
    float roll;                     /* (API 1.2) degrees about the view direction, positive clockwise */
} LUACAMREQ;
void luaFxCamSet(const LUACAMREQ *req);     /* NULL: back to the game's camera (blended) */
/* carcam.c carCamApply: after the game's camera is written; padPlayer as CARCAMIN's (0 / 1, -1) */
void luaFxCamApply(struct R3D_CAMERA *cam, int padPlayer, float dt);
/* the last race camera of player 1 (after the override): 0 when there is none */
int luaFxCamInfo(float *pos, float *dir, float *fovDeg, int *overridden, float *blend);

/* ---- rc.fog ---- */
typedef struct LUAFOGREQ {
    int hasColor, hasNear, hasFar, hasDensity;
    unsigned color;                 /* 0xRRGGBB */
    float nearZ, farZ, density;
} LUAFOGREQ;
void luaFxFogSet(const LUAFOGREQ *req);     /* NULL: the level's fog */
/* fog.c fogFrame: the values handed to the renderer (rhwSetFog) */
void luaFxFog(unsigned *color, float *start, float *end, float *density);

/* ---- rc.sun ---- */
void luaFxSunSet(const float *toLight);     /* unit vector from the ground to the sun; NULL: the level's */
const float *luaFxSunDir(void);             /* rtshadow.c: the override, NULL none */
void luaFxSunAngles(float *azimuthDeg, float *elevationDeg);   /* carenv.c carLightDraw: replaced when set */

/* ---- rc.lights ---- */
void luaFxLightsSet(int hasIntensity, float intensity, int hasColor, unsigned color);  /* (0, .., 0, ..): reset */
void luaFxLight(float *col);                /* ptlight.c ptLightView: a light's colour x its strength now */

/* ---- rc.water ---- */
void luaFxWaterSet(int hasColor, unsigned color, int hasAlpha, float alpha);   /* (0, .., 0, ..): reset */
unsigned luaFxWaterVertex(unsigned argb);   /* water.c writeMesh: a sea vertex's colour */
void luaFxWaterFx(float *tint);             /* reflect.c: WaterFx's shallow tint (rgb) */

/* ---- rc.veil (API 1.21) ---- */
void luaFxVeilSet(unsigned argb);           /* 0xAARRGGBB over the finished view, under the HUD; 0: none */
unsigned luaFxVeil(void);                   /* weather.c weatherViewVeil */

/* every override dropped at once (the race's end, leaving the race, a mod reload); camera: 1 also the camera */
void luaFxResetAll(int camera);

/* ---- API 1.2 (photo mode building blocks) ---- */
int luaFxPause(int on);                     /* 0: refused (a network race) */
int luaFxPaused(void);
int luaFxSetTimeScale(float s);             /* 0.05 .. 1; 0: refused */
float luaFxTimeScale(void);                 /* gmwin.c: the frame's dt times this */
void luaFxHud(int show);
int luaFxHudHidden(void);                   /* cockpit.c, maprace.c, chat.c, gmwin.c (ShowFps): not drawn */
void luaFxCapture(int on);
int luaFxInputCaptured(void);               /* gminput.c (the race's player maps), racescr.c (Esc): nothing */
void luaFxReleaseControls(void);            /* pause, HUD, capture, time scale, graphics back (luamod.c) */
int luaFxGraphics(int shadows, int reflections);    /* (API 1.3) SHADOWS_* / REFL_*, -1 keeps */
void luaFxGraphicsGet(int *shadows, int *reflections);
void luaFxCamPaused(struct R3D_CAMERA *cam, int view);  /* gmwin.c: a script camera while the race is paused */
void luaFxInputFrame(void);                 /* luamod.c, once a frame */
int luaFxKey(const char *name, int edge);   /* held / pressed this frame; -1 unknown name */
void luaFxRawInput(__int64 lp);             /* gmwin.c WM_INPUT */
void luaFxMouse(int *dx, int *dy, int *wheel, int *buttons);
struct PADSTATE;
int luaFxPad(int player, struct PADSTATE *st, unsigned *pressed, int *kind);
unsigned luaFxPadButton(const char *name);  /* PADB_* of a name ("a", "cross", "back", "share" ..), 0 none */
const char *luaFxPadButtonName(int i, unsigned *bit);   /* the names in order, NULL after the last */
const char *luaFxScreenshot(int hideScriptHud);         /* the PNG's path */
int luaFxShotHidesHud(void);                /* luamod.c luaModsDraw: this frame's script HUD left out (once) */

#endif
