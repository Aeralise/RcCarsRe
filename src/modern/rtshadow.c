/* Shadows=realtime (RcCarsRe.ini [Lighting]; not in the original, which has no rendered shadow and no light
 * direction for shadows: research\graphics\shadows.md, section 9 is this design).
 * A shadow map per view, in the Direct3D 11 layer (d3d8emu.c d8Shadow*):
 *  - casters: the dynamic objects only: every car (the AI's too) with its antenna, the stones, people, seagulls,
 *    crabs, dogs, road cars, guards, spiders and vultures. Their classes' own 0x68 draw is called once more per view with the light's view / projection, depth
 *    only (drv3d.c objDrawCaster), so each class keeps its own rules (shown, active, its range). The level itself
 *    is not a caster: its shadows are baked into the light maps.
 *  - the light: orthographic cascades (ShadowCascades, 1 .. 4, one layer of the map each, ShadowMapSize texels
 *    square, at most 4096 with more than one): the view's depth up to ShadowRange metres is split (ShadowSplit
 *    between the logarithmic and the even split), each slice of the view's frustum in its bounding sphere and that
 *    sphere in the cascade's square, so the near cascade's texels are small where the follow camera is close to
 *    the car and the square's size does not change when the camera turns. With one cascade: the first version's
 *    square of ShadowRange metres, its centre 0.45 x the range ahead of the camera in the x / z plane. Every
 *    square is moved in whole texels so the shadow edges do not crawl when the camera moves. The direction is
 *    fixed (ShadowAzimuth / ShadowElevation; the defaults 0 / 75 are the car light's CarLight AngleAzimuth /
 *    AngleElevation of carRender.ini, 0x4f9c10), or
 *    with ShadowDir=marker the direction from the middle of the level to its SUN_AF marker (the lens flare's sun,
 *    0x478fd0); both are logged at the level's start. A mod's Lua rc.sun (src\modern\luafx.c) replaces it while set.
 *  - receivers: the opaque base passes of the environment and of the instances (drv3d.c shadowReceive), once per
 *    pixel, from the finest cascade that holds the pixel (blended into the next one over the outer 5 % of its
 *    half side; the last one fades out at its edge); the filter: 16 compared taps on a disc of ShadowSoft cm (at
 *    least a texel of the cascade), so the edge is equally soft in every cascade, each tap's depth on the
 *    receiver's plane; the constant bias ShadowBias mm at the single map's texel, scaled with each cascade's
 *    texel; a shadow leaves `ambient` of the light; on a lightmapped face only as much as brings the light map's
 *    own value down to that (min(1, ambient / light map)), so a pixel in a baked shadow is not darkened twice.
 *    `ambient` is ShadowAmbient, or measured per level: the 15th percentile of the brightness of the level's light
 *    map pixels (about the level of its baked shadows: on beach_1 1 % of the pixels are below 0.24, 5 % below 0.31, 15 % below
 *    0.40, 30 % below 0.60, half below 0.94), held to 0.25 .. 0.8.
 *  - ShadowCasters=all (default; 2026-11-15, the user: "the realtime shadow goes through the walls", a car on the
 *    track over beach_3's tunnel shadowing its inside): the level's static meshes cast too (each cascade gets the
 *    ones whose bounding sphere reaches its square, whatever the view sees), so walls, roofs, the pier, rocks and
 *    the tunnel block the light. Left out: blended / hidden meshes (draw flag 1), the sea, meshes under a NOSHDW
 *    tag (the baked light maps were made without their shadow), the sky (a texture named sky*) and meshes never
 *    drawn (no buffers: the invisible hulls). The level's own baked shadows are not darkened twice by the light map
 *    rule above (min(1, ambient / light map)). The level's map only drops the dynamic casters' shadow; on a
 *    lightmapped receiver only as far as its own light map shows shade (full at `ambient`, none from 0.85 up: the
 *    shader's g_lmShade), because the light maps were baked with another sun - beach_2's gas station roof, seen by
 *    the realtime light between the car and the sunlit paving (lit in its light map), took the car's shadow away
 *    a few cm from where it showed (2026-11-20, the user's screenshots). ShadowCasters=dynamic: the dynamic objects
 *    only (the first version).
 *  - the light's depth range covers the level's whole extent along the light (its meshes' boxes, 20 m margin, at
 *    least 120 m), so casters outside the view between the sun and a receiver are in every cascade's map.
 *  - receivers facing away from the light (N.L <= 0 with the vertex normal, else the face's) take no shadow, with
 *    a soft ramp up to N.L = 0.2 (d3d8emu psmain, shEye).
 *  - the original's blob shadow is not added in this mode (shd.c shdAddSource).
 * Limits: beyond ShadowRange there is no shadow (the last cascade's edge fades out); alpha tested and blended
 * surfaces cast as solid / not at all; the casters are drawn once per cascade, the instances culled by the
 * cascade's area, the classes' own range rules still use the view's camera. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "geom.h"
#include "mod.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#ifdef RC_NATIVE_RENDER
#include "../native/nveg.h"
#include "../native/npropshadow.h"
#endif
#include "r3dscene.h"
#include "gmload.h"
#include "rend.h"
#include "drv.h"
#include "d3d8emu.h"
#include "racers.h"
#include "modern.h"
#include "modeitem.h"
#include "rtshadow.h"
#include "luafx.h"
#include "weather.h"
#include "night.h"
#ifdef RC_NATIVE_RENDER
#include "../native/nsun.h"
#endif

#define CLS_STONE GMP_FOURCC('S', 'T', 'O', 'N')
#define CLS_PEOPLE GMP_FOURCC('P', 'E', 'O', 'P')
#define CLS_SEAGULL GMP_FOURCC('G', 'U', 'L', 'L')
#define CLS_CRAB GMP_FOURCC('C', 'R', 'A', 'B')

#define DEPTH_HALF 60.0f            /* the light's depth range is twice this, centred on the map's centre */

static float s_toLight[3] = {0.0f, 1.0f, 0.0f};    /* unit, from the ground to the light */
static int s_luaSun;                /* s_toLight is a Lua script's rc.sun (luaSun below) */
static float s_ambient = 0.5f;
static int s_levelReady, s_pending;
static int s_haveMarker;            /* the level's SUN_AF marker gave a usable direction */
static float s_markerDir[3];
static int s_logged;
static int s_debug = -1, s_debugN;
/* ShadowCasters=all: the level's casting meshes, their bounding spheres; the level's extent along the light */
#define LVL_CAST_MAX 8192
static R3DOBJ *s_lvlCast[LVL_CAST_MAX];
static float s_lvlSphere[LVL_CAST_MAX][4];
static unsigned char s_lvlHull[LVL_CAST_MAX];     /* never drawn: no lamp shadow */
static int s_lvlN;
static float s_zLo, s_zHi;          /* the level's boxes along z = -toLight (m); s_zLo > s_zHi: none */
#define DEPTH_MARGIN 20.0f

