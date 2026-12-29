/* The contact response with friction against the mapped original (src\phys\rbfrict.c, src\math\polyroot.c, the
 * contact frame 0x408760 of src\math\mtx.c): the root finders 0x40bdc0 / 0x40bea0 / 0x40c180 on random
 * coefficients of several sizes, 0x408760 on random directions, the record's start 0x476420, its parts 0x475c30,
 * 0x475a40, 0x4758b0, 0x476840, 0x4768d0 and the whole response 0x475c80 on random bodies (a light prop's mass and
 * inertia) and 0x98-byte contact records. Floats are compared bit for bit, the whole body after the response. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "geom.h"
#include "polyroot.h"
#include "rbfrict.h"

void quatNormalize(float *q);

static unsigned s_seed = 4242;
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

static void randBody(RBODY *b, int it)
{
    float sp = (it % 4 == 0) ? 0.02f : 3.0f;    /* every fourth: a slow (resting) contact */
    int i;
    memset(b, 0, sizeof(*b));
    b->mass = fr(0.1f, 1.0f);
    b->invMass = 1.0f / b->mass;
    for (i = 0; i < 3; i++) {
        b->inertia[i * 5] = fr(0.0002f, 0.01f);
        b->invInertia[i * 5] = 1.0f / b->inertia[i * 5];
        b->pos[i] = fr(-20.0f, 20.0f);
        b->P[i] = fr(-sp, sp) * b->mass;
        b->L[i] = (it % 3 == 0) ? 0.0f : fr(-sp, sp) * 0.001f;
    }
    b->inertia[15] = b->invInertia[15] = 1.0f;
    for (i = 0; i < 4; i++)
        b->quat[i] = fr(-1.0f, 1.0f);
    quatNormalize(b->quat);
    rbIntegrateMomentum(b, 0.0f);
}

static void randContact(CARCONTACT *ct, RBODY *a, int it)
{
    float l;
    int i;
    memset(ct, 0, sizeof(*ct));
    ct->bodyA = a;
    ct->valid = 1;
    for (i = 0; i < 3; i++) {
        ct->point[i] = a->pos[i] + fr(-0.1f, 0.1f);
        ct->normal[i] = fr(-1.0f, 1.0f);
    }
    if (it % 5 == 0)                            /* the ground: nearly up */
        ct->normal[0] *= 0.05f, ct->normal[2] *= 0.05f, ct->normal[1] = 1.0f;
    if (it % 17 == 0)                           /* the point under the centre of mass */
        ct->point[0] = a->pos[0], ct->point[2] = a->pos[2];
    l = sqrtf(ct->normal[0] * ct->normal[0] + ct->normal[1] * ct->normal[1] + ct->normal[2] * ct->normal[2]);
    if (l > 1e-3f)
        for (i = 0; i < 3; i++)
            ct->normal[i] /= l;
    memcpy(ct->hit, ct->point, 12);
}

/* the original's record (32-bit pointers at +0x3c / +0x40) of a rebuilt contact with another body */
static void rawRecord(unsigned char *raw, const CARCONTACT *ct, RBODY *a)
{
    memset(raw, 0, 0x98);
    memcpy(raw + 0x3c, &a, 4);
    *(int *)(raw + 0x4c) = 1;
    memcpy(raw + 0x58, ct->point, 12);
    memcpy(raw + 0x64, ct->hit, 12);
    memcpy(raw + 0x70, ct->normal, 12);
}

/* the fields of the work record the original sets (the 4 x 4 matrices: their 3 x 3 parts, and K whole) */
static int sameRecord(const FRICT *a, const FRICT *b, int mats)
{
    int i, j;
    if (memcmp(a, b, offsetof(FRICT, K)))
        return 0;
    if (!mats)
        return 1;
    if (memcmp(a->K, b->K, sizeof(a->K)) || memcmp(a->Kinv, b->Kinv, sizeof(a->Kinv)))
        return 0;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 3; j++)
            if (memcmp(&a->iw[i * 4 + j], &b->iw[i * 4 + j], 4))
                return 0;
    return 1;
}

typedef int (__cdecl *f_quad)(float, float, float, float *, float *);
typedef int (__cdecl *f_cubic)(float, float, float, float, float *, float *, float *);
typedef int (__cdecl *f_quart)(float, float, float, float, float *, float *, float *, float *);
typedef void (__cdecl *f_dir)(const float *, const float *, float *);
typedef void (__cdecl *f_init)(void *, void *);
typedef int (__cdecl *f_rec)(void *);
typedef double (__cdecl *f_angle)(void *, float *, float *);
typedef int (__cdecl *f_start)(void *, float, float);
typedef int (__cdecl *f_fdir)(const float *, float, float, float *);
typedef void (__cdecl *f_resp)(void *, float, float, float, float);

