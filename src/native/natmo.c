/* the native renderer (RC_NATIVE_RENDER): the atmosphere on the native renderer - new code, not in the original game.
 * RcCarsRe.ini [Graphics]:
 *   DepthClouds=1  volumetric cumulus over the track's own sky dome. The original's sky is a dome mesh with one painted
 *                  panorama texture (Textures.*\sky_up*.csi: the sky, painted clouds, the horizon's rocks):
 *                  0. at the upload the painted clouds are taken out of the known panoramas' copies in memory
 *                     (natmoSkyClean: the land's line found, a smooth sky fitted above it, the land's texels kept)
 *                     and the PS2 tracks' cloud layers left out; the files are not touched;
 *                  1. once per view, at the dome's first draw: a ray march of a cloud shell (two spheres around a
 *                     planet's centre below the eye; Perlin-Worley shape + Worley detail noise, made here on the CPU)
 *                     at a third (from 1000 lines up) or half of the view's resolution, a new jitter each frame and
 *                     a temporal resolve;
 *                  2. after each draw of the dome (a texture named sky*, *_sky*, *cloud*): the same indexed draw again
 *                     (the dome's vertex shader, buffers and rasterizer state are still bound, so its depth is exactly
 *                     the dome's) with this file's pixel shader: the clouds, premultiplied, under the dome's fog,
 *                     above the painted land's line only; a stencil bit (0x80) lets each pixel take them once. The
 *                     light: from the level's SUN_AF mark (or night.c's moon), its colour and the ambient from the sky
 *                     texture's own colours; the extension mod's weathers change coverage, darkness and height.
 *   Volumetrics=1  sun shafts. With Shadows=realtime: a half resolution march of each pixel's ray up to ShadowRange
 *                  through the shadow maps (the dynamic and the level's, t8 / t9), blurred by depth; at full
 *                  resolution only the contrast round the view's mean is applied: haze more in the sun than the mean
 *                  is brighter, haze more in shade darker (with Foliage=1 the trees' own map, t30, too). While the sun
 *                  is on or near the view, with or without realtime shadows, the sky's pixels near it are blurred
 *                  radially: light over the land past an edge, less light on the sky behind an edge. The smoke's and
 *                  the dust's own light: nsmoke.c.
 *   Atmosphere=1   the air over the land from 25 m on (airPass / psair), in the sky picture's own horizon colour, warmer
 *                  towards the sun; the level's fog is recoloured there, not doubled.
 *   With Volumetrics, Sky or Atmosphere the sun stands where nsun.c puts it.
 *   Sky=1          the dome's own picture through a better filter, dithered (nskyhlsl.h, compiled into the dome's
 *                  generated pixel shader), and a round sun drawn on the dome where the SUN_AF mark stands instead of
 *                  sunflare.c's disc (natmoSunDrawn), behind the painted land, the level and the clouds.
 * Hooks (gfx_coordination.md): nrd3d11.c drawMeshNow (natmoSkyBefore / natmoSkyAfter), genPS / fxOf (PF_SKY), nrAtmoEnv
 * / nrAtmoDone / nrAtmoCompile; ndrv.c texUpload (natmoSkyClean, natmoTexUpload); nd8compat.c d8PostFx (natmoViewEnd);
 * sunflare.c. With the keys 0 none of them does anything. research\reimpl\testapp_atmosphere.md has the design and the
 * measurements. */
#ifdef RC_NATIVE_RENDER
#define COBJMACROS
#include <d3d11.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "modern.h"
#include "nr.h"
#include "nrfx.h"
#include "natmo.h"
#include "natmohlsl.h"
#include "weather.h"
#include "rtshadow.h"
#include "sunflare.h"
#include "nsun.h"
#include "nveg.h"
#include "tex.h"
#include "r3dobj.h"
#include "r3dscene.h"

#define RELEASE(p, T) do { if (p) { T##_Release(p); (p) = NULL; } } while (0)

/* ---- the sky textures' colours (natmoTexUpload) ---- */

#define SKY_SLOTS 63
#define CS_ROWS 9                   /* (the clear sky's model: clearBasis) */
#define CS_N (CS_ROWS + 12)
typedef struct SKYSTAT {
    const D8TEXTURE *t;
    float zenith[3], mid[3];        /* the mean of the top quarter, of the rows 30 .. 55 % (above the painted horizon) */
    int lineW, h;                   /* the painted skyline: a height per column (0 .. 65535 down the texture), 0 none */
    unsigned short *line;
    ID3D11Texture2D *lineT;
    ID3D11ShaderResourceView *lineSrv;
    int model;                      /* the clear sky's model below holds (natmoSkyClean) */
    float coef[CS_N][3], bottom;    /* ... its lowest row, 0 .. 1 of the picture */
} SKYSTAT;
static SKYSTAT s_sky[SKY_SLOTS];
static int s_skyNext;

