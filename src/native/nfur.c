/* the native renderer (RC_NATIVE_RENDER), [Nature] Fur3D=1: hair with a length on the animals whose material has it (the game's dog;
 * a mod's materials.ini: fur = ...). New code, not in the original game, whose dog is a smooth polygon body.
 *
 *  - Shells: the body's own mesh, as it is skinned now, is drawn 4 .. 24 times more, each time a little further out (one
 *    instanced draw, the outer ones first, so the depth test drops what is hidden). Each keeps only the hairs' cross
 *    sections at its height; the lowest one is the dark ground between them.
 *  - The hairs stand in a small volume (hairs of random place, length and thickness), read at the vertex's place in the
 *    pose the mesh was first seen in: no seams at the picture's edges or its mirror line, no stretching.
 *  - They lie backwards along the body and down (on the legs down), turned with the skin; tufts by a slower noise.
 *  - Their length: the material's (m) x a mask over its picture (for the dog the table below).
 *  - Wind, the animal's own movement and gravity bend them, the tips the most.
 *  - Drawn with the body's own shader (PF_FUR in nrd3d11.c genPS): its shadow, lamps, night, fog and Subsurface are the
 *    body's. The edges by alpha to coverage.
 *  - The coat shortens to nothing between FUR_NEAR and FUR_FAR; then only the original's body is drawn. */
#ifdef RC_NATIVE_RENDER
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "tex.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "d8be.h"
#include "modern.h"
#include "material.h"
#include "weather.h"
#include "snow.h"
#include "texdepth.h"
#include "nr.h"
#include "nrfx.h"
#include "nveg.h"
#include "nfur.h"

#define RELEASE(p, T) do { if (p) { T##_Release(p); (p) = NULL; } } while (0)
#define FUR_NEAR 7.0f               /* m from the eye: the full coat up to here .. */
#define FUR_FAR 10.5f               /* .. none beyond */
#define FUR_SHELLS 16
#define FUR_OBJS 8
#define FVOL 128                    /* the hairs' volume: texels a side, */
#define FCELL 32                    /* hairs a side */
#define FTILE 0.038f                /* m a side */
#define FMASK 128

typedef struct FURMAT { char pat[64]; float len, dens; char mask[64]; } FURMAT;
static const FURMAT s_own[] = {{"dog", 0.040f, 1.0f, ""}, {"dog_1", 0.040f, 1.0f, ""}};     /* both dogs share one layout */
static FURMAT s_mod[32];
static int s_nMod;

/* the dog's picture: the hair's length (x the longest) about u, v, blended by exp(-d2) */
static const float s_blob[][5] = {
    {.04f, .21f, .05f, .05f, .10f}, {.09f, .23f, .05f, .05f, .14f}, {.13f, .13f, .05f, .06f, .22f},     /* the muzzle */
    {.13f, .04f, .07f, .05f, .30f}, {.20f, .20f, .05f, .07f, .50f},                                     /* the head */
    {.23f, .32f, .08f, .08f, 1.0f}, {.27f, .45f, .09f, .10f, 1.0f}, {.36f, .30f, .08f, .07f, 1.0f},     /* the neck */
    {.42f, .44f, .08f, .10f, .72f}, {.55f, .36f, .10f, .08f, .85f}, {.55f, .50f, .10f, .08f, .72f},     /* the body */
    {.50f, .62f, .12f, .05f, .48f}, {.68f, .42f, .07f, .08f, .80f}, {.70f, .58f, .07f, .07f, .42f},     /* belly, thighs */
    {.82f, .40f, .09f, .05f, 1.25f}, {.95f, .43f, .06f, .06f, 1.35f},                                   /* the tail */
    {.18f, .62f, .06f, .06f, .42f}, {.25f, .62f, .07f, .06f, .36f}, {.17f, .76f, .05f, .06f, .22f},     /* the legs */
    {.26f, .76f, .05f, .07f, .22f}, {.18f, .90f, .06f, .05f, .12f}, {.26f, .92f, .06f, .06f, .11f},
    {.76f, .68f, .05f, .05f, .30f}, {.80f, .76f, .05f, .05f, .20f}, {.82f, .86f, .06f, .05f, .12f},
    {.77f, .20f, .10f, .10f, .30f},                                                                     /* the ears */
};
/* no hair: the nose, the eye, the ear's inside, the toes and the soles */
static const float s_bare[][4] = {
    {.015f, .205f, .026f, .035f}, {.108f, .119f, .020f, .017f}, {.722f, .165f, .016f, .034f}, {.160f, .925f, .040f, .018f},
    {.785f, .897f, .040f, .018f}, {.245f, .965f, .030f, .028f}, {.865f, .848f, .030f, .032f},
};
/* ... and the two halves of the mouth's inside */
static const float s_mouth[2][4][2] = {{{.23f, -.02f}, {.62f, -.02f}, {.535f, .255f}, {.30f, .125f}},
                                       {{.40f, .75f}, {.585f, .75f}, {.65f, 1.02f}, {.28f, 1.02f}}};
#define FUR_LONGEST 1.35f

