/* The renderer driver (RCCARS.exe 0x45c000 - 0x46d000, originally on Direct3D 8), ported onto d3d8emu.h. */
#ifndef DRV_H
#define DRV_H

#include "rend.h"

/* the driver's view of the device (DAT_00e32668 of the original) */
typedef struct DRVSYS {
    int multiTexture;               /* [0x35] */
    int maxStages;                  /* [0x36] */
    unsigned srcBlendCaps;          /* caps +0x2c */
    unsigned destBlendCaps;         /* caps +0x30 */
    unsigned *modeFlags;            /* [0x33] + 0x14: the rhw mode's option flags */
} DRVSYS;

extern DRVSYS g_drv;

/* matSortLayers 0x46fa50: layers by slot (the texture of each slot and its layer number) */
typedef struct LAYERSETUP {         /* 0xb4 bytes in the original */
    int count;                      /* [0x00] */
    TEXTURE *tex[20];               /* [0x01] slot order: BAS1, BAS2, BAS3, BAS4, LM 0x10..0x13, ALP 0x1000..,
                                     * DET 0x100.. */
    int layer[20];                  /* [0x15] the layer number of each, -1 none */
} LAYERSETUP;

int matSortLayers(int n, TEXTURE *const *tex, const unsigned *slot, LAYERSETUP *out);   /* 0x46fa50 */

int drvTexProc(TEXTURE *tex, int op);                       /* 0x46b0f0 */
void drvInstallRend(void);                                  /* 0x461180 */
void drvInstallTex(void);                                   /* 0x46aad0 */
void drvDefaultStates(void);                                /* 0x45dd70 */
void drvSetFilters(int bilinear, int mipmaps, int mipFilter, int aniso);   /* 0x45d7b0 */
void drvSetZEnable(int w);                                  /* 0x45dc90 */
void drvSetZRange(float zmin, float zmax);                  /* 0x460fa0 (kept, never read) */
void drvSetMultiStage(int on);                              /* 0x45dd00 */
void drvSetZFunc(int on);                                   /* 0x45dc00 */
void drvSetZWrite(int on);                                  /* 0x45dc60 */
int drvSetFog(int on);                                      /* 0x461970: returns the switch it replaced */
void drvSetFogTableMode(int mode);  /* modern (Lua rc.fog): 1 EXP (the original's), 3 LINEAR */
int drvGetFog(void);                                        /* 0x461960 */
void drvSetFogParams(unsigned color, float start, float end, float density);   /* 0x4618e0 (driver op 0xb) */
int drvDrawLine(RENDVERTEX *a, RENDVERTEX *b, RENDMAT *m);  /* 0x462500 */
void drvSetState(RENDMAT *m);                               /* 0x45c410 */
void drvBlendFlags(unsigned flags);                         /* 0x45c3c0 */
int drvDrawPoly(int n, RENDVERTEX *v, RENDMAT *m);          /* 0x461c20 */
int drvDrawPolyLayers2(int n, RENDVERTEX *v, RENDMAT *m);   /* 0x461ff0 (interim: screen vertices) */
void drvSetProjection(float a, float b);                     /* 0xe32ab0 / 0xe32ab4: z' = a - b / z */
void drvInstall3D(void);                                    /* the 3D part of 0x461180 (drv3d.c) */
/* the hardware light (drv3d.c; the renderer's slots 0x7dd1b0 / 0x7ddb28 / 0x7dd178, installed by 0x460ba0; only
 * the car light 0x507950 calls them). desc: the renderer's light record (0x44 bytes): type 0 point, 1 spot, 2
 * directional; diffuse, specular, ambient 0xAARRGGBB; position, direction; range, falloff, attenuation 0 .. 2,
 * theta, phi */
