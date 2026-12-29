/* Rigid bodies (0x474700 - 0x475900): mass properties of simple shapes, the world inverse inertia, momenta,
 * forces, and the body <-> matrix conversions. The matrices are the engine's row-vector 4 x 4 ones (translation in
 * 12 .. 14); "float10" intermediates of the original are doubles here. */
#include <math.h>
#include <string.h>
#include "rbody.h"

void quatToMatrix(const float *q, float *m);                        /* 0x407d40 (quat.c) */
void mtxMul(const float *a, const float *b, float *out);            /* 0x40c7f0 (mtx.c) */

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};    /* 0x55e940 */

/* @ 0x474910  out = the 3 x 3 rows of m times v */
void mat3MulVec(const float *m, const float *v, float *out)
{
    int i, j;
    for (i = 0; i < 3; i++, m += 4) {
        out[i] = 0.0f;
        for (j = 0; j < 3; j++)
            out[i] = m[j] * v[j] + out[i];
    }
}

/* @ 0x474960  out = a b (3 x 3 parts, row stride 4) */
void mat3Mul(const float *a, const float *b, float *out)
{
    int i, j, k;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++) {
            float *o = &out[i * 4 + j];
            *o = 0.0f;
            for (k = 0; k < 3; k++)
                *o = a[i * 4 + k] * b[k * 4 + j] + *o;
        }
}

/* the 3 x 3 part transposed in place (the swaps of 0x474700) */
static void transpose3(float *m)
{
    float t;
    t = m[1], m[1] = m[4], m[4] = t;
    t = m[2], m[2] = m[8], m[8] = t;
    t = m[6], m[6] = m[9], m[9] = t;
}

/* @ 0x474700  the velocities that take the matrix a to b in dt (either output may be NULL): v = (b's origin - a's)
 * x (1 / dt); w from the skew matrix W = ((b^T - a^T) / dt) a (3 x 3 parts; 0x40c7c0, 0x474960): w = (W[2][1],
 * W[0][2], W[1][0]). dt below 1e-6: both 0. (x87: 1 / dt and the differences stay wide for v; the matrix
 * difference and its quotients are stored as floats.) */
void rbVelFromMatrices(const float *a, const float *b, float dt, float *vel, float *omega)
{
    if (!(dt >= 1e-6f)) {                               /* [0x554380] */
        if (vel)
            vel[0] = vel[1] = vel[2] = 0.0f;            /* 0x70c998 */
        if (omega)
            omega[0] = omega[1] = omega[2] = 0.0f;
        return;
    }
    if (vel) {
        double f = 1.0 / dt;
        vel[0] = (float)(((double)b[12] - a[12]) * f);  /* 0x40cbb0 x 2 */
        vel[1] = (float)(((double)b[13] - a[13]) * f);
        vel[2] = (float)(((double)b[14] - a[14]) * f);
    }
    if (omega) {
        float ta[16], tb[16], d[16], w[16];
        int i, j;
        memcpy(ta, a, sizeof(ta));
        memcpy(tb, b, sizeof(tb));
        transpose3(ta);
        transpose3(tb);
        for (i = 0; i < 16; i++)                        /* 0x40c7c0: tb - ta */
            d[i] = tb[i] - ta[i];
        for (i = 0; i < 3; i++)
            for (j = 0; j < 3; j++)
                d[i * 4 + j] = d[i * 4 + j] / dt;
        mat3Mul(d, a, w);                               /* 0x474960 */
        omega[0] = w[9];
        omega[1] = w[2];
        omega[2] = w[4];
    }
}

/* the rotation of the quaternion and its 3 x 3 transpose (the copies 0x474d30 / 0x474e00 make) */
static void rotPair(const float *q, float *rt, float *r)
{
    float t;
    quatToMatrix(q, rt);
    t = rt[1], rt[1] = rt[4], rt[4] = t;
    t = rt[2], rt[2] = rt[8], rt[8] = t;
    t = rt[6], rt[6] = rt[9], rt[9] = t;
    memcpy(r, rt, 16 * sizeof(float));
    t = r[1], r[1] = r[4], r[4] = t;
    t = r[2], r[2] = r[8], r[8] = t;
    t = r[6], r[6] = r[9], r[9] = t;
}

