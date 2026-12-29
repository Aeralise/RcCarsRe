/* The Night weather (not in the original; the user's wish of 2026-12-03: "a full moon at night, every RC car's front
 * and rear lamps, synced in multiplayer; no NPCs at night, at most the traffic, with its lamps too").
 *
 *  - A weather with "lamps" (weather.h WEATHERDEF; since 2026-12-05 a mod's rc.registerWeather: the extension mod's
 *    Night with the moon, its Storm without; the network host's choice reaches every player through
 *    the session's 'WTHR', gmnet.c, so a network night race is a night for everyone; the cars' lamps follow the
 *    cars each player already sees, nothing else is sent).
 *  - The light: every draw of the view's 3D pass takes a dim blue moonlight (NL_MOON) as its own light instead of
 *    the full one (d3d8emu.c d8NightLight: the point light shader's base, so the lamps add to it); the light maps'
 *    multiplying passes are left as they are (the surface under them is lit already). The fog turns a dark blue
 *    (weather.c weatherFog), the sun's disc and flare give way to the moon: the level's SUN_AF mark (sunflare.c
 *    sunMark; levels without one: a fixed direction) gets a pale full moon disc and a faint halo, drawn after the
 *    lit pass so the night's light does not dim them.
 *  - The cars' lamps (2026-12-03 later, the user's wish: "two lamps front and back, the roof lamps working, the
 *    tails brighter braking, a white lamp under them reversing"): each racer's car (the player's, the AI's, the
 *    network players', the ghosts) gets two head lamps (each a warm white spot of 22 degrees tipped 6 degrees down
 *    and turned 7 degrees out, its reach 9 x the car's length, and a glow), two tail lamps (a small red light and a
 *    glow each, 2.6 x brighter and wider while the car brakes) and, while it backs up, a white glow under each tail
 *    and one white spot behind. The places: the model's own lamp meshes where it has them (FAR* "fari" / *LAMP*:
 *    their face-connected parts in the car's axes, a housing around its lenses and flat bars left out; over the
 *    body's top: roof lamps, a glow each and a spot per side reaching 12 x the length), else the corners of the
 *    body box (the car's ENVIR_CAR_BODY_body mesh in the car's own axes, +z forward; measured once a map). The
 *    brake is the car's own (CARPHYS brake), the reverse its motion backwards or Back held without the brake; a
 *    network car's controls and brake arrive with its states (netcar.c's event byte, 0x502b30), so every player
 *    sees the same lamps without a new message. The traffic (roadcar.c: the trucks, the Hummer, the Btr) has its
 *    head lights on all night (the original lights them only inside its `roadcar_*` volumes); its lamps front and rear:
 *    "the traffic's lamps" below.
 *  - The lights of a view are the D8_POINTLIGHTS (32) nearest to the camera, the lamps of the level (PointLights=1)
 *    after them (ptlight.c ptLightView); no shadows of these lights.
 *  - The people and animals stay home (weather.c weatherHidesClass, [Weather] WeatherNpcs=0), the road cars drive.
 * Test aids: RCCARSRE_WEATHER=4 (a Quick race at night without the menu); RCCARSRE_NIGHTCAM=front / rear / moon (view
 * 0's camera ahead of racer 0 looking back at it / behind it / looking at the moon over it); RCCARSRE_NIGHTLAMPS=brake
 * / reverse (racer 0's lamps as braking / backing up). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "gm.h"
#include "mem.h"
#include "tex.h"
#include "csi.h"
#include "rhw.h"
#include "rend.h"
#include "geom.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "d3d8emu.h"
#include "d8be.h"
#include "modern.h"
#include "racers.h"
#include "carphys.h"
#include "roadcar.h"
#include "sunflare.h"
#include "weather.h"
#include "ptlight.h"
#include "night.h"
#ifdef RC_NATIVE_RENDER
#include "../native/nsun.h"
#endif

#define NL_CARS 32                  /* racers looked at */
#define NL_ROADS 64                 /* road car slots looked at (roadcar.c RDC_SLOTS) */
#define NL_GLOW_MAX 192
#define NL_SRC_MAX 96
#define NL_TEX 64

/* the surfaces' own light kept: the weather's (weather.h WEATHERDEF light; since 2026-12-05 the extension mod's
 * Night has the moonlight 0.30 0.34 0.47, its Storm 0.80 0.82 0.88 - the user 2026-12-04: "in storm too the emission
 * textures and the lamps": no moon, no stars, the weather's darker veil over it) */
static float NL_MOON[3] = {0.30f, 0.34f, 0.47f};
static float NL_STORM[3] = {0.80f, 0.82f, 0.88f};
static int s_storm;                 /* nightStart without the moon: the lamps only */     /* the moonlight: what is left of a surface's own light */
static const float NL_HEAD[3] = {1.00f, 0.92f, 0.76f};
static const float NL_TAIL[3] = {1.00f, 0.06f, 0.03f};
static const float NL_REV[3] = {0.95f, 0.97f, 1.00f};    /* the reversing lamps */
/* the lamps' lit glass (the user's wish 2026-12-03): a small bright core in the middle of a lamp's soft glow (the
 * lamps painted on a body's texture), and the model's own lens meshes lit (nightGlassEmissive) */
#define NL_CORE 0.42f                                       /* the core's size: of the glow's */
static const float NL_GLASS[3] = {1.00f, 0.98f, 0.92f};
static const float NL_TAILGLASS[3] = {1.00f, 0.25f, 0.18f};
static const float NL_TAILGLASS_BRAKE[3] = {1.00f, 0.45f, 0.38f};
#define NL_GLASS_GAIN 1.4f                                  /* a lens mesh's emissive colour: this x the lamp's */
#define NL_ROOFGLOW 1.15f                                   /* a roof lamp's glow: its half size x this ... */
#define NL_ROOFGLOW_ALPHA 0.45f                             /* ... and this strong (were 1.6 / 0.95: too white) */
#define NL_GLASS_MAX 128
static struct {                   /* nightGlassEmissive: the lamp meshes seen */
    const R3DOBJ *o;
    signed char kind;               /* NIGHT_LAMP_*, -1: not a lens */
} s_glass[NL_GLASS_MAX];
static int s_nGlass;
#define NL_HEAD_GAIN 2.4f
#define NL_TAIL_GAIN 0.8f
#define NL_TAIL_MORE 1.1f            /* the tails 10 % brighter (the user 2026-12-04: "alig latszodik") */
/* the tails' stronger light with LampLights=1 (the user 2026-12-29: "the light of the player's rear lamps and the
 * traffic's is hardly seen", the first try "too strong": now about halfway); 0 keeps the simple one */
#ifdef RC_NATIVE_RENDER
#define NL_NEW (g_modern.lampLights)
#else
#define NL_NEW 0
#endif
#define NL_CONE 32.0f               /* the head spot's edge (degrees from its axis) */
#define NL_TIP 6.0f                 /* tipped down (degrees) */
#define NL_HEADCONE 22.0f           /* a racer's head spot's edge (two of them) */
#define NL_TOE 7.0f                 /* ... each turned out by */
#define NL_ROOFCONE 26.0f           /* the roof lamps' spot edge */
#define NL_BRAKE_GAIN 2.6f          /* the tails while braking */
#define NL_REV_GAIN 1.4f            /* the reversing lamps' light */
#define NL_SIREN_HZ 2.2f            /* the beacons' flashes a second (the two sides by turns) */
static const float NL_SIREN[3] = {1.00f, 0.42f, 0.06f};

typedef struct NLAMP {              /* a lamp of the model (its FAR* / *LAMP* meshes' parts) in the car's axes */
    float p[3], r;                  /* centre, half size (m) */
} NLAMP;

#define NL_PART_MAX 24

typedef struct NCAR {
    const R3DINST *inst;
    float box[6];                   /* the body's box in the car's axes (min, max) */
    int ok;
    NLAMP head[NL_PART_MAX / 2], tail[NL_PART_MAX / 2], roof[NL_PART_MAX / 2];
    int nHead, nTail, nRoof;        /* the model's own; heads / tails 0: two on the body box */
    int noHead, noTail;             /* none at all (the car has none: s_headLook; a mod's 0) */
    float hfx, hfy, hr;             /* the body box heads: x from the middle / y from the bottom (of W / H), the
                                     * glow's half size (of W) */
    float hfx2, hfy2, hr2;          /* a second pair (spot lamps in the middle), hr2 0: none */
    int braking;                    /* this frame (for the emissive textures' tails: nightInstBraking) */
    int ovrHead, ovrTail;           /* a mod's places (rc.carLamps): a glow on every lamp, not the sides' averages */
    NLAMP siren[NL_PART_MAX / 2];   /* a mod's beacons (rc.carLamps "siren"), lit while boosting */
    int nSiren;
    int boosting;                   /* this frame (nightInstBoost) */
} NCAR;

typedef struct NSRC {               /* a lamp's light this frame */
    float pos[3], range, col[3], dir[3], cosEdge;
    int car;                        /* the racer whose lamp it is (-1: a road car's) */
    int road;                       /* a road car's: fades with the distance */
} NSRC;

typedef struct NGLOW {
    float pos[3], size;             /* world place, half size (m) */
    float col[3], alpha;
    float fwd[3];                   /* its look (0: all ways) */
    int road;                       /* a road car's: 1 the renewed look (fades with the distance), 2 the simple one */
    float right[3], up[3];          /* a lit glass (panel): its half sides (m); right 0: a round glow */
} NGLOW;

static int s_on;
static NCAR s_car[NL_CARS];
static NSRC s_src[NL_SRC_MAX];
static int s_srcCar = -1;           /* the racer carLamps is making the lamps of */
static int s_shCar[2], s_nShadow;   /* nightLampShadows: the racers whose head lamps cast shadows in this view */
static int s_nSrc;
static NGLOW s_glow[NL_GLOW_MAX];
static int s_nGlow;
static int s_frameBuilt = -1;
static TEXTURE *s_texMoon, *s_texGlow, *s_texPanel;
static float (*s_skyTri)[3][3];
static int s_nSkyTri = -1;              /* -1: not gathered for this level; the stars' sky dome */
static int s_logged;
static int s_forceLamps;           /* test aid RCCARSRE_NIGHTLAMPS=brake (1) / reverse (2) / boost (3): racer 0's */

/* ---- the textures ---- */

static float hash2(int x, int y)
{
    unsigned n = (unsigned)x * 374761393u + (unsigned)y * 668265263u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return (float)((n ^ (n >> 16)) & 0xffffff) / 16777215.0f;
}

static float vnoise2(float x, float y)
{
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - (float)ix, fy = y - (float)iy, a, b, c, d;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    a = hash2(ix, iy), b = hash2(ix + 1, iy), c = hash2(ix, iy + 1), d = hash2(ix + 1, iy + 1);
    return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}

/* kind 0: the moon (a pale disc with darker seas, its limb a little darker, a soft edge); 1: a round glow */
static csiPICTURE *makePicture(int kind)
{
    csiHEADER h;
    csiPICTURE *pic;
    unsigned *px;
    int x, y, n = kind ? NL_TEX : NL_TEX * 2;
    memset(&h, 0, sizeof(h));
    h.width = n;
    h.height = n;
    h.mips = 1;
    csiHeaderApplyFormat(&h, CSI_ARGB8888);
    if (!(pic = csiCreateImage(&h)))
        return NULL;
    px = (unsigned *)pic->mip[0];
    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++) {
            float dx = (x + 0.5f) / (n * 0.5f) - 1.0f, dy = (y + 0.5f) / (n * 0.5f) - 1.0f;
            float r = sqrtf(dx * dx + dy * dy), a, v, cr, cg, cb;
            if (kind == 2) {        /* a lit glass (the traffic's): full, its corners round, its rim soft */
                float qx = fabsf(dx) - 0.45f, qy = fabsf(dy) - 0.45f;
                qx = qx > 0.0f ? qx : 0.0f, qy = qy > 0.0f ? qy : 0.0f;
                a = (0.95f - sqrtf(qx * qx + qy * qy) - 0.45f) / 0.25f;
                a = a > 1.0f ? 1.0f : a;
                cr = cg = cb = 1.0f;
            } else if (kind) {      /* the glow: alpha = brightness */
                a = expf(-r * r * 5.0f) * (r < 1.0f ? 1.0f - r * r * r : 0.0f);
                v = a;
                cr = cg = cb = 1.0f;
            } else {
                float seas = vnoise2(dx * 3.1f + 7.0f, dy * 3.1f + 3.0f) * 0.6f + vnoise2(dx * 7.3f, dy * 7.3f + 11.0f) * 0.4f;
                float craters = vnoise2(dx * 19.0f + 5.0f, dy * 19.0f) * 0.12f;
                a = r < 0.86f ? 1.0f : r < 0.92f ? (0.92f - r) / 0.06f : 0.0f;
                v = 0.97f - (seas > 0.55f ? (seas - 0.55f) * 0.9f : 0.0f) - craters;
                v *= 1.0f - 0.18f * (r / 0.92f) * (r / 0.92f);
                cr = v * 0.98f, cg = v * 0.98f, cb = v * 0.93f;
            }
            if (a < 0.0f)
                a = 0.0f;
            px[y * n + x] = (unsigned)(a * 255.0f + 0.5f) << 24 | (unsigned)(cr * 255.0f + 0.5f) << 16 |
                            (unsigned)(cg * 255.0f + 0.5f) << 8 | (unsigned)(cb * 255.0f + 0.5f);
        }
    return pic;
}

