/* The ambient water splashes' and the hatch smoke's leaf functions (src\game\wsplmath.c, include\wspl.h) against
 * the mapped original, bit for bit:
 *  - the splash emitter's emit module 0x526eb0 (message 2) against wsplStep, its particle module 0x527010 (message
 *    5) against wsplParticle, its update 0x5271f0 against wsplUpdate and its draw callback 0x5273a0 against
 *    burstExplodeAlpha (the colour's alpha byte);
 *  - the hatch smoke's random x / z direction 0x531430 against hatchRandomXZ, its particle module 0x530ff0
 *    (message 5) against hatchParticle, its draw callback 0x530f00 against hatchGrow and its update 0x5310b0
 *    against burstDustStep.
 * The sliders are written into the original's variables (0x165b528 .., 0x575c64 .., 0x5765c8 .., 0x165caa4 ..)
 * and given to the rebuilt side as WSPLSET / HATCHSET. The original's rand() is the plain generator at 0x54826e
 * with its seed at 0x57a934: the seed is set before each call and the rebuilt side draws from a copy of it. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "part.h"
#include "burst.h"
#include "wspl.h"

static unsigned s_seed = 5270101;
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
static int lcg(void)
{
    s_lcg = s_lcg * 0x343fdu + 0x269ec3u;
    return (int)(s_lcg >> 16) & 0x7fff;
}

static void seedBoth(void)
{
    s_lcg = rnd() << 8 ^ rnd();
    ORIG(unsigned, 0x57a934) = s_lcg;
}

static const unsigned s_wsplAddr[7] = {0x165b528, 0x165b52c, 0x165b530, 0x165b53c, 0x165b544, 0x575c64, 0x575c68};
static const unsigned s_hatchAddr[8] = {0x5765dc, 0x165cabc, 0x165caa4, 0x5765d0, 0x5765c8, 0x5765cc, 0x5765e0,
                                        0x5765e4};

static void wsplSetRandom(WSPLSET *s, int i)
{
    s->angleSpan = i % 11 == 0 ? fr(80.0f, 95.0f) : fr(5.0f, 80.0f);
    s->velLen = fr(0.0f, 5.0f);
    s->velLenDisp = fr(0.0f, 2.0f);
    s->velAtt = fr(0.0f, 1.5f);
    s->alphaAtt = fr(0.0f, 1.0f);
    s->scale = fr(0.0f, 4.0f);
    s->timeScale = i % 13 == 0 ? 0.0f : i % 17 == 0 ? fr(0.0f, 2e-06f) : fr(0.0f, 2.0f);
}

static void wsplWrite(const WSPLSET *s)
{
    const float *v = &s->angleSpan;
    int k;
    for (k = 0; k < 7; k++)
        ORIG(float, s_wsplAddr[k]) = v[k];
}

static void hatchSetRandom(HATCHSET *s, int i)
{
    s->twist = fr(0.5f, 1.5f);
    s->shiftXZ = fr(0.0f, 0.5f);
    s->speedY = fr(0.0f, 3.0f);
    s->speedDecay = fr(0.8f, 1.0f);
    s->timePart = fr(0.0f, 5.0f);
    s->timePartDisp = fr(0.0f, 2.0f);
    s->dynScale = fr(0.0f, 8.0f);
    s->dynScaleTime = i % 13 == 0 ? 0.0f : fr(0.0f, 1.5f);
}

static void hatchWrite(const HATCHSET *s)
{
    const float *v = &s->twist;
    int k;
    for (k = 0; k < 8; k++)
        ORIG(float, s_hatchAddr[k]) = v[k];
}

static void randParticle(unsigned char *b, int i)
{
    PARTICLE *p = (PARTICLE *)b;
    float *ext = (float *)(b + 0x70);
    int k;
    memset(b, 0, 0x90);
    p->flags = i % 10 == 0 ? PF_BEHIND : (rnd() & 3);
    p->life = i % 29 == 0 ? fr(0.0f, 1e-06f) : fr(0.1f, 3.0f);
    p->lifeLeft = i % 9 == 0 ? p->life + fr(0.0f, 0.1f) : fr(-0.1f, p->life);
    p->twist = fr(-2.0f, 2.0f);
    p->angle = fr(-180.0f, 180.0f);
    for (k = 0; k < 3; k++) {
        p->pos[k] = fr(-60.0f, 60.0f);
        p->vel[k] = fr(-3.0f, 3.0f);
        ext[k] = i % 7 == 0 ? fr(-1e-07f, 1e-07f) : fr(-3.0f, 3.0f);
    }
}

int test_wspl(int n)
{
    typedef int (__cdecl *f_emit)(int, void *, void *, void *);
    typedef int (__cdecl *f_part)(int, void *, void *, void *, void *);
    typedef int (__cdecl *f_upd)(void *, void *, float *);
    typedef int (__cdecl *f_draw)(void *, void *, float *, float *, unsigned *);
    typedef void (__cdecl *f_dir)(float *);
    typedef int (__cdecl *f_mode)(void);
    float savedW[7], savedH[8];
    long calls, bad;
    int i, k, fails = 0;
    WSPLSET ws;
    HATCHSET hs;
    for (k = 0; k < 7; k++)
        savedW[k] = ORIG(float, s_wsplAddr[k]);
    for (k = 0; k < 8; k++)
        savedH[k] = ORIG(float, s_hatchAddr[k]);

    /* 0x526eb0: the emit step */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        EMITTER e1, e2;
        WSPLUSER u1, u2;
        float cam[16];
        int r1;
        memset(&e1, 0, sizeof(e1));
        memset(&u1, 0, sizeof(u1));
        for (k = 0; k < 16; k++)
            cam[k] = fr(-1.0f, 1.0f);
        for (k = 12; k < 15; k++)
            cam[k] = fr(-200.0f, 200.0f);
        for (k = 0; k < 3; k++) {
            e1.pos[k] = i % 19 == 0 ? cam[12 + k] : fr(-200.0f, 200.0f);
            u1.side[k] = fr(-1.0f, 1.0f);
        }
        if (i % 23 == 0) {                      /* the emitter straight above the camera: no side */
            e1.pos[0] = cam[12];
            e1.pos[2] = cam[14];
        }
        e1.timeLeft = i % 5 == 0 ? -1.0f : fr(0.0f, 2.0f);
        u1.cam = (struct R3D_CAMERA *)cam;
        u1.len = fr(0.0f, 2.0f);
        e1.user = &u1;
        e2 = e1;
        u2 = u1;
        e2.user = &u2;
        r1 = ORIG_FN(f_emit, 0x526eb0)(2, NULL, &e1, NULL);
        wsplStep(&e2, &u2, cam);
        e2.user = &u1;
        calls++;
        if (r1 != 1 || memcmp(&e1, &e2, sizeof(e1)) || memcmp(&u1, &u2, sizeof(u1)))
            bad++;
    }
    fails += line("wsplStep", calls, bad);

    /* 0x527010: a new particle */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        unsigned char b1[0x90], b2[0x90];
        EMITTER e;
        WSPLUSER u;
        int r1;
        wsplSetRandom(&ws, i);
        wsplWrite(&ws);
        memset(&e, 0, sizeof(e));
        memset(&u, 0, sizeof(u));
        for (k = 0; k < 3; k++) {
            e.pos[k] = fr(-150.0f, 150.0f);
            u.side[k] = fr(-1.0f, 1.0f);
        }
        u.up[1] = 1.0f;
        if (i % 6 == 0)
            for (k = 0; k < 3; k++)
                u.up[k] = fr(-1.0f, 1.0f);
        u.len = i % 31 == 0 ? 0.0f : fr(0.0f, 1.5f);
        e.user = &u;
        randParticle(b1, i);
        memcpy(b2, b1, sizeof(b1));
        seedBoth();
        r1 = ORIG_FN(f_part, 0x527010)(5, NULL, &e, b1, NULL);
        wsplParticle((PARTICLE *)b2, (float *)(b2 + 0x70), &e, &u, &ws, lcg);
        calls++;
        if (r1 != 1 || memcmp(b1, b2, sizeof(b1)) || ORIG(unsigned, 0x57a934) != s_lcg)
            bad++;
    }
    fails += line("wsplParticle", calls, bad);

    /* 0x5271f0: the update */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        unsigned char b1[0x90], b2[0x90];
        EMITTER e;
        float dt = fr(0.001f, 0.05f), dt1 = dt;
        int mode = ORIG_FN(f_mode, 0x4a4db0)(), r1, r2;
        wsplSetRandom(&ws, i);
        wsplWrite(&ws);
        memset(&e, 0, sizeof(e));
        randParticle(b1, i);
        memcpy(b2, b1, sizeof(b1));
        r1 = ORIG_FN(f_upd, 0x5271f0)(&e, b1, &dt1);
        r2 = wsplUpdate((PARTICLE *)b2, (const float *)(b2 + 0x70), dt, &ws, mode);
        calls++;
        if (r1 != r2 || memcmp(b1, b2, sizeof(b1)))
            bad++;
    }
    fails += line("wsplUpdate", calls, bad);

    /* 0x5273a0: the alpha */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        unsigned char b[0x90];
        PARTICLE *p = (PARTICLE *)b;
        EMITTER e;
        float hx = 1.0f, hy = 1.0f;
        unsigned c1 = rnd(), c2;
        int r1;
        wsplSetRandom(&ws, i);
        if (i % 37 == 0)
            ws.alphaAtt = 1.0f;
        wsplWrite(&ws);
        memset(&e, 0, sizeof(e));
        randParticle(b, i);
        c2 = c1;
        r1 = ORIG_FN(f_draw, 0x5273a0)(&e, p, &hx, &hy, &c1);
        c2 = burstExplodeAlpha(p->life, p->lifeLeft, ws.alphaAtt, c2);
        calls++;
        if (r1 != 1 || c1 != c2 || hx != 1.0f || hy != 1.0f)
            bad++;
    }
    fails += line("wsplAlpha", calls, bad);

    /* 0x531430: the hatch smoke's x / z direction */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float d1[3], d2[3];
        seedBoth();
        ORIG_FN(f_dir, 0x531430)(d1);
        hatchRandomXZ(d2, lcg);
        calls++;
        if (memcmp(d1, d2, sizeof(d1)) || ORIG(unsigned, 0x57a934) != s_lcg)
            bad++;
    }
    fails += line("hatchRandomXZ", calls, bad);

    /* 0x530ff0: a new hatch smoke particle */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        unsigned char b1[0x90], b2[0x90];
        EMITTER e;
        int r1;
        hatchSetRandom(&hs, i);
        hatchWrite(&hs);
        memset(&e, 0, sizeof(e));
        randParticle(b1, i);
        memcpy(b2, b1, sizeof(b1));
        seedBoth();
        r1 = ORIG_FN(f_part, 0x530ff0)(5, NULL, &e, b1, NULL);
        hatchParticle((PARTICLE *)b2, &hs, lcg);
        calls++;
        if (r1 != 1 || memcmp(b1, b2, sizeof(b1)) || ORIG(unsigned, 0x57a934) != s_lcg)
            bad++;
    }
    fails += line("hatchParticle", calls, bad);

    /* 0x530f00: the hatch smoke's size */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        unsigned char b[0x90];
        PARTICLE *p = (PARTICLE *)b;
        EMITTER e;
        float hx1 = fr(0.1f, 30.0f), hy1 = fr(0.1f, 30.0f), hx2 = hx1, hy2 = hy1;
        unsigned c = 0x80ffffffu;
        double f;
        int r1;
        hatchSetRandom(&hs, i);
        hatchWrite(&hs);
        memset(&e, 0, sizeof(e));
        randParticle(b, i);
        r1 = ORIG_FN(f_draw, 0x530f00)(&e, p, &hx1, &hy1, &c);
        f = hatchGrow(p->life, p->lifeLeft, &hs);
        hx2 = (float)(f * hx2);
        hy2 = (float)(f * hy2);
        calls++;
        if (r1 != 1 || memcmp(&hx1, &hx2, 4) || memcmp(&hy1, &hy2, 4) || c != 0x80ffffffu)
            bad++;
    }
    fails += line("hatchGrow", calls, bad);

    /* 0x5310b0: the hatch smoke's step */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        unsigned char b1[0x90], b2[0x90];
        EMITTER e;
        float dt = fr(0.001f, 0.05f), dt1 = dt;
        int r1;
        hatchSetRandom(&hs, i);
        hatchWrite(&hs);
        memset(&e, 0, sizeof(e));
        randParticle(b1, i);
        memcpy(b2, b1, sizeof(b1));
        r1 = ORIG_FN(f_upd, 0x5310b0)(&e, b1, &dt1);
        burstDustStep((PARTICLE *)b2, dt, hs.speedDecay);
        calls++;
        if (r1 != 1 || memcmp(b1, b2, sizeof(b1)))
            bad++;
    }
    fails += line("hatchStep", calls, bad);

    for (k = 0; k < 7; k++)
        ORIG(float, s_wsplAddr[k]) = savedW[k];
    for (k = 0; k < 8; k++)
        ORIG(float, s_hatchAddr[k]) = savedH[k];
    return fails;
}
