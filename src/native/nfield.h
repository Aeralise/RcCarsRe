/* the native renderer (RC_NATIVE_RENDER): where the open sky reaches the ground, and how deep the snow lies there. New code, not in
 * the original game; part of nrain.c (included there: the level's triangles are its own). HLSL: nfieldhlsl.h.
 *
 * At the first frame of a map with snow, ice or Rain3D's rain, over the whole level in cells of 25 cm (coarser only over
 * more than 512 m): the topmost surface, and under it the covered floors (the highest and the lowest). A covered floor's
 * openness spreads inwards from the open ground at its edge: over about 3 m from an entrance, less from a small hole
 * in the roof, never through a wall (the steep faces, noted in 25 cm slots). So a hall is dry, its door has a soft
 * border, and a bridge and the ground under it have values of their own. Plants and water are no roof. */

#define FLD_MAX 2048
typedef struct FIELD {
    int n;                          /* cells across; 0 none */
    float x0, z0, cell;
    float *top;
    float (*fl)[4];                 /* floor's height, open, floor's height, open (1e9: none) */
    ID3D11Texture2D *tex, *ftex;
    ID3D11Buffer *buf;
    ID3D11ShaderResourceView *srv[3];
    const R3DOBJ *env;
} FIELD;
static FIELD s_fld;

static void fieldRelease(void)
{
    int i;
    for (i = 0; i < 3; i++)
        RELEASE(s_fld.srv[i], ID3D11ShaderResourceView);
    RELEASE(s_fld.tex, ID3D11Texture2D);
    RELEASE(s_fld.ftex, ID3D11Texture2D);
    RELEASE(s_fld.buf, ID3D11Buffer);
}

static void fieldFree(void)
{
    fieldRelease();
    free(s_fld.top), free(s_fld.fl);
    memset(&s_fld, 0, sizeof(s_fld));
}

typedef struct FHEAP { float v; int id; } FHEAP;
static FHEAP *s_fh;
static int s_nFh, s_capFh;

static void fhPush(float v, int id)
{
    int i;
    if (s_nFh == s_capFh) {
        int cap = s_capFh ? s_capFh * 2 : 65536;
        FHEAP *q = (FHEAP *)realloc(s_fh, (size_t)cap * sizeof(FHEAP));
        if (!q)
            return;
        s_fh = q, s_capFh = cap;
    }
    for (i = s_nFh++; i && s_fh[(i - 1) / 2].v < v; i = (i - 1) / 2)
        s_fh[i] = s_fh[(i - 1) / 2];
    s_fh[i].v = v, s_fh[i].id = id;
}

static FHEAP fhPop(void)
{
    FHEAP r = s_fh[0], l = s_fh[--s_nFh];
    int i = 0, c;
    while ((c = i * 2 + 1) < s_nFh) {
        if (c + 1 < s_nFh && s_fh[c + 1].v > s_fh[c].v)
            c++;
        if (s_fh[c].v <= l.v)
            break;
        s_fh[i] = s_fh[c], i = c;
    }
    s_fh[i] = l;
    return r;
}

/* the cells whose middle a triangle covers from above: its height there */
typedef void (*FCELL)(int at, float y, void *arg);
static void fieldCells(const RTRI *t, FCELL f, void *arg)
{
    const FIELD *F = &s_fld;
    float k = 1.0f / F->cell;
    float ax = (t->p[0][0] - F->x0) * k - 0.5f, az = (t->p[0][2] - F->z0) * k - 0.5f, bx = (t->p[1][0] - F->x0) * k - 0.5f,
          bz = (t->p[1][2] - F->z0) * k - 0.5f, cx = (t->p[2][0] - F->x0) * k - 0.5f, cz = (t->p[2][2] - F->z0) * k - 0.5f,
          ar = (bx - ax) * (cz - az) - (bz - az) * (cx - ax), m = (float)(F->n - 1);
    int x, z, x0, x1, z0, z1;
    if (fabsf(ar) < 1e-7f)
        return;
    x0 = (int)ceilf(clampf(min(ax, min(bx, cx)), 0.0f, m)), x1 = (int)floorf(clampf(max(ax, max(bx, cx)), 0.0f, m));
    z0 = (int)ceilf(clampf(min(az, min(bz, cz)), 0.0f, m)), z1 = (int)floorf(clampf(max(az, max(bz, cz)), 0.0f, m));
    for (z = z0; z <= z1; z++)
        for (x = x0; x <= x1; x++) {
            float u = ((bx - x) * (cz - z) - (bz - z) * (cx - x)) / ar, v = ((cx - x) * (az - z) - (cz - z) * (ax - x)) / ar,
                  w = 1.0f - u - v;
            if (u < -1e-4f || v < -1e-4f || w < -1e-4f || (t->blend && u * t->a[0] + v * t->a[1] + w * t->a[2] < 0.5f))
                continue;
            f(z * F->n + x, u * t->p[0][1] + v * t->p[1][1] + w * t->p[2][1], arg);
        }
}

