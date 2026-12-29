/* the native renderer (RC_NATIVE_RENDER), [Surfaces] DepthDirt (0 by default): the dirt on the cars with a thickness and a relief.
 * New code, not in the original game.
 *
 * The original's dirt (research\reimpl\car_effects.md section 6) is a level, 0 .. 3000, that the rear wheels' dust raises
 * (0x52e490) and water washes off, and a pass that blends two flat pictures over a player's body (0x508060). The level,
 * its gain and its washing stay the original's (sfxmath.c dustDirtGain / dustDirtWash); this file replaces the pass:
 *  - The drawn model once more over itself, alpha-blended, with a shader of its own (ndirthlsl.h). Every car and every LOD
 *    model of it, wheels too; not the glass (a thin film only) nor what shines at night.
 *  - Where the dirt lies: a value for every point of the car from its place (low first), the wheel arches, the lines each
 *    wheel throws behind itself, the recesses and the game's own dirt picture. The level is the threshold it is held
 *    against, so the dirt grows upwards and out of the recesses. The recesses come from a small volume of the body's shape
 *    (fieldMake: the car's faces in 5 mm cells, blurred with two widths), made once a model.
 *  - What it is: a film of dust, then a layer with an uneven edge and clods from a noise volume (clodMake), their slope in
 *    the light. The paint's gloss is covered with it: dirt has none.
 *  - Its colour: the mean colour of the ground's own pictures under the wheel each time the level rises (nsmokeGroundMean),
 *    one for all of the dirt by weight and one for the last of it, which shows low on the car.
 *  - Water: a wheel in water or rain makes it wet (darker, glossy) and takes it off in runs, the recesses last. The rain
 *    does not lower the original's level (nor did it: the PC game has no rain); how much is rinsed is kept here.
 * An opponent's level: the original raises it only while a camera is within 12 m of its wheel, and never shows it. What is
 * missing over the rest of the way is added here (lvlAway), at the rate a player's car gains on the same kind of ground.
 * In the Snow weather the original's pass runs with the white pictures (nsnow.c).
 *
 * Test aids: RCCARSRE_DIRTLEVEL=<0 .. 3000> every car's level; RCCARSRE_DIRTGROUND="<r> <g> <b> <mud 0 .. 1>" its
 * ground; RCCARSRE_DIRTWET="<wet 0 .. 1> <rinsed 0 .. 1>"; RCCARSRE_DIRTLOG=1 the gain, the CPU time;
 * RCCARSRE_DIRTSHED=<0..1>: what the tyres have thrown off; RCCARSRE_DIRTBLINK=<n>: every second 360 frames without it, the others with it n times over
 * itself (for the GPU time of the frame, RCCARSRE_GPUTIME). A negative n: n times over in every frame. */
#ifdef RC_NATIVE_RENDER
#define COBJMACROS
#include <d3d11.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "plat.h"
#include "modern.h"
#include "drv.h"
#include "rend.h"
#include "r3dscene.h"
#include "r3dobj.h"
#include "collide.h"
#include "carphys.h"
#include "carsfx.h"
#include "material.h"
#include "weather.h"
#include "snow.h"
#include "nr.h"
#include "nrfx.h"
#include "natmo.h"
#include "nveg.h"
#include "nsmoke.h"
#include "ndirt.h"
#include "ndirthlsl.h"

#define RELEASE(p, T) do { if (p) { T##_Release(p); (p) = NULL; } } while (0)
#define CARS 16
#define FIELDS 24
#define CLOD_N 64                   /* the clods' volume: texels a side */
#define CL_SLOPE 9.0f               /* its steepest stored slope (heights a tile; ndirthlsl.h) */
#define CELLS 100                   /* a shape volume's cells along the longest side of the car */
#define PADC 9                      /* ... and round it */
#define DIRT_FAR 40.0f
#define RISE 38.0f                   /* the drawn level a second while the car drives: full after 80 seconds at least */
#define AWAY_RATE 12.0f             /* the level a metre: a player's car on sand gained 55 a second at 4.2 m/s and 98 at
                                     * 8.1 (both rear wheels, RCCARSRE_DIRTLOG, beach_1) */

ID3D11ShaderResourceView *nrTexView(NRTEX *t);              /* nrd3d11.c */
unsigned nrMeshFvf(const NRMESH *m);
int drvObjEntry(const R3DOBJ *o, int i, struct NRMESH **m, int *first, int *count, TEXTURE **tex);  /* ndrv3d.c */
int nrMeshBuffers(NRMESH *m, ID3D11Buffer **vb, ID3D11Buffer **ib, unsigned *stride, int *ib32);
void nvegTimerBegin(void *timer, ID3D11Device *dev, ID3D11DeviceContext *ctx);
void nvegTimerEnd(void *timer, ID3D11DeviceContext *ctx, int items);
int drvGetFog(void);
void mtxMul(const float *a, const float *b, float *out);     /* 0x40c7f0 (src\math\mtx.c) */
int matGlob(const char *pat, const char *s);                 /* material.c */

typedef struct DFIELD {             /* a model's shape and wheels, in the car's own space (m) */
    char name[0x20];
    int nFaces;
    float lo[3], size[3], reach[2];
    float span[4];                  /* lowest, highest y; rear, front z */
    float wh[ND_WHEELS][4];
    int nWheel;
    ID3D11Texture3D *tex;
    ID3D11ShaderResourceView *srv;
} DFIELD;

typedef struct DCAR {
    const CARPHYS *car;
    const R3DINST *inst;
    float level;                    /* the original's level at the last frame */
    float away;                     /* what an opponent gained out of every camera's sight */
    float awayDue;
    float col[3], last[3], mud, lastMud;
    float shed;                     /* 0 .. 1: how much the rolling tyres have thrown off (fast when they roll, back slowly) */
    float wet, rinsed;
    float shown, raw;               /* what is drawn follows the level slowly (RISE); the level at the last frame */
    int has;                        /* a ground was collected */
    int player;
    DFIELD *field;
    const TEXTURE *paint;
    TEXTURE *skin[2], *art[2];
    float glass[2][8][4];
    int nGlass[2];
} DCAR;

typedef struct DOBJ { float world[16], rest[16], a[4], b[4], ax[4]; } DOBJ;
typedef struct CBDIRT {             /* ndirthlsl.h CbDirt (b13) */
    float view[16], proj[16], eye[4], lo[4], inv[4], lvl[4], colA[4], colB[4], span[4], wh[ND_WHEELS][4];
    float sun[4], light[4], fogC[4], fogP[4], viewZ[4], shP[4], casc[4][4], cascB[4][4], shVP[16], glassN[4], glass[16][4];
    DOBJ ob[ND_OBJS];
} CBDIRT;

typedef struct DDRAW {              /* a draw of the car being collected */
    ID3D11Buffer *vb, *ib;
    unsigned stride, fvf, ob;
    int ib32, first, count;
    ID3D11ShaderResourceView *base, *art, *em;
} DDRAW;

static ID3D11Device *s_dev;
static int s_state;                 /* 0 not made, 1 ready, -1 failed */
static ID3D11VertexShader *s_vs;
static ID3D11PixelShader *s_ps;
static ID3D10Blob *s_vsCode;
static ID3D11Buffer *s_cb, *s_ids;
static ID3D11BlendState *s_blend;
static ID3D11DepthStencilState *s_depth;
static ID3D11RasterizerState *s_raster[2][2];   /* culled or not; mirrored */
static ID3D11SamplerState *s_wrap, *s_clamp, *s_cmp;
static ID3D11Texture3D *s_clod;
static ID3D11ShaderResourceView *s_clodV;
static struct { unsigned fvf; ID3D11InputLayout *il; } s_layout[12];
static int s_nLayout;
static DFIELD s_field[FIELDS];
static int s_nField;
static DCAR s_car[CARS];
static CBDIRT s_c;
static DDRAW s_draw[256];
static int s_nDraw, s_nOb;
static float s_toCar[16];
static float s_forceLvl = -2.0f, s_forceCol[4], s_forceWet[2];
static int s_view;                  /* RCCARSRE_DIRTVIEW=1: the cover (red) beside a pattern fixed to each part (green), for measuring */
static float s_forceShed = -1.0f;   /* RCCARSRE_DIRTSHED */
static int s_forceGround, s_forceWetOn, s_log, s_blink;

static struct { char pat[64]; float r[8][4]; int n; } *s_mod;
static int s_nMod, s_capMod, s_modGen;

