/* The car's water effects' leaf functions against the mapped original (src\game\sfxmath.c, include\carwater.h):
 *  - 0x528b30 (sprayChord), 0x526be0 (wlineChord), 0x529ab0 (wakeBounce);
 *  - the spray's emit module 0x5280e0 (message 2) as a whole against sfxSpeedKmh + sprayGate + sprayRate +
 *    sprayFrame, its particle module 0x528390 (message 5) against sprayParticle and its update 0x5288f0 against
 *    sprayUpdate;
 *  - the wake's record step 0x529040 as a whole against wakeGate + wakeStart + wakeQuad;
 *  - the waterline's record step 0x526450 as a whole against wlineUpdate.
 * The whole functions run on a made-up car object: class '$CAR' at + 0xec, the matrix at + 0xf8, its data at
 * + 0xe8 with the model + 0x54, the rigid body + 0x57f4 (velocity + 0x58e0), the wheel count + 0x5928, the wheels
 * + 0x5934 (0x68 each: the radius first), the steering angle + 0x5c6c, the effects' record + 0x5d40 whose + 0xc
 * are the water records (0x28 each: + 0x10 in water, + 0x14 depth, + 0x18 water y, + 0x1c point, + 0x28 normal,
 * + 0x34 radius) and the upgrades + 0xe454 + model x 0xb0 (+ 8 the tyres). The sliders' variables and the spline
 * table's entries (0x165b700 wspr_int, 0x165b71c wtr_text) are set here; the spline is a made-up 0x111 one and
 * its value for the rebuilt side is asked from the original's 0x40f120. The original's rand() is the plain
 * generator at 0x54826e with its seed at 0x57a934: the seed is set before each call and the rebuilt side draws
 * from a copy of it. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "spline.h"
#include "rbody.h"
#include "part.h"
#include "carwater.h"
#include "water.h"

static unsigned s_seed = 777013;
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

/* the original's rand() (0x54826e) on a copy of its seed */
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

/* ---- the made-up car ---- */

static unsigned char *s_obj, *s_data, *s_recBuf;
static float s_sfx[6];
static float s_keys[4][3];
static SPLINE s_spline;
static void *s_entry[4];            /* a spline table entry: the spline first */

#define REC(i) ((float *)(s_recBuf + 0x28 + (i) * 0x28))    /* the record i's base (its fields from + 0x10) */

static int carMake(void)
{
    int i;
    s_obj = (unsigned char *)calloc(1, 0x2a0);
    s_data = (unsigned char *)calloc(1, 0xe454 + 3 * 0xb0);
    s_recBuf = (unsigned char *)calloc(1, 0x28 * 12);
    if (!s_obj || !s_data || !s_recBuf)
        return 0;
    *(unsigned *)(s_obj + 0xec) = 0x24434152;
    *(void **)(s_obj + 0xe8) = s_data;
    *(void **)(s_data + 0x5d40) = s_sfx;
    *(void **)((unsigned char *)s_sfx + 0xc) = s_recBuf + 0x28;     /* (so the record -1 is inside the buffer) */
    memset(&s_spline, 0, sizeof(s_spline));
    s_spline.type = 0x111;
    s_spline.keySize = 12;
    s_spline.count = 4;
    s_spline.keys = s_keys;
    for (i = 0; i < 4; i++) {
        s_keys[i][0] = 0.0f;
        s_keys[i][1] = (float)i * 30.0f;
        s_keys[i][2] = (float)(i * i) * 7.5f - 3.0f;
    }
    s_entry[0] = &s_spline;
    return 1;
}

static void carFree(void)
{
    free(s_obj);
    free(s_data);
    free(s_recBuf);
}

static float *carMatrix(void)
{
    return (float *)(s_obj + 0xf8);
}

static RBODY *carBody(void)
{
    return (RBODY *)(s_data + 0x57f4);
}

