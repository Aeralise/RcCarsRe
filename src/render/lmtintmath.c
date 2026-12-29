/* The leaf arithmetic of the light map tint (lmtint.h), ported from the disassembly and compared with the original
 * in harness\lmtest.c: the triangle coordinates 0x410480, the pixel under a point of a lightmapped face (0x4572c0
 * from the coordinates on), the tint record's target and easing (0x532ef0) and the cars' curve and easing
 * (0x532160). Intermediates the original keeps on the x87 stack are doubles here, what it stores is a float. */
#include <math.h>
#include "lmtint.h"

/* @ 0x410480  d = a * e0 + b * e1 in the plane of e0 and e1: solved in the plane of the largest component of
 * e0 x e1 (y when it is larger than both others, else x unless z is larger than x) */
void baryCoords(const float *e0, const float *e1, const float *d, float *a, float *b)
{
    float cy = (float)((double)e0[0] * e1[2] - (double)e0[2] * e1[0]);
    float cz = (float)((double)e0[0] * e1[1] - (double)e1[0] * e0[1]);
    float cx = (float)((double)e0[2] * e1[1] - (double)e0[1] * e1[2]);
    float az = (float)fabs((double)cz);
    if (fabs((double)cy) > az) {
        if (fabs((double)cy) > fabs((double)cx)) {
            *a = (float)(((double)d[0] * e1[2] - (double)e1[0] * d[2]) / cy);
            *b = (float)(((double)e0[0] * d[2] - (double)e0[2] * d[0]) / cy);
            return;
        }
    } else if (fabs((double)cx) < az) {
        *a = (float)(((double)d[0] * e1[1] - (double)e1[0] * d[1]) / cz);
        *b = (float)(((double)e0[0] * d[1] - (double)d[0] * e0[1]) / cz);
        return;
    }
    *a = (float)(((double)e1[1] * d[2] - (double)e1[2] * d[1]) / cx);
    *b = (float)(((double)e0[2] * d[1] - (double)e0[1] * d[2]) / cx);
}

/* @ 0x4572c0 (0x4573c0 .. 0x457562)  the weights of corner 0 and 1 from the edges to corner 2 (0x410480), corner
 * 2's = 1 - a - b; the light map coordinates blended in the original's order (the sums start from the zero pair
 * 0x70c9a8), then x = width * u, y = height * v, truncated (__ftol 0x547e2c). No wrap and no clamp. */
void lmTexel(const float (*v)[3], const float (*uv)[2], const float *p, unsigned w, unsigned h, int *x, int *y)
{
    float e0[3], e1[3], d[3], a, b, u, vv;
    double c, uacc, vfin;
    e0[0] = v[0][0] - v[2][0], e0[1] = v[0][1] - v[2][1], e0[2] = v[0][2] - v[2][2];
    e1[0] = v[1][0] - v[2][0], e1[1] = v[1][1] - v[2][1], e1[2] = v[1][2] - v[2][2];
    d[0] = p[0] - v[2][0], d[1] = p[1] - v[2][1], d[2] = p[2] - v[2][2];
    baryCoords(e0, e1, d, &a, &b);
    c = (1.0 - (double)a) - (double)b;
    uacc = (double)uv[0][0] * a + 0.0f;
    vv = (float)((double)uv[0][1] * a + 0.0f);
    uacc = uacc + (double)uv[1][0] * b;
    vv = (float)((double)uv[1][1] * b + vv);
    u = (float)((double)uv[2][0] * c + uacc);
    vfin = c * (double)uv[2][1] + vv;
    *y = (int)((double)h * vfin);
    *x = (int)((double)w * u);
}

/* @ 0x4572c0 (0x457521 .. 0x457598)  the pixel of level 0 (csiGetImPixel 0x444230) and the mean of its r, g, b */
float lmSample(const float (*v)[3], const float (*uv)[2], const float *p, const csiPICTURE *pic)
{
    imPIXEL px;
    int x, y;
    lmTexel(v, uv, p, pic->h.width, pic->h.height, &x, &y);
    csiGetImPixel(pic, x, y, 0, &px);
    return (float)((((double)px.r + px.g) + px.b) * 0.33333334f);
}

/* @ 0x532ef0 (0x532fdf .. 0x533149)  the record's target from the light map value: through the curve at lm * 255,
 * / 255, held to 0 .. 1; the plain value without a curve, and when the curve's evaluation reports nothing (flag 0) */
void lmTintTarget(LMTINT *t, float lm, const SPLINE *curve)
{
    double d;
    int flag = 0;
    if (!curve) {
        t->target = lm;
        return;
    }
    d = splEvalD(curve, (float)((double)lm * 255.0f), &flag) * 0.003921569f;
    t->target = (float)d;
    if (1.0 < d)
        d = 1.0;
    t->target = (float)d;
    if (0.0 > d)
        d = 0.0;
    t->target = (float)d;
    if (!flag)
        t->target = lm;
}

/* @ 0x532ef0 (0x53314b .. 0x5331e1)  the current value moves to the target at `speed` per second when they differ
 * by more than the threshold (dt <= 0: at once); returns the grey level, (current * 255) truncated to a byte */
unsigned lmTintEase(LMTINT *t, float dt)
{
    if (!(dt > 0.0f)) {
        t->cur = t->target;
    } else if (fabs((double)t->cur - (double)t->target) > (double)t->threshold) {
        if (t->cur < t->target) {
            double v = (double)dt * t->speed + t->cur;
            if (!(v <= (double)t->target))
                v = t->target;
            t->cur = (float)v;
        } else if (t->cur > t->target) {
            double v = (double)t->cur - (double)dt * t->speed;
            if (v < (double)t->target)
                t->cur = t->target;
            else
                t->cur = (float)v;
        }
    }
    return (unsigned)(int)((double)t->cur * 255.0f) & 0xff;
}

/* @ 0x532160 (0x532420 .. 0x532441)  the cars' value through the curve `light_car` (no clamp here) */
float carLmCurve(float lm, const SPLINE *curve)
{
    return (float)(splEvalD(curve, (float)((double)lm * 255.0f), NULL) * 0.003921569f);
}

/* @ 0x532160 (0x532468 .. 0x5324f1)  car data + 0xe824 towards the target at `speed` per second, when they differ
 * by more than the threshold; 1 when it moved */
int carLmEase(float *cur, float target, float threshold, float speed, float dt)
{
    double v;
    if (!(fabs((double)*cur - (double)target) > (double)threshold))
        return 0;
    if (*cur < target) {
        v = (double)speed * dt + *cur;
        if ((double)target < v)
            v = target;
    } else {
        if (!(*cur > target))
            return 0;
        v = (double)*cur - (double)speed * dt;
        if (!((double)target <= v))
            v = target;
    }
    *cur = (float)v;
    return 1;
}
