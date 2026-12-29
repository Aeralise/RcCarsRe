/* the native renderer (RC_NATIVE_RENDER), [Surfaces] DepthGrids=1: lattices, wire fences, barbed wire, railings, grates with real
 * thickness (2026-12-29, the user: "the white lattice of the jetty on the pier, and the fences' metal mesh ... much more
 * 3D"). New code, not in the original game: there each is one flat picture with holes, blended or alpha tested.
 *  - What is a grid: a texture property, `grid = slats | wire | bars` in the mods' materials.ini and s_own below for the
 *    game's own textures (names and numbers only).
 *  - At the upload of such a texture its mask (the alpha, or bright / dark texels of a painted lattice) becomes a
 *    signed distance field (texels to the nearest edge, + inside; beside it half the width of the slat or wire there),
 *    up to 4 times finer than the picture, wrapping as the wall does.
 *  - The pixel shader follows the view ray through a slab around the face, as thick as the real thing: a slat has a flat
 *    front, bevelled edges and side walls, a wire is round (its height over the plane from the distance and the width).
 *    The distance field gives the steps (few are needed) and sharp, smoothed edges close up. The hit's colour is the
 *    picture's there, times a relief of the normal in the sun, a shade in the depth, a glint on wires. Everything after
 *    it (light map, shadow, lamps, snow, wetness, fog) runs as before on that colour.
 *  - The slab lies around the face, so both sides show the same thing. From GRID_FAR on, and where a wire is thinner
 *    than a pixel, it fades into the plain picture: far away nothing changes, nothing pops.
 *  - Why not extruded outlines: a level can hold 1000 m2 of wire mesh with 3 cm holes, millions of triangles; the marching
 *    costs only the pixels near the camera. Patterned shadows later need neither: the mask alone does it.
 * Not changed: collision, the draw order, the realtime shadows of these faces. */
#ifdef RC_NATIVE_RENDER
#define COBJMACROS
#include <d3d11.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "modern.h"
#include "tex.h"
#include "material.h"
#include "d3d8emu.h"
#include "d8be.h"
#include "nwin.h"
#include "ngrid.h"
#include "njobs.h"

#define GRID_FAR 9.0f               /* no thickness beyond (m); full up to 55 % of it */
#define GRID_MAX 96
#define FIELD_MAX 1024

enum { G_NONE, G_SLATS, G_WIRE, G_BARS };
enum { M_ALPHA, M_LIGHT, M_DARK };

typedef struct GDEF {
    char pat[64];
    int kind, mask;
    float thick;                    /* metres; 0: from its own width */
    float level;                    /* the mask's threshold 0 .. 1 */
} GDEF;

static const GDEF s_own[] = {
    {"trellis", G_SLATS, M_ALPHA, 0.0f, 0.5f},              /* beach_1, beach_2: the white lattice of the pier's houses */
    {"wood_red_trellis", G_SLATS, M_LIGHT, 0.0f, 0.55f},    /* ... painted on the red / blue boards */
    {"wood_blue_trellis", G_SLATS, M_LIGHT, 0.0f, 0.62f},
    {"met_net", G_WIRE, M_ALPHA, 0.0f, 0.5f},               /* beach_4, country_4, urban_1, urban_2: the wire mesh fences */
    {"wire1", G_WIRE, M_ALPHA, 0.0f, 0.4f},                 /* beach_4, country_4, urban_2: barbed wire */
    {"net_1", G_WIRE, M_ALPHA, 0.0f, 0.5f},                 /* country_3: fishing nets */
};

static GDEF s_mod[GRID_MAX];
static int s_nMod;

typedef struct GRID {
    const D8TEXTURE *hw;
    GDEF d;
    int w, h, up;                   /* the field's size, its texels per picture texel */
    float half;                     /* half the usual width of a slat / wire (field texels) */
    float *f;                       /* w x h pairs until the texture is made */
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *srv;
    int failed;
} GRID;
static GRID s_g[GRID_MAX];
static int s_n;

/* ---- the keys ---- */

void ngridReset(void)
{
    s_nMod = 0;
}

