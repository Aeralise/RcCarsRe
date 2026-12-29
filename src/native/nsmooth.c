/* the native renderer (RC_NATIVE_RENDER): SmoothGeometry (RcCarsRe.ini [Graphics], default 0; not in the original): the wheels round
 * instead of polygons, tyres and rims. Bodies and props stay.
 *
 * A wheel's model is a turned body: coarse rings of vertices round the axle (10 .. 24 sides, the far models 8) with strips
 * and discs between them; the rim's lip and barrel are such strips, the spokes and nuts only painted on the discs. When
 * a wheel's vertex buffer is made (ndrv3d.c objUpdate) its faces are cut into N x N smaller triangles; every ring gets
 * one radius (rings below; the models' are uneven, up to 7 %) and every new point the radius interpolated between its
 * corners' rings, so the rings become true circles and the profile across them stays the model's. A point's place
 * depends only on where it lies between the corners of its edge, so tyre and rim stay closed. Rings inside 0.28 of
 * the radius (a modelled hub nut) and anything not on a ring stay.
 *
 * The texture: a face's coordinates either stay with the point (a lip painted as a polygon along the model's edges, the
 * buggy's: the painted line becomes round as well; the disc's inner part with spokes and nut does not move) or follow its
 * place (a lip painted as a true circle, the others': the picture stays, the polygon that cut it off goes). Which one is
 * measured per strip in the texture itself: where the picture changes less along the way, on the chord or on the arc
 * (bandModes).
 *
 * The tyre's cross-section (section, ontoCrown below): balloon and rounded tyres get one convex curve, an inflated tyre's
 * crown: every point of the outer part goes along its ray from the section's middle onto it. A narrow tyre with a flat
 * tread (tread at least 0.6 of the width, half the width under 0.45 of the radius: the buggy's) keeps the model's.
 * The model's width and greatest radius stay.
 * The shadow's casters, the reflections and every pass draw the same buffer, so they match; the physics does not
 * read it.
 *
 * A wheel: an object named WHEEL_* (0x573324, 0x573510, 0x573524: the names carpose.c looks up; the added cars have
 * them too). A tyre face: a texture layer with texdepth.c's tyre names or *_trs* (the PS2 cars' ps2half_trs,
 * ps2super_trs); in all these wheels the rim is on the same texture. The axle: the local axis (z in the game's wheels)
 * round which the tyre's outer vertices lie at one radius within 4 %; none: the wheel stays as it is. */
#ifdef RC_NATIVE_RENDER
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "r3dobj.h"
#include "tex.h"
#include "plat.h"
#include "modern.h"
#include "nsmooth.h"

#define MAX_CUT 6
#define STEP_DEG 7.5                /* the largest angle one piece of the rolling surface spans */

static int ciHas(const char *s, const char *what)
{
    size_t n = strlen(what);
    for (; *s; s++)
        if (!_strnicmp(s, what, n))
            return 1;
    return 0;
}

static int wheelName(const char *s)
{
    return (ciHas(s, "tire") || ciHas(s, "tyre") || ciHas(s, "shina") || ciHas(s, "whell") || ciHas(s, "wheel") ||
            ciHas(s, "koleso") || ciHas(s, "_trs")) && !ciHas(s, "_shd") && _strnicmp(s, "upgr_", 5);
}

static int tyreTex(const TEXTURE *t)
{
    return t && wheelName(t->name);
}

static int tyreFace(const R3DFACE *f)
{
    int l;
    for (l = 0; l < f->nLayers; l++)
        if (tyreTex(f->tex[l]))
            return 1;
    return 0;
}

static float radius(const float *v, const NSMOOTH *s)
{
    float a = v[s->u] - s->c[0], b = v[s->v] - s->c[1];
    return (float)sqrt((double)a * a + (double)b * b);
}

/* the tyre's axle along local axis ax: the middle of its vertices' box, the largest radius; 1 when the vertices near
 * that radius go all round it (every sixth of the circle has one) and lie at one radius within 4 % */
