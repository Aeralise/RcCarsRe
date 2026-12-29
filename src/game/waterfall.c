/* The waterfalls' mist (0x51d500 .. 0x51eca1), a part of the water's handler 'WTRL' (0x51b7b0, water.c): at every
 * MARK `WATER_FALL_<n>` of the level's model (n = 1 .., at most 100) four quads stand in the plane across the
 * mark's direction: the layer 0 with the texture `fog_base`, the layers 1 .. 3 with `fog_twist`, which turn about
 * the mark's direction (the third one the other way). Sliders `WLOD_<level>_wtr_fall` (0x51e740).
 *  - GMP_INIT_MAP ("Process waterFall...", after the coast strips): 0x51d500 - nothing with Video / VIDEO_Stream
 *    present and 0; the two textures; the marks' place and direction (0x434880) and their records (0x51d720).
 *  - the frame (0x8a, after the coast strips' tick): 0x51d6a0 -> 0x51d870, the twist layers turn.
 *  - a view's pass (0x68, before the streams): 0x51d6e0 -> 0x51d980 per mark:
 *      0x51db30: is the camera in the mark's box (0x411f40); the fade f by the camera's distance in front of the
 *      mark's plane (0x51e390 with Alpha and LenZNear - OffsetZ - 0.2); a layer is shown while f < 0.999999, with
 *      the alpha (1 - f) x FogAlpha / TwistAlpha_n; each layer's two triangles are brought to the screen
 *      (0x51dd40 -> 0x51ded0), which also gives the nearest depth; the mark's depth offset is the smallest of the
 *      layers' max(0, min(nearest depth - near plane - 0.01, OffsetZ));
 *      0x51dca0 per layer: its screen polygons with the material 0xa0110043 (sorted, alpha blended, the depth
 *      offset - offset in the material's + 8) through 0x45bc50: the mist is drawn nearer than it stands, so that
 *      it covers the waterfall's foot, but never in front of the near plane;
 *      inside the box: a white quad over the whole viewport (texture `white`, material 0xa0200003) with the alpha
 *      f x 255: the picture goes white as the camera enters the mist.
 * The arithmetic is in src\game\lvlmath.c (compared with the original by harness\sfx3test.c).
 *
 * Interim: the triangles go to the screen through rend.c's rendPolyToScreen (camera transform, near plane,
 * projection) instead of 0x51ded0's own sequence, without its clip against the near-plane window (the device
 * clips); the level's name is the scene's (the original reads the model's name, + 0x18); a missing texture ends
 * the step quietly (the original fails GMP_INIT_MAP); the debug variable 0x47b0a0("Fall", 0, 0) is not
 * registered; the white quad's corners are the viewport's size from (0, 0) as the original gives them to 0x45b300
 * (its "already on the screen" path, material 0x20000000, is not rebuilt: one view). */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "snow.h"
#include "gm.h"
#include "mem.h"
#include "tex.h"
#include "rend.h"
#include "geom.h"
#include "frustum.h"
#include "volume.h"
#include "settings.h"
#include "mod.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "r3d_camera.h"
#include "water.h"

#define MIST_MAX 100                /* 0x64 */

static int s_nMist;                 /* 0x165b15c */
static TEXTURE *s_texBase;          /* 0x165b160 fog_base */
static TEXTURE *s_texTwist;         /* 0x165b164 fog_twist */
static MISTREC *s_mist;             /* 0x14efe48 (a static array of 100 in the original) */
static MISTSET s_set;               /* 0x165b134 .. 0x165b190, 0x14efd38 .. */

