/* The renderer's backend interface (new code, not in the original; 2026-11-16).
 *
 * d3d8emu.c is the backend-neutral front end of the Direct3D 8 device emulation (include\d3d8emu.h): it keeps the
 * Direct3D 8 state (render states, texture stage states, the stages' textures, transforms, lights, material,
 * viewport, the stream and indices) and the modern renderer's flags in g_d8, and makes the fixed-function
 * emulation's decisions in one place: the shaders' constants (CBSTATE, CBXFORM), the blend / depth-stencil /
 * rasterizer / sampler descriptions (D8BLENDDESC .. D8SAMPLERDESC, numbered as Direct3D 11's enums, whose values
 * are Direct3D 8's), the frame dumps' schedule. A backend (D8BACKEND) owns the device, the resources, the pipeline
 * objects, the draws, the render targets and Present:
 *   - d8d3d11.c   Direct3D 11 (the default; also VR through OpenXR);
 *   - vkrender.c  Vulkan ([Display] Renderer=vulkan; vkdevice.c, vkmem.c, vkwin32.c the Win32 surface);
 * The backends' shaders compute the same thing (HLSL in d8d3d11.c, compiled for shader model 5.1 by the Direct3D 12
 * backend too; GLSL in src\render\shaders). */
#ifndef D8BE_H
#define D8BE_H

#include "d3d8emu.h"

/* the shared parts of a texture / buffer; a backend allocates its own struct with this one first */
struct D8TEXTURE {
    int cube;                       /* a cube texture (sampled with 3D coordinates) */
    int width, height;              /* render targets: their size (0 for the plain textures) */
    unsigned sum;                   /* debug aid RCCARSRE_DRAWLOG: a checksum of level 0 (0: not made) */
    /* modern texture depth (d8TexDepthAttach; not in the original) */
    struct D8TEXTURE *depth;        /* the companion: r, g the tangent normal's x, y; b the height; a the gloss */
    unsigned tdFlags;               /* D8TD_* */
    /* modern emissive texture (d8EmitAttach; a mod's <name>_emit; not in the original) */
    struct D8TEXTURE *emit;         /* its colour glows on the surface at night */
#ifdef RC_NATIVE_RENDER
    /* (native renderer, the material system, include\material.h; d8TexMaterial) the texture's material for the shaders:
     * [0] normal strength, [1] parallax height (m), [2] roughness, [3] metalness, [4] detail kind (MATD_*),
     * [5] detail strength, [6] detail repeats per metre, [7] MATF_* flags; [8] foliage wind, [9] 1: set */
    float mat[10];
    float lamp[8];                  /* (LampLights, d8TexLamp) a lamp's glass: its light's colour, 1; u0 v0 u1 v1 */
    float sss[9];                   /* (Subsurface, nsss.c) kind (0 none), strength, the colour let through; u0 v0 u1 v1 */
#endif
};

struct D8BUFFER {
    unsigned char *shadow;          /* the locked contents (Direct3D 8 buffers are written through Lock) */
    int bytes, index;
    int dirtyLo, dirtyHi;           /* the written range since the last upload */
};

typedef struct CBSTATE {            /* the pixel / vertex shaders' State constants (HLSL b0, GLSL set 0 binding 0) */
    float screen[4];                /* 2 / viewport width, 2 / viewport height, viewport x, y */
    unsigned colorOp[4], colorArg1[4], colorArg2[4];
    unsigned alphaOp[4], alphaArg1[4], alphaArg2[4];
    unsigned texIndex[4], hasTex[4];
    float tfactor[4];
    unsigned alphaTest[4];          /* enable, func, ref */
    unsigned shadowCtl[4];          /* modern shadow map: receive, the light map's stage + 1 (0 none) */
    float shadowParam[4];           /* the light left in a shadow (the cascades: D8SHADOWCASCADES in b2) */
    unsigned texGen[4];             /* per stage TEXCOORDINDEX >> 16: 0 the set, 1 / 2 / 3 camera space normal /
                                     * position / reflection vector (the 3D path) */
    unsigned texXform[4];           /* per stage TEXTURETRANSFORMFLAGS (the count in the low byte) */
    unsigned texCtl[4];             /* LOCALVIEWER, NORMALIZENORMALS */
    float fogColor[4];              /* FOGCOLOR (rgb) */
    float fogParam[4];              /* FOGSTART, FOGEND, FOGDENSITY */
    unsigned fogCtl[4];             /* FOGENABLE, FOGTABLEMODE, FOGVERTEXMODE, 1 w-friendly projection | 2 RANGEFOG */
    unsigned shInst[4];             /* modern ShadowSelf: an instance receiver, its tint from TEXTUREFACTOR, a lit car,
                                     * a character */
    float shInstP[4];               /* ShadowSelf: the instance's own depth bias (m), its filter's radius (m), the lit
                                     * car's light value */
    unsigned aoCtl[4];              /* SSAO: the opaque draws write their weight into the frame's alpha, blending on */
    float aoP[4];                   /* SSAO: the surface is light-mapped, an instance (a dynamic object) */
    /* modern texture depth (the shaders read these only when compiled with TDEPTH, i.e. an option is on) */
    unsigned tdCtl[4];              /* on, the stage with the depth map, the light map's stage + 1, the kind bits */
    float tdP[4];                   /* the draw's normal strength, detail strength, specular strength, parallax depth */
    float tdL[4];                   /* the world direction to the light (unit) */
    float tdQ[4];                   /* the detail's repeats per metre, its fade distance, parallax's fade distance */
    /* modern emissive texture (the shaders read these only with PLIGHT: the night's pass) */
    unsigned emCtl[4];              /* on, the stage whose texture has the emissive companion */
    float emP[4];                   /* its strength */
    /* modern Snow weather (src\modern\snow.c; read by every 3D pixel shader) */
    unsigned snCtl[4];              /* on (a level surface's own colour under snow), the surface is ice, foliage */
    float snP[4];                   /* the cover (0 .. 1), the slope where it starts (normal y), its sharpness, the
                                     * face normal's scale (1) */
    float snE[4];                   /* the eye in the world (the face normal is turned towards it) */
} CBSTATE;

