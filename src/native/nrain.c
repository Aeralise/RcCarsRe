/* the native renderer (RC_NATIVE_RENDER): [Weather] Rain3D and CarWater, both 0 by default. New code, not in the original game
 * (no rain at all). weather.c stays the rain's engine (which weather, its strength, its sound, the grip): this file
 * only draws, from weather.c's weatherViewRain, and only in a weather with rain (never in the snow weather).
 * Snow3D (nsnowcar.h, included below) is drawn by the same pass in a weather with snow: the two never meet.
 *
 * Rain3D
 *  - The height map: what the rain meets first at every x, z, 6.25 cm cells in a window of 64 m round the camera, and
 *    the kind of that surface. The level's triangles are rasterised from above by the CPU, tile by tile (8 m) as the
 *    window moves; the moving objects (not the cars) go into a second, coarser map several times a second. So there is
 *    no rain under a roof, a pier or in a tunnel, and every impact is at the real surface.
 *  - The drops: three boxes of drops (near, middle, far) fixed in the world and repeated round the camera, made in the
 *    vertex shader; streaks along the motion against the camera's; the wind is nvegWind()'s, as the grass'.
 *  - The impacts, by the surface: hard ground a crown with secondary drops, wood a weaker one, gravel some small ones,
 *    wet sand and mud a low splat with a short dent, dry sand a dent only, water rings and a jet, plants and snow
 *    nothing. The marks add up on the ground (psMark): sand pitted and dark, concrete spotted, then wet.
 *    The kind: the material (material.h) with Materials=1, else the texture's surface bits (surfFromTexBits 0x5351d0).
 * CarWater
 *  - The body's mesh (every part of the drawn model but the wheels) as triangles in the car's own space with their
 *    neighbours. Drops land where a ray along the rain meets the body first, so nothing gets wet under the roof of a
 *    cab. A drop is a point on a triangle: it holds while the pull along the surface, g sin(angle), is below what its
 *    size can hold (about 4 degrees for a big one, far more for a small one), else it runs down with a speed that
 *    grows with sin(angle), over the edges to the next triangle, takes up the drops in its way, leaves a streak that
 *    lives about a second (steeper: faster, so longer) and drips off at the lower edges. Drops that touch become
 *    one: pools on level parts. The pull is gravity in the car's present attitude plus, weaker, its acceleration and
 *    the air at speed. All of it is in the car's space, so nothing swims when the car moves.
 *  - A thin film (darker, the sky's reflection, the smallest drops) over the drawn mesh; the tyres only get darker.
 *
 * Test aid RCCARSRE_CARTILT="<deg>@<s>,...": player 1's car turned about its long axis ("p" before the angle: about the
 * cross one) from those seconds on, in the instance's matrix, as a slope would turn it. */
#ifdef RC_NATIVE_RENDER
#define COBJMACROS
#include <d3d11.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "plat.h"
#include "modern.h"
#include "r3d_camera.h"
#include "r3dscene.h"
#include "r3dobj.h"
#include "racers.h"
#include "material.h"
#include "water.h"
#include "weather.h"
#include "nr.h"
#include "nrfx.h"
#include "natmo.h"
#include "nveg.h"
#include "nrain.h"
#include "nrainhlsl.h"
#include "nraindrop.h"
#include "nsnow.h"
#include "nsnowhlsl.h"
#include "carphys.h"
#include "carsfx.h"
#include "cardust.h"

int surfFromTexBits(unsigned bits);     /* 0x5351d0 */
extern int (*g_drvIsSea)(const R3DOBJ *o);
int drvGetFog(void);
float d8Wetness(void);

#define RELEASE(p, T) do { if (p) { T##_Release(p); (p) = NULL; } } while (0)

enum { RK_HARD, RK_METAL, RK_WOOD, RK_LOOSE, RK_WET, RK_GRAVEL, RK_WATER, RK_PLANT, RK_NONE };

static float s_clock;               /* the rain's clock (s) */
static int s_pudOn;                 /* the ground draws the drops' rings now (nrainGroundBegin) */
static float s_strength, s_fall, s_storm;
static float s_vel[3], s_drift[3];
static float s_marks;               /* how marked the ground is 0 .. 1 */
static float s_sz[3] = {0.1f, 0.8f, 3.4f};  /* the drops' sizes (1: 5 mm across): smallest, largest, the exponent */
static unsigned s_seed = 0x51f3a7u;

static float frnd(void)
{
    s_seed = s_seed * 1664525u + 1013904223u;
    return (float)(s_seed >> 8) * (1.0f / 16777216.0f);
}

static float dot3(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const float *a, const float *b, float *o)
{
    float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x, o[1] = y, o[2] = z;
}

static float unit3(float *v)
{
    float l = sqrtf(dot3(v, v));
    if (l > 1e-12f)
        v[0] /= l, v[1] /= l, v[2] /= l;
    return l;
}

static float clampf(float x, float a, float b)
{
    return x < a ? a : x > b ? b : x;
}

static int ciHas(const char *s, const char *what)
{
    size_t n = strlen(what);
    for (; *s; s++)
        if (!_strnicmp(s, what, n))
            return 1;
    return 0;
}

static void worldOf(const R3DOBJ *o, int vi, float *out)
{
    const float *v = o->verts[vi], *m = o->world;
    int k;
    for (k = 0; k < 3; k++)
        out[k] = o->flags & 0x10 ? v[k] : v[0] * m[k] + v[1] * m[4 + k] + v[2] * m[8 + k] + m[12 + k];
}

/* ---- the surfaces ---- */

static int texKind(const TEXTURE *t, const R3DOBJ *o)
{
    MATDEF md;
    int id;
    if (ciHas(t->name, "snow") || ciHas(t->name, "_ice"))
        return RK_NONE;             /* (the user: where there is snow it snows, so no drops there) */
    if (g_modern.materials && matOfTexture(t, &md)) {
        /* (a few tufts on rock, a path or sand do not make a meadow of it) */
        if (md.grass >= 20.0f || (md.grass > 0.0f && md.detailKind == MATD_NONE) || (md.flags & (MATF_FOLIAGE | MATF_HAY)))
            return RK_PLANT;
        switch (md.detailKind) {
        case MATD_SAND:
            return RK_LOOSE;
        case MATD_WETSAND:
        case MATD_MUD:
            return RK_WET;
        case MATD_GRAVEL:
            return RK_GRAVEL;
        case MATD_ASPHALT:
        case MATD_ROCK:
            return RK_HARD;
        }
        if (md.metal >= 0.3f)
            return RK_METAL;
        if ((t->surface & 0x8) || ciHas(t->name, "wood") || ciHas(t->name, "floor") || ciHas(t->name, "roof"))
            return RK_WOOD;         /* (the plank, shingle and post kinds have no detail layer) */
        return RK_HARD;
    }
    id = o->flags & 2 ? 7 : surfFromTexBits(t->surface);    /* (0x535130: a mesh with flag 2 is wood) */
    switch (id) {
    case 1: case 3:                 /* sand, dune sand */
        return RK_LOOSE;
    case 2:
        return RK_WET;
    case 5:
        return RK_GRAVEL;
    case 7:
        return RK_WOOD;
    case 9:
        return RK_METAL;
    case 6: case 8:
        return RK_HARD;
    }
    if (ciHas(t->name, "grass") || ciHas(t->name, "seno") || ciHas(t->name, "leaf") || ciHas(t->name, "hay"))
        return RK_PLANT;
    if (ciHas(t->name, "mud"))
        return RK_WET;
    return RK_HARD;
}

/* the kinds found in this level scan, by texture (matOfTexture compares names: too slow for every face) */
static struct { const TEXTURE *t; int wood, kind; } s_kindOf[1024];

static int texKindOf(const TEXTURE *t, const R3DOBJ *o)
{
    unsigned h = (unsigned)(((size_t)t >> 4) * 2654435761u) >> 22;
    int i, wood = (o->flags & 2) != 0;
    for (i = 0; i < 64; i++, h = (h + 1) & 1023) {
        if (!s_kindOf[h].t)
            s_kindOf[h].t = t, s_kindOf[h].wood = wood, s_kindOf[h].kind = texKind(t, o);
        if (s_kindOf[h].t == t && s_kindOf[h].wood == wood)
            return s_kindOf[h].kind;
    }
    return texKind(t, o);
}

/* ---- the height map ---- */

#define MAP_N 1024                  /* 6.25 cm cells */
#define TILE 128                    /* 8 m */
#define TILE_M 8.0f
#define GRID 256                    /* the level's tile lists: +- 1024 m */
#define VIEWS 4

typedef struct RTRI {
    float p[3][3], a[3];            /* (a: the vertices' alpha) */
    unsigned char kind, blend, up, steep;   /* (up: it is seen from above; steep: over about 70 degrees) */
} RTRI;

typedef struct WMAP {               /* a view's window */
    int have[8][8][2];              /* the tile a slot holds */
    float (*h)[2];
    float mid[2], dmid[2];
    ID3D11Texture2D *tex, *dtex;
    ID3D11ShaderResourceView *srv, *dsrv;
    float dynAt;                    /* the clock at the moving map's last making; 0 make it */
} WMAP;

static RTRI *s_tri;
static int s_nTri, s_capTri;
static RTRI *s_vert;                /* the upright ones (nfield.h: walls; not in the maps from above) */
static int s_nVert, s_capVert;
static int *s_tileAt, *s_tileTri;   /* per grid tile the first entry in s_tileTri (GRID^2 + 1) */
static const R3DOBJ *s_env;
static int s_scanWait;
static WMAP s_map[VIEWS];
static float s_tileH[TILE * TILE][2];
static float s_dyn[256 * 256];

static int skyTex(const char *n)
{
    return !_strnicmp(n, "sky", 3) || ciHas(n, "_sky") || ciHas(n, "cloud") || ciHas(n, "stars") || ciHas(n, "flar");
}

static int waterTex(const char *n)
{
    return !_stricmp(n, "sea") || !_stricmp(n, "stream") || ciHas(n, "water") || ciHas(n, "_sea");
}

static void triPush(const RTRI *t)
{
    if (s_nTri == s_capTri) {
        int cap = s_capTri ? s_capTri * 2 : 16384;
        RTRI *q = (RTRI *)realloc(s_tri, (size_t)cap * sizeof(RTRI));
        if (!q)
            return;
        s_tri = q, s_capTri = cap;
    }
    s_tri[s_nTri++] = *t;
}

/* a level object's triangles; blended: the pass of the blended objects (after the solid ones) */
static void scanObj(const R3DOBJ *o, int blended)
{
    int fi, c, k, sea = g_drvIsSea && g_drvIsSea(o);
    int bl = (o->draw & 1) != 0;
    if (!o->faces || !o->verts)
        return;
    if (!sea && o->nFaces && o->faces[0].nLayers && o->faces[0].tex && o->faces[0].tex[0])
        sea = waterTex(o->faces[0].tex[0]->name);
    if ((o->flags & 0xe) && !sea)   /* (water.c hides the sea's meshes from the level's pass and draws them itself) */
        return;
    if (sea)
        bl = 0;
    if (bl != blended || (bl && !objVertexLit(o)))      /* (leaves, glass, glows: the rain goes through) */
        return;
    for (fi = 0; fi < o->nFaces; fi++) {
        const R3DFACE *f = &o->faces[fi];
        const TEXTURE *t = NULL;
        RTRI r;
        float w[64][3];
        if (f->n < 3 || f->n > 64 || !f->idx)
            continue;
        for (k = 0; f->tex && k < f->nLayers && !t; k++)
            if (f->tex[k] && !(f->tex[k]->state & 0x10))
                t = f->tex[k];
        if (t && (skyTex(t->name) || !_strnicmp(t->name, "coast", 5)))      /* (the surf's clear strips: the rain goes through) */
            continue;
        r.kind = (unsigned char)(sea ? RK_WATER : t ? texKindOf(t, o) : RK_HARD);
        if (t && !sea && waterTex(t->name))
            r.kind = RK_WATER;
        r.blend = (unsigned char)bl;
        for (c = 0; c < f->n; c++)
            worldOf(o, f->idx[c], w[c]);
        for (c = 1; c + 1 < f->n; c++) {
            int cs[3];
            float ny;
            cs[0] = 0, cs[1] = c, cs[2] = c + 1;
            for (k = 0; k < 3; k++) {
                memcpy(r.p[k], w[cs[k]], 12);
                r.a[k] = bl && o->vcolor ? (float)((unsigned)o->vcolor[f->idx[cs[k]]] >> 24) / 255.0f : 1.0f;
            }
            ny = (r.p[1][2] - r.p[0][2]) * (r.p[2][0] - r.p[0][0]) - (r.p[1][0] - r.p[0][0]) * (r.p[2][2] - r.p[0][2]);
            {
                float a[3], b[3], cr[3];
                for (k = 0; k < 3; k++)
                    a[k] = r.p[1][k] - r.p[0][k], b[k] = r.p[2][k] - r.p[0][k];
                cross3(a, b, cr);
                r.steep = fabsf(cr[1]) < 0.35f * sqrtf(dot3(cr, cr));
                r.up = o->normals ? o->normals[fi][1] * (o->flags & 0x10 ? 1.0f : o->world[5]) > 0.0f || !o->normals[fi][1] : 1;
            }
            if (fabsf(ny) > 1e-7f && !(bl && fabsf(ny) < 1e-4f))
                triPush(&r);
            else if (!bl && !sea) {
                if (s_nVert == s_capVert) {
                    int cap = s_capVert ? s_capVert * 2 : 8192;
                    RTRI *q = (RTRI *)realloc(s_vert, (size_t)cap * sizeof(RTRI));
                    if (!q)
                        continue;
                    s_vert = q, s_capVert = cap;
                }
                s_vert[s_nVert++] = r;
            }
        }
    }
}

static void scanTree(const R3DOBJ *o, int blended, int depth)
{
    const R3DOBJ *first, *c;
    if (!o || depth > 64)
        return;
    scanObj(o, blended);
    if (!(first = o->child))
        return;
    c = first;
    do {
        scanTree(c, blended, depth + 1);
        c = c->next;
    } while (c && c != first);
}

static int tileRange(const RTRI *t, int *r)
{
    float x0 = t->p[0][0], x1 = x0, z0 = t->p[0][2], z1 = z0;
    int k;
    for (k = 1; k < 3; k++) {
        x0 = min(x0, t->p[k][0]), x1 = max(x1, t->p[k][0]);
        z0 = min(z0, t->p[k][2]), z1 = max(z1, t->p[k][2]);
    }
    if (!(x1 > -1000.0f && x0 < 1000.0f && z1 > -1000.0f && z0 < 1000.0f))
        return 0;
    r[0] = max((int)floorf(x0 / TILE_M) + GRID / 2, 0), r[1] = min((int)floorf(x1 / TILE_M) + GRID / 2, GRID - 1);
    r[2] = max((int)floorf(z0 / TILE_M) + GRID / 2, 0), r[3] = min((int)floorf(z1 / TILE_M) + GRID / 2, GRID - 1);
    return 1;
}

static void levelFree(void)
{
    int i;
    free(s_tri), free(s_vert), free(s_tileAt), free(s_tileTri);
    s_vert = NULL, s_nVert = s_capVert = 0;
    s_tri = NULL, s_tileAt = s_tileTri = NULL;
    s_nTri = s_capTri = 0;
    for (i = 0; i < VIEWS; i++)
        memset(s_map[i].have, 0x7f, sizeof(s_map[i].have));
}

static void levelScan(const R3DOBJ *env)
{
    int i, x, z, r[4], n = 0, pass, kinds[RK_NONE + 1];
    long long t0 = platCounter();
    memset(s_kindOf, 0, sizeof(s_kindOf));
    levelFree();
    scanTree(env, 0, 0);
    scanTree(env, 1, 0);
    s_tileAt = (int *)calloc(GRID * GRID + 1, sizeof(int));
    if (!s_tileAt || !s_nTri)
        return;
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < s_nTri; i++)
            if (tileRange(&s_tri[i], r))
                for (z = r[2]; z <= r[3]; z++)
                    for (x = r[0]; x <= r[1]; x++) {
                        if (!pass)
                            s_tileAt[z * GRID + x + 1]++;
                        else
                            s_tileTri[s_tileAt[z * GRID + x]++] = i;
                    }
        if (!pass) {
            for (i = 0; i < GRID * GRID; i++)
                s_tileAt[i + 1] += s_tileAt[i];
            n = s_tileAt[GRID * GRID];
            if (!(s_tileTri = (int *)malloc(((size_t)n + 1) * sizeof(int))))
                return;
        } else {                    /* (the fill moved each start to its end) */
            memmove(s_tileAt + 1, s_tileAt, GRID * GRID * sizeof(int));
            s_tileAt[0] = 0;
        }
    }
    memset(kinds, 0, sizeof(kinds));
    for (i = 0; i < s_nTri; i++)
        kinds[s_tri[i].kind]++;
    logMsg("Rain: %s: %i triangles from above in %.0f ms (hard %i metal %i wood %i sand %i wet %i gravel %i water %i "
           "plants %i none %i)", g_scene->name, s_nTri,
           (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq(), kinds[0], kinds[1], kinds[2], kinds[3],
           kinds[4], kinds[5], kinds[6], kinds[7], kinds[8]);
}

