/* The cars' visible wheels and suspension (research\reimpl\wheels_antenna.md sections 1 - 7, FINDINGS F-V01 .. F-V03).
 *  - at the car's creation (0x503e60 after the upgrades 0x50bcd0) the model's create-ani-proc finds the nodes by
 *    name: Overkill 0x504190 -> 0x504270 (Buggy 0x5051e0, Hummer 0x506040);
 *  - at the start of the physics reset 0x4f2910, 0x504030 saves the nodes' rest local matrices: Overkill 0x504520 ->
 *    0x5045e0, with the shock absorbers' rest length from WheelsVisual / SpringLength and their far ends in the
 *    axle's frame;
 *  - for every view, just before the car's draw (0x507640, message 0x68), 0x504070(obj, lod) poses the drawn model
 *    from the car's state: Overkill 0x5048f0 -> 0x504990 (steering nodes Ry(steer), wheels Rz(spin), the axles'
 *    pitch and roll from the wheels' heights, the 8 shock absorbers aimed at their axle points and stretched), then
 *    0x50bf70 scales the wheels' local z by the tyre upgrade's width (0x50bf50).
 * The race's cars are set up with 0x50bcd0(0, ...), which skips the width of 0x50bfb0 (decomp 0x50bcd0.c: only with
 * its first argument), so the rest matrices carry the model's own scale and a posed wheel is width wide (not
 * width squared).
 *  - the Buggy (0x5051e0 -> 0x5052c0, 0x505540 -> 0x505600, 0x505850 -> 0x5058f0): independent wheels, each with
 *    the three arm nodes AXLE_<corner>_UP / _DOWN / _WHEEL turned about x by the angle whose table height (0x505720:
 *    1800 entries per wheel, 0x14dcd24, built once for the whole program) is the wheel's (0x505ed0), within Springs
 *    angleProcUpMax / DownMax; the front wheels themselves steer; the four Spring<n>_1 / _2 pairs aim at each other;
 *  - the Hummer (0x506040 -> 0x506120, 0x5063f0 -> 0x5064d0, 0x5069b0 -> 0x506a50): six wheels on FRONT_AXLE /
 *    REAR_AXLE / MIDDLE_AXLE, their roll and pitch from the tables 0x14e3dcc / 0x14e922c (0x506730, 0x5071c0), the
 *    middle axle moved up and down within 0x14ee68c, the middle wheels steering by 0.3 of the angle, the wheels
 *    turning Rz(-spin), six spring pairs. Both ported from the disassembly (0x5051e0 - 0x507280).
 * Every model has four tables: the main model's (lod -1) and those of the LOD instances Car<n>LOD1 .. 3 (car data
 * + 0xe718; lod 0 .. 2, tables + 0x7168 .. / + 0xb504 .. / + 0xd104 ..). LOD1 (0) is posed as the main model
 * (with its own shock absorbers: the Buggy's LOD1 has the coil Spring<n>_1 on `axles` and the rod
 * Spring<n>_2_GRE1 on the arm, the main model the other way round; the pair code is the same), LOD2 (1) without
 * the shock absorbers (the Overkill and the Hummer steer the front wheels themselves there), LOD3 (2) not at all.
 * The view's LOD comes from racers.c ('$CAR' 0x67 -> 0x501d20 / 0x501d80). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "rc_base.h"
#include "geom.h"
#include "rbody.h"
#include "settings.h"
#include "carset.h"
#include "carpose.h"

void mtxMul(const float *a, const float *b, float *out);                /* 0x40c7f0 */
void mtxTranslate(float *m, float x, float y, float z, int mode);       /* 0x40c880 */
void mtxScale(float *m, float x, float y, float z, int mode);           /* 0x40c9a0 */
void mtxRotX(float *m, float deg, int mode);                            /* 0x40ca30 */
void mtxRotY(float *m, float deg, int mode);                            /* 0x40cab0 */
void mtxRotZ(float *m, float deg, int mode);                            /* 0x40cb30 */
int mtxRotOnto(const float *a, const float *b, float *out);             /* 0x407620 */
double x87_atan2(double y, double x);

static const char *const s_ani1Wheels[4] = {"WHEEL_FRONT_LEFT", "WHEEL_FRONT_RIGHT", "WHEEL_REAR_LEFT",
                                            "WHEEL_REAR_RIGHT"};                                    /* 0x573324 */
static const char *const s_ani1Steer[2] = {"AXLE_FRONT_LEFT_SUPPORT", "AXLE_FRONT_RIGHT_SUPPORT"};  /* 0x573334 */
static const char s_ani1Front[] = "FRONT_AXLE";                                                     /* 0x57333c */
static const char s_ani1Rear[] = "REAR_AXLE";                                                       /* 0x573340 */
static const char *const s_ani1Springs[8] = {"SPRING_REAR_1", "SPRING_REAR_2", "SPRING_REAR_3", "SPRING_REAR_4",
                                             "SPRING_FRONT_1", "SPRING_FRONT_2", "SPRING_FRONT_3",
                                             "SPRING_FRONT_4"};                                     /* 0x573344 */
static const float s_tyreWidth[4] = {0.95f, 1.07f, 1.25f, 1.35f};                                  /* 0x573c20 */

/* ---- helpers ---- */

typedef struct PREFIXFIND {
    const char *name;               /* 0x7228ec */
    size_t len;
    R3DOBJ *found;
} PREFIXFIND;

/* @ 0x4514d0 */
static int findPrefix(R3DOBJ *o, void *param)
{
    PREFIXFIND *f = (PREFIXFIND *)param;
    if (!strncmp(o->name, f->name, f->len)) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, findPrefix, param);
}

/* @ 0x451420  the first object of the tree (the root, then its children in order, depth first) whose name starts
 * with the given one */
static R3DOBJ *objFindPrefix(R3DOBJ *root, const char *name)
{
    PREFIXFIND f;
    if (!root)
        return NULL;
    f.name = name;
    f.len = strlen(name);
    f.found = NULL;
    findPrefix(root, &f);
    return f.found;
}

