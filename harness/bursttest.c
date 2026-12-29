/* The burst manager's leaves (src\game\burstmath.c) against the mapped original:
 *  - 0x4105f0 / 0x4106d0 (random directions) with the original's rand() 0x54826e on the same seed (0x57a934);
 *  - 0x4108d0 (a perpendicular), 0x52df40 (the shot's point; NShoots at 0x165c784);
 *  - 0x508fe0 (segment against a parallelepiped) on random boxes and segments;
 *  - 0x508400's geometry (burstCarBoxHit) through the whole function on a made-up car (+ 0xe8 the car data with the
 *    box at + 0x5708 .. + 0x571c, + 0xf8 the matrix), with the chance 0x40c4c0 patched to 1, "player 0's car"
 *    0x4870c0 patched to answer NULL and the debug switch 0x147d594 = 0: hit or not, and the point copied;
 *  - the particle callbacks 0x52c750 (growth; 0x5761d8 / 0x5761dc), 0x52c860 (dust step; 0x5761b8), 0x52cd30
 *    (explode step; 0x57628c / 0x576290), 0x52cde0 (explode alpha; 0x165c758) on random particles;
 *  - the footprints 0x478770 (the quad, compared byte for byte) and 0x4789f0 (the fade; dt at 0x710ed8). */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "part.h"
#include "burst.h"

static unsigned s_seed = 7130001;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (s_seed >> 8) & 0xffffff;
}

