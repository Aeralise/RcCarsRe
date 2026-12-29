/* The water ('WTRL', 0x51b7b0; the wlod* functions 0x51b7b0 - 0x526000): the sea and the other water surfaces of a
 * level are not drawn by the static environment's pass but moved and drawn here.
 *
 * GMP_INIT_MAP (0x51b7b0 case 0x6b, 0x51ef60): the textures sea / "sea_ foam_2" / sea_alpha; every top-level
 * environment object whose lower-case name has "more" (0x51f160) becomes a record with its settings (0x521470 /
 * 0x5216b0: the slider file WLOD_<level>_<object>, else WLOD_<level>, else WaterLOD) and its meshes (0x51f2d0 /
 * 0x51f560): out of the static pass (flags |= 0x200004: the 4 hides them from 0x457650), dynamic (0x800), blended
 * with z writes (draw |= 0x800043), their level of detail from "LOD<n>" in the name; their faces get three layers
 * (0x51f6d0: sea, sea_ foam_2, sea_alpha; uv sets per vertex). Then per record (0x51fa40): the levels' neighbours
 * (0x51fba0: LOD1 is the coarsest level, LOD2 .. finer), the level 0 list (0x51fd10), one vertex grid for all meshes
 * (0x520430 / 0x520590: vertices closer than 0.1 in x / z are one), the coast: the outline of the listed meshes
 * (0x520e50 / 0x520ec0) and every
 * grid vertex's distance to it (0x5212c0), random texture circles (0x51fd80), the foam layers near the coast
 * (0x51fe40, RenderQual > 0), the boxes grown by the waves (0x51ef60).
 * Every frame (0x8a, 0x523c70): the time, the foam's scroll, two sine waves per grid vertex (0x524230): y = rest y +
 * base (offset, pulled by magnetOffset near the coast) + (sin((t speed + phase1) period) 0.75 + 0.25) amp scale +
 * sin(t period2 + phase2) amp2 scale (phase1 along the angle, phase2 the distance from posX / posZ over length2,
 * scale 0 at the coast .. 1 at magnetRadius), the texture coordinates on a circle (texRad, texSpeed), the colour a
 * grey by the height (colorMin .. colorMax over the heights seen, 0x524920) with the alpha of the coast distance
 * (alphaRadius) faded to opaque away from the cameras (distAlphaClampMin / Max); then the meshes take them (0x5250f0).
 * The waves are computed for key frames 1/6 s apart, the next one spread over the frames before it, and the frames
 * in between interpolate y, texture coordinates and colour (0x523c70 / 0x525550). The levels: at each key frame (1/6 s,
 * RenderQual > 0) a listed mesh nearer to a camera than WLOD_common lod<level + 1> is replaced by its finer level,
 * one farther than lod<level> goes back to the coarser one (0x524590 / 0x524720 / 0x5247b0); the finest level shows
 * the coast alpha, faded in / out at 3 per second (0x5249d0, 0x5250f0). The views' culling (rebuilt 2026-11-17): every
 * frame the listed meshes start unseen (GMP_TIMER, 0x51c040), each view's 0x67 tests them (0x51c080 / 0x51c0d0), only
 * the seen ones take vertices and are drawn (0x525090, 0x51c2f0), and with none seen the waves stand (0x523c70's
 * + 0x98). A changing mesh's vertices that lie on its coarser level's edges move between that edge and their own
 * place with the change's progress (the geomorph 0x524a80, makeMorph / geomorph), and the seam vertices of
 * neighbouring meshes are kept on each other's edges (0x520710 / 0x5208d0, makeSeams / fixSeams); the faces are drawn by the driver's pass procedures (drv3d.c: the sea or the foam alone by 0x464e50,
 * sea x mask + foam x (1 - mask) by 0x463e70); the sea's environment map (the database marks `more*` with the
 * MESH flag 0x20000: object flag 0x40000000) is the driver's: its strength is the meshes' +0x304 =
 * alphaEnvMap << 24 | 0xffffff (0x5250f0), its normals the faces' own from the level's conversion (no vertex
 * normals, and nothing makes them again when the waves move the vertices; 0x5249d0 is the coast alpha's fade, not
 * the normals); the splashes and the water collision come later. The waterfalls' mist (0x51d500 ..) is in src\game\waterfall.c.
 * The streams (running water: the objects named "stream..", "wtr_fall..", "pool..", 0x5233e0 .. 0x523c6e) are
 * after the coast strips; their frame 0x5235f0 and the mesh outline 0x525ea0 are in lvlmath.c (bit-exact harness).
 * The coast strips (the foam along the shore: the objects named "coast..", 0x51c6b0 .. 0x51d1c6) are at the end of
 * the file; their frame 0x51c800 is in lvlmath.c (bit-exact harness).
 * The water's sound (0x523040 / 0x523160 at GMP_INIT_MAP, 0x5230d0 / 0x5232b0 every frame, 0x5230a0 / 0x523250 at
 * GMP_TERM_MAP): one channel of the database's SNCH `water` (a loop, full up to 3, heard within 10) for the last
 * water record. Every frame it is put at view 0's camera when that is above or under water (0x5352a0; its
 * height then is the lower of the camera's and the surface's), else at the nearest point of the record's coast
 * outline (in x / z, at the settings' level + 0x74), and sound 0 is asked for (it does not restart). So the sea is
 * heard within 10 of the coast line and everywhere over the water. The waterfalls' `water_fall` channels (0x523980 /
 * 0x5235f0) are with the streams. The ambient splashes `water_splash` of class WSPL (0x527720 ..: at the level's
 * `water_splash_<n>` marks on a random timer, with a sound; not the cars') are src\game\wspl.c.
 * The water level under a point (0x535240 / 0x5352a0: the race camera, the cars' water records) is the original's
 * ray against its water collision list (0x51c3c0: every record's current meshes, + 0x50 / + 0x54, and the stream /
 * pool meshes) with the faces' normals made again from the moving vertices (0x535520), front faces only (waterRay);
 * the rebuild walks those meshes' faces itself instead of the level grid's candidates (0x453660 / 0x51c590). */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "snow.h"
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "rend.h"
#include "drv.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "settings.h"
#include "gmview.h"
#include "mod.h"
#include "snd.h"
#include "geom.h"
#include "gmload.h"
#include "water.h"
#include "luafx.h"
#include "players.h"
#include "collide.h"
#include "collmath.h"

/* the settings (300 bytes at record +0x40; 0x5216b0) */
enum {
    WS_POSX = 0x00, WS_POSY = 0x01, WS_POSZ = 0x02, WS_FOAMCOS = 0x06, WS_FOAMSIN = 0x07, WS_AMP = 0x08,
    WS_AMP2 = 0x09, WS_AMP2INV = 0x0a, WS_ANGLE = 0x0b, WS_ANGLE2 = 0x0c, WS_SPEED = 0x0d, WS_SPEED2 = 0x0e,
    WS_PERIOD = 0x0f, WS_PERIOD2 = 0x10, WS_LENGTH2 = 0x11, WS_LENGTH2INV = 0x12, WS_K1 = 0x13, WS_K2 = 0x14,
    WS_SIN1 = 0x15, WS_SIN2 = 0x16, WS_COS1 = 0x17, WS_COS2 = 0x18, WS_SIN1K = 0x19, WS_COS1K = 0x1a,
    WS_SIN2K = 0x1b, WS_COS2K = 0x1c, WS_OFFSET = 0x1d, WS_MAGNETOFFSET = 0x1e, WS_MAGNETRADIUS = 0x1f,
    WS_NORMALCOEFF = 0x20, WS_ALPHARADIUS = 0x21, WS_ALPHAPOW = 0x22, WS_ALPHAENVMAP = 0x23, WS_DISTALPHAMIN = 0x24,
    WS_DISTALPHAMAX = 0x25, WS_ALPHAMIN = 0x26, WS_ALPHAMAX = 0x27, WS_COLORMIN = 0x28, WS_COLORMAX = 0x29,
    WS_BLACKMIN = 0x2a, WS_WHITEMAX = 0x2b, WS_SCALEMIN = 0x2c, WS_SCALEMAX = 0x2d, WS_DISTMIN = 0x2e,
    WS_DISTMAX = 0x2f, WS_TEXRADMIN = 0x30, WS_TEXRADMAX = 0x31, WS_TEXSPEEDMIN = 0x32, WS_TEXSPEEDMAX = 0x33,
    WS_TEXSCALEX = 0x34, WS_TEXSCALEZ = 0x35, WS_NEGDISTMIN = 0x37, WS_NEGDISTMAX = 0x38, WS_NEGCOEF = 0x39,
    WS_CLAMPYIMM = 0x3a, WS_CLAMPYSCALE = 0x3b, WS_CLAMPYCOEF = 0x3c, WS_LOD0 = 0x3d, WS_YMIN = 0x47, WS_YMAX = 0x48,
    WS_FOAMBLENDMIN = 0x49, WS_FOAMBLENDMAX = 0x4a, WS_COUNT = 0x4b
};

typedef struct WATERLOD {           /* 0x78 bytes */
    R3DOBJ *obj;                    /* +0x00 */
    R3DOBJ *base;                   /* +0x04 the object, or its parent when it is the parent's " (body)" */
    float bbox[6];                  /* +0x0c the object's box when it was found */
    int index;                      /* +0x24 */
    int coarser, finer;             /* +0x28 / +0x2c the neighbouring levels of the group (-1) */
    int lod;                        /* +0x30 the level: 0 (LOD1) the coarsest, the next ones finer */
    int nMap;                       /* +0x34 the mesh's vertices */
    int *map;                       /* +0x38 their grid vertices */
    short *morphA, *morphB;         /* +0x50 / +0x54 per vertex: the coarser level's edge (grid vertices) it lies
                                     * on, -1 none (0x520b80); the geomorph's (0x524a80) */
    int from;                       /* +0x60 the level drawn before the change (0x524720 / 0x5247b0) */
    int self;                       /* +0x64 */
    int target;                     /* +0x68 the level the list takes when the change ends (0x524590) */
    float alphaF;                   /* +0x6c the change's progress: the coast alpha faded in 0 .. 1 (0x5249d0) */
    float lodF;                     /* +0x70 1 to the finer level, -1 to the coarser one, 0 none */
    int state;                      /* +0x74 0 seen by a view this frame (0x51c0d0), 2 not (0x51c040 every frame) */
} WATERLOD;

typedef struct WVINFO {             /* 0x34 bytes: a grid vertex's wave data */
    unsigned flags;                 /* +0x00 1 on the coast, 6 foam, 0x200 / 0x400 the key frames' */
    unsigned frame;                 /* +0x04 the frame it was last seen in */
    float coast;                    /* +0x08 the distance to the coast */
    float uvRad, uvPhase, uvSpeed;  /* +0x0c the texture circle */
    float phase1, phase1b;          /* +0x18 along the two angles */
    float scale;                    /* +0x20 0 at the coast .. 1 at magnetRadius */
    float alpha;                    /* +0x24 35 .. 255 by the coast distance */
    float phase2;                   /* +0x28 the distance from posX / posZ over length2 */
    float base, base2;              /* +0x2c the level, pulled by magnetOffset near the coast (base2: coast vertices) */
} WVINFO;

typedef struct WVERT {              /* 0x18 bytes */
    float x, y, z;
    float u, v;
    unsigned color;
} WVERT;

typedef struct WSEAM {              /* a mesh's vertex v on the neighbour's outline edge a .. b (grid vertices) */
    int v, a, b;
} WSEAM;

typedef struct WATER {              /* 0xac bytes */
    char name[0x20];                /* +0x00 the top-level object's name */
    char section[0x20];             /* +0x20 the settings' slider file */
    float *set;                     /* +0x40 WS_COUNT floats */
    int nLods;                      /* +0x44 */
    WATERLOD *lods;                 /* +0x48 */
    int ready;                      /* +0x4c the first frame done */
    int nVisible;                   /* +0x50 */
    int *visible;                   /* +0x54 the record's current meshes (each region at its level now) */
    unsigned frame;                 /* +0x58 */
    unsigned prevFrame;             /* +0x5c */
    int nGrid;                      /* +0x60 */
    WVINFO *info;                   /* +0x64 */
    WVERT *rest;                    /* +0x68 the modelled vertices and their texture coordinates */
    WVERT *cur;                     /* +0x6c the vertices drawn */
    WVERT *key0;                    /* +0x70 the last key frame's (y, u, v, colour) */
    WVERT *delta;                   /* +0x74 the next key frame's minus key0 (y, u, v; colour: the next one's) */
    WVERT *next;                    /* +0x78 the next key frame's, computed over the frames before it */
    int done;                       /* +0xa8 the grid vertices of `next` done so far */
    int nCoast;                     /* +0x7c */
    int *coast;                     /* +0x80 the outline's grid vertices */
    float time;                     /* +0x90 */
    float dt;                       /* +0x94 */
    struct WSEAM **seam;            /* (+0x84 the pairs' table; the lists: the meshes' +0x44 .. +0x4c) */
    int *nSeam;
    float keyPrev, keyNext;         /* +0x88 / +0x8c the key frames' times (1/6 s apart) */
    int unseen;                     /* +0x98 2: no view saw a listed mesh this frame (0x51c040 / 0x51c080): the
                                     * waves stand (0x523c70); 0 some view did */
    float foamU, foamV;             /* +0x9c / +0xa0 the foam's scroll */
    struct WSOUND *snd;             /* +0xa4 the water's sound (0x523160), the last record's only */
    float foamRate;                 /* modern: the slider foamSpeed / 100 (1 without the key): 0 = the foam stands */
} WATER;

typedef struct WSOUND {             /* 0xc bytes */
    SNDCHAN *chan;                  /* +0x00 of the SNCH `water` (NULL: none) */
    int n;                          /* +0x04 the coast outline's points */
    float (*pt)[2];                 /* +0x08 their x, z */
} WSOUND;

#define WATER_KEY 0.16676667f       /* 0x3e2ac4e2: the key frames' spacing */

static WATER *s_water;              /* the records (the INIT_MAP buffer of the address) */
static int s_nWater;
static WATER *s_cur;                /* 0x165b1e0 */
static TEXTURE *s_texFoam;          /* 0x14efa2c "sea_ foam_2" */
static TEXTURE *s_texSea;           /* 0x14efa30 sea */
static TEXTURE *s_texAlpha;         /* 0x14efa34 sea_alpha */
static float s_time, s_dt;          /* 0x14efa40, 0x14efa1c */

static int renderQual(void)
{
    int v = 0;
    cfgGetInt("Video", "RenderQual", &v);
    return v;
}

/* @ 0x51f6d0  the faces' three layers (sea, sea_ foam_2, sea_alpha with the slots 0, 1, 0x1000) and their texture
 * coordinates per vertex: layer 0 the vertex's, layer 1 vertex + 2 n, layer 2 vertex + n (3 n of them) */
static int relayer(R3DOBJ *o)
{
    int i, c, corners = 0, n = o->nVerts;
    unsigned short *uv;
    TEXTURE **tex;
    int *slot;
    float (*uvs)[2];
    if (!n)
        return 0;
    for (i = 0; i < o->nFaces; i++)
        corners += o->faces[i].n;
    uv = (unsigned short *)memCalloc((size_t)corners * 3, sizeof(unsigned short));
    tex = (TEXTURE **)memCalloc((size_t)o->nFaces * 3, sizeof(TEXTURE *));
    slot = (int *)memCalloc((size_t)o->nFaces * 3, sizeof(int));
    uvs = (float (*)[2])memCalloc((size_t)n * 3, sizeof(float[2]));
    if (!uv || !tex || !slot || !uvs) {
        memFree(uv);
        memFree(tex);
        memFree(slot);
        memFree(uvs);
        return 0;
    }
    if (o->uvs)
        memcpy(uvs, o->uvs, (size_t)(o->nUVs < n ? o->nUVs : n) * sizeof(float[2]));
    if (!(o->share & R3DS_POOLS))
        memFree(o->uvPool);
    memFree(o->texPool);
    memFree(o->slotPool);
    if (!(o->share & R3DS_VERTDATA))
        memFree(o->uvs);
    o->uvPool = uv;
    o->texPool = tex;
    o->slotPool = slot;
    o->uvs = uvs;
    o->nUVs = n * 3;
    o->share &= ~(unsigned)(R3DS_POOLS | R3DS_VERTDATA);
    for (i = 0; i < o->nFaces; i++) {
        R3DFACE *f = &o->faces[i];
        f->nAll = 3;
        f->nLayers = 1;
        f->tex = tex + i * 3;
        f->slot = slot + i * 3;
        f->uv = uv;
        f->tex[0] = s_texSea;
        f->tex[1] = s_texFoam;
        f->tex[2] = s_texAlpha;
        f->slot[0] = 0;
        f->slot[1] = 1;
        f->slot[2] = 0x1000;
        for (c = 0; c < f->n; c++) {
            uv[3 * c] = f->idx[c];
            uv[3 * c + 1] = (unsigned short)(f->idx[c] + 2 * n);
            uv[3 * c + 2] = (unsigned short)(f->idx[c] + n);
        }
        uv += 3 * f->n;
    }
    rendObjMark(o, 0xffffffffu);
    return 1;
}

