/* More of the cars' effects' leaf functions against the mapped original (src\game\sfxmath.c):
 *  - the exhaust: the draw callback 0x5304a0 (DynamicScale 0x576560, ExplodeAlpha 0x165ca94) against exhaustGrow /
 *    exhaustAlpha, the update 0x530970 (SpeedAtt 0x576568, the game mode 0x4a4db0) against exhaustUpdate, the
 *    resonator end 0x50be30 (on a made-up car object: class '$CAR' at + 0xec, its data at + 0xe8 with + 0x80 = -1,
 *    the model + 0x54, the upgrades' record + 0xe454 + model * 0xb0, the matrix + 0xf8) against exhaustPoint. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "carsfx.h"
#include "part.h"
#include "cardust.h"
#include "carexh.h"

static unsigned s_seed = 90210;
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

static int test_exhaust(int n)
{
    typedef int (__cdecl *f_draw)(void *, void *, float *, float *, unsigned *);
    typedef int (__cdecl *f_upd)(void *, void *, float *);
    typedef int (__cdecl *f_mode)(void);
    typedef int (__cdecl *f_point)(void *, void *, int, float *, float *);
    long calls = 0, bad = 0;
    int i, k, fails = 0;
    float savedK = ORIG(float, 0x576560), savedA = ORIG(float, 0x165ca94), savedAtt = ORIG(float, 0x576568);
    unsigned char *obj, *data;

    for (i = 0; i < n; i++) {
        EMITTER e;
        PARTICLE p;
        float hx = fr(0.0f, 0.3f), hy = fr(0.0f, 0.3f), hx2 = hx, hy2 = hy, kk = i % 3 == 0 ? fr(0.5f, 40.0f) : 30.3f;
        float al = i % 4 == 0 ? fr(0.0f, 1.0f) : 0.09f;
        unsigned col = rnd() << 8 ^ rnd(), col2 = col;
        double f;
        memset(&e, 0, sizeof(e));
        memset(&p, 0, sizeof(p));
        p.flags = rnd() & 0x1f;
        p.life = fr(0.01f, 1.5f);
        p.lifeLeft = i % 11 == 0 ? p.life + fr(0.0f, 0.1f) : fr(0.0f, p.life);
        ORIG(float, 0x576560) = kk;
        ORIG(float, 0x165ca94) = al;
        ORIG_FN(f_draw, 0x5304a0)(&e, &p, &hx, &hy, &col);
        f = exhaustGrow(p.life, p.lifeLeft, kk);
        hx2 = (float)(f * hx2);
        hy2 = (float)(f * hy2);
        if (p.flags & PF_EXH_BURST)
            col2 = exhaustAlpha(col2, al);
        calls++;
        if (memcmp(&hx, &hx2, 4) || memcmp(&hy, &hy2, 4) || col != col2)
            bad++;
    }
    fails += line("exhaustDraw", calls, bad);
    ORIG(float, 0x576560) = savedK;
    ORIG(float, 0x165ca94) = savedA;

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        EMITTER e;
        PARTICLE p1, p2;
        float dt = fr(0.001f, 0.03f), dt1, att = i % 5 == 0 ? fr(0.01f, 1.0f) : 0.1f;
        int mode = ORIG_FN(f_mode, 0x4a4db0)(), r1, r2;
        memset(&e, 0, sizeof(e));
        e.accel[0] = i % 4 == 0 ? fr(-2.0f, 2.0f) : 0.0f;
        e.accel[1] = fr(-10.0f, 10.0f);
        e.accel[2] = i % 4 == 0 ? fr(-2.0f, 2.0f) : 0.0f;
        memset(&p1, 0, sizeof(p1));
        p1.flags = i % 10 == 0 ? PF_BEHIND : (rnd() & 3);
        p1.twist = (rnd() & 1) ? fr(0.5f, 2.0f) : -fr(0.5f, 2.0f);
        p1.angle = fr(-180.0f, 180.0f);
        p1.life = 1.0f;
        p1.lifeLeft = fr(0.0f, 1.0f);
        for (k = 0; k < 3; k++) {
            p1.pos[k] = fr(-50.0f, 50.0f);
            p1.vel[k] = fr(-10.0f, 10.0f);
        }
        p2 = p1;
        dt1 = dt;
        ORIG(float, 0x576568) = att;
        r1 = ORIG_FN(f_upd, 0x530970)(&e, &p1, &dt1);
        r2 = exhaustUpdate(&p2, e.accel, dt, att, mode);
        calls++;
        if (r1 != r2 || memcmp(&p1, &p2, sizeof(p1)))
            bad++;
    }
    fails += line("exhaustUpdate", calls, bad);
    ORIG(float, 0x576568) = savedAtt;

    calls = bad = 0;
    obj = (unsigned char *)calloc(1, 0x2a0);
    data = (unsigned char *)calloc(1, 0xe454 + 3 * 0xb0);
    if (!obj || !data)
        return fails + line("exhaustPoint", 1, 1);
    *(unsigned *)(obj + 0xec) = 0x24434152;
    *(void **)(obj + 0xe8) = data;
    *(int *)(data + 0x80) = -1;
    for (i = 0; i < n; i++) {
        int model = (int)(rnd() % 3), engine = (int)(rnd() & 3);
        unsigned char *upg = data + 0xe454 + model * 0xb0;
        float *m = (float *)(obj + 0xf8), p1[3], d1[3], p2[3], d2[3];
        float *endPos = (float *)(upg + 0x10), *endDir = (float *)(upg + 0x40);
        int r;
        *(int *)(data + 0x54) = model;
        *(int *)upg = engine;
        for (k = 0; k < 16; k++)
            m[k] = k < 12 ? fr(-1.0f, 1.0f) : k < 15 ? fr(-80.0f, 80.0f) : 1.0f;
        for (k = 0; k < 12; k++) {
            endPos[k] = fr(-0.5f, 0.5f);
            endDir[k] = fr(-1.0f, 1.0f);
        }
        memset(p1, 0, sizeof(p1));
        memset(d1, 0, sizeof(d1));
        r = ORIG_FN(f_point, 0x50be30)(obj, obj, 0, p1, d1);
        exhaustPoint(m, endPos + engine * 3, endDir + engine * 3, p2, d2);
        calls++;
        if (r != 1 || memcmp(p1, p2, sizeof(p1)) || memcmp(d1, d2, sizeof(d1)))
            bad++;
    }
    fails += line("exhaustPoint", calls, bad);
    free(obj);
    free(data);
    return fails;
}

/* The dirt: 0x507f30 on a made-up car (its data at + 0xe8; the pass's block at data + 0x5ca8: the factor + 0x38)
 * against dirtFactor, and 0x531d90 as a whole against dirtIndex + dirtFactor. For the latter the original's
 * "is it a player's car" (0x4870c0) is patched to return the made-up car and the configuration read (0x404770,
 * whose lists do not exist in the mapped image) to give 1; the dirt table 0x165cac8 gets made-up texture
 * pointers that carry their index, the forced index 0x165cbc4 / 0x165cbc8 is set here. */
