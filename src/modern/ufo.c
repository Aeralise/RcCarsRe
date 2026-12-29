/* The UFOs (not in the PC original; added 2026-12-03 for the extension mod's converted PS2 AREA51): the PS2 Smash
 * Cars' ufo::OBJ_UFO (SLES_518.00, ported from the disassembly; research\ps2\ps2_format.md "The UFOs"). A level
 * has them when Settings\ufo_<level model's name>.ini exists (a slider file: Values min max value, the value read):
 *   Count                  how many (AREA51: 5)
 *   X, Y, Z (cm)           the first one's centre; YStep (cm) added to Y for each further one (AREA51: -15 20 0, 2)
 *   Radius, MinDist (cm)   the ring around the centre its places are taken in (90 / 70 m)
 *   Width, Height (cm)     the sprite (4 x 3 m, standing on its place)
 *   Fade, Hidden, Shown (0.01 s)   the alpha's fade in / out, the hidden and the shown times (3 / 1 / 3 s)
 *   Speed (cm/s)           the flight's speed (7 m/s)
 *   Amp (cm), Freq (0.001 Hz)      the bobbing (1 m, 0.2 Hz)
 * (2026-12-29, the user's wish; not on the PS2; optional, only with [Graphics] LampLights=1:)
 *   Glow (0.01)            its own light: a soft halo and small lamps along its rim at night (0 or left out: none);
 *                          0.85 of it in a storm, none by day
 *   GlowR, GlowG, GlowB (0.01)     its colour (70 95 100)
 *   GlowLamps              the lamps on the rim's near side (5; 0: the halo only)
 *   GlowY (0.01)           the rim's height in the picture, from the top (50)
 * and its picture is the texture <level>_ufo (the extension mod's Textures\area51_ufo.png, the PS2's "ufo").
 * Each one (the PS2's states):
 *   HIDDEN for Hidden s -> ALPHASHOW: a new place on the ring (a random direction, MinDist .. Radius from the
 *   centre, at the centre's height), the alpha 0 -> 1 in Fade s -> SHOWN for Shown s -> at random (r < 0.6) FLY to
 *   a ring place at least 0.4 x Radius from the current one at Speed, then SHOWN again; else ALPHAHIDE (1 -> 0 in
 *   Fade s) -> HIDDEN. Its height bobs by Amp sin(2 pi Freq t); each starts at a random phase of its state.
 * Drawn per view as the PS2's: a quad standing on the place, Width wide along the camera's right made level, Height
 * tall, white at the alpha, additive (the PS2's rendCFG flags 0x80000005: its picture's black is not seen). Own
 * random numbers (the game's rand() is not touched). A network game with the added sync (netsync.c): the host's
 * decide - it sends a UFO's whole state when its state changes (guaranteed) and every 2 s; a client moves them the
 * same way but waits for the host where the PS2 rolls its dice (HIDDEN's and SHOWN's end). Else each machine alone. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gmload.h"
#include "rend.h"
#include "tex.h"
#include "csi.h"
#include "rhw.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "settings.h"
#include "ufo.h"
#include "netsync.h"
#include "modern.h"
#include "night.h"
#include "weather.h"
#include "mem.h"
#include "r3dscene.h"
#include "d3d8emu.h"

float raceClock(void);
static void bobStart(const char *level);
static void bobFrame(float dt);

#define UFO_MAX 16

enum { UFO_HIDDEN, UFO_ALPHASHOW, UFO_SHOWN, UFO_FLY, UFO_ALPHAHIDE };

typedef struct UFO {
    float centre[3];
    float pos[3];                   /* its place on the ring (before the bobbing) */
    float to[3];                    /* FLY: the target */
    float alpha;                    /* 0 .. 1 */
    float time;                     /* in the state */
    float bob;                      /* the bobbing's clock */
    int state;
} UFO;