/* a point through a matrix (row vector: p * m) */
static void xform(const float *m, const float *p, float *out)
{
    int j;
    for (j = 0; j < 3; j++)
        out[j] = m[j] * p[0] + m[4 + j] * p[1] + m[8 + j] * p[2] + m[12 + j];
}

/* the normalisation the engine inlines (0x40f5c0's kind): untouched below 1e-6 or when already of length 1 */
static void normalise(float *v)
{
    float l = (float)sqrt((double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2]);
    if (l >= 1e-06f && fabs((double)l - 1.0f) >= 1e-06f) {
        float k = 1.0f / l;
        v[0] *= k, v[1] *= k, v[2] *= k;
    }
}

/* @ 0x503e20  node.local = W * inverse(parent.world) */
static void nodeSetWorld(R3DOBJ *node, const float *w)
{
    float inv[16];
    mtxInverse(node->parent->world, inv);
    mtxMul(w, inv, node->local);
}

static R3DOBJ *need(R3DINST *inst, const char *name)
{
    R3DOBJ *o = objFindPrefix(inst->root, name);
    if (!o)
        logErr("CAR: can't find object %s for procedural animation", name);
    return o;
}

/* ---- the Overkill (model 0) ---- */

/* @ 0x504270  the Overkill's nodes in an instance (lod -1 the main model, 0 / 1 LOD1 / LOD2; LOD3 = 2 has none) */
static int ani1FindNodes(R3DINST *inst, ANI1 *t, int lod)
{
    float inv[16];
    int i;
    if (lod == 2)
        return 1;
    for (i = 0; i < 4; i++)
        if (!(t->wheel[i] = need(inst, s_ani1Wheels[i])))
            return 0;
    instUpdate(inst, 0x44);                             /* (0x448d50(inst, 0x40): the inverse matrix + 0x138) */
    if (!mtxInverse(inst->matrix, inv))
        return 0;
    for (i = 0; i < 4; i++) {                           /* 0x44e610: the node's world position; into the car frame */
        float pos[3];
        mtxGetPos(t->wheel[i]->world, pos);
        xform(inv, pos, t->attach[i]);
    }
    for (i = 0; i < 2; i++)                             /* LOD2 steers the wheels themselves */
        t->steer[i] = objFindPrefix(inst->root, lod == 1 ? s_ani1Wheels[i] : s_ani1Steer[i]);
    for (i = 0; i < 2; i++)
        if (!t->steer[i]) {
            logErr("CAR: can't find object %s for procedural animation", s_ani1Steer[i]);
            return 0;
        }
    t->frontAxle = objFindPrefix(inst->root, s_ani1Front);
    t->rearAxle = objFindPrefix(inst->root, s_ani1Rear);
    if (!t->frontAxle || !t->rearAxle) {
        logErr("CAR: can't find object %s for procedural animation", !t->frontAxle ? s_ani1Front : s_ani1Rear);
        return 0;
    }
    if (lod > 0)
        return 1;
    t->nSprings = 8;
    for (i = 0; i < t->nSprings; i++)
        if (!(t->spring[i].node = need(inst, s_ani1Springs[i])))
            return 0;
    return 1;
}

/* @ 0x5045e0  the rest state of a table: the nodes' local matrices; for the main model and LOD1 the shock
 * absorbers' rest length (the int slider WheelsVisual / SpringLength 1 .. 100 -> 0.01 .. 0.1) and their far ends
 * (the node's position + length along its z axis) in their axle's frame */
static int ani1SaveRest(ANI1 *t, int lod)
{
    int i, k;
    if (lod == 2)
        return 1;
    for (i = 0; i < 4; i++)
        memcpy(t->wheelRest[i], t->wheel[i]->local, sizeof(t->wheelRest[i]));
    memcpy(t->frontRest, t->frontAxle->local, sizeof(t->frontRest));
    memcpy(t->rearRest, t->rearAxle->local, sizeof(t->rearRest));
    memcpy(t->steerRest[0], t->steer[0]->local, sizeof(t->steerRest[0]));
    memcpy(t->steerRest[1], t->steer[1]->local, sizeof(t->steerRest[1]));
    if (lod >= 1)
        return 1;
    for (k = 0; k < t->nSprings; k++)
        memcpy(t->spring[k].rest, t->spring[k].node->local, sizeof(t->spring[k].rest));
    for (k = 0; k < t->nSprings; k++) {
        ANI1SPRING *sp = &t->spring[k];
        float p0[3], z[3], p1[3], inv[16], len;
        int v = 0;                                      /* (the original's slot is not initialised) */
        sp->axle = k < 4 ? t->rearAxle : t->frontAxle;
        mtxGetPos(sp->node->world, p0);
        mtxGetAxisZ(sp->node->world, z);
        normalise(z);
        setGetInt("WheelsVisual", "SpringLength", &v);
        len = (float)(unsigned)v;                       /* fild qword of the zero-extended int */
        if (len < 1.0f)
            len = 0.01f;
        else if (len > 100.0f)
            len = 0.1f;
        else
            len = (len - 1.0f) * 0.0009090909f + 0.01f;
        sp->length = len;
        p1[0] = len * z[0] + p0[0];
        p1[1] = z[1] * len + p0[1];
        p1[2] = z[2] * len + p0[2];
        mtxInverse(sp->axle->world, inv);
        xform(inv, p1, sp->end);
    }
    return 1;
}

/* the wheel's height in the car frame: its centre with s2 (0x4efb20) through the car's inverse matrix (+ 0x138) */
static float wheelY(const CARPHYS *c, const float *inv, int i)
{
    float w[3], l[3];
    carPhysWheelCentre(c, i, 1, w);
    xform(inv, w, l);
    return l[1];
}

/* @ 0x504990  the Overkill's pose of an instance (inst: the car's own or a LOD's; t its table) from the car's
 * state */
