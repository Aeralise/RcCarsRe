/* The light map tint of the dynamic objects (research\graphics\shadows.md section 6): an object standing in a
 * baked shadow is darkened by the brightness of the light map pixel under it. Not a shadow.
 *  - lmtintmath.c (in the bit-exact harness): the triangle coordinates 0x410480, the pixel part of 0x4572c0, the
 *    curve / easing parts of 0x532ef0 and 0x532160;
 *  - lmtint.c: the records' set-up 0x532e60 / 0x532ec0, the objects' update 0x532ef0, the cars' settings 0x532510
 *    and update 0x532160. */
#ifndef LMTINT_H
#define LMTINT_H

#include "csi.h"
#include "spline.h"

struct SPLENTRY;
struct R3DOBJ;
struct R3DINST;
struct COLLHIT;
struct CARPHYS;

typedef struct LMTINT {             /* 0x20 bytes in the 32-bit original (stone data + 0x278, people data + 0x1e0) */
    float target;                   /* +0x00 the value of the last look at the light map, 0 .. 1 */
    float cur;                      /* +0x04 what the object is tinted with; moves to the target */
    float timer;                    /* +0x08 seconds to the next look */
    float speed;                    /* +0x0c per second */
    float threshold;                /* +0x10 smaller differences are left alone */
    float period;                   /* +0x14 seconds between two looks (-1: every frame) */
    struct SPLENTRY *curve;         /* +0x18 `light_feat` (0x488070) */
    int mode;                       /* +0x1c whose contact: 0 the caller's, 1 a sphere of 2 around the object, 2 a
                                     * ray 2 down from 0.1 above it */
} LMTINT;

#ifdef _M_IX86
typedef char lmtint_layout_check[(sizeof(LMTINT) == 0x20) ? 1 : -1];
#endif

/* lmtintmath.c */
void baryCoords(const float *e0, const float *e1, const float *d, float *a, float *b);     /* 0x410480 */
/* the pixel part of 0x4572c0: the face's first three corners v, their light map coordinates uv, the point p ->
 * the pixel's x / y in a picture of w x h */
void lmTexel(const float (*v)[3], const float (*uv)[2], const float *p, unsigned w, unsigned h, int *x, int *y);
/* 0x4572c0 from the picture on: the mean of the pixel's r, g, b */
float lmSample(const float (*v)[3], const float (*uv)[2], const float *p, const csiPICTURE *pic);
void lmTintTarget(LMTINT *t, float lm, const SPLINE *curve);    /* 0x532ef0 (0x532fdf .. 0x533149) */
unsigned lmTintEase(LMTINT *t, float dt);                       /* 0x532ef0 (0x53314b .. 0x5331e1): the grey level */
float carLmCurve(float lm, const SPLINE *curve);                /* 0x532160 (0x532420 .. 0x532441) */
int carLmEase(float *cur, float target, float threshold, float speed, float dt);   /* 0x532160 (0x532468 ..) */

/* rend.c: 0x4572c0 the light map's brightness under a point of a face (0 .. 1); 0 without one */
int rendObjLightmapAt(const struct R3DOBJ *o, int face, const float *p, float *out);
#ifdef RC_NATIVE_RENDER
extern float g_lmRgb[3];    /* (native renderer) the colour of the pixel it last read, when it returned 1 */
#endif

/* lmtint.c */
void lmTintInit(LMTINT *t, int mode);                                               /* 0x532e60 */
void lmTintSet(LMTINT *t, float speed, float threshold, float period, struct SPLENTRY *curve);  /* 0x532ec0 */
void lmTintUpdate(LMTINT *t, struct R3DINST *inst, const struct COLLHIT *contact, float dt);    /* 0x532ef0 */
void carLmLoadSettings(void);                                                       /* 0x532510 */
/* 0x532160: state = car data + 0xe820 (the value is valid), value = car data + 0xe824; player: the car is the
 * active one of player 0 / 1 (0x4870c0) */
void carLmUpdate(struct R3DINST *car, const struct CARPHYS *phys, int player, int *state, float *value, float dt);

#endif
