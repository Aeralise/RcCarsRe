/* the native renderer (RC_NATIVE_RENDER): where a track's sun stands, one direction for the disc, its glow and flare, the realtime
 * shadows, the shafts, the clouds and the moon. Not in the original, whose sun is the SUN_AF mark alone: that mark stands
 * inside the level, low, and on most tracks elsewhere than the light the light maps were baked with.
 *
 * In use with Volumetrics=1, Sky=1 or Atmosphere=1 (read at the level's start). In this order:
 *  - the user's own angles: ShadowAzimuth / ShadowElevation other than 0 / 75 (the sun stands there too), or
 *    ShadowDir=marker (nothing here is used). ShadowDir=fixed is what modern.c writes into every ini, so it does not
 *    count as the user's choice;
 *  - a script's rc.sun (nsunDir only: rtshadow.c changes to it by itself);
 *  - the table below for the game's own tracks: the azimuth of the baked light. The height is the baked light's too,
 *    but 30 degrees under an evening sky (orange / gold). Only while the level's mark is the original's (a mod's own
 *    mark wins);
 *  - else the mark seen from the level's middle, 32 .. 57 degrees high.
 * No mark and no entry: nothing here is used.
 * The table was measured with RCCARSRE_SUNFIT=1 (below): the direction whose lit / shaded faces explain the light
 * maps best, by rays through the level. */
#ifdef RC_NATIVE_RENDER
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "csi.h"
#include "tex.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collide.h"
#include "gmload.h"
#include "sunflare.h"
#include "modern.h"
#include "mod.h"
#include "luafx.h"
#include "nsun.h"

#define RAD 0.017453292f

static int isSky(const TEXTURE *t);
static void toWorld(const float *m, const float *p, float *o);

typedef struct SUNPLACE { const char *level; int mark; float m[3]; float az, el; } SUNPLACE;
static const SUNPLACE s_place[] = {     /* level, its mark, azimuth (from +Z towards +X), elevation */
    {"beach_1",   1, {  25.3f,  8.0f,   4.6f},  130.0f, 37.0f},
    {"beach_2",   1, { -72.0f, 15.5f, -61.6f}, -160.0f, 51.0f},
    {"beach_3",   1, { -78.3f, 32.9f, -95.1f}, -144.0f, 49.0f},
    {"beach_4",   1, {-116.5f, 32.1f,  -2.9f},  -85.0f, 30.0f},     /* (baked 57, an evening sky) */
    {"country_1", 1, {  -1.1f, 21.2f, -90.7f}, -138.0f, 44.0f},
    {"country_2", 1, { -68.5f, 84.2f,  53.2f},  -82.0f, 30.0f},     /* (baked 52) */
    {"country_3", 1, {  70.9f, 17.1f,  21.0f},   49.0f, 30.0f},     /* (baked 42) */
    {"country_4", 1, {  54.9f, 24.6f,  42.9f},   50.0f, 30.0f},     /* (baked 43) */
    {"urban_1",   0, {0},                       137.0f, 40.0f},
    {"urban_2",   0, {0},                       -29.0f, 45.0f},
    {"tutorial",  0, {0},                       -83.0f, 50.0f},     /* (from vertex colours: uncertain) */
};

static int s_use;                   /* 1: this level uses it */
static int s_haveDir;               /* -1: to be worked out from the mark at the first use */
static float s_dir[3];
static float s_mark[3];
static float (*s_dome)[3][3];       /* the sky's triangles (world), for the disc's distance */
static int s_nDome;

static void fromAngles(float az, float el, float *d)
{
    d[0] = sinf(az * RAD) * cosf(el * RAD);
    d[1] = sinf(el * RAD);
    d[2] = cosf(az * RAD) * cosf(el * RAD);
}