/* @ 0x51e740  the sliders of `WLOD_<level>_wtr_fall`: a key that is missing leaves its value as it was */
static void mistLoadSettings(const char *level)
{
    char sect[0x100], key[0x20];
    int v, n;
    _snprintf(sect, sizeof(sect), "WLOD_%s_wtr_fall", level);
    sect[sizeof(sect) - 1] = 0;
#define MIST_KEY(name, field, sub) \
    if (setGetInt(sect, name, &v)) \
        (field) = (float)(((double)(unsigned)v - (sub)) * 0.01f)
    MIST_KEY("LenX", s_set.lenX, 0.0f);
    MIST_KEY("LenY", s_set.lenY, 0.0f);
    MIST_KEY("OffsetX", s_set.offX, 100.0f);
    MIST_KEY("OffsetY", s_set.offY, 100.0f);
    MIST_KEY("TLenX", s_set.tLenX, 0.0f);
    MIST_KEY("TLenY", s_set.tLenY, 0.0f);
    MIST_KEY("LenZFar", s_set.lenZFar, 0.0f);
    MIST_KEY("LenZNear", s_set.lenZNear, 0.0f);
    MIST_KEY("OffsetZ", s_set.offsetZ, 0.0f);
    MIST_KEY("Alpha", s_set.alpha, 0.0f);
    MIST_KEY("FogAlpha", s_set.fogAlpha, 0.0f);
    for (n = 1; n <= 3; n++) {
        sprintf(key, "TwistAlpha_%d", n);
        MIST_KEY(key, s_set.twistAlpha[n], 0.0f);
    }
    for (n = 1; n <= 3; n++) {
        sprintf(key, "TOffsetX_%d", n);
        MIST_KEY(key, s_set.tOffX[n], 300.0f);
        sprintf(key, "TOffsetY_%d", n);
        MIST_KEY(key, s_set.tOffY[n], 100.0f);
        sprintf(key, "TwistSpeed_%d", n);
        if (setGetInt(sect, key, &v))
            s_set.twistSpeed[n] = (float)(unsigned)v;
    }
#undef MIST_KEY
    logLevel(5, "water fall: %s: base %.2f x %.2f at %.2f %.2f, twist %.2f x %.2f at (%.2f %.2f) (%.2f %.2f) (%.2f "
             "%.2f), speeds %.0f %.0f %.0f, box far %.2f near %.2f, OffsetZ %.2f, Alpha %.2f, FogAlpha %.2f, "
             "TwistAlpha %.2f %.2f %.2f\n", sect, s_set.lenX, s_set.lenY, s_set.offX, s_set.offY, s_set.tLenX,
             s_set.tLenY, s_set.tOffX[1], s_set.tOffY[1], s_set.tOffX[2], s_set.tOffY[2], s_set.tOffX[3],
             s_set.tOffY[3], s_set.twistSpeed[1], s_set.twistSpeed[2], s_set.twistSpeed[3], s_set.lenZFar,
             s_set.lenZNear, s_set.offsetZ, s_set.alpha, s_set.fogAlpha, s_set.twistAlpha[1], s_set.twistAlpha[2],
             s_set.twistAlpha[3]);          /* (rebuild only) */
}

/* @ 0x51d500  GMP_INIT_MAP's "Process waterFall..." step. level: the level's model (the map record's + 0x148) */
int mistInitMap(MODOBJ *level)
{
    char name[0x100];
    int v = 0;
    s_nMist = 0;
    if (cfgGetInt("Video", "VIDEO_Stream", &v) && !v)
        return 1;
    s_texBase = texFind("fog_base");
    s_texTwist = s_texBase ? texFind("fog_twist") : NULL;
    if (!s_texBase || !s_texTwist) {
        logLevel(5, "water fall: texture %s not found, no mist\n", s_texBase ? "fog_twist" : "fog_base");
        return 1;                   /* (the original returns 0 here: the level's start fails) */
    }
    while (s_nMist < MIST_MAX) {
        MODOBJ *mark;
        MISTREC *r;
        sprintf(name, "WATER_FALL_%d", s_nMist + 1);
        mark = level ? modFindName(level, name, MOD_MARK, 0) : NULL;
        if (!mark)
            break;
        if (s_nMist == 0) {
            mistLoadSettings(g_scene ? g_scene->name : "");
            if (!s_mist)
                s_mist = (MISTREC *)memCalloc(MIST_MAX, sizeof(MISTREC));
            if (!s_mist)
                return 0;
        }
        r = &s_mist[s_nMist];
        memset(r, 0, sizeof(*r));
        if (!modpTRSGetPosDir(mark, r->pos, r->dir) || !mistRecInit(r, &s_set)) {
            s_nMist = 0;
            return 0;
        }
        logLevel(5, "water fall: %s at %.2f %.2f %.2f, direction %.2f %.2f %.2f\n", name, r->pos[0], r->pos[1],
                 r->pos[2], r->dir[0], r->dir[1], r->dir[2]);       /* (rebuild only) */
        s_nMist++;
    }
    return 1;
}