/* @ 0x474d30  the inertia in the world frame: Rt I R */
void rbInertiaWorld(const RBODY *rb, float *out)
{
    float rt[16], r[16], tmp[16];
    rotPair(rb->quat, rt, r);
    mtxMul(rt, rb->inertia, tmp);
    mtxMul(tmp, r, out);
}

/* @ 0x474e00  the inverse inertia in the world frame: Rt I^-1 R */
void rbUpdateInvInertia(RBODY *rb)
{
    float rt[16], r[16], tmp[16];
    rotPair(rb->quat, rt, r);
    mtxMul(rt, rb->invInertia, tmp);
    mtxMul(tmp, r, rb->invInertiaW);
}

/* @ 0x474ed0  the velocity of the body's point p: v + w x (p - x) */
void rbPointVelocity(const RBODY *rb, const float *p, float *out)
{
    double rx = (double)p[0] - rb->pos[0], ry = (double)p[1] - rb->pos[1], rz = (double)p[2] - rb->pos[2];
    float c0 = (float)(rz * rb->omega[1] - ry * rb->omega[2]), c1 = (float)(rx * rb->omega[2] - rz * rb->omega[0]);
    double c2 = ry * rb->omega[0] - rx * rb->omega[1];  /* (x87: x and y stored, z kept wide) */
    out[0] = (float)((double)c0 + rb->vel[0]);
    out[1] = (float)((double)c1 + rb->vel[1]);
    out[2] = (float)(c2 + rb->vel[2]);
}

/* @ 0x474f70  the body at the matrix: the centre of mass at offset (body frame; NULL: the matrix's origin), the
 * orientation from its rotation */
void rbSetFromMatrix(RBODY *rb, const float *m, const float *offset)
{
    float rot[16];
    int i;
    if (!offset) {
        rb->pos[0] = m[12], rb->pos[1] = m[13], rb->pos[2] = m[14];      /* 0x40cbb0 */
    } else {
        for (i = 0; i < 3; i++) {
            rb->pos[i] = m[i] * offset[0];
            rb->pos[i] = m[4 + i] * offset[1] + rb->pos[i];
            rb->pos[i] = m[8 + i] * offset[2] + rb->pos[i];
            rb->pos[i] = m[12 + i] + rb->pos[i];
        }
    }
    memcpy(rot, m, sizeof(rot));
    rot[12] = rot[13] = rot[14] = 0.0f;                 /* 0x40c880 (set) */
    quatFromMatrix(rot, rb->quat);
}

/* @ 0x475030  the body's matrix: the orientation, the origin = the centre of mass less the offset (body frame) */
void rbGetMatrix(const RBODY *rb, float *m, const float *offset)
{
    float o[3], t[3];
    int i;
    quatToMatrix(rb->quat, m);
    m[12] = rb->pos[0], m[13] = rb->pos[1], m[14] = rb->pos[2];
    o[0] = -offset[0], o[1] = -offset[1], o[2] = -offset[2];
    for (i = 0; i < 3; i++) {                   /* (x87: the first product stored, the next two summed wide) */
        t[i] = (float)((double)m[i] * o[0]);
        t[i] = (float)(((double)t[i] + (double)m[4 + i] * o[1]) + (double)m[8 + i] * o[2]);
        t[i] = (float)((double)m[12 + i] + t[i]);
    }
    m[12] = t[0], m[13] = t[1], m[14] = t[2];
}

