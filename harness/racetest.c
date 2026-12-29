/* The race logic's leaf functions against the mapped original (src\game\racemath.c):
 *  - the corridor 0x4e9af0 between two fake MARK objects (position at + 0x90, no keys: 0x4e9d90 then returns the
 *    defaults 0x14b100c / 0x14b1010 / 0x14b1014, set here);
 *  - the containment test 0x4ebcb0 with a fake car object (matrix at + 0xf8) in a racer record;
 *  - the track distances 0x4ebad0, 0x4ebb00 (track length 0x14b1008), 0x4eb7a0, 0x4eb7c0;
 *  - the checkpoint distance as 0x4eb6c0 stores it (record + 0x54 / + 0x58; the "beside" flag + 0x5c is preset so
 *    that no message is sent), with one checkpoint in the table 0x14ad3e0 (count 0x14b1000, valid 0x14b1004);
 *  - the average speed 0x4eae00 and the placing order 0x4eaee0 on random 100-byte records (mode 0x149afb4, laps
 *    0x149af54, flags 0x149a710);
 *  - the rectangle scaling 0x4b13c0.
 * Floats are compared bit for bit. (In this 32-bit build RACERREC has the original's layout.) */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "racelogic.h"

typedef char racerec_size_check[sizeof(RACERREC) == 100 ? 1 : -1];
typedef char racecp_size_check[sizeof(RACECP) == 0x894 ? 1 : -1];

static unsigned s_seed = 4711;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return s_seed >> 8;
}