int ngridKey(const char *mod, const char *pat, const char *key, const char *val)
{
    static const char *const kinds[] = {"none", "slats", "wire", "bars"}, *const masks[] = {"alpha", "light", "dark"};
    GDEF *d;
    int i;
    if (_strnicmp(key, "grid", 4))
        return 0;
    d = s_nMod && !strcmp(s_mod[s_nMod - 1].pat, pat) ? &s_mod[s_nMod - 1] : NULL;
    if (!d) {
        if (s_nMod >= GRID_MAX) {
            logMsg("materials: %s: [%s] more than %i grids", mod, pat, GRID_MAX);
            return 1;
        }
        d = &s_mod[s_nMod++];
        memset(d, 0, sizeof(*d));
        strncpy(d->pat, pat, sizeof(d->pat) - 1);
        d->level = 0.5f;
    }
    if (!_stricmp(key, "grid")) {
        for (i = 0; i < 4 && _stricmp(val, kinds[i]); i++)
            ;
        if (i == 4)
            logMsg("materials: %s: [%s] grid=%s: slats, wire, bars or none", mod, pat, val);
        else
            d->kind = i;
    } else if (!_stricmp(key, "gridMask")) {
        for (i = 0; i < 3 && _stricmp(val, masks[i]); i++)
            ;
        if (i == 3)
            logMsg("materials: %s: [%s] gridMask=%s: alpha, light or dark", mod, pat, val);
        else
            d->mask = i;
    } else if (!_stricmp(key, "gridThickness")) {
        d->thick = (float)atof(val);
        d->thick = d->thick < 0.0f ? 0.0f : d->thick > 0.2f ? 0.2f : d->thick;
    } else if (!_stricmp(key, "gridLevel")) {
        d->level = (float)atof(val);
        d->level = d->level < 0.02f ? 0.02f : d->level > 0.98f ? 0.98f : d->level;
    } else
        return 0;
    return 1;
}

static const GDEF *defOf(const char *name)
{
    int i;
    for (i = 0; i < s_nMod; i++)
        if (matGlob(s_mod[i].pat, name))
            return s_mod[i].kind ? &s_mod[i] : NULL;
    for (i = 0; i < (int)(sizeof(s_own) / sizeof(s_own[0])); i++)
        if (matGlob(s_own[i].pat, name))
            return &s_own[i];
    return NULL;
}

/* ---- the distance field ---- */

/* one line of the squared distance transform (the lower envelope of parabolas), n values of f (0 or big) in place */
static void edtLine(float *f, int n, float *d, int *v, float *z)
{
    int q, k = 0;
    v[0] = 0;
    z[0] = -1e20f, z[1] = 1e20f;
    for (q = 1; q < n; q++) {
        float s;
        for (;;) {
            int p = v[k];
            s = ((f[q] + (float)q * q) - (f[p] + (float)p * p)) / (float)(2 * q - 2 * p);
            if (s > z[k] || k == 0)
                break;
            k--;
        }
        if (s <= z[k] && k == 0) {
            v[0] = q;
            z[1] = 1e20f;
            continue;
        }
        k++;
        v[k] = q;
        z[k] = s;
        z[k + 1] = 1e20f;
    }
    for (q = 0, k = 0; q < n; q++) {
        while (z[k + 1] < (float)q)
            k++;
        d[q] = (float)(q - v[k]) * (float)(q - v[k]) + f[v[k]];
    }
    memcpy(f, d, (size_t)n * sizeof(float));
}

