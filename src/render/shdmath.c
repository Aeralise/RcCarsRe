/* The leaf geometry of the projected shadows (research\graphics\shadows.md section 4): a circle against a polygon in
 * the x / z plane (0x413750 with 0x411660 and 0x413830) and the projection of a source onto a face (0x45a220).
 * Ported from the disassembly: a value the original keeps on the x87 stack is a double here, one it stores to
 * memory a float, and the sums keep the original's order. harness\shdtest.c compares them with the original's
 * functions bit for bit. (0x45a220 belongs to the renderer front end, 0x45a090 .. 0x45a220 of rend.c; it lives here
 * so that the harness can link it.) */
#include <math.h>
#include <string.h>
#include "collmath.h"
#include "shd.h"

void mtxViewFromAxes(const float *pos, const float *x, const float *y, const float *z, float *out);    /* 0x408540 */

static const float s_axisX[3] = {1.0f, 0.0f, 0.0f};         /* 0x55e990 */
static const float s_axisY[3] = {0.0f, 1.0f, 0.0f};         /* 0x55e9a0 */
static const float s_typeScale[5] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};    /* 0x561998, by the source's type */

/* the face of 0x45a220, set up by its first call after 0x45a170's reset */
static int s_faceReady;             /* 0x83d3d4 */
static float s_dir[3];              /* 0x83d3c8 the projection's direction: minus the face normal */
static float s_axX[3];              /* 0x83a050 */
static float s_axZ[3];              /* 0x83d3a0 */
static float s_frame[16];           /* 0x83d360 world -> face frame (y along the direction) */
static CPOLY s_poly;                /* 0x83a060 the face in its frame */

/* @ 0x411660  the x / z bounds of n points: box[0] / [2] the minimum, box[3] / [5] the maximum ([1], [4] are not
 * written) */
void shdPolyBoxXZ(const float *pts, int n, float *box)
{
    int i;
    box[0] = box[3] = pts[0];
    box[2] = box[5] = pts[2];
    for (i = 1; i < n; i++) {
        const float *p = pts + i * 3;
        if (box[3] < p[0])
            box[3] = p[0];
        if (box[5] < p[2])
            box[5] = p[2];
        if (box[0] > p[0])
            box[0] = p[0];
        if (box[2] > p[2])
            box[2] = p[2];
    }
}

/* the tail of an edge test of 0x413830: the point of a -> a + e at t within r of p */
static int edgeNear(const float *a, float ex, float ez, double t, const float *p, float r2)
{
    float tf = (float)t, qz;
    double qx, dx, dz;
    if (!(t > 0.0) || !(tf < 1.0f))
        return 0;
    qx = (double)ex * tf + a[0];
    qz = (float)((double)ez * tf + a[2]);
    dx = qx - p[0];
    dz = (double)qz - p[2];
    return dz * dz + dx * dx < r2;
}

/* @ 0x413830  1 when a corner of the polygon is within r of p (x / z), or the inside of an edge is */
int shdCircleEdgesXZ(const CPOLY *poly, const float *p, float r)
{
    float r2 = (float)((double)r * r), ex, ez;
    double dx, dz, t;
    const float *a, *b;
    int i, last = 0, n = poly->n;
    for (i = 0; i < n; i++) {
        dx = (double)poly->v[i][0] - p[0];
        dz = (double)poly->v[i][2] - p[2];
        if (dz * dz + dx * dx < r2)
            return 1;
    }
    for (i = 0; i < n - 1; i++) {
        a = poly->v[i];
        b = poly->v[i + 1];
        ex = (float)((double)b[0] - a[0]);
        ez = (float)((double)b[2] - a[2]);
        t = ((((double)p[0] - a[0]) * ex) + (((double)p[2] - a[2]) * ez)) / ((double)ez * ez + (double)ex * ex);
        if (edgeNear(a, ex, ez, t, p, r2))
            return 1;
        last = i + 1;
    }
    a = poly->v[last];                  /* the closing edge */
    b = poly->v[0];
    ex = (float)((double)b[0] - a[0]);
    ez = (float)((double)b[2] - a[2]);
    t = ((((double)p[2] - a[2]) * ez) + (((double)p[0] - a[0]) * ex)) / ((double)ez * ez + (double)ex * ex);
    return edgeNear(a, ex, ez, t, p, r2);
}

/* @ 0x413750  a circle (centre p, radius r) against a polygon in the x / z plane: 1 when the centre is inside
 * (0x413d40), or, unless the centre is farther from the middle of the polygon's bounds than their half diagonal
 * + r, when the circle touches a corner or an edge (0x413830) */
int shdCirclePolygonXZ(const CPOLY *poly, const float *p, float r)
{
    float box[6], cz, dxf, dzf;
    double cx, ex, ez;
    if (pointInPolygonXZ(poly, p))
        return 1;
    shdPolyBoxXZ(poly->v[0], poly->n, box);
    cx = ((double)box[3] + box[0]) * 0.5f;
    cz = (float)(((double)box[5] + box[2]) * 0.5f);
    dxf = (float)(cx - p[0]);
    dzf = (float)((double)cz - p[2]);
    ex = cx - box[0];
    ez = (double)cz - box[2];
    if (sqrt(ez * ez + ex * ex) + r < sqrt((double)dzf * dzf + (double)dxf * dxf))
        return 0;
    return shdCircleEdgesXZ(poly, p, r) != 0;
}

/* the next call of 0x45a220 sets the face up again (0x45a170 with its reset argument: 0x83d3d4 = 0) */
void shdProjectNewFace(void)
{
    s_faceReady = 0;
}

