/* The Direct3D 11 backend of the Direct3D 8 device emulation (new code; d3d8emu.c is the front end, d8be.h the
 * interface: this file was d3d8emu.c until the Vulkan backend came, 2026-11-16, and its output is unchanged).
 * - the front end keeps the render states, texture stage states and stages with their Direct3D 8 values and makes
 *   the blend, depth, rasterizer and sampler descriptions from them; the objects are made here on demand and cached;
 * - one fixed-function pixel shader evaluates up to 4 texture stages from those states (ops, arguments, texture
 *   coordinate index, texture factor), then the alpha test;
 * - pre-transformed vertices: (x + 0.5, y + 0.5) in pixels keeps Direct3D 8's pixel centres, and position * (1 / rhw)
 *   keeps the perspective of the driver's own projection; fans become triangle lists;
 * - modern anti-aliasing (RcCarsRe.ini AntiAlias): msaa2 / msaa4 draw into a multisampled scene target resolved into
 *   the back buffer before Present, fxaa draws into a scene texture that an FXAA pass (the public FXAA 2 algorithm)
 *   copies into the back buffer; off draws into the back buffer as the original did;
 * - the modern shadow map (RcCarsRe.ini Shadows=realtime, src\modern\rtshadow.c): d8ShadowBegin .. d8ShadowEnd draw
 *   the casters depth only into the layers of a D32 texture array from the light (a layer per cascade,
 *   d8ShadowLayer); while d8ShadowReceive is on, the pixel shader picks the finest cascade that holds the pixel,
 *   blends into the next one near that cascade's edge and multiplies the final stage colour by the shadow factor
 *   (16 compared taps on a disc of a fixed radius in metres, a receiver plane depth bias; on a lightmapped face no
 *   darker than the light map's own shade). Off (always, in the other Shadows modes) the shader's result is
 *   unchanged;
 * - the 3D path's texture coordinates as Direct3D 8's fixed-function pipeline makes them, per stage in the vertex
 *   shader: the set of TEXCOORDINDEX, or (its high word) the camera space normal, position or reflection vector
 *   (D3DRS_LOCALVIEWER: the eye vector from the vertex, else (0, 0, 1); D3DRS_NORMALIZENORMALS), then the stage's
 *   texture matrix when TEXTURETRANSFORMFLAGS has a count (a 2D set as (u, v, 1, 0), 3D as (x, y, z, 1)); the
 *   pixel shader samples a stage's cube texture with its x, y, z (the cars' and the sea's environment map,
 *   drv3d.c). Not emulated: the projected flag (D3DTTFF_PROJECTED, never set by the driver);
 * - the modern reflections (RcCarsRe.ini Reflections=realtime / WaterFx, src\modern\reflect.c; not in the original):
 *   render targets of their own (a mipmapped cube with a depth buffer, a 2D texture with one) that the following
 *   draws go into (d8TargetBegin .. d8TargetEnd; the pre-transformed 2D path is off meanwhile), the triangles' winding
 *   flipped for the mirrored passes (d8FlipWinding), a world space clip plane in the vertex shader (d8SetClipPlane,
 *   SV_ClipDistance0), and the water's own pass: the frame's colour and depth copied before the sea is drawn
 *   (d8WaterCapture), then pswater (d8WaterBegin .. d8WaterEnd) over the original's sea: fresnel, the planar
 *   reflection, the refracted ground by the water's depth and a soft shore line, blended (ONE, SRCALPHA) so that the
 *   sea already drawn stays the base layer;
 * - Direct3D 8's fixed-function fog (D3DRS_FOGENABLE, FOGCOLOR, FOGTABLEMODE / FOGVERTEXMODE LINEAR / EXP / EXP2,
 *   FOGSTART / FOGEND / FOGDENSITY, RANGEFOGENABLE): table (pixel) fog from the pixel's eye-space depth w when the
 *   projection is w-friendly (its _34 not 0; else the depth buffer's z), vertex fog from the vertex's camera space z
 *   (or its distance with RANGEFOGENABLE) in the 3D path; the pre-transformed vertices' w is 1 / rhw. The colour is
 *   f x colour + (1 - f) x FOGCOLOR after the texture stages (and after the modern shadow), the alpha unchanged,
 *   before the blend, as Direct3D 8 does. The driver (drv.c 0x461970) uses EXP table fog.
 * - ShadowSelf (modern, d8ShadowInstance): the receivers that are instances get their own depth bias and filter
 *   radius, a normal offset when they have vertex normals, and their tint as the baked light (see psmain).
 * - the experimental point lights (modern, RcCarsRe.ini PointLights=1, src\modern\ptlight.c): a second pixel shader
 *   compiled with PLIGHT (the vertex shaders then also pass the world normal and the eye vector) multiplies the
 *   colour after the stages and the shadow by 1 + gain x the sum of the mask's lights (colour x a smooth falloff to
 *   0 at the range x max(N.L, wrap); N the vertex normal, else the face's from the world position's derivatives)
 *   and adds an emissive colour, before the fog. PointLights=0: nothing of it is compiled, made or bound.
 * - VR (RcCarsRe.ini Vr=1 or -vr, src\modern\vr.c; not in the original): the device on the runtime's adapter; in a
 *   frame with the race in stereo the frame's target is swapped (d8VrEyeBegin .. d8VrEyeEnd) for an eye's own colour
 *   and depth target of the runtime's eye size (the frame's samples), whose picture is resolved and copied into the
 *   runtime's swapchain image (psvr, a soft dark edge with VrFov < 100); everything else of the frame (the HUD, the
 *   race widgets) goes into a transparent HUD target of the game's resolution whose alpha keeps the coverage
 *   (premultiplied: the HUD phase's blend states), shown as the runtime's quad layer and over the left eye's picture
 *   on the desktop (the mirror). Frames without the stereo scene (menus, the pause menu, the results) are drawn as
 *   always and copied into the quad (the virtual screen). The water's and SSAO's copies follow the target's size.
 *   Vr=0: none of it runs (s_vrOn 0), the device, the targets and the shaders are the same as before.
 * - texture depth (modern, RcCarsRe.ini [Surfaces] NormalMaps / DetailTexture / Specular / Parallax,
 *   src\modern\texdepth.c): while an option is on, the main vertex / pixel shaders are compiled with TDEPTH (the
 *   world normal and the eye vector passed as for the point lights; the State constants' td* rows); a draw whose
 *   front end constants say so (tdCtl) gets its stage's depth map in t17 with that stage's sampler in s6. All off:
 *   nothing of it is compiled or bound. */
#define COBJMACROS
#include <d3d11.h>
#include <dxgi1_5.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "modern.h"
#include "d8be.h"
#include "vr.h"
#include "devmode.h"

typedef struct D11TEX {             /* a texture: D8TEXTURE (cube, width, height) first */
    D8TEXTURE b;
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *srv;  /* a cube texture: TextureCube, t5 + stage */
    /* a render target (the modern reflections): a view per face, its own depth */
    ID3D11RenderTargetView *rtv[6];
    ID3D11Texture2D *depth;
    ID3D11DepthStencilView *dsv;
} D11TEX;
#define TX(t) ((D11TEX *)(t))

typedef struct D11BUF {             /* a vertex / index buffer: D8BUFFER (the shadow copy, the dirty range) first */
    D8BUFFER b;
    ID3D11Buffer *buf;
} D11BUF;
#define BF(b) ((D11BUF *)(b))

/* the front end's state (d8be.h g_d8) under the names this code had */
#define s_rs g_d8.rs
#define s_tss g_d8.tss
#define s_stageTex g_d8.stageTex
#define s_dirty g_d8.dirty
#define s_cbData g_d8.cb
#define s_xf g_d8.xf
#define s_xfDirty g_d8.xfDirty
#define s_vp g_d8.vp
#define s_curFvf g_d8.curFvf
#define s_stream g_d8.stream
#define s_indices g_d8.indices
#define s_streamStride g_d8.streamStride
#define s_baseVertex g_d8.baseVertex
#define s_width g_d8.width
#define s_height g_d8.height
#define s_vsync g_d8.vsync
#define s_ghostMode g_d8.ghostMode
#define s_ghostAlpha g_d8.ghostAlpha
#define s_stMode g_d8.stMode
#define s_cutMark g_d8.cutMark
#define s_cutMarked g_d8.cutMarked
#define s_flip g_d8.flip
#define s_offTarget g_d8.offTarget
#define s_shPass g_d8.shPass
#define s_aoPhase g_d8.aoPhase
#define s_vrPhase g_d8.vrPhase
#define s_waterOn g_d8.waterOn
#define s_samples g_d8.samples
#define s_shCbData g_d8.shc
#define s_plDraw g_d8.plDraw
#define s_presentN g_d8.presentN

typedef struct VSFVF {              /* a vertex shader and input layout per FVF */
    unsigned fvf;
    ID3D11VertexShader *vs;
    ID3D11InputLayout *layout;
} VSFVF;

#define VB_VERTS 0x10000
#define CACHE 64
#define FVF_CACHE 32

static ID3D11Device *s_dev;
static ID3D11DeviceContext *s_ctx;
static IDXGISwapChain *s_swap;
static ID3D11RenderTargetView *s_rtv;       /* what the game draws into: the back buffer or the scene target */
static ID3D11DepthStencilView *s_dsv;
static ID3D11Texture2D *s_depth;
static ID3D11RenderTargetView *s_backRtv;   /* anti-aliasing: the back buffer */
static ID3D11Texture2D *s_scene;            /* the scene target (multisampled for msaa) */
static ID3D11ShaderResourceView *s_sceneSrv;    /* fxaa: the scene as a texture */
static ID3D11VertexShader *s_fxaaVs;
static ID3D11PixelShader *s_fxaaPs;
static ID3D11SamplerState *s_fxaaSampler;
static ID3D11Buffer *s_fxaaCb;
static int s_fxaa;
static ID3D11VertexShader *s_vs;
static ID3D11PixelShader *s_ps;
static ID3D11PixelShader *s_psPl;   /* PointLights=1: psmain with PLIGHT (NULL otherwise) */
static ID3D11PixelShader *s_psSh, *s_psPlSh;    /* (modern) the same with the shadow's array compare (SH_ARRAY,
                                                 * ps_4_1), made at the start on a 10_1 device whatever Shadows says,
                                                 * so Shadows=realtime can be switched on at runtime (Lua rc.graphics);
                                                 * curPs takes them while g_modern.shadows is realtime */
static int s_plOn;                  /* s_psPl is the bound pixel shader */
static ID3D11InputLayout *s_layout;
static ID3D11Buffer *s_vb, *s_cb, *s_cbx;
static int s_vbPos;

/* the 3D path */
static VSFVF s_fvf[FVF_CACHE];
static const VSFVF *s_bound;        /* what the input assembler has: NULL the pre-transformed 2D vertices */
static int s_bound2d;
static ID3D11Buffer *s_fanIb;       /* 0, i, i + 1: triangle fans from buffers */
#define FAN_MAX 0x1000

/* state object caches */
static struct { unsigned key; ID3D11BlendState *obj; } s_blend[CACHE];
static struct { unsigned key; ID3D11DepthStencilState *obj; } s_depthSt[CACHE];
static struct { unsigned key; ID3D11RasterizerState *obj; } s_raster[CACHE];
static struct { unsigned key; ID3D11SamplerState *obj; } s_sampler[CACHE];

/* the modern shadow map (RcCarsRe.ini Shadows=realtime; not in the original): a depth texture the casters are
 * drawn into from the light (d8ShadowBegin .. d8ShadowEnd), then compared in the pixel shader of the draws that
 * receive (d8ShadowReceive) */
#define SH_LAYERS 6                 /* 4 cascades + 2 head lamps (2026-12-04) */
static ID3D11Texture2D *s_shTex;
/* the extra depth maps (half the side, a layer per cascade): [0] ShadowCasters=all, the level (t15): it only masks
 * the dynamic casters' shadows where the level stands between the light and the receiver; [1] the characters
 * (people, animals, guards ..; t16): every receiver but a character takes their shadow, so a character never
 * shadows itself */
static ID3D11Texture2D *s_shsTex[2];
static ID3D11ShaderResourceView *s_shsSrv[2];
static ID3D11DepthStencilView *s_shsDsv[2][SH_LAYERS];
static int s_shsSize[2];
static ID3D11DepthStencilView *s_shDsv[SH_LAYERS];     /* a depth view per layer (cascade) */
static ID3D11ShaderResourceView *s_shSrv;
static ID3D11SamplerState *s_shSampler;
static ID3D11RasterizerState *s_shRaster;
static ID3D11DepthStencilState *s_shDepth;
static ID3D11Buffer *s_shCb;                    /* b2 of the pixel shader: D8SHADOWCASCADES */
static int s_shSize, s_shLayers, s_shLayer = -1;
static int s_shArrayCmp;    /* the pixel shader compares in the array (ps_4_1: Shadows=realtime, level 10_1 up) */
static float s_shSavedView[16], s_shSavedProj[16];

/* the modern reflections (not in the original): the target drawn into instead of the frame's, the frame's views
 * kept meanwhile; the water pass's shader, states and the frame's copies */
static ID3D11RenderTargetView *s_mainRtv;
static ID3D11DepthStencilView *s_mainDsv;
static int s_mainCutMarked;
static ID3D11PixelShader *s_wPs;
static ID3D11BlendState *s_wBlend;
static ID3D11DepthStencilState *s_wDepthSt;
static ID3D11SamplerState *s_wSampler;
static ID3D11Buffer *s_wCb;
static ID3D11Texture2D *s_wColor, *s_wDepth;
static ID3D11ShaderResourceView *s_wColorSrv, *s_wDepthSrv;
static int s_wState;                /* 0 not made yet, 1 ready, -1 failed */
static void ssaoRelease(void);
static void clrRelease(void);
static int s_wW, s_wH, s_aoW, s_aoH;    /* the size the water's / SSAO's copies were made for */
/* VR (src\modern\vr.c): a session exists; this frame draws the race per eye; the target now (g_d8.vrPhase): 0 the
 * frame's own, 1 an eye's, 2 the HUD's; the frame's clear colour (the eyes' background) */
static int s_vrOn, s_vrWorld;
static unsigned s_vrClear = 0xff000000u;
static int s_vrEyesDone;            /* the eyes drawn into the runtime's images this frame (bits) */
typedef struct VRTARGET VRTARGET;
static void vrUse(VRTARGET *t);
static void vrRelease(void);
static IDXGIAdapter *vrAdapter(const LUID *luid);
static void d11TargetEnd(void);
static void d11ReleaseTexture(D8TEXTURE *t);

