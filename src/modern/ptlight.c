/* PointLights=1 (RcCarsRe.ini [Lighting], experimental, added 2026-11-15 "only as a test"; not in the original, which
 * draws its lamps at their texture's full brightness and has no light of theirs on anything but the baked light maps:
 * research\reimpl\compatibility_notes.md, the oil lanterns of beach_3).
 *  - the sources, found by the level meshes' names at the level's start (research\graphics\rendering_pipeline.md
 *    section 13): an oil lantern's glass (a mesh TRANSP*glass* with an ancestor named *lamp* / *kirogaz*: beach_3
 *    lampa_LAMPA / 3 / 4 and LAMPA, country_1 LAMPA__0, country_2 KIROGAZ_1 .. 10, country_3 LAMPA / 1 / 2) is a warm
 *    orange flame at the glass's centre; beach_2's bulbs (lampochka*, meshes with faces) a warm white bulb that
 *    hardly flickers. Lights closer than 0.25 m to one already found are the same light (glass3 / glass4,
 *    lampochka11 / 12); the glass / bulb meshes themselves glow (an emissive colour) while the option is on.
 *  - per view: the PL_VIEW_MAX (32; 16 before the Night) lights nearest to the camera within PL_VIEW_DIST m, their colour x
 *    PointLightGain x the flicker (two octaves of value noise at 3 and 6 Hz, PointLightFlicker deep; a bulb a tenth)
 *    to the shader (d3d8emu.c d8PointLightsSet); each drawn object gets the mask of the lights whose range reaches
 *    its bounding sphere (an instance's sphere, else its world box's), drv3d.c objDraw.
 *  - no shadows from these lights; the reflection passes (Reflections=realtime) are drawn without them.
 * Test aids (rebuild only, off unless set): RCCARSRE_PTLCAM=<n | all> puts view 0's camera on a circle of 2 m around
 * lamp n (1 .. in the log's order; all: each lamp 16 s in turn); RCCARSRE_PTLTOGGLE=<s> switches the lights off and
 * on every s seconds and logs the mean frame time of each half (the frame time with and without them in one run).
 * A mod's own lights (API 1.26, rc.addLight; 2026-12-13, the user: "a light placed in Blender works in the game"):
 * point and spot lights of a level, each with its colour, reach and (a spot) direction and cone, registered when the
 * mod's script loads and taken when that level starts, whatever PointLights says; they light the level as the lamps
 * do (by day: the light added over the level's own; at Night: over the night's), with no flicker and no glowing mesh;
 * the lit shader is switched on for such a level (d8PointLightShader) and off again after it. No mod light: as before.
 * native renderer only for now (RC_NATIVE_RENDER, the user's rule 2026-12-13 "build it into the test exe first"): in the Vulkan build
 * no mod light is ever kept, so every path below runs as before. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "gm.h"
#include "plat.h"
#include "geom.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "drv.h"
#include "d3d8emu.h"
#include "modern.h"
#include "ptlight.h"
#include "luafx.h"
#include "night.h"
#include "gmload.h"
#include "weather.h"
#ifdef RC_NATIVE_RENDER
#include "material.h"
#include "mem.h"
#include "texdepth.h"
#define PL_LAMP_REACH 1.5f          /* (LampLights: a lamp's reach by PointLightRange) */
#endif

#define PL_MAX 64                   /* lights of a level */
#define PL_GLOW_MAX 128             /* meshes that glow */
#define PL_VIEW_MAX D8_POINTLIGHTS  /* lights per view */
#define PL_VIEW_DIST 80.0f          /* a light farther from the camera is left out of the view */
#define PL_SAME 0.25f               /* two lights nearer than this are one */
#define PL_WRAP 0.2f                /* the least N.L: faces turned away still get a little */
#define PL_GLOW 0.35f               /* the glass's emissive colour: this x the light's colour x its flicker */

enum { PL_FLAME, PL_BULB, PL_MOD };
#define PL_MOD_MAX 64               /* a mod's own lights (rc.addLight), all levels */

typedef struct PLIGHT {
    float pos[3];
    float col[3];
    float flicker;                  /* the flicker's depth */
    unsigned seed;
    int kind;
    float range;                    /* its reach (m): the lamps' PointLightRange, a mod light's own */
    float lift;                     /* (LampLights) how far its light was put above the lamp */
    float gain;                     /* ... and its own strength (0: 1) */
    int night;                      /* (LampLights) lampDay = 0: out by day */
    float crowd;                    /* (LampLights) how much the other lamps reach over its place: weaker by 1 / (1 + it) */
    float dir[4];                   /* a mod's spot light: its direction and cos(the cone's edge); 0: a point light */
    char name[64];
} PLIGHT;

typedef struct PLMOD {              /* rc.addLight */
    char level[32];
    float pos[3], col[3], range, dir[4];
} PLMOD;

static PLMOD s_mod[PL_MOD_MAX];
static int s_nMod;
static int s_modLevel;              /* the level's mod lights (they are in s_l) */
static int s_modShader;             /* the lit shader was switched on for them */

int g_drvPointLights;               /* the view's lights are set: objDraw gives the passes their masks */

