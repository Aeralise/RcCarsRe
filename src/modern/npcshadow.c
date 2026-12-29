/* Modern (not in the original): the living things' blob shadow. RcCarsRe.ini [Lighting] CreatureShadows=1 (default;
 * 0 = the original, where no creature casts a shadow - nor on the PS2, whose shadow volumes are drawn only by the
 * cars, the props and the road vehicles: OnRenderShadow of car::OBJ_CAR, stone::OBJ_STONE, OBJ_CAR_NEW,
 * OBJ_DYNAMIC, hp::OBJ_HOTPOT).
 * In the Shadows=original mode a shown walker, guard, dog, seagull, crab or spider (the PS2 bugs, frogs, hens and
 * pigs are spiders, the bull and the crocodiles dogs) adds one shadow source of the shd module each timer step, as
 * the car's blob does (0x507460): type 3 (SHD_SHADOW) with the game's own round soft spot `shex_wht` (the road
 * cars' light spot, shdInit 0x44c410 finds it), grey NPCSHD_COLOR (a type 3 source darkens by texture x colour).
 * (The module's default for a shadow, the game's `sh_char`, is a 1 x 1 grey stand-in in Textures.1 - no caller of
 * the original uses it - and gave hard grey squares.) The
 * source sits on the ground under the creature (a ray down from 0.5 above its place, as the NPCs' ground rays,
 * flag 4), slightly above it; a creature more than 1.5 above the ground (a flying gull) gets none. Its radius is
 * 0.55 x the creature's largest horizontal extent, measured once a prototype from its drawn objects' vertices
 * (turned and scaled by each object's matrix, not moved), 0.08 .. 2.5. With Shadows=realtime the classes are
 * casters of the shadow map instead (rtshadow.c; shdAddSource adds no type 3 source then); Shadows=off draws
 * neither. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collide.h"
#include "shd.h"
#include "modern.h"
#include "npcshadow.h"

#define NPCSHD_PROTOS 64
#define NPCSHD_COLOR 0xffa0a0a0u    /* (the cars' silhouettes are about this grey at their middle) */

typedef struct NPCSHDSIZE {        /* by the prototype (its address and name: a later level's may reuse it) */
    const void *proto;
    char name[0x20];
    float radius;
} NPCSHDSIZE;

static NPCSHDSIZE s_size[NPCSHD_PROTOS];
static int s_nSize;

typedef struct EXTENT {
    float lo[2], hi[2];
    int any;
} EXTENT;

/* the x / z extent of an object's vertices turned and scaled by its world matrix (not moved), and its children's */
static int measure(R3DOBJ *o, void *param)
{
    EXTENT *e = (EXTENT *)param;
    int i;
    if (o->nFaces > 0 && o->verts) {
        for (i = 0; i < o->nVerts; i++) {
            const float *v = o->verts[i];
            float x = v[0] * o->world[0] + v[1] * o->world[4] + v[2] * o->world[8];
            float z = v[0] * o->world[2] + v[1] * o->world[6] + v[2] * o->world[10];
            if (!e->any || x < e->lo[0])
                e->lo[0] = x;
            if (!e->any || z < e->lo[1])
                e->lo[1] = z;
            if (!e->any || x > e->hi[0])
                e->hi[0] = x;
            if (!e->any || z > e->hi[1])
                e->hi[1] = z;
            e->any = 1;
        }
    }
    objForAllChild(o, measure, param);
    return 1;
}

static float radiusOf(R3DINST *inst)
{
    EXTENT e;
    float r, dx, dz;
    int i;
    for (i = 0; i < s_nSize; i++)
        if (s_size[i].proto == (const void *)inst->proto && inst->proto &&
            !strncmp(s_size[i].name, inst->proto->name, sizeof(s_size[i].name)))
            return s_size[i].radius;
    memset(&e, 0, sizeof(e));
    if (inst->root)
        measure(inst->root, &e);
    dx = e.hi[0] - e.lo[0];
    dz = e.hi[1] - e.lo[1];
    r = e.any ? 0.55f * (dx > dz ? dx : dz) : 0.3f;
    if (r < 0.08f)
        r = 0.08f;
    else if (r > 2.5f)
        r = 2.5f;
    if (inst->proto) {
        NPCSHDSIZE *s = &s_size[s_nSize < NPCSHD_PROTOS ? s_nSize++ : (s_nSize = 1, 0)];
        s->proto = inst->proto;
        strncpy(s->name, inst->proto->name, sizeof(s->name) - 1);
        s->name[sizeof(s->name) - 1] = 0;
        s->radius = r;
        logLevel(5, "npcshadow: %s (%s): radius %.2f (extent %.2f x %.2f)\n", inst->name,
                 inst->proto ? inst->proto->name : "?", r, dx, dz);
    }
    return r;
}

/* a round soft spot of this radius and grey on the ground under an instance (up to 1.5 below it), Shadows=original */
void npcShadowSpot(R3DINST *inst, float radius, unsigned color)
{
    static const float down[3] = {0.0f, -1.0f, 0.0f};
    float o[3], pos[3];
    COLLHIT hit;
    if (g_modern.shadows != SHADOWS_ORIGINAL || !inst || !g_scene)
        return;
    o[0] = inst->matrix[12];
    o[1] = inst->matrix[13] + 0.5f;
    o[2] = inst->matrix[14];
    if (!collRay(g_scene, o, down, 2.0f, COLLQ_NO_INST, &hit))
        return;
    pos[0] = o[0];
    pos[1] = hit.point[1] + 0.05f;
    pos[2] = o[2];
    shdAddSource(inst, pos, radius, color, SHD_SHADOW, 0, g_shdTexSpot, NULL);
}

void npcShadowAdd(R3DINST *inst)
{
    if (g_modern.creatureShadows && g_modern.shadows == SHADOWS_ORIGINAL && inst && g_scene)
        npcShadowSpot(inst, radiusOf(inst), NPCSHD_COLOR);
}
