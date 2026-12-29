/* the native renderer (RC_NATIVE_RENDER), [Weather] Snow3D: the falling snow and the snow that gathers on the cars. New code, not
 * in the original game; part of nrain.c (included there: the height maps, the cars' meshes, the constants are its own).
 *
 * On a car: a grid over the body (48 x 96 cells); each cell knows the topmost body face under it (a ray from above at
 * the start), so only what the sky sees takes snow, and never a tyre (they are not in the mesh). At 10 steps a second
 * a cell gains snow by how level it lies in the world now, loses it to the wind of the drive (less behind an edge) and
 * near the exhaust, and hands it on downhill once it is steeper than the snow holds: about 40 degrees for a thin layer,
 * 28 for a thick one. Over the body's edge it is gone. */

#define SN_X 48
#define SN_Z 96
#define SN_SHOWN 0.6f               /* (the user, 2026-12-29: less of it, and slower: snowFull) */
#define SN_SHAPE 0.8f
#define SN_MAX 0.013f               /* the thickest layer (m; the cars are half a metre long) */
/* The amount lying (t) grows evenly with the time, the weather's snow = {carFill = ..} seconds to the most; what is seen
 *of it (snowTexUp) grows faster at first (SN_SHAPE): on a car driven at 5 m/s the first thin cover after half a minute, a
 * closed one after about a minute and a half, thick after four (the user, 2026-12-29: before, a whole race left next to nothing).
 * A moving car takes up to a half less, and the wind of the drive takes some. The sides get only what the wheels throw up: a thin dust,
 * low, never more than a third over the paint. Every car alike, also those out of sight (s_snCar). */
static struct { float missed, dust; } s_snCar[CARS];
static float snowFull(void) { const WEATHERDEF *d = weatherDef(); return d && d->snow ? d->snowCarFill : 300.0f; }

typedef struct SNCELL { float y, n[3]; unsigned char on, hot; } SNCELL;
struct SNOWGRID {
    SNCELL c[SN_X * SN_Z];
    float t[SN_X * SN_Z], due;
    int touched;
    float most, vel[3], acc[3];
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *srv;
};

static ID3D11VertexShader *s_snVs[2];
static ID3D11PixelShader *s_snPs[2];
static ID3D11DepthStencilState *s_snDs;
static int s_snState;               /* 0 not made, 1 ready, -1 failed */

static void snowGridFree(CARW *c)
{
    if (c->snow) {
        RELEASE(c->snow->srv, ID3D11ShaderResourceView);
        RELEASE(c->snow->tex, ID3D11Texture2D);
        free(c->snow);
        c->snow = NULL;
    }
}

static void snowRelease(void)
{
    int i;
    for (i = 0; i < CARS; i++)
        if (s_car[i].snow) {        /* (the snow stays, its texture is made again) */
            RELEASE(s_car[i].snow->srv, ID3D11ShaderResourceView);
            RELEASE(s_car[i].snow->tex, ID3D11Texture2D);
            s_car[i].snow->touched = 1;
        }
    for (i = 0; i < 2; i++) {
        RELEASE(s_snVs[i], ID3D11VertexShader);
        RELEASE(s_snPs[i], ID3D11PixelShader);
    }
    RELEASE(s_snDs, ID3D11DepthStencilState);
    s_snState = 0;
}

static int snowMake(ID3D11Device *dev)
{
    static const char *const vs[2] = {"vsFlake", "vsCarSnow"}, *const ps[2] = {"psFlake", "psCarSnow"};
    D3D11_DEPTH_STENCIL_DESC dd;
    int i, ok = 1;
    if (s_snState)
        return s_snState > 0;
    for (i = 0; i < 2 && ok; i++) {
        const char *part = i ? s_snowCar : s_snowFlake;
        ID3DBlob *a = build(part, vs[i], "vs_5_0", 0), *b = build(part, ps[i], "ps_5_0", 0);
        ok = a && b && SUCCEEDED(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(a),
                                                                 ID3D10Blob_GetBufferSize(a), NULL, &s_snVs[i])) &&
             SUCCEEDED(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b),
                                                      NULL, &s_snPs[i]));
        if (a)
            ID3D10Blob_Release(a);
        if (b)
            ID3D10Blob_Release(b);
    }
    memset(&dd, 0, sizeof(dd));     /* (the shells hide each other: with depth writes) */
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    ok = ok && SUCCEEDED(ID3D11Device_CreateDepthStencilState(dev, &dd, &s_snDs));
    s_snState = ok ? 1 : -1;
    if (!ok)
        logErr("Snow3D: the shaders could not be made: snow.c's own flakes are drawn");
    return ok;
}

