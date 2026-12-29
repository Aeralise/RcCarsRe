/* The contact response with friction of the dynamic objects (0x475c80 and its family 0x4758b0, 0x475a40, 0x475c30,
 * 0x4763c0, 0x476420, 0x476800, 0x476840, 0x4768d0, 0x476900, 0x476970), called by the Stone's tick for each level
 * contact that closes (0x50e980): 0x475c80(contact, 0.05, coeffFrict, coeffHookNorm, dt).
 *
 * The velocity of the body's contact point is followed in the contact's frame (0x4763c0: z = the normal) while
 * the normal impulse grows: u' = K d, d = (-frict ux / |uxy|, -frict uy / |uxy|, 1) (0x476840), K = 1 / m - [r] W
 * [r] (0x476420; W the world inverse inertia in that frame, r the point from the centre of mass).
 *  - a contact slower than the given speed (0x4758b0): no integration; the normal speed becomes -hook x itself (at
 *    least that speed), a small sliding stops or is put to 0.01 along the sliding direction, a larger one loses
 *    10 x frict x dt.
 *  - else three parts, each in up to 1000 steps: the compression (the normal speed from its value to 0 in steps of
 *    a thousandth of it; the work of the normal impulse is summed, +0x10), a part that runs while the normal speed
 *    is no more than 0.0005, and the restitution (steps of a thousandth of -hook x that work in the work itself,
 *    +0x14). A sliding that turns round or a singular step ends the integration: the rest is closed in one step,
 *    sticking (0x476900, when 0x475c30 says the friction holds) or sliding in the direction of 0x475a40 (0x476970).
 *  - at the end the normal speed is at least the given speed, and the impulse K^-1 (u - u0) is applied (0x4756c0).
 *
 * Ported from the disassembly (scripts\disasm.py 0x4758b0 0x476b94): values the original keeps on the x87 stack are
 * doubles here, values it stores are floats. Compared with the original in harness\fricttest.c.
 * Where the original leaves stack memory unset (the 4 x 4 temporaries outside their 3 x 3 parts, the roots not
 * written by the solvers, the contact frame's inverse when it is singular) the rebuild has zeros. */
#include <math.h>
#include <string.h>
#include "geom.h"
#include "carcoll.h"
#include "polyroot.h"
#include "rbfrict.h"

double x87_sin(double x);
double x87_cos(double x);
double x87_tan(double x);
void quatToMatrix(const float *q, float *m);                        /* 0x407d40 */
void mtxSub(const float *a, const float *b, float *out);            /* 0x40c7c0 */

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};    /* 0x55e940 */

/* (d . row 2 of K), (d . row 0), (d . row 1): the sums as the original orders them */
#define DEN(s, d) (((double)(s)->k[8] * (d)[2] + (double)(s)->k[7] * (d)[1]) + (double)(s)->k[6] * (d)[0])
#define NUM0(s, d) (((double)(s)->k[2] * (d)[2] + (double)(s)->k[1] * (d)[1]) + (double)(s)->k[0] * (d)[0])
#define NUM1(s, d) (((double)(s)->k[5] * (d)[2] + (double)(s)->k[4] * (d)[1]) + (double)(s)->k[3] * (d)[0])

/* out = v m for the 3 x 3 part of a row-vector matrix (the loops of 0x476420 / 0x475c80: the first product is
 * stored, the other two are summed wide) */
static void rowMul(const float *v, const float *m, float *out)
{
    int i;
    for (i = 0; i < 3; i++) {
        out[i] = m[i] * v[0];
        out[i] = (float)(((double)out[i] + (double)m[4 + i] * v[1]) + (double)m[8 + i] * v[2]);
    }
}

static void transpose3(const float *m, float *out)
{
    float t;
    memcpy(out, m, 16 * sizeof(float));
    t = out[1], out[1] = out[4], out[4] = t;
    t = out[2], out[2] = out[8], out[8] = t;
    t = out[6], out[6] = out[9], out[9] = t;
}

