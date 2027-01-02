/* the native renderer (RC_NATIVE_RENDER), [Weather] Rain3D: the water the rain has left lying - what the wheels throw out of the
 * puddles, and what drips from the roofs' edges. New code, not in the original game; part of nrain.c (included there).
 *
 * The wheels: a wheel on the ground stands in a puddle where the ground's shader draws one (puddleC, the same noise;
 * under the open sky, on level ground, as wet as [Graphics] Wetness says) or in an older track full of water. The faster
 * the tyre turns or goes and the deeper the water, the more it throws: drops and a thin sheet to the side and back,
 * rings on the water. Where the game makes its own splash (0x531c80: the sea, a stream) there is none of it. Nothing here
 * touches the physics.
 * The roofs: at a map's first rain the lower open edges of all that looks up are found, with 40 cm of air under them. The
 * water of the area behind an edge gathers in drops at fixed places of it; small ones run into the large one, that lets
 * go at 2.6 mm; more rain: sooner, in the storm threads of water. It starts late and goes on after the rain.
 * A drop that falls is one of a common pool: it flies, lands (its splash, a ring in a puddle, a wet spot on dry ground)
 * or meets a car (its water, CarWater). */

#define WD_MAX 2048
#define WE_MAX 200
#define WR_MAX 48
typedef struct WDROP { float p[3], v[3], r, t, low; int kind; } WDROP;      /* kind 1 a drop, 2 a thread's, 3 the
                                                                           * sheet; low: the ground under a roof's drop */
typedef struct WEVT { float p[3], r, t; int kind; } WEVT;
static WDROP s_wd[WD_MAX];
static WEVT s_we[WE_MAX];
static float s_wr[WR_MAX][4];       /* rings: x, z, the clock then, strength */
static int s_nWd, s_nWe, s_nWr;     /* (the next place of each) */
static float s_whl[CARS][6][3];     /* a wheel: its water now 0 .. 1, what it throws 0 .. 1, drops due */
static float s_whlRing[CARS][6];
static const struct COLLOBJ *s_whlCar[CARS];
static ID3D11Buffer *s_wBuf, *s_wEvtBuf;
static ID3D11ShaderResourceView *s_wSrv, *s_wEvtSrv;

/* the tracks' water: when a wheel pressed a 12 cm cell of soft ground first and last */
static struct { int x, z; float t0, t1; } s_rut[4096];

typedef struct EAVE {               /* a piece of a roof's edge */
    float a[3], b[3];               /* its two ends (the lower edge of the fascia) */
    float out[2];                   /* the way off the roof */
    float area;                     /* the roof behind it, m2 */
    float low;                      /* the ground under it */
} EAVE;
#define SITES 9                     /* the places of an edge the water hangs from (1.2 m at most) */
typedef struct ENEAR { int id; float ph[SITES], due; } ENEAR;
static EAVE *s_eave;
static int s_nEave, s_capEave;
#define NEAR_E 96
static ENEAR s_en[NEAR_E];
static int s_nEn;
static float s_enAt, s_roof;        /* s_roof: how much water the roofs give 0 .. 1 */
static struct { float at, pos[3], rate; } s_ear;

static void waterReset(void)
{
    memset(s_wd, 0, sizeof(s_wd)), memset(s_we, 0, sizeof(s_we)), memset(s_wr, 0, sizeof(s_wr));
    memset(s_whl, 0, sizeof(s_whl)), memset((void *)s_whlCar, 0, sizeof(s_whlCar)), memset(s_rut, 0, sizeof(s_rut));
    memset(s_whlRing, 0, sizeof(s_whlRing));
    s_nEn = 0, s_enAt = 0.0f, s_roof = 0.0f, s_ear.rate = 0.0f;
    free(s_eave), s_eave = NULL, s_nEave = s_capEave = s_eaveDone = 0;
}

static void waterRelease(void)
{
    RELEASE(s_wSrv, ID3D11ShaderResourceView);
    RELEASE(s_wBuf, ID3D11Buffer);
    RELEASE(s_wEvtSrv, ID3D11ShaderResourceView);
    RELEASE(s_wEvtBuf, ID3D11Buffer);
}

static WDROP *wdAdd(const float *p, const float *v, float r, int kind)
{
    WDROP *d = &s_wd[s_nWd++ % WD_MAX];
    memcpy(d->p, p, 12), memcpy(d->v, v, 12);
    d->r = r, d->t = 0.0f, d->kind = kind, d->low = 1e9f;
    return d;
}

static void ringAdd(float x, float z, float str)
{
    float *r = s_wr[s_nWr++ % WR_MAX];
    r[0] = x, r[1] = z, r[2] = s_clock, r[3] = str;
}

/* the level's height at x, z in the first view's window that holds it (two players: each has his own) */
static int mapAny(float x, float z, float *h, int *kind)
{
    int v;
    for (v = 0; v < VIEWS; v++)
        if (mapAt(&s_map[v], x, z, h, kind))
            return 1;
    return 0;
}

/* ---- the puddles under a point ---- */