/* the distance (texels) of every texel to the nearest one with in[] == what; the picture repeats (PAD texels round it) */
#define PAD 64
static float *distTo(const unsigned char *in, int w, int h, int what)
{
    int W = w + 2 * PAD, H = h + 2 * PAD, m = W > H ? W : H, x, y;
    float *g = (float *)malloc((size_t)W * H * sizeof(float)), *line = (float *)malloc((size_t)m * sizeof(float));
    float *d = (float *)malloc((size_t)m * sizeof(float)), *z = (float *)malloc((size_t)(m + 1) * sizeof(float));
    int *v = (int *)malloc((size_t)m * sizeof(int));
    float *out = (float *)malloc((size_t)w * h * sizeof(float));
    if (g && line && d && z && v && out) {
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++)
                g[(size_t)y * W + x] = in[(size_t)(((y - PAD) % h + h) % h) * w + ((x - PAD) % w + w) % w] == what ? 0.0f : 1e8f;
        for (x = 0; x < W; x++) {
            for (y = 0; y < H; y++)
                line[y] = g[(size_t)y * W + x];
            edtLine(line, H, d, v, z);
            for (y = 0; y < H; y++)
                g[(size_t)y * W + x] = line[y];
        }
        for (y = 0; y < H; y++)
            edtLine(g + (size_t)y * W, W, d, v, z);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                float q = sqrtf(g[(size_t)(y + PAD) * W + x + PAD]);
                out[(size_t)y * w + x] = q > (float)PAD ? (float)PAD : q;
            }
    } else {
        free(out);
        out = NULL;
    }
    free(g), free(line), free(d), free(z), free(v);
    return out;
}

static float maskAt(const unsigned char *p, int mask)
{
    float l;
    if (mask == M_ALPHA)
        return p[3] / 255.0f;
    l = (0.114f * p[0] + 0.587f * p[1] + 0.299f * p[2]) / 255.0f;
    return mask == M_LIGHT ? l : 1.0f - l;
}

/* a wrapping box blur of radius r, both ways */
static void blur(float *a, int w, int h, int r)
{
    float *t = (float *)malloc((size_t)w * h * sizeof(float));
    int x, y, k;
    if (!t || r < 1) {
        free(t);
        return;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            float s = 0.0f;
            for (k = -r; k <= r; k++)
                s += a[(size_t)y * w + (x + k + w * 8) % w];
            t[(size_t)y * w + x] = s / (float)(2 * r + 1);
        }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            float s = 0.0f;
            for (k = -r; k <= r; k++)
                s += t[(size_t)((y + k + h * 8) % h) * w + x];
            a[(size_t)y * w + x] = s / (float)(2 * r + 1);
        }
    free(t);
}