/* @ 0x476800  the cross product matrix of v (only these nine elements are written) */
static void crossMatrix(const float *v, float *out)
{
    out[0] = 0.0f;
    out[5] = 0.0f;
    out[10] = 0.0f;
    out[1] = -v[2];
    out[4] = v[2];
    out[2] = v[1];
    out[8] = -v[1];
    out[6] = -v[0];
    out[9] = v[0];
}

/* @ 0x4763c0  the contact's frame (0x408760 at the body's point +0x58 along the normal +0x70) and its inverse */
void contactFrame(const CARCONTACT *ct, float *m, float *inv)
{
    float p[3], n[3];
    memcpy(p, ct->point, 12);
    memcpy(n, ct->normal, 12);
    mtxFromDir(p, n, m);
    mtxInverse(m, inv);
}

/* @ 0x476420  the record's start: the point's velocity and place in the contact's frame, K and its inverse */
void frictInit(const CARCONTACT *ct, FRICT *s)
{
    RBODY *b = ct->bodyA;
    float A[16], B[16], M[16], Minv[16], Mt[16], Q[16], Qt[16], T1[16], T2[16], T3[16], T5[16], X[16], r[3], v[3],
          rl[3];
    memcpy(A, s_ident, sizeof(A));
    memcpy(B, s_ident, sizeof(B));
    if (!b)
        return;
    memset(Minv, 0, sizeof(Minv));
    memset(T1, 0, sizeof(T1));
    memset(T2, 0, sizeof(T2));
    memset(T3, 0, sizeof(T3));
    memset(T5, 0, sizeof(T5));
    memset(X, 0, sizeof(X));
    contactFrame(ct, M, Minv);
    r[0] = ct->point[0] - b->pos[0];
    r[1] = ct->point[1] - b->pos[1];
    r[2] = ct->point[2] - b->pos[2];
    rbPointVelocity(b, ct->point, v);
    rowMul(v, Minv, s->u);
    rowMul(r, Minv, rl);
    memcpy(s->r, rl, 12);
    transpose3(M, Mt);
    quatToMatrix(b->quat, Q);
    transpose3(Q, Qt);
    mat3Mul(M, Qt, T1);
    mat3Mul(Q, Mt, T2);
    mat3Mul(T1, b->invInertia, T3);
    mat3Mul(T3, T2, s->iw);
    A[0] = b->invMass * A[0];
    A[5] = b->invMass * A[5];
    A[10] = b->invMass * A[10];
    crossMatrix(rl, X);
    mat3Mul(X, s->iw, T5);
    mat3Mul(T5, X, B);
    mtxSub(A, B, s->K);
    s->K[15] = 1.0f;
    mtxInverse(s->K, s->Kinv);
    /* (the original multiplies K by its inverse here and drops the result) */
    s->k[0] = s->K[0], s->k[1] = s->K[1], s->k[2] = s->K[2];
    s->k[3] = s->K[4], s->k[4] = s->K[5], s->k[5] = s->K[6];
    s->k[6] = s->K[8], s->k[7] = s->K[9], s->k[8] = s->K[10];
}

/* @ 0x475c30  1 when the friction can hold the point: (K^-1 zz frict)^2 > K^-1 xz ^2 + K^-1 yz ^2 */
int frictSticks(const FRICT *s)
{
    double a = s->Kinv[2], b = s->Kinv[6], c = s->frict, d = s->Kinv[10];
    return ((d * d) * c) * c > b * b + a * a;
}

/* @ 0x475a40  the direction a held point starts to slide in: the roots t of a cubic / quartic in K's elements and
 * frict (0x40bea0 / 0x40c180) give (cos, sin) = ((1 - t^2) / (1 + t^2), 2 t / (1 + t^2)); when exactly one of them
 * passes the sign test it is written to sn / cs (both must be given) and 2 tan(t) is returned, else 0. */
