/* The race camera (research\reimpl\camera_R2.md, FINDINGS F-C01 .. F-C06). The original has no camera object: the
 * car that owns a view (focus slot 12 + view, 0x487370) gets message 0x66 with the view's camera every frame
 * (gmFrameTick 0x48bdc0) and '$CAR' 0x4fc4e0 answers with 0x500910 (the follow step of the block at car data +
 * 0x6f4) and 0x5008d0 (the camera write through the adjust callback 0x5012f0: line of sight, water, VisTurn).
 *
 * Ported from the disassembly: the settings 0x4f9f10, the target frame 0x5009b0, the parameters 0x500bf0, the reset
 * 0x500810, the step 0x500910, the write 0x5008d0, the callback 0x5012f0 with 0x500fd0 / 0x501230 / 0x500ed0. A
 * double stands for an x87 register value, a (float) cast for a store of the original.
 *
 * Interim / not rebuilt:
 *  - the F9 fly mode of 0x500bf0 / 0x5012f0 ([0x147d594], a developer switch) is left out;
 *  - the water test 0x535240 -> 0x5352a0 is the stand-in of water.c (waterUnder: a vertical ray against the drawn
 *    water meshes instead of the water collision list 0x165dc6c);
 *  - the inputs "picked up by a character" (car data + 0xe828 .. + 0xe830) come from the caller (racers.c camInput,
 *    the grab of people.c; "Boost held", car data + 0x5754, is the player's Boost action);
 *  - the line of sight uses collSegmentClear (collide.c), whose mesh filter and face test are the rebuild's.
 * Modern (RcCarsRe.ini [Fixes] HorPlus, carCamViewFov): the original leaves the view's field of view at camInit's
 * 80 degrees wide for a 4:3 picture whatever the view's shape.
 * Modern ([Controls] PadCamera, src\modern\padcam.c, carCamAdjustPad): the pad's right stick turns the camera's copies
 * about the car before the callback 0x5012f0 and keeps them off walls / the ground after it; with the stick at rest
 * (or PadCamera=0, VR, no pad) carCamApply runs the original's callback alone.
 * Modern (the mods' Lua rc.camera, src\modern\luafx.c): after the write, player 1's view may take a script's camera. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "geom.h"
#include "settings.h"
#include "collide.h"
#include "r3dscene.h"
#include "water.h"
#include "modern.h"
#include "carcam.h"
#include "vr.h"
#include "padcam.h"
#include "luafx.h"

int vecNormalize(float *v);                                             /* 0x40cd00 (math\vec.c) */

static SMOOTHER s_recA;             /* 0x14c51d8 the horizontal distance */
static SMOOTHER s_recB;             /* 0x14c51f4 the height */
static SMOOTHER s_recC;             /* 0x14c5210 the azimuth */
static float s_visTurn;             /* 0x14c522c degrees */
static float s_cdtAngleUp;          /* 0x14c5230 degrees */
static float s_cdtAngleUpSpeed;     /* 0x14c5234 degrees per second */
static float s_cdtDirAdd;           /* 0x14c5238 degrees */
static float s_cdtDirAddSpeed;      /* 0x14c523c degrees per second */

static const SMOOTHER s_defaults = {0.0f, 0.0f, 2e6f, 2e6f, 2e6f, 2e6f, 0.0f};  /* 0x564860 */
static const float s_axisY[3] = {0.0f, 1.0f, 0.0f};                     /* 0x55e9a0 */
static const float s_axisZ[3] = {0.0f, 0.0f, 1.0f};                     /* 0x55e9b0 */

/* an int slider 1 .. 100 of 0x4f9f10: below 1 the low end, over 100 the high end, else (v - 1) * k + lo.
 * (The original's int is an uninitialised local when the key is missing; 0 here.) */
static float slider(const char *sec, const char *key, float k, float lo, float hi)
{
    int v = 0;
    float f;
    setGetInt(sec, key, &v);
    f = (float)v;
    if (f < 1.0f)
        return lo;
    if (f > 100.0f)
        return hi;
    return (float)(((double)f - 1.0f) * k + lo);
}