static const char s_shader[] =
    "cbuffer State : register(b0) {\n"
    "  float4 screen; uint4 colorOp, colorArg1, colorArg2, alphaOp, alphaArg1, alphaArg2, texIndex, hasTex;\n"
    "  float4 tfactor; uint4 alphaTest; uint4 shadowCtl; float4 shadowParam; uint4 texGen, texXform, texCtl;\n"
    "  float4 fogColor, fogParam; uint4 fogCtl, shInst; float4 shInstP; uint4 aoCtl; float4 aoP;\n"
    "  uint4 tdCtl; float4 tdP, tdL, tdQ;\n"     /* (TDEPTH's; declared always: emCtl comes after them) */
    "  uint4 emCtl; float4 emP;\n"                 /* the emissive texture (PLIGHT) */
    "  uint4 snCtl; float4 snP, snE;\n"                 /* modern Snow: the level's surfaces under snow */
    "};\n"
    "Texture2D t0 : register(t0); Texture2D t1 : register(t1); Texture2D t2 : register(t2);\n"
    "Texture2D t3 : register(t3); Texture2DArray shadowMap : register(t4); Texture2DArray staticMap : register(t15);\n"
    "Texture2DArray charMap : register(t16);\n"
    "TextureCube c0 : register(t5); TextureCube c1 : register(t6); TextureCube c2 : register(t7);\n"
    "TextureCube c3 : register(t8);\n"
    "SamplerState s0 : register(s0); SamplerState s1 : register(s1); SamplerState s2 : register(s2);\n"
    "SamplerState s3 : register(s3); SamplerComparisonState shadowSmp : register(s4);\n"
    /* the shadow cascades (D8SHADOWCASCADES): per cascade the centre's light space x, y, 1 / the side, the light
     * space z of depth 0; the compare's bias (depth units), the filter's radius (uv), the selection margin (uv);
     * the cascades, 1 / the depth range, the blend band (uv), the receiver plane's slope limit */
    "cbuffer Shadow : register(b2) { float4 shCasc[4]; float4 shCascB[4]; float4 shMisc; float4 shEye; float4 shStat; };\n"
    /* the experimental point lights (PLIGHT only): the view's lights (position, range; colour x gain x flicker; the
     * wrap), the draw's (on, the view's count, the mask; the gain; the emissive colour) */
    "#ifdef PLIGHT\n"
    "cbuffer PLights : register(b4) { float4 plPos[32]; float4 plCol[32]; float4 plView; float4 plDir[32];\n"
    "  float4 plShM[8]; float4 plShL; };\n"
    "cbuffer PLDraw : register(b5) { uint4 plCtl; float4 plDraw; float4 plEmis; float4 plAmb; };\n"
    "Texture2D emMap : register(t18); SamplerState emSmp : register(s7);\n"
    /* (modern Night, 2026-12-04) a head lamp's shadow: the lit share (0 .. 1) of world point wp (normal n) in lamp
     * shadow s - its layer plShL.x + s of the shadow map, 3 x 3 compared taps; outside its frustum: lit */
    "float lampShadow(uint s, float3 wp, float3 n, float dist) {\n"
    "#ifdef SH_ARRAY\n"
    "  float4 p = float4(wp + n * (0.004 + 0.002 * dist), 1);\n"
    "  float4 c = float4(dot(p, plShM[s * 4]), dot(p, plShM[s * 4 + 1]), dot(p, plShM[s * 4 + 2]), dot(p, plShM[s * 4 + 3]));\n"
    "  if (c.w <= 1e-4) return 1;\n"
    "  float3 q = c.xyz / c.w;\n"
    "  if (abs(q.x) >= 1 || abs(q.y) >= 1 || q.z <= 0 || q.z >= 1) return 1;\n"
    "  float2 uv = float2(0.5 + 0.5 * q.x, 0.5 - 0.5 * q.y); float lit = 0, z = q.z - plShL.z;\n"
    "  [unroll] for (int y = -1; y <= 1; y++) [unroll] for (int x = -1; x <= 1; x++)\n"
    "    lit += shadowMap.SampleCmpLevelZero(shadowSmp, float3(uv + float2(x, y) * plShL.y * 1.5, plShL.x + s), z);\n"
    "  return lit / 9.0;\n"
    "#else\n"
    "  return 1;\n"
    "#endif\n"
    "}\n"
    "#endif\n"
    "struct VSIn { float4 pos : POSITION; float4 col : COLOR; float2 uv0 : TEXCOORD0; float2 uv1 : TEXCOORD1; };\n"
    /* tc0 .. tc3: the coordinates of stages 0 .. 3 */
    /* wpos: the world position (the water pass); clip: the modern reflections' clip plane */
    /* aux: the normal in the shadow map's light axes (0: none), the vertex fog factor */
    "struct PSIn { float4 pos : SV_Position; float4 col : COLOR; float4 tc0 : TEXCOORD0; float4 tc1 : TEXCOORD1;\n"
    "              float4 tc2 : TEXCOORD2; float4 tc3 : TEXCOORD3; float4 spos : TEXCOORD4; float4 wpos : TEXCOORD5;\n"
    "              float4 aux : TEXCOORD6; float clip : SV_ClipDistance0;\n"
    /* PLIGHT, TDEPTH: the world normal (0: none), the eye minus the world position */
    "#if defined(PLIGHT) || defined(TDEPTH)\n"
    "  float3 wn : TEXCOORD7; float3 wv : TEXCOORD8;\n"
    "#endif\n"
    "};\n"
    "float4 tc2d(uint ti, float2 a, float2 b) { return ti == 0 ? float4(a, 0, 0) : ti == 1 ? float4(b, 0, 0) : 0; }\n"
    /* Direct3D 8's fog factor of a depth: 1 EXP, 2 EXP2, 3 LINEAR (FOGSTART .. FOGEND) */
    "float fogFactor(uint m, float d) {\n"
    "  float f = 1, t = d * fogParam.z;\n"
    "  if (m == 1) f = exp(-t); else if (m == 2) f = exp(-t * t);\n"
    "  else if (m == 3) f = fogParam.y > fogParam.x ? (fogParam.y - d) / (fogParam.y - fogParam.x) : (d < fogParam.y ? 1 : 0);\n"
    "  return saturate(f);\n"
    "}\n"
    "PSIn vsmain(VSIn i) {\n"
    "  PSIn o; float w = 1.0 / i.pos.w;\n"
    "  o.pos = float4(((i.pos.x + 0.5 - screen.z) * screen.x - 1.0) * w, (1.0 - (i.pos.y + 0.5 - screen.w) * screen.y) * w,\n"
    "                 i.pos.z * w, w);\n"
    "  o.col = i.col.zyxw; o.spos = 0; o.wpos = 0; o.aux = float4(0, 0, 0, 1); o.clip = 1;\n"
    "  o.tc0 = tc2d(texIndex[0], i.uv0, i.uv1); o.tc1 = tc2d(texIndex[1], i.uv0, i.uv1);\n"
    "  o.tc2 = tc2d(texIndex[2], i.uv0, i.uv1); o.tc3 = tc2d(texIndex[3], i.uv0, i.uv1);\n"
    "#if defined(PLIGHT) || defined(TDEPTH)\n"
    "  o.wn = 0; o.wv = 0;\n"
    "#endif\n"
    "  return o;\n"
    "}\n"
    "#ifdef VS3D\n"
    "cbuffer Xform : register(b1) {\n"
    "  row_major float4x4 world, view, proj;\n"
    "  float4 matDiffuse, matAmbient, matEmissive, ambient; uint4 light, light2;\n"
    "  float4 lDiffuse[8], lAmbient[8], lPos[8], lDir[8], lAtt[8], lSpot[8];\n"
    "  row_major float4x4 shadowVP; row_major float4x4 texM[4]; row_major float4x4 normalWV; float4 clipPlane;\n"
    "};\n"
    "struct V3In { float3 pos : POSITION;\n"
    "#if HAS_NORMAL\n"
    "  float3 nrm : NORMAL;\n"
    "#endif\n"
    "#if HAS_DIFFUSE\n"
    "  float4 col : COLOR0;\n"
    "#endif\n"
    "#if NTEX > 0\n"
    "  TEX0T t0 : TEXCOORD0;\n"
    "#endif\n"
    "#if NTEX > 1\n"
    "  TEX1T t1 : TEXCOORD1;\n"
    "#endif\n"
    "#if NTEX > 2\n"
    "  TEX2T t2 : TEXCOORD2;\n"
    "#endif\n"
    "#if NTEX > 3\n"
    "  TEX3T t3 : TEXCOORD3;\n"
    "#endif\n"
    "};\n"
    /* a set as the texture transform takes it: the missing coordinates as Direct3D 8 fills them */
    "float4 tcOf(float v) { return float4(v, 1, 0, 0); }\n"
    "float4 tcOf(float2 v) { return float4(v, 1, 0); }\n"
    "float4 tcOf(float3 v) { return float4(v, 1); }\n"
    "float4 tcOf(float4 v) { return v; }\n"
    "PSIn vs3d(V3In i) {\n"
    "  PSIn o; float4 wp = mul(float4(i.pos, 1), world);\n"
    "  o.pos = mul(mul(wp, view), proj);\n"
    "  float4 vc = 1;\n"
    "#if HAS_DIFFUSE\n"
    "  vc = i.col.zyxw;\n"
    "#endif\n"
    /* Direct3D 8's vertex lighting (the car light 0x507950: AMBIENT, one directional light), in camera space as
     * Direct3D does it: the normal through the inverse transpose of world x view, not renormalised unless
     * NORMALIZENORMALS; the lights' directions / positions turned into camera space; colour = emissive + ambient
     * material x (AMBIENT + the lights' ambient) + diffuse source x sum(light diffuse x max(N.L, 0) x attenuation),
     * clamped, alpha the diffuse source's. ratio: the share of the light that is not directional (the modern
     * ShadowSelf rule of a lit car, spos.w) */
    "  float3 ep = mul(wp, view).xyz; float ratio = 1;\n"
    "  if (light.x) {\n"
    "    float3 n = 0;\n"
    "#if HAS_NORMAL\n"
    "    n = mul(i.nrm, (float3x3)normalWV);\n"
    "    if (texCtl.y) n = normalize(n);\n"
    "#endif\n"
    "    float4 md = light.z ? vc : matDiffuse, ma = light.w ? vc : matAmbient, me = light2.x ? vc : matEmissive;\n"
    "    float3 dif = 0, amb = ambient.rgb;\n"
    "    for (uint k = 0; k < light.y; k++) {\n"
    "      float3 ld = mul(lDir[k].xyz, (float3x3)view), L = ld; float att = 1;\n"
    "      if (lDir[k].w != 3) {\n"
    "        float3 d = mul(float4(lPos[k].xyz, 1), view).xyz - ep; float dist = length(d); L = d / max(dist, 1e-6);\n"
    "        att = dist > lPos[k].w ? 0 : 1 / max(lAtt[k].x + lAtt[k].y * dist + lAtt[k].z * dist * dist, 1e-6);\n"
    "        if (lDir[k].w == 2) {\n"
    "          float rho = dot(-L, -ld);\n"
    "          att *= rho > lSpot[k].x ? 1 : rho <= lSpot[k].y ? 0 :\n"
    "                 pow(saturate((rho - lSpot[k].y) / max(lSpot[k].x - lSpot[k].y, 1e-6)), lAtt[k].w);\n"
    "        }\n"
    "      }\n"
    "      dif += lDiffuse[k].rgb * max(dot(n, L), 0) * att; amb += lAmbient[k].rgb * att;\n"
    "    }\n"
    "    float3 ac = me.rgb + ma.rgb * amb, tot = ac + md.rgb * dif;\n"
    "    vc = float4(saturate(tot), md.a);\n"
    "    ratio = saturate(dot(ac, 1) / max(dot(tot, 1), 1e-4));\n"
    "  }\n"
    "  o.col = vc; o.spos = float4(mul(wp, shadowVP).xyz, ratio); o.wpos = wp; o.clip = dot(wp, clipPlane);\n"
    "  float4 sets[4] = { float4(0, 0, 0, 0), float4(0, 0, 0, 0), float4(0, 0, 0, 0), float4(0, 0, 0, 0) };\n"
    "#if NTEX > 0\n"
    "  sets[0] = tcOf(i.t0);\n"
    "#endif\n"
    "#if NTEX > 1\n"
    "  sets[1] = tcOf(i.t1);\n"
    "#endif\n"
    "#if NTEX > 2\n"
    "  sets[2] = tcOf(i.t2);\n"
    "#endif\n"
    "#if NTEX > 3\n"
    "  sets[3] = tcOf(i.t3);\n"
    "#endif\n"
    /* the generated coordinates (D3DTSS_TCI_*): the camera space normal (no renormalisation unless
     * NORMALIZENORMALS), position and reflection vector (the eye vector from the vertex with LOCALVIEWER, else
     * (0, 0, 1)) */
    "  float3 en = 0;\n"
    "#if HAS_NORMAL\n"
    "  en = mul(i.nrm, (float3x3)normalWV);\n"
    "  if (texCtl.y) en = normalize(en);\n"
    "#endif\n"
    "  float3 ev = texCtl.x ? normalize(ep) : float3(0, 0, 1);\n"
    /* the normal in the shadow map's light axes (ShadowSelf), the vertex fog (FOGTABLEMODE NONE, FOGVERTEXMODE set):
     * the camera space z, or the distance with RANGEFOGENABLE */
    "  float3 sn = 0;\n"
    "#if HAS_NORMAL\n"
    "  sn = mul(mul(i.nrm, (float3x3)world), (float3x3)shadowVP);\n"
    "#endif\n"
    "  float fv = 1;\n"
    "  if (fogCtl.x && !fogCtl.y && fogCtl.z) fv = fogFactor(fogCtl.z, (fogCtl.w & 2) ? length(ep) : ep.z);\n"
    "  o.aux = float4(sn, fv);\n"
    "  float3 er = ev - 2 * dot(en, ev) * en;\n"
    "  float4 tc[4];\n"
    "  [unroll] for (uint n = 0; n < 4; n++) {\n"
    "    uint g = texGen[n];\n"
    "    float4 c = g == 1 ? float4(en, 1) : g == 2 ? float4(ep, 1) : g == 3 ? float4(er, 1) : sets[texIndex[n]];\n"
    "    if (texXform[n] & 0xff) c = mul(c, texM[n]);\n"
    "    tc[n] = c;\n"
    "  }\n"
    "  o.tc0 = tc[0]; o.tc1 = tc[1]; o.tc2 = tc[2]; o.tc3 = tc[3];\n"
    /* PLIGHT, TDEPTH: the world normal, the eye (the view's translation turned back: -R t for row vectors) - the
     * vertex */
    "#if defined(PLIGHT) || defined(TDEPTH)\n"
    "  float3 wn = 0;\n"
    "#if HAS_NORMAL\n"
    "  wn = mul(i.nrm, (float3x3)world);\n"
    "#endif\n"
    "  o.wn = wn; o.wv = -mul((float3x3)view, view[3].xyz) - wp.xyz;\n"
    "#endif\n"
    "  return o;\n"
    "}\n"
    "#endif\n"
    "float4 arg(uint a, float4 cur, float4 t, float4 d, float4 tf) {\n"
    "  uint sel = a & 7; float4 v = d;\n"
    "  if (sel == 1) v = cur; else if (sel == 2) v = t; else if (sel == 3) v = tf; else if (sel == 4) v = 0;\n"
    "  if (a & 0x10) v = 1.0 - v;\n"
    "  if (a & 0x20) v = v.aaaa;\n"
    "  return v;\n"
    "}\n"
    "float4 op(uint o, float4 a1, float4 a2, float4 cur, float4 t, float4 d, float4 tf) {\n"
    "  if (o == 2) return a1; if (o == 3) return a2; if (o == 4) return a1 * a2;\n"
    "  if (o == 5) return a1 * a2 * 2; if (o == 6) return a1 * a2 * 4; if (o == 7) return a1 + a2;\n"
    "  if (o == 8) return a1 + a2 - 0.5; if (o == 9) return (a1 + a2 - 0.5) * 2; if (o == 10) return a1 - a2;\n"
    "  if (o == 11) return a1 + a2 - a1 * a2;\n"
    "  if (o == 12) return lerp(a2, a1, d.a); if (o == 13) return lerp(a2, a1, t.a);\n"
    "  if (o == 14) return lerp(a2, a1, tf.a); if (o == 15) return a1 + a2 * (1 - t.a);\n"
    "  if (o == 16) return lerp(a2, a1, cur.a);\n"
    "  if (o == 18) return float4(a1.rgb + a1.a * a2.rgb, a1.a);\n"
    "  if (o == 19) return float4(a1.rgb * a2.rgb + a1.a, a1.a);\n"
    "  if (o == 20) return float4((1 - a1.a) * a2.rgb + a1.rgb, a1.a);\n"
    "  if (o == 21) return float4((1 - a1.rgb) * a2.rgb + a1.a, a1.a);\n"
    "  if (o == 24) return saturate(dot(a1.rgb - 0.5, a2.rgb - 0.5) * 4);\n"
    "  return a1;\n"
    "}\n"
    /* the modern shadow map (not in the original): the lit fraction of a cascade at uv: 16 compared taps (each the
     * hardware's 2 x 2 linear compare) on a Vogel disc of the cascade's radius; each tap's depth follows the
     * receiver's plane (g: its slope dz / dx, dz / dy in the light's axes) */
    "float shadowTaps(Texture2DArray shadowMap, uint c, float2 uv, float z, float2 g) {\n"
    "  float4 cc = shCasc[c]; float r = max(shCascB[c].y, shInstP.y * cc.z), lit = 0;\n"
    "  float2 gs = float2(g.x, -g.y) * (shMisc.y / cc.z);\n"
    "  [unroll] for (int t = 0; t < 16; t++) {\n"
    "    float a = t * 2.39996323, d = sqrt((t + 0.5) / 16.0) * r;\n"
    "    float2 o = float2(cos(a), sin(a)) * d;\n"
    "#ifdef SH_ARRAY\n"
    "    lit += shadowMap.SampleCmpLevelZero(shadowSmp, float3(uv + o, c), z + dot(gs, o));\n"
    "#else\n"
    "    lit += 1;\n"
    "#endif\n"
    "  }\n"
    "  return lit / 16.0;\n"
    "}\n"
    /* how far a lightmapped receiver's own light map says it is in the level's shade (1: no light map) - the level's
     * map below drops the dynamic shadow only that much (2026-11-20, beach_2's paving: the realtime sun saw the gas
     * station's roof between it and the car's shadow on sunlit paving, its baked shade being from another sun) */
    "static float g_lmShade = 1;\n"
    /* whether cascade c holds the point (its filter inside the map, its depth in range); e: how far inside (uv) */
    "bool shadowAt(uint c, float3 ls0, float3 nofs, float2 g, out float lit, out float e) {\n"
    "  float4 cc = shCasc[c]; float3 ls = ls0 + nofs * shCascB[c].w;\n"
    "  float2 uv = float2((ls.x - cc.x) * cc.z + 0.5, 0.5 - (ls.y - cc.y) * cc.z);\n"
    "  float2 m = min(uv, 1.0 - uv); float z = (ls.z - cc.w) * shMisc.y;\n"
    "  e = min(m.x, m.y) - shCascB[c].z - max(shInstP.y * cc.z - shCascB[c].y, 0); lit = 1;\n"
    "  if (e <= 0 || z <= 0 || z >= 1) return false;\n"
    "  lit = shadowTaps(shadowMap, c, uv, z - shCascB[c].x - shInstP.x * shMisc.y, g);\n"
    /* the characters' map (shStat.z: on), not for a character itself (shInst.w) */
    "#ifdef SH_ARRAY\n"
    "  if (shStat.z > 0 && !shInst.w) lit = min(lit, shadowTaps(charMap, c, uv, z - shCascB[c].x - shInstP.x * shMisc.y, g));\n"
    "#endif\n"
    /* ShadowCasters=all: the level's own map (shStat.x: its texel in uv; .y: the bias in metres, + 2 texels along
     * the receiver's slope): where the level stands between the light and the receiver, the dynamic casters' shadow
     * is dropped (the place is in the level's own shade, which its light map or light value already shows) */
    "#ifdef SH_ARRAY\n"
    "  if (shStat.x > 0 && lit < 1) {\n"
    "    float tm = shStat.x / cc.z, sb = (shStat.y + 2.0 * max(abs(g.x), abs(g.y)) * tm + shInstP.x) * shMisc.y;\n"
    "    float2 o = shStat.xx * 0.5; float zs = z - sb, s = 0;\n"
    "    s += staticMap.SampleCmpLevelZero(shadowSmp, float3(uv + float2(-o.x, -o.y), c), zs);\n"
    "    s += staticMap.SampleCmpLevelZero(shadowSmp, float3(uv + float2(o.x, -o.y), c), zs);\n"
    "    s += staticMap.SampleCmpLevelZero(shadowSmp, float3(uv + float2(-o.x, o.y), c), zs);\n"
    "    s += staticMap.SampleCmpLevelZero(shadowSmp, float3(uv + float2(o.x, o.y), c), zs);\n"
    "    lit = 1 - (1 - lit) * lerp(1, s * 0.25, g_lmShade);\n"
    "  }\n"
    "#endif\n"
    "  return true;\n"
    "}\n"
    "#define STAGE(n, T, C, S, TC) \\\n"
    "  if (alive && colorOp[n] != 1) { \\\n"
    "    float4 t = float4(0, 0, 0, 1); \\\n"
    "    if (hasTex[n] == 2) t = C.Sample(S, TC.xyz); else if (hasTex[n]) t = T.Sample(S, TC.xy); \\\n"
    "    float4 c = op(colorOp[n], arg(colorArg1[n], cur, t, d, tf), arg(colorArg2[n], cur, t, d, tf), cur, t, d, tf); \\\n"
    "    float a = cur.a; \\\n"
    "    if (alphaOp[n] != 1) a = op(alphaOp[n], arg(alphaArg1[n], cur, t, d, tf), arg(alphaArg2[n], cur, t, d, tf), cur, t, d, tf).a; \\\n"
    "    cur = saturate(float4(c.rgb, a)); \\\n"
    "  } else alive = false;\n"
    /* modern texture depth (TDEPTH, compiled only while an option is on; src\modern\texdepth.c): the depth map of
     * the stage tdCtl.y (t17, with that stage's sampler in s6: r, g the tangent normal, b the height, a the gloss),
     * the light map's stage tdCtl.z - 1; a hash value noise for the detail */
    "#ifdef TDEPTH\n"
    "Texture2D tdMap : register(t17); SamplerState tdSmp : register(s6);\n"
    /* an integer hash of the cell (2026-11-18: the float frac() chain before it gave other cells on Direct3D 11
     * and Vulkan, as each driver rounds it its own way; integer operations are exact everywhere. The old version:
     * _re\backup\2026-11-18_before_shared_detail_hash) */
    "float tdHash(float2 p) { uint n = (uint)(int)p.x * 1597334677u ^ (uint)(int)p.y * 3812015801u;\n"
    "  n = (n ^ (n >> 15)) * 0x2c1b3c6du; n = (n ^ (n >> 12)) * 0x297a2d39u; n ^= n >> 15;\n"
    "  return (float)(n >> 8) * (1.0 / 16777216.0); }\n"
    "float tdNoise(float2 p) { float2 c = floor(p), f = frac(p); f = f * f * (3 - 2 * f);\n"
    "  return lerp(lerp(tdHash(c), tdHash(c + float2(1, 0)), f.x), lerp(tdHash(c + float2(0, 1)), tdHash(c + 1), f.x), f.y); }\n"
    "#define TCI(n) tc##n\n"
    "#else\n"
    "#define TCI(n) i.tc##n\n"
    "#endif\n"
    "float4 psmain(PSIn i) : SV_Target {\n"
    "  float4 d = i.col, cur = i.col, tf = tfactor; bool alive = true; float aoW = 1;\n"
    /* TDEPTH: the frame from the screen space derivatives (no tangents in the original's vertices): the world
     * gradients of the stage's u and v on the surface (gu, gv), the normal (the vertex's, else the face's, turned to
     * the eye); then parallax occlusion (the ground only, near): the stage's coordinates (and every stage's with the
     * same ones) moved to where the view ray meets the height field, marched in 5 .. 12 steps by the view angle */
    "#ifdef TDEPTH\n"
    "  float4 tc0 = i.tc0, tc1 = i.tc1, tc2 = i.tc2, tc3 = i.tc3;\n"
    "  uint tdS = tdCtl.y, tdLs = tdCtl.z; bool tdOn = tdCtl.x != 0 && i.wpos.w > 0.5;\n"
    "  float2 tdUv = tdS == 0 ? tc0.xy : tdS == 1 ? tc1.xy : tdS == 2 ? tc2.xy : tc3.xy;\n"
    "  float2 tdLuv = tdLs == 1 ? tc0.xy : tdLs == 2 ? tc1.xy : tdLs == 3 ? tc2.xy : tc3.xy;\n"
    "  float3 tdDp1 = ddx(i.wpos.xyz), tdDp2 = ddy(i.wpos.xyz);\n"
    "  float2 tdDu1 = ddx(tdUv), tdDu2 = ddy(tdUv), tdLd1 = ddx(tdLuv), tdLd2 = ddy(tdLuv);\n"
    "  float3 tdN = float3(0, 1, 0), tdV = tdN, tdGu = 0, tdGv = 0; float tdDist = 0; float4 tdM = float4(0.5, 0.5, 1, 0);\n"
    "  [branch] if (tdOn) {\n"
    "    tdDist = length(i.wv); tdV = i.wv / max(tdDist, 1e-5);\n"
    "    float3 fn = cross(tdDp1, tdDp2); float fl = dot(fn, fn);\n"
    "    fn = fl > 1e-24 ? fn * rsqrt(fl) : tdV;\n"
    "    if (dot(fn, tdV) < 0) fn = -fn;\n"
    "    float nl = dot(i.wn, i.wn); tdN = nl > 1e-12 ? i.wn * rsqrt(nl) : fn;\n"
    "    if (dot(tdN, fn) < 0) tdN = -tdN;\n"
    "    float3 p2 = cross(tdDp2, tdN), p1 = cross(tdN, tdDp1); float det = dot(tdDp1, p2);\n"
    "    if (abs(det) > 1e-30) { tdGu = (p2 * tdDu1.x + p1 * tdDu2.x) / det; tdGv = (p2 * tdDu1.y + p1 * tdDu2.y) / det; }\n"
    "    if (tdP.w > 0 && tdDist < tdQ.z && tdN.y > 0.5) {\n"
    "      float ndv = max(dot(tdN, tdV), 0.2);\n"
    "      float2 pd = -float2(dot(tdGu, tdV), dot(tdGv, tdV)) / ndv * tdP.w * saturate((tdQ.z - tdDist) / (tdQ.z * 0.3)) *\n"
    "                  saturate((tdN.y - 0.5) * 4);\n"
    "      float n = lerp(12.0, 5.0, ndv), st = 1.0 / n, L = 0, Lp = 0;\n"
    /* (2026-12-04, a player: the wheels floated with the parallax on) the geometry's plane is the height map's
     * mean (its smallest mip), not its top: the ray enters at depth b, at ub = uv - pd b */
    "      float b = 1 - tdMap.SampleLevel(tdSmp, tdUv, 14).b; float2 ub = tdUv - pd * b;\n"
    "      float h = tdMap.SampleGrad(tdSmp, ub, tdDu1, tdDu2).b, dp = 1 - h;\n"
    "      [loop] for (int k = 0; k < 12; k++) {\n"
    "        if (L >= 1 - h || k >= (int)n) break;\n"
    "        Lp = L; dp = (1 - h) - L; L += st;\n"
    "        h = tdMap.SampleGrad(tdSmp, ub + pd * L, tdDu1, tdDu2).b;\n"
    "      }\n"
    "      float dc = (1 - h) - L, Lh = lerp(Lp, L, saturate(dp / max(dp - dc, 1e-5)));\n"
    "      float2 off = pd * (Lh - b), u0 = tdUv;\n"
    "      if (all(tc0.xy == u0)) tc0.xy += off; if (all(tc1.xy == u0)) tc1.xy += off;\n"
    "      if (all(tc2.xy == u0)) tc2.xy += off; if (all(tc3.xy == u0)) tc3.xy += off;\n"
    "      tdUv += off;\n"
    "    }\n"
    "    if (tdP.x > 0 || tdP.z > 0) tdM = tdMap.SampleGrad(tdSmp, tdUv, tdDu1, tdDu2);\n"
    "  }\n"
    "#endif\n"
    "  STAGE(0, t0, c0, s0, TCI(0)) STAGE(1, t1, c1, s1, TCI(1)) STAGE(2, t2, c2, s2, TCI(2))\n"
    "  STAGE(3, t3, c3, s3, TCI(3))\n"
    /* the modern shadow map (not in the original), worked out before texture depth's relief (TDEPTH takes
     * the lit share as its sun's reach; 2026-12-12, the user: the shadow was lost with the depth options on) and
     * applied after the alpha test below: the lit fraction from the finest cascade that holds the pixel
     * (blended into the next one over the band at its edge; the last one fades out at its edge); a shadow leaves
     * shadowParam.x of the light, on a lightmapped face at most what brings the light map's own value down to
     * that level (a pixel in a baked shadow is not darkened again) */
    "  float shK = 1, shLit = 1, shFacing = 1;\n"
    "  if (shadowCtl.x) {\n"
    "    float k = shadowParam.x;\n"
    "    if (shadowCtl.y) {\n"
    "      uint n = shadowCtl.y - 1;\n"
    "      float2 luv = n == 1 ? i.tc1.xy : n == 2 ? i.tc2.xy : i.tc3.xy;\n"
    "      float3 lm = n == 1 ? t1.Sample(s1, luv).rgb : n == 2 ? t2.Sample(s2, luv).rgb : t3.Sample(s3, luv).rgb;\n"
    "      k = min(1.0, shadowParam.x / max(dot(lm, 1.0 / 3.0), 0.001));\n"
    "      g_lmShade = saturate((0.85 - dot(lm, 1.0 / 3.0)) / max(0.85 - shadowParam.x, 0.05));\n"
    "    } else if (shInst.z) {\n"   /* a car under the car light: the shadow leaves its lit ambient share, its light
                                      * value counts as its baked light */
    "      k = min(1.0, max(i.spos.w, shadowParam.x / max(shInstP.z, 0.001)));\n"
    "    } else if (shInst.y) {\n"   /* ShadowSelf: an instance's tint (its light map value) as its baked light */
    "      k = min(1.0, shadowParam.x / max(dot(tf.rgb, 1.0 / 3.0), 0.001));\n"
    "    }\n"
    /* ShadowSelf: an instance looks the map up with its own depth bias and filter radius (both from its size: no
     * hard self-shadow of its own small, faceted parts, softer edges), with vertex normals also a filter radius and
     * a texel off its surface */
    "    float3 sn = i.aux.xyz; float snl = dot(sn, sn); bool hasN = shInst.x && snl > 1e-10;\n"
    "    sn = hasN ? sn * rsqrt(snl) : 0;\n"
    "    float3 ls = i.spos.xyz, dx = ddx(ls), dy = ddy(ls);\n"
    "    float det = dx.x * dy.y - dx.y * dy.x;\n"
    "    float2 g = abs(det) > 1e-24 ? float2(dy.y * dx.z - dx.y * dy.z, dx.x * dy.z - dy.x * dx.z) / det : 0;\n"
    "    g = clamp(g, -shMisc.w, shMisc.w);\n"
    "    float lit = 1, e = 0, lit2 = 1, e2 = 0, cov = 0; uint n = (uint)shMisc.x;\n"
    "    [loop] for (uint c = 0; c < n; c++)\n"
    "      if (shadowAt(c, ls, sn, g, lit, e)) {\n"
    "        cov = 1;\n"
    "        if (c + 1 == n) cov = saturate((e + shCascB[c].z) * 16.0);\n"
    "        else if (e < shMisc.z && shadowAt(c + 1, ls, sn, g, lit2, e2)) lit = lerp(lit2, lit, e / shMisc.z);\n"
    "        break;\n"
    "      }\n"
    /* a receiver facing away from the light takes no realtime shadow (it is in its own shade, baked or lit): the
     * face's normal from the light space position's derivatives turned to the eye (shEye), the vertex normal when
     * there is one (turned to the face's side); full shadow from N.L = 0.2 */
    "    float3 fn = cross(ddx(ls), ddy(ls)); float fl = dot(fn, fn);\n"
    "    fn = fl > 1e-24 ? fn * rsqrt(fl) : float3(0, 0, -1);\n"
    "    if (dot(fn, ls - shEye.xyz) > 0) fn = -fn;\n"
    "    float3 vn = i.aux.xyz; float vl = dot(vn, vn);\n"
    "    if (vl > 1e-10) { vn *= rsqrt(vl); fn = dot(vn, fn) < 0 ? -vn : vn; }\n"
    "    float facing = shEye.w > 0 ? saturate(-fn.z * 5.0) : 1.0;\n"
    "    lit = lerp(1.0, lit, cov * facing);\n"
    "    shK = k; shLit = lit; shFacing = facing;\n"
    "  }\n"
    /* TDEPTH after the stages: the normal map's normal (x, y times the strength) on the frame; the relief as a
     * factor about 1 (the mean brightness kept): 1 + k x (N'.L - N.L) x vis + 0.5 x (N'.y - N.y) x (1 - vis) (k 0.9,
     * 1.5 on a tyre: the dark rubber's tread shows), vis
     * the light's reach: from the light map's brightness on a light-mapped face (the baked sun), under Direct3D
     * lighting 1 - half the vertex's ambient share (spos.w), else 1; the detail noise (two octaves on the surface's
     * main plane, fading out with the distance and the pixel's size); a Blinn-Phong highlight of the gloss (power
     * 8 .. 256) where the light reaches */
    "#ifdef TDEPTH\n"
    "  [branch] if (tdOn) {\n"
    "    float3 L = tdL.xyz, Np = tdN; float sunVis = 1;\n"
    "    if (tdLs) {\n"
    "      float3 lmc = tdLs == 1 ? t0.SampleGrad(s0, tdLuv, tdLd1, tdLd2).rgb : tdLs == 2 ? t1.SampleGrad(s1, tdLuv, tdLd1, tdLd2).rgb :\n"
    "                   tdLs == 3 ? t2.SampleGrad(s2, tdLuv, tdLd1, tdLd2).rgb : t3.SampleGrad(s3, tdLuv, tdLd1, tdLd2).rgb;\n"
    "      sunVis = saturate((dot(lmc, 1.0 / 3.0) - 0.25) * 2.5);\n"
    "    }\n"
    "    if (tdP.x > 0) {\n"
    "      float2 m = tdM.rg * 2 - 1; float3 tn = float3(m * tdP.x, sqrt(saturate(1 - dot(m, m))));\n"
    "      float g2 = max(dot(tdGu, tdGu), dot(tdGv, tdGv));\n"
    "      if (g2 > 1e-20) { float s = rsqrt(g2); Np = normalize(tdGu * (s * tn.x) + tdGv * (s * tn.y) + tdN * tn.z); }\n"
    "    }\n"
    "    if ((tdCtl.w & 0x100) != 0) sunVis = 1 - 0.5 * saturate(i.spos.w);\n"
    "    sunVis *= shLit;\n"     /* (in a realtime shadow no sun relief, no highlight: the ambient relief) */
    "    float nl0 = dot(tdN, L), nl1 = dot(Np, L);\n"
    "    float rg = (tdCtl.w & 2) != 0 ? 1.5 : 0.9;\n"
    "    float r = 1 + rg * sunVis * (nl1 - nl0) + 0.5 * (1 - sunVis) * (Np.y - tdN.y);\n"
    "    cur.rgb = saturate(cur.rgb * clamp(r, 0.4, 1.8));\n"
    "    if (tdP.y > 0 && tdDist < tdQ.y) {\n"
    "      float3 an = abs(tdN);\n"
    "      float2 p = an.y >= max(an.x, an.z) ? i.wpos.xz : an.x >= an.z ? i.wpos.zy : i.wpos.xy;\n"
    "      float fp = max(length(tdDp1), length(tdDp2)) * tdQ.x * 2.7;\n"
    "      float fade = saturate((tdQ.y - tdDist) / (tdQ.y * 0.5)) * saturate(1.5 - fp);\n"
    "      float nz = tdNoise(p * tdQ.x) * 0.55 + tdNoise(p * (tdQ.x * 2.7) + 17.3) * 0.45;\n"
    "      cur.rgb = saturate(cur.rgb * (1 + tdP.y * 2 * (nz - 0.5) * fade));\n"
    "    }\n"
    "    if (tdP.z > 0) {\n"
    "      float g = tdM.a, pw = exp2(3 + 5 * g); float3 H = normalize(L + tdV);\n"
    "      float vis = sunVis * saturate(nl0 * 4 + 0.2);\n"
    "      float sp = pow(saturate(dot(Np, H)), pw) * (pw + 8) / 50.0 * g * tdP.z * vis;\n"
    "      cur.rgb = saturate(cur.rgb + sp * 0.5 * float3(1, 0.97, 0.9));\n"
    "    }\n"
    "    if (tdQ.w == 1) cur.rgb = Np * 0.5 + 0.5; else if (tdQ.w == 2) cur.rgb = r * 0.5; else if (tdQ.w == 3) cur.rgb = tdM.a;\n"
    "  }\n"
    "#endif\n"
    /* modern Snow (src\modern\snow.c): a level surface's own colour turns to snow where its face (from the world
     * position's screen derivatives, turned towards the eye) looks up: the cover snP.x, from the normal's y snP.y on
     * with the sharpness snP.z, broken up by a soft noise; the snow keeps a share of the colour's brightness (its
     * light map) */
    "  [branch] if (snCtl.x && i.wpos.w > 0.5) {\n"
    "    if (snCtl.y) { cur.rgb = lerp(cur.rgb, float3(0.74, 0.84, 0.9) * (0.75 + 0.25 * dot(cur.rgb, 1.0 / 3.0)), 0.7);\n"
    "                   cur.a = max(cur.a, 0.93); }\n"
    "    float3 sfn = cross(ddx(i.wpos.xyz), ddy(i.wpos.xyz)); float sfl = dot(sfn, sfn);\n"
    "    if (sfl > 1e-24) {\n"
    "      sfn *= rsqrt(sfl) * snP.w; if (dot(sfn, snE.xyz - i.wpos.xyz) < 0) sfn = -sfn;\n"
    "      float2 sq = i.wpos.xz * 0.7, sf = floor(sq), sw = sq - sf; sw = sw * sw * (3 - 2 * sw);\n"
    "      float4 sh = frac(sin(float4(dot(sf, float2(12.99, 78.23)), dot(sf + float2(1, 0), float2(12.99, 78.23)),\n"
    "                                  dot(sf + float2(0, 1), float2(12.99, 78.23)), dot(sf + 1, float2(12.99, 78.23)))) * 43758.55);\n"
    "      float snz = lerp(lerp(sh.x, sh.y, sw.x), lerp(sh.z, sh.w, sw.x), sw.y);\n"
    "      float sup = snCtl.z ? 0.62 + 0.38 * abs(sfn.y) : sfn.y;\n"
    "      float cov = saturate((sup - snP.y) * snP.z + (snz - 0.5) * 0.6) * snP.x;\n"
    "      float3 snow = float3(0.93, 0.95, 1.0) * saturate(0.55 + 0.8 * dot(cur.rgb, 1.0 / 3.0));\n"
    "      cur.rgb = lerp(cur.rgb, snow, cov);\n"
    "    }\n"
    "  }\n"
    "  if (alphaTest.x) {\n"
    "    float a = cur.a * 255.0, r = (float)alphaTest.z; uint f = alphaTest.y; bool keep = true;\n"
    "    if (f == 1) keep = false; else if (f == 2) keep = a < r; else if (f == 3) keep = a == r;\n"
    "    else if (f == 4) keep = a <= r; else if (f == 5) keep = a > r; else if (f == 6) keep = a != r;\n"
    "    else if (f == 7) keep = a >= r;\n"
    "    if (!keep) discard;\n"
    "  }\n"
    /* the realtime shadow (worked out above): a shadow leaves shK of the light */
    "  if (shadowCtl.x) {\n"
    "    cur.rgb *= lerp(shK, 1.0, shLit);\n"
    "    aoW *= lerp(1.0, 0.6, shLit * shFacing);\n"    /* SSAO: weaker in the sun (the ambient part) */
    "  }\n"
    /* the experimental point lights (PLIGHT; not in the original): the normal is the vertex normal, else the face's
     * from the world position's derivatives turned to the eye; each light of the draw's mask adds colour x
     * (1 - d^2 / r^2)^2 x max(N.L, wrap) to the factor 1 + gain x sum; the emissive colour on top; before the fog */
    "#ifdef PLIGHT\n"
    "  if (plCtl.x) {\n"
    "    float3 wp = i.wpos.xyz, fn = cross(ddx(wp), ddy(wp)), n = i.wn;\n"
    "    float fl = dot(fn, fn), nl = dot(n, n);\n"
    "    fn = fl > 1e-20 ? fn * rsqrt(fl) : float3(0, 1, 0);\n"
    "    if (dot(fn, i.wv) < 0) fn = -fn;\n"
    "    n = nl > 1e-12 ? n * rsqrt(nl) : fn;\n"
    "    float3 sum = 0;\n"
    "    [loop] for (uint k = 0; k < plCtl.y; k++) {\n"
    "      if (!(plCtl.z & (1u << k))) continue;\n"
    "      float3 L = plPos[k].xyz - wp; float d2 = dot(L, L), r2 = plPos[k].w * plPos[k].w;\n"
    "      if (d2 >= r2) continue;\n"
    "      float t = 1 - d2 / r2, sp = 1;\n"
    "      float3 Ln = L * rsqrt(max(d2, 1e-8));\n"
    /* (modern Night) a spot light: full inside cos(edge) .. 30 % of the way to 1, nothing outside the edge */
    "      if (dot(plDir[k].xyz, plDir[k].xyz) > 0) sp = smoothstep(plDir[k].w, lerp(plDir[k].w, 1, 0.3), dot(-Ln, plDir[k].xyz));\n"
    /* (modern Night) a head lamp with a shadow (plCol w: its index + 1) */
    "      if (plCol[k].w > 0.5 && sp > 0) sp *= lampShadow((uint)(plCol[k].w - 0.5), wp, n, sqrt(d2));\n"
    "      sum += plCol[k].rgb * (t * t * sp) * max(dot(n, Ln), plView.x);\n"
    "    }\n"
    /* (modern Night) the night's own light instead of 1 (plAmb.w), the lights over it */
    "    float3 base = plAmb.w > 0 ? plAmb.rgb : 1;\n"
    "    cur.rgb = saturate(cur.rgb * (base + plDraw.x * sum) + plEmis.rgb);\n"
    "  }\n"
    /* (modern, a night race) the stage's emissive companion (t18, its stage's sampler in s7) added after the light */
    "  [branch] if (emCtl.x) {\n"
    "    uint emS = emCtl.y;\n"
    "    float2 emUv = emS == 0 ? TCI(0).xy : emS == 1 ? TCI(1).xy : emS == 2 ? TCI(2).xy : TCI(3).xy;\n"
    "    float4 em4 = emMap.Sample(emSmp, emUv);\n"
    "    float3 em = em4.rgb;\n"
    "    float emRed = saturate((em.r - max(em.g, em.b)) * 2.0) * em4.a;\n"   /* (a tail lamp's red: emP.y braking) */
    "    float emOn = em4.a + (1.0 - em4.a) * emP.z;\n"     /* (alpha 0, a mod's _emitboost: lit only boosting) */
    "    cur.rgb = saturate(cur.rgb + em * emP.x * emOn * (1.0 + (max(emP.y, 1.0) - 1.0) * emRed));\n"
    "  }\n"
    "#endif\n"
    /* Direct3D 8's fog after the stages: table fog from the pixel's w (or z), else the vertex's factor */
    "  if (fogCtl.x) {\n"
    "    float f = i.aux.w;\n"
    "    if (fogCtl.y) f = fogFactor(fogCtl.y, (fogCtl.w & 1) ? i.pos.w : i.pos.z);\n"
    "    cur.rgb = lerp(fogColor.rgb, cur.rgb, f);\n"
    "    aoW *= f;\n"
    "  }\n"
    /* SSAO (modern): an opaque draw before the blended queue leaves its occlusion weight in the frame's alpha */
    /* the code: 128 an instance (a dynamic object), 64 light-mapped, 0 .. 63 the weight (sun, fog) */
    "  if (aoCtl.x && !aoCtl.y) cur.a = (aoP.y * 128 + aoP.x * 64 + round(saturate(aoW) * 63)) / 255.0;\n"
    "  return cur;\n"
    "}\n"
    /* the modern water pass (WaterFx; not in the original), drawn over the original's sea with the blend (ONE,
     * SRCALPHA): result = c + sea x a. The sea texture is stage 0's (its coordinates tc0), the frame's colour and
     * depth were copied before the sea (t10, t11), the planar reflection is t9 (wCol.a: valid). wEye: the eye, the
     * time; wFwd: the camera's direction; wScr: 1 / the frame's size, its size; wDep: zn, zf, the shore's fade (m of
     * depth), the light's path for the water to turn opaque (m); wCol: the shallow water's tint, the reflection;
     * wPar: F0, the reflection's strength, the ripples' strength, the distortion */
    "#ifdef WATER\n"
    "cbuffer Water : register(b3) { float4 wEye, wFwd, wScr, wDep, wCol, wPar; };\n"
    "Texture2D wRefl : register(t9); Texture2D wScene : register(t10);\n"
    "SamplerState wLin : register(s5);\n"
    "#ifdef DEPTH_MS\n"
    "Texture2DMS<float> wDepthT : register(t11);\n"
    "float sceneD(float2 px) { return wDepthT.Load(int2(px), 0); }\n"
    "#else\n"
    "Texture2D<float> wDepthT : register(t11);\n"
    "float sceneD(float2 px) { return wDepthT.Load(int3(px, 0)); }\n"
    "#endif\n"
    "float linZ(float d) { return wDep.x * wDep.y / max(wDep.y - d * (wDep.y - wDep.x), 1e-6); }\n"
    "float4 pswater(PSIn i) : SV_Target {\n"
    "  float2 px = i.pos.xy, uv = px * wScr.xy;\n"
    "  float zw = i.pos.w;\n"
    "  float3 V = i.wpos.xyz - wEye.xyz; float dist = max(length(V), 1e-4); V /= dist;\n"
    /* the normal: the waves' faces (the moving mesh) and two samples of the sea texture as ripples */
    "  float3 gn = cross(ddy(i.wpos.xyz), ddx(i.wpos.xyz)); float gl = length(gn);\n"
    "  gn = gl > 1e-12 ? gn / gl : float3(0, 1, 0); if (gn.y < 0) gn = -gn;\n"
    "  float2 t = i.tc0.xy;\n"
    "  float3 a = t0.Sample(s0, t).rgb, b = t0.Sample(s0, t * 1.37 + float2(0.31, 0.17) + wEye.w * 0.013).rgb;\n"
    "  float2 rip = float2(a.r - b.g, a.g - b.b) * wPar.z;\n"
    "  float3 n = normalize(lerp(float3(0, 1, 0), gn, 0.5) + float3(rip.x, 0, rip.y));\n"
    "  float c = saturate(dot(n, -V));\n"
    "  float F = wPar.x + (1 - wPar.x) * pow(1 - c, 5);\n"
    /* the distortion in screen space, smaller far away; the refraction keeps the straight look where the
     * distorted place has something in front of the water */
    "  float2 off = n.xz * (wPar.w / max(zw, 1.0));\n"
    "  float2 uvR = uv + off; float zR = linZ(sceneD(saturate(uvR) * wScr.zw - 0.5));\n"
    "  if (zR < zw) { uvR = uv; zR = linZ(sceneD(px)); }\n"
    "  float cosA = max(dot(V, wFwd.xyz), 0.05);\n"
    "  float L = max(zR - zw, 0) / cosA;\n"             /* the view ray's way through the water */
    "  float D = L * max(-V.y, 0.02);\n"                /* about the depth under the surface */
    "  float tr = exp(-L / wDep.w);\n"                  /* the ground seen through it */
    "  float e = saturate(D / wDep.z);\n"               /* the shore's soft line */
    "  float3 refr = wScene.Sample(wLin, saturate(uvR)).rgb * lerp(float3(1, 1, 1), wCol.rgb, saturate(L / wDep.w));\n"
    "  float3 refl = wRefl.Sample(wLin, saturate(uv + off * 1.5)).rgb;\n"
    "  float Fk = wCol.a > 0 ? saturate(F * wPar.y) : 0;\n"
    "  float al = e * (1 - tr) * (1 - Fk);\n"
    "  float3 col = refr * (1 - e) + e * (refr * tr * (1 - Fk) + refl * Fk);\n"
    "  return float4(col, al);\n"
    "}\n"
    "#endif\n";

