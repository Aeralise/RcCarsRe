/* the native renderer (RC_NATIVE_RENDER): the backend of the material system's detail layers, the soft particles' depth copy
 * and the 3D ruts (2026-12-28; new code, not in the original; research\reimpl\material_system.md). Included once,
 * at the end of nrd3d11.c's modern part: it shares that file's device, context and helpers (flush2D, afterPass,
 * compileHlsl, uploadCb, s_view, s_depth, s_samples).
 * - the detail layers (DetailLayers): six 256 x 256 tiling pictures made here at the start, procedurally - pebbles
 *   (Voronoi domes), sand grains with wind ripples, wet packed sand, asphalt's aggregate, rock's fine cracks, mud's
 *   clods - each texel r, g the normal (x along u, y along v), b the height, a the albedo around 0.5; a
 *   Texture2DArray with a full mip chain at t19 (slice = MATD_* - 1), the wrapping anisotropic sampler s8;
 * - the soft particles' copy of the frame's depth (DepthParticles) at t21, made before the particles
 *   (nrDfxDepthCopy, from part.c);
 * - the ruts (DepthTracks): nd8compat.c's rut triangles drawn after the opaque scene with the modulate-2x blend: a
 *   relighting ratio of the ground under them (the groove ray-marched under the ground's plane, a tread, the raised
 *   edges as geometry). */

static ID3D11Texture2D *s_dtlTex, *s_dfDepth;
static ID3D11ShaderResourceView *s_dtlSrv, *s_dfDepthSrv;
static ID3D11SamplerState *s_dfSmp;
static ID3D11Buffer *s_rutVb, *s_rutCb;
static ID3D11VertexShader *s_rutVs;
static ID3D11PixelShader *s_rutPs;
static ID3D11InputLayout *s_rutLayout;
static ID3D11BlendState *s_rutBlend;
static ID3D11DepthStencilState *s_rutDepth;
static ID3D11RasterizerState *s_rutRaster;
static int s_dfDepthValid, s_rutState;
static int64_t s_dfClock0;

/* the last perspective camera set (the particles come after the view's 3D pass) */
void nrDfxCamera(float *view, float *proj)
{
    memcpy(view, s_persp.view, sizeof(s_persp.view));
    memcpy(proj, s_persp.proj, sizeof(s_persp.proj));
}

float nrDfxClock(void)
{
    int64_t t = platCounter();
    if (!s_dfClock0)
        s_dfClock0 = t;
    return (float)((double)(t - s_dfClock0) / (double)platCounterFreq());
}

/* ---- the detail layers ---- */

#define DTL 512
#define DTL_MIPS 10
#include "nrtread.h"

#define DTL_SLICES 9          /* MATD_* - 1; the last one no kind of its own: the straw pressed along x (DepthTracks) */
#define DTL_STRAW 7           /* MATD_STRAW - 1 */

static unsigned dtlHashI(int x, int y, int seed)
{
    unsigned n = (unsigned)x * 1597334677u ^ (unsigned)y * 3812015801u ^ (unsigned)seed * 2654435761u;
    n = (n ^ (n >> 15)) * 0x2c1b3c6du;
    n = (n ^ (n >> 12)) * 0x297a2d39u;
    return n ^ (n >> 15);
}

static float dtlHash(int x, int y, int seed)
{
    return (float)(dtlHashI(x, y, seed) >> 8) * (1.0f / 16777216.0f);
}

/* value noise of period p cells over the tile (wraps at the tile's edge) */
static float dtlNoise(float x, float y, int p, int seed)
{
    float fx = x * (float)p / DTL, fy = y * (float)p / DTL;
    int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    float ax = fx - (float)x0, ay = fy - (float)y0, a, b, c, d;
    int x1 = x0 + 1, y1 = y0 + 1;
    ax = ax * ax * (3.0f - 2.0f * ax);
    ay = ay * ay * (3.0f - 2.0f * ay);
    x0 = ((x0 % p) + p) % p, x1 = ((x1 % p) + p) % p, y0 = ((y0 % p) + p) % p, y1 = ((y1 % p) + p) % p;
    a = dtlHash(x0, y0, seed), b = dtlHash(x1, y0, seed), c = dtlHash(x0, y1, seed), d = dtlHash(x1, y1, seed);
    return (a + (b - a) * ax) + ((c + (d - c) * ax) - (a + (b - a) * ax)) * ay;
}

static float dtlFbm(float x, float y, int p, int oct, int seed)
{
    float s = 0.0f, a = 0.5f, n = 0.0f;
    int o;
    for (o = 0; o < oct; o++, p *= 2, a *= 0.5f) {
        s += a * dtlNoise(x, y, p, seed + o * 31);
        n += a;
    }
    return s / n;
}

static float s_dtlDx, s_dtlDy;      /* (the last dtlVoronoi: the texel from its cell's point) */

/* Voronoi of n x n jittered cells over the tile (wrapping): the nearest and second distances (texels), the cell */
static void dtlVoronoi(float x, float y, int n, int seed, float *f1, float *f2, unsigned *cell)
{
    s_dtlDx = s_dtlDy = 0.0f;
    float cs = (float)DTL / (float)n, best = 1e30f, second = 1e30f;
    int cx = (int)floorf(x / cs), cy = (int)floorf(y / cs), i, j;
    for (j = -1; j <= 1; j++)
        for (i = -1; i <= 1; i++) {
            int gx = cx + i, gy = cy + j, wx = ((gx % n) + n) % n, wy = ((gy % n) + n) % n;
            float px = ((float)gx + 0.15f + 0.7f * dtlHash(wx, wy, seed)) * cs;
            float py = ((float)gy + 0.15f + 0.7f * dtlHash(wx, wy, seed + 7)) * cs;
            float dx = x - px, dy = y - py, d = sqrtf(dx * dx + dy * dy);
            if (d < best) {
                second = best;
                best = d;
                s_dtlDx = dx, s_dtlDy = dy;
                *cell = (unsigned)(wy * n + wx);
            } else if (d < second)
                second = d;
        }
    *f1 = best;
    *f2 = second;
}

