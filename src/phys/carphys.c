/* The car's physics (FINDINGS F-P01 .. F-P06):
 *  - reset 0x4f2910 (parts): the wheels (0x4f1eb0 radii, 0x4f1aa0 springs, attach points from the model's WHEEL_*
 *    nodes 0x504270 shifted by the Springs dx / touchPoint / dz), mass 1 with the box inertia of the car's tree
 *    (0x4f23e0), the body from the matrix with the centre of mass offset (0x474f70), then 100 settling steps;
 *  - the step 0x4f5fc0: the resting check (0x4f5b10 / 0x4f6780), then up to 3 passes of: the momentum limits
 *    (0x4f58e0), the wheels' contacts (0x4f03a0), a safe Euler step (0x4f5cd0 with the derivative 0x4f5570), the body
 *    spheres and the suspension (0x4fb4b0), and on a collision the time of impact (0x4f03e0), one friction impulse
 *    (0x4f06d0) and the contact impulses (0x4f08c0); afterwards the lift of a stuck car and, after 5 stuck
 *    steps, its reset (0x508ca0, see carReset);
 *  - the forces 0x4f0a80: gravity, the air and bearing resistance (0x4edae0), the springs' force along the contact
 *    normals (0x4f1170), their torque as a couple on the car's x / z axes (0x4f0d50, 0x4749d0), and the tyres
 *    (0x4edc30): up to two friction rows at the wheels solved together (0x4ee3f0, 0x4ed810, 0x476c50, 0x408c20),
 *    with the drive (0x4ee750), the deep sand / water drag (0x4ef010) and the brakes;
 *  - the roll-over recovery 0x5091f0 at the start of the step: a slow car on its side or roof with Left / Right held
 *    is turned about its z axis by Settings\XXX momentFloorBackABS (0x509320 / 0x509430, derivative 0x5095d0);
 *  - the settling of 0x4f2910 runs with the frozen flag (+0xa4: no drag and tyres, force x / z and torque y zeroed,
 *    the suspension's fast extension), from the path start state lifted by 0.3 when the car has one.
 *  - the water records (0x5317c0 / 0x531f60 / 0x531c80: carPhysWaterCreate / Update / Rec) behind the water branch
 *    of 0x4ef010; interim: the water's height is water.c's stand-in ray (waterLevel) and only a player's car has
 *    them filled, as in the original.
 * The reset 0x508cc0 / 0x508d50 (carPlaceAtCheckpoint): the start state before the first checkpoint, else the
 * last passed checkpoint (racelogic.c's table); the rest of 0x508cc0 (camera snap 0x500910, sound A_CP, an AI
 * car's 0x4fdb40 / 0x4fdb00, the racer's flag 0x4e9fd0) is racers.c's afterReset. The contact log 0x4f68a0 keeps
 * only what the sounds read (hitLogAdd). The booster's sound is carsnd.c's (0x50a790), an AI car's booster
 * followPath's (0x5039f0 -> 0x4f3970). (0x4f3450 is a debug recorder of the step lengths, not an effect.)
 *  - the crash measure (+0x5c84 ..; started by 0x533620, racers.c collCrashMeasure): summed in the passes of
 *    0x4f5fc0, judged at its end (carPhysCrashGrade) for player 0's car ("Hit!" / "Great hit!").
 *  - the jump 0x4f3cf0 (carPhysJump) and the put-back of a car on its side 0x508770; the Reset action of 0x4f6c90
 *    (carPhysResetKey -> 0x4f6c60); the booster 0x4f3970 (carPhysBoost, src\phys\carboost.c) with the engine's
 *    boost terms; the Hummer's six wheels (0x4f1eb0 / 0x4f1aa0; the tyres and the drive use wheels 0 .. 3 only, as
 *    0x4edc30 / 0x4ee3f0 / 0x4ee750 do).
 *  - the wheels' spin 0x4ef3f0 (carPhysWheelSpin; F-V02): once a frame after the steps, for the drawn wheels.
 *  - a car against a car: the contacts and impulses with a second body are src\phys\carcoll.c (0x4f08c0 & co.), the
 *    pairing src\game\collreg.c (0x5335a0) and the response src\game\racers.c (0x533b00); here the sphere getter
 *    0x4efb50 (carPhysSpheres) and the mass from the tree's box 0x4f23e0 (carPhysRemass).
 * Interim (AI cars): carPhysSetup + carPhysLoadState give an AI car the wheels, the mass and the path state (0x4f5400)
 * that the wheel spin and the poses read; the reset 0x4f2910's settling is not run for it (its start state is the
 * path's first, carPhysSaveStart); its step 0x4f5fc0 runs while it is off its path (racers.c).
 * Rebuild only: the RCCARSRE_PHYSLOG pass log (carPhysLogOpen; off without the environment variable). */
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "snow.h"
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collide.h"
#include "splfile.h"
#include "carset.h"
#include "carphys.h"
#include "carcoll.h"
#include "airtrick.h"                 /* (modern air tricks, API 1.25) */
#include "geom.h"
#include "gmview.h"
#include "racelogic.h"
#include "water.h"
#include "collreg.h"
#include "racers.h"
#include "gminput.h"                    /* carCtrlValue 0x4f3220 (src\phys\carctrl.c) */
#include "gamepad.h"                    /* (modern) padContact: the pad's rumble */
#include "devmode.h"                    /* (modern) the developer mode's noclip */
#include "luamode.h"                    /* (modern) game modes: the respawn on the AI paths */
#include "mem.h"                        /* (modern) carPhysChangeModel's scratch record */
#include "weather.h"                    /* (modern) the Quick race's weather: the grip */
#include "modern.h"                     /* (modern) BoostNeedsThrottle */
#include "plants.h"                     /* (modern) the drag of a converted PS2 level's grass */

void quatMul(const float *a, const float *b, float *out);       /* 0x4079f0 */
double rangeWrap(float x, float lo, float hi);                  /* 0x40c6d0 (src\math\scalar.c) */
void mtxSetRotY(float *m, float deg);                           /* 0x40cc60 (src\math\vec.c) */
void quatNormalize(float *q);                                   /* 0x4078d0 */
void mtxTranslate(float *m, float x, float y, float z, int mode);   /* 0x40c880 */
int surfFromTexBits(uint32_t bits);                             /* 0x5351d0 (src\render\surface.c) */

#define MAXF 64                     /* the force list (0x4f0a80 keeps 50) */
#define MAXC 50                     /* the contacts of a query */

static const float s_up[3] = {0.0f, 1.0f, 0.0f};    /* 0x55e9a0 */

/* the PHYSLOG diagnostic (rebuild only): the tyre rows of the last force evaluation of the logged car */
typedef struct PHYSDIAG {
    int nRows;
    int wheel[2];
    float bRaw[2], b[2], x[2];      /* the right-hand side before / after its clamps, the solved force */
    int clamp[2];                   /* bit 0 the rhs clamp (+-5 / 10 grip), bit 1 the sliding term's (+-10 grip) */
    float normal[2][3];
} PHYSDIAG;

static PHYSDIAG s_diag;
static FILE *s_physLog;
static DWORD s_physLogFlush;
static unsigned s_physLogStep;
static double s_physLogTime;
static void physLogLine(CARPHYS *c, int kind, int pass, float dtStep, float dtPass, int nC, const CARCONTACT *pw,
                        int collided, int nHit, const CARCONTACT *first);

static R3DOBJ *findNode(R3DOBJ *o, const char *name)
{
    R3DOBJ *c, *r;
    if (!o)
        return NULL;
    if (!_stricmp(o->name, name))
        return o;
    if ((c = o->child) != NULL) {
        R3DOBJ *first = c;
        do {
            if ((r = findNode(c, name)) != NULL)
                return r;
            c = c->next;
        } while (c && c != first);
    }
    return NULL;
}

