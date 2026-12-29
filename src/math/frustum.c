/* View frustum and frustum culling of boxes (0x40dc90 - 0x40ed10).
 * The box tests return 1 when the box is outside, -1 when it is inside and 0 when it intersects; they first
 * test the 5 frustum planes, then separating axes (box axes and box axis x frustum plane normal). */
#include <math.h>
#include "rc_base.h"
#include "frustum.h"

void mtxGetPos(const float *m, float *out);
int vecNormalize(float *v);

/* (v . n) with the original summation order */
#define DOTN(v, n) (((double)(v)[2] * (n)[2] + (double)(v)[1] * (n)[1]) + (double)(n)[0] * (v)[0])

static void cross3(const float *a, const float *b, float *o)
{
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

/* @ 0x40dc90 */
void frustumFromCamera(const R3D_CAMERA *cam, FRUSTUM *f)
{
    double hw = (double)cam->winW * 0.5f, hh = (double)cam->winH * 0.5f;
    float l[3];
    int k, i;
    f->radius = (float)sqrt(((double)cam->nearZ * cam->nearZ + hh * hh) + hw * hw);
    mtxGetPos(cam->world, f->pos);
    for (k = 0; k < 4; k++) {
        l[0] = cam->corners[k][0];
        l[1] = cam->corners[k][1];
        l[2] = cam->nearZ;
        for (i = 0; i < 3; i++) {
            f->dir[k][i] = cam->world[i] * l[0];
            f->dir[k][i] = l[1] * cam->world[4 + i] + f->dir[k][i];
            f->dir[k][i] = l[2] * cam->world[8 + i] + f->dir[k][i];
        }
        vecNormalize(f->dir[k]);
    }
    for (k = 0; k < 4; k++)
        cross3(f->dir[k], f->dir[(k + 1) & 3], f->plane[k]);
    /* view direction = (0, 0, -1) through the rotation rows (the x term is left out) */
    l[1] = 0.0f;
    l[2] = -1.0f;
    for (i = 0; i < 3; i++) {
        f->plane[4][i] = 0.0f;
        f->plane[4][i] = cam->world[4 + i] * l[1] + f->plane[4][i];
        f->plane[4][i] = cam->world[8 + i] * l[2] + f->plane[4][i];
    }
    f->planeOfs[0] = 0.0f;
    f->planeOfs[1] = 0.0f;
    f->planeOfs[2] = 0.0f;
    f->planeOfs[3] = 0.0f;
    f->planeOfs[4] = (float)(DOTN(f->dir[0], f->plane[4]) * f->radius);
    for (k = 0; k < 5; k++) {
        const float *v = f->plane[k];
        for (i = 0; i < 4; i++)
            cross3(v, f->dir[i], f->edgeAxis[k][i]);
        cross3(v, f->pos, f->posCross[k]);
        f->posDot[k] = (float)DOTN(f->pos, v);
    }
    f->tail[0] = 0.0f;
    f->tail[1] = -1.0f;
    f->tail[2] = 0.0f;
    f->tail[3] = -1.0f;
}

/* Shared part of the axis tests: project the frustum (apex pos, rays dir[4] of length len) and the box
 * (center, projected radius r) on n. -1 also when the rays point to both sides of n. */
static int axisClassify(const float *n, const float *center, double r, const float *pos, const float *dir, float len)
{
    float s[4], m;
    double sd, c, t, q;
    int positive, i;
    sd = DOTN(dir, n);
    s[0] = (float)sd;
    positive = sd > 1e-06f;
    for (i = 1; i < 4; i++) {
        sd = DOTN(dir + 3 * i, n);
        s[i] = (float)sd;
        if ((sd > 1e-06f) != positive)
            return -1;
    }
    c = DOTN(pos, n);
    if (positive) {
        m = s[2] < s[3] ? s[2] : s[3];
        m = s[1] < m ? s[1] : m;
        m = s[0] < m ? s[0] : m;
        t = c + (double)m * len;
        q = DOTN(center, n);
        if (t > r + q)
            return 1;
        if (q - r > t)
            return -1;
    } else {
        m = s[2] > s[3] ? s[2] : s[3];
        m = s[1] > m ? s[1] : m;
        m = s[0] > m ? s[0] : m;
        t = c + (double)m * len;
        q = DOTN(center, n);
        if (q - r > t)
            return 1;
        if (t > r + q)
            return -1;
    }
    return 0;
}

/* @ 0x40dff0  axis test against an axis-aligned box (ext = 3x3 matrix, only the diagonal is used) */
int frustumAxisAABB(const float *n, const float *center, const float *ext, const float *pos, const float *dir,
                    float len)
{
    double r;
    if (((double)n[2] * n[2] + (double)n[1] * n[1]) + (double)n[0] * n[0] < 1e-12f)
        return -1;
    r = (fabs((double)ext[8] * n[2]) + fabs((double)ext[4] * n[1])) + fabs((double)n[0] * ext[0]);
    return axisClassify(n, center, r, pos, dir, len);
}

/* @ 0x40e370  axis test against an oriented box (axes = 3 rows of half edges) */
int frustumAxisOBB(const float *n, const float *center, const float *axes, const float *pos, const float *dir,
                   float len)
{
    double r;
    if (fabs(sqrt(((double)n[2] * n[2] + (double)n[1] * n[1]) + (double)n[0] * n[0])) < 1e-06f)
        return -1;
    r = (fabs(DOTN(axes + 6, n)) + fabs(DOTN(axes + 3, n))) + fabs(DOTN(axes, n));
    return axisClassify(n, center, r, pos, dir, len);
}

/* (n . v) as the plane tests sum it */
#define NDOT(n, v) (((double)(n)[2] * (v)[2] + (double)(n)[1] * (v)[1]) + (double)(n)[0] * (v)[0])

/* @ 0x40e750  box against frustum plane i (0-3 sides, 4 near) */
int frustumPlaneAABB(const FRUSTUM *f, int i, const float *center, const float *ext)
{
    float n[3];
    double d, q, r;
    n[0] = f->plane[i][0];
    n[1] = f->plane[i][1];
    n[2] = f->plane[i][2];
    d = NDOT(n, f->pos) + f->planeOfs[i];
    q = NDOT(n, center);
    r = (fabs((double)n[2] * ext[8]) + fabs((double)n[1] * ext[4])) + fabs((double)n[0] * ext[0]);
    if (q - r > d)
        return 1;
    if (d > r + q)
        return -1;
    return 0;
}

/* @ 0x40e820 */
int frustumPlaneOBB(const FRUSTUM *f, int i, const float *center, const float *axes)
{
    float n[3];
    double d, q, r;
    n[0] = f->plane[i][0];
    n[1] = f->plane[i][1];
    n[2] = f->plane[i][2];
    d = NDOT(n, f->pos) + f->planeOfs[i];
    q = NDOT(n, center);
    r = (fabs(NDOT(n, axes + 3)) + fabs(NDOT(n, axes + 6))) + fabs(NDOT(n, axes));
    if (q - r > d)
        return 1;
    if (d > r + q)
        return -1;
    return 0;
}

static float s_aabbExt[9];  /* 0x70c970: half extents on the diagonal, the rest stays 0 */

/* @ 0x40e930  box = min xyz, max xyz */
int frustumVsAABB(void *unused, const FRUSTUM *f, const float *box)
{
    float c[3], axis[3];
    int i, j, r, out = 0;
    (void)unused;
    s_aabbExt[0] = (float)(((double)box[3] - box[0]) * 0.5f);
    s_aabbExt[4] = (float)(((double)box[4] - box[1]) * 0.5f);
    s_aabbExt[8] = (float)(((double)box[5] - box[2]) * 0.5f);
    c[0] = (float)(((double)box[3] + box[0]) * 0.5f);
    c[1] = (float)(((double)box[4] + box[1]) * 0.5f);
    c[2] = (float)(((double)box[5] + box[2]) * 0.5f);
    for (i = 0; i < 5; i++) {
        r = frustumPlaneAABB(f, i, c, s_aabbExt);
        if (r == 1)
            return 1;
        if (r == -1)
            out++;
    }
    if (out == 5)
        return -1;
    for (i = 0; i < 3; i++) {
        r = frustumAxisAABB(&s_aabbExt[3 * i], c, s_aabbExt, f->pos, f->dir[0], f->radius);
        if (r == 1)
            return 1;
        if (r == -1)
            out++;
    }
    for (j = 0; j < 3; j++)
        for (i = 0; i < 5; i++) {
            cross3(&s_aabbExt[3 * j], f->plane[i], axis);
            r = frustumAxisAABB(axis, c, s_aabbExt, f->pos, f->dir[0], f->radius);
            if (r == 1)
                return 1;
            if (r == -1)
                out++;
        }
    return out == 23 ? -1 : 0;
}

/* frustum against an oriented box given by center c and half-edge rows h (0x40eaf0 / 0x40ed10) */
static int frustumVsBox(const FRUSTUM *f, const float *c, const float *h)
{
    float axis[3];
    int i, j, r, out = 0;
    for (i = 0; i < 5; i++) {
        r = frustumPlaneOBB(f, i, c, h);
        if (r == 1)
            return 1;
        if (r == -1)
            out++;
    }
    if (out == 5)
        return -1;
    for (i = 0; i < 3; i++) {
        r = frustumAxisOBB(&h[3 * i], c, h, f->pos, f->dir[0], f->radius);
        if (r == 1)
            return 1;
        if (r == -1)
            out++;
    }
    for (j = 0; j < 3; j++)
        for (i = 0; i < 5; i++) {
            cross3(&h[3 * j], f->plane[i], axis);
            r = frustumAxisOBB(axis, c, h, f->pos, f->dir[0], f->radius);
            if (r == 1)
                return 1;
            if (r == -1)
                out++;
        }
    return out == 23 ? -1 : 0;
}

/* @ 0x40eaf0  obb = origin + 3 edge vectors (like boxCorners) */
int frustumVsOBB(void *unused, const FRUSTUM *f, const float *obb)
{
    float c[3], h[9];
    int k;
    (void)unused;
    for (k = 0; k < 9; k++)
        h[k] = obb[3 + k] * 0.5f;
    for (k = 0; k < 3; k++)
        c[k] = (float)((((double)obb[9 + k] + obb[6 + k]) + obb[3 + k]) * 0.5f + obb[k]);
    return frustumVsBox(f, c, h);
}

/* @ 0x40ed10  prism treated as the box spanned by its first corners */
int frustumVsPrism(void *unused, const FRUSTUM *f, const PRISM *p)
{
    float pt[8][3], h[9], c[3];
    int k;
    (void)unused;
    prismCorners(p, &pt[0][0]);
    for (k = 0; k < 3; k++) {
        h[k] = pt[1][k] - pt[0][k];
        h[3 + k] = pt[2][k] - pt[1][k];
        h[6 + k] = pt[4][k] - pt[0][k];
    }
    for (k = 0; k < 9; k++)
        h[k] = h[k] * 0.5f;
    for (k = 0; k < 3; k++)
        c[k] = (float)(((double)pt[6][k] + pt[0][k]) * 0.5f);
    return frustumVsBox(f, c, h);
}