typedef struct FUROBJ {
    const R3DOBJ *o;                /* NULL: free */
    const void *faces;
    int nVerts, nFaces, nCorners, used, stamp;
    const TEXTURE *tex;
    float len, dens;
    float (*rest)[8];               /* the first seen pose (m), the length's share, the hairs' way there */
    float (*comb)[2];               /* the hairs' way in the vertex's own frame (along the edge to nb, across it) */
    int *nb;
    float sign;                     /* the faces' winding: + 1 the normals look out */
    ID3D11Buffer *idx, *stat, *dyn;
    ID3D11ShaderResourceView *idxV, *statV, *dynV, *maskV;
    ID3D11Texture2D *mask;
    float pos[3], vel[3], push[3], pushV[3];
    float clock;
} FUROBJ;

typedef struct CBFUR { float a[4], w[4], l[4], c[4], e[4]; } CBFUR;

static FUROBJ s_obj[FUR_OBJS];
static ID3D11Device *s_dev;
static ID3D11Texture3D *s_vol;
static ID3D11ShaderResourceView *s_volV;
static ID3D11SamplerState *s_smp;
static ID3D11Buffer *s_cb;
static FUROBJ *s_cur;
static CBFUR s_c;
static float s_wet, s_wetClock;
static float (*s_n)[3];
static int s_nCap, s_stamp;

int matGlob(const char *pat, const char *s);    /* material.c */

void nfurKeysReset(void)
{
    s_nMod = 0;
}

int nfurKey(const char *mod, const char *pat, const char *key, const char *val)
{
    FURMAT *m;
    float f = (float)atof(val);
    if (_strnicmp(key, "fur", 3))
        return 0;
    if (!s_nMod || strcmp(s_mod[s_nMod - 1].pat, pat)) {
        if (s_nMod == (int)(sizeof(s_mod) / sizeof(s_mod[0])))
            return 1;
        m = &s_mod[s_nMod++];
        memset(m, 0, sizeof(*m));
        lstrcpynA(m->pat, pat, sizeof(m->pat));
        m->dens = 1.0f;
    }
    m = &s_mod[s_nMod - 1];
    if (!_stricmp(key, "fur"))
        m->len = f < 0.0f ? 0.0f : f > 0.2f ? 0.2f : f;
    else if (!_stricmp(key, "furDensity"))
        m->dens = f < 0.3f ? 0.3f : f > 3.0f ? 3.0f : f;
    else if (!_stricmp(key, "furMask"))
        lstrcpynA(m->mask, val, sizeof(m->mask));
    else
        logMsg("materials: %s: [%s] %s=%s: fur = the longest hair (m, 0 .. 0.2), furDensity = 0.3 .. 3, furMask = a picture "
               "(white: the longest, black: none)", mod, pat, key, val);
    return 1;
}

static const FURMAT *matOf(const char *name)
{
    int i;
    for (i = 0; i < s_nMod; i++)
        if (matGlob(s_mod[i].pat, name))
            return &s_mod[i];
    for (i = 0; i < (int)(sizeof(s_own) / sizeof(s_own[0])); i++)
        if (matGlob(s_own[i].pat, name))
            return &s_own[i];
    return NULL;
}

/* the dog's mask at u, v: 0 .. 1 (1: FUR_LONGEST) */
static float dogMask(float u, float v)
{
    float num = 0.0f, den = 1e-9f, m;
    int i, k;
    for (i = 0; i < (int)(sizeof(s_blob) / sizeof(s_blob[0])); i++) {
        const float *b = s_blob[i];
        float x = (u - b[0]) / b[2], y = (v - b[1]) / b[3], w = expf(-1.2f * (x * x + y * y)) + 1e-9f;
        num += w * b[4], den += w;
    }
    m = num / den;
    for (i = 0; i < (int)(sizeof(s_bare) / sizeof(s_bare[0])); i++) {
        const float *b = s_bare[i];
        float x = (u - b[0]) / b[2], y = (v - b[1]) / b[3], q = (sqrtf(x * x + y * y) - 1.0f) * 2.0f;
        m *= q < 0.0f ? 0.0f : q > 1.0f ? 1.0f : q;
    }
    for (i = 0; i < 2; i++) {
        float in = 9.0f;
        for (k = 0; k < 4; k++) {
            const float *a = s_mouth[i][k], *b = s_mouth[i][(k + 1) & 3];
            float nx = b[1] - a[1], ny = a[0] - b[0], d = -((u - a[0]) * nx + (v - a[1]) * ny) / sqrtf(nx * nx + ny * ny);
            in = d < in ? d : in;
        }
        in = -in * 100.0f;
        m *= in < 0.0f ? 0.0f : in > 1.0f ? 1.0f : in;
    }
    return m / FUR_LONGEST;
}

static unsigned hash(unsigned x)
{
    x = (x ^ (x >> 15)) * 0x2c1b3c6du;
    x = (x ^ (x >> 12)) * 0x297a2d39u;
    return x ^ (x >> 15);
}

static float rnd(unsigned x)
{
    return (float)(hash(x) & 0xffffu) / 65535.0f;
}

