/* The Direct3D 8 device subset of the renderer driver (new code, see d3d8emu.h): the backend-neutral front end
 * (2026-11-16; before, this file was the Direct3D 11 implementation, now d8d3d11.c).
 * - it keeps the Direct3D 8 state with its Direct3D 8 values (render states, texture stage states, the stages'
 *   textures, transforms, lights, material, viewport, stream / indices) and the modern renderer's flags in g_d8
 *   (d8be.h);
 * - it makes the fixed-function emulation's decisions for both backends: the shaders' constants (d8fStateConstants:
 *   the stages' ops / arguments / coordinate sources, alpha test, fog, the modern shadow / SSAO controls;
 *   d8fXformConstants: world / view / projection, the lights in the shaders' form, the normals' matrix), the blend,
 *   depth-stencil, rasterizer and sampler descriptions from the render / stage states (d8fBlendDesc ..
 *   d8fSamplerDesc) and the frame dumps' schedule (RCCARSRE_FRAMEDUMP);
 * - every call that touches the device goes to the backend d8Init chose (D8BACKEND): Direct3D 11 (d8d3d11.c, the
 *   default and VR) or Vulkan ([Display] Renderer=vulkan, vkrender.c). Vulkan falls back to Direct3D 11 when it
 *   cannot start (no loader, no 1.3 device, no surface) and with Vr=1 (VR is Direct3D 11 only), with a log line.
 * The code here is the former d3d8emu.c's, moved unchanged (the Direct3D 11 output is bit-identical: the frame
 * dumps of the renderer suite, tools\rendersuite.ps1, compared before and after the split). */
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "modern.h"
#include "d8be.h"
#include "vr.h"
#include "devmode.h"

D8FRONT g_d8 = {{0}};

static const D8BACKEND *s_be;       /* the backend in use (NULL before d8Init / after d8Term) */

void d8fColor4(unsigned c, float *out)
{
    out[0] = (float)(c >> 16 & 0xff) / 255.0f;
    out[1] = (float)(c >> 8 & 0xff) / 255.0f;
    out[2] = (float)(c & 0xff) / 255.0f;
    out[3] = (float)(c >> 24 & 0xff) / 255.0f;
}

/* Direct3D 8's default states (a new device) */
void d8fDefaults(void)
{
    int s;
    memset(g_d8.rs, 0, sizeof(g_d8.rs));
    g_d8.rs[D8RS_ZENABLE] = 1;
    g_d8.rs[D8RS_FILLMODE] = 3;
    g_d8.rs[D8RS_ZWRITEENABLE] = 1;
    g_d8.rs[D8RS_SRCBLEND] = 2;
    g_d8.rs[D8RS_DESTBLEND] = 1;
    g_d8.rs[D8RS_CULLMODE] = 3;
    g_d8.rs[D8RS_ZFUNC] = 4;
    g_d8.rs[D8RS_ALPHAFUNC] = 8;
    g_d8.rs[D8RS_TEXTUREFACTOR] = 0xffffffffu;
    g_d8.rs[D8RS_LIGHTING] = 1;
    g_d8.rs[D8RS_COLORVERTEX] = 1;
    g_d8.rs[D8RS_DIFFUSEMATERIALSOURCE] = 1;
    g_d8.rs[D8RS_SPECULARMATERIALSOURCE] = 2;
    g_d8.rs[D8RS_LOCALVIEWER] = 1;
    memset(g_d8.lightOn, 0, sizeof(g_d8.lightOn));
    memset(&g_d8.mat, 0, sizeof(g_d8.mat));
    for (s = 0; s < D8_STAGES; s++) {   /* the texture matrices start as the identity */
        memset(g_d8.xf.texM[s], 0, sizeof(g_d8.xf.texM[s]));
        g_d8.xf.texM[s][0] = g_d8.xf.texM[s][5] = g_d8.xf.texM[s][10] = g_d8.xf.texM[s][15] = 1.0f;
    }
    g_d8.xfDirty = 1;
    memset(g_d8.tss, 0, sizeof(g_d8.tss));
    for (s = 0; s < D8_STAGES; s++) {
        g_d8.tss[s][D8TSS_COLOROP] = s ? 1 : 4;
        g_d8.tss[s][D8TSS_COLORARG1] = 2;
        g_d8.tss[s][D8TSS_COLORARG2] = 1;
        g_d8.tss[s][D8TSS_ALPHAOP] = s ? 1 : 2;
        g_d8.tss[s][D8TSS_ALPHAARG1] = 2;
        g_d8.tss[s][D8TSS_ALPHAARG2] = 1;
        g_d8.tss[s][D8TSS_TEXCOORDINDEX] = (unsigned)s;
        g_d8.tss[s][D8TSS_ADDRESSU] = 1;
        g_d8.tss[s][D8TSS_ADDRESSV] = 1;
        g_d8.tss[s][D8TSS_MAGFILTER] = 1;
        g_d8.tss[s][D8TSS_MINFILTER] = 1;
        g_d8.tss[s][D8TSS_MIPFILTER] = 0;
        g_d8.stageTex[s] = NULL;
    }
    g_d8.dirty = 1;
}

/* modern texture depth (not in the original): the draw's constants. A draw takes part while drv3d.c says it lays down
 * a surface's own colour (d8TexDepthSurface), outside the reflections' own targets, with no blending or the alpha
 * blend (SRCALPHA, INVSRCALPHA: the multiplying / adding passes would scale the colour under them); its depth map
 * is the first enabled stage's 2D texture with a companion and the stage's own coordinates (no generated ones); a
 * light map on another stage is named for the shader (its brightness). Under Direct3D lighting with a directional
 * light on (and normals in the vertices) the light is that one, else the level's (d8TexDepthLight). */
static int s_nightUnlit;            /* (modern Night: d8NightUnlit) */
static float s_emitBrake = 1.0f;    /* (modern emissive: d8EmitBrake, the drawn car's brake gain) */
static float s_emitBoost;          /* (... d8EmitBoost: its boost-only texels' strength, 0 .. 1) */

/* modern emissive texture (not in the original): during a night race's lit 3D pass (d8NightLight, not between
 * d8NightUnlit(1) and (0), not into an off-screen target), a draw laying down a surface's colour (no blending, or
 * alpha blending; not the multiplying / adding passes) whose first textured stage with its own coordinates (no
 * generated ones) has an emissive companion: that stage's companion is added after the light (PLIGHT) */
static void emConstants(CBSTATE *c)
{
    const unsigned *rs = g_d8.rs;
    int s;
    memset(c->emCtl, 0, sizeof(c->emCtl));
    memset(c->emP, 0, sizeof(c->emP));
    if (!g_d8.nightOn || s_nightUnlit || g_d8.offTarget)
        return;
    if (rs[D8RS_ALPHABLENDENABLE] && !(rs[D8RS_SRCBLEND] == 5 && rs[D8RS_DESTBLEND] == 6))
        return;
    for (s = 0; s < D8_STAGES && g_d8.tss[s][D8TSS_COLOROP] != 1; s++) {
        const D8TEXTURE *t = g_d8.stageTex[s];
        if (!t || t->cube || (g_d8.tss[s][D8TSS_TEXCOORDINDEX] >> 16))
            continue;
        if (t->emit) {
            c->emCtl[0] = 1;
            c->emCtl[1] = (unsigned)s;
            c->emP[0] = 1.0f;
            c->emP[1] = s_emitBrake;    /* (the red texels - the tail lamps - this much brighter: braking) */
            c->emP[2] = s_emitBoost;    /* (the texels of alpha 0 - a mod's _emitboost - lit this much) */
        }
        break;
    }
}

/* modern Snow (src\modern\snow.c): a level surface's own colour (drv3d.c's snow pass) in the 3D path, not into an
 * off-screen target, no adding / multiplying blend: the shaders' snow (d8be.h snCtl, snP) */