static int axleTry(const R3DOBJ *o, int ax, NSMOOTH *s, float *spread)
{
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f}, rMax = 0.0f, rLow = 1e30f;
    int i, c, k, n = 0, sector = 0;
    s->ax = ax, s->u = (ax + 1) % 3, s->v = (ax + 2) % 3;
    for (i = 0; i < o->nFaces; i++) {
        if (!tyreFace(&o->faces[i]))
            continue;
        for (c = 0; c < o->faces[i].n; c++) {
            const float *v = o->verts[o->faces[i].idx[c]];
            for (k = 0; k < 2; k++) {
                float x = v[k ? s->v : s->u];
                lo[k] = x < lo[k] ? x : lo[k], hi[k] = x > hi[k] ? x : hi[k];
            }
        }
    }
    if (hi[0] - lo[0] < 1e-4f || hi[1] - lo[1] < 1e-4f)
        return 0;
    /* the axle is the object's own origin when the box says so too (the wheel spins round it) */
    for (k = 0; k < 2; k++) {
        s->c[k] = (lo[k] + hi[k]) * 0.5f;
        if (fabs(s->c[k]) < 0.06f * (hi[k] - lo[k]))
            s->c[k] = 0.0f;
    }
    for (i = 0; i < o->nFaces; i++)
        if (tyreFace(&o->faces[i]))
            for (c = 0; c < o->faces[i].n; c++) {
                float r = radius(o->verts[o->faces[i].idx[c]], s);
                rMax = r > rMax ? r : rMax;
            }
    for (i = 0; i < o->nFaces; i++)
        if (tyreFace(&o->faces[i]))
            for (c = 0; c < o->faces[i].n; c++) {
                const float *v = o->verts[o->faces[i].idx[c]];
                float r = radius(v, s);
                if (r < rMax * 0.9f)
                    continue;
                k = (int)((atan2(v[s->v] - s->c[1], v[s->u] - s->c[0]) + 3.14159265358979) * 0.95492965855137);
                sector |= 1 << (k < 0 ? 0 : k > 5 ? 5 : k);
                n++;
                /* (the tread's shoulders lie a little lower: the spread is taken from the nearest 4 %) */
                if (r > rMax * 0.96f && r < rLow)
                    rLow = r;
            }
    s->rOut = rMax;
    *spread = n ? (hi[0] - lo[0]) / (hi[1] - lo[1]) : 0.0f;
    /* a wheel's box is square across its axle (an 8 .. 16 sided ring: within 8 %) */
    return n >= 6 && sector == 63 && *spread > 0.92f && *spread < 1.087f;
}

/* ---- the rings ---- */

#define CENTRE NSMOOTH_RINGS        /* (a vertex on the axle: a disc's middle) */

/* the ring a vertex lies on, CENTRE, or -1 */
static int ringOf(const NSMOOTH *s, const float *v)
{
    float x = v[s->ax], r = radius(v, s), best = s->rOut * 0.045f;
    int i, at = -1;
    if (r < s->rOut * 0.02f)
        return CENTRE;
    for (i = 0; i < s->rings; i++) {
        float d = (float)fabs(x - s->ring[i].x) + (float)fabs(r - s->ring[i].r);
        if (d < best)
            best = d, at = i;
    }
    return at;
}

/* the wheel's rings: vertices at one place along the axle and one radius, all round it; to: the radius they all get, the
 * mean one (the tread's: the greatest, so the wheel's radius stays) */
static void ringsFind(const R3DOBJ *o, NSMOOTH *s)
{
    struct { double sum; float top; int n, sector; } q[NSMOOTH_RINGS];
    int i, k, n = 0;
    s->rings = 0;
    memset(q, 0, sizeof(q));
    for (i = 0; i < o->nVerts; i++) {
        const float *v = o->verts[i];
        float r = radius(v, s);
        int a = ringOf(s, v);
        if (a == CENTRE || r < s->rOut * 0.28f || r > s->rOut * 1.001f)
            continue;
        if (a < 0) {
            if (s->rings >= NSMOOTH_RINGS)
                continue;
            a = s->rings++;
            s->ring[a].x = v[s->ax], s->ring[a].r = r;
        }
        k = (int)((atan2(v[s->v] - s->c[1], v[s->u] - s->c[0]) + 3.14159265358979) * 0.95492965855137);
        q[a].sector |= 1 << (k < 0 ? 0 : k > 5 ? 5 : k);
        q[a].sum += r, q[a].n++;
        q[a].top = r > q[a].top ? r : q[a].top;
    }
    for (i = 0; i < s->rings; i++) {        /* (six vertices at least, none of the six parts empty) */
        if (q[i].n < 6 || q[i].sector != 63)
            continue;
        s->ring[n] = s->ring[i];
        s->ring[n].to = (float)(q[i].sum / q[i].n);
        if (s->ring[n].to > s->rOut * 0.96f)
            s->ring[n].to = q[i].top;
        n++;
    }
    s->rings = n;
}

/* ---- the texture's say: the wheels' textures' brightness, kept when they are loaded (ndrv.c texUpload) ---- */

typedef struct WHTEX {
    char name[64];
    int w, h;
    unsigned char *lum;
} WHTEX;

#define WHTEX_MAX 64                /* (three cars and the mods' own) */
static WHTEX s_whTex[WHTEX_MAX];

