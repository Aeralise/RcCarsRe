/* Matrix helpers of the engine's math module (0x407xxx - 0x40cxxx).
 * Operand and summation order follow the original x87 code so results match bit for bit when built
 * with /arch:IA32 (x87) like the original Visual C++ 6.0 code.
 */
#include <math.h>
#include <string.h>
#include "rc_base.h"

static const float g_mtxIdentity[16] = {      /* 0x55e940 */
    1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

#define DEG2RAD 0.017453292f                   /* 0x5543a4 */

/* @ 0x40c7f0  out = a * b for affine matrices: rows 0-2 ignore a's 4th column, row 3 is full. */
void mtxMul(const float *a, const float *b, float *out)
{
    int r, c;
    for (r = 0; r < 3; r++)
        for (c = 0; c < 4; c++)
            out[r * 4 + c] = (b[c] * a[r * 4] + b[8 + c] * a[r * 4 + 2]) + b[4 + c] * a[r * 4 + 1];
    for (c = 0; c < 4; c++)
        out[12 + c] = ((b[12 + c] * a[15] + b[c] * a[12]) + b[4 + c] * a[13]) + b[8 + c] * a[14];
}

/* @ 0x40c940  MTX_SET: m = op, MTX_PRE: m = op * m, MTX_POST: m = m * op. */
void mtxApply(float *m, const float *op, int mode)
{
    float tmp[16];
    if (mode == MTX_SET) {
        memcpy(m, op, sizeof(tmp));
        return;
    }
    if (mode == MTX_POST)
        mtxMul(m, op, tmp);
    else
        mtxMul(op, m, tmp);
    memcpy(m, tmp, sizeof(tmp));
}

/* @ 0x40c880 */
void mtxTranslate(float *m, float x, float y, float z, int mode)
{
    if (mode == MTX_SET) {
        m[12] = x;
        m[13] = y;
        m[14] = z;
    } else if (mode == MTX_PRE) {
        m[12] = ((m[4] * y + m[8] * z) + x * m[0]) + m[12];
        m[13] = ((m[1] * x + m[5] * y) + m[9] * z) + m[13];
        m[14] = ((m[2] * x + m[6] * y) + m[10] * z) + m[14];
    } else if (mode == MTX_POST) {
        m[12] = x + m[12];
        m[13] = y + m[13];
        m[14] = z + m[14];
    }
}

/* @ 0x40c9a0 */
void mtxScale(float *m, float x, float y, float z, int mode)
{
    int i;
    if (mode == MTX_SET) {
        m[0] = x;
        m[5] = y;
        m[10] = z;
    } else if (mode == MTX_PRE) {
        for (i = 0; i < 3; i++) {
            m[i] = x * m[i];
            m[4 + i] = y * m[4 + i];
            m[8 + i] = z * m[8 + i];
        }
    } else if (mode == MTX_POST) {
        for (i = 0; i < 4; i++) {
            m[i * 4] = x * m[i * 4];
            m[i * 4 + 1] = y * m[i * 4 + 1];
            m[i * 4 + 2] = z * m[i * 4 + 2];
        }
    }
}

/* Rotation matrices are kept in static scratch matrices that start as identity (0x585ef0 / 0x585f30 /
 * 0x585eb0, set up once behind the flags 0x55e980..0x55e988). The cosine uses the unrounded angle in
 * radians, the sine the angle rounded to float (the original stores it back into the argument slot). */
static void sincos_deg(float deg, float *s, float *c)
{
    double rad = (double)deg * (double)DEG2RAD;
    float radf = (float)rad;
    *c = (float)cos(rad);
    *s = (float)sin((double)radf);
}

/* @ 0x40ca30 */
void mtxRotX(float *m, float deg, int mode)
{
    static float rot[16];
    static int init = 1;
    float s, c;
    if (init) {
        init = 0;
        memcpy(rot, g_mtxIdentity, sizeof(rot));
    }
    sincos_deg(deg, &s, &c);
    rot[5] = c;
    rot[6] = s;
    rot[9] = -s;
    rot[10] = c;
    mtxApply(m, rot, mode);
}

/* @ 0x40cab0 */
void mtxRotY(float *m, float deg, int mode)
{
    static float rot[16];
    static int init = 1;
    float s, c;
    if (init) {
        init = 0;
        memcpy(rot, g_mtxIdentity, sizeof(rot));
    }
    sincos_deg(deg, &s, &c);
    rot[0] = c;
    rot[2] = -s;
    rot[8] = s;
    rot[10] = c;
    mtxApply(m, rot, mode);
}

/* @ 0x40cb30 */
void mtxRotZ(float *m, float deg, int mode)
{
    static float rot[16];
    static int init = 1;
    float s, c;
    if (init) {
        init = 0;
        memcpy(rot, g_mtxIdentity, sizeof(rot));
    }
    sincos_deg(deg, &s, &c);
    rot[0] = c;
    rot[1] = s;
    rot[4] = -s;
    rot[5] = c;
    mtxApply(m, rot, mode);
}

/* @ 0x4089b0  out = S * Rx * Ry * Rz * T (angles in degrees, zero angles skipped);
 * returns 0 when a scale component is below 0.005. */
int mtxFromTRS(float tx, float ty, float tz, float rx, float ry, float rz, float sx, float sy, float sz,
               float *out)
{
    memcpy(out, g_mtxIdentity, sizeof(g_mtxIdentity));
    mtxTranslate(out, tx, ty, tz, MTX_PRE);
    if (fabsf(rz) >= 1e-06f)
        mtxRotZ(out, rz, MTX_PRE);
    if (fabsf(ry) >= 1e-06f)
        mtxRotY(out, ry, MTX_PRE);
    if (fabsf(rx) >= 1e-06f)
        mtxRotX(out, rx, MTX_PRE);
    mtxScale(out, sx, sy, sz, MTX_PRE);
    if (fabsf(sx) < 0.005f || fabsf(sy) < 0.005f || fabsf(sz) < 0.005f)
        return 0;
    return 1;
}

/* @ 0x4075b0  out = rows x, y, z and translation pos (no orthonormalisation) */
void mtxFromBasis(const float *pos, const float *x, const float *y, const float *z, float *out)
{
    out[0] = x[0];
    out[1] = x[1];
    out[2] = x[2];
    out[3] = 0.0f;
    out[4] = y[0];
    out[5] = y[1];
    out[6] = y[2];
    out[7] = 0.0f;
    out[8] = z[0];
    out[9] = z[1];
    out[10] = z[2];
    out[11] = 0.0f;
    out[12] = pos[0];
    out[13] = pos[1];
    out[14] = pos[2];
    out[15] = 1.0f;
}

/* A NULL axis is replaced by the cross product of the other two (one scratch vector, like the original). */
static void basisComplete(const float **px, const float **py, const float **pz, float *t)
{
    const float *x = *px, *y = *py, *z = *pz;
    if (!x) {
        t[0] = z[2] * y[1] - z[1] * y[2];
        t[1] = z[0] * y[2] - z[2] * y[0];
        t[2] = y[0] * z[1] - y[1] * z[0];
        *px = x = t;
    }
    if (!y) {
        t[0] = x[2] * z[1] - x[1] * z[2];
        t[1] = z[2] * x[0] - x[2] * z[0];
        t[2] = x[1] * z[0] - x[0] * z[1];
        *py = y = t;
    }
    if (!z) {
        t[0] = x[1] * y[2] - x[2] * y[1];
        t[1] = x[2] * y[0] - x[0] * y[2];
        t[2] = x[0] * y[1] - x[1] * y[0];
        *pz = t;
    }
}

/* @ 0x408460  object matrix from axes and position; one axis may be NULL */
void mtxFromAxes(const float *pos, const float *x, const float *y, const float *z, float *out)
{
    float t[3];
    basisComplete(&x, &y, &z, t);
    mtxFromBasis(pos, x, y, z, out);
}

/* @ 0x408540  inverse of mtxFromAxes for orthonormal axes: transposed rotation, then -pos (view matrix) */
void mtxViewFromAxes(const float *pos, const float *x, const float *y, const float *z, float *out)
{
    float t[3];
    basisComplete(&x, &y, &z, t);
    out[0] = x[0];
    out[1] = y[0];
    out[2] = z[0];
    out[3] = 0.0f;
    out[4] = x[1];
    out[5] = y[1];
    out[6] = z[1];
    out[7] = 0.0f;
    out[8] = x[2];
    out[9] = y[2];
    out[10] = z[2];
    out[11] = 0.0f;
    out[12] = 0.0f;
    out[13] = 0.0f;
    out[14] = 0.0f;
    out[15] = 1.0f;
    mtxTranslate(out, -pos[0], -pos[1], -pos[2], MTX_PRE);
}

/* @ 0x407cf0  rotation of deg degrees about a unit axis -> quaternion (w, x, y, z). */
void quatFromAxisAngle(float deg, const float *axis, float *q)
{
    double half = (double)deg * 0.5 * (double)DEG2RAD;
    float s = (float)sin(half);
    q[0] = (float)cos(half);
    q[1] = s * axis[0];
    q[2] = s * axis[1];
    q[3] = s * axis[2];
}

double vecAngle(const float *a, const float *b);                /* 0x410130 (angle.c) */
void quatToMatrix(const float *q, float *m);                    /* 0x407d40 (quat.c) */
void mtxSetRotX(float *m, float deg);                           /* 0x40cc10 (vec.c) */

/* @ 0x407620  out = the rotation that turns the direction a onto b: about a x b (of the normalised copies) by the
 * angle between them (0x410130 -> quaternion 0x407cf0 -> matrix 0x407d40). Parallel vectors (|a x b| < 1e-6): the
 * identity and 1 for the same direction, Rx(180) and 0 for opposite ones. */
int mtxRotOnto(const float *a, const float *b, float *out)
{
    float va[4], vb[3], c[3], l, q[4];
    double k, c2, ld;        /* ld: the length still on the x87 stack for the first test */
    va[0] = a[0], va[1] = a[1], va[2] = a[2];
    vb[0] = b[0], vb[1] = b[1], vb[2] = b[2];
    ld = sqrt(((double)va[2] * va[2] + (double)va[1] * va[1]) + (double)va[0] * va[0]);
    l = (float)ld;
    if (!(ld < 1e-06f) && !(fabs((double)l - 1.0f) < 1e-06f)) {
        k = (double)1.0f / l;
        va[0] = (float)(va[0] * k), va[1] = (float)(va[1] * k), va[2] = (float)(va[2] * k);
    }
    ld = sqrt(((double)vb[2] * vb[2] + (double)vb[1] * vb[1]) + (double)vb[0] * vb[0]);
    l = (float)ld;
    if (!(ld < 1e-06f) && !(fabs((double)l - 1.0f) < 1e-06f)) {
        k = (double)1.0f / l;
        vb[0] = (float)(vb[0] * k), vb[1] = (float)(vb[1] * k), vb[2] = (float)(vb[2] * k);
    }
    c[0] = (float)((double)vb[2] * va[1] - (double)vb[1] * va[2]);
    c[1] = (float)((double)va[2] * vb[0] - (double)vb[2] * va[0]);
    c2 = (double)vb[1] * va[0] - (double)va[1] * vb[0];
    c[2] = (float)c2;
    ld = sqrt((c2 * c[2] + (double)c[1] * c[1]) + (double)c[0] * c[0]);
    l = (float)ld;
    if (ld < 1e-06f) {
        if (((double)vb[2] * va[2] + (double)vb[1] * va[1]) + (double)vb[0] * va[0] < 0.0f) {
            mtxSetRotX(out, 180.0f);
            return 0;
        }
        memcpy(out, g_mtxIdentity, sizeof(g_mtxIdentity));
        return 1;
    }
    if (!(fabs((double)l - 1.0f) < 1e-06f)) {
        k = (double)1.0f / l;
        c[0] = (float)(c[0] * k), c[1] = (float)(c[1] * k), c[2] = (float)(c[2] * k);
    }
    quatFromAxisAngle((float)vecAngle(a, b), c, q);
    quatToMatrix(q, out);
    return 1;
}

double x87_asin(double x);                                      /* _CIasin 0x547c90 (x87.c) */
double x87_atan2(double y, double x);
void quatFromMatrix(const float *m, float *q);                  /* 0x407f10 (src\phys\rbody.c) */
void quatAdd(const float *a, const float *b, float *out);       /* 0x407930 */
void quatSub(const float *a, const float *b, float *out);       /* 0x407960 */
void quatScaleTo(const float *q, float s, float *out);          /* 0x4079c0 */
void quatSlerpRaw(const float *a, const float *b, float t, float *out);    /* 0x407b70 */

#define RAD2DEG_F 57.295776f                   /* 0x554394 */

/* @ 0x4074c0  the Euler angles (degrees) of a rotation matrix: x = atan2(m[6], m[10]), y = asin(-m[2]) (clamped),
 * z = atan2(m[1], m[0]); with |m[2]| within 1e-6 of 1: y = +-90, x = 0, z = -atan2(m[4], m[5]) */
void mtxToEuler(const float *m, float *x, float *y, float *z)
{
    double v = -(double)m[2];
    float c;
    if (fabs(1.0f - fabs((double)m[2])) <= 1e-06f) {
        c = v < 0.0f ? -1.0f : 1.0f;
        *y = (float)((double)c * 1.5707964f * RAD2DEG_F);
        *x = 0.0f;
        *z = (float)-(x87_atan2(m[4], m[5]) * RAD2DEG_F);
        return;
    }
    if (v < -1.0f)
        c = -1.0f;
    else if (v > 1.0f)
        c = 1.0f;
    else
        c = (float)v;
    *y = (float)(x87_asin(c) * RAD2DEG_F);
    *x = (float)(x87_atan2(m[6], m[10]) * RAD2DEG_F);
    *z = (float)(x87_atan2(m[1], m[0]) * RAD2DEG_F);
}

/* @ 0x408110 (0x4080f0 = this with other NULL)  the rotation between two matrices at t: their quaternions (0x407f10;
 * b's negated when |a + b|^2 < |a - b|^2) slerped (0x407b70) into out; other: the same the long way round. The
 * results are rotations only (no translation). */
void mtxInterp2(const float *a, const float *b, float t, float *out, float *other)
{
    float qa[4], qb[4], sum[4], dif[4], q[4];
    quatFromMatrix(a, qa);
    quatFromMatrix(b, qb);
    quatAdd(qa, qb, sum);
    quatSub(qa, qb, dif);
    if ((((double)sum[0] * sum[0] + (double)sum[1] * sum[1]) + (double)sum[2] * sum[2]) + (double)sum[3] * sum[3] <
        (((double)dif[0] * dif[0] + (double)dif[1] * dif[1]) + (double)dif[2] * dif[2]) + (double)dif[3] * dif[3])
        quatScaleTo(qb, -1.0f, qb);
    if (out) {
        quatSlerpRaw(qa, qb, t, q);
        quatToMatrix(q, out);
    }
    if (other) {
        quatScaleTo(qb, -1.0f, qb);
        quatSlerpRaw(qa, qb, t, q);
        quatToMatrix(q, other);
    }
}

/* @ 0x4080f0 */
void mtxInterp(const float *a, const float *b, float t, float *out)
{
    mtxInterp2(a, b, t, out, NULL);
}

/* @ 0x4083f0  the rotation of deg degrees about the unit axis through the point p */
void mtxRotAbout(const float *p, const float *axis, float deg, float *out)
{
    float q[4];
    quatFromAxisAngle(deg, axis, q);
    quatToMatrix(q, out);
    mtxTranslate(out, -p[0], -p[1], -p[2], 1);
    mtxTranslate(out, p[0], p[1], p[2], 2);
}

/* @ 0x408760  the matrix at pos whose z axis is dir (normalised): the y axis is the part of a reference axis at
 * right angles to it (the up axis 0x55e9a0 when dir is between 45 and 135 degrees from up, else the x axis
 * 0x55e990), the x axis their cross product (0x408460). Used for the frame of a contact (0x4763c0). */
void mtxFromDir(const float *pos, const float *dir, float *out)
{
    static const float up[3] = {0.0f, 1.0f, 0.0f}, ax[3] = {1.0f, 0.0f, 0.0f};
    const float *ref;
    float n[3], a[3], l, t0, t1;
    double d, ang, k;
    n[0] = dir[0], n[1] = dir[1], n[2] = dir[2];
    l = (float)sqrt(((double)n[2] * n[2] + (double)n[1] * n[1]) + (double)n[0] * n[0]);
    if (!(l < 1e-06f) && !(fabs((double)l - 1.0f) < 1e-06f)) {
        k = 1.0f / (double)l;
        n[0] = (float)(n[0] * k);
        n[1] = (float)(n[1] * k);
        n[2] = (float)(n[2] * k);
    }
    ang = vecAngle(n, up);
    ref = (ang > 45.0f && ang < 135.0f) ? up : ax;
    d = ((double)ref[2] * n[2] + (double)ref[1] * n[1]) + (double)ref[0] * n[0];
    t0 = (float)(d * n[0]);
    t1 = (float)(n[1] * d);
    a[0] = ref[0] - t0;
    a[1] = ref[1] - t1;
    a[2] = (float)(ref[2] - d * n[2]);
    l = (float)sqrt(((double)a[2] * a[2] + (double)a[1] * a[1]) + (double)a[0] * a[0]);
    if (!(l < 1e-06f) && !(fabs((double)l - 1.0f) < 1e-06f)) {
        k = 1.0f / (double)l;
        a[0] = (float)(a[0] * k);
        a[1] = (float)(a[1] * k);
        a[2] = (float)(a[2] * k);
    }
    l = (float)sqrt(((double)n[2] * n[2] + (double)n[1] * n[1]) + (double)n[0] * n[0]);
    if (!(l < 1e-06f) && !(fabs((double)l - 1.0f) < 1e-06f)) {
        k = 1.0f / (double)l;
        n[0] = (float)(k * n[0]);
        n[1] = (float)(n[1] * k);
        n[2] = (float)(n[2] * k);
    }
    mtxFromAxes(pos, NULL, a, n, out);
}

/* @ 0x408690  the matrix at pos whose z axis is dir flattened into the x / z plane and normalised ((1, 0, 0)
 * 0x55e990 when shorter than 1e-6), the y axis up (0x55e9a0), the x axis their cross product (0x408460) */
void mtxFromPosDirXZ(const float *pos, const float *dir, float *out)
{
    static const float up[3] = {0.0f, 1.0f, 0.0f};
    float d[3], len;
    double l, k;
    d[0] = dir[0], d[1] = 0.0f, d[2] = dir[2];
    l = sqrt((double)d[2] * d[2] + (double)d[0] * d[0]);
    len = (float)l;
    if (l < 1e-06f) {
        d[0] = 1.0f, d[1] = 0.0f, d[2] = 0.0f;
    } else if (!(fabs((double)len - 1.0f) < 1e-06f)) {
        k = 1.0f / (double)len;
        d[0] = (float)(d[0] * k);
        d[2] = (float)(d[2] * k);
    }
    mtxFromAxes(pos, NULL, up, d, out);
}

/* @ 0x407200  the lengths of the three axis rows */
static void mtxRowScales(const float *m, float *s)
{
    int r;
    for (r = 0; r < 3; r++)
        s[r] = (float)sqrt(((double)m[r * 4] * m[r * 4] + (double)m[r * 4 + 1] * m[r * 4 + 1]) +
                           (double)m[r * 4 + 2] * m[r * 4 + 2]);
}

/* @ 0x407370  out = m with its rows' scales (s; 0.001 for one below 1e-6) divided out */
static void mtxUnscale(const float *m, float *s, float *out)
{
    int r;
    mtxRowScales(m, s);
    for (r = 0; r < 3; r++)
        if (fabs(s[r]) < 1e-06f)
            s[r] = 0.001f;
    memcpy(out, m, 16 * sizeof(float));
    mtxScale(out, 1.0f / s[0], 1.0f / s[1], 1.0f / s[2], 1);
}

/* @ 0x408240  the transform between a and b at t: the positions and the rows' scales linear, the rotations (the
 * matrices without their scales) by mtxInterp 0x4080f0; out = S * R * T. (The original also takes both rotations'
 * quaternions, 0x408040, without using them.) Used by the sequences' transitions (0x44bff0). */
void mtxBlend(const float *a, const float *b, float t, float *out)
{
    float va[6], vb[6], v[6], tmp[3], ra[16], rb[16], rot[16];
    int k;
    va[0] = a[12], va[1] = a[13], va[2] = a[14];
    mtxRowScales(a, va + 3);
    mtxUnscale(a, tmp, ra);
    vb[0] = b[12], vb[1] = b[13], vb[2] = b[14];
    mtxRowScales(b, vb + 3);
    mtxUnscale(b, tmp, rb);
    mtxInterp(ra, rb, t, rot);
    mtxTranslate(rot, 0.0f, 0.0f, 0.0f, 0);
    for (k = 0; k < 6; k++)
        v[k] = (float)((double)t * vb[k] + (1.0f - (double)t) * va[k]);
    memcpy(out, g_mtxIdentity, sizeof(g_mtxIdentity));
    mtxTranslate(out, v[0], v[1], v[2], 1);
    mtxApply(out, rot, 1);
    mtxScale(out, v[3], v[4], v[5], 1);
}