static PLIGHT s_l[PL_MAX];
static int s_n;
static struct { const R3DOBJ *o; int light; } s_glow[PL_GLOW_MAX];
static int s_nGlow;
static int s_view[PL_VIEW_MAX];     /* the view's lights (indices into s_l) */
static float s_viewPos[PL_VIEW_MAX][4], s_viewCol[PL_VIEW_MAX][4];
static float s_viewDir[PL_VIEW_MAX][4];   /* (modern Night) the spot lights' directions (0: a point light) */
static int s_nView;
static double s_t0;                 /* the level's start (s) */
static int s_off;                   /* RCCARSRE_PTLTOGGLE: the lights are off for now */

#define PL_FLASH_MAX 4              /* short lights (ptLightFlash) at once */
static struct { float pos[3], col[3], range; double t0, life; } s_flash[PL_FLASH_MAX];

/* the modern effects' clock (modern.c): the flicker stands while the race is paused */
static double now(void)
{
    return modernClock();
}

static int ciHas(const char *s, const char *what)
{
    size_t n = strlen(what);
    for (; *s; s++)
        if (!_strnicmp(s, what, n))
            return 1;
    return 0;
}

/* the lamp the glass belongs to: the nearest ancestor named *lamp*, else *kirogaz* (NULL: none) */
static const R3DOBJ *lampAncestor(const R3DOBJ *o)
{
    const R3DOBJ *k = NULL;
    int depth;
    for (o = o->parent, depth = 0; o && depth < 8; o = o->parent, depth++) {
        if (ciHas(o->name, "lamp"))
            return o;
        if (!k && ciHas(o->name, "kirogaz"))
            k = o;
    }
    return k;
}

static void addGlow(const R3DOBJ *o, int light)
{
    if (s_nGlow < PL_GLOW_MAX && o->nFaces > 0) {
        s_glow[s_nGlow].o = o;
        s_glow[s_nGlow++].light = light;
    }
}

static int addLight(const R3DOBJ *o, int kind, const R3DOBJ *lamp)
{
    const R3DOBJ *ch;
    float c[3];
    int k, i;
    for (k = 0; k < 3; k++)
        c[k] = (o->bbox[k] + o->bbox[3 + k]) * 0.5f;
    for (i = 0; i < s_n; i++) {
        float dx = s_l[i].pos[0] - c[0], dy = s_l[i].pos[1] - s_l[i].lift - c[1], dz = s_l[i].pos[2] - c[2];
        if (dx * dx + dy * dy + dz * dz < PL_SAME * PL_SAME)
            break;
    }
    if (i == s_n) {
        PLIGHT *l;
        if (s_n >= PL_MAX)
            return -1;
        l = &s_l[s_n++];
        memcpy(l->pos, c, sizeof(c));
        l->kind = kind;
        if (kind == PL_FLAME) {     /* an oil flame: warm orange */
            l->col[0] = 1.0f, l->col[1] = 0.55f, l->col[2] = 0.22f;
            l->flicker = g_modern.pointLightFlicker;
        } else {                    /* a bulb: warm white, a tenth of the flicker */
            l->col[0] = 1.0f, l->col[1] = 0.86f, l->col[2] = 0.62f;
            l->flicker = g_modern.pointLightFlicker * 0.1f;
        }
        l->seed = 0x9e3779b9u * (unsigned)(i + 1);
        l->range = g_modern.pointLightRange;
        l->lift = l->gain = 0.0f;
#ifdef RC_NATIVE_RENDER
        /* (LampLights: a lamp that lies on the ground - its glass wider than high, beach_3's LAMPA -: its light would only
         * graze the ground; it is put 60 cm higher) */
        if (g_modern.lampLights && kind == PL_FLAME && o->nFaces > 0 &&
            o->bbox[4] - o->bbox[1] < 0.8f * ((o->bbox[3] - o->bbox[0] > o->bbox[5] - o->bbox[2]) ?
                                              o->bbox[3] - o->bbox[0] : o->bbox[5] - o->bbox[2])) {
            l->pos[1] += l->lift = 0.6f;
            l->gain = 1.5f;         /* (seen flat from so low, the ground gets little of it) */
            logMsg("ptlight: %s lies on the ground: its light 60 cm higher", o->name);
        }
#endif
        memset(l->dir, 0, sizeof(l->dir));
        strncpy(l->name, lamp ? lamp->name : o->name, sizeof(l->name) - 1);
        l->name[sizeof(l->name) - 1] = 0;
        logMsg("ptlight: light %i: %s at %.2f %.2f %.2f (%s, from %s, %i faces)", s_n, l->name, c[0], c[1], c[2],
               kind == PL_FLAME ? "oil flame" : "bulb", o->name, o->nFaces);
    }
    /* the glowing meshes: the glass / bulb itself, and its children (beach_3's lampa_LAMPA* glass has no faces of
     * its own: they are in its child polySurface459x) */
    addGlow(o, i);
    if ((ch = o->child) != NULL)    /* (the siblings are a ring) */
        do {
            addGlow(ch, i);
            ch = ch->next;
        } while (ch && ch != o->child);
    return i;
}

/* the level's name as rc.addLight names it: the file's name without its folder and .sb */
static int levelIs(const char *mapName, const char *level)
{
    const char *b = mapName, *s;
    size_t n;
    for (s = mapName; *s; s++)
        if (*s == '\\' || *s == '/')
            b = s + 1;
    n = strlen(b);
    if (n > 3 && !_stricmp(b + n - 3, ".sb"))
        n -= 3;
    return strlen(level) == n && !_strnicmp(b, level, n);
}