/* a triangle from above into n x n cells of size cell at x0, z0 (the higher wins; a blended layer lies on the solid one
 * of the same place where it is mostly there) */
static void rasterTri(const RTRI *t, float (*out)[2], float x0, float z0, float cell, int n)
{
    float ax = (t->p[0][0] - x0) / cell - 0.5f, az = (t->p[0][2] - z0) / cell - 0.5f,
          bx = (t->p[1][0] - x0) / cell - 0.5f, bz = (t->p[1][2] - z0) / cell - 0.5f,
          cx = (t->p[2][0] - x0) / cell - 0.5f, cz = (t->p[2][2] - z0) / cell - 0.5f, area, ia;
    int ix0, ix1, iz0, iz1, x, z;
    area = (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
    if (fabsf(area) < 1e-9f)
        return;
    ia = 1.0f / area;
    ix0 = (int)ceilf(max(min(ax, min(bx, cx)), 0.0f)), ix1 = (int)floorf(min(max(ax, max(bx, cx)), (float)(n - 1)));
    iz0 = (int)ceilf(max(min(az, min(bz, cz)), 0.0f)), iz1 = (int)floorf(min(max(az, max(bz, cz)), (float)(n - 1)));
    for (z = iz0; z <= iz1; z++) {
        for (x = ix0; x <= ix1; x++) {
            float fx = (float)x, fz = (float)z;
            float u = ((bx - fx) * (cz - fz) - (bz - fz) * (cx - fx)) * ia;
            float v = ((cx - fx) * (az - fz) - (cz - fz) * (ax - fx)) * ia, w = 1.0f - u - v, y;
            float *o = out[z * n + x];
            if (u < -1e-4f || v < -1e-4f || w < -1e-4f)
                continue;
            y = u * t->p[0][1] + v * t->p[1][1] + w * t->p[2][1];
            if (t->blend) {
                if (u * t->a[0] + v * t->a[1] + w * t->a[2] < 0.5f || y < o[0] - 0.03f)
                    continue;
            } else if (y <= o[0])
                continue;
            o[0] = max(y, o[0]), o[1] = (float)t->kind;
        }
    }
}

static int mapMake(ID3D11Device *dev, WMAP *m)
{
    D3D11_TEXTURE2D_DESC td;
    if (m->srv && m->dsrv)
        return 1;
    if (!m->h && !(m->h = (float (*)[2])malloc((size_t)MAP_N * MAP_N * sizeof(float[2]))))
        return 0;
    memset(m->have, 0x7f, sizeof(m->have));
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = MAP_N;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32G32_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &m->tex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)m->tex, NULL, &m->srv)))
        return 0;
    td.Width = td.Height = 256;
    td.Format = DXGI_FORMAT_R32_FLOAT;
    if (FAILED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &m->dtex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)m->dtex, NULL, &m->dsrv)))
        return 0;
    m->dynAt = 0.0f;
    return 1;
}

/* the tiles the window has come to */
static void mapMove(ID3D11DeviceContext *ctx, WMAP *m, const float *eye)
{
    int cx = (int)floorf(eye[0] / TILE_M + 0.5f), cz = (int)floorf(eye[2] / TILE_M + 0.5f), x, z, i;
    m->mid[0] = (float)cx * TILE_M, m->mid[1] = (float)cz * TILE_M;
    for (z = cz - 4; z < cz + 4; z++)
        for (x = cx - 4; x < cx + 4; x++) {
            int *h = m->have[z & 7][x & 7], gx = x + GRID / 2, gz = z + GRID / 2;
            D3D11_BOX box;
            if (h[0] == x && h[1] == z)
                continue;
            h[0] = x, h[1] = z;
            for (i = 0; i < TILE * TILE; i++)
                s_tileH[i][0] = -1e9f, s_tileH[i][1] = (float)RK_NONE;
            if (s_tileTri && gx >= 0 && gz >= 0 && gx < GRID && gz < GRID)
                for (i = s_tileAt[gz * GRID + gx]; i < s_tileAt[gz * GRID + gx + 1]; i++)
                    rasterTri(&s_tri[s_tileTri[i]], s_tileH, (float)x * TILE_M, (float)z * TILE_M, 0.0625f, TILE);
            box.left = (UINT)(x & 7) * TILE, box.top = (UINT)(z & 7) * TILE;
            box.right = box.left + TILE, box.bottom = box.top + TILE, box.front = 0, box.back = 1;
            for (i = 0; i < TILE; i++)
                memcpy(m->h[(box.top + i) * MAP_N + box.left], s_tileH[i * TILE], sizeof(float[2]) * TILE);
            ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)m->tex, 0, &box, s_tileH,
                                                  sizeof(float[2]) * TILE, 0);
        }
}

/* the level's height from above at x, z in a view's window; 0 outside it */
static int mapAt(const WMAP *m, float x, float z, float *h, int *kind)
{
    const float *c;
    if (!m->h || !m->srv || fabsf(x - m->mid[0]) > 27.9f || fabsf(z - m->mid[1]) > 27.9f)
        return 0;
    c = m->h[((int)floorf(z * 16.0f) & (MAP_N - 1)) * MAP_N + ((int)floorf(x * 16.0f) & (MAP_N - 1))];
    if (c[0] < -1e8f)
        return 0;
    *h = c[0];
    if (kind)
        *kind = (int)c[1];
    return 1;
}

static float s_seaOff, s_seaLev;

/* (g_drvIsSea is there with the water's reflections only: the texture's name tells) */
static int seaMesh(const R3DOBJ *o)
{
    return o->nFaces && o->faces && o->faces[0].nLayers && o->faces[0].tex && o->faces[0].tex[0] && o->verts &&
           waterTex(o->faces[0].tex[0]->name);
}

/* the surf's strips, clear over the sand (the only textured ones water.c draws that are no water to land on) */
static int surfMesh(const R3DOBJ *o)
{
    return !_strnicmp(o->name, "coast", 5) || (o->nFaces && o->faces && o->faces[0].nLayers && o->faces[0].tex &&
                                               o->faces[0].tex[0] && !_strnicmp(o->faces[0].tex[0]->name, "coast", 5));
}

static const WMAP *s_dynOver;       /* water whose first face names no texture (another LOD of the sea by the shore):
                                     * it goes in only where the scan found water, else it might be a clear edge */
static int s_dynTris, s_dynSea;        /* (s_dynSea: a water mesh is on its way into the map) */
#define SEA_UP 10000.0f              /* added to the heights of the water: marks them as such */

static void dynTree(const R3DOBJ *o, const float *mid, int depth)
{
    const R3DOBJ *first, *c;
    int fi, k, j, x, z;
    if (!o || depth > 32 || (!s_dynSea && (o->flags & 6)) || s_dynTris > 12000)
        return;
    if (o->faces && o->verts && (s_dynSea || (!(o->draw & 1) && !(o->flags & 8))))
        for (fi = 0; fi < o->nFaces; fi++) {
            const R3DFACE *f = &o->faces[fi];
            RTRI t;
            if (f->n < 3 || !f->idx)
                continue;
            for (j = 1; j + 1 < f->n; j++) {
                float x0, x1, z0, z1, ax, az, bx, bz, cx, cz, ar;
                worldOf(o, f->idx[0], t.p[0]), worldOf(o, f->idx[j], t.p[1]), worldOf(o, f->idx[j + 1], t.p[2]);
                s_dynTris++;
                ax = (t.p[0][0] - mid[0]) * 8.0f + 127.5f, az = (t.p[0][2] - mid[1]) * 8.0f + 127.5f;
                bx = (t.p[1][0] - mid[0]) * 8.0f + 127.5f, bz = (t.p[1][2] - mid[1]) * 8.0f + 127.5f;
                cx = (t.p[2][0] - mid[0]) * 8.0f + 127.5f, cz = (t.p[2][2] - mid[1]) * 8.0f + 127.5f;
                x0 = max(min(ax, min(bx, cx)), 0.0f), x1 = min(max(ax, max(bx, cx)), 255.0f);
                z0 = max(min(az, min(bz, cz)), 0.0f), z1 = min(max(az, max(bz, cz)), 255.0f);
                ar = (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
                if (fabsf(ar) < 1e-6f)
                    continue;
                for (z = (int)ceilf(z0); z <= (int)z1; z++)
                    for (x = (int)ceilf(x0); x <= (int)x1; x++) {
                        float u = ((bx - x) * (cz - z) - (bz - z) * (cx - x)) / ar,
                              v = ((cx - x) * (az - z) - (cz - z) * (ax - x)) / ar, w = 1.0f - u - v, y, *d;
                        if (u < 0.0f || v < 0.0f || w < 0.0f)
                            continue;
                        y = u * t.p[0][1] + v * t.p[1][1] + w * t.p[2][1];
                        d = &s_dyn[(((int)(mid[1] * 8.0f) + z - 128) & 255) * 256 + (((int)(mid[0] * 8.0f) + x - 128) & 255)];
                        if (s_dynOver) {
                            float h;
                            int kind;
                            if (!mapAt(s_dynOver, mid[0] + ((float)x - 127.5f) / 8.0f, mid[1] + ((float)z - 127.5f) / 8.0f,
                                       &h, &kind) || kind != RK_WATER)
                                continue;
                        }
                        if (!s_dynSea)
                            *d = max(*d, y);
                        else if (y > (*d > 0.5f * SEA_UP ? *d - SEA_UP : *d))      /* (a boat stays above) */
                            *d = y + SEA_UP;
                    }
            }
        }
    if (s_dynSea || !(first = o->child))
        return;
    c = first;
    for (k = 0; c && k < 4096; k++) {
        dynTree(c, mid, depth + 1);
        if ((c = c->next) == first)
            break;
    }
}

/* the moving objects near the eye (the cars have their own water; what stands on a car would shield it) */
static void dynMap(ID3D11DeviceContext *ctx, WMAP *m, const float *eye)
{
    int i;
    if (m->dynAt > 0.0f && fabsf(s_clock - m->dynAt) < 0.1f)   /* (ten times a second, whatever the frame rate) */
        return;
    m->dynAt = s_clock;
    m->dmid[0] = floorf(eye[0]), m->dmid[1] = floorf(eye[2]);
    for (i = 0; i < 256 * 256; i++)
        s_dyn[i] = -1e9f;
    s_dynTris = 0;
    for (i = 0; g_scene && i < R3D_INSTANCES; i++) {
        R3DINST *in = &g_scene->instances[i];
        float dx, dz, r;
        if (!in->magic || (in->flags & 3) || !in->root)
            continue;
        r = in->sphere[3];
        dx = in->sphere[0] - eye[0], dz = in->sphere[2] - eye[2];
        if (!(r > 0.08f && r < 15.0f) || dx * dx + dz * dz > (14.0f + r) * (14.0f + r) || racerOfInst(in))
            continue;
        if (ciHas(in->name, "cloud") || ciHas(in->name, "sky") || ciHas(in->name, "sun") || ciHas(in->name, "arrow"))
            continue;
        dynTree(in->root, m->dmid, 0);
    }
    {   /* the sea as its waves leave it now (water.c moves the drawn meshes' vertices); not the surf's thin strips,
         * which are clear over the sand */
        static const R3DOBJ *w[2048];
        static unsigned char shown[2048];
        int n = waterDynMeshes(w, shown, 2048);
        s_dynSea = 1;
        s_dynTris = 0;
        for (i = 0; i < n; i++)
            if (shown[i] && w[i]->verts && !surfMesh(w[i])) {
                s_dynOver = seaMesh(w[i]) ? NULL : m;
                dynTree(w[i], m->dmid, 0);
            }
        s_dynSea = 0;
        s_dynOver = NULL;
        /* how far the drawn sea lies from the scanned one (the rest level): for the water beyond this map */
        {
            float sum = 0.0f, lev = 0.0f, p[3], h;
            int v, cnt = 0, kind;
            for (i = 0; i < n; i++)
                for (v = 0; shown[i] && w[i]->verts && !surfMesh(w[i]) && v < w[i]->nVerts; v++) {
                    worldOf(w[i], v, p);
                    if (mapAt(m, p[0], p[2], &h, &kind) && kind == RK_WATER && fabsf(p[1] - h) < 1.5f)
                        sum += p[1] - h, lev += h, cnt++;
                }
            if (cnt)
                s_seaOff = sum / (float)cnt, s_seaLev = lev / (float)cnt;
        }
    }
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)m->dtex, 0, NULL, s_dyn, 256 * sizeof(float), 0);
}

/* ---- the car's body as a surface to run on ---- */

typedef struct CTRI {
    float v[3][3], n[3];
    float e[3][3];                  /* the inward normal of edge k (v[k] -> v[k + 1]) in the triangle's plane */
    unsigned pn[2];                 /* the normal packed for the drawing, either side */
    int nb[3];                      /* the triangle over edge k (index * 2 + 1 when it is wound the other way), -1 */
    int part;                       /* 0 the body, else CMESH.node[part - 1]'s: an axle, an arm, a spring */
} CTRI;

#define PARTS 32                    /* the moving nodes of a car's suspension */

#define CG 20                       /* the ray grid's cells along the longest side */
typedef struct CMESH {
    CTRI *t;
    int n;
    float lo[3], hi[3], cell;
    int dim[3], *at, *list;
    /* the suspension's nodes (carpose.c turns and stretches them every view): the water on them is kept where the mesh was made and
     * drawn moved with its node, from inv0 (the car's space to the node's then) to where the node is now (move) */
    const R3DOBJ *node[PARTS];
    float inv0[PARTS][16], move[PARTS][16];
    int nPart;
} CMESH;

typedef struct CDROP {
    float p[3], d[3];               /* the place, the way it runs (unit, in the face) */
    float r, v;                     /* its radius (m), its speed (m/s) */
    float from[3];                  /* the streak's piece began here */
    float seed;
    int tri;                        /* < 0: free */
    signed char side;               /* the wet side: 1 the face's normal, -1 the other */
    unsigned char run;
    short hn, hp;                   /* the drops before and after it in its hash cell (CARW.hash), -1 none */
    int hc;
} CDROP;

typedef struct CSEG { float a[3], b[3], n[3], r, t0, t1; int part; } CSEG;   /* a streak's piece: its ends' times */
typedef struct CEVT { float p[3], n[3], r, t; int part; } CEVT;               /* a drop's splash on the body */

#define MAX_DROPS 3200
#define MAX_SEGS 3600
#define MAX_EVT 96
#define MAX_DRIP 128
#define STREAK_LIFE 1.8f
#define CARS 16

typedef struct CARW {
    const struct COLLOBJ *car;
    const R3DINST *inst;            /* the drawn model the mesh is made of */
    CMESH m;
    CDROP *drop;
    CSEG *seg;
    short *hash;                    /* the drops by 8 mm cells: the first of each */
    short run[MAX_DROPS];           /* the running drops */
    int nRun;
    ID3D11Buffer *stand;            /* the standing drops' vertices, made again every fourth step */
    ID3D11ShaderResourceView *standSrv;
    int nStand;
    unsigned standAt;
    int nSeg, cap;
    CEVT evt[MAX_EVT];
    int nEvt;
    float wet, cover, land;         /* the film, what covers it 0 .. 1, drops due */
    float vel[3], acc[3];
    int seen, runs;                 /* seen: near enough, inView: in one of the views */
    int inView;
    unsigned nStep;
    float due, dt4[4], last4;       /* the time not yet stepped; of the last four steps */
    float dist, now[3];             /* (the log: the pull's sine at the body's top ..) */
    struct SNOWGRID *snow;          /* (Snow3D, nsnowcar.h) */
} CARW;

typedef struct DRIP { float p[3], v[3], r, t; } DRIP;

static CARW s_car[CARS];
static float eyes2(const float *p);    /* nrwater.h */
static DRIP s_drip[MAX_DRIP];
static int s_nDrip;

static void meshFree(CMESH *m)
{
    free(m->t), free(m->at), free(m->list);
    memset(m, 0, sizeof(*m));
}