static int floatCmp(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

static int fieldMake(GRID *g, const unsigned char *bgra, int w0, int h0)
{
    int up = 1, w, h, x, y, k, n = 0, r;
    float *m, *in = NULL, *ou = NULL, *wd = NULL, *so = NULL;
    unsigned char *b = NULL;
    int ok = 0;
    while (up < 4 && w0 * up * 2 <= FIELD_MAX && h0 * up * 2 <= FIELD_MAX && (w0 < h0 ? w0 : h0) * up < 512)
        up *= 2;
    w = w0 * up, h = h0 * up;
    m = (float *)malloc((size_t)w * h * sizeof(float));
    b = (unsigned char *)malloc((size_t)w * h);
    if (!m || !b)
        goto done;
    for (y = 0; y < h; y++)         /* the mask, finer */
        for (x = 0; x < w; x++) {
            float fx = ((float)x + 0.5f) / (float)up - 0.5f, fy = ((float)y + 0.5f) / (float)up - 0.5f;
            int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
            float ax = fx - (float)x0, ay = fy - (float)y0;
            int xa = (x0 + w0) % w0, xb = (x0 + 1 + w0) % w0, ya = (y0 + h0) % h0, yb = (y0 + 1 + h0) % h0;
            m[(size_t)y * w + x] =
                (1 - ay) * ((1 - ax) * maskAt(&bgra[((size_t)ya * w0 + xa) * 4], g->d.mask) + ax * maskAt(&bgra[((size_t)ya * w0 + xb) * 4], g->d.mask)) +
                ay * ((1 - ax) * maskAt(&bgra[((size_t)yb * w0 + xa) * 4], g->d.mask) + ax * maskAt(&bgra[((size_t)yb * w0 + xb) * 4], g->d.mask));
        }
    blur(m, w, h, up / 2 + (g->d.mask != M_ALPHA));
    for (k = 0; k < w * h; k++)
        b[k] = m[k] >= g->d.level, n += b[k];
    if (n < w * h / 100 || n > w * h - w * h / 100)
        goto done;                  /* (no holes, or nothing but holes) */
    in = distTo(b, w, h, 0), ou = distTo(b, w, h, 1);
    wd = (float *)malloc((size_t)w * h * sizeof(float));
    so = (float *)malloc((size_t)n * sizeof(float));
    g->f = (float *)malloc((size_t)w * h * 2 * sizeof(float));
    if (!in || !ou || !wd || !so || !g->f)
        goto done;
    /* half the width where a texel is: the largest inner distance within its own distance's reach, passed on from
     * the middle line outwards (rounds of a maximum of the four neighbours among the solid texels) */
    memcpy(wd, in, (size_t)w * h * sizeof(float));
    for (r = 0, k = 1; r < 160 && k; r++) {
        float *t = m;
        int changed = 0;
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                size_t o = (size_t)y * w + x;
                float v = wd[o];
                int xa = (x + w - 1) % w, xb = (x + 1) % w;
                size_t ya = (size_t)((y + h - 1) % h) * w, yc = (size_t)y * w, yb = (size_t)((y + 1) % h) * w;
                if (b[o]) {
                    float q[4];
                    q[0] = wd[ya + x], q[1] = wd[yb + x], q[2] = wd[yc + xa], q[3] = wd[yc + xb];
                    for (k = 0; k < 4; k++)     /* (only from a texel as near to the middle or nearer) */
                        if (q[k] > v && in[k == 0 ? ya + x : k == 1 ? yb + x : k == 2 ? yc + xa : yc + xb] >= in[o])
                            v = q[k];
                    changed |= v > wd[o];
                } else if (ou[o] < (float)PAD) {    /* (a hole: the width of the nearest slat, handed outwards) */
                    size_t q[4];
                    float near1 = ou[o];
                    q[0] = ya + x, q[1] = yb + x, q[2] = yc + xa, q[3] = yc + xb;
                    for (k = 0; k < 4; k++)
                        if (ou[q[k]] < near1)
                            near1 = ou[q[k]], v = wd[q[k]];
                    changed |= v != wd[o];
                }
                t[o] = v;
            }
        memcpy(wd, t, (size_t)w * h * sizeof(float));
        k = changed;
    }
    for (k = 0, n = 0; k < w * h; k++)
        if (b[k])
            so[n++] = wd[k];
    qsort(so, (size_t)n, sizeof(float), floatCmp);
    g->half = so[n / 2] < 1.0f ? 1.0f : so[n / 2];
    blur(wd, w, h, 1);
    for (k = 0; k < w * h; k++)
        m[k] = b[k] ? in[k] - 0.5f : 0.5f - ou[k];
    blur(m, w, h, 1);
    for (k = 0; k < w * h; k++)
        g->f[k * 2] = m[k], g->f[k * 2 + 1] = wd[k];
    g->w = w, g->h = h, g->up = up;
    ok = 1;
done:
    free(m), free(b), free(in), free(ou), free(wd), free(so);
    if (!ok) {
        free(g->f);
        g->f = NULL;
    }
    return ok;
}

/* the fields made by the workers (0.1 .. 0.4 s each, 2026-12-29), taken over in the order of their textures by the first who
 * looks a grid up */
typedef struct GJOB {
    struct GJOB *next;
    volatile long done;
    GRID g;
    unsigned char *bgra;
    int w, h, ok;
    char name[0x40];
} GJOB;
static GJOB *s_jobs, **s_jobEnd = &s_jobs;
static int s_nJobs;
static NJGROUP s_jobGroup;

static void gridAdded(GRID *g, const char *name, int ok)
{
    if (!ok) {
        logMsg("DepthGrids: %s has no holes to be seen: it stays flat", name);
        return;
    }
    s_g[s_n++] = *g;
    logMsg("DepthGrids: %s: %s, field %i x %i, half width %.1f of its texels", name,
           g->d.kind == G_SLATS ? "slats" : g->d.kind == G_WIRE ? "wire" : "bars", g->w, g->h, (double)g->half);
}

static void gridJob(void *arg)
{
    GJOB *j = (GJOB *)arg;
    j->ok = fieldMake(&j->g, j->bgra, j->w, j->h);
    free(j->bgra);
    InterlockedExchange(&j->done, 1);
}