static int test_dirt(int n)
{
    typedef void (__cdecl *f_store)(void *, void *, void *, void *, void *, void *, void *, float);
    typedef void (__cdecl *f_upd)(void *);
    static const unsigned char cfgPatch[16] = {0x8b, 0x44, 0x24, 0x10, 0xc7, 0x00, 1, 0, 0, 0, 0xb8, 1, 0, 0, 0, 0xc3};
    static void *s_car;
    unsigned char plrPatch[6], cfgSaved[16], plrSaved[6], tabSaved[0x54 * 3];
    long calls = 0, bad = 0;
    int i, k, fails = 0, savedForced = ORIG(int, 0x165cbc4), savedIdx = ORIG(int, 0x165cbc8);
    unsigned char *obj = (unsigned char *)calloc(1, 0x2a0), *data = (unsigned char *)calloc(1, 0x6000);
    float sfx[6];
    DWORD old;
    if (!obj || !data)
        return line("dirtFactor", 1, 1);
    *(void **)(obj + 0xe8) = data;
    *(void **)(data + 0x5d40) = sfx;

    for (i = 0; i < n; i++) {
        float blend = i % 7 == 0 ? fr(-0.2f, 1.2f) : fr(0.0f, 1.0f), f1, f2;
        memset(data + 0x5ca8, 0, 0x40);
        *(float *)(data + 0x5ca8 + 0x38) = -1.0f;
        ORIG_FN(f_store, 0x507f30)(obj, (void *)0x100, (void *)0x200, (void *)0x300, NULL, NULL, NULL, blend);
        f1 = *(float *)(data + 0x5ca8 + 0x38);
        f2 = dirtFactor(blend);
        calls++;
        if (memcmp(&f1, &f2, 4) || *(int *)(data + 0x5ca8 + 0x18) != 1)
            bad++;
    }
    fails += line("dirtFactor", calls, bad);

    calls = bad = 0;
    s_car = obj;
    plrPatch[0] = 0xa1;                     /* mov eax, [s_car]; ret */
    *(void **)(plrPatch + 1) = &s_car;
    plrPatch[5] = 0xc3;
    memcpy(tabSaved, (void *)0x165cac8, sizeof(tabSaved));
    VirtualProtect((void *)0x404770, 16, PAGE_EXECUTE_READWRITE, &old);
    memcpy(cfgSaved, (void *)0x404770, 16);
    memcpy((void *)0x404770, cfgPatch, 16);
    VirtualProtect((void *)0x4870c0, 6, PAGE_EXECUTE_READWRITE, &old);
    memcpy(plrSaved, (void *)0x4870c0, 6);
    memcpy((void *)0x4870c0, plrPatch, 6);
    FlushInstructionCache(GetCurrentProcess(), (void *)0x404770, 16);
    FlushInstructionCache(GetCurrentProcess(), (void *)0x4870c0, 6);
    for (i = 0; i < n; i++) {
        int model = (int)(rnd() % 3), count = 1 + (int)(rnd() % 9), forced = i % 9 == 0, fidx = (int)(rnd() % 7);
        int *tab = (int *)(0x165cac8 + model * 0x54), idx, a0;
        float level = i % 6 == 0 ? fr(2900.0f, 3100.0f) : i % 11 == 0 ? 0.0f : fr(0.0f, 3000.0f), blend, f1, f2;
        if (forced && count < 2)
            count = 2;                      /* (a forced index with one texture reads before the table) */
        tab[0] = count;
        for (k = 0; k < 10; k++) {
            tab[1 + k] = 0x1000 + k;        /* A[k] */
            tab[11 + k] = 0x2000 + k;       /* B[k] */
        }
        ORIG(int, 0x165cbc4) = forced;
        ORIG(int, 0x165cbc8) = fidx;
        *(int *)(data + 0x54) = model;
        sfx[4] = level;
        memset(data + 0x5ca8, 0, 0x40);
        *(int *)(data + 0x5cc8) = 0x100;    /* the base skin */
        *(float *)(data + 0x5ce0) = -1.0f;
        ORIG_FN(f_upd, 0x531d90)(obj);
        a0 = *(int *)(data + 0x5ccc);
        f1 = *(float *)(data + 0x5ce0);
        idx = dirtIndex(level, count, forced, fidx, &blend);
        f2 = dirtFactor(blend);
        calls++;
        if (a0 != 0x1000 + idx || *(int *)(data + 0x5cd0) != 0x1000 + idx + 1 || memcmp(&f1, &f2, 4))
            bad++;
    }
    fails += line("dirtIndex", calls, bad);
    memcpy((void *)0x404770, cfgSaved, 16);
    memcpy((void *)0x4870c0, plrSaved, 6);
    FlushInstructionCache(GetCurrentProcess(), (void *)0x404770, 16);
    FlushInstructionCache(GetCurrentProcess(), (void *)0x4870c0, 6);
    memcpy((void *)0x165cac8, tabSaved, sizeof(tabSaved));
    ORIG(int, 0x165cbc4) = savedForced;
    ORIG(int, 0x165cbc8) = savedIdx;
    free(obj);
    free(data);
    return fails;
}

int test_sfx3(int iters);           /* harness\sfx3test.c: the car's water effects */

int test_sfx2(int iters)
{
    int n = iters > 20000 ? 20000 : iters, fails = 0;
    fails += test_exhaust(n);
    fails += test_dirt(n);
    fails += test_sfx3(iters);
    return fails;
}