/* tdCtl[3]'s draw bits beside the texture's D8TD_* (d3d8emu.h) */
#define D8TD_LIT 0x100              /* the draw is under Direct3D lighting: tdL is its directional light */
#define D8TD_INST 0x200             /* an instance (a dynamic object): no detail, no parallax */

#define MAX_LIGHTS 8

typedef struct CBXFORM {            /* the hardware transform and lighting of the 3D vertices (b1, binding 1) */
    float world[16], view[16], proj[16];    /* Direct3D's row vectors: v * world * view * proj */
    float matDiffuse[4], matAmbient[4], matEmissive[4], ambient[4];
    unsigned light[4];              /* lighting on, lights, diffuse source, ambient source */
    unsigned light2[4];             /* emissive source */
    float lDiffuse[MAX_LIGHTS][4], lAmbient[MAX_LIGHTS][4];
    float lPos[MAX_LIGHTS][4];      /* position, range */
    float lDir[MAX_LIGHTS][4];      /* direction (to the light, normalised), type */
    float lAtt[MAX_LIGHTS][4];      /* attenuation 0 / 1 / 2, falloff */
    float lSpot[MAX_LIGHTS][4];     /* cos(theta / 2), cos(phi / 2) */
    float shadowVP[16];             /* modern shadow map: world -> the light's axes in metres (the cascades' basis) */
    float texM[D8_STAGES][16];      /* D3DTS_TEXTURE0 .. 3 */
    float normalWV[16];             /* the normals' world-view matrix: the inverse transpose of world x view */
    float clipPlane[4];             /* modern reflections: keep dot((x, y, z, 1), plane) >= 0 ((0, 0, 0, 1): all) */
} CBXFORM;

typedef struct CBPLIGHTS {          /* the point lights' view constants (b4) */
    float pos[D8_POINTLIGHTS][4];   /* world position, range (m) */
    float col[D8_POINTLIGHTS][4];   /* colour x gain x flicker */
    float view[4];                  /* the wrap (the least N.L) */
    float dir[D8_POINTLIGHTS][4];   /* (modern Night, 2026-12-03) a spot light's direction (unit) and the cosine of its
                                     * cone's edge; (0, 0, 0, 0): a point light */
    /* (modern Night, 2026-12-04: the head lamps' shadows) a light whose col w is s + 1 takes lamp shadow s: shM[s] are
     * the columns of its world -> clip matrix (row vectors: clip.i = dot((x, y, z, 1), shM[s][i])), its depth in
     * layer shL.x + s of the shadow map; shL.y the map's texel (uv), shL.z the depth bias, shL.w the lamps */
    float shM[2][4][4];
    float shL[4];
} CBPLIGHTS;

typedef struct CBPLDRAW {           /* the point lights' draw constants (b5) */
    unsigned ctl[4];                /* on, the view's lights, the mask */
    float draw[4];                  /* the gain */
    float emis[4];                  /* the emissive colour added */
    float amb[4];                   /* (modern Night) w 1: the surface's own light is this rgb (the night's), the
                                     * lights add to it; w 0: 1 */
#ifdef RC_NATIVE_RENDER
    float lamp[4];                  /* (LampLights) a lamp's own glass shines: its light's colour, the strength (0: none) */
    float lampR[4];                 /* ... where the glass is in the picture: u0 v0 u1 v1 */
#endif
} CBPLDRAW;

