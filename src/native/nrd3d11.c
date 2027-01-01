/* The native renderer of native renderer on Direct3D 11 (new code, not in the original; nr.h has the overview,
 * research\reimpl\testapp_native_render.md the design).
 * What it keeps from the emulated path (src\render\d8d3d11.c) so the picture is the same:
 * - the back buffer B8G8R8A8_UNORM (flip discard, two buffers), depth D24S8 (AntiAlias: the scene target, phase 2);
 * - the pre-transformed vertices placed with Direct3D 8's pixel centres ((x + 0.5, y + 0.5) in the viewport) and
 *   position * (1 / rhw), so the driver's own perspective stays;
 * - the stage evaluation of the original's combiners: every operation / argument the driver uses, a stage without a
 *   texture reads (0, 0, 0, 1), the result clamped after each stage, the alpha kept when the alpha operation is
 *   DISABLE, stages evaluated up to the first disabled colour operation;
 * - the 3D vertices: world, then view, then projection (row vectors); the car light as Direct3D 8's vertex lighting
 *   (camera space, the normal through the inverse transpose of world x view, not renormalised: NORMALIZENORMALS 0,
 *   0x45dd70); the generated coordinates in camera space (LOCALVIEWER 0: the eye vector (0, 0, 1)); the texture
 *   matrix applied to a (u, v, 1, 0) / (x, y, z, 1) coordinate when the stage's TEXTURETRANSFORMFLAGS has a count;
 * - Direct3D 8's table fog after the stages: f = exp(-density x w) (EXP, 0x461970) or linear, w the pixel's eye
 *   depth when the projection is a perspective one (its _34 not 0), else its depth z; colour = f c + (1 - f) FOGCOLOR;
 * - the blend factors (Direct3D 8's numbers are Direct3D 11's; colour factors on the alpha channel turned into their
 *   alpha forms), the depth bias (ZBIAS z: -16 z units and -z / 4 slope), the cull modes (D3DCULL_CW = cull the
 *   clockwise front faces) and the sampler settings (filters, address modes, the LOD bias; [Graphics] Anisotropy).
 * Different on purpose: one shader per used combiner instead of one interpreting shader; state objects by small keys;
 * static mesh buffers drawn per shader entry; 2D polygons batched.
 * Phase 2 (the modern features, nrfx.h): the anti-aliased scene target (MSAA / FXAA), the realtime shadow map, the
 * point lights / the Night weather's lamps and emissive textures, texture depth, Snow, SSAO, tone mapping / bloom,
 * Reflections=realtime's targets, WaterFx, AlphaCutout's stencil and GhostAlpha, as src\render\d8d3d11.c makes them:
 * the same targets, states and passes, and the same HLSL (nrfxhlsl.h holds d8d3d11.c's s_shader parts) - only that a
 * draw's pixel shader is generated with exactly the feature blocks its constants switch on (the emulation runs one
 * shader that branches on them). The compiled shaders are kept in RcCarsRe.shadercache beside the exe and made again
 * at the start, so a later run compiles nothing while it plays. */
#define COBJMACROS
#include <d3d11.h>
#include <dxgi1_5.h>
#include <d3dcompiler.h>
#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "modern.h"
#include "devmode.h"
#include "nr.h"
#include "nrfx.h"
#include "nperf.h"
#include "njobs.h"
#include "nwin.h"
#include "nrfxhlsl.h"
#include "nrmathlsl.h"
#include "nraindrop.h"
#include "nfieldhlsl.h"
#include "weather.h"
#include "nveg.h"
#include "nrain.h"
#include "nsmoke.h"
#include "nsss.h"
#include "nfur.h"
#include "ndirt.h"
#include "ngrid.h"
#include "ngndblend.h"
#include "nveghlsl.h"
#include "natmo.h"
#include "nskyhlsl.h"

#define RELEASE(p, T) do { if (p) { T##_Release(p); (p) = NULL; } } while (0)

struct NRTEX {                      /* D8TEXTURE first: the modern modules' handles (texture depth, the targets) */
    D8TEXTURE b;
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *srv;
    /* a render target (Reflections=realtime / WaterFx): a view per face, its own depth */
    ID3D11RenderTargetView *rtv[6];
    ID3D11Texture2D *depth;
    ID3D11DepthStencilView *dsv;
};

struct NRMESH {
    ID3D11Buffer *vb, *ib;
    ID3D11ShaderResourceView *round;    /* (Snow3D, nrMeshRound: a value a vertex, VS t52) */
    unsigned char *cpuV;
    unsigned *cpuI;
    unsigned fvf;
    int stride, nVerts, nIdx;
    int ib32;                       /* 32-bit indices (more than 65535 vertices) */
    int commits;                    /* uploads so far: a mesh uploaded again becomes a dynamic buffer */
    unsigned ihash;                 /* the indices uploaded (their hash): made again only when they changed */
    int dynamic;
};

NRPASS g_nrPass;

/* ---- the level's shadow map kept (Shadows=realtime with ShadowCasters=all; native renderer only, new code) ----
 * rtshadow.c draws the level's static meshes into the level's map of each cascade every frame (nrShadowExtraLayer
 * 0). Here those draws are only recorded; when the layer's light view / projection and the recorded draws (mesh,
 * its uploads, index range, world matrix) are exactly the previous frame's, the map already holds that picture and
 * nothing is drawn; otherwise it is cleared and the draws are made. The map's content is the same either way. */
#define LVL_LAYERS 8
typedef struct LVLDRAW {
    NRMESH *m;
    int commits, first, n;
    float world[16];
} LVLDRAW;
typedef struct LVLLIST {
    LVLDRAW *d;
    int n, cap;
} LVLLIST;
static LVLLIST s_lvlRec[LVL_LAYERS], s_lvlDone[LVL_LAYERS];
static float s_lvlVP[LVL_LAYERS][32], s_lvlDoneVP[LVL_LAYERS][32];
static int s_lvlValid[LVL_LAYERS], s_lvlSeen[LVL_LAYERS], s_lvlOn = -1, s_lvlActive = -1;
static unsigned s_lvlEpoch, s_lvlDoneEpoch[LVL_LAYERS];
static int s_lvlStatKept, s_lvlStatDrawn, s_lvlWhy[4];   /* (why drawn: not valid / epoch, view, count, list) */
static int lvlRecord(NRMESH *m, int first, int n);
static int lvlOn(void);
static void lvlFinish(void);
static int s_gtOn;                  /* (RCCARSRE_GPUTIME; defined with the GPU timer below) */
static int64_t s_cpuBindT, s_cpuMeshT, s_cpuObjT;  /* (... the CPU in bindPass, nrDrawMesh, ndrv3d objDraw: ticks) */

/* ---- the device ---- */

static ID3D11Device *s_dev;
static ID3D11DeviceContext *s_ctx;
static IDXGISwapChain *s_swap;
static ID3D11RenderTargetView *s_rtv;       /* what the draws go into: the frame's target, or a modern off-screen one */
static ID3D11DepthStencilView *s_dsv;
static ID3D11RenderTargetView *s_frameRtv;  /* the frame's target: the back buffer, or (AntiAlias) the scene target */
static ID3D11DepthStencilView *s_frameDsv;
static ID3D11RenderTargetView *s_backRtv;   /* the back buffer */
static ID3D11Texture2D *s_depth;            /* the frame's depth (typeless: the water pass and SSAO copy it) */
static ID3D11ShaderResourceView *s_depthSrv; /* depth for camera-motion reconstruction in the post-FX pass */
static ID3D11Texture2D *s_scene;
static ID3D11Texture2D *s_mbMsTex, *s_mbTex;
static DXGI_FORMAT s_mbFormat = DXGI_FORMAT_R16G16_FLOAT;
static ID3D11RenderTargetView *s_mbRtv;
static ID3D11ShaderResourceView *s_mbSrv;     /* resolved RG motion vectors for the post-FX blur pass */
static ID3D11ShaderResourceView *s_sceneSrv;    /* fxaa: the scene as a texture */
static int s_samples = 1, s_fxaa;   /* the frame's samples (1, 2, 4), the FXAA pass */
static int s_shArrayCmp;            /* feature level 10_1 up: the shadow map's array compare (ps_4_1) */
static int s_width, s_height, s_vsync, s_presentN;
static int s_vpX, s_vpY, s_vpW, s_vpH;
static int s_tgtW, s_tgtH;          /* the size of the target drawn into (the viewport is clipped to it) */
static int s_projW;                 /* the projection set last is a perspective one (_34 != 0): fog by w */

/* the constant buffers (all small; each uploaded only when its contents changed) */
typedef struct CBVIEW {             /* b0 (VS): the viewport, current and previous camera */
    float screen[4];                /* 2 / width, 2 / height, x, y of the viewport */
    float view[16], proj[16];
    float prevView[16], prevProj[16];
} CBVIEW;
typedef struct CBPASSC {            /* b1 (PS) */
    float tfactor[4], fogColor[4], fogParam[4];     /* fog start, end, density; w the alpha test's reference */
} CBPASSC;
typedef struct CBOBJ {              /* b2 (VS): current and previous world transform */
    float world[16];
    float normalWV[16];             /* the inverse transpose of world x view's 3 x 3 (rows 0 .. 2) */
    float prevWorld[16];
    float motion[4];                /* x: MotionBlur mode (1 camera, 2 object, 3 both) */
} CBOBJ;
typedef struct CBTEXM {             /* b3 (VS) */
    float texM[NR_STAGES][16];
} CBTEXM;
#define NR_LIGHTS 2
typedef struct CBLIGHT {            /* b4 (VS): the vertex lighting (directional lights only, see nrLight) */
    float ambient[4], matDiffuse[4], matAmbient[4], matEmissive[4];
    float lDir[NR_LIGHTS][4], lDiffuse[NR_LIGHTS][4], lAmbient[NR_LIGHTS][4];
    unsigned count[4];
} CBLIGHT;

typedef struct CBFXV {              /* b5 (VS, modern): the shadow map's basis (world -> the light's axes in metres),
                                     * the reflections' clip plane ((0, 0, 0, 1): none) */
    float shadowVP[16];
    float clipPlane[4];
} CBFXV;

static ID3D11Buffer *s_cbView, *s_cbPass, *s_cbObj, *s_cbTexM, *s_cbLight, *s_cbFxV, *s_cbFx;
static CBFXV s_fxV;                 /* (the copies uploaded last) */
static NRFXC s_fxC;
static CBVIEW s_persp;              /* (native renderer) the last perspective camera (nrCamera) */
static ID3D11Buffer *s_cbDfx;       /* (native renderer, nrdepthfx.h) CbDfx b11 and the copy uploaded last */
static NRDFXC s_dfxC, s_dfxCUp;
static int s_dfxCValid;
static int s_fxVValid, s_fxCValid;
static CBVIEW s_view;
static CBPASSC s_passC;
static CBOBJ s_obj;
static CBTEXM s_texM;
static CBLIGHT s_lightC;
static int s_viewDirty = 1, s_passCValid, s_objDirty = 1, s_texMDirty = 1, s_lightDirty = 1;
static float s_world[16];

#define MB_CAMERA_SLOTS 32
#define MB_OBJECT_SLOTS 32768
typedef struct MBCAMHIST { const void *key; unsigned frame; int valid; float view[16], proj[16], previousView[16], previousProj[16]; } MBCAMHIST;
typedef struct MBOBJHIST { const void *key; unsigned frame; float current[16], previous[16]; } MBOBJHIST;
static MBCAMHIST s_mbCamera[MB_CAMERA_SLOTS];
static MBOBJHIST *s_mbObjects;
static unsigned s_mbObjectCount;
static int s_mbObjectPending, s_mbObjectOverflow;
static float s_mbPostView[16], s_mbPostProj[16], s_mbPostPrevView[16], s_mbPostPrevProj[16];
static unsigned s_mbPostFrame;
static int s_mbPostValid;


/* the lights as the driver set them (nrLight / nrLightEnable) */
static struct { int type, on; float diffuse[4], ambient[4], dir[3]; } s_lights[8];
static unsigned s_ambient;

/* frame statistics (RCCARSRE_GPUTIME) */
static unsigned s_statDraws, s_stat2D, s_statBinds, s_statShaders;

/* ---- the shaders, generated per used combiner ---- */

typedef struct VSKEY {
    unsigned fvf;                   /* 0: the pre-transformed 2D vertices */
    unsigned char n;                /* the live stages */
    unsigned char lighting;
    unsigned char set[NR_STAGES], gen[NR_STAGES], xform[NR_STAGES];
    unsigned char full;             /* (modern) the full interpolants of d8d3d11.c's PSIn: the shadow's light space
                                     * position and the lit share, the world position, the shadow's normal, the clip
                                     * distance, the world normal and the eye vector */
    unsigned char lv;               /* LOCALVIEWER: the reflection of the eye ray (Reflections=realtime's cube) */
    unsigned char dfx;              /* (native renderer, DepthParticles) 1: the 2D vertex's second coordinates into tc1 */
} VSKEY;
typedef struct PSKEY {
    unsigned char n;
    unsigned char fog;              /* 0 none, 1 EXP, 2 EXP2, 3 LINEAR; + 4: by the depth z instead of w */
    unsigned char op[NR_STAGES][6];
    unsigned char tk[NR_STAGES];    /* the stage's texture: 0 none, 1 2D, 2 cube */
    unsigned short fx;              /* (modern) PF_*: the feature blocks compiled in */
    unsigned char at;               /* (modern AlphaCutout) the alpha test's D3DCMP function, 0 none */
    unsigned char gb;               /* 1: PF_GB (fx is full; this byte was the padding, so the list of nshkeys.h still fits) */
} PSKEY;
/* the pixel shader's feature blocks (d8d3d11.c psmain's, in its order): the full PSIn, the realtime shadow, the
 * point lights / the night's light, the emissive companion, texture depth, Snow, SSAO's weight, SH_ARRAY (the
 * shadow map's array compare: ps_4_1) */
enum { PF_FULL = 1, PF_SH = 2, PF_PL = 4, PF_EM = 8, PF_TD = 16, PF_SN = 32, PF_AO = 64, PF_SHA = 128,
       /* (native renderer, nrmathlsl.h) [Surfaces] Materials' texture depth, DepthParticles; 0x400 up: the other agents' */
       PF_MAT = 0x100, PF_PART = 0x200 };
#define PF_SKY 0x800                    /* (atmo, [Nature] Sky: natmohlsl.h s_skyFx*) */
#define PF_GRID 0x2000                  /* (modmat, [Surfaces] DepthGrids: ngrid.c) */
#define PF_RP 0x4000                    /* (rain, Rain3D: the drops' rings in the puddles, nrain.c nrainGroundBegin) */
#define PF_FUR 0x8000                   /* (veg, [Nature] Fur3D: nfur.c, its own draws only) */
#define PF_SSS 0x1000                   /* (veg, [Lighting] Subsurface: nsss.c) */
#define PF_GB 0x10000                   /* ([Surfaces] GroundBlend: ngndblend.c) */
#define PF_FOL 0x400                    /* (veg, [Nature] Foliage: nveghlsl.h s_vegFolPs*) */

#define SH_SLOTS 4096
/* (job: it is being made by a worker, nrshpool.h) */
typedef struct VSENT { int used; VSKEY k; ID3D11VertexShader *vs; ID3D11InputLayout *layout; struct SHJOB *job; } VSENT;
typedef struct PSENT { int used; PSKEY k; ID3D11PixelShader *ps; struct SHJOB *job; } PSENT;
static VSENT *s_vsCache;
static PSENT *s_psCache;
static int s_nVs, s_nPs;

static const char s_common[] =
    "cbuffer CbView : register(b0) { float4 screen; row_major float4x4 view; row_major float4x4 proj; row_major float4x4 prevView; row_major float4x4 prevProj; };\n"
    "cbuffer CbPass : register(b1) { float4 tfactor; float4 fogColor; float4 fogParam; };\n"
    "cbuffer CbObj : register(b2) { row_major float4x4 world; row_major float4x4 normalWV; row_major float4x4 prevWorld; float4 motion; };\n"
    "cbuffer CbTexM : register(b3) { row_major float4x4 texM[4]; };\n"
    "cbuffer CbLight : register(b4) { float4 ambient; float4 matDiffuse; float4 matAmbient; float4 matEmissive;\n"
    "  float4 lDir[2]; float4 lDiffuse[2]; float4 lAmbient[2]; uint4 lCount; };\n"
    "Texture2D t0 : register(t0); Texture2D t1 : register(t1); Texture2D t2 : register(t2); Texture2D t3 : register(t3);\n"
    "TextureCube c0 : register(t4); TextureCube c1 : register(t5); TextureCube c2 : register(t6);\n"
    "TextureCube c3 : register(t7);\n"
    "SamplerState s0 : register(s0); SamplerState s1 : register(s1); SamplerState s2 : register(s2);\n"
    "SamplerState s3 : register(s3);\n"
    "float4 tcOf(float v) { return float4(v, 1, 0, 0); }\n"
    "float4 tcOf(float2 v) { return float4(v, 1, 0); }\n"
    "float4 tcOf(float3 v) { return float4(v, 1); }\n"
    "float4 tcOf(float4 v) { return v; }\n";
/* the interpolants: the original's (the colour, the stages' coordinates), or (modern) d8d3d11.c's whole PSIn */
static const char s_psInMin[] =
    "struct PSIn { float4 pos : SV_Position; float4 col : COLOR; float4 tc0 : TEXCOORD0; float4 tc1 : TEXCOORD1;\n"
    "  float4 tc2 : TEXCOORD2; float4 tc3 : TEXCOORD3; noperspective float2 motion : TEXCOORD9; };\n";
static const char s_psInFull[] =
    "struct PSIn { float4 pos : SV_Position; float4 col : COLOR; float4 tc0 : TEXCOORD0; float4 tc1 : TEXCOORD1;\n"
    "  float4 tc2 : TEXCOORD2; float4 tc3 : TEXCOORD3; float4 spos : TEXCOORD4; float4 wpos : TEXCOORD5;\n"
    "  float4 aux : TEXCOORD6; float clip : SV_ClipDistance0; float3 wn : TEXCOORD7; float3 wv : TEXCOORD8; noperspective float2 motion : TEXCOORD9; };\n";
static const char s_vsFx[] =
    "cbuffer CbFxV : register(b5) { row_major float4x4 shadowVP; float4 clipPlane; };\n";

typedef struct SBUF { char *p; size_t n, cap; } SBUF;

static void sb(SBUF *b, const char *fmt, ...)
{
    va_list ap;
    int k;
    if (b->cap - b->n < 512) {
        size_t cap = b->cap ? b->cap * 2 : 8192;
        char *q = (char *)realloc(b->p, cap);
        if (!q)
            return;
        b->p = q;
        b->cap = cap;
    }
    va_start(ap, fmt);
    k = _vsnprintf(b->p + b->n, b->cap - b->n - 1, fmt, ap);
    va_end(ap);
    if (k > 0)
        b->n += (size_t)k;
    b->p[b->n] = 0;
}

/* a long text appended as it is (the feature blocks are longer than sb's step) */
static void sbs(SBUF *b, const char *text)
{
    size_t n = strlen(text);
    if (b->cap - b->n < n + 1) {
        size_t cap = b->cap ? b->cap : 8192;
        char *q;
        while (cap - b->n < n + 1)
            cap *= 2;
        q = (char *)realloc(b->p, cap);
        if (!q)
            return;
        b->p = q;
        b->cap = cap;
    }
    memcpy(b->p + b->n, text, n + 1);
    b->n += n;
}

static unsigned hashBytes(const void *p, size_t n)
{
    const unsigned char *b = (const unsigned char *)p;
    unsigned h = 2166136261u;
    while (n--)
        h = (h ^ *b++) * 16777619u;
    return h;
}

/* ---- the compiled shaders kept on disk (RcCarsRe.shadercache beside the exe; new code): every compile is written
 * there with its source's hash, and a shader whose source hashes the same later is taken from it instead of being
 * compiled; the generated vertex / pixel shaders are also made at the start (their keys are kept with them, the
 * source made again from the key must hash the same), so a run after the first compiles nothing while it plays ---- */
typedef struct SCREC { unsigned kind, keyLen; unsigned char key[40]; unsigned long long hash; void *blob; unsigned len; } SCREC;
#define SC_MAGIC 0x3143534eu        /* "NSC1" */
static SCREC *s_sc;
static int s_scN, s_scCap, s_scLoaded;
static char s_scPath[MAX_PATH];
static CRITICAL_SECTION s_scCs;     /* (the workers compile too: the records and the file) */
static int s_scCsMade;
static __declspec(thread) int s_shQuiet;    /* (a guess ahead that does not compile is no error) */
#define SC_FILE_MAX (48u << 20)     /* larger, the oldest records go until half of it is left */

static unsigned long long hash64(const char *src, size_t len, const char *entry, const char *target)
{
    unsigned long long h = 14695981039346656037ull;
    const char *parts[3];
    size_t lens[3];
    int k;
    size_t i;
    parts[0] = src, lens[0] = len;
    parts[1] = entry, lens[1] = strlen(entry) + 1;
    parts[2] = target, lens[2] = strlen(target) + 1;
    for (k = 0; k < 3; k++)
        for (i = 0; i < lens[k]; i++)
            h = (h ^ (unsigned char)parts[k][i]) * 1099511628211ull;
    return h;
}

static void scAdd(unsigned kind, const void *key, unsigned keyLen, unsigned long long hash, const void *blob,
                  unsigned len)
{
    SCREC *r;
    if (s_scN == s_scCap) {
        int cap = s_scCap ? s_scCap * 2 : 256;
        SCREC *q = (SCREC *)realloc(s_sc, (size_t)cap * sizeof(SCREC));
        if (!q)
            return;
        s_sc = q;
        s_scCap = cap;
    }
    r = &s_sc[s_scN];
    memset(r, 0, sizeof(*r));
    r->blob = malloc(len);
    if (!r->blob)
        return;
    memcpy(r->blob, blob, len);
    r->kind = kind;
    r->keyLen = keyLen > sizeof(r->key) ? (unsigned)sizeof(r->key) : keyLen;
    if (key)
        memcpy(r->key, key, r->keyLen);
    r->hash = hash;
    r->len = len;
    s_scN++;
}

/* one record as the file has it, malloc'ed */
static unsigned char *scBytes(const SCREC *r, size_t *n)
{
    unsigned char *b, *q;
    unsigned head[2];
    *n = sizeof(head) + r->keyLen + sizeof(r->hash) + sizeof(r->len) + r->len;
    if (!(b = (unsigned char *)malloc(*n)))
        return NULL;
    head[0] = r->kind;
    head[1] = r->keyLen;
    q = b;
    memcpy(q, head, sizeof(head)), q += sizeof(head);
    memcpy(q, r->key, r->keyLen), q += r->keyLen;
    memcpy(q, &r->hash, sizeof(r->hash)), q += sizeof(r->hash);
    memcpy(q, &r->len, sizeof(r->len)), q += sizeof(r->len);
    memcpy(q, r->blob, r->len);
    return b;
}

/* the whole file again from the records (a torn or too large one): a file of another name first, then the change */
static void scRewrite(void)
{
    char tmp[MAX_PATH + 8];
    unsigned hdr[2];
    FILE *f;
    int i, ok;
    _snprintf(tmp, sizeof(tmp), "%s.tmp", s_scPath);
    if (!(f = fopen(tmp, "wb")))
        return;
    hdr[0] = SC_MAGIC;
    hdr[1] = (unsigned)ID3D11Device_GetFeatureLevel(s_dev);
    ok = fwrite(hdr, sizeof(hdr), 1, f) == 1;
    for (i = 0; i < s_scN && ok; i++) {
        size_t n;
        unsigned char *b = scBytes(&s_sc[i], &n);
        ok = b && fwrite(b, n, 1, f) == 1;
        free(b);
    }
    ok = !fclose(f) && ok;
    if (!ok || !MoveFileExA(tmp, s_scPath, MOVEFILE_REPLACE_EXISTING))
        DeleteFileA(tmp);
}

/* the file's records (a header with the device's feature level: another level starts the file again) */
static void scLoad(void)
{
    FILE *f;
    unsigned hdr[2];
    char *slash;
    long size = 0, good = 0;
    if (s_scLoaded)
        return;
    s_scLoaded = 1;
    if (!GetModuleFileNameA(NULL, s_scPath, MAX_PATH))
        return;
    slash = strrchr(s_scPath, '\\');
    if (!slash || (size_t)(slash - s_scPath) + 24 >= MAX_PATH) {
        s_scPath[0] = 0;
        return;
    }
    strcpy(slash + 1, "RcCarsRe.shadercache");
    f = fopen(s_scPath, "rb");
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fread(hdr, sizeof(hdr), 1, f) == 1 && hdr[0] == SC_MAGIC &&
        hdr[1] == (unsigned)ID3D11Device_GetFeatureLevel(s_dev)) {
        for (good = ftell(f);; good = ftell(f)) {
            unsigned head[2], len;
            unsigned char key[40];
            unsigned long long hash;
            void *blob;
            if (fread(head, sizeof(head), 1, f) != 1 || head[0] > 2 || head[1] > sizeof(key) ||
                (head[1] && fread(key, head[1], 1, f) != 1) || fread(&hash, sizeof(hash), 1, f) != 1 ||
                fread(&len, sizeof(len), 1, f) != 1 || len > (1u << 22))
                break;
            blob = malloc(len);
            if (!blob || fread(blob, len, 1, f) != 1) {
                free(blob);
                break;
            }
            scAdd(head[0], key, head[1], hash, blob, len);
            free(blob);
        }
        fclose(f);
        if ((unsigned)size > SC_FILE_MAX || good != size) {
            unsigned drop = 0;
            int k = 0, i;
            while (k < s_scN && (unsigned)size > SC_FILE_MAX && (unsigned)good - drop > SC_FILE_MAX / 2)
                drop += s_sc[k++].len + 60;
            for (i = 0; i < k; i++)
                free(s_sc[i].blob);
            memmove(s_sc, s_sc + k, (size_t)(s_scN - k) * sizeof(SCREC));
            s_scN -= k;
            logMsg("native: shader cache: %ld of %ld bytes are whole, %i old record(s) dropped, written again", good, size, k);
            scRewrite();
        }
    } else {
        fclose(f);
        DeleteFileA(s_scPath);      /* (another device or an old format: made again) */
    }
}

/* a record at the file's end, in one write (another copy of the game may write there too) */
static void scSave(const SCREC *r)
{
    HANDLE h;
    DWORD w;
    size_t n;
    unsigned char *b;
    LARGE_INTEGER size;
    if (!s_scPath[0] || !(b = scBytes(r, &n)))
        return;
    h = CreateFileA(s_scPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        if (GetFileSizeEx(h, &size) && size.QuadPart == 0) {
            unsigned hdr[2];
            hdr[0] = SC_MAGIC;
            hdr[1] = (unsigned)ID3D11Device_GetFeatureLevel(s_dev);
            WriteFile(h, hdr, sizeof(hdr), &w, NULL);
        }
        WriteFile(h, b, (DWORD)n, &w, NULL);
        CloseHandle(h);
    }
    free(b);
}

static void scFree(void)
{
    int i;
    for (i = 0; i < s_scN; i++)
        free(s_sc[i].blob);
    free(s_sc);
    s_sc = NULL;
    s_scN = s_scCap = 0;
    s_scLoaded = 0;
}

/* the compiled code of src (kind 1 a generated vertex shader, 2 a pixel shader with its key; 0 another): from the
 * cache when the same source was compiled before, else compiled and kept. Any thread. */