static void ani1Pose(R3DINST *inst, const CARPHYS *c, int lod, ANI1 *t, float attachY)
{
    const float lenAxe = carSprings(carPhysProfile(c))->lenAxe;
    float inv[16], ya, yb, roll, pitch;
    int i, k;
    if (lod == 2)
        return;
    instUpdate(inst, 4);
    memcpy(t->steer[0]->local, t->steerRest[0], sizeof(t->steerRest[0]));
    memcpy(t->steer[1]->local, t->steerRest[1], sizeof(t->steerRest[1]));
    mtxRotY(t->steer[0]->local, c->steer, MTX_PRE);
    mtxRotY(t->steer[1]->local, c->steer, MTX_PRE);
    for (i = 0; i < c->nWheels && i < 4; i++) {
        if (lod != 1 || i > 1)                          /* LOD2: wheels 0 / 1 are the steering nodes */
            memcpy(t->wheel[i]->local, t->wheelRest[i], sizeof(t->wheelRest[i]));
        mtxRotZ(t->wheel[i]->local, c->w[i].spin * 57.295776f, MTX_PRE);
    }
    mtxInverse(c->inst->matrix, inv);

    /* the rear axle: wheels 2 (left) and 3 */
    ya = wheelY(c, inv, 2);
    yb = wheelY(c, inv, 3);
    roll = (float)-(x87_atan2(((double)ya - yb) * 4.0f, 1.0) * 57.295776f);
    pitch = (float)-(x87_atan2((double)((yb + ya) * 0.5f - attachY) / lenAxe, 1.0) * 57.295776f);
    if (pitch < -90.0f)
        pitch = -90.0f;
    else if (pitch > 30.0f)
        pitch = 30.0f;
    memcpy(t->rearAxle->local, t->rearRest, sizeof(t->rearRest));
    mtxRotZ(t->rearAxle->local, pitch, MTX_PRE);
    mtxRotX(t->rearAxle->local, -roll, MTX_PRE);

    /* the front axle: wheels 0 (left) and 1; the same angles with the opposite signs */
    ya = wheelY(c, inv, 0);
    yb = wheelY(c, inv, 1);
    roll = (float)(x87_atan2(((double)ya - yb) * 4.0f, 1.0) * 57.295776f);
    {
        double p = x87_atan2((double)((ya + yb) * 0.5f - attachY) / lenAxe, 1.0) * 57.295776f;
        if (p < -30.0f)
            p = -30.0f;
        else if (p > 90.0f)
            p = 90.0f;
        pitch = (float)-p;
    }
    memcpy(t->frontAxle->local, t->frontRest, sizeof(t->frontRest));
    mtxRotZ(t->frontAxle->local, pitch, MTX_PRE);
    mtxRotX(t->frontAxle->local, -roll, MTX_PRE);

    if (lod > 0) {
        instMark(inst, 4);
        return;
    }
    for (k = 0; k < t->nSprings; k++)
        memcpy(t->spring[k].node->local, t->spring[k].rest, sizeof(t->spring[k].rest));
    instMark(inst, 4);
    instUpdate(inst, 4);
    for (k = 0; k < t->nSprings; k++) {                 /* the shock absorbers follow their axle */
        ANI1SPRING *sp = &t->spring[k];
        R3DOBJ *node = sp->node;
        float p0[3], z[3], p1[3], d[3], len, rot[16], w[16];
        mtxGetPos(node->world, p0);
        mtxGetAxisZ(node->world, z);
        normalise(z);
        xform(sp->axle->world, sp->end, p1);
        d[0] = p1[0] - p0[0], d[1] = p1[1] - p0[1], d[2] = p1[2] - p0[2];
        len = (float)sqrt((double)d[1] * d[1] + (double)d[2] * d[2] + (double)d[0] * d[0]);
        if (len < 1e-06f) {
            d[0] = z[0], d[1] = z[1], d[2] = z[2];
            len = sp->length;
        } else if (fabs((double)len - 1.0f) >= 1e-06f) {
            float kk = 1.0f / len;
            d[0] *= kk, d[1] *= kk, d[2] *= kk;
        }
        mtxRotOnto(z, d, rot);
        mtxMul(node->world, rot, w);
        mtxTranslate(w, p0[0], p0[1], p0[2], MTX_SET);
        nodeSetWorld(node, w);
        mtxScale(node->local, 1.0f, 1.0f, len / sp->length, MTX_PRE);   /* stretched along its z */
    }
    instMark(inst, 4);
}

/* ---- shared by the Buggy and the Hummer ---- */

/* a point into a frame through its inverse matrix as 0x505720 / 0x5058f0 / 0x506730 inline it: the first product
 * stored, the other two added on the x87 stack, the sum stored, then the translation added */
static void xformInv(const float *m, const float *p, float *out)
{
    int j;
    for (j = 0; j < 3; j++) {
        float t = m[j] * p[0];
        t = (float)((double)t + (double)m[4 + j] * p[1] + (double)m[8 + j] * p[2]);
        out[j] = (float)((double)m[12 + j] + t);
    }
}

/* the two halves of a shock absorber (0x5058f0 at 0x505c74, 0x506a50's last loop): each half is turned so that its
 * axis (row `axis` of its world matrix: 1 for the Buggy, 0 for the Hummer) points at the other half's position,
 * and keeps its rest translation. The world matrices are those before the loop for both halves. */