static UFO s_ufo[UFO_MAX];
static int s_count;
static float s_radius, s_minDist, s_width, s_height, s_fade, s_hidden, s_shown, s_speed, s_amp, s_freq;
static TEXTURE *s_tex, *s_texGlow;
static float s_glow, s_glowCol[3], s_glowY;
static int s_glowLamps;
static unsigned s_seed = 0x5bd1e995u;
static int s_logged;

static float rnd(void)              /* 0 .. 1 */
{
    s_seed = s_seed * 1664525u + 1013904223u;
    return (float)(s_seed >> 8) * (1.0f / 16777216.0f);
}

static float key(const char *sec, const char *name, float def, float scale)
{
    int v;
    return setGetInt(sec, name, &v) ? (float)v * scale : def;
}

/* a place on the ring: a random direction, MinDist .. Radius from the centre */
static void ringPlace(const UFO *u, float *out)
{
    float a = rnd() * 6.2831853f, r = s_minDist + (s_radius - s_minDist) * rnd();
    out[0] = u->centre[0] + cosf(a) * r;
    out[1] = u->centre[1];
    out[2] = u->centre[2] + sinf(a) * r;
}

/* SHOWN's end: fly (r < 0.6) to a ring place at least 0.4 x Radius away, else fade out */
static void afterShown(UFO *u)
{
    if (rnd() < 0.6f) {
        int k;
        for (k = 0; k < 16; k++) {
            float dx, dz;
            ringPlace(u, u->to);
            dx = u->to[0] - u->pos[0], dz = u->to[2] - u->pos[2];
            if (dx * dx + dz * dz >= (0.4f * s_radius) * (0.4f * s_radius))
                break;
        }
        u->state = UFO_FLY;
    } else
        u->state = UFO_ALPHAHIDE;
    u->time = 0.0f;
}

static void step(UFO *u, float dt, int follow)
{
    u->time += dt;
    u->bob += dt;
    switch (u->state) {
    case UFO_HIDDEN:
        u->alpha = 0.0f;
        if (u->time >= s_hidden && !follow) {
            ringPlace(u, u->pos);
            u->state = UFO_ALPHASHOW, u->time = 0.0f;
        }
        break;
    case UFO_ALPHASHOW:
        u->alpha = s_fade > 0.0f ? u->time / s_fade : 1.0f;
        if (u->alpha >= 1.0f)
            u->alpha = 1.0f, u->state = UFO_SHOWN, u->time = 0.0f;
        break;
    case UFO_SHOWN:
        u->alpha = 1.0f;
        if (u->time >= s_shown && !follow)
            afterShown(u);
        break;
    case UFO_FLY: {
        float d[3] = {u->to[0] - u->pos[0], u->to[1] - u->pos[1], u->to[2] - u->pos[2]};
        float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), s = s_speed * dt;
        int k;
        if (l <= s || l < 1e-3f) {
            memcpy(u->pos, u->to, 12);
            u->state = UFO_SHOWN, u->time = 0.0f;
        } else
            for (k = 0; k < 3; k++)
                u->pos[k] += d[k] / l * s;
        break;
    }
    case UFO_ALPHAHIDE:
        u->alpha = s_fade > 0.0f ? 1.0f - u->time / s_fade : 0.0f;
        if (u->alpha <= 0.0f)
            u->alpha = 0.0f, u->state = UFO_HIDDEN, u->time = 0.0f;
        break;
    }
}

