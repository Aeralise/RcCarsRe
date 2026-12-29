/* The leaf geometry of the level queries (src\math\collmath.c): the sphere against a polygon with its precomputed
 * frame (0x409760), the point-in-polygon tests (0x413d40, 0x414210), the ray against a sphere / a box (0x408f50,
 * 0x4112e0), the segment clipped to a box (0x4116e0) and the voxels a segment passes (0x4564b0). Pure float code,
 * compared bit for bit with the original in harness\colltest.c. */
#ifndef COLLMATH_H
#define COLLMATH_H

typedef struct CPOLY {              /* 0xf4 bytes: the polygon record of the face tests */
    int n;                          /* +0x00 */
    float v[20][3];                 /* +0x04 */
} CPOLY;

typedef struct GRIDDIM {            /* the voxel grid's dimensions: COLLGRID + 4 (0x4564b0's first argument) */
    int n[3];                       /* +0x00 voxels along x, y, z */
    float min[3], max[3];           /* +0x0c / +0x18 */
    float cell[3];                  /* +0x24 */
} GRIDDIM;

void vecXform(const float *p, float *out, const float *m);                              /* 0x40a920 */
double triAreaXZ(const float *a, const float *b, const float *p);                       /* 0x413e10 */
double triAreaYZ(const float *a, const float *b, const float *p);                       /* 0x413e50 */
double triAreaXY(const float *a, const float *b, const float *p);                       /* 0x413ea0 */
double pointSegmentXZ(const float *p, const float *a, const float *b, float *out);      /* 0x409dd0 */
double pointSegmentYZ(const float *p, const float *a, const float *b, float *out);      /* 0x409f00 */
double pointSegmentXY(const float *p, const float *a, const float *b, float *out);      /* 0x40a040 */
int pointInPolygonXZ(const CPOLY *poly, const float *p);                                /* 0x413d40 */
int pointInPolygon3(const CPOLY *poly, const float *p, const float *normal, float eps); /* 0x414210 */
int spherePolygonFrame(const float *c, const CPOLY *poly, const float *normal, int back, float *point, float *dist,
                       float radius, const float *frame);                               /* 0x409760 */
int raySphere(const float *o, const float *dir, const float *centre, float radius, float *point, float *dist);
                                                                                        /* 0x408f50 */
int boxHasPoint(const float *p, const float *box);                                      /* 0x410a80 */
int rayPlane(const float *o, const float *dir, const float *v0, const float *normal, float *point, float *t);
                                                                                        /* 0x413680 */
int rayBox(const float *o, const float *dir, const float *box, float len, float *point, float *dist, int *face);
                                                                                        /* 0x4112e0 */
int segClipBox(const float *a, const float *b, const float *box, float *outA, float *outB);     /* 0x4116e0 */
void gridSegmentVoxels(const GRIDDIM *g, const float *a, const float *b, int *out, int *count, int limit);
                                                                                        /* 0x4564b0 */
/* the instances' bounding volumes (the shots' instance pass, src\phys\collinst.c) */
int volOutside(const float *o, float len, const float *centre, float radius);           /* 0x44a8c0 */
void volBoxSphere(const float *box, float *centre, float *radius);                      /* 0x449500 (type 1) */
void boxLessPoint(const float *p, const float *box, float *out);                        /* 0x413180 */

#endif
