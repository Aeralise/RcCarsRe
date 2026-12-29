/* the native renderer (RC_NATIVE_RENDER, [Lighting] PropShadows): the level's standing objects cast realtime shadows
 * (2026-12-29, the user: "chairs, tables, sunshades and other objects should be able to cast shadows"). New code, not in the
 * original game: its light maps have hardly any of these shadows and the converted PS2 levels have no light maps at all;
 * Shadows=realtime used the level's meshes only to take the dynamic objects' shadow away behind walls (rtshadow.c).
 *  - Which: at the level's start the faces of every casting level mesh are put together by shared corners (within 1 mm).
 *    A piece no larger than PROP_WIDE x PROP_TALL, or a long thin one, is a prop: furniture, sunshades, barrels, boxes,
 *    posts, rails, stones. Pieces without a picture are the levels' invisible hulls and never cast. (The
 *    levels join many objects of one texture into one mesh, so a mesh is no measure.) The ground, walls and houses are
 *    larger and stay what they were; so do wide flat pieces (patches of the ground) and cut-out pictures (nets, leaves),
 *    which would cast as solid sheets.
 *    Kiosks, sheds and decks (up to HOUSE_WIDE x HOUSE_TALL, not of a ground or rock material) cast too.
 *  - The props go into the dynamic casters' map of each cascade, and out of the level's own map, which would take their
 *    shadow away again. rtshadow.c calls npropCast and npropRest for that.
 *  - See-through grids (lattices, nets, wire fences: a cut-out picture with alpha), blended ones too and of any size, cast
 *    with their holes (npropGrid, nrCasterGrid) and are no part of the level's own map either.
 *  - A grid without a light map or vertex colours was drawn at full light beside its light-mapped railing: each
 *    corner takes the look of the upright light-mapped faces next to it (gridLight).
 *  - Meshes under a NOSHDW tag cast too: the tag only told the light mapper to leave their shadow out of the light map.
 *  - The casters are pushed a little away from the light (npropCast push), else a prop's own coarse shadow lies on it as a
 *    pattern of squares when seen from afar.
 *  - The receivers' rule stays: a shadow darkens a light-mapped face only as far as its baked light allows. With the key on
 *    a converted level's vertex light counts in the same way (nd8compat.c d8ShadowBakedVertex, nrfxhlsl.h).
 * PropShadows=0: nothing is made or drawn, the frame is the old one. */
#ifdef RC_NATIVE_RENDER
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "modern.h"
#include "material.h"
#include "tex.h"
#include "csi.h"
#include "r3dobj.h"
#include "drv.h"
#include "r3dscene.h"
#include "rend.h"
#include "lmtint.h"
#include "nr.h"
#include "npropshadow.h"

#define PROP_WIDE 4.0f              /* m, the longer side on the ground */
#define PROP_TALL 6.0f
#define FLAT 0.15f                  /* m: lower than this and wider than FLAT_WIDE is a patch of the ground */
#define FLAT_WIDE 2.2f
#define THIN 0.3f                   /* m: a long piece no thicker than this (its surface / twice its length) is a rail, a beam */
#define THIN_LONG 30.0f
#define HOUSE_WIDE 16.0f             /* a piece up to this size that is no ground or rock is a kiosk, a shed, a deck */
#define HOUSE_TALL 12.0f
#define CELL 12.0f                  /* m, the props drawn together */
#define FVF_XYZ 0x002u

typedef struct TRI { int cell; unsigned v[3]; } TRI;
typedef struct CELLRUN { int first, n; float sph[4]; } CELLRUN;
typedef struct REST { const R3DOBJ *o; NRMESH *m; int n; } REST;    /* m NULL: the whole mesh is props */

struct NRTEX *drvTexHw(TEXTURE *t);     /* ndrv.c */

static NRMESH *s_props;
static CELLRUN *s_cells;
static int s_nCells;
static REST *s_rest;
static int s_nRest, s_capRest;
static float (*s_pv)[3];            /* building: the props' corners and triangles */
static TRI *s_pt;
static int s_nPv, s_capPv, s_nPt, s_capPt, s_nProps;
typedef struct GVERT { float p[3], uv[2]; } GVERT;                  /* FVF 0x102 */
typedef struct GTRI { TEXTURE *t; int cell; GVERT v[3]; } GTRI;
typedef struct GRUN { TEXTURE *t; int first, n; float sph[4]; } GRUN;
static GTRI *s_gt;                  /* building: the grids' triangles */
static GRUN *s_gruns;
static NRMESH *s_grid;
static int s_nGt, s_capGt, s_nGruns;
static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

