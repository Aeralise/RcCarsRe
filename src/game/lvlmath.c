/* Leaf functions of the level's objects, compared bit for bit with the original (harness\objtest.c):
 * the tyre marks' vertex colours (0x52b6b0), the distance rule of the objects' draw (0x4487f0), the People
 * class's draw ranges (0x510230, the part after the setting is read) and the coast strips' frame (0x51c800); the
 * Dog's run target 0x519cf0 and the recorded paths 0x472d40 / 0x472d70 / 0x472db0 (harness\npctest.c). */
#include <math.h>
#include <string.h>
#include "mem.h"
#include "geom.h"
#include "r3dobj.h"
#include "lvlobj.h"
#include "stone.h"
#include "water.h"
#include "npcbody.h"
#include "dog.h"
#include "roadcar.h"

void mtxSetRotY(float *m, float deg);           /* 0x40cc60 (src\math\vec.c) */

int rendObjMark(R3DOBJ *o, unsigned what);      /* 0x457190 (src\render\rend.c) */
double x87_sin(double x);                       /* src\math\x87.c */
double x87_cos(double x);

/* @ 0x52b6b0  a tyre mark strip (a child of a "_trace" object): every vertex colour 0xb2262626 (alpha 178, grey
 * 38); a vertex used by one face corner only is an open end of the strip and gets 0x808080 (alpha 0, grey 128),
 * and so does every corner of the first face holding it whose layer-0 u differs from that corner's by 1e-6 or more
 * (the vertex across the strip); draw flag 0x100 goes and the buffers are marked. The pass 0x464e50 then draws
 * `dst * 2 * (diffuse.rgb + diffuse.a * texture.rgb)`: dark grooves that fade out at the ends. */
int traceColors(R3DOBJ *o, void *param)
{
    int *cnt, i, c, f, found;
    float u0 = 0.0f;                    /* (the original's register holds stale bits until the first hit) */
    (void)param;
    for (i = 0; i < o->nVerts; i++)
        o->vcolor[i] = (int)0xb2262626u;
    if (!(cnt = (int *)memCalloc((size_t)o->nVerts, 4)))
        return 1;
    for (f = 0; f < o->nFaces; f++) {
        const R3DFACE *fc = &o->faces[f];
        for (c = 0; c < fc->n; c++)
            cnt[fc->idx[c]]++;
    }
    for (i = 0; i < o->nVerts; i++) {
        const R3DFACE *fc;
        if (cnt[i] != 1)
            continue;
        o->vcolor[i] = 0x808080;
        found = -1;
        for (f = 0; f < o->nFaces && found == -1; f++) {
            fc = &o->faces[f];
            for (c = 0; c < fc->n; c++)
                if (fc->idx[c] == i) {
                    found = f;
                    u0 = o->uvs[fc->uv[fc->nAll * c]][0];
                    break;
                }
        }
        if (found == -1)
            continue;
        fc = &o->faces[found];
        for (c = 0; c < fc->n; c++)
            if (fabs((double)u0 - (double)o->uvs[fc->uv[fc->nAll * c]][0]) >= (double)1e-06f)
                o->vcolor[fc->idx[c]] = 0x808080;
    }
    memFree(cnt);
    o->draw &= ~0x100u;
    rendObjMark(o, 0xffffffffu);
    return 1;
}

/* @ 0x4487f0  1: the instance (its matrix, instance + 0xf8) is farther from the camera than range, measured in the
 * x / z plane. (The original's fourth argument, a far range, is not read.) */
int instXZBeyond(const float *instMatrix, const float *camMatrix, float range)
{
    float c[3], p[3];
    double dx, dz;
    mtxGetPos(camMatrix, c);
    mtxGetPos(instMatrix, p);
    dx = (double)c[0] - (double)p[0];
    dz = (double)c[2] - (double)p[2];
    return (double)range < sqrt(dx * dx + dz * dz);
}

/* @ 0x510230 (after Video / RenderQual is read for quality -1)  the People class's ranges by the render quality:
 * 25 / 37.5 / 50 and a second one of 25; another quality leaves both untouched; the far ranges are 120 */
void peopleRanges(int qual, float *range, float *farRange, float *range2, float *farRange2)
{
    float dummy;
    if (!range)
        range = &dummy;
    if (!farRange)
        farRange = &dummy;
    if (!range2)
        range2 = &dummy;
    if (!farRange2)
        farRange2 = &dummy;
    if (qual == 0) {
        *range = 25.0f;
        *range2 = 25.0f;
    } else if (qual == 1) {
        *range = 37.5f;
        *range2 = 25.0f;
    } else if (qual == 2) {
        *range = 50.0f;
        *range2 = 25.0f;
    }
    *farRange = 120.0f;
    *farRange2 = 120.0f;
}

