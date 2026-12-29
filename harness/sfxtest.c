/* The cars' effects' leaf functions against the mapped original (src\game\sfxmath.c):
 *  - the tyre traces' ring helpers 0x5301b0 / 0x530240 / 0x5301c0 / 0x530200 (the buffer's head has the
 *    original's layout: capacity + 0xc, oldest + 0x10, newest + 0x14);
 *  - the point classification 0x52fcd0 with maxLen 0x5764e8 and maxHeight 0x5764ec set here. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "carsfx.h"
#include "part.h"
#include "cardust.h"

static int test_part(int iters);
int test_sfx2(int iters);

static unsigned s_seed = 52431;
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

int test_sfx(int iters)
{
    typedef int (__cdecl *f_ii)(int, int);
    typedef int (__cdecl *f_pi)(const void *, int);
    typedef int (__cdecl *f_ppp)(const float *, const float *, const float *);
    long calls = 0, bad = 0;
    int i, fails = 0, n = iters > 20000 ? 20000 : iters;
    float savedLen = ORIG(float, 0x5764e8), savedHeight = ORIG(float, 0x5764ec);

    for (i = 0; i < n; i++) {
        TRACEHDR h;
        int idx;
        memset(&h, 0, sizeof(h));
        h.cap = 1 + (int)(rnd() % 0x30);
        h.oldest = (int)(rnd() % (unsigned)h.cap);
        h.newest = (int)(rnd() % (unsigned)h.cap);
        idx = (int)(rnd() % (unsigned)h.cap);
        calls += 4;
        if (ORIG_FN(f_ii, 0x5301b0)(idx, h.cap) != traceRingNext(idx, h.cap))
            bad++;
        if (ORIG_FN(f_ii, 0x530240)(idx, h.cap) != traceRingPrev(idx, h.cap))
            bad++;
        if (ORIG_FN(f_pi, 0x5301c0)(&h, idx) != traceNext(&h, idx))
            bad++;
        if (ORIG_FN(f_pi, 0x530200)(&h, idx) != tracePrev(&h, idx))
            bad++;
    }
    fails += line("traceRing (4)", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float a[3], b[3], c[3], maxLen, maxHeight, step = fr(0.01f, 0.6f);
        int k, r1, r2;
        for (k = 0; k < 3; k++) {
            a[k] = fr(-50.0f, 50.0f);
            b[k] = a[k] + fr(-1.0f, 1.0f) * step;
        }
        switch (i % 6) {
        case 0:                     /* on the line, further on */
            for (k = 0; k < 3; k++)
                c[k] = a[k] + (b[k] - a[k]) * fr(1.0f, 3.0f);
            break;
        case 1:                     /* nearly on the line */
            for (k = 0; k < 3; k++)
                c[k] = a[k] + (b[k] - a[k]) * 2.0f + fr(-0.002f, 0.002f);
            break;
        case 2:                     /* cur = prev */
            for (k = 0; k < 3; k++)
                b[k] = a[k], c[k] = a[k] + fr(-1.0f, 1.0f);
            break;
        case 3:                     /* as far as cur */
            for (k = 0; k < 3; k++)
                c[k] = b[k] + fr(-0.01f, 0.01f);
            break;
        case 4:                     /* behind */
            for (k = 0; k < 3; k++)
                c[k] = a[k] + (b[k] - a[k]) * fr(-2.0f, 1.0f) + fr(-0.05f, 0.05f);
            break;
        default:
            for (k = 0; k < 3; k++)
                c[k] = a[k] + fr(-2.0f, 2.0f);
            break;
        }
        maxLen = i % 5 == 0 ? fr(0.0f, 3.0f) : 0.9f;
        maxHeight = i % 7 == 0 ? fr(0.0f, 0.2f) : i % 3 == 0 ? 0.0f : 0.001f;
        ORIG(float, 0x5764e8) = maxLen;
        ORIG(float, 0x5764ec) = maxHeight;
        r1 = ORIG_FN(f_ppp, 0x52fcd0)(a, b, c);
        r2 = traceClassify(a, b, c, maxLen, maxHeight);
        calls++;
        if (r1 != r2)
            bad++;
    }
    fails += line("traceClassify", calls, bad);
    ORIG(float, 0x5764e8) = savedLen;
    ORIG(float, 0x5764ec) = savedHeight;
    fails += test_part(iters);
    fails += test_sfx2(iters);      /* harness\sfx2test.c */
    return fails;
}

