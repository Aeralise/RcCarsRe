/* The noise generator (src\math\noise.c) and the stone wind (src\game\windmath.c) against the mapped original, bit
 * for bit:
 *  - 0x49db40(0, n) (with 0x49dc40's permutation) against noiseCreate: the flags, the permutation and the random
 *    generator's seed after it;
 *  - 0x49d970 (type 0: 0x49dcf0) against noiseInit: the gradients and the seed after;
 *  - 0x49d990 (type 0: 0x49df90) against noiseValue on random points, with the flags 2 (as made), 0 and 1;
 *  - 0x50d560 against stoneWind on a fake stone (instance + 0xe8 -> data: + 0x3c the generator, + 0x44 the time,
 *    + 0x4c the home, + 0xf0 the mass, + 0x180 the body's place; instance + 0xf8 the matrix).
 * The function table 0x1493d30 is filled for type 0 as 0x49d9c0 does (entry size 0xc, 0x49dcf0, 0x49df90). The
 * original's rand() is the generator at 0x54826e with its seed at 0x57a934 (srand 0x548264 writes it); the rebuilt
 * side draws from the same generator on its own copy of the seed (noiseSetRandom). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "noise.h"

static unsigned s_seed = 49950101;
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

static unsigned s_lcg;
static void lcgSeed(unsigned s)
{
    s_lcg = s;
}

static int lcgNext(void)
{
    s_lcg = s_lcg * 0x343fdu + 0x269ec3u;
    return (int)(s_lcg >> 16) & 0x7fff;
}

/* a point: anywhere, near whole numbers, negative, or with large coordinates */
static void randPoint(float *p, int i)
{
    int k;
    for (k = 0; k < 3; k++) {
        if (i % 7 == 0)
            p[k] = (float)((int)(rnd() % 200) - 100) + fr(-1e-05f, 1e-05f);
        else if (i % 11 == 0)
            p[k] = fr(-1e5f, 1e5f);
        else if (i % 13 == 0)
            p[k] = (float)((int)(rnd() % 40) - 20);
        else
            p[k] = fr(-300.0f, 300.0f);
    }
}

