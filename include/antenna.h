/* The cars' antenna (src\game\antenna.c, src\game\antmath.c): the block at car data + 0x5d28 (0x1734 bytes), its
 * settings (0x5003a0), creation (0x4ff440), per-frame pre-step (0x4fe760), chain step (0x4feb40), tip force
 * (0x4ff3d0), drawing (0x4ff160) and joint pose (0x4ff230). Offsets are the 32-bit original's. */
#ifndef ANTENNA_H
#define ANTENNA_H

#include "masspts.h"
#include "r3dobj.h"
#include "r3dscene.h"

#define ANT_POINTS 10               /* the block's room for point records and states */
#define ANT_H2F 200

typedef struct ANTH2F {             /* 0xc bytes: a row of the height -> angle table (block + 0xdd4) */
    float angle;                    /* +0x00 the tip force's angle, radians */
    float height;                   /* +0x04 the antenna's height above its base at that angle */
    float angle2;                   /* +0x08 the angle again (the file's second float) */
} ANTH2F;

typedef struct ANTENNA {
    char section[0x20];             /* +0x000 "Antenna_Car<n>" */
    int nPoints;                    /* +0x020 */
    MPSOLVER *solver;               /* +0x024 (0x44c9e0) */
    MPOINT pts[ANT_POINTS];         /* +0x028 */
    MSTATE a[ANT_POINTS];           /* +0x460 the previous step's state */
    MSTATE b[ANT_POINTS];           /* +0x8c0 the current state */
    float base[3];                  /* +0xd20 the antenna's foot in the car frame */
    float lastPos[3];               /* +0xd2c the car's last position (x / 2, y, z / 2) */
    float lastM[16];                /* +0xd38 the car's last matrix with that translation */
    unsigned char padd78[0x40];
    float segment;                  /* +0xdb8 chainLength / (nPoints - 1) */
    R3DINST *inst;                  /* +0xdbc the Car<n>Antenna instance (flag 2: drawn only by antDraw) */
    R3DOBJ **joint;                 /* +0xdc0 jnt3_1 .. jnt3_3 */
    float (*jointRest)[16];         /* +0xdc4 their rest local matrices */
    float clearance;                /* +0xdc8 the room above the antenna (pre-step) */
    float bank;                     /* +0xdcc the time not stepped yet (a player's car, steps under 0.0001 s) */
    int nH2F;                       /* +0xdd0 */
    ANTH2F h2f[ANT_H2F];            /* +0xdd4 */
} ANTENNA;

extern int g_antLod;                /* 0x572c08: antennas live on cars whose LOD is below this (RenderQual) */

/* car: the car's instance; lods: its LOD instances (car data + 0xe718, NULL: none); mode: car data + 0x50; player:
 * the car of view 0 / 1 (0x4870c0) */
ANTENNA *antInit(R3DINST *car, R3DINST *const *lods, int model, int mode, int player);    /* 0x4ff440 */
void antFree(ANTENNA *a);                                           /* 0x4fff20 */
int antReadSliders(ANTENNA *a);                                     /* 0x5003a0 */
/* light: the car's light value (car data + 0xe824, 0 .. 1) */
int antPreStep(ANTENNA *a, R3DINST *car, int lod, int player, float speedKmh, float light);  /* 0x4fe760 */
int antStep(ANTENNA *a, R3DINST *car, int lod, int player, float dt);   /* 0x4feb40 */
int antDraw(ANTENNA *a);                                            /* 0x4ff160 */

/* antmath.c */
void antTipForce(float angle, const float *axis, int i, int n, float *out);    /* 0x4ff3d0 */
float antH2FAngle(const ANTH2F *t, int n, float h);                 /* the table lookup of 0x4fe760 */
float antSlider(int v, float top);                                  /* the slider conversion of 0x5003a0 */

#endif