/* The particle system's and the dust's leaves (PARTICLE / EMITTER have the original's layout in this build):
 *  - 0x4776e0 on an emitter whose pool the original made (0x477c70): the count, the carried fraction and the new
 *    particles' places against partEmitCount / partEmitPoint;
 *  - 0x478070 (flag 4, rate 0, no modules): the emitter's position, previous position and time against
 *    partSliceBegin / Next / Done;
 *  - 0x459ae0 with the pass's camera 0x836d30 and the list 0x8234b0: flags, window x / y, depth, alpha, the list's
 *    depth against partProject / partFade;
 *  - the dust's draw callback 0x52e2f0 (DynamicScale 0x576390 / 0x576394) against dustGrow, and its update
 *    0x52ead0 (SpeedAtt 0x576398, the game mode 0x4a4db0) against dustUpdate. */
static int test_part(int iters)
{
    typedef int (__cdecl *f_init)(void *, float, int);
    typedef int (__cdecl *f_ef)(void *, float);
    typedef void (__cdecl *f_v)(void *);
    typedef int (__cdecl *f_p)(void *);
    typedef int (__cdecl *f_draw)(void *, void *, float *, float *, unsigned *);
    typedef int (__cdecl *f_upd)(void *, void *, float *);
    typedef int (__cdecl *f_mode)(void);
    long calls = 0, bad = 0;
    int i, k, fails = 0, n = iters > 20000 ? 20000 : iters;
    void *savedCam = ORIG(void *, 0x836d30);
    int savedCount = ORIG(int, 0x836d34);
    float savedK1 = ORIG(float, 0x576390), savedK2 = ORIG(float, 0x576394), savedAtt = ORIG(float, 0x576398);

    for (i = 0; i < n && i < 4000; i++) {
        EMITTER e;
        float frac0, frac2, dt = i % 9 == 0 ? fr(0.0f, 0.3f) : fr(0.001f, 0.03f), pt[3];
        int n1, n2, idx, j, ok = 1;
        memset(&e, 0, sizeof(e));
        e.rate = i % 5 == 0 ? fr(0.0f, 2.0f) : fr(0.0f, 400.0f);
        e.life = 100.0f;
        for (k = 0; k < 3; k++)
            e.pos[k] = fr(-50.0f, 50.0f);
        if (!ORIG_FN(f_init, 0x477c70)(&e, 0.5f, 0))
            return fails + line("partEmit", 1, 1);
        for (k = 0; k < 3; k++)
            e.pos[k] = e.prev[k] + fr(-1.0f, 1.0f);
        e.frac = frac0 = frac2 = i % 4 == 0 ? fr(0.0f, 1.2f) : fr(0.0f, 1.0f);
        e.timeLeft = i % 13 == 0 ? -1.0f : 5.0f;
        n2 = partEmitCount(e.rate, dt, &frac2, e.timeLeft);
        ORIG_FN(f_ef, 0x4776e0)(&e, dt);
        n1 = e.emitted;
        if (n1 != n2 || memcmp(&e.frac, &frac2, 4))
            ok = 0;
        for (idx = e.first, j = 0; ok && idx >= 0 && j < n2; j++) {
            const PARTICLE *p = (const PARTICLE *)(e.pool + (size_t)e.psize * (size_t)idx);
            partEmitPoint(e.prev, e.pos, j, n2, pt);
            if (memcmp(p->pos, pt, 12))
                ok = 0;
            idx = p->next;
        }
        calls++;
        if (!ok)
            bad++;
        ORIG_FN(f_v, 0x402ad0)(e.pool);
    }
    fails += line("partEmit", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n && i < 4000; i++) {
        EMITTER e;
        PARTSLICE s;
        float dt = i % 7 == 0 ? fr(0.0005f, 0.002f) : i % 3 == 0 ? fr(0.001f, 0.021f) : fr(0.001f, 0.2f);
        float pos[3], prev[3], timeLeft;
        memset(&e, 0, sizeof(e));
        e.flags = EMF_SUBSTEP;
        e.life = 100.0f;
        if (!ORIG_FN(f_init, 0x477c70)(&e, 1.0f, 0))
            return fails + line("partSlice", 1, 1);
        for (k = 0; k < 3; k++) {
            e.prev[k] = prev[k] = fr(-50.0f, 50.0f);
            e.pos[k] = pos[k] = prev[k] + fr(-1.0f, 1.0f);
        }
        timeLeft = e.timeLeft;
        partSliceBegin(&s, prev, pos, dt);
        while (partSliceNext(&s, pos)) {
            timeLeft = timeLeft - s.slice;
            memcpy(prev, pos, 12);
            partSliceDone(&s);
        }
        ORIG_FN(f_ef, 0x478070)(&e, dt);
        calls++;
        if (memcmp(e.pos, pos, 12) || memcmp(e.prev, prev, 12) || memcmp(&e.timeLeft, &timeLeft, 4))
            bad++;
        ORIG_FN(f_v, 0x402ad0)(e.pool);
    }
    fails += line("partSlice", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        static R3D_CAMERA cam;
        EMITTER e;
        PARTICLE p1, p2;
        float d2 = 0.0f, d1;
        int r1, r2;
        camInit(&cam);
        camSetPos(&cam, fr(-20.0f, 20.0f), fr(0.0f, 5.0f), fr(-20.0f, 20.0f));
        camYaw(&cam, fr(-180.0f, 180.0f));
        camPitch(&cam, fr(-40.0f, 40.0f));
        camUpdate(&cam);
        cam.nearZ = fr(0.5f, 2.0f);
        cam.zn = i % 6 == 0 ? fr(0.1f, 30.0f) : fr(0.1f, 1.0f);
        memset(&e, 0, sizeof(e));
        e.flags2 = i % 4 == 0 ? EMF2_NO_FADE : 0x800;
        e.alpha = fr(0.0f, 255.0f);
        e.bias = i % 3 == 0 ? fr(-1.0f, 1.0f) : 0.0f;
        memset(&p1, 0, sizeof(p1));
        p1.emitter = &e;
        p1.flags = rnd() & 0xf;
        p1.life = fr(0.05f, 2.0f);
        p1.lifeLeft = i % 11 == 0 ? fr(-1.0f, 0.0f) : fr(0.0f, 1.0f) * p1.life;
        for (k = 0; k < 3; k++)
            p1.pos[k] = fr(-30.0f, 30.0f);
        p1.alpha = fr(0.0f, 255.0f);
        p2 = p1;
        ORIG(void *, 0x836d30) = &cam;
        ORIG(int, 0x836d34) = 0;
        r1 = ORIG_FN(f_p, 0x459ae0)(&p1);
        d1 = ORIG(float, 0x8234b4);
        r2 = partProject(&cam, &p2, &d2);
        if (r2)
            partFade(&p2);
        calls++;
        if (r1 != r2 || memcmp(&p1, &p2, sizeof(p1)) || (r1 && memcmp(&d1, &d2, 4)))
            bad++;
    }
    fails += line("partProject", calls, bad);
    ORIG(void *, 0x836d30) = savedCam;
    ORIG(int, 0x836d34) = savedCount;

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        EMITTER e;
        PARTICLE p;
        int user[10];
        float k1 = fr(1.0f, 40.0f), k2 = fr(1.0f, 40.0f), hx, hy, hx2, hy2;
        unsigned col = 0;
        double f;
        memset(&e, 0, sizeof(e));
        memset(&p, 0, sizeof(p));
        memset(user, 0, sizeof(user));
        user[2] = (int)(rnd() % 4);
        e.user = user;
        p.life = fr(0.05f, 3.0f);
        p.lifeLeft = i % 9 == 0 ? p.life + fr(0.0f, 0.5f) : fr(0.0f, 1.0f) * p.life;
        hx = hx2 = fr(0.0f, 100.0f);
        hy = hy2 = fr(0.0f, 100.0f);
        ORIG(float, 0x576390) = k1;
        ORIG(float, 0x576394) = k2;
        ORIG_FN(f_draw, 0x52e2f0)(&e, &p, &hx, &hy, &col);
        f = dustGrow(p.life, p.lifeLeft, user[2] >= 2 ? k1 : k2);
        hx2 = (float)(f * hx2);
        hy2 = (float)(f * hy2);
        calls++;
        if (memcmp(&hx, &hx2, 4) || memcmp(&hy, &hy2, 4))
            bad++;
    }
    fails += line("dustGrow", calls, bad);
    ORIG(float, 0x576390) = savedK1;
    ORIG(float, 0x576394) = savedK2;

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        EMITTER e;
        PARTICLE p1, p2;
        float dt = fr(0.001f, 0.03f), dt1, att = i % 5 == 0 ? fr(0.01f, 1.0f) : 0.1f;
        int mode = ORIG_FN(f_mode, 0x4a4db0)();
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
        ORIG(float, 0x576398) = att;
        ORIG_FN(f_upd, 0x52ead0)(&e, &p1, &dt1);
        dustUpdate(&p2, e.accel, dt, att, mode);
        calls++;
        if (memcmp(&p1, &p2, sizeof(p1)))
            bad++;
    }
    fails += line("dustUpdate", calls, bad);
    ORIG(float, 0x576398) = savedAtt;
    return fails;
}
