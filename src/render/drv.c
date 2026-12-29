/* The renderer driver (0x45c000 - 0x46d000), ported from Direct3D 8 onto the d3d8emu layer: material state
 * (0x45c410), blend modes (0x45c6e0), texture stage setups (0x45c980), texture binding (0x46ae20, 0x46aeb0,
 * 0x46ad90) and upload (0x46b0f0), polygons (0x461c20 / 0x463a60). The device creation and capability probing of
 * the original are replaced by the Direct3D 11 device, which supports every capability the driver asks for.
 * The SetRenderState / SetTextureStageState calls keep their order and values; the original's per-state caches
 * are kept by d3d8emu instead. */
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "csi.h"
#include "d3d8emu.h"
#include "drv.h"
#include "texdepth.h"
#include "net.h"
#include "modern.h"

typedef struct TEXDRV {             /* driver data per texture, 0x30 bytes in the original */
    TEXTURE *tex;                   /* +0x00 */
    unsigned unk04, unk08;
    D8TEXTURE *hw;                  /* +0x0c IDirect3DTexture8 */
    void *unk10, *unk14;
    D8TEXTURE *cube;                /* +0x18 */
    D8TEXTURE *alt;                 /* +0x1c used instead of +0x0c when set */
    void *unk20;
    int slot;                       /* +0x24 */
    unsigned frame;                 /* +0x28 frame it was last counted in */
    int stage;                      /* +0x2c stage it was last set on */
} TEXDRV;

DRVSYS g_drv;
unsigned g_drvTFactor = 0xffffffffu;    /* 0xe2b818 the TEXTUREFACTOR last set (the 3D path shares it) */
static unsigned s_noOptions;
static unsigned s_frame;            /* 0x1476340 */
static int s_texMemFrame;           /* 0x147652c */
static float s_projA, s_projB;      /* 0xe32ab0, 0xe32ab4: z' = A - B / z */
static int s_fogState;              /* 0xe32afc the fog switch of 0x461970 (0x461960 reads it) */
static int s_fogTableMode = 1;      /* modern (drvSetFogTableMode): FOGTABLEMODE of 0x461970, 1 EXP as the original */
static float s_fogStart, s_fogEnd = 1.0f, s_fogDensity;   /* 0xe32ab8, 0xe32ac0, 0xe32abc (op 0xb, 0x4618e0) */

#define TSS d8SetTextureStageState
#define RS d8SetRenderState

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

/* ---- textures ---- */

/* @ 0x46ba60 _txmD3D8LoadTexture_CSI2D3D8_CubeMap (simplified like texUpload): CreateCubeTexture (device +0x58)
 * with the edge of the texture's own picture (+0x4c), then for the faces 0 .. 5 (D3DCUBEMAP_FACES +X, -X, +Y, -Y,
 * +Z, -Z) their pictures <name>.1 .. .6 (+0x74 + 4 face, tex.c) level by level (LockRect +0x40 / 0x4428e0 /
 * UnlockRect +0x44); the levels: the mip count when the device has D3DPTEXTURECAPS_MIPCUBEMAP, else 1 (here: the
 * levels every face has). The texture goes to the driver data's cube slot (+0x18) and gets state 0x4000000. */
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
        d->cube = d8CreateCubeTexture(size, mips, (const unsigned char *const *)levels);
        ok = d->cube != NULL;
    }
    for (i = 0; i < 6 * mips; i++)
        memFree(levels[i]);
    if (ok) {
        t->state |= 0x4000000;
        logLevel(5, "txm: cube texture %s %ix%i, %i level(s)\n", t->name, size, size, mips);
    } else {
        logErr("_txmD3D8LoadTexture_CSI2D3D8_CubeMap: ERROR: Can't create cubemap texture! (%s)", t->name);
    }
    return ok;
}

/* @ 0x46b600 (simplified): the picture's mip levels as B8G8R8A8; the original picks a Direct3D 8 format
 * (16 / 32 bit, DXT when Tex_Compress) and can build missing mips */