/* @ 0x475100  the force and torque of n forces at the points */
void rbSumForces(RBODY *rb, const float *points, int n, const float *forces)
{
    int i;
    rb->force[0] = rb->force[1] = rb->force[2] = 0.0f;  /* (0x70c998: the zero vector) */
    for (i = 0; i < n; i++) {
        rb->force[0] = forces[i * 3] + rb->force[0];
        rb->force[1] = forces[i * 3 + 1] + rb->force[1];
        rb->force[2] = forces[i * 3 + 2] + rb->force[2];
    }
    rb->torque[0] = rb->torque[1] = rb->torque[2] = 0.0f;
    for (i = 0; i < n; i++) {
        const float *p = points + i * 3, *f = forces + i * 3;
        double rx = (double)p[0] - rb->pos[0], ry = (double)p[1] - rb->pos[1], rz = (double)p[2] - rb->pos[2];
        float c0 = (float)(ry * f[2] - rz * f[1]), c1 = (float)(rz * f[0] - rx * f[2]);
        double c2 = rx * f[1] - ry * f[0];      /* (x87: x and y stored, z kept wide) */
        rb->torque[0] = (float)((double)c0 + rb->torque[0]);
        rb->torque[1] = (float)((double)c1 + rb->torque[1]);
        rb->torque[2] = (float)(c2 + rb->torque[2]);
    }
}

/* @ 0x475200 */
double sphereVolume(float r)
{
    return (double)r * r * r * 4.1887903;
}

/* @ 0x475220 */
void sphereMass(float r, float density, float *mass, float *inertia)
{
    *mass = (float)(sphereVolume(r) * density);
    memcpy(inertia, s_ident, sizeof(s_ident));
    inertia[0] = r * *mass * r * 0.4f;
    inertia[5] = r * *mass * r * 0.4f;
    inertia[10] = r * *mass * r * 0.4f;
}

/* @ 0x475290  box (min x y z, max x y z) */
double boxVolume(const float *b)
{
    return ((double)b[3] - b[0]) * ((double)b[4] - b[1]) * ((double)b[5] - b[2]);
}

/* @ 0x4752b0 */
void boxMass(const float *b, float density, float *mass, float *inertia)
{
    double x = (double)b[3] - b[0], y = (double)b[4] - b[1], z = (double)b[5] - b[2];   /* (x87: wide) */
    *mass = (float)(z * y * x * density);
    memcpy(inertia, s_ident, sizeof(s_ident));
    inertia[0] = (float)((y * y + z * z) * *mass * 0.083333336f);
    inertia[5] = (float)((x * x + z * z) * *mass * 0.083333336f);
    inertia[10] = (float)((x * x + y * y) * *mass * 0.083333336f);
}

/* @ 0x475340 */
double cylinderVolume(float r, float h)
{
    return (double)r * r * h * 3.1415927;
}

/* @ 0x475360  (the axis along y) */
void cylinderMass(float r, float h, float density, float *mass, float *inertia)
{
    float s;
    *mass = (float)(cylinderVolume(r, h) * density);
    memcpy(inertia, s_ident, sizeof(s_ident));
    s = r * r * 3.0f + h * h;
    inertia[0] = s * *mass * 0.083333336f;
    inertia[10] = s * *mass * 0.083333336f;
    inertia[5] = r * r * *mass * 0.5f;
}

/* @ 0x4753f0 */
double coneVolume(float r, float h)
{
    return cylinderVolume(r, h) * 0.33333334;
}

/* @ 0x475410 */
void coneMass(float r, float h, float density, float *mass, float *inertia)
{
    float s;
    *mass = (float)(coneVolume(r, h) * density);
    memcpy(inertia, s_ident, sizeof(s_ident));
    s = r * r * 0.15f + h * h * 0.1f;
    inertia[0] = s * *mass;
    inertia[5] = s * *mass;
    inertia[10] = r * r * *mass * 0.3f;
}

/* @ 0x4757a0  the momenta moved by the force and torque over dt, then the velocities */
void rbIntegrateMomentum(RBODY *rb, float dt)
{
    rbUpdateInvInertia(rb);
    rb->P[0] = dt * rb->force[0] + rb->P[0];
    rb->P[1] = dt * rb->force[1] + rb->P[1];
    rb->P[2] = dt * rb->force[2] + rb->P[2];
    rb->L[0] = dt * rb->torque[0] + rb->L[0];
    rb->L[1] = dt * rb->torque[1] + rb->L[1];
    rb->L[2] = dt * rb->torque[2] + rb->L[2];
    rb->vel[0] = rb->invMass * rb->P[0];
    rb->vel[1] = rb->invMass * rb->P[1];
    rb->vel[2] = rb->invMass * rb->P[2];
    mat3MulVec(rb->invInertiaW, rb->L, rb->omega);
}

