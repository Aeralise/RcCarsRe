/* The class-pair sphere collisions between game objects (0x533220 - 0x533a80, src\game\collreg.c): per class a
 * getter of the object's collision spheres, per pair of classes a pre-filter and a response; once a frame the
 * objects near a view's camera are paired and the first overlapping sphere pair of each pair calls the response.
 * The original registers them in 0x534e70 (GSYS message 0x6d): classes '$CAR' (0x4efb50), 'STON' Stone (0x50ddc0),
 * 'PEOP' People (0x511fa0), 'CRAB' (0x5139b0), 'SPDR' Spider (0x514e20), 'RDCR' RoadCar (0x5165f0), 'DOG$' Dog
 * (0x518990), 'GUAM' Guard (0x51a4c0); pairs car-car (0x533ab0 / 0x533b00), car-STON (0x50ce70 / 0x534050),
 * STON-STON (0x5343b0), car-PEOP (0x533ae0 / 0x5344b0), car-GUAM (0x534660), car-CRAB (0x5347e0), car-SPDR
 * (0x5348e0), car-RDCR (0x5349f0), STON-RDCR (0x534a40), car-DOG$ (0x534b40). (The FourCCs are dwords with the
 * first letter highest: in memory their bytes read reversed, "NOTS", "MAUG", "$GOD" ...) */
#ifndef COLLREG_H
#define COLLREG_H

#include <stdint.h>

#define COLLREG_SPHERES 20          /* the getters fill 0x140 bytes: 20 spheres {x, y, z, r} */

/* what the collisions read of a game object. Interim: the original takes the object itself (class + 0xec, data
 * + 0xe8, matrix + 0xf8); the rebuild's objects have no common layout yet, so each owner fills one of these. */
typedef struct COLLOBJ {
    uint32_t cls;                   /* +0xec the class id ('$CAR' = 0x24434152) */
    void *data;                     /* +0xe8 the class's own data */
    const float *matrix;            /* +0xf8 the object's matrix */
} COLLOBJ;

typedef void (*COLLSPHERES)(COLLOBJ *obj, int *n, float (*spheres)[4]);
typedef int (*COLLPRE)(COLLOBJ *a, COLLOBJ *b);
typedef int (*COLLHITFN)(COLLOBJ *a, COLLOBJ *b, int ia, int ib, const float *sa, const float *sb,
                         const float *point, const float *normal);

int collRegReset(void);                                             /* 0x533280 */
int collRegClass(uint32_t cls, COLLSPHERES spheres);                /* 0x5332a0 (at most 10) */
int collRegPair(uint32_t clsA, uint32_t clsB, COLLPRE pre, COLLHITFN hit);  /* 0x5332e0 (at most 20) */
int collRegAddObject(COLLOBJ *obj);         /* interim for 0x533220's walk over the scene's instances (at most 100) */
void collRegClearObjects(void);
int collRegFrame(float dt);                                         /* 0x5335a0 */

/* the hooks of the frame function that belong to the cars (src\game\racers.c) */
COLLOBJ *collActiveCar(int player);                                 /* 0x4870c0 */
void collCrashMeasure(COLLOBJ *a, COLLOBJ *b);                      /* 0x533620 (after a response) */
extern int g_collWide;              /* 0x149a710 & 0x200: the sphere test with the radii's sum x 1.1 */

#endif
