/* the native renderer (RC_NATIVE_RENDER): the vegetation, [Nature] Grass and Foliage (new code, not in the original game:
 * its grass is the ground's flat texture, its trees and bushes blended leaf cards). nveg.h has the interface,
 * research\reimpl\vegetation_levels.md the levels' grass and foliage, research\reimpl\compatibility_notes.md what
 * differs from the original.
 *
 * The grass (Grass=1, needs Materials=1: the grass textures are the material system's, include\material.h - a
 * MATDEF with grass > 0 clumps per square metre, grassHeight; a mod marks its own in materials.ini):
 *  - at a level's first view the static environment (g_scene->env) is walked once: every face with a layer that
 *    has a grass material gives triangles (world space, the base layer's and the light map's coordinates, the
 *    vertex colours); clumps are scattered on them (area x density, a hash per triangle, so every run is the same),
 *    each with the ground's colour at its root: the texture x the light map x the vertex colour (the level's
 *    combiner, ndrv.c drvSetTexStages: the light map MODULATEs), read from small CPU copies kept at the textures'
 *    upload (nvegTexUpload). A grass material that is not a ground (MATF_GROUND unset: the grassy hills, the rocks
 *    with tufts) only gets clumps where the texel is green. Faces steeper than about 50 degrees get none.
 *  - a two-layer ground brings each layer's grass by the weight the layer is drawn with (the mask or the vertex colour).
 *    Where grounds of different density or height meet, the change runs over the triangles beside the border in
 *    patches (grassDensities), and tufts of each stand up to 60 cm over it (grassSpill).
 *  - the clumps are binned in 4 m cells, each cell's clumps in a random order (their rank), so a prefix of a cell is
 *    an even thinning of it: a view draws the cells within the far distance and in the frustum, a cell's prefix by
 *    its nearest distance, and the vertex shader drops the clumps whose rank is above their own distance's share
 *    (smoothly: they shrink), widening the remaining blades.
 *  - one instanced draw per cell: BLADES blades a clump made from the vertex id (nveghlsl.h), wind by the weather
 *    (nvegWind), the realtime shadow of the dynamic casters as the ground takes it, the fog of the scene.
 *  - the cars flatten it: a wrapped trample map (5 cm texels, 102 m) holds per texel the time a car's body last
 *    covered it and the direction it went; the blades there lean that way and rise again over TRAMPLE_RECOVER s.
 *    Straw (MATF_HAY) does not spring back: with DepthTracks it lies flat in the wheels' own tracks, along them, as
 *    long as the track is drawn (cartrace.c nvegTrack / nvegTrackEnd). Visual only: the physics does not see it.
 * Test aids (rebuild only, default off): RCCARSRE_VEGSCAN=1 logs every texture of a level's environment with its
 * area (the levels' survey); RCCARSRE_GRASSDENS=<x> scales the density, RCCARSRE_GRASSDIST=<full>,<none> the
 * distances; RCCARSRE_GPUTIME=1 logs "Grass: GPU" every 120 views. */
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
#include "gmp.h"
#include "gmload.h"
#include "ptlight.h"
#include "modern.h"
#include "material.h"
#include "tex.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "r3d_camera.h"
#include "racers.h"
#include "carphys.h"
#include "weather.h"
#include "d3d8emu.h"
#include "d8be.h"
#include "drv.h"
#include "nr.h"
#include "natmo.h"              /* drvTrackFog */
#include "nrfx.h"
#include "nveg.h"
#include "nveghlsl.h"

#define CELL 4.0f                   /* the clumps' cells (m) */
#define MAX_CLUMPS 5000000          /* (the density is scaled down to stay below; 24 bytes each) */
#define BLADES 7                    /* the blades of a clump (nveghlsl.h) */
#define BLADE_VERTS 7               /* a blade's vertices: two on three levels, the tip */
#define GRASS_BOOST 7.0f            /* clumps drawn for one of MATDEF.grass's (a lawn: 40 -> 280 clumps, 1960 blades a m2) */
#define HAY_BOOST 5.0f              /* ... of loose straw's */
#define CLUMP_RADIUS 0.055f         /* a clump's blades around its root (m; less at the grass's edge) */
#define TRAMPLE_N 2048              /* the trample map's side (texels, a power of two) */
#define TRAMPLE_TEXEL 0.05f         /* its texel (m) */
#define TRAMPLE_RECOVER 9.0f        /* the blades' rising again (s) */
#define MAX_CARS 16

#define RELEASE(p, T) do { if (p) { T##_Release(p); (p) = NULL; } } while (0)

/* ---- the CPU copies of the textures' pixels (nvegTexUpload) ---- */

typedef struct VEGPIX {
    struct VEGPIX *next;
    const TEXTURE *t;
    int w, h;
    unsigned char *bgra;
    float avg[16][16][3];           /* the mean colour (rgb) of each 16th of its sides: the ground's broad colour */
} VEGPIX;
static VEGPIX *s_pix, *s_maskPix;    /* s_maskPix: small copies of the level's other textures (the grounds' masks) */

static int grassOn(void)
{
    return g_modern.grass && g_modern.materials;
}

static int folOn(void)
{
    return g_modern.foliage && g_modern.materials;
}

static void pixAverage(VEGPIX *p, int w, int h)
{
    int bx, by, x, y, k;
    for (by = 0; by < 16; by++)
        for (bx = 0; bx < 16; bx++) {
            int x0 = bx * w / 16, x1 = (bx + 1) * w / 16, y0 = by * h / 16, y1 = (by + 1) * h / 16, n = 0;
            double c[3] = {0.0, 0.0, 0.0};
            x1 = x1 > x0 ? x1 : x0 + 1, y1 = y1 > y0 ? y1 : y0 + 1;
            for (y = y0; y < y1; y++)
                for (x = x0; x < x1; x++, n++)
                    for (k = 0; k < 3; k++)
                        c[k] += p->bgra[((size_t)y * w + x) * 4 + 2 - k];
            for (k = 0; k < 3; k++)
                p->avg[by][bx][k] = (float)(c[k] / (255.0 * n));
        }
}

void nvegTexUpload(TEXTURE *t, const unsigned char *const *levels, int width, int height, int mips)
{
    MATDEF md;
    VEGPIX *p;
    int i, lm, side, w, h, mask = 0;
    if ((!grassOn() && !folOn()) || !t || !levels || !levels[0] || width < 1 || height < 1)
        return;
    lm = (t->state & 0x10) != 0;
    memset(&md, 0, sizeof(md));
    if (lm ? !grassOn() : !(matOfTexture(t, &md) && ((grassOn() && md.grass > 0.0f) ||
                                                     (folOn() && (md.flags & MATF_FOLIAGE))))) {
        if (!grassOn() || texIsModel(t))
            return;
        mask = 1;                   /* (it may be the mask between a ground's two layers) */
    }
    nvegTexRelease(t);
    side = mask ? 64 : lm || !(md.grass > 0.0f) ? 128 : 256;          /* (the level whose longer side is at most this: the colour, not the detail) */
    for (i = 0; i + 1 < mips && levels[i + 1] && ((width >> i) > side || (height >> i) > side); i++)
        ;
    w = width >> i, h = height >> i;
    w = w < 1 ? 1 : w;
    h = h < 1 ? 1 : h;
    p = (VEGPIX *)malloc(sizeof(VEGPIX));
    if (!p)
        return;
    p->bgra = (unsigned char *)malloc((size_t)w * h * 4);
    if (!p->bgra) {
        free(p);
        return;
    }
    memcpy(p->bgra, levels[i], (size_t)w * h * 4);
    pixAverage(p, w, h);
    p->t = t, p->w = w, p->h = h;
    p->next = mask ? s_maskPix : s_pix;
    if (mask)
        s_maskPix = p;
    else
        s_pix = p;
}

void nvegTexRelease(TEXTURE *t)
{
    VEGPIX **pp, *p;
    int k;
    for (k = 0; k < 2; k++)
        for (pp = k ? &s_maskPix : &s_pix; (p = *pp) != NULL; pp = &p->next)
            if (p->t == t) {
                *pp = p->next;
                free(p->bgra);
                free(p);
                return;
            }
}

static const VEGPIX *pixOf(const TEXTURE *t)
{
    const VEGPIX *p;
    for (p = s_pix; p; p = p->next)
        if (p->t == t)
            return p;
    return NULL;
}

static const VEGPIX *maskOf(const TEXTURE *t)
{
    const VEGPIX *p;
    for (p = s_maskPix; p; p = p->next)
        if (p->t == t)
            return p;
    return pixOf(t);
}

/* (Foliage) a leaf / cut-out texture's mips keep their coverage at the alpha test's threshold (material.c
 * matCoverageMips: each level's alpha scaled so the share above 0.5 is level 0's), so a crown stays full far away */
void nvegFoliageMips(TEXTURE *t, unsigned char *const *levels, int width, int height, int mips)
{
    MATDEF md;
    if (!g_modern.foliage || !g_modern.materials || !t || !levels || mips < 2 || !(t->state & TEXS_ALPHA) ||
        (t->state & (TEXS_CUBE | 0x10)) || !texIsModel(t))
        return;
    if (matOfTexture(t, &md) && (md.flags & (MATF_FOLIAGE | MATF_COVERAGE)))
        matCoverageMips(levels, width, height, mips);
}

/* bilinear, wrapped; rgb 0 .. 1 */
static void pixSample(const VEGPIX *p, float u, float v, float *rgb)
{
    float x = u * (float)p->w - 0.5f, y = v * (float)p->h - 0.5f, fx, fy;
    int x0, y0, dx, dy;
    fx = x - floorf(x), fy = y - floorf(y);
    x0 = (int)floorf(x), y0 = (int)floorf(y);
    rgb[0] = rgb[1] = rgb[2] = 0.0f;
    for (dy = 0; dy < 2; dy++)
        for (dx = 0; dx < 2; dx++) {
            int xi = ((x0 + dx) % p->w + p->w) % p->w, yi = ((y0 + dy) % p->h + p->h) % p->h;
            const unsigned char *q = p->bgra + ((size_t)yi * p->w + xi) * 4;
            float wgt = (dx ? fx : 1.0f - fx) * (dy ? fy : 1.0f - fy);
            rgb[0] += wgt * q[2] * (1.0f / 255.0f);
            rgb[1] += wgt * q[1] * (1.0f / 255.0f);
            rgb[2] += wgt * q[0] * (1.0f / 255.0f);
        }
}

/* the broad colour there (bilinear over the 16 x 16 means, wrapped) */
static void pixBroad(const VEGPIX *p, float u, float v, float *rgb)
{
    float x = u * 16.0f - 0.5f, y = v * 16.0f - 0.5f, fx = x - floorf(x), fy = y - floorf(y);
    int x0 = (int)floorf(x), y0 = (int)floorf(y), dx, dy, k;
    rgb[0] = rgb[1] = rgb[2] = 0.0f;
    for (dy = 0; dy < 2; dy++)
        for (dx = 0; dx < 2; dx++) {
            const float *q = p->avg[(y0 + dy) & 15][(x0 + dx) & 15];
            float wgt = (dx ? fx : 1.0f - fx) * (dy ? fy : 1.0f - fy);
            for (k = 0; k < 3; k++)
                rgb[k] += wgt * q[k];
        }
}

/* ---- the level's grass: triangles, clumps, cells ---- */

typedef struct GTRI {
    float p[3][3], uv[3][2], lm[3][2];
    float vc[3][3];                 /* the vertex colours (rgb) */
    float va[3];                    /* the vertex alphas of a blended ground layer (the converted PS2 levels' grounds
                                     * fade into each other by them), 1 on an opaque one */
    const TEXTURE *base, *lmap;
    const TEXTURE *mask;            /* a two-layer ground (0x463e70): the mask between its layers, at muv; else NULL */
    float muv[3][2];
    int upper;                      /* the grass is its second layer: seen by 1 - the weight */
    float dens[3], hgt[3];          /* the density and the height at the corners: the mean of the grounds that meet there */
    float densLo;                   /* the smallest of dens */
    float density, height;          /* (density: the largest of them) */
    int greenOnly, hay;
    int edge;                       /* bit k: its side k .. k + 1 is the grass's edge (no other triangle there) */
    float gx, gz;                   /* the slope: the height's change per metre along x and z */
} GTRI;

typedef struct CLUMP {              /* the instance (24 bytes) */
    float root[3];
    unsigned pack;                  /* bits 0 .. 7: the height (m x 255), 8 .. 15 / 16 .. 23: the ground's slope along
                                     * x / z (signed, 127 = 1.5), 24 .. 30: the blades' radius (mm), 31: hay */
    unsigned col;                   /* R8G8B8A8: the ground's colour, a: the light map's luminance */
    unsigned seed;                  /* high 16 bits: the rank in the cell (0 .. 65535), low 16: the hash */
} CLUMP;

typedef struct GCELL {
    int start, count;
    float y0, y1;
} GCELL;

static const R3DOBJ *s_env;         /* the environment the grass was made for */
static int s_scanTries;
static GTRI *s_tri;
static int s_nTri, s_capTri;
static CLUMP *s_clump;
static int s_nClump;
static GCELL *s_cell;
static const CLUMP *s_instFor;      /* the clumps the instance buffer holds */
static int s_nx, s_nz;
static int s_lightMapped;           /* the grass's ground has light maps */
static float s_x0, s_z0;