void nsunLevel(void)
{
    const GMMAP *map = gmGetMap();
    MODOBJ *top = map ? (map->model ? map->model : map->root) : NULL, *mark;
    int i;
    free(s_dome);
    s_dome = NULL;
    s_nDome = -1;
    s_haveDir = 0;
    s_use = (g_modern.volumetrics || g_modern.sky || g_modern.atmosphere) && !g_modern.shadowDirMarker;
    if (!s_use)
        return;
    if (g_modern.shadowAzimuth != 0.0f || g_modern.shadowElevation != 75.0f) {
        fromAngles(g_modern.shadowAzimuth, g_modern.shadowElevation, s_dir);
        s_haveDir = 1;
        logMsg("sun: the ini's ShadowAzimuth %.0f ShadowElevation %.0f", g_modern.shadowAzimuth, g_modern.shadowElevation);
        return;
    }
    mark = top ? modFindName(top, "SUN_AF", MOD_MARK, 0) : NULL;
    if (mark)
        memcpy(s_mark, modMarkPos(mark), sizeof(s_mark));
    for (i = 0; map && i < (int)(sizeof(s_place) / sizeof(s_place[0])); i++) {
        const SUNPLACE *p = &s_place[i];
        if (_stricmp(map->name, p->level) || p->mark != (mark != NULL))
            continue;
        if (mark && fabsf(p->m[0] - s_mark[0]) + fabsf(p->m[1] - s_mark[1]) + fabsf(p->m[2] - s_mark[2]) > 0.5f)
            continue;               /* (a mod's own mark) */
        fromAngles(p->az, p->el, s_dir);
        s_haveDir = 1;
        logMsg("sun: %s: azimuth %.0f elevation %.0f (the track's table)", map->name, p->az, p->el);
        return;
    }
    s_haveDir = mark ? -1 : 0;
    if (!mark)
        logMsg("sun: %s: no mark, no entry: as without it", map ? map->name : "-");
}

/* the mark seen from the level's middle, its height over the lowest point (as rtshadow.c rtShadowLevel) */
static void fromMark(void)
{
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}, d[3], el, az;
    int m, k;
    for (m = 0; g_scene->meshes && m < g_scene->nMeshes; m++) {
        const R3DOBJ *o = g_scene->meshes[m];
        if (!o || o->inst || !o->nFaces)
            continue;
        for (k = 0; k < 3; k++) {
            lo[k] = o->bbox[k] < lo[k] ? o->bbox[k] : lo[k];
            hi[k] = o->bbox[3 + k] > hi[k] ? o->bbox[3 + k] : hi[k];
        }
    }
    s_haveDir = 0;
    if (lo[0] > hi[0])
        return;
    d[0] = s_mark[0] - (lo[0] + hi[0]) * 0.5f, d[1] = s_mark[1] - lo[1], d[2] = s_mark[2] - (lo[2] + hi[2]) * 0.5f;
    az = atan2f(d[0], d[2]) / RAD;
    el = atan2f(d[1], sqrtf(d[0] * d[0] + d[2] * d[2])) / RAD;
    fromAngles(az, el < 32.0f ? 32.0f : el > 57.0f ? 57.0f : el, s_dir);
    s_haveDir = 1;
    logMsg("sun: from the mark: azimuth %.0f elevation %.0f (the mark's own height %.0f)", az, asinf(s_dir[1]) / RAD, el);
}

int nsunLevelDir(float *d)
{
    if (!s_use || !s_haveDir || !g_scene)
        return 0;
    if (s_haveDir < 0)
        fromMark();
    if (s_haveDir <= 0)
        return 0;
    memcpy(d, s_dir, sizeof(s_dir));
    return 1;
}

int nsunDir(float *d)
{
    const float *l;
    if (!nsunLevelDir(d))
        return 0;
    if ((l = luaFxSunDir()) != NULL)
        memcpy(d, l, sizeof(s_dir));
    return 1;
}