static int grow(void **p, int *cap, int need, size_t size)
{
    void *n;
    int c = *cap ? *cap : 1024;
    if (need <= *cap)
        return 1;
    while (c < need)
        c *= 2;
    if (!(n = realloc(*p, (size_t)c * size)))
        return 0;
    *p = n;
    *cap = c;
    return 1;
}

static int find(int *up, int i)
{
    while (up[i] != i)
        i = up[i] = up[up[i]];
    return i;
}

/* the face's picture is a see-through grid: its layer, else -1 */
static int gridLayer(const R3DFACE *f)
{
    MATDEF d;
    int l;
    for (l = 0; l < f->nLayers; l++)
        if (f->tex[l])
            return (f->tex[l]->state & TEXS_ALPHA) && matOfTexture(f->tex[l], &d) &&
                   (d.flags & (MATF_FOLIAGE | MATF_COVERAGE)) == MATF_COVERAGE ? l : -1;
    return -1;
}

/* a face's picture has holes (a net, leaves): it would cast as a sheet */
static int cutOut(const R3DFACE *f)
{
    MATDEF d;
    int l;
    for (l = 0; l < f->nLayers; l++)
        if (f->tex[l])
            return matOfTexture(f->tex[l], &d) && (d.flags & (MATF_FOLIAGE | MATF_COVERAGE)) != 0;
    return 0;
}

/* the ground and the cliffs: their shade is the light maps' own */
static int terrain(const R3DFACE *f)
{
    MATDEF d;
    int l;
    for (l = 0; l < f->nLayers; l++)
        if (f->tex[l])
            return matOfTexture(f->tex[l], &d) &&
                   ((d.flags & MATF_GROUND) || (d.detailKind == MATD_ROCK && !(d.flags & MATF_PARALLAX)));
    return 0;
}

/* the levels' invisible hulls (a box round a table, a car's wall) have no picture */
static int textured(const R3DFACE *f)
{
    int l;
    for (l = 0; l < f->nLayers; l++)
        if (f->tex[l])
            return 1;
    return 0;
}

static NRMESH *meshOf(float (*v)[3], int nv, const unsigned *idx, int ni)
{
    NRMESH *m = nv > 0 && ni > 0 ? nrMeshCreate(FVF_XYZ, 12, nv, ni) : NULL;
    if (!m)
        return NULL;
    memcpy(nrMeshVertices(m), v, (size_t)nv * 12);
    memcpy(nrMeshIndices(m), idx, (size_t)ni * sizeof(unsigned));
    nrMeshCommit(m);
    return m;
}

/* test aid: RCCARSRE_PROPLOG="x z r": the pieces near a place, with what they were taken for (1 a prop, 2 too large or flat,
 * -1 a cut-out picture) */
static void propLog(const R3DOBJ *o, const R3DFACE *f, int kind, const float *b)
{
    static float at[3];
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RCCARSRE_PROPLOG");
        on = e && sscanf(e, "%f %f %f", &at[0], &at[1], &at[2]) == 3;
    }
    if (on && fabsf((b[0] + b[3]) * 0.5f - at[0]) < at[2] && fabsf((b[2] + b[5]) * 0.5f - at[1]) < at[2])
        logMsg("PropShadows: piece %i of %s (%s): %.2f %.2f %.2f .. %.2f %.2f %.2f", kind, o->name,
               f->nLayers && f->tex[0] ? f->tex[0]->name : "-", b[0], b[1], b[2], b[3], b[4], b[5]);
}

void npropFree(void)
{
    int i;
    if (s_props)
        nrMeshRelease(s_props);
    for (i = 0; i < s_nRest; i++)
        if (s_rest[i].m)
            nrMeshRelease(s_rest[i].m);
    if (s_grid)
        nrMeshRelease(s_grid);
    free(s_gt), free(s_gruns);
    s_grid = NULL, s_gt = NULL, s_gruns = NULL;
    s_nGt = s_capGt = s_nGruns = 0;
    free(s_cells), free(s_rest), free(s_pv), free(s_pt);
    s_props = NULL, s_cells = NULL, s_rest = NULL, s_pv = NULL, s_pt = NULL;
    s_nCells = s_nRest = s_capRest = s_nPv = s_capPv = s_nPt = s_capPt = s_nProps = 0;
}