static void springPair(ANIPAIR *sp, int axis)
{
    int h;
    for (h = 0; h < 2; h++) {
        R3DOBJ *a = sp->node[h], *b = sp->node[1 - h];
        float p0[3], ax[3], pb[3], d[3], len, rot[16], w[16], rp[3];
        mtxGetPos(a->world, p0);                        /* 0x40cbb0 */
        ax[0] = a->world[axis * 4], ax[1] = a->world[axis * 4 + 1], ax[2] = a->world[axis * 4 + 2];
        normalise(ax);                                  /* 0x40cbd0 / 0x406640 */
        mtxGetPos(b->world, pb);
        d[0] = pb[0] - p0[0], d[1] = pb[1] - p0[1], d[2] = pb[2] - p0[2];
        len = (float)sqrt((double)d[2] * d[2] + (double)d[1] * d[1] + (double)d[0] * d[0]);
        if (len < 1e-06f)
            d[0] = ax[0], d[1] = ax[1], d[2] = ax[2];
        else if (fabs((double)len - 1.0f) >= 1e-06f) {
            float k = 1.0f / len;
            d[0] *= k, d[1] *= k, d[2] *= k;
        }
        mtxRotOnto(ax, d, rot);                         /* 0x407620 */
        mtxMul(a->world, rot, w);
        mtxTranslate(w, p0[0], p0[1], p0[2], MTX_SET);
        nodeSetWorld(a, w);                             /* 0x503e20 */
        mtxGetPos(sp->rest[h], rp);
        mtxTranslate(a->local, rp[0], rp[1], rp[2], MTX_SET);
    }
}

/* Rebuild only (diagnostic, RCCARSRE_POSELOG set): every 300th pose of a Buggy / Hummer, each spring pair's halves:
 * world positions (local * parent world as the next update makes them), how well each half's axis points at the
 * other, the local rows' lengths. No effect on the pose. */
static void springLog(const char *what, ANIPAIR *sp, int n, int axis)
{
    static int s_on = -1, s_count;
    int k, h;
    if (s_on < 0)
        s_on = getenv("RCCARSRE_POSELOG") != NULL;
    if (!s_on || (s_count++ % 300))
        return;
    for (k = 0; k < n; k++) {
        float w[2][16], d[3], l;
        for (h = 0; h < 2; h++)
            mtxMul(sp[k].node[h]->local, sp[k].node[h]->parent->world, w[h]);
        d[0] = w[1][12] - w[0][12], d[1] = w[1][13] - w[0][13], d[2] = w[1][14] - w[0][14];
        l = (float)sqrt((double)d[0] * d[0] + (double)d[1] * d[1] + (double)d[2] * d[2]);
        for (h = 0; h < 2; h++) {
            const float *m = sp[k].node[h]->local, *a = w[h] + axis * 4;
            float la = (float)sqrt((double)a[0] * a[0] + (double)a[1] * a[1] + (double)a[2] * a[2]);
            float dot = l > 0.0f && la > 0.0f ? (a[0] * d[0] + a[1] * d[1] + a[2] * d[2]) / (l * la) : 0.0f;
            logLevel(5, "POSE %s pair %d %s (parent %s): world %.4f %.4f %.4f axis.dir %+.4f local rows %.4f %.4f %.4f"
                     " dist %.4f\n", what, k, sp[k].node[h]->name, sp[k].node[h]->parent->name, w[h][12], w[h][13],
                     w[h][14], h ? -dot : dot, sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]),
                     sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]), sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]), l);
        }
    }
}

/* ---- the Buggy (model 1) ---- */

static const char *const s_ani2Arms[12] = {
    "AXLE_FRONT_LEFT_UP", "AXLE_FRONT_LEFT_DOWN", "AXLE_FRONT_LEFT_WHEEL",
    "AXLE_FRONT_RIGHT_UP", "AXLE_FRONT_RIGHT_DOWN", "AXLE_FRONT_RIGHT_WHEEL",
    "AXLE_REAR_LEFT_UP", "AXLE_REAR_LEFT_DOWN", "AXLE_REAR_LEFT_WHEEL",
    "AXLE_REAR_RIGHT_UP", "AXLE_REAR_RIGHT_DOWN", "AXLE_REAR_RIGHT_WHEEL"};                         /* 0x573520 */
static const char *const s_ani2Springs[8] = {"Spring1_1", "Spring1_2", "Spring2_1", "Spring2_2", "Spring3_1",
                                             "Spring3_2", "Spring4_1", "Spring4_2"};                /* 0x573550 */

static float s_ani2Tab[4][POSE_STEPS];  /* 0x14dcd24 the wheel's car-frame height over its UP arm's angle */
static int s_ani2Done[4];               /* 0x14e3da4 built once per wheel for the whole program */

static R3DOBJ *need2(R3DINST *inst, const char *name)
{
    R3DOBJ *o = objFindPrefix(inst->root, name);
    if (!o)
        logErr("CAR: object %s for proc ani not found", name);
    return o;
}

/* the WHEEL_* nodes' positions in the car frame (the loops of 0x5052c0 / 0x506120) */
static int attachPoints(R3DINST *inst, R3DOBJ **wheel, float (*attach)[3], int n)
{
    float inv[16];
    int i;
    instUpdate(inst, 0x44);                             /* (0x448d50(inst, 0x40): the inverse matrix + 0x138) */
    if (!mtxInverse(inst->matrix, inv))
        return 0;
    for (i = 0; i < n; i++) {
        float pos[3];
        mtxGetPos(wheel[i]->world, pos);                /* 0x44e610 */
        xformInv(inv, pos, attach[i]);
    }
    return 1;
}

/* @ 0x5052c0  the Buggy's nodes in an instance (lod as ani1FindNodes) */
static int ani2FindNodes(R3DINST *inst, ANI2 *t, int lod)
{
    int i, k;
    if (lod == 2)
        return 1;
    for (i = 0; i < 4; i++)
        if (!(t->wheel[i] = need2(inst, s_ani1Wheels[i])))     /* 0x573510: the same four names */
            return 0;
    if (!attachPoints(inst, t->wheel, t->attach, 4))
        return 0;
    for (k = 0; k < 4; k++)
        for (i = 0; i < 3; i++)
            if (!(t->arm[k][i].node = need2(inst, s_ani2Arms[k * 3 + i])))
                return 0;
    if (lod < 1)
        for (k = 0; k < 4; k++)
            for (i = 0; i < 2; i++)
                if (!(t->spring[k].node[i] = need2(inst, s_ani2Springs[k * 2 + i])))
                    return 0;
    return 1;
}

