/* the native renderer (RC_NATIVE_RENDER, [Lighting] LampLights): the windows of lived-in houses shine at night and, weaker, in a
 * storm (2026-12-29, the user: "the houses' windows should not be dark but shining, yellowish, as if people were at
 * home"). New code, not in the original game: its windows are dark paint in the walls' pictures.
 *  - Where: rectangles in the wall textures' coordinates, from the mods' materials.ini (windows, windowLights ...,
 *    docs\modding\MATERIALS.en.md) and s_own below for the game's own textures. Numbers only, no picture is stored.
 *  - At the level's start every face with such a texture is cut along the rectangles (each repeat of the texture
 *    again) into small polygons on the wall. All pieces of one window (it may lie on several faces) find each other
 *    by the window's middle in the world, and that place is the window's random seed: so a repeated texture does not
 *    repeat its pattern and the same window is the same in every race. About two thirds are lit, more in one house and
 *    fewer in the next, half of the rest glow dimly from another room; a rare one is a television's blue.
 *  - Drawn once per view after the opaque level, before SSAO and the blended queue (a painted town, windowLights,
 *    after that queue: its picture is in it, so leaves in front of it do not hide its lights): light laid over the wall (screen
 *    blend), depth tested, fogged. No point light, no change of any other pass; by day and with LampLights=0 nothing
 *    is made or drawn. The lamps' own glass is nrfxhlsl.h's (one light per texture there; here one per window).
 * Not drawn: the reflections' passes, and nothing falls on the ground before a window (the point lights' limit).
 * The log: "windows: <level>: ..."; RCCARSRE_GPUTIME=1: "Windows: GPU ..." every 120 views. */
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
#include "modern.h"
#include "material.h"
#include "tex.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "r3d_camera.h"
#include "weather.h"
#include "night.h"
#include "d3d8emu.h"
#include "d8be.h"
#include "drv.h"
#include "rend.h"
#include "nr.h"
#include "nrfx.h"
#include "nveg.h"
#include "nwin.h"
#include "nwinhlsl.h"

#define RELEASE(p, T) do { if (p) { T##_Release(p); (p) = NULL; } } while (0)

#define WR_MAX 40                   /* rectangles of a texture */
#define WT_MAX 128                  /* textures with windows */
#define WV_MAX 600000               /* vertices of a level */
#define SAME 0.06f                  /* the pieces of one window: their middles nearer than this (m) */
#define HOUSE 14.0f                 /* a house's size for its share of lit windows (m) */

ID3DBlob *nvegCompile(const char *src, size_t len, const char *entry, const char *target);  /* nveg.c */
void nvegTimerBegin(void *timer, ID3D11Device *dev, ID3D11DeviceContext *ctx);
void nvegTimerEnd(void *timer, ID3D11DeviceContext *ctx, int items);

/* ---- where the windows are ---- */

typedef struct WRECT {
    float u0, v0, u1, v1;
    unsigned char cols, rows;       /* the glazing bars; many: the grid of its small windows */
    unsigned char many;             /* (windowLights) every cell is a window of its own */
    unsigned char more;             /* (+) belongs to the window before */
} WRECT;

typedef struct WTEX {
    char pat[64];
    int n;
    WRECT r[WR_MAX];
    float lit;                      /* the share of lit windows, 0 .. 1 */
    float gain;                     /* their brightness */
    float glass;                    /* texels darker than this are glass, 1: all */
} WTEX;

static WTEX s_wt[WT_MAX];           /* the mods' */
static int s_nWt;
static int s_gen = 1;               /* (the tables changed: the level's windows are made again) */

