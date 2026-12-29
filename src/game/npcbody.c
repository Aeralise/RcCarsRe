/* The body controller of the walking / flying game objects (0x4738d0 - 0x4746e0; callers: People 0x512250,
 * Seagull 0x512b80, Crab 0x514150, Spider 0x5155a0, Dog 0x519390) and the 2D steering helper 0x410200. Ported from
 * the disassembly (the x87 order and the values rounded to float where the original stores them); compared bit for
 * bit with the original in harness\npctest.c. See research\reimpl\npc_animation.md, section 2. */
#include <math.h>
#include <string.h>
#include "rc_base.h"
#include "npcbody.h"

double x87_sin(double x);                                                           /* src\math\x87.c */
double x87_cos(double x);
int mtxInverse(const float *m, float *out);                                         /* 0x40b1f0 (phys\rbody.c) */
void mtxViewFromAxes(const float *pos, const float *x, const float *y, const float *z, float *out);    /* 0x408540 */
void vecRotateAxis(const float *v, const float *axis, float deg, float *out);       /* 0x415890 (game\follow.c) */
double moveTowards(float cur, float target, float rate, float dt);                  /* 0x49d8d0 (game\follow.c) */

static const float s_up[3] = {0.0f, 1.0f, 0.0f};        /* 0x55e9a0 */

/* the inputs [4] (jump) and [5] (run) are tested as dwords */
static int nonZero(float f)
{
    unsigned u;
    memcpy(&u, &f, 4);
    return u != 0;
}

/* @ 0x410200  two vectors in the x / z plane, each normalised: side = b.x * a.z - b.z * a.x, fwd = their dot
 * product (a vector shorter than 1e-6 writes side 0 / fwd 1 first and is then used as it is) */
void vec2SideFwd(const float *a, const float *b, float *side, float *fwd)
{
    float ax = a[0], ay = 0.0f, az = a[2], bx, by = 0.0f, bz, len;
    double l = sqrt((double)ax * ax + (double)az * az);
    len = (float)l;
    if (l < 1e-06f) {
        if (side)
            *side = 0.0f;
        if (fwd)
            *fwd = 1.0f;
    } else if (!(fabs((double)len - 1.0f) < 1e-06f)) {
        double k = 1.0f / (double)len;
        ax = (float)(k * ax);
        az = (float)(k * az);
    }
    bx = b[0];
    bz = b[2];
    l = sqrt((double)bz * bz + (double)bx * bx);
    len = (float)l;
    if (l < 1e-06f) {
        if (side)
            *side = 0.0f;
        if (fwd)
            *fwd = 1.0f;
    } else if (!(fabs((double)len - 1.0f) < 1e-06f)) {
        double k = 1.0f / (double)len;
        bx = (float)(k * bx);
        bz = (float)(k * bz);
    }
    if (side)
        *side = (float)((double)bx * az - (double)bz * ax);
    if (fwd)
        *fwd = (float)((double)ax * bx + (double)bz * az + (double)by * ay);
}

/* v normalised the way the basis does it: left alone when shorter than 1e-6 or of length 1 (within 1e-6); l is
 * the unrounded length */
static void basisNormalise(float *v, double l)
{
    float len = (float)l;
    if (l < 1e-06f)
        return;
    if (fabs((double)len - 1.0f) < 1e-06f)
        return;
    {
        double k = 1.0f / (double)len;
        v[0] = (float)((double)v[0] * k);
        v[1] = (float)((double)v[1] * k);
        v[2] = (float)((double)v[2] * k);
    }
}

/* @ 0x4743d0  the body's frame as a world -> body matrix (0x408540): its x axis is the direction flattened onto
 * the ground, y is up (0, 1, 0), z the side */
void npcBodyBasis(const NPCSTATE *s, float *m)
{
    const float *D = s->dir, *U = s_up;
    float X[3], Y[3], pos[3];
    double z;
    X[0] = (float)((double)U[2] * D[1] - (double)U[1] * D[2]);
    X[1] = (float)((double)D[2] * U[0] - (double)U[2] * D[0]);
    z = (double)U[1] * D[0] - (double)D[1] * U[0];
    X[2] = (float)z;
    basisNormalise(X, sqrt(z * X[2] + (double)X[1] * X[1] + (double)X[0] * X[0]));
    Y[0] = (float)((double)X[2] * U[1] - (double)X[1] * U[2]);
    Y[1] = (float)((double)U[2] * X[0] - (double)X[2] * U[0]);
    z = (double)X[1] * U[0] - (double)U[1] * X[0];
    Y[2] = (float)z;
    basisNormalise(Y, sqrt(z * Y[2] + (double)Y[1] * Y[1] + (double)Y[0] * Y[0]));
    basisNormalise(X, sqrt((double)X[2] * X[2] + (double)X[1] * X[1] + (double)X[0] * X[0]));
    pos[0] = s->pos[0], pos[1] = s->pos[1], pos[2] = s->pos[2];
    mtxViewFromAxes(pos, Y, U, X, m);
}