void nsmoothTexUpload(const char *name, const unsigned char *bgra, int width, int height)
{
    int i, at = -1;
    size_t k, n = (size_t)width * (size_t)height;
    if (!g_modern.smoothGeometry || !name || !bgra || width < 8 || height < 8 || !wheelName(name))
        return;
    for (i = 0; i < WHTEX_MAX; i++) {
        if (s_whTex[i].lum && !_stricmp(s_whTex[i].name, name)) {
            at = i;
            break;
        }
        if (at < 0 && !s_whTex[i].lum)
            at = i;
    }
    if (at < 0)
        return;
    free(s_whTex[at].lum);
    s_whTex[at].lum = (unsigned char *)malloc(n);
    if (!s_whTex[at].lum)
        return;
    for (k = 0; k < n; k++)
        s_whTex[at].lum[k] = (unsigned char)((bgra[k * 4] + bgra[k * 4 + 1] * 2 + bgra[k * 4 + 2]) >> 2);
    strncpy(s_whTex[at].name, name, sizeof(s_whTex[at].name) - 1);
    s_whTex[at].w = width, s_whTex[at].h = height;
}

static float lumAt(const WHTEX *t, float u, float v)
{
    float x = (u - (float)floor(u)) * t->w - 0.5f, y = (v - (float)floor(v)) * t->h - 0.5f, fx, fy;
    int x0 = (int)floor(x), y0 = (int)floor(y), x1, y1;
    fx = x - x0, fy = y - y0;
    x1 = (x0 + 1 + t->w) % t->w, y1 = (y0 + 1 + t->h) % t->h, x0 = (x0 + t->w) % t->w, y0 = (y0 + t->h) % t->h;
    return (t->lum[y0 * t->w + x0] * (1 - fx) + t->lum[y0 * t->w + x1] * fx) * (1 - fy) +
           (t->lum[y1 * t->w + x0] * (1 - fx) + t->lum[y1 * t->w + x1] * fx) * fy;
}

/* a triangle's texture coordinates as a function of the place across the axle: d(tu, tv) / d(pu, pv); 0 when it has none */
static int plane(const float p[3][2], const float t[3][2], float m[4])
{
    float ax = p[1][0] - p[0][0], ay = p[1][1] - p[0][1], bx = p[2][0] - p[0][0], by = p[2][1] - p[0][1];
    float det = ax * by - ay * bx, big = (float)(fabs(ax) + fabs(ay) + fabs(bx) + fabs(by));
    int k;
    memset(m, 0, 4 * sizeof(float));
    if (fabs(det) < big * big * 1e-3f)
        return 0;
    for (k = 0; k < 2; k++) {
        float a = t[1][k] - t[0][k], b = t[2][k] - t[0][k];
        m[k * 2] = (a * by - b * ay) / det;
        m[k * 2 + 1] = (b * ax - a * bx) / det;
    }
    return 1;
}

/* how evenly m stretches: the greater scale over the smaller one */
static float stretch(const float m[4])
{
    double a = m[0] * m[0] + m[1] * m[1] + m[2] * m[2] + m[3] * m[3], d = fabs(m[0] * m[3] - m[1] * m[2]);
    double q = sqrt(a * a > 4.0 * d * d ? a * a - 4.0 * d * d : 0.0);
    return d < 1e-9 ? 1e9f : (float)sqrt((a + q) / (a - q > 1e-12 ? a - q : 1e-12));
}

/* per strip or disc (the faces between the same two rings): do the texture coordinates follow the place (1) or stay with
 * the point (0)? Along each of its sides the picture's change on the chord and on the arc, at three heights; the
 * smaller one wins. Not in the tread (outside 0.86 of the radius) nor where the picture is no view along the axle.
 * A far model's wheel has one disc from the axle to the tread (or one face from edge to edge) with tyre and rim painted on it: the picture always stays
 * where it is there, else the painted rim is pulled outwards with the tyre's edge and gets waves (the user 2026-12-29) */