/* a casting level mesh (rtshadow.c levelCasters): its props taken out */
void npropMesh(const R3DOBJ *o)
{
    float (*w)[3] = NULL, (*box)[6] = NULL;
    int *up = NULL, *head = NULL, *next = NULL, *remap = NULL, i, k, f, nTri = 0, nProp = 0, nGrid = 0, nRest = 0, mask;
    unsigned *rest = NULL;
    float *area = NULL, *land = NULL;   /* per root, m2: all, the ground and the cliffs */
    signed char *kind = NULL;       /* per root: 1 a prop, -1 it has a cut-out face */
    if (!g_modern.propShadows || !o || !o->verts || !o->faces || o->nVerts < 3)
        return;
    for (mask = 1024; mask < o->nVerts; mask *= 2)
        ;
    w = (float (*)[3])malloc((size_t)o->nVerts * 12);
    box = (float (*)[6])malloc((size_t)o->nVerts * 24);
    up = (int *)malloc((size_t)o->nVerts * sizeof(int));
    next = (int *)malloc((size_t)o->nVerts * sizeof(int));
    remap = (int *)malloc((size_t)o->nVerts * sizeof(int));
    head = (int *)malloc((size_t)mask * sizeof(int));
    kind = (signed char *)calloc((size_t)o->nVerts, 1);
    area = (float *)calloc((size_t)o->nVerts, sizeof(float));
    land = (float *)calloc((size_t)o->nVerts, sizeof(float));
    for (f = 0; f < o->nFaces; f++)
        nTri += o->faces[f].n > 2 ? o->faces[f].n - 2 : 0;
    rest = (unsigned *)malloc((size_t)(nTri + 1) * 3 * sizeof(unsigned));
    if (!w || !box || !up || !next || !remap || !head || !kind || !rest || !area || !land)
        goto done;
    for (i = 0; i < mask; i++)
        head[i] = -1;
    for (i = 0; i < o->nVerts; i++) {       /* the world places; the same place (1 mm) is one corner */
        const float *v = o->verts[i], *m = o->world;
        int q[3];
        unsigned h;
        for (k = 0; k < 3; k++) {
            w[i][k] = v[0] * m[k] + v[1] * m[4 + k] + v[2] * m[8 + k] + m[12 + k];
            q[k] = (int)floorf(w[i][k] * 1000.0f + 0.5f);
            box[i][k] = box[i][3 + k] = w[i][k];
        }
        h = ((unsigned)q[0] * 73856093u ^ (unsigned)q[1] * 19349663u ^ (unsigned)q[2] * 83492791u) & (unsigned)(mask - 1);
        up[i] = i;
        remap[i] = -1;
        for (k = head[h]; k >= 0; k = next[k])
            if (fabsf(w[k][0] - w[i][0]) < 0.0011f && fabsf(w[k][1] - w[i][1]) < 0.0011f && fabsf(w[k][2] - w[i][2]) < 0.0011f) {
                up[i] = find(up, k);
                break;
            }
        next[i] = head[h];
        head[h] = i;
    }
    for (f = 0; f < o->nFaces; f++)
        for (k = 1; k < o->faces[f].n; k++) {
            int a = find(up, o->faces[f].idx[0]), b = find(up, o->faces[f].idx[k]);
            if (a != b)
                up[b] = a;
        }
    for (i = 0; i < o->nVerts; i++) {
        int r = find(up, i);
        for (k = 0; k < 3; k++) {
            if (w[i][k] < box[r][k])
                box[r][k] = w[i][k];
            if (w[i][k] > box[r][3 + k])
                box[r][3 + k] = w[i][k];
        }
    }
    for (f = 0; f < o->nFaces; f++)
        for (k = 2; k < o->faces[f].n; k++) {
            const unsigned short *ix = o->faces[f].idx;
            const float *a = w[ix[0]], *b = w[ix[k - 1]], *c = w[ix[k]];
            float u[3], v[3], n[3], m2;
            for (i = 0; i < 3; i++)
                u[i] = b[i] - a[i], v[i] = c[i] - a[i];
            n[0] = u[1] * v[2] - u[2] * v[1], n[1] = u[2] * v[0] - u[0] * v[2], n[2] = u[0] * v[1] - u[1] * v[0];
            m2 = 0.5f * sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            area[find(up, ix[0])] += m2;
            if (terrain(&o->faces[f]))
                land[find(up, ix[0])] += m2;
        }
    for (f = 0; f < o->nFaces; f++)         /* (a hull: never drawn, it stays with the level's meshes) */
        if (o->faces[f].n > 2 && !textured(&o->faces[f]))
            kind[find(up, o->faces[f].idx[0])] = 2;
    for (f = 0; f < o->nFaces; f++)
        if (o->faces[f].n > 2 && gridLayer(&o->faces[f]) < 0 && cutOut(&o->faces[f]))
            k = find(up, o->faces[f].idx[0]), kind[k] ? (void)0 : propLog(o, &o->faces[f], -1, box[k]), kind[k] = -1;
    for (f = 0; f < o->nFaces; f++) {
        const R3DFACE *fc = &o->faces[f];
        int r;
        if (fc->n < 3)
            continue;
        if (gridLayer(fc) >= 0) {   /* (npropGrid has it) */
            nGrid++;
            continue;
        }
        r = find(up, fc->idx[0]);
        if (!kind[r]) {
            float dx = box[r][3] - box[r][0], dy = box[r][4] - box[r][1], dz = box[r][5] - box[r][2], wide = dx > dz ? dx : dz;
            float len = sqrtf(dx * dx + dy * dy + dz * dz);
            kind[r] = wide <= PROP_WIDE && dy <= PROP_TALL && (dy >= FLAT || wide <= FLAT_WIDE) ? 1 : 2;
            if (kind[r] == 2 && len <= THIN_LONG && dy >= 0.04f && dy <= PROP_TALL && area[r] <= THIN * 2.0f * len)
                kind[r] = 1;
            if (kind[r] == 2 && wide <= HOUSE_WIDE && dy <= HOUSE_TALL && land[r] < 0.2f * area[r])
                kind[r] = 1;
            /* (thin: a pier's hand-rail, a fence's beam: else only its short posts cast) */
            s_nProps += kind[r] == 1;
            propLog(o, fc, kind[r], box[r]);
        }
        for (k = 2; k < fc->n; k++) {
            int c[3], j;
            c[0] = fc->idx[0], c[1] = fc->idx[k - 1], c[2] = fc->idx[k];
            if (kind[r] != 1) {
                for (j = 0; textured(fc) && j < 3; j++)
                    rest[nRest++] = (unsigned)c[j];
                continue;
            }
            if (!grow((void **)&s_pt, &s_capPt, s_nPt + 1, sizeof(TRI)) || !grow((void **)&s_pv, &s_capPv, s_nPv + 3, 12))
                goto done;
            for (j = 0; j < 3; j++) {
                if (remap[c[j]] < 0) {
                    remap[c[j]] = s_nPv;
                    memcpy(s_pv[s_nPv++], w[c[j]], 12);
                }
                s_pt[s_nPt].v[j] = (unsigned)remap[c[j]];
            }
            s_pt[s_nPt++].cell = ((int)floorf((box[r][0] + box[r][3]) * 0.5f / CELL) + 512) * 1024 +
                                 (int)floorf((box[r][2] + box[r][5]) * 0.5f / CELL) + 512;
            nProp++;
        }
    }
    if ((nProp || nGrid) && grow((void **)&s_rest, &s_capRest, s_nRest + 1, sizeof(REST))) {
        REST *e = &s_rest[s_nRest];
        e->o = o;
        e->n = nRest;
        e->m = nRest ? meshOf(w, o->nVerts, rest, nRest) : NULL;
        if (!nRest || e->m)         /* (no memory: the whole mesh stays in the level's map) */
            s_nRest++;
    }
done:
    free(w), free(box), free(up), free(next), free(remap), free(head), free(kind), free(rest), free(area), free(land);
}