/* @ 0x474620  the strafe speed wanted by in[2] and the rates towards it */
void npcBodyStrafeTarget(const NPCSTATE *s, const NPCPARAMS *p, const float *in, float *target, float *decel,
                         float *accel)
{
    (void)s;
    *accel = p->strafeAccel;
    *decel = p->strafeDecel;
    if (fabs(in[2]) < 1e-06f)
        *target = 0.0f;
    else
        *target = (float)-((double)p->strafeSpeed * in[2]);
    if (nonZero(in[5])) {
        *target = p->strafeRunSpeed * *target;
        *accel = p->strafeRunAccel * *accel;
    }
}

/* @ 0x474680  the forward speed wanted by in[0] and the rates towards it */
void npcBodyFwdTarget(const NPCSTATE *s, const NPCPARAMS *p, const float *in, float *target, float *decel,
                      float *accel)
{
    (void)s;
    *accel = p->fwdAccel;
    *decel = p->fwdDecel;
    if (in[0] > 1e-06f)
        *target = (float)(fabs(in[0]) * p->fwdSpeed);
    else if (in[0] < -1e-06f)
        *target = (float)(fabs(in[0]) * p->backSpeed);
    else
        *target = 0.0f;
    if (nonZero(in[5])) {
        *target = p->runSpeed * *target;
        *accel = p->runAccel * *accel;
    }
}

/* the speed v moved towards the target: up by accel * dt, else down by decel * dt (decel is negative), never
 * past it (0x4739a0, twice) */
static float approach(float v, float target, float decel, float accel, float dt)
{
    float tmp = (float)((double)accel * dt + v), x;
    if (target < v)
        x = v;
    else
        x = target <= tmp ? target : tmp;
    if ((double)x > (double)target + 1e-06f) {
        tmp = (float)((double)decel * dt + x);
        if (target < tmp)
            x = tmp;
        else if (target <= x)
            x = target;
    }
    return x;
}

/* @ 0x4739a0  the velocity in the body's frame (forward, up, side) moved towards the inputs' speeds and turned
 * back into the world. On the ground the forward speed follows in[0]; in the air it keeps its value (a jump from
 * standing takes the air speed once, NPCB_AIRSTART). In the flight mode the forward speed is split by the pitch
 * angle into a horizontal and a vertical part, gravity pulls a body without vertical speed, the body is kept at
 * its standing height above the ground, and the unsplit velocity is kept in flightVel. */
void npcBodyMove(NPCSTATE *s, const NPCPARAMS *p, const float *in, const NPCGROUND *g, float *out4, float dt)
{
    float M[16], inv[16], l[3], fl[3] = {0.0f, 0.0f, 0.0f}, target, decel, accel, tmp;
    int i;
    (void)out4;
    memset(inv, 0, sizeof(inv));    /* (rebuild only: the original leaves it unset for a singular frame) */
    npcBodyBasis(s, M);
    for (i = 0; i < 3; i++) {
        l[i] = M[i] * s->vel[0];
        l[i] = (float)((double)l[i] + (double)M[4 + i] * s->vel[1] + (double)M[8 + i] * s->vel[2]);
    }
    npcBodyStrafeTarget(s, p, in, &target, &decel, &accel);
    l[2] = approach(l[2], target, decel, accel, dt);
    if (!(s->flags & NPCB_AIR)) {
        npcBodyFwdTarget(s, p, in, &target, &decel, &accel);
        l[0] = approach(l[0], target, decel, accel, dt);
    } else if (!(s->flags & NPCB_AIRSTART)) {
        if (!(fabs(in[0]) < 0.01f)) {
            double lim;
            l[0] = (float)((double)p->airAccel * in[0] + l[0]);
            lim = (double)p->airRun * p->airSpeed;
            tmp = (float)lim;
            if (l[0] < -lim)
                l[0] = (float)-lim;
            else if (!(l[0] <= tmp))
                l[0] = tmp;
        }
    } else {
        double t;
        if (!(fabs(in[0]) < 0.01f)) {
            double v = p->airSpeed;
            if (in[0] <= 1e-06f)
                v = -v;
            if (nonZero(in[5]))
                v = v * p->airRun;
            l[0] = (float)v;
            s->flags &= ~(unsigned)NPCB_AIRSTART;
        }
        t = (double)dt + s->airTimer;
        s->airTimer = (float)t;
        if (t > 0.4f)
            s->flags &= ~(unsigned)NPCB_AIRSTART;
    }
    if (fabs(in[0]) > 1e-06f) {
        if (l[0] > 1e-06f)
            s->events |= 4;
        else if (l[0] < 1e-06f)
            s->events |= 8;
    }
    if (nonZero(in[5]))
        s->events |= 0x100;
    if (p->flying) {
        double a = fabs((double)l[0]);
        float l0 = l[0];
        fl[0] = l[0], fl[1] = l[1], fl[2] = l[2];
        if (a > 1e-05f) {
            double ang = (double)s->pitch * 0.017453292f, sn;
            tmp = (float)(x87_cos(ang) * a);
            sn = x87_sin(ang) * a;
            l[0] = (float)((double)(l[0] < 0.0f ? -1.0f : 1.0f) * tmp);
            l[1] = (float)((double)(l0 < 0.0f ? -1.0f : 1.0f) * sn);
        }
        if (fabs(l[1]) < 1e-06f)
            l[1] = (float)((double)l[1] - (double)dt * p->gravity);
        if ((g->flags & 4) && !((double)p->standHeight * 1.01f <= (double)g->dist) && l[1] < 1e-06f) {
            double q = ((double)p->standHeight - (double)g->dist) / dt;
            l[1] = (float)q;
            if (q > 0.0)
                l[1] = l[1] <= p->maxFollow ? l[1] : p->maxFollow;
        }
    }
    mtxInverse(M, inv);
    for (i = 0; i < 3; i++) {
        s->vel[i] = inv[i] * l[0];
        s->vel[i] = (float)((double)s->vel[i] + (double)inv[4 + i] * l[1] + (double)inv[8 + i] * l[2]);
    }
    if (p->flying)
        for (i = 0; i < 3; i++) {
            s->flightVel[i] = inv[i] * fl[0];
            s->flightVel[i] = (float)((double)s->flightVel[i] + (double)inv[4 + i] * fl[1] + (double)inv[8 + i] * fl[2]);
        }
}