/* the game's own textures (Textures.1): the panes' places only */
static const struct { const char *pat, *rects; float lit, gain, glass; } s_ownText[] = {
    {"window", "0.025 0.035 0.98 0.295, 0.07 0.405 0.94 0.59", 0.55f, 1.0f, 0.2f},
    {"doors", "0.065 0.155 0.465 0.435, + 0.065 0.46 0.465 0.94, + 0.54 0.155 0.94 0.435, + 0.54 0.46 0.94 0.94",
     1.0f, 0.9f, 0.3f},
};
static WTEX s_own[sizeof(s_ownText) / sizeof(s_ownText[0])];
static int s_ownRead;

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void defaults(WTEX *t, const char *pat)
{
    memset(t, 0, sizeof(*t));
    strncpy(t->pat, pat, sizeof(t->pat) - 1);
    t->lit = 0.66f, t->gain = 1.0f, t->glass = 1.0f;
}

/* "u0 v0 u1 v1 [cols rows], [+] ..." added to t; 0: not to be read */
static int rects(WTEX *t, const char *s, int many)
{
    while (*s) {
        WRECT r;
        int c = 1, d = 1, k;
        memset(&r, 0, sizeof(r));
        while (*s == ' ' || *s == '\t' || *s == ',')
            s++;
        if (!*s)
            break;
        if (*s == '+')
            r.more = t->n > 0, s++;
        k = sscanf(s, "%f %f %f %f %d %d", &r.u0, &r.v0, &r.u1, &r.v1, &c, &d);
        if ((k != 4 && k != 6) || !(r.u1 > r.u0) || !(r.v1 > r.v0) || r.u0 < 0.0f || r.v0 < 0.0f || r.u1 > 1.0f ||
            r.v1 > 1.0f || c < 1 || d < 1 || c > 250 || d > 250 || t->n >= WR_MAX)
            return 0;
        r.cols = (unsigned char)c, r.rows = (unsigned char)d, r.many = (unsigned char)many;
        t->r[t->n++] = r;
        while (*s && *s != ',')
            s++;
    }
    return 1;
}

void nwinReset(void)
{
    s_nWt = 0;
    s_gen++;
}

int nwinKey(const char *mod, const char *pat, const char *key, const char *val)
{
    WTEX *t;
    if (_strnicmp(key, "window", 6))
        return 0;
    /* (its section's entry: the last one, the file is read from top to bottom) */
    t = s_nWt && !strcmp(s_wt[s_nWt - 1].pat, pat) ? &s_wt[s_nWt - 1] : NULL;
    if (!t) {
        if (s_nWt >= WT_MAX) {
            logMsg("materials: %s: [%s] more than %i textures with windows", mod, pat, WT_MAX);
            return 1;
        }
        t = &s_wt[s_nWt++];
        defaults(t, pat);
    }
    if (!_stricmp(key, "windows") || !_stricmp(key, "windowLights")) {
        if (!rects(t, val, !_stricmp(key, "windowLights")))
            logMsg("materials: %s: [%s] %s=%s: u0 v0 u1 v1 [columns rows] (0 .. 1), commas between, %i at most", mod,
                   pat, key, val, WR_MAX);
    } else if (!_stricmp(key, "windowLit"))
        t->lit = clampf((float)atof(val), 0.0f, 1.0f);
    else if (!_stricmp(key, "windowGain"))
        t->gain = clampf((float)atof(val), 0.0f, 2.0f);
    else if (!_stricmp(key, "windowGlass"))
        t->glass = clampf((float)atof(val), 0.0f, 1.0f);
    else
        return 0;
    return 1;
}

static const WTEX *windowsOf(const TEXTURE *t)
{
    int i;
    if (!s_ownRead) {
        s_ownRead = 1;
        for (i = 0; i < (int)(sizeof(s_own) / sizeof(s_own[0])); i++) {
            defaults(&s_own[i], s_ownText[i].pat);
            rects(&s_own[i], s_ownText[i].rects, 0);
            s_own[i].lit = s_ownText[i].lit, s_own[i].gain = s_ownText[i].gain, s_own[i].glass = s_ownText[i].glass;
        }
    }
    for (i = 0; i < s_nWt; i++)
        if (matGlob(s_wt[i].pat, t->name))
            return &s_wt[i];
    for (i = 0; i < (int)(sizeof(s_own) / sizeof(s_own[0])); i++)
        if (matGlob(s_own[i].pat, t->name))
            return &s_own[i];
    return NULL;
}

/* ---- the level's windows ---- */