static void snConstants(CBSTATE *c)
{
    const unsigned *rs = g_d8.rs;
    memset(c->snCtl, 0, sizeof(c->snCtl));
    memset(c->snP, 0, sizeof(c->snP));
    memset(c->snE, 0, sizeof(c->snE));
    if (!(g_d8.snowCover > 0.0f) || !g_d8.snowSurface || g_d8.offTarget)
        return;
    if (rs[D8RS_ALPHABLENDENABLE] && !(rs[D8RS_SRCBLEND] == 5 && rs[D8RS_DESTBLEND] == 6))
        return;
    c->snCtl[0] = 1;
    c->snCtl[1] = g_d8.snowSurface == 2;    /* (the ice: pale and nearly opaque under its thin snow) */
    c->snCtl[2] = g_d8.snowSurface == 3 || (g_d8.snowSurface == 1 && rs[D8RS_ALPHATESTENABLE]);  /* (foliage: snow
                                             * on its leaves whatever their slope - a plant, a cut-out texture) */
    c->snP[0] = g_d8.snowCover * (g_d8.snowSurface == 2 ? 0.3f : 1.0f);     /* (2: the ice, a thin cover) */
    c->snP[1] = 0.45f;              /* (a slope of 63 degrees and less starts to hold snow) */
    c->snP[2] = 3.2f;               /* (full from a normal y of 0.76: 40 degrees) */
    c->snP[3] = 1.0f;
    {   /* the eye: -T R^T of the view matrix (row vectors); the shaders turn the face normal towards it */
        const float *v = g_d8.xf.view;
        int j;
        for (j = 0; j < 3; j++)
            c->snE[j] = -(v[12] * v[j * 4] + v[13] * v[j * 4 + 1] + v[14] * v[j * 4 + 2]);
    }
}

void d8SnowCover(float cover)
{
    if (g_d8.snowCover != cover) {
        g_d8.snowCover = cover;
        g_d8.dirty = 1;
    }
}

void d8SnowSurface(int on)
{
    on = g_d8.snowCover > 0.0f ? on : 0;
    if (g_d8.snowSurface != on) {
        g_d8.snowSurface = on;
        g_d8.dirty = 1;
    }
}

static void tdConstants(CBSTATE *c)
{
    const unsigned *rs = g_d8.rs;
    unsigned kind = 0, lm = 0;
    int s, st = -1, i;
    memset(c->tdCtl, 0, sizeof(c->tdCtl));
    memset(c->tdP, 0, sizeof(c->tdP));
    if (!g_d8.tdOn || !g_d8.tdSurface || g_d8.offTarget)
        return;
    if (rs[D8RS_ALPHABLENDENABLE] && !(rs[D8RS_SRCBLEND] == 5 && rs[D8RS_DESTBLEND] == 6))
        return;
    for (s = 0; s < D8_STAGES && g_d8.tss[s][D8TSS_COLOROP] != 1; s++) {
        const D8TEXTURE *t = g_d8.stageTex[s];
        if (!t || t->cube)
            continue;
        if (t->tdFlags & D8TD_LIGHTMAP) {
            if (!lm)
                lm = (unsigned)s + 1;
        } else if (st < 0 && t->depth && !(g_d8.tss[s][D8TSS_TEXCOORDINDEX] >> 16)) {
            st = s;
            kind = t->tdFlags;
        }
    }
    if (st < 0)
        return;
    memcpy(c->tdL, g_d8.tdSun, sizeof(g_d8.tdSun));
    c->tdL[3] = 0.0f;
    if (rs[D8RS_LIGHTING] && (g_d8.curFvf & 0x10))
        for (i = 0; i < MAX_LIGHTS; i++) {
            const D8LIGHT *l = &g_d8.lights[i];
            float len = sqrtf(l->direction[0] * l->direction[0] + l->direction[1] * l->direction[1] +
                              l->direction[2] * l->direction[2]);
            if (!g_d8.lightOn[i] || l->type != 3 || len < 1e-12f)
                continue;
            c->tdL[0] = -l->direction[0] / len;
            c->tdL[1] = -l->direction[1] / len;
            c->tdL[2] = -l->direction[2] / len;
            kind |= D8TD_LIT;
            break;
        }
    if (g_d8.tdInstance)
        kind |= D8TD_INST;
    if (g_modern.normalMaps)        /* (a car's paint under the car light half: its decals' outlines are no relief) */
        c->tdP[0] = (kind & D8TD_TYRE) ? g_modern.tyreNormalStrength
                    : (kind & D8TD_LIT) ? 0.5f * g_modern.normalStrength : g_modern.normalStrength;
    if (g_modern.detailTexture && !(kind & (D8TD_INST | D8TD_LIT | D8TD_TYRE)))
        c->tdP[1] = g_modern.detailStrength;
    if (g_modern.specular)
        c->tdP[2] = g_modern.specularStrength;
    if (g_modern.parallax && (kind & D8TD_GROUND) && !(kind & (D8TD_INST | D8TD_LIT)))
        c->tdP[3] = g_modern.parallaxScale;
    if (c->tdP[0] <= 0.0f && c->tdP[1] <= 0.0f && c->tdP[2] <= 0.0f && c->tdP[3] <= 0.0f)
        return;
    c->tdCtl[0] = 1;
    c->tdCtl[1] = (unsigned)st;
    c->tdCtl[2] = lm;
    c->tdCtl[3] = kind;
    c->tdQ[0] = 16.0f;              /* the detail noise: 16 cells per metre (its finer octave 43) */
    c->tdQ[1] = 10.0f;              /* ... gone at 10 m (and where a pixel covers a fine cell) */
    c->tdQ[2] = 15.0f;              /* parallax gone at 15 m */
    {                               /* test aid RCCARSRE_TDDEBUG=1: the shaded normal as the colour, 2: the relief's
                                     * factor (grey 0.5 = 1), 3: the gloss */
        static int dbg = -1;
        if (dbg < 0) {
            const char *e = getenv("RCCARSRE_TDDEBUG");
            dbg = e ? atoi(e) : 0;
        }
        c->tdQ[3] = (float)dbg;
    }
}

/* the State constants from the Direct3D 8 states (the textures' kinds: hasTex 1 2D, 2 cube) */
void d8fStateConstants(void)
{
    CBSTATE *c = &g_d8.cb;
    const unsigned *rs = g_d8.rs;
    int s;
    c->screen[0] = 2.0f / (float)(g_d8.vp.width ? g_d8.vp.width : 1);
    c->screen[1] = 2.0f / (float)(g_d8.vp.height ? g_d8.vp.height : 1);
    c->screen[2] = (float)g_d8.vp.x;
    c->screen[3] = (float)g_d8.vp.y;
    for (s = 0; s < D8_STAGES; s++) {
        const unsigned *t = g_d8.tss[s];
        c->colorOp[s] = t[D8TSS_COLOROP];
        c->colorArg1[s] = t[D8TSS_COLORARG1];
        c->colorArg2[s] = t[D8TSS_COLORARG2];
        c->alphaOp[s] = t[D8TSS_ALPHAOP];
        c->alphaArg1[s] = t[D8TSS_ALPHAARG1];
        c->alphaArg2[s] = t[D8TSS_ALPHAARG2];
        c->texIndex[s] = (t[D8TSS_TEXCOORDINDEX] & 0xffff) & 3;
        c->texGen[s] = t[D8TSS_TEXCOORDINDEX] >> 16 & 3;
        c->texXform[s] = t[D8TSS_TEXTURETRANSFORMFLAGS];
        c->hasTex[s] = !g_d8.stageTex[s] ? 0u : g_d8.stageTex[s]->cube ? 2u : 1u;
    }
    c->aoCtl[0] = g_d8.aoPhase && !g_d8.offTarget ? 1u : 0u;   /* (not in the reflections' own targets) */
    c->aoCtl[1] = rs[D8RS_ALPHABLENDENABLE] ? 1u : 0u;
    c->texCtl[0] = rs[D8RS_LOCALVIEWER] != 0;
    c->texCtl[1] = rs[D8RS_NORMALIZENORMALS] != 0;
    d8fColor4(rs[D8RS_TEXTUREFACTOR], c->tfactor);
    c->alphaTest[0] = rs[D8RS_ALPHATESTENABLE] != 0;
    c->alphaTest[1] = rs[D8RS_ALPHAFUNC];
    c->alphaTest[2] = rs[D8RS_ALPHAREF] & 0xff;
    d8fColor4(rs[D8RS_FOGCOLOR], c->fogColor);
    memcpy(&c->fogParam[0], &rs[D8RS_FOGSTART], 4);
    memcpy(&c->fogParam[1], &rs[D8RS_FOGEND], 4);
    memcpy(&c->fogParam[2], &rs[D8RS_FOGDENSITY], 4);
    c->fogCtl[0] = rs[D8RS_FOGENABLE] != 0;
    c->fogCtl[1] = rs[D8RS_FOGTABLEMODE] <= 3 ? rs[D8RS_FOGTABLEMODE] : 0;
    c->fogCtl[2] = rs[D8RS_FOGVERTEXMODE] <= 3 ? rs[D8RS_FOGVERTEXMODE] : 0;
    /* w-based fog: the projection's _34 not 0 (Direct3D 8 also asks the device for WFOG, which every one has now) */
    c->fogCtl[3] = (g_d8.xf.proj[11] != 0.0f ? 1u : 0u) | (rs[D8RS_RANGEFOGENABLE] ? 2u : 0u);
    tdConstants(c);
    emConstants(c);
    snConstants(c);
}