/* the standing water on the ground at x, z (height y) 0 .. 1; rut: the soft ground's tracks count too */
static float waterAt(float x, float y, float z, int *kind)
{
    float h, w = d8Wetness(), p[3], hx0, hx1, hz0, hz1, ny, fs;
    int k = RK_NONE, i;
    if (kind)
        *kind = RK_NONE;
    if (!g_modern.wetness || !g_modern.materials || w < 0.3f || !mapAny(x, z, &h, &k) || fabsf(h - y) > 0.12f)
        return 0.0f;
    if (kind)
        *kind = k;
    if (k == RK_WATER || k == RK_PLANT || k == RK_NONE || k == RK_METAL || k == RK_WOOD)
        return 0.0f;
    if (!mapAny(x - 0.13f, z, &hx0, NULL) || !mapAny(x + 0.13f, z, &hx1, NULL) || !mapAny(x, z - 0.13f, &hz0, NULL) ||
        !mapAny(x, z + 0.13f, &hz1, NULL))
        return 0.0f;
    hx0 = (hx1 - hx0) / 0.26f, hz0 = (hz1 - hz0) / 0.26f;
    ny = 1.0f / sqrtf(1.0f + hx0 * hx0 + hz0 * hz0);
    p[0] = x, p[1] = h, p[2] = z;
    fs = clampf((fldLevelC(p, ny) - 0.92f) * 15.0f, 0.0f, 1.0f) * (k == RK_LOOSE || k == RK_WET ? clampf((ny - 0.68f) * 7.0f, 0.0f, 1.0f) : clampf((ny - 0.955f) * 25.0f, 0.0f, 1.0f));     /* (nrmathlsl.h s_mtPost: the same slope) */
    w *= clampf(fs * 5.0f, 0.0f, 1.0f) * clampf((nskyOpen(p) - 0.4f) * 2.0f, 0.0f, 1.0f);
    if (w <= 0.0f)
        return 0.0f;
    h = puddleC(x, z, 0.5f - (1.0f - fs) * (0.25f / 0.16f));
    if (k == RK_LOOSE || k == RK_WET) {     /* (an older track) */
        int cx = (int)floorf(x / 0.12f), cz = (int)floorf(z / 0.12f);
        i = (int)(((unsigned)cx * 73856093u ^ (unsigned)cz * 19349663u) >> 4 & 4095u);
        if (s_rut[i].t1 > 0.0f && s_rut[i].x == cx && s_rut[i].z == cz) {
            if (s_clock - s_rut[i].t0 > 1.5f && s_clock - s_rut[i].t0 < 90.0f)
                h = max(h, 0.45f * clampf((w - 0.5f) * 2.0f, 0.0f, 1.0f));
        } else
            s_rut[i].x = cx, s_rut[i].z = cz, s_rut[i].t0 = s_clock;
        s_rut[i].t1 = s_clock;
    }
    return h * w;
}

/* ---- the wheels ---- */