/* @ 0x51f560  a water mesh: out of the static pass, dynamic, blended; its level; its layers */
static int addLod(WATERLOD *l, R3DOBJ *o, int depth)
{
    char body[0x60];
    const char *s;
    if (!o->nVerts || !o->nFaces)
        return 0;
    l->lod = depth;
    l->obj = o;
    l->index = l->coarser = l->finer = -1;
    memcpy(l->bbox, o->bbox, sizeof(l->bbox));
    o->draw |= 0x800043;
    o->flags |= 0x800;
    rendObjMark(o, 0xffffffffu);
    o->flags |= 0x200004;
    l->base = o;
    if (o->parent) {
        strncpy(body, o->parent->name, 0x40);
        body[0x40] = 0;
        strcat(body, " (body)");
        if (!strcmp(body, o->name)) {
            l->base = o->parent;
            l->lod--;
        }
    }
    s = strstr(o->name, "LOD");
    if (s && isdigit((unsigned char)s[3]))
        l->lod = s[3] - '1';
    if (l->lod < 0)
        l->lod = 0;
    return relayer(o);
}

/* @ 0x51f2d0  the meshes of a water object's tree (depth: the level of the ones without "LOD" in the name) */
static int scanLods(R3DOBJ *o, void *param)
{
    int depth = *(int *)param, next = depth + 1;
    if (!s_cur)
        return 0;
    if (o->nVerts && o->nFaces) {
        WATERLOD *p = (WATERLOD *)memRealloc(s_cur->lods, (size_t)(s_cur->nLods + 1) * sizeof(WATERLOD));
        if (!p)
            return 0;
        s_cur->lods = p;
        memset(&p[s_cur->nLods], 0, sizeof(WATERLOD));
        if (addLod(&p[s_cur->nLods], o, depth))
            s_cur->nLods++;
    }
    return objForAllChild(o, scanLods, &next);
}

/* ---- the settings ---- */

static float mapLin(float o0, float o1, float i0, float i1, float v)     /* 0x40ba70 */
{
    return o0 + (v - i0) * (o1 - o0) / (i1 - i0);
}

/* a slider value v (kept from the last key when a key is missing, like the original's one variable) */
static float rd(const char *sec, const char *key, int *v)
{
    setGetInt(sec, key, v);
    return (float)*v;
}

#define CLAMPED(x, lo, hi, expr, below, above) ((x) < (lo) ? (below) : (x) > (hi) ? (above) : (expr))

/* @ 0x5216b0  the settings of a section into s */
static int loadSettings(const char *sec, float *s)
{
    int v = 0;
    float x;
    x = rd(sec, "amp", &v);
    s[WS_AMP] = CLAMPED(x, 0.0f, 100.0f, x * 0.01f, 0.0f, 1.0f);
    x = rd(sec, "angle", &v);
    s[WS_ANGLE] = CLAMPED(x, 0.0f, 36.0f, x * 10.0f, 0.0f, 360.0f);
    x = rd(sec, "speed", &v);
    s[WS_SPEED] = CLAMPED(x, 0.0f, 1000.0f, x * 0.01f, 0.0f, 10.0f);
    x = rd(sec, "period", &v);
    s[WS_PERIOD] = CLAMPED(x, 0.0f, 100.0f, x * 0.1f, 0.0f, 10.0f);
    x = rd(sec, "amp2", &v);
    s[WS_AMP2] = CLAMPED(x, 0.0f, 100.0f, x * 0.01f, 0.0f, 1.0f);
    s[WS_AMP2INV] = 1.0f / s[WS_AMP2];
    x = rd(sec, "angle2", &v);
    s[WS_ANGLE2] = CLAMPED(x, 0.0f, 36.0f, x * 10.0f, 0.0f, 360.0f);
    x = rd(sec, "speed2", &v);
    s[WS_SPEED2] = CLAMPED(x, 0.0f, 1000.0f, x * 0.01f, 0.0f, 10.0f);
    x = rd(sec, "period2", &v);
    s[WS_PERIOD2] = CLAMPED(x, 0.0f, 1000.0f, x * 0.1f, 0.0f, 100.0f);
    x = rd(sec, "length2", &v);
    s[WS_LENGTH2] = CLAMPED(x, 0.0f, 1000.0f, x * 0.01f, 0.0f, 10.0f);
    s[WS_LENGTH2INV] = 1.0f / s[WS_LENGTH2];
    x = rd(sec, "posX", &v);
    s[WS_POSX] = CLAMPED(x, 0.0f, 1000.0f, x - 500.0f, -500.0f, 500.0f);
    x = rd(sec, "posZ", &v);
    s[WS_POSZ] = CLAMPED(x, 0.0f, 1000.0f, x - 500.0f, -500.0f, 500.0f);
    s[WS_POSY] = 0.0f;
    x = rd(sec, "angleFoam", &v);
    x = CLAMPED(x, 0.0f, 360.0f, x, 0.0f, 360.0f);
    s[WS_FOAMCOS] = (float)cos((double)x);          /* (in radians, as the original: fcos of the slider value) */
    s[WS_FOAMSIN] = (float)sin((double)x);
    x = rd(sec, "offset", &v);
    s[WS_OFFSET] = CLAMPED(x, 0.0f, 100.0f, x * 0.01f - 0.5f, -0.5f, 0.5f);
    x = rd(sec, "magnetOffset", &v);
    s[WS_MAGNETOFFSET] = CLAMPED(x, 0.0f, 100.0f, x * 0.01f - 0.5f, -0.5f, 0.5f);
    x = rd(sec, "magnetRadius", &v);
    s[WS_MAGNETRADIUS] = CLAMPED(x, 0.0f, 100.0f, x * 0.05f, 0.0f, 5.0f);
    x = rd(sec, "alphaRadius", &v);
    s[WS_ALPHARADIUS] = CLAMPED(x, 0.0f, 100.0f, x * 0.1f, 0.0f, 10.0f);
    x = rd(sec, "alphaPow", &v);
    s[WS_ALPHAPOW] = CLAMPED(x, 0.0f, 100.0f, x * 0.2f - 10.0f, -10.0f, 10.0f);
    if (s[WS_ALPHAPOW] < 0.0f)
        s[WS_ALPHAPOW] = -1.0f / s[WS_ALPHAPOW];
    x = rd(sec, "normalCoeff", &v);
    s[WS_NORMALCOEFF] = CLAMPED(x, 0.0f, 100.0f, x * 0.01f, 0.0f, 1.0f);
    x = rd(sec, "alphaEnvMap", &v);
    s[WS_ALPHAENVMAP] = CLAMPED(x, 0.0f, 100.0f, x * 2.55f, 0.0f, 255.0f);
    x = rd(sec, "distMin", &v);
    s[WS_DISTMIN] = CLAMPED(x, 0.0f, 100.0f, x, 0.0f, 100.0f);
    x = rd(sec, "distMax", &v);
    s[WS_DISTMAX] = CLAMPED(x, 0.0f, 100.0f, x, 0.0f, 100.0f);
    x = rd(sec, "scaleMin", &v);
    s[WS_SCALEMIN] = CLAMPED(x, 0.0f, 100.0f, mapLin(-100.0f, 100.0f, 0.0f, 100.0f, x), -100.0f, 100.0f);
    x = rd(sec, "scaleMax", &v);
    s[WS_SCALEMAX] = CLAMPED(x, 0.0f, 100.0f, mapLin(-100.0f, 100.0f, 0.0f, 100.0f, x), -100.0f, 100.0f);
    x = rd(sec, "texScaleX", &v);
    s[WS_TEXSCALEX] = CLAMPED(x, 0.0f, 100.0f, mapLin(0.0f, 10.0f, 0.0f, 100.0f, x), 0.0f, 10.0f);
    x = rd(sec, "texScaleZ", &v);
    s[WS_TEXSCALEZ] = CLAMPED(x, 0.0f, 100.0f, mapLin(0.0f, 10.0f, 0.0f, 100.0f, x), 0.0f, 10.0f);
    x = rd(sec, "texRadMin", &v);
    s[WS_TEXRADMIN] = CLAMPED(x, 0.0f, 100.0f, mapLin(0.0f, 1.0f, 0.0f, 100.0f, x), 0.0f, 1.0f);
    x = rd(sec, "texRadMax", &v);
    s[WS_TEXRADMAX] = CLAMPED(x, 0.0f, 100.0f, mapLin(0.0f, 1.0f, 0.0f, 100.0f, x), 0.0f, 1.0f);
    x = rd(sec, "texSpeedMin", &v);
    s[WS_TEXSPEEDMIN] = CLAMPED(x, 0.0f, 100.0f, mapLin(0.0f, 360.0f, 0.0f, 100.0f, x), 0.0f, 360.0f);
    x = rd(sec, "texSpeedMax", &v);
    s[WS_TEXSPEEDMAX] = CLAMPED(x, 0.0f, 100.0f, mapLin(0.0f, 360.0f, 0.0f, 100.0f, x), 0.0f, 360.0f);
    {
        static const char *const lods[5] = {"lod0", "lod1", "lod2", "lod3", "lod4"};
        int k;
        for (k = 0; k < 5; k++) {
            x = rd("WLOD_common", lods[k], &v);
            s[WS_LOD0 + k] = CLAMPED(x, 0.0f, 2000.0f, mapLin(0.0f, 200.0f, 0.0f, 2000.0f, x), 0.0f, 200.0f);
        }
    }
    x = rd(sec, "distAlphaClampMin", &v);
    s[WS_DISTALPHAMIN] = CLAMPED(x, 0.0f, 100.0f, x, 0.0f, 100.0f);
    x = rd(sec, "distAlphaClampMax", &v);
    s[WS_DISTALPHAMAX] = CLAMPED(x, 0.0f, 100.0f, x, 0.0f, 100.0f);
    x = rd(sec, "alphaMin", &v);
    s[WS_ALPHAMIN] = CLAMPED(x, 0.0f, 255.0f, x, 0.0f, 255.0f);
    x = rd(sec, "alphaMax", &v);
    s[WS_ALPHAMAX] = CLAMPED(x, 0.0f, 255.0f, x, 0.0f, 255.0f);
    x = rd(sec, "colorMin", &v);
    s[WS_COLORMIN] = CLAMPED(x, 0.0f, 255.0f, x, 0.0f, 255.0f);
    x = rd(sec, "colorMax", &v);
    s[WS_COLORMAX] = CLAMPED(x, 0.0f, 255.0f, x, 0.0f, 255.0f);
    x = rd(sec, "colorBlackMin", &v);
    s[WS_BLACKMIN] = CLAMPED(x, 0.0f, 100.0f, x * 0.01f, 0.0f, 1.0f);
    x = rd(sec, "colorWhiteMax", &v);
    s[WS_WHITEMAX] = CLAMPED(x, 0.0f, 100.0f, x * 0.01f, 0.0f, 1.0f);
    x = rd(sec, "negativeDistMin", &v);
    s[WS_NEGDISTMIN] = CLAMPED(x, 0.0f, 100.0f, x, 0.0f, 100.0f);
    x = rd(sec, "negativeDistMax", &v);
    s[WS_NEGDISTMAX] = CLAMPED(x, 0.0f, 100.0f, x, 0.0f, 100.0f);
    x = rd(sec, "negativeCoef", &v);
    s[WS_NEGCOEF] = CLAMPED(x, 0.0f, 100.0f, x, 0.0f, 100.0f);
    x = rd(sec, "clampYImmediate", &v);
    s[WS_CLAMPYIMM] = CLAMPED(x, 0.0f, 100.0f, mapLin(-1.0f, 1.0f, 0.0f, 100.0f, x), -1.0f, 1.0f);
    x = rd(sec, "clampYScale", &v);
    s[WS_CLAMPYSCALE] = CLAMPED(x, 0.0f, 100.0f, mapLin(-1.0f, 1.0f, 0.0f, 100.0f, x), -1.0f, 1.0f);
    x = rd(sec, "clampYScaleCoef", &v);
    s[WS_CLAMPYCOEF] = CLAMPED(x, 0.0f, 100.0f, mapLin(-5.0f, 5.0f, 0.0f, 100.0f, x), -5.0f, 5.0f);
    x = rd(sec, "distFoamBlendMin", &v);
    s[WS_FOAMBLENDMIN] = CLAMPED(x, 0.0f, 100.0f, mapLin(0.0f, 50.0f, 0.0f, 100.0f, x), 0.0f, 50.0f);  /* 0x4f9180 */
    x = rd(sec, "distFoamBlendMax", &v);
    s[WS_FOAMBLENDMAX] = CLAMPED(x, 0.0f, 100.0f, mapLin(0.0f, 50.0f, 0.0f, 100.0f, x), 0.0f, 50.0f);
    s[WS_K1] = s[WS_AMP] * s[WS_PERIOD];
    s[WS_K2] = s[WS_PERIOD2] * s[WS_AMP2];
    s[WS_SIN1] = (float)sin((double)s[WS_ANGLE] * 0.017453292);
    s[WS_COS1] = (float)cos((double)s[WS_ANGLE] * 0.017453292);
    s[WS_SIN2] = (float)sin((double)s[WS_ANGLE2] * 0.017453292);
    s[WS_COS2] = (float)cos((double)s[WS_ANGLE2] * 0.017453292);
    s[WS_COS1K] = s[WS_COS1] * s[WS_K1];
    s[WS_SIN1K] = s[WS_SIN1] * s[WS_K1];
    s[WS_COS2K] = s[WS_COS2] * s[WS_K2];
    s[WS_SIN2K] = s[WS_SIN2] * s[WS_K2];
    return 1;
}

/* @ 0x521470  the section: WLOD_<level>_<object>, else WLOD_<level>, else WaterLOD */
static void findSection(const char *level, const char *object, char *out)
{
    int v;
    _snprintf(out, 0x20, "WLOD_%s_%s", level, object);
    out[0x1f] = 0;
    if (setGetInt(out, "amp", &v))
        return;
    logLevel(5, "WaterLOD: Can't load %s\n", out);
    _snprintf(out, 0x20, "WLOD_%s", level);
    out[0x1f] = 0;
    if (setGetInt(out, "amp", &v))
        return;
    logLevel(5, "WaterLOD: Can't load %s\n", out);
    strcpy(out, "WaterLOD");
}

/* @ 0x51f160  a top-level object whose name (lower case) has "more" is water */
static int scanWater(R3DOBJ *o, void *param)
{
    char low[0x40];
    int i, depth = -1;
    WATER *w;
    (void)param;
    for (i = 0; i < 0x3f && o->name[i]; i++)
        low[i] = (char)tolower((unsigned char)o->name[i]);
    low[i] = 0;
    if (!strstr(low, "more"))
        return objForAllChild(o, scanWater, param);
    w = (WATER *)memRealloc(s_water, (size_t)(s_nWater + 1) * sizeof(WATER));
    if (!w)
        return 0;
    s_water = w;
    w = &s_water[s_nWater++];
    memset(w, 0, sizeof(*w));
    strncpy(w->name, o->name, sizeof(w->name) - 1);
    w->set = (float *)memCalloc(WS_COUNT, sizeof(float));
    if (!w->set)
        return 0;
    findSection(g_scene->name, w->name, w->section);
    loadSettings(w->section, w->set);
    {   /* modern (not an original key): foamSpeed 0 .. 100, the foam's scroll in per cent; a mod's standing
         * water (a converted level's puddles) gives 0 */
        int fs = 100;
        setGetInt(w->section, "foamSpeed", &fs);
        w->foamRate = fs < 0 ? 0.0f : fs > 100 ? 1.0f : (float)fs * 0.01f;
        logLevel(5, "water %s (%s): foamSpeed %i\n", w->name, w->section, fs);
    }
    s_cur = w;
    scanLods(o, &depth);
    s_cur = NULL;
    return 1;
}

/* ---- the grid ---- */

/* @ 0x51fba0  the levels of a group (the same parent) linked: level k + 1 is the finer one (it must have more faces:
 * "_wlodGSetupHier_Maya: ERROR: two LODs ..." otherwise) */
static void linkLevels(WATER *w)
{
    int i, j;
    for (i = 0; i < w->nLods; i++) {
        WATERLOD *a = &w->lods[i];
        a->index = i;
        for (j = i + 1; j < w->nLods; j++) {
            WATERLOD *b = &w->lods[j];
            if (a->base->parent != b->base->parent)
                continue;
            if (a->lod == b->lod - 1) {         /* b is the finer one: a +0x2c, b +0x28 */
                a->finer = j;
                b->coarser = i;
            } else if (a->lod == b->lod + 1) {
                a->coarser = j;
                b->finer = i;
            }
        }
    }
}

