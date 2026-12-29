/* Antenna tests against the mapped original: the matrix helpers 0x4074c0, 0x4080f0, 0x4083f0, the mass-point
 * library's angle 0x44cbb0, frame 0x44e2f0 and whole step 0x44cc10 (on chains shaped like the antenna's: four
 * points, the first two kinematic; both the new state and the current state's forces and accelerations) and the
 * tip force 0x4ff3d0. Floats are compared by units in the last place (more than 4 counts as bad). */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "masspts.h"

void quatNormalize(float *q);
void quatToMatrix(const float *q, float *m);
void mtxToEuler(const float *m, float *x, float *y, float *z);
void mtxInterp(const float *a, const float *b, float t, float *out);
void mtxRotAbout(const float *p, const float *axis, float deg, float *out);
void mtxRotZ(float *m, float deg, int mode);
void antTipForce(float angle, const float *axis, int i, int n, float *out);

static unsigned s_seed = 777;
static float fr(float lo, float hi)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return lo + (hi - lo) * (float)((s_seed >> 8) & 0xffffff) / 16777216.0f;
}

typedef struct { const char *name; long calls, bad; unsigned maxu; } AS;

static unsigned ulp(float a, float b)
{
    int ia, ib;
    memcpy(&ia, &a, 4);
    memcpy(&ib, &b, 4);
    if (ia < 0) ia = (int)0x80000000 - ia;
    if (ib < 0) ib = (int)0x80000000 - ib;
    return (unsigned)(ia > ib ? ia - ib : ib - ia);
}

static void cmpf(AS *s, const float *a, const float *b, int n)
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

static void randRot(float *m)
{
    float q[4];
    int i;
    for (i = 0; i < 4; i++) q[i] = fr(-1.0f, 1.0f);
    quatNormalize(q);
    quatToMatrix(q, m);
}

static void randDir(float *v)
{
    float l;
    do {
        v[0] = fr(-1, 1), v[1] = fr(-1, 1), v[2] = fr(-1, 1);
        l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    } while (l < 0.1f);
    v[0] /= l, v[1] /= l, v[2] /= l;
}

static float s_cbForce[3];
static int __cdecl testForceCB(int i, int n, MPOINT *pts, float *out)
{
    (void)pts;
    out[0] = out[1] = out[2] = 0.0f;
    if (i == n - 1)
        out[0] = s_cbForce[0], out[1] = s_cbForce[1], out[2] = s_cbForce[2];
    return 1;
}

/* a chain like the antenna's: point 0 at a random place with a random frame, the others a segment apart in
 * directions near the frame's x axis */
static void randChain(MPOINT *pts, MSTATE *st, int n, float seg)
{
    float rot[16], d[3];
    int i, j;
    randRot(rot);
    memset(st, 0, sizeof(MSTATE) * n);
    st[0].pos[0] = fr(-20, 20), st[0].pos[1] = fr(0, 5), st[0].pos[2] = fr(-20, 20);
    memcpy(st[0].m, rot, sizeof(rot));
    for (i = 1; i < n; i++) {
        for (j = 0; j < 3; j++)
            d[j] = rot[j] + fr(-0.6f, 0.6f);
        {
            float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (j = 0; j < 3; j++)
                st[i].pos[j] = st[i - 1].pos[j] + d[j] / l * seg;
        }
    }
    for (i = 0; i < n; i++)
        for (j = 0; j < 3; j++)
            st[i].vel[j] = fr(-2.0f, 2.0f);
    mpFrames(st[0].m, n, pts, st);
}

