/* The Snow weather (not in the PC original; added 2026-12-05 at the user's request: "a snowy weather that covers the
 * tracks with snow, it snows, the water on the track turns flat and freezes and can be stood on, the ice is slippery
 * when braking and pulling away, the wheels spin, the car leaves tracks in the snow; multiplayer too, the tracks
 * synced"). Since 2026-12-05 later (the user: only the Lua in the exe) the effects of a weather with "snow" / "ice"
 * (weather.h WEATHERDEF, a mod's rc.registerWeather; the extension mod's Snow, RCCARSRE_WEATHER=snow): the values
 * below are that weather's; weather.c calls in here.
 *
 *  - Falling snow: per view the weather's flakes (up to 4000) in the world around the camera (0 .. 16 m ahead, 18 m wide, 0.5 ..
 *    7 m above the eye, moved ahead by the camera's level velocity), falling 0.7 .. 1.3 m/s with a sway and a light
 *    wind; a flake under cover (a ray down from 12 m above it hits something over it) is not made; each one has its
 *    own ground (the same ray) where it melts. Drawn as small camera-facing hexagons (untextured, as the rain).
 *  - The cover: the level's surfaces that look up turn white in the 3D pixel shaders (d3d8emu.c d8SnowCover /
 *    d8SnowSurface, drv3d.c's snow pass: the level meshes' own colour, not the instances' - the cars, the props, the
 *    people); the cover is 0.85 at the start and grows to 1 over 90 s; the sky (sky*, *cloud*) is left out.
 *  - The ice: the water freezes (water.c: no waves, no texture motion, no foam, no sound, no water under the cars, an
 *    opaque pale colour, no water pass; the streams stand; no waterfall mist); its triangles (waterIceList: the seas'
 *    finest levels flat at their mean height, the streams and pools as they lie) go into a 2 m grid once the seas
 *    are ready, and the collision queries meet them (collide.c collSphere / collRay: snowIceSphere / snowIceRay),
 *    so the cars, the camera, the shadows and the AI's rays stand on the ice. Faces steeper than 70 degrees (a
 *    frozen fall) do not carry. The ice takes a thin cover of snow (d8SnowSurface 2).
 *  - The grip (carphys.c grip): 0.8 on the snow; a wheel on the ice (its bottom within 15 cm of an ice face under
 *    it) 0.25, the axle's factor the mean of its wheels. Pulling away the wheels spin (carphys.c's burnout: the
 *    slip fades out by 9 m/s on the snow, 16 m/s on the ice, instead of 4).
 *  - The tracks: cartrace.c lays them on every surface while it snows (strength 0.85); each machine lays them from
 *    the cars it shows, the remote ones at their synced places, so every player sees the same tracks. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "rend.h"
#include "r3d_camera.h"
#include "r3dscene.h"
#include "r3dobj.h"
#include "collide.h"
#include "tex.h"
#include "water.h"
#include "carphys.h"
#include "d3d8emu.h"
#include "drv.h"
#include "modern.h"
#include "plants.h"
#include "snow.h"
#include "weather.h"

#define S_VIEWS     4
#define S_FLAKES    4000            /* the most a weather may have per view */
#define S_COVER     12.0f           /* the covered test looks this far above a new flake */
#define S_CELL      2.0f            /* the ice grid's cell (m) */
#define S_GRIDMAX   1024            /* cells along a side at most (the cell grows for a larger level) */

typedef struct SFLAKE {
    float pos[3];
    float ground;
    float fall;                     /* m/s */
    float phase, sway;              /* the sway's phase and rate */
    float size;
    int alive;
} SFLAKE;

typedef struct SVIEW {
    SFLAKE f[S_FLAKES];
    float last[3], v2[3];
    int hasLast;
    float accum;
    int alive;
} SVIEW;

typedef struct ICETRI {
    float a[3], b[3], c[3];
    float n[3], d;                  /* the plane (n up): n . p = d */
    float lo[2], hi[2];             /* the x, z box */
    const R3DOBJ *o;
    int face;
} ICETRI;