/* @ 0x505720  wheel k's table, once: for the UP arm at rest turned by Rx(a), a = -90 and + 0.1 (a float sum) for
 * each of the 1800 entries, the WHEEL_* node's height in the car frame */
static void ani2BuildTable(R3DINST *inst, int k, R3DOBJ *up, const float *rest, R3DOBJ *wheel)
{
    float a = -90.0f, inv[16];
    int i;
    if (s_ani2Done[k])
        return;
    s_ani2Done[k] = 1;
    for (i = 0; i < POSE_STEPS; i++) {
        float pos[3], l[3];
        memcpy(up->local, rest, 16 * sizeof(float));
        mtxRotX(up->local, a, MTX_PRE);
        instMark(inst, 4);
        instUpdate(inst, 4);
        mtxGetPos(wheel->world, pos);                   /* 0x44e610 */
        mtxInverse(inst->matrix, inv);                  /* 0x448d50(inst, 0x40): + 0x138 */
        xformInv(inv, pos, l);
        s_ani2Tab[k][i] = l[1];
        a = a + 0.1f;
    }
}

/* @ 0x505600  the rest state of a table and (the main model's first time) the wheels' tables */
static int ani2SaveRest(R3DINST *inst, ANI2 *t, int lod)
{
    int i, k;
    if (lod == 2)
        return 1;
    for (i = 0; i < 4; i++)
        memcpy(t->wheelRest[i], t->wheel[i]->local, sizeof(t->wheelRest[i]));
    for (k = 0; k < 4; k++) {
        for (i = 0; i < 3; i++)
            memcpy(t->arm[k][i].rest, t->arm[k][i].node->local, sizeof(t->arm[k][i].rest));
        ani2BuildTable(inst, k, t->arm[k][0].node, t->arm[k][0].rest, t->wheel[k]);
    }
    if (lod < 1)
        for (k = 0; k < 4; k++)
            for (i = 0; i < 2; i++)
                memcpy(t->spring[k].rest[i], t->spring[k].node[i]->local, sizeof(t->spring[k].rest[i]));
    return 1;
}

/* @ 0x5058f0  the Buggy's pose (0x505850 picks the instance and the table; an AI's car goes through the plain
 * wrapper 0x506020): the front wheels themselves steer, every wheel turns by its spin, each wheel's three arm
 * nodes are turned about x by the angle whose table height is the wheel's (0x505ed0), clamped by Springs
 * angleProcUpMax / angleProcDownMax (the right wheels' range mirrored), the _WHEEL node by the opposite angle; then
 * the spring halves aim at each other along their y */
static void ani2Pose(R3DINST *inst, const CARPHYS *c, int lod, ANI2 *t)
{
    const CARSPRINGS *sp = carSprings(carPhysProfile(c));
    float inv[16];
    int i, j, k;
    if (lod == 2)
        return;
    instUpdate(inst, 4);
    memcpy(t->wheel[0]->local, t->wheelRest[0], sizeof(t->wheelRest[0]));
    memcpy(t->wheel[1]->local, t->wheelRest[1], sizeof(t->wheelRest[1]));
    mtxRotY(t->wheel[0]->local, c->steer, MTX_PRE);
    mtxRotY(t->wheel[1]->local, c->steer, MTX_PRE);
    for (i = 0; i < c->nWheels && i < 4; i++) {
        if (i > 1)
            memcpy(t->wheel[i]->local, t->wheelRest[i], sizeof(t->wheelRest[i]));
        mtxRotZ(t->wheel[i]->local, c->w[i].spin * 57.295776f, MTX_PRE);
    }
    mtxInverse(c->inst->matrix, inv);
    for (k = 0; k < 4; k++) {
        float y = wheelY(c, inv, k);
        float a = (float)poseArmAngle((const float (*)[POSE_STEPS])s_ani2Tab, k, y), a0 = a;
        float hi = sp->angleUpMax, lo = sp->angleDownMax;
        if (k == 1 || k == 3)
            hi = sp->angleDownMax, lo = sp->angleUpMax;
        lo = -lo;
        if (a < lo)
            a = lo;
        else if (a > hi)
            a = hi;
        {   /* rebuild only (diagnostic, RCCARSRE_POSELOG): the wheel's height, its rest height and the arm angle */
            static int s_n;
            if (getenv("RCCARSRE_POSELOG") && !(s_n++ % 1199))
                logLevel(5, "POSE Buggy wheel %d: y %.4f (rest %.4f, table at 0: %.4f) s %.4f s2 %.4f angle %.1f -> %.1f"
                         " (range %.1f .. %.1f)\n", k, y, t->attach[k][1], s_ani2Tab[k][900], c->w[k].s, c->w[k].s2, a0,
                         a, lo, hi);
        }
        for (j = 0; j < 3; j++) {
            R3DOBJ *node = t->arm[k][j].node;
            memcpy(node->local, t->arm[k][j].rest, sizeof(t->arm[k][j].rest));
            mtxRotX(node->local, j == 2 ? -a : a, MTX_PRE);
        }
    }
    if (lod > 0) {
        instMark(inst, 4);
        return;
    }
    instMark(inst, 4);
    instUpdate(inst, 4);
    for (k = 0; k < 4; k++)
        springPair(&t->spring[k], 1);
    springLog("Buggy", t->spring, 4, 1);
    instMark(inst, 4);
}

/* ---- the Hummer (model 2) ---- */

static const char *const s_ani3Wheels[6] = {"WHEEL_FRONT_LEFT", "WHEEL_FRONT_RIGHT", "WHEEL_REAR_LEFT",
                                            "WHEEL_REAR_RIGHT", "WHEEL_MIDDLE_LEFT", "WHEEL_MIDDLE_RIGHT"};
                                                                                                    /* 0x573748 */