typedef struct WVERT {              /* 40 bytes */
    float p[3];
    float l[2];                     /* in the window: 0 .. 1, y down */
    float uv[2];
    unsigned char c[4];             /* its light's colour x strength / 2; a: windowLights' lit share */
    unsigned seed;
    unsigned char k[4];             /* columns, rows, many, the glass's limit (255: no mask) */
} WVERT;

typedef struct WPIECE {             /* a window's part on one triangle */
    float mid[3];                   /* the window's middle */
    int v0, nv;                     /* its vertices (a triangle list) */
    const WTEX *t;
    int many, group;
    unsigned seed;
} WPIECE;

typedef struct WDRAW { TEXTURE *tex; int v0, nv, towns; } WDRAW;

static const R3DOBJ *s_env;
static int s_envGen;
static WVERT *s_v;
static int s_nv, s_capV;
static WPIECE *s_p;
static int s_np, s_capP;
static WDRAW s_draw[WT_MAX * 2];
static int s_nDraw;
static ID3D11Buffer *s_vb;
static int s_full;

static void levelFree(void)
{
    free(s_v), free(s_p);
    s_v = NULL, s_p = NULL;
    s_nv = s_capV = s_np = s_capP = s_nDraw = s_full = 0;
    RELEASE(s_vb, ID3D11Buffer);
}

void nwinLevelGone(const R3DOBJ *env)
{
    if (env && env == s_env) {
        levelFree();
        s_env = NULL;
    }
}

static unsigned hash32(unsigned n)
{
    n ^= n >> 16, n *= 0x7feb352du;
    n ^= n >> 15, n *= 0x846ca68bu;
    return n ^ n >> 16;
}

static float rnd01(unsigned n)
{
    return (float)(hash32(n) >> 8) / 16777216.0f;
}

static void *grow(void *p, int n, int *cap, size_t size)
{
    void *q;
    int c = *cap ? *cap * 2 : 4096;
    if (n <= *cap)
        return p;
    while (c < n)
        c *= 2;
    if (!(q = realloc(p, (size_t)c * size)))
        return NULL;
    *cap = c;
    return q;
}

typedef struct CV { float u, v, b[3]; } CV;     /* a clipped corner: its place and its weights in the triangle */

/* the part of the polygon with s x (axis) <= s x lim */
static int clip(const CV *in, int n, CV *out, int axis, float lim, float s)
{
    int i, k, m = 0;
    for (i = 0; i < n; i++) {
        const CV *a = &in[i], *b = &in[(i + 1) % n];
        float da = s * ((axis ? a->v : a->u) - lim), db = s * ((axis ? b->v : b->u) - lim);
        if (da <= 0.0f)
            out[m++] = *a;
        if ((da < 0.0f && db > 0.0f) || (da > 0.0f && db < 0.0f)) {
            float t = da / (da - db);
            CV *c = &out[m++];
            c->u = a->u + (b->u - a->u) * t, c->v = a->v + (b->v - a->v) * t;
            for (k = 0; k < 3; k++)
                c->b[k] = a->b[k] + (b->b[k] - a->b[k]) * t;
        }
    }
    return m;
}

