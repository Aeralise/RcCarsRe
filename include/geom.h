/* Geometry helpers of the math module (0x40cd80 - 0x40dc20, 0x410080 - 0x410150, 0x413c00 - 0x413c60). */
#ifndef GEOM_H
#define GEOM_H

#include <stddef.h>

/* 2D polygon, up to 20 points (0xa4 bytes; copied as a whole by polyReverse) */
typedef struct POLY2 {
    int count;
    float pt[20][2];
} POLY2;

/* 3D polygon: point count, then the points; only the first three are used here, capacity not known yet */
typedef struct POLY3 {
    int count;
    float pt[3][3];
} POLY3;

/* rotation quaternion packed into 6 bytes: x, y, z as packVec(20-bit direction, 12-bit length), w as 16 bits */
typedef struct QUATPACK {
    int xyz;
    unsigned short w;
} QUATPACK;

typedef char geom_check_poly2[offsetof(POLY2, pt) == 4 && sizeof(POLY2) == 0xa4 ? 1 : -1];
typedef char geom_check_qpack[offsetof(QUATPACK, w) == 4 ? 1 : -1];

/* math\mtx.c */
void mtxFromBasis(const float *pos, const float *x, const float *y, const float *z, float *out);
void mtxFromAxes(const float *pos, const float *x, const float *y, const float *z, float *out);
void mtxFromDir(const float *pos, const float *dir, float *out);                 /* 0x408760 */
void mtxViewFromAxes(const float *pos, const float *x, const float *y, const float *z, float *out);

/* math\geom.c */
void boxCorners(const float *box, float *out);
int boxContainsPoint(const float *p, const float *box);
int quantize(float v, int bits, float lo, float hi);
double dequantize(int code, int bits, float lo, float hi);
void vecToAngles(const float *v, float *yaw, float *pitch);
void anglesToVec(float yaw, float pitch, float *out);
int packDir(const float *v, int bits);
void unpackDir(int code, int bits, float *out);
int packVec(const float *v, int bits, float lo, float hi);
void unpackVec(int code, int bits, float lo, float hi, float *out);
void packQuat(const float *q, QUATPACK *out);
void unpackQuat(const QUATPACK *in, float *q);
int polyIsDegenerate(const POLY3 *p, float eps);
void polyNormal(const POLY3 *p, float *n);
void triNormal(const float *a, const float *b, const float *c, float *n);
double triAreaSq(const float *a, const float *b, const float *c);
void polyReverse(POLY2 *p);
void polyFixWinding(POLY2 *p);
int polyIsConvex(const POLY2 *p);

/* math\angle.c */
double vecCosAngle(const float *a, const float *b);
double vecAngle(const float *a, const float *b);
double vecYawAngle(const float *a, const float *b);
double vecPitchAngle(const float *a, const float *b);                  /* 0x410380 */
void mtxGetPos(const float *m, float *out);                             /* 0x40cbb0 row 3 */
void mtxGetAxisY(const float *m, float *out);                           /* 0x40cbd0 row 1 */
void mtxGetAxisZ(const float *m, float *out);                           /* 0x40cbf0 row 2 */
void vecPerpTo(const float *a, const float *b, float *out);              /* 0x4159b0 a x (b x a), normalised */

/* math\poly2d.c */
int side2d(const float *p, const float *a, const float *b, float eps);
int pointInPoly2(const POLY2 *poly, const float *p, float eps);

#endif