/* the hairs' volume: x how high the thickest hair near the point reaches with that thickness (0 .. 1), y its own number */
static int volMake(ID3D11Device *dev)
{
    enum { N = FVOL, C = FCELL };
    unsigned char *px = (unsigned char *)calloc((size_t)N * N * N * 2 * 2, 1), *l = px;
    D3D11_SUBRESOURCE_DATA sd[8];
    D3D11_TEXTURE3D_DESC td;
    const float cell = (float)N / C;
    int x, y, z, i, j, k, m, n, mips = 0, ok;
    if (!px)
        return 0;
    for (i = 0; i < C * C * C; i++) {
        float p[3], rad = cell * (0.62f + 0.38f * rnd(i * 7u + 1u)), len = 0.60f + 0.40f * rnd(i * 7u + 2u);
        unsigned char id = (unsigned char)(rnd(i * 7u + 3u) * 255.0f);
        int lo[3], hi[3];
        p[0] = ((float)(i % C) + rnd(i * 7u + 4u)) * cell;
        p[1] = ((float)(i / C % C) + rnd(i * 7u + 5u)) * cell;
        p[2] = ((float)(i / (C * C)) + rnd(i * 7u + 6u)) * cell;
        for (k = 0; k < 3; k++)
            lo[k] = (int)floorf(p[k] - rad), hi[k] = (int)ceilf(p[k] + rad);
        for (z = lo[2]; z <= hi[2]; z++)
            for (y = lo[1]; y <= hi[1]; y++)
                for (x = lo[0]; x <= hi[0]; x++) {
                    float dx = (float)x + 0.5f - p[0], dy = (float)y + 0.5f - p[1], dz = (float)z + 0.5f - p[2];
                    float v = (1.0f - sqrtf(dx * dx + dy * dy + dz * dz) / rad) * 1.25f;
                    unsigned char *q = px + (((z & (N - 1)) * N + (y & (N - 1))) * N + (x & (N - 1))) * 2;
                    v = (v > 1.0f ? 1.0f : v) * len * 255.0f;
                    if (v > (float)q[0])
                        q[0] = (unsigned char)v, q[1] = id;
                }
    }
    for (n = N; mips < 6; n >>= 1, mips++) {
        unsigned char *d = l + (size_t)n * n * n * 2;
        sd[mips].pSysMem = l;
        sd[mips].SysMemPitch = (UINT)n * 2;
        sd[mips].SysMemSlicePitch = (UINT)(n * n * 2);
        if (mips == 5)
            break;
        m = n >> 1;
        for (z = 0; z < m; z++)
            for (y = 0; y < m; y++)
                for (x = 0; x < m; x++)
                    for (k = 0; k < 2; k++) {
                        int s = 0;
                        for (j = 0; j < 8; j++)
                            s += l[(((z * 2 + (j >> 2)) * n + y * 2 + (j >> 1 & 1)) * n + x * 2 + (j & 1)) * 2 + k];
                        d[((z * m + y) * m + x) * 2 + k] = (unsigned char)(s >> 3);
                    }
        l = d;
    }
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = td.Depth = N;
    td.MipLevels = 6;
    td.Format = DXGI_FORMAT_R8G8_UNORM;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    ok = SUCCEEDED(ID3D11Device_CreateTexture3D(dev, &td, sd, &s_vol)) &&
         SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)s_vol, NULL, &s_volV));
    free(px);
    return ok;
}

static const unsigned char *dogPicture(void);

static int make(ID3D11Device *dev)
{
    D3D11_SAMPLER_DESC sd;
    D3D11_BUFFER_DESC bd;
    int64_t t0;
    if (s_dev == dev)
        return s_cb != NULL;
    nfurRelease();
    s_dev = dev;
    t0 = platCounter();
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = 1000.0f;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(CBFUR);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (!volMake(dev) || FAILED(ID3D11Device_CreateSamplerState(dev, &sd, &s_smp)) ||
        FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &s_cb))) {
        logErr("Fur3D: the hair cannot be drawn");
        return 0;
    }
    logMsg("Fur3D: the hairs' volume made in %.0f ms", (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq());
    return 1;
}

void nfurWarm(struct ID3D11Device *dev)
{
    if (g_modern.fur3d && make(dev))
        dogPicture();
}

static void furFree(FUROBJ *f)
{
    RELEASE(f->idxV, ID3D11ShaderResourceView);
    RELEASE(f->statV, ID3D11ShaderResourceView);
    RELEASE(f->dynV, ID3D11ShaderResourceView);
    RELEASE(f->maskV, ID3D11ShaderResourceView);
    RELEASE(f->idx, ID3D11Buffer);
    RELEASE(f->stat, ID3D11Buffer);
    RELEASE(f->dyn, ID3D11Buffer);
    RELEASE(f->mask, ID3D11Texture2D);
    free(f->rest), free(f->comb), free(f->nb);
    memset(f, 0, sizeof(*f));
}

