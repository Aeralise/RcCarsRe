/* the native renderer (RC_NATIVE_RENDER), [Surfaces] GroundBlend=1: the foot of rocks, walls, posts and ramps runs into the loose
 * ground they stand in (2026-12-29, the user: "could some blending be used so that the stones and the ramp do not stick out
 * so much"). New code, not in the original game, where the meshes cut each other in a hard line.
 *  - When a level is first drawn its loose ground (sand, gravel, mud, straw, grass: the materials' kinds) is put into a map
 *    seen from above: the height, the light there (light map or vertex colours) and which picture lies there. Hard ground
 *    (asphalt, slabs) hides the loose one below it.
 *  - The pixel shader of a level mesh that is no ground itself reads the map under its pixel: from the ground up to a hand's
 *    width the ground's own picture, lit as the ground is, lies over the mesh's, with an uneven edge (noise fixed in the
 *    world, the picture's bright grains reach higher). The picture is laid on from the ground up the wall, so it is not
 *    drawn out on steep faces. Everything after it (realtime shadow, relief, lamps, snow, wetness, fog) runs as before.
 *  - How high: rock HIGH_ROCK, other things HIGH_ELSE, at most a third of the object's height.
 * Not changed: the meshes, collision, instances (cars, stones that roll), blended meshes. GroundBlend=0: no code runs. */
#ifdef RC_NATIVE_RENDER
#define COBJMACROS
#include <d3d11.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "modern.h"
#include "tex.h"
#include "csi.h"
#include "material.h"
#include "drv.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "d3d8emu.h"
#include "d8be.h"
#include "nr.h"
#include "ngndblend.h"
#include "snow.h"

#define HIGH_ROCK 0.17f             /* m */
#define HIGH_ELSE 0.07f
#define CELL_MIN 0.1f               /* m, a map cell */
#define SIDE_MAX 2048
#define NOTHING -10000.0f
#define SPREAD 12                   /* cells: the ground goes on so far under what stands on it */
#define NTEX 4                      /* pictures a draw can take */
#define KINDS 64                    /* ground pictures of a level */

struct NRTEX *drvTexHw(TEXTURE *t);                             /* ndrv.c */
struct ID3D11ShaderResourceView *nrTexView(struct NRTEX *t);    /* nrd3d11.c */

typedef struct GKIND { TEXTURE *t; double uv, area; } GKIND;    /* uv: its area in the picture, area: m2 */
typedef struct OCACHE { const R3DOBJ *o; int n; unsigned char id[NTEX]; } OCACHE;
typedef struct CBGB { float win[4], p[4], scale[4], id[4], det[4][4]; } CBGB;

static const R3DOBJ *s_env;
static float *s_h;                  /* the height, NOTHING: none */
static unsigned char *s_c;          /* r, g, b the light, a 1 + the picture (0: hard ground) */
static int s_w, s_d;
static float s_x0, s_z0, s_cell;
static GKIND s_kind[KINDS];
static int s_nKind;
static OCACHE s_oc[4096];
static CBGB s_cb;
static struct NRTEX *s_tex[NTEX];
static int s_on, s_upNew;
static ID3D11Buffer *s_buf;
static ID3D11Texture2D *s_mapT[2];
static ID3D11ShaderResourceView *s_mapV[2];
static ID3D11SamplerState *s_smp[2];

static void mapViewsFree(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (s_mapV[i])
            ID3D11ShaderResourceView_Release(s_mapV[i]);
        if (s_mapT[i])
            ID3D11Texture2D_Release(s_mapT[i]);
        s_mapV[i] = NULL, s_mapT[i] = NULL;
    }
}

void ngbLevelGone(void)
{
    free(s_h), free(s_c);
    s_h = NULL, s_c = NULL;
    mapViewsFree();
    memset(s_oc, 0, sizeof(s_oc));
    s_env = NULL;
    s_nKind = 0;
    s_on = 0;
}

/* 0 no ground, 1 loose, 2 hard */
static int groundOf(const TEXTURE *t, MATDEF *d)
{
    if (!t || !matOfTexture(t, d) || !(d->flags & MATF_GROUND))
        return 0;
    switch (d->detailKind) {
    case MATD_SAND: case MATD_WETSAND: case MATD_GRAVEL: case MATD_MUD: case MATD_STRAW:
        return 1;
    }
    return d->grass > 0.0f ? 1 : 2;
}