void ufoMapStart(const GMMAP *map)
{
    char sec[0x40], name[0x60];
    const char *level = map && map->model ? map->model->name : NULL, *path;
    int i;
    s_count = 0;
    s_tex = NULL;
    if (!level || !level[0])
        return;
    bobStart(level);
    _snprintf(sec, sizeof(sec), "ufo_%s", level);
    sec[sizeof(sec) - 1] = 0;
    if (!setHasSection(sec))
        return;
    s_count = (int)key(sec, "Count", 0.0f, 1.0f);
    if (s_count > UFO_MAX)
        s_count = UFO_MAX;
    if (s_count <= 0) {
        s_count = 0;
        return;
    }
    s_radius = key(sec, "Radius", 90.0f, 0.01f);
    s_minDist = key(sec, "MinDist", 70.0f, 0.01f);
    s_width = key(sec, "Width", 4.0f, 0.01f);
    s_height = key(sec, "Height", 3.0f, 0.01f);
    s_fade = key(sec, "Fade", 3.0f, 0.01f);
    s_hidden = key(sec, "Hidden", 1.0f, 0.01f);
    s_shown = key(sec, "Shown", 3.0f, 0.01f);
    s_speed = key(sec, "Speed", 7.0f, 0.01f);
    s_amp = key(sec, "Amp", 1.0f, 0.01f);
    s_freq = key(sec, "Freq", 0.2f, 0.001f);
    s_glow = 0.0f;
    s_texGlow = NULL;
#ifdef RC_NATIVE_RENDER
    if (g_modern.lampLights && (s_glow = key(sec, "Glow", 0.0f, 0.01f)) > 0.0f) {
        s_glowCol[0] = key(sec, "GlowR", 0.70f, 0.01f);
        s_glowCol[1] = key(sec, "GlowG", 0.95f, 0.01f);
        s_glowCol[2] = key(sec, "GlowB", 1.0f, 0.01f);
        s_glowLamps = (int)key(sec, "GlowLamps", 5.0f, 1.0f);
        s_glowLamps = s_glowLamps < 0 ? 0 : s_glowLamps > 16 ? 16 : s_glowLamps;
        s_glowY = key(sec, "GlowY", 0.5f, 0.01f);
        s_texGlow = nightGlowTexture();
    }
#endif
    memset(s_ufo, 0, sizeof(s_ufo));
    for (i = 0; i < s_count; i++) {
        UFO *u = &s_ufo[i];
        u->centre[0] = key(sec, "X", 0.0f, 0.01f);
        u->centre[1] = key(sec, "Y", 20.0f, 0.01f) + key(sec, "YStep", 0.0f, 0.01f) * (float)i;
        u->centre[2] = key(sec, "Z", 0.0f, 0.01f);
        u->state = (int)(rnd() * 5.0f) % 5;     /* (the PS2 starts each at a random phase) */
        u->time = rnd() * (u->state == UFO_HIDDEN ? s_hidden : u->state == UFO_SHOWN ? s_shown : s_fade);
        u->bob = rnd() * 10.0f;
        ringPlace(u, u->pos);
        if (u->state == UFO_FLY)
            ringPlace(u, u->to);
        u->alpha = u->state == UFO_HIDDEN ? 0.0f : u->state == UFO_ALPHASHOW ? u->time / s_fade :
                   u->state == UFO_ALPHAHIDE ? 1.0f - u->time / s_fade : 1.0f;
    }
    _snprintf(name, sizeof(name), "%s_ufo", level);
    name[sizeof(name) - 1] = 0;
    if (!(s_tex = texFind(name)) || !s_tex->pic) {
        csiPICTURE *pic = NULL;
        if ((path = texFindFile(name, NULL)) != NULL)
            pic = csiLoadPicture(path);
        if (!pic) {
            logErr("UFO: no texture %s; no UFOs on %s", name, level);
            s_count = 0;
            return;
        }
        if (!s_tex)
            s_tex = texCreate(name, 3, 0);
        if (!s_tex || !texSetPicture(s_tex, pic, 1)) {
            csiDestroyImage(pic);
            s_count = 0;
            return;
        }
        csiDestroyImage(pic);
        if (rhwIsActive())
            texLoad(s_tex, NULL);
    }
    logMsg("UFO: %i on %s (centre %.1f %.1f %.1f, ring %.0f .. %.0f m, %.1f x %.1f m, texture %s)", s_count, level,
           (double)s_ufo[0].centre[0], (double)s_ufo[0].centre[1], (double)s_ufo[0].centre[2], (double)s_minDist,
           (double)s_radius, (double)s_width, (double)s_height, name);
    s_logged = 0;
}