static void bandModes(const R3DOBJ *o, NSMOOTH *s)
{
    char whole[NSMOOTH_RINGS + 1][NSMOOTH_RINGS + 1];
    static const float at[2][3] = {{0.2f, 0.5f, 0.8f}, {0.62f, 0.8f, 0.94f}};
    float cost[NSMOOTH_RINGS + 1][NSMOOTH_RINGS + 1][2];
    int i, k, c, l, n;
    memset(cost, 0, sizeof(cost));
    memset(whole, 0, sizeof(whole));
    memset(s->follow, 0, sizeof(s->follow));
    for (i = 0; i < o->nFaces; i++) {
        const R3DFACE *f = &o->faces[i];
        const WHTEX *t = NULL;
        for (k = 0; k < WHTEX_MAX && f->nLayers > 0 && f->tex[0]; k++)
            if (s_whTex[k].lum && !_stricmp(s_whTex[k].name, f->tex[0]->name))
                t = &s_whTex[k];
        for (k = 1; o->uvs && f->nLayers > 0 && k + 1 < f->n; k++) {
            int id[3], cr[3], lo, hi;
            float p[3][2], uv[3][2], m[4], r0, r1;
            id[0] = 0, id[1] = k, id[2] = k + 1;
            for (c = 0; c < 3; c++) {
                const float *v = o->verts[f->idx[id[c]]];
                int ui = f->uv[f->nAll * id[c]];
                cr[c] = ringOf(s, v);
                if (cr[c] < 0 || ui >= o->nUVs)
                    break;
                p[c][0] = v[s->u] - s->c[0], p[c][1] = v[s->v] - s->c[1];
                uv[c][0] = o->uvs[ui][0], uv[c][1] = o->uvs[ui][1];
            }
            if (c < 3 || !plane(p, uv, m) || stretch(m) > 2.5f)
                continue;
            lo = hi = cr[0];
            for (c = 1; c < 3; c++) {
                float r = cr[c] == CENTRE ? 0.0f : s->ring[cr[c]].to;
                if (r < (lo == CENTRE ? 0.0f : s->ring[lo].to))
                    lo = cr[c];
                if (r > (hi == CENTRE ? 0.0f : s->ring[hi].to))
                    hi = cr[c];
            }
            r0 = lo == CENTRE ? 0.0f : s->ring[lo].to, r1 = hi == CENTRE ? 0.0f : s->ring[hi].to;
            if (r1 > s->rOut * 0.86f && (r0 < s->rOut * 0.5f || (cr[0] == cr[1] && cr[1] == cr[2])))
                whole[lo][hi] = whole[hi][lo] = 1;
            if (!t || r1 > s->rOut * 0.86f || lo == hi)
                continue;
            for (c = 0; c < 3; c++) {
                int d = (c + 1) % 3;
                if (cr[c] != cr[d] || cr[c] == CENTRE)
                    continue;
                for (l = 0; l < 3; l++) {
                    float r = r0 + (r1 - r0) * at[lo == CENTRE][l], sum[2] = {0, 0}, sq[2] = {0, 0};
                    for (n = 0; n <= 12; n++) {
                        float w = n / 12.0f, x = p[c][0] * (1 - w) + p[d][0] * w, y = p[c][1] * (1 - w) + p[d][1] * w;
                        float len = (float)hypot(x, y), end = (float)hypot(p[c][0], p[c][1]);
                        int way;
                        for (way = 0; way < 2; way++) {     /* 0 on the chord, 1 on the arc */
                            float g = r / (way ? len : end), dx = x * g - p[c][0], dy = y * g - p[c][1];
                            float b = lumAt(t, uv[c][0] + m[0] * dx + m[1] * dy, uv[c][1] + m[2] * dx + m[3] * dy);
                            sum[way] += b, sq[way] += b * b;
                        }
                    }
                    for (n = 0; n < 2; n++)
                        cost[lo][hi][n] += sq[n] / 13.0f - (sum[n] / 13.0f) * (sum[n] / 13.0f);
                }
            }
        }
    }
    for (i = 0; i <= NSMOOTH_RINGS; i++)
        for (k = 0; k <= NSMOOTH_RINGS; k++)
            if (whole[i][k]) {
                s->follow[i][k] = 1;
            } else if (cost[i][k][0] > 0.0f || cost[i][k][1] > 0.0f) {
                float a = cost[i][k][0], b = cost[i][k][1];
                /* (a disc full of spokes tells little: when both are near, as the lip round it) */
                if (i == CENTRE && a < b * 1.25f && b < a * 1.25f)
                    for (c = 0; c < NSMOOTH_RINGS; c++)
                        if (cost[k][c][0] > 0.0f || cost[k][c][1] > 0.0f)
                            a = cost[k][c][0], b = cost[k][c][1];
                s->follow[i][k] = s->follow[k][i] = b <= a;
                logLevel(5, "smooth: %s: between radius %.4f and %.4f the picture is %s (change on the chord %.0f, on the arc "
                         "%.0f)\n", o->name, i == CENTRE ? 0.0f : s->ring[i].to, k == CENTRE ? 0.0f : s->ring[k].to,
                         s->follow[i][k] ? "round" : "a polygon", cost[i][k][0], cost[i][k][1]);
            }
}

/* the crown: the cross-section's height at a place along the axle (x -1 .. 1 over the width; 1 in the middle, 0 at the
 * widest places), a mix of a parabola (never flat) and a fourth power curve (upright at the sides): convex all over */
static float crown(const NSMOOTH *s, float x)
{
    x *= x;
    return x >= 1.0f ? 0.0f : s->bend * (1.0f - x) + (1.0f - s->bend) * (float)sqrt(sqrt(1.0 - (double)x * x));
}

/* how far a place (x, y from the section's middle) is to be pushed along its ray to lie on the crown */
static float toCrown(const NSMOOTH *s, float x, float y)
{
    float lo = 0.0f, hi, k;
    int i;
    x = (float)fabs(x);
    if (x < 1e-6f && y < 1e-6f)
        return 1.0f;
    hi = 1.5f / (x > y ? x : y);
    for (i = 0; i < 24; i++) {
        k = (lo + hi) * 0.5f;
        if (x * k < 1.0f && y * k < crown(s, x * k))
            lo = k;
        else
            hi = k;
    }
    return lo;
}