static float snowCellX(const CARW *c) { return (c->m.hi[0] - c->m.lo[0]) / SN_X; }
static float snowCellZ(const CARW *c) { return (c->m.hi[2] - c->m.lo[2]) / SN_Z; }

/* the grid over a new mesh; the snow of the car's model before it (another LOD) is taken over */
static void snowGridMake(CARW *c, struct COLLOBJ *obj, const float *keep, float most)
{
    static const float down[3] = {0.0f, -1.0f, 0.0f};
    const CARPHYS *ph = racerPhys(obj);
    struct SNOWGRID *g = (struct SNOWGRID *)calloc(1, sizeof(*g));
    int x, z, k, n = 0;
    float dx = snowCellX(c), dz = snowCellZ(c);
    if (!(c->snow = g))
        return;
    for (z = 0; z < SN_Z; z++)
        for (x = 0; x < SN_X; x++) {
            SNCELL *q = &g->c[z * SN_X + x];
            float o[3], hit[3];
            int t;
            o[0] = c->m.lo[0] + ((float)x + 0.5f) * dx, o[1] = c->m.hi[1] + 0.01f, o[2] = c->m.lo[2] + ((float)z + 0.5f) * dz;
            if ((t = meshRay(&c->m, o, down, c->m.hi[1] - c->m.lo[1] + 0.02f, hit)) < 0)
                continue;
            q->on = 1, q->y = hit[1];
            for (k = 0; k < 3; k++)
                q->n[k] = c->m.t[t].n[1] < 0.0f ? -c->m.t[t].n[k] : c->m.t[t].n[k];
            if (ph && ph->exhOk) {  /* (the hot end of the exhaust and what is right by it) */
                float a = hit[0] - ph->exhPos[0], b = hit[1] - ph->exhPos[1], e = hit[2] - ph->exhPos[2];
                q->hot = a * a + b * b + e * e < 0.055f * 0.055f;
            }
            if (keep)
                g->t[z * SN_X + x] = keep[z * SN_X + x];
            n++;
        }
    g->most = keep ? most : 0.0f;
    g->touched = 1;
    logLevel(6, "Snow3D: %s: %i of %i cells of the body under the sky\n", c->inst->name, n, SN_X * SN_Z);
}

