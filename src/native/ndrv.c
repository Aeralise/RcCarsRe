/* the native renderer (RC_NATIVE_RENDER): the renderer driver (0x45c000 - 0x46d000) on the native renderer (nr.h) instead of the
 * Direct3D 8 emulation: material state (0x45c410), blend modes (0x45c6e0), texture stage setups (0x45c980), texture
 * binding (0x46ae20, 0x46aeb0, 0x46ad90) and upload (0x46b0f0), polygons (0x461c20 / 0x463a60), the default states
 * (0x45dd70), the filters (0x45d7b0) and the fog switch (0x461970). The logic is src\render\drv.c's (the original's
 * order and values); where the original called SetRenderState / SetTextureStageState the port writes the field of the
 * pass (g_nrPass) that the state stands for. The original's per-state caches (cull 0xe2b7d4, z bias 0xe2b7dc,
 * TEXTUREFACTOR 0xe2b818) are kept as in drv.c.
 * The modern texture depth and emissive companions are made at upload as in drv.c (texdepth.c; native renderer, phase 2: the
 * native texture's D8TEXTURE head, nrfx.h nrD8Of). */
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "csi.h"
#include "d3d8emu.h"
#include "drv.h"
#include "net.h"
#include "modern.h"
#include "nr.h"
#include "nrfx.h"
#include "natmo.h"
#include "texdepth.h"
#include "nveg.h"
#include "ngrid.h"
#include "nsmooth.h"
#include "nperf.h"

typedef struct TEXDRV {             /* driver data per texture, 0x30 bytes in the original */
    TEXTURE *tex;                   /* +0x00 */
    unsigned unk04, unk08;
    NRTEX *hw;                      /* +0x0c IDirect3DTexture8 */
    void *unk10, *unk14;
    NRTEX *cube;                    /* +0x18 */
    NRTEX *alt;                     /* +0x1c used instead of +0x0c when set */
    void *unk20;
    int slot;                       /* +0x24 */
    unsigned frame;                 /* +0x28 frame it was last counted in */
    int stage;                      /* +0x2c stage it was last set on */
} TEXDRV;

#define P g_nrPass

DRVSYS g_drv;
unsigned g_drvTFactor = 0xffffffffu;    /* 0xe2b818 */
static unsigned s_noOptions;
static unsigned s_frame;            /* 0x1476340 */
static int s_texMemFrame;           /* 0x147652c */
static float s_projA, s_projB;      /* 0xe32ab0, 0xe32ab4: z' = A - B / z */
static int s_fogState;              /* 0xe32afc */
static int s_fogTableMode = 1;
static float s_fogStart, s_fogEnd = 1.0f, s_fogDensity;   /* 0xe32ab8, 0xe32ac0, 0xe32abc */

static unsigned modeFlags(void)
{
    return g_drv.modeFlags ? *g_drv.modeFlags : 0;
}

/* @ 0x46fa50 */
int matSortLayers(int n, TEXTURE *const *tex, const unsigned *slot, LAYERSETUP *out)
{
    int i, ok = 1;
    memset(out, 0, sizeof(*out));
    for (i = 0; i < 20; i++)
        out->layer[i] = -1;
    for (i = 0; i < n; i++) {
        int prev = out->count++, t = -1, l = -1;
        switch (slot[i]) {
        case 0: t = 1; l = 0; break;
        case 1: t = 2; l = 1; break;
        case 2: t = 3; l = 2; break;
        case 3: t = 4; l = 3; break;
        case 0x10: t = 5; l = 8; break;
        case 0x11: t = 6; l = 9; break;
        case 0x12: t = 7; l = 10; break;
        case 0x13: t = 8; l = 11; break;
        case 0x1000: t = 9; l = 4; break;
        case 0x1001: t = 10; l = 5; break;
        case 0x1002: t = 11; l = 6; break;
        case 0x1003: t = 12; l = 7; break;
        case 0x100: t = 13; l = 12; break;
        case 0x101: t = 14; l = 13; break;
        case 0x102: t = 15; l = 14; break;
        case 0x103: t = 16; l = 15; break;
        default:
            ok = 0;
            out->count = prev;
            continue;
        }
        out->tex[t - 1] = tex[i];
        out->layer[l] = i;
    }
    return ok;
}