static float dot3(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static float len3(const float *a)
{
    return sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
}

/* the normalisation of 0x40f5c0's kind: untouched below 1e-6 or when already of length 1 */
static float norm3(float *a)
{
    float l = len3(a);
    if (l >= 1e-6f && fabsf(l - 1.0f) >= 1e-6f) {
        float k = 1.0f / l;
        a[0] *= k, a[1] *= k, a[2] *= k;
    }
    return l;
}

/* @ 0x410130  the angle between two vectors in degrees */
static float angleDeg(const float *a, const float *b)
{
    float l = len3(a) * len3(b), c;
    if (l < 1e-12f)
        return 0.0f;
    c = dot3(a, b) / l;
    c = c > 1.0f ? 1.0f : c < -1.0f ? -1.0f : c;
    return (float)(acos(c) * 57.295776);
}

static void xform(const float *m, const float *p, float *out)
{
    out[0] = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
    out[1] = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
    out[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
}

/* @ 0x49d8d0  cur moved towards target by at most rate * dt */
static float approach(float cur, float target, float rate, float dt)
{
    double d = (double)rate * dt;
    if (fabs((double)cur - target) < d)
        return target;
    return (float)(cur < target ? d + cur : cur - d);
}

/* @ 0x4f6850  the car's matrix from the body: the centre of mass less (0, cm, 0) */
void carPhysMatrix(const CARPHYS *c, float *m)
{
    float off[3] = {0.0f, c->cm, 0.0f};
    rbGetMatrix(&c->rb, m, off);
}

/* @ 0x4ef7f0 (centre part)  the wheel's centre in the world: attach - s along y */
static void wheelCentre(const CARPHYS *c, const float *m, int i, float *out)
{
    const CARWHEEL *w = &c->w[i];
    float p[3] = {w->attach[0], w->attach[1] - w->s, w->attach[2]};
    xform(m, p, out);
}

/* ---- the state (0x4f52f0 / 0x4f5400) ---- */

static void stateSave(const CARPHYS *c, CARSTATE *st)
{
    int i;
    st->rb = c->rb;
    for (i = 0; i < 6; i++)
        st->s[i] = c->w[i].s, st->ds[i] = c->w[i].ds, st->s2[i] = c->w[i].s2;
    st->steer = c->steer;
}

static void stateLoad(CARPHYS *c, const CARSTATE *st)
{
    int i;
    c->rb = st->rb;
    quatNormalize(c->rb.quat);
    for (i = 0; i < 6; i++)
        c->w[i].s = st->s[i], c->w[i].ds = st->ds[i], c->w[i].s2 = st->s2[i];
    c->steer = st->steer;
    rbIntegrateMomentum(&c->rb, 0.0f);          /* the velocities and the world inertia (0x474e00 / 0x474910) */
}

/* @ 0x4ef7f0 (the centre; 0x4ef7c0 withS2 = 0, 0x4efb20 withS2 = 1)  the wheel's centre in the world through the
 * instance's matrix (obj + 0xf8): the attach point less s (and s2) on y, the front wheels' x +- CDT [0x0f] */
void carPhysWheelCentre(const CARPHYS *c, int i, int withS2, float *out)
{
    const CARWHEEL *w = &c->w[i];
    float p[3] = {w->attach[0], w->attach[1] - w->s, w->attach[2]};
    if (withS2)
        p[1] -= w->s2;
    if (i == 0)
        p[0] += carCdt(carPhysProfile(c))->unk3c[0];
    else if (i == 1)
        p[0] -= carCdt(carPhysProfile(c))->unk3c[0];
    xform(c->inst->matrix, p, out);
}

/* @ 0x4ef7f0 (the direction)  the wheel's rolling direction in the world: the z axis (0x55e9b0) turned by the
 * wheel's steering about y (the front wheels steer, the Hummer's middle wheels steer / 3) and by the car */
static void wheelDir(const CARPHYS *c, int i, float *out)
{
    static const float z[3] = {0.0f, 0.0f, 1.0f};      /* 0x55e9b0 */
    const float *m = c->inst->matrix;
    float steer = 0.0f, r[16], d[3];
    int j;
    if (i == 0 || i == 1)
        steer = c->steer;
    if (c->model == 2 && (i == 4 || i == 5))
        steer = c->steer * 0.33333334f;
    mtxSetRotY(r, steer);
    for (j = 0; j < 3; j++)
        d[j] = r[j] * z[0] + r[4 + j] * z[1] + r[8 + j] * z[2];
    for (j = 0; j < 3; j++)
        out[j] = m[j] * d[0] + m[4 + j] * d[1] + m[8 + j] * d[2];
}

/* @ 0x4efb20 (its 5th and 6th outputs; 0x4ef7f0's 0x4ef94a .. 0x4efb09)  a wheel's rolling direction (wheelDir)
 * and its axle in the world: the z axis turned about y by the wheel's steering + 90 degrees for the wheels 0 and
 * 2, - 90 for the others, then by the car */
void carPhysWheelDirAxis(const CARPHYS *c, int i, float *dir, float *axis)
{
    static const float z[3] = {0.0f, 0.0f, 1.0f};      /* 0x55e9b0 */
    const float *m = c->inst->matrix;
    float steer = 0.0f, r[16], d[3];
    int j;
    if (dir)
        wheelDir(c, i, dir);
    if (!axis)
        return;
    if (i == 0 || i == 1)
        steer = c->steer;
    if (c->model == 2 && (i == 4 || i == 5))
        steer = c->steer * 0.33333334f;
    steer = i == 0 || i == 2 ? steer + 90.0f : steer - 90.0f;
    mtxSetRotY(r, steer);
    for (j = 0; j < 3; j++)
        d[j] = z[0] * r[j] + z[1] * r[4 + j] + z[2] * r[8 + j];
    for (j = 0; j < 3; j++)
        axis[j] = m[j] * d[0] + d[1] * m[4 + j] + d[2] * m[8 + j];
}

enum { CT_WHEELS, CT_BODY, CT_ALL };

static int contactQuery(const CARPHYS *c, float extra, int which, int all, CARCONTACT *out, int max, int *count,
                        CARCONTACT *perWheel);

/* @ 0x4ef3f0  the wheels' spin, once a frame after the steps (0x4f7010, only while the race runs). Per wheel: the
 * rolling rate goes to (the body's velocity at the wheel's lowest point . the wheel's direction) / radius at
 * 200 rad/s^2 (5 when no wheel touches; a player's wheel without a contact rolls towards 0); the spin-out rate goes
 * to +- Tires SpeedAngMaxREL at 70 rad/s^2 while Forw / Back is held over 0.3 (else to 0 at 35), faded out between
 * 0 and 4 m/s of the car's speed while a wheel touches; braking zeroes both; the angle is wrapped to +- 2 pi.
 * A car that is not the player's (mode != 0) makes no contact query: every wheel counts as rolling. */
void carPhysWheelSpin(CARPHYS *c, float dt)
{
    CARCONTACT pw[6], ct[MAXC];
    float up[3];
    int any = 1, i, n = 0;
    if (!c->inst)
        return;
    if (c->mode == 0)
        any = contactQuery(c, 0.006f, CT_WHEELS, 0, ct, MAXC, &n, pw);     /* 0x4f03a0 */
    else
        memset(pw, 0, sizeof(pw));
    up[0] = c->inst->matrix[4], up[1] = c->inst->matrix[5], up[2] = c->inst->matrix[6];    /* 0x40cbd0 */
    for (i = 0; i < c->nWheels; i++) {
        CARWHEEL *w = &c->w[i];
        float centre[3], dir[3], p[3], v[3], rate, t, r = w->radius;
        carPhysWheelCentre(c, i, 0, centre);                    /* 0x4ef7c0 */
        wheelDir(c, i, dir);
        p[0] = up[0] * -r + centre[0];
        p[1] = up[1] * -r + centre[1];
        p[2] = up[2] * -r + centre[2];
        rbPointVelocity(&c->rb, p, v);                          /* 0x474ed0 */
        if (c->mode == 0 && !pw[i].valid)
            v[0] = v[1] = v[2] = 0.0f;                          /* 0x70c998 */
        w->rollTarget = (dir[2] * v[2] + dir[1] * v[1] + dir[0] * v[0]) / w->radius;
        rate = any ? 200.0f : 5.0f;
        w->roll = c->brake ? 0.0f : approach(w->roll, w->rollTarget, rate, dt);
        if ((c->ctrl[CTRL_FORW].flags & 1) && c->ctrl[CTRL_FORW].value > 0.3f) {
            t = carTyres(carPhysProfile(c))->speedAngMaxRel;
            rate = 70.0f;
        } else if ((c->ctrl[CTRL_BACK].flags & 1) && c->ctrl[CTRL_BACK].value > 0.3f) {
            t = -carTyres(carPhysProfile(c))->speedAngMaxRel;
            rate = 70.0f;
        } else {
            t = 0.0f;
            rate = 35.0f;
        }
        if (any) {
            float sp = len3(c->rb.vel), top = snowSpinSpeed(c, i);     /* car data + 0x58e0; (modern Snow: the
                                                                         * wheels spin up to a higher speed) */
            t *= sp < 0.0f ? 1.0f : sp > top ? 0.0f : 1.0f - sp / top;
        }
        w->slip = c->brake ? 0.0f : approach(w->slip, t, rate, dt);
        w->spin = (w->slip + w->roll) * dt + w->spin;
        w->spin = (float)rangeWrap(w->spin, -6.2831855f, 6.2831855f);  /* 0xc0c90fdb / 0x40c90fdb */
    }
}

/* ---- the collision spheres and the contacts ---- */

/* @ 0x4efb50  the car's collision spheres: the wheels (0x4ef7f0), then the body's three spheres, each also moved
 * by +- shiftRoofBase on x (CDT [0x2b]); centres in the world, radii */
static int collPoints(const CARPHYS *c, const float *m, float (*p)[4])
{
    const CARCDT *cd = carCdt(carPhysProfile(c));
    int n = 0, i, pass;
    for (i = 0; i < c->nWheels; i++, n++) {
        wheelCentre(c, m, i, p[n]);
        p[n][3] = c->w[i].radius;
    }
    for (pass = 0; pass < 3; pass++)
        for (i = 0; i < 3; i++, n++) {
            float l[3] = {cd->bodyPos[i][0], cd->bodyPos[i][1], cd->bodyPos[i][2]};
            if (pass == 0 && c->model == 1)             /* the Buggy: + CdtDeltaZ_CENTRAL .. 3 ([0x20 + 3 i]) */
                l[2] += i == 0 ? cd->centralZ[0] : i == 1 ? cd->unk8c[0] : cd->unk8c[3];
            if (pass == 1)
                l[0] += cd->roofLeft;
            else if (pass == 2)
                l[0] -= cd->roofLeft;
            xform(m, l, p[n]);
            p[n][3] = cd->bodyRad[i];
        }
    return n;
}

/* @ 0x4efb50  the car's collision spheres in the world {x, y, z, r} (at most 6 + 9); the count */
int carPhysSpheres(const CARPHYS *c, float (*p)[4])
{
    float m[16];
    carPhysMatrix(c, m);            /* (the original: the instance's matrix, obj + 0xf8) */
    return collPoints(c, m, p);
}

/* @ 0x4eff30  1 when a body sphere (not a wheel) touches the level within `extra` */
int carPhysBodyTouch(const CARPHYS *c, float extra)
{
    CARCONTACT ct[MAXC];
    int n;
    return contactQuery(c, extra, CT_BODY, 0, ct, MAXC, &n, NULL);
}

/* @ 0x4eff70  the spheres of `which` against the level: the contacts, at most max; with perWheel the wheels'
 * contacts also by wheel (6 slots, cleared first). all = 0 (0x4eff30 / 0x4f03a0): query flags 4, radius r + extra,
 * the nearest face only. all = 1 (0x4f0360): flags 0x404, radius r, extra and the merge distance r * 0.2 as the
 * query's own fields, max 5: up to 6 records a sphere (the hit buffer holds 20). The contact's body point lies the
 * query's radius from the centre (r + extra, or r with all). */
static int contactQuery(const CARPHYS *c, float extra, int which, int all, CARCONTACT *out, int max, int *count,
                        CARCONTACT *perWheel)
{
    float m[16], p[20][4];
    int n, i, k = 0, any = 0;
    if (perWheel)
        memset(perWheel, 0, 6 * sizeof(*perWheel));
    carPhysMatrix(c, m);
    n = collPoints(c, m, p);
    for (i = 0; i < n; i++) {
        COLLHIT h[20];
        int nh, j;
        if (which == CT_WHEELS && i >= c->nWheels)
            continue;
        if (which == CT_BODY && i < c->nWheels)
            continue;
        if (all)
            nh = collSphere(g_scene, p[i], p[i][3], COLLQ_NO_INST | COLLQ_ALL, extra, p[i][3] * 0.2f, 5, h);
        else
            nh = collSphere(g_scene, p[i], p[i][3] + extra, COLLQ_NO_INST, 0.0f, 0.0f, 5, h);
        if (nh > 0)
            any = 1;
        for (j = 0; j < nh; j++) {
            CARCONTACT *ct = &out[k];
            float d[3], l, r = all ? p[i][3] : p[i][3] + extra;
            const float *nrm = d;
            memset(ct, 0, sizeof(*ct));
            ct->bodyA = (RBODY *)&c->rb;
            ct->hitObj = h[j].obj;
            ct->hitFace = h[j].face;
            ct->valid = 1;
            ct->wheel = i < c->nWheels;
            memcpy(ct->hit, h[j].point, 12);
            d[0] = p[i][0] - h[j].point[0], d[1] = p[i][1] - h[j].point[1], d[2] = p[i][2] - h[j].point[2];
            l = len3(d);
            if (l < 1e-6f)
                nrm = s_up;                 /* (the body point below still uses the raw difference) */
            else
                norm3(d);
            memcpy(ct->normal, nrm, 12);
            ct->point[0] = -r * d[0] + p[i][0];
            ct->point[1] = -r * d[1] + p[i][1];
            ct->point[2] = -r * d[2] + p[i][2];
            if (perWheel && i < c->nWheels)
                perWheel[i] = *ct;
            if (++k == max) {
                if (count)
                    *count = k;
                return any;
            }
        }
    }
    if (count)
        *count = k;
    return any;
}

/* ---- the suspension (0x4fb4b0) ---- */

/* @ 0x4fba20  the wheel sphere against the level: the nearest contact */
static int wheelContact(const CARPHYS *c, const float *m, int i, COLLHIT *h)
{
    float p[3];
    wheelCentre(c, m, i, p);
    return collSphere(g_scene, p, c->w[i].radius, COLLQ_NO_INST, 0.0f, 0.0f, 1, h);
}

/* @ 0x4fbb50  the wheel pushed out of the level along the car's up axis (at most `limit`, 5 tries); 1 clear */
static int wheelPushOut(CARPHYS *c, const float *m, int i, float limit)
{
    CARWHEEL *w = &c->w[i];
    float s0 = w->s, moved = 0.0f, up[3] = {m[4], m[5], m[6]};
    int n;
    if (w->radius - 1e-6f < limit)
        return 0;
    for (n = 0; n < 5; n++) {
        COLLHIT h;
        float centre[3], o[3], hit[3], t, dx, dy, dz, a, b, cc, disc, l;
        if (!wheelContact(c, m, i, &h))
            break;
        if (w->s < w->lenMin + 0.0001f) {
            w->s = s0;
            return 0;
        }
        wheelCentre(c, m, i, centre);
        /* 0x408f50: a ray from the contact point lowered by 3 r along up, upwards, into the wheel sphere */
        o[0] = up[0] * -3.0f * w->radius + h.point[0];
        o[1] = up[1] * -3.0f * w->radius + h.point[1];
        o[2] = up[2] * -3.0f * w->radius + h.point[2];
        dx = o[0] - centre[0], dy = o[1] - centre[1], dz = o[2] - centre[2];
        a = dot3(up, up);
        b = dx * up[0] + dy * up[1] + dz * up[2];
        cc = dx * dx + dy * dy + dz * dz - w->radius * w->radius;
        disc = b * b - cc * a;
        if (a < 1e-12f || disc < 0.0f) {
            w->s = s0;
            return 0;
        }
        t = (-b - sqrtf(disc)) / a;
        if (t < 0.0f)
            t = (sqrtf(disc) - b) / a;
        hit[0] = o[0] + up[0] * t, hit[1] = o[1] + up[1] * t, hit[2] = o[2] + up[2] * t;
        l = sqrtf((h.point[0] - hit[0]) * (h.point[0] - hit[0]) + (h.point[1] - hit[1]) * (h.point[1] - hit[1]) +
                  (h.point[2] - hit[2]) * (h.point[2] - hit[2]));
        moved += l;
        if (limit < moved) {
            w->s = s0;
            return 0;
        }
        w->s = s0 - moved - w->radius * 0.01f;
        if (w->s < w->lenMin)
            w->s = w->lenMin;
    }
    if (n == 5) {
        w->s = s0;
        return 0;
    }
    return 1;
}

/* @ 0x4fbdc0  the wheel extended by step (at most r * 0.99, not over lenMax), kept only if it stays clear */
static void wheelExtend(CARPHYS *c, const float *m, int i, float step)
{
    CARWHEEL *w = &c->w[i];
    float s0 = w->s, lim = w->radius * 0.99f;
    if (w->radius < step)
        step = w->radius * 0.99f;
    w->s += step < lim ? step : lim;
    if (w->s > w->lenMax)
        w->s = w->lenMax;
    if (wheelPushOut(c, m, i, lim)) {
        if (w->s < s0)
            w->s = s0;
    } else
        w->s = s0;
}

/* @ 0x4fbee0  something over the wheel: a ray 1.5 r up from its centre (0x455890), else a sphere of 1.5 r at
 * the ray's end */
static int wheelAbove(const float *centre, float r)
{
    COLLHIT h;
    float R = r * 1.5f, p[3];
    p[0] = s_up[0] * R + centre[0], p[1] = s_up[1] * R + centre[1], p[2] = s_up[2] * R + centre[2];
    if (collRay(g_scene, centre, s_up, R, COLLQ_NO_INST, NULL))
        return 1;
    return collSphere(g_scene, p, R, COLLQ_NO_INST, 0.0f, 0.0f, 0, &h) != 0;
}

/* @ 0x4fb4b0  every wheel: pushed out of the level, or extended towards its rest; then the wheel's centre must
 * not have crossed a face on its way (0x4557e0 at 0x4fb94f: old centre -> new centre). 1 when a wheel could not
 * move: its s is restored, the later wheels are left alone and every ds is 0. */
static int suspension(CARPHYS *c, float dt, int afterImpact, int *above)
{
    float m[16], old[6], speed = len3(c->rb.vel), fast = 0.0f;
    int i, stop = 0, haveFast = 0;
    carPhysMatrix(c, m);
    for (i = 0; i < c->nWheels; i++)
        old[i] = c->w[i].s;
    c->above = 0;
    for (i = 0; i < c->nWheels && !c->above; i++) {
        float p[3];
        wheelCentre(c, m, i, p);
        c->above = wheelAbove(p, c->w[i].radius);
    }
    if (above)
        *above = c->above != 0;
    for (i = 0; i < c->nWheels; i++) {
        CARWHEEL *w = &c->w[i];
        COLLHIT h;
        float rest = w->length - w->kPos * 0.95f, s0 = w->s, lim = w->radius * 0.95f, step, goal, c0[3], c1[3];
        wheelCentre(c, m, i, c0);
        if (lim < 0.0f)
            lim = 0.0f;
        if (wheelContact(c, m, i, &h)) {
            if (!c->above) {
                if (wheelPushOut(c, m, i, lim))
                    goto moved;
            } else {
                float lim2 = lim < w->radius * 0.99f ? lim : w->radius * 0.99f;
                w->s = approach(w->s, rest, lim2, dt);
                if (!wheelContact(c, m, i, &h)) {
                    if (speed < 1.388889f)
                        c->time = 0.0f;
                    goto moved;
                }
                w->s = s0;
            }
            stop = 1;
            break;
        }
        step = dt * w->radius;
        if ((!afterImpact && !c->above) || speed >= 1.388889f) {
            float t = c->time;
            fast = step * 10.0f;                /* [esp + 0x2c] */
            haveFast = 1;
            goal = w->length;
            if (t >= 0.0f) {
                step = fast;
                if (t <= 0.5f) {
                    float d = (fast - dt * w->radius) * t;
                    step = d + d + dt * w->radius;
                }
            }
        } else {
            c->time = 0.0f;
            goal = rest;
        }
        /* frozen (+0xa4, the settling): the fast step. The original reads its stack slot also when this call has
         * not set it (a slow car after an impact or under something): then the slot holds an older value.
         * Interim: in that case the step computed above is kept. */
        if (c->frozen && haveFast)
            step = fast;
        if (step < 0.0f)
            step = 0.0f;
        else if (step > w->radius * 0.99f)
            step = w->radius * 0.99f;
        if (w->s < goal)
            wheelExtend(c, m, i, step);
        if (goal < w->s) {
            float prev = w->s;
            w->s = approach(w->s, goal, step, 1.0f);
            if (wheelContact(c, m, i, &h))
                w->s = prev;
        }
    moved:                              /* 0x4fb923 */
        wheelCentre(c, m, i, c1);
        if (collSegment(g_scene, c0, c1, COLLQ_NO_INST, NULL)) {
            w->s = s0;
            stop = 1;
            break;
        }
    }
    for (i = 0; i < c->nWheels; i++)
        c->w[i].ds = stop ? 0.0f : c->w[i].s - old[i];
    return stop;
}

/* ---- the forces (0x4f0a80) ---- */

/* @ 0x4f10f0  the spring's force: -(s + s2 - length) k, less the damper kSpeed * ds / dt (limited) */
static float springForce(const CARWHEEL *w, float dt)
{
    double damp = dt <= 0.001f ? 0.0 : (double)w->ds * w->kSpeed / dt;
    float spring = -(((w->s2 + w->s) - w->length) * w->k), lim = fabsf(spring) * 2e6f;
    if (fabs(damp) < lim)
        return (float)(-damp + spring);
    return damp > 0.0 ? spring - lim : lim + spring;
}

/* @ 0x4f0ee0  the springs of the touching wheels at their attach points, along the car's up axis (alongNormal: only
 * the part along the contact's normal) */
static void springs(const CARPHYS *c, float dt, int alongNormal, int nC, const CARCONTACT *pw, float (*pts)[3],
                    float (*f)[3], int *n)
{
    float m[16], up[3];
    int i;
    if (!c->onGround || nC <= 0)
        return;
    carPhysMatrix(c, m);
    up[0] = m[4], up[1] = m[5], up[2] = m[6];
    for (i = 0; i < c->nWheels; i++) {
        const CARWHEEL *w = &c->w[i];
        float fs;
        if (!pw[i].valid || !(w->s2 + w->s <= w->length))
            continue;
        fs = springForce(w, dt);
        xform(m, w->attach, pts[*n]);
        f[*n][0] = up[0] * fs, f[*n][1] = up[1] * fs, f[*n][2] = up[2] * fs;
        if (alongNormal) {
            float k = dot3(pw[i].normal, f[*n]);
            f[*n][0] = k * pw[i].normal[0], f[*n][1] = k * pw[i].normal[1], f[*n][2] = k * pw[i].normal[2];
        }
        (*n)++;
    }
}

/* @ 0x4f1170  the springs' summed force (along the normals) */
static void springSum(CARPHYS *c, float dt, int nC, const CARCONTACT *pw, float *out)
{
    float pts[6][3], f[6][3];
    int n = 0;
    springs(c, dt, 1, nC, pw, pts, f, &n);
    rbSumForces(&c->rb, &pts[0][0], n, &f[0][0]);
    memcpy(out, c->rb.force, 12);
}

/* @ 0x4f0d50  the springs' torque, kept on the car's x and z axes (Springs coeffMomentOX / OZ) */
static void springTorque(CARPHYS *c, float dt, int nC, const CARCONTACT *pw, float *out)
{
    const CARSPRINGS *sp = carSprings(carPhysProfile(c));
    float pts[6][3], f[6][3], m[16], *x = &m[0], *z = &m[8], a, b;
    int n = 0;
    springs(c, dt, 0, nC, pw, pts, f, &n);
    rbSumForces(&c->rb, &pts[0][0], n, &f[0][0]);
    memcpy(out, c->rb.torque, 12);
    carPhysMatrix(c, m);
    a = dot3(x, out) * sp->coeffMomentOX;
    b = dot3(z, out) * sp->coeffMomentOZ;
    out[0] = z[0] * b + a * x[0];
    out[1] = z[1] * b + x[1] * a;
    out[2] = x[2] * a + z[2] * b;
}

/* @ 0x4749d0  the torque as two opposite forces at pos +- a unit vector across it */
static void couple(const RBODY *rb, const float *torque, float (*f)[3], float (*p)[3])
{
    static const float ex[3] = {1.0f, 0.0f, 0.0f};
    float t[3] = {torque[0], torque[1], torque[2]}, ref[3], d[3], a, k, c3[3];
    float l = len3(t);
    if (l < 1e-6f) {
        memset(f, 0, 24);
        memcpy(p[0], rb->pos, 12);
        memcpy(p[1], rb->pos, 12);
        return;
    }
    norm3(t);
    a = angleDeg(ex, t);
    if (a > 45.0f && a < 135.0f)
        memcpy(ref, ex, 12);
    else
        memcpy(ref, s_up, 12);
    k = dot3(ref, t);
    d[0] = ref[0] - t[0] * k, d[1] = ref[1] - t[1] * k, d[2] = ref[2] - t[2] * k;
    norm3(d);
    p[0][0] = d[0] + rb->pos[0], p[0][1] = d[1] + rb->pos[1], p[0][2] = d[2] + rb->pos[2];
    p[1][0] = rb->pos[0] - d[0], p[1][1] = rb->pos[1] - d[1], p[1][2] = rb->pos[2] - d[2];
    c3[0] = d[2] * t[1] - d[1] * t[2];
    c3[1] = t[2] * d[0] - d[2] * t[0];
    c3[2] = d[1] * t[0] - t[1] * d[0];
    k = len3(torque) * 0.5f;
    f[0][0] = k * c3[0], f[0][1] = c3[1] * k, f[0][2] = c3[2] * k;
    k = len3(torque) * -0.5f;
    f[1][0] = k * c3[0], f[1][1] = c3[1] * k, f[1][2] = c3[2] * k;
}

/* @ 0x4edae0  the bearings' and the air's resistance against the velocity; its size */
static float drag(const CARPHYS *c, float *out)
{
    const CARRESIST *r = carResist(carPhysProfile(c));
    float v[3] = {c->rb.vel[0], c->rb.vel[1], c->rb.vel[2]}, s = len3(v), k;
    if (out)
        memset(out, 0, 12);
    if (!(s > 0.0001f))
        return 0.0f;
    norm3(v);
    k = s * r->air * s + r->bearings;
    if (out)
        out[0] = -k * v[0], out[1] = v[1] * -k, out[2] = v[2] * -k;
    return k;
}

/* @ 0x4ee2a0  drifting: Back held while the steering is over angleDriftOn */
static int drifting(const CARPHYS *c)
{
    return (c->ctrl[CTRL_BACK].flags & 1) && fabsf(c->steer) > carTyresC(carPhysProfile(c))->angleDriftOn;
}

/* @ 0x4ee2f0  the tyres' grip: the upgrade's times the front or the rear coefficient (rear: less when drifting) */
static float grip(const CARPHYS *c, int rear)
{
    CARTYRES *t = carTyres(carPhysProfile(c));
    float g;
    if (c->tyres < 0 || c->tyres >= 4)
        return 0.0f;
    g = t->upgrade[c->tyres] * weatherGrip() * snowGrip(c, rear);  /* (modern Weather: exactly 1 when dry) */
    if (!rear)
        return g * t->front;
    t->rearNow = g * t->rear;
    if (drifting(c))
        t->rearNow = t->coeffDriftRear * t->rearNow;
    return t->rearNow;
}

/* @ 0x4eebc0  the engine's force along the car: reverse a constant pull up to 3.3 m/s; forward the engine curve
 * over the speed (km/h) scaled by the throttle and the resonator, zero over the top speed, plus the resistance it
 * has to overcome; *climb the climbing help (the _RESTRICT curve). While the booster fires (+0x573c): reverse pulls
 * with 6 instead of 4; forward the top speed is speedBoostMax, the throttle factor is times the ratio speedBoostMax /
 * speedBaseMax (entry + 0x10) and the curve's force times 1.2; the _RESTRICT curve is then read without the ratio
 * (fdiv [entry + 0x10] at 0x4eeea6). The original's test-drive override (0x14c5250: 0x4fa2d0 always sets 0) and
 * auto-throttle (0x14b14f0: no code writes it, its only reference is this read) never act, so they are left out. */
static float engine(CARPHYS *c, float *climb)
{
    const CARENGINE *e = carEngine(carPhysProfile(c));
    float m[16], fwd, s, thr = 0.0f, top, ratio = 1.0f, k, f;
    int forw = 0, back = 0, ri = c->reson & 3, boost = c->boost.firing != 0;
    float backVal = 0.0f;
    *climb = 0.0f;
    if (c->ctrl[CTRL_FORW].flags & 1)
        forw = 1, thr = c->ctrl[CTRL_FORW].value;
    if (c->ctrl[CTRL_BACK].flags & 1)
        backVal = c->ctrl[CTRL_BACK].value, back = 1;
    carPhysMatrix(c, m);
    fwd = dot3(&m[8], c->rb.vel);
    if (c->gear < 0) {
        float kk = boost ? 6.0f : 4.0f;
        double fr;
        if (!back)
            return 0.0f;
        s = len3(c->rb.vel);
        fr = -(fabs((double)backVal) * kk);
        if (s < 2.8333335f)
            return (float)fr;
        if (s <= 3.3333335f)
            return (float)(-fr * ((double)s - 2.8333335) * 2.0000002 + fr);
        return 0.0f;
    }
    if (!forw)
        return 0.0f;
    if (!e->curve || !e->curve->spline)
        return 0.0f;
    if (boost) {
        top = e->speedBoostMax * 0.2777778f;
        ratio = e->boostRatio;
    } else
        top = e->speedBaseMax * 0.2777778f;
    k = fabsf(thr) * ratio * e->reson[ri];
    if (top * e->reson[ri] <= fwd || k == 0.0f)
        f = 0.0f;
    else {
        f = splEval(e->curve->spline, fwd * 3.6f / k, NULL);
        if (boost)
            f = f * 1.2f;
        if (f < 0.0f)
            f = 0.0f;
        f = f * e->resonOy[ri];
    }
    if (e->restrict_ && e->restrict_->spline && k != 0.0f) {
        float kr = boost ? k / e->boostRatio : k;
        *climb = splEval(e->restrict_->spline, fwd * 3.6f / kr, NULL);
    }
    if (f <= 0.001f)
        return f;
    return drag(c, NULL) + f;
}

/* @ 0x4f2ed0  the steering: the input position runs towards the held side (4.5 - 0.5 speed per second, 1 over
 * 7 m/s; 6 back to the middle or across), the wheels' angle is the steering curve at it (left positive). The held
 * side's value comes from 0x4f3220 (carCtrlValue: clamped, with flag 4 - an analogue joystick key - through the
 * player's sensitivity curve); with Left (else Right) of flags 1 and 4 the wheels' angle is then that value times
 * angleSteer outright (negative for Right) and the input position 0. */
void carPhysSteer(CARPHYS *c, float dt)
{
    const CARSTEER *st = carSteer(carPhysProfile(c));
    float rate, target, speed = len3(c->rb.vel);
    if (c->ctrl[CTRL_LEFT].flags & 1) {
        double v = carCtrlValue(c->ctrl[CTRL_LEFT].value, c->ctrl[CTRL_LEFT].flags, c->joySens);
        rate = speed <= 7.0f ? 4.5f - speed * 0.5f : 1.0f;
        target = (fabsf(c->steerAngle) <= v * st->angleSteer || c->steerIn >= 0.0f) ? -2e6f : c->steerIn;
    } else if (c->ctrl[CTRL_RIGHT].flags & 1) {
        double v = carCtrlValue(c->ctrl[CTRL_RIGHT].value, c->ctrl[CTRL_RIGHT].flags, c->joySens);
        rate = speed <= 7.0f ? 4.5f - speed * 0.5f : 1.0f;
        target = (fabsf(c->steerAngle) <= v * st->angleSteer || c->steerIn <= 0.0f) ? 2e6f : c->steerIn;
    } else {
        rate = 6.0f;
        target = 0.0f;
    }
    if (target * c->steerIn < 0.0f)
        rate = 6.0f;
    c->steerIn = approach(c->steerIn, target, rate, dt);
    c->steerAngle = st->curve && st->curve->spline ? splEval(st->curve->spline, fabsf(c->steerIn), NULL) : 0.0f;
    if (c->steerIn > 0.0f)
        c->steerAngle = -c->steerAngle;
    c->steer = c->steerAngle;
    if ((c->ctrl[CTRL_LEFT].flags & 1) && (c->ctrl[CTRL_LEFT].flags & 4)) {
        c->steer = (float)(carCtrlValue(c->ctrl[CTRL_LEFT].value, c->ctrl[CTRL_LEFT].flags, c->joySens) *
                           st->angleSteer);
        c->steerIn = 0.0f;
        return;
    }
    if ((c->ctrl[CTRL_RIGHT].flags & 1) && (c->ctrl[CTRL_RIGHT].flags & 4)) {
        c->steer = (float)-(carCtrlValue(c->ctrl[CTRL_RIGHT].value, c->ctrl[CTRL_RIGHT].flags, c->joySens) *
                            st->angleSteer);
        c->steerIn = 0.0f;
    }
}

typedef struct TROW {               /* the 0x84-byte friction row of 0x4ed810 (the parts used) */
    int wheel;                      /* +0x00 */
    float point[3];                 /* +0x0c */
    float r[3];                     /* +0x18 point - the centre of mass */
    float normal[3];                /* +0x24 */
    float dir[3];                   /* +0x30 across the wheel (the force's direction) */
    float fwd[3];                   /* +0x3c along the wheel */
} TROW;

/* @ 0x4ed810  the row of a wheel's contact, the wheel turned by steer degrees about the car's y axis */
static void makeRow(const CARPHYS *c, const CARCONTACT *ct, float steer, TROW *row)
{
    float m[16], d[3], sn, cs, l;
    memcpy(row->point, ct->point, 12);
    memcpy(row->normal, ct->normal, 12);
    row->r[0] = row->point[0] - c->rb.pos[0];
    row->r[1] = row->point[1] - c->rb.pos[1];
    row->r[2] = row->point[2] - c->rb.pos[2];
    sn = (float)sin((float)(steer * 0.017453292));      /* 0x40cc60: (0, 0, 1) times the turn about y */
    cs = (float)cos(steer * 0.017453292);
    carPhysMatrix(c, m);
    d[0] = m[0] * sn + m[4] * 0.0f + m[8] * cs;
    d[1] = m[1] * sn + m[5] * 0.0f + m[9] * cs;
    d[2] = m[2] * sn + m[6] * 0.0f + m[10] * cs;
    row->dir[0] = d[1] * row->normal[2] - d[2] * row->normal[1];
    row->dir[1] = d[2] * row->normal[0] - d[0] * row->normal[2];
    row->dir[2] = d[0] * row->normal[1] - d[1] * row->normal[0];
    l = len3(row->dir);
    if (l < 1e-6f)
        row->dir[0] = 1.0f, row->dir[1] = 0.0f, row->dir[2] = 0.0f;
    else
        norm3(row->dir);
    row->fwd[0] = row->dir[2] * row->normal[1] - row->normal[2] * row->dir[1];
    row->fwd[1] = row->normal[2] * row->dir[0] - row->normal[0] * row->dir[2];
    row->fwd[2] = row->normal[0] * row->dir[1] - row->dir[0] * row->normal[1];
    l = len3(row->fwd);
    if (l < 1e-6f)
        row->fwd[0] = 1.0f, row->fwd[1] = 0.0f, row->fwd[2] = 0.0f;
    else
        norm3(row->fwd);
}

/* @ 0x535130  the surface id under a contact: 7 on a mesh with flag 2 (gmObjConverted 0x48e590: the database's
 * 0x800), else the smallest positive id (below 11) of the hit face's layer textures (0x5351d0 of the texture's
 * +0x3c bits), 0 without one. The level hit record's flag 4 (+0x1c) that it tests first is set on every face hit
 * (0x4549f0, 0x455270), so here only a record without a hit gives 0 for it. */
static int contactSurface(const CARCONTACT *ct)
{
    const R3DOBJ *o = (const R3DOBJ *)ct->hitObj;
    const R3DFACE *fc;
    int best = 11, i;
    if (!o)
        return 0;
    if (o->flags & 2)
        return 7;
    if (!o->faces || ct->hitFace < 0 || ct->hitFace >= o->nFaces)
        return 0;
    fc = &o->faces[ct->hitFace];
    for (i = 0; i < fc->nLayers; i++) {
        const TEXTURE *t = fc->tex ? fc->tex[i] : NULL;
        int id;
        if (t && (id = surfFromTexBits(t->surface)) > 0 && id < best)
            best = id;
    }
    return best != 11 ? best : 0;
}

/* ---- the contact log (car data + 0x4554), read by the car's sounds (src\game\carsnd.c) ---- */

/* @ 0x535130  for a level hit's mesh and face (the sounds' wheel query 0x501990) */
int carPhysSurfaceAt(const void *hitObj, int hitFace)
{
    CARCONTACT ct;
    memset(&ct, 0, sizeof(ct));
    ct.hitObj = (void *)hitObj;
    ct.hitFace = hitFace;
    return contactSurface(&ct);
}

/* @ 0x501990 -> 0x501a60 -> 0x501730  the ground under a wheel, as the effects ask for it (margin 0, which the
 * function raises to 0.006): the wheel's sphere (0x4efb50) grown by 0.006 against the level without the instances
 * (query flags 4, 0x454970), the nearest face. Interim: the original keeps the frame's first answer per wheel (car
 * data + 0x12c + wheel * 4, + 0x144 + wheel * 0x98, cleared by 0x4f7010) and adds the contact row (0x4ed810); here
 * every call asks again and only the hit record is given. */
int carPhysWheelGround(const CARPHYS *c, int wheel, COLLHIT *hit)
{
    float sph[15][4];
    if (!c->inst || wheel < 0 || wheel >= c->nWheels)
        return 0;
    carPhysSpheres(c, sph);
    return collSphere(g_scene, sph[wheel], sph[wheel][3] + 0.006f, COLLQ_NO_INST, 0.0f, 0.0f, 1, hit) > 0;
}

#ifdef RC_NATIVE_RENDER
/* (native renderer DepthTracks, not in the original) the same with a reach of its own (m) under the wheel */
int carPhysWheelNear(const CARPHYS *c, int wheel, COLLHIT *hit, float reach)
{
    float sph[15][4];
    if (!c->inst || wheel < 0 || wheel >= c->nWheels)
        return 0;
    carPhysSpheres(c, sph);
    return collSphere(g_scene, sph[wheel], sph[wheel][3] + reach, COLLQ_NO_INST, 0.0f, 0.0f, 1, hit) > 0;
}
#endif

/* @ 0x4f7010 (its part)  the log emptied before a frame's steps: both lists and the summary */
void carPhysHitLogClear(CARPHYS *c)
{
    c->hitLog.nBody = 0;
    c->hitLog.nWheel = 0;
    c->hitLog.surface = 0;
}

/* @ 0x4f68a0  the contacts a step ran into, appended to the body's (car data + 0x4e24) or the wheels' (+0x4560)
 * list, at most 20 each, rated by 0x4f6ab0: the impact speed |v . n| * 3.6 of the body point's velocity, and "hit"
 * when that velocity is more than 145 degrees from the normal (else a touch). While the frame has no summary yet
 * (+0x4554 is 0), 0x4f6a10 makes it of the list: a hit before a touch, then the larger speed.
 * (The record's other fields, +0x58 "the face is steeper than 60 degrees" and the angle +0x60, are not kept.) */
static void hitLogAdd(CARPHYS *c, int body, int n, const CARCONTACT *ct)
{
    CARHITREC *rec = body ? c->hitLog.body : c->hitLog.wheel;
    int *count = body ? &c->hitLog.nBody : &c->hitLog.nWheel, i, best = 0;
    if (n > 20)
        n = 20;
    if (*count == 20)
        return;
    for (i = 0; i < n; i++) {
        CARHITREC *r = &rec[*count];
        float v[3];
        rbPointVelocity(ct[i].bodyA, ct[i].point, v);
        r->obj = ct[i].hitObj;
        r->face = ct[i].hitFace;
        r->speed = (float)(fabs(dot3(v, ct[i].normal)) * 3.6);
        r->hit = angleDeg(v, ct[i].normal) > 145.0f;
        if (++*count == 20)
            break;
    }
    if (c->hitLog.surface != 0 || *count < 1)
        return;
    for (i = 1; i < *count; i++) {
        if (rec[best].hit == 0) {
            if (rec[i].hit == 0 && rec[i].speed <= rec[best].speed)
                continue;
            best = i;
        } else if (rec[i].hit != 0 && !(rec[i].speed <= rec[best].speed))
            best = i;
    }
    c->hitLog.surface = carPhysSurfaceAt(rec[best].obj, rec[best].face);
    c->hitLog.hit = rec[best].hit;
    c->hitLog.speed = rec[best].speed;
}

/* an object of the tree by its exact name (0x4513e0) */
typedef struct WATERFIND {
    const char *name;
    R3DOBJ *found;
} WATERFIND;

static int waterFindProc(R3DOBJ *o, void *param)
{
    WATERFIND *f = (WATERFIND *)param;
    if (!strcmp(o->name, f->name)) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, waterFindProc, param);
}

static R3DOBJ *waterFindObj(R3DOBJ *root, const char *name)
{
    WATERFIND f;
    f.name = name;
    f.found = NULL;
    if (root)
        waterFindProc(root, &f);
    return f.found;
}

/* @ 0x5317c0 (the records' part)  the car's water records: the body object ("ENVIR_CAR_BODY_body", else
 * "envir_car_body_body") gives the body's centre (its box's, less the car's position; kept as it is, not turned
 * with the car) and height. (The rest of 0x5317c0, the car's effects, is the hub's carSfxCreate in
 * src\game\carsfx.c.) */
void carPhysWaterCreate(CARPHYS *c)
{
    R3DOBJ *body;
    float p[3];
    memset(&c->water, 0, sizeof(c->water));
    if (!c->inst)
        return;
    body = waterFindObj(c->inst->root, "ENVIR_CAR_BODY_body");
    if (!body)
        body = waterFindObj(c->inst->root, "envir_car_body_body");
    if (!body) {
        logErr("ERROR: can't determine car body !");
        return;
    }
    instUpdate(c->inst, 2);             /* 0x448d50(car, 2) */
    {
        /* 0x448d50(car, 2) -> 0x452860 -> 0x44f920 makes every object's box (+ 0x210) the box of its own
         * vertices in the world (through its world matrix + 0x6c, or as they are with flag 0x10; only the
         * vertices of the index list + 0x204 when the object has one); an object without vertices or faces keeps
         * its box. The rebuild's instUpdate does not do that part (R3DOBJ.bbox stays the model file's box, which
         * is empty for this object), so the same box is made here for the body alone. */
        float box[6], w[3];
        int n = body->unk204 ? (int)body->unk200 : body->nVerts, i, k;
        memcpy(box, body->bbox, sizeof(box));
        if (body->nVerts && body->nFaces && body->verts && n > 0) {
            for (i = 0; i < n; i++) {
                const float *v = body->verts[body->unk204 ? ((const unsigned short *)body->unk204)[i] : i];
                if (body->flags & 0x10)
                    memcpy(w, v, sizeof(w));
                else
                    xform(body->world, v, w);
                for (k = 0; k < 3; k++) {
                    if (i == 0 || w[k] < box[k])
                        box[k] = w[k];
                    if (i == 0 || w[k] > box[3 + k])
                        box[3 + k] = w[k];
                }
            }
        }
        c->water.body[0] = (box[0] + box[3]) * 0.5f;
        c->water.body[1] = (box[4] + box[1]) * 0.5f;
        c->water.body[2] = (box[5] + box[2]) * 0.5f;
        c->water.bodyH = box[4] - box[1];
        /* 0x4fd150 (after its own 0x448d50(car, 2)): the same body box for the bullets' car test 0x508400: its
         * centre less the car's place (+ 0x5714) and half its sizes along z, x, y (+ 0x5708 .. 0x5710) */
        c->shotOff[0] = (box[0] + box[3]) * 0.5f;
        c->shotOff[1] = (box[4] + box[1]) * 0.5f;
        c->shotOff[2] = (box[5] + box[2]) * 0.5f;
        mtxGetPos(c->inst->matrix, p);
        c->shotOff[0] = c->shotOff[0] - p[0];
        c->shotOff[1] = c->shotOff[1] - p[1];
        c->shotOff[2] = c->shotOff[2] - p[2];
        c->shotHalf[0] = (box[5] - box[2]) * 0.5f;
        c->shotHalf[1] = (box[3] - box[0]) * 0.5f;
        c->shotHalf[2] = (box[4] - box[1]) * 0.5f;
    }
    mtxGetPos(c->inst->matrix, p);
    c->water.body[0] = c->water.body[0] - p[0];
    c->water.body[1] = c->water.body[1] - p[1];
    c->water.body[2] = c->water.body[2] - p[2];
    c->water.made = 1;
    logLevel(5, "CAR: water records: body centre %.3f %.3f %.3f from the car, height %.3f (0x5317c0)\n",
             c->water.body[0], c->water.body[1], c->water.body[2], c->water.bodyH);
}

/* @ 0x531b90 -> 0x531f60  (the car's message 0x27b, sent by the water's tick) every wheel's record takes the
 * wheel's centre (0x4efb20) and radius; for a player's active car (0x4870c0(0) / (1)) only: the body's record is
 * the car's position plus the body's centre with half the body's height as its radius, each record asks the water
 * (0x5352a0) and is "in water" when its centre is less than its radius over the surface; the last record is the
 * body's copy with half the radius, its centre lowered by it: in water only when |depth| < that radius.
 * (An AI's car is therefore never in water.) (The rest of 0x531b90 is the hub's carSfxFrame.) Interim: the
 * water's height and normal come from water.c's stand-in ray (waterLevelN). */
void carPhysWaterUpdate(CARPHYS *c, int player)
{
    CARWATER *w = &c->water;
    CARWATERREC *r;
    float p[3];
    int i, n = c->nWheels;
    if (!w->made || !c->inst || n > 6)
        return;
    for (i = 0; i < n; i++) {
        carPhysWheelCentre(c, i, 1, w->rec[i].pos);
        w->rec[i].radius = c->w[i].radius;
    }
    if (!player)
        return;
    mtxGetPos(c->inst->matrix, p);
    r = &w->rec[n];
    r->pos[0] = p[0] + w->body[0];
    r->pos[1] = p[1] + w->body[1];
    r->pos[2] = p[2] + w->body[2];
    r->radius = w->bodyH * 0.5f;
    for (i = 0; i < n + 1; i++) {
        r = &w->rec[i];
        r->in = 0;
        if (waterLevelN(r->pos, &r->y, &r->depth, r->normal) && r->depth < r->radius)
            r->in = 1;
    }
    w->rec[n + 1] = w->rec[n];
    r = &w->rec[n + 1];
    r->radius = w->rec[n].radius * 0.5f;
    r->depth = r->depth - r->radius;
    if (fabsf(r->depth) < r->radius)
        r->in &= 1;
    else
        r->in = 0;
}

/* @ 0x531c80  a water record of the car (car data + 0x5d40 -> +0xc, 0x28 bytes each: the wheels, then the body at
 * index nWheels and its lower half): its +0x10 (in water) returned, +0x14 the depth; 0 and depth 0 for a car
 * without records */
int carPhysWaterRec(const CARPHYS *c, int i, float *depth)
{
    if (!c->water.made || i < 0 || i > 7) {
        if (depth)
            *depth = 0.0f;
        return 0;
    }
    if (depth)
        *depth = c->water.rec[i].depth;
    return c->water.rec[i].in;
}

/* @ 0x531c80 (all of its outputs)  (car, record, &radius, &pos, &normal, &water y, &depth): the record's + 0x34,
 * + 0x1c, + 0x28, + 0x18, + 0x14; its + 0x10 (in water) returned. A car without records: 0, with radius 0, the
 * point (0, 0, 0), the normal (0, 1, 0), y 0 and depth 0. Every output may be NULL. */
int carPhysWaterRecFull(const CARPHYS *c, int i, float *radius, float *pos, float *normal, float *y, float *depth)
{
    const CARWATERREC *r;
    if (!c->water.made || i < 0 || i > 7) {
        if (radius)
            *radius = 0.0f;
        if (pos)
            pos[0] = pos[1] = pos[2] = 0.0f;
        if (normal)
            normal[0] = 0.0f, normal[1] = 1.0f, normal[2] = 0.0f;
        if (y)
            *y = 0.0f;
        if (depth)
            *depth = 0.0f;
        return 0;
    }
    r = &c->water.rec[i];
    if (radius)
        *radius = r->radius;
    if (pos)
        memcpy(pos, r->pos, sizeof(r->pos));
    if (normal)
        memcpy(normal, r->normal, sizeof(r->normal));
    if (y)
        *y = r->y;
    if (depth)
        *depth = r->depth;
    return r->in;
}

static int wheelWater(const CARPHYS *c, int i, float *depth)
{
    return carPhysWaterRec(c, i, depth);
}

/* @ 0x4ef010  the deep sand and the water: each wheel with a contact gets a drag of |v|^2 times a coefficient against
 * the velocity of the level's hit point (contact +0x0c), applied there. In water (0x531c80 with the radius over the
 * depth, d = radius - depth) Tires coeffWater: 0 below 0.3 r, rising linearly to the full value at 0.9 r; else on
 * surface 3 (0x535130: texture bit 4, GLTX flag 0x40) Tires coeffDeepSand */
static void deepSand(CARPHYS *c, const CARCONTACT *pw, int *n, float (*pts)[3], float (*f)[3])
{
    const CARTYRES *t = carTyresC(carPhysProfile(c));
    const float *vb = c->rb.vel;
    int i;
    for (i = 0; i < c->nWheels; i++) {
        float depth, r = c->w[i].radius, v[3], k;
        if (!pw[i].valid)
            continue;
        if (!wheelWater(c, i, &depth) || r <= depth) {
            if (contactSurface(&pw[i]) != 3)
                continue;
            k = t->coeffDeepSand;
        } else {
            float d = r - depth, hi = r * 0.9f, lo = r * 0.3f;
            k = t->coeffWater;
            if (d < lo)
                k = 0.0f;
            else if (d <= hi)
                k = fabsf(hi - lo) >= 1e-6f ? k * (d - lo) / (hi - lo) : 0.0f;
        }
        if (*n >= MAXF)
            return;
        rbPointVelocity(&c->rb, pw[i].hit, v);
        norm3(v);
        memcpy(pts[*n], pw[i].hit, 12);
        k = -((vb[0] * vb[0] + vb[1] * vb[1] + vb[2] * vb[2]) * k);
        f[*n][0] = k * v[0], f[*n][1] = v[1] * k, f[*n][2] = v[2] * k;
        (*n)++;
    }
}

/* @ 0x4ee750  the brakes' state (Brake held; the direction change under 2 m/s) and the drive force at the rear
 * wheels on ground under 46 degrees (half each), with the climbing help; 1 when braking */
static int drive(CARPHYS *c, float dt, int nC, const CARCONTACT *pw, int *n, float (*pts)[3], float (*f)[3])
{
    float rearGrip, d, climb, up[3] = {0.0f, 1.0f, 0.0f};
    int i;
    for (i = 0; i < c->nWheels; i++)
        memset(c->w[i].drive, 0, 12);
    grip(c, 0);
    rearGrip = grip(c, 1);
    if (c->ctrl[CTRL_BRAKE].flags & 1)
        c->brake = 1;
    else {
        float s = len3(c->rb.vel);
        c->brake = 0;
        if (c->gear < 0) {
            if (c->ctrl[CTRL_FORW].flags & 1) {
                if (s <= 2.0f)
                    c->gear = 0;
                else
                    c->brake = 1;
            }
        } else if (c->ctrl[CTRL_BACK].flags & 1) {
            if (s <= 2.0f)
                c->gear = -1;
            else
                c->brake = 1;
        }
    }
    d = engine(c, &climb);
    if (d < rearGrip * -20.0f)
        d = rearGrip * -20.0f;
    else if (d > rearGrip * 20.0f)
        d = rearGrip * 20.0f;
    d = d * c->rb.mass;
    deepSand(c, pw, n, pts, f);                 /* 0x4ef010 */
    if (!c->frozen && *n < MAXF)                /* (modern: a converted PS2 level's grass, src\modern\plants.c) */
        *n += plantsDrag(c->rb.pos, c->rb.vel, MAXF - *n, pts + *n, f + *n);
    if (c->brake)
        return 1;
    if (fabsf(d) < 0.001f)
        return 0;
    d *= 0.5f;
    climb *= 0.5f;
    for (i = 2; i < 4; i++) {
        float fs[3], F[3], a;
        TROW row;
        if (!pw[i].valid || angleDeg(up, pw[i].normal) > 46.0f || *n >= MAXF)
            continue;
        springSum(c, dt, nC, pw, fs);
        makeRow(c, &pw[i], 0.0f, &row);
        memcpy(pts[*n], row.point, 12);
        F[0] = row.fwd[0] * d, F[1] = row.fwd[1] * d, F[2] = row.fwd[2] * d;
        a = fs[2] * row.fwd[2] + fs[0] * row.fwd[0];
        if (angleDeg(up, row.fwd) < 80.0f && a < 0.0f) {
            float add = (climb <= 0.0f || climb <= fabsf(a)) ? climb : fabsf(a);
            F[0] = row.fwd[0] * add + F[0], F[1] = row.fwd[1] * add + F[1], F[2] = row.fwd[2] * add + F[2];
        }
        memcpy(c->w[i].drive, F, 12);
        memcpy(f[*n], F, 12);
        (*n)++;
    }
    return 0;
}

/* @ 0x4ee3f0  the friction rows: with 1 or 2 wheels down each of them, with more one rear wheel and one front wheel
 * (by the steering's side); braking turns them against the points' sliding */
static void buildRows(CARPHYS *c, float dt, int *nRows, TROW *rows, int k, const CARCONTACT *pw, int *n,
                      float (*pts)[3], float (*f)[3])
{
    int brake, i;
    *nRows = 0;
    if (k <= 0)
        return;
    brake = drive(c, dt, k, pw, n, pts, f);
    if (k < 3) {
        for (i = 0; i < 4; i++) {
            if (!pw[i].valid)
                continue;
            if (*nRows == 2)
                break;
            makeRow(c, &pw[i], i < 2 ? c->steer : 0.0f, &rows[*nRows]);
            rows[*nRows].wheel = i;
            (*nRows)++;
        }
    } else {
        int r = c->steer >= 0.01f ? (pw[3].valid ? 3 : 2) : (pw[2].valid ? 2 : 3), fr;
        makeRow(c, &pw[r], 0.0f, &rows[0]);
        rows[0].wheel = r;
        fr = c->steer >= 0.01f ? (pw[0].valid ? 0 : 1) : (pw[1].valid ? 1 : 0);
        makeRow(c, &pw[fr], c->steer, &rows[1]);
        rows[1].wheel = fr;
        *nRows = 2;
    }
    if (brake)
        for (i = 0; i < *nRows; i++) {
            TROW *rw = &rows[i];
            float v[3], t[3], k2;
            rbPointVelocity(&c->rb, rw->point, v);
            if (len3(v) < 1e-6f)
                continue;
            norm3(v);
            k2 = dot3(v, rw->normal);
            t[0] = v[0] - k2 * rw->normal[0], t[1] = v[1] - k2 * rw->normal[1], t[2] = v[2] - k2 * rw->normal[2];
            if (len3(t) < 1e-6f)
                continue;
            norm3(t);
            memcpy(rw->dir, t, 12);
        }
}

/* @ 0x476c50  the acceleration of a body point under the listed forces, along dir (with the turning of dir) */
static float pointAccel(RBODY *rb, const float *p, const float *dir, int n, const float (*pts)[3],
                        const float (*f)[3])
{
    float r[3] = {p[0] - rb->pos[0], p[1] - rb->pos[1], p[2] - rb->pos[2]}, a[3], tq[3], al[3], wr[3], v[3];
    const float *w = rb->omega;
    rbSumForces(rb, &pts[0][0], n, &f[0][0]);
    a[0] = rb->invMass * rb->force[0], a[1] = rb->invMass * rb->force[1], a[2] = rb->invMass * rb->force[2];
    rbUpdateInvInertia(rb);                     /* 0x476ba0 */
    rbSumForces(rb, &pts[0][0], n, &f[0][0]);
    tq[0] = (w[2] * rb->L[1] - w[1] * rb->L[2]) + rb->torque[0];
    tq[1] = (rb->L[2] * w[0] - w[2] * rb->L[0]) + rb->torque[1];
    tq[2] = (w[1] * rb->L[0] - rb->L[1] * w[0]) + rb->torque[2];
    mat3MulVec(rb->invInertiaW, tq, al);
    a[0] += al[1] * r[2] - al[2] * r[1];
    a[1] += al[2] * r[0] - r[2] * al[0];
    a[2] += al[0] * r[1] - al[1] * r[0];
    wr[0] = r[2] * w[1] - r[1] * w[2];
    wr[1] = r[0] * w[2] - r[2] * w[0];
    wr[2] = r[1] * w[0] - r[0] * w[1];
    a[0] += wr[2] * w[1] - wr[1] * w[2];
    a[1] += wr[0] * w[2] - wr[2] * w[0];
    a[2] += wr[1] * w[0] - wr[0] * w[1];
    rbPointVelocity(rb, p, v);
    return v[0] * (w[1] * dir[2] - w[2] * dir[1]) + v[1] * (w[2] * dir[0] - dir[2] * w[0]) +
           v[2] * (dir[1] * w[0] - w[1] * dir[0]) + a[0] * dir[0] + a[1] * dir[1] + a[2] * dir[2];
}

/* @ 0x4edc30  the tyres: the row forces that stop the points' acceleration (and sliding) across the wheels, each
 * limited by the grip; 1 with rows */
static int tyres(CARPHYS *c, float dt, int *n, float (*pts)[3], float (*f)[3], int nC, const CARCONTACT *pw)
{
    RBODY *rb = &c->rb;
    TROW rows[2];
    float A[2][2], b[2], x[2];
    int k = 0, nRows, i, j;
    for (i = 0; i < 4; i++)
        if (pw[i].valid)
            k++;
    if (nC < k)
        k = nC;
    buildRows(c, dt, &nRows, rows, k, pw, n, pts, f);
    if (nRows <= 0 || nRows >= 3)
        return 0;
    rbUpdateInvInertia(rb);
    for (i = 0; i < nRows; i++) {
        const TROW *ri = &rows[i];
        b[i] = -pointAccel(rb, ri->point, ri->dir, *n, (const float (*)[3])pts, (const float (*)[3])f);
        if (c->logged) {
            s_diag.nRows = nRows;
            s_diag.wheel[i] = ri->wheel;
            s_diag.bRaw[i] = b[i];
            s_diag.clamp[i] = 0;
            memcpy(s_diag.normal[i], ri->normal, 12);
        }
        for (j = 0; j < nRows; j++) {
            const TROW *rj = &rows[j];
            float cj[3], t[3], u[3];
            A[i][j] = dot3(rj->dir, ri->dir) * rb->invMass;
            cj[0] = rj->r[1] * rj->dir[2] - rj->r[2] * rj->dir[1];
            cj[1] = rj->r[2] * rj->dir[0] - rj->r[0] * rj->dir[2];
            cj[2] = rj->r[0] * rj->dir[1] - rj->r[1] * rj->dir[0];
            mat3MulVec(rb->invInertiaW, cj, t);
            u[0] = t[1] * ri->r[2] - t[2] * ri->r[1];
            u[1] = t[2] * ri->r[0] - t[0] * ri->r[2];
            u[2] = t[0] * ri->r[1] - t[1] * ri->r[0];
            A[i][j] = u[0] * ri->dir[0] + u[1] * ri->dir[1] + u[2] * ri->dir[2] + A[i][j];
        }
    }
    for (i = 0; i < nRows; i++) {
        int rear = rows[i].wheel == 2 || rows[i].wheel == 3;
        float g = grip(c, rear), lim, v[3], vd;
        int cl = 0;
        lim = drifting(c) ? 10.0f : rear ? 10.0f : 5.0f;
        if (b[i] < g * -lim)
            b[i] = g * -lim, cl |= 1;
        else if (b[i] > g * lim)
            b[i] = g * lim, cl |= 1;
        rbPointVelocity(rb, rows[i].point, v);
        vd = v[1] * rows[i].dir[1] + v[2] * rows[i].dir[2] + v[0] * rows[i].dir[0];
        if (fabsf(vd) > 0.0005f) {
            float q = vd / dt;
            if (q < g * -10.0f)
                q = g * -10.0f, cl |= 2;
            else if (q > g * 10.0f)
                q = g * 10.0f, cl |= 2;
            b[i] -= q;
        }
        if (c->logged)
            s_diag.b[i] = b[i], s_diag.clamp[i] = cl;
    }
    if (nRows == 1)
        x[0] = fabsf(A[0][0]) <= 1e-6f ? 0.0f : b[0] / A[0][0];
    else {
        float det = A[1][1] * A[0][0] - A[1][0] * A[0][1];      /* 0x408c20 */
        if (fabsf(det) >= 1e-6f) {
            float k2 = 1.0f / det;
            x[0] = A[1][1] * k2 * b[0] + -(A[0][1] * k2) * b[1];
            x[1] = -(A[1][0] * k2) * b[0] + k2 * A[0][0] * b[1];
        } else {
            float chk;
            if (fabsf(A[0][0]) <= fabsf(A[0][1])) {
                x[0] = 0.0f;
                x[1] = b[0] / A[0][1];
                chk = A[1][1] * x[1];
            } else {
                x[1] = 0.0f;
                x[0] = b[0] / A[0][0];
                chk = A[1][0] * x[0];
            }
            if (fabsf(b[0] - chk) > 0.0001f)
                x[0] = x[1] = 0.0f;
        }
    }
    if (c->logged)
        for (i = 0; i < nRows; i++)
            s_diag.x[i] = x[i];
    for (i = 0; i < nRows && *n < MAXF; i++) {
        memcpy(pts[*n], rows[i].point, 12);
        f[*n][0] = x[i] * rows[i].dir[0], f[*n][1] = x[i] * rows[i].dir[1], f[*n][2] = x[i] * rows[i].dir[2];
        (*n)++;
    }
    return 1;
}

/* (modern added cars, rebuild only for the PC game)  The jets of a mod car whose physics profile has them: the
 * PS2 game's Super ("CCCP", car model 3), after the PS2 executable SLES_518.00 (research\ps2\ps2_jet.md):
 * carGetForceAccelBrake_m4 0x22b0b0 (the forces), carStabilizeXZ_M4 0x22ac10 + carStopRotation 0x185280 (the
 * attitude). Both act only while no wheel touches (and nothing touches the roof; here: no contact at all): on the
 * ground the car drives by its wheels as any other.
 *  - forces (jetDrive, in the list of forces): the linear momentum across the car's level heading is taken away
 *    in max(dt, decayOXImpulseTime) (the car flies where it points); Forw pushes it along the level heading with
 *    forceForw, Back with half of it backwards; Left / Right push forward with forceRotate at jetLeverLen to the
 *    other side of the centre of mass (the jet of that side), while the angular momentum about the world's up is
 *    under maxYImp4JetRotate that way. The forces are not scaled by the mass (as on the PS2).
 *  - attitude (jetStabilize, once a step): the angular momentum about the car's side and forward axes is taken
 *    off with at most 10 a second, the one about its up axis is held at 0.99 maxYImp once it reaches maxYImp
 *    (carStopRotation with the Super's settings vectors, read as keep (0, y, 0) and limit (10, 10, 10): the CARM
 *    record's values at + 0x134 .. and + 0x154 ..; the run-time structure's offsets are taken as the file's - 4),
 *    then the orientation is turned towards level with the heading kept (a car pointing within 45 degrees of
 *    straight up or down: its up axis's level part as the heading) by at most 160 degrees a second
 *    (cgm::AdvSlerpMatr with the angles 2e6, 2e6, 160 dt; read as that limit, the function itself was not read).
 * Not rebuilt: carSetGravity_M4 0x22ab70 (the Super's gravity from a spline of its speed), coeffSand4 /
 * coeffGrass4 in the tyre forces of sand and grass, forceDown4Rotate (0 in the data). */
static void jetCross(const float *a, const float *b, float *out)
{
    out[0] = a[1] * b[2] - a[2] * b[1], out[1] = a[2] * b[0] - a[0] * b[2], out[2] = a[0] * b[1] - a[1] * b[0];
}

static void jetLevelDir(const float *up, const float *fwd, float *out)
{
    float l;
    if (fabsf(fwd[1]) > 0.70710678f) {          /* within 45 degrees of the world's up / down */
        float s = fwd[1] > 0.0f ? -1.0f : 1.0f;
        out[0] = up[0] * s, out[1] = 0.0f, out[2] = up[2] * s;
    } else
        out[0] = fwd[0], out[1] = 0.0f, out[2] = fwd[2];
    l = sqrtf(out[0] * out[0] + out[2] * out[2]);
    if (l > 1e-6f)
        out[0] /= l, out[2] /= l;
}

static int jetInAir(const CARPHYS *c, int nC)
{
    return carJet(carPhysProfile(c))->on && c->mode == 0 && !c->frozen && nC <= 0 && c->sinceContact > 0.0f;
}

static void jetDrive(CARPHYS *c, float dt, int nC, int *n, float (*pts)[3], float (*f)[3])
{
    const CARJET *j = carJet(carPhysProfile(c));
    float m[16], *left, *fwd, zh[3], l, k, s = 0.0f, t = 0.0f, Ly;
    if (!jetInAir(c, nC))
        return;
    carPhysMatrix(c, m);
    left = &m[0], fwd = &m[8];
    zh[0] = fwd[0], zh[1] = 0.0f, zh[2] = fwd[2];
    l = sqrtf(zh[0] * zh[0] + zh[2] * zh[2]);
    if (l >= 1e-6f)
        zh[0] /= l, zh[2] /= l;
    if (*n < MAXF) {                            /* 0x22b190: the momentum across the level heading */
        float d = zh[0] * c->rb.P[0] + zh[2] * c->rb.P[2], tau = dt > j->pitchDecay ? dt : j->pitchDecay;
        memcpy(pts[*n], c->rb.pos, 12);
        f[*n][0] = zh[0] * d - c->rb.P[0], f[*n][1] = 0.0f, f[*n][2] = zh[2] * d - c->rb.P[2];
        if (tau > 1e-6f)
            f[*n][0] /= tau, f[*n][2] /= tau;
        (*n)++;
    }
    if (c->ctrl[CTRL_LEFT].flags & 1)           /* 0x22b3f4 */
        s = -c->ctrl[CTRL_LEFT].value;
    else if (c->ctrl[CTRL_RIGHT].flags & 1)
        s = c->ctrl[CTRL_RIGHT].value;
    Ly = c->rb.L[1];
    if (fabsf(s) >= 1e-6f && *n < MAXF) {
        float side = 0.0f;
        s *= j->forceRotate;
        if (s > 0.0f && -Ly < j->maxYImp)       /* Right: the jet at + X x jetLeverLen */
            side = 1.0f;
        else if (s < 0.0f && Ly < j->maxYImp)   /* Left: the one at - X */
            side = -1.0f, s = -s;
        if (side != 0.0f) {
            for (k = 0; k < 3; k += 1.0f) {
                int i = (int)k;
                pts[*n][i] = c->rb.pos[i] + left[i] * j->leverLen * side;
                f[*n][i] = fwd[i] * s;
            }
            (*n)++;
        }
    }
    if (c->ctrl[CTRL_FORW].flags & 1)           /* 0x22b628 */
        t = c->ctrl[CTRL_FORW].value;
    else if (c->ctrl[CTRL_BACK].flags & 1)
        t = -0.5f * c->ctrl[CTRL_BACK].value;
    if (fabsf(t) >= 1e-6f && l >= 1e-6f && *n < MAXF) {
        memcpy(pts[*n], c->rb.pos, 12);
        f[*n][0] = zh[0] * t * j->forceForw, f[*n][1] = 0.0f, f[*n][2] = zh[2] * t * j->forceForw;
        (*n)++;
    }
}

/* one axis of carStopRotation 0x185280: the angular momentum along it over `keep` is taken off, at most `max` a
 * second */
static void jetStopAxis(CARPHYS *c, const float *axis, float keep, float max, float dt)
{
    float La = dot3(c->rb.L, axis), k;
    if (fabsf(La) <= keep || dt <= 0.0f)
        return;
    k = (La < 0.0f ? 1.0f : -1.0f) * (fabsf(La) - keep) / dt;
    k = k < -max ? -max : k > max ? max : k;
    c->rb.L[0] += axis[0] * k * dt, c->rb.L[1] += axis[1] * k * dt, c->rb.L[2] += axis[2] * k * dt;
}

static void jetStabilize(CARPHYS *c, float dt, int nC)
{
    const CARJET *j = carJet(carPhysProfile(c));
    float m[16], *left, *up, *fwd, tf[3], tl[3], tu[3] = {0.0f, 1.0f, 0.0f}, h[3], e[3], sn, cs, ang, lim, q[4], nq[4];
    int i;
    if (!jetInAir(c, nC))
        return;
    carPhysMatrix(c, m);
    left = &m[0], up = &m[4], fwd = &m[8];
    jetStopAxis(c, left, 0.0f, 10.0f, dt);
    jetStopAxis(c, fwd, 0.0f, 10.0f, dt);
    if (fabsf(dot3(c->rb.L, up)) >= j->maxYImp)
        jetStopAxis(c, up, 0.99f * j->maxYImp, 10.0f, dt);
    jetLevelDir(up, fwd, tf);
    jetCross(tu, tf, tl);
    jetCross(up, fwd, h);
    if (dot3(h, left) < 0.0f)                   /* (the frame's handedness, from the car's own axes) */
        tl[0] = -tl[0], tl[1] = -tl[1], tl[2] = -tl[2];
    for (i = 0; i < 3; i++) {                   /* the turn from the car's axes to the level ones: sin x axis */
        int a = (i + 1) % 3, b = (i + 2) % 3;
        e[i] = 0.5f * ((left[a] * tl[b] - left[b] * tl[a]) + (up[a] * tu[b] - up[b] * tu[a]) +
                       (fwd[a] * tf[b] - fwd[b] * tf[a]));
    }
    sn = len3(e);
    cs = (dot3(left, tl) + dot3(up, tu) + dot3(fwd, tf) - 1.0f) * 0.5f;
    if (sn < 1e-5f)
        return;
    ang = (float)atan2((double)sn, (double)cs);
    lim = 160.0f * 0.017453292f * dt;
    if (ang > lim)
        ang = lim;
    q[0] = cosf(ang * 0.5f);
    q[1] = e[0] / sn * sinf(ang * 0.5f), q[2] = e[1] / sn * sinf(ang * 0.5f), q[3] = e[2] / sn * sinf(ang * 0.5f);
    quatMul(q, c->rb.quat, nq);
    sn = sqrtf(nq[0] * nq[0] + nq[1] * nq[1] + nq[2] * nq[2] + nq[3] * nq[3]);
    if (sn > 1e-6f)
        for (i = 0; i < 4; i++)
            c->rb.quat[i] = nq[i] / sn;
    rbUpdateInvInertia(&c->rb);
    mat3MulVec(c->rb.invInertiaW, c->rb.L, c->rb.omega);
}

/* (modern added cars)  the gravity of a car: the game's 10, or a jet profile's curve over the level speed
 * (carSetGravity_M4 0x22ab70: r3dSplGetValueFloat(carGetGravitySpl(), 3.6 |v.xz|); straight lines between the
 * points here; the springs are not set up again for it as carInitPhysics_SPRINGS does on the PS2) */
static float carGravity(const CARPHYS *c)
{
    const CARJET *j = carJet(carPhysProfile(c));
    float v;
    int i, n = 1;
    if (!j->on || c->mode != 0 || (j->gravSpeed[1] <= j->gravSpeed[0]))
        return 10.0f;
    while (n < 6 && j->gravSpeed[n] > j->gravSpeed[n - 1])
        n++;
    v = 3.6f * sqrtf(c->rb.vel[0] * c->rb.vel[0] + c->rb.vel[2] * c->rb.vel[2]);
    if (v <= j->gravSpeed[0])
        return j->grav[0];
    for (i = 1; i < n; i++)
        if (v <= j->gravSpeed[i])
            return j->grav[i - 1] + (j->grav[i] - j->grav[i - 1]) * (v - j->gravSpeed[i - 1]) /
                   (j->gravSpeed[i] - j->gravSpeed[i - 1]);
    return j->grav[n - 1];
}

/* @ 0x4f0a80  the forces on the body (into its force and torque) */
static void forces(CARPHYS *c, float dt, int nC, const CARCONTACT *pw)
{
    float pts[MAXF][3], f[MAXF][3], T[3], Fs[3];
    int n = 0, stab = 0;
    if (c->logged)
        memset(&s_diag, 0, sizeof(s_diag));
    springTorque(c, dt, nC, pw, T);
    springSum(c, dt, nC, pw, Fs);
    {   /* (a mod's jet car with a gravity curve: its springs carry the lighter car as they carry the game's at
         * 10: the PS2 sets the springs up again for the new gravity every step, carInitPhysics_SPRINGS) */
        float g = carGravity(c), k = g * 0.1f;
        if (g != 10.0f)             /* (the game's own cars: untouched) */
            T[0] *= k, T[1] *= k, T[2] *= k, Fs[0] *= k, Fs[1] *= k, Fs[2] *= k;
    }
    memcpy(pts[n], c->rb.pos, 12);
    {
        float g = carGravity(c);                /* (10; a mod's jet car: by its speed) */
        g = g != 10.0f ? -g : -10.0f;
        f[n][0] = s_up[0] * (c->rb.mass * g), f[n][1] = s_up[1] * (c->rb.mass * g);
        f[n][2] = s_up[2] * (c->rb.mass * g);
    }
    n++;
    if (!c->frozen) {
        memcpy(pts[n], c->rb.pos, 12);
        drag(c, f[n]);
        n++;
    }
    memcpy(pts[n], c->rb.pos, 12);
    memcpy(f[n], Fs, 12);
    n++;
    couple(&c->rb, T, &f[n], &pts[n]);
    n += 2;
    if (!c->frozen && tyres(c, dt, &n, pts, f, nC, pw) && fabsf(c->steer) < 0.2f)
        stab = 1;
    if (!c->frozen)
        jetDrive(c, dt, nC, &n, pts, f);        /* (modern added cars: a mod car's jets) */
    rbSumForces(&c->rb, &pts[0][0], n, &f[0][0]);
    if (c->frozen)
        c->rb.force[0] = c->rb.force[2] = c->rb.torque[1] = 0.0f;
    if (stab && !c->flipping) {                 /* the angular momentum eased towards 0 */
        int i;
        for (i = 0; i < 3; i++)
            c->rb.torque[i] = (approach(c->rb.L[i], 0.0f, 2e6f, dt) - c->rb.L[i]) + c->rb.torque[i];
    }
}

/* @ 0x4f5700 + 0x4f5570 + 0x4f5400  one Euler step of the state */
static void integrate(CARPHYS *c, float dt, int nC, const CARCONTACT *pw)
{
    RBODY *b = &c->rb;
    float wq[4], dq[4];
    int i;
    forces(c, dt, nC, pw);
    wq[0] = 0.0f, wq[1] = b->omega[0], wq[2] = b->omega[1], wq[3] = b->omega[2];
    quatMul(wq, b->quat, dq);
    for (i = 0; i < 3; i++)
        b->pos[i] = dt * b->vel[i] + b->pos[i];
    for (i = 0; i < 4; i++)
        b->quat[i] = dt * (dq[i] * 0.5f) + b->quat[i];
    for (i = 0; i < 3; i++) {
        b->P[i] = dt * b->force[i] + b->P[i];
        b->L[i] = dt * b->torque[i] + b->L[i];
    }
    quatNormalize(b->quat);
    rbIntegrateMomentum(b, 0.0f);
}

/* @ 0x4f5f60  1 when a sphere's centre crosses a face of the level on its way from p0 to p1 (0x4557e0) */
static int spheresCross(int n, float (*p0)[4], float (*p1)[4])
{
    int i;
    for (i = 0; i < n; i++)
        if (collSegment(g_scene, p0[i], p1[i], COLLQ_NO_INST, NULL))
            return 1;
    return 0;
}

/* @ 0x4f5cd0  the whole step when no sphere centre crosses a face on its way; else a step of at most
 * min(dt, 0.9 r / |v|) over the spheres (1.0 for one slower than 0.001), halved up to 10 times until no sphere
 * moves more than 0.99 of its radius; after 10 failures the state is put back and 0 returned. The time used; the
 * state is left there. */
static float safeStep(CARPHYS *c, float dt, int nC, const CARCONTACT *pw)
{
    CARSTATE s0;
    float m[16], p0[20][4], p1[20][4], t = 2e6f;
    int n, i, k;
    carPhysMatrix(c, m);
    n = collPoints(c, m, p0);
    stateSave(c, &s0);
    integrate(c, dt, nC, pw);
    carPhysMatrix(c, m);
    collPoints(c, m, p1);
    if (!spheresCross(n, p0, p1))
        return dt;
    stateLoad(c, &s0);
    for (i = 0; i < n; i++) {
        float v[3], sp, q;
        rbPointVelocity(&c->rb, p0[i], v);
        sp = len3(v);
        q = sp <= 0.001f ? 1.0f : p0[i][3] * 0.9f / sp;
        if (q < t)
            t = q;
    }
    if (dt < t)
        t = dt;
    for (k = 0;;) {
        int tooFar = 0;
        stateLoad(c, &s0);
        integrate(c, t, nC, pw);
        carPhysMatrix(c, m);
        collPoints(c, m, p1);
        for (i = 0; i < n && !tooFar; i++) {
            float d[3] = {p0[i][0] - p1[i][0], p0[i][1] - p1[i][1], p0[i][2] - p1[i][2]};
            tooFar = !(len3(d) <= p0[i][3] * 0.99f);
        }
        if (!tooFar)
            break;
        t *= 0.5f;
        if (++k > 9)
            break;
    }
    if (k == 10) {
        stateLoad(c, &s0);
        t = 0.0f;
    }
    return t;
}

/* @ 0x4f03e0  back to s0 and forward to the last time without a contact (5 halvings, the 0.8 / 0.5 mixes); the
 * contacts there grown by 0.006 */
static float impactTime(CARPHYS *c, const CARSTATE *s0, float dt, int nC, const CARCONTACT *pw, CARCONTACT *ct,
                        int *n)
{
    float ok = 0.0f, f = 0.8f;
    int k, found = 0;
    *n = 0;
    for (k = 0; k < 5; k++) {
        float t = ok * f + (1.0f - f) * dt;
        CARCONTACT tmp[MAXC];
        int m;
        stateLoad(c, s0);
        integrate(c, t, nC, pw);
        if (!contactQuery(c, 0.0f, CT_ALL, 0, tmp, MAXC, &m, NULL)) {
            ok = t;
            if (contactQuery(c, 0.006f, CT_ALL, 1, ct, MAXC, n, NULL)) {
                found = 1;
                break;
            }
            f = 0.5f;
        } else {
            f = 0.8f;
            dt = t;
        }
    }
    stateLoad(c, s0);
    integrate(c, ok, nC, pw);
    if (!found)
        contactQuery(c, 0.006f, CT_ALL, 1, ct, MAXC, n, NULL);
    return ok;
}

/* @ 0x4f06d0  one friction impulse: at the first body (not wheel) contact, against its sliding, at most 10 dt */
static void friction(CARPHYS *c, int n, const CARCONTACT *ct, float dt)
{
    int i;
    for (i = 0; i < n; i++) {
        float v[3], vn, t[3], l, mag, J[3], r[3], L[3];
        if (ct[i].wheel)
            continue;
        rbPointVelocity(&c->rb, ct[i].point, v);
        vn = v[1] * ct[i].normal[1] + v[0] * ct[i].normal[0] + v[2] * ct[i].normal[2];
        t[0] = v[0] - ct[i].normal[0] * vn, t[1] = v[1] - ct[i].normal[1] * vn, t[2] = v[2] - ct[i].normal[2] * vn;
        l = len3(t);
        if (l < 1e-6f)
            continue;
        norm3(t);
        mag = dt * 10.0f;
        if (mag < 0.0f)
            mag = 0.0f;
        else if (l < mag)
            mag = l;
        mag = -mag;
        J[0] = mag * t[0], J[1] = t[1] * mag, J[2] = t[2] * mag;
        r[0] = ct[i].point[0] - c->rb.pos[0], r[1] = ct[i].point[1] - c->rb.pos[1];
        r[2] = ct[i].point[2] - c->rb.pos[2];
        L[0] = J[2] * r[1] - J[1] * r[2];
        L[1] = r[2] * J[0] - J[2] * r[0];
        L[2] = J[1] * r[0] - r[1] * J[0];
        rbAddImpulse(&c->rb, J, L);             /* 0x4756c0 */
        return;
    }
}

/* @ 0x4f58e0  the momenta limited: |P| to maxImpLinear * mass, |L| to maxImpAng */
static void limitMomentum(CARPHYS *c)
{
    RBODY *b = &c->rb;
    float k = g_maxImpLinear * b->mass;
    if (k < len3(b->P)) {
        norm3(b->P);
        k = g_maxImpLinear * b->mass;
        b->P[0] = k * b->P[0], b->P[1] = k * b->P[1], b->P[2] = k * b->P[2];
    }
    if (g_maxImpAng < len3(b->L)) {
        norm3(b->L);
        b->L[0] = g_maxImpAng * b->L[0], b->L[1] = g_maxImpAng * b->L[1], b->L[2] = g_maxImpAng * b->L[2];
    }
}

/* @ 0x4f5b10  the resting timers; any steering, driving or jumping key resets them */
static void restTimers(CARPHYS *c, float dt)
{
    const RBODY *b = &c->rb;
    float v, sv = len3(b->vel), sp = len3(b->P);
    if ((c->ctrl[CTRL_FORW].flags & 1) || (c->ctrl[CTRL_JUMP].flags & 1) || (c->ctrl[CTRL_LEFT].flags & 1) ||
        (c->ctrl[CTRL_RIGHT].flags & 1) || (c->ctrl[CTRL_BACK].flags & 1)) {
        c->still = c->slow = 0.0f;
        c->sinceContact = 2e6f;
        c->nearGround = 0.0f;
    }
    v = sv <= sp ? sp : sv;
    if (v < 0.3611111f)
        c->slow += dt;
    else
        c->slow = 0.0f;
    if (len3(b->omega) < 1.0f)
        c->still += dt;
    else
        c->still = 0.0f;
    c->sinceContact += dt;
    if (c->sinceContact < 0.1f)
        c->nearGround += dt;
    else
        c->nearGround = 0.0f;
}

/* the condition of 0x4f6780: slow and hardly turning for 2 s, on the ground for 1 s */
int carPhysAtRest(const CARPHYS *c)
{
    return c->slow > 2.0f && c->still > 2.0f && c->nearGround > 1.0f;
}

/* ---- the roll-over recovery (0x5091f0) ---- */

/* @ 0x509430  slow (|v| <= 0.8, and <= 200), the nose within 30 degrees of the horizontal (unless the z axis is
 * vertical) and the y axis at least 70 degrees from the world up made perpendicular to z (0x4159b0): on the side or
 * the roof */
static int flipCondition(const CARPHYS *c)
{
    float m[16], y[3], z[3], h[3], p[3], l;
    const float *v = c->rb.vel;
    double s = sqrt(((double)v[2] * v[2] + (double)v[1] * v[1]) + (double)v[0] * v[0]), lh;
    carPhysMatrix(c, m);                        /* the object's matrix +0xf8 */
    mtxGetAxisY(m, y);                          /* 0x40cbd0 */
    mtxGetAxisZ(m, z);                          /* 0x40cbf0 */
    if (!(s <= 0.8f) || !(s <= 200.0f))
        return 0;
    h[0] = z[0], h[1] = 0.0f, h[2] = z[2];
    lh = sqrt((double)z[2] * z[2] + (double)z[0] * z[0]);
    l = (float)lh;
    if (l >= 1e-06f) {
        if (fabs((double)l - 1.0) >= 1e-06f) {
            double k = 1.0 / (double)l;
            h[0] = (float)(z[0] * k);
            h[2] = (float)(z[2] * k);
        }
        if (vecAngle(z, h) > 30.0f)             /* 0x410130 */
            return 0;
    }
    vecPerpTo(z, s_up, p);                      /* 0x4159b0 */
    return vecAngle(y, p) >= 70.0f;
}

/* @ 0x509320  with the condition and Left (else Right) held: the torque about the car's z axis, (clamp(value, 0, 1)
 * + 1) * momentFloorBackABS, negative for Left; 1 then, else 0 and no torque */
static int flipTorque(const CARPHYS *c, float *t)
{
    float m[16], z[3], v = 0.0f, sign = 0.0f;
    double k;
    int on = 0;
    t[0] = t[1] = t[2] = 0.0f;
    if (!flipCondition(c))
        return 0;
    carPhysMatrix(c, m);
    mtxGetAxisZ(m, z);
    if (c->ctrl[CTRL_LEFT].flags & 1)
        v = c->ctrl[CTRL_LEFT].value, sign = -1.0f, on = 1;
    else if (c->ctrl[CTRL_RIGHT].flags & 1)
        v = c->ctrl[CTRL_RIGHT].value, sign = 1.0f, on = 1;
    if (on)
        v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    k = ((double)v + 1.0) * g_momentFloorBackABS * sign;
    t[0] = (float)(z[0] * k);
    t[1] = (float)(z[1] * k);
    t[2] = (float)(z[2] * k);
    return on;
}

/* @ 0x4f5700 with the derivative 0x5095d0  one Euler step of the state with only the recovery's torque: d pos = v,
 * d quat = 1/2 (0, w) q, d P = 0, d L = the torque (0x509320 again; nothing moves when it declines) */
static void flipIntegrate(CARPHYS *c, const CARSTATE *s0, float dt, CARSTATE *out)
{
    const RBODY *b = &c->rb;
    float T[3], wq[4], dq[4];
    int i;
    *out = *s0;
    if (!flipTorque(c, T))
        return;
    wq[0] = 0.0f, wq[1] = b->omega[0], wq[2] = b->omega[1], wq[3] = b->omega[2];
    quatMul(wq, b->quat, dq);                   /* 0x4079f0, then 0x407990 (0.5) */
    for (i = 0; i < 3; i++)
        out->rb.pos[i] = dt * b->vel[i] + s0->rb.pos[i];
    for (i = 0; i < 4; i++)
        out->rb.quat[i] = dt * (dq[i] * 0.5f) + s0->rb.quat[i];
    for (i = 0; i < 3; i++) {
        out->rb.P[i] = dt * 0.0f + s0->rb.P[i];
        out->rb.L[i] = dt * T[i] + s0->rb.L[i];
    }
}

/* @ 0x5091f0  the recovery: +4 = 0; when 0x509320 gives a torque, +4 = 1 and the car takes one step turned by it alone;
 * where a sphere then touches the level (0x4eff30, all spheres, tolerance 0) it is tried 0.009 higher and then
 * 0.018 higher, the last without a test (the original's loop ends before it), and with no free place the saved state
 * comes back and +4 = 0. With +4 = 1 the step 0x4f5fc0 does nothing else. */
static void flipBack(CARPHYS *c, float dt)
{
    static const float lift = 0.009000000543892384f;   /* [0x554ab8] 0x3c1374bd */
    CARSTATE s0, out, up;
    CARCONTACT ct[MAXC];
    float T[3];
    int i, n;
    c->flipping = 0;
    if (!flipTorque(c, T))
        return;
    c->flipping = 1;
    stateSave(c, &s0);                          /* 0x4f52f0 */
    flipIntegrate(c, &s0, dt, &out);            /* 0x4f56c0 */
    stateLoad(c, &out);                         /* 0x4f5400 */
    for (i = 1; i < 3; i++) {
        if (!contactQuery(c, 0.0f, CT_ALL, 0, ct, MAXC, &n, NULL))
            return;
        up = out;
        up.rb.pos[1] = (float)((double)i * lift + out.rb.pos[1]);
        stateLoad(c, &up);
    }
    stateLoad(c, &s0);
    c->flipping = 0;
}

static void setInstMatrix(CARPHYS *c);

/* @ 0x508ca0 -> 0x508cc0 -> 0x508d50 (checkpoint -1)  the car put back after 5 stuck steps. The original: when
 * the race has checkpoints and the racer has not passed one yet (0x4ea290's count < 1), the state saved by the
 * reset 0x4f2910 after its settling (car data + 0xa8) is loaded (0x4f5400); otherwise the momenta are cleared and
 * the car is set 2 above the last passed checkpoint (0x4ea030, 0x4e9a00), or 0.6 above the ground found by a ray
 * 10 down from there (0x455890), facing the checkpoint's direction (0x4e9aa0, 0x408760).
 * The rest of 0x508cc0 (the camera snap 0x4873c0 / 0x500910, the sound A_CP 0x25f, an AI car's 0x4fdb40 /
 * 0x4fdb00, the racer's flag 0x4e9fd0 and the position copy to car data + 0x5d2c) is done by the car's owner when
 * it sees `resets` change (src\game\racers.c). The stuck counter (+0x5ca4) is not cleared here; the next free step
 * does it.
 * Rebuild only: a car without a race handle (c->race, during the reset's settling before the racer records exist)
 * takes the start state. */
static void carPlaceAtCheckpoint(CARPHYS *c)       /* 0x508d50 (car, -1) */
{
    static const float down[3] = {0.0f, -1.0f, 0.0f};   /* 0x55e9d0 */
    static const float zero[3] = {0.0f, 0.0f, 0.0f};    /* 0x70c998 */
    float pos[3] = {0.0f, 0.0f, 0.0f}, ax = 1.0f, az = 0.0f, dir[3], m[16], l;    /* ahead: 0x55e990 */
    const float *edge;
    COLLHIT hit;
    int lap = 0, cp;
    if (c->race && modeRespawnPoint(c->rb.pos, pos, dir)) {    /* (modern game modes without checkpoints: the
                                                                 * nearest point of the AI paths, src\modern\modeai.c) */
        memset(c->rb.P, 0, 12);
        memset(c->rb.L, 0, 12);
        cp = -1;
        goto place;
    }
    if (!c->race || (raceCpValid() && raceGetRacer(c->race, NULL, NULL, NULL, NULL, &lap) && lap < 1)) {
        stateLoad(c, &c->start);                        /* 0x4f5400(car, car data + 0xa8) */
        logLevel(5, "CAR: put back to the start state %.3f %.3f %.3f (0x508d50)\n", c->rb.pos[0], c->rb.pos[1],
                 c->rb.pos[2]);
        return;
    }
    memset(c->rb.P, 0, 12);                             /* car data + 0x58f8 */
    memset(c->rb.L, 0, 12);                             /* car data + 0x5904 */
    if (!raceCpValid())
        cp = -1;
    else {
        cp = raceLastCheckpoint(c->race);               /* 0x4ea030 */
        if (cp >= raceCpCount())
            cp = raceCpCount() - 1;
    }
    if (cp >= 0 && raceCpGet(cp, pos, NULL)) {
        int reverse = modeReverseCheckpoints();
        int segment = reverse ? (cp + raceCpCount() - 1) % raceCpCount() : cp;
        int edgeIndex = reverse ? raceCpEdgeCount(segment) - 1 : 0;
        edge = edgeIndex >= 0 ? raceCpEdge(segment, edgeIndex) : NULL;
        if (edge) {
            float sign = reverse ? -1.0f : 1.0f;
            ax = pos[0] + sign * edge[3];
            az = pos[2] + sign * edge[5];
        }
    }
    dir[0] = ax - pos[0];
    dir[1] = 0.0f;
    dir[2] = az - pos[2];
    l = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
    if (l < 1e-6f)
        dir[0] = 0.0f, dir[1] = 0.0f, dir[2] = 1.0f;    /* 0x55e9b0 */
    else if (fabsf(l - 1.0f) >= 1e-6f) {
        dir[0] = dir[0] * (1.0f / l);
        dir[2] = dir[2] * (1.0f / l);
    }
place:
    pos[1] = pos[1] + 2.0f;
    if (collRay(g_scene, pos, down, 10.0f, COLLQ_NO_INST, &hit))    /* 0x455890, flags 4 */
        pos[1] = hit.point[1] + 0.6f;
    mtxFromDir(pos, dir, m);                            /* 0x408760 */
    rbSetFromMatrix(&c->rb, m, zero);                   /* 0x44c8e0 / 0x474f70 */
    rbIntegrateMomentum(&c->rb, 0.0f);                  /* (the rebuild keeps the velocities with the state) */
    logLevel(5, "CAR: put back at checkpoint cp_%i: %.3f %.3f %.3f facing %.3f %.3f (0x508d50)\n", cp + 1,
             c->rb.pos[0], c->rb.pos[1], c->rb.pos[2], dir[0], dir[2]);
}

static const char *s_resetWhy = "stuck";    /* rebuild only (modern game modes): the next reset's cause */

/* rebuild only (modern game modes, not in the original): the cause of the next reset, as the callers outside the
 * step name it ("water", "bounds", "zone", "timed", "key", "flip", "aiemu", "race", "mode"; a reset of the step
 * itself is "stuck") */
void carPhysResetReason(const char *why)
{
    s_resetWhy = why ? why : "stuck";
}

static void carReset(CARPHYS *c)
{
    const char *why = s_resetWhy;
    s_resetWhy = "stuck";
    if (c->race && modeRespawnBlocked(c->race->index, why))
        return;                             /* (modern game modes: respawn = false, the mode's script decides) */
    carPlaceAtCheckpoint(c);
    airTrickCancel(c);                      /* (modern air tricks: no landing) */
    c->resets++;
    /* (modern [Gameplay] ResetReleasesGrab, default 1, added 2026-12-07 at the user's wish: the original leaves the car
     * held by the walker that grabbed it (+0xe828), so the hand takes it back from the checkpoint and the camera,
     * snapped there with the grab's zero records, is thrown into the sky. Now the reset lets the car go: not held,
     * not carried, the grab's time as after the physics reset (2e6: the normal camera); people.c's walker sees it
     * and lets go of its hand. 0: the original.) */
    if (c->grabbed && g_modern.resetReleasesGrab) {
        c->grabbed = 0;
        c->carried = 0;
        c->grabTime = 2000000.0f;
        c->throwTime = 0.0f;
    }
}

static void setInstMatrix(CARPHYS *c)
{
    float m[16];
    carPhysMatrix(c, m);
    if (c->inst) {
        memcpy(c->inst->matrix, m, sizeof(m));
        instMark(c->inst, 0x144);
    }
}

/* @ 0x508ca0  the car put back at its last checkpoint (or its start state), for the callers outside the step:
 * the level's bounds 0x5082d0 */
void carPhysResetToCheckpoint(CARPHYS *c)
{
    carReset(c);
    setInstMatrix(c);
}

/* rebuild only (the developer mode's noclip / tp / cp, src\modern\devmode.c): the car set at pos facing the
 * heading (yaw degrees about the world's y from +z towards +x, pitch degrees up), its momenta, force and torque
 * cleared */
void carPhysDevPlace(CARPHYS *c, const float *pos, float yaw, float pitch)
{
    RBODY *b = &c->rb;
    float m[16], dir[3], off[3], up[3];
    double y = yaw * 0.017453292519943295, p = pitch * 0.017453292519943295;
    memset(b->omega, 0, 12), memset(b->vel, 0, 12);
    memset(b->L, 0, 12), memset(b->P, 0, 12);
    memset(b->torque, 0, 12), memset(b->force, 0, 12);
    airTrickCancel(c);                          /* (modern air tricks: no landing) */
    dir[0] = (float)(sin(y) * cos(p)), dir[1] = (float)sin(p), dir[2] = (float)(cos(y) * cos(p));
    up[0] = (float)(-sin(y) * sin(p)), up[1] = (float)cos(p), up[2] = (float)(-cos(y) * sin(p));
    mtxFromAxes(pos, NULL, up, dir, m);
    off[0] = 0.0f, off[1] = c->cm, off[2] = 0.0f;
    rbSetFromMatrix(b, m, off);
    rbIntegrateMomentum(b, 0.0f);
    c->stuck = 0;
    c->slow = c->still = 0.0f;
    setInstMatrix(c);
}

/* rebuild only (developer mode, the command push): the car given kmh along its heading (its momentum) */
void carPhysDevPush(CARPHYS *c, float kmh)
{
    RBODY *b = &c->rb;
    float m[16], z[3], v = kmh / 3.6f;
    carPhysMatrix(c, m);
    mtxGetAxisZ(m, z);
    b->P[0] = b->mass * v * z[0], b->P[1] = b->mass * v * z[1], b->P[2] = b->mass * v * z[2];
    rbIntegrateMomentum(b, 0.0f);
    c->stuck = 0;
    c->slow = c->still = 0.0f;
}

/* rebuild only: the heading of the car's matrix (yaw / pitch degrees as carPhysDevPlace takes them) */
void carPhysDevHeading(const CARPHYS *c, float *yaw, float *pitch)
{
    float m[16], z[3];
    carPhysMatrix(c, m);
    mtxGetAxisZ(m, z);
    *yaw = (float)(atan2(z[0], z[2]) * 57.29577951308232);
    *pitch = (float)(asin(z[1] < -1.0f ? -1.0f : z[1] > 1.0f ? 1.0f : z[1]) * 57.29577951308232);
}

/* @ 0x4f6c60  the reset by hand: 0x508ca0(car, -1), and the Reset action's timer (+0x44d0) starts again */
static void resetByHand(CARPHYS *c)
{
    carPhysResetReason(s_resetWhy[0] == 'f' ? "flip" : "key");     /* (modern game modes: the cause) */
    carReset(c);
    c->resetTime = 0.0f;
    setInstMatrix(c);
}

/* @ 0x4f6c60  (the pause menu's "Reset to track", 0x4c7790) */
void carPhysResetByHand(CARPHYS *c)
{
    if (c)
        resetByHand(c);
}

/* @ 0x4f6c90 (the Reset action's part; the player's car only)  + 0x44d0 += dt; Reset held more than 1 s after the
 * last one -> 0x4f6c60. In the ghost / network races (0x149a710 & 0xc0) the original calls 0x4f6b50 instead: then
 * nothing is done here and 1 is returned (the caller, src\game\racers.c, runs 0x4f6b50). */
int carPhysResetKey(CARPHYS *c, float dt)
{
    if (c->mode != 0 || !c->inst)
        return 0;
    c->resetTime = dt + c->resetTime;
    if ((c->ctrl[CTRL_RESET].flags & 1) && c->resetTime > 1.0f) {
        if (g_gameFlags & 0xc0)
            return 1;
        resetByHand(c);
    }
    return 0;
}

/* @ 0x508770  a car lying on its side or roof is set upright where it is: the velocities, momenta, force and
 * torque cleared; the matrix from the instance's position, the world up and the horizontal part of the view
 * direction of the camera the car owns (0x4873c0 / 0x406660; without one the car's z axis; (0, 0, 1) when that is
 * vertical) through 0x408460; then up to 10 times a sphere of 0.5 at the position against the level (0x454970,
 * flags 4) pushes the position out to 0.5 + 1e-6 from the hit point. When one of the car's sphere centres crossed
 * a face on the way from the old to the new place (0x4f5f60) the car is reset instead (0x4f6c60). */
void carPhysPutBack(CARPHYS *c)
{
    static const float zAxis[3] = {0.0f, 0.0f, 1.0f};  /* 0x55e9b0 */
    RBODY *b = &c->rb;
    R3D_CAMERA *view;
    float m[16], p0[20][4], p1[20][4], pos[3], dir[3], off[3], l;
    int n, i;
    carPhysMatrix(c, m);                                /* (the instance's matrix, obj + 0xf8) */
    n = collPoints(c, m, p0);
    airTrickCancel(c);                                  /* (modern air tricks: no landing) */
    memset(b->omega, 0, 12), memset(b->vel, 0, 12);
    memset(b->L, 0, 12), memset(b->P, 0, 12);
    memset(b->torque, 0, 12), memset(b->force, 0, 12);
    mtxGetPos(m, pos);
    view = c->owner ? viewFindByOwner(c->owner) : NULL;
    if (view)
        camGetDir(view, dir);
    else
        mtxGetAxisZ(m, dir);
    dir[1] = 0.0f;
    l = sqrtf(dir[2] * dir[2] + dir[0] * dir[0]);
    if (l < 1e-6f)
        memcpy(dir, zAxis, 12);
    else if (fabsf(l - 1.0f) >= 1e-6f) {
        float k = 1.0f / l;
        dir[0] *= k, dir[2] *= k;
    }
    mtxFromAxes(pos, NULL, s_up, dir, m);
    for (i = 0; i < 10; i++) {
        COLLHIT h;
        float d[3], dl, push;
        if (!collSphere(g_scene, pos, 0.5f, COLLQ_NO_INST, 0.0f, 0.0f, 1, &h))
            break;
        d[0] = pos[0] - h.point[0], d[1] = pos[1] - h.point[1], d[2] = pos[2] - h.point[2];
        dl = len3(d);
        norm3(d);
        push = (0.5f - dl) + 1e-6f;
        pos[0] = push * d[0] + pos[0];
        pos[1] = d[1] * push + pos[1];
        pos[2] = d[2] * push + pos[2];
    }
    mtxTranslate(m, pos[0], pos[1], pos[2], MTX_SET);   /* 0x44c8a0 */
    off[0] = 0.0f, off[1] = c->cm, off[2] = 0.0f;       /* 0x4f12c0 */
    rbSetFromMatrix(b, m, off);                         /* 0x474f70 */
    rbIntegrateMomentum(b, 0.0f);                       /* (the rebuild keeps the world inertia with the state) */
    carPhysMatrix(c, m);
    collPoints(c, m, p1);
    logLevel(5, "CAR: put back on its wheels at %.3f %.3f %.3f (0x508770)\n", b->pos[0], b->pos[1], b->pos[2]);
    if (spheresCross(n, p0, p1)) {
        carPhysResetReason("flip");     /* (modern game modes: the cause) */
        resetByHand(c);
    } else
        setInstMatrix(c);
}

/* @ 0x4f3cf0  the jump (the player's car only, once a frame from 0x4f6c90): + 0x6d4 += dt; from 0.5 s after the
 * last jump a new press of Jump (the latch + 0x123a0 is cleared while the key is up) is taken. A car whose up axis
 * is more than 80 degrees from the world's and whose body spheres touch the level (0x4eff30, 0.006, mode 1) is put
 * back on its wheels (0x508770; the latch is cleared again, so holding the key repeats it). Otherwise, with a wheel
 * sphere touching (mode 0): P += the car's up axis x 3 x mass (the Buggy 3.3), L's y x 1.5, and the timer restarts. */
void carPhysJump(CARPHYS *c, float dt)
{
    CARCONTACT ct[MAXC];
    float m[16], up[3], k;
    int n;
    c->jumpTime = dt + c->jumpTime;
    if (c->jumpTime < 0.5f || c->mode != 0 || !c->inst)
        return;
    if (!(c->ctrl[CTRL_JUMP].flags & 1))
        c->jumpLatch = 0;
    if (c->jumpLatch || !(c->ctrl[CTRL_JUMP].flags & 1))
        return;
    c->jumpLatch = 1;
    carPhysMatrix(c, m);
    mtxGetAxisY(m, up);                                 /* 0x40cbd0 of obj + 0xf8 */
    if (vecAngle(up, s_up) > 80.0f) {                   /* 0x410130 */
        if (contactQuery(c, 0.006f, CT_BODY, 0, ct, MAXC, &n, NULL))
            carPhysPutBack(c);
        c->jumpLatch = 0;
        return;
    }
    if (!contactQuery(c, 0.006f, CT_WHEELS, 0, ct, MAXC, &n, NULL))
        return;
    k = (c->model == 1 ? 3.3000002f : 3.0f) * c->rb.mass;      /* [0x5549ac] / [0x5543f4] */
    c->rb.P[0] = up[0] * k + c->rb.P[0];
    c->rb.P[1] = up[1] * k + c->rb.P[1];
    c->rb.P[2] = up[2] * k + c->rb.P[2];
    c->rb.L[1] = c->rb.L[1] * 1.5f;
    c->jumpTime = 0.0f;
}

/* @ 0x4f7010 (the booster's part, the player's car)  0x4f3970 with "Boost and Forw held"; the caller runs it only
 * while the race runs (0x4f3970's test of the controller state). (0x4f3450, called after it at 0x4f71ca, only
 * records the car's x / z step length and the frame time into the debug tables 0x14b14fc / 0x14bb13c, at most
 * 10000 entries: not an effect, not rebuilt. The booster has no flames; its visible effect is the exhaust.) */
void carPhysBoost(CARPHYS *c, float dt)
{
    int on = (c->ctrl[CTRL_BOOST].flags & 1) && (c->ctrl[CTRL_FORW].flags & 1);
    if (c->mode != 0)
        return;
    /* (modern [Gameplay] BoostNeedsThrottle, default 1, added 2026-12-07 at the user's wish: the original fires the
     * booster on any Forw flag, so a barely touched analogue throttle, or Forw held together with Brake / Back, burns
     * the charge with the car standing still; the booster now needs a real throttle (over 0.1) and neither Brake
     * nor Back held. 0: the original.) */
    if (on && g_modern.boostNeedsThrottle &&
        (fabsf(c->ctrl[CTRL_FORW].value) <= 0.1f || (c->ctrl[CTRL_BRAKE].flags & 1) || (c->ctrl[CTRL_BACK].flags & 1)))
        on = 0;
    boostStep(&c->boost, g_carEngine, carPhysProfile(c), c->booster, on, dt);
}

/* @ 0x4f5fc0  one step of the car (F-P06) */
void carPhysStep(CARPHYS *c, float dt)
{
    float left = dt;
    int iter = 0, i;
    if (devNoclipStep(c, dt)) {                 /* (modern developer mode: the noclip flight, no physics) */
        airTrickCancel(c);
        return;
    }
    flipBack(c, dt);                            /* 0x5091f0 */
    if (c->flipping) {
        airTrickCancel(c);                      /* (modern air tricks: the recovery is no landing) */
        setInstMatrix(c);
        if (c->logged)
            physLogLine(c, 1, 0, dt, dt, 0, NULL, 0, 0, NULL);
        return;
    }
    if (dt <= 0.0f)                             /* (the rebuild's guard; the original has none) */
        return;
    c->throwTime = dt + c->throwTime;           /* 0x4f6006 .. : car data + 0xe834 / + 0xe830 */
    c->grabTime = dt + c->grabTime;
    if (c->grabbed)                             /* + 0xe828: held by a walker (people.c), its hand places the car */
        return;
    restTimers(c, dt);
    if (carPhysAtRest(c)) {                     /* 0x4f6780: at rest, the momenta cleared */
        CARCONTACT ct[MAXC];
        int n;
        memset(c->rb.P, 0, 12), memset(c->rb.vel, 0, 12);
        memset(c->rb.L, 0, 12), memset(c->rb.omega, 0, 12);
        if (contactQuery(c, 0.03f, CT_ALL, 0, ct, MAXC, &n, NULL))
            c->sinceContact = 0.0f;
        if (c->logged)
            physLogLine(c, 2, 0, dt, 0.0f, 0, NULL, 0, 0, NULL);
        return;
    }
    while (left > 0.0001f && ++iter <= 3) {
        CARSTATE s0;
        CARCONTACT pw[6], ct[MAXC], firstHit;
        float used;
        int nC = 0, collided = 0, above = 0, n = 0, nh = 0;
        limitMomentum(c);
        if (contactQuery(c, 0.006f, CT_WHEELS, 0, ct, MAXC, &nC, pw) && nC > 0)    /* 0x4f03a0 */
            c->sinceContact = 0.0f;                                 /* 0x4f5af0 */
        if (iter == 1)                          /* (rebuild only, for the scripts: the time without a wheel contact) */
            c->noWheelTime = nC > 0 ? 0.0f : c->noWheelTime + dt;
        if (iter == 1)                          /* (modern added cars: a jet car's attitude in the air) */
            jetStabilize(c, dt, nC);
        airTrickContact(c, nC);                 /* (modern air tricks: the take-off / touchdown, src\modern\airtrick.c) */
        if (iter == 1)
            airTrickInput(c, dt, nC);           /* (modern air tricks: Jump held in the air, airTricks modes only) */
        stateSave(c, &s0);
        used = safeStep(c, left, nC, pw);
        if (used < 0.0f)
            used = 0.0f;
        else if (used > left)
            used = left;
        if (contactQuery(c, 0.0f, CT_BODY, 0, ct, MAXC, &n, NULL))
            collided = 1;
        else if (suspension(c, used, 0, &above) && contactQuery(c, 0.0f, CT_WHEELS, 0, ct, MAXC, &n, NULL))
            collided = 1;
        if (collided && n > 0)                  /* 0x4f624c: the contact log, list 1 the body's, 0 the wheels' */
            hitLogAdd(c, !ct[0].wheel, n, ct);
        c->onGround = !above;
        c->airTime += used;
        if (collided && c->logged && n > 0)     /* (PHYSLOG: what the step ran into) */
            firstHit = ct[0];
        if (collided) {
            CARCONTACT hit[MAXC];
            c->onGround = 0;
            c->airTime = 0.0f;
            used = impactTime(c, &s0, used, nC, pw, hit, &nh);
            if (nh > 0) {
                float v0[3];
                memcpy(v0, c->rb.vel, sizeof(v0));
                friction(c, nh, hit, used);
                contactSolve(nh, hit, 0, NULL);             /* 0x4f08a0 */
                /* (modern) the pad's rumble: the level contact's speed change in km/h */
                v0[0] -= c->rb.vel[0], v0[1] -= c->rb.vel[1], v0[2] -= c->rb.vel[2];
                padContact(c, hit[0].wheel ? PADHIT_GROUND : PADHIT_WALL, len3(v0) * 3.6f);
                if (g_modern.padSpeaker) {      /* (PadSpeaker: against something upright, by body or wheel) */
                    int k;
                    for (k = 0; k < nh && fabsf(hit[k].normal[1]) >= 0.5f; k++)
                        ;
                    if (k < nh)
                        padSpeakerNote(c, PADHIT_WALL, len3(v0) * 3.6f);
                }
            }
            suspension(c, used, 1, NULL);
        }
        left -= used;
        c->time += used;
        airTrickAccum(c, used);                 /* (modern air tricks: the turns of the airtime) */
        if (c->crashLeft > 0.0f) {              /* 0x4f6340: the crash measure's sums of this pass */
            /* the original turns the body's angular velocity (car data + 0x58ec), then its velocity (+ 0x58e0),
             * into the car's frame with the instance's inverse matrix (obj + 0x138 after 0x448d50(obj, 0x40)):
             * out[i] = inv[0][i] w0 + inv[1][i] w1 + inv[2][i] w2. Here the inverse is the transpose of the
             * body's rotation (0x4f6850), which is what that matrix holds. */
            float m[16], l[3];
            int k;
            carPhysMatrix(c, m);
            for (k = 0; k < 3; k++) {
                l[k] = m[k * 4] * c->rb.omega[0];
                l[k] = l[k] + m[k * 4 + 1] * c->rb.omega[1] + m[k * 4 + 2] * c->rb.omega[2];
            }
            c->crashW[0] = l[0] * used + c->crashW[0];
            c->crashW[1] = l[1] * used + c->crashW[1];
            c->crashW[2] = l[2] * used + c->crashW[2];
            for (k = 0; k < 3; k++) {
                l[k] = m[k * 4] * c->rb.vel[0];
                l[k] = l[k] + c->rb.vel[1] * m[k * 4 + 1] + c->rb.vel[2] * m[k * 4 + 2];
            }
            c->crashV[0] = l[0] * used + c->crashV[0];
            c->crashV[1] = l[1] * used + c->crashV[1];
            c->crashV[2] = l[2] * used + c->crashV[2];
        }
        for (i = 0; i < c->nWheels; i++)                            /* 0x4fbfd0 */
            c->w[i].s2 = c->w[i].radius * 0.02f;
        if (c->logged)
            physLogLine(c, 0, iter, dt, used, nC, pw, collided, nh, collided && n > 0 ? &firstHit : NULL);
    }
    if (left <= dt * 0.95f)
        c->stuck = 0;
    else {                                      /* lifted by 2^stuck * 3 mm, or lowered 15 mm, where it is free */
        CARSTATE s, s2;
        CARCONTACT ct[MAXC];
        int n;
        stateSave(c, &s);
        s2 = s;
        s2.rb.pos[1] = (float)(pow(2.0, c->stuck) * 0.003) + s.rb.pos[1];
        stateLoad(c, &s2);
        if (contactQuery(c, 0.0f, CT_ALL, 0, ct, MAXC, &n, NULL)) {
            s2.rb.pos[1] = s.rb.pos[1] - 0.015f;
            stateLoad(c, &s2);
            if (contactQuery(c, 0.0f, CT_ALL, 0, ct, MAXC, &n, NULL))
                stateLoad(c, &s);
        }
        if (++c->stuck > 5)
            c->stuck = 5;
    }
    if (c->stuck == 5 && !c->frozen)            /* 0x4f65f6: 0x508ca0(car, -1) */
        carReset(c);
    if (c->crashLeft > 0.0f) {                  /* 0x4f6617: the crash measure runs out */
        c->crashLeft = c->crashLeft - dt;
        if (c->crashLeft < 0.0f) {
            float k = 1.0f / (c->crashTotal - c->crashLeft), mean[3];
            COLLOBJ *act = collActiveCar(0);    /* 0x4f5ff7: player 0's active car, the one that scores */
            int grade;
            mean[0] = k * c->crashW[0];
            mean[1] = k * c->crashW[1];
            mean[2] = k * c->crashW[2];
            if (act && (grade = carPhysCrashGrade(mean)) != 0)
                racerHitAward(act, grade == 2); /* 0x4f6738 .. 0x4f676e */
        }
    }
    setInstMatrix(c);
}

/* @ 0x4f5fc0 (0x4f66a4 .. 0x4f6736)  the crash measure's verdict from the mean car-local angular velocity of the
 * car that was hit: "Great hit!" (2) when |x| > 3 or |z| > 5 or the length > 7; else "Hit!" (1) unless |x| <= 0.8
 * and |z| <= 1 and the length <= 2 (0) */
int carPhysCrashGrade(const float *mean)
{
    float ax = (float)fabs(mean[0]), az, len;
    if (ax > 3.0f)
        return 2;
    az = (float)fabs(mean[2]);
    if (az > 5.0f)
        return 2;
    len = (float)sqrt(mean[1] * mean[1] + mean[2] * mean[2] + mean[0] * mean[0]);
    if (len > 7.0f)
        return 2;
    if (ax > 0.8f || az > 1.0f || len > 2.0f)
        return 1;
    return 0;
}

/* ---- the PHYSLOG diagnostic (rebuild only) ---- */

static const char s_physLogHead[] =
    "frame,gtime,ptime,step,kind,pass,dt_step,dt_pass,frozen,keys,steer_deg,nrows,"
    "r0_wheel,r0_braw,r0_b,r0_x,r0_clamp,r0_nx,r0_ny,r0_nz,r1_wheel,r1_braw,r1_b,r1_x,r1_clamp,r1_nx,r1_ny,r1_nz,"
    "onground,collided,nwc,nhit,s0,s1,s2,s3,pw0,pw1,pw2,pw3,surf0,surf1,surf2,surf3,"
    "speed,w_roll,w_pitch,w_yaw,com_x,com_y,com_z,tilt_deg,stuck,hit_mesh,hit_face,hit_wheel,resets,carhits\n";

void carPhysLogOpen(void)
{
    char path[MAX_PATH];
    carPhysLogClose();
    if (!platGetEnv("RCCARSRE_PHYSLOG", path, sizeof(path)) || !path[0])
        return;
    s_physLog = fopen(path, "w");
    if (!s_physLog) {
        logLevel(2, "PHYSLOG: can't open %s\n", path);
        return;
    }
    fputs(s_physLogHead, s_physLog);
    s_physLogFlush = platTickCount();
    s_physLogStep = 0;
    s_physLogTime = 0.0;
    logLevel(5, "PHYSLOG: %s\n", path);
}

void carPhysLogClose(void)
{
    if (!s_physLog)
        return;
    fclose(s_physLog);
    s_physLog = NULL;
}

/* one line: kind 0 a pass of the step (its tyre rows from the pass's last force evaluation), 1 a step taken by the
 * recovery 0x5091f0, 2 a step at rest (0x4f6780); the wheels' contacts (pw*, surf*: 0x535130, -1 without one) are
 * the pass's query 0x4f03a0; the rest is the state after the pass. hit_mesh / hit_face / hit_wheel: the first
 * contact of the query that made the pass a collision (the body spheres' 0x4eff30, else the wheels' after the
 * suspension): the level mesh's name, its face, 1 for a wheel sphere; resets: the stuck resets so far; carhits:
 * the car-car responses (0x533b00) the car has taken so far */
static void physLogLine(CARPHYS *c, int kind, int pass, float dtStep, float dtPass, int nC, const CARCONTACT *pw,
                        int collided, int nHit, const CARCONTACT *first)
{
    const RBODY *b = &c->rb;
    float m[16], *x = &m[0], *y = &m[4], *z = &m[8];
    unsigned keys = 0;
    int i, r;
    DWORD now;
    if (!s_physLog)
        return;
    if (pass <= 1) {                            /* a new step */
        s_physLogStep++;
        s_physLogTime += dtStep;
    }
    carPhysMatrix(c, m);
    keys |= c->ctrl[CTRL_LEFT].flags & 1 ? 1u : 0u;
    keys |= c->ctrl[CTRL_RIGHT].flags & 1 ? 2u : 0u;
    keys |= c->ctrl[CTRL_FORW].flags & 1 ? 4u : 0u;
    keys |= c->ctrl[CTRL_BACK].flags & 1 ? 8u : 0u;
    keys |= c->ctrl[CTRL_JUMP].flags & 1 ? 16u : 0u;
    keys |= c->ctrl[CTRL_BRAKE].flags & 1 ? 32u : 0u;
    fprintf(s_physLog, "%u,%.4f,%.5f,%u,%i,%i,%.6g,%.6g,%i,%u,%.4f,%i", g_gmp.frames, g_gmp.time, s_physLogTime,
            s_physLogStep, kind, pass, dtStep, dtPass, c->frozen, keys, c->steer, kind ? 0 : s_diag.nRows);
    for (r = 0; r < 2; r++) {
        if (kind == 0 && r < s_diag.nRows)
            fprintf(s_physLog, ",%i,%.6g,%.6g,%.6g,%i,%.5f,%.5f,%.5f", s_diag.wheel[r], s_diag.bRaw[r], s_diag.b[r],
                    s_diag.x[r], s_diag.clamp[r], s_diag.normal[r][0], s_diag.normal[r][1], s_diag.normal[r][2]);
        else
            fputs(",,,,,,,,", s_physLog);
    }
    fprintf(s_physLog, ",%i,%i,%i,%i", c->onGround, collided, nC, nHit);
    for (i = 0; i < 4; i++)
        fprintf(s_physLog, ",%.5f", i < c->nWheels ? c->w[i].s : 0.0f);
    for (i = 0; i < 4; i++)
        fprintf(s_physLog, ",%i", pw && i < c->nWheels ? pw[i].valid : 0);
    for (i = 0; i < 4; i++)
        fprintf(s_physLog, ",%i", pw && i < c->nWheels && pw[i].valid ? contactSurface(&pw[i]) : -1);
    fprintf(s_physLog, ",%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.3f,%i", len3(b->vel), dot3(b->omega, z),
            dot3(b->omega, x), dot3(b->omega, y), b->pos[0], b->pos[1], b->pos[2], angleDeg(y, s_up), c->stuck);
    if (first && first->hitObj)
        fprintf(s_physLog, ",%s,%i,%i,%i,%i\n", ((const R3DOBJ *)first->hitObj)->name, first->hitFace, first->wheel,
                c->resets, c->carHits);
    else
        fprintf(s_physLog, ",,,,%i,%i\n", c->resets, c->carHits);
    now = platTickCount();
    if (now - s_physLogFlush >= 1000) {
        fflush(s_physLog);
        s_physLogFlush = now;
    }
}

/* (rebuild only)  the present state becomes the start state the stuck reset reloads (car data + 0xa8) */
void carPhysSaveStart(CARPHYS *c)
{
    stateSave(c, &c->start);
}

/* the box of the car's tree in the car frame (0x450050) */
static void treeBox(R3DOBJ *o, const float *inv, float *box, int *any)
{
    R3DOBJ *ch;
    int i;
    if (!o)
        return;
    for (i = 0; i < o->nVerts && o->verts; i++) {
        float wp[3], p[3];
        int k;
        xform(o->world, o->verts[i], wp);
        xform(inv, wp, p);
        for (k = 0; k < 3; k++) {
            if (!*any || p[k] < box[k]) box[k] = p[k];
            if (!*any || p[k] > box[3 + k]) box[3 + k] = p[k];
        }
        *any = 1;
    }
    if ((ch = o->child) != NULL) {
        R3DOBJ *first = ch;
        do {
            treeBox(ch, inv, box, any);
            ch = ch->next;
        } while (ch && ch != first);
    }
}

/* @ 0x4f23e0  the body's mass (a value under 1e-6 counts as 1) spread over the box of the car's tree in the car
 * frame (0x450050 after the instance's updates 0x448d50 4 / 0x40): density = mass / the box's volume (the mass
 * itself when the volume is not over 1e-6), the box's inertia (0x4752b0), the Buggy's element [10] (+0x582c)
 * doubled, 1 / mass and the inverse inertia (0x40b1f0). Called by the reset 0x4f2910 and by the car-car response
 * 0x533b00 for a Hummer that hits another model. */
void carPhysRemass(CARPHYS *c, float mass)
{
    float inv[16], box[6] = {0};
    int any = 0;
    if (!c->inst || !c->inst->root)
        return;
    if (mass < 1e-6f)
        mass = 1.0f;
    instUpdate(c->inst, 5);
    if (!mtxInverse(c->inst->matrix, inv))
        return;
    treeBox(c->inst->root, inv, box, &any);
    if (any) {
        double vol = boxVolume(box);
        boxMass(box, vol > 1e-6 ? (float)(mass / vol) : mass, &c->rb.mass, c->rb.inertia);
    } else                          /* (rebuild only: a tree without vertices) */
        c->rb.mass = 1.0f, c->rb.inertia[0] = c->rb.inertia[5] = c->rb.inertia[10] = c->rb.inertia[15] = 1.0f;
    if (c->model == 1)
        c->rb.inertia[10] += c->rb.inertia[10];
    c->rb.invMass = 1.0f / c->rb.mass;
    mtxInverse(c->rb.inertia, c->rb.invInertia);
}

/* rebuild only (modern added cars): see carphys.h */
static int s_nextProfile;

void carPhysUseProfile(int profile)
{
    s_nextProfile = profile;
}

int carPhysProfile(const CARPHYS *c)
{
    return c->profile >= 3 && c->profile < CAR_PROFILES ? c->profile : c->model;
}

/* @ 0x4f2910 (its first part: 0x4f1eb0, 0x4f1aa0, 0x4f23e0, 0x4f12c0, 0x474f70)  the wheels, the mass and the body
 * of a car at its instance's matrix */
int carPhysSetup(CARPHYS *c, R3DINST *inst, int model, int tyres, int reson, int booster)
{
    static const char *const wheels[6] = {"WHEEL_FRONT_LEFT", "WHEEL_FRONT_RIGHT", "WHEEL_REAR_LEFT",
                                          "WHEEL_REAR_RIGHT", "WHEEL_MIDDLE_LEFT", "WHEEL_MIDDLE_RIGHT"};
    static const float sx[6] = {1, -1, 1, -1, -1, -1}, sz[6] = {1, 1, -1, -1, -1, -1};
    int prof = s_nextProfile >= 3 && s_nextProfile < CAR_PROFILES ? s_nextProfile : 0;     /* (modern added cars) */
    const CARCDT *cd = carCdt(prof ? prof : model);
    const CARSPRINGS *sp = carSprings(prof ? prof : model);
    float inv[16], box[6] = {0}, off[3];
    int i, any = 0, logged = c->logged, mode = c->mode;
    struct GMPADDR *owner = c->owner;
    memset(c, 0, sizeof(*c));
    c->logged = logged;                                     /* (the caller's PHYSLOG choice) */
    c->mode = mode;
    c->grabTime = 2000000.0f;                               /* 0x4f2910: car data + 0xe830 = 2e6 */
    c->owner = owner;
    c->booster = booster;
    c->boost.level = (float)boostMax(g_carEngine, prof ? prof : model, booster);    /* 0x4f2956: the booster starts full */
    c->model = model;
    c->profile = prof;
    s_nextProfile = 0;
    c->tyres = tyres;
    c->reson = reson;
    c->inst = inst;
    if (!inst || !inst->root)
        return 0;
    instUpdate(inst, 5);
    if (!mtxInverse(inst->matrix, inv))
        return 0;
    c->nWheels = cd->nWheels > 6 ? 6 : cd->nWheels;     /* 0x4f1eb0: 4, the Hummer 6 (wheels 4 / 5 the middle pair;
                                                         * 0x4f1aa0: their attach points less dx and dz) */
    for (i = 0; i < c->nWheels; i++) {
        CARWHEEL *w = &c->w[i];
        R3DOBJ *o = findNode(inst->root, wheels[i]);
        w->radius = cd->wheelRad[i];                         /* 0x4f1eb0 */
        if (o)                                              /* 0x504270: the node's position in the car frame */
            xform(inv, &o->world[12], w->attach);
        else
            logLevel(2, "CAR: can't find object %s for the physics\n", wheels[i]);
        w->attach[0] += sp->dx * sx[i];                      /* 0x4f1aa0 */
        w->attach[1] += sp->touchPoint;
        w->attach[2] += sp->dz * sz[i];
    }
    /* 0x4f23e0: density 1 / the box's volume -> mass 1, the box's inertia; the Buggy's +0x582c (inertia + 0x28:
     * element [10], about the car's z axis, the roll axis) doubled */
    carPhysRemass(c, 1.0f);
    treeBox(inst->root, inv, box, &any);                    /* (for the log line below) */
    for (i = 0; i < c->nWheels; i++) {                       /* 0x4f1aa0 */
        CARWHEEL *w = &c->w[i];
        w->k = c->rb.mass * 10.0f / ((float)c->nWheels * sp->kPos);
        w->kSpeed = sp->kSpeed;
        w->length = sp->length;
        w->lenMin = sp->lenMin;
        w->lenMax = sp->lenMax;
        w->kPos = sp->kPos;
        w->s = w->length;
        w->s2 = w->radius * 0.02f;
    }
    c->cm = cd->centreMass;                                 /* 0x4f12c0 */
    off[0] = 0.0f, off[1] = c->cm, off[2] = 0.0f;
    rbSetFromMatrix(&c->rb, inst->matrix, off);
    rbIntegrateMomentum(&c->rb, 0.0f);
    c->onGround = 1;
    logLevel(5, "CAR: model %i tyres %i mass %.3f box %.3f %.3f %.3f .. %.3f %.3f %.3f, wheel 0 at %.3f %.3f %.3f "
                "r %.4f k %.2f\n", model, tyres, c->rb.mass, box[0], box[1], box[2], box[3], box[4], box[5],
             c->w[0].attach[0], c->w[0].attach[1], c->w[0].attach[2], c->w[0].radius, c->w[0].k);
    return 1;
}

/* the 32 floats of a path frame / saved state into a CARSTATE (the layout of 0x4f52f0 / 0x4f5400) */
static void stateFromFloats(const CARPHYS *c, const float *f, CARSTATE *st)
{
    int i;
    stateSave(c, st);                                       /* (the fields outside the 32 floats) */
    memcpy(st->rb.pos, f, 12);
    memcpy(st->rb.quat, f + 3, 16);
    memcpy(st->rb.P, f + 7, 12);
    memcpy(st->rb.L, f + 10, 12);
    for (i = 0; i < 6; i++)
        st->s[i] = f[13 + i], st->ds[i] = f[19 + i], st->s2[i] = f[26 + i];
    st->steer = f[25];
}

/* @ 0x4f52f0  the car's state as the 32 floats of a path frame: position, rotation (car data + 0x5884 .. + 0x589c),
 * the momenta (+ 0x58f8 .. + 0x590c), the wheels' s (+ 0x595c + i * 0x68), ds (+ 0x5970), the steering angle
 * (+ 0x5c6c), the wheels' s2 (+ 0x5974) */
void carPhysSaveState(const CARPHYS *c, float *f)
{
    int i;
    memcpy(f, c->rb.pos, 12);
    memcpy(f + 3, c->rb.quat, 16);
    memcpy(f + 7, c->rb.P, 12);
    memcpy(f + 10, c->rb.L, 12);
    for (i = 0; i < 6; i++)
        f[13 + i] = c->w[i].s, f[19 + i] = c->w[i].ds, f[26 + i] = c->w[i].s2;
    f[25] = c->steer;
}

/* @ 0x4f6b50 (the car's part)  the reset time (+ 0x44d0) 0 and the state after the reset's settling (+ 0xa8)
 * loaded again (0x4f5400) */
void carPhysBackToStart(CARPHYS *c)
{
    if (!c || !c->inst)
        return;
    c->resetTime = 0.0f;
    stateLoad(c, &c->start);
    airTrickCancel(c);                  /* (modern air tricks: no landing) */
    setInstMatrix(c);
}

/* @ 0x4f5400  the car takes a state: position, rotation, momenta, the wheels' s / ds / s2 and the steering angle;
 * the velocities follow from the momenta. The instance's matrix is the caller's (0x4f6850). */
void carPhysLoadState(CARPHYS *c, const float *state)
{
    CARSTATE st;
    stateFromFloats(c, state, &st);
    stateLoad(c, &st);
}

/* @ 0x4f2910 (parts)  the physics of a car at its instance's matrix, or (a car of kind 0 / 4 with a path) at the
 * path's first state lifted by 0.3, settled with 100 frozen steps of 0.02 s with the brake held */
int carPhysInit(CARPHYS *c, R3DINST *inst, int model, int tyres, int reson, int booster, const float *start)
{
    int i;
    if (!carPhysSetup(c, inst, model, tyres, reson, booster))
        return 0;
    if (start) {            /* the path's start state (+0x3fb8 -> +0x18, + 4) with y + 0.3 [0x55450c] (0x4f5400) */
        CARSTATE st;
        stateFromFloats(c, start, &st);
        st.rb.pos[1] = (float)((double)start[1] + 0.3f);
        stateLoad(c, &st);
        {
            float yaw, pitch;
            carPhysDevHeading(c, &yaw, &pitch);
            logLevel(5, "CAR: from the path's start state at %.3f %.3f %.3f (lifted 0.3), heading %.1f, P %.3f %.3f %.3f, "
                     "L %.3f %.3f %.3f\n", c->rb.pos[0], c->rb.pos[1], c->rb.pos[2], yaw, st.rb.P[0], st.rb.P[1],
                     st.rb.P[2], st.rb.L[0], st.rb.L[1], st.rb.L[2]);
        }
    }
    memset(c->ctrl, 0, sizeof(c->ctrl));                    /* the controls cleared, the brake held */
    c->ctrl[CTRL_BRAKE].flags |= 1;
    c->ctrl[CTRL_BRAKE].value = 1.0f;
    for (i = 0; i < 100; i++) {                             /* the settling steps, frozen (+0xa4) */
        c->frozen = 1;
        carPhysStep(c, 0.02f);
        c->frozen = 0;
        if (start && g_modern.startSettleFix) {
            /* (modern [Fixes] StartSettleFix, default 1, added 2026-12-10 after Aeralise's report "some cars are
             * positioned incorrectly at the starting line" (AWACS): the frozen steps zero the force x / z and the
             * torque y, but a momentum the landing's contact gives stays, and nothing slows it while frozen - on
             * AWACS the Buggy lands with L y 0.009 and P x / z (0.06, -0.13) and turns 27 degrees and slides 0.25
             * away from its slot in the 2 s. Here the settling keeps the start's place and heading: only the fall
             * and the tilt settle) */
            c->rb.P[0] = c->rb.P[2] = 0.0f;
            c->rb.L[1] = 0.0f;
            rbIntegrateMomentum(&c->rb, 0.0f);
        }
    }
    memset(c->ctrl, 0, sizeof(c->ctrl));                    /* the controls cleared again */
    stateSave(c, &c->start);                                /* 0x4f2e47: 0x4f52f0(car, car data + 0xa8) */
    logLevel(5, "CAR: settled at %.3f %.3f %.3f, v %.4f, wheels s %.3f %.3f %.3f %.3f, %s\n", c->rb.pos[0],
             c->rb.pos[1], c->rb.pos[2], len3(c->rb.vel), c->w[0].s, c->w[1].s, c->w[2].s, c->w[3].s,
             c->onGround ? "on the ground" : "in the air");
    return 1;
}

/* rebuild only (modern game modes, rc.setCar; not in the original): the car's physics profile becomes another
 * model's while it drives: the model number (every step reads its CDT / springs / tyres / engine / steering / drag
 * profile by it), the wheels' count, places, radii and springs and the body's mass and inertia from that model's
 * instance `inst` (as carPhysSetup 0x4f1aa0 / 0x4f23e0 / 0x4f12c0 take them), the centre of mass height; the motion
 * (position, rotation, momenta, the wheels' extensions, the steering), the controls and every other record of the
 * car stay. A wheel the old model did not have starts at its rest length. The booster keeps its charge (at most the
 * new model's full charge). The body is lifted by 0.15 so that the new model never starts in the ground. Interim:
 * carPhysRemass (a Hummer's car-car hit) still measures the car's own instance. */
int carPhysChangeModel(CARPHYS *c, R3DINST *inst, int model)
{
    CARPHYS *t;
    float st[32], keep[16];
    int i, oldN = c->nWheels;
    if (!c->inst || !inst || model < 0 || model > 2)
        return 0;
    if (!(t = (CARPHYS *)memCalloc(1, sizeof(CARPHYS))))
        return 0;
    carPhysSaveState(c, st);
    carPhysMatrix(c, keep);
    memcpy(inst->matrix, keep, sizeof(keep));
    instMark(inst, 0x144);
    t->mode = c->mode;
    if (!carPhysSetup(t, inst, model, c->tyres, c->reson, c->booster)) {
        memFree(t);
        return 0;
    }
    c->model = model;
    c->profile = 0;                 /* (modern added cars: the new model's own settings) */
    c->nWheels = t->nWheels;
    c->cm = t->cm;
    for (i = 0; i < 6; i++) {
        CARWHEEL *w = &c->w[i];
        const CARWHEEL *n = &t->w[i];
        w->radius = n->radius;
        memcpy(w->attach, n->attach, sizeof(w->attach));
        w->k = n->k, w->kSpeed = n->kSpeed, w->kPos = n->kPos;
        w->length = n->length, w->lenMin = n->lenMin, w->lenMax = n->lenMax;
        if (i >= oldN) {
            st[13 + i] = n->s;
            st[19 + i] = 0.0f;
            st[26 + i] = n->s2;
        }
    }
    c->rb.mass = t->rb.mass;
    c->rb.invMass = t->rb.invMass;
    memcpy(c->rb.inertia, t->rb.inertia, sizeof(c->rb.inertia));
    memcpy(c->rb.invInertia, t->rb.invInertia, sizeof(c->rb.invInertia));
    if (c->boost.level > t->boost.level)
        c->boost.level = t->boost.level;
    memFree(t);
    st[1] += 0.15f;                         /* (lifted a little: the new body must not start inside the ground, which
                                             * the step would take for stuck; it drops back onto its wheels) */
    carPhysLoadState(c, st);
    c->stuck = 0;
    logLevel(5, "CAR: the physics profile of model %i now (%i wheels, mass %.3f, centre of mass %.3f)\n", model,
             c->nWheels, c->rb.mass, c->cm);
    return 1;
}
