/* Geometry helpers of the math module (0x40cd80 - 0x40dc20): oriented boxes, value quantisation and
 * direction / vector / quaternion packing, triangle normals and areas, small 2D polygon utilities.
 * Intermediates the original keeps on the x87 stack are double here, stored ones are float. */
#include <math.h>
#include <string.h>
#include "rc_base.h"
#include "geom.h"

void mtxSetRotY(float *m, float deg);
void mtxSetRotZ(float *m, float deg);

static const float g_axisX[3] = {1.0f, 0.0f, 0.0f};   /* 0x55e990 */
static const float g_axisY[3] = {0.0f, 1.0f, 0.0f};   /* 0x55e9a0 */
static const float g_axisZ[3] = {0.0f, 0.0f, 1.0f};   /* 0x55e9b0 */

/* @ 0x40cd80  the 8 corners of a box given as origin + 3 edge vectors (box[0..2], [3..5], [6..8], [9..11]) */
void boxCorners(const float *box, float *out)
{
    float k[8][3];
    int i;
    for (i = 0; i < 3; i++) {
        k[0][i] = box[i];
        k[1][i] = box[3 + i] + box[i];
        k[2][i] = k[1][i] + box[6 + i];
        k[3][i] = box[i] + box[6 + i];
        k[4][i] = box[i] + box[9 + i];
        k[5][i] = k[1][i] + box[9 + i];
        k[6][i] = k[2][i] + box[9 + i];
        k[7][i] = k[3][i] + box[9 + i];
    }
    memcpy(out, k, sizeof(k));
}

/* @ 0x40cf40  1 when p lies inside the box (origin + 3 edges, 0.001 tolerance) */
int boxContainsPoint(const float *p, const float *box)
{
    float o[3], a[3], b[3], c[3], la, lb, lc, m[16], r[3];
    double inv;
    int i;
    for (i = 0; i < 3; i++) {
        o[i] = box[i];
        a[i] = box[3 + i];
        b[i] = box[6 + i];
        c[i] = box[9 + i];
    }
    la = (float)sqrt(((double)a[2] * a[2] + (double)a[1] * a[1]) + (double)a[0] * a[0]);
    lb = (float)sqrt(((double)b[2] * b[2] + (double)b[1] * b[1]) + (double)b[0] * b[0]);
    lc = (float)sqrt(((double)c[2] * c[2] + (double)c[1] * c[1]) + (double)c[0] * c[0]);
    inv = 1.0 / la;
    a[0] = (float)(a[0] * inv);
    a[1] = (float)(a[1] * inv);
    a[2] = (float)(a[2] * inv);
    inv = 1.0 / lb;
    b[0] = (float)(b[0] * inv);
    b[1] = (float)(b[1] * inv);
    b[2] = (float)(b[2] * inv);
    inv = 1.0 / lc;
    c[0] = (float)(c[0] * inv);
    c[1] = (float)(c[1] * inv);
    c[2] = (float)(c[2] * inv);
    mtxViewFromAxes(o, a, b, c, m);
    for (i = 0; i < 3; i++) {
        float s = m[i] * p[0];
        s = (float)(((double)s + (double)p[1] * m[4 + i]) + (double)p[2] * m[8 + i]);
        r[i] = m[12 + i] + s;
    }
    if (r[0] > -0.001f && r[1] > -0.001f && r[2] > -0.001f && (double)la + 0.001f > r[0] &&
        (double)lb + 0.001f > r[1] && (double)lc + 0.001f > r[2])
        return 1;
    return 0;
}

/* @ 0x40d190  v in [lo, hi] -> integer 0 .. 2^bits - 1, rounded to nearest */
int quantize(float v, int bits, float lo, float hi)
{
    int max = (1 << bits) - 1;
    double q;
    if (v < lo) {
        q = 0.0f;
    } else if (v > hi) {
        q = max;
    } else {
        double range = (double)hi - lo;
        if (fabs(range) < 1e-06f)
            q = 0.0f;
        else
            q = ((double)v - lo) * max / range;
    }
    if (q > 0.0f)
        return (int)(q + 0.5);
    if (q < 0.0f)
        return (int)(q - 0.5);
    return 0;
}

/* @ 0x40d270  inverse of quantize (the low bits of code) */
double dequantize(int code, int bits, float lo, float hi)
{
    int max = (1 << bits) - 1;
    float v = (float)(unsigned)(code & max);
    float fmax = (float)max;
    if (v < 0.0f)
        return lo;
    if (!(v <= fmax))
        return hi;
    if (fabs((double)fmax) < 1e-06f)
        return 0.0f;
    return ((double)hi - lo) * v / fmax + lo;
}

