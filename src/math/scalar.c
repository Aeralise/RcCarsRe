/* Scalar helpers of the math module (0x40c4f0 - 0x40c7c0): angle wrapping, range wrapping, 2x2 solve.
 * Functions that return the unrounded x87 value in the original return double here (same ST0 ABI). */
#include <math.h>
#include "rc_base.h"

double x87_sin(double x);

#define DEG2RAD 0.017453292f
#define INV360 0.0027777778f    /* 0x554480 */

/* @ 0x40c4f0  angle in degrees wrapped to [0, 360) (truncating division) */
double angleWrap360(float a)
{
    int n;
    if (a >= 0.0f) {
        n = (int)((double)a * INV360);
        return (double)a - (double)n * 360.0f;
    }
    {
        double up = (double)a + 360.0f;
        n = (int)((double)a * INV360);
        return up - (double)n * 360.0f;
    }
}

/* @ 0x40c550  angle wrapped to [-180, 180) */
double angleWrap180(float a)
{
    double r = angleWrap360(a);
    if (r >= 180.0f)
        r -= 360.0f;
    return r;
}

/* @ 0x40c580  turn angle cur towards target by at most step degrees (direction from sin(cur - target)) */
double angleApproach(float cur, float target, float step)
{
    float s = (float)x87_sin(((double)cur - target) * DEG2RAD);
    float c = (float)angleWrap360(cur);
    double t = angleWrap360(target);
    double v;
    if (s > 1e-06f) {
        v = c < t ? (double)c + 360.0f : (double)c;
        v -= step;
        if (v > t)
            return angleWrap360((float)v);
        return angleWrap360((float)t);
    }
    if (s < -1e-06f) {
        v = c > t ? (double)c - 360.0f : (double)c;
        v += step;
        if (v < t)
            return angleWrap360((float)v);
        return angleWrap360((float)t);
    }
    if (fabs((double)c - t) < 0.1f)
        return angleWrap360((float)t);
    return angleWrap360((float)((double)c + step));
}

/* @ 0x40c6b0 */
void angleWrap180InPlace(float *a)
{
    *a = (float)angleWrap180(*a);
}

double crt_floor(double x);

/* @ 0x40c6d0  x wrapped into [lo, hi - 1e-6] */
double rangeWrap(float x, float lo, float hi)
{
    float range = hi - lo;
    double d = (double)x - lo, r;
    float top;
    if (fabs((double)range) >= 1e-06f)
        d = crt_floor(d / range) * range;
    r = (double)x - d;
    top = (float)((double)hi - 1e-06f);
    if (r < lo)
        return lo;
    if (r > top)
        return top;
    return r;
}

/* @ 0x40c750  solve a*x + c*y = e, b*x + d*y = f (Cramer); 0 when the determinant is below 1e-6 */
int solve2x2(float a, float b, float c, float d, float e, float f, float *x, float *y)
{
    double det = (double)a * d - (double)b * c, inv;
    if (fabs(det) < 1e-06f)
        return 0;
    inv = 1.0f / det;
    *x = (float)(((double)d * e - (double)b * f) * inv);
    *y = (float)(((double)a * f - (double)c * e) * inv);
    return 1;
}

/* @ 0x40c7c0  out = a - b, element-wise for 16 floats */
void mtxSub(const float *a, const float *b, float *out)
{
    int i;
    for (i = 0; i < 16; i++)
        out[i] = a[i] - b[i];
}