#define SETUP_BAS1(s) ((s)->tex[0])
#define SETUP_BAS2(s) ((s)->tex[1])
#define SETUP_LM1(s) ((s)->tex[4])

/* the colour / alpha operation of a stage (SetTextureStageState COLOROP .. ALPHAARG2) */
static void stColor(int s, unsigned op, unsigned a1, unsigned a2)
{
    P.st[s].cop = (unsigned char)op;
    P.st[s].ca1 = (unsigned char)a1;
    P.st[s].ca2 = (unsigned char)a2;
}

/* ---- textures ---- */

/* @ 0x46ba60 _txmD3D8LoadTexture_CSI2D3D8_CubeMap (simplified like texUpload): the six faces <name>.1 .. .6 (+X, -X,
 * +Y, -Y, +Z, -Z) level by level, the levels every face has; driver slot +0x18, state 0x4000000 */
static int cubeUpload(TEXTURE *t)
{
    TEXDRV *d = (TEXDRV *)t->driver;
    unsigned char *levels[6 * CSI_MAX_MIPS];
    int size = t->width, mips = CSI_MAX_MIPS, f, i, ok = 1;
    for (f = 0; f < 6; f++) {
        if (!t->faces[f])
            return 0;
        if ((int)t->faces[f]->h.mips < mips)
            mips = (int)t->faces[f]->h.mips;
        if ((int)t->faces[f]->h.width != size || (int)t->faces[f]->h.height != size) {
            logErr("txm: cube texture %s: face %i is %ix%i, the texture %i", t->name, f + 1,
                   (int)t->faces[f]->h.width, (int)t->faces[f]->h.height, size);
            return 0;
        }
    }
    if (mips < 1 || size < 1)
        return 0;
    memset(levels, 0, sizeof(levels));
    for (f = 0; f < 6; f++)
        for (i = 0; i < mips; i++) {
            int w = size >> i;
            if (w < 1)
                w = 1;
            levels[f * mips + i] = (unsigned char *)memAlloc((size_t)w * w * 4);
            if (!levels[f * mips + i] || !csiToBGRA(t->faces[f], i, levels[f * mips + i], w * 4))
                ok = 0;
        }
    if (ok) {
        d->cube = nrTexCreateCube(size, mips, (const unsigned char *const *)levels);
        ok = d->cube != NULL;
    }
    for (i = 0; i < 6 * mips; i++)
        memFree(levels[i]);
    if (ok)
        t->state |= 0x4000000;
    else
        logErr("_txmD3D8LoadTexture_CSI2D3D8_CubeMap: ERROR: Can't create cubemap texture! (%s)", t->name);
    return ok;
}

/* @ 0x46b600 (simplified): the picture's mip levels as B8G8R8A8 (the original picks a Direct3D 8 format) */
static int texUpload(TEXTURE *t)
{
    TEXDRV *d = (TEXDRV *)t->driver;
    csiPICTURE *p = t->pic;
    unsigned char *levels[CSI_MAX_MIPS];
    int mips, i, ok = 1;
    if (!d || !p)
        return 0;
    netKeepAlive();                 /* (modern: a level's many uploads; the network peers pinged meanwhile) */
    if (t->state & TEXS_CUBE)
        return cubeUpload(t);
    mips = (int)p->h.mips;
    memset(levels, 0, sizeof(levels));
    for (i = 0; i < mips; i++) {
        int w = (int)p->h.width >> i, h = (int)p->h.height >> i;
        if (w < 1)
            w = 1;
        if (h < 1)
            h = 1;
        levels[i] = (unsigned char *)memAlloc((size_t)w * h * 4);
        if (!levels[i] || !csiToBGRA(p, i, levels[i], w * 4))
            ok = 0;
    }
    if (ok) {
        /* (native renderer DepthClouds: the painted clouds out of the skies' copies, natmo.c) */
        natmoSkyClean(t->name, levels, (int)p->h.width, (int)p->h.height, mips);
        nvegFoliageMips(t, levels, (int)p->h.width, (int)p->h.height, mips);   /* (modern Foliage) */
        d->hw = nrTexCreate((int)p->h.width, (int)p->h.height, mips, (const unsigned char *const *)levels);
        ok = d->hw != NULL;
        if (ok) {                   /* (modern texture depth: its companion; nothing with the options off) */
            long long npT = nperfNow();     /* (RCCARSRE_FRAMELOG) */
            texDepthUpload(t, nrD8Of(d->hw), (const unsigned char *const *)levels, (int)p->h.width, (int)p->h.height,
                           mips);
            nperfAdd(NP_COMP, t->name, npT);
        }
        if (ok)                     /* (native renderer DepthGrids: the field of a lattice's holes, ngrid.c) */
            ngridTexUpload(t, nrD8Of(d->hw), levels[0], (int)p->h.width, (int)p->h.height);
        if (ok)                     /* (modern emissive texture: a mod's <name>_emit) */
            texEmitUpload(t, nrD8Of(d->hw));
        if (ok)                     /* (modern Grass: the colours of the grass textures, light maps) */
            nvegTexUpload(t, (const unsigned char *const *)levels, (int)p->h.width, (int)p->h.height, mips);
        if (ok)                     /* (native renderer DepthClouds / Volumetrics: the sky textures, natmo.c) */
            natmoTexUpload(t->name, nrD8Of(d->hw), levels[0], (int)p->h.width, (int)p->h.height);
        if (ok)                     /* (native renderer SmoothGeometry: how a wheel's lip is painted, nsmooth.c) */
            nsmoothTexUpload(t->name, levels[0], (int)p->h.width, (int)p->h.height);
    }
    for (i = 0; i < mips; i++)
        memFree(levels[i]);
    if (ok)
        t->state |= 0x4000000;
    return ok;
}

