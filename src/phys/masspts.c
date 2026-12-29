/* The engine's mass-point chain library (0x44c9e0 - 0x44e2f0; research\reimpl\wheels_antenna.md 8.4, FINDINGS
 * F-A02): one step 0x44cc10 of a chain of points joined by rigid segments.
 *   1. 0x44cd00  kinematic points: velocity and acceleration from the positions
 *   2. 0x44cdd0  dynamic points: force = mass * gravity (the up vector 0x55e9a0 * -10)
 *   3. 0x44ce80  air drag against the segment (the wind 0x70c998 is zero)
 *   4. 0x44ce10  the owner's force callback 0x713e28
 *   5. 0x44d050 -> 0x44d080  the bending spring towards the rest direction in the previous point's frame
 *   6. 0x44d6b0  damping of the motion against the previous point's frame
 *   7. 0x44dce0 -> 0x44dd80 -> 0x44e160  the segment tensions that keep the lengths (a tridiagonal solve per run of
 *      points between kinematic ones) and the accelerations
 *   8. 0x44d8e0  the new velocities and positions
 *   9. 0x44d970  the segment lengths restored, the velocity along the segment taken from the previous point
 *  10. 0x44e280 -> 0x44e2f0  the points' frames
 * The operand order and the places where a value is rounded to float (stored) or kept wide (left on the x87 stack)
 * follow the disassembly; harness\anttest.c runs the whole step against the original on chains like the antenna's.
 * Interim: the second bending model 0x44d3a0 (point 0 flag 0x80; the game never sets it) is not rebuilt: such a
 * chain gets no bending force. Like the original, steps 3, 5, 6 and 9 read the point before a dynamic point, so
 * point 0 has to be kinematic (the original would read before the arrays; here those steps start at point 1). */
#include <math.h>
#include <string.h>
#include "rc_base.h"
#include "mem.h"
#include "geom.h"
#include "masspts.h"

void mtxMul(const float *a, const float *b, float *out);                /* 0x40c7f0 */
void mtxTranslate(float *m, float x, float y, float z, int mode);       /* 0x40c880 */
int mtxInverse(const float *m, float *out);                             /* 0x40b1f0 (src\phys\rbody.c) */
int mtxRotOnto(const float *a, const float *b, float *out);             /* 0x407620 */
void mtxRotAbout(const float *p, const float *axis, float deg, float *out);    /* 0x4083f0 */
double x87_asin(double x);
double x87_acos(double x);

MPFORCECB g_mpForceCB;              /* 0x713e28 */

static const float s_up[3] = {0.0f, 1.0f, 0.0f};        /* 0x55e9a0 */
static const float s_xAxis[3] = {1.0f, 0.0f, 0.0f};     /* 0x55e990 */
static const float s_zero[3] = {0.0f, 0.0f, 0.0f};      /* 0x70c998 (also the wind) */

/* the length of a float vector as the engine sums it: (z^2 + y^2) + x^2 */
static double length3(const float *v)
{
    return sqrt(((double)v[2] * v[2] + (double)v[1] * v[1]) + (double)v[0] * v[0]);
}

/* the normalisation the engine inlines, given the length still wide: untouched when that is below 1e-6 or when the
 * length as a float is within 1e-6 of 1; the factor 1 / length stays wide. Returns the length as a float. */
static float normaliseBy(float *v, double ld)
{
    float l = (float)ld;
    if (!(ld < 1e-06f) && !(fabs((double)l - 1.0f) < 1e-06f)) {
        double k = (double)1.0f / l;
        v[0] = (float)(k * v[0]), v[1] = (float)(v[1] * k), v[2] = (float)(v[2] * k);
    }
    return l;
}

/* d = p - q with its length: the z difference is still wide in its first product */
static double segment(const float *p, const float *q, float *d)
{
    double dz;
    d[0] = p[0] - q[0];
    d[1] = p[1] - q[1];
    dz = (double)p[2] - q[2];
    d[2] = (float)dz;
    return sqrt((dz * d[2] + (double)d[1] * d[1]) + (double)d[0] * d[0]);
}