/* the survey (RCCARSRE_VEGSCAN=1): every texture of the environment, its area */
typedef struct SURV {
    const TEXTURE *t;
    double area;
    unsigned draw;                  /* the objects' draw flags seen (or) */
    int faces;
} SURV;
static SURV *s_surv;
static int s_nSurv, s_capSurv, s_survey;

static void survAdd(const TEXTURE *t, double area, unsigned draw)
{
    int i;
    for (i = 0; i < s_nSurv; i++)
        if (s_surv[i].t == t) {
            s_surv[i].area += area;
            s_surv[i].draw |= draw;
            s_surv[i].faces++;
            return;
        }
    if (s_nSurv == s_capSurv) {
        int cap = s_capSurv ? s_capSurv * 2 : 256;
        SURV *q = (SURV *)realloc(s_surv, (size_t)cap * sizeof(SURV));
        if (!q)
            return;
        s_surv = q, s_capSurv = cap;
    }
    s_surv[s_nSurv].t = t, s_surv[s_nSurv].area = area, s_surv[s_nSurv].draw = draw, s_surv[s_nSurv].faces = 1;
    s_nSurv++;
}

static int survCmp(const void *a, const void *b)
{
    double d = ((const SURV *)b)->area - ((const SURV *)a)->area;
    return d > 0 ? 1 : d < 0 ? -1 : 0;
}

static int envVar(const char *name, char *buf, int n)
{
    const char *e = getenv(name);
    if (!e || !e[0])
        return 0;
    lstrcpynA(buf, e, n);
    return 1;
}

/* matOfTexture (names against the materials' globs), kept per texture for a level's walks (matSeenClear before) */
#define SEEN 1024
static struct { const TEXTURE *t; int has; MATDEF md; } s_seen[SEEN];

static void matSeenClear(void)
{
    memset(s_seen, 0, sizeof(s_seen));
}

static int matSeen(const TEXTURE *t, MATDEF *md)
{
    unsigned h = (unsigned)((size_t)t >> 4) * 2654435761u >> 22;
    if (s_seen[h].t != t) {
        s_seen[h].t = t;
        s_seen[h].has = matOfTexture(t, &s_seen[h].md);
    }
    *md = s_seen[h].md;
    return s_seen[h].has;
}

static void xform(const float *m, const float *v, float *out)
{
    int k;
    for (k = 0; k < 3; k++)
        out[k] = v[0] * m[k] + v[1] * m[4 + k] + v[2] * m[8 + k] + m[12 + k];
}

static float triArea(const float *a, const float *b, const float *c, float *nrm)
{
    float e1[3], e2[3], n[3], l;
    int k;
    for (k = 0; k < 3; k++)
        e1[k] = b[k] - a[k], e2[k] = c[k] - a[k];
    n[0] = e1[1] * e2[2] - e1[2] * e2[1];
    n[1] = e1[2] * e2[0] - e1[0] * e2[2];
    n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (nrm)
        for (k = 0; k < 3; k++)
            nrm[k] = l > 1e-12f ? n[k] / l : 0.0f;
    return 0.5f * l;
}

static void vcol(const R3DOBJ *o, int vi, float *rgb)
{
    unsigned c = o->vcolor ? (unsigned)o->vcolor[vi] : 0xffffffffu;
    rgb[0] = (float)(c >> 16 & 0xff) / 255.0f;
    rgb[1] = (float)(c >> 8 & 0xff) / 255.0f;
    rgb[2] = (float)(c & 0xff) / 255.0f;
}

static void uvOf(const R3DOBJ *o, const R3DFACE *f, int corner, int layer, float *uv)
{
    int ui = f->uv ? f->uv[f->nAll * corner + layer] : 0;
    uv[0] = o->uvs && ui < o->nUVs ? o->uvs[ui][0] : 0.0f;
    uv[1] = o->uvs && ui < o->nUVs ? o->uvs[ui][1] : 0.0f;
}

static void scanObj(const R3DOBJ *o)
{
    int fi, c, l;
    if (!o->faces || !o->verts)
        return;
    if (s_survey && o->nFaces > 0 && o->nVerts > 0) {  /* (the survey: the foliage objects and their size) */
        MATDEF md;
        const R3DFACE *f = &o->faces[0];
        for (l = 0; f->tex && l < f->nLayers; l++)
            if (f->tex[l] && !(f->tex[l]->state & 0x10) && matOfTexture(f->tex[l], &md) &&
                (md.flags & (MATF_FOLIAGE | MATF_COVERAGE))) {
                float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, w[3];
                int v, k;
                for (v = 0; v < o->nVerts; v++) {
                    xform(o->world, o->verts[v], w);
                    for (k = 0; k < 3; k++)
                        lo[k] = w[k] < lo[k] ? w[k] : lo[k], hi[k] = w[k] > hi[k] ? w[k] : hi[k];
                }
                logMsg("VEGSCAN foliage object %s (%s): %i faces, %i verts, draw %08x, size %.1f x %.1f x %.1f m at "
                       "%.1f %.1f %.1f", o->name, f->tex[l]->name, o->nFaces, o->nVerts, o->draw, hi[0] - lo[0],
                       hi[1] - lo[1], hi[2] - lo[2], 0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]),
                       0.5f * (lo[2] + hi[2]));
                break;
            }
    }
    for (fi = 0; fi < o->nFaces; fi++) {
        const R3DFACE *f = &o->faces[fi];
        MATDEF md;
        LAYERSETUP ls;
        int lb = -1, ll = -1, lay, two = 0;
        float wp[64][3];
        double area = 0.0;
        if (f->n < 3 || f->n > 64 || !f->tex || !f->idx)
            continue;
        for (c = 0; c < f->n; c++)
            xform(o->world, o->verts[f->idx[c]], wp[c]);
        for (c = 1; c + 1 < f->n; c++)
            area += triArea(wp[0], wp[c], wp[c + 1], NULL);
        for (l = 0; l < f->nLayers; l++) {
            const TEXTURE *t = f->tex[l];
            if (!t)
                continue;
            if (t->state & 0x10) {
                if (ll < 0)
                    ll = l;
            } else {
                if (lb < 0)
                    lb = l;
                if (s_survey)
                    survAdd(t, area, o->draw);
            }
        }
        if (lb < 0 || !grassOn())
            continue;
        /* the ground's layers as they are drawn (ndrv3d.c shaderSelect): one, or two weighted by a mask (0x463e70) or by the
         * vertex colour (0x464620); each brings its own grass by its own weight */
        matSortLayers(f->nLayers, f->tex, (const unsigned *)f->slot, &ls);
        if (ls.tex[0] && ls.tex[1] && ls.tex[8])
            two = 1;
        else if (ls.tex[0] && ls.tex[1] && !ls.tex[4] && !(o->draw & 0x1000000))
            two = 2;
        else if (ls.tex[0] && ls.tex[1] && ls.tex[4])
            continue;               /* (0x50ce70 draws nothing) */
        for (lay = 0; lay < (two ? 2 : 1); lay++)
        for (c = 1; c + 1 < f->n; c++) {
            const int lt = two ? ls.layer[lay] : lb, lu = two == 2 ? ls.layer[0] : lt;      /* (0x464620: both by BAS1's coordinates) */
            int cs[3], k;
            GTRI *g;
            float nrm[3];
            if (!matSeen(f->tex[lt], &md) || md.grass <= 0.0f)
                break;
            cs[0] = 0, cs[1] = c, cs[2] = c + 1;
            if (triArea(wp[cs[0]], wp[cs[1]], wp[cs[2]], nrm) < 1e-6f || fabsf(nrm[1]) < 0.64f)
                continue;
            if (s_nTri == s_capTri) {
                int cap = s_capTri ? s_capTri * 2 : 4096;
                GTRI *q = (GTRI *)realloc(s_tri, (size_t)cap * sizeof(GTRI));
                if (!q)
                    return;
                s_tri = q, s_capTri = cap;
            }
            g = &s_tri[s_nTri++];
            for (k = 0; k < 3; k++) {
                memcpy(g->p[k], wp[cs[k]], sizeof(g->p[k]));
                uvOf(o, f, cs[k], lu, g->uv[k]);
                if (ll >= 0)
                    uvOf(o, f, cs[k], ll, g->lm[k]);
                else
                    g->lm[k][0] = g->lm[k][1] = 0.0f;
                vcol(o, f->idx[cs[k]], g->vc[k]);
                g->va[k] = (o->draw & 1) && o->vcolor ? (float)((unsigned)o->vcolor[f->idx[cs[k]]] >> 24) / 255.0f : 1.0f;
                if (two == 2) {     /* (the vertex colour is the weight, not a light) */
                    float w = (g->vc[k][0] + g->vc[k][1] + g->vc[k][2]) / 3.0f;
                    g->va[k] = lay ? 1.0f - w : w;
                    g->vc[k][0] = g->vc[k][1] = g->vc[k][2] = 1.0f;
                }
                if (two == 1)
                    uvOf(o, f, cs[k], ls.layer[4], g->muv[k]);
                g->hgt[k] = md.grassHeight;
                g->dens[k] = (md.flags & MATF_HAY) ? md.grass * (HAY_BOOST / GRASS_BOOST) : md.grass;
            }
            g->mask = two == 1 ? ls.tex[8] : NULL;
            g->upper = lay;
            g->base = f->tex[lt];
            g->lmap = ll >= 0 ? f->tex[ll] : NULL;
            g->density = (md.flags & MATF_HAY) ? md.grass * (HAY_BOOST / GRASS_BOOST) : md.grass;
            g->height = md.grassHeight;
            g->greenOnly = !(md.flags & MATF_GROUND);
            g->hay = (md.flags & MATF_HAY) != 0;
            g->edge = 0;
            g->gx = -nrm[0] / nrm[1], g->gz = -nrm[2] / nrm[1];
        }
    }
}

static void scanTree(const R3DOBJ *o, int depth)
{
    const R3DOBJ *first, *c;
    if (!o || depth > 64)
        return;
    scanObj(o);
    if (!(first = o->child))
        return;
    c = first;
    do {
        scanTree(c, depth + 1);
        c = c->next;
    } while (c && c != first);
}

static unsigned hash32(unsigned n)
{
    n = (n ^ 61u) ^ (n >> 16);
    n *= 9u;
    n ^= n >> 4;
    n *= 0x27d4eb2du;
    n ^= n >> 15;
    return n;
}

static float rnd01(unsigned n)
{
    return (float)(hash32(n) & 0xffffffu) * (1.0f / 16777216.0f);
}

static void grassFree(void)
{
    free(s_tri);
    s_tri = NULL;
    s_nTri = s_capTri = 0;
    free(s_clump);
    s_clump = NULL;
    s_nClump = 0;
    s_instFor = NULL;               /* (another array may get the same address) */
    free(s_cell);
    s_cell = NULL;
    s_nx = s_nz = 0;
}

static float s_densScale = 1.0f, s_densUsed = 1.0f;

static int greenTexel(const float *c)
{
    float lo = c[0] < c[2] ? c[0] : c[2];
    return c[1] > c[0] * 1.02f && c[1] > c[2] * 1.12f && c[1] - lo > 0.05f;
}

/* the sides of the triangles that no other grass triangle shares: the blades stay inside them */
typedef struct GEDGE {
    unsigned long long key;
    int tri, side;
} GEDGE;

static int edgeCmp(const void *a, const void *b)
{
    unsigned long long x = ((const GEDGE *)a)->key, y = ((const GEDGE *)b)->key;
    return x < y ? -1 : x > y;
}

static unsigned long long vertKey(const float *p)
{
    unsigned long long k = 1469598103934665603ull;
    int i;
    for (i = 0; i < 3; i++)
        k = (k ^ (unsigned)(int)floorf(p[i] * 100.0f + 0.5f)) * 1099511628211ull, k ^= k >> 29;
    return k;
}

#define SPILL 0.6f                  /* m over the border */
static struct { int a, side, b; } *s_pair;  /* the sides where the triangle a's ground meets another one's (b) */
static int s_nPair;

static void grassEdges(void)
{
    GEDGE *e = (GEDGE *)malloc((size_t)s_nTri * 3 * sizeof(GEDGE) + 1);
    int i, k, n = 0;
    if (!e)
        return;
    for (i = 0; i < s_nTri; i++)
        for (k = 0; k < 3; k++) {
            unsigned long long a = vertKey(s_tri[i].p[k]), b = vertKey(s_tri[i].p[(k + 1) % 3]);
            e[n].key = a + b;           /* (the same from either side) */
            e[n].tri = i, e[n].side = k;
            n++;
        }
    qsort(e, (size_t)n, sizeof(GEDGE), edgeCmp);
    for (i = 0; i < n; i++)
        if ((i == 0 || e[i - 1].key != e[i].key) && (i + 1 == n || e[i + 1].key != e[i].key))
            s_tri[e[i].tri].edge |= 1 << e[i].side;
    free(s_pair), s_pair = NULL;     /* (an earlier try) */
    for (k = 0; k < 2; k++) {       /* the borders between two grounds: counted, kept */
        for (i = 0, s_nPair = 0; i + 1 < n; i++) {
            const GTRI *a = &s_tri[e[i].tri], *b = &s_tri[e[i + 1].tri];
            if (e[i].key != e[i + 1].key || a->base == b->base || a->hay || b->hay || a->mask || b->mask)
                continue;
            if (s_pair) {
                s_pair[s_nPair].a = e[i].tri, s_pair[s_nPair].side = e[i].side, s_pair[s_nPair].b = e[i + 1].tri;
                s_pair[s_nPair + 1].a = e[i + 1].tri, s_pair[s_nPair + 1].side = e[i + 1].side, s_pair[s_nPair + 1].b = e[i].tri;
            }
            s_nPair += 2;
        }
        if (!k && !(s_pair = malloc((size_t)s_nPair * sizeof(*s_pair) + 1))) {
            s_nPair = 0;
            break;
        }
    }
    free(e);
}

