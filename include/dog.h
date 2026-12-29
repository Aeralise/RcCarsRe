/* The Dog class ('DOG$' 0x518a60, src\game\dog.c), its bit-exact leaf (src\game\lvlmath.c, harness\npctest.c)
 * and the walkers' collision move 0x473130 (src\game\npcmove.c; the Dog's and the Spider's 0x5155a0). */
#ifndef DOG_H
#define DOG_H

struct GMPADDR;
struct R3DSCENE;

/* the sliders of Settings\dog.ini (0x519f20, 0x51a340); the original keeps them in globals */
typedef struct DOGSET {
    float coneAngle;                /* 0x14ef224 ConeAngle (degrees) */
    float radNear;                  /* 0x14ef228 RadNear * 0.01 */
    float radFarFar;                /* 0x14ef22c RadFar_Far * 0.01 */
    float radFarNear;               /* 0x14ef230 RadFar_Near * 0.01 */
    float radReach;                 /* 0x14ef234 RadReach * 0.01 */
    float timeAttack;               /* 0x14ef238 TimeAttack * 0.01 (seconds) */
    float aniSpeed;                 /* 0x14ef418 AniSpeed * 0.01 (the "run" sequence's speed) */
} DOGSET;

/* lvlmath.c: 0x519cf0  the point the dog runs to, near the car (dogPos, the car's predicted place, its flattened
 * direction, the approach factor 0 .. 1); 1 when the dog is within RadReach of it */
int dogTarget(const DOGSET *s, const float *dogPos, const float *carPos, const float *carDir, float factor,
              float *out);

/* npcmove.c: the move record (0x40 bytes; the Dog's data + 0x130) and the move 0x473130 */
typedef struct NPCMOVEREC {
    unsigned flags;                 /* +0x00 1 capsule (query 0x140 / 0xc0), 4 query flag 1, 8 no scene filter
                                     * (query flag 4), 0x10 two shapes, 0x20 */
    float shape[3];                 /* +0x04 {y offset (the sphere's centre is pos.y - this), capsule height, radius} */
    float shape2[3];                /* +0x10 (flag 0x10) */
    float shape3[3];                /* +0x1c (flag 0x10) */
    unsigned filterA, filterB;      /* +0x28 / +0x2c the arguments of 0x452930 / 0x4529d0 (without flag 8) */
    unsigned qflags;                /* +0x30 more query flags */
    void *cbV, *cbH, *cbH2;         /* +0x34 / +0x38 / +0x3c the callbacks */
} NPCMOVEREC;

/* 0x473130(scene, from, to, rec, outFlags, user, 1): moves `from` towards `to`: first along y (0x473190), then in
 * x / z (0x473400), a sphere against the level; returns the hits' or */
int npcMove(struct R3DSCENE *scene, float *from, const float *to, const NPCMOVEREC *rec, unsigned *outFlags,
            void *user);

/* dog.c */
int dogProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);    /* 0x518a60 */
int dogCollRegister(void);          /* the Dog's part of 0x534e70 */

#endif
