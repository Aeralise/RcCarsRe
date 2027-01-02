/* the native renderer (RC_NATIVE_RENDER), [Graphics] DepthParticles: dust and smoke with a body. New code, not in the original game,
 * which draws each particle as a flat blended quad with the texture `dust`. The particles themselves (count, place, size, age,
 * colour, alpha) are the original's (src\game\part.c, cardust.c, carexh.c, burst.c, envfx.c); only their picture is made here:
 *  - part.c partRendDraw hands each one over in its far to near order; a run of them is one instanced draw, and
 *    other particles between two runs are drawn in between, so the order stays the original's;
 *  - a puff is a sphere of the quad's size. The pixel shader walks the eye's ray through it, up to the scene's depth:
 *    a car stands in the cloud, not behind or before a card, and nothing is cut where it meets the ground. The original draws
 *    the own car's dust without the depth test, over everything; here it has its true depth;
 *  - its density is noise (a 64^3 volume made at the start) under a threshold that rises with the age;
 *  - the light: the sun through the puff itself (a density step towards the sun and the way out), forward scattering,
 *    the realtime shadow maps, the sky, at night the night's light and the view's lamps, the scene's fog. White
 *    emitters (snow, steam) stay white;
 *  - dense dust shades the ground behind it from the sun;
 *  - the wind (nvegWind) moves an old puff a few centimetres.
 *  - the clouds' own shade: a small grid along the sun's rays, filled from the live puffs (gridMake);
 *  - with Volumetrics=1 too: the shadow maps (the dynamic, the level's, the trees') and the two strongest lamps are read at each
 *    step inside a puff, so shafts, a car's shadow and a head lamp's cone cross the dust; at night the lamps' beams in the
 *    air itself are drawn over their own reach (nsmokeBeams), before the puffs, which cover them. natmo.c's march is
 *    the haze alone: nothing is counted twice.
 * Slots: b13; t36 .. t40, s13 .. s15; t21 is nrdepthfx.h's depth copy. RCCARSRE_GPUTIME=1 logs its GPU time. */
#ifdef RC_NATIVE_RENDER
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "tex.h"
#include "rend.h"
#include "drv.h"
#include "r3dobj.h"
#include "lmtint.h"
#include "modern.h"
#include "d3d8emu.h"
#include "weather.h"
#include "ptlight.h"
#include "nr.h"
#include "nrfx.h"
#include "nveg.h"
#include "natmo.h"
#include "nsmoke.h"
#include "nsmokehlsl.h"

#define RELEASE(p, T) do { if (p) { T##_Release(p); (p) = NULL; } } while (0)
#define SMOKE_MAX 4096
#define VOL 64

void nvegTimerBegin(void *timer, ID3D11Device *dev, ID3D11DeviceContext *ctx);
void nvegTimerEnd(void *timer, ID3D11DeviceContext *ctx, int items);

typedef struct PUFF {               /* an instance */
    float c[3], r;
    unsigned col;
    float a[4];                     /* the age, the seed, the kind, the optical depth through its middle */
    float ax[4];                    /* the way it is drawn out, how much (1 a ball) */
} PUFF;

typedef struct CBSMOKE {            /* CbSmoke */
    float view[16], eye[4], proj[4], projO[4], sun[4], sunC[4], ambC[4], fogC[4], fogP[4], shP[4];
    float shCasc[4][4], shCascB[4][4], shVP[16];
    float lamps[4], tint[4], wind[4], gridM[16], haze[4], half2[4];
} CBSMOKE;

static ID3D11Device *s_dev;
static int s_state;                 /* 0 not made, 1 ready, -1 failed */
static int s_samples;
static ID3D11VertexShader *s_vs, *s_vsShade, *s_vsVol, *s_vsBeam;   /* (..Vol, ..Beam: with Volumetrics=1) */
static ID3D11PixelShader *s_ps, *s_psShade, *s_psVol, *s_psBeam;
static ID3D11PixelShader *s_psHalf, *s_psVolHalf, *s_psJoinPuffs;   /* the close puffs in half the size (nsmokeFlush) */
static ID3D11Texture2D *s_ph;
static ID3D11RenderTargetView *s_phRtv;
static ID3D11ShaderResourceView *s_phSrv;
static UINT s_phW, s_phH;
static ID3D11BlendState *s_bsHalf;
static float s_cover;               /* the run's puffs' pixels / the view's */
static ID3D11Texture3D *s_grid;
static ID3D11ShaderResourceView *s_gridSrv;
static ID3D11SamplerState *s_gridSmp;
static ID3D11VertexShader *s_vsJoin;        /* the beams' picture of half the size and its way into the scene */
static ID3D11PixelShader *s_psJoin;
static ID3D11Texture2D *s_half;
static ID3D11RenderTargetView *s_halfRtv;
static ID3D11ShaderResourceView *s_halfSrv;
static UINT s_halfW, s_halfH;
static ID3D11DepthStencilState *s_dsOff;
static ID3D11BlendState *s_bsAdd;
static ID3D11InputLayout *s_il;
static ID3D11Buffer *s_vb, *s_cb;
static ID3D11Texture3D *s_vol;
static ID3D11ShaderResourceView *s_volSrv;
static ID3D11SamplerState *s_volSmp, *s_shSmp;
static ID3D11BlendState *s_bs;
static ID3D11DepthStencilState *s_ds;
static ID3D11RasterizerState *s_rs;
static PUFF s_puff[SMOKE_MAX];
static int s_n, s_open, s_cbSet;
static D3D11_VIEWPORT s_vp;         /* the view's (the 2D particles' own may be the whole screen) */
static float s_view[16], s_proj[16], s_pxToSlope;

/* [Lighting] Volumetrics with DepthParticles: the shadow maps and the lamps at every step inside a puff, the lamps' beams */
static int volumetrics(void)
{
    return g_modern.volumetrics;
}

static unsigned hash3(int x, int y, int z, int seed)
{
    unsigned n = (unsigned)x * 1597334677u ^ (unsigned)y * 3812015801u ^ (unsigned)z * 2798796415u ^ (unsigned)seed * 2654435761u;
    n = (n ^ (n >> 15)) * 0x2c1b3c6du;
    n = (n ^ (n >> 12)) * 0x297a2d39u;
    return n ^ (n >> 15);
}

static float unit(unsigned h)
{
    return (float)(h >> 8) * (1.0f / 16777216.0f);
}