/* the texture `name`: a mod's file of that name, else the picture made here */
static TEXTURE *nightTexture(const char *name, int kind)
{
    TEXTURE *t = texFind(name);
    const char *path;
    csiPICTURE *pic = NULL;
    if (t && t->pic)
        return t;
    if ((path = texFindFile(name, NULL)) != NULL)
        pic = csiLoadPicture(path);
    if (!pic && !(pic = makePicture(kind)))
        return NULL;
    if (!t)
        t = texCreate(name, 3, 0);
    if (!t || !texSetPicture(t, pic, 1)) {
        csiDestroyImage(pic);
        return NULL;
    }
    csiDestroyImage(pic);
    if (rhwIsActive())
        texLoad(t, NULL);
    return t;
}

/* ---- the map ---- */

static void nightStartMoon(void)
{
    s_on = 1;
    s_storm = 0;
    memset(s_car, 0, sizeof(s_car));
    s_nSrc = s_nGlow = 0;
    s_nGlass = 0;
    s_frameBuilt = -1;
    s_logged = 0;
    s_nSkyTri = -1;
    {
        const char *e = getenv("RCCARSRE_NIGHTLAMPS");
        s_forceLamps = !e ? 0 : !_stricmp(e, "brake") ? 1 : !_stricmp(e, "reverse") ? 2 : !_stricmp(e, "boost") ? 3 : 0;    }
    s_texMoon = nightTexture("night_moon", 0);
    s_texGlow = nightTexture("night_glow", 1);
    if (!d8PointLightShader(1))
        logErr("NIGHT: no point light shader: the night stays lit as the day");
    logMsg("NIGHT: on (moonlight %.2f %.2f %.2f; textures night_moon %s, night_glow %s)", (double)NL_MOON[0],
           (double)NL_MOON[1], (double)NL_MOON[2], s_texMoon ? "ok" : "MISSING", s_texGlow ? "ok" : "MISSING");
}

/* weather.c: a weather's lamps; moon 0: the night's lamps, lamp glass and emissive textures over a dimmed day light,
 * without the moon (the storm's); light: the surfaces' own light kept (NULL: the defaults) */
void nightStart(int moon, const float *light)
{
    int k;
    for (k = 0; light && k < 3; k++)
        (moon ? NL_MOON : NL_STORM)[k] = light[k] < 0.0f ? 0.0f : light[k] > 1.0f ? 1.0f : light[k];
    nightStartMoon();
    if (moon)
        return;
    s_storm = 1;
    logMsg("NIGHT: the storm's lamps (no moon; base light %.2f %.2f %.2f)", (double)NL_STORM[0], (double)NL_STORM[1],
           (double)NL_STORM[2]);
}

void nightEnd(void)
{
    if (!s_on)
        return;
    s_on = 0;
    s_storm = 0;
    d8NightLight(NULL);
#ifdef RC_NATIVE_RENDER
    d8PointLightShader(g_modern.pointLights || ptLightModActive());     /* (a level with the mods' lights: on) */
#else
    d8PointLightShader(g_modern.pointLights);
#endif
    s_nSrc = s_nGlow = 0;
    s_nGlass = 0;
}

int nightOn(void)
{
    return s_on;
}

const float *nightLight(void)
{
    return s_storm ? NL_STORM : NL_MOON;
}

/* ---- the lamps ---- */

static void toWorld(const float *m, const float *l, float *w)  /* (row vectors) */
{
    int k;
    for (k = 0; k < 3; k++)
        w[k] = l[0] * m[k] + l[1] * m[4 + k] + l[2] * m[8 + k] + m[12 + k];
}

static R3DOBJ *findObj(R3DOBJ *o, const char *name, int depth)
{
    R3DOBJ *ch, *r;
    if (!o || depth > 32)
        return NULL;
    if (!_stricmp(o->name, name))
        return o;
    if ((ch = o->child) != NULL)
        do {
            if ((r = findObj(ch, name, depth + 1)) != NULL)
                return r;
            ch = ch->next;
        } while (ch && ch != o->child);
    return NULL;
}

/* a mesh vertex of obj in the car's axes (ax: the car's axes, l2 their squared lengths) */
static void carLocal(const R3DINST *inst, const R3DOBJ *o, int i, float (*ax)[3], const float *l2, float *l)
{
    const float *v = o->verts[i], *m = inst->matrix;
    float w[3], d[3];
    int k;
    if (o->flags & 0x10)
        memcpy(w, v, sizeof(w));
    else
        toWorld(o->world, v, w);
    for (k = 0; k < 3; k++)
        d[k] = w[k] - m[12 + k];
    for (k = 0; k < 3; k++)
        l[k] = (d[0] * ax[k][0] + d[1] * ax[k][1] + d[2] * ax[k][2]) / l2[k];
}

static int carAxes(const R3DINST *inst, float (*ax)[3], float *l2)
{
    const float *m = inst->matrix;
    int k;
    for (k = 0; k < 3; k++) {
        ax[k][0] = m[4 * k], ax[k][1] = m[4 * k + 1], ax[k][2] = m[4 * k + 2];
        l2[k] = ax[k][0] * ax[k][0] + ax[k][1] * ax[k][1] + ax[k][2] * ax[k][2];
        if (!(l2[k] > 1e-12f))
            return 0;
    }
    return 1;
}

/* the car's body box in its own axes: the body mesh's vertices through its world matrix, back to the car's axes */
static int carBox(const R3DINST *inst, float *box)
{
    R3DOBJ *body = findObj(inst->root, "ENVIR_CAR_BODY_body", 0);
    float ax[3][3], l2[3];
    int n, i, k, any = 0;
    if (!body || !body->verts || !body->nVerts || !carAxes(inst, ax, l2))
        return 0;
    n = body->unk204 ? (int)body->unk200 : body->nVerts;
    for (i = 0; i < n; i++) {
        float l[3];
        carLocal(inst, body, body->unk204 ? ((const unsigned short *)body->unk204)[i] : i, ax, l2, l);
        for (k = 0; k < 3; k++) {
            if (!any || l[k] < box[k])
                box[k] = l[k];
            if (!any || l[k] > box[3 + k])
                box[3 + k] = l[k];
        }
        any = 1;
    }
    return any && box[5] > box[2] && box[3] > box[0];
}

/* (weather.c: the rain stops on the cars) the body box in the car's axes, else one from the instance's sphere */
int nightBodyBox(const R3DINST *inst, float *box)
{
    float r;
    if (!inst)
        return 0;
    if (carBox(inst, box))
        return 1;
    r = inst->sphere[3] > 0.0f && inst->sphere[3] < 50.0f ? inst->sphere[3] : 0.3f;
    box[0] = -0.45f * r, box[3] = 0.45f * r;
    box[1] = -0.25f * r, box[4] = 0.25f * r;
    box[2] = -0.8f * r, box[5] = 0.8f * r;
    return 1;
}

/* ---- the model's own lamps: the parts (face-connected pieces) of its FAR* (fari: lamps) / *LAMP* meshes ---- */

typedef struct NPART {
    float mn[3], mx[3];
    int alive;
} NPART;

static int s_uf[1024];

static int ufFind(int i)
{
    while (s_uf[i] != i)
        i = s_uf[i] = s_uf[s_uf[i]];
    return i;
}

static int isLampMesh(const char *name)
{
    char u[0x40];
    int k;
    for (k = 0; k < 0x3f && name[k]; k++)
        u[k] = (char)(name[k] >= 'a' && name[k] <= 'z' ? name[k] - 32 : name[k]);
    u[k] = 0;
    return !strncmp(u, "FAR", 3) || strstr(u, "LAMP") != NULL;
}

static void partsOf(const R3DINST *inst, const R3DOBJ *o, float (*ax)[3], const float *l2, NPART *pt, int *np)
{
    int i, j, k, root[1024], slot[1024];
    if (!o->verts || o->nVerts <= 0 || o->nVerts > 1024 || !o->faces || o->nFaces <= 0)
        return;
    for (i = 0; i < o->nVerts; i++)
        s_uf[i] = i, slot[i] = -1;
    for (i = 0; i < o->nFaces; i++) {
        const R3DFACE *f = &o->faces[i];
        for (j = 1; j < f->n; j++) {
            int a = ufFind(f->idx[0]), b = ufFind(f->idx[j]);
            if (f->idx[0] < o->nVerts && f->idx[j] < o->nVerts && a != b)
                s_uf[a] = b;
        }
    }
    for (i = 0; i < o->nVerts; i++)
        root[i] = -1;
    for (i = 0; i < o->nFaces; i++) {       /* (only the faces' vertices) */
        const R3DFACE *f = &o->faces[i];
        for (j = 0; j < f->n; j++) {
            int v = f->idx[j], r;
            float l[3];
            if (v >= o->nVerts || root[v] >= 0)
                continue;
            r = root[v] = ufFind(v);
            if (slot[r] < 0) {
                if (*np >= NL_PART_MAX)
                    continue;
                slot[r] = (*np)++;
                pt[slot[r]].alive = 0;
            }
            carLocal(inst, o, v, ax, l2, l);
            for (k = 0; k < 3; k++) {
                NPART *p = &pt[slot[r]];
                if (!p->alive || l[k] < p->mn[k])
                    p->mn[k] = l[k];
                if (!p->alive || l[k] > p->mx[k])
                    p->mx[k] = l[k];
            }
            pt[slot[r]].alive = 1;
        }
    }
}

static void walkLamps(const R3DINST *inst, R3DOBJ *o, int depth, float (*ax)[3], const float *l2, NPART *pt, int *np)
{
    R3DOBJ *ch;
    if (!o || depth > 32)
        return;
    if (o->nVerts && isLampMesh(o->name))
        partsOf(inst, o, ax, l2, pt, np);
    if ((ch = o->child) != NULL)
        do {
            walkLamps(inst, ch, depth + 1, ax, l2, pt, np);
            ch = ch->next;
        } while (ch && ch != o->child);
}

/* the parts sorted to heads (the front half, under the roof), tails (the rear half) and roof lamps (over the
 * body's top); a part holding a smaller part's centre (a housing around its lenses) gives way to it */