int test_noise(int iters)
{
    typedef NOISE *(__cdecl *f_create)(int, int);
    typedef void (__cdecl *f_init)(NOISE *, unsigned);
    typedef double (__cdecl *f_value)(NOISE *, const float *);
    typedef void (__cdecl *f_free)(NOISE *);
    typedef void (__cdecl *f_wind)(void *, float, int *, float *, float *);
    unsigned saved[4], savedSeed;
    long calls, bad, ccalls = 0, cbad = 0, icalls = 0, ibad = 0;
    int i, k, fails = 0, nGen = iters / 200 + 4;
    NOISE *o = NULL, *r = NULL;
    for (k = 0; k < 4; k++)
        saved[k] = ORIG(unsigned, 0x1493d30 + 4 * k);
    savedSeed = ORIG(unsigned, 0x57a934);
    ORIG(unsigned, 0x1493d30) = 0xc;            /* 0x49d9c0's type 0 entry */
    ORIG(unsigned, 0x1493d34) = 0x49dcf0;
    ORIG(unsigned, 0x1493d38) = 0x49df90;
    noiseSetRandom(lcgSeed, lcgNext);

    /* 0x49db40 / 0x49d970 */
    for (i = 0; i < nGen; i++) {
        int n = i == 0 ? 0x100 : i % 3 == 0 ? 1 << (rnd() % 11) : 1 + (int)(rnd() % 700);
        unsigned seed = i % 4 == 0 ? 0 : rnd();
        int same;
        ORIG(unsigned, 0x57a934) = s_lcg = rnd();
        o = ORIG_FN(f_create, 0x49db40)(0, n);
        r = noiseCreate(0, n);
        ccalls++;
        same = o && r && o->flags == r->flags && o->n == r->n && o->type == r->type &&
               !memcmp(o->perm, r->perm, (size_t)n * 4) && ORIG(unsigned, 0x57a934) == s_lcg;
        if (!same) {
            if (cbad++ < 3)
                printf("  0x49db40(0, %i): differs\n", n);
        } else {
            ORIG_FN(f_init, 0x49d970)(o, seed);
            noiseInit(r, seed);
            icalls++;
            if (memcmp(o->grad, r->grad, (size_t)n * 12) || ORIG(unsigned, 0x57a934) != s_lcg) {
                if (ibad++ < 3)
                    printf("  0x49d970(n %i, seed %u): differs\n", n, seed);
            }
        }
        if (i < nGen - 1) {
            if (o)
                ORIG_FN(f_free, 0x49dc00)(o);
            noiseFree(r);
        }
    }
    fails += line("noiseCreate", ccalls, cbad);
    fails += line("noiseInit", icalls, ibad);
    if (!o || !r || o->n != r->n) {
        printf("  (no generator to evaluate)\n");
        return 1;
    }

    /* 0x49d990 on the last generator pair */
    calls = bad = 0;
    for (i = 0; i < iters; i++) {
        float p[3];
        double v1, v2;
        unsigned fl = i % 5 == 0 ? 0 : i % 5 == 1 ? 1 : i % 5 == 2 ? 3 : 2;
        randPoint(p, i);
        o->flags = r->flags = fl;
        v1 = ORIG_FN(f_value, 0x49d990)(o, p);
        v2 = noiseValue(r, p);
        calls++;
        if (memcmp(&v1, &v2, sizeof(v1))) {
            if (bad++ < 3)
                printf("  0x49d990(%g %g %g, flags %u): %.17g / %.17g\n", p[0], p[1], p[2], fl, v1, v2);
        }
    }
    o->flags = r->flags = 2;
    fails += line("noiseValue", calls, bad);

    /* 0x50d560 */
    calls = bad = 0;
    for (i = 0; i < iters; i++) {
        unsigned char *inst = (unsigned char *)calloc(1, 0x200), *data = (unsigned char *)calloc(1, 0x4f4);
        float *m = (float *)(inst + 0xf8), pts1[4][3], f1[4][3], pts2[4][3], f2[4][3], t2, home[3], pt[3], mass, dt;
        int n1 = i % 3, n2 = n1;
        memset(pts1, 0, sizeof(pts1));
        memset(f1, 0, sizeof(f1));
        memcpy(pts2, pts1, sizeof(pts1));
        memcpy(f2, f1, sizeof(f1));
        *(unsigned char **)(inst + 0xe8) = data;
        for (k = 0; k < 16; k++)
            m[k] = fr(-1.0f, 1.0f);
        for (k = 0; k < 3; k++) {
            m[12 + k] = fr(-80.0f, 80.0f);
            pt[k] = fr(-80.0f, 80.0f);
            home[k] = i % 4 == 0 ? m[12 + k] + fr(-6.0f, 6.0f) : i % 9 == 0 ? m[12 + k] : fr(-80.0f, 80.0f);
        }
        if (i % 17 == 0)
            home[1] = m[13] + 1.0f, home[0] = m[12], home[2] = m[14];
        mass = i % 23 == 0 ? 0.0f : fr(0.01f, 5.0f);
        dt = i % 19 == 0 ? 0.0f : fr(0.0f, 0.05f);
        t2 = i % 8 == 0 ? (float)(rnd() % 50) : fr(-10.0f, 400.0f);
        *(NOISE **)(data + 0x3c) = o;
        *(float *)(data + 0x44) = t2;
        memcpy(data + 0x4c, home, 12);
        *(float *)(data + 0xf0) = mass;
        memcpy(data + 0x180, pt, 12);
        ORIG_FN(f_wind, 0x50d560)(inst, dt, &n1, &pts1[0][0], &f1[0][0]);
        stoneWind(r, &t2, dt, mass, pt, home, m, &n2, pts2, f2);
        calls++;
        if (n1 != n2 || memcmp(pts1, pts2, sizeof(pts1)) || memcmp(f1, f2, sizeof(f1)) ||
            memcmp(data + 0x44, &t2, 4)) {
            if (bad++ < 3)
                printf("  0x50d560 #%i: forces %g %g %g / %g %g %g, %g %g %g / %g %g %g\n", i, f1[n1 - 2][0],
                       f1[n1 - 2][1], f1[n1 - 2][2], f2[n2 - 2][0], f2[n2 - 2][1], f2[n2 - 2][2], f1[n1 - 1][0],
                       f1[n1 - 1][1], f1[n1 - 1][2], f2[n2 - 1][0], f2[n2 - 1][1], f2[n2 - 1][2]);
        }
        free(inst);
        free(data);
    }
    fails += line("stoneWind", calls, bad);

    ORIG_FN(f_free, 0x49dc00)(o);
    noiseFree(r);
    noiseSetRandom(NULL, NULL);
    for (k = 0; k < 4; k++)
        ORIG(unsigned, 0x1493d30 + 4 * k) = saved[k];
    ORIG(unsigned, 0x57a934) = savedSeed;
    return fails;
}
