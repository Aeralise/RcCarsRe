/* The noise generators (RCCARS.exe 0x49d970 .. 0x49e740). A generator (0x49db40) holds a permutation of 0 .. n - 1
 * drawn with srand(1) (0x49dc40) and n entries of its type, made by the type's init (0x49d970 -> the function table
 * 0x1493d30 + type * 0x10: entry size, init, value, a fourth function; filled once by 0x49d9c0 at the game's start).
 * Type 0 (the only one the game uses: 0x49db40(0, 0x100) for the stones 0x50c870, the cars' wheels 0x4f2910 and the
 * streams' noise kinds 0x523980) is 3D gradient noise: unit vectors drawn with srand(seed) (0x49dcf0), the value
 * at a point (0x49df90) the smooth-step blend (3 - 2 t) t^2 of the eight corners' gradient dot products, and with the
 * flag 2 that type 0 always has, mapped -0.3 .. 0.3 -> -1 .. 1 and clamped.
 * Both the permutation and the gradients reseed the C runtime's generator (srand(1), then srand(seed)): as in the
 * original, every generator made leaves rand() at the same place.
 * Interim: the types 1 .. 4 (0x49e190 / 0x49dd90, 0x49e4b0, 0x49e1e0 / 0x49e300, 0x49e270 / 0x49e740 with its
 * table 0x49e6a0 and the spline 0x1497c08 of 0x49d9c0) are not rebuilt: noiseCreate refuses them (no caller asks).
 * The arithmetic is the x87's at 53 bits (the original's precision control), i.e. double; harness\noisetest.c
 * compares it bit for bit. */
#include <math.h>
#include <stdlib.h>
#include "mem.h"
#include "noise.h"

double x87_sin(double x);           /* src\math\x87.c */
double x87_cos(double x);
double crt_floor(double x);         /* 0x548195 */

static const union { unsigned u; float f; } s_randScale = {0x38000100u};  /* 0x554478: 3.0518509e-05 (1 / 32767) */

static void crtSeed(unsigned s)
{
    srand(s);
}

static int crtRand(void)
{
    return rand();
}

static void (*s_seed)(unsigned) = crtSeed;
static int (*s_next)(void) = crtRand;

void noiseSetRandom(void (*seed)(unsigned), int (*next)(void))
{
    s_seed = seed ? seed : crtSeed;
    s_next = next ? next : crtRand;
}

/* @ 0x49dc40  out = a permutation of 0 .. n - 1: srand(1), then each place takes the k-th entry still free,
 * k = (int)(rand() / 32767 x the entries left) (at least the first) */
int noisePermute(int *out, int n)
{
    int *tmp, i, j, k, left;
    s_seed(1);
    tmp = (int *)memCalloc((size_t)n, 4);
    if (!tmp)
        return 0;
    for (i = 0; i < n; i++)
        tmp[i] = i;
    for (left = n; left > 0; left--) {
        j = -1;
        k = (int)((double)s_next() * (double)s_randScale.f * (double)left);    /* fild, fmul, fimul, __ftol */
        do {
            do
                j++;
            while (tmp[j] == -1);
        } while (--k > 0);
        *out++ = tmp[j];
        tmp[j] = -1;
    }
    memFree(tmp);
    return 1;
}

/* @ 0x49dc00 */
void noiseFree(NOISE *g)
{
    if (!g)
        return;
    if (g->grad)
        memFree(g->grad);
    if (g->perm)
        memFree(g->perm);
    memFree(g);
}

/* @ 0x49db40  a generator of n entries (0 < n < 0x8000) of the type, its permutation drawn; type 0 gets the flag 2.
 * The entries themselves come from noiseInit (0x49d970). */
NOISE *noiseCreate(int type, int n)
{
    NOISE *g;
    if (n <= 0 || n >= 0x8000 || type != 0)    /* (interim: only type 0's entry size 0xc is rebuilt) */
        return NULL;
    g = (NOISE *)memCalloc(sizeof(NOISE), 1);
    if (!g)
        return NULL;
    g->n = n;
    g->type = type;
    g->perm = (int *)memCalloc((size_t)n, 4);
    if (!g->perm) {
        memFree(g);
        return NULL;
    }
    g->grad = (float *)memCalloc((size_t)n, 0xc);
    if (!g->grad) {
        memFree(g->perm);
        memFree(g);
        return NULL;
    }
    if (!noisePermute(g->perm, g->n)) {
        noiseFree(g);
        return NULL;
    }
    if (g->type == 0)
        g->flags |= 2;
    return g;
}