/* the game's own skins: their windows and painted lamps (u0 v0 u1 v1, read off the pictures) */
static const struct { const char *pat; float r[8][4]; int n; } s_own[] = {
    {"car_askin1*", {{0.36f, 0.115f, 0.535f, 0.39f}, {0.11f, 0.155f, 0.165f, 0.22f}, {0.11f, 0.29f, 0.165f, 0.36f},
                     {0.935f, 0.14f, 0.972f, 0.17f}, {0.935f, 0.33f, 0.972f, 0.365f}}, 5},
    {"car_askin2*", {{0.19f, 0.465f, 0.76f, 0.58f}}, 1},
    {"car_bskin2*", {{0.14f, 0.43f, 0.73f, 0.56f}, {0.68f, 0.025f, 0.88f, 0.155f}}, 2},
    {"car_askin3*", {{0.335f, 0.17f, 0.47f, 0.24f}, {0.52f, 0.17f, 0.645f, 0.24f}, {0.335f, 0.615f, 0.465f, 0.685f},
                     {0.52f, 0.615f, 0.65f, 0.685f}}, 4},
    {"car_bskin3*", {{0.04f, 0.035f, 0.45f, 0.115f}, {0.135f, 0.20f, 0.365f, 0.27f}, {0.54f, 0.055f, 0.595f, 0.115f},
                     {0.90f, 0.055f, 0.955f, 0.12f}, {0.60f, 0.195f, 0.655f, 0.255f}, {0.84f, 0.195f, 0.90f, 0.255f},
                     {0.515f, 0.21f, 0.56f, 0.255f}, {0.12f, 0.65f, 0.285f, 0.815f}}, 8},
};

static float clampf(float x, float a, float b)
{
    return x < a ? a : x > b ? b : x;
}

static float dot3(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static int ciHas(const char *s, const char *what)
{
    size_t n = strlen(what);
    for (; *s; s++)
        if (!_strnicmp(s, what, n))
            return 1;
    return 0;
}

/* ---- materials.ini: dirtGlass = u0 v0 u1 v1 (repeatable, 8 a texture) ---- */

void ndirtKeysReset(void)
{
    int i;
    s_nMod = 0, s_modGen++;
    for (i = 0; i < CARS; i++)
        s_car[i].paint = NULL;
}

int ndirtKey(const char *mod, const char *pat, const char *key, const char *val)
{
    float r[4];
    int k;
    if (_stricmp(key, "dirtGlass"))
        return 0;
    if (sscanf(val, "%f %f %f %f", &r[0], &r[1], &r[2], &r[3]) != 4) {
        logMsg("materials: %s: [%s] dirtGlass=%s: four numbers 0 .. 1 (u0 v0 u1 v1)", mod, pat, val);
        return 1;
    }
    if (!s_nMod || strcmp(s_mod[s_nMod - 1].pat, pat)) {
        if (s_nMod == s_capMod) {
            int cap = s_capMod ? s_capMod * 2 : 16;
            void *q = realloc(s_mod, (size_t)cap * sizeof(*s_mod));
            if (!q)
                return 1;
            s_mod = q, s_capMod = cap;
        }
        memset(&s_mod[s_nMod], 0, sizeof(*s_mod));
        strncpy(s_mod[s_nMod++].pat, pat, sizeof(s_mod->pat) - 1);
    }
    if (s_mod[s_nMod - 1].n == 8) {
        logMsg("materials: %s: [%s] dirtGlass: at most 8", mod, pat);
        return 1;
    }
    for (k = 0; k < 4; k++)
        s_mod[s_nMod - 1].r[s_mod[s_nMod - 1].n][k] = r[k];
    s_mod[s_nMod - 1].n++;
    return 1;
}

static int glassOf(const TEXTURE *t, float (*out)[4])
{
    int i;
    if (!t)
        return 0;
    for (i = 0; i < s_nMod; i++)
        if (matGlob(s_mod[i].pat, t->name)) {
            memcpy(out, s_mod[i].r, sizeof(s_mod[i].r));
            return s_mod[i].n;
        }
    for (i = 0; i < (int)(sizeof(s_own) / sizeof(s_own[0])); i++)
        if (matGlob(s_own[i].pat, t->name)) {
            memcpy(out, s_own[i].r, sizeof(s_own[i].r));
            return s_own[i].n;
        }
    return 0;
}

/* ---- the clods' volume: lumps of two sizes and grains, tiling; the slope in rgb, the height in a ---- */

static unsigned ihash(int x, int y, int z, int n, unsigned s)
{
    unsigned h = (unsigned)((x % n + n) % n) * 73856093u ^ (unsigned)((y % n + n) % n) * 19349663u ^
                 (unsigned)((z % n + n) % n) * 83492791u ^ s * 2654435761u;
    h ^= h >> 15, h *= 2246822519u, h ^= h >> 13, h *= 3266489917u, h ^= h >> 16;
    return h;
}

/* the highest of the balls near p (cells n a tile), 0 .. 1 */
static float lumps(const float *p, int n, unsigned seed)
{
    int c[3], x, y, z, k;
    float q[3], best = 0.0f;
    for (k = 0; k < 3; k++)
        q[k] = p[k] * (float)n, c[k] = (int)floorf(q[k]);
    for (z = -1; z <= 1; z++)
        for (y = -1; y <= 1; y++)
            for (x = -1; x <= 1; x++) {
                unsigned h = ihash(c[0] + x, c[1] + y, c[2] + z, n, seed);
                float d[3], r = 0.45f + 0.45f * (float)(h >> 24) / 255.0f, l;
                d[0] = (float)(c[0] + x) + (float)(h & 0xff) / 255.0f - q[0];
                d[1] = (float)(c[1] + y) + (float)(h >> 8 & 0xff) / 255.0f - q[1];
                d[2] = (float)(c[2] + z) + (float)(h >> 16 & 0xff) / 255.0f - q[2];
                l = 1.0f - dot3(d, d) / (r * r);
                if (l > 0.0f) {
                    l = sqrtf(l) * (0.55f + 0.5f * r);
                    best = l > best ? l : best;
                }
            }
    return best;
}

static float smoothN(const float *p, int n, unsigned seed)
{
    int c[3], k, i;
    float f[3], v = 0.0f;
    for (k = 0; k < 3; k++) {
        float q = p[k] * (float)n;
        c[k] = (int)floorf(q), f[k] = q - (float)c[k];
        f[k] = f[k] * f[k] * (3.0f - 2.0f * f[k]);
    }
    for (i = 0; i < 8; i++)
        v += (float)(ihash(c[0] + (i & 1), c[1] + (i >> 1 & 1), c[2] + (i >> 2), n, seed) & 0xffff) / 65535.0f *
             (i & 1 ? f[0] : 1.0f - f[0]) * (i & 2 ? f[1] : 1.0f - f[1]) * (i & 4 ? f[2] : 1.0f - f[2]);
    return v;
}

static int clodMake(ID3D11Device *dev)
{
    enum { N = CLOD_N };
    float *h = (float *)malloc(sizeof(float) * N * N * N);
    unsigned char *px[8] = {0};
    D3D11_TEXTURE3D_DESC td;
    D3D11_SUBRESOURCE_DATA sd[8];
    int x, y, z, i, m, k, ok = h != NULL;
    double mean = 0.0;
    for (i = 0; ok && i < N * N * N; i++) {
        float p[3];
        p[0] = ((float)(i % N) + 0.5f) / N, p[1] = ((float)(i / N % N) + 0.5f) / N, p[2] = ((float)(i / N / N) + 0.5f) / N;
        h[i] = 0.50f * lumps(p, 6, 1u) + 0.24f * lumps(p, 13, 2u) + 0.30f * smoothN(p, 4, 3u) + 0.10f * smoothN(p, 21, 4u);
        mean += h[i];
    }
    mean = ok ? mean / (N * N * N) : 0.0;
    for (m = 0; ok && (N >> m) > 0; m++) {
        int n = N >> m;
        if (!(px[m] = (unsigned char *)malloc((size_t)n * n * n * 4))) {
            ok = 0;
            break;
        }
        for (z = 0; z < n; z++)
            for (y = 0; y < n; y++)
                for (x = 0; x < n; x++) {
                    unsigned char *o = px[m] + ((z * n + y) * n + x) * 4;
                    if (!m) {
#define H(a, b, c) h[(((c) & (N - 1)) * N + ((b) & (N - 1))) * N + ((a) & (N - 1))]
                        float g[3];
                        g[0] = (H(x + 1, y, z) - H(x - 1, y, z)) * (N * 0.5f / CL_SLOPE);
                        g[1] = (H(x, y + 1, z) - H(x, y - 1, z)) * (N * 0.5f / CL_SLOPE);
                        g[2] = (H(x, y, z + 1) - H(x, y, z - 1)) * (N * 0.5f / CL_SLOPE);
                        for (k = 0; k < 3; k++)
                            o[k] = (unsigned char)(clampf(g[k] * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
                        o[3] = (unsigned char)(clampf(H(x, y, z) - (float)mean + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
#undef H
                    } else
                        for (k = 0; k < 4; k++) {
                            int s = 0, j;
                            for (j = 0; j < 8; j++)
                                s += px[m - 1][(((z * 2 + (j >> 2)) * n * 2 + y * 2 + (j >> 1 & 1)) * n * 2 + x * 2 + (j & 1)) * 4 + k];
                            o[k] = (unsigned char)((s + 4) / 8);
                        }
                }
        memset(&sd[m], 0, sizeof(sd[m]));
        sd[m].pSysMem = px[m], sd[m].SysMemPitch = (UINT)n * 4, sd[m].SysMemSlicePitch = (UINT)(n * n) * 4;
    }
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = td.Depth = N;
    td.MipLevels = (UINT)m;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    ok = ok && SUCCEEDED(ID3D11Device_CreateTexture3D(dev, &td, sd, &s_clod)) &&
         SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)s_clod, NULL, &s_clodV));
    for (m = 0; m < 8; m++)
        free(px[m]);
    free(h);
    return ok;
}

/* ---- the Direct3D objects ---- */

static ID3D10Blob *compile(const char *entry, const char *target)
{
    ID3D10Blob *b = nrAtmoCompile(s_dirtHlsl, sizeof(s_dirtHlsl) - 1, entry, target);
    if (!b)
        logErr("DepthDirt: the shader %s does not compile", entry);
    return b;
}

static int d3dMake(ID3D11Device *dev)
{
    ID3D10Blob *p = NULL;
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA sd;
    D3D11_BLEND_DESC bl;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_SAMPLER_DESC sm;
    unsigned ids[ND_OBJS];
    int i, ok;
    if (s_dev == dev && s_state)
        return s_state > 0;
    ndirtRelease();
    s_dev = dev;
    s_state = -1;
    ok = (s_vsCode = compile("vsDirt", "vs_5_0")) != NULL && (p = compile("psDirt", "ps_5_0")) != NULL &&
         SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(s_vsCode),
                                                   ID3D10Blob_GetBufferSize(s_vsCode), NULL, &s_vs)) &&
         SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(p), ID3D10Blob_GetBufferSize(p), NULL,
                                                  &s_ps));
    RELEASE(p, ID3D10Blob);
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = (UINT)((sizeof(CBDIRT) + 15) & ~15u);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ok = ok && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &s_cb));
    for (i = 0; i < ND_OBJS; i++)
        ids[i] = (unsigned)i;
    memset(&bd, 0, sizeof(bd));
    memset(&sd, 0, sizeof(sd));
    bd.ByteWidth = sizeof(ids);     /* (an instance's number: which ob[] a draw has, without a constant of its own) */
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    sd.pSysMem = ids;
    ok = ok && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, &sd, &s_ids));
    memset(&bl, 0, sizeof(bl));
    bl.RenderTarget[0].RenderTargetWriteMask = 7;       /* (SSAO keeps its weights in alpha) */
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    ok = ok && SUCCEEDED(ID3D11Device_CreateBlendState(dev, &bl, &s_blend));
    memset(&dd, 0, sizeof(dd));
    dd.DepthEnable = TRUE;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    ok = ok && SUCCEEDED(ID3D11Device_CreateDepthStencilState(dev, &dd, &s_depth));
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    rd.DepthBias = -16;
    rd.SlopeScaledDepthBias = -0.25f;
    for (i = 0; i < 4; i++) {       /* (as nrd3d11.c rasterState: the game's culled faces are the clockwise ones) */
        rd.CullMode = i & 1 ? D3D11_CULL_FRONT : D3D11_CULL_NONE;
        rd.FrontCounterClockwise = i >> 1;
        ok = ok && SUCCEEDED(ID3D11Device_CreateRasterizerState(dev, &rd, &s_raster[i & 1][i >> 1]));
    }
    memset(&sm, 0, sizeof(sm));
    sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sm.MaxLOD = D3D11_FLOAT32_MAX;
    sm.ComparisonFunc = D3D11_COMPARISON_NEVER;
    ok = ok && SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sm, &s_wrap));
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ok = ok && SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sm, &s_clamp));
    sm.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sm.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    ok = ok && SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sm, &s_cmp));
    ok = ok && clodMake(dev);
    if (!ok) {
        logErr("DepthDirt: the Direct3D 11 objects could not be made: the original's dirt pass is drawn");
        ndirtRelease();
        s_dev = dev;
        s_state = -1;
        return 0;
    }
    s_state = 1;
    return 1;
}