static const char *const s_ani3Axles[3] = {"FRONT_AXLE", "REAR_AXLE", "MIDDLE_AXLE"};               /* 0x573768 */
static const char *const s_ani3Springs[12] = {"Spring1_1", "Spring1_2", "Spring3_1", "Spring3_2", "Spring4_1",
                                              "Spring4_2", "Spring6_1", "Spring6_2", "Spring2_1", "Spring2_2",
                                              "Spring5_1", "Spring5_2"};                            /* 0x573774 */

static float s_ani3Roll[3][POSE_STEPS];     /* 0x14e3dcc a wheel's height in the axle's rest frame over Rx(a); the
                                             * middle axle's row: over Rz(-a) */
static float s_ani3Pitch[3][POSE_STEPS];    /* 0x14e922c a wheel's height in the car frame over Rz(a) (axles 0, 1) */
static int s_ani3RollDone[3];               /* 0x14e3db4 */
static int s_ani3PitchDone[3];              /* 0x14e3dc0 (index 2: the middle axle's row of the roll table) */
static float s_ani3Travel;                  /* 0x14ee68c the middle axle's travel limit: written by every Rz table
                                             * near a = 20; the last writer is the front axle's pitch table */

/* @ 0x506120  the Hummer's nodes in an instance */
static int ani3FindNodes(R3DINST *inst, ANI3 *t, int lod)
{
    int i, k;
    if (lod == 2)
        return 1;
    for (i = 0; i < 6; i++)
        if (!(t->wheel[i] = need2(inst, s_ani3Wheels[i])))
            return 0;
    if (!attachPoints(inst, t->wheel, t->attach, 6))
        return 0;
    for (i = 0; i < 2; i++)                             /* LOD2 steers the wheels themselves */
        t->steer[i] = objFindPrefix(inst->root, lod < 1 ? s_ani1Steer[i] : s_ani3Wheels[i]);
    for (i = 0; i < 2; i++)
        if (!t->steer[i]) {
            logErr("CAR: object %s for proc ani not found", s_ani1Steer[i]);
            return 0;
        }
    for (i = 0; i < 3; i++)
        if (!(t->axle[i] = need2(inst, s_ani3Axles[i])))
            return 0;
    if (lod < 1)
        for (k = 0; k < 6; k++)
            for (i = 0; i < 2; i++)
                if (!(t->spring[k].node[i] = need2(inst, s_ani3Springs[k * 2 + i])))
                    return 0;
    return 1;
}

/* @ 0x506730  an axle's table, once per (axle, kind): the axle at rest turned by Rx(a) (roll != 0) or by Rz(a)
 * (the middle axle: Rz(-a)), a = -90 and + 0.1 per entry; the entry is the wheel node's height through the matrix
 * m (the inverse of the axle's rest world matrix, or of the car's). The Rz tables also leave the wheel's height
 * over the axle node's (through m) near a = 20 (|a - 20| < 0.11) in 0x14ee68c. The axle stays turned by the last
 * entry's angle (the pose restores it). */
static void ani3BuildTable(R3DINST *inst, int k, int roll, float (*tab)[POSE_STEPS], R3DOBJ *axle,
                           const float *rest, R3DOBJ *wheel, const float *m)
{
    int *done = roll ? &s_ani3RollDone[k] : &s_ani3PitchDone[k], i;
    float a = -90.0f, pos[3], ref[3];
    if (*done)
        return;
    *done = 1;
    memcpy(axle->local, rest, 16 * sizeof(float));
    instMark(inst, 4);
    instUpdate(inst, 4);
    mtxGetPos(axle->world, pos);
    xformInv(m, pos, ref);
    for (i = 0; i < POSE_STEPS; i++) {
        float l[3];
        memcpy(axle->local, rest, 16 * sizeof(float));
        if (roll)
            mtxRotX(axle->local, a, MTX_PRE);
        else
            mtxRotZ(axle->local, k == 2 ? -a : a, MTX_PRE);
        instMark(inst, 4);
        instUpdate(inst, 4);
        mtxGetPos(wheel->world, pos);                   /* 0x44e610 */
        xformInv(m, pos, l);
        if (!roll && fabs((double)a - 20.0f) < 0.11000001f)     /* [0x554ab4] */
            s_ani3Travel = (float)fabs((double)l[1] - ref[1]);
        tab[k][i] = l[1];
        a = a + 0.1f;
    }
}

/* @ 0x5064d0  the rest state of a table and (the first time) the axles' tables: middle, rear, front */
static int ani3SaveRest(R3DINST *inst, ANI3 *t, int lod)
{
    int i, k;
    if (lod == 2)
        return 1;
    for (i = 0; i < 6; i++)
        memcpy(t->wheelRest[i], t->wheel[i]->local, sizeof(t->wheelRest[i]));
    for (k = 2; k >= 0; k--) {
        float ainv[16], cinv[16], pos[3], l[3];
        memcpy(t->axleRest[k], t->axle[k]->local, sizeof(t->axleRest[k]));
        mtxInverse(t->axle[k]->world, ainv);            /* 0x40b1f0 */
        if (k == 2)                                     /* 0x506970: wheel 4 */
            ani3BuildTable(inst, 2, 0, s_ani3Roll, t->axle[2], t->axleRest[2], t->wheel[4], ainv);
        else {                                          /* 0x506970: wheels 0 / 3; 0x506990: wheels 0 / 2 */
            ani3BuildTable(inst, k, 1, s_ani3Roll, t->axle[k], t->axleRest[k], t->wheel[k == 1 ? 3 : 0], ainv);
            mtxInverse(inst->matrix, cinv);             /* 0x448d50(inst, 0x40): + 0x138 */
            ani3BuildTable(inst, k, 0, s_ani3Pitch, t->axle[k], t->axleRest[k], t->wheel[k == 1 ? 2 : 0], cinv);
        }
        mtxGetPos(t->axle[k]->world, pos);
        mtxInverse(inst->matrix, cinv);
        xformInv(cinv, pos, l);
        t->restHeight[k] = l[1];
    }
    memcpy(t->steerRest[0], t->steer[0]->local, sizeof(t->steerRest[0]));
    memcpy(t->steerRest[1], t->steer[1]->local, sizeof(t->steerRest[1]));
    if (lod < 1)
        for (k = 0; k < 6; k++)
            for (i = 0; i < 2; i++)
                memcpy(t->spring[k].rest[i], t->spring[k].node[i]->local, sizeof(t->spring[k].rest[i]));
    return 1;
}

