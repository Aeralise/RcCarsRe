/* nrdeform.h - ([Surfaces] DepthTracks; native renderer only, not in the original) the wheels' shared deformation map of the
 * ground around the camera; included by nrd3d11.c after nrdepthfx.h.
 *
 * Three textures over the world's xz plane, wrapped (a world point has one fixed texel, the window moves with the
 * camera and only the strip that comes into it is made again):
 *   height  4096 x 4096, 1 cm: the pressed depth (r) and the raised rim (g) in metres
 *   expiry  the same size: when the last print there ends (s / 4096)
 *   tread   4096 x 4096, 2.5 mm: the newest print's tread (r) and its strength (g)
 *   dirt    4096 x 4096, 1 cm (TrackDirt): what the tyres left on hard ground: its colour x its amount, the amount (a)
 * Every wheel's way of a frame is one quad (cartrace.c -> d8RutStamp). It is blended in, never overwritten: the floor goes
 * a share of the way to the surface's limit (so the same line driven again gets deeper, less each time), an older rim
 * under the wheel is flattened, the displaced ground is added to the rim beside it and fills a little of an older track
 * there; every share falls off softly to the side, so crossing tracks run into each other without a cut.
 * The ground's own pixel shader (nrmathlsl.h, dm*) follows the view ray through that relief: floor, walls and rims hide
 * each other. The ground's triangles are not moved: no cracks, no holes; what is missing is a rim's outline against
 * another object (a wheel, the sea). (Written depths were tried: with MSAA they are one a pixel, and the ground's further
 * passes, tested per sample, failed on them: the sand got darker.) Physics never sees any of it.
 * Outside the window the strips' ruts (nrdepthfx.h) stay; both fade over the window's border. */

#define DM_N 4096                   /* the height map's side (texels) */
#define DM_TN 4096                  /* the tread map's */
#define DM_SIZE 40.96f              /* the windows' sides (m) */
#define DM_TSIZE 10.24f
#define DM_SNAP 0.64f               /* the window moves in such steps (m) */
#define DM_OCC 128
#define DM_BANDS 32                 /* the ageing goes over the map in so many frames */
#define DM_QUEUE 4096
#define DM_CLOCK 4096.0f            /* the expiry's unit (s) */

typedef struct DMVERT {
    float p[2], x, y;               /* the world's x, z; metres to the side of the tyre's middle, along the way */
    float a[4];                     /* the share, the depth limit, the rim's limit, dryness */
    float b[4];                     /* half the tread's width, turns per metre, slipping, the tread's slice */
    float c[2];                     /* the expiry, straw */
} DMVERT;

typedef struct DMSET {              /* a view's maps */
    ID3D11Texture2D *tex[4];
    ID3D11ShaderResourceView *srv[4];
    ID3D11RenderTargetView *rtv[4];
    int state, valid, next;         /* made; filled; the queue's first stamp not yet drawn */
    int frame;                      /* the frame it was used in last */
    float c[2];                     /* the window's middle (x, z) */
    float aged[DM_BANDS];           /* when each band was aged last */
    int band;
    unsigned char occ[DM_OCC * DM_OCC];     /* where prints lie, in cells of 32 cm (wrapping like the map): the ground's shader */
    ID3D11Texture2D *occTex;                /* skips the relief elsewhere (t34) */
    ID3D11ShaderResourceView *occSrv;
    int occNew;
} DMSET;

static DMSET s_dm[2];               /* (split screen: one per view) */
/* every print, kept until its time is over (dmLogAdd): the window's part that the camera left and comes back to is drawn again */
#define DM_LOG 131072               /* pieces of up to 40 cm: some 10 minutes of a full field */
#define DM_BLOCK 256
static D8RUTSTAMP *s_dmLog;         /* left: the end on s_dmNow's clock */
static float s_dmBox[DM_LOG / DM_BLOCK][4];     /* each block's least x, z, greatest x, z */
static int s_dmLogN, s_dmLogAt;
static D8RUTSTAMP s_dmQ[DM_QUEUE], s_dmSeg[DM_QUEUE];
static int s_dmQn, s_dmSegN;
static int s_dmView, s_dmFrame = -1;    /* the view being drawn (0, 1), its frame */
static const DMSET *s_dmBound;      /* the maps the ground's shader reads now (the constants name their window) */
static float s_dmNow = 1.0f;        /* the tracks' clock (s, the game's time) */
static int s_dmClear, s_dmState;
static ID3D11VertexShader *s_dmVs, *s_dmVsF;
static ID3D11PixelShader *s_dmPs[6];    /* height, expiry, tread, clear, ageing, dirt */
#define DM_MAPS (g_modern.trackDirt ? 4 : 3)
static ID3D11InputLayout *s_dmLayout;
static ID3D11Buffer *s_dmVb, *s_dmCb;
static ID3D11BlendState *s_dmBlend[4];  /* two shares (height), the later one (expiry), one share (tread), the dirt over the older */
static ID3D11DepthStencilState *s_dmNoZ;
static ID3D11RasterizerState *s_dmRaster;
#define DM_MAXV (DM_QUEUE * 6)