/* a mod's light (rc.addLight): kept for its level; the same place again (a reloaded script) replaces it; -1 full */
int ptLightModAdd(const char *level, const float *pos, const float *rgb, float range, const float *dir,
                  float cosEdge)
{
#ifdef RC_NATIVE_RENDER
    PLMOD *l;
    int i;
    for (i = 0; i < s_nMod; i++)
        if (!_stricmp(s_mod[i].level, level) && fabsf(s_mod[i].pos[0] - pos[0]) < 0.01f &&
            fabsf(s_mod[i].pos[1] - pos[1]) < 0.01f && fabsf(s_mod[i].pos[2] - pos[2]) < 0.01f)
            break;
    if (i == s_nMod && s_nMod >= PL_MOD_MAX)
        return -1;
    l = &s_mod[i];
    if (i == s_nMod)
        s_nMod++;
    memset(l, 0, sizeof(*l));
    strncpy(l->level, level, sizeof(l->level) - 1);
    memcpy(l->pos, pos, sizeof(l->pos));
    memcpy(l->col, rgb, sizeof(l->col));
    l->range = range;
    if (dir) {
        float n = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (n > 1e-6f) {
            l->dir[0] = dir[0] / n, l->dir[1] = dir[1] / n, l->dir[2] = dir[2] / n;
            l->dir[3] = cosEdge;
        }
    }
    return i;
#else
    (void)level, (void)pos, (void)rgb, (void)range, (void)dir, (void)cosEdge;
    return -1;
#endif
}

/* the level's mod lights into the lights (before its lamps) */
static void modLights(void)
{
    GMMAP *map = gmGetMap();
    int i;
    s_modLevel = 0;
    if (!map || !s_nMod)
        return;
    for (i = 0; i < s_nMod && s_n < PL_MAX; i++) {
        PLIGHT *l;
        if (!levelIs(map->name, s_mod[i].level))
            continue;
        l = &s_l[s_n++];
        memset(l, 0, sizeof(*l));
        memcpy(l->pos, s_mod[i].pos, sizeof(l->pos));
        memcpy(l->col, s_mod[i].col, sizeof(l->col));
        memcpy(l->dir, s_mod[i].dir, sizeof(l->dir));
        l->range = s_mod[i].range;
        l->kind = PL_MOD;
        sprintf(l->name, "mod light %i", s_modLevel + 1);
        s_modLevel++;
    }
    if (!s_modLevel)
        return;
    logMsg("ptlight: %i light(s) of the mods (rc.addLight) for %s", s_modLevel, map->name);
    if (!g_modern.pointLights) {
        s_modShader = d8PointLightShader(1);
        if (!s_modShader)
            logMsg("ptlight: the lit shader is not there (both [Lighting] PointLights and Weather off): the mods' "
                   "lights stay dark");
    }
}

int ptLightModActive(void)
{
    return s_modLevel > 0;
}

#ifdef RC_NATIVE_RENDER
/* ([Lighting] LampLights, native renderer; 2026-12-28) the lamps beyond the oil lanterns and beach_2's bulbs: a mesh named
 * like a lamp (lamp, fonar, svet, lantern, projector, prozhektor, beacon, mayak; not the glass of a window, not a
 * lamp's shade or post alone: those have "stolb" / "post") gets a warm white light just under its top */
static int lampLike(const char *nm)
{
    static const char *const yes[] = {"lamp", "fonar", "svet", "lantern", "projector", "prozhektor", "beacon",
                                      "mayak", "projektor"};
    size_t i;
    if (ciHas(nm, "stolb") || ciHas(nm, "post") || ciHas(nm, "shadow") || ciHas(nm, "_shd"))
        return 0;
    for (i = 0; i < sizeof(yes) / sizeof(yes[0]); i++)
        if (ciHas(nm, yes[i]))
            return 1;
    return 0;
}

/* a light is there already (in the mesh's box, 10 cm around) */
static int lampNear(const R3DOBJ *o)
{
    int i, k;
    for (i = 0; i < s_n; i++) {
        for (k = 0; k < 3 && s_l[i].pos[k] > o->bbox[k] - 0.1f && s_l[i].pos[k] < o->bbox[3 + k] + 0.1f; k++)
            ;
        if (k == 3)
            return 1;
    }
    return 0;
}

static int addLampTop(const R3DOBJ *o)
{
    int i = addLight(o, PL_BULB, NULL), k;
    float top;
    if (i < 0 || i != s_n - 1)
        return i;
    top = o->bbox[4] - 0.1f * (o->bbox[4] - o->bbox[1]);
    s_l[i].pos[1] = top;
    for (k = 0; k < 3; k++)
        s_l[i].col[k] = k == 0 ? 1.0f : k == 1 ? 0.9f : 0.72f;
    return i;
}

/* (LampLights) the lamps a mod's materials.ini names by their glass (lamp=1; a converted level has no telling mesh
 * names and may hold many lamps in one mesh): faces with such a texture within 40 cm of each other are one lamp (chained:
 * a long tube stays one), its light in the middle of the group's box; lampRange, lampColour as the material says */