void nfurRelease(void)
{
    int i;
    for (i = 0; i < FUR_OBJS; i++)
        furFree(&s_obj[i]);
    RELEASE(s_volV, ID3D11ShaderResourceView);
    RELEASE(s_vol, ID3D11Texture3D);
    RELEASE(s_smp, ID3D11SamplerState);
    RELEASE(s_cb, ID3D11Buffer);
    s_dev = NULL;
    s_cur = NULL;
}

static int bufMake(int bytes, const void *data, DXGI_FORMAT fmt, int n, int dynamic, ID3D11Buffer **b, ID3D11ShaderResourceView **v)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA sd;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd;
    memset(&bd, 0, sizeof(bd));
    memset(&sd, 0, sizeof(sd));
    memset(&vd, 0, sizeof(vd));
    bd.ByteWidth = (UINT)bytes;
    bd.Usage = dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_IMMUTABLE;
    bd.CPUAccessFlags = dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    sd.pSysMem = data;
    vd.Format = fmt;
    vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    vd.Buffer.NumElements = (UINT)n;
    return SUCCEEDED(ID3D11Device_CreateBuffer(s_dev, &bd, data ? &sd : NULL, b)) &&
           SUCCEEDED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)*b, &vd, v));
}

/* the vertices' normals as the mesh stands now (by area), into s_n */
static int normals(const R3DOBJ *o)
{
    int i, c, k;
    if (o->nVerts > s_nCap) {
        float (*q)[3] = (float (*)[3])realloc(s_n, (size_t)o->nVerts * 12);
        if (!q)
            return 0;
        s_n = q;
        s_nCap = o->nVerts;
    }
    memset(s_n, 0, (size_t)o->nVerts * 12);
    for (i = 0; i < o->nFaces; i++) {
        const R3DFACE *f = &o->faces[i];
        for (c = 1; c + 1 < f->n; c++) {
            const float *a = o->verts[f->idx[0]], *b = o->verts[f->idx[c]], *d = o->verts[f->idx[c + 1]];
            float u[3], v[3], n[3];
            for (k = 0; k < 3; k++)
                u[k] = b[k] - a[k], v[k] = d[k] - a[k];
            n[0] = u[1] * v[2] - u[2] * v[1], n[1] = u[2] * v[0] - u[0] * v[2], n[2] = u[0] * v[1] - u[1] * v[0];
            for (k = 0; k < 3; k++)
                s_n[f->idx[0]][k] += n[k], s_n[f->idx[c]][k] += n[k], s_n[f->idx[c + 1]][k] += n[k];
        }
    }
    return 1;
}

static float unit3(float *v)
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    int k;
    for (k = 0; k < 3; k++)
        v[k] = l > 1e-12f ? v[k] / l : 0.0f;
    return l;
}