void ndirtWarm(ID3D11Device *dev)
{
    d3dMake(dev);
}

void ndirtRelease(void)
{
    int i;
    RELEASE(s_vs, ID3D11VertexShader);
    RELEASE(s_ps, ID3D11PixelShader);
    RELEASE(s_vsCode, ID3D10Blob);
    RELEASE(s_cb, ID3D11Buffer);
    RELEASE(s_ids, ID3D11Buffer);
    RELEASE(s_blend, ID3D11BlendState);
    RELEASE(s_depth, ID3D11DepthStencilState);
    for (i = 0; i < 4; i++)
        RELEASE(s_raster[i & 1][i >> 1], ID3D11RasterizerState);
    RELEASE(s_wrap, ID3D11SamplerState);
    RELEASE(s_clamp, ID3D11SamplerState);
    RELEASE(s_cmp, ID3D11SamplerState);
    RELEASE(s_clodV, ID3D11ShaderResourceView);
    RELEASE(s_clod, ID3D11Texture3D);
    for (i = 0; i < s_nLayout; i++)
        RELEASE(s_layout[i].il, ID3D11InputLayout);
    s_nLayout = 0;
    for (i = 0; i < s_nField; i++) {
        RELEASE(s_field[i].srv, ID3D11ShaderResourceView);
        RELEASE(s_field[i].tex, ID3D11Texture3D);
    }
    s_nField = 0;
    for (i = 0; i < CARS; i++)
        s_car[i].field = NULL;
    s_dev = NULL;
    s_state = 0;
}

/* the input layout of an FVF: the place, the normal, the first picture's coordinates (what it lacks: the place again) */
static ID3D11InputLayout *layoutOf(unsigned fvf)
{
    D3D11_INPUT_ELEMENT_DESC el[4] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"OBJ", 0, DXGI_FORMAT_R32_UINT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
    unsigned off = 12;
    int i;
    for (i = 0; i < s_nLayout; i++)
        if (s_layout[i].fvf == fvf)
            return s_layout[i].il;
    if (s_nLayout == (int)(sizeof(s_layout) / sizeof(s_layout[0])))
        return NULL;
    if (fvf & 0x10)
        el[1].AlignedByteOffset = off, off += 12;
    if (fvf & 0x40)
        off += 4;
    if (fvf & 0x80)
        off += 4;
    if (fvf >> 8 & 0xf)
        el[2].AlignedByteOffset = off;
    s_layout[i].fvf = fvf;
    if (FAILED(ID3D11Device_CreateInputLayout(s_dev, el, 4, ID3D10Blob_GetBufferPointer(s_vsCode),
                                              ID3D10Blob_GetBufferSize(s_vsCode), &s_layout[i].il)))
        s_layout[i].il = NULL;
    s_nLayout++;
    return s_layout[i].il;
}

/* ---- the parts of a car ---- */

enum { PART_BODY, PART_WHEEL, PART_GLASS, PART_NONE };

/* by the names the game's cars and the mods' give their meshes; kept by address and name (many compares) */
static int s_miss, s_visit;            /* (RCCARSRE_DIRTLOG: names read again, objects passed) */
static int partOf(const R3DOBJ *o)
{
    static struct { const R3DOBJ *o; char name[24]; signed char part; } memo[8192];
    unsigned h = (unsigned)(((size_t)o >> 4) * 2654435761u) >> 19;
    int part, i;
    s_visit++;
    for (i = 0; i < 4 && memo[h].o && memo[h].o != o; i++)
        h = (h + 1) & 8191;
    if (memo[h].o == o && !strncmp(memo[h].name, o->name, sizeof(memo[h].name)))
        return memo[h].part;
    s_miss++;
    if (ciHas(o->name, "ANTENNA") || ciHas(o->name, "_shd") || ciHas(o->name, "shadow"))
        part = PART_NONE;
    else if (!_strnicmp(o->name, "WHEEL_", 6))
        part = PART_WHEEL;
    else if (ciHas(o->name, "glass") || ciHas(o->name, "steklo") || !_strnicmp(o->name, "FAR", 3) || ciHas(o->name, "LAMP"))
        part = PART_GLASS;
    else
        part = PART_BODY;
    memo[h].o = o, memo[h].part = (signed char)part;
    strncpy(memo[h].name, o->name, sizeof(memo[h].name));
    return part;
}