static float dtlClamp(float v)
{
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

/* one slice's height and albedo (texel x, y), the normals' strength */
static void dtlTexel(int kind, int x, int y, float *h, float *alb)
{
    float fx = (float)x + 0.5f, fy = (float)y + 0.5f, f1, f2;
    unsigned c = 0;
    switch (kind) {
    case 0: {               /* gravel: loose stones of three sizes, not everywhere, on a gritty ground (not a paving
                             * of equal domes); each stone tilted a little and with a flat top */
        static const int cells[3] = {9, 17, 38};
        static const float share[3] = {0.34f, 0.55f, 0.75f}, tall[3] = {0.85f, 0.5f, 0.28f};
        float wx = fx + 9.0f * (dtlFbm(fx, fy, 16, 3, 3) - 0.5f), wy = fy + 9.0f * (dtlFbm(fx, fy, 16, 3, 9) - 0.5f);
        float grit = dtlFbm(fx, fy, 32, 3, 4);
        int s;
        *h = 0.04f + 0.14f * grit;
        *alb = 0.47f + 0.12f * (grit - 0.5f);
        for (s = 0; s < 3; s++) {
            float cs = (float)DTL / (float)cells[s], e, r, top, d;
            dtlVoronoi(wx, wy, cells[s], 1 + s * 17, &f1, &f2, &c);
            if (dtlHash((int)c, 7 + s, 5) > share[s])
                continue;
            r = (0.34f + 0.2f * dtlHash((int)c, 11 + s, 5)) * cs;
            {   /* a broken stone: the inside of six lines around the point at uneven distances, its top a tilted
                 * plane, its edges rounded a little */
                float ca = 6.2831853f * dtlHash((int)c, 21 + s, 5), hh;
                int q;
                for (d = 0.0f, q = 0; q < 6; q++) {
                    float an = ca + 1.0472f * ((float)q + 0.7f * (dtlHash((int)c, 31 + s * 7 + q, 5) - 0.5f));
                    float t = (s_dtlDx * cosf(an) + s_dtlDy * sinf(an)) / (r * (0.6f + 0.45f * dtlHash((int)c, 61 + s * 7 + q, 5)));
                    d = t > d ? t : d;
                }
                e = 1.0f - d;
                f2 = (f2 - f1) / (0.12f * cs);              /* (never into its neighbour) */
                e = e < f2 * 0.3f ? e : f2 * 0.3f;
                if (e <= 0.0f)
                    continue;
                hh = dtlClamp(e * 3.4f);
                hh = hh * (2.0f - hh);
                top = tall[s] * (0.55f + 0.45f * dtlHash((int)c, 3 + s, 5)) * hh *
                      (1.0f + 0.5f * (s_dtlDx * cosf(ca) + s_dtlDy * sinf(ca)) / r) + 0.08f * (grit - 0.5f);
                if (top > *h) {
                    *h = top;
                    *alb = 0.5f + 0.2f * (dtlHash((int)c, 1 + s, 6) - 0.5f) + 0.12f * (grit - 0.5f) - 0.12f * (1.0f - dtlClamp(e * 5.0f));
                }
            }
        }
        break;
    }
    case 1: {               /* sand: grains and wind ripples */
        float warp = dtlFbm(fx, fy, 4, 2, 21) - 0.5f, rip = sinf(6.2831853f * (fy * 7.0f / DTL + warp * 1.6f));
        float grain = dtlNoise(fx, fy, 256, 22) * 0.55f + dtlNoise(fx, fy, 128, 23) * 0.45f;
        float patch = dtlFbm(fx, fy, 5, 3, 25), k = dtlHash(x >> 1, y >> 1, 26);
        rip *= dtlClamp(patch * 3.0f - 0.9f);       /* (ripples in patches, not everywhere) */
        *h = 0.5f + 0.16f * rip + 0.2f * (patch - 0.5f) + 0.42f * (grain - 0.5f);
        *alb = 0.5f + 0.3f * (grain - 0.5f) + 0.03f * rip + (k > 0.985f ? 0.22f : k < 0.02f ? -0.24f : 0.0f);
        break;
    }
    case 2: {               /* wet sand: packed, small grains, soft dents */
        float grain = dtlNoise(fx, fy, 256, 31), dent = dtlFbm(fx, fy, 8, 3, 32);
        *h = 0.5f + 0.4f * (dent - 0.5f) + 0.05f * (grain - 0.5f);
        *alb = 0.47f + 0.06f * (grain - 0.5f) - 0.04f * (dent - 0.5f);
        break;
    }
    case 3: {               /* asphalt: aggregate stones in a darker binder */
        float cs = (float)DTL / 52.0f, e, k;
        dtlVoronoi(fx, fy, 52, 41, &f1, &f2, &c);
        e = dtlClamp((f2 - f1) / (0.5f * cs));
        k = dtlHash((int)c, 2, 42) > 0.35f ? 1.0f : 0.0f;
        *h = 0.3f + 0.6f * k * sqrtf(e) + 0.1f * dtlNoise(fx, fy, 256, 43);
        *alb = 0.38f + k * e * (0.08f + 0.24f * dtlHash((int)c, 3, 44));
        break;
    }
    case 4: {               /* rock: a rough grain, a few winding cracks (the ridges of a noise, no cells) */
        float f = dtlFbm(fx, fy, 8, 5, 51), g = dtlFbm(fx, fy, 3, 4, 55), crack;
        crack = dtlClamp(1.0f - fabsf(g - 0.5f) * 45.0f) * dtlClamp(dtlFbm(fx, fy, 4, 2, 57) * 4.0f - 1.6f);
        *h = 0.65f + 0.7f * (f - 0.5f) - 0.4f * crack;
        *alb = 0.5f - 0.12f * crack + 0.14f * (f - 0.5f);
        break;
    }
    case 6: {               /* concrete: smooth, a fine grain, a few small pores, faint stains */
        float cs = (float)DTL / 30.0f, g = dtlNoise(fx, fy, 256, 71), st = dtlFbm(fx, fy, 4, 4, 72), p = 0.0f;
        dtlVoronoi(fx, fy, 30, 73, &f1, &f2, &c);
        if (dtlHash((int)c, 1, 74) > 0.72f)
            p = dtlClamp(1.0f - f1 / (cs * (0.08f + 0.14f * dtlHash((int)c, 2, 74))));
        *h = 0.8f - 0.5f * p + 0.06f * (g - 0.5f);
        *alb = 0.5f - 0.18f * p + 0.08f * (g - 0.5f) + 0.12f * (st - 0.5f);
        break;
    }
    default: {              /* mud: soft lumps and dents, small crumbs */
        float f = dtlFbm(fx, fy, 6, 3, 61), g = dtlFbm(fx, fy, 24, 3, 62), k = dtlClamp((f - 0.35f) * 3.2f);
        k = k * k * (3.0f - 2.0f * k);
        *h = 0.2f + 0.5f * k + 0.35f * (g - 0.5f);
        *alb = 0.45f + 0.08f * k + 0.1f * (g - 0.5f);
        break;
    }
    }
    *h = dtlClamp(*h);
    *alb = dtlClamp(*alb);
}

/* the straw slices: stiff stalks 2 .. 4 texels wide (0.8 mm a texel at 2.4 repeats a metre) drawn from the lowest to the
 * highest, each with a flat top, long fibres, a tone of its own and a narrow shadow on what lies under its edges;
 * pressed: all within some 14 degrees of x, longer, in a thinner bed */
static void dtlStraw(float *h, float *alb, int pressed)
{
    int n = pressed ? 1800 : 1500, i, k, s = pressed ? 191 : 91, x, y;
    for (y = 0; y < DTL; y++)
        for (x = 0; x < DTL; x++) {
            float g = dtlNoise((float)x, (float)y, 128, s);
            h[y * DTL + x] = 0.08f + 0.08f * g;
            alb[y * DTL + x] = 0.26f + 0.10f * g;
        }
    for (i = 0; i < n; i++) {
        float t = (float)i / (float)n, a = pressed ? 0.5f * (dtlHash(i, 1, s) - 0.5f) : 6.2831853f * dtlHash(i, 1, s);
        float ca = cosf(a), sa = sinf(a), px = DTL * dtlHash(i, 2, s), py = DTL * dtlHash(i, 3, s);
        float len = (pressed ? 110.0f : 50.0f) + 150.0f * dtlHash(i, 4, s), hw = 1.0f + 0.9f * dtlHash(i, 5, s);
        float tone = 0.42f + 0.34f * dtlHash(i, 6, s), top = 0.22f + (pressed ? 0.35f : 0.68f) * t, tilt = 0.12f * (dtlHash(i, 7, s) - 0.5f);
        float kink = dtlHash(i, 8, s) > 0.8f ? 0.35f * (dtlHash(i, 9, s) - 0.5f) : 0.0f, at = len * (0.3f + 0.4f * dtlHash(i, 10, s));
        int R = (int)(hw + 4.0f), ext = (int)len + R + 2;
        int bx0 = (int)px - ext, by0 = (int)py - ext, bx1 = (int)px + ext, by1 = (int)py + ext;
        for (y = by0; y <= by1; y++) {
            /* (the row's span of the stalk's box only) */
            float dy = (float)y - py, xa, xb, w = fabsf(kink) * len + (float)R;
            int x0 = bx0, x1 = bx1;
            if (fabsf(sa) > 0.02f) {
                xa = (dy * ca - w) / sa, xb = (dy * ca + w) / sa;       /* where |v| <= w on the row */
                if (xa > xb)
                    w = xa, xa = xb, xb = w;
                x0 = (int)(px + xa) - 1 > bx0 ? (int)(px + xa) - 1 : bx0;
                x1 = (int)(px + xb) + 1 < bx1 ? (int)(px + xb) + 1 : bx1;
            }
            for (x = x0; x <= x1; x++) {
                float dx = (float)x - px, u = dx * ca + dy * sa, v = -dx * sa + dy * ca, e, end, f;
                int o = (y & (DTL - 1)) * DTL + (x & (DTL - 1));
                if (u > at)
                    v -= kink * (u - at);
                if (u < -3.0f || u > len + 3.0f)
                    continue;
                end = u < 0.0f ? -u : u > len ? u - len : 0.0f;
                e = fabsf(v) - hw;
                if (end > 0.0f)
                    e = e > end ? e : end;
                if (e >= 3.0f)
                    continue;
                if (e > 0.5f) {         /* the contact shadow beside it, on what lies lower */
                    f = 1.0f - (e - 0.5f) / 2.5f;
                    alb[o] *= 1.0f - 0.45f * f * f;
                    continue;
                }
                k = (int)floorf(v * 1.6f + 64.0f);
                f = dtlHash(i * 64 + (k & 63), 0, s + 1) - 0.5f;       /* (its fibres run its whole length) */
                w = e > -0.5f ? 0.5f - e : 1.0f;                        /* (its edge's share of the texel) */
                h[o] += (top + tilt * v / hw + 0.05f * f - h[o]) * w;
                alb[o] += (tone * (1.0f + 0.3f * f) - alb[o]) * w;
            }
        }
    }
}

static int dtlMake(void)
{
    static const float bump[DTL_SLICES] = {2.4f, 1.0f, 0.9f, 1.8f, 1.6f, 2.4f, 1.0f, 0.35f, 0.4f};
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA init[DTL_SLICES * DTL_MIPS];
    unsigned char *lv[DTL_SLICES][DTL_MIPS];
    float *hb = (float *)malloc(sizeof(float) * DTL * DTL), *ab = (float *)malloc(sizeof(float) * DTL * DTL);
    int k, x, y, m, ok = 1;
    double t0 = (double)platCounter();
    memset(lv, 0, sizeof(lv));
    if (!hb || !ab) {
        free(hb);
        free(ab);
        return 0;
    }
    for (k = 0; k < DTL_SLICES && ok; k++) {
        int w = DTL;
        double mean = 0.0;
        if (k >= DTL_STRAW)
            dtlStraw(hb, ab, k > DTL_STRAW);
        for (y = 0; y < DTL; y++)
            for (x = 0; x < DTL; x++) {
                if (k < DTL_STRAW)
                    dtlTexel(k, x, y, &hb[y * DTL + x], &ab[y * DTL + x]);
                mean += ab[y * DTL + x];
            }
        mean = mean > 0.0 ? 0.5 * DTL * DTL / mean : 1.0;   /* (the albedo's mean 0.5: a layer changes no brightness) */
        for (x = 0; x < DTL * DTL; x++)
            ab[x] = dtlClamp((float)(ab[x] * mean));
        if (!(lv[k][0] = (unsigned char *)malloc(DTL * DTL * 4))) {
            ok = 0;
            break;
        }
        for (y = 0; y < DTL; y++)
            for (x = 0; x < DTL; x++) {
                float gx = (hb[y * DTL + ((x + 1) & (DTL - 1))] - hb[y * DTL + ((x - 1) & (DTL - 1))]) * 0.5f;
                float gy = (hb[((y + 1) & (DTL - 1)) * DTL + x] - hb[((y - 1) & (DTL - 1)) * DTL + x]) * 0.5f;
                float nx = -gx * bump[k] * 8.0f, ny = -gy * bump[k] * 8.0f, l = 1.0f / sqrtf(nx * nx + ny * ny + 1.0f);
                unsigned char *o = lv[k][0] + (y * DTL + x) * 4;
                o[0] = (unsigned char)(dtlClamp(nx * l * 0.5f + 0.5f) * 255.0f + 0.5f);
                o[1] = (unsigned char)(dtlClamp(ny * l * 0.5f + 0.5f) * 255.0f + 0.5f);
                o[2] = (unsigned char)(hb[y * DTL + x] * 255.0f + 0.5f);
                o[3] = (unsigned char)(ab[y * DTL + x] * 255.0f + 0.5f);
            }
        for (m = 1; m < DTL_MIPS; m++, w >>= 1) {   /* 2 x 2 box averages */
            int h2 = w >> 1, c;
            if (!(lv[k][m] = (unsigned char *)malloc((size_t)h2 * h2 * 4))) {
                ok = 0;
                break;
            }
            for (y = 0; y < h2; y++)
                for (x = 0; x < h2; x++)
                    for (c = 0; c < 4; c++) {
                        const unsigned char *s0 = lv[k][m - 1];
                        lv[k][m][(y * h2 + x) * 4 + c] =
                            (unsigned char)((s0[((2 * y) * w + 2 * x) * 4 + c] + s0[((2 * y) * w + 2 * x + 1) * 4 + c] +
                                             s0[((2 * y + 1) * w + 2 * x) * 4 + c] +
                                             s0[((2 * y + 1) * w + 2 * x + 1) * 4 + c] + 2) >> 2);
                    }
        }
    }
    if (ok) {
        memset(&td, 0, sizeof(td));
        td.Width = td.Height = DTL;
        td.MipLevels = DTL_MIPS;
        td.ArraySize = DTL_SLICES;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        for (k = 0; k < DTL_SLICES; k++)
            for (m = 0; m < DTL_MIPS; m++) {
                init[k * DTL_MIPS + m].pSysMem = lv[k][m];
                init[k * DTL_MIPS + m].SysMemPitch = (UINT)((DTL >> m) * 4);
                init[k * DTL_MIPS + m].SysMemSlicePitch = 0;
            }
        ok = SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, init, &s_dtlTex)) &&
             SUCCEEDED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_dtlTex, NULL, &s_dtlSrv));
    }
    for (k = 0; k < DTL_SLICES; k++)
        for (m = 0; m < DTL_MIPS; m++)
            free(lv[k][m]);
    free(hb);
    free(ab);
    logMsg("native: detail layers %s (%i x %i x %i, %.0f ms)", ok ? "made" : "FAILED", DTL, DTL, DTL_SLICES,
           ((double)platCounter() - t0) * 1000.0 / (double)platCounterFreq());
    return ok;
}