static int skyName(const char *name)
{
    char low[64];
    int i;
    for (i = 0; name[i] && i < 63; i++)
        low[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    low[i] = 0;
    return !strncmp(low, "sky", 3) || strstr(low, "_sky") || strstr(low, "cloud");
}

/* a layer of clouds on a dome of its own (the PS2 tracks' *_clouds_*), not the sky itself */
static int skyLayer(const char *name)
{
    char low[64];
    int i;
    for (i = 0; name[i] && i < 63; i++)
        low[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    low[i] = 0;
    return strstr(low, "cloud") != NULL && strncmp(low, "sky", 3) != 0;
}

static void rowMean(const unsigned char *bgra, int w, int y0, int y1, float *out)
{
    double s[3] = {0, 0, 0};
    int x, y, n = 0;
    for (y = y0; y < y1; y++)
        for (x = 0; x < w; x++, n++) {
            const unsigned char *p = bgra + ((size_t)y * w + x) * 4;
            s[0] += p[2], s[1] += p[1], s[2] += p[0];
        }
    for (x = 0; x < 3; x++)
        out[x] = n ? (float)(s[x] / n / 255.0) : 0.6f;
}

/* the original's panoramas and what their land needs (looked at one by one, export\atmo_skies.png): the width of the
 * notches closed (columns either side), how far from the sky's colour a texel is land (|r| + |g| + |b|), dark: land is
 * darker than the sky (white clouds touch the rock of sky_up), the rows kept above the line, the soft edge's rows;
 * all in a 512 x 256 picture. clean: the painted clouds are taken out (only these known pictures: another one may
 * have a painted sun) */
typedef struct SKYSET {
    const char *name;
    int clean, notch, dark;
    float grow, keep, soft;
} SKYSET;
static const SKYSET s_skySet[] = {
    {"sky_up", 1, 5, 1, 60.0f, 0.0f, 3.0f},
    {"sky_up_c", 1, 15, 0, 60.0f, 2.0f, 4.0f},
    {"sky_up_c2", 1, 15, 0, 60.0f, 2.0f, 4.0f},
    {"sky_up_u", 1, 15, 0, 22.0f, 6.0f, 4.0f},
    {NULL, 0, 15, 0, 60.0f, 2.0f, 4.0f},    /* any other */
};

/* the painted skyline of a panorama (sky_up*.csi: rocks and hills over the lower edge): for every column the first
 * row that is not sky, so the clouds stay behind the rocks. 1. the path across the picture with the strongest edge
 * (the colour above / below, darker and rougher below, smooth above; dynamic programming, a jump costs); 2. notches
 * under 31 columns closed; 3. each column grown upwards while its pixels differ from the sky's colour of the row
 * (the columns whose line is well below); 4. a median over 9 columns. px: r g b floats. */
static unsigned short *skyLine(const float *px, int W, int H, const SKYSET *set)
{
    enum { REACH = 7 };
    const int NOTCH = set->notch;
    int y0 = H * 45 / 100, y1 = H - 4, x, y, d, k, *L, *M;
    size_t n = (size_t)W * H;
    float *c = (float *)calloc((size_t)W * (H + 1) * 4, sizeof(float));     /* column sums: r g b, roughness */
    float *S = (float *)malloc(n * sizeof(float));
    signed char *P = (signed char *)calloc(n, 1);
    float *ref = (float *)calloc((size_t)H * 4, sizeof(float));
    unsigned short *out = (unsigned short *)malloc((size_t)W * sizeof(*out));
    static const float lw[3] = {0.3f, 0.59f, 0.11f};
    L = (int *)malloc((size_t)W * 2 * sizeof(int));
    M = L ? L + W : NULL;
    if (!c || !S || !P || !ref || !out || !L) {
        free(out);
        out = NULL;
        goto done;
    }
#define SKYPX(X, Y, K) px[((size_t)(Y) * W + (X)) * 3 + (K)]
#define SKYLUM(X, Y) (SKYPX(X, Y, 0) * lw[0] + SKYPX(X, Y, 1) * lw[1] + SKYPX(X, Y, 2) * lw[2])
#define CS(X, Y, K) c[((size_t)(Y) * W + (X)) * 4 + (K)]
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            float g = fabsf(SKYLUM((x + 1) % W, y) - SKYLUM((x + W - 1) % W, y));
            if (y > 0 && y < H - 1)
                g += fabsf(SKYLUM(x, y + 1) - SKYLUM(x, y - 1));
            for (k = 0; k < 3; k++)
                CS(x, y + 1, k) = CS(x, y, k) + SKYPX(x, y, k);
            CS(x, y + 1, 3) = CS(x, y, 3) + g;
        }
    for (x = 0; x < W; x++)
        for (y = y0; y < y1; y++) {
            float e2 = 0.0f, dark = 0.0f, rough, best = -1e18f;
            int b8 = y + 8 < H ? y + 8 : H, bestD = 0;
            for (k = 0; k < 3; k++) {
                float df = (CS(x, y, k) - CS(x, y - 4, k) - CS(x, y + 4, k) + CS(x, y, k)) * 0.25f;
                e2 += df * df;
                dark += df * lw[k];
            }
            rough = (CS(x, b8, 3) - CS(x, y, 3)) / (float)(b8 - y) - (CS(x, y, 3) - CS(x, y - 24, 3)) * (1.6f / 24.0f);
            rough = rough < -20.0f ? -20.0f : rough > 30.0f ? 30.0f : rough;
            if (x == 0)
                best = 0.0f;
            for (d = -REACH; x > 0 && d <= REACH; d++)
                if (y + d >= y0 && y + d < y1) {
                    float v = S[(size_t)(y + d) * W + x - 1] - 2.0f * (float)(d < 0 ? -d : d);
                    if (v > best)
                        best = v, bestD = d;
                }
            P[(size_t)y * W + x] = (signed char)bestD;
            S[(size_t)y * W + x] = best + 0.35f * sqrtf(e2) + (dark > 0.0f ? dark : 0.0f) + rough;
        }
    for (k = y0, y = y0; y < y1; y++)
        if (S[(size_t)y * W + W - 1] > S[(size_t)k * W + W - 1])
            k = y;
    for (x = W - 1; x >= 0; x--) {
        L[x] = k;
        k += P[(size_t)k * W + x];
    }
    for (x = 0; x < W; x++)
        for (M[x] = H, d = -NOTCH; d <= NOTCH; d++)
            if (L[(x + d + W) % W] < M[x])
                M[x] = L[(x + d + W) % W];
    for (x = 0; x < W; x++)
        for (L[x] = 0, d = -NOTCH; d <= NOTCH; d++)
            if (M[(x + d + W) % W] > L[x])
                L[x] = M[(x + d + W) % W];
    for (y = y0; y < H; y++) {
        float *r = ref + y * 4;
        for (x = 0; x < W; x++)
            if (y < L[x] - 14) {
                for (k = 0; k < 3; k++)
                    r[k] += SKYPX(x, y, k);
                r[3] += 1.0f;
            }
        if (r[3] <= (float)(W / 8))
            r[3] = 0.0f;
        for (k = 0; k < 3 && r[3] > 0.0f; k++)
            r[k] /= r[3];
    }
    for (x = 0; x < W; x++) {
        int miss = 0;
        M[x] = y = L[x];
        while (y > y0 && L[x] - y < 26 && miss < 3) {
            const float *r = ref + --y * 4;
            if (r[3] <= 0.0f)
                continue;
            if (fabsf(SKYPX(x, y, 0) - r[0]) + fabsf(SKYPX(x, y, 1) - r[1]) + fabsf(SKYPX(x, y, 2) - r[2]) > set->grow &&
                (!set->dark || SKYLUM(x, y) - (r[0] * lw[0] + r[1] * lw[1] + r[2] * lw[2]) < -12.0f))
                M[x] = y, miss = 0;
            else
                miss++;
        }
    }
    for (x = 0; x < W; x++) {       /* the median of 9 */
        int v[9], i, j;
        for (i = 0; i < 9; i++) {
            int t = M[(x + i - 4 + W) % W];
            for (j = i; j > 0 && v[j - 1] > t; j--)
                v[j] = v[j - 1];
            v[j] = t;
        }
        out[x] = (unsigned short)((float)(v[4] - 1) / (float)H * 65535.0f);
    }
#undef SKYPX
#undef SKYLUM
#undef CS
done:
    free(c);
    free(S);
    free(P);
    free(ref);
    free(L);
    return out;
}

/* a texel as painted: the weather's tint (weather.c weatherSkyPicture: grey, darker, 6 / 3 / 0 added to b / g / r)
 * undone, so a tinted sky is judged as the plain one; and the tint again */
static void untint(const WEATHERDEF *w, const unsigned char *bgra, float *rgb)
{
    float r = bgra[2], g = bgra[1], b = bgra[0], l;
    if (w && w->skyTint && w->skyDark > 0.05f && w->skyKeep > 0.02f) {
        g = (g - 3.0f) / w->skyDark, b = (b - 6.0f) / w->skyDark, r /= w->skyDark;
        l = 0.299f * r + 0.587f * g + 0.114f * b;
        r = l + (r - l) / w->skyKeep, g = l + (g - l) / w->skyKeep, b = l + (b - l) / w->skyKeep;
    }
    rgb[0] = r, rgb[1] = g, rgb[2] = b;
}

static void retint(const WEATHERDEF *w, float *rgb)
{
    if (w && w->skyTint && w->skyDark > 0.05f && w->skyKeep > 0.02f) {
        float l = 0.299f * rgb[0] + 0.587f * rgb[1] + 0.114f * rgb[2];
        rgb[0] = (l + (rgb[0] - l) * w->skyKeep) * w->skyDark;
        rgb[1] = (l + (rgb[1] - l) * w->skyKeep) * w->skyDark + 3.0f;
        rgb[2] = (l + (rgb[2] - l) * w->skyKeep) * w->skyDark + 6.0f;
    }
}

/* the clear sky's model: nine heights down to the skyline's lowest row (linear between), plus two waves round the
 * horizon whose strength is a parabola of the height. It is smooth everywhere and closes round the panorama. */
static void clearBasis(float u, float v, float *b)
{
    float t, c[4];
    int k, h;
    v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    t = v * (CS_ROWS - 1);
    for (k = 0; k < CS_ROWS; k++) {
        float d = 1.0f - fabsf(t - (float)k);
        b[k] = d > 0.0f ? d : 0.0f;
    }
    for (h = 0; h < 2; h++)
        c[h * 2] = cosf(6.2831853f * (h + 1) * u), c[h * 2 + 1] = sinf(6.2831853f * (h + 1) * u);
    for (h = 0; h < 4; h++)
        b[CS_ROWS + h * 3] = c[h], b[CS_ROWS + h * 3 + 1] = c[h] * v, b[CS_ROWS + h * 3 + 2] = c[h] * v * v;
}

/* the model fitted to the sky's texels over the line (rows; bottom: the lowest), clouds left out: least squares with
 * weights that fall for texels off the model, fastest for the brighter ones. 0: no solution */
static int clearFit(const float *px, int W, int H, const unsigned short *line, float bottom, double coef[CS_N][3])
{
    static const double lw[3] = {0.3, 0.59, 0.11};
    int it, i, j, k, x, y;
    memset(coef, 0, sizeof(double) * CS_N * 3);
    for (it = 0; it < 14; it++) {
        double A[CS_N][CS_N + 3], sw = 0.0, s2 = it > 4 ? 25.0 : 144.0;
        memset(A, 0, sizeof(A));
        for (y = 1; y < H; y += 3)
            for (x = y % 4; x < W; x += 4) {
                const float *q = px + ((size_t)y * W + x) * 3;
                float b[CS_N];
                double r[3], l = 0.0, e = 0.0, w = 1.0;
                if ((float)y >= (float)line[x] / 65535.0f * H - 6.0f)
                    continue;
                clearBasis((float)x / W, (float)y / bottom, b);
                if (it) {
                    for (k = 0; k < 3; k++) {
                        for (r[k] = q[k], i = 0; i < CS_N; i++)
                            r[k] -= coef[i][k] * b[i];
                        l += r[k] * lw[k];
                        e += r[k] * r[k];
                    }
                    if (l <= 0.0)
                        e *= 0.35 * 0.35;
                    w = 1.0 / (1.0 + e / s2);
                    w *= w;
                }
                sw += w;
                for (i = 0; i < CS_N; i++) {
                    if (b[i] == 0.0f)
                        continue;
                    for (j = 0; j < CS_N; j++)
                        A[i][j] += w * b[i] * b[j];
                    for (k = 0; k < 3; k++)
                        A[i][CS_N + k] += w * b[i] * q[k];
                }
            }
        if (sw < 50.0)
            return 0;
        for (i = 0; i < CS_N; i++)
            for (j = 0; j < CS_N + 3; j++)
                A[i][j] /= sw;
        for (k = 1; k < CS_ROWS - 1; k++) {     /* (heights without clear texels follow their neighbours) */
            static const double d[3] = {1.0, -2.0, 1.0};
            for (i = 0; i < 3; i++)
                for (j = 0; j < 3; j++)
                    A[k - 1 + i][k - 1 + j] += 2e-3 * d[i] * d[j];
        }
        for (i = CS_ROWS; i < CS_N; i++)
            A[i][i] += 3e-3;
        for (i = 0; i < CS_N; i++) {            /* Gauss-Jordan (symmetric, positive) */
            double p = A[i][i];
            if (p < 1e-12)
                return 0;
            for (j = i; j < CS_N + 3; j++)
                A[i][j] /= p;
            for (k = 0; k < CS_N; k++)
                if (k != i && A[k][i] != 0.0) {
                    double f = A[k][i];
                    for (j = i; j < CS_N + 3; j++)
                        A[k][j] -= f * A[i][j];
                }
        }
        for (i = 0; i < CS_N; i++)
            for (k = 0; k < 3; k++)
                coef[i][k] = A[i][CS_N + k];
    }
    return 1;
}

static unsigned short *s_cleanLine;     /* the line natmoSkyClean found, for the natmoTexUpload that follows */
static int s_cleanLineW, s_cleanModel;
static float s_cleanCoef[CS_N][3], s_cleanBottom;

#define SKYW 512
#define SKYH 256
/* ndrv.c texUpload, before the texture is made: with DepthClouds the painted clouds are taken out of the sky's
 * pictures (the copies in memory being uploaded; no file is touched). The panoramas: everything over the painted
 * land becomes the clear sky's model, the land's texels stay as they are. The PS2 tracks' cloud layers (*cloud*, a
 * second dome over a plain sky): made clear, unless the layer is closed (no clear part: it is the sky itself). */
void natmoSkyClean(const char *name, unsigned char *const *levels, int width, int height, int mips)
{
    const SKYSET *set = s_skySet;
    const WEATHERDEF *wd = weatherDef();
    double coef[CS_N][3];
    float *px, bottom = 0.0f, keepV[SKYW];
    int x, y, m, k, changed = 0;
    int64_t t0;
    free(s_cleanLine);
    s_cleanLine = NULL;
    s_cleanModel = 0;
    if (!(g_modern.depthClouds || g_modern.sky) || !name || !skyName(name) || !levels[0] || width < 1 || height < 1)
        return;
    if (skyLayer(name) && !g_modern.depthClouds)
        return;
    if (skyLayer(name)) {
        double sum = 0.0;
        for (x = 0; x < width * height; x++)
            sum += levels[0][x * 4 + 3];
        sum /= (double)width * height;
        if (sum > 240.0)
            return;
        for (m = 0; m < mips; m++) {
            int w = width >> m > 0 ? width >> m : 1, h = height >> m > 0 ? height >> m : 1;
            memset(levels[m], 0, (size_t)w * h * 4);
        }
        logLevel(3, "atmo: painted cloud layer %s left out (mean alpha %.0f)\n", name, sum);
        return;
    }
    if (width < 128 || height < 64)
        return;
    t0 = platCounter();
    while (set->name && _stricmp(set->name, name))
        set++;
    if (!(px = (float *)malloc(sizeof(float) * 3 * SKYW * SKYH)))
        return;
    for (y = 0; y < SKYH; y++)
        for (x = 0; x < SKYW; x++)
            untint(wd, levels[0] + ((size_t)(y * height / SKYH) * width + x * width / SKYW) * 4,
                   px + (y * SKYW + x) * 3);
    s_cleanLine = skyLine(px, SKYW, SKYH, set);
    s_cleanLineW = SKYW;
    if (s_cleanLine && set->clean && g_modern.depthClouds) {    /* (Sky alone: only the land's line, for the sun) */
        for (x = 0; x < SKYW; x++)
            if ((float)s_cleanLine[x] / 65535.0f * SKYH > bottom)
                bottom = (float)s_cleanLine[x] / 65535.0f * SKYH;
        if (bottom > 16.0f && clearFit(px, SKYW, SKYH, s_cleanLine, bottom, coef)) {
            int r = set->dark ? 1 : 2, i;
            for (i = 0; i < CS_N; i++)
                for (k = 0; k < 3; k++)
                    s_cleanCoef[i][k] = (float)coef[i][k];
            s_cleanBottom = bottom / SKYH;
            s_cleanModel = 1;
            for (x = 0; x < SKYW; x++)          /* the land's top row, the columns beside it too */
                for (keepV[x] = 1e9f, k = -r; k <= r; k++) {
                    float v = (float)s_cleanLine[(x + k + SKYW) % SKYW] / 65535.0f * SKYH + 1.0f - set->keep;
                    if (v < keepV[x])
                        keepV[x] = v;
                }
            for (m = 0; m < mips; m++) {
                int w = width >> m > 0 ? width >> m : 1, h = height >> m > 0 ? height >> m : 1;
                for (y = 0; y < h; y++)
                    for (x = 0; x < w; x++) {
                        unsigned char *d = levels[m] + ((size_t)y * w + x) * 4;
                        float yy = (float)y * SKYH / h, a = (keepV[x * SKYW / w] - yy) / set->soft, b[CS_N], c[3], n;
                        int i;
                        if (a <= 0.0f)
                            continue;
                        a = a > 1.0f ? 1.0f : a;
                        clearBasis((float)x / w, yy / bottom, b);
                        for (k = 0; k < 3; k++)
                            for (c[k] = 0.0f, i = 0; i < CS_N; i++)
                                c[k] += (float)coef[i][k] * b[i];
                        retint(wd, c);
                        n = x * 0.75487766f + y * 0.56984029f;  /* (dithered: no bands in the gradient) */
                        n -= floorf(n);
                        for (k = 0; k < 3; k++) {
                            float o = d[2 - k], v = floorf(o + (c[k] - o) * a + n);
                            d[2 - k] = (unsigned char)(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v);
                        }
                        changed++;
                    }
            }
        }
    }
    free(px);
    logLevel(3, "atmo: %s: the painted clouds %s, the land kept (%i texels of sky, %.0f ms)\n", name,
             changed ? "taken out" : "left as they are", changed,
             (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq());
    {   /* (test aid RCCARSRE_SKYDUMP=<folder>: the picture and the land's line, raw BGRA / 16 bit, for the sheets) */
        char dir[MAX_PATH], path[MAX_PATH];
        FILE *f;
        if (platGetEnv("RCCARSRE_SKYDUMP", dir, sizeof(dir)) && dir[0]) {
            _snprintf(path, sizeof(path), "%s\\%s_%ix%i.raw", dir, name, width, height);
            path[sizeof(path) - 1] = 0;
            if ((f = fopen(path, "wb")) != NULL) {
                fwrite(levels[0], 4, (size_t)width * height, f);
                if (s_cleanLine)
                    fwrite(s_cleanLine, 2, SKYW, f);
                fclose(f);
            }
        }
    }
}

static int atmoInit(const NRATMOENV *e);

void natmoTexUpload(const char *name, D8TEXTURE *t, const unsigned char *bgra, int width, int height)
{
    SKYSTAT *s;
    if (!(g_modern.depthClouds || g_modern.volumetrics || g_modern.sky || g_modern.atmosphere) || !t || !name || !skyName(name))
        return;
    nsunSkyKeep(name, bgra, width, height);     /* (a test aid) */
    s = &s_sky[s_skyNext];
    s->t = t;
    RELEASE(s->lineSrv, ID3D11ShaderResourceView);
    RELEASE(s->lineT, ID3D11Texture2D);
    free(s->line);
    s->line = NULL;
    s->lineW = 0;
    s->h = height;
    s->line = s_cleanLine;          /* (natmoSkyClean's; a small picture is a plain gradient without one) */
    s->lineW = s_cleanLine ? s_cleanLineW : 0;
    s_cleanLine = NULL;
    s->model = s_cleanModel;
    s_cleanModel = 0;
    memcpy(s->coef, s_cleanCoef, sizeof(s->coef));
    s->bottom = s_cleanBottom;
    if (bgra && width > 0 && height >= 4) {
        rowMean(bgra, width, 0, height / 4, s->zenith);
        rowMean(bgra, width, height * 30 / 100, height * 55 / 100, s->mid);
    } else {
        s->zenith[0] = 0.35f, s->zenith[1] = 0.55f, s->zenith[2] = 0.9f;
        s->mid[0] = 0.7f, s->mid[1] = 0.8f, s->mid[2] = 0.92f;
    }
    t->tdFlags = (t->tdFlags & 0xfffffu) | NATMO_TD_SKY | (unsigned)(s_skyNext + 1) << 20;
    logLevel(3, "atmo: sky texture %s (%ix%i): zenith %.2f %.2f %.2f, sky %.2f %.2f %.2f\n", name, width, height,
             s->zenith[0], s->zenith[1], s->zenith[2], s->mid[0], s->mid[1], s->mid[2]);
    s_skyNext = (s_skyNext + 1) % SKY_SLOTS;
    {                               /* (the shaders and the noise now, while the level loads: no hitch in the race) */
        NRATMOENV e;
        nrAtmoEnv(&e);
        if (e.dev && e.ctx && !e.offTarget)
            atmoInit(&e);
    }
}

/* the pass's sky texture's stats slot (-1: a sky without its stats), -2: not a sky */
static int skySlot(const NRPASS *p)
{
    int s;
    for (s = 0; s < NR_STAGES && p->st[s].cop != NRTOP_DISABLE; s++) {
        const D8TEXTURE *t = nrD8Of(p->tex[s]);
        if (t && (t->tdFlags & NATMO_TD_SKY)) {
            int k = NATMO_TD_SLOT(t->tdFlags);
            return k >= 0 && k < SKY_SLOTS && s_sky[k].t == t ? k : -1;
        }
    }
    return -2;
}

/* ---- Sky=1: the dome's creases ----
 * The original's dome is some 20 upright faces under a nearly flat lid. The painted sky's gradient breaks where they meet: dark
 * straight lines across the sky, hidden by the painted clouds only (2026-12-29, the user: "the stripes of the original
 * skybox's edges should go"). With the painted clouds out the sky is a smooth model of the picture's u, v; here it is looked
 * up through the dome in SM_W x SM_H directions from the eye, and the shader reads that small map with a wide smooth filter
 * wherever the picture is sky (nskyhlsl.h). Made again when the eye has moved SM_MOVE metres. */
#define SM_W 48
#define SM_H 24
#define SM_LOW (-20.0f)             /* degrees over the horizon: the lowest row's edge; the highest: the zenith */
#define SM_MOVE 1.0f
typedef struct SMMAP {
    const D8TEXTURE *t;
    float eye[3];
    unsigned used;
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *srv;
} SMMAP;
static SMMAP s_sm[3];               /* (split screen: an eye each) */
static unsigned s_smUse;
typedef struct SMTRI { float a[3], e1[3], e2[3], uv[3][2]; } SMTRI;
static SMTRI *s_smTri;
static int s_smTris;
static const R3DOBJ *s_smEnv;

static void smDome(void)
{
    int m, f, l, k, a, n = 0, pass;
    free(s_smTri);
    s_smTri = NULL;
    s_smTris = 0;
    s_smEnv = g_scene->env;
    for (pass = 0; pass < 2; pass++) {
        for (n = 0, m = 0; m < g_scene->nMeshes; m++) {
            const R3DOBJ *o = g_scene->meshes[m];
            if (!o || o->inst || !o->faces || !o->verts || !o->uvs)
                continue;
            for (f = 0; f < o->nFaces; f++) {
                const R3DFACE *fc = &o->faces[f];
                for (l = 0; l < fc->nLayers && !fc->tex[l]; l++)
                    ;
                if (l == fc->nLayers || fc->n < 3 || !skyName(fc->tex[l]->name) || skyLayer(fc->tex[l]->name))
                    continue;
                for (k = 2; k < fc->n; k++, n++) {
                    SMTRI *t = pass ? &s_smTri[n] : NULL;
                    float p[3][3];
                    int c[3], i;
                    if (!t)
                        continue;
                    c[0] = 0, c[1] = k - 1, c[2] = k;
                    for (i = 0; i < 3; i++) {
                        const float *v = o->verts[fc->idx[c[i]]], *w = o->world;
                        int ui = fc->uv[fc->nAll * c[i] + l];
                        for (a = 0; a < 3; a++)
                            p[i][a] = v[0] * w[a] + v[1] * w[4 + a] + v[2] * w[8 + a] + w[12 + a];
                        t->uv[i][0] = ui < o->nUVs ? o->uvs[ui][0] : 0.0f;
                        t->uv[i][1] = ui < o->nUVs ? o->uvs[ui][1] : 0.0f;
                    }
                    for (a = 0; a < 3; a++)
                        t->a[a] = p[0][a], t->e1[a] = p[1][a] - p[0][a], t->e2[a] = p[2][a] - p[0][a];
                }
            }
        }
        if (!pass && (!n || n > 4000 || !(s_smTri = (SMTRI *)malloc((size_t)n * sizeof(SMTRI)))))
            return;                 /* (a finely made dome has no creases to speak of) */
    }
    s_smTris = n;
}

/* the dome's u, v in a direction, how far it is; 0: nothing there */
static float smRay(const float *o, const float *d, float *uv)
{
    float best = 1e30f;
    int i;
    for (i = 0; i < s_smTris; i++) {
        const SMTRI *t = &s_smTri[i];
        float p[3], q[3], s[3], det, u, v, r;
        p[0] = d[1] * t->e2[2] - d[2] * t->e2[1], p[1] = d[2] * t->e2[0] - d[0] * t->e2[2], p[2] = d[0] * t->e2[1] - d[1] * t->e2[0];
        det = t->e1[0] * p[0] + t->e1[1] * p[1] + t->e1[2] * p[2];
        if (fabsf(det) < 1e-9f)
            continue;
        det = 1.0f / det;
        s[0] = o[0] - t->a[0], s[1] = o[1] - t->a[1], s[2] = o[2] - t->a[2];
        u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * det;
        if (u < -1e-4f || u > 1.0001f)
            continue;
        q[0] = s[1] * t->e1[2] - s[2] * t->e1[1], q[1] = s[2] * t->e1[0] - s[0] * t->e1[2], q[2] = s[0] * t->e1[1] - s[1] * t->e1[0];
        v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * det;
        if (v < -1e-4f || u + v > 1.0001f)
            continue;
        r = (t->e2[0] * q[0] + t->e2[1] * q[1] + t->e2[2] * q[2]) * det;
        if (r <= 0.0f || r >= best)
            continue;
        best = r;
        uv[0] = t->uv[0][0] * (1.0f - u - v) + t->uv[1][0] * u + t->uv[2][0] * v;
        uv[1] = t->uv[0][1] * (1.0f - u - v) + t->uv[1][1] * u + t->uv[2][1] * v;
    }
    return best < 1e30f ? best : 0.0f;
}

static void smFill(ID3D11DeviceContext *ctx, SMMAP *m, const SKYSTAT *s)
{
    static float px[SM_H + 1][SM_W][4];
    const WEATHERDEF *wd = weatherDef();
    int x, y, i, k;
    for (y = SM_H - 1; y >= 0; y--)     /* (from the zenith down: a ray under the dome's edge takes the row above) */
        for (x = 0; x < SM_W; x++) {
            float az = 6.2831853f * ((float)x + 0.5f) / SM_W, el, d[3], uv[2], b[CS_N], c[3], far_;
            el = (SM_LOW + (90.0f - SM_LOW) * ((float)y + 0.5f) / SM_H) * 0.017453292f;
            d[0] = sinf(az) * cosf(el), d[1] = sinf(el), d[2] = cosf(az) * cosf(el);
            if ((far_ = smRay(m->eye, d, uv)) <= 0.0f) {
                if (y + 1 < SM_H)
                    memcpy(px[y][x], px[y + 1][x], sizeof(px[y][x]));
                else
                    memset(px[y][x], 0, sizeof(px[y][x]));
                continue;
            }
            clearBasis(uv[0], (uv[1] < 0.0f ? 0.0f : uv[1] > 1.0f ? 1.0f : uv[1]) / s->bottom, b);
            for (k = 0; k < 3; k++)
                for (c[k] = 0.0f, i = 0; i < CS_N; i++)
                    c[k] += s->coef[i][k] * b[i];
            retint(wd, c);
            for (k = 0; k < 3; k++)
                px[y][x][k] = c[k] < 0.0f ? 0.0f : c[k] > 255.0f ? 1.0f : c[k] / 255.0f;
            px[y][x][3] = far_;
        }
    for (k = 65535, i = 0; i < s->lineW; i++)
        k = s->line[i] < k ? s->line[i] : k;
    px[SM_H][0][0] = s->lineW ? (float)k / 65535.0f - 0.03f : 0.0f;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)m->tex, 0, NULL, px, sizeof(px[0]), 0);
}