static ID3DBlob *compileKeyed(const char *src, size_t len, const char *entry, const char *target, unsigned kind,
                              const void *key, unsigned keyLen)
{
    ID3DBlob *code = NULL, *err = NULL;
    unsigned long long h = hash64(src, len, entry, target);
    long long npT = nperfNow();     /* (RCCARSRE_FRAMELOG) */
    const void *blob = NULL;        /* (a record's code stays where it is until scFree) */
    unsigned blobLen = 0;
    int i;
    EnterCriticalSection(&s_scCs);
    scLoad();
    for (i = 0; i < s_scN; i++)
        if (s_sc[i].hash == h) {
            blob = s_sc[i].blob;
            blobLen = s_sc[i].len;
            break;
        }
    LeaveCriticalSection(&s_scCs);
    if (blob && SUCCEEDED(D3DCreateBlob(blobLen, &code))) {
        memcpy(ID3D10Blob_GetBufferPointer(code), blob, blobLen);
        return code;
    }
    { extern unsigned g_hitchCount[4]; g_hitchCount[2]++; }    /* (RCCARSRE_HITCHLOG, gmwin.c) */
    if (FAILED(D3DCompile(src, len, "native", NULL, NULL, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code,
                          &err))) {
        if (s_shQuiet)
            logLevel(6, "native: shader %s (made ahead): %s\n", entry, err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "?");
        else
            logErr("native: shader %s: %s", entry, err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "?");
        if (err)
            ID3D10Blob_Release(err);
        return NULL;
    }
    if (err)
        ID3D10Blob_Release(err);
    if (npT) {
        char nm[72];
        if (kind == 2)
            _snprintf(nm, sizeof(nm), "ps fx 0x%x at %i fog %i n %i", ((const PSKEY *)key)->fx, ((const PSKEY *)key)->at,
                      ((const PSKEY *)key)->fog, ((const PSKEY *)key)->n);
        else if (kind == 1)
            _snprintf(nm, sizeof(nm), "vs fvf 0x%x n %i full %i dfx %i", ((const VSKEY *)key)->fvf, ((const VSKEY *)key)->n,
                      ((const VSKEY *)key)->full, ((const VSKEY *)key)->dfx);
        else
            _snprintf(nm, sizeof(nm), "%s", entry);
        nm[sizeof(nm) - 1] = 0;
        nperfAdd(NP_SHADER, nm, npT);
    }
    s_statShaders++;
    EnterCriticalSection(&s_scCs);
    i = s_scN;
    scAdd(kind, key, keyLen, h, ID3D10Blob_GetBufferPointer(code), (unsigned)ID3D10Blob_GetBufferSize(code));
    if (s_scN > i)
        scSave(&s_sc[i]);
    LeaveCriticalSection(&s_scCs);
    return code;
}

static ID3DBlob *compileHlsl(const char *src, size_t len, const char *entry, const char *target)
{
    return compileKeyed(src, len, entry, target, 0, NULL, 0);
}

/* the vertex input of an FVF (D3DFVF_XYZ, NORMAL 0x10, DIFFUSE 0x40, SPECULAR 0x80 skipped, 0 .. 4 coordinate sets of
 * 1 .. 4 floats: the size bits 16 + 2 i) */
static int fvfLayout(unsigned fvf, D3D11_INPUT_ELEMENT_DESC *el, SBUF *b, int *nTexOut, int *hasN, int *hasD)
{
    static const char *const names[4] = {"float2", "float3", "float4", "float"};
    static const DXGI_FORMAT fmts[4] = {DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32B32_FLOAT,
                                        DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32_FLOAT};
    static const UINT bytes[4] = {8, 12, 16, 4};
    int n = 0, i, nTex = (int)(fvf >> 8 & 0xf);
    UINT off = 12;
    memset(el, 0, sizeof(*el) * 8);
    el[n].SemanticName = "POSITION";
    el[n].Format = DXGI_FORMAT_R32G32B32_FLOAT;
    el[n++].AlignedByteOffset = 0;
    sb(b, "struct VSIn { float3 pos : POSITION;\n");
    *hasN = (fvf & 0x10) != 0;
    *hasD = (fvf & 0x40) != 0;
    if (*hasN) {
        el[n].SemanticName = "NORMAL";
        el[n].Format = DXGI_FORMAT_R32G32B32_FLOAT;
        el[n++].AlignedByteOffset = off;
        off += 12;
        sb(b, "  float3 nrm : NORMAL;\n");
    }
    if (*hasD) {
        el[n].SemanticName = "COLOR";
        el[n].Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        el[n++].AlignedByteOffset = off;
        off += 4;
        sb(b, "  float4 col : COLOR0;\n");
    }
    if (fvf & 0x80)
        off += 4;
    for (i = 0; i < nTex && i < 4; i++) {
        unsigned sz = fvf >> (16 + 2 * i) & 3;
        el[n].SemanticName = "TEXCOORD";
        el[n].SemanticIndex = (UINT)i;
        el[n].Format = fmts[sz];
        el[n++].AlignedByteOffset = off;
        off += bytes[sz];
        sb(b, "  %s t%d : TEXCOORD%d;\n", names[sz], i, i);
    }
    sb(b, "};\n");
    *nTexOut = nTex > 4 ? 4 : nTex;
    return n;
}

/* (veg, Foliage) alpha to coverage by SV_Coverage: with MSAA and shader model 4.1 */
static int folCoverage(void)
{
    return s_samples > 1 && s_shArrayCmp;
}

/* the pixel shader model of key k: 4.1 for the array compare and for SV_Coverage */
static const char *psTarget(const PSKEY *k)
{
    if (k->fx & (PF_RP | PF_FUR))
        return "ps_5_0";
    return (k->fx & PF_SHA) || ((k->fx & PF_FOL) && k->at && folCoverage()) ? "ps_4_1" : "ps_4_0";
}

/* the vertex shader of key k: its source into b, its input layout into el (the count returned) */
static int genVS(const VSKEY *k, SBUF *b, D3D11_INPUT_ELEMENT_DESC *el)
{
    int nEl, s;
    sbs(b, s_common);
    sbs(b, s_vsFx);
    sbs(b, k->full ? s_psInFull : s_psInMin);
    if (!k->fvf) {
        /* the driver's pre-transformed vertices: Direct3D 8's pixel centres, x / y / z times 1 / rhw */
        memset(el, 0, sizeof(*el) * 8);
        el[0].SemanticName = "POSITION";
        el[0].Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        el[1].SemanticName = "COLOR";
        el[1].Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        el[1].AlignedByteOffset = 16;
        el[2].SemanticName = "TEXCOORD";
        el[2].Format = DXGI_FORMAT_R32G32_FLOAT;
        el[2].AlignedByteOffset = 20;
        el[3].SemanticName = "TEXCOORD";
        el[3].SemanticIndex = 1;
        el[3].Format = DXGI_FORMAT_R32G32_FLOAT;
        el[3].AlignedByteOffset = 28;
        nEl = 4;
        sb(b, "struct VSIn { float4 pos : POSITION; float4 col : COLOR; float2 uv0 : TEXCOORD0; float2 uv1 : TEXCOORD1; };\n"
              "PSIn vsmain(VSIn i) {\n  PSIn o; float w = 1.0 / i.pos.w;\n"
              "  o.pos = float4(((i.pos.x + 0.5 - screen.z) * screen.x - 1.0) * w, (1.0 - (i.pos.y + 0.5 - screen.w) * screen.y) * w,\n"
              "                 i.pos.z * w, w);\n"
              "  o.col = i.col.zyxw; o.tc0 = 0; o.tc1 = 0; o.tc2 = 0; o.tc3 = 0; o.motion = 0;\n");
        if (k->full)                /* (d8d3d11.c vsmain: no world position, normal, shadow, clip) */
            sb(b, "  o.spos = 0; o.wpos = 0; o.aux = float4(0, 0, 0, 1); o.clip = 1; o.wn = 0; o.wv = 0;\n");
        for (s = 0; s < k->n; s++)
            if (k->set[s] <= 1)
                sb(b, "  o.tc%d = float4(i.uv%d, 0, 0);\n", s, k->set[s]);
        if (k->dfx & 1)             /* (DepthParticles: the quad's offsets from its centre) */
            sbs(b, "  o.tc1 = float4(i.uv1, 0, 0);\n");
        sb(b, "  return o;\n}\n");
    } else {
        int nTex, hasN, hasD, needN = k->full;
        nEl = fvfLayout(k->fvf, el, b, &nTex, &hasN, &hasD);
        for (s = 0; s < k->n; s++)
            if (k->gen[s] == NRGEN_NORMAL || k->gen[s] == NRGEN_REFLECT)
                needN = 1;
        if (k->dfx & 2)             /* (veg, Foliage: the sway by height, nveghlsl.h) */
            sbs(b, s_vegFolLib);
        if (k->dfx & 2)
            sbs(b, s_vegFolVs);
        if (k->dfx & 4) {           /* (veg, Fur3D: a shell of the hair) */
            sbs(b, g_nfurLib);
            sbs(b, g_nfurVs);
        }
        if (k->full && !(k->dfx & 6))   /* (Snow3D: nrMeshRound; nothing bound reads 0) */
            sbs(b, "Buffer<float> rndT : register(t52);\n");
        sbs(b, (k->dfx & 4) ? "PSIn vsmain(VSIn i, uint vid : SV_VertexID, uint inst : SV_InstanceID) {\n"
                              "  PSIn o; float4 furC2, furC3; float3 furN;\n"
                              "  float4 wp = furShell(mul(float4(i.pos, 1), world), vid, inst, furC2, furC3, furN);\n"
             : (k->dfx & 2) ? "PSIn vsmain(VSIn i, uint vid : SV_VertexID) {\n  PSIn o; float4 folC, folE; float2 folQ;\n"
                              "  float4 wp = vegFolWind(mul(float4(i.pos, 1), world), vid, folC, folE, folQ);\n"
             : k->full      ? "PSIn vsmain(VSIn i, uint vid : SV_VertexID) {\n  PSIn o; float4 wp = mul(float4(i.pos, 1), world);\n"
                            : "PSIn vsmain(VSIn i) {\n  PSIn o; float4 wp = mul(float4(i.pos, 1), world);\n");
        sb(b, "  precise float4 cp = mul(mul(wp, view), proj); o.pos = cp;\n");
        if (k->dfx & 6) {           /* foliage sway / fur shells have no previous deformed vertex stream */
            sbs(b, "  o.motion = 0;\n");
        } else {
            sbs(b, "  if (motion.x == 2.0 || motion.x == 3.0) {\n"
                   "    float4 oldWp = mul(float4(i.pos, 1), prevWorld);\n"
                   "    float4 oldCp = mul(mul(oldWp, view), proj);\n"
                   "    if (cp.w > 1e-6 && oldCp.w > 1e-6)\n"
                   "      o.motion = float2((cp.x / cp.w - oldCp.x / oldCp.w) * 0.5 * motion.y, -(cp.y / cp.w - oldCp.y / oldCp.w) * 0.5 * motion.z);\n"
                   "    else o.motion = 0;\n"
                   "  } else o.motion = 0;\n");
        }
        sbs(b, "  float4 vc = 1; float ratio = 1;\n");
        if (hasD)
            sb(b, "  vc = i.col.zyxw;\n");
        if (k->lighting || needN) {
            sb(b, "  float3 en = 0;\n");
            if (hasN)
                sb(b, "  en = mul(i.nrm, (float3x3)normalWV);\n");
        }
        if (k->lighting) {
            sb(b, "  { float3 dif = 0, amb = ambient.rgb;\n"
                  "    for (uint q = 0; q < lCount.x; q++) {\n"
                  "      float3 L = mul(lDir[q].xyz, (float3x3)view);\n"
                  "      dif += lDiffuse[q].rgb * max(dot(en, L), 0); amb += lAmbient[q].rgb; }\n"
                  "    float4 md = %s;\n", hasD ? "vc" : "matDiffuse");
            if (k->full)            /* (d8d3d11.c vs3d: the share of the light that is not directional, spos.w) */
                sb(b, "    float3 ac = matEmissive.rgb + matAmbient.rgb * amb, tot = ac + md.rgb * dif;\n"
                      "    vc = float4(saturate(tot), md.a); ratio = saturate(dot(ac, 1) / max(dot(tot, 1), 1e-4)); }\n");
            else
                sb(b, "    vc = float4(saturate(matEmissive.rgb + matAmbient.rgb * amb + md.rgb * dif), md.a); }\n");
        }
        sb(b, "  o.col = vc; o.tc0 = 0; o.tc1 = 0; o.tc2 = 0; o.tc3 = 0;\n");
        if (k->full) {              /* (d8d3d11.c vs3d's modern outputs) */
            sb(b, "  o.spos = float4(mul(wp, shadowVP).xyz, ratio); o.wpos = wp; o.clip = dot(wp, clipPlane);\n"
                  "  float3 sn = 0, wn = 0;\n");
            if (!(k->dfx & 6))
                sbs(b, "  o.wpos.w += rndT.Load(vid) * 4;\n");
            if (hasN)
                sb(b, "  sn = mul(mul(i.nrm, (float3x3)world), (float3x3)shadowVP); wn = mul(i.nrm, (float3x3)world);\n");
            if (k->dfx & 4)
                sb(b, "  wn = furN; sn = mul(furN, (float3x3)shadowVP);\n");
            sb(b, "  o.aux = float4(sn, 1); o.wn = wn; o.wv = -mul((float3x3)view, view[3].xyz) - wp.xyz;\n");
        }
        for (s = 0; s < k->n; s++) {
            switch (k->gen[s]) {
            case NRGEN_NORMAL:
                sb(b, "  { float4 c = float4(en, 1);\n");
                break;
            case NRGEN_POSITION:
                sb(b, "  { float4 c = float4(mul(wp, view).xyz, 1);\n");
                break;
            case NRGEN_REFLECT:
                if (k->lv)          /* LOCALVIEWER: the eye vector from the vertex */
                    sb(b, "  { float3 ev = normalize(mul(wp, view).xyz); float4 c = float4(ev - 2 * dot(en, ev) * en, 1);\n");
                else                /* LOCALVIEWER 0: the eye vector (0, 0, 1) */
                    sb(b, "  { float4 c = float4(float3(0, 0, 1) - 2 * en.z * en, 1);\n");
                break;
            default:
                if (k->set[s] < nTex)
                    sb(b, "  { float4 c = tcOf(i.t%d);\n", k->set[s]);
                else
                    sb(b, "  { float4 c = 0;\n");
                break;
            }
            if (k->xform[s])
                sb(b, "    c = mul(c, texM[%d]);\n", s);
            sb(b, "    o.tc%d = c; }\n", s);
        }
        if (k->dfx & 2)             /* (veg, Foliage: the vertex's crown, on the stages it does not use) */
            sbs(b, "  o.tc2 = folC; o.tc3 = folE; o.tc0.zw = folQ;\n");
        if (k->dfx & 4)
            sbs(b, "  o.tc2 = furC2; o.tc3 = furC3;\n");
        if ((k->dfx & 2) && k->n < 2)   /* (... the casters' dapples) */
            sbs(b, "  o.tc1 = wp;\n");
        sb(b, "  return o;\n}\n");
    }
    return nEl;
}

/* an argument (D3DTA_*): the selector, then COMPLEMENT (0x10), then ALPHAREPLICATE (0x20), as the emulated path */
static void psArg(char *out, size_t n, unsigned a)
{
    static const char *const sel[8] = {"d", "cur", "t", "tf", "float4(0, 0, 0, 0)", "d", "d", "d"};
    char tmp[64];
    _snprintf(tmp, sizeof(tmp), (a & 0x10) ? "(1.0 - %s)" : "%s", sel[a & 7]);
    tmp[sizeof(tmp) - 1] = 0;
    _snprintf(out, n, (a & 0x20) ? "(%s).aaaa" : "%s", tmp);
    out[n - 1] = 0;
}

/* an operation (D3DTOP_*) of the two arguments */
static void psOp(SBUF *b, unsigned op, const char *a1, const char *a2)
{
    switch (op) {
    case 2: sb(b, "%s", a1); break;
    case 3: sb(b, "%s", a2); break;
    case 4: sb(b, "%s * %s", a1, a2); break;
    case 5: sb(b, "%s * %s * 2", a1, a2); break;
    case 6: sb(b, "%s * %s * 4", a1, a2); break;
    case 7: sb(b, "%s + %s", a1, a2); break;
    case 8: sb(b, "%s + %s - 0.5", a1, a2); break;
    case 9: sb(b, "(%s + %s - 0.5) * 2", a1, a2); break;
    case 10: sb(b, "%s - %s", a1, a2); break;
    case 11: sb(b, "%s + %s - %s * %s", a1, a2, a1, a2); break;
    case 12: sb(b, "lerp(%s, %s, d.a)", a2, a1); break;
    case 13: sb(b, "lerp(%s, %s, t.a)", a2, a1); break;
    case 14: sb(b, "lerp(%s, %s, tf.a)", a2, a1); break;
    case 15: sb(b, "%s + %s * (1 - t.a)", a1, a2); break;
    case 16: sb(b, "lerp(%s, %s, cur.a)", a2, a1); break;
    case 18: sb(b, "float4(%s.rgb + %s.a * %s.rgb, %s.a)", a1, a1, a2, a1); break;
    case 19: sb(b, "float4(%s.rgb * %s.rgb + %s.a, %s.a)", a1, a2, a1, a1); break;
    case 20: sb(b, "float4((1 - %s.a) * %s.rgb + %s.rgb, %s.a)", a1, a2, a1, a1); break;
    case 21: sb(b, "float4((1 - %s.rgb) * %s.rgb + %s.a, %s.a)", a1, a2, a1, a1); break;
    case 24: sb(b, "saturate(dot(%s.rgb - 0.5, %s.rgb - 0.5) * 4).xxxx", a1, a2); break;
    default: sb(b, "%s", a1); break;
    }
}

/* the pixel shader of key k into b: the original's stages (one block each), then (modern) d8d3d11.c psmain's feature
 * blocks in its order - texture depth around the stages (the realtime shadow worked out between the stages and
 * texture depth's relief), Snow, the alpha test, the realtime shadow applied, the point
 * lights / the night's light, the emissive companion, the fog, SSAO's weight - each one only when the key has it */
static void genPS(const PSKEY *k, SBUF *b)
{
    int s;
    const char *tci = (k->fx & PF_TD) ? "tc" : "i.tc";
    if (k->fx & PF_SHA)
        sbs(b, "#define SH_ARRAY 1\n");
    if (k->fx & (PF_PL | PF_EM))
        sbs(b, "#define PLIGHT 1\n");
    if (k->fx & PF_TD)
        sbs(b, "#define TDEPTH 1\n");
    if ((k->fx & PF_PART) && s_samples > 1)
        sbs(b, "#define DEPTH_MS 1\n");
    sbs(b, s_common);
    sbs(b, (k->fx & PF_FULL) ? s_psInFull : s_psInMin);
    sbs(b, "struct PSOut { float4 color : SV_Target0; float2 motion : SV_Target1; };\n");
    if (k->fx)
        sbs(b, s_fxLib);
    if (k->fx & PF_SH)
        sbs(b, s_vegShLib);         /* (veg, Foliage: the trees' shade) */
    if (k->fx & (PF_MAT | PF_SN))   /* (rain: the open sky, the snow's depth) */
        sbs(b, s_fieldLib);
    if (k->fx & (PF_MAT | PF_PART))
        sbs(b, s_dfxLib);
    if (k->fx & PF_RP) {            /* (rain) */
        sbs(b, s_rainPudLib);
        sbs(b, s_rainDropLib);
    }
    if (k->fx & PF_FOL)             /* (veg, Foliage) */
        sbs(b, s_vegFolLib);
    if (k->fx & PF_SKY)             /* (atmo, Sky) */
        sbs(b, s_skyFxLib);
    if (k->fx & PF_SSS)             /* (veg, Subsurface) */
        sbs(b, g_nsssLib);
    if (k->fx & PF_GRID)            /* (DepthGrids) */
        sbs(b, g_ngridLib);
    if (k->gb)                      /* (GroundBlend) */
        sbs(b, g_ngbLib);
    if (k->fx & PF_FUR) {           /* (veg, Fur3D) */
        sbs(b, g_nfurLib);
        sbs(b, g_nfurPsIn);
    }
    if ((k->fx & PF_FUR) || ((k->fx & PF_FOL) && k->at && folCoverage()))   /* (... alpha to coverage) */
        sbs(b, "PSOut psmain(PSIn i, out uint cov : SV_Coverage) {\n  PSOut o; cov = 0xffffffffu;\n"
               "  float4 d = i.col, cur = i.col, tf = tfactor; float aoW = 1;\n");
    else
        sbs(b, "PSOut psmain(PSIn i) {\n  PSOut o; float4 d = i.col, cur = i.col, tf = tfactor; float aoW = 1;\n");
    if (k->fx & PF_SSS)
        sbs(b, "  float3 sssB = 1; float2 sssT = 0;\n");
    if (k->fx & (PF_MAT | PF_SN | PF_PL))
        sbs(b, "  float gndLy = 1; float snTx = 0;\n");
    if (k->fx & PF_FUR)
        sbs(b, g_nfurPs);
    if (k->gb)
        sbs(b, g_ngbPre);
    if (k->fx & PF_TD)
        sbs(b, (k->fx & PF_MAT) ? s_mtPre : s_fxTdPre);
    for (s = 0; s < k->n; s++) {
        const unsigned char *o = k->op[s];
        char a1[64], a2[64];
        if (k->tk[s] == 2)
            sb(b, "  { float4 t = c%d.Sample(s%d, %s%d.xyz);\n", s, s, tci, s);
        else if (k->tk[s] == 1 && (k->fx & PF_SKY))
            sb(b, "  { float4 t = skySmooth(skyTex(t%d, s%d, %s%d.xy), -i.wv, %s%d.y);\n", s, s, tci, s, tci, s);
        else if (k->tk[s] == 1)
            sb(b, "  { float4 t = t%d.Sample(s%d, %s%d.xy);\n", s, s, tci, s);
        else
            sb(b, "  { float4 t = float4(0, 0, 0, 1);\n");
        if ((k->fx & PF_GRID) && !s && k->tk[0] == 1)
            sbs(b, g_ngridPs);
        if (k->fx & PF_SSS)
            sb(b, "    if (sssK.x == %d) sssB = t.rgb, sssT = %s%d.xy;\n", s, tci, s);
        psArg(a1, sizeof(a1), o[1]);
        psArg(a2, sizeof(a2), o[2]);
        sb(b, "    float4 c = ");
        psOp(b, o[0], a1, a2);
        sb(b, ";\n    float a = ");
        if (o[3] == NRTOP_DISABLE) {
            sb(b, "cur.a");
        } else {
            psArg(a1, sizeof(a1), o[4]);
            psArg(a2, sizeof(a2), o[5]);
            sb(b, "(");
            psOp(b, o[3], a1, a2);
            sb(b, ").a");
        }
        if (s == 1 && (k->fx & (PF_MAT | PF_SN | PF_PL)))
            sbs(b, ";\n    gndLy = dot(t.rgb, 1.0 / 3.0)");     /* (a two-layer ground's mask, g_nrGroundLayer) */
        if (k->fx & PF_SN)          /* (the snow's light: the picture's own brightness is taken out again) */
            sb(b, ";\n    if (snE.w == %d) snTx = dot(t.rgb, 1.0 / 3.0)", s + 1);
        sb(b, ";\n    cur = saturate(float4(c.rgb, a)); }\n");
    }
    if ((k->fx & (PF_TD | PF_MAT)) == (PF_TD | PF_MAT))     /* (TrackDirt: the picture in its light, s_mtPost) */
        sbs(b, "  float3 preC = cur.rgb;\n");
    if (k->gb)                      /* (GroundBlend: the picture and its light are laid down; the ground's over them) */
        sbs(b, (k->fx & (PF_TD | PF_MAT)) == (PF_TD | PF_MAT) ? g_ngbPsMat : g_ngbPs);
    if (k->fx & (PF_MAT | PF_SN | PF_PL))  /* (a two-layer ground: this pass's share of the picture, nrfx.h g_nrGroundLayer) */
        sbs(b, "  uint gndK = snCtl.w & 7; float gndShare = gndK == 1 || gndK == 2 ? dot(d.rgb, 1.0 / 3.0) : gndK == 3 || gndK == 4 ? gndLy : 1;\n"
               "  if (gndK == 2 || gndK == 4) gndShare = 1 - gndShare;\n"
               "  float gndLm = (snCtl.w & 8) != 0 ? dot(t2.Sample(s2, i.tc2.xy).rgb, 1.0 / 3.0) : 1;\n");
    if (k->fx & PF_FUR)
        sbs(b, "  cur.rgb *= furS;\n");
    if (k->fx & PF_SH)              /* (the shadow worked out before texture depth, which reads its shLit) */
        sbs(b, (k->fx & PF_FOL) ? s_vegFolSh : s_fxShadowCalc);   /* (veg: 4 taps, the own crown let be) */
    else if (k->fx & PF_TD)
        sbs(b, "  float shK = 1, shLit = 1, shFacing = 1;\n");
    if (k->fx & PF_TD)
        sbs(b, (k->fx & PF_MAT) ? s_mtPost : s_fxTdPost);
    if (k->fx & PF_FOL) {           /* (veg, Foliage: the crown's light, the crisp alpha) */
        sbs(b, s_vegFolPs1);
        sbs(b, (k->fx & (PF_SH | PF_TD)) ? "shLit" : "1");
        sbs(b, s_vegFolPs2);
        sbs(b, k->at && folCoverage() ? s_vegFolCov : s_vegFolSmooth);
    }
    if (k->fx & PF_SN)
    {
        if (k->fx & PF_MAT)         /* (DepthTracks: the wheels' prints in the snow) */
            sbs(b, "\n#define SNDM 1\n#define SNOW_H tdM.b\n");
        else
            sbs(b, "\n#define SNOW_H 0.5\n");
        sbs(b, s_fxSnow);
    }
    if (k->at) {                    /* (AlphaCutout) Direct3D 8's alpha test: the alpha x 255 against ALPHAREF */
        static const char *const keep[9] = {"true", "false", "a < r", "a == r", "a <= r", "a > r", "a != r", "a >= r",
                                            "true"};
        sb(b, "  { float a = cur.a * 255.0, r = fogParam.w; if (!(%s)) discard; }\n", keep[k->at <= 8 ? k->at : 8]);
    }
    if (k->fx & PF_SH)
        sbs(b, s_fxShadow);
    if (k->fx & PF_PL) {
        if ((k->fx & (PF_TD | PF_MAT)) == (PF_TD | PF_MAT))
            sbs(b, "\n#define PLWET 1\n");     /* (Wetness: the lamps shine in the wet surface) */
        sbs(b, s_fxPl);
    }
    if (k->fx & PF_FUR) {
        sbs(b, (k->fx & (PF_SH | PF_TD)) ? "\n#define FUR_LIT shLit\n" : "\n#define FUR_LIT 1.0\n");
        sbs(b, g_nfurLight);
    }
    if (k->fx & PF_SSS) {           /* (veg, Subsurface: added after the lights, before the fog) */
        sbs(b, (k->fx & PF_PL) ? "\n#define SSS_PL 1\n" : "\n");
        sbs(b, (k->fx & (PF_SH | PF_TD)) ? "#define SSS_LIT shLit\n" : "#define SSS_LIT 1.0\n");
        sbs(b, g_nsssPs);
    }
    if (k->fx & PF_EM)
        sbs(b, s_fxEm);
    if (k->fx & PF_PART)
        sbs(b, s_partPs);
    if (k->fog & 3) {
        const char *dep = (k->fog & 4) ? "i.pos.z" : (k->fx & PF_SKY) ? "(i.pos.w * skyFar)" : "i.pos.w";
        switch (k->fog & 3) {
        case 1:
            sb(b, "  { float f = saturate(exp(-%s * fogParam.z));\n", dep);
            break;
        case 2:
            sb(b, "  { float u = %s * fogParam.z; float f = saturate(exp(-u * u));\n", dep);
            break;
        default:
            sb(b, "  { float dd = %s; float f = saturate(fogParam.y > fogParam.x ? (fogParam.y - dd) / (fogParam.y - fogParam.x) : "
                  "(dd < fogParam.y ? 1 : 0));\n", dep);
            break;
        }
        sb(b, "    cur.rgb = lerp(fogColor.rgb, cur.rgb, f);%s }\n", (k->fx & PF_AO) ? " aoW *= f;" : "");
    }
    if ((k->fx & (PF_AO | PF_SKY)) == (PF_AO | PF_SKY))
        sbs(b, "  aoW = 0;\n");  /* (Sky: SSAO drew the dome's corners as dark lines across the sky) */
    if (k->fx & PF_AO)
        sbs(b, s_fxAo);
    if (k->fx & PF_SKY)
        sbs(b, s_skyFxEnd);
    sbs(b, "  o.color = cur; o.motion = i.motion; return o;\n}\n");
}

