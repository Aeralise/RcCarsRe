/* The cars' dust (0x52e170 - 0x52eff0; src\game\cardust.c, leaves in src\game\sfxmath.c). */
#ifndef CARDUST_H
#define CARDUST_H

#include "part.h"

struct CARPHYS;

typedef struct DUSTSURF {           /* 0x20 bytes, 0x165c7a0 ..: a surface's dust (sliders surf_<name>) */
    int id;                         /* +0x00 the surface id */
    float intScale;                 /* +0x04 DustX_IntScale / 100 */
    float r, g, b, a;               /* +0x08 DustX_ColorR / G / B / A */
    float timeLife;                 /* +0x18 DustX_TimeLife / 100 */
    float timeLifeDisp;             /* +0x1c DustX_TimeLifeDisp / 100 */
} DUSTSURF;

typedef struct DUSTUSER {           /* the emitter's user data, 0x28 bytes */
    int player;                     /* +0x00 the car is a player's active one */
    struct CARPHYS *car;            /* +0x04 */
    int wheel;                      /* +0x08 */
    const DUSTSURF *surf;           /* +0x0c */
    float vel[3];                   /* +0x10 the velocity new particles start from */
    float eye[3];                   /* +0x1c scratch: a view's camera position */
} DUSTUSER;

/* src\game\sfxmath.c */
double dustGrow(float life, float lifeLeft, float k);                               /* 0x52e2f0 */
int dustUpdate(PARTICLE *p, const float *accel, float dt, float speedAtt, int mode);    /* 0x52ead0 */
float dustDirtWash(float dirt, float dt);                                           /* 0x52e490 (water) */
float dustDirtGain(float dirt, float rate, float dt, int water);                    /* 0x52e490 (dirt) */
float dustRate(double spline, float scale);                                         /* 0x52e490 (rate) */

/* src\game\cardust.c */
int dustCreateEmitter(struct CARPHYS *c, int player, int wheel);                    /* 0x52e170 */
void dustCarGone(struct CARPHYS *c);        /* the car is destroyed: its emitters end (emit module message 5) */

#endif
