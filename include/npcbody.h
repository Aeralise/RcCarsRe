/* The body controller shared by the walking / flying game objects (src\game\npcbody.c, 0x4738d0 - 0x4746e0):
 * Seagull, Crab, Dog and Spider (and People without a path, which is not rebuilt). It turns an input record
 * (forward, turn, strafe, pitch, jump, run) into the body's velocity; the classes move the position themselves.
 * See research\reimpl\npc_animation.md, section 2. The three records keep the original's layouts. */
#ifndef NPCBODY_H
#define NPCBODY_H

#include <stddef.h>

typedef struct NPCPARAMS {          /* 0x80 bytes (Seagull / Crab: data + 8, People: data + 0xc) */
    unsigned unk00;                 /* +0x00 */
    int flying;                     /* +0x04 the flight mode */
    float fwdDecel;                 /* +0x08 per second (negative) */
    float fwdAccel;                 /* +0x0c */
    float fwdSpeed;                 /* +0x10 for a forward input of 1 */
    float backSpeed;                /* +0x14 for a forward input of -1 (negative) */
    float runAccel;                 /* +0x18 the run factors: of the acceleration, */
    float runSpeed;                 /* +0x1c of the speed */
    float strafeDecel;              /* +0x20 */
    float strafeAccel;              /* +0x24 */
    float strafeSpeed;              /* +0x28 */
    float strafeRunAccel;           /* +0x2c */
    float strafeRunSpeed;           /* +0x30 */
    float standHeight;              /* +0x34 the body's height above the ground */
    float unk38;
    float maxFollow;                /* +0x3c the largest ground-following speed */
    float unk40;
    float gravity;                  /* +0x44 */
    float jumpGravity;              /* +0x48 the gravity's factor while the jump input is held */
    float jumpSpeed;                /* +0x4c */
    float unk50;
    float airSpeed;                 /* +0x54 the forward speed in the air, */
    float airRun;                   /* +0x58 its run factor, */
    float airAccel;                 /* +0x5c the forward input's gain in the air */
    float windUp;                   /* +0x60 the time between the jump input and the jump */
    float unk64, unk68;
    float turnRate;                 /* +0x6c degrees / s */
    float pitchRate;                /* +0x70 degrees / s */
    float pitchUp;                  /* +0x74 the pitch's target for a pitch input >= 0, */
    float pitchDown;                /* +0x78 for a negative one */
    float unk7c;
} NPCPARAMS;

#define NPCB_AIR        2           /* state flags: airborne */
#define NPCB_JUMPHELD   4
#define NPCB_AIRSTART   8           /* the forward speed of the jump is still to be chosen */
#define NPCB_WINDUP     0x10

typedef struct NPCSTATE {           /* 0x4c bytes */
    unsigned flags;                 /* +0x00 NPCB_* */
    unsigned events;                /* +0x04 of the step: 1 jump started, 4 moving forward, 8 backward, 0x100 run */
    float pos[3];                   /* +0x08 */
    float pitch;                    /* +0x14 degrees */
    float dir[3];                   /* +0x18 unit */
    float vel[3];                   /* +0x24 world */
    float extraVy;                  /* +0x30 the ground-following speed along the up axis */
    float turnSpeed;                /* +0x34 degrees / s of the step */
    float flightVel[3];             /* +0x38 the velocity without the pitch's split (flight mode) */
    float airTimer;                 /* +0x44 */
    float windUpTimer;              /* +0x48 */
} NPCSTATE;

typedef struct NPCGROUND {          /* 0x3c bytes: the record of the ray down from the body (0x455890) */
    unsigned unk00[3];              /* +0x00 instance, mesh, face */
    float point[3];                 /* +0x0c */
    float dist;                     /* +0x18 the distance to the ground */
    unsigned flags;                 /* +0x1c bit 2: a valid level hit */
    unsigned unk20[7];
} NPCGROUND;

typedef char npcparams_check[sizeof(NPCPARAMS) == 0x80 && offsetof(NPCPARAMS, turnRate) == 0x6c ? 1 : -1];
typedef char npcstate_check[sizeof(NPCSTATE) == 0x4c && offsetof(NPCSTATE, flightVel) == 0x38 ? 1 : -1];
typedef char npcground_check[sizeof(NPCGROUND) == 0x3c && offsetof(NPCGROUND, flags) == 0x1c ? 1 : -1];

/* in[6]: [0] forward (-1 .. 1), [1] turn, [2] strafe, [3] pitch, [4] jump (a non-zero dword), [5] run (a non-zero
 * dword) */
typedef int (*NPCGROUNDCB)(NPCSTATE *s, NPCPARAMS *p, NPCGROUND *g, float dt, void *user);

void npcBodyStep(NPCSTATE *s, NPCPARAMS *p, const float *in, NPCGROUND *g, float *out4, float dt, NPCGROUNDCB cb,
                 void *user);                                                       /* 0x4738d0 */
void npcBodyMove(NPCSTATE *s, const NPCPARAMS *p, const float *in, const NPCGROUND *g, float *out4, float dt);
                                                                                    /* 0x4739a0 */
void npcBodyGround(NPCSTATE *s, NPCPARAMS *p, const float *in, NPCGROUND *g, float *out4, float dt, NPCGROUNDCB cb,
                   void *user);                                                     /* 0x473e70 */
void npcBodyTurn(NPCSTATE *s, const NPCPARAMS *p, const float *in, float *out4, float dt);    /* 0x474240 */
void npcBodyBasis(const NPCSTATE *s, float *m);                                     /* 0x4743d0 */
void npcBodyStrafeTarget(const NPCSTATE *s, const NPCPARAMS *p, const float *in, float *target, float *decel,
                         float *accel);                                             /* 0x474620 */
void npcBodyFwdTarget(const NPCSTATE *s, const NPCPARAMS *p, const float *in, float *target, float *decel,
                      float *accel);                                                /* 0x474680 */
void vec2SideFwd(const float *a, const float *b, float *side, float *fwd);          /* 0x410200 */

#endif