static void domeCollect(void)
{
    int pass, m, f, k, l, n = 0;
    for (pass = 0; pass < 2; pass++) {
        n = 0;
        for (m = 0; g_scene->meshes && m < g_scene->nMeshes; m++) {
            const R3DOBJ *o = g_scene->meshes[m];
            if (!o || o->inst || !o->faces || !o->verts)
                continue;
            for (f = 0; f < o->nFaces; f++) {
                const R3DFACE *fc = &o->faces[f];
                for (l = 0; l < fc->nLayers && !isSky(fc->tex[l]); l++)
                    ;
                if (l >= fc->nLayers)
                    continue;
                for (k = 1; k + 1 < fc->n; k++, n++)
                    if (pass) {
                        toWorld(o->world, o->verts[fc->idx[0]], s_dome[n][0]);
                        toWorld(o->world, o->verts[fc->idx[k]], s_dome[n][1]);
                        toWorld(o->world, o->verts[fc->idx[k + 1]], s_dome[n][2]);
                    }
            }
        }
        if (!pass && (!n || !(s_dome = (float (*)[3][3])malloc(sizeof(*s_dome) * (size_t)n))))
            break;
    }
    s_nDome = s_dome ? n : 0;
}

/* the disc's place for an eye: far off in the sun's direction, so it does not shift against the light as the car
 * drives (the original's mark does), just inside the sky's dome (the disc is depth tested) */
int nsunPlace(const float *eye, float *p)
{
    float d[3], best = 1e9f;
    int i, k;
    if (!nsunDir(d))
        return 0;
    if (s_nDome < 0)
        domeCollect();
    for (i = 0; i < s_nDome; i++) {
        const float (*t)[3] = (const float (*)[3])s_dome[i];
        float a[3], b[3], q[3], r[3], s[3], det, u, v, h;
        for (k = 0; k < 3; k++)
            a[k] = t[1][k] - t[0][k], b[k] = t[2][k] - t[0][k], s[k] = eye[k] - t[0][k];
        q[0] = d[1] * b[2] - d[2] * b[1], q[1] = d[2] * b[0] - d[0] * b[2], q[2] = d[0] * b[1] - d[1] * b[0];
        det = a[0] * q[0] + a[1] * q[1] + a[2] * q[2];
        if (fabsf(det) < 1e-9f)
            continue;
        u = (s[0] * q[0] + s[1] * q[1] + s[2] * q[2]) / det;
        if (u < 0.0f || u > 1.0f)
            continue;
        r[0] = s[1] * a[2] - s[2] * a[1], r[1] = s[2] * a[0] - s[0] * a[2], r[2] = s[0] * a[1] - s[1] * a[0];
        v = (d[0] * r[0] + d[1] * r[1] + d[2] * r[2]) / det;
        if (v < 0.0f || u + v > 1.0f)
            continue;
        h = (b[0] * r[0] + b[1] * r[1] + b[2] * r[2]) / det;
        if (h > 1.0f && h < best)
            best = h;
    }
    best = best < 1e8f ? best * 0.95f : 150.0f;
    for (k = 0; k < 3; k++)
        p[k] = eye[k] + d[k] * best;
    return 1;
}

/* ---- the test aid RCCARSRE_SUNFIT ---- */

typedef struct FITPT { float p[3], n[3], lum; } FITPT;
#define FIT_MAX 6000
static FITPT *s_pt;
static int s_nPt;
static unsigned s_rnd = 12345;

static float rnd(void)
{
    s_rnd = s_rnd * 1664525u + 1013904223u;
    return (float)(s_rnd >> 8) / 16777216.0f;
}

