/* Race camera tests against the mapped original: the scalar helpers 0x49d8d0 / 0x49d830 / 0x40ba70, the smoother
 * 0x4722c0, the vector helpers 0x40bab0 / 0x40bae0 / 0x4507a0 / 0x415890 / 0x40b4c0 and the follow library 0x471b20 /
 * 0x471c00 / 0x471ca0 / 0x472200 (whole blocks compared after a step, and the camera the block is written to).
 * Floats are compared by units in the last place (more than 4 counts as bad; the bit-exact count is printed). */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "follow.h"
#include "geom.h"

void quatNormalize(float *q);
void quatToMatrix(const float *q, float *m);
void mtxSetRotY(float *m, float deg);

static unsigned s_seed = 4242;
static float fr(float lo, float hi)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return lo + (hi - lo) * (float)((s_seed >> 8) & 0xffffff) / 16777216.0f;
}
static int ir(int n)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (int)((s_seed >> 8) % (unsigned)n);
}

typedef struct { const char *name; long calls, exact, bad; unsigned maxu; } CS;

static unsigned ulp(float a, float b)
{
    int ia, ib;
    unsigned u;
    memcpy(&ia, &a, 4);
    memcpy(&ib, &b, 4);
    if (ia < 0) ia = (int)0x80000000 - ia;
    if (ib < 0) ib = (int)0x80000000 - ib;
    u = (unsigned)(ia > ib ? ia - ib : ib - ia);
    if (u == 0 && memcmp(&a, &b, 4)) u = 1;         /* +0 / -0 */
    return u;
}

static void cmpf(CS *s, const float *a, const float *b, int n)
{
    unsigned w = 0;
    int i;
    for (i = 0; i < n; i++) {
        unsigned u = ulp(a[i], b[i]);
        if (u > w) w = u;
    }
    s->calls++;
    if (w == 0) s->exact++;
    if (w > 4) s->bad++;
    if (w > s->maxu) s->maxu = w;
}

static void cmpd(CS *s, double a, double b)
{
    float fa = (float)a, fb = (float)b;
    s->calls++;
    if (!memcmp(&a, &b, 8)) {
        s->exact++;
        return;
    }
    {
        unsigned u = ulp(fa, fb);
        if (u == 0) u = 1;                          /* differ as doubles only */
        if (u > 4) s->bad++;
        if (u > s->maxu) s->maxu = u;
    }
}

