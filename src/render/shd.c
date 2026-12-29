/* shd: the projected light / shadow sources of the scene (0x44c410 - 0x44c750; the names are those of its error
 * strings). A source is a sphere (position, radius) with a colour, a type and, for a shadow, a texture; it is added
 * during the frame's timer step (the car's blob 0x507460, the road car's spots 0x5170c0), reaches the environment
 * meshes marked by the frame's mark (0x44c750) just before the views are drawn, and is dropped after them.
 * The receivers' side is in rend.c (0x45a0a0 / 0x45a170), shdmath.c (0x45a220) and drv3d.c (0x466350).
 * There is no shadow map and no light direction: research\graphics\shadows.md.
 * Interim: the module's two candidate lists (0x452f10(200, 2000) -> 0x713e1c and (300, 2000) -> 0x713e18, the
 * second without a reader) are not objects of their own: the mark uses the list of collide.c (collCandidates).
 * Modern: RcCarsRe.ini [Lighting] Shadows=off adds no type 3 source (shdAddSource). */
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tex.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "frustum.h"
#include "collide.h"
#include "modern.h"
#include "shd.h"

int g_shdCount;                     /* 0x83a154 */
SHDSOURCE g_shdSources[SHD_MAX];    /* 0x83a158 */
TEXTURE *g_shdTexChar;              /* 0x83d3b8 */
TEXTURE *g_shdTexSpot;              /* 0x83d3b0 */
TEXTURE *g_shdTexSpotInv;           /* 0x83d3b4 */
static TEXTURE *s_texChar2;         /* 0x83d3bc `sh_char` again (no reader found) */
static int s_inited;                /* 0x713e24 */
static int s_mapReady;              /* 0x83d3d8 */
static int s_nMeshes;               /* 0x713e20 */

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};   /* 0x55e940 */

/* the texture lookups of 0x44c410; 1 when all are there */
static int findTextures(int report)
{
    int ok = 1;
    if (!(g_shdTexChar = texFind("sh_char"))) {
        if (report)
            logErr("shdInit: ERROR: can't find 'sh_char' texture");
        ok = 0;
    }
    if (!(g_shdTexSpot = texFind("shex_wht"))) {
        if (report)
            logErr("shdInit: ERROR: can't find 'shex_wht' texture");
        ok = 0;
    }
    if (!(g_shdTexSpotInv = texFind("shex_wht_inv"))) {
        if (report)
            logErr("shdInit: ERROR: can't find 'shex_wht_inv' texture");
        ok = 0;
    }
    if (!(s_texChar2 = texFind("sh_char"))) {
        if (report)
            logErr("shdInit: ERROR: can't find 'sh_char' texture");
        ok = 0;
    }
    return ok;
}

/* @ 0x44c410  the three textures and the candidate lists; 0 when a texture is missing.
 * Interim: the rebuild loads RaceTextures.sb (which has the three textures) after the application's start
 * (gmrLoadInterface at game event 0x12), so the lookup is repeated by shdInitMap and a miss here is not an error. */
int shdInit(void)
{
    int all = findTextures(0);
    s_inited = 1;
    logLevel(5, "shdInit: textures %s\n", all ? "found" : "not loaded yet (looked up again at the map's start)");
    return 1;
}

/* @ 0x44c510 */
void shdTerm(void)
{
    s_inited = 0;
}

/* @ 0x44c600  the sources' mark arrays freed */
void shdTermMap(void)
{
    int i;
    if (!s_mapReady)
        return;
    for (i = 0; i < SHD_MAX; i++) {
        memFree(g_shdSources[i].marks);
        g_shdSources[i].marks = NULL;   /* (not cleared in the original) */
    }
    s_mapReady = 0;
}

/* @ 0x44c550  per level: a byte per scene mesh for each of the 100 source records. No texture or render target
 * is made. */