/* The tyre's one cross-section: the width and the greatest radius are the model's; the widest place is where the model's
 * side wall is widest, kept within 0.65 .. 0.8 of the radius (0.76 for a balloon tyre); the bend is the one that lies nearest to the model's
 * shoulders. 0: the model's own cross-section stays (a narrow tyre with a flat tread) */
static int section(const R3DOBJ *o, NSMOOTH *s)
{
    float lo = 1e30f, hi = -1e30f, tl = 1e30f, th = -1e30f, wide = 0.0f, low = 1e30f, best = 1e30f, b, top;
    int i, c, shoulders = 0;
    for (i = 0; i < o->nFaces; i++)
        for (c = 0; tyreFace(&o->faces[i]) && c < o->faces[i].n; c++) {
            const float *v = o->verts[o->faces[i].idx[c]];
            if (radius(v, s) > s->rOut * 0.6f) {
                lo = v[s->ax] < lo ? v[s->ax] : lo;
                hi = v[s->ax] > hi ? v[s->ax] : hi;
            }
            if (radius(v, s) > s->rOut * 0.97f) {
                tl = v[s->ax] < tl ? v[s->ax] : tl;
                th = v[s->ax] > th ? v[s->ax] : th;
            }
        }
    s->mid = (lo + hi) * 0.5f, s->half = (hi - lo) * 0.5f;
    if (s->half < s->rOut * 0.05f || (th - tl > s->half * 1.2f && s->half < s->rOut * 0.45f))
        return 0;
    for (i = 0; i < o->nFaces; i++)
        for (c = 0; tyreFace(&o->faces[i]) && c < o->faces[i].n; c++) {
            const float *v = o->verts[o->faces[i].idx[c]];
            float r = radius(v, s);
            if (fabs(v[s->ax] - s->mid) > s->half * 0.96f && r > wide)
                wide = r;
            if (fabs(v[s->ax] - s->mid) > s->half * 0.8f && r > s->rOut * 0.3f && r < low)
                low = r;
        }
    top = s->rOut * (low < s->rOut * 0.55f ? 0.76f : 0.8f);     /* (a balloon tyre: its side wall reaches far in) */
    s->rWide = wide < s->rOut * 0.65f ? s->rOut * 0.65f : wide > top ? top : wide;
    s->bend = 0.25f;
    for (b = 0.15f; b < 0.56f; b += 0.05f) {
        NSMOOTH t = *s;
        float sum = 0.0f;
        t.bend = b;
        for (i = 0; i < o->nFaces; i++)
            for (c = 0; tyreFace(&o->faces[i]) && c < o->faces[i].n; c++) {
                const float *v = o->verts[o->faces[i].idx[c]];
                float x = (v[s->ax] - s->mid) / s->half, y = (radius(v, s) - s->rWide) / (s->rOut - s->rWide), k;
                if (y < 0.2f || fabs(x) < 0.3f || fabs(x) > 0.95f)
                    continue;
                k = toCrown(&t, x, y) - 1.0f;
                sum += k * k;
                shoulders++;
            }
        if (shoulders && sum < best)
            best = sum, s->bend = b;
    }
    /* (full, inflated: a balloon tyre's shoulders about 14 % of the section's height lower than its middle) */
    b = low < s->rOut * 0.55f ? 0.4f : 0.25f;
    if (s->bend < b)
        s->bend = b;
    return 1;
}

/* a vertex onto the crown: its place depends on nothing but where it is, so neighbouring faces stay closed. Below the
 * widest place (the side wall, the rim) the push fades out; there the normal turns back to the model's */