static const char s_dmShader[] =
    "cbuffer DmCb : register(b12) { float4 win; float4 old; float4 age; };\n"  /* win, old: the middle, half the side, 1 / side */
    "Texture2DArray<float> tread : register(t16); SamplerState dfSmp : register(s8); Texture2D<float> expiry : register(t17);\n"
    "struct VI { float4 p : POSITION; float4 a : TEXCOORD0; float4 b : TEXCOORD1; float2 c : TEXCOORD2; };\n"
    "struct VO { float4 pos : SV_Position; float4 p : TEXCOORD0; float4 a : TEXCOORD1; float4 b : TEXCOORD2; float2 c : TEXCOORD3; };\n"
    /* (nine copies: a quad over the map's seam lands on both of its sides) */
    "VO vsdm(VI i, uint n : SV_InstanceID) { VO o; float2 k = i.p.xy * win.w - floor(win.xy * win.w) + float2((int)(n % 3) - 1, (int)(n / 3) - 1);\n"
    "  o.pos = float4(k.x * 2 - 1, 1 - k.y * 2, 0.5, 1); o.p = i.p; o.a = i.a; o.b = i.b; o.c = i.c; return o; }\n"
    "float4 vsdmf(uint n : SV_VertexID) : SV_Position { float2 q = float2(n & 1, n >> 1); return float4(q.x * 2 - 1, lerp(age.z, age.w, q.y), 0.5, 1); }\n"
    "float h2(float2 p) { uint n = (uint)(int)p.x * 1597334677u ^ (uint)(int)p.y * 3812015801u;\n"
    "  n = (n ^ (n >> 15)) * 0x2c1b3c6du; n = (n ^ (n >> 12)) * 0x297a2d39u; n ^= n >> 15; return (float)(n >> 8) / 16777216.0; }\n"
    "float ns(float2 p) { float2 c = floor(p), f = p - c; f = f * f * (3 - 2 * f);\n"
    "  return lerp(lerp(h2(c), h2(c + float2(1, 0)), f.x), lerp(h2(c + float2(0, 1)), h2(c + 1), f.x), f.y); }\n"
    "void inside(VO i) { float2 d = abs(i.p.xy - win.xy); if (max(d.x, d.y) > win.z) discard;\n"
    "  d = abs(i.p.xy - old.xy); if (old.z > 0 && max(d.x, d.y) <= old.z) discard; }\n"
    /* where across the track: x the floor's share, y the way up the wall, z the rim's fall-off outwards */
    "float3 across(VO i, out float top) {\n"
    "  float dry = i.a.w, sd = i.p.z < 0 ? 17.3 : 3.1, y = i.p.w;\n"
    "  float e = abs(i.p.z) - i.b.x + (ns(float2(y * 23, sd)) * 0.65 + ns(float2(y * 61, sd + 5)) * 0.35 - 0.5) * lerp(0.003, 0.014, dry);\n"
    "  float in0 = lerp(0.003, 0.012, dry), wl = lerp(0.011, 0.03, dry), wide = lerp(0.032, 0.055, dry);\n"
    "  top = 0.55 + 0.9 * ns(float2(y * 27 + 9, sd * 2)); e += in0; wl += in0;\n"
    "  float s = smoothstep(0, wl, e), f = 1 - smoothstep(wl * 0.8, wl + wide, e);\n"
    "  return float3(1 - s, s, f);\n"
    "}\n"
    /* (c.y 4: a dog's paw, p.zw from its middle in units of half its width: x the pressed share - the pad, four toes -, y the
     * snow pushed up around it) */
    "float2 pawAt(VO i) {\n"
    "  float2 q = i.p.zw / i.b.x + (float2(ns(i.p.xy * 90), ns(i.p.xy * 90 + 7)) - 0.5) * 0.16; q.x = abs(q.x);\n"
    "  float d = min(length((q - float2(0, -0.38)) / float2(0.62, 0.46)), min(length((q - float2(0.27, 0.62)) / float2(0.25, 0.36)), length((q - float2(0.76, 0.2)) / float2(0.25, 0.34))));\n"
    "  return float2(1 - smoothstep(0.75, 1.2, d), smoothstep(0.9, 1.2, d) * (1 - smoothstep(1.2, 1.9, d))); }\n"
    "struct DO { float4 c : SV_Target0; float4 a : SV_Target1; };\n"
    "DO psheight(VO i) { inside(i); DO o;\n"
    "  if (i.c.y > 3.5) { float2 w = pawAt(i); o.c = float4(i.a.y * w.x, i.a.z * w.y, 0, 0); o.a = float4(saturate(i.a.x * 1.4) * max(w.x, w.y * 0.5).xx, 0, 0); return o; }\n"
    "  if (i.c.y > 2.5) discard; float top; float3 w = across(i, top); float k = i.a.x;\n"
    /* (c.y 2: the heap a locked wheel has pushed) */
    "  if (i.c.y > 1.5) { float q = i.p.z / i.b.x, dm = saturate(1.15 - q * q + (ns(i.p.zw * 70) - 0.5) * 0.5) * saturate(k * 1.2);\n"
    "    o.c = float4(0, i.a.z * (0.7 + 0.6 * ns(i.p.zw * 95 + 3)), 0, 0); o.a = float4(dm, dm, 0, 0); return o; }\n"
    /* the depth: to the limit on the floor; beside it the pushed ground fills an older track a little. The rim: gone
     * under the wheel, raised beside it, crumbs on a dry one */
    "  float crumb = i.a.w * (ns(i.p.zw * 95) - 0.5) * 0.4;\n"
    "  o.c = float4(i.a.y * w.x, i.a.z * top * (1 + crumb), 0, 0) ; o.c.y *= smoothstep(0.1, 0.9, w.y);\n"
    "  o.a = float4(k * lerp(0.35 * w.z, 1, w.x), lerp(k * 0.85 * w.z, saturate(k * 2.5), w.x), 0, 0); return o; }\n"
    "float4 psexpiry(VO i) : SV_Target { inside(i); if (i.c.y > 3.5) { if (dot(pawAt(i), 1) < 0.05 || i.a.x < 0.02) discard; return i.c.x; } if (i.c.y > 2.5) discard; float top; float3 w = across(i, top); if (w.z < 0.08 || i.a.x < 0.02) discard; return i.c.x; }\n"
    "float4 pstread(VO i) : SV_Target { float hw = i.b.x, x = i.p.z, y = i.p.w, s;\n"
    "  if (i.c.y > 3.5) { inside(i); return float4(0.5, 0, 0, saturate(i.a.x * 1.5) * pawAt(i).x); }\n"
    "  if (i.c.y > 1.5 && i.c.y < 2.5) { inside(i); return float4(0.5, 0, 0, saturate(i.a.x * 1.5) * (abs(x) < hw ? 1 : 0)); }\n"
    "  s = tread.SampleBias(dfSmp, float3((i.b.y < 0 ? -1 : 1) * x / hw * 0.5 + 0.5, -y * i.b.y, max(i.b.w, 0)), i.a.w);\n"
    "  s = 1 - s; if (i.b.w < 0) s = 0.5 + 0.5 * sin(y * 785) * sin(x * 628);\n"
    "  if (i.c.y > 0 && i.c.y < 2.5) { float2 d = float2(ddx(i.p.w) / ddx(i.p.x), ddy(i.p.w) / ddy(i.p.y)); s = frac(atan2(d.y, d.x) / 3.14159265 + 1); }\n"  /* (straw: the way's direction, nrmathlsl.h) */
    "  inside(i); float top; float3 w = across(i, top); float inF = saturate((hw - abs(x)) / 0.008);\n"
    "  return float4(s, inF * (1 - 0.85 * i.b.z) * lerp(1, 0.7, i.a.w), 0, (inF > 0 ? 1 : w.z) * saturate(i.a.x * 4)); }\n"
    "float4 psdirt(VO i) : SV_Target { inside(i); if (i.c.y < 2.5 || i.c.y > 3.5) discard;\n"
    "  return float4(i.a.yzw, saturate(i.a.x) * saturate((i.b.x + 0.004 - abs(i.p.z)) / 0.01)); }\n"
    "float4 psclear(VO i) : SV_Target { return 0; }\n"
    /* the ageing (old.w: how long it takes): the last quarter of the life fades to nothing (0x52fe70's fade), as the ratio since the last visit */
    "DO psage(float4 pos : SV_Position) { float e = expiry.Load(int3(pos.xy, 0)) * 4096.0; DO o; o.c = 0;\n"
    "  float f1 = saturate((e - age.x) / old.w), f0 = saturate((e - age.y) / old.w); o.a = f1 >= 1 ? 0 : 1 - f1 / max(f0, 1e-4); return o; }\n";

