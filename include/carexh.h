/* The cars' exhaust smoke (0x5302f0 - 0x530ce0, the emitter point 0x50be30; src\game\carexh.c, leaves in
 * src\game\sfxmath.c). */
#ifndef CAREXH_H
#define CAREXH_H

#include "part.h"

struct CARPHYS;

#define PF_EXH_BURST    0x10        /* particle flag: made during the burst (drawn with ExplodeAlpha) */

typedef struct EXHUSER {            /* the emitter's user data, 0x38 bytes */
    int player;                     /* +0x00 the car is a player's active one */
    struct CARPHYS *car;            /* +0x04 */
    float dir[3];                   /* +0x08 the resonator end's direction in the world ((0, 0, 1) at the start) */
    float vel[3];                   /* +0x14 the car's velocity (0x50b810) */
    float grey;                     /* +0x20 the smoke's colour, 0 .. 255 (255 at the start) */
    float unk24;                    /* +0x24 255 at the start, not read */
    int jumpWas;                    /* +0x28 the Jump action's bit at the last step */
    int spin;                       /* +0x2c this step: the rear wheels spin */
    int boost;                      /* +0x30 this step: the booster fires */
    float burst;                    /* +0x34 the burst's time left (-1: none) */
} EXHUSER;

/* src\game\sfxmath.c */
void exhaustPoint(const float *m, const float *endPos, const float *endDir, float *outPos, float *outDir); /* 0x50be30 */
double exhaustGrow(float life, float lifeLeft, float k);                            /* 0x5304a0 (the size) */
unsigned exhaustAlpha(unsigned color, float explodeAlpha);                          /* 0x5304a0 (the burst's alpha) */
int exhaustUpdate(PARTICLE *p, const float *accel, float dt, float speedAtt, int mode);     /* 0x530970 */
float exhaustGrey(float grey, float dt, int burst, float explodeColor);             /* 0x530530 (0x530779 ..) */

/* src\game\carexh.c */
int exhaustCreateEmitter(struct CARPHYS *c, int player);                            /* 0x5302f0 */

#ifdef RC_NATIVE_RENDER             /* (native renderer DepthParticles: whose emitter it is; carexh.c, burst.c, envfx.c) */
struct EMITTER;
int exhaustOwns(const struct EMITTER *e);
int burstSmokeOwns(const struct EMITTER *e);
int hatchOwns(const struct EMITTER *e);
#endif

#endif
