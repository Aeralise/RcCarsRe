/* The race screen's marker / HUD leaf functions against the mapped original (src\game\hudmath.c):
 *  - the checkpoint markers' alpha 0x52b340 with the blink timer 0x165c530 and its phase 0x575f8c set here (the
 *    original returns the truncated value in eax and its callers use al: the low bytes are compared). */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "racelogic.h"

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

/* ---- the split screen dial's angles: the original 0x4b3210 with its draws hooked (5-byte jmps in the mapped copy:
 * 0x471610 the face, 0x4b2740 a sector, 0x4b2490 a needle), their angle arguments recorded ---- */

static float s_ang[16];
static int s_nAng;

static void __cdecl hSprite(void *rect, void *tex, unsigned color, int mode, void *uv)
{
    (void)rect, (void)tex, (void)color, (void)mode, (void)uv;
}
static void __cdecl hSector(void *tex, void *rect, float ang, int kind, int mirror, int flag)
{
    (void)tex, (void)rect, (void)kind, (void)mirror, (void)flag;
    if (s_nAng < 16)
        s_ang[s_nAng++] = ang;
}
static void __cdecl hNeedle(void *tex, void *rect, void *part, void *uv, float shift, float ang, int mirror)
{
    (void)tex, (void)rect, (void)part, (void)uv, (void)shift, (void)mirror;
    if (s_nAng < 16)
        s_ang[s_nAng++] = ang;
}

static void hookAt(unsigned addr, void *to, unsigned char *saved)
{
    DWORD old;
    unsigned char code[5];
    unsigned char *at = (unsigned char *)(uintptr_t)addr;
    int rel = (int)((unsigned char *)to - (at + 5));
    code[0] = 0xe9;
    memcpy(code + 1, &rel, 4);
    VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old);
    memcpy(saved, at, 5);
    memcpy(at, code, 5);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
}

static void unhookAt(unsigned addr, const unsigned char *saved)
{
    DWORD old;
    unsigned char *at = (unsigned char *)(uintptr_t)addr;
    VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, saved, 5);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
}

static int test_splitDial(int iters)
{
    typedef void (__cdecl *f_dial)(float, float, float, float, float, float, float, float, float, float, void *,
                                   void *);
    static const unsigned addr[3] = {0x471610, 0x4b2740, 0x4b2490};
    void *fn[3] = {(void *)hSprite, (void *)hSector, (void *)hNeedle};
    static const int order[8] = {0, 1, 0, 1, 2, 3, 2, 3};   /* the draws' angles: max, charge, their needles, ... */
    unsigned char saved[3][5];
    float rect[4] = {0.0f, 0.25f, 0.32f, 0.5f}, uv[4] = {1.0f, 0.0f, 0.0f, 1.0f}, ang[4];
    long calls = 0, bad = 0;
    int i, k, n = iters > 20000 ? 20000 : iters;
    for (k = 0; k < 3; k++)
        hookAt(addr[k], fn[k], saved[k]);
    for (i = 0; i < n; i++) {
        float a0 = fr(-90.0f, 0.0f), a1 = fr(90.0f, 200.0f), b0 = fr(-90.0f, 0.0f), b1 = fr(-260.0f, -150.0f);
        float charge = fr(0.0f, 120.0f), chargeMax = fr(0.0f, 120.0f), speed = fr(0.0f, 70.0f), mark = fr(0.0f, 70.0f);
        float fullA = 100.0f, fullB = 50.0f;
        if (i % 13 == 0)
            fullA = fr(-1e-6f, 1e-6f);
        if (i % 17 == 0)
            fullB = fr(-1e-6f, 1e-6f);
        if (i % 5 == 0)
            fullA = fr(-200.0f, 200.0f), fullB = fr(-100.0f, 100.0f);
        s_nAng = 0;
        ORIG_FN(f_dial, 0x4b3210)(a0, a1, b0, b1, charge, chargeMax, fullA, speed, mark, fullB, rect, uv);
        splitDialAngles(a0, a1, b0, b1, charge, chargeMax, fullA, speed, mark, fullB, ang);
        calls++;
        if (s_nAng != 8)
            bad++;
        else
            for (k = 0; k < 8; k++)
                if (memcmp(&s_ang[k], &ang[order[k]], 4)) {
                    bad++;
                    break;
                }
    }
    for (k = 0; k < 3; k++)
        unhookAt(addr[k], saved[k]);
    return line("splitDialAngles", calls, bad);
}

int test_hud(int iters)
{
    typedef int (__cdecl *f_alpha)(int, int);
    long calls = 0, bad = 0;
    int i, fails = 0, n = iters > 20000 ? 20000 : iters;
    float savedTimer = ORIG(float, 0x165c530);
    int savedPhase = ORIG(int, 0x575f8c);

    for (i = 0; i < n; i++) {
        float t = i % 7 == 0 ? fr(-0.2f, 0.0f) : i % 11 == 0 ? fr(0.4f, 0.7f) : fr(0.0f, 0.4f);
        int phase = (int)(rnd() & 1), cp = (int)(rnd() % 8), next = i % 3 == 0 ? (int)(rnd() % 8) : cp, r1, r2;
        if (i == 0)
            t = 0.0f;
        if (i == 1)
            t = 0.4f;
        ORIG(float, 0x165c530) = t;
        ORIG(int, 0x575f8c) = phase;
        r1 = ORIG_FN(f_alpha, 0x52b340)(cp, next) & 0xff;
        r2 = cpMarkerAlpha(cp, next, t, phase) & 0xff;
        calls++;
        if (r1 != r2)
            bad++;
    }
    fails += line("cpMarkerAlpha", calls, bad);
    ORIG(float, 0x165c530) = savedTimer;
    ORIG(int, 0x575f8c) = savedPhase;
    fails += test_splitDial(iters);
    return fails;
}