static int byCell(const void *a, const void *b)
{
    int x = ((const TRI *)a)->cell, y = ((const TRI *)b)->cell;
    return x < y ? -1 : x > y;
}

/* any level mesh, blended ones too: its see-through grids' triangles with their picture */
void npropGrid(const R3DOBJ *o)
{
    int f, k, j, l;
    if (!g_modern.propShadows || !o || !o->verts || !o->faces || !o->uvs || ((o->draw & 1) && !(o->draw & 2)))
        return;
    for (f = 0; f < o->nFaces; f++) {
        const R3DFACE *fc = &o->faces[f];
        if (fc->n < 3 || (l = gridLayer(fc)) < 0)
            continue;
        for (k = 2; k < fc->n; k++) {
            GTRI *t;
            float mx = 0.0f, mz = 0.0f;
            if (!grow((void **)&s_gt, &s_capGt, s_nGt + 1, sizeof(GTRI)))
                return;
            t = &s_gt[s_nGt++];
            t->t = fc->tex[l];
            for (j = 0; j < 3; j++) {
                int c = j ? k - 2 + j : 0, ui = fc->uv[fc->nAll * c + l], a;
                const float *v = o->verts[fc->idx[c]], *m = o->world;
                for (a = 0; a < 3; a++)
                    t->v[j].p[a] = v[0] * m[a] + v[1] * m[4 + a] + v[2] * m[8 + a] + m[12 + a];
                t->v[j].uv[0] = ui < o->nUVs ? o->uvs[ui][0] : 0.0f;
                t->v[j].uv[1] = ui < o->nUVs ? o->uvs[ui][1] : 0.0f;
                mx += t->v[j].p[0] / 3.0f, mz += t->v[j].p[2] / 3.0f;
            }
            t->cell = ((int)floorf(mx / CELL) + 512) * 1024 + (int)floorf(mz / CELL) + 512;
        }
    }
}