static int dmMake(void)
{
    static const D3D11_INPUT_ELEMENT_DESC el[4] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    static const char *const name[6] = {"psheight", "psexpiry", "pstread", "psclear", "psage", "psdirt"};
    D3D11_BUFFER_DESC bd;
    D3D11_BLEND_DESC bl;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_RASTERIZER_DESC rd;
    ID3DBlob *vs;
    char e[8];
    int i, ok;
    if (s_dmState)
        return s_dmState > 0;
    s_dmState = -1;
    if (!s_shArrayCmp || (platGetEnv("RCCARSRE_DMAP", e, sizeof(e)) && e[0] == '0'))    /* (a test aid: the strips only) */
        return 0;
    vs = compileHlsl(s_dmShader, sizeof(s_dmShader) - 1, "vsdm", "vs_4_0");
    ok = vs &&
         SUCCEEDED(ID3D11Device_CreateVertexShader(s_dev, ID3D10Blob_GetBufferPointer(vs), ID3D10Blob_GetBufferSize(vs),
                                                   NULL, &s_dmVs)) &&
         SUCCEEDED(ID3D11Device_CreateInputLayout(s_dev, el, 4, ID3D10Blob_GetBufferPointer(vs),
                                                  ID3D10Blob_GetBufferSize(vs), &s_dmLayout));
    if (vs)
        ID3D10Blob_Release(vs);
    if (!ok || !(s_dmVsF = (ID3D11VertexShader *)passShader(s_dmShader, "vsdmf", "vs_4_0", 0)))
        return 0;
    for (i = 0; i < 6; i++)
        if (!(s_dmPs[i] = (ID3D11PixelShader *)passShader(s_dmShader, name[i], "ps_4_0", 0)))
            return 0;
    memset(&bd, 0, sizeof(bd));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.ByteWidth = DM_MAXV * sizeof(DMVERT);
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_dmVb)))
        return 0;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.ByteWidth = 48;
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, NULL, &s_dmCb)))
        return 0;
    memset(&dd, 0, sizeof(dd));
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    if (FAILED(ID3D11Device_CreateDepthStencilState(s_dev, &dd, &s_dmNoZ)) ||
        FAILED(ID3D11Device_CreateRasterizerState(s_dev, &rd, &s_dmRaster)))
        return 0;
    for (i = 0; i < 4; i++) {
        memset(&bl, 0, sizeof(bl));
        bl.RenderTarget[0].BlendEnable = TRUE;
        bl.RenderTarget[0].SrcBlend = i == 0 ? D3D11_BLEND_SRC1_COLOR : i == 1 ? D3D11_BLEND_ONE : D3D11_BLEND_SRC_ALPHA;
        bl.RenderTarget[0].DestBlend = i == 0 ? D3D11_BLEND_INV_SRC1_COLOR
                                              : i == 1 ? D3D11_BLEND_ONE : D3D11_BLEND_INV_SRC_ALPHA;
        bl.RenderTarget[0].BlendOp = i == 1 ? D3D11_BLEND_OP_MAX : D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bl.RenderTarget[0].DestBlendAlpha = i == 3 ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_ZERO;
        bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(ID3D11Device_CreateBlendState(s_dev, &bl, &s_dmBlend[i])))
            return 0;
    }
    s_dmState = 1;
    return 1;
}