/* ---- the coast strips ---- */

/* frndint + fistp dword of the float: to the nearest (even) integer; outside the int range the x87 stores the
 * "integer indefinite" 0x80000000 */
static int coastRound(float v)
{
    double r = rint((double)v);
    if (!(r >= -2147483648.0 && r < 2147483648.0))
        return (int)0x80000000u;
    return (int)r;
}

/* @ 0x51c800  a coast strip's frame (not while the last draw found it out of sight, +0x28):
 *  - the vertices not flagged in the record's edge array (+0x24: those at the base layer's smallest / largest u)
 *    get the colour 0x00ffffff | alpha << 24 from the sea's second wave at
 *    the vertex (the water record's settings: [0] / [2] posX / posZ, [9] amp2, [0xa] 1 / amp2, [0x10] period2,
 *    [0x12] 1 / length2): s = sin(dist / length2 + period2 t) (x amp2 x 1 / amp2), its slope's sign from the
 *    cosine. Rising above HeightOn: AlphaMin; rising below it: AlphaMax .. AlphaMin as s goes -1 .. HeightOn;
 *    falling: AlphaMax .. AlphaMin as s goes -1 .. 1; s below -1: AlphaMax.
 *    Kept quirk: the alpha is scaled by 0xff000000 (0x554b4c) and stored with fistp dword, so every alpha above
 *    0.50196 overflows to 0x80000000: the strip's alpha never passes 128;
 *  - the base layer's v coordinates scroll by -ScrollVel dt and are then shifted by whole numbers so that the
 *    smallest stays in 1 .. 2;
 *  - the buffers are marked (6). */
int coastUpdate(COAST *c, const float *set, float time, const COASTSET *cs, float dt)
{
    R3DOBJ *o = c->obj;
    float (*uv)[2], v, s;
    double m, k, dx, dz, dist, slope, a;
    int i;
    if (!c->active)
        return 0;
    if (c->culled)
        return 0;
    for (i = 0; i < o->nVerts; i++) {
        const float *p = o->verts[i];
        if (c->edge[i])
            continue;
        dx = (double)p[0] - (double)set[0];
        dz = (double)p[2] - (double)set[2];
        dist = sqrt(dz * dz + dx * dx);
        s = (float)(x87_sin(dist * (double)set[0x12] + (double)set[0x10] * (double)time) * (double)set[9] *
                    (double)set[0xa]);
        slope = x87_cos(dist * (double)set[0x12] + (double)time * (double)set[0x10]) * (double)set[9] *
                (double)set[0x10];
        if (slope > 0.0 && s > cs->heightOn) {
            a = cs->alphaMin;
        } else if (slope < 0.0) {
            if (s < -1.0f)
                a = cs->alphaMax;
            else if (s > 1.0f)
                a = cs->alphaMin;
            else
                a = ((double)cs->alphaMin - (double)cs->alphaMax) * ((double)s - (double)-1.0f) * (double)0.5f +
                    (double)cs->alphaMax;
        } else {
            if (s < -1.0f) {
                a = cs->alphaMax;
            } else if (s > cs->heightOn) {
                a = cs->alphaMin;
            } else {
                double d = (double)cs->heightOn - (double)-1.0f;
                if (fabs(d) < (double)1e-06f)
                    a = 0.0;
                else
                    a = ((double)cs->alphaMin - (double)cs->alphaMax) * ((double)s - (double)-1.0f) / d +
                        (double)cs->alphaMax;
            }
        }
        o->vcolor[i] = coastRound((float)(a * (double)4278190080.0f)) | 0xffffff;
    }
    uv = o->uvs + c->baseFirst;
    m = 2e6f;
    for (i = 0; i < c->baseCount; i++) {
        v = (float)((double)uv[i][1] - (double)cs->scrollVel * (double)dt);
        uv[i][1] = v;
        if (!(m < (double)v))
            m = v;
    }
    if (c->baseCount > 0) {
        k = (double)(int)m - (double)1.0f;      /* __ftol 0x547e2c */
        for (i = 0; i < c->baseCount; i++)
            uv[i][1] = (float)((double)uv[i][1] - k);
    }
    rendObjMark(o, 6);
    return 1;
}