/* @ 0x40d310  direction -> yaw about Y (from +Z, degrees) and pitch (degrees, + = up) */
void vecToAngles(const float *v, float *yaw, float *pitch)
{
    float h[3], lenf;
    double len, a;
    h[0] = v[0];
    h[1] = 0.0f;
    h[2] = v[2];
    len = sqrt((double)h[2] * h[2] + (double)h[0] * h[0]);
    lenf = (float)len;
    if (len < 1e-06f) {
        *yaw = 0.0f;
        *pitch = v[1] > 0.0f ? 90.0f : -90.0f;
        return;
    }
    if (fabs((double)lenf - 1.0f) >= 1e-06f) {
        double inv = 1.0 / lenf;
        h[0] = (float)(h[0] * inv);
        h[1] = 0.0f;
        h[2] = (float)(h[2] * inv);
    }
    *yaw = (float)vecYawAngle(g_axisZ, h);
    a = vecAngle(h, v);
    *pitch = (float)a;
    if (v[1] < 0.0f)
        *pitch = (float)-a;
}

/* @ 0x40d430  yaw / pitch in degrees -> unit direction (inverse of vecToAngles) */
void anglesToVec(float yaw, float pitch, float *out)
{
    float m[16], d[3], basis[16], r[3];
    int i, j;
    mtxSetRotY(m, yaw);
    for (i = 0; i < 3; i++) {
        d[i] = m[i] * g_axisZ[0];
        d[i] = (float)(((double)d[i] + (double)m[4 + i] * g_axisZ[1]) + (double)m[8 + i] * g_axisZ[2]);
    }
    /* 0x70c998: a zero-initialised global vector; only the unused translation row depends on it (a local zero
     * vector here: the x64 game has no original image to read it from - found by the network game's car states) */
    static const float zero[3] = {0.0f, 0.0f, 0.0f};
    mtxFromAxes(zero, d, g_axisY, NULL, basis);
    mtxSetRotZ(m, pitch);
    for (i = 0; i < 3; i++) {
        out[i] = m[i] * g_axisX[0];
        for (j = 1; j < 3; j++)
            out[i] = (float)((double)g_axisX[j] * m[4 * j + i] + out[i]);
    }
    for (i = 0; i < 3; i++) {
        r[i] = 0.0f;
        r[i] = (float)((((double)r[i] + (double)basis[i] * out[0]) + (double)basis[4 + i] * out[1]) +
                       (double)basis[8 + i] * out[2]);
    }
    out[0] = r[0];
    out[1] = r[1];
    out[2] = r[2];
}

/* @ 0x40d560  direction -> bits / 2 bits of yaw, bits / 2 bits of pitch above them */
int packDir(const float *v, int bits)
{
    int half = bits / 2, y, p;
    float yaw, pitch;
    vecToAngles(v, &yaw, &pitch);
    y = quantize(yaw, half, -180.0f, 180.0f);
    p = quantize(pitch, half, -90.0f, 90.0f);
    return (p << half) | y;
}

/* @ 0x40d5c0 */
void unpackDir(int code, int bits, float *out)
{
    int half = bits / 2;
    float yaw = (float)dequantize(code, half, -180.0f, 180.0f);
    float pitch = (float)dequantize((int)((unsigned)code >> half), half, -90.0f, 90.0f);
    anglesToVec(yaw, pitch, out);
}

/* @ 0x40d620  vector -> direction in the low bits, length in [lo, hi] in the top 32 - bits bits */
int packVec(const float *v, int bits, float lo, float hi)
{
    float n[3], lenf;
    double len;
    int dir;
    n[0] = v[0];
    n[1] = v[1];
    n[2] = v[2];
    len = sqrt(((double)n[2] * n[2] + (double)n[1] * n[1]) + (double)n[0] * n[0]);
    lenf = (float)len;
    if (len >= 1e-06f && fabs((double)lenf - 1.0f) >= 1e-06f) {
        double inv = 1.0 / lenf;
        n[0] = (float)(n[0] * inv);
        n[1] = (float)(n[1] * inv);
        n[2] = (float)(n[2] * inv);
    }
    dir = packDir(n, bits);
    lenf = (float)sqrt(((double)v[2] * v[2] + (double)v[1] * v[1]) + (double)v[0] * v[0]);
    return (quantize(lenf, 32 - bits, lo, hi) << bits) | dir;
}

/* @ 0x40d720 */
void unpackVec(int code, int bits, float lo, float hi, float *out)
{
    double len;
    unpackDir(code, bits, out);
    len = dequantize((int)((unsigned)code >> bits), 32 - bits, lo, hi);
    out[0] = (float)(len * out[0]);
    out[1] = (float)(len * out[1]);
    out[2] = (float)(len * out[2]);
}

/* @ 0x40d770  quaternion (w, x, y, z) -> 6 bytes */
void packQuat(const float *q, QUATPACK *out)
{
    int xyz = packVec(&q[1], 20, 0.0f, 1.5f);
    int w = quantize(q[0], 16, -1.5f, 1.5f);
    out->xyz = xyz;
    out->w = (unsigned short)w;
}

