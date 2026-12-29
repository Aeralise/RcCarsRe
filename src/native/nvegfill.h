/* the native renderer (RC_NATIVE_RENDER), [Nature] Foliage: the crowns filled out. New code, not in the original game, whose trees
 * and bushes are a few flat leaf cards. A part of nveg.c (included there once), not a header of its own.
 *
 * Every foliage object of the level gets, per shader entry with a leaf texture, one more mesh in the entry's own
 * vertex format, made from the entry's own faces and texture; ndrv3d.c draws it right after the entry, in the same
 * pass, so it takes the same light map, vertex light, fog, snow, night, lamps, shadow and alpha test. The entry's
 * faces are welded into cards (faces with common corners); by its card a crown grows in one of four ways:
 *  - LIMB (a palm's fronds, a fir's branches, leaves on their own stalk: a card lying outwards from the crown's
 *    middle): whole copies of the limb, bent the same, turned about the crown's axis between the others, a little
 *    shorter; a palm also gets young, steeper ones;
 *  - SPRITE (a tree or a branch painted on upright cards that cut through each other): leaf clusters, quads that show a
 *    part of the same card with a ragged round edge, at the height they are painted at, turned about the axis to
 *    any side and out towards the painted outline, so the outline becomes a body of revolution;
 *  - PLANT (upright cards lower than PLANT_H): a copy of the card turned about the axis;
 *  - ROW (a row of trees painted on big cards end to end): clusters before and behind the card.
 * All stay within 12 % of the crown's box. A record a vertex (t31: the point it shrinks to, its crown, its rank, which
 * corner of a cluster) lets the vertex shader thin them out with the distance, each shrinking to nothing by its
 * rank, and close to the eye (nveghlsl.h vegFolWind); the index lists are sorted by rank, so the CPU draws a prefix.
 * Visual only: no collision, nothing for the physics or the network. */

#define PLANT_H 0.9f                /* a crown lower than this is a plant (m) */
#define FILL_CELL 12.0f             /* the crowns of an object drawn together (m) */
#define FILL_FAR 95.0f              /* the last clusters end here, the first at FILL_NEAR (m) */
#define FILL_NEAR 13.0f
#define FILL_CAST_RANK 0.45f        /* the share of them that casts the realtime shadow */
#define FILL_OUT 1.12f
#define FILL_MAX_VERTS 400000       /* an entry's */

enum { FK_LIMB, FK_SPRITE, FK_PLANT, FK_ROW };

typedef struct FILLCHUNK {
    int first, count;               /* its indices */
    int nRank;                      /* its steps in s_fillRank: the indices up to each 1/16 of the rank */
    int upTo[17];
    float sph[4];
} FILLCHUNK;

typedef struct FILL {
    const R3DOBJ *o;
    const void *src;                /* the entry's mesh it was made from (made again when that is another one) */
    int entry;
    NRMESH *m;                      /* NULL: nothing to add */
    ID3D11Buffer *rec;
    ID3D11ShaderResourceView *recSrv;
    FILLCHUNK *chunk;
    int nChunk;
    struct FILL *next;
} FILL;

#define FILL_SLOTS 1024
static FILL *s_fill[FILL_SLOTS];
static const FILL *s_fillCur;       /* the one being drawn (nvegFoliageBind) */
static float s_fillEye[3];          /* the view's eye (the casters' pass has another view matrix) */
static int s_fillN, s_fillTris, s_fillKind[4];
static double s_fillMs;

typedef struct FILLV {              /* the build's output */
    unsigned char *v;
    float (*rec)[4];
    int n, cap, stride;
    unsigned *idx;                  /* triangles, */
    float *tRank;                   /* ... their rank and crown */
    int *tCrown;
    int nTri, capTri;
} FILLV;

typedef struct FCOMP {              /* a card: faces that share corners */
    int first, n;                   /* its triangles in the ordered list */
    float area, c[3], lo[3], hi[3], ny;
    float n0[3], nSum[3], plane;    /* its first normal, the sum (turned to it); plane: 1 all faces in one plane */
    float ulo[2], uhi[2];
    int crown, kind;
} FCOMP;

static void fillFreeAll(void)
{
    int i;
    for (i = 0; i < FILL_SLOTS; i++)
        while (s_fill[i]) {
            FILL *f = s_fill[i];
            s_fill[i] = f->next;
            if (f->m)
                nrMeshRelease(f->m);
            RELEASE(f->recSrv, ID3D11ShaderResourceView);
            RELEASE(f->rec, ID3D11Buffer);
            free(f->chunk);
            free(f);
        }
    s_fillCur = NULL;
    s_fillN = s_fillTris = 0;
    s_fillMs = 0.0;
    memset(s_fillKind, 0, sizeof(s_fillKind));
}

static unsigned s_fillSeed;
static float frnd(void)
{
    s_fillSeed = hash32(s_fillSeed + 0x9e3779b9u);
    return (float)(s_fillSeed & 0xffffffu) * (1.0f / 16777216.0f);
}

static float frndIn(float a, float b)
{
    return a + (b - a) * frnd();
}

static float unit3(float *v)
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    int k;
    for (k = 0; k < 3; k++)
        v[k] = l > 1e-9f ? v[k] / l : (k == 1 ? 1.0f : 0.0f);
    return l;
}