/* @ 0x506a50  the Hummer's pose (0x5069b0 picks the instance and the table; an AI's car goes through the plain
 * wrapper 0x507280): the steering nodes Ry(steer), the middle wheels Ry(steer * 0.3), every wheel Rz(-spin); per
 * axle (front: wheels 0 / 1, rear: 2 / 3, middle: 4 / 5) from the wheels' car-frame heights ya, yb: the middle
 * axle is moved along its y by the mean height less its rest height (within +- 0x14ee68c) and turned Rz(-roll),
 * the others Rz(pitch of the mean height, -90 .. 20), Rx(-roll); roll from half the height difference (the front
 * axle's negated) through the tables (0x5071c0); then the spring halves aim at each other along their x */
static void ani3Pose(R3DINST *inst, const CARPHYS *c, int lod, ANI3 *t)
{
    float inv[16], sm;
    int i, k;
    if (lod == 2)
        return;
    instUpdate(inst, 4);
    memcpy(t->steer[0]->local, t->steerRest[0], sizeof(t->steerRest[0]));
    memcpy(t->steer[1]->local, t->steerRest[1], sizeof(t->steerRest[1]));
    mtxRotY(t->steer[0]->local, c->steer, MTX_PRE);
    mtxRotY(t->steer[1]->local, c->steer, MTX_PRE);
    sm = c->steer * 0.3f;                               /* [0x55450c] (the physics turns them by a third) */
    memcpy(t->wheel[4]->local, t->wheelRest[4], sizeof(t->wheelRest[4]));
    memcpy(t->wheel[5]->local, t->wheelRest[5], sizeof(t->wheelRest[5]));
    mtxRotY(t->wheel[4]->local, sm, MTX_PRE);
    mtxRotY(t->wheel[5]->local, sm, MTX_PRE);
    for (i = 0; i < c->nWheels && i < 6; i++) {
        if ((i == 0 || i == 1) && lod < 1)              /* LOD2: wheels 0 / 1 are the steering nodes */
            memcpy(t->wheel[i]->local, t->wheelRest[i], sizeof(t->wheelRest[i]));
        if (i == 2 || i == 3)
            memcpy(t->wheel[i]->local, t->wheelRest[i], sizeof(t->wheelRest[i]));
        mtxRotZ(t->wheel[i]->local, -(c->w[i].spin * 57.295776f), MTX_PRE);
    }
    mtxInverse(c->inst->matrix, inv);
    for (k = 0; k < 3; k++) {
        R3DOBJ *axle = t->axle[k];
        float ya = wheelY(c, inv, k * 2), yb = wheelY(c, inv, k * 2 + 1);
        float mean = (float)(((double)yb + ya) * 0.5f), diff = ya - yb;
        if (k == 2) {
            double tt = (double)mean - t->restHeight[2];
            float move = (float)tt, roll;
            memcpy(axle->local, t->axleRest[2], sizeof(t->axleRest[2]));
            if (tt > s_ani3Travel)
                move = s_ani3Travel;
            else if (move < -s_ani3Travel)
                move = -s_ani3Travel;
            mtxTranslate(axle->local, 0.0f, move, 0.0f, MTX_PRE);
            roll = (float)-poseAxleAngle(s_ani3Roll[2], diff * 0.5f);
            mtxRotZ(axle->local, roll, MTX_PRE);
        } else {
            float roll = (float)poseAxleAngle(s_ani3Roll[k], k == 0 ? diff * -0.5f : diff * 0.5f), pitch;
            double p = poseAxleAngle(s_ani3Pitch[k], mean);
            pitch = (float)p;
            if (p < -90.0f)
                pitch = -90.0f;
            else if (pitch > 20.0f)
                pitch = 20.0f;
            memcpy(axle->local, t->axleRest[k], sizeof(t->axleRest[k]));
            mtxRotZ(axle->local, pitch, MTX_PRE);
            mtxRotX(axle->local, -roll, MTX_PRE);
        }
    }
    if (lod > 0) {
        instMark(inst, 4);
        return;
    }
    instMark(inst, 4);
    instUpdate(inst, 4);
    for (k = 0; k < 6; k++)
        springPair(&t->spring[k], 0);
    springLog("Hummer", t->spring, 6, 0);
    instMark(inst, 4);
}

/* ---- all models ---- */

/* one model's node search in an instance (lod -1 the main model's table, 0 .. 2 a LOD's) */
static int findNodes(CARPOSE *p, R3DINST *inst, int lod)
{
    if (p->model == 0)
        return ani1FindNodes(inst, lod < 0 ? &p->ani1 : &p->ani1Lod[lod], lod);
    if (p->model == 1)
        return ani2FindNodes(inst, lod < 0 ? &p->ani2 : &p->ani2Lod[lod], lod);
    if (p->model == 2)
        return ani3FindNodes(inst, lod < 0 ? &p->ani3 : &p->ani3Lod[lod], lod);
    return 0;
}

/* @ 0x503e60 (after the upgrades)  the model's create-ani-proc: 0x504190 (Overkill), 0x5051e0 (Buggy), 0x506040
 * (Hummer): the main model's nodes (table + 0x5d44 / + 0xadd4 / + 0xca94), then LOD1 .. LOD3's in their instances
 * (+ 0xe718 ..). (Rebuild: without LOD instances only the main model's; a LOD instance that is missing is skipped,
 * the original has all three or fails the car's creation.) */