/* the normals' matrix: the inverse transpose of the upper 3 x 3 of world x view (row vectors, as Direct3D
 * transforms normals); the identity when it is singular */
static void normalMatrix(float *out)
{
    const CBXFORM *x = &g_d8.xf;
    float a[9], det, k;
    int r, c;
    for (r = 0; r < 3; r++)
        for (c = 0; c < 3; c++)
            a[r * 3 + c] = x->world[r * 4] * x->view[c] + x->world[r * 4 + 1] * x->view[4 + c] +
                           x->world[r * 4 + 2] * x->view[8 + c];
    memset(out, 0, 16 * sizeof(float));
    out[15] = 1.0f;
    det = a[0] * (a[4] * a[8] - a[5] * a[7]) - a[1] * (a[3] * a[8] - a[5] * a[6]) + a[2] * (a[3] * a[7] - a[4] * a[6]);
    if (fabsf(det) < 1e-20f) {
        out[0] = out[5] = out[10] = 1.0f;
        return;
    }
    k = 1.0f / det;
    /* (A^-1)^T: the cofactors over the determinant */
    out[0] = (a[4] * a[8] - a[5] * a[7]) * k;
    out[1] = (a[5] * a[6] - a[3] * a[8]) * k;
    out[2] = (a[3] * a[7] - a[4] * a[6]) * k;
    out[4] = (a[2] * a[7] - a[1] * a[8]) * k;
    out[5] = (a[0] * a[8] - a[2] * a[6]) * k;
    out[6] = (a[1] * a[6] - a[0] * a[7]) * k;
    out[8] = (a[1] * a[5] - a[2] * a[4]) * k;
    out[9] = (a[2] * a[3] - a[0] * a[5]) * k;
    out[10] = (a[0] * a[4] - a[1] * a[3]) * k;
}

/* the transform / lighting constants (render states LIGHTING, AMBIENT and the material sources included); 1 when
 * they changed since the last call (the backend uploads them then) */
int d8fXformConstants(void)
{
    static unsigned lastRs[4];
    CBXFORM *x = &g_d8.xf;
    const unsigned *s_rs = g_d8.rs;
    unsigned rs[4];
    int i, n = 0;
    rs[0] = s_rs[D8RS_LIGHTING];
    rs[1] = s_rs[D8RS_AMBIENT];
    rs[2] = s_rs[D8RS_COLORVERTEX] | s_rs[D8RS_DIFFUSEMATERIALSOURCE] << 4 | s_rs[D8RS_AMBIENTMATERIALSOURCE] << 8 |
            s_rs[D8RS_EMISSIVEMATERIALSOURCE] << 12;
    rs[3] = 0;
    if (memcmp(rs, lastRs, sizeof(rs))) {
        memcpy(lastRs, rs, sizeof(rs));
        g_d8.xfDirty = 1;
    }
    if (!g_d8.xfDirty)
        return 0;
    g_d8.xfDirty = 0;
    memcpy(x->matDiffuse, g_d8.mat.diffuse, sizeof(x->matDiffuse));
    memcpy(x->matAmbient, g_d8.mat.ambient, sizeof(x->matAmbient));
    memcpy(x->matEmissive, g_d8.mat.emissive, sizeof(x->matEmissive));
    d8fColor4(s_rs[D8RS_AMBIENT], x->ambient);
    for (i = 0; i < MAX_LIGHTS; i++) {
        const D8LIGHT *l = &g_d8.lights[i];
        float len;
        if (!g_d8.lightOn[i])
            continue;
        memcpy(x->lDiffuse[n], l->diffuse, sizeof(x->lDiffuse[n]));
        memcpy(x->lAmbient[n], l->ambient, sizeof(x->lAmbient[n]));
        memcpy(x->lPos[n], l->position, 3 * sizeof(float));
        x->lPos[n][3] = l->range;
        len = sqrtf(l->direction[0] * l->direction[0] + l->direction[1] * l->direction[1] +
                    l->direction[2] * l->direction[2]);
        if (len < 1e-12f)
            len = 1.0f;
        x->lDir[n][0] = -l->direction[0] / len;      /* towards the light */
        x->lDir[n][1] = -l->direction[1] / len;
        x->lDir[n][2] = -l->direction[2] / len;
        x->lDir[n][3] = (float)l->type;
        x->lAtt[n][0] = l->attenuation0;
        x->lAtt[n][1] = l->attenuation1;
        x->lAtt[n][2] = l->attenuation2;
        x->lAtt[n][3] = l->falloff;
        x->lSpot[n][0] = cosf(l->theta * 0.5f);
        x->lSpot[n][1] = cosf(l->phi * 0.5f);
        n++;
    }
    x->light[0] = s_rs[D8RS_LIGHTING] != 0;
    x->light[1] = (unsigned)n;
    /* D3DMCS_COLOR1 (1) takes the vertex colour when COLORVERTEX is on and the vertices have one */
    x->light[2] = s_rs[D8RS_COLORVERTEX] && (g_d8.curFvf & 0x40) && s_rs[D8RS_DIFFUSEMATERIALSOURCE] == 1;
    x->light[3] = s_rs[D8RS_COLORVERTEX] && (g_d8.curFvf & 0x40) && s_rs[D8RS_AMBIENTMATERIALSOURCE] == 1;
    x->light2[0] = s_rs[D8RS_COLORVERTEX] && (g_d8.curFvf & 0x40) && s_rs[D8RS_EMISSIVEMATERIALSOURCE] == 1;
    normalMatrix(x->normalWV);
    return 1;
}

/* ---- the pipeline descriptions (the former blendState / depthState / rasterState / samplerState) ---- */

static int blendColor(unsigned b)
{
    return b >= 1 && b <= 11 ? (int)b : D8B_ONE;    /* the numbers are the same */
}

static int blendAlpha(unsigned b)
{
    switch (b) {
    case 3: return D8B_SRC_ALPHA;
    case 4: return D8B_INV_SRC_ALPHA;
    case 9: return D8B_DEST_ALPHA;
    case 10: return D8B_INV_DEST_ALPHA;
    }
    return blendColor(b);
}

unsigned d8fBlendKey(void)
{
    const unsigned *rs = g_d8.rs;
    return (rs[D8RS_ALPHABLENDENABLE] ? 1u : 0u) | (rs[D8RS_SRCBLEND] & 0xff) << 8 | (rs[D8RS_DESTBLEND] & 0xff) << 16 |
           (g_d8.aoPhase && !g_d8.offTarget ? 0x1000000u : 0u) |
           (g_d8.vrPhase == 2 && !g_d8.offTarget ? 0x2000000u : 0u) |
           (g_d8.offTarget ? 0u : (unsigned)g_d8.ghostMode << 26);
}