/* an axis made perpendicular to the direction (0x40f6f0, 0x40f6c0, 0x40f690) into s_axX; its length, unrounded */
static double axisAcross(const float *axis, float *lenf)
{
    float d, t[3];
    double len;
    d = (float)(((double)axis[2] * s_dir[2] + (double)axis[1] * s_dir[1]) + (double)axis[0] * s_dir[0]);
    t[0] = (float)((double)d * s_dir[0]);
    t[1] = (float)((double)d * s_dir[1]);
    t[2] = (float)((double)d * s_dir[2]);
    s_axX[0] = (float)((double)axis[0] - t[0]);
    s_axX[1] = (float)((double)axis[1] - t[1]);
    s_axX[2] = (float)((double)axis[2] - t[2]);
    len = sqrt(((double)s_axX[2] * s_axX[2] + (double)s_axX[1] * s_axX[1]) + (double)s_axX[0] * s_axX[0]);
    *lenf = (float)len;
    return len;
}

/* @ 0x45a220  a source projected onto a face along minus the face's normal. poly: the face's corners (world),
 * normal: its normal; out: the corners' texture coordinates and, for the types 1 .. 3, the intensity. noTest: the
 * two rejections by distance are skipped (0x45a170 always passes 0).
 *  - rejected when the source is farther than its radius from the face's plane (by the first corner);
 *  - the face's frame, once per face: x = the world's X made perpendicular to the direction (the world's Y when
 *    that is shorter than 1e-6), z = x cross direction, origin the first corner (0x408540); the corners in it;
 *  - h = the source's height in the frame; rejected when r^2 - h^2 < 1e-6 or the circle of that radius misses
 *    the polygon (0x413750);
 *  - uv = 0.5 + (corner - source) * 0.453125 / sqrt((r / k)^2 - h^2), k = 0x561998[type] (1.0 for every type);
 *  - intensity (types 1 .. 3) = pow(1 / 255, (h / (r / k))^2). */
int shdProject(const CPOLY *poly, const float *normal, SHDHIT *out, const SHDSOURCE *src, int noTest)
{
    float r = src->radius, t[3], lp[3], lenf, h2, s, ox, oz, q;
    double len, h2d, k, qd, inv;
    int i;
    if (!s_faceReady) {
        s_dir[0] = (float)((double)normal[0] * -1.0f);
        s_dir[1] = (float)((double)normal[1] * -1.0f);
        s_dir[2] = (float)((double)normal[2] * -1.0f);
    }
    if (!noTest) {
        t[0] = (float)((double)src->posCopy[0] - poly->v[0][0]);
        t[1] = (float)((double)src->posCopy[1] - poly->v[0][1]);
        t[2] = (float)((double)src->posCopy[2] - poly->v[0][2]);
        if (fabs(((double)s_dir[2] * t[2] + (double)s_dir[1] * t[1]) + (double)s_dir[0] * t[0]) > r)
            return 0;
    }
    if (!s_faceReady) {
        len = axisAcross(s_axisX, &lenf);
        if (len < 1e-06f) {
            len = axisAcross(s_axisY, &lenf);
            if (len < 1e-06f)
                return 0;
        }
        if (!(fabs((double)lenf - 1.0f) < 1e-06f)) {
            inv = 1.0f / (double)lenf;
            s_axX[0] = (float)(inv * s_axX[0]);
            s_axX[1] = (float)(inv * s_axX[1]);
            s_axX[2] = (float)(inv * s_axX[2]);
        }
        s_axZ[0] = (float)((double)s_axX[1] * s_dir[2] - (double)s_axX[2] * s_dir[1]);
        s_axZ[1] = (float)((double)s_axX[2] * s_dir[0] - (double)s_dir[2] * s_axX[0]);
        s_axZ[2] = (float)((double)s_dir[1] * s_axX[0] - (double)s_axX[1] * s_dir[0]);
        mtxViewFromAxes(poly->v[0], s_axX, s_dir, s_axZ, s_frame);
        for (i = 0; i < poly->n; i++)
            vecXform(poly->v[i], s_poly.v[i], s_frame);
        s_poly.n = poly->n;
        s_faceReady = 1;
    }
    vecXform(src->posCopy, lp, s_frame);    /* (inlined in the original: every partial sum stored) */
    h2d = (double)r * r - (double)lp[1] * lp[1];
    h2 = (float)h2d;
    if (h2d < 1e-06f)
        return 0;
    if (!noTest && !shdCirclePolygonXZ(&s_poly, lp, (float)sqrt((double)h2)))
        return 0;
    k = s_typeScale[src->type];
    qd = ((double)r / k) * ((double)r / k) - (double)lp[1] * lp[1];
    if (qd < 1e-06f)
        return 0;
    s = (float)(0.453125f / sqrt(qd));
    ox = (float)(0.5f - (double)lp[0] * s);
    oz = (float)(0.5f - (double)lp[2] * s);
    for (i = 0; i < poly->n; i++) {
        out->uv[i][0] = (float)((double)s_poly.v[i][0] * s + ox);
        out->uv[i][1] = (float)((double)s_poly.v[i][2] * s + oz);
    }
    if (src->type == 1 || src->type == 2 || src->type == 3) {
        if (fabs((double)r) < 1e-06f)
            return 0;
        q = (float)((double)lp[1] / ((double)r / k));
        out->intensity = (float)pow(1.0 / 255.0, (double)q * q);    /* 0x554530 = 0.00392156862745098, 0x547a70 */
    }
    return 1;
}