static void snowCarStep(CARW *c, const float *m, const float *vel, float dt)
{
    struct SNOWGRID *g = c->snow;
    float ax[3][3], up[3], pull[3], air[3], gw[3], sp, a, fwd;
    static float gain[SN_X * SN_Z];
    int i, k, x, z;
    if (!g)
        return;
    for (k = 0; k < 3; k++) {       /* (the accelerations every frame, smoothed, as the water's) */
        a = clampf((vel[k] - g->vel[k]) / dt, -40.0f, 40.0f);
        g->acc[k] += (a - g->acc[k]) * min(dt * 6.0f, 1.0f);
        g->vel[k] = vel[k];
    }
    if ((g->due += dt) < 0.1f)
        return;
    if (s_snCar[c - s_car].missed > 0.0f) {     /* (it was too far away to be worked out) */
        float more = min(s_snCar[c - s_car].missed / snowFull(), 1.0f) * SN_MAX;
        s_snCar[c - s_car].missed = 0.0f;
        for (i = 0; i < SN_X * SN_Z; i++)
            if (g->c[i].on && g->c[i].n[1] > 0.72f && !g->c[i].hot)
                g->t[i] = max(g->t[i], min(g->t[i] + 0.5f * more, 0.45f * SN_MAX));
    }
    dt = min(g->due, 0.5f);
    g->due = 0.0f;
    for (k = 0; k < 3; k++) {
        memcpy(ax[k], m + 4 * k, 12);
        unit3(ax[k]);
        air[k] = (k == 1 ? 0.0f : s_vel[k]) - vel[k];
        gw[k] = (k == 1 ? -9.81f : 0.0f) - clampf(g->acc[k] * 0.10f, -1.0f, 1.0f);
    }
    for (k = 0; k < 3; k++)
        up[k] = ax[k][1], pull[k] = dot3(gw, ax[k]);
    unit3(pull);
    sp = sqrtf(dot3(air, air));
    fwd = -dot3(air, ax[2]) >= 0.0f ? 1.0f : -1.0f;     /* (the side the wind comes from) */
    memset(gain, 0, sizeof(gain));
    g->most = 0.0f;
    for (z = 0; z < SN_Z; z++)
        for (x = 0; x < SN_X; x++) {
            SNCELL *q = &g->c[i = z * SN_X + x];
            float t = g->t[i], lev, deg, hold, blow, d[3], n1;
            if (!q->on)
                continue;
            lev = dot3(q->n, up);
            if (lev > 0.72f)        /* (44 degrees) */
                t += dt / snowFull() * s_strength * (1.0f - c->cover) * SN_MAX * lev * (1.0f - 0.5f * min(sp / 10.0f, 1.0f));
            if (sp > 5.0f) {        /* the drive's wind; behind a higher edge little of it */
                int w, shelter = 0;
                for (w = 2; w <= 14 && !shelter; w += 3) {
                    int zz = z + (int)fwd * w;
                    shelter = zz >= 0 && zz < SN_Z && g->c[zz * SN_X + x].on && g->c[zz * SN_X + x].y > q->y + 0.012f;
                }
                blow = (sp - 5.0f) * (sp - 5.0f) * (0.042f / snowFull()) * (shelter ? 0.12f : 1.0f);
                t -= dt * min(blow, 0.5f) * (0.02f * SN_MAX + t);
            }
            if (q->hot)
                t -= dt * 2.0f * (t + 0.001f);
            t = max(t, 0.0f);
            deg = acosf(clampf(-dot3(q->n, pull), -1.0f, 1.0f)) * 57.29578f;
            hold = 40.0f - 12.0f * t / SN_MAX;
            if (deg > hold && t > 0.00005f) {   /* it slides: downhill over the body */
                float move = t * min((deg - hold) * 0.18f * dt * 3.0f + 0.12f, 0.8f);
                int xx = x, zz = z;
                n1 = dot3(q->n, pull);
                for (k = 0; k < 3; k++)
                    d[k] = pull[k] - q->n[k] * n1;
                if (fabsf(d[0]) >= fabsf(d[2]) * (0.4f + 1.2f * frnd()))
                    xx += d[0] > 0.0f ? 1 : -1;
                else
                    zz += d[2] > 0.0f ? 1 : -1;
                if (xx >= 0 && xx < SN_X && zz >= 0 && zz < SN_Z && g->c[zz * SN_X + xx].on &&
                    g->c[zz * SN_X + xx].y > q->y + 0.012f)
                    move = 0.0f;    /* (a wall: it piles up) */
                else if (xx >= 0 && xx < SN_X && zz >= 0 && zz < SN_Z && g->c[zz * SN_X + xx].on &&
                         g->c[zz * SN_X + xx].y > q->y - 0.03f)
                    gain[zz * SN_X + xx] += move;
                t -= move;
            }
            g->t[i] = t;
        }
    for (z = 0; z < SN_Z; z++)
        for (x = 0; x < SN_X; x++) {
            i = z * SN_X + x;
            if (!g->c[i].on)
                continue;
            g->t[i] = min(g->t[i] + gain[i], SN_MAX * 1.1f);
            {   /* it settles into its neighbours a little */
                float s = 0.0f;
                int w = 0, j;
                static const int nx[4] = {1, -1, 0, 0}, nz[4] = {0, 0, 1, -1};
                for (j = 0; j < 4; j++) {
                    int xx = x + nx[j], zz = z + nz[j];
                    if (xx >= 0 && xx < SN_X && zz >= 0 && zz < SN_Z && g->c[zz * SN_X + xx].on &&
                        fabsf(g->c[zz * SN_X + xx].y - g->c[i].y) < 0.012f)
                        s += g->t[zz * SN_X + xx], w++;
                }
                if (w)
                    g->t[i] += (s / (float)w - g->t[i]) * min(dt * 0.35f, 0.5f);
            }
            g->most = max(g->most, g->t[i]);
        }
    g->touched = 1;
}

