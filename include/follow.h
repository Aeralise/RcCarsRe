/* The "follow" library (0x471b20 - 0x4722c0, src\game\follow.c): a point that follows a target frame in the frame's
 * cylindrical coordinates, each coordinate eased by a 7-float smoother. The race camera is one of these blocks in the
 * car's data (car data + 0x6f4, src\game\carcam.c). Only floats, so the layouts are the original's on every target. */
#ifndef FOLLOW_H
#define FOLLOW_H

#include <stddef.h>
#include "r3d_camera.h"

typedef struct SMOOTHER {           /* 0x1c bytes; defaults 0x564860 = {0, 0, 2e6, 2e6, 2e6, 2e6, 0} */
    float goal;                     /* +0x00 */
    float deadZone;                 /* +0x04 no move while |x - goal| < deadZone + 1e-6 */
    float below;                    /* +0x08 the band under the goal */
    float above;                    /* +0x0c the band over the goal */
    float gain;                     /* +0x10 units per second towards the goal inside the band */
    float clampRate;                /* +0x14 units per second back into the band */
    float power;                    /* +0x18 gain x (|goal - x| / band) ^ power; 0: the gain alone */
} SMOOTHER;

typedef struct FOLLOW {             /* 0xec bytes */
    SMOOTHER dist;                  /* +0x00 A: the horizontal distance */
    SMOOTHER height;                /* +0x1c B: the height over the target */
    SMOOTHER azimuth;               /* +0x38 C: the angle about the target's back, degrees */
    SMOOTHER look;                  /* +0x54 D: the look direction's angle to the target */
    float pos[3];                   /* +0x70 world */
    float right[3];                 /* +0x7c */
    float up[3];                    /* +0x88 */
    float dir[3];                   /* +0x94 */
    float carPos[3];                /* +0xa0 written by '$CAR' 0x66 (car data + 0x794); not set by followInit */
    float prevM[16];                /* +0xac the last target matrix (written only) */
} FOLLOW;

typedef char follow_layout_check[(sizeof(SMOOTHER) == 0x1c && offsetof(FOLLOW, pos) == 0x70 &&
                                  offsetof(FOLLOW, dir) == 0x94 && offsetof(FOLLOW, prevM) == 0xac &&
                                  sizeof(FOLLOW) == 0xec) ? 1 : -1];

/* 0x5012f0's kind: the copies of pos / right / up / dir may be changed before the camera takes them */
typedef void (*FOLLOWCB)(float *pos, float *right, float *up, float *dir, void *user);

double moveTowards(float cur, float target, float rate, float dt);                 /* 0x49d8d0 */
double ratioPow(float a, float range, float power, float b);                       /* 0x49d830 */
void smootherStep(float x, float dt, const SMOOTHER *p, float *out);               /* 0x4722c0 */
double mapRange(float o0, float o1, float i0, float i1, float v);                  /* 0x40ba70 */
double vecLength(const float *v);                                                  /* 0x40bab0 */
void vecScale(float *v, float s);                                                  /* 0x40bae0 */
void vecCross(const float *a, const float *b, float *out);                         /* 0x4507a0 */
void vecRotateAxis(const float *v, const float *axis, float deg, float *out);      /* 0x415890 */
int vecRotateTowards(const float *a, const float *b, float deg, float *out);       /* 0x40b4c0 */

int followInit(FOLLOW *f);                                                         /* 0x471b20 */
void followSetParams(FOLLOW *f, const SMOOTHER *a, const SMOOTHER *b, const SMOOTHER *c, const SMOOTHER *d);
                                                                                   /* 0x471c00 */
int followStep(FOLLOW *f, const float *m, float dt);                               /* 0x471ca0 */
void followToCamera(const FOLLOW *f, R3D_CAMERA *cam, FOLLOWCB cb, void *user);    /* 0x472200 */

#endif