/* 1: a texture named as glass; 2: a mod's section gives its glass (dirtGlass); kept the same way */
static int texGlass(const TEXTURE *t)
{
    static struct { const TEXTURE *t; char name[24]; int glass, gen; } memo[256];
    unsigned h = (unsigned)(((size_t)t >> 4) * 2654435761u) >> 24;
    if (!t)
        return 0;
    if (memo[h].t != t || memo[h].gen != s_modGen || strncmp(memo[h].name, t->name, sizeof(memo[h].name))) {
        int i;
        memo[h].t = t, memo[h].gen = s_modGen, memo[h].glass = ciHas(t->name, "glass") != 0;
        for (i = 0; i < s_nMod; i++)
            if (matGlob(s_mod[i].pat, t->name)) {
                memo[h].glass |= 2;
                break;
            }
        strncpy(memo[h].name, t->name, sizeof(memo[h].name));
    }
    return memo[h].glass;
}

/* ---- a model's shape ---- */

typedef struct GATHER {
    const float *m;                 /* the instance's matrix */
    float (*t)[3][3];
    int n, cap;
    DFIELD *f;
} GATHER;

/* where each part of a car stands in the car's space at rest: taken at the car's creation (racers.c, before a spring
 * has moved), so every model of a car (LODs) has the same. The dirt's place is looked up there, from the part's own
 * points: the axles, arms, springs, steering and wheels move in the car's space, and it goes with them. */
static struct REST { const R3DOBJ *o; char name[16]; float m[16]; } s_rest[8192];

static const float *restOf(const R3DOBJ *o, const float *carM, int again)
{
    unsigned h = (unsigned)(((size_t)o >> 4) * 2654435761u) >> 19;
    float inv[16];
    int i;
    for (i = 0; i < 16 && s_rest[h].o && s_rest[h].o != o; i++)
        h = (h + 1) & 8191;
    if (!again && s_rest[h].o == o && !strncmp(s_rest[h].name, o->name, sizeof(s_rest[h].name)))
        return s_rest[h].m;
    s_rest[h].o = o;                /* (one not seen at the creation: as it stands now) */
    strncpy(s_rest[h].name, o->name, sizeof(s_rest[h].name));
    mtxInverse(carM, inv);
    if (o->flags & 0x10)            /* (its points are the world's already) */
        memcpy(s_rest[h].m, inv, sizeof(inv));
    else
        mtxMul(o->world, inv, s_rest[h].m);
    return s_rest[h].m;
}

static void restTree(const R3DOBJ *o, const float *carM, int depth)
{
    const R3DOBJ *first, *c;
    if (!o || depth > 32)
        return;
    restOf(o, carM, 1);
    if (!(first = o->child))
        return;
    c = first;
    do {
        restTree(c, carM, depth + 1);
        c = c->next;
    } while (c && c != first);
}

void ndirtRest(const R3DINST *inst)
{
    if (g_modern.depthDirt && inst && inst->root)
        restTree(inst->root, inst->matrix, 0);
}

static void objPoint(const float *m, const R3DOBJ *o, int v, float *w)
{
    const float *p = o->verts[v];
    int k;
    for (k = 0; k < 3; k++)
        w[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
}

static void gather(GATHER *g, const R3DOBJ *o, int depth, int wheel)
{
    const R3DOBJ *first, *c;
    int i, j, k;
    if (!o || depth > 32 || (o->flags & 6))
        return;
    wheel |= partOf(o) == PART_WHEEL;
    if (o->faces && o->verts && o->nVerts > 2 && !(o->flags & 8) && partOf(o) != PART_NONE) {
        if (wheel) {                /* (a wheel is a tyre, a rim .. below one node or several: those on one axle's end are one) */
            float a[3] = {1e30f, 1e30f, 1e30f}, b[3] = {-1e30f, -1e30f, -1e30f}, p[3], mid[3], r;
            for (i = 0; i < o->nVerts; i++) {
                objPoint(restOf(o, g->m, 0), o, i, p);
                for (k = 0; k < 3; k++)
                    a[k] = min(a[k], p[k]), b[k] = max(b[k], p[k]);
            }
            for (k = 0; k < 3; k++)
                mid[k] = (a[k] + b[k]) * 0.5f;
            r = max(b[1] - a[1], b[2] - a[2]) * 0.5f;
            for (i = 0; i < g->f->nWheel; i++) {
                float *h = g->f->wh[i];
                if (fabsf(h[2] - mid[2]) < h[3] * 0.5f && fabsf(h[1] - mid[1]) < h[3] * 0.5f && fabsf(h[0] - mid[0]) < h[3]) {
                    if (r > h[3])
                        memcpy(h, mid, 12), h[3] = r;
                    break;
                }
            }
            if (i == g->f->nWheel && i < ND_WHEELS && r > 0.01f)
                memcpy(g->f->wh[i], mid, 12), g->f->wh[i][3] = r, g->f->nWheel++;
        } else
            for (i = 0; i < o->nFaces; i++) {
                const R3DFACE *f = &o->faces[i];
                for (j = 1; f->idx && j + 1 < f->n; j++) {
                    int ci[3];
                    ci[0] = f->idx[0], ci[1] = f->idx[j], ci[2] = f->idx[j + 1];
                    if (g->n == g->cap) {
                        int cap = g->cap ? g->cap * 2 : 4096;
                        void *q = realloc(g->t, (size_t)cap * sizeof(*g->t));
                        if (!q)
                            return;
                        g->t = q, g->cap = cap;
                    }
                    for (k = 0; k < 3; k++) {
                        objPoint(restOf(o, g->m, 0), o, ci[k], g->t[g->n][k]);
                    }
                    g->n++;
                }
            }
    }
    if (!(first = o->child))
        return;
    c = first;
    do {
        gather(g, c, depth + 1, wheel);
        c = c->next;
    } while (c && c != first);
}

/* a running mean of 2 r + 1 cells along one axis */
static void blur1(float *v, const int *dim, int axis, int r, float *line)
{
    int step = axis == 0 ? 1 : axis == 1 ? dim[0] : dim[0] * dim[1], n = dim[axis], a, b, i;
    int na = axis == 0 ? dim[1] : dim[0], nb = axis == 2 ? dim[1] : dim[2];
    for (b = 0; b < nb; b++)
        for (a = 0; a < na; a++) {
            float *p = v + (axis == 0 ? (b * dim[1] + a) * dim[0] : axis == 1 ? b * dim[0] * dim[1] + a : b * dim[0] + a), s = 0.0f;
            for (i = 0; i < n; i++)
                line[i] = p[i * step];
            for (i = 0; i <= r && i < n; i++)
                s += line[i];
            for (i = 0; i < n; i++) {
                p[i * step] = s / (float)(2 * r + 1);
                s += (i + r + 1 < n ? line[i + r + 1] : 0.0f) - (i - r >= 0 ? line[i - r] : 0.0f);
            }
        }
}

/* the drawn body's faces in cells, blurred twice: x what stands within about 1 cm of a point, y within 3 cm; both so that
 * 0.5 is what a plain face has over itself (the mean of what the car's own faces have) */
static int fieldMake(DFIELD *f, const R3DINST *inst)
{
    static const int rad[2] = {2, 6};
    GATHER g = {0};
    float cell, *v[2] = {0}, *line = NULL;
    unsigned char *px = NULL;
    D3D11_TEXTURE3D_DESC td;
    D3D11_SUBRESOURCE_DATA sd;
    int dim[3], n, i, j, k, c, ok;
    long long t0 = platCounter();
    memset(f, 0, sizeof(*f));
    strncpy(f->name, inst->name, sizeof(f->name) - 1);
    g.m = inst->matrix, g.f = f;
    gather(&g, inst->root, 0, 0);
    f->nFaces = g.n;
    f->lo[0] = f->lo[1] = f->lo[2] = 1e30f;
    f->size[0] = f->size[1] = f->size[2] = -1e30f;
    for (i = 0; i < g.n * 3; i++)
        for (k = 0; k < 3; k++) {
            float x = g.t[i / 3][i % 3][k];
            f->lo[k] = min(f->lo[k], x), f->size[k] = max(f->size[k], x);
        }
    if (g.n < 4) {
        free(g.t);
        return 0;
    }
    f->span[0] = f->lo[1], f->span[1] = f->size[1], f->span[2] = f->lo[2], f->span[3] = f->size[2];
    for (i = 0; i < f->nWheel; i++)     /* (the dirt starts at the wheels' lower half where the body has nothing lower) */
        f->span[0] = min(f->span[0], f->wh[i][1] - 0.3f * f->wh[i][3]);
    cell = max(f->size[0] - f->lo[0], max(f->size[1] - f->lo[1], f->size[2] - f->lo[2])) / CELLS;
    for (k = 0; k < 3; k++) {
        dim[k] = (int)((f->size[k] - f->lo[k]) / cell) + 1 + 2 * PADC;
        f->lo[k] -= PADC * cell;
        f->size[k] = (float)dim[k] * cell;
    }
    f->reach[0] = 2.2f * cell, f->reach[1] = 5.5f * cell;
    n = dim[0] * dim[1] * dim[2];
    v[0] = (float *)calloc((size_t)n, sizeof(float)), v[1] = (float *)malloc((size_t)n * sizeof(float));
    px = (unsigned char *)malloc((size_t)n * 2), line = (float *)malloc((CELLS + 2 * PADC + 2) * sizeof(float));
    ok = v[0] && v[1] && px && line;
    for (i = 0; ok && i < g.n; i++) {
        const float (*t)[3] = (const float (*)[3])g.t[i];
        float a[3], b[3], la, lb;
        int na, nb, x, y;
        for (k = 0; k < 3; k++)
            a[k] = t[1][k] - t[0][k], b[k] = t[2][k] - t[0][k];
        la = sqrtf(dot3(a, a)), lb = sqrtf(dot3(b, b));
        na = (int)(la / cell * 1.6f) + 1, nb = (int)(lb / cell * 1.6f) + 1;
        for (y = 0; y <= nb; y++)
            for (x = 0; x <= na; x++) {
                float s = (float)x / (float)na, u = (float)y / (float)nb;
                int q[3];
                if (s + u > 1.0f)
                    s = 1.0f - s, u = 1.0f - u;
                for (k = 0; k < 3; k++)
                    q[k] = (int)((t[0][k] + a[k] * s + b[k] * u - f->lo[k]) / cell);
                if (q[0] >= 0 && q[1] >= 0 && q[2] >= 0 && q[0] < dim[0] && q[1] < dim[1] && q[2] < dim[2])
                    v[0][(q[2] * dim[1] + q[1]) * dim[0] + q[0]] = 1.0f;
            }
    }
    if (ok)
        memcpy(v[1], v[0], (size_t)n * sizeof(float));
    for (c = 0; ok && c < 2; c++) {
        double sum = 0.0;
        int cnt = 0;
        for (j = 0; j < 2; j++)
            for (k = 0; k < 3; k++)
                blur1(v[c], dim, k, rad[c], line);
        for (i = 0; i < g.n; i++) {     /* over the middle of every face, on the side with less */
            const float (*t)[3] = (const float (*)[3])g.t[i];
            float a[3], b[3], nn[3], l, w[2];
            for (k = 0; k < 3; k++)
                a[k] = t[1][k] - t[0][k], b[k] = t[2][k] - t[0][k];
            nn[0] = a[1] * b[2] - a[2] * b[1], nn[1] = a[2] * b[0] - a[0] * b[2], nn[2] = a[0] * b[1] - a[1] * b[0];
            if ((l = sqrtf(dot3(nn, nn))) < 1e-9f)
                continue;
            for (j = 0; j < 2; j++) {
                int q[3];
                for (k = 0; k < 3; k++) {
                    q[k] = (int)(((t[0][k] + t[1][k] + t[2][k]) / 3.0f + nn[k] / l * f->reach[c] * (j ? -1.0f : 1.0f) - f->lo[k]) / cell);
                    q[k] = q[k] < 0 ? 0 : q[k] >= dim[k] ? dim[k] - 1 : q[k];
                }
                w[j] = v[c][(q[2] * dim[1] + q[1]) * dim[0] + q[0]];
            }
            sum += min(w[0], w[1]), cnt++;
        }
        sum = cnt && sum > 0.0 ? 0.5 / (sum / cnt) : 1.0;
        for (i = 0; i < n; i++)
            px[i * 2 + c] = (unsigned char)(clampf(v[c][i] * (float)sum, 0.0f, 1.0f) * 255.0f + 0.5f);
    }
    memset(&td, 0, sizeof(td));
    memset(&sd, 0, sizeof(sd));
    td.Width = (UINT)dim[0], td.Height = (UINT)dim[1], td.Depth = (UINT)dim[2];
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8_UNORM;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    sd.pSysMem = px, sd.SysMemPitch = (UINT)dim[0] * 2, sd.SysMemSlicePitch = (UINT)(dim[0] * dim[1]) * 2;
    ok = ok && SUCCEEDED(ID3D11Device_CreateTexture3D(s_dev, &td, &sd, &f->tex)) &&
         SUCCEEDED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)f->tex, NULL, &f->srv));
    free(v[0]), free(v[1]), free(px), free(line), free(g.t);
    logLevel(5, "DepthDirt: %s: %i faces, %i x %i x %i cells of %.1f mm, %i wheels, %.1f ms%s\n", f->name, f->nFaces, dim[0],
             dim[1], dim[2], (double)cell * 1000.0, f->nWheel,
             (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq(), ok ? "" : ": NOT made");
    return ok;
}