int shdInitMap(R3DSCENE *scene)
{
    int i;
    if (!s_inited) {
        logErr("shdInitMap: ERROR: shdInit() do not called");
        return 0;
    }
    if (!g_shdTexChar || !g_shdTexSpot || !g_shdTexSpotInv)     /* interim, see shdInit */
        findTextures(1);
    if (s_mapReady)                     /* (the rebuild's guard: a level loaded without the last one's 0x6c) */
        shdTermMap();
    s_nMeshes = scene->nMeshes;
    for (i = 0; i < SHD_MAX; i++) {
        g_shdSources[i].marks = (unsigned char *)memAlloc((size_t)(s_nMeshes > 0 ? s_nMeshes : 1));
        if (!g_shdSources[i].marks) {
            while (--i >= 0) {
                memFree(g_shdSources[i].marks);
                g_shdSources[i].marks = NULL;
            }
            logErr("shdInitMap: ERROR: malloc() failed");
            return 0;
        }
    }
    g_shdCount = 0;
    s_mapReady = 1;
    logLevel(5, "shd: map ready, %i meshes, textures %s %s %s, Shadows=%s\n", s_nMeshes,
             g_shdTexChar ? "sh_char" : "-", g_shdTexSpot ? "shex_wht" : "-", g_shdTexSpotInv ? "shex_wht_inv" : "-",
             g_modern.shadows == SHADOWS_OFF ? "off" : g_modern.shadows == SHADOWS_REALTIME ? "realtime" : "original");
    return 1;
}

/* @ 0x44c640  a source for this frame. uvMatrix NULL: the identity (0x55e940). */
void shdAddSource(void *owner, const float *pos, float radius, unsigned color, int type, int param6, TEXTURE *tex,
                  const float *uvMatrix)
{
    SHDSOURCE *s;
    if (!s_mapReady)
        return;
    if (radius < 1e-06f) {
        logErr("shdAddSource: ERROR: please specify radius of shadow source");
        return;
    }
    if (g_shdCount > SHD_MAX - 1) {
        logErr("shdAddSource: ERROR: maximum shadow sources exceeded");
        return;
    }
    /* modern (not in the original): Shadows=off, and Shadows=realtime, where the shadow map replaces the blob */
    if (type == SHD_SHADOW && g_modern.shadows != SHADOWS_ORIGINAL)
        return;
    s = &g_shdSources[g_shdCount];
    s->owner = owner;
    s->type = type;
    s->param6 = param6;
    s->color = color;
    s->pos[0] = pos[0];
    s->pos[1] = pos[1];
    s->pos[2] = pos[2];
    s->radius = radius;
    s->tex = type == SHD_SHADOW ? tex : NULL;
    memcpy(s->uv, uvMatrix ? uvMatrix : s_ident, sizeof(s->uv));
    memset(s->marks, 0, (size_t)s_nMeshes);
    g_shdCount++;
}

/* @ 0x44c740 */
void shdDropAllSources(void)
{
    g_shdCount = 0;
}

/* @ 0x4525d0 (0x4524f0 with 0x4525f0)  the flag bits cleared on every instance of the scene's list */
static void sceneInstFlagsClear(R3DSCENE *scene, unsigned flags)
{
    R3DINST *i;
    for (i = scene->list; i; i = i->older)
        i->flags &= ~flags;
}

/* @ 0x44c750  once a frame before the views: instance flag 0x10 cleared; per source its position copied and the
 * meshes around it (the collision grid's candidates within the radius, query flags 4) marked: a mesh counts when
 * (the type is not 4 or the mesh has object flag 0x4000) and the source is inside the mesh's prism (+0x228) or
 * within its radius of it (0x412970) */
void shdMark(R3DSCENE *scene)
{
    int i, k, n;
    const int *ids;
    if (!s_mapReady)
        return;
    if (!scene)                         /* (the rebuild's guard) */
        return;
    sceneInstFlagsClear(scene, 0x10);
    for (i = 0; i < g_shdCount; i++) {
        SHDSOURCE *s = &g_shdSources[i];
        s->posCopy[0] = s->pos[0];
        s->posCopy[1] = s->pos[1];
        s->posCopy[2] = s->pos[2];
        n = collCandidates(scene, s->pos, s->pos, s->radius, 4, &ids);
        for (k = 0; k < n; k++) {
            const R3DOBJ *o = scene->meshes[ids[k]];
            float d;
            if (!o || ids[k] >= s_nMeshes)      /* (the rebuild's guard) */
                continue;
            if ((s->type != SHD_FLAGGED || (o->flags & 0x4000)) &&
                (prismNearest(s->pos, (const PRISM *)&o->prism, NULL, &d, NULL) != 1 || d <= s->radius))
                s->marks[ids[k]] = 1;
        }
    }
}

/* 0x83d3d8 */
int shdMapReady(void)
{
    return s_mapReady;
}

/* 0x713e20 */
int shdMeshCount(void)
{
    return s_nMeshes;
}
