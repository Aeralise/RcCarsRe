/* the native renderer (RC_NATIVE_RENDER): the renderer driver's 3D part (0x462a20 - 0x46a8c0) on the native renderer (nr.h)
 * instead of the Direct3D 8 emulation. The logic is src\render\drv3d.c's - the camera pass (0x462a20 / 0x462f00 /
 * 0x462f80), the vertex kinds (0x467690 / 0x468bb0), the shader selection (0x463360) and every pass procedure
 * (0x463e70, 0x464e50, 0x465aa0, 0x465910, 0x464980, 0x464620, 0x464440, 0x465270, 0x50ce70) with their fog handling,
 * the projected light / shadow polygons (0x466350, 0x463c50), the dirt layer (0x4670e0), the detail pass (0x466ae0 /
 * 0x466cf0 / 0x466d80) and the hardware light (0x460be0 / 0x460dc0 / 0x460e30) - with the device calls replaced:
 * - SetRenderState / SetTextureStageState keep the original's numbers and values and go straight into the pass's
 *   fields (nstate.h); a draw takes the pass as it is (nrDrawMesh);
 * - an object's vertex buffer is a static mesh: its vertices as drv3d.c fills them (the fill procedures 0x468e20 ..
 *   0x46a8c0), the fans of the faces (0x4636b0 draws one per face) turned into one triangle index list, so a shader
 *   entry's packets are one indexed draw per pass instead of one draw per face;
 * - the transforms, the viewport and the lights go to the native renderer's constants.
 * The modern features (not in the original) stay as drv3d.c has them - the realtime shadow's casters and receivers,
 * Reflections=realtime's cube, WaterFx, SSAO, PointLights / the Night weather's lamps and emissive textures, texture
 * depth, Snow, AlphaCutout - and their d8* calls go to the native renderer through nd8compat.c. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "geom.h"
#include "d3d8emu.h"
#include "night.h"                  /* (modern Night: nightInstBraking) */
#include "drv.h"
#include "rend.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collmath.h"
#include "shd.h"
#include "modern.h"
#include "ptlight.h"
#include "rtshadow.h"
#include "texdepth.h"
#include "vr.h"
#include "snow.h"
#include "weather.h"
#include "nr.h"
#include "plat.h"
#include "nstate.h"
#include "nrfx.h"
#include "ngndblend.h"
#include "nveg.h"
#include "nrain.h"
#include "nsmooth.h"
#include "nsss.h"
#include "nsnow.h"
#include "roadcar.h"
#include "gmp.h"
#include "nfur.h"

/* the original's SetTextureStageState / SetRenderState calls, straight into the pass (nstate.h) */
#define TSS nrTss
#define d8SetRenderState nrRs
#define d8GetRenderState nrRsGet
#define d8GetTextureStageState nrTssGet

typedef struct VKIND {              /* 0x144d978, 0x14 bytes each in the original */
    int stride;                     /* +0x00 */
    unsigned fvf;                   /* +0x04 (a pointer to it) */
    int nUV;                        /* the 2D texture coordinate sets */
    int normal;
    int env;                        /* the set of the 3D environment coordinates, -1 none */
} VKIND;

static const VKIND s_kinds[16] = {
    {0, 0, 0, 0, -1},
    {0x10, 0x42, 0, 0, -1},         /* XYZ | DIFFUSE */
    {0x28, 0x10152, 0, 1, 0},       /* XYZ | NORMAL | DIFFUSE | TEX1, set 0 three floats */
    {0x18, 0x142, 1, 0, -1},
    {0x20, 0x242, 2, 0, -1},
    {0x28, 0x342, 3, 0, -1},
    {0x30, 0x442, 4, 0, -1},
    {0x30, 0x40252, 1, 1, 1},
    {0x38, 0x100352, 2, 1, 2},
    {0x40, 0x400452, 3, 1, 3},
    {0x1c, 0x52, 0, 1, -1},         /* XYZ | NORMAL | DIFFUSE */
    {0x24, 0x152, 1, 1, -1},
    {0x2c, 0x252, 2, 1, -1},
    {0x34, 0x352, 3, 1, -1},
    {0x3c, 0x452, 4, 1, -1},
    {0x2c, 0xffffffffu, 0, 0, -1},  /* the game's own objects (draw flag 0x4000000): not drawn by this path */
};

typedef struct OBJHW {              /* the object's buffers (the original's pool entry, 0x13a dwords at 0xe33178) */
    int env;                        /* +0x00 0, 1 normals (flag 0x40000), 3 environment mapped */
    const VKIND *kind;              /* +0x04 */
    int valid;                      /* +0x08 */
    int rebuild;                    /* +0x0c */
    NRMESH *vb;                     /* +0x10 (the vertex buffer; here with its index list) */
    int kindNo;                     /* +0x18 */
    int corners;                    /* +0x24 the vertices it was made for */
    int room, idxRoom;              /* (native) the vertices and indices the mesh holds (SmoothGeometry's wheels: more) */
    int type;                       /* +0x30 1 triangle lists, 4 one fan per face */
    int nPackets;
    int *start, *count;             /* +0xf8, +0x1c0 per packet: first vertex, vertices */
    int *istart, *icount;           /* (native) per packet: its first index, its indices */
    int nFaces, nVerts;             /* +0x4e0, +0x4e4 */
    int refs;                       /* the holder's count (0x467a60) */
    int roundDone;                  /* (native, Snow3D) snowRoundOf has looked at it */
} OBJHW;

int g_drvCull = -1;                 /* 0xe2b7d4 the cull mode set */
int g_drvZBias = -1;                /* 0xe2b7dc */
static R3D_CAMERA *s_cam;           /* 0xe32b04 */
static int s_worldIdent;            /* 0xe2b158 the world transform is the identity */
static int s_warned;

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};   /* 0x5619e8 */

/* the modern reflections (not in the original; see the file header) */
D8TEXTURE *g_drvEnvCube;            /* the realtime cube of the car being drawn (NULL: the original's cube) */
int g_drvReflPass;                  /* a reflection's own pass (a cube face, the water's mirror) is being drawn */
D8TEXTURE *g_drvLevelEnvCube;       /* the environment mapped level meshes' realtime cube (src\modern\reflect.c) */
int g_drvReflSkipLevelEnv;          /* that cube's own pass: those meshes are not in it */
int g_drvHudPass;                   /* the cockpit's camera pass (0x149e5e0, cockpit.c): the HUD, not a 3D view */
int (*g_drvIsSea)(const R3DOBJ *o); /* the object is one of the sea's meshes (water.c) */
D8WATER g_drvWater;                 /* the water pass's constants of the view */
D8TEXTURE *g_drvWaterRefl;          /* the view's planar reflection (NULL: none) */
int g_drvWaterOn;                   /* WaterFx in this view */
int g_drvSeaDrawn;                  /* a sea mesh was drawn in a view's pass since the flag was cleared */
static int s_envSaved;              /* the stages whose texture matrix the realtime cube changed (bits) */
static float s_envSavedM[D8_STAGES][16];
static unsigned s_envSavedLV;
static int s_waterCaptured;         /* this camera pass: 0 not yet, 1 the frame copied, -1 failed */
/* the passes' fog switches (0x463e70 / 0x4643b0, 0x464e50 / 0x465270 / 0x4658b0) */
static unsigned s_fogColor;         /* 0xe32b10 FOGCOLOR saved */
static int s_fogColorSet;           /* 0xe32b14 FOGCOLOR changed (halved, or black for pass 3) */
static int s_fogOff;                /* 0xe32b18 the fog switch 0x461970 replaced in pass 0; never cleared in the
                                     * original (a stale 1 lets pass 2 go on into passes 3 / 4) */
static int s_fogRaw;                /* 0xe32b1c FOGENABLE set to 0 directly (draw flag 0x20) */
static int s_fogOff2;               /* 0xe32b20 the fog switch then (likewise never cleared) */

static unsigned modeFlags(void)
{
    return g_drv.modeFlags ? *g_drv.modeFlags : 0;
}

/* ---- D3DX ---- */

