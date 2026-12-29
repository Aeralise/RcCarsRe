/* Car-car contact tests against the mapped original (src\phys\carcoll.c): the sphere pair test 0x5338b0 (with the
 * game flag 0x149a710 & 0x200 clear and set), the centre contact 0x534d50, the relative velocities 0x4f05d0 /
 * 0x4f0650, the impulse 0x4754a0, its application on one or two bodies 0x4f09b0 (0x4756c0) and the impulse rounds
 * 0x4f08c0, on random bodies and 0x98-byte contact records (with and without a second body). Floats are compared
 * bit for bit, the whole bodies after each call. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "carcoll.h"

void quatNormalize(float *q);

#ifndef ORIG_PTR
#define ORIG_PTR(type, addr) ((type *)(uintptr_t)(addr))
#endif

static unsigned s_seed = 777;
static float fr(float lo, float hi)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return lo + (hi - lo) * (float)((s_seed >> 8) & 0xffffff) / 16777216.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

static void randBody(RBODY *b)
{
    int i;
    memset(b, 0, sizeof(*b));
    b->mass = fr(0.5f, 2.0f);
    b->invMass = 1.0f / b->mass;
    for (i = 0; i < 3; i++) {
        b->inertia[i * 5] = fr(0.005f, 0.05f);
        b->invInertia[i * 5] = 1.0f / b->inertia[i * 5];
        b->pos[i] = fr(-20.0f, 20.0f);
        b->P[i] = fr(-8.0f, 8.0f);
        b->L[i] = fr(-0.2f, 0.2f);
    }
    b->inertia[15] = b->invInertia[15] = 1.0f;
    for (i = 0; i < 4; i++)
        b->quat[i] = fr(-1.0f, 1.0f);
    quatNormalize(b->quat);
    rbIntegrateMomentum(b, 0.0f);
}

/* the original's record (32-bit pointers at +0x3c / +0x40) of a rebuilt contact with other bodies */
static void rawRecord(unsigned char *raw, const CARCONTACT *ct, RBODY *a, RBODY *b)
{
    memset(raw, 0, 0x98);
    memcpy(raw + 0x3c, &a, 4);
    memcpy(raw + 0x40, &b, 4);
    *(int *)(raw + 0x4c) = 1;
    memcpy(raw + 0x58, ct->point, 12);
    memcpy(raw + 0x64, ct->hit, 12);
    memcpy(raw + 0x70, ct->normal, 12);
}

static void randContact(CARCONTACT *ct, RBODY *a, RBODY *b)
{
    float l;
    int i;
    memset(ct, 0, sizeof(*ct));
    ct->bodyA = a;
    ct->bodyB = b;
    ct->valid = 1;
    for (i = 0; i < 3; i++) {
        ct->point[i] = a->pos[i] + fr(-0.3f, 0.3f);
        ct->hit[i] = b ? b->pos[i] + fr(-0.3f, 0.3f) : ct->point[i];
        ct->normal[i] = fr(-1.0f, 1.0f);
    }
    l = sqrtf(ct->normal[0] * ct->normal[0] + ct->normal[1] * ct->normal[1] + ct->normal[2] * ct->normal[2]);
    if (l > 1e-3f)
        for (i = 0; i < 3; i++)
            ct->normal[i] /= l;
}

typedef int (__cdecl *f_touch)(const float *, const float *, float *, float *);
typedef void (__cdecl *f_centres)(const float *, const float *, void *);
typedef double (__cdecl *f_vn)(void *);
typedef void (__cdecl *f_imp)(void *, float, float *);
typedef void (__cdecl *f_push)(void *, float, float *);
typedef int (__cdecl *f_solve)(int, void *, int, float *);