/* @ 0x473e70  the vertical part on the ground: a body higher than 1.15 x its standing height (or rising in the
 * air) falls by the gravity and lands when the fall of the step reaches the ground; else it follows the ground by
 * extraVy (at most maxFollow), unless the class's callback refuses. The jump input winds up (windUp seconds),
 * then the body leaves the ground with jumpSpeed; with a forward input the air speed replaces the forward speed. */
void npcBodyGround(NPCSTATE *s, NPCPARAMS *p, const float *in, NPCGROUND *g, float *out4, float dt, NPCGROUNDCB cb,
                   void *user)
{
    float h = p->standHeight, M[16], inv[16], l[3];
    unsigned flags;
    int i;
    (void)out4;
    if ((double)h * 1.15f < (double)g->dist || (s->vel[1] > 0.0f && (s->flags & NPCB_AIR))) {
        double grav, v;
        flags = s->flags | NPCB_AIR;
        s->flags = flags;
        grav = p->gravity;
        if (nonZero(in[4]))
            grav = grav * p->jumpGravity;
        grav = grav * dt;
        s->extraVy = 0.0f;
        v = (double)s->vel[1] - grav;
        s->vel[1] = (float)v;
        if (v < 0.0 && (double)g->dist - (double)h < fabs(v) * dt) {
            double e;
            s->flags = flags & ~(unsigned)NPCB_AIR;
            e = -((double)g->dist - (double)h);
            s->extraVy = (float)e;
            if (dt < 2e+06f) {
                e = e / dt;
                s->extraVy = (float)e;
                if (e > -1e-06f)
                    s->extraVy = -1e-06f;
            }
            s->vel[1] = 0.0f;
        }
    } else if (!cb || cb(s, p, g, dt, user)) {
        double d;
        s->vel[1] = 0.0f;
        s->extraVy = 0.0f;
        s->flags &= ~(unsigned)NPCB_AIR;
        d = (double)h - (double)g->dist;
        s->extraVy = (float)d;
        if (dt < 2e+06f) {
            d = d / dt;
            s->extraVy = (float)d;
            if (d > 0.0) {
                if (!(d <= p->maxFollow))
                    s->extraVy = p->maxFollow;
            } else {
                float fd = (float)d, neg = -p->maxFollow;
                if (!((double)neg <= d))
                    s->extraVy = neg;
                else
                    s->extraVy = fd > 0.0f ? 0.0f : fd;
            }
        }
    }
    if (!nonZero(in[4])) {
        flags = s->flags & ~(unsigned)NPCB_JUMPHELD;
    } else {
        flags = s->flags;
        if (!(flags & 0x16) && !((double)h * 1.05f <= (double)g->dist)) {
            s->events |= 1;
            s->windUpTimer = 0.0f;
            s->flags = flags | NPCB_WINDUP;
            if ((double)s->vel[2] * s->vel[2] + (double)s->vel[0] * s->vel[0] > 0.09f)
                s->windUpTimer = (float)((double)p->windUp + 1e-06f);
            s->extraVy = 0.0f;
        }
        flags = s->flags | NPCB_JUMPHELD;
    }
    s->flags = flags;
    if (flags & NPCB_WINDUP) {
        double t = (double)dt + s->windUpTimer, v;
        float v0;
        s->windUpTimer = (float)t;
        if (t < p->windUp)
            return;
        flags = (flags & ~(unsigned)NPCB_WINDUP) | NPCB_AIR;
        s->extraVy = 0.0f;
        s->flags = flags;
        s->vel[1] = p->jumpSpeed;
        if (fabs(in[0]) < 0.01f) {
            s->flags = flags | NPCB_AIRSTART;
            s->airTimer = 0.0f;
            return;
        }
        memset(inv, 0, sizeof(inv));
        npcBodyBasis(s, M);
        for (i = 0; i < 3; i++) {
            l[i] = M[i] * s->vel[0];
            l[i] = (float)((double)l[i] + (double)M[4 + i] * s->vel[1] + (double)M[8 + i] * s->vel[2]);
        }
        v = p->airSpeed;
        if (in[0] <= 1e-06f)
            v = -v;
        v0 = (float)v;
        if (nonZero(in[5])) {
            v = v * p->airRun;
            v0 = (float)v;
        }
        l[0] = (float)v;
        mtxInverse(M, inv);
        for (i = 0; i < 3; i++) {
            s->vel[i] = inv[i] * v0;
            s->vel[i] = (float)((double)s->vel[i] + (double)inv[4 + i] * l[1] + (double)inv[8 + i] * l[2]);
        }
        s->flags &= ~(unsigned)NPCB_AIRSTART;
    }
}

