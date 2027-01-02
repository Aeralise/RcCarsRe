/* the native renderer (RC_NATIVE_RENDER): the d3d8emu.h / vr.h entry points the rest of the engine calls, on the native renderer.
 * New code, not in the original. The renderer driver itself (ndrv.c, ndrv3d.c) does not come through here; these are
 * - the device's life cycle as the rhw layer (rhw.c, 0x46f510's ops) drives it: d8Init / d8Term / d8BeginScene /
 *   d8Present / d8Clear / d8ClearRect / the frame dumps;
 * - the few states other modules read or set (ufo.c FOGCOLOR, carenv.c the texture matrix of stage 1, the Godot
 *   link's reads), mapped onto the native pass like the driver's own calls (nstate.h);
 * - (phase 2) the modern renderer features: the front end of src\render\d3d8emu.c (its d8Shadow*, d8Ssao*,
 *   d8PointLight*, d8Night*, d8Emit*, d8TexDepth*, d8Snow*, d8Cutout*, d8GhostMode, d8FlipWinding, d8SetClipPlane
 *   functions and the draw constants tdConstants / emConstants / snConstants / nightApply), copied with their state in
 *   g_d8 as there; the device work goes to the native backend (nrfx.h, nrd3d11.c) where d3d8emu.c calls its
 *   D8BACKEND. Only VR and Vulkan stay out of native renderer (d8Init switches them off, logged). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "modern.h"
#include "d3d8emu.h"
#include "ngndblend.h"
#include "d8be.h"
#include "vr.h"
#include "nr.h"
#include "nrfx.h"
#include "natmo.h"
#include "nstate.h"
#include "mem.h"
#include "weather.h"
#include "material.h"

D8FRONT g_d8;
void (*g_d8DrawHook)(int primitive, const D8VERTEX *v, int count, D8TEXTURE *tex0, D8TEXTURE *tex1);
static D8VIEWPORT s_vp;
static int s_nightUnlit;            /* (modern Night: d8NightUnlit) */
static float s_emitBrake = 1.0f;    /* (modern emissive: d8EmitBrake, the drawn car's brake gain) */
static float s_emitBoost;           /* (... d8EmitBoost: its boost-only texels' strength, 0 .. 1) */

/* a modern state the backend reads changed (d3d8emu.c sets g_d8.dirty) */
static void dirty(void)
{
    g_d8.dirty = 1;
}

/* before a modern state changes: the 2D polygons batched so far are drawn with the state they were queued under (the
 * emulation draws each one at once; part.c's night-lit particles between d8NightUnlit(1) and (0) are the case) */
static void before(void)
{
    nrModernDirty();
}

/* the options native renderer has not got: off for this run (the ini is not written) */
static void modernOff(void)
{
    if (g_modern.renderer != RENDERER_D3D11) {
        logMsg("native: Renderer=vulkan is not in this exe: Direct3D 11");
        g_modern.renderer = RENDERER_D3D11;
    }
    if (g_modern.vr) {
        logMsg("native: Vr is not in this exe: off");
        g_modern.vr = 0;
    }
}

/* ---- the device ---- */