/* smooth value noise of p cells over the volume (it wraps), 0 .. 1 */
static float valueNoise(float x, float y, float z, int p, int seed)
{
    int c[3], i;
    float f[3], q[3], s = 0.0f;
    q[0] = x * (float)p, q[1] = y * (float)p, q[2] = z * (float)p;
    for (i = 0; i < 3; i++) {
        c[i] = (int)floorf(q[i]);
        f[i] = q[i] - (float)c[i];
        f[i] = f[i] * f[i] * (3.0f - 2.0f * f[i]);
    }
    for (i = 0; i < 8; i++)
        s += unit(hash3((c[0] + (i & 1)) % p, (c[1] + (i >> 1 & 1)) % p, (c[2] + (i >> 2)) % p, seed)) *
             ((i & 1) ? f[0] : 1.0f - f[0]) * ((i >> 1 & 1) ? f[1] : 1.0f - f[1]) * ((i >> 2) ? f[2] : 1.0f - f[2]);
    return s;
}

/* round lumps: 1 at the points strewn one a cell (p cells, it wraps), falling to 0 a cell away */
static float lumps(float x, float y, float z, int p, int seed)
{
    float q[3], best = 4.0f;
    int c[3], i, j, k;
    q[0] = x * (float)p, q[1] = y * (float)p, q[2] = z * (float)p;
    for (i = 0; i < 3; i++)
        c[i] = (int)floorf(q[i]);
    for (k = -1; k <= 1; k++)
        for (j = -1; j <= 1; j++)
            for (i = -1; i <= 1; i++) {
                int a = c[0] + i, b = c[1] + j, d = c[2] + k;
                unsigned h = hash3((a + p) % p, (b + p) % p, (d + p) % p, seed);
                float dx = (float)a + (float)(h & 1023) / 1023.0f - q[0],
                      dy = (float)b + (float)(h >> 10 & 1023) / 1023.0f - q[1],
                      dz = (float)d + (float)(h >> 20 & 1023) / 1023.0f - q[2], d2 = dx * dx + dy * dy + dz * dz;
                best = d2 < best ? d2 : best;
            }
    best = 1.0f - sqrtf(best);
    return best < 0.0f ? 0.0f : best;
}

static void stretch(float *v, int n, unsigned char *out)    /* mean 0.5, a spread of 0.2 */
{
    double m = 0.0, d = 0.0;
    int i;
    for (i = 0; i < n; i++)
        m += v[i];
    m /= n;
    for (i = 0; i < n; i++)
        d += (v[i] - m) * (v[i] - m);
    d = sqrt(d / n);
    for (i = 0; i < n; i++) {
        double q = 127.5 + (v[i] - m) / d * 0.2 * 255.0;
        out[i * 2] = (unsigned char)(q < 0.0 ? 0.0 : q > 255.0 ? 255.0 : q);
    }
}

static int volMake(ID3D11Device *dev)
{
    int n = VOL * VOL * VOL, x, y, z, i = 0, ok;
    float *a = (float *)malloc((size_t)n * 2 * sizeof(float)), *b = a + n;
    unsigned char *px = (unsigned char *)malloc((size_t)n * 2);
    D3D11_TEXTURE3D_DESC td;
    D3D11_SUBRESOURCE_DATA sd;
    if (!a || !px) {
        free(a), free(px);
        return 0;
    }
    for (z = 0; z < VOL; z++)
        for (y = 0; y < VOL; y++)
            for (x = 0; x < VOL; x++, i++) {
                float u = ((float)x + 0.5f) / VOL, v = ((float)y + 0.5f) / VOL, w = ((float)z + 0.5f) / VOL;
                a[i] = lumps(u, v, w, 4, 1) * 0.55f + valueNoise(u, v, w, 4, 2) * 0.35f + lumps(u, v, w, 9, 3) * 0.3f;
                b[i] = lumps(u, v, w, 14, 4) * 0.6f + valueNoise(u, v, w, 24, 5) * 0.4f;
            }
    stretch(a, n, px);
    stretch(b, n, px + 1);
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = td.Depth = VOL;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8_UNORM;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = px;
    sd.SysMemPitch = VOL * 2;
    sd.SysMemSlicePitch = VOL * VOL * 2;
    ok = SUCCEEDED(ID3D11Device_CreateTexture3D(dev, &td, &sd, &s_vol)) &&
         SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)s_vol, NULL, &s_volSrv));
    free(a), free(px);
    return ok;
}

/* ---- the clouds' shade: a grid of GN x GN x GD cells of GC m before the eye, its z along the sun's rays. The view's puffs
 * are added up in it (their optical depth, spread over their sphere), then summed along the rays: what is left of the
 * sun at each cell. The CPU does it: a few hundred puffs of a few hundred cells ---- */

#define GN 56
#define GD 32
#define GC 0.16f
static float s_od[GD * GN * GN];
static unsigned char s_gpx[GD * GN * GN];
static float s_gridM[16];

static int gridTexMake(ID3D11Device *dev)
{
    D3D11_TEXTURE3D_DESC td;
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = GN;
    td.Depth = GD;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8_UNORM;
    td.Usage = D3D11_USAGE_DYNAMIC;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    return SUCCEEDED(ID3D11Device_CreateTexture3D(dev, &td, NULL, &s_grid)) &&
           SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)s_grid, NULL, &s_gridSrv));
}