/* one triangle (world corners w, texture coordinates uv) of a wall with the windows t */
static void triangle(const WTEX *t, const float (*w)[3], const float (*uv)[2])
{
    float du1 = uv[1][0] - uv[0][0], dv1 = uv[1][1] - uv[0][1], du2 = uv[2][0] - uv[0][0], dv2 = uv[2][1] - uv[0][1];
    float det = du1 * dv2 - du2 * dv1, pu[3], pv[3], umin, umax, vmin, vmax;
    int k, r, tu, tv, tu0, tu1, tv0, tv1, first = 0;
    if (fabsf(det) < 1e-9f)
        return;
    for (k = 0; k < 3; k++) {       /* the world's step along u and v */
        float e1 = w[1][k] - w[0][k], e2 = w[2][k] - w[0][k];
        pu[k] = (e1 * dv2 - e2 * dv1) / det;
        pv[k] = (e2 * du1 - e1 * du2) / det;
    }
    umin = fminf(uv[0][0], fminf(uv[1][0], uv[2][0])), umax = fmaxf(uv[0][0], fmaxf(uv[1][0], uv[2][0]));
    vmin = fminf(uv[0][1], fminf(uv[1][1], uv[2][1])), vmax = fmaxf(uv[0][1], fmaxf(uv[1][1], uv[2][1]));
    tu0 = (int)floorf(umin), tu1 = (int)floorf(umax - 1e-5f), tv0 = (int)floorf(vmin), tv1 = (int)floorf(vmax - 1e-5f);
    if ((double)(tu1 - tu0 + 1) * (double)(tv1 - tv0 + 1) > 4096.0)
        return;                     /* (a tiny repeat: no wall) */
    for (tv = tv0; tv <= tv1; tv++)
        for (tu = tu0; tu <= tu1; tu++)
            for (r = 0; r < t->n; r++) {
                const WRECT *q = &t->r[r], *g;
                float u0 = q->u0 + (float)tu, u1 = q->u1 + (float)tu, v0 = q->v0 + (float)tv, v1 = q->v1 + (float)tv, mu, mv;
                CV a[12], b[12];
                WPIECE *p;
                WVERT *o;
                int n = 3, i, j;
                if (!q->more)
                    first = r;
                if (u1 <= umin || u0 >= umax || v1 <= vmin || v0 >= vmax)
                    continue;
                for (k = 0; k < 3; k++) {
                    a[k].u = uv[k][0], a[k].v = uv[k][1];
                    a[k].b[0] = k == 0 ? 1.0f : 0.0f, a[k].b[1] = k == 1 ? 1.0f : 0.0f, a[k].b[2] = k == 2 ? 1.0f : 0.0f;
                }
                n = clip(a, n, b, 0, u1, 1.0f);
                n = n < 3 ? 0 : clip(b, n, a, 0, u0, -1.0f);
                n = n < 3 ? 0 : clip(a, n, b, 1, v1, 1.0f);
                n = n < 3 ? 0 : clip(b, n, a, 1, v0, -1.0f);
                if (n < 3)
                    continue;
                if (s_nv + (n - 2) * 3 > WV_MAX) {
                    s_full = 1;
                    return;
                }
                o = (WVERT *)grow(s_v, s_nv + (n - 2) * 3, &s_capV, sizeof(WVERT));
                p = (WPIECE *)grow(s_p, s_np + 1, &s_capP, sizeof(WPIECE));
                if (o)
                    s_v = o;
                if (p)
                    s_p = p;
                if (!o || !p) {
                    s_full = 1;
                    return;
                }
                p = &s_p[s_np++];
                g = &t->r[first];       /* (the window's middle: its first rectangle's) */
                mu = 0.5f * (g->u0 + g->u1) + (float)tu - uv[0][0], mv = 0.5f * (g->v0 + g->v1) + (float)tv - uv[0][1];
                for (k = 0; k < 3; k++)
                    p->mid[k] = w[0][k] + pu[k] * mu + pv[k] * mv;
                p->v0 = s_nv, p->nv = (n - 2) * 3, p->t = t, p->many = q->many, p->group = -1;
                p->seed = 0;
                for (i = 1; i + 1 < n; i++)
                    for (j = 0; j < 3; j++) {
                        const CV *c = &a[j == 0 ? 0 : j == 1 ? i : i + 1];
                        o = &s_v[s_nv++];
                        memset(o, 0, sizeof(*o));
                        for (k = 0; k < 3; k++)
                            o->p[k] = c->b[0] * w[0][k] + c->b[1] * w[1][k] + c->b[2] * w[2][k];
                        o->l[0] = (c->u - u0) / (u1 - u0), o->l[1] = (c->v - v0) / (v1 - v0);
                        if (pv[1] > 0.0f)       /* (a picture upside down on its wall) */
                            o->l[1] = 1.0f - o->l[1];
                        o->uv[0] = c->u, o->uv[1] = c->v;
                        o->k[0] = q->cols, o->k[1] = q->rows, o->k[2] = q->many;
                        o->k[3] = (unsigned char)(t->glass >= 1.0f ? 255 : (int)(t->glass * 255.0f));
                    }
            }
}