static void ontoCrown(const NSMOOTH *s, float *d, int normal)
{
    float x = (d[s->ax] - s->mid) / s->half, r = radius(d, s), h = s->rOut - s->rWide, y = (r - s->rWide) / h;
    float ax = (float)fabs(x), fade, k, nx, nr, q0, q1, y0 = y < 0.0f ? 0.0f : y, t, old;
    if (r < 1e-6f || y <= -1.0f)
        return;
    q0 = (d[s->u] - s->c[0]) / r, q1 = (d[s->v] - s->c[1]) / r;
    fade = ((ax > y0 ? ax : y0) - 0.55f) / 0.2f;    /* (nothing inside the tyre, a dished rim) */
    fade = fade < 0.0f ? 0.0f : fade > 1.0f ? 1.0f : fade;
    t = y < 0.0f ? 1.0f + y : 1.0f;
    k = toCrown(s, x, y0);
    if (y < 0.0f)
        fade *= t * t * (ax > 0.94f ? 1.0f : ax > 0.84f ? (ax - 0.84f) * 10.0f : 0.0f);
    k = 1.0f + (k - 1.0f) * fade;
    d[s->ax] = s->mid + x * k * s->half;
    if (y > 0.0f) {
        r = s->rWide + y * k * h;
        d[s->u] = s->c[0] + q0 * r;
        d[s->v] = s->c[1] + q1 * r;
    }
    if (!normal || fade <= 0.0f)
        return;
    /* the curve's normal: along the axle and outwards */
    x *= k, ax = (float)fabs(x);
    if (ax > 0.9995f || y0 <= 0.0f) {
        nx = x < 0.0f ? -1.0f : 1.0f, nr = 0.0f;
    } else {
        double q = 1.0 - (double)x * x * x * x;
        nx = (float)((2.0 * s->bend * x + (1.0 - s->bend) * (double)x * x * x / pow(q, 0.75)) / s->half);
        nr = 1.0f / h;
        old = (float)hypot(nx, nr);
        nx /= old, nr /= old;
    }
    old = d[3 + s->ax] * nx + (d[3 + s->u] * q0 + d[3 + s->v] * q1) * nr;
    if (old < 0.0f)                     /* (a face that looks inwards keeps doing so) */
        nx = -nx, nr = -nr;
    if (y < 0.0f && fabs(old) < 0.6f)
        return;
    d[3 + s->ax] += (nx - d[3 + s->ax]) * fade;
    d[3 + s->u] += (nr * q0 - d[3 + s->u]) * fade;
    d[3 + s->v] += (nr * q1 - d[3 + s->v]) * fade;
}

/* a face to be cut: the tyre's, and any whose corners all lie on rings or on the axle */
int nsmoothFace(const NSMOOTH *s, const R3DOBJ *o, const R3DFACE *f)
{
    int c;
    if (s->cut < 2 || f->n < 3)
        return 0;
    for (c = 0; !tyreFace(f) && c < f->n; c++)
        if (ringOf(s, o->verts[f->idx[c]]) < 0)
            return 0;
    return 1;
}

/* (test aid RCCARSRE_TYREDUMP=<file>: every wheel's tyre as text, the model's corners (m) and the finished vertices (n):
 * the place along the axle, the radius, the angle, the normal along the axle and outwards) */
static void dump(const NSMOOTH *s, const R3DOBJ *o)
{
    char path[260];
    FILE *f;
    int i, c, k, nv, nt;
    if (!platGetEnv("RCCARSRE_TYREDUMP", path, sizeof(path)) || !path[0] || (f = fopen(path, "a")) == NULL)
        return;
    fprintf(f, "w %s %i\n", o->name, o->nFaces);
    for (i = 0; i < o->nFaces; i++) {           /* (every face as it is: f, then c place, texture coordinates) */
        const R3DFACE *q = &o->faces[i];
        fprintf(f, "f %i %s %i\n", q->n, q->nLayers > 0 && q->tex[0] ? q->tex[0]->name : "-", q->nLayers);
        for (c = 0; c < q->n; c++) {
            const float *v = o->verts[q->idx[c]];
            int ui = q->nLayers > 0 && o->uvs ? q->uv[q->nAll * c] : 0;
            fprintf(f, "c %i %.5f %.5f %.5f %.5f %.5f\n", q->idx[c], v[s->ax], v[s->u] - s->c[0], v[s->v] - s->c[1],
                    o->uvs && ui < o->nUVs ? o->uvs[ui][0] : 0.0f, o->uvs && ui < o->nUVs ? o->uvs[ui][1] : 0.0f);
        }
    }
    for (i = 0; i < o->nFaces; i++) {
        const R3DFACE *q = &o->faces[i];
        float in[64][7], *out;
        unsigned *idx;
        if (!nsmoothFace(s, o, q) || q->n > 64)
            continue;
        memset(in, 0, sizeof(in));
        for (c = 0; c < q->n; c++) {
            memcpy(in[c], o->verts[q->idx[c]], 12);
            fprintf(f, "m %.5f %.5f %.4f\n", in[c][s->ax], radius(in[c], s),
                    atan2(in[c][s->v] - s->c[1], in[c][s->u] - s->c[0]));
        }
        nsmoothCount(s, q->n, &nv, &nt);
        out = (float *)malloc((size_t)nv * 28);
        idx = (unsigned *)malloc((size_t)nt * 12);
        nv = out && idx ? nsmoothFill(s, (const unsigned char *)in, q->n, 28, 1, (unsigned char *)out, idx, 0) : 0;
        for (k = 0; k < nv; k++) {
            const float *v = out + k * 7;
            float r = radius(v, s);
            fprintf(f, "n %.5f %.5f %.4f %.3f %.3f\n", v[s->ax], r, atan2(v[s->v] - s->c[1], v[s->u] - s->c[0]), v[3 + s->ax],
                    r > 1e-6f ? (v[3 + s->u] * (v[s->u] - s->c[0]) + v[3 + s->v] * (v[s->v] - s->c[1])) / r : 0.0f);
        }
        free(out);
        free(idx);
    }
    fclose(f);
}