static float fr(float lo, float hi)
{
    return lo + (hi - lo) * (float)rnd() / 16777216.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

static unsigned s_lcg;
static int lcg(void)                /* the original's rand() 0x54826e on a copy of its seed */
{
    s_lcg = s_lcg * 0x343fdu + 0x269ec3u;
    return (int)(s_lcg >> 16) & 0x7fff;
}

static void seedBoth(void)
{
    s_lcg = rnd() << 8 ^ rnd();
    ORIG(unsigned, 0x57a934) = s_lcg;
}

static void patch(void *at, const unsigned char *code, int n, unsigned char *saved)
{
    DWORD old;
    VirtualProtect(at, (SIZE_T)n, PAGE_EXECUTE_READWRITE, &old);
    if (saved)
        memcpy(saved, at, (size_t)n);
    memcpy(at, code, (size_t)n);
    FlushInstructionCache(GetCurrentProcess(), at, (SIZE_T)n);
}

static void randDir(float *v, float scale)
{
    v[0] = fr(-1.0f, 1.0f) * scale, v[1] = fr(-1.0f, 1.0f) * scale, v[2] = fr(-1.0f, 1.0f) * scale;
}

static void randParticle(PARTICLE *p)
{
    memset(p, 0, sizeof(*p));
    p->life = fr(0.0f, 3.0f);
    p->lifeLeft = rnd() % 9 == 0 ? p->life : fr(-0.5f, p->life + 0.2f);
    p->twist = fr(-2.0f, 2.0f);
    p->angle = fr(-200.0f, 200.0f);
    randDir(p->pos, 50.0f);
    randDir(p->vel, 5.0f);
    p->scaleX = fr(0.0f, 2.0f);
    p->scaleY = fr(0.0f, 2.0f);
}

int test_burst(int iters)
{
    typedef void (__cdecl *f_v1)(float *);
    typedef void (__cdecl *f_cone)(const float *, float, float *);
    typedef void (__cdecl *f_perp)(const float *, float *);
    typedef int (__cdecl *f_shot)(const float *, const float *, float, float, float *);
    typedef int (__cdecl *f_raybox)(const float *, const float *, const float *, float);
    typedef int (__cdecl *f_carhit)(void *, const float *, const float *, float *);
    typedef int (__cdecl *f_cb4)(void *, PARTICLE *, float *, float *);
    typedef int (__cdecl *f_cb5)(void *, PARTICLE *, float *, float *, unsigned *);
    typedef int (__cdecl *f_upd)(void *, PARTICLE *, float *);
    typedef int (__cdecl *f_decal)(DECAL *, const float *, const float *, float, const float *, int, void *, void *,
                                   float, float, float, void *);
    typedef int (__cdecl *f_dstep)(DECAL *);
    static const unsigned char ret1[6] = {0xb8, 0x01, 0x00, 0x00, 0x00, 0xc3};      /* mov eax, 1; ret */
    static const unsigned char ret0[3] = {0x31, 0xc0, 0xc3};                        /* xor eax, eax; ret */
    static unsigned char carObj[0x200], carData[0x5730];
    unsigned char saved1[6], saved2[3];
    long calls, bad;
    int i, k, fails = 0, n = iters > 20000 ? 20000 : iters;

    /* 0x4105f0 / 0x4106d0 */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float a[3], b[3], dir[3], span = fr(0.0f, 180.0f);
        seedBoth();
        ORIG_FN(f_v1, 0x4105f0)(a);
        vecRandomUnit(b, lcg);
        calls++;
        if (memcmp(a, b, 12))
            bad++;
        randDir(dir, i % 13 == 0 ? 0.0f : 3.0f);
        if (i % 17 == 0)
            dir[0] = 1.0f, dir[1] = dir[2] = 0.0f;
        seedBoth();
        ORIG_FN(f_cone, 0x4106d0)(dir, span, a);
        vecRandomCone(dir, span, b, lcg);
        calls++;
        if (memcmp(a, b, 12)) {
            if (bad < 4)
                printf("  cone #%d: %.9g %.9g %.9g / %.9g %.9g %.9g\n", i, a[0], a[1], a[2], b[0], b[1], b[2]);
            bad++;
        }
    }
    fails += line("vecRandom 0x4105f0/6d0", calls, bad);

    /* 0x4108d0, 0x52df40 */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float nv[3], a[3], b[3], p[3], q[3], t, per;
        int ns = (int)(rnd() % 20) + 1, r1, r2;
        randDir(nv, i % 11 == 0 ? 0.0f : fr(0.1f, 3.0f));
        if (i % 7 == 0)
            nv[0] = 0.8f, nv[1] = 0.6f, nv[2] = 0.0f;
        ORIG_FN(f_perp, 0x4108d0)(nv, a);
        vecPerpendicular(nv, b);
        calls++;
        if (memcmp(a, b, 12))
            bad++;
        randDir(p, 1.0f);
        randDir(q, 1.0f);
        t = fr(0.0f, 2.0f);
        per = fr(0.01f, 0.3f);
        if (i % 5 == 0)
            t = per * (float)(rnd() % 6);
        ORIG(int, 0x165c784) = ns;
        r1 = ORIG_FN(f_shot, 0x52df40)(p, q, t, per, a);
        r2 = burstShotPoint(p, q, t, per, ns, b);
        calls++;
        if (r1 != r2 || memcmp(a, b, 12))
            bad++;
    }
    fails += line("burstShot 0x4108d0/df40", calls, bad);

    /* 0x508fe0 */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float box[12], o[3], d[3], len;
        int r1, r2;
        randDir(box, 20.0f);
        for (k = 3; k < 12; k++)
            box[k] = fr(-3.0f, 3.0f);
        for (k = 0; k < 3; k++)
            o[k] = box[k] + fr(-6.0f, 6.0f);
        randDir(d, 1.0f);
        {
            double l = sqrt((double)d[0] * d[0] + (double)d[1] * d[1] + (double)d[2] * d[2]);
            if (l > 1e-3)
                for (k = 0; k < 3; k++)
                    d[k] = (float)(d[k] / l);
        }
        len = fr(0.0f, 15.0f);
        r1 = ORIG_FN(f_raybox, 0x508fe0)(o, d, box, len);
        r2 = burstRayBox(o, d, box, len);
        calls++;
        if (r1 != r2)
            bad++;
    }
    fails += line("burstRayBox 0x508fe0", calls, bad);

    /* 0x508400 (geometry) */
    patch((void *)0x40c4c0, ret1, 6, saved1);
    patch((void *)0x4870c0, ret0, 3, saved2);
    ORIG(int, 0x147d594) = 0;
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float m[16], hit[3], org[3], half[3], off[3], a[3] = {0}, b[3] = {0};
        float yaw = fr(-3.14f, 3.14f), pitch = fr(-0.4f, 0.4f);
        int r1, r2;
        memset(m, 0, sizeof(m));
        m[0] = cosf(yaw), m[2] = -sinf(yaw);
        m[4] = sinf(yaw) * sinf(pitch), m[5] = cosf(pitch), m[6] = cosf(yaw) * sinf(pitch);
        m[8] = sinf(yaw) * cosf(pitch), m[9] = -sinf(pitch), m[10] = cosf(yaw) * cosf(pitch);
        m[12] = fr(-50.0f, 50.0f), m[13] = fr(-5.0f, 5.0f), m[14] = fr(-50.0f, 50.0f), m[15] = 1.0f;
        half[0] = fr(0.1f, 0.4f), half[1] = fr(0.05f, 0.25f), half[2] = fr(0.05f, 0.2f);
        off[0] = fr(-0.05f, 0.05f), off[1] = fr(0.0f, 0.15f), off[2] = fr(-0.05f, 0.05f);
        for (k = 0; k < 3; k++) {
            hit[k] = m[12 + k] + fr(-1.5f, 1.5f);
            org[k] = m[12 + k] + fr(-12.0f, 12.0f);
        }
        if (i % 9 == 0)
            memcpy(org, hit, 12);
        memset(carObj, 0, sizeof(carObj));
        *(void **)(carObj + 0xe8) = carData;
        memcpy(carObj + 0xf8, m, sizeof(m));
        memcpy(carData + 0x5708, half, 12);
        memcpy(carData + 0x5714, off, 12);
        *(int *)(carData + 0x54) = 0;
        r1 = ORIG_FN(f_carhit, 0x508400)(carObj, hit, org, a);
        r2 = burstCarBoxHit(hit, org, m, half, off) != 0;
        if (r2)
            memcpy(b, hit, 12);
        calls++;
        if (r1 != r2 || memcmp(a, b, 12))
            bad++;
    }
    patch((void *)0x40c4c0, saved1, 6, NULL);
    patch((void *)0x4870c0, saved2, 3, NULL);
    fails += line("burstCarBox 0x508400", calls, bad);

    /* the particle callbacks */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        PARTICLE p1, p2;
        float hx1, hy1, hx2, hy2, dt = fr(0.0f, 0.05f), dyn = fr(0.0f, 8.0f), dynT = fr(0.0f, 2.0f), decay;
        float sc = fr(0.0f, 4.0f), ts = i % 10 == 0 ? 0.0f : fr(0.0f, 2.0f), att = fr(0.0f, 1.0f);
        unsigned c1, c2;
        double f;
        if (i % 10 == 1)
            dynT = 0.0f;
        decay = fr(0.5f, 1.0f);
        randParticle(&p1);
        p2 = p1;
        hx1 = hx2 = fr(0.0f, 30.0f);
        hy1 = hy2 = fr(0.0f, 30.0f);
        ORIG(float, 0x5761d8) = dyn;
        ORIG(float, 0x5761dc) = dynT;
        ORIG_FN(f_cb4, 0x52c750)(NULL, &p1, &hx1, &hy1);
        f = burstGrow(p2.life, p2.lifeLeft, dyn, dynT);
        hx2 = (float)(f * hx2);
        hy2 = (float)(f * hy2);
        calls++;
        if (memcmp(&hx1, &hx2, 4) || memcmp(&hy1, &hy2, 4))
            bad++;
        ORIG(float, 0x5761b8) = decay;
        ORIG_FN(f_upd, 0x52c860)(NULL, &p1, &dt);
        burstDustStep(&p2, dt, decay);
        calls++;
        if (memcmp(&p1, &p2, sizeof(p1)))
            bad++;
        randParticle(&p1);
        p2 = p1;
        ORIG(float, 0x57628c) = sc;
        ORIG(float, 0x576290) = ts;
        ORIG_FN(f_upd, 0x52cd30)(NULL, &p1, &dt);
        burstExplodeStep(&p2, dt, sc, ts);
        calls++;
        if (memcmp(&p1, &p2, sizeof(p1)))
            bad++;
        c1 = c2 = rnd() << 8 ^ rnd();
        ORIG(float, 0x165c758) = i % 12 == 0 ? 1.0f : att;
        ORIG_FN(f_cb5, 0x52cde0)(NULL, &p1, &hx1, &hy1, &c1);
        c2 = burstExplodeAlpha(p2.life, p2.lifeLeft, i % 12 == 0 ? 1.0f : att, c2);
        calls++;
        if (c1 != c2)
            bad++;
    }
    fails += line("burstParticles 0x52c7..", calls, bad);

    /* the footprints */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        DECAL d1, d2;
        float pos[3], nv[3], dir[3], size = fr(0.01f, 2.0f), life = fr(0.0f, 10.0f), fin, fout, dt;
        int useDir = rnd() % 3 == 0, alpha = (int)(rnd() & 0x1ff);
        for (k = 0; k < (int)sizeof(d1); k++)
            ((unsigned char *)&d1)[k] = (unsigned char)rnd();
        d2 = d1;
        randDir(pos, 50.0f);
        randDir(nv, 1.0f);
        if (i % 6 == 0)
            nv[0] = 0.0f, nv[1] = 1.0f, nv[2] = 0.0f;
        randDir(dir, 1.0f);
        fin = i % 8 == 0 ? 0.0f : fr(0.0f, life);
        fout = i % 7 == 0 ? 0.0f : fr(0.0f, life);
        ORIG_FN(f_decal, 0x478770)(&d1, pos, nv, size, useDir ? dir : NULL, alpha, (void *)0x1234, (void *)0x5678,
                                    life, fin, fout, (void *)0x9abc);
        decalSet(&d2, pos, nv, size, useDir ? dir : NULL, alpha, (TEXTURE *)0x1234, (DECALCB)0x5678, life, fin,
                 fout, (void *)0x9abc);
        calls++;
        if (memcmp(&d1, &d2, sizeof(d1))) {
            if (bad < 4)
                for (k = 0; k < (int)sizeof(d1); k += 4)
                    if (memcmp((char *)&d1 + k, (char *)&d2 + k, 4)) {
                        printf("  decalSet #%d: first difference at +0x%x\n", i, k);
                        break;
                    }
            bad++;
        }
        for (k = 0; k < 6; k++) {
            int r1, r2;
            d1.timeLeft = d2.timeLeft = k == 5 ? -0.01f : fr(-0.1f, life + 0.5f);
            dt = fr(0.0f, 0.05f);
            ORIG(float, 0x710ed8) = dt;
            r1 = ORIG_FN(f_dstep, 0x4789f0)(&d1);
            r2 = decalStep(&d2, dt);
            calls++;
            if (r1 != r2 || memcmp(&d1, &d2, sizeof(d1)))
                bad++;
        }
    }
    fails += line("decal 0x478770/89f0", calls, bad);
    return fails;
}