/* a random pose, velocity and water record */
static void carRandom(int rec, int in, float depth, float radius)
{
    float *m = carMatrix(), *r = REC(rec);
    RBODY *rb = carBody();
    int k;
    for (k = 0; k < 16; k++)
        m[k] = k < 12 ? fr(-1.0f, 1.0f) : k < 15 ? fr(-80.0f, 80.0f) : 1.0f;
    for (k = 0; k < 3; k++) {
        rb->pos[k] = m[12 + k] + fr(-0.1f, 0.1f);
        rb->vel[k] = fr(-12.0f, 12.0f);
        rb->omega[k] = fr(-2.0f, 2.0f);
    }
    *(int *)((unsigned char *)r + 0x10) = in;
    r[5] = depth;                               /* + 0x14 */
    r[6] = fr(-2.0f, 2.0f);                     /* + 0x18 the water's height */
    for (k = 0; k < 3; k++) {
        r[7 + k] = m[12 + k] + fr(-0.5f, 0.5f); /* + 0x1c */
        r[10 + k] = k == 1 ? fr(0.8f, 1.0f) : fr(-0.3f, 0.3f);    /* + 0x28 */
    }
    r[13] = radius;                             /* + 0x34 */
}

/* ---- the small leaves ---- */

static int test_small(int n)
{
    typedef double (__cdecl *f_chord)(float, float);
    typedef double (__cdecl *f_wchord)(float, float, float, float, float);
    typedef void (__cdecl *f_bounce)(float *, int *);
    long calls = 0, bad = 0;
    int i, fails = 0;
    float savedMin = ORIG(float, 0x575e3c), savedMax = ORIG(float, 0x575e40);

    for (i = 0; i < n; i++) {
        float r = fr(0.0f, 0.3f), d = i % 9 == 0 ? r : i % 13 == 0 ? -r : fr(-0.4f, 0.4f);
        double a = ORIG_FN(f_chord, 0x528b30)(d, r), b = sprayChord(d, r);
        calls++;
        if (memcmp(&a, &b, sizeof(a)))
            bad++;
    }
    fails += line("sprayChord", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float hi = i % 3 ? 1.0f : fr(-2.0f, 2.0f), lo = i % 3 ? 0.0f : fr(-2.0f, 2.0f);
        float x0 = i % 4 ? 0.0f : fr(-0.2f, 0.2f), x1 = x0 + fr(0.01f, 0.5f);
        float x = i % 7 == 0 ? x0 : i % 11 == 0 ? x1 : fr(x0 - 0.1f, x1 + 0.1f);
        double a = ORIG_FN(f_wchord, 0x526be0)(hi, lo, x0, x1, x), b = wlineChord(hi, lo, x0, x1, x);
        calls++;
        if (memcmp(&a, &b, sizeof(a)))
            bad++;
    }
    fails += line("wlineChord", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        WAKESET s;
        float x1, x2;
        int s1, s2;
        memset(&s, 0, sizeof(s));
        s.duvMin = fr(0.0f, 1.0f);
        s.duvMax = s.duvMin + fr(0.0f, 3.0f);
        x1 = x2 = i % 5 == 0 ? s.duvMax : i % 7 == 0 ? s.duvMin : fr(s.duvMin - 1.0f, s.duvMax + 1.0f);
        s1 = s2 = (int)(rnd() % 3) - 1;
        ORIG(float, 0x575e3c) = s.duvMin;
        ORIG(float, 0x575e40) = s.duvMax;
        ORIG_FN(f_bounce, 0x529ab0)(&x1, &s1);
        wakeBounce(&x2, &s2, &s);
        calls++;
        if (memcmp(&x1, &x2, 4) || s1 != s2)
            bad++;
    }
    fails += line("wakeBounce", calls, bad);
    ORIG(float, 0x575e3c) = savedMin;
    ORIG(float, 0x575e40) = savedMax;
    return fails;
}

/* ---- the spray ---- */

static void spraySetWrite(const SPRAYSET *s)
{
    ORIG(float, 0x165b6e0) = s->shiftX;
    ORIG(float, 0x165b6e4) = s->angInc;
    ORIG(float, 0x165b6e8) = s->angIncDisp;
    ORIG(float, 0x165b6ec) = s->angSpan;
    ORIG(float, 0x165b6f0) = s->velLen;
    ORIG(float, 0x165b6f4) = s->velLenDisp;
    ORIG(float, 0x165b6f8) = s->oscLen;
    ORIG(float, 0x165b6fc) = s->speedDecay;
    ORIG(float, 0x575dcc) = s->scale;
    ORIG(float, 0x575dd0) = s->timeScale;
}