/* the shaders of the keys: made by the workers ahead, or now (2026-12-29) */
#include "nrshpool.h"

/* ---- state objects ---- */

/* blend: [on | src << 1 | dst << 5 | SSAO's weights phase << 9 | GhostAlpha's mode << 10] */
static ID3D11BlendState *s_blendSt[3 << 10];
/* depth: [GhostAlpha's mode][AlphaCutout's stencil mode][write][func] */
static ID3D11DepthStencilState *s_depthSt[3][4][2][16];
/* rasterizer: [front faces counter-clockwise (the mirrored reflections)][cull][fill][zbias] */
static ID3D11RasterizerState *s_rasterSt[2][4][4][17];
#define SAMPLER_CACHE 64
static struct { unsigned key, bias; ID3D11SamplerState *obj; } s_samplerSt[SAMPLER_CACHE];
/* the modern passes' own states: the shadow casters' (depth only), the water pass's */
static ID3D11RasterizerState *s_shRaster;
static ID3D11SamplerState *s_shSampler;   /* (the shadow map's comparison sampler, s4) */
static ID3D11DepthStencilState *s_shDepth;
static ID3D11BlendState *s_wBlend;
static ID3D11DepthStencilState *s_wDepthSt;

static D3D11_BLEND blendColor(unsigned b)
{
    return b >= 1 && b <= 11 ? (D3D11_BLEND)b : D3D11_BLEND_ONE;
}

static D3D11_BLEND blendAlpha(unsigned b)
{
    switch (b) {
    case 3: return D3D11_BLEND_SRC_ALPHA;
    case 4: return D3D11_BLEND_INV_SRC_ALPHA;
    case 9: return D3D11_BLEND_DEST_ALPHA;
    case 10: return D3D11_BLEND_INV_DEST_ALPHA;
    }
    return blendColor(b);
}

/* the blend of the original's states (d3d8emu.c d8fBlendDesc): ao, SSAO's weights phase (a blended draw keeps the
 * frame's alpha); ghost, modern GhostAlpha (1 the depth pre-pass: no colour, 2 the ghost's colour by the constant
 * blend factor) */
static ID3D11BlendState *blendState(int on, unsigned src, unsigned dst, int ao, int ghost)
{
    unsigned key;
    D3D11_BLEND_DESC bd;
    if (!on && ghost != 2)
        src = dst = 0, ao = 0;
    key = (on ? 1u : 0u) | (src & 15) << 1 | (dst & 15) << 5 | (ao ? 1u : 0u) << 9 | (unsigned)(ghost & 3) << 10;
    if (key >= sizeof(s_blendSt) / sizeof(s_blendSt[0]))
        return NULL;
    if (s_blendSt[key])
        return s_blendSt[key];
    memset(&bd, 0, sizeof(bd));
    /* The motion-vector MRT must use its own blend description. Without independent blending,
     * D3D11 reuses RT0's alpha state for RT1 and transparent objects can lose their vectors. */
    bd.IndependentBlendEnable = TRUE;
    bd.RenderTarget[0].BlendEnable = on ? TRUE : FALSE;
    bd.RenderTarget[0].SrcBlend = blendColor(src);
    bd.RenderTarget[0].DestBlend = blendColor(dst);
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = blendAlpha(src);
    bd.RenderTarget[0].DestBlendAlpha = blendAlpha(dst);
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    /* The motion-vector MRT is independent of the colour blend state; every drawn 3D fragment writes its vector. */
    bd.RenderTarget[1].BlendEnable = FALSE;
    bd.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (!on) {
        bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    }
    if (ao) {
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    }
    if (ghost == 1)
        bd.RenderTarget[0].RenderTargetWriteMask = 0;
    else if (ghost == 2) {
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_BLEND_FACTOR;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_BLEND_FACTOR;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    }
    { extern unsigned g_hitchCount[4]; g_hitchCount[1]++; }
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_blendSt[key])))
        s_blendSt[key] = NULL;
    return s_blendSt[key];
}

/* the depth of the original's states (ZENABLE is always 1: 0x45dd70, 0x45dc90) with the modern AlphaCutout stencil
 * (d3d8emu.c d8fDepthDesc: 1 mark the drawn pixels, 2 only the unmarked ones, 3 only the marked ones without the
 * depth test) and GhostAlpha (1 the pre-pass writes the ghost's nearest depth, 2 the colour where it is) */
static ID3D11DepthStencilState *depthState(int write, unsigned func, int stencil, int ghost)
{
    D3D11_DEPTH_STENCIL_DESC dd;
    ID3D11DepthStencilState **slot;
    func = func >= 1 && func <= 8 ? func : 4;
    write = write != 0;
    stencil &= 3;
    ghost = ghost >= 0 && ghost <= 2 ? ghost : 0;
    slot = &s_depthSt[ghost][stencil][write][func];
    if (*slot)
        return *slot;
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = (D3D11_COMPARISON_FUNC)func;
    if (ghost) {
        dd.DepthWriteMask = ghost == 1 ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    }
    if (stencil) {
        if (stencil == 3)
            dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        dd.StencilEnable = TRUE;
        dd.StencilReadMask = dd.StencilWriteMask = 1;
        dd.FrontFace.StencilFailOp = dd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
        dd.FrontFace.StencilPassOp = stencil == 1 ? D3D11_STENCIL_OP_REPLACE : D3D11_STENCIL_OP_KEEP;
        dd.FrontFace.StencilFunc = stencil == 1 ? D3D11_COMPARISON_ALWAYS : D3D11_COMPARISON_EQUAL;
        dd.BackFace = dd.FrontFace;
    }
    { extern unsigned g_hitchCount[4]; g_hitchCount[1]++; }
    if (FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, slot)))
        *slot = NULL;
    return *slot;
}

static ID3D11RasterizerState *rasterState(unsigned cull, unsigned fill, unsigned zb, int ccw)
{
    D3D11_RASTERIZER_DESC rd;
    ID3D11RasterizerState **slot;
    cull &= 3;
    fill &= 3;
    if (zb > 16)
        zb = 16;
    slot = &s_rasterSt[ccw ? 1 : 0][cull][fill][zb];
    if (*slot)
        return *slot;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = fill == 2 ? D3D11_FILL_WIREFRAME : D3D11_FILL_SOLID;
    /* Direct3D 8 CULL_CW removes the clockwise triangles: with clockwise front faces that is CULL_FRONT */
    rd.CullMode = cull == 2 ? D3D11_CULL_FRONT : cull == 3 ? D3D11_CULL_BACK : D3D11_CULL_NONE;
    rd.FrontCounterClockwise = ccw ? TRUE : FALSE;  /* (modern: the reflections' mirrored passes, d8FlipWinding) */
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = s_samples > 1;
    rd.DepthBias = -(int)zb * 16;   /* ZBIAS 0 .. 16: larger is nearer */
    rd.SlopeScaledDepthBias = -(float)zb * 0.25f;
    { extern unsigned g_hitchCount[4]; g_hitchCount[1]++; }
    if (FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, slot)))
        *slot = NULL;
    return *slot;
}

static unsigned samplerKey(const NRSTAGE *st)
{
    return (st->addrU & 7u) | (st->addrV & 7u) << 3 | (st->magF & 3u) << 6 | (st->minF & 3u) << 8 |
           (st->mipF & 3u) << 10;
}

static ID3D11SamplerState *samplerState(const NRSTAGE *st)
{
    unsigned key = samplerKey(st), bias;
    D3D11_SAMPLER_DESC sd;
    int i, lin, aniso = 0, mipLin = 0;
    memcpy(&bias, &st->lodBias, 4);
    for (i = 0; i < SAMPLER_CACHE && s_samplerSt[i].obj; i++)
        if (s_samplerSt[i].key == key && s_samplerSt[i].bias == bias)
            return s_samplerSt[i].obj;
    if (i == SAMPLER_CACHE)
        return s_samplerSt[0].obj;
    lin = st->minF >= 2 || st->magF >= 2;
    if (st->minF == 3 || st->magF == 3)
        aniso = 1;
    else if (g_modern.anisotropy > 1 && lin && st->mipF >= 1)
        aniso = 1;                  /* ([Graphics] Anisotropy, as the emulated path) */
    else if (st->mipF >= 2)
        mipLin = 1;
    memset(&sd, 0, sizeof(sd));
    if (aniso)
        sd.Filter = D3D11_FILTER_ANISOTROPIC;
    else if (mipLin)
        sd.Filter = lin ? D3D11_FILTER_MIN_MAG_MIP_LINEAR : D3D11_FILTER_MIN_MAG_POINT_MIP_LINEAR;
    else
        sd.Filter = lin ? D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = st->addrU >= 1 && st->addrU <= 5 ? (D3D11_TEXTURE_ADDRESS_MODE)st->addrU : D3D11_TEXTURE_ADDRESS_WRAP;
    sd.AddressV = st->addrV >= 1 && st->addrV <= 5 ? (D3D11_TEXTURE_ADDRESS_MODE)st->addrV : D3D11_TEXTURE_ADDRESS_WRAP;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxAnisotropy = g_modern.anisotropy > 1 ? (UINT)(g_modern.anisotropy > 16 ? 16 : g_modern.anisotropy) : 8;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = st->mipF ? FLT_MAX : 0.0f;
    sd.MipLODBias = st->lodBias;
    { extern unsigned g_hitchCount[4]; g_hitchCount[1]++; }
    if (FAILED(ID3D11Device_CreateSamplerState(s_dev, &sd, &s_samplerSt[i].obj)))
        return NULL;
    s_samplerSt[i].key = key;
    s_samplerSt[i].bias = bias;
    return s_samplerSt[i].obj;
}

/* the game's blend modes (0x45c6e0: off, (ZERO, SRCCOLOR), (SRCALPHA, INVSRCALPHA), (SRCALPHA, ONE), (ZERO,
 * INVSRCCOLOR), (DESTCOLOR, SRCCOLOR), (ONE, ONE)), the depth modes (writes on / off, LESSEQUAL / ALWAYS) and the
 * cull modes with the driver's z biases (0, 3, 4, 8) made at the start; with SSAO / AlphaCutout / GhostAlpha on also
 * their variants */
static void statesUpFront(void)
{
    static const unsigned char modes[7][2] = {{0, 0}, {1, 3}, {5, 6}, {5, 2}, {1, 4}, {9, 3}, {2, 2}};
    static const unsigned char zb[4] = {0, 3, 4, 8};
    int i, c, w, st, g;
    for (i = 0; i < 7; i++) {
        blendState(i != 0, modes[i][0], modes[i][1], 0, 0);
        if (g_modern.ssao)
            blendState(i != 0, modes[i][0], modes[i][1], 1, 0);
    }
    if (g_modern.ghostAlpha < 1.0f) {
        blendState(0, 0, 0, 0, 1);
        blendState(0, 0, 0, 0, 2);
    }
    for (g = 0; g < (g_modern.ghostAlpha < 1.0f ? 3 : 1); g++)
        for (st = 0; st < (g_modern.alphaCutout ? 4 : 1); st++)
            for (w = 0; w < 2; w++) {
                depthState(w, 4, st, g);
                depthState(w, 8, st, g);
            }
    for (c = 1; c <= 3; c++)
        for (i = 0; i < 4; i++) {
            rasterState((unsigned)c, 3, zb[i], 0);
            if (g_modern.reflections == REFL_REALTIME || g_modern.waterFx)
                rasterState((unsigned)c, 3, zb[i], 1);
        }
}

/* ---- binding a pass ---- */

static int s_warmOpen;              /* the features' start work is not joined yet (nrWarmJoin) */
static NRPASS s_bound;              /* the pass the pipeline has */
static unsigned s_boundFvf = 0xffffffffu;
static int s_boundValid;
static VSENT *s_boundVs;
static PSENT *s_boundPs;
static ID3D11ShaderResourceView *s_boundSrv[13];    /* t0 .. t3 the stages, t4 .. t7 their cubes, t11 / t12 the
                                                     * draw's depth / emissive companions (modern) */
static ID3D11SamplerState *s_boundSmp[8];
static ID3D11BlendState *s_boundBlend;
static float s_boundBlendFactor;
static ID3D11DepthStencilState *s_boundDepth;
static unsigned s_boundStencilRef;
static ID3D11RasterizerState *s_boundRaster;
static ID3D11Buffer *s_boundVb, *s_boundIb;
static int s_boundTopo = -1;
static int s_fxDirty = 1;           /* (modern) a feature's state changed: the next draw binds its pass again */
static NRTEX *s_offTex;             /* (modern) the reflections' target drawn into (g_d8.offTarget's) */
static int s_shfDrawn;              /* (veg, Foliage) the trees' shadow map is drawn: the view's receivers read it */
static int s_casterBound;           /* the shadow casters' pipeline is bound (g_d8.shPass) */
static int s_drawStencil;           /* the bound pass's AlphaCutout stencil mode (g_d8.stMode) */
static int s_drawCutSplit;          /* the bound pass is drawn twice (stencil modes 2, 3: d3d8emu.c d8fCutoutSplit) */
/* modern: the point lights' shader (PointLights=1 or the Night weather: d8d3d11.c s_psPl), their buffers */
static int s_plReady, s_plOn;
static ID3D11Buffer *s_plCb, *s_plDrawCb, *s_shCb, *s_wCb;
static CBPLDRAW s_plDrawUp;         /* (the draw constants uploaded last) */
static ID3D11PixelShader *s_wPs;    /* the water pass (WaterFx) */
static int s_wState;                /* 0 not made yet, 1 ready, -1 failed */
static ID3D11SamplerState *s_wSampler;

/* everything is bound again by the next draw (after a modern pass of its own) */
static ID3D11ShaderResourceView *s_boundRound;  /* (nrMeshRound) */
static int s_roundKnown;

static void invalidate(void)
{
    s_boundValid = 0;
    s_casterBound = 0;
    s_boundVb = s_boundIb = NULL;
    s_roundKnown = 0;
    s_boundTopo = -1;
    s_boundBlend = NULL;
    s_boundDepth = NULL;
    s_boundRaster = NULL;
    s_boundVs = NULL;
    s_boundPs = NULL;
    memset(s_boundSrv, 0, sizeof(s_boundSrv));
    memset(s_boundSmp, 0, sizeof(s_boundSmp));
}

static int liveStages(const NRPASS *p)
{
    int n = 0;
    while (n < NR_STAGES && p->st[n].cop != NRTOP_DISABLE)
        n++;
    return n;
}

static void uploadCb(ID3D11Buffer *b, const void *data, size_t n)
{
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memcpy(m.pData, data, n);
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)b, 0);
    }
}

static void color4(unsigned c, float *out)
{
    out[0] = (float)(c >> 16 & 0xff) / 255.0f;
    out[1] = (float)(c >> 8 & 0xff) / 255.0f;
    out[2] = (float)(c & 0xff) / 255.0f;
    out[3] = (float)(c >> 24 & 0xff) / 255.0f;
}

static void uploadDirty(int is3d)
{
    if (s_viewDirty) {
        s_viewDirty = 0;
        uploadCb(s_cbView, &s_view, sizeof(s_view));
    }
    if (!is3d)
        return;
    if (s_objDirty) {
        s_objDirty = 0;
        uploadCb(s_cbObj, &s_obj, sizeof(s_obj));
    }
    if (s_texMDirty) {
        s_texMDirty = 0;
        uploadCb(s_cbTexM, &s_texM, sizeof(s_texM));
    }
    if (s_lightDirty) {
        int i, n = 0;
        s_lightDirty = 0;
        memset(&s_lightC, 0, sizeof(s_lightC));
        color4(s_ambient, s_lightC.ambient);
        /* the one material of 0x4604be: diffuse / ambient (1, 1, 1), emissive 0 (the alphas not written: 0) */
        s_lightC.matDiffuse[0] = s_lightC.matDiffuse[1] = s_lightC.matDiffuse[2] = 1.0f;
        s_lightC.matAmbient[0] = s_lightC.matAmbient[1] = s_lightC.matAmbient[2] = 1.0f;
        for (i = 0; i < 8 && n < NR_LIGHTS; i++) {
            float len;
            if (!s_lights[i].on || s_lights[i].type != 3)
                continue;
            len = sqrtf(s_lights[i].dir[0] * s_lights[i].dir[0] + s_lights[i].dir[1] * s_lights[i].dir[1] +
                        s_lights[i].dir[2] * s_lights[i].dir[2]);
            if (len < 1e-12f)
                len = 1.0f;
            s_lightC.lDir[n][0] = -s_lights[i].dir[0] / len;   /* towards the light */
            s_lightC.lDir[n][1] = -s_lights[i].dir[1] / len;
            s_lightC.lDir[n][2] = -s_lights[i].dir[2] / len;
            memcpy(s_lightC.lDiffuse[n], s_lights[i].diffuse, sizeof(s_lightC.lDiffuse[n]));
            memcpy(s_lightC.lAmbient[n], s_lights[i].ambient, sizeof(s_lightC.lAmbient[n]));
            n++;
        }
        s_lightC.count[0] = (unsigned)n;
        uploadCb(s_cbLight, &s_lightC, sizeof(s_lightC));
    }
    /* (modern) the shadow map's basis and the clip plane, as the front end has them */
    if (!s_fxVValid || memcmp(s_fxV.shadowVP, g_d8.xf.shadowVP, sizeof(s_fxV.shadowVP)) ||
        memcmp(s_fxV.clipPlane, g_d8.xf.clipPlane, sizeof(s_fxV.clipPlane))) {
        memcpy(s_fxV.shadowVP, g_d8.xf.shadowVP, sizeof(s_fxV.shadowVP));
        memcpy(s_fxV.clipPlane, g_d8.xf.clipPlane, sizeof(s_fxV.clipPlane));
        s_fxVValid = 1;
        uploadCb(s_cbFxV, &s_fxV, sizeof(s_fxV));
    }
}

static ID3D11ShaderResourceView *srvOf(D8TEXTURE *t)
{
    return t ? ((NRTEX *)t)->srv : NULL;
}

/* (modern) the draw's feature constants and the pixel shader's blocks (PF_*): the emulation's CBSTATE tail as
 * d3d8emu.c makes it (d8fStateConstants: tdConstants, emConstants, snConstants; the shadow's, SSAO's from the d8*
 * calls), the blocks the emulation's shader would run with them */
static int s_furOn;                 /* (veg, Fur3D: nrFurDraw's draw) */
static NSSSC s_sssC;                /* (veg, Subsurface: the draw's constants) */

static unsigned fxOf(const NRPASS *p, unsigned fvf, NRFXC *c)
{
    unsigned fx = 0;
    memset(c, 0, sizeof(*c));
    memcpy(c->shadowCtl, g_d8.cb.shadowCtl, sizeof(c->shadowCtl));
    c->shadowCtl[3] = c->shadowCtl[0] && s_shfDrawn ? 1u : 0u;     /* (veg, Foliage: the trees' map in t30) */
    memcpy(c->shadowParam, g_d8.cb.shadowParam, sizeof(c->shadowParam));
    memcpy(c->shInst, g_d8.cb.shInst, sizeof(c->shInst));
    memcpy(c->shInstP, g_d8.cb.shInstP, sizeof(c->shInstP));
    c->aoCtl[0] = g_d8.aoPhase && !g_d8.offTarget ? 1u : 0u;   /* (not in the reflections' own targets) */
    c->aoCtl[1] = p->blendOn ? 1u : 0u;
    memcpy(c->aoP, g_d8.cb.aoP, sizeof(c->aoP));
    nrfFxConstants(p, fvf, c);
    if (c->shadowCtl[0])
        fx |= PF_SH;
    if (s_plOn) {                   /* (the emulation's PLIGHT shader is bound: its two blocks run) */
        if (g_d8.plDraw.ctl[0])
            fx |= PF_PL;
        if (c->emCtl[0] && p->tex[c->emCtl[1] & 3] && srvOf(p->tex[c->emCtl[1] & 3]->b.emit))
            fx |= PF_EM;
        else
            memset(c->emCtl, 0, sizeof(c->emCtl));
    } else {
        memset(c->emCtl, 0, sizeof(c->emCtl));
        memset(c->emP, 0, sizeof(c->emP));
    }
    if (c->tdCtl[0] && g_d8.tdOn)
        fx |= PF_TD;
    {   /* (native renderer) the material system's and the depth particles' constants (nd8compat.c) */
        unsigned d = nrfDfxConstants(p, fvf, c, &s_dfxC);
        if ((d & 1) && (fx & PF_TD))
            fx |= PF_MAT | (nrainPuddles() ? PF_RP : 0);
        if (d & 2)
            fx |= PF_PART;
    }
    if (c->snCtl[0])
        fx |= PF_SN;
    if (c->aoCtl[0] && !c->aoCtl[1])
        fx |= PF_AO;
    {   /* (veg, Foliage: a draw of a foliage object with a foliage texture, nveg.c) */
        int s;
        int fits = liveStages(p) <= 2 && !((fx & PF_SH) && c->shadowCtl[1] >= 3);     /* (its crown goes in tc2, tc3) */
        for (s = 0; fits && fvf && s < NR_STAGES && p->st[s].cop != NRTOP_DISABLE; s++)
            if (p->tex[s] && nvegFoliageFx(&p->tex[s]->b)) {
                fx |= PF_FOL | PF_FULL;
                nvegFoliageBind((struct ID3D11Device *)s_dev, (struct ID3D11DeviceContext *)s_ctx, s_samples,
                                &p->tex[s]->b);
                break;
            }
    }
    if (g_modern.depthGrids && fvf && !(fx & PF_FOL) && !g_d8.shPass && !g_d8.offTarget && p->tex[0] &&
        p->st[0].cop != NRTOP_DISABLE && ngridFx(&p->tex[0]->b))    /* (DepthGrids: a lattice, a wire fence) */
        fx |= PF_GRID | PF_FULL;
    if (g_modern.subsurface && fvf && !(fx & (PF_FOL | PF_GRID)) && !g_d8.shPass && !g_d8.offTarget) {     /* (veg, Subsurface) */
        D8TEXTURE *t[NR_STAGES];
        float dir[3], *col = NULL;
        int s, lit = p->lighting && (fvf & 0x10) && nrLitDir(dir);
        for (s = 0; s < NR_STAGES && p->st[s].cop != NRTOP_DISABLE; s++)
            t[s] = p->tex[s] ? &p->tex[s]->b : NULL;
        if (lit) {
            int i;
            for (i = 0; i < 8 && !(s_lights[i].on && s_lights[i].type == 3); i++)
                ;
            col = s_lights[i & 7].diffuse;
        }
        if (nsssFx(t, s, lit, dir, col, &s_sssC) >= 0)
            fx |= PF_SSS | PF_FULL;
    }
    if (g_modern.groundBlend && fvf && !(fx & (PF_FOL | PF_GRID | PF_SSS)) && !g_d8.shPass && !g_d8.offTarget && ngbOn())
        fx |= PF_GB | PF_FULL;      /* (GroundBlend; Subsurface has its constants in the same place) */
    if (g_modern.sky && fvf) {      /* (atmo, Sky: the dome's texture filtered better, the output dithered) */
        int s;
        for (s = 0; s < NR_STAGES && p->st[s].cop != NRTOP_DISABLE; s++)
            if (p->tex[s] && (p->tex[s]->b.tdFlags & NATMO_TD_SKY)) {
                fx |= PF_SKY | PF_FULL;     /* (FULL: the view's direction, wv) */
                break;
            }
    }
    if (s_furOn && fvf) {           /* (veg, Fur3D: the hair takes the body's light, not its relief) */
        fx &= ~(unsigned)(PF_TD | PF_MAT | PF_RP | PF_GRID | PF_EM);
        fx |= PF_FUR | PF_FULL;
    }
    if (fx & (PF_SH | PF_PL | PF_EM | PF_TD | PF_SN))
        fx |= PF_FULL;
    if (fvf && (g_d8.xf.clipPlane[0] != 0.0f || g_d8.xf.clipPlane[1] != 0.0f || g_d8.xf.clipPlane[2] != 0.0f ||
                g_d8.xf.clipPlane[3] != 1.0f))
        fx |= PF_FULL;              /* (the reflections' clip plane: SV_ClipDistance0) */
    if ((fx & (PF_SH | PF_PL | PF_PART | PF_SSS)) && g_modern.shadows == SHADOWS_REALTIME && s_shArrayCmp)
        fx |= PF_SHA;
    return fx;
}