static int byTexCell(const void *a, const void *b)
{
    const GTRI *x = (const GTRI *)a, *y = (const GTRI *)b;
    if (x->t != y->t)
        return x->t < y->t ? -1 : 1;
    return x->cell < y->cell ? -1 : x->cell > y->cell;
}

static void gridBuild(void)
{
    GVERT *v;
    unsigned *ix;
    int i, j, k, a;
    if (!s_nGt)
        return;
    qsort(s_gt, (size_t)s_nGt, sizeof(GTRI), byTexCell);
    for (i = 0, k = 0; i < s_nGt; i++)
        k += !i || byTexCell(&s_gt[i], &s_gt[i - 1]) != 0;
    s_gruns = (GRUN *)calloc((size_t)k, sizeof(GRUN));
    s_grid = s_gruns ? nrMeshCreate(0x102u, sizeof(GVERT), s_nGt * 3, s_nGt * 3) : NULL;
    if (s_grid) {
        v = (GVERT *)nrMeshVertices(s_grid);
        ix = (unsigned *)nrMeshIndices(s_grid);
        for (i = 0; i < s_nGt; i++)
            for (k = 0; k < 3; k++)
                v[i * 3 + k] = s_gt[i].v[k], ix[i * 3 + k] = (unsigned)(i * 3 + k);
        for (i = 0; i < s_nGt; i = j) {
            GRUN *g = &s_gruns[s_nGruns++];
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, d = 0.0f;
            for (j = i; j < s_nGt && !byTexCell(&s_gt[j], &s_gt[i]); j++)
                for (k = 0; k < 3; k++)
                    for (a = 0; a < 3; a++) {
                        float q = s_gt[j].v[k].p[a];
                        lo[a] = q < lo[a] ? q : lo[a], hi[a] = q > hi[a] ? q : hi[a];
                    }
            g->t = s_gt[i].t, g->first = i * 3, g->n = (j - i) * 3;
            for (a = 0; a < 3; a++)
                g->sph[a] = (lo[a] + hi[a]) * 0.5f, d += (hi[a] - lo[a]) * (hi[a] - lo[a]);
            g->sph[3] = 0.5f * sqrtf(d);
        }
        nrMeshCommit(s_grid);
    }
    logMsg("PropShadows: %i triangles of see-through grids in %i run(s) cast", s_grid ? s_nGt : 0, s_nGruns);
    free(s_gt);
    s_gt = NULL;
    s_nGt = s_capGt = 0;
}