/* ---- the soft particles' depth copy ---- */

static int dfDepthMake(void)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)s_width;
    td.Height = (UINT)s_height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R24G8_TYPELESS;
    td.SampleDesc.Count = (UINT)s_samples;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    memset(&sv, 0, sizeof(sv));
    sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    if (s_samples > 1)
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
    else {
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
    }
    return SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_dfDepth)) &&
           SUCCEEDED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_dfDepth, &sv, &s_dfDepthSrv));
}

void nrDfxDepthCopy(void)
{
    ID3D11ShaderResourceView *none = NULL;
    if (!s_ctx || !s_dfDepth || !s_depth || g_d8.offTarget || g_d8.shPass)
        return;
    flush2D();
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 21, 1, &none);
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_dfDepth, (ID3D11Resource *)s_depth);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 21, 1, &s_dfDepthSrv);
    s_dfDepthValid = 1;
}

/* ---- the ruts ---- */

static const char s_rutShader[] =
    "cbuffer CbView : register(b0) { float4 screen; row_major float4x4 view; row_major float4x4 proj; };\n"
    "cbuffer CbRut : register(b12) { float4 rutSun; float4 rutPar; float4 rutWin; };\n"
    "Texture2DArray<float> tread : register(t16); SamplerState dfSmp : register(s8);\n"
    "struct VI { float3 p : POSITION; float4 t : TEXCOORD0; float4 g : TEXCOORD1; float4 q : TEXCOORD2; };\n"
    "struct VO { float4 pos : SV_Position; float4 t : TEXCOORD1; float4 g : TEXCOORD2; float3 wp : TEXCOORD3;\n"
    "  float3 wv : TEXCOORD4; float4 q : TEXCOORD5; };\n"
    "VO vsrut(VI i) { VO o; o.pos = mul(mul(float4(i.p, 1), view), proj); o.t = i.t; o.g = i.g; o.wp = i.p;\n"
    "  o.q = i.q; o.wv = -mul((float3x3)view, view[3].xyz) - i.p; return o; }\n"
    "static float D, hw, turn, slice, md, hay, rim, tk, crisp; static float2 gx, gy;\n"
    "float rutH(float2 p) { uint n = (uint)(int)p.x * 1597334677u ^ (uint)(int)p.y * 3812015801u;\n"
    "  n = (n ^ (n >> 15)) * 0x2c1b3c6du; n = (n ^ (n >> 12)) * 0x297a2d39u; n ^= n >> 15; return (float)(n >> 8) / 16777216.0; }\n"
    "float rutNoise(float2 p) { float2 c = floor(p), f = p - c; f = f * f * (3 - 2 * f);\n"
    "  return lerp(lerp(rutH(c), rutH(c + float2(1, 0)), f.x), lerp(rutH(c + float2(0, 1)), rutH(c + 1), f.x), f.y); }\n"
    /* the pressed profile without the tread (m), e metres outside the floor: the wall, then the raised edge */
    "float rutBase(float x, float y) {\n"
    "  float e = abs(x) - hw;\n"
    /* (a slope, not a cut: dry sand slides to a wide, uneven one, wet sand and mud hold a steeper; the edge wanders and
     * the rim's height changes along the way, dry sand leaves crumbs on it) */
    "  float sd = x < 0 ? 17.3 : 3.1, dry = 1 - max(crisp, hay), n0 = rutNoise(float2(y * 23, sd)), n1 = rutNoise(float2(y * 61, sd + 5));\n"
    "  e += (n0 * 0.65 + n1 * 0.35 - 0.5) * lerp(0.004, 0.012, dry);\n"
    "  float wl = crisp > 0 ? 0.011 : 0.019, in0 = lerp(0.004, 0.009, dry); e += in0; wl += in0;\n"
    "  if (e < 0) return -D;\n"
    "  float top = rim * (0.35 + 1.1 * rutNoise(float2(y * 31 + 9, sd * 2)));\n"
    "  if (e < wl) { float s = e / wl; s = s * s * (3 - 2 * s); return lerp(-D, top, s); }\n"
    "  float s = saturate((0.050 + in0 - e) / (0.050 + in0 - wl)); s = s * s * (3 - 2 * s);\n"
    "  return top * s + dry * s * (rutNoise(float2(x, y) * 210) - 0.4) * 0.0022;\n"
    "}\n"
    /* the tread's negative on the floor (m): the tyre's blocks press deepest (0), its grooves leave ridges (tk high);
     * without a strip fine blocks; the straw's stalks lie along the way */
    "float rutTread(float x, float y) {\n"
    "  float inF = saturate((hw - abs(x)) / 0.003); if (inF <= 0) return 0;\n"
    "  float s;\n"
    "  if (hay > 0) s = 0.5 + 0.28 * sin(x * 420 + 2.6 * sin(y * 13)) + 0.22 * sin(x * 830 + 3.1 * sin(y * 31 + 1));\n"
    "  else if (slice < 0) s = 0.5 + 0.5 * sin(y * 785) * sin(x * 628);\n"
    "  else { float sg = turn < 0 ? -1 : 1;\n"
    "    s = 1 - tread.SampleGrad(dfSmp, float3(sg * x / hw * 0.5 + 0.5, -y * turn, slice), gx, gy); }\n"
    "  return s * tk * inF;\n"
    "}\n"
    /* the groove by a short ray march under the ground's plane (its near wall hides the floor, as a real dent's), its
     * normal from the profile, the walls' shadow towards the sun; the relit ratio against the flat ground */
    "float4 psrut(VO i) : SV_Target {\n"
    "  float3 g = normalize(i.g.xyz), L = rutSun.xyz, V = normalize(i.wv);\n"
    "  float f = saturate(i.t.z); D = i.g.w; hw = i.q.x; turn = i.q.y; slice = i.q.w;\n"
    "  hay = i.t.w > 2.5 ? 1 : 0; md = i.t.w > 1.5 && hay == 0 ? 1 : 0; float wetS = i.t.w > 0.5 && i.t.w < 1.5 ? 1 : 0;\n"
    "  crisp = max(max(wetS, md), rutPar.y > 0.4 && hay == 0 ? 1 : 0);\n"
    "  rim = D * (hay > 0 ? 0.12 : md > 0 ? 0.35 : 0.42);\n"
    "  float3 d1 = ddx(i.wp), d2 = ddy(i.wp); float2 t1 = ddx(i.t.xy), t2 = ddy(i.t.xy);\n"
    "  float3 q2 = cross(d2, g), q1 = cross(g, d1); float det = dot(d1, q2); float3 Gu = 0, Gv = 0;\n"
    "  if (abs(det) > 1e-30) { Gu = (q2 * t1.x + q1 * t2.x) / det; Gv = (q2 * t1.y + q1 * t2.y) / det; }\n"
    "  Gu -= g * dot(Gu, g); Gv -= g * dot(Gv, g);\n"
    /* (the tread's footprint; a slipping wheel smears it along the way) */
    "  float2 sc = float2(0.5 / hw, abs(turn)); gx = t1 * sc; gy = t2 * sc; gy.y += i.q.z * 0.25;\n"
    /* (the ground decides how much survives: wet sand and mud keep a crisp print, dry sand slumps to a softer one) */
    "  if (crisp == 0) { gx.x += 1.5 / 128; gy.y += 1.5 / 512; }\n"
    "  float fp = max(length(t1), length(t2));\n"
    "  tk = min(0.003, D * 0.17) * saturate(2 - fp * 250) * (1 - 0.8 * i.q.z);\n"
    "  float x = i.t.x, y = i.t.y, h = rutBase(x, y);\n"
    "  if (abs(x) < hw + 0.022 && D > 1e-4) {\n"
    "    float ndv = max(dot(g, V), 0.2); float2 s = -float2(dot(Gu, V), dot(Gv, V)) / ndv * D / 12, p = float2(x, y);\n"
    "    float hp = min(h, 0), tp = 0;\n"
    "    [loop] for (int k = 1; k <= 12; k++) {\n"
    "      float2 pn = p + s * k; float hn = min(rutBase(pn.x, pn.y), 0), t = -D * k / 12;\n"
    "      if (hn >= t) { float w0 = max(tp - hp, 0), w1 = max(hn - t, 1e-6), q = k - 1 + w0 / (w0 + w1);\n"
    "        x = p.x + s.x * q; y = p.y + s.y * q; break; }\n"
    "      hp = hn; tp = t; x = pn.x; y = pn.y;\n"
    "    }\n"
    "    h = rutBase(x, y);\n"
    "  }\n"
    "  float tr = rutTread(x, y); const float e = 0.0012;\n"
    "  float du = rutBase(x + e, y) - rutBase(x - e, y) + rutTread(x + e, y) - rutTread(x - e, y);\n"
    "  float dv = rutBase(x, y + e) - rutBase(x, y - e) + rutTread(x, y + e) - rutTread(x, y - e);\n"
    "  float3 n = normalize(g - (Gu * du + Gv * dv) / (2 * e));\n"
    "  float nl0 = saturate(dot(g, L)), nl1 = saturate(dot(n, L)), sh = 0.7 * rutSun.w, lit = 1;\n"
    "  if (h < -1e-4) {\n"
    "    float2 s = float2(dot(Gu, L), dot(Gv, L)) / max(nl0, 0.2); float occ = 0;\n"
    "    [unroll] for (int k = 1; k <= 6; k++) { float up = (rim - h) * k / 6.0;\n"
    "      occ = max(occ, rutBase(x + s.x * up, y + s.y * up) - (h + tr + up)); }\n"
    "    lit = 1 - 0.6 * smoothstep(0, 0.45 * D, occ);\n"
    "  }\n"
    /* (the floor sees less of the sky near its walls, the tread's pits less still) */
    "  float ds = D > 1e-4 ? saturate(-h / D) : 0, wall = saturate((hw - abs(x)) / max(D, 1e-4));\n"
    "  float ao = (1 - 0.18 * ds * (1 - wall)) * (1 + 0.16 * (tk > 1e-5 ? tr / tk - 0.55 : 0) * ds * saturate(tk * 500));\n"
    "  float r = (1 - sh) * (0.6 + 0.4 * dot(n, g)) * ao + sh * (nl1 * lit * lerp(1, ao, 0.5) + 0.15) / (nl0 + 0.15);\n"
    /* wet sand and mud darker in the groove (water seeps in), the weather's wetness on top; the mud and the wet floor
     * shine a little towards the sun and the sky; dry sand keeps its brightness */
    "  float edge = saturate((hw + 0.052 - abs(i.t.x)) / 0.012), wet = max(max(wetS, md * 0.6), rutPar.y * (1 - 0.7 * hay));\n"
    "  r *= 1 - 0.28 * wet * f * lerp(ds, 1, md * 0.6) * edge; r *= 1 - 0.14 * md * edge;\n"
    "  r *= 1 + 0.2 * ds * (1 - max(max(wet, md), hay * 1.4)) * edge;\n"
    "  float gl = wet * f * lerp(0.35, 1, ds) * (md > 0 ? 1 : 0.6), nv = saturate(dot(n, V));\n"
    "  r += gl * (pow(saturate(dot(n, normalize(L + V))), 48) * 0.9 * lit * rutSun.w + pow(1 - nv, 4) * 0.35);\n"
    /* (never a drawn line: a floor under the shade, and far away, where the slope is thinner than a pixel, less of it) */
    "  r = clamp(r, crisp > 0 ? 0.52 : hay > 0 ? 0.74 : 0.62, 1.12);\n"
    "  r = lerp(1, r, saturate(f * 4) * edge * clamp(1.4 - length(float2(t1.x, t2.x)) * 60, 0.4, 1));\n"
    /* (inside the deformation map's window the ground itself shows the track, nrdeform.h) */
    "  { float2 dw = abs(i.wp.xz - rutWin.xy); r = lerp(r, 1, rutWin.w * saturate((rutWin.z - max(dw.x, dw.y)) / (0.15 * rutWin.z))); }\n"
    "  if (rutPar.x == 5) r = lit; else if (rutPar.x == 6) r = ao; else if (rutPar.x == 7) r = nl1 / max(nl0, 0.05);\n"
    "  else if (rutPar.x == 8) r = 1;\n"
    "  return float4(saturate(clamp(r, 0.4, 2.0) * 0.5).xxx, 1);\n"
    "}\n";