static float dot3(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* the vertex's frame: along its edge to nb in the skin (e), across it (g) */
static void frame(const R3DOBJ *o, int i, int nb, const float *n, float *e, float *g)
{
    float d;
    int k;
    for (k = 0; k < 3; k++)
        e[k] = o->verts[nb][k] - o->verts[i][k];
    d = dot3(e, n);
    for (k = 0; k < 3; k++)
        e[k] -= d * n[k];
    unit3(e);
    g[0] = n[1] * e[2] - n[2] * e[1], g[1] = n[2] * e[0] - n[0] * e[2], g[2] = n[0] * e[1] - n[1] * e[0];
}

/* the dog's whole mask (made at the start: some ms) */
static const unsigned char *dogPicture(void)
{
    static unsigned char px[FMASK * FMASK];
    static int made;
    int i;
    for (i = 0; !made && i < FMASK * FMASK; i++) {
        float v = dogMask(((float)(i % FMASK) + 0.5f) / FMASK, ((float)(i / FMASK) + 0.5f) / FMASK);
        px[i] = (unsigned char)(v < 0.0f ? 0.0f : v > 1.0f ? 255.0f : v * 255.0f);
    }
    made = 1;
    return px;
}

/* a mask picture of the mods or the game: white the longest hair */
static int maskPicture(const char *name, unsigned char *px)
{
    int w, h, x, y;
    unsigned char *p = name[0] ? texDepthPicture(name, "", &w, &h) : NULL;
    if (!p)
        return 0;
    for (y = 0; y < FMASK; y++)
        for (x = 0; x < FMASK; x++)
            px[y * FMASK + x] = p[(y * h / FMASK * w + x * w / FMASK) * 4 + 1];
    memFree(p);
    return 1;
}

static FUROBJ *furMake(const R3DOBJ *o, const TEXTURE *tex, const FURMAT *m)
{
    FUROBJ *f = NULL;
    static unsigned char px[FMASK * FMASK];
    unsigned *idx;
    float mid[3] = {0.0f, 0.0f, 0.0f}, back[3], down[3] = {0.0f, -1.0f, 0.0f}, z[3], out = 0.0f, scale;
    int i, c, k, n = 0, at = 0, dog = matGlob("dog*", tex->name) && !m->mask[0];
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA sd;
    for (i = 0; i < FUR_OBJS; i++)
        if (!f || !s_obj[i].o || (f->o && s_obj[i].stamp < f->stamp))
            f = &s_obj[i];
    furFree(f);
    for (i = 0; i < o->nFaces; i++)
        n += o->faces[i].n;
    f->o = o, f->faces = o->faces, f->nVerts = o->nVerts, f->nFaces = o->nFaces, f->nCorners = n, f->tex = tex;
    f->len = m->len * (dog ? FUR_LONGEST : 1.0f), f->dens = m->dens;
    f->clock = -1.0f;
    f->rest = calloc((size_t)o->nVerts, sizeof(*f->rest));
    f->comb = calloc((size_t)o->nVerts, sizeof(*f->comb));
    f->nb = (int *)malloc((size_t)o->nVerts * sizeof(int));
    idx = (unsigned *)malloc((size_t)(n + 1) * sizeof(unsigned));
    if (!f->rest || !f->comb || !f->nb || !idx || !normals(o)) {
        free(idx);
        return f;
    }
    if (!maskPicture(m->mask, px))
        for (i = 0; i < FMASK * FMASK; i++)
            px[i] = dog ? dogPicture()[i] : 255;
    scale = sqrtf(dot3(o->world, o->world));        /* (the mesh's own units in metres) */
    for (i = 0; i < o->nVerts; i++) {
        f->nb[i] = i, f->rest[i][3] = 2.0f;
        for (k = 0; k < 3; k++)
            f->rest[i][k] = o->verts[i][k] * scale, mid[k] += o->verts[i][k] / (float)o->nVerts;
    }
    for (i = 0; i < o->nFaces; i++) {       /* (ndrv3d.c objUpdate's order: the corners of the packets' faces) */
        const R3DFACE *fc = &o->faces[i];
        for (c = 0; c < fc->n; c++) {
            int v = fc->idx[c], ui = o->uvs ? fc->uv[fc->nAll * c] : 0;
            f->nb[v] = fc->idx[(c + 1) % fc->n];
            if (o->uvs && ui < o->nUVs) {
                float u = o->uvs[ui][0] - floorf(o->uvs[ui][0]), w = o->uvs[ui][1] - floorf(o->uvs[ui][1]);
                float l = (float)px[(int)(w * (FMASK - 1) + 0.5f) * FMASK + (int)(u * (FMASK - 1) + 0.5f)] / 255.0f;
                f->rest[v][3] = l < f->rest[v][3] ? l : f->rest[v][3];
            }
        }
    }
    for (i = 0; i < o->nPackets; i++)
        for (k = o->packets[i].start; k >= 0 && k < o->packets[i].start + o->packets[i].count && k < o->nFaces; k++)
            for (c = 0; c < o->faces[k].n && at < n; c++)
                idx[at++] = o->faces[k].idx[c];
    for (i = 0; i < o->nVerts; i++) {
        float d[3];
        for (k = 0; k < 3; k++)
            d[k] = o->verts[i][k] - mid[k];
        out += dot3(d, s_n[i]) > 0.0f ? 1.0f : -1.0f;
        if (f->rest[i][3] > 1.5f)
            f->rest[i][3] = 0.0f;
    }
    f->sign = out >= 0.0f ? 1.0f : -1.0f;
    mtxGetAxisZ(o->inst->matrix, z);        /* the animal looks along its z: backwards and down in the mesh's frame */
    for (k = 0; k < 3; k++)
        back[k] = -(z[0] * o->world[k * 4] + z[1] * o->world[k * 4 + 1] + z[2] * o->world[k * 4 + 2]);
    for (k = 0; k < 3; k++)
        down[k] = -o->world[k * 4 + 1];
    unit3(back), unit3(down);
    for (i = 0; i < o->nVerts; i++) {
        float nn[3], e[3], g[3], d[3];
        for (k = 0; k < 3; k++)
            nn[k] = s_n[i][k] * f->sign, d[k] = back[k] * 0.80f + down[k] * 0.62f;
        unit3(nn);
        frame(o, i, f->nb[i], nn, e, g);
        f->comb[i][0] = dot3(d, e), f->comb[i][1] = dot3(d, g);
        for (k = 0; k < 3; k++)
            d[k] = e[k] * f->comb[i][0] + g[k] * f->comb[i][1];
        unit3(d);
        memcpy(&f->rest[i][4], d, sizeof(d));
    }
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = FMASK;
    td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_R8_UNORM;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = px;
    sd.SysMemPitch = FMASK;
    f->used = at == n && bufMake(n * 4, idx, DXGI_FORMAT_R32_UINT, n, 0, &f->idx, &f->idxV) &&
              bufMake(o->nVerts * 32, f->rest, DXGI_FORMAT_R32G32B32A32_FLOAT, o->nVerts * 2, 0, &f->stat, &f->statV) &&
              bufMake(o->nVerts * 32, NULL, DXGI_FORMAT_R32G32B32A32_FLOAT, o->nVerts * 2, 1, &f->dyn, &f->dynV) &&
              SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, &sd, &f->mask)) &&
              SUCCEEDED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)f->mask, NULL, &f->maskV));
    free(idx);
    logLevel(4, "Fur3D: %s / %s (%s): %i vertices, %i faces, hair up to %.1f cm, a unit %.4f m%s\n", o->inst->name, o->name, tex->name, o->nVerts,
             o->nFaces, (double)f->len * 100.0, (double)scale, f->used ? "" : ": NOT made");
    return f;
}