static int s_on;                    /* a weather with snow or ice on this map */
static WEATHERDEF s_d;              /* its parameters (weather.h; the extension mod's Snow: 2400 flakes, cover 0.85 ..
                                     * 1 in 90 s, ice, grip 0.8 / 0.25, spin 9 / 16 m/s, tracks, white dust) */
static int s_nFlakes;
static float s_cover, s_time;
static unsigned s_seed = 0x51ab0f3du;
static SVIEW *s_view;               /* S_VIEWS of them while it snows */
static TEXTURE *s_flakeTex;
/* the ice */
static ICETRI *s_tri;
static int s_nTri, s_capTri, s_iceState;    /* state 0 not built, 1 built, -1 none */
static const R3DOBJ **s_iceObj;
static int s_nIceObj, s_capIceObj;
static float s_gMin[2], s_gCell;
static int s_gN[2];
static int *s_gStart, *s_gCount, *s_gList;
static float s_logIn;

static float frand(void)
{
    s_seed = s_seed * 1664525u + 1013904223u;
    return (float)(s_seed >> 8) * (1.0f / 16777216.0f);
}

int snowActive(void)
{
    return s_on;
}

int snowFrozen(void)
{
    return s_on && s_d.freeze;
}

int snowTracks(void)
{
    return s_on && s_d.tracks;
}

int snowDust(unsigned *color)
{
    if (!s_on || !s_d.dust)
        return 0;
    if (color)
        *color = s_d.dustColor;
    return 1;
}

/* ---- the ice ---- */

static void iceFree(void)
{
    memFree(s_tri);
    memFree(s_iceObj);
    memFree(s_gStart);
    memFree(s_gCount);
    memFree(s_gList);
    s_tri = NULL;
    s_iceObj = NULL;
    s_gStart = s_gCount = s_gList = NULL;
    s_nTri = s_capTri = s_nIceObj = s_capIceObj = 0;
    s_iceState = 0;
}

static void iceAdd(void *ctx, const R3DOBJ *o, int face, const float *a, const float *b, const float *c)
{
    ICETRI *t;
    float e1[3], e2[3], n[3], l;
    int k;
    (void)ctx;
    for (k = 0; k < 3; k++)
        e1[k] = b[k] - a[k], e2[k] = c[k] - a[k];
    n[0] = e1[1] * e2[2] - e1[2] * e2[1];
    n[1] = e1[2] * e2[0] - e1[0] * e2[2];
    n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (l < 1e-9f)
        return;
    if (n[1] < 0.0f)
        l = -l;
    n[0] /= l, n[1] /= l, n[2] /= l;
    if (n[1] < 0.34f)               /* (steeper than 70 degrees: a frozen fall carries nothing) */
        return;
    if (s_nTri == s_capTri) {
        int cap = s_capTri ? s_capTri * 2 : 1024;
        ICETRI *nt = (ICETRI *)memRealloc(s_tri, (size_t)cap * sizeof(ICETRI));
        if (!nt)
            return;
        s_tri = nt;
        s_capTri = cap;
    }
    t = &s_tri[s_nTri++];
    memcpy(t->a, a, 12);
    memcpy(t->b, b, 12);
    memcpy(t->c, c, 12);
    memcpy(t->n, n, 12);
    t->d = n[0] * a[0] + n[1] * a[1] + n[2] * a[2];
    t->lo[0] = fminf(a[0], fminf(b[0], c[0]));
    t->hi[0] = fmaxf(a[0], fmaxf(b[0], c[0]));
    t->lo[1] = fminf(a[2], fminf(b[2], c[2]));
    t->hi[1] = fmaxf(a[2], fmaxf(b[2], c[2]));
    t->o = o;
    t->face = face;
    for (k = 0; k < s_nIceObj && s_iceObj[k] != o; k++)
        ;
    if (k == s_nIceObj) {
        if (s_nIceObj == s_capIceObj) {
            int cap = s_capIceObj ? s_capIceObj * 2 : 32;
            const R3DOBJ **no = (const R3DOBJ **)memRealloc((void *)s_iceObj, (size_t)cap * sizeof(*no));
            if (!no)
                return;
            s_iceObj = no;
            s_capIceObj = cap;
        }
        s_iceObj[s_nIceObj++] = o;
    }
}