static void cross3(const float *a, const float *b, float *o)
{
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

/* the texture's alpha there (0 .. 1, nearest, wrapped) */
static float pixAlpha(const VEGPIX *p, float u, float v)
{
    int x = (int)floorf((u - floorf(u)) * (float)p->w), y = (int)floorf((v - floorf(v)) * (float)p->h);
    x = x >= p->w ? p->w - 1 : x, y = y >= p->h ? p->h - 1 : y;
    return p->bgra[((size_t)y * p->w + x) * 4 + 3] * (1.0f / 255.0f);
}

static float windowAlpha(const VEGPIX *p, float u, float v, float du, float dv)
{
    float s = 0.0f;
    int i, j;
    for (i = -1; i <= 1; i++)
        for (j = -1; j <= 1; j++)
            s += pixAlpha(p, u + 0.55f * du * (float)i, v + 0.55f * dv * (float)j) > 0.5f ? 1.0f : 0.0f;
    return s / 9.0f;
}

static int fillRoom(FILLV *f, int nv, int nt)
{
    if (f->n + nv > f->cap) {
        int cap = f->cap ? f->cap * 2 : 4096;
        void *a, *b;
        cap = cap < f->n + nv ? f->n + nv : cap;
        a = realloc(f->v, (size_t)cap * (size_t)f->stride);
        if (!a)
            return 0;
        f->v = (unsigned char *)a;
        b = realloc(f->rec, (size_t)cap * sizeof(float[4]));
        if (!b)
            return 0;
        f->rec = (float (*)[4])b;
        f->cap = cap;
    }
    if (f->nTri + nt > f->capTri) {
        int cap = f->capTri ? f->capTri * 2 : 4096;
        void *a;
        cap = cap < f->nTri + nt ? f->nTri + nt : cap;
        if (!(a = realloc(f->idx, (size_t)cap * 3 * sizeof(unsigned))))
            return 0;
        f->idx = (unsigned *)a;
        if (!(a = realloc(f->tRank, (size_t)cap * sizeof(float))))
            return 0;
        f->tRank = (float *)a;
        if (!(a = realloc(f->tCrown, (size_t)cap * sizeof(int))))
            return 0;
        f->tCrown = (int *)a;
        f->capTri = cap;
    }
    return 1;
}

static unsigned shade(unsigned c, float k)
{
    int s;
    unsigned o = c & 0xff000000u;
    for (s = 0; s < 24; s += 8) {
        float v = (float)(c >> s & 255u) * k;
        o |= (unsigned)(v > 255.0f ? 255.0f : v) << s;
    }
    return o;
}

/* a vertex' record: crown (of its object), corner code (0 a copied card, 1 .. 4 a cluster's), rank in 256 steps */
static float recW(int crown, int code, float rank)
{
    int r = (int)(rank * 256.0f);
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    return (float)(crown * 8 + code) + (float)r * (1.0f / 256.0f);
}

typedef struct FBUILD {
    FILLV out;
    const VEGPIX *pix;
    const unsigned char *sv;        /* the entry's vertices */
    int stride, colAt, uvAt, nFloat;    /* byte offsets of the colour and the first coordinates; floats after them */
    float (*w)[3];                  /* ... their world places */
    const unsigned *si;             /* the entry's triangles */
    int *order;                     /* the triangles by card */
    const FCROWN *crown;
    const float (*box)[7];
    int nCrown;
    float inv[16];                  /* world -> object */
} FBUILD;

static const float *uvAt(const FBUILD *b, int v)
{
    return (const float *)(b->sv + (size_t)v * b->stride + b->uvAt);
}

static void putPos(const FBUILD *b, unsigned char *dst, const float *w)
{
    float l[3];
    xform(b->inv, w, l);
    memcpy(dst, l, 12);
}

/* the crown a card belongs to: the one its middle is deepest in (as the vertex shader) */
static int crownAt(const FBUILD *b, const float *p)
{
    float best = 1e30f;
    int i, k, r = 0;
    for (i = 0; i < b->nCrown; i++) {
        float d = 0.0f;
        for (k = 0; k < 3; k++) {
            float q = (p[k] - b->crown[i].c[k]) / b->crown[i].e[k];
            d += q * q;
        }
        if (d < best)
            best = d, r = i;
    }
    return r;
}

/* the crown's half width towards the unit direction (x, z), of its true box, at least a third of the wider side */
static void crownHalf(const FBUILD *b, int crown, float *ex, float *ez)
{
    const float *x = b->box[crown];
    float w;
    *ex = 0.5f * (x[3] - x[0]), *ez = 0.5f * (x[5] - x[2]);
    w = *ex > *ez ? *ex : *ez;
    *ex = *ex < 0.33f * w ? 0.33f * w : *ex;
    *ez = *ez < 0.33f * w ? 0.33f * w : *ez;
}

static float ellipseR(float ex, float ez, float dx, float dz)
{
    float q = dx * dx / (ex * ex) + dz * dz / (ez * ez);
    return q > 1e-12f ? 1.0f / sqrtf(q) : 0.0f;
}

/* a copy of a card turned by ang about the crown's axis, bent up by pitch at its inner end, scaled; it does not reach
 * farther out than FILL_OUT of the crown's box there */
static void copyCard(FBUILD *b, const FCOMP *c, float ang, float pitch, float scale, float lift, float rank, float tone)
{
    const float *x = b->box[c->crown];
    float ax = 0.5f * (x[0] + x[3]), az = 0.5f * (x[2] + x[5]), ex, ez, at[3], dir[2], d, tip = 0.0f, best = 1e30f;
    float ca = cosf(ang), sa = sinf(ang), cp, sp, to[3], reach, droop = 0.0f;
    int i, k, base = b->out.n;
    if (!fillRoom(&b->out, c->n * 3, c->n))
        return;
    crownHalf(b, c->crown, &ex, &ez);
    memcpy(at, c->c, sizeof(at));
    for (i = 0; i < c->n * 3; i++) {            /* its corner nearest to the axis: where it grows from */
        const float *p = b->w[b->si[b->order[c->first + i / 3] * 3 + i % 3]];
        float r = (p[0] - ax) * (p[0] - ax) + (p[2] - az) * (p[2] - az);
        if (r < best)
            best = r, memcpy(at, p, sizeof(at));
        tip = r > tip ? r : tip;
    }
    dir[0] = c->c[0] - ax, dir[1] = c->c[2] - az;
    d = sqrtf(dir[0] * dir[0] + dir[1] * dir[1]);
    dir[0] = d > 1e-4f ? dir[0] / d : 1.0f, dir[1] = d > 1e-4f ? dir[1] / d : 0.0f;
    reach = FILL_OUT * ellipseR(ex, ez, dir[0] * ca - dir[1] * sa, dir[0] * sa + dir[1] * ca);
    tip = sqrtf(tip);
    tip = tip > 1e-3f ? tip : 1e-3f;
    if (best > 0.09f * tip * tip && best < 1e29f) {     /* it sits on a stalk of its own: turned about the stalk's end */
        ang = frndIn(0.5f, 1.1f) * (ang > 3.1416f || pitch > 0.14f ? -1.0f : 1.0f);
        ca = cosf(ang), sa = sinf(ang);
        ax = at[0], az = at[2];
        lift = 0.0f;
    } else {
        droop = (at[1] - c->lo[1]) / tip;
        if (tip * scale > reach)
            scale = reach / tip;
    }
    if (scale < 0.35f)
        return;
    /* a limb that hangs: its copy is lifted, the space under the crown (the camera's) stays as open as it was */
    if (droop > 0.2f) {
        droop = (droop - 0.2f) * 0.9f;
        pitch = (pitch < 0.0f ? 0.0f : pitch) + (droop > 0.6f ? 0.6f : droop);
    }
    cp = cosf(pitch), sp = sinf(pitch);
    to[0] = ax + (at[0] - ax) * ca - (at[2] - az) * sa;
    to[1] = at[1] + lift;
    to[2] = az + (at[0] - ax) * sa + (at[2] - az) * ca;
    for (i = 0; i < c->n * 3; i++) {
        int v = (int)b->si[b->order[c->first + i / 3] * 3 + i % 3];
        unsigned char *dst = b->out.v + (size_t)b->out.n * b->stride;
        float r[3], q[3], out, side, up;
        for (k = 0; k < 3; k++)
            r[k] = (b->w[v][k] - at[k]) * scale;
        out = r[0] * dir[0] + r[2] * dir[1], side = -r[0] * dir[1] + r[2] * dir[0], up = r[1];
        r[0] = out * cp - up * sp, r[1] = out * sp + up * cp;
        q[0] = r[0] * dir[0] - side * dir[1], q[2] = r[0] * dir[1] + side * dir[0];
        r[0] = to[0] + q[0] * ca - q[2] * sa, r[2] = to[2] + q[0] * sa + q[2] * ca, r[1] += to[1];
        memcpy(dst, b->sv + (size_t)v * b->stride, (size_t)b->stride);
        putPos(b, dst, r);
        *(unsigned *)(dst + b->colAt) = shade(*(unsigned *)(dst + b->colAt), tone);
        memcpy(b->out.rec[b->out.n], to, sizeof(to));
        b->out.rec[b->out.n][3] = recW(c->crown, 0, rank);
        b->out.n++;
    }
    for (i = 0; i < c->n; i++) {
        for (k = 0; k < 3; k++)
            b->out.idx[b->out.nTri * 3 + k] = (unsigned)(base + i * 3 + k);
        b->out.tRank[b->out.nTri] = rank;
        b->out.tCrown[b->out.nTri] = c->crown;
        b->out.nTri++;
    }
}

/* the triangle tri's texture plane: metres per u and per v (vectors); 0: none */
static int uvPlane(const FBUILD *b, int tri, float *pu, float *pv)
{
    const unsigned *t = b->si + tri * 3;
    const float *a = uvAt(b, (int)t[0]), *c = uvAt(b, (int)t[1]), *d = uvAt(b, (int)t[2]);
    float u1 = c[0] - a[0], v1 = c[1] - a[1], u2 = d[0] - a[0], v2 = d[1] - a[1], det = u1 * v2 - u2 * v1;
    int k;
    if (fabsf(det) < 1e-9f)
        return 0;
    for (k = 0; k < 3; k++) {
        float e1 = b->w[t[1]][k] - b->w[t[0]][k], e2 = b->w[t[2]][k] - b->w[t[0]][k];
        pu[k] = (e1 * v2 - e2 * v1) / det;
        pv[k] = (e2 * u1 - e1 * u2) / det;
    }
    return 1;
}

/* a cluster: a quad of half side h at p facing n0, showing the texture round (u, v); its light from triangle tri at (s, t) */
static void putCluster(FBUILD *b, const FCOMP *c, int tri, float bs, float bt, const float *p, const float *n0,
                       const float *pu, const float *pv, float u, float v, float h, float rank, float tone)
{
    const unsigned *t = b->si + tri * 3;
    float up[3], right[3], n[3], lu = sqrtf(pu[0] * pu[0] + pu[1] * pu[1] + pu[2] * pu[2]);
    float lv = sqrtf(pv[0] * pv[0] + pv[1] * pv[1] + pv[2] * pv[2]), down = pv[1] < 0.0f ? 1.0f : -1.0f;
    int i, k, base = b->out.n;
    static const float cu[4] = {-1.0f, 1.0f, 1.0f, -1.0f}, cv[4] = {1.0f, 1.0f, -1.0f, -1.0f};
    if (!fillRoom(&b->out, 4, 2) || lu < 1e-5f || lv < 1e-5f)
        return;
    memcpy(n, n0, sizeof(n));
    unit3(n);
    up[0] = frndIn(-0.4f, 0.4f), up[1] = 1.0f, up[2] = frndIn(-0.4f, 0.4f);
    cross3(up, n, right);
    if (unit3(right) < 1e-3f)
        right[0] = 1.0f, right[1] = right[2] = 0.0f;
    cross3(n, right, up);
    unit3(up);
    for (i = 0; i < 4; i++) {
        unsigned char *dst = b->out.v + (size_t)b->out.n * b->stride;
        float w[3], *d = (float *)(dst + b->uvAt);
        const float *u0 = uvAt(b, (int)t[0]), *u1 = uvAt(b, (int)t[1]), *u2 = uvAt(b, (int)t[2]);
        memcpy(dst, b->sv + (size_t)t[0] * b->stride, (size_t)b->stride);
        for (k = 0; k < b->nFloat; k++)         /* (the light map's place: one for the whole cluster) */
            d[k] = u0[k] * (1.0f - bs - bt) + u1[k] * bs + u2[k] * bt;
        d[0] = u + cu[i] * h / lu;
        d[1] = v - cv[i] * h / lv * down;
        for (k = 0; k < 3; k++)
            w[k] = p[k] + (right[k] * cu[i] + up[k] * cv[i]) * h;
        putPos(b, dst, w);
        *(unsigned *)(dst + b->colAt) = shade(*(unsigned *)(dst + b->colAt), tone);
        memcpy(b->out.rec[b->out.n], p, 12);
        b->out.rec[b->out.n][3] = recW(c->crown, i + 1, rank);
        b->out.n++;
    }
    for (i = 0; i < 2; i++) {
        unsigned *q = b->out.idx + b->out.nTri * 3;
        q[0] = (unsigned)base, q[1] = (unsigned)(base + 1 + i), q[2] = (unsigned)(base + 2 + i);
        b->out.tRank[b->out.nTri] = rank;
        b->out.tCrown[b->out.nTri] = c->crown;
        b->out.nTri++;
    }
}

/* a point of the card c on the leaves (alpha): its triangle, place and coordinates; 0: none found */
static int leafPoint(const FBUILD *b, const FCOMP *c, int *tri, float *bs, float *bt, float *p, float *uv)
{
    int tries, i, k;
    for (tries = 0; tries < 12; tries++) {
        float pick = frnd() * c->area, s = frnd(), t = frnd(), nn[3];
        const unsigned *q;
        for (i = 0; i < c->n - 1; i++) {
            q = b->si + b->order[c->first + i] * 3;
            pick -= triArea(b->w[q[0]], b->w[q[1]], b->w[q[2]], nn);
            if (pick <= 0.0f)
                break;
        }
        *tri = b->order[c->first + i];
        q = b->si + *tri * 3;
        if (s + t > 1.0f)
            s = 1.0f - s, t = 1.0f - t;
        for (k = 0; k < 3; k++)
            p[k] = b->w[q[0]][k] * (1.0f - s - t) + b->w[q[1]][k] * s + b->w[q[2]][k] * t;
        for (k = 0; k < 2; k++)
            uv[k] = uvAt(b, (int)q[0])[k] * (1.0f - s - t) + uvAt(b, (int)q[1])[k] * s + uvAt(b, (int)q[2])[k] * t;
        *bs = s, *bt = t;
        if (pixAlpha(b->pix, uv[0], uv[1]) > 0.5f)
            return 1;
    }
    return 0;
}

/* the cluster's window kept inside the card's part of the texture (another plant or the bark may be beside it) */
static int windowFit(const FCOMP *c, float *uv, float du, float dv)
{
    float d[2];
    int k;
    d[0] = du, d[1] = dv;
    for (k = 0; k < 2; k++) {
        if (c->uhi[k] - c->ulo[k] < 2.0f * d[k])
            return 0;
        uv[k] = uv[k] < c->ulo[k] + d[k] ? c->ulo[k] + d[k] : uv[k] > c->uhi[k] - d[k] ? c->uhi[k] - d[k] : uv[k];
    }
    return 1;
}

/* n clusters of a tree painted on the upright card c, turned about the axis */
static void spriteClusters(FBUILD *b, const FCOMP *c, int n, float size)
{
    const float *x = b->box[c->crown];
    float ax = 0.5f * (x[0] + x[3]), az = 0.5f * (x[2] + x[5]), ex, ez, hy = 0.5f * (x[4] - x[1]), a0 = frnd() * 6.2832f;
    int i, k, tri;
    crownHalf(b, c->crown, &ex, &ez);
    for (i = 0; i < n; i++) {
        float p[3], uv[2], bs, bt, pu[3], pv[3], h = size * frndIn(0.36f, 0.66f), t[2], tl, r, edge, f, a, q[3], n0[3];
        float du, dv, lu2, hgt, rank = ((float)i + frnd()) / (float)n;
        if (!leafPoint(b, c, &tri, &bs, &bt, p, uv) || !uvPlane(b, tri, pu, pv))
            continue;
        lu2 = pu[0] * pu[0] + pu[1] * pu[1] + pu[2] * pu[2];
        du = h / sqrtf(lu2), dv = h / sqrtf(pv[0] * pv[0] + pv[1] * pv[1] + pv[2] * pv[2]);
        if (!windowFit(c, uv, du, dv) || windowAlpha(b->pix, uv[0], uv[1], du, dv) < 0.4f)
            continue;               /* (a twig, the trunk, the ragged edge) */
        /* how far out the card is still painted at this height */
        tl = sqrtf(pu[0] * pu[0] + pu[2] * pu[2]);
        t[0] = tl > 1e-6f ? pu[0] / tl : 1.0f, t[1] = tl > 1e-6f ? pu[2] / tl : 0.0f;
        r = (p[0] - ax) * t[0] + (p[2] - az) * t[1];
        a = r < 0.0f ? -1.0f : 1.0f;
        r = fabsf(r), edge = r;
        for (k = 1; k <= 16; k++) {
            float s = a * size * 0.3f * (float)k, u = uv[0] + s / sqrtf(lu2);
            if (u < c->ulo[0] || u > c->uhi[0])
                break;
            if (pixAlpha(b->pix, u, uv[1]) > 0.5f)
                edge = r + size * 0.3f * (float)k;
        }
        f = edge / ellipseR(ex, ez, t[0], t[1]);
        hgt = (p[1] - x[1]) / (2.0f * hy + 1e-3f);
        if (hgt < 0.2f && f < 0.3f)
            continue;               /* (the trunk's foot) */
        f = (f > 1.04f ? 1.04f : f) * sqrtf(frndIn(0.22f, 1.06f));
        a = a0 + (float)i * 2.39996f + frndIn(-0.35f, 0.35f);
        q[0] = ax + ex * f * cosf(a), q[2] = az + ez * f * sinf(a);
        q[1] = p[1] + frndIn(-0.35f, 0.35f) * h;
        q[1] = q[1] - 0.6f * h < x[1] ? x[1] + 0.6f * h : q[1];
        n0[0] = cosf(a) / ex, n0[1] = 0.55f * (hgt - 0.35f) / hy, n0[2] = sinf(a) / ez;
        unit3(n0);
        n0[0] += frndIn(-0.75f, 0.75f), n0[1] += frndIn(-0.35f, 0.55f), n0[2] += frndIn(-0.75f, 0.75f);
        putCluster(b, c, tri, bs, bt, q, n0, pu, pv, uv[0], uv[1], h, rank,
                   (0.74f + 0.3f * (f > 1.0f ? 1.0f : f)) * frndIn(0.88f, 1.12f));
    }
}

/* clusters before and behind a row of painted trees */
static void rowClusters(FBUILD *b, const FCOMP *c, int n, float size)
{
    int i, k, tri;
    for (i = 0; i < n; i++) {
        float p[3], uv[2], bs, bt, pu[3], pv[3], h = size * frndIn(0.4f, 0.75f), nn[3], n0[3], du, dv, out;
        float rank = ((float)i + frnd()) / (float)n;
        if (!leafPoint(b, c, &tri, &bs, &bt, p, uv) || !uvPlane(b, tri, pu, pv))
            continue;
        du = h / sqrtf(pu[0] * pu[0] + pu[1] * pu[1] + pu[2] * pu[2]);
        dv = h / sqrtf(pv[0] * pv[0] + pv[1] * pv[1] + pv[2] * pv[2]);
        if (!windowFit(c, uv, du, dv) || windowAlpha(b->pix, uv[0], uv[1], du, dv) < 0.55f)
            continue;
        cross3(pu, pv, nn);
        unit3(nn);
        out = (i & 1 ? 1.0f : -1.0f) * size * frndIn(0.1f, 0.85f);
        for (k = 0; k < 3; k++) {
            p[k] += nn[k] * out;
            n0[k] = nn[k] * (out > 0.0f ? 1.0f : -1.0f) + frndIn(-0.6f, 0.6f);
        }
        n0[1] += 0.15f;
        putCluster(b, c, tri, bs, bt, p, n0, pu, pv, uv[0], uv[1], h, rank, frndIn(0.82f, 1.12f));
    }
}

static int findRoot(int *up, int i)
{
    while (up[i] != i)
        i = up[i] = up[up[i]];
    return i;
}

/* the entry's triangles put together into cards; their number, b->order filled, *comps malloced */
static int fillCards(FBUILD *b, int nTri, int nVert, FCOMP **comps)
{
    int cap = 64, i, j, k, n = 0, *slot, *weld, *up, *of;
    FCOMP *c = NULL;
    while (cap < nVert * 2)
        cap *= 2;
    slot = (int *)malloc((size_t)cap * sizeof(int));
    weld = (int *)malloc((size_t)nVert * sizeof(int));
    up = (int *)malloc((size_t)nVert * sizeof(int));
    of = (int *)malloc((size_t)nTri * sizeof(int));
    if (slot && weld && up && of) {
        memset(slot, 0xff, (size_t)cap * sizeof(int));
        for (i = 0; i < nVert; i++) {
            int q[3];
            unsigned h;
            for (k = 0; k < 3; k++)
                q[k] = (int)floorf(b->w[i][k] * 500.0f + 0.5f);
            h = hash32((unsigned)q[0] * 73856093u ^ (unsigned)q[1] * 19349663u ^ (unsigned)q[2] * 83492791u);
            for (h &= (unsigned)(cap - 1); (j = slot[h]) >= 0; h = (h + 1) & (unsigned)(cap - 1)) {
                for (k = 0; k < 3 && (int)floorf(b->w[j][k] * 500.0f + 0.5f) == q[k]; k++)
                    ;
                if (k == 3)
                    break;
            }
            if (j < 0)
                slot[h] = j = i;
            weld[i] = j;
            up[i] = i;
        }
        for (i = 0; i < nTri; i++)
            for (k = 1; k < 3; k++)
                up[findRoot(up, weld[b->si[i * 3 + k]])] = findRoot(up, weld[b->si[i * 3]]);
        for (i = 0; i < nVert; i++)
            slot[i] = -1;           /* (now a root's card) */
        for (i = 0; i < nTri; i++) {
            j = findRoot(up, weld[b->si[i * 3]]);
            if (slot[j] < 0)
                slot[j] = n++;
            of[i] = slot[j];
        }
        c = (FCOMP *)calloc((size_t)n + 1, sizeof(FCOMP));
    }
    if (c) {
        for (i = 0; i < n; i++)
            for (k = 0; k < 3; k++) {
                c[i].lo[k] = 1e30f, c[i].hi[k] = -1e30f;
                c[i].ulo[k & 1] = 1e30f, c[i].uhi[k & 1] = -1e30f;
            }
        for (i = 0; i < nTri; i++)
            c[of[i]].n++;
        for (i = 0, j = 0; i < n; i++)
            c[i].first = j, j += c[i].n, c[i].n = 0;
        for (i = 0; i < nTri; i++) {
            FCOMP *d = &c[of[i]];
            const unsigned *t = b->si + i * 3;
            float nn[3], a = triArea(b->w[t[0]], b->w[t[1]], b->w[t[2]], nn);
            b->order[d->first + d->n++] = i;
            d->area += a;
            d->ny += a * fabsf(nn[1]);
            if (d->n == 1)
                memcpy(d->n0, nn, sizeof(nn));
            for (k = 0, j = nn[0] * d->n0[0] + nn[1] * d->n0[1] + nn[2] * d->n0[2] < 0.0f; k < 3; k++)
                d->nSum[k] += j ? -a * nn[k] : a * nn[k];
            for (j = 0; j < 3; j++) {
                const float *u = uvAt(b, (int)t[j]);
                for (k = 0; k < 3; k++) {
                    float p = b->w[t[j]][k];
                    d->c[k] += a * p / 3.0f;
                    d->lo[k] = p < d->lo[k] ? p : d->lo[k];
                    d->hi[k] = p > d->hi[k] ? p : d->hi[k];
                }
                for (k = 0; k < 2; k++) {
                    d->ulo[k] = u[k] < d->ulo[k] ? u[k] : d->ulo[k];
                    d->uhi[k] = u[k] > d->uhi[k] ? u[k] : d->uhi[k];
                }
            }
        }
        for (i = 0; i < n; i++) {
            float a = c[i].area > 1e-9f ? c[i].area : 1e-9f;
            for (k = 0; k < 3; k++)
                c[i].c[k] = c[i].area > 1e-9f ? c[i].c[k] / a : 0.5f * (c[i].lo[k] + c[i].hi[k]);
            c[i].ny /= a;
            c[i].plane = sqrtf(c[i].nSum[0] * c[i].nSum[0] + c[i].nSum[1] * c[i].nSum[1] + c[i].nSum[2] * c[i].nSum[2]) / a;
        }
    }
    free(slot), free(weld), free(up), free(of);
    *comps = c;
    return c ? n : 0;
}

static int inverse34(const float *m, float *o)      /* an affine matrix (row vectors) */
{
    float det;
    int k;
    memset(o, 0, 16 * sizeof(float));
    o[0] = m[5] * m[10] - m[6] * m[9], o[1] = m[2] * m[9] - m[1] * m[10], o[2] = m[1] * m[6] - m[2] * m[5];
    o[4] = m[6] * m[8] - m[4] * m[10], o[5] = m[0] * m[10] - m[2] * m[8], o[6] = m[2] * m[4] - m[0] * m[6];
    o[8] = m[4] * m[9] - m[5] * m[8], o[9] = m[1] * m[8] - m[0] * m[9], o[10] = m[0] * m[5] - m[1] * m[4];
    det = m[0] * o[0] + m[1] * o[4] + m[2] * o[8];
    if (fabsf(det) < 1e-12f)
        return 0;
    for (k = 0; k < 11; k++)
        o[k] /= det;
    for (k = 0; k < 3; k++)
        o[12 + k] = -(m[12] * o[k] + m[13] * o[4 + k] + m[14] * o[8 + k]);
    o[15] = 1.0f;
    return 1;
}

static const float *s_sortRank;
static int rankCmp(const void *a, const void *b)
{
    int i = *(const int *)a, j = *(const int *)b;
    float d = s_sortRank[i] - s_sortRank[j];
    return d < 0.0f ? -1 : d > 0.0f ? 1 : i - j;
}

/* the build's triangles into chunks (the crowns of a FILL_CELL square), each sorted by rank; the mesh and the records */
static int fillUpload(FILL *f, FBUILD *b, unsigned fvf)
{
    FILLV *v = &b->out;
    int *cell = (int *)malloc((size_t)(b->nCrown + 1) * sizeof(int)), *tri = (int *)malloc((size_t)v->nTri * sizeof(int));
    int i, j, k, n = 0, at = 0;
    unsigned *idx;
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA sd;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd;
    f->m = cell && tri ? nrMeshCreate(fvf, b->stride, v->n, v->nTri * 3) : NULL;
    f->chunk = (FILLCHUNK *)calloc((size_t)b->nCrown + 1, sizeof(FILLCHUNK));
    if (!f->m || !f->chunk) {
        free(cell), free(tri);
        return 0;
    }
    for (i = 0; i < b->nCrown; i++) {
        int x = (int)floorf(b->crown[i].c[0] / FILL_CELL), z = (int)floorf(b->crown[i].c[2] / FILL_CELL);
        for (j = 0; j < i; j++)
            if ((int)floorf(b->crown[j].c[0] / FILL_CELL) == x && (int)floorf(b->crown[j].c[2] / FILL_CELL) == z)
                break;
        cell[i] = j < i ? cell[j] : n++;
    }
    memcpy(nrMeshVertices(f->m), v->v, (size_t)v->n * (size_t)b->stride);
    idx = nrMeshIndices(f->m);
    s_sortRank = v->tRank;
    for (i = 0; i < n; i++) {
        FILLCHUNK *c = &f->chunk[f->nChunk];
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        int m = 0, r;
        for (j = 0; j < v->nTri; j++)
            if (cell[v->tCrown[j]] == i)
                tri[m++] = j;
        if (!m)
            continue;
        qsort(tri, (size_t)m, sizeof(int), rankCmp);
        c->first = at;
        c->count = m * 3;
        for (j = 0, r = 0; j < m; j++) {
            while (r < 17 && v->tRank[tri[j]] >= (float)r / 16.0f)
                c->upTo[r++] = j * 3;
            for (k = 0; k < 3; k++) {
                unsigned q = v->idx[tri[j] * 3 + k];
                float w[3];
                int l;
                idx[at++] = q;
                xform(f->o->world, (const float *)(v->v + (size_t)q * b->stride), w);
                for (l = 0; l < 3; l++)
                    lo[l] = w[l] < lo[l] ? w[l] : lo[l], hi[l] = w[l] > hi[l] ? w[l] : hi[l];
            }
        }
        while (r < 17)
            c->upTo[r++] = m * 3;
        for (k = 0; k < 3; k++) {
            c->sph[k] = 0.5f * (lo[k] + hi[k]);
            c->sph[3] += 0.25f * (hi[k] - lo[k]) * (hi[k] - lo[k]);
        }
        c->sph[3] = sqrtf(c->sph[3]) + 0.3f;
        f->nChunk++;
    }
    free(cell), free(tri);
    nrMeshCommit(f->m);
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = (UINT)(v->n * sizeof(float[4]));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = v->rec;
    memset(&vd, 0, sizeof(vd));
    vd.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    vd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    vd.Buffer.NumElements = (UINT)v->n;
    if (FAILED(ID3D11Device_CreateBuffer(s_folDev, &bd, &sd, &f->rec)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s_folDev, (ID3D11Resource *)f->rec, &vd, &f->recSrv)))
        return 0;
    return 1;
}