/* @ 0x4f9f10  the camera's sliders (Settings\Camera.ini; the section lookup is case-insensitive) into the three
 * smoother records and the VisTurn / CDT values */
void carCamLoadSettings(void)
{
    s_recA.goal = slider("CAMERA", "defDistXZ", 0.01010101f, 0.5f, 1.5f);
    s_recA.deadZone = 0.0f;
    s_recA.below = 2e6f;
    s_recA.above = 2e6f;
    s_recA.gain = 2e6f;
    s_recA.clampRate = 2e6f;
    s_recA.power = 0.0f;
    s_recB.goal = slider("CAMERA", "defDistY", 0.009090909f, 0.1f, 1.0f);
    s_recB.gain = slider("CAMERA", "accDistY", 0.019191919f, 0.1f, 2.0f);
    s_recB.below = (float)((double)s_recB.goal * 0.75f);
    s_recB.deadZone = 0.0f;
    s_recB.clampRate = 2e6f;
    s_recB.power = 0.0f;
    s_recB.above = s_recB.below;
    s_recC.gain = slider("CAMERA", "accAlpha", 0.01010101f, 0.0f, 1.0f);
    s_recC.goal = 0.0f;
    s_recC.deadZone = 0.0f;
    s_recC.below = 90.0f;
    s_recC.above = 90.0f;
    s_recC.clampRate = 2e6f;
    s_recC.power = 1.2f;
    s_visTurn = slider("Camera", "VisTurn", 0.6060606f, -30.0f, 30.0f);
    setGetFloat("CAMERA", "CDT_AngleUp", &s_cdtAngleUp);
    setGetFloat("CAMERA", "CDT_AngleUpSpeed", &s_cdtAngleUpSpeed);
    setGetFloat("CAMERA", "CDT_AngleUp_DIR_ADD", &s_cdtDirAdd);
    setGetFloat("CAMERA", "CDT_AngleUp_SPEED_DIR_ADD", &s_cdtDirAddSpeed);
    logLevel(5, "CAMERA: dist %.4f height %.4f (band %.4f, %.4f /s) azimuth gain %.4f, VisTurn %.3f, CDT up %.3f "
             "at %.3f /s, dir add %.3f at %.3f /s\n", s_recA.goal, s_recB.goal, s_recB.below, s_recB.gain,
             s_recC.gain, s_visTurn, s_cdtAngleUp, s_cdtAngleUpSpeed, s_cdtDirAdd, s_cdtDirAddSpeed);
}

/* the x / z part of f normalised (left alone at length 1), y cleared; 0 when shorter than 1e-6 */
static int flatten(float *f, int kFirst)
{
    double l, k;
    float lf;
    f[1] = 0.0f;
    l = sqrt((double)f[2] * f[2] + (double)f[0] * f[0]);
    lf = (float)l;
    if (l < 1e-06f)
        return 0;
    if (!(fabs((double)lf - 1.0f) < 1e-06f)) {
        k = (double)1.0f / lf;
        f[0] = (float)(kFirst ? k * f[0] : f[0] * k);
        f[2] = (float)(f[2] * k);
        f[1] = 0.0f;
    }
    return 1;
}

/* @ 0x5009b0  the target frame: at the centre of mass, y up, z the car's heading (its forward axis without y).
 * Nose within 30 degrees of straight up: the heading of the car's (0, -0.5, 0.5) direction; no heading at all:
 * from the camera towards the car, then the camera's own direction. */