void d8fBlendDesc(unsigned key, D8BLENDDESC *d)
{
    const unsigned *rs = g_d8.rs;
    d->enable = (key & 1) != 0;
    d->src = blendColor(rs[D8RS_SRCBLEND]);
    d->dst = blendColor(rs[D8RS_DESTBLEND]);
    d->srcA = blendAlpha(rs[D8RS_SRCBLEND]);
    d->dstA = blendAlpha(rs[D8RS_DESTBLEND]);
    if (key & 0x1000000u) {         /* SSAO's weights phase: a blended draw keeps the frame's alpha (no Direct3D 8
                                     * blend of the game reads the destination's alpha) */
        d->srcA = D8B_ZERO;
        d->dstA = D8B_ONE;
    }
    if (key & 0x2000000u) {         /* VR's HUD target (transparent): the alpha is the coverage, the colour
                                     * premultiplied; an opaque draw covers fully (the blend factor's 1), an additive
                                     * one adds light but no coverage */
        if (!(key & 1)) {
            d->enable = 1;
            d->src = D8B_ONE;
            d->dst = D8B_ZERO;
            d->srcA = D8B_BLEND_FACTOR;
            d->dstA = D8B_ZERO;
        } else {
            d->srcA = rs[D8RS_DESTBLEND] == 2 ? D8B_ZERO : D8B_ONE;
            d->dstA = blendAlpha(rs[D8RS_DESTBLEND]);
        }
    }
    d->writeMask = 0xf;
    if ((key >> 26 & 3) == 1)       /* modern GhostAlpha, the depth pre-pass: no colour */
        d->writeMask = 0;
    else if ((key >> 26 & 3) == 2) {    /* the ghost's colour: blended by the constant factor, the target's alpha kept
                                         * as an opaque draw leaves it (the VR HUD target is not drawn here) */
        d->enable = 1;
        d->src = D8B_BLEND_FACTOR;
        d->dst = D8B_INV_BLEND_FACTOR;
        d->srcA = D8B_ZERO;
        d->dstA = D8B_ONE;
    }
    d->factor = 0.0f;
    if (g_d8.vrPhase == 2)          /* (VR's HUD target: the opaque draws' alpha 1) */
        d->factor = 1.0f;
    if (g_d8.ghostMode == 2 && !g_d8.offTarget)     /* (modern GhostAlpha: the constant alpha as the blend factor) */
        d->factor = g_d8.ghostAlpha;
}

unsigned d8fDepthKey(void)
{
    const unsigned *rs = g_d8.rs;
    return (rs[D8RS_ZENABLE] ? 1u : 0u) | (rs[D8RS_ZWRITEENABLE] ? 2u : 0u) | (rs[D8RS_ZFUNC] & 0xf) << 4 |
           (unsigned)g_d8.stMode << 8 | (g_d8.offTarget ? 0u : (unsigned)g_d8.ghostMode << 12);
}

void d8fDepthDesc(unsigned key, D8DEPTHDESC *d)
{
    const unsigned *rs = g_d8.rs;
    d->enable = (key & 1) != 0;
    d->write = (key & 2) != 0;
    d->func = rs[D8RS_ZFUNC] >= 1 && rs[D8RS_ZFUNC] <= 8 ? (int)rs[D8RS_ZFUNC] : D8CMP_LESS_EQUAL;
    if (key >> 12 & 3) {            /* modern GhostAlpha: the pre-pass writes the ghost's nearest depth, the colour
                                     * pass draws only those pixels (equal depth) without writing */
        d->enable = 1;
        d->write = (key >> 12 & 3) == 1;
        d->func = D8CMP_LESS_EQUAL;
    }
    d->stencil = (int)(key >> 8 & 0xf);
    if (d->stencil == 3)
        d->func = D8CMP_ALWAYS;
    d->stencilRef = d->stencil == 1 || d->stencil == 3 ? 1u : 0u;
}

unsigned d8fRasterKey(void)
{
    const unsigned *rs = g_d8.rs;
    unsigned zb = rs[D8RS_ZBIAS] > 16 ? 16 : rs[D8RS_ZBIAS];
    /* (modern developer mode `wireframe`: the 3D draws of the frame's own views, perspective and on screen) */
    unsigned wire = g_dev && devWireframe() && g_d8.xf.proj[11] != 0.0f && !g_d8.offTarget;
    return (rs[D8RS_CULLMODE] & 3) | (rs[D8RS_FILLMODE] & 3) << 2 | zb << 4 | (g_d8.flip ? 1u : 0u) << 10 | wire << 11;
}

void d8fRasterDesc(unsigned key, D8RASTERDESC *d)
{
    const unsigned *rs = g_d8.rs;
    unsigned zb = key >> 4 & 0x3f;
    d->wire = rs[D8RS_FILLMODE] == 2 || (key >> 11 & 1);
    /* Direct3D 8 CULL_CW removes clockwise triangles: with clockwise front faces that is CULL_FRONT */
    d->cull = rs[D8RS_CULLMODE] == 2 ? 2 : rs[D8RS_CULLMODE] == 3 ? 3 : 1;
    d->frontCcw = (key >> 10 & 1) != 0;     /* the modern reflections' mirrored passes */
    d->depthBias = -(int)zb * 16;   /* Direct3D 8 ZBIAS 0..16: larger is nearer */
    d->slopeBias = -(float)zb * 0.25f;
}

unsigned d8fSamplerKey(int s)
{
    const unsigned *t = g_d8.tss[s];
    return (t[D8TSS_ADDRESSU] & 7) | (t[D8TSS_ADDRESSV] & 7) << 3 | (t[D8TSS_MAGFILTER] & 3) << 6 |
           (t[D8TSS_MINFILTER] & 3) << 8 | (t[D8TSS_MIPFILTER] & 3) << 10 |
           (t[D8TSS_MIPMAPLODBIAS] >> 16) << 16;    /* the bias's sign, exponent and top mantissa */
}

void d8fSamplerDesc(int s, D8SAMPLERDESC *d)
{
    const unsigned *t = g_d8.tss[s];
    int lin = t[D8TSS_MINFILTER] >= 2 || t[D8TSS_MAGFILTER] >= 2;
    memset(d, 0, sizeof(*d));
    d->minLinear = d->magLinear = lin;
    if (t[D8TSS_MINFILTER] == 3 || t[D8TSS_MAGFILTER] == 3)
        d->aniso = 1;
    else if (g_modern.anisotropy > 1 && lin && t[D8TSS_MIPFILTER] >= 1)
        /* Modern ([Graphics] Anisotropy): a linear, mipmapped texture is filtered anisotropically (the ground and the
         * roads seen at a flat angle stay sharp); the 2D pictures (no mipmaps) and point filtering keep theirs */
        d->aniso = 1;
    else if (t[D8TSS_MIPFILTER] >= 2)
        d->mipLinear = 1;
    if (d->aniso)
        d->minLinear = d->magLinear = d->mipLinear = 1;
    d->addressU = t[D8TSS_ADDRESSU] >= 1 && t[D8TSS_ADDRESSU] <= 5 ? (int)t[D8TSS_ADDRESSU] : 1;
    d->addressV = t[D8TSS_ADDRESSV] >= 1 && t[D8TSS_ADDRESSV] <= 5 ? (int)t[D8TSS_ADDRESSV] : 1;
    d->maxAniso = g_modern.anisotropy > 1 ? (g_modern.anisotropy > 16 ? 16 : g_modern.anisotropy) : 8;
    d->maxLod = t[D8TSS_MIPFILTER] ? FLT_MAX : 0.0f;
    memcpy(&d->lodBias, &t[D8TSS_MIPMAPLODBIAS], sizeof(d->lodBias));
}

/* a draw while d8CutoutIgnore is on: twice, the unmarked pixels as they are, the marked ones without the depth
 * test (stencil reference 0, then 1) */
int d8fCutoutSplit(void)
{
    return g_d8.cutIgnore && g_d8.cutMarked && !g_d8.shPass && !g_d8.cutMark;
}