/* the pipeline for a draw of p with vertices of fvf (0: the 2D vertices); 0 when it cannot be drawn */
static int bindPassNow(const NRPASS *p, unsigned fvf)
{
    VSKEY vk;
    PSKEY pk;
    CBPASSC pc;
    NRFXC fc;
    ID3D11ShaderResourceView *srv[13];
    ID3D11SamplerState *smp[8];
    ID3D11PixelShader *ps;
    unsigned fx;
    int n, nt, s, ghost, water = g_d8.waterOn && fvf;
    if (g_d8.dirty) {               /* (a modern state the front end keeps changed) */
        g_d8.dirty = 0;
        s_fxDirty = 1;
    }
    if (s_warmOpen && fvf)
        nrWarmJoin();
    uploadDirty(fvf != 0);
    if (s_boundValid && !s_fxDirty && s_boundFvf == fvf && !memcmp(p, &s_bound, sizeof(*p)))
        return s_boundVs && (s_boundPs || water);
    s_statBinds++;
    s_fxDirty = 0;
    s_casterBound = 0;
    n = liveStages(p);
    nrfNightApply(p);               /* (modern Night: the blend decides the draw's light) */
    fx = fxOf(p, fvf, &fc);
    if (water)                      /* (WaterFx: pswater reads the full PSIn) */
        fx |= PF_FULL;
    /* the shaders */
    memset(&vk, 0, sizeof(vk));
    memset(&pk, 0, sizeof(pk));
    vk.fvf = fvf;
    vk.n = (unsigned char)n;
    vk.lighting = (unsigned char)(fvf && p->lighting);
    vk.full = (unsigned char)((fx & PF_FULL) ? 1 : 0);
    vk.lv = (unsigned char)(fvf && p->localViewer ? 1 : 0);
    pk.n = (unsigned char)n;
    pk.fx = (unsigned short)fx;
    pk.gb = (fx & PF_GB) != 0;
    vk.dfx = (unsigned char)(!fvf && (fx & PF_PART) ? 1 : 0);
    if (fx & PF_FOL)                /* (veg, Foliage: the sway) */
        vk.dfx |= 2;
    if (fx & PF_FUR)
        vk.dfx |= 4;
    pk.at = (unsigned char)(p->alphaOn ? (p->alphaFunc >= 1 && p->alphaFunc <= 8 ? p->alphaFunc : 8) : 0);
    if (pk.at == 8)
        pk.at = 0;                  /* (ALWAYS: no test) */
    if (p->fogOn)
        pk.fog = (unsigned char)((p->fogMode >= 1 && p->fogMode <= 3 ? p->fogMode : 0) | (s_projW ? 0 : 4));
    if (!(pk.fog & 3))
        pk.fog = 0;
    for (s = 0; s < n; s++) {
        const NRSTAGE *st = &p->st[s];
        vk.set[s] = st->set;
        vk.gen[s] = fvf ? st->gen : 0;
        vk.xform[s] = (unsigned char)(fvf && st->xform ? 1 : 0);
        pk.op[s][0] = st->cop;
        pk.op[s][1] = st->ca1;
        pk.op[s][2] = st->ca2;
        pk.op[s][3] = st->aop;
        pk.op[s][4] = st->aa1;
        pk.op[s][5] = st->aa2;
        pk.tk[s] = (unsigned char)(!p->tex[s] ? 0 : p->tex[s]->b.cube ? 2 : 1);
    }
    if (water && n < 1) {           /* (the sea texture's coordinates on stage 0) */
        vk.n = 1;
        vk.set[0] = p->st[0].set;
        vk.gen[0] = p->st[0].gen;
        vk.xform[0] = (unsigned char)(p->st[0].xform ? 1 : 0);
    }
    /* (Shadows=realtime) the face's light map may sit on an idle stage after the live ones (ndrv3d.c shadowReceive,
     * 0x463e70: stage 2, bound and filtered, its colour operation disabled): the shadow reads it there, so its
     * texture, sampler and coordinates come too, as in the emulation, which binds every stage */
    nt = water && n < 1 ? 1 : n;
    if (((fx & PF_SH) && fc.shadowCtl[1] >= 2) || ((fc.snCtl[3] & 8) && (fx & (PF_MAT | PF_SN | PF_PL)))) {
        int ls = (fc.snCtl[3] & 8) ? 2 : (int)fc.shadowCtl[1] - 1;      /* (gndLm reads stage 2 without the shadows too) */
        if ((fx & PF_SH) && (int)fc.shadowCtl[1] - 1 > ls)
            ls = (int)fc.shadowCtl[1] - 1;
        if (ls >= nt && ls < NR_STAGES && p->tex[ls])
            for (s = nt; s <= ls; s++) {
                vk.set[s] = p->st[s].set;
                vk.gen[s] = fvf ? p->st[s].gen : 0;
                vk.xform[s] = (unsigned char)(fvf && p->st[s].xform ? 1 : 0);
                nt = s + 1;
            }
        vk.n = (unsigned char)nt;
    }
    {
        VSENT *e = vsFind(&vk);
        PSENT *f = water ? NULL : psFind(&pk);
        if (e != s_boundVs || !s_boundValid) {
            s_boundVs = e;
            if (e) {
                ID3D11DeviceContext_IASetInputLayout(s_ctx, e->layout);
                ID3D11DeviceContext_VSSetShader(s_ctx, e->vs, NULL, 0);
            }
        }
        ps = water ? s_wPs : f ? f->ps : NULL;
        if (f != s_boundPs || water || !s_boundValid)
            ID3D11DeviceContext_PSSetShader(s_ctx, ps, NULL, 0);
        s_boundPs = f;
    }
    /* textures and samplers of the live stages (the water pass: its sea texture on stage 0) */
    memcpy(srv, s_boundSrv, sizeof(srv));
    memcpy(smp, s_boundSmp, sizeof(smp));
    for (s = 0; s < nt; s++) {
        NRTEX *t = p->tex[s];
        if (t)
            srv[t->b.cube ? 4 + s : s] = t->srv;
        smp[s] = samplerState(&p->st[s]);
    }
    if (fx & PF_TD) {               /* (texture depth: the stage's depth map, t11, with its sampler, s6) */
        unsigned k = fc.tdCtl[1] & 3;
        srv[11] = p->tex[k] ? srvOf(p->tex[k]->b.depth) : NULL;
        smp[6] = samplerState(&p->st[k]);
    }
    if (fx & PF_EM) {               /* (the emissive companion, t12, with its stage's sampler, s7) */
        unsigned k = fc.emCtl[1] & 3;
        srv[12] = srvOf(p->tex[k]->b.emit);
        smp[7] = samplerState(&p->st[k]);
    }
    if (memcmp(srv, s_boundSrv, sizeof(srv)) || !s_boundValid) {
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 8, srv);
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 11, 2, srv + 11);
        memcpy(s_boundSrv, srv, sizeof(srv));
    }
    if (water)
        smp[5] = s_wSampler;
    if (memcmp(smp, s_boundSmp, sizeof(smp)) || !s_boundValid) {
        ID3D11DeviceContext_PSSetSamplers(s_ctx, 0, NR_STAGES, smp);
        if (smp[5])
            ID3D11DeviceContext_PSSetSamplers(s_ctx, 5, 1, smp + 5);
        ID3D11DeviceContext_PSSetSamplers(s_ctx, 6, 2, smp + 6);
        memcpy(s_boundSmp, smp, sizeof(smp));
    }
    /* states (the modern ones: the water pass's own, SSAO's alpha, GhostAlpha, AlphaCutout's stencil, the mirrored
     * winding) */
    ghost = g_d8.offTarget ? 0 : g_d8.ghostMode;
    s_drawStencil = g_d8.stMode & 3;
    s_drawCutSplit = g_d8.cutIgnore && g_d8.cutMarked && !g_d8.shPass && !g_d8.cutMark;
    {
        float bf[4];
        ID3D11BlendState *b = water ? s_wBlend
                                    : blendState(p->blendOn, p->srcBlend, p->dstBlend,
                                                 g_d8.aoPhase && !g_d8.offTarget, ghost);
        ID3D11DepthStencilState *d = water ? s_wDepthSt : depthState(p->zWrite, p->zFunc, s_drawStencil, ghost);
        ID3D11RasterizerState *r = rasterState(p->cull, p->fill, p->zBias, g_d8.flip);
        float factor = !water && ghost == 2 ? g_d8.ghostAlpha : 0.0f;
        unsigned ref = s_drawStencil == 1 || s_drawStencil == 3 ? 1u : 0u;
        if (b != s_boundBlend || factor != s_boundBlendFactor || !s_boundValid) {
            bf[0] = bf[1] = bf[2] = bf[3] = factor;
            ID3D11DeviceContext_OMSetBlendState(s_ctx, b, bf, 0xffffffffu);
        }
        if (d != s_boundDepth || ref != s_boundStencilRef || !s_boundValid)
            ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, d, ref);
        if (r != s_boundRaster || !s_boundValid)
            ID3D11DeviceContext_RSSetState(s_ctx, r);
        s_boundBlend = b;
        s_boundBlendFactor = factor;
        s_boundDepth = d;
        s_boundStencilRef = ref;
        s_boundRaster = r;
    }
    /* the pass's constants */
    color4(p->tfactor, pc.tfactor);
    color4(p->fogColor, pc.fogColor);
    pc.fogParam[0] = p->fogStart;
    pc.fogParam[1] = p->fogEnd;
    pc.fogParam[2] = p->fogDensity;
    pc.fogParam[3] = (float)p->alphaRef;
    if (!s_passCValid || memcmp(&pc, &s_passC, sizeof(pc))) {
        s_passC = pc;
        s_passCValid = 1;
        uploadCb(s_cbPass, &s_passC, sizeof(s_passC));
    }
    if (fx && (!s_fxCValid || memcmp(&fc, &s_fxC, sizeof(fc)))) {
        s_fxC = fc;
        s_fxCValid = 1;
        uploadCb(s_cbFx, &s_fxC, sizeof(s_fxC));
    }
    if ((fx & (PF_MAT | PF_PART)) && s_cbDfx && (!s_dfxCValid || memcmp(&s_dfxC, &s_dfxCUp, sizeof(s_dfxC)))) {
        s_dfxCUp = s_dfxC;
        s_dfxCValid = 1;
        uploadCb(s_cbDfx, &s_dfxCUp, sizeof(s_dfxCUp));
    }
    if (fx & PF_GRID)
        ngridBind(s_dev, s_ctx, &p->tex[0]->b);
    if (fx & PF_GB)
        ngbBind(s_dev, s_ctx);
    if (fx & PF_SKY)
        natmoSmoothBind(s_dev, s_ctx, p);
    if (fx & PF_SSS)
        nsssBind(s_dev, s_ctx, &s_sssC);
    if ((fx & PF_PL) && s_plDrawCb && memcmp(&g_d8.plDraw, &s_plDrawUp, sizeof(s_plDrawUp))) {
        s_plDrawUp = g_d8.plDraw;
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_plDrawCb, 0, NULL, &s_plDrawUp, 0, 0);
    }
    s_bound = *p;
    s_boundFvf = fvf;
    s_boundValid = 1;
    return s_boundVs && ps;
}

int nrCpuTimer(int what, long long ticks)
{
    if (s_gtOn <= 0)
        return 0;
    if (what == 0)
        s_cpuObjT += ticks;
    return 1;
}

/* bindPassNow, its CPU time counted with RCCARSRE_GPUTIME */
static int bindPass(const NRPASS *p, unsigned fvf)
{
    int64_t t0;
    int r;
    if (s_gtOn <= 0)
        return bindPassNow(p, fvf);
    t0 = platCounter();
    r = bindPassNow(p, fvf);
    s_cpuBindT += platCounter() - t0;
    return r;
}

/* the shadow map's casters (modern Shadows=realtime, g_d8.shPass): the vertex shader of the FVF only, no pixel
 * shader, the casters' depth and rasterizer states (d8d3d11.c bind3d) */
static ID3D11PixelShader *s_castPs; /* (veg, Foliage: the leaves' casters: the texture's holes left out) */
static ID3D11SamplerState *s_castSmp;
static NRTEX *s_castTex;
static ID3D11PixelShader *s_gridPs; /* ([Lighting] PropShadows: lattices, nets) */
static int s_castGrid;

void nrCasterTex(NRTEX *t)
{
    s_castTex = t;
    s_castGrid = 0;
    s_casterBound = 0;
}

void nrCasterGrid(NRTEX *t)
{
    nrCasterTex(t);
    s_castGrid = 1;
}

/* a grid's holes: the picture's alpha; where a shadow texel spans several of the picture's, an even pattern that lets the
 * grid's share of the light through (fixed to the picture, so it does not crawl) */
static int gridMake(void)
{
    static const char ps[] =
        "Texture2D t0 : register(t0); SamplerState s0 : register(s0);\n"
        "struct PSIn { float4 pos : SV_Position; float4 col : COLOR; float4 tc0 : TEXCOORD0; float4 tc1 : TEXCOORD1; };\n"
        "void psgrid(PSIn i) {\n"
        "  float w, h; t0.GetDimensions(w, h); float2 s = float2(w, h), dx = ddx(i.tc0.xy) * s, dy = ddy(i.tc0.xy) * s;\n"
        "  float lod = max(0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1e-8)), 0.0);\n"
        "  int2 c = (int2)floor(i.tc0.xy * s / exp2(ceil(lod)));\n"
        "  float th = ((c.x & 1) ? ((c.y & 1) ? 0.375 : 0.875) : ((c.y & 1) ? 0.625 : 0.125));\n"
        "  if (t0.SampleLevel(s0, i.tc0.xy, lod).a < lerp(0.5, th, saturate(lod - 1.0))) discard; }\n";
    if (!s_gridPs) {
        ID3DBlob *b = compileHlsl(ps, sizeof(ps) - 1, "psgrid", "ps_4_0");
        if (!b)
            return 0;
        ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &s_gridPs);
        ID3D10Blob_Release(b);
    }
    return s_gridPs != NULL;
}

static int castMake(void)
{
    static const char ps[] =
        "Texture2D t0 : register(t0); SamplerState s0 : register(s0);\n"
        "struct PSIn { float4 pos : SV_Position; float4 col : COLOR; float4 tc0 : TEXCOORD0; float4 tc1 : TEXCOORD1; };\n"
        "float h3(float3 c) { uint3 q = (uint3)(int3)c; uint n = q.x * 73856093u ^ q.y * 19349663u ^ q.z * 83492791u;\n"
        "  n = (n ^ (n >> 15)) * 0x2c1b3c6du; n ^= n >> 13; return (float)(n & 0xffffu) / 65535.0; }\n"
        "float n3(float3 p) { float3 c = floor(p), f = p - c; f = f * f * (3.0 - 2.0 * f);\n"
        "  float4 a = float4(h3(c), h3(c + float3(0, 1, 0)), h3(c + float3(0, 0, 1)), h3(c + float3(0, 1, 1)));\n"
        "  float4 b = float4(h3(c + float3(1, 0, 0)), h3(c + float3(1, 1, 0)), h3(c + float3(1, 0, 1)), h3(c + 1.0));\n"
        "  a = lerp(a, b, f.x); a.xy = lerp(a.xz, a.yw, f.y); return lerp(a.x, a.y, f.z); }\n"
        /* the leaves' masses, not each leaf or fringe (at most 64 texels a side: long thin stripes otherwise) */
        "void pscast(PSIn i) {\n"
        "  float w, h; t0.GetDimensions(w, h); float2 s = float2(w, h), dx = ddx(i.tc0.xy) * s, dy = ddy(i.tc0.xy) * s;\n"
        "  float lod = max(log2(max(w, h) / 64.0), 0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1e-8)));\n"
        "  float a = t0.SampleLevel(s0, i.tc0.xy, max(lod, 0.0)).a, fd = dot(i.tc0.zw, i.tc0.zw);\n"
        "  a *= saturate((1.0 - sqrt(fd)) * 3.0 + (fd > 0 ? 0.0 : 1.0));\n"
        /* light through the leaves: gaps of a hand's to a car's size, fixed in the world */
        "  float g = 0.62 * n3(i.tc1.xyz * 3.1) + 0.38 * n3(i.tc1.xyz * 8.3 + 17.0); a *= smoothstep(0.3, 0.5, g);\n"
        "  if (a < 0.5) discard; }\n";
    if (!s_castPs) {
        ID3DBlob *b = compileHlsl(ps, sizeof(ps) - 1, "pscast", "ps_4_0");
        D3D11_SAMPLER_DESC sd;
        if (!b)
            return 0;
        ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL,
                                       &s_castPs);
        ID3D10Blob_Release(b);
        memset(&sd, 0, sizeof(sd));
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.MaxLOD = 1000.0f;
        ID3D11Device_CreateSamplerState(s_dev, &sd, &s_castSmp);
        if (!s_castPs || !s_castSmp)
            return 0;
    }
    return 1;
}

static int bindCasterTex(unsigned fvf)
{
    VSKEY vk;
    VSENT *e;
    nrWarmJoin();
    if (!castMake() || (s_castGrid && !gridMake()))
        return 0;
    memset(&vk, 0, sizeof(vk));
    vk.fvf = fvf;
    vk.n = 1;
    vk.dfx = s_castGrid ? 0 : 2;
    e = vsFind(&vk);
    if (!e)
        return 0;
    ID3D11DeviceContext_IASetInputLayout(s_ctx, e->layout);
    ID3D11DeviceContext_VSSetShader(s_ctx, e->vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_castGrid ? s_gridPs : s_castPs, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &s_castTex->srv);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 0, 1, &s_castSmp);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_shDepth, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_shRaster);
    if (!s_castGrid)
        nvegFoliageBind((struct ID3D11Device *)s_dev, (struct ID3D11DeviceContext *)s_ctx, 1, &s_castTex->b);
    s_boundValid = 0;
    s_boundDepth = NULL;
    s_boundRaster = NULL;
    s_boundPs = NULL;
    s_boundVs = NULL;
    s_casterBound = 0;
    return 1;
}

static int bindCaster(unsigned fvf)
{
    VSKEY vk;
    VSENT *e;
    uploadDirty(1);
    if (s_castTex)
        return bindCasterTex(fvf);
    if (s_casterBound && s_boundFvf == fvf)
        return s_boundVs != NULL;
    memset(&vk, 0, sizeof(vk));
    vk.fvf = fvf;
    e = vsFind(&vk);
    s_boundVs = e;
    if (!e)
        return 0;
    ID3D11DeviceContext_IASetInputLayout(s_ctx, e->layout);
    ID3D11DeviceContext_VSSetShader(s_ctx, e->vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, NULL, NULL, 0);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_shDepth, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_shRaster);
    s_boundValid = 0;               /* (the next ordinary draw binds everything again) */
    s_boundDepth = NULL;
    s_boundRaster = NULL;
    s_boundPs = NULL;
    s_casterBound = 1;
    s_boundFvf = fvf;
    return 1;
}

static void topology(int t)
{
    if (s_boundTopo != t) {
        s_boundTopo = t;
        ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, t == NRPT_LINELIST ? D3D11_PRIMITIVE_TOPOLOGY_LINELIST
                                                                             : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
}

/* the bound draw: once, or (AlphaCutout's d8CutoutIgnore with marked pixels) twice - the unmarked pixels as they
 * are, the marked ones without the depth test (d8d3d11.c stencilMode 2, 3) */
static void issue(int indexed, UINT n, UINT first)
{
    int k;
    if (!s_drawCutSplit || s_casterBound) {
        if (indexed)
            ID3D11DeviceContext_DrawIndexed(s_ctx, n, first, 0);
        else
            ID3D11DeviceContext_Draw(s_ctx, n, first);
        return;
    }
    for (k = 2; k <= 3; k++) {
        int ghost = g_d8.offTarget ? 0 : g_d8.ghostMode;
        ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, depthState(s_bound.zWrite, s_bound.zFunc, k, ghost),
                                                   k == 3 ? 1u : 0u);
        if (indexed)
            ID3D11DeviceContext_DrawIndexed(s_ctx, n, first, 0);
        else
            ID3D11DeviceContext_Draw(s_ctx, n, first);
    }
    s_boundDepth = NULL;            /* (the pass's own depth state again at the next bind) */
    s_boundValid = 0;
}

/* ---- the 2D batch ---- */

#define B2D_VERTS 0x10000
static NRVERTEX2D *s_b2d;           /* the batch's vertices (fans as triangle lists) */
static int s_b2dN, s_b2dPrim;
static NRPASS s_b2dPass;
static ID3D11Buffer *s_vb2d;        /* a dynamic ring */
static int s_vb2dPos;

static void flush2D(void)
{
    D3D11_MAPPED_SUBRESOURCE m;
    UINT stride = sizeof(NRVERTEX2D), off = 0;
    int n = s_b2dN;
    if (!n)
        return;
    s_b2dN = 0;
    if (!bindPass(&s_b2dPass, 0))
        return;
    if (s_vb2dPos + n > B2D_VERTS)
        s_vb2dPos = 0;
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_vb2d, 0,
                                       s_vb2dPos ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return;
    memcpy((NRVERTEX2D *)m.pData + s_vb2dPos, s_b2d, (size_t)n * sizeof(NRVERTEX2D));
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_vb2d, 0);
    if (s_boundVb != s_vb2d) {
        ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &s_vb2d, &stride, &off);
        s_boundVb = s_vb2d;
    }
    topology(s_b2dPrim);
    ID3D11DeviceContext_Draw(s_ctx, (UINT)n, (UINT)s_vb2dPos);
    s_vb2dPos += n;
    s_statDraws++;
    s_stat2D++;
}

void nrDraw2D(int primitive, const NRVERTEX2D *v, int count)
{
    int n, i, prim = primitive == NRPT_LINELIST ? NRPT_LINELIST : NRPT_TRIANGLELIST;
    NRVERTEX2D *dst;
    if (!s_ctx || count < (prim == NRPT_LINELIST ? 2 : 3))
        return;
    if (g_d8.shPass || g_d8.offTarget)  /* (modern: the shadow casters' and the reflections' passes are 3D only, as
                                         * d8d3d11.c draw2d) */
        return;
    n = primitive == NRPT_TRIANGLEFAN ? (count - 2) * 3 : count;
    if (n > B2D_VERTS)
        return;
    if (s_b2dN && (s_b2dPrim != prim || s_b2dN + n > B2D_VERTS || memcmp(&g_nrPass, &s_b2dPass, sizeof(NRPASS))))
        flush2D();
    if (!s_b2dN) {
        s_b2dPass = g_nrPass;
        s_b2dPrim = prim;
    }
    dst = s_b2d + s_b2dN;
    if (primitive == NRPT_TRIANGLEFAN)
        for (i = 1; i + 1 < count; i++) {
            *dst++ = v[0];
            *dst++ = v[i];
            *dst++ = v[i + 1];
        }
    else
        memcpy(dst, v, (size_t)n * sizeof(NRVERTEX2D));
    s_b2dN += n;
}

/* ---- meshes ---- */

NRMESH *nrMeshCreate(unsigned fvf, int stride, int nVerts, int nIndices)
{
    NRMESH *m;
    if (nVerts < 1 || nIndices < 1 || stride < 12)
        return NULL;
    m = (NRMESH *)memCalloc(1, sizeof(NRMESH));
    if (!m)
        return NULL;
    m->cpuV = (unsigned char *)memCalloc((size_t)nVerts, (size_t)stride);
    m->cpuI = (unsigned *)memCalloc((size_t)nIndices, sizeof(unsigned));
    if (!m->cpuV || !m->cpuI) {
        memFree(m->cpuV);
        memFree(m->cpuI);
        memFree(m);
        return NULL;
    }
    m->fvf = fvf;
    m->stride = stride;
    m->nVerts = nVerts;
    m->nIdx = nIndices;
    m->ib32 = nVerts > 0xffff;
    return m;
}

void *nrMeshVertices(NRMESH *m)
{
    return m ? m->cpuV : NULL;
}

unsigned *nrMeshIndices(NRMESH *m)
{
    return m ? m->cpuI : NULL;
}

static int meshIndexBuffer(NRMESH *m)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA init;
    void *data = m->cpuI;
    unsigned short *i16 = NULL;
    int i;
    RELEASE(m->ib, ID3D11Buffer);
    if (!m->ib32) {
        i16 = (unsigned short *)memCalloc((size_t)m->nIdx, sizeof(unsigned short));
        if (!i16)
            return 0;
        for (i = 0; i < m->nIdx; i++)
            i16[i] = (unsigned short)m->cpuI[i];
        data = i16;
    }
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = (UINT)((size_t)m->nIdx * (m->ib32 ? 4 : 2) + 15) & ~15u;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    init.pSysMem = data;
    init.SysMemPitch = init.SysMemSlicePitch = 0;
    if ((size_t)bd.ByteWidth > (size_t)m->nIdx * (m->ib32 ? 4 : 2)) {
        /* (the padding: the initial data must cover the whole buffer) */
        void *pad = memCalloc(1, bd.ByteWidth);
        if (pad) {
            memcpy(pad, data, (size_t)m->nIdx * (m->ib32 ? 4 : 2));
            init.pSysMem = pad;
            if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, &init, &m->ib)))
                m->ib = NULL;
            memFree(pad);
        }
    } else if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, &init, &m->ib)))
        m->ib = NULL;
    memFree(i16);
    return m->ib != NULL;
}

void nrMeshCommit(NRMESH *m)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA init;
    D3D11_MAPPED_SUBRESOURCE map;
    size_t bytes;
    if (!m || !s_dev)
        return;
    bytes = (size_t)m->nVerts * (size_t)m->stride;
    m->commits++;
    {
        unsigned h = hashBytes(m->cpuI, (size_t)m->nIdx * sizeof(unsigned));
        if (!m->ib || h != m->ihash) {
            if (s_boundIb == m->ib)
                s_boundIb = NULL;
            meshIndexBuffer(m);
            m->ihash = h;
        }
    }
    if (m->dynamic && m->vb) {
        if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)m->vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
            memcpy(map.pData, m->cpuV, bytes);
            ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)m->vb, 0);
        }
        return;
    }
    if (g_nperf)
        nperfAdd(NP_MESH, "mesh", nperfNow());
    if (m->vb) {                    /* a second upload: from now on a dynamic buffer */
        if (s_boundVb == m->vb)
            s_boundVb = NULL;
        RELEASE(m->vb, ID3D11Buffer);
        m->dynamic = 1;
    }
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = (UINT)((bytes + 15) & ~(size_t)15);
    bd.Usage = m->dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = m->dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
    if (bd.ByteWidth != bytes) {    /* (the initial data covers the padded size) */
        unsigned char *pad = (unsigned char *)memCalloc(1, bd.ByteWidth);
        if (!pad)
            return;
        memcpy(pad, m->cpuV, bytes);
        init.pSysMem = pad;
        init.SysMemPitch = init.SysMemSlicePitch = 0;
        if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, &init, &m->vb)))
            m->vb = NULL;
        memFree(pad);
    } else {
        init.pSysMem = m->cpuV;
        init.SysMemPitch = init.SysMemSlicePitch = 0;
        if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, &init, &m->vb)))
            m->vb = NULL;
    }
    if (!m->vb)
        logErr("native: can't create a vertex buffer of %u bytes", (unsigned)bytes);
}

void nrMeshRelease(NRMESH *m)
{
    if (!m)
        return;
    s_lvlEpoch++;                   /* (the level maps' kept draws may name it: drawn again) */
    if (s_boundVb == m->vb)
        s_boundVb = NULL;
    if (s_boundIb == m->ib)
        s_boundIb = NULL;
    RELEASE(m->vb, ID3D11Buffer);
    RELEASE(m->ib, ID3D11Buffer);
    if (m->round) {
        if (s_boundRound == m->round)
            s_roundKnown = 0;
        ID3D11ShaderResourceView_Release(m->round);
    }
    memFree(m->cpuV);
    memFree(m->cpuI);
    memFree(m);
}

void nrMeshRound(NRMESH *m, const float *v, int n)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA init;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd;
    ID3D11Buffer *b = NULL;
    short *q;
    int i;
    if (!s_dev || !m || m->round || n < 1 || (q = (short *)malloc((size_t)n * 2)) == NULL)
        return;
    for (i = 0; i < n; i++)
        q[i] = (short)(max(-1.0f, min(1.0f, v[i])) * 32767.0f);
    memset(&bd, 0, sizeof(bd));
    memset(&init, 0, sizeof(init));
    memset(&sd, 0, sizeof(sd));
    bd.ByteWidth = (UINT)n * 2;
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    init.pSysMem = q;
    sd.Format = DXGI_FORMAT_R16_SNORM;
    sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    sd.Buffer.NumElements = (UINT)n;
    if (SUCCEEDED(ID3D11Device_CreateBuffer(s_dev, &bd, &init, &b))) {
        if (FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)b, &sd, &m->round)))
            m->round = NULL;
        ID3D11Buffer_Release(b);
    }
    free(q);
}

static void drawMeshNow(NRMESH *m, int firstIndex, int nIndices);

void nrDrawMesh(NRMESH *m, int firstIndex, int nIndices)
{
    int64_t t0;
    if (s_gtOn <= 0) {
        drawMeshNow(m, firstIndex, nIndices);
        return;
    }
    t0 = platCounter();
    drawMeshNow(m, firstIndex, nIndices);
    s_cpuMeshT += platCounter() - t0;
}

/* (veg, Fur3D) the hair over a mesh just drawn, in the pass's state: its shells as instances (nfur.c) */
int nrFurDraw(NRMESH *m, int firstIndex, int nIndices, int shells)
{
    static struct { const char *name; char room[1024]; } gt = {"Fur3D (the hair)", {0}};
    UINT stride, off = 0;
    int ok;
    if (!s_ctx || !m || !m->vb || !m->ib || g_d8.shPass || g_d8.offTarget || nIndices < 3 || firstIndex < 0 ||
        firstIndex + nIndices > m->nIdx || liveStages(&g_nrPass) > 2)
        return 0;
    flush2D();
    s_furOn = 1;
    s_fxDirty = 1;
    ok = bindPass(&g_nrPass, m->fvf);
    s_furOn = 0;
    if (ok) {
        stride = (UINT)m->stride;
        ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &m->vb, &stride, &off);
        ID3D11DeviceContext_IASetIndexBuffer(s_ctx, m->ib, m->ib32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT, 0);
        s_boundVb = m->vb;
        s_boundIb = m->ib;
        topology(NRPT_TRIANGLELIST);
        nfurBind(s_dev, s_ctx);
        nvegTimerBegin(&gt, s_dev, s_ctx);
        ID3D11DeviceContext_DrawIndexedInstanced(s_ctx, (UINT)nIndices, (UINT)shells, (UINT)firstIndex, 0, 0);
        nvegTimerEnd(&gt, s_ctx, shells);
        nfurUnbind(s_ctx);
        s_statDraws++;
    }
    s_fxDirty = 1;                  /* (the next draw: the body's shaders again) */
    s_boundValid = 0;
    return ok;
}