static void carCamTarget(const CARCAM *c, const CARCAMIN *in, float *M)
{
    const float *m = in->matrix;
    float P[3], f[3], v[3];
    int i;
    P[0] = in->com[0], P[1] = in->com[1], P[2] = in->com[2];
    mtxGetAxisZ(m, f);
    if (vecAngle(f, s_axisY) < 30.0f) {
        for (i = 0; i < 3; i++)
            v[i] = (float)((double)s_axisZ[i] * 0.5f - (double)s_axisY[i] * 0.5f);
        for (i = 0; i < 3; i++) {
            f[i] = (float)((double)m[i] * v[0]);
            f[i] = (float)((double)v[1] * m[4 + i] + f[i]);
            f[i] = (float)((double)v[2] * m[8 + i] + f[i]);
        }
    }
    if (!flatten(f, 0)) {
        f[0] = (float)((double)P[0] - c->f.pos[0]);
        f[1] = (float)((double)P[1] - c->f.pos[1]);
        f[2] = (float)((double)P[2] - c->f.pos[2]);
        if (!flatten(f, 1))
            f[0] = c->f.dir[0], f[1] = c->f.dir[1], f[2] = c->f.dir[2];    /* (its y is not cleared) */
    }
    mtxFromAxes(P, NULL, s_axisY, f, M);
}

/* @ 0x500bf0  the four smoother records of this frame: the settings' A / B / C and the default D; while driving
 * (not picked up) the distance grows with the speed (0 under 4 m/s .. half the distance at 8 m/s, eased at 1 m/s)
 * and while Boost and Forw are held (a fifth of the distance at 0.5 m/s, back at 0.3 m/s), the azimuth is held within
 * 20 degrees and follows at accAlpha x 200 degrees per second (30 while the car spins at 180 degrees per second or
 * more) with power 2. Carried by a character: distance 2, height 1; in the 3 s after a grab once put down: all
 * zero records (the camera stays where it is in the target frame). The F9 fly mode's records are left out. */
static void carCamParams(CARCAM *c, const CARCAMIN *in, float dt, SMOOTHER *A, SMOOTHER *B, SMOOTHER *C,
                         SMOOTHER *D)
{
    float v, t, s;
    double h, w;
    *A = s_recA;
    *B = s_recB;
    *C = s_recC;
    *D = s_defaults;
    if (in->init && (in->held || in->grabTime < 3.0f)) {
        if (in->carried) {
            A->goal = 2.0f;
            B->goal = 1.0f;
        } else if (in->grabTime < 3.0f) {
            memset(B, 0, sizeof(*B));
            memset(C, 0, sizeof(*C));
            memset(A, 0, sizeof(*A));
        }
        return;
    }
    v = (float)sqrt(((double)in->vel[2] * in->vel[2] + (double)in->vel[1] * in->vel[1]) +
                    (double)in->vel[0] * in->vel[0]);
    h = (double)A->goal * 0.5f;
    if (v < 4.0f)
        t = 0.0f;
    else if (v > 8.0f)
        t = (float)h;
    else
        t = (float)((((double)v - 4.0f) * h) * 0.25f);
    c->speedDist = (float)moveTowards(c->speedDist, t, 1.0f, dt);
    s = (float)((double)c->speedDist + A->goal);
    if ((in->boost & 1) && (in->forw & 1))
        c->boostDist = (float)moveTowards(c->boostDist, (float)((double)A->goal * 0.2f), 0.5f, dt);
    else
        c->boostDist = (float)moveTowards(c->boostDist, 0.0f, 0.3f, dt);
    A->goal = (float)((double)s + c->boostDist);
    w = sqrt(((double)in->omega[2] * in->omega[2] + (double)in->omega[1] * in->omega[1]) +
             (double)in->omega[0] * in->omega[0]) * 57.295776f;
    C->gain = (float)(w < 180.0f ? (double)C->gain * 200.0f : (double)30.0f);
    C->clampRate = C->gain;
    C->power = 2.0f;
    C->below = 20.0f;
    C->above = 20.0f;
}

/* @ 0x500910  the frame's follow step */
void carCamFollow(CARCAM *c, const CARCAMIN *in, float dt)
{
    float M[16];
    SMOOTHER A, B, C, D;
    carCamTarget(c, in, M);
    carCamParams(c, in, dt, &A, &B, &C, &D);
    followSetParams(&c->f, &A, &B, &C, &D);
    followStep(&c->f, M, dt);
}