static void snowGridFree(CARW *c);
static void snowGridMake(CARW *c, struct COLLOBJ *obj, const float *keep, float most);
static void snowCarStep(CARW *c, const float *m, const float *vel, float dt);
static const float *snowKept(const CARW *c, float *most);
static void snowCarAway(int i, const float *m, const float *vel, float dt, int away);
static void snowCarsNew(void);
static int s_snowing;               /* this view is drawn for the snow, not the rain */

static void carFree(CARW *c)
{
    snowGridFree(c);
    meshFree(&c->m);
    free(c->drop), free(c->seg), free(c->hash);
    RELEASE(c->standSrv, ID3D11ShaderResourceView);
    RELEASE(c->stand, ID3D11Buffer);
    memset(c, 0, sizeof(*c));
}

static int s_meshCap;

static int invert4(const float *m, float *o);

/* a node's matrix in the car's space (row vectors) */
static int nodeIn(const R3DOBJ *o, const float *im, float *out)
{
    float inv[16];
    int r, c;
    if (!invert4(im, inv))
        return 0;
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            out[r * 4 + c] = o->world[r * 4] * inv[c] + o->world[r * 4 + 1] * inv[4 + c] + o->world[r * 4 + 2] * inv[8 + c] +
                             o->world[r * 4 + 3] * inv[12 + c];
    return 1;
}

/* how far each suspension node has moved since the mesh was made */
static void partsMove(CMESH *m, const float *im)
{
    int i, r, c;
    for (i = 0; i < m->nPart; i++) {
        float now[16];
        if (!nodeIn(m->node[i], im, now))
            continue;
        for (r = 0; r < 4; r++)
            for (c = 0; c < 4; c++)
                m->move[i][r * 4 + c] = m->inv0[i][r * 4] * now[c] + m->inv0[i][r * 4 + 1] * now[4 + c] +
                                        m->inv0[i][r * 4 + 2] * now[8 + c] + m->inv0[i][r * 4 + 3] * now[12 + c];
    }
}

/* p (w 1: a place, 0: a direction) of part as it stands now, in the car's space */
static void partAt(const CMESH *m, int part, const float *p, float w, float *out)
{
    const float *q;
    float v[3];
    int k;
    memcpy(v, p, 12);
    if (part < 1 || part > m->nPart) {
        memcpy(out, v, 12);
        return;
    }
    q = m->move[part - 1];
    for (k = 0; k < 3; k++)
        out[k] = v[0] * q[k] + v[1] * q[4 + k] + v[2] * q[8 + k] + w * q[12 + k];
}

static void meshTree(CMESH *m, const R3DOBJ *o, const float *im, int depth, int part)
{
    const R3DOBJ *first, *c;
    int fi, j, k, g;
    if (!o || depth > 32 || (o->flags & 6))
        return;
    if (m->nPart < PARTS && (ciHas(o->name, "AXLE") || !_strnicmp(o->name, "SPRING", 6))) {
        float r0[16];
        if (nodeIn(o, im, r0) && invert4(r0, m->inv0[m->nPart])) {
            m->node[m->nPart++] = o;
            part = m->nPart;
        }
    }
    if (o->faces && o->verts && !(o->flags & 8) && _strnicmp(o->name, "WHEEL_", 6) && !ciHas(o->name, "ANTENNA") &&
        !ciHas(o->name, "_shd") && !ciHas(o->name, "shadow"))
        for (fi = 0; fi < o->nFaces; fi++) {
            const R3DFACE *f = &o->faces[fi];
            if (f->n < 3 || !f->idx || (f->tex && f->nLayers && f->tex[0] && ciHas(f->tex[0]->name, "_shd")))
                continue;
            for (j = 1; j + 1 < f->n; j++) {
                int ci[3];
                CTRI *t;
                float u[3], v[3];
                ci[0] = 0, ci[1] = j, ci[2] = j + 1;
                if (m->n == s_meshCap) {
                    int cap = s_meshCap ? s_meshCap * 2 : 1024;
                    CTRI *q = (CTRI *)realloc(m->t, (size_t)cap * sizeof(CTRI));
                    if (!q)
                        return;
                    m->t = q, s_meshCap = cap;
                }
                t = &m->t[m->n];
                t->part = part;
                for (k = 0; k < 3; k++) {
                    float w[3], d[3];
                    worldOf(o, f->idx[ci[k]], w);
                    for (g = 0; g < 3; g++)
                        d[g] = w[g] - im[12 + g];
                    for (g = 0; g < 3; g++)
                        t->v[k][g] = dot3(d, im + 4 * g) / dot3(im + 4 * g, im + 4 * g);
                }
                for (k = 0; k < 3; k++)
                    u[k] = t->v[1][k] - t->v[0][k], v[k] = t->v[2][k] - t->v[0][k];
                cross3(u, v, t->n);
                if (unit3(t->n) < 1e-8f)
                    continue;
                m->n++;
            }
        }
    if (!(first = o->child))
        return;
    c = first;
    do {
        meshTree(m, c, im, depth + 1, part);
        c = c->next;
    } while (c && c != first);
}

typedef struct EDGE { unsigned long long a, b; int id; } EDGE;

static int edgeCmp(const void *x, const void *y)
{
    const EDGE *a = (const EDGE *)x, *b = (const EDGE *)y;
    return a->a < b->a ? -1 : a->a > b->a ? 1 : a->b < b->b ? -1 : a->b > b->b ? 1 : a->id - b->id;
}

static unsigned long long vkey(const float *p)     /* (0.4 mm) */
{
    int k;
    unsigned long long r = 0;
    for (k = 0; k < 3; k++)
        r = r << 21 | (unsigned long long)(((int)floorf(p[k] * 2500.0f + 0.5f) + 0x100000) & 0x1fffff);
    return r;
}

static unsigned packN(const float *n);

static int cellAxis(const CMESH *m, float x, int k)
{
    int i = (int)((x - m->lo[k]) / m->cell);
    return i < 0 ? 0 : i >= m->dim[k] ? m->dim[k] - 1 : i;
}

static int meshMake(CMESH *m, const R3DINST *inst)
{
    EDGE *ed;
    int i, k, n, pass, x, y, z;
    float ext;
    meshFree(m);
    s_meshCap = 0;
    meshTree(m, inst->root, inst->matrix, 0, 0);
    partsMove(m, inst->matrix);
    if (m->n < 8) {
        meshFree(m);
        return 0;
    }
    for (k = 0; k < 3; k++)
        m->lo[k] = 1e30f, m->hi[k] = -1e30f;
    ed = (EDGE *)malloc((size_t)m->n * 3 * sizeof(EDGE));
    if (!ed)
        return 0;
    for (i = 0; i < m->n; i++) {
        CTRI *t = &m->t[i];
        for (k = 0; k < 3; k++) {
            const float *a = t->v[k], *b = t->v[(k + 1) % 3];
            float d[3];
            int j;
            unsigned long long ka = vkey(a), kb = vkey(b);
            for (j = 0; j < 3; j++) {
                d[j] = b[j] - a[j];
                m->lo[j] = min(m->lo[j], a[j]), m->hi[j] = max(m->hi[j], a[j]);
            }
            cross3(t->n, d, t->e[k]);
            unit3(t->e[k]);
            t->nb[k] = -1;
            ed[i * 3 + k].a = min(ka, kb), ed[i * 3 + k].b = max(ka, kb);
            ed[i * 3 + k].id = (i * 3 + k) * 2 + (ka > kb);
        }
    }
    qsort(ed, (size_t)m->n * 3, sizeof(EDGE), edgeCmp);
    for (i = 0; i < m->n * 3; i = n) {
        int a, b;
        float best;
        for (n = i + 1; n < m->n * 3 && ed[n].a == ed[i].a && ed[n].b == ed[i].b; n++)
            ;
        /* (more than two faces at an edge, or doubled ones: each takes the one that goes on straightest) */
        for (a = i; a < n; a++) {
            CTRI *ta = &m->t[(ed[a].id >> 1) / 3];
            int ea = (ed[a].id >> 1) % 3;
            best = -2.0f;
            for (b = i; b < n; b++) {
                int tb = (ed[b].id >> 1) / 3, eb = (ed[b].id >> 1) % 3, flip = (ed[a].id & 1) == (ed[b].id & 1);
                float c;
                if (tb == (ed[a].id >> 1) / 3)
                    continue;
                c = -dot3(ta->e[ea], m->t[tb].e[eb]);
                if (c < -0.999f)
                    continue;       /* (folded back on itself: the face's other side) */
                if (c > best)
                    best = c, ta->nb[ea] = tb * 2 + flip;
            }
        }
    }
    free(ed);
    ext = max(m->hi[0] - m->lo[0], max(m->hi[1] - m->lo[1], m->hi[2] - m->lo[2]));
    m->cell = ext / CG;
    for (k = 0; k < 3; k++) {
        m->lo[k] -= 1e-4f;
        m->dim[k] = (int)((m->hi[k] - m->lo[k]) / m->cell) + 1;
    }
    n = m->dim[0] * m->dim[1] * m->dim[2];
    if (!(m->at = (int *)calloc((size_t)n + 1, sizeof(int))))
        return 0;
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < m->n; i++) {
            int a[3], b[3];
            for (k = 0; k < 3; k++) {
                const CTRI *t = &m->t[i];
                a[k] = cellAxis(m, min(t->v[0][k], min(t->v[1][k], t->v[2][k])) - 1e-5f, k);
                b[k] = cellAxis(m, max(t->v[0][k], max(t->v[1][k], t->v[2][k])) + 1e-5f, k);
            }
            for (z = a[2]; z <= b[2]; z++)
                for (y = a[1]; y <= b[1]; y++)
                    for (x = a[0]; x <= b[0]; x++) {
                        int c = (z * m->dim[1] + y) * m->dim[0] + x;
                        if (!pass)
                            m->at[c + 1]++;
                        else
                            m->list[m->at[c]++] = i;
                    }
        }
        if (!pass) {
            for (i = 0; i < n; i++)
                m->at[i + 1] += m->at[i];
            if (!(m->list = (int *)malloc(((size_t)m->at[n] + 1) * sizeof(int))))
                return 0;
        } else {
            memmove(m->at + 1, m->at, (size_t)n * sizeof(int));
            m->at[0] = 0;
        }
    }
    for (i = 0; i < m->n; i++) {
        float q[3];
        for (k = 0; k < 3; k++)
            q[k] = -m->t[i].n[k];
        m->t[i].pn[0] = packN(m->t[i].n), m->t[i].pn[1] = packN(q);
    }
    return 1;
}

/* the first triangle a ray meets: its index (-1 none), the place */
static int meshRay(const CMESH *m, const float *o, const float *d, float tMax, float *hit)
{
    float t0 = 0.0f, t1 = tMax, next[3], step[3], best = 1e30f, p[3];
    int c[3], s[3], k, res = -1, guard;
    for (k = 0; k < 3; k++) {
        if (fabsf(d[k]) < 1e-9f) {
            if (o[k] < m->lo[k] || o[k] > m->hi[k])
                return -1;
        } else {
            float a = (m->lo[k] - o[k]) / d[k], b = (m->hi[k] - o[k]) / d[k];
            t0 = max(t0, min(a, b)), t1 = min(t1, max(a, b));
        }
    }
    if (t0 > t1)
        return -1;
    for (k = 0; k < 3; k++) {
        p[k] = o[k] + d[k] * t0;
        c[k] = cellAxis(m, p[k], k);
        s[k] = d[k] > 0.0f ? 1 : -1;
        step[k] = fabsf(d[k]) < 1e-9f ? 1e30f : m->cell / fabsf(d[k]);
        next[k] = fabsf(d[k]) < 1e-9f ? 1e30f
                                      : (m->lo[k] + (float)(c[k] + (s[k] > 0)) * m->cell - o[k]) / d[k];
    }
    for (guard = 0; guard < 200; guard++) {
        int cell = (c[2] * m->dim[1] + c[1]) * m->dim[0] + c[0], i, a;
        for (i = m->at[cell]; i < m->at[cell + 1]; i++) {
            const CTRI *t = &m->t[m->list[i]];
            float dn = dot3(d, t->n), q[3], tt;
            if (fabsf(dn) < 1e-7f)
                continue;
            for (k = 0; k < 3; k++)
                q[k] = t->v[0][k] - o[k];
            tt = dot3(q, t->n) / dn;
            if (tt < 0.0f || tt >= best || tt > tMax)
                continue;
            for (a = 0; a < 3; a++) {
                for (k = 0; k < 3; k++)
                    q[k] = o[k] + d[k] * tt - t->v[a][k];
                if (dot3(q, t->e[a]) < 0.0f)
                    break;
            }
            if (a == 3)
                best = tt, res = m->list[i];
        }
        a = next[0] < next[1] ? next[0] < next[2] ? 0 : 2 : next[1] < next[2] ? 1 : 2;
        if (best <= next[a] || next[a] > t1)
            break;
        c[a] += s[a];
        if (c[a] < 0 || c[a] >= m->dim[a])
            break;
        next[a] += step[a];
    }
    if (res >= 0)
        for (k = 0; k < 3; k++)
            hit[k] = o[k] + d[k] * best;
    return res;
}

/* ---- the real drops near the camera (nrainhlsl.h "the real drops": the same arithmetic) ---- */

#define CELL_M 0.021f
#define BLOCK_M (6.0f * CELL_M)
#define NEAR_N 64                   /* blocks along the window: 8 m */
#define DOWN_M 9.0f                 /* the last part of a drop's way that is shown */
#define MAX_NEAR 16384

typedef struct NEARD { unsigned bx, bz, k, pad; } NEARD;
static NEARD s_fall1[MAX_NEAR], s_land[MAX_NEAR];
static int s_nFall1, s_nLand;
static float s_hist[64];            /* the strength at each whole second (mod 64) */
static int s_histAt;
static NEARD s_dead[256];           /* the drops a car has taken (by hash): no splash on the ground */

static unsigned deadSlot(const NEARD *e)
{
    return (e->bx * 31u ^ e->bz * 57u ^ e->k * 101u) & 255u;
}

static float slotLen(void)          /* a block's slot (s): 63 drops a square metre and second, the storm twice */
{
    return s_storm > 0.0f ? 0.5f : 1.0f;
}

static unsigned rh(unsigned n)
{
    n = (n ^ 61u) ^ (n >> 16), n *= 9u, n ^= n >> 4, n *= 0x27d4eb2du, n ^= n >> 15;
    return n;
}

static unsigned ih(int x, int z, unsigned k)
{
    return rh((unsigned)x * 73856093u ^ (unsigned)z * 19349663u ^ k * 83492791u);
}

static float hf(unsigned h)
{
    return (float)(h & 0xffffffu) * (1.0f / 16777216.0f);
}

/* a drop's size of its even random number u, the rain's strength when it set out (nraindrop.h sizeOf, fallOf) */
static float sizeOf(float u, float str)
{
    return s_sz[0] + (s_sz[1] - s_sz[0]) * powf(max(u, 1e-5f), s_sz[2] * (0.5f + 0.5f * clampf(str * 1.6f, 0.0f, 1.0f)));
}

static float fallOf(float s)
{
    return 0.55f + 0.75f * sqrtf(s);
}

/* a listed drop's place, size and age now */
static void nearAt(const NEARD *e, float *x, float *z, float *big, float *age)
{
    static const unsigned mulA[12] = {1, 5, 7, 11, 13, 17, 19, 23, 25, 29, 31, 35};
    unsigned h = ih((int)e->bx, (int)e->bz, 0xabcdu), idx = (mulA[h % 12u] * (e->k % 36u) + (h >> 8) % 36u) % 36u;
    int cx = (int)e->bx * 6 + (int)(idx % 6u), cz = (int)e->bz * 6 + (int)(idx / 6u);
    unsigned p = ih(cx, cz, e->k + 0x900u);
    float t0 = ((float)e->k - (float)(h >> 16) * (1.0f / 65536.0f)) * slotLen(), tb = t0 - DOWN_M / s_fall;
    *x = ((float)cx + 0.2f + 0.6f * hf(p)) * CELL_M, *z = ((float)cz + 0.2f + 0.6f * hf(rh(p + 1u))) * CELL_M;
    *big = sizeOf(hf(rh(p + 2u)), tb < 0.0f ? 0.0f : s_hist[(unsigned)tb & 63u]);
    *age = s_clock - t0;
}

typedef struct BLOCKH { int x, z; unsigned h, on; } BLOCKH;
static BLOCKH s_blockH[NEAR_N][NEAR_N];