/* the host: a UFO's whole state {u8 state, float time, bob, alpha, pos[3], to[3]} */
static void tell(int i, int event)
{
    const UFO *u = &s_ufo[i];
    unsigned char b[37];
    b[0] = (unsigned char)u->state;
    memcpy(b + 1, &u->time, 4);
    memcpy(b + 5, &u->bob, 4);
    memcpy(b + 9, &u->alpha, 4);
    memcpy(b + 13, u->pos, 12);
    memcpy(b + 25, u->to, 12);
    if (event)
        netSyncEvent(NS_CLS_UFO, i, b, sizeof(b));
    else
        netSyncState(NS_CLS_UFO, i, b, sizeof(b));
}

/* a client (netsync.c): the host's state of a UFO */
void ufoNet(int i, const unsigned char *data, int len)
{
    UFO *u;
    if (i < 0 || i >= s_count || len < 37 || data[0] > UFO_ALPHAHIDE || !netSyncClient())
        return;
    u = &s_ufo[i];
    u->state = data[0];
    memcpy(&u->time, data + 1, 4);
    memcpy(&u->bob, data + 5, 4);
    memcpy(&u->alpha, data + 9, 4);
    memcpy(u->pos, data + 13, 12);
    memcpy(u->to, data + 25, 12);
}

/* ---- the crashed saucer's bob (2026-12-04): the PS2 tar::SYS_HDL_TARELKA OnTimer 0x2a37e0 moves its parts (scene
 * objects) to y = Y0 + DY sin(T t) (AREA51: Y0 -0.5, DY 0.5 m, T 0.03 rad/s - a 1 m bob every 209 s). On the PC
 * its parts are the converted level's static geometry: the vertices of the faces with a texture "<level>_tarelka*"
 * are moved instead (as plants.c moves the plants'), when Settings\tarelka_<level>.ini gives Y0, DY (cm) and T
 * (0.001 rad/s). Its clock is the race clock in a network game with the added sync, so every machine shows the same.
 * Not moved: the collision (the PS2's parts are not collidable either: Tarelka has spheres for its sound only). */
#define BOB_MAX 8

typedef struct {
    R3DOBJ *o;
    int n;
    int *idx;                       /* the moved vertices */
    float *rest;                    /* their y */
} BOBSET;

static BOBSET s_bob[BOB_MAX];
static int s_nBob, s_bobOn;
static const void *s_bobScene;
static float s_bobY0, s_bobDY, s_bobT, s_bobClock, s_bobLast;
static char s_bobTex[0x48];

static void bobFree(void)
{
    int i;
    for (i = 0; i < s_nBob; i++) {
        memFree(s_bob[i].idx);
        memFree(s_bob[i].rest);
    }
    memset(s_bob, 0, sizeof(s_bob));
    s_nBob = 0;
    s_bobScene = NULL;
}

static void bobStart(const char *level)
{
    char sec[0x40];
    bobFree();
    s_bobOn = 0;
    _snprintf(sec, sizeof(sec), "tarelka_%s", level);
    sec[sizeof(sec) - 1] = 0;
    if (!setHasSection(sec))
        return;
    s_bobY0 = key(sec, "Y0", -0.5f, 0.01f);
    s_bobDY = key(sec, "DY", 0.5f, 0.01f);
    s_bobT = key(sec, "T", 0.03f, 0.001f);
    _snprintf(s_bobTex, sizeof(s_bobTex), "%s_tarelka", level);
    s_bobTex[sizeof(s_bobTex) - 1] = 0;
    s_bobClock = 0.0f;
    s_bobLast = 1e9f;
    s_bobOn = 1;
}