static unsigned char *s_fldIn;      /* (while it is made) the topmost surface shows its underside: a vault from within */

static void fcTop(int at, float y, void *arg)
{
    if (y <= s_fld.top[at])
        return;
    s_fld.top[at] = y;
    s_fldIn[at] = !((const RTRI *)arg)->up;
}

static void fcFloor(int at, float y, void *arg)
{
    float *f = s_fld.fl[at];
    (void)arg;
    if (y > s_fld.top[at] - (s_fldIn[at] ? 0.03f : 0.45f))
        return;
    if (f[0] > 1e8f)
        f[0] = f[2] = y;
    else
        f[0] = max(f[0], y), f[2] = min(f[2], y);
}

/* the steep faces' slots: points 12 cm apart over the triangle */
static void fieldWall(const RTRI *t, unsigned long long *wall)
{
    const FIELD *F = &s_fld;
    float a[3], b[3], la, lb;
    int i, j, k, na, nb;
    for (k = 0; k < 3; k++)
        a[k] = t->p[1][k] - t->p[0][k], b[k] = t->p[2][k] - t->p[0][k];
    la = sqrtf(dot3(a, a)), lb = sqrtf(dot3(b, b));
    na = (int)min(la / 0.12f, 400.0f) + 1, nb = (int)min(lb / 0.12f, 400.0f) + 1;
    for (i = 0; i <= na; i++)
        for (j = 0; j <= nb; j++) {
            float u = (float)i / (float)na, v = (float)j / (float)nb;
            int x, z;
            if (u + v > 1.001f)
                break;
            x = (int)floorf((t->p[0][0] + a[0] * u + b[0] * v - F->x0) / F->cell);
            z = (int)floorf((t->p[0][2] + a[2] * u + b[2] * v - F->z0) / F->cell);
            if (x >= 0 && z >= 0 && x < F->n && z < F->n)
                wall[z * F->n + x] |= 1ull << ((int)floorf((t->p[0][1] + a[1] * u + b[1] * v) * 4.0f) & 63);
        }
}

static int fieldBlocked(const unsigned long long *wall, int at, float y)
{
    int s = (int)floorf((y + 0.30f) * 4.0f);
    return (wall[at] >> (s & 63) & 1) && (wall[at] >> ((s + 1) & 63) & 1);
}