static void normalize(float *v)
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-12f)
        v[0] /= l, v[1] /= l, v[2] /= l;
}

static void cross(const float *a, const float *b, float *o)
{
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

static float dot(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void dirFromAngles(float azimuth, float elevation, float *out)
{
    float a = azimuth * 0.017453292f, e = elevation * 0.017453292f;
    out[0] = sinf(a) * cosf(e);
    out[1] = sinf(e);
    out[2] = cosf(a) * cosf(e);
}

static void anglesFromDir(const float *d, float *azimuth, float *elevation)
{
    *azimuth = atan2f(d[0], d[2]) * 57.29578f;
    *elevation = asinf(d[1] < -1.0f ? -1.0f : d[1] > 1.0f ? 1.0f : d[1]) * 57.29578f;
}

/* the light left in a shadow, from the level's light maps: every light map texture of the environment's faces
 * once, the mean of r, g, b of its pixels (the black ones left out) into a histogram; the 15th percentile */
static float measureAmbient(R3DSCENE *s, int *nTex, float *median)
{
    static TEXTURE *seen[512];
    static unsigned hist[256];
    unsigned total = 0, acc = 0, want;
    int n = 0, m, f, l, k, x, y, p15 = -1, p50 = -1;
    memset(hist, 0, sizeof(hist));
    for (m = 0; s->meshes && m < s->nMeshes; m++) {
        const R3DOBJ *o = s->meshes[m];
        if (!o || o->inst || !o->faces)
            continue;
        for (f = 0; f < o->nFaces; f++) {
            const R3DFACE *fc = &o->faces[f];
            for (l = 0; l < fc->nLayers; l++) {
                TEXTURE *t = fc->tex[l];
                const csiPICTURE *pic;
                if (fc->slot[l] != 0x10 || !t || !t->pic || !t->pic->mip[0])    /* LM_1 with a picture */
                    continue;
                for (k = 0; k < n && seen[k] != t; k++)
                    ;
                if (k < n || n >= 512)
                    continue;
                seen[n++] = t;
                pic = t->pic;
                for (y = 0; y < (int)pic->h.height; y++)
                    for (x = 0; x < (int)pic->h.width; x++) {
                        imPIXEL px = {0.0f, 0.0f, 0.0f, 0.0f};
                        int v;
                        csiGetImPixel(pic, x, y, 0, &px);
                        v = (int)((px.r + px.g + px.b) * (255.0f / 3.0f) + 0.5f);
                        if (v < 8)      /* the unused parts of a light map page are black */
                            continue;
                        hist[v > 255 ? 255 : v]++;
                        total++;
                    }
            }
        }
    }
    *nTex = n;
    *median = 1.0f;
    if (!total)
        return -1.0f;
    want = (unsigned)((double)total * 0.15);
    for (k = 0; k < 256; k++) {
        acc += hist[k];
        if (p15 < 0 && acc >= want)
            p15 = k;
        if (p50 < 0 && acc >= total / 2)
            p50 = k;
    }
    {                               /* (the distribution in the log: the brightness below which 1, 5, 10 .. % lie) */
        static const int pct[8] = {1, 5, 10, 15, 20, 30, 50, 80};
        int at[8], j;
        for (j = 0; j < 8; j++) {
            unsigned w = (unsigned)((double)total * pct[j] / 100.0), a = 0;
            for (k = 0; k < 255 && (a += hist[k]) < w; k++)
                ;
            at[j] = k;
        }
        logLevel(5, "rtshadow: light map brightness at 1 / 5 / 10 / 15 / 20 / 30 / 50 / 80 %%: %i %i %i %i %i %i %i "
                    "%i (of 255, %u pixels)\n", at[0], at[1], at[2], at[3], at[4], at[5], at[6], at[7], total);
    }
    *median = (float)p50 / 255.0f;
    return (float)p15 / 255.0f;
}

/* a level is loaded (GMP_INIT_MAP: its database is still in memory, its environment is converted): the SUN_AF
 * marker's direction is worked out now; the darkness at the first view (the textures are in by then) */
void rtShadowLevel(void)
{
    GMMAP *map = gmGetMap();
    MODOBJ *top = map ? (map->model ? map->model : map->root) : NULL, *mark;
    s_levelReady = 0;
    s_logged = 0;
    s_pending = 1;
    s_haveMarker = 0;
#ifdef RC_NATIVE_RENDER
    nsunLevel();                    /* (native renderer: the track's one sun, nsun.c) */
#endif
    /* (the marker is also read for texture depth's light, texdepth.c texDepthLevel, and for the Godot export,
     * lvlexport.c: the level's model is gone by the time it runs) */
    if ((g_modern.shadows != SHADOWS_REALTIME && !d8TexDepthEnabled() && !getenv("RCCARSRE_EXPORT")) || !g_scene)
        return;
    mark = top ? modFindName(top, "SUN_AF", MOD_MARK, 0) : NULL;
    if (mark) {
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}, c[3], d[3], az, el;
        const float *p = modMarkPos(mark);
        int m, k;
        for (m = 0; g_scene->meshes && m < g_scene->nMeshes; m++) {
            const R3DOBJ *o = g_scene->meshes[m];
            if (!o || o->inst || !o->nFaces)
                continue;
            for (k = 0; k < 3; k++) {
                if (o->bbox[k] < lo[k])
                    lo[k] = o->bbox[k];
                if (o->bbox[3 + k] > hi[k])
                    hi[k] = o->bbox[3 + k];
            }
        }
        if (lo[0] <= hi[0]) {
            for (k = 0; k < 3; k++) {
                c[k] = (lo[k] + hi[k]) * 0.5f;
                d[k] = p[k] - c[k];
            }
            d[1] = p[1] - lo[1];        /* the height over the level's lowest point */
            normalize(d);
            anglesFromDir(d, &az, &el);
            s_haveMarker = el >= 5.0f;
            memcpy(s_markerDir, d, sizeof(d));
            logMsg("rtshadow: SUN_AF marker at %.2f %.2f %.2f, the level's middle %.2f %.2f %.2f (lowest %.2f): "
                   "azimuth %.1f elevation %.1f%s",
                   p[0], p[1], p[2], c[0], c[1], c[2], lo[1], az, el, s_haveMarker ? "" : " (too low to use)");
        }
    } else {
        logMsg("rtshadow: the level has no SUN_AF marker (level model %s)", top ? top->name : "-");
    }
}

static int nameHas(const char *s, const char *what)
{
    size_t n = strlen(what);
    for (; *s; s++)
        if (!_strnicmp(s, what, n))
            return 1;
    return 0;
}

/* a sky-like texture: sky*, and on a converted PS2 level (its textures carry the level's prefix, research\ps2
 * ps2level2sb.py SKYLIKE) <level>_sky*, <level>_clouds*, <level>_backdrop*. Their dome encloses the whole level, so
 * as a caster it put every receiver into the level's shade and dropped every dynamic shadow there (2026-12-04, the
 * user: the animals' shadows; neither the cars nor the animals had one on ps2_texas) */
static int skyLike(const char *name)
{
    const char *u = strchr(name, '_');
    if (!_strnicmp(name, "sky", 3))
        return 1;
    return u && (!_strnicmp(u + 1, "sky", 3) || !_strnicmp(u + 1, "clouds", 6) || !_strnicmp(u + 1, "backdrop", 8));
}

/* a level mesh casts (ShadowCasters=all): not blended / hidden, not the sea, not under a NOSHDW tag, not the sky */
static int castsLevel(const R3DOBJ *o, int tagged)
{
    const R3DOBJ *p;
    int f, l;
    if (!o || o->inst || o->nFaces <= 0 || (o->draw & 1))
        return 0;
    if (g_drvIsSea && g_drvIsSea(o))
        return 0;
    for (p = o; p && !tagged; p = p->parent)
        if (nameHas(p->name, "NOSHDW"))
            return 0;
    for (f = 0; f < o->nFaces && f < 8; f++)
        for (l = 0; l < o->faces[f].nLayers; l++)
            if (o->faces[f].tex[l] && skyLike(o->faces[f].tex[l]->name))
                return 0;
    return 1;
}

static int castsStatic(const R3DOBJ *o)
{
    return castsLevel(o, 0);
}

/* an invisible collision hull: no face has a picture (2026-12-30: the one round beach_1's rubber ring laid dark panels on it in
 * the head lamps) */
static int hullMesh(const R3DOBJ *o)
{
    int f, l;
    for (f = 0; f < o->nFaces; f++)
        for (l = 0; l < o->faces[f].nLayers; l++)
            if (o->faces[f].tex[l])
                return 0;
    return 1;
}

/* the level's casters and its extent along the light (z = -toLight) */
static void levelCasters(void)
{
    float z[3] = {-s_toLight[0], -s_toLight[1], -s_toLight[2]};
    int m, k, skipped = 0;
    s_lvlN = 0;
    s_zLo = 1e30f;
    s_zHi = -1e30f;
#ifdef RC_NATIVE_RENDER
    npropFree();                    /* ([Lighting] PropShadows) */
#endif
    for (m = 0; g_scene->meshes && m < g_scene->nMeshes; m++) {
        R3DOBJ *o = g_scene->meshes[m];
        float c[3], r = 0.0f;
        if (!o || o->inst || o->nFaces <= 0 || !(o->bbox[0] <= o->bbox[3]))
            continue;
        for (k = 0; k < 8; k++) {   /* the extent: every mesh (receivers too) */
            float p[3], d;
            p[0] = o->bbox[k & 1 ? 3 : 0], p[1] = o->bbox[k & 2 ? 4 : 1], p[2] = o->bbox[k & 4 ? 5 : 2];
            d = dot(p, z);
            if (d < s_zLo)
                s_zLo = d;
            if (d > s_zHi)
                s_zHi = d;
        }
#ifdef RC_NATIVE_RENDER
        if (g_modern.shadowCasters == SHADOWCAST_ALL) {
            npropGrid(o);
            if (!castsStatic(o) && castsLevel(o, 1))    /* (a NOSHDW tag: its props cast all the same) */
                npropMesh(o);
        }
#endif
        if (!castsStatic(o) || s_lvlN >= LVL_CAST_MAX) {
            logLevel(5, "rtshadow: left out %s (draw 0x%x, %i faces, %s; box %.1f %.1f %.1f .. %.1f %.1f %.1f)\n", o->name, o->draw,
                     o->nFaces, o->faces[0].nLayers && o->faces[0].tex[0] ? o->faces[0].tex[0]->name : "-", o->bbox[0], o->bbox[1],
                     o->bbox[2], o->bbox[3], o->bbox[4], o->bbox[5]);
            skipped++;
            continue;
        }
        for (k = 0; k < 3; k++) {
            float h = (o->bbox[3 + k] - o->bbox[k]) * 0.5f;
            c[k] = o->bbox[k] + h;
            r += h * h;
        }
        logLevel(5, "rtshadow: level caster %s (%i faces, box %.1f %.1f %.1f .. %.1f %.1f %.1f)\n", o->name, o->nFaces,
                 o->bbox[0], o->bbox[1], o->bbox[2], o->bbox[3], o->bbox[4], o->bbox[5]);
        s_lvlCast[s_lvlN] = o;
        s_lvlHull[s_lvlN] = (unsigned char)hullMesh(o);
        memcpy(s_lvlSphere[s_lvlN], c, sizeof(c));
        s_lvlSphere[s_lvlN][3] = sqrtf(r);
        s_lvlN++;
#ifdef RC_NATIVE_RENDER
        if (g_modern.shadowCasters == SHADOWCAST_ALL)
            npropMesh(o);
#endif
    }
#ifdef RC_NATIVE_RENDER
    npropBuild();
#endif
    logMsg("rtshadow: ShadowCasters=%s: %i level mesh(es) can cast, %i left out; the level along the light %.1f .. "
           "%.1f m", g_modern.shadowCasters == SHADOWCAST_ALL ? "all" : "dynamic", s_lvlN, skipped, s_zLo, s_zHi);
}

/* test aid (rebuild only, off unless set; gmscene.c once a frame): RCCARSRE_SSAOTOGGLE=<s> switches SSAO,
 * RCCARSRE_CASTTOGGLE=<s> ShadowCasters all / dynamic every s seconds; the mean frame time of each half logged */
void rtShadowFrame(void)
{
    static int checked, period[2];
    static double last, winStart[2], sum[2];
    static int frames[2];
    LARGE_INTEGER f, c;
    double t, dt;
    int k;
    if (!checked) {
        char v[16];
        checked = 1;
        period[0] = platGetEnv("RCCARSRE_SSAOTOGGLE", v, sizeof(v)) ? atoi(v) : 0;
        period[1] = platGetEnv("RCCARSRE_CASTTOGGLE", v, sizeof(v)) ? atoi(v) : 0;
    }
    if (period[0] <= 0 && period[1] <= 0)
        return;
    f.QuadPart = platCounterFreq();
    c.QuadPart = platCounter();
    t = (double)c.QuadPart / (double)f.QuadPart;
    dt = last > 0.0 ? t - last : 0.0;
    last = t;
    for (k = 0; k < 2; k++) {       /* 0: SSAO, 1: ShadowCasters; each its own windows */
        if (period[k] <= 0)
            continue;
        if (winStart[k] <= 0.0) {
            winStart[k] = t;
            sum[k] = 0.0;
            frames[k] = 0;
            continue;
        }
        if (dt > 0.0 && dt < 0.5) {
            sum[k] += dt;
            frames[k]++;
        }
        if (t - winStart[k] < (double)period[k])
            continue;
        if (k == 0) {
            logMsg("rtshadow: test: SSAO %s for %.1f s: %i frames, mean frame time %.3f ms (until frame %i)",
                   g_modern.ssao ? "on" : "OFF", t - winStart[k], frames[k],
                   frames[k] ? sum[k] * 1000.0 / frames[k] : 0.0, d8FrameNo());
            g_modern.ssao = !g_modern.ssao;
        } else {
            logMsg("rtshadow: test: ShadowCasters=%s for %.1f s: %i frames, mean frame time %.3f ms (until frame %i)",
                   g_modern.shadowCasters == SHADOWCAST_ALL ? "all" : "DYNAMIC", t - winStart[k], frames[k],
                   frames[k] ? sum[k] * 1000.0 / frames[k] : 0.0, d8FrameNo());
            g_modern.shadowCasters = g_modern.shadowCasters == SHADOWCAST_ALL ? SHADOWCAST_DYNAMIC : SHADOWCAST_ALL;
        }
        winStart[k] = t;
        sum[k] = 0.0;
        frames[k] = 0;
    }
}

/* test aid (rebuild only, off unless RCCARSRE_PEOPCAM=1; gmscene.c drawView): view 0's camera circles the person
 * nearest to it when the aid starts (2 m away, 1.1 m up, looking at 0.8 m up, one turn in 20 s); 1: moved */
int rtShadowCamAid(R3D_CAMERA *cam, int view, R3D_CAMERA *saved)
{
    static int checked, on, pick = -1;
    static double t0;
    LARGE_INTEGER f, c;
    float eye[3], at[3], p[3], a;
    double t;
    int i;
    if (!checked) {
        char v[8];
        checked = 1;
        on = platGetEnv("RCCARSRE_PEOPCAM", v, sizeof(v)) && atoi(v) > 0;
    }
    if (!on || view != 0 || !cam || !g_scene)
        return 0;
    if (pick < 0 || !g_scene->instances[pick].magic || g_scene->instances[pick].clsId != CLS_PEOPLE) {
        float best = 1e30f, cp[3];
        mtxGetPos(cam->world, cp);
        pick = -1;
        for (i = 0; i < R3D_INSTANCES; i++) {
            const R3DINST *in = &g_scene->instances[i];
            float d;
            if (!in->magic || !in->addr || in->clsId != CLS_PEOPLE)
                continue;
            d = (in->matrix[12] - cp[0]) * (in->matrix[12] - cp[0]) + (in->matrix[14] - cp[2]) * (in->matrix[14] - cp[2]);
            if (d < best)
                best = d, pick = i;
        }
        if (pick < 0)
            return 0;
        logMsg("rtshadow: test: RCCARSRE_PEOPCAM: person instance %i at %.2f %.2f %.2f", pick,
               g_scene->instances[pick].matrix[12], g_scene->instances[pick].matrix[13],
               g_scene->instances[pick].matrix[14]);
    }
    f.QuadPart = platCounterFreq();
    c.QuadPart = platCounter();
    t = (double)c.QuadPart / (double)f.QuadPart;
    if (t0 <= 0.0)
        t0 = t;
    mtxGetPos(g_scene->instances[pick].matrix, p);
    *saved = *cam;
    a = (float)((t - t0) * 6.2831853 / 20.0);
    eye[0] = p[0] + 2.0f * cosf(a);
    eye[1] = p[1] + 1.1f;
    eye[2] = p[2] + 2.0f * sinf(a);
    at[0] = p[0];
    at[1] = p[1] + 0.8f;
    at[2] = p[2];
    camSetPos(cam, eye[0], eye[1], eye[2]);
    camLookAt(cam, at);
    camUpdate(cam);
    return 1;
}

/* the characters (people, dogs, guards, spiders, crabs, seagulls, vultures): their own caster map, which they do not
 * take themselves */
int rtShadowIsCharacter(unsigned cls)
{
    return cls == CLS_PEOPLE || cls == CLS_SEAGULL || cls == CLS_CRAB || cls == GMP_FOURCC('D', 'O', 'G', '$') ||
           cls == GMP_FOURCC('G', 'U', 'A', 'M') || cls == GMP_FOURCC('S', 'P', 'D', 'R') ||
           cls == GMP_FOURCC('V', 'U', 'L', 'T');
}

/* the light's direction and the shadows' darkness for the level */
static void levelSetup(void)
{
    float az, el, measured, median = 1.0f;
    int nTex = 0, haveMarker = s_haveMarker;
    s_pending = 0;
    dirFromAngles(g_modern.shadowAzimuth, g_modern.shadowElevation, s_toLight);
    if (g_modern.shadowDirMarker && haveMarker) {
        memcpy(s_toLight, s_markerDir, sizeof(s_toLight));
        /* [Lighting] ShadowMinElevation (2026-11-15: a low marker sun stretched the shadows far and the level hid
         * them in many places): the marker's direction around the vertical, raised to at least this height */
        anglesFromDir(s_toLight, &az, &el);
        if (el < g_modern.shadowMinElevation)
            dirFromAngles(az, g_modern.shadowMinElevation, s_toLight);
    }
#ifdef RC_NATIVE_RENDER
    if (nsunLevelDir(s_toLight))    /* (native renderer: Volumetrics / Sky, the sun the player sees) */
        logMsg("rtshadow: the light comes from the track's sun (nsun.c)");
#endif
    anglesFromDir(s_toLight, &az, &el);
    if (weatherOvercast()) {        /* (modern Weather, 2026-12-03, the user: no sunshine's shadows in the rain) an
                                     * overcast sky lights from above: the light near the zenith (88 degrees, the
                                     * azimuth kept so the light's axes stay defined), the shadows faint and soft
                                     * below (the darkness and the filter's radius in rtShadowView) */
        dirFromAngles(az, 88.0f, s_toLight);
        anglesFromDir(s_toLight, &az, &el);
    }
    logMsg("rtshadow: light direction azimuth %.1f elevation %.1f (%s; fixed: ShadowAzimuth %.1f ShadowElevation "
           "%.1f)", az, el, g_modern.shadowDirMarker && haveMarker ? "from the marker" : "fixed",
           (double)g_modern.shadowAzimuth, (double)g_modern.shadowElevation);
    measured = measureAmbient(g_scene, &nTex, &median);
    if (g_modern.shadowAmbient >= 0.0f) {
        s_ambient = g_modern.shadowAmbient;
    } else if (measured < 0.0f) {
        s_ambient = 0.5f;
    } else {
        s_ambient = measured < 0.25f ? 0.25f : measured > 0.8f ? 0.8f : measured;
    }
    if (weatherOvercast())          /* (modern Weather: the sky's diffuse light - 40 % of the sunny shadow's darkness) */
        s_ambient = 1.0f - (1.0f - s_ambient) * 0.4f;
    logMsg("rtshadow: %i light map(s): 15th percentile %.3f, median %.3f; a shadow leaves %.3f of the light (%s)",
           nTex, measured, median, s_ambient, g_modern.shadowAmbient >= 0.0f ? "ShadowAmbient" : "measured");
    levelCasters();
    s_levelReady = 1;
}

/* texture depth (texdepth.c): the level's SUN_AF marker direction (unit, to the sun; 1 when the level has a usable
 * one, read by rtShadowLevel), and the realtime shadow's light while Shadows=realtime has set it up (1) */
int rtShadowMarkerDir(float *out)
{
    if (!s_haveMarker)
        return 0;
    memcpy(out, s_markerDir, sizeof(s_markerDir));
    return 1;
}

int rtShadowLightDir(float *out)
{
    if (!s_levelReady || g_modern.shadows != SHADOWS_REALTIME)
        return 0;
    memcpy(out, s_toLight, sizeof(s_toLight));
    return 1;
}

/* (modern Lua rc.graphics) Shadows switched to realtime while a level runs: its set-up (the marker, the light, the
 * casters) as at the level's start, unless it was made already (a level started with realtime, or an earlier
 * switch); the shadow map's textures are made by the first rtShadowView (d8ShadowBegin) and kept */
void rtShadowRuntime(void)
{
    if (!s_levelReady && g_scene && gmGetMap())  /* (a level begun without: its marker was not read) */
        rtShadowLevel();
}

void rtShadowLevelEnd(void)
{
    s_levelReady = 0;
    s_pending = 0;
    s_luaSun = 0;
    s_lvlN = 0;
#ifdef RC_NATIVE_RENDER
    npropFree();
#endif
    g_drvShadowRecv = 0;
    g_drvShadowCast = 0;
}

/* the light's view (rows as D3DXMatrixLookAtLH makes them, from the three axes) and orthographic projection */
static void lightMatrices(const float *eye, const float *x, const float *y, const float *z, float size, float depth,
                          float *view, float *proj)
{
    view[0] = x[0], view[1] = y[0], view[2] = z[0], view[3] = 0.0f;
    view[4] = x[1], view[5] = y[1], view[6] = z[1], view[7] = 0.0f;
    view[8] = x[2], view[9] = y[2], view[10] = z[2], view[11] = 0.0f;
    view[12] = -dot(x, eye), view[13] = -dot(y, eye), view[14] = -dot(z, eye), view[15] = 1.0f;
    memset(proj, 0, 16 * sizeof(float));
    proj[0] = 2.0f / size;
    proj[5] = 2.0f / size;
    proj[10] = 1.0f / depth;
    proj[15] = 1.0f;
}

/* (2026-12-04) a head lamp's perspective view / projection (Direct3D's, row vectors): from pos along dir, the half
 * angle half (rad), depth 0 at LAMP_NEAR .. 1 at range; vp: their product (world -> clip) */
#define LAMP_NEAR 0.03f
static void lampMatrices(const float *pos, const float *dir, float half, float range, float *view, float *proj,
                         float *vp)
{
    static const float up0[3] = {0.0f, 1.0f, 0.0f}, up1[3] = {1.0f, 0.0f, 0.0f};
    float x[3], y[3], z[3] = {dir[0], dir[1], dir[2]}, f = 1.0f / tanf(half), q;
    int i, j, k;
    normalize(z);
    cross(fabsf(z[1]) < 0.99f ? up0 : up1, z, x);
    normalize(x);
    cross(z, x, y);
    view[0] = x[0], view[1] = y[0], view[2] = z[0], view[3] = 0.0f;
    view[4] = x[1], view[5] = y[1], view[6] = z[1], view[7] = 0.0f;
    view[8] = x[2], view[9] = y[2], view[10] = z[2], view[11] = 0.0f;
    view[12] = -dot(x, pos), view[13] = -dot(y, pos), view[14] = -dot(z, pos), view[15] = 1.0f;
    if (range < LAMP_NEAR * 10.0f)
        range = LAMP_NEAR * 10.0f;
    q = range / (range - LAMP_NEAR);
    memset(proj, 0, 16 * sizeof(float));
    proj[0] = f;
    proj[5] = f;
    proj[10] = q;
    proj[11] = 1.0f;
    proj[14] = -LAMP_NEAR * q;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            float a = 0.0f;
            for (k = 0; k < 4; k++)
                a += view[i * 4 + k] * proj[k * 4 + j];
            vp[i * 4 + j] = a;
        }
}

