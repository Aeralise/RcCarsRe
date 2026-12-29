/* the native renderer (RC_NATIVE_RENDER), [Nature] FootIk (2026-12-29, the user: "the dog and the NPCs should have IK legs that
 * follow the ground"). New code, not in the original game, whose people and dogs play their sequences as on a flat floor.
 *
 * Between the sequence's pose (the bones' world matrices) and the skinning. The height of the ground under each foot against
 * the height the instance stands on is that foot's offset; a lifted foot stays as high over the ground as the sequence lifts it.
 * The body goes down with the lowest foot (a dog's also tilts, by its front and its hind feet), then each leg is bent at its
 * knee so that its ankle comes to its place, and a foot on the ground is turned to the slope. Only the matrices of the bones
 * are changed, never the sequence, the instance's place or what the game decides by them.
 * The legs are found by the original skeletons' names; an instance without them is left alone. */
#ifdef RC_NATIVE_RENDER
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gmview.h"
#include "collide.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "modern.h"
#include "d3d8emu.h"
#include "snow.h"
#include "weather.h"
#include "nrain.h"
#include "nfootik.h"

#define IK_SEEN 45.0f               /* m from a view: farther off the sequence alone */
#define IK_MOST 0.45f               /* the most a foot is moved, of its leg's length */
#define IK_SPEED 14.0f              /* how fast an offset follows (1 / s) */
#define IK_TILT 0.45f               /* the most a dog's body tilts, a foot turns (radians) */
#define RIGS 48

typedef struct LEG {
    R3DOBJ *up, *low, *end, *toe;
    float off, len, print[3];       /* print: its last one in the snow */
    int hind, down;                 /* down: 1 on the ground, 0 lifted since */
} LEG;
typedef struct RIG {
    const R3DINST *inst;
    const R3DOBJ *root;
    int legs;                       /* 0: no skeleton of these */
    LEG leg[4];
    int on;                         /* its last skin had the feet moved */
    float at, pos[3];
} RIG;
static RIG s_rig[RIGS];
static float s_slope[2] = {1e9f, 0.0f};     /* test aid RCCARSRE_FOOTIKSLOPE="<ahead>,<to the side>": a made-up slope (rise a metre) */

static float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void cross(const float *a, const float *b, float *o)
{
    o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}
static float unit(float *v)
{
    float l = sqrtf(dot(v, v));
    if (l > 1e-8f)
        v[0] /= l, v[1] /= l, v[2] /= l;
    return l;
}
static float clampTo(float v, float m) { return v < -m ? -m : v > m ? m : v; }
static void posOf(const R3DOBJ *o, float *p) { memcpy(p, o->world + 12, 12); }

static R3DOBJ *under(R3DOBJ *o, const char *name, int depth)
{
    R3DOBJ *c, *first, *r;
    if (!o || depth > 64)
        return NULL;
    if (!_stricmp(o->name, name))
        return o;
    if (!(first = c = o->child))
        return NULL;
    do {
        if ((r = under(c, name, depth + 1)) != NULL)
            return r;
        c = c->next;
    } while (c && c != first);
    return NULL;
}

/* p -> (p - at) R + at + move for the bone and all below it; the skinned meshes are placed by their bones */
static void turnTree(R3DOBJ *o, const float r[9], const float *at, const float *move, int depth)
{
    R3DOBJ *c, *first;
    int i, k;
    if (!o || depth > 64)
        return;
    if (!o->vertW)
        for (i = 0; i < 4; i++) {
            float v[3];
            for (k = 0; k < 3; k++)
                v[k] = o->world[4 * i + k] - (i == 3 ? at[k] : 0.0f);
            for (k = 0; k < 3; k++)
                o->world[4 * i + k] = v[0] * r[k] + v[1] * r[3 + k] + v[2] * r[6 + k] + (i == 3 ? at[k] + move[k] : 0.0f);
        }
    if (!(first = c = o->child))
        return;
    do {
        turnTree(c, r, at, move, depth + 1);
        c = c->next;
    } while (c && c != first);
}