static void fillMake(FILL *f, const FOLOBJ *e, NRMESH *m, unsigned fvf, int stride, int normal, int nUV, int first,
                     int count, const TEXTURE *tex)
{
    int64_t t0 = platCounter();
    FBUILD b;
    FCOMP *c = NULL;
    int nTri = count / 3, i, k, lo = 0x7fffffff, hi = -1, nVert, n, *limbs = NULL, *cards = NULL;
    float *leaf = NULL;
    unsigned *si = NULL;
    memset(&b, 0, sizeof(b));
    b.pix = pixOf(tex);
    if (!b.pix || nTri < 1 || nUV < 1 || !s_crown || e->count < 1 || !inverse34(f->o->world, b.inv))
        return;
    s_fillSeed = hash32((unsigned)(f->o->world[12] * 100.0f) ^ hash32((unsigned)f->o->nFaces * 31u + (unsigned)f->entry));
    b.crown = s_crown + e->first, b.box = (const float (*)[7])(s_crownBox + e->first), b.nCrown = e->count;
    b.stride = b.out.stride = stride;
    b.colAt = normal ? 24 : 12;
    b.uvAt = b.colAt + 4;
    b.nFloat = nUV * 2;
    for (i = 0; i < count; i++) {
        int v = (int)nrMeshIndices(m)[first + i];
        lo = v < lo ? v : lo, hi = v > hi ? v : hi;
    }
    nVert = hi - lo + 1;
    b.sv = (const unsigned char *)nrMeshVertices(m) + (size_t)lo * (size_t)stride;
    b.w = (float (*)[3])malloc((size_t)nVert * sizeof(float[3]));
    b.order = (int *)malloc((size_t)nTri * sizeof(int));
    si = (unsigned *)malloc((size_t)count * sizeof(unsigned));
    limbs = (int *)calloc((size_t)b.nCrown, sizeof(int));
    cards = (int *)calloc((size_t)b.nCrown, sizeof(int));
    leaf = (float *)calloc((size_t)b.nCrown, sizeof(float));
    if (!b.w || !b.order || !si || !limbs || !cards || !leaf)
        goto done;
    for (i = 0; i < count; i++)
        si[i] = nrMeshIndices(m)[first + i] - (unsigned)lo;
    b.si = si;
    for (i = 0; i < nVert; i++)
        xform(f->o->world, (const float *)(b.sv + (size_t)i * stride), b.w[i]);
    n = fillCards(&b, nTri, nVert, &c);
    for (i = 0; i < n; i++) {
        FCOMP *d = &c[i];
        const float *x;
        float hx, hz, hh, dx, dz;
        d->crown = crownAt(&b, d->c);
        x = b.box[d->crown];
        hx = 0.5f * (d->hi[0] - d->lo[0]), hz = 0.5f * (d->hi[2] - d->lo[2]), hh = sqrtf(hx * hx + hz * hz);
        dx = d->c[0] - 0.5f * (x[0] + x[3]), dz = d->c[2] - 0.5f * (x[2] + x[5]);
        d->kind = b.crown[d->crown].flat > 0.0f ? FK_ROW :
                  d->ny > 0.3f && (d->plane < 0.95f || dx * dx + dz * dz > 0.0625f * hh * hh) ? FK_LIMB :
                  x[4] - x[1] < PLANT_H ? FK_PLANT : FK_SPRITE;
        limbs[d->crown] += d->kind == FK_LIMB;
        cards[d->crown] += d->kind == FK_SPRITE;
        s_fillKind[d->kind]++;
        if (s_survey && i < 6)
            logMsg("VEGSCAN fill: %s entry %i %s card %i of %i: %i tris, %.2f m2, half %.2f x %.2f, high %.2f, ny %.2f, off "
                   "the axis %.2f, crown %i (%.1f x %.1f x %.1f): kind %i", f->o->name, f->entry, tex->name, i, n, d->n,
                   (double)d->area, (double)hx, (double)hz, (double)(d->hi[1] - d->lo[1]), (double)d->ny,
                   (double)sqrtf(dx * dx + dz * dz), d->crown, (double)(x[3] - x[0]), (double)(x[4] - x[1]),
                   (double)(x[5] - x[2]), d->kind);
    }
    for (i = 0; i < n && b.out.n < FILL_MAX_VERTS; i++) {
        const FCOMP *d = &c[i];
        const float *x = b.box[d->crown];
        float ex, ez, ey = 0.5f * (x[4] - x[1]), size, rank = frnd();
        if (d->area < 1e-6f)
            continue;
        crownHalf(&b, d->crown, &ex, &ez);
        switch (d->kind) {
        case FK_LIMB: {
            float step = 6.2832f / (float)(limbs[d->crown] > 3 ? limbs[d->crown] : 3);
            step = step < 0.35f ? 0.35f : step;
            copyCard(&b, d, step * frndIn(0.35f, 0.65f) + (frnd() < 0.5f ? 0.0f : 3.1416f), frndIn(-0.16f, 0.14f),
                     frndIn(0.84f, 1.04f), frndIn(-0.04f, 0.04f) * ey, rank * 0.7f, frndIn(0.9f, 1.06f));
            /* the inner, steeper ones */
            copyCard(&b, d, frndIn(1.0f, 5.3f), frndIn(0.12f, 0.42f), frndIn(0.6f, 0.82f), 0.02f * ey,
                     0.3f + rank * 0.7f, frndIn(0.84f, 1.0f));
            break;
        }
        case FK_PLANT:
            copyCard(&b, d, frndIn(0.7f, 1.25f), 0.0f, frndIn(0.85f, 1.02f), 0.0f, rank, frndIn(0.86f, 1.02f));
            break;
        case FK_ROW: {
            float hgt = d->hi[1] - d->lo[1];
            size = 0.24f * hgt;
            size = size < 0.2f ? 0.2f : size > 3.0f ? 3.0f : size;
            k = (int)(1.7f * d->area / (size * size));
            rowClusters(&b, d, k < 1 ? 1 : k > 80 ? 80 : k, size);
            break;
        }
        default: {
            float vol = cbrtf(ex * ez * ey), surf = 12.566f * vol * vol, share;
            size = 0.5f * vol;
            size = size < 0.1f ? 0.1f : size > 1.5f ? 1.5f : size;
            share = x[6] > 1e-6f ? d->area / x[6] : 1.0f;       /* (its part of the crown's leaves) */
            k = (int)(2.5f * surf / (size * size) * share + 0.5f);
            spriteClusters(&b, d, k < 1 ? 1 : k > 160 ? 160 : k, size);
            break;
        }
        }
    }
    if (b.out.nTri > 0) {
        if (!fillUpload(f, &b, fvf)) {
            if (f->m)
                nrMeshRelease(f->m);
            f->m = NULL;
            f->nChunk = 0;
        } else {
            s_fillN++;
            s_fillTris += b.out.nTri;
        }
    }
done:
    free(b.w), free(b.order), free(si), free(limbs), free(cards), free(leaf), free(c);
    free(b.out.v), free(b.out.rec), free(b.out.idx), free(b.out.tRank), free(b.out.tCrown);
    {
        double ms = (double)(platCounter() - t0) * 1000.0 / (double)platCounterFreq();
        s_fillMs += ms;
        if (s_survey)               /* RCCARSRE_VEGSCAN=1 */
            logMsg("VEGSCAN filled: entry %i in %.2f ms; now %i entries, %i triangles, %.1f ms, cards limb %i sprite %i "
                   "plant %i row %i", f->entry, ms, s_fillN, s_fillTris, s_fillMs, s_fillKind[FK_LIMB],
                   s_fillKind[FK_SPRITE], s_fillKind[FK_PLANT], s_fillKind[FK_ROW]);
    }
}