/* a point through a matrix (row vector): the three products summed wide, stored, then the translation */
static void xform(const float *p, const float *m, float *out)
{
    int j;
    for (j = 0; j < 3; j++) {
        float t = (float)(((double)m[j] * p[0] + (double)m[4 + j] * p[1]) + (double)m[8 + j] * p[2]);
        out[j] = m[12 + j] + t;
    }
}

/* @ 0x40f6f0 */
static double dot3(const float *a, const float *b)
{
    return ((double)a[2] * b[2] + (double)a[1] * b[1]) + (double)a[0] * b[0];
}

/* @ 0x44dbe0 (0x44c9e0 wraps it in a one-pointer block) */
MPSOLVER *mpCreate(int n)
{
    MPSOLVER *s = (MPSOLVER *)memCalloc(1, sizeof(MPSOLVER));
    size_t m = n > 1 ? (size_t)(n - 1) : 1;
    if (!s)
        return NULL;
    s->n = n;
    s->invMass = (float *)memCalloc((size_t)(n > 0 ? n : 1), sizeof(float));
    s->seg = (float (*)[3])memCalloc(m, sizeof(float) * 3);
    s->lower = (float *)memCalloc(m, sizeof(float));
    s->diag = (float *)memCalloc(m, sizeof(float));
    s->upper = (float *)memCalloc(m, sizeof(float));
    s->rhs = (float *)memCalloc(m, sizeof(float));
    if (!s->invMass || !s->seg || !s->lower || !s->diag || !s->upper || !s->rhs) {
        mpFree(s);
        return NULL;
    }
    return s;
}

/* @ 0x44ca10 */
void mpFree(MPSOLVER *s)
{
    if (!s)
        return;
    memFree(s->invMass);
    memFree(s->seg);
    memFree(s->lower);
    memFree(s->diag);
    memFree(s->upper);
    memFree(s->rhs);
    memFree(s);
}

/* @ 0x44cd00 */
static void mpKinematic(float h, int n, const MPOINT *pts, const MSTATE *a, MSTATE *b)
{
    int i, j;
    for (i = 0; i < n; i++) {
        float d[3];
        double k;
        if (!(pts[i].flags & MPF_KINEMATIC))
            continue;
        for (j = 0; j < 3; j++)
            d[j] = b[i].pos[j] - a[i].pos[j];
        k = (double)1.0f / h;
        for (j = 0; j < 3; j++)
            b[i].vel[j] = (float)(k * d[j]);
        for (j = 0; j < 3; j++)
            d[j] = b[i].vel[j] - a[i].vel[j];
        for (j = 0; j < 3; j++)
            b[i].acc[j] = (float)(k * d[j]);
    }
}

/* @ 0x44cdd0 */
static void mpGravity(const float *g, int n, const MPOINT *pts, MSTATE *b)
{
    int i;
    for (i = 0; i < n; i++)
        if (!(pts[i].flags & MPF_KINEMATIC)) {
            float m = pts[i].mass;
            b[i].force[0] = m * g[0];
            b[i].force[1] = m * g[1];
            b[i].force[2] = m * g[2];
        }
}

/* @ 0x44ce80  air drag: the wind (plus the segment's direction in mode 1) less the point's velocity, by the
 * segment's size and its sine against the flow */
static void mpAir(const float *wind, int mode, int n, const MPOINT *pts, MSTATE *b)
{
    int i;
    for (i = 1; i < n; i++) {
        float d[3], rel[3], len, q;
        double rz, f, c;
        if (pts[i].flags & MPF_KINEMATIC)
            continue;
        len = normaliseBy(d, segment(b[i].pos, b[i - 1].pos, d));
        if (mode == 0) {
            rel[0] = wind[0], rel[1] = wind[1];
            rz = wind[2];
        } else {
            rel[0] = d[0] + wind[0], rel[1] = d[1] + wind[1];
            rz = (double)d[2] + wind[2];
        }
        rel[0] = rel[0] - b[i].vel[0];
        rel[1] = rel[1] - b[i].vel[1];
        rz = rz - b[i].vel[2];
        rel[2] = (float)rz;
        if (fabs((rz * rel[2] + (double)rel[1] * rel[1]) + (double)rel[0] * rel[0]) < 1e-12f)
            continue;
        q = (float)((double)pts[i].volume / len);
        c = vecCosAngle(d, rel);
        f = ((sqrt((double)q) * len) * sqrt(1.0f - c * c)) * pts[i].windFriction;
        b[i].force[0] = (float)(rel[0] * f + b[i].force[0]);
        b[i].force[1] = (float)(rel[1] * f + b[i].force[1]);
        b[i].force[2] = (float)(rel[2] * f + b[i].force[2]);
    }
}