/* @ 0x46b0e0 / 0x46ab90 */
static void texRelease(TEXTURE *t)
{
    TEXDRV *d = (TEXDRV *)t->driver;
    if (!d || !(t->state & 0x4000000))
        return;
    t->state &= ~0x4000000u;
    texDepthCollect(1);             /* (its companion may still be in work: src\modern\texdepth.c) */
    nvegTexRelease(t);               /* (modern Grass) */
    nrTexRelease(d->hw);
    d->hw = NULL;
    nrTexRelease(d->cube);
    d->cube = NULL;
    nrTexRelease(d->alt);
    d->alt = NULL;
}

/* @ 0x46b0f0  the texture manager's driver procedure */
int drvTexProc(TEXTURE *t, int op)
{
    int s;
    switch (op) {
    case TEXOP_ON:
        return 1;
    case TEXOP_OFF:                 /* 0x46ad30: no texture on any stage */
        for (s = 0; s < NR_STAGES; s++)
            P.tex[s] = NULL;
        return 1;
    case TEXOP_UPLOAD:
        return texUpload(t);
    case TEXOP_RELEASE:
        texRelease(t);
        return 1;
    case TEXOP_FRAME:
        s_texMemFrame = 0;
        s_frame++;
        return 1;
    }
    return 1;
}

/* @ 0x46ad90  texture address modes from GLTX bits 1 / 2 (clamp u / v) */
int drvTexAddress(TEXTURE *t, int stage)
{
    int clamp;
    if (!t || stage < 0 || stage >= NR_STAGES)
        return 0;
    clamp = texIsPlaceholder(t) ? 0 : (int)(t->state & 3);     /* (rebuild only: a placeholder always tiles) */
    P.st[stage].addrU = (clamp & 1) ? 3 : 1;
    P.st[stage].addrV = (clamp & 2) ? 3 : 1;
    return 1;
}

/* (veg, Foliage's shadow casters) t's own picture on the GPU, NULL when it is not uploaded */
struct NRTEX *drvTexHw(TEXTURE *t)
{
    TEXDRV *d = t ? (TEXDRV *)t->driver : NULL;
    return d && (t->state & 0x4000000) && !(t->state & TEXS_CUBE) ? d->alt ? d->alt : d->hw : NULL;
}

/* @ 0x46aeb0  t on a stage (NULL: none); a 2D texture gets TEXTURETRANSFORMFLAGS 2 with mode option 0x4000000, a
 * cube 3 */
TEXTURE *g_drvLastTex[4];