/* ---- the frame dumps (debug aid): with the environment variable RCCARSRE_FRAMEDUMP=<folder>, every
 * RCCARSRE_FRAMEDUMP_EVERY-th (30) presented frame from RCCARSRE_FRAMEDUMP_START (0) on, up to RCCARSRE_FRAMEDUMP_MAX
 * (40), is saved there as frame_NNNN.bmp before it is shown ---- */
static char s_dumpNext[MAX_PATH];   /* (d8DumpNextFrame) */
static int s_drawLogFrame = -1;     /* debug aid RCCARSRE_DRAWLOG=1: the 2D draws of the frame after the first dump */
static int s_dumpRebase;            /* (d8DumpRebase) */

void d8DumpRebase(void)
{
    s_dumpRebase = 1;
}

void d8DumpNextFrame(const char *path)
{
    lstrcpynA(s_dumpNext, path ? path : "", MAX_PATH);
}

void d8fFrameDump(int (*save)(const char *path))
{
    static int checked, frame, saved, every = 30, start, max = 40, waitRace;
    static char dir[MAX_PATH];
    char path[MAX_PATH], num[16];
    if (s_dumpNext[0]) {
        save(s_dumpNext);
        s_dumpNext[0] = 0;
    }
    if (!checked) {
        checked = 1;
        if (!platGetEnv("RCCARSRE_FRAMEDUMP", dir, sizeof(dir)))
            dir[0] = 0;
        if (platGetEnv("RCCARSRE_FRAMEDUMP_EVERY", num, sizeof(num)) && atoi(num) > 0)
            every = atoi(num);
        if (platGetEnv("RCCARSRE_FRAMEDUMP_START", num, sizeof(num)) && atoi(num) > 0)
            start = atoi(num);
        if (platGetEnv("RCCARSRE_FRAMEDUMP_MAX", num, sizeof(num)) && atoi(num) > 0)
            max = atoi(num);
        waitRace = platGetEnv("RCCARSRE_FRAMEDUMP_RACE", num, sizeof(num)) && atoi(num) > 0;
    }
    if (s_dumpRebase) {             /* (the frames counted from the test aid's moment, glex.c RCCARSRE_SRAND) */
        s_dumpRebase = 0;
        frame = 0;
        saved = 0;
        waitRace = 0;
    }
    if (waitRace)                   /* RCCARSRE_FRAMEDUMP_RACE=1: nothing before the race's countdown */
        return;
    if (!dir[0] || saved >= max || frame++ < start || (frame - 1 - start) % every)
        return;
    _snprintf(path, sizeof(path), "%s\\frame_%04d.bmp", dir, frame - 1);
    path[sizeof(path) - 1] = 0;
    if (save(path))
        saved++;
    if (saved == 1 && getenv("RCCARSRE_DRAWLOG"))
        s_drawLogFrame = g_d8.presentN;
}

/* a 24-bit BMP from top-down BGRA rows */
int d8fWriteBmp(const char *path, const unsigned char *bgra, int w, int h, int pitch)
{
    BITMAPFILEHEADER fh;
    BITMAPINFOHEADER ih;
    FILE *f;
    unsigned char *row;
    int y, x, rowBytes = (w * 3 + 3) & ~3;
    memset(&fh, 0, sizeof(fh));
    memset(&ih, 0, sizeof(ih));
    fh.bfType = 0x4d42;
    fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + (DWORD)rowBytes * (DWORD)h;
    ih.biSize = sizeof(ih);
    ih.biWidth = (LONG)w;
    ih.biHeight = (LONG)h;
    ih.biPlanes = 1;
    ih.biBitCount = 24;
    row = (unsigned char *)calloc(1, (size_t)rowBytes);
    f = fopen(path, "wb");
    if (!f || !row) {
        if (f)
            fclose(f);
        free(row);
        return 0;
    }
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&ih, sizeof(ih), 1, f);
    for (y = h - 1; y >= 0; y--) {
        const unsigned char *src = bgra + (size_t)y * (size_t)pitch;
        for (x = 0; x < w; x++) {
            row[x * 3] = src[x * 4];
            row[x * 3 + 1] = src[x * 4 + 1];
            row[x * 3 + 2] = src[x * 4 + 2];
        }
        fwrite(row, 1, (size_t)rowBytes, f);
    }
    fclose(f);
    free(row);
    return 1;
}

/* ---- the device ---- */

int d8Init(HWND hwnd, int width, int height, int vsync)
{
    g_d8.ghostAlpha = 1.0f;
    s_be = NULL;
    g_d8.tdOn = d8TexDepthEnabled();
    {                               /* (texture depth: the fixed light until a level gives its own) */
        float a = g_modern.shadowAzimuth * 0.017453292f, e = g_modern.shadowElevation * 0.017453292f;
        g_d8.tdSun[0] = sinf(a) * cosf(e);
        g_d8.tdSun[1] = sinf(e);
        g_d8.tdSun[2] = cosf(a) * cosf(e);
    }
#ifdef RCRE_PLAT_SDL
    if (g_modern.renderer != RENDERER_VULKAN) {     /* (SDL3 build: Vulkan first whatever the ini says; never written) */
        logMsg("d3d8emu: SDL3 build: the Vulkan renderer is used (Direct3D 11 stays the fallback on Windows)");
        g_modern.renderer = RENDERER_VULKAN;
    }
#endif
    if (g_modern.renderer == RENDERER_VULKAN) {
#ifdef _WIN32
        if (g_modern.vr)
            logMsg("d3d8emu: Renderer=vulkan with Vr=1: VR is Direct3D 11 only, the Direct3D 11 renderer is used");
        else
#else
        if (g_modern.vr) {          /* (Linux: no VR at all, src\modern\vr_none.c) */
            logMsg("d3d8emu: Vr=1 is ignored: VR is Windows only");
            g_modern.vr = 0;
        }
#endif
        if (g_d8vulkan.init(hwnd, width, height, vsync))
            s_be = &g_d8vulkan;
        else
            logMsg("d3d8emu: Vulkan could not start (see above): the Direct3D 11 renderer is used");
    }
    if (!s_be) {
#ifdef _WIN32
        if (!g_d8d3d11.init(hwnd, width, height, vsync))
            return 0;
        s_be = &g_d8d3d11;
#else
        logMsg("d3d8emu: no renderer: Vulkan could not start and the Linux build has no Direct3D 11");
        return 0;
#endif
    }
    logMsg("d3d8emu: renderer %s", s_be->name);
    return 1;
}

void d8Term(void)
{
    if (s_be)
        s_be->term();
    s_be = NULL;
}

const char *d8RendererName(void)
{
    return s_be ? s_be->name : "none";
}

int d8Width(void)
{
    return g_d8.width;
}

int d8Height(void)
{
    return g_d8.height;
}

void d8SetVSync(int on)
{
    g_d8.vsync = on;
}

void d8SetRenderState(unsigned state, unsigned value)
{
    if (state < D8RS_COUNT && g_d8.rs[state] != value) {
        g_d8.rs[state] = value;
        g_d8.dirty = 1;
    }
}

unsigned d8GetRenderState(unsigned state)
{
    return state < D8RS_COUNT ? g_d8.rs[state] : 0;
}

unsigned d8GetTextureStageState(unsigned stage, unsigned type)
{
    return stage < D8_STAGES && type < D8TSS_COUNT ? g_d8.tss[stage][type] : 0;
}

void d8SetTextureStageState(unsigned stage, unsigned type, unsigned value)
{
    if (stage < D8_STAGES && type < D8TSS_COUNT && g_d8.tss[stage][type] != value) {
        g_d8.tss[stage][type] = value;
        g_d8.dirty = 1;
    }
}

void d8SetTexture(unsigned stage, D8TEXTURE *tex)
{
    if (stage < D8_STAGES && g_d8.stageTex[stage] != tex) {
        g_d8.stageTex[stage] = tex;
        g_d8.dirty = 1;
    }
}

