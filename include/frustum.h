/* View frustum and frustum culling of boxes (0x40dc90 - 0x40ed10). */
#ifndef FRUSTUM_H
#define FRUSTUM_H

#include <stddef.h>
#include "r3d_camera.h"
#include "geom.h"

typedef struct FRUSTUM {
    float radius;             /* 0x000 distance from the eye to a window corner on the near plane */
    float planeOfs[5];        /* 0x004 plane offsets: 0 for the 4 sides, dot(dir[0], plane[4]) * radius */
    float dir[4][3];          /* 0x018 unit rays through the 4 window corners */
    float plane[5][3];        /* 0x048 side normals dir[i] x dir[i+1] (not unit); [4] = view direction */
    float pos[3];             /* 0x084 eye position */
    float edgeAxis[5][4][3];  /* 0x090 plane[k] x dir[j] */
    float posCross[5][3];     /* 0x180 plane[k] x pos */
    float posDot[5];          /* 0x1bc plane[k] . pos */
    float tail[4];            /* 0x1d0 0, -1, 0, -1 */
} FRUSTUM;

typedef char frustum_layout_check[(offsetof(FRUSTUM, dir) == 0x18 && offsetof(FRUSTUM, plane) == 0x48 &&
                                   offsetof(FRUSTUM, pos) == 0x84 && offsetof(FRUSTUM, posDot) == 0x1bc &&
                                   sizeof(FRUSTUM) == 0x1e0) ? 1 : -1];

/* vertical prism: a 2D polygon (x, z) between heights y0 and y1 */
typedef struct PRISM {
    POLY2 base;               /* 0x00 */
    float y0, y1;             /* 0xa4 */
} PRISM;

typedef char prism_layout_check[offsetof(PRISM, y0) == 0xa4 ? 1 : -1];

void frustumFromCamera(const R3D_CAMERA *cam, FRUSTUM *f);
int frustumAxisAABB(const float *n, const float *center, const float *ext, const float *pos, const float *dir,
                    float len);
int frustumAxisOBB(const float *n, const float *center, const float *axes, const float *pos, const float *dir,
                   float len);
int frustumPlaneAABB(const FRUSTUM *f, int i, const float *center, const float *ext);
int frustumPlaneOBB(const FRUSTUM *f, int i, const float *center, const float *axes);
int frustumVsAABB(void *unused, const FRUSTUM *f, const float *box);
int frustumVsOBB(void *unused, const FRUSTUM *f, const float *obb);
int frustumVsPrism(void *unused, const FRUSTUM *f, const PRISM *p);
void prismCorners(const PRISM *p, float *out);

#endif