/* the grid of n puffs; sun: to the sun; eye, fwd: the view's. 0: no puff in it */
static int gridMake(ID3D11DeviceContext *ctx, const PUFF *p, int n, const float *sun, const float *eye, const float *fwd)
{
    float x[3], y[3], c[3], o[3], l;
    int i, j, k, m, any = 0;
    D3D11_MAPPED_SUBRESOURCE map;
    /* x, y across the sun, z away from it */
    l = fabsf(sun[1]) < 0.95f ? 1.0f : 0.0f;
    x[0] = l > 0.0f ? sun[2] : 0.0f, x[1] = l > 0.0f ? 0.0f : -sun[2], x[2] = l > 0.0f ? -sun[0] : sun[1];
    l = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    for (j = 0; j < 3; j++)
        x[j] /= l;
    y[0] = sun[1] * x[2] - sun[2] * x[1], y[1] = sun[2] * x[0] - sun[0] * x[2], y[2] = sun[0] * x[1] - sun[1] * x[0];
    for (j = 0; j < 3; j++)
        c[j] = eye[j] + fwd[j] * GC * GN * 0.42f;
    /* its corner on whole cells: the shade does not crawl with the camera */
    o[0] = floorf((c[0] * x[0] + c[1] * x[1] + c[2] * x[2]) / GC - GN / 2) * GC;
    o[1] = floorf((c[0] * y[0] + c[1] * y[1] + c[2] * y[2]) / GC - GN / 2) * GC;
    o[2] = floorf(-(c[0] * sun[0] + c[1] * sun[1] + c[2] * sun[2]) / GC - GD / 2) * GC;
    memset(s_od, 0, sizeof(s_od));
    for (m = 0; m < n; m++, p++) {
        float q[3], r = p->r > GC * 0.9f ? p->r : GC * 0.9f, w;
        int a[3], b[3], lim[3] = {GN, GN, GD};
        if (p->a[3] < 0.02f)
            continue;
        q[0] = (p->c[0] * x[0] + p->c[1] * x[1] + p->c[2] * x[2] - o[0]) / GC - 0.5f;
        q[1] = (p->c[0] * y[0] + p->c[1] * y[1] + p->c[2] * y[2] - o[1]) / GC - 0.5f;
        q[2] = (-(p->c[0] * sun[0] + p->c[1] * sun[1] + p->c[2] * sun[2]) - o[2]) / GC - 0.5f;
        r /= GC;
        for (j = 0; j < 3; j++) {
            a[j] = (int)ceilf(q[j] - r), b[j] = (int)floorf(q[j] + r);
            a[j] = a[j] < 0 ? 0 : a[j], b[j] = b[j] >= lim[j] ? lim[j] - 1 : b[j];
        }
        if (a[0] > b[0] || a[1] > b[1] || a[2] > b[2])
            continue;
        /* its middle's depth is tau; (1 - d2)^2 over the sphere adds up to 1.07 r along the middle. A puff smaller than
         * a cell is made as thin as it is spread */
        w = p->a[3] * 0.5f / (1.07f * r) * (p->r * p->r) / (r * r * GC * GC);
        for (k = a[2]; k <= b[2]; k++)
            for (j = a[1]; j <= b[1]; j++) {
                float dz = (float)k - q[2], dy = (float)j - q[1], e = 1.0f - (dz * dz + dy * dy) / (r * r);
                float *row = s_od + (k * GN + j) * GN;
                if (e <= 0.0f)
                    continue;
                for (i = a[0]; i <= b[0]; i++) {
                    float dx = (float)i - q[0], g = e - dx * dx / (r * r);
                    if (g > 0.0f)
                        row[i] += w * g * g;
                }
            }
        any = 1;
    }
    if (!any)
        return 0;
    for (i = 0; i < GN * GN; i++) {
        float t = 0.0f;
        for (k = 0; k < GD; k++) {
            float d = s_od[k * GN * GN + i];
            s_gpx[k * GN * GN + i] = t + d <= 0.0f ? 255 : (unsigned char)(255.0f * expf(-(t + d * 0.3f)) + 0.5f);
            t += d;
        }
    }
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s_grid, 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
        return 0;
    for (k = 0; k < GD; k++)
        for (j = 0; j < GN; j++)
            memcpy((unsigned char *)map.pData + k * map.DepthPitch + j * map.RowPitch, s_gpx + (k * GN + j) * GN, GN);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s_grid, 0);
    memset(s_gridM, 0, sizeof(s_gridM));
    for (j = 0; j < 3; j++) {
        s_gridM[j * 4 + 0] = x[j] / (GC * GN);
        s_gridM[j * 4 + 1] = y[j] / (GC * GN);
        s_gridM[j * 4 + 2] = -sun[j] / (GC * GD);
    }
    s_gridM[12] = -o[0] / (GC * GN), s_gridM[13] = -o[1] / (GC * GN), s_gridM[14] = -o[2] / (GC * GD);
    s_gridM[15] = 1.0f;
    return 1;
}

void nsmokeRelease(void)
{
    RELEASE(s_vs, ID3D11VertexShader);
    RELEASE(s_vsShade, ID3D11VertexShader);
    RELEASE(s_ps, ID3D11PixelShader);
    RELEASE(s_psHalf, ID3D11PixelShader);
    RELEASE(s_psVolHalf, ID3D11PixelShader);
    RELEASE(s_psJoinPuffs, ID3D11PixelShader);
    RELEASE(s_phRtv, ID3D11RenderTargetView);
    RELEASE(s_phSrv, ID3D11ShaderResourceView);
    RELEASE(s_ph, ID3D11Texture2D);
    RELEASE(s_bsHalf, ID3D11BlendState);
    s_phW = s_phH = 0;
    RELEASE(s_vsVol, ID3D11VertexShader);
    RELEASE(s_vsBeam, ID3D11VertexShader);
    RELEASE(s_psVol, ID3D11PixelShader);
    RELEASE(s_psBeam, ID3D11PixelShader);
    RELEASE(s_vsJoin, ID3D11VertexShader);
    RELEASE(s_psJoin, ID3D11PixelShader);
    RELEASE(s_halfRtv, ID3D11RenderTargetView);
    RELEASE(s_halfSrv, ID3D11ShaderResourceView);
    RELEASE(s_half, ID3D11Texture2D);
    RELEASE(s_dsOff, ID3D11DepthStencilState);
    s_halfW = s_halfH = 0;
    RELEASE(s_gridSrv, ID3D11ShaderResourceView);
    RELEASE(s_grid, ID3D11Texture3D);
    RELEASE(s_gridSmp, ID3D11SamplerState);
    RELEASE(s_bsAdd, ID3D11BlendState);
    RELEASE(s_psShade, ID3D11PixelShader);
    RELEASE(s_il, ID3D11InputLayout);
    RELEASE(s_vb, ID3D11Buffer);
    RELEASE(s_cb, ID3D11Buffer);
    RELEASE(s_volSrv, ID3D11ShaderResourceView);
    RELEASE(s_vol, ID3D11Texture3D);
    RELEASE(s_volSmp, ID3D11SamplerState);
    RELEASE(s_shSmp, ID3D11SamplerState);
    RELEASE(s_bs, ID3D11BlendState);
    RELEASE(s_ds, ID3D11DepthStencilState);
    RELEASE(s_rs, ID3D11RasterizerState);
    s_dev = NULL;
    s_state = 0;
    s_n = s_open = 0;
}