void natmoSmoothBind(ID3D11Device *dev, ID3D11DeviceContext *ctx, const NRPASS *p)
{
    ID3D11ShaderResourceView *srv = NULL;
    int k = skySlot(p), i;
    if (k >= 0 && s_sky[k].model && g_scene && g_scene->env && g_scene->meshes) {
        SMMAP *m = NULL, *old = &s_sm[0];
        float v[16], eye[3];
        if (s_smEnv != g_scene->env) {
            smDome();
            for (i = 0; i < 3; i++)
                s_sm[i].t = NULL;
        }
        nrGetCamera(v, NULL);
        for (i = 0; i < 3; i++)
            eye[i] = -(v[12] * v[i * 4] + v[13] * v[i * 4 + 1] + v[14] * v[i * 4 + 2]);
        for (i = 0; i < 3; i++) {
            SMMAP *q = &s_sm[i];
            if (q->t == s_sky[k].t && fabsf(q->eye[0] - eye[0]) + fabsf(q->eye[1] - eye[1]) + fabsf(q->eye[2] - eye[2]) < SM_MOVE)
                m = q;
            if (q->used < old->used)
                old = q;
        }
        if (!m && s_smTris) {
            m = old;
            if (!m->srv) {
                D3D11_TEXTURE2D_DESC td;
                memset(&td, 0, sizeof(td));
                td.Width = SM_W, td.Height = SM_H + 1;
                td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
                td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                if (FAILED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &m->tex)) ||
                    FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)m->tex, NULL, &m->srv))) {
                    RELEASE(m->tex, ID3D11Texture2D);
                    m = NULL;
                }
            }
            if (m) {
                m->t = s_sky[k].t;
                memcpy(m->eye, eye, sizeof(eye));
                smFill(ctx, m, &s_sky[k]);
            }
        }
        if (m) {
            m->used = ++s_smUse;
            srv = m->srv;
        }
    }
    ID3D11DeviceContext_PSSetShaderResources(ctx, 53, 1, &srv);
}

/* r3d/scene.c: the level's meshes go */
void natmoLevelGone(void)
{
    s_smEnv = NULL;
}

static void smRelease(void)
{
    int i;
    for (i = 0; i < 3; i++) {
        RELEASE(s_sm[i].srv, ID3D11ShaderResourceView);
        RELEASE(s_sm[i].tex, ID3D11Texture2D);
        s_sm[i].t = NULL;
    }
    free(s_smTri);
    s_smTri = NULL;
    s_smTris = 0;
    s_smEnv = NULL;
}

/* ---- the noise (made once; tileable) ---- */

static unsigned hashU(unsigned x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static unsigned hash3(int x, int y, int z, unsigned seed)
{
    return hashU((unsigned)x * 0x8da6b343u ^ (unsigned)y * 0xd8163841u ^ (unsigned)z * 0xcb1ab31fu ^ seed);
}

static float fadeF(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

static float grad3(unsigned h, float x, float y, float z)
{
    switch (h % 12u) {
    case 0: return x + y;
    case 1: return -x + y;
    case 2: return x - y;
    case 3: return -x - y;
    case 4: return x + z;
    case 5: return -x + z;
    case 6: return x - z;
    case 7: return -x - z;
    case 8: return y + z;
    case 9: return -y + z;
    case 10: return y - z;
    default: return -y - z;
    }
}

/* gradient noise of period `per` cells over [0, 1) (-1 .. 1) */
static float perlin3(float px, float py, float pz, int per, unsigned seed)
{
    float x = px * per, y = py * per, z = pz * per, fx, fy, fz, u, v, w, r[8];
    int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z), k;
    fx = x - ix, fy = y - iy, fz = z - iz;
    for (k = 0; k < 8; k++) {
        int dx = k & 1, dy = k >> 1 & 1, dz = k >> 2 & 1;
        unsigned h = hash3(((ix + dx) % per + per) % per, ((iy + dy) % per + per) % per, ((iz + dz) % per + per) % per,
                           seed);
        r[k] = grad3(h, fx - dx, fy - dy, fz - dz);
    }
    u = fadeF(fx), v = fadeF(fy), w = fadeF(fz);
    {
        float a = r[0] + (r[1] - r[0]) * u, b = r[2] + (r[3] - r[2]) * u;
        float c = r[4] + (r[5] - r[4]) * u, d = r[6] + (r[7] - r[6]) * u;
        float e = a + (b - a) * v, f = c + (d - c) * v;
        return e + (f - e) * w;
    }
}

/* Worley noise of `cells` cells over [0, 1), inverted (1 at a feature point, 0 a cell away) */
static float worley3(float px, float py, float pz, int cells, unsigned seed)
{
    float x = px * cells, y = py * cells, z = pz * cells, best = 9.0f;
    int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z), dx, dy, dz;
    for (dz = -1; dz <= 1; dz++)
        for (dy = -1; dy <= 1; dy++)
            for (dx = -1; dx <= 1; dx++) {
                int cx = ix + dx, cy = iy + dy, cz = iz + dz;
                unsigned h = hash3((cx % cells + cells) % cells, (cy % cells + cells) % cells,
                                   (cz % cells + cells) % cells, seed);
                float fx = cx + (float)(h & 0x3ff) / 1024.0f - x, fy = cy + (float)(h >> 10 & 0x3ff) / 1024.0f - y;
                float fz = cz + (float)(h >> 20 & 0x3ff) / 1024.0f - z, d = fx * fx + fy * fy + fz * fz;
                if (d < best)
                    best = d;
            }
    best = 1.0f - sqrtf(best);
    return best < 0.0f ? 0.0f : best > 1.0f ? 1.0f : best;
}

static unsigned char u8(float v)
{
    v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    return (unsigned char)(v * 255.0f + 0.5f);
}

/* channel c of n texels: its values spread evenly over 0 .. 255 (a threshold then covers its share of the texels) */
static void equalize(unsigned char *o, size_t n, int c)
{
    size_t hist[256] = {0}, i, sum = 0;
    unsigned char map[256];
    int v;
    for (i = 0; i < n; i++)
        hist[o[i * 4 + c]]++;
    for (v = 0; v < 256; v++) {
        map[v] = (unsigned char)((double)(sum + hist[v] / 2) * 255.0 / (double)n + 0.5);
        sum += hist[v];
    }
    for (i = 0; i < n; i++)
        o[i * 4 + c] = map[o[i * 4 + c]];
}