static int texUpload(TEXTURE *t)
{
    TEXDRV *d = (TEXDRV *)t->driver;
    csiPICTURE *p = t->pic;
    unsigned char *levels[CSI_MAX_MIPS];
    int mips, i, ok = 1;
    if (!d || !p)
        return 0;
    netKeepAlive();                 /* (modern: a level's many uploads, with their texture depth companions, may hold
                                     * the main thread for seconds; the network peers are pinged meanwhile) */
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
        d->hw = d8CreateTexture((int)p->h.width, (int)p->h.height, mips, (const unsigned char *const *)levels);
        ok = d->hw != NULL;
        if (ok)                     /* (modern texture depth: its companion; nothing with the options off) */
            texDepthUpload(t, d->hw, (const unsigned char *const *)levels, (int)p->h.width, (int)p->h.height, mips);
        if (ok)                     /* (modern emissive texture: a mod's <name>_emit) */
            texEmitUpload(t, d->hw);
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
    d8ReleaseTexture(d->hw);
    d->hw = NULL;
    d8ReleaseTexture(d->cube);
    d->cube = NULL;
    d8ReleaseTexture(d->alt);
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
        for (s = 0; s < D8_STAGES; s++)
            d8SetTexture((unsigned)s, NULL);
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
    if (!t)
        return 0;
    clamp = texIsPlaceholder(t) ? 0 : (int)(t->state & 3);     /* (rebuild only: a placeholder always tiles) */
    TSS((unsigned)stage, D8TSS_ADDRESSU, (clamp & 1) ? 3 : 1);
    TSS((unsigned)stage, D8TSS_ADDRESSV, (clamp & 2) ? 3 : 1);
    return 1;
}

/* @ 0x46aeb0  t on a stage (NULL: none) */
TEXTURE *g_drvLastTex[4];

int drvTexSetSource(TEXTURE *t, int stage)
{
    TEXDRV *d;
    if (stage >= 0 && stage < 4)
        g_drvLastTex[stage] = t;
    if (!t) {
        d8SetTexture((unsigned)stage, NULL);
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
        d8SetTexture((unsigned)stage, d->alt ? d->alt : d->hw);
        if (modeFlags() & 0x4000000)
            TSS((unsigned)stage, D8TSS_TEXTURETRANSFORMFLAGS, 2);
        return 1;
    }
    if (!(modeFlags() & 0x4000000)) {
        logErr("txmD3D8SetSource: ERROR: this hardware can't use cube maps");
        return 1;
    }
    d8SetTexture((unsigned)stage, d->cube);
    TSS((unsigned)stage, D8TSS_TEXTURETRANSFORMFLAGS, 3);
    return 1;
}

/* @ 0x46ae20  PTR 0x564538: the stage follows the texture kind (lightmap 0x10, cube 0x80, detail 0x40: stage 1) */
static int texUseProc(TEXTURE *t)
{
    int stage = 0;
    if (!t) {
        d8SetTexture(0, NULL);
        return 1;
    }
    if (g_drv.multiTexture && ((t->state & 0x10) || (t->state & TEXS_CUBE)))
        stage = 1;
    if (g_drv.multiTexture && g_drv.maxStages > 1 && (t->state & 0x40))
        stage = 1;
    return drvTexSetSource(t, stage);
}

/* @ 0x46ad70  DAT 0x1476398: address modes of a texture on the stage it was set on */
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
        RS(D8RS_ALPHABLENDENABLE, 0);
        return;
    }
    RS(D8RS_ALPHABLENDENABLE, 1);
    switch (mode) {
    case 1:
        if ((g_drv.srcBlendCaps & 1) && (g_drv.destBlendCaps & 4)) {
            RS(D8RS_SRCBLEND, 1);
            RS(D8RS_DESTBLEND, 3);
        } else if ((g_drv.srcBlendCaps & 0x100) && (g_drv.destBlendCaps & 1)) {
            RS(D8RS_SRCBLEND, 9);
            RS(D8RS_DESTBLEND, 1);
        }
        break;
    case 2:
        RS(D8RS_SRCBLEND, 5);
        RS(D8RS_DESTBLEND, 6);
        break;
    case 3:
        RS(D8RS_SRCBLEND, 5);
        RS(D8RS_DESTBLEND, (g_drv.destBlendCaps & 2) ? 2 : 6);
        break;
    case 4:
        RS(D8RS_SRCBLEND, 1);
        RS(D8RS_DESTBLEND, 4);
        break;
    case 5:
        RS(D8RS_SRCBLEND, 9);
        RS(D8RS_DESTBLEND, 3);
        break;
    case 6:
        RS(D8RS_SRCBLEND, 2);
        RS(D8RS_DESTBLEND, 2);
        break;
    }
}