/* @ 0x44ce10 */
static void mpCallback(int n, MPOINT *pts, MSTATE *b)
{
    int i;
    if (!g_mpForceCB)
        return;
    for (i = 0; i < n; i++)
        if (!(pts[i].flags & MPF_KINEMATIC)) {
            float f[3];
            g_mpForceCB(i, n, pts, f);
            b[i].force[0] = f[0] + b[i].force[0];
            b[i].force[1] = f[1] + b[i].force[1];
            b[i].force[2] = f[2] + b[i].force[2];
        }
}

/* @ 0x44ca40  the sine of the angle between two directions (the length of the unit vectors' cross product) */
static double mpSinAngle(const float *a, const float *b)
{
    float u[3] = {a[0], a[1], a[2]}, v[3] = {b[0], b[1], b[2]};
    double x, y, z;
    normaliseBy(u, length3(u));
    normaliseBy(v, length3(v));
    x = (double)v[2] * u[1] - (double)v[1] * u[2];
    y = (double)u[2] * v[0] - (double)v[2] * u[0];
    z = (double)v[1] * u[0] - (double)u[1] * v[0];
    return sqrt((z * z + y * y) + x * x);
}

/* @ 0x44cbb0  the angle between two directions in degrees: from the sine when it is below the cosine, else from
 * the cosine */
double mpAngle(const float *a, const float *b)
{
    float s = (float)mpSinAngle(a, b), c = (float)vecCosAngle(a, b);
    if (s < c)
        return x87_asin(s) * 57.295776f;
    return x87_acos(c) * 57.295776f;
}

/* @ 0x44d080  bending: the segment is pulled towards row 0 of the point's rest frame turned by the previous point's
 * frame, with stiffness * angle / length across the segment; the opposite force on the previous point */
static void mpBend(int n, const MPOINT *pts, MSTATE *b)
{
    int i, j;
    for (i = 1; i < n; i++) {
        float d[3], ref[3], dif[3], t[3], len, f, dp, t1, t2;
        const float *m = b[i - 1].m, *r = pts[i].rest;  /* 0x406640: row 0 of the rest frame */
        double ld, t0;
        if (pts[i].flags & MPF_KINEMATIC)
            continue;
        len = normaliseBy(d, segment(b[i].pos, b[i - 1].pos, d));
        for (j = 0; j < 3; j++)
            ref[j] = (float)(((0.0f + (double)r[0] * m[j]) + (double)r[1] * m[4 + j]) + (double)r[2] * m[8 + j]);
        normaliseBy(ref, sqrt(((double)ref[0] * ref[0] + (double)ref[2] * ref[2]) + (double)ref[1] * ref[1]));
        dif[0] = ref[0] - d[0];
        dif[1] = ref[1] - d[1];
        dif[2] = ref[2] - d[2];
        f = (float)(((mpAngle(ref, d) * 0.017453292f) * pts[i].stiffness) / len);
        dp = (float)dot3(dif, d);
        t[0] = dp * d[0], t[1] = dp * d[1], t[2] = dp * d[2];                                       /* 0x40f6c0 */
        dif[0] = dif[0] - t[0], dif[1] = dif[1] - t[1], dif[2] = dif[2] - t[2];                     /* 0x40f690 */
        ld = length3(dif);
        if (ld < 1e-06f)
            continue;
        normaliseBy(dif, ld);
        t0 = (double)dif[0] * f;
        t1 = dif[1] * f;
        t2 = dif[2] * f;
        b[i].force[0] = (float)(t0 + b[i].force[0]);
        b[i].force[1] = t1 + b[i].force[1];
        b[i].force[2] = t2 + b[i].force[2];
        b[i - 1].force[0] = (float)(b[i - 1].force[0] - t0);
        b[i - 1].force[1] = b[i - 1].force[1] - t1;
        b[i - 1].force[2] = b[i - 1].force[2] - t2;
    }
}