int nsmoothWheel(const R3DOBJ *o, NSMOOTH *s)
{
    float spread, span = 0.0f;
    int i, c, ax, faces = 0, tris;
    memset(s, 0, sizeof(*s));
    if (!g_modern.smoothGeometry || _strnicmp(o->name, "WHEEL_", 6) || !o->verts || !o->faces)
        return 0;
    for (i = 0; i < o->nFaces; i++)
        faces += tyreFace(&o->faces[i]);
    if (!faces) {
        logLevel(5, "smooth: %s: no tyre texture (%s ...), left as it is\n", o->name,
                 o->nFaces > 0 && o->faces[0].nLayers > 0 && o->faces[0].tex[0] ? o->faces[0].tex[0]->name : "none");
        return 0;
    }
    for (ax = 2; ax >= 0; ax--)     /* (z first: the game's wheels) */
        if (axleTry(o, ax, s, &spread))
            break;
    if (ax < 0) {
        logMsg("smooth: %s: no axle found, left as it is", o->name);
        return 0;
    }
    ringsFind(o, s);
    bandModes(o, s);
    /* the cut: by the largest angle an edge of the rolling surface spans */
    for (i = 0; i < o->nFaces; i++) {
        const R3DFACE *f = &o->faces[i];
        for (c = 0; c < f->n; c++) {
            const float *a = o->verts[f->idx[c]], *b = o->verts[f->idx[(c + 1) % f->n]];
            double d;
            if (ringOf(s, a) != ringOf(s, b) || radius(a, s) < s->rOut * 0.28f)
                continue;       /* (a side of a ring) */
            d = fabs(atan2(a[s->v] - s->c[1], a[s->u] - s->c[0]) - atan2(b[s->v] - s->c[1], b[s->u] - s->c[0]));
            if (d > 3.14159265358979)
                d = 6.28318530717959 - d;
            d *= 57.29577951308232;
            if (d < 80.0 && d > span)
                span = (float)d;
        }
    }
    s->crown = section(o, s);
    s->cut = (int)ceil(span / STEP_DEG - 0.01);
    if (s->crown && s->cut < MAX_CUT && faces > 60)
        s->cut = MAX_CUT;           /* (the near models: the crown and the shoulders) */
    if (s->cut > MAX_CUT)
        s->cut = MAX_CUT;
    if (s->cut < 2)
        return 0;                   /* (round enough) */
    for (i = 0, tris = 0; i < o->nFaces; i++)
        tris += nsmoothFace(s, o, &o->faces[i]) ? o->faces[i].n - 2 : 0;
    logLevel(5, "smooth: %s: %i faces, axis %c, radius %.4f, %i rings, a side %.1f degrees cut in %i: %i triangles become "
             "%i; %s, half width %.4f, widest at %.4f, bend %.2f\n", o->name, o->nFaces, "xyz"[ax], s->rOut, s->rings, span,
             s->cut, tris, tris * s->cut * s->cut, s->crown ? "crown" : "the model's own section", s->half, s->rWide,
             s->bend);
    dump(s, o);
    return 1;
}

void nsmoothCount(const NSMOOTH *s, int corners, int *verts, int *tris)
{
    *verts = (corners - 2) * (s->cut + 1) * (s->cut + 2) / 2;
    *tris = (corners - 2) * s->cut * s->cut;
}

/* a triangle to be cut */
typedef struct CUTTRI {
    const unsigned char *p[3];
    float to[3];                    /* the corners' radii: their rings', their own when they lie on none */
    int centre;                     /* the corner on the axle, -1 none */
    int follow, nUV, uvAt;          /* the texture coordinates follow the place; the sets, the first's float */
    float m[8][4];                  /* per set: the coordinates by the place (plane) */
} CUTTRI;

/* a new vertex: the corners' values with the weights w (the colour byte by byte), its place on its circle, the texture
 * coordinates with it or not, the normal turned round the axle with it */
