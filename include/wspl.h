/* The level's ambient water splashes (class 'WSPL', 0x527720 - 0x527f80; src\game\wspl.c) and the level effects
 * of the game system's GMP_INIT_MAP (GSYS 0x6b at 0x4a4135; src\game\envfx.c): trees, hatch smoke (0x530dd0 -
 * 0x531430), turning radars (0x52b950 - 0x52bbc0) and submarines (0x52c280 - 0x52c460). The arithmetic is in
 * src\game\wsplmath.c (compared with the original by harness\wspltest.c). */
#ifndef WSPL_H
#define WSPL_H

#include "part.h"

struct R3D_CAMERA;

/* the sliders WATER_SPLASH of 0x527460 that the particle functions read */
typedef struct WSPLSET {
    float angleSpan;                /* 0x165b528 AngleSpan / 1 (degrees) */
    float velLen;                   /* 0x165b52c VelLen / 100 */
    float velLenDisp;               /* 0x165b530 VelLenDisp / 100 */
    float velAtt;                   /* 0x165b53c VelAttenuation / 100 */
    float alphaAtt;                 /* 0x165b544 AlphaAttenuation / 100 */
    float scale;                    /* 0x575c64 Scale / 10 */
    float timeScale;                /* 0x575c68 TimeScale / 100 */
} WSPLSET;

/* a splash emitter's user data (0x2c bytes, 0x526d30: memory of 0x402ab0(1, 0x2c)) */
typedef struct WSPLUSER {
    struct R3D_CAMERA *cam;         /* +0x00 the view it was started for (0x526e40); its world matrix first */
    float camPos[3];                /* +0x04 */
    float up[3];                    /* +0x10 (0, 1, 0) */
    float side[3];                  /* +0x1c up x (emitter - camera), normalised */
    float len;                      /* +0x28 SplashLen / 100 */
} WSPLUSER;

#ifdef _M_IX86
typedef char wspluser_layout_check[(sizeof(WSPLUSER) == 0x2c) ? 1 : -1];
#endif

/* the sliders HATCH_SMOKE of 0x531160 that the particle functions read */
typedef struct HATCHSET {
    float twist;                    /* 0x5765dc TwistSpeed / 100 */
    float shiftXZ;                  /* 0x165cabc ShiftXZ / 100 */
    float speedY;                   /* 0x165caa4 SpeedY / 100 */
    float speedDecay;               /* 0x5765d0 SpeedDecay / 100 */
    float timePart;                 /* 0x5765c8 TimePart / 100 */
    float timePartDisp;             /* 0x5765cc TimePartDisp / 100 */
    float dynScale;                 /* 0x5765e0 DynamicScale / 10 */
    float dynScaleTime;             /* 0x5765e4 DynamicScaleTime / 100 */
} HATCHSET;

/* ---- src\game\wsplmath.c ---- */
void wsplStep(EMITTER *e, WSPLUSER *u, const float *camWorld);                         /* 0x526eb0 message 2 */
void wsplParticle(PARTICLE *p, float *ext, const EMITTER *e, const WSPLUSER *u, const WSPLSET *s,
                  int (*rnd)(void));                                                    /* 0x527010 message 5 */
int wsplUpdate(PARTICLE *p, const float *ext, float dt, const WSPLSET *s, int mode);    /* 0x5271f0 */
/* 0x527bb0 (0x527c10 .. 0x527cc9): the next splash's place, Radius from the mark in a random x / z direction */
void wsplPoint(const float *mark, float radius, float *out, int (*rnd)(void));
double wsplDelay(float delay, float disp, int (*rnd)(void));                            /* 0x527d3b .. 0x527d69 */
void hatchRandomXZ(float *out, int (*rnd)(void));                                       /* 0x531430 */
void hatchParticle(PARTICLE *p, const HATCHSET *s, int (*rnd)(void));                   /* 0x530ff0 message 5 */
double hatchGrow(float life, float lifeLeft, const HATCHSET *s);                        /* 0x530f00 */

/* ---- src\game\wspl.c ---- */
int wsplCreateAddress(void);        /* 0x4a2a48 (game event 0xb): 'WSPL', flags 1, priority 0x15 */

/* ---- src\game\envfx.c (GSYS 0x6b / 0x6c / GMP_TIMER) ---- */
void envTreesInit(void);            /* 0x52c520 */
int envHatchSmokeInit(void);        /* 0x52b8c0 */
int envRadarInit(void);             /* 0x52b950 */
int envSubmarineInit(void);         /* 0x52c280 */
void envAnimTerm(void);             /* 0x52b9b0 + 0x52c2e0 */
void envAnimFrame(void);            /* 0x52b9d0 + 0x52c2f0 (GSYS GMP_TIMER, not while the gmp is idle) */

#endif