/* @ 0x44d050  the bending model by point 0's flag 0x80 */
static void mpBending(int n, const MPOINT *pts, MSTATE *b)
{
    if (n <= 0)
        return;
    if (pts[0].flags & MPF_BEND2)   /* Interim: 0x44d3a0 is not rebuilt (never used by the game) */
        return;
    mpBend(n, pts, b);
}

/* @ 0x44d6b0  damping: the point's place had it only followed the previous point's frame (a -> b) against where it
 * is; the difference per second and per segment length times the damping, opposite on the previous point */
static void mpDamp(float h, int n, const MPOINT *pts, const MSTATE *a, MSTATE *b)
{
    int i;
    for (i = 1; i < n; i++) {
        float inv[16], e1[3], e[3], L, k, uy, uz, dmp;
        double sx, sy, sz, ux;
        if (pts[i].flags & MPF_KINEMATIC)
            continue;
        sx = (double)b[i].pos[0] - b[i - 1].pos[0];
        sy = (double)b[i].pos[1] - b[i - 1].pos[1];
        sz = (double)b[i].pos[2] - b[i - 1].pos[2];
        L = (float)sqrt((sz * sz + sy * sy) + sx * sx);
        mtxInverse(a[i - 1].m, inv);
        xform(a[i].pos, inv, e1);
        xform(e1, b[i - 1].m, e);
        ux = (double)b[i].pos[0] - e[0];
        uy = b[i].pos[1] - e[1];
        uz = b[i].pos[2] - e[2];
        k = (float)(((double)1.0f / h) / L);
        ux = ux * k;
        uy = uy * k;
        uz = uz * k;
        dmp = -pts[i].damping;
        b[i].force[0] = (float)(dmp * ux + b[i].force[0]);
        b[i].force[1] = uy * dmp + b[i].force[1];
        b[i].force[2] = uz * dmp + b[i].force[2];
        dmp = pts[i].damping;
        b[i - 1].force[0] = (float)(dmp * ux + b[i - 1].force[0]);
        b[i - 1].force[1] = uy * dmp + b[i - 1].force[1];
        b[i - 1].force[2] = uz * dmp + b[i - 1].force[2];
    }
}

/* @ 0x44e160  the tridiagonal system (lower, diag, upper) x = rhs of n rows, solved in place into rhs; 0 on a
 * pivot below 1e-6 */
static int mpTridiag(int n, float *lower, float *diag, float *upper, float *rhs)
{
    int i;
    for (i = 0; i < n - 1; i++) {
        if (fabs(diag[i]) < 1e-06f)
            return 0;
        diag[i + 1] = (float)(diag[i + 1] - ((double)upper[i] * lower[i + 1]) / diag[i]);
        rhs[i + 1] = (float)(rhs[i + 1] - ((double)lower[i + 1] * rhs[i]) / diag[i]);
    }
    for (i = n - 1; i > 0; i--) {
        if (fabs(diag[i]) < 1e-06f)
            return 0;
        rhs[i - 1] = (float)(rhs[i - 1] - ((double)upper[i - 1] * rhs[i]) / diag[i]);
    }
    for (i = 0; i < n; i++) {
        if (fabs(diag[i]) < 1e-06f)
            return 0;
        rhs[i] = rhs[i] / diag[i];
    }
    return 1;
}

/* @ 0x44dd80  a run of n points (kinematic ones only at its ends): the tensions of its n - 1 segments from the
 * condition that the relative acceleration along each segment keeps its length, then the dynamic points'
 * accelerations */