/* the point of the triangle a b c nearest to p */
static void nearest(const float *a, const float *b, const float *c, const float *p, float *out)
{
    float e0[3], e1[3], v[3], d00 = 0, d01 = 0, d11 = 0, d20 = 0, d21 = 0, den, s, t;
    int k;
    for (k = 0; k < 3; k++) {
        e0[k] = b[k] - a[k], e1[k] = c[k] - a[k], v[k] = p[k] - a[k];
        d00 += e0[k] * e0[k], d01 += e0[k] * e1[k], d11 += e1[k] * e1[k], d20 += v[k] * e0[k], d21 += v[k] * e1[k];
    }
    den = d00 * d11 - d01 * d01;
    s = den > 1e-12f ? (d11 * d20 - d01 * d21) / den : 0.0f;
    t = den > 1e-12f ? (d00 * d21 - d01 * d20) / den : 0.0f;
    /* (outside: pulled back onto the triangle, near enough for a mean) */
    s = s < 0.0f ? 0.0f : s, t = t < 0.0f ? 0.0f : t;
    if (s + t > 1.0f)
        den = 1.0f / (s + t), s *= den, t *= den;
    s = s * 0.9f + 0.0333f, t = t * 0.9f + 0.0333f;     /* (a little inside: off the light map's seams) */
    for (k = 0; k < 3; k++)
        out[k] = a[k] + e0[k] * s + e1[k] * t;
}

/* a picture's mean colour, by its alpha (a lattice: its slats alone) */
static void texMean(const TEXTURE *t, float *rgb)
{
    static char of[8][0x30];       /* (by name: the texture table's entries are used again) */
    static float mean[8][3];
    static int next;
    float w = 1e-4f;
    int i, x, y;
    for (i = 0; i < 8; i++)
        if (t->name[0] && !strcmp(of[i], t->name)) {
            memcpy(rgb, mean[i], 12);
            return;
        }
    rgb[0] = rgb[1] = rgb[2] = 0.7f * w;
    for (y = 0; t->pic && t->pic->mip[0] && y < 32; y++)
        for (x = 0; x < 32; x++) {
            imPIXEL p = {0};
            float a;
            csiGetImPixel(t->pic, x * (int)t->pic->h.width / 32, y * (int)t->pic->h.height / 32, 0, &p);
            a = (t->state & TEXS_ALPHA) ? p.a : 1.0f;
            rgb[0] += p.r * a, rgb[1] += p.g * a, rgb[2] += p.b * a, w += a;
        }
    for (i = 0; i < 3; i++)
        rgb[i] /= w;
    memcpy(of[next], t->name, sizeof(of[0]));
    memcpy(mean[next], rgb, 12);
    next = (next + 1) % 8;
}

/* a grid mesh without light of its own: every corner takes the look (light map x picture) of the upright light-mapped faces
 * within LIGHT_NEAR of it that face the same way, over the grid's own picture. (One mean for a whole mesh was wrong
 * wherever a part of the railing or one of its sides lay in the shade.) */