static DFIELD *fieldOf(const R3DINST *inst)
{
    int i;
    for (i = 0; i < s_nField; i++)
        if (!strncmp(s_field[i].name, inst->name, sizeof(s_field[i].name) - 1))
            return s_field[i].srv ? &s_field[i] : NULL;
    if (s_nField == FIELDS)
        return NULL;
    s_nField++;                     /* (one that cannot be made is not tried again) */
    return fieldMake(&s_field[i], inst) ? &s_field[i] : NULL;
}

/* ---- a car's dirt ---- */

static void envRead(void)
{
    const char *e;
    if (s_forceLvl > -1.5f)
        return;
    s_forceLvl = (e = getenv("RCCARSRE_DIRTLEVEL")) != NULL ? (float)atof(e) : -1.0f;
    s_forceGround = (e = getenv("RCCARSRE_DIRTGROUND")) != NULL &&
                    sscanf(e, "%f %f %f %f", &s_forceCol[0], &s_forceCol[1], &s_forceCol[2], &s_forceCol[3]) == 4;
    s_forceWetOn = (e = getenv("RCCARSRE_DIRTWET")) != NULL && sscanf(e, "%f %f", &s_forceWet[0], &s_forceWet[1]) == 2;
    s_log = getenv("RCCARSRE_DIRTLOG") != NULL;
    if ((e = getenv("RCCARSRE_DIRTSHED")) != NULL)
        s_forceShed = (float)atof(e);
    s_view = (e = getenv("RCCARSRE_DIRTVIEW")) != NULL ? atoi(e) : 0;
    s_blink = (e = getenv("RCCARSRE_DIRTBLINK")) != NULL ? atoi(e) : 0;
}

static DCAR *carOf(const CARPHYS *c, int make)
{
    static const float brown[3] = {0.45f, 0.39f, 0.31f};    /* (the game's own dirt pictures' mean: 114, 99, 78) */
    DCAR *f = NULL;
    int i;
    for (i = 0; i < CARS; i++) {
        if (s_car[i].car == c && s_car[i].inst == c->inst)
            return &s_car[i];
        if (!f && (!s_car[i].car || s_car[i].car == c))
            f = &s_car[i];
    }
    if (!make)
        return NULL;
    if (!f) {                       /* (cars of a level that is gone) */
        memset(s_car, 0, sizeof(s_car));
        f = &s_car[0];
    }
    memset(f, 0, sizeof(*f));
    f->car = c, f->inst = c->inst;
    memcpy(f->col, brown, 12), memcpy(f->last, brown, 12);
    f->mud = f->lastMud = 0.6f;
    return f;
}

void ndirtRaceReset(CARPHYS *c)
{
    DCAR *d = carOf(c, 0);
    if (!d)
        return;
    logLevel(5, "DepthDirt: %s starts clean (was shown %.0f, level %.0f, away %.0f, wet %.2f, rinsed %.2f)\n",
             d->inst ? d->inst->name : "-", (double)d->shown, (double)d->level, (double)d->away, (double)d->wet, (double)d->rinsed);
    memset(d, 0, sizeof(*d));       /* (its place is free: made anew, clean, at the car's next frame) */
}

static float levelOf(const DCAR *d)
{
    return s_forceLvl >= 0.0f ? s_forceLvl : d->shown;
}