static void modelLamps(const R3DINST *inst, NCAR *c)
{
    NPART pt[NL_PART_MAX];
    float ax[3][3], l2[3], *b = c->box, L = b[5] - b[2], H = b[4] - b[1];
    int np = 0, i, j, k;
    c->nHead = c->nTail = c->nRoof = 0;
    if (!carAxes(inst, ax, l2))
        return;
    walkLamps(inst, inst->root, 0, ax, l2, pt, &np);
    for (i = 0; i < np; i++)
        for (j = 0; j < np && pt[i].alive; j++) {
            float ci[2], si = 0, sj = 0, zi, zj, zm = (b[2] + b[5]) * 0.5f;
            int inside = 1;
            if (j == i || !pt[j].alive)
                continue;
            for (k = 0; k < 2; k++) {
                ci[k] = (pt[j].mn[k] + pt[j].mx[k]) * 0.5f;
                inside &= ci[k] >= pt[i].mn[k] - 1e-4f && ci[k] <= pt[i].mx[k] + 1e-4f;
                si += pt[i].mx[k] - pt[i].mn[k];
                sj += pt[j].mx[k] - pt[j].mn[k];
            }
            /* (equal ones: the lens, the one furthest out along the lamp's look: ahead from the front half,
             * behind from the rear) */
            zi = (pt[i].mn[2] + pt[i].mx[2]) * 0.5f >= zm ? pt[i].mx[2] : -pt[i].mn[2];
            zj = (pt[j].mn[2] + pt[j].mx[2]) * 0.5f >= zm ? pt[j].mx[2] : -pt[j].mn[2];
            if (inside && (sj < si * 0.9f || (sj <= si * 1.1f && zj > zi)))
                pt[i].alive = 0;
        }
    for (i = 0; i < np; i++) {
        NLAMP lp;
        float ext = 0.0f;
        if (!pt[i].alive)
            continue;
        for (k = 0; k < 3; k++) {
            lp.p[k] = (pt[i].mn[k] + pt[i].mx[k]) * 0.5f;
            if (pt[i].mx[k] - pt[i].mn[k] > ext)
                ext = pt[i].mx[k] - pt[i].mn[k];
        }
        lp.r = ext * 0.5f;
        if (ext < 0.003f || ext > 0.4f * L)     /* (a stray line / no lamp) */
            continue;
        {                           /* (a lamp looks along z: about as wide as high; a bar is not) */
            float dx = pt[i].mx[0] - pt[i].mn[0], dy = pt[i].mx[1] - pt[i].mn[1];
            if (dx > 2.2f * dy || dy > 2.2f * dx)
                continue;
        }
        /* (the lamp's place: on its lens' face, so its glow is not inside the lamp) */
        lp.p[2] = lp.p[2] >= (b[2] + b[5]) * 0.5f || lp.p[1] > b[1] + 0.85f * H ? pt[i].mx[2] + 0.004f
                                                                                 : pt[i].mn[2] - 0.004f;
        if (lp.p[1] > b[1] + 0.85f * H)
            c->roof[c->nRoof++] = lp;
        else if (lp.p[2] > b[2] + 0.8f * L)  /* (at the ends only: struts, bars are no lamps) */
            c->head[c->nHead++] = lp;
        else if (lp.p[2] < b[2] + 0.2f * L)
            c->tail[c->nTail++] = lp;
    }
    {                               /* (the roof lamps are the big ones: a part under half the biggest's size is
                                     * a mount or a small light under it, Warhammer's) */
        float big = 0.0f;
        int m = 0;
        for (i = 0; i < c->nRoof; i++)
            if (c->roof[i].r > big)
                big = c->roof[i].r;
        for (i = 0; i < c->nRoof; i++)
            if (c->roof[i].r >= 0.6f * big)
                c->roof[m++] = c->roof[i];
        c->nRoof = m;
    }
    for (i = 0; i < c->nRoof; i++)
        logLevel(5, "NIGHT: %s: roof lamp %i at %.3f %.3f %.3f (r %.3f)\n", inst->name, i, (double)c->roof[i].p[0],
                 (double)c->roof[i].p[1], (double)c->roof[i].p[2], (double)c->roof[i].r);
    if (np)
        logLevel(5, "NIGHT: %s: the model's lamps: %i head, %i tail, %i roof (of %i parts)\n", inst->name, c->nHead,
                 c->nTail, c->nRoof, np);
}

/* up to two lamps from n: the left ones' and the right ones' averages (cx: the car's middle); their count */
static int bySide(const NLAMP *in, int n, float cx, NLAMP *out)
{
    float s[2][4] = {{0}};
    int i, k, cnt[2] = {0, 0}, m = 0;
    for (i = 0; i < n; i++) {
        int sd = in[i].p[0] >= cx;
        for (k = 0; k < 3; k++)
            s[sd][k] += in[i].p[k];
        s[sd][3] += in[i].r;
        cnt[sd]++;
    }
    for (i = 0; i < 2; i++)
        if (cnt[i]) {
            for (k = 0; k < 3; k++)
                out[m].p[k] = s[i][k] / cnt[i];
            out[m].r = s[i][3] / cnt[i];
            m++;
        }
    return m;
}

static void norm(float *v)
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-8f)
        v[0] /= l, v[1] /= l, v[2] /= l;
}

/* ---- the model's own lens meshes lit (ptlight.c ptLightObject -> drv3d.c: an emissive colour on the draw) ----
 * A car's FAR* / *LAMP* mesh is a lens when every face-connected part of it is a flat disc facing along the car (not a
 * bar: no side over 2.2 x the other; thinner along z than half its width): the Overkill's FARI1_GRE1, the Warhammer's
 * FAR2_GRE1; the housings (FARI_GRE2 / FAR_GRE2: rings, bars, side plates) stay dark. Its kind by its place on the
 * body box (as the parts: the front fifth head, the rear fifth tail, else roof). Only car models (with the body mesh
 * ENVIR_CAR_BODY_body): racers and their LODs. A racer whose lamps of that kind are off (s_headLook / a mod's
 * rc.carLamps n = 0) keeps the glass dark. */

static int glassKind(const R3DOBJ *o)
{
    NPART pt[NL_PART_MAX];
    float ax[3][3], l2[3], box[6], zc = 0.0f, L;
    int np = 0, i;
    if (!o->inst || !carAxes(o->inst, ax, l2) || !carBox(o->inst, box))
        return -1;
    partsOf(o->inst, o, ax, l2, pt, &np);
    if (!np)
        return -1;
    for (i = 0; i < np; i++) {
        float dx = pt[i].mx[0] - pt[i].mn[0], dy = pt[i].mx[1] - pt[i].mn[1], dz = pt[i].mx[2] - pt[i].mn[2];
        if (!pt[i].alive || dx > 2.2f * dy || dy > 2.2f * dx || dz >= 0.5f * (dx > dy ? dx : dy))
            return -1;
        zc += (pt[i].mn[2] + pt[i].mx[2]) * 0.5f;
    }
    zc /= (float)np;
    L = box[5] - box[2];
    return zc < box[2] + 0.2f * L ? NIGHT_LAMP_TAIL : zc > box[2] + 0.8f * L ? NIGHT_LAMP_HEAD : NIGHT_LAMP_ROOF;
}

int nightGlassEmissive(const R3DOBJ *o, float *rgb)
{
    const float *col;
    int i, kind = -1;
    if (!s_on || !o || !o->inst || !o->nVerts || !isLampMesh(o->name))
        return 0;
    for (i = 0; i < s_nGlass && s_glass[i].o != o; i++)
        ;
    if (i < s_nGlass)
        kind = s_glass[i].kind;
    else {
        kind = glassKind(o);
        if (s_nGlass < NL_GLASS_MAX) {
            s_glass[s_nGlass].o = o;
            s_glass[s_nGlass++].kind = (signed char)kind;
            logLevel(5, "NIGHT: %s / %s: %s\n", o->inst->name, o->name, kind < 0 ? "not a lens" :
                     kind == NIGHT_LAMP_HEAD ? "head lamp glass" : kind == NIGHT_LAMP_TAIL ? "tail lamp glass" :
                     "roof lamp glass");
        }
    }
    if (kind < 0)
        return 0;
    for (i = 0; i < NL_CARS; i++)
        if (s_car[i].inst == o->inst) {
            const NCAR *c = &s_car[i];
            if ((kind == NIGHT_LAMP_HEAD && c->noHead) || (kind == NIGHT_LAMP_TAIL && c->noTail) ||
                (kind == NIGHT_LAMP_ROOF && !c->nRoof))
                return 0;
            break;
        }
    if (kind == NIGHT_LAMP_ROOF)    /* (the roof lamps' glass is not lit: it was flat white over its texture; the
                                     * user paints its own emission map instead, their wish 2026-12-04) */
        return 0;
    col = kind == NIGHT_LAMP_TAIL ? NL_TAIL : NL_HEAD;
    for (i = 0; i < 3; i++)
        rgb[i] = col[i] * NL_GLASS_GAIN * (kind == NIGHT_LAMP_TAIL ? NL_TAIL_MORE : 1.0f);
    return 1;
}

/* a beacon's flash 0 .. 1 now (a rotating lamp's sweep: a short bright peak; the right side half a turn later) */
static float sirenFlash(int j, int right)
{
    double t = (double)clock() / CLOCKS_PER_SEC * NL_SIREN_HZ + (right ? 0.5 : 0.0);
    float c = cosf((float)((t - floor(t)) * 6.2831853));
    (void)j;
    return c > 0.0f ? c * c * c : 0.0f;
}

/* the boost-only emissive texels (a mod's <texture>_emitboost, texdepth.c): 0 .. 1 while the racer's car boosts (both
 * beacons' flashes), 0 else */
float nightInstBoost(const R3DINST *inst)
{
    int i;
    if (!s_on || !inst)
        return 0.0f;
    for (i = 0; i < NL_CARS; i++)
        if (s_car[i].inst == inst) {
            float a, b;
            if (!s_car[i].boosting)
                return 0.0f;
            a = sirenFlash(0, 0), b = sirenFlash(0, 1);
            return 0.35f + 0.65f * (a > b ? a : b);
        }
    return 0.0f;
}

/* the emissive textures' red texels brighter while the car brakes (drv3d.c -> d3d8emu.c d8EmitBrake): the gain,
 * 1 when the instance is no racer's car or it does not brake */
float nightInstBraking(const R3DINST *inst)
{
    int i;
    if (!s_on || !inst)
        return 1.0f;
    for (i = 0; i < NL_CARS; i++)
        if (s_car[i].inst == inst)
            return (s_car[i].braking ? NL_BRAKE_GAIN : 1.0f) * NL_TAIL_MORE;
    return 1.0f;
}

static void addGlow(const float *pos, float size, const float *col, float alpha, const float *fwd)
{
    NGLOW *g;
    if (s_nGlow >= NL_GLOW_MAX)
        return;
    g = &s_glow[s_nGlow++];
    memcpy(g->pos, pos, sizeof(g->pos));
    g->size = size;
    memcpy(g->col, col, sizeof(g->col));
    g->alpha = alpha;
    g->road = 0;
    memset(g->right, 0, sizeof(g->right));
    if (fwd)
        memcpy(g->fwd, fwd, sizeof(g->fwd));
    else
        g->fwd[0] = g->fwd[1] = g->fwd[2] = 0.0f;
}

/* the lamps' soft spot ([Lighting] LampLights=1; the lead 2026-12-29: "a flat disc with a hard edge on the wall"): the
 * spot of the LampLights=0 look is full to 70 % of the way to its edge (the shaders' smoothstep). The soft one is full
 * on its axis only and falls as the smoothstep's square (the shaders: an axis shorter than 1) to nothing at a wider
 * edge, 1 - cos 2.29 times the old one's: the same light in all, half bright at the same angle */
#ifdef RC_NATIVE_RENDER
#define SPOT_SOFT (g_modern.lampLights)
#else
#define SPOT_SOFT 0
#endif

static void addSrc(const float *pos, float range, const float *col, float gain, const float *dir, float cosEdge)
{
    NSRC *s;
    int k;
    if (s_nSrc >= NL_SRC_MAX)
        return;
    s = &s_src[s_nSrc++];
    s->car = s_srcCar;
    s->road = 0;
    memcpy(s->pos, pos, sizeof(s->pos));
    s->range = range;
    for (k = 0; k < 3; k++)
        s->col[k] = col[k] * gain;
    if (dir) {
        memcpy(s->dir, dir, sizeof(s->dir));
        if (SPOT_SOFT) {
            cosEdge = 1.0f - 2.29f * (1.0f - cosEdge);
            cosEdge = cosEdge > 0.05f ? cosEdge : 0.05f;
        }
        s->cosEdge = cosEdge;
    } else {
        s->dir[0] = s->dir[1] = s->dir[2] = 0.0f;
        s->cosEdge = 0.0f;
    }
}

/* ---- the mods' lamp places (nightCarLamps, for the Lua API) ---- */

#define NL_OVR_MAX 32

typedef struct NOVR {
    char name[0x40];                /* the car instance's name or its model root's (case ignored) */
    NLAMP l[4][NL_PART_MAX / 2];    /* NIGHT_LAMP_HEAD / TAIL / ROOF / SIREN */
    int n[4];                       /* -1: the model's own / the body box's (sirens: none) */
} NOVR;

static NOVR s_ovr[NL_OVR_MAX];
static int s_nOvr;

int nightCarLamps(const char *car, int kind, const float (*pos)[3], int n, float size)
{
    NOVR *o = NULL;
    int i, k;
    if (!car || !car[0] || kind < NIGHT_LAMP_HEAD || kind > NIGHT_LAMP_SIREN || n < -1 || n > NL_PART_MAX / 2 ||
        (n > 0 && !pos))
        return 0;
    for (i = 0; i < s_nOvr && !o; i++)
        if (!_stricmp(s_ovr[i].name, car))
            o = &s_ovr[i];
    if (!o) {
        if (n < 0)
            return 1;
        if (s_nOvr >= NL_OVR_MAX)
            return 0;
        o = &s_ovr[s_nOvr++];
        memset(o, 0, sizeof(*o));
        strncpy(o->name, car, sizeof(o->name) - 1);
        o->n[0] = o->n[1] = o->n[2] = o->n[3] = -1;
    }
    o->n[kind] = n;
    for (i = 0; i < n; i++) {
        for (k = 0; k < 3; k++)
            o->l[kind][i].p[k] = pos[i][k];
        o->l[kind][i].r = size > 0.0f ? size * 0.5f : 0.012f;
    }
    for (i = 0; i < NL_CARS; i++)   /* (the cars take it at their next frame) */
        s_car[i].inst = NULL;
    logLevel(5, "NIGHT: lamps of %s: %s %i (a mod's)\n", car,
             kind == 0 ? "head" : kind == 1 ? "tail" : kind == 2 ? "roof" : "siren", n);
    return 1;
}

