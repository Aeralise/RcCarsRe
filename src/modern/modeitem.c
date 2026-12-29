/* The game modes' pickups (modern, not in the original game; Lua API 1.23, 2026-12-11: the PS2 Hot Pot mode of the
 * extension mod). A level instance of the class "ModeItem" is its prototype's model standing at the instance's place
 * without collision or physics, turning about y (the PS2 hp::OBJ_HOTPOT::OnTimer 0x2ad5e0 turns its box by
 * 90 x dt; a degree a second is our reading, see the mod's notes), lit as the stones are (rendInstDraw), drawn
 * within 120 m of the camera. A mode's script shows / hides it with rc.modeItem(name, on) and reads its place with
 * rc.object(name); what touching it means (a pickup) is the script's (the level loads each item shown).
 * Usually such instances carry a mode's objects prefix (rc.registerMode{objects =}), so a normal race never loads
 * them (gmload.c, luamode.c modeHidesInstance).
 * Light and shadow (2026-12-29, the user: "some shading, a real shadow with the best shadows, only a weak one under
 * it without realtime"): the light map under the item tints it as the other objects (lmtint.c, looked up once: the
 * item stays in place); Shadows=realtime: a caster of the shadow map (rtshadow.c); Shadows=original: a weak round
 * spot on the ground (npcshadow.c), for the items within MODEITEM_SPOT_RANGE of a view; Shadows=off: none. The
 * sides' own shading is the model's vertex colours (ps2prop2sb.py PS2_PROP_SHADE). */
#include <windows.h>
#include <math.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rc_base.h"
#include "mem.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "r3d_camera.h"
#include "rend.h"
#include "lvlobj.h"
#include "modeitem.h"
#include "gmview.h"
#include "lmtint.h"
#include "npcshadow.h"

#define MODEITEM_SPIN 90.0f         /* degrees a second (the PS2 box's 90 x dt) */
#define MODEITEM_RANGE 120.0f       /* m (x / z) from the camera: drawn */

#define MODEITEM_SPOT_RANGE 40.0f   /* m from a view's camera: the weak spot (the shd module has 100 sources in all) */
#define MODEITEM_SPOT_COLOR 0xff909090u     /* (the creatures' spots: a0) */
#define MODEITEM_SPOT_SIZE 1.45f    /* x the item's bounding radius */

typedef struct MODEITEM {
    LMTINT tint;
    int hidden;
    float angle;                    /* degrees about y from the instance's own facing */
    float base[16];                 /* the instance's start matrix */
} MODEITEM;

static void itemPose(R3DINST *inst, MODEITEM *d)
{
    float m[16], a = d->angle * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
    int i;
    memcpy(m, d->base, sizeof(m));
    for (i = 0; i < 3; i++) {       /* the rows x and z of the start matrix turned about the world's y */
        m[i] = c * d->base[i] - s * d->base[8 + i];
        m[8 + i] = s * d->base[i] + c * d->base[8 + i];
    }
    instSetMatrix(inst, m, MTX_SET);
}

static void itemSpot(R3DINST *inst)
{
    float r = inst->sphere[3];
    int i;
    for (i = 0; i < viewCount(); i++) {
        R3D_CAMERA *cam = viewGet(i);
        if (cam && !instXZBeyond(inst->matrix, cam->world, MODEITEM_SPOT_RANGE)) {
            npcShadowSpot(inst, (r > 0.05f && r < 3.0f ? r : 0.3f) * MODEITEM_SPOT_SIZE, MODEITEM_SPOT_COLOR);
            return;
        }
    }
}

static int modeItemProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    MODEITEM *d;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case 5:
    case 6:
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
        return 1;
    }
    if (!self || !inst)
        return 0;
    d = g_scene ? (MODEITEM *)inst->data : NULL;
    switch (msg) {
    case GMP_CREATE:
        if (!(inst->data = memCalloc(1, sizeof(MODEITEM))))
            return 0;
        memcpy(((MODEITEM *)inst->data)->base, inst->matrix, sizeof(float) * 16);
        return 1;
    case GMP_DESTROY:
        if (g_scene && inst->magic && d) {
            memFree(d);
            inst->data = NULL;
        }
        return lvlObjPost(msg, self, inst, 1);
    case GMP_INIT:
        if (d) {                    /* once, as the Guard (0x51ad20), and before the first draw: its shaders are chosen
                                     * then, and only a coloured instance's pass (0x465270) takes the vertex colours */
            objSetColor(inst->root, 0xffffffffu);
            lmTintInit(&d->tint, 2);
            lmTintSet(&d->tint, 0.0f, 0.0f, -1.0f, NULL);
            lmTintUpdate(&d->tint, inst, NULL, -1.0f);
        }
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TERM:
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TIMER:
        if (d && !d->hidden && !gmpIsGMPIdle()) {
            d->angle = fmodf(d->angle + MODEITEM_SPIN * g_gmp.dt, 360.0f);
            itemPose(inst, d);
            itemSpot(inst);
        }
        return 1;
    case 0x68:
        if (d && !d->hidden && param &&
            !instXZBeyond(inst->matrix, ((const R3D_CAMERA *)param)->world, MODEITEM_RANGE))
            rendInstDraw(inst, NULL);
        return 1;
    }
    return 0;
}

int modeItemClassRegister(void)
{
    return gmpRegisterClass(MODEITEM_CLASS, MODEITEM_CLASS_NAME, modeItemProc, 0x3f);
}

/* the scene's item of this name (NULL: none, or not a ModeItem) */
static MODEITEM *itemByName(const char *name)
{
    R3DINST *o = g_scene && name ? instFindName(g_scene, name) : NULL;
    return o && o->clsId == MODEITEM_CLASS && o->data ? (MODEITEM *)o->data : NULL;
}

int modeItemShow(const char *name, int on)
{
    MODEITEM *d = itemByName(name);
    if (!d)
        return 0;
    d->hidden = !on;
    return 1;
}

int modeItemShown(const char *name)
{
    MODEITEM *d = itemByName(name);
    return d ? !d->hidden : -1;
}