/* @ 0x51fd10  the meshes of level 0 (the coarsest; 0x524590 refines them near the cameras) */
static int levelList(WATER *w)
{
    int i;
    w->nVisible = 0;
    w->visible = (int *)memCalloc((size_t)(w->nLods > 0 ? w->nLods : 1), sizeof(int));
    if (!w->visible)
        return 0;
    for (i = 0; i < w->nLods; i++)
        if (w->lods[i].lod == 0)
            w->visible[w->nVisible++] = i;
    return 1;
}

/* @ 0x520590  a mesh's vertices into the grid (one within 0.1 in x and z of a grid vertex is that vertex); the
 * texture coordinates by x / z (texScaleX / Z) */
static int addToGrid(WATER *w, WATERLOD *l)
{
    R3DOBJ *o = l->obj;
    int i, g, n0 = w->nGrid;
    WVERT *p = (WVERT *)memRealloc(w->rest, (size_t)(w->nGrid + o->nVerts) * sizeof(WVERT));
    if (!p)
        return 0;
    w->rest = p;
    l->nMap = o->nVerts;
    l->map = (int *)memCalloc((size_t)o->nVerts, sizeof(int));
    if (!l->map)
        return 0;
    for (i = 0; i < o->nVerts; i++) {
        const float *v = o->verts[i];
        for (g = 0; g < n0; g++)
            if (fabsf(v[0] - w->rest[g].x) < 0.1f && fabsf(v[2] - w->rest[g].z) < 0.1f)
                break;
        if (g == n0) {
            WVERT *r = &w->rest[w->nGrid];
            g = w->nGrid++;
            memset(r, 0, sizeof(*r));
            r->x = v[0];
            r->y = v[1];
            r->z = v[2];
            r->u = v[0] * w->set[WS_TEXSCALEX];
            r->v = v[2] * w->set[WS_TEXSCALEZ];
        }
        l->map[i] = g;
    }
    return 1;
}

/* @ 0x520430 */
static int makeGrid(WATER *w)
{
    int i;
    for (i = 0; i < w->nLods; i++)
        if (!addToGrid(w, &w->lods[i]))
            return 0;
    w->info = (WVINFO *)memCalloc((size_t)(w->nGrid > 0 ? w->nGrid : 1), sizeof(WVINFO));
    w->cur = (WVERT *)memCalloc((size_t)(w->nGrid > 0 ? w->nGrid : 1), sizeof(WVERT));
    w->key0 = (WVERT *)memCalloc((size_t)(w->nGrid > 0 ? w->nGrid : 1), sizeof(WVERT));
    w->delta = (WVERT *)memCalloc((size_t)(w->nGrid > 0 ? w->nGrid : 1), sizeof(WVERT));
    w->next = (WVERT *)memCalloc((size_t)(w->nGrid > 0 ? w->nGrid : 1), sizeof(WVERT));
    if (!w->info || !w->cur || !w->key0 || !w->delta || !w->next) {
        logErr("wlodGCreateVertexList: ERROR: can't allocate");
        return 0;
    }
    memcpy(w->cur, w->rest, (size_t)w->nGrid * sizeof(WVERT));
    memcpy(w->key0, w->rest, (size_t)w->nGrid * sizeof(WVERT));     /* all four start as the model (0x520430) */
    memcpy(w->delta, w->rest, (size_t)w->nGrid * sizeof(WVERT));
    memcpy(w->next, w->rest, (size_t)w->nGrid * sizeof(WVERT));
    return 1;
}

/* is edge (a, b) of the grid a side of a face of the listed level other than (skipLod, skipFace)? */
static int edgeShared(WATER *w, int a, int b, int skipLod, int skipFace)
{
    int k, f, c;
    for (k = 0; k < w->nVisible; k++) {
        WATERLOD *l = &w->lods[w->visible[k]];
        R3DOBJ *o = l->obj;
        for (f = 0; f < o->nFaces; f++) {
            const R3DFACE *fc = &o->faces[f];
            if (w->visible[k] == skipLod && f == skipFace)
                continue;
            for (c = 0; c < fc->n; c++) {
                int p = l->map[fc->idx[c]], q = l->map[fc->idx[(c + 1) % fc->n]];
                if ((p == a && q == b) || (p == b && q == a))
                    return 1;
            }
        }
    }
    return 0;
}

/* @ 0x520e50 / 0x520ec0  the coast: the listed level's edges that no other face shares, chained into an outline */
static int makeCoast(WATER *w)
{
    int *ea = NULL, *eb = NULL, n = 0, cap = 0, k, f, c, i, j;
    for (k = 0; k < w->nVisible; k++) {
        WATERLOD *l = &w->lods[w->visible[k]];
        R3DOBJ *o = l->obj;
        for (f = 0; f < o->nFaces; f++) {
            const R3DFACE *fc = &o->faces[f];
            for (c = 0; c < fc->n; c++) {
                int a = l->map[fc->idx[c]], b = l->map[fc->idx[(c + 1) % fc->n]];
                if (edgeShared(w, a, b, w->visible[k], f))
                    continue;
                if (n == cap) {
                    int *na, *nb;
                    cap = cap ? cap * 2 : 256;
                    na = (int *)memRealloc(ea, (size_t)cap * sizeof(int));
                    nb = (int *)memRealloc(eb, (size_t)cap * sizeof(int));
                    if (!na || !nb) {
                        memFree(na ? na : ea);
                        memFree(nb ? nb : eb);
                        return 0;
                    }
                    ea = na;
                    eb = nb;
                }
                ea[n] = a;
                eb[n] = b;
                n++;
            }
        }
    }
    for (i = 1; i < n; i++)             /* the next edge starts where the last one ended */
        for (j = i; j < n; j++)
            if (ea[j] == eb[i - 1]) {
                int ta = ea[i], tb = eb[i];
                ea[i] = ea[j];
                eb[i] = eb[j];
                ea[j] = ta;
                eb[j] = tb;
                break;
            }
    w->nCoast = n;
    w->coast = ea;
    memFree(eb);
    return 1;
}

/* a mesh's outline edges (edges of one face only), in grid vertices: n pairs in e[2 n] */
static int meshOutline(const WATERLOD *l, int **e)
{
    const R3DOBJ *o = l->obj;
    int f, c, g, h, c2, n = 0, cap = 0;
    *e = NULL;
    for (f = 0; f < o->nFaces; f++)
        for (c = 0; c < o->faces[f].n; c++) {
            int a = l->map[o->faces[f].idx[c]], b = l->map[o->faces[f].idx[(c + 1) % o->faces[f].n]], shared = 0;
            for (g = 0; g < o->nFaces && !shared; g++) {
                if (g == f)
                    continue;
                for (c2 = 0; c2 < o->faces[g].n; c2++) {
                    int p = l->map[o->faces[g].idx[c2]], q = l->map[o->faces[g].idx[(c2 + 1) % o->faces[g].n]];
                    if ((p == a && q == b) || (p == b && q == a)) {
                        shared = 1;
                        break;
                    }
                }
            }
            if (shared)
                continue;
            if (n == cap) {
                int *p2 = (int *)memRealloc(*e, (size_t)(cap = cap ? cap * 2 : 64) * 2 * sizeof(int));
                if (!p2)
                    return n;
                *e = p2;
            }
            h = n++;
            (*e)[2 * h] = a;
            (*e)[2 * h + 1] = b;
        }
    return n;
}

/* @ 0x410150  the angle in degrees (signed, x / z plane) between two vectors */
static float angleXZ(float ax, float az, float bx, float bz)
{
    float la = sqrtf(ax * ax + az * az), lb = sqrtf(bx * bx + bz * bz), c, d;
    if (la < 1e-12f || lb < 1e-12f)
        return 0.0f;
    c = (ax * bx + az * bz) / (la * lb);
    c = c > 1.0f ? 1.0f : c < -1.0f ? -1.0f : c;
    d = (float)(acos((double)c) * 57.295776);
    return az * bx - bz * ax < 0.0f ? -d : d;
}

/* @ 0x520710 / 0x5208d0  the seams: for every pair of meshes (A, B), A's outline vertices that lie on an outline edge
 * of B (within 2 degrees, between its ends: 0x5208d0's test); 0x524e30 puts them on that edge every frame, so a mesh
 * next to a coarser one leaves no gap. The original keeps them as short arrays per mesh pair (+0x44 / +0x48 / +0x4c
 * and the record's table +0x84); here a list per pair. The inter-level arrays of 0x520b80 are makeMorph's. */
static int makeSeams(WATER *w)
{
    int i, j, k, m, n = w->nLods, *nOut, **out;
    w->seam = (WSEAM **)memCalloc((size_t)n * n, sizeof(WSEAM *));
    w->nSeam = (int *)memCalloc((size_t)n * n, sizeof(int));
    nOut = (int *)memCalloc((size_t)n, sizeof(int));
    out = (int **)memCalloc((size_t)n, sizeof(int *));
    if (!w->seam || !w->nSeam || !nOut || !out) {
        memFree(nOut);
        memFree(out);
        return 0;
    }
    for (i = 0; i < n; i++)
        nOut[i] = meshOutline(&w->lods[i], &out[i]);
    for (i = 0; i < n; i++)
        for (j = 0; j < n; j++) {
            WSEAM *list = NULL;
            int cnt = 0, cap = 0;
            if (i == j)
                continue;
            for (k = 0; k < nOut[i]; k++) {
                int v = out[i][2 * k];
                const WVERT *p = &w->rest[v];
                for (m = 0; m < nOut[j]; m++) {
                    int a = out[j][2 * m], b = out[j][2 * m + 1];
                    const WVERT *pa = &w->rest[a], *pb = &w->rest[b];
                    float ex = pb->x - pa->x, ey = pb->y - pa->y, ez = pb->z - pa->z;
                    float vx = p->x - pa->x, vy = p->y - pa->y, vz = p->z - pa->z;
                    if (v == a || v == b)
                        break;              /* the original stops at a shared corner too */
                    /* (the angle last: the cheap tests turn nearly every pair down, the answer is the same) */
                    if (vx * ex + vy * ey + vz * ez > 1e-6f &&
                        sqrtf(vx * vx + vy * vy + vz * vz) < sqrtf(ex * ex + ey * ey + ez * ez) &&
                        fabsf(angleXZ(ex, ez, vx, vz)) < 2.0f) {
                        if (cnt == cap) {
                            WSEAM *nl = (WSEAM *)memRealloc(list, (size_t)(cap = cap ? cap * 2 : 16) * sizeof(WSEAM));
                            if (!nl)
                                break;
                            list = nl;
                        }
                        list[cnt].v = v;
                        list[cnt].a = a;
                        list[cnt].b = b;
                        cnt++;
                        break;
                    }
                }
            }
            w->seam[i * n + j] = list;
            w->nSeam[i * n + j] = cnt;
        }
    for (i = 0; i < n; i++)
        memFree(out[i]);
    memFree(out);
    memFree(nOut);
    return 1;
}

/* @ 0x520b80 (0x520710: for a mesh A and the mesh B of its coarser level, A + 0x28 == B + 0x24)  each vertex of A
 * that lies on an edge of one of B's faces (in the model: within 2 degrees on x / z (0x410150), ahead of the edge's
 * start and nearer than its end) gets that edge's grid vertices (A + 0x50 / + 0x54), else -1. A face whose corner is
 * the vertex itself is left at that corner; the first edge found counts. (0x520710 also makes + 0x58 / + 0x5c towards
 * the finer level; nothing reads them.) */
static int makeMorph(WATER *w)
{
    int k, i, f, c;
    for (k = 0; k < w->nLods; k++) {
        WATERLOD *A = &w->lods[k];
        const WATERLOD *B;
        const R3DOBJ *ob;
        A->morphA = (short *)memCalloc((size_t)(A->nMap > 0 ? A->nMap : 1), sizeof(short));
        A->morphB = (short *)memCalloc((size_t)(A->nMap > 0 ? A->nMap : 1), sizeof(short));
        if (!A->morphA || !A->morphB)
            return 0;
        for (i = 0; i < A->nMap; i++)
            A->morphA[i] = A->morphB[i] = -1;
        if (A->coarser < 0)
            continue;
        B = &w->lods[A->coarser];
        ob = B->obj;
        for (i = 0; i < A->nMap; i++) {
            int g = A->map[i];
            const WVERT *p = &w->rest[g];
            for (f = 0; f < ob->nFaces && A->morphA[i] < 0; f++) {
                const R3DFACE *fc = &ob->faces[f];
                for (c = 0; c < fc->n; c++) {
                    int a = B->map[fc->idx[c]], b = B->map[fc->idx[(c + 1) % fc->n]];
                    const WVERT *pa = &w->rest[a], *pb = &w->rest[b];
                    float ex = pb->x - pa->x, ey = pb->y - pa->y, ez = pb->z - pa->z;
                    float vx = p->x - pa->x, vy = p->y - pa->y, vz = p->z - pa->z;
                    if (g == a || g == b)
                        break;
                    /* (the angle last: the cheap tests turn nearly every pair down, the answer is the same) */
                    if (vx * ex + vy * ey + vz * ez > 1e-6f &&
                        sqrtf(vx * vx + vy * vy + vz * vz) < sqrtf(ex * ex + ey * ey + ez * ez) &&
                        fabsf(angleXZ(ex, ez, vx, vz)) < 2.0f) {
                        if (a > 0x7ffe || b > 0x7ffe)
                            logErr("_wlodGDetectInterLODBounds: Object %s / %s has too many vertices", A->obj->name,
                                   ob->name);
                        A->morphA[i] = (short)a;
                        A->morphB[i] = (short)b;
                        break;
                    }
                }
            }
        }
    }
    return 1;
}

/* @ 0x524a80  the geomorph of a changing mesh (its record's + 0x64 level's arrays, + 0x6c the progress t): each
 * vertex on a coarser edge (onlyNew: of the vertices not seen at the last key frame, flag 0x200) goes to t x its own
 * place + (1 - t) x the place on the edge between the ends' current ones at its model share of the edge (3D
 * lengths); the colour's alpha the same way (truncated, 0x547e2c), the texture coordinates by their own share */
static void geomorph(WATER *w, const WATERLOD *l, int onlyNew)
{
    const WATERLOD *m = &w->lods[l->self];
    WVERT *cur = w->cur;
    const WVERT *rest = w->rest;
    int i;
    if (l->self < 0 || l->self >= w->nLods || !m->morphA)
        return;
    for (i = 0; i < m->nMap; i++) {
        int g, a, b;
        float t, s, r, ex, ey, ez, vx, vy, vz;
        double al;
        if (m->morphA[i] < 0)
            continue;
        g = m->map[i], a = m->morphA[i], b = m->morphB[i];
        if (onlyNew && !(w->info[g].flags & 0x200))
            continue;
        ex = rest[b].x - rest[a].x, ey = rest[b].y - rest[a].y, ez = rest[b].z - rest[a].z;
        vx = rest[g].x - rest[a].x, vy = rest[g].y - rest[a].y, vz = rest[g].z - rest[a].z;
        r = sqrtf(vx * vx + vy * vy + vz * vz) / sqrtf(ex * ex + ey * ey + ez * ez);
        t = l->alphaF;
        s = 1.0f - t;
        cur[g].x = s * ((cur[b].x - cur[a].x) * r + cur[a].x) + t * cur[g].x;
        cur[g].y = ((cur[b].y - cur[a].y) * r + cur[a].y) * s + t * cur[g].y;
        cur[g].z = t * cur[g].z + ((cur[b].z - cur[a].z) * r + cur[a].z) * s;
        al = (((double)(cur[b].color >> 24) - (double)(cur[a].color >> 24)) * r + (double)(cur[a].color >> 24)) *
             (1.0 - (double)t) + (double)(cur[g].color >> 24) * t;
        cur[g].color = (unsigned)(int)al << 24 | (cur[g].color & 0xffffffu);
        ex = rest[b].u - rest[a].u, ez = rest[b].v - rest[a].v;
        vx = rest[g].u - rest[a].u, vz = rest[g].v - rest[a].v;
        r = sqrtf(vx * vx + vz * vz) / sqrtf(ex * ex + ez * ez);
        cur[g].u = t * cur[g].u + s * ((cur[b].u - cur[a].u) * r + cur[a].u);
        cur[g].v = (r * (cur[b].v - cur[a].v) + cur[a].v) * s + t * cur[g].v;
    }
}

/* @ 0x5249d0  the listed meshes that change: (onlyNew 0) the progress + / - 3 x dt, then the geomorph (0x524a80) */
static void changeStep(WATER *w, int onlyNew)
{
    int k;
    for (k = 0; k < w->nVisible; k++) {
        WATERLOD *l = &w->lods[w->visible[k]];
        if (fabsf(l->lodF) < 1e-6f)
            continue;
        if (!onlyNew) {
            if (l->lodF > 1e-6f)
                l->alphaF = w->dt * 3.0f + l->alphaF;
            else if (l->lodF < -1e-6f)
                l->alphaF = l->alphaF - w->dt * 3.0f;
        }
        geomorph(w, l, onlyNew);
    }
}

/* @ 0x524d90 / 0x524e30  the drawn meshes' seam vertices onto the neighbours' edges: position and texture
 * coordinates at the same place along the edge as in the model; the alpha between the ends' */