static void wheelsStep(float dt)
{
    int i, k, j, n;
    for (i = 0; i < CARS; i++) {
        const float *m, *vel;
        struct COLLOBJ *obj;
        struct CARPHYS *c;
        CARW *cw = &s_car[i];
        float sp, dir[3], side[3], up[3], most = 0.0f;
        if (!racerCar(i, &m, NULL, &vel, &obj) || !vel || !(c = racerPhys(obj)) || cw->dist > 24.0f || cw->car != obj ||
            !cw->seen) {
            memset(s_whl[i], 0, sizeof(s_whl[i]));
            s_whlCar[i] = NULL;
            continue;
        }
        s_whlCar[i] = obj;
        for (k = 0; k < 3; k++)
            dir[k] = m[8 + k], side[k] = m[k], up[k] = m[4 + k];
        unit3(dir), unit3(side), unit3(up);
        sp = dot3(vel, dir);
        for (j = 0; j < 6; j++) {
            float *w = s_whl[i][j], at[3], rad, turn, go, thr, q, own;
            int kind, on;
            if (j >= c->nWheels) {
                w[0] = w[1] = 0.0f;
                continue;
            }
            carPhysWheelCentre(c, j, 1, at);
            rad = c->w[j].radius;
            for (k = 0; k < 3; k++)
                at[k] -= up[k] * rad;
            q = 0.0f;
            if (mapAny(at[0], at[2], &go, NULL) && at[1] - go < 0.025f + 0.004f * fabsf(sp) && up[1] > 0.5f &&
                !carPhysWaterRec(c, j, &own)) {
                for (on = 0, k = -1; k <= 1; k++, on++) /* (the contact patch: its middle and both sides) */
                    q += waterAt(at[0] + side[0] * 0.022f * (float)k, go, at[2] + side[2] * 0.022f * (float)k, &kind) / 3.0f;
                at[1] = go;
            }
            w[0] += (q - w[0]) * min(dt * 25.0f, 1.0f);
            turn = (c->w[j].roll + c->w[j].slip) * rad;     /* the tyre's own speed */
            go = max(fabsf(sp), fabsf(turn));
            thr = w[0] * clampf((go - 0.5f) / 7.0f, 0.0f, 1.0f);
            w[1] = w[0] > 0.03f ? thr : 0.0f;
            most = max(most, w[1]);
            if (q < 0.03f || go < 0.12f) {
                w[2] = 0.0f;
                continue;
            }
            /* rings: slow, one by one; fast, the wake */
            s_whlRing[i][j] += dt * (2.0f + 2.2f * min(go, 5.0f));
            if (s_whlRing[i][j] > 1.0f) {
                s_whlRing[i][j] = 0.0f;
                ringAdd(at[0], at[2], clampf(0.18f + 0.07f * go, 0.0f, 0.6f) * min(q * 1.6f, 1.0f));
            }
            w[2] += dt * (3.0f * min(go, 1.0f) + 1300.0f * powf(thr, 1.2f));
            for (n = 0; w[2] >= 1.0f && n < 60; n++) {
                float p[3], v[3], s = frnd() < 0.5f ? -1.0f : 1.0f, u = frnd(), hi = frnd(), o = 0.35f + 1.0f * u, bk, lift;
                int sheet = thr > 0.12f && frnd() < 0.45f;
                float back = frnd() * dt;       /* (along the way of this frame) */
                w[2] -= 1.0f;
                bk = turn * (0.10f + 0.22f * frnd());       /* (the tread takes it round and lets it go backwards) */
                o *= 0.30f + 0.30f * go, lift = (0.45f + 0.40f * min(go, 6.0f)) * (0.25f + 0.95f * hi * hi);
                if (sheet)
                    o = (0.75f + 0.25f * u) * (0.35f + 0.27f * go), lift = (0.45f + 0.36f * min(go, 6.0f)) * (0.15f + 0.85f * hi);
                for (k = 0; k < 3; k++) {
                    p[k] = at[k] + side[k] * s * (0.018f + 0.012f * frnd()) - dir[k] * 0.02f * frnd() * (sp < 0.0f ? -1.0f : 1.0f);
                    v[k] = side[k] * s * o - dir[k] * bk + vel[k] * (sheet ? 0.80f : 0.45f + 0.35f * hi);
                    p[k] -= vel[k] * back;
                }
                p[1] += 0.004f, v[1] += lift;
                for (k = 0; k < 3; k++)
                    v[k] = clampf(v[k], -9.0f, 9.0f);
                wdAdd(p, v, sheet ? 0.006f + 0.008f * frnd() : (0.0009f + 0.0021f * u * u * u) * (0.7f + 0.5f * thr), sheet ? 3 : 1);
                if (g_modern.carWater && !sheet && frnd() < 0.16f && cw->cap && cw->m.n) {      /* up on the car's own side */
                    float a[3], d[3], hit[3];
                    int t;
                    for (k = 0; k < 3; k++) {
                        float q3[3], l2 = dot3(m + 4 * k, m + 4 * k), x;
                        for (t = 0; t < 3; t++)
                            q3[t] = at[t] + side[t] * s * 0.06f - m[12 + t];
                        a[k] = dot3(q3, m + 4 * k) / l2;
                        x = k == 0 ? -s * (0.15f + 0.5f * frnd()) : k == 1 ? 0.35f + 0.5f * frnd() : -(sp < 0.0f ? -1.0f : 1.0f) * 0.8f * frnd();
                        d[k] = x;
                    }
                    unit3(d);
                    if ((t = meshRay(&cw->m, a, d, 0.35f, hit)) >= 0)
                        dropPut(cw, t, hit, d, 0.0009f + 0.0016f * frnd());
                }
            }
        }
        if (most > 0.05f) {         /* it wets the car and washes it a little (0x52e490's own washing, slower) */
            if (g_modern.carWater)
                cw->wet = min(cw->wet + dt * most * 0.25f, 1.0f);
            if (c->sfx)
                c->sfx->dirt = dustDirtWash(c->sfx->dirt, dt * most * 0.25f);
        }
    }
}

float nrainWheelWater(const struct COLLOBJ *car, int wheel, float *throws)
{
    int i;
    if (throws)
        *throws = 0.0f;
    for (i = 0; i < CARS && wheel >= 0 && wheel < 6; i++)
        if (car && s_whlCar[i] == car && g_modern.rain3d) {
            if (throws)
                *throws = s_whl[i][wheel][1];
            return s_whl[i][wheel][0] > 0.03f ? s_whl[i][wheel][0] : 0.0f;
        }
    return 0.0f;
}

/* ---- the roofs' edges ---- */

/* the highest surface at x, z under y; -1e9 none */
static float under(float x, float z, float y, int *kind)
{
    int gx = (int)floorf(x / TILE_M) + GRID / 2, gz = (int)floorf(z / TILE_M) + GRID / 2, i;
    float best = -1e9f;
    if (!s_tileTri || gx < 0 || gz < 0 || gx >= GRID || gz >= GRID)
        return best;
    for (i = s_tileAt[gz * GRID + gx]; i < s_tileAt[gz * GRID + gx + 1]; i++) {
        const RTRI *t = &s_tri[s_tileTri[i]];
        float ax = t->p[0][0] - x, az = t->p[0][2] - z, bx = t->p[1][0] - x, bz = t->p[1][2] - z, cx = t->p[2][0] - x,
              cz = t->p[2][2] - z, u = bx * cz - bz * cx, v = cx * az - cz * ax, w = ax * bz - az * bx, s, h;
        if (t->blend || t->kind == RK_PLANT || ((u < 0.0f || v < 0.0f || w < 0.0f) && (u > 0.0f || v > 0.0f || w > 0.0f)) ||
            fabsf(s = u + v + w) < 1e-9f)
            continue;
        h = (u * t->p[0][1] + v * t->p[1][1] + w * t->p[2][1]) / s;
        if (h < y && h > best) {
            best = h;
            if (kind)
                *kind = t->kind;
        }
    }
    return best;
}