/* the game's level with what an opponent gained unseen */
static float rawOf(const DCAR *d)
{
    float l = carDirtLevel(d->car) + d->away;
    return clampf(l, 0.0f, 3000.0f);    /* (the game's goes a hair below 0) */
}

/* how much the ground clods: wet ground and mud all, dry dust little; an unknown one by its colour (dark brown: earth) */
static float mudOf(const R3DOBJ *o, int face, int surf, const float *rgb)
{
    MATDEF md;
    float l = 0.3f * rgb[0] + 0.55f * rgb[1] + 0.15f * rgb[2];
    if (matOfFace(o, face, &md) && !(md.flags & MATF_FALLBACK)) {
        if (md.detailKind == MATD_MUD || md.detailKind == MATD_WETSAND)
            return 0.95f;
        if (md.detailKind == MATD_GRAVEL)
            return 0.3f;
    }
    if (surf == 2)
        return 0.9f;
    return clampf(1.12f - 1.35f * l, surf == 1 || surf == 3 ? 0.15f : 0.3f, 0.85f);
}

void ndirtCollect(CARPHYS *c, const R3DOBJ *o, int face, const float *p, int surf, float gain)
{
    float g[3], mud, w, l;
    DCAR *d;
    int k;
    if (!g_modern.depthDirt || !(gain > 0.0f) || snowDust(NULL) || !(d = carOf(c, 1)) || !nsmokeGroundMean(o, face, p, g))
        return;
    mud = mudOf(o, face, surf, g);
    l = rawOf(d);
    if (!d->has || l < 1.0f) {
        memcpy(d->col, g, 12), memcpy(d->last, g, 12);
        d->mud = d->lastMud = mud;
        d->has = 1;
    }
    w = gain / (l + gain);          /* (the colours by how much of each lies there; on a full car the new covers the old) */
    w = max(w, gain / 1500.0f);
    for (k = 0; k < 3; k++) {
        d->col[k] += (g[k] - d->col[k]) * min(w, 1.0f);
        d->last[k] += (g[k] - d->last[k]) * min(gain / 600.0f, 1.0f);
    }
    d->mud += (mud - d->mud) * min(w, 1.0f);
    d->lastMud += (mud - d->lastMud) * min(gain / 160.0f, 1.0f);
}

void ndirtFrame(CARPHYS *c, int player, float dt)
{
    DCAR *d;
    float now, dl, rain, v, l;
    int i, in = 0;
    if (!g_modern.depthDirt || !c->sfx || !c->inst || !(dt > 0.0f))
        return;
    envRead();
    d = carOf(c, 1);
    d->player = player;
    now = c->sfx->dirt;
    dl = now - d->level;
    d->level = now;
    for (i = 0; i < 4; i++)
        in += carPhysWaterRec(c, i, NULL) != 0;
    rain = weatherRainStrength();
    v = min(sqrtf(dot3(c->rb.vel, c->rb.vel)) / 5.0f, 1.0f);
    d->shed += (v - d->shed) * min(dt * (v > d->shed ? 0.12f : 0.02f), 1.0f);
    l = rawOf(d);
    if (l < d->raw && d->raw > 0.0f)                 /* (washed off: by the same share) */
        d->shown *= l / d->raw;
    else if (v > 0.2f && d->shown < l)
        d->shown = min(d->shown + dt * RISE, l);
    d->raw = l;
    if (in)                         /* as the level: 350 a second a wheel, so the runs are there while it goes */
        d->wet += (1.0f - d->wet) * min(dt * 3.0f, 1.0f), d->rinsed += dt * 0.12f * (float)in,
        d->away = max(d->away - dt * 350.0f * (float)in, 0.0f);
    else if (rain > 0.0f)
        d->wet += (1.0f - d->wet) * min(dt * 0.15f * rain, 1.0f), d->rinsed += dt * rain / 75.0f,
        d->away = max(d->away - dt * 20.0f * rain, 0.0f);   /* (its own counter only: the game's level is not touched) */
    else
        d->wet -= dt / 45.0f, d->rinsed -= dt / 400.0f;
    if (dl > 0.0f)                  /* (what comes on after the washing lies over the runs) */
        d->rinsed *= max(1.0f - dl / (now + 120.0f), 0.0f), d->wet -= rain > 0.0f || in ? 0.0f : dl / 1500.0f;
    if (levelOf(d) < 60.0f)      /* (clean: nothing is left to rinse) */
        d->rinsed -= dt * 0.5f;
    d->wet = clampf(d->wet, 0.0f, 1.0f);
    d->rinsed = clampf(d->rinsed, 0.0f, rain > 0.0f && !in ? 0.8f : 1.0f);
    /* an opponent away from the cameras (dustEmitCb gives nothing over 12 m) */
    if (!player && dl <= 0.0f && !in && rawOf(d) < 3000.0f && (d->awayDue += dt) > 0.5f) {
        COLLHIT hit;
        v = sqrtf(dot3(c->rb.vel, c->rb.vel));
        if (v > 2.0f && !snowDust(NULL) && carPhysWheelGround(c, 2, &hit)) {
            int s = carPhysSurfaceAt(hit.obj, hit.face);
            if (s == 1 || s == 2 || s == 3 || s == 5) {
                float add = d->awayDue * AWAY_RATE * min(v, 10.0f) * (1.0f - 0.5f * min(rain, 1.0f));
                d->away += add;
                ndirtCollect(c, hit.obj, hit.face, hit.point, s, add);
            }
        }
        d->awayDue = 0.0f;
    }
    if (s_log) {
        static float t;
        if (c->sfx && player && (t += dt) > 0.5f) {
            logLevel(5, "DepthDirt: shown %.0f, level %.0f (+%.1f a s now), %.1f m/s, wet %.2f, rinsed %.2f, colour %.2f %.2f %.2f, mud %.2f\n",
                     (double)d->shown, (double)now, (double)(dl / dt), (double)sqrtf(dot3(c->rb.vel, c->rb.vel)), (double)d->wet,
                     (double)d->rinsed, (double)d->col[0], (double)d->col[1], (double)d->col[2], (double)d->mud);
            t = 0.0f;
        } else if (!player && d->awayDue == 0.0f)
            logLevel(5, "DepthDirt: opponent %s: shown %.0f, level %.0f, away %.0f, wet %.2f, rinsed %.2f, shed %.2f, %.1f m/s\n", c->inst->name, (double)d->shown, (double)now, (double)d->away, (double)d->wet, (double)d->rinsed, (double)d->shed, (double)sqrtf(dot3(c->rb.vel, c->rb.vel)));
    }
}

/* the skins and the game's dirt pictures for them, the glass on them (again when the car's paint changes) */
static void skinsOf(DCAR *d)
{
    int k;
    if (d->paint && d->paint == d->car->sfx->dirtPass.baseA)
        return;
    carDirtSkins((CARPHYS *)d->car, d->skin, d->art);
    for (k = 0; k < 2; k++)
        d->nGlass[k] = glassOf(d->skin[k], d->glass[k]);
    d->paint = d->car->sfx->dirtPass.baseA;
    logLevel(5, "DepthDirt: %s: skins %s, %s; dirt pictures %s, %s; %i + %i glass\n", d->inst->name,
             d->skin[0] ? d->skin[0]->name : "-", d->skin[1] ? d->skin[1]->name : "-", d->art[0] ? d->art[0]->name : "-",
             d->art[1] ? d->art[1]->name : "-", d->nGlass[0], d->nGlass[1]);
}

/* a wheel's axle in its own space (the axis nearest to the car's side), its middle and radius there, metres a unit */
static void wheelFrame(const R3DOBJ *o, const float *carM, DOBJ *b)
{
    static struct { const R3DOBJ *o; int nVerts; const void *verts; float b[4], ax[4]; } memo[1024];
    unsigned h = (unsigned)(((size_t)o >> 4) * 2654435761u) >> 22;
    float a[3] = {1e30f, 1e30f, 1e30f}, e[3] = {-1e30f, -1e30f, -1e30f}, best = -1.0f, s;
    int i, k, ax = 0;
    for (i = 0; i < 8 && memo[h].o && memo[h].o != o; i++)      /* (two wheels on one place: read again each frame) */
        h = (h + 1) & 1023;
    if (memo[h].o != o || memo[h].nVerts != o->nVerts || memo[h].verts != (const void *)o->verts) {
        s_miss += 1000;        /* (counts as a thousand) */
        for (i = 0; i < o->nVerts; i++)
            for (k = 0; k < 3; k++)
                a[k] = min(a[k], o->verts[i][k]), e[k] = max(e[k], o->verts[i][k]);
        for (k = 0; k < 3; k++) {
            float l = fabsf(dot3(o->world + 4 * k, carM)) / sqrtf(max(dot3(o->world + 4 * k, o->world + 4 * k), 1e-20f));
            if (l > best)
                best = l, ax = k;
        }
        s = sqrtf(dot3(o->world, o->world));
        memset(&memo[h], 0, sizeof(memo[h]));
        memo[h].o = o, memo[h].nVerts = o->nVerts, memo[h].verts = o->verts;
        for (k = 0; k < 3; k++)
            memo[h].b[k] = (a[k] + e[k]) * 0.5f;
        memo[h].b[3] = 0.5f * max(ax == 0 ? e[1] - a[1] : e[0] - a[0], ax == 2 ? e[1] - a[1] : e[2] - a[2]);
        memo[h].b[3] = max(memo[h].b[3], 1e-6f);
        memo[h].ax[ax] = 1.0f, memo[h].ax[3] = s;
    }
    memcpy(b->b, memo[h].b, sizeof(b->b));
    memcpy(b->ax, memo[h].ax, sizeof(b->ax));
}