/* the tyres' tread strips (nrtread.c) as a texture array, t16 during the pass; a new strip is uploaded with its mips */
static ID3D11Texture2D *s_trTex;
static ID3D11ShaderResourceView *s_trSrv;
static const unsigned char *s_trUp[TREAD_SLICES];

static int treadBind(void)
{
    int i, m, x, y;
    if (!s_trTex) {
        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof(td));
        td.Width = TREAD_W;
        td.Height = TREAD_H;
        td.MipLevels = 7;
        td.ArraySize = TREAD_SLICES;
        td.Format = DXGI_FORMAT_R8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_trTex)) ||
            FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_trTex, NULL, &s_trSrv)))
            return 0;
        memset((void *)s_trUp, 0, sizeof(s_trUp));
    }
    for (i = 0; i < treadCount(); i++) {
        const unsigned char *h = treadStrip(i);
        static unsigned char lv[TREAD_W * TREAD_H];
        int w = TREAD_W, ht = TREAD_H;
        if (!h || h == s_trUp[i])
            continue;
        memcpy(lv, h, sizeof(lv));
        for (m = 0; m < 7; m++) {
            ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_trTex, (UINT)(i * 7 + m), NULL, lv, (UINT)w, 0);
            w >>= 1, ht >>= 1;
            for (y = 0; y < ht; y++)    /* (2 x 2 averages, in place) */
                for (x = 0; x < w; x++)
                    lv[y * w + x] = (unsigned char)((lv[2 * y * 2 * w + 2 * x] + lv[2 * y * 2 * w + 2 * x + 1] +
                                                     lv[(2 * y + 1) * 2 * w + 2 * x] + lv[(2 * y + 1) * 2 * w + 2 * x + 1] + 2) >> 2);
        }
        s_trUp[i] = h;
    }
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 1, &s_trSrv);
    return 1;
}

