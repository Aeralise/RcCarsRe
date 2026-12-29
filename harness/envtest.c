/* The cars' environment map strengths (src\game\carenvmath.c) against the mapped original:
 *  - 0x508220 on random bytes;
 *  - 0x507d10 as a whole: a made-up car (+0xe8 the car data with the light value at +0xe824, +0xf8 its matrix), a
 *    camera matrix (or none), random LOD distances (0x14c51c8 / 0x14c51cc), slider bytes and LOD (-1, 0, 1), and a
 *    drawn model whose root is environment mapped with an env kind 0 .. 4; the record 0x14ee6a0 and the root's
 *    +0x304 must equal carEnvFactor / carEnvScale / carEnvPack and the record's entry [kind] (unchanged for
 *    LOD 1 and kind 0).
 * The configuration read 0x404770 is patched in the mapped copy to answer 1 (Video/VIDEO_EnvMap on). */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "peload.h"
#include "rc_base.h"
#include "carenv.h"

static unsigned s_seed = 4242001;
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

/* 0x507950 as a whole: the driver's light callbacks (0x7dd178 AMBIENT, 0x7dd1b0 SetLight, 0x7ddb28 LightEnable /
 * LIGHTING) replaced by recorders, 0x404770 answering 1 (Video/VIDEO_Light on); a made-up car (+0xe8 the car data,
 * + 0xe824 the light value; + 0xf8 its matrix), a camera matrix or none, random sliders, angles, LOD distances and
 * LOD (-1 .. 1), on / off. The recorded ambient, light (type, diffuse, direction, the rest zero) and the two enable
 * calls must equal carLightCalc's (no ambient / light call for lod >= 1 or off). */
static unsigned s_rAmb;
static unsigned s_rLight[17];
static int s_rAmbN, s_rLightN, s_rEn[4], s_rEnN;
static void __cdecl recAmb(unsigned c) { s_rAmb = c; s_rAmbN++; }
static void __cdecl recLight(int i, const unsigned *d) { (void)i; memcpy(s_rLight, d, sizeof(s_rLight)); s_rLightN++; }
static void __cdecl recEnable(int i, int on)
{
    if (s_rEnN < 2) {
        s_rEn[s_rEnN * 2] = i;
        s_rEn[s_rEnN * 2 + 1] = on;
    }
    s_rEnN++;
}

static int test_carLight(int n)
{
    typedef int (__cdecl *f_light)(void *, void *, int, int);
    static const unsigned char answer1[16] = {0x8b, 0x44, 0x24, 0x10, 0xc7, 0x00, 0x01, 0x00, 0x00, 0x00,
                                              0xb8, 0x01, 0x00, 0x00, 0x00, 0xc3};
    static unsigned char carData[0xe830], car[0x200];
    unsigned char saved[16];
    void *savedFn[3];
    float cam[16];
    long calls = 0, bad = 0;
    int i, k;
    DWORD old;
    VirtualProtect((void *)0x404770, 16, PAGE_EXECUTE_READWRITE, &old);
    memcpy(saved, (void *)0x404770, 16);
    memcpy((void *)0x404770, answer1, 16);
    FlushInstructionCache(GetCurrentProcess(), (void *)0x404770, 16);
    savedFn[0] = ORIG(void *, 0x7dd178);
    savedFn[1] = ORIG(void *, 0x7dd1b0);
    savedFn[2] = ORIG(void *, 0x7ddb28);
    ORIG(void *, 0x7dd178) = (void *)recAmb;
    ORIG(void *, 0x7dd1b0) = (void *)recLight;
    ORIG(void *, 0x7ddb28) = (void *)recEnable;
    for (i = 0; i < n; i++) {
        float light = i % 7 == 0 ? 1.0f : fr(0.0f, 1.3f), lodNear, lodFar, carPos[3], camPos[3], az, el, dir[3];
        int lod = (int)(rnd() % 3) - 1, noCam = rnd() % 9 == 0, on = rnd() % 6 != 0, ai, di, ok;
        unsigned amb, dif;
        if (i % 4 == 0)
            lodNear = 2.0f, lodFar = 7.959596f, ai = 138, di = 128, az = 0.0f, el = 75.0f;
        else {
            lodNear = fr(0.0f, 30.0f);
            lodFar = i % 11 == 1 ? lodNear : lodNear + fr(0.0f, 40.0f);
            ai = (int)(rnd() % 256);
            di = (int)(rnd() % 256);
            az = (float)(int)(rnd() % 361);
            el = (float)(int)(rnd() % 91);
        }
        memset(car, 0, sizeof(car));
        memset(cam, 0, sizeof(cam));
        *(void **)(car + 0xe8) = carData;
        *(float *)(carData + 0xe824) = light;
        for (k = 0; k < 3; k++) {
            carPos[k] = fr(-100.0f, 100.0f);
            camPos[k] = carPos[k] + fr(-30.0f, 30.0f) * (i % 3 == 0 ? 0.1f : 1.0f);
        }
        memcpy(car + 0xf8 + 0x30, carPos, 12);
        memcpy(cam + 12, camPos, 12);
        ORIG(float, 0x14c51c8) = lodNear;
        ORIG(float, 0x14c51cc) = lodFar;
        ORIG(int, 0x14c5000) = ai;
        ORIG(int, 0x14c51d4) = di;
        ORIG(float, 0x14c4f08) = az;
        ORIG(float, 0x14c5380) = el;
        s_rAmbN = s_rLightN = s_rEnN = 0;
        memset(s_rLight, 0xcc, sizeof(s_rLight));
        ORIG_FN(f_light, 0x507950)(noCam ? NULL : cam, car, lod, on);
        calls++;
        ok = s_rEnN == 2 && s_rEn[0] == 0 && s_rEn[2] == -1 && s_rEn[1] == (on && lod < 1) && s_rEn[3] == s_rEn[1];
        if (on && lod < 1) {
            carLightCalc(noCam ? NULL : camPos, carPos, light, lod, ai, di, az, el, lodNear, lodFar, &amb, &dif, dir);
            ok = ok && s_rAmbN == 1 && s_rLightN == 1 && s_rAmb == amb && s_rLight[0] == 2 && s_rLight[1] == dif &&
                 !memcmp(&s_rLight[7], dir, 12);
            for (k = 2; k < 17; k++)
                if (k < 7 || k > 9)
                    ok = ok && s_rLight[k] == 0;
            if (!ok && bad < 5)
                printf("  carLight #%d: lod %d amb %08x / %08x dif %08x / %08x dir %08x %08x %08x / %08x %08x %08x\n",
                       i, lod, amb, s_rAmb, dif, s_rLight[1], ((unsigned *)dir)[0], ((unsigned *)dir)[1],
                       ((unsigned *)dir)[2], s_rLight[7], s_rLight[8], s_rLight[9]);
        } else
            ok = ok && s_rAmbN == 0 && s_rLightN == 0;
        if (!ok)
            bad++;
    }
    ORIG(void *, 0x7dd178) = savedFn[0];
    ORIG(void *, 0x7dd1b0) = savedFn[1];
    ORIG(void *, 0x7ddb28) = savedFn[2];
    memcpy((void *)0x404770, saved, 16);
    FlushInstructionCache(GetCurrentProcess(), (void *)0x404770, 16);
    return line("carLightCalc 0x507950", calls, bad);
}