static void applyOverride(const R3DINST *inst, NCAR *c)
{
    int i, k;
    for (i = 0; i < s_nOvr; i++)
        if (!_stricmp(s_ovr[i].name, inst->name) || (inst->root && !_stricmp(s_ovr[i].name, inst->root->name)))
            for (k = 0; k < 4; k++) {
                NLAMP *dst = k == 0 ? c->head : k == 1 ? c->tail : k == 2 ? c->roof : c->siren;
                int *cnt = k == 0 ? &c->nHead : k == 1 ? &c->nTail : k == 2 ? &c->nRoof : &c->nSiren;
                if (s_ovr[i].n[k] < 0)
                    continue;
                memcpy(dst, s_ovr[i].l[k], sizeof(NLAMP) * s_ovr[i].n[k]);
                *cnt = s_ovr[i].n[k];
                if (k == 0)
                    c->noHead = s_ovr[i].n[k] == 0, c->ovrHead = 1;
                else if (k == 1)
                    c->noTail = s_ovr[i].n[k] == 0, c->ovrTail = 1;
            }
}

/* the head lamps of the cars without lamp meshes, as their bodies are painted (looked at from the front, the
 * user's wish 2026-12-03 "the other cars' headlights too, except those that have none"): the instance's name, the
 * two lamps' x from the middle and y from the bottom of the body box (shares of its width / height), the glow's
 * half size (of the width); x < 0: the car has no head lamps (-2: no tail lamps either); a second pair where it
 * has spot lamps too. Cars not listed: 0.36, 0.40, 0.16. */
static const struct {
    const char *name;
    float fx, fy, r;
    float fx2, fy2, r2;                     /* a second pair: the extra spot lamps (r2 0: none) */
} s_headLook[] = {
    {"Car1", 0.36f, 0.40f, 0.16f},          /* Overkill: the painted lamps in the grille's corners */
    {"Car2", -1.0f, 0.0f, 0.0f},            /* Buggy: none */
    {"Car3", 0.36f, 0.40f, 0.16f},          /* Warhammer: the round lamps by the bumper */
};

static void headLook(const R3DINST *inst, NCAR *c)
{
    int i;
    c->noHead = c->noTail = 0;
    c->hfx = 0.36f, c->hfy = 0.40f, c->hr = 0.16f, c->hr2 = 0.0f;
    for (i = 0; i < (int)(sizeof(s_headLook) / sizeof(s_headLook[0])); i++)
        if (!_stricmp(s_headLook[i].name, inst->name)) {
            if (s_headLook[i].fx < 0.0f)
                c->noHead = 1, c->noTail = s_headLook[i].fx < -1.5f;
            else {
                c->hfx = s_headLook[i].fx, c->hfy = s_headLook[i].fy, c->hr = s_headLook[i].r;
                c->hfx2 = s_headLook[i].fx2, c->hfy2 = s_headLook[i].fy2, c->hr2 = s_headLook[i].r2;
            }
            break;
        }
}

/* a racer's lamps: two heads (spot lights), two tails (small red lights, brighter while it brakes), a white
 * reversing lamp under each tail while it backs up, the model's roof lamps (spot lights ahead). The brake and the
 * reverse follow the car's controls and its motion (a network car's controls come with its states: netcar.c's
 * event byte, so every player sees the same) */
static void carLamps(int i)
{
    const float *m, *vel;
    struct COLLOBJ *obj;
    struct CARPHYS *ph;
    R3DINST *inst;
    NCAR *c = &s_car[i];
    NLAMP hd[2], tl[2], rf[2];
    float b[6], L, W, H, cx, l[3], w[3], fwd[3], up[3], back[3], dir[3], tip = NL_TIP * 0.0174533f, s;
    int k, j, nh, nt, nr, braking, reversing;
    if (!racerCar(i, &m, NULL, &vel, &obj) || !(inst = racerInst(obj)) || (inst->flags & 3))
        return;
    if (c->inst != inst) {
        c->inst = inst;
        c->ok = carBox(inst, c->box);
        if (!c->ok) {               /* (no body mesh: a box from the sphere) */
            float r = inst->sphere[3] > 0.0f && inst->sphere[3] < 50.0f ? inst->sphere[3] : 0.3f;
            c->box[0] = -0.45f * r, c->box[3] = 0.45f * r;
            c->box[1] = -0.25f * r, c->box[4] = 0.25f * r;
            c->box[2] = -0.8f * r, c->box[5] = 0.8f * r;
        }
        modelLamps(inst, c);
        headLook(inst, c);
        c->ovrHead = c->ovrTail = 0;
        c->nSiren = 0;
        applyOverride(inst, c);
        logLevel(5, "NIGHT: racer %i (%s): lamps on the body box %.2f x %.2f x %.2f m%s\n", i, inst->name,
                 (double)(c->box[3] - c->box[0]), (double)(c->box[4] - c->box[1]), (double)(c->box[5] - c->box[2]),
                 c->ok ? "" : " (from its sphere: no body mesh)");
    }
    memcpy(b, c->box, sizeof(b));
    L = b[5] - b[2], W = b[3] - b[0], H = b[4] - b[1], cx = (b[0] + b[3]) * 0.5f;
    fwd[0] = m[8], fwd[1] = m[9], fwd[2] = m[10];
    up[0] = m[4], up[1] = m[5], up[2] = m[6];
    norm(fwd);
    norm(up);
    for (k = 0; k < 3; k++)
        back[k] = -fwd[k];
    /* the controls */
    ph = racerPhys(obj);
    s = vel ? vel[0] * fwd[0] + vel[1] * fwd[1] + vel[2] * fwd[2] : 0.0f;
    braking = ph && ph->brake;
    reversing = s < -0.4f || (ph && (ph->ctrl[CTRL_BACK].flags & 1) && !braking && s < 0.4f);
    c->boosting = ph && ph->boost.firing;
    if (i == 0 && s_forceLamps)     /* (the test aid RCCARSRE_NIGHTLAMPS) */
        braking = s_forceLamps == 1, reversing = s_forceLamps == 2, c->boosting |= s_forceLamps == 3;
    if (reversing)
        braking = 0;
    c->braking = braking;
    /* the places: the model's lamps, else two on the body box */
    if (c->noHead)
        nh = 0;
    else if ((nh = bySide(c->head, c->nHead, cx, hd)) < 2 && !(nh == 1 && c->nHead == 1)) {
        for (j = 0; j < 2; j++) {
            hd[j].p[0] = cx + (j ? c->hfx : -c->hfx) * W, hd[j].p[1] = b[1] + c->hfy * H;
            hd[j].p[2] = b[5] + 0.01f * L;
            hd[j].r = c->hr * W;
        }
        nh = 2;
    }
    if (c->noTail)
        nt = 0;
    else if ((nt = bySide(c->tail, c->nTail, cx, tl)) < 2 && !(nt == 1 && c->nTail == 1)) {
        for (j = 0; j < 2; j++) {
            tl[j].p[0] = cx + (j ? 0.32f : -0.32f) * W, tl[j].p[1] = b[1] + 0.55f * H, tl[j].p[2] = b[2] - 0.01f * L;
            tl[j].r = 0.12f * W;
        }
        nt = 2;
    }
    nr = bySide(c->roof, c->nRoof, cx, rf);
    for (k = 0; k < 3; k++)
        dir[k] = fwd[k] * cosf(tip) - up[k] * sinf(tip);
    norm(dir);
    for (j = 0; j < nh; j++) {      /* the heads: a glow on the lamp, a spot from just ahead of it, toed out */
        float sp[3], hdir[3], side[3], toe = NL_TOE * 0.0174533f * (hd[j].p[0] >= cx ? 1.0f : -1.0f);
        side[0] = m[0], side[1] = m[1], side[2] = m[2];
        norm(side);
        if (!(c->ovrHead && c->nHead > 0)) {
            toWorld(m, hd[j].p, w);
            addGlow(w, hd[j].r > 0.08f * W ? hd[j].r : 0.08f * W, NL_HEAD, 0.9f, fwd);
            addGlow(w, NL_CORE * (hd[j].r > 0.08f * W ? hd[j].r : 0.08f * W), NL_GLASS, 1.0f, fwd);    /* the glass */
        }
        memcpy(l, hd[j].p, sizeof(l));
        l[2] += 0.02f * L;
        toWorld(m, l, sp);
        for (k = 0; k < 3; k++)
            hdir[k] = dir[k] * cosf(toe) + side[k] * sinf(toe);
        norm(hdir);
        addSrc(sp, L * 9.0f < 3.0f ? 3.0f : L * 9.0f, NL_HEAD, NL_HEAD_GAIN * 0.65f, hdir,
               cosf(NL_HEADCONE * 0.0174533f));
    }
    /* a mod's head lamps (the car parts editor, rc.carLamps; the user's report 2026-12-04: the Flashback's four lamps
     * glowed as two between them): a glow on each lamp where it was put; the spots above stay one a side */
    for (j = 0; !c->noHead && c->ovrHead && j < c->nHead; j++) {
        float r = c->head[j].r > 0.08f * W ? c->head[j].r : 0.08f * W;
        if (c->nHead > 2 && r > c->head[j].r * 1.5f)   /* (lamps side by side: their glows no wider than each) */
            r = c->head[j].r * 1.5f;
        toWorld(m, c->head[j].p, w);
        addGlow(w, r, NL_HEAD, 0.9f, fwd);
        addGlow(w, NL_CORE * r, NL_GLASS, 1.0f, fwd);
    }
    if (!c->noHead && c->hr2 > 0.0f && c->nHead == 0)  /* the second pair: spot lamps, wider and shorter */
        for (j = 0; j < 2; j++) {
            float sp[3];
            l[0] = cx + (j ? c->hfx2 : -c->hfx2) * W, l[1] = b[1] + c->hfy2 * H, l[2] = b[5] + 0.01f * L;
            toWorld(m, l, w);
            addGlow(w, c->hr2 * W, NL_HEAD, 0.9f, fwd);
            addGlow(w, NL_CORE * c->hr2 * W, NL_GLASS, 1.0f, fwd);
            l[2] += 0.02f * L;
            toWorld(m, l, sp);
            addSrc(sp, L * 6.0f < 2.5f ? 2.5f : L * 6.0f, NL_HEAD, NL_HEAD_GAIN * 0.45f, dir, cosf(30.0f * 0.0174533f));
        }
    for (j = 0; j < c->nRoof; j++) {    /* the roof lamps' glows; a spot each side, further and a little lower */
        memcpy(l, c->roof[j].p, sizeof(l));
        l[2] += c->roof[j].r * 1.2f;    /* (a lamp's radius ahead of the lens: the housing hides none of it) */
        toWorld(m, l, w);
        addGlow(w, c->roof[j].r * NL_ROOFGLOW, NL_HEAD, NL_ROOFGLOW_ALPHA, fwd);
    }
    for (j = 0; j < nr; j++) {
        float rd[3], t2 = NL_TIP * 2.0f * 0.0174533f;
        memcpy(l, rf[j].p, sizeof(l));
        l[2] += 0.02f * L;
        toWorld(m, l, w);
        for (k = 0; k < 3; k++)
            rd[k] = fwd[k] * cosf(t2) - up[k] * sinf(t2);
        norm(rd);
        addSrc(w, L * 12.0f < 4.0f ? 4.0f : L * 12.0f, NL_HEAD, NL_HEAD_GAIN * 0.5f, rd, cosf(NL_ROOFCONE * 0.0174533f));
    }
    /* the beacons (a mod's "siren" lamps; the user's wish 2026-12-04: the Redneck's beacons lit while it boosts, as on
     * the PS2, and their light in the dark): while boosting a flashing orange glow on each, the sides by turns, and
     * its light around the car */
    for (j = 0; c->boosting && j < c->nSiren; j++) {
        float f = sirenFlash(j, c->siren[j].p[0] >= cx), r = c->siren[j].r;
        if (f <= 0.02f)
            continue;
        memcpy(l, c->siren[j].p, sizeof(l));
        toWorld(m, l, w);
        addGlow(w, r * (2.2f + 1.6f * f), NL_SIREN, 0.25f + 0.65f * f, NULL);
        addGlow(w, NL_CORE * r * 1.6f, NL_GLASS, 0.6f * f, NULL);
        l[1] += r * 1.5f;           /* (above the beacon: the roof under it lit too) */
        toWorld(m, l, w);
        addSrc(w, L * 4.0f < 1.6f ? 1.6f : L * 4.0f, NL_SIREN, 1.3f * f, NULL, 0.0f);
    }
    for (j = 0; j < nt; j++) {      /* the tails: red, brighter braking; the reversing lamp under each */
        float g = braking ? NL_BRAKE_GAIN : 1.0f;
        int n1 = c->ovrTail && c->nTail > 0 ? c->nTail : 0, q;
        for (q = 0; q < (n1 ? n1 : 1) && (n1 ? j == 0 : 1); q++) {     /* (a mod's tails: a glow on each lamp) */
            const NLAMP *t = n1 ? &c->tail[q] : &tl[j];
            toWorld(m, t->p, w);
            addGlow(w, t->r * (braking ? 1.35f : 1.0f), NL_TAIL, (braking ? 1.0f : 0.85f) * NL_TAIL_MORE, back);
            addGlow(w, NL_CORE * t->r * (braking ? 1.2f : 1.0f), braking ? NL_TAILGLASS_BRAKE : NL_TAILGLASS,
                    NL_TAIL_MORE, back);    /* the lit glass */
            if (NL_NEW)                     /* a wide soft halo */
                addGlow(w, t->r * (braking ? 3.0f : 2.2f), NL_TAIL, braking ? 0.38f : 0.2f, back);
        }
        /* (the red light on the ground: one a side, a little outwards, short; the user's report 2026-12-04: "ha kettő
         * hátsó lámpa van akkor csak 1 piros fény látszódik" - the two wider ones of L x 0.7 / 0.95 ran into one pool) */
        memcpy(l, tl[j].p, sizeof(l));
        l[0] = cx + (l[0] - cx) * (NL_NEW ? 1.45f : 1.3f);
        l[2] -= (NL_NEW ? 0.22f : 0.10f) * L;
        toWorld(m, l, w);
        if (NL_NEW)
            addSrc(w, L * (braking ? 1.0f : 0.82f), NL_TAIL, (braking ? 1.9f : 1.0f) * (s_storm ? 0.55f : 1.0f), NULL, 0.0f);
        else
            addSrc(w, L * (braking ? 0.6f : 0.45f), NL_TAIL, NL_TAIL_GAIN * NL_TAIL_MORE * 0.8f * g, NULL, 0.0f);
        if (reversing) {
            memcpy(l, tl[j].p, sizeof(l));
            l[1] -= tl[j].r * 1.3f + 0.08f * H;
            toWorld(m, l, w);
            addGlow(w, tl[j].r * 0.9f, NL_REV, 0.95f, back);
        }
    }
    if (reversing && nt > 0) {      /* one white spot behind (the two lamps' middle); none on a car without tail
                                     * lamps (the user 2026-12-04: "aminek nincs lámpája annak az autónak tolatólámpája
                                     * se legyen" - the CCCP rocket, a mod's car with tail n = 0) */
        float rd[3];
        l[0] = cx, l[1] = (nt ? tl[0].p[1] : b[1] + 0.5f * H) - 0.1f * H, l[2] = b[2] - 0.02f * L;
        toWorld(m, l, w);
        for (k = 0; k < 3; k++)     /* (tipped 22 degrees down: the ground just behind) */
            rd[k] = back[k] * 0.927f - up[k] * 0.375f;
        norm(rd);
        addSrc(w, L * 3.5f < 1.5f ? 1.5f : L * 3.5f, NL_REV, NL_REV_GAIN, rd, cosf(55.0f * 0.0174533f));
    }
}