#define TL_MAX 4096
static int texLamps(void)
{
    typedef struct { float c[3], col[3], lo[3], hi[3]; int root; MATDEF md; const char *name, *tex; } TLFACE;
    TLFACE *f = (TLFACE *)memAlloc(sizeof(TLFACE) * TL_MAX);
    int m, i, j, k, n = 0, n0 = s_n;
    if (!f)
        return 0;
    for (m = 0; m < g_scene->nMeshes && n < TL_MAX; m++) {
        const R3DOBJ *o = g_scene->meshes[m];
        if (!o || (o->flags & 6) || !o->faces || !o->verts)
            continue;
        for (i = 0; i < o->nFaces && n < TL_MAX; i++) {
            const R3DFACE *fc = &o->faces[i];
            TLFACE *t = &f[n];
            float uv[2] = {0, 0};
            int l;
            if (!fc->n || !matOfFace(o, i, &t->md) || (t->md.flags & (MATF_LAMP | MATF_LAMPDARK)) != MATF_LAMP)
                continue;
            for (k = 0; k < 3; k++)
                t->c[k] = 0.0f, t->lo[k] = 1e30f, t->hi[k] = -1e30f;
            for (j = 0; j < fc->n; j++)
                for (k = 0; k < 3; k++) {
                    float v = o->verts[fc->idx[j]][k];
                    t->c[k] += v / (float)fc->n;
                    t->lo[k] = v < t->lo[k] ? v : t->lo[k], t->hi[k] = v > t->hi[k] ? v : t->hi[k];
                }
            memcpy(t->col, t->md.lampCol, sizeof(t->col));
            if (t->col[0] < 0.0f) {     /* (lampColour = texture: the picture's colour in the face's middle) */
                t->col[0] = 1.0f, t->col[1] = 0.84f, t->col[2] = 0.6f;
                for (l = 0; fc->tex && l < fc->nLayers; l++)
                    if (fc->tex[l] && !(fc->tex[l]->state & 0x10) && fc->uv) {
                        for (j = 0; j < fc->n; j++)
                            uv[0] += o->uvs[fc->uv[j * fc->nAll + l]][0] / (float)fc->n, uv[1] += o->uvs[fc->uv[j * fc->nAll + l]][1] / (float)fc->n;
                        texMatColour(fc->tex[l], uv[0], uv[1], t->col);
                        break;
                    }
            } else if (t->col[0] + t->col[1] + t->col[2] <= 0.0f)
                t->col[0] = 1.0f, t->col[1] = 0.84f, t->col[2] = 0.6f;
            t->root = n;
            t->name = o->name;
            t->tex = fc->tex && fc->tex[0] ? fc->tex[0]->name : "";
            n++;
        }
    }
    for (i = 1; i < n; i++)         /* (the groups) */
        for (j = 0; j < i; j++) {
            int a = i, c = j;
            float d2 = 0.0f;
            for (k = 0; k < 3; k++) {   /* (between the faces' boxes) */
                float g = f[i].lo[k] - f[j].hi[k], h = f[j].lo[k] - f[i].hi[k];
                g = g > h ? g : h;
                d2 += g > 0.0f ? g * g : 0.0f;
            }
            if (d2 > 0.4f * 0.4f)
                continue;
            while (f[a].root != a)
                a = f[a].root;
            while (f[c].root != c)
                c = f[c].root;
            if (a != c)
                f[a > c ? a : c].root = a > c ? c : a;
        }
    for (i = 0; i < n; i++) {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, col[3] = {0, 0, 0};
        int cnt = 0;
        PLIGHT *l;
        if (f[i].root != i)
            continue;
        if (s_n >= PL_MAX) {
            logMsg("ptlight: more than %i lamps, the rest has no light", PL_MAX);
            break;
        }
        for (j = i; j < n; j++) {
            for (m = j; f[m].root != m; )
                m = f[m].root;
            if (m != i)
                continue;
            for (k = 0; k < 3; k++) {
                lo[k] = f[j].lo[k] < lo[k] ? f[j].lo[k] : lo[k], hi[k] = f[j].hi[k] > hi[k] ? f[j].hi[k] : hi[k];
                col[k] += f[j].col[k];
            }
            cnt++;
        }
        l = &s_l[s_n];
        memset(l, 0, sizeof(*l));
        for (k = 0; k < 3; k++)
            l->pos[k] = 0.5f * (lo[k] + hi[k]), l->col[k] = col[k] / (float)cnt;
        l->kind = PL_BULB;
        l->flicker = g_modern.pointLightFlicker * 0.1f;
        l->seed = 0x9e3779b9u * (unsigned)(s_n + 1);
        l->range = f[i].md.lampRange > 0.0f ? f[i].md.lampRange / PL_LAMP_REACH : g_modern.pointLightRange;
        l->night = (f[i].md.flags & MATF_LAMPNIGHT) != 0;
        strncpy(l->name, f[i].name, sizeof(l->name) - 1);
        s_n++;
        logLevel(5, "ptlight: light %i: %s at %.2f %.2f %.2f (%s, %i faces)\n", s_n, l->name, (double)l->pos[0],
                 (double)l->pos[1], (double)l->pos[2], f[i].tex, cnt);
    }
    memFree(f);
    return s_n - n0;
}

/* (LampLights) the lamps that are objects of their own (a lantern that can be knocked about): a model with a face of a
 * lamp=1 texture; its light goes with the object, a hidden or destroyed one has none */
#define PL_OBJ_MAX 16
static struct { const R3DPROTO *p; float col[3], range; int night; } s_lampProto[PL_OBJ_MAX];
static int s_nLampProto, s_objFirst = PL_MAX;  /* (the frame's: s_l[s_objFirst .. s_n)) */