/* the shape (64^3: r Perlin-Worley, g / b / a Worley fbm of 4 / 8 / 16 cells) and the detail (32^3: r / g / b Worley
 * fbm of 4 / 8 / 16 cells) */
static unsigned char *makeShape(int n, int detail)
{
    unsigned char *o = (unsigned char *)malloc((size_t)n * n * n * 4);
    int x, y, z;
    if (!o)
        return NULL;
    for (z = 0; z < n; z++)
        for (y = 0; y < n; y++)
            for (x = 0; x < n; x++) {
                float px = (x + 0.5f) / n, py = (y + 0.5f) / n, pz = (z + 0.5f) / n, w[5];
                unsigned char *d = o + (((size_t)z * n + y) * n + x) * 4;
                int k;
                for (k = 0; k < 5; k++)
                    w[k] = worley3(px, py, pz, 4 << k > n ? n : 4 << k, detail ? 0x51u + k : 0x17u + k);
                if (!detail) {
                    float f1 = w[0] * 0.625f + w[1] * 0.25f + w[2] * 0.125f;
                    float pr = (perlin3(px, py, pz, 4, 7u) + 0.5f * perlin3(px, py, pz, 8, 8u) +
                                0.25f * perlin3(px, py, pz, 16, 9u)) / 1.75f * 0.5f + 0.5f;
                    float pw = (pr - (f1 - 1.0f)) / (1.0f - (f1 - 1.0f));   /* remap(perlin, worley - 1, 1, 0, 1) */
                    d[0] = u8(pw);
                    d[1] = u8(f1);
                    d[2] = u8(w[1] * 0.625f + w[2] * 0.25f + w[3] * 0.125f);
                    d[3] = u8(w[2] * 0.625f + w[3] * 0.25f + w[4] * 0.125f);
                } else {
                    d[0] = u8(w[0] * 0.625f + w[1] * 0.25f + w[2] * 0.125f);
                    d[1] = u8(w[1] * 0.625f + w[2] * 0.25f + w[3] * 0.125f);
                    d[2] = u8(w[2] * 0.625f + w[3] * 0.25f + w[4] * 0.125f);
                    d[3] = 255;
                }
            }
    if (!detail)
        equalize(o, (size_t)n * n * n, 0);
    return o;
}

/* the weather map (128^2): r the local coverage, g the clouds' height (both fbm, stretched to 0 .. 1) */
static unsigned char *makeWeather(int n)
{
    unsigned char *o = (unsigned char *)malloc((size_t)n * n * 4);
    float *v = (float *)malloc((size_t)n * n * 2 * sizeof(float)), lo[2] = {9, 9}, hi[2] = {-9, -9};
    int x, y, c;
    if (!o || !v) {
        free(o);
        free(v);
        return NULL;
    }
    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++)
            for (c = 0; c < 2; c++) {
                float px = (x + 0.5f) / n, py = (y + 0.5f) / n, pz = c ? 0.37f : 0.71f;
                float f = perlin3(px, py, pz, 4, 31u + c) + 0.5f * perlin3(px, py, pz, 8, 41u + c) +
                          0.25f * perlin3(px, py, pz, 16, 51u + c);
                v[((size_t)y * n + x) * 2 + c] = f;
                if (f < lo[c])
                    lo[c] = f;
                if (f > hi[c])
                    hi[c] = f;
            }
    for (y = 0; y < n * n; y++) {
        for (c = 0; c < 2; c++)
            o[y * 4 + c] = u8((v[y * 2 + c] - lo[c]) / (hi[c] - lo[c] > 1e-6f ? hi[c] - lo[c] : 1.0f));
        o[y * 4 + 2] = 0;
        o[y * 4 + 3] = 255;
    }
    free(v);
    equalize(o, (size_t)n * n, 0);
    equalize(o, (size_t)n * n, 1);
    return o;
}

/* ---- the device objects ---- */

typedef struct ATMOCB {             /* cbuffer CbAtmo (b10), natmohlsl.h */
    float invVP[16], prevVP[16], shVP[16];
    float eye[4], sun[4], sunCol[4], amb[4], layer[4], cover[4], wind[4], low[4], view[4], fog[4], fogP[4], proj[4],
          fade[4];
    float casc[4][4], cascB[4][4], misc[4], stat[4];
    float shaft[4], shaftC[4], shaftP[4], half[4], blur[4], rad[4], covB[4], covC[4];
    float sunD[4], sunC[4], sunG[4];
    float airD[4], airC[4], airS[4], airF[4], airP[4];
} ATMOCB;

enum { PS_MARCH, PS_RESOLVE, PS_OVER, PS_DOMEZ, PS_SUN, PS_SHAFT, PS_BLUR, PS_SHMEAN, PS_SHCOMP, PS_RMASK, PS_RADIAL, PS_RADCOMP, PS_AIR, PS_N };

static int s_state;                 /* 0 not made, 1 made, -1 failed */
static int s_ms;                    /* the shaders were made for a multisampled depth */
static ID3D11Device *s_dev;
static ID3D11DeviceContext *s_ctx;
static ID3D11VertexShader *s_vs;
static ID3D11PixelShader *s_ps[PS_N];
static ID3D11Buffer *s_cb;
static ID3D11SamplerState *s_wrap, *s_clamp;
static ID3D11BlendState *s_bOver, *s_bNone, *s_bAdd, *s_bMin, *s_bOff;
static ID3D11DepthStencilState *s_dOver[9], *s_dOff;
static ID3D11RasterizerState *s_rs;
static ID3D11Texture3D *s_shapeT, *s_detailT;
static ID3D11Texture2D *s_weatherT;
static ID3D11ShaderResourceView *s_shapeSrv, *s_detailSrv, *s_weatherSrv;
/* the clouds' targets: [0] the march, [1] / [2] the resolved (history ping-pong) */
static ID3D11Texture2D *s_lowT[3];
static ID3D11ShaderResourceView *s_lowSrv[3];
static ID3D11RenderTargetView *s_lowRtv[3];
static int s_lowW, s_lowH, s_cur = 1;
/* the shafts' half resolution targets, the depth copy, the dome's depth (screen-space shafts) */
static ID3D11Texture2D *s_halfT[2], *s_dcT, *s_domeT;
static ID3D11ShaderResourceView *s_halfSrv[2], *s_dcSrv, *s_domeSrv;
static ID3D11RenderTargetView *s_halfRtv[2], *s_domeRtv, *s_meanRtv[2];
static ID3D11ShaderResourceView *s_meanSrv[2];
static ID3D11Texture2D *s_meanT[2];            /* (the shafts: the mean share in shadow, 1 x 1, for either view) */
static int s_halfW, s_halfH, s_dcW, s_dcH, s_dcS, s_domeW, s_domeH;

static ATMOCB s_c;
static float s_prevVP[16];
static int s_prevKey[4] = {-1, -1, -1, -1}, s_haveDome;
static int s_viewKey[4] = {-1, -1, -1, -1};
static int s_wantClouds, s_wantDome;
static int s_logged;

/* ---- the passes' own GPU times (test aid RCCARSRE_GPUTIME=1): means of 120 measured spans per kind ---- */

enum { TM_CLOUDS, TM_OVER, TM_SHAFTS, TM_SUN, TM_AIR, TM_N };
#define TM_RING 16
static const char *const s_tmName[TM_N] = {"clouds' march and resolve", "clouds over the dome (a draw)", "shafts", "sun", "air"};
static struct {
    ID3D11Query *dis[TM_RING], *ts[TM_RING][2];
    unsigned head, tail, n;
    double sum;
} s_tm[TM_N];
static int s_tmOn = -1;

static void tmRelease(void)
{
    int k, i;
    for (k = 0; k < TM_N; k++) {
        for (i = 0; i < TM_RING; i++) {
            RELEASE(s_tm[k].dis[i], ID3D11Query);
            RELEASE(s_tm[k].ts[i][0], ID3D11Query);
            RELEASE(s_tm[k].ts[i][1], ID3D11Query);
        }
        memset(&s_tm[k], 0, sizeof(s_tm[k]));
    }
    s_tmOn = -1;
}

/* the finished spans read (never waiting); 1: a new span was begun */
static int tmBegin(int k)
{
    unsigned i;
    if (s_tmOn < 0) {
        char v[8];
        D3D11_QUERY_DESC q = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        int a, b;
        s_tmOn = platGetEnv("RCCARSRE_GPUTIME", v, sizeof(v)) && atoi(v) > 0;
        for (a = 0; a < TM_N && s_tmOn; a++)
            for (b = 0; b < TM_RING; b++) {
                q.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
                s_tmOn = s_tmOn && SUCCEEDED(ID3D11Device_CreateQuery(s_dev, &q, &s_tm[a].dis[b]));
                q.Query = D3D11_QUERY_TIMESTAMP;
                s_tmOn = s_tmOn && SUCCEEDED(ID3D11Device_CreateQuery(s_dev, &q, &s_tm[a].ts[b][0])) &&
                         SUCCEEDED(ID3D11Device_CreateQuery(s_dev, &q, &s_tm[a].ts[b][1]));
            }
    }
    if (!s_tmOn)
        return 0;
    while (s_tm[k].tail != s_tm[k].head) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d;
        UINT64 t[2];
        i = s_tm[k].tail % TM_RING;
        if (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_tm[k].dis[i], &d, sizeof(d),
                                        D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
            ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_tm[k].ts[i][0], &t[0], 8, 0) != S_OK ||
            ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_tm[k].ts[i][1], &t[1], 8, 0) != S_OK)
            break;
        s_tm[k].tail++;
        if (d.Disjoint || !d.Frequency)
            continue;
        s_tm[k].sum += (double)(t[1] - t[0]) * 1000.0 / (double)d.Frequency;
        if (++s_tm[k].n == 120) {
            logMsg("atmo: GPU time: %s %.3f ms", s_tmName[k], s_tm[k].sum / 120.0);
            s_tm[k].n = 0;
            s_tm[k].sum = 0.0;
        }
    }
    if (s_tm[k].head - s_tm[k].tail >= TM_RING)
        return 0;
    i = s_tm[k].head % TM_RING;
    ID3D11DeviceContext_Begin(s_ctx, (ID3D11Asynchronous *)s_tm[k].dis[i]);
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_tm[k].ts[i][0]);
    return 1;
}

static void tmEnd(int k, int on)
{
    unsigned i = s_tm[k].head % TM_RING;
    if (!on)
        return;
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_tm[k].ts[i][1]);
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_tm[k].dis[i]);
    s_tm[k].head++;
}

static void natmoSunRelease(void);
void natmoRelease(void)
{
    int k;
    smRelease();
    RELEASE(s_vs, ID3D11VertexShader);
    for (k = 0; k < PS_N; k++)
        RELEASE(s_ps[k], ID3D11PixelShader);
    for (k = 0; k < SKY_SLOTS; k++) {
        RELEASE(s_sky[k].lineSrv, ID3D11ShaderResourceView);
        RELEASE(s_sky[k].lineT, ID3D11Texture2D);
    }
    tmRelease();
    RELEASE(s_cb, ID3D11Buffer);
    RELEASE(s_wrap, ID3D11SamplerState);
    RELEASE(s_clamp, ID3D11SamplerState);
    RELEASE(s_bOver, ID3D11BlendState);
    RELEASE(s_bNone, ID3D11BlendState);
    RELEASE(s_bAdd, ID3D11BlendState);
    RELEASE(s_bMin, ID3D11BlendState);
    RELEASE(s_bOff, ID3D11BlendState);
    for (k = 0; k < 9; k++)
        RELEASE(s_dOver[k], ID3D11DepthStencilState);
    RELEASE(s_dOff, ID3D11DepthStencilState);
    RELEASE(s_rs, ID3D11RasterizerState);
    RELEASE(s_shapeSrv, ID3D11ShaderResourceView);
    RELEASE(s_detailSrv, ID3D11ShaderResourceView);
    RELEASE(s_weatherSrv, ID3D11ShaderResourceView);
    RELEASE(s_shapeT, ID3D11Texture3D);
    RELEASE(s_detailT, ID3D11Texture3D);
    RELEASE(s_weatherT, ID3D11Texture2D);
    for (k = 0; k < 3; k++) {
        RELEASE(s_lowSrv[k], ID3D11ShaderResourceView);
        RELEASE(s_lowRtv[k], ID3D11RenderTargetView);
        RELEASE(s_lowT[k], ID3D11Texture2D);
    }
    natmoSunRelease();
    for (k = 0; k < 2; k++) {
        RELEASE(s_meanSrv[k], ID3D11ShaderResourceView);
        RELEASE(s_meanRtv[k], ID3D11RenderTargetView);
        RELEASE(s_meanT[k], ID3D11Texture2D);
    }
    for (k = 0; k < 2; k++) {
        RELEASE(s_halfSrv[k], ID3D11ShaderResourceView);
        RELEASE(s_halfRtv[k], ID3D11RenderTargetView);
        RELEASE(s_halfT[k], ID3D11Texture2D);
    }
    RELEASE(s_dcSrv, ID3D11ShaderResourceView);
    RELEASE(s_dcT, ID3D11Texture2D);
    RELEASE(s_domeSrv, ID3D11ShaderResourceView);
    RELEASE(s_domeRtv, ID3D11RenderTargetView);
    RELEASE(s_domeT, ID3D11Texture2D);
    s_lowW = s_lowH = s_halfW = s_halfH = s_dcW = s_dcH = s_dcS = s_domeW = s_domeH = 0;
    s_prevKey[0] = s_viewKey[0] = -1;
    s_dev = NULL;
    s_ctx = NULL;
    s_state = 0;
}