static int kindOf(TEXTURE *t)
{
    int i;
    for (i = 0; i < s_nKind; i++)
        if (s_kind[i].t == t)
            return i;
    if (s_nKind == KINDS)
        return -1;
    memset(&s_kind[s_nKind], 0, sizeof(GKIND));
    s_kind[s_nKind].t = t;
    return s_nKind++;
}

static void pixel(const TEXTURE *t, float u, float v, imPIXEL *px)
{
    int w = (int)t->pic->h.width, h = (int)t->pic->h.height, x, y;
    u -= floorf(u), v -= floorf(v);
    x = (int)(u * (float)w), y = (int)(v * (float)h);
    csiGetImPixel(t->pic, x >= w ? w - 1 : x, y >= h ? h - 1 : y, 0, px);
}

static void uvOf(const R3DOBJ *o, const R3DFACE *f, int c, int l, float *uv)
{
    int ui = f->uv[f->nAll * c + l];
    uv[0] = o->uvs && ui < o->nUVs ? o->uvs[ui][0] : 0.0f;
    uv[1] = o->uvs && ui < o->nUVs ? o->uvs[ui][1] : 0.0f;
}

/* one ground face from above */
static void faceIn(const R3DOBJ *o, const R3DFACE *f)
{
    LAYERSETUP ls;
    MATDEF d;
    TEXTURE *t[2] = {NULL, NULL}, *lm, *mask;
    int g[2] = {0, 0}, id[2] = {-1, -1}, c, k, x, z, ll, lk, faded = (o->draw & 1) != 0;
    matSortLayers(f->nLayers, f->tex, (const unsigned *)f->slot, &ls);
    t[0] = ls.tex[0], t[1] = ls.tex[1];
    lm = ls.tex[4], ll = ls.layer[8], mask = ls.tex[8], lk = ls.layer[4];
    if (lm && (ll < 0 || !lm->pic || !lm->pic->mip[0]))
        lm = NULL;
    if (mask && (lk < 0 || !mask->pic || !mask->pic->mip[0]))
        mask = NULL;
    if (!mask)
        t[1] = NULL;
    for (k = 0; k < 2; k++) {
        g[k] = groundOf(t[k], &d);
        if (g[k] == 1)
            id[k] = kindOf(t[k]);
    }
    if (!g[0] && !g[1])
        return;
    for (c = 1; c + 1 < f->n; c++) {
        int cs[3], x0, x1, z0, z1;
        float p[3][3], e1[3], e2[3], n[3], len, den, lu[3][2], mu[3][2], bu[3][2], area;
        cs[0] = 0, cs[1] = c, cs[2] = c + 1;
        for (k = 0; k < 3; k++) {
            const float *v = o->verts[f->idx[cs[k]]], *m = o->world;
            int a;
            for (a = 0; a < 3; a++)
                p[k][a] = v[0] * m[a] + v[1] * m[4 + a] + v[2] * m[8 + a] + m[12 + a];
            if (lm)
                uvOf(o, f, cs[k], ll, lu[k]);
            if (mask)
                uvOf(o, f, cs[k], lk, mu[k]);
        }
        for (k = 0; k < 3; k++)
            e1[k] = p[1][k] - p[0][k], e2[k] = p[2][k] - p[0][k];
        n[0] = e1[1] * e2[2] - e1[2] * e2[1], n[1] = e1[2] * e2[0] - e1[0] * e2[2], n[2] = e1[0] * e2[1] - e1[1] * e2[0];
        len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len < 1e-8f || fabsf(n[1]) < 0.4f * len)
            continue;
        for (k = 0; k < 2; k++)
            if (id[k] >= 0) {
                int j, l = ls.layer[k];
                for (j = 0; j < 3; j++)
                    uvOf(o, f, cs[j], l, bu[j]);
                area = fabsf((bu[1][0] - bu[0][0]) * (bu[2][1] - bu[0][1]) - (bu[1][1] - bu[0][1]) * (bu[2][0] - bu[0][0]));
                s_kind[id[k]].uv += area;
                s_kind[id[k]].area += len;
            }
        den = e1[0] * e2[2] - e1[2] * e2[0];
        x0 = x1 = (int)floorf((p[0][0] - s_x0) / s_cell), z0 = z1 = (int)floorf((p[0][2] - s_z0) / s_cell);
        for (k = 1; k < 3; k++) {
            x = (int)floorf((p[k][0] - s_x0) / s_cell), z = (int)floorf((p[k][2] - s_z0) / s_cell);
            x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, z0 = z < z0 ? z : z0, z1 = z > z1 ? z : z1;
        }
        x0 = x0 < 0 ? 0 : x0, z0 = z0 < 0 ? 0 : z0, x1 = x1 >= s_w ? s_w - 1 : x1, z1 = z1 >= s_d ? s_d - 1 : z1;
        for (z = z0; z <= z1; z++)
            for (x = x0; x <= x1; x++) {
                float px = s_x0 + ((float)x + 0.5f) * s_cell - p[0][0], pz = s_z0 + ((float)z + 0.5f) * s_cell - p[0][2];
                float a = (px * e2[2] - pz * e2[0]) / den, b = (e1[0] * pz - e1[2] * px) / den, q = 1.0f - a - b, h;
                size_t at = (size_t)z * s_w + x;
                imPIXEL l = {1.0f, 1.0f, 1.0f, 1.0f};
                int lay = 0;
                if (a < -0.02f || b < -0.02f || q < -0.02f)
                    continue;
                h = p[0][1] + a * e1[1] + b * e2[1];
                if (h < s_h[at] - 0.002f)
                    continue;
                if (mask) {         /* (0x463e70: the first layer by the mask, the second by the rest) */
                    imPIXEL w = {0};
                    pixel(mask, mu[0][0] * q + mu[1][0] * a + mu[2][0] * b, mu[0][1] * q + mu[1][1] * a + mu[2][1] * b, &w);
                    lay = w.r + w.g + w.b < 1.5f;
                }
                if (!g[lay])
                    lay = !lay;
                if (lm)
                    pixel(lm, lu[0][0] * q + lu[1][0] * a + lu[2][0] * b, lu[0][1] * q + lu[1][1] * a + lu[2][1] * b, &l);
                else if (o->vcolor) {
                    float v[4] = {0, 0, 0, 0}, w[3];
                    w[0] = q, w[1] = a, w[2] = b;
                    for (k = 0; k < 3; k++) {
                        unsigned u = (unsigned)o->vcolor[f->idx[cs[k]]];
                        v[0] += w[k] * (float)(u >> 16 & 255), v[1] += w[k] * (float)(u >> 8 & 255);
                        v[2] += w[k] * (float)(u & 255), v[3] += w[k] * (float)(u >> 24);
                    }
                    if (faded && v[3] < 128.0f)     /* (a ground that has faded out here: the one below shows) */
                        continue;
                    l.r = v[0] / 255.0f, l.g = v[1] / 255.0f, l.b = v[2] / 255.0f;
                }
                s_h[at] = h;
                s_c[at * 4] = (unsigned char)(l.r * 255.0f + 0.5f);
                s_c[at * 4 + 1] = (unsigned char)(l.g * 255.0f + 0.5f);
                s_c[at * 4 + 2] = (unsigned char)(l.b * 255.0f + 0.5f);
                s_c[at * 4 + 3] = (unsigned char)(id[lay] + 1);
            }
    }
}