/* Modern (RcCarsRe.ini [Fixes] AdditiveFog, not in the original): Direct3D 8's fog mixes FOGCOLOR into the colour
 * before the blend, so an added (blend mode 3, SRCALPHA / ONE) object's black became (1 - f) x FOGCOLOR - a hazy
 * square around a glow (2026-12-10, the extension mod's AREA51 saucer lamps; the UFOs, ufo.c, likewise). Its
 * FOGCOLOR is black instead, so it fades out with the distance; the colour that was set comes back at the next
 * other blend (unless someone set another one meanwhile: drv3d.c's passes and the frame's fog set their own) */
static unsigned s_addFogSaved;
static int s_addFog;

static void additiveFog(unsigned f)
{
    unsigned c;
    if (g_modern.additiveFog && (f & 1) && !(f & 2) && (f & 4)) {
        c = d8GetRenderState(D8RS_FOGCOLOR);
        if (c != 0xff000000u) {
            s_addFogSaved = c;
            d8SetRenderState(D8RS_FOGCOLOR, 0xff000000u);
            s_addFog = 1;           /* (only a black this set is given back: another's stays) */
        }
    } else if (s_addFog) {
        if (d8GetRenderState(D8RS_FOGCOLOR) == 0xff000000u)
            d8SetRenderState(D8RS_FOGCOLOR, s_addFogSaved);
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

/* @ 0x45c980  texture stage setups from the material flags (0x400 no texture, 0x8000 env, 0x20 / 0x20000 / 0x1000
 * lightmap variants, 0x2000 / 0x4000 second stage, 0x100 TFACTOR, 0x200 texture only, 0x1000000 / 0x2000000) */
void drvSetTexStages(unsigned f)
{
    int s1, nStages, next;
    TSS(2, D8TSS_COLOROP, 1);
    TSS(2, D8TSS_ALPHAOP, 1);
    TSS(1, D8TSS_COLOROP, 1);
    TSS(1, D8TSS_ALPHAOP, 1);
    TSS(0, D8TSS_TEXCOORDINDEX, 0);
    if (f & 0x400) {
        unsigned src = (f & 0x100) ? 3 : 0;     /* TFACTOR or DIFFUSE */
        TSS(0, D8TSS_COLOROP, 2);
        TSS(0, D8TSS_COLORARG1, src);
        TSS(0, D8TSS_ALPHAOP, 2);
        TSS(0, D8TSS_ALPHAARG1, src);
        TSS(1, D8TSS_COLOROP, 1);
        TSS(1, D8TSS_ALPHAOP, 1);
        return;
    }
    if (f & 0x8000) {
        TSS(0, D8TSS_COLOROP, 0x18);
        TSS(0, D8TSS_COLORARG1, 2);
        TSS(0, D8TSS_COLORARG2, 3);
        TSS(0, D8TSS_TEXCOORDINDEX, 0);
        TSS(0, D8TSS_ALPHAOP, 1);
        TSS(0, D8TSS_ALPHAARG1, 2);
        TSS(0, D8TSS_ALPHAARG2, 0);
        TSS(1, D8TSS_COLOROP, 8);
        TSS(1, D8TSS_COLORARG1, 2);
        TSS(1, D8TSS_COLORARG2, 1);
        TSS(1, D8TSS_TEXCOORDINDEX, 0);
        return;
    }
    if (f & 0x20) {
        TSS(0, D8TSS_COLOROP, 0x12);
        TSS(0, D8TSS_COLORARG1, 0);
        TSS(0, D8TSS_COLORARG2, 2);
        TSS(0, D8TSS_TEXCOORDINDEX, 0);
        TSS(0, D8TSS_ALPHAOP, 2);
        TSS(0, D8TSS_ALPHAARG1, 0);
        TSS(1, D8TSS_ALPHAOP, 1);
        TSS(1, D8TSS_COLOROP, 1);
        return;
    }
    if (!(f & 0x20000) && (!g_drv.multiTexture || !(f & 0x1000) || !(modeFlags() & 0x80000))) {
        s1 = 0;
        TSS(1, D8TSS_COLOROP, 1);
        TSS(1, D8TSS_ALPHAOP, 1);
    } else {
        s1 = 1;                     /* stage 1: lightmap, modulate */
        TSS(1, D8TSS_COLOROP, 4);
        TSS(1, D8TSS_COLORARG1, 2);
        TSS(1, D8TSS_COLORARG2, 1);
        TSS(1, D8TSS_TEXCOORDINDEX, 1);
    }
    nStages = g_drv.multiTexture ? g_drv.maxStages : 1;
    next = s1 + 1;
    if (next < nStages) {
        if (f & 0x2000) {           /* blend the next stage's texture by its alpha */
            TSS((unsigned)next, D8TSS_COLOROP, 7);
            TSS((unsigned)next, D8TSS_COLORARG1, 2);
            TSS((unsigned)next, D8TSS_COLORARG2, 1);
            TSS((unsigned)next, D8TSS_ALPHAOP, 1);
            TSS((unsigned)next, D8TSS_TEXCOORDINDEX, 2);
            TSS((unsigned)(s1 + 2), D8TSS_COLOROP, 1);
        }
    } else if (f & 0x2000) {
        TSS(0, D8TSS_COLOROP, 7);
        TSS(0, D8TSS_COLORARG1, 2);
        TSS(0, D8TSS_COLORARG2, 1);
    }
    if (next < nStages && (f & 0x4000)) {
        TSS((unsigned)next, D8TSS_COLOROP, 0x12);
        TSS((unsigned)next, D8TSS_COLORARG1, 1);
        TSS((unsigned)next, D8TSS_COLORARG2, 2);
    }
    if (f & 0x200) {
        TSS(0, D8TSS_COLOROP, 2);
        TSS(0, D8TSS_COLORARG1, 2);
        TSS(0, D8TSS_ALPHAOP, 2);
        TSS(0, D8TSS_ALPHAARG1, 2);
    } else {
        unsigned arg2 = (f & 0x100) ? 3 : 0;
        TSS(0, D8TSS_COLOROP, 4);
        TSS(0, D8TSS_COLORARG1, 2);
        TSS(0, D8TSS_COLORARG2, arg2);
        TSS(0, D8TSS_ALPHAOP, 4);
        TSS(0, D8TSS_ALPHAARG1, 2);
        TSS(0, D8TSS_ALPHAARG2, arg2);
    }
    if (f & 0x1000000) {
        TSS(1, D8TSS_TEXCOORDINDEX, 1);
        TSS(1, D8TSS_COLOROP, 4);
        TSS(1, D8TSS_COLORARG1, 2);
        TSS(1, D8TSS_COLORARG2, 1);
        TSS(1, D8TSS_ALPHAOP, 4);
        TSS(1, D8TSS_ALPHAARG1, 2);
        TSS(1, D8TSS_ALPHAARG2, 1);
    } else if (f & 0x2000000) {
        TSS(1, D8TSS_COLOROP, 7);
        TSS(1, D8TSS_COLORARG1, 2);
        TSS(1, D8TSS_COLORARG2, 1);
        TSS(1, D8TSS_ALPHAOP, 1);
    }
}

/* the texture of a layer for drawing; the original can show black / white instead (debug mode 0x14763a0, never
 * set) */
static void useLayer(TEXTURE *t)
{
    if (t && texUse(t))
        texAfterUse(t);
}

/* the same sequence as it is inlined in 0x466350 (0x46665e .. 0x4666ca): no texture: the use procedure with NULL;
 * a texture that is not uploaded is left alone */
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
        RS(D8RS_TEXTUREFACTOR, m->tfactor);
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

/* @ 0x461c20 + 0x463a60  rhw for 3D vertices (from the projection), 0.99999 for screen ones; a fan, no culling */
int drvDrawPoly(int n, RENDVERTEX *v, RENDMAT *m)
{
    D8VERTEX out[64];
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
            RS(D8RS_ZBIAS, 0);
            g_drvZBias = 0;
        }
    } else if (g_drvZBias != 3) {
        RS(D8RS_ZBIAS, 3);
        g_drvZBias = 3;
    }
    if (g_drvCull != 1) {
        RS(D8RS_CULLMODE, 1);
        g_drvCull = 1;
    }
    if (n > 64)
        n = 64;
    for (i = 0; i < n; i++) {
        out[i].x = v[i].x;
        out[i].y = v[i].y;
        out[i].z = v[i].z;
        out[i].rhw = v[i].rhw;
        out[i].color = v[i].color;
        out[i].u0 = v[i].u0;
        out[i].v0 = v[i].v0;
        out[i].u1 = v[i].u1;
        out[i].v1 = v[i].v1;
    }
    d8Draw(D8PT_TRIANGLEFAN, out, n);
    return 1;
}