/* the emulation's state, shared by the front end and the backend in use */
typedef struct D8FRONT {
    unsigned rs[D8RS_COUNT];
    unsigned tss[D8_STAGES][D8TSS_COUNT];
    D8TEXTURE *stageTex[D8_STAGES];
    int dirty;                      /* the states / constants / textures changed since the backend applied them */
    CBSTATE cb;
    CBXFORM xf;
    int xfDirty;
    D8LIGHT lights[MAX_LIGHTS];
    int lightOn[MAX_LIGHTS];
    D8MATERIAL mat;
    D8VIEWPORT vp;
    unsigned curFvf;                /* SetVertexShader: the FVF of the stream */
    D8BUFFER *stream, *indices;
    int streamStride, baseVertex;
    int width, height, vsync;       /* the frame's target (VR: an eye's / the HUD's while one is in use) */
    /* modern */
    int ghostMode;                  /* GhostAlpha (d8GhostMode): 0 off, 1 depth pre-pass, 2 the blended colour */
    float ghostAlpha;
    int stMode;                     /* AlphaCutout's stencil: 0 off, 1 mark, 2 only unmarked, 3 only marked, no z */
    int cutMark, cutIgnore, cutMarked;
    int flip;                       /* the reflections' mirrored passes: front faces counter-clockwise */
    D8TEXTURE *offTarget;           /* the reflections' render target drawn into (NULL: the frame's) */
    int shPass;                     /* the shadow map's casters are drawn */
    int aoPhase;                    /* SSAO: the opaque draws write their weights */
    int vrPhase;                    /* VR: 0 the frame's own target, 1 an eye's, 2 the HUD's */
    int waterOn;                    /* the water pass is drawn */
    int presentN;                   /* the frames presented */
    int samples;                    /* the frame's samples (1, 2, 4) */
    D8SHADOWCASCADES shc;           /* the receivers' shadow constants (b2) */
    CBPLDRAW plDraw;                /* the point lights' draw constants as last set */
    int plCount;                    /* the view's point lights */
    CBPLDRAW plWant;                /* (modern Night) the draws' constants as d8PointLightDraw asked; plDraw adds the
                                     * night's light to them per draw (d3d8emu.c nightApply) */
    int nightOn;                    /* d8NightLight: the view's 3D pass is lit by the night */
    float nightAmb[3];
    /* modern texture depth (d8TexDepth*) */
    int tdOn;                       /* an option is on: the backends compile TDEPTH and bind the depth map */
    int tdSurface;                  /* the following draws lay down a surface's own colour (drv3d.c objDraw) */
    int tdInstance;                 /* ... of an instance */
    float tdSun[3];                 /* the level's light direction (to the light) */
    /* modern Snow weather (d8Snow*, src\modern\snow.c) */
    float snowCover;                /* 0: no snow; the cover of the level's up-facing surfaces */
    int snowSurface;                /* the following draws lay down a level surface's own colour (drv3d.c) */
} D8FRONT;

extern D8FRONT g_d8;

/* the neutral pipeline descriptions; the enums' numbers are Direct3D 11's (= Direct3D 8's for the blend factors,
 * the comparisons and the address modes) */
enum { D8B_ZERO = 1, D8B_ONE, D8B_SRC_COLOR, D8B_INV_SRC_COLOR, D8B_SRC_ALPHA, D8B_INV_SRC_ALPHA, D8B_DEST_ALPHA,
       D8B_INV_DEST_ALPHA, D8B_DEST_COLOR, D8B_INV_DEST_COLOR, D8B_SRC_ALPHA_SAT, D8B_BLEND_FACTOR = 14,
       D8B_INV_BLEND_FACTOR = 15 };
enum { D8CMP_NEVER = 1, D8CMP_LESS, D8CMP_EQUAL, D8CMP_LESS_EQUAL, D8CMP_GREATER, D8CMP_NOT_EQUAL,
       D8CMP_GREATER_EQUAL, D8CMP_ALWAYS };
typedef struct D8BLENDDESC {
    int enable, src, dst, srcA, dstA;   /* the ops are always ADD */
    unsigned writeMask;             /* bits r 1, g 2, b 4, a 8 */
    float factor;                   /* the constant blend factor (all four channels) */
} D8BLENDDESC;
typedef struct D8DEPTHDESC {
    int enable, write, func;
    int stencil;                    /* AlphaCutout: 0 off, 1 mark (REPLACE, ALWAYS), 2 / 3 EQUAL; mask 1 */
    unsigned stencilRef;
} D8DEPTHDESC;
typedef struct D8RASTERDESC {
    int wire;                       /* FILLMODE wireframe (or the developer mode's `wireframe`) */
    int cull;                       /* 1 none, 2 front, 3 back (Direct3D 11's D3D11_CULL_MODE) */
    int frontCcw;
    int depthBias;                  /* Direct3D 11 units (-ZBIAS x 16) */
    float slopeBias;
} D8RASTERDESC;
typedef struct D8SAMPLERDESC {
    int aniso;                      /* anisotropic filtering, maxAniso */
    int maxAniso;
    int minLinear, magLinear, mipLinear;
    int addressU, addressV;         /* 1 wrap, 2 mirror, 3 clamp, 4 border, 5 mirror once */
    float maxLod;                   /* 0: the top level only; else no limit */
    float lodBias;
} D8SAMPLERDESC;