/* ---- the streams ---- */

/* 0x575a68: the kinds of running water by the object's name (the first that the name holds counts) */
const STREAMKIND g_streamKind[STREAM_KINDS] = {
    {"stream", 1, 0, 1, 1, 0, 0x78, 0},
    {"wtr_fall", 1, 0, 1, 0, 1, 0x8c, 0},
    {"pool", 0, 1, 1, 1, 0, 0x6e, 0},
};

/* @ 0x525ea0 (0x525f10, the edge table 0x4165d0 / 0x416c40 / 0x416920, the walk 0x526080 / 0x526110)
 * The mesh's edges are collected face by face (corner k - 1 -> k, then the last -> the first); an edge is the same
 * when the first corner's vertex already has one to the other vertex; a later face becomes its second face. The
 * walk takes the first edge with one face only (the last edge when there is none), starts at its second vertex
 * and goes on, at each vertex, along the first other edge of the vertex's list (in the order the edges were made)
 * that has one face, until it is back at the start. 0: no memory, no edge, a dead end, or more steps than the
 * mesh has vertices. */
int objOutline(const R3DOBJ *o, int *out)
{
    int nv = o->nVerts, nf = o->nFaces, corners = 0, nE = 0, f, k, i, cur, start, v, count = 0;
    int *ea, *eb, *e2, *first, *fill, *list;
    for (f = 0; f < nf; f++)
        corners += o->faces[f].n;
    ea = (int *)memCalloc((size_t)corners + 1, sizeof(int));        /* an edge's two vertices */
    eb = (int *)memCalloc((size_t)corners + 1, sizeof(int));
    e2 = (int *)memCalloc((size_t)corners + 1, sizeof(int));        /* it has a second face */
    first = (int *)memCalloc((size_t)nv + 2, sizeof(int));          /* the vertices' edge lists */
    fill = (int *)memCalloc((size_t)nv + 1, sizeof(int));
    list = (int *)memCalloc((size_t)corners * 2 + 1, sizeof(int));
    if (!ea || !eb || !e2 || !first || !fill || !list)
        goto done;
    /* room: a vertex's list gets at most two entries per corner that uses it */
    for (f = 0; f < nf; f++)
        for (k = 0; k < o->faces[f].n; k++)
            first[o->faces[f].idx[k] + 1] += 2;
    for (i = 0; i < nv; i++)
        first[i + 1] += first[i];
    for (f = 0; f < nf; f++) {
        const R3DFACE *fc = &o->faces[f];
        for (k = 0; k < fc->n; k++) {
            /* 0x416c40: corners k - 1 -> k for k = 1 .., then the last -> the first */
            int a = k + 1 < fc->n ? fc->idx[k] : fc->idx[fc->n - 1];
            int b = k + 1 < fc->n ? fc->idx[k + 1] : fc->idx[0];
            int found = -1;
            for (i = 0; i < fill[a]; i++) {         /* 0x416920 */
                int e = list[first[a] + i];
                if ((ea[e] == a ? eb[e] : ea[e]) == b) {
                    found = e;
                    break;
                }
            }
            if (found >= 0) {
                e2[found] = 1;
            } else {
                ea[nE] = a;
                eb[nE] = b;
                list[first[a] + fill[a]++] = nE;
                list[first[b] + fill[b]++] = nE;
                nE++;
            }
        }
    }
    if (nE <= 0)
        goto done;
    for (cur = 0; cur < nE - 1; cur++)              /* 0x526080 */
        if (!e2[cur])
            break;
    start = v = eb[cur];
    for (;;) {
        int next = -1;
        if (count >= nv) {
            count = 0;
            break;
        }
        out[count++] = v;
        for (i = 0; i < fill[v]; i++) {             /* 0x526110 */
            int e = list[first[v] + i];
            if (e == cur || e2[e])
                continue;
            next = e;
            break;
        }
        if (next < 0 || (ea[next] != v && eb[next] != v)) {
            count = 0;
            break;
        }
        v = ea[next] == v ? eb[next] : ea[next];
        cur = next;
        if (v == start)
            break;
    }
done:
    memFree(ea);
    memFree(eb);
    memFree(e2);
    memFree(first);
    memFree(fill);
    memFree(list);
    return count;
}