/* the ground's edge carried on under what stands there */
static void spread(void)
{
    static const int dx[4] = {-1, 1, 0, 0}, dz[4] = {0, 0, -1, 1};
    int *list = (int *)malloc((size_t)s_w * s_d * sizeof(int)), n = 0, from = 0, step, x, z, k;
    if (!list)
        return;
    for (z = 1; z < s_d - 1; z++)
        for (x = 1; x < s_w - 1; x++) {
            int at = z * s_w + x;
            if (s_h[at] > NOTHING && (s_h[at - 1] <= NOTHING || s_h[at + 1] <= NOTHING || s_h[at - s_w] <= NOTHING ||
                                      s_h[at + s_w] <= NOTHING))
                list[n++] = at;
        }
    for (step = 0; step < SPREAD; step++) {
        int end = n;
        for (; from < end; from++) {
            int at = list[from];
            x = at % s_w, z = at / s_w;
            for (k = 0; k < 4; k++) {
                int nx = x + dx[k], nz = z + dz[k], to = nz * s_w + nx;
                if (nx < 0 || nz < 0 || nx >= s_w || nz >= s_d || s_h[to] > NOTHING)
                    continue;
                s_h[to] = s_h[at];
                memcpy(&s_c[to * 4], &s_c[at * 4], 4);
                list[n++] = to;
            }
        }
    }
    free(list);
}