/* the drops on their way down or just landed in the window round the eye */
static void nearList(const float *eye, const float *fwd, float *tie)
{
    float fx = fwd[0], fz = fwd[2], l = sqrtf(fx * fx + fz * fz), slot = slotLen(), down = DOWN_M / s_fall;
    int bx, bz, x, z;
    if (l > 1e-4f)
        fx /= l, fz /= l;
    bx = (int)floorf((eye[0] + fx * 2.7f) / BLOCK_M), bz = (int)floorf((eye[2] + fz * 2.7f) / BLOCK_M);
    tie[0] = ((float)bx + 0.5f) * BLOCK_M, tie[1] = ((float)bz + 0.5f) * BLOCK_M;
    tie[2] = (float)(NEAR_N / 2) * BLOCK_M, tie[3] = 1.0f;
    s_nFall1 = s_nLand = 0;
    for (z = bz - NEAR_N / 2; z < bz + NEAR_N / 2; z++)
        for (x = bx - NEAR_N / 2; x < bx + NEAR_N / 2; x++) {
            float dx = ((float)x + 0.5f) * BLOCK_M - eye[0], dz = ((float)z + 0.5f) * BLOCK_M - eye[2], ph;
            unsigned h;
            int k0, k1, k;
            if (dx * fx + dz * fz < -0.6f)      /* (behind the eye) */
                continue;
            {   /* (the block's hash, kept as the window goes along) */
                BLOCKH *q = &s_blockH[z & (NEAR_N - 1)][x & (NEAR_N - 1)];
                if (q->x != x || q->z != z || !q->on)
                    q->x = x, q->z = z, q->on = 1, q->h = ih(x, z, 0xabcdu);
                h = q->h;
            }
            ph = (float)(h >> 16) * (1.0f / 65536.0f);
            k0 = (int)floorf((s_clock - 0.63f) / slot + ph), k1 = (int)floorf((s_clock + down) / slot + ph);
            for (k = max(k0, 0); k <= k1; k++) {
                float t0 = ((float)k - ph) * slot, tb = t0 - down;
                NEARD e;
                if (tb < 0.0f || hf(ih(x, z, (unsigned)k + 0x5000u)) >= s_hist[(unsigned)tb & 63u])
                    continue;
                e.bx = (unsigned)x, e.bz = (unsigned)z, e.k = (unsigned)k, e.pad = 0;
                if (s_dead[deadSlot(&e)].pad && !memcmp(&s_dead[deadSlot(&e)], &e, 12))
                    continue;
                if (s_clock - t0 < 0.12f && s_nFall1 < MAX_NEAR)
                    s_fall1[s_nFall1++] = e;
                if (s_clock >= t0 && s_nLand < MAX_NEAR)
                    s_land[s_nLand++] = e;
            }
        }
}

/* ---- the water's motion ---- */

#define R_BIG 0.0028f               /* the drop that holds up to about 4 degrees */
#define R_POOL 0.0115f

static unsigned hashCell(int x, int y, int z)
{
    return ((unsigned)x * 73856093u ^ (unsigned)y * 19349663u ^ (unsigned)z * 83492791u) & 8191u;
}
#define HC(v) ((int)floorf((v) * 125.0f))      /* (8 mm cells) */

static void dropLink(CARW *c, int i)
{
    CDROP *d = &c->drop[i];
    d->hc = (int)hashCell(HC(d->p[0]), HC(d->p[1]), HC(d->p[2]));
    d->hp = -1, d->hn = c->hash[d->hc];
    if (d->hn >= 0)
        c->drop[d->hn].hp = (short)i;
    c->hash[d->hc] = (short)i;
}

static void dropUnlink(CARW *c, int i)
{
    CDROP *d = &c->drop[i];
    if (d->hp >= 0)
        c->drop[d->hp].hn = d->hn;
    else
        c->hash[d->hc] = d->hn;
    if (d->hn >= 0)
        c->drop[d->hn].hp = d->hp;
}

static void dropKill(CARW *c, int i)
{
    if (c->drop[i].tri >= 0)
        dropUnlink(c, i);
    c->drop[i].tri = -1, c->drop[i].run = 0;
}

/* the sine of the slope a drop of radius r holds on */
static float holds(float r)
{
    float q = R_BIG / r;
    return clampf(0.070f * q * q, 0.040f, 0.62f);
}

/* the drops i touches go into it (their water adds up); 1 when it took one */
static int takeUp(CARW *c, int i)
{
    CDROP *a = &c->drop[i];
    int x = HC(a->p[0]), y = HC(a->p[1]), z = HC(a->p[2]), dx, dy, dz, j, next, any = 0, span = a->r > 0.006f ? 2 : 1;
    for (dz = -span; dz <= span; dz++)
        for (dy = -span; dy <= span; dy++)
            for (dx = -span; dx <= span; dx++)
                for (j = c->hash[hashCell(x + dx, y + dy, z + dz)]; j >= 0; j = next) {
                    CDROP *b = &c->drop[j];
                    float d[3], s = (a->r + b->r) * 0.82f;
                    int k;
                    next = b->hn;
                    if (j == i || b->tri < 0 || b->r > a->r)
                        continue;
                    for (k = 0; k < 3; k++)
                        d[k] = a->p[k] - b->p[k];
                    if (dot3(d, d) > s * s)
                        continue;
                    /* (a pool spreads: its water lies flat, so the radius grows as the area) */
                    a->r = a->r < 0.004f ? cbrtf(a->r * a->r * a->r + b->r * b->r * b->r)
                                         : sqrtf(a->r * a->r + b->r * b->r * min(b->r / 0.004f, 1.0f));
                    a->r = min(a->r, R_POOL);
                    dropKill(c, j);
                    any = 1;
                }
    return any;
}

static void segAdd(CARW *c, CDROP *d, const float *n, float now)
{
    CSEG *s;
    float l[3];
    int k;
    for (k = 0; k < 3; k++)
        l[k] = d->p[k] - d->from[k];
    if (dot3(l, l) < 1e-8f)
        return;
    s = &c->seg[c->nSeg++ % MAX_SEGS];
    memcpy(s->a, d->from, 12), memcpy(s->b, d->p, 12), memcpy(s->n, n, 12);
    s->r = d->r * 0.72f, s->part = c->m.t[d->tri].part;
    s->t1 = now;
    s->t0 = now - sqrtf(dot3(l, l)) / max(d->v, 0.01f);
    memcpy(d->from, d->p, 12);
}