/* @ 0x5235f0  a stream's frame, without the views' test 0x523830 (seen) and the sound's place (water.c):
 *  - the clock runs whether the mesh is seen or not; unseen, nothing else is done (0);
 *  - a scroll kind: every v coordinate += ScrollVel dt / 2, then all are shifted by a whole number so that the
 *    largest stays in 1 .. 2;
 *  - a move kind: every second texture coordinate (0, 2, 4 ..) is put on a circle of PoolNoiseLen around its
 *    modelled place, at the angle PoolNoiseFreq x the clock; the others stay;
 *  - the texture coordinates are marked (4).
 * Not rebuilt: the noise variant of the move kinds (kind + 0x38: a random offset 0x49d990 x Noise on every second
 * u, alternating between the even and the odd ones, the counter 0x165b44c); no kind of the table has it. */
int streamUpdate(STREAM *s, const STREAMSET *set, float dt, int seen)
{
    const STREAMKIND *kind = &g_streamKind[s->kind];
    R3DOBJ *o = s->obj;
    float (*uv)[2] = o->uvs, m;
    int n = o->nUVs, i, changed = 0;
    s->time = dt + s->time;
    if (!seen)
        return 0;
    if (kind->scroll) {
        m = -2e6f;
        for (i = 0; i < n; i++) {
            double x = (double)set->scrollVel * (double)dt * (double)0.5f + (double)uv[i][1];
            uv[i][1] = (float)x;
            if (!((double)m > x))
                m = (float)x;
        }
        if (n > 0) {
            double k = (double)(int)m - (double)1.0f;       /* __ftol 0x547e2c */
            for (i = 0; i < n; i++)
                uv[i][1] = (float)((double)uv[i][1] - k);
        }
        changed = 1;
    }
    if (kind->move && !kind->noise) {
        float ang = (float)((double)set->poolFreq * (double)s->time);
        if (n > 0) {
            float c = (float)x87_cos((double)ang);
            double sn = x87_sin((double)ang);
            i = 0;
            do {
                uv[i][0] = (float)((double)c * (double)set->poolLen + (double)s->orig[i][0]);
                uv[i][1] = (float)(sn * (double)set->poolLen + (double)s->orig[i][1]);
                i += 2;
            } while (i < n);
        }
        changed = 1;
    }
    if (changed)
        rendObjMark(o, 4);
    return 1;
}

/* ---- the Stone class's leaf math ---- */

STONESHAPE g_stoneShape[SHAPE_COUNT];

/* the spheres of a shape along the model's Y axis (0x50dee0 cylinder, 0x50df70 ballon, 0x50e190 bottle, 0x50e100
 * shell): three, at the table's y offsets */
static void axisSpheres(const STONESHAPE *t, const float *m, int *n, float (*s)[4])
{
    int i;
    *n = 3;
    for (i = 0; i < 3; i++) {
        float f = t->pos[i][1];
        s[i][3] = t->r[i];
        s[i][0] = (float)((double)m[4] * f + m[12]);
        s[i][1] = (float)((double)m[5] * f + m[13]);
        s[i][2] = (float)((double)m[6] * f + m[14]);
    }
}

/* @ 0x50ddc0  a stone's collision spheres {x, y, z, r} in the world by its type: 1 (0x50dea0) one of the stone's
 * radius at its place; 2 / 8 / 4 / 6 three along its Y axis; 3 (0x50e300, conus) six fixed ones; 5 (0x50e220,
 * bucket) six table points through the matrix; 7 (0x50e000, kettle) four table points along X, Y and Z */