static void build(void)
{
    R3DSCENE *s = g_scene;
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    int m, f, i, loose = 0;
    int64_t t0 = platCounter();
    ngbLevelGone();
    s_env = s->env;
    for (m = 0; m < s->nMeshes; m++) {
        const R3DOBJ *o = s->meshes[m];
        MATDEF d;
        if (!o || o->inst || !o->faces || !o->verts || !(o->bbox[0] <= o->bbox[3]))
            continue;
        for (f = 0; f < o->nFaces; f++)
            for (i = 0; i < o->faces[f].nLayers; i++)
                if (groundOf(o->faces[f].tex[i], &d) == 1) {
                    lo[0] = o->bbox[0] < lo[0] ? o->bbox[0] : lo[0], lo[1] = o->bbox[2] < lo[1] ? o->bbox[2] : lo[1];
                    hi[0] = o->bbox[3] > hi[0] ? o->bbox[3] : hi[0], hi[1] = o->bbox[5] > hi[1] ? o->bbox[5] : hi[1];
                    loose++;
                    goto next;
                }
    next:;
    }
    if (!loose)
        return;
    s_x0 = lo[0] - 1.0f, s_z0 = lo[1] - 1.0f;
    hi[0] += 1.0f, hi[1] += 1.0f;
    s_cell = (hi[0] - s_x0 > hi[1] - s_z0 ? hi[0] - s_x0 : hi[1] - s_z0) / (float)SIDE_MAX;
    s_cell = s_cell < CELL_MIN ? CELL_MIN : s_cell;
    s_w = (int)((hi[0] - s_x0) / s_cell) + 1, s_d = (int)((hi[1] - s_z0) / s_cell) + 1;
    s_w = s_w > SIDE_MAX ? SIDE_MAX : s_w, s_d = s_d > SIDE_MAX ? SIDE_MAX : s_d;
    s_h = (float *)malloc((size_t)s_w * s_d * sizeof(float));
    s_c = (unsigned char *)calloc((size_t)s_w * s_d, 4);
    if (!s_h || !s_c) {
        free(s_h), free(s_c);
        s_h = NULL, s_c = NULL;
        return;
    }
    for (i = 0; i < s_w * s_d; i++)
        s_h[i] = NOTHING;
    for (m = 0; m < s->nMeshes; m++) {
        const R3DOBJ *o = s->meshes[m];
        if (!o || o->inst || !o->faces || !o->verts || !o->uvs || ((o->draw & 1) && !(o->draw & 2)))
            continue;
        for (f = 0; f < o->nFaces; f++)
            if (o->faces[f].n > 2)
                faceIn(o, &o->faces[f]);
    }
    spread();
    logMsg("GroundBlend: %i ground picture(s) in a map of %i x %i cells of %.2f m, %.0f ms", s_nKind, s_w, s_d, s_cell,
           (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq());
}

/* the ground pictures around an object's foot, the most used first */
static const OCACHE *objKinds(const R3DOBJ *o)
{
    unsigned h = (unsigned)((size_t)o >> 4) * 2654435761u >> 20;
    OCACHE *c = &s_oc[h];
    int count[KINDS + 1], x, z, k, i, x0, x1, z0, z1;
    if (c->o == o)
        return c;
    memset(c, 0, sizeof(*c));
    c->o = o;
    x0 = (int)((o->bbox[0] - s_x0) / s_cell) - 1, x1 = (int)((o->bbox[3] - s_x0) / s_cell) + 1;
    z0 = (int)((o->bbox[2] - s_z0) / s_cell) - 1, z1 = (int)((o->bbox[5] - s_z0) / s_cell) + 1;
    x0 = x0 < 0 ? 0 : x0, z0 = z0 < 0 ? 0 : z0, x1 = x1 >= s_w ? s_w - 1 : x1, z1 = z1 >= s_d ? s_d - 1 : z1;
    memset(count, 0, sizeof(count));
    for (z = z0; z <= z1; z++)
        for (x = x0; x <= x1; x++) {
            size_t at = (size_t)z * s_w + x;
            if (s_h[at] > o->bbox[1] - HIGH_ROCK && s_h[at] < o->bbox[4])
                count[s_c[at * 4 + 3]]++;
        }
    for (i = 0; i < NTEX; i++) {
        int best = 0;
        for (k = 1; k <= s_nKind; k++)
            if (count[k] > (best ? count[best] : 0))
                best = k;
        if (!best)
            break;
        count[best] = 0;
        c->id[c->n++] = (unsigned char)best;
    }
    return c;
}

static void set(int on)
{
    if (on || s_on) {
        d8GroundBlendDirty();
        s_on = on;
    }
}

/* how high the ground runs up an object with this picture (m), 0: not at all */
static float highOf(const R3DOBJ *o, const TEXTURE *tex)
{
    MATDEF d;
    float high, tall;
    int has;
    if (groundOf(tex, &d))
        return 0.0f;
    has = matOfTexture(tex, &d);
    if (has && (d.flags & (MATF_FOLIAGE | MATF_COVERAGE)))
        return 0.0f;
    high = has && d.detailKind == MATD_ROCK ? HIGH_ROCK : HIGH_ELSE;
    tall = (o->bbox[4] - o->bbox[1]) * 0.35f;
    high = high > tall ? tall : high;
    return high < 0.01f ? 0.0f : high;
}

int ngbRuts(const R3DOBJ *o, int face, const float *p, MATDEF *out, const TEXTURE **tex)
{
    const R3DFACE *f;
    float high, h;
    int l, x, z, id;
    size_t at;
    if (!g_modern.groundBlend || !s_h || !g_scene || s_env != g_scene->env || !o || o->inst || (o->draw & 1) || !o->faces ||
        face < 0 || face >= o->nFaces)
        return 0;
    x = (int)floorf((p[0] - s_x0) / s_cell), z = (int)floorf((p[2] - s_z0) / s_cell);
    if (x < 0 || z < 0 || x >= s_w || z >= s_d)
        return 0;
    at = (size_t)z * s_w + x;
    id = s_c[at * 4 + 3];
    h = p[1] - s_h[at];
    if (!id || h < -0.6f || h > HIGH_ROCK * 1.1f)
        return 0;
    f = &o->faces[face];
    for (l = 0; l < f->nLayers && (!f->tex[l] || (f->tex[l]->state & 0x10)); l++)
        ;
    if (l == f->nLayers || (high = highOf(o, f->tex[l])) <= 0.0f || h > high * 1.1f)
        return 0;
    *tex = s_kind[id - 1].t;
    return matOfTexture(s_kind[id - 1].t, out) && out->deform > 0.0f;   /* (the shader scales the print by the cover) */
}

/* the snow asks for the ground's height too (nrfxhlsl.h s_fxSnow, gbHt): then without GroundBlend's picture (high 0) */
int ngbWanted(void)
{
    return g_modern.groundBlend || (g_modern.snow3d && snowActive());
}

void ngbDraw(const R3DOBJ *o, const TEXTURE *tex)
{
    const OCACHE *c;
    MATDEF d;
    float high;
    int i, n = 0;
    if (!ngbWanted() || !o || !tex || o->inst || (o->draw & 1) || !g_scene || !g_scene->env) {
        set(0);
        return;
    }
    if (s_env != g_scene->env)
        build();
    if (!s_h || (high = highOf(o, tex)) <= 0.0f || !(c = objKinds(o))->n) {
        set(0);
        return;
    }
    memset(&s_cb, 0, sizeof(s_cb));
    s_cb.win[0] = s_x0, s_cb.win[1] = s_z0;
    s_cb.win[2] = 1.0f / ((float)s_w * s_cell), s_cb.win[3] = 1.0f / ((float)s_d * s_cell);
    s_cb.p[0] = g_modern.groundBlend ? high : -1.0f, s_cb.p[2] = (float)s_w, s_cb.p[3] = (float)s_d;
    for (i = 0; i < c->n; i++) {
        const GKIND *k = &s_kind[c->id[i] - 1];
        struct NRTEX *t = drvTexHw(k->t);
        if (!t || k->area <= 0.0 || k->uv <= 0.0)
            continue;
        s_tex[n] = t;
        s_cb.scale[n] = (float)sqrt(k->uv / k->area);
        if (matOfTexture(k->t, &d) && d.detailKind > 0) /* (the ground's own grain) */
            s_cb.det[n][0] = (float)(d.detailKind - 1), s_cb.det[n][1] = d.detail, s_cb.det[n][2] = d.detailScale;
        s_cb.id[n++] = (float)c->id[i];
    }
    s_cb.p[1] = (float)n;
    set(n > 0);
}

int ngbOn(void)
{
    return s_on;
}

static int mapMake(ID3D11Device *dev)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA sd;
    int i;
    for (i = 0; i < 2; i++) {
        memset(&td, 0, sizeof(td));
        td.Width = (UINT)s_w, td.Height = (UINT)s_d;
        td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
        td.Format = i ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R32_FLOAT;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        memset(&sd, 0, sizeof(sd));
        sd.pSysMem = i ? (const void *)s_c : (const void *)s_h;
        sd.SysMemPitch = (UINT)s_w * 4;
        if (FAILED(ID3D11Device_CreateTexture2D(dev, &td, &sd, &s_mapT[i])) ||
            FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)s_mapT[i], NULL, &s_mapV[i])))
            return 0;
    }
    return 1;
}