static int dmSetMake(DMSET *d)
{
    static const DXGI_FORMAT fmt[4] = {DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R16_UNORM, DXGI_FORMAT_R8G8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM};
    D3D11_TEXTURE2D_DESC td;
    int i;
    if (d->state)
        return d->state > 0;
    d->state = -1;
    for (i = 0; i < DM_MAPS; i++) {
        memset(&td, 0, sizeof(td));
        td.Width = td.Height = i == 2 ? DM_TN : DM_N;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = fmt[i];
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &d->tex[i])) ||
            FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)d->tex[i], NULL, &d->srv[i])) ||
            FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)d->tex[i], NULL, &d->rtv[i])))
            return 0;
    }
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = DM_OCC;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &d->occTex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)d->occTex, NULL, &d->occSrv)))
        return 0;
    d->state = 1;
    logMsg("native: deformation map ready (%i x %i, tread %i x %i)", DM_N, DM_N, DM_TN, DM_TN);
    return 1;
}

static void dmRelease(void)
{
    int i, k;
    for (k = 0; k < 2; k++) {
        for (i = 0; i < 4; i++) {
            RELEASE(s_dm[k].srv[i], ID3D11ShaderResourceView);
            RELEASE(s_dm[k].rtv[i], ID3D11RenderTargetView);
            RELEASE(s_dm[k].tex[i], ID3D11Texture2D);
        }
        RELEASE(s_dm[k].occSrv, ID3D11ShaderResourceView);
        RELEASE(s_dm[k].occTex, ID3D11Texture2D);
        memset(&s_dm[k], 0, sizeof(s_dm[k]));
    }
    if (s_dmLog)
        memFree(s_dmLog);
    s_dmLog = NULL, s_dmLogN = s_dmLogAt = 0;
    for (i = 0; i < 6; i++)
        RELEASE(s_dmPs[i], ID3D11PixelShader);
    for (i = 0; i < 4; i++)
        RELEASE(s_dmBlend[i], ID3D11BlendState);
    RELEASE(s_dmNoZ, ID3D11DepthStencilState);
    RELEASE(s_dmRaster, ID3D11RasterizerState);
    RELEASE(s_dmVs, ID3D11VertexShader);
    RELEASE(s_dmVsF, ID3D11VertexShader);
    RELEASE(s_dmLayout, ID3D11InputLayout);
    RELEASE(s_dmVb, ID3D11Buffer);
    RELEASE(s_dmCb, ID3D11Buffer);
    s_dmState = 0;
}

/* ---- the snow's prints, kept for the minutes until the falling snow has filled them (the strips' ring is far too short) ---- */

static float s_dmFill = 140.0f;     /* a snow print softens over its last so many seconds: 78 % of the weather's trackFill */

static void dmLogBox(int i, const D8RUTSTAMP *s)
{
    float *b = s_dmBox[i / DM_BLOCK];
    int k;
    if (i % DM_BLOCK == 0 && s->a.p[0] == s_dmLog[i].a.p[0] && s->a.p[2] == s_dmLog[i].a.p[2])
        b[0] = b[1] = 1e9f, b[2] = b[3] = -1e9f;    /* (a block begins again) */
    for (k = 0; k < 2; k++) {
        const D8RUTEND *e = k ? &s->b : &s->a;
        float r = e->half + 0.1f;
        b[0] = e->p[0] - r < b[0] ? e->p[0] - r : b[0], b[1] = e->p[2] - r < b[1] ? e->p[2] - r : b[1];
        b[2] = e->p[0] + r > b[2] ? e->p[0] + r : b[2], b[3] = e->p[2] + r > b[3] ? e->p[2] + r : b[3];
    }
}

static void dmLogAdd(const D8RUTSTAMP *s)
{
    int k, i;
    if (!s_dmLog && !(s_dmLog = (D8RUTSTAMP *)memAlloc(sizeof(D8RUTSTAMP) * DM_LOG)))
        return;
    if (s->kind[1] >= 4)
        s_dmFill = s->left > 2.0f ? s->left * 0.78f : 1.5f;
    /* (the wheel's last piece goes on while it is short and straight) */
    for (k = 1; k <= 64 && k <= s_dmLogN; k++) {
        D8RUTSTAMP *l = &s_dmLog[i = (s_dmLogAt - k + DM_LOG) % DM_LOG];
        float dx = s->b.p[0] - l->a.p[0], dz = s->b.p[2] - l->a.p[2];
        if (l->b.p[0] != s->a.p[0] || l->b.p[2] != s->a.p[2])
            continue;
        if (dx * dx + dz * dz < 0.16f && l->kind[0] == s->kind[1] && l->kind[1] == s->kind[1] && s->kind[1] != 5 && s->kind[1] != 7 && l->slice == s->slice &&
            l->a.side[0] * s->b.side[0] + l->a.side[1] * s->b.side[1] + l->a.side[2] * s->b.side[2] > 0.998f &&
            fabsf(l->a.slip - s->b.slip) < 0.2f) {
            l->b = s->b, l->depth[1] = s->depth[1], l->left = s_dmNow + s->left;
            dmLogBox(i - i % DM_BLOCK + 1, l);
            return;
        }
        break;
    }
    i = s_dmLogAt;
    s_dmLog[i] = *s;
    s_dmLog[i].left = s_dmNow + s->left;
    dmLogBox(i, s);
    s_dmLogAt = (i + 1) % DM_LOG;
    s_dmLogN += s_dmLogN < DM_LOG;
}