/* once a frame: the skin's frames now, the hairs' push by the animal's movement, the wind and the weight */
static void furStep(FUROBJ *f, const R3DOBJ *o, ID3D11DeviceContext *ctx)
{
    D3D11_MAPPED_SUBRESOURCE map;
    float now = nvegClock(), dt = now - f->clock, p[3], w = nvegWind();
    int i, k;
    if (f->clock == now)
        return;
    mtxGetPos(o->inst->matrix, p);
    if (f->clock < 0.0f || dt < 0.0f || dt > 0.25f) {
        memcpy(f->pos, p, sizeof(p));
        memset(f->vel, 0, sizeof(f->vel));
        dt = 0.0f;
    }
    f->clock = now;
    if (dt > 0.0f) {
        float gust = 0.6f + 0.4f * sinf(now * 1.7f) * sinf(now * 0.63f + 1.0f), aim[3];
        for (k = 0; k < 3; k++) {
            float v = (p[k] - f->pos[k]) / dt;
            v = v > 8.0f ? 8.0f : v < -8.0f ? -8.0f : v;
            f->vel[k] += (v - f->vel[k]) * (1.0f - expf(-dt * 12.0f));
            f->pos[k] = p[k];
        }
        aim[0] = -0.13f * f->vel[0] + 0.8944f * 0.16f * w * gust;
        aim[1] = -0.16f * f->vel[1] - 0.12f - 0.25f * s_wet;
        aim[2] = -0.13f * f->vel[2] + 0.4472f * 0.16f * w * gust;
        dt = dt > 0.033f ? 0.033f : dt;
        for (k = 0; k < 3; k++) {           /* (a spring, so that the coat bounces with the steps) */
            f->pushV[k] += ((aim[k] - f->push[k]) * 170.0f - f->pushV[k] * 13.0f) * dt;
            f->push[k] += f->pushV[k] * dt;
            f->push[k] = f->push[k] > 0.8f ? 0.8f : f->push[k] < -0.8f ? -0.8f : f->push[k];
        }
    }
    if (!normals(o) || FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)f->dyn, 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
        return;
    for (i = 0; i < o->nVerts; i++) {
        float *d = (float *)map.pData + i * 8, n[3], e[3], g[3];
        for (k = 0; k < 3; k++)
            n[k] = s_n[i][k] * f->sign;
        unit3(n);
        frame(o, i, f->nb[i], n, e, g);
        for (k = 0; k < 3; k++)
            d[k] = n[k], d[4 + k] = e[k] * f->comb[i][0] + g[k] * f->comb[i][1];
        d[3] = d[7] = 0.0f;
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)f->dyn, 0);
}

static LARGE_INTEGER s_cpu0;        /* (RCCARSRE_GPUTIME: the CPU time from nfurObject to nfurUnbind) */

int nfurObject(const R3DOBJ *o, int first, int count, const TEXTURE *tex)
{
    const FURMAT *m;
    FUROBJ *f = NULL;
    NRVEGENV env;
    const WEATHERDEF *wd;
    float view[16], proj[16], eye[3], p[3], d, fade, px, now;
    D3D11_VIEWPORT vp;
    UINT one = 1;
    int i, n;
    (void)first, (void)count;
    if (!g_modern.fur3d || !o || !o->inst || !o->verts || !o->faces || !tex || o->nVerts < 3 || o->nVerts > 20000 ||
        !(m = matOf(tex->name)) || m->len <= 0.0f)
        return 0;
    nrDfxCamera(view, proj);
    for (i = 0; i < 3; i++)
        eye[i] = -(view[12] * view[i * 4] + view[13] * view[i * 4 + 1] + view[14] * view[i * 4 + 2]);
    mtxGetPos(o->inst->matrix, p);
    d = sqrtf((eye[0] - p[0]) * (eye[0] - p[0]) + (eye[1] - p[1]) * (eye[1] - p[1]) + (eye[2] - p[2]) * (eye[2] - p[2]));
    if (d >= FUR_FAR || !nrVegEnv(&env) || !make(env.dev))
        return 0;
    for (i = 0; i < FUR_OBJS; i++)
        if (s_obj[i].o == o)
            f = &s_obj[i];
    if (f && (f->faces != o->faces || f->nVerts != o->nVerts || f->nFaces != o->nFaces || f->tex != tex)) {
        furFree(f);
        f = NULL;
    }
    if (!f)
        f = furMake(o, tex, m);
    f->stamp = ++s_stamp;
    if (!f->used)
        return 0;
    wd = weatherDef();
    now = nvegClock();
    if (now != s_wetClock) {        /* (the coat gets wet and dries slowly) */
        float to = wd && wd->rain ? 1.0f : 0.0f, dt = now - s_wetClock;
        s_wet = dt < 0.0f || dt > 5.0f ? to : s_wet + (to - s_wet) * (1.0f - expf(-dt * (to > 0.5f ? 0.5f : 0.05f)));
        s_wetClock = now;
    }
    QueryPerformanceCounter(&s_cpu0);
    furStep(f, o, env.ctx);
    fade = (FUR_FAR - d) / (FUR_FAR - FUR_NEAR);
    fade = fade > 1.0f ? 1.0f : fade;
    fade = fade * fade * (3.0f - 2.0f * fade);
    ID3D11DeviceContext_RSGetViewports(env.ctx, &one, &vp);
    px = f->len * fade * fabsf(proj[5]) * 0.5f * vp.Height / (d > 0.3f ? d : 0.3f);
    n = (int)ceilf(px / 2.6f) + 1;
    n = n < 5 ? 5 : n > FUR_SHELLS ? FUR_SHELLS : n;
    s_c.a[0] = (float)n, s_c.a[1] = f->len * fade, s_c.a[2] = f->dens / FTILE, s_c.a[3] = now;
    memcpy(s_c.w, f->push, 12);
    s_c.w[3] = nvegWind();
    memcpy(s_c.l, g_d8.tdSun, 12);
    unit3(s_c.l);
    s_c.l[3] = weatherNight() ? 0.0f : weatherOvercast() ? 0.25f : 1.0f;
    s_c.c[0] = (float)env.samples, s_c.c[1] = s_wet, s_c.c[2] = snowActive() ? 1.0f : 0.0f, s_c.c[3] = fade;
    memcpy(s_c.e, eye, 12);
    s_cur = f;
    return n;
}