/* the front end's helpers for the backends */
void d8fColor4(unsigned c, float *out);
void d8fDefaults(void);
void d8fStateConstants(void);       /* g_d8.cb from the states (applyState) */
int d8fXformConstants(void);        /* g_d8.xf from the transforms / lights; 1 when it changed (upload it) */
unsigned d8fBlendKey(void);
void d8fBlendDesc(unsigned key, D8BLENDDESC *d);
unsigned d8fDepthKey(void);
void d8fDepthDesc(unsigned key, D8DEPTHDESC *d);
unsigned d8fRasterKey(void);
void d8fRasterDesc(unsigned key, D8RASTERDESC *d);
unsigned d8fSamplerKey(int stage);
void d8fSamplerDesc(int stage, D8SAMPLERDESC *d);
int d8fCutoutSplit(void);           /* a draw while d8CutoutIgnore is on: twice (stencil modes 2, then 3) */
void d8fFrameDump(int (*save)(const char *path));     /* at Present: the dumps due (RCCARSRE_FRAMEDUMP, d8DumpNextFrame) */
int d8fWriteBmp(const char *path, const unsigned char *bgra, int w, int h, int pitch);    /* 24-bit, bottom-up */

/* a backend: d8Init picks one; every call goes through it */
typedef struct D8BACKEND {
    const char *name;
    int (*init)(HWND hwnd, int width, int height, int vsync);
    void (*term)(void);
    D8TEXTURE *(*createTexture)(int width, int height, int mips, const unsigned char *const *levels);
    D8TEXTURE *(*createCubeTexture)(int size, int mips, const unsigned char *const *levels);
    void (*releaseTexture)(D8TEXTURE *t);
    void (*draw)(int primitive, const D8VERTEX *v, int count);
    void (*clear)(int target, int zbuffer, unsigned color, float z);
    void (*clearRect)(int target, int zbuffer, unsigned color, float z, int x0, int y0, int x1, int y1);
    void (*beginScene)(void);
    void (*present)(void);
    int (*saveBackBuffer)(const char *path);
    unsigned char *(*copyBackBuffer)(int *w, int *h);
    D8BUFFER *(*createBuffer)(int bytes, int index);
    void (*releaseBuffer)(D8BUFFER *b);
    void (*unlockBuffer)(D8BUFFER *b);
    void (*drawPrimitive)(int primitive, int startVertex, int primCount);
    void (*drawIndexedPrimitive)(int primitive, int minIndex, int numVertices, int startIndex, int primCount);
    void (*applyViewport)(void);
    int (*shadowBegin)(int size, int layers, const float *basis);
    void (*shadowLayer)(int layer, const float *lightView, const float *lightProj);
    void (*shadowEnd)(void);
    int (*shadowExtraSize)(int k);
    void (*shadowExtraLayer)(int k);
    int (*shadowStats)(int layer, int *covered, float *minDepth);
    int (*shadowReady)(void);       /* the map exists (d8ShadowReceive) */
    void (*shadowParams)(void);     /* g_d8.shc changed */
    void (*ssaoBegin)(void);
    void (*ssaoApply)(float radius, float strength);
    void (*gpuTimer)(int slot, int end);
    void (*pointLightsSet)(const CBPLIGHTS *d);
    void (*pointLightDraw)(void);   /* g_d8.plDraw changed */
    int (*pointLightShader)(int on);
    void (*shaderRefresh)(void);
    D8TEXTURE *(*createRenderCube)(int size);
    D8TEXTURE *(*createRenderTexture)(int width, int height);
    int (*targetBegin)(D8TEXTURE *t, int face, unsigned color);
    void (*targetEnd)(void);
    void (*generateMips)(D8TEXTURE *t);
    int (*waterCapture)(void);
    int (*waterBegin)(const D8WATER *p, D8TEXTURE *reflection);
    void (*waterEnd)(void);
    int (*vrWorld)(void);
    int (*vrEyeBegin)(int eye, int w, int h);
    void (*vrEyeEnd)(int eye);
    void (*postFx)(void);           /* a view is complete (before the HUD): tone mapping and bloom */
} D8BACKEND;

extern const D8BACKEND g_d8d3d11;   /* d8d3d11.c */
extern const D8BACKEND g_d8vulkan;  /* vkrender.c */

#endif