int carPoseCreate(CARPOSE *p, R3DINST *inst, R3DINST *const *lods, int model)
{
    static const char *const s_err[3] = {"CAR: _carCreateAniProc1 return FALSE", "_carCreateAniProc2 return FALSE",
                                         "_carCreateAniProc3 returns FALSE"};
    int i;
    memset(p, 0, sizeof(*p));
    p->model = model;
    p->inst = inst;
    if (!inst || !inst->root || model < 0 || model > 2)
        return 0;
    for (i = 0; lods && i < 3; i++)
        p->lodInst[i] = lods[i] && lods[i]->root ? lods[i] : NULL;
    if (!findNodes(p, inst, -1)) {
        logErr("%s", s_err[model]);
        return 0;
    }
    for (i = 0; i < 3; i++) {
        if (!p->lodInst[i])
            continue;
        instUpdate(p->lodInst[i], 4);   /* (the world matrices the search reads, as the instance left them) */
        if (!findNodes(p, p->lodInst[i], i)) {
            /* (the original fails the car here; the rebuild draws the main model in place of this LOD) */
            logErr("%s (LOD%i)", s_err[model], i + 1);
            p->lodInst[i] = NULL;
        }
    }
    p->ready = 1;
    return 1;
}

/* @ 0x504030  the rest state, at the start of the physics reset 0x4f2910: 0x504520 (Overkill) */
int carPoseInit(CARPOSE *p)
{
    if (!p->ready)
        return 0;
    instUpdate(p->inst, 4);         /* (the world matrices 0x5045e0 reads are current in the original) */
    if (p->model == 0 && !ani1SaveRest(&p->ani1, -1)) {
        logErr("CAR: _carInitAniProc1 return FALSE");
        p->ready = 0;
        return 0;
    }
    /* Rebuild only: the tables' last step leaves an arm / axle turned by 89.9 degrees until the first pose; the
     * rebuild's physics setup reads the WHEEL_* nodes' positions after this (the original took them at the creation,
     * table + 0), so the nodes are put back to rest here. */
    if (p->model == 1) {            /* 0x505540 -> 0x505600 */
        int k;
        ani2SaveRest(p->inst, &p->ani2, -1);
        for (k = 0; k < 4; k++)
            memcpy(p->ani2.arm[k][0].node->local, p->ani2.arm[k][0].rest, sizeof(p->ani2.arm[k][0].rest));
    } else if (p->model == 2) {     /* 0x5063f0 -> 0x5064d0 */
        int k;
        ani3SaveRest(p->inst, &p->ani3, -1);
        for (k = 0; k < 3; k++)
            memcpy(p->ani3.axle[k]->local, p->ani3.axleRest[k], sizeof(p->ani3.axleRest[k]));
    }
    instMark(p->inst, 4);
    instUpdate(p->inst, 4);
    {   /* then LOD1 .. LOD3's tables (lod 0 .. 2): 0x504520 the table only, 0x505540 with the main instance (its
         * tables are made once, on the first main model), 0x5063f0 with the LOD instance */
        int i;
        for (i = 0; i < 3; i++) {
            R3DINST *li = p->lodInst[i];
            if (!li)
                continue;
            instUpdate(li, 4);      /* (the LOD's world matrices as the instance left them) */
            if (p->model == 0)
                ani1SaveRest(&p->ani1Lod[i], i);
            else if (p->model == 1)
                ani2SaveRest(p->inst, &p->ani2Lod[i], i);
            else if (p->model == 2)
                ani3SaveRest(li, &p->ani3Lod[i], i);
        }
    }
    p->ready = 2;
    return 1;
}

/* @ 0x50bf50  the wheels' width of a tyre upgrade */
static float tyreWidth(int tyre)
{
    return tyre >= 0 && tyre < 4 ? s_tyreWidth[tyre] : 100.0f;
}

/* @ 0x504070  the pose of the model drawn for a view (lod -1 the main model, 0 .. 2 the LOD models: 0x5048f0 /
 * 0x505850 / 0x5069b0 pick the instance car data + 0xe718 + lod * 4 and its table), then the wheels' local z
 * scaled by the tyres' width (0x50bf70; not for LOD3). The Overkill's axle pitch is measured from the main table's
 * first attach point (car data + 0x5d48) for every LOD. */
void carPoseApply(CARPOSE *p, const CARPHYS *c, int lod)
{
    R3DOBJ **wheels = NULL;
    R3DINST *inst;
    int i;
    if (p->ready != 2 || !c || !c->inst || lod < -1 || lod > 2)
        return;
    inst = lod < 0 ? p->inst : p->lodInst[lod];
    if (!inst)
        return;
    if (p->model == 0) {
        ANI1 *t = lod < 0 ? &p->ani1 : &p->ani1Lod[lod];
        ani1Pose(inst, c, lod, t, p->ani1.attach[0][1]);              /* 0x5048f0 (-> 0x5051c0 for an AI's car) */
        wheels = t->wheel;
    } else if (p->model == 1) {
        ANI2 *t = lod < 0 ? &p->ani2 : &p->ani2Lod[lod];
        ani2Pose(inst, c, lod, t);                                      /* 0x505850 (-> 0x506020) */
        wheels = t->wheel;
    } else if (p->model == 2) {
        ANI3 *t = lod < 0 ? &p->ani3 : &p->ani3Lod[lod];
        ani3Pose(inst, c, lod, t);                                      /* 0x5069b0 (-> 0x507280) */
        wheels = t->wheel;
    }
    if (lod == 2 || !wheels)
        return;
    for (i = 0; i < c->nWheels; i++)
        if (!wheels[i])
            return;
    for (i = 0; i < c->nWheels; i++)                    /* 0x50bf70 */
        mtxScale(wheels[i]->local, 1.0f, 1.0f, tyreWidth(c->tyres), MTX_PRE);
}
