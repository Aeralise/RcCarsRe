/* Rigid body tests against the mapped original (0x474910 - 0x475840, 0x407f10, 0x40b1f0): random bodies, matrices,
 * points and forces; floats compared by units in the last place (more than 4 counts as bad). */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rbody.h"

void quatNormalize(float *q);

static unsigned s_seed = 4242;
static float fr(float lo, float hi)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return lo + (hi - lo) * (float)((s_seed >> 8) & 0xffffff) / 16777216.0f;
}

typedef struct { const char *name; long calls, bad; unsigned maxu; } RS;

static unsigned ulp(float a, float b)
{
    int ia, ib;
    memcpy(&ia, &a, 4);
    memcpy(&ib, &b, 4);
    if (ia < 0) ia = (int)0x80000000 - ia;
    if (ib < 0) ib = (int)0x80000000 - ib;
    return (unsigned)(ia > ib ? ia - ib : ib - ia);
}

static void cmpf(RS *s, const float *a, const float *b, int n)
{
    unsigned w = 0;
    int i;
    for (i = 0; i < n; i++) {
        unsigned u = ulp(a[i], b[i]);
        if (u > w) w = u;
    }
    s->calls++;
    if (w > 4) s->bad++;
    if (w > s->maxu) s->maxu = w;
}

static void randBody(RBODY *b)
{
    float *f = (float *)b;
    int i;
    for (i = 0; i < (int)(sizeof(*b) / 4); i++)
        f[i] = fr(-2.0f, 2.0f);
    b->mass = fr(0.2f, 5.0f);
    b->invMass = 1.0f / b->mass;
    for (i = 0; i < 4; i++) b->quat[i] = fr(-1.0f, 1.0f);
    quatNormalize(b->quat);
}

static void randRot(float *m)
{
    float q[4];
    int i;
    void quatToMatrix(const float *q, float *m);
    for (i = 0; i < 4; i++) q[i] = fr(-1.0f, 1.0f);
    quatNormalize(q);
    quatToMatrix(q, m);
    m[12] = fr(-50, 50), m[13] = fr(-50, 50), m[14] = fr(-50, 50);
}

typedef void (__cdecl *f_vvv)(const float *, const float *, float *);
typedef void (__cdecl *f_b)(void *);
typedef void (__cdecl *f_bo)(const void *, float *);
typedef void (__cdecl *f_bpo)(const void *, const float *, float *);
typedef void (__cdecl *f_bmo)(void *, const float *, const float *);
typedef void (__cdecl *f_bpnf)(void *, const float *, int, const float *);
typedef void (__cdecl *f_fffpp)(float, float, float, float *, float *);
typedef void (__cdecl *f_ffpp)(float, float, float *, float *);
typedef void (__cdecl *f_pfpp)(const float *, float, float *, float *);
typedef double (__cdecl *f_d_f)(float);
typedef double (__cdecl *f_d_ff)(float, float);
typedef double (__cdecl *f_d_p)(const float *);
typedef void (__cdecl *f_bf)(void *, float);
typedef void (__cdecl *f_bpp)(void *, const float *, const float *);
typedef void (__cdecl *f_mq)(const float *, float *);
typedef int (__cdecl *f_inv)(const float *, float *);