static void gridJoin(void)
{
    GJOB *j;
    if (!s_jobs)
        return;
    njobsWait(&s_jobGroup);
    while ((j = s_jobs) != NULL) {
        s_jobs = j->next;
        if (j->done)
            gridAdded(&j->g, j->name, j->ok);
        else
            free(j->bgra);          /* (dropped at the exit, njobsStop) */
        free(j);
    }
    s_jobEnd = &s_jobs;
    s_nJobs = 0;
}

int ngridPending(void)
{
    const GJOB *j;
    int n = 0;
    for (j = s_jobs; j; j = j->next)
        n += !j->done;
    return n;
}

void ngridTexUpload(const TEXTURE *t, D8TEXTURE *hw, const unsigned char *bgra, int w, int h)
{
    const GDEF *d;
    GRID g;
    GJOB *j;
    if (!g_modern.depthGrids || !t || !hw || !bgra || !texIsModel(t) || (t->state & (0x10 | TEXS_CUBE)) || w < 8 || h < 8)
        return;
    {
        MATDEF md;
        matFind("grid", 0, &md);    /* (reads the mods' materials.ini when it is not read yet) */
    }
    if (!(d = defOf(t->name)) || s_n + s_nJobs >= GRID_MAX)
        return;
    memset(&g, 0, sizeof(g));
    g.hw = hw;
    g.d = *d;
    if (g_modern.texThreads != 1 && (j = (GJOB *)calloc(1, sizeof(GJOB))) != NULL) {
        if ((j->bgra = (unsigned char *)malloc((size_t)w * h * 4)) != NULL) {
            memcpy(j->bgra, bgra, (size_t)w * h * 4);
            j->g = g, j->w = w, j->h = h;
            strncpy(j->name, t->name, sizeof(j->name) - 1);
            *s_jobEnd = j, s_jobEnd = &j->next;
            s_nJobs++;
            njobsPush(NJ_HIGH, &s_jobGroup, gridJob, j);
            return;
        }
        free(j);
    }
    gridJoin();
    gridAdded(&g, t->name, fieldMake(&g, bgra, w, h));
}

static void gridFree(GRID *g)
{
    free(g->f);
    if (g->srv)
        ID3D11ShaderResourceView_Release(g->srv);
    if (g->tex)
        ID3D11Texture2D_Release(g->tex);
    memset(g, 0, sizeof(*g));
}

void ngridTexGone(const D8TEXTURE *hw)
{
    int i;
    gridJoin();
    for (i = 0; i < s_n; i++)
        if (s_g[i].hw == hw) {
            gridFree(&s_g[i]);
            s_g[i] = s_g[--s_n];
            memset(&s_g[s_n], 0, sizeof(s_g[s_n]));
            return;
        }
}

/* ---- the draw ---- */

typedef struct CBGRID {             /* cbuffer CbGrid b13 */
    float a[4];                     /* kind, thickness (m), half width (field texels), the far distance (m) */
    float b[4];                     /* the field's size, 1: painted on a solid wall, field texels per picture texel */
    float sun[4];                   /* to the sun (world); w: 0 at night */
} CBGRID;

static ID3D11Buffer *s_cb;
static ID3D11SamplerState *s_smp;
static CBGRID s_up;
static int s_upSet;

static GRID *gridOf(const D8TEXTURE *t)
{
    int i;
    if (s_jobs)
        gridJoin();
    for (i = 0; i < s_n; i++)
        if (s_g[i].hw == t)
            return &s_g[i];
    return NULL;
}

int ngridFx(const D8TEXTURE *t)
{
    const GRID *g = t && (s_n || s_jobs) ? gridOf(t) : NULL;
    return g && !g->failed;
}

/* a float (|x| < 65504) as a half: 16 bit fields filter at full speed */
static unsigned short halfOf(float x)
{
    union { float f; unsigned u; } v;
    int e;
    v.f = x;
    e = (int)(v.u >> 23 & 255) - 112;
    if (e <= 0)
        return 0;
    return (unsigned short)((v.u >> 16 & 0x8000) | (unsigned)e << 10 | (v.u >> 13 & 0x3ff));
}