int drvTexSetSource(TEXTURE *t, int stage)
{
    TEXDRV *d;
    if (stage < 0 || stage >= NR_STAGES)
        return 0;
    g_drvLastTex[stage] = t;
    if (!t) {
        P.tex[stage] = NULL;
        return 1;
    }
    d = (TEXDRV *)t->driver;
    d->stage = stage;
    if (!(t->state & 0x4000000) || !((t->state & TEXS_CUBE) ? d->cube : d->hw)) {
        logLevel(5, "txmD3D8SetSource: ERROR: can't set texture %s\n", t->name);
        return 0;
    }
    if (d->frame != s_frame) {
        s_texMemFrame += t->unk64;
        d->frame = s_frame;
    }
    if (!(t->state & TEXS_CUBE)) {
        P.tex[stage] = d->alt ? d->alt : d->hw;
        if (modeFlags() & 0x4000000)
            P.st[stage].xform = 2;
        return 1;
    }
    if (!(modeFlags() & 0x4000000)) {
        logErr("txmD3D8SetSource: ERROR: this hardware can't use cube maps");
        return 1;
    }
    P.tex[stage] = d->cube;
    P.st[stage].xform = 3;
    return 1;
}

/* @ 0x46ae20  PTR 0x564538: the stage follows the texture kind (lightmap 0x10, cube 0x80, detail 0x40: stage 1) */
static int texUseProc(TEXTURE *t)
{
    int stage = 0;
    if (!t) {
        P.tex[0] = NULL;
        return 1;
    }
    if (g_drv.multiTexture && ((t->state & 0x10) || (t->state & TEXS_CUBE)))
        stage = 1;
    if (g_drv.multiTexture && g_drv.maxStages > 1 && (t->state & 0x40))
        stage = 1;
    return drvTexSetSource(t, stage);
}

/* @ 0x46ad70  DAT 0x1476398 */
static void texAfterUse(TEXTURE *t)
{
    TEXDRV *d = (TEXDRV *)t->driver;
    if (d)
        drvTexAddress(t, d->stage);
}

/* @ 0x45c6e0  blend modes: 0 off, 1 multiply, 2 alpha, 3 additive, 4 inverse multiply, 5 2x modulate, 6 add */
void drvSetBlendMode(int mode)
{
    if (!mode) {
        P.blendOn = 0;
        return;
    }
    P.blendOn = 1;
    switch (mode) {
    case 1:
        if ((g_drv.srcBlendCaps & 1) && (g_drv.destBlendCaps & 4)) {
            P.srcBlend = 1;
            P.dstBlend = 3;
        } else if ((g_drv.srcBlendCaps & 0x100) && (g_drv.destBlendCaps & 1)) {
            P.srcBlend = 9;
            P.dstBlend = 1;
        }
        break;
    case 2:
        P.srcBlend = 5;
        P.dstBlend = 6;
        break;
    case 3:
        P.srcBlend = 5;
        P.dstBlend = (g_drv.destBlendCaps & 2) ? 2 : 6;
        break;
    case 4:
        P.srcBlend = 1;
        P.dstBlend = 4;
        break;
    case 5:
        P.srcBlend = 9;
        P.dstBlend = 3;
        break;
    case 6:
        P.srcBlend = 2;
        P.dstBlend = 2;
        break;
    }
}

/* Modern AdditiveFog ([Fixes], not in the original; drv.c): an added object fogs towards black */
static unsigned s_addFogSaved;
static int s_addFog;

static void additiveFog(unsigned f)
{
    if (g_modern.additiveFog && (f & 1) && !(f & 2) && (f & 4)) {
        if (P.fogColor != 0xff000000u) {
            s_addFogSaved = P.fogColor;
            P.fogColor = 0xff000000u;
            s_addFog = 1;
        }
    } else if (s_addFog) {
        if (P.fogColor == 0xff000000u)
            P.fogColor = s_addFogSaved;
        s_addFog = 0;
    }
}

/* @ 0x45c3c0 */
void drvBlendFlags(unsigned f)
{
    additiveFog(f);
    if (!(f & 1))
        drvSetBlendMode(0);
    else if (f & 2)
        drvSetBlendMode(2);
    else if (f & 4)
        drvSetBlendMode(3);
    else if (f & 0x10)
        drvSetBlendMode(4);
    else if (f & 0x20)
        drvSetBlendMode(5);
}

/* @ 0x45c980  texture stage setups from the material flags (0x400 no texture, 0x8000 dot product, 0x20 2x modulated
 * MODULATEALPHA_ADDCOLOR, 0x20000 / 0x1000 the light map on stage 1, 0x2000 / 0x4000 the next stage, 0x100 TFACTOR,
 * 0x200 texture only, 0x1000000 / 0x2000000 stage 1 modulate / add) */
