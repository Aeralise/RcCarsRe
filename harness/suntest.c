/* The sun and lens flare's leaf functions (src\game\sunmath.c) against the mapped original, bit for bit:
 *  - 0x406f20 (a camera-space point on the near-plane window) on random cameras of both kinds (flag 1 at +0x230)
 *    and points, some with a depth under 1e-6;
 *  - 0x479b20 (the window to the viewport's pixels) on random cameras and points. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "peload.h"
#include "r3d_camera.h"
#include "sunflare.h"

static unsigned s_seed = 4718290;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (s_seed >> 8) & 0xffffff;
}

static float frand(float lo, float hi)
{
    return lo + (hi - lo) * (float)rnd() / 16777215.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

static void randCam(R3D_CAMERA *c)
{
    memset(c, 0, sizeof(*c));
    c->nearZ = frand(0.05f, 2.0f);
    c->zn = frand(0.01f, 1.0f);
    c->winX = frand(-1.0f, 0.0f);
    c->winY = frand(-1.0f, 0.0f);
    c->winW = frand(0.5f, 2.0f);
    c->winH = frand(0.5f, 2.0f);
    c->vpX = frand(0.0f, 300.0f);
    c->vpY = frand(0.0f, 300.0f);
    c->vpW = frand(320.0f, 2560.0f);
    c->vpH = frand(240.0f, 1440.0f);
    c->scaleX = c->vpW / c->winW;
    c->scaleY = c->vpH / c->winH;
    c->flags = rnd() % 5 ? 1u : 0u;
}

int test_sun(int iters)
{
    typedef void (__cdecl *f_win)(const void *, const float *, float *);
    typedef void (__cdecl *f_scr)(const void *, float *, const float *);
    R3D_CAMERA c;
    long calls = 0, bad = 0;
    int i, fails = 0, n = iters > 50000 ? 50000 : iters;
    for (i = 0; i < n; i++) {
        float p[3], a[2], b[2];
        randCam(&c);
        p[0] = frand(-500.0f, 500.0f);
        p[1] = frand(-500.0f, 500.0f);
        p[2] = rnd() % 13 == 0 ? frand(-1e-6f, 1e-6f) : frand(-50.0f, 2000.0f);
        a[0] = a[1] = b[0] = b[1] = -7.0f;
        ORIG_FN(f_win, 0x406f20)(&c, p, a);
        camViewToWin(&c, p, b);
        calls++;
        bad += memcmp(a, b, sizeof(a)) != 0;
    }
    fails += line("camViewToWin", calls, bad);
    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float w[2], a[2], b[2];
        randCam(&c);
        w[0] = frand(-3.0f, 3.0f);
        w[1] = frand(-3.0f, 3.0f);
        a[0] = a[1] = b[0] = b[1] = -7.0f;
        ORIG_FN(f_scr, 0x479b20)(&c, a, w);
        sunWinToScreen(&c, b, w);
        calls++;
        bad += memcmp(a, b, sizeof(a)) != 0;
    }
    fails += line("sunWinToScreen", calls, bad);
    return fails;
}