static void scanTree(const R3DOBJ *o, const TEXTURE *tex, const WTEX *t, int depth, void (*seen)(TEXTURE *))
{
    const R3DOBJ *c;
    int fi, i, k, l;
    if (!o || depth > 64)
        return;
    for (fi = 0; fi < o->nFaces && o->faces && o->verts && !(o->flags & 6); fi++) {
        const R3DFACE *f = &o->faces[fi];
        float w[3][3], uv[3][2];
        if (f->n < 3 || !f->tex || !f->idx || !f->uv || !o->uvs)
            continue;
        for (l = 0; l < f->nLayers && (!f->tex[l] || (f->tex[l]->state & 0x10)); l++)
            ;
        if (l == f->nLayers)
            continue;
        if (seen) {
            seen(f->tex[l]);
            continue;
        }
        if (f->tex[l] != tex)
            continue;
        for (i = 1; i + 1 < f->n; i++) {
            for (k = 0; k < 3; k++) {
                int c0 = k == 0 ? 0 : k == 1 ? i : i + 1, ui = f->uv[f->nAll * c0 + l], j;
                const float *v = o->verts[f->idx[c0]], *m = o->world;
                if (ui >= o->nUVs)
                    break;
                for (j = 0; j < 3; j++)
                    w[k][j] = v[0] * m[j] + v[1] * m[4 + j] + v[2] * m[8 + j] + m[12 + j];
                uv[k][0] = o->uvs[ui][0], uv[k][1] = o->uvs[ui][1];
            }
            if (k == 3)
                triangle(t, (const float(*)[3])w, (const float(*)[2])uv);
        }
    }
    if ((c = o->child) != NULL)     /* (the siblings are a ring) */
        do {
            scanTree(c, tex, t, depth + 1, seen);
            c = c->next;
        } while (c && c != o->child);
}

static TEXTURE *s_seen[4096];
static int s_nSeen;

static void seenTex(TEXTURE *t)
{
    int i;
    for (i = s_nSeen - 1; i >= 0; i--)
        if (s_seen[i] == t)
            return;
    if (s_nSeen < (int)(sizeof(s_seen) / sizeof(s_seen[0])))
        s_seen[s_nSeen++] = t;
}

static int pieceCmp(const void *a, const void *b)
{
    float x = s_p[*(const int *)a].mid[0], y = s_p[*(const int *)b].mid[0];
    return x < y ? -1 : x > y;
}