static int dmHits(const float *b, const float *c, float h)
{
    return b[0] < c[0] + h && b[2] > c[0] - h && b[1] < c[1] + h && b[3] > c[1] - h;
}

static int dmWithin(const float *b, const float *c, float h)
{
    return b[0] > c[0] - h && b[2] < c[0] + h && b[1] > c[1] - h && b[3] < c[1] + h;
}

/* ---- the front end (nd8compat.c) ---- */

void nrDfxStampReset(void)
{
    s_dmClear = 1;
    s_dmQn = s_dmSegN = 0;
    s_dmLogN = s_dmLogAt = 0;
    s_dm[0].next = s_dm[1].next = 0;
}

void nrDfxStampClock(float dt)
{
    s_dmNow += dt;
    if (s_dmNow > DM_CLOCK - 700.0f) {  /* (over an hour: the expiry's range is used up, the prints begin anew) */
        s_dmNow = 1.0f;
        nrDfxStampReset();
    }
}

void nrDfxStamp(const D8RUTSTAMP *s, int again)
{
    if (again)                      /* (a strip's piece: dmLogAdd has it, and it would be pressed in twice) */
        return;
    if (s_dmQn < DM_QUEUE)
        s_dmQ[s_dmQn++] = *s;
    dmLogAdd(s);
}

/* the view's window for its ground and strips: the middle (x, z), half the side, 1 / the sides, half the tread's; 0: none */
int nrDfxDeform(float *win)
{
    const DMSET *d = s_dmBound;
    if (!d || !d->valid || s_dmClear || g_d8.offTarget)
        return 0;
    win[0] = d->c[0], win[1] = d->c[1], win[2] = DM_SIZE * 0.5f, win[3] = 1.0f;
    win[4] = 1.0f / DM_SIZE, win[5] = 1.0f / DM_TSIZE, win[6] = DM_TSIZE * 0.5f, win[7] = 0.0f;
    return 1;
}

/* ---- the drawing ---- */

static void dmBind(const DMSET *d)
{
    s_dmBound = d;
    ID3D11ShaderResourceView *v[4] = {NULL, NULL, NULL, NULL};
    if (d->valid)
        v[0] = d->srv[0], v[1] = d->srv[2], v[2] = d->occSrv, v[3] = d->srv[3];
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 32, 4, v);
}

static void dmFrameBind(void)
{
    dmBind(&s_dm[0]);
}

static DMVERT *dmPut(DMVERT *v, const D8RUTSTAMP *s)
{
    static const int tri[6][2] = {{0, -1}, {1, -1}, {1, 1}, {0, -1}, {1, 1}, {0, 1}};
    int k;
    for (k = 0; k < 6; k++, v++) {
        const D8RUTEND *e = tri[k][0] ? &s->b : &s->a;
        float D = s->depth[tri[k][0]], x = (e->half + 0.075f) * (float)tri[k][1], g;
        int kind = s->kind[tri[k][0]];
        g = kind == 0 ? 1.0f : kind >= 4 ? 0.6f : 0.0f;     /* (snow (4, a heap 5): between dry and wet sand) */
        /* the limits by the ground (never so deep that the wheel, which stays where the physics has it, hovers) */
        D *= kind >= 4 ? 1.0f : kind == 3 ? 0.45f : kind == 0 ? 1.3f : 1.25f;
        D = D > e->half * 0.5f ? e->half * 0.5f : D;
        v->p[0] = e->p[0] + e->side[0] * x, v->p[1] = e->p[2] + e->side[2] * x;
        v->x = x, v->y = e->way;
        v->a[0] = (e->strength < 0.5f ? e->strength : 0.25f + 0.5f * e->strength) * (kind == 0 ? 1.1f : 0.85f) * (1.0f + 0.5f * e->slip);
        v->a[0] = v->a[0] > 0.9f ? 0.9f : v->a[0];
        if (kind >= 4 && s->left < s_dmFill)     /* (redrawn: as far as it is filled by now) */
            v->a[0] *= s->left / s_dmFill;
        else if (kind < 4 && s->left < 15.0f)
            v->a[0] *= s->left / 15.0f;
        v->a[1] = D * (1.0f + 0.3f * e->slip);
        v->a[2] = D * (kind == 3 ? 0.0f : kind == 0 ? 0.75f : 0.6f);
        v->a[3] = g;
        v->b[0] = e->half, v->b[1] = e->turn, v->b[2] = e->slip, v->b[3] = (float)s->slice;
        v->c[0] = (s_dmNow + s->left) / DM_CLOCK, v->c[1] = kind == 3 ? 1.0f : kind == 5 ? 2.0f : kind == 7 ? 4.0f : 0.0f;
        if (kind == 5)              /* (a heap: its height, no floor) */
            v->a[2] = D;
        if (kind == 6) {            /* (dirt: how much of it, its colour) */
            v->a[0] = e->strength * (s->left < 15.0f ? s->left / 15.0f : 1.0f);
            memcpy(&v->a[1], s->rgb, 12);
            v->c[1] = 3.0f;
        }
    }
    return v;
}

