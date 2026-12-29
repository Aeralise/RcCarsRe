/* The engine's mass-point chain library (src\phys\masspts.c, 0x44c9e0 - 0x44e2f0): a chain of points joined by
 * rigid segments with gravity, air drag, a bending spring and damping. The game's only user is the cars' antenna
 * (0x4feb40). Offsets are the 32-bit original's; the records hold no pointers, so the layouts are the same here. */
#ifndef MASSPTS_H
#define MASSPTS_H

#include <stddef.h>

#define MPF_KINEMATIC 1u            /* the point is moved by its owner */
#define MPF_BEND2 0x80u             /* (of point 0) the other bending model 0x44d3a0; not used by the game */

typedef struct MPOINT {             /* 0x6c bytes: a point's constants */
    unsigned flags;                 /* +0x00 MPF_* */
    float stiffness;                /* +0x04 the bending spring towards the rest direction */
    float damping;                  /* +0x08 */
    float unk0c;
    float windFriction;             /* +0x10 */
    float unk14[4];
    float volume;                   /* +0x24 */
    float mass;                     /* +0x28 */
    float rest[16];                 /* +0x2c the rest frame against the previous point's (row 0 = the segment) */
} MPOINT;

typedef struct MSTATE {             /* 0x70 bytes: a point's state */
    float pos[3];                   /* +0x00 */
    float vel[3];                   /* +0x0c */
    float force[3];                 /* +0x18 */
    float acc[3];                   /* +0x24 */
    float m[16];                    /* +0x30 the point's frame (0x44e280) */
} MSTATE;

typedef char mp_check_point[sizeof(MPOINT) == 0x6c && offsetof(MPOINT, rest) == 0x2c ? 1 : -1];
typedef char mp_check_state[sizeof(MSTATE) == 0x70 && offsetof(MSTATE, m) == 0x30 ? 1 : -1];

typedef struct MPSOLVER {           /* 0x1c bytes (0x44dbe0): the work arrays of the segment tension solve */
    int n;                          /* +0x00 */
    float *invMass;                 /* +0x04 n */
    float (*seg)[3];                /* +0x08 n - 1 */
    float *lower;                   /* +0x0c n - 1 */
    float *diag;                    /* +0x10 n - 1 */
    float *upper;                   /* +0x14 n - 1 */
    float *rhs;                     /* +0x18 n - 1: the right side, then the tensions */
} MPSOLVER;

/* 0x713e28: an extra force on point i of n (dynamic points only); returns through out */
typedef int (*MPFORCECB)(int i, int n, MPOINT *pts, float *out);
extern MPFORCECB g_mpForceCB;

MPSOLVER *mpCreate(int n);                                          /* 0x44c9e0 / 0x44dbe0 */
void mpFree(MPSOLVER *s);                                           /* 0x44ca10 */
/* 0x44cc10(solver, n, pts, a, b, x, mode, h, 0, h): one step of h seconds from the previous state a and the current
 * one b into x, which the caller has filled with a copy of b and the new places of the kinematic points */
int mpStep(MPSOLVER *s, int n, MPOINT *pts, MSTATE *a, MSTATE *b, MSTATE *x, int mode, float h, int unused, float h2);
void mpFrames(const float *first, int n, MPOINT *pts, MSTATE *x);  /* 0x44e280 */
void mpFrame(const float *prev, const float *rest, const float *pos, float *out);   /* 0x44e2f0 */
double mpAngle(const float *a, const float *b);                     /* 0x44cbb0 */

#endif