/* water leaves the body: a drip in the world */
static void dripAdd(const CARW *c, const CDROP *d, const float *m)
{
    DRIP *q = &s_drip[s_nDrip++ % MAX_DRIP];
    float p[3];
    int k;
    partAt(&c->m, c->m.t[d->tri].part, d->p, 1.0f, p);
    for (k = 0; k < 3; k++) {
        q->p[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
        q->v[k] = c->vel[k] * 0.9f + (d->d[0] * m[k] + d->d[1] * m[4 + k] + d->d[2] * m[8 + k]) * d->v;
    }
    q->r = clampf(d->r * 0.6f, 0.0008f, 0.0018f);
    q->t = 0.0f;
}

/* the way down on the wet side of a face: g without its part across the face; its length / 9.81 */
static float slopeOf(const CTRI *t, const float *g, float *dir)
{
    float a = dot3(g, t->n), l;
    int k;
    for (k = 0; k < 3; k++)
        dir[k] = g[k] - t->n[k] * a;
    l = unit3(dir);
    return l / 9.81f;
}

/* a running drop's step over the faces */
static void dropRun(CARW *c, CDROP *d, const float *g, const float *m, float dt, float now)
{
    float left = d->v * dt, n[3];
    int hops, k, last = -1;
    for (hops = 0; hops < 10 && left > 1e-7f; hops++) {
        CTRI *t = &c->m.t[d->tri];
        float best = left, q[3], along;
        int e = -1, nb, side;
        for (k = 0; k < 3; k++) {
            float rate = dot3(d->d, t->e[k]), s;
            int j;
            if (rate >= -1e-6f || k == last)
                continue;
            for (j = 0; j < 3; j++)
                q[j] = d->p[j] - t->v[k][j];
            s = max(dot3(q, t->e[k]), 0.0f) / -rate;
            if (s < best)
                best = s, e = k;
        }
        for (k = 0; k < 3; k++)
            d->p[k] += d->d[k] * best;
        left -= best;
        for (k = 0; k < 3; k++)
            n[k] = t->n[k] * d->side;
        if (e < 0)
            break;
        segAdd(c, d, n, now);
        nb = t->nb[e];
        if (nb < 0) {               /* the body's edge: it falls, or holds where that is no way down */
            if (dot3(d->d, g) > 0.5f) {
                dripAdd(c, d, m);
                dropKill(c, (int)(d - c->drop));
            } else
                d->v = 0.0f;
            return;
        }
        side = nb & 1 ? -d->side : d->side;
        {
            CTRI *u = &c->m.t[nb >> 1];
            float dir[3], ed[3], into, out[3], len;
            int j, back = 0;
            for (j = 0; j < 3 && back == 0; j++)
                if (u->nb[j] >= 0 && u->nb[j] >> 1 == d->tri)
                    back = j + 1;
            for (k = 0; k < 3; k++)
                out[k] = u->n[k] * (float)side;
            if (dot3(out, g) > 0.30f * 9.81f) {     /* round onto an underside: it lets go there */
                dripAdd(c, d, m);
                dropKill(c, (int)(d - c->drop));
                return;
            }
            slopeOf(u, g, dir);
            into = back ? dot3(dir, u->e[back - 1]) : 1.0f;
            if (into > 0.02f) {
                d->tri = nb >> 1, d->side = (signed char)side;
                memcpy(d->d, dir, 12);
                last = back - 1;
            } else {                /* both faces lead into the edge: along the crease */
                for (k = 0; k < 3; k++)
                    ed[k] = t->v[(e + 1) % 3][k] - t->v[e][k];
                len = unit3(ed);
                along = dot3(g, ed);
                if (along < 0.0f)
                    for (k = 0; k < 3; k++)
                        ed[k] = -ed[k];
                if (fabsf(along) < 0.05f * 9.81f || len < 1e-5f) {
                    d->v = 0.0f;    /* a level crease holds the water: a pool grows there */
                    return;
                }
                memcpy(d->d, ed, 12);
                for (k = 0; k < 3; k++)
                    d->p[k] += t->e[e][k] * 2e-5f;
                last = e;
            }
        }
    }
    {   /* a streak's piece every few mm */
        float l[3];
        for (k = 0; k < 3; k++)
            l[k] = d->p[k] - d->from[k];
        if (d->tri >= 0 && dot3(l, l) > 0.005f * 0.005f) {
            for (k = 0; k < 3; k++)
                n[k] = c->m.t[d->tri].n[k] * d->side;
            segAdd(c, d, n, now);
        }
    }
}

/* a drop of the rain on the body; quiet: no splash (the body made wet at once) */
static void dropPut(CARW *c, int t, const float *hit, const float *ray, float r);

static void eventAdd(CARW *c, int t, const float *hit, const float *ray, float r, float now)
{
    CEVT *e;
    float s = dot3(c->m.t[t].n, ray) > 0.0f ? -1.0f : 1.0f;
    int k;
    if (c->nEvt >= MAX_EVT)
        return;
    e = &c->evt[c->nEvt++];
    for (k = 0; k < 3; k++)
        e->p[k] = hit[k], e->n[k] = c->m.t[t].n[k] * s;
    e->r = r, e->t = now, e->part = c->m.t[t].part;
}

/* the real drops near by that meet the car in this frame land on it, where their path meets the body */
static void nearHits(CARW *c, const float *m, const float *vel, float dt)
{
    int i, k, t, b0, b1, b2, b3;
    float up = 2.0f / s_fall + dt, vy, rx = 0.65f + fabsf(s_vel[0]) * up, rz = 0.65f + fabsf(s_vel[2]) * up;
    /* (the blocks a drop can come from, so that only those few are worked out) */
    b0 = (int)floorf((m[12] - rx) / BLOCK_M), b1 = (int)floorf((m[12] + rx) / BLOCK_M);
    b2 = (int)floorf((m[14] - rz) / BLOCK_M), b3 = (int)floorf((m[14] + rz) / BLOCK_M);
    for (i = 0; i < s_nFall1; i++) {
        NEARD *e = &s_fall1[i];
        const WMAP *map = &s_map[0];
        float x, z, big, age, h, p[3], d[3], o[3], ray[3], hit[3], len;
        int kind;
        if ((int)e->bx < b0 || (int)e->bx > b1 || (int)e->bz < b2 || (int)e->bz > b3)
            continue;
        nearAt(e, &x, &z, &big, &age);
        if (age > 0.05f || fabsf(x - s_vel[0] * -min(age, 0.0f) - m[12]) > 0.6f ||
            fabsf(z - s_vel[2] * -min(age, 0.0f) - m[14]) > 0.6f || !mapAt(map, x, z, &h, &kind))
            continue;
        vy = s_vel[1] * fallOf(big);
        p[0] = x + s_vel[0] * age, p[1] = h + vy * age, p[2] = z + s_vel[2] * age;
        if (fabsf(p[1] - m[13]) > 0.7f)
            continue;
        for (k = 0; k < 3; k++)
            d[k] = ((k == 1 ? vy : s_vel[k]) - vel[k]) * dt;    /* (its way against the car's in this frame) */
        for (k = 0; k < 3; k++) {
            const float *ax = m + 4 * k;
            float l2 = dot3(ax, ax), q[3];
            int j;
            for (j = 0; j < 3; j++)
                q[j] = p[j] - d[j] - m[12 + j];
            o[k] = dot3(q, ax) / l2, ray[k] = dot3(d, ax) / l2;
        }
        len = unit3(ray);
        if ((t = meshRay(&c->m, o, ray, len, hit)) < 0)
            continue;
        eventAdd(c, t, hit, ray, 0.0015f + 0.0095f * big, s_clock);
        if (g_modern.carWater)
            dropPut(c, t, hit, ray, min(0.0007f + 0.0032f * big, 0.0036f));
        e->pad = 1;
        s_dead[deadSlot(e)] = *e;
        s_nFall1--;
        *e = s_fall1[s_nFall1], i--;
    }
}

static void dropLand(CARW *c, const float *ray)
{
    float o[3], hit[3], diag = 0.0f, r;
    int k, t;
    for (k = 0; k < 3; k++) {
        o[k] = c->m.lo[k] + (c->m.hi[k] - c->m.lo[k]) * frnd();
        diag += c->m.hi[k] - c->m.lo[k];
    }
    for (k = 0; k < 3; k++)
        o[k] -= ray[k] * diag;
    if ((t = meshRay(&c->m, o, ray, diag * 2.5f, hit)) < 0)
        return;
    r = frnd();
    r = (0.0009f + 0.0019f * r * r) * clampf((s_sz[0] + (s_sz[1] - s_sz[0]) / (s_sz[2] + 1.0f)) / 0.26f, 0.65f, 1.5f);     /* (as
                                     * large as the weather's mean drop: 0.26 = 1.3 mm) */
    /* (no splash: these are the drops too fine to be seen falling. A splash on the body is a real drop's, nearHits) */
    if (g_modern.carWater)
        dropPut(c, t, hit, ray, r);
}

/* a drop of radius r on triangle t of the body */
static void dropPut(CARW *c, int t, const float *hit, const float *ray, float r)
{
    int k, i, free_ = -1, at;
    CDROP *d;
    at = (int)(frnd() * (float)c->cap) % c->cap;
    for (i = 0; i < 24; i++)
        if (c->drop[(at + i) % c->cap].tri < 0) {
            free_ = (at + i) % c->cap;
            break;
        }
    if (free_ < 0) {                /* full: a small one makes room */
        free_ = at;
        for (i = 1; i < 8; i++)
            if (c->drop[(at + i) % c->cap].r < c->drop[free_].r)
                free_ = (at + i) % c->cap;
        if (c->drop[free_].r > 0.002f || c->drop[free_].run)
            return;
    }
    dropKill(c, free_);
    d = &c->drop[free_];
    memset(d, 0, sizeof(*d));
    d->tri = t;
    d->side = dot3(c->m.t[t].n, ray) > 0.0f ? -1 : 1;
    memcpy(d->p, hit, 12), memcpy(d->from, hit, 12);
    d->r = r;
    d->seed = frnd();
    d->d[0] = frnd() - 0.5f, d->d[1] = frnd() - 0.5f, d->d[2] = frnd() - 0.5f;
    {   /* (a direction in the face for its drawing) */
        float a = dot3(d->d, c->m.t[t].n);
        for (k = 0; k < 3; k++)
            d->d[k] -= c->m.t[t].n[k] * a;
        if (unit3(d->d) < 1e-4f)
            memcpy(d->d, c->m.t[t].e[0], 12);
    }
    dropLink(c, free_);
}

static void carStep(CARW *c, const float *m, const float *vel, float dt, float now, float rain)
{
    float ax[3][3], gw[3], g[3], ray[3], rw[3], air[3], sp, a[3];
    int i, j, k;
    for (k = 0; k < 3; k++) {
        memcpy(ax[k], m + 4 * k, 12);
        unit3(ax[k]);
    }
    /* the pull: gravity; the car's own acceleration (smoothed, at most 0.4 g) and the air's push (at most 0.45 g),
     * both second to the slope */
    for (k = 0; k < 3; k++) {
        a[k] = clampf((vel[k] - c->vel[k]) / dt, -40.0f, 40.0f);
        c->acc[k] += (a[k] - c->acc[k]) * min(dt * 6.0f, 1.0f);
        c->vel[k] = vel[k];
        air[k] = (k == 1 ? 0.0f : s_vel[k]) - vel[k];
    }
    sp = sqrtf(dot3(air, air));
    for (k = 0; k < 3; k++)
        gw[k] = (k == 1 ? -9.81f : 0.0f) - clampf(c->acc[k] * 0.5f, -3.9f, 3.9f) +
                (sp > 0.1f ? air[k] / sp * min(0.022f * sp * sp, 4.4f) : 0.0f);
    for (k = 0; k < 3; k++)
        rw[k] = s_vel[k] - vel[k];
    for (k = 0; k < 3; k++)
        g[k] = dot3(gw, ax[k]), ray[k] = dot3(rw, ax[k]);
    unit3(ray);
    memcpy(c->now, g, 12);
    /* the rain on it; the film */
    if (rain > 0.0f) {
        c->land += dt * rain * (1.0f - c->cover) * (float)c->cap * (0.19f + 0.14f * s_storm);
        c->wet = min(c->wet + dt * rain * (1.0f - c->cover) / 7.0f, 1.0f);
    }
    c->wet = max(c->wet - dt / 80.0f, 0.0f);
    if (c->land > 200.0f)
        c->land = 200.0f;
    nearHits(c, m, vel, dt);
    while (c->land >= 1.0f) {
        c->land -= 1.0f;
        dropLand(c, ray);
    }
    for (i = 0; i < c->nEvt; i++)
        if (now - c->evt[i].t > 0.3f)
            c->evt[i--] = c->evt[--c->nEvt];
    if (!g_modern.carWater)
        return;
    c->nStep++;
    c->dt4[c->nStep & 3u] = dt;
    c->last4 = c->dt4[0] + c->dt4[1] + c->dt4[2] + c->dt4[3];
    /* the standing ones: a quarter of them in each step */
    for (i = (int)(c->nStep & 3u); i < c->cap; i += 4) {
        CDROP *d = &c->drop[i];
        const CTRI *t;
        float dir[3], s, h;
        if (d->tri < 0 || d->run)
            continue;
        d->r -= c->last4 * (0.000012f + d->r * 0.006f);     /* it dries */
        if (d->r < 0.0005f) {
            dropKill(c, i);
            continue;
        }
        t = &c->m.t[d->tri];
        s = slopeOf(t, g, dir);
        h = holds(d->r) * (0.8f + 0.4f * d->seed);      /* (paint is not the same everywhere) */
        if (dot3(t->n, g) * (float)d->side > 0.35f * 9.81f && d->r > 0.0012f) {
            dripAdd(c, d, m);       /* an underside keeps no big drop */
            dropKill(c, i);
            continue;
        }
        if (s <= h || d->r < 0.0009f) {
            if (d->r > 0.0016f && (c->nStep & 4u))
                takeUp(c, i);
            continue;
        }
        if (c->nRun >= MAX_DROPS)
            continue;
        d->run = 1, d->v = 0.0f;
        memcpy(d->from, d->p, 12);
        memcpy(d->d, dir, 12);
        c->run[c->nRun++] = (short)i;
    }
    for (j = 0; j < c->nRun; j++) {
        CDROP *d = &c->drop[i = c->run[j]];
        const CTRI *t;
        float dir[3], s, h, want;
        if (d->tri >= 0 && d->run) {
            d->r -= dt * (0.000012f + d->r * 0.006f);
            if (d->r < 0.0005f)
                dropKill(c, i);
        }
        if (d->tri < 0 || !d->run) {
            c->run[j--] = c->run[--c->nRun];
            continue;
        }
        t = &c->m.t[d->tri];
        s = slopeOf(t, g, dir);
        h = holds(d->r) * (0.8f + 0.4f * d->seed);
        if (dot3(t->n, g) * (float)d->side > 0.35f * 9.81f && d->r > 0.0012f) {
            dripAdd(c, d, m);
            dropKill(c, i);
            c->run[j--] = c->run[--c->nRun];
            continue;
        }
        /* its speed: what the slope gives over what holds it, more for a big one; it takes about 0.2 s to get there */
        want = 0.62f * (s - h * 0.75f) * clampf(d->r / 0.0022f, 0.6f, 1.9f);
        want = clampf(want * (0.65f + 0.7f * (0.5f + 0.5f * sinf(now * (3.0f + 4.0f * d->seed) + d->seed * 50.0f))),
                      0.0f, 0.6f);
        d->v += (want - d->v) * min(dt * 5.0f, 1.0f);
        if (d->v < 0.0012f && s < h) {
            d->run = 0, d->v = 0.0f;
            c->run[j--] = c->run[--c->nRun];
            continue;
        }
        {   /* it turns to the slope's way, winding a little */
            float w = 0.45f * sinf(now * (2.0f + 3.0f * d->seed) + d->seed * 90.0f) * (1.0f - min(s, 1.0f) * 0.6f), sd[3];
            cross3(t->n, dir, sd);
            for (k = 0; k < 3; k++)
                d->d[k] += (dir[k] + sd[k] * w - d->d[k]) * min(dt * 9.0f, 1.0f);
            w = dot3(d->d, t->n);
            for (k = 0; k < 3; k++)
                d->d[k] -= t->n[k] * w;
            if (unit3(d->d) < 1e-4f)
                memcpy(d->d, dir, 12);
        }
        takeUp(c, i);
        d->r -= d->v * dt * 0.0022f;        /* (the streak keeps some of its water) */
        dropRun(c, d, g, m, dt, now);
        if (d->tri >= 0 && d->hc != (int)hashCell(HC(d->p[0]), HC(d->p[1]), HC(d->p[2])))
            dropUnlink(c, i), dropLink(c, i);
    }
    c->runs = c->nRun;
}

static struct { float vp[16], at; } s_sees[VIEWS];    /* the views drawn lately */

/* whether one of them can show a ball of radius r round p */
static int inViews(const float *p, float r)
{
    int v, k;
    for (v = 0; v < VIEWS; v++) {
        const float *m = s_sees[v].vp;
        float q[4], wx, wy;
        if (s_sees[v].at < 0.0f || s_clock - s_sees[v].at > 0.25f)
            continue;
        for (k = 0; k < 4; k++)
            q[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
        if (q[3] < -r)
            continue;
        wx = sqrtf(m[0] * m[0] + m[4] * m[4] + m[8] * m[8]) + 1.0f;
        wy = sqrtf(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]) + 1.0f;
        if (fabsf(q[0]) < fabsf(q[3]) + r * wx && fabsf(q[1]) < fabsf(q[3]) + r * wy)
            return 1;
    }
    return 0;
}

/* the racers' cars: their models of this view, cover and water */
static void carsStep(const WMAP *map, const float *eye, float dt, int fresh)
{
    int i, k;
    for (i = 0; i < CARS; i++) {
        CARW *c = &s_car[i];
        const float *m, *vel;
        struct COLLOBJ *obj;
        const R3DINST *inst;
        float d[3], dist, v0[3] = {0, 0, 0};
        int cap;
        c->seen = 0;
        if (!racerCar(i, &m, NULL, &vel, &obj) || !(inst = racersDrawnInst(i, 0)) || (racerInst(obj)->flags & 3)) {
            if (c->car)
                carFree(c);
            if (!racerCar(i, NULL, NULL, NULL, NULL))
                break;
            continue;
        }
        for (k = 0; k < 3; k++)
            d[k] = m[12 + k] - eye[k];
        dist = c->dist = sqrtf(min(dot3(d, d), eyes2(m + 12)));     /* (two players: the nearer eye) */
        if (s_snowing && dt > 0.0f)
            snowCarAway(i, m, vel, dt, dist > 30.0f);
        if (dist > 30.0f)
            continue;
        c->seen = 1;
        cap = dist < 5.0f ? MAX_DROPS : 900;
        if (c->car != obj || c->inst != inst || (cap > c->cap) || (dist > 6.5f && c->cap > 900)) {
            float wet = c->car == obj ? c->wet : 0.0f, ray[3] = {0.0f, -1.0f, 0.0f};
            int had = c->car == obj, n;
            float cover = c->cover, most = 0.0f;
            const float *kept = had && s_snowing ? snowKept(c, &most) : NULL;
            carFree(c);
            c->car = obj, c->inst = inst;
            c->seen = 1, c->dist = dist, c->wet = wet, c->cover = had ? cover : 0.0f;
            if (vel)
                memcpy(c->vel, vel, 12);
            c->cap = cap;
            c->drop = (CDROP *)malloc((size_t)cap * sizeof(CDROP));
            c->seg = (CSEG *)calloc(MAX_SEGS, sizeof(CSEG));
            if ((c->hash = (short *)malloc(8192 * sizeof(short))) != NULL)
                memset(c->hash, 0xff, 8192 * sizeof(short));
            if (!c->drop || !c->seg || !c->hash || !meshMake(&c->m, inst)) {
                c->cap = 0;
                continue;
            }
            for (n = 0; n < cap; n++)
                c->drop[n].tri = -1, c->drop[n].run = 0;
            if (s_snowing)
                snowGridMake(c, obj, kept, most);
            logMsg("Rain: car %i (%s): %i triangles, %i moving parts, %.2f x %.2f x %.2f m, up to %i drops at %.1f m", i, inst->name,
                   c->m.n, c->m.nPart, c->m.hi[0] - c->m.lo[0], c->m.hi[1] - c->m.lo[1], c->m.hi[2] - c->m.lo[2], cap, dist);
            for (n = 0; g_modern.carWater && !s_snowing && n < (int)(wet * (float)cap * 0.7f); n++)
                dropLand(c, ray);   /* (another model of a wet car: as wet at once) */
        }
        c->inView = inViews(m + 12, 0.55f);
        if (!c->cap || !(dt > 0.0f))
            continue;
        /* one nobody sees, or too far for a drop to be seen: only its film, now and then. A near one at most 75 times
         * a second, one farther off 25 times */
        c->due += dt;
        if (!s_snowing && (!c->inView || dist > 14.0f)) {
            if (c->due > 0.25f) {
                c->wet = clampf(c->wet + c->due * (s_strength * (1.0f - c->cover) / 7.0f - 1.0f / 80.0f), 0.0f, 1.0f);
                c->land = min(c->land + c->due * s_strength * (1.0f - c->cover) * (float)c->cap * 0.19f, 200.0f);
                if (vel)
                    memcpy(c->vel, vel, 12);
                c->due = 0.0f;
            }
            continue;
        }
        if (!s_snowing && c->due < (dist > 5.0f ? 0.039f : 0.013f))
            continue;
        {   /* what is above it (five places of its top) */
            float cov = 0.0f, h;
            for (k = 0; k < 5; k++) {
                float lx = k == 1 ? c->m.lo[0] : k == 2 ? c->m.hi[0] : 0.5f * (c->m.lo[0] + c->m.hi[0]);
                float lz = k == 3 ? c->m.lo[2] : k == 4 ? c->m.hi[2] : 0.5f * (c->m.lo[2] + c->m.hi[2]), w[3];
                int j;
                for (j = 0; j < 3; j++)
                    w[j] = lx * m[j] + c->m.hi[1] * m[4 + j] + lz * m[8 + j] + m[12 + j];
                if (mapAt(map, w[0], w[2], &h, NULL) && h > w[1] + 0.12f)
                    cov += 0.2f;
            }
            c->cover = cov > 0.75f ? 1.0f : cov;
        }
        if (s_snowing)
            snowCarStep(c, m, vel ? vel : v0, dt);
        else
            carStep(c, m, vel ? vel : v0, min(c->due, 0.1f), s_clock, s_strength);
        c->due = 0.0f;
    }
    (void)fresh;
    for (i = 0; i < MAX_DRIP; i++) {
        DRIP *q = &s_drip[i];
        if (!(q->r > 0.0f))
            continue;
        q->t += dt;
        q->v[1] -= 9.81f * dt;
        for (k = 0; k < 3; k++)
            q->p[k] += q->v[k] * dt;
        if (q->t > 0.6f)
            q->r = 0.0f;
    }
}

/* ---- Direct3D 11 ---- */

typedef struct CBRAIN {             /* nrainhlsl.h CbRain (b10) */
    float viewProj[16], world[16], invVP[16];
    float eye[4], fwd[4], px[4], vp[4], vel[4], camVel[4], drift[4], fogC[4], fogP[4], viewZ[4], sky[4], sun[4], amb[4],
          film[4], layer[4], win[4], imp[4], tie[4], szP[4], hist[16][4], viewM[16], projM[16];
} CBRAIN;

enum { VS_DROP, VS_SPLASH, VS_DROPNEAR, VS_SPLASHNEAR, VS_SPLASHCAR, VS_FULL, VS_FILM, VS_BEAD, VS_COUNT };
enum { PS_DROP, PS_SPLASH, PS_MARK, PS_MARKMS, PS_FILM, PS_BEAD, PS_SPOT, PS_COUNT };
static ID3D11Device *s_dev;
static int s_state;                 /* 0 not made, 1 ready, -1 failed */
static ID3D11VertexShader *s_vs[VS_COUNT];
static ID3D11PixelShader *s_ps[PS_COUNT];
static ID3D11InputLayout *s_il;
static ID3D11Buffer *s_cb, *s_beadBuf, *s_evtBuf, *s_nearBuf, *s_partBuf;
static ID3D11ShaderResourceView *s_beadSrv, *s_evtSrv, *s_nearSrv, *s_depthSrv, *s_partSrv;
static ID3D11Texture2D *s_depth;
static D3D11_TEXTURE2D_DESC s_depthDesc;
static ID3D11RasterizerState *s_rs, *s_rsFilm;
static ID3D11DepthStencilState *s_dsTest, *s_dsOff;
static ID3D11BlendState *s_bAdd, *s_bMul;
#define MAX_BEADS 40000
#define MAX_EVTS 512
#define CB_BYTES ((UINT)(sizeof(CBRAIN) + 15) & ~15u)

static void snowRelease(void);
static void pudRelease(void);
static int s_eaveDone;                  /* nrwater.h */
static void eavesFind(void);
static void waterReset(void);
static void waterRelease(void);
static int waterRings(float *o);
static void waterStep(float dt);

static void waterDraw(ID3D11DeviceContext *ctx);
static void fieldRelease(void);
static void fieldBegin(void);
static void fieldFree(void);
static void pudScan(const WMAP *m, const float *eye);

void nrainRelease(void)
{
    int i;
    for (i = 0; i < VS_COUNT; i++)
        RELEASE(s_vs[i], ID3D11VertexShader);
    for (i = 0; i < PS_COUNT; i++)
        RELEASE(s_ps[i], ID3D11PixelShader);
    RELEASE(s_il, ID3D11InputLayout);
    RELEASE(s_cb, ID3D11Buffer);
    RELEASE(s_beadSrv, ID3D11ShaderResourceView);
    RELEASE(s_beadBuf, ID3D11Buffer);
    RELEASE(s_nearSrv, ID3D11ShaderResourceView);
    RELEASE(s_nearBuf, ID3D11Buffer);
    RELEASE(s_evtSrv, ID3D11ShaderResourceView);
    RELEASE(s_evtBuf, ID3D11Buffer);
    RELEASE(s_partSrv, ID3D11ShaderResourceView);
    RELEASE(s_partBuf, ID3D11Buffer);
    RELEASE(s_depthSrv, ID3D11ShaderResourceView);
    RELEASE(s_depth, ID3D11Texture2D);
    RELEASE(s_rs, ID3D11RasterizerState);
    RELEASE(s_rsFilm, ID3D11RasterizerState);
    RELEASE(s_dsTest, ID3D11DepthStencilState);
    RELEASE(s_dsOff, ID3D11DepthStencilState);
    RELEASE(s_bAdd, ID3D11BlendState);
    RELEASE(s_bMul, ID3D11BlendState);
    for (i = 0; i < VIEWS; i++) {
        RELEASE(s_map[i].srv, ID3D11ShaderResourceView);
        RELEASE(s_map[i].tex, ID3D11Texture2D);
        RELEASE(s_map[i].dsrv, ID3D11ShaderResourceView);
        RELEASE(s_map[i].dtex, ID3D11Texture2D);
    }
    pudRelease();
    fieldRelease();
    waterRelease();
    s_state = 0;
    s_dev = NULL;
    snowRelease();
}

static ID3DBlob *build(const char *part, const char *entry, const char *target, int ms)
{
    const char *p[5];
    size_t n = 1;
    char *src;
    ID3DBlob *blob;
    int i;
    p[0] = ms ? "#define MS 1\n" : "", p[1] = s_rainLib, p[2] = s_rainDropLib, p[3] = s_rainLib2, p[4] = part;
    for (i = 0; i < 5; i++)
        n += strlen(p[i]);
    if (!(src = (char *)malloc(n)))
        return NULL;
    for (i = 0, src[0] = 0; i < 5; i++)
        strcat(src, p[i]);
    blob = nrAtmoCompile(src, n - 1, entry, target);
    if (!blob)
        logErr("Rain: the shader %s does not compile", entry);
    free(src);
    return blob;
}

static int typedBuffer(UINT count, DXGI_FORMAT f, ID3D11Buffer **b, ID3D11ShaderResourceView **srv)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = count * 16;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    memset(&vd, 0, sizeof(vd));
    vd.Format = f;
    vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    vd.Buffer.NumElements = count;
    return SUCCEEDED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, b)) &&
           SUCCEEDED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)*b, &vd, srv));
}