D8TEXTURE *d8CreateTexture(int width, int height, int mips, const unsigned char *const *levels)
{
    D8TEXTURE *t = s_be ? s_be->createTexture(width, height, mips, levels) : NULL;
    if (t && getenv("RCCARSRE_DRAWLOG")) {  /* (debug aid: which picture a draw has) */
        unsigned h = 2166136261u;
        int i;
        for (i = 0; i < width * height * 4; i++)
            h = (h ^ levels[0][i]) * 16777619u;
        t->sum = h;
    }
    return t;
}

D8TEXTURE *d8CreateCubeTexture(int size, int mips, const unsigned char *const *levels)
{
    return s_be ? s_be->createCubeTexture(size, mips, levels) : NULL;
}

void d8ReleaseTexture(D8TEXTURE *tex)
{
    if (tex && s_be) {
        if (tex->depth)             /* (modern texture depth: the companion goes with it) */
            s_be->releaseTexture(tex->depth);
        tex->depth = NULL;
        if (tex->emit)              /* (modern emissive texture: the same) */
            s_be->releaseTexture(tex->emit);
        tex->emit = NULL;
        s_be->releaseTexture(tex);
    }
}

static void nightApply(void);       /* (modern Night) */

void (*g_d8DrawHook)(int primitive, const D8VERTEX *v, int count, D8TEXTURE *tex0, D8TEXTURE *tex1);

void d8Draw(int primitive, const D8VERTEX *v, int count)
{
    if (g_d8.nightOn && s_be)       /* (modern Night: the blend decides) */
        nightApply();
    if (g_d8DrawHook && !g_d8.offTarget)
        g_d8DrawHook(primitive, v, count, g_d8.stageTex[0], g_d8.stageTex[1]);
    if (s_drawLogFrame >= 0 && g_d8.presentN == s_drawLogFrame && count > 0)
        logMsg("d8Draw f%d prim %d n %d: v0 %.3f %.3f %.6f %.6f c %08x uv %.3f %.3f vp %u %u %u %u tex %08x %08x",
               g_d8.presentN, primitive, count, v[0].x, v[0].y, v[0].z, v[0].rhw, v[0].color, v[0].u0, v[0].v0, g_d8.vp.x,
               g_d8.vp.y, g_d8.vp.width, g_d8.vp.height, g_d8.stageTex[0] ? g_d8.stageTex[0]->sum : 0u,
               g_d8.stageTex[1] ? g_d8.stageTex[1]->sum : 0u);
    if (s_be)
        s_be->draw(primitive, v, count);
}

void d8Clear(int target, int zbuffer, unsigned color, float z)
{
    if (s_be)
        s_be->clear(target, zbuffer, color, z);
}

void d8ClearRect(int target, int zbuffer, unsigned color, float z, int x0, int y0, int x1, int y1)
{
    if (s_be)
        s_be->clearRect(target, zbuffer, color, z, x0, y0, x1, y1);
}

void d8BeginScene(void)
{
    if (s_be)
        s_be->beginScene();
}

void d8EndScene(void)
{
}

void d8Present(void)
{
    if (s_be)
        s_be->present();
}

int d8FrameNo(void)
{
    return g_d8.presentN;
}

int d8SaveBackBuffer(const char *path)
{
    return s_be ? s_be->saveBackBuffer(path) : 0;
}

unsigned char *d8CopyBackBuffer(int *w, int *h)
{
    return s_be ? s_be->copyBackBuffer(w, h) : NULL;
}

/* not in the original (modern GhostAlpha): the following draws are a translucent ghost's - mode 1 its depth only
 * (no colour), mode 2 its colour blended with the constant alpha over what is behind it, only where its depth is the
 * pre-pass's (so its own hidden faces do not show through), without depth writes; 0 off. Off-screen targets
 * (shadow maps, reflection cubes) are not affected. */
void d8GhostMode(int mode, float alpha)
{
    g_d8.ghostMode = mode >= 0 && mode <= 2 ? mode : 0;
    g_d8.ghostAlpha = alpha < 0.0f ? 0.0f : alpha > 1.0f ? 1.0f : alpha;
}

void d8CutoutMark(int on)
{
    if (g_d8.cutMark != (on != 0)) {
        g_d8.cutMark = on != 0;
        if (on)
            g_d8.cutMarked = 1;
        g_d8.dirty = 1;
    }
}

void d8CutoutIgnore(int on)
{
    g_d8.cutIgnore = on != 0;
}

/* ---- the 3D path: vertex / index buffers, transforms, viewport, lights ---- */

D8BUFFER *d8CreateBuffer(int bytes, int index)
{
    return s_be && bytes > 0 ? s_be->createBuffer(bytes, index) : NULL;
}

void d8ReleaseBuffer(D8BUFFER *b)
{
    if (!b)
        return;
    if (g_d8.stream == b)
        g_d8.stream = NULL;
    if (g_d8.indices == b)
        g_d8.indices = NULL;
    if (s_be)
        s_be->releaseBuffer(b);
}

void *d8LockBuffer(D8BUFFER *b, int offset, int bytes)
{
    if (!b || offset < 0 || offset > b->bytes)
        return NULL;
    if (bytes <= 0 || offset + bytes > b->bytes)
        bytes = b->bytes - offset;
    if (offset < b->dirtyLo)
        b->dirtyLo = offset;
    if (offset + bytes > b->dirtyHi)
        b->dirtyHi = offset + bytes;
    return b->shadow + offset;
}

void d8UnlockBuffer(D8BUFFER *b)
{
    if (!b || !s_be || b->dirtyHi <= b->dirtyLo)
        return;
    s_be->unlockBuffer(b);
    b->dirtyLo = b->bytes;
    b->dirtyHi = 0;
}

void d8SetVertexShader(unsigned fvf)
{
    if (g_d8.tdOn && ((g_d8.curFvf ^ fvf) & 0x10))  /* (texture depth: a lit draw needs the normals) */
        g_d8.dirty = 1;
    g_d8.curFvf = fvf;
}

void d8SetStreamSource(D8BUFFER *vb, int stride)
{
    g_d8.stream = vb;
    g_d8.streamStride = stride;
}

void d8SetIndices(D8BUFFER *ib, int baseVertex)
{
    g_d8.indices = ib;
    g_d8.baseVertex = baseVertex;
}

void d8DrawPrimitive(int primitive, int startVertex, int primCount)
{
    if (g_d8.nightOn && s_be)       /* (modern Night: the blend decides) */
        nightApply();
    if (s_drawLogFrame >= 0 && g_d8.presentN == s_drawLogFrame)
        logMsg("d8DrawPrimitive f%d prim %d start %d n %d fvf %x tex %08x %08x", g_d8.presentN, primitive, startVertex,
               primCount, g_d8.curFvf, g_d8.stageTex[0] ? g_d8.stageTex[0]->sum : 0u,
               g_d8.stageTex[1] ? g_d8.stageTex[1]->sum : 0u);
    if (s_be)
        s_be->drawPrimitive(primitive, startVertex, primCount);
}

void d8DrawIndexedPrimitive(int primitive, int minIndex, int numVertices, int startIndex, int primCount)
{
    if (g_d8.nightOn && s_be)       /* (modern Night: the blend decides) */
        nightApply();
    if (s_drawLogFrame >= 0 && g_d8.presentN == s_drawLogFrame)
        logMsg("d8DrawIndexed f%d prim %d start %d n %d fvf %x tex %08x %08x", g_d8.presentN, primitive, startIndex,
               primCount, g_d8.curFvf, g_d8.stageTex[0] ? g_d8.stageTex[0]->sum : 0u,
               g_d8.stageTex[1] ? g_d8.stageTex[1]->sum : 0u);
    if (s_be)
        s_be->drawIndexedPrimitive(primitive, minIndex, numVertices, startIndex, primCount);
}

static float *xformOf(int which)
{
    if (which >= D8TS_TEXTURE0 && which < D8TS_TEXTURE0 + D8_STAGES)
        return g_d8.xf.texM[which - D8TS_TEXTURE0];
    return which == D8TS_WORLD ? g_d8.xf.world : which == D8TS_VIEW ? g_d8.xf.view
                                              : which == D8TS_PROJECTION ? g_d8.xf.proj : NULL;
}