void drvLightSet(int index, const unsigned *desc);          /* 0x460be0 */
void drvLightCtl(int index, int on);                        /* 0x460dc0: index -1 = D3DRS_LIGHTING */
void drvLightAmbient(unsigned color);                       /* 0x460e30 D3DRS_AMBIENT */
extern int g_drvLighting;           /* D3DRS_LIGHTING is on (the car light) */
extern float g_drvLitValue;         /* not in the original: the lit car's light value (ShadowSelf, carenv.c) */
struct R3DOBJ;
/* 0x4670e0 (drv3d.c): the dirt layer over the object's faces whose first texture is baseTex */
int drvObjDrawDirt(struct R3DOBJ *o, TEXTURE *baseTex, TEXTURE *texA, TEXTURE *texB, float factor);
int drvDetailBegin(unsigned *savedLodBias);                   /* 0x466ae0 the environment's detail pass */
int drvDetailEnd(unsigned savedLodBias);                      /* 0x466cf0 */
int drvObjDrawDetail(struct R3DOBJ *o, TEXTURE *const *tex, const float *lodBias, const float *scale,
                     const unsigned *tf);                     /* 0x466d80 */

int drvTexSetSource(TEXTURE *tex, int stage);              /* 0x46aeb0 the texture on a stage (NULL: none) */
int drvTexAddress(TEXTURE *tex, int stage);                /* 0x46ad90 its address modes (clamp u / v) */
void drvUseTexture(TEXTURE *tex);                          /* PTR 0x564538 + DAT 0x1476398 for an uploaded texture */
void drvSetBlendMode(int mode);                            /* 0x45c6e0 rendSetBlendMode */
void drvSetTexStages(unsigned flags);                      /* 0x45c980 rendSetTexStages */

/* the modern shadow map (not in the original; src\modern\rtshadow.c sets them around a view) */
extern int g_drvShadowCast;         /* the casters' pass is open: objects are drawn depth only */
extern int g_drvShadowRecv;         /* the opaque base passes take the shadow */
extern int g_drvShadowCastN;        /* the objects drawn into the map (a count for the log) */
int drvCastStatic(struct R3DOBJ *o);    /* ShadowCasters=all: a static level mesh into the casters' pass */
extern int g_drvCarTexMatrix;       /* a car's environment texture matrix is on stage 1 (carenv.c, 0x507640) */
extern int g_drvPointLights;        /* PointLights=1: the view's point lights are set (src\modern\ptlight.c) */
/* the modern reflections (RcCarsRe.ini Reflections / WaterFx; src\modern\reflect.c, drv3d.c) */
struct D8TEXTURE;
struct D8WATER;
struct R3DOBJ;
extern struct D8TEXTURE *g_drvEnvCube;      /* the realtime cube of the car being drawn (NULL: the original's) */
extern int g_drvReflPass;                   /* a reflection's own pass is being drawn */
extern struct D8TEXTURE *g_drvLevelEnvCube; /* the environment mapped level meshes' realtime cube (NULL: the original's) */
extern int g_drvReflSkipLevelEnv;           /* that cube's own pass: the environment mapped level meshes are left out */
extern int g_drvHudPass;                    /* the cockpit's own camera pass (2D HUD, cockpit.c): no SSAO weights */
extern TEXTURE *g_drvLastTex[4];   /* not in the original (the Godot link): the texture drvTexSetSource put on a stage */
extern int (*g_drvIsSea)(const struct R3DOBJ *o);  /* one of the sea's meshes */
extern struct D8WATER g_drvWater;           /* the water pass's constants of the view */
extern struct D8TEXTURE *g_drvWaterRefl;    /* the view's planar reflection (NULL: none) */
extern int g_drvWaterOn;                    /* WaterFx in this view */
extern int g_drvSeaDrawn;                   /* a sea mesh was drawn in a view's pass since cleared */

extern int g_drvCull;               /* 0xe2b7d4 the cull mode last set */
extern int g_drvZBias;              /* 0xe2b7dc */
extern unsigned g_drvTFactor;       /* 0xe2b818 the TEXTUREFACTOR last set */

#endif