/* ---- the traffic's lamps (2026-12-29, the user: "the lamps of the traffic, only the moving one ... a simple one like
 * the original's and a renewed kind of front and rear lamps") ----
 * Only road cars that drive (roadcar.c roadcarState2). Simple (LampLights=0): at night / in storm, the head lamps as they
 * were (a glow and a spot from each `fara` node) and a plain red glow on each tail lamp; by day nothing is added to the
 * original's own head lamps in its tunnels. Renewed (LampLights=1): the lamps' glass lit, a soft halo that fades with the
 * distance, a cone from each head lamp, a small red pool behind, the brake lamps while it slows; by day too where the
 * original lights them (the `roadcar_*` volumes) and, faint, in fog.
 * The places: s_road for the base game's four models (read off their textures, in the instance's axes); a mod's model
 * (Hammer_<x>): its own (rc.carLamps by the model's name), else its head light nodes and two tails on its measured
 * rear, else (no such nodes) none. */
typedef struct NROAD {
    const char *name;
    float head[5], tail[5];         /* x (both sides), y, z, half width, half height; half width 0: none */
    float rear[3], front[3];        /* small marker lamps up on a box (x, y, z); y 0: none */
} NROAD;
static const NROAD s_road[] = {
    {"Truck", {0.635f, 0.84f, 2.20f, 0.14f, 0.055f}, {0.675f, 0.90f, -2.17f, 0.09f, 0.07f}, {0, 0, 0}, {0, 0, 0}},
    {"Trailer", {0.635f, 0.84f, 2.20f, 0.14f, 0.055f}, {0.855f, 0.69f, -3.24f, 0.09f, 0.045f}, {0.86f, 2.04f, -3.24f},
     {0.87f, 2.03f, 1.11f}},        /* (its tails on the box it carries) */
    {"Hammer", {0.59f, 1.04f, 2.60f, 0.10f, 0.10f}, {0.86f, 1.14f, -2.48f, 0.07f, 0.12f}, {0, 0, 0}, {0, 0, 0}},
    {"Btr", {0.80f, 1.34f, 2.19f, 0.075f, 0.075f}, {1.25f, 1.73f, -4.03f, 0.07f, 0.06f}, {0, 0, 0}, {0, 0, 0}},
};
static int s_roadLit;               /* a road car's lamps are lit this frame */
static const float NL_AMBER[3] = {1.00f, 0.50f, 0.10f};

#ifdef RC_NATIVE_RENDER
#define ROAD_NEW (g_modern.lampLights)
#else
#define ROAD_NEW 0
#endif

int nightRoadHaze(void)
{
    const WEATHERDEF *w = ROAD_NEW ? weatherDef() : NULL;
    return w && (w->fog || w->rain || w->snow);
}

struct TEXTURE *nightGlowTexture(void)
{
    return nightTexture("night_glow", 1);
}

void nightRoadInit(void)
{
    if (!ROAD_NEW)
        return;
    s_texGlow = nightTexture("night_glow", 1);     /* (found again by name while it lives) */
    s_texPanel = nightTexture("night_panel", 2);
}

/* the lamps of a kind on a road car, in its axes; their count (at most max) */
static int roadPlaces(const ROADCARSTATE *st, int kind, NLAMP *out, float (*half)[2], int max)
{
    const NROAD *t = NULL;
    const float *p;
    int i, n = 0, own = !_stricmp(st->model, st->proto);
    for (i = 0; i < s_nOvr; i++)    /* (a mod's places) */
        if ((!_stricmp(s_ovr[i].name, st->proto) || !_stricmp(s_ovr[i].name, st->inst->name)) && s_ovr[i].n[kind] >= 0) {
            for (; n < s_ovr[i].n[kind] && n < max; n++) {
                out[n] = s_ovr[i].l[kind][n];
                half[n][0] = half[n][1] = out[n].r;
            }
            return n;
        }
    for (i = 0; own && i < (int)(sizeof(s_road) / sizeof(s_road[0])); i++)
        if (!_stricmp(s_road[i].name, st->model))
            t = &s_road[i];
    if (!t && !st->nodes)
        return 0;
    for (i = 0; i < 2 && i < max; i++) {
        float s = i ? 1.0f : -1.0f;
        if (t) {
            p = kind == NIGHT_LAMP_HEAD ? t->head : t->tail;
            out[n].p[0] = s * p[0], out[n].p[1] = p[1], out[n].p[2] = p[2];
            half[n][0] = p[3], half[n][1] = p[4];
        } else {                    /* (a mod's model on the class's nodes: the corners of its measured box) */
            const float *b = st->box;
            out[n].p[0] = (b[0] + b[3]) * 0.5f + s * 0.36f * (b[3] - b[0]);
            out[n].p[1] = b[1] + 0.45f * (b[4] - b[1]);
            out[n].p[2] = kind == NIGHT_LAMP_HEAD ? b[5] + 0.01f : b[2] - 0.01f;
            half[n][0] = half[n][1] = 0.04f * (b[3] - b[0]);
        }
        out[n].r = half[n][0] > half[n][1] ? half[n][0] : half[n][1];
        n++;
    }
    return n;
}

static void roadGlow(const float *p, float size, const float *col, float a, const float *fwd)
{
    int n = s_nGlow;
    addGlow(p, size, col, a, fwd);
    if (s_nGlow > n)
        s_glow[n].road = ROAD_NEW ? 1 : 2;
}

/* a lamp's lit glass: a patch of light of its own shape, 1.5 cm before it */
static void roadGlass(const float *m, const float *p, const float *half, const float *col, float a, const float *fwd)
{
    NGLOW *g;
    float side[3] = {m[0], m[1], m[2]}, up[3] = {m[4], m[5], m[6]};
    int k, n = s_nGlow;
    addGlow(p, 0.0f, col, a, fwd);
    if (s_nGlow == n)
        return;
    g = &s_glow[n];
    g->road = 1;
    norm(side);
    norm(up);
    for (k = 0; k < 3; k++) {
        g->pos[k] += fwd[k] * 0.015f;
        g->right[k] = side[k] * half[0] * 1.15f;
        g->up[k] = up[k] * half[1] * 1.15f;
    }
}

static void roadSrc(const float *p, float range, const float *col, float gain, const float *dir, float cosEdge)
{
    int n = s_nSrc;
    addSrc(p, range, col, gain, dir, cosEdge);
    if (s_nSrc > n)
        s_src[n].road = 1;
}

/* road car i's lamps: -1 past the slots */
static int roadLamps(int i)
{
    ROADCARSTATE st;
    NLAMP hd[4], tl[4];
    float hh[4][2], th[4][2], w[3], fwd[3], back[3], up[3], side[3], k;
    const float *m;
    int r = roadcarState2(i, &st), nh, nt, j, c;
    if (r <= 0)
        return r;
    if (!st.lit)
        return 0;
    m = st.inst->matrix;
    for (c = 0; c < 3; c++)
        side[c] = m[c], up[c] = m[4 + c], fwd[c] = m[8 + c];
    norm(side), norm(up), norm(fwd);
    for (c = 0; c < 3; c++)
        back[c] = -fwd[c];
    nh = roadPlaces(&st, NIGHT_LAMP_HEAD, hd, hh, 4);
    nt = roadPlaces(&st, NIGHT_LAMP_TAIL, tl, th, 4);
    if (!ROAD_NEW) {                /* the simple look */
        float p[2][3], dir[3], d = 0.0f;
        int n = roadcarLamps(i, p, dir);
        if (!s_on)
            return 0;
        for (j = 0; j < n; j++)
            roadGlow(p[j], 0.18f, NL_HEAD, 0.9f, fwd);
        if (n == 2)
            d = sqrtf((p[0][0] - p[1][0]) * (p[0][0] - p[1][0]) + (p[0][1] - p[1][1]) * (p[0][1] - p[1][1]) +
                      (p[0][2] - p[1][2]) * (p[0][2] - p[1][2]));
        for (c = 0; c < 3; c++)
            dir[c] = fwd[c];
        dir[1] -= 0.1f;
        norm(dir);
        for (j = 0; j < n; j++)
            addSrc(p[j], d > 0.2f ? d * 9.0f : 10.0f, NL_HEAD, NL_HEAD_GAIN * (n == 2 ? 0.6f : 1.0f), dir,
                   cosf(NL_CONE * 0.0174533f));
        for (j = 0; n <= 0 && j < nh; j++) {    /* (no nodes, the Btr, a mod's places: the glow only) */
            toWorld(m, hd[j].p, w);
            roadGlow(w, hd[j].r * 2.0f, NL_HEAD, 0.9f, fwd);
        }
        for (j = 0; j < nt; j++) {
            toWorld(m, tl[j].p, w);
            roadGlow(w, tl[j].r * 1.6f, NL_TAIL, 0.85f, back);
        }
        return 1;
    }
    s_roadLit = 1;
    k = s_on ? (s_storm ? 0.85f : 1.0f) : nightRoadHaze() ? 0.4f : 0.45f;
    for (j = 0; j < nh; j++) {
        float dir[3], toe = nh > 1 ? 3.0f * 0.0174533f * (hd[j].p[0] >= 0.0f ? 1.0f : -1.0f) : 0.0f, tip = 4.5f * 0.0174533f;
        int big = hd[j].r > 0.05f;  /* (a cart's small lantern reaches less) */
        toWorld(m, hd[j].p, w);
        roadGlass(m, w, hh[j], NL_GLASS, 0.9f * k, fwd);
        roadGlow(w, hd[j].r * 2.2f, NL_HEAD, 0.55f * k, fwd);
        roadGlow(w, hd[j].r * 5.0f, NL_HEAD, 0.22f * k, fwd);
        for (c = 0; c < 3; c++)
            dir[c] = fwd[c] * cosf(tip) - up[c] * sinf(tip) + side[c] * sinf(toe);
        norm(dir);
        for (c = 0; c < 3; c++)
            w[c] += fwd[c] * 0.05f;
        roadSrc(w, big ? 20.0f : 7.0f, NL_HEAD, NL_HEAD_GAIN * (big ? 0.85f : 0.4f) * k, dir, cosf(27.0f * 0.0174533f));
    }
    for (j = 0; j < nt; j++) {
        toWorld(m, tl[j].p, w);
        roadGlass(m, w, th[j], st.braking ? NL_TAILGLASS_BRAKE : NL_TAIL, 1.0f * k, back);
        roadGlow(w, tl[j].r * (st.braking ? 3.2f : 2.3f), NL_TAIL, (st.braking ? 1.0f : 0.7f) * k, back);
        roadGlow(w, tl[j].r * (st.braking ? 6.0f : 4.5f), NL_TAIL, (st.braking ? 0.30f : 0.13f) * k, back);
    }
    if (nt > 0) {                   /* one red pool behind (both lamps' middle) */
        float l[3] = {0.0f, tl[0].p[1] * 0.7f, tl[0].p[2] - 0.8f};
        float sz = tl[0].r > 0.05f ? 1.0f : 0.5f;
        toWorld(m, l, w);
        roadSrc(w, (st.braking ? 5.8f : 4.5f) * sz, NL_TAIL, (st.braking ? 2.1f : 1.15f) * k, NULL, 0.0f);
    }
    for (c = 0; c < (int)(sizeof(s_road) / sizeof(s_road[0])); c++)     /* the box's marker lamps */
        if (s_road[c].rear[1] > 0.0f && !_stricmp(s_road[c].name, st.proto))
            for (j = 0; j < 4; j++) {
                float l[3];
                memcpy(l, j < 2 ? s_road[c].rear : s_road[c].front, sizeof(l));
                l[0] *= j & 1 ? 1.0f : -1.0f;
                toWorld(m, l, w);
                roadGlow(w, 0.09f, j < 2 ? NL_TAIL : NL_AMBER, 0.6f * k, j < 2 ? back : fwd);
            }
    return 1;
}