static void axisTurn(const float *n, float a, float r[9])
{
    float c = cosf(a), s = sinf(a), t = 1.0f - c;
    r[0] = t * n[0] * n[0] + c, r[1] = t * n[0] * n[1] + s * n[2], r[2] = t * n[0] * n[2] - s * n[1];
    r[3] = t * n[0] * n[1] - s * n[2], r[4] = t * n[1] * n[1] + c, r[5] = t * n[1] * n[2] + s * n[0];
    r[6] = t * n[0] * n[2] + s * n[1], r[7] = t * n[1] * n[2] - s * n[0], r[8] = t * n[2] * n[2] + c;
}

/* the turn that takes the direction a to b, at most `most` */
static int turnTo(const float *a, const float *b, float most, float r[9])
{
    float u[3], v[3], n[3], s;
    memcpy(u, a, 12), memcpy(v, b, 12);
    if (unit(u) < 1e-6f || unit(v) < 1e-6f)
        return 0;
    cross(u, v, n);
    if ((s = unit(n)) < 1e-5f)
        return 0;
    axisTurn(n, min(atan2f(s, dot(u, v)), most), r);
    return 1;
}

static void rigMake(RIG *r, R3DINST *inst)
{
    static const char *const names[4][4] = {{"LLEG1", "LLEG2", "LFOOT1", "LFOOT2"}, {"RLEG1", "RLEG2", "RFOOT1", "RFOOT2"},
                                            {"LARM1", "LARM2", "LHAND1", "LHAND2"}, {"RARM1", "RARM2", "RHAND1", "RHAND2"}};
    int i, dog;
    memset(r, 0, sizeof(*r));
    r->inst = inst, r->root = inst->root;
    r->at = -1.0f;
    dog = under(inst->root, "LFOOT3", 0) && under(inst->root, "LHAND2", 0);     /* (four feet) */
    for (i = 0; i < (dog ? 4 : 2); i++) {
        LEG *l = &r->leg[i];
        float a[3], b[3], c[3];
        int k;
        l->up = under(inst->root, names[i][0], 0), l->low = under(inst->root, names[i][1], 0);
        l->end = under(inst->root, names[i][2], 0);
        l->toe = under(inst->root, dog && i < 2 ? (i ? "RFOOT3" : "LFOOT3") : names[i][3], 0);
        l->hind = i < 2;
        if (!l->up || !l->low || !l->end || !l->toe || under(l->up, l->low->name, 0) != l->low)
            return;
        posOf(l->up, a), posOf(l->low, b), posOf(l->end, c);
        for (k = 0; k < 3; k++)
            a[k] -= b[k], c[k] -= b[k];
        l->len = sqrtf(dot(a, a)) + sqrtf(dot(c, c));
        if (!(l->len > 0.01f))
            return;
    }
    r->legs = i;
    logLevel(5, "FootIk: %s: %i legs of %.2f m, foot %s of its shin, %.3f m over its place\n", inst->name, i,
             (double)r->leg[0].len, under(r->leg[0].low, r->leg[0].end->name, 0) ? "a child" : "NOT a child",
             (double)(r->leg[0].toe->world[13] - inst->matrix[13]));
}

static RIG *rigOf(R3DINST *inst)
{
    RIG *old = &s_rig[0];
    int i;
    for (i = 0; i < RIGS; i++) {
        if (s_rig[i].inst == inst && s_rig[i].root == inst->root)
            return &s_rig[i];
        if (!s_rig[i].inst || (old->inst && s_rig[i].at < old->at))
            old = &s_rig[i];
    }
    rigMake(old, inst);
    return old;
}

static int groundAt(R3DSCENE *s, const float *p, float up, float down, float *y, float *n)
{
    static const float dir[3] = {0.0f, -1.0f, 0.0f};
    COLLHIT h;
    float o[3], l;
    int k;
    memset(&h, 0, sizeof(h));
    o[0] = p[0], o[1] = p[1] + up, o[2] = p[2];
    if (!collRay(s, o, dir, up + down, COLLQ_NO_INST, &h))
        return 0;
    *y = h.point[1];
    n[0] = n[2] = 0.0f, n[1] = 1.0f;
    if (h.obj && h.obj->normals && h.face >= 0 && h.face < h.obj->nFaces) {
        const float *q = h.obj->normals[h.face], *m = h.obj->world;
        for (k = 0; k < 3; k++)
            n[k] = q[0] * m[k] + q[1] * m[4 + k] + q[2] * m[8 + k];
        l = unit(n);
        if (l < 1e-6f || fabsf(n[1]) < 0.3f)
            n[0] = n[2] = 0.0f, n[1] = 1.0f;
        else if (n[1] < 0.0f)
            n[0] = -n[0], n[1] = -n[1], n[2] = -n[2];
    }
    return 1;
}