static int mpRun(MPSOLVER *s, int n, const MPOINT *pts, MSTATE *b)
{
    float *im = s->invMass, (*seg)[3] = s->seg, *lower = s->lower, *diag = s->diag, *upper = s->upper,
          *rhs = s->rhs;
    int i;
    if (!im || !seg || !lower || !diag || !upper || !rhs)
        return 0;
    for (i = 0; i < n; i++)
        im[i] = (pts[i].flags & MPF_KINEMATIC) ? 0.0f : 1.0f / pts[i].mass;
    for (i = 0; i < n - 1; i++) {
        seg[i][0] = b[i].pos[0] - b[i + 1].pos[0];
        seg[i][1] = b[i].pos[1] - b[i + 1].pos[1];
        seg[i][2] = b[i].pos[2] - b[i + 1].pos[2];
    }
    for (i = 0; i < n - 2; i++)
        lower[i + 1] = (float)-((((double)seg[i + 1][2] * seg[i][2] + (double)seg[i + 1][0] * seg[i][0]) +
                                 (double)seg[i + 1][1] * seg[i][1]) * im[i + 1]);
    for (i = 0; i < n - 1; i++)
        diag[i] = (float)((((double)seg[i][2] * seg[i][2] + (double)seg[i][1] * seg[i][1]) +
                           (double)seg[i][0] * seg[i][0]) * ((double)im[i + 1] + im[i]));
    for (i = 0; i < n - 2; i++)
        upper[i] = (float)-((((double)seg[i][0] * seg[i + 1][0] + (double)seg[i][2] * seg[i + 1][2]) +
                             (double)seg[i][1] * seg[i + 1][1]) * im[i + 1]);
    for (i = 0; i < n - 1; i++) {
        float a0[3], a1[3], dvz;
        double dx, dy, dz, dvx, dvy;
        if (!(pts[i].flags & MPF_KINEMATIC)) {
            a0[0] = im[i] * b[i].force[0], a0[1] = im[i] * b[i].force[1], a0[2] = im[i] * b[i].force[2];
        } else {
            a0[0] = b[i].acc[0], a0[1] = b[i].acc[1], a0[2] = b[i].acc[2];
        }
        if (!(pts[i + 1].flags & MPF_KINEMATIC)) {
            a1[0] = im[i + 1] * b[i + 1].force[0], a1[1] = im[i + 1] * b[i + 1].force[1];
            a1[2] = im[i + 1] * b[i + 1].force[2];
        } else {
            a1[0] = b[i + 1].acc[0], a1[1] = b[i + 1].acc[1], a1[2] = b[i + 1].acc[2];
        }
        dx = (double)a1[0] - a0[0];
        dy = (double)a1[1] - a0[1];
        dz = (double)a1[2] - a0[2];
        dvx = (double)b[i].vel[0] - b[i + 1].vel[0];
        dvy = (double)b[i].vel[1] - b[i + 1].vel[1];
        dvz = b[i].vel[2] - b[i + 1].vel[2];
        rhs[i] = (float)(((dz * seg[i][2] + dx * seg[i][0]) + dy * seg[i][1]) -
                         (((double)dvz * dvz + dvy * dvy) + dvx * dvx));
    }
    if (!mpTridiag(n - 1, lower, diag, upper, rhs))
        return 0;
    for (i = 0; i < n; i++) {
        float fy, fz, t;
        double fx;
        if (pts[i].flags & MPF_KINEMATIC)
            continue;
        fx = b[i].force[0], fy = b[i].force[1], fz = b[i].force[2];
        if (i > 0) {
            t = -rhs[i - 1];
            fx = (double)t * seg[i - 1][0] + fx;
            fy = t * seg[i - 1][1] + fy;
            fz = t * seg[i - 1][2] + fz;
        }
        if (i < n - 1) {
            t = rhs[i];
            fx = (double)t * seg[i][0] + fx;
            fy = t * seg[i][1] + fy;
            fz = t * seg[i][2] + fz;
        }
        t = im[i];
        b[i].acc[0] = (float)(t * fx);
        b[i].acc[1] = fy * t;
        b[i].acc[2] = fz * t;
    }
    return 1;
}