static int atmoInit(const NRATMOENV *e);

void natmoWarm(const NRATMOENV *e)
{
    atmoInit(e);
}

/* (test aid RCCARSRE_ATMOHLSL=<file>: the shaders' source from a file instead, to try a change without a build) */
static const char *hlslText(size_t *len)
{
    static char *file;
    static size_t n;
    static int tried;
    char path[MAX_PATH];
    if (!tried++ && platGetEnv("RCCARSRE_ATMOHLSL", path, sizeof(path)) && path[0]) {
        FILE *f = fopen(path, "rb");
        if (f && (file = (char *)malloc(1 << 18)) != NULL)
            n = fread(file, 1, 1 << 18, f);
        if (f)
            fclose(f);
        logMsg("atmo: the shaders from %s (%i bytes)", path, (int)n);
    }
    *len = file && n ? n : sizeof(s_atmoHlsl) - 1;
    return file && n ? file : s_atmoHlsl;
}

static ID3D11PixelShader *pixelShader(const char *entry, const char *defs)
{
    size_t nd = strlen(defs), ns;
    const char *text = hlslText(&ns);
    char *src = (char *)malloc(nd + ns + 1);
    ID3D10Blob *b;
    ID3D11PixelShader *ps = NULL;
    if (!src)
        return NULL;
    memcpy(src, defs, nd);
    memcpy(src + nd, text, ns);
    src[nd + ns] = 0;
    b = nrAtmoCompile(src, nd + ns, entry, "ps_4_1");
    free(src);
    if (!b)
        return NULL;
    if (FAILED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL,
                                              &ps)))
        ps = NULL;
    ID3D10Blob_Release(b);
    return ps;
}

static int tex3d(int n, const unsigned char *data, ID3D11Texture3D **t, ID3D11ShaderResourceView **srv)
{
    D3D11_TEXTURE3D_DESC td;
    D3D11_SUBRESOURCE_DATA init;
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = td.Depth = (UINT)n;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    init.pSysMem = data;
    init.SysMemPitch = (UINT)n * 4;
    init.SysMemSlicePitch = (UINT)(n * n * 4);
    return SUCCEEDED(ID3D11Device_CreateTexture3D(s_dev, &td, &init, t)) &&
           SUCCEEDED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)*t, NULL, srv));
}

static int atmoInit(const NRATMOENV *e)
{
    static const char *const entry[PS_N] = {"psmarch", "psresolve", "psover", "psdomez", "pssun", "psshaft",
                                            "psblur", "psshmean", "psshcomp", "psrmask", "psradial", "psradcomp", "psair"};
    D3D11_BLEND_DESC bd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_SAMPLER_DESC sd;
    D3D11_BUFFER_DESC cb;
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA init;
    ID3D10Blob *b;
    unsigned char *shape, *detail, *weather;
    char defs[64];
    int64_t t0 = platCounter();
    int k, ok;
    if (s_state && (s_dev != e->dev || s_ms != (e->samples > 1)))
        natmoRelease();             /* (a new device, or the anti-aliasing changed) */
    if (s_state)
        return s_state > 0;
    s_state = -1;
    s_dev = e->dev;
    s_ctx = e->ctx;
    s_ms = e->samples > 1;
    if (!s_dev || !s_ctx)
        return 0;
    if (ID3D11Device_GetFeatureLevel(s_dev) < D3D_FEATURE_LEVEL_10_1) {
        logErr("atmo: the device is below feature level 10.1: no DepthClouds / Volumetrics");
        return 0;
    }
    b = nrAtmoCompile(s_atmoHlsl, sizeof(s_atmoHlsl) - 1, "vsfull", "vs_4_0");
    ok = b && SUCCEEDED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(b),
                                                        ID3D10Blob_GetBufferSize(b), NULL, &s_vs));
    if (b)
        ID3D10Blob_Release(b);
    if (!ok)
        return 0;
    _snprintf(defs, sizeof(defs), "%s#define SHAFTS 1\n", s_ms ? "#define DEPTH_MS 1\n" : "");
    defs[sizeof(defs) - 1] = 0;
    for (k = 0; k < PS_N; k++) {
        int need = k == PS_SUN ? g_modern.sky : k == PS_AIR ? g_modern.atmosphere :
                   k == PS_DOMEZ ? g_modern.volumetrics || g_modern.atmosphere : k <= PS_DOMEZ ? g_modern.depthClouds || g_modern.volumetrics : g_modern.volumetrics;
        if (need && !(s_ps[k] = pixelShader(entry[k], defs)))
            return 0;
    }
    memset(&bd, 0, sizeof(bd));         /* the clouds over the dome: premultiplied, rgb only (alpha: SSAO's) */
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN |
                                               D3D11_COLOR_WRITE_ENABLE_BLUE;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_bOver)))
        return 0;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;         /* the shafts: added */
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_bAdd)))
        return 0;
    bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_MIN;  /* the dome's depth */
    bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].SrcBlendAlpha = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_bMin)))
        return 0;
    memset(&bd, 0, sizeof(bd));
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_bNone)))
        return 0;
    bd.RenderTarget[0].RenderTargetWriteMask = 0;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_bOff)))
        return 0;
    memset(&dd, 0, sizeof(dd));
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    memset(&cb, 0, sizeof(cb));
    cb.ByteWidth = sizeof(ATMOCB);
    cb.Usage = D3D11_USAGE_DEFAULT;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_dOff)) ||
        FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_rs)) ||
        FAILED(ID3D11Device_CreateSamplerState(s_dev, &sd, &s_wrap)) || FAILED(ID3D11Device_CreateBuffer(s_dev, &cb,
                                                                                                         NULL, &s_cb)))
        return 0;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(ID3D11Device_CreateSamplerState(s_dev, &sd, &s_clamp)))
        return 0;
    if (g_modern.depthClouds) {     /* the noise */
        shape = makeShape(64, 0);
        detail = makeShape(32, 1);
        weather = makeWeather(128);
        ok = shape && detail && weather && tex3d(64, shape, &s_shapeT, &s_shapeSrv) &&
             tex3d(32, detail, &s_detailT, &s_detailSrv);
        if (ok) {
            memset(&td, 0, sizeof(td));
            td.Width = td.Height = 128;
            td.MipLevels = td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_IMMUTABLE;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            init.pSysMem = weather;
            init.SysMemPitch = 128 * 4;
            init.SysMemSlicePitch = 0;
            ok = SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, &init, &s_weatherT)) &&
                 SUCCEEDED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_weatherT, NULL,
                                                                 &s_weatherSrv));
        }
        free(shape);
        free(detail);
        free(weather);
        if (!ok)
            return 0;
    }
    s_state = 1;
    logMsg("atmo: ready (DepthClouds=%i Volumetrics=%i Atmosphere=%i, %s depth, %.0f ms with the noise)", g_modern.depthClouds,
           g_modern.volumetrics, g_modern.atmosphere, s_ms ? "multisampled" : "single-sampled",
           (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq());
    return 1;
}

/* the depth state of the clouds over the dome: the dome's own test, no depth write, stencil bit 0x80 once */
static ID3D11DepthStencilState *overDepth(unsigned func)
{
    D3D11_DEPTH_STENCIL_DESC dd;
    func = func >= 1 && func <= 8 ? func : 4;
    if (s_dOver[func])
        return s_dOver[func];
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = (D3D11_COMPARISON_FUNC)func;
    dd.StencilEnable = TRUE;
    dd.StencilReadMask = dd.StencilWriteMask = 0x80;
    dd.FrontFace.StencilFailOp = dd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
    dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
    dd.FrontFace.StencilFunc = D3D11_COMPARISON_NOT_EQUAL;
    dd.BackFace = dd.FrontFace;
    if (FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_dOver[func])))
        s_dOver[func] = NULL;
    return s_dOver[func];
}

static int target2d(int w, int h, DXGI_FORMAT f, ID3D11Texture2D **t, ID3D11ShaderResourceView **srv,
                    ID3D11RenderTargetView **rtv)
{
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)w;
    td.Height = (UINT)h;
    td.MipLevels = td.ArraySize = 1;
    td.Format = f;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    return SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, t)) &&
           SUCCEEDED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)*t, NULL, srv)) &&
           SUCCEEDED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)*t, NULL, rtv));
}

static int lowTargets(int w, int h)
{
    int k;
    if (s_lowW == w && s_lowH == h && s_lowT[0])
        return 1;
    for (k = 0; k < 3; k++) {
        RELEASE(s_lowSrv[k], ID3D11ShaderResourceView);
        RELEASE(s_lowRtv[k], ID3D11RenderTargetView);
        RELEASE(s_lowT[k], ID3D11Texture2D);
    }
    s_lowW = s_lowH = 0;
    for (k = 0; k < 3; k++)
        if (!target2d(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, &s_lowT[k], &s_lowSrv[k], &s_lowRtv[k]))
            return 0;
    s_lowW = w;
    s_lowH = h;
    s_prevKey[0] = -1;
    return 1;
}

static int halfTargets(int w, int h)
{
    int k;
    if (s_halfW == w && s_halfH == h && s_halfT[0])
        return 1;
    for (k = 0; k < 2; k++) {
        RELEASE(s_halfSrv[k], ID3D11ShaderResourceView);
        RELEASE(s_halfRtv[k], ID3D11RenderTargetView);
        RELEASE(s_halfT[k], ID3D11Texture2D);
    }
    s_halfW = s_halfH = 0;
    for (k = 0; k < 2; k++)
        if (!target2d(w, h, DXGI_FORMAT_R16G16_FLOAT, &s_halfT[k], &s_halfSrv[k], &s_halfRtv[k]))
            return 0;
    for (k = 0; k < 2; k++)
        if (!s_meanT[k]) {
            float zero[4] = {0, 0, 0, 0};
            if (!target2d(1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, &s_meanT[k], &s_meanSrv[k], &s_meanRtv[k]))
                return 0;
            ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_meanRtv[k], zero);
        }
    s_halfW = w;
    s_halfH = h;
    return 1;
}

static int domeTarget(int w, int h)
{
    if (s_domeW == w && s_domeH == h && s_domeT)
        return 1;
    RELEASE(s_domeSrv, ID3D11ShaderResourceView);
    RELEASE(s_domeRtv, ID3D11RenderTargetView);
    RELEASE(s_domeT, ID3D11Texture2D);
    s_domeW = s_domeH = 0;
    if (!target2d(w, h, DXGI_FORMAT_R32_FLOAT, &s_domeT, &s_domeSrv, &s_domeRtv))
        return 0;
    s_domeW = w;
    s_domeH = h;
    return 1;
}

/* the frame's depth copied (the same size / samples, typeless), read as R24_UNORM */
static int depthCopy(const NRATMOENV *e)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    if (!e->depth)
        return 0;
    if (!s_dcT || s_dcW != e->width || s_dcH != e->height || s_dcS != e->samples) {
        RELEASE(s_dcSrv, ID3D11ShaderResourceView);
        RELEASE(s_dcT, ID3D11Texture2D);
        s_dcW = s_dcH = s_dcS = 0;
        ID3D11Texture2D_GetDesc(e->depth, &td);
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.CPUAccessFlags = 0;
        td.MiscFlags = 0;
        memset(&sv, 0, sizeof(sv));
        sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        if (td.SampleDesc.Count > 1) {
            sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
        } else {
            sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            sv.Texture2D.MipLevels = 1;
        }
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_dcT)) ||
            FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_dcT, &sv, &s_dcSrv)))
            return 0;
        s_dcW = e->width;
        s_dcH = e->height;
        s_dcS = e->samples;
    }
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_dcT, (ID3D11Resource *)e->depth);
    return 1;
}

/* ---- the view ---- */

static void mul44(const float *a, const float *b, float *o)
{
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            o[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
}

static int inv44(const float *m, float *out)
{
    double inv[16], det;
    int i;
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
             m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
             m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
             m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
              m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
             m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
             m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
             m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
              m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
             m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
             m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
              m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
              m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
             m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
              m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (fabs(det) < 1e-30)
        return 0;
    for (i = 0; i < 16; i++)
        out[i] = (float)(inv[i] / det);
    return 1;
}

static void normalize3(float *v)
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-8f)
        v[0] /= l, v[1] /= l, v[2] /= l;
}

/* the camera's matrices into the constants: inverse view-projection, the eye, the projection's depth terms */
static int viewSetup(float *vp)
{
    float view[16], proj[16];
    int j;
    nrGetCamera(view, proj);
    if (proj[11] == 0.0f)
        return 0;
    mul44(view, proj, vp);
    if (!inv44(vp, s_c.invVP))
        return 0;
    for (j = 0; j < 3; j++)         /* the eye: -T R^T */
        s_c.eye[j] = -(view[12] * view[j * 4] + view[13] * view[j * 4 + 1] + view[14] * view[j * 4 + 2]);
    s_c.proj[0] = proj[10];
    s_c.proj[1] = proj[14];
    return 1;
}

/* the light's direction: from the eye towards the SUN_AF mark (the disc of sunflare.c / the moon of night.c), else the
 * realtime shadow's, the level's marker or the texture depth's direction; its elevation's sine at least minY */