/* an entry of s_smokeHlsl compiled with a head of its own */
static ID3DBlob *compile(const char *entry, const char *target, int steps, int volu)
{
    static char src[sizeof(s_smokeHlsl) + 128];
    _snprintf(src, sizeof(src), "%s%s%s#define STEPS %i\n%s", s_samples > 1 ? "#define DEPTH_MS 1\n" : "",
              volu & 2 ? "#define HALFRES 1\n" : "", !(volu & 1) ? "" : *target == 'p' ? "#define VOLU 1\n#define ONE_TAP 1\n" : "#define VOLU 1\n", steps, s_smokeHlsl);
    src[sizeof(src) - 1] = 0;
    return nrAtmoCompile(src, strlen(src), entry, target);   /* (through the shader cache) */
}

static int psMake(ID3D11Device *dev, const char *entry, int steps, int volu, ID3D11PixelShader **ps)
{
    ID3DBlob *b = compile(entry, "ps_5_0", steps, volu);
    int ok;
    if (!b)
        return 0;
    ok = SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, ps));
    ID3D10Blob_Release(b);
    return ok;
}

static int vsMake(ID3D11Device *dev, const char *entry, int volu, ID3D11VertexShader **vs)
{
    ID3DBlob *b = compile(entry, "vs_5_0", 1, volu);
    int ok;
    if (!b)
        return 0;
    ok = SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, vs));
    ID3D10Blob_Release(b);
    return ok;
}

static int make(ID3D11Device *dev, int samples)
{
    ID3DBlob *b;
    D3D11_INPUT_ELEMENT_DESC el[5];
    D3D11_BUFFER_DESC bd;
    D3D11_SAMPLER_DESC sd;
    D3D11_BLEND_DESC bl;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    int ok = 1, k;
    int64_t t0 = platCounter();
    if (s_state && s_dev == dev && s_samples == samples)
        return s_state > 0;
    nsmokeRelease();
    s_dev = dev;
    s_samples = samples;
    s_state = -1;
    memset(el, 0, sizeof(el));
    el[0].SemanticName = "CENTRE", el[0].Format = DXGI_FORMAT_R32G32B32_FLOAT;
    el[1].SemanticName = "RADIUS", el[1].Format = DXGI_FORMAT_R32_FLOAT, el[1].AlignedByteOffset = 12;
    el[2].SemanticName = "COLOR", el[2].Format = DXGI_FORMAT_B8G8R8A8_UNORM, el[2].AlignedByteOffset = 16;
    el[3].SemanticName = "AGE", el[3].Format = DXGI_FORMAT_R32G32B32A32_FLOAT, el[3].AlignedByteOffset = 20;
    el[4].SemanticName = "AXIS", el[4].Format = DXGI_FORMAT_R32G32B32A32_FLOAT, el[4].AlignedByteOffset = 36;
    for (k = 0; k < 5; k++)
        el[k].InputSlotClass = D3D11_INPUT_PER_INSTANCE_DATA, el[k].InstanceDataStepRate = 1;
    if (!(b = compile("vsSmoke", "vs_5_0", 1, 0)))
        return 0;
    ok &= SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &s_vs));
    ok &= SUCCEEDED(ID3D11Device_CreateInputLayout(dev, el, 5, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &s_il));
    ID3D10Blob_Release(b);
    ok &= vsMake(dev, "vsShade", 0, &s_vsShade) && vsMake(dev, "vsSmoke", 1, &s_vsVol) && vsMake(dev, "vsBeam", 1, &s_vsBeam) &&
          vsMake(dev, "vsJoin", 1, &s_vsJoin);
    ok &= psMake(dev, "psSmoke", 3, 0, &s_ps) && psMake(dev, "psShade", 1, 0, &s_psShade) &&
          psMake(dev, "psSmoke", 4, 1, &s_psVol) && psMake(dev, "psBeam", 1, 1, &s_psBeam) &&
          psMake(dev, "psJoin", 1, 1, &s_psJoin) && psMake(dev, "psSmoke", 3, 2, &s_psHalf) &&
          psMake(dev, "psSmoke", 4, 3, &s_psVolHalf) && psMake(dev, "psJoinPuffs", 1, 1, &s_psJoinPuffs);
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(s_puff);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ok &= SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &s_vb));
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(CBSMOKE);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok &= SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &s_cb));
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    ok &= SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sd, &s_volSmp));
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ok &= SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sd, &s_gridSmp));
    sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    sd.BorderColor[0] = sd.BorderColor[1] = sd.BorderColor[2] = sd.BorderColor[3] = 1.0f;
    sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    ok &= SUCCEEDED(ID3D11Device_CreateSamplerState(dev, &sd, &s_shSmp));
    memset(&bl, 0, sizeof(bl));     /* premultiplied: the colour already carries its alpha */
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    ok &= SUCCEEDED(ID3D11Device_CreateBlendState(dev, &bl, &s_bs));
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    ok &= SUCCEEDED(ID3D11Device_CreateBlendState(dev, &bl, &s_bsHalf));
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    ok &= SUCCEEDED(ID3D11Device_CreateBlendState(dev, &bl, &s_bsAdd));
    memset(&dd, 0, sizeof(dd));     /* (tested with the sphere's front, so what is hidden costs nothing) */
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    ok &= SUCCEEDED(ID3D11Device_CreateDepthStencilState(dev, &dd, &s_ds));
    dd.DepthEnable = FALSE;
    ok &= SUCCEEDED(ID3D11Device_CreateDepthStencilState(dev, &dd, &s_dsOff));
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    ok &= SUCCEEDED(ID3D11Device_CreateRasterizerState(dev, &rd, &s_rs));
    ok &= volMake(dev) && gridTexMake(dev);
    s_state = ok ? 1 : -1;
    if (ok)
        logMsg("DepthParticles: the puffs' shaders and volume made in %.0f ms",
               (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq());
    else
        logErr("DepthParticles: the puffs cannot be drawn");
    return ok;
}

void nsmokeWarm(ID3D11Device *dev, int samples)
{
    if (g_modern.depthParticles)
        make(dev, samples);
}

int nsmokeBegin(float x, float y, float w, float h)
{
    NRVEGENV env;
    s_n = s_open = s_cbSet = 0;
    s_cover = 0.0f;
    if (!g_modern.depthParticles || g_d8.offTarget || g_d8.shPass || w < 1.0f || !nrVegEnv(&env))
        return 0;
    if (!make(env.dev, env.samples))
        return 0;
    nrDfxCamera(s_view, s_proj);
    if (s_proj[0] == 0.0f || s_proj[11] == 0.0f)
        return 0;
    s_pxToSlope = 2.0f / (w * fabsf(s_proj[0]));
    s_vp.TopLeftX = x, s_vp.TopLeftY = y, s_vp.Width = w, s_vp.Height = h, s_vp.MaxDepth = 1.0f;
    s_open = 1;
    return 1;
}