/* the FXAA pass: a full-screen triangle, FXAA 2 (luma edges, a search along the edge direction) */
static const char s_fxaaShader[] =
    "cbuffer Fxaa : register(b0) { float4 rcpFrame; };\n"
    "Texture2D scene : register(t0); SamplerState lin : register(s0);\n"
    "struct PSIn { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "PSIn vsfxaa(uint id : SV_VertexID) {\n"
    "  PSIn o; float2 t = float2((id << 1) & 2, id & 2);\n"
    "  o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); o.uv = t; return o;\n"
    "}\n"
    "float3 tap(float2 uv) { return scene.SampleLevel(lin, uv, 0).rgb; }\n"
    "float4 psfxaa(PSIn i) : SV_Target {\n"
    "  float2 r = rcpFrame.xy, uv = i.uv;\n"
    "  float3 nw = tap(uv + float2(-1, -1) * r), ne = tap(uv + float2(1, -1) * r);\n"
    "  float3 sw = tap(uv + float2(-1, 1) * r), se = tap(uv + float2(1, 1) * r), m = tap(uv);\n"
    "  float3 L = float3(0.299, 0.587, 0.114);\n"
    "  float lnw = dot(nw, L), lne = dot(ne, L), lsw = dot(sw, L), lse = dot(se, L), lm = dot(m, L);\n"
    "  float lmin = min(lm, min(min(lnw, lne), min(lsw, lse)));\n"
    "  float lmax = max(lm, max(max(lnw, lne), max(lsw, lse)));\n"
    "  float2 dir = float2(-((lnw + lne) - (lsw + lse)), (lnw + lsw) - (lne + lse));\n"
    "  float reduce = max((lnw + lne + lsw + lse) * (0.25 / 8.0), 1.0 / 128.0);\n"
    "  float rcpMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);\n"
    "  dir = clamp(dir * rcpMin, -8.0, 8.0) * r;\n"
    "  float3 a = 0.5 * (tap(uv + dir * (1.0 / 3.0 - 0.5)) + tap(uv + dir * (2.0 / 3.0 - 0.5)));\n"
    "  float3 b = a * 0.5 + 0.25 * (tap(uv - dir * 0.5) + tap(uv + dir * 0.5));\n"
    "  float lb = dot(b, L);\n"
    "  return float4((lb < lmin || lb > lmax) ? a : b, 1);\n"
    "}\n";

/* the anti-aliasing mode of RcCarsRe.ini: the scene's samples (1, 2, 4; less when the device has not got them)
 * and the FXAA pass */
static void aaMode(void)
{
    UINT levels = 0;
    s_samples = 1;
    s_fxaa = 0;
    switch (g_modern.antiAlias) {
    case AA_FXAA:
        s_fxaa = 1;
        break;
    case AA_MSAA2:
        s_samples = 2;
        break;
    case AA_MSAA4:
        s_samples = 4;
        break;
    }
    while (s_samples > 1 && (FAILED(ID3D11Device_CheckMultisampleQualityLevels(s_dev, DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                              (UINT)s_samples, &levels)) ||
                             !levels))
        s_samples >>= 1;
}

static int makeTargets(void)
{
    ID3D11Texture2D *back = NULL;
    D3D11_TEXTURE2D_DESC dd;
    if (FAILED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
        return 0;
    if (FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)back, NULL, &s_backRtv))) {
        ID3D11Texture2D_Release(back);
        return 0;
    }
    ID3D11Texture2D_Release(back);
    memset(&dd, 0, sizeof(dd));
    dd.Width = (UINT)s_width;
    dd.Height = (UINT)s_height;
    dd.MipLevels = 1;
    dd.ArraySize = 1;
    dd.SampleDesc.Count = (UINT)s_samples;
    dd.Usage = D3D11_USAGE_DEFAULT;
    if (s_samples > 1 || s_fxaa) {              /* the scene target */
        dd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        dd.BindFlags = D3D11_BIND_RENDER_TARGET | (s_fxaa ? D3D11_BIND_SHADER_RESOURCE : 0);
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &dd, NULL, &s_scene)) ||
            FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_scene, NULL, &s_rtv)) ||
            (s_fxaa && FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_scene, NULL,
                                                                    &s_sceneSrv))))
            return 0;
    } else {
        s_rtv = s_backRtv;
        ID3D11RenderTargetView_AddRef(s_rtv);
    }
    /* typeless, so that the modern water pass can copy it into a texture it reads (d8WaterCapture) */
    dd.Format = DXGI_FORMAT_R24G8_TYPELESS;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    {
        D3D11_DEPTH_STENCIL_VIEW_DESC dv;
        memset(&dv, 0, sizeof(dv));
        dv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dv.ViewDimension = s_samples > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &dd, NULL, &s_depth)) ||
            FAILED(ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)s_depth, &dv, &s_dsv)))
            return 0;
    }
    return 1;
}

static ID3DBlob *compileDefs(const char *src, size_t len, const D3D_SHADER_MACRO *defs, const char *entry,
                            const char *target)
{
    ID3DBlob *code = NULL, *err = NULL;
    { extern unsigned g_hitchCount[4]; g_hitchCount[2]++; }    /* (RCCARSRE_HITCHLOG, gmwin.c) */
    if (FAILED(D3DCompile(src, len, "d3d8emu", defs, NULL, entry, target,
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err))) {
        logErr("d3d8emu: shader %s: %s", entry, err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "?");
        if (err)
            ID3D10Blob_Release(err);
        return NULL;
    }
    if (err)
        ID3D10Blob_Release(err);
    return code;
}

static ID3DBlob *compileSrc(const char *src, size_t len, const char *entry, const char *target)
{
    return compileDefs(src, len, NULL, entry, target);
}

static ID3DBlob *compile(const char *entry, const char *target)
{
    return compileSrc(s_shader, sizeof(s_shader) - 1, entry, target);
}

/* s_shader's main vertex / pixel shaders with defs (NULL: none) and, while a texture depth option is on (g_d8.tdOn),
 * TDEPTH; with every option off exactly the compile as before */
static ID3DBlob *compileTd(const D3D_SHADER_MACRO *defs, const char *entry, const char *target)
{
    D3D_SHADER_MACRO d[8];
    int n = 0;
    if (!g_d8.tdOn)
        return defs ? compileDefs(s_shader, sizeof(s_shader) - 1, defs, entry, target) : compile(entry, target);
    while (defs && defs[n].Name && n < 6) {
        d[n] = defs[n];
        n++;
    }
    d[n].Name = "TDEPTH";
    d[n++].Definition = "1";
    d[n].Name = NULL;
    d[n].Definition = NULL;
    return compileDefs(s_shader, sizeof(s_shader) - 1, d, entry, target);
}

/* the vertex shader and input layout of an FVF (D3DFVF_XYZ with NORMAL, DIFFUSE, SPECULAR and 0 - 4 texture
 * coordinate sets of 1 - 4 floats), made on first use */
static const VSFVF *fvfShader(unsigned fvf)
{
    static const char *const sizeNames[4] = {"float2", "float3", "float4", "float"};
    static const DXGI_FORMAT sizeFormats[4] = {DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32B32_FLOAT,
                                               DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32_FLOAT};
    static const UINT sizeBytes[4] = {8, 12, 16, 4};
    D3D11_INPUT_ELEMENT_DESC el[8];
    D3D_SHADER_MACRO defs[12];
    char ntex[4], texName[4][8];
    int i, n = 0, nTex = (int)(fvf >> 8 & 0xf), d = 0;
    UINT off = 12;
    ID3DBlob *code;
    VSFVF *e;
    for (i = 0; i < FVF_CACHE && s_fvf[i].vs; i++)
        if (s_fvf[i].fvf == fvf)
            return &s_fvf[i];
    if (i == FVF_CACHE || (fvf & 0xe) != 2 || nTex > 4)
        return NULL;
    e = &s_fvf[i];
    memset(el, 0, sizeof(el));
    el[n].SemanticName = "POSITION";
    el[n].Format = DXGI_FORMAT_R32G32B32_FLOAT;
    el[n++].AlignedByteOffset = 0;
    if (fvf & 0x10) {
        el[n].SemanticName = "NORMAL";
        el[n].Format = DXGI_FORMAT_R32G32B32_FLOAT;
        el[n++].AlignedByteOffset = off;
        off += 12;
        defs[d].Name = "HAS_NORMAL";
        defs[d++].Definition = "1";
    } else {
        defs[d].Name = "HAS_NORMAL";
        defs[d++].Definition = "0";
    }
    if (fvf & 0x40) {
        el[n].SemanticName = "COLOR";
        el[n].Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        el[n++].AlignedByteOffset = off;
        off += 4;
        defs[d].Name = "HAS_DIFFUSE";
        defs[d++].Definition = "1";
    } else {
        defs[d].Name = "HAS_DIFFUSE";
        defs[d++].Definition = "0";
    }
    if (fvf & 0x80)
        off += 4;                   /* the specular colour is not used */
    for (i = 0; i < nTex; i++) {
        unsigned sz = fvf >> (16 + 2 * i) & 3;
        el[n].SemanticName = "TEXCOORD";
        el[n].SemanticIndex = (UINT)i;
        el[n].Format = sizeFormats[sz];
        el[n++].AlignedByteOffset = off;
        off += sizeBytes[sz];
        sprintf(texName[i], "TEX%iT", i);
        defs[d].Name = texName[i];
        defs[d++].Definition = sizeNames[sz];
    }
    sprintf(ntex, "%i", nTex);
    defs[d].Name = "NTEX";
    defs[d++].Definition = ntex;
    defs[d].Name = "VS3D";
    defs[d++].Definition = "1";
    if (g_modern.pointLights || g_modern.weather) { /* (the point lights' normal and eye vector, also for the
                                     * Night weather; both off: as before) */
        defs[d].Name = "PLIGHT";
        defs[d++].Definition = "1";
    }
    if (g_d8.tdOn) {                /* (texture depth: the same two; every option off: as before) */
        defs[d].Name = "TDEPTH";
        defs[d++].Definition = "1";
    }
    defs[d].Name = NULL;
    defs[d].Definition = NULL;
    code = compileDefs(s_shader, sizeof(s_shader) - 1, defs, "vs3d", "vs_4_0");
    if (!code)
        return NULL;
    if (FAILED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(code),
                                               ID3D10Blob_GetBufferSize(code), NULL, &e->vs)) ||
        FAILED(ID3D11Device_CreateInputLayout(s_dev, el, (UINT)n, ID3D10Blob_GetBufferPointer(code),
                                              ID3D10Blob_GetBufferSize(code), &e->layout))) {
        logErr("d3d8emu: no vertex shader for FVF 0x%x", fvf);
        if (e->vs)
            ID3D11VertexShader_Release(e->vs);
        e->vs = NULL;
        ID3D10Blob_Release(code);
        return NULL;
    }
    ID3D10Blob_Release(code);
    e->fvf = fvf;
    logLevel(6, "d3d8emu: vertex shader for FVF 0x%x (%u bytes)\n", fvf, off);
    return e;
}

/* the FXAA pass's shaders, sampler and constants */
static int fxaaInit(void)
{
    ID3DBlob *vs = compileSrc(s_fxaaShader, sizeof(s_fxaaShader) - 1, "vsfxaa", "vs_4_0");
    ID3DBlob *ps = compileSrc(s_fxaaShader, sizeof(s_fxaaShader) - 1, "psfxaa", "ps_4_0");
    D3D11_SAMPLER_DESC sd;
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA init;
    float rcp[4];
    HRESULT hr = E_FAIL;
    if (vs && ps) {
        hr = ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(vs), ID3D10Blob_GetBufferSize(vs),
                                             NULL, &s_fxaaVs);
        if (SUCCEEDED(hr))
            hr = ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(ps), ID3D10Blob_GetBufferSize(ps),
                                                NULL, &s_fxaaPs);
    }
    if (vs)
        ID3D10Blob_Release(vs);
    if (ps)
        ID3D10Blob_Release(ps);
    if (FAILED(hr))
        return 0;
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    rcp[0] = 1.0f / (float)s_width;
    rcp[1] = 1.0f / (float)s_height;
    rcp[2] = rcp[3] = 0.0f;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(rcp);
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    init.pSysMem = rcp;
    init.SysMemPitch = init.SysMemSlicePitch = 0;
    return SUCCEEDED(ID3D11Device_CreateSamplerState(s_dev, &sd, &s_fxaaSampler)) &&
           SUCCEEDED(ID3D11Device_CreateBuffer(s_dev, &bd, &init, &s_fxaaCb));
}

/* before Present: the scene target into the back buffer (resolved, or through FXAA) */
static void finishFrame(void)
{
    ID3D11Texture2D *back = NULL;
    ID3D11ShaderResourceView *none = NULL;
    D3D11_VIEWPORT vp;
    float bf[4] = {0, 0, 0, 0};
    if (s_rtv == s_backRtv || !s_scene)
        return;
    if (!s_fxaa) {
        if (SUCCEEDED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back))) {
            ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)back, 0, (ID3D11Resource *)s_scene, 0,
                                                   DXGI_FORMAT_B8G8R8A8_UNORM);
            ID3D11Texture2D_Release(back);
        }
        return;
    }
    vp.TopLeftX = vp.TopLeftY = 0.0f;
    vp.Width = (float)s_width;
    vp.Height = (float)s_height;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_backRtv, NULL);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(s_ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, NULL, bf, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_fxaaVs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_fxaaPs, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 0, 1, &s_fxaaCb);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &s_sceneSrv);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 0, 1, &s_fxaaSampler);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &none);
    s_dirty = 1;
}

/* ---- the experimental point lights (RcCarsRe.ini PointLights=1; not in the original) ---- */

static ID3D11Buffer *s_plCb, *s_plDrawCb;

/* the pixel shader the draws use: the lit one while the point lights are on */
static ID3D11PixelShader *curPs(void)
{
    int sh = g_modern.shadows == SHADOWS_REALTIME;
    if (s_plOn && s_psPl)
        return sh && s_psPlSh ? s_psPlSh : s_psPl;
    return sh && s_psSh ? s_psSh : s_ps;
}

/* (modern, Lua rc.graphics) the pixel shader bound again after Shadows was switched at runtime */
static void d11ShaderRefresh(void)
{
    if (s_ctx && !s_shPass && !s_waterOn)
        ID3D11DeviceContext_PSSetShader(s_ctx, curPs(), NULL, 0);
}