static int d3dMake(ID3D11Device *dev)
{
    static const struct { const char *part, *entry; } vs[VS_COUNT] = {
        {s_rainDrop, "vsDrop"}, {s_rainSplash, "vsSplash"}, {s_rainDrop, "vsDropNear"},
        {s_rainSplash, "vsSplashNear"}, {s_rainSplash, "vsSplashCar"}, {s_rainMark, "vsFull"},
        {s_rainCar, "vsFilm"}, {s_rainCar, "vsBead"}};
    static const struct { const char *part, *entry; int ms; } ps[PS_COUNT] = {
        {s_rainDrop, "psDrop", 0}, {s_rainSplash, "psSplash", 0}, {s_rainMark, "psMark", 0}, {s_rainMark, "psMark", 1},
        {s_rainCar, "psFilm", 0}, {s_rainCar, "psBead", 0}, {s_rainCar, "psSpot", 0}};
    D3D11_INPUT_ELEMENT_DESC el = {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
    D3D11_BUFFER_DESC bd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_BLEND_DESC bl;
    int i, ok = 1;
    if (s_dev == dev && s_state)
        return s_state > 0;
    nrainRelease();
    s_dev = dev;
    s_state = -1;
    for (i = 0; i < VS_COUNT && ok; i++) {
        ID3DBlob *b = build(vs[i].part, vs[i].entry, "vs_5_0", 0);
        ok = b && SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b),
                                                            ID3D10Blob_GetBufferSize(b), NULL, &s_vs[i]));
        if (ok && i == VS_FILM)
            ok = SUCCEEDED(ID3D11Device_CreateInputLayout(dev, &el, 1, ID3D10Blob_GetBufferPointer(b),
                                                          ID3D10Blob_GetBufferSize(b), &s_il));
        if (b)
            ID3D10Blob_Release(b);
    }
    for (i = 0; i < PS_COUNT && ok; i++) {
        ID3DBlob *b = build(ps[i].part, ps[i].entry, "ps_5_0", ps[i].ms);
        ok = b && SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b),
                                                           ID3D10Blob_GetBufferSize(b), NULL, &s_ps[i]));
        if (b)
            ID3D10Blob_Release(b);
    }
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = CB_BYTES;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok = ok && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &s_cb));
    ok = ok && typedBuffer(MAX_BEADS * 2, DXGI_FORMAT_R32G32B32A32_UINT, &s_beadBuf, &s_beadSrv);
    ok = ok && typedBuffer(PARTS * 3, DXGI_FORMAT_R32G32B32A32_FLOAT, &s_partBuf, &s_partSrv);
    ok = ok && typedBuffer(MAX_EVTS * 2, DXGI_FORMAT_R32G32B32A32_FLOAT, &s_evtBuf, &s_evtSrv);
    ok = ok && typedBuffer(MAX_NEAR * 2, DXGI_FORMAT_R32G32B32A32_UINT, &s_nearBuf, &s_nearSrv);
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    ok = ok && SUCCEEDED(ID3D11Device_CreateRasterizerState(dev, &rd, &s_rs));
    rd.DepthBias = -24;
    rd.SlopeScaledDepthBias = -1.0f;
    ok = ok && SUCCEEDED(ID3D11Device_CreateRasterizerState(dev, &rd, &s_rsFilm));
    memset(&dd, 0, sizeof(dd));
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    ok = ok && SUCCEEDED(ID3D11Device_CreateDepthStencilState(dev, &dd, &s_dsOff));
    dd.DepthEnable = TRUE;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    ok = ok && SUCCEEDED(ID3D11Device_CreateDepthStencilState(dev, &dd, &s_dsTest));
    memset(&bl, 0, sizeof(bl));
    bl.RenderTarget[0].RenderTargetWriteMask = 7;       /* (SSAO keeps its weights in alpha) */
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    ok = ok && SUCCEEDED(ID3D11Device_CreateBlendState(dev, &bl, &s_bAdd));
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_DEST_COLOR;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_COLOR;
    ok = ok && SUCCEEDED(ID3D11Device_CreateBlendState(dev, &bl, &s_bMul));
    if (!ok) {
        logErr("Rain: the Direct3D 11 objects could not be made: weather.c's own rain is drawn");
        nrainRelease();
        s_dev = dev;
        s_state = -1;
        return 0;
    }
    s_state = 1;
    return 1;
}

/* the scene's depth copied for the marks (NULL: none) */
static int depthCopy(ID3D11DeviceContext *ctx)
{
    ID3D11Texture2D *src = nrFrameDepth();
    D3D11_TEXTURE2D_DESC td;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd;
    if (!src)
        return 0;
    ID3D11Texture2D_GetDesc(src, &td);
    if (!s_depth || td.Width != s_depthDesc.Width || td.Height != s_depthDesc.Height ||
        td.SampleDesc.Count != s_depthDesc.SampleDesc.Count) {
        RELEASE(s_depthSrv, ID3D11ShaderResourceView);
        RELEASE(s_depth, ID3D11Texture2D);
        s_depthDesc = td;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        memset(&vd, 0, sizeof(vd));
        vd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        vd.ViewDimension = td.SampleDesc.Count > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
        vd.Texture2D.MipLevels = 1;
        if (td.SampleDesc.Count > 1)
            vd.Texture2D.MipLevels = 0;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_depth)) ||
            FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_depth, &vd, &s_depthSrv))) {
            RELEASE(s_depth, ID3D11Texture2D);
            return 0;
        }
    }
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)s_depth, (ID3D11Resource *)src);
    return 1;
}

/* the GPU's time of the two features (RCCARSRE_GPUTIME=1), the CPU's beside it */
#define GT 6
typedef struct GTIME {
    const char *name;
    ID3D11Query *dis[GT], *ts[GT][2];
    int i, used[GT], n, views;
    double sum, cpu;
} GTIME;
static GTIME s_gt[2] = {{"Rain (drops, impacts, marks)"}, {"Rain (cars)"}};
static int s_gtOn = -1;

static void gtBegin(GTIME *g, ID3D11DeviceContext *ctx)
{
    D3D11_QUERY_DESC qd;
    int i = g->i;
    if (s_gtOn < 0) {
        const char *e = getenv("RCCARSRE_GPUTIME");
        s_gtOn = e && atoi(e) > 0;
    }
    if (!s_gtOn)
        return;
    if (!g->dis[i]) {
        qd.MiscFlags = 0;
        qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        ID3D11Device_CreateQuery(s_dev, &qd, &g->dis[i]);
        qd.Query = D3D11_QUERY_TIMESTAMP;
        ID3D11Device_CreateQuery(s_dev, &qd, &g->ts[i][0]);
        ID3D11Device_CreateQuery(s_dev, &qd, &g->ts[i][1]);
    }
    if (!g->dis[i] || !g->ts[i][0] || !g->ts[i][1])
        return;
    if (g->used[i]) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
        UINT64 a, b;
        if (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)g->dis[i], &dj, sizeof(dj), 0) == S_OK &&
            ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)g->ts[i][0], &a, sizeof(a), 0) == S_OK &&
            ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)g->ts[i][1], &b, sizeof(b), 0) == S_OK &&
            !dj.Disjoint)
            g->sum += (double)(b - a) * 1000.0 / (double)dj.Frequency, g->n++;
    }
    ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)g->dis[i]);
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)g->ts[i][0]);
}

static void gtEnd(GTIME *g, ID3D11DeviceContext *ctx, double cpuMs)
{
    int i = g->i;
    if (!s_gtOn || !g->ts[i][1])
        return;
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)g->ts[i][1]);
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)g->dis[i]);
    g->used[i] = 1;
    g->i = (i + 1) % GT;
    g->cpu += cpuMs;
    if (++g->views >= 120) {
        const CARW *c = &s_car[0];
        logMsg("%s: GPU %.3f ms a view (%i timed), CPU %.3f ms; strength %.2f, marks %.2f, car 0: wet %.2f cover %.1f "
               "running %i, pull %.2f %.2f %.2f", g->name, g->n ? g->sum / g->n : 0.0, g->n, g->cpu / g->views,
               (double)s_strength, (double)s_marks, (double)c->wet, (double)c->cover, c->runs, (double)c->now[0],
               (double)c->now[1], (double)c->now[2]);
        g->sum = g->cpu = 0.0;
        g->n = g->views = 0;
    }
}

static double msSince(long long t0)
{
    return (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq();
}

/* ---- the draws ---- */

static CBRAIN s_c;

static void cbUp(ID3D11DeviceContext *ctx)
{
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)s_cb, 0, NULL, &s_c, 0, 0);
}

static unsigned packN(const float *n)
{
    unsigned r = 0;
    int k;
    for (k = 0; k < 3; k++)
        r |= (unsigned)(clampf(n[k] * 0.5f + 0.5f, 0.0f, 1.0f) * 1023.0f + 0.5f) << (10 * k);
    return r;
}

static unsigned half(float f)       /* (0 <= f < 2, small ones to 0) */
{
    union { float f; unsigned u; } v;
    int e;
    v.f = f;
    e = (int)(v.u >> 23) - 112;
    if (e <= 0)
        return 0;
    return ((unsigned)e << 10 | (v.u >> 13 & 0x3ffu)) & 0x7fffu;
}

static void beadPut(unsigned *o, const float *p, const float *n, const float *t, float r, float len, unsigned mode,
                    float al, float a1, float seed)
{
    memcpy(o, p, 12);
    o[3] = packN(n);
    o[4] = packN(t);
    o[5] = half(r) | half(len) << 16;
    o[6] = mode | (unsigned)(clampf(al, 0, 1) * 255.0f) << 8 | (unsigned)(clampf(a1, 0, 1) * 255.0f) << 16;
    o[7] = (unsigned)(seed * 65535.0f);
}

static void dropBead(const CARW *c, const CDROP *d, unsigned *q)
{
    float p[3], len = d->r * (1.0f + min(d->v * 5.0f, 1.4f));
    int k;
    for (k = 0; k < 3; k++)         /* (the head stays in front) */
        p[k] = d->p[k] - d->d[k] * (len - d->r);
    memcpy(q, p, 12);               /* (beadPut, with the face's normal already packed) */
    q[3] = c->m.t[d->tri].pn[d->side < 0], q[4] = packN(d->d);
    q[5] = half(d->r) | half(len) << 16, q[6] = 0u | 255u << 8 | 255u << 16;
    q[7] = (unsigned)(d->seed * 65535.0f) | (unsigned)c->m.t[d->tri].part << 16;
}

/* the standing drops' own buffer, written once a step (every fourth was not enough: a drop that came to rest was in neither
 * buffer till then and blinked) */
static void standUp(ID3D11DeviceContext *ctx, CARW *c)
{
    D3D11_MAPPED_SUBRESOURCE mp;
    unsigned *o;
    int i, n = 0;
    if (c->standAt == c->nStep + 1u)
        return;
    if (!c->standSrv && !typedBuffer(MAX_DROPS * 2, DXGI_FORMAT_R32G32B32A32_UINT, &c->stand, &c->standSrv))
        return;
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)c->stand, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp)))
        return;
    for (i = 0, o = (unsigned *)mp.pData; i < c->cap; i++)
        if (c->drop[i].tri >= 0 && !c->drop[i].run)
            dropBead(c, &c->drop[i], o + n++ * 8);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)c->stand, 0);
    c->nStand = n;
    c->standAt = c->nStep + 1u;
}

/* a car's running drops and streaks into the buffer; how many */
static int beadsOf(const CARW *c, unsigned *o, int room)
{
    int i, k, n = 0;
    for (i = 0; i < c->nRun && n < room; i++)
        if (c->drop[c->run[i]].tri >= 0)
            dropBead(c, &c->drop[c->run[i]], o + n++ * 8);
    for (i = 0; i < min(c->nSeg, MAX_SEGS) && n < room; i++) {
        const CSEG *s = &c->seg[(c->nSeg - 1 - i) % MAX_SEGS];      /* (the youngest first) */
        float d[3], mid[3], l, a0, a1;
        if (s_clock - s->t1 > STREAK_LIFE)
            break;
        if (!(s->r > 0.0f))
            continue;
        for (k = 0; k < 3; k++)
            d[k] = s->b[k] - s->a[k], mid[k] = 0.5f * (s->a[k] + s->b[k]);
        l = unit3(d);
        a1 = 1.0f - (s_clock - s->t1) / STREAK_LIFE, a0 = max(1.0f - (s_clock - s->t0) / STREAK_LIFE, 0.0f);
        beadPut(o + n * 8, mid, s->n, d, s->r * (0.55f + 0.45f * a1), l * 0.5f, 1, a1, a0, 0.0f);
        o[n * 8 + 7] = (unsigned)s->part << 16;
        n++;
    }
    return n;
}

static void filmTree(ID3D11DeviceContext *ctx, const R3DOBJ *o, const CARW *c, int depth, int *first_)
{
    const R3DOBJ *first, *ch;
    int i, r;
    if (!o || depth > 32 || (o->flags & 6))
        return;
    if (o->nFaces && !(o->flags & 8) && !ciHas(o->name, "_shd") && !ciHas(o->name, "shadow")) {
        int wheel = !_strnicmp(o->name, "WHEEL_", 6), sent = -1;
        for (i = 0;; i++) {
            NRMESH *m;
            ID3D11Buffer *vb, *ib;
            struct TEXTURE *t = NULL;
            unsigned stride;
            UINT off = 0;
            int a, n, ib32, tyre;
            if ((r = drvObjEntry(o, i, &m, &a, &n, &t)) < 0)
                break;
            if (!r || (t && ciHas(t->name, "_shd")) || !nrMeshBuffers(m, &vb, &ib, &stride, &ib32))
                continue;
            tyre = wheel && t && (ciHas(t->name, "tire") || ciHas(t->name, "tyre") || ciHas(t->name, "shina") ||
                                  ciHas(t->name, "whell") || ciHas(t->name, "wheel") || ciHas(t->name, "koleso"));
            r = tyre | (t && ciHas(t->name, "glass") ? 2 : 0);
            if (r != sent) {
                float f[3];
                f[0] = c->wet, f[1] = (float)(r & 1), f[2] = (float)(r >> 1);
                if (*first_ || memcmp(s_c.world, o->world, sizeof(s_c.world)) || memcmp(s_c.film, f, sizeof(f))) {
                    memcpy(s_c.world, o->world, sizeof(s_c.world)), memcpy(s_c.film, f, sizeof(f));
                    cbUp(ctx);
                    *first_ = 0;
                }
                sent = r;
            }
            ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
            ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, ib32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT, 0);
            ID3D11DeviceContext_DrawIndexed(ctx, (UINT)n, (UINT)a, 0);
        }
    }
    if (!(first = o->child))
        return;
    ch = first;
    do {
        filmTree(ctx, ch, c, depth + 1, first_);
        ch = ch->next;
    } while (ch && ch != first);
}

static void pipe(ID3D11DeviceContext *ctx, int vs, int ps, ID3D11BlendState *b, ID3D11DepthStencilState *d,
                 ID3D11RasterizerState *r)
{
    ID3D11DeviceContext_VSSetShader(ctx, s_vs[vs], NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, s_ps[ps], NULL, 0);
    ID3D11DeviceContext_OMSetBlendState(ctx, b, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, d, 0);
    ID3D11DeviceContext_RSSetState(ctx, r);
}