void drvSetTexStages(unsigned f)
{
    int s1, nStages, next;
    P.st[2].cop = NRTOP_DISABLE;
    P.st[2].aop = NRTOP_DISABLE;
    P.st[1].cop = NRTOP_DISABLE;
    P.st[1].aop = NRTOP_DISABLE;
    P.st[0].set = 0;
    P.st[0].gen = 0;
    if (f & 0x400) {
        unsigned src = (f & 0x100) ? NRTA_TFACTOR : NRTA_DIFFUSE;
        P.st[0].cop = NRTOP_SELECTARG1;
        P.st[0].ca1 = (unsigned char)src;
        P.st[0].aop = NRTOP_SELECTARG1;
        P.st[0].aa1 = (unsigned char)src;
        P.st[1].cop = NRTOP_DISABLE;
        P.st[1].aop = NRTOP_DISABLE;
        return;
    }
    if (f & 0x8000) {
        stColor(0, NRTOP_DOTPRODUCT3, NRTA_TEXTURE, NRTA_TFACTOR);
        P.st[0].set = 0, P.st[0].gen = 0;
        P.st[0].aop = NRTOP_DISABLE;
        P.st[0].aa1 = NRTA_TEXTURE;
        P.st[0].aa2 = NRTA_DIFFUSE;
        stColor(1, 8, NRTA_TEXTURE, NRTA_CURRENT);  /* D3DTOP_ADDSIGNED */
        P.st[1].set = 0, P.st[1].gen = 0;
        return;
    }
    if (f & 0x20) {
        stColor(0, NRTOP_MODULATEALPHA_ADDCOLOR, NRTA_DIFFUSE, NRTA_TEXTURE);
        P.st[0].set = 0, P.st[0].gen = 0;
        P.st[0].aop = NRTOP_SELECTARG1;
        P.st[0].aa1 = NRTA_DIFFUSE;
        P.st[1].aop = NRTOP_DISABLE;
        P.st[1].cop = NRTOP_DISABLE;
        return;
    }
    if (!(f & 0x20000) && (!g_drv.multiTexture || !(f & 0x1000) || !(modeFlags() & 0x80000))) {
        s1 = 0;
        P.st[1].cop = NRTOP_DISABLE;
        P.st[1].aop = NRTOP_DISABLE;
    } else {
        s1 = 1;                     /* stage 1: lightmap, modulate */
        stColor(1, NRTOP_MODULATE, NRTA_TEXTURE, NRTA_CURRENT);
        P.st[1].set = 1, P.st[1].gen = 0;
    }
    nStages = g_drv.multiTexture ? g_drv.maxStages : 1;
    next = s1 + 1;
    if (next < nStages) {
        if (f & 0x2000) {           /* blend the next stage's texture by its alpha */
            stColor(next, NRTOP_ADD, NRTA_TEXTURE, NRTA_CURRENT);
            P.st[next].aop = NRTOP_DISABLE;
            P.st[next].set = 2, P.st[next].gen = 0;
            if (s1 + 2 < NR_STAGES)
                P.st[s1 + 2].cop = NRTOP_DISABLE;
        }
    } else if (f & 0x2000) {
        stColor(0, NRTOP_ADD, NRTA_TEXTURE, NRTA_CURRENT);
    }
    if (next < nStages && (f & 0x4000))
        stColor(next, NRTOP_MODULATEALPHA_ADDCOLOR, NRTA_CURRENT, NRTA_TEXTURE);
    if (f & 0x200) {
        P.st[0].cop = NRTOP_SELECTARG1;
        P.st[0].ca1 = NRTA_TEXTURE;
        P.st[0].aop = NRTOP_SELECTARG1;
        P.st[0].aa1 = NRTA_TEXTURE;
    } else {
        unsigned arg2 = (f & 0x100) ? NRTA_TFACTOR : NRTA_DIFFUSE;
        stColor(0, NRTOP_MODULATE, NRTA_TEXTURE, arg2);
        P.st[0].aop = NRTOP_MODULATE;
        P.st[0].aa1 = NRTA_TEXTURE;
        P.st[0].aa2 = (unsigned char)arg2;
    }
    if (f & 0x1000000) {
        P.st[1].set = 1, P.st[1].gen = 0;
        stColor(1, NRTOP_MODULATE, NRTA_TEXTURE, NRTA_CURRENT);
        P.st[1].aop = NRTOP_MODULATE;
        P.st[1].aa1 = NRTA_TEXTURE;
        P.st[1].aa2 = NRTA_CURRENT;
    } else if (f & 0x2000000) {
        stColor(1, NRTOP_ADD, NRTA_TEXTURE, NRTA_CURRENT);
        P.st[1].aop = NRTOP_DISABLE;
    }
}