void stoneSpheres(int type, float radius, const float *m, int *n, float (*s)[4])
{
    int i, k;
    switch (type) {
    case 1:
        *n = 1;
        s[0][3] = radius;
        s[0][0] = m[12], s[0][1] = m[13], s[0][2] = m[14];
        return;
    case 2:
        axisSpheres(&g_stoneShape[SHAPE_CYLINDER], m, n, s);
        return;
    case 8:
        axisSpheres(&g_stoneShape[SHAPE_BALLON], m, n, s);
        return;
    case 4:
        axisSpheres(&g_stoneShape[SHAPE_BOTTLE], m, n, s);
        return;
    case 6:
        axisSpheres(&g_stoneShape[SHAPE_SHELL], m, n, s);
        return;
    case 3: {                           /* (x87: the x parts stay wide, the y / z parts go through floats) */
        double p0 = (double)m[12] - (double)m[4] * 0.0571f, t0;
        float p[3], t;
        *n = 6;
        s[0][3] = 0.123f;
        s[1][3] = 0.0517f;
        for (k = 0; k < 3; k++) {
            s[0][k] = (float)((double)m[4 + k] * 0.0275f + m[12 + k]);
            s[1][k] = (float)((double)m[4 + k] * 0.2228f + m[12 + k]);
            p[k] = (float)((double)m[12 + k] - (double)m[4 + k] * 0.0571f);
        }
        for (i = 2; i < 6; i++)
            s[i][3] = 0.04018f;
        for (i = 0; i < 2; i++) {       /* along Z (0x40cbf0), then along X (0x406640) */
            const float *ax = i ? m : m + 8;
            float (*a)[4] = &s[2 + i * 2];
            t0 = (double)ax[0] * 0.104f;
            a[0][0] = (float)(t0 + p0);
            a[1][0] = (float)(p0 - t0);
            for (k = 1; k < 3; k++) {
                t = (float)((double)ax[k] * 0.104f);
                a[0][k] = (float)((double)ax[k] * 0.104f + p[k]);
                a[1][k] = p[k] - t;
            }
        }
        return;
    }
    case 5: {
        const STONESHAPE *t = &g_stoneShape[SHAPE_BUCKET];
        *n = 6;
        for (i = 0; i < 6; i++) {
            s[i][3] = t->r[i];
            for (k = 0; k < 3; k++) {
                float f = m[k] * t->pos[i][0];
                f = (float)((double)m[4 + k] * t->pos[i][1] + f);
                f = (float)((double)m[8 + k] * t->pos[i][2] + f);
                s[i][k] = m[12 + k] + f;
            }
        }
        return;
    }
    case 7: {
        const STONESHAPE *t = &g_stoneShape[SHAPE_KETTLE];
        *n = 4;
        for (i = 0; i < 4; i++) {
            s[i][3] = t->r[i];
            for (k = 0; k < 3; k++) {
                s[i][k] = (float)((double)m[k] * t->pos[i][0] + m[12 + k]);
                s[i][k] = (float)((double)m[4 + k] * t->pos[i][1] + s[i][k]);
                s[i][k] = (float)((double)m[8 + k] * t->pos[i][2] + s[i][k]);
            }
        }
        return;
    }
    }
}

static double len3d(const float *v)
{
    return sqrt((double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2]);
}

/* @ 0x50f110  the timers the sleep test reads: slow (the larger of the velocity and the momentum below 0.5556),
 * slow spin (below 1), and the time since +0x22c was last cleared by a contact */
void stoneRestTimers(STONE *st, float dt)
{
    const float *v = len3d(st->rb.vel) <= len3d(st->rb.P) ? st->rb.P : st->rb.vel;
    float f;
    if (0.5555556f <= len3d(v))
        st->slowTime = 0.0f;
    else
        st->slowTime = dt + st->slowTime;
    if (1.0f <= len3d(st->rb.omega))
        st->slowSpinTime = 0.0f;
    else
        st->slowSpinTime = dt + st->slowSpinTime;
    f = dt;
    if (0.095f <= dt)
        f = 0.095f;
    f = f + st->contactTime;
    st->contactTime = f;
    if (0.1f <= f)
        st->restTime = 0.0f;
    else
        st->restTime = dt + st->restTime;
}

/* @ 0x50f4c0  asleep (slow and not spinning for over 2 s, resting for over 1 s): the momenta and velocities are
 * cleared */
int stoneAsleep(STONE *st)
{
    if (st->slowTime > 2.0f && st->slowSpinTime > 2.0f && st->restTime > 1.0f) {
        memset(st->rb.P, 0, 12);
        memset(st->rb.vel, 0, 12);
        memset(st->rb.L, 0, 12);
        memset(st->rb.omega, 0, 12);
        return 1;
    }
    return 0;
}

/* @ 0x50eee0  the momenta limited: |P| to maxImpLinear (0x572084) x mass, |L| to maxImpAng (0x572080) */
void stoneLimitMomentum(STONE *st, float maxLinear, float maxAng)
{
    RBODY *b = &st->rb;
    double k;
    float l;
    int i;
    if ((double)maxLinear * b->mass < len3d(b->P)) {
        l = (float)len3d(b->P);
        if (l >= 1e-06f && fabs((double)l - 1.0) >= 1e-06f) {
            k = 1.0 / l;
            for (i = 0; i < 3; i++)
                b->P[i] = (float)(k * b->P[i]);
        }
        k = (double)maxLinear * b->mass;
        for (i = 0; i < 3; i++)
            b->P[i] = (float)(k * b->P[i]);
    }
    if (maxAng < len3d(b->L)) {
        l = (float)len3d(b->L);
        if (l >= 1e-06f && fabs((double)l - 1.0) >= 1e-06f) {
            k = 1.0 / l;
            for (i = 0; i < 3; i++)
                b->L[i] = (float)(k * b->L[i]);
        }
        for (i = 0; i < 3; i++)
            b->L[i] = maxAng * b->L[i];
    }
}