static int invert4(const float *m, float *o)
{
    double a[4][8];
    int i, j, k;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            a[i][j] = m[i * 4 + j], a[i][j + 4] = i == j;
    for (i = 0; i < 4; i++) {
        int p = i;
        double q;
        for (k = i + 1; k < 4; k++)
            if (fabs(a[k][i]) > fabs(a[p][i]))
                p = k;
        if (fabs(a[p][i]) < 1e-20)
            return 0;
        for (j = 0; j < 8; j++)
            q = a[i][j], a[i][j] = a[p][j], a[p][j] = q;
        q = 1.0 / a[i][i];
        for (j = 0; j < 8; j++)
            a[i][j] *= q;
        for (k = 0; k < 4; k++)
            if (k != i)
                for (q = a[k][i], j = 0; j < 8; j++)
                    a[k][j] -= q * a[i][j];
    }
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            o[i * 4 + j] = (float)a[i][j + 4];
    return 1;
}

static struct { float eye[3], vel[3]; int have; } s_cam[VIEWS];

/* the level's fog colour: an additive pass (a lamp's glow) leaves black in the pass state, then the one before counts */
static unsigned fogKept(void)
{
    static unsigned kept;
    if (g_nrPass.fogColor & 0xffffffu)
        kept = g_nrPass.fogColor;
    return kept;
}

static void constants(R3D_CAMERA *cam, int index, const WMAP *map, const float *view, const float *proj,
                      const float *eye, const int *vp)
{
    int r, c, k;
    memset(&s_c, 0, sizeof(s_c));
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            for (k = 0; k < 4; k++)
                s_c.viewProj[r * 4 + c] += view[r * 4 + k] * proj[k * 4 + c];
    invert4(s_c.viewProj, s_c.invVP);
    memcpy(s_c.viewM, view, 64), memcpy(s_c.projM, proj, 64);
    for (k = 0; k < 4; k++)
        s_c.world[k * 5] = 1.0f;
    memcpy(s_c.eye, eye, 12);
    s_c.eye[3] = s_clock;
    s_c.fwd[0] = view[2], s_c.fwd[1] = view[6], s_c.fwd[2] = view[10], s_c.fwd[3] = 0.021f;
    s_c.px[0] = cam->vpH > 1.0f && proj[5] != 0.0f ? 2.0f / (fabsf(proj[5]) * (float)vp[3]) : 0.001f;
    s_c.px[1] = (float)vp[2], s_c.px[2] = (float)vp[3], s_c.px[3] = s_strength;
    for (k = 0; k < 4; k++)
        s_c.vp[k] = (float)vp[k];
    memcpy(s_c.vel, s_vel, 12), s_c.vel[3] = s_storm;
    memcpy(s_c.camVel, s_cam[index].vel, 12), s_c.camVel[3] = s_marks;
    memcpy(s_c.drift, s_drift, 12);
    s_c.drift[3] = g_modern.wetness && g_modern.materials ? d8Wetness() : 0.0f;
    if (drvGetFog() && g_nrPass.fogMode) {
        unsigned fog = fogKept();
        s_c.fogC[0] = (float)(fog >> 16 & 0xff) / 255.0f;
        s_c.fogC[1] = (float)(fog >> 8 & 0xff) / 255.0f;
        s_c.fogC[2] = (float)(fog & 0xff) / 255.0f;
        s_c.fogC[3] = (float)(g_nrPass.fogMode <= 3 ? g_nrPass.fogMode : 3);
        s_c.fogP[0] = g_nrPass.fogStart, s_c.fogP[1] = g_nrPass.fogEnd, s_c.fogP[2] = g_nrPass.fogDensity;
        for (k = 0; k < 3; k++)     /* (the overcast sky: the fog's colour, lighter) */
            s_c.sky[k] = min(s_c.fogC[k] * 1.12f + 0.05f, 1.0f);
    } else
        s_c.sky[0] = 0.60f, s_c.sky[1] = 0.63f, s_c.sky[2] = 0.67f;
    s_c.viewZ[0] = view[2], s_c.viewZ[1] = view[6], s_c.viewZ[2] = view[10], s_c.viewZ[3] = view[14];
    s_c.sky[3] = (float)(g_d8.plCount > 0 ? g_d8.plCount : 0);
    memcpy(s_c.sun, g_d8.tdSun, 12);
    if (dot3(s_c.sun, s_c.sun) < 0.1f)
        s_c.sun[0] = 0.5f, s_c.sun[1] = 0.7f, s_c.sun[2] = 0.5f;
    s_c.sun[3] = weatherNight() ? 0.0f : 0.3f;
    for (k = 0; k < 3; k++)
        s_c.amb[k] = g_d8.nightOn ? g_d8.nightAmb[k] : 1.0f;
    s_c.imp[0] = slotLen(), s_c.imp[1] = DOWN_M / s_fall, s_c.imp[2] = s_seaOff, s_c.imp[3] = s_seaLev;
    memcpy(s_c.szP, s_sz, sizeof(s_sz));
    memcpy(s_c.hist, s_hist, sizeof(s_c.hist));
    if (map)
        s_c.win[0] = map->mid[0], s_c.win[1] = map->mid[1], s_c.win[2] = map->dmid[0], s_c.win[3] = map->dmid[1];
}

static void drawRain(ID3D11DeviceContext *ctx, WMAP *map, int samples)
{
    /* the boxes: the drops at full strength (the storm's: twice), their size, height, width scale, alpha */
    static const struct { int n; float b, h, w, a; } box[3] = {
        {2600, 5.0f, 4.0f, 1.0f, 0.44f}, {10000, 16.0f, 9.0f, 1.7f, 0.46f}, {16000, 46.0f, 18.0f, 3.6f, 0.42f}};
    ID3D11ShaderResourceView *srv[2], *none[4] = {NULL, NULL, NULL, NULL};
    int i, n;
    srv[0] = map->srv, srv[1] = map->dsrv;
    ID3D11DeviceContext_VSSetShaderResources(ctx, 20, 1, &srv[0]);
    ID3D11DeviceContext_VSSetShaderResources(ctx, 22, 1, &srv[1]);
    if (s_marks > 0.0f && depthCopy(ctx)) {
        ID3D11DeviceContext_PSSetShaderResources(ctx, 20, 1, &srv[0]);
        ID3D11DeviceContext_PSSetShaderResources(ctx, 22, 1, &srv[1]);
        ID3D11DeviceContext_PSSetShaderResources(ctx, 23, 1, &s_depthSrv);
        cbUp(ctx);
        pipe(ctx, VS_FULL, samples > 1 ? PS_MARKMS : PS_MARK, s_bMul, s_dsOff, s_rs);
        ID3D11DeviceContext_Draw(ctx, 3, 0);
        ID3D11DeviceContext_PSSetShaderResources(ctx, 20, 4, none);     /* (t21 is main's, bound again before use) */
    }
    if (s_nFall1 || s_nLand) {      /* the real drops and their splashes */
        D3D11_MAPPED_SUBRESOURCE mp;
        ID3D11ShaderResourceView *none1 = NULL;
        if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s_nearBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp))) {
            memcpy(mp.pData, s_land, (size_t)s_nLand * sizeof(NEARD));
            memcpy((NEARD *)mp.pData + s_nLand, s_fall1, (size_t)s_nFall1 * sizeof(NEARD));
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s_nearBuf, 0);
            ID3D11DeviceContext_VSSetShaderResources(ctx, 24, 1, &s_nearSrv);
            s_c.layer[0] = 0.0f, s_c.layer[1] = 1.0f;
            cbUp(ctx);
            pipe(ctx, VS_SPLASHNEAR, PS_SPLASH, s_bAdd, s_dsTest, s_rs);
            if (s_nLand)
                ID3D11DeviceContext_DrawInstanced(ctx, 114, (UINT)s_nLand, 0, 0);
            s_c.layer[0] = (float)s_nLand;
            cbUp(ctx);
            pipe(ctx, VS_DROPNEAR, PS_DROP, s_bAdd, s_dsTest, s_rs);
            if (s_nFall1)
                ID3D11DeviceContext_DrawInstanced(ctx, 6, (UINT)s_nFall1, 0, 0);
            ID3D11DeviceContext_VSSetShaderResources(ctx, 24, 1, &none1);
        }
    }
    if (s_strength > 0.0f) {
        pipe(ctx, VS_SPLASH, PS_SPLASH, s_bAdd, s_dsTest, s_rs);
        s_c.layer[0] = 26.0f, s_c.layer[1] = 2.0f;
        cbUp(ctx);
        n = (int)(7000.0f * s_strength * (1.0f + s_storm));
        ID3D11DeviceContext_DrawInstanced(ctx, 60, (UINT)n, 0, 0);
        pipe(ctx, VS_DROP, PS_DROP, s_bAdd, s_dsTest, s_rs);
        for (i = 2; i >= 1; i--) {
            s_c.layer[0] = box[i].b, s_c.layer[1] = box[i].h, s_c.layer[2] = box[i].w, s_c.layer[3] = box[i].a;
            cbUp(ctx);
            ID3D11DeviceContext_DrawInstanced(ctx, 6, (UINT)((float)box[i].n * s_strength * (1.0f + s_storm)), 0, 0);
        }
    }
    ID3D11DeviceContext_VSSetShaderResources(ctx, 20, 1, none);
    ID3D11DeviceContext_VSSetShaderResources(ctx, 22, 1, none);
}

/* the suspension's ways for vsBead (t25): three rows a part */
static void partsUp(ID3D11DeviceContext *ctx, const CMESH *m)
{
    D3D11_MAPPED_SUBRESOURCE mp;
    int i, k, j;
    if (!m->nPart || FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s_partBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp)))
        return;
    for (i = 0; i < m->nPart; i++)
        for (k = 0; k < 3; k++)
            for (j = 0; j < 4; j++)
                ((float *)mp.pData)[i * 12 + k * 4 + j] = m->move[i][j * 4 + k];
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s_partBuf, 0);
    ID3D11DeviceContext_VSSetShaderResources(ctx, 25, 1, &s_partSrv);
}

static void drawCars(ID3D11DeviceContext *ctx)
{
    D3D11_MAPPED_SUBRESOURCE mp;
    int first[CARS], count[CARS], i, k, n = 0, drips = 0, evts = 0;
    for (i = 0; i < CARS; i++)
        if (s_car[i].seen && s_car[i].inView && s_car[i].cap)
            partsMove(&s_car[i].m, s_car[i].inst->matrix);
    if (g_modern.carWater) {
        ID3D11DeviceContext_IASetInputLayout(ctx, s_il);
        pipe(ctx, VS_FILM, PS_FILM, s_bAdd, s_dsTest, s_rsFilm);
        k = 1;                      /* (1: the constants are not up yet) */
        for (i = 0; i < CARS; i++)
            if (s_car[i].seen && s_car[i].inView && s_car[i].cap && s_car[i].wet > 0.002f)
                filmTree(ctx, s_car[i].inst->root, &s_car[i], 0, &k);
        ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
        for (i = 0; i < CARS; i++)
            if (s_car[i].seen && s_car[i].inView && s_car[i].cap && s_car[i].dist < 14.0f)
                standUp(ctx, &s_car[i]);
        if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s_beadBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp))) {
            for (i = 0; i < CARS; i++) {
                first[i] = n;
                count[i] = s_car[i].seen && s_car[i].inView && s_car[i].cap && s_car[i].dist < 14.0f
                               ? beadsOf(&s_car[i], (unsigned *)mp.pData + (size_t)n * 8, MAX_BEADS - MAX_DRIP - n) : -1;
                n += max(count[i], 0);
            }
            for (i = 0; i < MAX_DRIP; i++) {
                const DRIP *q = &s_drip[i];
                float t[3];
                if (!(q->r > 0.0f))
                    continue;
                memcpy(t, q->v, 12);
                if (unit3(t) < 1e-3f)
                    t[1] = -1.0f;
                beadPut((unsigned *)mp.pData + (size_t)(n + drips) * 8, q->p, t, t, q->r,
                        q->r * (1.3f + 2.0f * min(-min(q->v[1], 0.0f), 3.0f)), 2, 0.9f, 0.9f, 0.3f);
                drips++;
            }
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s_beadBuf, 0);
            pipe(ctx, VS_BEAD, PS_BEAD, s_bAdd, s_dsTest, s_rs);
            for (i = 0; i < CARS; i++)
                if (count[i] >= 0) {
                    memcpy(s_c.world, s_car[i].inst->matrix, sizeof(s_c.world));
                    s_c.layer[0] = 0.0f;
                    cbUp(ctx);
                    partsUp(ctx, &s_car[i].m);
                    if (s_car[i].nStand && s_car[i].standSrv) {
                        ID3D11DeviceContext_VSSetShaderResources(ctx, 23, 1, &s_car[i].standSrv);
                        ID3D11DeviceContext_DrawInstanced(ctx, 6, (UINT)s_car[i].nStand, 0, 0);
                    }
                    if (count[i]) {
                        s_c.layer[0] = (float)first[i];
                        cbUp(ctx);
                        ID3D11DeviceContext_VSSetShaderResources(ctx, 23, 1, &s_beadSrv);
                        ID3D11DeviceContext_DrawInstanced(ctx, 6, (UINT)count[i], 0, 0);
                    }
                }
            ID3D11DeviceContext_VSSetShaderResources(ctx, 23, 1, &s_beadSrv);
            memset(s_c.world, 0, sizeof(s_c.world));
            for (k = 0; k < 4; k++)
                s_c.world[k * 5] = 1.0f;
            if (drips) {
                s_c.layer[0] = (float)n;
                cbUp(ctx);
                ID3D11DeviceContext_DrawInstanced(ctx, 6, (UINT)drips, 0, 0);
            }
        }
    }
    /* the drops' splashes on the bodies */
    if (g_modern.rain3d &&
        SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s_evtBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp))) {
        float *o = (float *)mp.pData;
        for (i = 0; i < CARS; i++) {
            const CARW *c = &s_car[i];
            const float *m = c->inst ? c->inst->matrix : NULL;
            int j;
            for (j = 0; c->seen && m && j < c->nEvt && evts < MAX_EVTS; j++, evts++, o += 8) {
                const CEVT *e = &c->evt[j];
                float p[3], w[3];
                partAt(&c->m, e->part, e->p, 1.0f, p), partAt(&c->m, e->part, e->n, 0.0f, w);
                for (k = 0; k < 3; k++) {
                    o[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
                    o[4 + k] = w[0] * m[k] + w[1] * m[4 + k] + w[2] * m[8 + k];
                }
                o[3] = s_clock - e->t, o[7] = e->r;
            }
        }
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s_evtBuf, 0);
        if (evts) {
            s_c.layer[1] = 1.0f;
            cbUp(ctx);
            pipe(ctx, VS_SPLASHCAR, PS_SPLASH, s_bAdd, s_dsTest, s_rs);
            ID3D11DeviceContext_VSSetShaderResources(ctx, 23, 1, &s_evtSrv);
            ID3D11DeviceContext_DrawInstanced(ctx, 114, (UINT)evts, 0, 0);
        }
    }
    {
        ID3D11ShaderResourceView *none = NULL;
        ID3D11DeviceContext_VSSetShaderResources(ctx, 23, 1, &none);
        ID3D11DeviceContext_VSSetShaderResources(ctx, 25, 1, &none);
    }
}

/* ---- the view ---- */

static void clocks(float dt)
{
    float w = nvegWind(), gust, sp;
    const WEATHERDEF *d = weatherDef();
    s_storm = d && d->lightning ? 1.0f : 0.0f;
    if (d && d->rain) {             /* (the weather's drop sizes, mm across: rc.registerWeather's rain.sizeMin ..) */
        float a = d->rainSizeMin, b = max(d->rainSizeMax, a + 0.1f),
              m = clampf(d->rainSizeMean, a + 0.05f * (b - a), a + 0.8f * (b - a));
        s_sz[0] = a / 5.0f, s_sz[1] = b / 5.0f;
        s_sz[2] = (b - a) / (m - a) - 1.0f;     /* (the mean of u^e is 1 / (e + 1)) */
    }
    weatherRainNow(&s_strength, &s_fall);
    if (s_snowing) {                /* (the flakes asked for: 2400 is the mod's Snow) */
        s_strength = d ? clampf((float)d->snowFlakes / 2400.0f, 0.0f, 1.6f) : 0.0f;
        s_fall = 1.15f;
    }
    s_clock += dt;
    while (s_histAt <= (int)s_clock)
        s_hist[s_histAt++ & 63] = s_strength;
    /* the grass' wind (nveg.c: its direction 0.8944, 0.4472, its strength in the calm 1) as metres a second */
    gust = 1.0f + 0.16f * sinf(s_clock * 0.31f) * sinf(s_clock * 0.73f + 1.0f) * 2.0f;
    sp = 0.45f * w * w * gust * (d && d->rain && !s_snowing ? d->rainWind : 1.0f);
    s_vel[0] = 0.8944f * sp, s_vel[1] = -s_fall, s_vel[2] = 0.4472f * sp;
    s_drift[0] += s_vel[0] * dt, s_drift[1] += s_vel[1] * dt, s_drift[2] += s_vel[2] * dt;
    s_marks = clampf(s_marks + (s_strength > 0.0f ? s_strength * dt * (1.0f + s_storm) / 45.0f : -dt / 90.0f), 0.0f, 1.0f);
}