static void spraySetRandom(SPRAYSET *s, int i)
{
    s->shiftX = i % 3 ? -0.04f : fr(-0.5f, 0.5f);
    s->angInc = i % 3 ? 66.0f : fr(1.0f, 89.0f);
    s->angIncDisp = i % 2 ? 0.0f : fr(0.0f, 30.0f);
    s->angSpan = i % 3 ? 50.0f : fr(1.0f, 89.0f);
    s->velLen = i % 3 ? 1.0f : fr(0.0f, 1.0f);
    s->velLenDisp = i % 2 ? 0.0f : fr(0.0f, 0.5f);
    s->oscLen = i % 4 ? 0.01f : fr(0.0f, 0.3f);
    s->speedDecay = i % 3 ? 0.8f : fr(0.0f, 1.0f);
    s->scale = i % 3 ? 0.5f : fr(0.0f, 3.0f);
    s->timeScale = i % 5 == 0 ? fr(0.0f, 1.0f) : i % 17 == 1 ? 0.0f : 0.7f;
}

static int test_spray(int n)
{
    typedef int (__cdecl *f_emit)(int, void *, void *, void *);
    typedef int (__cdecl *f_part)(int, void *, void *, void *, void *);
    typedef int (__cdecl *f_upd)(void *, void *, float *);
    typedef int (__cdecl *f_mode)(void);
    typedef double (__cdecl *f_spl)(void *, float, int);
    long calls = 0, bad = 0;
    int i, k, fails = 0;
    float savedScale = ORIG(float, 0x575dcc), savedTime = ORIG(float, 0x575dd0);
    SPRAYSET set;

    /* the emit module */
    ORIG(void *, 0x165b700) = s_entry;
    for (i = 0; i < n; i++) {
        EMITTER e;
        SPRAYUSER u1, u2;
        int rec = (int)(rnd() % 6), in = i % 8 != 0, r1;
        float radius = fr(0.05f, 0.3f), depth = i % 6 == 0 ? fr(-0.5f, 0.5f) : fr(-radius, radius), dt = 0.016f;
        float *m = carMatrix(), *w = REC(rec), rate2, pos2[3];
        double speed;
        carRandom(rec, in, depth, radius);
        if (i % 5 == 0)
            for (k = 0; k < 3; k++)
                carBody()->vel[k] = fr(-3.0f, 3.0f);        /* (often under 15 km/h) */
        *(float *)(s_data + 0x5934 + rec * 0x68) = radius;
        s_entry[0] = i % 23 == 0 ? NULL : (void *)&s_spline;
        memset(&e, 0, sizeof(e));
        memset(&u1, 0, sizeof(u1));
        u1.rec = rec;
        u1.car = (struct CARPHYS *)s_obj;
        for (k = 0; k < 3; k++) {
            u1.dir[k] = fr(-1.0f, 1.0f);
            u1.normal[k] = fr(-1.0f, 1.0f);
            u1.side[k] = fr(-1.0f, 1.0f);
            e.pos[k] = fr(-5.0f, 5.0f);
        }
        u1.depth = 9.0f;
        u1.chord = 8.0f;
        e.rate = 7.0f;
        e.user = &u1;
        u2 = u1;
        rate2 = 0.0f;
        memcpy(pos2, e.pos, sizeof(pos2));
        r1 = ORIG_FN(f_emit, 0x5280e0)(2, NULL, &e, &dt);
        u2.depth = depth;
        speed = sfxSpeedKmh(carBody()->vel);
        if (in && sprayGate(&u2, radius, speed) && s_entry[0]) {
            rate2 = sprayRate(ORIG_FN(f_spl, 0x40f120)(&s_spline, (float)speed, 0), u2.chord, radius);
            sprayFrame(&u2, m + 8);
            pos2[0] = w[7];
            pos2[1] = w[6];
            pos2[2] = w[9];
        }
        calls++;
        if (r1 != 1 || memcmp(&e.rate, &rate2, 4) || memcmp(e.pos, pos2, sizeof(pos2)) ||
            memcmp(&u1, &u2, sizeof(u1)))
            bad++;
    }
    fails += line("sprayEmit", calls, bad);
    s_entry[0] = &s_spline;
    ORIG(void *, 0x165b700) = NULL;

    /* the particle module, message 5 */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        unsigned char b1[0x90], b2[0x90];
        PARTICLE *p1 = (PARTICLE *)b1, *p2 = (PARTICLE *)b2;
        EMITTER e;
        SPRAYUSER u;
        int r1;
        spraySetRandom(&set, i);
        spraySetWrite(&set);
        memset(&e, 0, sizeof(e));
        memset(&u, 0, sizeof(u));
        memset(b1, 0, sizeof(b1));
        for (k = 0; k < 3; k++) {
            u.dir[k] = fr(-1.0f, 1.0f);
            u.normal[k] = k == 1 ? 1.0f : 0.0f;
            u.side[k] = fr(-1.0f, 1.0f);
            e.pos[k] = fr(-60.0f, 60.0f);
        }
        if (i % 4 == 0)
            for (k = 0; k < 3; k++)
                u.normal[k] = fr(-1.0f, 1.0f);
        u.chord = i % 19 == 0 ? 0.0f : i % 23 == 0 ? fr(0.0f, 2e-06f) : fr(0.0f, 0.3f);
        e.user = &u;
        p1->life = fr(0.1f, 0.6f);
        p1->lifeLeft = p1->life;
        memcpy(b2, b1, sizeof(b1));
        seedBoth();
        r1 = ORIG_FN(f_part, 0x528390)(5, NULL, &e, p1, NULL);
        sprayParticle(p2, (float *)(b2 + 0x70), &u, e.pos, &set, lcg);
        calls++;
        if (r1 != 1 || memcmp(b1, b2, sizeof(b1)) || ORIG(unsigned, 0x57a934) != s_lcg)
            bad++;
    }
    fails += line("sprayParticle", calls, bad);

    /* the update function */
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        unsigned char b1[0x90], b2[0x90];
        PARTICLE *p1 = (PARTICLE *)b1, *p2 = (PARTICLE *)b2;
        EMITTER e;
        SPRAYUSER u;
        float dt = fr(0.001f, 0.03f), dt1, *ext = (float *)(b1 + 0x70);
        int mode = ORIG_FN(f_mode, 0x4a4db0)(), r1, r2;
        spraySetRandom(&set, i);
        spraySetWrite(&set);
        memset(&e, 0, sizeof(e));
        memset(&u, 0, sizeof(u));
        memset(b1, 0, sizeof(b1));
        u.car = (struct CARPHYS *)s_obj;
        e.user = &u;
        p1->flags = i % 10 == 0 ? PF_BEHIND : i % 13 == 0 ? PF_PRESET : (rnd() & 3);
        p1->life = fr(0.1f, 1.0f);
        p1->lifeLeft = i % 9 == 0 ? p1->life + fr(0.0f, 0.1f) : fr(0.0f, p1->life);
        for (k = 0; k < 3; k++) {
            u.dir[k] = fr(-1.0f, 1.0f);
            carBody()->vel[k] = fr(-12.0f, 12.0f);
            p1->pos[k] = fr(-60.0f, 60.0f);
            p1->vel[k] = i % 6 == 0 ? fr(-0.05f, 0.05f) : fr(-2.0f, 2.0f);
            ext[k] = fr(-60.0f, 60.0f);
            ext[3 + k] = fr(-1.0f, 1.0f);
        }
        memcpy(b2, b1, sizeof(b1));
        dt1 = dt;
        seedBoth();
        r1 = ORIG_FN(f_upd, 0x5288f0)(&e, p1, &dt1);
        r2 = sprayUpdate(p2, (float *)(b2 + 0x70), u.dir, carBody()->vel, dt, &set, lcg, mode);
        calls++;
        if (r1 != r2 || memcmp(b1, b2, sizeof(b1)) || ORIG(unsigned, 0x57a934) != s_lcg)
            bad++;
    }
    fails += line("sprayUpdate", calls, bad);
    memset(&set, 0, sizeof(set));
    spraySetWrite(&set);
    ORIG(float, 0x575dcc) = savedScale;
    ORIG(float, 0x575dd0) = savedTime;
    return fails;
}