static float fr(float lo, float hi)
{
    return lo + (hi - lo) * (float)(rnd() & 0xffffff) / 16777216.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

static void randCorridor(float *c, float *a, float *b)
{
    int k;
    for (k = 0; k < 3; k++) {
        a[k] = fr(-200.0f, 200.0f);
        b[k] = a[k] + fr(-40.0f, 40.0f);
    }
    a[1] = fr(-5.0f, 20.0f);
    b[1] = a[1] + fr(-3.0f, 3.0f);
    corridorBuild(c, a, b, fr(0.5f, 6.0f), fr(0.5f, 3.0f), fr(0.0f, 0.5f));
    c[14] = fr(0.0f, 900.0f);
}

int test_race(int iters)
{
    typedef int (__cdecl *f_build)(float *, void *, void *);
    typedef int (__cdecl *f_contains)(void *, const float *, float *);
    typedef void (__cdecl *f_dist)(float, float, float, float, float *, float *);
    typedef int (__cdecl *f_distw)(float, float, float, float, float *, float *);
    typedef double (__cdecl *f_abs)(int, float);
    typedef void (__cdecl *f_rec)(void *);
    typedef int (__cdecl *f_cmp)(const void *, const void *);
    typedef int (__cdecl *f_scale)(float *, float);
    static unsigned char markA[0x200], markB[0x200], obj[0x200];
    long calls, bad;
    int i, fails = 0, n = iters > 20000 ? 20000 : iters;

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float *a = (float *)(markA + 0x90), *b = (float *)(markB + 0x90), c1[17], c2[17], w, h, e;
        int k, r1, r2;
        for (k = 0; k < 3; k++) {
            a[k] = fr(-300.0f, 300.0f);
            b[k] = i % 13 == 0 ? a[k] : a[k] + fr(-50.0f, 50.0f);
        }
        if (i % 17 == 0)
            b[0] = a[0], b[2] = a[2];       /* straight up: the up axis degenerates */
        if (i % 19 == 0)
            b[0] = a[0] + 1.0f, b[1] = a[1], b[2] = a[2];   /* a unit direction */
        w = fr(0.1f, 8.0f), h = fr(0.1f, 4.0f), e = fr(0.0f, 1.0f);
        ORIG(float, 0x14b100c) = w;
        ORIG(float, 0x14b1010) = h;
        ORIG(float, 0x14b1014) = e;
        memset(c1, 0, sizeof(c1));
        memset(c2, 0, sizeof(c2));
        r1 = ORIG_FN(f_build, 0x4e9af0)(c1, markA, markB);
        r2 = corridorBuild(c2, a, b, w, h, e);
        calls++;
        if (r1 != r2 || memcmp(c1, c2, sizeof(c1)))
            bad++;
    }
    fails += line("corridorBuild", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float c[17], a[3], b[3], *pos = (float *)(obj + 0xf8 + 0x30), f1 = -9.0f, f2 = -9.0f, t, u, v;
        RACERREC rec;
        int k, r1, r2;
        randCorridor(c, a, b);
        t = fr(-0.2f, 1.2f), u = fr(-0.7f, 0.7f), v = fr(-0.7f, 0.7f);
        if (i % 5 == 0)
            u = fr(-0.45f, 0.45f), v = fr(-0.45f, 0.45f);
        for (k = 0; k < 3; k++)
            pos[k] = a[k] + c[3 + k] * c[12] * t + c[6 + k] * u + c[9 + k] * v;
        memset(&rec, 0, sizeof(rec));
        rec.car = (RACECAR *)obj;
        r1 = ORIG_FN(f_contains, 0x4ebcb0)(&rec, c, &f1);
        r2 = corridorContains(pos, c, &f2);
        calls++;
        if (r1 != r2 || memcmp(&f1, &f2, 4))
            bad++;
    }
    fails += line("corridorContains", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float cum = fr(0.0f, 900.0f), len = fr(0.0f, 60.0f), frac = fr(0.0f, 1.0f), at = fr(0.0f, 1000.0f);
        float L = fr(100.0f, 1000.0f), d1 = 0, t1 = 0, d2 = 0, t2 = 0;
        int r1, r2;
        ORIG_FN(f_dist, 0x4ebad0)(cum, len, frac, at, &d1, &t1);
        corridorDistance(cum, len, frac, at, &d2, &t2);
        calls++;
        if (memcmp(&d1, &d2, 4) || memcmp(&t1, &t2, 4))
            bad++;
        ORIG(float, 0x14b1008) = L;
        d1 = t1 = d2 = t2 = 0.0f;
        r1 = ORIG_FN(f_distw, 0x4ebb00)(cum, len, frac, at, &d1, &t1);
        r2 = corridorDistanceWrapped(cum, len, frac, at, L, &d2, &t2);
        calls++;
        if (r1 != r2 || memcmp(&d1, &d2, 4) || memcmp(&t1, &t2, 4))
            bad++;
        {
            int lap = (int)(rnd() % 22);
            float x = fr(-50.0f, 1000.0f), a1, a2;
            a1 = (float)ORIG_FN(f_abs, 0x4eb7a0)(lap, x);
            a2 = (float)raceAbsDistance(L, lap, x);
            calls++;
            if (memcmp(&a1, &a2, 4))
                bad++;
            a1 = (float)ORIG_FN(f_abs, 0x4eb7c0)(lap, x);
            a2 = (float)raceLapDistance(L, lap, x);
            calls++;
            if (memcmp(&a1, &a2, 4))
                bad++;
        }
    }
    fails += line("raceDistances", calls, bad);

    calls = bad = 0;
    ORIG(int, 0x14b1000) = 2;           /* two checkpoints, the table valid */
    ORIG(int, 0x14b1004) = 1;
    for (i = 0; i < n; i++) {
        float *pos = (float *)(obj + 0xf8 + 0x30), *cp = ORIG_PTR(float, 0x14ad3e0), d;
        RACERREC rec;
        int k;
        for (k = 0; k < 3; k++) {
            cp[k] = fr(-300.0f, 300.0f);
            pos[k] = cp[k] + fr(-6.0f, 6.0f);
        }
        memset(&rec, 0, sizeof(rec));
        rec.car = (RACECAR *)obj;
        rec.nextCp = 0;
        rec.minDist = i % 3 ? fr(0.0f, 8.0f) : 2e6f;
        rec.besideDone = 1;
        d = racePointDist(cp, pos);
        {
            float m = rec.minDist < d ? rec.minDist : d;
            ORIG_FN(f_rec, 0x4eb6c0)(&rec);
            calls++;
            if (memcmp(&rec.distToCp, &d, 4) || memcmp(&rec.minDist, &m, 4))
                bad++;
        }
    }
    ORIG(int, 0x14b1000) = 0;
    ORIG(int, 0x14b1004) = 0;
    fails += line("racePointDist", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        RACERREC a, b;
        int mode = i % 9 == 0 ? 10 : 1 + (int)(rnd() % 5), laps = 1 + (int)(rnd() % 20);
        unsigned flags = i % 11 == 0 ? 0x40u : 0u;
        float L = fr(100.0f, 1000.0f);
        memset(&a, 0, sizeof(a));
        a.state = (int)(rnd() % 3);
        a.lap = (int)(rnd() % 9);
        a.lapDist = fr(-20.0f, 1000.0f);
        a.raceTime = i % 7 == 0 ? 0.0f : fr(0.0f, 400.0f);
        a.avgSpeed = fr(0.0f, 20.0f);
        b = a;
        ORIG(int, 0x149afb4) = mode;
        ORIG(int, 0x149af54) = laps;
        ORIG(unsigned, 0x149a710) = flags;
        ORIG(float, 0x14b1008) = L;
        ORIG_FN(f_rec, 0x4eae00)(&a);
        raceAvgSpeed(&b, L, mode, mode == 1 ? laps : mode == 4 ? 3 : mode == 5 ? 5 : mode == 10 ? 0x7fffffff : 19,
                     flags);
        calls++;
        if (memcmp(&a, &b, sizeof(a)))
            bad++;
    }
    ORIG(unsigned, 0x149a710) = 0;
    fails += line("raceAvgSpeed", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        RACERREC a, b;
        int mode = i % 5 == 0 ? 10 : 1;
        memset(&a, 0, sizeof(a));
        memset(&b, 0, sizeof(b));
        a.state = (int)(rnd() % 3);
        b.state = i % 3 ? a.state : (int)(rnd() % 3);
        a.place = (int)(rnd() % 6), b.place = (int)(rnd() % 6);
        a.raceTime = fr(0.0f, 300.0f), b.raceTime = i % 7 ? fr(0.0f, 300.0f) : a.raceTime;
        a.total = fr(-500.0f, 500.0f), b.total = i % 7 ? fr(-500.0f, 500.0f) : a.total;
        ORIG(int, 0x149afb4) = mode;
        calls++;
        if (ORIG_FN(f_cmp, 0x4eaee0)(&a, &b) != racerCompareMode(&a, &b, mode))
            bad++;
    }
    fails += line("racerCompare", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float r1[4], r2[4], s = i % 9 == 0 ? 1.0f : i % 13 == 0 ? 0.0f : fr(-0.1f, 1.5f);
        int a, b;
        r1[0] = fr(0.0f, 1.0f), r1[1] = fr(0.0f, 1.0f), r1[2] = r1[0] + fr(0.0f, 0.7f), r1[3] = r1[1] + fr(0.0f, 0.3f);
        memcpy(r2, r1, sizeof(r1));
        a = ORIG_FN(f_scale, 0x4b13c0)(r1, s);
        b = rectScaleAboutCentre(r2, s);
        calls++;
        if (a != b || memcmp(r1, r2, sizeof(r1)))
            bad++;
    }
    fails += line("rectScaleCentre", calls, bad);

    /* the gauges' values: 0x50b570 / 0x50b8b0 with a fake '$CAR' object (class tag + 0xec, car data + 0xe8: the
     * velocity + 0x58e0, the model + 0x54, the resonator level + 0xe454 + model * 0xb0) and the ENGINE table
     * 0x14c5010 (0x4c bytes a model: + 0xc the top speed, + 0x2c the resonators' factors) */
    {
        typedef double (__cdecl *f_car)(void *);
        static unsigned char car[0x200], cd[0x10000];
        *(void **)(car + 0xe8) = cd;
        *(unsigned *)(car + 0xec) = 0x24434152u;
        calls = bad = 0;
        for (i = 0; i < n; i++) {
            float *v = (float *)(cd + 0x58e0), s = i % 4 == 0 ? 1.0f : fr(0.0f, 25.0f);
            double d1, d2;
            v[0] = fr(-1.0f, 1.0f) * s, v[1] = fr(-1.0f, 1.0f) * s * (i % 3 ? 1.0f : 0.2f), v[2] = fr(-1.0f, 1.0f) * s;
            if (i % 23 == 0)
                v[0] = v[2] = 0.0f;                 /* straight up / down */
            if (i % 29 == 0)
                v[0] = v[1] = v[2] = 0.0f;
            if (i % 31 == 0) {                      /* a unit vector */
                float l = (float)sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                if (l > 0.0f)
                    v[0] /= l, v[1] /= l, v[2] /= l;
            }
            d1 = ORIG_FN(f_car, 0x50b570)(car);
            d2 = gaugeSpeedKmh(v);
            calls++;
            if (memcmp(&d1, &d2, 8))
                bad++;
        }
        fails += line("gaugeSpeedKmh", calls, bad);

        calls = bad = 0;
        for (i = 0; i < n; i++) {
            int model = (int)(rnd() % 3), lvl = (int)(rnd() % 4);
            float *eng = ORIG_PTR(float, 0x14c5010 + model * 0x4c), top = fr(-5.0f, 80.0f), fac = fr(0.5f, 1.5f);
            float keepTop = eng[3], keepFac = eng[11 + lvl];
            double d1, d2;
            *(int *)(cd + 0x54) = model;
            *(int *)(cd + 0xe454 + model * 0xb0) = lvl;
            eng[3] = top;
            eng[11 + lvl] = fac;
            d1 = ORIG_FN(f_car, 0x50b8b0)(car);
            d2 = gaugeSpeedMark(top, fac);
            eng[3] = keepTop;
            eng[11 + lvl] = keepFac;
            calls++;
            if (memcmp(&d1, &d2, 8))
                bad++;
        }
        fails += line("gaugeSpeedMark", calls, bad);
    }

    /* the dials' sectors 0x4b28a0 / 0x4b2ad0 */
    {
        typedef int (__cdecl *f_secA)(float, const float *, const float *, float *, float *, int *);
        typedef int (__cdecl *f_secB)(float, const float *, const float *, float *, float *, int *, int);
        static const float special[] = {-225.0f, -135.0f, -45.0f, -35.0f, 45.0f, 135.0f, 0.0f, 90.0f, -90.0f, 180.0f};
        calls = bad = 0;
        for (i = 0; i < n; i++) {
            float rect[4], centre[2], uv1[8], uv2[8], p1[8], p2[8], ang;
            int n1 = -1, n2 = -1, r1, r2, flag = (int)(rnd() & 1);
            ang = i % 6 == 0 ? special[rnd() % 10] : i % 6 == 1 ? special[rnd() % 10] + fr(-1e-5f, 1e-5f)
                                                                 : fr(-300.0f, 200.0f);
            rect[0] = fr(-0.2f, 0.9f), rect[1] = fr(0.0f, 0.9f);
            rect[2] = rect[0] + fr(0.05f, 0.5f), rect[3] = rect[1] + fr(0.05f, 0.5f);
            centre[0] = (rect[0] + rect[2]) * 0.5f, centre[1] = (rect[3] + rect[1]) * 0.5f;
            memset(uv1, 0, sizeof(uv1)), memset(uv2, 0, sizeof(uv2));
            memset(p1, 0, sizeof(p1)), memset(p2, 0, sizeof(p2));
            r1 = ORIG_FN(f_secA, 0x4b28a0)(ang, rect, centre, uv1, p1, &n1);
            r2 = dialSectorA(ang, rect, centre, uv2, p2, &n2);
            calls++;
            if (r1 != r2 || n1 != n2 || memcmp(uv1, uv2, sizeof(uv1)) || memcmp(p1, p2, sizeof(p1)))
                bad++;
            memset(uv1, 0, sizeof(uv1)), memset(uv2, 0, sizeof(uv2));
            memset(p1, 0, sizeof(p1)), memset(p2, 0, sizeof(p2));
            n1 = n2 = -1;
            r1 = ORIG_FN(f_secB, 0x4b2ad0)(ang, rect, centre, uv1, p1, &n1, flag);
            r2 = dialSectorB(ang, rect, centre, uv2, p2, &n2, flag);
            calls++;
            if (r1 != r2 || n1 != n2 || memcmp(uv1, uv2, sizeof(uv1)) || memcmp(p1, p2, sizeof(p1)))
                bad++;
        }
        fails += line("dialSectors", calls, bad);
    }
    return fails;
}