static FILL *fillOf(const R3DOBJ *o, int entry, NRMESH *m, unsigned fvf, int stride, int normal, int nUV, int first,
                    int count, const TEXTURE *tex)
{
    unsigned h = hash32((unsigned)((size_t)o >> 4) * 31u + (unsigned)entry) & (FILL_SLOTS - 1);
    FILL *f;
    const FOLOBJ *e;
    for (f = s_fill[h]; f; f = f->next)
        if (f->o == o && f->entry == entry)
            break;
    if (f && f->src == m)
        return f;
    e = folSlot(o);
    if (!e || e->o != o)
        return NULL;                /* (an instance, not one of the level's own) */
    if (!f) {
        f = (FILL *)calloc(1, sizeof(FILL));
        if (!f)
            return NULL;
        f->next = s_fill[h];
        s_fill[h] = f;
        f->o = o;
        f->entry = entry;
    } else {                        /* (the object's buffers were made again) */
        if (f->m)
            nrMeshRelease(f->m);
        RELEASE(f->recSrv, ID3D11ShaderResourceView);
        RELEASE(f->rec, ID3D11Buffer);
        free(f->chunk);
        f->m = NULL, f->chunk = NULL, f->nChunk = 0;
    }
    f->src = m;
    fillMake(f, e, m, fvf, stride, normal, nUV, first, count, tex);
    return f;
}