static void tree(DCAR *d, const R3DOBJ *o, int depth, int wheel, int far_)
{
    const R3DOBJ *first, *c;
    int i, r, part;
    if (!o || depth > 32 || (o->flags & 6))
        return;
    part = partOf(o);
    wheel |= part == PART_WHEEL;
    if (o->nFaces && !(o->flags & 8) && part != PART_NONE)
        for (i = 0;; i++) {
            NRMESH *m;
            DDRAW *w;
            DOBJ *b;
            TEXTURE *t = NULL;
            NRTEX *hw;
            D8TEXTURE *em = NULL;
            int a, n, ib32, skin, tg;
            if ((r = drvObjEntry(o, i, &m, &a, &n, &t)) < 0)
                break;
            if (!r || s_nDraw == (int)(sizeof(s_draw) / sizeof(s_draw[0])) || s_nOb == ND_OBJS ||
                (far_ && n < 60))   /* (far away the small parts are under a pixel's worth of dirt) */
                continue;
            w = &s_draw[s_nDraw];
            if (!nrMeshBuffers(m, &w->vb, &w->ib, &w->stride, &ib32))
                continue;
            w->ib32 = ib32, w->first = a, w->count = n, w->fvf = nrMeshFvf(m);
            w->art = w->em = NULL;
            hw = drvTexHw(t);
            w->base = (w->fvf >> 8 & 0xf) ? nrTexView(hw) : NULL;
            skin = t && w->base ? t == d->skin[0] ? 1 : t == d->skin[1] ? 2 : 0 : 0;
            tg = texGlass(t);
            if (!skin && (tg & 2) && w->base && !wheel && !d->skin[1]) {    /* (a car of one skin: a machine part's glass) */
                d->skin[1] = t, d->nGlass[1] = glassOf(t, d->glass[1]);
                skin = 2;
                logLevel(5, "DepthDirt: %s: %i glass on %s\n", d->inst->name, d->nGlass[1], t->name);
            }
            if (skin && d->art[skin - 1])
                w->art = nrTexView(drvTexHw(d->art[skin - 1]));
            if (w->base && (em = nrD8Of(hw)->emit) != NULL)
                w->em = nrTexView(nrTexOf(em));
            b = &s_c.ob[s_nOb];
            memset(b, 0, sizeof(*b));
            if (!(o->flags & 0x10))
                memcpy(b->world, o->world, sizeof(b->world));
            else {
                b->world[0] = b->world[5] = b->world[10] = b->world[15] = 1.0f;
            }
            if (s_view && !(o->flags & 0x10)) {     /* (how far the part has gone from its rest place in the car's space, mm) */
                float now[16], p0[3], p1[3], most = 0.0f;
                int v;
                mtxMul(o->world, s_toCar, now);
                for (v = 0; v < o->nVerts; v += 7) {
                    objPoint(now, o, v, p0), objPoint(restOf(o, d->inst->matrix, 0), o, v, p1);
                    p0[0] -= p1[0], p0[1] -= p1[1], p0[2] -= p1[2];
                    most = max(most, sqrtf(dot3(p0, p0)) * 1000.0f);
                }
                logMsg("DepthDirt: part: frame %u %s %s %s %.3f mm", nrFrameNo(), d->inst->name, o->name, wheel ? "wheel" : "body", (double)most);
            }
            memcpy(b->rest, o->flags & 0x10 ? s_toCar : restOf(o, d->inst->matrix, 0), sizeof(b->rest));
            b->a[0] = wheel ? 1.0f : part == PART_GLASS || (tg & 1) ? 2.0f : 0.0f;
            b->a[1] = w->fvf & 0x10 ? 1.0f : 0.0f;
            b->a[2] = w->base ? 1.0f : 0.0f;
            b->a[3] = (float)((w->art ? 1 : 0) + (w->em ? 2 : 0) + 4 * skin);
            b->ax[3] = 1.0f;
            if (wheel)
                wheelFrame(o, d->inst->matrix, b);
            w->ob = (unsigned)s_nOb;
            if (s_nOb && !memcmp(b, b - 1, sizeof(*b)))
                w->ob--;            /* (the object's entry before had the same) */
            else
                s_nOb++;
            s_nDraw++;
        }
    if (!(first = o->child))
        return;
    c = first;
    do {
        tree(d, c, depth + 1, wheel, far_);
        c = c->next;
    } while (c && c != first);
}

static void constants(const DCAR *d, const NRVEGENV *env, const float *view, const float *proj, const float *eye, float level,
                      float light, int vpH)
{
    const DFIELD *f = d->field;
    const float *m = d->inst->matrix;
    float k0;
    int k;
    memset(&s_c, 0, offsetof(CBDIRT, ob));
    memcpy(s_c.view, view, 64), memcpy(s_c.proj, proj, 64);
    memcpy(s_c.eye, eye, 12);
    for (k = 0; k < 3; k++)
        s_c.lo[k] = f->lo[k], s_c.inv[k] = 1.0f / f->size[k];
    s_c.lo[3] = f->reach[0], s_c.inv[3] = f->reach[1];
    s_c.lvl[0] = level / 3000.0f, s_c.lvl[1] = d->wet, s_c.lvl[2] = d->rinsed;
    s_c.lvl[3] = d->mud;
    memcpy(s_c.colA, d->col, 12), memcpy(s_c.colB, d->last, 12);
    if (s_forceGround)
        memcpy(s_c.colA, s_forceCol, 12), memcpy(s_c.colB, s_forceCol, 12), s_c.lvl[3] = s_forceCol[3];
    if (s_forceWetOn)
        s_c.lvl[1] = s_forceWet[0], s_c.lvl[2] = s_forceWet[1];
    s_c.colA[3] = (float)f->nWheel;
    s_c.colB[3] = 2.0f / (max(fabsf(proj[5]), 1e-3f) * (float)max(vpH, 1));
    memcpy(s_c.span, f->span, sizeof(s_c.span));
    memcpy(s_c.wh, f->wh, sizeof(s_c.wh));
    memcpy(s_c.sun, g_d8.tdSun, 12);
    k0 = dot3(s_c.sun, s_c.sun);
    if (k0 < 0.1f)
        s_c.sun[0] = 0.42f, s_c.sun[1] = 0.8f, s_c.sun[2] = 0.42f, k0 = 1.0f;
    for (k = 0; k < 3; k++)
        s_c.sun[k] /= sqrtf(k0);
    /* the light map's value under the car (0x532160): in shade less of all and hardly any sun */
    light = clampf(light, 0.0f, 1.0f);
    s_c.sun[3] = (weatherNight() ? 0.25f : weatherOvercast() ? 0.25f : 1.0f) * clampf(light * 2.0f - 0.7f, 0.0f, 1.0f);
    for (k = 0; k < 3; k++)
        s_c.light[k] = (g_d8.nightOn ? g_d8.nightAmb[k] : 1.0f) * (0.42f + 0.58f * light);
    s_c.light[3] = (float)(g_d8.plCount > 0 ? g_d8.plCount : 0);
    if (drvGetFog() && g_nrPass.fogMode) {
        float fogD;                 /* (the track's own fog colour: the pass state's is black after an added object) */
        unsigned fog = drvTrackFog(&fogD);
        s_c.fogC[0] = (float)(fog >> 16 & 0xff) / 255.0f;
        s_c.fogC[1] = (float)(fog >> 8 & 0xff) / 255.0f;
        s_c.fogC[2] = (float)(fog & 0xff) / 255.0f;
        s_c.fogC[3] = (float)(g_nrPass.fogMode <= 3 ? g_nrPass.fogMode : 3);
        s_c.fogP[0] = g_nrPass.fogStart, s_c.fogP[1] = g_nrPass.fogEnd, s_c.fogP[2] = g_nrPass.fogDensity;
    }
    s_c.viewZ[0] = view[2], s_c.viewZ[1] = view[6], s_c.viewZ[2] = view[10], s_c.viewZ[3] = view[14];
    if (env->shadow && g_modern.shadows == SHADOWS_REALTIME) {
        s_c.shP[0] = 1.0f;
        s_c.shP[2] = g_d8.shc.misc[0], s_c.shP[3] = g_d8.shc.misc[1];
        memcpy(s_c.casc, g_d8.shc.casc, sizeof(s_c.casc));
        memcpy(s_c.cascB, g_d8.shc.cascB, sizeof(s_c.cascB));
        memcpy(s_c.shVP, g_d8.xf.shadowVP, sizeof(s_c.shVP));
    }
    s_c.glassN[3] = (float)s_view;
    if (s_view)
        logMsg("DepthDirt: view: %s %s %.4f mm a pixel, %.2f m", d->inst->name, d->player ? "player" : "other", (double)(s_c.colB[3] * 1000.0f * sqrtf((eye[0] - m[12]) * (eye[0] - m[12]) + (eye[1] - m[13]) * (eye[1] - m[13]) + (eye[2] - m[14]) * (eye[2] - m[14]))), (double)sqrtf((eye[0] - m[12]) * (eye[0] - m[12]) + (eye[1] - m[13]) * (eye[1] - m[13]) + (eye[2] - m[14]) * (eye[2] - m[14])));
    s_c.eye[3] = (float)(d - s_car);   /* (RCCARSRE_DIRTVIEW) */
    s_c.glassN[2] = s_forceShed >= 0.0f ? s_forceShed : d->shed;
    for (k = 0; k < 2; k++) {
        s_c.glassN[k] = (float)d->nGlass[k];
        memcpy(s_c.glass[k * 8], d->glass[k], sizeof(d->glass[k]));
    }
}