int d8Init(HWND hwnd, int width, int height, int vsync)
{
    static const float noPlane[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    static int once;
    if (!once) {
        once = 1;
        modernOff();
    }
    g_d8.width = width;
    g_d8.height = height;
    g_d8.vsync = vsync;
    g_d8.ghostAlpha = 1.0f;
    memcpy(g_d8.xf.clipPlane, noPlane, sizeof(noPlane));
    g_d8.tdOn = d8TexDepthEnabled();
    {                               /* (texture depth: the fixed light until a level gives its own; d3d8emu.c d8Init) */
        float a = g_modern.shadowAzimuth * 0.017453292f, e = g_modern.shadowElevation * 0.017453292f;
        g_d8.tdSun[0] = sinf(a) * cosf(e);
        g_d8.tdSun[1] = sinf(e);
        g_d8.tdSun[2] = cosf(a) * cosf(e);
    }
    s_vp.x = s_vp.y = 0;
    s_vp.width = (unsigned)width;
    s_vp.height = (unsigned)height;
    s_vp.minZ = 0.0f;
    s_vp.maxZ = 1.0f;
    g_d8.vp = s_vp;
    return nrInit(hwnd, width, height, vsync);
}

void d8Term(void)
{
    nrTerm();
}

const char *d8RendererName(void)
{
    return "Direct3D 11 (native)";
}

int d8Width(void)
{
    return nrWidth();
}

int d8Height(void)
{
    return nrHeight();
}

void d8SetVSync(int on)
{
    g_d8.vsync = on;
    nrSetVSync(on);
}

void d8BeginScene(void)
{
    nrBeginFrame();
}

void d8EndScene(void)
{
}

void d8Present(void)
{
    nrPresent();
    g_d8.presentN = nrFrameNo();
}

int d8FrameNo(void)
{
    return nrFrameNo();
}

void d8Clear(int target, int zbuffer, unsigned color, float z)
{
    nrClear(target, zbuffer, color, z);
}

void d8ClearRect(int target, int zbuffer, unsigned color, float z, int x0, int y0, int x1, int y1)
{
    nrClearRect(target, zbuffer, color, z, x0, y0, x1, y1);
}

int d8SaveBackBuffer(const char *path)
{
    return nrSaveBackBuffer(path);
}

unsigned char *d8CopyBackBuffer(int *w, int *h)
{
    return nrCopyBackBuffer(w, h);
}

void d8DumpNextFrame(const char *path)
{
    nrDumpNextFrame(path);
}

void d8DumpRebase(void)
{
    nrDumpRebase();
}

/* ---- states (the modules outside the driver) ---- */

void d8SetRenderState(unsigned state, unsigned value)
{
    nrRs(state, value);
}

unsigned d8GetRenderState(unsigned state)
{
    return nrRsGet(state);
}

unsigned d8GetTextureStageState(unsigned stage, unsigned type)
{
    return nrTssGet(stage, type);
}

void d8SetTextureStageState(unsigned stage, unsigned type, unsigned value)
{
    nrTss(stage, type, value);
}

/* a Direct3D 8 texture handle is the head of a native texture (the modern features' targets and companions) */
void d8SetTexture(unsigned stage, D8TEXTURE *tex)
{
    if (stage < NR_STAGES)
        g_nrPass.tex[stage] = nrTexOf(tex);
}

D8TEXTURE *d8CreateTexture(int width, int height, int mips, const unsigned char *const *levels)
{
    return nrD8Of(nrTexCreate(width, height, mips, levels));
}

D8TEXTURE *d8CreateCubeTexture(int size, int mips, const unsigned char *const *levels)
{
    return nrD8Of(nrTexCreateCube(size, mips, levels));
}

void d8ReleaseTexture(D8TEXTURE *tex)
{
    nrTexRelease(nrTexOf(tex));     /* (with its texture depth / emissive companions) */
}

/* pre-transformed polygons from outside the driver (D8VERTEX is the native 2D vertex) */
void d8Draw(int primitive, const D8VERTEX *v, int count)
{
    if (g_d8DrawHook && !g_d8.offTarget)
        g_d8DrawHook(primitive, v, count, NULL, NULL);
    nrDraw2D(primitive, (const NRVERTEX2D *)v, count);
}

/* (modern GhostAlpha, d3d8emu.c) */
void d8GhostMode(int mode, float alpha)
{
    before();
    mode = mode >= 0 && mode <= 2 ? mode : 0;
    alpha = alpha < 0.0f ? 0.0f : alpha > 1.0f ? 1.0f : alpha;
    if (g_d8.ghostMode != mode || g_d8.ghostAlpha != alpha) {
        g_d8.ghostMode = mode;
        g_d8.ghostAlpha = alpha;
        dirty();
    }
}

/* (modern AlphaCutout, d3d8emu.c: the marking draws' stencil mode 1) */
void d8CutoutMark(int on)
{
    before();
    if (g_d8.cutMark != (on != 0)) {
        g_d8.cutMark = on != 0;
        if (on)
            g_d8.cutMarked = 1;
        g_d8.stMode = on ? 1 : 0;
        dirty();
    }
}

void d8CutoutIgnore(int on)
{
    before();
    if (g_d8.cutIgnore != (on != 0)) {
        g_d8.cutIgnore = on != 0;
        dirty();
    }
}

/* ---- the 3D path's buffers: the driver has its own meshes (ndrv3d.c) ---- */

D8BUFFER *d8CreateBuffer(int bytes, int index)
{
    (void)bytes, (void)index;
    return NULL;
}

void d8ReleaseBuffer(D8BUFFER *b)
{
    (void)b;
}

void *d8LockBuffer(D8BUFFER *b, int offset, int bytes)
{
    (void)b, (void)offset, (void)bytes;
    return NULL;
}

void d8UnlockBuffer(D8BUFFER *b)
{
    (void)b;
}

void d8SetVertexShader(unsigned fvf)
{
    (void)fvf;
}

void d8SetStreamSource(D8BUFFER *vb, int stride)
{
    (void)vb, (void)stride;
}

void d8SetIndices(D8BUFFER *ib, int baseVertex)
{
    (void)ib, (void)baseVertex;
}

void d8DrawPrimitive(int primitive, int startVertex, int primCount)
{
    (void)primitive, (void)startVertex, (void)primCount;
}

void d8DrawIndexedPrimitive(int primitive, int minIndex, int numVertices, int startIndex, int primCount)
{
    (void)primitive, (void)minIndex, (void)numVertices, (void)startIndex, (void)primCount;
}

/* ---- transforms, viewport, lights (the native renderer's own copies) ---- */

void d8SetTransform(int which, const float *m)
{
    float v[16], p[16];
    if (which >= D8TS_TEXTURE0 && which < D8TS_TEXTURE0 + NR_STAGES) {
        nrTexMatrix(which - D8TS_TEXTURE0, m);
    } else if (which == D8TS_WORLD) {
        nrWorld(m);
    } else if (which == D8TS_VIEW || which == D8TS_PROJECTION) {
        nrGetCamera(v, p);
        memcpy(which == D8TS_VIEW ? v : p, m, sizeof(v));
        nrCamera(v, p);
    }
}

void d8GetTransform(int which, float *m)
{
    if (which >= D8TS_TEXTURE0 && which < D8TS_TEXTURE0 + NR_STAGES)
        nrGetTexMatrix(which - D8TS_TEXTURE0, m);
    else if (which == D8TS_WORLD)
        nrGetWorld(m);
    else if (which == D8TS_VIEW)
        nrGetCamera(m, NULL);
    else if (which == D8TS_PROJECTION)
        nrGetCamera(NULL, m);
}

void d8SetViewport(const D8VIEWPORT *vp)
{
    s_vp = *vp;
    g_d8.vp = *vp;
    nrViewport((int)vp->x, (int)vp->y, (int)vp->width, (int)vp->height);
}

void d8GetViewport(D8VIEWPORT *vp)
{
    *vp = s_vp;
}

void d8SetMaterial(const D8MATERIAL *m)
{
    (void)m;                        /* (the device's one material, 0x4604be, is the native renderer's constant) */
}

void d8SetLight(int index, const D8LIGHT *l)
{
    nrLight(index, l->type, l->diffuse, l->ambient, l->direction);
}

void d8LightEnable(int index, int on)
{
    nrLightEnable(index, on);
}

/* ---- the modern shadow map (d3d8emu.c's front end) ---- */

int d8ShadowBegin(int size, int layers, const float *basis)
{
    return nrShadowBegin(size, layers, basis);
}

void d8ShadowLayer(int layer, const float *lightView, const float *lightProj)
{
    nrShadowLayer(layer, lightView, lightProj);
}

void d8ShadowEnd(void)
{
    nrShadowEnd();
}

int d8ShadowExtraSize(int k)
{
    return nrShadowExtraSize(k);
}

void d8ShadowExtraLayer(int k)
{
    nrShadowExtraLayer(k);
}

int d8ShadowStats(int layer, int *covered, float *minDepth)
{
    return nrShadowStats(layer, covered, minDepth);
}

/* the following draws take the shadow (on) or not; lmStage: the stage with the face's light map (1 .. 3), 0 none */
void d8ShadowReceive(int on, int lmStage)
{
    unsigned a = on && nrShadowReady() ? 1u : 0u,
             b = a && lmStage >= 1 && lmStage < D8_STAGES ? (unsigned)lmStage + 1 : 0u;
    before();
    if (g_d8.cb.shadowCtl[0] != a || g_d8.cb.shadowCtl[1] != b) {
        g_d8.cb.shadowCtl[0] = a;
        g_d8.cb.shadowCtl[1] = b;
        dirty();
    }
}

/* (native renderer, [Nature] Foliage) the receiver's vertex colour is its baked light: where that is dark already (the trees'
 * baked shade) the realtime shadow leaves it, as on a light-mapped face; after d8ShadowReceive */
void d8ShadowBakedVertex(int on)
{
    /* (2: [Lighting] PropShadows, the realtime shadow too leaves what is dark already) */
    unsigned a = on && g_d8.cb.shadowCtl[0] && !g_d8.cb.shadowCtl[1] ? (g_modern.propShadows ? 2u : 1u) : 0u;
    if (g_d8.cb.shadowCtl[2] != a) {
        before();
        g_d8.cb.shadowCtl[2] = a;
        dirty();
    }
}

void d8ShadowInstance(int on, int tint, float bias, float soft)
{
    unsigned a = on ? 1u : 0u, b = on && tint ? 1u : 0u;
    before();
    if (!on)
        bias = soft = 0.0f;
    if (g_d8.cb.shInst[0] != a || g_d8.cb.shInst[1] != b || g_d8.cb.shInstP[0] != bias || g_d8.cb.shInstP[1] != soft) {
        g_d8.cb.shInst[0] = a;
        g_d8.cb.shInst[1] = b;
        g_d8.cb.shInstP[0] = bias;
        g_d8.cb.shInstP[1] = soft;
        dirty();
    }
}

void d8ShadowCharacter(int on)
{
    unsigned a = on ? 1u : 0u;
    before();
    if (g_d8.cb.shInst[3] != a) {
        g_d8.cb.shInst[3] = a;
        dirty();
    }
}

void d8ShadowLit(int on, float value)
{
    unsigned a = on ? 1u : 0u;
    before();
    if (!on)
        value = 1.0f;
    if (g_d8.cb.shInst[2] != a || g_d8.cb.shInstP[2] != value) {
        g_d8.cb.shInst[2] = a;
        g_d8.cb.shInstP[2] = value;
        dirty();
    }
}

void d8ShadowParams(float ambient, const D8SHADOWCASCADES *cascades)
{
    before();
    g_d8.cb.shadowParam[0] = ambient;
    /* the baked light under which the level's own map takes a realtime shadow away: with PropShadows only in what is nearly
     * full shade (a soft baked shadow under a sunshade took its pole's shadow away and let the others fade out) */
    g_d8.cb.shadowParam[1] = g_modern.propShadows && ambient < 0.75f ? ambient + (0.85f - ambient) * 0.35f : 0.85f;
    /* the most a realtime shadow leaves on a baked surface: with PropShadows it still shows where the light map is dim
     * already (a sunshade's pole and foot, a sunbed beside a rock had none) */
    g_d8.cb.shadowParam[2] = g_modern.propShadows ? 0.7f : 1.0f;
    g_d8.cb.shadowParam[3] = g_modern.propShadows ? 0.5f : 1.0f;    /* how much of it the level's own map takes away */
    memcpy(&g_d8.shc, cascades, sizeof(g_d8.shc));
    dirty();
    nrShadowParams();
}

/* ---- SSAO, tone mapping / bloom ---- */

void d8SsaoBegin(void)
{
    nrSsaoBegin();
}

void d8SsaoSurface(int lightmapped, int dynamic)
{
    float a = lightmapped ? 1.0f : 0.0f, b = dynamic ? 1.0f : 0.0f;
    before();
    if (g_d8.cb.aoP[0] != a || g_d8.cb.aoP[1] != b) {
        g_d8.cb.aoP[0] = a;
        g_d8.cb.aoP[1] = b;
        dirty();
    }
}

void d8SsaoApply(float radius, float strength)
{
    nrSsaoApply(radius, strength);
}

void d8PostFx(void)
{
    natmoViewEnd();                 /* (native renderer Volumetrics: the shafts, natmo.c) */
    nrDfxViewEnd();                 /* (native renderer DepthTracks: the next view's tracks, nrdeform.h) */
    if (g_modern.toneMap || g_modern.bloom)
        nrPostFx();
}

/* (test aid RCCARSRE_GPUTIME: the emulated path's slots; the native renderer times whole frames only) */
void d8GpuTimer(int slot, int end)
{
    (void)slot, (void)end;
}

/* ---- the point lights and the night (d3d8emu.c's front end) ---- */

static float s_plDir[D8_POINTLIGHTS][4];
static int s_plHasDir;
static float s_plShM[2][4][4], s_plShL[4];

void d8PointLightsDir(const float (*dir)[4])
{
    s_plHasDir = dir != NULL;
    if (dir)
        memcpy(s_plDir, dir, sizeof(s_plDir));
}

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

void d8PointLightsSet(const float (*pos)[4], const float (*col)[4], int n, float wrap)
{
    CBPLIGHTS d;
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
    nrPointLightsSet(&d);
}

/* (modern Night, d3d8emu.c nightApply) the draw's constants: the asked ones (plWant), with the night's own light
 * while the view's 3D pass is lit by it, except the multiplying blends and the draws between d8NightUnlit(1) and (0);
 * the backend calls it for the pass it binds (the blend decides), the emulation per draw */
static float s_dim = 1.0f;
void d8WeatherDim(float k)
{
    if (s_dim != k) {
        before();
        s_dim = k;
        dirty();
    }
}

void nrfNightApply(const NRPASS *p)
{
    CBPLDRAW d = g_d8.plWant;
    if (g_d8.nightOn && !s_nightUnlit) {
        unsigned src = p->srcBlend, dst = p->dstBlend;
        int mul = p->blendOn && (src == 9 || (src == 1 && dst == 3));    /* DESTCOLOR; ZERO, SRCCOLOR */
        if (mul)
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
    if (s_dim < 1.0f && !s_nightUnlit && !(p->blendOn && (p->srcBlend == 9 || (p->srcBlend == 1 && p->dstBlend == 3)))) {
        int k;
        if (!d.ctl[0])
            d.ctl[0] = 1, d.ctl[1] = (unsigned)g_d8.plCount, d.ctl[2] = 0;
        for (k = 0; k < 3; k++)
            d.amb[k] = (d.amb[3] > 0.0f ? d.amb[k] : 1.0f) * s_dim;
        d.amb[3] = 1.0f;
    }
    if (g_modern.lampLights && !(p->blendOn && (p->srcBlend == 9 || (p->srcBlend == 1 && p->dstBlend == 3)))) {
        const D8TEXTURE *t = nrD8Of(p->tex[0]);     /* (LampLights: a lamp's glass itself shines, faintly by day) */
        if (t && !t->cube && (g_d8.nightOn ? t->lamp[3] != 0.0f : t->lamp[3] > 0.0f) && p->st[0].cop != NRTOP_DISABLE) {
            memcpy(d.lamp, t->lamp, sizeof(d.lamp));
            memcpy(d.lampR, &t->lamp[4], sizeof(d.lampR));
            d.lamp[3] = (float)fabs(t->lamp[3]) * (g_d8.nightOn ? 1.0f : 0.22f);
            d.ctl[0] = 1;
            if (!g_d8.nightOn)
                d.ctl[2] = 0;       /* (by day not lit by its own light, which stands inside it) */
        }
    }
    if (memcmp(&d, &g_d8.plDraw, sizeof(d)))
        g_d8.plDraw = d;
}

void d8PointLightDraw(unsigned mask, float gain, const float *emissive)
{
    CBPLDRAW d;
    before();
    if (g_d8.plCount < 32)
        mask &= (1u << g_d8.plCount) - 1u;
    memset(&d, 0, sizeof(d));
    if (mask || emissive) {
        d.ctl[0] = 1;
        d.ctl[1] = (unsigned)g_d8.plCount;
        d.ctl[2] = mask;
        d.draw[0] = gain;
        d.draw[2] = g_modern.lampLights ? 1.0f : 0.0f;
        d.draw[1] = g_modern.lampLights && !weatherNight() ? 1.0f : 0.0f;  /* (LampLights by day: more in dark places) */
        if (emissive)
            memcpy(d.emis, emissive, 3 * sizeof(float));
    }
    if (memcmp(&d, &g_d8.plWant, sizeof(d))) {
        g_d8.plWant = d;
        dirty();
    }
}

void d8NightLight(const float *rgb)
{
    before();
    g_d8.nightOn = rgb != NULL;
    if (rgb)
        memcpy(g_d8.nightAmb, rgb, sizeof(g_d8.nightAmb));
    s_nightUnlit = 0;
    dirty();
}

void d8NightUnlit(int on)
{
    before();
    if (s_nightUnlit != (on != 0)) {
        s_nightUnlit = on != 0;
        dirty();
    }
}

void d8EmitBrake(float gain)
{
    before();
    gain = gain > 1.0f ? gain : 1.0f;
    if (s_emitBrake != gain) {
        s_emitBrake = gain;
        dirty();
    }
}

void d8EmitBoost(float on)
{
    before();
    on = on < 0.0f ? 0.0f : on > 1.0f ? 1.0f : on;
    if (s_emitBoost != on) {
        s_emitBoost = on;
        dirty();
    }
}

int d8PointLightShader(int on)
{
    return nrPointLightShader(on);
}

/* (modern, Lua rc.graphics: the shaders after Shadows was switched at runtime; the native ones follow the option per
 * draw) */
void d8ShaderRefresh(void)
{
    dirty();
}

/* ---- the reflections' targets, the water pass ---- */

D8TEXTURE *d8CreateRenderCube(int size)
{
    return nrD8Of(nrCreateRenderCube(size));
}

D8TEXTURE *d8CreateRenderTexture(int width, int height)
{
    return nrD8Of(nrCreateRenderTexture(width, height));
}

int d8TargetBegin(D8TEXTURE *t, int face, unsigned color)
{
    return nrTargetBegin(nrTexOf(t), face, color);
}

void d8TargetEnd(void)
{
    nrTargetEnd();
}

void d8GenerateMips(D8TEXTURE *t)
{
    if (t)
        nrGenerateMips(nrTexOf(t));
}

void d8FlipWinding(int on)
{
    before();
    if (g_d8.flip != (on != 0)) {
        g_d8.flip = on != 0;
        dirty();
    }
}

void d8SetClipPlane(const float *plane)
{
    static const float all[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    before();
    memcpy(g_d8.xf.clipPlane, plane ? plane : all, sizeof(g_d8.xf.clipPlane));
    dirty();
}

int d8WaterCapture(void)
{
    return nrWaterCapture();
}

int d8WaterBegin(const D8WATER *p, D8TEXTURE *reflection)
{
    return nrWaterBegin(p, nrTexOf(reflection));
}

void d8WaterEnd(void)
{
    nrWaterEnd();
}

/* ---- texture depth, the emissive companion, Snow (d3d8emu.c's front end) ---- */

int d8TexDepthEnabled(void)
{
    return g_modern.normalMaps || g_modern.detailTexture || g_modern.specular || g_modern.parallax ||
           g_modern.materials;
}

/* (native renderer, LampLights) the texture is a lamp's glass (texdepth.c) */
void d8TexLamp(D8TEXTURE *tex, const float *lamp8)
{
    if (tex && lamp8)
        memcpy(tex->lamp, lamp8, sizeof(tex->lamp));
}

/* (native renderer, the material system) the texture's material values (texdepth.c matAttach) */
void d8TexMaterial(D8TEXTURE *tex, const float *mat10)
{
    if (tex && mat10)
        memcpy(tex->mat, mat10, sizeof(tex->mat));
}

void d8TexDepthAttach(D8TEXTURE *tex, D8TEXTURE *depth, unsigned flags)
{
    before();
    if (!tex) {
        d8ReleaseTexture(depth);
        return;
    }
    if (tex->depth && tex->depth != depth)
        nrTexRelease(nrTexOf(tex->depth));
    tex->depth = depth;
    tex->tdFlags = flags;
    dirty();
}

void d8EmitAttach(D8TEXTURE *tex, D8TEXTURE *emit)
{
    before();
    if (!tex) {
        d8ReleaseTexture(emit);
        return;
    }
    if (tex->emit && tex->emit != emit)
        nrTexRelease(nrTexOf(tex->emit));
    tex->emit = emit;
    dirty();
}

void d8TexDepthSurface(int on, int instance)
{
    before();
    on = on != 0 && g_d8.tdOn;
    instance = on && instance;
    if (g_d8.tdSurface != on || g_d8.tdInstance != instance) {
        g_d8.tdSurface = on;
        g_d8.tdInstance = instance;
        dirty();
    }
}

void d8TexDepthLight(const float *toLight)
{
    float l;
    before();
    if (!toLight)
        return;
    l = sqrtf(toLight[0] * toLight[0] + toLight[1] * toLight[1] + toLight[2] * toLight[2]);
    if (l < 1e-6f || (g_d8.tdSun[0] == toLight[0] / l && g_d8.tdSun[1] == toLight[1] / l &&
                      g_d8.tdSun[2] == toLight[2] / l))
        return;
    g_d8.tdSun[0] = toLight[0] / l;
    g_d8.tdSun[1] = toLight[1] / l;
    g_d8.tdSun[2] = toLight[2] / l;
    dirty();
}

void d8SnowCover(float cover)
{
    before();
    if (g_d8.snowCover != cover) {
        g_d8.snowCover = cover;
        dirty();
    }
}

/* (GroundBlend, ngndblend.c: the next draw's blend changes) */
void d8GroundBlendDirty(void)
{
    before();
    dirty();
}

void d8SnowSurface(int on)
{
    before();
    on = g_d8.snowCover > 0.0f ? on : 0;
    if (g_d8.snowSurface != on) {
        g_d8.snowSurface = on;
        dirty();
    }
}

/* ---- (native renderer) the material system's and the depth effects' front end: [Surfaces] Materials, DetailLayers,
 * DepthTracks, DepthParticles, DepthClouds, Wetness (research\reimpl\material_system.md; not in the original) ---- */

static void color4f(unsigned c, float *out)
{
    out[0] = (float)(c >> 16 & 0xff) / 255.0f;
    out[1] = (float)(c >> 8 & 0xff) / 255.0f;
    out[2] = (float)(c & 0xff) / 255.0f;
    out[3] = (float)(c >> 24 & 0xff) / 255.0f;
}

static int s_dfxPart;               /* d8DepthParticle: the 2D polygons are lit, soft particles */
static float s_wet;                 /* the wetness now, 0 .. 1 */
static double s_wetT;               /* (its clock) */
static const WEATHERDEF *s_wetOf;   /* (the weather it belongs to) */

/* the wetness of the weather: rain / storm wet the surfaces over 20 s, they dry over 2 minutes (snow, fog: none) */
static float dfxWetness(void)
{
    const WEATHERDEF *w;
    double now;
    float target, dt;
    if (!g_modern.wetness || !g_modern.materials) {     /* (g_modern.wetness: Rain3D) */
        s_wet = 0.0f, s_wetT = 0.0;
        return 0.0f;
    }
    w = weatherDef();
    target = w && w->rain && !w->snow ? 1.0f : 0.0f;
    if (w != s_wetOf) {             /* (2026-12-30: the race after a rainy one in another weather began with the old puddles, which stayed
                                     * for two minutes of driving) */
        s_wetOf = w;
        if (target <= 0.0f)
            s_wet = 0.0f;
    }
    now = (double)platCounter() / (double)platCounterFreq();
    dt = s_wetT > 0.0 ? (float)(now - s_wetT) : 0.0f;
    s_wetT = now;
    if (dt > 0.25f)
        dt = 0.25f;
    {   /* test aid RCCARSRE_WETNESS=<0 .. 1>: a fixed wetness */
        static float fixedWet = -2.0f;
        if (fixedWet < -1.0f) {
            char e[16];
            fixedWet = platGetEnv("RCCARSRE_WETNESS", e, sizeof(e)) ? (float)atof(e) : -1.0f;
        }
        if (fixedWet >= 0.0f)
            return s_wet = fixedWet > 1.0f ? 1.0f : fixedWet;
    }
    if (s_wet < target)
        s_wet = s_wet + dt / 20.0f > target ? target : s_wet + dt / 20.0f;
    else if (s_wet > target)
        s_wet = s_wet - dt / 120.0f < target ? target : s_wet - dt / 120.0f;
    return s_wet;
}

float d8Wetness(void)
{
    return dfxWetness();
}

void d8DepthParticle(int kind)
{
    kind = g_modern.depthParticles ? kind : 0;
    if (s_dfxPart != kind) {
        before();
        s_dfxPart = kind;
        dirty();
    }
}

static float s_partView[16], s_partProj[16];   /* (the view's camera when its particles began) */

void d8DepthCopy(void)
{
    if (!g_modern.depthParticles)
        return;
    nrDfxDepthCopy();
    nrDfxCamera(s_partView, s_partProj);    /* (the 2D particles may be drawn after the 3D camera is gone) */
}

/* the ruts: the cross-section's columns, metres outside the tread's floor (the first five: the shares of the floor's
 * half width; s_rutRim gives the raised edge there, the shader's own, nrdepthfx.h): the groove itself is drawn on the
 * ground by the shader's ray march, the raised edge is geometry */
#define RUT_OUT 6
#define RUT_COLS (2 * RUT_OUT + 3)
static const float s_rutOut[RUT_OUT] = {0.0f, 0.009f, 0.018f, 0.028f, 0.039f, 0.052f};
static const float s_rutRim[RUT_OUT] = {0.0f, 0.55f, 1.0f, 0.8f, 0.3f, 0.0f};
static float rutEdge(int kind)      /* the raised edge's height by the groove's depth */
{
    return kind == 3 ? 0.12f : kind == 2 ? 0.35f : 0.42f;
}

#define RUT_MAXV 160000
static RUTVERT *s_rut;
static int s_rutN;

void d8RutQuad(const D8RUTEND *a, const D8RUTEND *b, const float *n, float depth, int kind, int slice, float left)
{
    float dx, dy, dz, win[8];
    int rows, r, c, k, j;
    if (!g_modern.depthTracks || !g_modern.materials || depth <= 0.0f ||
        (a->strength <= 0.001f && b->strength <= 0.001f) || a->half <= 0.0f || b->half <= 0.0f)
        return;
    {   /* (for the part of the ground that comes into the deformation map's window) */
        D8RUTSTAMP s;
        s.a = *a, s.b = *b;
        s.depth[0] = s.depth[1] = depth, s.kind[0] = s.kind[1] = kind, s.slice = slice, s.left = left;
        nrDfxStamp(&s, 1);
    }
    if (nrDfxDeform(win)) {         /* (all of it well inside the window: the ground shows it) */
        float m = 0.0f, e;
        for (j = 0; j < 3; j += 2) {
            e = fabsf(a->p[j] - win[j / 2]), m = e > m ? e : m;
            e = fabsf(b->p[j] - win[j / 2]), m = e > m ? e : m;
        }
        if (m < win[2] * 0.85f - 0.15f)
            return;
    }
    if (kind == 4)                  /* (snow, far away: a soft shallow groove) */
        kind = 0, depth *= 0.5f;
    if (!s_rut && !(s_rut = (RUTVERT *)memAlloc(sizeof(RUTVERT) * RUT_MAXV)))
        return;
    dx = b->p[0] - a->p[0], dy = b->p[1] - a->p[1], dz = b->p[2] - a->p[2];
    rows = (int)(sqrtf(dx * dx + dy * dy + dz * dz) / 0.08f) + 1;
    rows = rows > 12 ? 12 : rows;
    if (s_rutN + rows * (RUT_COLS - 1) * 6 > RUT_MAXV)
        return;
    for (r = 0; r < rows; r++)
        for (c = 0; c + 1 < RUT_COLS; c++) {
            static const int tri[6][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}};
            for (k = 0; k < 6; k++) {
                float t = (float)(r + tri[k][0]) / (float)rows, half = a->half + (b->half - a->half) * t, x, h = 0.0f;
                float f = a->strength + (b->strength - a->strength) * t;
                int col = c + tri[k][1], m = col - (RUT_OUT + 1), out = (m < 0 ? -m : m) - 2;
                RUTVERT *o = &s_rut[s_rutN++];
                if (out < 0)        /* (the floor's middle columns) */
                    x = 0.5f * half * (float)m;
                else {
                    x = (half + s_rutOut[out]) * (m < 0 ? -1.0f : 1.0f);
                    h = s_rutRim[out] * rutEdge(kind) * depth * f;
                }
                for (j = 0; j < 3; j++) {
                    o->p[j] = a->p[j] + (b->p[j] - a->p[j]) * t + (a->side[j] + (b->side[j] - a->side[j]) * t) * x +
                              n[j] * (h + 0.003f);
                    o->g[j] = n[j];
                }
                o->x = x;
                o->y = a->way + (b->way - a->way) * t;
                o->f = f;
                o->kind = (float)kind;
                o->depth = depth * f;
                o->half = half;
                o->turn = a->turn + (b->turn - a->turn) * t;
                o->slip = a->slip + (b->slip - a->slip) * t;
                o->slice = (float)slice;
            }
        }
}

void d8RutStamp(const D8RUTSTAMP *s)
{
    if (g_modern.depthTracks && g_modern.materials && (s->depth[0] + s->depth[1] > 0.0f || s->kind[1] == 6) && s->a.half > 0.0f && s->b.half > 0.0f)
        nrDfxStamp(s, 0);
}

void d8RutClock(float dt)
{
    nrDfxStampClock(dt);
}

void d8RutReset(void)
{
    nrDfxStampReset();
}

void d8DepthOpaqueDone(void)
{
    if (g_d8.offTarget || g_d8.shPass)
        return;
    if (s_rutN) {
        before();
        nrDfxRuts(s_rut, s_rutN);
        s_rutN = 0;
    }
    nrDfxOpaqueDone();
}

int g_nrGroundLayer;

/* the draw's CbDfx constants and feature blocks (nrd3d11.c fxOf) */
unsigned nrfDfxConstants(const NRPASS *p, unsigned fvf, const NRFXC *fc, NRDFXC *c)
{
    unsigned fx = 0;
    float view[16], proj[16];
    int j;
    memset(c, 0, sizeof(*c));
    if (g_d8.offTarget)
        return 0;
    if (fc->tdCtl[0] && g_modern.materials) {   /* the material's values for TDEPTH */
        const D8TEXTURE *t = nrD8Of(p->tex[fc->tdCtl[1] & 3]);
        int still = !(fc->tdCtl[3] & (D8TD_INST | D8TD_LIT));
        static const float detailH[MATD_COUNT] = {0.0f, 0.02f, 0.005f, 0.004f, 0.003f, 0.003f, 0.015f, 0.0f, 0.003f};
        fx |= 1;
        c->mtA[1] = t->mat[2];
        c->mtA[2] = t->mat[3];
        c->mtA[3] = t->mat[7];
        if (still && (((unsigned)t->mat[7] & MATF_GROUND) || t->mat[4] > 0.0f))
            c->mtA[3] = (float)((unsigned)t->mat[7] | 0x1000u); /* (puddles: any mineral ground, no edge to its neighbour) */
        if (g_modern.depthTracks && still && (((unsigned)t->mat[7] & MATF_DEFORM) ||
                                              (g_d8.snowSurface == 1 && g_d8.snowCover > 0.01f)) && nrDfxDeform(c->dmWin))
            c->mtA[0] = !(g_d8.snowSurface == 1 && g_d8.snowCover > 0.01f) ? 1.0f       /* (2, 3: snow lies on it) */
                        : ((unsigned)t->mat[7] & MATF_DEFORM) ? 3.0f : 2.0f;       /* (DepthTracks: the ground of the deformation map, nrdeform.h) */
        else if (g_modern.depthTracks && still && g_modern.groundBlend && ngbOn() && nrDfxDeform(c->dmWin))
            c->mtA[0] = 0.5f;       /* (a foot under the loose ground, ngndblend.c) */
        else if (g_modern.depthTracks && still && g_modern.trackDirt && nrDfxDeform(c->dmWin))
            c->mtA[0] = 0.25f;      /* (hard ground: the dirt from the tyres alone) */
        if (g_modern.detailLayers && still && t->mat[4] > 0.0f && t->mat[5] > 0.0f) {
            int k = (int)t->mat[4];
            c->mtB[0] = (float)(k - 1);
            c->mtB[1] = t->mat[5];
            c->mtB[2] = t->mat[6];
            c->mtB[3] = 16.0f;
            c->mtC[1] = k > 0 && k < MATD_COUNT ? detailH[k] : 0.0f;
        }
        c->mtC[0] = dfxWetness();
        c->mtC[2] = g_modern.parallax || g_modern.detailLayers ? 1.0f : 0.0f;
        if (c->mtC[0] > 0.0f)
            c->wrOn[0] = nrDfxWetView(c->wrView, c->wrProj, c->wrVp) ? 1.0f : 0.0f;
    }
    if (!fvf && s_dfxPart && g_modern.depthParticles)
        fx |= 2;
    if (!fx)
        return 0;
    c->mtC[3] = nrDfxClock();
    if (fx & 2) {                   /* (a particle: the camera of its view's 3D pass) */
        memcpy(view, s_partView, sizeof(view));
        memcpy(proj, s_partProj, sizeof(proj));
    } else
        nrGetCamera(view, proj);
    for (j = 0; j < 3; j++)         /* the eye: -T R^T */
        c->eye[j] = -(view[12] * view[j * 4] + view[13] * view[j * 4 + 1] + view[14] * view[j * 4 + 2]);
    c->eye[3] = 0.55f;
    for (j = 0; j < 3; j++) {       /* the inverse of the rigid view: R^T and the eye */
        c->invView[j * 4 + 0] = view[0 * 4 + j];
        c->invView[j * 4 + 1] = view[1 * 4 + j];
        c->invView[j * 4 + 2] = view[2 * 4 + j];
        c->invView[j * 4 + 3] = 0.0f;
    }
    c->invView[12] = c->eye[0], c->invView[13] = c->eye[1], c->invView[14] = c->eye[2], c->invView[15] = 1.0f;
    memcpy(c->shVP, g_d8.xf.shadowVP, sizeof(c->shVP));
    c->proj[0] = proj[0], c->proj[1] = proj[5], c->proj[2] = proj[10], c->proj[3] = proj[14];
    memcpy(c->sunDir, g_d8.tdSun, sizeof(g_d8.tdSun));
    c->sunDir[3] = g_d8.tdSun[1] > 0.0f ? 1.0f : 0.0f;
    c->sun[0] = 1.0f, c->sun[1] = 0.96f, c->sun[2] = 0.88f, c->sun[3] = weatherOvercast() ? 0.35f : 1.0f;
    if (weatherNight())
        c->sun[0] = 0.55f, c->sun[1] = 0.62f, c->sun[2] = 0.8f, c->sun[3] = 0.4f;
    c->part[0] = 0.08f;             /* (the soft edge: 8 cm of depth, a wheel radius: the cars are small) */
    c->part[1] = 0.85f;
    c->part[3] = s_dfxPart == 2 ? 1.0f : 0.0f;  /* (drawn without the depth test: no soft edge) */
    c->part[2] = g_modern.shadows == SHADOWS_REALTIME ? 1.0f : 0.0f;
    for (j = 0; j < 3; j++)         /* the sun in view space (row vectors: d x R) */
        c->partL[j] = g_d8.tdSun[0] * view[0 * 4 + j] + g_d8.tdSun[1] * view[1 * 4 + j] + g_d8.tdSun[2] * view[2 * 4 + j];
    c->partL[3] = c->sun[3];
    color4f(g_nrPass.fogColor, c->sky);
    return fx;
}

/* the blends that lay down a surface's own colour: none, or the alpha blend (SRCALPHA, INVSRCALPHA) */
static int ownColour(const NRPASS *p)
{
    return !p->blendOn || (p->srcBlend == 5 && p->dstBlend == 6);
}

/* a two-layer ground's upper layer, added over the lower one by its weight (blend modes 3 and 6): it carries the same
 * relief, ruts and wetness, else they vanish where it covers the lower layer (beach_1's bright sand) */
static int groundLayer(const NRPASS *p)
{
    int k = g_nrGroundLayer & 7;
    return p->blendOn && (k == 2 || k == 4);
}

/* d3d8emu.c tdConstants on the native pass: the draw's texture depth constants */
static void tdConstants(const NRPASS *p, unsigned fvf, NRFXC *c)
{
    unsigned kind = 0, lm = 0;
    int s, st = -1;
    float toLight[3];
    memset(c->tdCtl, 0, sizeof(c->tdCtl));
    memset(c->tdP, 0, sizeof(c->tdP));
    if (!g_d8.tdOn || !g_d8.tdSurface || g_d8.offTarget || (!ownColour(p) && !(g_modern.materials && groundLayer(p))))
        return;
    for (s = 0; s < D8_STAGES && p->st[s].cop != NRTOP_DISABLE; s++) {
        const D8TEXTURE *t = nrD8Of(p->tex[s]);
        if (!t || t->cube)
            continue;
        if (g_modern.materials && (p->st[s].ca1 & 0xf) != 2 && ((p->st[s].ca2 & 0xf) != 2 || p->st[s].cop <= 2))
            continue;               /* (0x465910: the last draw's texture still stands here, not used) */
        if (t->tdFlags & D8TD_LIGHTMAP) {
            if (!lm)
                lm = (unsigned)s + 1;
        } else if (st < 0 && t->depth && !p->st[s].gen) {
            st = s;
            kind = t->tdFlags;
        }
    }
    if (st < 0)
        return;
    if (g_modern.materials && !lm && (g_nrGroundLayer & 8))     /* (the light-map pass is still to come: ndrv3d.c) */
        lm = 3;
    memcpy(c->tdL, g_d8.tdSun, sizeof(g_d8.tdSun));
    c->tdL[3] = 0.0f;
    if (p->lighting && (fvf & 0x10) && nrLitDir(toLight)) {
        memcpy(c->tdL, toLight, sizeof(toLight));
        kind |= D8TD_LIT;
    }
    if (g_d8.tdInstance)
        kind |= D8TD_INST;
    if (g_modern.materials && g_d8.offTarget)   /* (a reflection pass: no relief there, for its cost) */
        return;
    if (g_modern.materials) {       /* (native renderer: the strengths from the texture's material, nrdepthfx.h) */
        const D8TEXTURE *t = nrD8Of(p->tex[st]);
        const float *m = t->mat;
        int still = !(kind & (D8TD_INST | D8TD_LIT));
        if (m[9] == 0.0f)
            return;
        if (g_modern.normalMaps)
            c->tdP[0] = ((kind & D8TD_TYRE) ? g_modern.tyreNormalStrength : (kind & D8TD_LIT) ? 0.5f * g_modern.normalStrength
                                                                                   : g_modern.normalStrength) * m[0];
        if (g_modern.specular)
            c->tdP[2] = g_modern.specularStrength;
        if (g_modern.parallax && still && m[1] > 0.0f)
            c->tdP[3] = m[1] * (g_modern.parallaxScale / 0.02f);
        if (c->tdP[0] <= 0.0f && c->tdP[2] <= 0.0f && c->tdP[3] <= 0.0f &&
            !(g_modern.detailLayers && still && m[4] > 0.0f && m[5] > 0.0f) && !(g_modern.wetness && dfxWetness() > 0.0f))
            return;
        c->tdCtl[0] = 1;
        c->tdCtl[1] = (unsigned)st;
        c->tdCtl[2] = lm;
        c->tdCtl[3] = kind;
        c->tdQ[0] = 16.0f;
        c->tdQ[1] = 10.0f;
        c->tdQ[2] = 20.0f;          /* (parallax gone at 20 m) */
        {
            static int dbg = -1;
            if (dbg < 0) {
                char e[16];
                dbg = platGetEnv("RCCARSRE_TDDEBUG", e, sizeof(e)) ? atoi(e) : 0;
            }
            c->tdQ[3] = (float)dbg;
        }
        return;
    }
    if (g_modern.normalMaps)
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
    c->tdQ[0] = 16.0f;              /* the detail noise: 16 cells per metre */
    c->tdQ[1] = 10.0f;              /* ... gone at 10 m */
    c->tdQ[2] = 15.0f;              /* parallax gone at 15 m */
    {                               /* test aid RCCARSRE_TDDEBUG (d3d8emu.c) */
        static int dbg = -1;
        if (dbg < 0) {
            char e[16];
            dbg = platGetEnv("RCCARSRE_TDDEBUG", e, sizeof(e)) ? atoi(e) : 0;
        }
        c->tdQ[3] = (float)dbg;
    }
}

/* d3d8emu.c emConstants on the native pass */
static void emConstants(const NRPASS *p, NRFXC *c)
{
    int s;
    memset(c->emCtl, 0, sizeof(c->emCtl));
    memset(c->emP, 0, sizeof(c->emP));
    if (!g_d8.nightOn || s_nightUnlit || g_d8.offTarget || !ownColour(p))
        return;
    for (s = 0; s < D8_STAGES && p->st[s].cop != NRTOP_DISABLE; s++) {
        const D8TEXTURE *t = nrD8Of(p->tex[s]);
        if (!t || t->cube || p->st[s].gen)
            continue;
        if (t->emit) {
            c->emCtl[0] = 1;
            c->emCtl[1] = (unsigned)s;
            c->emP[0] = 1.0f;
            c->emP[1] = s_emitBrake;
            c->emP[2] = s_emitBoost;
        }
        break;
    }
}

/* (Snow3D: snow surface 4, a road car's: its matrix) */
static const float *s_snowOf;
void nrSnowOf(const float *matrix) { s_snowOf = matrix; }

/* d3d8emu.c snConstants on the native pass */
static void snConstants(const NRPASS *p, NRFXC *c)
{
    float v[16];
    int j;
    memset(c->snCtl, 0, sizeof(c->snCtl));
    memset(c->snP, 0, sizeof(c->snP));
    memset(c->snE, 0, sizeof(c->snE));
    memset(c->snQ, 0, sizeof(c->snQ) + sizeof(c->snR));
    if (!(g_d8.snowCover > 0.0f) || !g_d8.snowSurface || g_d8.offTarget ||
        (!ownColour(p) && !groundLayer(p) && g_nrGroundLayer != 5))
        return;
    if (g_d8.snowSurface == 4 && (p->alphaOn || !s_snowOf))     /* (a road car's glass and shadow) */
        return;
    c->snCtl[0] = 1;
    if (g_d8.snowSurface == 4) {
        const float *m = s_snowOf;
        c->snCtl[0] = 2;
        for (j = 0; j < 3; j++)
            c->snQ[j] = m[j], c->snR[j] = m[8 + j];
        c->snQ[3] = -(m[12] * m[0] + m[13] * m[1] + m[14] * m[2]);
        c->snR[3] = -(m[12] * m[8] + m[13] * m[9] + m[14] * m[10]);
    }
    c->snCtl[1] = g_d8.snowSurface == 2;
    c->snCtl[2] = g_d8.snowSurface == 3 || (g_d8.snowSurface == 1 && p->alphaOn);
    c->snP[0] = g_d8.snowCover;     /* (the ice: nfieldhlsl.h iceSnow) */
    c->snP[1] = 0.45f;
    c->snP[2] = 3.2f;
    c->snP[3] = 1.0f;
    nrGetCamera(v, NULL);           /* the eye: -T R^T of the view matrix (row vectors) */
    for (j = 0; j < 3; j++)
        c->snE[j] = -(v[12] * v[j * 4] + v[13] * v[j * 4 + 1] + v[14] * v[j * 4 + 2]);
    /* snE.w: 1 + the stage of the surface's own picture, 0 not known (light maps are marked only with a depth option on) */
    for (j = 0; g_d8.tdOn && j < D8_STAGES && p->st[j].cop != NRTOP_DISABLE; j++) {
        const D8TEXTURE *t = nrD8Of(p->tex[j]);
        if (!t || t->cube || p->st[j].gen || (t->tdFlags & D8TD_LIGHTMAP) ||
            ((p->st[j].ca1 & 0xf) != 2 && ((p->st[j].ca2 & 0xf) != 2 || p->st[j].cop <= 2)))
            continue;
        c->snE[3] = (float)(j + 1);
        if (g_d8.snowSurface == 1 && ((unsigned)t->mat[7] & (MATF_DEPTH | MATF_FOLIAGE)) == MATF_DEPTH)
            c->snCtl[2] = 0;        /* (a rock with holes in its picture is no foliage) */
        break;
    }
}

void nrfFxConstants(const NRPASS *p, unsigned fvf, NRFXC *c)
{
    tdConstants(p, fvf, c);
    emConstants(p, c);
    snConstants(p, c);
    c->snCtl[3] = g_d8.offTarget ? 0u : (unsigned)g_nrGroundLayer;
}

/* ---- VR: not in native renderer (d8Init switched it off) ---- */

int d8VrWorld(void)
{
    return 0;
}

int d8VrEyeBegin(int eye, int w, int h)
{
    (void)eye, (void)w, (void)h;
    return 0;
}

void d8VrEyeEnd(int eye)
{
    (void)eye;
}