static void fieldMake(void)
{
    FIELD *F = &s_fld;
    unsigned long long *wall;
    float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f, ext;
    int i, k, n, pass, nCov = 0, nLit = 0;
    size_t N;
    long long t0 = platCounter();
    fieldFree();
    F->env = s_env;
    for (i = 0; i < s_nTri; i++)
        for (k = 0; k < 3; k++) {
            const float *p = s_tri[i].p[k];
            if (s_tri[i].kind == RK_WATER || fabsf(p[0]) > 400.0f || fabsf(p[2]) > 400.0f)
                continue;
            x0 = min(x0, p[0]), x1 = max(x1, p[0]), z0 = min(z0, p[2]), z1 = max(z1, p[2]);
        }
    if (x1 <= x0)
        return;
    ext = max(x1 - x0, z1 - z0) + 4.0f;
    F->cell = max(0.25f, ext / (float)FLD_MAX);
    n = F->n = min(((int)ceilf(ext / F->cell) + 3) & ~3, FLD_MAX);
    F->x0 = (x0 + x1 - (float)n * F->cell) * 0.5f, F->z0 = (z0 + z1 - (float)n * F->cell) * 0.5f;
    N = (size_t)n * n;
    F->top = (float *)malloc(N * sizeof(float));
    F->fl = (float (*)[4])malloc(N * sizeof(float[4]));
    wall = (unsigned long long *)calloc(N, sizeof(*wall));
    s_fldIn = (unsigned char *)calloc(N, 1);
    if (!F->top || !F->fl || !wall || !s_fldIn) {
        free(wall), free(s_fldIn);
        fieldFree();
        F->env = s_env;
        return;
    }
    for (i = 0; i < (int)N; i++)
        F->top[i] = -1e9f, F->fl[i][0] = F->fl[i][2] = 1e9f, F->fl[i][1] = F->fl[i][3] = 0.0f;
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < s_nTri; i++) {
            const RTRI *t = &s_tri[i];
            if (t->kind == RK_WATER || t->kind == RK_PLANT || (pass && !t->up))
                continue;
            fieldCells(t, pass ? fcFloor : fcTop, (void *)t);
        }
    for (i = 0; i < (int)N; i++)        /* (where the vault comes down to the floor it still is a roof) */
        if (s_fldIn[i] && F->fl[i][0] < 1e8f)
            F->top[i] = max(F->top[i], F->fl[i][0] + 0.8f);
    free(s_fldIn), s_fldIn = NULL;
    for (i = 0; i < s_nTri; i++)
        if (s_tri[i].steep && s_tri[i].kind != RK_WATER && s_tri[i].kind != RK_PLANT)
            fieldWall(&s_tri[i], wall);
    for (i = 0; i < s_nVert; i++)
        fieldWall(&s_vert[i], wall);
    /* the foot of a hall's wall and the seams of its roof: open ground beside a roof is open only where a patch of
     * 1.25 m of it finds room; what is narrower lies under that roof too */
    for (pass = 0; pass < 2; pass++) {
        unsigned char *fill = (unsigned char *)calloc(N, 1);
        int x, z, u, v, p, q;
        for (z = 6; fill && z < n - 6; z++)
            for (x = 6; x < n - 6; x++) {
                int at = z * n + x, room = 0;
                float y = F->top[at], roof = -1e9f;
                if (y < -1e8f || F->fl[at][0] < 1e8f)
                    continue;
                for (v = -3; v <= 3; v++)
                    for (u = -3; u <= 3; u++) {
                        int nb = at + v * n + u;
                        if (F->fl[nb][0] < 1e8f && (fabsf(F->fl[nb][0] - y) < 0.35f || fabsf(F->fl[nb][2] - y) < 0.35f))
                            roof = max(roof, F->top[nb]);
                    }
                if (roof < y + 0.45f)
                    continue;
                for (v = -2; v <= 2 && !room; v++)
                    for (u = -2; u <= 2 && !room; u++) {
                        if (u * u + v * v > 5)
                            continue;
                        room = 1;
                        for (q = -2; q <= 2 && room; q++)
                            for (p = -2; p <= 2 && room; p++) {
                                int o = at + (v + q) * n + u + p;
                                if (p * p + q * q <= 5 && (F->fl[o][0] < 1e8f || fabsf(F->top[o] - y) > 0.8f))
                                    room = 0;
                            }
                    }
                if (!room)
                    fill[at] = 1, F->fl[at][1] = roof;      /* (kept there till the pass is done) */
            }
        for (i = 0; fill && i < (int)N; i++)
            if (fill[i])
                F->fl[i][0] = F->fl[i][2] = F->top[i], F->top[i] = F->fl[i][1], F->fl[i][1] = 0.0f;
        free(fill);
    }
    /* inwards from the open cells */
    {
        static const int dx[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
        int x, z, d, j, R = (int)(1.5f / F->cell + 0.5f);
        s_nFh = 0;
        for (z = R; z < n - R; z++)
            for (x = R; x < n - R; x++) {
                int at = z * n + x;
                if (F->fl[at][0] > 1e8f)
                    continue;
                nCov++;
                for (k = 0; k < 4; k += 2) {
                    float y = F->fl[at][k], best = 0.0f;
                    if (k && y >= F->fl[at][0] - 0.01f)
                        break;
                    for (d = 0; d < 4; d++) {
                        int nb = at + dz[d] * n + dx[d], cnt = 0, open = 0, u, v;
                        float h = F->top[nb];
                        if (h < -1e8f || h > y + (F->fl[nb][0] < 1e8f ? 0.45f : 0.8f) || h < y - 2.5f || fieldBlocked(wall, nb, y) || fieldBlocked(wall, at, y))
                            continue;
                        for (v = -R; v <= R; v += 1)    /* (how large the opening is) */
                            for (u = -R; u <= R; u += 1)
                                if (u * u + v * v <= R * R)
                                    cnt++, open += F->top[at + v * n + u] < y + 0.8f;
                        best = max(best, min(2.3f * (float)open / (float)cnt, 1.0f));
                    }
                    if (best > 0.0f)        /* (the reach a node still has, m) */
                        fhPush(3.3f * best, at * 2 + k / 2);
                }
            }
        while (s_nFh) {
            FHEAP h = fhPop();
            int at = h.id >> 1, l = (h.id & 1) * 2, zz = at / n, xx = at % n;
            float y = F->fl[at][l], *o = &F->fl[at][l + 1];
            if (h.v <= *o)
                continue;
            *o = h.v, nLit++;
            if (h.v < F->cell || fieldBlocked(wall, at, y) || xx < 1 || zz < 1 || xx >= n - 1 || zz >= n - 1)
                continue;
            for (d = 0; d < 8; d++) {
                int nb = at + dz[d] * n + dx[d];
                float v = h.v - F->cell * (d < 4 ? 1.0f : 1.4142f);
                if (F->fl[nb][0] > 1e8f || v <= 0.0f)
                    continue;
                for (j = 0; j < 4; j += 2)
                    if (fabsf(F->fl[nb][j] - y) < 0.5f && v > F->fl[nb][j + 1])
                        fhPush(v, nb * 2 + j / 2);
            }
        }
        /* a cell the wall itself stands in: as its covered neighbours beside the wall, open where it has none but open ones
         * (the foot of a rock face) */
        for (pass = 0; pass < 2; pass++)
            for (z = 1; z < n - 1; z++)
                for (x = 1; x < n - 1; x++) {
                    int at = z * n + x;
                    for (k = 0; k < 4 && F->fl[at][0] < 1e8f; k += 2) {
                        float y = F->fl[at][k], sum = 0.0f;
                        int in = 0, out = 0;
                        if (!fieldBlocked(wall, at, y) || F->fl[at][k + 1] > 0.0f)
                            continue;
                        for (d = 0; d < 8; d++) {
                            int nb = at + dz[d] * n + dx[d];
                            if (F->fl[nb][0] > 1e8f) {
                                out += fabsf(F->top[nb] - y) < 0.5f && !fieldBlocked(wall, nb, y);
                                continue;
                            }
                            for (j = 0; j < 4; j += 2)
                                if (fabsf(F->fl[nb][j] - y) < 0.4f && (!fieldBlocked(wall, nb, y) || F->fl[nb][j + 1] > 0.0f)) {
                                    sum += F->fl[nb][j + 1], in++;
                                    break;
                                }
                        }
                        if (in)
                            F->fl[at][k + 1] = max(sum / (float)in, 1e-3f);
                        else if (out)
                            F->fl[at][k + 1] = 3.05f;
                    }
                }
        for (i = 0; i < (int)N; i++) {
            F->fl[i][1] = min(F->fl[i][1] / 3.05f, 1.0f), F->fl[i][3] = min(F->fl[i][3] / 3.05f, 1.0f);
            if (F->fl[i][2] >= F->fl[i][0] - 0.01f)
                F->fl[i][3] = F->fl[i][1];
        }
    }
    {   /* test aid RCCARSRE_FIELDDUMP=<file>: n, x0, z0, cell, the heights, the floors */
        const char *e = getenv("RCCARSRE_FIELDDUMP");
        FILE *o = e ? fopen(e, "wb") : NULL;
        if (o) {
            fwrite(&F->n, 4, 1, o), fwrite(&F->x0, 4, 3, o);
            fwrite(F->top, 4, N, o), fwrite(F->fl, 16, N, o);
            fclose(o);
        }
    }
    free(wall);
    free(s_fh), s_fh = NULL, s_capFh = 0;
    logMsg("Snow field: %s: %i x %i cells of %.2f m, %i covered (%i reached from outside), %.1f MB, %.0f ms", g_scene->name, n, n,
           (double)F->cell, nCov, nLit, (double)N * 12.0 / 1048576.0,
           (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq());
}

/* the maps on the graphics card: the heights as floats, the floors (height, open) x 2 as halves */
static unsigned short halfOf(float v)
{
    union { float f; unsigned u; } q;
    int e;
    unsigned m;
    q.f = clampf(v, -60000.0f, 60000.0f);
    e = (int)(q.u >> 23 & 255) - 112, m = q.u >> 13 & 0x3ff;
    if (e <= 0)
        return (unsigned short)(q.u >> 16 & 0x8000);
    return (unsigned short)((q.u >> 16 & 0x8000) | (unsigned)e << 10 | m);
}

static int fieldUp(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
    FIELD *F = &s_fld;
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA sd;
    unsigned short (*h)[4];
    float b[4];
    int i, ok;
    D3D11_MAPPED_SUBRESOURCE mp;
    if (F->srv[0])
        return 1;
    if (!F->n || !(h = (unsigned short (*)[4])malloc((size_t)F->n * F->n * 8)))
        return 0;
    for (i = 0; i < F->n * F->n; i++)
        h[i][0] = halfOf(F->fl[i][0]), h[i][1] = halfOf(F->fl[i][1]), h[i][2] = halfOf(F->fl[i][2]), h[i][3] = halfOf(F->fl[i][3]);
    memset(&td, 0, sizeof(td));
    td.Width = td.Height = (UINT)F->n;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R32_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = F->top, sd.SysMemPitch = (UINT)F->n * 4;
    ok = SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &td, &sd, &F->tex)) &&
         SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)F->tex, NULL, &F->srv[0]));
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    sd.pSysMem = h, sd.SysMemPitch = (UINT)F->n * 8;
    ok = ok && SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &td, &sd, &F->ftex)) &&
         SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)F->ftex, NULL, &F->srv[1]));
    free(h);
    {
        D3D11_BUFFER_DESC bd;
        D3D11_SHADER_RESOURCE_VIEW_DESC vd;
        memset(&bd, 0, sizeof(bd)), memset(&vd, 0, sizeof(vd));
        bd.ByteWidth = 16, bd.Usage = D3D11_USAGE_DYNAMIC, bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        vd.Format = DXGI_FORMAT_R32G32B32A32_FLOAT, vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        vd.Buffer.NumElements = 1;
        ok = ok && SUCCEEDED(ID3D11Device_CreateBuffer(dev, &bd, NULL, &F->buf)) &&
             SUCCEEDED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)F->buf, &vd, &F->srv[2])) &&
             SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)F->buf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp));
    }
    if (!ok) {
        fieldRelease();
        return 0;
    }
    b[0] = F->x0, b[1] = F->z0, b[2] = 1.0f / F->cell, b[3] = (float)F->n;
    memcpy(mp.pData, b, 16);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)F->buf, 0);
    return 1;
}