static int snowTexUp(ID3D11DeviceContext *ctx, struct SNOWGRID *g)
{
    static float px[SN_X * SN_Z][2];
    int i;
    if (!g->tex) {
        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof(td));
        td.Width = SN_X, td.Height = SN_Z, td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R32G32_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &td, NULL, &g->tex)) ||
            FAILED(ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)g->tex, NULL, &g->srv)))
            return 0;
        g->touched = 1;
    }
    if (g->touched) {
        for (i = 0; i < SN_X * SN_Z; i++) {     /* (rounded off towards the edges of the part it lies on) */
            int x = i % SN_X, z = i / SN_X, u, v, n = 0;
            for (v = -2; v <= 2; v++)
                for (u = -2; u <= 2; u++)
                    if (x + u >= 0 && x + u < SN_X && z + v >= 0 && z + v < SN_Z) {
                        const SNCELL *q = &g->c[(z + v) * SN_X + x + u];
                        n += q->on && fabsf(q->y - g->c[i].y) < 0.012f;
                    }
            px[i][0] = SN_SHOWN * SN_MAX * powf(g->t[i] / SN_MAX, SN_SHAPE) * clampf((float)n / 21.0f, 0.15f, 1.0f);
            px[i][1] = g->c[i].on ? g->c[i].y : -1e6f;
        }
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)g->tex, 0, NULL, px, SN_X * 8, 0);
        g->touched = 0;
    }
    return 1;
}

static void snowTree(ID3D11DeviceContext *ctx, const R3DOBJ *o, int shells, int depth)
{
    const R3DOBJ *first, *ch;
    int i, r, sent = 0;
    if (!o || depth > 32 || (o->flags & 6))
        return;
    if (o->nFaces && !(o->flags & 8) && _strnicmp(o->name, "WHEEL_", 6) && !ciHas(o->name, "ANTENNA") &&
        !ciHas(o->name, "_shd") && !ciHas(o->name, "shadow"))
        for (i = 0;; i++) {
            NRMESH *m;
            ID3D11Buffer *vb, *ib;
            struct TEXTURE *t = NULL;
            unsigned stride;
            UINT off = 0;
            int a, n, ib32;
            if ((r = drvObjEntry(o, i, &m, &a, &n, &t)) < 0)
                break;
            if (!r || (t && ciHas(t->name, "_shd")) || !nrMeshBuffers(m, &vb, &ib, &stride, &ib32))
                continue;
            if (!sent) {
                memcpy(s_c.world, o->world, sizeof(s_c.world));
                cbUp(ctx);
                sent = 1;
            }
            ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
            ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, ib32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT, 0);
            ID3D11DeviceContext_DrawIndexedInstanced(ctx, (UINT)n, (UINT)shells, (UINT)a, 0, 0);
        }
    if (!(first = o->child))
        return;
    ch = first;
    do {
        snowTree(ctx, ch, shells, depth + 1);
        ch = ch->next;
    } while (ch && ch != first);
}