double frictSlideAngle(const FRICT *s, float *sn, float *cs)
{
    float a = s->K[0], b = s->K[5], c = s->K[1], d = s->K[2], e = s->K[6], mu = s->frict, Zf;
    float root[4] = {0.0f, 0.0f, 0.0f, 0.0f}, sins[4], coss[4];
    double X = ((double)a - b) * mu, Y = (double)mu * c, Z = Y + e;
    int n, i, cnt = 0, pick = -1;
    Zf = (float)Z;
    if (fabs(Z) < 1e-06f)
        n = polyCubic((float)((X + d) * 2.0), (float)(Y * -6.0f), (float)(((double)d - X) * 2.0), (float)(Y - e),
                      &root[0], &root[1], &root[2]);
    else
        n = polyQuartic((float)(((X + d) * 2.0) / Zf), (float)((Y * -6.0f) / Zf),
                        (float)((((double)d - X) * 2.0) / Zf), (float)((Y - e) / Zf), &root[0], &root[1], &root[2],
                        &root[3]);
    for (i = 0; i < n; i++) {
        double t = root[i], C = (1.0f - t * t) / (t * t + 1.0f), S = (t + t) / (t * t + 1.0f), G;
        coss[i] = (float)C;
        sins[i] = (float)S;
        G = ((S * e) - ((((S * C) * c) * 2.0 + (S * S) * b) + (C * C) * a) * mu) + C * d;
        if (G > 0.0f) {
            cnt++;
            pick = i;
        }
    }
    if (cnt != 1)
        return 0.0;
    if (sn && cs) {
        *sn = sins[pick];
        *cs = coss[pick];
    }
    return x87_tan(root[pick]) * 2.0;
}

/* @ 0x4758b0  a contact whose normal speed is no more than minv is answered without the integration (1), see the
 * file header; 0: integrate */
int frictStart(FRICT *s, float minv, float dt)
{
    float lim, sn, cs, v[2], l;
    double t, len, m;
    if (fabs((double)s->u[2]) > minv)
        return 0;
    t = -((double)s->hook * s->u[2]);
    s->u[2] = (float)t;
    if (t < minv)
        s->u[2] = minv;
    lim = (float)(((double)dt * s->frict) * 10.0f);
    len = sqrt((double)s->u[1] * s->u[1] + (double)s->u[0] * s->u[0]);
    if (len < lim) {
        if (frictSticks(s)) {
            s->u[0] = 0.0f;
            s->u[1] = 0.0f;
            return 1;
        }
        sn = lim;                       /* (the argument slots the original passes: kept when no root is found) */
        cs = minv;
        frictSlideAngle(s, &sn, &cs);
        s->u[0] = (float)(cs * 0.01f);
        s->u[1] = (float)(sn * 0.01f);
        return 1;
    }
    v[0] = s->u[0];
    v[1] = s->u[1];
    l = (float)sqrt((double)v[1] * v[1] + (double)v[0] * v[0]);
    if (!(l < 1e-06f) && !(fabs((double)l - 1.0f) < 1e-06f)) {
        double k = 1.0f / (double)l;
        v[0] = (float)(v[0] * k);
        v[1] = (float)(v[1] * k);
    }
    m = -(double)lim;
    s->u[0] = (float)(m * v[0] + s->u[0]);
    s->u[1] = (float)(v[1] * m + s->u[1]);
    s->u[2] = (float)(m * 0.0f + s->u[2]);
    return 1;
}

/* @ 0x476840  the impulse's direction in the contact's frame: 1 along the normal, frict against the sliding v
 * (0 when it is slower than 0.0001), or without v against the direction of the angle */