static void drawMeshNow(NRMESH *m, int firstIndex, int nIndices)
{
    UINT stride, off = 0;
    int sky;
    if (!s_ctx || !m || !m->vb || !m->ib || nIndices < 3 || firstIndex < 0 || firstIndex + nIndices > m->nIdx)
        return;
    if (g_d8.shPass && lvlRecord(m, firstIndex, nIndices))
        return;
    flush2D();
    sky = (g_modern.depthClouds || g_modern.volumetrics || g_modern.sky || g_modern.atmosphere) && natmoSkyBefore(&g_nrPass);   /* (native renderer: natmo.c) */
    if (!(g_d8.shPass ? bindCaster(m->fvf) : bindPass(&g_nrPass, m->fvf)))
        return;
    if (s_boundVb != m->vb) {
        stride = (UINT)m->stride;
        ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &m->vb, &stride, &off);
        s_boundVb = m->vb;
    }
    if (s_boundIb != m->ib) {
        ID3D11DeviceContext_IASetIndexBuffer(s_ctx, m->ib, m->ib32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT, 0);
        s_boundIb = m->ib;
    }
    {                               /* (Snow3D: the soft snow edge of round things; else nothing, the shader reads 0) */
        ID3D11ShaderResourceView *r = g_d8.snowSurface == 1 && !g_d8.shPass ? m->round : NULL;
        if (!s_roundKnown || s_boundRound != r) {
            ID3D11DeviceContext_VSSetShaderResources(s_ctx, 52, 1, &r);
            s_boundRound = r;
            s_roundKnown = 1;
        }
    }
    topology(NRPT_TRIANGLELIST);
    issue(1, (UINT)nIndices, (UINT)firstIndex);
    s_statDraws++;
    if (sky) {                      /* (the clouds over the sky dome, natmo.c) */
        natmoSkyAfter((unsigned)nIndices, (unsigned)firstIndex);
        invalidate();
        s_fxDirty = 1;
    }
}

/* ---- vertices drawn once (the dynamic polygon buffer of 0x463c50) ---- */

#define USER_BYTES (1 << 20)
static ID3D11Buffer *s_vbUser;
static int s_vbUserPos;

void nrDrawUser(unsigned fvf, int stride, int primitive, const void *v, int count)
{
    D3D11_MAPPED_SUBRESOURCE m;
    UINT st = (UINT)stride, off = 0;
    int n, i, first;
    unsigned char *dst;
    const unsigned char *src = (const unsigned char *)v;
    if (!s_ctx || count < 3 || stride < 12)
        return;
    n = primitive == NRPT_TRIANGLEFAN ? (count - 2) * 3 : count;
    if ((size_t)n * (size_t)stride > USER_BYTES)
        return;
    flush2D();
    if (!(g_d8.shPass ? bindCaster(fvf) : bindPass(&g_nrPass, fvf)))
        return;
    first = (s_vbUserPos + stride - 1) / stride;    /* (a whole number of vertices of this stride in) */
    if ((size_t)(first + n) * (size_t)stride > USER_BYTES)
        first = 0;
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_vbUser, 0,
                                       first ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return;
    dst = (unsigned char *)m.pData + (size_t)first * (size_t)stride;
    if (primitive == NRPT_TRIANGLEFAN)
        for (i = 1; i + 1 < count; i++) {
            memcpy(dst, src, (size_t)stride);
            memcpy(dst + stride, src + (size_t)i * (size_t)stride, (size_t)stride);
            memcpy(dst + 2 * stride, src + (size_t)(i + 1) * (size_t)stride, (size_t)stride);
            dst += 3 * stride;
        }
    else
        memcpy(dst, src, (size_t)n * (size_t)stride);
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_vbUser, 0);
    ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &s_vbUser, &st, &off);
    s_boundVb = s_vbUser;
    topology(NRPT_TRIANGLELIST);
    issue(0, (UINT)n, (UINT)first);
    s_vbUserPos = (first + n) * stride;
    s_statDraws++;
}

/* ---- transforms, lights ---- */

static void normalMatrix(void)
{
    float a[9], det, k, *out = s_obj.normalWV;
    const float *w = s_world, *v = s_view.view;
    int r, c;
    for (r = 0; r < 3; r++)
        for (c = 0; c < 3; c++)
            a[r * 3 + c] = w[r * 4] * v[c] + w[r * 4 + 1] * v[4 + c] + w[r * 4 + 2] * v[8 + c];
    memset(out, 0, 16 * sizeof(float));
    out[15] = 1.0f;
    det = a[0] * (a[4] * a[8] - a[5] * a[7]) - a[1] * (a[3] * a[8] - a[5] * a[6]) + a[2] * (a[3] * a[7] - a[4] * a[6]);
    if (fabsf(det) < 1e-20f) {
        out[0] = out[5] = out[10] = 1.0f;
        return;
    }
    k = 1.0f / det;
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

void nrWorld(const float *m)
{
    int changed = memcmp(s_world, m, sizeof(s_world)) != 0;
    /* A world without a temporal object key is static from the blur pass's point of view. */
    /* Only a change of world transform starts a new untracked object. Repeated SetTransform(WORLD)
     * calls for the same object in one frame must not erase the previous matrix registered by
     * nrMotionObject() before its material / detail / emissive sub-passes. */
    if (changed && (g_modern.motionBlur == 2 || g_modern.motionBlur == 3) && !s_mbObjectPending &&
        memcmp(s_obj.prevWorld, m, sizeof(s_obj.prevWorld))) {
        memcpy(s_obj.prevWorld, m, sizeof(s_obj.prevWorld));
        s_objDirty = 1;
    }
    s_mbObjectPending = 0;
    s_obj.motion[0] = (float)g_modern.motionBlur;
    if (!changed)
        return;
    flush2D();
    memcpy(s_world, m, sizeof(s_world));
    memcpy(s_obj.world, m, sizeof(s_world));
    normalMatrix();
    s_objDirty = 1;
}

void nrMotionObject(const void *key, const float *world)
{
    unsigned h, probe;
    MBOBJHIST *e = NULL;
    unsigned frame = (unsigned)s_presentN;
    int objectMode = g_modern.motionBlur == 2 || g_modern.motionBlur == 3;
    if (!world || !objectMode)
        return;
    /* Reflection, shadow and other off-screen draws must not update the main scene's object history.
     * nrWorld() will treat an untracked transform as static for that auxiliary pass. */
    if (s_rtv != s_frameRtv || g_d8.offTarget || g_d8.shPass)
        return;
    if (!key || !s_mbObjects) {
        memcpy(s_obj.prevWorld, world, sizeof(s_obj.prevWorld));
        s_mbObjectPending = 1;
        s_objDirty = 1;
        return;
    }
    h = (unsigned)(((uintptr_t)key >> 4) * 2654435761u) & (MB_OBJECT_SLOTS - 1);
    for (probe = 0; probe < MB_OBJECT_SLOTS; probe++) {
        MBOBJHIST *q = &s_mbObjects[(h + probe) & (MB_OBJECT_SLOTS - 1)];
        if (!q->key || q->key == key) { e = q; break; }
    }
    if (!e) {
        if (!s_mbObjectOverflow) {
            s_mbObjectOverflow = 1;
            logMsg("native: MotionBlur object history is full; new objects will not blur until the next run");
        }
        memcpy(s_obj.prevWorld, world, sizeof(s_obj.prevWorld));
    } else if (e->key == key && e->frame == frame) {
        /* The base, dirt and detail passes can draw the same object more than once in a frame. */
        memcpy(s_obj.prevWorld, e->previous, sizeof(s_obj.prevWorld));
    } else {
        if (e->key == key && e->frame + 1 == frame)
            memcpy(e->previous, e->current, sizeof(e->previous));
        else
            memcpy(e->previous, world, sizeof(e->previous));
        if (!e->key) { e->key = key; s_mbObjectCount++; }
        e->frame = frame;
        memcpy(e->current, world, sizeof(e->current));
        memcpy(s_obj.prevWorld, e->previous, sizeof(s_obj.prevWorld));
    }
    s_mbObjectPending = 1;
    s_objDirty = 1;
}

void nrCamera(const float *view, const float *proj)
{
    flush2D();
    memcpy(s_view.view, view, sizeof(s_view.view));
    memcpy(s_view.proj, proj, sizeof(s_view.proj));
    s_projW = proj[11] != 0.0f;
    if (s_projW) {                  /* (native renderer, nrdepthfx.h: the 3D camera the 2D particles are drawn with) */
        memcpy(s_persp.view, view, sizeof(s_persp.view));
        memcpy(s_persp.proj, proj, sizeof(s_persp.proj));
    }
    s_viewDirty = 1;
    normalMatrix();
    s_objDirty = 1;
}

void nrMotionCamera(const void *cameraKey, const float *view, const float *proj)
{
    MBCAMHIST *h = NULL;
    unsigned frame = (unsigned)s_presentN, hash, probe;
    if (!cameraKey || !view || !proj || (g_modern.motionBlur != 1 && g_modern.motionBlur != 3))
        return;
    /* Do not let a reflection/shadow/auxiliary camera overwrite the primary camera history. */
    if (s_rtv != s_frameRtv || g_d8.offTarget || g_d8.shPass)
        return;
    hash = (unsigned)(((uintptr_t)cameraKey >> 4) * 2654435761u) & (MB_CAMERA_SLOTS - 1);
    for (probe = 0; probe < MB_CAMERA_SLOTS; probe++) {
        MBCAMHIST *q = &s_mbCamera[(hash + probe) & (MB_CAMERA_SLOTS - 1)];
        if (!q->key || q->key == cameraKey) { h = q; break; }
    }
    if (!h) {
        static int warned;
        if (!warned) {
            warned = 1;
            logMsg("native: MotionBlur camera history is full; camera blur is reset for new views");
        }
        memcpy(s_view.prevView, view, sizeof(s_view.prevView));
        memcpy(s_view.prevProj, proj, sizeof(s_view.prevProj));
        memcpy(s_mbPostPrevView, view, sizeof(s_mbPostPrevView));
        memcpy(s_mbPostPrevProj, proj, sizeof(s_mbPostPrevProj));
    } else {
        if (h->key == cameraKey && h->frame == frame && h->valid) {
            /* A second pass of the same view in this frame keeps the frame-start history. */
            memcpy(s_view.prevView, h->previousView, sizeof(s_view.prevView));
            memcpy(s_view.prevProj, h->previousProj, sizeof(s_view.prevProj));
        } else {
            if (h->key == cameraKey && h->valid && h->frame + 1 == frame) {
                memcpy(h->previousView, h->view, sizeof(h->previousView));
                memcpy(h->previousProj, h->proj, sizeof(h->previousProj));
            } else {
                memcpy(h->previousView, view, sizeof(h->previousView));
                memcpy(h->previousProj, proj, sizeof(h->previousProj));
            }
            h->key = cameraKey;
            h->frame = frame;
            h->valid = 1;
            memcpy(s_view.prevView, h->previousView, sizeof(s_view.prevView));
            memcpy(s_view.prevProj, h->previousProj, sizeof(s_view.prevProj));
        }
        memcpy(h->view, view, sizeof(h->view));
        memcpy(h->proj, proj, sizeof(h->proj));
    }
    memcpy(s_mbPostView, view, sizeof(s_mbPostView));
    memcpy(s_mbPostProj, proj, sizeof(s_mbPostProj));
    memcpy(s_mbPostPrevView, s_view.prevView, sizeof(s_mbPostPrevView));
    memcpy(s_mbPostPrevProj, s_view.prevProj, sizeof(s_mbPostPrevProj));
    s_mbPostFrame = frame;
    s_mbPostValid = 1;
    s_viewDirty = 1;
}

void nrTexMatrix(int stage, const float *m)
{
    if (stage < 0 || stage >= NR_STAGES || !memcmp(s_texM.texM[stage], m, 16 * sizeof(float)))
        return;
    flush2D();
    memcpy(s_texM.texM[stage], m, 16 * sizeof(float));
    s_texMDirty = 1;
}

void nrGetTexMatrix(int stage, float *m)
{
    if (stage >= 0 && stage < NR_STAGES)
        memcpy(m, s_texM.texM[stage], 16 * sizeof(float));
}

void nrViewport(int x, int y, int w, int h)
{
    D3D11_VIEWPORT vp;
    if (x + w > s_tgtW)
        w = x < s_tgtW ? s_tgtW - x : 0;
    if (y + h > s_tgtH)
        h = y < s_tgtH ? s_tgtH - y : 0;
    if (x == s_vpX && y == s_vpY && w == s_vpW && h == s_vpH)
        return;
    flush2D();
    s_vpX = x, s_vpY = y, s_vpW = w, s_vpH = h;
    s_obj.motion[1] = (float)w / (float)(s_tgtW > 0 ? s_tgtW : 1);
    s_obj.motion[2] = (float)h / (float)(s_tgtH > 0 ? s_tgtH : 1);
    s_objDirty = 1;
    s_view.screen[0] = 2.0f / (float)(w ? w : 1);
    s_view.screen[1] = 2.0f / (float)(h ? h : 1);
    s_view.screen[2] = (float)x;
    s_view.screen[3] = (float)y;
    s_viewDirty = 1;
    if (!s_ctx)
        return;
    vp.TopLeftX = (float)x;
    vp.TopLeftY = (float)y;
    vp.Width = (float)w;
    vp.Height = (float)h;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
}

void nrLight(int index, int type, const float *diffuse, const float *ambient, const float *direction)
{
    if (index < 0 || index >= 8)
        return;
    flush2D();
    s_lights[index].type = type;
    memcpy(s_lights[index].diffuse, diffuse, 4 * sizeof(float));
    memcpy(s_lights[index].ambient, ambient, 4 * sizeof(float));
    memcpy(s_lights[index].dir, direction, 3 * sizeof(float));
    if (type != 3) {
        static int warned;
        if (!warned) {
            warned = 1;
            logLevel(2, "native: Interim: light type %i (only directional lights are drawn; the original's only "
                        "light, the car light 0x507950, is one)\n", type);
        }
    }
    s_lightDirty = 1;
}

void nrLightEnable(int index, int on)
{
    if (index >= 0 && index < 8 && s_lights[index].on != (on != 0)) {
        flush2D();
        s_lights[index].on = on != 0;
        s_lightDirty = 1;
    }
}

void nrAmbient(unsigned color)
{
    if (s_ambient != color) {
        flush2D();
        s_ambient = color;
        s_lightDirty = 1;
    }
}

/* ---- textures ---- */

NRTEX *nrTexCreate(int width, int height, int mips, const unsigned char *const *levels)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA init[16];
    NRTEX *t;
    int i, w = width, h = height;
    long long npT = nperfNow();     /* (RCCARSRE_FRAMELOG) */
    if (!s_dev || mips < 1 || mips > 16 || width < 1 || height < 1)
        return NULL;
    for (i = 0; i < mips; i++) {
        init[i].pSysMem = levels[i];
        init[i].SysMemPitch = (UINT)(w * 4);
        init[i].SysMemSlicePitch = 0;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    t = (NRTEX *)memCalloc(1, sizeof(NRTEX));
    if (!t)
        return NULL;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)width;
    td.Height = (UINT)height;
    td.MipLevels = (UINT)mips;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, init, &t->tex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->tex, NULL, &t->srv))) {
        RELEASE(t->tex, ID3D11Texture2D);
        memFree(t);
        return NULL;
    }
    nperfAdd(NP_TEX, "texture", npT);
    return t;
}

NRTEX *nrTexCreateCube(int size, int mips, const unsigned char *const *levels)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA init[6 * 16];
    NRTEX *t;
    int f, i;
    if (!s_dev || mips < 1 || mips > 16 || size < 1)
        return NULL;
    for (f = 0; f < 6; f++)
        for (i = 0; i < mips; i++) {
            int w = size >> i;
            if (w < 1)
                w = 1;
            init[f * mips + i].pSysMem = levels[f * mips + i];
            init[f * mips + i].SysMemPitch = (UINT)(w * 4);
            init[f * mips + i].SysMemSlicePitch = 0;
        }
    t = (NRTEX *)memCalloc(1, sizeof(NRTEX));
    if (!t)
        return NULL;
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = (UINT)size;
    td.MipLevels = (UINT)mips;
    td.ArraySize = 6;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, init, &t->tex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->tex, NULL, &t->srv))) {
        RELEASE(t->tex, ID3D11Texture2D);
        memFree(t);
        return NULL;
    }
    t->b.cube = 1;
    return t;
}

void nrTexRelease(NRTEX *t)
{
    int s;
    if (!t)
        return;
    flush2D();
    if (s_offTex == t)
        nrTargetEnd();
    ngridTexGone(&t->b);           /* (DepthGrids) */
    if (t->b.depth)                 /* (modern texture depth / emissive: the companions go with it, d8ReleaseTexture) */
        nrTexRelease((NRTEX *)t->b.depth);
    if (t->b.emit)
        nrTexRelease((NRTEX *)t->b.emit);
    t->b.depth = t->b.emit = NULL;
    for (s = 0; s < NR_STAGES; s++) {
        if (g_nrPass.tex[s] == t)
            g_nrPass.tex[s] = NULL;
        if (s_bound.tex[s] == t)
            s_boundValid = 0;
    }
    for (s = 0; s < 13; s++)
        if (t->srv && s_boundSrv[s] == t->srv) {
            ID3D11ShaderResourceView *none = NULL;
            if (s_ctx)
                ID3D11DeviceContext_PSSetShaderResources(s_ctx, (UINT)s, 1, &none);
            s_boundSrv[s] = NULL;
        }
    for (s = 0; s < 6; s++)
        RELEASE(t->rtv[s], ID3D11RenderTargetView);
    RELEASE(t->dsv, ID3D11DepthStencilView);
    RELEASE(t->depth, ID3D11Texture2D);
    RELEASE(t->srv, ID3D11ShaderResourceView);
    RELEASE(t->tex, ID3D11Texture2D);
    memFree(t);
}

/* ---- the device ---- */

/* Direct3D 8's defaults of a new device (the emulated path's d8fDefaults), the driver's 0x45dd70 then sets its own */
void nrPassDefaults(void)
{
    int s;
    memset(&g_nrPass, 0, sizeof(g_nrPass));
    for (s = 0; s < NR_STAGES; s++) {
        NRSTAGE *st = &g_nrPass.st[s];
        st->cop = s ? NRTOP_DISABLE : NRTOP_MODULATE;
        st->ca1 = NRTA_TEXTURE;
        st->ca2 = NRTA_CURRENT;
        st->aop = s ? NRTOP_DISABLE : NRTOP_SELECTARG1;
        st->aa1 = NRTA_TEXTURE;
        st->aa2 = NRTA_CURRENT;
        st->set = (unsigned char)s;
        st->addrU = st->addrV = 1;
        st->magF = st->minF = 1;
    }
    g_nrPass.srcBlend = 2;
    g_nrPass.dstBlend = 1;
    g_nrPass.zWrite = 1;
    g_nrPass.zFunc = 4;
    g_nrPass.cull = 3;
    g_nrPass.fill = 3;
    g_nrPass.tfactor = 0xffffffffu;
    g_nrPass.lighting = 1;
    g_nrPass.localViewer = 1;
    g_nrPass.alphaFunc = 8;
    for (s = 0; s < NR_STAGES; s++) {
        memset(s_texM.texM[s], 0, sizeof(s_texM.texM[s]));
        s_texM.texM[s][0] = s_texM.texM[s][5] = s_texM.texM[s][10] = s_texM.texM[s][15] = 1.0f;
    }
    s_texMDirty = 1;
}

static int makeBuffers(void)
{
    D3D11_BUFFER_DESC bd;
    static const struct { ID3D11Buffer **b; UINT n; } cbs[] = {
        {&s_cbView, sizeof(CBVIEW)}, {&s_cbPass, sizeof(CBPASSC)}, {&s_cbObj, sizeof(CBOBJ)},
        {&s_cbTexM, sizeof(CBTEXM)}, {&s_cbLight, sizeof(CBLIGHT)}, {&s_cbFxV, sizeof(CBFXV)},
        {&s_cbFx, sizeof(NRFXC)}};
    int i;
    memset(&bd, 0, sizeof(bd));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    for (i = 0; i < (int)(sizeof(cbs) / sizeof(cbs[0])); i++) {
        bd.ByteWidth = (cbs[i].n + 15) & ~15u;
        if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, cbs[i].b)))
            return 0;
    }
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.ByteWidth = B2D_VERTS * sizeof(NRVERTEX2D);
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_vb2d)))
        return 0;
    bd.ByteWidth = USER_BYTES;
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_vbUser)))
        return 0;
    return 1;
}

static void aaMode(void);           /* (the modern features, further down) */
static int makeTargets(void);
static int motionTargetsInit(void);
static void motionTargetsRelease(void);
static void fxInit(void);
static void fxRelease(void);
static void dfxFrameBind(void);
static void finishFrame(void);
static void bindTargets(void);

/* (2026-12-13: VSync=off without a refresh-rate cap - the same as d8d3d11.c tearingSupported: a windowed flip-model
 * swap chain is held at the monitor's rate by the DWM unless it allows tearing) */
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

int nrInit(HWND hwnd, int width, int height, int vsync)
{
    DXGI_SWAP_CHAIN_DESC sd;
    D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr;
    s_width = width;
    s_height = height;
    s_vsync = vsync;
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
    s_tearing = !vsync && tearingSupported();
    sd.Flags = s_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    logMsg("native: VSync %i, tearing (no refresh-rate cap) %s", vsync, s_tearing ? "on" : "off");
    hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, want, 3, D3D11_SDK_VERSION, &sd,
                                       &s_swap, &s_dev, NULL, &s_ctx);
    if (FAILED(hr)) {
        logErr("native: D3D11CreateDeviceAndSwapChain failed 0x%08X", (unsigned)hr);
        return 0;
    }
    s_tgtW = width;
    s_tgtH = height;
    s_shArrayCmp = ID3D11Device_GetFeatureLevel(s_dev) >= D3D_FEATURE_LEVEL_10_1;
    aaMode();
    if (!makeTargets()) {
        logErr("native: no frame targets (%ix%i, %i sample(s))", width, height, s_samples);
        return 0;
    }
    if (g_modern.motionBlur && !motionTargetsInit()) {
        logErr("native: MotionBlur targets unavailable; the effect is disabled");
        g_modern.motionBlur = 0;
    }
    if ((g_modern.motionBlur == 2 || g_modern.motionBlur == 3) && !s_mbObjects) {
        s_mbObjects = (MBOBJHIST *)memCalloc(MB_OBJECT_SLOTS, sizeof(MBOBJHIST));
        if (!s_mbObjects) {
            logErr("native: MotionBlur object history unavailable; object blur is disabled");
            g_modern.motionBlur = g_modern.motionBlur == 3 ? 1 : 0;
        }
    }
    if (!s_scCsMade) {
        InitializeCriticalSection(&s_scCs);
        s_scCsMade = 1;
    }
    s_vsCache = (VSENT *)memCalloc(SH_SLOTS, sizeof(VSENT));
    s_psCache = (PSENT *)memCalloc(SH_SLOTS, sizeof(PSENT));
    s_b2d = (NRVERTEX2D *)memCalloc(B2D_VERTS, sizeof(NRVERTEX2D));
    if (!s_vsCache || !s_psCache || !s_b2d || !makeBuffers())
        return 0;
    statesUpFront();
    fxInit();
    shPrewarm();
    nrPassDefaults();
    memset(s_world, 0, sizeof(s_world));
    s_world[0] = s_world[5] = s_world[10] = s_world[15] = 1.0f;
    memcpy(s_obj.world, s_world, sizeof(s_world));
    memcpy(s_obj.prevWorld, s_world, sizeof(s_world));
    s_obj.motion[0] = (float)g_modern.motionBlur;
    s_vpX = s_vpY = -1;
    nrViewport(0, 0, width, height);
    {
        IDXGIDevice *xd = NULL;
        IDXGIAdapter *ad = NULL;
        DXGI_ADAPTER_DESC desc;
        if (SUCCEEDED(ID3D11Device_QueryInterface(s_dev, &IID_IDXGIDevice, (void **)&xd)) &&
            SUCCEEDED(IDXGIDevice_GetAdapter(xd, &ad)) && SUCCEEDED(IDXGIAdapter_GetDesc(ad, &desc)))
            logLevel(0, "native: GPU %ls, %u MB video memory, feature level 0x%x\n", desc.Description,
                     (unsigned)(desc.DedicatedVideoMemory >> 20), (unsigned)ID3D11Device_GetFeatureLevel(s_dev));
        if (ad)
            IDXGIAdapter_Release(ad);
        if (xd)
            IDXGIDevice_Release(xd);
    }
    logMsg("native: Direct3D 11 device (no Direct3D 8 emulation), %ix%i, AntiAlias %s", width, height,
           s_fxaa ? "fxaa" : s_samples == 4 ? "msaa4" : s_samples == 2 ? "msaa2" : "off");
    return 1;
}

static void clrRelease(void);
static void gtRelease(void);

void nrTerm(void)
{
    int i, j, k, l;
    int left = njobsStop(g_quit);   /* (the workers use the device) */
    if (left) {                     /* (the game ends, and one shader can take seconds: nothing is released under them, the
                                     * process's end takes everything, gminit.c WinMain) */
        logMsg("native: the exit does not wait for %i job(s) of the workers", left);
        return;
    }
    clrRelease();
    gtRelease();
    fxRelease();
    motionTargetsRelease();
    memFree(s_mbObjects);
    s_mbObjects = NULL;
    s_mbObjectCount = 0;
    memset(s_mbCamera, 0, sizeof(s_mbCamera));
    if (s_ctx)
        ID3D11DeviceContext_ClearState(s_ctx);
    for (i = 0; i < (int)(sizeof(s_blendSt) / sizeof(s_blendSt[0])); i++)
        RELEASE(s_blendSt[i], ID3D11BlendState);
    for (i = 0; i < 3; i++)
        for (j = 0; j < 4; j++)
            for (k = 0; k < 2; k++)
                for (l = 0; l < 16; l++)
                    RELEASE(s_depthSt[i][j][k][l], ID3D11DepthStencilState);
    for (i = 0; i < 2; i++)
        for (j = 0; j < 4; j++)
            for (k = 0; k < 4; k++)
                for (l = 0; l < 17; l++)
                    RELEASE(s_rasterSt[i][j][k][l], ID3D11RasterizerState);
    for (i = 0; i < SAMPLER_CACHE; i++)
        RELEASE(s_samplerSt[i].obj, ID3D11SamplerState);
    if (s_vsCache)
        for (i = 0; i < SH_SLOTS; i++) {
            RELEASE(s_vsCache[i].vs, ID3D11VertexShader);
            RELEASE(s_vsCache[i].layout, ID3D11InputLayout);
            shDrop(&s_vsCache[i].job);
        }
    if (s_psCache)
        for (i = 0; i < SH_SLOTS; i++) {
            RELEASE(s_psCache[i].ps, ID3D11PixelShader);
            shDrop(&s_psCache[i].job);
        }
    memFree(s_vsCache);
    memFree(s_psCache);
    memFree(s_b2d);
    s_vsCache = NULL;
    s_psCache = NULL;
    s_b2d = NULL;
    s_nVs = s_nPs = 0;
    s_b2dN = 0;
    RELEASE(s_cbView, ID3D11Buffer);
    RELEASE(s_cbPass, ID3D11Buffer);
    RELEASE(s_cbObj, ID3D11Buffer);
    RELEASE(s_cbTexM, ID3D11Buffer);
    RELEASE(s_cbLight, ID3D11Buffer);
    RELEASE(s_cbFxV, ID3D11Buffer);
    RELEASE(s_cbFx, ID3D11Buffer);
    RELEASE(s_vb2d, ID3D11Buffer);
    RELEASE(s_vbUser, ID3D11Buffer);
    s_rtv = NULL;
    s_dsv = NULL;
    RELEASE(s_frameDsv, ID3D11DepthStencilView);
    RELEASE(s_depthSrv, ID3D11ShaderResourceView);
    RELEASE(s_depth, ID3D11Texture2D);
    RELEASE(s_frameRtv, ID3D11RenderTargetView);
    RELEASE(s_backRtv, ID3D11RenderTargetView);
    RELEASE(s_sceneSrv, ID3D11ShaderResourceView);
    RELEASE(s_scene, ID3D11Texture2D);
    scFree();
    s_fxVValid = s_fxCValid = 0;
    RELEASE(s_swap, IDXGISwapChain);
    RELEASE(s_ctx, ID3D11DeviceContext);
    RELEASE(s_dev, ID3D11Device);
    s_boundValid = 0;
    s_boundVs = NULL;
    s_boundPs = NULL;
    s_boundVb = s_boundIb = NULL;
}

int nrWidth(void)
{
    return s_width;
}

int nrHeight(void)
{
    return s_height;
}

void nrSetVSync(int on)
{
    s_vsync = on;
}

int nrFrameNo(void)
{
    return s_presentN;
}

