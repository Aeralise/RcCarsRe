/* Contacts between rigid bodies: the contact record (0x98 bytes: +0x3c body A, +0x40 body B or 0, +0x58 A's point,
 * +0x64 B's point / the level's, +0x70 the normal from B towards A), its relative normal velocity (0x4f05d0; between
 * the bodies' centres 0x4f0650), the impulse for a wanted change of it (0x4754a0), its application (0x4756c0; on two
 * bodies 0x4f09b0) and the rounds of impulses (0x4f08c0); the sphere pair test of the class-pair collisions (0x5338b0)
 * and the contact of two cars from their centres of mass (0x534d50).
 * Ported from the disassembly (scripts\disasm.py 0x4754a0 0x4757a0, 0x4f05d0 0x4f06d0, 0x4f08c0 0x4f09b0,
 * 0x5338b0 0x533a00, 0x534d50 0x534e70): values the original keeps on the x87 stack are doubles here, values it
 * stores are floats. Compared with the original in harness\carcolltest.c. */
#include <math.h>
#include <string.h>
#include "carcoll.h"

/* @ 0x5338b0 */
int sphereTouch(const float *a, const float *b, int wide, float *point, float *normal)
{
    double dx = (double)a[0] - b[0], dy = (double)a[1] - b[1], dz = (double)a[2] - b[2];
    double len = sqrt((dz * dz + dy * dy) + dx * dx), sum = (double)a[3] + b[3];
    float l;
    if (wide)
        sum = sum * 1.1f;                       /* [0x554518] */
    if (sum < len)
        return 0;
    normal[0] = (float)dx;
    normal[1] = (float)((double)a[1] - b[1]);
    dz = (double)a[2] - b[2];
    normal[2] = (float)dz;
    l = (float)sqrt((dz * dz + (double)normal[1] * normal[1]) + (double)normal[0] * normal[0]);
    if (l < 1e-6f) {
        point[0] = a[0], point[1] = a[1], point[2] = a[2];
        normal[0] = 0.0f, normal[1] = 1.0f, normal[2] = 0.0f;       /* 0x55e9a0 */
        return 1;
    }
    if (fabs((double)l - 1.0f) >= 1e-6f) {
        double k = 1.0f / (double)l;
        normal[0] = (float)(k * normal[0]);
        normal[1] = (float)(k * normal[1]);
        normal[2] = (float)(k * normal[2]);
    }
    point[0] = (float)(((double)a[0] + b[0]) * 0.5f);
    point[1] = (float)(((double)a[1] + b[1]) * 0.5f);
    point[2] = (float)(((double)b[2] + a[2]) * 0.5f);
    return 1;
}

/* @ 0x534d50 */
void contactFromCentres(const float *a, const float *b, CARCONTACT *ct)
{
    float *n = ct->normal, l;
    n[0] = a[0] - b[0];
    n[1] = a[1] - b[1];
    n[2] = a[2] - b[2];
    l = (float)sqrt(((double)n[2] * n[2] + (double)n[1] * n[1]) + (double)n[0] * n[0]);
    if (l < 1e-6f) {
        n[0] = 1.0f, n[1] = 0.0f, n[2] = 0.0f;                      /* 0x55e990 */
        memcpy(ct->hit, a, 12);
        memcpy(ct->point, a, 12);
        return;
    }
    if (fabs((double)l - 1.0f) >= 1e-6f) {
        double k = 1.0f / (double)l;
        n[0] = (float)(k * n[0]);
        n[1] = (float)(k * n[1]);
        n[2] = (float)(k * n[2]);
    }
    ct->point[0] = (float)(((double)a[0] + b[0]) * 0.5f);
    ct->point[1] = (float)(((double)a[1] + b[1]) * 0.5f);
    ct->point[2] = (float)(((double)b[2] + a[2]) * 0.5f);
    memcpy(ct->hit, ct->point, 12);
}

/* @ 0x4f05d0  the normal velocity of A's point (+0x58), less that of B's point (+0x64) */
double contactRelVel(const CARCONTACT *ct)
{
    const float *n = ct->normal;
    float v[3], vn;
    rbPointVelocity(ct->bodyA, ct->point, v);
    vn = (float)(((double)v[2] * n[2] + (double)v[1] * n[1]) + (double)v[0] * n[0]);
    if (!ct->bodyB)
        return vn;
    rbPointVelocity(ct->bodyB, ct->hit, v);
    return (double)vn - (((double)v[2] * n[2] + (double)v[1] * n[1]) + (double)v[0] * n[0]);
}

/* @ 0x4f0650  the bodies' own velocities along the normal, A's less B's; a separation slower than 1 counts as 0;
 * 0 without a second body */
double contactRelVelCentres(const CARCONTACT *ct)
{
    const float *n = ct->normal, *va, *vb;
    double vn;
    if (!ct->bodyB)
        return 0.0;
    va = ct->bodyA->vel, vb = ct->bodyB->vel;
    vn = (((double)n[2] * va[2] + (double)n[1] * va[1]) + (double)n[0] * va[0]) -
         (((double)n[2] * vb[2] + (double)n[1] * vb[1]) + (double)n[0] * vb[0]);
    if (vn > 0.0f && vn < 1.0f)
        vn = 0.0;
    return vn;
}

/* the denominator's part of one body: n . ((I^-1 (r x n)) x r) + 1 / m, r = p - the centre of mass (left on the
 * x87 stack by the original) */
