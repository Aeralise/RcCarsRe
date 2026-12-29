/* The burst manager 'BRMN' (0x52d6e0 - 0x52e165: the Guard's and the Btr tower's machine-gun bursts), its hit
 * effects (the bullet dust 0x52c620 .. 0x52cba0, the bullet explode 0x52cbb0 .. 0x52d0f3), the cars' burst smoke
 * (0x52d100 .. 0x52d6d0), the bullet hit on a car (0x508400 / 0x508fe0 / 0x5086d0) and the footprints' pool
 * 'FOOT' (0x4783c0 - 0x478be0, 256 quads of 0x164 bytes). src\game\burst.c; the arithmetic leaves are in
 * src\game\burstmath.c (harness\bursttest.c). */
#ifndef BURST_H
#define BURST_H

#include "tex.h"

struct COLLOBJ;
struct CARPHYS;
struct EMITTER;
struct PARTICLE;
struct R3D_CAMERA;

/* ---- the footprints' pool 'FOOT' (0x4783c0) ---- */

typedef struct DECALVERT {          /* a 0x50-byte world vertex of 0x45b300 (the parts used) */
    float pos[3];                   /* +0x00 */
    unsigned color;                 /* +0x0c */
    float u, v;                     /* +0x10 / +0x14 */
    float rest[14];
} DECALVERT;

struct RENDMAT;
typedef void (*DECALCB)(void *arg, DECALVERT *v, struct RENDMAT *m);    /* + 0x15c, called before the draw */

typedef struct DECAL {              /* 0x164 bytes (0x478770 fills one) */
    int used;                       /* +0x000 */
    float life;                     /* +0x004 */
    float timeLeft;                 /* +0x008 below 0: freed by the next step */
    unsigned char alpha;            /* +0x00c the full alpha */
    unsigned char pad[3];
    DECALVERT v[4];                 /* +0x010 */
    TEXTURE *tex;                   /* +0x150 */
    float fadeIn;                   /* +0x154 */
    float fadeOut;                  /* +0x158 */
    DECALCB cb;                     /* +0x15c */
    void *cbArg;                    /* +0x160 */
} DECAL;

#ifdef _M_IX86
typedef char decal_layout_check[(sizeof(DECAL) == 0x164 && sizeof(DECALVERT) == 0x50) ? 1 : -1];
#endif

/* ---- src\game\burstmath.c (the leaves) ---- */
void vecRandomUnit(float *out, int (*rnd)(void));                                   /* 0x4105f0 */
void vecRandomCone(const float *dir, float span, float *out, int (*rnd)(void));     /* 0x4106d0 */
void vecPerpendicular(const float *n, float *out);                                  /* 0x4108d0 */
int burstShotPoint(const float *a, const float *b, float t, float period, int nShoots, float *out);  /* 0x52df40 */
/* 0x52ddc0's aim: the car's place led by speed x Offset x 0.5 along its z, plus the shot's point; the unit direction
 * from origin and the ray's length (at least 10, else 1.5 x the distance) */
void burstAim(const float *origin, const float *carPos, const float *carZ, double speedKmh, float offset,
              const float *shot, float *dir, float *len);
/* 0x508400's geometry: the car's box (twice its body box: centre carPos + off, half sizes half[3] = car data
 * + 0x5708 .. 0x5710 (z, x, y)) against the segment from the hit point to the shooter (0x508fe0); 0: missed */
int burstCarBoxHit(const float *hit, const float *origin, const float *carMatrix, const float *half, const float *off);
int burstRayBox(const float *o, const float *dir, const float *box, float len);    /* 0x508fe0 */
double burstGrow(float life, float lifeLeft, float scale, float time);              /* 0x52c750 / 0x52d280 */
void burstDustStep(struct PARTICLE *p, float dt, float decay);                      /* 0x52c860 / 0x52d390 */
void burstExplodeStep(struct PARTICLE *p, float dt, float scale, float timeScale);   /* 0x52cd30 */
unsigned burstExplodeAlpha(float life, float lifeLeft, float att, unsigned color);  /* 0x52cde0 */
/* 0x478770 (without the slot's choice): the quad about pos on the plane of normal, half size `size`, the first side
 * along dir (NULL: 0x4108d0's perpendicular of the normal) */
void decalSet(DECAL *d, const float *pos, const float *normal, float size, const float *dir, int alpha, TEXTURE *tex,
              DECALCB cb, float life, float fadeIn, float fadeOut, void *cbArg);
int decalStep(DECAL *d, float dt);                                                  /* 0x4789f0: 0 freed */

/* ---- src\game\burst.c ---- */
int burstCreateAddress(void);       /* 0x4a26b0 event 0xb: 'BRMN' (priority 0x37) and 'FOOT' (0x4783c0, 0x5e) */
void burstEnable(void);             /* 0x52d6e0 (the Guard's create): the burst manager works on this map */
/* 0x440390('BRMN', 0, 0x261, {pos, car}): a burst from pos at the car */
void burstShoot(const float *pos, struct COLLOBJ *car);
float burstLength(void);            /* a burst's time, (NShoots - 1) x TimeShoot (0x165c794) */
struct R3DINST;
/* the same with the shooter (rebuild only: MuzzleFlash's muzzle, src\modern\muzzle.c; not sent in the message) */
void burstShootFrom(const float *pos, struct COLLOBJ *car, struct R3DINST *shooter);
/* 0x478440: a footprint quad (NULL when the pool is full or not made) */
DECAL *decalAdd(const float *pos, const float *normal, float size, const float *dir, int alpha, TEXTURE *tex,
                DECALCB cb, float life, float fadeIn, float fadeOut, void *cbArg);
/* the cars' burst smoke (the effects' record + 0x14) */
struct EMITTER *burstSmokeCreate(struct CARPHYS *c);    /* 0x52d100 (NULL with VIDEO_Burst present and 0) */
void burstSmokeStart(struct EMITTER *e);                /* 0x52d240 */
void burstSmokeStop(struct EMITTER *e);                 /* 0x52d260 */

#endif