static void fixSeams(WATER *w, int fresh)
{
    int i, j, k, n = w->nLods;
    if (!w->seam)
        return;
    for (i = 0; i < w->nVisible; i++)
        for (j = 0; j < w->nVisible; j++) {
            int A = w->visible[i], B = w->visible[j];
            const WSEAM *s = w->seam[A * n + B];
            if (i == j || !s)
                continue;
            for (k = 0; k < w->nSeam[A * n + B]; k++) {
                const WVERT *ra = &w->rest[s[k].a], *rb = &w->rest[s[k].b], *rv = &w->rest[s[k].v];
                const WVERT *ca = &w->cur[s[k].a], *cb = &w->cur[s[k].b];
                WVERT *cv = &w->cur[s[k].v];
                unsigned fl = w->info[s[k].v].flags;
                float ex, ey, ez, vx, vy, vz, t, eu, ev, pu, pv, tl, tu;
                unsigned aa, ab;
                w->info[s[k].v].flags = fl | 0x100;
                if (fresh && !(fl & 0x200))     /* the key frame's first pass: the newly seen vertices only */
                    continue;
                ex = rb->x - ra->x, ey = rb->y - ra->y, ez = rb->z - ra->z;
                vx = rv->x - ra->x, vy = rv->y - ra->y, vz = rv->z - ra->z;
                t = sqrtf(vx * vx + vy * vy + vz * vz) / sqrtf(ex * ex + ey * ey + ez * ez);
                eu = rb->u - ra->u, ev = rb->v - ra->v, pu = rv->u - ra->u, pv = rv->v - ra->v;
                tl = eu * eu + ev * ev, tu = tl > 1e-12f ? sqrtf((pu * pu + pv * pv) / tl) : t;
                aa = ca->color >> 24, ab = cb->color >> 24;
                cv->x = (cb->x - ca->x) * t + ca->x;
                cv->y = (cb->y - ca->y) * t + ca->y;
                cv->z = (cb->z - ca->z) * t + ca->z;
                cv->color = (cv->color & 0xffffffu) |
                            (unsigned)(int)(((float)ab - (float)aa) * t + (float)aa + 0.5f) << 24;
                cv->u = (cb->u - ca->u) * tu + ca->u;
                cv->v = (cb->v - ca->v) * tu + ca->v;
            }
        }
}

/* @ 0x40a170  the distance of p from the segment a .. b */
static float segDist(const WVERT *p, const WVERT *a, const WVERT *b)
{
    float dx = b->x - a->x, dy = b->y - a->y, dz = b->z - a->z, l = dx * dx + dy * dy + dz * dz, t, x, y, z;
    if (fabsf(l) < 1e-12f) {
        x = p->x - b->x, y = p->y - b->y, z = p->z - b->z;
        return sqrtf(x * x + y * y + z * z);
    }
    t = -(((p->x - a->x) * dx + (p->y - a->y) * dy + (p->z - a->z) * dz) * -2.0f) / (l + l);
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    x = dx * t + a->x - p->x;
    y = dy * t + a->y - p->y;
    z = dz * t + a->z - p->z;
    return sqrtf(x * x + y * y + z * z);
}

static MODOBJ *s_waterBox;          /* 0x165b1dc the level's EVOL `water_box` (0x51ef60), NULL without one */

/* the water's box test of 0x5212c0 / 0x51fe40: in the `water_box` volume (modpVolIsBelongPoint), without one in
 * the level collision grid's box (scene + 0x34, its + 0x10 .. + 0x24: 0x410a80) */
static int inWaterBox(const WVERT *v)
{
    const COLLGRID *g;
    if (s_waterBox)
        return modpVolIsBelongPoint(s_waterBox, &v->x);
    g = g_scene ? (const COLLGRID *)g_scene->coll : NULL;
    return g ? boxHasPoint(&v->x, g->min) : 1;      /* (rebuild's guard: no grid, every vertex inside) */
}

/* @ 0x5212c0  every grid vertex's distance to the coast (on it: flag 1); a vertex outside the water's box keeps
 * 2e6 (far from any coast) */
static void coastDistance(WATER *w)
{
    int g, k;
    for (g = 0; g < w->nGrid; g++) {
        WVINFO *in = &w->info[g];
        in->coast = 2e6f;
        if (!inWaterBox(&w->rest[g]))
            continue;
        for (k = 0; k < w->nCoast; k++) {
            float d = segDist(&w->rest[g], &w->rest[w->coast[k]], &w->rest[w->coast[(k + 1) % w->nCoast]]);
            if (d < in->coast)
                in->coast = d;
        }
        if (fabsf(in->coast) < 0.01f)
            in->flags |= 1;
    }
}

static float frand(void)            /* 0x54826e rand() / 32767 */
{
    return (float)rand() * 3.051851e-05f;
}

/* @ 0x51fd80  each grid vertex's texture circle: radius texRadMin .. Max, speed texSpeedMin .. Max (degrees ->
 * radians), a random start */
static void textureCircles(WATER *w)
{
    const float *s = w->set;
    int g;
    for (g = 0; g < w->nGrid; g++) {
        WVINFO *in = &w->info[g];
        in->uvRad = (s[WS_TEXRADMAX] - s[WS_TEXRADMIN]) * frand() + s[WS_TEXRADMIN];
        in->uvSpeed = ((s[WS_TEXSPEEDMAX] - s[WS_TEXSPEEDMIN]) * frand() + s[WS_TEXSPEEDMIN]) * 0.017453292f;
        in->uvPhase = frand() * 360.0f * 0.017453292f;
    }
}

typedef struct WFACEKEY {           /* 0x51fe40's 8-byte sort record: the old index and the face */
    int index;
    const R3DFACE *face;
} WFACEKEY;

/* @ 0x521400  the faces' order: their layers' textures one by one (as unsigned addresses), then the one with fewer
 * layers first (so: the foam alone (no texture in layer 0), the sea alone, the sea + foam + mask) */
static int __cdecl faceKeyCmp(const void *pa, const void *pb)
{
    const R3DFACE *a = ((const WFACEKEY *)pa)->face, *b = ((const WFACEKEY *)pb)->face;
    unsigned na = a->nLayers, nb = b->nLayers, n = na < nb ? na : nb, i;
    for (i = 0; i < n; i++) {
        unsigned long long ta = (unsigned long long)(size_t)a->tex[i], tb = (unsigned long long)(size_t)b->tex[i];
        if (ta < tb)
            return -1;
        if (ta > tb)
            return 1;
    }
    return nb > na ? -1 : nb < na ? 1 : 0;
}

/* @ 0x51fe40 (the sort part)  the mesh's face records sorted (qsort 0x54645f with 0x521400; only the 0x18-byte
 * records move - the per-face normals, frames etc. keep their places, as in the original) and the level grid's
 * face indices of the mesh's entries remapped (the original: the voxels' face lists + 0x50; here the entries' face
 * bits) */
static void sortFaces(R3DOBJ *o)
{
    WFACEKEY *key;
    R3DFACE *copy;
    int *newIdx, f, n = o->nFaces;
    COLLGRID *g = g_scene ? (COLLGRID *)g_scene->coll : NULL;
    if (n <= 1)
        return;
    key = (WFACEKEY *)memAlloc((size_t)n * sizeof(WFACEKEY));
    copy = (R3DFACE *)memAlloc((size_t)n * sizeof(R3DFACE));
    newIdx = (int *)memAlloc((size_t)n * sizeof(int));
    if (!key || !copy || !newIdx) {
        memFree(key);
        memFree(copy);
        memFree(newIdx);
        return;
    }
    for (f = 0; f < n; f++)
        key[f].index = f, key[f].face = &o->faces[f];
    qsort(key, (size_t)n, sizeof(WFACEKEY), faceKeyCmp);
    for (f = 0; f < n; f++)
        newIdx[key[f].index] = f;
    memcpy(copy, o->faces, (size_t)n * sizeof(R3DFACE));
    for (f = 0; f < n; f++)
        o->faces[f] = copy[key[f].index];
    if (g && g->entryBits && g->mesh && g->meshBitsLen && o->meshId >= 0 && o->meshId < g->nMeshes &&
        g->meshBitsLen[o->meshId] == (unsigned)((n - 1) >> 3) + 1) {   /* (the entries' sets as long as the mesh's) */
        unsigned len = (unsigned)((n - 1) >> 3) + 1, e;
        unsigned char *bits = (unsigned char *)memCalloc(len, 1);
        for (e = 0; bits && e < g->nEntries; e++) {
            if ((int)g->mesh[e] != o->meshId || !g->entryBits[e])
                continue;
            memset(bits, 0, len);
            for (f = 0; f < n; f++)
                if (g->entryBits[e][f >> 3] & (1 << (f & 7)))
                    bits[newIdx[f] >> 3] |= (unsigned char)(1 << (newIdx[f] & 7));
            memcpy(g->entryBits[e], bits, len);
        }
        memFree(bits);
    }
    memFree(key);
    memFree(copy);
    memFree(newIdx);
}

/* @ 0x51fe40 (RenderQual > 0)  the faces' layers by the coast: far (a corner outside the water's box, inWaterBox, or
 * all corners beyond distFoamBlendMax) the sea alone; a corner at distFoamBlendMin or farther: sea + foam + alpha mask (the blend, corners' flag 6); all
 * corners nearer than distFoamBlendMin: the foam alone (2); the alpha mask's coordinates by the coast distance; the packets and shader list again */
static void foamLayers(WATER *w)
{
    const float *s = w->set;
    int k, f;
    for (k = 0; k < w->nLods; k++) {
        WATERLOD *l = &w->lods[k];
        R3DOBJ *o = l->obj;
        for (f = 0; f < o->nFaces; f++) {
            R3DFACE *fc = &o->faces[f];
            int c, isFar = 1, isBlend = 0, outside = 0;
            for (c = 0; c < fc->n; c++) {
                float d = w->info[l->map[fc->idx[c]]].coast;
                if (!(s[WS_FOAMBLENDMAX] < d))
                    isFar = 0;
                if (d >= s[WS_FOAMBLENDMIN])        /* 0x51ffed: fcomp min, test ah,1, je -> the blend branch */
                    isBlend = 1;
                if (!inWaterBox(&w->rest[l->map[fc->idx[c]]]))     /* a corner outside the water's box: the sea */
                    outside = 1;
            }
            if (outside)
                isFar = 1;
            if (isFar) {
                fc->nLayers = 1;
                fc->tex[0] = s_texSea;
                fc->slot[0] = 0;
            } else if (isBlend) {
                fc->nLayers = 3;
                fc->tex[0] = s_texSea;
                fc->tex[1] = s_texFoam;
                fc->tex[2] = s_texAlpha;
                for (c = 0; c < fc->n; c++)
                    w->info[l->map[fc->idx[c]]].flags |= 6;
            } else {                /* both layers in slot 0: the foam is the base (layer 1) */
                fc->nLayers = 2;
                fc->tex[0] = NULL;
                fc->slot[0] = 0;
                fc->tex[1] = s_texFoam;
                fc->slot[1] = 0;
                for (c = 0; c < fc->n; c++)
                    w->info[l->map[fc->idx[c]]].flags |= 2;
            }
        }
        /* the mask's coordinates (layer 2): u = 1 - the coast distance's place in distFoamBlendMin .. Max, v = 0 */
        for (f = 0; f < o->nVerts && f < l->nMap; f++) {
            float span = s[WS_FOAMBLENDMAX] - s[WS_FOAMBLENDMIN], t = 0.0f;
            if (fabsf(span) >= 1e-6f)
                t = (w->info[l->map[f]].coast - s[WS_FOAMBLENDMIN]) / span;
            o->uvs[o->nVerts + f][0] = 1.0f - t;
            o->uvs[o->nVerts + f][1] = 0.0f;
        }
        sortFaces(o);                   /* the faces by their layers (qsort 0x521400), the grid's face sets after */
        objBuildPackets(o, 0);
        objBuildShaderList(o);
        rendObjMark(o, 0xffffffffu);
    }
}

/* @ 0x51c170  the waves' data of the grid vertices from the settings */
static void waveData(WATER *w)
{
    const float *s = w->set;
    int g;
    for (g = 0; g < w->nGrid; g++) {
        WVINFO *in = &w->info[g];
        const WVERT *r = &w->rest[g];
        float c = in->coast, dx = r->x - s[WS_POSX], dz = r->z - s[WS_POSZ];
        in->phase1 = r->z * s[WS_SIN1] + r->x * s[WS_COS1];
        in->phase1b = r->z * s[WS_SIN2] + r->x * s[WS_COS2];
        in->scale = c < 0.0f ? 0.0f : c > s[WS_MAGNETRADIUS] ? 1.0f
                  : fabsf(s[WS_MAGNETRADIUS]) >= 1e-6f ? c / s[WS_MAGNETRADIUS] : 0.0f;
        in->alpha = c < 0.0f ? 35.0f : c > s[WS_ALPHARADIUS] ? 255.0f
                  : fabsf(s[WS_ALPHARADIUS]) >= 1e-6f ? c * 220.0f / s[WS_ALPHARADIUS] + 35.0f : 0.0f;
        in->phase2 = sqrtf(dx * dx + dz * dz) * s[WS_LENGTH2INV];
        in->base = (1.0f - in->scale) * s[WS_MAGNETOFFSET] + s[WS_OFFSET];
        in->base2 = ((1.0f - in->scale) + 1.0f) * s[WS_MAGNETOFFSET] + s[WS_OFFSET];
    }
}

/* @ 0x51fa40 + the box part of 0x51ef60 */
static int prepare(WATER *w)
{
    const float *s = w->set;
    int k;
    linkLevels(w);
    if (!levelList(w) || !makeGrid(w) || !makeSeams(w) || !makeMorph(w) || !makeCoast(w))
        return 0;
    coastDistance(w);
    textureCircles(w);
    if (renderQual())
        foamLayers(w);
    if (w->nGrid > 0) {
        w->set[WS_YMIN] = w->rest[0].y - 1e-6f;
        w->set[WS_YMAX] = w->rest[0].y + 1e-6f;
    }
    waveData(w);
    for (k = 0; k < w->nLods; k++) {
        R3DOBJ *o = w->lods[k].obj;
        float down = s[WS_AMP] * 0.25f + s[WS_OFFSET] - s[WS_AMP] * 0.75f - s[WS_AMP2], up = s[WS_AMP2] + s[WS_AMP];
        o->bbox[1] = down + o->bbox[1];
        o->bbox[4] = up + o->bbox[4];
        o->prism.y0 = down + o->prism.y0;
        o->prism.y1 = up + o->prism.y1;
    }
    return 1;
}

/* @ 0x51ef60 (and the textures of 0x51b7b0 case 0x6b)  the level's water */
static int waterInitMap(void)
{
    int i, n = 0;
    s_water = NULL;
    s_nWater = 0;
    s_time = 0.0f;
    s_waterBox = NULL;
    if (!g_scene || !g_scene->env)
        return 1;
    {   /* 0x51ef60: the level's EVOL `water_box` (the map's model, 0x438840) */
        GMMAP *map = gmGetMap();
        s_waterBox = map && map->model ? modFindName(map->model, "water_box", 0x45564f4cu, 0) : NULL;
        logLevel(5, "WTRL: water box volume %s\n", s_waterBox ? "found" : "not found: the collision grid's box");
    }
    s_texFoam = texCreate("sea_ foam_2", 0, 0);      /* sic: the name has a space (0x57511c, sea_ foam_2.csi) */
    s_texSea = texCreate("sea", 0, 0);
    s_texAlpha = texCreate("sea_alpha", 0, 0);
    if (!s_texFoam || !s_texSea || !s_texAlpha)
        logLevel(2, "WTRL: the water's textures are missing\n");
    if (!objForAllChild(g_scene->env, scanWater, NULL))
        return 0;
    for (i = 0; i < s_nWater; i++) {
        WATER *w = &s_water[i];
        if (!prepare(w))
            return 0;
        n += w->nLods;
        logLevel(5, "water %s (%s): %i mesh(es), %i grid vertices, coast %i, level %.3f\n", w->name, w->section,
                 w->nLods, w->nGrid, w->nCoast, w->set[WS_OFFSET]);
    }
    if (s_nWater)
        logLevel(5, "this level (%s) contains water: %i object(s), %i mesh(es)\n", g_scene->name, s_nWater, n);
    else
        logLevel(5, "this level (%s) doesn't contain water\n", g_scene->name);
    return 1;
}

static void waterTermMap(void)
{
    int i, k;
    for (i = 0; i < s_nWater; i++) {
        WATER *w = &s_water[i];
        for (k = 0; k < w->nLods; k++) {
            memFree(w->lods[k].map);
            memFree(w->lods[k].morphA);
            memFree(w->lods[k].morphB);
        }
        memFree(w->lods);
        memFree(w->visible);
        memFree(w->info);
        memFree(w->rest);
        memFree(w->cur);
        memFree(w->key0);
        memFree(w->delta);
        memFree(w->next);
        memFree(w->coast);
        if (w->seam) {
            int k;
            for (k = 0; k < w->nLods * w->nLods; k++)
                memFree(w->seam[k]);
            memFree(w->seam);
        }
        memFree(w->nSeam);
        memFree(w->set);
    }
    memFree(s_water);
    s_water = NULL;
    s_nWater = 0;
}