static int rutMake(void)
{
    static const D3D11_INPUT_ELEMENT_DESC el[4] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 44, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    D3D11_BUFFER_DESC bd;
    D3D11_BLEND_DESC bl;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    ID3DBlob *vs, *ps;
    int ok;
    if (s_rutState)
        return s_rutState > 0;
    s_rutState = -1;
    vs = compileHlsl(s_rutShader, sizeof(s_rutShader) - 1, "vsrut", "vs_4_0");
    ps = compileHlsl(s_rutShader, sizeof(s_rutShader) - 1, "psrut", "ps_4_0");
    ok = vs && ps &&
         SUCCEEDED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(vs), ID3D10Blob_GetBufferSize(vs),
                                                   NULL, &s_rutVs)) &&
         SUCCEEDED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(ps), ID3D10Blob_GetBufferSize(ps),
                                                  NULL, &s_rutPs)) &&
         SUCCEEDED(ID3D11Device_CreateInputLayout(s_dev, el, 4, ID3D10Blob_GetBufferPointer(vs),
                                                  ID3D10Blob_GetBufferSize(vs), &s_rutLayout));
    if (vs)
        ID3D10Blob_Release(vs);
    if (ps)
        ID3D10Blob_Release(ps);
    if (!ok)
        return 0;
    memset(&bd, 0, sizeof(bd));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.ByteWidth = 160000 * sizeof(RUTVERT);
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_rutVb)))
        return 0;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.ByteWidth = 48;
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_rutCb)))
        return 0;
    memset(&bl, 0, sizeof(bl));     /* modulate 2x: dst x src + src x dst; the alpha kept (SSAO's weights) */
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_DEST_COLOR;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_COLOR;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN |
                                               D3D11_COLOR_WRITE_ENABLE_BLUE;
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthBias = -64;
    rd.SlopeScaledDepthBias = -1.0f;
    rd.DepthClipEnable = TRUE;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bl, &s_rutBlend)) ||
        FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_rutDepth)) ||
        FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_rutRaster)))
        return 0;
    s_rutState = 1;
    return 1;
}

