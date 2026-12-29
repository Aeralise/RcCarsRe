/* Air tricks (modern, not in the original game; include\airtrick.h). Added 2026-12-11 at the user's wish ("in the air,
 * pressing Space does tricks") for a PS2-style Stunt Race mode, approved as an exe feature limited to the game modes
 * that ask for it (rc.registerMode{airTricks = true}, Lua API 1.25).
 *
 * The original game has no air control: its Jump (0x4f3cf0, carPhysJump) acts only with a wheel touching, so in the
 * air the Jump control is free. Here, in such a mode and for a local player's car only (racers.c sets trick.car):
 *  - Jump held while no wheel touches spins the car about one of its own axes: a forward flip (nose down) by
 *    default; with Left / Right held a barrel roll that way; with Back held a flat spin (to the right, to the left
 *    with Left held). The spin is added to the body's angular momentum (rb.L, through its world inertia) towards
 *    TRICK_RATE about that axis, at most TRICK_ACCEL a second, never past the rate (the cap); the momentum the car
 *    already has about the other axes stays. limitMomentum (0x4f58e0, maxImpAng) still caps the whole |L|.
 *  - On the touchdown (a wheel contact again) the input stops acting; the spin the body has is left to the physics.
 * The car's axes are its matrix's rows (carPhysMatrix 0x4f6850): x the car's left (the world is right-handed, the
 * camera's right is dir x up, NOTES.md "Handedness"; jetDrive reads it as left as well), y up, z forward.
 *
 * The turn counting (every mode, for the Lua rc.car().trick and onLanding): from the take-off (the first pass of the
 * step without a wheel contact) the body's angular velocity in the car's frame x the pass's time is summed, in full
 * turns: pitch about the left axis (+ the nose down), roll about the forward axis (+ the top to the right), yaw
 * about the up axis (+ the nose to the right). At the touchdown they freeze and a report is queued (the airtime and
 * the up axis's y, read by racers.c for onLanding). A reset, the put back or the roll-over recovery cancels the
 * airtime without a report. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "carphys.h"
#include "rbody.h"
#include "airtrick.h"

#define TRICK_TWO_PI 6.2831853f
#define TRICK_RATE TRICK_TWO_PI             /* rad/s: one full turn in a second of airtime */
#define TRICK_ACCEL (TRICK_TWO_PI / 0.2f)   /* rad/s^2: the full rate in 0.2 s */

static float tDot(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void airTrickContact(CARPHYS *c, int nC)
{
    CARTRICK *t = &c->trick;
    if (!t->car || c->mode != 0)
        return;
    if (nC <= 0 && !t->inAir) {                 /* the take-off */
        t->inAir = 1;
        t->air = 0.0f;
        t->turns[0] = t->turns[1] = t->turns[2] = 0.0f;
    } else if (nC > 0 && t->inAir) {            /* the touchdown: frozen, reported */
        float m[16];
        carPhysMatrix(c, m);
        t->inAir = 0;
        t->landed = 1;
        t->landAir = t->air;
        t->landUp = m[5];                       /* (the up axis . (0, 1, 0)) */
    }
}

/* rebuild only, a test aid (default off): RCCARSRE_TRICKTEST=flip | rollright | rollleft | spinright | spinleft acts
 * as Jump (with that steering) held for the air tricks' input alone, for the scratch runs without key input */
static int testInput(int *back, int *left, int *right)
{
    static int read, kind;
    if (!read) {
        const char *e = getenv("RCCARSRE_TRICKTEST");
        read = 1;
        kind = !e || !*e ? 0 : !_stricmp(e, "rollright") ? 2 : !_stricmp(e, "rollleft") ? 3 :
               !_stricmp(e, "spinright") ? 4 : !_stricmp(e, "spinleft") ? 5 : 1;
    }
    *back = kind >= 4, *left = kind == 3 || kind == 5, *right = kind == 2;
    return kind;
}

void airTrickInput(CARPHYS *c, float dt, int nC)
{
    CARTRICK *t = &c->trick;
    float m[16], axis[3], I[16], dL[3], d[3], w, add, s = 1.0f;
    int k, back, left, right;
    if (t->car != 2 || c->mode != 0 || c->frozen || nC > 0 || dt <= 0.0f)
        return;
    if (!testInput(&back, &left, &right)) {
        if (!(c->ctrl[CTRL_JUMP].flags & 1))
            return;
        back = (c->ctrl[CTRL_BACK].flags & 1) != 0;
        left = (c->ctrl[CTRL_LEFT].flags & 1) != 0;
        right = (c->ctrl[CTRL_RIGHT].flags & 1) != 0;
    }
    carPhysMatrix(c, m);
    if (back) {                                 /* a flat spin: about -up to the right, +up to the left */
        s = left ? 1.0f : -1.0f;
        memcpy(axis, &m[4], sizeof(axis));
    } else if (left || right) {                 /* a barrel roll: about +forward to the right */
        s = right ? 1.0f : -1.0f;
        memcpy(axis, &m[8], sizeof(axis));
    } else                                      /* a forward flip: about +left the nose goes down */
        memcpy(axis, &m[0], sizeof(axis));
    for (k = 0; k < 3; k++)
        axis[k] *= s;
    w = tDot(c->rb.omega, axis);
    if (w >= TRICK_RATE)
        return;
    add = TRICK_RATE - w;
    if (add > TRICK_ACCEL * dt)
        add = TRICK_ACCEL * dt;
    for (k = 0; k < 3; k++)
        d[k] = axis[k] * add;
    rbInertiaWorld(&c->rb, I);                  /* 0x474d30 */
    mat3MulVec(I, d, dL);                       /* 0x474910 */
    c->rb.L[0] += dL[0], c->rb.L[1] += dL[1], c->rb.L[2] += dL[2];
    mat3MulVec(c->rb.invInertiaW, c->rb.L, c->rb.omega);
}

void airTrickAccum(CARPHYS *c, float used)
{
    CARTRICK *t = &c->trick;
    float m[16];
    if (!t->car || !t->inAir || c->mode != 0 || used <= 0.0f)
        return;
    carPhysMatrix(c, m);
    t->air += used;
    t->turns[0] += tDot(c->rb.omega, &m[0]) * used / TRICK_TWO_PI;
    t->turns[1] += tDot(c->rb.omega, &m[8]) * used / TRICK_TWO_PI;
    t->turns[2] -= tDot(c->rb.omega, &m[4]) * used / TRICK_TWO_PI;
}

void airTrickCancel(CARPHYS *c)
{
    CARTRICK *t = &c->trick;
    t->inAir = 0;
    t->landed = 0;
    t->air = 0.0f;
    t->turns[0] = t->turns[1] = t->turns[2] = 0.0f;
}