/* @ 0x474240  the direction turned about the up axis by in[1] * turnRate * dt degrees (normalised again), and
 * the pitch moved towards its target at |in[3]| * pitchRate degrees / s (0x49d8d0) */
void npcBodyTurn(NPCSTATE *s, const NPCPARAMS *p, const float *in, float *out4, float dt)
{
    float rate, target;
    (void)out4;
    if (fabs(fabs(in[1])) < 1e-06f) {
        s->turnSpeed = 0.0f;
    } else {
        float out[3], len;
        rate = (float)((double)(in[1] < 0.0f ? -1.0f : 1.0f) * fabs(in[1]) * p->turnRate);
        vecRotateAxis(s->dir, s_up, (float)((double)rate * dt), out);
        s->dir[0] = out[0], s->dir[1] = out[1], s->dir[2] = out[2];
        len = (float)sqrt((double)s->dir[2] * s->dir[2] + (double)s->dir[1] * s->dir[1] +
                          (double)s->dir[0] * s->dir[0]);
        if (len < 1e-06f) {
            s->dir[0] = 0.0f, s->dir[1] = 0.0f, s->dir[2] = 1.0f;      /* 0x55e9b0 */
        } else if (!(fabs((double)len - 1.0f) < 1e-06f)) {
            double k = 1.0f / (double)len;
            s->dir[0] = (float)(k * s->dir[0]);
            s->dir[1] = (float)(k * s->dir[1]);
            s->dir[2] = (float)(k * s->dir[2]);
        }
        s->turnSpeed = rate;
    }
    rate = (float)(fabs(in[3]) * p->pitchRate);
    target = in[3] < 0.0f ? p->pitchDown : p->pitchUp;
    s->pitch = (float)moveTowards(s->pitch, target, rate, dt);
}

/* @ 0x4738d0  one step of the body: the events cleared, then on the ground the horizontal part, the vertical
 * part and the turn; in the flight mode the velocity is taken from flightVel first, then the turn and the
 * horizontal part (which splits the speed by the pitch). The position is moved by the caller. */
void npcBodyStep(NPCSTATE *s, NPCPARAMS *p, const float *in, NPCGROUND *g, float *out4, float dt, NPCGROUNDCB cb,
                 void *user)
{
    float local[4];
    if (!out4) {
        out4 = local;
        local[0] = local[1] = local[2] = local[3] = 0.0f;
    }
    s->events = 0;
    if (!p->flying) {
        npcBodyMove(s, p, in, g, out4, dt);
        npcBodyGround(s, p, in, g, out4, dt, cb, user);
        npcBodyTurn(s, p, in, out4, dt);
        return;
    }
    s->vel[0] = s->flightVel[0];
    s->vel[1] = s->flightVel[1];
    s->vel[2] = s->flightVel[2];
    npcBodyTurn(s, p, in, out4, dt);
    npcBodyMove(s, p, in, g, out4, dt);
}
