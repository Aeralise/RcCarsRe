/* the native renderer (RC_NATIVE_RENDER), the Snow weather's white dust and snowy cars (2026-12-28, the user: "the car should not
 * be yellowish but snowy, and the dust there white, not light brown as the sand"). New code, not in the original game.
 *
 * Why it was not so (measured on the files): the picture `dust` is 0.88 white (224 of 255), so the snow colour the
 * weather asks for came out as 0.81, darker than the snow behind it - a grey smoke; and a player's car takes the
 * pictures dirt_car<n>_<k> (mean 114, 99, 78: the sand's brown) by its dirt level, which the snow dust raises too.
 * Here both take a copy of the same picture with the same alpha (so the same puffs, the same splashes in the car's own
 * layout, a mod's cars included) in white. The dirt level, its gain and its washing off stay the original's. */
#ifdef RC_NATIVE_RENDER
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "csi.h"
#include "tex.h"
#include "snow.h"
#include "r3dobj.h"
#include "material.h"
#include "nsnow.h"

#define WHITES 32
static struct { TEXTURE *src, *white; char name[64]; int dirt; } s_w[WHITES];
static int s_nW;

/* the clods' edges softened (3 x 3): the pictures are coarse, and white on paint shows their texels as brown did not */
static void alphaSoft(unsigned char *p, unsigned w, unsigned h)
{
    unsigned char *a = (unsigned char *)malloc((size_t)w * h);
    unsigned x, y;
    if (!a)
        return;
    for (x = 0; x < w * h; x++)
        a[x] = p[x * 4 + 3];
    for (y = 1; y + 1 < h; y++)
        for (x = 1; x + 1 < w; x++) {
            const unsigned char *q = a + y * w + x;
            const int W = (int)w;
            p[(y * w + x) * 4 + 3] = (unsigned char)((q[-W - 1] + q[-W + 1] + q[W - 1] + q[W + 1] +
                                                      2 * (q[-W] + q[W] + q[-1] + q[1]) + 4 * q[0]) / 16);
        }
    free(a);
}

static TEXTURE *whiteMake(TEXTURE *src, int dirt)
{
    char name[80];
    const char *path;
    csiPICTURE *in, *out;
    csiHEADER h;
    TEXTURE *t;
    unsigned mip;
    if (_snprintf(name, sizeof(name), "%s_snow", src->name) < 0)
        return NULL;
    name[sizeof(name) - 1] = 0;
    if ((t = texFind(name)) != NULL)
        return t;
    if (strlen(name) >= sizeof(src->name) || !(path = texFindFile(src->name, NULL)) || !(in = csiLoadPicture(path)))
        return NULL;
    memset(&h, 0, sizeof(h));
    h.width = in->h.width, h.height = in->h.height, h.mips = in->h.mips;
    csiHeaderApplyFormat(&h, CSI_ARGB8888);
    if (!(out = csiCreateImage(&h))) {
        csiDestroyImage(in);
        return NULL;
    }
    for (mip = 0; mip < h.mips; mip++) {
        unsigned w = max(h.width >> mip, 1u), n = w * max(h.height >> mip, 1u), i;
        unsigned char *p = csiGetMipmap(out, (int)mip);
        if (!p || !csiToBGRA(in, (int)mip, p, (int)w * 4))
            continue;
        if (dirt)
            alphaSoft(p, w, n / w);
        for (i = 0; i < n; i++, p += 4) {
            if (dirt) {     /* (clods: the picture's light and dark as a slight shade; snow covers better than dust) */
                int l = (p[0] + p[1] + p[2]) / 3, v = 238 + (l - 97) / 4, a = p[3] * 5 / 8;
                v = v < 205 ? 205 : v > 252 ? 252 : v;
                p[0] = 255 < v + 5 ? 255 : (unsigned char)(v + 5), p[1] = (unsigned char)v, p[2] = (unsigned char)(v - 3);
                p[3] = (unsigned char)(a > 95 ? 95 : a)   /* (a thin dust: the paint stays readable) */;
            } else
                p[0] = p[1] = p[2] = 255;
        }
    }
    csiDestroyImage(in);
    t = texAlloc(name, src->flags & (unsigned)TEXF_MAP);
    if (t) {
        texSetPicture(t, out, 1);
        if (!texLoad(t, NULL)) {
            texDestroy(t);
            t = NULL;
        }
    }
    csiDestroyImage(out);
    logMsg("Snow: %s: %s", name, t ? "made" : "could not be made");
    return t;
}