/* ---- every frame ---- */

/* @ 0x524230  the waves of grid vertices first .. first + count - 1 at time t (dt: the texture circles' step):
 * fresh = 0 the ones seen at the last key frame, fresh = 1 the ones seen now that were not (flag 0x200); into `next`
 * (toNext) or `cur`; y, texture coordinates and colour only (x / z stay); fade: the alpha towards the cameras */
static void waves(WATER *w, float t, float dt, int first, int count, const float (*eye)[3], int nEye, int fade,
                  int fresh, int toNext)
{
    const float *s = w->set;
    float dMin = s[WS_DISTALPHAMIN], dMax = s[WS_DISTALPHAMAX];
    unsigned stamp = fresh ? w->frame : w->prevFrame;
    int g, k;
    for (g = first; g < first + count && g < w->nGrid; g++) {
        WVINFO *in = &w->info[g];
        const WVERT *r = &w->rest[g];
        WVERT *o = toNext ? &w->next[g] : &w->cur[g];
        float s1, s2, y, gray, span, alpha;
        unsigned c;
        if (in->frame != stamp || (fresh && !(in->flags & 0x200)))
            continue;
        s1 = (float)sin(((double)t * s[WS_SPEED] + in->phase1) * s[WS_PERIOD]);
        s2 = (float)sin((double)t * s[WS_PERIOD2] + in->phase2);
        y = (float)(((double)s2 * s[WS_AMP2] + ((double)s1 * 0.75 + 0.25) * s[WS_AMP]) * in->scale +
                    ((in->flags & 1) ? in->base2 : in->base) + r->y);
        o->y = y;
        in->uvPhase = dt * in->uvSpeed + in->uvPhase;
        s1 = (float)sin((double)in->uvPhase);
        o->u = (float)(sqrt(1.0 - (double)s1 * s1) * in->uvRad + r->u);
        o->v = s1 * in->uvRad + r->v;
        span = s[WS_YMAX] - s[WS_YMIN];
        gray = fabsf(span) >= 1e-6f ? (y - s[WS_YMIN]) * (s[WS_COLORMAX] - s[WS_COLORMIN]) / span + s[WS_COLORMIN]
                                    : 0.0f;
        c = (unsigned)(int)floorf(gray + 0.5f) & 0xff;
        o->color = (((unsigned)(int)floorf(in->alpha + 0.5f) << 8 | c) << 8 | c) << 8 | c;
        if (fade) {                     /* away from the cameras the water turns opaque */
            float best = 2e6f, dy = 0.0f, d, f;
            for (k = 0; k < nEye; k++) {
                float ex = eye[k][0] - r->x, ez = eye[k][2] - r->z, q = ex * ex + ez * ez;
                if (q < best) {
                    best = q;
                    dy = eye[k][1] - r->y;
                }
            }
            d = sqrtf(dy * dy * 187.0f + best);
            f = d < dMin ? 1.0f : d > dMax ? 0.0f : fabsf(dMax - dMin) >= 1e-6f ? 1.0f - (d - dMin) / (dMax - dMin)
                                                                              : 0.0f;
            alpha = (1.0f - f) * 255.0f + (float)((o->color >> 24) & 0xff) * f;
            o->color = (o->color & 0xffffffu) | (unsigned)(int)floorf(alpha + 0.5f) << 24;
        }
        in->flags |= 0x400;
    }
}

/* @ 0x524920  the heights seen widen the colours' range (the first 50 frames, then every 10th). Kept quirk: the
 * original steps its height pointer only on a seen vertex, so it reads the first heights of the grid, as many as
 * there are seen vertices (it also tests one info entry past the end, left out here) */
static void heightRange(WATER *w)
{
    float *s = w->set;
    int g, p = 0;
    if (w->frame > 0x31 && w->frame % 10 != 0)
        return;
    for (g = 0; g < w->nGrid; g++)
        if (w->info[g].frame == w->frame) {
            float y = w->cur[p++].y;
            if (y < s[WS_YMIN])
                s[WS_YMIN] = y;
            else if (s[WS_YMAX] < y)
                s[WS_YMAX] = y;
        }
    s[WS_YMIN] -= 0.1f;
    s[WS_YMAX] += 0.1f;
}

/* @ 0x5250f0  a mesh takes its grid vertices: positions, layer 0 coordinates (half), layer 1 (the foam's, scrolled
 * where the foam is), the colours (opaque when a finer level exists: only the finest level shows the alpha) */
static void writeMesh(WATER *w, WATERLOD *l)
{
    R3DOBJ *o = l->obj;
    int i, n = o->nVerts;
    for (i = 0; i < n && i < l->nMap; i++) {
        int g = l->map[i];
        const WVERT *c = &w->cur[g];
        float *uv0 = o->uvs[i], *uv1 = o->uvs[2 * n + i];
        o->verts[i][0] = c->x;
        o->verts[i][1] = c->y;
        o->verts[i][2] = c->z;
        uv1[0] = c->u;
        uv1[1] = c->v;
        uv0[0] = c->u * 0.5f;
        uv0[1] = c->v * 0.5f;
        if (w->info[g].flags & 6) {
            uv1[0] = w->set[WS_FOAMCOS] * w->foamU + uv1[0];
            uv1[1] = w->set[WS_FOAMSIN] * w->foamV + uv1[1];
        }
        if (o->vcolor) {
            unsigned col = c->color | 0xff000000u;
            if (l->finer < 0) {             /* the finest level: the coast alpha, faded in while it changes */
                col = c->color;
                if (fabsf(l->lodF) >= 1e-6f) {
                    float a = (float)(col >> 24);
                    if (l->alphaF < 0.0f)
                        a = 255.0f;
                    else if (l->alphaF <= 1.0f)
                        a = (a - 255.0f) * l->alphaF + 255.0f;
                    col = (col & 0xffffffu) | (unsigned)(int)(a + 0.5f) << 24;
                }
            }
            if (snowFrozen())               /* (modern Snow: the ice opaque and pale) */
                col = 0xffd2dce6u;
            o->vcolor[i] = (int)luaFxWaterVertex(col);  /* (modern Lua rc.water; col without a script's) */
        }
    }
    /* 0x525359: the environment map's strength (TEXTUREFACTOR of the driver's environment pass; __ftol of
     * alphaEnvMap 0 .. 255) */
    o->unk304 = (int)((unsigned)(int)w->set[WS_ALPHAENVMAP] << 24 | 0xffffffu);
    rendObjMark(o, 7);
}

/* @ 0x412970 (distance part)  a point's distance to the object's prism (its first 4 base points between y0 and
 * y1): 0 inside, else the distance to the nearest face */
float prismDist(const R3DPRISM *p, const float *e)    /* (also the scene's detail pass, gmscene.c) */
{
    float dh = 0.0f, dv = 0.0f, best = 3.0e38f;
    int k, inside = 1, sign = 0;
    for (k = 0; k < 4; k++) {
        const float *a = p->poly.pt[k], *b = p->poly.pt[(k + 1) & 3];
        float ex = b[0] - a[0], ez = b[1] - a[1], px = e[0] - a[0], pz = e[2] - a[1];
        float cr = ex * pz - ez * px, len = ex * ex + ez * ez, t = len > 1e-12f ? (px * ex + pz * ez) / len : 0.0f;
        float dx, dz;
        int sg = cr > 0.0f ? 1 : cr < 0.0f ? -1 : 0;
        if (sg) {
            if (sign && sg != sign)
                inside = 0;
            sign = sg;
        }
        t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
        dx = px - ex * t;
        dz = pz - ez * t;
        if (dx * dx + dz * dz < best)
            best = dx * dx + dz * dz;
    }
    if (!inside)
        dh = sqrtf(best);
    if (e[1] < p->y0)
        dv = p->y0 - e[1];
    else if (e[1] > p->y1)
        dv = e[1] - p->y1;
    return sqrtf(dh * dh + dv * dv);
}

/* @ 0x524720  list entry k to the finer level: drawn at once, its coast alpha fading in */
static void refine(WATER *w, int k)
{
    WATERLOD *l = &w->lods[w->visible[k]], *f;
    if (l->finer < 0 || fabsf(l->lodF) >= 1e-6f)
        return;
    f = &w->lods[l->finer];
    logLevel(5, "WaterLOD: %s: %s -> %s (finer)\n", w->name, l->obj->name, f->obj->name);
    f->state = l->state;
    f->alphaF = 0.0f;
    f->lodF = 1.0f;
    f->self = l->finer;
    f->from = w->visible[k];
    f->target = l->finer;
    w->visible[k] = l->finer;
}

/* @ 0x5247b0  list entry k to the coarser level: it stays, its coast alpha fading out, then the list takes the
 * coarser one (0x524590) */
static void coarsen(WATER *w, int k)
{
    WATERLOD *l = &w->lods[w->visible[k]];
    if (l->coarser < 0 || fabsf(l->lodF) >= 1e-6f)
        return;
    logLevel(5, "WaterLOD: %s: %s -> %s (coarser)\n", w->name, l->obj->name, w->lods[l->coarser].obj->name);
    w->lods[l->coarser].state = l->state;
    l->alphaF = 1.0f;
    l->lodF = -1.0f;
    l->from = l->coarser;
    l->target = l->coarser;
    l->self = w->visible[k];
}

/* @ 0x524590 (at a key frame, RenderQual > 0)  the changes that ended (or whose mesh no view saw) give their level
 * to the list; then each listed mesh by the nearest camera's distance to its prism: beyond lod<level> the coarser
 * level, nearer than lod<level + 1> the finer one (WLOD_common lod0 .. lod4) */
static void selectLevels(WATER *w, const float (*eye)[3], int nEye)
{
    const float *s = w->set;
    int k, e;
    for (k = 0; k < w->nVisible; k++) {
        WATERLOD *l = &w->lods[w->visible[k]];
        if (fabsf(l->lodF) >= 1e-6f &&
            (l->state || (l->lodF > 1e-6f && l->alphaF > 1.0f) || (l->lodF < -1e-6f && l->alphaF < 0.0f))) {
            l->lodF = 0.0f;
            l->alphaF = 0.0f;
            w->visible[k] = l->target;
        }
    }
    for (k = 0; k < w->nVisible; k++) {
        WATERLOD *l = &w->lods[w->visible[k]];
        float d = 2e6f;
        for (e = 0; e < nEye; e++) {
            float x = prismDist(&l->obj->prism, eye[e]);
            if (x <= d)
                d = x;
        }
        if (d <= s[WS_LOD0 + l->lod]) {
            if (l->lod + 1 < 5 && d < s[WS_LOD0 + l->lod + 1])
                refine(w, k);
        } else
            coarsen(w, k);
    }
}

/* @ 0x525090  the listed meshes seen take their vertices */
static void writeMeshes(WATER *w)
{
    int k;
    for (k = 0; k < w->nVisible; k++)
        if (!w->lods[w->visible[k]].state)
            writeMesh(w, &w->lods[w->visible[k]]);
}

/* @ 0x525550  between the key frames: y, texture coordinates and colour of the vertices seen at the last key frame
 * from key0 towards the next key frame by the time's place between them (the colour's bytes in 1/256 steps), then
 * the meshes */
static void interpolate(WATER *w)
{
    float f = w->time - w->keyPrev;
    int g, a, b;
    if (f < 0.0f)
        return;
    f /= w->keyNext - w->keyPrev;
    a = (int)floorf(f * 256.0f + 0.5f);
    b = (int)floorf((1.0f - f) * 256.0f + 0.5f);
    for (g = 0; g < w->nGrid; g++) {
        const WVERT *k0 = &w->key0[g], *d = &w->delta[g];
        WVERT *c = &w->cur[g];
        unsigned c0 = k0->color, c1 = d->color;
        if (w->info[g].frame != w->prevFrame)
            continue;
        c->y = f * d->y + k0->y;
        c->u = f * d->u + k0->u;
        c->v = f * d->v + k0->v;
        c->color = (((c1 & 0xff0000u) * a + (c0 & 0xff0000u) * b & 0xff0000ffu |
                     (c1 & 0xffu) * a + (c0 & 0xffu) * b & 0xff00u |
                     (c1 & 0xff00u) * a + (c0 & 0xff00u) * b & 0xff0000u) >> 8) |
                   ((c1 >> 8 & 0xff0000u) * a + (c0 >> 8 & 0xff0000u) * b & 0xff000000u);
    }
    writeMeshes(w);
}

/* @ 0x523c70  time, foam scroll; between the key frames (1/6 s apart) the vertices are interpolated and the next
 * key frame's waves are computed a share at a time (as many grid vertices as the time's place between the key
 * frames); at a key frame: the levels (RenderQual > 0), the vertices seen now that were not seen at the last one get
 * their state at this key frame directly, the next key frame's waves become the target, and the changes and the
 * seams go on. first: the start's two calls, which write the meshes without interpolation. */
static void waterFrame(WATER *w, const float (*eye)[3], int nEye, int first)
{
    float *s = w->set, f;
    int k, g, rq = renderQual() > 0;
    w->time += w->dt;
    f = w->dt * 0.13333334f;
    if (w->foamRate != 1.0f)            /* (modern, see foamRate) */
        f *= w->foamRate;
    w->foamU += f;
    if (s[WS_FOAMCOS] > 1e-6f && w->foamU * s[WS_FOAMCOS] > 4.0f)
        w->foamU -= 4.0f / s[WS_FOAMCOS];
    w->foamV += f;
    if (s[WS_FOAMSIN] > 1e-6f && w->foamV * s[WS_FOAMSIN] > 4.0f)
        w->foamV -= 4.0f / s[WS_FOAMSIN];
    w->frame++;
    if (w->unseen)                              /* no view saw a listed mesh (0x51c080): the waves stand */
        return;
    if (w->time < w->keyNext) {
        int n;
        interpolate(w);
        n = w->time < w->keyPrev ? 0
          : w->time > w->keyNext ? w->nGrid
          : fabsf(w->keyNext - w->keyPrev) < 1e-6f ? 0
          : (int)((float)w->nGrid * (w->time - w->keyPrev) / (w->keyNext - w->keyPrev));
        waves(w, w->keyNext + WATER_KEY, WATER_KEY, w->done, n - w->done, eye, nEye, rq, 0, 1);
        if (n > w->done)
            w->done = n;
        return;
    }
    if (w->nGrid - w->done > 0) {               /* the rest of the next key frame */
        waves(w, w->keyNext + WATER_KEY, WATER_KEY, w->done, w->nGrid - w->done, eye, nEye, rq, 0, 1);
        w->done = w->nGrid;
    }
    if (w->keyPrev <= w->time)
        w->keyPrev = w->keyNext;
    else
        w->keyPrev = w->time;
    w->keyNext = w->time + WATER_KEY;
    w->dt = WATER_KEY;
    w->done = 0;
    for (g = 0; g < w->nGrid; g++)              /* key0 := the key frame reached */
        if (w->info[g].frame == w->prevFrame) {
            w->key0[g].y += w->delta[g].y;
            w->key0[g].u += w->delta[g].u;
            w->key0[g].v += w->delta[g].v;
            w->key0[g].color = w->delta[g].color;
        }
    if (rq)
        selectLevels(w, eye, nEye);
    for (g = 0; g < w->nGrid; g++)              /* 0x5241a0: not seen at the last key frame */
        if (w->info[g].frame != w->prevFrame)
            w->info[g].flags |= 0x200;
    for (k = 0; k < w->nVisible; k++) {         /* 0x524150: the grid vertices of the meshes seen */
        WATERLOD *l = &w->lods[w->visible[k]];
        int i;
        if (l->state)
            continue;
        for (i = 0; i < l->nMap; i++)
            w->info[l->map[i]].frame = w->frame;
    }
    /* 0x524830 (1): the newly seen vertices at the key frame reached, their seams; key0 takes them (0x5241d0) */
    waves(w, w->keyPrev, WATER_KEY, 0, w->nGrid, eye, nEye, rq, 1, 0);
    if (rq) {
        changeStep(w, 1);                       /* 0x5249d0(1): the geomorph of the newly seen vertices */
        fixSeams(w, 1);
    }
    for (g = 0; g < w->nGrid; g++)
        if (w->info[g].flags & 0x200) {
            w->key0[g].y = w->cur[g].y;
            w->key0[g].u = w->cur[g].u;
            w->key0[g].v = w->cur[g].v;
            w->key0[g].color = w->cur[g].color;
        }
    /* their next key frame too, then 0x524830 (0): cur := the next key frame (0x5248c0), the colours' range, the
     * changes' progress (0x5249d0: 3 x the key spacing), the seams */
    waves(w, w->keyNext, WATER_KEY, 0, w->nGrid, eye, nEye, rq, 1, 1);
    for (g = 0; g < w->nGrid; g++)
        if (w->info[g].frame == w->frame) {
            w->cur[g].y = w->next[g].y;
            w->cur[g].u = w->next[g].u;
            w->cur[g].v = w->next[g].v;
            w->cur[g].color = w->next[g].color;
        }
    heightRange(w);
    if (rq) {
        changeStep(w, 0);                       /* 0x5249d0(0): the progress and the geomorph */
        fixSeams(w, 0);
    }
    for (g = 0; g < w->nGrid; g++)              /* the step to the next key frame */
        if (w->info[g].frame == w->frame) {
            w->delta[g].y = w->cur[g].y - w->key0[g].y;
            w->delta[g].u = w->cur[g].u - w->key0[g].u;
            w->delta[g].v = w->cur[g].v - w->key0[g].v;
            w->delta[g].color = w->cur[g].color;
            w->info[g].flags &= ~0x600u;
        }
    w->prevFrame = w->frame;
    if (first)
        writeMeshes(w);
    else
        interpolate(w);
}