/* @ 0x461ff0  a world polygon of two layers (the renderer's second world list, 0x45be10 / 0x45bf60: the car's
 * wake and waterline): z bias 8, culling off (1); layer 0 on stage 0, layer 1 on stage 1 (0x46aeb0, after the
 * material's state 0x45c410 set their address modes); stage 0 colour = alpha = TEXTURE x DIFFUSE, coordinate set
 * 0; stage 1 colour = CURRENT, alpha = CURRENT x TEXTURE, coordinate set 1: the second layer's alpha cuts the
 * shape. The original hands the world vertices (0x30 bytes: position, colour, two uv sets) to the device's
 * transform and draws a fan.
 * Interim: the vertices come transformed and near-clipped by rend.c (rendPolyWorld) as for the one-layer world
 * polygons, so the depth goes through the projection here like drvDrawPoly's. */
int drvDrawPolyLayers2(int n, RENDVERTEX *v, RENDMAT *m)
{
    D8VERTEX out[64];
    int i;
    if (g_drvZBias != 8) {
        RS(D8RS_ZBIAS, 8);
        g_drvZBias = 8;
    }
    if (g_drvCull != 1) {
        RS(D8RS_CULLMODE, 1);
        g_drvCull = 1;
    }
    drvTexSetSource(m->layer[0], 0);
    drvTexSetSource(m->layer[1], 1);
    TSS(0, D8TSS_COLOROP, 4);
    TSS(0, D8TSS_COLORARG1, 2);
    TSS(0, D8TSS_COLORARG2, 0);
    TSS(0, D8TSS_ALPHAOP, 4);
    TSS(0, D8TSS_ALPHAARG1, 2);
    TSS(0, D8TSS_ALPHAARG2, 0);
    TSS(0, D8TSS_TEXCOORDINDEX, 0);
    TSS(1, D8TSS_COLOROP, 2);
    TSS(1, D8TSS_COLORARG1, 1);
    TSS(1, D8TSS_ALPHAOP, 4);
    TSS(1, D8TSS_ALPHAARG1, 1);
    TSS(1, D8TSS_ALPHAARG2, 2);
    TSS(1, D8TSS_TEXCOORDINDEX, 1);
    if (n > 64)
        n = 64;
    for (i = 0; i < n; i++) {
        float z = v[i].z;
        out[i].x = v[i].x;
        out[i].y = v[i].y;
        out[i].z = (float)((double)s_projA - (double)s_projB / z);
        out[i].rhw = (float)(1.0 / (double)z);
        out[i].color = v[i].color;
        out[i].u0 = v[i].u0;
        out[i].v0 = v[i].v0;
        out[i].u1 = v[i].u1;
        out[i].v1 = v[i].v1;
    }
    d8Draw(D8PT_TRIANGLEFAN, out, n);
    return 1;
}