int frictDir(const float *v, float frict, float ang, float *out)
{
    double l;
    out[2] = 0.0f;
    out[1] = 0.0f;
    out[0] = 0.0f;
    if (!v) {
        out[2] = 1.0f;
        out[0] = (float)-(x87_cos(ang) * frict);
        out[1] = (float)-(x87_sin(ang) * frict);
        return 1;
    }
    l = sqrt((double)v[1] * v[1] + (double)v[0] * v[0]);
    if (l < 0.0001f)
        return 0;
    out[0] = (float)-(((double)frict * v[0]) / l);
    out[1] = (float)-(((double)frict * v[1]) / l);
    out[2] = 1.0f;
    return 1;
}

/* @ 0x476900  the rest of the collision with the point held: no sliding; the compression's remaining work, then
 * the normal speed from the work to give back */
static void frictStopStick(FRICT *s)
{
    double kz = s->Kinv[10], a, sum;
    s->u[1] = 0.0f;
    s->u[0] = 0.0f;
    if (s->compress) {
        double un = s->u[2];
        s->u[2] = 0.0f;
        s->work = (float)(((-(un * un)) * kz) * 0.5f + s->work);
    }
    a = s->u[2];
    sum = ((-((double)s->hook * s->work) - s->given) * 2.0) / kz + a * a;
    if (sum < 0.0f)
        sum = 0.0;
    s->u[2] = (float)sqrt(sum);
}

/* @ 0x476970  the rest of the collision with the point sliding in the direction of 0x475a40 */
static void frictStopSlide(FRICT *s)
{
    float d[3], ang = (float)frictSlideAngle(s, NULL, NULL);
    double den, A0, G;
    frictDir(NULL, s->frict, ang, d);
    if (s->compress) {
        den = DEN(s, d);
        if (fabs(den) > 1e-06f)
            s->u[0] = (float)((NUM0(s, d) / den) * -(double)s->u[2] + s->u[0]);
        den = DEN(s, d);
        if (fabs(den) > 1e-06f)
            s->u[1] = (float)((NUM1(s, d) / den) * -(double)s->u[2] + s->u[1]);
        den = DEN(s, d);
        den = den + den;
        if (fabs(den) > 1e-06f) {
            double un = s->u[2];
            s->work = (float)((-(un * un)) / den + s->work);
        }
        s->u[2] = 0.0f;
    }
    A0 = s->u[2];
    den = DEN(s, d);
    G = (den * (-((double)s->hook * s->work) - s->given)) * 2.0 + A0 * A0;
    if (G > 0.0f)
        s->u[2] = (float)sqrt(G);
    den = DEN(s, d);
    if (fabs(den) > 1e-06f)
        s->u[0] = (float)((NUM0(s, d) / den) * ((double)s->u[2] - A0) + s->u[0]);
    den = DEN(s, d);
    if (fabs(den) > 1e-06f)
        s->u[1] = (float)((NUM1(s, d) / den) * ((double)s->u[2] - A0) + s->u[1]);
}

/* @ 0x4768d0 */
void frictStop(FRICT *s)
{
    if (frictSticks(s))
        frictStopStick(s);
    else
        frictStopSlide(s);
}

/* the sliding after a step against the one before it: a component that changed its sign is put to 0; 1 (both
 * 0) when both did */
static int slideTurned(FRICT *s, const float *old)
{
    double a = (double)old[0] * s->u[0];
    if (a < 0.0f && (double)old[1] * s->u[1] < 0.0f) {
        s->u[0] = 0.0f;
        s->u[1] = 0.0f;
        return 1;
    }
    if (a < 0.0f)
        s->u[0] = 0.0f;
    if ((double)old[1] * s->u[1] < 0.0f)
        s->u[1] = 0.0f;
    return 0;
}