/* 0x8a (the frame's broadcast): every record with the views' eyes */
static void waterTick(void)
{
    float eye[10][3];
    int i, n = 0;
    for (i = 0; i < viewCount() && n < 10; i++) {
        R3D_CAMERA *c = viewGet(i);
        if (c)
            mtxGetPos(c->world, eye[n++]);
    }
    for (i = 0; i < s_nWater; i++) {
        WATER *w = &s_water[i];
        if (w->nLods <= 0)
            continue;
        w->dt = s_dt;
        if (!w->ready) {                /* the first frame: the settings again (0x5216b0 / 0x51c170); RenderQual 0
                                         * takes distFoamBlendMax as the alpha radius (0x51be04) */
            loadSettings(w->section, w->set);
            if (!renderQual())
                w->set[WS_ALPHARADIUS] = w->set[WS_FOAMBLENDMAX];
            if (snowFrozen()) {         /* (modern Snow, src\modern\snow.c: the sea frozen flat - no waves, the texture
                                         * and the foam stand) */
                w->set[WS_AMP] = w->set[WS_AMP2] = 0.0f;
                w->foamRate = 0.0f;
            }
            waveData(w);
            if (snowFrozen()) {
                int g;
                for (g = 0; g < w->nGrid; g++)
                    w->info[g].uvSpeed = 0.0f;
            }
            w->dt = 1.0f;
            waterFrame(w, (const float (*)[3])eye, n, 1);  /* 0x51be31 / 0x51be47: twice without interpolation */
            waterFrame(w, (const float (*)[3])eye, n, 1);
            w->ready = 1;
        } else if (!renderQual()) {     /* RenderQual 0: the waves once after the start (0x51bd37) */
            continue;
        }
        waterFrame(w, (const float (*)[3])eye, n, 0);
    }
}

/* @ 0x51c040 (GMP_TIMER, after the first 0x8a)  nothing seen yet this frame: + 0x98 = 2, every listed mesh 2 */
static void waterUnseen(WATER *w)
{
    int k;
    w->unseen = 2;
    for (k = 0; k < w->nVisible; k++)
        w->lods[w->visible[k]].state = 2;
}

/* @ 0x51c0d0  a view's test of the listed meshes: the object test 0x457650 with the camera's frustum (0x40dc90)
 * and layer (camera + 0x23c), the object's flag 4 (kept out of the scene's pass) off for it; a mesh seen, or
 * already marked seen by an earlier view, is 0 and the record's + 0x98 too */
static void waterViewTest(WATER *w, R3D_CAMERA *cam, int layer)
{
    int k, r;
    w->unseen = 2;
    for (k = 0; k < w->nVisible; k++) {
        WATERLOD *l = &w->lods[w->visible[k]];
        R3DOBJ *o = l->obj;
        o->flags &= ~4u;
        r = rendObjSeenBy(cam, o, layer);
        if (!l->state || !r) {
            w->unseen = 0;
            l->state = 0;
        }
        o->flags |= 4;
    }
}

/* @ 0x51c080  (0x67, per view) + 0x98 stays 2 only when it was 2 before this view and this view saw nothing */
static void waterView(WATER *w, R3D_CAMERA *cam, int layer)
{
    int before = w->unseen;
    waterViewTest(w, cam, layer);
    w->unseen = before && w->unseen ? 2 : 0;
}

/* @ 0x51c2f0  (0x68) the listed meshes seen this frame, each through the object test and its buffers (0x4575b0),
 * the flag 4 off meanwhile */
static void waterDraw(void)
{
    int i, k;
    for (i = 0; i < s_nWater; i++)
        for (k = 0; k < s_water[i].nVisible; k++) {
            WATERLOD *l = &s_water[i].lods[s_water[i].visible[k]];
            R3DOBJ *o = l->obj;
            int cull = 0;
            if (!o)
                continue;
            o->flags &= ~4u;
            if (!l->state)
                rendObjDrawCulled(o, &cull);
            o->flags |= 4;
        }
}

/* not in the original (src\modern\reflect.c): the mean height of the drawn wave grids (the planar reflection's
 * plane); 0 without a sea */
int waterMeanLevel(float *y)
{
    double sum = 0.0;
    int i, k, n = 0;
    for (i = 0; i < s_nWater; i++) {
        const WATER *w = &s_water[i];
        if (!w->ready || !w->cur)
            continue;
        for (k = 0; k < w->nGrid; k++)
            sum += w->cur[k].y;
        n += w->nGrid;
    }
    if (!n)
        return 0;
    *y = (float)(sum / n);
    return 1;
}

/* not in the original (src\modern\reflect.c): the plane of the water a view mirrors. The game's levels have one
 * sea (all its records within LEVEL_TOL of each other): the wave grids' mean height, as waterMeanLevel. A level
 * with water at several heights (a mod's converted PS2 level: a sea and puddles up the hills) mirrors about the
 * record nearest to the eye in x, z (one below the eye first); only the records at that height take the water
 * pass then (waterIsSea), the others keep the original's look. */
#define LEVEL_TOL 0.3f
#define LEVEL_MAX 64
static float s_recLevel[LEVEL_MAX];
static int s_mixed;
static float s_plane;

int waterLevelNear(const float *eye, float *y)
{
    float lo = 1e30f, hi = -1e30f, best = 1e30f;
    int i, k, n = s_nWater < LEVEL_MAX ? s_nWater : LEVEL_MAX, found = -1, below;
    s_mixed = 0;
    if (!waterMeanLevel(y))
        return 0;
    for (i = 0; i < n; i++) {
        const WATER *w = &s_water[i];
        double sum = 0.0;
        if (!w->ready || !w->cur || !w->nGrid) {
            s_recLevel[i] = 1e30f;
            continue;
        }
        for (k = 0; k < w->nGrid; k++)
            sum += w->cur[k].y;
        s_recLevel[i] = (float)(sum / w->nGrid);
        if (s_recLevel[i] < lo)
            lo = s_recLevel[i];
        if (s_recLevel[i] > hi)
            hi = s_recLevel[i];
    }
    if (!eye || hi - lo <= LEVEL_TOL || s_nWater > LEVEL_MAX || gsGetTrack() < 10)
        return 1;                   /* one sea, or one of the game's ten tracks (their waterfalls are records too):
                                     * the mean, as before */
    for (below = 1; below >= 0 && found < 0; below--)
        for (i = 0; i < n; i++) {
            const WATER *w = &s_water[i];
            if (s_recLevel[i] > 1e29f || (below && s_recLevel[i] > eye[1]))
                continue;
            for (k = 0; k < w->nGrid; k++) {
                float dx = w->cur[k].x - eye[0], dz = w->cur[k].z - eye[2], d = dx * dx + dz * dz;
                if (d < best)
                    best = d, found = i;
            }
        }
    if (found < 0)
        return 1;
    s_mixed = 1;
    s_plane = *y = s_recLevel[found];
    return 1;
}

/* not in the original: one of the sea's meshes (drv3d.c's water pass) */
int waterIsSea(const R3DOBJ *o)
{
    int i, k;
    for (i = 0; i < s_nWater; i++)
        for (k = 0; k < s_water[i].nLods; k++)
            if (s_water[i].lods[k].obj == o) {
                if (s_mixed && i < LEVEL_MAX && fabsf(s_recLevel[i] - s_plane) > LEVEL_TOL)
                    return 0;       /* (another height than the mirrored plane: the original's look) */
                return s_water[i].foamRate == 0.0f ? 2 : 1;    /* (2: standing water, slider foamSpeed 0) */
            }
    return 0;
}

/* not in the original: the sea's meshes in a reflection's camera pass (the cube of Reflections=realtime) */
void waterDrawSea(void)
{
    waterDraw();
}

/* a mesh vertex in the world: as it is with mesh flag 0x10, else through the world matrix (as collide.c faceWorld) */
static void faceVertex(const R3DOBJ *o, int i, float *out)
{
    const float *v = o->verts[i], *m = o->world;
    int j;
    if (o->flags & 0x10) {
        out[0] = v[0], out[1] = v[1], out[2] = v[2];
        return;
    }
    for (j = 0; j < 3; j++)
        out[j] = m[j] * v[0] + m[4 + j] * v[1] + m[8 + j] * v[2] + m[12 + j];
}

/* ---- the water level under a point ---- */

/* @ 0x5352a0 (fOnlyWater)  the water under / over p: a ray from p + (0, 10.000001, 0) down 20; depth = p.y - the
 * hit's y (negative: p is under the surface).
 * The original: every frame 0x51c3c0 lists the scene ids of every water record's current meshes (+ 0x50 / + 0x54,
 * 0x51c600) and of the stream / pool meshes (0x523580); here the meshes enter the level ray (0x51c370(1): their
 * flag 0x200000 off), the grid's candidates along the segment (0x453660) are kept to those meshes (0x51c590), the
 * candidates' face normals are made again from the vertices as the waves left them ((v1 - v0) x (v2 - v1),
 * 0x535520), and the level ray 0x455890 (20 long, flags 4: front faces only, the nearest crossing) gives the hit.
 * Here the same meshes' faces are walked directly (no grid): the face's plane at p's x / z, front faces only,
 * the highest crossing inside the ray counts, a later face at the same height replacing an earlier one. */
static float s_rayNormal[3] = {0.0f, 1.0f, 0.0f};      /* the normal of the last ray's hit (0x5352a0's 4th argument) */

static void waterRayObj(const R3DOBJ *o, const float *p, float top, float bottom, float *best, int *found)
{
    int f, c;
    if (!o || !o->verts)
        return;
    for (f = 0; f < o->nFaces; f++) {
        const R3DFACE *fc = &o->faces[f];
        float v0[3], v1[3], v2[3], a[3], b[3], n[3], nl, hy;
        int in = 0;
        if (fc->n < 3)
            continue;
        faceVertex(o, fc->idx[0], v0);
        faceVertex(o, fc->idx[1], v2);
        /* (the rebuild's order: p inside the face, its fan seen from above, first - the cheap test) */
        for (c = 2; c < fc->n && !in; c++) {
            float d, u, v;
            memcpy(v1, v2, sizeof(v1));
            faceVertex(o, fc->idx[c], v2);
            d = (v1[0] - v0[0]) * (v2[2] - v0[2]) - (v2[0] - v0[0]) * (v1[2] - v0[2]);
            if (fabsf(d) < 1e-12f)
                continue;
            u = ((p[0] - v0[0]) * (v2[2] - v0[2]) - (v2[0] - v0[0]) * (p[2] - v0[2])) / d;
            v = ((v1[0] - v0[0]) * (p[2] - v0[2]) - (p[0] - v0[0]) * (v1[2] - v0[2])) / d;
            in = u >= 0.0f && v >= 0.0f && u + v <= 1.0f;
        }
        if (!in)
            continue;
        faceVertex(o, fc->idx[1], v1);
        faceVertex(o, fc->idx[2], v2);
        /* 0x535520: the face's normal again from its first three vertices as they are now: (v1 - v0) x (v2 - v1)
         * (0x4507a0), normalised (0x40cd00) */
        a[0] = v1[0] - v0[0], a[1] = v1[1] - v0[1], a[2] = v1[2] - v0[2];
        b[0] = v2[0] - v1[0], b[1] = v2[1] - v1[1], b[2] = v2[2] - v1[2];
        n[0] = b[2] * a[1] - a[2] * b[1];
        n[1] = a[2] * b[0] - a[0] * b[2];
        n[2] = a[0] * b[1] - b[0] * a[1];
        nl = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (nl < 1e-12f)
            continue;
        n[0] /= nl, n[1] /= nl, n[2] /= nl;
        if (-n[1] > -1e-06f)                /* 0x455af0: front faces only (the ray goes down: n . dir = -n.y) */
            continue;
        /* the plane through v0 at p's x / z */
        hy = v0[1] - (n[0] * (p[0] - v0[0]) + n[2] * (p[2] - v0[2])) / n[1];
        if (hy > top || hy < bottom)
            continue;
        if (!*found || hy >= *best) {       /* the nearest crossing; a later face at the same place replaces it */
            memcpy(s_rayNormal, n, sizeof(n));      /* 0x455480: the hit face's normal */
            *best = hy;
        }
        *found = 1;
    }
}

static int streamWaterCount(void);
static const R3DOBJ *streamWaterObj(int i);

static int waterRay(const float *p, float *y, float *depth)
{
    float top = p[1] + 10.000001f, bottom = top - 20.0f, best = 0.0f;
    int i, k, found = 0;
    if (snowFrozen())                   /* (modern Snow: ice, not water - no spray, no wake, no drag; the ice carries
                                         * the cars through the collision queries, snow.c) */
        return 0;
    for (i = 0; i < s_nWater; i++) {
        const WATER *w = &s_water[i];
        for (k = 0; k < w->nVisible; k++)
            waterRayObj(w->lods[w->visible[k]].obj, p, top, bottom, &best, &found);
    }
    /* 0x51c3c0: the list also holds the streams' meshes whose kind counts as water (0x523580: stream, pool) */
    for (i = 0; i < streamWaterCount(); i++)
        waterRayObj(streamWaterObj(i), p, top, bottom, &best, &found);
    if (!found)
        return 0;
    if (y)
        *y = best;
    if (depth)
        *depth = p[1] - best;
    return 1;
}

/* @ 0x5352a0 for the callers outside this file (the cars' water records 0x531f60) */
int waterLevel(const float *p, float *y, float *depth)
{
    return waterRay(p, y, depth);
}

/* @ 0x5352a0 with its 4th argument: also the water face's normal at the hit (0x455480: the one 0x535520 made) */
int waterLevelN(const float *p, float *y, float *depth, float *normal)
{
    int r = waterRay(p, y, depth);
    if (r && normal)
        memcpy(normal, s_rayNormal, sizeof(s_rayNormal));
    return r;
}

/* @ 0x535240  1 when p is under water (more than 1e-6 below the surface found by 0x5352a0); *h = p.y - the
 * water's y, 0 without water */
int waterUnder(const float *p, float *h)
{
    float d;
    if (!waterRay(p, NULL, &d)) {
        if (h)
            *h = 0.0f;
        return 0;
    }
    if (h)
        *h = d;
    return d < -1e-06f;
}

/* ---- the water's sound ---- */

static int s_seaHeard = -1;         /* rebuild only (the log) */

/* @ 0x523160  the record's sound block: a channel of the SNCH (none without it) and the x / z of the coast
 * outline's vertices (record + 0x80 / + 0x7c, from the vertices + 0x6c) */
static int waterSoundCreate(WATER *w, MODOBJ *snch)
{
    WSOUND *s = (WSOUND *)memCalloc(1, sizeof(WSOUND));
    int i;
    w->snd = s;
    if (!s)
        return 1;
    s->chan = snch ? sndChannelCreate(snch) : NULL;
    sndChannelSetAmbient(s->chan, 1);   /* (modern Lua rc.levelAmbient: the sea is the level's ambience) */
    s->n = w->nCoast;
    s->pt = (float (*)[2])memCalloc((size_t)s->n, 8);
    if (!s->pt) {
        memFree(s);
        w->snd = NULL;
        return 1;
    }
    for (i = 0; i < s->n; i++) {
        s->pt[i][0] = w->cur[w->coast[i]].x;
        s->pt[i][1] = w->cur[w->coast[i]].z;
    }
    return 1;
}

/* @ 0x523040  GMP_INIT_MAP's last step: the last water record gets the sound of the database's SNCH `water` */
static int waterSoundInit(void)
{
    s_seaHeard = -1;
    if (s_water && s_nWater > 0) {
        WATER *w = &s_water[s_nWater - 1];
        waterSoundCreate(w, modFindName(modGetDBRoot(), "water", MOD_SNCH, 0));
        logLevel(5, "WATER: sound of %s: channel %s / %s, %i coast point(s)\n", w->name,     /* (rebuild only) */
                 w->snd && w->snd->chan ? sndChannelName(w->snd->chan) : "none",
                 w->snd && w->snd->chan ? sndChannelSoundName(w->snd->chan, 0) : "-", w->snd ? w->snd->n : 0);
    }
    return 1;
}