static int fieldTexture(ID3D11Device *dev, GRID *g)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA sd[12];
    float *lv[12];
    int n = 0, w = g->w, h = g->h, i, x, y, ok = 0;
    memset(lv, 0, sizeof(lv));
    memset(sd, 0, sizeof(sd));
    lv[0] = g->f;
    for (n = 1; n < 12 && w >= 16 && h >= 16; n++) {
        int W = w / 2, H = h / 2;
        const float *s = lv[n - 1];
        if (!(lv[n] = (float *)malloc((size_t)W * H * 2 * sizeof(float))))
            break;
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++)
                for (i = 0; i < 2; i++)
                    lv[n][((size_t)y * W + x) * 2 + i] =
                        0.25f * (s[((size_t)y * 2 * w + x * 2) * 2 + i] + s[((size_t)y * 2 * w + x * 2 + 1) * 2 + i] +
                                 s[((size_t)(y * 2 + 1) * w + x * 2) * 2 + i] + s[((size_t)(y * 2 + 1) * w + x * 2 + 1) * 2 + i]);
        w = W, h = H;
    }
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)g->w, td.Height = (UINT)g->h, td.MipLevels = (UINT)n, td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16G16_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    for (i = 0; i < n; i++) {       /* (in place: the halves are shorter) */
        size_t m = (size_t)(g->w >> i) * (g->h >> i) * 2, j;
        for (j = 0; j < m; j++) {
            float f;
            unsigned short v;
            memcpy(&f, (char *)lv[i] + j * 4, 4);
            v = halfOf(f);
            memcpy((char *)lv[i] + j * 2, &v, 2);
        }
        sd[i].pSysMem = lv[i], sd[i].SysMemPitch = (UINT)((g->w >> i) * 4);
    }
    ok = SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &td, sd, &g->tex)) &&
         SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g->tex, NULL, &g->srv));
    for (i = 1; i < n; i++)
        free(lv[i]);
    free(g->f);
    g->f = NULL;
    if (!ok) {
        g->failed = 1;
        logMsg("DepthGrids: a distance field could not be made");
    }
    return ok;
}

void ngridBind(ID3D11Device *dev, ID3D11DeviceContext *ctx, const D8TEXTURE *t)
{
    GRID *g = gridOf(t);
    CBGRID c;
    if (!g || (!g->srv && (g->failed || !fieldTexture(dev, g))))
        return;
    if (!s_cb) {
        D3D11_BUFFER_DESC bd;
        D3D11_SAMPLER_DESC sm;
        memset(&bd, 0, sizeof(bd));
        bd.ByteWidth = sizeof(CBGRID);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        memset(&sm, 0, sizeof(sm));
        sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sm.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &s_cb)))
            return;
        ID3D11Device_CreateSamplerState(dev, &sm, &s_smp);
        s_upSet = 0;
    }
    memset(&c, 0, sizeof(c));
    c.a[0] = (float)g->d.kind, c.a[1] = g->d.thick, c.a[2] = g->half, c.a[3] = GRID_FAR;
    c.b[0] = (float)g->w, c.b[1] = (float)g->h, c.b[2] = g->d.mask == M_ALPHA ? 0.0f : 1.0f, c.b[3] = (float)g->up;
    memcpy(c.sun, g_d8.tdSun, 3 * sizeof(float));
    c.sun[3] = g_d8.nightOn ? 0.0f : 1.0f;
    if (!s_upSet || memcmp(&s_up, &c, sizeof(c))) {
        s_up = c;
        s_upSet = 1;
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_up, 0, 0);
    }
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 13, 1, &s_cb);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 42, 1, &g->srv);
    ID3D11DeviceContext_PSSetSamplers(ctx, 11, 1, &s_smp);
}

void ngridRelease(void)
{
    gridJoin();
    while (s_n)
        gridFree(&s_g[--s_n]);
    if (s_cb)
        ID3D11Buffer_Release(s_cb);
    if (s_smp)
        ID3D11SamplerState_Release(s_smp);
    s_cb = NULL, s_smp = NULL;
    s_upSet = 0;
}