int test_antenna(int iters)
{
    typedef void (__cdecl *f_euler)(const float *, float *, float *, float *);
    typedef void (__cdecl *f_interp)(const float *, const float *, float, float *);
    typedef void (__cdecl *f_about)(const float *, const float *, float, float *);
    typedef double (__cdecl *f_angle)(const float *, const float *);
    typedef void (__cdecl *f_frame)(const float *, const float *, const float *, float *);
    typedef int (__cdecl *f_cb)(int, int, void *, float *);
    typedef void *(__cdecl *f_create)(int, void *);
    typedef int (__cdecl *f_step)(void *, int, void *, void *, void *, void *, int, float, int, float);
    AS s_eu = {"mtxToEuler"}, s_in = {"mtxInterp"}, s_ab = {"mtxRotAbout"}, s_an = {"mpAngle"}, s_fr = {"mpFrame"},
       s_tip = {"antTipForce"}, s_st = {"mpStep"};
    AS *all[] = {&s_eu, &s_in, &s_ab, &s_an, &s_fr, &s_tip, &s_st};
    int i, k, fails = 0, n = iters > 20000 ? 20000 : iters;
    void *osolver;
    MPSOLVER *msolver = mpCreate(4);
    MPOINT pts[4];
    memset(pts, 0, sizeof(pts));
    osolver = ORIG_FN(f_create, 0x44c9e0)(4, pts);
    for (i = 0; i < n; i++) {
        float a[16], b[16], o1[16], o2[16], e1[3], e2[3], p[3], ax[3], va[3], vb[3];
        randRot(a);
        randRot(b);
        if (i % 16 == 0) {              /* near the y angle's +-90 branch */
            a[2] = i % 32 ? 1.0f : -1.0f;
            a[0] = a[1] = 0.0f;
        }
        ORIG_FN(f_euler, 0x4074c0)(a, &e1[0], &e1[1], &e1[2]);
        mtxToEuler(a, &e2[0], &e2[1], &e2[2]);
        cmpf(&s_eu, e1, e2, 3);
        if (i % 16 == 0)
            randRot(a);

        {
            float t = fr(0.0f, 1.0f);
            memset(o1, 0, sizeof(o1)); memset(o2, 0, sizeof(o2));
            ORIG_FN(f_interp, 0x4080f0)(a, b, t, o1);
            mtxInterp(a, b, t, o2);
            cmpf(&s_in, o1, o2, 16);
        }

        p[0] = fr(-5, 5), p[1] = fr(-5, 5), p[2] = fr(-5, 5);
        randDir(ax);
        memset(o1, 0, sizeof(o1)); memset(o2, 0, sizeof(o2));
        {
            float deg = i % 3 ? fr(-360.0f, 360.0f) : 180.0f;
            ORIG_FN(f_about, 0x4083f0)(p, ax, deg, o1);
            mtxRotAbout(p, ax, deg, o2);
            cmpf(&s_ab, o1, o2, 16);
        }

        randDir(va);
        randDir(vb);
        if (i % 5 == 0) for (k = 0; k < 3; k++) vb[k] = va[k] + fr(-0.01f, 0.01f);
        if (i % 7 == 0) for (k = 0; k < 3; k++) vb[k] = -va[k] + fr(-0.01f, 0.01f);
        if (i % 11 == 0) for (k = 0; k < 3; k++) va[k] *= fr(0.01f, 3.0f);
        {
            float r1 = (float)ORIG_FN(f_angle, 0x44cbb0)(va, vb), r2 = (float)mpAngle(va, vb);
            cmpf(&s_an, &r1, &r2, 1);
        }

        {
            float rest[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, pos[3];
            if (i % 4 == 0)
                mtxRotZ(rest, 90.0f, 2);
            a[12] = fr(-10, 10), a[13] = fr(-10, 10), a[14] = fr(-10, 10);
            for (k = 0; k < 3; k++)
                pos[k] = a[12 + k] + fr(-0.2f, 0.2f);
            if (i % 9 == 0)             /* straight back along the rest direction: the half turn branch */
                for (k = 0; k < 3; k++)
                    pos[k] = a[12 + k] - 0.1f * (rest[0] * a[k] + rest[1] * a[4 + k] + rest[2] * a[8 + k]);
            memset(o1, 0, sizeof(o1)); memset(o2, 0, sizeof(o2));
            ORIG_FN(f_frame, 0x44e2f0)(a, rest, pos, o1);
            mpFrame(a, rest, pos, o2);
            cmpf(&s_fr, o1, o2, 16);
            a[12] = a[13] = a[14] = 0.0f;
        }

        {
            float f1[3], f2[3], ang = fr(-7.0f, 7.0f);
            int idx = i % 4;
            randDir(ax);
            ORIG(float, 0x14c5900) = ang;
            memcpy(ORIG_PTR(float, 0x14c58b0), ax, sizeof(ax));
            ORIG_FN(f_cb, 0x4ff3d0)(idx, 4, pts, f1);
            antTipForce(ang, ax, idx, 4, f2);
            cmpf(&s_tip, f1, f2, 3);
        }

        /* the whole step */
        {
            MSTATE A1[4], B1[4], X1[4], A2[4], B2[4], X2[4];
            float seg = fr(0.05f, 0.15f), h = i % 6 ? 0.003f : fr(0.0002f, 0.003f);
            int j;
            memset(pts, 0, sizeof(pts));
            for (k = 0; k < 4; k++) {
                static const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                memcpy(pts[k].rest, ident, sizeof(ident));
                pts[k].mass = fr(0.1f, 0.5f);
                pts[k].stiffness = fr(1.0f, 10.0f);
                pts[k].damping = fr(0.2f, 2.0f);
                pts[k].windFriction = fr(1.0f, 6.0f);
                pts[k].volume = fr(0.01f, 0.1f);
            }
            mtxRotZ(pts[0].rest, 90.0f, 2);
            pts[0].flags = pts[1].flags = MPF_KINEMATIC;
            randChain(pts, B1, 4, seg);
            memcpy(A1, B1, sizeof(A1));             /* the state a step ago: a little earlier along the velocity */
            for (k = 0; k < 4; k++)
                for (j = 0; j < 3; j++) {
                    A1[k].pos[j] = B1[k].pos[j] - B1[k].vel[j] * h;
                    A1[k].vel[j] = B1[k].vel[j] + fr(-0.05f, 0.05f);
                }
            mpFrames(A1[0].m, 4, pts, A1);
            memcpy(X1, B1, sizeof(X1));             /* the kinematic points' new places */
            for (k = 0; k < 2; k++)
                for (j = 0; j < 3; j++)
                    X1[k].pos[j] = B1[k].pos[j] + B1[0].vel[j] * h;
            memcpy(A2, A1, sizeof(A1)); memcpy(B2, B1, sizeof(B1)); memcpy(X2, X1, sizeof(X1));
            s_cbForce[0] = fr(-30, 30), s_cbForce[1] = fr(-30, 30), s_cbForce[2] = fr(-30, 30);
            ORIG(void *, 0x713e28) = (void *)testForceCB;
            ORIG_FN(f_step, 0x44cc10)(osolver, 4, pts, A1, B1, X1, 0, h, 0, h);
            ORIG(void *, 0x713e28) = NULL;
            g_mpForceCB = (MPFORCECB)testForceCB;
            mpStep(msolver, 4, pts, A2, B2, X2, 0, h, 0, h);
            g_mpForceCB = NULL;
            cmpf(&s_st, (const float *)X1, (const float *)X2, 4 * 0x1c);
            cmpf(&s_st, (const float *)B1, (const float *)B2, 4 * 0x1c);
        }
    }
    for (i = 0; i < (int)(sizeof(all) / sizeof(all[0])); i++) {
        printf("%-20s %7ld calls  %5ld bad  max %u ulp  %s\n", all[i]->name, all[i]->calls, all[i]->bad, all[i]->maxu,
               all[i]->bad ? "FAIL" : "ok");
        if (all[i]->bad) fails++;
    }
    mpFree(msolver);
    return fails;
}
