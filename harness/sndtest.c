/* The car sounds' leaf functions against the mapped original (src\game\carsndmath.c):
 *  - the speed band 0x50b510 and the acceleration recording's band 0x50b540 (the original reads its tables
 *    0x573af8 / 0x573ad8, compared with ours first);
 *  - the wheel slip 0x501b10 on a fake car object (obj + 0xe8 -> car data, wheel i at + 0x5934 + i * 0x68: roll
 *    + 0x08, roll target + 0x0c, slip + 0x10);
 *  - the contact summary's taking 0x50b4c0 on a random state block (0x94 bytes) and summary.
 * Floats are compared bit for bit. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "carsnd.h"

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

int test_snd(int iters)
{
    typedef int (__cdecl *f_band)(float);
    typedef int (__cdecl *f_pos)(int);
    typedef double (__cdecl *f_slip)(void *, int, float *, float *);
    typedef int (__cdecl *f_take)(void *, const int *);
    static unsigned char obj[0x100], car[0xe900];
    long calls, bad;
    int i, fails = 0, n = iters > 20000 ? 20000 : iters;

    calls = bad = 0;
    for (i = 0; i < 4; i++) {
        calls += 3;
        bad += g_carSndAccelEntry[i] != *ORIG_PTR(int, 0x573ad8 + i * 4);
        bad += g_carSndReverseEntry[i] != *ORIG_PTR(int, 0x573ae8 + i * 4);
        bad += memcmp(&g_carSndSpeedBands[i], ORIG_PTR(float, 0x573af8 + i * 4), 4) != 0;
    }
    fails += line("carSnd tables", calls, bad);

    calls = bad = 0;                    /* 0x5690e0: the I3DL2 presets of 0x493db0, byte for byte */
    for (i = 0; i < SND_I3DL2_PRESETS; i++) {
        calls++;
        bad += memcmp(&g_sndI3dl2Presets[i], ORIG_PTR(unsigned char, 0x5690e0 + i * 0x30), 0x30) != 0;
    }
    fails += line("snd I3DL2 presets", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float v = i % 7 == 0 ? g_carSndSpeedBands[rnd() & 3] : fr(-5.0f, 60.0f);
        calls++;
        if (ORIG_FN(f_band, 0x50b510)(v) != carSndSpeedBand(v))
            bad++;
    }
    fails += line("carSndSpeedBand", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        int ms = i % 7 == 0 ? g_carSndAccelEntry[rnd() & 3] - (int)(rnd() & 1) : (int)(rnd() % 30000) - 1000;
        calls++;
        if (ORIG_FN(f_pos, 0x50b540)(ms) != carSndAccelBand(ms))
            bad++;
    }
    fails += line("carSndAccelBand", calls, bad);

    calls = bad = 0;
    *(void **)(obj + 0xe8) = car;
    for (i = 0; i < n; i++) {
        int w = (int)(rnd() % 6);
        float *p = (float *)(car + 0x5934 + w * 0x68), roll, target, slip, a, b;
        roll = fr(-60.0f, 60.0f);
        target = i % 5 == 0 ? roll : fr(-60.0f, 60.0f);
        slip = i % 3 == 0 ? 0.0f : fr(-30.0f, 30.0f);
        if (i % 11 == 0)
            target = roll + slip + (i % 2 ? 20.0f : -20.0f);
        p[2] = roll, p[3] = target, p[4] = slip;
        a = (float)ORIG_FN(f_slip, 0x501b10)(obj, w, NULL, NULL);
        b = (float)carSndWheelSlip(roll, target, slip);
        calls++;
        if (memcmp(&a, &b, 4))
            bad++;
    }
    fails += line("carSndWheelSlip", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        CARSNDSTATE a, b;
        int sum[3], k;
        float sp = fr(0.0f, 40.0f);
        for (k = 0; k < (int)(sizeof(a) / 4); k++)
            ((unsigned *)&a)[k] = rnd();
        a.hitKind = (int)(rnd() % 3);
        a.speed = i % 4 == 0 ? 0.0f : i % 4 == 1 ? 1.0f : fr(-1.0f, 3.0f);
        sum[0] = (int)(rnd() % 11);
        sum[1] = (int)(rnd() & 1);
        memcpy(&sum[2], &sp, 4);
        b = a;
        ORIG_FN(f_take, 0x50b4c0)(&a, sum);
        carSndTakeHit(&b, sum);
        calls++;
        if (memcmp(&a, &b, sizeof(a)))
            bad++;
    }
    fails += line("carSndTakeHit", calls, bad);
    return fails;
}