static void useLayer(TEXTURE *t)
{
    if (t && texUse(t))
        texAfterUse(t);
}

/* the sequence inlined in 0x466350 (0x46665e .. 0x4666ca) */
void drvUseTexture(TEXTURE *t)
{
    if (!t)
        texUse(NULL);
    else if (t->state & TEXS_UPLOADED)
        useLayer(t);
}

/* @ 0x45c410 */
void drvSetState(RENDMAT *m)
{
    LAYERSETUP local;
    LAYERSETUP *s;
    if (m->nLayers < 1) {
        drvBlendFlags(m->flags);
        drvSetTexStages(0x400);
        return;
    }
    if (!m->setup) {
        m->setup = &local;
        matSortLayers(m->nLayers, m->layer, m->slot, &local);
    }
    s = (LAYERSETUP *)m->setup;
    drvBlendFlags(m->flags);
    if (SETUP_BAS1(s) && (SETUP_BAS1(s)->state & TEXS_UPLOADED))
        useLayer(SETUP_BAS1(s));
    if (!SETUP_BAS2(s)) {
        TEXTURE *lm = SETUP_LM1(s);
        if (!lm)
            drvTexSetSource(g_texWhite, 1);
        else if (g_drv.multiTexture && (modeFlags() & 0x80000) && (m->flags & 0x1000) &&
                 (lm->state & TEXS_UPLOADED))
            useLayer(lm);
    } else {
        drvTexSetSource(SETUP_BAS2(s), 1);
        drvTexAddress(SETUP_BAS2(s), 1);
    }
    if (g_drv.multiTexture && g_drv.maxStages >= 2 && (m->flags & 0x4000) && !(m->flags & 0x1000) &&
        (modeFlags() & 0x4000000)) {
        if (!m->detail)
            texUse(NULL);           /* sic: clears stage 0 */
        else if (m->detail->state & TEXS_UPLOADED)
            useLayer(m->detail);
    }
    if ((m->flags & 0x100) && g_drvTFactor != m->tfactor) {
        P.tfactor = m->tfactor;
        g_drvTFactor = m->tfactor;
    }
    drvSetTexStages(m->flags);
    if (m->setup == &local)
        m->setup = NULL;
}

void drvSetProjection(float a, float b)
{
    s_projA = a;
    s_projB = b;
}

static void vert2d(NRVERTEX2D *o, const RENDVERTEX *v)
{
    o->x = v->x;
    o->y = v->y;
    o->z = v->z;
    o->rhw = v->rhw;
    o->color = v->color;
    o->u0 = v->u0;
    o->v0 = v->v0;
    o->u1 = v->u1;
    o->v1 = v->v1;
}

/* @ 0x461c20 + 0x463a60  rhw for 3D vertices (from the projection), 0.99999 for screen ones; a fan, no culling */
int drvDrawPoly(int n, RENDVERTEX *v, RENDMAT *m)
{
    NRVERTEX2D out[64];
    int i;
    for (i = 0; i < n; i++) {
        if (m->flags & RENDF_SCREEN) {
            v[i].rhw = 0.99999f;    /* 0x3f7fff58 */
            v[i].z = 0.0f;
        } else {
            float z = v[i].z, bias;
            v[i].rhw = (float)(1.0 / (double)z);
            if (m->flags & 0x100000) {      /* unk08 holds a float depth offset */
                memcpy(&bias, &m->unk08, sizeof(bias));
                v[i].z = (float)((double)s_projA - (double)s_projB / ((double)bias + z));
            } else {
                v[i].z = (float)((double)s_projA - (double)s_projB / z);
            }
        }
    }
    if (m->flags & RENDF_SCREEN) {
        if (g_drvZBias) {
            P.zBias = 0;
            g_drvZBias = 0;
        }
    } else if (g_drvZBias != 3) {
        P.zBias = 3;
        g_drvZBias = 3;
    }
    if (g_drvCull != 1) {
        P.cull = 1;
        g_drvCull = 1;
    }
    if (n > 64)
        n = 64;
    for (i = 0; i < n; i++)
        vert2d(&out[i], &v[i]);
    nrDraw2D(NRPT_TRIANGLEFAN, out, n);
    return 1;
}