void d8SetTransform(int which, const float *m)
{
    float *dst = xformOf(which);
    if (!dst)
        return;
    memcpy(dst, m, 16 * sizeof(float));
    g_d8.xfDirty = 1;
    if (which == D8TS_PROJECTION)   /* (the fog's w-friendliness is in the state constants) */
        g_d8.dirty = 1;
}

void d8GetTransform(int which, float *m)
{
    const float *src = xformOf(which);
    if (src)
        memcpy(m, src, 16 * sizeof(float));
}

void d8SetViewport(const D8VIEWPORT *vp)
{
    g_d8.vp = *vp;
    if (g_d8.vp.x + g_d8.vp.width > (unsigned)g_d8.width)
        g_d8.vp.width = g_d8.vp.x < (unsigned)g_d8.width ? (unsigned)g_d8.width - g_d8.vp.x : 0;
    if (g_d8.vp.y + g_d8.vp.height > (unsigned)g_d8.height)
        g_d8.vp.height = g_d8.vp.y < (unsigned)g_d8.height ? (unsigned)g_d8.height - g_d8.vp.y : 0;
    if (s_be)
        s_be->applyViewport();
    g_d8.dirty = 1;                 /* the 2D vertices are placed in the viewport */
}

void d8GetViewport(D8VIEWPORT *vp)
{
    *vp = g_d8.vp;
}

void d8SetMaterial(const D8MATERIAL *m)
{
    g_d8.mat = *m;
    g_d8.xfDirty = 1;
}

void d8SetLight(int index, const D8LIGHT *l)
{
    if (index >= 0 && index < MAX_LIGHTS) {
        g_d8.lights[index] = *l;
        g_d8.xfDirty = 1;
        if (g_d8.tdOn)              /* (texture depth: the State constants carry the directional light) */
            g_d8.dirty = 1;
    }
}

void d8LightEnable(int index, int on)
{
    if (index >= 0 && index < MAX_LIGHTS) {
        g_d8.lightOn[index] = on != 0;
        g_d8.xfDirty = 1;
        if (g_d8.tdOn)
            g_d8.dirty = 1;
    }
}

/* ---- the modern shadow map (not in the original) ---- */

int d8ShadowBegin(int size, int layers, const float *basis)
{
    return s_be ? s_be->shadowBegin(size, layers, basis) : 0;
}

void d8ShadowLayer(int layer, const float *lightView, const float *lightProj)
{
    if (s_be)
        s_be->shadowLayer(layer, lightView, lightProj);
}

void d8ShadowEnd(void)
{
    if (s_be)
        s_be->shadowEnd();
}

int d8ShadowExtraSize(int k)
{
    return s_be ? s_be->shadowExtraSize(k) : 0;
}

void d8ShadowExtraLayer(int k)
{
    if (s_be)
        s_be->shadowExtraLayer(k);
}

int d8ShadowStats(int layer, int *covered, float *minDepth)
{
    return s_be ? s_be->shadowStats(layer, covered, minDepth) : 0;
}

/* the following draws from buffers take the shadow (on) or not; lmStage: the texture stage that holds the
 * face's light map (1 .. 3; it need not be an active stage), 0 none */
void d8ShadowReceive(int on, int lmStage)
{
    unsigned a = on && s_be && s_be->shadowReady() ? 1u : 0u,
             b = a && lmStage >= 1 && lmStage < D8_STAGES ? (unsigned)lmStage + 1 : 0u;
    if (g_d8.cb.shadowCtl[0] != a || g_d8.cb.shadowCtl[1] != b) {
        g_d8.cb.shadowCtl[0] = a;
        g_d8.cb.shadowCtl[1] = b;
        g_d8.dirty = 1;
    }
}

void d8ShadowInstance(int on, int tint, float bias, float soft)
{
    unsigned a = on ? 1u : 0u, b = on && tint ? 1u : 0u;
    if (!on)
        bias = soft = 0.0f;
    if (g_d8.cb.shInst[0] != a || g_d8.cb.shInst[1] != b || g_d8.cb.shInstP[0] != bias || g_d8.cb.shInstP[1] != soft) {
        g_d8.cb.shInst[0] = a;
        g_d8.cb.shInst[1] = b;
        g_d8.cb.shInstP[0] = bias;
        g_d8.cb.shInstP[1] = soft;
        g_d8.dirty = 1;
    }
}

void d8ShadowCharacter(int on)
{
    unsigned a = on ? 1u : 0u;
    if (g_d8.cb.shInst[3] != a) {
        g_d8.cb.shInst[3] = a;
        g_d8.dirty = 1;
    }
}

void d8ShadowLit(int on, float value)
{
    unsigned a = on ? 1u : 0u;
    if (!on)
        value = 1.0f;
    if (g_d8.cb.shInst[2] != a || g_d8.cb.shInstP[2] != value) {
        g_d8.cb.shInst[2] = a;
        g_d8.cb.shInstP[2] = value;
        g_d8.dirty = 1;
    }
}

/* ambient: the light left in a shadow (0 .. 1); cascades: the receivers' constants of the map just drawn */
void d8ShadowParams(float ambient, const D8SHADOWCASCADES *cascades)
{
    g_d8.cb.shadowParam[0] = ambient;
    g_d8.cb.shadowParam[1] = g_d8.cb.shadowParam[2] = g_d8.cb.shadowParam[3] = 0.0f;
    g_d8.dirty = 1;
    memcpy(&g_d8.shc, cascades, sizeof(g_d8.shc));
    if (s_be)
        s_be->shadowParams();
}

/* ---- SSAO (modern) ---- */

void d8SsaoBegin(void)
{
    if (s_be)
        s_be->ssaoBegin();
}

void d8SsaoSurface(int lightmapped, int dynamic)
{
    float a = lightmapped ? 1.0f : 0.0f, b = dynamic ? 1.0f : 0.0f;
    if (g_d8.cb.aoP[0] != a || g_d8.cb.aoP[1] != b) {
        g_d8.cb.aoP[0] = a;
        g_d8.cb.aoP[1] = b;
        g_d8.dirty = 1;
    }
}

void d8SsaoApply(float radius, float strength)
{
    if (s_be)
        s_be->ssaoApply(radius, strength);
}

void d8PostFx(void)
{
    if (s_be && (g_modern.toneMap || g_modern.bloom))
        s_be->postFx();
}

void d8GpuTimer(int slot, int end)
{
    if (s_be)
        s_be->gpuTimer(slot, end);
}

/* ---- the experimental point lights (RcCarsRe.ini PointLights=1; not in the original) ---- */

/* (modern Night) the next d8PointLightsSet's spot directions */
static float s_plDir[D8_POINTLIGHTS][4];
static int s_plHasDir;

void d8PointLightsDir(const float (*dir)[4])
{
    s_plHasDir = dir != NULL;
    if (dir)
        memcpy(s_plDir, dir, sizeof(s_plDir));
}

static float s_plShM[2][4][4], s_plShL[4];

void d8PointLightsShadow(const float (*m)[16], int n, int firstLayer, float texel, float bias)
{
    int s, i, j;
    memset(s_plShM, 0, sizeof(s_plShM));
    memset(s_plShL, 0, sizeof(s_plShL));
    if (n < 0)
        n = 0;
    if (n > 2)
        n = 2;
    for (s = 0; s < n; s++)         /* (the columns: clip.i = dot(p, column i)) */
        for (i = 0; i < 4; i++)
            for (j = 0; j < 4; j++)
                s_plShM[s][i][j] = m[s][j * 4 + i];
    s_plShL[0] = (float)firstLayer;
    s_plShL[1] = texel;
    s_plShL[2] = bias;
    s_plShL[3] = (float)n;
}