static void sunDir(float *d, float minY)
{
    float m[3], size;
    int k;
    if (nsunDir(d)) {               /* (nsun.c: the track's one sun) */
        ;
    } else if (sunMark(m, &size)) {
        for (k = 0; k < 3; k++)
            d[k] = m[k] - s_c.eye[k];
    } else if (!rtShadowLightDir(d) && !rtShadowMarkerDir(d)) {
        memcpy(d, g_d8.tdSun, sizeof(float) * 3);
    }
    normalize3(d);
    if (d[1] < minY) {
        float h = sqrtf(d[0] * d[0] + d[2] * d[2]), c = sqrtf(1.0f - minY * minY);
        d[1] = minY;
        if (h > 1e-6f)
            d[0] *= c / h, d[2] *= c / h;
        else
            d[0] = c, d[2] = 0.0f;
    }
}

/* the weather's clouds: coverage, the weather map's share of it, the extinction for the light, the sun's and the
 * ambient's factors, the base / top, the detail's erosion, how much of the dome's fog they take */
typedef struct CLOUDWX {
    float cover, vary, ext, sun, amb, base, top, erosion, fogPow;
} CLOUDWX;

static void cloudWeather(CLOUDWX *c)
{
    static const CLOUDWX clear = {0.41f, 0.80f, 0.0085f, 1.0f, 1.0f, 1100.0f, 3100.0f, 0.46f, 0.5f};
    static const CLOUDWX storm = {0.90f, 0.40f, 0.0130f, 0.75f, 1.05f, 800.0f, 3400.0f, 0.36f, 0.22f};
    static const CLOUDWX rain = {0.80f, 0.40f, 0.0120f, 0.60f, 0.80f, 900.0f, 3000.0f, 0.38f, 0.35f};
    static const CLOUDWX snow = {0.82f, 0.35f, 0.0100f, 0.72f, 0.95f, 900.0f, 2800.0f, 0.40f, 0.5f};
    static const CLOUDWX fog = {0.62f, 0.50f, 0.0095f, 0.70f, 0.95f, 1000.0f, 2900.0f, 0.40f, 1.0f};
    const WEATHERDEF *w = weatherDef();
    *c = !w ? clear : w->rain && w->lightning ? storm : w->rain ? rain : w->snow ? snow :
         w->overcast || (w->fog && !w->moon) ? fog : clear;
}

/* the skyline's texture (one row, R16) of a sky, made at its first use on this device */
static ID3D11ShaderResourceView *skyLineSrv(SKYSTAT *s)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA init;
    if (s->lineSrv || !s->line)
        return s->lineSrv;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)s->lineW;
    td.Height = td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_R16_UNORM;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    init.pSysMem = s->line;
    init.SysMemPitch = (UINT)s->lineW * 2;
    init.SysMemSlicePitch = 0;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, &init, &s->lineT)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s->lineT, NULL, &s->lineSrv)))
        s->lineSrv = NULL;
    return s->lineSrv;
}

/* (test aid RCCARSRE_ATMODBG=<1 .. 5>: the clouds' opacity, sun, ambient, fog share or the skyline's mask shown) */
static int atmoDbg(void)
{
    static int v = -1;
    if (v < 0) {
        char e[16];
        v = platGetEnv("RCCARSRE_ATMODBG", e, sizeof(e)) ? atoi(e) : 0;
    }
    return v;
}

/* the low resolution clouds of this view (at the dome's first draw) */
static void cloudsMake(const NRATMOENV *e, const NRPASS *p, int slot, int key0, int key1)
{
    static const float noVp[16] = {0};
    ID3D11ShaderResourceView *none[5] = {NULL, NULL, NULL, NULL, NULL}, *srv[5];
    ID3D11SamplerState *smp[2];
    D3D11_VIEWPORT vp;
    CLOUDWX wx;
    float vpm[16], sun[3], zen[3] = {0.35f, 0.55f, 0.9f}, mid[3] = {0.7f, 0.8f, 0.92f}, mx, tint[3], tclock;
    int tm;
    float bf[4] = {0, 0, 0, 0};
    int k, hist, w, h, div = e->vp[3] >= 1000 ? 3 : 2, prev;
    {   /* (test aid RCCARSRE_CLOUDDIV=<2 .. 8>: the clouds' resolution divisor) */
        static int env = -1;
        if (env < 0) {
            char v[16];
            env = platGetEnv("RCCARSRE_CLOUDDIV", v, sizeof(v)) ? atoi(v) : 0;
        }
        if (env >= 2 && env <= 8)
            div = env;
    }
    w = (e->vp[2] + div - 1) / div;
    h = (e->vp[3] + div - 1) / div;
    if (w < 8 || h < 8 || !lowTargets(w, h) || !viewSetup(vpm))
        return;
    if (slot >= 0) {
        memcpy(zen, s_sky[slot].zenith, sizeof(zen));
        memcpy(mid, s_sky[slot].mid, sizeof(mid));
    }
    cloudWeather(&wx);
    sunDir(sun, 0.42f);             /* (the painted suns stand low: lit from 25 degrees up at least, else every cloud
                                     * shades the next and the whole layer is dark) */
    mx = mid[0] > mid[1] ? (mid[0] > mid[2] ? mid[0] : mid[2]) : (mid[1] > mid[2] ? mid[1] : mid[2]);
    for (k = 0; k < 3; k++)
        tint[k] = mx > 0.05f ? mid[k] / mx : 1.0f;
    {   /* the sunlight: a warm white, on a sky without blue (the evening's, the desert's) in the sky's own colour;
         * the ambient: the sky texture's own colours, a quarter grey */
        static const float warm[3] = {1.0f, 0.965f, 0.90f};
        float dusk = tint[0] - tint[2], g = (zen[0] + zen[1] + zen[2] + mid[0] + mid[1] + mid[2]) / 6.0f;
        float bright = mx < 0.75f ? 0.25f + mx : 1.0f;      /* (a darkened sky has no white clouds) */
        dusk = dusk < 0.0f ? 0.0f : dusk > 1.0f ? 1.0f : dusk;
        for (k = 0; k < 3; k++) {
            float c = warm[k] + (0.35f + 0.65f * tint[k] - warm[k]) * dusk * 1.5f;
            s_c.sunCol[k] = (c < 0.0f ? 0.0f : c) * 0.54f * wx.sun * bright;
            s_c.amb[k] = (0.75f * (0.5f * zen[k] + 0.5f * mid[k]) + 0.25f * g) * 0.94f * wx.amb;
        }
    }
    s_c.sunCol[3] = 0.0f;
    if (!weatherDef()) {            /* a track in dust (its own fog warm or green and not thin): softer light; where the sky's
                                     * picture is blue (country_1) it is hardly seen through the dust, so the clouds take the
                                     * dust's colour. A warm picture (country_2 .. 4) has the right colours already */
        float d, dust, lum, fc[3], fl, cool;
        unsigned fog = drvTrackFog(&d);
        fc[0] = (float)(fog >> 16 & 0xff) / 255.0f, fc[1] = (float)(fog >> 8 & 0xff) / 255.0f, fc[2] = (float)(fog & 0xff) / 255.0f;
        mx = fc[0] > fc[1] ? fc[0] : fc[1];
        dust = (d - 0.004f) / 0.010f * ((mx - fc[2]) / (mx + 0.01f) - 0.02f) / 0.12f;
        dust = (d - 0.004f) <= 0.0f || dust < 0.0f ? 0.0f : dust > 1.0f ? 1.0f : dust;
        fl = 0.3f * fc[0] + 0.55f * fc[1] + 0.15f * fc[2] + 0.01f;
        lum = 0.3f * s_c.amb[0] + 0.55f * s_c.amb[1] + 0.15f * s_c.amb[2];
        cool = (s_c.amb[2] - s_c.amb[0]) / (s_c.amb[2] + 0.01f) / 0.2f;
        cool = dust * (cool < 0.0f ? 0.0f : cool > 1.0f ? 1.0f : cool);
        for (k = 0; k < 3; k++) {
            s_c.amb[k] += (fc[k] / fl * lum * 1.08f - s_c.amb[k]) * 0.6f * cool;
            s_c.sunCol[k] += (s_c.sunCol[k] * (0.4f + 0.6f * fc[k] / fl) - s_c.sunCol[k]) * cool;
        }
        s_c.sunCol[3] = dust;
        wx.fogPow += 0.12f * dust;
    }
    if (weatherNight()) {           /* (the moon: a faint cold light; the night's dark sky) */
        static const float moon[3] = {0.55f, 0.64f, 0.85f};
        for (k = 0; k < 3; k++)
            s_c.sunCol[k] = moon[k] * 0.34f, s_c.amb[k] *= 0.17f;
    }
    memcpy(s_c.sun, sun, sizeof(sun));
    s_c.sun[3] = 1.0f;
    tclock = (float)nrFrameNo() / 60.0f;    /* (by frames: the fixed-step test runs see the same sky) */
    s_c.eye[3] = tclock;
    s_c.layer[0] = wx.base, s_c.layer[1] = wx.top, s_c.layer[2] = 600000.0f, s_c.layer[3] = 60000.0f;
    s_c.cover[0] = wx.cover, s_c.cover[1] = 0.02f, s_c.cover[2] = wx.erosion, s_c.cover[3] = 70.0f;
    s_c.covB[0] = wx.vary, s_c.covB[1] = 0.45f, s_c.covB[2] = 5.0f, s_c.covB[3] = wx.ext;
    s_c.covC[0] = slot >= 0 && p->st[0].cop != NRTOP_DISABLE && s_sky[slot].t == nrD8Of(p->tex[0]) &&
                  skyLineSrv(&s_sky[slot]) ? (float)s_sky[slot].h : 0.0f;
    s_c.covC[1] = s_c.eye[1] / 160.0f;
    s_c.rad[3] = (float)atmoDbg();
    s_c.wind[0] = tclock * 9.0f, s_c.wind[1] = 0.0f, s_c.wind[2] = tclock * 3.5f, s_c.wind[3] = tclock * 4.0f;
    s_c.low[0] = (float)w, s_c.low[1] = (float)h, s_c.low[2] = 1.0f / w, s_c.low[3] = 1.0f / h;
    s_c.view[0] = (float)e->vp[0], s_c.view[1] = (float)e->vp[1], s_c.view[2] = (float)e->vp[2];
    s_c.view[3] = (float)e->vp[3];
    s_c.fog[0] = (float)(p->fogColor >> 16 & 0xff) / 255.0f;
    s_c.fog[1] = (float)(p->fogColor >> 8 & 0xff) / 255.0f;
    s_c.fog[2] = (float)(p->fogColor & 0xff) / 255.0f;
    s_c.fog[3] = p->fogDensity;
    s_c.fogP[0] = p->fogStart, s_c.fogP[1] = p->fogEnd;
    s_c.fogP[2] = p->fogOn && p->fogMode >= 1 && p->fogMode <= 3 ? (float)p->fogMode : 0.0f;
    s_c.fogP[3] = wx.fogPow;
    s_c.fade[0] = 0.02f, s_c.fade[1] = 0.12f, s_c.fade[2] = 18000.0f, s_c.fade[3] = 45000.0f;
    /* the history: the same view in the previous frame (a split screen's views take none) */
    hist = s_prevKey[0] == key0 - 1 && s_prevKey[1] == key1 && s_prevKey[2] == w && s_prevKey[3] == h;
    memcpy(s_c.prevVP, hist ? s_prevVP : noVp, sizeof(s_prevVP));
    s_c.proj[2] = hist ? (float)(key0 & 63) : 0.0f;
    s_c.proj[3] = hist ? 0.88f : 0.0f;
    if (!s_logged) {
        s_logged = 1;
        logMsg("atmo: clouds %ix%i (1/%i), sun %.2f %.2f %.2f, colour %.2f %.2f %.2f, ambient %.2f %.2f %.2f, cover "
               "%.2f, fog %s density %.5f colour %08x", w, h, div, sun[0], sun[1], sun[2], s_c.sunCol[0],
               s_c.sunCol[1], s_c.sunCol[2], s_c.amb[0], s_c.amb[1], s_c.amb[2], wx.cover,
               p->fogOn ? "on" : "off", p->fogDensity, p->fogColor);
    }
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_c, 0, 0);
    tm = tmBegin(TM_CLOUDS);
    prev = s_cur;
    s_cur = s_cur == 1 ? 2 : 1;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 24, 5, none);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_vs, NULL, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_rs);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_dOff, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_bNone, bf, 0xffffffffu);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 10, 1, &s_cb);
    smp[0] = s_wrap, smp[1] = s_clamp;
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 12, 2, smp);
    vp.TopLeftX = vp.TopLeftY = 0.0f;
    vp.Width = (float)w;
    vp.Height = (float)h;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_lowRtv[0], NULL);
    srv[0] = s_shapeSrv, srv[1] = s_detailSrv, srv[2] = s_weatherSrv, srv[3] = NULL, srv[4] = NULL;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 24, 5, srv);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_ps[PS_MARCH], NULL, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_lowRtv[s_cur], NULL);
    srv[3] = s_lowSrv[0], srv[4] = s_lowSrv[prev];
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 24, 5, srv);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_ps[PS_RESOLVE], NULL, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 24, 5, none);
    tmEnd(TM_CLOUDS, tm);
    memcpy(s_prevVP, vpm, sizeof(s_prevVP));
    s_prevKey[0] = key0, s_prevKey[1] = key1, s_prevKey[2] = w, s_prevKey[3] = h;
}

/* the frame's target and viewport again */
static void restoreTarget(const NRATMOENV *e)
{
    D3D11_VIEWPORT vp;
    ID3D11RenderTargetView *rtv = e->rtv;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &rtv, e->dsv);
    vp.TopLeftX = (float)e->vp[0];
    vp.TopLeftY = (float)e->vp[1];
    vp.Width = (float)e->vp[2];
    vp.Height = (float)e->vp[3];
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
}