void nsmokeAdd(const float *pos, float half, float depth, unsigned color, float age, unsigned seed, int kind,
               const float *vel)
{
    PUFF *p;
    float a = (float)(color >> 24) / 255.0f * 0.72f;    /* (the texture's alpha about its middle) */
    if (!s_open || a <= 0.002f)
        return;
    if (s_n >= SMOKE_MAX)
        nsmokeFlush();
    p = &s_puff[s_n++];
    memcpy(p->c, pos, sizeof(p->c));
    {   /* (its square on the screen, at most the whole view) */
        float c = 4.0f * half * half / (s_vp.Width * s_vp.Height);
        s_cover += c > 1.0f ? 1.0f : c;
    }
    p->r = fabsf(half) * s_pxToSlope * depth * 0.95f;
    p->r = p->r > 0.002f ? p->r : 0.002f;
    p->col = color;
    p->a[0] = age < 0.0f ? 0.0f : age > 1.0f ? 1.0f : age;
    p->a[1] = unit(hash3((int)seed, 17, 5, 9));
    p->a[2] = (float)kind;
    p->a[3] = -logf(1.0f - a) * (kind == SMOKE_EXHAUST ? 1.2f : 1.8f);
    p->ax[0] = p->ax[1] = 0.0f, p->ax[2] = p->ax[3] = 1.0f;
    if (kind == SMOKE_EXHAUST) {    /* a thread: thin at the pipe, drawn out along its way and the wind */
        float w = nvegWind() * 0.5f, v[3], l, t = p->a[0] * 3.0f < 1.0f ? p->a[0] * 3.0f : 1.0f;
        int j;
        v[0] = vel[0] + 0.8944f * w, v[1] = vel[1], v[2] = vel[2] + 0.4472f * w;
        l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        p->r *= 0.55f + 0.45f * t * t * (3.0f - 2.0f * t);
        if (l > 1e-3f) {
            for (j = 0; j < 3; j++)
                p->ax[j] = v[j] / l;
            p->ax[3] = 1.4f + l * 0.03f / p->r;
            p->ax[3] = p->ax[3] > 2.8f ? 2.8f : p->ax[3];
        }
    }
}

/* the textures' mean colours (0 .. 1), taken when their pictures go to the device (the memory's copy is freed then) */
#define MEANS 2048
static struct { const TEXTURE *t; char name[0x30]; float c[3]; } *s_mean;
static int s_nMean;

void nsmokeTexture(const TEXTURE *t, const unsigned char *const *levels, int w, int h, int mips)
{
    int i, m = 0, x, y, n = 0, sx, sy;
    unsigned c[3] = {0, 0, 0};
    if (!(g_modern.depthParticles || g_modern.depthDirt || g_modern.trackDirt) || !t || !levels || !levels[0] || (t->state & 0x10) ||
        (!s_mean && !(s_mean = calloc(MEANS, sizeof(*s_mean)))))
        return;
    while (m + 1 < mips && levels[m + 1] && w > 16 && h > 16)
        m++, w >>= 1, h >>= 1;
    sx = w > 16 ? w / 16 : 1, sy = h > 16 ? h / 16 : 1;
    for (y = 0; y < h; y += sy)
        for (x = 0; x < w; x += sx, n++)
            for (i = 0; i < 3; i++)
                c[i] += levels[m][(y * w + x) * 4 + 2 - i];
    for (i = 0; i < s_nMean && strncmp(s_mean[i].name, t->name, sizeof(t->name)); i++)
        ;
    if (i == MEANS || !n)
        return;
    s_nMean += i == s_nMean;
    s_mean[i].t = t;
    memcpy(s_mean[i].name, t->name, sizeof(t->name));
    for (x = 0; x < 3; x++)
        s_mean[i].c[x] = (float)c[x] / (255.0f * (float)n);
}

int nsmokeTexMean(const TEXTURE *t, float *rgb)
{
    int i;
    for (i = 0; t && i < s_nMean; i++)
        if (s_mean[i].t == t && !strncmp(s_mean[i].name, t->name, sizeof(t->name))) {
            memcpy(rgb, s_mean[i].c, 3 * sizeof(float));
            return 1;
        }
    return 0;
}

/* the dust's colour (0 .. 255) over a face: 70 % of the way to the ground's own: its layers' mean colours by their share
 * at p x the light there (the light map's or the converted level's vertex colours; not under a half of it, the puff has its
 * own shade), a little lighter than the ground, as dry dust is. Without a texture the emitter's colour stays */