/* a smooth noise of the ground's plane, 0 .. 1 */
static float patch(float x, float z)
{
    float fx = floorf(x), fz = floorf(z), tx = x - fx, tz = z - fz, c[4];
    int i;
    for (i = 0; i < 4; i++)
        c[i] = rnd01((unsigned)((int)fx + (i & 1)) * 73856093u ^ (unsigned)((int)fz + (i >> 1)) * 19349663u);
    tx = tx * tx * (3.0f - 2.0f * tx), tz = tz * tz * (3.0f - 2.0f * tz);
    return (c[0] + (c[1] - c[0]) * tx) * (1.0f - tz) + (c[2] + (c[3] - c[2]) * tx) * tz;
}

/* where grounds of different density meet, their corners take the mean: the grass thins out over the triangles beside the
 * border, not along its straight line */
static void grassDensities(void)
{
    GEDGE *e = (GEDGE *)malloc((size_t)s_nTri * 3 * sizeof(GEDGE) + 1);
    int i, j, k, m, n = 0;
    if (!e)
        return;
    for (i = 0; i < s_nTri; i++)
        for (k = 0; k < 3; k++, n++) {
            e[n].key = vertKey(s_tri[i].p[k]) * 2u + (s_tri[i].hay ? 1u : 0u);
            e[n].tri = i, e[n].side = k;
        }
    qsort(e, (size_t)n, sizeof(GEDGE), edgeCmp);
    for (i = 0; i < n; i = j) {
        float lo = 1e30f, hi = 0.0f, h0 = 1e30f, h1 = 0.0f;
        for (j = i; j < n && e[j].key == e[i].key; j++) {
            float d = s_tri[e[j].tri].density;
            float t = s_tri[e[j].tri].height;
            lo = d < lo ? d : lo, hi = d > hi ? d : hi;
            h0 = t < h0 ? t : h0, h1 = t > h1 ? t : h1;
        }
        for (m = i; m < j && (hi > lo || h1 > h0); m++) {
            s_tri[e[m].tri].dens[e[m].side] = 0.5f * (lo + hi);
            s_tri[e[m].tri].hgt[e[m].side] = 0.5f * (h0 + h1);
        }
    }
    for (i = 0; i < s_nTri; i++) {
        GTRI *g = &s_tri[i];
        g->density = g->dens[0] > g->dens[1] ? g->dens[0] : g->dens[1];
        g->density = g->dens[2] > g->density ? g->dens[2] : g->density;
        g->densLo = g->dens[0] < g->dens[1] ? g->dens[0] : g->dens[1];
        g->densLo = g->dens[2] < g->densLo ? g->dens[2] : g->densLo;
    }
    free(e);
}

/* the clump's radius at p: CLUMP_RADIUS, less within that of the grass's edge */
static float clumpRadius(const GTRI *g, const float *p)
{
    float r = CLUMP_RADIUS;
    int k;
    for (k = 0; k < 3; k++)
        if (g->edge & 1 << k) {
            const float *a = g->p[k], *b = g->p[(k + 1) % 3];
            float dx = b[0] - a[0], dz = b[2] - a[2], l = sqrtf(dx * dx + dz * dz), d;
            if (l < 1e-5f)
                continue;
            d = fabsf((p[0] - a[0]) * dz - (p[2] - a[2]) * dx) / l;
            r = d < r ? d : r;
        }
    return r;
}

static unsigned packSnorm(float v)
{
    float x = v / 1.5f;
    x = x < -1.0f ? -1.0f : x > 1.0f ? 1.0f : x;
    return (unsigned)(int)floorf(x * 127.0f + 0.5f) & 0xffu;
}

/* a clump of the ground g's grass (its colour at the corners' weights b0 .. b2) standing at root on the triangle q (g itself,
 * or its neighbour: grassSpill); 0 where g has no green */
static int clumpAt(CLUMP *cl, const GTRI *g, float b0, float b1, float b2, const GTRI *q, const float *root, unsigned h)
{
    const VEGPIX *pb = pixOf(g->base), *pl = g->lmap ? pixOf(g->lmap) : NULL;
    float rgb[3], broad[3], lm[3] = {1.0f, 1.0f, 1.0f}, u, v, lum, hg;
    int j;
    u = b0 * g->uv[0][0] + b1 * g->uv[1][0] + b2 * g->uv[2][0];
    v = b0 * g->uv[0][1] + b1 * g->uv[1][1] + b2 * g->uv[2][1];
    pixSample(pb, u, v, rgb);
    pixBroad(pb, u, v, broad);
    if (g->greenOnly && !greenTexel(rgb))
        return 0;
    for (j = 0; j < 3; j++)     /* (the ground's broad colour with some of its grain; a tuft its own) */
        rgb[j] = g->greenOnly ? rgb[j] : 0.35f * rgb[j] + 0.65f * broad[j];
    if (pl) {
        u = b0 * g->lm[0][0] + b1 * g->lm[1][0] + b2 * g->lm[2][0];
        v = b0 * g->lm[0][1] + b1 * g->lm[1][1] + b2 * g->lm[2][1];
        pixSample(pl, u, v, lm);
    }
    for (j = 0; j < 3; j++) {
        float vc = b0 * g->vc[0][j] + b1 * g->vc[1][j] + b2 * g->vc[2][j];
        rgb[j] = rgb[j] * lm[j] * vc;
        rgb[j] = rgb[j] > 1.0f ? 1.0f : rgb[j];
        cl->root[j] = root[j];
    }
    lum = (lm[0] + lm[1] + lm[2]) * (1.0f / 3.0f);
    lum = lum > 1.0f ? 1.0f : lum;
    hg = b0 * g->hgt[0] + b1 * g->hgt[1] + b2 * g->hgt[2];
    cl->pack = (unsigned)((hg > 1.0f ? 1.0f : hg) * 255.0f + 0.5f) |
               packSnorm(q->gx) << 8 | packSnorm(q->gz) << 16 |
               (unsigned)(clumpRadius(q, cl->root) * 1000.0f) << 24 | (g->hay ? 0x80000000u : 0u);
    cl->col = (unsigned)(rgb[0] * 255.0f + 0.5f) | (unsigned)(rgb[1] * 255.0f + 0.5f) << 8 |
              (unsigned)(rgb[2] * 255.0f + 0.5f) << 16 | (unsigned)(lum * 255.0f + 0.5f) << 24;
    cl->seed = hash32(h + 7u) & 0xffffu;
    return 1;
}

/* where two different grassy grounds meet, tufts of each stand up to 60 cm over the border, in patches: the textures' straight
 * line is covered. Returns the clumps added at cl (at most cap) */
static int grassSpill(CLUMP *cl, int cap, float scale)
{
    int i, k, n = 0;
    for (i = 0; i < s_nPair && n < cap; i++) {
        const GTRI *a = &s_tri[s_pair[i].a], *q = &s_tri[s_pair[i].b];
        const float *p0 = a->p[s_pair[i].side], *p1 = a->p[(s_pair[i].side + 1) % 3], *p2 = a->p[(s_pair[i].side + 2) % 3];
        float dx = p1[0] - p0[0], dz = p1[2] - p0[2], l = sqrtf(dx * dx + dz * dz), nx, nz, want;
        int m;
        if (l < 0.02f || fabsf(a->gx - q->gx) + fabsf(a->gz - q->gz) > 0.8f)
            continue;
        nx = dz / l, nz = -dx / l;                  /* out of a */
        if ((p2[0] - p0[0]) * nx + (p2[2] - p0[2]) * nz > 0.0f)
            nx = -nx, nz = -nz;
        want = l * SPILL * a->density * scale * 1.5f;
        m = (int)(want + rnd01((unsigned)i * 40503u + 11u));
        for (k = 0; k < m && n < cap; k++) {
            unsigned h = hash32((unsigned)i * 15731u + (unsigned)k * 789221u + 977u);
            float t = rnd01(h), e = rnd01(h + 1u), x = p0[0] + dx * t, z = p0[2] + dz * t, w, d, det, b[3], c[3], root[3];
            const GTRI *s;
            int r;
            w = SPILL * (0.12f + 0.88f * (0.6f * patch(x * 2.3f, z * 2.3f) + 0.4f * patch(x * 7.1f, z * 7.1f)));
            d = e * SPILL;
            if (d > w)
                continue;
            for (r = 0; r < 2; r++) {   /* c: the place on q; b: its mirror on a, for the colour */
                float px = x + nx * (r ? -d : d), pz = z + nz * (r ? -d : d), *o = r ? b : c, sum;
                s = r ? a : q;
                det = (s->p[1][2] - s->p[2][2]) * (s->p[0][0] - s->p[2][0]) + (s->p[2][0] - s->p[1][0]) * (s->p[0][2] - s->p[2][2]);
                if (fabsf(det) < 1e-9f)
                    break;
                o[0] = ((s->p[1][2] - s->p[2][2]) * (px - s->p[2][0]) + (s->p[2][0] - s->p[1][0]) * (pz - s->p[2][2])) / det;
                o[1] = ((s->p[2][2] - s->p[0][2]) * (px - s->p[2][0]) + (s->p[0][0] - s->p[2][0]) * (pz - s->p[2][2])) / det;
                o[2] = 1.0f - o[0] - o[1];
                if (!r && (o[0] < 0.0f || o[1] < 0.0f || o[2] < 0.0f))
                    break;
                o[0] = o[0] < 0.0f ? 0.0f : o[0], o[1] = o[1] < 0.0f ? 0.0f : o[1], o[2] = o[2] < 0.0f ? 0.0f : o[2];
                sum = o[0] + o[1] + o[2];
                o[0] /= sum, o[1] /= sum, o[2] /= sum;
            }
            if (r < 2 || q->va[0] * c[0] + q->va[1] * c[1] + q->va[2] * c[2] < 0.5f ||
                a->va[0] * b[0] + a->va[1] * b[1] + a->va[2] * b[2] < 0.5f)
                continue;
            for (r = 0; r < 3; r++)
                root[r] = c[0] * q->p[0][r] + c[1] * q->p[1][r] + c[2] * q->p[2][r];
            n += clumpAt(&cl[n], a, b[0], b[1], b[2], q, root, h);
        }
    }
    return n;
}