int test_env(int iters)
{
    typedef void (__cdecl *f_pack)(unsigned *, int, int, int, int);
    typedef int (__cdecl *f_view)(void *, void *, void *, int);
    static const unsigned char answer1[16] = {0x8b, 0x44, 0x24, 0x10, 0xc7, 0x00, 0x01, 0x00, 0x00, 0x00,
                                              0xb8, 0x01, 0x00, 0x00, 0x00, 0xc3};
    static unsigned char carData[0xe830], car[0x200], drawn[0x40], root[0x330];
    unsigned char saved[16];
    unsigned rec1[5], rec2[5];
    float cam[16];
    long calls = 0, bad = 0;
    int i, k, fails = 0, n = iters > 20000 ? 20000 : iters;
    DWORD old;

    for (i = 0; i < n; i++) {
        int a = (int)(rnd() & 0x3ff) - 0x100, b = (int)rnd(), c = (int)rnd(), d = (int)(rnd() & 0xff);
        memset(rec1, 0, sizeof(rec1));
        memset(rec2, 0, sizeof(rec2));
        carEnvPack(rec1, a, b, c, d);
        ORIG_FN(f_pack, 0x508220)(rec2, a, b, c, d);
        calls++;
        if (memcmp(rec1, rec2, sizeof(rec1)))
            bad++;
    }
    fails += line("carEnvPack 0x508220", calls, bad);

    VirtualProtect((void *)0x404770, 16, PAGE_EXECUTE_READWRITE, &old);
    memcpy(saved, (void *)0x404770, 16);
    memcpy((void *)0x404770, answer1, 16);
    FlushInstructionCache(GetCurrentProcess(), (void *)0x404770, 16);
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float light = i % 7 == 0 ? 1.0f : fr(0.0f, 1.3f), lodNear = fr(0.0f, 30.0f), lodFar, carPos[3], camPos[3];
        int lod = (int)(rnd() % 3) - 1, kind = (int)(rnd() % 5), noCam = rnd() % 9 == 0, prev;
        unsigned char sl[4];
        double f;
        lodFar = i % 11 == 0 ? lodNear : lodNear + fr(0.0f, 40.0f);
        for (k = 0; k < 4; k++)
            sl[k] = (unsigned char)rnd();
        memset(car, 0, sizeof(car));
        memset(cam, 0, sizeof(cam));
        memset(root, 0, sizeof(root));
        memset(drawn, 0, sizeof(drawn));
        *(void **)(car + 0xe8) = carData;
        *(float *)(carData + 0xe824) = light;
        for (k = 0; k < 3; k++) {
            carPos[k] = fr(-100.0f, 100.0f);
            camPos[k] = carPos[k] + fr(-60.0f, 60.0f) * (i % 3 == 0 ? 0.1f : 1.0f);
        }
        memcpy(car + 0xf8 + 0x30, carPos, 12);
        memcpy(cam + 12, camPos, 12);
        *(unsigned *)root = 0x40000000u;
        *(unsigned *)(root + 8) = (unsigned)kind;
        *(int *)(root + 0x304) = prev = (int)rnd();
        *(void **)(drawn + 0x10) = root;
        ORIG(float, 0x14c51c8) = lodNear;
        ORIG(float, 0x14c51cc) = lodFar;
        ORIG(unsigned char, 0x14c4f0c) = sl[0];
        ORIG(unsigned char, 0x14c54e9) = sl[1];
        ORIG(unsigned char, 0x14c54e8) = sl[2];
        ORIG(unsigned char, 0x14c5004) = sl[3];
        memset((void *)0x14ee6a0, 0, 20);
        ORIG_FN(f_view, 0x507d10)(noCam ? NULL : cam, car, drawn, lod);
        memset(rec1, 0, sizeof(rec1));
        if (lod < 1) {
            f = carEnvFactor(noCam ? NULL : camPos, carPos, light, lodNear, lodFar, lod);
            carEnvPack(rec1, carEnvScale(sl[0], f), carEnvScale(sl[1], f), carEnvScale(sl[2], f),
                       carEnvScale(sl[3], f));
        }
        calls++;
        if (memcmp(rec1, (void *)0x14ee6a0, 20) ||
            *(int *)(root + 0x304) != (lod < 1 && kind ? (int)rec1[kind] : prev)) {
            if (bad < 5)
                printf("  carEnvView #%d: lod %d kind %d rec %08x %08x / %08x %08x  +0x304 %08x\n", i, lod, kind,
                       rec1[1], rec1[4], ORIG(unsigned, 0x14ee6a4), ORIG(unsigned, 0x14ee6b0),
                       *(unsigned *)(root + 0x304));
            bad++;
        }
    }
    memcpy((void *)0x404770, saved, 16);
    FlushInstructionCache(GetCurrentProcess(), (void *)0x404770, 16);
    fails += line("carEnvView 0x507d10", calls, bad);

    /* 0x501d80(camera matrix, car): the LOD of a made-up car (+0xe8 the car data: + 0x50 mode, + 0x54 model; + 0xf8
     * its matrix) at random distances, some exactly on a threshold, with random or the DVD's distances */
    {
        typedef int (__cdecl *f_lod)(void *, void *);
        calls = bad = 0;
        for (i = 0; i < n; i++) {
            float dist[3], carPos[3], camPos[3];
            int model = (int)(rnd() % 3), mode = (int)(rnd() % 5), got, want;
            if (i % 4 == 0)
                dist[0] = 2.0f, dist[1] = 7.959596f, dist[2] = 8.869697f;
            else {
                dist[0] = fr(0.0f, 12.0f);
                dist[1] = dist[0] + fr(0.0f, 10.0f);
                dist[2] = dist[1] + fr(0.0f, 10.0f);
            }
            memset(car, 0, sizeof(car));
            memset(cam, 0, sizeof(cam));
            *(void **)(car + 0xe8) = carData;
            *(int *)(carData + 0x50) = mode;
            *(int *)(carData + 0x54) = model;
            for (k = 0; k < 3; k++) {
                carPos[k] = fr(-100.0f, 100.0f);
                camPos[k] = carPos[k] + fr(-8.0f, 8.0f) * (i % 3 == 0 ? 0.3f : 1.0f);
            }
            if (i % 10 == 0) {      /* on a threshold along x */
                camPos[0] = carPos[0] + dist[rnd() % 3], camPos[1] = carPos[1], camPos[2] = carPos[2];
            }
            memcpy(car + 0xf8 + 0x30, carPos, 12);
            memcpy(cam + 12, camPos, 12);
            ORIG(float, 0x14c51c8) = dist[0];
            ORIG(float, 0x14c51cc) = dist[1];
            ORIG(float, 0x14c51d0) = dist[2];
            want = ORIG_FN(f_lod, 0x501d80)(cam, car);
            got = carLodPick(camPos, carPos, model, mode, dist);
            calls++;
            if (got != want) {
                if (bad < 5)
                    printf("  carLodPick #%d: model %d mode %d -> %d, original %d\n", i, model, mode, got, want);
                bad++;
            }
        }
        fails += line("carLodPick 0x501d80", calls, bad);
    }
    fails += test_carLight(n);
    return fails;
}