/* @ 0x44dce0  the runs of the chain: from a point to the next kinematic one (or the end); a segment between two
 * kinematic points needs nothing */
static int mpConstrain(MPSOLVER *s, int n, const MPOINT *pts, MSTATE *b)
{
    int i = 0, j, last = n - 1;
    while (i < last) {
        for (j = i + 1; j < last && !(pts[j].flags & MPF_KINEMATIC); j++)
            ;
        if (!(i == j - 1 && (pts[i].flags & MPF_KINEMATIC) && (pts[j].flags & MPF_KINEMATIC)) &&
            !mpRun(s, j - i + 1, pts + i, b + i))
            return 0;
        i = j;
    }
    return 1;
}

/* @ 0x44d8e0  x.vel = b.vel + h / 2 * b.acc, x.pos = b.pos + h * x.vel (dynOnly: the dynamic points only) */
static void mpIntegrate(float h, int n, const MPOINT *pts, const MSTATE *b, int dynOnly, MSTATE *x)
{
    int i, j;
    for (i = 0; i < n; i++) {
        double hh;
        if (dynOnly && (pts[i].flags & MPF_KINEMATIC))
            continue;
        hh = (double)h * 0.5f;
        for (j = 0; j < 3; j++)
            x[i].vel[j] = (float)(hh * b[i].acc[j] + b[i].vel[j]);
        for (j = 0; j < 3; j++)
            x[i].pos[j] = h * x[i].vel[j] + b[i].pos[j];
    }
}

/* @ 0x44d970  the dynamic points put back at the segment's length (as it is in b) from the previous point, and
 * their velocity along the segment replaced by the previous point's */
static void mpLengths(int n, const MPOINT *pts, const MSTATE *b, MSTATE *x)
{
    int i;
    for (i = 1; i < n; i++) {
        float d[3], par[3], t[3], own, t0, t1, vy, vz;
        double L, bx, by, bz, pv, vx;
        if (pts[i].flags & MPF_KINEMATIC)
            continue;
        normaliseBy(d, segment(x[i].pos, x[i - 1].pos, d));
        bx = (double)b[i].pos[0] - b[i - 1].pos[0];
        by = (double)b[i].pos[1] - b[i - 1].pos[1];
        bz = (double)b[i].pos[2] - b[i - 1].pos[2];
        L = sqrt((bz * bz + by * by) + bx * bx);
        t0 = (float)(d[0] * L);
        t1 = (float)(d[1] * L);
        x[i].pos[0] = t0 + x[i - 1].pos[0];
        x[i].pos[1] = t1 + x[i - 1].pos[1];
        x[i].pos[2] = (float)(L * d[2] + x[i - 1].pos[2]);
        pv = ((double)d[0] * x[i - 1].vel[0] + (double)d[2] * x[i - 1].vel[2]) + (double)d[1] * x[i - 1].vel[1];
        par[0] = (float)(pv * d[0]), par[1] = (float)(d[1] * pv), par[2] = (float)(d[2] * pv);
        own = (float)(((double)d[1] * x[i].vel[1] + (double)d[0] * x[i].vel[0]) + (double)d[2] * x[i].vel[2]);
        t[0] = own * d[0], t[1] = own * d[1], t[2] = own * d[2];                /* 0x40f6c0 */
        vx = (double)x[i].vel[0] - t[0];
        vy = x[i].vel[1] - t[1];
        vz = x[i].vel[2] - t[2];
        x[i].vel[0] = (float)(vx + par[0]);
        x[i].vel[1] = vy + par[1];
        x[i].vel[2] = vz + par[2];
    }
}

/* @ 0x44e2f0  a point's frame: its rest frame turned so that row 0 points from the previous point to it, in the
 * previous point's frame, at the point. Opposite directions: half a turn about the up axis's part perpendicular to
 * the rest direction (the x axis's when that vanishes). */