/* @ 0x462500  a line (screen vertices like polygons; 3D ones get only their depth) */
int drvDrawLine(RENDVERTEX *a, RENDVERTEX *b, RENDMAT *m)
{
    D8VERTEX out[2];
    RENDVERTEX *v[2];
    int i;
    a->z = (float)((double)s_projA - (double)s_projB / a->z);
    b->z = (float)((double)s_projA - (double)s_projB / b->z);
    v[0] = a;
    v[1] = b;
    for (i = 0; i < 2; i++) {
        out[i].x = v[i]->x;
        out[i].y = v[i]->y;
        out[i].z = v[i]->z;
        out[i].rhw = v[i]->rhw;
        out[i].color = v[i]->color;
        out[i].u0 = v[i]->u0;
        out[i].v0 = v[i]->v0;
        out[i].u1 = v[i]->u1;
        out[i].v1 = v[i]->v1;
        if (m->flags & RENDF_SCREEN) {
            out[i].rhw = 0.99999f;
            out[i].z = 0.0f;
        }
    }
    d8Draw(D8PT_LINELIST, out, 2);
    return 1;
}

/* @ 0x45dd70  the render states after the device is created (the state caches start unknown) */
void drvDefaultStates(void)
{
    g_drvZBias = -1;
    g_drvCull = -1;
    g_drv.multiTexture = 0;
    g_drv.maxStages = 1;
    RS(D8RS_ZENABLE, 1);
    RS(D8RS_ZWRITEENABLE, 1);
    RS(D8RS_ZFUNC, 4);
    RS(D8RS_SHADEMODE, 2);
    RS(D8RS_ALPHAREF, 0);
    RS(D8RS_ALPHATESTENABLE, 0);
    RS(D8RS_ALPHAFUNC, 8);
    RS(D8RS_DITHERENABLE, 0);
    RS(D8RS_FOGENABLE, 0);
    RS(D8RS_FOGSTART, 0x3f000000);  /* 0.5f */
    RS(D8RS_FOGEND, 0x3f800000);    /* 1.0f */
    RS(D8RS_FOGCOLOR, 0xffb5b5ffu);
    RS(D8RS_CULLMODE, 1);
    RS(D8RS_FILLMODE, 3);
    RS(D8RS_EDGEANTIALIAS, 0);
    RS(D8RS_MULTISAMPLEANTIALIAS, 0);
    RS(D8RS_LIGHTING, 0);
    RS(D8RS_SPECULARENABLE, 0);
    RS(D8RS_NORMALIZENORMALS, 0);
    RS(D8RS_LOCALVIEWER, 0);
}