/* PointLights=1: psmain with PLIGHT (and the shadow's array compare when that is on), its two constant buffers */
static void pointLightsInit(void)
{
    static const D3D_SHADER_MACRO defsSh[] = {{"PLIGHT", "1"}, {"SH_ARRAY", "1"}, {NULL, NULL}};
    static const D3D_SHADER_MACRO defs[] = {{"PLIGHT", "1"}, {NULL, NULL}};
    D3D11_BUFFER_DESC bd;
    ID3DBlob *ps = compileTd(defs, "psmain", "ps_4_0");
    HRESULT hr = E_FAIL;
    if (ps) {
        hr = ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(ps), ID3D10Blob_GetBufferSize(ps),
                                            NULL, &s_psPl);
        ID3D10Blob_Release(ps);
    }
    if (SUCCEEDED(hr) && s_shArrayCmp &&        /* (the shadow's variant: Shadows=realtime, also switched later) */
        (ps = compileTd(defsSh, "psmain", "ps_4_1")) != NULL) {
        if (FAILED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(ps), ID3D10Blob_GetBufferSize(ps),
                                                  NULL, &s_psPlSh)))
            s_psPlSh = NULL;
        ID3D10Blob_Release(ps);
    }
    memset(&bd, 0, sizeof(bd));
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.ByteWidth = sizeof(CBPLIGHTS);
    if (SUCCEEDED(hr))
        hr = ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_plCb);
    bd.ByteWidth = sizeof(CBPLDRAW);
    if (SUCCEEDED(hr))
        hr = ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_plDrawCb);
    if (FAILED(hr)) {
        logErr("d3d8emu: no point light shader (PointLights off)");
        if (s_psPl)
            ID3D11PixelShader_Release(s_psPl);
        if (s_plCb)
            ID3D11Buffer_Release(s_plCb);
        if (s_plDrawCb)
            ID3D11Buffer_Release(s_plDrawCb);
        s_psPl = NULL;
        s_plCb = s_plDrawCb = NULL;
        return;
    }
    memset(&s_plDraw, 0, sizeof(s_plDraw));
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_plDrawCb, 0, NULL, &s_plDraw, 0, 0);
    s_plOn = g_modern.pointLights != 0;
    logMsg("d3d8emu: point light shader ready (experimental)");
}

/* the view's lights (the front end's d8PointLightsSet made them) */
static void d11PointLightsSet(const CBPLIGHTS *d)
{
    if (!s_ctx || !s_plCb)
        return;
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_plCb, 0, NULL, d, 0, 0);
}

/* the draw's lights changed (g_d8.plDraw, d8PointLightDraw) */
static void d11PointLightDraw(void)
{
    if (!s_ctx || !s_plDrawCb)
        return;
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_plDrawCb, 0, NULL, &s_plDraw, 0, 0);
}

static int d11PointLightShader(int on)
{
    if (!s_psPl)
        return 0;
    on = on != 0;
    if (s_plOn != on) {
        s_plOn = on;
        if (s_ctx && !s_shPass && !s_waterOn)
            ID3D11DeviceContext_PSSetShader(s_ctx, curPs(), NULL, 0);
    }
    return on;
}

/* (modern, 2026-12-13: VSync=off in a borderless / windowed flip-model swap chain was held at the monitor's refresh
 * rate by the DWM - 120 fps on the user's 120 Hz screen - unless the swap chain allows tearing; the user: "120fps
 * korlát nem kell". So with VSync off the swap chain is made with ALLOW_TEARING when DXGI 1.5 says the system can
 * (Windows 10 1607+, a driver with it), and Present passes DXGI_PRESENT_ALLOW_TEARING. With VSync on nothing changes.) */
static int s_tearing;

static int tearingSupported(void)
{
    IDXGIFactory5 *f5 = NULL;
    IDXGIFactory1 *f = NULL;
    BOOL ok = FALSE;
    if (SUCCEEDED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&f))) {
        if (SUCCEEDED(IDXGIFactory1_QueryInterface(f, &IID_IDXGIFactory5, (void **)&f5))) {
            if (FAILED(IDXGIFactory5_CheckFeatureSupport(f5, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &ok, sizeof(ok))))
                ok = FALSE;
            IDXGIFactory5_Release(f5);
        }
        IDXGIFactory1_Release(f);
    }
    return ok ? 1 : 0;
}

static int d11Init(HWND hwnd, int width, int height, int vsync)
{
    DXGI_SWAP_CHAIN_DESC sd;
    D3D11_BUFFER_DESC bd;
    D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ID3DBlob *vs, *ps;
    HRESULT hr;
    IDXGIAdapter *adapter = NULL;
    int vrInst = 0;
    s_width = width;
    s_height = height;
    s_vsync = vsync;
    s_vrOn = 0;
    if (g_modern.vr) {              /* (VR: the runtime's adapter; Vr=0: no OpenXR call, the device as before) */
        LUID luid;
        int level = 0;
        vrInst = vrInstanceInit(&luid, &level);
        if (vrInst == 1 && !(adapter = vrAdapter(&luid))) {
            logMsg("vr: the runtime's adapter is not found: VR off, desktop mode");
            vrTerm();
            vrInst = 0;
        }
        if (vrInst && level > D3D_FEATURE_LEVEL_11_0)
            logMsg("vr: the runtime asks for feature level 0x%x, the device has at most 11_0", (unsigned)level);
    }
    memset(&sd, 0, sizeof(sd));
    sd.BufferDesc.Width = (UINT)width;
    sd.BufferDesc.Height = (UINT)height;
    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.OutputWindow = hwnd;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    s_tearing = !vsync && tearingSupported();   /* (no refresh-rate cap with VSync off; see tearingSupported) */
    sd.Flags = s_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    logMsg("d3d11: VSync %i, tearing (no refresh-rate cap) %s", vsync, s_tearing ? "on" : "off");
    hr = D3D11CreateDeviceAndSwapChain(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, NULL,
                                       0, want, 3, D3D11_SDK_VERSION, &sd, &s_swap, &s_dev, NULL, &s_ctx);
    if (adapter)
        IDXGIAdapter_Release(adapter);
    if (FAILED(hr) && vrInst) {     /* (VR: the runtime's adapter would not do; the desktop's default one) */
        logMsg("vr: no device on the runtime's adapter (0x%08X): VR off, desktop mode", (unsigned)hr);
        vrTerm();
        vrInst = 0;
        hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, want, 3, D3D11_SDK_VERSION, &sd,
                                           &s_swap, &s_dev, NULL, &s_ctx);
    }
    if (FAILED(hr)) {
        logErr("d3d8emu: D3D11CreateDeviceAndSwapChain failed 0x%08X", (unsigned)hr);
        return 0;
    }
    {   /* (modern: the GPU in the log, for the players' device-lost reports; d11Failed) */
        IDXGIDevice *dd = NULL;
        IDXGIAdapter *ad = NULL;
        DXGI_ADAPTER_DESC desc;
        if (SUCCEEDED(ID3D11Device_QueryInterface(s_dev, &IID_IDXGIDevice, (void **)&dd)) &&
            SUCCEEDED(IDXGIDevice_GetAdapter(dd, &ad)) && SUCCEEDED(IDXGIAdapter_GetDesc(ad, &desc)))
            logLevel(0, "d3d11: GPU %ls, %u MB video memory, feature level 0x%x\n", desc.Description,
                     (unsigned)(desc.DedicatedVideoMemory >> 20), (unsigned)ID3D11Device_GetFeatureLevel(s_dev));
        if (ad)
            IDXGIAdapter_Release(ad);
        if (dd)
            IDXGIDevice_Release(dd);
    }
    aaMode();
    if (!makeTargets() || (s_fxaa && !fxaaInit()))
        return 0;
    if (g_modern.pointLights || g_modern.weather) { /* (the point lights, the Night weather: the 2D vertex shader
                                                     * passes zeros for them) */
        static const D3D_SHADER_MACRO plDefs[] = {{"PLIGHT", "1"}, {NULL, NULL}};
        vs = compileTd(plDefs, "vsmain", "vs_4_0");
    } else {
        vs = compileTd(NULL, "vsmain", "vs_4_0");
    }
    /* Shadows=realtime: SampleCmp on a texture array needs ps_4_1 (feature level 10_1); the base shader stays the
     * ps_4_0 one without it, the SH_ARRAY variant is made beside it on such a device (s_psSh, taken by curPs while
     * Shadows is realtime: switchable at runtime) */
    s_shArrayCmp = ID3D11Device_GetFeatureLevel(s_dev) >= D3D_FEATURE_LEVEL_10_1;
    ps = compileTd(NULL, "psmain", "ps_4_0");
    if (s_shArrayCmp) {
        static const D3D_SHADER_MACRO shDefs[] = {{"SH_ARRAY", "1"}, {NULL, NULL}};
        ID3DBlob *psh = compileTd(shDefs, "psmain", "ps_4_1");
        if (psh) {
            if (FAILED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(psh),
                                                      ID3D10Blob_GetBufferSize(psh), NULL, &s_psSh)))
                s_psSh = NULL;
            ID3D10Blob_Release(psh);
        }
        s_shArrayCmp = s_psSh != NULL;
    }
    if (!vs || !ps)
        return 0;
    hr = ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(vs), ID3D10Blob_GetBufferSize(vs), NULL,
                                         &s_vs);
    if (SUCCEEDED(hr))
        hr = ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(ps), ID3D10Blob_GetBufferSize(ps),
                                            NULL, &s_ps);
    if (SUCCEEDED(hr))
        hr = ID3D11Device_CreateInputLayout(s_dev, layout, 4, ID3D10Blob_GetBufferPointer(vs),
                                            ID3D10Blob_GetBufferSize(vs), &s_layout);
    ID3D10Blob_Release(vs);
    ID3D10Blob_Release(ps);
    if (FAILED(hr))
        return 0;
    if (g_modern.pointLights || g_modern.weather)   /* (Night: bound only while a night race runs) */
        pointLightsInit();
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = VB_VERTS * sizeof(D8VERTEX);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_vb)))
        return 0;
    bd.ByteWidth = sizeof(CBSTATE);
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_cb)))
        return 0;
    bd.ByteWidth = sizeof(CBXFORM);
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_cbx)))
        return 0;
    d8fDefaults();
    logMsg("d3d8emu: Direct3D 11 device, %ix%i, anti-aliasing %s", width, height,
           s_fxaa ? "FXAA" : s_samples == 4 ? "MSAA 4x" : s_samples == 2 ? "MSAA 2x" : "off");
    if (vrInst)
        s_vrOn = vrSessionInit((struct ID3D11Device *)s_dev, width, height);
    return 1;
}

#define RELEASE(p, T) do { if (p) { T##_Release(p); (p) = NULL; } } while (0)

static void d11Term(void)
{
    int i;
    vrRelease();                    /* (VR: the session first, then its targets; nothing with Vr=0) */
    clrRelease();                   /* (the rectangle clear's shaders and states) */
    for (i = 0; i < CACHE; i++) {
        RELEASE(s_blend[i].obj, ID3D11BlendState);
        RELEASE(s_depthSt[i].obj, ID3D11DepthStencilState);
        RELEASE(s_raster[i].obj, ID3D11RasterizerState);
        RELEASE(s_sampler[i].obj, ID3D11SamplerState);
    }
    if (s_ctx)
        ID3D11DeviceContext_ClearState(s_ctx);
    for (i = 0; i < FVF_CACHE; i++) {
        RELEASE(s_fvf[i].layout, ID3D11InputLayout);
        RELEASE(s_fvf[i].vs, ID3D11VertexShader);
    }
    s_bound = NULL;
    s_stream = s_indices = NULL;
    RELEASE(s_shSrv, ID3D11ShaderResourceView);
    for (i = 0; i < SH_LAYERS; i++)
        RELEASE(s_shDsv[i], ID3D11DepthStencilView);
    RELEASE(s_shTex, ID3D11Texture2D);
    RELEASE(s_shSampler, ID3D11SamplerState);
    RELEASE(s_shRaster, ID3D11RasterizerState);
    RELEASE(s_shDepth, ID3D11DepthStencilState);
    RELEASE(s_shCb, ID3D11Buffer);
    s_shSize = s_shLayers = s_shPass = 0;
    d11TargetEnd();
    RELEASE(s_wPs, ID3D11PixelShader);
    RELEASE(s_wBlend, ID3D11BlendState);
    RELEASE(s_wDepthSt, ID3D11DepthStencilState);
    RELEASE(s_wSampler, ID3D11SamplerState);
    RELEASE(s_wCb, ID3D11Buffer);
    RELEASE(s_wColorSrv, ID3D11ShaderResourceView);
    RELEASE(s_wDepthSrv, ID3D11ShaderResourceView);
    RELEASE(s_wColor, ID3D11Texture2D);
    RELEASE(s_wDepth, ID3D11Texture2D);
    s_wState = 0;
    ssaoRelease();
    s_waterOn = 0;
    memset(s_cbData.shadowCtl, 0, sizeof(s_cbData.shadowCtl));
    RELEASE(s_fanIb, ID3D11Buffer);
    RELEASE(s_cbx, ID3D11Buffer);
    RELEASE(s_cb, ID3D11Buffer);
    RELEASE(s_vb, ID3D11Buffer);
    RELEASE(s_layout, ID3D11InputLayout);
    RELEASE(s_ps, ID3D11PixelShader);
    RELEASE(s_psPl, ID3D11PixelShader);
    RELEASE(s_psSh, ID3D11PixelShader);
    RELEASE(s_psPlSh, ID3D11PixelShader);
    RELEASE(s_plCb, ID3D11Buffer);
    RELEASE(s_plDrawCb, ID3D11Buffer);
    s_plOn = g_d8.plCount = 0;
    memset(&s_plDraw, 0, sizeof(s_plDraw));
    RELEASE(s_vs, ID3D11VertexShader);
    RELEASE(s_dsv, ID3D11DepthStencilView);
    RELEASE(s_depth, ID3D11Texture2D);
    RELEASE(s_rtv, ID3D11RenderTargetView);
    RELEASE(s_backRtv, ID3D11RenderTargetView);
    RELEASE(s_sceneSrv, ID3D11ShaderResourceView);
    RELEASE(s_scene, ID3D11Texture2D);
    RELEASE(s_fxaaCb, ID3D11Buffer);
    RELEASE(s_fxaaSampler, ID3D11SamplerState);
    RELEASE(s_fxaaPs, ID3D11PixelShader);
    RELEASE(s_fxaaVs, ID3D11VertexShader);
    RELEASE(s_swap, IDXGISwapChain);
    RELEASE(s_ctx, ID3D11DeviceContext);
    RELEASE(s_dev, ID3D11Device);
}

static D8TEXTURE *d11CreateTexture(int width, int height, int mips, const unsigned char *const *levels)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA init[16];
    D11TEX *t;
    int i, w = width, h = height;
    if (!s_dev || mips < 1 || mips > 16)
        return NULL;
    for (i = 0; i < mips; i++) {
        init[i].pSysMem = levels[i];
        init[i].SysMemPitch = (UINT)w * 4;
        init[i].SysMemSlicePitch = 0;
        if (w > 1)
            w >>= 1;
        if (h > 1)
            h >>= 1;
    }
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)width;
    td.Height = (UINT)height;
    td.MipLevels = (UINT)mips;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    t = (D11TEX *)memCalloc(1, sizeof(D11TEX));
    if (!t)
        return NULL;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, init, &t->tex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->tex, NULL, &t->srv))) {
        d11ReleaseTexture(&t->b);
        return NULL;
    }
    return &t->b;
}

static D8TEXTURE *d11CreateCubeTexture(int size, int mips, const unsigned char *const *levels)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    D3D11_SUBRESOURCE_DATA init[6 * 16];
    D11TEX *t;
    int f, i, w;
    if (!s_dev || size < 1 || mips < 1 || mips > 16)
        return NULL;
    for (f = 0; f < 6; f++)
        for (i = 0, w = size; i < mips; i++) {
            init[f * mips + i].pSysMem = levels[f * mips + i];
            init[f * mips + i].SysMemPitch = (UINT)w * 4;
            init[f * mips + i].SysMemSlicePitch = 0;
            if (w > 1)
                w >>= 1;
        }
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = (UINT)size;
    td.MipLevels = (UINT)mips;
    td.ArraySize = 6;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
    memset(&sv, 0, sizeof(sv));
    sv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
    sv.TextureCube.MipLevels = (UINT)mips;
    t = (D11TEX *)memCalloc(1, sizeof(D11TEX));
    if (!t)
        return NULL;
    t->b.cube = 1;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, init, &t->tex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->tex, &sv, &t->srv))) {
        d11ReleaseTexture(&t->b);
        return NULL;
    }
    return &t->b;
}

static void d11ReleaseTexture(D8TEXTURE *t)
{
    int s;
    if (!t)
        return;
    if (s_offTarget == t)
        d11TargetEnd();
    for (s = 0; s < D8_STAGES; s++)
        if (s_stageTex[s] == t)
            d8SetTexture((unsigned)s, NULL);
    for (s = 0; s < 6; s++)
        RELEASE(TX(t)->rtv[s], ID3D11RenderTargetView);
    RELEASE(TX(t)->dsv, ID3D11DepthStencilView);
    RELEASE(TX(t)->depth, ID3D11Texture2D);
    RELEASE(TX(t)->srv, ID3D11ShaderResourceView);
    RELEASE(TX(t)->tex, ID3D11Texture2D);
    memFree(t);
}

/* the state objects from the front end's descriptions (d8fBlendDesc ..; the enums' numbers are Direct3D 11's),
 * cached by the descriptions' keys */
static ID3D11BlendState *blendState(void)
{
    unsigned key = d8fBlendKey(), i;
    D3D11_BLEND_DESC bd;
    D8BLENDDESC d;
    for (i = 0; i < CACHE && s_blend[i].obj; i++)
        if (s_blend[i].key == key)
            return s_blend[i].obj;
    if (i == CACHE)
        return s_blend[0].obj;
    d8fBlendDesc(key, &d);
    memset(&bd, 0, sizeof(bd));
    bd.RenderTarget[0].BlendEnable = d.enable ? TRUE : FALSE;
    bd.RenderTarget[0].SrcBlend = (D3D11_BLEND)d.src;
    bd.RenderTarget[0].DestBlend = (D3D11_BLEND)d.dst;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = (D3D11_BLEND)d.srcA;
    bd.RenderTarget[0].DestBlendAlpha = (D3D11_BLEND)d.dstA;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = (UINT8)d.writeMask;
    { extern unsigned g_hitchCount[4]; g_hitchCount[1]++; }    /* (RCCARSRE_HITCHLOG, gmwin.c) */
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_blend[i].obj)))
        return NULL;
    s_blend[i].key = key;
    return s_blend[i].obj;
}

/* the modern AlphaCutout's stencil (d8CutoutMark / d8CutoutIgnore, g_d8.stMode): 0 off, 1 mark the drawn pixels
 * with 1, 2 only the unmarked pixels, 3 only the marked ones without the depth test */
static ID3D11DepthStencilState *depthState(void)
{
    unsigned key = d8fDepthKey(), i;
    D3D11_DEPTH_STENCIL_DESC dd;
    D8DEPTHDESC d;
    for (i = 0; i < CACHE && s_depthSt[i].obj; i++)
        if (s_depthSt[i].key == key)
            return s_depthSt[i].obj;
    if (i == CACHE)
        return s_depthSt[0].obj;
    d8fDepthDesc(key, &d);
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = d.enable ? TRUE : FALSE;
    dd.DepthWriteMask = d.write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = (D3D11_COMPARISON_FUNC)d.func;
    if (d.stencil) {
        dd.StencilEnable = TRUE;
        dd.StencilReadMask = dd.StencilWriteMask = 1;
        dd.FrontFace.StencilFailOp = dd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
        dd.FrontFace.StencilPassOp = d.stencil == 1 ? D3D11_STENCIL_OP_REPLACE : D3D11_STENCIL_OP_KEEP;
        dd.FrontFace.StencilFunc = d.stencil == 1 ? D3D11_COMPARISON_ALWAYS : D3D11_COMPARISON_EQUAL;
        dd.BackFace = dd.FrontFace;
    }
    { extern unsigned g_hitchCount[4]; g_hitchCount[1]++; }    /* (RCCARSRE_HITCHLOG, gmwin.c) */
    if (FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_depthSt[i].obj)))
        return NULL;
    s_depthSt[i].key = key;
    return s_depthSt[i].obj;
}

static ID3D11RasterizerState *rasterState(void)
{
    unsigned key = d8fRasterKey(), i;
    D3D11_RASTERIZER_DESC rd;
    D8RASTERDESC d;
    for (i = 0; i < CACHE && s_raster[i].obj; i++)
        if (s_raster[i].key == key)
            return s_raster[i].obj;
    if (i == CACHE)
        return s_raster[0].obj;
    d8fRasterDesc(key, &d);
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = d.wire ? D3D11_FILL_WIREFRAME : D3D11_FILL_SOLID;
    rd.CullMode = (D3D11_CULL_MODE)d.cull;
    rd.FrontCounterClockwise = d.frontCcw ? TRUE : FALSE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = s_samples > 1;
    rd.DepthBias = d.depthBias;
    rd.SlopeScaledDepthBias = d.slopeBias;
    { extern unsigned g_hitchCount[4]; g_hitchCount[1]++; }    /* (RCCARSRE_HITCHLOG, gmwin.c) */
    if (FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_raster[i].obj)))
        return NULL;
    s_raster[i].key = key;
    return s_raster[i].obj;
}

static ID3D11SamplerState *samplerState(int s)
{
    unsigned key = d8fSamplerKey(s), i;
    D3D11_SAMPLER_DESC sd;
    D8SAMPLERDESC d;
    for (i = 0; i < CACHE && s_sampler[i].obj; i++)
        if (s_sampler[i].key == key)
            return s_sampler[i].obj;
    if (i == CACHE)
        return s_sampler[0].obj;
    d8fSamplerDesc(s, &d);
    memset(&sd, 0, sizeof(sd));
    if (d.aniso)
        sd.Filter = D3D11_FILTER_ANISOTROPIC;
    else if (d.mipLinear)
        sd.Filter = d.minLinear ? D3D11_FILTER_MIN_MAG_MIP_LINEAR : D3D11_FILTER_MIN_MAG_POINT_MIP_LINEAR;
    else
        sd.Filter = d.minLinear ? D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = (D3D11_TEXTURE_ADDRESS_MODE)d.addressU;
    sd.AddressV = (D3D11_TEXTURE_ADDRESS_MODE)d.addressV;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxAnisotropy = (UINT)d.maxAniso;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = d.maxLod;
    sd.MipLODBias = d.lodBias;
    { extern unsigned g_hitchCount[4]; g_hitchCount[1]++; }    /* (RCCARSRE_HITCHLOG, gmwin.c) */
    if (FAILED(ID3D11Device_CreateSamplerState(s_dev, &sd, &s_sampler[i].obj)))
        return NULL;
    s_sampler[i].key = key;
    return s_sampler[i].obj;
}

static void applyState(void)
{
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11ShaderResourceView *srv[D8_STAGES], *cube[D8_STAGES];
    ID3D11SamplerState *smp[D8_STAGES];
    float blendFactor[4] = {0, 0, 0, 0};
    int s;
    if (!s_dirty)
        return;
    s_dirty = 0;
    d8fStateConstants();
    for (s = 0; s < D8_STAGES; s++) {
        srv[s] = s_stageTex[s] && !s_stageTex[s]->cube ? TX(s_stageTex[s])->srv : NULL;
        cube[s] = s_stageTex[s] && s_stageTex[s]->cube ? TX(s_stageTex[s])->srv : NULL;
        smp[s] = samplerState(s);
    }
    if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memcpy(m.pData, &s_cbData, sizeof(s_cbData));
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_cb, 0);
    }
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, D8_STAGES, srv);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 5, D8_STAGES, cube);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 0, D8_STAGES, smp);
    if (g_d8.tdOn) {                /* (texture depth: the draw's depth map, t17, with its stage's sampler, s6) */
        const D8TEXTURE *t = s_cbData.tdCtl[0] ? s_stageTex[s_cbData.tdCtl[1] & 3] : NULL;
        ID3D11ShaderResourceView *dv = t && t->depth ? TX(t->depth)->srv : NULL;
        if (dv) {
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 17, 1, &dv);
            ID3D11DeviceContext_PSSetSamplers(s_ctx, 6, 1, &smp[s_cbData.tdCtl[1] & 3]);
        }
    }
    if (s_cbData.emCtl[0]) {        /* (modern emissive texture: the stage's companion, t18, its sampler, s7) */
        const D8TEXTURE *t = s_stageTex[s_cbData.emCtl[1] & 3];
        ID3D11ShaderResourceView *ev = t && t->emit ? TX(t->emit)->srv : NULL;
        if (ev) {
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 18, 1, &ev);
            ID3D11DeviceContext_PSSetSamplers(s_ctx, 7, 1, &smp[s_cbData.emCtl[1] & 3]);
        } else
            s_cbData.emCtl[0] = 0;
    }
    s_stMode = s_cutMark ? 1 : 0;
    if (s_waterOn) {                /* the modern water pass: its own blend (ONE, SRCALPHA) and depth (no writes) */
        ID3D11DeviceContext_OMSetBlendState(s_ctx, s_wBlend, blendFactor, 0xffffffffu);
        ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_wDepthSt, 0);
    } else {
        D8BLENDDESC bdesc;
        d8fBlendDesc(d8fBlendKey(), &bdesc);    /* (the constant factor: VR's HUD 1, GhostAlpha's alpha, else 0) */
        blendFactor[0] = blendFactor[1] = blendFactor[2] = blendFactor[3] = bdesc.factor;
        ID3D11DeviceContext_OMSetBlendState(s_ctx, blendState(), blendFactor, 0xffffffffu);
        ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, depthState(), s_stMode == 1 ? 1u : 0u);
    }
    ID3D11DeviceContext_RSSetState(s_ctx, rasterState());
}

static void stencilMode(int mode)
{
    s_stMode = mode;
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, depthState(), mode == 3 ? 1u : 0u);
}

/* the input assembler and vertex shader for the pre-transformed vertices */
static void bind2d(void)
{
    if (s_bound2d)
        return;
    ID3D11DeviceContext_IASetInputLayout(s_ctx, s_layout);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_vs, NULL, 0);
    s_bound2d = 1;
    s_bound = NULL;
}