void nfurBind(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
    ID3D11ShaderResourceView *v[3], *p[2];
    (void)dev;
    if (!s_cur)
        return;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_c, 0, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 12, 1, &s_cb);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 12, 1, &s_cb);
    v[0] = s_cur->idxV, v[1] = s_cur->dynV, v[2] = s_cur->statV;
    p[0] = s_volV, p[1] = s_cur->maskV;
    ID3D11DeviceContext_VSSetShaderResources(ctx, 36, 3, v);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 36, 2, p);
    ID3D11DeviceContext_PSSetSamplers(ctx, 13, 1, &s_smp);
}

void nfurUnbind(ID3D11DeviceContext *ctx)
{
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL};
    ID3D11DeviceContext_VSSetShaderResources(ctx, 36, 3, none);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 36, 2, none);
    {
        static double sum;
        static int n;
        LARGE_INTEGER t, q;
        QueryPerformanceCounter(&t);
        sum += (double)(t.QuadPart - s_cpu0.QuadPart);
        if (++n == 240 && getenv("RCCARSRE_GPUTIME")) {
            QueryPerformanceFrequency(&q);
            logMsg("Fur3D: CPU %.3f ms a dog (240 draws)", sum * 1000.0 / (double)q.QuadPart / 240.0);
        }
    }
}

/* ---- the shader blocks ---- */

const char g_nfurLib[] =
    "cbuffer CbFur : register(b12) {\n"
    "  float4 furA;   /* the shells, the longest hair (m), the volume's repeats a metre, the clock (s) */\n"
    "  float4 furW;   /* xyz the push on the hairs (their length = 1), w the wind */\n"
    "  float4 furL;   /* xyz to the sun, w its share */\n"
    "  float4 furC;   /* the samples of the alpha to coverage, wet, snow, the distance's fade (1 near) */\n"
    "  float4 furE;   /* the eye */\n"
    "};\n";

const char g_nfurVs[] =
    "Buffer<uint> furIdx : register(t36); Buffer<float4> furDyn : register(t37); Buffer<float4> furRest : register(t38);\n"
    "float4 furShell(float4 wp, uint vid, uint inst, out float4 t2, out float4 t3, out float3 n) {\n"
    "  uint v = furIdx[vid]; float4 r = furRest[v * 2]; float h = 1 - (inst + 0.0) / (furA.x - 1);\n"     /* (the outer ones first) */
    "  n = normalize(mul(furDyn[v * 2].xyz, (float3x3)world)); float3 c = mul(furDyn[v * 2 + 1].xyz, (float3x3)world);\n"
    "  float3 q = r.xyz * 9; float t = furA.w;\n"
    "  float3 push = furW.xyz + float3(sin(q.x + q.y + t * 5.1), 0.4 * sin(q.z + t * 6.3), sin(q.z * 1.3 - q.x + t * 4.3)) * (0.035 * furW.w);\n"
    "  c = c * (1.05 + 0.25 * furC.y) + push; c -= n * dot(c, n);\n"
    "  float3 d = n * (h * (0.62 - 0.22 * furC.y)) + c * (h * (0.45 + 0.55 * h));\n"
    "  t2 = float4(r.xyz, h); t3 = float4(r.w, furRest[v * 2 + 1].xyz);\n"
    "  wp.xyz += d * (furA.y * r.w) + n * 0.0006; return wp;\n"
    "}\n";

const char g_nfurPsIn[] =
    "Texture3D<float2> furVol : register(t36); Texture2D<float> furMask : register(t37); SamplerState furSmp : register(s13);\n";