/* ---- GPU / CPU times (test aid RCCARSRE_GPUTIME=1, as the emulated path's: means every 120 frames) ---- */
#define GT_RING 4
static int s_gtOn = -1, s_gtFrame, s_gtStarted[GT_RING];
static ID3D11Query *s_gtDis[GT_RING], *s_gtTs[GT_RING][2];
static double s_gtSum, s_cpuSum, s_wallSum, s_presentSum;
static int s_gtN, s_gtFrames;
static int64_t s_tBegin, s_tLastPresent, s_tFreq;
static unsigned s_sumDraws, s_sum2D, s_sumBinds;

/* the frame's passes (RCCARSRE_GPUTIME=1, new code): a timestamp, the CPU counter and the draw / bind counts at each
 * change of pass, summed per pass kind over the 120 frames */
enum { PM_MAIN, PM_SHADOW, PM_LAMP, PM_REFL, PM_SSAO, PM_POST, PM_KINDS };
#define PM_MAX 96
static const char *const s_pmName[PM_KINDS] = {"main", "shadow", "lamp shadow", "reflections", "SSAO", "post"};
static ID3D11Query *s_pmTs[GT_RING][PM_MAX];
static unsigned char s_pmKind[GT_RING][PM_MAX];
static int s_pmN[GT_RING], s_pmCur = PM_MAIN, s_pmBeforeTarget = PM_MAIN;
static int64_t s_pmT0;
static unsigned s_pmD0, s_pmB0;
static double s_pmGpu[PM_KINDS], s_pmCpu[PM_KINDS];
static unsigned s_pmDraws[PM_KINDS], s_pmBinds[PM_KINDS], s_pmGpuN;

static void gtRelease(void)
{
    int r, k;
    for (r = 0; r < GT_RING; r++) {
        RELEASE(s_gtDis[r], ID3D11Query);
        RELEASE(s_gtTs[r][0], ID3D11Query);
        RELEASE(s_gtTs[r][1], ID3D11Query);
        for (k = 0; k < PM_MAX; k++)
            RELEASE(s_pmTs[r][k], ID3D11Query);
        s_pmN[r] = 0;
    }
    s_gtOn = -1;
}

static int gtReady(void)
{
    D3D11_QUERY_DESC qd;
    char v[8];
    int r, k;
    if (s_gtOn >= 0)
        return s_gtOn;
    s_gtOn = platGetEnv("RCCARSRE_GPUTIME", v, sizeof(v)) && atoi(v) > 0;
    if (!s_gtOn || !s_dev)
        return s_gtOn = 0;
    s_tFreq = platCounterFreq();
    for (r = 0; r < GT_RING; r++) {
        qd.MiscFlags = 0;
        qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        if (FAILED(ID3D11Device_CreateQuery(s_dev, &qd, &s_gtDis[r])))
            return s_gtOn = 0;
        qd.Query = D3D11_QUERY_TIMESTAMP;
        if (FAILED(ID3D11Device_CreateQuery(s_dev, &qd, &s_gtTs[r][0])) ||
            FAILED(ID3D11Device_CreateQuery(s_dev, &qd, &s_gtTs[r][1])))
            return s_gtOn = 0;
        for (k = 0; k < PM_MAX; k++)
            if (FAILED(ID3D11Device_CreateQuery(s_dev, &qd, &s_pmTs[r][k])))
                return s_gtOn = 0;
    }
    return 1;
}

/* the following commands belong to pass kind `kind` (RCCARSRE_GPUTIME only) */
static void pmSwitch(int kind)
{
    int r = s_gtFrame % GT_RING;
    int64_t t;
    if (s_gtOn <= 0 || kind == s_pmCur || !s_gtStarted[r])
        return;
    flush2D();
    t = platCounter();
    s_pmCpu[s_pmCur] += (double)(t - s_pmT0) * 1000.0 / (double)s_tFreq;
    s_pmDraws[s_pmCur] += s_statDraws - s_pmD0;
    s_pmBinds[s_pmCur] += s_statBinds - s_pmB0;
    s_pmT0 = t;
    s_pmD0 = s_statDraws;
    s_pmB0 = s_statBinds;
    s_pmCur = kind;
    if (s_pmN[r] < PM_MAX) {
        ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_pmTs[r][s_pmN[r]]);
        s_pmKind[r][s_pmN[r]++] = (unsigned char)kind;
    }
}

/* the frame's GPU span: from the first command after the last Present to the Present */
static void gtFrameStart(void)
{
    int r = s_gtFrame % GT_RING;
    if (gtReady() <= 0 || s_gtStarted[r])
        return;
    ID3D11DeviceContext_Begin(s_ctx, (ID3D11Asynchronous *)s_gtDis[r]);
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gtTs[r][0]);
    s_gtStarted[r] = 1;
    s_pmN[r] = 0;
    s_pmCur = PM_MAIN;
    s_pmBeforeTarget = PM_MAIN;
    s_pmT0 = platCounter();
    s_pmD0 = s_pmB0 = 0;
}

static void gtFrameEnd(int64_t tPresent0, int64_t tPresent1)
{
    int r = s_gtFrame % GT_RING;
    if (gtReady() <= 0)
        return;
    if (s_gtStarted[r]) {
        int64_t t = platCounter();
        s_pmCpu[s_pmCur] += (double)(t - s_pmT0) * 1000.0 / (double)s_tFreq;
        s_pmDraws[s_pmCur] += s_statDraws - s_pmD0;
        s_pmBinds[s_pmCur] += s_statBinds - s_pmB0;
        ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gtTs[r][1]);
        ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gtDis[r]);
    }
    if (s_tBegin && s_tLastPresent) {
        s_cpuSum += (double)(tPresent0 - s_tBegin) * 1000.0 / (double)s_tFreq;
        s_wallSum += (double)(tPresent1 - s_tLastPresent) * 1000.0 / (double)s_tFreq;
        s_presentSum += (double)(tPresent1 - tPresent0) * 1000.0 / (double)s_tFreq;
    }
    s_tLastPresent = tPresent1;
    s_sumDraws += s_statDraws;
    s_sum2D += s_stat2D;
    s_sumBinds += s_statBinds;
    s_gtFrame++;
    r = s_gtFrame % GT_RING;
    if (s_gtFrame >= GT_RING && s_gtStarted[r]) {     /* the oldest frame of the ring */
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
        UINT64 a = 0, b = 0;
        while (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_gtDis[r], &dj, sizeof(dj), 0) == S_FALSE)
            ;
        while (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_gtTs[r][0], &a, sizeof(a), 0) == S_FALSE)
            ;
        while (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_gtTs[r][1], &b, sizeof(b), 0) == S_FALSE)
            ;
        if (!dj.Disjoint && dj.Frequency && b >= a) {
            UINT64 prev = a, ts;
            int k, kind = PM_MAIN;
            s_gtSum += (double)(b - a) * 1000.0 / (double)dj.Frequency;
            s_gtN++;
            for (k = 0; k <= s_pmN[r]; k++) {   /* (each mark ends the previous pass kind's span) */
                ts = b;
                if (k < s_pmN[r])
                    while (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_pmTs[r][k], &ts, sizeof(ts), 0) ==
                           S_FALSE)
                        ;
                if (ts >= prev)
                    s_pmGpu[kind] += (double)(ts - prev) * 1000.0 / (double)dj.Frequency;
                prev = ts;
                if (k < s_pmN[r])
                    kind = s_pmKind[r][k];
            }
            s_pmGpuN++;
        }
    }
    s_gtStarted[r] = 0;
    if (++s_gtFrames >= 120) {
        logMsg("native: GPU time (120 frames): frame %.3f ms; CPU %.3f ms (render submission %.3f, Present %.3f), "
               "wall %.3f ms = %.1f fps; per frame %.1f draws (%.1f 2D batches), %.1f pass binds; shaders %i VS / %i PS",
               s_gtN ? s_gtSum / s_gtN : 0.0, (s_cpuSum + s_presentSum) / 120.0, s_cpuSum / 120.0,
               s_presentSum / 120.0, s_wallSum / 120.0, s_wallSum > 0.0 ? 120000.0 / s_wallSum : 0.0,
               s_sumDraws / 120.0, s_sum2D / 120.0, s_sumBinds / 120.0, s_nVs, s_nPs);
        {
            int k;
            for (k = 0; k < PM_KINDS; k++)
                logMsg("native: pass %-11s GPU %.3f ms, CPU %.3f ms, %.1f draws, %.1f binds a frame", s_pmName[k],
                       s_pmGpuN ? s_pmGpu[k] / s_pmGpuN : 0.0, s_pmCpu[k] / 120.0, s_pmDraws[k] / 120.0,
                       s_pmBinds[k] / 120.0);
            logMsg("native: CPU in ndrv3d objDraw %.3f ms a frame, in nrDrawMesh %.3f ms, in bindPass (all draw kinds) "
                   "%.3f ms", (double)s_cpuObjT * 1000.0 / (double)s_tFreq / 120.0,
                   (double)s_cpuMeshT * 1000.0 / (double)s_tFreq / 120.0,
                   (double)s_cpuBindT * 1000.0 / (double)s_tFreq / 120.0);
            s_cpuMeshT = s_cpuBindT = s_cpuObjT = 0;
            if (s_lvlStatKept || s_lvlStatDrawn)
                logMsg("native: the level's shadow map: %i layer(s) kept, %i drawn (120 frames; drawn as new %i, "
                       "moved %i, other count %i, other draws %i)", s_lvlStatKept, s_lvlStatDrawn, s_lvlWhy[0],
                       s_lvlWhy[1], s_lvlWhy[2], s_lvlWhy[3]);
            s_lvlStatKept = s_lvlStatDrawn = 0;
            memset(s_lvlWhy, 0, sizeof(s_lvlWhy));
            memset(s_pmGpu, 0, sizeof(s_pmGpu));
            memset(s_pmCpu, 0, sizeof(s_pmCpu));
            memset(s_pmDraws, 0, sizeof(s_pmDraws));
            memset(s_pmBinds, 0, sizeof(s_pmBinds));
            s_pmGpuN = 0;
        }
        s_gtSum = s_cpuSum = s_wallSum = s_presentSum = 0.0;
        s_gtN = s_gtFrames = 0;
        s_sumDraws = s_sum2D = s_sumBinds = 0;
    }
}

/* ---- the frame ---- */

void nrBeginFrame(void)
{
    ID3D11Buffer *vs[6], *ps[11];
    s_mbPostValid = 0;
    s_mbPostFrame = (unsigned)s_presentN;
    s_mbObjectPending = 0;
    s_obj.motion[0] = (float)g_modern.motionBlur;
    s_objDirty = 1;
    if (!s_ctx)
        return;
    if (s_gtOn != 0)
        s_tBegin = platCounter();
    s_statDraws = s_stat2D = s_statBinds = 0;
    gtFrameStart();
    s_rtv = s_frameRtv;
    s_dsv = s_frameDsv;
    s_tgtW = s_width;
    s_tgtH = s_height;
    bindTargets();                 /* also binds the motion-vector MRT when the main scene target is active */
    if (s_mbRtv && g_modern.motionBlur) {
        const float zero[4] = {0, 0, 0, 0};
        ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_mbRtv, zero);
    }
    s_vpX = -1;
    nrViewport(0, 0, s_width, s_height);
    vs[0] = s_cbView;
    vs[1] = s_cbPass;
    vs[2] = s_cbObj;
    vs[3] = s_cbTexM;
    vs[4] = s_cbLight;
    vs[5] = s_cbFxV;
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 0, 6, vs);
    memset(ps, 0, sizeof(ps));      /* (modern: CbFx b5, Shadow b6, PLights b7, PLDraw b8; Water b9 and the passes' b10
                                     * are bound by their own) */
    ps[0] = s_cbView;
    ps[1] = s_cbPass;
    ps[5] = s_cbFx;
    ps[6] = s_shCb;
    ps[7] = s_plCb;
    ps[8] = s_plDrawCb;
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 0, 9, ps);
    if (s_shSampler)
        ID3D11DeviceContext_PSSetSamplers(s_ctx, 4, 1, &s_shSampler);
    dfxFrameBind();                 /* (native renderer, nrdepthfx.h: b11, t19, t21, s8) */
    invalidate();
    s_fxDirty = 1;
}

void nrClear(int target, int zbuffer, unsigned color, float z)
{
    float c[4];
    if (!s_ctx || g_d8.shPass || g_d8.offTarget)  /* (modern: not in the shadow casters' / reflections' passes) */
        return;
    flush2D();
    color4(color, c);
    if (target)
        ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_rtv, c);
    if (zbuffer) {
        ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, z, 0);
        g_d8.cutMarked = 0;         /* (AlphaCutout's marks are gone with the stencil) */
    }
}

/* a rectangle cleared (Direct3D 8's Clear with a rect, 0x460ee0 with RHWCLEAR.useRect: the split screen's second
 * view, the 3D arrow's viewport): a triangle over the rectangle with the colour / depth written, no test */
static const char s_clrShader[] =
    "cbuffer CbClr : register(b13) { float4 clrColor; float4 clrZ; };\n"
    "float4 vsclr(uint id : SV_VertexID) : SV_Position {\n"
    "  float2 t = float2((id << 1) & 2, id & 2); return float4(t * float2(2, -2) + float2(-1, 1), clrZ.x, 1);\n"
    "}\n"
    "float4 psclr() : SV_Target { return clrColor; }\n";
static ID3D11VertexShader *s_clrVs;
static ID3D11PixelShader *s_clrPs;
static ID3D11BlendState *s_clrBlend[2];
static ID3D11DepthStencilState *s_clrDepth[2];
static ID3D11RasterizerState *s_clrRaster;
static ID3D11Buffer *s_clrCb;
static int s_clrState;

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
    if (!(b = compileHlsl(s_clrShader, sizeof(s_clrShader) - 1, "vsclr", "vs_4_0")))
        return 0;
    i = SUCCEEDED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b),
                                                  NULL, &s_clrVs));
    ID3D10Blob_Release(b);
    if (!i || !(b = compileHlsl(s_clrShader, sizeof(s_clrShader) - 1, "psclr", "ps_4_0")))
        return 0;
    i = SUCCEEDED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b),
                                                 NULL, &s_clrPs));
    ID3D10Blob_Release(b);
    if (!i)
        return 0;
    for (i = 0; i < 2; i++) {
        memset(&bd, 0, sizeof(bd));
        bd.RenderTarget[0].RenderTargetWriteMask = i ? D3D11_COLOR_WRITE_ENABLE_ALL : 0;
        memset(&dd, 0, sizeof(dd));
        dd.DepthEnable = i ? TRUE : FALSE;
        dd.DepthWriteMask = i ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        dd.StencilEnable = i ? TRUE : FALSE;
        dd.StencilReadMask = dd.StencilWriteMask = 0xff;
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

void nrClearRect(int target, int zbuffer, unsigned color, float z, int x0, int y0, int x1, int y1)
{
    static const float bf[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    D3D11_VIEWPORT vp, saved;
    UINT nvp = 1;
    float c[8];
    if (!s_ctx || g_d8.shPass || g_d8.offTarget)
        return;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > s_width)
        x1 = s_width;
    if (y1 > s_height)
        y1 = s_height;
    if ((x0 <= 0 && y0 <= 0 && x1 >= s_width && y1 >= s_height) || !clrMake()) {
        nrClear(target, zbuffer, color, z);
        return;
    }
    if (x1 <= x0 || y1 <= y0 || (!target && !zbuffer))
        return;
    flush2D();
    color4(color, c);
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
    topology(NRPT_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_clrVs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 13, 1, &s_clrCb);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_clrPs, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 13, 1, &s_clrCb);
    ID3D11DeviceContext_RSSetState(s_ctx, s_clrRaster);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_clrBlend[target != 0], bf, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_clrDepth[zbuffer != 0], 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &saved);
    if (zbuffer)
        g_d8.cutMarked = 0;
    invalidate();                   /* (everything is bound again by the next draw) */
}

/* ---- the modern features (native renderer, phase 2): the backend of nd8compat.c's front end, d8d3d11.c's counterparts with
 * the same targets, passes and HLSL (nrfxhlsl.h); only the plumbing is the native renderer's ---- */

NRTEX *nrTexOf(D8TEXTURE *t)
{
    return (NRTEX *)t;
}

D8TEXTURE *nrD8Of(NRTEX *t)
{
    return t ? &t->b : NULL;
}

void nrModernDirty(void)
{
    flush2D();
    s_fxDirty = 1;
}

void nrGetCamera(float *view, float *proj)
{
    if (view)
        memcpy(view, s_view.view, sizeof(s_view.view));
    if (proj)
        memcpy(proj, s_view.proj, sizeof(s_view.proj));
}

void nrGetWorld(float *m)
{
    memcpy(m, s_world, sizeof(s_world));
}

/* the first directional light that is on, towards the light (unit): d3d8emu.c tdConstants's light; 0 when none */
int nrLitDir(float *toLight)
{
    int i;
    for (i = 0; i < 8; i++) {
        float len = sqrtf(s_lights[i].dir[0] * s_lights[i].dir[0] + s_lights[i].dir[1] * s_lights[i].dir[1] +
                          s_lights[i].dir[2] * s_lights[i].dir[2]);
        if (!s_lights[i].on || s_lights[i].type != 3 || len < 1e-12f)
            continue;
        toLight[0] = -s_lights[i].dir[0] / len;
        toLight[1] = -s_lights[i].dir[1] / len;
        toLight[2] = -s_lights[i].dir[2] / len;
        return 1;
    }
    return 0;
}

/* a full-screen pass's own pipeline was bound: the next draw binds everything again (the cbuffers' slots b0 .. b10
 * keep theirs) */
static void afterPass(void)
{
    invalidate();
    s_fxDirty = 1;
}

/* the frame's target again (or the off-screen one the reflections draw into) with the viewport */
static void bindTargets(void)
{
    D3D11_VIEWPORT vp;
    if (s_mbRtv && g_modern.motionBlur && s_rtv == s_frameRtv && !g_d8.offTarget && !g_d8.shPass) {
        ID3D11RenderTargetView *rt[2] = {s_rtv, s_mbRtv};
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 2, rt, s_dsv);
    } else
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, s_dsv);
    vp.TopLeftX = (float)s_vpX;
    vp.TopLeftY = (float)s_vpY;
    vp.Width = (float)s_vpW;
    vp.Height = (float)s_vpH;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
}

/* ---- AntiAlias ([Graphics] AntiAlias, d8d3d11.c aaMode / makeTargets / finishFrame) ---- */

static ID3D11VertexShader *s_fxaaVs;
static ID3D11PixelShader *s_fxaaPs;
static ID3D11Buffer *s_fxaaCb;
static ID3D11SamplerState *s_fxaaSampler;

/* the scene's samples (1, 2, 4; less when the device has not got them) and the FXAA pass */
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
    g_d8.samples = s_samples;
}

/* the back buffer's view, the scene target (AntiAlias), the frame's depth (typeless: the water pass and SSAO copy
 * it) */
static int makeTargets(void)
{
    ID3D11Texture2D *back = NULL;
    D3D11_TEXTURE2D_DESC dd;
    D3D11_DEPTH_STENCIL_VIEW_DESC dv;
    D3D11_SHADER_RESOURCE_VIEW_DESC dsv;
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
    if (s_samples > 1 || s_fxaa) {
        dd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        dd.BindFlags = D3D11_BIND_RENDER_TARGET | (s_fxaa ? D3D11_BIND_SHADER_RESOURCE : 0);
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &dd, NULL, &s_scene)) ||
            FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_scene, NULL, &s_frameRtv)) ||
            (s_fxaa && FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_scene, NULL,
                                                                    &s_sceneSrv))))
            return 0;
    } else {
        s_frameRtv = s_backRtv;
        ID3D11RenderTargetView_AddRef(s_frameRtv);
    }
    dd.Format = DXGI_FORMAT_R24G8_TYPELESS;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL | (g_modern.motionBlur ? D3D11_BIND_SHADER_RESOURCE : 0);
    memset(&dv, 0, sizeof(dv));
    dv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dv.ViewDimension = s_samples > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &dd, NULL, &s_depth)) ||
        FAILED(ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)s_depth, &dv, &s_frameDsv)))
        return 0;
    if (g_modern.motionBlur) {
        memset(&dsv, 0, sizeof(dsv));
        dsv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        dsv.ViewDimension = s_samples > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
        if (s_samples == 1) {
            dsv.Texture2D.MostDetailedMip = 0;
            dsv.Texture2D.MipLevels = 1;
        }
        if (FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_depth, &dsv, &s_depthSrv))) {
            logErr("native: MotionBlur depth view unavailable; the effect is disabled");
            g_modern.motionBlur = 0;
        }
    }
    s_rtv = s_frameRtv;
    s_dsv = s_frameDsv;
    return 1;
}

static int motionTargetsInit(void)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_RENDER_TARGET_VIEW_DESC rd;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd;
    UINT levels = 0;
    DXGI_FORMAT format = DXGI_FORMAT_R16G16_FLOAT;
    if (!g_modern.motionBlur)
        return 1;
    if (s_samples > 1 && (FAILED(ID3D11Device_CheckMultisampleQualityLevels(s_dev, format, (UINT)s_samples, &levels)) || !levels))
        format = DXGI_FORMAT_R32G32_FLOAT;
    if (s_samples > 1 && (FAILED(ID3D11Device_CheckMultisampleQualityLevels(s_dev, format, (UINT)s_samples, &levels)) || !levels))
        return 0;
    s_mbFormat = format;
    memset(&td, 0, sizeof(td));
    td.Width = (UINT)s_width;
    td.Height = (UINT)s_height;
    td.MipLevels = td.ArraySize = 1;
    td.Format = format;
    td.SampleDesc.Count = (UINT)s_samples;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | (s_samples == 1 ? D3D11_BIND_SHADER_RESOURCE : 0);
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, s_samples == 1 ? &s_mbTex : &s_mbMsTex)))
        return 0;
    memset(&rd, 0, sizeof(rd));
    rd.Format = format;
    rd.ViewDimension = s_samples > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)(s_samples > 1 ? s_mbMsTex : s_mbTex), &rd, &s_mbRtv)))
        return 0;
    if (s_samples > 1) {
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_mbTex)))
            return 0;
    }
    memset(&sd, 0, sizeof(sd));
    sd.Format = format;
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MipLevels = 1;
    if (FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_mbTex, &sd, &s_mbSrv)))
        return 0;
    logMsg("native: MotionBlur vectors ready (%ix%i, %i sample(s), %s)", s_width, s_height, s_samples,
           format == DXGI_FORMAT_R16G16_FLOAT ? "RG16F" : "RG32F");
    return 1;
}

static void motionTargetsRelease(void)
{
    RELEASE(s_mbSrv, ID3D11ShaderResourceView);
    RELEASE(s_mbRtv, ID3D11RenderTargetView);
    RELEASE(s_mbMsTex, ID3D11Texture2D);
    RELEASE(s_mbTex, ID3D11Texture2D);
}

static int fxaaInit(void)
{
    D3D11_SAMPLER_DESC sd;
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA init;
    float rcp[4];
    ID3DBlob *b;
    int ok;
    if (!(b = compileHlsl(s_fxaaShader, sizeof(s_fxaaShader) - 1, "vsfxaa", "vs_4_0")))
        return 0;
    ok = SUCCEEDED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b),
                                                   NULL, &s_fxaaVs));
    ID3D10Blob_Release(b);
    if (!ok || !(b = compileHlsl(s_fxaaShader, sizeof(s_fxaaShader) - 1, "psfxaa", "ps_4_0")))
        return 0;
    ok = SUCCEEDED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b),
                                                  NULL, &s_fxaaPs));
    ID3D10Blob_Release(b);
    if (!ok)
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

/* before Present: the scene target into the back buffer (resolved, or through FXAA; its constants in b0 for the
 * pass, CbView's again after it) */
static void finishFrame(void)
{
    ID3D11Texture2D *back = NULL;
    ID3D11ShaderResourceView *none = NULL;
    D3D11_VIEWPORT vp;
    float bf[4] = {0, 0, 0, 0};
    if (s_frameRtv == s_backRtv || !s_scene)
        return;
    if (!s_fxaa) {
        if (SUCCEEDED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back))) {
            ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)back, 0, (ID3D11Resource *)s_scene, 0,
                                                   DXGI_FORMAT_B8G8R8A8_UNORM);
            ID3D11Texture2D_Release(back);
        }
        return;
    }
    if (!s_fxaaPs)
        return;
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
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 0, 1, &s_cbView);
    afterPass();
}

/* ---- the point lights (PointLights=1, the Night weather; d8d3d11.c pointLightsInit) ---- */

static void pointLightsInit(void)
{
    D3D11_BUFFER_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.ByteWidth = sizeof(CBPLIGHTS);
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_plCb)))
        s_plCb = NULL;
    bd.ByteWidth = sizeof(CBPLDRAW);
    if (s_plCb && FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_plDrawCb)))
        s_plDrawCb = NULL;
    if (!s_plCb || !s_plDrawCb) {
        logErr("native: no point light buffers (PointLights off)");
        RELEASE(s_plCb, ID3D11Buffer);
        RELEASE(s_plDrawCb, ID3D11Buffer);
        return;
    }
    memset(&s_plDrawUp, 0, sizeof(s_plDrawUp));
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_plDrawCb, 0, NULL, &s_plDrawUp, 0, 0);
    s_plReady = 1;
    s_plOn = g_modern.pointLights != 0;
    logMsg("native: point lights ready");
}

int nrPointLightsReady(void)
{
    return s_plReady;
}

void nrPointLightsSet(const CBPLIGHTS *d)
{
    if (!s_ctx || !s_plCb)
        return;
    flush2D();
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_plCb, 0, NULL, d, 0, 0);
}

int nrPointLightShader(int on)
{
    if (!s_plReady)
        return 0;
    on = on != 0;
    if (s_plOn != on) {
        flush2D();
        s_plOn = on;
        s_fxDirty = 1;
    }
    return on;
}

/* ---- the realtime shadow map (Shadows=realtime; d8d3d11.c's shadow map) ---- */

#define SH_LAYERS 8
static ID3D11Texture2D *s_shTex, *s_shsTex[2];
static ID3D11ShaderResourceView *s_shSrv, *s_shsSrv[2];
static ID3D11DepthStencilView *s_shDsv[SH_LAYERS], *s_shsDsv[2][SH_LAYERS];
static int s_shSize, s_shLayers, s_shLayer = -1, s_shsSize[2];
static float s_shSavedView[16], s_shSavedProj[16];
static int s_shVp[4];
/* (veg, [Nature] Foliage) the trees' own shadow map: one layer over the last cascade's square, soft, so that their
 * shade can be weaker than a car's shadow and stop at the baked light (nveghlsl.h s_vegShLib) */
#define FOL_SH_SIZE 2048
static ID3D11Texture2D *s_shfTex;
static ID3D11ShaderResourceView *s_shfSrv;
static ID3D11DepthStencilView *s_shfDsv[1];

static void lvlForget(void);

static void shadowRelease(void)
{
    int i, k;
    lvlForget();
    RELEASE(s_shSrv, ID3D11ShaderResourceView);
    for (i = 0; i < SH_LAYERS; i++)
        RELEASE(s_shDsv[i], ID3D11DepthStencilView);
    RELEASE(s_shTex, ID3D11Texture2D);
    for (k = 0; k < 2; k++) {
        RELEASE(s_shsSrv[k], ID3D11ShaderResourceView);
        for (i = 0; i < SH_LAYERS; i++)
            RELEASE(s_shsDsv[k][i], ID3D11DepthStencilView);
        RELEASE(s_shsTex[k], ID3D11Texture2D);
        s_shsSize[k] = 0;
    }
    s_shSize = s_shLayers = 0;
    RELEASE(s_shfSrv, ID3D11ShaderResourceView);
    RELEASE(s_shfDsv[0], ID3D11DepthStencilView);
    RELEASE(s_shfTex, ID3D11Texture2D);
    s_shfDrawn = 0;
}