/* @ 0x5230a0 -> 0x523250 */
static void waterSoundFree(void)
{
    WSOUND *s;
    if (!s_water || s_nWater <= 0 || !(s = s_water[s_nWater - 1].snd))
        return;
    memFree(s->pt);
    if (s->chan) {
        sndChannelDestroy(s->chan);
        s->chan = NULL;
    }
    memFree(s);
    s_water[s_nWater - 1].snd = NULL;
}

/* @ 0x5232b0  the channel's place: over (or under) water the listener's own place, its height not above the
 * surface; else the coast point nearest to the listener in x / z at the settings' level; then sound 0 */
static void waterSoundPlace(WATER *w, const float *eye, int overWater, float level)
{
    WSOUND *s = w->snd;
    float pos[3];
    if (!s || !s->chan)
        return;
    if (!overWater) {
        float dx = eye[0] - s->pt[0][0], dz = eye[2] - s->pt[0][1], best = dx * dx + dz * dz, d;
        int i, k = 0;
        for (i = 1; i < s->n; i++) {
            dx = eye[0] - s->pt[i][0];
            dz = eye[2] - s->pt[i][1];
            d = dx * dx + dz * dz;
            if (d < best) {
                k = i;
                best = d;
            }
        }
        pos[0] = s->pt[k][0];
        pos[1] = w->set[WS_OFFSET];             /* (record + 0x40) + 0x74 */
        pos[2] = s->pt[k][1];
    } else {
        pos[0] = eye[0];
        pos[1] = level <= eye[1] ? level : eye[1];
        pos[2] = eye[2];
    }
    sndChannelSetPos(s->chan, pos, NULL, NULL);
    sndChannelPlay(s->chan, 0);
    if (sndChannelHeard(s->chan) != s_seaHeard) {       /* (rebuild only: the log) */
        s_seaHeard = sndChannelHeard(s->chan);
        logLevel(5, "WATER: the sea's sound %s: source %s at %.2f %.2f %.2f, listener %.2f %.2f %.2f\n",
                 s_seaHeard ? "starts to be heard" : "is out of hearing",
                 overWater ? "at the listener (over water)" : "on the coast", pos[0], pos[1], pos[2], eye[0], eye[1],
                 eye[2]);
    }
}

/* @ 0x5230d0  every frame: view 0's camera against the water (0x5352a0), then the last record's sound */
static void waterSoundFrame(void)
{
    R3D_CAMERA *c;
    float eye[3], level = 0.0f;
    int over;
    if (!s_water || s_nWater <= 0 || viewCount() <= 0 || !(c = viewGet(0)) || snowFrozen())
        return;
    mtxGetPos(c->world, eye);
    over = waterRay(eye, &level, NULL);
    waterSoundPlace(&s_water[s_nWater - 1], eye, over, level);
}

/* ---- the coast strips: the foam along the shore (0x51c6b0 .. 0x51d1c6) ----
 * The environment's objects whose name holds "coast" (beach_1: coast1 .. coast7): strips of two layers, the base
 * `coast_base` (slot 0) and an alpha mask (slot 0x1000), drawn by the pass 0x464980 (drv3d.c). They leave the static
 * pass like the water (flags |= 0x200004), are blended (draw |= 3) and lifted by 0.002; the vertices at the
 * base layer's smallest / largest u are transparent for good. On beach_1 u runs along the strip and v (1 .. 2)
 * across it, the v = 2 side being the lower, seaward one (database `coast1`), so those are the 3 or 4 vertices at
 * the strip's two ends; across the strip only the mask fades it. Every frame (0x51c800, lvlmath.c) the other
 * vertices take their alpha from the sea's second wave at the vertex and the base layer's v coordinates decrease
 * by ScrollVel dt: the base texture slides across the strip towards its v = 2 side at a constant speed, whatever
 * the wave does, under the mask that stays; positions are never written. Settings: the sliders `WaterLOD_Coast`.
 * The pass's environment map (0x464980 pass 1, drv3d.c) needs object flag 0x40000000, which no level's coast mesh
 * has (no MESH flag 0x20000 and no GRE1 / GRE2 tag in any database; the water code sets none), so no pass
 * reads the vertex normals made here, as in the original. */

#define COAST_MAX 16

static COAST s_coast[COAST_MAX];    /* 0x14efa50 */
static int s_nCoast;                /* 0x14efd10 */
static COASTSET s_coastSet;         /* 0x14efd14 */

/* Video / VIDEO_WaterCoast (0x51cae3). 0x4acec0 sets the variable from Video / RenderQual (on for 1 and 2;
 * menuoptvideo.c gmrVideoQuality, run at the start). Rebuild only: should it still be missing it is taken from
 * RenderQual here (the original's default 2 without it), as lmtint.c does. In the original a missing variable
 * counts as off. */
static int coastEnabled(void)
{
    int v = 0, q = 0;
    if (cfgGetInt("Video", "VIDEO_WaterCoast", &v))
        return v != 0;
    return cfgGetInt("Video", "RenderQual", &q) ? q >= 1 : 1;
}

/* @ 0x51d060  the sliders (a missing key leaves the value) */
static void coastLoadSettings(void)
{
    int v = 0;
    if (setGetInt("WaterLOD_Coast", "HeightOn", &v))
        s_coastSet.heightOn = (float)(((double)(unsigned)v - 100.0) * (double)0.01f);
    if (setGetInt("WaterLOD_Coast", "HeightOff", &v))
        s_coastSet.heightOff = (float)(((double)(unsigned)v - 100.0) * (double)0.01f);
    if (setGetInt("WaterLOD_Coast", "ScrollVel", &v))
        s_coastSet.scrollVel = (float)((double)(unsigned)v * (double)0.01f);
    if (setGetInt("WaterLOD_Coast", "AlphaMin", &v))
        s_coastSet.alphaMin = (float)((double)(unsigned)v * (double)0.003921569f);
    if (setGetInt("WaterLOD_Coast", "AlphaMax", &v))
        s_coastSet.alphaMax = (float)((double)(unsigned)v * (double)0.003921569f);
    if (setGetInt("WaterLOD_Coast", "ActiveRad", &v))
        s_coastSet.activeRad = (float)(unsigned)v;
}

/* @ 0x51cfd0  the water record a strip follows: the one named "more1" (0x575310), else the first; none without
 * water */
static WATER *coastWater(void)
{
    int i;
    if (s_nWater <= 0)
        return NULL;
    for (i = 0; i < s_nWater; i++)
        if (!strcmp(s_water[i].name, "more1"))
            return &s_water[i];
    return &s_water[0];
}

/* @ 0x51cb80  a strip's record: the mesh is the object's deepest first child; every face must have two layers, one
 * in slot 0 (the base) and one in slot 0x1000 (the alpha); the two layers' texture coordinates must be two separate
 * runs of the object's array (the errors are only logged). 0: no water record, or a face without two layers (the
 * level's load fails then, as in the original) */
static int coastPrepare(COAST *c, R3DOBJ *o)
{
    int minB = 0x7fffffff, minA = 0x7fffffff, maxB = (int)0x80000000u, maxA = (int)0x80000000u, f, l, k, i;
    while (o->child)
        o = o->child;
    c->active = 1;
    c->obj = o;
    c->water = coastWater();
    if (!c->water) {
        logErr("wlodCoast: no water record for %s", o->name);    /* (rebuild only) */
        return 0;
    }
    o->flags |= 0x200004;
    o->draw |= 3;
    o->unk304 = -1;
    objAllocVertNormals(o, NULL);
    objSumVertNormals(o, NULL);
    c->alphaFirst = c->baseFirst = c->alphaCount = c->baseCount = 0;
    for (f = 0; f < o->nFaces; f++) {
        const R3DFACE *fc = &o->faces[f];
        int nBase = 0, nAlpha = 0;
        if (fc->nLayers != 2) {
            logErr("wlodCoast: %s face %i has %i layer(s)", o->name, f, fc->nLayers);    /* (rebuild only) */
            return 0;
        }
        for (l = 0; l < fc->nLayers; l++) {
            if (fc->slot[l] == 0) {
                nBase++;
                for (k = 0; k < fc->n; k++) {
                    int ui = fc->uv[fc->nAll * k + l];
                    if (ui < minB)
                        minB = ui;
                    if (ui > maxB)
                        maxB = ui;
                }
            } else if (fc->slot[l] == 0x1000) {
                nAlpha++;
                for (k = 0; k < fc->n; k++) {
                    int ui = fc->uv[fc->nAll * k + l];
                    if (ui < minA)
                        minA = ui;
                    if (ui > maxA)
                        maxA = ui;
                }
            } else {
                logErr("ERROR: _wlodCoastPrepareObject() : object \"%s\" contain unknown material texture "
                       "(infoType = %d)\n", o->name, fc->slot[l]);
            }
        }
        if (nBase != 1)
            logErr("ERROR: _wlodCoastPrepareObject() : object \"%s\" contain invalid number of BASE textures (%d)\n",
                   o->name, nBase);
        if (nAlpha != 1)                /* (sic: the original prints the base count here too) */
            logErr("ERROR: _wlodCoastPrepareObject() : object \"%s\" contain invalid number of ALPHA textures (%d)\n",
                   o->name, nBase);
    }
    if (o->nFaces > 0) {
        if ((minA >= minB && minA <= maxB) || (maxA >= minB && maxA <= maxB))
            logErr("ERROR: _wlodCoastPrepareObject() : object \"%s\" has non-sorted UV's array\n", o->name);
        if ((minB >= minA && minB <= maxA) || (maxB >= minA && maxB <= maxA))
            logErr("ERROR: _wlodCoastPrepareObject() : object \"%s\" has non-sorted UV's array\n", o->name);
    }
    c->baseFirst = minB;                /* (unsigned: an object without faces wraps as the original's registers) */
    c->baseCount = (int)((unsigned)maxB - (unsigned)minB + 1u);
    c->alphaFirst = minA;
    c->alphaCount = (int)((unsigned)maxA - (unsigned)minA + 1u);
    if (c->alphaCount + c->baseCount != o->nUVs)
        logErr("Need To Delete unused uv-coordinates from watercoast (%s)", o->name);
    for (i = 0; i < o->nVerts; i++)
        o->verts[i][1] = o->verts[i][1] + 0.002f;
    c->edge = (int *)memCalloc((size_t)o->nVerts, 4);
    if (!c->edge || !o->vcolor || !o->uvs) {        /* (rebuild's guard) */
        logErr("wlodCoast: %s has no room for the edge flags, or no colours / texture coordinates", o->name);
        return 0;
    }
    c->uMin = 2e6f;
    c->uMax = -2e6f;
    for (i = minB; i <= maxB; i++) {
        float u = o->uvs[i][0];
        if (u < c->uMin)
            c->uMin = u;
        if (u > c->uMax)
            c->uMax = u;
    }
    for (f = 0; f < o->nFaces; f++) {
        const R3DFACE *fc = &o->faces[f];
        for (l = 0; l < fc->nLayers; l++) {
            if (fc->slot[l] != 0)
                continue;
            for (k = 0; k < fc->n; k++) {
                float u = o->uvs[fc->uv[fc->nAll * k + l]][0];
                if ((double)u < (double)c->uMin + (double)1e-06f || (double)u > (double)c->uMax - (double)1e-06f) {
                    c->edge[fc->idx[k]] = 1;
                    o->vcolor[fc->idx[k]] = 0xffffff;
                }
            }
        }
    }
    rendObjMark(o, 0xffffffffu);
    if (o->nFaces > 0) {                /* (rebuild only: the log; which uv set the base layer is, see drv3d.c
                                         * passBasAlp: stage 0 = the base texture with set 0, stage 1 = the mask
                                         * with set 1 whatever the layers' order) */
        int nEdge = 0;
        for (i = 0; i < o->nVerts; i++)
            nEdge += c->edge[i] != 0;
        logLevel(5, "water coast: %s: face layers' slots 0x%x, 0x%x; base uv %i..%i, alpha uv %i..%i; u %.3f .. "
                 "%.3f; %i of %i vertices at the smallest / largest u; y %.3f .. %.3f\n", o->name, o->faces[0].slot[0],
                 o->faces[0].slot[1], minB, maxB, minA, maxA, c->uMin, c->uMax, nEdge, o->nVerts, o->bbox[1],
                 o->bbox[4]);
    }
    return 1;
}

/* @ 0x51cac0  the environment's objects whose name holds "coast" (0x57515c), at most 16 (more: none at all and
 * the load fails); with Video / VIDEO_WaterCoast off they are hidden instead (flags 0x200004 on the tree) */
static int coastScan(R3DOBJ *o, void *param)
{
    if (!strstr(o->name, "coast"))
        return objForAllChild(o, coastScan, param);
    if (!coastEnabled()) {
        objOrFlags(o, 0x200004);
        return 1;
    }
    if (s_nCoast >= COAST_MAX || !coastPrepare(&s_coast[s_nCoast], o)) {
        s_nCoast = 0;
        return 0;
    }
    s_nCoast++;
    return 1;
}

/* @ 0x51c6b0  GMP_INIT_MAP's "Process waterCoast..." step, after the water records. (0x47b0a0("coast", 0, 0), the
 * debug variable, is not registered.) */
static int coastInitMap(void)
{
    s_nCoast = 0;
    if (!g_scene || !g_scene->env)      /* (the rebuild's guard, as waterInitMap) */
        return 1;
    if (!objForAllChild(g_scene->env, coastScan, NULL))
        return 0;
    coastLoadSettings();
    if (s_nCoast)                       /* (rebuild only: the log) */
        logLevel(5, "water coast: %i strip(s), ScrollVel %.2f, HeightOn %.2f, alpha %.2f .. %.2f\n", s_nCoast,
                 s_coastSet.scrollVel, s_coastSet.heightOn, s_coastSet.alphaMin, s_coastSet.alphaMax);
    return 1;
}

/* @ 0x51c700  GMP_TERM_MAP */
static void coastTermMap(void)
{
    int i;
    for (i = 0; i < s_nCoast; i++) {
        memFree(s_coast[i].edge);
        s_coast[i].edge = NULL;
    }
    s_nCoast = 0;
}

/* @ 0x51c750  every frame: the strips' alpha and scroll (0x51c800) */
static void coastTick(float dt)
{
    int i;
    for (i = 0; i < s_nCoast; i++) {
        const WATER *w = (const WATER *)s_coast[i].water;
        if (w)                          /* (always set for a counted record) */
            coastUpdate(&s_coast[i], w->set, w->time, &s_coastSet, dt);
    }
    /* (rebuild only: the log, about every 0.5 s of the first strip's water clock: the strips' alpha range and,
     * for one inner vertex per strip, how far the sea's surface is above the strip there) */
    if (s_nCoast && s_coast[0].water) {
        static int s_logStep = -1;
        const WATER *w0 = (const WATER *)s_coast[0].water;
        int step = (int)(w0->time * 2.0f);
        if (step != s_logStep) {
            s_logStep = step;
            for (i = 0; i < s_nCoast; i++) {
                const COAST *c = &s_coast[i];
                const R3DOBJ *o = c->obj;
                int k, lo = 255, hi = 0, mid = -1;
                float p[3], y = 0.0f;
                for (k = 0; k < o->nVerts; k++) {
                    int a = (int)((unsigned)o->vcolor[k] >> 24);
                    if (c->edge[k])
                        continue;
                    if (mid < 0)
                        mid = k;
                    if (a < lo)
                        lo = a;
                    if (a > hi)
                        hi = a;
                }
                if (mid < 0)
                    continue;
                faceVertex(o, mid, p);
                if (waterRay(p, &y, NULL))
                    logLevel(6, "water coast: t %.2f %s%s: alpha %i .. %i; vertex %i at y %.3f, the sea there %.3f "
                             "(%+.3f)\n", w0->time, o->name, c->culled ? " (out of sight)" : "", lo, hi, mid, p[1],
                             y, y - p[1]);
                else
                    logLevel(6, "water coast: t %.2f %s%s: alpha %i .. %i; vertex %i at y %.3f, no sea over it\n",
                             w0->time, o->name, c->culled ? " (out of sight)" : "", lo, hi, mid, p[1]);
            }
        }
    }
}

/* @ 0x51c790  0x68: the strips drawn by themselves (flag 4 keeps them out of the scene's pass): the visibility
 * test's result stays in the record for the next update */
static void coastDraw(void)
{
    int i, cull;
    for (i = 0; i < s_nCoast; i++) {
        COAST *c = &s_coast[i];
        R3DOBJ *o = c->obj;
        if (!c->active)
            continue;
        o->flags &= ~4u;
        cull = 0;
        c->culled = rendObjCull(o, &cull);
        if (!c->culled)
            rendObjDrawCulled(o, &cull);
        o->flags |= 4;
    }
}