/* @ 0x40d7b0 */
void unpackQuat(const QUATPACK *in, float *q)
{
    int xyz = in->xyz;
    unsigned w = in->w;
    unpackVec(xyz, 20, 0.0f, 1.5f, &q[1]);
    q[0] = (float)dequantize((int)w, 16, -1.5f, 1.5f);
}

/* @ 0x40d800  1 when the first three points are collinear (every cross product component below eps) */
int polyIsDegenerate(const POLY3 *p, float eps)
{
    const float *p0 = p->pt[0], *p1 = p->pt[1], *p2 = p->pt[2];
    float ax = p1[0] - p0[0];
    float bx = p2[0] - p1[0];
    float ay = p1[1] - p0[1];
    double byd = (double)p2[1] - p1[1], az, bz;
    float by = (float)byd;
    if (!(fabs(byd * ax - (double)ay * bx) < eps))
        return 0;
    az = (double)p1[2] - p0[2];
    bz = (double)p2[2] - p1[2];
    if (!(fabs(bz * ax - az * bx) < eps))
        return 0;
    return fabs(az * by - bz * ay) < eps;
}

/* @ 0x40d9b0  unit normal of the triangle a, b, c: (b - a) x (c - b) */
void triNormal(const float *a, const float *b, const float *c, float *n)
{
    double e1x = (double)b[0] - a[0], e1y = (double)b[1] - a[1], e1z = (double)b[2] - a[2];
    float e2x = c[0] - b[0], e2y = c[1] - b[1];
    double e2z = (double)c[2] - b[2], inv;
    float nx, ny, nz, len;
    nx = (float)(e2z * e1y - e2y * e1z);
    n[0] = nx;
    ny = (float)(e1z * e2x - e2z * e1x);
    n[1] = ny;
    nz = (float)(e2y * e1x - e1y * e2x);
    n[2] = nz;
    len = (float)sqrt(((double)nz * nz + (double)ny * ny) + (double)nx * nx);
    if (len < 1e-06f || fabs((double)len - 1.0f) < 1e-06f)
        return;
    inv = 1.0 / len;
    n[0] = (float)(nx * inv);
    n[1] = (float)(ny * inv);
    n[2] = (float)(nz * inv);
}

/* @ 0x40d8b0  normal of a polygon's first triangle (same code as triNormal, inlined in the original) */
void polyNormal(const POLY3 *p, float *n)
{
    triNormal(p->pt[0], p->pt[1], p->pt[2], n);
}

/* @ 0x40dab0  squared area of the triangle a, b, c */
double triAreaSq(const float *a, const float *b, const float *c)
{
    double e1x = (double)b[0] - a[0], e1y = (double)b[1] - a[1], e1z = (double)b[2] - a[2];
    float e2x = c[0] - a[0], e2y = c[1] - a[1];
    double e2z = (double)c[2] - a[2], cz;
    float cx = (float)(e2z * e1y - e2y * e1z);
    float cy = (float)(e1z * e2x - e2z * e1x);
    cz = e1x * e2y - e1y * e2x;
    return ((cz * cz + (double)cy * cy) + (double)cx * cx) * 0.25f;
}

/* @ 0x40db40  reverse the winding, keeping point 2 first: 2, 1, 0, n-1, ..., 3 */
void polyReverse(POLY2 *p)
{
    POLY2 t;
    int i, n = p->count;
    t.count = n;
    memcpy(t.pt, p->pt, n * sizeof(t.pt[0]));
    for (i = 0; i < n; i++) {
        switch (i) {
        case 0:
            t.pt[0][0] = p->pt[2][0];
            t.pt[0][1] = p->pt[2][1];
            break;
        case 1:
            t.pt[1][0] = p->pt[1][0];
            t.pt[1][1] = p->pt[1][1];
            break;
        case 2:
            t.pt[2][0] = p->pt[0][0];
            t.pt[2][1] = p->pt[0][1];
            break;
        default:
            t.pt[i][0] = p->pt[n - i + 2][0];
            t.pt[i][1] = p->pt[n - i + 2][1];
            break;
        }
    }
    *p = t;
}

/* @ 0x40dbf0  reverse a polygon whose first corner turns the wrong way */
void polyFixWinding(POLY2 *p)
{
    if (side2d(p->pt[2], p->pt[0], p->pt[1], 1e-06f) == 1)
        polyReverse(p);
}

/* @ 0x40dc20  1 when no corner turns the wrong way (the corner at point 0 is not checked) */
int polyIsConvex(const POLY2 *p)
{
    int i;
    for (i = 0; i < p->count - 2; i++)
        if (side2d(p->pt[i + 2], p->pt[i], p->pt[i + 1], 1e-05f) == 1)
            return 0;
    return side2d(p->pt[0], p->pt[i], p->pt[i + 1], 1e-05f) != 1;
}