static void d11Draw(int primitive, const D8VERTEX *v, int count)
{
    D3D11_MAPPED_SUBRESOURCE m;
    UINT stride = sizeof(D8VERTEX), offset = 0;
    int n = count, i;
    D8VERTEX *dst;
    if (!s_ctx || s_shPass || s_offTarget || count < (primitive == D8PT_LINELIST ? 2 : 3))
        return;
    if (primitive == D8PT_TRIANGLEFAN)
        n = (count - 2) * 3;
    if (n > VB_VERTS)
        return;
    applyState();
    bind2d();
    if (s_vbPos + n > VB_VERTS)
        s_vbPos = 0;
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_vb, 0,
                                       s_vbPos ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return;
    dst = (D8VERTEX *)m.pData + s_vbPos;
    if (primitive == D8PT_TRIANGLEFAN)
        for (i = 1; i + 1 < count; i++) {
            *dst++ = v[0];
            *dst++ = v[i];
            *dst++ = v[i + 1];
        }
    else
        memcpy(dst, v, (size_t)n * sizeof(D8VERTEX));
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_vb, 0);
    ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &s_vb, &stride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, primitive == D8PT_TRIANGLESTRIP
                                                          ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
                                                          : primitive == D8PT_LINELIST
                                                                ? D3D11_PRIMITIVE_TOPOLOGY_LINELIST
                                                                : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    if (d8fCutoutSplit()) {
        stencilMode(2);
        ID3D11DeviceContext_Draw(s_ctx, (UINT)n, (UINT)s_vbPos);
        stencilMode(3);
        ID3D11DeviceContext_Draw(s_ctx, (UINT)n, (UINT)s_vbPos);
        stencilMode(0);
    } else {
        ID3D11DeviceContext_Draw(s_ctx, (UINT)n, (UINT)s_vbPos);
    }
    s_vbPos += n;
}

/* ---- the 3D path: vertex / index buffers, transforms, viewport, lights ---- */

/* (modern, 2026-12-07: players' black screens with the sound still running, then every object's "can't create the
 * buffer": the log now tells a lost device (a driver reset / TDR: GetDeviceRemovedReason) from a full video memory
 * (E_OUTOFMEMORY), once each, with the frame it happened in) */
static void d11Failed(const char *what, HRESULT hr)
{
    static int s_lostLogged, s_failLogged;
    HRESULT why = s_dev ? ID3D11Device_GetDeviceRemovedReason(s_dev) : S_OK;
    if (FAILED(why)) {
        if (!s_lostLogged) {
            s_lostLogged = 1;
            logErr("ERROR: d3d11: the device is lost at %s (0x%08lx), frame %d: reason 0x%08lx (%s) - the driver "
                   "reset the GPU; the picture stays black until the game restarts", what, (unsigned long)hr,
                   s_presentN, (unsigned long)why,
                   why == DXGI_ERROR_DEVICE_HUNG ? "DEVICE_HUNG: a draw took too long" :
                   why == DXGI_ERROR_DEVICE_RESET ? "DEVICE_RESET" :
                   why == DXGI_ERROR_DEVICE_REMOVED ? "DEVICE_REMOVED: the GPU / driver went away" :
                   why == DXGI_ERROR_DRIVER_INTERNAL_ERROR ? "DRIVER_INTERNAL_ERROR" : "other");
        }
    } else if (!s_failLogged) {
        s_failLogged = 1;
        logErr("ERROR: d3d11: %s failed (0x%08lx%s), frame %d", what, (unsigned long)hr,
               hr == E_OUTOFMEMORY ? ", out of memory" : "", s_presentN);
    }
}

static D8BUFFER *d11CreateBuffer(int bytes, int index)
{
    HRESULT hr = S_OK;
    D3D11_BUFFER_DESC bd;
    D11BUF *b;
    if (!s_dev || bytes <= 0)
        return NULL;
    b = (D11BUF *)memCalloc(1, sizeof(D11BUF));
    if (!b)
        return NULL;
    b->b.shadow = (unsigned char *)memCalloc(1, (size_t)bytes);
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = (UINT)((bytes + 15) & ~15);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = index ? D3D11_BIND_INDEX_BUFFER : D3D11_BIND_VERTEX_BUFFER;
    if (!b->b.shadow || FAILED(hr = ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &b->buf))) {
        if (b->b.shadow)
            d11Failed("CreateBuffer", hr);
        memFree(b->b.shadow);
        memFree(b);
        return NULL;
    }
    b->b.bytes = bytes;
    b->b.index = index;
    b->b.dirtyLo = bytes;
    b->b.dirtyHi = 0;
    return &b->b;
}

static void d11ReleaseBuffer(D8BUFFER *b)
{
    if (!b)
        return;
    RELEASE(BF(b)->buf, ID3D11Buffer);
    memFree(b->shadow);
    memFree(b);
}

/* the written range (the front end resets it after) */
static void d11UnlockBuffer(D8BUFFER *b)
{
    D3D11_BOX box;
    if (!b || !s_ctx || b->dirtyHi <= b->dirtyLo)
        return;
    box.left = (UINT)b->dirtyLo;
    box.right = (UINT)b->dirtyHi;
    box.top = box.front = 0;
    box.bottom = box.back = 1;
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)BF(b)->buf, 0, &box, b->shadow + b->dirtyLo, 0, 0);
}

static void d11ApplyViewport(void)
{
    D3D11_VIEWPORT vp;
    if (!s_ctx)
        return;
    vp.TopLeftX = (float)s_vp.x;
    vp.TopLeftY = (float)s_vp.y;
    vp.Width = (float)s_vp.width;
    vp.Height = (float)s_vp.height;
    vp.MinDepth = s_vp.minZ;
    vp.MaxDepth = s_vp.maxZ;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
}

/* ---- the modern shadow map (not in the original) ---- */

static void shadowRelease(void)
{
    int i;
    RELEASE(s_shSrv, ID3D11ShaderResourceView);
    for (i = 0; i < SH_LAYERS; i++)
        RELEASE(s_shDsv[i], ID3D11DepthStencilView);
    RELEASE(s_shTex, ID3D11Texture2D);
    int k;
    for (k = 0; k < 2; k++) {
        RELEASE(s_shsSrv[k], ID3D11ShaderResourceView);
        for (i = 0; i < SH_LAYERS; i++)
            RELEASE(s_shsDsv[k][i], ID3D11DepthStencilView);
        RELEASE(s_shsTex[k], ID3D11Texture2D);
        s_shsSize[k] = 0;
    }
    s_shSize = s_shLayers = 0;
}

/* extra map k (0 the level, 1 the characters): half the side, at least 256; size 0 when it cannot be made */
static void shadowStaticCreate(int k, int size, int layers)
{
    static const char *const what[2] = {"level", "characters'"};
    D3D11_TEXTURE2D_DESC td;
    D3D11_DEPTH_STENCIL_VIEW_DESC dv;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    int i, s = size / 2 < 256 ? 256 : size / 2;
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = (UINT)s;
    td.MipLevels = 1;
    td.ArraySize = (UINT)layers;
    td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    memset(&sv, 0, sizeof(sv));
    sv.Format = DXGI_FORMAT_R32_FLOAT;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    sv.Texture2DArray.MipLevels = 1;
    sv.Texture2DArray.ArraySize = (UINT)layers;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_shsTex[k])) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_shsTex[k], &sv, &s_shsSrv[k])))
        goto fail;
    for (i = 0; i < layers; i++) {
        memset(&dv, 0, sizeof(dv));
        dv.Format = DXGI_FORMAT_D32_FLOAT;
        dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        dv.Texture2DArray.FirstArraySlice = (UINT)i;
        dv.Texture2DArray.ArraySize = 1;
        if (FAILED(ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)s_shsTex[k], &dv, &s_shsDsv[k][i])))
            goto fail;
    }
    s_shsSize[k] = s;
    logMsg("d3d8emu: the %s shadow map %i x %i, %i layer(s) (D32)", what[k], s, s, layers);
    return;
fail:
    logErr("d3d8emu: no %i x %i %s shadow map", s, s, what[k]);
    RELEASE(s_shsSrv[k], ID3D11ShaderResourceView);
    for (i = 0; i < SH_LAYERS; i++)
        RELEASE(s_shsDsv[k][i], ID3D11DepthStencilView);
    RELEASE(s_shsTex[k], ID3D11Texture2D);
    s_shsSize[k] = 0;
}

/* the side of extra map k (0: none) */
static int d11ShadowExtraSize(int k)
{
    return k >= 0 && k < 2 ? s_shsSize[k] : 0;
}

/* the following casters go into extra map k (0 the level, 1 the characters) of the current layer, or (-1) into the
 * dynamic one again */
static void d11ShadowExtraLayer(int k)
{
    D3D11_VIEWPORT vp;
    if (!s_ctx || !s_shPass || s_shLayer < 0 || k > 1 || (k >= 0 && !s_shsSize[k]))
        return;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, k >= 0 ? s_shsDsv[k][s_shLayer] : s_shDsv[s_shLayer]);
    vp.TopLeftX = vp.TopLeftY = 0.0f;
    vp.Width = vp.Height = (float)(k >= 0 ? s_shsSize[k] : s_shSize);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
}

/* the depth texture array (R32 typeless: a D32 depth view per layer and an R32 shader view of the array), the
 * comparison sampler (linear, LESS_EQUAL, border 1 = lit), the casters' rasterizer (no culling, slope scaled bias,
 * no depth clip), depth state and the cascades' constant buffer */
static int shadowCreate(int size, int layers)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_DEPTH_STENCIL_VIEW_DESC dv;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    D3D11_SAMPLER_DESC sd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_BUFFER_DESC bd;
    int i;
    if (s_shTex && s_shSize == size && s_shLayers == layers)
        return 1;
    shadowRelease();
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = (UINT)size;
    td.MipLevels = 1;
    td.ArraySize = (UINT)layers;
    td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    memset(&sv, 0, sizeof(sv));
    sv.Format = DXGI_FORMAT_R32_FLOAT;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    sv.Texture2DArray.MipLevels = 1;
    sv.Texture2DArray.ArraySize = (UINT)layers;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_shTex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_shTex, &sv, &s_shSrv))) {
        logErr("d3d8emu: no %i x %i x %i shadow map", size, size, layers);
        shadowRelease();
        return 0;
    }
    for (i = 0; i < layers; i++) {
        memset(&dv, 0, sizeof(dv));
        dv.Format = DXGI_FORMAT_D32_FLOAT;
        dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        dv.Texture2DArray.FirstArraySlice = (UINT)i;
        dv.Texture2DArray.ArraySize = 1;
        if (FAILED(ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)s_shTex, &dv, &s_shDsv[i]))) {
            logErr("d3d8emu: no depth view for shadow map layer %i", i);
            shadowRelease();
            return 0;
        }
    }
    s_shSize = size;
    s_shLayers = layers;
    shadowStaticCreate(0, size, layers);
    shadowStaticCreate(1, size, layers);
    if (!s_shSampler) {
        memset(&sd, 0, sizeof(sd));
        sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
        sd.BorderColor[0] = sd.BorderColor[1] = sd.BorderColor[2] = sd.BorderColor[3] = 1.0f;
        sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        memset(&rd, 0, sizeof(rd));
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.SlopeScaledDepthBias = 2.0f;
        rd.DepthClipEnable = FALSE;
        memset(&dd, 0, sizeof(dd));
        dd.DepthEnable = TRUE;
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        memset(&bd, 0, sizeof(bd));
        bd.ByteWidth = sizeof(D8SHADOWCASCADES);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(ID3D11Device_CreateSamplerState(s_dev, &sd, &s_shSampler)) ||
            FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_shRaster)) ||
            FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_shDepth)) ||
            FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_shCb)))
            return 0;
    }
    logMsg("d3d8emu: shadow map %i x %i, %i layer(s) (D32)", size, size, layers);
    return 1;
}

/* the casters' pass begins: the map's layers become the target one by one (d8ShadowLayer); basis: world -> the
 * light's axes (metres) for the receivers. Draws from buffers write depth only; 2D draws and clears are ignored
 * meanwhile. */
static int d11ShadowBegin(int size, int layers, const float *basis)
{
    ID3D11ShaderResourceView *none = NULL;
    if (layers < 1)
        layers = 1;
    if (layers > SH_LAYERS)
        layers = SH_LAYERS;
    if (!s_shArrayCmp) {
        static int said;
        if (!said++)
            logErr("d3d8emu: no realtime shadows (the shader needs feature level 10_1)");
        return 0;
    }
    if (!s_ctx || s_shPass || !shadowCreate(size, layers))
        return 0;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 4, 1, &none);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 15, 1, &none);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 1, &none);
    ID3D11DeviceContext_PSSetShader(s_ctx, NULL, NULL, 0);
    memcpy(s_shSavedView, s_xf.view, sizeof(s_shSavedView));
    memcpy(s_shSavedProj, s_xf.proj, sizeof(s_shSavedProj));
    memcpy(s_xf.shadowVP, basis, sizeof(s_xf.shadowVP));
    s_xfDirty = 1;
    s_shPass = 1;
    s_shLayer = -1;
    return 1;
}

/* the following casters go into layer `layer` (cleared here), seen with the light's view / projection */
static void d11ShadowLayer(int layer, const float *lightView, const float *lightProj)
{
    D3D11_VIEWPORT vp;
    if (!s_ctx || !s_shPass || layer < 0 || layer >= s_shLayers)
        return;
    s_shLayer = layer;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, s_shDsv[layer]);
    ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_shDsv[layer], D3D11_CLEAR_DEPTH, 1.0f, 0);
    if (s_shsDsv[0][layer])
        ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_shsDsv[0][layer], D3D11_CLEAR_DEPTH, 1.0f, 0);
    if (s_shsDsv[1][layer])
        ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_shsDsv[1][layer], D3D11_CLEAR_DEPTH, 1.0f, 0);
    vp.TopLeftX = vp.TopLeftY = 0.0f;
    vp.Width = vp.Height = (float)s_shSize;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    memcpy(s_xf.view, lightView, sizeof(s_xf.view));
    memcpy(s_xf.proj, lightProj, sizeof(s_xf.proj));
    s_xfDirty = 1;
}

/* the casters' pass ends: the frame's targets, viewport, view / projection and pixel shader again; the map and
 * the cascades' constants are bound for the receivers */
static void d11ShadowEnd(void)
{
    if (!s_ctx || !s_shPass)
        return;
    s_shPass = 0;
    s_shLayer = -1;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, s_dsv);
    d11ApplyViewport();
    ID3D11DeviceContext_PSSetShader(s_ctx, curPs(), NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 4, 1, &s_shSrv);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 15, 2, s_shsSrv);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 4, 1, &s_shSampler);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 2, 1, &s_shCb);
    memcpy(s_xf.view, s_shSavedView, sizeof(s_xf.view));
    memcpy(s_xf.proj, s_shSavedProj, sizeof(s_xf.proj));
    s_xfDirty = 1;
    s_dirty = 1;
}

/* debug aid: a layer of the map read back: the texels a caster was drawn into and the smallest depth; 0 when it
 * fails */
static int d11ShadowStats(int layer, int *covered, float *minDepth)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *copy = NULL;
    int x, y, n = 0, ok = 0;
    float lo = 1.0f;
    if (!s_shTex || s_shPass || layer < 0 || layer >= s_shLayers)
        return 0;
    ID3D11Texture2D_GetDesc(s_shTex, &td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &copy)))
        return 0;
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)copy, (ID3D11Resource *)s_shTex);
    if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)copy, (UINT)layer, D3D11_MAP_READ, 0, &m))) {
        for (y = 0; y < (int)td.Height; y++) {
            const float *row = (const float *)((const unsigned char *)m.pData + (size_t)y * m.RowPitch);
            for (x = 0; x < (int)td.Width; x++)
                if (row[x] < 1.0f) {
                    n++;
                    if (row[x] < lo)
                        lo = row[x];
                }
        }
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)copy, (UINT)layer);
        ok = 1;
    }
    ID3D11Texture2D_Release(copy);
    *covered = n;
    *minDepth = lo;
    return ok;
}

/* the map exists (the front end's d8ShadowReceive) */
static int d11ShadowReady(void)
{
    return s_shSrv != NULL;
}

/* the receivers' constants changed (g_d8.shc, d8ShadowParams) */
static void d11ShadowParams(void)
{
    if (s_ctx && s_shCb)
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_shCb, 0, NULL, &s_shCbData, 0, 0);
}

/* the transform / lighting constants (d8fXformConstants), uploaded when they changed */
static void applyXform(void)
{
    D3D11_MAPPED_SUBRESOURCE m;
    if (!d8fXformConstants())
        return;
    if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_cbx, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memcpy(m.pData, &s_xf, sizeof(s_xf));
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_cbx, 0);
    }
}

/* the stream of the current FVF for a draw from buffers */
static int bind3d(void)
{
    const VSFVF *e;
    UINT stride, offset = 0;
    if (!s_ctx || !s_stream)
        return 0;
    e = fvfShader(s_curFvf);
    if (!e)
        return 0;
    applyState();
    if (s_bound != e || s_bound2d) {
        ID3D11DeviceContext_IASetInputLayout(s_ctx, e->layout);
        ID3D11DeviceContext_VSSetShader(s_ctx, e->vs, NULL, 0);
        ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 1, 1, &s_cbx);
        s_bound = e;
        s_bound2d = 0;
        s_xfDirty = 1;              /* the material sources depend on the FVF */
    }
    applyXform();
    if (s_shPass) {                 /* the shadow map's casters: depth only, their own depth / rasterizer states */
        ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_shDepth, 0);
        ID3D11DeviceContext_RSSetState(s_ctx, s_shRaster);
        s_dirty = 1;                /* the states of the Direct3D 8 values are set again by the next applyState */
    }
    stride = (UINT)s_streamStride;
    ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &BF(s_stream)->buf, &stride, &offset);
    return 1;
}

static D3D11_PRIMITIVE_TOPOLOGY topology(int primitive, int primCount, UINT *vertices)
{
    switch (primitive) {
    case D8PT_LINELIST:
        *vertices = (UINT)primCount * 2;
        return D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
    case D8PT_TRIANGLESTRIP:
        *vertices = (UINT)primCount + 2;
        return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
    case D8PT_TRIANGLEFAN:          /* drawn through a generated index list */
        *vertices = (UINT)primCount + 2;
        return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    }
    *vertices = (UINT)primCount * 3;
    return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
}

/* triangle fans have no Direct3D 11 topology: an index list 0, i, i + 1 from a scratch index buffer */

static int fanIndices(void)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA init;
    unsigned short *idx;
    int i;
    if (s_fanIb)
        return 1;
    idx = (unsigned short *)memCalloc(FAN_MAX * 3, sizeof(unsigned short));
    if (!idx)
        return 0;
    for (i = 0; i < FAN_MAX; i++) {
        idx[i * 3] = 0;
        idx[i * 3 + 1] = (unsigned short)(i + 1);
        idx[i * 3 + 2] = (unsigned short)(i + 2);
    }
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = FAN_MAX * 3 * sizeof(unsigned short);
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    init.pSysMem = idx;
    init.SysMemPitch = init.SysMemSlicePitch = 0;
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, &init, &s_fanIb)))
        s_fanIb = NULL;
    memFree(idx);
    return s_fanIb != NULL;
}

static void d11DrawPrimitive(int primitive, int startVertex, int primCount)
{
    UINT n;
    D3D11_PRIMITIVE_TOPOLOGY t = topology(primitive, primCount, &n);
    if (primCount <= 0 || !bind3d())
        return;
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, t);
    if (primitive == D8PT_TRIANGLEFAN) {
        if (primCount > FAN_MAX || !fanIndices())
            return;
        ID3D11DeviceContext_IASetIndexBuffer(s_ctx, s_fanIb, DXGI_FORMAT_R16_UINT, 0);
        if (d8fCutoutSplit()) {
            stencilMode(2);
            ID3D11DeviceContext_DrawIndexed(s_ctx, (UINT)primCount * 3, 0, startVertex);
            stencilMode(3);
            ID3D11DeviceContext_DrawIndexed(s_ctx, (UINT)primCount * 3, 0, startVertex);
            stencilMode(0);
            return;
        }
        ID3D11DeviceContext_DrawIndexed(s_ctx, (UINT)primCount * 3, 0, startVertex);
        return;
    }
    if (d8fCutoutSplit()) {
        stencilMode(2);
        ID3D11DeviceContext_Draw(s_ctx, n, (UINT)startVertex);
        stencilMode(3);
        ID3D11DeviceContext_Draw(s_ctx, n, (UINT)startVertex);
        stencilMode(0);
        return;
    }
    ID3D11DeviceContext_Draw(s_ctx, n, (UINT)startVertex);
}

static void d11DrawIndexedPrimitive(int primitive, int minIndex, int numVertices, int startIndex, int primCount)
{
    UINT n;
    D3D11_PRIMITIVE_TOPOLOGY t = topology(primitive, primCount, &n);
    (void)minIndex;
    (void)numVertices;
    if (primCount <= 0 || !s_indices || primitive == D8PT_TRIANGLEFAN || !bind3d())
        return;
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, t);
    ID3D11DeviceContext_IASetIndexBuffer(s_ctx, BF(s_indices)->buf, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_DrawIndexed(s_ctx, n, (UINT)startIndex, s_baseVertex);
}

static void d11Clear(int target, int zbuffer, unsigned color, float z)
{
    float c[4];
    if (!s_ctx || s_shPass || s_offTarget)
        return;
    d8fColor4(color, c);
    if (target)
        s_vrClear = color;
    if (target && s_vrPhase == 2)   /* (VR's HUD target: transparent; the colour is the eyes' background) */
        c[0] = c[1] = c[2] = c[3] = 0.0f;
    if (target)
        ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_rtv, c);
    if (zbuffer) {
        ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, z, 0);
        s_cutMarked = 0;
    }
}

/* ---- a clear of a rectangle (Direct3D 8's Clear with a rect: the original's 0x460ee0 with RHWCLEAR.useRect; the
 * split screen's second view and its gap, the 3D arrow's viewport). Direct3D 11's clears take the whole view, so a
 * rectangle that is not the whole target is drawn: a triangle over the rectangle's viewport with the colour (when
 * target) and the depth z / stencil 0 (when zbuffer) written with no test. ---- */
static const char s_clrShader[] =
    "cbuffer Clr : register(b8) { float4 clrColor; float4 clrZ; };\n"
    "float4 vsclr(uint id : SV_VertexID) : SV_Position {\n"
    "  float2 t = float2((id << 1) & 2, id & 2); return float4(t * float2(2, -2) + float2(-1, 1), clrZ.x, 1);\n"
    "}\n"
    "float4 psclr() : SV_Target { return clrColor; }\n";

static ID3D11VertexShader *s_clrVs;
static ID3D11PixelShader *s_clrPs;
static ID3D11BlendState *s_clrBlend[2];     /* the colour written / not */
static ID3D11DepthStencilState *s_clrDepth[2];  /* the depth and stencil written / not */
static ID3D11RasterizerState *s_clrRaster;
static ID3D11Buffer *s_clrCb;
static int s_clrState;              /* 0 not made yet, 1 ready, -1 failed (the whole target is cleared then) */

static void clrRelease(void)
{
    int i;
    RELEASE(s_clrVs, ID3D11VertexShader);
    RELEASE(s_clrPs, ID3D11PixelShader);
    for (i = 0; i < 2; i++) {
        RELEASE(s_clrBlend[i], ID3D11BlendState);
        RELEASE(s_clrDepth[i], ID3D11DepthStencilState);
    }
    RELEASE(s_clrRaster, ID3D11RasterizerState);
    RELEASE(s_clrCb, ID3D11Buffer);
    s_clrState = 0;
}

static int clrMake(void)
{
    D3D11_BLEND_DESC bd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_BUFFER_DESC cb;
    ID3DBlob *b;
    int i;
    if (s_clrState)
        return s_clrState > 0;
    s_clrState = -1;
    if (!(b = compileDefs(s_clrShader, sizeof(s_clrShader) - 1, NULL, "vsclr", "vs_4_0")))
        return 0;
    if (FAILED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b),
                                               NULL, &s_clrVs))) {
        ID3D10Blob_Release(b);
        return 0;
    }
    ID3D10Blob_Release(b);
    if (!(b = compileDefs(s_clrShader, sizeof(s_clrShader) - 1, NULL, "psclr", "ps_4_0")))
        return 0;
    if (FAILED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b),
                                              NULL, &s_clrPs))) {
        ID3D10Blob_Release(b);
        return 0;
    }
    ID3D10Blob_Release(b);
    for (i = 0; i < 2; i++) {
        memset(&bd, 0, sizeof(bd));
        bd.RenderTarget[0].RenderTargetWriteMask = i ? D3D11_COLOR_WRITE_ENABLE_ALL : 0;
        memset(&dd, 0, sizeof(dd));
        dd.DepthEnable = i ? TRUE : FALSE;
        dd.DepthWriteMask = i ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        dd.StencilEnable = i ? TRUE : FALSE;
        dd.StencilReadMask = 0xff;
        dd.StencilWriteMask = 0xff;
        dd.FrontFace.StencilFailOp = dd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_REPLACE;
        dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
        dd.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        dd.BackFace = dd.FrontFace;
        if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_clrBlend[i])) ||
            FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_clrDepth[i])))
            return 0;
    }
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = FALSE;
    memset(&cb, 0, sizeof(cb));
    cb.ByteWidth = 32;
    cb.Usage = D3D11_USAGE_DEFAULT;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_clrRaster)) ||
        FAILED(ID3D11Device_CreateBuffer(s_dev, &cb, NULL, &s_clrCb)))
        return 0;
    s_clrState = 1;
    return 1;
}