const char g_ngridLib[] =
    "cbuffer CbGrid : register(b13) { float4 grdA, grdB, grdSun; };\n"
    "Texture2D<float2> grdF : register(t42); SamplerState grdS : register(s11);\n"
    "static float g_grd = 0;\n"     /* (how much of the thickness is on: texture depth's own relief gives way to it) */
    /* the distance (field texels) from a point (s: the field there, z: texels behind the face) to the solid */
    "float grdDist(float2 s, float z, float cap, float hz, out float2 ab) {\n"
    "  float r;\n"
    "  if (grdA.x == 2) { r = clamp(s.y, 0.75, cap); ab = float2(max(r - s.x, 0), z * cap / hz); return length(ab) - r; }\n"
    "  r = min(grdA.z * 0.18, hz * 0.6); ab = float2(r - s.x, abs(z) - hz + r);\n"
    "  float d = length(max(ab, 0)) + min(max(ab.x, ab.y), 0) - r;\n"
    "  if (max(ab.x, ab.y) <= 0) ab = ab.x > ab.y ? float2(1, 0) : float2(0, 1);\n"
    "  ab = max(ab, 0); if (z < 0) ab.y = -ab.y; return d;\n"
    "}\n"
    "float4 grdTex(Texture2D tx, SamplerState sm, float2 uv, float3 wp, float3 wv, float3 wn, float4 plain) {\n"
    "  float3 p1 = ddx(wp), p2 = ddy(wp); float2 u1 = ddx(uv), u2 = ddy(uv), sz = grdB.xy;\n"
    "  float dist = length(wv), W0 = grdA.z;\n"
    "  g_grd = saturate((grdA.w - dist) / (grdA.w * 0.45));\n"
    "  [branch] if (g_grd <= 0) return plain;\n"
    /* the face's frame: its normal to the eye, the world's steps along u and v */
    "  float3 V = wv / max(dist, 1e-5), N = cross(p1, p2); float nl = length(N); N = nl > 1e-12 ? N / nl : V;\n"
    "  if (dot(N, V) < 0) N = -N;\n"
    "  float3 q2 = cross(p2, N), q1 = cross(N, p1); float det = dot(p1, q2);\n"
    "  if (abs(det) < 1e-30) { g_grd = 0; return plain; }\n"
    "  float3 Gu = (q2 * u1.x + q1 * u2.x) / det, Gv = (q2 * u1.y + q1 * u2.y) / det;\n"
    "  float gu = length(Gu), gv = length(Gv), tm = sqrt(gu * sz.x * gv * sz.y);\n"     /* field texels a metre */
    "  if (!(tm > 1e-3)) { g_grd = 0; return plain; }\n"
    "  float nv = dot(N, V), ndv = max(nv, 0.15), px = max(sqrt(nl * nv) * tm, 0.02);\n"     /* a pixel's width across the ray, field texels */
    "  g_grd *= saturate((W0 / px - 0.9) / 1.4);\n"     /* (a wire thinner than about two pixels: the plain picture) */
    "  [branch] if (g_grd <= 0) return plain;\n"
    "  bool wire = grdA.x == 2; float cap = W0 * 1.35;\n"
    "  float H = grdA.y > 0 ? 0.5 * grdA.y * tm : wire ? cap * 0.8 : W0 * (grdA.x == 1 ? 0.5 : 1);\n"
    "  H = max(min(H, 0.075 * tm) * g_grd, 0.05);\n"
    "  float2 pd = -float2(dot(Gu, V), dot(Gv, V)) / (ndv * tm), ab, abm = 0; float lod = log2(max(px, 1));\n"
    "  float z = -H, best = 1e6, zb = -H; float2 sb = 0, s = grdF.SampleLevel(grdS, uv - pd * H, lod);\n"
    "  float4 none = float4(plain.rgb, plain.a * (1 - g_grd));\n"
    /* (no solid within the ray's whole way through the slab: a hole, most of a fence; close up nothing of it is drawn,
     * which is less to blend than the flat picture's clear texels) */
    "  [branch] if (grdB.z <= 0 && -s.x > 2 * H * length(pd * sz) + px) { if (g_grd >= 1) discard; return none; }\n"
    "  [loop] for (int k = 0; k < 28; k++) {\n"
    "    float d = grdDist(s, z, cap, H, ab);\n"
    "    if (d < best) { best = d; zb = z; sb = s; abm = ab; }\n"
    "    if (d < -0.5 * px || z >= H) break;\n"
    "    z = min(z + max(d * 0.85, 0.35 * px) * ndv, H); s = grdF.SampleLevel(grdS, uv + pd * z, lod);\n"
    "  }\n"
    "  float cov = saturate(0.5 - best / px);\n"
    "  [branch] if (grdB.z <= 0 && cov <= 0) { if (g_grd >= 1) discard; return none; }\n"
    "  float2 p = uv + pd * zb, e = 1 / sz;\n"
    "  float2 g = float2(grdF.SampleLevel(grdS, p + float2(e.x, 0), lod).x - grdF.SampleLevel(grdS, p - float2(e.x, 0), lod).x,\n"
    "                    grdF.SampleLevel(grdS, p + float2(0, e.y), lod).x - grdF.SampleLevel(grdS, p - float2(0, e.y), lod).x);\n"
    "  float gl = length(g); g = gl > 1e-4 ? g / gl : 0;\n"
    "  float3 O = -(Gu / gu * g.x + Gv / gv * g.y), n = O * abm.x - N * abm.y; float ln = length(n); n = ln > 1e-4 ? n / ln : N;\n"
    "  float ao = lerp(1, wire ? 0.75 : 0.6, saturate(0.5 + 0.5 * zb / H) * (1 - 0.5 * saturate(dot(n, N)))), spec = 0;\n"
    "  float r = 1 + grdSun.w * 0.55 * (dot(n, grdSun.xyz) - dot(N, grdSun.xyz)) + (0.45 - 0.2 * grdSun.w) * (n.y - N.y);\n"
    "  r = lerp(1, clamp(r, 0.5, 1.6) * ao * (wire ? 1.15 : 1), g_grd);\n"
    "  if (wire) { float3 hv = normalize(lerp(float3(0, 1, 0), grdSun.xyz, grdSun.w) + V); spec = 0.3 * g_grd * pow(saturate(dot(n, hv)), 24); }\n"
    /* the colour: the picture where the ray met it, a little inside the edge (the holes' colour stays out) */
    "  float in2 = min(1.2 * grdB.w, W0 * 0.7); float2 q = p + g * max(in2 - sb.x, 0) * e;\n"
    "  float4 c = tx.SampleGrad(sm, q, u1, u2); c.rgb = c.rgb * r + spec * (0.4 + c.rgb);\n"
    "  if (grdB.z > 0) {\n"     /* (painted on a wall: the wall behind, the lattice's shade on it) */
    "    float2 b = uv + pd * H; float sw = grdF.SampleLevel(grdS, b, lod).x;\n"
    "    float2 gb = float2(grdF.SampleLevel(grdS, b + float2(e.x, 0), lod).x - grdF.SampleLevel(grdS, b - float2(e.x, 0), lod).x,\n"
    "                       grdF.SampleLevel(grdS, b + float2(0, e.y), lod).x - grdF.SampleLevel(grdS, b - float2(0, e.y), lod).x);\n"
    "    gb /= max(length(gb), 1e-4); b -= gb * max(sw + in2, 0) * e;\n"
    "    float3 w = tx.SampleGrad(sm, b, u1, u2).rgb * lerp(1, 0.6 + 0.4 * saturate(-sw / (W0 * 0.8)), g_grd);\n"
    "    return float4(lerp(plain.rgb, lerp(w, c.rgb, cov), g_grd), plain.a);\n"
    "  }\n"
    "  float a = lerp(plain.a, cov, g_grd);\n"
    "  return float4((plain.rgb * plain.a * (1 - g_grd) + c.rgb * cov * g_grd) / max(a, 1e-3), a);\n"
    "}\n";

const char g_ngridPs[] =
    "    t = grdTex(t0, s0, i.tc0.xy, i.wpos.xyz, i.wv, i.wn, t);\n"
    "#ifdef TDEPTH\n    tdM = lerp(tdM, float4(0.5, 0.5, tdM.ba), g_grd);\n#endif\n";

#else
typedef int ngrid_c_unused;         /* (the Vulkan build: nothing here) */
#endif