static void bobGather(void)
{
    size_t pre = strlen(s_bobTex);
    int m, f, l, c, total = 0;
    unsigned char *mark;
    bobFree();
    s_bobScene = g_scene;
    for (m = 0; g_scene && g_scene->meshes && m < g_scene->nMeshes && s_nBob < BOB_MAX; m++) {
        R3DOBJ *o = g_scene->meshes[m];
        BOBSET *b = &s_bob[s_nBob];
        int n = 0, i;
        if (!o || o->inst || o->nFaces <= 0 || !o->faces || !o->verts || o->nVerts <= 0)
            continue;
        if (!(mark = (unsigned char *)memAlloc((unsigned)o->nVerts)))
            continue;
        memset(mark, 0, (size_t)o->nVerts);
        for (f = 0; f < o->nFaces; f++) {
            const R3DFACE *fc = &o->faces[f];
            int is = 0;
            for (l = 0; l < fc->nLayers && !is; l++)
                is = fc->tex && fc->tex[l] && !_strnicmp(fc->tex[l]->name, s_bobTex, pre);
            if (!is || !fc->idx)
                continue;
            for (c = 0; c < fc->n; c++)
                if (fc->idx[c] < o->nVerts && !mark[fc->idx[c]])
                    mark[fc->idx[c]] = 1, n++;
        }
        if (n && (b->idx = (int *)memAlloc((unsigned)n * sizeof(int))) != NULL &&
            (b->rest = (float *)memAlloc((unsigned)n * sizeof(float))) != NULL) {
            b->o = o;
            for (i = 0; i < o->nVerts; i++)
                if (mark[i]) {
                    b->idx[b->n] = i;
                    b->rest[b->n++] = o->verts[i][1];
                }
            total += b->n;
            s_nBob++;
        } else if (n) {
            memFree(b->idx);
            b->idx = NULL;
        }
        memFree(mark);
    }
    logMsg("UFO: the saucer's bob: %i vertices in %i mesh(es) (textures %s*; y %+.2f %+.2f sin(%.3f t))", total, s_nBob,
           s_bobTex, (double)s_bobY0, (double)s_bobDY, (double)s_bobT);
}

static void bobFrame(float dt)
{
    float t, y;
    int i, k;
    if (!s_bobOn)
        return;
    if (s_bobScene != g_scene)
        bobGather();
    if (!s_nBob)
        return;
    s_bobClock += dt;
    t = s_bobClock;
    if (netSyncOn()) {
        float rc = raceClock();
        if (rc > 0.5f && rc < 36000.0f)
            t = rc;
    }
    y = s_bobY0 + s_bobDY * sinf(s_bobT * t);
    if (fabsf(y - s_bobLast) < 0.002f)    /* (2 mm steps: the mesh is sent again only then) */
        return;
    s_bobLast = y;
    for (i = 0; i < s_nBob; i++) {
        BOBSET *b = &s_bob[i];
        for (k = 0; k < b->n; k++)
            if (b->idx[k] < b->o->nVerts)
                b->o->verts[b->idx[k]][1] = b->rest[k] + y;
        rendObjMark(b->o, 4);
    }
}

void ufoMapEnd(void)
{
    s_count = 0;
    s_tex = NULL;
    bobFree();
    s_bobOn = 0;
}