static int shaftsByShadow(const NRATMOENV *e)
{
    return g_modern.shadows == SHADOWS_REALTIME && e->shadowArrayCmp && e->shadow[0] && nrShadowReady();
}

static NRPASS s_skyPass;
static int s_skyOn, s_overSlot, s_airSlot = -1;

/* ---- (Sky) the sun ---- */

static int s_wantSun, s_sunFrame = -10;
static ID3D11DepthStencilState *s_dSun[9];

static void natmoSunRelease(void)
{
    int k;
    for (k = 0; k < 9; k++)
        RELEASE(s_dSun[k], ID3D11DepthStencilState);
    s_sunFrame = -10;
}

/* sunflare.c: the sun is on the dome (this frame's or the last one's): its own disc is not drawn */
int natmoSunDrawn(void)
{
    return g_modern.sky && nrFrameNo() - s_sunFrame <= 1;
}

static ID3D11DepthStencilState *sunDepth(unsigned func)
{
    D3D11_DEPTH_STENCIL_DESC dd;
    func = func >= 1 && func <= 8 ? func : 4;
    if (s_dSun[func])
        return s_dSun[func];
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = TRUE;
    dd.DepthFunc = (D3D11_COMPARISON_FUNC)func;
    if (FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_dSun[func])))
        s_dSun[func] = NULL;
    return s_dSun[func];
}

/* the sun's constants: where the SUN_AF mark stands (sunflare.c), as large as the original's disc (its solid part is
 * about 0.78 of the quad of half width viewport x SizeSun / 2), its colour (the slider's ColorRSun .. x sun_disc.csi's
 * edge, 255 255 181), warmer the lower it
 * stands and under a sky without blue. 0: no sun (no mark, VIDEO_Sun=0, night, rain / storm / fog) */
static int sunSet(const NRPASS *p, int slot)
{
    static const float low[3] = {1.0f, 0.90f, 1.0f};
    float vpm[16], view[16], proj[16], m[3], size, c[3], warm, dusk = 0.0f, mid[3] = {0.7f, 0.8f, 0.92f};
    int k;
    (void)p;
    if (weatherOvercast() || weatherNight() || !sunMark(m, &size) || size <= 0.0f || !viewSetup(vpm))
        return 0;
    nrGetCamera(view, proj);
    sunDir(s_c.sunD, -1.0f);
    s_c.sunD[3] = size * 0.76f / (proj[0] > 0.01f ? proj[0] : 1.0f);
    if (slot >= 0) {
        float mx;
        memcpy(mid, s_sky[slot].mid, sizeof(mid));
        mx = mid[0] > mid[1] ? mid[0] : mid[1];
        mx = mid[2] > mx ? mid[2] : mx;
        dusk = mx > 0.05f ? (mid[0] - mid[2]) / mx : 0.0f;
        dusk = dusk < 0.0f ? 0.0f : dusk > 1.0f ? 1.0f : dusk;
    }
    warm = 1.0f - s_c.sunD[1] / 0.6f;       /* (whole at the horizon, none from 37 degrees up) */
    warm = warm < 0.0f ? 0.0f : warm > 1.0f ? 1.0f : warm;
    warm = warm > dusk ? warm : dusk;
    sunDiscColor(c);
    c[2] *= 0.71f;
    for (k = 0; k < 3; k++) {
        s_c.sunC[k] = c[k] * (1.0f + (low[k] - 1.0f) * warm);
        s_c.sunG[k] = s_c.sunC[k] * (0.7f + 0.3f * (1.0f - warm) + (k == 0 ? 0.3f * warm : 0.0f));
    }
    s_c.sunC[3] = g_modern.bloom ? 0.20f : 0.32f;       /* (weak: the lens flare's shine lies over it, Bloom spreads the disc) */
    s_c.sunG[3] = slot >= 0 && skyLineSrv(&s_sky[slot]) ? (float)s_sky[slot].h : 0.0f;
    {
        NRATMOENV e;
        nrAtmoEnv(&e);
        s_c.view[0] = (float)e.vp[0], s_c.view[1] = (float)e.vp[1], s_c.view[2] = (float)e.vp[2];
        s_c.view[3] = (float)e.vp[3];
    }
    return 1;
}

int natmoSkyBefore(const NRPASS *p)
{
    NRATMOENV e;
    float view[16], proj[16];
    int slot, key0, key1;
    s_skyOn = 0;
    if (!(g_modern.depthClouds || g_modern.volumetrics || g_modern.sky || g_modern.atmosphere) || s_state < 0 || g_d8.shPass || g_d8.offTarget)
        return 0;
    if ((slot = skySlot(p)) < -1)
        return 0;
    nrGetCamera(view, proj);
    if (proj[11] == 0.0f)
        return 0;
    nrAtmoEnv(&e);
    if (e.offTarget || !atmoInit(&e))
        return 0;
    s_wantClouds = g_modern.depthClouds && s_ps[PS_OVER] && s_shapeSrv;
    s_wantDome = (g_modern.volumetrics || g_modern.atmosphere) && s_ps[PS_DOMEZ] &&
                 domeTarget(e.width, e.height);
    s_wantSun = g_modern.sky && !p->blendOn && s_ps[PS_SUN] && sunSet(p, slot);
    if (!s_wantClouds && !s_wantDome && !s_wantSun)
        return 0;
    key0 = nrFrameNo();
    key1 = e.vp[0] | e.vp[1] << 14 | (e.vp[2] & 0xf) << 28;
    if (s_viewKey[0] != key0 || s_viewKey[1] != key1) {     /* (the view's first sky draw) */
        s_viewKey[0] = key0;
        s_viewKey[1] = key1;
        if (s_wantClouds)
            cloudsMake(&e, p, slot, key0, key1);
        if (s_wantDome) {
            float one[4] = {1, 1, 1, 1};
            ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_domeRtv, one);
            s_haveDome = key0;
        }
        if (s_wantSun)
            ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_c, 0, 0);
        restoreTarget(&e);
        nrAtmoDone();
    }
    if (slot >= 0)
        s_airSlot = slot;           /* (Atmosphere: the sky this view shows) */
    s_skyPass = *p;
    s_overSlot = slot;
    s_skyOn = 1;
    return 1;
}

void natmoSkyAfter(unsigned nIndices, unsigned firstIndex)
{
    NRATMOENV e;
    ID3D11SamplerState *smp[2];
    float bf[4] = {0, 0, 0, 0};
    if (!s_skyOn)
        return;
    s_skyOn = 0;
    nrAtmoEnv(&e);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 10, 1, &s_cb);
    smp[0] = s_wrap, smp[1] = s_clamp;
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 12, 2, smp);
    if (s_wantSun) {                /* (before the clouds: they pass in front of it) */
        ID3D11DepthStencilState *d = sunDepth(s_skyPass.zFunc);
        if (d) {
            ID3D11ShaderResourceView *line = s_overSlot >= 0 ? s_sky[s_overSlot].lineSrv : NULL, *no = NULL;
            int tm = tmBegin(TM_SUN);
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 28, 1, &line);
            ID3D11DeviceContext_PSSetShader(s_ctx, s_ps[PS_SUN], NULL, 0);
            ID3D11DeviceContext_OMSetBlendState(s_ctx, s_bOver, bf, 0xffffffffu);
            ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, d, 0);
            ID3D11DeviceContext_DrawIndexed(s_ctx, nIndices, firstIndex, 0);
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 28, 1, &no);
            tmEnd(TM_SUN, tm);
            s_sunFrame = nrFrameNo();
        }
    }
    if (s_wantClouds && s_lowSrv[s_cur]) {
        ID3D11DepthStencilState *d = overDepth(s_skyPass.zFunc);
        if (d) {
            ID3D11ShaderResourceView *in[2] = {NULL, NULL};
            int tm = tmBegin(TM_OVER);
            in[0] = s_lowSrv[s_cur];
            in[1] = s_overSlot >= 0 ? s_sky[s_overSlot].lineSrv : NULL;
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 27, 2, in);
            ID3D11DeviceContext_PSSetShader(s_ctx, s_ps[PS_OVER], NULL, 0);
            ID3D11DeviceContext_OMSetBlendState(s_ctx, s_bOver, bf, 0xffffffffu);
            ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, d, 0x80);
            ID3D11DeviceContext_DrawIndexed(s_ctx, nIndices, firstIndex, 0);
            in[0] = in[1] = NULL;
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 27, 2, in);
            tmEnd(TM_OVER, tm);
        }
    }
    if (s_wantDome && s_domeRtv) {  /* (the dome's depth, the screen-space shafts' sky) */
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_domeRtv, NULL);
        ID3D11DeviceContext_PSSetShader(s_ctx, s_ps[PS_DOMEZ], NULL, 0);
        ID3D11DeviceContext_OMSetBlendState(s_ctx, s_bMin, bf, 0xffffffffu);
        ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_dOff, 0);
        ID3D11DeviceContext_DrawIndexed(s_ctx, nIndices, firstIndex, 0);
        restoreTarget(&e);
    }
}

/* ---- the shafts ---- */

static void fullPass(ID3D11PixelShader *ps, ID3D11RenderTargetView *rtv, int w, int h, int x, int y)
{
    D3D11_VIEWPORT vp;
    vp.TopLeftX = (float)x;
    vp.TopLeftY = (float)y;
    vp.Width = (float)w;
    vp.Height = (float)h;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_PSSetShader(s_ctx, ps, NULL, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
}

static void bindIn(ID3D11ShaderResourceView *cur, ID3D11ShaderResourceView *hist, ID3D11ShaderResourceView *depth)
{
    ID3D11ShaderResourceView *srv[3];
    /* (the last pass's target first: a texture still bound as a target is silently not bound as an input) */
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, NULL);
    srv[0] = NULL, srv[1] = NULL, srv[2] = NULL;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 27, 3, srv);
    srv[0] = cur, srv[1] = hist, srv[2] = depth;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 27, 3, srv);
}

/* (Atmosphere) the air over the distant land (natmohlsl.h psair). Its colour: the track's own sky just over the horizon,
 * carried on from the two bands measured in the picture (the lowest rows show painted land) */
static void airPass(const NRATMOENV *e)
{
    static const float moon[3] = {0.55f, 0.64f, 0.85f};
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL};
    const WEATHERDEF *w = weatherDef();
    float bf[4] = {0, 0, 0, 0}, sun[3], c[3], low, dens = g_nrPass.fogDensity, thick, tint;
    int k, tm;
    if (!s_ps[PS_AIR] || s_haveDome != nrFrameNo() || s_airSlot < 0)
        return;
    sunDir(sun, 0.02f);
    low = 1.0f - sun[1] / 0.85f;    /* (whole at the horizon, none from 58 degrees up) */
    low = low < 0.0f ? 0.0f : low;
    memcpy(s_c.airD, sun, sizeof(sun));
    s_c.airD[3] = low;
    {                               /* (the track's own: the pass state's is black after an added object) */
        float d;
        unsigned fog = drvTrackFog(&d);
        s_c.airF[0] = (float)(fog >> 16 & 0xff) / 255.0f;
        s_c.airF[1] = (float)(fog >> 8 & 0xff) / 255.0f;
        s_c.airF[2] = (float)(fog & 0xff) / 255.0f;
    }
    s_c.airF[3] = dens;
    s_c.airP[0] = g_nrPass.fogStart, s_c.airP[1] = g_nrPass.fogEnd;
    s_c.airP[2] = g_nrPass.fogMode >= 1 && g_nrPass.fogMode <= 3 ? (float)g_nrPass.fogMode : 0.0f;
    for (k = 0; k < 3; k++) {
        const SKYSTAT *s = &s_sky[s_airSlot];
        c[k] = s->mid[k] + (s->mid[k] - s->zenith[k]) * 0.9f;
        c[k] = c[k] < 0.0f ? 0.0f : c[k] > 1.0f ? 1.0f : c[k];
    }
    {   /* (a foggy level's dome is fogged as well: the horizon shows the fog's colour there) */
        float share = s_c.airP[2] == 1.0f ? (1.0f - expf(-(dens > 0.012f ? dens - 0.012f : 0.0f) * 90.0f)) * 0.7f : 0.0f;
        for (k = 0; k < 3; k++)
            c[k] += (s_c.airF[k] - c[k]) * share;
    }
    /* (a level with fog of its own is hazy already: the thicker that is, the less is added) */
    thick = 0.0070f * (1.0f + 0.5f * low);
    if (s_c.airP[2] == 1.0f || s_c.airP[2] == 2.0f)
        thick *= dens < 0.02f ? 1.0f - dens / 0.02f * 0.8f : 0.2f;
    tint = 0.45f;
    s_c.airP[3] = 0.42f;
    for (k = 0; k < 3; k++)         /* (the glow: a warm white in the sky's own colour) */
        s_c.airS[k] = (k == 0 ? 1.0f : k == 1 ? 0.90f : 0.72f) * (0.35f + 0.65f * c[k]) * 0.30f;
    if (weatherNight()) {           /* (hardly any: a breath of moonlight) */
        thick *= 0.5f, tint = 0.0f, s_c.airP[3] = 0.12f;
        for (k = 0; k < 3; k++)
            c[k] = moon[k] * 0.09f, s_c.airS[k] = moon[k] * 0.05f;
    } else if (weatherOvercast() || (w && w->fog)) {        /* (the weather's own haze leads) */
        for (k = 0; k < 3; k++)
            c[k] = s_c.airF[k], s_c.airS[k] = 0.0f;
        thick = 0.0f, tint = 0.0f;
    }
    memcpy(s_c.airC, c, sizeof(c));
    s_c.airC[3] = thick;
    s_c.airS[3] = tint;
    tm = tmBegin(TM_AIR);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 27, 3, none);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_vs, NULL, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_rs);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_dOff, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_bOver, bf, 0xffffffffu);
    s_c.view[0] = (float)e->vp[0], s_c.view[1] = (float)e->vp[1], s_c.view[2] = (float)e->vp[2];
    s_c.view[3] = (float)e->vp[3];
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_c, 0, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 10, 1, &s_cb);
    bindIn(NULL, s_domeSrv, s_dcSrv);
    fullPass(s_ps[PS_AIR], e->rtv, e->vp[2], e->vp[3], e->vp[0], e->vp[1]);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 27, 3, none);
    tmEnd(TM_AIR, tm);
    restoreTarget(e);
    nrAtmoDone();
}