typedef struct EEDGE { unsigned long long a, b; int tri; float down; } EEDGE;    /* tri -1: an upright or steep face */

static unsigned long long wkey(const float *p)     /* (4 mm; the level lies within +- 4 km) */
{
    int k;
    unsigned long long r = 0;
    for (k = 0; k < 3; k++)
        r = r << 21 | (unsigned long long)(((int)floorf(p[k] * 250.0f + 0.5f) + 0x100000) & 0x1fffff);
    return r;
}

static int eedgeCmp(const void *x, const void *y)
{
    const EEDGE *a = (const EEDGE *)x, *b = (const EEDGE *)y;
    return a->a < b->a ? -1 : a->a > b->a ? 1 : a->b < b->b ? -1 : a->b > b->b ? 1 : a->tri - b->tri;
}

static void eaveAdd(const float *a, const float *b, const float *n, const float *mid, float drop)
{
    float d[3], o[2], l, area, y = 0.5f * (a[1] + b[1]), x, z, p[3], low, last;
    int i, k, parts, kind = RK_NONE;
    for (k = 0; k < 3; k++)
        d[k] = b[k] - a[k];
    l = sqrtf(d[0] * d[0] + d[2] * d[2]);
    if (l < 0.06f || fabsf(d[1]) > l * 0.9f)
        return;
    o[0] = d[2] / l, o[1] = -d[0] / l;
    x = 0.5f * (a[0] + b[0]), z = 0.5f * (a[2] + b[2]);
    if ((mid[0] - x) * o[0] + (mid[2] - z) * o[1] > 0.0f)
        o[0] = -o[0], o[1] = -o[1];
    if (n[0] * o[0] + n[2] * o[1] < -0.03f)     /* (the roof falls the other way) */
        return;
    if (drop > 0.6f)                /* a wall under it: the water runs down that */
        return;
    low = under(x + o[0] * 0.05f, z + o[1] * 0.05f, y - drop - 0.02f, &kind);
    if (low < -1e8f || y - drop - low < 0.4f || under(x + o[0] * 0.05f, z + o[1] * 0.05f, y + 0.3f, NULL) > y - drop - 0.1f)
        return;
    p[0] = x - o[0] * 0.1f, p[1] = y + 0.1f, p[2] = z - o[1] * 0.1f;
    if (nskyOpen(p) < 0.6f)
        return;
    for (area = 0.1f, last = y, i = 1; i <= 16; i++) {      /* (uphill as far as it goes on: 8 m at most) */
        float h = under(x - o[0] * 0.5f * (float)i, z - o[1] * 0.5f * (float)i, last + 0.45f, NULL);
        if (h < last - 0.05f)
            break;
        area += 0.5f, last = h;
    }
    if (n[0] * o[0] + n[2] * o[1] < 0.03f)      /* (level: it goes over every edge) */
        area = min(area, 2.0f) * 0.6f;
    parts = (int)(l / 1.2f) + 1;
    for (i = 0; i < parts; i++) {
        EAVE *e;
        if (s_nEave == s_capEave) {
            int cap = s_capEave ? s_capEave * 2 : 1024;
            EAVE *q = cap > 32768 ? NULL : (EAVE *)realloc(s_eave, (size_t)cap * sizeof(EAVE));
            if (!q)
                return;
            s_eave = q, s_capEave = cap;
        }
        e = &s_eave[s_nEave];
        for (k = 0; k < 3; k++) {
            e->a[k] = a[k] + d[k] * (float)i / (float)parts, e->b[k] = a[k] + d[k] * (float)(i + 1) / (float)parts;
            if (k == 1)
                e->a[k] -= drop, e->b[k] -= drop;
        }
        e->out[0] = o[0], e->out[1] = o[1], e->low = low;
        e->area = area * l / (float)parts;
        if (e->area > 0.03f)        /* (a plank's end: nothing to speak of) */
            s_nEave++;
    }
}