/* the windows' lights: each group of pieces one seed, one colour; counts for the log */
static void lights(int *windows, int *lit, int *dim, int *many)
{
    int *ord = (int *)malloc((size_t)(s_np ? s_np : 1) * sizeof(int)), i, j, k;
    *windows = *lit = *dim = *many = 0;
    if (!ord)
        return;
    for (i = 0; i < s_np; i++)
        ord[i] = i;
    qsort(ord, (size_t)s_np, sizeof(int), pieceCmp);
    for (i = 0; i < s_np; i++) {
        WPIECE *p = &s_p[ord[i]];
        float col[3], s, share;
        unsigned h;
        int isNew = p->group < 0;
        if (isNew) {
            p->group = ord[i];
            /* (the seed: the middle in 10 cm steps of the first piece found, handed on to the others) */
            h = hash32((unsigned)(int)floorf(p->mid[0] * 10.0f) * 73856093u ^
                       (unsigned)(int)floorf(p->mid[1] * 10.0f) * 19349663u ^
                       (unsigned)(int)floorf(p->mid[2] * 10.0f) * 83492791u);
            p->seed = h;
            for (j = i + 1; j < s_np && s_p[ord[j]].mid[0] - p->mid[0] < SAME; j++) {
                WPIECE *q = &s_p[ord[j]];
                if (q->group < 0 && fabsf(q->mid[1] - p->mid[1]) < SAME && fabsf(q->mid[2] - p->mid[2]) < SAME)
                    q->group = p->group, q->seed = h;
            }
        }
        h = p->seed;
        /* (the house: more people at home here, fewer there) */
        share = p->t->lit + 0.3f * (rnd01((unsigned)(int)floorf(p->mid[0] / HOUSE) * 2654435761u ^
                                          (unsigned)(int)floorf(p->mid[2] / HOUSE) * 40503u) - 0.5f) *
                                (p->t->lit < 1.0f ? 1.0f : 0.0f);
        col[0] = col[1] = col[2] = 0.0f;
        if (p->many)
            col[0] = col[1] = col[2] = p->t->gain;
        else {
            float warm = rnd01(h + 11);
            if (rnd01(h + 10) < share) {
                s = (0.6f + 0.55f * rnd01(h + 12)) * p->t->gain;
                *lit += isNew;
            } else if (rnd01(h + 13) < 0.5f) {
                s = 0.13f * p->t->gain;
                *dim += isNew;
            } else
                s = 0.0f;
            if (s > 0.3f && rnd01(h + 14) < 0.04f)      /* (a television) */
                col[0] = 0.3f * s, col[1] = 0.42f * s, col[2] = 0.75f * s;
            else
                col[0] = s, col[1] = (0.6f + 0.17f * warm) * s, col[2] = (0.17f + 0.23f * warm) * s;
        }
        *(p->many ? many : windows) += isNew;
        for (j = 0; j < p->nv; j++) {
            WVERT *v = &s_v[p->v0 + j];
            for (k = 0; k < 3; k++)
                v->c[k] = (unsigned char)(clampf(col[k] * 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
            v->c[3] = (unsigned char)(clampf(share, 0.0f, 1.0f) * 255.0f + 0.5f);
            v->seed = h;
        }
    }
    free(ord);
}

static void levelMake(void)
{
    int i, windows, lit, dim, many;
    MATDEF md;
    matFind("window", 0, &md);      /* (reads the mods' materials.ini when it is not read yet) */
    levelFree();
    s_env = g_scene->env;
    s_envGen = s_gen;
    s_nSeen = 0;
    scanTree(s_env, NULL, NULL, 0, seenTex);
    for (i = 0; i < s_nSeen && s_nDraw < (int)(sizeof(s_draw) / sizeof(s_draw[0])); i++) {
        const WTEX *t = windowsOf(s_seen[i]);
        int v0 = s_nv;
        if (!t || !t->n)
            continue;
        scanTree(s_env, s_seen[i], t, 0, NULL);
        if (s_nv > v0) {
            s_draw[s_nDraw].tex = s_seen[i];
            s_draw[s_nDraw].v0 = v0;
            s_draw[s_nDraw].towns = t->r[0].many;
            s_draw[s_nDraw++].nv = s_nv - v0;
        }
    }
    lights(&windows, &lit, &dim, &many);
    logMsg("windows: %s: %i window(s), %i lit, %i dim, %i painted part(s) of a town, %i texture(s), %i vertices%s",
           g_scene->name, windows, lit, dim, many, s_nDraw, s_nv, s_full ? " (full: the rest stays dark)" : "");
    free(s_p);
    s_p = NULL;
    s_np = s_capP = 0;
}

/* ---- Direct3D ---- */

typedef struct CBWIN {              /* nwinhlsl.h CbWin (b13) */
    float vp[16], eye[4], fogC[4], fogP[4], viewZ[4];
} CBWIN;

static ID3D11Device *s_dev;
static int s_state;                 /* 0 not made, 1 made, -1 failed */
static ID3D11VertexShader *s_vs;
static ID3D11PixelShader *s_ps;
static ID3D11InputLayout *s_il;
static ID3D11Buffer *s_cb;
static ID3D11RasterizerState *s_rs[2];          /* culled as the level: ndrv3d.c objDrawNow, D3DCULL_CW; [1] no culling */
static ID3D11DepthStencilState *s_ds;
static ID3D11BlendState *s_bs;
static ID3D11SamplerState *s_smp;

static int d3dMake(ID3D11Device *dev)
{
    static const D3D11_INPUT_ELEMENT_DESC el[6] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"LOCAL", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXUV", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"SEED", 0, DXGI_FORMAT_R32_UINT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"KIND", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    ID3DBlob *vb, *pb;
    D3D11_BUFFER_DESC bd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_BLEND_DESC bl;
    D3D11_SAMPLER_DESC sm;
    int k, ok = 1;
    if (s_dev != dev) {
        RELEASE(s_vs, ID3D11VertexShader);
        RELEASE(s_ps, ID3D11PixelShader);
        RELEASE(s_il, ID3D11InputLayout);
        RELEASE(s_cb, ID3D11Buffer);
        RELEASE(s_rs[0], ID3D11RasterizerState);
        RELEASE(s_rs[1], ID3D11RasterizerState);
        RELEASE(s_ds, ID3D11DepthStencilState);
        RELEASE(s_bs, ID3D11BlendState);
        RELEASE(s_smp, ID3D11SamplerState);
        RELEASE(s_vb, ID3D11Buffer);
        s_state = 0;
    }
    s_dev = dev;
    if (s_state)
        return s_state > 0;
    s_state = -1;
    vb = nvegCompile(s_winHlsl, sizeof(s_winHlsl) - 1, "vsWin", "vs_5_0");
    pb = nvegCompile(s_winHlsl, sizeof(s_winHlsl) - 1, "psWin", "ps_5_0");
    if (vb && pb) {
        ok &= SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vb),
                                                        ID3D10Blob_GetBufferSize(vb), NULL, &s_vs));
        ok &= SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(pb),
                                                       ID3D10Blob_GetBufferSize(pb), NULL, &s_ps));
        ok &= SUCCEEDED(ID3D11Device_CreateInputLayout(dev, el, 6, ID3D10Blob_GetBufferPointer(vb),
                                                       ID3D10Blob_GetBufferSize(vb), &s_il));
    } else
        ok = 0;
    if (vb)
        ID3D10Blob_Release(vb);
    if (pb)
        ID3D10Blob_Release(pb);
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(CBWIN);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok &= SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &s_cb));
    for (k = 0; k < 2; k++) {
        memset(&rd, 0, sizeof(rd));
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = k ? D3D11_CULL_NONE : D3D11_CULL_FRONT;       /* (nrd3d11.c rasterState) */
        rd.DepthClipEnable = TRUE;
        rd.MultisampleEnable = TRUE;
        ok &= SUCCEEDED(ID3D11Device_CreateRasterizerState(dev, &rd, &s_rs[k]));
    }
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    ok &= SUCCEEDED(ID3D11Device_CreateDepthStencilState(dev, &dd, &s_ds));
    memset(&bl, 0, sizeof(bl));
    bl.RenderTarget[0].BlendEnable = TRUE;      /* (screen: light over light never clips) */
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_COLOR;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN |
                                               D3D11_COLOR_WRITE_ENABLE_BLUE;   /* (SSAO keeps its weights in alpha) */
    ok &= SUCCEEDED(ID3D11Device_CreateBlendState(dev, &bl, &s_bs));
    memset(&sm, 0, sizeof(sm));
    sm.Filter = D3D11_FILTER_ANISOTROPIC;
    sm.MaxAnisotropy = 4;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sm.MaxLOD = D3D11_FLOAT32_MAX;
    ok &= SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sm, &s_smp));
    if (!ok) {
        logMsg("windows: the Direct3D 11 objects could not be made: the windows stay dark");
        return 0;
    }
    s_state = 1;
    return 1;
}