/* a D32 depth array of layers (a depth view per layer, an R32 shader view of the array) */
static int shadowArray(int size, int layers, ID3D11Texture2D **tex, ID3D11ShaderResourceView **srv,
                       ID3D11DepthStencilView **dsv)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_DEPTH_STENCIL_VIEW_DESC dv;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    int i;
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
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, tex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)*tex, &sv, srv)))
        return 0;
    for (i = 0; i < layers; i++) {
        memset(&dv, 0, sizeof(dv));
        dv.Format = DXGI_FORMAT_D32_FLOAT;
        dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        dv.Texture2DArray.FirstArraySlice = (UINT)i;
        dv.Texture2DArray.ArraySize = 1;
        if (FAILED(ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)*tex, &dv, &dsv[i])))
            return 0;
    }
    return 1;
}

/* the dynamic map, the level's and the characters' (half the side, at least 256), the comparison sampler (linear,
 * LESS_EQUAL, border 1 = lit), the casters' rasterizer (no culling, slope scaled bias, no depth clip) and depth
 * state, the cascades' constant buffer */
static int shadowCreate(int size, int layers)
{
    static const char *const what[2] = {"level", "characters'"};
    D3D11_SAMPLER_DESC sd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_BUFFER_DESC bd;
    int k;
    if (s_shTex && s_shSize == size && s_shLayers == layers)
        return 1;
    shadowRelease();
    if (!shadowArray(size, layers, &s_shTex, &s_shSrv, s_shDsv)) {
        logErr("native: no %i x %i x %i shadow map", size, size, layers);
        shadowRelease();
        return 0;
    }
    s_shSize = size;
    s_shLayers = layers;
    for (k = 0; k < 2; k++) {
        int s = size / 2 < 256 ? 256 : size / 2, i;
        if (shadowArray(s, layers, &s_shsTex[k], &s_shsSrv[k], s_shsDsv[k])) {
            s_shsSize[k] = s;
            logMsg("native: the %s shadow map %i x %i, %i layer(s) (D32)", what[k], s, s, layers);
        } else {
            logErr("native: no %i x %i %s shadow map", s, s, what[k]);
            RELEASE(s_shsSrv[k], ID3D11ShaderResourceView);
            for (i = 0; i < SH_LAYERS; i++)
                RELEASE(s_shsDsv[k][i], ID3D11DepthStencilView);
            RELEASE(s_shsTex[k], ID3D11Texture2D);
        }
    }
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
            (!s_shCb && FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_shCb))))
            return 0;
    }
    logMsg("native: shadow map %i x %i, %i layer(s) (D32)", size, size, layers);
    return 1;
}

/* the casters' pass begins: the map's layers become the target one by one (nrShadowLayer); basis: world -> the
 * light's axes (metres) for the receivers. Mesh draws write depth only; 2D draws and clears are ignored meanwhile. */
int nrShadowBegin(int size, int layers, const float *basis)
{
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL};
    if (layers < 1)
        layers = 1;
    if (layers > SH_LAYERS)
        layers = SH_LAYERS;
    if (!s_shArrayCmp) {
        static int said;
        if (!said++)
            logErr("native: no realtime shadows (the shader needs feature level 10_1)");
        return 0;
    }
    if (!s_ctx || g_d8.shPass || !shadowCreate(size, layers))
        return 0;
    flush2D();
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 8, 3, none);
    if (s_shfTex)
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 30, 1, none);
    s_shfDrawn = 0;
    memcpy(s_shSavedView, s_view.view, sizeof(s_shSavedView));
    memcpy(s_shSavedProj, s_view.proj, sizeof(s_shSavedProj));
    s_shVp[0] = s_vpX, s_shVp[1] = s_vpY, s_shVp[2] = s_vpW, s_shVp[3] = s_vpH;
    memcpy(g_d8.xf.shadowVP, basis, sizeof(g_d8.xf.shadowVP));
    g_d8.shPass = 1;
    s_shLayer = -1;
    s_fxDirty = 1;
    pmSwitch(PM_SHADOW);
    return 1;
}

static void shadowViewport(int size)
{
    D3D11_VIEWPORT vp;
    vp.TopLeftX = vp.TopLeftY = 0.0f;
    vp.Width = vp.Height = (float)size;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
}

/* the following casters go into layer `layer` (cleared here), seen with the light's view / projection */
void nrShadowLayer(int layer, const float *lightView, const float *lightProj)
{
    if (!s_ctx || !g_d8.shPass || layer < 0 || layer >= s_shLayers)
        return;
    lvlFinish();
    s_shLayer = layer;
    pmSwitch(lightProj && lightProj[11] != 0.0f ? PM_LAMP : PM_SHADOW);  /* (a lamp's layer: a perspective view) */
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, s_shDsv[layer]);
    ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_shDsv[layer], D3D11_CLEAR_DEPTH, 1.0f, 0);
    if (s_shsDsv[0][layer] && !(lvlOn() && layer < LVL_LAYERS))   /* (kept: cleared by lvlFinish when drawn) */
        ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_shsDsv[0][layer], D3D11_CLEAR_DEPTH, 1.0f, 0);
    if (s_shsDsv[1][layer])
        ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_shsDsv[1][layer], D3D11_CLEAR_DEPTH, 1.0f, 0);
    shadowViewport(s_shSize);
    nrCamera(lightView, lightProj);
}

int nrShadowExtraSize(int k)
{
    return k >= 0 && k < 2 ? s_shsSize[k] : 0;
}

/* the following casters go into extra map k (0 the level, 1 the characters) of the current layer, or (-1) into the
 * dynamic one again */
void nrShadowExtraLayer(int k)
{
    if (!s_ctx || !g_d8.shPass || s_shLayer < 0 || k > 1 || (k >= 0 && !s_shsSize[k]))
        return;
    lvlFinish();
    if (k == 0 && lvlOn() && s_shLayer < LVL_LAYERS) {     /* (the level's map: recorded, made at lvlFinish) */
        s_lvlActive = s_shLayer;
        s_lvlSeen[s_shLayer] = 1;
        s_lvlRec[s_shLayer].n = 0;
        return;
    }
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, k >= 0 ? s_shsDsv[k][s_shLayer] : s_shDsv[s_shLayer]);
    shadowViewport(k >= 0 ? s_shsSize[k] : s_shSize);
}

int nrFoliageShadow(int on)
{
    if (!s_ctx || !g_d8.shPass || s_shLayer < 0)
        return 0;
    lvlFinish();
    if (!on) {
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, s_shDsv[s_shLayer]);
        shadowViewport(s_shSize);
        return 1;
    }
    if (!s_shfTex && !shadowArray(FOL_SH_SIZE, 1, &s_shfTex, &s_shfSrv, s_shfDsv)) {
        static int said;
        if (!said++)
            logErr("native: no foliage shadow map");
        return 0;
    }
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, s_shfDsv[0]);
    ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_shfDsv[0], D3D11_CLEAR_DEPTH, 1.0f, 0);
    shadowViewport(FOL_SH_SIZE);
    s_shfDrawn = 1;
    return 1;
}

/* the kept level map in use: RCCARSRE_SHADOWKEEP=0 turns it off (a test aid) */
static int lvlOn(void)
{
    char v[8];
    if (s_lvlOn < 0)
        s_lvlOn = !(platGetEnv("RCCARSRE_SHADOWKEEP", v, sizeof(v)) && atoi(v) == 0);
    return s_lvlOn;
}

/* a level mesh's draw into the recorded level map: 1 when recorded (not drawn now) */
static int lvlRecord(NRMESH *m, int first, int n)
{
    LVLLIST *l;
    LVLDRAW *d;
    if (s_lvlActive < 0)
        return 0;
    l = &s_lvlRec[s_lvlActive];
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 256;
        LVLDRAW *nd = (LVLDRAW *)realloc(l->d, (size_t)cap * sizeof(LVLDRAW));
        if (!nd)
            return 0;
        l->d = nd;
        l->cap = cap;
    }
    d = &l->d[l->n++];
    memset(d, 0, sizeof(*d));       /* (compared with memcmp: no stale padding) */
    d->m = m;
    d->commits = m->commits;
    d->first = first;
    d->n = n;
    memcpy(d->world, s_world, sizeof(d->world));
    return 1;
}

/* the recorded level map of the open layer: kept when it is the previous frame's, else cleared and drawn */
static void lvlFinish(void)
{
    int L = s_lvlActive, i;
    LVLLIST *r, *dn, t;
    float saved[16];
    if (L < 0)
        return;
    s_lvlActive = -1;
    r = &s_lvlRec[L];
    dn = &s_lvlDone[L];
    memcpy(s_lvlVP[L], s_view.view, 16 * sizeof(float));
    memcpy(s_lvlVP[L] + 16, s_view.proj, 16 * sizeof(float));
    if (s_lvlValid[L] && s_lvlDoneEpoch[L] == s_lvlEpoch && r->n == dn->n &&
        !memcmp(s_lvlVP[L], s_lvlDoneVP[L], sizeof(s_lvlVP[L])) &&
        (!r->n || !memcmp(r->d, dn->d, (size_t)r->n * sizeof(LVLDRAW)))) {
        s_lvlStatKept++;
    } else {
        s_lvlStatDrawn++;
        s_lvlWhy[!s_lvlValid[L] || s_lvlDoneEpoch[L] != s_lvlEpoch ? 0 :
                 memcmp(s_lvlVP[L], s_lvlDoneVP[L], sizeof(s_lvlVP[L])) ? 1 : r->n != dn->n ? 2 : 3]++;
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, s_shsDsv[0][L]);
        ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_shsDsv[0][L], D3D11_CLEAR_DEPTH, 1.0f, 0);
        shadowViewport(s_shsSize[0]);
        memcpy(saved, s_world, sizeof(saved));
        for (i = 0; i < r->n; i++) {
            const LVLDRAW *d = &r->d[i];
            UINT stride = (UINT)d->m->stride, off = 0;
            nrWorld(d->world);
            if (!bindCaster(d->m->fvf))
                continue;
            uploadDirty(1);
            if (s_boundVb != d->m->vb) {
                ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &d->m->vb, &stride, &off);
                s_boundVb = d->m->vb;
            }
            if (s_boundIb != d->m->ib) {
                ID3D11DeviceContext_IASetIndexBuffer(s_ctx, d->m->ib, d->m->ib32 ? DXGI_FORMAT_R32_UINT :
                                                     DXGI_FORMAT_R16_UINT, 0);
                s_boundIb = d->m->ib;
            }
            topology(NRPT_TRIANGLELIST);
            ID3D11DeviceContext_DrawIndexed(s_ctx, (UINT)d->n, (UINT)d->first, 0);
            s_statDraws++;
        }
        nrWorld(saved);
        memcpy(s_lvlDoneVP[L], s_lvlVP[L], sizeof(s_lvlVP[L]));
        s_lvlDoneEpoch[L] = s_lvlEpoch;
        s_lvlValid[L] = 1;
        t = *dn;                    /* (the record becomes the kept list; the old list's memory is reused) */
        *dn = *r;
        *r = t;
    }
    r->n = 0;
    /* (back to the layer's dynamic map, as nrShadowExtraLayer(-1) leaves it) */
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, s_shDsv[s_shLayer >= 0 ? s_shLayer : L]);
    shadowViewport(s_shSize);
}

/* the kept level maps forgotten (the maps made again, the device's end) */
static void lvlForget(void)
{
    int i;
    for (i = 0; i < LVL_LAYERS; i++) {
        s_lvlValid[i] = 0;
        s_lvlSeen[i] = 0;
    }
    s_lvlActive = -1;
}

/* the casters' pass ends: the frame's targets, viewport, view / projection again; the maps, the sampler and the
 * cascades' constants are bound for the receivers (t8 .. t10, s4, b6) */
void nrShadowEnd(void)
{
    ID3D11ShaderResourceView *srv[3];
    int i;
    if (!s_ctx || !g_d8.shPass)
        return;
    lvlFinish();
    for (i = 0; i < LVL_LAYERS && i < s_shLayers; i++) {    /* (a layer without the level's draws this frame) */
        if (lvlOn() && s_shsDsv[0][i] && !s_lvlSeen[i] && s_lvlValid[i]) {
            ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_shsDsv[0][i], D3D11_CLEAR_DEPTH, 1.0f, 0);
            s_lvlValid[i] = 0;
        }
        s_lvlSeen[i] = 0;
    }
    g_d8.shPass = 0;
    s_shLayer = -1;
    pmSwitch(PM_MAIN);
    nrCamera(s_shSavedView, s_shSavedProj);
    s_vpX = -1;
    nrViewport(s_shVp[0], s_shVp[1], s_shVp[2], s_shVp[3]);
    bindTargets();
    srv[0] = s_shSrv;
    srv[1] = s_shsSrv[0];
    srv[2] = s_shsSrv[1];
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 8, 3, srv);
    if (s_shfDrawn)
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 30, 1, &s_shfSrv);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 4, 1, &s_shSampler);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 6, 1, &s_shCb);
    afterPass();
}

/* debug aid: a layer of the map read back: the texels a caster was drawn into and the smallest depth */
int nrShadowStats(int layer, int *covered, float *minDepth)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *copy = NULL;
    int x, y, n = 0, ok = 0;
    float lo = 1.0f;
    if (!s_shTex || g_d8.shPass || layer < 0 || layer >= s_shLayers)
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

int nrShadowReady(void)
{
    return s_shSrv != NULL;
}

void nrShadowParams(void)
{
    if (s_ctx && s_shCb) {
        flush2D();
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_shCb, 0, NULL, &g_d8.shc, 0, 0);
    }
    s_fxDirty = 1;
}

/* ---- the reflections' render targets (Reflections=realtime, WaterFx; d8d3d11.c's) ---- */

static ID3D11RenderTargetView *s_mainRtv;
static ID3D11DepthStencilView *s_mainDsv;
static int s_mainVp[4], s_mainCutMarked;

/* a render target's depth (D24S8, AlphaCutout's stencil included) */
static int targetDepth(NRTEX *t, int w, int h)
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
    return SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &t->depth)) &&
           SUCCEEDED(ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)t->depth, NULL, &t->dsv));
}

/* a cube render target (B8G8R8A8, a full mip chain made by nrGenerateMips) with a depth buffer of its face size */
NRTEX *nrCreateRenderCube(int size)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    D3D11_RENDER_TARGET_VIEW_DESC rv;
    NRTEX *t;
    int f;
    if (!s_dev || size < 8)
        return NULL;
    t = (NRTEX *)memCalloc(1, sizeof(NRTEX));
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
        !targetDepth(t, size, size)) {
        nrTexRelease(t);
        return NULL;
    }
    for (f = 0; f < 6; f++) {
        memset(&rv, 0, sizeof(rv));
        rv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
        rv.Texture2DArray.FirstArraySlice = (UINT)f;
        rv.Texture2DArray.ArraySize = 1;
        if (FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)t->tex, &rv, &t->rtv[f]))) {
            nrTexRelease(t);
            return NULL;
        }
    }
    return t;
}

/* a 2D render target (B8G8R8A8, one level) with a depth buffer of its size */
NRTEX *nrCreateRenderTexture(int width, int height)
{
    D3D11_TEXTURE2D_DESC td;
    NRTEX *t;
    if (!s_dev || width < 8 || height < 8)
        return NULL;
    t = (NRTEX *)memCalloc(1, sizeof(NRTEX));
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
        !targetDepth(t, width, height)) {
        nrTexRelease(t);
        return NULL;
    }
    return t;
}

/* the following draws go into face `face` of t (0 for a 2D target), cleared to `color` and depth 1; the 2D path and
 * the clears are off until nrTargetEnd. The viewport is the caller's (camBegin). */
int nrTargetBegin(NRTEX *t, int face, unsigned color)
{
    ID3D11ShaderResourceView *none[16];
    float c[4];
    int s;
    if (!s_ctx || g_d8.shPass || !t || face < 0 || face > 5 || !t->rtv[face] || !t->dsv)
        return 0;
    flush2D();
    if (!g_d8.offTarget) {
        s_pmBeforeTarget = s_pmCur;
        pmSwitch(PM_REFL);
        s_mainRtv = s_rtv;
        s_mainDsv = s_dsv;
        s_mainVp[0] = s_vpX, s_mainVp[1] = s_vpY, s_mainVp[2] = s_vpW, s_mainVp[3] = s_vpH;
        s_mainCutMarked = g_d8.cutMarked;   /* (AlphaCutout's marks are the frame's) */
    }
    for (s = 0; s < NR_STAGES; s++)     /* (not read while it is drawn into) */
        if (g_nrPass.tex[s] == t)
            g_nrPass.tex[s] = NULL;
    memset(none, 0, sizeof(none));
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 8, none);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 13, 1, none);
    g_d8.offTarget = &t->b;
    s_offTex = t;
    s_rtv = t->rtv[face];
    s_dsv = t->dsv;
    s_tgtW = t->b.width;
    s_tgtH = t->b.height;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, s_dsv);
    color4(color, c);
    ID3D11DeviceContext_ClearRenderTargetView(s_ctx, s_rtv, c);
    ID3D11DeviceContext_ClearDepthStencilView(s_ctx, s_dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    g_d8.cutMarked = 0;
    afterPass();
    return 1;
}

/* the frame's own target again */
void nrTargetEnd(void)
{
    ID3D11ShaderResourceView *none[16];
    if (!g_d8.offTarget || !s_ctx)
        return;
    flush2D();
    pmSwitch(s_pmBeforeTarget);
    g_d8.offTarget = NULL;
    s_offTex = NULL;
    s_rtv = s_mainRtv;
    s_dsv = s_mainDsv;
    s_tgtW = s_width;
    s_tgtH = s_height;
    g_d8.cutMarked = s_mainCutMarked;
    memset(none, 0, sizeof(none));
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 8, none);
    s_vpX = -1;
    nrViewport(s_mainVp[0], s_mainVp[1], s_mainVp[2], s_mainVp[3]);
    bindTargets();
    afterPass();
}

void nrGenerateMips(NRTEX *t)
{
    if (s_ctx && t && t->srv && t->b.cube && t->rtv[0]) {
        flush2D();
        ID3D11DeviceContext_GenerateMips(s_ctx, t->srv);
    }
}

/* ---- the water pass (WaterFx; d8d3d11.c's) ---- */

static ID3D11Texture2D *s_wColor, *s_wDepth;
static ID3D11ShaderResourceView *s_wColorSrv, *s_wDepthSrv;

/* the water pass's copies of the frame: the colour single-sampled (resolved), the depth as the frame's */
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
    return SUCCEEDED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_wDepth)) &&
           SUCCEEDED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_wDepth, &sv, &s_wDepthSrv));
}

/* pswater (the full interpolants, the sea texture on stage 0) with the depth copy multisampled or not, its blend
 * (ONE, SRCALPHA), depth (test, no write) and sampler, the copies */
static int waterInit(void)
{
    D3D11_BLEND_DESC bd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_SAMPLER_DESC sd;
    D3D11_BUFFER_DESC cb;
    SBUF b = {0};
    ID3DBlob *ps;
    if (s_wState)
        return s_wState > 0;
    s_wState = -1;
    sbs(&b, "#define WATER 1\n");
    if (s_samples > 1)
        sbs(&b, "#define DEPTH_MS 1\n");
    sbs(&b, s_common);
    sbs(&b, "struct PSOut { float4 color : SV_Target0; float2 motion : SV_Target1; };\n");
    sbs(&b, s_psInFull);
    sbs(&b, s_fxWater);
    ps = b.p ? compileHlsl(b.p, b.n, "pswater", "ps_4_1") : NULL;
    free(b.p);
    if (!ps)
        return 0;
    if (FAILED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(ps), ID3D10Blob_GetBufferSize(ps),
                                              NULL, &s_wPs))) {
        ID3D10Blob_Release(ps);
        return 0;
    }
    ID3D10Blob_Release(ps);
    memset(&bd, 0, sizeof(bd));
    /* Water's colour is alpha blended, while its motion vector is written to a separate MRT. */
    bd.IndependentBlendEnable = TRUE;
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[1].BlendEnable = FALSE;
    bd.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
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
        FAILED(ID3D11Device_CreateBuffer(s_dev, &cb, NULL, &s_wCb)) || !waterCopies())
        return 0;
    s_wState = 1;
    logMsg("native: water pass ready (%ix%i copies, depth %s)", s_width, s_height,
           s_samples > 1 ? "multisampled" : "single-sampled");
    return 1;
}

static void waterRelease(void)
{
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
}

/* the frame's colour (resolved) or the back buffer, into dst */
static int copyFrame(ID3D11Texture2D *dst)
{
    ID3D11Texture2D *back = NULL;
    if (s_scene) {
        if (s_samples > 1)
            ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)dst, 0, (ID3D11Resource *)s_scene, 0,
                                                   DXGI_FORMAT_B8G8R8A8_UNORM);
        else
            ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)dst, (ID3D11Resource *)s_scene);
        return 1;
    }
    if (FAILED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
        return 0;
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)dst, (ID3D11Resource *)back);
    ID3D11Texture2D_Release(back);
    return 1;
}

/* the frame's colour and depth as they are now (before the sea) */
int nrWaterCapture(void)
{
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL};
    if (!s_ctx || g_d8.offTarget || g_d8.shPass || !waterInit())
        return 0;
    flush2D();
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 13, 3, none);
    if (!copyFrame(s_wColor))
        return 0;
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_wDepth, (ID3D11Resource *)s_depth);
    return 1;
}

/* the following mesh draws are the water pass (pswater, its blend and depth states, bindPass); refl: the planar
 * reflection (NULL: none) */
int nrWaterBegin(const D8WATER *p, NRTEX *refl)
{
    ID3D11ShaderResourceView *srv[3];
    if (!s_ctx || s_wState <= 0 || g_d8.offTarget || g_d8.shPass)
        return 0;
    flush2D();
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_wCb, 0, NULL, p, 0, 0);
    srv[0] = refl ? refl->srv : NULL;
    srv[1] = s_wColorSrv;
    srv[2] = s_wDepthSrv;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 13, 3, srv);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 9, 1, &s_wCb);
    g_d8.waterOn = 1;
    s_fxDirty = 1;
    return 1;
}

void nrWaterEnd(void)
{
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL};
    if (!s_ctx || !g_d8.waterOn)
        return;
    flush2D();
    g_d8.waterOn = 0;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 13, 3, none);
    afterPass();
}

/* ---- SSAO ([Graphics] SSAO; d8d3d11.c's: the passes in b10, t16 .. t18) ---- */

typedef struct CBAO {
    float vp[4], proj[4], par[4], half[4];
} CBAO;

static int s_aoState, s_aoDebug = -1, s_aoHalfW, s_aoHalfH;
static ID3D11VertexShader *s_aoVs;
static ID3D11PixelShader *s_aoPs, *s_aoBlurPs, *s_aoCompPs;
static ID3D11Buffer *s_aoCb;
static ID3D11BlendState *s_aoBlend, *s_aoNoBlend;
static ID3D11DepthStencilState *s_aoDepthSt;
static ID3D11RasterizerState *s_aoRaster;
static ID3D11Texture2D *s_aoDepth, *s_aoColor, *s_aoT[2];
static ID3D11ShaderResourceView *s_aoDepthSrv, *s_aoColorSrv, *s_aoSrv[2];
static ID3D11RenderTargetView *s_aoRtv[2];

static void ssaoRelease(void)
{
    int k;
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
    RELEASE(s_aoDepth, ID3D11Texture2D);
    RELEASE(s_aoColor, ID3D11Texture2D);
    for (k = 0; k < 2; k++) {
        RELEASE(s_aoSrv[k], ID3D11ShaderResourceView);
        RELEASE(s_aoRtv[k], ID3D11RenderTargetView);
        RELEASE(s_aoT[k], ID3D11Texture2D);
    }
    s_aoState = 0;
    g_d8.aoPhase = 0;
}

/* a pass shader of src (the depth multisampled or not) */
static void *passShader(const char *src, const char *entry, const char *target, int ms)
{
    SBUF b = {0};
    ID3DBlob *code;
    void *sh = NULL;
    if (ms)
        sbs(&b, "#define DEPTH_MS 1\n");
    sbs(&b, src);
    code = b.p ? compileHlsl(b.p, b.n, entry, target) : NULL;
    free(b.p);
    if (!code)
        return NULL;
    if (target[0] == 'v') {
        if (FAILED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(code),
                                                   ID3D10Blob_GetBufferSize(code), NULL, (ID3D11VertexShader **)&sh)))
            sh = NULL;
    } else if (FAILED(ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(code),
                                                     ID3D10Blob_GetBufferSize(code), NULL, (ID3D11PixelShader **)&sh)))
        sh = NULL;
    ID3D10Blob_Release(code);
    return sh;
}

static int ssaoInit(void)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv;
    D3D11_BLEND_DESC bd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_BUFFER_DESC cb;
    int k, ms = s_samples > 1;
    if (s_aoState)
        return s_aoState > 0;
    s_aoState = -1;
    if (!(s_aoVs = (ID3D11VertexShader *)passShader(s_aoShader, "vsao", "vs_4_0", ms)) ||
        !(s_aoPs = (ID3D11PixelShader *)passShader(s_aoShader, "psao", "ps_4_1", ms)) ||
        !(s_aoBlurPs = (ID3D11PixelShader *)passShader(s_aoShader, "psblur", "ps_4_1", ms)) ||
        !(s_aoCompPs = (ID3D11PixelShader *)passShader(s_aoShader, "pscomp", "ps_4_1", ms)))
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
    memset(&dd, 0, sizeof(dd));
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    memset(&cb, 0, sizeof(cb));
    cb.ByteWidth = sizeof(CBAO);
    cb.Usage = D3D11_USAGE_DEFAULT;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bd, &s_aoNoBlend)) ||
        FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_aoDepthSt)) ||
        FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_aoRaster)) ||
        FAILED(ID3D11Device_CreateBuffer(s_dev, &cb, NULL, &s_aoCb)))
        return 0;
    /* the copies (the colour resolved: the weights; the depth as the frame's) and the half resolution targets */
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
    if (ms) {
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
    s_aoState = 1;
    logMsg("native: SSAO ready (%ix%i, half %ix%i, depth %s)", s_width, s_height, s_aoHalfW, s_aoHalfH,
           ms ? "multisampled, sample 0" : "single-sampled");
    return 1;
}

/* a view's camera pass begins in the frame's target: its opaque draws write their occlusion weights (and the bit of an
 * instance, which GI asks for) */
static void dmEarly(void);
void nrSsaoBegin(void)
{
    int on;
    dmEarly();
    on = (g_modern.ssao || g_modern.gi) && s_ctx && !g_d8.offTarget && !g_d8.shPass && s_view.proj[11] != 0.0f;
    if (g_d8.aoPhase != on) {
        flush2D();
        g_d8.aoPhase = on;
        s_fxDirty = 1;
    }
}