typedef struct GTIMER {             /* (nveg.c's) */
    const char *name;
    int on, i, used[8], views;
    ID3D11Query *dis[8], *ts[8][2];
    double sum;
    int n;
    long long items;
} GTIMER;

int ndirtDraw(CARPHYS *c, const R3DINST *drawn, float light)
{
    static GTIMER gt = {"DepthDirt (a car)"};
    static double cpuSum[4];
    static int cpuN;
    long long t1, t2, t3;
    NRVEGENV env;
    ID3D11DeviceContext *ctx;
    ID3D11ShaderResourceView *srv[6], *none[6] = {0}, *keep[3];
    D3D11_MAPPED_SUBRESOURCE map;
    D3D11_VIEWPORT vp;
    ID3D11Buffer *vb = NULL, *ib = NULL;
    ID3D11InputLayout *il = NULL;
    float view[16], proj[16], eye[3], dist2 = 0.0f, level;
    UINT one = 1, idStride = 4, zero = 0;
    long long t0;
    DCAR *d;
    int k, i;
    if (!g_modern.depthDirt || !c->sfx || !c->inst || !drawn || !drawn->root || g_d8.offTarget || g_d8.shPass ||
        snowDust(NULL))
        return 0;
    if (cfgGetInt("Video", "Video_DirtCarEff", &k) && !k)   /* (as 0x508060) */
        return 0;
    if (!(drawn->flags & 0x8000000))
        return 1;
    envRead();
    d = carOf(c, 1);
    level = levelOf(d);
    t0 = platCounter();
    if (!nrVegEnv(&env) || !d3dMake((ID3D11Device *)env.dev))
        return 0;
    ctx = (ID3D11DeviceContext *)env.ctx;
    if (!d->field && !(d->field = fieldOf(c->inst)))    /* (the first view, behind the loading bar) */
        return 0;
    skinsOf(d);
    if (level < 8.0f)
        return 1;
    nrGetCamera(view, proj);
    for (k = 0; k < 3; k++) {
        eye[k] = -(view[12] * view[k * 4] + view[13] * view[k * 4 + 1] + view[14] * view[k * 4 + 2]);
        dist2 += (eye[k] - c->inst->matrix[12 + k]) * (eye[k] - c->inst->matrix[12 + k]);
    }
    if (dist2 > DIRT_FAR * DIRT_FAR)
        return 1;
    if (s_blink > 0 && nrFrameNo() / 360 & 1)
        return 1;
    t1 = platCounter();
    ID3D11DeviceContext_RSGetViewports(ctx, &one, &vp);
    constants(d, &env, view, proj, eye, level, light, (int)vp.Height);
    s_nDraw = s_nOb = 0;
    mtxInverse(d->inst->matrix, s_toCar);
    tree(d, drawn->root, 0, 0, dist2 > 6.0f * 6.0f);
    t2 = platCounter();
    if (!s_nDraw || FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        nrVegDone();
        return 1;
    }
    memcpy(map.pData, &s_c, offsetof(CBDIRT, ob) + (size_t)s_nOb * sizeof(DOBJ));
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s_cb, 0);
    if (!s_log)
        nvegTimerBegin(&gt, env.dev, env.ctx);
    ID3D11DeviceContext_VSSetShader(ctx, s_vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, s_ps, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 13, 1, &s_cb);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 13, 1, &s_cb);
    ID3D11DeviceContext_OMSetBlendState(ctx, s_blend, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, s_depth, 0);
    ID3D11DeviceContext_RSSetState(ctx, s_raster[rendFlag(RENDS_CULL) ? 1 : 0][g_d8.flip ? 1 : 0]);
    ID3D11DeviceContext_PSSetSamplers(ctx, 13, 1, &s_wrap);
    ID3D11DeviceContext_PSSetSamplers(ctx, 14, 1, &s_clamp);
    ID3D11DeviceContext_PSSetSamplers(ctx, 15, 1, &s_cmp);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 1, 1, &s_ids, &idStride, &zero);
    srv[0] = s_clodV, srv[1] = d->field->srv, srv[2] = NULL, srv[3] = NULL;
    srv[4] = s_c.shP[0] > 0.0f ? (ID3D11ShaderResourceView *)env.shadow : NULL, srv[5] = NULL;
    ID3D11DeviceContext_PSSetShaderResources(ctx, 36, 6, srv);
    keep[0] = keep[1] = keep[2] = NULL;
    for (k = 0; k < s_nDraw * max(abs(s_blink), 1); k++) {
        DDRAW *w = &s_draw[i = k % s_nDraw];
        ID3D11InputLayout *l = layoutOf(w->fvf);
        if (!l)
            continue;
        if (l != il)
            ID3D11DeviceContext_IASetInputLayout(ctx, il = l);
        if (w->vb != vb)
            ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &w->vb, &w->stride, &zero), vb = w->vb;
        if (w->ib != ib)
            ID3D11DeviceContext_IASetIndexBuffer(ctx, ib = w->ib, w->ib32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT, 0);
        if (w->base != keep[0] || w->art != keep[1])
            srv[0] = keep[0] = w->base, srv[1] = keep[1] = w->art,
            ID3D11DeviceContext_PSSetShaderResources(ctx, 38, 2, srv);
        if (w->em != keep[2])
            ID3D11DeviceContext_PSSetShaderResources(ctx, 41, 1, &w->em), keep[2] = w->em;
        ID3D11DeviceContext_DrawIndexedInstanced(ctx, (UINT)w->count, 1, (UINT)w->first, 0, w->ob);
    }
    ID3D11DeviceContext_PSSetShaderResources(ctx, 36, 6, none);
    if (!s_log)
        nvegTimerEnd(&gt, env.ctx, s_nDraw);
    nrVegDone();
    if (s_log) {
        double q = 1000.0 / (double)platCounterFreq();
        t3 = platCounter();
        cpuSum[0] += (double)(t3 - t0) * q, cpuSum[1] += (double)(t1 - t0) * q, cpuSum[2] += (double)(t2 - t1) * q, cpuSum[3] += (double)(t3 - t2) * q;
        if (++cpuN == 240) {
            logMsg("DepthDirt: CPU %.4f ms a car (state %.4f, list %.4f, draws %.4f), %i draws, %i objects the last; %i passed, %i read again", cpuSum[0] / cpuN,
                   cpuSum[1] / cpuN, cpuSum[2] / cpuN, cpuSum[3] / cpuN, s_nDraw, s_nOb, s_visit, s_miss);
            s_visit = s_miss = 0;
            memset(cpuSum, 0, sizeof(cpuSum)), cpuN = 0;
        }
    }
    return 1;
}

#else
typedef int ndirt_c_unused;         /* (the Vulkan build: nothing here) */
#endif