static int seenNear(const float *p)
{
    int i, k;
    for (i = 0; i < viewCount(); i++) {
        const R3D_CAMERA *cam = viewGet(i);
        float d[3];
        for (k = 0; cam && k < 3; k++)
            d[k] = cam->world[12 + k] - p[k];
        if (cam && dot(d, d) < IK_SEEN * IK_SEEN)
            return 1;
    }
    return 0;
}

/* ([Surfaces] DepthTracks in Snow; the user, 2026-12-29: "the dog should leave tracks in the snow under its paws") each paw set down
 * is pressed into the deformation map (nrdeform.h, kind 7), as deep as the snow lies there; the falling snow fills it as the
 * wheels' tracks. By the sequence's own pose, so with FootIk off too */
#define PAW_HALF 0.036f             /* half a paw's width (m) */
static void pawPrints(RIG *r, const R3DINST *inst, const float *side, const float *fwd)
{
    int i, k;
    for (i = 0; i < r->legs; i++) {
        LEG *l = &r->leg[i];
        const float high = l->toe->world[13] - inst->matrix[13];
        D8RUTSTAMP s;
        COLLHIT h;
        static const float dir[3] = {0.0f, -1.0f, 0.0f};
        float p[3], o[3], d = 0.0f;
        if (high > 0.040f)
            l->down = 0;
        if (high > 0.022f || l->down)
            continue;
        l->down = 1;
        for (k = 0; k < 3; k++) {   /* (the bone is at the paw's heel) */
            p[k] = l->toe->world[12 + k] + fwd[k] * PAW_HALF * 0.6f;
            d += (p[k] - l->print[k]) * (p[k] - l->print[k]);
        }
        if (d < 0.05f * 0.05f)
            continue;
        memcpy(o, p, 12);
        o[1] = inst->matrix[13] + 0.2f;
        memset(&h, 0, sizeof(h));
        if (!collRay(inst->scene, o, dir, 0.45f, COLLQ_NO_INST, &h) || !h.obj || snowSurfaceKind(h.obj) != 1 || nskyOpen(h.point) < 0.3f)
            continue;
        memcpy(l->print, p, 12);
        memset(&s, 0, sizeof(s));
        for (k = 0; k < 3; k++) {
            s.a.p[k] = h.point[k] - fwd[k] * PAW_HALF * 1.6f, s.b.p[k] = h.point[k] + fwd[k] * PAW_HALF * 1.6f;
            s.a.side[k] = s.b.side[k] = side[k];
        }
        s.a.way = -PAW_HALF * 1.6f, s.b.way = PAW_HALF * 1.6f;
        s.a.half = s.b.half = PAW_HALF;
        s.a.strength = s.b.strength = 1.0f;
        s.depth[0] = s.depth[1] = PAW_HALF * 0.36f;
        s.kind[0] = s.kind[1] = 7;
        s.left = weatherDef() && weatherDef()->snow ? weatherDef()->snowTrackFill : 180.0f;
        d8RutStamp(&s);
    }
}