int test_carcoll(int iters)
{
    long cT = 0, bT = 0, cC = 0, bC = 0, cV = 0, bV = 0, cW = 0, bW = 0, cI = 0, bI = 0, cP = 0, bP = 0, cS = 0,
         bS = 0;
    int fails = 0, it, i;
    unsigned saved = *ORIG_PTR(unsigned, 0x149a710);
    for (it = 0; it < iters; it++) {
        {                                               /* 0x5338b0 */
            float a[4], b[4], p1[3] = {9, 9, 9}, n1[3] = {9, 9, 9}, p2[3] = {9, 9, 9}, n2[3] = {9, 9, 9};
            int wide = it & 1, r1, r2, kind = it % 7;
            for (i = 0; i < 3; i++) {
                a[i] = fr(-30.0f, 30.0f);
                b[i] = a[i] + fr(-0.2f, 0.2f);
            }
            a[3] = fr(0.03f, 0.15f);
            b[3] = fr(0.03f, 0.15f);
            if (kind == 0)
                memcpy(b, a, 12);                       /* coincident centres */
            else if (kind == 1) {                       /* on the limit */
                b[0] = a[0], b[1] = a[1], b[2] = a[2] + a[3] + b[3];
            } else if (kind == 2) {                     /* a unit apart with large radii */
                b[0] = a[0] + 1.0f, b[1] = a[1], b[2] = a[2];
                a[3] = b[3] = 0.6f;
            }
            *ORIG_PTR(unsigned, 0x149a710) = wide ? 0x200u : 0u;
            r1 = ORIG_FN(f_touch, 0x5338b0)(a, b, p1, n1);
            r2 = sphereTouch(a, b, wide, p2, n2);
            cT++;
            if (r1 != r2 || (r1 && (memcmp(p1, p2, 12) || memcmp(n1, n2, 12))))
                bT++;
        }
        {
            RBODY a1, b1, a2, b2;
            CARCONTACT ct;
            unsigned char raw[0x98];
            float pa[3], pb[3], J1[3], J2[3], dv = fr(-1.0f, 6.0f);
            double v1, v2;
            int two = (it % 3) != 0;
            randBody(&a1);
            randBody(&b1);
            if (it % 5 == 0)                            /* near each other, as two cars are */
                for (i = 0; i < 3; i++)
                    b1.pos[i] = a1.pos[i] + fr(-0.3f, 0.3f);
            a2 = a1, b2 = b1;

            memcpy(pa, a1.pos, 12);                     /* 0x534d50 */
            memcpy(pb, b1.pos, 12);
            if (it % 11 == 0)
                memcpy(pb, pa, 12);
            memset(&ct, 0, sizeof(ct));
            memset(raw, 0, sizeof(raw));
            ORIG_FN(f_centres, 0x534d50)(pa, pb, raw);
            contactFromCentres(pa, pb, &ct);
            cC++;
            if (memcmp(raw + 0x58, ct.point, 12) || memcmp(raw + 0x64, ct.hit, 12) ||
                memcmp(raw + 0x70, ct.normal, 12))
                bC++;

            randContact(&ct, &a2, two ? &b2 : NULL);
            if (it % 4 == 0 && two) {                   /* the car-car record: from the centres */
                contactFromCentres(a2.pos, b2.pos, &ct);
            }
            rawRecord(raw, &ct, &a1, two ? &b1 : NULL);

            v1 = ORIG_FN(f_vn, 0x4f05d0)(raw);          /* 0x4f05d0 */
            v2 = contactRelVel(&ct);
            cV++;
            if (memcmp(&v1, &v2, 8))
                bV++;
            v1 = ORIG_FN(f_vn, 0x4f0650)(raw);          /* 0x4f0650 */
            v2 = contactRelVelCentres(&ct);
            cW++;
            if (memcmp(&v1, &v2, 8))
                bW++;

            J1[0] = J1[1] = J1[2] = 9.0f;               /* 0x4754a0 */
            J2[0] = J2[1] = J2[2] = 9.0f;
            ORIG_FN(f_imp, 0x4754a0)(raw, dv, J1);
            contactImpulse(&ct, dv, J2);
            cI++;
            if (memcmp(J1, J2, 12) || memcmp(&a1, &a2, sizeof(a1)) || memcmp(&b1, &b2, sizeof(b1)))
                bI++, a2 = a1, b2 = b1;

            J1[0] = J1[1] = J1[2] = 9.0f;               /* 0x4f09b0 */
            J2[0] = J2[1] = J2[2] = 9.0f;
            ORIG_FN(f_push, 0x4f09b0)(raw, dv, J1);
            contactPush(&ct, dv, J2);
            cP++;
            if (memcmp(J1, J2, 12) || memcmp(&a1, &a2, sizeof(a1)) || memcmp(&b1, &b2, sizeof(b1)))
                bP++, a2 = a1, b2 = b1;
        }
        {                                               /* 0x4f08c0 */
            RBODY a1, b1, a2, b2;
            CARCONTACT ct[3];
            unsigned char raw[3 * 0x98];
            float o1[3] = {9, 9, 9}, o2[3] = {9, 9, 9};
            int n = 1 + it % 3, mode = (it >> 2) & 1, two = (it % 5) != 0, r1, r2;
            randBody(&a1);
            randBody(&b1);
            for (i = 0; i < 3; i++)
                b1.pos[i] = a1.pos[i] + fr(-0.3f, 0.3f);
            a2 = a1, b2 = b1;
            for (i = 0; i < n; i++) {
                randContact(&ct[i], &a2, two ? &b2 : NULL);
                if (two && mode && i == 0)
                    contactFromCentres(a2.pos, b2.pos, &ct[i]);
                rawRecord(raw + i * 0x98, &ct[i], &a1, two ? &b1 : NULL);
            }
            r1 = ORIG_FN(f_solve, 0x4f08c0)(n, raw, mode, (it & 8) ? o1 : NULL);
            r2 = contactSolve(n, ct, mode, (it & 8) ? o2 : NULL);
            cS++;
            if (r1 != r2 || memcmp(o1, o2, 12) || memcmp(&a1, &a2, sizeof(a1)) || memcmp(&b1, &b2, sizeof(b1)))
                bS++;
        }
    }
    *ORIG_PTR(unsigned, 0x149a710) = saved;
    fails += line("sphereTouch", cT, bT);
    fails += line("contactFromCentres", cC, bC);
    fails += line("contactRelVel", cV, bV);
    fails += line("contactRelVelCentres", cW, bW);
    fails += line("contactImpulse", cI, bI);
    fails += line("contactPush", cP, bP);
    fails += line("contactSolve", cS, bS);
    return fails;
}