static void envScan(void);

/* gmscene.c drawView, before the level is drawn: the maps for the ground's shaders (nothing bound: all is open) */
static void fieldBegin(void)
{
    ID3D11ShaderResourceView *none[3] = {NULL, NULL, NULL};
    static int bound;
    const WEATHERDEF *wd = weatherDef();
    NRVEGENV env;
    int on = wd && g_scene && g_scene->env && (wd->snow || wd->freeze || (wd->rain && g_modern.rain3d));
    if (!on && !bound)
        return;
    if (!nrVegEnv(&env))
        return;
    if (on) {
        envScan();
        if (s_fld.env != s_env)
            fieldMake();
        on = fieldUp(env.dev, env.ctx);
    }
    ID3D11DeviceContext_PSSetShaderResources(env.ctx, 48, 3, on ? s_fld.srv : none);
    bound = on;
}

/* ---- the same in C (nfieldhlsl.h has the words) ---- */

static float fNoiseC(float x, float y) { return pNoise(x, y); }

static float skyOpenC(const float *p, float ny)
{
    const FIELD *F = &s_fld;
    float qx, qz, fx, fz, s = 0.0f, w = 0.0f, tol = 0.4f + 0.22f * min(sqrtf(max(1.0f - ny * ny, 0.0f)) / max(ny, 0.15f), 5.0f);
    int k, cx, cz;
    if (!F->n)
        return 1.0f;
    qx = (p[0] - F->x0) / F->cell - 0.5f, qz = (p[2] - F->z0) / F->cell - 0.5f;
    cx = (int)floorf(qx), cz = (int)floorf(qz), fx = qx - (float)cx, fz = qz - (float)cz;
    if (cx < 1 || cz < 1 || cx > F->n - 3 || cz > F->n - 3)
        return 1.0f;
    for (k = 0; k < 4; k++) {
        int at = (cz + (k >> 1)) * F->n + cx + (k & 1);
        float m = (k & 1 ? fx : 1.0f - fx) * (k >> 1 ? fz : 1.0f - fz), v = 1.0f;
        if (F->top[at] > p[1] + tol) {
            float a = fabsf(F->fl[at][0] - p[1]), b = fabsf(F->fl[at][2] - p[1]);
            if (min(a, b) > 3.0f)
                continue;
            v = a <= b ? F->fl[at][1] : F->fl[at][3];
        }
        s += v * m, w += m;
    }
    return w > 0.01f ? s / w : clampf(1.3f - ny * 1.6f, 0.0f, 1.0f);
}