/* @ 0x45d7b0  filters of stages 0 and 1 (the Direct3D 11 device has every filter cap) */
void drvSetFilters(int bilinear, int mipmaps, int mipFilter, int aniso)
{
    unsigned f = bilinear ? (aniso ? 3 : 2) : 1, mip = mipFilter ? 2 : 1;
    TSS(0, D8TSS_MAGFILTER, f);
    TSS(0, D8TSS_MINFILTER, f);
    TSS(0, D8TSS_MIPFILTER, mipmaps ? mip : 0);
    if (g_drv.multiTexture) {
        TSS(1, D8TSS_MAGFILTER, f);
        TSS(1, D8TSS_MINFILTER, f);
        TSS(1, D8TSS_MIPFILTER, mipmaps ? (bilinear ? 2 : mip) : 0);
    }
    TSS(0, D8TSS_MIPMAPLODBIAS, 0xbf800000u);  /* -1.0f */
    if (g_drv.multiTexture)
        TSS(1, D8TSS_MIPMAPLODBIAS, 0xbf800000u);
}

/* 0x56312c .. 0x563140: the depth range driver op 0x10 keeps; nothing in the original reads them back (no other
 * reference in the exe), so the range changes no drawing: the projection's planes come from the camera */
static float s_zNear = 0.01f, s_zFar = 500.0f, s_zNearInv = 100.0f, s_zFarInv = 0.002f;
static float s_zScale = -0.0099992f, s_zOffset = 1.0019001f;