/* @ 0x49dcf0 (type 0's init)  srand(seed); each entry a unit vector: z = 1 - 2 rand() / 32767, the angle
 * rand() / 32767 x 360 taken as radians by fcos / fsin (as the original), x / y on the circle of sqrt(1 - z^2) */
static void gradInit(NOISE *g, unsigned seed)
{
    float *v = g->grad, s;
    int i;
    double z, a;
    s_seed(seed);
    for (i = 0; i < g->n; i++, v += 3) {
        z = (double)s_next() * (double)s_randScale.f;
        z = 1.0f - (z + z);
        v[2] = (float)z;
        s = (float)sqrt(1.0f - z * (double)v[2]);             /* (the register's z times the stored one) */
        a = (double)s_next() * (double)s_randScale.f * (double)360.0f;
        v[0] = (float)(x87_cos(a) * (double)s);
        v[1] = (float)(x87_sin(a) * (double)s);
    }
}

/* @ 0x49d970  the type's init (the table's second function) */
void noiseInit(NOISE *g, unsigned seed)
{
    if (g && g->type == 0)
        gradInit(g, seed);
}

/* @ 0x49df90  type 0 at p: the cell (floor) and the place in it; the corners' gradients through the permutation
 * perm[(perm[(perm[(z + c) & m] + y + b) & m] + x + a) & m], their dot products with the place less the corner, blended
 * along z, y, x by (3 - 2 t) t^2; with the flag 2 below -0.3 -> -1, above 0.3 -> 1, between linear (NaN: -1) */
double noiseEval0(const NOISE *g, const float *p)
{
    static const union { unsigned u; float f; } k103 = {0x40555555u};    /* 0x554718: 3.3333333 */
    static const union { unsigned u; float f; } km03 = {0xbe99999au};    /* 0x554728: -0.3 */
    static const union { unsigned u; float f; } kp03 = {0x3e99999au};    /* 0x55450c: 0.3 */
    int c[3], i, a, b, k, m = g->n - 1, idx;
    float fr[3], s[3], v[2], w[2], u[2], r;
    double d, x, y, z;
    const float *gr;
    for (i = 0; i < 3; i++) {
        float f = (float)crt_floor((double)p[i]);
        c[i] = (int)f;                                       /* frndint, fistp (f is whole) */
        d = (double)p[i] - (double)c[i];                     /* fisub */
        fr[i] = (float)d;
        s[i] = (float)((3.0f - (d + d)) * d * d);
    }
    for (a = 0; a < 2; a++) {
        x = (double)fr[0] - (double)a;
        for (b = 0; b < 2; b++) {
            y = (double)fr[1] - (double)b;
            for (k = 0; k < 2; k++) {
                z = (double)fr[2] - (double)k;
                idx = g->perm[(g->perm[(g->perm[(c[2] + k) & m] + c[1] + b) & m] + c[0] + a) & m];
                gr = g->grad + idx * 3;
                v[k] = (float)(z * (double)gr[2] + y * (double)gr[1] + x * (double)gr[0]);
            }
            w[b] = (float)(((double)v[1] - (double)v[0]) * (double)s[2] + (double)v[0]);
        }
        u[a] = (float)(((double)w[1] - (double)w[0]) * (double)s[1] + (double)w[0]);
    }
    r = (float)(((double)u[1] - (double)u[0]) * (double)s[0] + (double)u[0]);
    if (!(g->flags & 2))
        return (double)r;
    if (!(r >= km03.f))                                      /* (fcomp: C0 also when unordered) */
        return -1.0;
    if (!(r <= kp03.f))
        return 1.0;
    return ((double)r - (double)km03.f) * (double)k103.f - 1.0;    /* (0x554720's 0.6 is never below 1e-6) */
}

/* @ 0x49d990  the type's value at p (the table's third function); the flag 1 maps it to 0 .. 1 */
double noiseValue(const NOISE *g, const float *p)
{
    double v;
    if (!g || g->type != 0)
        return 0.0;
    v = noiseEval0(g, p);
    if (g->flags & 1)
        v = (v + 1.0) * 0.5;
    return v;
}