void ngbBind(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
    ID3D11ShaderResourceView *v[2 + NTEX];
    int i, n = (int)s_cb.p[1];
    if (!s_buf) {
        D3D11_BUFFER_DESC bd;
        D3D11_SAMPLER_DESC sm;
        memset(&bd, 0, sizeof(bd));
        bd.ByteWidth = sizeof(CBGB);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &s_buf)))
            return;
        memset(&sm, 0, sizeof(sm));
        sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sm.MaxLOD = D3D11_FLOAT32_MAX;
        ID3D11Device_CreateSamplerState(dev, &sm, &s_smp[0]);
        sm.Filter = D3D11_FILTER_ANISOTROPIC;
        sm.MaxAnisotropy = 8;
        sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        ID3D11Device_CreateSamplerState(dev, &sm, &s_smp[1]);
    }
    if (!s_mapV[1] && !mapMake(dev)) {
        mapViewsFree();
        s_cb.p[0] = -1.0f;          /* (no map: nothing is blended) */
    }
    v[0] = s_mapV[0], v[1] = s_mapV[1];
    for (i = 0; i < NTEX; i++)
        v[2 + i] = nrTexView(s_tex[i < n ? i : 0]);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)s_buf, 0, NULL, &s_cb, 0, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 13, 1, &s_buf);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 54, 2 + NTEX, v);
    ID3D11DeviceContext_PSSetSamplers(ctx, 11, 2, s_smp);
}

