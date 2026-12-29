/* The Stone class ('STON' 0x50c5b0): the pushable props of the levels (cans, balls, buckets, cones, bottles ...).
 * src\game\stone.c holds the class; the leaf math is in src\game\lvlmath.c (bit-exact harness). */
#ifndef STONE_H
#define STONE_H

#include <stddef.h>
#include "rbody.h"
#include "gmp.h"
#include "collreg.h"
#include "lmtint.h"

struct R3DINST;
struct CARPHYS;

typedef struct STONE {              /* 0x4f4 bytes (offsets of the 32-bit original) */
    int active;                     /* +0x000 set by the init 0x50c920, cleared by 0x50cc30 */
    unsigned char shape004[0x24];   /* +0x004 a shape record for 0x49b100 (its type 0 .. 4 at +0, its data at +0x24) */
    int drawShape;                  /* +0x028 the tick calls 0x49b100(+4, the body's matrix, 0xffff0000): not a
                                     * sound, by the colour argument a debug drawing (hypothesis; not rebuilt) */
    int settled;                    /* +0x02c 1 after 0x50d240, 0 after a hit by a car or a stone */
    int unk030;                     /* +0x030 cleared with it */
    int type;                       /* +0x034 Geom / type: 1 sphere, 2 cylinder, 3 conus, 4 bottle, 5 bucket, 6
                                     * shell, 7 kettle, 8 ballon */
    int windBlow;                   /* +0x038 ExtForces / fWindBlow */
    void *noise;                    /* +0x03c 0x49db40(0, 0x100): the wind's noise */
    unsigned unk040;
    float windTime;                 /* +0x044 */
    unsigned unk048;
    float startPos[3];              /* +0x04c the place at the init (the wind pulls back to it) */
    float start[16];                /* +0x058 the instance's matrix at GMP_INIT (0x27e puts it back) */
    unsigned char pad098[0x48];
    float radius;                   /* +0x0e0 from the tree's box: half its diagonal / sqrt(3) * 0.9 */
    float cmOffset[3];              /* +0x0e4 the centre of mass in the model (y: Geom / shiftCenterMassOY) */
    RBODY rb;                       /* +0x0f0 (rb.unk008: +0xf8 Params / coeffFrict, +0xfc coeffHookNorm) */
    float slowTime;                 /* +0x224 seconds below 0.5556 m/s (by the velocity or the momentum) */
    float slowSpinTime;             /* +0x228 seconds with the spin below 1 */
    float contactTime;              /* +0x22c grows by min(dt, 0.095); cleared at a contact and when asleep */
    float restTime;                 /* +0x230 seconds with +0x22c below 0.1 */
    int hit;                        /* +0x234 a level contact was found (0x50e4f0) */
    unsigned char hitRec[0x3c];     /* +0x238 its hit record */
    int hitSound;                   /* +0x274 set by the responses, read by the tick's sound part */
    LMTINT tint;                    /* +0x278 the light map tint's record (0x532e60), 0x20 bytes */
    unsigned char pad298[4];
    unsigned char net[4];           /* +0x29c the network state */
    int asleep;                     /* +0x2a0 */
    unsigned char pad2a4[0x4f4 - 0x2a4];
} STONE;

#ifdef _M_IX86
typedef char stone_layout_check[offsetof(STONE, rb) == 0xf0 && offsetof(STONE, slowTime) == 0x224 &&
                                offsetof(STONE, hitSound) == 0x274 && offsetof(STONE, radius) == 0xe0 &&
                                offsetof(STONE, tint) == 0x278 && offsetof(STONE, net) == 0x29c &&
                                sizeof(STONE) == 0x4f4 ? 1 : -1];
#endif

typedef struct STONESHAPE {         /* a shape's sphere table (0x14c4e68 CYLINDER, 0x14c4f48 BALLON, 0x14c50f8 SHELL,
                                     * 0x14c52e0 BUCKET, 0x14c5388 KETTLE, 0x14c54f0 BOTTLE) */
    float r[10];                    /* +0x00 */
    float pos[10][3];               /* +0x28 in the model's frame */
} STONESHAPE;

enum { SHAPE_CYLINDER, SHAPE_BALLON, SHAPE_SHELL, SHAPE_BUCKET, SHAPE_KETTLE, SHAPE_BOTTLE, SHAPE_COUNT };
extern STONESHAPE g_stoneShape[SHAPE_COUNT];

/* lvlmath.c */
void stoneSpheres(int type, float radius, const float *matrix, int *n, float (*spheres)[4]);   /* 0x50ddc0 */
void stoneRestTimers(STONE *st, float dt);                          /* 0x50f110 */
int stoneAsleep(STONE *st);                                         /* 0x50f4c0 */
void stoneLimitMomentum(STONE *st, float maxLinear, float maxAng);  /* 0x50eee0 */

/* stone.c */
int stoneProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);     /* 0x50c5b0 */
int stoneCollRegister(void);        /* the Stone's part of 0x534e70: its class and the stone-stone pair */
RBODY *stoneBody(COLLOBJ *obj);     /* what the car-stone response 0x534050 (racers.c) needs of the stone */
int stoneHitMark(COLLOBJ *obj);
const char *stoneName(COLLOBJ *obj);     /* rebuild only (Lua onObjectHit) */
const char *stoneHitSoundName(COLLOBJ *obj);     /* rebuild only (the pad's feedback) */
struct SNDCHAN *stoneHitChannel(COLLOBJ *obj);   /* rebuild only (PadSpeaker): its hit sound's channel, NULL none */
void stoneFace(struct R3DINST *inst, float x, float z);     /* rebuild only (periscope.c): turned to (x, 0, z) */
/* the network (src\net\netobj.c's component; net id 0xe, the hits) */
struct NETRING;
int stoneNetPack(struct R3DINST *inst, unsigned char *out, unsigned cap, unsigned *len);     /* 0x4ed690 */
void stoneNetUnpack(const unsigned char *in, unsigned char *out);                           /* 0x4ed5f0 */
void stoneNetApply(struct R3DINST *inst, struct NETRING *r, int i, float dt);              /* 0x4ecba0 */
void stoneNetLast(struct R3DINST *inst, struct NETRING *r, float dt);                      /* 0x4ecef0 */
/* the network part of the car-stone response 0x534050 (P0 / L0: the stone's momenta before the impulses) */
void stoneNetCarHit(COLLOBJ *stone, int carNmb, const float *P0, const float *L0);

#endif