/* the clumps of the triangles; 0 when a texture's pixels are missing still (the scan is tried again) */
static int grassMake(void)
{
    int64_t t0 = platCounter();
    double want = 0.0, extra = 0.0;
    float scale = s_densScale * GRASS_BOOST;
    int i, n = 0, cap, *cellOf, *fill;
    float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
    CLUMP *sorted;
    for (i = 0; i < s_nTri; i++)
        if (!pixOf(s_tri[i].base) || (s_tri[i].mask && !maskOf(s_tri[i].mask)))
            return 0;
    grassDensities();
    for (i = 0; i < s_nTri; i++) {
        want += triArea(s_tri[i].p[0], s_tri[i].p[1], s_tri[i].p[2], NULL) * s_tri[i].density;
    }
    if (want * scale > MAX_CLUMPS)
        scale = (float)(MAX_CLUMPS / want);
    s_densUsed = scale;
    grassEdges();
    for (i = 0, s_lightMapped = 0; i < s_nTri && !s_lightMapped; i++)
        s_lightMapped = s_tri[i].lmap != NULL;
    for (i = 0; i < s_nPair; i++) {
        const GTRI *g = &s_tri[s_pair[i].a];
        const float *p0 = g->p[s_pair[i].side], *p1 = g->p[(s_pair[i].side + 1) % 3];
        extra += sqrtf((p1[0] - p0[0]) * (p1[0] - p0[0]) + (p1[2] - p0[2]) * (p1[2] - p0[2])) * SPILL * g->density * scale * 1.5 + 1.0;
    }
    cap = (int)(want * scale * 1.05 + extra) + 1024;
    s_clump = (CLUMP *)malloc((size_t)cap * sizeof(CLUMP));
    if (!s_clump)
        return 1;
    for (i = 0; i < s_nTri && n < cap; i++) {
        const GTRI *g = &s_tri[i];
        const VEGPIX *pm = g->mask ? maskOf(g->mask) : NULL;
        float a = triArea(g->p[0], g->p[1], g->p[2], NULL) * g->density * scale;
        int k, m = (int)a + (rnd01((unsigned)i * 2654435761u) < a - floorf(a) ? 1 : 0);
        for (k = 0; k < m && n < cap; k++) {
            unsigned h = hash32((unsigned)i * 7919u + (unsigned)k * 104729u + 1u);
            float r1 = sqrtf(rnd01(h)), r2 = rnd01(h + 1u), b0 = 1.0f - r1, b1 = r1 * (1.0f - r2), b2 = r1 * r2;
            float root[3];
            int j;
            CLUMP *cl = &s_clump[n];
            {   /* (a faded layer: as many clumps as it shows) */
                float al = b0 * g->va[0] + b1 * g->va[1] + b2 * g->va[2];
                float dn = b0 * g->dens[0] + b1 * g->dens[1] + b2 * g->dens[2];
                if (pm) {
                    float w[3];
                    pixSample(pm, b0 * g->muv[0][0] + b1 * g->muv[1][0] + b2 * g->muv[2][0],
                              b0 * g->muv[0][1] + b1 * g->muv[1][1] + b2 * g->muv[2][1], w);
                    w[0] = (w[0] + w[1] + w[2]) / 3.0f;
                    al *= g->upper ? 1.0f - w[0] : w[0];
                }
                if (g->densLo < g->density * 0.999f) {     /* (the change in patches, not an even ramp) */
                    float px = b0 * g->p[0][0] + b1 * g->p[1][0] + b2 * g->p[2][0], pz = b0 * g->p[0][2] + b1 * g->p[1][2] + b2 * g->p[2][2];
                    dn += (patch(px * 1.4f, pz * 1.4f) * 0.65f + patch(px * 4.3f, pz * 4.3f) * 0.35f - 0.5f) * 1.3f * (g->density - g->densLo);
                    if (rnd01(h + 3u) * g->density > (dn < g->densLo ? g->densLo : dn))
                        continue;
                }
                if (al < 0.999f && rnd01(h + 2u) > al * al * (3.0f - 2.0f * al))
                    continue;
            }
            for (j = 0; j < 3; j++)
                root[j] = b0 * g->p[0][j] + b1 * g->p[1][j] + b2 * g->p[2][j];
            if (!clumpAt(cl, g, b0, b1, b2, g, root, h))
                continue;
            n++;
        }
    }
    n += grassSpill(s_clump + n, cap - n, scale);
    for (i = 0; i < n; i++) {
        const CLUMP *cl = &s_clump[i];
        x0 = cl->root[0] < x0 ? cl->root[0] : x0, x1 = cl->root[0] > x1 ? cl->root[0] : x1;
        z0 = cl->root[2] < z0 ? cl->root[2] : z0, z1 = cl->root[2] > z1 ? cl->root[2] : z1;
    }
    s_nClump = n;
    if (!n)
        return 1;
    /* the cells: counted, filled, each shuffled (its order is the clumps' rank) */
    s_x0 = x0, s_z0 = z0;
    s_nx = (int)((x1 - x0) / CELL) + 1;
    s_nz = (int)((z1 - z0) / CELL) + 1;
    s_cell = (GCELL *)calloc((size_t)s_nx * s_nz, sizeof(GCELL));
    cellOf = (int *)malloc((size_t)n * sizeof(int));
    sorted = (CLUMP *)malloc((size_t)n * sizeof(CLUMP));
    fill = (int *)calloc((size_t)s_nx * s_nz, sizeof(int));
    if (!s_cell || !cellOf || !sorted || !fill) {
        free(cellOf), free(sorted), free(fill);
        grassFree();
        return 1;
    }
    for (i = 0; i < n; i++) {
        int cx = (int)((s_clump[i].root[0] - x0) / CELL), cz = (int)((s_clump[i].root[2] - z0) / CELL);
        cx = cx < 0 ? 0 : cx >= s_nx ? s_nx - 1 : cx;
        cz = cz < 0 ? 0 : cz >= s_nz ? s_nz - 1 : cz;
        cellOf[i] = cz * s_nx + cx;
        s_cell[cellOf[i]].count++;
    }
    for (i = 0, cap = 0; i < s_nx * s_nz; i++) {
        s_cell[i].start = cap;
        cap += s_cell[i].count;
        s_cell[i].y0 = 1e30f, s_cell[i].y1 = -1e30f;
    }
    for (i = 0; i < n; i++) {
        GCELL *c = &s_cell[cellOf[i]];
        sorted[c->start + fill[cellOf[i]]++] = s_clump[i];
        c->y0 = s_clump[i].root[1] < c->y0 ? s_clump[i].root[1] : c->y0;
        c->y1 = s_clump[i].root[1] + 0.3f > c->y1 ? s_clump[i].root[1] + 0.3f : c->y1;
    }
    for (i = 0; i < s_nx * s_nz; i++) {
        GCELL *c = &s_cell[i];
        int j;
        for (j = c->count - 1; j > 0; j--) {
            int r = (int)(hash32((unsigned)(c->start + j) * 31u + 5u) % (unsigned)(j + 1));
            CLUMP t = sorted[c->start + j];
            sorted[c->start + j] = sorted[c->start + r];
            sorted[c->start + r] = t;
        }
        for (j = 0; j < c->count; j++)
            sorted[c->start + j].seed = (sorted[c->start + j].seed & 0xffffu) |
                                        (unsigned)((double)j * 65536.0 / (double)c->count) << 16;
    }
    free(s_clump);
    s_clump = sorted;
    free(cellOf), free(fill);
    free(s_pair);
    s_pair = NULL;
    s_nPair = 0;
    logMsg("Grass: made in %.0f ms", (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq());
    return 1;
}

/* the survey's log (RCCARSRE_VEGSCAN=1) and the grass's numbers */
static void scanLog(const char *level)
{
    int i;
    if (s_survey && s_nSurv) {
        qsort(s_surv, (size_t)s_nSurv, sizeof(SURV), survCmp);
        logMsg("VEGSCAN %s: %i textures (name, area m2, faces, draw flags, alpha, surface, material flags, grass)",
               level, s_nSurv);
        for (i = 0; i < s_nSurv; i++) {
            const TEXTURE *t = s_surv[i].t;
            MATDEF md;
            int has = matOfTexture(t, &md);
            logMsg("VEGSCAN %s: %-24s %10.1f %6i draw %08x alpha %i surf %04x mat %04x grass %.0f", level, t->name,
                   s_surv[i].area, s_surv[i].faces, s_surv[i].draw, (t->state & TEXS_ALPHA) ? 1 : 0, t->surface,
                   has ? md.flags : 0u, has ? md.grass : 0.0f);
        }
    }
    s_nSurv = 0;
    if (grassOn() && s_cell) {      /* (a test aid: the densest cells, for RCCARSRE_FIXCAM) */
        int best[3] = {-1, -1, -1}, k, j;
        for (i = 0; i < s_nx * s_nz; i++)
            for (k = 0; k < 3; k++)
                if (best[k] < 0 || s_cell[i].count > s_cell[best[k]].count) {
                    for (j = 2; j > k; j--)
                        best[j] = best[j - 1];
                    best[k] = i;
                    break;
                }
        for (k = 0; k < 3; k++)
            if (best[k] >= 0 && s_cell[best[k]].count)
                logMsg("Grass: %s: dense cell at x %.1f z %.1f, y %.2f: %i clumps", level,
                       s_x0 + ((float)(best[k] % s_nx) + 0.5f) * CELL, s_z0 + ((float)(best[k] / s_nx) + 0.5f) * CELL,
                       s_cell[best[k]].y0, s_cell[best[k]].count);
    }
    if (grassOn())
        logMsg("Grass: %s: %i grass triangles, %i clumps (density x %.2f), %i x %i cells of %.0f m", level, s_nTri,
               s_nClump, s_densUsed, s_nx, s_nz, CELL);
}

/* ---- the clock, the wind ---- */

static float s_time = 1.0f;
static int s_timeFrame = -1;

static void clockStep(void)
{
    int f = nrFrameNo();
    if (f != s_timeFrame) {
        float dt = g_gmp.dt;
        s_timeFrame = f;
        if (dt > 0.0f && dt < 0.5f && !(g_modern.pauseFreeze && gmGetMap() && gmpIsGMPIdle()))   /* (a paused race) */
            s_time += dt;
    }
}

float nvegClock(void)
{
    clockStep();
    return s_time;
}

/* Interim (no weather of the extension mod defines a wind): calm 1, rain 1.7, the storm (rain with lightning) 2.6,
 * another weather (snow, fog, night) 1.3 */
float nvegWind(void)
{
    const WEATHERDEF *w = weatherDef();
    if (!w)
        return 1.0f;
    if (w->rain && w->lightning)
        return 2.6f;
    if (w->rain)
        return 1.7f;
    return 1.3f;
}

/* ---- the trample map ---- */

static float (*s_tram)[2];          /* per texel: the time pressed (0 never), the direction (radians, x z) */
typedef struct TBOX { int x0, z0, x1, z1; } TBOX;       /* (unwrapped texels, inclusive) */
#define MAX_BOXES 64
static TBOX s_box[MAX_BOXES];       /* the changed parts since the last upload */
static int s_nBox, s_tramAll;       /* ... the whole map */
static float s_trackLife = 60.0f;   /* a wheel track's life (s; cartrace.c s_timeLife) */
static float s_carPrev[MAX_CARS][3];
static int s_carHave[MAX_CARS];

/* the ground's height under (x, z) from the clumps of its cell (none near: -1e30) */
static float groundAt(float x, float z, int *hay)
{
    int cx = (int)floorf((x - s_x0) / CELL), cz = (int)floorf((z - s_z0) / CELL), i, n;
    float best = 1e30f, y = -1e30f;
    const GCELL *c;
    if (!s_cell || cx < 0 || cz < 0 || cx >= s_nx || cz >= s_nz)
        return -1e30f;
    c = &s_cell[cz * s_nx + cx];
    n = c->count < 256 ? c->count : 256;
    for (i = 0; i < n; i++) {
        const CLUMP *k = &s_clump[c->start + i];
        float dx = k->root[0] - x, dz = k->root[2] - z, d = dx * dx + dz * dz;
        if (d < best)
            best = d, y = k->root[1], *hay = (k->pack & 0x80000000u) != 0;
    }
    return best < 1.0f ? y : -1e30f;
}

static void dirtyBox(int x0, int z0, int x1, int z1)
{
    TBOX *b;
    if (s_nBox == MAX_BOXES) {
        s_tramAll = 1;
        return;
    }
    b = &s_box[s_nBox++];
    b->x0 = x0, b->z0 = z0, b->x1 = x1, b->z1 = z1;
}

static int trampleMap(void)
{
    if (!s_tram)
        s_tram = (float (*)[2])calloc((size_t)TRAMPLE_N * TRAMPLE_N, sizeof(float[2]));
    return s_tram != NULL;
}

/* a wheel's band from a to b (world), half its width each side: laid at the time when, along a -> b. fresh: over
 * everything; else only where nothing newer than since lies */
static void band(const float *a, const float *b, float half, float when, int fresh, float since)
{
    float dx = b[0] - a[0], dz = b[2] - a[2], l = sqrtf(dx * dx + dz * dz), dir;
    int x0, x1, z0, z1, ix, iz;
    if (l > 5.0f)
        return;
    if (l > 1e-4f)
        dx /= l, dz /= l;
    else
        dx = 1.0f, dz = 0.0f;
    dir = atan2f(dz, dx);
    x0 = (int)floorf(((a[0] < b[0] ? a[0] : b[0]) - half) / TRAMPLE_TEXEL);
    x1 = (int)floorf(((a[0] > b[0] ? a[0] : b[0]) + half) / TRAMPLE_TEXEL);
    z0 = (int)floorf(((a[2] < b[2] ? a[2] : b[2]) - half) / TRAMPLE_TEXEL);
    z1 = (int)floorf(((a[2] > b[2] ? a[2] : b[2]) + half) / TRAMPLE_TEXEL);
    for (iz = z0; iz <= z1; iz++)
        for (ix = x0; ix <= x1; ix++) {
            float px = ((float)ix + 0.5f) * TRAMPLE_TEXEL - a[0], pz = ((float)iz + 0.5f) * TRAMPLE_TEXEL - a[2];
            float u = px * dx + pz * dz, v = px * -dz + pz * dx;
            float *t;
            if (u < -0.5f * TRAMPLE_TEXEL || u > l + 0.5f * TRAMPLE_TEXEL || fabsf(v) > half)
                continue;
            t = s_tram[(iz & (TRAMPLE_N - 1)) * TRAMPLE_N + (ix & (TRAMPLE_N - 1))];
            if (!fresh && t[0] > since)
                continue;
            t[0] = when;
            t[1] = dir;
        }
    dirtyBox(x0, z0, x1, z1);
}

void nvegTrack(const float *a, const float *b, float half, float life)
{
    if (!grassOn() || !s_cell || !trampleMap())
        return;
    if (life > 0.1f)
        s_trackLife = life;
    band(a, b, half, s_time, 1, 0.0f);
}

void nvegTrackEnd(const float *a, const float *b, float half, float left)
{
    float laid = s_time - (s_trackLife - left);
    if (!grassOn() || !s_cell || !trampleMap())
        return;
    /* (gone at once: the time put back so far that the straw is up) */
    band(a, b, half, s_time > s_trackLife ? s_time - s_trackLife : 0.0f, 0, laid + 0.5f);
}

/* a car's body box at (x, z) with its axes fwd / right (unit, x z) and half sizes; dir: the direction laid */
static void stamp(float x, float z, const float *fwd, const float *right, float hl, float hw, float dir)
{
    float r = hl > hw ? hl : hw;
    int x0 = (int)floorf((x - r) / TRAMPLE_TEXEL), x1 = (int)floorf((x + r) / TRAMPLE_TEXEL);
    int z0 = (int)floorf((z - r) / TRAMPLE_TEXEL), z1 = (int)floorf((z + r) / TRAMPLE_TEXEL), ix, iz;
    for (iz = z0; iz <= z1; iz++)
        for (ix = x0; ix <= x1; ix++) {
            float px = ((float)ix + 0.5f) * TRAMPLE_TEXEL - x, pz = ((float)iz + 0.5f) * TRAMPLE_TEXEL - z;
            float a = px * fwd[0] + pz * fwd[1], b = px * right[0] + pz * right[1];
            float *t;
            if (fabsf(a) > hl || fabsf(b) > hw)
                continue;
            t = s_tram[(iz & (TRAMPLE_N - 1)) * TRAMPLE_N + (ix & (TRAMPLE_N - 1))];
            t[0] = s_time;
            t[1] = dir;
        }
    dirtyBox(x0, z0, x1, z1);
}

static void trampleCars(void)
{
    int i, n = racersCarCount();
    if (!trampleMap())
        return;
    for (i = 0; i < n && i < MAX_CARS; i++) {
        const float *m = NULL, *vel = NULL;
        int mode, steps, s, hay = 0;
        struct COLLOBJ *obj = NULL;
        CARPHYS *ph;
        float fwd[2], right[2], l, hl = 0.3f, hw = 0.18f, pos[3], g, dir, sp;
        if (!racerCar(i, &m, &mode, &vel, &obj) || !m) {
            s_carHave[i] = 0;
            continue;
        }
        if (obj && (ph = racerPhys(obj)) != NULL && ph->shotHalf[0] > 0.05f && ph->shotHalf[1] > 0.05f)
            hl = ph->shotHalf[0], hw = ph->shotHalf[1];
        pos[0] = m[12], pos[1] = m[13], pos[2] = m[14];
        g = groundAt(pos[0], pos[2], &hay);
        if (hay && g_modern.depthTracks) {      /* (the straw lies in the wheels' tracks: nvegTrack) */
            s_carHave[i] = 0;
            continue;
        }
        if (g < -1e29f || pos[1] - g > 0.45f || pos[1] - g < -0.3f) {     /* (not on grass, or in the air) */
            s_carHave[i] = 0;
            continue;
        }
        fwd[0] = m[8], fwd[1] = m[10];
        l = sqrtf(fwd[0] * fwd[0] + fwd[1] * fwd[1]);
        if (l < 1e-4f)
            continue;
        fwd[0] /= l, fwd[1] /= l;
        right[0] = fwd[1], right[1] = -fwd[0];
        sp = vel ? sqrtf(vel[0] * vel[0] + vel[2] * vel[2]) : 0.0f;
        dir = sp > 0.5f ? atan2f(vel[2], vel[0]) : atan2f(fwd[1], fwd[0]);
        /* swept from the last frame's place in steps of 0.1 m (a fast car moves 0.25 m a frame) */
        steps = 1;
        if (s_carHave[i]) {
            float dx = pos[0] - s_carPrev[i][0], dz = pos[2] - s_carPrev[i][2], d = sqrtf(dx * dx + dz * dz);
            steps = d < 3.0f ? (int)(d / 0.1f) + 1 : 1;
        }
        for (s = 0; s < steps; s++) {
            float k = (float)(s + 1) / (float)steps;
            float x = steps > 1 ? s_carPrev[i][0] + (pos[0] - s_carPrev[i][0]) * k : pos[0];
            float z = steps > 1 ? s_carPrev[i][2] + (pos[2] - s_carPrev[i][2]) * k : pos[2];
            stamp(x, z, fwd, right, hl, hw, dir);
        }
        memcpy(s_carPrev[i], pos, sizeof(pos));
        s_carHave[i] = 1;
    }
}

/* ---- Direct3D 11 ---- */

typedef struct CBVEG {              /* nveghlsl.h CbVeg (b13) */
    float viewProj[16];
    float eye[4], wind[4], lod[4], sun[4], fogC[4], fogP[4], viewZ[4], shP[4];
    float shCasc[4][4], shCascB[4][4];
    float shVP[16];
    float trample[4], tint[4], lamps[4];
} CBVEG;

static ID3D11Device *s_dev;
static ID3D11VertexShader *s_vs;
static ID3D11PixelShader *s_ps;
static ID3D11InputLayout *s_il;
static ID3D11Buffer *s_cb, *s_ib, *s_inst;
static ID3D11RasterizerState *s_rs;
static ID3D11DepthStencilState *s_ds;
static ID3D11BlendState *s_bs;
static ID3D11SamplerState *s_smp;
static ID3D11Texture2D *s_tramTex;
static ID3D11ShaderResourceView *s_tramSrv;
static int s_d3dState;              /* 0 not made, 1 ready, -1 failed */

static void d3dRelease(void)
{
    RELEASE(s_vs, ID3D11VertexShader);
    RELEASE(s_ps, ID3D11PixelShader);
    RELEASE(s_il, ID3D11InputLayout);
    RELEASE(s_cb, ID3D11Buffer);
    RELEASE(s_ib, ID3D11Buffer);
    RELEASE(s_inst, ID3D11Buffer);
    RELEASE(s_rs, ID3D11RasterizerState);
    RELEASE(s_ds, ID3D11DepthStencilState);
    RELEASE(s_bs, ID3D11BlendState);
    RELEASE(s_smp, ID3D11SamplerState);
    RELEASE(s_tramSrv, ID3D11ShaderResourceView);
    RELEASE(s_tramTex, ID3D11Texture2D);
    s_instFor = NULL;
    s_d3dState = 0;
}

struct ID3D10Blob *nrAtmoCompile(const char *src, size_t len, const char *entry, const char *target);   /* nrd3d11.c */

ID3DBlob *nvegCompile(const char *src, size_t len, const char *entry, const char *target)
{
    return nrAtmoCompile(src, len, entry, target);      /* (through the shader cache, which logs an error) */
}

static int d3dMake(ID3D11Device *dev)
{
    ID3DBlob *vb, *pb;
    D3D11_INPUT_ELEMENT_DESC el[4];
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA sd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_BLEND_DESC bl;
    D3D11_SAMPLER_DESC sm;
    D3D11_TEXTURE2D_DESC td;
    unsigned short idx[BLADES * 18];
    int b, k, ok = 1;
    if (s_dev != dev)
        d3dRelease();
    s_dev = dev;
    if (s_d3dState)
        return s_d3dState > 0;
    s_d3dState = -1;
    vb = nvegCompile(s_vegGrassHlsl, sizeof(s_vegGrassHlsl) - 1, "vsGrass", "vs_5_0");
    pb = nvegCompile(s_vegGrassHlsl, sizeof(s_vegGrassHlsl) - 1, "psGrass", "ps_5_0");
    if (!vb || !pb) {
        if (vb)
            ID3D10Blob_Release(vb);
        if (pb)
            ID3D10Blob_Release(pb);
        return 0;
    }
    memset(el, 0, sizeof(el));
    el[0].SemanticName = "ROOT", el[0].Format = DXGI_FORMAT_R32G32B32_FLOAT, el[0].AlignedByteOffset = 0;
    el[1].SemanticName = "COLOR", el[1].Format = DXGI_FORMAT_R8G8B8A8_UNORM, el[1].AlignedByteOffset = 16;
    el[2].SemanticName = "SEED", el[2].Format = DXGI_FORMAT_R32_UINT, el[2].AlignedByteOffset = 20;
    el[3].SemanticName = "PACK", el[3].Format = DXGI_FORMAT_R32_UINT, el[3].AlignedByteOffset = 12;
    for (k = 0; k < 4; k++)
        el[k].InputSlotClass = D3D11_INPUT_PER_INSTANCE_DATA, el[k].InstanceDataStepRate = 1;
    ok &= SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vb), ID3D10Blob_GetBufferSize(vb),
                                                    NULL, &s_vs));
    ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(pb), ID3D10Blob_GetBufferSize(pb),
                                                   NULL, &s_ps));
    ok &= SUCCEEDED(ID3D11Device_CreateInputLayout(dev, el, 4, ID3D10Blob_GetBufferPointer(vb),
                                                   ID3D10Blob_GetBufferSize(vb), &s_il));
    ID3D10Blob_Release(vb);
    ID3D10Blob_Release(pb);
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = (sizeof(CBVEG) + 15) & ~15u;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok &= SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &s_cb));
    /* the blades of 7 vertices (two per level, the tip): 5 triangles each; then the far ones, one triangle each */
    for (b = 0; b < BLADES; b++) {
        idx[BLADES * 15 + b * 3 + 0] = (unsigned short)(b * BLADE_VERTS);
        idx[BLADES * 15 + b * 3 + 1] = (unsigned short)(b * BLADE_VERTS + 1);
        idx[BLADES * 15 + b * 3 + 2] = (unsigned short)(b * BLADE_VERTS + 6);
        for (k = 0; k < 5; k++) {
            int v = b * BLADE_VERTS + k;
            idx[b * 15 + k * 3 + 0] = (unsigned short)v;
            idx[b * 15 + k * 3 + 1] = (unsigned short)(v + 1);
            idx[b * 15 + k * 3 + 2] = (unsigned short)(v + 2);
        }
    }
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(idx);
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = idx;
    ok &= SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, &sd, &s_ib));
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    ok &= SUCCEEDED(ID3D11Device_CreateRasterizerState(dev, &rd, &s_rs));
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    ok &= SUCCEEDED(ID3D11Device_CreateDepthStencilState(dev, &dd, &s_ds));
    memset(&bl, 0, sizeof(bl));
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN |
                                               D3D11_COLOR_WRITE_ENABLE_BLUE;   /* (SSAO keeps its weights in alpha) */
    ok &= SUCCEEDED(ID3D11Device_CreateBlendState(dev, &bl, &s_bs));
    memset(&sm, 0, sizeof(sm));
    sm.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    sm.BorderColor[0] = sm.BorderColor[1] = sm.BorderColor[2] = sm.BorderColor[3] = 1.0f;
    sm.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    ok &= SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sm, &s_smp));
    trampleMap();
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = TRAMPLE_N;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32G32_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = s_tram;
    sd.SysMemPitch = TRAMPLE_N * sizeof(float[2]);
    ok &= s_tram && SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &td, &sd, &s_tramTex));
    ok &= s_tramTex &&
          SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)s_tramTex, NULL, &s_tramSrv));
    if (!ok) {
        logMsg("Grass: the Direct3D 11 objects could not be made: no grass");
        d3dRelease();
        s_d3dState = -1;
        return 0;
    }
    s_d3dState = 1;
    return 1;
}