void nsmokeGround(const R3DOBJ *o, int face, const float *p, float *r, float *g, float *b)
{
    const R3DFACE *f;
    LAYERSETUP s;
    float c[3], c2[3], l[3] = {1.0f, 1.0f, 1.0f}, share = 1.0f, lm, m;
    int k, j;
    if (!g_modern.depthParticles || !o || !o->faces || face < 0 || face >= o->nFaces)
        return;
    f = &o->faces[face];
    matSortLayers(f->nLayers, f->tex, (const unsigned *)f->slot, &s);
    if (f->n < 3 || !nsmokeTexMean(s.tex[0], c))
        return;
    if (o->vcolor && o->verts) {    /* the corners' colours by their nearness to p */
        float sum = 0.0f, v[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        for (k = 0; k < f->n; k++) {
            const float *q = o->verts[f->idx[k]];
            unsigned vc = (unsigned)o->vcolor[f->idx[k]];
            float d = 1.0f / ((q[0] - p[0]) * (q[0] - p[0]) + (q[2] - p[2]) * (q[2] - p[2]) + 0.01f);
            for (j = 0; j < 4; j++)
                v[j] += d * (float)(vc >> (j < 3 ? 16 - 8 * j : 24) & 0xff) / 255.0f;
            sum += d;
        }
        if (objVertexLit(o))
            for (j = 0; j < 3; j++)
                l[j] = v[j] / sum;
        share = v[3] / sum;
    }
    if (s.tex[1] && nsmokeTexMean(s.tex[1], c2)) {
        if (s.tex[8])               /* (by a mask: its middle) */
            share = 0.5f;
        for (j = 0; j < 3; j++)
            c[j] = c[j] * share + c2[j] * (1.0f - share);
    }
    if (rendObjLightmapAt(o, face, p, &lm))     /* (its pixel's colour, not only its brightness) */
        memcpy(l, g_lmRgb, sizeof(l));
    m = (l[0] + l[1] + l[2]) / 3.0f;
    m = m < 0.02f ? 0.0f : (m < 0.5f ? 0.5f : m > 1.0f ? 1.0f : m) / m;
    for (j = 0; j < 3; j++) {
        /* (the puffs' own warm sun, constants(), is taken out again: the ground's light has its colour already) */
        static const float warm[3] = {1.07f, 1.01f, 0.90f};
        c[j] = (m > 0.0f ? c[j] * l[j] * m : c[j] * 0.5f) * 1.2f * 255.0f / warm[j];
        c[j] = c[j] > 255.0f ? 255.0f : c[j];
    }
    {
        static const TEXTURE *last;
        static int logged;
        if (last != s.tex[0] && logged < 12) {
            last = s.tex[0], logged++;
            logLevel(5, "DepthParticles: dust over %s: ground %.0f %.0f %.0f (light %.2f), the game's %.0f %.0f %.0f\n", last->name,
                     c[0], c[1], c[2], (l[0] + l[1] + l[2]) / 3.0f, *r, *g, *b);
        }
    }
    *r += (c[0] - *r) * 0.7f, *g += (c[1] - *g) * 0.7f, *b += (c[2] - *b) * 0.7f;
}

/* (DepthDirt, ndirt.c) the same layers' mean colours by their share at p, without the light on them */
int nsmokeGroundMean(const R3DOBJ *o, int face, const float *p, float *rgb)
{
    const R3DFACE *f;
    LAYERSETUP s;
    float c2[3], share = 1.0f;
    int k;
    if (!o || !o->faces || face < 0 || face >= o->nFaces)
        return 0;
    f = &o->faces[face];
    matSortLayers(f->nLayers, f->tex, (const unsigned *)f->slot, &s);
    if (f->n < 3 || !nsmokeTexMean(s.tex[0], rgb))
        return 0;
    if (s.tex[1] && nsmokeTexMean(s.tex[1], c2)) {
        if (s.tex[8])
            share = 0.5f;
        else if (o->vcolor && o->verts) {
            float sum = 0.0f, a = 0.0f;
            for (k = 0; k < f->n; k++) {
                const float *q = o->verts[f->idx[k]];
                float d = 1.0f / ((q[0] - p[0]) * (q[0] - p[0]) + (q[2] - p[2]) * (q[2] - p[2]) + 0.01f);
                a += d * (float)((unsigned)o->vcolor[f->idx[k]] >> 24) / 255.0f, sum += d;
            }
            share = a / sum;
        }
        for (k = 0; k < 3; k++)
            rgb[k] = rgb[k] * share + c2[k] * (1.0f - share);
    }
    return 1;
}

/* n: the first run of puffs, 0 for the beams */
static void constants(const NRVEGENV *env, int n)
{
    CBSMOKE cb;
    int j;
    float w = nvegWind(), s;
    memset(&cb, 0, sizeof(cb));
    memcpy(cb.view, s_view, sizeof(cb.view));
    for (j = 0; j < 3; j++)         /* the eye: -T R^T */
        cb.eye[j] = -(s_view[12] * s_view[j * 4] + s_view[13] * s_view[j * 4 + 1] + s_view[14] * s_view[j * 4 + 2]);
    cb.eye[3] = nvegClock();
    cb.proj[0] = s_proj[0], cb.proj[1] = s_proj[5], cb.proj[2] = s_proj[10], cb.proj[3] = s_proj[14];
    cb.projO[0] = s_proj[8], cb.projO[1] = s_proj[9];
    cb.projO[2] = s_proj[10] != 0.0f ? fabsf(s_proj[14] / s_proj[10]) : 0.05f;
    memcpy(cb.sun, g_d8.tdSun, sizeof(g_d8.tdSun));
    s = sqrtf(cb.sun[0] * cb.sun[0] + cb.sun[1] * cb.sun[1] + cb.sun[2] * cb.sun[2]);
    if (s > 0.01f)
        for (j = 0; j < 3; j++)
            cb.sun[j] /= s;
    else
        cb.sun[1] = 1.0f;
    cb.sun[3] = weatherNight() ? 0.25f : weatherOvercast() ? 0.4f : 1.0f;
    cb.sunC[0] = 0.86f, cb.sunC[1] = 0.81f, cb.sunC[2] = 0.72f;
    cb.ambC[0] = 0.64f, cb.ambC[1] = 0.62f, cb.ambC[2] = 0.61f;     /* (the sky and the lit ground) */
    if (weatherOvercast() || weatherNight())    /* (the sky gives what the sun does not) */
        cb.ambC[0] = 0.72f, cb.ambC[1] = 0.74f, cb.ambC[2] = 0.77f;
    if (g_nrPass.fogOn && g_nrPass.fogMode) {
        float fogD;                 /* (the track's own fog colour: the pass state's is black after an added object) */
        unsigned fog = drvTrackFog(&fogD);
        cb.fogC[0] = (float)(fog >> 16 & 0xff) / 255.0f;
        cb.fogC[1] = (float)(fog >> 8 & 0xff) / 255.0f;
        cb.fogC[2] = (float)(fog & 0xff) / 255.0f;
        cb.fogC[3] = (float)(g_nrPass.fogMode <= 3 ? g_nrPass.fogMode : 3);
        cb.fogP[0] = g_nrPass.fogStart, cb.fogP[1] = g_nrPass.fogEnd, cb.fogP[2] = g_nrPass.fogDensity;
    }
    if (env->shadow && g_modern.shadows == SHADOWS_REALTIME) {
        cb.shP[0] = env->shadowFol ? 2.0f : 1.0f;
        cb.shP[2] = g_d8.shc.misc[0];
        cb.shP[3] = g_d8.shc.misc[1];
        memcpy(cb.shCasc, g_d8.shc.casc, sizeof(cb.shCasc));
        memcpy(cb.shCascB, g_d8.shc.cascB, sizeof(cb.shCascB));
        memcpy(cb.shVP, g_d8.xf.shadowVP, sizeof(cb.shVP));
    }
    cb.lamps[0] = (float)(g_d8.plCount > 0 ? g_d8.plCount : 0);
    cb.lamps[1] = 1.0f;
    cb.lamps[2] = g_d8.nightOn ? 1.0f : 0.0f;
    cb.tint[0] = cb.tint[1] = cb.tint[2] = 1.0f;
    if (g_d8.nightOn)
        memcpy(cb.tint, g_d8.nightAmb, 3 * sizeof(float));
    cb.wind[0] = 0.8944f, cb.wind[1] = 0.4472f, cb.wind[2] = w;
    cb.wind[3] = volumetrics() && g_d8.shc.stat[0] > 0.0f ? 1.0f : 0.0f;
    {
        const WEATHERDEF *wd = weatherDef();
        float fwd[3];
        /* Interim: the air's haze for the beams by the weather (no weather defines one): fog thick, rain and storm thin */
        cb.haze[0] = wd && wd->fog && !wd->rain && !wd->lamps ? 0.30f : wd && wd->rain ? 0.10f : 0.13f;
        for (j = 0; j < 3; j++)
            fwd[j] = s_view[j * 4 + 2];
        if (n > 0 && cb.sun[3] >= 0.9f && gridMake(env->ctx, s_puff, n, cb.sun, cb.eye, fwd)) {
            cb.haze[1] = 1.0f;
            memcpy(cb.gridM, s_gridM, sizeof(cb.gridM));
        }
    }
    cb.half2[0] = s_vp.TopLeftX, cb.half2[1] = s_vp.TopLeftY;
    cb.half2[2] = s_vp.TopLeftX + s_vp.Width - 1.0f, cb.half2[3] = s_vp.TopLeftY + s_vp.Height - 1.0f;
    ID3D11DeviceContext_UpdateSubresource(env->ctx, (ID3D11Resource *)s_cb, 0, NULL, &cb, 0, 0);
}

static struct { const char *name; char room[1024]; } s_gtBeam = {"Volumetrics (lamp beams)", {0}};
static struct { const char *name; char room[1024]; } s_gt = {"DepthParticles (puffs)", {0}};

/* the constants, the maps, the samplers and the states of every pass here */
static void bindAll(const NRVEGENV *env)
{
    ID3D11DeviceContext *ctx = env->ctx;
    ID3D11ShaderResourceView *srv[5];
    ID3D11SamplerState *smp[3];
    ID3D11Buffer *pl = NULL;
    NRATMOENV ae;
    nrAtmoEnv(&ae);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 13, 1, &s_cb);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 13, 1, &s_cb);
    ID3D11DeviceContext_PSGetConstantBuffers(ctx, 7, 1, &pl);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 7, 1, &pl);
    if (pl)
        ID3D11Buffer_Release(pl);
    srv[0] = s_volSrv, srv[1] = env->shadow, srv[2] = ae.shadow[1], srv[3] = env->shadowFol, srv[4] = s_gridSrv;
    ID3D11DeviceContext_VSSetShaderResources(ctx, 36, 5, srv);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 36, 5, srv);
    smp[0] = s_gridSmp, smp[1] = s_volSmp, smp[2] = s_shSmp;
    ID3D11DeviceContext_VSSetSamplers(ctx, 13, 3, smp);
    ID3D11DeviceContext_PSSetSamplers(ctx, 13, 3, smp);
    ID3D11DeviceContext_RSSetState(ctx, s_rs);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, s_ds, 0);
}