static void cellRange(float lo, float hi, int axis, int *a, int *b)
{
    *a = (int)floorf((lo - s_gMin[axis]) / s_gCell);
    *b = (int)floorf((hi - s_gMin[axis]) / s_gCell);
    if (*a < 0)
        *a = 0;
    if (*b > s_gN[axis] - 1)
        *b = s_gN[axis] - 1;
}

/* the triangles into the grid (counts, starts, the lists) */
static void iceBuild(void)
{
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    int i, n, x, z, total = 0;
    n = waterIceList(iceAdd, NULL);
    if (n < 0) {                    /* a sea is not ready yet: again next frame */
        s_nTri = s_nIceObj = 0;
        return;
    }
    s_iceState = s_nTri ? 1 : -1;
    if (!s_nTri) {
        logMsg("SNOW: no water to freeze");
        return;
    }
    for (i = 0; i < s_nTri; i++) {
        lo[0] = fminf(lo[0], s_tri[i].lo[0]), lo[1] = fminf(lo[1], s_tri[i].lo[1]);
        hi[0] = fmaxf(hi[0], s_tri[i].hi[0]), hi[1] = fmaxf(hi[1], s_tri[i].hi[1]);
    }
    s_gCell = S_CELL;
    while ((hi[0] - lo[0]) / s_gCell >= S_GRIDMAX || (hi[1] - lo[1]) / s_gCell >= S_GRIDMAX)
        s_gCell *= 2.0f;
    s_gMin[0] = lo[0], s_gMin[1] = lo[1];
    s_gN[0] = (int)((hi[0] - lo[0]) / s_gCell) + 1;
    s_gN[1] = (int)((hi[1] - lo[1]) / s_gCell) + 1;
    s_gCount = (int *)memCalloc((size_t)s_gN[0] * s_gN[1], sizeof(int));
    s_gStart = (int *)memCalloc((size_t)s_gN[0] * s_gN[1], sizeof(int));
    if (!s_gCount || !s_gStart) {
        s_iceState = -1;
        return;
    }
    for (i = 0; i < s_nTri; i++) {
        int x0, x1, z0, z1;
        cellRange(s_tri[i].lo[0], s_tri[i].hi[0], 0, &x0, &x1);
        cellRange(s_tri[i].lo[1], s_tri[i].hi[1], 1, &z0, &z1);
        for (x = x0; x <= x1; x++)
            for (z = z0; z <= z1; z++)
                s_gCount[x * s_gN[1] + z]++, total++;
    }
    for (i = 0, n = 0; i < s_gN[0] * s_gN[1]; i++)
        s_gStart[i] = n, n += s_gCount[i], s_gCount[i] = 0;
    s_gList = (int *)memCalloc((size_t)(total ? total : 1), sizeof(int));
    if (!s_gList) {
        s_iceState = -1;
        return;
    }
    for (i = 0; i < s_nTri; i++) {
        int x0, x1, z0, z1;
        cellRange(s_tri[i].lo[0], s_tri[i].hi[0], 0, &x0, &x1);
        cellRange(s_tri[i].lo[1], s_tri[i].hi[1], 1, &z0, &z1);
        for (x = x0; x <= x1; x++)
            for (z = z0; z <= z1; z++) {
                int c = x * s_gN[1] + z;
                s_gList[s_gStart[c] + s_gCount[c]++] = i;
            }
    }
    logMsg("SNOW: the water frozen: %i ice triangles of %i meshes, a %i x %i grid of %.0f m", s_nTri, s_nIceObj,
           s_gN[0], s_gN[1], (double)s_gCell);
    logLevel(6, "SNOW: an ice point %.2f %.2f %.2f (x %.0f .. %.0f, z %.0f .. %.0f)\n", (double)s_tri[s_nTri / 2].a[0],
             (double)s_tri[s_nTri / 2].a[1], (double)s_tri[s_nTri / 2].a[2], (double)lo[0], (double)hi[0],
             (double)lo[1], (double)hi[1]);
}