static int dmUpload(const D8RUTSTAMP *s, int n)
{
    D3D11_MAPPED_SUBRESOURCE m;
    DMVERT *v;
    int i;
    if (n <= 0 || FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_dmVb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
        return 0;
    for (i = 0, v = (DMVERT *)m.pData; i < n; i++)
        v = dmPut(v, &s[i]);
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_dmVb, 0);
    return n * 6;
}

static void dmTarget(const DMSET *d, int t, const float *cb)
{
    D3D11_VIEWPORT vp;
    memset(&vp, 0, sizeof(vp));
    vp.Width = vp.Height = (float)(t == 2 ? DM_TN : DM_N);
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &d->rtv[t], NULL);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    uploadCb(s_dmCb, cb, 48);
}

/* the uploaded prints into the three maps; oldC: only what was not in that window (NULL: all of the window) */
static void dmDraw(const DMSET *d, int nv, const float *oldC)
{
    int t;
    float bf[4] = {0, 0, 0, 0};
    for (t = 0; t < DM_MAPS; t++) {
        float size = t == 2 ? DM_TSIZE : DM_SIZE, cb[12] = {0};
        cb[0] = d->c[0], cb[1] = d->c[1], cb[2] = size * 0.5f, cb[3] = 1.0f / size;
        if (oldC)
            cb[4] = oldC[0], cb[5] = oldC[1], cb[6] = size * 0.5f;
        dmTarget(d, t, cb);
        ID3D11DeviceContext_PSSetShader(s_ctx, s_dmPs[t == 3 ? 5 : t], NULL, 0);
        ID3D11DeviceContext_OMSetBlendState(s_ctx, s_dmBlend[t], bf, 0xffffffffu);
        ID3D11DeviceContext_DrawInstanced(s_ctx, (UINT)nv, 9, 0, 0);
    }
}

/* the window's least cell along x or z */
static int dmOccLo(float c)
{
    return (int)floorf((c - DM_SIZE * 0.5f) * (DM_OCC / DM_SIZE) + 0.5f);
}

/* the cells of the prints marked, with what the slanting view and the shade can reach */
static void dmMark(DMSET *d, const D8RUTSTAMP *s, int n)
{
    int lx = dmOccLo(d->c[0]), lz = dmOccLo(d->c[1]), i, x, z;
    for (i = 0; i < n; i++, s++) {
        float r = (s->a.half > s->b.half ? s->a.half : s->b.half) + 0.3f, k = DM_OCC / DM_SIZE;
        float x0 = s->a.p[0] < s->b.p[0] ? s->a.p[0] : s->b.p[0], x1 = s->a.p[0] > s->b.p[0] ? s->a.p[0] : s->b.p[0];
        float z0 = s->a.p[2] < s->b.p[2] ? s->a.p[2] : s->b.p[2], z1 = s->a.p[2] > s->b.p[2] ? s->a.p[2] : s->b.p[2];
        int a = (int)floorf((x0 - r) * k), b = (int)floorf((x1 + r) * k), e = (int)floorf((z0 - r) * k), f = (int)floorf((z1 + r) * k);
        a = a < lx ? lx : a, b = b > lx + DM_OCC - 1 ? lx + DM_OCC - 1 : b;
        e = e < lz ? lz : e, f = f > lz + DM_OCC - 1 ? lz + DM_OCC - 1 : f;
        for (z = e; z <= f; z++)
            for (x = a; x <= b; x++) {
                unsigned char *o = &d->occ[(z & (DM_OCC - 1)) * DM_OCC + (x & (DM_OCC - 1))];
                if (!*o)
                    *o = 255, d->occNew = 1;
            }
    }
}

/* the cells that came into the window are empty (oldC NULL: all of them) */
static void dmOccMove(DMSET *d, const float *oldC)
{
    int x, z, m = DM_OCC - 1, lx = dmOccLo(d->c[0]), lz = dmOccLo(d->c[1]);
    int ox = oldC ? dmOccLo(oldC[0]) : 0, oz = oldC ? dmOccLo(oldC[1]) : 0;
    for (z = 0; z < DM_OCC; z++)
        for (x = 0; x < DM_OCC; x++)
            if (!oldC || lx + ((x - lx) & m) != ox + ((x - ox) & m) || lz + ((z - lz) & m) != oz + ((z - oz) & m))
                d->occ[z * DM_OCC + x] = 0;
    d->occNew = 1;
}