void nvegWarm(struct ID3D11Device *dev)
{
    d3dMake((ID3D11Device *)dev);
}

static int instMake(void)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA sd;
    if (s_instFor == s_clump && s_inst)
        return 1;
    RELEASE(s_inst, ID3D11Buffer);
    s_instFor = NULL;
    if (!s_nClump)
        return 0;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = (UINT)(s_nClump * sizeof(CLUMP));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = s_clump;
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, &sd, &s_inst)))
        return 0;
    s_instFor = s_clump;
    return 1;
}

/* the changed parts of the trample map to the GPU (split where they wrap) */
static void trampleUpload(ID3D11DeviceContext *ctx)
{
    int z, x, i;
    if (!s_tramTex || !s_tram)
        return;
    if (s_tramAll)
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)s_tramTex, 0, NULL, s_tram,
                                              TRAMPLE_N * sizeof(float[2]), 0);
    for (i = 0; i < s_nBox && !s_tramAll; i++) {
        const TBOX *b = &s_box[i];
        for (z = b->z0; z <= b->z1;) {
            int zw = z & (TRAMPLE_N - 1), zn = TRAMPLE_N - zw;
            zn = zn < b->z1 - z + 1 ? zn : b->z1 - z + 1;
            for (x = b->x0; x <= b->x1;) {
                int xw = x & (TRAMPLE_N - 1), xn = TRAMPLE_N - xw;
                D3D11_BOX box;
                xn = xn < b->x1 - x + 1 ? xn : b->x1 - x + 1;
                box.left = (UINT)xw, box.right = (UINT)(xw + xn), box.top = (UINT)zw, box.bottom = (UINT)(zw + zn);
                box.front = 0, box.back = 1;
                ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)s_tramTex, 0, &box,
                                                      s_tram[zw * TRAMPLE_N + xw], TRAMPLE_N * sizeof(float[2]), 0);
                x += xn;
            }
            z += zn;
        }
    }
    s_nBox = 0;
    s_tramAll = 0;
}

/* ---- the GPU time (RCCARSRE_GPUTIME=1) ---- */

#define GT_RING 8
typedef struct GTIMER {
    const char *name;
    int on, i, used[GT_RING], views;
    ID3D11Query *dis[GT_RING], *ts[GT_RING][2];
    double sum;
    int n;
    long long items;
} GTIMER;