TEXTURE *nsnowTex(TEXTURE *src, int dirt)
{
    int i;
    if (!src || !snowDust(NULL))
        return src;
    for (i = 0; i < s_nW; i++)
        if (s_w[i].src == src && s_w[i].dirt == dirt) {
            /* (a level's end frees textures and their places are used again) */
            if (!strcmp(s_w[i].name, src->name) &&
                (!s_w[i].white || (!strncmp(s_w[i].white->name, src->name, strlen(src->name)) &&
                                   !strcmp(s_w[i].white->name + strlen(src->name), "_snow"))))
                return s_w[i].white ? s_w[i].white : src;
            break;
        }
    if (i == s_nW) {
        if (s_nW == WHITES)
            i = 0;
        else
            s_nW++;
    }
    s_w[i].src = src, s_w[i].dirt = dirt;
    strncpy(s_w[i].name, src->name, sizeof(s_w[i].name) - 1);
    s_w[i].white = whiteMake(src, dirt);
    return s_w[i].white ? s_w[i].white : src;
}

/* ---- the snow's edge on low-poly round things ([Weather] Snow3D; 2026-12-29, the cannon balls of ps2_mediter) ----
 * The snow shader takes a face's own flat normal (s_fxSnow), so on a ball of a few faces the snow ends along the polygon's
 * edge. Here every face corner gets the difference between a smooth normal's y and its face's (NRMESH's round
 * buffer); the pixel shader adds the interpolated difference to the flat normal's y: the same value on both sides of a
 * bent edge, so the snow thins across the faces. Which edges bend: two faces at up to 78 degrees to each other, both
 * narrow across the edge and bent outwards (under 45 cm: a ball, a barrel on its side, a gun, a pipe); rock stays as it was. A
 * roof's or a crate's edge (wide faces, or 90 degrees) stays sharp. A mod's track has its faces twice, back to back: each
 * copy has its own side's value. The models are not changed.
 * The other bent faces (2026-12-30, the user: at a tree's roots the snow was cut off along the polygons) get the difference too,
 * as the shader's second kind: it only lets the snow of a level face run out down the steep one beside it (nfieldhlsl.h
 * snowDepth), up to 120 degrees where the steep one leans: a house's upright wall under its roof stays bare. */
#define RND_COS 0.2f                /* 78 degrees */
#define RND_WIDE 0.45f

typedef struct { int a, b, face, dir; } RNDEDGE;  /* an edge's two places (a < b), a face that has it and which way round it runs */

static int edgeCmp(const void *x, const void *y)
{
    const RNDEDGE *p = (const RNDEDGE *)x, *q = (const RNDEDGE *)y;
    return p->a != q->a ? (p->a < q->a ? -1 : 1) : p->b != q->b ? (p->b < q->b ? -1 : 1) : p->face - q->face;
}

/* a face corner in its group: corners of one place whose faces are joined over bent edges */
static int rndRoot(int *g, int i)
{
    while (g[i] != i)
        i = g[i] = g[g[i]];
    return i;
}

static int cornerAt(const R3DFACE *f, const int *place, int at)
{
    int c;
    for (c = 0; c < f->n; c++)
        if (place[f->idx[c]] == at)
            return c;
    return -1;
}

/* the entry of e[i .. k) that goes on over the edge from entry x: the other way round (else it is the back of a surface) and
 * bent the least; -1 none */
static int edgeOn(const RNDEDGE *e, int i, int k, int x, float (*nr)[3])
{
    int y, best = -1;
    float bc = -2.0f;
    for (y = i; y < k; y++) {
        const float *p = nr[e[x].face], *q = nr[e[y].face];
        float co = p[0] * q[0] + p[1] * q[1] + p[2] * q[2];
        if (e[y].dir != e[x].dir && e[y].face != e[x].face && co > bc)
            bc = co, best = y;
    }
    return best;
}