/* ---- the waterfalls' mist (0x51d720 .. 0x51e5e0; src\game\waterfall.c) ---- */

void mtxRotAbout(const float *p, const float *axis, float deg, float *out);    /* 0x4083f0 */

/* @ 0x51e390  the mist's fade by the camera's place: d = the camera's distance in front of the mark's plane, along
 * the mark's direction flattened to x / z; alpha behind the plane, 0 further than len in front of it, between
 * them alpha x (1 - d / len) (unrounded, ST0) */
double mistFade(const float *pos, const float *dir, float alpha, float len, const float *eye)
{
    double inv = 1.0f / sqrt((double)dir[2] * dir[2] + (double)dir[0] * dir[0]), dd;
    float invf = (float)inv, ndx = (float)(inv * dir[0]), ndz = (float)((double)dir[2] * invf), d;
    dd = -(((double)pos[2] - eye[2]) * ndz + ((double)pos[0] - eye[0]) * ndx);
    d = (float)dd;
    if (dd < 0.0)
        return alpha;
    if (d > len)
        return 0.0;
    if (fabs((double)len) < 1e-06f)
        return 0.0;
    return -(double)alpha * d / len + alpha;
}

/* @ 0x51e5e0  a layer's quad: the centre = the mark + offX x side + offY x up; the corners centre + lenX side -
 * lenY up, + lenX side + lenY up, - lenX side + lenY up, - lenX side - lenY up */