static void reset(void)
{
    int i;
    for (i = 0; i < CARS; i++)
        carFree(&s_car[i]);
    snowCarsNew();
    waterReset();
    memset(s_drip, 0, sizeof(s_drip));
    memset(s_cam, 0, sizeof(s_cam));
    for (i = 0; i < VIEWS; i++)
        s_sees[i].at = -1.0f, s_map[i].dynAt = 0.0f;
    memset(s_blockH, 0, sizeof(s_blockH));
    s_clock = s_marks = 0.0f;
    memset(s_hist, 0, sizeof(s_hist));
    memset(s_dead, 0, sizeof(s_dead));
    s_histAt = s_nFall1 = s_nLand = 0;
    s_drift[0] = s_drift[1] = s_drift[2] = 0.0f;
}

void nrainLevelGone(const R3DOBJ *env)
{
    if (!env || env != s_env)
        return;
    levelFree();
    fieldFree();
    reset();
    s_env = NULL;
}

static int snowMake(ID3D11Device *dev);

void nrainWarm(struct ID3D11Device *dev)
{
    if (d3dMake((ID3D11Device *)dev) && g_modern.snow3d)
        snowMake((ID3D11Device *)dev);
}

static void snowCars(ID3D11DeviceContext *ctx);
static void snowFlakes(ID3D11DeviceContext *ctx, const WMAP *map);

static void envScan(void)           /* the level's triangles, once a level */
{
    if (g_scene->env == s_env)
        return;
    reset();
    s_env = g_scene->env;
    levelScan(s_env);
}

/* a view's rain (snow 0) or snow */
static int viewDraw(R3D_CAMERA *cam, int index, int step, int snow)
{
    NRVEGENV env;
    ID3D11DeviceContext *ctx;
    WMAP *map;
    NRATMOENV ae;
    const WEATHERDEF *wd = weatherDef();
    float view[16], proj[16], eye[3], dt;
    long long t0;
    int k;
    if (!(snow ? g_modern.snow3d : g_modern.rain3d || g_modern.carWater) || !cam || index < 0 || index >= VIEWS || g_d8.offTarget || g_d8.shPass)
        return 0;
    if (!wd || (snow ? !wd->snow : !wd->rain || wd->snow) || !g_scene || !g_scene->env)
        return 0;
    if (!nrVegEnv(&env) || !d3dMake(env.dev) || (snow && !snowMake(env.dev)))
        return 0;
    s_snowing = snow;
    ctx = env.ctx;
    map = &s_map[index];
    envScan();
    if (!s_eaveDone && g_modern.rain3d && !snow)    /* (in the first picture, behind the loading screen: nload.c WARM_UP) */
        eavesFind();
    if (!mapMake(env.dev, map))
        return 0;
    nrGetCamera(view, proj);
    for (k = 0; k < 3; k++)
        eye[k] = -(view[12] * view[k * 4] + view[13] * view[k * 4 + 1] + view[14] * view[k * 4 + 2]);
    dt = g_gmp.idle || !step ? 0.0f : clampf(g_gmp.dt, 0.0f, 0.1f);
    {   /* test aid RCCARSRE_RAINSLOW="<s>,<factor>": from that second of the rain on its time runs slower */
        static float at = -1.0f, by = 1.0f;
        if (at < 0.0f) {
            const char *e = getenv("RCCARSRE_RAINSLOW");
            at = 1e9f;
            if (e)
                sscanf(e, "%f,%f", &at, &by);
        }
        if (s_clock >= at)
            dt *= by;
    }
    t0 = platCounter();
    if (dt > 0.0f) {
        if (index == 0)
            clocks(dt);
        for (k = 0; k < 3; k++) {   /* (smoothed; a cut of the camera has no speed) */
            float v = s_cam[index].have ? (eye[k] - s_cam[index].eye[k]) / dt : 0.0f;
            if (fabsf(v) > 70.0f)
                v = 0.0f;
            s_cam[index].vel[k] += (v - s_cam[index].vel[k]) * min(dt * 10.0f, 1.0f);
            s_cam[index].eye[k] = eye[k];
        }
        s_cam[index].have = 1;
    }
    nrAtmoEnv(&ae);
    mapMove(ctx, map, eye);
    if (g_modern.rain3d || snow)
        dynMap(ctx, map, eye);
    constants(cam, index, map, view, proj, eye, ae.vp);
    memcpy(s_sees[index].vp, s_c.viewProj, sizeof(s_sees[index].vp));
    s_sees[index].at = s_clock;
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 10, 1, &s_cb);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 10, 1, &s_cb);
    {   /* (the view's lamps: the pixel shaders' b7) */
        ID3D11Buffer *pl = NULL;
        ID3D11DeviceContext_PSGetConstantBuffers(ctx, 7, 1, &pl);
        ID3D11DeviceContext_VSSetConstantBuffers(ctx, 7, 1, &pl);
        if (pl)
            ID3D11Buffer_Release(pl);
        else
            s_c.sky[3] = 0.0f;
    }
    s_pudOn = 0;
    pudScan(map, eye);
    if (g_modern.rain3d && !snow && s_fall > 0.0f)
        nearList(eye, s_c.fwd, s_c.tie);
    if (index == 0)
        carsStep(map, eye, dt, 0);
    if (index == 0 && !snow)
        waterStep(dt);
    {
        double cpu = msSince(t0);
        t0 = platCounter();
        gtBegin(&s_gt[1], ctx);
        if (snow)
            snowCars(ctx);
        else
            drawCars(ctx);              /* (the water on the cars before the drops in front of them) */
        gtEnd(&s_gt[1], ctx, cpu + msSince(t0));
    }
    if (g_modern.rain3d || snow) {
        t0 = platCounter();
        gtBegin(&s_gt[0], ctx);
        if (snow)
            snowFlakes(ctx, map);
        else
            drawRain(ctx, map, env.samples), waterDraw(ctx);
        gtEnd(&s_gt[0], ctx, msSince(t0));
    }
    nrVegDone();
    return snow || g_modern.rain3d;
}

int nrainView(R3D_CAMERA *cam, int index, int step)
{
    return viewDraw(cam, index, step, 0);
}

#include "nsnowcar.h"

void nrainCarReset(const CARPHYS *c)
{
    int i;
    for (i = 0; i < CARS; i++) {
        struct COLLOBJ *obj = NULL;
        if (!racerCar(i, NULL, NULL, NULL, &obj))
            break;
        if (racerPhys(obj) != c)
            continue;
        logLevel(5, "CarWater / Snow3D: car %i starts clean (was wet %.2f, snow %.2f mm, dust %.2f)\n", i, (double)s_car[i].wet,
                 s_car[i].snow ? (double)s_car[i].snow->most * 1000.0 : 0.0, (double)s_snCar[i].dust);
        carFree(&s_car[i]);         /* (its mesh, drops and snow grid are made again at the next view) */
        memset(&s_snCar[i], 0, sizeof(s_snCar[i]));
    }
}

/* the snow on a car about to be made again for another of its models */
static void snowCarsNew(void) { memset(s_snCar, 0, sizeof(s_snCar)); }

static const float *snowKept(const CARW *c, float *most)
{
    static float keep[SN_X * SN_Z];
    if (!c->snow)
        return NULL;
    memcpy(keep, c->snow->t, sizeof(keep));
    *most = c->snow->most;
    return keep;
}

/* ---- the puddles (with main's Wetness and Materials) ----
 * The ground's own shader knows where water stands (its texture's height decides the shore). It draws the rings of the
 * real drops into that water itself (rainRings, nraindrop.h, so the mirror moves with them). The splashes, the marks and
 * the wheels work the same puddles out from the height map (nrainhlsl.h puddleAt, puddleC below). */
static ID3D11ShaderResourceView *s_pudCbSrv;
static ID3D11Buffer *s_pudCb;

static void pudRelease(void)
{
    RELEASE(s_pudCbSrv, ID3D11ShaderResourceView);
    RELEASE(s_pudCb, ID3D11Buffer);
    s_pudOn = 0;
}

int nrainPuddles(void)
{
    return s_pudOn;
}

void nrainGroundBegin(int index)
{
    const WEATHERDEF *wd = weatherDef();
    NRVEGENV env;
    ID3D11DeviceContext *ctx;
    ID3D11ShaderResourceView *srv[3];
    D3D11_MAPPED_SUBRESOURCE mp;
    s_pudOn = 0;
    if (!g_d8.offTarget && !g_d8.shPass)
        fieldBegin();
    if (g_modern.rain3d || g_modern.snow3d)
        fogKept();
    if (!g_modern.rain3d || !g_modern.wetness || !g_modern.materials || !wd || !wd->rain || wd->snow || index < 0 ||
        index >= VIEWS || s_state != 1 || !(s_fall > 0.0f) || !s_map[index].srv || g_d8.offTarget || g_d8.shPass)
        return;
    if (!nrVegEnv(&env))
        return;
    ctx = env.ctx;
    if (!s_pudCb && !typedBuffer(20 + 48, DXGI_FORMAT_R32G32B32A32_FLOAT, &s_pudCb, &s_pudCbSrv)) {
        pudRelease();
        return;
    }
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s_pudCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp)))
        return;
    {   /* (nrmathlsl.h s_rainPudLib reads it so) */
        float *o = (float *)mp.pData;
        const WMAP *m = &s_map[index];
        o[0] = s_clock, o[1] = slotLen(), o[2] = DOWN_M / s_fall, o[3] = 1.0f;
        o[4] = s_sz[0], o[5] = s_sz[1], o[6] = s_sz[2], o[7] = 0.0f;
        o[8] = m->mid[0], o[9] = m->mid[1], o[10] = m->dmid[0], o[11] = m->dmid[1];
        o[12] = s_seaOff, o[13] = s_seaLev, o[14] = 0.0f, o[15] = (float)waterRings(o + 80);
        memcpy(o + 16, s_hist, sizeof(s_hist));
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s_pudCb, 0);
    srv[0] = s_pudCbSrv, srv[1] = s_map[index].srv, srv[2] = s_map[index].dsrv;
    ID3D11DeviceContext_PSSetShaderResources(ctx, 44, 3, srv);
    s_pudOn = 1;
}

/* nrmathlsl.h dfHash, dfNoise, dfPuddle in C: how much of a puddle is at the world's x, z; cv: 1 - the height of the
 * ground's texture there (0.5 where it is not known) */
static float pHash(float x, float y)
{
    unsigned n = (unsigned)(int)x * 1597334677u ^ (unsigned)(int)y * 3812015801u;
    n = (n ^ (n >> 15)) * 0x2c1b3c6du, n = (n ^ (n >> 12)) * 0x297a2d39u, n ^= n >> 15;
    return (float)(n >> 8) * (1.0f / 16777216.0f);
}

static float pNoise(float x, float y)
{
    float cx = floorf(x), cy = floorf(y), fx = x - cx, fy = y - cy, a, b;
    fx = fx * fx * (3.0f - 2.0f * fx), fy = fy * fy * (3.0f - 2.0f * fy);
    a = pHash(cx, cy), b = pHash(cx, cy + 1.0f);
    a += (pHash(cx + 1.0f, cy) - a) * fx, b += (pHash(cx + 1.0f, cy + 1.0f) - b) * fx;
    return a + (b - a) * fy;
}

static float puddleC(float x, float z, float cv)
{
    float v = pNoise(x * 0.7f, z * 0.7f) * 0.6f + pNoise(x * 2.1f + 7.3f, z * 2.1f + 7.3f) * 0.4f + (cv - 0.5f) * 0.16f - 0.05f, t = clampf((v - 0.53f) / 0.13f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

#include "nfield.h"
#include "nrwater.h"

/* the test aid RCCARSRE_PUDSCAN=1: the largest puddles round the first view's eye into the log, once */
static void pudScan(const WMAP *m, const float *eye)
{
    static int done;
    int i, a, b, k, n = 0;
    float at[8][4];
    if (done || s_clock < 1.0f || !getenv("RCCARSRE_PUDSCAN"))
        return;
    done = 1;
    for (a = -48; a <= 48; a++)
        for (b = -48; b <= 48; b++) {
            float x = eye[0] + (float)b * 0.4f, z = eye[2] + (float)a * 0.4f, h, h2, sum = 0.0f;
            int kind, k2, u, v;
            if (!mapAt(m, x, z, &h, &kind) || kind == RK_WATER || kind == RK_PLANT || kind == RK_NONE || kind == RK_METAL ||
                fabsf(h - eye[1]) > 2.0f)
                continue;
            for (u = -3; u <= 3; u++)
                for (v = -3; v <= 3; v++)
                    if (mapAt(m, x + 0.12f * (float)u, z + 0.12f * (float)v, &h2, &k2) && fabsf(h2 - h) < 0.06f)
                        sum += puddleC(x + 0.12f * (float)u, z + 0.12f * (float)v, 0.5f);
            for (i = 0; i < n && (at[i][0] - x) * (at[i][0] - x) + (at[i][2] - z) * (at[i][2] - z) > 4.0f; i++)
                ;
            if (i < n) {
                if (sum > at[i][3])
                    at[i][0] = x, at[i][1] = h, at[i][2] = z, at[i][3] = sum;
            } else if (n < 8 && sum > 20.0f)
                at[n][0] = x, at[n][1] = h, at[n][2] = z, at[n++][3] = sum;
        }
    for (k = 0; k < n; k++)
        logMsg("Rain: PUDSCAN %.2f %.2f %.2f: %.0f%%", at[k][0], at[k][1], at[k][2], at[k][3] / 0.49f);
}

/* ---- the test aid RCCARSRE_CARTILT ---- */

void nrainViewBegin(R3D_CAMERA *cam, int index)
{
    static int on = -1, n;
    static struct { float deg, at; int pitch; } key[8];
    static float t, base[16], made[16];
    static const R3DINST *who;
    struct COLLOBJ *obj;
    R3DINST *inst;
    float a = 0.0f, m[16], s, c;
    int i, k, pitch = 0;
    (void)cam;
    if (on < 0) {
        const char *e = getenv("RCCARSRE_CARTILT");
        on = e && *e;
        while (e && *e && n < 8) {
            key[n].pitch = *e == 'p';
            if (*e == 'p')
                e++;
            key[n].deg = (float)atof(e);
            e = strchr(e, '@');
            key[n].at = e ? (float)atof(e + 1) : 0.0f;
            n++;
            e = e ? strchr(e, ',') : NULL;
            e = e ? e + 1 : NULL;
        }
    }
    if (!on || index != 0 || !racerCar(0, NULL, NULL, NULL, &obj) || !(inst = racerInst(obj)))
        return;
    if (who != inst)
        who = inst, t = 0.0f, memset(made, 0, sizeof(made));
    t += g_gmp.idle ? 0.0f : g_gmp.dt;
    for (i = 0; i < n; i++) {       /* (each angle reached in 1.5 s) */
        float q = clampf((t - key[i].at) / 1.5f, 0.0f, 1.0f);
        a += (key[i].deg - a) * q;
        if (t >= key[i].at)
            pitch = key[i].pitch;
    }
    if (memcmp(inst->matrix, made, sizeof(made)))
        memcpy(base, inst->matrix, sizeof(base));       /* (the physics wrote it anew) */
    memcpy(m, base, sizeof(m));
    s = sinf(a * 0.01745329f), c = cosf(a * 0.01745329f);
    for (k = 0; k < 3; k++) {
        int u = pitch ? 4 : 0, v = pitch ? 8 : 4;
        m[u + k] = base[u + k] * c + base[v + k] * s;
        m[v + k] = base[v + k] * c - base[u + k] * s;
    }
    m[13] += 0.10f * fabsf(s);
    instSetMatrix(inst, m, 0);
    memcpy(made, inst->matrix, sizeof(made));
}

#else
typedef int nrain_c_unused;         /* (the Vulkan build: nothing here) */
#endif