void nrDfxRuts(const RUTVERT *v, int n)
{
    D3D11_MAPPED_SUBRESOURCE m;
    UINT stride = sizeof(RUTVERT), off = 0;
    ID3D11ShaderResourceView *none = NULL;
    float c[12], win[8], bf[4] = {0, 0, 0, 0};
    if (!s_ctx || n < 3 || g_d8.offTarget || g_d8.shPass || !rutMake())
        return;
    if (n > 160000)
        n = 160000;
    flush2D();
    uploadDirty(0);                 /* (the camera's CbView) */
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_rutVb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return;
    memcpy(m.pData, v, (size_t)n * sizeof(RUTVERT));
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_rutVb, 0);
    memcpy(c, g_d8.tdSun, sizeof(g_d8.tdSun));
    c[3] = weatherOvercast() ? 0.3f : weatherNight() ? 0.4f : 1.0f;
    {   /* (test aid RCCARSRE_TDDEBUG: 5 the walls' shadow, 6 the sky's share, 7 the sun's angle, 8 no rut) */
        static float dbg = -1.0f;
        if (dbg < 0.0f) {
            char e[16];
            dbg = platGetEnv("RCCARSRE_TDDEBUG", e, sizeof(e)) ? (float)atof(e) : 0.0f;
        }
        c[4] = dbg;
    }
    c[5] = d8Wetness();             /* (Wetness: the ruts wetter) */
    c[6] = c[7] = c[11] = 0.0f;
    if (nrDfxDeform(win))
        memcpy(&c[8], win, 16);
    uploadCb(s_rutCb, c, sizeof(c));
    ID3D11DeviceContext_IASetInputLayout(s_ctx, s_rutLayout);
    ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &s_rutVb, &stride, &off);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_rutVs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_rutPs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 12, 1, &s_rutCb);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 12, 1, &s_rutCb);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_rutBlend, bf, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_rutDepth, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_rutRaster);
    treadBind();
    ID3D11DeviceContext_Draw(s_ctx, (UINT)n, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 1, &none);
    s_statDraws++;
    afterPass();
}

/* ---- GI ([Lighting] GI): one bounce of the light in screen space ----
 * After the opaque scene (and SSAO): for each pixel, 16 taps on a spiral within 2.5 m of its position (from the
 * depth), the colour seen there weighted by how much it faces the pixel (the receiver's normal from the depth) and by
 * the distance, averaged; added to the pixel tinted by its own hue and less on bright (sunlit) pixels, so the light
 * maps' look stays the base and the shade takes the colour of the lit surfaces next to it. The sky (the far depth)
 * neither gives nor takes. */
static const char s_giShader[] =
    "cbuffer CbGi : register(b12) { float4 giVp; float4 giProj; float4 giPar; };\n"
    "Texture2D<float4> giCol : register(t16);\n"
    "#ifdef DEPTH_MS\n"
    "Texture2DMS<float> giDep : register(t17);\n"
    "float gZ(int2 p) { return giDep.Load(p, 0); }\n"
    "#else\n"
    "Texture2D<float> giDep : register(t17);\n"
    "float gZ(int2 p) { return giDep.Load(int3(p, 0)); }\n"
    "#endif\n"
    "float4 vsgi(uint id : SV_VertexID) : SV_Position {\n"
    "  float2 t = float2((id << 1) & 2, id & 2); return float4(t * float2(2, -2) + float2(-1, 1), 0, 1); }\n"
    "float3 gPos(int2 p) { float z = gZ(p); float ez = giProj.w / min(z - giProj.z, -1e-7);\n"
    "  float2 ndc = float2((p.x + 0.5 - giVp.x) / giVp.z * 2 - 1, 1 - (p.y + 0.5 - giVp.y) / giVp.w * 2);\n"
    "  return float3(ndc.x * ez / giProj.x, ndc.y * ez / giProj.y, ez); }\n"
    /* pass 1, at half the size: the light that falls on the point (a: its distance). The sky's dome is a mesh a few
     * tens of metres away, so the effect fades out before it */
    "float4 psgi(float4 sp : SV_Position) : SV_Target {\n"
    "  int2 px = int2(sp.xy) * 2; float z = gZ(px);\n"
    "  float3 P = gPos(px); if (z >= 0.99999) return float4(0, 0, 0, 1e4);\n"
    "  float fd = saturate((36 - P.z) / 12); if (fd <= 0) return float4(0, 0, 0, P.z);\n"
    "  float3 Px = gPos(px + int2(1, 0)) - P, Py = gPos(px + int2(0, 1)) - P;\n"
    "  float3 N = normalize(cross(Py, Px)); if (dot(N, P) > 0) N = -N;\n"
    /* (the game mirrors x: proj._11 is negative) */
    "  float R = giPar.x, rpx = abs(R * giProj.x * giVp.z * 0.5 / P.z);\n"
    "  rpx = min(rpx, giVp.z * 0.12);\n"
    /* (alpha's top bit: an instance - a car, a creature, a loose thing -, s_fxAo) */
    "  bool self = giCol.Load(int3(px, 0)).a > 0.5;\n"
    "  float3 sum = 0, sumI = 0; float wsum = 0;\n"
    /* (sixteen turns in a 4 x 4 pattern: pass 2's mean, four points wide, takes each once and leaves no trace of it) */
    "  uint2 pq = (uint2)sp.xy & 3; uint xq = pq.x ^ pq.y;\n"
    "  float jit = ((xq & 1) * 8 + (pq.y & 1) * 4 + (xq >> 1) * 2 + (pq.y >> 1)) * 0.39269908;\n"
    "  [unroll] for (int k = 0; k < 16; k++) {\n"
    "    float a = k * 2.39996323 + jit, r = sqrt((k + 0.5) / 16.0) * rpx;\n"
    "    int2 q = px + int2(cos(a) * r, sin(a) * r);\n"
    "    if (q.x < giVp.x || q.y < giVp.y || q.x >= giVp.x + giVp.z || q.y >= giVp.y + giVp.w) continue;\n"
    "    if (gZ(q) >= 0.99999) continue;\n"
    "    float3 d = gPos(q) - P; float l = length(d); if (l < 0.02 || l > R) continue;\n"
    "    float w = saturate(dot(N, d / l)) * (1 - l / R);\n"
    /* (a small thing does not light its surroundings as a canyon wall does: the share of the samples it really covers,
     * a reach of 0.8 m, half its colour; next to nothing on itself or on another such thing) */
    "    float4 c = giCol.Load(int3(q, 0)); wsum += 1;\n"
    "    if (c.a > 0.5) { float t = saturate(1 - l / 0.8);\n"
    "      sumI += lerp(dot(c.rgb, float3(0.3, 0.59, 0.11)).xxx, c.rgb, 0.5) * saturate(dot(N, d / l)) * t * t * (self ? 0.08 : 0.5); }\n"
    "    else sum += c.rgb * w;\n"
    "  }\n"
    "  return float4(wsum > 0 ? (sum / wsum + sumI / 16) * giPar.y * fd : 0, P.z);\n"
    "}\n"
    /* pass 2: the mean of the points at the same distance over 4 x 4, its window sliding smoothly (no steps of 2 pixels), on the surface's own colour (bright, sunlit pixels
     * take less) */
    "Texture2D<float4> giHalf : register(t18);\n"
    "float4 psgi2(float4 sp : SV_Position) : SV_Target {\n"
    "  int2 px = int2(sp.xy), h = px / 2; if (gZ(px) >= 0.99999) return 0;\n"
    "  float ez = gPos(px).z; float4 s = 0;\n"
    "  [unroll] for (int y = -2; y <= 2; y++) [unroll] for (int x = -2; x <= 2; x++) {\n"
    "    float4 g = giHalf.Load(int3(h + int2(x, y), 0));\n"
    "    float2 e = saturate(2.5 - abs(float2(px) * 0.5 - float2(h + int2(x, y))));\n"
    "    float w = saturate(1 - abs(g.a - ez) / (0.03 * ez + 0.02)) * e.x * e.y; s += float4(g.rgb * w, w);\n"
    "  }\n"
    "  if (s.a <= 0.01) return 0;\n"
    "  float3 b = s.rgb / s.a, c = giCol.Load(int3(px, 0)).rgb;\n"
    "  if (giPar.z == 1) return float4(b, 0);\n"      /* (RCCARSRE_GIDEBUG=1: the bounce alone, added) */
    /* (its colour kept clear, never brighter than a soft cap; the pixel's own colour with most of its shade taken out) */
    "  b = max(lerp(dot(b, float3(0.3, 0.59, 0.11)).xxx, b, 1.35), 0); b /= 1 + max(b.r, max(b.g, b.b)) * 0.9;\n"
    "  float m = max(max(c.r, c.g), c.b) * 0.7 + 0.14, lum = dot(c, float3(0.3, 0.59, 0.11));\n"
    "  return float4(b * (c / m) * (1 - 0.8 * smoothstep(0.25, 0.75, lum)) * 0.75, 0);\n"
    "}\n";