/* the snow's prints in what came into the window (oldC NULL: all of it) */
static void dmReplay(DMSET *d, const float *oldC)
{
    float h = DM_SIZE * 0.5f, ht = DM_TSIZE * 0.5f;
    int b, i, n = 0, nv;
    for (b = 0; b * DM_BLOCK < s_dmLogN; b++) {
        /* (the tread's window is the smaller one: its own edge too) */
        if (!dmHits(s_dmBox[b], d->c, h) || (oldC && dmWithin(s_dmBox[b], oldC, ht)))
            continue;
        for (i = b * DM_BLOCK; i < (b + 1) * DM_BLOCK && i < s_dmLogN; i++) {
            const D8RUTSTAMP *s = &s_dmLog[i];
            float q[4], r = s->a.half + 0.1f;
            q[0] = (s->a.p[0] < s->b.p[0] ? s->a.p[0] : s->b.p[0]) - r, q[2] = (s->a.p[0] > s->b.p[0] ? s->a.p[0] : s->b.p[0]) + r;
            q[1] = (s->a.p[2] < s->b.p[2] ? s->a.p[2] : s->b.p[2]) - r, q[3] = (s->a.p[2] > s->b.p[2] ? s->a.p[2] : s->b.p[2]) + r;
            if (s->left <= s_dmNow || !dmHits(q, d->c, h) || (oldC && dmWithin(q, oldC, ht)) ||
                (oldC && dmWithin(q, oldC, h) && !dmHits(q, d->c, ht)))
                continue;
            s_dmSeg[n] = *s;
            s_dmSeg[n++].left = s->left - s_dmNow;
            if (n == DM_QUEUE) {
                if ((nv = dmUpload(s_dmSeg, n)) > 0)
                    dmDraw(d, nv, oldC);
                dmMark(d, s_dmSeg, n);
                n = 0;
            }
        }
    }
    if ((nv = dmUpload(s_dmSeg, n)) > 0)
        dmDraw(d, nv, oldC);
    dmMark(d, s_dmSeg, n);
}

/* the window moved from oldC: what came into it cleared (NULL: everything) */
static void dmClear(const DMSET *d, const float *oldC)
{
    static const float zero[4] = {0, 0, 0, 0};
    int t, r, k;
    if (!oldC || fabsf(oldC[0] - d->c[0]) >= DM_TSIZE || fabsf(oldC[1] - d->c[1]) >= DM_TSIZE) {
        for (t = 0; t < DM_MAPS; t++)
            ID3D11DeviceContext_ClearRenderTargetView(s_ctx, d->rtv[t], zero);
        return;
    }
    ID3D11DeviceContext_PSSetShader(s_ctx, s_dmPs[3], NULL, 0);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, NULL, zero, 0xffffffffu);
    for (t = 0; t < DM_MAPS; t++) {
        float size = t == 2 ? DM_TSIZE : DM_SIZE, h = size * 0.5f, cb[12] = {0};
        D3D11_MAPPED_SUBRESOURCE m;
        DMVERT *v;
        int n = 0;
        cb[0] = d->c[0], cb[1] = d->c[1], cb[2] = h, cb[3] = 1.0f / size;
        if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_dmVb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
            return;
        v = (DMVERT *)m.pData;
        for (r = 0; r < 2; r++) {   /* (the strip along x, the strip along z) */
            static const int tri[6][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}};
            float lo[2], hi[2], mv = d->c[r] - oldC[r];
            if (mv == 0.0f)
                continue;
            lo[1 - r] = d->c[1 - r] - h, hi[1 - r] = d->c[1 - r] + h;
            lo[r] = mv > 0.0f ? oldC[r] + h : d->c[r] - h, hi[r] = mv > 0.0f ? d->c[r] + h : oldC[r] - h;
            for (k = 0; k < 6; k++, v++, n++) {
                memset(v, 0, sizeof(*v));
                v->p[0] = tri[k][0] ? hi[0] : lo[0], v->p[1] = tri[k][1] ? hi[1] : lo[1];
            }
        }
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_dmVb, 0);
        dmTarget(d, t, cb);
        ID3D11DeviceContext_DrawInstanced(s_ctx, (UINT)n, 9, 0, 0);
    }
}

/* a view's opaque scene is drawn (its ground read the map as the last frame left it): the window moved with the camera,
 * the frame's prints, a band aged. They stay bound for the view's transparent meshes (a layer of straw over a ground) */
