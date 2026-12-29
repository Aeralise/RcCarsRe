/* The projected shadows' leaf functions against the mapped original (src\render\shdmath.c):
 *  - the circle / polygon test 0x413750 (with 0x411660 and 0x413830) on random polygons in the x / z plane;
 *  - the projector 0x45a220 on random faces: per face the original's "face ready" flag 0x83d3d4 is cleared (as
 *    0x45a170 does with its reset argument) and several sources are projected one after the other, so both the
 *    face setup and the cached path are compared; the results and the whole output records must match bit for bit.
 * (In this 32-bit build SHDSOURCE has the original's layout.) */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "collmath.h"
#include "shd.h"

typedef char shdsource_size_check[sizeof(SHDSOURCE) == 0x80 ? 1 : -1];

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

/* a polygon of n corners around c in the plane of the unit vectors ax / az */
static void randPoly(CPOLY *p, int n, const float *c, const float *ax, const float *az, float size)
{
    float a0 = fr(0.0f, 6.2831853f);
    int i, k;
    memset(p, 0, sizeof(*p));
    p->n = n;
    for (i = 0; i < n; i++) {
        float a = a0 + 6.2831853f * (float)i / (float)n + fr(-0.2f, 0.2f), rr = size * fr(0.5f, 1.0f);
        float cs = (float)cos(a) * rr, sn = (float)sin(a) * rr;
        for (k = 0; k < 3; k++)
            p->v[i][k] = c[k] + ax[k] * cs + az[k] * sn;
    }
}

int test_shd(int iters)
{
    typedef int (__cdecl *f_circle)(const CPOLY *, const float *, float);
    typedef int (__cdecl *f_project)(const CPOLY *, const float *, void *, const SHDSOURCE *, int);
    f_circle oCircle = (f_circle)0x413750;
    f_project oProject = (f_project)0x45a220;
    static const float X[3] = {1.0f, 0.0f, 0.0f}, Z[3] = {0.0f, 0.0f, 1.0f};
    long calls, bad, hits = 0;
    int i, fails = 0, n = iters > 20000 ? 20000 : iters;

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        CPOLY p;
        float c[3], q[3], r;
        int r1, r2;
        c[0] = fr(-50.0f, 50.0f), c[1] = fr(-5.0f, 5.0f), c[2] = fr(-50.0f, 50.0f);
        randPoly(&p, 3 + (int)(rnd() % 6), c, X, Z, fr(0.2f, 6.0f));
        q[0] = c[0] + fr(-9.0f, 9.0f), q[1] = fr(-5.0f, 5.0f), q[2] = c[2] + fr(-9.0f, 9.0f);
        r = fr(0.01f, 4.0f);
        if (i % 11 == 0)                /* the centre on a corner */
            q[0] = p.v[1][0], q[2] = p.v[1][2];
        if (i % 13 == 0)                /* a degenerate edge */
            memcpy(p.v[2], p.v[1], 12);
        r1 = shdCirclePolygonXZ(&p, q, r);
        r2 = oCircle(&p, q, r);
        calls++;
        hits += r1 != 0;
        if (r1 != r2)
            bad++;
    }
    fails += line("shdCirclePolygonXZ", calls, bad);
    if (hits < calls / 10 || hits > calls - calls / 10)
        printf("  (note: %ld of %ld circle tests hit)\n", hits, calls);

    calls = bad = 0;
    hits = 0;
    for (i = 0; i < n; i++) {
        CPOLY p;
        SHDSOURCE src;
        float nrm[3], ax[3], az[3], c[3], l;
        unsigned char o1[sizeof(SHDHIT)], o2[sizeof(SHDHIT)];
        int k, s, corners = 3 + (int)(rnd() % 6);
        /* a random plane: the normal and two axes across it */
        switch (i % 7) {
        case 0: nrm[0] = 0.0f, nrm[1] = 1.0f, nrm[2] = 0.0f; break;
        case 1: nrm[0] = 1.0f, nrm[1] = 0.0f, nrm[2] = 0.0f; break;     /* X along the direction: the Y branch */
        case 2: nrm[0] = -1.0f, nrm[1] = 0.0f, nrm[2] = 0.0f; break;
        case 3: nrm[0] = 0.0f, nrm[1] = 0.0f, nrm[2] = 1.0f; break;
        default:
            do {
                nrm[0] = fr(-1.0f, 1.0f), nrm[1] = fr(-1.0f, 1.0f), nrm[2] = fr(-1.0f, 1.0f);
                l = (float)sqrt(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
            } while (l < 0.1f);
            nrm[0] /= l, nrm[1] /= l, nrm[2] /= l;
            break;
        }
        if (fabs(nrm[1]) < 0.9f)
            ax[0] = -nrm[2], ax[1] = 0.0f, ax[2] = nrm[0];
        else
            ax[0] = 0.0f, ax[1] = -nrm[2], ax[2] = nrm[1];
        l = (float)sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
        ax[0] /= l, ax[1] /= l, ax[2] /= l;
        az[0] = nrm[1] * ax[2] - nrm[2] * ax[1];
        az[1] = nrm[2] * ax[0] - nrm[0] * ax[2];
        az[2] = nrm[0] * ax[1] - nrm[1] * ax[0];
        c[0] = fr(-80.0f, 80.0f), c[1] = fr(-5.0f, 20.0f), c[2] = fr(-80.0f, 80.0f);
        randPoly(&p, corners, c, ax, az, fr(0.2f, 5.0f));
        ORIG(int, 0x83d3d4) = 0;
        shdProjectNewFace();
        for (s = 0; s < 3; s++) {
            float h = fr(-1.2f, 1.2f), u = fr(-4.0f, 4.0f), w = fr(-4.0f, 4.0f);
            int r1, r2;
            memset(&src, 0, sizeof(src));
            src.type = (int)(rnd() % 5);
            if (rnd() % 4)
                src.type = 3;
            src.radius = fr(0.05f, 3.0f);
            if (i % 97 == 0 && s == 1)
                src.radius = 0.0f;
            h *= src.radius;
            for (k = 0; k < 3; k++)
                src.posCopy[k] = c[k] + nrm[k] * h + ax[k] * u + az[k] * w;
            memcpy(src.pos, src.posCopy, 12);
            memset(o1, 0x5a, sizeof(o1));
            memset(o2, 0x5a, sizeof(o2));
            r1 = shdProject(&p, nrm, (SHDHIT *)o1, &src, i % 5 == 4 && s == 2);
            r2 = oProject(&p, nrm, o2, &src, i % 5 == 4 && s == 2);
            calls++;
            hits += r1 != 0;
            if (r1 != r2 || memcmp(o1, o2, sizeof(o1))) {
                if (bad < 5)
                    printf("  shdProject #%d.%d: %d / %d, type %d, intensity %08x / %08x\n", i, s, r1, r2, src.type,
                           *(unsigned *)o1, *(unsigned *)o2);
                bad++;
            }
        }
    }
    fails += line("shdProject", calls, bad);
    if (hits < calls / 20)
        printf("  (note: only %ld of %ld projections hit)\n", hits, calls);
    return fails;
}