/* the rectangle x0, y0 .. x1, y1 (pixels of the target, the end exclusive) cleared; the whole target: d8Clear */
static void d11ClearRect(int target, int zbuffer, unsigned color, float z, int x0, int y0, int x1, int y1)
{
    static const float bf[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    D3D11_VIEWPORT vp, saved;
    UINT nvp = 1;
    float c[8];
    if (!s_ctx || s_shPass || s_offTarget)
        return;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > s_width)
        x1 = s_width;
    if (y1 > s_height)
        y1 = s_height;
    if ((x0 <= 0 && y0 <= 0 && x1 >= s_width && y1 >= s_height) || s_vrPhase == 2 || !clrMake()) {
        d11Clear(target, zbuffer, color, z);
        return;
    }
    if (x1 <= x0 || y1 <= y0 || (!target && !zbuffer))
        return;
    d8fColor4(color, c);
    c[4] = z, c[5] = c[6] = c[7] = 0.0f;
    ID3D11DeviceContext_RSGetViewports(s_ctx, &nvp, &saved);
    vp.TopLeftX = (float)x0;
    vp.TopLeftY = (float)y0;
    vp.Width = (float)(x1 - x0);
    vp.Height = (float)(y1 - y0);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_clrCb, 0, NULL, c, 0, 0);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_clrVs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 8, 1, &s_clrCb);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_clrPs, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 8, 1, &s_clrCb);
    ID3D11DeviceContext_RSSetState(s_ctx, s_clrRaster);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_clrBlend[target != 0], bf, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_clrDepth[zbuffer != 0], 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    /* back to the emulation's own state (as after SSAO's passes) */
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &saved);
    ID3D11DeviceContext_PSSetShader(s_ctx, curPs(), NULL, 0);
    s_bound = NULL;
    s_bound2d = 0;
    s_dirty = 1;
    s_xfDirty = 1;
}

static void vrFrameStart(void);

static void d11BeginScene(void)
{
    D8VIEWPORT vp = {0, 0, 0, 0, 0.0f, 1.0f};
    if (!s_ctx)
        return;
    if (s_vrOn)                     /* (VR: xrWaitFrame paces the frame; the HUD target when the race is in stereo) */
        vrFrameStart();
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, s_dsv);   /* flip model unbinds on Present */
    vp.width = (unsigned)s_width;
    vp.height = (unsigned)s_height;
    d8SetViewport(&vp);
    s_bound2d = 0;
    s_bound = NULL;
    bind2d();
    ID3D11DeviceContext_PSSetShader(s_ctx, curPs(), NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 0, 1, &s_cb);
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 1, 1, &s_cbx);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 0, 1, &s_cb);
    if (s_plCb) {                   /* (PointLights=1 only) */
        ID3D11Buffer *pl[2];
        pl[0] = s_plCb;
        pl[1] = s_plDrawCb;
        ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 4, 2, pl);
    }
    s_dirty = 1;
    s_xfDirty = 1;
}

/* ---- the modern reflections (RcCarsRe.ini Reflections=realtime / WaterFx; not in the original) ---- */

/* a render target's depth (D24S8, the AlphaCutout's stencil included) */
static int targetDepth(D8TEXTURE *t, int w, int h)
{
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)w;
    td.Height = (UINT)h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    return SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &TX(t)->depth)) &&
           SUCCEEDED(ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)TX(t)->depth, NULL, &TX(t)->dsv));
}

/* a cube render target (B8G8R8A8, a full mip chain made by d8GenerateMips) with a depth buffer of its face size */
static D8TEXTURE *d11CreateRenderCube(int size)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    D3D11_RENDER_TARGET_VIEW_DESC rv;
    D11TEX *t;
    int f;
    if (!s_dev || size < 8)
        return NULL;
    t = (D11TEX *)memCalloc(1, sizeof(D11TEX));
    if (!t)
        return NULL;
    t->b.cube = 1;
    t->b.width = t->b.height = size;
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = (UINT)size;
    td.MipLevels = 0;
    td.ArraySize = 6;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE | D3D11_RESOURCE_MISC_GENERATE_MIPS;
    memset(&sv, 0, sizeof(sv));
    sv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
    sv.TextureCube.MipLevels = (UINT)-1;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &t->tex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->tex, &sv, &t->srv)) ||
        !targetDepth(&t->b, size, size)) {
        d11ReleaseTexture(&t->b);
        return NULL;
    }
    for (f = 0; f < 6; f++) {
        memset(&rv, 0, sizeof(rv));
        rv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
        rv.Texture2DArray.MipSlice = 0;
        rv.Texture2DArray.FirstArraySlice = (UINT)f;
        rv.Texture2DArray.ArraySize = 1;
        if (FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)t->tex, &rv, &t->rtv[f]))) {
            d11ReleaseTexture(&t->b);
            return NULL;
        }
    }
    return &t->b;
}

/* a 2D render target (B8G8R8A8, one level) with a depth buffer of its size */
static D8TEXTURE *d11CreateRenderTexture(int width, int height)
{
    D3D11_TEXTURE2D_DESC td;
    D11TEX *t;
    if (!s_dev || width < 8 || height < 8)
        return NULL;
    t = (D11TEX *)memCalloc(1, sizeof(D11TEX));
    if (!t)
        return NULL;
    t->b.width = width;
    t->b.height = height;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)width;
    td.Height = (UINT)height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &t->tex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->tex, NULL, &t->srv)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)t->tex, NULL, &t->rtv[0])) ||
        !targetDepth(&t->b, width, height)) {
        d11ReleaseTexture(&t->b);
        return NULL;
    }
    return &t->b;
}

/* the following draws go into face `face` of t (0 for a 2D target), cleared to `color` and depth 1; the
 * pre-transformed 2D path and the clears are off until d8TargetEnd. The viewport is the caller's (camBegin). */
static int d11TargetBegin(D8TEXTURE *t, int face, unsigned color)
{
    ID3D11ShaderResourceView *none[D8_STAGES] = {NULL, NULL, NULL, NULL};
    float c[4];
    int s;
    if (!s_ctx || s_shPass || !t || face < 0 || face > 5 || !TX(t)->rtv[face] || !TX(t)->dsv)
        return 0;
    if (!s_offTarget) {
        s_mainRtv = s_rtv;
        s_mainDsv = s_dsv;
        s_mainCutMarked = s_cutMarked;
    }
    for (s = 0; s < D8_STAGES; s++)     /* not read while it is drawn into */
        if (s_stageTex[s] == t)
            s_stageTex[s] = NULL;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, D8_STAGES, none);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 5, D8_STAGES, none);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 9, 1, none);
    s_offTarget = t;
    s_rtv = TX(t)->rtv[face];
    s_dsv = TX(t)->dsv;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, s_dsv);
    d8fColor4(color, c);
    ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_rtv, c);
    ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    s_cutMarked = 0;
    s_dirty = 1;
    return 1;
}

/* the frame's own target again */
static void d11TargetEnd(void)
{
    if (!s_offTarget || !s_ctx)
        return;
    s_offTarget = NULL;
    s_rtv = s_mainRtv;
    s_dsv = s_mainDsv;
    s_cutMarked = s_mainCutMarked;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, s_dsv);
    d11ApplyViewport();
    s_dirty = 1;
}

/* a cube target's smaller levels from its faces */
static void d11GenerateMips(D8TEXTURE *t)
{
    if (s_ctx && t && TX(t)->srv && t->cube && TX(t)->rtv[0])
        ID3D11DeviceContext_GenerateMips(s_ctx, TX(t)->srv);
}

/* the water pass's copies of the frame: the colour single-sampled (resolved), the depth as the frame's (typeless,
 * its samples), of the target's size now */
static int waterCopies(void)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)s_width;
    td.Height = (UINT)s_height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_wColor)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_wColor, NULL, &s_wColorSrv)))
        return 0;
    td.Format = DXGI_FORMAT_R24G8_TYPELESS;
    td.SampleDesc.Count = (UINT)s_samples;
    memset(&sv, 0, sizeof(sv));
    sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    if (s_samples > 1) {
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
    } else {
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
    }
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_wDepth)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_wDepth, &sv, &s_wDepthSrv)))
        return 0;
    s_wW = s_width;
    s_wH = s_height;
    return 1;
}

/* the water pass's shader (with the depth copy multisampled or not), states and the copies of the frame */
static int waterInit(void)
{
    static const D3D_SHADER_MACRO defsMs[] = {{"WATER", "1"}, {"DEPTH_MS", "1"}, {NULL, NULL}};
    static const D3D_SHADER_MACRO defs1[] = {{"WATER", "1"}, {NULL, NULL}};
    D3D11_BLEND_DESC bd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_SAMPLER_DESC sd;
    D3D11_BUFFER_DESC cb;
    ID3DBlob *ps;
    if (s_wState > 0 && (s_wW != s_width || s_wH != s_height)) {   /* (VR: an eye's target is of another size) */
        RELEASE(s_wColorSrv, ID3D11ShaderResourceView);
        RELEASE(s_wDepthSrv, ID3D11ShaderResourceView);
        RELEASE(s_wColor, ID3D11Texture2D);
        RELEASE(s_wDepth, ID3D11Texture2D);
        if (!waterCopies()) {
            s_wState = -1;
            return 0;
        }
        logMsg("d3d8emu: water pass copies %ix%i", s_width, s_height);
    }
    if (s_wState)
        return s_wState > 0;
    s_wState = -1;
    ps = compileDefs(s_shader, sizeof(s_shader) - 1, s_samples > 1 ? defsMs : defs1, "pswater", "ps_4_1");
    if (!ps)
        return 0;
    if (FAILED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(ps), ID3D10Blob_GetBufferSize(ps),
                                              NULL, &s_wPs))) {
        ID3D10Blob_Release(ps);
        return 0;
    }
    ID3D10Blob_Release(ps);
    memset(&bd, 0, sizeof(bd));
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    memset(&cb, 0, sizeof(cb));
    cb.ByteWidth = sizeof(D8WATER);
    cb.Usage = D3D11_USAGE_DEFAULT;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_wBlend)) ||
        FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_wDepthSt)) ||
        FAILED(ID3D11Device_CreateSamplerState(s_dev, &sd, &s_wSampler)) ||
        FAILED(ID3D11Device_CreateBuffer(s_dev, &cb, NULL, &s_wCb)))
        return 0;
    if (!waterCopies())
        return 0;
    s_wState = 1;
    logMsg("d3d8emu: water pass ready (%ix%i copies, depth %s)", s_width, s_height,
           s_samples > 1 ? "multisampled" : "single-sampled");
    return 1;
}

/* the frame's colour and depth as they are now (before the sea), for the water pass; 0 when it cannot be done */
static int d11WaterCapture(void)
{
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL};
    ID3D11Texture2D *back = NULL;
    if (!s_ctx || s_offTarget || s_shPass || !waterInit())
        return 0;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 9, 3, none);
    if (s_scene) {
        if (s_samples > 1)
            ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)s_wColor, 0, (ID3D11Resource *)s_scene, 0,
                                                   DXGI_FORMAT_B8G8R8A8_UNORM);
        else
            ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_wColor, (ID3D11Resource *)s_scene);
    } else if (SUCCEEDED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back))) {
        ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_wColor, (ID3D11Resource *)back);
        ID3D11Texture2D_Release(back);
    } else {
        return 0;
    }
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_wDepth, (ID3D11Resource *)s_depth);
    return 1;
}

/* the following draws from buffers are the water pass (pswater, its blend and depth states); refl: the planar
 * reflection (NULL: none, p->color[3] should then be 0) */
static int d11WaterBegin(const D8WATER *p, D8TEXTURE *refl)
{
    ID3D11ShaderResourceView *srv[3];
    if (!s_ctx || s_wState <= 0 || s_offTarget || s_shPass)
        return 0;
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_wCb, 0, NULL, p, 0, 0);
    srv[0] = refl ? TX(refl)->srv : NULL;
    srv[1] = s_wColorSrv;
    srv[2] = s_wDepthSrv;
    ID3D11DeviceContext_PSSetShader(s_ctx, s_wPs, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 9, 3, srv);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 5, 1, &s_wSampler);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 3, 1, &s_wCb);
    s_waterOn = 1;
    s_dirty = 1;
    return 1;
}

static void d11WaterEnd(void)
{
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL};
    if (!s_ctx || !s_waterOn)
        return;
    s_waterOn = 0;
    ID3D11DeviceContext_PSSetShader(s_ctx, curPs(), NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 9, 3, none);
    s_dirty = 1;
}

/* debug aid (not in the original): the back buffer as a 24-bit BMP */
static int d11SaveBackBuffer(const char *path)
{
    ID3D11Texture2D *back = NULL, *copy = NULL;
    D3D11_TEXTURE2D_DESC td;
    D3D11_MAPPED_SUBRESOURCE m;
    BITMAPFILEHEADER fh;
    BITMAPINFOHEADER ih;
    FILE *f;
    int y, x, ok = 0, rowBytes;
    unsigned char *row;
    if (!s_swap || FAILED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
        return 0;
    ID3D11Texture2D_GetDesc(back, &td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &copy))) {
        ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)copy, (ID3D11Resource *)back);
        if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &m))) {
            rowBytes = ((int)td.Width * 3 + 3) & ~3;
            memset(&fh, 0, sizeof(fh));
            memset(&ih, 0, sizeof(ih));
            fh.bfType = 0x4d42;
            fh.bfOffBits = sizeof(fh) + sizeof(ih);
            fh.bfSize = fh.bfOffBits + (DWORD)rowBytes * td.Height;
            ih.biSize = sizeof(ih);
            ih.biWidth = (LONG)td.Width;
            ih.biHeight = (LONG)td.Height;
            ih.biPlanes = 1;
            ih.biBitCount = 24;
            row = (unsigned char *)calloc(1, (size_t)rowBytes);
            f = fopen(path, "wb");
            if (f && row) {
                fwrite(&fh, sizeof(fh), 1, f);
                fwrite(&ih, sizeof(ih), 1, f);
                for (y = (int)td.Height - 1; y >= 0; y--) {
                    const unsigned char *src = (const unsigned char *)m.pData + (size_t)y * m.RowPitch;
                    for (x = 0; x < (int)td.Width; x++) {
                        row[x * 3] = src[x * 4];
                        row[x * 3 + 1] = src[x * 4 + 1];
                        row[x * 3 + 2] = src[x * 4 + 2];
                    }
                    fwrite(row, 1, (size_t)rowBytes, f);
                }
                ok = 1;
            }
            if (f)
                fclose(f);
            free(row);
            ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)copy, 0);
        }
        ID3D11Texture2D_Release(copy);
    }
    ID3D11Texture2D_Release(back);
    return ok;
}

/* modern developer mode (`screenshot`, src\modern\devmode.c): the back buffer as top-down 32-bit BGRA rows of
 * w * 4 bytes (alpha 255), malloc'd; NULL when it can't be read */
static unsigned char *d11CopyBackBuffer(int *w, int *h)
{
    ID3D11Texture2D *back = NULL, *copy = NULL;
    D3D11_TEXTURE2D_DESC td;
    D3D11_MAPPED_SUBRESOURCE m;
    unsigned char *out = NULL;
    int y, x;
    if (!s_swap || FAILED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
        return NULL;
    ID3D11Texture2D_GetDesc(back, &td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &copy))) {
        ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)copy, (ID3D11Resource *)back);
        if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &m))) {
            out = (unsigned char *)malloc((size_t)td.Width * td.Height * 4);
            if (out)
                for (y = 0; y < (int)td.Height; y++) {
                    const unsigned char *src = (const unsigned char *)m.pData + (size_t)y * m.RowPitch;
                    unsigned char *d = out + (size_t)y * td.Width * 4;
                    memcpy(d, src, (size_t)td.Width * 4);
                    for (x = 0; x < (int)td.Width; x++)
                        d[x * 4 + 3] = 255;
                }
            ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)copy, 0);
        }
        ID3D11Texture2D_Release(copy);
    }
    ID3D11Texture2D_Release(back);
    if (out) {
        *w = (int)td.Width;
        *h = (int)td.Height;
    }
    return out;
}

/* debug aid: the frame dumps due at this Present (the front end's schedule, RCCARSRE_FRAMEDUMP) */
static void frameDump(void)
{
    d8fFrameDump(d11SaveBackBuffer);
}

/* ---- test aid (rebuild only): RCCARSRE_GPUTIME=1 measures GPU time with timestamp queries: the whole frame (Present
 * to Present) and the slots of d8GpuTimer (D8GT_SSAO, D8GT_SHADOW), logged as means every 120 frames ---- */
#define GT_RING 4
#define GT_SLOTS 3
static int s_gtOn = -1, s_gtFrame, s_gtUsed[GT_RING][GT_SLOTS], s_gtEnded[GT_RING][GT_SLOTS];
static ID3D11Query *s_gtDis[GT_RING], *s_gtTs[GT_RING][GT_SLOTS][2];
static double s_gtSum[GT_SLOTS];
static int s_gtN[GT_SLOTS], s_gtFrames;

static int gtReady(void)
{
    D3D11_QUERY_DESC qd;
    int r, s, k;
    char v[8];
    if (s_gtOn >= 0)
        return s_gtOn;
    s_gtOn = GetEnvironmentVariableA("RCCARSRE_GPUTIME", v, sizeof(v)) && atoi(v) > 0;
    if (!s_gtOn || !s_dev)
        return s_gtOn = 0;
    for (r = 0; r < GT_RING; r++) {
        qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        qd.MiscFlags = 0;
        if (FAILED(ID3D11Device_CreateQuery(s_dev, &qd, &s_gtDis[r])))
            return s_gtOn = 0;
        qd.Query = D3D11_QUERY_TIMESTAMP;
        for (s = 0; s < GT_SLOTS; s++)
            for (k = 0; k < 2; k++)
                if (FAILED(ID3D11Device_CreateQuery(s_dev, &qd, &s_gtTs[r][s][k])))
                    return s_gtOn = 0;
    }
    ID3D11DeviceContext_Begin(s_ctx, (ID3D11Asynchronous *)s_gtDis[0]);
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gtTs[0][2][0]);
    s_gtUsed[0][2] = 1;
    return 1;
}

static void d11GpuTimer(int slot, int end)
{
    int r = s_gtFrame % GT_RING;
    if (!s_ctx || slot < 0 || slot >= 2 || gtReady() <= 0)
        return;
    if (!end && s_gtUsed[r][slot])  /* (once a frame: the first begin, the last end) */
        return;
    if (end && !s_gtUsed[r][slot])
        return;
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gtTs[r][slot][end ? 1 : 0]);
    if (!end)
        s_gtUsed[r][slot] = 1;
    else
        s_gtEnded[r][slot] = 1;
}

static void gtFrameEnd(void)
{
    int r = s_gtFrame % GT_RING, s;
    if (gtReady() <= 0)
        return;
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gtTs[r][2][1]);
    s_gtEnded[r][2] = 1;
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gtDis[r]);
    s_gtFrame++;
    r = s_gtFrame % GT_RING;
    if (s_gtFrame >= GT_RING) {     /* the oldest frame of the ring: read back (waits if it is not done yet) */
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
        while (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_gtDis[r], &dj, sizeof(dj), 0) == S_FALSE)
            ;
        for (s = 0; s < GT_SLOTS; s++) {
            UINT64 a = 0, b = 0;
            if (!s_gtUsed[r][s] || !s_gtEnded[r][s])
                continue;
            while (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_gtTs[r][s][0], &a, sizeof(a), 0) == S_FALSE)
                ;
            while (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_gtTs[r][s][1], &b, sizeof(b), 0) == S_FALSE)
                ;
            if (!dj.Disjoint && dj.Frequency && b >= a) {
                s_gtSum[s] += (double)(b - a) * 1000.0 / (double)dj.Frequency;
                s_gtN[s]++;
            }
        }
        if (++s_gtFrames >= 120) {
            logMsg("d3d8emu: GPU time (120 frames): frame %.3f ms, SSAO %.3f ms (%i), shadow map %.3f ms (%i)",
                   s_gtN[2] ? s_gtSum[2] / s_gtN[2] : 0.0, s_gtN[0] ? s_gtSum[0] / s_gtN[0] : 0.0, s_gtN[0],
                   s_gtN[1] ? s_gtSum[1] / s_gtN[1] : 0.0, s_gtN[1]);
            memset(s_gtSum, 0, sizeof(s_gtSum));
            memset(s_gtN, 0, sizeof(s_gtN));
            s_gtFrames = 0;
        }
    }
    memset(s_gtUsed[r], 0, sizeof(s_gtUsed[r]));
    memset(s_gtEnded[r], 0, sizeof(s_gtEnded[r]));
    ID3D11DeviceContext_Begin(s_ctx, (ID3D11Asynchronous *)s_gtDis[r]);
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gtTs[r][2][0]);
    s_gtUsed[r][2] = 1;
}

static int vrCompose(void);