static double impulseDen(RBODY *b, const float *p, const float *n)
{
    float r[3], rn[3], t[3];
    r[0] = p[0] - b->pos[0];
    r[1] = p[1] - b->pos[1];
    r[2] = p[2] - b->pos[2];
    rn[0] = (float)((double)r[1] * n[2] - (double)r[2] * n[1]);
    rn[1] = (float)((double)r[2] * n[0] - (double)r[0] * n[2]);
    rn[2] = (float)((double)r[0] * n[1] - (double)r[1] * n[0]);
    rbUpdateInvInertia(b);                      /* 0x474e00 */
    mat3MulVec(b->invInertiaW, rn, t);          /* 0x474910 */
    return ((((double)r[1] * t[0] - (double)t[1] * r[0]) * n[2] +
             ((double)t[2] * r[0] - (double)r[2] * t[0]) * n[1]) +
            ((double)t[1] * r[2] - (double)t[2] * r[1]) * n[0]) + b->invMass;
}

/* @ 0x4754a0  the impulse along the normal that changes the contact's relative normal velocity by dv (0 when the
 * denominator is under 1e-6). A's part is stored as a float; B's stays on the stack and A's is added to it
 * (0x47565a - 0x475661). */
void contactImpulse(const CARCONTACT *ct, float dv, float *J)
{
    const float *n = ct->normal;
    float den = (float)impulseDen(ct->bodyA, ct->point, n);
    double k;
    if (ct->bodyB)
        den = (float)(impulseDen(ct->bodyB, ct->hit, n) + den);
    if (fabs((double)den) < 1e-6f) {
        J[0] = J[1] = J[2] = 0.0f;              /* 0x70c998 */
        return;
    }
    k = (double)dv / den;
    J[0] = (float)(k * n[0]);
    J[1] = (float)(k * n[1]);
    J[2] = (float)(k * n[2]);
}

/* @ 0x4756c0  the impulse on body A at its point: P += J, L += r x J, then the velocities (0x4757a0 with dt 0) */
void contactApply(const CARCONTACT *ct, const float *J)
{
    RBODY *b = ct->bodyA;
    double r0 = (double)ct->point[0] - b->pos[0], r1 = (double)ct->point[1] - b->pos[1],
           r2 = (double)ct->point[2] - b->pos[2];
    float j0 = J[0], j1 = J[1], j2 = J[2];
    float l0 = (float)(j2 * r1 - j1 * r2), l1 = (float)(r2 * j0 - j2 * r0);
    double l2 = r0 * j1 - r1 * j0;
    b->P[0] = j0 + b->P[0];
    b->P[1] = j1 + b->P[1];
    b->P[2] = j2 + b->P[2];
    b->L[0] = l0 + b->L[0];
    b->L[1] = l1 + b->L[1];
    b->L[2] = (float)(l2 + b->L[2]);
    rbIntegrateMomentum(b, 0.0f);
}

/* @ 0x4f09b0  the impulse for dv on body A, and with a second body its opposite on that one: through a copy of
 * the record with the bodies swapped, so at the record's +0x58 point too (not +0x64). out (when given and with a
 * second body): the impulse. */
void contactPush(const CARCONTACT *ct, float dv, float *out)
{
    float J[3], N[3];
    CARCONTACT sw;
    contactImpulse(ct, dv, J);
    if (!ct->bodyB) {
        contactApply(ct, J);
        return;
    }
    if (out)
        out[0] = J[0], out[1] = J[1], out[2] = J[2];
    contactApply(ct, J);
    N[0] = -J[0], N[1] = -J[1], N[2] = -J[2];
    sw = *ct;
    sw.bodyA = ct->bodyB;
    sw.bodyB = ct->bodyA;
    contactApply(&sw, N);
}

/* @ 0x4f08c0  up to 10 rounds over the contacts, as long as one of them had a relative normal velocity (mode 0:
 * 0x4f05d0, else 0x4f0650) of 0.02 or less. Such a contact is pushed (0x4f09b0) by max(0, 0.05 - vn), or with a
 * second body by max(0.2, -2 vn); a contact with a second body is also pushed (by 0.2) in the first round when it
 * separates faster than 0.02. 1 when a round found nothing to do, 0 after 10 rounds. */
int contactSolve(int n, const CARCONTACT *ct, int mode, float *out)
{
    int again = 1, round = 0, i;
    if (n < 1)
        return 1;
    for (;;) {
        if (!again)
            return round < 10 ? 1 : 0;
        again = 0;
        for (i = 0; i < n; i++) {
            const CARCONTACT *c = &ct[i];
            double vn = mode ? contactRelVelCentres(c) : contactRelVel(c);
            float dv;
            if (vn <= 0.02f) {
                again = 1;
                if (c->bodyB) {
                    double d = vn * -2.0f;
                    dv = (float)d;
                    if (d < 0.2f)
                        dv = 0.2f;
                } else {
                    double d = 0.05f - vn;
                    dv = (float)d;
                    if (d < 0.0f)
                        dv = 0.0f;
                }
            } else if (round <= 0 && c->bodyB) {
                double d = vn * -2.0f;
                dv = (float)d;
                if (d < 0.2f)
                    dv = 0.2f;
            } else
                continue;
            contactPush(c, dv, out);
        }
        if (++round >= 10)
            return 0;
    }
}
