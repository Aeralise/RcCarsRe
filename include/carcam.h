/* The race camera of a car (src\game\carcam.c): the follow block and the eased floats in the car's data
 * (car data + 0x6e0 .. + 0x7df), driven by '$CAR' message 0x66. See research\reimpl\camera_R2.md. */
#ifndef CARCAM_H
#define CARCAM_H

#include "follow.h"

typedef struct CARCAM {             /* car data + 0x6e0 (only floats: the original's layout) */
    float speedDist;                /* +0x6e0 the extra distance from the speed, eased */
    float boostDist;                /* +0x6e4 the extra distance while boosting forward, eased */
    float unk6e8;                   /* +0x6e8 not referenced */
    float angleUp;                  /* +0x6ec the line-of-sight raise (CDT), degrees, eased */
    float dirAdd;                   /* +0x6f0 its extra view pitch, degrees, eased */
    FOLLOW f;                       /* +0x6f4 */
} CARCAM;

typedef char carcam_layout_check[(offsetof(CARCAM, angleUp) == 0xc && offsetof(CARCAM, f) == 0x14 &&
                                  sizeof(CARCAM) == 0x100) ? 1 : -1];

/* what the camera reads of its car (the original takes them from the object and its car data) */
typedef struct CARCAMIN {
    const float *matrix;            /* obj + 0xf8 the instance's matrix */
    const float *com;               /* car data + 0x5884 the centre of mass (rigid body + 0x90) */
    const float *vel;               /* car data + 0x58e0 the rigid body's velocity */
    const float *omega;             /* car data + 0x58ec its angular velocity, rad/s */
    int boost, forw;                /* car data + 0x5754 / + 0x576c bit 0: the Boost / Forw actions held */
    int init;                       /* car data + 0x10 (1 after 0x4fd150) */
    int held, carried;              /* car data + 0xe828 / + 0xe82c: picked up by a character */
    float grabTime;                 /* car data + 0xe830 seconds since the grab (2e6 after the physics reset) */
    int padPlayer;                  /* rebuild only (modern PadCamera): the local player 0 / 1 owning the car, -1 */
} CARCAMIN;

void carCamLoadSettings(void);                                          /* 0x4f9f10 */
void carCamReset(CARCAM *c, const CARCAMIN *in);                        /* 0x500810 */
void carCamFollow(CARCAM *c, const CARCAMIN *in, float dt);             /* 0x500910 */
void carCamApply(R3D_CAMERA *cam, CARCAM *c, const CARCAMIN *in);       /* 0x5008d0 */
void carCamViewFov(R3D_CAMERA *cam);        /* modern: the field of view of a race view (RcCarsRe.ini HorPlus) */

#endif