void mistQuad(const float *pos, const float *side, const float *up, MISTLAYER *l, float zAdd)
{
    static const float sx[4] = {1.0f, 1.0f, -1.0f, -1.0f}, sy[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
    int i, k;
    l->nVerts = 4;
    for (i = 0; i < 3; i++)
        l->centre[i] = (float)((double)l->offX * side[i] + (double)l->offY * up[i]);
    for (i = 0; i < 3; i++)
        l->centre[i] = (float)((double)pos[i] + l->centre[i]);
    for (k = 0; k < 4; k++) {
        float x = sx[k] < 0.0f ? -l->lenX : l->lenX, y = sy[k] < 0.0f ? -l->lenY : l->lenY;
        for (i = 0; i < 3; i++)
            l->v[k][i] = (float)((double)x * side[i] + (double)y * up[i]);
    }
    for (k = 0; k < 4; k++)
        for (i = 0; i < 3; i++)
            l->v[k][i] = (float)((double)l->centre[i] + l->v[k][i]);
    l->zAdd = zAdd;
}

/* @ 0x51e470  the mist box of a mark, a prism: heights the mark's y + OffsetY -+ LenY; corners 1.5 LenX to both
 * sides (shifted by OffsetX) from LenZNear in front of the mark to LenZFar behind it */
void mistBox(MISTREC *r, const MISTSET *s)
{
    float px = r->pos[0], sx = r->side[0], pz = r->pos[2], sz = r->side[2], d0 = r->dir[0], d2 = r->dir[2];
    float rx, rz, c, lz, nf;
    double a, b, lx;
    r->box.y0 = (float)((double)r->pos[1] - s->lenY + s->offY);
    r->box.y1 = (float)((double)s->offY + r->pos[1] + s->lenY);
    r->box.count = 4;
    a = (double)s->lenX * 1.5f;
    b = a + s->offX;
    rx = (float)(b * sx + px);
    rz = (float)((double)sz * b + pz);
    c = (float)((double)s->offX - a);
    lx = (double)px + (double)c * sx;
    lz = (float)((double)sz * c + pz);
    r->box.pt[0][0] = (float)((double)s->lenZNear * d0 + rx);
    r->box.pt[0][1] = (float)((double)d2 * s->lenZNear + rz);
    r->box.pt[1][0] = (float)((double)s->lenZNear * d0 + lx);
    r->box.pt[1][1] = (float)((double)d2 * s->lenZNear + lz);
    nf = -s->lenZFar;
    r->box.pt[2][0] = (float)((double)nf * d0 + lx);
    r->box.pt[2][1] = (float)((double)d2 * nf + lz);
    r->box.pt[3][0] = (float)((double)nf * d0 + rx);
    r->box.pt[3][1] = (float)((double)d2 * nf + rz);
}

/* @ 0x51d720  a mark's record after its place and direction are set: up (0, 1, 0), side = up x dir, the box, the
 * four layers' sizes and offsets (the base: LenX / LenY at OffsetX / OffsetY; the twists: TLenX / TLenY at
 * TOffsetX_n / TOffsetY_n) and their quads */
int mistRecInit(MISTREC *r, const MISTSET *s)
{
    const float *d = r->dir;
    float *u = r->up;
    int i;
    u[0] = 0.0f, u[1] = 1.0f, u[2] = 0.0f;
    r->side[0] = (float)((double)d[2] * u[1] - (double)u[2] * d[1]);
    r->side[1] = (float)((double)u[2] * d[0] - (double)u[0] * d[2]);
    r->side[2] = (float)((double)u[0] * d[1] - (double)d[0] * u[1]);
    mistBox(r, s);
    r->nLayers = 4;
    r->layer[0].lenX = s->lenX;
    r->layer[0].lenY = s->lenY;
    r->layer[0].offX = s->offX;
    r->layer[0].offY = s->offY;
    for (i = 1; i < 4; i++) {
        r->layer[i].lenX = s->tLenX;
        r->layer[i].lenY = s->tLenY;
        r->layer[i].offX = s->tOffX[i];
        r->layer[i].offY = s->tOffY[i];
    }
    for (i = 0; i < r->nLayers; i++)
        mistQuad(r->pos, r->side, r->up, &r->layer[i], 0.0f);
    return 1;
}

/* @ 0x51d870  a frame: the twist layers' corners turn about the mark's direction through their layer's centre
 * (0x4083f0) by TwistSpeed_n x dt degrees, the third one the other way */
int mistSpin(MISTREC *r, const MISTSET *s, float dt)
{
    int b, k, j;
    for (b = 1; b < r->nLayers; b++) {
        MISTLAYER *l = &r->layer[b];
        float ang = (float)((double)dt * s->twistSpeed[b]);
        if (b == 3)
            ang = -ang;
        for (k = l->nVerts - 1; k >= 0; k--) {
            float m[16], t[3];
            mtxRotAbout(l->centre, r->dir, ang, m);
            for (j = 0; j < 3; j++) {
                float a = (float)(0.0 + (double)m[j] * l->v[k][0] + (double)m[4 + j] * l->v[k][1] +
                                  (double)m[8 + j] * l->v[k][2]);
                t[j] = (float)((double)m[12 + j] + a);
            }
            l->v[k][0] = t[0], l->v[k][1] = t[1], l->v[k][2] = t[2];
        }
    }
    return 1;
}

/* @ 0x51dd40 (0x51de70 .. 0x51dece)  how far a layer may be pulled towards the camera: the nearest depth of its
 * screen vertices less the near plane (+ 0.01), at most OffsetZ, not below 0 */
float mistZOffset(float minDepth, float zn, float offsetZ)
{
    double t = (double)minDepth - ((double)zn + 0.01f), m = t < offsetZ ? t : (double)offsetZ;
    if (0.0 > m)
        return 0.0f;
    return (float)(t < offsetZ ? t : (double)offsetZ);
}

/* @ 0x519cf0  the Dog's run target near the car (disassembly 0x519cf0 - 0x519f17): v = the dog's place less the
 * car's; when the dog is behind the car (fwd < 0) or ahead of it but outside the cone (|side| > sin ConeAngle), v
 * becomes the car's direction turned by ConeAngle towards the dog's side; v is stretched to at least RadNear and
 * cut to at most the far radius (RadFar_Near .. RadFar_Far by the approach factor). The target is the car's place
 * + v; 1 when the dog is within RadReach of it in x / z. The values the x87 keeps unstored are doubles here. */
int dogTarget(const DOGSET *s, const float *dogPos, const float *carPos, const float *carDir, float factor,
              float *out)
{
    float radNear = s->radNear, radFar, sinCone, v[3], side, fwd, m[16], dx;
    double len, k, v0, outZ, dz;
    int i;
    if (factor < 0.0f)
        radFar = s->radFarNear;
    else if (factor <= 1.0f)
        radFar = (float)(((double)s->radFarFar - s->radFarNear) * factor + s->radFarNear);
    else
        radFar = s->radFarFar;
    sinCone = (float)x87_sin((double)s->coneAngle * 0.017453292f);
    v[0] = dogPos[0] - carPos[0];
    v[1] = dogPos[1] - carPos[1];
    v[2] = dogPos[2] - carPos[2];
    vec2SideFwd(carDir, v, &side, &fwd);
    if (fwd < 0.0f || (0.0f < fwd && sinCone < fabsf(side))) {
        mtxSetRotY(m, (float)((side < 0.0f ? -1.0 : 1.0) * s->coneAngle));
        for (i = 0; i < 3; i++) {
            v[i] = m[i] * carDir[0];
            v[i] = m[4 + i] * carDir[1] + v[i];
            v[i] = m[8 + i] * carDir[2] + v[i];
        }
    }
    len = sqrt((double)v[2] * v[2] + (double)v[1] * v[1] + (double)v[0] * v[0]);
    v0 = v[0];
    if (len < radNear) {
        k = radNear / len;
        v0 = v0 * k;
        v[1] = (float)(v[1] * k);
        v[2] = (float)(v[2] * k);
    } else if (radFar < len) {
        k = radFar / len;
        v0 = v0 * k;
        v[1] = (float)(v[1] * k);
        v[2] = (float)(v[2] * k);
    }
    out[0] = (float)(v0 + carPos[0]);
    out[1] = v[1] + carPos[1];
    outZ = (double)v[2] + carPos[2];
    out[2] = (float)outZ;
    dx = out[0] - dogPos[0];
    dz = outZ - dogPos[2];
    /* (fcomp / test ah, 1: unordered counts as "below", so a dog on the car's very place, NaN here, has reached) */
    return !(sqrt(dz * dz + (double)dx * dx) >= s->radReach);
}

/* ---- the recorded paths (".gpf", the road cars' and the vultures' profiles) ---- */

/* @ 0x472d70  the path's time; past its end it becomes end + 1. 0 while the path is stopped. */
int gpfSetTime(GPF *p, float t)
{
    if (p->stopped)
        return 0;
    if (!(t <= p->end)) {
        p->time = p->end + 1.0f;
        return 1;
    }
    p->time = t;
    return 1;
}

/* @ 0x472d40  1 while the time has not passed the end; else 0, and with reset the cursor and the time go to 0 */
int gpfRunning(GPF *p, int reset)
{
    if (p->time <= p->end)
        return 1;
    if (reset) {
        p->cursor = 0;
        p->time = 0.0f;
    }
    return 0;
}

/* @ 0x472db0  the record at time + dt (the time is advanced): the cursor moves on while the next key's time is not
 * after it (never onto the last key); between the cursor's key and the next the records are mixed linearly (before
 * the cursor's key, or a key pair less than 1e-6 apart: the cursor's record alone; after the next key's time: the
 * next record), else the record of the cursor's key is copied. 0 for another channel count, a stopped path or a
 * time at or past the end. */
int gpfEval(GPF *p, int channels, float *out, float dt)
{
    const GPFKEY *cur = NULL, *next = NULL, *k;
    float t;
    double w, d;
    int i, n;
    if (channels != p->channels || p->stopped || !(p->time < p->end))
        return 0;
    t = dt + p->time;
    p->time = t;
    k = &p->keys[p->cursor];
    if (!(k->time <= t)) {
        next = k;                   /* 0x472e31: the cursor's record */
        goto copy;
    }
    for (;;) {
        n = p->cursor + 1;
        cur = &p->keys[p->cursor];
        next = NULL;
        if (n >= p->nKeys - 1)
            break;
        next = &p->keys[n];
        if (!(next->time <= t))
            break;
        p->cursor = n;
    }
    if (!cur)
        goto copy;
    if (!next) {
        next = cur;
        goto copy;
    }
    if (t < cur->time) {
        w = 1.0f;
    } else if (!(t <= next->time)) {
        w = 0.0f;
    } else {
        d = (double)next->time - cur->time;
        if (fabs(d) < 1e-06f)
            w = 0.0f;
        else
            w = 1.0f - ((double)t - cur->time) / d;
    }
    for (i = 0; i < p->channels; i++)
        out[i] = (float)((1.0f - w) * p->data[next->index + i] + w * p->data[cur->index + i]);
    return 1;
copy:
    memcpy(out, p->data + next->index, (size_t)p->channels * sizeof(float));
    return 1;
}