static void d11Present(void)
{
    int quad = VRQUAD_NONE;
    if (!s_swap)
        return;
    s_presentN++;
    d11TargetEnd();                  /* (never left open; the frame's views are the swap chain's) */
    if (s_vrPhase)                  /* (VR: the frame's own target again) */
        vrUse(NULL);
    finishFrame();
    if (s_vrOn && vrFrameShouldRender())
        quad = vrCompose();         /* (VR: the eyes' mirror and the HUD on the desktop, the quad's image) */
    frameDump();
    devPresent();                   /* (modern: a screenshot asked for - the -dev `screenshot`, a mod's rc.screenshot) */
    if (s_vrOn) {                   /* (VR: the runtime's frame first; the mirror never waits for a vsync) */
        int running = vrRunning();
        vrFrameEnd(s_vrWorld && s_vrEyesDone == 3, quad);
        s_vrWorld = 0;
        if (running) {
            IDXGISwapChain_Present(s_swap, 0, DXGI_PRESENT_DO_NOT_WAIT);
            gtFrameEnd();
            return;
        }
    }
    {
        HRESULT hr = IDXGISwapChain_Present(s_swap, s_vsync ? 1 : 0,
                                            !s_vsync && s_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
            d11Failed("Present", hr);
    }
    gtFrameEnd();                   /* (RCCARSRE_GPUTIME only) */
}

/* ---- SSAO (RcCarsRe.ini [Graphics] SSAO; not in the original) ----
 * In a view's own camera pass of the frame's target, from its begin (d8SsaoBegin) to the blended objects' queue
 * (d8SsaoApply, rend.c rendFlushBlended) the opaque draws write an occlusion weight into the frame's alpha (psmain:
 * a code: 128 an instance, 64 light-mapped (d8SsaoSurface), 0 .. 63 the weight: the fog factor x 0.6 .. 1 by the
 * realtime shadow's light, so that sunlit surfaces take less: the ambient part), while the blended
 * draws keep the frame's alpha (their alpha blend factors ZERO / ONE). Then: the depth copied (its samples with MSAA:
 * sample 0 is read) and the colour resolved / copied (the weights); psao at half resolution: the view space
 * position from the depth (the projection's _11 / _22 / _33 / _43), the normal from the nearer neighbours' depths,
 * 12 samples on a spiral of SsaoRadius metres (projected), each a horizon term saturate(n.v / |v| - 0.05) x a falloff
 * (1 - |v|^2 / r^2) x the receiver's weight, a third of it on a light-mapped receiver unless the sample is a dynamic
 * object (the light maps hold the level's own occlusion, not the cars' or the people's); 3 x the mean, clamped, x
 * SsaoStrength; a 9 + 9 tap bilateral blur by the linear depth; pscomp multiplies
 * the frame (blend ZERO / SRC_COLOR, rgb only) by 1 - ao, picking the half resolution texels by depth. The sky (depth
 * 1) and the reflections' passes (their own targets) are left alone; d8Clear's alpha is never read (the depth test
 * comes first). */
static const char s_aoShader[] =
    "cbuffer Ao : register(b6) { float4 aoVp; float4 aoProj; float4 aoPar; float4 aoHalf; };\n"
    /* aoVp: the viewport x, y, w, h (pixels); aoProj: _11, _22, _33, _43; aoPar: radius (m), strength, the
     * blur's direction x, y (half pixels); aoHalf: the half resolution's size, 1 / size */
    "#ifdef DEPTH_MS\n"
    "Texture2DMS<float> aoDepth : register(t12);\n"
    "float rawD(int2 p) { return aoDepth.Load(p, 0); }\n"
    "#else\n"
    "Texture2D<float> aoDepth : register(t12);\n"
    "float rawD(int2 p) { return aoDepth.Load(int3(p, 0)); }\n"
    "#endif\n"
    "Texture2D aoColor : register(t13); Texture2D<float2> aoIn : register(t14);\n"
    "struct VOut { float4 pos : SV_Position; };\n"
    "VOut vsao(uint id : SV_VertexID) {\n"
    "  VOut o; float2 t = float2((id << 1) & 2, id & 2); o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);\n"
    "  return o;\n"
    "}\n"
    /* the view distance from the depth: d = _33 + _43 / z with _33 > 1, _43 < 0 (drv3d.c perspectiveFovLH), so
     * d - _33 = _43 / z is negative and z = _43 / (d - _33) (2026-11-17: max(.., 1e-7) made every z the same) */
    "float linD(float d) { return d >= 1.0 ? 1e6 : aoProj.w / min(d - aoProj.z, -1e-7); }\n"
    "float3 viewP(int2 p) {\n"
    "  p = clamp(p, int2(aoVp.xy), int2(aoVp.xy + aoVp.zw) - 1);\n"
    "  float w = linD(rawD(p)); float2 n = (float2(p) + 0.5 - aoVp.xy) / aoVp.zw;\n"
    "  return float3((n.x * 2 - 1) * w / aoProj.x, (1 - n.y * 2) * w / aoProj.y, w);\n"
    "}\n"
    "float3 aoDec(float a) {\n"   /* psmain's code: the weight, light-mapped, an instance */
    "  float v = round(a * 255.0), dyn = v >= 128 ? 1 : 0; v -= dyn * 128;\n"
    "  float lm = v >= 64 ? 1 : 0; v -= lm * 64; return float3(v / 63.0, lm, dyn);\n"
    "}\n"
    "float2 psao(VOut i) : SV_Target {\n"
    "  int2 p = int2(i.pos.xy) * 2;\n"
    "  float3 P = viewP(p);\n"
    "  if (P.z > 1e5) return float2(0, 1e6);\n"
    "  float3 e = aoDec(aoColor.Load(int3(p, 0)).a);\n"
    "  float wFull = e.x, wStat = e.y > 0 ? 0.35 * e.x : e.x;\n"
    "  if (wFull < 0.004) return float2(0, P.z);\n"
    "  float3 l = viewP(p - int2(2, 0)), r = viewP(p + int2(2, 0)), u = viewP(p - int2(0, 2)), d = viewP(p + int2(0, 2));\n"
    "  float3 dx = abs(r.z - P.z) < abs(P.z - l.z) ? r - P : P - l;\n"
    "  float3 dy = abs(d.z - P.z) < abs(P.z - u.z) ? d - P : P - u;\n"
    "  float3 n = normalize(cross(dx, dy)); if (dot(n, P) > 0) n = -n;\n"
    "  float R = aoPar.x, R2 = R * R;\n"
    "  float rpx = R * abs(aoProj.y) * aoVp.w * 0.5 / P.z;\n"
    "  if (rpx < 1.0) return float2(0, P.z);\n"
    "  rpx = min(rpx, 160.0);\n"
    "  float jit = frac(sin(dot(float2(p), float2(12.9898, 78.233))) * 43758.5453) * 6.2831853;\n"
    "  float occ = 0;\n"
    "  [unroll] for (int k = 0; k < 12; k++) {\n"
    "    float a = (k + 0.5) / 12.0, ang = a * 43.98 + jit;\n"
    "    int2 q = clamp(p + int2(float2(cos(ang), sin(ang)) * (rpx * a + 1.0)), int2(aoVp.xy), int2(aoVp.xy + aoVp.zw) - 1);\n"
    "    float3 v = viewP(q) - P; float vv = dot(v, v);\n"
    /* an occluder that is a dynamic object darkens fully, a static one less on a light-mapped receiver (its
     * occlusion is in the light map) */
    "    float f = aoDec(aoColor.Load(int3(q, 0)).a).z > 0 ? wFull : wStat;\n"
    "    occ += saturate(1 - vv / R2) * saturate(dot(n, v) * rsqrt(vv + 1e-8) - 0.05) * f;\n"
    "  }\n"
    "  occ = saturate(occ / 12.0 * 3.0) * aoPar.y;\n"
    "  return float2(min(occ, 0.95), P.z);\n"
    "}\n"
    "float2 psblur(VOut i) : SV_Target {\n"
    "  int2 p = int2(i.pos.xy); float2 c = aoIn.Load(int3(p, 0)); if (c.y > 1e5) return c;\n"
    "  float s = c.x, ws = 1, tol = 0.03 * c.y + 0.02;\n"
    "  [unroll] for (int k = -4; k <= 4; k++) {\n"
    "    if (k == 0) continue;\n"
    "    int2 q = clamp(p + int2(aoPar.zw * k), int2(0, 0), int2(aoHalf.xy) - 1);\n"
    "    float2 t = aoIn.Load(int3(q, 0));\n"
    "    float w = exp(-k * k / 8.0) * saturate(1 - abs(t.y - c.y) / tol);\n"
    "    s += t.x * w; ws += w;\n"
    "  }\n"
    "  return float2(s / ws, c.y);\n"
    "}\n"
    "float4 pscomp(VOut i) : SV_Target {\n"
    "  int2 p = int2(i.pos.xy); float z = linD(rawD(p));\n"
    "  if (z > 1e5) return 1;\n"
    "  int2 h = p / 2, o = int2(p.x & 1 ? 1 : -1, p.y & 1 ? 1 : -1), m = int2(aoHalf.xy) - 1;\n"
    "  float2 t0 = aoIn.Load(int3(clamp(h, 0, m), 0)), t1 = aoIn.Load(int3(clamp(h + int2(o.x, 0), 0, m), 0));\n"
    "  float2 t2 = aoIn.Load(int3(clamp(h + int2(0, o.y), 0, m), 0)), t3 = aoIn.Load(int3(clamp(h + o, 0, m), 0));\n"
    "  float4 w = float4(9, 3, 3, 1) / (abs(float4(t0.y, t1.y, t2.y, t3.y) - z) + 0.01 * z + 1e-3);\n"
    "  float ao = dot(w, float4(t0.x, t1.x, t2.x, t3.x)) / dot(w, 1);\n"
    "  return float4((1 - ao).xxx, 1);\n"
    "}\n";

typedef struct CBAO {
    float vp[4], proj[4], par[4], half[4];
} CBAO;

static int s_aoState;               /* 0 not made yet, 1 ready, -1 failed */
static int s_aoDebug = -1;          /* test aid RCCARSRE_AODEBUG=1: pscomp's 1 - ao written as grey (no blend) */

static ID3D11VertexShader *s_aoVs;
static ID3D11PixelShader *s_aoPs, *s_aoBlurPs, *s_aoCompPs;
static ID3D11Buffer *s_aoCb;
static ID3D11BlendState *s_aoBlend, *s_aoNoBlend;
static ID3D11DepthStencilState *s_aoDepthSt;
static ID3D11RasterizerState *s_aoRaster;
static ID3D11Texture2D *s_aoDepth, *s_aoColor, *s_aoT[2];
static ID3D11ShaderResourceView *s_aoDepthSrv, *s_aoColorSrv, *s_aoSrv[2];
static ID3D11RenderTargetView *s_aoRtv[2];
static int s_aoHalfW, s_aoHalfH;

static void pfFree(void);           /* (tone mapping / bloom, further down) */

static void ssaoRelease(void)
{
    pfFree();
    RELEASE(s_aoVs, ID3D11VertexShader);
    RELEASE(s_aoPs, ID3D11PixelShader);
    RELEASE(s_aoBlurPs, ID3D11PixelShader);
    RELEASE(s_aoCompPs, ID3D11PixelShader);
    RELEASE(s_aoCb, ID3D11Buffer);
    RELEASE(s_aoBlend, ID3D11BlendState);
    RELEASE(s_aoNoBlend, ID3D11BlendState);
    RELEASE(s_aoDepthSt, ID3D11DepthStencilState);
    RELEASE(s_aoRaster, ID3D11RasterizerState);
    RELEASE(s_aoDepthSrv, ID3D11ShaderResourceView);
    RELEASE(s_aoColorSrv, ID3D11ShaderResourceView);
    RELEASE(s_aoSrv[0], ID3D11ShaderResourceView);
    RELEASE(s_aoSrv[1], ID3D11ShaderResourceView);
    RELEASE(s_aoRtv[0], ID3D11RenderTargetView);
    RELEASE(s_aoRtv[1], ID3D11RenderTargetView);
    RELEASE(s_aoDepth, ID3D11Texture2D);
    RELEASE(s_aoColor, ID3D11Texture2D);
    RELEASE(s_aoT[0], ID3D11Texture2D);
    RELEASE(s_aoT[1], ID3D11Texture2D);
    s_aoState = 0;
    s_aoPhase = 0;
}

static ID3D11PixelShader *aoPixel(const D3D_SHADER_MACRO *defs, const char *entry)
{
    ID3D11PixelShader *ps = NULL;
    ID3DBlob *b = compileDefs(s_aoShader, sizeof(s_aoShader) - 1, defs, entry, "ps_4_1");
    if (!b)
        return NULL;
    if (FAILED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL,
                                              &ps)))
        ps = NULL;
    ID3D10Blob_Release(b);
    return ps;
}

/* SSAO's copies of the frame (the colour resolved: the weights; the depth as the frame's) and its half resolution
 * targets, of the target's size now */
static int ssaoCopies(void)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    int k;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)s_width;
    td.Height = (UINT)s_height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_aoColor)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_aoColor, NULL, &s_aoColorSrv)))
        return 0;
    td.Format = DXGI_FORMAT_R24G8_TYPELESS;
    td.SampleDesc.Count = (UINT)s_samples;
    memset(&sv, 0, sizeof(sv));
    sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    if (s_samples > 1) {
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
    } else {
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
    }
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_aoDepth)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_aoDepth, &sv, &s_aoDepthSrv)))
        return 0;
    s_aoHalfW = (s_width + 1) / 2;
    s_aoHalfH = (s_height + 1) / 2;
    td.Width = (UINT)s_aoHalfW;
    td.Height = (UINT)s_aoHalfH;
    td.Format = DXGI_FORMAT_R16G16_FLOAT;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    for (k = 0; k < 2; k++)
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_aoT[k])) ||
            FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_aoT[k], NULL, &s_aoSrv[k])) ||
            FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_aoT[k], NULL, &s_aoRtv[k])))
            return 0;
    s_aoW = s_width;
    s_aoH = s_height;
    return 1;
}

static int ssaoInit(void)
{
    static const D3D_SHADER_MACRO defsMs[] = {{"DEPTH_MS", "1"}, {NULL, NULL}};
    const D3D_SHADER_MACRO *defs = s_samples > 1 ? defsMs : NULL;
    D3D11_BLEND_DESC bd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_BUFFER_DESC cb;
    ID3DBlob *vs;
    int k;
    if (s_aoState > 0 && (s_aoW != s_width || s_aoH != s_height)) {    /* (VR: an eye's target is of another size) */
        RELEASE(s_aoDepthSrv, ID3D11ShaderResourceView);
        RELEASE(s_aoColorSrv, ID3D11ShaderResourceView);
        RELEASE(s_aoDepth, ID3D11Texture2D);
        RELEASE(s_aoColor, ID3D11Texture2D);
        for (k = 0; k < 2; k++) {
            RELEASE(s_aoRtv[k], ID3D11RenderTargetView);
            RELEASE(s_aoSrv[k], ID3D11ShaderResourceView);
            RELEASE(s_aoT[k], ID3D11Texture2D);
        }
        if (!ssaoCopies()) {
            s_aoState = -1;
            return 0;
        }
        logMsg("d3d8emu: SSAO copies %ix%i", s_width, s_height);
    }
    if (s_aoState)
        return s_aoState > 0;
    s_aoState = -1;
    vs = compileDefs(s_aoShader, sizeof(s_aoShader) - 1, defs, "vsao", "vs_4_0");
    if (!vs)
        return 0;
    if (FAILED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(vs), ID3D10Blob_GetBufferSize(vs),
                                               NULL, &s_aoVs))) {
        ID3D10Blob_Release(vs);
        return 0;
    }
    ID3D10Blob_Release(vs);
    if (!(s_aoPs = aoPixel(defs, "psao")) || !(s_aoBlurPs = aoPixel(defs, "psblur")) ||
        !(s_aoCompPs = aoPixel(defs, "pscomp")))
        return 0;
    memset(&bd, 0, sizeof(bd));
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_COLOR;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN |
                                               D3D11_COLOR_WRITE_ENABLE_BLUE;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_aoBlend)))
        return 0;
    memset(&bd, 0, sizeof(bd));
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_aoNoBlend)))
        return 0;
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = FALSE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    memset(&cb, 0, sizeof(cb));
    cb.ByteWidth = sizeof(CBAO);
    cb.Usage = D3D11_USAGE_DEFAULT;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_aoDepthSt)) ||
        FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_aoRaster)) ||
        FAILED(ID3D11Device_CreateBuffer(s_dev, &cb, NULL, &s_aoCb)))
        return 0;
    if (!ssaoCopies())
        return 0;
    s_aoState = 1;
    logMsg("d3d8emu: SSAO ready (%ix%i, half %ix%i, depth %s)", s_width, s_height, s_aoHalfW, s_aoHalfH,
           s_samples > 1 ? "multisampled, sample 0" : "single-sampled");
    return 1;
}

/* a view's camera pass begins in the frame's target: its opaque draws write their occlusion weights */
static void d11SsaoBegin(void)
{
    int on = g_modern.ssao && s_ctx && !s_offTarget && !s_shPass && s_xf.proj[11] != 0.0f && s_vrPhase != 2;
    if (s_aoPhase != on) {
        s_aoPhase = on;
        s_dirty = 1;
    }
}

/* the occlusion of the view's opaque scene, now (before its blended objects) */
static void d11SsaoApply(float radius, float strength)
{
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL}, *srv[3];
    ID3D11Texture2D *back = NULL;
    D3D11_VIEWPORT saved, vp;
    UINT nvp = 1;
    CBAO c;
    float bf[4] = {0, 0, 0, 0};
    int k;
    if (!s_aoPhase)
        return;
    s_aoPhase = 0;
    s_dirty = 1;
    if (!s_ctx || s_offTarget || s_shPass || s_xf.proj[11] == 0.0f || !s_vp.width || !s_vp.height ||
        strength <= 0.0f || !ssaoInit())
        return;
    d11GpuTimer(D8GT_SSAO, 0);
    /* the copies */
    if (s_scene) {
        if (s_samples > 1)
            ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)s_aoColor, 0, (ID3D11Resource *)s_scene, 0,
                                                   DXGI_FORMAT_B8G8R8A8_UNORM);
        else
            ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_aoColor, (ID3D11Resource *)s_scene);
    } else if (SUCCEEDED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back))) {
        ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_aoColor, (ID3D11Resource *)back);
        ID3D11Texture2D_Release(back);
    } else {
        return;
    }
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_aoDepth, (ID3D11Resource *)s_depth);
    memset(&c, 0, sizeof(c));
    c.vp[0] = (float)s_vp.x, c.vp[1] = (float)s_vp.y, c.vp[2] = (float)s_vp.width, c.vp[3] = (float)s_vp.height;
    c.proj[0] = s_xf.proj[0], c.proj[1] = s_xf.proj[5], c.proj[2] = s_xf.proj[10], c.proj[3] = s_xf.proj[14];
    c.par[0] = radius, c.par[1] = strength;
    c.half[0] = (float)s_aoHalfW, c.half[1] = (float)s_aoHalfH;
    c.half[2] = 1.0f / (float)s_aoHalfW, c.half[3] = 1.0f / (float)s_aoHalfH;
    ID3D11DeviceContext_RSGetViewports(s_ctx, &nvp, &saved);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 3, none);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_aoVs, NULL, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_aoRaster);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_aoDepthSt, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_aoNoBlend, bf, 0xffffffffu);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 6, 1, &s_aoCb);
    /* the half resolution passes over the viewport's half */
    vp.TopLeftX = (float)(s_vp.x / 2);
    vp.TopLeftY = (float)(s_vp.y / 2);
    vp.Width = (float)((s_vp.width + 1) / 2);
    vp.Height = (float)((s_vp.height + 1) / 2);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_aoCb, 0, NULL, &c, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_aoRtv[0], NULL);
    srv[0] = s_aoDepthSrv, srv[1] = s_aoColorSrv, srv[2] = NULL;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 3, srv);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_aoPs, NULL, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    for (k = 0; k < 2; k++) {       /* the blur: across, then down */
        c.par[2] = k == 0 ? 1.0f : 0.0f, c.par[3] = k == 0 ? 0.0f : 1.0f;
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_aoCb, 0, NULL, &c, 0, 0);
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 3, none);
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_aoRtv[k == 0 ? 1 : 0], NULL);
        srv[2] = s_aoSrv[k == 0 ? 0 : 1];
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 3, srv);
        ID3D11DeviceContext_PSSetShader(s_ctx, s_aoBlurPs, NULL, 0);
        ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    }
    /* the frame x (1 - ao) */
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 3, none);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &saved);
    srv[2] = s_aoSrv[0];
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 3, srv);
    if (s_aoDebug < 0) {
        const char *e = getenv("RCCARSRE_AODEBUG");
        s_aoDebug = e && atoi(e) > 0;
        if (s_aoDebug)
            logMsg("d3d8emu: RCCARSRE_AODEBUG: the SSAO term is shown (white: none, black: full)");
    }
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_aoDebug ? s_aoNoBlend : s_aoBlend, bf, 0xffffffffu);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_aoCompPs, NULL, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    /* back to the emulation's own state */
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 3, none);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, s_dsv);
    ID3D11DeviceContext_PSSetShader(s_ctx, curPs(), NULL, 0);
    s_bound = NULL;
    s_bound2d = 0;
    s_dirty = 1;
    s_xfDirty = 1;
    d11GpuTimer(D8GT_SSAO, 1);
}

/* ---- tone mapping and bloom ([Graphics] ToneMap / Bloom; not in the original; 2026-11-18) ----
 * At the end of a view's camera pass (gmscene.c, before the HUD): the frame so far is copied (resolved), its bright
 * part goes to a quarter-resolution float target and is blurred there (two rounds: 1 and 2.5 texel steps), and the
 * view's pixels are written back: linear light, + the bloom, exposure, the tone curve, saturation, contrast, display
 * values. The frame's target stays 8 bit: the fixed-function stages clamp at 1, so the curve works on that range
 * and the bloom's sum above it. The same passes on Vulkan: shaders\postfx.frag. */
static const char s_pfShader[] =
    "cbuffer Pf : register(b6) { float4 pfVp; float4 pfSize; float4 pfPar; float4 pfPar2; };\n"
    /* pfVp: the view's viewport x, y, w, h (pixels); pfSize: 1 / the frame's size, 1 / the quarter target's size;
     * pfPar: exposure, the bloom's strength (0: none), its threshold (display value), the curve (0 none, 1 aces, 2
     * filmic, 3 reinhard); pfPar2: saturation, contrast, the blur's step x, y (quarter texels) */
    "Texture2D pfScene : register(t12); Texture2D pfIn : register(t13); SamplerState pfLin : register(s7);\n"
    "struct VOut { float4 pos : SV_Position; };\n"
    "VOut vspf(uint id : SV_VertexID) {\n"
    "  VOut o; float2 t = float2((id << 1) & 2, id & 2); o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);\n"
    "  return o;\n"
    "}\n"
    "float3 toLin(float3 c) { return pow(max(c, 0), 2.2); }\n"
    "float3 toDisp(float3 c) { return pow(saturate(c), 1.0 / 2.2); }\n"
    "float3 aces(float3 x) { return (x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14); }\n"
    "float3 hable(float3 x) { return ((x * (0.15 * x + 0.05) + 0.004) / (x * (0.15 * x + 0.5) + 0.06)) - 0.0667; }\n"
    "float4 psbright(VOut i) : SV_Target {\n"
    "  float2 uv = i.pos.xy * 4.0 * pfSize.xy, o = pfSize.xy;\n"
    "  float2 lo = (pfVp.xy + 0.5) * pfSize.xy, hi = (pfVp.xy + pfVp.zw - 0.5) * pfSize.xy;\n"
    "  float3 s = toLin(pfScene.SampleLevel(pfLin, clamp(uv + float2(-o.x, -o.y), lo, hi), 0).rgb) +\n"
    "             toLin(pfScene.SampleLevel(pfLin, clamp(uv + float2(o.x, -o.y), lo, hi), 0).rgb) +\n"
    "             toLin(pfScene.SampleLevel(pfLin, clamp(uv + float2(-o.x, o.y), lo, hi), 0).rgb) +\n"
    "             toLin(pfScene.SampleLevel(pfLin, clamp(uv + float2(o.x, o.y), lo, hi), 0).rgb);\n"
    "  s *= 0.25;\n"
    "  float l = max(s.r, max(s.g, s.b)), t = pow(pfPar.z, 2.2);\n"
    "  float k = saturate((l - t) / max(1.0 - t, 1e-3));\n"
    "  return float4(s * (k * k * (3.0 - 2.0 * k)), 1);\n"
    "}\n"
    "float4 psblur(VOut i) : SV_Target {\n"
    "  float2 uv = i.pos.xy * pfSize.zw, d = pfPar2.zw * pfSize.zw;\n"
    "  float2 lo = (floor(pfVp.xy / 4.0) + 0.5) * pfSize.zw, hi = (ceil((pfVp.xy + pfVp.zw) / 4.0) - 0.5) * pfSize.zw;\n"
    "  float3 s = pfIn.SampleLevel(pfLin, uv, 0).rgb * 0.227027;\n"
    "  s += (pfIn.SampleLevel(pfLin, clamp(uv + d * 1.0, lo, hi), 0).rgb + pfIn.SampleLevel(pfLin, clamp(uv - d * 1.0, lo, hi), 0).rgb) * 0.1945946;\n"
    "  s += (pfIn.SampleLevel(pfLin, clamp(uv + d * 2.0, lo, hi), 0).rgb + pfIn.SampleLevel(pfLin, clamp(uv - d * 2.0, lo, hi), 0).rgb) * 0.1216216;\n"
    "  s += (pfIn.SampleLevel(pfLin, clamp(uv + d * 3.0, lo, hi), 0).rgb + pfIn.SampleLevel(pfLin, clamp(uv - d * 3.0, lo, hi), 0).rgb) * 0.054054;\n"
    "  s += (pfIn.SampleLevel(pfLin, clamp(uv + d * 4.0, lo, hi), 0).rgb + pfIn.SampleLevel(pfLin, clamp(uv - d * 4.0, lo, hi), 0).rgb) * 0.016216;\n"
    "  return float4(s, 1);\n"
    "}\n"
    "float4 pscomp(VOut i) : SV_Target {\n"
    "  float4 src = pfScene.Load(int3(i.pos.xy, 0));\n"
    "  float3 c = toLin(src.rgb);\n"
    "  if (pfPar.y > 0) c += pfIn.SampleLevel(pfLin, i.pos.xy * 0.25 * pfSize.zw, 0).rgb * pfPar.y;\n"
    /* each curve is entered at the scale that leaves mid grey (0.18) where it is at Exposure 1 (aces 0.52, filmic
     * 1.5, reinhard 0.457 - solved for f(0.18 m) / f(1.6 m) = 0.18): the first try without it lifted the whole
     * picture. 1.6 x the exposed white is the display's white: room for the bloom's sum */
    "  float m = pfPar.w == 1 ? 0.52 : pfPar.w == 2 ? 1.5 : pfPar.w == 3 ? 0.457 : 1.0;\n"
    "  c *= pfPar.x * m;\n"
    "  float w = 1.6 * pfPar.x * m;\n"
    "  if (pfPar.w == 1) c = aces(c) / aces(w);\n"
    "  else if (pfPar.w == 2) c = hable(c) / hable(w);\n"
    "  else if (pfPar.w == 3) c = (c / (1 + c)) / (w / (1 + w));\n"
    "  float lum = dot(c, float3(0.2126, 0.7152, 0.0722));\n"
    "  c = lerp(lum, c, pfPar2.x);\n"
    "  c = pow(max(c, 0) / 0.18, pfPar2.y) * 0.18;\n"
    "  return float4(toDisp(c), src.a);\n"
    "}\n";

typedef struct CBPF {
    float vp[4], size[4], par[4], par2[4];
} CBPF;

static int s_pfState, s_pfW, s_pfH, s_pfQW, s_pfQH;
static ID3D11VertexShader *s_pfVs;
static ID3D11PixelShader *s_pfPs[3];
static ID3D11Texture2D *s_pfColor, *s_pfT[2];
static ID3D11ShaderResourceView *s_pfColorSrv, *s_pfSrv[2];
static ID3D11RenderTargetView *s_pfRtv[2];
static ID3D11Buffer *s_pfCb;
static ID3D11SamplerState *s_pfSmp;
static ID3D11BlendState *s_pfBlend;
static ID3D11DepthStencilState *s_pfDepthSt;
static ID3D11RasterizerState *s_pfRaster;

static void pfFreeTargets(void)
{
    int k;
    RELEASE(s_pfColorSrv, ID3D11ShaderResourceView);
    RELEASE(s_pfColor, ID3D11Texture2D);
    for (k = 0; k < 2; k++) {
        RELEASE(s_pfRtv[k], ID3D11RenderTargetView);
        RELEASE(s_pfSrv[k], ID3D11ShaderResourceView);
        RELEASE(s_pfT[k], ID3D11Texture2D);
    }
}

static void pfFree(void)
{
    int k;
    pfFreeTargets();
    for (k = 0; k < 3; k++)
        RELEASE(s_pfPs[k], ID3D11PixelShader);
    RELEASE(s_pfVs, ID3D11VertexShader);
    RELEASE(s_pfCb, ID3D11Buffer);
    RELEASE(s_pfSmp, ID3D11SamplerState);
    RELEASE(s_pfBlend, ID3D11BlendState);
    RELEASE(s_pfDepthSt, ID3D11DepthStencilState);
    RELEASE(s_pfRaster, ID3D11RasterizerState);
    s_pfState = 0;
}

static int pfTargets(void)
{
    D3D11_TEXTURE2D_DESC td;
    float zero[4] = {0, 0, 0, 0};
    int k;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)s_width;
    td.Height = (UINT)s_height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_pfColor)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_pfColor, NULL, &s_pfColorSrv)))
        return 0;
    s_pfQW = (s_width + 3) / 4;
    s_pfQH = (s_height + 3) / 4;
    td.Width = (UINT)s_pfQW;
    td.Height = (UINT)s_pfQH;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    for (k = 0; k < 2; k++) {
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_pfT[k])) ||
            FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_pfT[k], NULL, &s_pfSrv[k])) ||
            FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_pfT[k], NULL, &s_pfRtv[k])))
            return 0;
        ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_pfRtv[k], zero);
    }
    s_pfW = s_width;
    s_pfH = s_height;
    return 1;
}

static int pfInit(void)
{
    static const char *const entry[3] = {"psbright", "psblur", "pscomp"};
    D3D11_BLEND_DESC bd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_SAMPLER_DESC sd;
    D3D11_BUFFER_DESC cb;
    ID3DBlob *b;
    int k;
    if (s_pfState > 0 && (s_pfW != s_width || s_pfH != s_height)) {    /* (another target size) */
        pfFreeTargets();
        if (!pfTargets()) {
            s_pfState = -1;
            return 0;
        }
    }
    if (s_pfState)
        return s_pfState > 0;
    s_pfState = -1;
    b = compileDefs(s_pfShader, sizeof(s_pfShader) - 1, NULL, "vspf", "vs_4_0");
    if (!b)
        return 0;
    k = SUCCEEDED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b),
                                                  NULL, &s_pfVs));
    ID3D10Blob_Release(b);
    if (!k)
        return 0;
    for (k = 0; k < 3; k++) {
        b = compileDefs(s_pfShader, sizeof(s_pfShader) - 1, NULL, entry[k], "ps_4_0");
        if (!b)
            return 0;
        if (FAILED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b),
                                                  NULL, &s_pfPs[k])))
            s_pfPs[k] = NULL;
        ID3D10Blob_Release(b);
        if (!s_pfPs[k])
            return 0;
    }
    memset(&bd, 0, sizeof(bd));
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    memset(&dd, 0, sizeof(dd));
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    memset(&cb, 0, sizeof(cb));
    cb.ByteWidth = sizeof(CBPF);
    cb.Usage = D3D11_USAGE_DEFAULT;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_pfBlend)) ||
        FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_pfDepthSt)) ||
        FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_pfRaster)) ||
        FAILED(ID3D11Device_CreateSamplerState(s_dev, &sd, &s_pfSmp)) ||
        FAILED(ID3D11Device_CreateBuffer(s_dev, &cb, NULL, &s_pfCb)) || !pfTargets())
        return 0;
    s_pfState = 1;
    logMsg("d3d8emu: tone mapping / bloom ready (%ix%i, bloom %ix%i)", s_width, s_height, s_pfQW, s_pfQH);
    return 1;
}