/* the cascades' squares: with one, the first version's square of ShadowRange 0.45 x the range ahead of the camera in
 * the x / z plane; with more, the view's depth from its near plane to ShadowRange split between the logarithmic and
 * the even split (ShadowSplit: the logarithmic one's weight), each slice of the view's frustum in the bounding sphere
 * of its eight corners (the sphere's size depends on the field of view only, so the square does not change size when
 * the camera turns: no shimmering) and that sphere in the square. centre: the square's middle (world), side: m. */
static void cascadeFit(const R3D_CAMERA *cam, const float *eye, int n, float range, float centre[][3], float *side,
                       float *splits)
{
    float dir[3], l, tx, ty, k2, zn, a, b, cz, r0, r1;
    int c, k;
    camGetDir(cam, dir);
    if (n == 1) {
        dir[1] = 0.0f;
        l = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
        if (l > 1e-4f)
            dir[0] /= l, dir[2] /= l;
        else
            dir[0] = dir[2] = 0.0f;
        for (k = 0; k < 3; k++)
            centre[0][k] = eye[k] + dir[k] * range * 0.45f;
        side[0] = range;
        splits[0] = 0.0f;
        splits[1] = range;
        return;
    }
    normalize(dir);
    /* the half field of view's tangents from the view's projection (drv3d.c camBegin: x is mirrored there) */
    tx = fabsf(cam->proj[0]) > 1e-6f ? 1.0f / fabsf(cam->proj[0]) : 1.0f;
    ty = fabsf(cam->proj[5]) > 1e-6f ? 1.0f / fabsf(cam->proj[5]) : 1.0f;
    k2 = tx * tx + ty * ty;
    zn = cam->zn > 0.01f ? cam->zn : 0.01f;
    if (zn > range * 0.25f)
        zn = range * 0.25f;
    for (c = 0; c <= n; c++) {
        float f = (float)c / (float)n, lg = zn * powf(range / zn, f), lin = zn + (range - zn) * f;
        splits[c] = g_modern.shadowSplit * lg + (1.0f - g_modern.shadowSplit) * lin;
    }
    splits[0] = zn;
    splits[n] = range;
    for (c = 0; c < n; c++) {
        a = splits[c];
        b = splits[c + 1];
        /* the sphere's centre on the view's axis, as far from the near corners as from the far ones */
        cz = (a + b) * (1.0f + k2) * 0.5f;
        if (cz > b)
            cz = b;
        r0 = sqrtf((cz - a) * (cz - a) + a * a * k2);
        r1 = sqrtf((b - cz) * (b - cz) + b * b * k2);
        for (k = 0; k < 3; k++)
            centre[c][k] = eye[k] + dir[k] * cz;
        side[c] = 2.0f * (r0 > r1 ? r0 : r1);
    }
}