static void unbindAll(ID3D11DeviceContext *ctx)
{
    ID3D11ShaderResourceView *none[5] = {NULL, NULL, NULL, NULL, NULL};
    ID3D11DeviceContext_VSSetShaderResources(ctx, 36, 5, none);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 36, 5, none);
}

int nsmokeBeamsOn(void)
{
    return g_modern.depthParticles && volumetrics() && g_d8.nightOn && g_d8.plCount > 0;
}

/* the beams' picture, of half the view's size (made again only when a larger view comes) */
static int halfMake(ID3D11Device *dev, UINT w, UINT h)
{
    D3D11_TEXTURE2D_DESC td;
    if (s_halfRtv && w <= s_halfW && h <= s_halfH)
        return 1;
    RELEASE(s_halfRtv, ID3D11RenderTargetView);
    RELEASE(s_halfSrv, ID3D11ShaderResourceView);
    RELEASE(s_half, ID3D11Texture2D);
    s_halfW = w > s_halfW ? w : s_halfW, s_halfH = h > s_halfH ? h : s_halfH;
    memset(&td, 0, sizeof(td));
    td.Width = s_halfW, td.Height = s_halfH;
    td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_R11G11B10_FLOAT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    return SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &s_half)) &&
           SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)s_half, NULL, &s_halfRtv)) &&
           SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)s_half, NULL, &s_halfSrv));
}