/* ---- the wake ---- */

static int test_wake(int n)
{
    typedef void (__cdecl *f_wake)(void *, int, void *, float);
    typedef double (__cdecl *f_spl)(void *, float, int);
    static const unsigned dataAddr[6] = {0x575e2c, 0x575e30, 0x575e34, 0x575e38, 0x575e3c, 0x575e40};
    float saved[6];
    long calls = 0, bad = 0, active = 0;
    int i, k, fails = 0;
    for (k = 0; k < 6; k++)
        saved[k] = ORIG(float, dataAddr[k]);
    ORIG(void *, 0x165b71c) = s_entry;
    for (i = 0; i < n; i++) {
        WAKESET s;
        WAKEREC r1, r2;
        int recIdx = i % 7 == 0 ? -1 : (int)(rnd() % 7), in = i % 9 != 0, was, has, rv[2];
        float radius = fr(0.05f, 0.4f), depth = i % 6 == 0 ? fr(-0.6f, 0.6f) : fr(-radius, radius);
        float dt = fr(0.002f, 0.03f), *m = carMatrix(), *w = REC(recIdx), d, vel[3];
        double speed, spl = 0.0;
        carRandom(recIdx, in, depth, radius);
        if (i % 6 == 0)
            for (k = 0; k < 3; k++)
                carBody()->vel[k] = fr(-0.3f, 0.3f);        /* (often under 1 km/h) */
        memset(&s, 0, sizeof(s));
        s.forwZ = i % 3 ? 0.12f : fr(0.0f, 1.0f);
        s.backZ = i % 3 ? 0.45f : fr(0.0f, 1.0f);
        s.forwX = i % 3 ? 0.05f : fr(0.0f, 1.0f);
        s.backX = i % 3 ? 0.15f : fr(0.0f, 1.0f);
        s.forwZBody = fr(0.0f, 1.0f);
        s.backZBody = fr(0.0f, 1.0f);
        s.forwXBody = fr(0.0f, 1.0f);
        s.backXBody = fr(0.0f, 1.0f);
        s.forwA = i % 3 ? 255 : (unsigned char)rnd();
        s.backA = i % 3 ? 3 : (unsigned char)rnd();
        s.duvSpeed = i % 2 ? 0.0f : fr(0.0f, 3.0f);
        s.duvMin = i % 3 ? 0.1f : fr(0.0f, 1.0f);
        s.duvMax = s.duvMin + (i % 3 ? 2.9f : fr(0.0f, 3.0f));
        ORIG(float, 0x165b704) = s.forwZ;
        ORIG(float, 0x165b708) = s.backZ;
        ORIG(float, 0x575e2c) = s.forwX;
        ORIG(float, 0x575e30) = s.backX;
        ORIG(float, 0x165b70c) = s.forwZBody;
        ORIG(float, 0x165b710) = s.backZBody;
        ORIG(float, 0x575e34) = s.forwXBody;
        ORIG(float, 0x575e38) = s.backXBody;
        ORIG(unsigned char, 0x165b714) = s.forwA;
        ORIG(unsigned char, 0x165b715) = s.backA;
        ORIG(float, 0x165b718) = s.duvSpeed;
        ORIG(float, 0x575e3c) = s.duvMin;
        ORIG(float, 0x575e40) = s.duvMax;
        has = i % 11 != 0;
        s_entry[0] = has ? (void *)&s_spline : NULL;
        memset(&r1, 0, sizeof(r1));
        r1.fwd = (int)(rnd() & 1);
        r1.active = (int)(rnd() & 1);
        r1.scroll = i % 5 == 0 ? fr(0.9f, 1.1f) : i % 7 == 0 ? fr(99.9f, 100.1f) : fr(1.0f, 100.0f);
        r1.a = fr(s.duvMin, s.duvMax);
        r1.b = fr(s.duvMin, s.duvMax);
        r1.aSign = (int)(rnd() % 3) - 1;
        r1.bSign = (int)(rnd() % 3) - 1;
        for (k = 0; k < 4; k++) {
            r1.v[k].pos[0] = fr(-1.0f, 1.0f);
            r1.v[k].color = rnd();
            r1.v[k].u1 = fr(0.0f, 1.0f);
        }
        r2 = r1;
        was = r2.active;
        seedBoth();
        ORIG_FN(f_wake, 0x529040)(s_obj, recIdx, &r1, dt);
        speed = sfxSpeedKmh(carBody()->vel);
        rbPointVelocity(carBody(), w + 7, vel);
        d = depth;
        if (wakeGate(&r2, in, &d, radius, speed, vel, m + 8)) {
            if (!was) {
                rv[0] = lcg();
                rv[1] = lcg();
                wakeStart(&r2, &s, rv);
            }
            if (has)
                spl = ORIG_FN(f_spl, 0x40f120)(&s_spline, (float)speed, 0);
            wakeQuad(&r2, recIdx, d, radius, (float)speed, w + 7, w + 10, w[6], m, m + 8, has, spl, dt, &s);
            active++;
        }
        calls++;
        if (memcmp(&r1, &r2, sizeof(r1)) || ORIG(unsigned, 0x57a934) != s_lcg)
            bad++;
    }
    if (active < calls / 4)
        bad++;                      /* (the test must reach the quad often) */
    fails += line("wakeUpdate", calls, bad);
    s_entry[0] = &s_spline;
    ORIG(void *, 0x165b71c) = NULL;
    ORIG(float, 0x165b704) = 0.0f;
    ORIG(float, 0x165b708) = 0.0f;
    ORIG(float, 0x165b70c) = 0.0f;
    ORIG(float, 0x165b710) = 0.0f;
    ORIG(unsigned char, 0x165b714) = 0;
    ORIG(unsigned char, 0x165b715) = 0;
    ORIG(float, 0x165b718) = 0.0f;
    for (k = 0; k < 6; k++)
        ORIG(float, dataAddr[k]) = saved[k];
    return fails;
}