/* @ 0x500810  the block set up again and snapped behind the car (dt = 2e6 makes every smoother reach its goal) */
void carCamReset(CARCAM *c, const CARCAMIN *in)
{
    followInit(&c->f);
    carCamFollow(c, in, 2e6f);
    padCamReset(in->padPlayer);     /* (modern PadCamera: the orbit starts behind the car again) */
}

/* @ 0x500ed0  1 when the level does not block the segment from the car (its position + 0.15 up) to the camera
 * (- 0.06): 0x456260 with flags 4 (the environment only). dist: the segment's length, or up to the hit. */
static int carCamVisible(const CARCAMIN *in, const float *cam, float *dist)
{
    float a[3], b[3];
    COLLHIT hit;
    mtxGetPos(in->matrix, a);
    a[1] = (float)((double)a[1] + 0.15f);
    b[0] = cam[0], b[1] = cam[1], b[2] = cam[2];
    b[1] = (float)((double)b[1] - 0.06f);
    if (dist) {
        double dx = (double)a[0] - b[0], dy = (double)a[1] - b[1], dz = (double)a[2] - b[2];
        *dist = (float)sqrt((dz * dz + dy * dy) + dx * dx);
    }
    memset(&hit, 0, sizeof(hit));
    if (collSegmentClear(g_scene, a, b, COLLQ_NO_INST, &hit))
        return 1;
    if (dist) {
        double dx = (double)a[0] - hit.point[0], dy = (double)a[1] - hit.point[1], dz = (double)a[2] - hit.point[2];
        *dist = (float)sqrt((dz * dz + dy * dy) + dx * dx);
    }
    return 0;
}

/* @ 0x501230  out = C - dist x (dir turned by deg about right, normalised). (x and z of the normalised vector stay
 * in registers in the original, y is stored.) */
static void orbitPoint(const float *C, float dist, const float *right, const float *dir, float deg, float *out)
{
    float v[3] = {0.0f, 0.0f, 0.0f}, lf;   /* (uninitialised in the original when right is too short to turn about) */
    double vx, vz, l, k, nd;
    vecRotateAxis(dir, right, deg, v);
    vx = v[0];
    vz = v[2];
    l = sqrt((vz * vz + (double)v[1] * v[1]) + vx * vx);
    lf = (float)l;
    if (!(l < 1e-06f) && !(fabs((double)lf - 1.0f) < 1e-06f)) {
        k = (double)1.0f / lf;
        vx = vx * k;
        v[1] = (float)(v[1] * k);
        vz = vz * k;
    }
    nd = -(double)dist;
    out[0] = (float)(nd * vx + C[0]);
    out[1] = (float)((double)v[1] * nd + C[1]);
    out[2] = (float)(vz * nd + C[2]);
}

/* @ 0x500fd0  the line of sight: while the level hides the car from the camera the raise angle (car data + 0x6ec)
 * goes to CDT_AngleUp at CDT_AngleUpSpeed, else back to 0; the camera is put on the sphere about the car's
 * position C at its distance, that many degrees up, looking at C; the view's extra pitch (car data + 0x6f0) follows
 * CDT_AngleUp_DIR_ADD x angle / CDT_AngleUp at CDT_AngleUp_SPEED_DIR_ADD. */