/* @ 0x460fa0 */
void drvSetZRange(float zmin, float zmax)
{
    s_zNear = zmin;
    s_zFar = zmax;
    s_zNearInv = 1.0f / zmin;       /* (REND_ZMin 0: infinite, as the original's x87) */
    s_zFarInv = 1.0f / zmax;
    s_zScale = 0.9999f / (s_zFarInv - s_zNearInv);     /* 0x5544e4 */
    s_zOffset = zmin / (zmax - zmin) + 0.9999f;
    (void)s_zNear, (void)s_zFar, (void)s_zScale, (void)s_zOffset;
}

/* @ 0x45dc90  z buffer, or w buffer when the device has one (Direct3D 11 has none) */
void drvSetZEnable(int w)
{
    (void)w;
    RS(D8RS_ZENABLE, 1);
}

/* @ 0x45dd00 */
void drvSetMultiStage(int on)
{
    g_drv.multiTexture = on;
    g_drv.maxStages = on ? D8_STAGES : 1;
}

/* @ 0x45dc00 */
void drvSetZFunc(int on)
{
    RS(D8RS_ZFUNC, on ? 4 : 8);
}

/* @ 0x45dc60 */
void drvSetZWrite(int on)
{
    RS(D8RS_ZWRITEENABLE, (unsigned)on);
}

static unsigned fbits(float f)
{
    unsigned u;
    memcpy(&u, &f, 4);
    return u;
}

/* @ 0x4618e0  driver op 0xb (rhw 0x46f510, from the fog address 'FOG$' every frame): FOGCOLOR now, the range and
 * the density kept for the switch (start at least 0, end at least start) */
void drvSetFogParams(unsigned color, float start, float end, float density)
{
    RS(D8RS_FOGCOLOR, color);
    if (start < 0.0f)
        start = 0.0f;
    if (end < start)
        end = start;
    s_fogEnd = end;
    s_fogDensity = density;
    s_fogStart = start;
}

/* @ 0x461970  the fog switch: on only with mode option 0x20000 (VIDEO_UseFog and Video/VIDEO_Fog); when on, the
 * range and density of op 0xb, and the mode by the device's caps: table fog (D3DPRASTERCAPS_FOGTABLE 0x100) with
 * FOGVERTEXMODE NONE, FOGTABLEMODE 1 (EXP), RANGEFOGENABLE 0; vertex fog only (FOGVERTEX 0x80) with FOGVERTEXMODE 1
 * (EXP), FOGTABLEMODE NONE and RANGEFOGENABLE by D3DPRASTERCAPS_FOGRANGE. The Direct3D 11 layer has the table
 * caps, so EXP pixel fog: f = exp(-density x the eye-space depth). The original sets the three values twice (once
 * through its caches, once directly). Returns the switch it replaced. */
int drvSetFog(int on)
{
    int old = s_fogState;
    s_fogState = (modeFlags() & 0x20000) ? on : 0;
    RS(D8RS_FOGENABLE, (unsigned)s_fogState);
    if (s_fogState) {
        RS(D8RS_FOGSTART, fbits(s_fogStart));
        RS(D8RS_FOGEND, fbits(s_fogEnd));
        RS(D8RS_FOGDENSITY, fbits(s_fogDensity));
        RS(D8RS_FOGVERTEXMODE, 0);
        RS(D8RS_FOGTABLEMODE, (unsigned)s_fogTableMode);   /* (1 EXP as the original; modern Lua rc.fog: 3) */
        RS(D8RS_RANGEFOGENABLE, 0);
    }
    return old;
}

/* Modern (not in the original, whose table mode is always 1, EXP): the mods' Lua rc.fog with near / far and no
 * density asks for 3 (LINEAR, FOGSTART .. FOGEND in metres of eye depth); 1 again at its reset */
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
    g_rendDrv.drawPolyLayers2 = drvDrawPolyLayers2;     /* 0x4611f8 -> 0x456f00 */
    g_rendDrv.blendFlags = drvBlendFlags;
    drvInstall3D();
    RS(D8RS_FILLMODE, (modeFlags() & 0x100000) ? 2 : 3);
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