/* the closest point of the triangle to p (Ericson, Real-Time Collision Detection 5.1.5) */
static void closestOnTri(const float *p, const ICETRI *t, float *out)
{
    float ab[3], ac[3], ap[3], bp[3], cp[3], d1, d2, d3, d4, d5, d6, va, vb, vc, v, w, den;
    int k;
    for (k = 0; k < 3; k++)
        ab[k] = t->b[k] - t->a[k], ac[k] = t->c[k] - t->a[k], ap[k] = p[k] - t->a[k];
    d1 = ab[0] * ap[0] + ab[1] * ap[1] + ab[2] * ap[2];
    d2 = ac[0] * ap[0] + ac[1] * ap[1] + ac[2] * ap[2];
    if (d1 <= 0.0f && d2 <= 0.0f) {
        memcpy(out, t->a, 12);
        return;
    }
    for (k = 0; k < 3; k++)
        bp[k] = p[k] - t->b[k];
    d3 = ab[0] * bp[0] + ab[1] * bp[1] + ab[2] * bp[2];
    d4 = ac[0] * bp[0] + ac[1] * bp[1] + ac[2] * bp[2];
    if (d3 >= 0.0f && d4 <= d3) {
        memcpy(out, t->b, 12);
        return;
    }
    vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        v = d1 / (d1 - d3);
        for (k = 0; k < 3; k++)
            out[k] = t->a[k] + v * ab[k];
        return;
    }
    for (k = 0; k < 3; k++)
        cp[k] = p[k] - t->c[k];
    d5 = ab[0] * cp[0] + ab[1] * cp[1] + ab[2] * cp[2];
    d6 = ac[0] * cp[0] + ac[1] * cp[1] + ac[2] * cp[2];
    if (d6 >= 0.0f && d5 <= d6) {
        memcpy(out, t->c, 12);
        return;
    }
    vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        w = d2 / (d2 - d6);
        for (k = 0; k < 3; k++)
            out[k] = t->a[k] + w * ac[k];
        return;
    }
    va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        for (k = 0; k < 3; k++)
            out[k] = t->b[k] + w * (t->c[k] - t->b[k]);
        return;
    }
    den = 1.0f / (va + vb + vc);
    v = vb * den;
    w = vc * den;
    for (k = 0; k < 3; k++)
        out[k] = t->a[k] + ab[k] * v + ac[k] * w;
}

static void hitFrom(COLLHIT *h, const ICETRI *t, const float *p, float d)
{
    memset(h, 0, sizeof(*h));
    h->obj = (R3DOBJ *)t->o;
    h->inst = NULL;
    h->meshId = -2;                 /* (not a scene mesh's id) */
    h->face = t->face;
    memcpy(h->point, p, 12);
    h->dist = d;
    h->flags = 4;
}

int snowIceSphere(const float *centre, float radius, COLLHIT *hit)
{
    int x0, x1, z0, z1, x, z, best = -1, k;
    float bd = radius, bp[3] = {0.0f, 0.0f, 0.0f};
    if (s_iceState != 1 || !(radius > 0.0f))
        return 0;
    cellRange(centre[0] - radius, centre[0] + radius, 0, &x0, &x1);
    cellRange(centre[2] - radius, centre[2] + radius, 1, &z0, &z1);
    for (x = x0; x <= x1; x++)
        for (z = z0; z <= z1; z++) {
            int c = x * s_gN[1] + z, e;
            for (e = 0; e < s_gCount[c]; e++) {
                const ICETRI *t = &s_tri[s_gList[s_gStart[c] + e]];
                float q[3], dx, dy, dz, d, side;
                if (centre[0] + radius < t->lo[0] || centre[0] - radius > t->hi[0] ||
                    centre[2] + radius < t->lo[1] || centre[2] - radius > t->hi[1])
                    continue;
                side = t->n[0] * centre[0] + t->n[1] * centre[1] + t->n[2] * centre[2] - t->d;
                if (side < -radius * 0.5f || side > radius)     /* (from above only; not far under it) */
                    continue;
                closestOnTri(centre, t, q);
                dx = centre[0] - q[0], dy = centre[1] - q[1], dz = centre[2] - q[2];
                d = sqrtf(dx * dx + dy * dy + dz * dz);
                if (side < 0.0f)    /* (the centre sank under: the plane's point, pushed up) */
                    d = 0.0f;
                if (d + 0.0001f < bd) {
                    bd = d;
                    best = s_gList[s_gStart[c] + e];
                    for (k = 0; k < 3; k++)
                        bp[k] = side < 0.0f ? centre[k] - t->n[k] * side : q[k];
                }
            }
        }
    if (best < 0)
        return 0;
    if (hit)
        hitFrom(hit, &s_tri[best], bp, bd);
    return 1;
}