float nskyOpen(const float *p) { return skyOpenC(p, 1.0f); }

static float fldSC(float x, float z, float y, float lim, float *ok)
{
    const FIELD *F = &s_fld;
    float qx = clampf((x - F->x0) / F->cell - 0.5f, 0.0f, (float)(F->n - 2)),
          qz = clampf((z - F->z0) / F->cell - 0.5f, 0.0f, (float)(F->n - 2)), s = 0.0f;
    int cx = (int)qx, cz = (int)qz, k;
    qx -= (float)cx, qz -= (float)cz;
    for (k = 0; k < 4; k++) {
        float d = F->top[(cz + (k >> 1)) * F->n + cx + (k & 1)] - y;
        float m = clampf(3.0f - 2.0f * fabsf(d) / lim, 0.0f, 1.0f) * (k & 1 ? qx : 1.0f - qx) * (k >> 1 ? qz : 1.0f - qz);
        s += d * m, *ok += m;
    }
    return s;
}

/* nfieldhlsl.h fldLevel in C: how level the ground lies at p, smooth over the faces' edges; ny0: the face's own */
static float fldLevelC(const float *p, float ny0)
{
    const FIELD *F = &s_fld;
    float ny = ny0;
    if (F->n && fabsf((p[0] - F->x0) / F->cell - (float)F->n * 0.5f) < (float)F->n * 0.5f - 4.0f &&
        fabsf((p[2] - F->z0) / F->cell - (float)F->n * 0.5f) < (float)F->n * 0.5f - 4.0f) {
        float lim = 0.45f + 0.6f * min(sqrtf(max(1.0f - ny0 * ny0, 0.0f)) / max(ny0, 0.1f), 4.0f),
              ok = 0.0f, hc = fldSC(p[0], p[2], p[1], lim, &ok), g = 0.0f;
        int k;
        for (k = 0; k < 2; k++) {
            float ex = k ? 0.0f : 0.4f, ez = k ? 0.4f : 0.0f, a = hc - fldSC(p[0] - ex, p[2] - ez, p[1], lim, &ok),
                  b = fldSC(p[0] + ex, p[2] + ez, p[1], lim, &ok) - hc, wa = 1.0f / (0.0016f + a * a), wb = 1.0f / (0.0016f + b * b),
                  q = (a * wa + b * wb) / (wa + wb) / 0.4f;
            g += q * q;
        }
        ny += (min(1.0f / sqrtf(1.0f + g), clampf((ny0 - 0.10f) * 3.2f, 0.0f, 1.0f)) - ny) * clampf(ok * 0.2f, 0.0f, 1.0f);
    }
    return ny;
}

/* the snow lying at p, 0 .. 1 (x 3 cm), n the face's normal; cover: the weather's */
float nsnowDepth(const float *p, const float *n, float cover)
{
    const FIELD *F = &s_fld;
    float nz = fNoiseC(p[0] * 0.7f, p[2] * 0.7f) * 0.6f + fNoiseC(p[0] * 2.3f + 5.3f, p[2] * 2.3f + 5.3f) * 0.4f, ny, v;
    if (cover <= 0.01f)
        return 0.0f;
    ny = fldLevelC(p, n[1]);
    v = skyOpenC(p, n[1]);
    if (v < 1.0f) {
        v = clampf((v + (nz - 0.5f) * 2.4f * v * (1.0f - v) - 0.12f) / 0.68f, 0.0f, 1.0f);
        v = v * v * (3.0f - 2.0f * v);
    }
    return clampf((ny - 0.50f) * 2.7f + (nz - 0.5f) * 0.7f, 0.0f, 1.0f) * v * cover;
}