static int lampInTree(const R3DOBJ *o, MATDEF *md, int depth)
{
    const R3DOBJ *ch;
    int i;
    if (!o || depth > 8)
        return 0;
    if (!(o->flags & 6))
        for (i = 0; i < o->nFaces; i++)
            if (matOfFace(o, i, md) && (md->flags & (MATF_LAMP | MATF_LAMPDARK)) == MATF_LAMP)
                return 1;
    if ((ch = o->child) != NULL)    /* (the siblings are a ring) */
        do {
            if (lampInTree(ch, md, depth + 1))
                return 1;
            ch = ch->next;
        } while (ch && ch != o->child);
    return 0;
}

static void lampProtos(void)
{
    const R3DINST *in;
    int i;
    s_nLampProto = 0;
    for (in = g_scene->list; in; in = in->older) {
        MATDEF md;
        for (i = 0; i < s_nLampProto && s_lampProto[i].p != in->proto; i++)
            ;
        if (i < s_nLampProto || !in->proto || s_nLampProto >= PL_OBJ_MAX || !lampInTree(in->proto->root, &md, 0))
            continue;
        s_lampProto[i].p = in->proto;
        memcpy(s_lampProto[i].col, md.lampCol, 12);
        if (md.lampCol[0] < 0.0f || md.lampCol[0] + md.lampCol[1] + md.lampCol[2] <= 0.0f)
            s_lampProto[i].col[0] = 1.0f, s_lampProto[i].col[1] = 0.84f, s_lampProto[i].col[2] = 0.6f;
        s_lampProto[i].range = md.lampRange > 0.0f ? md.lampRange / PL_LAMP_REACH : g_modern.pointLightRange;
        s_lampProto[i].night = (md.flags & MATF_LAMPNIGHT) != 0;
        s_nLampProto++;
        logMsg("ptlight: the object %s is a lamp (one at %.2f %.2f %.2f)", in->proto->name, (double)in->matrix[12],
               (double)in->matrix[13], (double)in->matrix[14]);
    }
}

/* the frame's lights of the lamp objects, after the level's own */
static void lampObjects(void)
{
    const R3DINST *in;
    int i, k;
    if (s_objFirst < s_n)
        s_n = s_objFirst;
    s_objFirst = s_n;
    if (!g_modern.lampLights || !g_scene || !s_nLampProto)
        return;
    for (in = g_scene->list; in && s_n < PL_MAX; in = in->older) {
        PLIGHT *l;
        if (in->flags & 3)
            continue;
        for (i = 0; i < s_nLampProto && s_lampProto[i].p != in->proto; i++)
            ;
        if (i == s_nLampProto)
            continue;
        l = &s_l[s_n];
        memset(l, 0, sizeof(*l));
        for (k = 0; k < 3; k++)
            l->pos[k] = in->matrix[12 + k], l->col[k] = s_lampProto[i].col[k];
        l->kind = PL_BULB;
        l->flicker = g_modern.pointLightFlicker * 0.1f;
        l->seed = 0x9e3779b9u * (unsigned)(s_n + 1);
        l->range = s_lampProto[i].range;
        l->night = s_lampProto[i].night;
        s_n++;
    }
}

/* the lamps' strength by the light around them: faint in the full sun, strong at night, in storm, rain and fog */
static float lampDayScale(void)
{
    const WEATHERDEF *w = weatherDef();
    if (!g_modern.lampLights)
        return 1.0f;
    /* (was 2.6 night and storm: under a street lamp more than the daylight over the night's own 0.3, and a level with
     * many of them, the extension's yard, was lit like by day) */
    if (weatherNight())
        return 1.2f;
    if (nightOn())                  /* (a storm with lamps: brighter by itself) */
        return 0.9f;
    if (w && (w->rain || w->fog || w->overcast || w->snow))
        return 1.1f;
    return 0.3f;
}
#endif

#ifdef RC_NATIVE_RENDER
/* lamps that stand close light their ground together as one would */
static void lampCrowds(void)
{
    int i, j;
    for (i = 0; i < s_n; i++) {
        s_l[i].crowd = 0.0f;
        for (j = 0; j < s_n; j++) {
            float x = s_l[i].pos[0] - s_l[j].pos[0], y = s_l[i].pos[1] - s_l[j].pos[1], z = s_l[i].pos[2] - s_l[j].pos[2];
            float w = 1.0f - sqrtf(x * x + y * y + z * z) / ((s_l[i].range + s_l[j].range) * PL_LAMP_REACH);
            if (j != i && s_l[j].kind != PL_MOD && w > 0.0f && (!s_l[j].night || nightOn()))
                s_l[i].crowd += w * w * (s_l[j].range < s_l[i].range ? s_l[j].range / s_l[i].range : 1.0f);
        }
    }
}
#endif