int snowIceRay(const float *o, const float *dir, float len, COLLHIT *hit)
{
    float e[3], lo[2], hi[2], bt = len, bp[3];
    int x0, x1, z0, z1, x, z, best = -1, k;
    if (s_iceState != 1 || !(len > 0.0f))
        return 0;
    for (k = 0; k < 3; k++)
        e[k] = o[k] + dir[k] * len;
    lo[0] = fminf(o[0], e[0]), hi[0] = fmaxf(o[0], e[0]);
    lo[1] = fminf(o[2], e[2]), hi[1] = fmaxf(o[2], e[2]);
    cellRange(lo[0], hi[0], 0, &x0, &x1);
    cellRange(lo[1], hi[1], 1, &z0, &z1);
    if ((x1 - x0 + 1) * (z1 - z0 + 1) > 4096)  /* (a long level ray: not tested against the ice) */
        return 0;
    for (x = x0; x <= x1; x++)
        for (z = z0; z <= z1; z++) {
            int c = x * s_gN[1] + z, i;
            for (i = 0; i < s_gCount[c]; i++) {
                const ICETRI *t = &s_tri[s_gList[s_gStart[c] + i]];
                float dn = t->n[0] * dir[0] + t->n[1] * dir[1] + t->n[2] * dir[2], tt, p[3], e1[3], e2[3], w[3],
                      u, v, det;
                if (dn > -1e-6f)    /* (from above only) */
                    continue;
                tt = (t->d - (t->n[0] * o[0] + t->n[1] * o[1] + t->n[2] * o[2])) / dn;
                if (tt < 0.0f || tt >= bt)
                    continue;
                for (k = 0; k < 3; k++)
                    p[k] = o[k] + dir[k] * tt;
                if (p[0] < t->lo[0] - 1e-4f || p[0] > t->hi[0] + 1e-4f || p[2] < t->lo[1] - 1e-4f ||
                    p[2] > t->hi[1] + 1e-4f)
                    continue;
                /* inside: the barycentric coordinates in the x, z plane (the faces are not steep) */
                e1[0] = t->b[0] - t->a[0], e1[2] = t->b[2] - t->a[2];
                e2[0] = t->c[0] - t->a[0], e2[2] = t->c[2] - t->a[2];
                w[0] = p[0] - t->a[0], w[2] = p[2] - t->a[2];
                det = e1[0] * e2[2] - e2[0] * e1[2];
                if (fabsf(det) < 1e-12f)
                    continue;
                u = (w[0] * e2[2] - e2[0] * w[2]) / det;
                v = (e1[0] * w[2] - w[0] * e1[2]) / det;
                if (u < -1e-5f || v < -1e-5f || u + v > 1.00001f)
                    continue;
                bt = tt;
                best = s_gList[s_gStart[c] + i];
                memcpy(bp, p, 12);
            }
        }
    if (best < 0)
        return 0;
    if (hit)
        hitFrom(hit, &s_tri[best], bp, bt);
    return 1;
}

/* the ice under p within 'above' over it and 'below' under it: its height */
static int iceUnder(const float *p, float above, float below, float *y)
{
    static const float down[3] = {0.0f, -1.0f, 0.0f};
    COLLHIT h;
    float o[3] = {p[0], p[1] + below, p[2]};
    if (!snowIceRay(o, down, above + below, &h))
        return 0;
    if (y)
        *y = h.point[1];
    return 1;
}

/* ---- the cars ---- */

static int wheelOnIce(const CARPHYS *c, int i)
{
    float at[3], r;
    if (s_iceState != 1 || i < 0 || i >= c->nWheels || !c->inst)
        return 0;
    r = c->w[i].radius;
    carPhysWheelCentre(c, i, 0, at);
    at[1] -= r;                     /* (the wheel's bottom) */
    return iceUnder(at, 0.15f, 0.25f, NULL);
}