void mpFrame(const float *prev, const float *rest, const float *pos, float *out)
{
    float inv[16], l[3], ref[3], rot[16], tmp[16], ax[3], t[3], dp;
    double ld, az;
    int j;
    mtxInverse(prev, inv);
    for (j = 0; j < 3; j++) {       /* (each partial sum is stored) */
        float v = inv[j] * pos[0];
        v = inv[4 + j] * pos[1] + v;
        v = inv[8 + j] * pos[2] + v;
        l[j] = inv[12 + j] + v;
    }
    normaliseBy(l, length3(l));
    ref[0] = rest[0], ref[1] = rest[1], ref[2] = rest[2];       /* 0x406640 */
    if (fabs(vecAngle(ref, l) - 180.0f) >= 1e-05f) {
        mtxRotOnto(ref, l, rot);
    } else {
        dp = (float)(((double)ref[2] * s_up[2] + (double)ref[1] * s_up[1]) + (double)s_up[0] * ref[0]);
        t[0] = dp * ref[0], t[1] = dp * ref[1], t[2] = dp * ref[2];             /* 0x40f6c0 */
        ax[0] = s_up[0] - t[0];
        ax[1] = s_up[1] - t[1];
        az = (double)s_up[2] - t[2];
        ax[2] = (float)az;
        ld = sqrt((az * ax[2] + (double)ax[1] * ax[1]) + (double)ax[0] * ax[0]);
        if (ld < 1e-06f) {
            dp = (float)(((double)ref[2] * s_xAxis[2] + (double)ref[1] * s_xAxis[1]) + (double)s_xAxis[0] * ref[0]);
            t[0] = dp * ref[0], t[1] = dp * ref[1], t[2] = dp * ref[2];
            ax[0] = s_xAxis[0] - t[0], ax[1] = s_xAxis[1] - t[1], ax[2] = s_xAxis[2] - t[2];    /* 0x40f690 */
            normaliseBy(ax, length3(ax));
        } else {
            float lf = (float)ld;
            if (!(fabs((double)lf - 1.0f) < 1e-06f)) {
                double k = (double)1.0f / lf;
                ax[0] = (float)(ax[0] * k), ax[1] = (float)(ax[1] * k), ax[2] = (float)(ax[2] * k);
            }
        }
        mtxRotAbout(s_zero, ax, 180.0f, rot);
    }
    mtxMul(rest, rot, tmp);
    mtxMul(tmp, prev, out);
    mtxTranslate(out, pos[0], pos[1], pos[2], 0);
}

/* @ 0x44e280  the frames of a chain: point 0's is the given one at its position, the others follow (0x44e2f0) */
void mpFrames(const float *first, int n, MPOINT *pts, MSTATE *x)
{
    int i;
    if (first != x[0].m)
        memcpy(x[0].m, first, sizeof(x[0].m));
    mtxTranslate(x[0].m, x[0].pos[0], x[0].pos[1], x[0].pos[2], 0);
    for (i = 1; i < n; i++)
        mpFrame(x[i - 1].m, pts[i].rest, x[i].pos, x[i].m);
}

/* @ 0x44cc10 */
int mpStep(MPSOLVER *s, int n, MPOINT *pts, MSTATE *a, MSTATE *b, MSTATE *x, int mode, float h, int unused, float h2)
{
    float g[3], wind[3];
    (void)unused;
    g[0] = s_up[0] * -10.0f;        /* 0x44db50 */
    g[1] = s_up[1] * -10.0f;
    g[2] = s_up[2] * -10.0f;
    wind[0] = s_zero[0], wind[1] = s_zero[1], wind[2] = s_zero[2];     /* 0x44dbb0 */
    mpKinematic(h, n, pts, a, b);
    mpGravity(g, n, pts, b);
    mpAir(wind, mode, n, pts, b);
    mpCallback(n, pts, b);
    mpBending(n, pts, b);
    mpDamp(h, n, pts, a, b);
    mpConstrain(s, n, pts, b);
    mpIntegrate(h2, n, pts, b, 1, x);
    mpLengths(n, pts, b, x);
    mpFrames(x[0].m, n, pts, x);
    return 1;
}