/* ---- the waterline ---- */

static int test_wline(int n)
{
    typedef void (__cdecl *f_wline)(void *, int, void *, float);
    typedef void (__cdecl *f_wheel)(void *, int, float *, float *, float *, float *);
    typedef double (__cdecl *f_width)(void *);
    float savedX = ORIG(float, 0x575bd4), savedXB = ORIG(float, 0x575bd8);
    unsigned char *block = (unsigned char *)calloc(1, 0xd00);
    long calls = 0, bad = 0, active = 0;
    int i, k, fails = 0;
    if (!block)
        return line("wlineUpdate", 1, 1);
    for (i = 0; i < n; i++) {
        WLINESET s;
        WLINEREC *r1, r2;
        int nWheels = i % 3 ? 4 : 6, body = i % 3 == 0, idx = body ? nWheels + 1 : (int)(rnd() % (unsigned)nWheels);
        int in = i % 9 != 0, model = (int)(rnd() % 3), tyres = i % 17 == 0 ? 7 : (int)(rnd() & 3);
        float radius = fr(0.05f, 0.4f), depth = i % 6 == 0 ? fr(-0.6f, 0.6f) : fr(-radius, radius);
        float dt = fr(0.002f, 0.03f), *m = carMatrix(), *w = REC(idx), dir[3], aux[3], width = 0.0f;
        carRandom(idx, in, depth, radius);
        if (i % 4 == 0)                         /* a car that stands level: the centre is often within reach */
            for (k = 0; k < 12; k++)
                m[k] = k % 5 == 0 ? 1.0f : fr(-0.05f, 0.05f);
        if (i % 2 == 0) {                       /* the water just under / over the record's point */
            w[6] = w[8] + fr(-0.05f, 0.05f);
            w[10] = fr(-0.05f, 0.05f), w[11] = 1.0f, w[12] = fr(-0.05f, 0.05f);
        }
        *(int *)(s_data + 0x54) = model;
        *(int *)(s_data + 0x5928) = nWheels;
        *(float *)(s_data + 0x5c6c) = fr(-30.0f, 30.0f);
        *(int *)(s_data + 0xe454 + model * 0xb0 + 8) = tyres;
        for (k = 0; k < 6; k++) {
            float *wh = (float *)(s_data + 0x5934 + k * 0x68);
            wh[0] = radius;
            wh[5] = fr(-0.3f, 0.3f), wh[6] = fr(-0.1f, 0.1f), wh[7] = fr(-0.5f, 0.5f);   /* + 0x14 the attach point */
            wh[10] = fr(0.0f, 0.05f);           /* + 0x28 */
            wh[16] = fr(0.0f, 0.01f);           /* + 0x40 */
        }
        memset(&s, 0, sizeof(s));
        s.forwZ = i % 3 ? 0.10f : fr(0.0f, 1.0f);
        s.forwX = i % 3 ? 0.06f : fr(0.0f, 1.0f);
        s.forwZBody = i % 3 ? 0.25f : fr(0.0f, 1.0f);
        s.forwXBody = i % 3 ? 0.11f : fr(0.0f, 1.0f);
        s.forwA = i % 3 ? 255 : (unsigned char)rnd();
        s.normalOffset = i % 2 ? 0.0f : fr(0.0f, 0.1f);
        s.animDelay = i % 3 ? 0.1f : fr(0.0f, 0.3f);
        ORIG(float, 0x165b514) = s.forwZ;
        ORIG(float, 0x575bd4) = s.forwX;
        ORIG(float, 0x165b518) = s.forwZBody;
        ORIG(float, 0x575bd8) = s.forwXBody;
        ORIG(unsigned char, 0x165b51c) = s.forwA;
        ORIG(float, 0x165b524) = s.normalOffset;
        ORIG(float, 0x165b520) = s.animDelay;
        r1 = (WLINEREC *)(block + 8 + idx * 0x14c);
        memset(r1, 0, sizeof(*r1));
        r1->active = (int)(rnd() & 1);
        r1->voff = i % 5 == 0 ? fr(0.0f, 0.1f) : fr(0.0f, 100.0f);
        r1->timer = fr(0.0f, 0.2f);
        for (k = 0; k < 4; k++) {
            r1->v[k].pos[0] = fr(-1.0f, 1.0f);
            r1->v[k].color = rnd();
            r1->v[k].u1 = fr(0.0f, 1.0f);
        }
        r2 = *r1;
        if (body) {
            memcpy(dir, m + 8, sizeof(dir));
            memcpy(aux, m + 4, sizeof(aux));
        } else {
            ORIG_FN(f_wheel, 0x4efb20)(s_obj, idx, NULL, NULL, dir, aux);
            width = (float)ORIG_FN(f_width, 0x50bca0)(s_obj);
        }
        ORIG_FN(f_wline, 0x526450)(s_obj, idx, block, dt);
        if (wlineUpdate(&r2, body, in, depth, radius, w + 7, w + 10, w[6], dir, aux, width, dt, &s))
            active++;
        calls++;
        if (memcmp(r1, &r2, sizeof(r2)))
            bad++;
    }
    if (active < calls / 8)
        bad++;                      /* (the test must reach the quad often) */
    fails += line("wlineUpdate", calls, bad);
    ORIG(float, 0x165b514) = 0.0f;
    ORIG(float, 0x165b518) = 0.0f;
    ORIG(unsigned char, 0x165b51c) = 0;
    ORIG(float, 0x165b524) = 0.0f;
    ORIG(float, 0x165b520) = 0.0f;
    ORIG(float, 0x575bd4) = savedX;
    ORIG(float, 0x575bd8) = savedXB;
    free(block);
    return fails;
}