int test_frict(int iters)
{
    long cQ = 0, bQ = 0, cC = 0, bC = 0, cR = 0, bR = 0, cD = 0, bD = 0, cI = 0, bI = 0, cK = 0, bK = 0, cA = 0,
         bA = 0, cS = 0, bS = 0, cF = 0, bF = 0, cE = 0, bE = 0, cP = 0, bP = 0;
    long nq[3] = {0, 0, 0}, nc[4] = {0, 0, 0, 0}, nr[5] = {0, 0, 0, 0, 0}, nStick = 0, nSlow = 0, nAngle = 0;
    int fails = 0, it, i;
    for (it = 0; it < iters; it++) {
        float sc = (it % 3 == 0) ? 1.0f : (it % 3 == 1) ? 30.0f : 0.02f;
        {                                               /* 0x40bdc0 */
            float a = fr(-sc, sc), b = fr(-sc, sc), c = fr(-sc, sc), x1[2] = {9, 9}, x2[2] = {9, 9};
            int n1, n2;
            if (it % 13 == 0)
                a = fr(-2e-05f, 2e-05f);
            if (it % 29 == 0)
                c = b * b / (4.0f * a);                 /* a double root */
            n1 = ORIG_FN(f_quad, 0x40bdc0)(a, b, c, &x1[0], &x1[1]);
            n2 = polyQuadratic(a, b, c, &x2[0], &x2[1]);
            cQ++;
            nq[n1 < 0 || n1 > 2 ? 0 : n1]++;
            if (n1 != n2 || memcmp(x1, x2, sizeof(x1)))
                bQ++;
        }
        {                                               /* 0x40bea0 */
            float a = fr(-sc, sc), b = fr(-sc, sc), c = fr(-sc, sc), d = fr(-sc, sc), x1[3] = {9, 9, 9},
                  x2[3] = {9, 9, 9};
            int n1, n2;
            if (it % 13 == 0)
                a = fr(-2e-05f, 2e-05f);
            if (it % 7 == 0)
                a = 1.0f;
            if (it % 31 == 0)
                c = 0.0f, d = 0.0f;
            n1 = ORIG_FN(f_cubic, 0x40bea0)(a, b, c, d, &x1[0], &x1[1], &x1[2]);
            n2 = polyCubic(a, b, c, d, &x2[0], &x2[1], &x2[2]);
            cC++;
            nc[n1 < 0 || n1 > 3 ? 0 : n1]++;
            if (n1 != n2 || memcmp(x1, x2, sizeof(x1)))
                bC++;
        }
        {                                               /* 0x40c180 */
            float a = fr(-sc, sc), b = fr(-sc, sc), c = fr(-sc, sc), d = fr(-sc, sc), x1[4] = {9, 9, 9, 9},
                  x2[4] = {9, 9, 9, 9};
            int n1, n2;
            if (it % 11 == 0)
                d = 0.0f;
            n1 = ORIG_FN(f_quart, 0x40c180)(a, b, c, d, &x1[0], &x1[1], &x1[2], &x1[3]);
            n2 = polyQuartic(a, b, c, d, &x2[0], &x2[1], &x2[2], &x2[3]);
            cR++;
            nr[n1 < 0 || n1 > 4 ? 0 : n1]++;
            if (n1 != n2 || memcmp(x1, x2, sizeof(x1)))
                bR++;
        }
        {                                               /* 0x408760 */
            float p[3], n[3], m1[16], m2[16];
            for (i = 0; i < 3; i++) {
                p[i] = fr(-50.0f, 50.0f);
                n[i] = fr(-1.0f, 1.0f);
            }
            if (it % 6 == 0)
                n[0] *= 0.01f, n[2] *= 0.01f;
            if (it % 9 == 0)
                n[0] = 0.0f, n[1] = (it & 1) ? 1.0f : -1.0f, n[2] = 0.0f;
            memset(m1, 0, sizeof(m1));
            memset(m2, 0, sizeof(m2));
            ORIG_FN(f_dir, 0x408760)(p, n, m1);
            mtxFromDir(p, n, m2);
            cD++;
            if (memcmp(m1, m2, sizeof(m1)))
                bD++;
        }
        {
            RBODY a1, a2;
            CARCONTACT ct;
            FRICT s1, s2, t1, t2;
            unsigned char raw[0x98];
            float frict = fr(0.1f, 1.5f), hook = fr(0.0f, 0.9f), dt = fr(0.002f, 0.03f), sn1, cs1, sn2, cs2, d1[3],
                  d2[3], ang = fr(-3.0f, 3.0f);
            double g1, g2;
            int r1, r2;
            if (it % 8 == 0)
                frict = 1.0f;
            randBody(&a1, it);
            a2 = a1;
            randContact(&ct, &a2, it);
            rawRecord(raw, &ct, &a1);

            memset(&s1, 0, sizeof(s1));                 /* 0x476420 */
            memset(&s2, 0, sizeof(s2));
            s1.compress = s2.compress = 1;
            s1.frict = s2.frict = frict;
            s1.hook = s2.hook = hook;
            ORIG_FN(f_init, 0x476420)(raw, &s1);
            frictInit(&ct, &s2);
            cI++;
            if (!sameRecord(&s1, &s2, 1))
                bI++, s2 = s1;

            r1 = ORIG_FN(f_rec, 0x475c30)(&s1);         /* 0x475c30 */
            r2 = frictSticks(&s2);
            cK++;
            nStick += r1;
            if (r1 != r2)
                bK++;

            sn1 = sn2 = cs1 = cs2 = 9.0f;               /* 0x475a40 */
            g1 = ORIG_FN(f_angle, 0x475a40)(&s1, &sn1, &cs1);
            g2 = frictSlideAngle(&s2, &sn2, &cs2);
            cA++;
            nAngle += g1 != 0.0;
            if (memcmp(&g1, &g2, 8) || memcmp(&sn1, &sn2, 4) || memcmp(&cs1, &cs2, 4))
                bA++;

            t1 = s1, t2 = s2;                           /* 0x4758b0 */
            r1 = ORIG_FN(f_start, 0x4758b0)(&t1, 0.05f, dt);
            r2 = frictStart(&t2, 0.05f, dt);
            cS++;
            nSlow += r1;
            if (r1 != r2 || !sameRecord(&t1, &t2, 0))
                bS++;

            d1[0] = d1[1] = d1[2] = d2[0] = d2[1] = d2[2] = 9.0f;      /* 0x476840 */
            r1 = ORIG_FN(f_fdir, 0x476840)((it & 1) ? s1.u : NULL, frict, ang, d1);
            r2 = frictDir((it & 1) ? s2.u : NULL, frict, ang, d2);
            cF++;
            if (r1 != r2 || memcmp(d1, d2, sizeof(d1)))
                bF++;

            t1 = s1, t2 = s2;                           /* 0x4768d0: in the compression and after it */
            if (it & 2) {
                t1.compress = t2.compress = 0;
                t1.work = t2.work = fr(-2.0f, 0.0f);
                t1.given = t2.given = fr(0.0f, 0.5f);
            }
            ORIG_FN(f_rec, 0x4768d0)(&t1);
            frictStop(&t2);
            cE++;
            if (!sameRecord(&t1, &t2, 0))
                bE++;

            ORIG_FN(f_resp, 0x475c80)(raw, 0.05f, frict, hook, dt);     /* 0x475c80 */
            contactRespond(&ct, 0.05f, frict, hook, dt);
            cP++;
            if (memcmp(&a1, &a2, sizeof(a1)))
                bP++;
        }
    }
    fails += line("polyQuadratic", cQ, bQ);
    fails += line("polyCubic", cC, bC);
    fails += line("polyQuartic", cR, bR);
    fails += line("mtxFromDir", cD, bD);
    fails += line("frictInit", cI, bI);
    fails += line("frictSticks", cK, bK);
    fails += line("frictSlideAngle", cA, bA);
    fails += line("frictStart", cS, bS);
    fails += line("frictDir", cF, bF);
    fails += line("frictStop", cE, bE);
    fails += line("contactRespond", cP, bP);
    printf("  (cases: quadratic roots 0/1/2: %ld %ld %ld, cubic 0..3: %ld %ld %ld %ld, quartic 0..4: %ld %ld %ld %ld %ld,\n"
           "   contacts holding %ld, slow %ld, with a sliding direction %ld)\n",
           nq[0], nq[1], nq[2], nc[0], nc[1], nc[2], nc[3], nr[0], nr[1], nr[2], nr[3], nr[4], nStick, nSlow, nAngle);
    return fails;
}