/* @ 0x461ff0  a world polygon of two layers (the car's wake and waterline): z bias 8, culling off; layer 0 on stage 0,
 * layer 1 on stage 1; stage 0 colour = alpha = TEXTURE x DIFFUSE (set 0); stage 1 colour = CURRENT, alpha = CURRENT x
 * TEXTURE (set 1). Interim as drv.c: the vertices come transformed and near-clipped by rend.c */
int drvDrawPolyLayers2(int n, RENDVERTEX *v, RENDMAT *m)
{
    NRVERTEX2D out[64];
    int i;
    if (g_drvZBias != 8) {
        P.zBias = 8;
        g_drvZBias = 8;
    }
    if (g_drvCull != 1) {
        P.cull = 1;
        g_drvCull = 1;
    }
    drvTexSetSource(m->layer[0], 0);
    drvTexSetSource(m->layer[1], 1);
    stColor(0, NRTOP_MODULATE, NRTA_TEXTURE, NRTA_DIFFUSE);
    P.st[0].aop = NRTOP_MODULATE;
    P.st[0].aa1 = NRTA_TEXTURE;
    P.st[0].aa2 = NRTA_DIFFUSE;
    P.st[0].set = 0, P.st[0].gen = 0;
    P.st[1].cop = NRTOP_SELECTARG1;
    P.st[1].ca1 = NRTA_CURRENT;
    P.st[1].aop = NRTOP_MODULATE;
    P.st[1].aa1 = NRTA_CURRENT;
    P.st[1].aa2 = NRTA_TEXTURE;
    P.st[1].set = 1, P.st[1].gen = 0;
    if (n > 64)
        n = 64;
    for (i = 0; i < n; i++) {
        float z = v[i].z;
        vert2d(&out[i], &v[i]);
        out[i].z = (float)((double)s_projA - (double)s_projB / z);
        out[i].rhw = (float)(1.0 / (double)z);
    }
    nrDraw2D(NRPT_TRIANGLEFAN, out, n);
    return 1;
}

/* @ 0x462500  a line (screen vertices like polygons; 3D ones get only their depth) */
int drvDrawLine(RENDVERTEX *a, RENDVERTEX *b, RENDMAT *m)
{
    NRVERTEX2D out[2];
    RENDVERTEX *v[2];
    int i;
    a->z = (float)((double)s_projA - (double)s_projB / a->z);
    b->z = (float)((double)s_projA - (double)s_projB / b->z);
    v[0] = a;
    v[1] = b;
    for (i = 0; i < 2; i++) {
        vert2d(&out[i], v[i]);
        if (m->flags & RENDF_SCREEN) {
            out[i].rhw = 0.99999f;
            out[i].z = 0.0f;
        }
    }
    nrDraw2D(NRPT_LINELIST, out, 2);
    return 1;
}

/* @ 0x45dd70  the render states after the device is created */
void drvDefaultStates(void)
{
    g_drvZBias = -1;
    g_drvCull = -1;
    g_drv.multiTexture = 0;
    g_drv.maxStages = 1;
    P.zWrite = 1;
    P.zFunc = 4;
    P.fogOn = 0;
    P.fogStart = 0.5f;
    P.fogEnd = 1.0f;
    P.fogColor = 0xffb5b5ffu;
    P.cull = 1;
    P.fill = 3;
    P.lighting = 0;
    P.localViewer = 0;              /* LOCALVIEWER 0 (drv.c 0x45dd70; the modern envCube sets 1 for an object) */
    P.alphaOn = 0;                  /* ALPHATESTENABLE 0, ALPHAFUNC 8, ALPHAREF 0 */
    P.alphaFunc = 8;
    P.alphaRef = 0;
    /* (SHADEMODE 2 Gouraud, DITHERENABLE 0, EDGEANTIALIAS 0, MULTISAMPLEANTIALIAS 0, SPECULARENABLE 0,
     * NORMALIZENORMALS 0: what the native shaders do always) */
}