/* the level's lamps (GMP_INIT_MAP, after the environment's conversion) */
void ptLightLevel(void)
{
    int m, cand = 0, bulbs = 0;
    s_n = s_nGlow = s_nView = 0;
#ifdef RC_NATIVE_RENDER
    s_nLampProto = -1;
    s_objFirst = PL_MAX;
#endif
    s_t0 = now();
    g_drvPointLights = 0;
    modLights();
    if (!g_modern.pointLights || !g_scene || !g_scene->meshes)
        return;
    for (m = 0; m < g_scene->nMeshes; m++) {
        const R3DOBJ *o = g_scene->meshes[m];
        const char *nm;
        if (!o)
            continue;
        nm = o->name;
        if (ciHas(nm, "lamp") || ciHas(nm, "light") || ciHas(nm, "fonar") || ciHas(nm, "svet") ||
            ciHas(nm, "lantern") || ciHas(nm, "kirogaz") || ciHas(nm, "glass")) {
            cand++;
            if (_strnicmp(nm, "lampochka", 9))  /* (the 62 bulb meshes are summed up below) */
                logLevel(5, "ptlight: lamp-like mesh %s (%i faces, parent %s)\n", nm, o->nFaces,
                         o->parent ? o->parent->name : "-");
        }
        if (o->flags & 6)           /* hidden (CONSTR hulls) */
            continue;
        if (!_strnicmp(nm, "TRANSP", 6) && ciHas(nm, "glass") && lampAncestor(o))
            addLight(o, PL_FLAME, lampAncestor(o));
        else if (!_strnicmp(nm, "lampochka", 9) && o->nFaces > 0 && addLight(o, PL_BULB, NULL) >= 0)
            bulbs++;
    }
#ifdef RC_NATIVE_RENDER
    /* ([Lighting] LampLights: every other lamp-like mesh, its light at its top; after the flames and bulbs above, so a
     * lantern's body never takes its flame's place) */
    for (m = 0; g_modern.lampLights && m < g_scene->nMeshes; m++) {
        const R3DOBJ *o = g_scene->meshes[m];
        if (o && !(o->flags & 6) && o->nFaces > 0 && lampLike(o->name) && !lampNear(o) && addLampTop(o) >= 0)
            bulbs++;
    }
    if (g_modern.lampLights) {
        int n = texLamps();
        if (n)
            logMsg("ptlight: %i lamp(s) by their texture (materials.ini lamp=1)", n);
        lampCrowds();
    }
#endif
    logMsg("ptlight: %i light(s) (%i bulb mesh(es)), %i glowing mesh(es), %i lamp-like name(s) in the level; "
           "PointLightRange %.2f m, PointLightGain %.2f, PointLightFlicker %.2f", s_n, bulbs, s_nGlow, cand,
           (double)g_modern.pointLightRange, (double)g_modern.pointLightGain, (double)g_modern.pointLightFlicker);
}

void ptLightLevelEnd(void)
{
    memset(s_flash, 0, sizeof(s_flash));
    s_n = s_nGlow = s_nView = 0;
#ifdef RC_NATIVE_RENDER
    s_nLampProto = 0;
    s_objFirst = PL_MAX;
#endif
    g_drvPointLights = 0;
    s_modLevel = 0;
    if (s_modShader && !nightOn())
        d8PointLightShader(g_modern.pointLights);
    s_modShader = 0;
}

/* value noise in 0 .. 1 */
static float hash1(unsigned n)
{
    n = (n << 13) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return (float)(n & 0x7fffffffu) / 2147483647.0f;
}

static float vnoise(double t, unsigned seed)
{
    double f = floor(t);
    float u = (float)(t - f), a, b;
    unsigned i = (unsigned)(long long)f;
    u = u * u * (3.0f - 2.0f * u);
    a = hash1(i * 73856093u ^ seed);
    b = hash1((i + 1u) * 73856093u ^ seed);
    return a + (b - a) * u;
}

/* the light's strength now: 1 - depth x the noise (3 and 6 Hz) */
static float flickerOf(const PLIGHT *l, double t)
{
    float n = 0.6f * vnoise(t * 3.0, l->seed) + 0.4f * vnoise(t * 6.0 + 17.0, l->seed * 7u + 1u);
    return 1.0f - l->flicker * n;
}

static int envInt(const char *name, int *all)
{
    char v[32];
    *all = 0;
    if (!platGetEnv(name, v, sizeof(v)))
        return 0;
    if (!_stricmp(v, "all")) {
        *all = 1;
        return 1;
    }
    return atoi(v);
}

/* once a frame: the frame time's means (logged every 10 s, or at each switch of RCCARSRE_PTLTOGGLE) */
void ptLightFrame(void)
{
    static int checked, toggle;
    static double last, winStart, sum;
    static int frames;
    double t = now(), dt = last > 0.0 ? t - last : 0.0;
    int all;
    last = t;
    if (!checked) {
        checked = 1;
        toggle = envInt("RCCARSRE_PTLTOGGLE", &all);
        if (toggle < 0)
            toggle = 0;
    }
    if (!g_modern.pointLights || !s_n) {
        winStart = 0.0;
        return;
    }
    if (winStart <= 0.0) {
        winStart = t;
        sum = 0.0;
        frames = 0;
        return;
    }
    if (dt > 0.0 && dt < 0.5) {
        sum += dt;
        frames++;
    }
    if (t - winStart >= (toggle ? (double)toggle : 10.0)) {
        logMsg("ptlight: lights %s for %.1f s: %i frames, mean frame time %.3f ms", s_off ? "OFF" : "on",
               t - winStart, frames, frames ? sum * 1000.0 / frames : 0.0);
        winStart = t;
        sum = 0.0;
        frames = 0;
        if (toggle) {
            s_off = !s_off;
            d8PointLightShader(!s_off);
        }
    }
}