void ngbRelease(void)
{
    int i;
    ngbLevelGone();
    if (s_buf)
        ID3D11Buffer_Release(s_buf);
    s_buf = NULL;
    for (i = 0; i < 2; i++) {
        if (s_smp[i])
            ID3D11SamplerState_Release(s_smp[i]);
        s_smp[i] = NULL;
    }
}

const char g_ngbLib[] =
    /* gbW: the map's corner, 1 / its sides; gbP: how high, the pictures, the map's cells; gbS: repeats a metre; gbI: ids */
    "cbuffer CbGb : register(b13) { float4 gbW, gbP, gbS, gbI, gbD[4]; };\n"
    "Texture2D<float> gbH : register(t54); Texture2D gbC : register(t55);\n"
    "Texture2D gbT0 : register(t56); Texture2D gbT1 : register(t57); Texture2D gbT2 : register(t58); Texture2D gbT3 : register(t59);\n"
    "SamplerState gbSm : register(s11); SamplerState gbSt : register(s12);\n"
    "float gbHash(int3 c) { uint n = (uint)c.x * 73856093u ^ (uint)c.y * 19349663u ^ (uint)c.z * 83492791u;\n"
    "  n = (n ^ (n >> 15)) * 0x2c1b3c6du; n ^= n >> 13; return (float)(n & 0xffffu) / 65535.0; }\n"
    "float gbNoise(float3 p) { int3 c = (int3)floor(p); float3 f = p - floor(p); f = f * f * (3 - 2 * f);\n"
    "  float4 a = float4(gbHash(c), gbHash(c + int3(0, 1, 0)), gbHash(c + int3(0, 0, 1)), gbHash(c + int3(0, 1, 1)));\n"
    "  float4 b = float4(gbHash(c + int3(1, 0, 0)), gbHash(c + int3(1, 1, 0)), gbHash(c + int3(1, 0, 1)), gbHash(c + 1));\n"
    "  a = lerp(a, b, f.x); a.xy = lerp(a.xz, a.yw, f.y); return lerp(a.x, a.y, f.z); }\n"
    /* the cover at a pixel (gbA), the ground's picture there (gbK), the height over the ground, the noise */
    "static float gbA = 0, gbHt = 0; static int gbK = 0; static float2 gbG = 0;\n"
    "void gbPre(float3 wp) {\n"
    "  gbG = (wp.xz - gbW.xy) * gbW.zw; gbHt = wp.y - gbH.SampleLevel(gbSm, gbG, 0);\n"
    "  [branch] if (gbHt < gbP.x && gbHt > -0.6 && all(gbG > 0) && all(gbG < 1)) {\n"
    "    float n = 0.6 * gbNoise(wp * 9) + 0.4 * gbNoise(wp * 27 + 5);\n"
    "    float top = gbP.x * saturate(0.1 + 1.25 * (n - 0.12)); gbA = 1 - smoothstep(top * 0.25, max(top, 0.004), gbHt);\n"
    /* the picture there; its borders between two grounds follow the noise, not the map's cells */
    "    int2 c = clamp((int2)(gbG * gbP.zw + (n - 0.5) * 2.5), 0, (int2)gbP.zw - 1); float id = floor(gbC.Load(int3(c, 0)).a * 255 + 0.5);\n"
    "    if (id < 0.5) gbA = 0; for (int j = 1; j < (int)gbP.y; j++) if (gbI[j] == id) gbK = j;\n"
    "  }\n"
    "}\n"
    /* sp: the surface's point (in a wheel's print its floor) */
    "void gbMix(inout float4 cur, float3 wp, float3 wv, float3 sp) {\n"
    "  float3 dx = ddx(wp), dy = ddy(wp); float w = gbA; int k = gbK;\n"
    "  [branch] if (w > 0) {\n"
    "    float3 light = gbC.SampleLevel(gbSm, gbG, 0).rgb;\n"
    /* laid on from the ground up the face */
    "    float3 N = cross(dx, dy); float nl = length(N); N = nl > 1e-12 ? N / nl : float3(0, 1, 0); if (dot(N, wv) < 0) N = -N;\n"
    "    float2 o = N.xz / max(length(N.xz), 1e-3) * (1 - saturate(N.y)); float s = gbS[k];\n"
    "    float2 uv = (sp.xz - o * gbHt) * s, ux = (dx.xz - o * dx.y) * s, uy = (dy.xz - o * dy.y) * s; float3 t;\n"
    "    [branch] if (k == 0) t = gbT0.SampleGrad(gbSt, uv, ux, uy).rgb;\n"
    "    else if (k == 1) t = gbT1.SampleGrad(gbSt, uv, ux, uy).rgb;\n"
    "    else if (k == 2) t = gbT2.SampleGrad(gbSt, uv, ux, uy).rgb;\n"
    "    else t = gbT3.SampleGrad(gbSt, uv, ux, uy).rgb;\n"
    "    w = saturate(w + (dot(t, 1.0 / 3.0) - 0.5) * 2.4 * w * (1 - w));\n"
    "    cur.rgb = lerp(cur.rgb, t * light, w);\n"
    "  }\n"
    "}\n";
/* before the stages and the relief (nrmathlsl.h s_mtPre, GBDM) */
const char g_ngbPre[] = "\n#define GBDM 1\n  gbPre(i.wpos.xyz);\n";
const char g_ngbPs[] = "  gbMix(cur, i.wpos.xyz, i.wv, i.wpos.xyz);\n";
const char g_ngbPsMat[] = "  gbMix(cur, i.wpos.xyz, i.wv, dmP);\n";
#else
typedef int ngndblend_c_unused;     /* (the Vulkan build: nothing here) */
#endif