static int viewEnd(NRATMOENV *full)
{
    NRATMOENV e;
    NRVEGENV veg;
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL};
    ID3D11SamplerState *smp[2];
    float vpm[16], bf[4] = {0, 0, 0, 0}, light[3], col[3], strength, sig;
    int hw, hh, byShadow, radial, k, tm, mv, vp[4], moved = 0;
    const WEATHERDEF *w;
    if (!(g_modern.volumetrics || g_modern.atmosphere) || s_state < 0 || g_d8.shPass || g_d8.offTarget)
        return moved;
    if (!nrVegEnv(&veg))            /* (draws the waiting 2D batch: before any state of this pass is set) */
        return moved;
    nrAtmoEnv(&e);
    *full = e;
    if (drvCamView(vp) && vp[0] >= 0 && vp[1] >= 0 && vp[0] + vp[2] <= e.width && vp[1] + vp[3] <= e.height) {
        moved = memcmp(vp, e.vp, sizeof(vp)) != 0;
        memcpy(e.vp, vp, sizeof(vp));
    }
    if (e.offTarget || e.vp[2] < 16 || e.vp[3] < 16 || !atmoInit(&e) || !viewSetup(vpm))
        return moved;
    nsunFitAid(s_c.eye);
    if (getenv("RCCARSRE_EYELOG") && nrFrameNo() % (atoi(getenv("RCCARSRE_EYELOG")) > 1 ? atoi(getenv("RCCARSRE_EYELOG")) : 100) == 0) {      /* (a test aid: numbers for RCCARSRE_FIXCAM) */
        float vw[16], pr[16];
        nrGetCamera(vw, pr);
        logMsg("atmo: eye %.3f %.3f %.3f, looking %.3f %.3f %.3f (frame %i)", s_c.eye[0], s_c.eye[1], s_c.eye[2], vw[2],
               vw[6], vw[10], nrFrameNo());
    }
    if (g_modern.atmosphere && depthCopy(&e))
        airPass(&e);
    if (!g_modern.volumetrics || !s_ps[PS_BLUR])
        return moved;
    byShadow = shaftsByShadow(&e) && s_ps[PS_SHAFT];
    if (!byShadow && s_haveDome != nrFrameNo())
        return moved;                     /* (no realtime shadow and no sky seen in this frame) */
    k = e.vp[3] >= 1200 ? 3 : 2;    /* (the marched picture: a third of a large view's size, half of a small one's) */
    mv = e.vp[0] + e.vp[1] > 0;     /* (split screen: each view has a mean of its own) */
    hw = (e.vp[2] + k - 1) / k;
    hh = (e.vp[3] + k - 1) / k;
    if (!halfTargets(hw, hh) || !depthCopy(&e))
        return moved;
    w = weatherDef();
    /* the light: the shadow's (realtime), else towards the sun's mark; its colour as the clouds' (a warm white), the
     * moon's at night; the haze: the level's fog density, at least a clear day's */
    if (!byShadow || !rtShadowLightDir(light))
        sunDir(light, 0.05f);
    normalize3(light);
    col[0] = 1.0f, col[1] = 0.93f, col[2] = 0.8f;
    strength = 1.0f;
    if (weatherNight())
        col[0] = 0.55f, col[1] = 0.62f, col[2] = 0.8f, strength = 0.55f;
    else if (weatherOvercast())
        strength = 0.6f;
    {
        float d;
        unsigned fog = drvTrackFog(&d);
        for (k = 0; k < 3; k++)         /* (a quarter of the fog's own colour in the shafts) */
            col[k] *= 0.75f + 0.25f * (float)(fog >> (16 - k * 8) & 0xff) / 255.0f;
    }
    /* (the cars are models: a structure's shadow is a few metres deep, so the haze is thicker than the fog's own) */
    sig = g_nrPass.fogDensity * 2.0f;
    if (sig < 0.045f)
        sig = 0.045f;
    if (sig > 0.08f)
        sig = 0.08f;
    if (w && w->fog)
        sig *= 1.6f, strength *= 1.6f;
    memcpy(s_c.shaft, light, sizeof(light));
    s_c.shaft[3] = strength;
    if (!weatherNight() && !weatherOvercast()) {    /* (a low sun's rays are the stronger ones) */
        float low = (0.82f - light[1]) / 0.32f;     /* (whole at 30 degrees, none from 55 up) */
        s_c.shaft[3] *= 1.0f + 0.5f * (low < 0.0f ? 0.0f : low > 1.0f ? 1.0f : low);
    }
    memcpy(s_c.shaftC, col, sizeof(col));
    s_c.shaftC[3] = sig;
    /* (the maps end at ShadowRange: past it all is lit, no steps wasted there) */
    s_c.shaftP[0] = g_modern.shadowRange > 5.0f && g_modern.shadowRange < 120.0f ? g_modern.shadowRange : 120.0f;
    s_c.shaftP[1] = 24.0f, s_c.shaftP[2] = 0.6f;
    s_c.shaftP[3] = g_d8.shc.stat[0] > 0.0f ? 1.0f : 0.0f;
    memcpy(s_c.shVP, g_d8.xf.shadowVP, sizeof(s_c.shVP));
    memcpy(s_c.casc, g_d8.shc.casc, sizeof(s_c.casc));
    memcpy(s_c.cascB, g_d8.shc.cascB, sizeof(s_c.cascB));
    memcpy(s_c.misc, g_d8.shc.misc, sizeof(s_c.misc));
    memcpy(s_c.stat, g_d8.shc.stat, sizeof(s_c.stat));
    {                               /* z: the dome's depth is there; w: a clear day (no haze of the track's own or the weather's) */
        static float seen = -1.0f;
        float d, t, fr, fg, fb, blue;
        unsigned fog = drvTrackFog(&d);
        fr = (float)(fog >> 16 & 0xff), fg = (float)(fog >> 8 & 0xff), fb = (float)(fog & 0xff);
        t = (d - 0.008f) / 0.006f;
        t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
        /* (a blue fog is the clear day's own air, however thick: beach_2, urban_1; dust and jungle are warm or green) */
        blue = ((fb - (fr > fg ? fr : fg)) / (fb + 1.0f) + 0.05f) / 0.10f;
        t *= 1.0f - (blue < 0.0f ? 0.0f : blue > 1.0f ? 1.0f : blue);
        s_c.stat[2] = s_haveDome == nrFrameNo() ? 1.0f : 0.0f;
        s_c.stat[3] = weatherNight() || weatherOvercast() || (w && w->fog) ? 0.0f : 1.0f - t * t * (3.0f - 2.0f * t);
        if (fabsf(s_c.stat[3] - seen) > 0.25f)
            logMsg("atmo: shafts: fog density %.5f colour %06x, clear %.2f", d, fog, s_c.stat[3]), seen = s_c.stat[3];
    }
    s_c.view[0] = (float)e.vp[0], s_c.view[1] = (float)e.vp[1], s_c.view[2] = (float)e.vp[2];
    s_c.view[3] = (float)e.vp[3];
    s_c.half[0] = (float)hw, s_c.half[1] = (float)hh, s_c.half[2] = 1.0f / hw, s_c.half[3] = 1.0f / hh;
    s_c.proj[2] = (float)(nrFrameNo() & 63);
    s_c.rad[0] = 0.0f;
    radial = s_haveDome == nrFrameNo() && !weatherOvercast();
    if (radial) {                /* the sun on the view (its mark projected), faded at the view's edges */
        float m[3] = {0.0f, 0.0f, 0.0f}, size, c[4];
        int j;
        if (!nsunPlace(s_c.eye, m) && !sunMark(m, &size))
            radial = 0;
        for (j = 0; j < 4; j++)
            c[j] = m[0] * vpm[j] + m[1] * vpm[4 + j] + m[2] * vpm[8 + j] + vpm[12 + j];
        if (radial && c[3] <= 0.0f)
            radial = 0;
        if (radial) {
        s_c.blur[2] = c[0] / c[3] * 0.5f + 0.5f;
        s_c.blur[3] = 0.5f - c[1] / c[3] * 0.5f;
        {
            float dx = s_c.blur[2] < 0.0f ? -s_c.blur[2] : s_c.blur[2] > 1.0f ? s_c.blur[2] - 1.0f : 0.0f;
            float dy = s_c.blur[3] < 0.0f ? -s_c.blur[3] : s_c.blur[3] > 1.0f ? s_c.blur[3] - 1.0f : 0.0f;
            float f = 1.0f - (dx > dy ? dx : dy) / 0.3f;
            if (f <= 0.0f)
                radial = 0;
            s_c.rad[0] = f * 0.60f;    /* (x shaft[3]) */
        }
        s_c.rad[1] = 0.94f;
        }
    }
    if (!byShadow && !radial)
        return moved;
    tm = tmBegin(TM_SHAFTS);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 27, 3, none);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_vs, NULL, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_rs);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_dOff, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_bNone, bf, 0xffffffffu);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 10, 1, &s_cb);
    smp[0] = s_wrap, smp[1] = s_clamp;
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 12, 2, smp);
    if (byShadow) {
        ID3D11ShaderResourceView *sh[2];
        sh[0] = e.shadow[0], sh[1] = e.shadow[1];
        s_c.rad[2] = veg.shadowFol ? 1.0f : 0.0f;
        if (s_c.rad[2] > 0.0f)      /* (bound already by the shadow pass; the vegetation's pass may have taken it off) */
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 30, 1, &veg.shadowFol);
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 8, 2, sh);
        ID3D11DeviceContext_PSSetSamplers(s_ctx, 4, 1, &e.shadowCmp);
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_c, 0, 0);
        bindIn(NULL, NULL, s_dcSrv);
        fullPass(s_ps[PS_SHAFT], s_halfRtv[0], hw, hh, 0, 0);
        for (k = 0; k < 2; k++) {   /* the blur: across, then down */
            s_c.blur[0] = k == 0 ? 1.0f : 0.0f, s_c.blur[1] = k == 0 ? 0.0f : 1.0f;
            ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_c, 0, 0);
            bindIn(s_halfSrv[k], NULL, s_dcSrv);
            fullPass(s_ps[PS_BLUR], s_halfRtv[k ^ 1], hw, hh, 0, 0);
        }
        ID3D11DeviceContext_OMSetBlendState(s_ctx, s_bOver, bf, 0xffffffffu);
        bindIn(s_halfSrv[0], NULL, NULL);
        fullPass(s_ps[PS_SHMEAN], s_meanRtv[mv], 1, 1, 0, 0);
        bindIn(s_halfSrv[0], s_meanSrv[mv], s_dcSrv);
        if (s_c.stat[2] > 0.0f)     /* (the clouds' weather map's slot: each cloud pass binds its own) */
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 26, 1, &s_domeSrv);
        ID3D11DeviceContext_OMSetBlendState(s_ctx, s_bOver, bf, 0xffffffffu);
        fullPass(s_ps[PS_SHCOMP], e.rtv, e.vp[2], e.vp[3], e.vp[0], e.vp[1]);
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 26, 1, none);
    }
    if (radial) {                   /* the rays past an edge with the sun behind it, on the view */
        ID3D11DeviceContext_OMSetBlendState(s_ctx, s_bNone, bf, 0xffffffffu);
        s_c.rad[2] = 1.0f;
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_c, 0, 0);
        bindIn(NULL, s_domeSrv, s_dcSrv);
        fullPass(s_ps[PS_RMASK], s_halfRtv[0], hw, hh, 0, 0);
        bindIn(s_halfSrv[0], NULL, NULL);
        fullPass(s_ps[PS_RADIAL], s_halfRtv[1], hw, hh, 0, 0);
        s_c.rad[2] = 0.3f;          /* (the second round's short steps fill the first's gaps) */
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_c, 0, 0);
        bindIn(s_halfSrv[1], NULL, NULL);
        fullPass(s_ps[PS_RADIAL], s_halfRtv[0], hw, hh, 0, 0);
        bindIn(s_halfSrv[0], s_domeSrv, s_dcSrv);
        ID3D11DeviceContext_OMSetBlendState(s_ctx, s_bOver, bf, 0xffffffffu);
        fullPass(s_ps[PS_RADCOMP], e.rtv, e.vp[2], e.vp[3], e.vp[0], e.vp[1]);
    }
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 27, 3, none);
    tmEnd(TM_SHAFTS, tm);
    restoreTarget(&e);
    nrAtmoDone();
    return moved;
}

void natmoViewEnd(void)
{
    NRATMOENV full;
    if (viewEnd(&full)) {           /* (split screen: the passes had the view's rectangle, the frame's comes back) */
        restoreTarget(&full);
        nrAtmoDone();
    }
}

#endif