/* @ 0x51d680  GMP_TERM_MAP */
void mistTermMap(void)
{
    s_nMist = 0;
    s_texBase = NULL;
    s_texTwist = NULL;
    memFree(s_mist);                /* (rebuild only: the records are allocated) */
    s_mist = NULL;
}

/* @ 0x51d6a0  the frame */
void mistTick(float dt)
{
    int i;
    for (i = 0; i < s_nMist; i++)
        mistSpin(&s_mist[i], &s_set, dt);
}

/* @ 0x51ded0  one half of a layer's quad on the screen: front: the corners 0, 1, 2 with the texture coordinates
 * (0, 0), (1, 0), (1, 1); else the corners 2, 3, 0 with (1, 1), (0, 1), (0, 0). 0: nothing of it is in front of
 * the near plane. *minDepth is lowered to the nearest depth; the screen depth is the camera depth + zAdd. */
static int mistTriangle(const MISTLAYER *l, int front, R3D_CAMERA *cam, float *minDepth, int *count, MISTVERT *out)
{
    static const int idxF[3] = {0, 1, 2}, idxB[3] = {2, 3, 0};
    static const float uv[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    const int *idx = front ? idxF : idxB;
    RENDVERTEX w[3], s[8];
    int i, n;
    memset(w, 0, sizeof(w));
    for (i = 0; i < 3; i++) {
        w[i].x = l->v[idx[i]][0];
        w[i].y = l->v[idx[i]][1];
        w[i].z = l->v[idx[i]][2];
        w[i].u0 = uv[idx[i]][0];
        w[i].v0 = uv[idx[i]][1];
    }
    n = rendPolyToScreen(cam, 3, w, s, minDepth);
    if (!n)
        return 0;
    for (i = 0; i < n; i++) {
        MISTVERT *o = &out[i];
        memset(o, 0, sizeof(*o));
        o->x = s[i].x;
        o->y = s[i].y;
        o->z = l->zAdd + s[i].z;
        o->rhw = cam->zn / o->z;
        o->u0 = s[i].u0;
        o->v0 = s[i].v0;
    }
    *count = n;
    return 1;
}

/* @ 0x51dd40  a shown layer for a view: its two triangles on the screen, their vertices' colour (white with the
 * alpha's byte); the layer's depth offset (mistZOffset), -1 when nothing of it is on the screen (it is then not
 * shown) */
static float mistLayerView(MISTLAYER *l, R3D_CAMERA *cam, float alpha)
{
    float minDepth = 2000000.0f;
    unsigned color;
    int i;
    l->front = 0;
    l->back = 0;
    if (l->visible) {
        l->front = mistTriangle(l, 1, cam, &minDepth, &l->nFront, l->sFront);
        l->back = mistTriangle(l, 0, cam, &minDepth, &l->nBack, l->sBack);
    }
    if (!l->front && !l->back) {
        l->visible = 0;
        return -1.0f;
    }
    color = ((unsigned)(int)(alpha * 255.0f) & 0xff) << 24 | 0xffffff;
    if (l->front)
        for (i = 0; i < l->nFront; i++)
            l->sFront[i].color = color;
    if (l->back)
        for (i = 0; i < l->nBack; i++)
            l->sBack[i].color = color;
    return mistZOffset(minDepth, cam->zn, s_set.offsetZ);
}

/* @ 0x51db30  a mark for a view: the camera in the box, the fade, the layers' screen polygons and the mark's
 * depth offset; inside the box the white screen's colour */
static void mistView(MISTREC *r, R3D_CAMERA *cam)
{
    float eye[3], f;
    int i;
    mtxGetPos((const float *)cam, eye);
    r->inside = prismHasPoint(eye, (const PRISM *)&r->box);
    f = (float)mistFade(r->pos, r->dir, s_set.alpha, (float)((double)s_set.lenZNear - s_set.offsetZ - 0.2f), eye);
    for (i = 0; i < r->nLayers; i++)
        r->layer[i].visible = f < 0.999999f;
    r->zOff = 2000000.0f;
    for (i = 0; i < r->nLayers; i++) {
        MISTLAYER *l = &r->layer[i];
        float a, d;
        if (!l->visible)
            continue;
        a = (float)((1.0f - (double)f) * (i ? s_set.twistAlpha[i] : s_set.fogAlpha));
        d = mistLayerView(l, cam, a);
        if (l->visible && !(r->zOff < d))
            r->zOff = d;
    }
    if (r->inside)
        r->white = (unsigned)(int)rint((double)(float)(f * 255.0f)) << 24 | 0xffffff;   /* (frndint, fistp) */
}

/* @ 0x51dca0  a layer's screen polygons: sorted, alpha blended, pulled towards the camera by the depth offset */
static void mistLayerDraw(MISTLAYER *l, float zOff, TEXTURE *tex)
{
    RENDMAT m;
    float bias = -zOff;
    if (!l->visible)
        return;
    memset(&m, 0, sizeof(m));
    memcpy(&m.unk08, &bias, sizeof(bias));
    m.slot[0] = 0;
    m.layer[0] = tex;
    m.flags = 0xa0110043u;
    m.modern = REND_MOD_CUTDEPTH;   /* (modern AlphaCutout: the solid texels of foliage and fences in front hide the
                                     * mist, as the sun's disc; 2026-12-10, "the waterfalls' mist shows through") */
    m.nLayers = 1;
    if (l->front)
        rendPoly(l->nFront, (const RENDVERTEX *)l->sFront, &m);
    if (l->back)
        rendPoly(l->nBack, (const RENDVERTEX *)l->sBack, &m);
}

/* @ 0x51d980  a mark in a view's pass: the layers, then the white screen when the camera is in the box */
static void mistRecDraw(R3D_CAMERA *cam, MISTREC *r)
{
    RENDVERTEX v[4];
    RENDMAT m;
    float z;
    int i;
    mistView(r, cam);
    for (i = 0; i < r->nLayers; i++)
        mistLayerDraw(&r->layer[i], r->zOff, i ? s_texTwist : s_texBase);
    if (!r->inside)
        return;
    z = cam->zn + 0.01f;
    memset(v, 0, sizeof(v));
    for (i = 0; i < 4; i++) {
        v[i].color = r->white;
        v[i].z = z;
    }
    v[1].x = cam->vpW;
    v[2].x = cam->vpW;
    v[2].y = cam->vpH;
    v[3].y = cam->vpH;
    v[1].u0 = 1.0f;
    v[2].u0 = 1.0f;
    v[2].v0 = 1.0f;
    v[3].v0 = 1.0f;
    memset(&m, 0, sizeof(m));
    m.flags = 0xa0200003u;
    m.nLayers = 1;
    m.slot[0] = 0;
    m.layer[0] = texFind("white");
    rendPoly(4, v, &m);
}

/* @ 0x51d6e0  a view's pass (the water's 0x68, before the streams) */
void mistDraw(R3D_CAMERA *view)
{
    int i;
    if (!view || snowFrozen())          /* (modern Snow: the fall is frozen) */
        return;
    for (i = 0; i < s_nMist; i++)
        mistRecDraw(view, &s_mist[i]);
}