void nvegTimerBegin(void *timer, ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
    GTIMER *g = (GTIMER *)timer;
    D3D11_QUERY_DESC qd;
    int i = g->i;
    if (g->on == 0) {
        char e[8];
        g->on = envVar("RCCARSRE_GPUTIME", e, sizeof(e)) && atoi(e) > 0 ? 1 : -1;
    }
    if (g->on < 0)
        return;
    if (!g->dis[i]) {
        qd.MiscFlags = 0;
        qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        if (FAILED(ID3D11Device_CreateQuery(dev, &qd, &g->dis[i])))
            return;
        qd.Query = D3D11_QUERY_TIMESTAMP;
        ID3D11Device_CreateQuery(dev, &qd, &g->ts[i][0]);
        ID3D11Device_CreateQuery(dev, &qd, &g->ts[i][1]);
    }
    if (g->used[i]) {               /* (the result of GT_RING views ago) */
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
        UINT64 t0, t1;
        if (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)g->dis[i], &dj, sizeof(dj), 0) == S_OK &&
            ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)g->ts[i][0], &t0, sizeof(t0), 0) == S_OK &&
            ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)g->ts[i][1], &t1, sizeof(t1), 0) == S_OK &&
            !dj.Disjoint && dj.Frequency) {
            g->sum += (double)(t1 - t0) * 1000.0 / (double)dj.Frequency;
            g->n++;
        }
        g->used[i] = 0;
    }
    ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)g->dis[i]);
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)g->ts[i][0]);
}

void nvegTimerEnd(void *timer, ID3D11DeviceContext *ctx, int items)
{
    GTIMER *g = (GTIMER *)timer;
    int i = g->i;
    if (g->on < 0 || !g->dis[i])
        return;
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)g->ts[i][1]);
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)g->dis[i]);
    g->used[i] = 1;
    g->i = (i + 1) % GT_RING;
    g->items += items;
    if (++g->views >= 120) {
        logMsg("%s: GPU %.3f ms a view (%i views timed), %.0f a view", g->name, g->n ? g->sum / g->n : 0.0, g->n,
               (double)g->items / g->views);
        g->sum = 0.0, g->n = 0, g->views = 0, g->items = 0;
    }
}

static GTIMER s_gtGrass = {"Grass (clumps)"};

/* ---- the foliage (Foliage=1): the level's crowns, the per object constants of nrd3d11.c's foliage shaders ---- */

typedef struct FCROWN {             /* two texels of the shaders' folCrowns */
    float c[3], pad;
    float e[3], flat;               /* the half sizes; 1: a painted row of trees, no volume */
} FCROWN;

typedef struct FOLOBJ {
    const R3DOBJ *o;
    float at[3];                    /* the world translation it was measured at */
    int fol;                        /* a face of it has a foliage material */
    int first, count;               /* its crowns in s_crown (count 0: own) */
    FCROWN own;                     /* the object's box as one crown (an instance, an object not in the level) */
    float sph[4];                   /* its bounding sphere */
    int cast;                       /* it casts the realtime shadow (a crown of it is not flat) */
} FOLOBJ;

static FOLOBJ *s_fol;               /* the level's foliage objects by address (open addressing, s_folCap a power of 2) */
static int s_folCap, s_folCount;
static FOLOBJ s_folOther[64];       /* the others, measured as they come */
static const FOLOBJ *s_folCur;      /* the object being drawn (NULL: not foliage) */
static FCROWN *s_crown;
static int s_nCrown;
static const R3DOBJ *s_folEnv;      /* the environment s_fol was made for */
static ID3D11Buffer *s_folCb, *s_crownBuf;
static ID3D11ShaderResourceView *s_crownSrv;
static const FCROWN *s_crownFor;    /* the crowns s_crownBuf holds */
static ID3D11Device *s_folDev;
static float s_folUp[28];           /* the constants uploaded last */
static int s_folUpValid;
static float (*s_crownBox)[7];      /* beside s_crown: the crown's true box (low, high) and its leaves' area (m2) */

static int folFace(const R3DFACE *f)
{
    int l;
    for (l = 0; f->tex && l < f->nLayers; l++)
        if (f->tex[l] && !(f->tex[l]->state & 0x10)) {
            MATDEF md;
            return matSeen(f->tex[l], &md) && (md.flags & MATF_FOLIAGE);
        }
    return 0;
}

/* a crown from a box; the thin sides of a single card count as part of its width */
static void crownOf(FCROWN *c, const float *lo, const float *hi)
{
    float w;
    int k;
    for (k = 0; k < 3; k++) {
        c->c[k] = 0.5f * (lo[k] + hi[k]);
        c->e[k] = 0.5f * (hi[k] - lo[k]);
    }
    w = c->e[0] > c->e[2] ? c->e[0] : c->e[2];
    c->flat = 2.0f * w > 6.0f && (c->e[0] < 0.12f * w || c->e[2] < 0.12f * w) ? 1.0f : 0.0f;
    c->pad = 0.0f;
    for (k = 0; k < 3; k++)
        c->e[k] = c->e[k] < 0.4f * w ? 0.4f * w : c->e[k];
    for (k = 0; k < 3; k++)
        c->e[k] = c->e[k] < 0.05f ? 0.05f : c->e[k];
}

static void folMeasure(FOLOBJ *e, const R3DOBJ *o)
{
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, w[3];
    int v, k, fi;
    e->fol = e->first = e->count = e->cast = 0;
    for (fi = 0; fi < o->nFaces && !e->fol; fi++)
        if (!fi || o->faces[fi].tex != o->faces[fi - 1].tex)
            e->fol = folFace(&o->faces[fi]);
    if (!e->fol || !o->verts)
        return;
    for (v = 0; v < o->nVerts; v++) {
        xform(o->world, o->verts[v], w);
        for (k = 0; k < 3; k++)
            lo[k] = w[k] < lo[k] ? w[k] : lo[k], hi[k] = w[k] > hi[k] ? w[k] : hi[k];
    }
    crownOf(&e->own, lo, hi);
    for (k = 0, e->sph[3] = 0.0f; k < 3; k++) {
        e->sph[k] = 0.5f * (lo[k] + hi[k]);
        e->sph[3] += 0.25f * (hi[k] - lo[k]) * (hi[k] - lo[k]);
    }
    e->sph[3] = sqrtf(e->sph[3]);
}

static FOLOBJ *folSlot(const R3DOBJ *o)
{
    unsigned h;
    if (!s_folCap)
        return NULL;
    h = hash32((unsigned)((size_t)o >> 4)) & (unsigned)(s_folCap - 1);
    while (s_fol[h].o && s_fol[h].o != o)
        h = (h + 1) & (unsigned)(s_folCap - 1);
    return &s_fol[h];
}

/* the level's leaf cards (the faces with a foliage material) put together into crowns, whatever object they are in:
 * a plant is often several objects, a wood one object of many trees */
typedef struct FCARD {
    const R3DOBJ *o;
    float lo[3], hi[3];
    float area, n[3];               /* n: the unit normal (either way) */
    int set, crown;                 /* the union's parent; its crown */
} FCARD;
static FCARD *s_card;
static int s_nCard, s_capCard;

static int cardCmp(const void *a, const void *b)
{
    float d = ((const FCARD *)a)->lo[0] - ((const FCARD *)b)->lo[0];
    return d < 0.0f ? -1 : d > 0.0f;
}

static int cardRoot(int i)
{
    while (s_card[i].set != i)
        i = s_card[i].set = s_card[s_card[i].set].set;
    return i;
}

static void cardsOf(const R3DOBJ *o, int depth)
{
    const R3DOBJ *first, *c;
    int fi, k, j, n = 0;
    if (!o || depth > 64)
        return;
    for (fi = 0; o->faces && o->verts && fi < o->nFaces; fi++) {
        const R3DFACE *f = &o->faces[fi];
        FCARD *d;
        float w[3][3];
        if (f->n < 3 || !f->idx || !folFace(f))
            continue;
        if (s_nCard == s_capCard) {
            int cap = s_capCard ? s_capCard * 2 : 4096;
            FCARD *q = (FCARD *)realloc(s_card, (size_t)cap * sizeof(FCARD));
            if (!q)
                return;
            s_card = q, s_capCard = cap;
        }
        d = &s_card[s_nCard++];
        n++;
        d->o = o;
        d->area = 0.0f;
        for (k = 0; k < 3; k++)
            d->lo[k] = 1e30f, d->hi[k] = -1e30f;
        for (j = 0; j < f->n; j++) {
            int t = j < 2 ? j : 2;
            xform(o->world, o->verts[f->idx[j]], w[t]);
            for (k = 0; k < 3; k++) {
                d->lo[k] = w[t][k] < d->lo[k] ? w[t][k] : d->lo[k];
                d->hi[k] = w[t][k] > d->hi[k] ? w[t][k] : d->hi[k];
            }
            if (j >= 2) {
                d->area += triArea(w[0], w[1], w[2], d->n);
                memcpy(w[1], w[2], sizeof(w[1]));
            }
        }
    }
    if (n)
        s_folCount++;
    if (!(first = o->child))
        return;
    c = first;
    do {
        cardsOf(c, depth + 1);
        c = c->next;
    } while (c && c != first);
}

typedef struct FSET {               /* a set of touching cards: its box, its pieces along x and z */
    float lo[3], hi[3];
    int nx, nz, flat, first;
    int cards, crossed;             /* its cards; some cut through each other's middle */
    float area;
} FSET;

#include "nvegfill.h"