/* the frame's lamps (once a frame: the views share them) */
static void build(void)
{
    int i;
    if (s_frameBuilt == g_d8.presentN)
        return;
    s_frameBuilt = g_d8.presentN;
    s_nSrc = s_nGlow = 0;
    s_roadLit = 0;
    for (i = 0; s_on && i < NL_CARS; i++) {
        s_srcCar = i;
        carLamps(i);
    }
    s_srcCar = -1;
    for (i = 0; i < NL_ROADS; i++)
        if (roadLamps(i) < 0)
            break;
    if (s_on && !s_logged) {
        s_logged = 1;
        logMsg("NIGHT: the first frame's lamps: %i light(s), %i glow(s)", s_nSrc, s_nGlow);
    }
}

/* (night.h) */
int nightRoadDay(void)
{
    if (s_on || !ROAD_NEW)
        return 0;
    build();
    return s_roadLit;
}

/* a road car's lamps go out between 45 m and the 60 m at which the class stops drawing it */
static float roadFade(float d)
{
    d = (60.0f - d) / 15.0f;
    return d < 0.0f ? 0.0f : d > 1.0f ? 1.0f : d * d * (3.0f - 2.0f * d);
}

int nightViewLights(const float *eye, float (*pos)[4], float (*col)[4], float (*dir)[4], int max)
{
    float d[NL_SRC_MAX];
    int used[NL_SRC_MAX], n = 0, i, k;
    if ((!s_on && !nightRoadDay()) || max <= 0)
        return 0;
    build();
    for (i = 0; i < s_nSrc; i++) {
        float x = s_src[i].pos[0] - eye[0], y = s_src[i].pos[1] - eye[1], z = s_src[i].pos[2] - eye[2];
        d[i] = sqrtf(x * x + y * y + z * z) - s_src[i].range;
        if (s_src[i].road)          /* (its long reach does not push the racers' own lamps out) */
            d[i] += s_src[i].range * 0.6f;
        used[i] = 0;
    }
    if (!s_nShadow)
        s_shCar[0] = s_shCar[1] = -2;
    while (n < max) {               /* (the next nearest by its reach's edge) */
        int best = -1;
        for (i = 0; i < s_nSrc; i++)
            if (!used[i] && d[i] < 120.0f && (best < 0 || d[i] < d[best]))
                best = i;
        if (best < 0)
            break;
        used[best] = 1;
        for (k = 0; k < 3; k++) {
            pos[n][k] = s_src[best].pos[k];
            col[n][k] = s_src[best].col[k] * (s_src[best].road ? roadFade(d[best] + s_src[best].range * 0.4f) : 1.0f);
            dir[n][k] = s_src[best].dir[k];
        }
        pos[n][3] = s_src[best].range;
        col[n][3] = 0.0f;
        for (k = 0; k < s_nShadow; k++)     /* (a shadowing racer's spot: its shadow, nightLampShadows) */
            if (s_src[best].car >= 0 && s_src[best].car == s_shCar[k] && s_src[best].cosEdge > 0.0f)
                col[n][3] = (float)(k + 1);
        dir[n][3] = s_src[best].cosEdge;
        if (SPOT_SOFT && s_src[best].cosEdge > 0.0f) {
            /* (the shaders' smoothstep(w, lerp(w, 1, 0.3), dot(ray, dir)) made to reach 1 on the axis only: dir's length
             * s = w + 0.3 (1 - w), w = s cos(edge)) */
            float s = 0.3f / (1.0f - 0.7f * s_src[best].cosEdge);
            for (k = 0; k < 3; k++)
                dir[n][k] *= s;
            dir[n][3] *= s;
        }
        n++;
    }
    s_nShadow = 0;                  /* (until the next view's rtshadow.c pass picks them again) */
    return n;
}

/* (2026-12-04, the user: "the ball, the box lit by a lamp in the dark cast no shadow") the head lamps' shadows of the
 * racers nearest to eye (at most max, within 40 m): per racer one frustum over all its spot lamps (heads and roof
 * spots): from their mean place along their mean direction, wide enough for every spot's cone, as long as the
 * longest; racer: whose (rtshadow.c leaves that car out of its own map). rtshadow.c draws a shadow map layer per
 * frustum; nightViewLights then marks those racers' spot lights with it (ptlight.c -> d8PointLightsSet). */
int nightLampShadows(const float *eye, NLAMPSHADOW *out, int max)
{
    float dist[NL_CARS];
    int i, k, n = 0, c;
    s_nShadow = 0;
    if (!s_on || max <= 0)
        return 0;
    build();
    for (c = 0; c < NL_CARS; c++) {
        float p[3] = {0, 0, 0}, d[3] = {0, 0, 0}, l;
        int m = 0;
        dist[c] = -1.0f;
        for (i = 0; i < s_nSrc; i++)
            if (s_src[i].car == c && s_src[i].cosEdge > 0.0f) {
                for (k = 0; k < 3; k++)
                    p[k] += s_src[i].pos[k], d[k] += s_src[i].dir[k];
                m++;
            }
        if (!m)
            continue;
        l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (!(l > 1e-4f))
            continue;
        for (k = 0; k < 3; k++)
            p[k] /= (float)m, d[k] /= l;
        {
            float dx = p[0] - eye[0], dy = p[1] - eye[1], dz = p[2] - eye[2];
            dist[c] = sqrtf(dx * dx + dy * dy + dz * dz);
        }
        if (dist[c] > 40.0f)
            dist[c] = -1.0f;
    }
    while (n < max) {
        int best = -1;
        for (c = 0; c < NL_CARS; c++)
            if (dist[c] >= 0.0f && (best < 0 || dist[c] < dist[best]))
                best = c;
        if (best < 0)
            break;
        dist[best] = -1.0f;
        {
            NLAMPSHADOW *o = &out[n];
            float half = 0.0f, d[3] = {0, 0, 0}, l;
            int m = 0;
            memset(o, 0, sizeof(*o));
            for (i = 0; i < s_nSrc; i++)
                if (s_src[i].car == best && s_src[i].cosEdge > 0.0f) {
                    for (k = 0; k < 3; k++)
                        o->pos[k] += s_src[i].pos[k], d[k] += s_src[i].dir[k];
                    if (s_src[i].range > o->range)
                        o->range = s_src[i].range;
                    m++;
                }
            l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (k = 0; k < 3; k++)
                o->pos[k] /= (float)m, o->dir[k] = d[k] / l;
            for (i = 0; i < s_nSrc; i++)    /* (each spot's edge from the mean axis, and its offset from the mean place) */
                if (s_src[i].car == best && s_src[i].cosEdge > 0.0f) {
                    float c0 = s_src[i].dir[0] * o->dir[0] + s_src[i].dir[1] * o->dir[1] + s_src[i].dir[2] * o->dir[2];
                    float a = acosf(c0 > 1.0f ? 1.0f : c0) + acosf(s_src[i].cosEdge > 1.0f ? 1.0f : s_src[i].cosEdge);
                    if (a > half)
                        half = a;
                }
            half += 0.12f;              /* (the lamps' spread across the car, ~7 degrees) */
            o->halfAngle = half > 1.3f ? 1.3f : half;
            o->racer = best;
            s_shCar[n] = best;
        }
        n++;
    }
    s_nShadow = n;
    return n;
}

/* the light at a world place (the user's wish 2026-12-04: "a fény tudjon vetődni a porzásra" - the lamps lighting the
 * dust): the night's own light plus every lamp's that reaches it (the shaders' falloff and spot edge, no surface
 * facing: a cloud of dust scatters every way, so half of a surface turned to it); 0 when the night is off */
int nightLightAt(const float *pos, float *rgb)
{
    int i, k;
    float gain = g_modern.pointLightGain > 0.0f ? g_modern.pointLightGain : 1.0f;
    if (!s_on || !pos)
        return 0;
    build();
    for (k = 0; k < 3; k++)
        rgb[k] = s_storm ? NL_STORM[k] : NL_MOON[k];
    for (i = 0; i < s_nSrc; i++) {
        const NSRC *s = &s_src[i];
        float L[3], d2, r2 = s->range * s->range, t, sp = 1.0f;
        for (k = 0; k < 3; k++)
            L[k] = s->pos[k] - pos[k];
        d2 = L[0] * L[0] + L[1] * L[1] + L[2] * L[2];
        if (d2 >= r2)
            continue;
        t = 1.0f - d2 / r2;
        if (s->dir[0] || s->dir[1] || s->dir[2]) {
            float il = 1.0f / sqrtf(d2 > 1e-8f ? d2 : 1e-8f), c, e0 = s->cosEdge, e1 = s->cosEdge + (1.0f - s->cosEdge) * (SPOT_SOFT ? 1.0f : 0.3f), x;
            c = -(L[0] * s->dir[0] + L[1] * s->dir[1] + L[2] * s->dir[2]) * il;
            x = (c - e0) / (e1 - e0);
            x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
            sp = x * x * (3.0f - 2.0f * x);
            if (SPOT_SOFT)
                sp *= sp;
        }
        for (k = 0; k < 3; k++)
            rgb[k] += s->col[k] * gain * t * t * sp * (s->road && !(s->cosEdge > 0.0f) ? 0.1f : 0.5f);  /* (a road
                                       car's red pool: else every raindrop behind it is red) */
    }
    return 1;
}

/* the moon's place for an eye: the sun mark's way (else a fixed one), raised to 32 degrees at least so the hills
 * do not hide it (beach_1's sun is low behind the rocks), at the mark's distance (else 300 m); size: SizeSun / 100 */
static void moonPos(const float *eye, float *p, float *size)
{
    float d[3], dist, hor, minEl = 32.0f * 0.0174533f;
    int k;
#ifdef RC_NATIVE_RENDER
    if (nsunPlace(eye, p)) {        /* (native renderer: the moon where the night's light comes from) */
        float q[3];
        if (!sunMark(q, size))
            *size = 0.06f;
        return;
    }
#endif
    if (sunMark(p, size)) {
        for (k = 0; k < 3; k++)
            d[k] = p[k] - eye[k];
        dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    } else {
        d[0] = 0.45f, d[1] = 0.55f, d[2] = 0.70f;
        dist = 300.0f;
        *size = 0.06f;
    }
    if (!(dist > 1.0f))
        dist = 300.0f;
    norm(d);
    hor = sqrtf(d[0] * d[0] + d[2] * d[2]);
    if (atan2f(d[1], hor) < minEl && hor > 1e-4f) {
        d[0] = d[0] / hor * cosf(minEl);
        d[2] = d[2] / hor * cosf(minEl);
        d[1] = sinf(minEl);
    }
    for (k = 0; k < 3; k++)         /* (0.35 of the way: the sky's dome is nearer than the mark up there; the disc's
                                     * size is the screen's, so the moon looks the same) */
        p[k] = eye[k] + d[k] * dist * 0.35f;
}