#define LIGHT_NEAR 0.7f
void ndrvObjColours(R3DOBJ *o);         /* ndrv3d.c */
static void gridLight(R3DOBJ *o)
{
    float (*sum)[4] = NULL, (*nv)[3] = NULL, own[3] = {1, 1, 1}, lo[3] = {1, 1, 1}, hi[3] = {0, 0, 0};
    int f, i, m, k, grids = 0, lit = 0;
    if ((o->draw & 0x100) == 0 || (o->color & 0xffffffu) != 0xffffffu || !o->vcolor || !o->normals)
        return;                     /* (drawn with its colour as TEXTUREFACTOR: the blended ones) */
    for (i = 0; i < o->nVerts; i++)
        if ((o->vcolor[i] & 0xffffff) != 0xffffff)
            return;
    for (f = 0; f < o->nFaces; f++) {
        int l = gridLayer(&o->faces[f]);
        for (k = 0; k < o->faces[f].nLayers; k++)
            if (o->faces[f].slot[k] == 0x10)
                return;
        if (l < 0)
            return;                 /* (all of it, or the mesh's other faces would change too) */
        if (!grids++)
            texMean(o->faces[f].tex[l], own);
    }
    sum = (float (*)[4])calloc((size_t)o->nVerts + 1, sizeof(*sum));
    nv = (float (*)[3])calloc((size_t)o->nVerts + 1, sizeof(*nv));
    if (!grids || !sum || !nv)
        goto done;
    for (f = 0; f < o->nFaces; f++)
        for (k = 0; k < o->faces[f].n; k++)
            memcpy(nv[o->faces[f].idx[k]], o->normals[f], 12);
    for (m = 0; m < g_scene->nMeshes; m++) {
        const R3DOBJ *q = g_scene->meshes[m];
        if (!q || q == o || q->inst || !q->faces || !q->verts || !q->normals || (q->draw & 1))
            continue;
        for (k = 0; k < 3 && q->bbox[k] < o->bbox[3 + k] + LIGHT_NEAR && q->bbox[3 + k] > o->bbox[k] - LIGHT_NEAR; k++)
            ;
        if (k < 3)
            continue;
        for (f = 0; f < q->nFaces; f++) {
            const R3DFACE *c = &q->faces[f];
            const float *a, *b, *d;
            float fl[3], fh[3], tex[3];
            int in = 1, known = 0;
            if (c->n < 3 || fabsf(q->normals[f][1]) > 0.8f || terrain(c))
                continue;
            a = q->verts[c->idx[0]], b = q->verts[c->idx[1]], d = q->verts[c->idx[2]];
            for (k = 0; k < 3; k++) {
                fl[k] = a[k] < b[k] ? a[k] : b[k], fh[k] = a[k] > b[k] ? a[k] : b[k];
                fl[k] = (d[k] < fl[k] ? d[k] : fl[k]) - LIGHT_NEAR, fh[k] = (d[k] > fh[k] ? d[k] : fh[k]) + LIGHT_NEAR;
                in = in && fl[k] < o->bbox[3 + k] && fh[k] > o->bbox[k];
            }
            if (!in)
                continue;
            for (i = 0; i < o->nVerts; i++) {
                const float *p = o->verts[i];
                float n[3], dd = 0.0f, l, wt, side;
                if (p[0] < fl[0] || p[0] > fh[0] || p[1] < fl[1] || p[1] > fh[1] || p[2] < fl[2] || p[2] > fh[2])
                    continue;
                nearest(a, b, d, p, n);
                for (k = 0; k < 3; k++)
                    dd += (n[k] - p[k]) * (n[k] - p[k]);
                if (dd > LIGHT_NEAR * LIGHT_NEAR || !rendObjLightmapAt(q, f, n, &l))
                    continue;
                side = nv[i][0] * q->normals[f][0] + nv[i][1] * q->normals[f][1] + nv[i][2] * q->normals[f][2];
                wt = (side > 0.7f ? 1.0f : side > -0.3f ? 0.01f : 0.001f) / (dd + 0.02f);
                if (!known) {
                    for (known = 1, k = 0; k < c->nLayers && (!c->tex[k] || c->slot[k] == 0x10); k++)
                        ;
                    tex[0] = own[0], tex[1] = own[1], tex[2] = own[2];
                    if (k < c->nLayers)
                        texMean(c->tex[k], tex);
                }
                for (k = 0; k < 3; k++)
                    sum[i][k] += g_lmRgb[k] * tex[k] * wt;
                sum[i][3] += wt;
            }
        }
    }
    for (i = 0; i < o->nVerts; i++) {
        unsigned c = 0;
        float v;
        for (k = 0; k < 3; k++) {
            v = sum[i][3] > 0.0f ? sum[i][k] / sum[i][3] / (own[k] > 0.05f ? own[k] : 0.05f) : 1.0f;
            v = v < 0.15f ? 0.15f : v > 1.0f ? 1.0f : v;
            lo[k] = v < lo[k] ? v : lo[k], hi[k] = v > hi[k] ? v : hi[k];
            c = c << 8 | (unsigned)(v * 255.0f + 0.5f);
        }
        lit += sum[i][3] > 0.0f;
        sum[i][0] = 0.0f;
        memcpy(&sum[i][0], &c, 4);
    }
    if (lit) {                      /* (its corners' colours instead of the one TEXTUREFACTOR; the alpha goes with them) */
        for (i = 0; i < o->nVerts; i++) {
            unsigned c;
            memcpy(&c, &sum[i][0], 4);
            o->vcolor[i] = (int)((o->color & 0xff000000u) | c);
        }
        o->draw &= ~0x100u;
        ndrvObjColours(o);
        logMsg("PropShadows: the grid %s: %i of %i corners lit by their neighbours, %.2f %.2f %.2f .. %.2f %.2f %.2f", o->name, lit,
               o->nVerts, lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    }
done:
    free(sum), free(nv);
}

/* every mesh seen: the props' buffer, sorted into cells */
void npropBuild(void)
{
    unsigned *idx;
    int i, k, j;
    if (!g_modern.propShadows)
        return;
    gridBuild();
    for (i = 0; g_scene->meshes && i < g_scene->nMeshes; i++)
        if (g_scene->meshes[i] && !g_scene->meshes[i]->inst && g_scene->meshes[i]->faces && g_scene->meshes[i]->verts)
            gridLight(g_scene->meshes[i]);
    if (s_nPt) {
        qsort(s_pt, (size_t)s_nPt, sizeof(TRI), byCell);
        for (i = 0, k = 0; i < s_nPt; i++)
            k += !i || s_pt[i].cell != s_pt[i - 1].cell;
        idx = (unsigned *)malloc((size_t)s_nPt * 3 * sizeof(unsigned));
        s_cells = (CELLRUN *)calloc((size_t)k, sizeof(CELLRUN));
        if (idx && s_cells) {
            for (i = 0; i < s_nPt; i = j) {
                CELLRUN *c = &s_cells[s_nCells++];
                float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
                for (j = i; j < s_nPt && s_pt[j].cell == s_pt[i].cell; j++)
                    for (k = 0; k < 3; k++) {
                        const float *p = s_pv[idx[j * 3 + k] = s_pt[j].v[k]];
                        int a;
                        for (a = 0; a < 3; a++) {
                            lo[a] = p[a] < lo[a] ? p[a] : lo[a];
                            hi[a] = p[a] > hi[a] ? p[a] : hi[a];
                        }
                    }
                c->first = i * 3;
                c->n = (j - i) * 3;
                for (k = 0; k < 3; k++)
                    c->sph[k] = (lo[k] + hi[k]) * 0.5f;
                c->sph[3] = 0.5f * sqrtf((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) +
                                         (hi[2] - lo[2]) * (hi[2] - lo[2]));
            }
            s_props = meshOf(s_pv, s_nPv, idx, s_nPt * 3);
        }
        free(idx);
    }
    logMsg("PropShadows: %i piece(s), %i triangles in %i cell(s) cast; %i of the level's meshes had props", s_nProps, s_nPt,
           s_nCells, s_nRest);
    free(s_pv), free(s_pt);
    s_pv = NULL, s_pt = NULL;
    s_nPv = s_capPv = s_capPt = 0;
}

/* a cascade's casters' pass open: the props that reach the square (its middle qx, qy along the light's axes x, y, its half
 * side h; h < 0: all) into the dynamic casters' map, moved push metres along the light's way z */
void npropCast(const float *x, const float *y, const float *z, float qx, float qy, float h, float push)
{
    float w[16];
    int i;
    if (!g_modern.propShadows)
        return;
    memcpy(w, s_ident, sizeof(w));
    for (i = 0; i < 3; i++)
        w[12 + i] = z[i] * push;
    nrWorld(w);
    for (i = 0; s_grid && i < s_nGruns; i++) {
        const float *p = s_gruns[i].sph;
        struct NRTEX *t;
        if (h >= 0.0f && (fabsf(p[0] * x[0] + p[1] * x[1] + p[2] * x[2] - qx) > h + p[3] ||
                          fabsf(p[0] * y[0] + p[1] * y[1] + p[2] * y[2] - qy) > h + p[3]))
            continue;
        if (!(t = drvTexHw(s_gruns[i].t)))
            continue;
        nrCasterGrid(t);
        nrDrawMesh(s_grid, s_gruns[i].first, s_gruns[i].n);
        g_drvShadowCastN++;
    }
    if (s_grid)
        nrCasterTex(NULL);
    for (i = 0; s_props && i < s_nCells; i++) {
        const float *p = s_cells[i].sph;
        if (h >= 0.0f && (fabsf(p[0] * x[0] + p[1] * x[1] + p[2] * x[2] - qx) > h + p[3] ||
                          fabsf(p[0] * y[0] + p[1] * y[1] + p[2] * y[2] - qy) > h + p[3]))
            continue;
        nrDrawMesh(s_props, s_cells[i].first, s_cells[i].n);
        g_drvShadowCastN++;
    }
    nrWorld(s_ident);
}

/* the level's own map: 1 when the mesh has props and was drawn here without them, 0: draw it as it is */
int npropRest(const R3DOBJ *o)
{
    int lo = 0, i;
    if (!g_modern.propShadows)
        return 0;
    for (i = lo; i < s_nRest; i++)
        if (s_rest[i].o == o) {
            if (s_rest[i].m) {
                nrWorld(s_ident);
                nrDrawMesh(s_rest[i].m, 0, s_rest[i].n);
            }
            return 1;
        }
    return 0;
}
#endif