int test_rbody(int iters)
{
    RS s_mv = {"mat3MulVec"}, s_mm = {"mat3Mul"}, s_iw = {"rbInertiaWorld"}, s_ii = {"rbUpdateInvInertia"},
       s_pv = {"rbPointVelocity"}, s_sm = {"rbSetFromMatrix"}, s_gm = {"rbGetMatrix"}, s_sf = {"rbSumForces"},
       s_sh = {"shape masses"}, s_im = {"rbIntegrateMomentum"}, s_ai = {"rbAddImpulse"},
       s_qm = {"quatFromMatrix"}, s_inv = {"mtxInverse"};
    RS *all[] = {&s_mv, &s_mm, &s_iw, &s_ii, &s_pv, &s_sm, &s_gm, &s_sf, &s_sh, &s_im, &s_ai, &s_qm, &s_inv};
    int i, k, fails = 0;
    for (i = 0; i < iters; i++) {
        RBODY a, b, c;
        float m[16], n[16], o1[16], o2[16], p[12], f[12], v1[3], v2[3], off[3];
        float mass1, mass2, in1[16], in2[16], box[6], r = fr(0.05f, 3.0f), h = fr(0.05f, 3.0f), d = fr(0.1f, 3.0f);
        int np = (int)(fr(0, 4.99f));
        randBody(&a);
        for (k = 0; k < 16; k++) m[k] = fr(-3, 3), n[k] = fr(-3, 3);
        for (k = 0; k < 12; k++) p[k] = fr(-5, 5), f[k] = fr(-5, 5);
        for (k = 0; k < 3; k++) off[k] = fr(-1, 1);

        ORIG_FN(f_vvv, 0x474910)(m, p, o1); mat3MulVec(m, p, o2); cmpf(&s_mv, o1, o2, 3);
        memset(o1, 0, sizeof(o1)); memset(o2, 0, sizeof(o2));
        ORIG_FN(f_vvv, 0x474960)(m, n, o1); mat3Mul(m, n, o2); cmpf(&s_mm, o1, o2, 16);
        ORIG_FN(f_bo, 0x474d30)(&a, o1); rbInertiaWorld(&a, o2); cmpf(&s_iw, o1, o2, 16);
        b = a, c = a;
        ORIG_FN(f_b, 0x474e00)(&b); rbUpdateInvInertia(&c); cmpf(&s_ii, (float *)&b, (float *)&c, sizeof(b) / 4);
        ORIG_FN(f_bpo, 0x474ed0)(&a, p, v1); rbPointVelocity(&a, p, v2); cmpf(&s_pv, v1, v2, 3);
        randRot(m);
        b = a, c = a;
        ORIG_FN(f_bmo, 0x474f70)(&b, m, (i & 1) ? off : NULL); rbSetFromMatrix(&c, m, (i & 1) ? off : NULL);
        cmpf(&s_sm, (float *)&b, (float *)&c, sizeof(b) / 4);
        ORIG_FN(f_bpo, 0x475030)(&a, o1, off); rbGetMatrix(&a, o2, off); cmpf(&s_gm, o1, o2, 16);
        b = a, c = a;
        ORIG_FN(f_bpnf, 0x475100)(&b, p, np, f); rbSumForces(&c, p, np, f);
        cmpf(&s_sf, (float *)&b, (float *)&c, sizeof(b) / 4);
        {
            double d1, d2;
            float e1, e2;
            d1 = ORIG_FN(f_d_f, 0x475200)(r); d2 = sphereVolume(r); e1 = (float)d1, e2 = (float)d2; cmpf(&s_sh, &e1, &e2, 1);
        }
        ORIG_FN(f_ffpp, 0x475220)(r, d, &mass1, in1); sphereMass(r, d, &mass2, in2);
        cmpf(&s_sh, &mass1, &mass2, 1); cmpf(&s_sh, in1, in2, 16);
        box[0] = fr(-2, 0), box[1] = fr(-2, 0), box[2] = fr(-2, 0), box[3] = fr(0, 2), box[4] = fr(0, 2), box[5] = fr(0, 2);
        {
            double d1 = ORIG_FN(f_d_p, 0x475290)(box), d2 = boxVolume(box);
            float e1 = (float)d1, e2 = (float)d2;
            cmpf(&s_sh, &e1, &e2, 1);
            d1 = ORIG_FN(f_d_ff, 0x475340)(r, h), d2 = cylinderVolume(r, h); e1 = (float)d1, e2 = (float)d2; cmpf(&s_sh, &e1, &e2, 1);
            d1 = ORIG_FN(f_d_ff, 0x4753f0)(r, h), d2 = coneVolume(r, h); e1 = (float)d1, e2 = (float)d2; cmpf(&s_sh, &e1, &e2, 1);
        }
        ORIG_FN(f_pfpp, 0x4752b0)(box, d, &mass1, in1); boxMass(box, d, &mass2, in2);
        cmpf(&s_sh, &mass1, &mass2, 1); cmpf(&s_sh, in1, in2, 16);
        ORIG_FN(f_fffpp, 0x475360)(r, h, d, &mass1, in1); cylinderMass(r, h, d, &mass2, in2);
        cmpf(&s_sh, &mass1, &mass2, 1); cmpf(&s_sh, in1, in2, 16);
        ORIG_FN(f_fffpp, 0x475410)(r, h, d, &mass1, in1); coneMass(r, h, d, &mass2, in2);
        cmpf(&s_sh, &mass1, &mass2, 1); cmpf(&s_sh, in1, in2, 16);
        {
            float dt = fr(0.0f, 0.05f);
            b = a, c = a;
            ORIG_FN(f_bf, 0x4757a0)(&b, dt); rbIntegrateMomentum(&c, dt);
            cmpf(&s_im, (float *)&b, (float *)&c, sizeof(b) / 4);
            b = a, c = a;
            ORIG_FN(f_bpp, 0x475840)(&b, p, f); rbAddImpulse(&c, p, f);
            cmpf(&s_ai, (float *)&b, (float *)&c, sizeof(b) / 4);
        }
        {   /* rotations, with every 4th one turned by nearly 180 degrees (the trace <= 0.001 branch) */
            float q1[4], q2[4];
            randRot(m);
            if (i % 4 == 0) {
                float ax[3] = {fr(-1, 1), fr(-1, 1), fr(-1, 1)}, l = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
                float qq[4] = {fr(-0.01f, 0.01f), ax[0] / l, ax[1] / l, ax[2] / l};
                void quatToMatrix(const float *q, float *m);
                quatNormalize(qq);
                quatToMatrix(qq, m);
            }
            ORIG_FN(f_mq, 0x407f10)(m, q1); quatFromMatrix(m, q2); cmpf(&s_qm, q1, q2, 4);
            for (k = 0; k < 16; k++) n[k] = fr(-3, 3);
            if (i % 8 == 0) n[3] = n[7] = n[11] = 0.0f, n[15] = 1.0f;
            memset(o1, 0, sizeof(o1)); memset(o2, 0, sizeof(o2));
            k = ORIG_FN(f_inv, 0x40b1f0)(n, o1) == mtxInverse(n, o2);
            cmpf(&s_inv, o1, o2, 16);
            if (!k) s_inv.bad++;
        }
    }
    for (i = 0; i < (int)(sizeof(all) / sizeof(all[0])); i++) {
        printf("%-20s %7ld calls  %5ld bad  max %u ulp  %s\n", all[i]->name, all[i]->calls, all[i]->bad, all[i]->maxu,
               all[i]->bad ? "FAIL" : "ok");
        if (all[i]->bad) fails++;
    }
    return fails;
}