/* a round glow of half sizes hw x hh around c, upright, along the level right rt */
static void glowQuad(R3D_CAMERA *cam, const RENDMAT *m, const float *c, const float *rt, float hw, float hh, float a)
{
    static const float q[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    RENDVERTEX v[4];
    unsigned col = 0;
    int i, k;
    a = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
    for (k = 0; k < 3; k++) {
        float x = s_glowCol[k] < 0.0f ? 0.0f : s_glowCol[k] > 1.0f ? 1.0f : s_glowCol[k];
        col = col << 8 | (unsigned)(x * 255.0f + 0.5f);
    }
    memset(v, 0, sizeof(v));
    for (i = 0; i < 4; i++) {
        v[i].x = c[0] + rt[0] * q[i][0] * hw;
        v[i].y = c[1] + q[i][1] * hh;
        v[i].z = c[2] + rt[2] * q[i][0] * hw;
        v[i].u0 = 0.5f + 0.5f * q[i][0], v[i].v0 = 0.5f - 0.5f * q[i][1];
        v[i].color = (unsigned)(a * 255.0f + 0.5f) << 24 | col;
    }
    rendPolyWorld(cam, 4, v, 0, m);
}

/* a UFO's own light (the Glow keys): its hull in its lamps' light (its picture again), the halo round its rim, the small lamps along the rim's near side; p: its place */
static void glowDraw(R3D_CAMERA *cam, RENDMAT *m, const float *p, const float *rt, float alpha)
{
    float c[3], g = s_glow * alpha * (weatherNight() ? 1.0f : nightOn() ? 0.85f : 0.0f);
    int i;
    c[0] = p[0], c[1] = p[1] + s_height * 0.5f, c[2] = p[2];
    m->layer[0] = s_tex;
    rendSetState(m);
    glowQuad(cam, m, c, rt, s_width * 0.5f, s_height * 0.5f, 0.7f * g);
    m->layer[0] = s_texGlow;
    rendSetState(m);
    c[1] = p[1] + s_height * (1.0f - s_glowY);
    glowQuad(cam, m, c, rt, s_width * 0.95f, s_height * 0.6f, 0.35f * g);
    for (i = 0; i < s_glowLamps; i++) {
        float x = s_glowLamps > 1 ? -0.86f + 1.72f * (float)i / (float)(s_glowLamps - 1) : 0.0f, q[3];
        q[0] = c[0] + rt[0] * x * s_width * 0.5f;
        q[1] = c[1] - s_height * 0.07f * (1.0f - x * x);    /* (the rim's near side hangs a little) */
        q[2] = c[2] + rt[2] * x * s_width * 0.5f;
        glowQuad(cam, m, q, rt, s_width * 0.07f, s_width * 0.07f, 0.9f * g);
    }
}

void ufoViewDraw(R3D_CAMERA *cam, int index, int move)
{
    RENDVERTEX v[4];
    RENDMAT m;
    float rt[3], l;
    int i, k;
    unsigned fog, dens;
    float f;
    if (move && index == 0 && s_bobOn)  /* (the saucer's bob, once a frame) */
        bobFrame(g_gmp.idle ? 0.0f : (g_gmp.dt > 0.1f ? 0.1f : g_gmp.dt));
    if (!s_count || !cam || !s_tex)
        return;
    if (move && index == 0) {       /* (the first view moves them, once a frame) */
        float dt = g_gmp.idle ? 0.0f : g_gmp.dt;
        if (dt > 0.1f)
            dt = 0.1f;
        if (dt > 0.0f) {
            static float every;
            int follow = netSyncClient(), all = 0;
            if (netSyncHost() && (every -= dt) <= 0.0f)
                every = 2.0f, all = 1;
            for (i = 0; i < s_count; i++) {
                int was = s_ufo[i].state;
                step(&s_ufo[i], dt, follow);
                if (netSyncHost() && (all || s_ufo[i].state != was))
                    tell(i, s_ufo[i].state != was);
            }
        }
        if (s_logged < 3 && dt > 0.0f) {
            static float in;
            if ((in -= dt) <= 0.0f) {
                in = 5.0f;
                s_logged++;
                for (i = 0; i < s_count; i++)
                    logLevel(6, "UFO: %i state %i alpha %.2f at %.1f %.1f %.1f\n", i, s_ufo[i].state,
                             (double)s_ufo[i].alpha, (double)s_ufo[i].pos[0], (double)s_ufo[i].pos[1],
                             (double)s_ufo[i].pos[2]);
            }
        }
    }
    if (s_tex->pic && !(s_tex->state & TEXS_UPLOADED))
        texLoad(s_tex, NULL);
    camGetBasis(cam, NULL, NULL, rt, NULL);
    rt[1] = 0.0f;                   /* (r3dCalcVectorOrtho: the right made square to the world's up) */
    l = sqrtf(rt[0] * rt[0] + rt[2] * rt[2]);
    if (l < 1e-4f)
        return;
    rt[0] /= l, rt[2] /= l;
    memset(&m, 0, sizeof(m));
    m.flags = RENDF_BLEND | RENDF_BLEND_ADD;
    m.nLayers = 1;
    m.layer[0] = s_tex;
    rendSetState(&m);
    /* (2026-12-10, a player: "the UFOs appear as squares") the fog is mixed in before the blend (Direct3D 8's, as
     * d8d3d11.c emulates it): added, the picture's black became (1 - f) x FOGCOLOR - a hazy square on AREA51's sky.
     * With FOGCOLOR black an added draw fades out with the distance instead, as the PS2's (drv3d.c does the same for
     * its added passes); restored after the UFOs */
    fog = d8GetRenderState(D8RS_FOGCOLOR);
    d8SetRenderState(D8RS_FOGCOLOR, 0xff000000u);
    for (i = 0; i < s_count; i++) {
        const UFO *u = &s_ufo[i];
        float p[3], hw = s_width * 0.5f;
        unsigned a;
        if (u->alpha <= 0.004f)
            continue;
        p[0] = u->pos[0], p[2] = u->pos[2];
        p[1] = u->pos[1] + s_amp * sinf(6.2831853f * s_freq * u->bob);
        a = (unsigned)(u->alpha * 255.0f + 0.5f);
        memset(v, 0, sizeof(v));
        for (k = 0; k < 3; k++) {
            (&v[0].x)[k] = p[k] - rt[k] * hw;
            (&v[1].x)[k] = p[k] + rt[k] * hw;
            (&v[2].x)[k] = p[k] + rt[k] * hw;
            (&v[3].x)[k] = p[k] - rt[k] * hw;
        }
        v[2].y += s_height, v[3].y += s_height;
        v[0].u0 = 0.0f, v[0].v0 = 1.0f;
        v[1].u0 = 1.0f, v[1].v0 = 1.0f;
        v[2].u0 = 1.0f, v[2].v0 = 0.0f;
        v[3].u0 = 0.0f, v[3].v0 = 0.0f;
        for (k = 0; k < 4; k++)
            v[k].color = a << 24 | 0xffffffu;
        rendPolyWorld(cam, 4, v, 0, &m);
    }
    if (s_glow > 0.0f && s_texGlow && nightOn()) {
        if (s_texGlow->pic && !(s_texGlow->state & TEXS_UPLOADED))
            texLoad(s_texGlow, NULL);
        m.modern = REND_MOD_UNLIT;
        /* (a lamp is seen farther through the haze than the hull: a sixth of the fog's density, else the night's fog
         * hides them at the ring's 70 .. 90 m) */
        dens = d8GetRenderState(D8RS_FOGDENSITY);
        memcpy(&f, &dens, 4);
        f *= 0.16f;
        memcpy(&k, &f, 4);
        d8SetRenderState(D8RS_FOGDENSITY, (unsigned)k);
        for (i = 0; i < s_count; i++) {
            float p[3] = {s_ufo[i].pos[0], s_ufo[i].pos[1] + s_amp * sinf(6.2831853f * s_freq * s_ufo[i].bob), s_ufo[i].pos[2]};
            if (s_ufo[i].alpha > 0.004f)
                glowDraw(cam, &m, p, rt, s_ufo[i].alpha);
        }
        d8SetRenderState(D8RS_FOGDENSITY, dens);
    }
    d8SetRenderState(D8RS_FOGCOLOR, fog);
}