void nsmokeBeams(void)
{
    static const float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    NRVEGENV env;
    D3D11_VIEWPORT vp, hv;
    ID3D11RenderTargetView *rt = NULL;
    ID3D11DepthStencilView *ds = NULL;
    UINT one = 1;
    if (!s_open || !nrVegEnv(&env) ||
        !halfMake(env.dev, (UINT)ceilf(s_vp.Width * 0.5f), (UINT)ceilf(s_vp.Height * 0.5f)))
        return;
    constants(&env, 0);
    ID3D11DeviceContext_RSGetViewports(env.ctx, &one, &vp);
    ID3D11DeviceContext_RSSetViewports(env.ctx, 1, &s_vp);
    nvegTimerBegin(&s_gtBeam, env.dev, env.ctx);
    ID3D11DeviceContext_IASetInputLayout(env.ctx, NULL);
    bindAll(&env);
    ID3D11DeviceContext_OMSetBlendState(env.ctx, s_bsAdd, NULL, 0xffffffffu);
    ID3D11DeviceContext_VSSetShader(env.ctx, s_vsBeam, NULL, 0);
    ID3D11DeviceContext_PSSetShader(env.ctx, s_psBeam, NULL, 0);
    hv = s_vp;
    hv.TopLeftX = hv.TopLeftY = 0.0f, hv.Width *= 0.5f, hv.Height *= 0.5f;
    ID3D11DeviceContext_OMGetRenderTargets(env.ctx, 1, &rt, &ds);
    ID3D11DeviceContext_ClearRenderTargetView(env.ctx, s_halfRtv, zero);
    ID3D11DeviceContext_OMSetRenderTargets(env.ctx, 1, &s_halfRtv, NULL);
    ID3D11DeviceContext_RSSetViewports(env.ctx, 1, &hv);
    ID3D11DeviceContext_DrawInstanced(env.ctx, 54, (UINT)g_d8.plCount, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(env.ctx, 1, &rt, ds);
    ID3D11DeviceContext_RSSetViewports(env.ctx, 1, &s_vp);
    ID3D11DeviceContext_OMSetDepthStencilState(env.ctx, s_dsOff, 0);
    ID3D11DeviceContext_PSSetShaderResources(env.ctx, 36, 1, &s_halfSrv);
    ID3D11DeviceContext_VSSetShader(env.ctx, s_vsJoin, NULL, 0);
    ID3D11DeviceContext_PSSetShader(env.ctx, s_psJoin, NULL, 0);
    ID3D11DeviceContext_Draw(env.ctx, 3, 0);
    if (rt)
        ID3D11RenderTargetView_Release(rt);
    if (ds)
        ID3D11DepthStencilView_Release(ds);
    unbindAll(env.ctx);
    nvegTimerEnd(&s_gtBeam, env.ctx, g_d8.plCount);
    ID3D11DeviceContext_RSSetViewports(env.ctx, 1, &vp);
    nrVegDone();
}

/* the puffs' picture of half the view's size, with an alpha (made again only when a larger view comes) */
static int puffHalfMake(ID3D11Device *dev, UINT w, UINT h)
{
    D3D11_TEXTURE2D_DESC td;
    if (s_phRtv && w <= s_phW && h <= s_phH)
        return 1;
    RELEASE(s_phRtv, ID3D11RenderTargetView);
    RELEASE(s_phSrv, ID3D11ShaderResourceView);
    RELEASE(s_ph, ID3D11Texture2D);
    s_phW = w > s_phW ? w : s_phW, s_phH = h > s_phH ? h : s_phH;
    memset(&td, 0, sizeof(td));
    td.Width = s_phW, td.Height = s_phH;
    td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    return SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &s_ph)) &&
           SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)s_ph, NULL, &s_phRtv)) &&
           SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)s_ph, NULL, &s_phSrv));
}

/* (2027-01-02, GitHub issue 12: 8 .. 9 ms beside a hatch) puffs right before the eye cover the view many times over: they are
 * soft there, so they are drawn in half the size and laid over the scene by its depth */
#define HALF_COVER 0.8f

void nsmokeFlush(void)
{
    static const float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    ID3D11RenderTargetView *rt = NULL;
    ID3D11DepthStencilView *ds = NULL;
    D3D11_VIEWPORT hv;
    int half;
    NRVEGENV env;
    ID3D11DeviceContext *ctx;
    D3D11_MAPPED_SUBRESOURCE m;
    D3D11_VIEWPORT vp;
    UINT stride = sizeof(PUFF), offset = 0, one = 1;
    int n = s_n;
    float cover = s_cover;
    s_n = 0;
    s_cover = 0.0f;
    if (!n || !s_open || !nrVegEnv(&env))
        return;
    ctx = env.ctx;
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s_vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return;
    memcpy(m.pData, s_puff, (size_t)n * sizeof(PUFF));
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s_vb, 0);
    if (!s_cbSet) {
        constants(&env, n);
        s_cbSet = 1;
    }
    ID3D11DeviceContext_RSGetViewports(ctx, &one, &vp);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &s_vp);
    nvegTimerBegin(&s_gt, env.dev, ctx);
    ID3D11DeviceContext_IASetInputLayout(ctx, s_il);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &s_vb, &stride, &offset);
    bindAll(&env);
    ID3D11DeviceContext_OMSetBlendState(ctx, s_bs, NULL, 0xffffffffu);
    if (!weatherNight() && !weatherOvercast()) {
        ID3D11DeviceContext_VSSetShader(ctx, s_vsShade, NULL, 0);
        ID3D11DeviceContext_PSSetShader(ctx, s_psShade, NULL, 0);
        ID3D11DeviceContext_DrawInstanced(ctx, 54, (UINT)n, 0, 0);
    }
    half = cover > HALF_COVER && puffHalfMake(env.dev, (UINT)ceilf(s_vp.Width * 0.5f), (UINT)ceilf(s_vp.Height * 0.5f));
    ID3D11DeviceContext_VSSetShader(ctx, volumetrics() ? s_vsVol : s_vs, NULL, 0);
    if (!half) {
        ID3D11DeviceContext_PSSetShader(ctx, volumetrics() ? s_psVol : s_ps, NULL, 0);
        ID3D11DeviceContext_DrawInstanced(ctx, 54, (UINT)n, 0, 0);
    } else {
        hv = s_vp;
        hv.TopLeftX = hv.TopLeftY = 0.0f, hv.Width *= 0.5f, hv.Height *= 0.5f;
        ID3D11DeviceContext_PSSetShader(ctx, volumetrics() ? s_psVolHalf : s_psHalf, NULL, 0);
        ID3D11DeviceContext_OMGetRenderTargets(ctx, 1, &rt, &ds);
        ID3D11DeviceContext_ClearRenderTargetView(ctx, s_phRtv, zero);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &s_phRtv, NULL);
        ID3D11DeviceContext_OMSetBlendState(ctx, s_bsHalf, NULL, 0xffffffffu);
        ID3D11DeviceContext_RSSetViewports(ctx, 1, &hv);
        ID3D11DeviceContext_DrawInstanced(ctx, 54, (UINT)n, 0, 0);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rt, ds);
        ID3D11DeviceContext_OMSetBlendState(ctx, s_bs, NULL, 0xffffffffu);
        ID3D11DeviceContext_RSSetViewports(ctx, 1, &s_vp);
        ID3D11DeviceContext_PSSetShaderResources(ctx, 36, 1, &s_phSrv);
        ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
        ID3D11DeviceContext_OMSetDepthStencilState(ctx, s_dsOff, 0);
        ID3D11DeviceContext_VSSetShader(ctx, s_vsJoin, NULL, 0);
        ID3D11DeviceContext_PSSetShader(ctx, s_psJoinPuffs, NULL, 0);
        ID3D11DeviceContext_Draw(ctx, 3, 0);
        if (rt)
            ID3D11RenderTargetView_Release(rt);
        if (ds)
            ID3D11DepthStencilView_Release(ds);
    }
    unbindAll(ctx);
    nvegTimerEnd(&s_gt, ctx, n);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    nrVegDone();
}

#else
typedef int nsmoke_c_unused;        /* (the Vulkan build: nothing here) */
#endif