/* 0x537bb8 D3DXMatrixLookAtLH */
static void lookAtLH(float *m, const float *eye, const float *at, const float *up)
{
    float z[3], x[3], y[3], l;
    z[0] = at[0] - eye[0], z[1] = at[1] - eye[1], z[2] = at[2] - eye[2];
    l = sqrtf(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
    if (l > 0.0f)
        z[0] /= l, z[1] /= l, z[2] /= l;
    x[0] = up[1] * z[2] - up[2] * z[1];
    x[1] = up[2] * z[0] - up[0] * z[2];
    x[2] = up[0] * z[1] - up[1] * z[0];
    l = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    if (l > 0.0f)
        x[0] /= l, x[1] /= l, x[2] /= l;
    y[0] = z[1] * x[2] - z[2] * x[1];
    y[1] = z[2] * x[0] - z[0] * x[2];
    y[2] = z[0] * x[1] - z[1] * x[0];
    m[0] = x[0], m[1] = y[0], m[2] = z[0], m[3] = 0.0f;
    m[4] = x[1], m[5] = y[1], m[6] = z[1], m[7] = 0.0f;
    m[8] = x[2], m[9] = y[2], m[10] = z[2], m[11] = 0.0f;
    m[12] = -(x[0] * eye[0] + x[1] * eye[1] + x[2] * eye[2]);
    m[13] = -(y[0] * eye[0] + y[1] * eye[1] + y[2] * eye[2]);
    m[14] = -(z[0] * eye[0] + z[1] * eye[1] + z[2] * eye[2]);
    m[15] = 1.0f;
}

/* 0x537d00 D3DXMatrixPerspectiveFovLH */
static void perspectiveFovLH(float *m, float fovY, float aspect, float zn, float zf)
{
    float ys = 1.0f / tanf(fovY * 0.5f);
    memset(m, 0, 16 * sizeof(float));
    m[0] = ys / aspect;
    m[5] = ys;
    m[10] = zf / (zf - zn);
    m[11] = 1.0f;
    m[14] = -zn * zf / (zf - zn);
}

/* VR (rebuild only, CAMF_OFFCENTER): the perspective of the camera's near-plane window (an eye's asymmetric field of
 * view, src\modern\vr.c vrEyeSetup), mirrored in x as camBegin's own (x on the screen = the camera's right row, the
 * view matrix's x = -that): x_ndc = 2 (wx - winX) / winW - 1, y_ndc = 2 (wy - winY) / winH - 1 with wx, wy the point
 * on the near plane; a centred window gives perspectiveFovLH(fovY, -(winW / winH)) */
static void perspectiveWindowLH(float *m, const R3D_CAMERA *cam)
{
    float n = cam->nearZ, zn = cam->zn, zf = cam->zf;
    memset(m, 0, 16 * sizeof(float));
    m[0] = -2.0f * n / cam->winW;
    m[8] = -(2.0f * cam->winX + cam->winW) / cam->winW;
    m[5] = 2.0f * n / cam->winH;
    m[9] = -(2.0f * cam->winY + cam->winH) / cam->winH;
    m[10] = zf / (zf - zn);
    m[11] = 1.0f;
    m[14] = -zn * zf / (zf - zn);
}

/* 0x537d94 D3DXMatrixOrthoLH */
static void orthoLH(float *m, float w, float h, float zn, float zf)
{
    memset(m, 0, 16 * sizeof(float));
    m[0] = 2.0f / w;
    m[5] = 2.0f / h;
    m[10] = 1.0f / (zf - zn);
    m[14] = zn / (zn - zf);
    m[15] = 1.0f;
}

static int ftol(float f)
{
    return (int)f;
}

/* ---- the camera pass ---- */

static int s_camView[4];

/* (native renderer, natmo.c) the last view's rectangle x, y, width, height: rendCamEnd sets the whole screen before the view's
 * end passes; 0: none yet */
int drvCamView(int *vp)
{
    memcpy(vp, s_camView, sizeof(s_camView));
    return s_camView[2] > 0 && s_camView[3] > 0;
}

/* @ 0x462a20 */
static void camBegin(R3D_CAMERA *cam)
{
    float eye[3], at[3], up[3], dir[3], view[16], proj[16];
    unsigned tf;
    mtxGetPos(cam->world, eye);
    camGetDir(cam, dir);
    at[0] = eye[0] + dir[0];
    at[1] = eye[1] + dir[1];
    at[2] = eye[2] + dir[2];
    mtxGetAxisY(cam->world, up);
    lookAtLH(view, eye, at, up);
    if (!(cam->flags & 1))
        orthoLH(proj, cam->winW, cam->winH, cam->zn, cam->zf);
    else if (cam->flags & CAMF_OFFCENTER)   /* (VR: an eye's camera; never set otherwise) */
        perspectiveWindowLH(proj, cam);
    else
        perspectiveFovLH(proj, cam->fovY, -(cam->winW / cam->winH), cam->zn, cam->zf);
    nrCamera(view, proj);
    memcpy(cam->proj, proj, sizeof(proj));
    nrViewport(ftol(cam->vpX), ftol(cam->vpY), ftol(cam->vpW), ftol(cam->vpH));
    if (!g_drvReflPass && !g_drvHudPass && (cam->flags & 1)) {
        s_camView[0] = ftol(cam->vpX), s_camView[1] = ftol(cam->vpY);
        s_camView[2] = ftol(cam->vpW), s_camView[3] = ftol(cam->vpH);
    }
    memcpy(cam->screen, s_ident, sizeof(s_ident));      /* 0x55e940 */
    cam->screen[0] = cam->vpW * 0.5f;
    cam->screen[5] = cam->vpH * -0.5f;
    cam->screen[12] = cam->vpX + cam->screen[0];
    cam->screen[13] = cam->vpH * 0.5f + cam->vpY;
    camGetDir(cam, dir);
    tf = (unsigned)(ftol(dir[0] * 127.0f + 128.0f) & 0xff) << 16 |
         (unsigned)(ftol(dir[1] * 127.0f + 128.0f) & 0xff) << 8 | (unsigned)(ftol(dir[2] * 127.0f + 128.0f) & 0xff);
    if (g_drvTFactor != tf) {
        d8SetRenderState(D8RS_TEXTUREFACTOR, tf);
        g_drvTFactor = tf;
    }
    if (g_drvCull != 2) {
        d8SetRenderState(D8RS_CULLMODE, 2);
        g_drvCull = 2;
    }
    s_cam = cam;
    s_waterCaptured = 0;            /* (the modern water pass: the frame is copied again in this pass) */
    if (!g_drvReflPass && !g_drvHudPass)    /* (SSAO, not in the original: the opaque draws leave their weights) */
        d8SsaoBegin();
    drvSetProjection(cam->zf / (cam->zf - cam->zn), cam->zf * cam->zn / (cam->zf - cam->zn));
}

/* @ 0x462f00 / 0x462f80  the whole screen again */
static void camEnd(void)
{
    s_cam = NULL;
    nrViewport(0, 0, nrWidth(), nrHeight());
    drvSetProjection(1.0f, 0.0f);
}

static void camEnd2(void)
{
    nrViewport(0, 0, nrWidth(), nrHeight());
    drvSetProjection(1.0f, 0.0f);
}

/* @ 0x467a30  (the shared buffers' frame counter) */
static void instBracket(int end)
{
    (void)end;
}

/* ---- the objects' buffers ---- */

/* @ 0x451260  the first face of a packet */
static int packetFace(const R3DOBJ *o, const R3DPACKET *p)
{
    (void)o;
    if (p->type == 0 || p->type == 1)
        return p->start;
    return -1;                      /* strip lists: no model has one */
}

/* (native renderer, Subsurface: skin, fur and the like get vertex normals too, smoothed over the vertices as they are now;
 * the object's light flag 0x40000 stays off, so it is drawn with the same light) */
static float (*s_softN)[3];
#define VNORM(o) (((o)->flags & 0x40000) | (nsssNormals(o) ? 0x40000 : 0))

/* @ 0x468bb0  the vertex kind of a shader entry: its first face's layers, the normals (object flag 0x40000), the
 * environment map (object flag 0x40000000 and the mode's 0x4000000) */
static int vertKind(const R3DOBJ *o, int shader)
{
    const R3DFACE *f;
    LAYERSETUP s;
    int fi, env = (o->flags & R3DF_ENV) && (modeFlags() & 0x4000000);
    fi = packetFace(o, &o->packets[o->shaders[shader].start]);
    if (fi < 0 || fi >= o->nFaces)
        return 6;
    f = &o->faces[fi];
    matSortLayers(f->nLayers, f->tex, (const unsigned *)f->slot, &s);
    if (o->draw & 0x4000000)
        return 15;
    switch (s.count) {
    case 0:
        return env ? 2 : VNORM(o) ? 10 : 1;
    case 1:
        return env ? 7 : (int)((VNORM(o) | 0x18000) >> 15);
    case 2:
        return env ? 8 : (int)((VNORM(o) | 0x20000) >> 15);
    case 3:
        return env ? 9 : (int)((VNORM(o) | 0x28000) >> 15);
    case 4:
        if (env) {
            logErr("d3d8rVBFindVertexFormat: ERROR: 4 layers and an environment map (%s)", o->name);
            return 9;
        }
        return (int)((VNORM(o) | 0x30000) >> 15);
    }
    logErr("d3d8rVBFindVertexFormat: ERROR: %i layers (%s)", s.count, o->name);
    return 6;
}

/* @ 0x468de0  the largest kind of the shader entries */
static int objKind(const R3DOBJ *o)
{
    int i, k = 0, v;
    for (i = 0; i < o->nShaders; i++) {
        v = vertKind(o, i);
        if (k <= v)
            k = v;
    }
    return k;
}

/* the fill procedures (0x468e20 ... 0x46a8c0): the corners of face fi; their number */
static int fillFace(const R3DOBJ *o, int fi, const VKIND *k, unsigned char *dst)
{
    const R3DFACE *f = &o->faces[fi];
    int c, l, nUV = f->nLayers < k->nUV ? f->nLayers : k->nUV;
    for (c = 0; c < f->n; c++) {
        float *v = (float *)(dst + c * k->stride);
        int vi = f->idx[c], p = 3;
        memcpy(v, o->verts[vi], 12);
        if (k->normal) {
            memcpy(v + 3, o->vnormals ? o->vnormals[vi] : s_softN ? s_softN[vi] : o->normals[fi], 12);
            p = 6;
        }
        ((unsigned *)v)[p++] = o->vcolor ? (unsigned)o->vcolor[vi] : 0xffffffffu;
        for (l = 0; l < k->nUV; l++, p += 2) {
            if (l < nUV && o->uvs) {
                int ui = f->uv[f->nAll * c + l];
                if (ui < o->nUVs) {
                    v[p] = o->uvs[ui][0];
                    v[p + 1] = o->uvs[ui][1];
                    continue;
                }
            }
            v[p] = v[p + 1] = 0.0f;
        }
        if (k->env >= 0) {          /* the environment coordinates come with the environment map */
            v[p] = v[p + 1] = v[p + 2] = 0.0f;
        }
    }
    return f->n;
}

static void hwFree(OBJHW *h)
{
    if (!h)
        return;
    nrMeshRelease(h->vb);
    memFree(h->start);
    memFree(h->count);
    memFree(h->istart);
    memFree(h->icount);
    memFree(h);
}

/* @ 0x468050 (0x467ac0 for objects without draw flag 0x800000)  the vertex buffer: made again when the kind, the
 * environment use or the size changes (what 0xa0000000 forces it), then filled packet by packet */
static int objUpdate(R3DOBJ *o, unsigned what)
{
    OBJHW *h = (OBJHW *)o->hw;
    int env = 0, corners = 0, tris = 0, i, kindNo, total = 0, itotal = 0, room = 0, smooth;
    unsigned char *dst;
    NSMOOTH sm;
    unsigned *idx;
    if (o->nFaces < 1 || o->nVerts < 1 || !o->packets || !o->shaders)
        return 0;
    if ((o->draw & 0x800000) && !s_warned) {
        s_warned = 1;
        logLevel(2, "drv3d: indexed objects (draw flag 0x800000, %s) drawn without indices\n", o->name);
    }
    if ((o->flags & R3DF_ENV) && (modeFlags() & 0x4000000))
        env = 3;
    else if (o->flags & 0x40000)
        env = 1;
    for (i = 0; i < o->nFaces; i++) {
        corners += o->faces[i].n;
        if (o->faces[i].n >= 3)
            tris += o->faces[i].n - 2;
    }
    room = corners;
    smooth = nsmoothWheel(o, &sm);  /* (native renderer SmoothGeometry, nsmooth.c: a wheel's faces cut finer) */
    for (i = 0; smooth && i < o->nFaces; i++)
        if (nsmoothFace(&sm, o, &o->faces[i])) {
            int nv, nt;
            nsmoothCount(&sm, o->faces[i].n, &nv, &nt);
            room += nv - o->faces[i].n;
            tris += nt - (o->faces[i].n - 2);
        }
    kindNo = objKind(o);
    if (kindNo == 0)
        kindNo = env == 3 ? 9 : 6;
    if (h && ((what & 0xa0000000u) || h->env != env || h->corners < corners || h->kindNo != kindNo ||
              h->room < room || h->idxRoom < tris * 3 ||
              h->nPackets != o->nPackets)) {
        hwFree(h);
        o->hw = h = NULL;
    }
    if (!h) {
        h = (OBJHW *)memCalloc(1, sizeof(OBJHW));
        if (!h)
            return 0;
        h->refs = 1;
        h->kindNo = kindNo;
        h->kind = &s_kinds[kindNo];
        h->env = env;
        h->corners = corners;
        h->room = room;
        h->idxRoom = tris * 3;
        h->nPackets = o->nPackets;
        h->start = (int *)memCalloc((size_t)o->nPackets + 1, sizeof(int));
        h->count = (int *)memCalloc((size_t)o->nPackets + 1, sizeof(int));
        h->istart = (int *)memCalloc((size_t)o->nPackets + 1, sizeof(int));
        h->icount = (int *)memCalloc((size_t)o->nPackets + 1, sizeof(int));
        if (h->kind->fvf != 0xffffffffu)
            h->vb = nrMeshCreate(h->kind->fvf, h->kind->stride, room, tris > 0 ? tris * 3 : 3);
        if (!h->start || !h->count || !h->istart || !h->icount || (h->kind->fvf != 0xffffffffu && !h->vb)) {
            logErr("ERROR: d3d8rObjUpdateCB_VB: can't create the buffer of %s", o->name);
            hwFree(h);
            return 0;
        }
        h->valid = 1;
        o->hw = h;
    }
    h->nFaces = o->nFaces;
    h->nVerts = o->nVerts;
    h->type = o->nFaces * 3 == corners ? 1 : 4;
    if (!h->vb)
        return 1;
    dst = (unsigned char *)nrMeshVertices(h->vb);
    idx = nrMeshIndices(h->vb);
    if (!dst || !idx)
        return 0;
    s_softN = !o->vnormals && nsssNormals(o) ? nsssSmooth(o) : NULL;
    for (i = 0; i < o->nPackets; i++) {
        const R3DPACKET *p = &o->packets[i];
        int f, first = packetFace(o, p);
        h->start[i] = total;
        h->istart[i] = itotal;
        for (f = first; first >= 0 && f < first + p->count && f < o->nFaces; f++) {
            int n, k;
            if (smooth && nsmoothFace(&sm, o, &o->faces[f])) {
                float corner[256 * 4];
                int nv, nt;
                nsmoothCount(&sm, o->faces[f].n, &nv, &nt);
                if (o->faces[f].n * h->kind->stride <= (int)sizeof(corner)) {
                    fillFace(o, f, h->kind, (unsigned char *)corner);
                    total += nsmoothFill(&sm, (const unsigned char *)corner, o->faces[f].n, h->kind->stride,
                                         h->kind->normal, dst + total * h->kind->stride, idx + itotal, (unsigned)total);
                    itotal += nt * 3;
                    continue;
                }
            }
            n = fillFace(o, f, h->kind, dst + total * h->kind->stride);
            /* (native) the face's fan as triangles (0, k, k + 1): the order of a Direct3D triangle fan */
            for (k = 1; k + 1 < n; k++) {
                idx[itotal++] = (unsigned)total;
                idx[itotal++] = (unsigned)(total + k);
                idx[itotal++] = (unsigned)(total + k + 1);
            }
            total += n;
        }
        h->count[i] = total - h->start[i];
        h->icount[i] = itotal - h->istart[i];
    }
    nrMeshCommit(h->vb);
    return 1;
}

/* (npropshadow.c gridLight) an object's vertex colours were changed: its buffer filled again */
void ndrvObjColours(R3DOBJ *o)
{
    if (o->hw)
        objUpdate(o, 0xffffffffu);
}

/* @ 0x4684a0 */
static int objRelease(R3DOBJ *o)
{
    OBJHW *h = (OBJHW *)o->hw;
    if (h && --h->refs < 1)
        hwFree(h);
    o->hw = NULL;
    return 0;
}

/* @ 0x467a60  dst takes src's buffers when their faces and vertices match (share: count the use) */
static int objShare(R3DOBJ *src, R3DOBJ *dst, int share)
{
    OBJHW *h = (OBJHW *)src->hw;
    if (src->nFaces > 0 && dst->nVerts > 0 && src->nFaces == dst->nFaces && src->nVerts == dst->nVerts && h) {
        if (share) {
            h->refs++;
            dst->hw = h;
        }
        return 1;
    }
    return 0;
}

/* @ 0x462ff0  the buffers before the draw */
static int objPreDraw(R3DOBJ *o, int first, int count)
{
    OBJHW *h = (OBJHW *)o->hw;
    (void)first;
    (void)count;
    if (!h || h->rebuild)
        objUpdate(o, 0xffffffffu);
    return 0;
}

/* ---- the shaders' materials and their pass procedures ---- */

/* the layer setup of 0x463360 (0xb4 bytes from the pool 0xe32b0c; the pass procedures get a pointer to it): the
 * sorted layers of matSortLayers (dwords [0x00] .. [0x28]: [1] BAS1 .. [16] DET4, [17] the environment texture,
 * [0x15] .. [0x24] the layer numbers, [37] the environment's texture coordinate set) and [41] the environment's
 * TEXTUREFACTOR. Offsets below are the original's. */
typedef struct SHSETUP {
    LAYERSETUP l;                   /* +0x00 */
    unsigned envTF;                 /* +0xa4 */
} SHSETUP;

#define S_BAS1(s) ((s)->l.tex[0])       /* +0x04 */
#define S_BAS2(s) ((s)->l.tex[1])       /* +0x08 */
#define S_LM1(s) ((s)->l.tex[4])        /* +0x14 */
#define S_ALP1(s) ((s)->l.tex[8])       /* +0x24 */
#define S_ENV(s) ((s)->l.tex[16])       /* +0x44 */
#define S_LBAS1(s) ((s)->l.layer[0])    /* +0x54 */
#define S_LBAS2(s) ((s)->l.layer[1])    /* +0x58 */
#define S_LALP1(s) ((s)->l.layer[4])    /* +0x64 */
#define S_LLM1(s) ((s)->l.layer[8])     /* +0x74 */
#define S_LENV(s) ((s)->l.layer[16])    /* +0x94 the environment's set (3) */

/* a pass procedure: (pass, draw flags, the object's colour +0x2fc, setup) -> 1 stop without drawing, 2 draw and go on,
 * else draw and stop */
typedef int (*PASSPROC)(int pass, unsigned flags, unsigned color, SHSETUP *s);
typedef int (*ENDPROC)(int passes, SHSETUP *s);

typedef struct SHMAT {              /* a shader entry's material (R3DSHADER +0x10; 0x18 bytes from the pool 0xe32b08) */
    unsigned unk00;
    PASSPROC setPass;               /* +0x04 */
    ENDPROC end;                    /* +0x08 */
    unsigned proc;                  /* (+0x0c is the draw 0x4636b0 for all; here the pass procedure's address, for the
                                     * log) */
    SHSETUP setup;                  /* +0x14 (a pointer to the copy in the original) */
} SHMAT;

/* the rebuild's mark of an entry that got no material (the original stores 0, then 0x463020 skips it); the entries
 * are selected again only when the object is marked 0x40000000 */
static SHMAT s_matNone;


static void tci(unsigned stage, int layer)
{
    TSS(stage, D8TSS_TEXCOORDINDEX, (unsigned)layer);
}

/* 0x46aeb0 + 0x46ad90: the texture on the stage with its address modes */
static void texBind(TEXTURE *t, int stage)
{
    drvTexSetSource(t, stage);
    drvTexAddress(t, stage);
}

static void tfactor(unsigned c)
{
    if (g_drvTFactor != c) {
        d8SetRenderState(D8RS_TEXTUREFACTOR, c);
        g_drvTFactor = c;
    }
}

/* the setup has the environment map and the mode allows it (VIDEO_EnvMap) */
static int envOn(const SHSETUP *s)
{
    return S_ENV(s) && (modeFlags() & 0x4000000);
}

/* the environment's cube on a stage: its coordinates the camera space reflection vector (the low word: the set
 * of the wrap mode, 3) */
static void envBind(const SHSETUP *s, int stage);

/* Reflections=realtime (not in the original): the car's realtime cube on the stage instead, its coordinates turned
 * from camera space into the world (the view's rotation transposed) and taken from the eye ray (LOCALVIEWER); the
 * stage's matrix and LOCALVIEWER go back at the end of the object (envCubeRestore) */
static void envCube(int stage)
{
    float v[16], m[16];
    if (!g_drvEnvCube || g_drvReflPass || stage < 0 || stage >= D8_STAGES)
        return;
    d8SetTexture((unsigned)stage, g_drvEnvCube);
    if (!s_envSaved)
        s_envSavedLV = d8GetRenderState(D8RS_LOCALVIEWER);
    if (!(s_envSaved & 1 << stage)) {
        d8GetTransform(D8TS_TEXTURE0 + stage, s_envSavedM[stage]);
        s_envSaved |= 1 << stage;
    }
    d8GetTransform(D8TS_VIEW, v);
    memcpy(m, s_ident, sizeof(m));
    m[0] = v[0], m[1] = v[4], m[2] = v[8];
    m[4] = v[1], m[5] = v[5], m[6] = v[9];
    m[8] = v[2], m[9] = v[6], m[10] = v[10];
    d8SetTransform(D8TS_TEXTURE0 + stage, m);
    d8SetRenderState(D8RS_LOCALVIEWER, 1);
}

static void envCubeRestore(void)
{
    int k;
    if (!s_envSaved)
        return;
    for (k = 0; k < D8_STAGES; k++)
        if (s_envSaved & 1 << k)
            d8SetTransform(D8TS_TEXTURE0 + k, s_envSavedM[k]);
    d8SetRenderState(D8RS_LOCALVIEWER, s_envSavedLV);
    s_envSaved = 0;
}

static void envBind(const SHSETUP *s, int stage)
{
    texBind(S_ENV(s), stage);
    tci((unsigned)stage, (int)((unsigned)S_LENV(s) | D8TCI_CAMERASPACEREFLECTIONVECTOR));
    envCube(stage);
}

/* BAS1 has no alpha (texture state bit 4, TEXS_ALPHA): the environment's strength is TEXTUREFACTOR's alpha;
 * else BAS1's alpha */
static int envByTFactor(const SHSETUP *s)
{
    return !S_BAS1(s) || !(S_BAS1(s)->state & TEXS_ALPHA);
}

/* @ 0x463e70  BAS1 + ALP1 + BAS2 (+ LM_1): pass 0 BAS1 x ALP1 opaque, pass 1 + BAS2 x (1 - ALP1) (ONE, ONE), pass 2
 * x LM (ZERO, SRCCOLOR): (BAS1 m + BAS2 (1 - m)) LM, m = ALP1.rgb. The fog: with the fog on and no light map (or no
 * light map option) FOGCOLOR is halved for passes 0 and 1, whose sum then has it once; else the fog is switched off
 * in pass 0 and, unless the object is blended (draw flag 1), applied by pass 3 (the white texture, FOGCOLOR black,
 * ZERO / SRCCOLOR: x f) and pass 4 (the black texture, FOGCOLOR again, ONE / ONE: + (1 - f) FOGCOLOR) */
static int passBas2Alp(int pass, unsigned flags, unsigned color, SHSETUP *s)
{
    (void)color;
    switch (pass) {
    case 0:
        s_fogColor = 0;
        s_fogColorSet = 0;
        if (drvGetFog()) {
            if (!S_LM1(s) || !(modeFlags() & 0x80000)) {
                s_fogColorSet = 1;
                s_fogColor = d8GetRenderState(D8RS_FOGCOLOR);
                d8SetRenderState(D8RS_FOGENABLE, 1);
                d8SetRenderState(D8RS_FOGCOLOR, s_fogColor >> 1 & 0x7f7f7f7fu);
            } else {
                s_fogOff = drvSetFog(0);
            }
        }
        texBind(S_BAS1(s), 0);
        texBind(S_ALP1(s), 1);
        drvSetTexStages(0x21000);
        drvSetBlendMode(0);
        tci(0, S_LBAS1(s));
        tci(1, S_LALP1(s));
        if (S_BAS2(s))
            return 2;
        break;
    case 1:
        if (!S_BAS2(s))
            return 1;
        drvSetTexStages(0x21000);
        texBind(S_BAS2(s), 0);
        texBind(S_ALP1(s), 1);
        tci(0, S_LBAS2(s));
        tci(1, S_LALP1(s));
        TSS(1, D8TSS_COLORARG1, 0x12);      /* TEXTURE | COMPLEMENT */
        drvSetBlendMode(6);
        if (S_ENV(s) && (modeFlags() & 0x4000000))
            return 2;
        if (S_LM1(s) && (modeFlags() & 0x80000))
            return 2;
        break;
    case 2:
        if (!S_LM1(s))
            return 1;
        drvSetTexStages(0);
        TSS(1, D8TSS_COLOROP, 1);
        TSS(1, D8TSS_ALPHAOP, 1);
        drvSetBlendMode(1);
        texBind(S_LM1(s), 0);
        tci(0, S_LLM1(s));
        if (!(flags & 1) && s_fogOff)
            return 2;
        break;
    case 3:
        s_fogColor = d8GetRenderState(D8RS_FOGCOLOR);
        d8SetRenderState(D8RS_FOGENABLE, 1);
        d8SetRenderState(D8RS_FOGCOLOR, 0xff000000u);
        s_fogColorSet = 1;
        drvSetTexStages(0);
        TSS(1, D8TSS_COLOROP, 1);
        TSS(1, D8TSS_ALPHAOP, 1);
        drvSetBlendMode(1);
        texBind(g_texWhite, 0);
        return 2;
    case 4:
        d8SetRenderState(D8RS_FOGENABLE, 1);
        d8SetRenderState(D8RS_FOGCOLOR, s_fogColor);
        drvSetTexStages(0);
        TSS(1, D8TSS_COLOROP, 1);
        TSS(1, D8TSS_ALPHAOP, 1);
        drvSetBlendMode(6);
        texBind(g_texBlack, 0);
        break;
    default:
        return 1;
    }
    return 0;
}

/* @ 0x4643b0  the end of 0x463e70: FOGENABLE 1 and FOGCOLOR back when the colour was changed, then the fog switch
 * that pass 0 replaced (0x461970) */
static int endBas2Alp(int passes, SHSETUP *s)
{
    (void)passes;
    (void)s;
    if (s_fogColorSet) {
        d8SetRenderState(D8RS_FOGENABLE, 1);
        d8SetRenderState(D8RS_FOGCOLOR, s_fogColor);
        s_fogColor = 0;
        s_fogColorSet = 0;
    }
    if (s_fogOff)
        drvSetFog(s_fogOff);
    return 1;
}

/* the fog off for draw flag 0x20 (0x464e50 / 0x465270 pass 0): FOGENABLE 0 directly, the switch kept for the end */
static void fogOffFor0x20(unsigned flags)
{
    if ((flags & 0x20) && drvGetFog()) {
        s_fogRaw = 1;
        s_fogOff2 = drvGetFog();
        d8SetRenderState(D8RS_FOGENABLE, 0);
    }
}

/* @ 0x465aa0  the environment pass after a lightmapped base (pass 1 of 0x464e50): blend 3 (SRCALPHA / ONE), stage
 * 0 colour = its texture (overridden by stage 1), alpha = TFACTOR x DIFFUSE (TFACTOR = the environment's), or BAS1's
 * alpha x DIFFUSE with BAS1 bound again when it has alpha; stage 1 colour = the cube, alpha = CURRENT: the frame
 * gets cube x strength added */
static int passEnv(SHSETUP *s)
{
    drvSetBlendMode(3);
    TSS(0, D8TSS_COLOROP, 2);
    TSS(0, D8TSS_COLORARG1, 2);
    if (envByTFactor(s)) {
        tfactor(s->envTF);
        TSS(0, D8TSS_ALPHAOP, 4);
        TSS(0, D8TSS_ALPHAARG1, 3);
        TSS(0, D8TSS_ALPHAARG2, 0);
    } else {
        TSS(0, D8TSS_ALPHAOP, 4);
        TSS(0, D8TSS_ALPHAARG1, 2);
        TSS(0, D8TSS_ALPHAARG2, 0);
        texBind(S_BAS1(s), 0);
        tci(0, S_LBAS1(s));
    }
    TSS(1, D8TSS_COLOROP, 2);
    TSS(1, D8TSS_COLORARG1, 2);
    TSS(1, D8TSS_ALPHAOP, 2);
    TSS(1, D8TSS_ALPHAARG1, 1);
    envBind(s, 1);
    return 0;
}

/* @ 0x464e50  BAS1 (+ LM_1), or LM_1 alone: BAS1 on stage 0 (the white texture without it), the light map on stage 1
 * with flag 0x1000, the blend of the draw flags, TEXTUREFACTOR = the object's colour with draw flag 0x100.
 * The environment map: without a light map in the same pass (flag 0x4000: stage 1 MODULATEALPHA_ADDCOLOR(CURRENT,
 * cube): BAS1 x DIFFUSE + strength x cube; the strength TFACTOR.a = the environment's (stage 0's alpha, the result's
 * alpha the vertex colour's) or BAS1's alpha), with a light map as pass 1 (0x465aa0). Draw flag 0x20 (TRANSPnnnS:
 * the 2x modulated tyre traces) draws without fog (end 0x4658b0) */
static int passBasLightmap(int pass, unsigned flags, unsigned color, SHSETUP *s)
{
    int env = 0;
    if (pass != 0) {
        if (pass != 1 || !S_ENV(s))
            return 1;
        return passEnv(s);
    }
    if (!S_BAS1(s)) {
        texBind(g_texWhite, 0);
    } else {
        texBind(S_BAS1(s), 0);
        tci(0, S_LBAS1(s));
    }
    if (!S_LM1(s)) {
        if (envOn(s)) {
            env = 1;
            flags |= 0x4000;
        }
        flags &= ~0x1000u;
    } else {
        texBind(S_LM1(s), 1);
        tci(1, S_LLM1(s));
        flags |= 0x1000;
    }
    fogOffFor0x20(flags);
    drvBlendFlags(flags);
    if (flags & 0x100)
        tfactor(color);
    if (env) {
        drvSetTexStages(flags & 0x5720);
        if (envByTFactor(s)) {
            tfactor(s->envTF);
            TSS(0, D8TSS_ALPHAOP, 2);
            TSS(0, D8TSS_ALPHAARG1, 3);
            TSS(1, D8TSS_ALPHAOP, 2);
            TSS(1, D8TSS_ALPHAARG1, 0);
        }
        envBind(s, 1);
        return 0;
    }
    drvSetTexStages(flags & 0x1720);
    if (S_BAS1(s))
        tci(0, S_LBAS1(s));
    if (S_LM1(s))
        tci(1, S_LLM1(s));
    if (envOn(s))
        return 2;                   /* a light map and the environment: pass 1 */
    return 0;
}

/* @ 0x4658b0  the end of 0x464e50 / 0x465270 with draw flag 0x20: FOGENABLE 1 again when pass 0 cleared it, then
 * the fog switch (0x461970) */
static int endBasFog(int passes, SHSETUP *s)
{
    (void)passes;
    (void)s;
    if (s_fogRaw) {
        d8SetRenderState(D8RS_FOGENABLE, 1);
        s_fogRaw = 0;
    }
    if (s_fogOff2)
        drvSetFog(s_fogOff2);
    return 1;
}

/* @ 0x465910  no texture: the vertex colour (TEXTUREFACTOR with draw flag 0x100), no blending */
static int passNoTexture(int pass, unsigned flags, unsigned color, SHSETUP *s)
{
    (void)s;
    if (pass != 0)
        return 1;
    drvBlendFlags(2);
    TSS(0, D8TSS_COLOROP, 2);
    TSS(0, D8TSS_ALPHAOP, 2);
    if (!(flags & 0x100)) {
        TSS(0, D8TSS_COLORARG1, 0);
        TSS(0, D8TSS_ALPHAARG1, 0);
    } else {
        tfactor(color);
        TSS(0, D8TSS_COLORARG1, 3);
        TSS(0, D8TSS_ALPHAARG1, 3);
    }
    TSS(1, D8TSS_COLOROP, 1);
    TSS(1, D8TSS_ALPHAOP, 1);
    return 0;
}

/* @ 0x464980  BAS1 + ALP1 (the coast strips): BAS1's colour, alpha = BAS1.a x ALP1.a (stage 1 SELECTARG1 CURRENT,
 * ALPHAOP MODULATE CURRENT x TEXTURE), the blend of the draw flags. rendSetTexStages sets stage 0's coordinate set
 * back to 0 after the BAS1 layer was set (sic), and stage 1 ends with set 1. Pass 1 (objects with the environment
 * map; no level's coast strip has one): blend 3 (SRCALPHA / ONE), the cube on stage 0 (colour and alpha x TFACTOR),
 * the mask on stage 1: colour = DIFFUSE x CURRENT, alpha = DIFFUSE x mask: cube x vertex colour x vertex alpha x
 * mask added (TFACTOR's alpha does not reach the result) */
static int passBasAlp(int pass, unsigned flags, unsigned color, SHSETUP *s)
{
    if (pass == 1) {
        if (!S_ENV(s))
            return 1;
        drvSetBlendMode(3);
        texBind(S_ENV(s), 0);
        tci(0, S_LENV(s));
        tci(0, (int)((unsigned)S_LENV(s) | D8TCI_CAMERASPACEREFLECTIONVECTOR));
        envCube(0);                 /* (Reflections=realtime) */
        texBind(S_ALP1(s), 1);
        tci(1, S_LALP1(s));
        tfactor(s->envTF);
        TSS(0, D8TSS_COLOROP, 4);
        TSS(0, D8TSS_COLORARG1, 2);
        TSS(0, D8TSS_COLORARG2, 3);
        TSS(0, D8TSS_ALPHAOP, 4);
        TSS(0, D8TSS_ALPHAARG1, 2);
        TSS(0, D8TSS_ALPHAARG2, 3);
        TSS(1, D8TSS_COLOROP, 4);
        TSS(1, D8TSS_COLORARG1, 0);
        TSS(1, D8TSS_COLORARG2, 1);
        TSS(1, D8TSS_ALPHAOP, 4);
        TSS(1, D8TSS_ALPHAARG1, 0);
        TSS(1, D8TSS_ALPHAARG2, 2);
        return 0;
    }
    if (pass != 0)
        return 1;
    texBind(S_BAS1(s), 0);
    tci(0, S_LBAS1(s));
    texBind(S_ALP1(s), 1);
    tci(1, S_LALP1(s));
    drvBlendFlags(flags);
    if (flags & 0x100)
        tfactor(color);
    drvSetTexStages(flags & 0x700);
    TSS(1, D8TSS_COLOROP, 2);
    TSS(1, D8TSS_COLORARG1, 1);
    TSS(1, D8TSS_ALPHAOP, 4);
    TSS(1, D8TSS_ALPHAARG1, 1);
    TSS(1, D8TSS_ALPHAARG2, 2);
    tci(1, 1);
    if (S_ENV(s) && (modeFlags() & 0x4000000))
        return 2;
    return 0;
}

/* @ 0x464620  BAS1 + BAS2 weighted by the vertex colour: pass 0 BAS1 x DIFFUSE opaque, pass 1 + BAS2 x (1 - DIFFUSE)
 * (ONE, ONE), BAS2 with BAS1's coordinate set (sic) */
static int passBas2Blend(int pass, unsigned flags, unsigned color, SHSETUP *s)
{
    (void)flags;
    (void)color;
    if (pass == 0) {
        texBind(S_BAS1(s), 0);
        tci(0, S_LBAS1(s));
        TSS(0, D8TSS_COLOROP, 4);
        TSS(0, D8TSS_COLORARG1, 2);
        TSS(0, D8TSS_COLORARG2, 0);
        TSS(1, D8TSS_COLOROP, 1);
        TSS(0, D8TSS_ALPHAOP, 2);
        TSS(0, D8TSS_ALPHAARG1, 2);
        TSS(0, D8TSS_ALPHAARG2, 0);
        TSS(1, D8TSS_ALPHAOP, 1);
        drvSetBlendMode(0);
        return 2;
    }
    if (pass == 1 && S_BAS2(s)) {
        TSS(0, D8TSS_COLOROP, 4);
        TSS(0, D8TSS_COLORARG1, 2);
        TSS(0, D8TSS_COLORARG2, 0x10);      /* DIFFUSE | COMPLEMENT */
        TSS(1, D8TSS_COLOROP, 1);
        TSS(0, D8TSS_ALPHAOP, 4);
        TSS(0, D8TSS_ALPHAARG1, 2);
        TSS(0, D8TSS_ALPHAARG2, 0x10);
        TSS(1, D8TSS_ALPHAOP, 1);
        texBind(S_BAS2(s), 0);
        tci(0, S_LBAS1(s));
        drvSetBlendMode(6);
        return 0;
    }
    return 1;
}

/* @ 0x464440  BAS1 + BAS2 on two stages (draw flag 0x1000000: stage 1 MODULATE, 0x2000000: ADD) */
static int passBas2Stages(int pass, unsigned flags, unsigned color, SHSETUP *s)
{
    (void)color;
    if (pass != 0)
        return 1;
    texBind(S_BAS1(s), 0);
    tci(0, S_LBAS1(s));
    texBind(S_BAS2(s), 1);
    tci(1, S_LBAS2(s));
    drvSetTexStages(flags & 0x1720);
    drvBlendFlags(flags);
    TSS(1, D8TSS_ALPHAOP, 4);
    if (flags & 0x1000000)
        TSS(1, D8TSS_COLOROP, 4);
    else if (flags & 0x2000000)
        TSS(1, D8TSS_COLOROP, 7);
    TSS(1, D8TSS_COLORARG1, 1);
    TSS(1, D8TSS_COLORARG2, 2);
    TSS(1, D8TSS_ALPHAARG1, 1);
    TSS(1, D8TSS_ALPHAARG2, 2);
    return 0;
}

/* @ 0x465270  BAS1 of a coloured instance (no light map, draw flag 0x100): white x DIFFUSE x TFACTOR on stage 0, x BAS1
 * on stage 1, the blend of the draw flags without 0x1000. With the environment map (flag 0x4000): BAS1 (or white)
 * on stage 0 (x TFACTOR with draw flag 0x100), stage 1 MODULATEALPHA_ADDCOLOR(CURRENT, cube); BAS1 without alpha:
 * TFACTOR = the environment's alpha with the object's rgb, the strength its alpha, the result's alpha the vertex
 * colour's; with alpha: TFACTOR = the environment's, stage 0 = TFACTOR x BAS1 in colour and alpha (sic: the
 * object's colour is not used then). Draw flag 0x20: no fog (as 0x464e50) */
static int passLitBase(int pass, unsigned flags, unsigned color, SHSETUP *s)
{
    TEXTURE *t;
    int env = 0;
    if (pass != 0 || S_LM1(s))
        return 1;
    if (envOn(s)) {
        env = 1;
        flags |= 0x4000;
    }
    fogOffFor0x20(flags);
    drvBlendFlags(flags & ~0x1000u);
    if (flags & 0x100)
        tfactor(color);
    if (env) {
        texBind(S_BAS1(s) ? S_BAS1(s) : g_texWhite, 0);
        drvSetTexStages(flags & 0x4720);
        if (envByTFactor(s)) {
            tfactor((s->envTF & 0xff000000u) | (color & 0xffffffu));
            TSS(0, D8TSS_ALPHAOP, 2);
            TSS(0, D8TSS_ALPHAARG1, 3);
            TSS(1, D8TSS_ALPHAOP, 2);
            TSS(1, D8TSS_ALPHAARG1, 0);
        } else {
            tfactor(s->envTF);
            TSS(0, D8TSS_ALPHAOP, 4);
            TSS(0, D8TSS_ALPHAARG1, 3);
            TSS(0, D8TSS_ALPHAARG2, 2);
            TSS(0, D8TSS_COLOROP, 4);
            TSS(0, D8TSS_COLORARG1, 3);
            TSS(0, D8TSS_COLORARG2, 2);
        }
        envBind(s, 1);
        return 0;
    }
    t = S_BAS1(s) ? S_BAS1(s) : g_texWhite;
    drvTexSetSource(t, 1);
    drvTexAddress(t, 1);
    tci(1, S_LBAS1(s));
    texBind(g_texWhite, 0);
    TSS(0, D8TSS_ALPHAOP, 4);
    TSS(0, D8TSS_ALPHAARG1, 0);
    TSS(0, D8TSS_ALPHAARG2, 3);
    TSS(0, D8TSS_COLOROP, 4);
    TSS(0, D8TSS_COLORARG1, 0);
    TSS(0, D8TSS_COLORARG2, 3);
    TSS(1, D8TSS_ALPHAOP, 4);
    TSS(1, D8TSS_ALPHAARG1, 2);
    TSS(1, D8TSS_ALPHAARG2, 1);
    TSS(1, D8TSS_COLOROP, 4);
    TSS(1, D8TSS_COLORARG1, 2);
    TSS(1, D8TSS_COLORARG2, 1);
    if (S_BAS1(s))
        tci(0, S_LBAS1(s));
    if (S_ENV(s) && (modeFlags() & 0x4000000))
        return 1;
    return 0;
}

/* @ 0x50ce70  "mov eax, 1; ret", shared with 13 other callers: BAS1 + BAS2 + LM_1 without ALP1 is not drawn */
static int passNone(int pass, unsigned flags, unsigned color, SHSETUP *s)
{
    (void)pass;
    (void)flags;
    (void)color;
    (void)s;
    return 1;
}

/* Interim: the vertex shader path of draw flag 0x4000000 (0x465db0 / 0x466020, the game's own objects of vertex kind
 * 15, which have no buffer here) as the old base pass: the setup's base texture and light map through the polygons'
 * material state 0x45c410 */
static int passInterimBase(int pass, unsigned flags, unsigned color, SHSETUP *s)
{
    RENDMAT m;
    (void)color;
    if (pass != 0)
        return 1;
    memset(&m, 0, sizeof(m));
    m.nLayers = s->l.count;
    m.flags = flags & 0x37;
    if (S_LM1(s))
        m.flags |= 0x1000;
    m.setup = &s->l;
    drvSetState(&m);
    if (S_LBAS1(s) >= 0)
        tci(0, S_LBAS1(s));
    if (S_LLM1(s) >= 0)
        tci(1, S_LLM1(s));
    return 0;
}

/* the first use of each pass procedure in the log (not in the original) */
static void logProc(const R3DOBJ *o, const SHMAT *m, int interim)
{
    static unsigned seen[12];
    int i;
    for (i = 0; i < 12 && seen[i]; i++)
        if (seen[i] == m->proc)
            return;
    if (i == 12)
        return;
    seen[i] = m->proc;
    if (interim)
        logLevel(2, "drv3d: pass procedure 0x%x not rebuilt (%s): the interim base pass\n", m->proc, o->name);
    else
        logLevel(5, "drv3d: pass procedure 0x%x first used by %s\n", m->proc, o->name);
}

/* @ 0x463360  d3d8rShaderSelect: the pass procedures of shader entry i by the layers of its first face (0x451260,
 * matSortLayers 0x46fa50) and the draw flags; the material keeps a copy of the sorted layers. Object flag 0x40000000
 * with option 0x4000000: the environment map, [17] = obj+0x300 or 0x7ddb2c, [37] = 3, [41] = obj+0x304 (here the
 * cube `cubemap_racer` always: no writer of obj+0x300 was found, the rebuild's field is not a pointer) */
static int shaderSelect(R3DOBJ *o, int i)
{
    static int logged;
    R3DSHADER *sh = &o->shaders[i];
    SHMAT *m;
    SHSETUP *s;
    const R3DFACE *f;
    unsigned draw = o->draw;
    int fi;
    if (sh->material) {
        logErr("_d3d8rShaderSelect: ERROR: matShader already selected for object %s, shader = %d", o->name, i);
        return 0;
    }
    fi = sh->start < o->nPackets ? packetFace(o, &o->packets[sh->start]) : -1;
    if (fi < 0 || fi >= o->nFaces) {
        sh->material = &s_matNone;
        return 0;
    }
    m = (SHMAT *)memCalloc(1, sizeof(SHMAT));
    if (!m)
        return 0;
    s = &m->setup;
    f = &o->faces[fi];
    matSortLayers(f->nLayers, f->tex, (const unsigned *)f->slot, &s->l);
    /* (Reflections=off, not in the original: no environment texture, so no environment layer) */
    if ((o->flags & R3DF_ENV) && (modeFlags() & 0x4000000) && g_modern.reflections != REFL_OFF) {
        S_ENV(s) = g_texCubeRacer;
        S_LENV(s) = 3;
        s->envTF = (unsigned)o->unk304;
        if (logged < 24) {          /* (the rebuild's log) */
            logged++;
            logLevel(5, "drv3d: environment map on %s, shader %i (TEXTUREFACTOR 0x%08x, cube %s)\n", o->name, i,
                     s->envTF, g_texCubeRacer ? g_texCubeRacer->name : "none");
        }
    }
    if (draw & 0x4000000) {
        m->setPass = passInterimBase;       /* 0x465db0, end 0x466020 */
        m->proc = 0x465db0;
        sh->material = m;
        logProc(o, m, 1);
        return 1;
    }
    if (!S_BAS1(s)) {
        if (!S_LM1(s)) {
            if (s->l.count) {
                memFree(m);
                sh->material = &s_matNone;
                return 0;
            }
            m->setPass = passNoTexture;
            m->proc = 0x465910;
            goto done;
        }
        m->setPass = passBasLightmap;
        m->proc = 0x464e50;
    } else if (S_BAS2(s) && S_ALP1(s)) {
        m->setPass = passBas2Alp;
        m->end = endBas2Alp;
        m->proc = 0x463e70;
        goto done;
    } else if (S_BAS2(s) && S_LM1(s)) {
        m->setPass = passNone;
        m->proc = 0x50ce70;
        goto done;
    } else if (S_BAS2(s)) {
        if (!(draw & 0x1000000)) {
            m->setPass = passBas2Blend;
            m->proc = 0x464620;
        } else {
            m->setPass = passBas2Stages;
            m->proc = 0x464440;
        }
        goto done;
    } else if (S_ALP1(s)) {
        m->setPass = passBasAlp;
        m->proc = 0x464980;
        goto done;
    } else if (!S_LM1(s) && o->inst && (draw & 0x100)) {
        m->setPass = passLitBase;
        m->proc = 0x465270;
    } else {
        m->setPass = passBasLightmap;
        m->proc = 0x464e50;
    }
    if (o->draw & 0x20)
        m->end = endBasFog;
done:
    sh->material = m;
    logProc(o, m, 0);
    return 1;
}

/* @ 0x463640  the entry's material back to the pools */
static int shaderFree(R3DOBJ *o, int i)
{
    SHMAT *m = (SHMAT *)o->shaders[i].material;
    if (m) {
        if (m != &s_matNone)
            memFree(m);
        o->shaders[i].material = NULL;
    }
    return 1;
}

/* @ 0x468b40  the entry's material chosen again; a changed vertex kind remakes the buffer */
static int shaderReselect(R3DOBJ *o, int i)
{
    int before = vertKind(o, i), r;
    shaderFree(o, i);
    r = shaderSelect(o, i);
    if (r && vertKind(o, i) != before)
        rendObjMark(o, 0x20000000u);
    return r;
}

/* @ 0x4635c0  d3d8rShaderChangeObjColor: the environment's TEXTUREFACTOR from the object (+0x304) */
static int shaderColor(R3DOBJ *o, int i)
{
    SHMAT *m = (SHMAT *)o->shaders[i].material;
    if (!m) {
        logErr("_d3d8rShaderChangeObjColor: ERROR: matShader has not been allocated");
        return 0;
    }
    if (m == &s_matNone)            /* (the original logs the error above for these too) */
        return 0;
    if ((o->dirty & 0x20) && (o->flags & R3DF_ENV) && (modeFlags() & 0x4000000))
        m->setup.envTF = (unsigned)o->unk304;
    return 1;
}

/* @ 0x468a60  the shaders' material procedures: 0 colour, 1 select again, 2 (0x50ce70: nothing), 3 free; for one
 * entry or all (-1) */
static int shaderProc(int op, R3DOBJ *o, int shader)
{
    int i;
    if (shader == -1) {
        for (i = 0; i < o->nShaders; i++) {
            switch (op) {
            case 0:
                shaderColor(o, i);
                break;
            case 1:
                shaderReselect(o, i);
                break;
            case 2:
                break;
            case 3:
                shaderFree(o, i);
                break;
            default:
                return 0;
            }
        }
        return 1;
    }
    if (shader < 0 || shader >= o->nShaders)
        return 0;
    switch (op) {
    case 1:
        shaderReselect(o, shader);
        return 1;
    case 2:
        return 1;
    case 3:
        shaderFree(o, shader);
        return 1;
    }
    return 0;
}

/* @ 0x4636b0  the draw of a shader entry (material +0x0c): its packets - one triangle list, or a fan per face, in
 * the original; here their indices are one list (objUpdate), and the entry's packets follow each other in it, so
 * the entry is one indexed draw */
static void drawEntry(const R3DOBJ *o, const OBJHW *h, const R3DSHADER *sh)
{
    int first = sh->start, last = sh->start + sh->count;
    (void)o;
    if (first < 0)
        first = 0;
    if (last > h->nPackets)
        last = h->nPackets;
    if (first >= last)
        return;
    nrDrawMesh(h->vb, h->istart[first], h->istart[last - 1] + h->icount[last - 1] - h->istart[first]);
}

/* ---- the projected light / shadow polygons of an object (research\graphics\shadows.md section 4) ---- */

typedef struct DYNVERT {            /* 0x30 bytes: FVF 0x442 = XYZ | DIFFUSE | TEX4 */
    float pos[3];                   /* +0x00 */
    unsigned color;                 /* +0x0c */
    float uv[4][2];                 /* +0x10 (only the sets 0 and 1 are written) */
} DYNVERT;

#define DYN_VERTS 2500              /* 0x9c4 */

static int s_dynPolys;              /* 0xe32ad0 the polygons counted */

/* @ 0x463c50  n vertices as one triangle fan through the dynamic buffer: z bias 4, stream and FVF 0x442, the draw, z
 * bias 0 (native: the renderer's own ring of vertices drawn once, nrDrawUser) */
static void drawDynPoly(int n, const DYNVERT *v)
{
    if (g_drvZBias != 4) {
        d8SetRenderState(D8RS_ZBIAS, 4);
        g_drvZBias = 4;
    }
    nrWorld(s_ident);
    nrDrawUser(0x442, (int)sizeof(DYNVERT), NRPT_TRIANGLEFAN, v, n);
    if (g_drvZBias != 0) {
        d8SetRenderState(D8RS_ZBIAS, 0);
        g_drvZBias = 0;
    }
}

/* @ 0x466350  after an object with render flag 0x8000 (0x45a0a0): per face its corners in the world (through the
 * object's matrix unless flag 0x10), every source of the object's slot that projects onto it (0x45a170, at most
 * 30, drawn last to first) as one polygon: colour = the source's rgb x |intensity| with the source's alpha, the
 * projected texture coordinates through the source's matrix, the states by the source's type:
 *  3 shadow: blend mode 4 (ZERO / INVSRCCOLOR), stage setup 0, the source's texture or `sh_char`, TEXTUREFACTOR
 *    white, stage 0 alpha = the texture's: the frame is multiplied by 1 - texture x colour;
 *  1 light spot: the material state 0x45c410 with flags 5 and `shex_wht`;
 *  2: flags 0x1005, the face's own first texture with its own coordinates on stage 0 and `shex_wht_inv` (as a
 *    light map, state bit 0x10 for the call) with the projected ones on stage 1.
 * Z bias 3 and no z write around it; the fog is off meanwhile. The world transform is the identity (the caller).
 * Differences: the original's frame has room for 4 vertices and 8 corners per hit record (a face of 5 or more
 * corners makes vertex 4 overwrite the first record there); here a face has up to 20 corners and its own
 * buffers. The types 1 and 2 are ported and have no caller yet (the road car, 0x5170c0). */
static void objDrawLights(R3DOBJ *o)
{
    static SHDHIT hits[30];
    static int warned;
    RENDMAT mat;
    DYNVERT v[20];
    CPOLY poly;
    int fog;
    int f, i, k, cnt;
    if (!(o->flags & R3DF_LIT))
        return;
    if (!o->faces || !o->normals || !o->verts)  /* (the rebuild's guard) */
        return;
    memset(&mat, 0, sizeof(mat));
    if (g_drvZBias != 3) {
        d8SetRenderState(D8RS_ZBIAS, 3);
        g_drvZBias = 3;
    }
    drvSetZWrite(0);
    /* (modern, not in the original: a converted PS2 level's face, objVertexLit, winds the other way round than its
     * projected polygon, which the object's cull mode then dropped - no blob shadow of a car or a creature showed on
     * the PS2 levels, 2026-12-04; the polygon lies on its face, so both sides may be drawn) */
    if (g_drvCull != 1 && objVertexLit(o)) {
        d8SetRenderState(D8RS_CULLMODE, 1);
        g_drvCull = 1;
    }
    fog = drvSetFog(0);             /* 0x4663a8 */
    for (f = 0; f < o->nFaces; f++) {
        const R3DFACE *fc = &o->faces[f];
        int n = fc->n;
        if (n < 3 || n > 20)            /* (the rebuild's guard: the polygon record holds 20 corners) */
            continue;
        poly.n = n;
        for (k = 0; k < n; k++) {
            const float *p = o->verts[fc->idx[k]];
            if (o->flags & 0x10)
                memcpy(poly.v[k], p, 12);
            else
                vecXform(p, poly.v[k], o->world);   /* (inlined in the original: every partial sum stored) */
        }
        if (!rendObjLightNext(o, f, &poly, o->normals[f], &hits[0], 1))
            continue;
        for (cnt = 0; cnt < 0x1d;)
            if (!rendObjLightNext(o, f, &poly, o->normals[f], &hits[++cnt], 0))
                break;
        if (n > 4 && !warned) {
            warned = 1;
            logLevel(5, "drv3d: a lit face with %i corners (%s face %i): the original's frame holds 4\n", n,
                     o->name, f);
        }
        for (i = cnt - 1; i >= 0; i--) {
            const SHDHIT *h = &hits[i];
            const SHDSOURCE *src = &g_shdSources[h->src];
            double in = fabs((double)h->intensity);
            unsigned c = src->color, col;
            TEXTURE *t;
            col = ((unsigned)(int)((double)((c >> 16) & 0xff) * in) & 0xff) << 16 |     /* __ftol 0x547e2c */
                  ((unsigned)(int)((double)((c >> 8) & 0xff) * in) & 0xff) << 8 |
                  ((unsigned)(int)((double)(c & 0xff) * in) & 0xff) | (c & 0xff000000u);
            memset(v, 0, sizeof(DYNVERT) * (size_t)n);  /* (the unused sets are not written in the original) */
            switch (src->type) {
            case SHD_SHADOW:
                drvSetBlendMode(4);
                drvSetTexStages(0);
                t = src->tex ? src->tex : g_shdTexChar;
                drvUseTexture(t);
                tfactor(0xffffffffu);
                TSS(0, D8TSS_ALPHAOP, 2);
                TSS(0, D8TSS_ALPHAARG1, 2);
                for (k = n - 1; k >= 0; k--) {
                    v[k].color = col;
                    memcpy(v[k].pos, poly.v[k], 12);
                    v[k].uv[0][0] = h->uv[k][0];
                    v[k].uv[0][1] = h->uv[k][1];
                }
                break;
            case SHD_SPOT2:
                mat.flags = 0x1005;
                mat.nLayers = 2;
                mat.layer[0] = fc->tex[0];
                mat.slot[0] = 0;
                mat.layer[1] = g_shdTexSpotInv;
                mat.slot[1] = 0x10;
                if (g_shdTexSpotInv)                /* (the original reads the texture without a test) */
                    g_shdTexSpotInv->state |= 0x10;
                drvSetState(&mat);
                if (g_shdTexSpotInv)
                    g_shdTexSpotInv->state &= ~0x10u;
                for (k = n - 1; k >= 0; k--) {
                    const float *uv = o->uvs[fc->uv[fc->nAll * k]];
                    v[k].color = col;
                    memcpy(v[k].pos, poly.v[k], 12);
                    v[k].uv[0][0] = uv[0];
                    v[k].uv[0][1] = uv[1];
                    v[k].uv[1][0] = h->uv[k][0];
                    v[k].uv[1][1] = h->uv[k][1];
                }
                break;
            case SHD_SPOT:
                mat.flags = 5;
                mat.nLayers = 1;
                mat.layer[0] = g_shdTexSpot;
                mat.slot[0] = 0;
                drvSetState(&mat);
                for (k = n - 1; k >= 0; k--) {
                    v[k].color = col;
                    memcpy(v[k].pos, poly.v[k], 12);
                    v[k].uv[0][0] = h->uv[k][0];
                    v[k].uv[0][1] = h->uv[k][1];
                }
                break;
            }
            s_dynPolys++;
            for (k = 0; k < n; k++) {               /* set 0 through the source's matrix (0x4669b0) */
                float t3[3], r[3];
                int j;
                t3[0] = v[k].uv[0][0];
                t3[1] = v[k].uv[0][1];
                t3[2] = 0.0f;
                for (j = 0; j < 3; j++) {
                    r[j] = (float)(((0.0 + (double)src->uv[j] * t3[0]) + (double)src->uv[4 + j] * t3[1]) +
                                   (double)src->uv[8 + j] * t3[2]);
                    r[j] = (float)((double)src->uv[12 + j] + r[j]);
                }
                v[k].uv[0][0] = r[0];
                v[k].uv[0][1] = r[1];
            }
            drawDynPoly(n, v);
        }
    }
    drvSetFog(fog);                 /* 0x466ab8 */
    drvSetZWrite(1);
}

/* ---- the modern shadow map (RcCarsRe.ini Shadows=realtime; not in the original; research\graphics\shadows.md
 * section 9, src\modern\rtshadow.c) ---- */

int g_drvCarTexMatrix;              /* a car's environment texture matrix is on stage 1 (src\game\carenv.c) */
int g_drvShadowCast;                /* the casters' pass is open: objects are drawn depth only */
int g_drvShadowRecv;                /* the view's map is ready: the opaque base passes take the shadow */
int g_drvShadowCastN;               /* the objects drawn into the map since it was last cleared */

/* a caster: an instance's opaque object, its packets with the stream, FVF and world transform only (no pass
 * procedure, no states: d3d8emu draws depth only while its casters' pass is open) */
static int s_castStatic;            /* ShadowCasters=all: drvCastStatic's level mesh (no instance) */
static void objDrawCaster(R3DOBJ *o, const OBJHW *h)
{
    int i;
    if ((!o->inst && !s_castStatic) || (o->draw & 1))
        return;
    g_drvShadowCastN++;
    nrWorld(o->world);
    {   /* (native renderer: a caster's pass has no material - depth only - so the shader entries whose packets follow each
         * other are one draw; an entry left out, s_matNone, splits the run) */
        static int merge = -1;
        int first = -1, last = -1;
        if (merge < 0)              /* (test aid RCCARSRE_CASTERMERGE=0: one draw per entry, as before) */
            merge = !(getenv("RCCARSRE_CASTERMERGE") && atoi(getenv("RCCARSRE_CASTERMERGE")) == 0);
        for (i = 0; i < o->nShaders; i++) {
            const R3DSHADER *sh = &o->shaders[i];
            int a = sh->start < 0 ? 0 : sh->start, b = sh->start + sh->count;
            if (b > h->nPackets)
                b = h->nPackets;
            if (sh->material == &s_matNone || a >= b)
                continue;
            if (first >= 0 && a == last && merge) {
                last = b;
                continue;
            }
            if (first >= 0)
                nrDrawMesh(h->vb, h->istart[first], h->istart[last - 1] + h->icount[last - 1] - h->istart[first]);
            first = a;
            last = b;
        }
        if (first >= 0)
            nrDrawMesh(h->vb, h->istart[first], h->istart[last - 1] + h->icount[last - 1] - h->istart[first]);
    }
    nrWorld(s_ident);
}

/* ShadowCasters=all (not in the original): a static level mesh into the open casters' pass (rtshadow.c, per
 * cascade); only one that has been drawn (its buffers made) and is not blended / hidden. 1: drawn */
int drvCastStatic(R3DOBJ *o)
{
    OBJHW *h = o ? (OBJHW *)o->hw : NULL;
    int n = g_drvShadowCastN;
    if (!g_drvShadowCast || !h || !h->vb || h->kind->fvf == 0xffffffffu)
        return 0;
    s_castStatic = 1;
    objDrawCaster(o, h);
    s_castStatic = 0;
    return g_drvShadowCastN != n;
}

/* (native renderer, nrain.c's film of water) shader entry i of an object that has been drawn: its mesh, index range and base
 * texture; 0: nothing to draw in it, -1: past the last */
int drvObjEntry(const R3DOBJ *o, int i, struct NRMESH **m, int *first, int *count, TEXTURE **tex)
{
    const OBJHW *h = o ? (const OBJHW *)o->hw : NULL;
    const R3DSHADER *sh;
    const SHMAT *mt;
    int a, b;
    if (!h || !h->vb || h->kind->fvf == 0xffffffffu || i >= o->nShaders)
        return -1;
    sh = &o->shaders[i];
    mt = (const SHMAT *)sh->material;
    a = sh->start < 0 ? 0 : sh->start, b = sh->start + sh->count;
    if (b > h->nPackets)
        b = h->nPackets;
    if (!mt || mt == &s_matNone || a >= b)
        return 0;
    *m = h->vb;
    *first = h->istart[a];
    *count = h->istart[b - 1] + h->icount[b - 1] - h->istart[a];
    *tex = S_BAS1(&mt->setup);
    return *count >= 3;
}

static void foliageFill(const R3DOBJ *o, const OBJHW *h, int i, TEXTURE *tex, int rounds);

/* ([Nature] Foliage, not in the original: nveg.c nvegCast) a foliage object into the open casters' pass, its
 * holes left out (nrCasterTex: the texture's alpha tested); only one that has been drawn. 1: drawn */
int drvCastFoliage(R3DOBJ *o)
{
    OBJHW *h = o ? (OBJHW *)o->hw : NULL;
    int i, drawn = 0;
    if (!g_drvShadowCast || !h || !h->vb || h->kind->fvf == 0xffffffffu)
        return 0;
    nrWorld(o->world);
    for (i = 0; i < o->nShaders; i++) {
        const R3DSHADER *sh = &o->shaders[i];
        SHMAT *m = (SHMAT *)sh->material;
        int a = sh->start < 0 ? 0 : sh->start, b = sh->start + sh->count;
        struct NRTEX *t;
        if (b > h->nPackets)
            b = h->nPackets;
        if (!m || m == &s_matNone || a >= b || !(t = drvTexHw(S_BAS1(&m->setup))) ||
            !nvegFoliageTex(nrD8Of(t)))      /* (its other parts are not leaves) */
            continue;
        nrCasterTex(t);
        nrDrawMesh(h->vb, h->istart[a], h->istart[b - 1] + h->icount[b - 1] - h->istart[a]);
        foliageFill(o, h, i, S_BAS1(&m->setup), 0);
        drawn = 1;
    }
    nrCasterTex(NULL);
    nrWorld(s_ident);
    g_drvShadowCastN += drawn;
    return drawn;
}

/* whether the pass about to be drawn takes the shadow: exactly once per pixel, so only the passes that lay down
 * the surface's own colour (the multi-pass procedures' addends are both scaled; the light map pass, later passes
 * and every blended object are left alone). On a lightmapped surface d3d8emu also reads the light map, so that a
 * pixel already in a baked shadow is not darkened twice: 0x464e50 has it on stage 1; for 0x463e70, whose light
 * map comes in its own pass, it is put on the idle stage 2 here (bound and filtered, the stage itself disabled).
 * ShadowSelf (RcCarsRe.ini): an instance (a car, a person, an animal, a stone ..) takes the map with a depth bias of
 * SELF_BIAS and a filter radius of SELF_SOFT times its bounding radius (a person of about 1 m radius: occluders
 * within 12 cm along the light ignored, 4 cm soft edges; a car of 0.3 m: 3.6 cm, 1.2 cm), a normal offset when it
 * has vertex normals, and through 0x465270 its tint (TEXTUREFACTOR: the light map value of lmtint.c / the car's
 * light) counts as its baked light; ShadowSelf=0: instances take no realtime shadow at all. */
#define SELF_BIAS 0.12f
#define SELF_SOFT 0.04f
static void shadowReceive(const R3DOBJ *o, SHMAT *m, int pass)
{
    SHSETUP *s = &m->setup;
    int on = 0, lm = 0;
    /* (a blended object of a converted level, objVertexLit: its faded patches lie on the ground and cover the
     * shadow the ground took, so it takes the shadow too) */
    if (g_drvShadowRecv && (!(o->draw & 1) || ((o->draw & 7) == 3 && !o->inst && objVertexLit(o))) &&
        (!o->inst || g_modern.shadowSelf)) {
        switch (m->proc) {
        case 0x464e50:
            on = pass == 0;
            if (on && S_LM1(s) && g_drv.multiTexture && (modeFlags() & 0x80000))
                lm = 1;
            break;
        case 0x463e70:
            on = pass == 0 || pass == 1;
            if (on && S_LM1(s) && (modeFlags() & 0x80000)) {
                texBind(S_LM1(s), 2);
                tci(2, S_LLM1(s));
                TSS(2, D8TSS_MAGFILTER, 2);
                TSS(2, D8TSS_MINFILTER, 2);
                lm = 2;
            }
            break;
        case 0x464620:
            on = pass == 0 || pass == 1;
            break;
        case 0x465910:
        case 0x464980:
        case 0x465270:
        case 0x464440:
            on = pass == 0;
            break;
        }
    }
    d8ShadowReceive(on, lm);
    d8ShadowBakedVertex(on && ((g_modern.foliage && g_modern.materials) || g_modern.propShadows) && !o->inst && objVertexLit(o));
    if (on && o->inst) {            /* ShadowSelf: bias and softness from the instance's size (its sphere's radius) */
        float r = o->inst->sphere[3] > 0.01f && o->inst->sphere[3] < 50.0f ? o->inst->sphere[3] : 0.5f;
        d8ShadowInstance(1, m->proc == 0x465270, SELF_BIAS * r, SELF_SOFT * r);
        /* a car under the car light (D3D lighting, 0x507950): its shadow leaves the lit ambient part (d3d8emu) and
         * its light value counts as its baked light */
        d8ShadowLit(g_drvLighting, g_drvLitValue);
        /* a character (people, animals, guards ..) does not take the characters' map: no self-shadow at all */
        d8ShadowCharacter(rtShadowIsCharacter(o->inst->clsId));
    } else {
        d8ShadowInstance(0, 0, 0.0f, 0.0f);
        d8ShadowLit(0, 1.0f);
        d8ShadowCharacter(0);
    }
}

/* (not in the original) the passes that lay down a surface's own colour, for every effect that works on it (the point
 * lights, the material relief, the snow): the first pass, and both of a two-layer ground's (g_nrGroundLayer) */
static int ownColourPass(const SHMAT *m, int pass)
{
    switch (m->proc) {
    case 0x464e50:
    case 0x465910:
    case 0x464980:
    case 0x465270:
    case 0x464440:
        return pass == 0;
    case 0x463e70:
    case 0x464620:
        return pass == 0 || pass == 1;
    }
    return 0;
}

/* PointLights=1 (experimental, not in the original; src\modern\ptlight.c): the passes that lay down the surface's
 * own colour (the same ones that take the realtime shadow, see shadowReceive; blended objects too) take the view's
 * lights of the object's mask, with PTL_LM_GAIN on a light-mapped surface (its baked light pools are not doubled);
 * the lamp's own glass / bulb adds its glow in them. The other passes: none. */
static void pointLightPass(const R3DOBJ *o, SHMAT *m, int pass, unsigned mask, const float *glow)
{
    SHSETUP *s = &m->setup;
    int on = ownColourPass(m, pass);
    (void)o;
    if (!on || (!mask && !glow)) {
        d8PointLightDraw(0, 0.0f, NULL);
        return;
    }
    d8PointLightDraw(mask, S_LM1(s) && (modeFlags() & 0x80000) ? PTL_LM_GAIN : 1.0f, glow);
}

/* texture depth (RcCarsRe.ini [Surfaces] NormalMaps / DetailTexture / Specular / Parallax, src\modern\texdepth.c;
 * not in the original): the same passes as the point lights' (the surface's own colour); d3d8emu.c then picks the
 * stage with a depth map and leaves out the multiplying / adding blends */
static void texDepthPassOf(const R3DOBJ *o, const SHMAT *m, int pass)
{
    texDepthPass(ownColourPass(m, pass), o->inst != NULL);
}

/* ([Weather] Snow3D) the first time a level mesh is drawn with snow on it: nsnow.c nsnowRound's values, a face corner's to its
 * vertex (objUpdate's order) */
static void snowRoundOf(const R3DOBJ *o)
{
    OBJHW *h = (OBJHW *)o->hw;
    float *c, *v;
    int i, f, n = 0, total = 0, *start;
    if (!h || h->roundDone || !h->vb)
        return;
    h->roundDone = 1;
    if (!(c = nsnowRound(o, &n)))
        return;
    start = (int *)malloc((size_t)(o->nFaces + 1) * sizeof(int));
    v = (float *)calloc((size_t)h->room + 1, sizeof(float));
    if (start && v) {
        for (f = 0, n = 0; f < o->nFaces; n += o->faces[f++].n)
            start[f] = n;
        for (i = 0; i < o->nPackets; i++) {
            const R3DPACKET *p = &o->packets[i];
            int first = packetFace(o, p);
            if (total != h->start[i])       /* (a mesh filled another way: SmoothGeometry's wheels) */
                break;
            for (f = first; first >= 0 && f < first + p->count && f < o->nFaces; f++) {
                if (total + o->faces[f].n > h->room)
                    break;
                memcpy(v + total, c + start[f], (size_t)o->faces[f].n * sizeof(float));
                total += o->faces[f].n;
            }
        }
        if (i == o->nPackets && total > 0)
            nrMeshRound(h->vb, v, total);
    }
    free(start);
    free(v);
    free(c);
}

/* modern Snow (src\modern\snow.c): the level meshes' (not the instances') passes that lay down the surface's own
 * colour, as the texture depth's */
static void snowPassOf(const R3DOBJ *o, const SHMAT *m, int pass)
{
    int on = ownColourPass(m, pass) || g_nrGroundLayer == 5;    /* (5: the snow of the passes before keeps its light) */
    int kind = on && !o->inst ? snowSurfaceKind(o) : 0;
    if (kind == 1 && g_modern.snow3d)
        snowRoundOf(o);
    if (on && o->inst && g_modern.snow3d && o->inst->clsId == GMP_FOURCC('R', 'D', 'C', 'R') && !roadcarIsWheel(o->inst, o) && (kind = snowSurfaceKind(o) == 1 ? 4 : 0) != 0)
        nrSnowOf(o->inst->matrix);  /* (the traffic: snow on what lies level on it) */
    d8SnowSurface(kind);
}

/* WaterFx (not in the original): the water pass over a shader entry of the sea, with its sea texture on stage 0 */
static void waterFxEntry(const R3DOBJ *o, const OBJHW *h, const R3DSHADER *sh, SHMAT *m)
{
    SHSETUP *s = &m->setup;
    if (!S_BAS1(s))
        return;
    texBind(S_BAS1(s), 0);
    tci(0, S_LBAS1(s));
    {   /* standing water (a mod's foamSpeed 0: g_drvIsSea gives 2): the shader's ripples stand too */
        float t = g_drvWater.eye[3];
        int ok;
        if (g_drvIsSea && g_drvIsSea(o) == 2)
            g_drvWater.eye[3] = 0.0f;
        ok = d8WaterBegin(&g_drvWater, g_drvWaterRefl);
        g_drvWater.eye[3] = t;
        if (!ok)
            return;
    }
    drawEntry(o, h, sh);
    d8WaterEnd();
}

static int objDrawNow(R3DOBJ *o, int cull, int first, int count);

/* objDrawNow, its CPU time counted with RCCARSRE_GPUTIME (nrCpuTimer) */
/* ([Nature] Foliage, not in the original: nvegfill.h) the leaves added to entry i, in the state of its draw: both
 * sides; without AlphaCutout they are tested and write z all the same (they are not sorted) */
static const D8TEXTURE *d8TexOf(TEXTURE *t)
{
    struct NRTEX *n = t ? drvTexHw(t) : NULL;
    return n ? nrD8Of(n) : NULL;
}

static void foliageFill(const R3DOBJ *o, const OBJHW *h, int i, TEXTURE *tex, int rounds)
{
    const R3DSHADER *sh = &o->shaders[i];
    int a = sh->start < 0 ? 0 : sh->start, b = sh->start + sh->count;
    b = b > h->nPackets ? h->nPackets : b;
    if (a >= b || h->kind->env >= 0)
        return;
    if (!g_drvShadowCast) {
        d8SetRenderState(D8RS_CULLMODE, 1);
        if (rounds == 1) {
            d8SetRenderState(D8RS_ALPHATESTENABLE, 1);
            d8SetRenderState(D8RS_ALPHAREF, 0x80);
            d8SetRenderState(D8RS_ALPHAFUNC, 7);
            drvSetZWrite(1);
        }
    }
    nvegFillDraw(o, i, h->vb, h->kind->fvf, h->kind->stride, h->kind->normal, h->kind->nUV, h->istart[a],
                 h->istart[b - 1] + h->icount[b - 1] - h->istart[a], tex);
    if (!g_drvShadowCast) {
        d8SetRenderState(D8RS_CULLMODE, (unsigned)g_drvCull);
        if (rounds == 1) {
            d8SetRenderState(D8RS_ALPHATESTENABLE, 0);
            d8SetRenderState(D8RS_ALPHAREF, 0);
            d8SetRenderState(D8RS_ALPHAFUNC, 8);
            drvSetZWrite(!(o->draw & 1) || (o->draw & 0x40));
        }
    }
}

static int objDraw(R3DOBJ *o, int cull, int first, int count)
{
    int64_t t0;
    int r;
    if (!nrCpuTimer(-1, 0))
        return objDrawNow(o, cull, first, count);
    t0 = platCounter();
    r = objDrawNow(o, cull, first, count);
    nrCpuTimer(0, platCounter() - t0);
    return r;
}

/* @ 0x463020 */
/* ([Nature] Fur3D, not in the original) the hair of an instance's entry, in the state of its draw */
static void furEntry(const R3DOBJ *o, const OBJHW *h, const R3DSHADER *sh, const TEXTURE *tex)
{
    int a = sh->start < 0 ? 0 : sh->start, b = sh->start + sh->count, n, shells;
    b = b > h->nPackets ? h->nPackets : b;
    if (a >= b)
        return;
    n = h->istart[b - 1] + h->icount[b - 1] - h->istart[a];
    if ((shells = nfurObject(o, h->istart[a], n, tex)) > 1)
        nrFurDraw(h->vb, h->istart[a], n, shells);
}

static int objDrawNow(R3DOBJ *o, int cull, int first, int count)
{
    OBJHW *h = (OBJHW *)o->hw;
    int i, pass, r, round, rounds = 1, sea = 0, plGlow = 0, levelCube = 0;
    unsigned plMask = 0;
    float plEmis[3], propLight = 1.0f;
    (void)cull;
    (void)first;
    (void)count;
    if (!h || !h->vb)
        return 0;
    /* WaterFx (not in the original): a sea mesh in a view's own pass; the frame copied before the first one */
    if (g_drvIsSea && !g_drvShadowCast && !g_drvReflPass && (o->draw & 0x41) == 0x41 && g_drvIsSea(o)) {
        g_drvSeaDrawn = 1;
        if (g_drvWaterOn) {
            if (!s_waterCaptured)
                s_waterCaptured = d8WaterCapture() ? 1 : -1;
            sea = s_waterCaptured > 0;
        }
    }
    /* Modern (RcCarsRe.ini [Fixes] AlphaCutout, not in the original): a blend mode 2 object without z writes
     * (draw flags 3 without 0x40: foliage, trunks, fences ..) is drawn in two rounds, see below. Left out: the
     * objects a module draws itself (flag 4: the water's coast strips and streams), whose order is the module's. */
    if (g_modern.alphaCutout && (o->draw & 3) == 3 && !(o->draw & 0x40) && !(o->flags & 4))
        rounds = 2;
    if (g_drvShadowCast) {          /* (not in the original) */
        objDrawCaster(o, h);
        return 0;
    }
    /* Reflections=realtime (not in the original): an environment mapped level mesh (no instance: the PS2 AREA51's
     * saucer) takes the level's realtime cube, and is not in that cube's own pass (it would reflect its inside) */
    if (!o->inst && (o->flags & R3DF_ENV)) {
        if (g_drvReflSkipLevelEnv)
            return 0;
        if (!g_drvEnvCube && g_drvLevelEnvCube && !g_drvReflPass) {
            g_drvEnvCube = g_drvLevelEnvCube;
            levelCube = 1;
        }
    }
    if (!rendFlag(RENDS_CULL)) {
        if (g_drvCull != 1) {
            d8SetRenderState(D8RS_CULLMODE, 1);
            g_drvCull = 1;
        }
    } else if (g_drvCull != 2) {
        d8SetRenderState(D8RS_CULLMODE, 2);
        g_drvCull = 2;
    }
    if (!(modeFlags() & 0x100000)) {
        if (g_drvZBias != 0) {
            d8SetRenderState(D8RS_ZBIAS, 0);
            g_drvZBias = 0;
        }
    } else if (g_drvZBias != 4) {
        d8SetRenderState(D8RS_ZBIAS, 4);
        g_drvZBias = 4;
    }
    drvSetZWrite(!(o->draw & 1) || (o->draw & 0x40));
    nrWorld(o->world);
    s_worldIdent = 0;
    nvegFoliageObject(o);           /* (veg, [Nature] Foliage: its crown, nveg.c) */
    d8EmitBrake(nightInstBraking(o->inst));     /* (modern Night: a braking car's emissive tails; 1 by day) */
    d8EmitBoost(nightInstBoost(o->inst));       /* (... a boosting car's beacons: a mod's _emitboost) */
    /* (a level mesh without any light of its own, no instance, sky, water or lit vertices: as dark as the weather) */
    if (!o->inst && !objVertexLit(o) && !(o->draw & 0x40) && (o->draw & 3) != 1 && !sea)
        propLight = weatherPropLight(o);
    if (g_drvPointLights)           /* (PointLights=1: the view's lights that reach the object) */
        plMask = ptLightObject(o, plEmis, &plGlow);
    for (round = 0; round < rounds; round++) {
        if (rounds == 2) {
            /* (not in the original) round 0: the texels of alpha >= 0xc0 (the stages' output), with z writes, so
             * the solid parts hide what is behind them whatever the blend queue's order; round 1: the rest (the
             * soft edges), blended without z writes as the original draws the whole object */
            d8SetRenderState(D8RS_ALPHATESTENABLE, 1);
            d8SetRenderState(D8RS_ALPHAREF, 0xc0);
            d8SetRenderState(D8RS_ALPHAFUNC, round == 0 ? 7 : 2);   /* GREATEREQUAL / LESS */
            drvSetZWrite(round == 0);
            d8CutoutMark(round == 0);   /* the depth written here: see rend.c rendCamEnd */
        }
        for (i = 0; i < o->nShaders; i++) {
            const R3DSHADER *sh = &o->shaders[i];
            SHMAT *m;
            if (!sh->material)      /* (the original selects at the object's update only, rendObjUpdate 0x4571b0) */
                shaderSelect(o, i);
            m = (SHMAT *)sh->material;
            if (!m || m == &s_matNone)
                continue;
            pass = 0;
            do {
                unsigned flags = o->draw;
                if (!(modeFlags() & 0x4000000))
                    flags &= ~0x4000u;
                r = m->setPass(pass, flags, o->color, &m->setup);
                if (r == 1)
                    break;
                /* (not in the original; Materials: which share of a two-layer ground this pass draws, nrfx.h) */
                g_nrGroundLayer = !S_BAS2(&m->setup) ? 0 : m->setPass == passBas2Blend ? 1 + (pass != 0)
                                  : m->setPass != passBas2Alp ? 0
                                  : pass < 2 ? 3 + pass + (S_LM1(&m->setup) && (modeFlags() & 0x80000) ? 8 : 0)
                                  : pass == 2 && S_LM1(&m->setup) ? 5 : 0;
                if ((g_nrGroundLayer & 8) && (g_modern.materials || g_modern.lampLights || snowActive())) {
                    texBind(S_LM1(&m->setup), 2);   /* (its operation is off: the effects read the light to come) */
                    tci(2, S_LLM1(&m->setup));
                    TSS(2, D8TSS_MAGFILTER, 2);
                    TSS(2, D8TSS_MINFILTER, 2);
                }
                /* Rebuild's guard (not in the original): while a car is drawn D3DTS_TEXTURE1 is the environment's
                 * rotY x rotX (0x507640, src\game\carenv.c), and 0x46aeb0 gives every 2D texture
                 * TEXTURETRANSFORMFLAGS 2, so a texture with its own coordinates on stage 1 would be turned with the
                 * reflection. The original's cars never put one there, but the rebuild's interim car light
                 * (racers.c carLmApply: draw flag 0x100 on the whole car in shade) sends the wheels and the
                 * suspension to 0x465270, BAS1 on stage 1: their tread was smeared (the user's screenshot, beach_1's
                 * pier, 2026-11-14). Only the generated (environment) coordinates take the matrix now. */
                if (g_drvCarTexMatrix && !(d8GetTextureStageState(1, D8TSS_TEXCOORDINDEX) >> 16))
                    TSS(1, D8TSS_TEXTURETRANSFORMFLAGS, 0);
                if (g_drvShadowRecv)    /* (not in the original) */
                    shadowReceive(o, m, pass);
                if (g_drvPointLights)   /* (not in the original) */
                    pointLightPass(o, m, pass, plMask, plGlow ? plEmis : NULL);
                if (d8TexDepthEnabled())       /* (not in the original) */
                    texDepthPassOf(o, m, pass);
                if (snowActive())             /* (modern Snow: a level mesh's own colour, src\modern\snow.c) */
                    snowPassOf(o, m, pass);
                if (g_modern.ssao || g_modern.gi)   /* (SSAO: light-mapped surfaces hold the level's baked
                                         * occlusion; the instances are the dynamic occluders, GI: weak sources) */
                    d8SsaoSurface(S_LM1(&m->setup) && (modeFlags() & 0x80000), o->inst != NULL);
                if (ngbWanted())   /* ([Surfaces] GroundBlend, ngndblend.c) */
                    ngbDraw(m->proc == 0x464e50 && !pass && !sea && !g_drvReflPass ? o : NULL, S_BAS1(&m->setup));
                d8WeatherDim(propLight < 1.0f && ownColourPass(m, pass) && !S_LM1(&m->setup) ? propLight : 1.0f);
                drawEntry(o, h, sh);
                if (g_modern.fur3d && !pass && !round && o->inst && !g_drvReflPass && !(o->draw & 1))
                    furEntry(o, h, sh, S_BAS1(&m->setup));  /* ([Nature] Fur3D: its hair, nfur.c) */
                if (!pass && !round && !g_drvReflPass && nvegFoliageTex(d8TexOf(S_BAS1(&m->setup))))
                    foliageFill(o, h, i, S_BAS1(&m->setup), rounds);    /* ([Nature] Foliage: the crowns filled out) */
                pass++;
            } while (r == 2);
            d8WeatherDim(1.0f);
            if (m->end)
                m->end(pass, &m->setup);
            if (sea && !snowFrozen())  /* (modern Snow: the ice has no water pass) */
                waterFxEntry(o, h, sh, m);
        }
    }
    if (ngbWanted())
        ngbDraw(NULL, NULL);
    envCubeRestore();               /* (Reflections=realtime) */
    if (levelCube)
        g_drvEnvCube = NULL;
    if (rounds == 2) {              /* back to the default states (drv.c 0x45d5d0: no alpha test, ALWAYS, ref 0) */
        d8CutoutMark(0);
        d8SetRenderState(D8RS_ALPHATESTENABLE, 0);
        d8SetRenderState(D8RS_ALPHAREF, 0);
        d8SetRenderState(D8RS_ALPHAFUNC, 8);
    }
    if (g_drvShadowRecv) {
        d8ShadowReceive(0, 0);
        d8ShadowBakedVertex(0);
        d8ShadowInstance(0, 0, 0.0f, 0.0f);
        d8ShadowLit(0, 1.0f);
        d8ShadowCharacter(0);
    }
    if (g_drvPointLights)
        d8PointLightDraw(0, 0.0f, NULL);
    if (d8TexDepthEnabled())
        texDepthPass(0, 0);
    d8SnowSurface(0);
    if (g_modern.ssao || g_modern.gi)
        d8SsaoSurface(0, 0);
    nrWorld(s_ident);               /* 0x4639c0(0x100, NULL) */
    s_worldIdent = 1;
    objDrawLights(o);                       /* 0x463328 */
    return 0;
}

/* @ 0x4670e0  the dirt layer of a car's body: the object's buffers again (cull mode, z write, stream, FVF and the
 * world transform as 0x463020; z bias 0), drawn alpha-blended (material flags 3, one layer = texA, TEXTUREFACTOR
 * 0xffffffff for the state) with texA on stage 0 and texB on stage 1 (both with the base layer's coordinates:
 * stage 1 TEXCOORDINDEX 0, TEXTURETRANSFORMFLAGS COUNT2), TEXTUREFACTOR = the factor's low byte in all four
 * bytes, stage 1 colour and alpha BLENDFACTORALPHA (0xe) of CURRENT and TEXTURE: texA x f + texB x (1 - f).
 * Only the shader entries whose first face has baseTex as its first layer are drawn (0x4636b0). Always 0.
 * The driver's world-transform cache (0xe2b158) is the rebuild's s_worldIdent. */
int drvObjDrawDirt(R3DOBJ *o, TEXTURE *baseTex, TEXTURE *texA, TEXTURE *texB, float factor)
{
    OBJHW *h = (OBJHW *)o->hw;
    RENDMAT mat;
    unsigned f;
    int i;
    if (!h || !h->vb)
        return 0;
    if (!rendFlag(RENDS_CULL)) {
        if (g_drvCull != 1) {
            d8SetRenderState(D8RS_CULLMODE, 1);
            g_drvCull = 1;
        }
    } else if (g_drvCull != 2) {
        d8SetRenderState(D8RS_CULLMODE, 2);
        g_drvCull = 2;
    }
    drvSetZWrite(!(o->draw & 1) || (o->draw & 0x40));
    nrWorld(o->world);
    s_worldIdent = 0;
    if (g_drvZBias != 0) {
        d8SetRenderState(D8RS_ZBIAS, 0);
        g_drvZBias = 0;
    }
    memset(&mat, 0, sizeof(mat));
    mat.flags = 3;
    mat.tfactor = 0xffffffffu;
    nrTexMatrix(1, s_ident);        /* 0x467366: SetTransform(D3DTS_TEXTURE1, 0x5619e8) */
    TSS(1, D8TSS_TEXTURETRANSFORMFLAGS, 2);
    TSS(1, D8TSS_TEXCOORDINDEX, 0);
    mat.nLayers = 1;
    mat.layer[0] = texA;
    mat.slot[0] = 0;
    rendSetState(&mat);
    drvTexSetSource(texA, 0);
    drvTexAddress(texA, 0);
    drvTexSetSource(texB, 1);
    drvTexAddress(texB, 1);
    f = (unsigned)(int)factor & 0xff;
    tfactor(((f << 8 | f) << 8 | f) << 8 | f);
    TSS(1, D8TSS_COLOROP, 0xe);
    TSS(1, D8TSS_COLORARG1, 1);
    TSS(1, D8TSS_COLORARG2, 2);
    TSS(1, D8TSS_ALPHAOP, 0xe);
    TSS(1, D8TSS_ALPHAARG1, 1);
    TSS(1, D8TSS_ALPHAARG2, 2);
    for (i = 0; i < o->nShaders; i++) {
        const R3DSHADER *sh = &o->shaders[i];
        int face = sh->start >= 0 && sh->start < o->nPackets ? packetFace(o, &o->packets[sh->start]) : -1;
        if (face < 0 || face >= o->nFaces || !o->faces[face].tex)   /* (rebuild only: the bounds) */
            continue;
        if (o->faces[face].tex[0] == baseTex)
            drawEntry(o, h, sh);
    }
    return 0;
}

/* ---- the environment's detail pass (VIDEO_Detailer; gmscene.c drawDetail, 0x480e50) ---- */

static unsigned s_drvLodBias0;      /* 0xe2f95c stage 0's MIPMAPLODBIAS set */
static int s_texIdent0 = 1;         /* 0xe2ad98 the texture 0 transform is the identity */

static void lodBias0(unsigned v)
{
    if (s_drvLodBias0 != v) {
        TSS(0, D8TSS_MIPMAPLODBIAS, v);
        s_drvLodBias0 = v;
    }
}

/* @ 0x466ae0  the detail pass's states: the cull mode as the objects', z bias 0 (0x466b48: 4 when the device can
 * bias, then 0 again at 0x466bae), no z writes, stage 0's LOD bias kept in *saved, the 2x modulate blend
 * (DESTCOLOR / SRCCOLOR), the default stages (0x45c980(0)) and over them stage 0 = TFACTOR.rgb + TFACTOR.a x
 * TEXTURE (MODULATEALPHA_ADDCOLOR), no alpha, stage 1 off. So the frame gets dst x 2 x (TF.rgb + TF.a x detail).
 * 1, or 0 without *saved. */
int drvDetailBegin(unsigned *saved)
{
    if (!saved)
        return 0;
    if (!rendFlag(RENDS_CULL)) {    /* 0x456fd0(1) */
        if (g_drvCull != 1) {
            d8SetRenderState(D8RS_CULLMODE, 1);
            g_drvCull = 1;
        }
    } else if (g_drvCull != 2) {
        d8SetRenderState(D8RS_CULLMODE, 2);
        g_drvCull = 2;
    }
    drvSetZWrite(0);
    if (g_drvZBias != 0) {
        d8SetRenderState(D8RS_ZBIAS, 0);
        g_drvZBias = 0;
    }
    *saved = d8GetTextureStageState(0, D8TSS_MIPMAPLODBIAS);
    s_drvLodBias0 = *saved;         /* (rebuild: the cache follows the device, which drv.c's set-up wrote past it) */
    drvSetBlendMode(5);
    drvSetTexStages(0);
    TSS(0, D8TSS_COLOROP, 0x12);
    TSS(0, D8TSS_COLORARG1, 3);
    TSS(0, D8TSS_COLORARG2, 2);
    TSS(0, D8TSS_ALPHAOP, 1);
    TSS(1, D8TSS_COLOROP, 1);
    TSS(1, D8TSS_ALPHAOP, 1);
    return 1;
}

/* @ 0x466cf0  the LOD bias back, the texture 0 transform back to the identity. 1 */
int drvDetailEnd(unsigned saved)
{
    lodBias0(saved);
    if (!s_texIdent0) {
        s_texIdent0 = 1;
        nrTexMatrix(0, s_ident);
    }
    return 1;
}

/* @ 0x466d80  one object's detail layer: its buffers (no z writes, stream, FVF, the world transform), then each
 * shader entry whose first base texture (BAS1, setup +4) has a detail number (1 .. 6, the GLTX flags: gmdb.c) -
 * BAS2's when it has a lower non-zero one - drawn with that detail's texture on stage 0, its scale as the texture
 * 0 transform (diagonal s, s, s, 1), its LOD bias and its TEXTUREFACTOR. The
 * coordinates are the base layer's own; the transform applies only where drvTexSetSource set
 * TEXTURETRANSFORMFLAGS (mode flag 0x4000000), as in the original. Always 0. */
int drvObjDrawDetail(R3DOBJ *o, TEXTURE *const *tex, const float *lodBias, const float *scale, const unsigned *tf)
{
    OBJHW *h = (OBJHW *)o->hw;
    int i;
    if (!h || !h->vb)
        return 0;
    drvSetZWrite(0);
    nrWorld(o->world);              /* (0xe2b158 set: the matrix copied and set; clear: likewise) */
    s_worldIdent = 0;
    for (i = 0; i < o->nShaders; i++) {
        const R3DSHADER *sh = &o->shaders[i];
        const SHMAT *m = (const SHMAT *)sh->material;
        TEXTURE *b;
        float mt[16];
        unsigned bias;
        int d;
        if (!m || m == &s_matNone || !(b = S_BAS1(&m->setup)) || b->detail <= 0)
            continue;
        if (S_BAS2(&m->setup) && S_BAS2(&m->setup)->detail > 0 && S_BAS2(&m->setup)->detail < b->detail)
            b = S_BAS2(&m->setup);
        d = b->detail - 1;
        if (d > 5)                  /* (rebuild only: the GLTX flags give 1 .. 6) */
            continue;
        memcpy(mt, s_ident, sizeof(mt));    /* 0x55e940, then 0x40c9a0 mode 0: the diagonal's three */
        mt[0] = mt[5] = mt[10] = scale[d];
        s_texIdent0 = 0;
        nrTexMatrix(0, mt);
        drvTexSetSource(tex[d], 0);
        drvTexAddress(tex[d], 0);
        memcpy(&bias, &lodBias[d], sizeof(bias));
        lodBias0(bias);
        tfactor(tf[d]);
        drawEntry(o, h, sh);        /* 0x4636b0 */
    }
    return 0;
}

/* @ 0x41fcf0 */
static int objDrawGame(R3DOBJ *o, int first, int count)
{
    (void)o;
    (void)first;
    (void)count;
    return 0;
}

static void releaseHook(R3DOBJ *o)
{
    objRelease(o);
}

/* the shader list goes (interim, see r3dobj.c g_objShaderRelease): op 3 for every entry */
static void shaderReleaseHook(R3DOBJ *o)
{
    shaderProc(3, o, -1);
}

/* ---- the hardware light (0x460ba0 installs 0x460be0 / 0x460dc0 / 0x460e30 into the renderer's slots 0x7dd1b0 /
 * 0x7ddb28 / 0x7dd178; their only caller is the car light 0x507950 through 0x457110 / 0x457130 / 0x457150) ---- */

int g_drvLighting;                  /* 0xe2b81c the LIGHTING render state set (0x45dd70 clears it) */
float g_drvLitValue = 1.0f;         /* (not in the original) the lit car's light value for ShadowSelf */
static D8LIGHT s_light[8];          /* 0xe3267c + i * 0x6c (the static entries: the alphas are never written) */
static int s_materialSet;

/* 0x4604be: the device's one material, made at its creation ("Create material for viewport background"): diffuse,
 * ambient and specular (1, 1, 1), emissive 0, power 0; the alphas (+0x2c, +0x3c ..) are not written. With
 * COLORVERTEX and DIFFUSEMATERIALSOURCE at their defaults (on, COLOR1) the diffuse comes from the vertices anyway.
 * (Rebuild: set before the first light is switched on; only lit draws read it.) */
static void materialInit(void)
{
    s_materialSet = 1;              /* (native: the renderer's lighting constants hold this material) */
}

static float colorPart(unsigned c, int shift)
{
    return (float)((double)(c >> shift & 0xff) * (double)0.00392157f);
}

/* @ 0x460be0  the record into the Direct3D light (types 0 / 1 / 2 -> D3DLIGHT_POINT / SPOT / DIRECTIONAL, another
 * keeps the entry's), SetLight (device +0xb0) */
void drvLightSet(int index, const unsigned *desc)
{
    D8LIGHT *l;
    const float *f = (const float *)desc;
    if (index < 0 || index >= 8 || !desc)
        return;
    l = &s_light[index];
    if (desc[0] == 0)
        l->type = 1;
    else if (desc[0] == 1)
        l->type = 2;
    else if (desc[0] == 2)
        l->type = 3;
    memcpy(l->position, f + 4, 12);
    memcpy(l->direction, f + 7, 12);
    l->ambient[0] = colorPart(desc[3], 16), l->ambient[1] = colorPart(desc[3], 8), l->ambient[2] = colorPart(desc[3], 0);
    l->diffuse[0] = colorPart(desc[1], 16), l->diffuse[1] = colorPart(desc[1], 8), l->diffuse[2] = colorPart(desc[1], 0);
    l->specular[0] = colorPart(desc[2], 16), l->specular[1] = colorPart(desc[2], 8);
    l->specular[2] = colorPart(desc[2], 0);
    l->falloff = f[11];
    l->range = f[10];
    l->phi = f[16];
    l->theta = f[15];
    l->attenuation0 = f[12];
    l->attenuation1 = f[13];
    l->attenuation2 = f[14];
    nrLight(index, l->type, l->diffuse, l->ambient, l->direction);
}

/* @ 0x460dc0  without the mode option VIDEO_Light (0x2000000) LIGHTING 0 whatever is asked; index -1: LIGHTING =
 * on (render state 0x89, cached); else LightEnable (device +0xb8) */
void drvLightCtl(int index, int on)
{
    unsigned opt = g_drv.modeFlags ? *g_drv.modeFlags : 0;
    if (!(opt & 0x2000000)) {
        on = 0;
    } else if (index != -1) {
        if (on && !s_materialSet)
            materialInit();
        nrLightEnable(index, on);
        return;
    }
    if (g_drvLighting != on) {
        if (on && !s_materialSet)
            materialInit();
        d8SetRenderState(D8RS_LIGHTING, (unsigned)on);
        g_drvLighting = on;
    }
}

/* @ 0x460e30  AMBIENT (render state 0x8b) */
void drvLightAmbient(unsigned color)
{
    d8SetRenderState(D8RS_AMBIENT, color);
}

/* the 3D part of 0x461180 */
void drvInstall3D(void)
{
    g_drvLighting = 0;              /* (0x45dd70 sets LIGHTING 0 on the new device) */
    s_materialSet = 0;
    g_rendDrv.objUpdate = objUpdate;
    g_rendDrv.objRelease = objRelease;
    g_rendDrv.objShare = objShare;
    g_rendDrv.objPreDraw = objPreDraw;
    g_rendDrv.objDraw = objDraw;
    g_rendDrv.objDrawGame = objDrawGame;
    g_rendDrv.camBegin = camBegin;
    g_rendDrv.camEnd = camEnd;
    g_rendDrv.sceneEnd = NULL;      /* 0x507450 is empty */
    g_rendDrv.camEnd2 = camEnd2;
    g_rendDrv.instBracket = instBracket;
    g_rendDrv.shaderProc = shaderProc;
    g_objHwRelease = releaseHook;
    g_objShaderRelease = shaderReleaseHook;
}