void nwinWarm(struct ID3D11Device *dev)
{
    d3dMake((ID3D11Device *)dev);
}

static int buffer(void)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA sd;
    if (s_vb)
        return 1;
    if (!s_v || !s_nv)
        return 0;
    memset(&bd, 0, sizeof(bd));
    memset(&sd, 0, sizeof(sd));
    bd.ByteWidth = (UINT)((size_t)s_nv * sizeof(WVERT));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    sd.pSysMem = s_v;
    return SUCCEEDED(ID3D11Device_CreateBuffer(s_dev, &bd, &sd, &s_vb));
}

/* the strength now: the night 1, a storm (its lamps are on, no moon) weaker, any other weather and the day none */
static float strength(void)
{
    return weatherNight() ? 1.0f : nightOn() ? 0.45f : 0.0f;
}

void nwinView(R3D_CAMERA *cam, int towns)
{
    static struct { const char *name; char room[1024]; } gt[2] = {{"Windows (vertices)", {0}}, {"Windows of the towns (vertices)", {0}}};
    NRVEGENV env;
    ID3D11DeviceContext *ctx;
    CBWIN cb;
    float view[16], proj[16], s;
    UINT stride = sizeof(WVERT), offset = 0;
    int r, c, k, i, n = 0;
    (void)cam;
    if (!g_modern.lampLights || !g_scene || !g_scene->env || g_d8.offTarget || g_d8.shPass || (s = strength()) <= 0.0f)
        return;
    if (g_scene->env != s_env || s_envGen != s_gen)
        levelMake();
    for (i = 0; i < s_nDraw; i++)
        n += s_draw[i].towns == towns ? s_draw[i].nv : 0;
    if (!n || !nrVegEnv(&env) || !d3dMake(env.dev) || !buffer())
        return;
    ctx = env.ctx;
    nrGetCamera(view, proj);
    memset(&cb, 0, sizeof(cb));
    for (r = 0; r < 4; r++)         /* view x projection (row vectors) */
        for (c = 0; c < 4; c++)
            for (k = 0; k < 4; k++)
                cb.vp[r * 4 + c] += view[r * 4 + k] * proj[k * 4 + c];
    for (k = 0; k < 3; k++)         /* the eye: -T R^T */
        cb.eye[k] = -(view[12] * view[k * 4] + view[13] * view[k * 4 + 1] + view[14] * view[k * 4 + 2]);
    cb.eye[3] = 2.0f * s;           /* (the vertices keep half the strength) */
    if (drvGetFog() && g_nrPass.fogMode) {
        cb.fogC[3] = (float)(g_nrPass.fogMode <= 3 ? g_nrPass.fogMode : 3);
        cb.fogP[0] = g_nrPass.fogStart, cb.fogP[1] = g_nrPass.fogEnd, cb.fogP[2] = g_nrPass.fogDensity;
    }
    cb.viewZ[0] = view[2], cb.viewZ[1] = view[6], cb.viewZ[2] = view[10], cb.viewZ[3] = view[14];
    nvegTimerBegin(&gt[towns], env.dev, ctx);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)s_cb, 0, NULL, &cb, 0, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, s_il);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &s_vb, &stride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, s_vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, s_ps, NULL, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 13, 1, &s_cb);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 13, 1, &s_cb);
    ID3D11DeviceContext_PSSetSamplers(ctx, 11, 1, &s_smp);
    ID3D11DeviceContext_RSSetState(ctx, s_rs[rendFlag(RENDS_CULL) ? 0 : 1]);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, s_ds, 0);
    ID3D11DeviceContext_OMSetBlendState(ctx, s_bs, NULL, 0xffffffffu);
    for (i = 0; i < s_nDraw; i++) {
        ID3D11ShaderResourceView *srv = s_draw[i].towns == towns ? nrTexView(drvTexHw(s_draw[i].tex)) : NULL;
        if (!srv)
            continue;
        ID3D11DeviceContext_PSSetShaderResources(ctx, 42, 1, &srv);
        ID3D11DeviceContext_Draw(ctx, (UINT)s_draw[i].nv, (UINT)s_draw[i].v0);
    }
    {
        ID3D11ShaderResourceView *none = NULL;
        ID3D11DeviceContext_PSSetShaderResources(ctx, 42, 1, &none);
    }
    nvegTimerEnd(&gt[towns], ctx, n);
    nrVegDone();
}

#else
typedef int nwin_c_unused;          /* (the Vulkan build: nothing here) */
#endif