static int s_viewMapOk;             /* the last rtShadowView made its map (VR's second eye takes it) */

/* the mods' Lua rc.sun (src\modern\luafx.c): the level's direction kept while a script's is used; the level's
 * extent along the light measured again for a changed direction (the casters' list does not depend on it) */
static float s_levelToLight[3];

static void lightExtent(void)
{
    float z[3] = {-s_toLight[0], -s_toLight[1], -s_toLight[2]};
    int m, k;
    s_zLo = 1e30f;
    s_zHi = -1e30f;
    for (m = 0; g_scene->meshes && m < g_scene->nMeshes; m++) {
        const R3DOBJ *o = g_scene->meshes[m];
        if (!o || o->inst || o->nFaces <= 0 || !(o->bbox[0] <= o->bbox[3]))
            continue;
        for (k = 0; k < 8; k++) {
            float p[3], d;
            p[0] = o->bbox[k & 1 ? 3 : 0], p[1] = o->bbox[k & 2 ? 4 : 1], p[2] = o->bbox[k & 4 ? 5 : 2];
            d = dot(p, z);
            if (d < s_zLo)
                s_zLo = d;
            if (d > s_zHi)
                s_zHi = d;
        }
    }
}

static void luaSun(void)
{
    const float *d = luaFxSunDir();
    if (d) {
        if (!s_luaSun)
            memcpy(s_levelToLight, s_toLight, sizeof(s_toLight));
        if (!s_luaSun || fabsf(d[0] - s_toLight[0]) + fabsf(d[1] - s_toLight[1]) + fabsf(d[2] - s_toLight[2]) > 1e-4f) {
            memcpy(s_toLight, d, sizeof(s_toLight));
            lightExtent();
        }
        s_luaSun = 1;
    } else if (s_luaSun) {
        memcpy(s_toLight, s_levelToLight, sizeof(s_toLight));
        lightExtent();
        s_luaSun = 0;
    }
}