/* the ankle to `to`: the knee's angle by the distance, then the whole leg turned */
static void legBend(const LEG *l, const float *to, const float *side)
{
    static const float none[3] = {0.0f, 0.0f, 0.0f};
    float a[3], b[3], c[3], u[3], v[3], w[3], n[3], r[9], la, lb, d, now, want;
    int k;
    posOf(l->up, a), posOf(l->low, b), posOf(l->end, c);
    for (k = 0; k < 3; k++)
        u[k] = a[k] - b[k], v[k] = c[k] - b[k], w[k] = to[k] - a[k];
    la = sqrtf(dot(u, u)), lb = sqrtf(dot(v, v)), d = sqrtf(dot(w, w));
    if (la < 1e-4f || lb < 1e-4f)
        return;
    d = min(max(d, fabsf(la - lb) * 1.02f + 0.001f), (la + lb) * 0.999f);
    now = acosf(clampTo(dot(u, v) / (la * lb), 1.0f));
    want = acosf(clampTo((la * la + lb * lb - d * d) / (2.0f * la * lb), 1.0f));
    cross(u, v, n);                 /* (the knee's axis: as it is bent now, a straight leg by the body's side) */
    if (unit(n) < 0.03f * la * lb)
        memcpy(n, side, 12);
    axisTurn(n, want - now, r);
    turnTree(l->low, r, b, none, 0);
    posOf(l->end, c);
    for (k = 0; k < 3; k++)
        v[k] = c[k] - a[k];
    if (turnTo(v, w, 3.0f, r))
        turnTree(l->up, r, a, none, 0);
}

