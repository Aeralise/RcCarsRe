/* Quaternions (w, x, y, z) of the math module. */
#include <math.h>
#include "rc_base.h"

static double quat_len(const float *q)
{
    double r = sqrt((double)q[3] * q[3] + (double)q[2] * q[2] + (double)q[1] * q[1]);
    return sqrt(r * r + (double)q[0] * q[0]);
}

/* @ 0x407890  |q| (computed as sqrt(w^2 + |xyz|^2)) */
float quatLength(const float *q)
{
    return (float)quat_len(q);
}

/* @ 0x407990  q *= s */
void quatScale(float *q, float s)
{
    q[0] = s * q[0];
    q[1] = s * q[1];
    q[2] = s * q[2];
    q[3] = s * q[3];
}

/* @ 0x4078d0  normalise in place (left alone below length 1e-6); the inverse length is passed as float */
void quatNormalize(float *q)
{
    double len = quat_len(q);
    if (len >= 1e-06f)
        quatScale(q, (float)(1.0 / len));
}

/* @ 0x407930  out = a + b */
void quatAdd(const float *a, const float *b, float *out)
{
    out[0] = a[0] + b[0];
    out[1] = a[1] + b[1];
    out[2] = a[2] + b[2];
    out[3] = a[3] + b[3];
}

/* @ 0x407960  out = a - b */
void quatSub(const float *a, const float *b, float *out)
{
    out[0] = a[0] - b[0];
    out[1] = a[1] - b[1];
    out[2] = a[2] - b[2];
    out[3] = a[3] - b[3];
}

double x87_sin(double x);
double x87_acos(double x);
void quatScaleTo(const float *q, float s, float *out);

/* @ 0x4079f0  out = a * b (Hamilton product, (w, x, y, z)) */
void quatMul(const float *a, const float *b, float *out)
{
    float t1, t2;
    double t3;
    out[0] = (float)((double)a[0] * b[0] - (((double)a[3] * b[3] + (double)a[2] * b[2]) + (double)a[1] * b[1]));
    out[1] = (float)((double)b[3] * a[2] - (double)a[3] * b[2]);
    out[2] = (float)((double)a[3] * b[1] - (double)b[3] * a[1]);
    out[3] = (float)((double)a[1] * b[2] - (double)a[2] * b[1]);
    t1 = (float)((double)a[0] * b[1] + (double)b[0] * a[1]);
    t2 = (float)((double)a[0] * b[2] + (double)b[0] * a[2]);
    t3 = (double)a[0] * b[3] + (double)b[0] * a[3];
    out[1] = (float)((double)t1 + out[1]);
    out[2] = (float)((double)t2 + out[2]);
    out[3] = (float)(t3 + out[3]);
}

/* @ 0x407d40  rotation matrix of a quaternion (identity when |q|^2 < 1e-6); the quaternion need not be unit. */
void quatToMatrix(const float *q, float *m)
{
    static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    double n = (((double)q[3] * q[3] + (double)q[2] * q[2]) + (double)q[1] * q[1]) + (double)q[0] * q[0];
    double s, zs, zz;
    float xs, ys, wx, wy, wz, xx, xy, xz, yy, yz;
    int i;
    if (n < 1e-06f) {
        for (i = 0; i < 16; i++)
            m[i] = identity[i];
        return;
    }
    s = 2.0f / n;
    m[3] = m[7] = m[11] = 0.0f;
    m[15] = 1.0f;
    m[12] = m[13] = m[14] = 0.0f;
    xs = (float)(s * q[1]);
    ys = (float)(s * q[2]);
    zs = s * q[3];
    wx = (float)((double)xs * q[0]);
    wy = (float)((double)ys * q[0]);
    wz = (float)(zs * q[0]);
    xx = (float)((double)xs * q[1]);
    xy = (float)((double)ys * q[1]);
    xz = (float)(zs * q[1]);
    yy = (float)((double)ys * q[2]);
    yz = (float)(zs * q[2]);
    zz = zs * q[3];
    m[0] = (float)(1.0 - (zz + yy));
    m[1] = (float)((double)xy + wz);
    m[2] = (float)((double)xz - wy);
    m[4] = (float)((double)xy - wz);
    m[5] = (float)(1.0 - (zz + xx));
    m[6] = (float)((double)yz + wx);
    m[8] = (float)((double)xz + wy);
    m[9] = (float)((double)yz - wx);
    m[10] = (float)(1.0 - ((double)yy + xx));
}

/* @ 0x407b70  spherical interpolation a -> b at t without the shortest-arc flip (see quatSlerp). */
void quatSlerpRaw(const float *a, const float *b, float t, float *out)
{
    float A[4], B[4], R[4], cosom, omega, sinom;
    double s0, s1;
    int i;
    A[0] = a[1]; A[1] = a[2]; A[2] = a[3]; A[3] = a[0];   /* x, y, z, w */
    B[0] = b[1]; B[1] = b[2]; B[2] = b[3]; B[3] = b[0];
    {
        double c = (((double)B[2] * A[2] + (double)B[1] * A[1]) + (double)B[0] * A[0]) + (double)B[3] * A[3];
        cosom = (float)c;
        if (c + 1.0f > 1e-06f) {
            if (1.0f - (double)cosom > 1e-06f) {
                double om = x87_acos(cosom);
                omega = (float)om;
                sinom = (float)x87_sin(om);
                s0 = x87_sin((1.0 - t) * omega) / sinom;
                s1 = x87_sin((double)omega * t) / sinom;
            } else {
                s0 = 1.0 - t;
                s1 = t;
            }
            for (i = 0; i < 4; i++)
                R[i] = (float)(s1 * B[i] + s0 * A[i]);
        } else {
            R[0] = -A[1];
            R[1] = A[0];
            R[2] = -A[3];
            R[3] = A[2];
            s0 = x87_sin((1.0 - t) * 1.5707963267948966);
            s1 = x87_sin((double)t * 1.5707964f);
            for (i = 0; i < 3; i++)
                R[i] = (float)(s0 * A[i] + s1 * R[i]);
        }
    }
    out[1] = R[0];
    out[0] = R[3];
    out[2] = R[1];
    out[3] = R[2];
}

/* @ 0x407aa0  shortest-arc slerp: b is negated when |a - b| > |a + b| */
void quatSlerp(const float *a, const float *b, float t, float *out)
{
    float sum[4], diff[4], nb[4];
    double ns, nd;
    quatAdd(a, b, sum);
    quatSub(a, b, diff);
    ns = (((double)sum[3] * sum[3] + (double)sum[2] * sum[2]) + (double)sum[1] * sum[1]) + (double)sum[0] * sum[0];
    nd = (((double)diff[3] * diff[3] + (double)diff[2] * diff[2]) + (double)diff[1] * diff[1]) + (double)diff[0] * diff[0];
    if (nd > ns) {
        quatScaleTo(b, -1.0f, nb);
        quatSlerpRaw(a, nb, t, out);
        return;
    }
    quatSlerpRaw(a, b, t, out);
}

/* @ 0x4079c0  out = q * s */
void quatScaleTo(const float *q, float s, float *out)
{
    out[0] = s * q[0];
    out[1] = s * q[1];
    out[2] = s * q[2];
    out[3] = s * q[3];
}