static void toWorld(const float *m, const float *p, float *o)
{
    int k;
    for (k = 0; k < 3; k++)
        o[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
}

static float texLum(const TEXTURE *t, float u, float v)
{
    const csiPICTURE *pic = t->pic;
    imPIXEL px = {0.0f, 0.0f, 0.0f, 0.0f};
    int x = (int)floorf((u - floorf(u)) * pic->h.width), y = (int)floorf((v - floorf(v)) * pic->h.height);
    x = x < 0 ? 0 : x >= (int)pic->h.width ? (int)pic->h.width - 1 : x;
    y = y < 0 ? 0 : y >= (int)pic->h.height ? (int)pic->h.height - 1 : y;
    csiGetImPixel(pic, x, y, 0, &px);
    return (px.r + px.g + px.b) / 3.0f;
}

static int isSky(const TEXTURE *t)
{
    return t && (!_strnicmp(t->name, "sky", 3) || strstr(t->name, "_sky") || strstr(t->name, "cloud") ||
                 strstr(t->name, "backdrop"));
}

/* (the aid) the sky pictures kept at their upload: the game frees them after it */
static struct { char name[0x30]; unsigned char *p; int w, h; } s_keep[12];
static int s_nKeep;

void nsunSkyKeep(const char *name, const unsigned char *bgra, int w, int h)
{
    int i;
    if (!getenv("RCCARSRE_SUNFIT") || !bgra)
        return;
    for (i = 0; i < s_nKeep && _stricmp(s_keep[i].name, name); i++)
        ;
    if (i >= 12)
        return;
    if (i == s_nKeep)
        s_nKeep++;
    free(s_keep[i].p);
    s_keep[i].p = (unsigned char *)malloc((size_t)w * h * 4);
    if (s_keep[i].p)
        memcpy(s_keep[i].p, bgra, (size_t)w * h * 4);
    _snprintf(s_keep[i].name, sizeof(s_keep[i].name) - 1, "%s", name);
    s_keep[i].w = w, s_keep[i].h = h;
}

static int kept(const TEXTURE *t)
{
    int i;
    for (i = 0; t && i < s_nKeep; i++)
        if (s_keep[i].p && !_stricmp(s_keep[i].name, t->name))
            return i;
    return -1;
}

/* a face's triangle (0, k, k + 1) in the world, its normal (the face's own side), twice its area */
static float tri(const R3DOBJ *o, int f, int k, float w[3][3], float *n)
{
    const R3DFACE *fc = &o->faces[f];
    float a[3], b[3], l, fn[3];
    int j;
    toWorld(o->world, o->verts[fc->idx[0]], w[0]);
    toWorld(o->world, o->verts[fc->idx[k]], w[1]);
    toWorld(o->world, o->verts[fc->idx[k + 1]], w[2]);
    for (j = 0; j < 3; j++)
        a[j] = w[1][j] - w[0][j], b[j] = w[2][j] - w[0][j];
    n[0] = a[1] * b[2] - a[2] * b[1], n[1] = a[2] * b[0] - a[0] * b[2], n[2] = a[0] * b[1] - a[1] * b[0];
    l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (l < 1e-9f)
        return 0.0f;
    if (o->normals) {
        for (j = 0; j < 3; j++)
            fn[j] = o->normals[f][0] * o->world[j] + o->normals[f][1] * o->world[4 + j] + o->normals[f][2] * o->world[8 + j];
        if (fn[0] * n[0] + fn[1] * n[1] + fn[2] * n[2] < 0.0f)
            n[0] = -n[0], n[1] = -n[1], n[2] = -n[2];
    }
    for (j = 0; j < 3; j++)
        n[j] /= l;
    return l;
}

/* the points: spread evenly over the area of the faces with baked light (a light map, else vertex colours); two
 * passes: the area, then the choice */
static void collect(R3DSCENE *s, int useVc, int ground)
{
    double total = 0.0, step = 0.0, acc = 0.0, next = 0.0;
    int pass, m, f, k, l;
    s_nPt = 0;
    for (pass = 0; pass < 2; pass++) {
        acc = 0.0;
        for (m = 0; s->meshes && m < s->nMeshes; m++) {
            const R3DOBJ *o = s->meshes[m];
            if (!o || o->inst || !o->faces || !o->verts || (o->draw & 1) || (useVc && !o->vcolor))
                continue;
            for (f = 0; f < o->nFaces; f++) {
                const R3DFACE *fc = &o->faces[f];
                int lm = -1, sky = 0;
                for (l = 0; l < fc->nLayers; l++) {
                    if (fc->slot[l] == 0x10 && fc->tex[l] && fc->tex[l]->pic && fc->tex[l]->pic->mip[0])
                        lm = l;
                    sky |= isSky(fc->tex[l]);
                }
                if (sky || (!useVc && lm < 0) || (useVc && lm >= 0))
                    continue;
                for (k = 1; k + 1 < fc->n; k++) {
                    float w[3][3], n[3], a = tri(o, f, k, w, n);
                    if (a <= 0.0f || (ground && n[1] < 0.93f))
                        continue;
                    acc += a;
                    while (pass && acc > next && s_nPt < FIT_MAX) {
                        FITPT *p = &s_pt[s_nPt++];
                        float b1 = rnd(), b2 = rnd(), b0;
                        int j, c[3];
                        if (b1 + b2 > 1.0f)
                            b1 = 1.0f - b1, b2 = 1.0f - b2;
                        b0 = 1.0f - b1 - b2;
                        c[0] = 0, c[1] = k, c[2] = k + 1;
                        for (j = 0; j < 3; j++) {
                            p->p[j] = w[0][j] * b0 + w[1][j] * b1 + w[2][j] * b2 + n[j] * 0.03f;
                            p->n[j] = n[j];
                        }
                        if (useVc) {
                            float v[3];
                            for (j = 0; j < 3; j++) {
                                unsigned q = (unsigned)o->vcolor[fc->idx[c[j]]];
                                v[j] = (float)((q >> 16 & 255) + (q >> 8 & 255) + (q & 255)) / 765.0f;
                            }
                            p->lum = v[0] * b0 + v[1] * b1 + v[2] * b2;
                        } else {
                            const float *u0 = o->uvs[fc->uv[lm]], *u1 = o->uvs[fc->uv[fc->nAll * k + lm]],
                                        *u2 = o->uvs[fc->uv[fc->nAll * (k + 1) + lm]];
                            p->lum = texLum(fc->tex[lm], u0[0] * b0 + u1[0] * b1 + u2[0] * b2,
                                            u0[1] * b0 + u1[1] * b1 + u2[1] * b2);
                        }
                        next += step;
                    }
                }
            }
        }
        if (!pass) {
            total = acc;
            step = total / FIT_MAX;
            next = step * 0.5;
        }
    }
}

/* how well lum = a + b x max(N.L, 0) x visible explains the points: R squared, 0 when b < 0 */
static float fit(R3DSCENE *s, float az, float el, int nPt, float *share)
{
    float d[3] = {sinf(az * RAD) * cosf(el * RAD), sinf(el * RAD), cosf(az * RAD) * cosf(el * RAD)};
    double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0, vx, vy, c;
    int i, k, lit = 0, step = s_nPt / nPt > 0 ? s_nPt / nPt : 1, n = 0;
    for (i = 0; i < s_nPt; i += step, n++) {
        const FITPT *p = &s_pt[i];
        float x = p->n[0] * d[0] + p->n[1] * d[1] + p->n[2] * d[2], q[3];
        if (x > 0.0f) {
            for (k = 0; k < 3; k++)
                q[k] = p->p[k] + d[k] * 45.0f;
            if (!collSegmentClear(s, p->p, q, 0x1804, NULL))
                x = 0.0f;
        } else {
            x = 0.0f;
        }
        lit += x > 0.0f;
        sx += x, sy += p->lum, sxx += (double)x * x, syy += (double)p->lum * p->lum, sxy += (double)x * p->lum;
    }
    if (share)
        *share = n ? (float)lit / n : 0.0f;
    if (n < 50)
        return 0.0f;
    vx = sxx / n - sx / n * (sx / n), vy = syy / n - sy / n * (sy / n), c = sxy / n - sx / n * (sy / n);
    return vx < 1e-7 || vy < 1e-7 || c <= 0.0 ? 0.0f : (float)(c * c / (vx * vy));
}

static void search(R3DSCENE *s, const char *what)
{
    float best = 0.0f, bAz = 0.0f, bEl = 0.0f, az, el, r, share, second = 0.0f, sAz = 0.0f, sEl = 0.0f;
    int64_t t0 = platCounter();
    static float grid[24][9];
    int i, j, pass;
    if (s_nPt < 200) {
        logMsg("sunfit: %s: only %i points", what, s_nPt);
        return;
    }
    for (i = 0; i < 24; i++)
        for (j = 0; j < 9; j++) {
            grid[i][j] = r = fit(s, i * 15.0f, 8.0f + j * 9.0f, 1500, NULL);
            if (r > best)
                best = r, bAz = i * 15.0f, bEl = 8.0f + j * 9.0f;
        }
    for (i = 0; i < 24; i++)        /* (the best at least 45 degrees of azimuth away: how sure the first is) */
        for (j = 0; j < 9; j++) {
            float da = fabsf(i * 15.0f - bAz);
            da = da > 180.0f ? 360.0f - da : da;
            if (da >= 45.0f && grid[i][j] > second)
                second = grid[i][j], sAz = i * 15.0f, sEl = 8.0f + j * 9.0f;
        }
    best = 0.0f;
    for (pass = 0; pass < 2; pass++) {
        float cAz = bAz, cEl = bEl, st = pass ? 1.5f : 5.0f;
        for (i = -2; i <= 2; i++)
            for (j = -2; j <= 2; j++) {
                az = cAz + i * st, el = cEl + j * st;
                if (el < 3.0f || el > 89.0f)
                    continue;
                r = fit(s, az, el, FIT_MAX, NULL);
                if (r > best)
                    best = r, bAz = az, bEl = el;
            }
    }
    fit(s, bAz, bEl, FIT_MAX, &share);
    if (bAz > 180.0f)
        bAz -= 360.0f;
    if (sAz > 180.0f)
        sAz -= 360.0f;
    logMsg("sunfit: %s: azimuth %.0f elevation %.0f, R2 %.3f, lit %.2f; the next other way %.0f / %.0f R2 %.3f; %i points, "
           "%.1f s", what, bAz, bEl, best, share, sAz, sEl, second, s_nPt,
           (double)(platCounter() - t0) / (double)platCounterFreq());
}

/* the sky picture's brightest and warmest direction seen from eye (above 2 degrees), blocks of 5 degrees */
static void skyBright(R3DSCENE *s, const float *eye)
{
    static double sum[72][18], warm[72][18];
    static int cnt[72][18];
    int m, f, k, l, i, j, q;
    double best = -1.0, bw = -1.0;
    int bi = 0, bj = 0, wi = 0, wj = 0;
    memset(sum, 0, sizeof(sum)), memset(warm, 0, sizeof(warm)), memset(cnt, 0, sizeof(cnt));
    for (m = 0; s->meshes && m < s->nMeshes; m++) {
        const R3DOBJ *o = s->meshes[m];
        if (!o || o->inst || !o->faces || !o->verts || !o->uvs)
            continue;
        for (f = 0; f < o->nFaces; f++) {
            const R3DFACE *fc = &o->faces[f];
            for (l = 0; l < fc->nLayers; l++)
                if (isSky(fc->tex[l]) && !strstr(fc->tex[l]->name, "cloud") && kept(fc->tex[l]) >= 0)
                    break;
            if (l >= fc->nLayers)
                continue;
            for (k = 1; k + 1 < fc->n; k++) {
                float w[3][3], n[3];
                const float *u[3];
                if (tri(o, f, k, w, n) <= 0.0f)
                    continue;
                u[0] = o->uvs[fc->uv[l]], u[1] = o->uvs[fc->uv[fc->nAll * k + l]], u[2] = o->uvs[fc->uv[fc->nAll * (k + 1) + l]];
                for (q = 0; q < 400; q++) {
                    float b1 = rnd(), b2 = rnd(), b0, d[3], r, az, el, uu, vv;
                    imPIXEL px = {0.0f, 0.0f, 0.0f, 0.0f};
                    int kp = kept(fc->tex[l]);
                    const unsigned char *q4;
                    if (b1 + b2 > 1.0f)
                        b1 = 1.0f - b1, b2 = 1.0f - b2;
                    b0 = 1.0f - b1 - b2;
                    for (i = 0; i < 3; i++)
                        d[i] = w[0][i] * b0 + w[1][i] * b1 + w[2][i] * b2 - eye[i];
                    r = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    az = atan2f(d[0], d[2]) / RAD, el = asinf(d[1] / r) / RAD;
                    if (el < 2.0f)
                        continue;
                    uu = u[0][0] * b0 + u[1][0] * b1 + u[2][0] * b2, vv = u[0][1] * b0 + u[1][1] * b1 + u[2][1] * b2;
                    q4 = s_keep[kp].p + ((size_t)((vv - floorf(vv)) * (s_keep[kp].h - 1)) * s_keep[kp].w +
                                         (size_t)((uu - floorf(uu)) * (s_keep[kp].w - 1))) * 4;
                    px.r = q4[2] / 255.0f, px.g = q4[1] / 255.0f, px.b = q4[0] / 255.0f;
                    i = (int)((az + 180.0f) / 5.0f) % 72, j = (int)(el / 5.0f);
                    j = j > 17 ? 17 : j;
                    sum[i][j] += (px.r + px.g + px.b) / 3.0;
                    warm[i][j] += px.r - px.b;
                    cnt[i][j]++;
                }
            }
        }
    }
    for (i = 0; i < 72; i++)
        for (j = 0; j < 17; j++) {
            if (cnt[i][j] < 5)
                continue;
            if (sum[i][j] / cnt[i][j] > best)
                best = sum[i][j] / cnt[i][j], bi = i, bj = j;
            if (warm[i][j] / cnt[i][j] > bw)
                bw = warm[i][j] / cnt[i][j], wi = i, wj = j;
        }
    logMsg("sunfit: sky picture: brightest %.2f at azimuth %.0f elevation %.0f; warmest (r - b) %.2f at %.0f / %.0f", best,
           bi * 5.0 - 177.5, bj * 5.0 + 2.5, bw, wi * 5.0 - 177.5, wj * 5.0 + 2.5);
    {                               /* the band 5 .. 30 degrees round the horizon, its mean brightness every 30 degrees */
        char line[256];
        int p = 0;
        for (i = 0; i < 12; i++) {
            double a = 0;
            int c = 0;
            for (k = 0; k < 6; k++)
                for (j = 1; j < 6; j++)
                    a += sum[i * 6 + k][j], c += cnt[i * 6 + k][j];
            p += _snprintf(line + p, sizeof(line) - (size_t)p, " %i:%.2f", i * 30 - 165, c ? a / c : 0.0);
        }
        logMsg("sunfit: sky round the horizon (azimuth:brightness)%s", line);
    }
}

void nsunFitAid(const float *eye)
{
    static int done;
    float m[3], size;
    if (done || !getenv("RCCARSRE_SUNFIT") || !g_scene)
        return;
    done = 1;
    s_pt = (FITPT *)malloc(sizeof(FITPT) * FIT_MAX);
    if (!s_pt)
        return;
    if (sunMark(m, &size)) {
        float d[3] = {m[0] - eye[0], m[1] - eye[1], m[2] - eye[2]}, r = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        logMsg("sunfit: mark from the start %.1f %.1f %.1f: azimuth %.0f elevation %.0f, %.0f m", eye[0], eye[1], eye[2],
               atan2f(d[0], d[2]) / RAD, asinf(d[1] / r) / RAD, r);
    }
    skyBright(g_scene, eye);
    collect(g_scene, 0, 0);
    search(g_scene, "light maps, all faces");
    collect(g_scene, 0, 1);
    search(g_scene, "light maps, level ground");
    collect(g_scene, 1, 0);
    search(g_scene, "vertex colours, all faces");
    collect(g_scene, 1, 1);
    search(g_scene, "vertex colours, level ground");
    free(s_pt);
    s_pt = NULL;
}

#endif