/* a view's camera pass has begun (rendCamBegin): its shadow map's cascades are drawn and the receivers switched
 * on */
void rtShadowView(R3D_CAMERA *cam)
{
    static const float up0[3] = {0.0f, 0.0f, 1.0f}, up1[3] = {1.0f, 0.0f, 0.0f};
    float eye[3], centre[SHADOW_CASCADES_MAX][3], side[SHADOW_CASCADES_MAX], splits[SHADOW_CASCADES_MAX + 1],
          x[3], y[3], z[3], basis[16], range = g_modern.shadowRange, refTexel, soft, depth, zNear;
    float viewC[SHADOW_CASCADES_MAX][16], projC[SHADOW_CASCADES_MAX][16];
    D8SHADOWCASCADES cb;
    NLAMPSHADOW lamp[2];
    float lampV[2][16], lampP[2][16], lampVP[2][16];
    int size = g_modern.shadowMapSize, n = g_modern.shadowCascades, c, i, k, nl = 0, lampLayers = 0;
    g_drvShadowRecv = 0;
    s_viewMapOk = 0;
    if (g_modern.shadows != SHADOWS_REALTIME || !g_scene || !cam)
        return;
    if (s_pending)
        levelSetup();
    if (!s_levelReady)
        return;
    luaSun();                       /* (modern Lua rc.sun: a script's direction, or the level's again) */
    if (d8TexDepthEnabled())        /* (texture depth's relief follows the shadow's light) */
        d8TexDepthLight(s_toLight);
    if (n < 1)
        n = 1;
    if (n > SHADOW_CASCADES_MAX)
        n = SHADOW_CASCADES_MAX;
    if (n > 1 && size > 4096)       /* the layers' memory: 64 MB a 4096 layer, 256 MB an 8192 one */
        size = 4096;
    refTexel = range / (float)g_modern.shadowMapSize;   /* the single map's texel: ShadowBias's reference */
    soft = g_modern.shadowSoft * 0.01f;                 /* the filter's radius, cm -> m */
    if (weatherOvercast())                              /* (modern Weather: an overcast sky's soft edges) */
        soft *= 4.0f;
    mtxGetPos(cam->world, eye);
    cascadeFit(cam, eye, n, range, centre, side, splits);
    /* the light's axes do not depend on the camera; each square's centre goes to a whole texel along x and y */
    z[0] = -s_toLight[0], z[1] = -s_toLight[1], z[2] = -s_toLight[2];
    cross(fabsf(z[2]) < 0.99f ? up0 : up1, z, x);
    normalize(x);
    cross(z, x, y);
    memset(basis, 0, sizeof(basis));       /* world -> the light's axes (metres), the receivers' light space */
    basis[0] = x[0], basis[1] = y[0], basis[2] = z[0];
    basis[4] = x[1], basis[5] = y[1], basis[6] = z[1];
    basis[8] = x[2], basis[9] = y[2], basis[10] = z[2];
    basis[15] = 1.0f;
    memset(&cb, 0, sizeof(cb));
    /* the depth range: the level's extent along the light with a margin (casters outside the view between the sun
     * and the receivers included), at least the first version's 2 x DEPTH_HALF around the view */
    if (s_zLo <= s_zHi) {
        zNear = s_zLo - DEPTH_MARGIN;
        depth = s_zHi + DEPTH_MARGIN - zNear;
        if (dot(eye, z) - DEPTH_HALF < zNear)
            zNear = dot(eye, z) - DEPTH_HALF;
        if (dot(eye, z) + DEPTH_HALF > zNear + depth)
            depth = dot(eye, z) + DEPTH_HALF - zNear;
    } else {
        zNear = dot(eye, z) - DEPTH_HALF;
        depth = DEPTH_HALF * 2.0f;
    }
    for (c = 0; c < n; c++) {
        float texel = side[c] / (float)size, cx = dot(centre[c], x), cy = dot(centre[c], y), sx, sy, e[3], rad;
        sx = floorf(cx / texel) * texel - cx;
        sy = floorf(cy / texel) * texel - cy;
        for (k = 0; k < 3; k++)
            centre[c][k] += x[k] * sx + y[k] * sy;
        {
            float back = dot(centre[c], z) - zNear;     /* the eye on the depth range's near end */
            for (k = 0; k < 3; k++)
                e[k] = centre[c][k] + s_toLight[k] * back;
        }
        lightMatrices(e, x, y, z, side[c], depth, viewC[c], projC[c]);
        rad = soft > texel ? soft : texel;
        cb.casc[c][0] = dot(centre[c], x);
        cb.casc[c][1] = dot(centre[c], y);
        cb.casc[c][2] = 1.0f / side[c];
        cb.casc[c][3] = dot(z, e);
        cb.cascB[c][0] = g_modern.shadowBias * 0.001f * (texel / refTexel) / depth;
        cb.cascB[c][1] = rad / side[c];
        cb.cascB[c][2] = (rad + texel) / side[c];
        cb.cascB[c][3] = rad + texel;   /* ShadowSelf: the instances' normal offset (m) */
    }
    cb.misc[0] = (float)n;
    cb.misc[1] = 1.0f / depth;
    cb.eye[0] = dot(eye, x), cb.eye[1] = dot(eye, y), cb.eye[2] = dot(eye, z), cb.eye[3] = 1.0f;
    cb.misc[2] = 0.05f;             /* the blend band: the outer 5 % of a cascade's half side */
    cb.misc[3] = 4.0f;              /* the receiver plane's slope at most 4 (76 degrees from the light's axis) */
    d8GpuTimer(D8GT_SHADOW, 0);     /* (RCCARSRE_GPUTIME only) */
    /* (2026-12-04, modern Night / Storm: LampShadows=1) the head lamps of the two racers nearest to the eye: a layer
     * each after the cascades (always two while the lamps are on, so the map is not made again when a car comes or
     * goes), a perspective view from the lamps, their car left out */
    if (nightOn() && g_modern.lampShadows) {
        lampLayers = 2;
        nl = nightLampShadows(eye, lamp, 2);
        for (k = 0; k < nl; k++)
            lampMatrices(lamp[k].pos, lamp[k].dir, lamp[k].halfAngle, lamp[k].range, lampV[k], lampP[k], lampVP[k]);
    }
    if (!d8ShadowBegin(size, n + lampLayers, basis))
        return;
    g_drvShadowCast = 1;
    g_drvShadowCastN = 0;
    for (c = 0; c < n; c++) {
        /* the same casters for every cascade; the instances culled by the square's circle */
        d8ShadowLayer(c, viewC[c], projC[c]);
        rendCasterPass(1, centre[c], side[c] * 0.7072f);
        racersCast(cam);
        for (i = 0; i < R3D_INSTANCES; i++) {
            R3DINST *inst = &g_scene->instances[i];
            if (!inst->magic || !inst->addr)
                continue;
            if (rtShadowIsCharacter(inst->clsId) && d8ShadowExtraSize(1) > 0) {
                /* a character into the characters' map: everything but the characters takes it (no character
                 * shadows itself; the ground under its feet keeps its shadow) */
                d8ShadowExtraLayer(1);
                gmpSendMsg(inst->addr, 0x68, cam, NULL);
                d8ShadowExtraLayer(-1);
            } else if (inst->clsId == CLS_STONE || inst->clsId == GMP_FOURCC('R', 'D', 'C', 'R') ||
                       inst->clsId == MODEITEM_CLASS)       /* (the game modes' pickups, modeitem.c) */
                gmpSendMsg(inst->addr, 0x68, cam, NULL);
            else if (rtShadowIsCharacter(inst->clsId))
                gmpSendMsg(inst->addr, 0x68, cam, NULL);
        }
        rendCasterPass(0, NULL, 0.0f);
#ifdef RC_NATIVE_RENDER
        /* ([Lighting] PropShadows) the level's furniture, sunshades, barrels .. into the same map */
        if (g_modern.shadowCasters == SHADOWCAST_ALL)
            npropCast(x, y, z, cb.casc[c][0], cb.casc[c][1], side[c] * 0.5f, 0.01f + 2.5f * side[c] / (float)size);
        /* ([Nature] Foliage) the trees and bushes that reach the last square, their leaves' holes left out, into a
         * map of their own (nveg.c) */
        if (c == n - 1 && g_modern.foliage && g_modern.materials && nrFoliageShadow(1)) {
            nvegCast(x, y, cb.casc[c][0], cb.casc[c][1], side[c] * 0.5f);
            nrFoliageShadow(0);
        }
#endif
        /* ShadowCasters=all: the level's meshes that reach the square, into the level's own map (it only masks the
         * dynamic shadows: the level's own shade is the light maps', whose sun is not this light) */
        if (g_modern.shadowCasters == SHADOWCAST_ALL && d8ShadowExtraSize(0) > 0) {
            float qx = cb.casc[c][0], qy = cb.casc[c][1], h = side[c] * 0.5f;
            d8ShadowExtraLayer(0);
            for (i = 0; i < s_lvlN; i++) {
                const float *sp = s_lvlSphere[i];
                float px = dot(sp, x), py = dot(sp, y);
                if (fabsf(px - qx) > h + sp[3] || fabsf(py - qy) > h + sp[3])
                    continue;
#ifdef RC_NATIVE_RENDER
                if (npropRest(s_lvlCast[i]))    /* (PropShadows: without its props) */
                    continue;
#endif
                drvCastStatic(s_lvlCast[i]);
            }
            d8ShadowExtraLayer(-1);
        }
    }
    for (k = 0; k < nl; k++) {      /* the lamps' layers: every caster within their reach but their own car */
        float mid[3], r = lamp[k].range * (0.5f + tanf(lamp[k].halfAngle));
        for (i = 0; i < 3; i++)
            mid[i] = lamp[k].pos[i] + lamp[k].dir[i] * lamp[k].range * 0.5f;
        d8ShadowLayer(n + k, lampV[k], lampP[k]);
        rendCasterPass(1, mid, r);
        racersCastExcept(cam, racersCar(lamp[k].racer));
        for (i = 0; i < R3D_INSTANCES; i++) {
            R3DINST *inst = &g_scene->instances[i];
            if (!inst->magic || !inst->addr)
                continue;
            if (inst->clsId == CLS_STONE || inst->clsId == GMP_FOURCC('R', 'D', 'C', 'R') ||
                inst->clsId == MODEITEM_CLASS || rtShadowIsCharacter(inst->clsId))
                gmpSendMsg(inst->addr, 0x68, cam, NULL);
        }
        rendCasterPass(0, NULL, 0.0f);
        for (i = 0; i < s_lvlN; i++) {  /* (the level's walls and the like: into the lamp's own layer) */
            const float *sp = s_lvlSphere[i];
            float dx = sp[0] - mid[0], dy = sp[1] - mid[1], dz = sp[2] - mid[2];
            if (!s_lvlHull[i] && dx * dx + dy * dy + dz * dz < (r + sp[3]) * (r + sp[3]))
                drvCastStatic(s_lvlCast[i]);
        }
    }
    cb.stat[2] = d8ShadowExtraSize(1) > 0 ? 1.0f : 0.0f;
    if (g_modern.shadowCasters == SHADOWCAST_ALL && d8ShadowExtraSize(0) > 0) {
        cb.stat[0] = 1.0f / (float)d8ShadowExtraSize(0);
        cb.stat[1] = 0.08f;             /* 8 cm: the receiver's own surface in the level's map is not an occluder */
    }
    g_drvShadowCast = 0;
    d8ShadowEnd();
    d8GpuTimer(D8GT_SHADOW, 1);
    d8ShadowParams(s_ambient, &cb);
    d8PointLightsShadow((const float(*)[16])lampVP, nl, n, 1.0f / (float)size, 2e-5f);  /* (ptlight.c sends them) */
    g_drvShadowRecv = 1;
    s_viewMapOk = 1;
    if (!s_logged) {
        s_logged = 1;
        for (i = 0; i < R3D_INSTANCES; i++) {   /* (what casts nothing) */
            const R3DINST *q = &g_scene->instances[i];
            if (q->magic && (!q->addr || !(q->clsId == CLS_STONE || q->clsId == GMP_FOURCC('R', 'D', 'C', 'R') ||
                                           q->clsId == MODEITEM_CLASS || rtShadowIsCharacter(q->clsId))))
                logLevel(5, "rtshadow: instance %s casts nothing here (class 0x%x%s)\n", q->root ? q->root->name : "-", q->clsId,
                         q->addr ? "" : ", no address");
        }
        logMsg("rtshadow: first map: %i cascade(s) of %i x %i texels (ShadowRange %.1f m, ShadowSoft %.2f cm, "
               "ShadowSplit %.2f)", n, size, size, range, (double)g_modern.shadowSoft, (double)g_modern.shadowSplit);
        for (c = 0; c < n; c++)
            logMsg("rtshadow:   cascade %i: view depth %.2f .. %.2f m, square %.2f m (%.3f cm a texel), filter radius "
                   "%.3f cm, bias %.3f mm, centre %.2f %.2f %.2f", c, splits[c], splits[c + 1], side[c],
                   side[c] / (float)size * 100.0f, cb.cascB[c][1] * side[c] * 100.0f,
                   cb.cascB[c][0] * depth * 1000.0f, centre[c][0], centre[c][1], centre[c][2]);
    }
    /* debug aid: RCCARSRE_SHADOWDEBUG=<n>: every n-th map of the first 20 x n is read back and described */
    if (s_debug < 0) {
        char num[16];
        s_debug = platGetEnv("RCCARSRE_SHADOWDEBUG", num, sizeof(num)) && atoi(num) > 0 ? atoi(num) : 0;
    }
    if (s_debug && s_debugN < 20 * s_debug && s_debugN++ % s_debug == 0)
        for (c = 0; c < n; c++) {
            int covered = 0;
            float lo = 1.0f;
            if (d8ShadowStats(c, &covered, &lo))
                logMsg("rtshadow: map %i cascade %i: %i caster object(s) drawn in all, %i texel(s) covered, nearest "
                       "depth %.4f, centre %.2f %.2f %.2f", s_debugN - 1, c, g_drvShadowCastN, covered, lo,
                       centre[c][0], centre[c][1], centre[c][2]);
        }
}

/* VR (src\modern\vr.c): the second eye's camera pass of view 0 takes the map the first eye's drew (the receivers
 * on when it was made: the cascades were fitted to the first eye, 6.4 cm away) */
void rtShadowViewAgain(void)
{
    g_drvShadowRecv = s_viewMapOk;
}

/* the view's camera pass ends */
void rtShadowViewEnd(void)
{
    g_drvShadowRecv = 0;
}
