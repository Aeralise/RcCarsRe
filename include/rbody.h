/* Rigid bodies (0x474700 - 0x475900, src\phys\rbody.c): the car's body at car data + 0x57f4 and the dynamic objects'.
 * Only floats, so the layout is the original's on every target. */
#ifndef RBODY_H
#define RBODY_H

typedef struct RBODY {              /* 0x134 bytes */
    float mass;                     /* +0x000 */
    float invMass;                  /* +0x004 */
    float unk008[2];
    float inertia[16];              /* +0x010 the body frame's inertia tensor (3 x 3 in a 4 x 4) */
    float invInertia[16];           /* +0x050 its inverse */
    float pos[3];                   /* +0x090 the centre of mass */
    float quat[4];                  /* +0x09c the orientation (w, x, y, z) */
    float invInertiaW[16];          /* +0x0ac the inverse inertia in the world frame (0x474e00) */
    float vel[3];                   /* +0x0ec */
    float omega[3];                 /* +0x0f8 */
    float P[3];                     /* +0x104 the linear momentum */
    float L[3];                     /* +0x110 the angular momentum */
    float force[3];                 /* +0x11c */
    float torque[3];                /* +0x128 */
} RBODY;

#ifdef _M_IX86
typedef char rbody_size_check[sizeof(RBODY) == 0x134 ? 1 : -1];
#endif

void rbVelFromMatrices(const float *a, const float *b, float dt, float *vel, float *omega);   /* 0x474700 */
void mat3MulVec(const float *m, const float *v, float *out);                       /* 0x474910 */
void mat3Mul(const float *a, const float *b, float *out);                          /* 0x474960 */
void rbInertiaWorld(const RBODY *rb, float *out);                                  /* 0x474d30 */
void rbUpdateInvInertia(RBODY *rb);                                                /* 0x474e00 */
void rbPointVelocity(const RBODY *rb, const float *p, float *out);                 /* 0x474ed0 */
void rbSetFromMatrix(RBODY *rb, const float *m, const float *offset);              /* 0x474f70 */
void rbGetMatrix(const RBODY *rb, float *m, const float *offset);                  /* 0x475030 */
void rbSumForces(RBODY *rb, const float *points, int n, const float *forces);      /* 0x475100 */
double sphereVolume(float r);                                                      /* 0x475200 */
void sphereMass(float r, float density, float *mass, float *inertia);              /* 0x475220 */
double boxVolume(const float *box);                                                /* 0x475290 */
void boxMass(const float *box, float density, float *mass, float *inertia);        /* 0x4752b0 */
double cylinderVolume(float r, float h);                                           /* 0x475340 */
void cylinderMass(float r, float h, float density, float *mass, float *inertia);   /* 0x475360 */
double coneVolume(float r, float h);                                               /* 0x4753f0 */
void coneMass(float r, float h, float density, float *mass, float *inertia);       /* 0x475410 */
void rbIntegrateMomentum(RBODY *rb, float dt);                                     /* 0x4757a0 */
void rbAddImpulse(RBODY *rb, const float *dP, const float *dL);                    /* 0x475840 */

/* math helpers of the same family */
void quatFromMatrix(const float *m, float *q);                                     /* 0x407f10 */
double mtxMinor3(const float *m, int r0, int r1, int r2, int c0, int c1, int c2);  /* 0x40b3f0 */
double mtxDet(const float *m);                                                     /* 0x40b3d0 */
int mtxInverse(const float *m, float *out);                                        /* 0x40b1f0 */

#endif