static void dmUpdate(void)
{
    ID3D11ShaderResourceView *none[4] = {NULL, NULL, NULL, NULL};
    DMSET *d;
    float c[2], oldC[2], eye[3], cb[12] = {0}, bf[4] = {0, 0, 0, 0};
    UINT stride = sizeof(DMVERT), off = 0;
    int j, n, moved, other;
    if (!s_ctx || g_d8.offTarget || g_d8.shPass || s_view.proj[11] == 0.0f)
        return;
    if (s_dmFrame != s_presentN)
        s_dmFrame = s_presentN, s_dmView = 0;
    if (!(g_modern.depthTracks && g_modern.materials) || s_dmView > 1 || !dmMake() || !dmSetMake(&s_dm[s_dmView])) {
        s_dmQn = s_dmSegN = 0;
        return;
    }
    d = &s_dm[s_dmView];
    if (s_dmClear)
        s_dm[0].valid = s_dm[1].valid = s_dmClear = 0;
    if (d->valid && d->frame < s_presentN - 1)
        d->valid = 0;
    d->frame = s_presentN;
    for (j = 0; j < 3; j++)
        eye[j] = -(s_view.view[12] * s_view.view[j * 4] + s_view.view[13] * s_view.view[j * 4 + 1] +
                   s_view.view[14] * s_view.view[j * 4 + 2]);
    /* (the window lies ahead of the camera) */
    c[0] = floorf((eye[0] + s_view.view[2] * 2.5f) / DM_SNAP + 0.5f) * DM_SNAP;
    c[1] = floorf((eye[2] + s_view.view[10] * 2.5f) / DM_SNAP + 0.5f) * DM_SNAP;
    moved = !d->valid || c[0] != d->c[0] || c[1] != d->c[1];
    if (d->valid && fabsf(c[0] - d->c[0]) + fabsf(c[1] - d->c[1]) < DM_SNAP * 1.5f) {
        /* (a camera that swings about a step's edge does not move it each frame) */
        float q0 = eye[0] + s_view.view[2] * 2.5f - d->c[0], q1 = eye[2] + s_view.view[10] * 2.5f - d->c[1];
        if (fabsf(q0) < DM_SNAP * 0.8f && fabsf(q1) < DM_SNAP * 0.8f)
            moved = 0;
    }
    flush2D();
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 32, 4, none);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, s_dmLayout);
    ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &s_dmVb, &stride, &off);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_dmVs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 12, 1, &s_dmCb);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 12, 1, &s_dmCb);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_dmNoZ, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_dmRaster);
    treadBind();
    if (moved) {
        int had = d->valid;
        oldC[0] = d->c[0], oldC[1] = d->c[1];
        d->c[0] = c[0], d->c[1] = c[1];
        dmClear(d, had ? oldC : NULL);
        dmOccMove(d, had ? oldC : NULL);
        dmMark(d, s_dmSeg, s_dmSegN);
        if ((n = dmUpload(s_dmSeg, s_dmSegN)) > 0)  /* (the strips' tracks there, as far as they are kept) */
            dmDraw(d, n, had ? oldC : NULL);
        s_dmSegN = 0;
        dmReplay(d, had ? oldC : NULL);
        if (!had) {
            d->next = s_dmQn;
            for (j = 0; j < DM_BANDS; j++)
                d->aged[j] = s_dmNow;
        }
        d->valid = 1;
    }
    if (d->next < s_dmQn && (n = dmUpload(s_dmQ + d->next, s_dmQn - d->next)) > 0)
        dmDraw(d, n, NULL);
    if (d->next < s_dmQn)
        dmMark(d, s_dmQ + d->next, s_dmQn - d->next);
    d->next = s_dmQn;
    if (d->occNew)
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)d->occTex, 0, NULL, d->occ, DM_OCC, 0);
    d->occNew = 0;
    /* a band's prints age */
    cb[0] = s_dmNow, cb[1] = d->aged[d->band];
    d->aged[d->band] = s_dmNow;
    cb[7] = g_d8.snowCover > 0.01f ? s_dmFill : 15.0f;    /* (snow falls into them for minutes) */
    cb[8] = cb[0], cb[9] = cb[1];
    cb[10] = 1.0f - 2.0f * (float)d->band / DM_BANDS, cb[11] = 1.0f - 2.0f * (float)(d->band + 1) / DM_BANDS;
    d->band = (d->band + 1) % DM_BANDS;
    dmTarget(d, 0, cb);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_dmVsF, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_dmPs[4], NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 17, 1, &d->srv[1]);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_dmBlend[0], bf, 0xffffffffu);
    ID3D11DeviceContext_Draw(s_ctx, 4, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 2, none);
    bindTargets();
    afterPass();
    s_dmSegN = 0;
    s_dmView++;
    other = s_dmView == 1 && s_dm[1].valid && s_dm[1].frame >= s_presentN - 1;
    if (!other && (s_dmView == 2 || !s_dm[1].valid || s_dm[1].frame < s_presentN - 1))
        s_dmQn = s_dm[0].next = s_dm[1].next = 0;   /* (every view has them) */
    dmBind(d);
}

/* a view begins: this tick's prints into the map as it lies, so that the ground shows a track right under the wheel, not a
 * frame behind it (the window follows the camera after the opaque scene, dmUpdate) */
static void dmEarly(void)
{
    ID3D11ShaderResourceView *none[4] = {NULL, NULL, NULL, NULL};
    UINT stride = sizeof(DMVERT), off = 0;
    int n, v = s_dmFrame == s_presentN ? s_dmView : 0;
    DMSET *d = &s_dm[v > 1 ? 1 : v];
    if (!s_ctx || v > 1 || s_dmState <= 0 || g_d8.offTarget || g_d8.shPass || s_dmClear || !d->valid || d->next >= s_dmQn ||
        d->frame < s_presentN - 1)
        return;
    flush2D();
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 32, 4, none);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, s_dmLayout);
    ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &s_dmVb, &stride, &off);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_dmVs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s_ctx, 12, 1, &s_dmCb);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 12, 1, &s_dmCb);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_dmNoZ, 0);
    ID3D11DeviceContext_RSSetState(s_ctx, s_dmRaster);
    treadBind();
    if ((n = dmUpload(s_dmQ + d->next, s_dmQn - d->next)) > 0)
        dmDraw(d, n, NULL);
    dmMark(d, s_dmQ + d->next, s_dmQn - d->next);
    d->next = s_dmQn;
    if (d->occNew)
        ID3D11DeviceContext_UpdateSubresource(s_ctx, (ID3D11Resource *)d->occTex, 0, NULL, d->occ, DM_OCC, 0);
    d->occNew = 0;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 16, 1, none);
    bindTargets();
    afterPass();
    dmBind(d);
}

/* a view is finished (nd8compat.c d8PostFx): split screen's second view reads its own maps */
void nrDfxViewEnd(void)
{
    if (s_ctx && s_dmFrame == s_presentN && s_dmView == 1 && s_dm[1].valid && s_dm[1].frame >= s_presentN - 1)
        dmBind(&s_dm[1]);
}