/* the occlusion of the view's opaque scene, now (before its blended objects) */
static void ssaoApply(float radius, float strength)
{
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL}, *srv[3];
    D3D11_VIEWPORT saved, vp;
    UINT nvp = 1;
    CBAO c;
    float bf[4] = {0, 0, 0, 0};
    int k;
    if (!g_d8.aoPhase)
        return;
    flush2D();
    g_d8.aoPhase = 0;
    s_fxDirty = 1;
    if (!s_ctx || g_d8.offTarget || g_d8.shPass || s_view.proj[11] == 0.0f || !s_vpW || !s_vpH || strength <= 0.0f ||
        !ssaoInit())
        return;
    if (!copyFrame(s_aoColor))
        return;
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)s_aoDepth, (ID3D11Resource *)s_depth);
    memset(&c, 0, sizeof(c));
    c.vp[0] = (float)s_vpX, c.vp[1] = (float)s_vpY, c.vp[2] = (float)s_vpW, c.vp[3] = (float)s_vpH;
    c.proj[0] = s_view.proj[0], c.proj[1] = s_view.proj[5], c.proj[2] = s_view.proj[10], c.proj[3] = s_view.proj[14];
    c.par[0] = radius, c.par[1] = strength;
    c.half[0] = (float)s_aoHalfW, c.half[1] = (float)s_aoHalfH;
    c.half[2] = 1.0f / (float)s_aoHalfW, c.half[3] = 1.0f / (float)s_aoHalfH;
    ID3D11DeviceContext_RSGetViewports(s_ctx, &nvp, &saved);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, none);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_aoVs, NULL, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_aoRaster);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_aoDepthSt, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_aoNoBlend, bf, 0xffffffffu);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 10, 1, &s_aoCb);
    vp.TopLeftX = (float)(s_vpX / 2);       /* (the half resolution passes over the viewport's half) */
    vp.TopLeftY = (float)(s_vpY / 2);
    vp.Width = (float)((s_vpW + 1) / 2);
    vp.Height = (float)((s_vpH + 1) / 2);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_aoCb, 0, NULL, &c, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_aoRtv[0], NULL);
    srv[0] = s_aoDepthSrv, srv[1] = s_aoColorSrv, srv[2] = NULL;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, srv);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_aoPs, NULL, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    for (k = 0; k < 2; k++) {       /* the blur: across, then down */
        c.par[2] = k == 0 ? 1.0f : 0.0f, c.par[3] = k == 0 ? 0.0f : 1.0f;
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_aoCb, 0, NULL, &c, 0, 0);
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, none);
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_aoRtv[k == 0 ? 1 : 0], NULL);
        srv[2] = s_aoSrv[k == 0 ? 0 : 1];
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, srv);
        ID3D11DeviceContext_PSSetShader(s_ctx, s_aoBlurPs, NULL, 0);
        ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    }
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, none);     /* the frame x (1 - ao) */
    if (s_mbRtv && g_modern.motionBlur && s_rtv == s_frameRtv && !g_d8.offTarget && !g_d8.shPass) {
        ID3D11RenderTargetView *rt[2] = {s_rtv, s_mbRtv};
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 2, rt, NULL);
    } else
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &saved);
    srv[2] = s_aoSrv[0];
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, srv);
    if (s_aoDebug < 0) {
        char e[16];
        s_aoDebug = platGetEnv("RCCARSRE_AODEBUG", e, sizeof(e)) && atoi(e) > 0;
        if (s_aoDebug)
            logMsg("native: RCCARSRE_AODEBUG: the SSAO term is shown (white: none, black: full)");
    }
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_aoDebug ? s_aoNoBlend : s_aoBlend, bf, 0xffffffffu);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_aoCompPs, NULL, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, none);
    bindTargets();
    afterPass();
}

/* (the pass kind of RCCARSRE_GPUTIME around it) */
void nrSsaoApply(float radius, float strength)
{
    int prev = s_pmCur;
    pmSwitch(PM_SSAO);
    ssaoApply(radius, strength);
    pmSwitch(prev);
}

/* ---- tone mapping and bloom ([Graphics] ToneMap / Bloom; d8d3d11.c's: b10, t16 / t17, s7) ---- */

typedef struct CBPF {
    float vp[4], size[4], par[4], par2[4], motion[4];
    float invViewProj[16], prevViewProj[16];
} CBPF;

/* mtxInverse() in phys/rbody.c is for affine world transforms (its determinant assumes m[15] == 1).
 * A view-projection matrix is perspective and has m[15] == 0, so that routine always rejects it.
 * Use a full 4x4 Gauss-Jordan inverse for temporal reprojection. */
static int motionInverse44(const float *m, float *out)
{
    double a[4][8];
    int r, c, k;
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++)
            a[r][c] = m[r * 4 + c];
        for (c = 0; c < 4; c++)
            a[r][c + 4] = r == c ? 1.0 : 0.0;
    }
    for (c = 0; c < 4; c++) {
        int pivot = c;
        double best = fabs(a[c][c]);
        for (r = c + 1; r < 4; r++) {
            double v = fabs(a[r][c]);
            if (v > best) best = v, pivot = r;
        }
        if (best < 1e-12)
            return 0;
        if (pivot != c)
            for (k = 0; k < 8; k++) {
                double t = a[c][k]; a[c][k] = a[pivot][k]; a[pivot][k] = t;
            }
        {
            double d = a[c][c];
            for (k = 0; k < 8; k++) a[c][k] /= d;
        }
        for (r = 0; r < 4; r++) if (r != c) {
            double d = a[r][c];
            for (k = 0; k < 8; k++) a[r][k] -= d * a[c][k];
        }
    }
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            out[r * 4 + c] = (float)a[r][c + 4];
    return 1;
}

static void motionMul44(const float *a, const float *b, float *out)
{
    int r, c, k;
    float t[16];
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++) {
            float v = 0.0f;
            for (k = 0; k < 4; k++)
                v += a[r * 4 + k] * b[k * 4 + c];
            t[r * 4 + c] = v;
        }
    memcpy(out, t, sizeof(t));
}

static int motionPostMatrices(CBPF *c)
{
    float currentVP[16], previousVP[16];
    static const float ident[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float *view = s_mbPostView, *proj = s_mbPostProj;
    const float *prevView = s_mbPostPrevView, *prevProj = s_mbPostPrevProj;
    /* d8PostFx() is called from gmscene.c before d8Present()/nrPresent(). The current scene
     * and its camera history therefore carry the same present number, not the next one. */
    if (!s_mbPostValid || s_mbPostFrame != (unsigned)s_presentN) {
        memset(c->invViewProj, 0, sizeof(c->invViewProj));
        memcpy(c->invViewProj, ident, sizeof(ident));
        memset(c->prevViewProj, 0, sizeof(c->prevViewProj));
        memcpy(c->prevViewProj, ident, sizeof(ident));
        return 0;
    }
    motionMul44(view, proj, currentVP);
    motionMul44(prevView, prevProj, previousVP);
    if (!motionInverse44(currentVP, c->invViewProj)) {
        memcpy(c->invViewProj, ident, sizeof(ident));
        memcpy(c->prevViewProj, ident, sizeof(ident));
        return 0;
    }
    memcpy(c->prevViewProj, previousVP, sizeof(previousVP));
    return 1;
}

static int s_pfState, s_pfQW, s_pfQH;
static ID3D11VertexShader *s_pfVs;
static ID3D11PixelShader *s_pfPs[4];
static ID3D11Texture2D *s_pfColor, *s_pfMotionColor, *s_pfT[2];
static ID3D11ShaderResourceView *s_pfColorSrv, *s_pfMotionSrv, *s_pfSrv[2];
static ID3D11RenderTargetView *s_pfMotionRtv, *s_pfRtv[2];
static ID3D11Buffer *s_pfCb;
static ID3D11SamplerState *s_pfSmp;
static ID3D11BlendState *s_pfBlend;
static ID3D11DepthStencilState *s_pfDepthSt;
static ID3D11RasterizerState *s_pfRaster;

static void pfRelease(void)
{
    int k;
    RELEASE(s_pfColorSrv, ID3D11ShaderResourceView);
    RELEASE(s_pfMotionRtv, ID3D11RenderTargetView);
    RELEASE(s_pfMotionSrv, ID3D11ShaderResourceView);
    RELEASE(s_pfMotionColor, ID3D11Texture2D);
    RELEASE(s_pfColor, ID3D11Texture2D);
    for (k = 0; k < 2; k++) {
        RELEASE(s_pfRtv[k], ID3D11RenderTargetView);
        RELEASE(s_pfSrv[k], ID3D11ShaderResourceView);
        RELEASE(s_pfT[k], ID3D11Texture2D);
    }
    for (k = 0; k < 4; k++)
        RELEASE(s_pfPs[k], ID3D11PixelShader);
    RELEASE(s_pfVs, ID3D11VertexShader);
    RELEASE(s_pfCb, ID3D11Buffer);
    RELEASE(s_pfSmp, ID3D11SamplerState);
    RELEASE(s_pfBlend, ID3D11BlendState);
    RELEASE(s_pfDepthSt, ID3D11DepthStencilState);
    RELEASE(s_pfRaster, ID3D11RasterizerState);
    s_pfState = 0;
}

static int pfInit(void)
{
    static const char *const entry[4] = {"psmotion", "psbright", "psblur", "pscomp"};
    D3D11_TEXTURE2D_DESC td;
    D3D11_BLEND_DESC bd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_SAMPLER_DESC sd;
    D3D11_BUFFER_DESC cb;
    float zero[4] = {0, 0, 0, 0};
    int k;
    if (s_pfState)
        return s_pfState > 0;
    s_pfState = -1;
    if (!(s_pfVs = (ID3D11VertexShader *)passShader(s_pfShader, "vspf", "vs_4_0", 0)))
        return 0;
    for (k = 0; k < 4; k++)
        if (!(s_pfPs[k] = (ID3D11PixelShader *)passShader(s_pfShader, entry[k], "ps_4_0", 0)))
            return 0;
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
        FAILED(ID3D11Device_CreateBuffer(s_dev, &cb, NULL, &s_pfCb)))
        return 0;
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
    if (g_modern.motionBlur) {
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &s_pfMotionColor)) ||
            FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_pfMotionColor, NULL, &s_pfMotionSrv)) ||
            FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_pfMotionColor, NULL, &s_pfMotionRtv))) {
            logErr("native: MotionBlur resolve target unavailable; the effect is disabled");
            g_modern.motionBlur = 0;
            RELEASE(s_pfMotionRtv, ID3D11RenderTargetView);
            RELEASE(s_pfMotionSrv, ID3D11ShaderResourceView);
            RELEASE(s_pfMotionColor, ID3D11Texture2D);
        }
    }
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
    s_pfState = 1;
    logMsg("native: postFX ready (%ix%i, bloom %ix%i, MotionBlur %s)", s_width, s_height, s_pfQW, s_pfQH,
           g_modern.motionBlur == 1 ? "camera" : g_modern.motionBlur == 2 ? "object" : g_modern.motionBlur == 3 ? "both" : "off");
    return 1;
}

/* a view's camera pass is complete: its picture toned, the bloom added */
static void postFx(void)
{
    ID3D11ShaderResourceView *none[5] = {NULL, NULL, NULL, NULL, NULL}, *srv[5];
    ID3D11ShaderResourceView *sceneSrv;
    D3D11_VIEWPORT saved, vp;
    UINT nvp = 1;
    CBPF c;
    float bf[4] = {0, 0, 0, 0};
    int k, v[4], motionOn;
    if (!s_ctx || g_d8.offTarget || g_d8.shPass || !s_vpW || !s_vpH || !pfInit())
        return;
    flush2D();
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, NULL);
    if (!copyFrame(s_pfColor)) {
        bindTargets();
        return;
    }
    /* The resolved motion vectors and colour are sampled only after detaching the scene MRT. */
    motionOn = g_modern.motionBlur && s_mbRtv && s_mbSrv && s_pfMotionRtv && s_pfMotionSrv && s_depthSrv;
    if (!drvCamView(v) || v[0] < 0 || v[1] < 0 || v[0] + v[2] > s_width || v[1] + v[3] > s_height)
        v[0] = s_vpX, v[1] = s_vpY, v[2] = s_vpW, v[3] = s_vpH;
    memset(&c, 0, sizeof(c));
    c.vp[0] = (float)v[0], c.vp[1] = (float)v[1], c.vp[2] = (float)v[2], c.vp[3] = (float)v[3];
    c.size[0] = 1.0f / (float)s_width, c.size[1] = 1.0f / (float)s_height;
    c.size[2] = 1.0f / (float)s_pfQW, c.size[3] = 1.0f / (float)s_pfQH;
    c.par[0] = g_modern.exposure, c.par[1] = g_modern.bloom ? g_modern.bloomStrength : 0.0f;
    c.par[2] = g_modern.bloomThreshold, c.par[3] = (float)g_modern.toneMap;
    c.par2[0] = g_modern.saturation, c.par2[1] = g_modern.contrast;
    c.motion[0] = g_modern.motionBlurStrength;
    c.motion[1] = (float)g_modern.motionBlurSamples;
    c.motion[2] = (float)g_modern.motionBlur;
    c.motion[3] = (float)s_samples;
    if (motionOn)
        motionPostMatrices(&c);
    ID3D11DeviceContext_RSGetViewports(s_ctx, &nvp, &saved);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 5, none);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_pfVs, NULL, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_pfRaster);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_pfDepthSt, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_pfBlend, bf, 0xffffffffu);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 10, 1, &s_pfCb);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 7, 1, &s_pfSmp);
    sceneSrv = s_pfColorSrv;
    if (motionOn) {
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, NULL, NULL);
        if (s_samples > 1)
            ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)s_mbTex, 0,
                                                   (ID3D11Resource *)s_mbMsTex, 0, s_mbFormat);
        vp.TopLeftX = (float)v[0], vp.TopLeftY = (float)v[1], vp.Width = (float)v[2], vp.Height = (float)v[3];
        vp.MinDepth = 0.0f, vp.MaxDepth = 1.0f;
        ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_pfCb, 0, NULL, &c, 0, 0);
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_pfMotionRtv, NULL);
        srv[0] = s_pfColorSrv, srv[1] = NULL, srv[2] = s_mbSrv;
        srv[3] = s_samples > 1 ? NULL : s_depthSrv;
        srv[4] = s_samples > 1 ? s_depthSrv : NULL;
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 5, srv);
        ID3D11DeviceContext_PSSetShader(s_ctx, s_pfPs[0], NULL, 0);
        ID3D11DeviceContext_Draw(s_ctx, 3, 0);
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 5, none);
        sceneSrv = s_pfMotionSrv;
    }
    if (c.par[1] > 0.0f) {          /* the quarter-resolution bright and separable blur passes */
        vp.TopLeftX = (float)(v[0] / 4);
        vp.TopLeftY = (float)(v[1] / 4);
        vp.Width = (float)((v[0] + v[2] + 3) / 4 - v[0] / 4);
        vp.Height = (float)((v[1] + v[3] + 3) / 4 - v[1] / 4);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_pfCb, 0, NULL, &c, 0, 0);
        ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_pfRtv[0], NULL);
        srv[0] = sceneSrv, srv[1] = NULL, srv[2] = NULL;
        ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, srv);
        ID3D11DeviceContext_PSSetShader(s_ctx, s_pfPs[1], NULL, 0);
        ID3D11DeviceContext_Draw(s_ctx, 3, 0);
        for (k = 0; k < 4; k++) {
            float step = k < 2 ? 1.0f : 2.5f;
            c.par2[2] = (k & 1) ? 0.0f : step, c.par2[3] = (k & 1) ? step : 0.0f;
            ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_pfCb, 0, NULL, &c, 0, 0);
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, none);
            ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_pfRtv[(k & 1) ? 0 : 1], NULL);
            srv[1] = s_pfSrv[(k & 1) ? 1 : 0];
            ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, srv);
            ID3D11DeviceContext_PSSetShader(s_ctx, s_pfPs[2], NULL, 0);
            ID3D11DeviceContext_Draw(s_ctx, 3, 0);
        }
    }
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 5, none);
    vp.TopLeftX = (float)v[0], vp.TopLeftY = (float)v[1], vp.Width = (float)v[2], vp.Height = (float)v[3];
    vp.MinDepth = 0.0f, vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)s_pfCb, 0, NULL, &c, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &s_rtv, NULL);
    srv[0] = sceneSrv, srv[1] = c.par[1] > 0.0f ? s_pfSrv[0] : NULL, srv[2] = NULL;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, srv);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_pfPs[3], NULL, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 3, none);
    bindTargets();
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &saved);
    afterPass();
}

/* (the pass kind of RCCARSRE_GPUTIME around it) */
void nrPostFx(void)
{
    int prev = s_pmCur;
    pmSwitch(PM_POST);
    postFx();
    pmSwitch(prev);
}

static void atmoEnvFill(NRATMOENV *e);
/* (native renderer) the material system's detail layers, the soft particles' depth copy, the ruts (2026-12-28) */
#include "nrdepthfx.h"
#include "nrdeform.h"

/* ---- the features' start work on the workers (2026-12-29): each one's make function (its shaders, tables, pictures;
 * the device only, never the immediate context), one job each. The main thread waits for all of them before the
 * first 3D draw and before a feature gets its pass's environment (nrWarmJoin), so a make function never runs twice ---- */
static NJGROUP s_warmJobs;
static NRATMOENV s_warmEnv;

static void warmDetail(void *a) { (void)a; dtlMake(); }
static void warmRut(void *a) { (void)a; rutMake(); }
static void warmMap(void *a) { (void)a; dmMake(); }
static void warmGi(void *a) { (void)a; giMake(); }
static void warmSmoke(void *a) { (void)a; nsmokeWarm(s_dev, s_samples); }
static void warmAtmo(void *a) { (void)a; natmoWarm(&s_warmEnv); }
static void warmRain(void *a) { (void)a; nrainWarm(s_dev); }
static void warmGrass(void *a) { (void)a; nvegWarm(s_dev); }
static void warmWindows(void *a) { (void)a; nwinWarm(s_dev); }
static void warmFur(void *a) { (void)a; nfurWarm(s_dev); }
static void warmDirt(void *a) { (void)a; ndirtWarm(s_dev); }
static void warmLeaves(void *a) { (void)a; castMake(); }

static void fxWarm(void)
{
    if (g_modern.materials && g_modern.detailLayers)
        njobsPush(NJ_HIGH, &s_warmJobs, warmDetail, NULL);
    if (g_modern.materials && g_modern.depthTracks) {
        njobsPush(NJ_HIGH, &s_warmJobs, warmRut, NULL);
        njobsPush(NJ_HIGH, &s_warmJobs, warmMap, NULL);
    }
    if (g_modern.gi && (s_dfDepth || dfDepthMake()))
        njobsPush(NJ_HIGH, &s_warmJobs, warmGi, NULL);
    if (g_modern.depthParticles)
        njobsPush(NJ_HIGH, &s_warmJobs, warmSmoke, NULL);
    if (g_modern.depthClouds || g_modern.volumetrics || g_modern.sky || g_modern.atmosphere) {
        atmoEnvFill(&s_warmEnv);
        njobsPush(NJ_HIGH, &s_warmJobs, warmAtmo, NULL);
    }
    if (g_modern.rain3d || g_modern.snow3d)
        njobsPush(NJ_HIGH, &s_warmJobs, warmRain, NULL);
    if (g_modern.grass && g_modern.materials)
        njobsPush(NJ_HIGH, &s_warmJobs, warmGrass, NULL);
    if (g_modern.fur3d)
        njobsPush(NJ_HIGH, &s_warmJobs, warmFur, NULL);
    if (g_modern.lampLights)
        njobsPush(NJ_HIGH, &s_warmJobs, warmWindows, NULL);
    if (g_modern.depthDirt)
        njobsPush(NJ_HIGH, &s_warmJobs, warmDirt, NULL);
    if (g_modern.foliage)
        njobsPush(NJ_HIGH, &s_warmJobs, warmLeaves, NULL);
    s_warmOpen = 1;
}

void nrWarmJoin(void)
{
    if (!s_warmOpen)
        return;
    s_warmOpen = 0;
    njobsWait(&s_warmJobs);
}

int nrWarmBusy(void)
{
    return s_warmOpen && !njobsDone(&s_warmJobs);
}

/* the modern features' objects made at the start (no first-use hitch): the passes' shaders and targets of the
 * options that are on */
static void fxInit(void)
{
    if (g_modern.pointLights || g_modern.weather)
        pointLightsInit();
    if (s_fxaa && !fxaaInit())
        logErr("native: no FXAA pass (AntiAlias=fxaa off)");
    if (g_modern.waterFx)
        waterInit();
    if (g_modern.ssao)
        ssaoInit();
    if (g_modern.toneMap || g_modern.bloom)
        pfInit();
    dfxInit();                      /* (native renderer, nrdepthfx.h) */
    fxWarm();                       /* (native renderer: the features' start work, on the workers) */
}

static void fxRelease(void)
{
    natmoRelease();               /* (native renderer: DepthClouds / Volumetrics) */
    nrainRelease();               /* (native renderer: Rain3D / CarWater) */
    ngbRelease();
    ngridRelease();               /* (native renderer: DepthGrids) */
    nfurRelease();                /* (native renderer: Fur3D) */
    ndirtRelease();               /* (native renderer: DepthDirt) */
    nsssRelease();                /* (native renderer: Subsurface) */
    nsmokeRelease();              /* (native renderer: DepthParticles) */
    shadowRelease();
    RELEASE(s_shSampler, ID3D11SamplerState);
    RELEASE(s_shRaster, ID3D11RasterizerState);
    RELEASE(s_shDepth, ID3D11DepthStencilState);
    RELEASE(s_shCb, ID3D11Buffer);
    waterRelease();
    ssaoRelease();
    pfRelease();
    RELEASE(s_plCb, ID3D11Buffer);
    RELEASE(s_plDrawCb, ID3D11Buffer);
    s_plReady = s_plOn = 0;
    RELEASE(s_fxaaVs, ID3D11VertexShader);
    RELEASE(s_fxaaPs, ID3D11PixelShader);
    RELEASE(s_fxaaCb, ID3D11Buffer);
    RELEASE(s_fxaaSampler, ID3D11SamplerState);
    dfxRelease();
}

/* ---- the frame dumps (debug aid RCCARSRE_FRAMEDUMP, the emulated path's schedule: every
 * RCCARSRE_FRAMEDUMP_EVERY-th (30) presented frame from RCCARSRE_FRAMEDUMP_START (0) on, up to
 * RCCARSRE_FRAMEDUMP_MAX (40); RCCARSRE_FRAMEDUMP_RACE=1 counts from the race's countdown, nrDumpRebase) ---- */
/* (native renderer, src\native\natmo.c: [Nature] DepthClouds / Volumetrics) what a pass of the atmosphere needs */
void nrAtmoEnv(NRATMOENV *e)
{
    nrWarmJoin();
    atmoEnvFill(e);
}

static void atmoEnvFill(NRATMOENV *e)
{
    memset(e, 0, sizeof(*e));
    e->dev = s_dev;
    e->ctx = s_ctx;
    e->rtv = s_rtv;
    e->dsv = s_dsv;
    e->depth = s_depth;
    e->samples = s_samples;
    e->width = s_width;
    e->height = s_height;
    e->vp[0] = s_vpX, e->vp[1] = s_vpY, e->vp[2] = s_vpW, e->vp[3] = s_vpH;
    e->offTarget = g_d8.offTarget || s_rtv != s_frameRtv;
    e->shadow[0] = s_shSrv;
    e->shadow[1] = s_shsSrv[0];
    e->shadow[2] = s_shsSrv[1];
    e->shadowCmp = s_shSampler;
    e->shadowArrayCmp = s_shArrayCmp;
}

void nrAtmoDone(void)
{
    afterPass();
}

ID3DBlob *nrAtmoCompile(const char *src, size_t len, const char *entry, const char *target)
{
    return compileHlsl(src, len, entry, target);
}

static char s_dumpNext[MAX_PATH];
static int s_dumpRebase;

void nrDumpNextFrame(const char *path)
{
    lstrcpynA(s_dumpNext, path ? path : "", MAX_PATH);
}

void nrDumpRebase(void)
{
    s_dumpRebase = 1;
}

unsigned char *nrCopyBackBuffer(int *w, int *h)
{
    ID3D11Texture2D *back = NULL, *copy = NULL;
    D3D11_TEXTURE2D_DESC td;
    D3D11_MAPPED_SUBRESOURCE m;
    unsigned char *out = NULL;
    int y, x;
    if (!s_swap || FAILED(IDXGISwapChain_GetBuffer(s_swap, 0, &IID_ID3D11Texture2D, (void **)&back)))
        return NULL;
    flush2D();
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
                    unsigned char *d = out + (size_t)y * td.Width * 4;
                    memcpy(d, (const unsigned char *)m.pData + (size_t)y * m.RowPitch, (size_t)td.Width * 4);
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

int nrSaveBackBuffer(const char *path)
{
    BITMAPFILEHEADER fh;
    BITMAPINFOHEADER ih;
    FILE *f;
    unsigned char *px, *row;
    int w = 0, h = 0, y, x, rowBytes;
    px = nrCopyBackBuffer(&w, &h);
    if (!px)
        return 0;
    rowBytes = (w * 3 + 3) & ~3;
    memset(&fh, 0, sizeof(fh));
    memset(&ih, 0, sizeof(ih));
    fh.bfType = 0x4d42;
    fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + (DWORD)rowBytes * (DWORD)h;
    ih.biSize = sizeof(ih);
    ih.biWidth = w;
    ih.biHeight = h;
    ih.biPlanes = 1;
    ih.biBitCount = 24;
    row = (unsigned char *)calloc(1, (size_t)rowBytes);
    f = fopen(path, "wb");
    if (!f || !row) {
        if (f)
            fclose(f);
        free(row);
        free(px);
        return 0;
    }
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&ih, sizeof(ih), 1, f);
    for (y = h - 1; y >= 0; y--) {
        const unsigned char *s = px + (size_t)y * (size_t)w * 4;
        for (x = 0; x < w; x++) {
            row[x * 3] = s[x * 4];
            row[x * 3 + 1] = s[x * 4 + 1];
            row[x * 3 + 2] = s[x * 4 + 2];
        }
        fwrite(row, 1, (size_t)rowBytes, f);
    }
    fclose(f);
    free(row);
    free(px);
    return 1;
}

static void frameDump(void)
{
    static int checked, frame, saved, every = 30, start, max = 40, waitRace;
    static char dir[MAX_PATH];
    char path[MAX_PATH], num[16];
    if (s_dumpNext[0]) {
        nrSaveBackBuffer(s_dumpNext);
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
    if (s_dumpRebase) {
        s_dumpRebase = 0;
        frame = 0;
        saved = 0;
        waitRace = 0;
    }
    if (waitRace)
        return;
    if (!dir[0] || saved >= max || frame++ < start || (frame - 1 - start) % every)
        return;
    _snprintf(path, sizeof(path), "%s\\frame_%04d.bmp", dir, frame - 1);
    path[sizeof(path) - 1] = 0;
    if (nrSaveBackBuffer(path))
        saved++;
}

void nrPresent(void)
{
    int64_t t0 = 0, t1;
    HRESULT hr;
    if (!s_swap)
        return;
    flush2D();
    s_presentN++;
    nrTargetEnd();                  /* (never left open; the frame's views are the swap chain's) */
    pmSwitch(PM_POST);
    finishFrame();
    frameDump();
    devPresent();                   /* (modern: a screenshot asked for, the -dev `screenshot` / Lua rc.screenshot) */
    if (s_gtOn != 0)
        t0 = platCounter();
    hr = IDXGISwapChain_Present(s_swap, s_vsync ? 1 : 0, !s_vsync && s_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        static int logged;
        if (!logged) {
            logged = 1;
            logErr("ERROR: native: the device is lost at Present (0x%08lx), frame %d", (unsigned long)hr, s_presentN);
        }
    }
    if (s_gtOn != 0) {
        t1 = platCounter();
        gtFrameEnd(t0, t1);
    }
}

/* (veg: [Nature] Grass / Foliage, nveg.c; not in the original) the device and the view's dynamic shadow map for
 * the vegetation's own pass, the 2D batch drawn first; nrVegDone after it: everything is bound again */
/* (native renderer, nrain.c) a mesh's buffers; the frame's depth */
int nrMeshBuffers(NRMESH *m, ID3D11Buffer **vb, ID3D11Buffer **ib, unsigned *stride, int *ib32)
{
    if (!m || !m->vb || !m->ib)
        return 0;
    *vb = m->vb, *ib = m->ib, *stride = (unsigned)m->stride, *ib32 = m->ib32;
    return 1;
}

unsigned nrMeshFvf(const NRMESH *m);
unsigned nrMeshFvf(const NRMESH *m)      /* (ndirt.c) its vertices' format */
{
    return m ? m->fvf : 0;
}

ID3D11Texture2D *nrFrameDepth(void)
{
    return s_rtv == s_frameRtv ? s_depth : NULL;
}

ID3D11ShaderResourceView *nrTexView(NRTEX *t);
ID3D11ShaderResourceView *nrTexView(NRTEX *t)       /* (nwin.c) */
{
    return t ? t->srv : NULL;
}

int nrVegEnv(NRVEGENV *e)
{
    if (!s_dev || !s_ctx)
        return 0;
    nrWarmJoin();
    flush2D();
    e->dev = (struct ID3D11Device *)s_dev;
    e->ctx = (struct ID3D11DeviceContext *)s_ctx;
    e->shadow = s_shArrayCmp ? (struct ID3D11ShaderResourceView *)s_shSrv : NULL;
    e->shadowFol = s_shfDrawn ? (struct ID3D11ShaderResourceView *)s_shfSrv : NULL;
    e->samples = s_samples;
    return 1;
}

void nrVegDone(void)
{
    afterPass();
}