/* ---- the test aid RCCARSRE_NIGHTCAM ---- */

int nightCamAid(R3D_CAMERA *cam, int view, R3D_CAMERA *saved)
{
    static int mode = -1, who;
    static const char *instName;
    const float *m;
    float eye[3], at[3], fwd[3], p[3], size;
    int k;
    if (mode < 0) {
        const char *e = getenv("RCCARSRE_NIGHTCAM"), *r = getenv("RCCARSRE_NIGHTCAM_RACER");
        mode = !e ? 0 : !_stricmp(e, "front") ? 1 : !_stricmp(e, "moon") ? 2 : !_stricmp(e, "rear") ? 3 :
               !_stricmp(e, "chase") ? 4 : 0;
        who = r ? atoi(r) : 0;
        instName = getenv("RCCARSRE_NIGHTCAM_INST");    /* (chase: this instance instead - a walker, a road car) */
    }
    /* (chase: day or night, high behind racer RCCARSRE_NIGHTCAM_RACER - an AI's path seen from above) */
    if (mode == 4 && instName && view == 0 && cam && g_scene) {
        R3DINST *in = instFindName(g_scene, instName);
        if (!in)
            return 0;
        m = in->matrix;
    } else if (!mode || (!s_on && mode != 4) || view != 0 || !cam || !racerCar(mode == 4 ? who : 0, &m, NULL, NULL, NULL))
        return 0;
    *saved = *cam;
    fwd[0] = m[8], fwd[1] = 0.0f, fwd[2] = m[10];
    norm(fwd);
    if (mode == 4) {
        /* (test aids for a big thing - an oil pump, a windmill: RCCARSRE_NIGHTCAM_DIST=<m> back and RCCARSRE_NIGHTCAM_UP=<m>
         * up instead of 2.6 / 1.6, looking at the thing itself; RCCARSRE_NIGHTCAM_SIDE=1: from its side) */
        const char *ed = getenv("RCCARSRE_NIGHTCAM_DIST"), *eu = getenv("RCCARSRE_NIGHTCAM_UP");
        float dist = ed ? (float)atof(ed) : 2.6f, upm = eu ? (float)atof(eu) : 1.6f;
        if (getenv("RCCARSRE_NIGHTCAM_SIDE")) {     /* (or =<degrees>: turned so far round it) */
            float t = fwd[0], g = (float)atof(getenv("RCCARSRE_NIGHTCAM_SIDE")), a = (g > 1.0f ? g : 90.0f) * 0.0174532925f;
            fwd[0] = t * cosf(a) + fwd[2] * sinf(a), fwd[2] = fwd[2] * cosf(a) - t * sinf(a);
        }
        for (k = 0; k < 3; k++) {
            eye[k] = m[12 + k] - fwd[k] * dist;
            at[k] = m[12 + k] + fwd[k] * (ed ? 0.0f : 1.5f);
        }
        eye[1] += upm;
    } else if (mode == 1 || mode == 3) {
        for (k = 0; k < 3; k++) {
            eye[k] = m[12 + k] + fwd[k] * (mode == 1 ? 1.6f : -1.1f);
            at[k] = m[12 + k];
        }
        eye[1] += 0.35f;
        at[1] += 0.05f;
    } else {
        for (k = 0; k < 3; k++)
            eye[k] = m[12 + k];
        eye[1] += 0.4f;
        moonPos(eye, p, &size);
        for (k = 0; k < 3; k++)
            at[k] = p[k];
    }
    camSetPos(cam, eye[0], eye[1], eye[2]);
    camLookAt(cam, at);
    camUpdate(cam);
    return 1;
}

/* ---- the glows and the moon ---- */

/* a screen-facing square of half size hs (m) at p, sorted, alpha (blend 1) or additive (2) */
static float s_spriteDepth;         /* > 0: the sprite's depth pushed this much further (drv.c drvDrawPoly flag 0x100000:
                                     * the depth buffer's value from z + this, its w - the fog - from z) */

static void sprite(R3D_CAMERA *cam, TEXTURE *tex, const float *p, float hs, unsigned color, int additive)
{
    RENDVERTEX v[4];
    RENDMAT m;
    float view[3], win[2], scr[2], hx, hy;
    int i;
    if (!tex)
        return;
    camPointToView(cam, p, view);
    if (!(cam->zn <= view[2]) || !(view[2] > 1e-3f))
        return;
    camViewToWin(cam, view, win);
    sunWinToScreen(cam, scr, win);
    hx = hs * cam->nearZ * cam->scaleX / view[2];
    hy = hs * cam->nearZ * cam->scaleY / view[2];
    if (hx > cam->vpW)
        return;
    memset(v, 0, sizeof(v));
    v[0].x = scr[0] - hx, v[0].y = scr[1] - hy, v[0].u0 = 0.0f, v[0].v0 = 0.0f;
    v[1].x = scr[0] + hx, v[1].y = scr[1] - hy, v[1].u0 = 1.0f, v[1].v0 = 0.0f;
    v[2].x = scr[0] + hx, v[2].y = scr[1] + hy, v[2].u0 = 1.0f, v[2].v0 = 1.0f;
    v[3].x = scr[0] - hx, v[3].y = scr[1] + hy, v[3].u0 = 0.0f, v[3].v0 = 1.0f;
    for (i = 0; i < 4; i++) {
        v[i].z = view[2];
        v[i].color = color;
    }
    memset(&m, 0, sizeof(m));
    m.flags = additive ? 0xa0000005u : 0xa0000003u;     /* (as the sun's disc: sorted, at its depth) */
    if (s_spriteDepth > 0.0f) {
        m.flags |= 0x100000u;
        memcpy(&m.unk08, &s_spriteDepth, sizeof(float));
    }
    m.nLayers = 1;
    m.layer[0] = tex;
    m.modern = REND_MOD_UNLIT;      /* (the night's light leaves its colour) */
    rendSetState(&m);
    rendPolyWorld(cam, 4, v, 0, &m);
}