/* a view's camera pass is complete: its picture toned, the bloom added (see above) */
static void d11PostFx(void)
{
    ID3D11ShaderResourceView *none[2] = {NULL, NULL}, *srv[2];
    ID3D11Texture2D *back = NULL;
    D3D11_VIEWPORT saved, vp;
    UINT nvp = 1;
    CBPF c;
    float bf[4] = {0, 0, 0, 0};
    int k;
    if (!s_ctx || s_offTarget || s_shPass || s_vrPhase || !s_vp.width || !s_vp.height || !pfInit())
        return;
    if (s_scene) {
        if (s_samples > 1)
            ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)s_pfColor, 0, (ID3D11Resource *)s_scene, 0,
                                                   DXGI_FORMAT_B8G8R8A8_UNORM);
        else
            ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_pfColor, (ID3D11Resource *)s_scene);
    } else if (SUCCEEDED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back))) {
        ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_pfColor, (ID3D11Resource *)back);
        ID3D11Texture2D_Release(back);
    } else {
        return;
    }
    memset(&c, 0, sizeof(c));
    c.vp[0] = (float)s_vp.x, c.vp[1] = (float)s_vp.y, c.vp[2] = (float)s_vp.width, c.vp[3] = (float)s_vp.height;
    c.size[0] = 1.0f / (float)s_width, c.size[1] = 1.0f / (float)s_height;
    c.size[2] = 1.0f / (float)s_pfQW, c.size[3] = 1.0f / (float)s_pfQH;
    c.par[0] = g_modern.exposure, c.par[1] = g_modern.bloom ? g_modern.bloomStrength : 0.0f;
    c.par[2] = g_modern.bloomThreshold, c.par[3] = (float)g_modern.toneMap;
    c.par2[0] = g_modern.saturation, c.par2[1] = g_modern.contrast;
    ID3D11DeviceContext_RSGetViewports(s_ctx, &nvp, &saved);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 2, none);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_pfVs, NULL, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_pfRaster);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_pfDepthSt, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_pfBlend, bf, 0xffffffffu);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 6, 1, &s_pfCb);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 7, 1, &s_pfSmp);
    if (c.par[1] > 0.0f) {
        /* the quarter-resolution passes over the viewport's quarter */
        vp.TopLeftX = (float)(s_vp.x / 4);
        vp.TopLeftY = (float)(s_vp.y / 4);
        vp.Width = (float)((s_vp.x + s_vp.width + 3) / 4 - s_vp.x / 4);
        vp.Height = (float)((s_vp.y + s_vp.height + 3) / 4 - s_vp.y / 4);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_pfCb, 0, NULL, &c, 0, 0);
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_pfRtv[0], NULL);
        srv[0] = s_pfColorSrv, srv[1] = NULL;
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 2, srv);
        ID3D11DeviceContext_PSSetShader(s_ctx, s_pfPs[0], NULL, 0);
        ID3D11DeviceContext_Draw(s_ctx, 3, 0);
        for (k = 0; k < 4; k++) {   /* the blur: across, down; then again with a wider step */
            float step = k < 2 ? 1.0f : 2.5f;
            c.par2[2] = (k & 1) ? 0.0f : step, c.par2[3] = (k & 1) ? step : 0.0f;
            ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_pfCb, 0, NULL, &c, 0, 0);
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 2, none);
            ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_pfRtv[(k & 1) ? 0 : 1], NULL);
            srv[1] = s_pfSrv[(k & 1) ? 1 : 0];
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 2, srv);
            ID3D11DeviceContext_PSSetShader(s_ctx, s_pfPs[1], NULL, 0);
            ID3D11DeviceContext_Draw(s_ctx, 3, 0);
        }
    }
    /* the view's pixels */
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 2, none);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &saved);
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_pfCb, 0, NULL, &c, 0, 0);
    srv[0] = s_pfColorSrv, srv[1] = s_pfSrv[0];
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 2, srv);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_pfPs[2], NULL, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    /* back to the emulation's own state */
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 12, 2, none);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, s_dsv);
    ID3D11DeviceContext_PSSetShader(s_ctx, curPs(), NULL, 0);
    s_bound = NULL;
    s_bound2d = 0;
    s_dirty = 1;
    s_xfDirty = 1;
}

/* ---- VR (RcCarsRe.ini [VR] Vr=1 / -vr, src\modern\vr.c; not in the original) ----
 * The race in stereo: each eye has its own colour / depth target (the frame's samples) of the runtime's eye size
 * that the frame's target is swapped for while gmscene.c draws the view through that eye's camera; its picture is
 * resolved and copied into the runtime's swapchain image (psvr; the soft dark edge of VrFov < 100; an sRGB view
 * gets the colour decoded, a typeless image is written as it is: either way the runtime shows the desktop's
 * bytes). The rest of the frame goes into the HUD target (transparent, the coverage in its alpha), copied into
 * the quad swapchain and laid over the left eye's picture (cropped to the window's shape) on the desktop. A frame
 * without the stereo scene is drawn as always and copied into the quad (the virtual screen). */
static const char s_vrShader[] =
    "cbuffer VrBlit : register(b7) { float4 vbRect; float4 vbCtl; };\n"
    /* vbRect: the source's uv origin and size; vbCtl: the soft edge (uv), decode to linear (an sRGB view), alpha 1 */
    "Texture2D vbSrc : register(t20); SamplerState vbLin : register(s7);\n"
    "struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "VOut vsvr(uint id : SV_VertexID) {\n"
    "  VOut o; float2 t = float2((id << 1) & 2, id & 2);\n"
    "  o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); o.uv = t; return o;\n"
    "}\n"
    "float4 psvr(VOut i) : SV_Target {\n"
    "  float4 c = vbSrc.SampleLevel(vbLin, vbRect.xy + i.uv * vbRect.zw, 0);\n"
    "  if (vbCtl.x > 0) {\n"
    "    float2 d = min(i.uv, 1 - i.uv); float e = saturate(min(d.x, d.y) / vbCtl.x);\n"
    "    c.rgb *= e * e * (3 - 2 * e);\n"
    "  }\n"
    "  if (vbCtl.z > 0) c.a = 1;\n"
    "  if (vbCtl.y > 0) c.rgb = c.rgb <= 0.04045 ? c.rgb / 12.92 : pow(abs((c.rgb + 0.055) / 1.055), 2.4);\n"
    "  return c;\n"
    "}\n";

struct VRTARGET {
    ID3D11Texture2D *col;           /* drawn into (the frame's samples) */
    ID3D11Texture2D *res;           /* its single-sampled resolve (multisampled only) */
    ID3D11Texture2D *dep;           /* its own depth (the eyes; the HUD uses the frame's) */
    ID3D11RenderTargetView *rtv;
    ID3D11ShaderResourceView *srv;  /* of res, else of col */
    ID3D11DepthStencilView *dsv;
    int w, h;
};

static VRTARGET s_vrEyeT[2], s_vrHudT;
static int s_vrBlitState, s_vrHudCut, s_vrLogged;
static ID3D11VertexShader *s_vrVs;
static ID3D11PixelShader *s_vrPs;
static ID3D11Buffer *s_vrCb;
static ID3D11SamplerState *s_vrSmp;
static ID3D11BlendState *s_vrOver;
static ID3D11RasterizerState *s_vrRs;
static ID3D11DepthStencilState *s_vrDs;
static ID3D11Texture2D *s_vrFrame;              /* the desktop frame's copy (the virtual screen) */
static ID3D11ShaderResourceView *s_vrFrameSrv;
static struct {
    ID3D11Texture2D *tex;
    ID3D11RenderTargetView *rtv;
    int lin, w, h;
} s_vrRtv[24];                                  /* views of the runtime's images */
static struct {
    ID3D11RenderTargetView *rtv;
    ID3D11DepthStencilView *dsv;
    ID3D11Texture2D *scene, *depth;
    int w, h;
} s_vrMain;                                     /* the frame's own target while another is in use */

static IDXGIAdapter *vrAdapter(const LUID *luid)
{
    IDXGIFactory1 *f = NULL;
    IDXGIAdapter1 *a = NULL;
    IDXGIAdapter *found = NULL;
    DXGI_ADAPTER_DESC1 d;
    UINT i;
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&f)))
        return NULL;
    for (i = 0; !found && SUCCEEDED(IDXGIFactory1_EnumAdapters1(f, i, &a)); i++) {
        if (SUCCEEDED(IDXGIAdapter1_GetDesc1(a, &d)) && d.AdapterLuid.LowPart == luid->LowPart &&
            d.AdapterLuid.HighPart == luid->HighPart) {
            char name[128];
            WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof(name), NULL, NULL);
            logMsg("vr: the device on adapter %u (%s)", (unsigned)i, name);
            IDXGIAdapter1_QueryInterface(a, &IID_IDXGIAdapter, (void **)&found);
        }
        IDXGIAdapter1_Release(a);
        a = NULL;
    }
    IDXGIFactory1_Release(f);
    return found;
}

static void vrTargetFree(VRTARGET *t)
{
    RELEASE(t->dsv, ID3D11DepthStencilView);
    RELEASE(t->srv, ID3D11ShaderResourceView);
    RELEASE(t->rtv, ID3D11RenderTargetView);
    RELEASE(t->dep, ID3D11Texture2D);
    RELEASE(t->res, ID3D11Texture2D);
    RELEASE(t->col, ID3D11Texture2D);
    t->w = t->h = 0;
}

static int vrTargetMake(VRTARGET *t, int w, int h, int depth)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_DEPTH_STENCIL_VIEW_DESC dv;
    if (t->col && t->w == w && t->h == h && (!depth || t->dsv))
        return 1;
    vrTargetFree(t);
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)w;
    td.Height = (UINT)h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = (UINT)s_samples;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | (s_samples > 1 ? 0 : D3D11_BIND_SHADER_RESOURCE);
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &t->col)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)t->col, NULL, &t->rtv)))
        goto fail;
    if (s_samples > 1) {
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &t->res)))
            goto fail;
    }
    if (FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)(t->res ? t->res : t->col), NULL,
                                                     &t->srv)))
        goto fail;
    if (depth) {                    /* typeless as the frame's (the water's and SSAO's copies) */
        td.Format = DXGI_FORMAT_R24G8_TYPELESS;
        td.SampleDesc.Count = (UINT)s_samples;
        td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        memset(&dv, 0, sizeof(dv));
        dv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dv.ViewDimension = s_samples > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &t->dep)) ||
            FAILED(ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)t->dep, &dv, &t->dsv)))
            goto fail;
    }
    t->w = w;
    t->h = h;
    logMsg("vr: target %i x %i%s, %i sample(s)", w, h, depth ? " with depth" : "", s_samples);
    return 1;
fail:
    if (!s_vrLogged++)
        logErr("vr: no %i x %i target", w, h);
    vrTargetFree(t);
    return 0;
}

/* the frame's target (NULL) or a VR target in its place: what the draws, the clears, the water's and SSAO's copies
 * and the viewport's clamp use */
static void vrUse(VRTARGET *t)
{
    if (!t) {
        s_rtv = s_vrMain.rtv;
        s_dsv = s_vrMain.dsv;
        s_scene = s_vrMain.scene;
        s_depth = s_vrMain.depth;
        s_width = s_vrMain.w;
        s_height = s_vrMain.h;
        s_vrPhase = 0;
    } else {
        s_rtv = t->rtv;
        s_dsv = t->dsv ? t->dsv : s_vrMain.dsv;
        s_scene = t->col;
        s_depth = t->dep ? t->dep : s_vrMain.depth;
        s_width = t->w;
        s_height = t->h;
    }
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, s_dsv);
    s_dirty = 1;
}

static int vrBlitInit(void)
{
    ID3DBlob *vs, *ps;
    D3D11_BUFFER_DESC bd;
    D3D11_SAMPLER_DESC sd;
    D3D11_BLEND_DESC bl;
    D3D11_RASTERIZER_DESC rd;
    D3D11_DEPTH_STENCIL_DESC dd;
    HRESULT hr = E_FAIL;
    if (s_vrBlitState)
        return s_vrBlitState > 0;
    s_vrBlitState = -1;
    vs = compileSrc(s_vrShader, sizeof(s_vrShader) - 1, "vsvr", "vs_4_0");
    ps = compileSrc(s_vrShader, sizeof(s_vrShader) - 1, "psvr", "ps_4_0");
    if (vs && ps) {
        hr = ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(vs), ID3D10Blob_GetBufferSize(vs),
                                             NULL, &s_vrVs);
        if (SUCCEEDED(hr))
            hr = ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(ps), ID3D10Blob_GetBufferSize(ps),
                                                NULL, &s_vrPs);
    }
    if (vs)
        ID3D10Blob_Release(vs);
    if (ps)
        ID3D10Blob_Release(ps);
    if (FAILED(hr))
        return 0;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = 32;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    memset(&bl, 0, sizeof(bl));     /* premultiplied over: the HUD on the mirror */
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = FALSE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_vrCb)) ||
        FAILED(ID3D11Device_CreateSamplerState(s_dev, &sd, &s_vrSmp)) ||
        FAILED(ID3D11Device_CreateBlendState(s_dev, &bl, &s_vrOver)) ||
        FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_vrRs)) ||
        FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_vrDs)))
        return 0;
    s_vrBlitState = 1;
    return 1;
}

/* src (its uv rectangle rect) over the whole of rtv (w x h): edge the soft dark edge, lin decode to linear, opaque
 * alpha 1, blend NULL a plain copy */
static void vrBlit(ID3D11RenderTargetView *rtv, int w, int h, ID3D11ShaderResourceView *src, const float *rect,
                   float edge, int lin, int opaque, ID3D11BlendState *blend)
{
    float cb[8], bf[4] = {0, 0, 0, 0};
    D3D11_VIEWPORT vp;
    ID3D11ShaderResourceView *none = NULL;
    cb[0] = rect[0], cb[1] = rect[1], cb[2] = rect[2], cb[3] = rect[3];
    cb[4] = edge, cb[5] = lin ? 1.0f : 0.0f, cb[6] = opaque ? 1.0f : 0.0f, cb[7] = 0.0f;
    vp.TopLeftX = vp.TopLeftY = 0.0f;
    vp.Width = (float)w;
    vp.Height = (float)h;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_vrCb, 0, NULL, cb, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(s_ctx, s_vrRs);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_vrDs, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, blend, bf, 0xffffffffu);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_vrVs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_vrPs, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 7, 1, &s_vrCb);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 20, 1, &src);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 7, 1, &s_vrSmp);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 20, 1, &none);
    s_bound = NULL;                 /* the emulation's own state again at its next draw */
    s_bound2d = 0;
    s_dirty = 1;
    s_xfDirty = 1;
}

/* a render target view of a runtime image (cached): a typeless image written as UNORM (the bytes as they are), an
 * sRGB one through its own format with the colour decoded (lin) */
static ID3D11RenderTargetView *vrRtvOf(ID3D11Texture2D *tex, int *lin, int *w, int *h)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_RENDER_TARGET_VIEW_DESC rv;
    int i, slot = -1;
    if (!tex)
        return NULL;
    for (i = 0; i < 24; i++) {
        if (s_vrRtv[i].tex == tex) {
            *lin = s_vrRtv[i].lin, *w = s_vrRtv[i].w, *h = s_vrRtv[i].h;
            return s_vrRtv[i].rtv;
        }
        if (!s_vrRtv[i].tex && slot < 0)
            slot = i;
    }
    if (slot < 0)
        return NULL;
    ID3D11Texture2D_GetDesc(tex, &td);
    memset(&rv, 0, sizeof(rv));
    *lin = 0;
    switch (td.Format) {
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        rv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        break;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        rv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        break;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        rv.Format = td.Format;
        *lin = 1;
        break;
    default:
        rv.Format = td.Format;
        break;
    }
    if (td.ArraySize > 1) {
        rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
        rv.Texture2DArray.ArraySize = 1;
    } else
        rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)tex, &rv, &s_vrRtv[slot].rtv))) {
        if (!s_vrLogged++)
            logErr("vr: no view of the runtime's image (format %d)", (int)td.Format);
        return NULL;
    }
    logMsg("vr: runtime image %u x %u, format %d, view %d%s", td.Width, td.Height, (int)td.Format, (int)rv.Format,
           *lin ? " (sRGB: the colour decoded)" : "");
    s_vrRtv[slot].tex = tex;
    s_vrRtv[slot].lin = *lin;
    s_vrRtv[slot].w = *w = (int)td.Width;
    s_vrRtv[slot].h = *h = (int)td.Height;
    return s_vrRtv[slot].rtv;
}

static void vrRelease(void)
{
    int i;
    if (s_vrPhase && s_ctx)
        vrUse(NULL);
    s_vrPhase = 0;
    s_vrWorld = 0;
    if (s_vrOn || g_modern.vr)
        vrTerm();                   /* (the runtime's images go with the session) */
    s_vrOn = 0;
    for (i = 0; i < 24; i++) {
        RELEASE(s_vrRtv[i].rtv, ID3D11RenderTargetView);
        s_vrRtv[i].tex = NULL;
    }
    vrTargetFree(&s_vrEyeT[0]);
    vrTargetFree(&s_vrEyeT[1]);
    vrTargetFree(&s_vrHudT);
    RELEASE(s_vrFrameSrv, ID3D11ShaderResourceView);
    RELEASE(s_vrFrame, ID3D11Texture2D);
    RELEASE(s_vrVs, ID3D11VertexShader);
    RELEASE(s_vrPs, ID3D11PixelShader);
    RELEASE(s_vrCb, ID3D11Buffer);
    RELEASE(s_vrSmp, ID3D11SamplerState);
    RELEASE(s_vrOver, ID3D11BlendState);
    RELEASE(s_vrRs, ID3D11RasterizerState);
    RELEASE(s_vrDs, ID3D11DepthStencilState);
    s_vrBlitState = 0;
}

/* d8BeginScene: the runtime's frame (it waits for the headset's slot), then, when the race screen shows the
 * scene with both eyes' poses, the HUD target for the frame's 2D (cleared transparent) */
static void vrFrameStart(void)
{
    float z[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (s_vrPhase)
        vrUse(NULL);
    s_vrWorld = 0;
    s_vrEyesDone = 0;
    vrFrameBegin();
    s_vrMain.rtv = s_rtv;
    s_vrMain.dsv = s_dsv;
    s_vrMain.scene = s_scene;
    s_vrMain.depth = s_depth;
    s_vrMain.w = s_width;
    s_vrMain.h = s_height;
    /* the HUD target: the screen and a band under it (VR_HUD_BAND: the 3D arrow and its brackets, cockpit.c), with
     * a depth of its own (the arrow's camera pass) */
    if (!vrFrameStereoOk() || !sceneVrWanted() || !vrTargetMake(&s_vrHudT, s_width, VR_HUD_H(s_height), 1))
        return;
    s_vrWorld = 1;
    vrUse(&s_vrHudT);
    s_vrPhase = 2;
    ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_rtv, z);
    ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    s_cutMarked = 0;
}

static int d11VrWorld(void)
{
    return s_vrWorld && s_vrPhase == 2;
}

static int d11VrEyeBegin(int eye, int w, int h)
{
    float c[4];
    if (!s_vrWorld || s_vrPhase != 2 || eye < 0 || eye > 1 || s_offTarget || s_shPass ||
        !vrTargetMake(&s_vrEyeT[eye], w, h, 1))
        return 0;
    s_vrHudCut = s_cutMarked;
    vrUse(&s_vrEyeT[eye]);
    s_vrPhase = 1;
    d8fColor4(s_vrClear | 0xff000000u, c);
    ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_rtv, c);
    ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    s_cutMarked = 0;
    return 1;
}

static void d11VrEyeEnd(int eye)
{
    static const float full[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    D8VIEWPORT vp = {0, 0, 0, 0, 0.0f, 1.0f};
    VRTARGET *t;
    ID3D11Texture2D *img;
    ID3D11RenderTargetView *rtv;
    int lin = 0, w = 0, h = 0;
    if (s_vrPhase != 1 || eye < 0 || eye > 1)
        return;
    d11TargetEnd();
    t = &s_vrEyeT[eye];
    if (t->res)
        ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)t->res, 0, (ID3D11Resource *)t->col, 0,
                                               DXGI_FORMAT_B8G8R8A8_UNORM);
    img = vrEyeImage(eye);
    if (img && vrBlitInit() && (rtv = vrRtvOf(img, &lin, &w, &h)) != NULL) {
        vrBlit(rtv, w, h, t->srv, full, vrVignette(), lin, 1, NULL);
        s_vrEyesDone |= 1 << eye;
    }
    vrEyeRelease(eye);
    vrUse(&s_vrHudT);               /* the HUD target again for the rest of the frame */
    s_vrPhase = 2;
    s_cutMarked = s_vrHudCut;
    s_bound = NULL;
    s_bound2d = 0;
    s_xfDirty = 1;
    ID3D11DeviceContext_PSSetShader(s_ctx, curPs(), NULL, 0);
    vp.width = (unsigned)s_width;
    vp.height = (unsigned)s_height;
    d8SetViewport(&vp);
}

/* d8Present (the frame's own target again, finishFrame done): the desktop's mirror and the quad's image; returns
 * the quad's kind */
static int vrCompose(void)
{
    static const float full[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    ID3D11ShaderResourceView *src;
    ID3D11Texture2D *img;
    ID3D11RenderTargetView *rtv;
    int lin = 0, w = 0, h = 0, opaque = 1, kind = VRQUAD_SCREEN, srcH = s_height;
    float rect[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    if (!vrBlitInit())
        return VRQUAD_NONE;
    if (s_vrWorld && s_vrHudT.col) {
        if (s_vrHudT.res)
            ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)s_vrHudT.res, 0,
                                                   (ID3D11Resource *)s_vrHudT.col, 0, DXGI_FORMAT_B8G8R8A8_UNORM);
        int me = vrMirrorEye();
        if (s_vrEyesDone & (1 << me)) {     /* the mirror: the left eye cropped to the window's shape, the HUD over it */
            float r[4], ea = (float)s_vrEyeT[me].w / (float)(s_vrEyeT[me].h ? s_vrEyeT[me].h : 1),
                        da = (float)s_width / (float)(s_height ? s_height : 1);
            if (da > ea)
                r[0] = 0.0f, r[2] = 1.0f, r[3] = ea / da, r[1] = (1.0f - r[3]) * 0.5f;
            else
                r[1] = 0.0f, r[3] = 1.0f, r[2] = da / ea, r[0] = (1.0f - r[2]) * 0.5f;
            vrBlit(s_backRtv, s_width, s_height, s_vrEyeT[me].srv, r, 0.0f, 0, 1, NULL);
        }
        {   /* the HUD's screen part (not its band) over the mirror */
            float top[4];
            top[0] = top[1] = 0.0f, top[2] = 1.0f;
            top[3] = vrMirrorBand() ? 1.0f : (float)s_height / (float)(s_vrHudT.h ? s_vrHudT.h : 1);
            vrBlit(s_backRtv, s_width, s_height, s_vrHudT.srv, top, 0.0f, 0, 0, s_vrOver);
        }
        src = s_vrHudT.srv;
        if (s_vrEyesDone == 3) {    /* the HUD (and a menu over the race) as a layer over the eyes (premultiplied) */
            opaque = 0;
            kind = sceneVrMenu() ? VRQUAD_MENU : VRQUAD_HUD;
            srcH = s_vrHudT.h;
        } else {                    /* (no eyes after all: the screen's part as the virtual screen) */
            rect[3] = (float)s_height / (float)(s_vrHudT.h ? s_vrHudT.h : 1);
        }
    } else {                        /* the desktop's frame as the virtual screen */
        ID3D11Texture2D *back = NULL;
        if (!s_vrFrame) {
            D3D11_TEXTURE2D_DESC td;
            memset(&td, 0, sizeof(td));
            td.Width = (UINT)s_width;
            td.Height = (UINT)s_height;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_vrFrame)) ||
                FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_vrFrame, NULL, &s_vrFrameSrv))) {
                RELEASE(s_vrFrame, ID3D11Texture2D);
                return VRQUAD_NONE;
            }
        }
        if (FAILED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
            return VRQUAD_NONE;
        ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_vrFrame, (ID3D11Resource *)back);
        ID3D11Texture2D_Release(back);
        src = s_vrFrameSrv;
    }
    img = vrQuadImage();
    rtv = img ? vrRtvOf(img, &lin, &w, &h) : NULL;
    if (rtv)                        /* (the image is as tall as the HUD target; the screen's copy takes its top) */
        vrBlit(rtv, w, srcH < h ? srcH : h, src, rect, 0.0f, lin, opaque, NULL);
    vrQuadRelease();
    return rtv ? kind : VRQUAD_NONE;
}

const D8BACKEND g_d8d3d11 = {
    "Direct3D 11", d11Init, d11Term, d11CreateTexture, d11CreateCubeTexture, d11ReleaseTexture, d11Draw, d11Clear,
    d11ClearRect, d11BeginScene, d11Present, d11SaveBackBuffer, d11CopyBackBuffer, d11CreateBuffer, d11ReleaseBuffer,
    d11UnlockBuffer, d11DrawPrimitive, d11DrawIndexedPrimitive, d11ApplyViewport, d11ShadowBegin, d11ShadowLayer,
    d11ShadowEnd, d11ShadowExtraSize, d11ShadowExtraLayer, d11ShadowStats, d11ShadowReady, d11ShadowParams,
    d11SsaoBegin, d11SsaoApply, d11GpuTimer, d11PointLightsSet, d11PointLightDraw, d11PointLightShader,
    d11ShaderRefresh, d11CreateRenderCube, d11CreateRenderTexture, d11TargetBegin, d11TargetEnd, d11GenerateMips,
    d11WaterCapture, d11WaterBegin, d11WaterEnd, d11VrWorld, d11VrEyeBegin, d11VrEyeEnd, d11PostFx};