/* @ 0x475840 */
void rbAddImpulse(RBODY *rb, const float *dP, const float *dL)
{
    rb->P[0] = rb->P[0] + dP[0];
    rb->P[1] = dP[1] + rb->P[1];
    rb->P[2] = dP[2] + rb->P[2];
    rb->L[0] = rb->L[0] + dL[0];
    rb->L[1] = dL[1] + rb->L[1];
    rb->L[2] = dL[2] + rb->L[2];
    rbIntegrateMomentum(rb, 0.0f);
}

/* ---- math of the same family ---- */

/* @ 0x407f10  the quaternion (w, x, y, z) of a rotation matrix (the trace, the root and 0.5 / root stay on the
 * x87 stack: disassembly 0x407f29 - 0x40801d) */
void quatFromMatrix(const float *m, float *q)
{
    float v[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    double tr = (((double)m[10] + m[5]) + m[0]) + 1.0f, s;
    static const int next[3] = {1, 2, 0};
    if (tr <= 0.001f) {
        int i = m[0] < m[5] ? 1 : 0, j, k;
        if (m[i * 5] < m[10])
            i = 2;
        j = next[i];
        k = next[j];
        s = sqrt(((double)m[i * 5] - ((double)m[k * 5] + m[j * 5])) + 1.0f);
        v[i] = (float)(s * 0.5f);
        s = 0.5f / s;
        v[3] = (float)(((double)m[k + j * 4] - m[j + k * 4]) * s);
        v[j] = (float)(((double)m[i + j * 4] + m[j + i * 4]) * s);
        v[k] = (float)(((double)m[i + k * 4] + m[k + i * 4]) * s);
    } else {
        s = sqrt(tr);
        v[3] = (float)(s * 0.5f);
        s = 0.5f / s;
        v[0] = (float)(((double)m[6] - m[9]) * s);
        v[1] = (float)(((double)m[8] - m[2]) * s);
        v[2] = (float)(((double)m[1] - m[4]) * s);
    }
    q[0] = v[3], q[1] = v[0], q[2] = v[1], q[3] = v[2];
}

/* @ 0x40b3f0  the 3 x 3 determinant of rows r0..r2 and columns c0..c2 (element (r, c) at m[r * 4 + c]) */
double mtxMinor3(const float *m, int r0, int r1, int r2, int c0, int c1, int c2)
{
    double a = m[r0 * 4 + c0], b = m[r1 * 4 + c1], c = m[r2 * 4 + c2], d = m[r1 * 4 + c0], e = m[r0 * 4 + c2],
           f = m[r2 * 4 + c1], g = m[r0 * 4 + c1], h = m[r2 * 4 + c0], k = m[r1 * 4 + c2];
    return (((k * g * h + e * f * d + b * a * c) - b * e * h) - g * d * c) - k * a * f;
}

/* @ 0x40b3d0  (the affine determinant: the 3 x 3 part times m[15]) */
double mtxDet(const float *m)
{
    return mtxMinor3(m, 0, 1, 2, 0, 1, 2) * m[15];
}

/* @ 0x40b1f0  the inverse by cofactors; 0 when singular */
int mtxInverse(const float *m, float *out)
{
    static const int rows[4][3] = {{1, 2, 3}, {0, 2, 3}, {0, 1, 3}, {0, 1, 2}};
    double det = mtxDet(m);
    int i, j;
    if (fabs(det) < 1e-12)
        return 0;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            double c = mtxMinor3(m, rows[i][0], rows[i][1], rows[i][2], rows[j][0], rows[j][1], rows[j][2]);
            out[j * 4 + i] = (float)(((i + j) & 1) ? -(c / (float)det) : c / (float)det);
        }
    return 1;
}