static void folScan(const R3DOBJ *env, const char *level)
{
    int64_t t0 = platCounter();
    FSET *set;
    float (*box)[6];
    unsigned char *setFlat;
    float *leaf;                    /* a piece's leaves (m2) */
    int i, j, k, nSet = 0, nPiece = 0, nFlat = 0;
    fillFreeAll();
    free(s_fol), free(s_crown), free(s_crownBox);
    s_fol = NULL, s_crown = NULL, s_crownBox = NULL;
    s_folCap = s_folCount = s_nCrown = s_nCard = 0;
    s_folCur = NULL;
    s_crownFor = NULL;
    memset(s_folOther, 0, sizeof(s_folOther));
    s_folEnv = env;
    if (!env || !folOn())
        return;
    matSeenClear();
    cardsOf(env, 0);
    if (!s_nCard)
        return;
    qsort(s_card, (size_t)s_nCard, sizeof(FCARD), cardCmp);
    for (i = 0; i < s_nCard; i++)
        s_card[i].set = i;
    /* two cards belong together when their boxes touch (the wall of trees' big ones, over 25 m2 a
     * face, only through a shared side: they would pull the whole wood together) */
    for (i = 0; i < s_nCard; i++) {
        const FCARD *a = &s_card[i];
        for (j = i + 1; j < s_nCard && s_card[j].lo[0] <= a->hi[0] + 0.02f; j++) {
            const FCARD *b = &s_card[j];
            if ((a->area > 25.0f) != (b->area > 25.0f))
                continue;
            for (k = 0; k < 3; k++) {
                if (a->lo[k] > b->hi[k] + 0.02f || b->lo[k] > a->hi[k] + 0.02f)
                    break;
            }
            if (k == 3)
                s_card[cardRoot(j)].set = cardRoot(i);
        }
    }
    set = (FSET *)malloc((size_t)s_nCard * sizeof(FSET));
    if (!set)
        return;
    for (i = 0; i < s_nCard; i++) {
        s_card[i].crown = -1;
        if (cardRoot(i) == i) {
            for (k = 0; k < 3; k++)
                set[nSet].lo[k] = 1e30f, set[nSet].hi[k] = -1e30f;
            set[nSet].flat = set[nSet].cards = set[nSet].crossed = 0;
            set[nSet].area = 0.0f;
            s_card[i].crown = nSet++;       /* (the root's set) */
        }
    }
    for (i = 0; i < s_nCard; i++) {
        FSET *t = &set[s_card[cardRoot(i)].crown];
        for (k = 0; k < 3; k++) {
            t->lo[k] = s_card[i].lo[k] < t->lo[k] ? s_card[i].lo[k] : t->lo[k];
            t->hi[k] = s_card[i].hi[k] > t->hi[k] ? s_card[i].hi[k] : t->hi[k];
        }
        t->area += s_card[i].area;
        t->cards++;
        for (j = i + 1; j < s_nCard && s_card[i].area > 4.0f && !t->crossed && s_card[j].lo[0] <= s_card[i].hi[0]; j++) {
            const FCARD *a = &s_card[i], *b = &s_card[j];
            float dx = 0.5f * (a->lo[0] + a->hi[0] - b->lo[0] - b->hi[0]), w;
            float dz = 0.5f * (a->lo[2] + a->hi[2] - b->lo[2] - b->hi[2]);
            w = a->hi[0] - a->lo[0] > a->hi[2] - a->lo[2] ? a->hi[0] - a->lo[0] : a->hi[2] - a->lo[2];
            t->crossed = b->area > 4.0f && fabsf(a->n[0] * b->n[0] + a->n[1] * b->n[1] + a->n[2] * b->n[2]) < 0.9f &&
                         dx * dx + dz * dz < 0.09f * w * w && cardRoot(i) == cardRoot(j);
        }
    }
    /* a row of trees painted on big cards end to end (none crosses another): no volume to light */
    for (i = 0; i < nSet; i++) {
        FSET *t = &set[i];
        float x = t->hi[0] - t->lo[0], z = t->hi[2] - t->lo[2], y = t->hi[1] - t->lo[1];
        t->flat = t->area > 6.0f * (float)t->cards && !t->crossed && (x > z ? x : z) > 1.3f * y;
    }
    /* the sets that overlap and make one crown together (no wider than high, about): a palm's fronds */
    for (i = 0; i < s_nCard; i++)
        s_card[i].crown = s_card[i].set == i ? s_card[i].crown : s_card[cardRoot(i)].crown;
    {
        int *to = (int *)malloc((size_t)nSet * sizeof(int)), again = 1, round;
        for (i = 0; to && i < nSet; i++)
            to[i] = i;
        for (round = 0; to && again && round < 8 && nSet < 4000; round++)
            for (i = 0, again = 0; i < nSet; i++)
                for (j = i + 1; j < nSet && to[i] == i; j++) {
                    FSET *a = &set[i], *b = &set[j];
                    float in = 1.0f, va = 1.0f, vb = 1.0f, u[3];
                    if (to[j] != j || a->flat || b->flat)
                        continue;
                    for (k = 0; k < 3; k++) {
                        float lo = a->lo[k] > b->lo[k] ? a->lo[k] : b->lo[k];
                        float hi = a->hi[k] < b->hi[k] ? a->hi[k] : b->hi[k];
                        in *= hi > lo ? hi - lo : 0.0f;
                        va *= a->hi[k] - a->lo[k], vb *= b->hi[k] - b->lo[k];
                        u[k] = (a->hi[k] > b->hi[k] ? a->hi[k] : b->hi[k]) - (a->lo[k] < b->lo[k] ? a->lo[k] : b->lo[k]);
                    }
                    if (in <= 0.1f * (va < vb ? va : vb) || (u[0] > u[2] ? u[0] : u[2]) > 1.6f * u[1] + 1.0f)
                        continue;
                    for (k = 0; k < 3; k++) {
                        a->lo[k] = b->lo[k] < a->lo[k] ? b->lo[k] : a->lo[k];
                        a->hi[k] = b->hi[k] > a->hi[k] ? b->hi[k] : a->hi[k];
                    }
                    to[j] = i;
                    again = 1;
                }
        for (i = 0; to && i < s_nCard; i++) {
            k = s_card[i].crown;
            while (to[k] != k)
                k = to[k];
            s_card[i].crown = k;
        }
        free(to);
    }
    /* a set much wider than high is several trees grown together: pieces about as wide as it is high */
    for (i = 0; i < nSet; i++) {
        FSET *t = &set[i];
        float g = t->hi[1] - t->lo[1], x = t->hi[0] - t->lo[0], z = t->hi[2] - t->lo[2];
        g = g < 1.2f ? 1.2f : g;
        t->nx = !t->flat && x > 1.6f * g ? (int)ceilf(x / (1.3f * g)) : 1;
        t->nz = !t->flat && z > 1.6f * g ? (int)ceilf(z / (1.3f * g)) : 1;
        t->nx = t->nx > 64 ? 64 : t->nx, t->nz = t->nz > 64 ? 64 : t->nz;
        t->first = nPiece;
        nPiece += t->nx * t->nz;
    }
    box = (float (*)[6])malloc((size_t)nPiece * sizeof(*box));
    setFlat = (unsigned char *)calloc((size_t)nPiece, 1);
    leaf = (float *)calloc((size_t)nPiece, sizeof(float));
    for (i = 0; setFlat && i < nSet; i++)
        for (k = 0; k < set[i].nx * set[i].nz; k++)
            setFlat[set[i].first + k] = (unsigned char)set[i].flat;
    for (s_folCap = 64; s_folCap < s_folCount * 3; s_folCap *= 2)
        ;
    s_fol = (FOLOBJ *)calloc((size_t)s_folCap, sizeof(FOLOBJ));
    if (!box || !s_fol || !setFlat || !leaf) {
        free(box), free(set), free(setFlat), free(leaf);
        s_folCap = 0;
        return;
    }
    for (i = 0; i < nPiece; i++)
        for (k = 0; k < 3; k++)
            box[i][k] = 1e30f, box[i][3 + k] = -1e30f;
    for (i = 0; i < s_nCard; i++) {
        FCARD *d = &s_card[i];
        const FSET *t = &set[d->crown];
        int ix = (int)((0.5f * (d->lo[0] + d->hi[0]) - t->lo[0]) / (t->hi[0] - t->lo[0] + 1e-4f) * (float)t->nx);
        int iz = (int)((0.5f * (d->lo[2] + d->hi[2]) - t->lo[2]) / (t->hi[2] - t->lo[2] + 1e-4f) * (float)t->nz);
        d->crown = t->first + iz * t->nx + ix;
        leaf[d->crown] += d->area;
    }
    for (i = 0; i < s_nCard; i++)
        for (k = 0; k < 3; k++) {
            float *b = box[s_card[i].crown];
            b[k] = s_card[i].lo[k] < b[k] ? s_card[i].lo[k] : b[k];
            b[3 + k] = s_card[i].hi[k] > b[3 + k] ? s_card[i].hi[k] : b[3 + k];
        }
    /* each object's crowns next to each other: counted, then filled */
    for (i = 0; i < s_nCard; i++) {
        FOLOBJ *e = folSlot(s_card[i].o);
        if (!e->o) {
            e->o = s_card[i].o;
            e->at[0] = e->o->world[12], e->at[1] = e->o->world[13], e->at[2] = e->o->world[14];
            folMeasure(e, e->o);
        }
        e->count++;                 /* (its cards for now: room enough) */
    }
    for (i = 0, j = 0; i < s_folCap; i++)
        if (s_fol[i].o) {
            s_fol[i].first = j;
            j += s_fol[i].count;
            s_fol[i].count = 0;
        }
    s_crown = (FCROWN *)calloc((size_t)j + 1, sizeof(FCROWN));
    s_crownBox = (float (*)[7])calloc((size_t)j + 1, sizeof(*s_crownBox));
    if (s_crown && s_crownBox) {
        int *of = (int *)malloc(((size_t)j + 1) * sizeof(int));     /* a slot's piece */
        s_nCrown = j;
        for (i = 0; of && i < s_nCard; i++) {
            FOLOBJ *e = folSlot(s_card[i].o);
            for (k = 0; k < e->count && of[e->first + k] != s_card[i].crown; k++)
                ;
            if (k == e->count) {
                const float *b = box[s_card[i].crown];
                FCROWN *c = &s_crown[e->first + k];
                of[e->first + k] = s_card[i].crown;
                crownOf(c, b, b + 3);
                memcpy(s_crownBox[e->first + k], b, 6 * sizeof(float));
                s_crownBox[e->first + k][6] = leaf[s_card[i].crown];
                if (setFlat[s_card[i].crown])
                    c->flat = 1.0f;
                nFlat += c->flat > 0.0f;
                e->cast |= c->flat <= 0.0f;
                e->count++;
            }
        }
        free(of);
    }
    logMsg("Foliage: %s: %i leaf cards in %i objects: %i sets, %i crowns (%i flat), %.0f ms", level, s_nCard,
           s_folCount, nSet, nPiece, nFlat, (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq());
    if (s_survey)
        for (i = 0; i < s_nCrown; i++)
            if (s_crown[i].e[0] > 0.0f)
                logMsg("VEGSCAN crown %i: at %.1f %.1f %.1f, half %.2f x %.2f x %.2f%s", i, s_crown[i].c[0],
                       s_crown[i].c[1], s_crown[i].c[2], s_crown[i].e[0], s_crown[i].e[1], s_crown[i].e[2],
                       s_crown[i].flat > 0.0f ? " flat" : "");
    free(box), free(set), free(setFlat), free(leaf), free(s_card);
    s_card = NULL;
    s_nCard = s_capCard = 0;
}

void nvegFoliageObject(const R3DOBJ *o)
{
    FOLOBJ *e;
    const FOLOBJ *was = s_folCur;
    s_folCur = NULL;
    if (!folOn() || !o || !o->faces || o->nFaces <= 0) {
        if (was)
            nrModernDirty();
        return;
    }
    e = o->inst ? NULL : folSlot(o);
    if (!e || e->o != o || e->at[0] != o->world[12] || e->at[1] != o->world[13] || e->at[2] != o->world[14]) {
        e = &s_folOther[hash32((unsigned)((size_t)o >> 4)) & 63u];
        if (e->o != o || e->at[0] != o->world[12] || e->at[1] != o->world[13] || e->at[2] != o->world[14]) {
            e->o = o;
            e->at[0] = o->world[12], e->at[1] = o->world[13], e->at[2] = o->world[14];
            folMeasure(e, o);
            if (was == e)
                was = NULL;         /* (another object in the same place) */
        }
    }
    s_folCur = e->fol ? e : NULL;
    if (s_folCur != was)
        nrModernDirty();            /* (the next draw binds its pass again: fxOf asks nvegFoliageFx) */
}

int nvegFoliageTex(const D8TEXTURE *t)
{
    return t && t->mat[9] != 0.0f && ((unsigned)t->mat[7] & MATF_FOLIAGE);
}

int nvegFoliageFx(const D8TEXTURE *t)
{
    return s_folCur && nvegFoliageTex(t) && !g_d8.shPass;
}

static void crownUpload(ID3D11DeviceContext *ctx)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA sd;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd;
    (void)ctx;
    if (s_crownFor == s_crown)
        return;
    RELEASE(s_crownSrv, ID3D11ShaderResourceView);
    RELEASE(s_crownBuf, ID3D11Buffer);
    s_crownFor = s_crown;
    if (!s_crown || !s_nCrown)
        return;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = (UINT)(s_nCrown * sizeof(FCROWN));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = s_crown;
    if (FAILED(ID3D11Device_CreateBuffer(s_folDev, &bd, &sd, &s_crownBuf)))
        return;
    memset(&vd, 0, sizeof(vd));
    vd.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    vd.Buffer.NumElements = (UINT)(s_nCrown * 2);
    ID3D11Device_CreateShaderResourceView(s_folDev, (ID3D11Resource *)s_crownBuf, &vd, &s_crownSrv);
}

void nvegFoliageBind(struct ID3D11Device *dev, struct ID3D11DeviceContext *ctx, int samples, const D8TEXTURE *t)
{
    float c[28];
    const FOLOBJ *e = s_folCur;
    float w = nvegWind(), mw = t && t->mat[8] > 0.0f ? t->mat[8] : 1.0f;
    if (!e)
        return;
    if (s_folDev != (ID3D11Device *)dev) {
        RELEASE(s_folCb, ID3D11Buffer);
        s_folDev = (ID3D11Device *)dev;
        s_folUpValid = 0;
        s_crownFor = NULL;
    }
    if (!s_folCb) {
        D3D11_BUFFER_DESC bd;
        memset(&bd, 0, sizeof(bd));
        bd.ByteWidth = sizeof(c);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(ID3D11Device_CreateBuffer((ID3D11Device *)dev, &bd, NULL, &s_folCb)))
            return;
        s_folUpValid = 0;
    }
    crownUpload((ID3D11DeviceContext *)ctx);
    memcpy(c, &e->own, sizeof(e->own));
    c[8] = (float)(e->first * 2), c[9] = s_crownSrv ? (float)(e->count < 256 ? e->count : 256) : 0.0f;
    /* the sway at the top: 1 % of the crown's height in a calm, x the weather's wind and the material's */
    c[10] = 0.01f * w * mw;
    c[11] = s_time;
    memcpy(c + 12, g_d8.tdSun, sizeof(g_d8.tdSun));
    c[15] = weatherNight() ? 0.0f : weatherOvercast() ? 0.35f : 1.0f;
    c[16] = 0.8944f, c[17] = 0.4472f;
    c[18] = 0.35f * sinf(s_time * 0.31f) * sinf(s_time * 0.73f + 1.0f) * (w > 1.5f ? 1.6f : 1.0f);
    c[19] = 0.0f;
    c[20] = (float)(samples > 1 ? samples : 1), c[21] = 0.8f, c[22] = 0.24f, c[23] = 0.0f;
    memcpy(c + 24, s_fillEye, sizeof(s_fillEye));
    c[27] = !s_fillCur ? 0.0f : g_d8.shPass ? 2.0f : 1.0f;
    if (!s_folUpValid || memcmp(c, s_folUp, sizeof(c))) {
        ID3D11DeviceContext_UpdateSubresource((ID3D11DeviceContext *)ctx, (ID3D11Resource *)s_folCb, 0, NULL, c, 0, 0);
        memcpy(s_folUp, c, sizeof(c));
        s_folUpValid = 1;
    }
    ID3D11DeviceContext_VSSetConstantBuffers((ID3D11DeviceContext *)ctx, 13, 1, &s_folCb);
    ID3D11DeviceContext_PSSetConstantBuffers((ID3D11DeviceContext *)ctx, 13, 1, &s_folCb);
    {
        ID3D11ShaderResourceView *srv[2];
        srv[0] = s_crownSrv, srv[1] = s_fillCur ? s_fillCur->recSrv : NULL;
        ID3D11DeviceContext_VSSetShaderResources((ID3D11DeviceContext *)ctx, 30, 2, srv);
    }
}

void nvegCast(const float *x, const float *y, float qx, float qy, float h)
{
    int i;
    if (!folOn() || !s_folCap || s_folEnv != (g_scene ? g_scene->env : NULL))
        return;
    for (i = 0; i < s_folCap; i++) {
        const FOLOBJ *e = &s_fol[i];
        const float *p = e->sph;
        if (!e->o || !e->cast || fabsf(p[0] * x[0] + p[1] * x[1] + p[2] * x[2] - qx) > h + p[3] ||
            fabsf(p[0] * y[0] + p[1] * y[1] + p[2] * y[2] - qy) > h + p[3])
            continue;
        nvegFoliageObject(e->o);
        if (s_folCur)
            drvCastFoliage((R3DOBJ *)e->o);
    }
    s_folCur = NULL;
}

