/* The cars' visible wheels and suspension (src\game\carpose.c): the node tables found at the car's creation
 * (0x503e60), the rest matrices saved at the physics reset (0x504030) and the pose applied for every view just
 * before the car is drawn (0x504070). Offsets are the 32-bit original's. */
#ifndef CARPOSE_H
#define CARPOSE_H

#include "r3dobj.h"
#include "r3dscene.h"
#include "carphys.h"
#include "posemath.h"

typedef struct ANI1SPRING {         /* 0x58 bytes: a shock absorber of the Overkill, table + 0x2f4 + k * 0x58 */
    float length;                   /* +0x00 the rest length (WheelsVisual SpringLength) */
    float rest[16];                 /* +0x04 the node's rest local matrix */
    R3DOBJ *node;                   /* +0x44 SPRING_REAR_1 .. 4, SPRING_FRONT_1 .. 4 */
    float end[3];                   /* +0x48 the far end in the axle's frame */
    R3DOBJ *axle;                   /* +0x54 k < 4 REAR_AXLE, else FRONT_AXLE */
} ANI1SPRING;

typedef struct ANI1 {               /* 0x1424 bytes: the Overkill's node table, car data + 0x5d44 (the main model;
                                     * + 0x7168 / 0x858c / 0x99b0 the LOD models) */
    float attach[6][3];             /* +0x000 the WHEEL_* nodes in the car frame (4 used; 0x4f1aa0 reads them) */
    R3DOBJ *wheel[6];               /* +0x048 WHEEL_FRONT_LEFT, _FRONT_RIGHT, _REAR_LEFT, _REAR_RIGHT (0x573324) */
    float wheelRest[6][16];         /* +0x060 */
    R3DOBJ *steer[2];               /* +0x1e0 AXLE_FRONT_LEFT_SUPPORT / _RIGHT_SUPPORT (LOD2: the front wheels) */
    float steerRest[2][16];         /* +0x1e8 / +0x228 */
    float rearRest[16];             /* +0x268 */
    float frontRest[16];            /* +0x2a8 */
    R3DOBJ *rearAxle;               /* +0x2e8 REAR_AXLE */
    R3DOBJ *frontAxle;              /* +0x2ec FRONT_AXLE */
    int nSprings;                   /* +0x2f0 8 (the main model and LOD1) */
    ANI1SPRING spring[8];           /* +0x2f4 */
} ANI1;

typedef struct ANI2PART {           /* 0x44 bytes: a node of a Buggy wheel's arm and its rest local matrix */
    R3DOBJ *node;                   /* +0x00 */
    float rest[16];                 /* +0x04 */
} ANI2PART;

typedef struct ANIPAIR {            /* 0x88 bytes: the two halves of a Buggy / Hummer shock absorber */
    R3DOBJ *node[2];                /* +0x00 Spring<n>_1, Spring<n>_2 */
    float rest[2][16];              /* +0x08 / +0x48 */
} ANIPAIR;

typedef struct ANI2 {               /* 0x730 bytes: the Buggy's node table, car data + 0xadd4 (the main model;
                                     * + 0xb504 / 0xbc34 / 0xc364 the LOD models) */
    float attach[6][3];             /* +0x000 the WHEEL_* nodes in the car frame (4 used) */
    R3DOBJ *wheel[6];               /* +0x048 (0x573510) */
    float wheelRest[6][16];         /* +0x060 */
    ANI2PART arm[4][3];             /* +0x1e0 + k * 0xcc: AXLE_<corner>_UP, _DOWN, _WHEEL (0x573520) */
    ANIPAIR spring[4];              /* +0x510 + k * 0x88: Spring<k + 1>_1 / _2 (0x573550; main model and LOD1) */
} ANI2;

typedef struct ANI3 {               /* 0x670 bytes: the Hummer's node table, car data + 0xca94 (the main model;
                                     * + 0xd104 / 0xd774 / 0xdde4 the LOD models) */
    float attach[6][3];             /* +0x000 */
    R3DOBJ *wheel[6];               /* +0x048 front left / right, rear left / right, middle left / right (0x573748) */
    float wheelRest[6][16];         /* +0x060 */
    R3DOBJ *steer[2];               /* +0x1e0 AXLE_FRONT_LEFT_SUPPORT / _RIGHT_SUPPORT (LOD2: the front wheels) */
    float steerRest[2][16];         /* +0x1e8 / +0x228 */
    float restHeight[3];            /* +0x268 the axle nodes' height in the car frame */
    float axleRest[3][16];          /* +0x274 */
    R3DOBJ *axle[3];                /* +0x334 FRONT_AXLE, REAR_AXLE, MIDDLE_AXLE */
    ANIPAIR spring[6];              /* +0x340 + k * 0x88: Spring 1, 3, 4, 6, 2, 5 (0x573774; main model and LOD1) */
} ANI3;

typedef struct CARPOSE {
    int model;                      /* car data + 0x54 */
    int ready;                      /* the nodes were found and the rest matrices saved */
    R3DINST *inst;                  /* the main model's instance */
    R3DINST *lodInst[3];            /* car data + 0xe718: Car<n>LOD1 .. 3 (NULL: none, that LOD is not posed) */
    ANI1 ani1;                      /* car data + 0x5d44 (model 0) */
    ANI1 ani1Lod[3];                /* car data + 0x7168 + lod * 0x1424 */
    ANI2 ani2;                      /* car data + 0xadd4 (model 1) */
    ANI2 ani2Lod[3];                /* car data + 0xb504 + lod * 0x730 */
    ANI3 ani3;                      /* car data + 0xca94 (model 2) */
    ANI3 ani3Lod[3];                /* car data + 0xd104 + lod * 0x670 */
} CARPOSE;

/* 0x503e60 (the create-ani-proc part): the main model and the three LOD instances (lods NULL: the main model only) */
int carPoseCreate(CARPOSE *p, R3DINST *inst, R3DINST *const *lods, int model);
int carPoseInit(CARPOSE *p);                                /* 0x504030 */
void carPoseApply(CARPOSE *p, const CARPHYS *c, int lod);   /* 0x504070 */

#endif