static void blend(const NSMOOTH *s, const CUTTRI *t, const float *w, int stride, int normal, int colorAt, unsigned char *dst)
{
    const unsigned char *const *p = t->p;
    float *d = (float *)dst, r, rl, q, push, na = 0.0f, nr = 0.0f, q0 = 0.0f, q1 = 0.0f;
    int i, k, n = stride / 4;
    for (i = 0; i < n; i++) {
        if (i * 4 == colorAt) {
            for (k = 0; k < 4; k++)
                dst[colorAt + k] = (unsigned char)(p[0][colorAt + k] * w[0] + p[1][colorAt + k] * w[1] +
                                                   p[2][colorAt + k] * w[2] + 0.5f);
            continue;
        }
        d[i] = ((const float *)p[0])[i] * w[0] + ((const float *)p[1])[i] * w[1] + ((const float *)p[2])[i] * w[2];
    }
    r = t->to[0] * w[0] + t->to[1] * w[1] + t->to[2] * w[2];
    rl = radius(d, s);
    if (rl > 1e-6f) {
        q0 = (d[s->u] - s->c[0]) / rl, q1 = (d[s->v] - s->c[1]) / rl;
        q = (rl / r - 0.6f) / 0.08f;                /* (none on an edge across the wheel) */
        q = q < 0.0f ? 0.0f : q > 1.0f ? 1.0f : q;
        if (t->centre >= 0 && !t->follow) {         /* a disc whose picture moves with it: its inner part stays */
            float f = (0.95f - w[t->centre] - 0.62f) / 0.28f;
            f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
            q *= f * f * (3.0f - 2.0f * f);
        }
        push = (r - rl) * q;
        d[s->u] += q0 * push;
        d[s->v] += q1 * push;
        for (k = 0; t->follow && k < t->nUV; k++) {
            float *c = d + t->uvAt + k * 2;
            c[0] += (t->m[k][0] * q0 + t->m[k][1] * q1) * push;
            c[1] += (t->m[k][2] * q0 + t->m[k][3] * q1) * push;
        }
    }
    if (normal) {                   /* (the corners' normals: along the axle and outwards, each at its own place) */
        for (i = 0; i < 3; i++) {
            const float *v = (const float *)p[i];
            float a = radius(v, s);
            na += w[i] * v[3 + s->ax];
            if (a > 1e-6f)
                nr += w[i] * (v[3 + s->u] * (v[s->u] - s->c[0]) + v[3 + s->v] * (v[s->v] - s->c[1])) / a;
        }
        if (fabs(na) + fabs(nr) > 1e-4f)
            d[3 + s->ax] = na, d[3 + s->u] = nr * q0, d[3 + s->v] = nr * q1;
    }
    if (s->crown)
        ontoCrown(s, d, normal);
    if (normal) {
        r = (float)sqrt((double)d[3] * d[3] + (double)d[4] * d[4] + (double)d[5] * d[5]);
        if (r > 1e-6f)
            d[3] /= r, d[4] /= r, d[5] /= r;
    }
}

int nsmoothFill(const NSMOOTH *s, const unsigned char *face, int corners, int stride, int normal, unsigned char *dst,
                unsigned *idx, unsigned base)
{
    CUTTRI t;
    int k, i, j, l, n = s->cut, out = 0, ni = 0;
    t.p[0] = face;
    t.uvAt = normal ? 7 : 4;
    t.nUV = (stride / 4 - t.uvAt) / 2;
    if (t.nUV > 8)
        t.nUV = 8;
    for (k = 1; k + 1 < corners; k++) {     /* (the fan's triangles, their order kept) */
        unsigned first = base + (unsigned)out;
        int cr[3], lo, hi;
        float q[3][2], c[3][2];
        t.p[1] = face + k * stride, t.p[2] = face + (k + 1) * stride;
        t.centre = -1;
        for (i = 0; i < 3; i++) {
            const float *v = (const float *)t.p[i];
            cr[i] = ringOf(s, v);
            t.to[i] = cr[i] >= 0 && cr[i] < CENTRE ? s->ring[cr[i]].to : radius(v, s);
            if (cr[i] == CENTRE)
                t.centre = i;
            q[i][0] = v[s->u] - s->c[0], q[i][1] = v[s->v] - s->c[1];
        }
        for (lo = hi = 0, i = 1; i < 3; i++)
            lo = t.to[i] < t.to[lo] ? i : lo, hi = t.to[i] > t.to[hi] ? i : hi;
        t.follow = cr[lo] >= 0 && cr[hi] >= 0 && s->follow[cr[lo]][cr[hi]] &&
                   (cr[lo] != cr[hi] || (cr[0] == cr[1] && cr[1] == cr[2]));     /* (one ring: a face across it, not the tread) */
        for (l = 0; t.follow && l < t.nUV; l++) {
            for (i = 0; i < 3; i++)
                c[i][0] = ((const float *)t.p[i])[t.uvAt + l * 2], c[i][1] = ((const float *)t.p[i])[t.uvAt + l * 2 + 1];
            plane(q, c, t.m[l]);
        }
        for (i = 0; i <= n; i++)            /* row i: i + 1 points from the edge 0-1 to the edge 0-2 */
            for (j = 0; j <= i; j++, out++) {
                float w[3];
                w[0] = (float)(n - i) / n, w[1] = (float)(i - j) / n, w[2] = (float)j / n;
                blend(s, &t, w, stride, normal, normal ? 24 : 12, dst + out * stride);
            }
        for (i = 0; i < n; i++)
            for (j = 0; j <= i; j++) {
                unsigned a = first + (unsigned)(i * (i + 1) / 2 + j), b = a + (unsigned)i + 1;
                idx[ni++] = a, idx[ni++] = b, idx[ni++] = b + 1;
                if (j < i)
                    idx[ni++] = a, idx[ni++] = b + 1, idx[ni++] = a + 1;
            }
    }
    return out;
}

#endif