/* ---- the view ---- */

static float s_r0 = 9.0f, s_r1 = 42.0f;
#define FAR_BLADES 14.0f            /* from here on a blade is one triangle (m) */

static void settings(void)
{
    static int done;
    char e[64];
    if (done)
        return;
    done = 1;
    if (envVar("RCCARSRE_GRASSDENS", e, sizeof(e)) && atof(e) > 0.0)
        s_densScale = (float)atof(e);
    if (envVar("RCCARSRE_GRASSDIST", e, sizeof(e))) {
        float a = 0.0f, b = 0.0f;
        if (sscanf(e, "%f,%f", &a, &b) == 2 && a >= 0.0f && b > a)
            s_r0 = a, s_r1 = b;
    }
    s_survey = envVar("RCCARSRE_VEGSCAN", e, sizeof(e)) && atoi(e) > 0;
}

void nvegLevelGone(const R3DOBJ *env)
{
    if (!env)
        return;
    if (s_env == env) {
        grassFree();
        s_env = NULL;
        s_scanTries = 0;
    }
    if (s_folEnv == env) {
        fillFreeAll();
        free(s_fol), free(s_crown), free(s_crownBox);
        s_fol = NULL, s_crown = NULL, s_crownBox = NULL;
        s_folCap = s_folCount = s_nCrown = 0;
        s_folEnv = NULL;
        s_crownFor = NULL;
    }
    memset(s_folOther, 0, sizeof(s_folOther));      /* (their objects' addresses may be used again) */
    s_folCur = NULL;
}

/* the level changed: its grass made again (a few frames later when the textures are not uploaded yet) */
static void levelCheck(void)
{
    const R3DOBJ *env = g_scene ? g_scene->env : NULL;
    if (env == s_env && s_scanTries <= 0)
        return;
    if (env != s_env) {
        grassFree();
        s_env = env;
        s_scanTries = env ? 90 : 0;
        memset(s_carHave, 0, sizeof(s_carHave));
        if (s_tram)
            memset(s_tram, 0, (size_t)TRAMPLE_N * TRAMPLE_N * sizeof(float[2]));
        s_tramAll = 1;
        if (!env)
            return;
    }
    free(s_tri);
    s_tri = NULL;
    s_nTri = s_capTri = 0;
    s_nSurv = 0;
    matSeenClear();
    scanTree(env, 0);
    if (grassMake() || --s_scanTries <= 0) {
        if (!s_nClump && s_nTri)
            logMsg("Grass: %s: the grass textures' pixels were not seen (uploaded before Grass was on?)",
                   g_scene->name);
        s_scanTries = 0;
        scanLog(g_scene->name);
        free(s_tri);
        s_tri = NULL;
        s_nTri = s_capTri = 0;
    }
}

void nvegView(R3D_CAMERA *cam, int index)
{
    NRVEGENV env;
    ID3D11DeviceContext *ctx;
    CBVEG cb;
    float view[16], proj[16], planes[6][4], eye[3];
    int cx0, cx1, cz0, cz1, cx, cz, j, drawn = 0;
    UINT stride = sizeof(CLUMP), offset = 0;
    settings();
    if (!grassOn() && !s_survey && !folOn())
        return;
    if (g_d8.offTarget || g_d8.shPass)
        return;
    clockStep();
    if (folOn() && g_scene && s_folEnv != g_scene->env)
        folScan(g_scene->env, g_scene->name);
    if (!grassOn() && !s_survey)
        return;
    levelCheck();
    if (!grassOn() || !s_nClump || !s_cell)
        return;
    if (index == 0)
        trampleCars();
    if (g_d8.snowCover >= 1.0f)
        return;
    if (!nrVegEnv(&env) || !d3dMake(env.dev) || !instMake())
        return;
    ctx = env.ctx;
    nrGetCamera(view, proj);
    memset(&cb, 0, sizeof(cb));
    {   /* view x projection (row vectors) */
        int r, c, k;
        for (r = 0; r < 4; r++)
            for (c = 0; c < 4; c++) {
                float s = 0.0f;
                for (k = 0; k < 4; k++)
                    s += view[r * 4 + k] * proj[k * 4 + c];
                cb.viewProj[r * 4 + c] = s;
            }
    }
    for (j = 0; j < 3; j++)         /* the eye: -T R^T */
        eye[j] = -(view[12] * view[j * 4] + view[13] * view[j * 4 + 1] + view[14] * view[j * 4 + 2]);
    /* the frustum's planes from the columns of view x projection (clip = p M): ax + by + cz + d >= 0 inside */
    for (j = 0; j < 4; j++) {
        float c0 = cb.viewProj[j * 4 + 0], c1 = cb.viewProj[j * 4 + 1], c2 = cb.viewProj[j * 4 + 2],
              c3 = cb.viewProj[j * 4 + 3];
        planes[0][j] = c3 + c0, planes[1][j] = c3 - c0, planes[2][j] = c3 + c1, planes[3][j] = c3 - c1;
        planes[4][j] = c2, planes[5][j] = c3 - c2;
    }
    cb.eye[0] = eye[0], cb.eye[1] = eye[1], cb.eye[2] = eye[2], cb.eye[3] = s_time;
    {
        float w = nvegWind();
        cb.wind[0] = 0.8944f, cb.wind[1] = 0.4472f;
        cb.wind[2] = 0.25f * w;
        cb.wind[3] = 0.35f * sinf(s_time * 0.31f) * sinf(s_time * 0.73f + 1.0f) * (w > 1.5f ? 1.6f : 1.0f);
    }
    cb.lod[0] = s_r0, cb.lod[1] = s_r1;
    cb.lod[3] = sqrtf(GRASS_BOOST / (s_densUsed > 0.0f ? s_densUsed : GRASS_BOOST));    /* (a thinned level: wider) */
    cb.lod[3] = cb.lod[3] < 1.0f ? 1.0f : cb.lod[3] > 1.8f ? 1.8f : cb.lod[3];
    cb.lod[2] = cam->vpH > 1.0f && proj[5] != 0.0f ? 2.0f / (fabsf(proj[5]) * cam->vpH) : 0.001f;
    memcpy(cb.sun, g_d8.tdSun, sizeof(g_d8.tdSun));
    cb.sun[3] = weatherNight() ? 0.0f : weatherOvercast() ? 0.3f : 1.0f;
    if (drvGetFog() && g_nrPass.fogMode) {
        float fogD;                 /* (the track's own fog colour: the pass state's is black after an added object) */
        unsigned fog = drvTrackFog(&fogD);
        cb.fogC[0] = (float)(fog >> 16 & 0xff) / 255.0f;
        cb.fogC[1] = (float)(fog >> 8 & 0xff) / 255.0f;
        cb.fogC[2] = (float)(fog & 0xff) / 255.0f;
        cb.fogC[3] = (float)(g_nrPass.fogMode <= 3 ? g_nrPass.fogMode : 3);
        cb.fogP[0] = g_nrPass.fogStart, cb.fogP[1] = g_nrPass.fogEnd, cb.fogP[2] = g_nrPass.fogDensity;
    }
    cb.viewZ[0] = view[2], cb.viewZ[1] = view[6], cb.viewZ[2] = view[10], cb.viewZ[3] = view[14];
    if (env.shadow && g_modern.shadows == SHADOWS_REALTIME) {
        cb.shP[0] = env.shadowFol ? 2.0f : 1.0f;
        cb.shP[1] = g_d8.cb.shadowParam[0];
        cb.shP[2] = g_d8.shc.misc[0];
        cb.shP[3] = g_d8.shc.misc[1];
        memcpy(cb.shCasc, g_d8.shc.casc, sizeof(cb.shCasc));
        memcpy(cb.shCascB, g_d8.shc.cascB, sizeof(cb.shCascB));
        memcpy(cb.shVP, g_d8.xf.shadowVP, sizeof(cb.shVP));
    }
    cb.trample[0] = 1.0f / TRAMPLE_TEXEL, cb.trample[1] = (float)TRAMPLE_N, cb.trample[2] = TRAMPLE_RECOVER;
    cb.trample[3] = 1.0f;
    cb.tint[0] = cb.tint[1] = cb.tint[2] = 1.0f;
    if (g_d8.nightOn)
        cb.tint[0] = g_d8.nightAmb[0], cb.tint[1] = g_d8.nightAmb[1], cb.tint[2] = g_d8.nightAmb[2];
    cb.lamps[0] = (float)(g_d8.plCount > 0 ? g_d8.plCount : 0);
    cb.lamps[1] = s_lightMapped ? PTL_LM_GAIN : 1.0f;     /* (as ndrv3d.c lights the ground) */
    cb.lamps[2] = g_modern.depthTracks ? s_trackLife : TRAMPLE_RECOVER;
    cb.tint[3] = 1.0f - (g_d8.snowCover > 0.0f ? g_d8.snowCover : 0.0f);
    nvegTimerBegin(&s_gtGrass, env.dev, ctx);
    trampleUpload(ctx);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)s_cb, 0, NULL, &cb, 0, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, s_il);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &s_inst, &stride, &offset);
    ID3D11DeviceContext_IASetIndexBuffer(ctx, s_ib, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, s_vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, s_ps, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 13, 1, &s_cb);
    {   /* (the view's lamps: the pixel shaders' b7, read by this vertex shader too) */
        ID3D11Buffer *pl = NULL;
        ID3D11DeviceContext_PSGetConstantBuffers(ctx, 7, 1, &pl);
        ID3D11DeviceContext_VSSetConstantBuffers(ctx, 7, 1, &pl);
        if (pl)
            ID3D11Buffer_Release(pl);
    }
    {
        ID3D11ShaderResourceView *srv[3];
        srv[0] = cb.shP[0] > 1.0f ? env.shadowFol : NULL;
        srv[1] = cb.shP[0] > 0.0f ? env.shadow : NULL;
        srv[2] = s_tramSrv;
        ID3D11DeviceContext_VSSetShaderResources(ctx, 29, 3, srv);
        ID3D11DeviceContext_VSSetSamplers(ctx, 15, 1, &s_smp);
    }
    ID3D11DeviceContext_RSSetState(ctx, s_rs);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, s_ds, 0);
    ID3D11DeviceContext_OMSetBlendState(ctx, s_bs, NULL, 0xffffffffu);
    /* the cells within the far distance, in the frustum; each its prefix by its nearest distance */
    cx0 = (int)floorf((eye[0] - s_r1 - s_x0) / CELL), cx1 = (int)floorf((eye[0] + s_r1 - s_x0) / CELL);
    cz0 = (int)floorf((eye[2] - s_r1 - s_z0) / CELL), cz1 = (int)floorf((eye[2] + s_r1 - s_z0) / CELL);
    cx0 = cx0 < 0 ? 0 : cx0, cz0 = cz0 < 0 ? 0 : cz0;
    cx1 = cx1 >= s_nx ? s_nx - 1 : cx1, cz1 = cz1 >= s_nz ? s_nz - 1 : cz1;
    for (cz = cz0; cz <= cz1; cz++)
        for (cx = cx0; cx <= cx1; cx++) {
            const GCELL *c = &s_cell[cz * s_nx + cx];
            float b0[3], b1[3], d2 = 0.0f, d, frac;
            int p, n;
            if (!c->count)
                continue;
            b0[0] = s_x0 + (float)cx * CELL - 0.1f, b1[0] = b0[0] + CELL + 0.2f;
            b0[2] = s_z0 + (float)cz * CELL - 0.1f, b1[2] = b0[2] + CELL + 0.2f;
            b0[1] = c->y0 - 0.05f, b1[1] = c->y1 + 0.2f;
            for (j = 0; j < 3; j++) {
                float q = eye[j] < b0[j] ? b0[j] - eye[j] : eye[j] > b1[j] ? eye[j] - b1[j] : 0.0f;
                d2 += q * q;
            }
            d = sqrtf(d2);
            if (d >= s_r1)
                continue;
            for (p = 0; p < 6; p++) {   /* (the box's corner farthest along the plane's normal) */
                float x = planes[p][0] >= 0.0f ? b1[0] : b0[0], y = planes[p][1] >= 0.0f ? b1[1] : b0[1],
                      z = planes[p][2] >= 0.0f ? b1[2] : b0[2];
                if (planes[p][0] * x + planes[p][1] * y + planes[p][2] * z + planes[p][3] < 0.0f)
                    break;
            }
            if (p < 6)
                continue;
            frac = d <= s_r0 ? 1.0f : 1.0f - (d - s_r0) / (s_r1 - s_r0);
            frac *= frac;
            n = (int)ceilf((float)c->count * frac * 1.02f);
            n = n > c->count ? c->count : n;
            if (n <= 0)
                continue;
            if (d >= FAR_BLADES)
                ID3D11DeviceContext_DrawIndexedInstanced(ctx, BLADES * 3, (UINT)n, BLADES * 15, 0, (UINT)c->start);
            else
                ID3D11DeviceContext_DrawIndexedInstanced(ctx, BLADES * 15, (UINT)n, 0, 0, (UINT)c->start);
            drawn += n;
        }
    {
        ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL};
        ID3D11DeviceContext_VSSetShaderResources(ctx, 29, 3, none);
    }
    nvegTimerEnd(&s_gtGrass, ctx, drawn);
    nrVegDone();
}

#else
typedef int nveg_c_unused;          /* (the Vulkan build: nothing here) */
#endif