/* ---- the waterfalls' mist (src\game\lvlmath.c, include\water.h): the fade 0x51e390, a mark's record 0x51d720
 * (with the box 0x51e470 and the quads 0x51e5e0) and the twist layers' turn 0x51d870, on the original's record
 * layout, with the sliders' variables (0x165b134 .. 0x165b184, 0x14efd38 ..) set here ---- */

static int test_mist(int n)
{
    typedef double (__cdecl *f_fade)(const float *, const float *, float, float, const float *);
    typedef int (__cdecl *f_rec)(void *);
    typedef int (__cdecl *f_spin)(void *, float);
    MISTREC *r1 = (MISTREC *)calloc(1, sizeof(MISTREC)), *r2 = (MISTREC *)calloc(1, sizeof(MISTREC));
    long calls = 0, bad = 0;
    int i, k, fails = 0;
    if (!r1 || !r2)
        return line("mistRecInit", 1, 1);

    for (i = 0; i < n; i++) {
        float pos[3], dir[3], eye[3], alpha = i % 3 ? 0.9f : fr(0.0f, 1.0f);
        float len = i % 17 == 0 ? 0.0f : i % 3 ? 3.5f : fr(0.0f, 10.0f);
        double a, b;
        for (k = 0; k < 3; k++) {
            pos[k] = fr(-80.0f, 80.0f);
            dir[k] = fr(-1.0f, 1.0f);
            eye[k] = pos[k] + fr(-8.0f, 8.0f);
        }
        a = ORIG_FN(f_fade, 0x51e390)(pos, dir, alpha, len, eye);
        b = mistFade(pos, dir, alpha, len, eye);
        calls++;
        if (memcmp(&a, &b, sizeof(a)))
            bad++;
    }
    fails += line("mistFade", calls, bad);

    calls = bad = 0;
    for (i = 0; i < n / 10; i++) {
        MISTSET s;
        float l, dt = fr(0.002f, 0.04f);
        int rr1, rr2, step;
        memset(&s, 0, sizeof(s));
        s.lenX = i % 3 ? 4.0f : fr(0.0f, 10.0f);
        s.lenY = i % 3 ? 1.22f : fr(0.0f, 2.0f);
        s.offX = fr(-1.0f, 1.0f);
        s.offY = fr(-1.0f, 1.0f);
        s.tLenX = fr(0.0f, 10.0f);
        s.tLenY = fr(0.0f, 5.0f);
        s.lenZFar = fr(0.0f, 2.0f);
        s.lenZNear = fr(0.0f, 10.0f);
        for (k = 1; k < 4; k++) {
            s.tOffX[k] = fr(-3.0f, 3.0f);
            s.tOffY[k] = fr(-1.0f, 1.0f);
            s.twistSpeed[k] = (float)(rnd() % 1000);
        }
        ORIG(float, 0x165b168) = s.lenX;
        ORIG(float, 0x165b170) = s.lenY;
        ORIG(float, 0x165b16c) = s.offX;
        ORIG(float, 0x165b174) = s.offY;
        ORIG(float, 0x165b178) = s.tLenX;
        ORIG(float, 0x165b17c) = s.tLenY;
        ORIG(float, 0x165b180) = s.lenZFar;
        ORIG(float, 0x165b184) = s.lenZNear;
        for (k = 1; k < 4; k++) {
            ORIG(float, 0x165b140 + 4 * k) = s.tOffX[k];
            ORIG(float, 0x165b134 + 4 * k) = s.tOffY[k];
            ORIG(float, 0x14efd34 + 4 * k) = s.twistSpeed[k];
        }
        memset(r1, 0, sizeof(*r1));
        for (k = 0; k < 3; k++) {
            r1->pos[k] = fr(-80.0f, 80.0f);
            r1->dir[k] = fr(-1.0f, 1.0f);
        }
        l = (float)sqrt(r1->dir[0] * r1->dir[0] + r1->dir[1] * r1->dir[1] + r1->dir[2] * r1->dir[2]);
        if (l > 0.01f)
            for (k = 0; k < 3; k++)
                r1->dir[k] /= l;
        memcpy(r2, r1, sizeof(*r1));
        rr1 = ORIG_FN(f_rec, 0x51d720)(r1);
        rr2 = mistRecInit(r2, &s);
        calls++;
        if (rr1 != rr2 || memcmp(r1, r2, sizeof(*r1)))
            bad++;
        for (step = 0; step < 4; step++) {
            rr1 = ORIG_FN(f_spin, 0x51d870)(r1, dt);
            rr2 = mistSpin(r2, &s, dt);
            calls++;
            if (rr1 != rr2 || memcmp(r1, r2, sizeof(*r1)))
                bad++;
        }
    }
    fails += line("mistRecInit/Spin", calls, bad);
    for (k = 0x165b134; k <= 0x165b190; k += 4)
        ORIG(float, k) = 0.0f;
    for (k = 1; k < 4; k++)
        ORIG(float, 0x14efd34 + 4 * k) = 0.0f;
    free(r1);
    free(r2);
    return fails;
}

int test_sfx3(int iters)
{
    int n = iters > 20000 ? 20000 : iters, fails = 0;
    unsigned savedSeed = ORIG(unsigned, 0x57a934);
    if (!carMake())
        return line("carwater", 1, 1);
    fails += test_small(n);
    fails += test_spray(n);
    fails += test_wake(n);
    fails += test_wline(n);
    fails += test_mist(n);
    ORIG(unsigned, 0x57a934) = savedSeed;
    carFree();
    return fails;
}