void nvegFillDraw(const R3DOBJ *o, int entry, NRMESH *m, unsigned fvf, int stride, int normal, int nUV, int first,
                  int count, const TEXTURE *tex)
{
    const FILL *f;
    float view[16], proj[16], pl[5][4];
    int i, j, cast = g_d8.shPass, begun = 0;
    if (!s_folCur || !s_folDev || o->inst || s_folEnv != (g_scene ? g_scene->env : NULL) || g_d8.offTarget)
        return;
    f = fillOf(o, entry, m, fvf, stride, normal, nUV, first, count, tex);
    if (!f || !f->m)
        return;
    nrGetCamera(view, proj);
    if (!cast) {
        for (j = 0; j < 3; j++)
            s_fillEye[j] = -(view[12] * view[j * 4] + view[13] * view[j * 4 + 1] + view[14] * view[j * 4 + 2]);
        for (j = 0; j < 4; j++) {   /* the side planes in the world, and the one before the eye */
            float c0 = 0.0f, c1 = 0.0f, c3 = 0.0f;
            for (i = 0; i < 4; i++)
                c0 += view[j * 4 + i] * proj[i * 4], c1 += view[j * 4 + i] * proj[i * 4 + 1],
                    c3 += view[j * 4 + i] * proj[i * 4 + 3];
            pl[0][j] = c3 + c0, pl[1][j] = c3 - c0, pl[2][j] = c3 + c1, pl[3][j] = c3 - c1, pl[4][j] = c3;
        }
        for (i = 0; i < 5; i++) {
            float l = sqrtf(pl[i][0] * pl[i][0] + pl[i][1] * pl[i][1] + pl[i][2] * pl[i][2]);
            for (j = 0; j < 4 && l > 1e-9f; j++)
                pl[i][j] /= l;
        }
    }
    for (i = 0; i < f->nChunk; i++) {
        const FILLCHUNK *c = &f->chunk[i];
        const float *s = c->sph;
        float d = sqrtf((s[0] - s_fillEye[0]) * (s[0] - s_fillEye[0]) + (s[1] - s_fillEye[1]) * (s[1] - s_fillEye[1]) +
                        (s[2] - s_fillEye[2]) * (s[2] - s_fillEye[2])) - s[3], r;
        if (d >= FILL_FAR)
            continue;
        for (j = 0; !cast && j < 5; j++)
            if (pl[j][0] * s[0] + pl[j][1] * s[1] + pl[j][2] * s[2] + pl[j][3] < -s[3])
                break;
        if (!cast && j < 5)
            continue;
        /* nveghlsl.h: a cluster of rank r ends at FILL_FAR - (FILL_FAR - FILL_NEAR) sqrt(r) */
        r = d <= FILL_NEAR ? 1.0f : (FILL_FAR - d) / (FILL_FAR - FILL_NEAR);
        r = r * r;
        if (cast && r > FILL_CAST_RANK)
            r = FILL_CAST_RANK;
        j = (int)ceilf(r * 16.0f);
        j = j > 16 ? 16 : j < 1 ? 1 : j;
        if (c->upTo[j] < 3 && j < 16)
            continue;
        if (!begun) {
            begun = 1;
            s_fillCur = f;
            nrModernDirty();
            if (cast)
                nrCasterTex(drvTexHw((TEXTURE *)tex));      /* (its constants bound again) */
        }
        nrDrawMesh(f->m, c->first, j >= 16 ? c->count : c->upTo[j]);
    }
    if (begun) {
        s_fillCur = NULL;
        nrModernDirty();
    }
}