static void carCamCdt(CARCAM *c, const CARCAMIN *in, const float *C, const float *pos, const float *right,
                      const float *up, const float *dir, float dt, float *np, float *nd, float *adj)
{
    float Cc[3], dist, l, a, t;
    double dx, dy, dz, k;
    (void)up;
    np[0] = pos[0], np[1] = pos[1], np[2] = pos[2];
    nd[0] = dir[0], nd[1] = dir[1], nd[2] = dir[2];
    if (!C)
        return;
    Cc[0] = C[0], Cc[1] = C[1], Cc[2] = C[2];
    dx = (double)Cc[0] - pos[0], dy = (double)Cc[1] - pos[1], dz = (double)Cc[2] - pos[2];
    dist = (float)sqrt((dz * dz + dy * dy) + dx * dx);
    c->angleUp = (float)moveTowards(c->angleUp, carCamVisible(in, pos, NULL) ? 0.0f : s_cdtAngleUp,
                                    s_cdtAngleUpSpeed, dt);
    orbitPoint(Cc, dist, right, dir, -c->angleUp, np);
    nd[0] = (float)((double)Cc[0] - np[0]);
    nd[1] = (float)((double)Cc[1] - np[1]);
    dz = (double)Cc[2] - np[2];
    nd[2] = (float)dz;
    l = (float)sqrt((dz * dz + (double)nd[1] * nd[1]) + (double)nd[0] * nd[0]);
    if (!(l < 1e-06f) && !(fabs((double)l - 1.0f) < 1e-06f)) {
        k = (double)1.0f / l;
        nd[0] = (float)(k * nd[0]);
        nd[1] = (float)(k * nd[1]);
        nd[2] = (float)(k * nd[2]);
    }
    a = c->angleUp;
    if (a < 0.0f)
        t = 0.0f;
    else if (a > s_cdtAngleUp)
        t = s_cdtDirAdd;
    else if (fabs((double)s_cdtAngleUp) < 1e-06f)
        t = 0.0f;
    else
        t = (float)((double)s_cdtDirAdd * a / s_cdtAngleUp);
    c->dirAdd = (float)moveTowards(c->dirAdd, t, s_cdtDirAddSpeed, dt);
    *adj = c->dirAdd;
}

/* normalise as 0x5012f0 does it inline: the length is stored (and tested) as a float */
static void normStored(float *v, double z)
{
    float l = (float)sqrt((z * z + (double)v[1] * v[1]) + (double)v[0] * v[0]);
    double k;
    if (!(l < 1e-06f) && !(fabs((double)l - 1.0f) < 1e-06f)) {
        k = (double)1.0f / l;
        v[0] = (float)(k * v[0]);
        v[1] = (float)(k * v[1]);
        v[2] = (float)(k * v[2]);
    }
}

typedef struct CAMCTX {             /* the callback's user value (the car object in the original) */
    CARCAM *c;
    const CARCAMIN *in;
    PADCAMVIEW pad;                 /* rebuild only: the modern PadCamera's orbit of this frame */
} CAMCTX;

/* @ 0x5012f0  the adjust callback of 0x472200, on the copies the camera takes: the line of sight (0x500fd0) with
 * the basis rebuilt about the new direction (right = dir x up, up = right x dir), the water (a camera whose point
 * 0.07 lower is under water goes to 0.14 over it, 0x535240), then up and dir turned about right by VisTurn + the
 * line of sight's extra pitch (0x415890) and the basis made orthonormal again. */