static ID3D11VertexShader *s_giVs;
static ID3D11PixelShader *s_giPs, *s_giPs2;
static ID3D11Buffer *s_giCb;
static ID3D11BlendState *s_giBlend;
static ID3D11DepthStencilState *s_giDepthSt;
static ID3D11RasterizerState *s_giRaster;
static ID3D11Texture2D *s_giColor, *s_giHalf;
static ID3D11ShaderResourceView *s_giColorSrv, *s_giHalfSrv;
static ID3D11RenderTargetView *s_giHalfRtv;
static int s_giState;

static int giMake(void)
{
    D3D11_BUFFER_DESC bd;
    D3D11_BLEND_DESC bl;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_TEXTURE2D_DESC td;
    if (s_giState)
        return s_giState > 0;
    s_giState = -1;
    if (!s_dfDepth && !dfDepthMake())
        return 0;
    if (!(s_giVs = (ID3D11VertexShader *)passShader(s_giShader, "vsgi", "vs_4_0", 0)) ||
        !(s_giPs = (ID3D11PixelShader *)passShader(s_giShader, "psgi", "ps_4_1", s_samples > 1)) ||
        !(s_giPs2 = (ID3D11PixelShader *)passShader(s_giShader, "psgi2", "ps_4_1", s_samples > 1)))
        return 0;
    memset(&bd, 0, sizeof(bd));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.ByteWidth = 48;
    memset(&bl, 0, sizeof(bl));     /* added to the colour; the alpha (SSAO's weights) kept */
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN |
                                               D3D11_COLOR_WRITE_ENABLE_BLUE;
    memset(&dd, 0, sizeof(dd));
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)s_width;
    td.Height = (UINT)s_height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;   /* (a resolve needs the second) */
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_giCb)) ||
        FAILED(ID3D11Device_CreateBlendState(s_dev, &bl, &s_giBlend)) ||
        FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_giDepthSt)) ||
        FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_giRaster)) ||
        FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_giColor)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_giColor, NULL, &s_giColorSrv)))
        return 0;
    td.Width = (UINT)((s_width + 1) / 2);
    td.Height = (UINT)((s_height + 1) / 2);
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_giHalf)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_giHalf, NULL, &s_giHalfSrv)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_giHalf, NULL, &s_giHalfRtv)))
        return 0;
    s_giState = 1;
    logMsg("native: GI pass ready (%ix%i, depth %s)", s_width, s_height, s_samples > 1 ? "multisampled" : "single");
    return 1;
}

static void giRelease(void)
{
    RELEASE(s_giVs, ID3D11VertexShader);
    RELEASE(s_giPs, ID3D11PixelShader);
    RELEASE(s_giPs2, ID3D11PixelShader);
    RELEASE(s_giHalfRtv, ID3D11RenderTargetView);
    RELEASE(s_giHalfSrv, ID3D11ShaderResourceView);
    RELEASE(s_giHalf, ID3D11Texture2D);
    RELEASE(s_giCb, ID3D11Buffer);
    RELEASE(s_giBlend, ID3D11BlendState);
    RELEASE(s_giDepthSt, ID3D11DepthStencilState);
    RELEASE(s_giRaster, ID3D11RasterizerState);
    RELEASE(s_giColorSrv, ID3D11ShaderResourceView);
    RELEASE(s_giColor, ID3D11Texture2D);
    s_giState = 0;
}

static void wetKeep(void);
static void dmUpdate(void);
static void dmRelease(void);
static void dmFrameBind(void);


static void giApply(void)
{
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL}, *srv[2];
    D3D11_VIEWPORT vp;
    float c[12], bf[4] = {0, 0, 0, 0};
    if (!s_ctx || g_d8.offTarget || g_d8.shPass || s_view.proj[11] == 0.0f || !s_vpW || !s_vpH || !giMake())
        return;
    flush2D();
    if (!copyFrame(s_giColor))
        return;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 21, 1, none);
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_dfDepth, (ID3D11Resource *)s_depth);
    c[0] = (float)s_vpX, c[1] = (float)s_vpY, c[2] = (float)s_vpW, c[3] = (float)s_vpH;
    c[4] = s_view.proj[0], c[5] = s_view.proj[5], c[6] = s_view.proj[10], c[7] = s_view.proj[14];
    c[8] = 3.0f;                    /* (the bounce's reach, m) */
    c[9] = 6.5f;                   /* (its strength) */
    {
        static float dbg = -1.0f;   /* (a test aid, default off) */
        char e[16];
        if (dbg < 0.0f)
            dbg = platGetEnv("RCCARSRE_GIDEBUG", e, sizeof(e)) ? (float)atof(e) : 0.0f;
        c[10] = dbg, c[11] = 0.0f;
    }
    uploadCb(s_giCb, c, sizeof(c));
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_giVs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_giPs, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 12, 1, &s_giCb);
    srv[0] = s_giColorSrv, srv[1] = s_dfDepthSrv;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 2, srv);
    ID3D11DeviceContext_RSSetState(s_ctx, s_giRaster);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_giDepthSt, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, NULL, bf, 0xffffffffu);
    vp.TopLeftX = (float)(s_vpX / 2), vp.TopLeftY = (float)(s_vpY / 2);
    vp.Width = (float)((s_vpW + 1) / 2), vp.Height = (float)((s_vpH + 1) / 2);
    vp.MinDepth = 0.0f, vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 18, 1, none);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_giHalfRtv, NULL);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    bindTargets();
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 18, 1, &s_giHalfSrv);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_giPs2, NULL, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_giBlend, bf, 0xffffffffu);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, none);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 21, 1, &s_dfDepthSrv);
    afterPass();
}