float snowGrip(const CARPHYS *c, int rear)
{
    int i, a, b, n = 0, ice = 0;
    float snowG;
    if (!s_on || !c)
        return 1.0f;
    a = rear ? 2 : 0;
    b = rear ? c->nWheels : (c->nWheels < 2 ? c->nWheels : 2);
    for (i = a; i < b && i < 6; i++, n++)
        ice += wheelOnIce(c, i);
    snowG = g_modern.weatherGrip && s_d.snow && s_d.snowGrip > 0.0f ? s_d.snowGrip : 1.0f;  /* (the snow's, as the
                                                                        * rain's: [Weather] WeatherGrip; the ice always) */
    if (!n)
        return snowG;
    return snowG + ((s_d.iceGrip > 0.0f ? s_d.iceGrip : 1.0f) - snowG) * (float)ice / (float)n;
}

float snowSpinSpeed(const CARPHYS *c, int wheel)
{
    if (!s_on || !c)
        return 4.0f;
    float top = wheelOnIce(c, wheel) ? s_d.iceSpin : s_d.snow ? s_d.snowSpin : 0.0f;
    return top > 0.0f ? top : 4.0f;
}

/* ---- the cover ---- */

int snowSurfaceKind(const R3DOBJ *o)
{
    char low[64];
    int i;
    if (!s_on || !o)
        return 0;
    if (!s_d.freeze && !(s_d.snow && s_cover > 0.0f))
        return 0;
    for (i = 0; s_d.freeze && i < s_nIceObj; i++)
        if (s_iceObj[i] == o)
            return 2;
    if (s_d.freeze && g_drvIsSea && g_drvIsSea(o))  /* (the sea's coarser levels too) */
        return 2;
    if (s_d.freeze && o->nFaces && o->faces && o->faces[0].nLayers && o->faces[0].tex && o->faces[0].tex[0]) {
        const char *t = o->faces[0].tex[0]->name;   /* (g_drvIsSea is set with Reflections=realtime only) */
        if ((!_strnicmp(t, "sea", 3) && (!t[3] || t[3] == '_')) || (!_strnicmp(t, "stream", 6) && (!t[6] || t[6] == '_')))
            return 2;
    }
    if (!(s_d.snow && s_cover > 0.0f))
        return 0;
    if (plantsIs(o))                    /* (a converted level's grass and flowers: foliage) */
        return 3;
    for (i = 0; i < 63 && o->name[i]; i++)
        low[i] = (char)(o->name[i] >= 'A' && o->name[i] <= 'Z' ? o->name[i] + 32 : o->name[i]);
    low[i] = 0;
    if (!strncmp(low, "sky", 3) || strstr(low, "_sky") || strstr(low, "cloud"))
        return 0;
    return 1;
}

/* the shaders' cover: the snow's; without snow a trace, so the ice still looks frozen (snowSurfaceKind gives the
 * rest 0) */
static float coverOut(void)
{
    if (!s_on)
        return 0.0f;
    if (s_d.snow && s_cover > 0.0f)
        return s_cover > 1.0f ? 1.0f : s_cover;
    return s_d.freeze ? 0.001f : 0.0f;
}

/* ---- the map ---- */

void snowStart(const WEATHERDEF *d)
{
    iceFree();
    if (!d)
        return;
    s_d = *d;
    s_on = 1;
    s_nFlakes = s_d.snow ? (s_d.snowFlakes < 0 ? 0 : s_d.snowFlakes > S_FLAKES ? S_FLAKES : s_d.snowFlakes) : 0;
    s_cover = s_d.snow ? s_d.snowCover : 0.0f;
    s_time = 0.0f;
    s_logIn = 0.0f;
    if (!s_view)
        s_view = (SVIEW *)memCalloc(S_VIEWS, sizeof(SVIEW));
    else
        memset(s_view, 0, S_VIEWS * sizeof(SVIEW));
    d8SnowCover(coverOut());
    logMsg("SNOW: on (%i flakes, cover %.2f .. %.2f in %.0f s, %s, tracks %s)", s_nFlakes, (double)s_d.snowCover,
           (double)s_d.snowCoverMax, (double)s_d.snowCoverTime, s_d.freeze ? "the water frozen" : "no ice",
           s_d.tracks ? "everywhere" : "the game's");
}