static void carCamAdjust(float *pos, float *right, float *up, float *dir, void *user)
{
    CAMCTX *x = (CAMCTX *)user;
    float adj = 0.0f, C[3], np[3], nd[3], q[3], h, tmp[3] = {0.0f, 0.0f, 0.0f}, ang, lf;
    double z, l, k;
    mtxGetPos(x->in->matrix, C);
    carCamCdt(x->c, x->in, C, pos, right, up, dir, g_gmp.dt, np, nd, &adj);
    pos[0] = np[0], pos[1] = np[1], pos[2] = np[2];
    dir[0] = nd[0], dir[1] = nd[1], dir[2] = nd[2];
    normStored(dir, dir[2]);
    right[0] = (float)((double)up[2] * dir[1] - (double)up[1] * dir[2]);
    right[1] = (float)((double)up[0] * dir[2] - (double)up[2] * dir[0]);
    z = (double)up[1] * dir[0] - (double)dir[1] * up[0];
    right[2] = (float)z;
    normStored(right, z);
    up[0] = (float)((double)right[1] * dir[2] - (double)right[2] * dir[1]);
    up[1] = (float)((double)right[2] * dir[0] - (double)right[0] * dir[2]);
    z = (double)dir[1] * right[0] - (double)right[1] * dir[0];
    up[2] = (float)z;
    normStored(up, z);
    q[0] = pos[0];
    q[1] = (float)((double)pos[1] - 0.07f);
    q[2] = pos[2];
    if (waterUnder(q, &h))
        pos[1] = (float)((-(double)h + pos[1]) + 0.07f);
    ang = (float)((double)s_visTurn + adj);
    vecRotateAxis(up, right, ang, tmp);
    up[0] = tmp[0], up[1] = tmp[1], up[2] = tmp[2];
    vecRotateAxis(dir, right, ang, tmp);
    dir[0] = tmp[0], dir[1] = tmp[1], dir[2] = tmp[2];
    normStored(dir, dir[2]);
    right[0] = (float)((double)up[2] * dir[1] - (double)up[1] * dir[2]);
    right[1] = (float)((double)up[0] * dir[2] - (double)up[2] * dir[0]);
    right[2] = (float)((double)up[1] * dir[0] - (double)dir[1] * up[0]);
    l = vecLength(right);
    lf = (float)l;
    if (!(l < 1e-06f) && !(fabs((double)lf - 1.0f) < 1e-06f)) {
        k = (double)1.0f / lf;
        right[0] = (float)(k * right[0]);
        right[1] = (float)(k * right[1]);
        right[2] = (float)(k * right[2]);
    }
    vecCross(right, dir, up);
    vecNormalize(up);
}

/* Modern PadCamera (not in the original, src\modern\padcam.c): the copies turned about the car's position (the
 * point 0x5012f0 aims at) before the original's callback, the wall / ground fix after it */
static void carCamAdjustPad(float *pos, float *right, float *up, float *dir, void *user)
{
    CAMCTX *x = (CAMCTX *)user;
    float C[3];
    mtxGetPos(x->in->matrix, C);
    padCamRotate(&x->pad, C, pos, right, up, dir);
    carCamAdjust(pos, right, up, dir, user);
    padCamCollide(&x->pad, C, pos, right, up, dir);
}

/* @ 0x5008d0  the view's camera from the block (0x472200 with the callback), near plane 0.1, far plane 500 */
void carCamApply(R3D_CAMERA *cam, CARCAM *c, const CARCAMIN *in)
{
    CAMCTX x;
    x.c = c;
    x.in = in;
    if (padCamFrame(in->padPlayer, g_gmp.dt, &x.pad))   /* (modern PadCamera; 0: the original's callback alone) */
        followToCamera(&c->f, cam, carCamAdjustPad, &x);
    else
        followToCamera(&c->f, cam, carCamAdjust, &x);
    camSetZn(cam, 0.1f);
    camSetZf(cam, 500.0f);
    camSetNear(cam, 0.1f);
    luaFxCamApply(cam, in->padPlayer, g_gmp.dt);    /* (modern Lua rc.camera; nothing without an override) */
    if (g_modern.vr)                /* (VR, not in the original: VrHud=car's panel follows the car) */
        vrNoteCar(cam, in->com, in->matrix);
}

/* Modern (not in the original, which never touches a single view's field of view after camInit 0x405d40: 80 degrees
 * wide for a 4:3 picture, drawn with that 4:3 shape over any view, so a wide screen stretches it). With HorPlus
 * (the default) the vertical angle of that 4:3 picture is kept and the width follows the view's shape; HorPlus=0
 * gives camInit's values back. */
void carCamViewFov(R3D_CAMERA *cam)
{
    camSetFovX(cam, 80.0f, 0.75f);
    if (g_modern.horPlus && cam->vpW > 0.0f && cam->vpH > 0.0f)
        camSetFovY(cam, cam->fovY / 0.017453292f, cam->vpH / cam->vpW);
}
