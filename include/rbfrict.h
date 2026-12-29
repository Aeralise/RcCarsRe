/* The contact response with friction of the dynamic objects (src\phys\rbfrict.c, 0x475c80 and its family). Leaf
 * math: compared in the harness. */
#ifndef RBFRICT_H
#define RBFRICT_H

#include <stddef.h>
#include "carcoll.h"

typedef struct FRICT {              /* 0x11c bytes: the work record of 0x475c80 (its stack, + 0x3c) */
    int stop;                       /* +0x000 the integration ended early: 0x4768d0 closes the collision */
    int compress;                   /* +0x004 1 from the start until the normal speed reached 0 */
    int restore;                    /* +0x008 1 in the part after it */
    int release;                    /* +0x00c 1 in the restitution */
    float work;                     /* +0x010 the work of the normal impulse in the compression (negative) */
    float given;                    /* +0x014 the work given back in the restitution */
    float u[3];                     /* +0x018 the point's velocity in the contact's frame (z: along the normal) */
    float frict;                    /* +0x024 coeffFrict */
    float hook;                     /* +0x028 coeffHookNorm */
    float k[9];                     /* +0x02c K's 3 x 3 part */
    float r[3];                     /* +0x050 the point from the centre of mass, in the contact's frame */
    float K[16];                    /* +0x05c 1 / m - [r] W [r] */
    float Kinv[16];                 /* +0x09c its inverse (0x40b1f0) */
    float iw[16];                   /* +0x0dc W: the world inverse inertia in the contact's frame */
} FRICT;

#ifdef _M_IX86
typedef char frict_layout_check[offsetof(FRICT, u) == 0x18 && offsetof(FRICT, k) == 0x2c &&
                                offsetof(FRICT, K) == 0x5c && offsetof(FRICT, iw) == 0xdc &&
                                sizeof(FRICT) == 0x11c ? 1 : -1];
#endif

void contactFrame(const CARCONTACT *ct, float *m, float *inv);          /* 0x4763c0 */
void frictInit(const CARCONTACT *ct, FRICT *s);                         /* 0x476420 */
int frictSticks(const FRICT *s);                                        /* 0x475c30 */
double frictSlideAngle(const FRICT *s, float *sn, float *cs);           /* 0x475a40 */
int frictStart(FRICT *s, float minv, float dt);                         /* 0x4758b0 */
int frictDir(const float *v, float frict, float ang, float *out);       /* 0x476840 */
void frictStop(FRICT *s);                                               /* 0x4768d0 (0x476900 / 0x476970) */
/* 0x475c80 */
void contactRespond(const CARCONTACT *ct, float minv, float frict, float hook, float dt);

#endif