/* ---- the streams: running water (0x5233e0 .. 0x523c6e) ----
 * The environment's objects whose name holds an entry of the table 0x575a68 (lvlmath.c g_streamKind): "stream",
 * "wtr_fall" (the waterfall's sheet) or "pool"; at most 8. Like the sea and the coast strips they leave the static
 * pass (flags |= 0x200004) and are drawn here; the 0x200000 of that is the collision's `NC` flag (0x453580), which
 * is why the cars drive through them. They are blended (draw = draw & ~0x100 | 3: the vertex colours count, not the
 * object's colour), every vertex white with the kind's alpha (0x78 / 0x8c / 0x6e) and the outline's vertices
 * (0x525ea0) fully transparent, so the sheet fades out towards its edges. Every frame (0x5235f0, lvlmath.c) the
 * texture coordinates of a mesh seen by a view run along v (stream, wtr_fall) or circle (pool). A wtr_fall has a
 * channel of the database's SNCH `water_fall`, placed at the middle of the mesh's box at its lowest height. The
 * stream and pool meshes are in the water collision list (0x523580 -> 0x51c3c0): they count as water for the water
 * level under a point (0x5352a0), so for the cars' water records and the race camera. Settings: the sliders
 * `WaterLOD_Stream`; Video / VIDEO_Stream 0 stops the animation.
 * Not rebuilt: the noise variant of the texture motion (no kind uses it). (The ambient splashes at the `water_splash_<n>` marks: WSPL, src\game\wspl.c; a car's own water effects are the spray
 * 0x527f90, the wake 0x528e50 and the waterline 0x526190, see research\reimpl\car_effects.md). */

#define STREAM_MAX 16                /* (the original's 8; modern: 16, the converted PS2 ALASKA has 11) */

static STREAM s_stream[STREAM_MAX]; /* 0x165b318 */
static int s_nStream;               /* 0x165b438 */
static STREAMSET s_streamSet;       /* 0x165b43c */

/* @ 0x523b80  the sliders (a missing key leaves the value) */
static void streamLoadSettings(void)
{
    int v = 0;
    if (setGetInt("WaterLOD_Stream", "ScrollVel", &v))
        s_streamSet.scrollVel = (float)((double)(unsigned)v * (double)0.01f);
    if (setGetInt("WaterLOD_Stream", "Noise", &v))
        s_streamSet.noise = (float)((double)(unsigned)v * (double)0.004f);
    if (setGetInt("WaterLOD_Stream", "PoolNoiseLen", &v))
        s_streamSet.poolLen = (float)((double)(unsigned)v * (double)0.002f);
    if (setGetInt("WaterLOD_Stream", "PoolNoiseFreq", &v))
        s_streamSet.poolFreq = (float)((double)(unsigned)v * (double)0.01f);
}

/* @ 0x523980  a stream's record: the mesh is the object's deepest first child. 0: no memory, or the mesh has no
 * outline loop (the level's load fails then, as in the original) */
static int streamPrepare(STREAM *s, R3DOBJ *o, int kind)
{
    const STREAMKIND *k = &g_streamKind[kind];
    int i;
    while (o->child)
        o = o->child;
    s->obj = o;
    s->kind = kind;
    s->time = 0.0f;
    o->flags |= 0x200004;
    o->draw = (o->draw & ~0x100u) | 3;
    if (!o->vcolor) {                               /* (rebuild's guard) */
        logErr("wlodStream: %s has no vertex colours", o->name);
        return 0;
    }
    for (i = 0; i < o->nVerts; i++)
        o->vcolor[i] = (int)((unsigned)(k->alpha & 0xff) << 24 | 0xffffffu);
    s->nEdge = o->nVerts + 1;
    s->edge = (int *)memCalloc((size_t)o->nVerts + 1, 4);
    if (!s->edge)
        return 0;
    s->nEdge = objOutline(o, s->edge);
    if (s->nEdge < 1) {
        logErr("wlodStream: %s has no outline loop", o->name);      /* (rebuild only) */
        return 0;
    }
    if (k->edge)
        for (i = 0; i < s->nEdge; i++)
            o->vcolor[s->edge[i]] = 0xffffff;
    if (!k->move) {
        s->noise = NULL;
        s->nOrig = 0;
        s->orig = NULL;
    } else {
        /* (a noise kind makes its random generator here, 0x49db40(0, 0x100) / 0x49d970: not rebuilt, none has it) */
        s->nOrig = o->nUVs;
        s->orig = (float (*)[2])memCalloc((size_t)o->nUVs, 8);
        if (!s->orig)
            return 0;
        if (o->uvs)
            memcpy(s->orig, o->uvs, (size_t)o->nUVs * 8);
    }
    if (!o->vnormals)
        objAllocVertNormals(o, NULL);
    objSumVertNormals(o, NULL);
    rendObjMark(o, 0xffffffffu);
    if (o->nUVs != o->nVerts)                       /* (the coast's message, 0x575164) */
        logErr("Need To Delete unused uv-coordinates from watercoast (%s)", o->name);
    if (k->sound) {
        MODOBJ *snch = modFindName(modGetDBRoot(), "water_fall", MOD_SNCH, 0);
        if (snch)
            s->chan = sndChannelCreate(snch);
        sndChannelSetAmbient(s->chan, 1);   /* (modern Lua rc.levelAmbient: the stream's sound) */
    }
    return 1;
}

/* @ 0x5238d0  the environment's objects whose name holds a kind's name (the first kind of the table that fits);
 * the others' children are tried. More than 8, or a record that cannot be made: none at all and the load fails */
static int streamScan(R3DOBJ *o, void *param)
{
    int kind;
    for (kind = 0; kind < STREAM_KINDS; kind++)
        if (strstr(o->name, g_streamKind[kind].name))
            break;
    if (kind >= STREAM_KINDS)
        return objForAllChild(o, streamScan, param);
    if (s_nStream >= STREAM_MAX || !streamPrepare(&s_stream[s_nStream], o, kind)) {
        s_nStream = 0;                  /* (the records made so far keep their buffers, as in the original) */
        return 0;
    }
    s_nStream++;
    return 1;
}

/* @ 0x5233e0  GMP_INIT_MAP's "Process waterStream..." step, before the water records. (0x47b0a0("Stream", 0, 0),
 * the debug variable, is not registered.) */
static int streamInitMap(void)
{
    int i;
    s_nStream = 0;
    memset(s_stream, 0, sizeof(s_stream));          /* (rebuild only: the records start clean) */
    if (!g_scene || !g_scene->env)                  /* (the rebuild's guard, as waterInitMap) */
        return 1;
    if (!objForAllChild(g_scene->env, streamScan, NULL))
        return 0;
    streamLoadSettings();
    for (i = 0; i < s_nStream; i++)                 /* (rebuild only: the log) */
        logLevel(5, "water stream: %s (%s): %i vertices, %i on the outline, alpha %i%s\n", s_stream[i].obj->name,
                 g_streamKind[s_stream[i].kind].name, s_stream[i].obj->nVerts, s_stream[i].nEdge,
                 g_streamKind[s_stream[i].kind].alpha, s_stream[i].chan ? ", sound water_fall" : "");
    if (s_nStream)
        logLevel(5, "water stream: %i mesh(es), ScrollVel %.2f, PoolNoiseLen %.3f, PoolNoiseFreq %.2f\n", s_nStream,
                 s_streamSet.scrollVel, s_streamSet.poolLen, s_streamSet.poolFreq);
    return 1;
}

/* @ 0x523430  GMP_TERM_MAP */
static void streamTermMap(void)
{
    int i;
    for (i = 0; i < s_nStream; i++) {
        STREAM *s = &s_stream[i];
        memFree(s->edge);
        s->edge = NULL;
        s->nEdge = 0;
        s->noise = NULL;                /* (0x49dc00 frees a noise kind's generator) */
        memFree(s->orig);
        s->orig = NULL;
        s->nOrig = 0;
        if (s->chan) {
            sndChannelDestroy((SNDCHAN *)s->chan);
            s->chan = NULL;
        }
    }
    s_nStream = 0;
}

/* @ 0x523830  1 when a view's camera sees the mesh (0x457650 with the camera's own frustum and layer, flag 4 off
 * for the test). Interim: the layer is the view's index (the original reads camera + 0x23c), as gmscene.c */
static int streamSeen(const STREAM *s)
{
    R3DOBJ *o = s->obj;
    int i, r;
    for (i = 0; i < viewCount(); i++) {
        R3D_CAMERA *c = viewGet(i);
        o->flags &= ~4u;
        r = rendObjSeenBy(c, o, i);
        o->flags |= 4;
        if (!r)
            return 1;
    }
    return 0;
}

/* @ 0x5234c0  every frame (not with Video / VIDEO_Stream 0): the streams' texture motion (0x5235f0), and for a
 * mesh in sight its sound at the middle of its box, at the box's lowest height */
static void streamTick(float dt)
{
    int i, v = 0;
    if ((cfgGetInt("Video", "VIDEO_Stream", &v) && !v) || snowFrozen())    /* (modern Snow: the streams frozen) */
        return;
    for (i = 0; i < s_nStream; i++) {
        STREAM *s = &s_stream[i];
        const R3DOBJ *o = s->obj;
        float pos[3];
        if (!streamUpdate(s, &s_streamSet, dt, streamSeen(s)) || !s->chan)
            continue;
        pos[0] = (o->bbox[3] + o->bbox[0]) * 0.5f;
        pos[1] = o->bbox[1];
        pos[2] = (o->bbox[5] + o->bbox[2]) * 0.5f;
        sndChannelSetPos((SNDCHAN *)s->chan, pos, NULL, NULL);
        sndChannelPlay((SNDCHAN *)s->chan, 0);
    }
}

/* @ 0x523520  0x68: the streams drawn by themselves (flag 4 keeps them out of the scene's pass) */
static void streamDraw(void)
{
    int i, cull;
    for (i = 0; i < s_nStream; i++) {
        R3DOBJ *o = s_stream[i].obj;
        o->flags &= ~4u;
        cull = 0;
        if (!rendObjCull(o, &cull))
            rendObjDrawCulled(o, &cull);
        o->flags |= 4;
    }
}

/* @ 0x523580  the meshes of the kinds that count as water (the water collision list 0x51c3c0) */
static int streamWaterCount(void)
{
    int i, n = 0;
    for (i = 0; i < s_nStream; i++)
        if (g_streamKind[s_stream[i].kind].water)
            n++;
    return n;
}

static const R3DOBJ *streamWaterObj(int k)
{
    int i;
    for (i = 0; i < s_nStream; i++)
        if (g_streamKind[s_stream[i].kind].water && k-- == 0)
            return s_stream[i].obj;
    return NULL;
}

/* not in the original (modern Snow, src\modern\snow.c): see water.h */
int waterIceList(void (*tri)(void *ctx, const R3DOBJ *o, int face, const float *a, const float *b, const float *c),
                 void *ctx)
{
    int i, k, f, c, n = 0;
    for (i = 0; i < s_nWater; i++) {    /* the seas: their finest levels, flat at the drawn meshes' mean height */
        const WATER *w = &s_water[i];
        double sum = 0.0;
        int cnt = 0;
        float level;
        if (!w->ready)
            return -1;
        for (k = 0; k < w->nVisible; k++) {
            const R3DOBJ *o = w->lods[w->visible[k]].obj;
            float p[3];
            int j;
            for (j = 0; o && o->verts && j < o->nVerts; j++) {
                faceVertex(o, j, p);
                sum += p[1];
                cnt++;
            }
        }
        if (!cnt)
            continue;
        level = (float)(sum / cnt);
        for (k = 0; k < w->nLods; k++) {
            const R3DOBJ *o = w->lods[k].obj;
            if (!o || !o->verts || !o->faces || w->lods[k].finer >= 0)
                continue;
            for (f = 0; f < o->nFaces; f++) {
                const R3DFACE *fc = &o->faces[f];
                float v0[3], v1[3], v2[3];
                if (fc->n < 3)
                    continue;
                faceVertex(o, fc->idx[0], v0);
                faceVertex(o, fc->idx[1], v2);
                v0[1] = v2[1] = level;
                for (c = 2; c < fc->n; c++) {
                    memcpy(v1, v2, sizeof(v1));
                    faceVertex(o, fc->idx[c], v2);
                    v2[1] = level;
                    tri(ctx, o, f, v0, v1, v2);
                    n++;
                }
            }
        }
    }
    for (i = 0; i < streamWaterCount(); i++) {  /* the streams and pools as they lie */
        const R3DOBJ *o = streamWaterObj(i);
        for (f = 0; o && o->verts && o->faces && f < o->nFaces; f++) {
            const R3DFACE *fc = &o->faces[f];
            float v0[3], v1[3], v2[3];
            if (fc->n < 3)
                continue;
            faceVertex(o, fc->idx[0], v0);
            faceVertex(o, fc->idx[1], v2);
            for (c = 2; c < fc->n; c++) {
                memcpy(v1, v2, sizeof(v1));
                faceVertex(o, fc->idx[c], v2);
                tri(ctx, o, f, v0, v1, v2);
                n++;
            }
        }
    }
    return n;
}

/* not in the original (the Godot link): see water.h */
int waterDynMeshes(const R3DOBJ **objs, unsigned char *shown, int max)
{
    int i, k, n = 0;
    for (i = 0; i < s_nWater; i++) {
        const WATER *w = &s_water[i];
        for (k = 0; k < w->nLods && n < max; k++) {
            int v, on = 0;
            if (!w->lods[k].obj)
                continue;
            for (v = 0; v < w->nVisible; v++)
                if (w->visible[v] == k)
                    on = 1;
            objs[n] = w->lods[k].obj;
            shown[n++] = (unsigned char)on;
        }
    }
    for (i = 0; i < s_nCoast && n < max; i++)
        if (s_coast[i].obj) {
            objs[n] = s_coast[i].obj;
            shown[n++] = (unsigned char)(s_coast[i].active != 0);
        }
    for (i = 0; i < s_nStream && n < max; i++)
        if (s_stream[i].obj) {
            objs[n] = s_stream[i].obj;
            shown[n++] = 1;
        }
    return n;
}

/* @ 0x51b7b0  'WTRL' */
static int waterProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
    case GMP_DESTROY:
        return 1;
    case GMP_TIMER_CLASS:           /* the time step (0x4a0e90: the race's clock; interim: the frame's, 0 while the
                                     * gmp is idle as the race's clock stands then) */
        s_dt = gmpIsGMPIdle() ? 0.0f : g_gmp.dt;
        s_time += s_dt;
        return 1;
    case GMP_INIT_MAP: {            /* 0x51b900 ..: streams, water, coast strips, the waterfalls' mist (0x51b995) */
        const GMMAP *map = (const GMMAP *)param;
        return streamInitMap() && waterInitMap() && coastInitMap() &&
               mistInitMap(map ? (map->model ? map->model : map->root) : NULL) && waterSoundInit();
    }
    case GMP_TERM_MAP:
        waterSoundFree();
        coastTermMap();
        streamTermMap();            /* 0x51baf9 */
        mistTermMap();              /* 0x51bafe */
        waterTermMap();
        return 1;
    case 0x8a:                      /* 0x51b7b0 case 0x8a: the whole part only while the gmp is not idle (the sea's
                                     * waves 0x523c70 included: they stand under the pause menu) */
        if (!gmpIsGMPIdle()) {
            waterTick();
            streamTick(s_dt);       /* 0x51bea5 */
            coastTick(s_dt);        /* 0x51beb1 */
            mistTick(s_dt);         /* 0x51bebd */
            waterSoundFrame();
            /* 0x51b7b0 (end of the tick): the cars take their water records (0x4fc4e0 0x27b -> 0x531b90) */
            gmpBroadcastId(GMP_FOURCC('$', 'C', 'A', 'R'), 0x27b, NULL, 0);
        }
        return 1;
    case 0x68:
        mistDraw((R3D_CAMERA *)param);  /* 0x51bf20: the waterfalls' mist (param: the view) */
        streamDraw();               /* 0x51bf26 */
        waterDraw();
        coastDraw();                /* 0x51bf57 */
        return 1;
    case GMP_TIMER:                 /* 0x51b7b0 case 3: after the first 0x8a, not while idle: nothing seen yet */
        if (!gmpIsGMPIdle()) {
            int i;
            for (i = 0; i < s_nWater; i++)
                if (s_water[i].nLods > 0 && s_water[i].ready)
                    waterUnseen(&s_water[i]);   /* 0x51c040 (+ 0x94 = the frame's dt: waterTick) */
        }
        return 1;
    case 0x67:                      /* 0x51b7b0 case 0x67: a view's test of the listed meshes (param: its camera) */
        if (!gmpIsGMPIdle() && param) {
            int i;
            for (i = 0; i < s_nWater; i++)
                if (s_water[i].nLods > 0)
                    waterView(&s_water[i], (R3D_CAMERA *)param, ((GMVIEW *)param)->index);  /* (+ 0x23c) */
        }
        return 1;
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT:
    case GMP_TERM:
    case 0x85:
        return 1;
    }
    return 0;
}

/* game event 0xb: 'WTRL' (priority 0x4f) */
int waterCreateAddress(void)
{
    return gmpCreateAddress(GMP_FOURCC('W', 'T', 'R', 'L'), 0, GMPA_CLASS_TICK, waterProc, NULL, 0x4f) != NULL;
}