void snowEnd(void)
{
    if (!s_on)
        return;
    s_on = 0;
    d8SnowCover(0.0f);
    d8SnowSurface(0);
    iceFree();
    memFree(s_view);
    s_view = NULL;
    s_flakeTex = NULL;
}

void snowFrame(float dt)
{
    if (!s_on)
        return;
    if (s_iceState == 0) {
        if (s_d.freeze)
            iceBuild();
        else
            s_iceState = -1;
    }
    if (dt > 0.0f && dt < 0.5f && s_d.snow) {
        float k = s_d.snowCoverTime > 0.0f ? s_time / s_d.snowCoverTime : 1.0f;
        s_time += dt;
        s_cover = s_d.snowCover + (s_d.snowCoverMax - s_d.snowCover) * (k > 1.0f ? 1.0f : k);
    }
    d8SnowCover(coverOut());
}

/* ---- the falling snow ---- */

static int coveredAt(const float *q, float *ground)
{
    static const float down[3] = {0.0f, -1.0f, 0.0f};
    COLLHIT h;
    float top[3] = {q[0], q[1] + S_COVER, q[2]};
    if (!g_scene || !collRay(g_scene, top, down, S_COVER + 40.0f, COLLQ_NO_INST, &h)) {
        *ground = q[1] - 60.0f;
        return 0;
    }
    *ground = h.point[1];
    return h.point[1] > q[1];
}

static void flakeMake(SFLAKE *f, const float *eye, const float *rt, const float *fw, const float *vc)
{
    float r = frand(), z = -2.0f + 18.0f * r * sqrtf(r), x = (2.0f * frand() - 1.0f) * (3.0f + 0.5f * (z > 0 ? z : 0)),
          y = 0.5f + 6.5f * frand(), q[3], t;
    int k;
    f->alive = 0;
    for (k = 0; k < 3; k++)
        q[k] = eye[k] + rt[k] * x + fw[k] * z;
    q[1] = eye[1] + y;
    f->fall = 0.7f + 0.6f * frand();
    t = (y + 0.3f) / f->fall;
    if (t > 3.0f)
        t = 3.0f;
    q[0] += vc[0] * t, q[2] += vc[2] * t;
    if (coveredAt(q, &f->ground))
        return;
    memcpy(f->pos, q, 12);
    f->phase = frand() * 6.2831853f;
    f->sway = 0.8f + 1.4f * frand();
    f->size = 0.011f + 0.014f * frand();
    f->alive = 1;
}