/* the view's lights (n at most D8_POINTLIGHTS) */
void d8PointLightsSet(const float (*pos)[4], const float (*col)[4], int n, float wrap)
{
    CBPLIGHTS d;
    if (!s_be)
        return;
    if (n < 0)
        n = 0;
    if (n > D8_POINTLIGHTS)
        n = D8_POINTLIGHTS;
    memset(&d, 0, sizeof(d));
    if (n) {
        memcpy(d.pos, pos, (size_t)n * sizeof(d.pos[0]));
        memcpy(d.col, col, (size_t)n * sizeof(d.col[0]));
        if (s_plHasDir)
            memcpy(d.dir, s_plDir, (size_t)n * sizeof(d.dir[0]));
    }
    s_plHasDir = 0;
    memcpy(d.shM, s_plShM, sizeof(d.shM));
    memcpy(d.shL, s_plShL, sizeof(d.shL));
    memset(s_plShM, 0, sizeof(s_plShM));
    memset(s_plShL, 0, sizeof(s_plShL));
    d.view[0] = wrap;
    g_d8.plCount = n;
    s_be->pointLightsSet(&d);
}

/* (modern Night) the draw's constants: the asked ones (plWant), with the night's own light while the view's 3D pass
 * is lit by it, except the multiplying blends (a light map's own pass, the tyre tracks: the surface under it is lit
 * already, so they take neither the night's light nor the lamps') and the
 * draws between d8NightUnlit(1) and (0); sent when they changed */
static void nightApply(void)
{
    CBPLDRAW d = g_d8.plWant;
    if (g_d8.nightOn && !s_nightUnlit) {
        unsigned src = g_d8.rs[D8RS_SRCBLEND], dst = g_d8.rs[D8RS_DESTBLEND];
        int mul = g_d8.rs[D8RS_ALPHABLENDENABLE] && (src == 9 || (src == 1 && dst == 3));   /* DESTCOLOR; ZERO, SRCCOLOR */
        if (mul)    /* (no lamps either: a multiplying decal - the tyre tracks' 2 x src x dst, blend mode 5 - took the
                     * lamps' light into its factor and went white in a beam; the user's report 2026-12-04) */
            memset(&d, 0, sizeof(d));
        else {
            if (!d.ctl[0]) {
                d.ctl[0] = 1;
                d.ctl[1] = (unsigned)g_d8.plCount;
                d.ctl[2] = 0;
            }
            d.amb[0] = g_d8.nightAmb[0];
            d.amb[1] = g_d8.nightAmb[1];
            d.amb[2] = g_d8.nightAmb[2];
            d.amb[3] = 1.0f;
        }
    }
    if (memcmp(&d, &g_d8.plDraw, sizeof(d))) {
        g_d8.plDraw = d;
        s_be->pointLightDraw();
    }
}

/* the following draws take the lights of mask with gain, emissive (rgb; NULL none) added; mask 0 and no emissive:
 * the shader's block is skipped */
void d8PointLightDraw(unsigned mask, float gain, const float *emissive)
{
    CBPLDRAW d;
    if (!s_be)
        return;
    if (g_d8.plCount < 32)
        mask &= (1u << g_d8.plCount) - 1u;
    memset(&d, 0, sizeof(d));
    if (mask || emissive) {
        d.ctl[0] = 1;
        d.ctl[1] = (unsigned)g_d8.plCount;
        d.ctl[2] = mask;
        d.draw[0] = gain;
        if (emissive)
            memcpy(d.emis, emissive, 3 * sizeof(float));
    }
    g_d8.plWant = d;
    nightApply();
}

void d8NightLight(const float *rgb)
{
    if (!s_be)
        return;
    g_d8.nightOn = rgb != NULL;
    if (rgb)
        memcpy(g_d8.nightAmb, rgb, sizeof(g_d8.nightAmb));
    s_nightUnlit = 0;
    nightApply();
}

void d8NightUnlit(int on)
{
    s_nightUnlit = on != 0;
}

void d8EmitBrake(float gain)
{
    s_emitBrake = gain > 1.0f ? gain : 1.0f;
}

void d8EmitBoost(float on)
{
    s_emitBoost = on < 0.0f ? 0.0f : on > 1.0f ? 1.0f : on;
}

int d8PointLightShader(int on)
{
    return s_be ? s_be->pointLightShader(on) : 0;
}

void d8ShaderRefresh(void)
{
    if (s_be)
        s_be->shaderRefresh();
}

/* ---- the modern reflections (RcCarsRe.ini Reflections=realtime / WaterFx; not in the original) ---- */

D8TEXTURE *d8CreateRenderCube(int size)
{
    return s_be ? s_be->createRenderCube(size) : NULL;
}

D8TEXTURE *d8CreateRenderTexture(int width, int height)
{
    return s_be ? s_be->createRenderTexture(width, height) : NULL;
}

int d8TargetBegin(D8TEXTURE *t, int face, unsigned color)
{
    return s_be ? s_be->targetBegin(t, face, color) : 0;
}

void d8TargetEnd(void)
{
    if (s_be)
        s_be->targetEnd();
}

void d8GenerateMips(D8TEXTURE *t)
{
    if (s_be && t)
        s_be->generateMips(t);
}

/* the triangles' front faces counter-clockwise (a pass whose picture is mirrored) */
void d8FlipWinding(int on)
{
    if (g_d8.flip != (on != 0)) {
        g_d8.flip = on != 0;
        g_d8.dirty = 1;
    }
}

/* the world space plane (a, b, c, d) that the draws from buffers keep the positive side of; NULL: none */
void d8SetClipPlane(const float *plane)
{
    static const float all[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    memcpy(g_d8.xf.clipPlane, plane ? plane : all, sizeof(g_d8.xf.clipPlane));
    g_d8.xfDirty = 1;
}

int d8WaterCapture(void)
{
    return s_be ? s_be->waterCapture() : 0;
}

int d8WaterBegin(const D8WATER *p, D8TEXTURE *reflection)
{
    return s_be ? s_be->waterBegin(p, reflection) : 0;
}

void d8WaterEnd(void)
{
    if (s_be)
        s_be->waterEnd();
}

/* ---- texture depth (modern, not in the original; src\modern\texdepth.c) ---- */

int d8TexDepthEnabled(void)
{
    return g_modern.normalMaps || g_modern.detailTexture || g_modern.specular || g_modern.parallax;
}

void d8TexDepthAttach(D8TEXTURE *tex, D8TEXTURE *depth, unsigned flags)
{
    if (!tex) {
        d8ReleaseTexture(depth);
        return;
    }
    if (tex->depth && tex->depth != depth && s_be)
        s_be->releaseTexture(tex->depth);
    tex->depth = depth;
    tex->tdFlags = flags;
    g_d8.dirty = 1;
}

void d8EmitAttach(D8TEXTURE *tex, D8TEXTURE *emit)
{
    if (!tex) {
        d8ReleaseTexture(emit);
        return;
    }
    if (tex->emit && tex->emit != emit && s_be)
        s_be->releaseTexture(tex->emit);
    tex->emit = emit;
    g_d8.dirty = 1;
}

void d8TexDepthSurface(int on, int instance)
{
    on = on != 0 && g_d8.tdOn;
    instance = on && instance;
    if (g_d8.tdSurface != on || g_d8.tdInstance != instance) {
        g_d8.tdSurface = on;
        g_d8.tdInstance = instance;
        g_d8.dirty = 1;
    }
}

void d8TexDepthLight(const float *toLight)
{
    float l;
    if (!toLight)
        return;
    l = sqrtf(toLight[0] * toLight[0] + toLight[1] * toLight[1] + toLight[2] * toLight[2]);
    if (l < 1e-6f || (g_d8.tdSun[0] == toLight[0] / l && g_d8.tdSun[1] == toLight[1] / l &&
                      g_d8.tdSun[2] == toLight[2] / l))
        return;
    g_d8.tdSun[0] = toLight[0] / l;
    g_d8.tdSun[1] = toLight[1] / l;
    g_d8.tdSun[2] = toLight[2] / l;
    g_d8.dirty = 1;
}

/* ---- VR (Direct3D 11 only) ---- */

int d8VrWorld(void)
{
    return s_be ? s_be->vrWorld() : 0;
}

int d8VrEyeBegin(int eye, int w, int h)
{
    return s_be ? s_be->vrEyeBegin(eye, w, h) : 0;
}

void d8VrEyeEnd(int eye)
{
    if (s_be)
        s_be->vrEyeEnd(eye);
}