static void snowCars(ID3D11DeviceContext *ctx)
{
    ID3D11ShaderResourceView *none = NULL;
    CBRAIN keep = s_c;
    int i, k;
    ID3D11DeviceContext_IASetInputLayout(ctx, s_il);
    ID3D11DeviceContext_VSSetShader(ctx, s_snVs[1], NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, s_snPs[1], NULL, 0);
    ID3D11DeviceContext_OMSetBlendState(ctx, s_bAdd, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, s_snDs, 0);
    ID3D11DeviceContext_RSSetState(ctx, s_rsFilm);
    for (i = 0; i < CARS; i++) {
        CARW *c = &s_car[i];
        const float *m;
        float axx[3], axz[3], axy[3];
        int shells = c->dist < 1.3f ? 28 : c->dist < 2.5f ? 16 : c->dist < 7.0f ? 8 : 3;
        if (!c->seen || !c->snow || (c->snow->most < 0.0002f && s_snCar[i].dust < 0.02f) || !snowTexUp(ctx, c->snow))
            continue;
        m = c->inst->matrix;
        invert4(m, s_c.invVP);
        memcpy(axx, m, 12), memcpy(axy, m + 4, 12), memcpy(axz, m + 8, 12);
        unit3(axx), unit3(axy), unit3(axz);
        for (k = 0; k < 3; k++)
            s_c.vel[k] = axx[k], s_c.camVel[k] = axy[k], s_c.drift[k] = axz[k];
        s_c.film[0] = c->m.lo[0], s_c.film[1] = c->m.lo[2];
        s_c.film[2] = 1.0f / snowCellX(c), s_c.film[3] = 1.0f / snowCellZ(c);
        s_c.layer[0] = (float)shells, s_c.layer[1] = c->snow->most * 1.45f, s_c.layer[2] = SN_X, s_c.layer[3] = SN_Z;
        s_c.layer[1] = max(SN_SHOWN * SN_MAX * powf(c->snow->most / SN_MAX, SN_SHAPE), 0.0004f) * 1.45f;
        s_c.szP[0] = c->m.lo[1], s_c.szP[1] = 1.0f / max(c->m.hi[1] - c->m.lo[1], 0.01f), s_c.szP[2] = s_snCar[i].dust;
        ID3D11DeviceContext_PSSetShaderResources(ctx, 23, 1, &c->snow->srv);
        snowTree(ctx, c->inst->root, shells, 0);
    }
    ID3D11DeviceContext_PSSetShaderResources(ctx, 23, 1, &none);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    s_c = keep;
}

static void snowFlakes(ID3D11DeviceContext *ctx, const WMAP *map)
{
    static const struct { int n; float b, h, w, a; } box[3] = {
        {1500, 4.5f, 3.6f, 1.05f, 0.95f}, {11000, 15.0f, 8.0f, 1.35f, 0.92f}, {20000, 44.0f, 18.0f, 2.3f, 0.85f}};
    ID3D11ShaderResourceView *none = NULL;
    int i;
    ID3D11DeviceContext_VSSetShaderResources(ctx, 20, 1, &map->srv);
    ID3D11DeviceContext_VSSetShaderResources(ctx, 22, 1, &map->dsrv);
    ID3D11DeviceContext_VSSetShader(ctx, s_snVs[0], NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, s_snPs[0], NULL, 0);
    ID3D11DeviceContext_OMSetBlendState(ctx, s_bAdd, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, s_dsTest, 0);
    ID3D11DeviceContext_RSSetState(ctx, s_rs);
    for (i = 2; i >= 0; i--) {
        s_c.layer[0] = box[i].b, s_c.layer[1] = box[i].h, s_c.layer[2] = box[i].w, s_c.layer[3] = box[i].a;
        cbUp(ctx);
        ID3D11DeviceContext_DrawInstanced(ctx, 6, (UINT)((float)box[i].n * s_strength), 0, 0);
    }
    ID3D11DeviceContext_VSSetShaderResources(ctx, 20, 1, &none);
    ID3D11DeviceContext_VSSetShaderResources(ctx, 22, 1, &none);
}

/* carsStep, every racer every frame (also far away and unseen): how much its wheels have thrown up */
static void snowCarAway(int i, const float *m, const float *vel, float dt, int away)
{
    float sp = vel ? sqrtf(dot3(vel, vel)) : 0.0f, open = nskyOpen(m + 12);
    if (away)
        s_snCar[i].missed += dt * s_strength * open;
    if (sp > 1.0f && open > 0.3f)
        s_snCar[i].dust += dt / (snowFull() * 0.6f) * min(sp / 8.0f, 1.0f) * (1.0f - s_snCar[i].dust);
}

int nsnowView(R3D_CAMERA *cam, int index, int step)
{
    return viewDraw(cam, index, step, 1);
}