int ptLightCamAid(R3D_CAMERA *cam, int view, R3D_CAMERA *saved)
{
    static int checked, which, all;
    float eye[3], at[3], a;
    double t;
    int k;
    if (!checked) {
        checked = 1;
        which = envInt("RCCARSRE_PTLCAM", &all);
    }
    if ((!which && !all) || view != 0 || !s_n || !cam)
        return 0;
    t = now() - s_t0;
    k = all ? (int)(t / 16.0) % s_n : which - 1;
    if (k < 0 || k >= s_n)
        return 0;
    *saved = *cam;
    a = (float)(t * 6.2831853 / 16.0);
    eye[0] = s_l[k].pos[0] + 2.0f * cosf(a);
    eye[1] = s_l[k].pos[1] + 0.35f;
    eye[2] = s_l[k].pos[2] + 2.0f * sinf(a);
    at[0] = s_l[k].pos[0];
    at[1] = s_l[k].pos[1] - 0.5f;
    at[2] = s_l[k].pos[2];
    camSetPos(cam, eye[0], eye[1], eye[2]);
    camLookAt(cam, at);
    camUpdate(cam);
    return 1;
}

/* MuzzleFlash's short lights: kept while their time lasts */
void ptLightFlash(const float *pos, const float *rgb, float range, float seconds)
{
    double t = now();
    int i, best = 0;
    if (!g_modern.pointLights || !(seconds > 0.0f) || !(range > 0.0f))
        return;
    for (i = 0; i < PL_FLASH_MAX; i++) {        /* a free one, else the oldest */
        if (t - s_flash[i].t0 >= s_flash[i].life) {
            best = i;
            break;
        }
        if (s_flash[i].t0 < s_flash[best].t0)
            best = i;
    }
    memcpy(s_flash[best].pos, pos, sizeof(s_flash[best].pos));
    memcpy(s_flash[best].col, rgb, sizeof(s_flash[best].col));
    s_flash[best].range = range;
    s_flash[best].t0 = t;
    s_flash[best].life = seconds;
}

/* the view's short lights first (index -1 in s_view: no glowing mesh of theirs) */
static void flashesToView(void)
{
    double t = now();
    int i;
    for (i = 0; i < PL_FLASH_MAX && s_nView < PL_VIEW_MAX; i++) {
        double age = t - s_flash[i].t0;
        float f;
        int k;
        if (!(s_flash[i].life > 0.0) || age < 0.0 || age >= s_flash[i].life)
            continue;
        f = (float)(1.0 - age / s_flash[i].life);
        memcpy(s_viewPos[s_nView], s_flash[i].pos, sizeof(s_flash[i].pos));
        s_viewPos[s_nView][3] = s_flash[i].range;
        for (k = 0; k < 3; k++)
            s_viewCol[s_nView][k] = s_flash[i].col[k] * f;
        s_viewCol[s_nView][3] = 0.0f;
        s_view[s_nView++] = -1;
    }
}

/* the view's lights: the short ones (ptLightFlash), then the lamps nearest to the camera, their colour now */
void ptLightView(R3D_CAMERA *cam)
{
    float eye[3], d[PL_MAX], gain = g_modern.pointLightGain;
    double t;
    int i, j, first;
    g_drvPointLights = 0;
    s_nView = 0;
    if ((!g_modern.pointLights && !nightOn() && !s_modLevel) || !cam || s_off)
        return;
    mtxGetPos(cam->world, eye);
#ifdef RC_NATIVE_RENDER
    if (g_modern.lampLights && g_scene) {
        if (s_nLampProto < 0)       /* (the level's objects are there by its first view) */
            lampProtos();
        lampObjects();
    }
#endif
    memset(s_viewDir, 0, sizeof(s_viewDir));
    flashesToView();
    if (nightOn() || nightRoadDay()) {  /* (modern Night: the cars' lamps nearest to the camera, before the level's) */
        int n = nightViewLights(eye, &s_viewPos[s_nView], &s_viewCol[s_nView], &s_viewDir[s_nView],
                                PL_VIEW_MAX - s_nView);
        for (j = 0; j < n; j++)
            s_view[s_nView + j] = -1;
        s_nView += n;
        if (nightOn())
            d8NightLight(nightLight());
    }
    first = s_nView;
    if (!s_n) {
        if (s_nView || nightOn()) {
            d8PointLightsDir((const float(*)[4])s_viewDir);
            d8PointLightsSet((const float(*)[4])s_viewPos, (const float(*)[4])s_viewCol, s_nView, PL_WRAP);
            g_drvPointLights = s_nView > 0;
        }
        return;
    }
    for (i = 0; i < s_n; i++) {
        float x = s_l[i].pos[0] - eye[0], y = s_l[i].pos[1] - eye[1], z = s_l[i].pos[2] - eye[2];
        d[i] = sqrtf(x * x + y * y + z * z);
    }
    while (s_nView < PL_VIEW_MAX) {     /* (selection: the next nearest within the distance) */
        int best = -1;
        for (i = 0; i < s_n; i++) {
            for (j = 0; j < s_nView && s_view[j] != i; j++)
                ;
            if (j == s_nView && d[i] < PL_VIEW_DIST + s_l[i].range && (best < 0 || d[i] < d[best]))
                best = i;
        }
        if (best < 0)
            break;
        s_view[s_nView++] = best;
    }
    if (!s_nView) {
        if (nightOn())
            d8PointLightsSet((const float(*)[4])s_viewPos, (const float(*)[4])s_viewCol, 0, PL_WRAP);
        return;
    }
    t = now() - s_t0;
    for (j = first; j < s_nView; j++) {
        const PLIGHT *l = &s_l[s_view[j]];
        float f = l->kind == PL_MOD ? 1.0f : flickerOf(l, t) * gain;   /* (a mod light: its own colour) */
#ifdef RC_NATIVE_RENDER
        if (l->kind != PL_MOD)
            f *= lampDayScale() * (g_modern.lampLights && l->gain > 0.0f ? l->gain : 1.0f) / (1.0f + l->crowd);
        if (l->night && !nightOn())
            f = 0.0f;
#endif
        memcpy(s_viewPos[j], l->pos, sizeof(l->pos));
        s_viewPos[j][3] = l->range;
#ifdef RC_NATIVE_RENDER
        if (g_modern.lampLights && l->kind != PL_MOD)
            s_viewPos[j][3] *= PL_LAMP_REACH;    /* (LampLights: a lamp reaches farther than the PointLights test's) */
#endif
        memcpy(s_viewDir[j], l->dir, sizeof(l->dir));
        s_viewCol[j][0] = l->col[0] * f;
        s_viewCol[j][1] = l->col[1] * f;
        s_viewCol[j][2] = l->col[2] * f;
        s_viewCol[j][3] = 0.0f;
        luaFxLight(s_viewCol[j]);   /* (the mods' Lua rc.lights: their colour / strength) */
    }
    d8PointLightsDir((const float(*)[4])s_viewDir);
    d8PointLightsSet((const float(*)[4])s_viewPos, (const float(*)[4])s_viewCol, s_nView, PL_WRAP);
    g_drvPointLights = 1;
}