static void cmpi(CS *s, int a, int b)
{
    s->calls++;
    if (a == b) s->exact++;
    else { s->bad++; s->maxu = 0xffffffffu; }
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

static void randSmoother(SMOOTHER *p, float centre, float span)
{
    static const float powers[4] = {0.0f, 0.0f, 1.0f, 2.0f};
    p->goal = centre + fr(-span, span);
    p->deadZone = ir(4) ? 0.0f : fr(0.0f, span * 0.1f);
    p->below = ir(3) ? fr(0.0f, span) : 2e6f;
    p->above = ir(3) ? fr(0.0f, span) : 2e6f;
    p->gain = ir(3) ? fr(0.0f, span * 4.0f) : 2e6f;
    p->clampRate = ir(3) ? fr(0.0f, span * 8.0f) : 2e6f;
    p->power = powers[ir(4)];
    if (!ir(16))
        memset(p, 0, sizeof(*p));               /* the all-zero records of 0x500bf0 */
}

static float s_cbTurn;
static void __cdecl testAdjust(float *pos, float *right, float *up, float *dir, void *user)
{
    int i;
    (void)user;
    for (i = 0; i < 3; i++) {                   /* any change of the copies */
        float t = right[i];
        pos[i] += s_cbTurn * up[i];
        right[i] = dir[i];
        dir[i] = -t;
    }
}

int test_camera(int iters)
{
    typedef double (__cdecl *f_mt)(float, float, float, float);
    typedef void (__cdecl *f_sm)(float, float, const SMOOTHER *, float *);
    typedef double (__cdecl *f_map)(float, float, float, float, float);
    typedef double (__cdecl *f_len)(const float *);
    typedef void (__cdecl *f_scale)(float *, float);
    typedef void (__cdecl *f_cross)(const float *, const float *, float *);
    typedef void (__cdecl *f_rota)(const float *, const float *, float, float *);
    typedef int (__cdecl *f_rott)(const float *, const float *, float, float *, int, int);
    typedef int (__cdecl *f_init)(FOLLOW *);
    typedef void (__cdecl *f_setp)(FOLLOW *, const SMOOTHER *, const SMOOTHER *, const SMOOTHER *, const SMOOTHER *);
    typedef int (__cdecl *f_step)(FOLLOW *, const float *, float);
    typedef void (__cdecl *f_tocam)(const FOLLOW *, R3D_CAMERA *, void *, void *);
    CS s_mt = {"moveTowards"}, s_rp = {"ratioPow 0/1/2"}, s_rpx = {"ratioPow any"}, s_sm = {"smootherStep"},
       s_map = {"mapRange"}, s_vec = {"vecLength/Scale/Cross"}, s_ra = {"vecRotateAxis"},
       s_rt = {"vecRotateTowards"}, s_fi = {"followInit/SetParams"}, s_fs = {"followStep"},
       s_fc = {"followToCamera"};
    CS *all[] = {&s_mt, &s_rp, &s_rpx, &s_sm, &s_map, &s_vec, &s_ra, &s_rt, &s_fi, &s_fs, &s_fc};
    int i, k, fails = 0;
    for (i = 0; i < iters; i++) {
        float a[3], b[3], o1[3], o2[3], x, t, rate, dt, deg;
        SMOOTHER p;
        /* 0x49d8d0 */
        x = fr(-50, 50), t = ir(8) ? fr(-50, 50) : x, rate = ir(8) ? fr(0, 40) : 2e6f, dt = ir(8) ? fr(0.0001f, 0.2f) : 2e6f;
        cmpd(&s_mt, ORIG_FN(f_mt, 0x49d8d0)(x, t, rate, dt), moveTowards(x, t, rate, dt));
        /* 0x49d830: the powers the camera uses give exact results; any power is compared as a float */
        {
            static const float pw[3] = {0.0f, 1.0f, 2.0f};
            float range = ir(8) ? fr(0.0f, 30.0f) : 0.0f, q = pw[ir(3)], any = ir(4) ? fr(0.1f, 4.0f) : 1.2f;
            cmpd(&s_rp, ORIG_FN(f_mt, 0x49d830)(x, range, q, t), ratioPow(x, range, q, t));
            o1[0] = (float)ORIG_FN(f_mt, 0x49d830)(x, range, any, t);
            o2[0] = (float)ratioPow(x, range, any, t);
            cmpf(&s_rpx, o1, o2, 1);
        }
        /* 0x4722c0 */
        randSmoother(&p, fr(-20, 20), fr(0.01f, 30.0f));
        x = p.goal + fr(-40, 40);
        if (!ir(8))
            x = p.goal;
        o1[0] = o2[0] = 123.0f;
        ORIG_FN(f_sm, 0x4722c0)(x, dt, &p, &o1[0]);
        smootherStep(x, dt, &p, &o2[0]);
        cmpf(&s_sm, o1, o2, 1);
        /* 0x40ba70 */
        {
            float i0 = fr(-10, 10), i1 = ir(8) ? fr(-10, 10) : i0, v = fr(-12, 12);
            cmpd(&s_map, ORIG_FN(f_map, 0x40ba70)(x, t, i0, i1, v), mapRange(x, t, i0, i1, v));
        }
        /* 0x40bab0, 0x40bae0, 0x4507a0 */
        for (k = 0; k < 3; k++)
            a[k] = fr(-5, 5), b[k] = fr(-5, 5);
        cmpd(&s_vec, ORIG_FN(f_len, 0x40bab0)(a), vecLength(a));
        memcpy(o1, a, sizeof(a)); memcpy(o2, a, sizeof(a));
        ORIG_FN(f_scale, 0x40bae0)(o1, rate); vecScale(o2, rate);
        cmpf(&s_vec, o1, o2, 3);
        ORIG_FN(f_cross, 0x4507a0)(a, b, o1); vecCross(a, b, o2);
        cmpf(&s_vec, o1, o2, 3);
        /* 0x415890: unit, long and (every 32nd) too short axes; the output is preset, a short axis leaves it */
        deg = fr(-200, 200);
        if (i % 3 == 0)
            randDir(b);
        if (i % 32 == 0)
            b[0] = b[1] = b[2] = 1e-8f;
        o1[0] = o2[0] = 7.0f, o1[1] = o2[1] = 8.0f, o1[2] = o2[2] = 9.0f;
        ORIG_FN(f_rota, 0x415890)(a, b, deg, o1); vecRotateAxis(a, b, deg, o2);
        cmpf(&s_ra, o1, o2, 3);
        /* 0x40b4c0: random pairs, near ones (under and about the 0.1 degree limit), unit ones */
        {
            float va[3], vb[3];
            int r1, r2;
            for (k = 0; k < 3; k++)
                va[k] = fr(-3, 3), vb[k] = fr(-3, 3);
            if (i % 4 == 1) {
                randDir(va);
                randDir(vb);
            }
            if (i % 8 == 2)
                for (k = 0; k < 3; k++)
                    vb[k] = va[k] * fr(0.5f, 2.0f) + fr(-0.004f, 0.004f);
            deg = ir(4) ? fr(0, 60) : 2e6f;
            r1 = ORIG_FN(f_rott, 0x40b4c0)(va, vb, deg, o1, 0, 0);
            r2 = vecRotateTowards(va, vb, deg, o2);
            cmpf(&s_rt, o1, o2, 3);
            cmpi(&s_rt, r1, r2);
        }
        /* the follow library: a block near a yaw-only target frame (the camera's use), stepped a few times with
         * records like the camera's and random ones; every 16th step snaps (dt = 2e6), now and then the block sits
         * on the target or looks straight up */
        {
            FOLLOW F1, F2;
            SMOOTHER A, B, C, D;
            float M[16], yaw = fr(-180, 180), tgt[3];
            R3D_CAMERA c1, c2;
            int r1, r2, n;
            memset(&F1, 0x55, sizeof(F1));
            memset(&F2, 0x55, sizeof(F2));
            r1 = ORIG_FN(f_init, 0x471b20)(&F1);
            r2 = followInit(&F2);
            memcpy(F1.carPos, F2.carPos, sizeof(F1.carPos));
            cmpf(&s_fi, (const float *)&F1, (const float *)&F2, sizeof(F1) / 4);
            cmpi(&s_fi, r1, r2);
            tgt[0] = fr(-60, 60), tgt[1] = fr(-2, 6), tgt[2] = fr(-60, 60);
            for (k = 0; k < 3; k++)
                F1.pos[k] = F2.pos[k] = tgt[k] + fr(-2, 2);
            if (i % 5 == 0) {
                randDir(a);
                memcpy(F1.dir, a, sizeof(a));
                memcpy(F2.dir, a, sizeof(a));
            }
            for (n = 0; n < 4; n++) {
                mtxSetRotY(M, yaw);
                M[12] = tgt[0], M[13] = tgt[1], M[14] = tgt[2];
                if (i % 2) {                        /* like 0x500bf0's records */
                    float d0 = fr(0.5f, 1.5f), h0 = fr(0.1f, 1.0f);
                    SMOOTHER a0 = {0, 0, 2e6f, 2e6f, 2e6f, 2e6f, 0}, b0 = {0, 0, 0, 0, 0, 2e6f, 0},
                             c0 = {0, 0, 20.0f, 20.0f, 0, 0, 2.0f};
                    a0.goal = d0;
                    b0.goal = h0, b0.below = b0.above = h0 * 0.75f, b0.gain = fr(0.1f, 2.0f);
                    c0.gain = c0.clampRate = ir(4) ? fr(0.0f, 200.0f) : 30.0f;
                    A = a0, B = b0, C = c0;
                    randSmoother(&D, 0.0f, 1.0f);
                    D.goal = 0.0f;
                    if (ir(2))
                        D = a0, D.goal = 0.0f;
                } else {
                    randSmoother(&A, 1.0f, 0.5f);
                    randSmoother(&B, 0.4f, 0.3f);
                    randSmoother(&C, 0.0f, 30.0f);
                    randSmoother(&D, 0.0f, 5.0f);
                }
                {
                    const SMOOTHER *pb = ir(8) ? &B : NULL;     /* NULL: the defaults */
                    ORIG_FN(f_setp, 0x471c00)(&F1, &A, pb, &C, &D);
                    followSetParams(&F2, &A, pb, &C, &D);
                }
                cmpf(&s_fi, (const float *)&F1, (const float *)&F2, sizeof(F1) / 4);
                dt = (i + n) % 16 == 0 ? 2e6f : fr(0.0001f, 0.2f);
                if (i % 64 == 7 && n == 2)          /* on the target: the step returns 0 */
                    for (k = 0; k < 3; k++)
                        F1.pos[k] = F2.pos[k] = tgt[k];
                if (i % 64 == 9 && n == 1) {        /* straight under the target, looking up */
                    F1.pos[0] = F2.pos[0] = tgt[0], F1.pos[2] = F2.pos[2] = tgt[2];
                    F1.pos[1] = F2.pos[1] = tgt[1] - 1.0f;
                    memset(&A, 0, sizeof(A)), memset(&B, 0, sizeof(B)), memset(&C, 0, sizeof(C));
                    ORIG_FN(f_setp, 0x471c00)(&F1, &A, &B, &C, NULL);
                    followSetParams(&F2, &A, &B, &C, NULL);
                }
                r1 = ORIG_FN(f_step, 0x471ca0)(&F1, M, dt);
                r2 = followStep(&F2, M, dt);
                cmpf(&s_fs, (const float *)&F1, (const float *)&F2, sizeof(F1) / 4);
                cmpi(&s_fs, r1, r2);
                F2 = F1;                            /* go on from the original's state */
                yaw += fr(-25, 25);
                for (k = 0; k < 3; k++)
                    tgt[k] += fr(-0.6f, 0.6f);
            }
            /* 0x472200 with a callback that changes the copies */
            camInit(&c1);
            memcpy(&c2, &c1, sizeof(c1));
            s_cbTurn = fr(-0.2f, 0.2f);
            ORIG_FN(f_tocam, 0x472200)(&F1, &c1, i % 4 ? (void *)testAdjust : NULL, NULL);
            followToCamera(&F2, &c2, i % 4 ? testAdjust : NULL, NULL);
            cmpf(&s_fc, c1.world, c2.world, 32);
            cmpf(&s_fc, (const float *)&F1, (const float *)&F2, sizeof(F1) / 4);
        }
    }
    for (i = 0; i < (int)(sizeof(all) / sizeof(all[0])); i++) {
        printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  max %u ulp  %s\n", all[i]->name, all[i]->calls,
               all[i]->exact, all[i]->bad, all[i]->maxu, all[i]->bad ? "FAIL" : "ok");
        if (all[i]->bad) fails++;
    }
    return fails;
}