static float dot3(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* face q lies behind the plane of its neighbour (normal n, through the edge's point at): the edge bends outwards */
static int bentOut(const R3DOBJ *o, const float *n, const R3DFACE *q, const float *at)
{
    float s = 0.0f;
    int c;
    for (c = 0; c < q->n; c++)
        s += dot3(n, o->verts[q->idx[c]]) - dot3(n, at);
    return s < 0.0f;
}

/* the object's face corners in the faces' order: the smooth normal's y less the face's, x 0.4; NULL: nothing bends (or no memory) */
float *nsnowRound(const R3DOBJ *o, int *nOut)
{
    int i, c, k, n = 0, nE = 0, cap = 64, any = 0, *start, *place, *next, *head, *g, *w;
    float (*nr)[3], (*wide)[3], *area, *out;
    unsigned char *rock, *bent, *gBent;
    RNDEDGE *e;
    for (i = 0; i < o->nFaces; i++)
        n += o->faces[i].n;
    while (cap < o->nVerts * 2)
        cap *= 2;
    start = (int *)malloc((size_t)o->nFaces * sizeof(int));
    place = (int *)malloc((size_t)o->nVerts * sizeof(int));
    next = (int *)malloc((size_t)o->nVerts * sizeof(int));
    head = (int *)malloc((size_t)cap * sizeof(int));
    g = (int *)malloc((size_t)n * sizeof(int));
    w = (int *)malloc((size_t)n * sizeof(int));
    wide = (float (*)[3])calloc((size_t)n, 12);
    nr = (float (*)[3])calloc((size_t)o->nFaces, 12);
    area = (float *)calloc((size_t)o->nFaces, 4);
    out = (float *)calloc((size_t)n, 4);
    rock = (unsigned char *)calloc((size_t)o->nFaces, 1);
    bent = (unsigned char *)calloc((size_t)o->nFaces, 1);
    gBent = (unsigned char *)calloc((size_t)n, 1);
    e = (RNDEDGE *)malloc((size_t)n * sizeof(RNDEDGE));
    if (!start || !place || !next || !head || !g || !nr || !area || !out || !rock || !bent || !gBent || !e || !w || !wide)
        goto done;
    /* the places: vertices within a millimetre are one */
    memset(head, 0xff, (size_t)cap * sizeof(int));
    for (i = 0; i < o->nVerts; i++) {
        const float *v = o->verts[i];
        int q[3], at;
        for (k = 0; k < 3; k++)
            q[k] = (int)floorf(v[k] * 1000.0f + 0.5f);
        at = (int)(((unsigned)q[0] * 73856093u ^ (unsigned)q[1] * 19349663u ^ (unsigned)q[2] * 83492791u) & (unsigned)(cap - 1));
        for (c = head[at]; c >= 0; c = next[c])
            if (fabsf(o->verts[c][0] - v[0]) < 0.001f && fabsf(o->verts[c][1] - v[1]) < 0.001f && fabsf(o->verts[c][2] - v[2]) < 0.001f)
                break;
        place[i] = c >= 0 ? c : i;
        next[i] = head[at];
        if (c < 0)
            head[at] = i;
    }
    /* the faces: normal (turned as the object's own), area, rock or not, edges */
    for (i = 0, k = 0; i < o->nFaces; k += o->faces[i].n, i++) {
        const R3DFACE *f = &o->faces[i];
        float l, *m = nr[i];
        MATDEF md;
        start[i] = k;
        for (c = 0; c < f->n; c++) {
            const float *a = o->verts[f->idx[c]], *b = o->verts[f->idx[(c + 1) % f->n]];
            m[0] += (a[1] - b[1]) * (a[2] + b[2]);
            m[1] += (a[2] - b[2]) * (a[0] + b[0]);
            m[2] += (a[0] - b[0]) * (a[1] + b[1]);
            g[k + c] = w[k + c] = k + c;
        }
        l = sqrtf(dot3(m, m));
        area[i] = l * 0.5f;
        if (f->n < 3 || !(l > 1e-9f))
            continue;
        if (o->normals && dot3(m, o->normals[i]) < 0.0f)
            l = -l;
        m[0] /= l, m[1] /= l, m[2] /= l;
        rock[i] = (unsigned char)(matOfFace(o, i, &md) && md.detailKind == MATD_ROCK && !(md.flags & (MATF_GROUND | MATF_PARALLAX)));
        for (c = 0; c < f->n; c++) {
            int a = place[f->idx[c]], b = place[f->idx[(c + 1) % f->n]];
            if (a == b)
                continue;
            e[nE].a = min(a, b), e[nE].b = max(a, b), e[nE].dir = (a < b) == (l > 0.0f), e[nE++].face = i;
        }
    }
    qsort(e, (size_t)nE, sizeof(*e), edgeCmp);
    for (i = 0; i < nE; i = k) {
        const float *pa = o->verts[e[i].a], *pb = o->verts[e[i].b];
        float d[3], len;
        int x, y;
        for (k = i + 1; k < nE && e[k].a == e[i].a && e[k].b == e[i].b; k++)
            ;
        if (k - i > 8)
            continue;
        d[0] = pb[0] - pa[0], d[1] = pb[1] - pa[1], d[2] = pb[2] - pa[2];
        len = sqrtf(dot3(d, d));
        for (x = i; x < k; x++)
            for (y = x + 1; y < k; y++) {
                int p = e[x].face, q = e[y].face, s;
                float co = dot3(nr[p], nr[q]);
                /* (not rock: 2026-12-29, on ps2_texas' cliffs it made hard white patches) */
                if (p == q || co < (fabsf(nr[p][1]) > 0.02f && fabsf(nr[q][1]) > 0.02f ? -0.5f : RND_COS) || edgeOn(e, i, k, x, nr) != y || edgeOn(e, i, k, y, nr) != x)
                    continue;
                for (s = 0; s < 2; s++) {   /* (the second kind: over every such edge) */
                    int at = s ? e[i].b : e[i].a, u = cornerAt(&o->faces[p], place, at), v = cornerAt(&o->faces[q], place, at);
                    if (u >= 0 && v >= 0)
                        w[rndRoot(w, start[p] + u)] = rndRoot(w, start[q] + v);
                }
                if (co < 0.985f)
                    any = 1;
                if (rock[p] || rock[q] || co < RND_COS)
                    continue;
                if (area[p] > 0.5f * RND_WIDE * len || area[q] > 0.5f * RND_WIDE * len)
                    continue;
                /* (25 degrees: the two halves of a warped quad, but not the inner side of a ring) */
                if (co < 0.906f && !bentOut(o, nr[p], &o->faces[q], pa))
                    continue;
                for (s = 0; s < 2; s++) {
                    int at = s ? e[i].b : e[i].a, u = cornerAt(&o->faces[p], place, at), v = cornerAt(&o->faces[q], place, at);
                    if (u >= 0 && v >= 0)
                        g[rndRoot(g, start[p] + u)] = rndRoot(g, start[q] + v);
                }
                if (co < 0.985f)      /* (10 degrees: not a quad a little out of plane) */
                    bent[p] = bent[q] = 1;
            }
    }
    if (!any)
        goto done;
    /* a face without a bent edge of its own that shares a bent corner (the other half of a quad) belongs to it: else it stayed a
     * hard triangle beside its half */
    for (i = 0; i < o->nFaces; i++)
        for (c = 0; bent[i] && c < o->faces[i].n; c++)
            gBent[rndRoot(g, start[i] + c)] = 1;
    for (i = 0; i < o->nFaces; i++)
        for (c = 0; c < o->faces[i].n; c++)
            if (gBent[rndRoot(g, start[i] + c)])
                bent[i] = 1;
    /* so do the small faces joined to it (the rest of a tree's roots): two kinds side by side made a hard edge */
    for (k = 1; k; ) {
        memset(gBent, 0, (size_t)n);
        for (i = 0; i < o->nFaces; i++)
            for (c = 0; bent[i] && c < o->faces[i].n; c++)
                gBent[rndRoot(w, start[i] + c)] = 1;
        for (k = i = 0; i < o->nFaces; i++)
            for (c = 0; !bent[i] && !rock[i] && area[i] < 1.0f && c < o->faces[i].n; c++)
                if (gBent[rndRoot(w, start[i] + c)])
                    bent[i] = 1, k = 1;
    }
    for (i = 0; i < o->nFaces; i++) {
        const R3DFACE *f = &o->faces[i];
        for (c = 0; c < f->n; c++) {        /* (by the corner's angle: how a face is cut into triangles does not count) */
            const float *p = o->verts[f->idx[c]], *a = o->verts[f->idx[(c + 1) % f->n]], *b = o->verts[f->idx[(c + f->n - 1) % f->n]];
            float u[3], v[3], an, *mw = wide[rndRoot(w, start[i] + c)];
            for (k = 0; k < 3; k++)
                u[k] = a[k] - p[k], v[k] = b[k] - p[k];
            an = sqrtf(dot3(u, u) * dot3(v, v));
            an = an > 1e-12f ? acosf(max(-1.0f, min(1.0f, dot3(u, v) / an))) : 0.0f;
            for (k = 0; k < 3; k++)
                mw[k] += nr[i][k] * an;
        }
    }
    for (i = 0; i < o->nFaces; i++)
        for (c = 0; c < o->faces[i].n; c++) {
            const float *m = wide[rndRoot(w, start[i] + c)];
            float l = sqrtf(dot3(m, m));
            out[start[i] + c] = l > 1e-6f ? m[1] / l - nr[i][1] : 0.0f;
        }
    for (i = 0; i < o->nFaces; i++)     /* (0 none, about 1/8 round, about 3/8 the second kind) */
        for (c = 0; c < o->faces[i].n; c++)
            out[start[i] + c] = (out[start[i] + c] * 0.2f + (bent[i] ? 0.5f : 1.5f)) * 0.25f;
    *nOut = n;
done:
    free(start), free(place), free(next), free(head), free(g), free(nr), free(area), free(rock), free(e), free(bent), free(gBent), free(w), free(wide);
    if (!any) {
        free(out);
        return NULL;
    }
    return out;
}

#else
typedef int nsnow_c_unused;         /* (the Vulkan build: nothing here) */
#endif