void ptLightViewEnd(void)
{
    if (g_drvPointLights)
        d8PointLightDraw(0, 0.0f, NULL);
    g_drvPointLights = 0;           /* (modern Night: the night's light stays on through rendCamEnd's sorted polygons,
                                     * decals and particles; gmscene.c turns it off after) */
}

#ifdef RC_NATIVE_RENDER     /* (native renderer only for now) */
/* (API 1.27, the menus' 3D scene, src\modern\menu3d.c) the view's lights as given: no level lamps, flashes or
 * night lamps; ptLightObject gives every drawn object the mask of those that reach it */
int ptLightViewCustom(const float (*pos)[4], const float (*col)[4], const float (*dir)[4], int n)
{
    int j;
    g_drvPointLights = 0;
    s_nView = 0;
    if (n <= 0 || s_off || !d8PointLightShader(1))
        return 0;
    if (n > PL_VIEW_MAX)
        n = PL_VIEW_MAX;
    memset(s_viewDir, 0, sizeof(s_viewDir));
    for (j = 0; j < n; j++) {
        memcpy(s_viewPos[j], pos[j], sizeof(s_viewPos[j]));
        memcpy(s_viewCol[j], col[j], sizeof(s_viewCol[j]));
        if (dir)
            memcpy(s_viewDir[j], dir[j], sizeof(s_viewDir[j]));
        s_view[j] = -1;
    }
    s_nView = n;
    d8PointLightsDir((const float(*)[4])s_viewDir);
    d8PointLightsSet((const float(*)[4])s_viewPos, (const float(*)[4])s_viewCol, s_nView, PL_WRAP);
    g_drvPointLights = 1;
    return 1;
}

void ptLightViewCustomEnd(void)
{
    ptLightViewEnd();
    s_nView = 0;
    d8PointLightShader(g_modern.pointLights || nightOn() || ptLightModActive());
}
#endif

/* the point lights' view pass is wanted: PointLights=1 or a night race (modern Night) */
int ptLightWanted(void)
{
    return g_modern.pointLights || nightOn() || s_modLevel;
}

unsigned ptLightObject(const R3DOBJ *o, float *emissive, int *glow)
{
    float c[3], r, range = g_modern.pointLightRange;
    unsigned mask = 0;
    int j, k;
    *glow = 0;
    if (!g_drvPointLights || !o)
        return 0;
    if (o->inst) {                  /* an instance: its sphere (world) */
        memcpy(c, o->inst->sphere, sizeof(c));
        r = o->inst->sphere[3];
        if (!(r > 0.0f && r < 100.0f))
            r = 3.0f;
    } else {                        /* the environment: its box (world: frozen at the conversion) */
        float e[3];
        for (k = 0; k < 3; k++) {
            c[k] = (o->bbox[k] + o->bbox[3 + k]) * 0.5f;
            e[k] = (o->bbox[3 + k] - o->bbox[k]) * 0.5f;
        }
        r = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
    }
    (void)range;
    for (j = 0; j < s_nView; j++) {     /* (each light's own reach: the lamps' PointLightRange, a flash's its own) */
        float x = s_viewPos[j][0] - c[0], y = s_viewPos[j][1] - c[1], z = s_viewPos[j][2] - c[2];
        float R = r + s_viewPos[j][3];
        if (x * x + y * y + z * z < R * R)
            mask |= 1u << j;
    }
    if (mask && g_modern.pointLightGain > 0.0f)
        for (k = 0; k < s_nGlow; k++)
            if (s_glow[k].o == o) {
                for (j = 0; j < s_nView && s_view[j] != s_glow[k].light; j++)
                    ;
                if (j < s_nView) {
                    float g = PL_GLOW / g_modern.pointLightGain;    /* (the view's colour has the gain in it) */
                    emissive[0] = s_viewCol[j][0] * g;
                    emissive[1] = s_viewCol[j][1] * g;
                    emissive[2] = s_viewCol[j][2] * g;
                    *glow = 1;
                }
                break;
            }
    if (!*glow && nightGlassEmissive(o, emissive))     /* (modern Night: a car's lamp glass lit) */
        *glow = 1;
    return mask;
}