int nfootIk(R3DINST *inst)
{
    static const float none[3] = {0.0f, 0.0f, 0.0f}, still[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    RIG *r;
    float side[3], fwd[3], low[2] = {1e9f, 1e9f}, mid[2] = {0.0f, 0.0f}, base[4][3], foot[4][9], norm[4][3], high[4], dt, *o;
    int i, k, ok[4], jump, was, more = 0;
    const int snow = g_modern.depthTracks && g_modern.materials && snowTracks();
    if (!(g_modern.footIk || snow) || !inst || !inst->root || !inst->scene || inst->scene != g_scene || !inst->clsId || !g_scene->env)
        return 0;
    if (s_slope[0] > 1e8f) {
        const char *e = getenv("RCCARSRE_FOOTIKSLOPE");
        s_slope[0] = 0.0f;
        if (e)
            sscanf(e, "%f,%f", &s_slope[0], &s_slope[1]);
    }
    r = rigOf(inst);
    was = r->on, r->on = 0;         /* (a skin with the feet moved is not left on it) */
    if (!r->legs || !seenNear(inst->matrix + 12))
        return was;
    o = inst->matrix + 12;
    memcpy(side, inst->matrix, 12), memcpy(fwd, inst->matrix + 8, 12);
    if (unit(side) < 1e-6f || unit(fwd) < 1e-6f || inst->matrix[5] < 0.5f * inst->scale)
        return was;                 /* (thrown over, lying) */
    if (snow && r->legs == 4)
        pawPrints(r, inst, side, fwd);
    if (!g_modern.footIk)
        return was;
    dt = r->at < 0.0f ? 1.0f : g_gmp.time - r->at;
    jump = dt < 0.0f || dt > 0.5f || fabsf(o[0] - r->pos[0]) + fabsf(o[1] - r->pos[1]) + fabsf(o[2] - r->pos[2]) > 1.0f;
    r->at = g_gmp.time;
    memcpy(r->pos, o, 12);
    for (i = 0; i < r->legs; i++) {
        LEG *l = &r->leg[i];
        float p[3], e[3], y, t = 0.0f, most = l->len * IK_MOST;
        posOf(l->toe, p), posOf(l->end, e);
        for (k = 0; k < 3; k++)
            p[k] = 0.5f * (p[k] + e[k]);
        high[i] = min(l->toe->world[13], e[1]) - o[1];
        p[1] = o[1];
        ok[i] = groundAt(inst->scene, p, most + 0.05f, most * 1.6f, &y, norm[i]);
        if (s_slope[0] != 0.0f || s_slope[1] != 0.0f) {     /* (test aid RCCARSRE_FOOTIKSLOPE) */
            float f = 0.0f, g = 0.0f;
            for (k = 0; k < 3; k += 2)
                f += (p[k] - o[k]) * fwd[k], g += (p[k] - o[k]) * side[k];
            y = o[1] + f * s_slope[0] + g * s_slope[1], ok[i] = 1;
            for (k = 0; k < 3; k++)
                norm[i][k] = (k == 1 ? 1.0f : 0.0f) - fwd[k] * s_slope[0] - side[k] * s_slope[1];
            unit(norm[i]);
        }
        if (ok[i])
            t = clampTo(y - o[1], most);
        else
            norm[i][0] = norm[i][2] = 0.0f, norm[i][1] = 1.0f;     /* (over an edge, in the air: as the sequence has it) */
        l->off = jump ? t : l->off + (t - l->off) * (1.0f - expf(-dt * IK_SPEED));
        more |= fabsf(t - l->off) > 0.002f;
        k = r->legs == 4 && !l->hind;
        low[k] = min(low[k], l->off);
        mid[k] += 0.5f * ((e[0] - o[0]) * fwd[0] + (e[1] - o[1]) * fwd[1] + (e[2] - o[2]) * fwd[2]);
    }
    for (i = 0; i < r->legs; i++) { /* (where the ankles would be on the flat; the feet as the sequence turns them) */
        const float *m = r->leg[i].end->world;
        posOf(r->leg[i].end, base[i]);
        for (k = 0; k < 9; k++)
            foot[i][k] = m[(k / 3) * 4 + k % 3];
    }
    {   /* the body */
        float move[3] = {0.0f, 0.0f, 0.0f}, turn[9], a = 0.0f;
        R3DOBJ *c, *first;
        move[1] = low[0];
        memcpy(turn, still, sizeof(turn));
        if (r->legs == 4 && fabsf(mid[1] - mid[0]) > 0.05f) {
            float g = (low[1] - low[0]) / (mid[1] - mid[0]);
            a = clampTo(atanf(g), IK_TILT);
            move[1] = low[0] - tanf(a) * mid[0];
            axisTurn(side, -a, turn);   /* (forward up for a rise ahead) */
            {   /* (its hips and shoulders stay over its feet: legs upright on a slope) */
                float h = 0.0f, go;
                for (i = 0; i < 4; i++)
                    h += 0.25f * (r->leg[i].up->world[13] - o[1]);
                go = 0.9f * h * sinf(a);
                move[0] += fwd[0] * go, move[2] += fwd[2] * go;
            }
        }
        if ((first = c = inst->root->child) != NULL && (fabsf(move[1]) > 1e-5f || fabsf(a) > 1e-5f))
            do {
                turnTree(c, turn, o, move, 0);
                c = c->next;
            } while (c && c != first);
    }
    for (i = 0; i < r->legs; i++) {
        LEG *l = &r->leg[i];
        float to[3], m[9], back[9], w, up[3] = {0.0f, 1.0f, 0.0f}, n[3];
        int j;
        memcpy(to, base[i], 12);
        to[1] += l->off;
        legBend(l, to, side);
        /* the foot's own turn back, then to the slope as far as it is on the ground */
        for (j = 0; j < 3; j++)
            for (k = 0; k < 3; k++) {   /* (inverse of now, times then; the bones have no scale worth it) */
                const float *q = l->end->world;
                float s0 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2], s1 = q[4] * q[4] + q[5] * q[5] + q[6] * q[6],
                      s2 = q[8] * q[8] + q[9] * q[9] + q[10] * q[10];
                m[j * 3 + k] = q[j] * foot[i][k] / max(s0, 1e-9f) + q[4 + j] * foot[i][3 + k] / max(s1, 1e-9f) +
                               q[8 + j] * foot[i][6 + k] / max(s2, 1e-9f);
            }
        posOf(l->end, to);
        turnTree(l->end, m, to, none, 0);
        w = 1.0f - min(max(high[i] - 0.10f * l->len, 0.0f) / (0.25f * l->len), 1.0f);
        for (k = 0; k < 3; k++)
            n[k] = up[k] + (norm[i][k] - up[k]) * w;
        if (ok[i] && w > 0.0f && turnTo(up, n, IK_TILT, back)) {
            R3DOBJ *part = r->legs == 4 ? l->toe : l->end;  /* (a dog's paw alone: what is above it stands) */
            posOf(part, to);
            turnTree(part, back, to, none, 0);
        }
    }
    r->on = 1;
    if (more)                       /* (one who stands still: again in the next frame, until the feet are there) */
        inst->update |= 4;
    return 1;
}
#endif