/* @ 0x45d7b0  filters of stages 0 and 1 */
void drvSetFilters(int bilinear, int mipmaps, int mipFilter, int aniso)
{
    unsigned char f = bilinear ? (aniso ? 3 : 2) : 1, mip = mipFilter ? 2 : 1;
    P.st[0].magF = P.st[0].minF = f;
    P.st[0].mipF = mipmaps ? mip : 0;
    if (g_drv.multiTexture) {
        P.st[1].magF = P.st[1].minF = f;
        P.st[1].mipF = mipmaps ? (bilinear ? 2 : mip) : 0;
    }
    P.st[0].lodBias = -1.0f;        /* 0xbf800000 */
    if (g_drv.multiTexture)
        P.st[1].lodBias = -1.0f;
}

/* 0x56312c .. 0x563140: the depth range of driver op 0x10, never read back (see drv.c) */
static float s_zNear = 0.01f, s_zFar = 500.0f;

/* @ 0x460fa0 */
void drvSetZRange(float zmin, float zmax)
{
    s_zNear = zmin;
    s_zFar = zmax;
    (void)s_zNear, (void)s_zFar;
}

/* @ 0x45dc90  the z buffer (always on here) */
void drvSetZEnable(int w)
{
    (void)w;
}

/* @ 0x45dd00 */
void drvSetMultiStage(int on)
{
    g_drv.multiTexture = on;
    g_drv.maxStages = on ? NR_STAGES : 1;
}

/* @ 0x45dc00 */
void drvSetZFunc(int on)
{
    P.zFunc = on ? 4 : 8;
}

/* @ 0x45dc60 */
void drvSetZWrite(int on)
{
    P.zWrite = (unsigned char)(on != 0);
}

static unsigned s_trackFog;         /* the colour set last, whatever the passes did to FOGCOLOR since */

/* (native renderer, natmo.c) the fog as fog.c set it for this frame: 0xRRGGBB and the density */
unsigned drvTrackFog(float *density)
{
    *density = s_fogDensity;
    return s_trackFog & 0xffffffu;
}

/* @ 0x4618e0  driver op 0xb: FOGCOLOR now, the range and density kept for the switch */
void drvSetFogParams(unsigned color, float start, float end, float density)
{
    P.fogColor = color;
    s_trackFog = color;
    if (start < 0.0f)
        start = 0.0f;
    if (end < start)
        end = start;
    s_fogEnd = end;
    s_fogDensity = density;
    s_fogStart = start;
}

/* @ 0x461970  the fog switch: on only with mode option 0x20000; EXP table fog (the caps of a table-fog device) */
int drvSetFog(int on)
{
    int old = s_fogState;
    s_fogState = (modeFlags() & 0x20000) ? on : 0;
    P.fogOn = (unsigned char)(s_fogState != 0);
    if (s_fogState) {
        P.fogStart = s_fogStart;
        P.fogEnd = s_fogEnd;
        P.fogDensity = s_fogDensity;
        P.fogMode = (unsigned char)s_fogTableMode;
    }
    return old;
}

/* Modern (Lua rc.fog): 1 EXP (the original's), 3 LINEAR */
void drvSetFogTableMode(int mode)
{
    s_fogTableMode = mode == 3 ? 3 : 1;
}

/* @ 0x461960 */
int drvGetFog(void)
{
    return s_fogState;
}

/* @ 0x461180  the renderer callbacks and the fill mode (wireframe with mode option 0x100000) */
void drvInstallRend(void)
{
    g_rendDrv.setState = drvSetState;
    g_rendDrv.drawPoly = drvDrawPoly;
    g_rendDrv.drawLine = drvDrawLine;
    g_rendDrv.drawPolyLayers2 = drvDrawPolyLayers2;
    g_rendDrv.blendFlags = drvBlendFlags;
    drvInstall3D();
    P.fill = (modeFlags() & 0x100000) ? 2 : 3;
}

/* @ 0x46aad0  the texture manager's driver */
void drvInstallTex(void)
{
    g_drv.srcBlendCaps = 0xffffffffu;
    g_drv.destBlendCaps = 0xffffffffu;
    if (!g_drv.modeFlags)
        g_drv.modeFlags = &s_noOptions;
    texSetDriver((int)sizeof(TEXDRV), drvTexProc, NULL, NULL, NULL);
    texSetUseProcs(texUseProc, (void *)texAfterUse);
}