static void eavesFind(void)
{
    EEDGE *e;
    long long t0 = platCounter();
    int i, k, n = 0, m;
    s_eaveDone = 1;
    if (!s_nTri || !(e = (EEDGE *)malloc((size_t)(s_nTri + s_nVert) * 3 * sizeof(EEDGE))))
        return;
    for (i = 0; i < s_nTri + s_nVert; i++) {
        const RTRI *t = i < s_nTri ? &s_tri[i] : &s_vert[i - s_nTri];
        int roof = i < s_nTri && t->up && !t->steep;
        float lo = min(t->p[0][1], min(t->p[1][1], t->p[2][1]));
        if (t->blend || t->kind == RK_WATER || t->kind == RK_PLANT || t->kind == RK_NONE)
            continue;
        for (k = 0; k < 3; k++) {
            const float *a = t->p[k], *b = t->p[(k + 1) % 3];
            unsigned long long ka = wkey(a), kb = wkey(b);
            e[n].a = min(ka, kb), e[n].b = max(ka, kb), e[n].tri = roof ? i * 3 + k : -1;
            e[n].down = max(0.5f * (a[1] + b[1]) - lo, 0.0f);
            n++;
        }
    }
    qsort(e, (size_t)n, sizeof(EEDGE), eedgeCmp);
    for (i = 0; i < n; i = m) {
        int roofs = 0, at = -1;
        float down = 0.0f;
        for (m = i; m < n && e[m].a == e[i].a && e[m].b == e[i].b; m++)
            if (e[m].tri >= 0)
                roofs++, at = e[m].tri;
            else
                down = max(down, e[m].down);
        if (roofs == 1) {               /* (nothing goes on level or uphill from it) */
            const RTRI *t = &s_tri[at / 3];
            float u[3], v[3], nn[3], mid[3];
            for (k = 0; k < 3; k++)
                u[k] = t->p[1][k] - t->p[0][k], v[k] = t->p[2][k] - t->p[0][k],
                mid[k] = (t->p[0][k] + t->p[1][k] + t->p[2][k]) / 3.0f;
            cross3(u, v, nn);
            if (unit3(nn) < 1e-9f)
                continue;
            if (nn[1] < 0.0f)
                nn[0] = -nn[0], nn[1] = -nn[1], nn[2] = -nn[2];
            eaveAdd(t->p[at % 3], t->p[(at % 3 + 1) % 3], nn, mid, down);
        }
    }
    free(e);
    logMsg("Rain: %i pieces of roof edges drip, found in %.0f ms (%i KB)", s_nEave,
           (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq(), (int)(s_nEave * sizeof(EAVE) / 1024));
    if (getenv("RCCARSRE_PUDSCAN"))     /* (test aid: where they are) */
        for (i = 0; i < s_nEave; i += max(s_nEave / 40, 1))
            logMsg("Rain: EAVE %.1f %.1f %.1f out %.2f %.2f area %.1f low %.1f", (double)s_eave[i].a[0], (double)s_eave[i].a[1],
                   (double)s_eave[i].a[2], (double)s_eave[i].out[0], (double)s_eave[i].out[1], (double)s_eave[i].area,
                   (double)s_eave[i].low);
}

static float siteU(int id, int s) { return ((float)s + 0.2f + 0.6f * hf(ih(id, s, 0x3a1u))) / (float)SITES; }

/* the nearest eye to p, squared */
static float eyes2(const float *p)
{
    float best = 1e30f, d[3];
    int v, k;
    for (v = 0; v < VIEWS; v++)
        if (s_sees[v].at >= 0.0f && s_clock - s_sees[v].at < 0.25f) {
            for (k = 0; k < 3; k++)
                d[k] = p[k] - s_cam[v].eye[k];
            best = min(best, dot3(d, d));
        }
    return best;
}

#define FAR_E 22.0f

static float weatherDrips(void)
{
    const WEATHERDEF *d = weatherDef();
    return d ? d->rainDrips : 1.0f;
}

static void eavesStep(float dt)
{
    int i, j, k;
    float all = 0.0f, pos[3] = {0, 0, 0}, wsum = 0.0f;
    s_roof += s_roof < s_strength ? min(dt / 6.0f, s_strength - s_roof) : -min(dt / 18.0f, s_roof - s_strength);
    if (!s_nEave || s_roof < 0.04f)
        return;
    if (s_clock > s_enAt || s_clock < s_enAt - 1.0f) {      /* the near ones, four times a second */
        ENEAR old[NEAR_E];
        int n = s_nEn;
        float best[NEAR_E];
        memcpy(old, s_en, sizeof(old));
        s_nEn = 0, s_enAt = s_clock + 0.25f;
        for (i = 0; i < s_nEave; i++) {
            const EAVE *e = &s_eave[i];
            float p[3], d;
            for (k = 0; k < 3; k++)
                p[k] = 0.5f * (e->a[k] + e->b[k]);
            if ((d = eyes2(p)) > FAR_E * FAR_E || !inViews(p, 1.5f))
                continue;
            for (j = min(s_nEn, NEAR_E - 1); j > 0 && best[j - 1] > d; j--)
                best[j] = best[j - 1], s_en[j] = s_en[j - 1];
            if (j < s_nEn || s_nEn < NEAR_E) {
                best[j] = d, s_en[j].id = i;
                s_nEn = min(s_nEn + 1, NEAR_E);
            }
        }
        for (i = 0; i < s_nEn; i++) {
            for (j = 0; j < n && old[j].id != s_en[i].id; j++)
                ;
            if (j < n)
                s_en[i] = old[j];
            else
                for (s_en[i].due = 0.0f, k = 0; k < SITES; k++)
                    s_en[i].ph[k] = frnd();
        }
    }
    for (i = 0; i < s_nEn; i++) {
        const EAVE *e = &s_eave[s_en[i].id];
        /* the water: drops a second of the whole piece, shared by its places (each has its own share) */
        float q = 1.2f * min(e->area, 5.0f) * s_roof * (1.0f + 4.0f * s_storm) * weatherDrips(), p[3], d;
        for (k = 0; k < 3; k++)
            p[k] = 0.5f * (e->a[k] + e->b[k]);
        d = max(eyes2(p), 0.25f);
        p[1] = e->low;
        for (k = 0; k < 3; k++)
            pos[k] += p[k] * q / d;
        wsum += q / d, all += q;
        for (j = 0; j < SITES; j++) {
            float share = 0.25f + 1.9f * hf(ih(s_en[i].id, j, 0x77u)), v[3] = {0, 0, 0}, rate = min(q * share / (float)SITES, 14.0f);
            float u = siteU(s_en[i].id, j);
            s_en[i].ph[j] += dt * rate;
            if (s_en[i].ph[j] < 1.0f)
                continue;
            s_en[i].ph[j] = min(s_en[i].ph[j] - 1.0f, 0.5f);
            for (k = 0; k < 3; k++)
                p[k] = e->a[k] + (e->b[k] - e->a[k]) * u;
            p[0] += e->out[0] * 0.004f, p[2] += e->out[1] * 0.004f, p[1] -= 0.004f;
            v[0] = s_vel[0] * 0.05f, v[2] = s_vel[2] * 0.05f, v[1] = -0.05f - 0.10f * min(rate, 6.0f);
            {
                float low = under(p[0] + e->out[0] * 0.05f, p[2] + e->out[1] * 0.05f, p[1] - 0.1f, NULL);
                wdAdd(p, v, 0.0021f + 0.0006f * frnd(), rate > 3.0f ? 2 : 1)->low = low;
                if (rate > 3.0f || d < 9.0f) {      /* (small ones break off behind the large one) */
                    v[1] *= 0.5f, p[1] += 0.004f;
                    wdAdd(p, v, 0.0009f + 0.0005f * frnd(), 1)->low = low;
                }
            }
        }
    }
    s_ear.rate = all, s_ear.at = s_clock;
    {   /* (test aid RCCARSRE_PUDSCAN: the near edges, now and then) */
        static float at;
        if ((s_clock > at || s_clock < at - 5.0f) && getenv("RCCARSRE_PUDSCAN")) {
            const EAVE *e = &s_eave[s_en[0].id];
            at = s_clock + 4.0f;
            logMsg("Rain: DRIPS %i edges near, %.1f drops a second, roofs %.2f; the nearest %.2f %.2f %.2f - %.2f %.2f %.2f, area %.1f, "
                   "low %.1f", s_nEn, (double)all, (double)s_roof, (double)e->a[0], (double)e->a[1], (double)e->a[2], (double)e->b[0],
                   (double)e->b[1], (double)e->b[2], (double)e->area, (double)e->low);
        }
    }
    for (k = 0; k < 3 && wsum > 0.0f; k++)
        s_ear.pos[k] = pos[k] / wsum;
}

int nrainDripNear(const float *ear, float *pos, float *rate)
{
    (void)ear;                      /* (weighed by the distance from the views' eyes) */
    if (!g_modern.rain3d || !(s_ear.rate > 0.0f) || fabsf(s_clock - s_ear.at) > 0.5f)
        return 0;
    memcpy(pos, s_ear.pos, 12);
    *rate = s_ear.rate;
    return 1;
}

/* ---- the drops in the air ---- */

static void dropsStep(float dt)
{
    int i, k, c;
    for (i = 0; i < WD_MAX; i++) {
        WDROP *d = &s_wd[i];
        float h, old[3], life = d->kind == 3 ? 0.36f : 2.5f;
        int kind;
        if (!(d->r > 0.0f))
            continue;
        d->t += dt;
        if (d->t > life) {
            d->r = 0.0f;
            continue;
        }
        memcpy(old, d->p, 12);
        d->v[1] -= 9.81f * dt;
        for (k = 0; k < 3; k++) {
            d->v[k] -= d->v[k] * min(dt * (d->kind == 3 ? 4.5f : 0.6f), 1.0f);
            d->p[k] += d->v[k] * dt;
        }
        if (d->kind == 3)
            continue;
        if (d->t > 0.04f)
            for (c = 0; c < CARS; c++) {    /* a car in its way */
                CARW *cw = &s_car[c];
                const float *m = cw->inst ? cw->inst->matrix : NULL;
                float o[3], ray[3], hit[3], q[3], len;
                int t, j;
                if (!cw->seen || !m || !cw->m.n || fabsf(d->p[0] - m[12]) > 0.4f || fabsf(d->p[2] - m[14]) > 0.4f ||
                    fabsf(d->p[1] - m[13]) > 0.4f)
                    continue;
                for (k = 0; k < 3; k++) {
                    float l2 = dot3(m + 4 * k, m + 4 * k);
                    for (j = 0; j < 3; j++)
                        q[j] = old[j] - m[12 + j];
                    o[k] = dot3(q, m + 4 * k) / l2;
                    for (j = 0; j < 3; j++)
                        q[j] = d->p[j] - old[j];
                    ray[k] = dot3(q, m + 4 * k) / l2;
                }
                len = unit3(ray);
                if ((t = meshRay(&cw->m, o, ray, len, hit)) < 0)
                    continue;
                if (d->r > 0.0012f)
                    eventAdd(cw, t, hit, ray, min(0.0035f + 3.0f * d->r, 0.011f), s_clock);
                if (g_modern.carWater)
                    dropPut(cw, t, hit, ray, d->r);
                d->r = 0.0f;
                break;
            }
        if (!(d->r > 0.0f) || !mapAny(d->p[0], d->p[2], &h, &kind))
            continue;
        if (d->low < 1e8f && h > d->low + 0.3f && h > d->p[1] - 0.05f)      /* (the roof itself is in this map) */
            h = d->low, kind = RK_HARD;
        else if (h > d->p[1] + 0.35f)       /* (under a roof: the ground there is not in this map) */
            h = under(d->p[0], d->p[2], old[1], &kind);
        if (d->p[1] > h)
            continue;
        if (old[1] >= h - 0.15f && kind != RK_PLANT && kind != RK_NONE) {
            WEVT *e = &s_we[s_nWe++ % WE_MAX];
            int k2;
            float w = waterAt(d->p[0], h, d->p[2], &k2);
            e->p[0] = d->p[0], e->p[1] = h, e->p[2] = d->p[2], e->r = d->r, e->t = s_clock, e->kind = w > 0.4f ? 9 : kind;
            if (w > 0.4f && d->kind == 1 && d->t < 0.6f && old[1] < h + 0.1f && d->v[0] * d->v[0] + d->v[2] * d->v[2] > 0.25f)
                e->r *= 0.45f;      /* (the wheels' own spray: small ones) */
            if (w > 0.4f && d->r > 0.001f)
                ringAdd(d->p[0], d->p[2], clampf(d->r * 160.0f, 0.1f, 0.45f));
        }
        d->r = 0.0f;
    }
}

static void waterStep(float dt)
{
    if (!g_modern.rain3d || !(dt > 0.0f))
        return;
    wheelsStep(dt);
    eavesStep(dt);
    dropsStep(dt);
}

/* the rings for the ground's shader (nrmathlsl.h wheelRings): how many */
static int waterRings(float *o)
{
    int i, n = 0;
    for (i = 0; i < WR_MAX; i++)
        if (s_wr[i][3] > 0.0f && s_clock - s_wr[i][2] < 1.0f)
            memcpy(o + 4 * n++, s_wr[i], 16);
    return n;
}

#define WB_MAX 4096

static void waterDraw(ID3D11DeviceContext *ctx)
{
    D3D11_MAPPED_SUBRESOURCE mp;
    int i, j, k, n = 0, ev = 0, spots = 0;
    if (!s_wSrv && (!typedBuffer(WB_MAX * 2, DXGI_FORMAT_R32G32B32A32_UINT, &s_wBuf, &s_wSrv) ||
                    !typedBuffer(WE_MAX * 2, DXGI_FORMAT_R32G32B32A32_FLOAT, &s_wEvtBuf, &s_wEvtSrv))) {
        waterRelease();
        return;
    }
    memset(s_c.world, 0, sizeof(s_c.world));
    for (k = 0; k < 4; k++)
        s_c.world[k * 5] = 1.0f;
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s_wBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp)))
        return;
    {
        unsigned *o = (unsigned *)mp.pData;
        /* the wet spots under the edges, where the ground's own wetness does not show them yet */
        float dry = 1.0f - (g_modern.wetness && g_modern.materials ? d8Wetness() : 0.0f), a = dry * min(s_roof * 1.6f, 1.0f);
        for (i = 0; i < s_nEn && a > 0.02f; i++) {
            const EAVE *e = &s_eave[s_en[i].id];
            for (j = 0; j < SITES && n < WB_MAX; j++, n++, spots++) {
                float u = siteU(s_en[i].id, j), p[3], up[3] = {0, 1, 0}, t[3] = {1, 0, 0}, h;
                p[0] = e->a[0] + (e->b[0] - e->a[0]) * u + e->out[0] * 0.02f;
                p[2] = e->a[2] + (e->b[2] - e->a[2]) * u + e->out[1] * 0.02f;
                p[1] = e->low + 0.002f;
                if (mapAny(p[0], p[2], &h, NULL) && fabsf(h - e->low) < 0.6f)
                    p[1] = h + 0.002f;
                beadPut(o + n * 8, p, up, t, 0.05f + 0.05f * hf(ih(s_en[i].id, j, 9u)), 0.09f, 4, a, a, 0.5f);
            }
        }
        /* the drops that gather at the edges near the eyes: the large one of each place, two that run into it */
        for (i = 0; i < s_nEn && s_roof > 0.04f; i++) {
            const EAVE *e = &s_eave[s_en[i].id];
            float along[3], l;
            for (k = 0; k < 3; k++)
                along[k] = e->b[k] - e->a[k];
            l = unit3(along);
            if (eyes2(e->a) > 81.0f && eyes2(e->b) > 81.0f)
                continue;
            for (j = 0; j < SITES && n + 3 < WB_MAX; j++) {
                float ph = s_en[i].ph[j], u = siteU(s_en[i].id, j) * l, vol = 0.05f + 0.55f * ph, p[3], dn[3] = {0, -1, 0}, r;
                int s;
                for (s = 0; s < 2; s++) {       /* (gone into the large one at 0.55 and 0.85 of its time) */
                    float end = s ? 0.85f : 0.55f, h = hf(ih(s_en[i].id, j * 2 + s, 0x51u)), off = (s ? -1.0f : 1.0f) * (0.012f + 0.02f * h), g;
                    if (ph >= end) {
                        vol += 0.2f;
                        continue;
                    }
                    g = clampf((ph - end + 0.12f) / 0.12f, 0.0f, 1.0f);
                    r = 0.0015f * cbrtf(0.1f + 0.9f * ph / end);
                    for (k = 0; k < 3; k++)
                        p[k] = e->a[k] + along[k] * (u + off * (1.0f - g * g));
                    p[0] += e->out[0] * 0.004f, p[2] += e->out[1] * 0.004f, p[1] -= r * 0.7f;
                    beadPut(o + n++ * 8, p, dn, dn, r, r * 1.05f, 2, 0.9f, 0.9f, h);
                }
                r = 0.0026f * cbrtf(vol);
                for (k = 0; k < 3; k++)
                    p[k] = e->a[k] + along[k] * u;
                p[0] += e->out[0] * 0.004f, p[2] += e->out[1] * 0.004f, p[1] -= r * (0.6f + 0.7f * vol);
                beadPut(o + n++ * 8, p, dn, dn, r, r * (1.0f + 0.7f * vol * vol), 2, 0.9f, 0.9f, 0.3f);
            }
        }
        for (i = 0; i < WD_MAX && n < WB_MAX; i++) {
            const WDROP *d = &s_wd[i];
            float t[3], sp;
            if (!(d->r > 0.0f))
                continue;
            memcpy(t, d->v, 12);
            if ((sp = unit3(t)) < 1e-3f)
                t[1] = -1.0f;
            if (d->kind == 3) {         /* the sheet: soft shreds that widen and thin out */
                float g = d->t / 0.36f, r = d->r * (1.0f + 2.2f * g);
                beadPut(o + n++ * 8, d->p, t, t, min(r, 0.09f), min(r * (1.6f + 0.35f * min(sp, 6.0f)), 0.2f), 3,
                        0.46f * (1.0f - g) * (1.0f - g * g) * min(d->t * 60.0f + 0.2f, 1.0f), 0.0f, hf(ih(i, (int)(d->r * 1e6f), 3u)));
            } else
                beadPut(o + n++ * 8, d->p, t, t, d->r, d->kind == 2 ? 0.012f + 0.014f * min(sp, 4.0f) : max(d->r * 1.1f, (d->low < 1e8f ? 0.0075f : 0.0030f) * min(sp, 6.0f)),
                        2, d->low < 1e8f ? 0.9f : 0.62f, 0.9f, 0.3f);
        }
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s_wBuf, 0);
    ID3D11DeviceContext_VSSetShaderResources(ctx, 23, 1, &s_wSrv);
    s_c.layer[0] = 0.0f;
    cbUp(ctx);
    if (spots) {
        pipe(ctx, VS_BEAD, PS_SPOT, s_bMul, s_dsTest, s_rsFilm);
        ID3D11DeviceContext_DrawInstanced(ctx, 6, (UINT)spots, 0, 0);
    }
    if (n > spots) {
        s_c.layer[0] = (float)spots;
        cbUp(ctx);
        pipe(ctx, VS_BEAD, PS_BEAD, s_bAdd, s_dsTest, s_rs);
        ID3D11DeviceContext_DrawInstanced(ctx, 6, (UINT)(n - spots), 0, 0);
    }
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s_wEvtBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp))) {
        float *o = (float *)mp.pData;
        for (i = 0; i < WE_MAX; i++) {
            const WEVT *e = &s_we[i];
            if (!(e->r > 0.0f) || s_clock - e->t > 0.4f)
                continue;
            memcpy(o, e->p, 12), o[3] = s_clock - e->t;
            o[4] = 0.0f, o[5] = (float)(e->kind + 1), o[6] = 0.0f;   /* (the length of the normal: its kind + 1) */
            o[7] = min(0.0015f + 3.2f * e->r, 0.0115f);
            o += 8, ev++;
        }
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s_wEvtBuf, 0);
    }
    if (ev) {
        s_c.layer[1] = 1.0f, s_c.layer[2] = 1.0f;
        cbUp(ctx);
        pipe(ctx, VS_SPLASHCAR, PS_SPLASH, s_bAdd, s_dsTest, s_rs);
        ID3D11DeviceContext_VSSetShaderResources(ctx, 23, 1, &s_wEvtSrv);
        ID3D11DeviceContext_DrawInstanced(ctx, 114, (UINT)ev, 0, 0);
        s_c.layer[2] = 0.0f;
    }
    {
        ID3D11ShaderResourceView *none = NULL;
        ID3D11DeviceContext_VSSetShaderResources(ctx, 23, 1, &none);
    }
}