/* @ 0x475c80  see the file header. minv: the least normal speed afterwards (and the limit of a slow contact) */
void contactRespond(const CARCONTACT *ct, float minv, float frict, float hook, float dt)
{
    FRICT s;
    float u0[3], d[3], old[3], du[3], j[3], J[3], M[16], Minv[16], h, vEnd;
    double den, y, t;
    int i, n;
    memset(&s, 0, sizeof(s));
    s.compress = 1;
    s.frict = frict;
    s.hook = hook;
    frictInit(ct, &s);
    memcpy(u0, s.u, 12);
    if (frictStart(&s, minv, dt))
        goto done;
    h = (float)(fabs((double)s.u[2]) * 0.001f);
    for (i = 0; i < 1000; i++) {                /* the compression */
        if (!frictDir(s.u, frict, 0.0f, d)) {
            s.stop = 1;
            break;
        }
        den = DEN(&s, d);
        if (fabs(den) < 0.0001f) {
            s.stop = 1;
            break;
        }
        memcpy(old, s.u, 12);
        s.u[0] = (float)((NUM0(&s, d) * h) / den + s.u[0]);
        s.u[1] = (float)((NUM1(&s, d) * h) / den + s.u[1]);
        s.work = (float)(((double)s.u[2] * h) / den + s.work);
        s.u[2] = s.u[2] + h;
        if (slideTurned(&s, old)) {
            s.stop = 1;
            break;
        }
    }
    if (s.stop)
        goto stop;
    y = (((double)s.K[10] - sqrt((double)s.K[9] * s.K[9] + (double)s.K[8] * s.K[8]) * s.frict) *
         -((double)s.work * s.hook)) * 2.0;
    s.compress = 0;
    s.restore = 1;
    if (y < 1e-06f)
        y = 0.0;
    y = sqrt(y);
    vEnd = (float)y;
    if (y < h)
        goto done;
    n = (int)((double)vEnd / h + 0.5f);
    for (i = 0; i < n; i++) {
        if (!frictDir(s.u, frict, 0.0f, d)) {
            s.stop = 1;
            goto stop;
        }
        den = DEN(&s, d);
        if (fabs(den) < 0.0001f) {
            s.stop = 1;
            goto stop;
        }
        memcpy(old, s.u, 12);
        s.u[0] = (float)((NUM0(&s, d) * h) / den + s.u[0]);
        s.u[1] = (float)((NUM1(&s, d) * h) / den + s.u[1]);
        t = (double)s.u[2] + h;
        s.u[2] = (float)t;
        if (t > 0.0005f)
            break;
        if (s.u[2] > vEnd)
            goto done;
        if (slideTurned(&s, old)) {
            s.stop = 1;
            goto stop;
        }
    }
    if (s.stop)
        goto stop;
    y = -((double)s.work * s.hook);             /* the restitution */
    s.release = 1;
    s.restore = 0;
    n = 1000;
    if (y < 0.0f)
        n = 0;
    else
        h = (float)(y * 0.001f);
    for (i = 0; i < n; i++) {
        if (!frictDir(s.u, frict, 0.0f, d) || fabs((double)s.u[2]) < 0.0001f) {
            s.stop = 1;
            goto stop;
        }
        memcpy(old, s.u, 12);
        s.u[0] = (float)((NUM0(&s, d) * h) / s.u[2] + s.u[0]);
        s.u[1] = (float)((NUM1(&s, d) * h) / s.u[2] + s.u[1]);
        s.u[2] = (float)((DEN(&s, d) * h) / s.u[2] + s.u[2]);
        s.given = s.given + h;
        if (slideTurned(&s, old)) {
            s.stop = 1;
            goto stop;
        }
    }
    if (!s.stop)
        goto done;
stop:
    frictStop(&s);
done:
    if (s.u[2] < minv)
        s.u[2] = minv;
    memset(Minv, 0, sizeof(Minv));
    contactFrame(ct, M, Minv);
    /* (the original turns u into the world frame here and drops the result, then makes the frame again) */
    du[0] = s.u[0] - u0[0];
    du[1] = s.u[1] - u0[1];
    du[2] = s.u[2] - u0[2];
    mat3MulVec(s.Kinv, du, j);
    rowMul(j, M, J);
    contactApply(ct, J);
    /* (and it asks for the point's new velocity, 0x474ed0, without using it) */
}