/* a lit glass: the square of half sides right / up (m) at p, additive */
static void panel(R3D_CAMERA *cam, const NGLOW *g, unsigned color)
{
    static const float q[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
    RENDVERTEX v[4];
    RENDMAT m;
    int i, k;
    if (!s_texPanel)
        return;
    memset(v, 0, sizeof(v));
    for (i = 0; i < 4; i++) {
        float p[3], view[3], win[2], scr[2];
        for (k = 0; k < 3; k++)
            p[k] = g->pos[k] + g->right[k] * q[i][0] + g->up[k] * q[i][1];
        camPointToView(cam, p, view);
        if (!(cam->zn <= view[2]) || !(view[2] > 1e-3f))
            return;
        camViewToWin(cam, view, win);
        sunWinToScreen(cam, scr, win);
        v[i].x = scr[0], v[i].y = scr[1], v[i].z = view[2];
        v[i].u0 = q[i][0] * 0.5f + 0.5f, v[i].v0 = 0.5f - q[i][1] * 0.5f;
        v[i].color = color;
    }
    memset(&m, 0, sizeof(m));
    m.flags = 0xa0000005u;          /* (as a glow) */
    m.nLayers = 1;
    m.layer[0] = s_texPanel;
    m.modern = REND_MOD_UNLIT;
    rendSetState(&m);
    rendPolyWorld(cam, 4, v, 0, &m);
}

static unsigned argb(float a, const float *c)
{
    int k;
    unsigned out = 0;
    float v[4];
    v[0] = a, v[1] = c[0], v[2] = c[1], v[3] = c[2];
    for (k = 0; k < 4; k++) {
        float x = v[k] < 0.0f ? 0.0f : v[k] > 1.0f ? 1.0f : v[k];
        out = out << 8 | (unsigned)(x * 255.0f + 0.5f);
    }
    return out;
}

/* the stars (the user's wish 2026-12-04: "az éjszakához csináld meg a csillagokat is"): NL_STARS fixed directions
 * of the sky (a hash: azimuth even, elevation NL_STAR_MINEL .. 90 degrees, even on the sphere, so fewer up high),
 * each a dot of the glow texture (half size 1.5 .. 4.3 pixels of a 1080 line screen) at the moon's distance (as the
 * moon: the hills nearer than that hide them), additive; a few bright ones, most faint, a slow twinkle; a pale blue to
 * a warm white; none within the moon's halo, fainter towards the horizon (the haze) */
#define NL_STARS 900
#define NL_STAR_MINEL 9.0f

/* the sky dome's distance by direction (the user's report 2026-12-04: "a csillagok rácsúsznak a pályára a pálya mögé
 * kerüljenek a csillagok"): the stars' depth goes just in front of the dome, so the dome (it writes depth) leaves them
 * and every part of the track or the hills in front of it hides them. The dome: the level meshes with a sky texture
 * and the clouds (skyTexture; not the backdrop's hills - those hide the stars), triangles in
 * world space, gathered once per level. Grid: NS_AZ x NS_EL cells of azimuth x elevation (NS_EL0 .. 90 degrees), each
 * cell's centre ray against the triangles whose direction box covers it, again when the eye has moved NS_MOVE m */
#define NS_AZ 72
#define NS_EL 26
#define NS_EL0 (-40.0f)
#define NS_MOVE 1.0f

static const void *s_skyScene;
static float s_skyDist[NS_EL][NS_AZ], s_skyEye[3] = {1e30f, 1e30f, 1e30f};

static int skyTexture(const char *name)   /* (sky*, <level>_sky*, <level>_backdrop_sky*, <level>_clouds*) */
{
    char low[64];
    int i;
    for (i = 0; name[i] && i < 63; i++)
        low[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    low[i] = 0;
    return !strncmp(low, "sky", 3) || strstr(low, "_sky") || strstr(low, "_clouds");
}

static void skyGather(void)
{
    int m, f, l, n = 0, n0, cap = 0;
    free(s_skyTri);
    s_skyTri = NULL;
    s_skyScene = g_scene;
    for (m = 0; g_scene && g_scene->meshes && m < g_scene->nMeshes; m++) {
        const R3DOBJ *o = g_scene->meshes[m];
        if (!o || o->inst || o->nFaces <= 0 || !o->faces || !o->verts)
            continue;
        /* (2026-12-10, the user: "the stars show through the PS2 track's geometry") a blended sky writes no depth
         * (drv3d.c: draw & 1 without 0x40), so it hides nothing behind it: a converted PS2 level's sky is a small dome
         * inside the level, its buildings beyond it, and stars put just in front of it lay over them. Only a sky that
         * writes depth counts; without one the stars go to the far plane, behind every face */
        if ((o->draw & 1) && !(o->draw & 0x40))
            continue;
        n0 = n;
        for (f = 0; f < o->nFaces; f++) {
            const R3DFACE *fc = &o->faces[f];
            int sky = 0, c;
            for (l = 0; l < fc->nLayers && !sky; l++)
                sky = fc->tex && fc->tex[l] && skyTexture(fc->tex[l]->name);
            if (!sky || fc->n < 3 || !fc->idx)
                continue;
            for (c = 2; c < fc->n; c++) {       /* (a fan) */
                int k, ix[3] = {fc->idx[0], fc->idx[c - 1], fc->idx[c]};
                if (n == cap) {
                    void *p = realloc(s_skyTri, (size_t)(cap = cap ? cap * 2 : 1024) * sizeof(*s_skyTri));
                    if (!p)
                        goto done;
                    s_skyTri = p;
                }
                for (k = 0; k < 3; k++) {
                    if (ix[k] >= o->nVerts)
                        break;
                    if (o->flags & 0x10)
                        memcpy(s_skyTri[n][k], o->verts[ix[k]], sizeof(float) * 3);
                    else
                        toWorld(o->world, o->verts[ix[k]], s_skyTri[n][k]);
                }
                if (k == 3)
                    n++;
            }
        }
        if (n > n0)
            logLevel(5, "NIGHT: stars: the dome: %s (draw %x), %i triangle(s)\n", o->name, o->draw, n - n0);
    }
done:
    s_nSkyTri = n;
    s_skyEye[0] = 1e30f;
    logMsg("NIGHT: stars: the sky dome %i triangle(s)", n);
}

static void skyCellDir(int e, int a, float *d)
{
    float el = (NS_EL0 + (e + 0.5f) * (90.0f - NS_EL0) / NS_EL) * 0.0174533f, az = (a + 0.5f) * 6.2831853f / NS_AZ;
    d[0] = cosf(el) * cosf(az), d[1] = sinf(el), d[2] = cosf(el) * sinf(az);
}

/* the ray eye + t d against a triangle (Moller-Trumbore): t, or -1 */
static float rayTri(const float *o, const float *d, float (*t)[3])
{
    float e1[3], e2[3], p[3], s[3], q[3], det, u, v, r;
    int k;
    for (k = 0; k < 3; k++)
        e1[k] = t[1][k] - t[0][k], e2[k] = t[2][k] - t[0][k], s[k] = o[k] - t[0][k];
    p[0] = d[1] * e2[2] - d[2] * e2[1], p[1] = d[2] * e2[0] - d[0] * e2[2], p[2] = d[0] * e2[1] - d[1] * e2[0];
    det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (fabsf(det) < 1e-9f)
        return -1.0f;
    u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) / det;
    if (u < -1e-4f || u > 1.0001f)
        return -1.0f;
    q[0] = s[1] * e1[2] - s[2] * e1[1], q[1] = s[2] * e1[0] - s[0] * e1[2], q[2] = s[0] * e1[1] - s[1] * e1[0];
    v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det;
    if (v < -1e-4f || u + v > 1.0001f)
        return -1.0f;
    r = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
    return r > 0.0f ? r : -1.0f;
}

static void skyUpdate(const float *eye)
{
    int i, e, a, k;
    float dd = 0.0f;
    if (s_nSkyTri < 0 || s_skyScene != (const void *)g_scene)
        skyGather();
    for (k = 0; k < 3; k++)
        dd += (eye[k] - s_skyEye[k]) * (eye[k] - s_skyEye[k]);
    if (dd < NS_MOVE * NS_MOVE)
        return;
    memcpy(s_skyEye, eye, sizeof(s_skyEye));
    for (e = 0; e < NS_EL; e++)
        for (a = 0; a < NS_AZ; a++)
            s_skyDist[e][a] = -1.0f;
    for (i = 0; i < s_nSkyTri; i++) {   /* the triangle's direction box, its cells' rays against it */
        float az[3], el[3], lo, hi, elo = 1e9f, ehi = -1e9f;
        int e0, e1, a0, a1, wrap = 0;
        for (k = 0; k < 3; k++) {
            float d[3] = {s_skyTri[i][k][0] - eye[0], s_skyTri[i][k][1] - eye[1], s_skyTri[i][k][2] - eye[2]};
            float h = sqrtf(d[0] * d[0] + d[2] * d[2]);
            az[k] = atan2f(d[2], d[0]);
            el[k] = atan2f(d[1], h) * 57.29578f;
            if (el[k] < elo)
                elo = el[k];
            if (el[k] > ehi)
                ehi = el[k];
        }
        lo = hi = az[0];
        for (k = 1; k < 3; k++) {       /* (azimuths around the first corner's) */
            float x = az[k] - az[0];
            x = x > 3.14159265f ? x - 6.2831853f : x < -3.14159265f ? x + 6.2831853f : x;
            if (az[0] + x < lo)
                lo = az[0] + x;
            if (az[0] + x > hi)
                hi = az[0] + x;
        }
        if (hi - lo > 3.0f || ehi > 80.0f)  /* (around the zenith, or very near: every azimuth) */
            wrap = 1;
        e0 = (int)floorf((elo - NS_EL0) * NS_EL / (90.0f - NS_EL0)) - 1;
        e1 = (int)floorf((ehi - NS_EL0) * NS_EL / (90.0f - NS_EL0)) + 1;
        if (ehi > 80.0f)
            e1 = NS_EL - 1;
        if (e0 < 0)
            e0 = 0;
        if (e1 > NS_EL - 1)
            e1 = NS_EL - 1;
        a0 = wrap ? 0 : (int)floorf(lo * NS_AZ / 6.2831853f) - 1;
        a1 = wrap ? NS_AZ - 1 : (int)floorf(hi * NS_AZ / 6.2831853f) + 1;
        for (e = e0; e <= e1; e++)
            for (a = a0; a <= a1; a++) {
                int aa = ((a % NS_AZ) + NS_AZ) % NS_AZ;
                float d[3], t;
                skyCellDir(e, aa, d);
                t = rayTri(eye, d, s_skyTri[i]);
                if (t > 0.0f && (s_skyDist[e][aa] < 0.0f || t < s_skyDist[e][aa]))
                    s_skyDist[e][aa] = t;
            }
    }
}

/* the dome's distance towards d (the nearest of the cell and its neighbours), or -1 (no dome there) */
static float skyDistance(const float *d)
{
    float el = atan2f(d[1], sqrtf(d[0] * d[0] + d[2] * d[2])) * 57.29578f, az = atan2f(d[2], d[0]), best = -1.0f;
    int e = (int)floorf((el - NS_EL0) * NS_EL / (90.0f - NS_EL0)), a = (int)floorf(az * NS_AZ / 6.2831853f), i, j;
    for (i = e - 1; i <= e + 1; i++)
        for (j = a - 1; j <= a + 1; j++) {
            float t;
            if (i < 0 || i >= NS_EL)
                continue;
            t = s_skyDist[i][((j % NS_AZ) + NS_AZ) % NS_AZ];
            if (t > 0.0f && (best < 0.0f || t < best))
                best = t;
        }
    return best;
}

static void stars(R3D_CAMERA *cam, const float *eye, const float *moon, float moonTan)
{
    static float dir[NL_STARS][3], mag[NL_STARS], tint[NL_STARS], phase[NL_STARS];
    static int made;
    float md[3], mdist, dFar, px = (float)cam->vpH / 1080.0f, t = (float)(clock() % (600 * CLOCKS_PER_SEC)) / CLOCKS_PER_SEC;
    float cosHalo = cosf(atanf(moonTan * 5.0f));    /* (the halo's half angle: 5 x the disc's) */
    int i, k;
    if (!made) {
        for (i = 0; i < NL_STARS; i++) {
            float az = hash2(i, 17) * 6.2831853f, s0 = sinf(NL_STAR_MINEL * 0.0174533f);
            float se = s0 + (1.0f - s0) * hash2(i, 29), ce = sqrtf(1.0f - se * se), r = hash2(i, 41);
            dir[i][0] = ce * cosf(az), dir[i][1] = se, dir[i][2] = ce * sinf(az);
            mag[i] = r * r * r * r;             /* (most faint, a few bright) */
            tint[i] = hash2(i, 53);
            phase[i] = hash2(i, 67) * 6.2831853f;
        }
        made = 1;
    }
    for (k = 0; k < 3; k++)
        md[k] = moon[k] - eye[k];
    mdist = sqrtf(md[0] * md[0] + md[1] * md[1] + md[2] * md[2]);
    if (!(mdist > 1.0f))
        return;
    for (k = 0; k < 3; k++)
        md[k] /= mdist;
    /* (drawn at the moon's distance - further out the fog hid them, tried 3 km - but their depth pushed out to just in
     * front of the sky dome in their direction, skyUpdate: every part of the track nearer than the dome hides them; no
     * dome there: 0.95 of the far plane) */
    dFar = mdist;
    skyUpdate(eye);
    if (px < 0.5f)
        px = 0.5f;
    for (i = 0; i < NL_STARS; i++) {
        float p[3], c[3], a, hp, hs, toMoon = dir[i][0] * md[0] + dir[i][1] * md[1] + dir[i][2] * md[2];
        float haze = dir[i][1] < 0.35f ? dir[i][1] / 0.35f : 1.0f;
        if (toMoon > cosHalo)                   /* (the moon's halo hides them) */
            continue;
        a = (0.55f + 0.45f * mag[i]) * (0.82f + 0.18f * sinf(t * (1.3f + tint[i] * 2.1f) + phase[i])) * haze;
        if (a < 0.03f)
            continue;
        c[0] = 0.78f + 0.22f * tint[i], c[1] = 0.85f + 0.10f * tint[i], c[2] = 1.0f - 0.12f * tint[i];
        {
            float sd = skyDistance(dir[i]), want = sd > 0.0f ? sd * 0.96f : cam->zf * 0.95f;
            dFar = want < mdist ? want : mdist;     /* (a dome nearer than the moon: on the dome) */
            s_spriteDepth = want > dFar ? want - dFar : 0.0f;
        }
        for (k = 0; k < 3; k++)
            p[k] = eye[k] + dir[i][k] * dFar;
        hp = (1.5f + 2.8f * mag[i]) * px;   /* (half size, pixels; the glow's soft edge eats more than half) */
        hs = hp * dFar / (cam->nearZ * cam->scaleX);    /* (sprite: hx = hs x nearZ x scaleX / depth pixels) */
        sprite(cam, s_texGlow, p, hs, argb(a, c), 1);
    }
    s_spriteDepth = 0.0f;
}

void nightViewGlow(R3D_CAMERA *cam)
{
    float eye[3], p[3], size;
    int i;
    if ((!s_on && !nightRoadDay()) || !cam)
        return;
    build();
    mtxGetPos(cam->world, eye);
    if (s_texMoon && s_texMoon->pic && !(s_texMoon->state & TEXS_UPLOADED))
        texLoad(s_texMoon, NULL);
    if (s_texGlow && s_texGlow->pic && !(s_texGlow->state & TEXS_UPLOADED))
        texLoad(s_texGlow, NULL);
    if (s_texPanel && s_texPanel->pic && !(s_texPanel->state & TEXS_UPLOADED))
        texLoad(s_texPanel, NULL);
    /* the moon (moonPos), the sun's size, its halo 5 times wider (not in the storm) */
    if (s_on)
        moonPos(eye, p, &size);
    if (s_on && !s_storm) {
        float dx = p[0] - eye[0], dy = p[1] - eye[1], dz = p[2] - eye[2], dist = sqrtf(dx * dx + dy * dy + dz * dz);
        float hs = dist * size * 0.5f / (cam->nearZ * cam->scaleX / cam->vpW);  /* (vpW x size / 2 pixels) */
        static const float white[3] = {0.95f, 0.97f, 1.0f}, halo[3] = {0.55f, 0.62f, 0.8f};
        stars(cam, eye, p, size * 0.5f * (float)cam->vpW / (cam->nearZ * cam->scaleX));    /* (the disc's tan) */
        sprite(cam, s_texGlow, p, hs * 5.0f, argb(0.35f, halo), 1);
        sprite(cam, s_texMoon, p, hs, argb(1.0f, white), 0);
    }
    for (i = 0; i < s_nGlow; i++) {     /* the lamps: brighter and wider looking into them */
        const NGLOW *g = &s_glow[i];
        float to[3] = {eye[0] - g->pos[0], eye[1] - g->pos[1], eye[2] - g->pos[2]}, f = 1.0f;
        if (g->road == 1) {         /* a road car's: gone at 60 m, never under two pixels, softer right before the eye */
            float d = sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]), a = g->alpha * roadFade(d), c, hs = g->size, pull;
            float q[3];
            int k;
            norm(to);
            c = to[0] * g->fwd[0] + to[1] * g->fwd[1] + to[2] * g->fwd[2];
            if (a <= 0.02f || c <= 0.0f)
                continue;
            /* (nearer to the eye by its own half: the slanting square is not cut by the bodywork it lies on) */
            pull = g->right[0] || g->right[1] || g->right[2] ? 0.04f : hs * 0.7f;
            pull = pull < d * 0.5f ? pull : d * 0.5f;
            for (k = 0; k < 3; k++)
                q[k] = g->pos[k] + to[k] * pull;
            if (g->right[0] || g->right[1] || g->right[2]) {
                NGLOW pane = *g;
                memcpy(pane.pos, q, sizeof(q));
                panel(cam, &pane, argb(a * (c < 0.25f ? c * 4.0f : 1.0f), g->col));
                continue;
            }
            a *= (0.35f + 0.65f * c) * (c < 0.2f ? c * 5.0f : 1.0f) * (d < 4.0f ? 0.4f + 0.15f * d : 1.0f);
            if (hs < d * 0.004f)
                hs = d * 0.004f;
            sprite(cam, s_texGlow, q, hs * (d - pull) / (d > 0.01f ? d : 0.01f), argb(a, g->col), 1);
            continue;
        }
        norm(to);
        if (g->fwd[0] || g->fwd[1] || g->fwd[2]) {
            float c = to[0] * g->fwd[0] + to[1] * g->fwd[1] + to[2] * g->fwd[2];
            f = c > 0.0f ? 0.35f + 0.65f * c : 0.35f * (1.0f + c);
        }
        if (f <= 0.02f)
            continue;
        if (g->road) {              /* (a road car's simple glow: before the bodywork, as above) */
            float q[3], hs = g->size * (0.7f + 0.6f * f);
            int k;
            for (k = 0; k < 3; k++)
                q[k] = g->pos[k] + to[k] * hs * 0.7f;
            sprite(cam, s_texGlow, q, hs, argb(g->alpha * f, g->col), 1);
            continue;
        }
        sprite(cam, s_texGlow, g->pos, g->size * (0.7f + 0.6f * f), argb(g->alpha * f, g->col), 1);
    }
}