static void viewMove(SVIEW *v, R3D_CAMERA *cam, float dt)
{
    float eye[3], up[3], rt[3], fw[3], lrt[3], lfw[3], l;
    int toEmit, made = 0, i, k;
    camGetBasis(cam, eye, up, rt, fw);
    if (v->hasLast) {
        float d[3] = {eye[0] - v->last[0], eye[1] - v->last[1], eye[2] - v->last[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 25.0f * 25.0f) {
            memset(v->f, 0, sizeof(v->f));
            v->hasLast = 0;
        } else
            for (k = 0; k < 3; k++) {
                float s = d[k] / dt;
                s = s > 60.0f ? 60.0f : s < -60.0f ? -60.0f : s;
                v->v2[k] += (s - v->v2[k]) * (dt * 8.0f > 1.0f ? 1.0f : dt * 8.0f);
            }
    }
    if (!v->hasLast)
        v->v2[0] = v->v2[1] = v->v2[2] = 0.0f;
    memcpy(v->last, eye, 12);
    v->hasLast = 1;
    lfw[0] = fw[0], lfw[1] = 0.0f, lfw[2] = fw[2];
    l = sqrtf(lfw[0] * lfw[0] + lfw[2] * lfw[2]);
    if (l < 1e-3f)
        lfw[0] = up[0], lfw[2] = up[2], l = sqrtf(lfw[0] * lfw[0] + lfw[2] * lfw[2]);
    if (l < 1e-3f)
        lfw[0] = 0.0f, lfw[2] = 1.0f, l = 1.0f;
    lfw[0] /= l, lfw[2] /= l;
    lrt[0] = lfw[2], lrt[1] = 0.0f, lrt[2] = -lfw[0];
    if (rt[0] * lrt[0] + rt[2] * lrt[2] < 0.0f)
        lrt[0] = -lrt[0], lrt[2] = -lrt[2];
    v->accum += dt * (float)s_nFlakes / 4.5f;   /* (a flake lives about 4.5 s) */
    toEmit = (int)v->accum;
    v->accum -= (float)toEmit;
    v->alive = 0;
    for (i = 0; i < s_nFlakes; i++) {
        SFLAKE *f = &v->f[i];
        float dx, dz, s;
        if (!f->alive) {
            if (made >= toEmit)
                continue;
            made++;
            flakeMake(f, eye, lrt, lfw, v->v2);
            if (!f->alive)
                continue;
        }
        s = sinf(s_time * f->sway + f->phase);
        f->pos[0] += (0.25f + 0.35f * s) * dt;                  /* (a light wind with the sway) */
        f->pos[2] += (0.12f + 0.3f * cosf(s_time * f->sway * 0.7f + f->phase)) * dt;
        f->pos[1] -= f->fall * dt;
        dx = f->pos[0] - eye[0], dz = f->pos[2] - eye[2];
        if (f->pos[1] <= f->ground || eye[1] - f->pos[1] > 8.0f || dx * dx + dz * dz > 26.0f * 26.0f) {
            f->alive = 0;
            continue;
        }
        v->alive++;
    }
}

void snowViewFlakes(R3D_CAMERA *cam, int index, int step)
{
    SVIEW *v;
    RENDMAT m;
    RENDVERTEX q[6];
    static const float hx[6] = {1.0f, 0.5f, -0.5f, -1.0f, -0.5f, 0.5f};
    static const float hy[6] = {0.0f, 0.866f, 0.866f, 0.0f, -0.866f, -0.866f};
    float rt[3], up[3], eye[3];
    int i, k, j;
    if (!s_on || !s_view || !cam || index < 0 || index >= S_VIEWS)
        return;
    v = &s_view[index];
    if (step) {
        float dt = g_gmp.idle ? 0.0f : g_gmp.dt;
        if (dt > 0.1f)
            dt = 0.1f;
        if (dt > 0.0f)
            viewMove(v, cam, dt);
        if (index == 0 && (s_logIn -= dt) <= 0.0f) {
            logLevel(6, "SNOW: view 0: %i flakes, cover %.2f, ice %s (%i triangles)\n", v->alive, (double)s_cover,
                     s_iceState == 1 ? "ready" : s_iceState ? "none" : "waiting", s_nTri);
            s_logIn = 5.0f;
        }
    }
    memset(&m, 0, sizeof(m));
    m.flags = RENDF_BLEND | RENDF_BLEND_ALPHA | 0x400000u;     /* untextured, alpha blended, both sides (the rain's) */
    camGetBasis(cam, eye, up, rt, NULL);
    memset(q, 0, sizeof(q));
    for (i = 0; i < s_nFlakes; i++) {
        const SFLAKE *f = &v->f[i];
        float d[3], dist, a, s;
        unsigned col;
        if (!f->alive)
            continue;
        d[0] = f->pos[0] - eye[0], d[1] = f->pos[1] - eye[1], d[2] = f->pos[2] - eye[2];
        dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (dist < 0.6f)
            continue;
        a = dist < 14.0f ? 220.0f : dist > 24.0f ? 0.0f : 220.0f * (24.0f - dist) / 10.0f;
        if (dist < 1.5f)            /* (fading in near the eye: no flake fills the view) */
            a *= (dist - 0.6f) / 0.9f;
        if (a < 4.0f)
            continue;
        col = (unsigned)a << 24 | 0xf4f7fau;
        s = f->size * (1.0f + dist * 0.015f);  /* (a little bigger far away: seen) */
        for (j = 0; j < 6; j++) {
            for (k = 0; k < 3; k++)
                (&q[j].x)[k] = f->pos[k] + rt[k] * s * hx[j] + up[k] * s * hy[j];
            q[j].color = col;
        }
        rendPolyWorld(cam, 6, q, 0, &m);
    }
}