/* the start of psmain: is a hair here at this height? furS: the light left between the hairs x the hair's own shade */
const char g_nfurPs[] =
    "  float furS = 1, furH = i.tc2.w; float3 furN = normalize(i.wn); float2 furV2;\n"
    "  { float m = furMask.Sample(furSmp, i.tc0.xy), l = max(i.tc3.x, 0.004); if (m < 0.02) discard;\n"
    /* tufts: the hairs of one lean together, so towards the tips only the tufts' middles are left */
    "    float3 q = i.tc2.xyz * furA.z, gx = ddx(q), gy = ddy(q); float g0 = dot(gx, gx), g1 = dot(gy, gy);\n"
    "    float lod = 0.25 * log2(g0 * g1 * 268435456.0 + 1e-9), lg = 0.5 * log2(max(g0, g1) * 16384.0 + 1e-9);\n"
    "    float2 cl = furVol.SampleLevel(furSmp, q * 0.17 + 0.11, max(lg - 2.6, 0)); furV2 = cl;\n"
    "    float h = furH * l / m, dh = 1.0 / (furA.x - 1), tip = lerp(1, saturate(0.34 + 1.2 * cl.x), saturate(h * 2 * furC.y)) * lerp(0.86 + 0.2 * cl.x, 1, furC.y), v = 0;\n"
    /* the hair here and those that lie over it from before (they lie flat along the skin: strands, not dots) */
    "    [branch] if (h < tip * 1.12 + 0.1) {\n"
    "      float3 w = i.tc3.yzw * (1.35 / 32.0); float2 s = furVol.SampleLevel(furSmp, q, lod);\n"
    "      s += furVol.SampleLevel(furSmp, q - w, lod); s += furVol.SampleLevel(furSmp, q - w * 2, lod); s += furVol.SampleLevel(furSmp, q + w, lod);\n"
    "      s += furVol.SampleLevel(furSmp, q + w * 2, lod); s += furVol.SampleLevel(furSmp, q - w * 3, lod);\n"
    "      s = saturate((s / 6 - float2(0.36, 0.5)) * float2(2.7, 2.0) + float2(0.5, 0.5)); furV2 = s;\n"
    "      v = lerp((0.22 + 0.95 * s.x) * tip, cl.x * 1.15, 0.5 * furC.y);\n"
    "    }\n"
    "    h += (cl.y - 0.5) * dh * 0.8;\n"       /* (no two tufts end on one shell) */
    "    float a = furH < 0.5 * dh ? 1 : saturate((v - h) * 7 + 0.5);\n"
    "    uint ns = max((uint)furC.x, 1u), k = (uint)round(a * ns); if (ns == 1u) k = a > 0.5 ? 1u : 0u;\n"
    "    if (k == 0u) discard;\n"
    "    uint r = ((uint)(furV2.y * 255) + (uint)(furH * 31)) % ns, b = (1u << k) - 1u;\n"
    "    cov = k >= ns ? 0xffffffffu : ((b << r) | (b >> (ns - r))) & ((1u << ns) - 1u);\n"
    "    float up = saturate(h / max(v, 0.15));\n"
    "    furS = lerp(1, lerp(0.42, 1.27, pow(saturate(0.25 * up + 0.95 * h), 0.75)) * (0.62 + 0.55 * furV2.x + 0.15 * furV2.y) * lerp(1, 0.88 + 0.24 * cl.y, 0.3 + 0.7 * furC.y), furC.w * saturate(m * 5) * lerp(0.45, 1, saturate(m * 2.2)));\n"
    "  }\n";

/* after the lights: the sun on the coat's roundness, the bright tips against it, wet and snow (FUR_LIT: the shadow's lit share) */
const char g_nfurLight[] =
    "  { float3 V = normalize(i.wv), L = furL.xyz; float nl = dot(furN, L), lit = FUR_LIT;\n"
    "    float3 base = cur.rgb;\n"
    "    cur.rgb *= lerp(1, lerp(0.80, 1.14, saturate(nl * 0.5 + 0.5)), furL.w * furC.w);\n"
    "    float back = saturate(dot(-V, L)), rim = 1 - saturate(abs(dot(furN, V)));\n"
    "    cur.rgb += base * (furL.w * lit * furC.w * furH * (1.5 * back * back * rim * rim + 0.25 * saturate(nl) * rim));\n"
    "    cur.rgb *= 1 - 0.30 * furC.y;\n"
    "    float3 H = normalize(V + normalize(L + float3(0, 0.6, 0))); cur.rgb += furC.y * furH * 0.16 * pow(saturate(dot(furN, H)), 24);\n"
    "    if (furC.z > 0) { float s = smoothstep(0.45, 0.9, furN.y) * smoothstep(0.35, 0.8, furH);\n"
    "      float f = furVol.SampleLevel(furSmp, i.tc2.xyz * furA.z * 0.31 + 0.7, 0).x; cur.rgb = lerp(cur.rgb, dot(base, 0.333) * 0.5 + 0.55, s * smoothstep(0.42, 0.6, f) * 0.9); }\n"
    "    cur.rgb = saturate(cur.rgb);\n"
    "  }\n";
#endif