void nrDfxOpaqueDone(void)
{
    if (g_d8.aoPhase) {             /* (GI without SSAO: the alpha's code ends with the opaque scene) */
        flush2D();
        g_d8.aoPhase = 0;
        s_fxDirty = 1;
    }
    dmUpdate();                     /* (DepthTracks: the deformation map, nrdeform.h) */
    wetKeep();
    if (g_modern.gi)
        giApply();
    /* (the other agents' passes after the opaque scene may hook here) */
}

/* ---- Wetness: what a wet surface mirrors is the frame before (its opaque scene with the sky, and its depth) ---- */

static ID3D11Texture2D *s_wrColor, *s_wrDepth;
static ID3D11ShaderResourceView *s_wrColorSrv, *s_wrDepthSrv;
static float s_wrView[16], s_wrProj[4], s_wrVp[4];
static int s_wrState, s_wrFilled, s_wrBound;

static int wetMake(void)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    if (s_wrState)
        return s_wrState > 0;
    s_wrState = -1;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)s_width;
    td.Height = (UINT)s_height;
    td.MipLevels = 6;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_wrColor)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_wrColor, NULL, &s_wrColorSrv)))
        return 0;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R24G8_TYPELESS;
    td.SampleDesc.Count = (UINT)s_samples;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.MiscFlags = 0;
    memset(&sv, 0, sizeof(sv));
    sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    if (s_samples > 1)
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
    else {
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
    }
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_wrDepth)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_wrDepth, &sv, &s_wrDepthSrv)))
        return 0;
    s_wrState = 1;
    return 1;
}

static void wetRelease(void)
{
    RELEASE(s_wrColorSrv, ID3D11ShaderResourceView);
    RELEASE(s_wrDepthSrv, ID3D11ShaderResourceView);
    RELEASE(s_wrColor, ID3D11Texture2D);
    RELEASE(s_wrDepth, ID3D11Texture2D);
    s_wrState = s_wrFilled = s_wrBound = 0;
}

/* the frame's opaque scene kept for the next frame's wet surfaces */
static void wetKeep(void)
{
    ID3D11ShaderResourceView *none[2] = {NULL, NULL};
    ID3D11Texture2D *back = NULL;
    if (!s_ctx || g_d8.offTarget || g_d8.shPass || s_view.proj[11] == 0.0f || !s_vpW || !s_vpH)
        return;
    if (s_wrBound) {
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 2, none);
        s_wrBound = 0;
        s_fxDirty = 1;
    }
    if (!(g_modern.wetness && g_modern.materials && d8Wetness() > 0.0f)) {
        s_wrFilled = 0;
        return;
    }
    if (!wetMake())
        return;
    flush2D();
    if (s_scene && s_samples > 1)
        ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)s_wrColor, 0, (ID3D11Resource *)s_scene, 0,
                                               DXGI_FORMAT_B8G8R8A8_UNORM);
    else if (s_scene)
        ID3D11DeviceContext_CopySubresourceRegion(s_ctx, (ID3D11Resource *)s_wrColor, 0, 0, 0, 0,
                                                  (ID3D11Resource *)s_scene, 0, NULL);
    else {
        if (FAILED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
            return;
        ID3D11DeviceContext_CopySubresourceRegion(s_ctx, (ID3D11Resource *)s_wrColor, 0, 0, 0, 0,
                                                  (ID3D11Resource *)back, 0, NULL);
        ID3D11Texture2D_Release(back);
    }
    ID3D11DeviceContext_GenerateMips(s_ctx, s_wrColorSrv);
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_wrDepth, (ID3D11Resource *)s_depth);
    memcpy(s_wrView, s_view.view, sizeof(s_wrView));
    s_wrProj[0] = s_view.proj[0], s_wrProj[1] = s_view.proj[5], s_wrProj[2] = s_view.proj[10], s_wrProj[3] = s_view.proj[14];
    s_wrVp[0] = (float)s_vpX, s_wrVp[1] = (float)s_vpY, s_wrVp[2] = (float)s_vpW, s_wrVp[3] = (float)s_vpH;
    s_wrFilled = 1;
}

/* the kept frame's camera for CbDfx; 0: none is bound */
int nrDfxWetView(float *view, float *proj, float *vp)
{
    if (!s_wrBound)
        return 0;
    memcpy(view, s_wrView, sizeof(s_wrView));
    memcpy(proj, s_wrProj, sizeof(s_wrProj));
    memcpy(vp, s_wrVp, sizeof(s_wrVp));
    return 1;
}

/* ---- life cycle ---- */

static void dfxInit(void)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SAMPLER_DESC sd;
    if (s_cbDfx)
        return;
    memset(&bd, 0, sizeof(bd));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.ByteWidth = (sizeof(NRDFXC) + 15) & ~15u;
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_cbDfx)))
        s_cbDfx = NULL;
    s_dfxCValid = 0;
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_ANISOTROPIC;
    sd.MaxAnisotropy = 8;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(ID3D11Device_CreateSamplerState(s_dev, &sd, &s_dfSmp)))
        s_dfSmp = NULL;
    /* (the detail layers, dtlMake: a worker's, nrd3d11.c fxWarm) */
    if (g_modern.depthParticles && !dfDepthMake())
        logErr("native: no depth copy for the soft particles");
}

static void dfxRelease(void)
{
    dmRelease();
    RELEASE(s_cbDfx, ID3D11Buffer);
    RELEASE(s_dfSmp, ID3D11SamplerState);
    RELEASE(s_dtlSrv, ID3D11ShaderResourceView);
    RELEASE(s_dtlTex, ID3D11Texture2D);
    RELEASE(s_dfDepthSrv, ID3D11ShaderResourceView);
    RELEASE(s_dfDepth, ID3D11Texture2D);
    RELEASE(s_rutVb, ID3D11Buffer);
    RELEASE(s_rutCb, ID3D11Buffer);
    RELEASE(s_rutVs, ID3D11VertexShader);
    RELEASE(s_rutPs, ID3D11PixelShader);
    RELEASE(s_rutLayout, ID3D11InputLayout);
    RELEASE(s_rutBlend, ID3D11BlendState);
    RELEASE(s_rutDepth, ID3D11DepthStencilState);
    RELEASE(s_rutRaster, ID3D11RasterizerState);
    RELEASE(s_trSrv, ID3D11ShaderResourceView);
    RELEASE(s_trTex, ID3D11Texture2D);
    s_rutState = 0;
    s_dfDepthValid = 0;
    giRelease();
    wetRelease();
}

/* a frame begins: CbDfx b11, the detail layers t19, the depth copy t21 (a stale one until the first copy) and the
 * sampler s8 for the pixel shaders */
static void dfxFrameBind(void)
{
    if (s_cbDfx)
        ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 11, 1, &s_cbDfx);
    if (s_dtlSrv)
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 19, 1, &s_dtlSrv);
    if (s_dfDepthSrv)
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 21, 1, &s_dfDepthSrv);
    if (s_dfSmp)
        ID3D11DeviceContext_PSSetSamplers(s_ctx, 8, 1, &s_dfSmp);
    dmFrameBind();
    if (s_wrFilled) {               /* (Wetness: until this frame's opaque scene is done) */
        ID3D11ShaderResourceView *srv[2];
        srv[0] = s_wrColorSrv, srv[1] = s_wrDepthSrv;
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 2, srv);
        s_wrBound = 1;
    }
}
