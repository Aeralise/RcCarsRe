/* Contacts between rigid bodies (src\phys\carcoll.c): the 0x98-byte contact record's relative velocity, impulse and
 * the impulse rounds (0x4f05d0 .. 0x4f09b0, 0x4754a0, 0x4756c0), the sphere pair test of the class-pair collisions
 * (0x5338b0) and the centre-to-centre contact of two cars (0x534d50). Leaf math: compared in the harness. */
#ifndef CARCOLL_H
#define CARCOLL_H

#include "carphys.h"

/* 0x5338b0: spheres {x, y, z, r}; wide = the game flag 0x149a710 & 0x200 (the radii's sum x 1.1); 1 when they touch:
 * point = the middle of the centres, normal = normalised (a - b) (coincident centres: point a, normal up) */
int sphereTouch(const float *a, const float *b, int wide, float *point, float *normal);
/* 0x534d50: the contact of two bodies from two points (the cars' centres of mass): normal +0x70 = normalised (a - b),
 * point +0x58 = hit +0x64 = their middle (coincident: normal (1, 0, 0), both points a) */
void contactFromCentres(const float *a, const float *b, CARCONTACT *ct);
double contactRelVel(const CARCONTACT *ct);                         /* 0x4f05d0 */
double contactRelVelCentres(const CARCONTACT *ct);                  /* 0x4f0650 */
void contactImpulse(const CARCONTACT *ct, float dv, float *J);      /* 0x4754a0 */
void contactApply(const CARCONTACT *ct, const float *J);            /* 0x4756c0 */
void contactPush(const CARCONTACT *ct, float dv, float *out);       /* 0x4f09b0 */
int contactSolve(int n, const CARCONTACT *ct, int mode, float *out);    /* 0x4f08c0 (0x4f08a0: out = NULL) */

#endif
