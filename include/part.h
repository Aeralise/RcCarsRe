/* The particle system (class 'PART' "$$$Particles$$$": 0x476ec0 - 0x478370 the emitters, 0x4591b0 - 0x459ae0 the
 * renderer's part; src\game\part.c, leaves in src\game\sfxmath.c). research\reimpl\car_effects.md section 1.
 * The two records keep the original's field order; in the 32-bit harness build they have the original's layout
 * (checked below), so the leaf functions can be compared on the same memory. */
#ifndef PART_H
#define PART_H

#include "tex.h"
#include "r3d_camera.h"

struct GMPADDR;
struct SPLINE;
typedef struct EMITTER EMITTER;
typedef struct PARTICLE PARTICLE;
typedef struct PARTMOD PARTMOD;

/* emitter flags (+0x00) */
#define EMF_HIDDEN      0x01        /* not collected for the views (cleared by every step) */
#define EMF_KEEP        0x02        /* stays when its time is over and no particle is left */
#define EMF_SUBSTEP     0x04        /* steps of at most 0.02 s */
#define EMF_ADDITIVE    0x10
/* emitter flags2 (+0x04) */
#define EMF2_SIZE_DIST  0x0080      /* the size by the distance line, clamped to size min .. max */
#define EMF2_NO_FADE    0x0200      /* alpha does not follow the life left */
#define EMF2_UNSUPP     0x0400
#define EMF2_NO_DEPTH   0x1000      /* new particles get PF_NO_DEPTH */
/* particle flags (+0x00) */
#define PF_NO_DEPTH     0x02        /* drawn with material flag 0x200000 */
#define PF_BEHIND       0x04        /* not in front of the camera's near plane at the last projection */
#define PF_PRESET       0x08        /* the template's scale / life are kept, no particle modules */

struct PARTMOD {                    /* 0x10 bytes: an emit module (0x476ec0) or a particle module (0x476fb0) */
    int id;                         /* +0x00 */
    void *cb;                       /* +0x04 PARTEMITCB / PARTPARTCB */
    unsigned flags;                 /* +0x08 0x1000000: its data was allocated */
    void *data;                     /* +0x0c */
};

/* emit module: msg 0 create (arg: the create parameter), 1 attached, 2 a step (arg: &dt), 4 free, 5 an object is
 * destroyed (arg: the object; 0 ends the emitter) */
typedef int (*PARTEMITCB)(int msg, PARTMOD *m, EMITTER *e, void *arg);
/* particle module: msg 0 create, 1 attached, 4 free, 5 a new particle (p), 6 set the parameters (arg) */
typedef int (*PARTPARTCB)(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg);

struct PARTICLE {                   /* 0x74 bytes + the emitter's extra bytes */
    unsigned flags;                 /* +0x00 PF_* */
    float twist;                    /* +0x04 */
    float life;                     /* +0x08 */
    float lifeLeft;                 /* +0x0c below 0: free */
    float pos[3];                   /* +0x10 */
    float unk1c[3];
    float vel[3];                   /* +0x28 */
    float alpha;                    /* +0x34 0 .. 255 (set at every projection) */
    float r, g, b;                  /* +0x38 0 .. 255 */
    float scaleX, scaleY;           /* +0x44 */
    float angle;                    /* +0x4c degrees */
    EMITTER *emitter;               /* +0x50 */
    int tex;                        /* +0x54 index into the renderer's table 0x836d3c, -1: the emitter's */
    int prev, next;                 /* +0x58 / +0x5c pool indices */
    int unk60;
    float sx, sy, depth;            /* +0x64 near-plane window x, y and the camera depth */
    int unk70;
};

struct EMITTER {                    /* 0x19c bytes: the descriptor given to 0x477250 and the gmp object's data */
    unsigned flags;                 /* +0x000 EMF_* */
    unsigned flags2;                /* +0x004 EMF2_* */
    int unk008;
    float rate;                     /* +0x00c particles a second */
    float life;                     /* +0x010 the emitter's time */
    float accel[3];                 /* +0x014 */
    int count;                      /* +0x020 the pool's particles */
    int psize;                      /* +0x024 bytes of one */
    TEXTURE *tex;                   /* +0x028 */
    int unk02c[2];
    float pos[3];                   /* +0x034 */
    float prev[3];                  /* +0x040 the position at the last step's end */
    float matrix[16];               /* +0x04c */
    float alpha;                    /* +0x08c */
    float unk090;
    float r, g, b;                  /* +0x094 */
    float sizeXMin, sizeXMax;       /* +0x0a0 / +0x0a4 */
    float unk0a8;
    float sizeYMin, sizeYMax;       /* +0x0ac / +0x0b0 */
    float unk0b4;
    float distMin, distMax;         /* +0x0b8 / +0x0bc */
    float bias;                     /* +0x0c0 added to the depth for the sort and the z */
    int unk0c4;
    struct SPLINE *splR, *splG, *splB;      /* +0x0c8 colour over life left / life (all three or none) */
    int (*drawCb)(EMITTER *e, PARTICLE *p, float *hx, float *hy, unsigned *color);     /* +0x0d4 */
    int (*preDrawCb)(R3D_CAMERA *cam, PARTICLE *p);                                    /* +0x0d8 */
    void *unk0dc;
    int (*emitFn)(EMITTER *e, float dt);    /* +0x0e0 (default 0x4776e0) */
    int nEmitMod;                   /* +0x0e4 */
    int nPartMod;                   /* +0x0e8 */
    PARTMOD *emitMod[10];           /* +0x0ec */
    PARTMOD *partMod[10];           /* +0x114 */
    int (*update)(EMITTER *e, PARTICLE *p, float *dt);  /* +0x13c 0 kills the particle */
#ifdef _M_IX86
    unsigned addrId;                /* +0x140 the gmp address (class, number) */
    int addrNmb;                    /* +0x144 */
#else
    struct GMPADDR *addr;           /* (64-bit: the address itself) */
#endif
    int view;                       /* +0x148 -1: every view, else the view's index (+0x23c) */
    float clip[4];                  /* +0x14c (set per view by 0x4599c0, not read by the code rebuilt) */
    float vpScaleX, vpScaleY;       /* +0x15c / +0x160 the viewport's width / 640, height / 480 */
    float sizeXK, sizeXD;           /* +0x164 / +0x168 size by distance: x = K depth + D */
    float sizeYK, sizeYD;           /* +0x16c / +0x170 */
    float timeLeft;                 /* +0x174 below 0: nothing is emitted */
    float frac;                     /* +0x178 the fraction of a particle carried over */
    int alive;                      /* +0x17c */
    int emitted;                    /* +0x180 by the last step */
    int freeHead;                   /* +0x184 */
    int first;                      /* +0x188 */
    int lastAtStart;                /* +0x18c */
    int last;                       /* +0x190 */
    unsigned char *pool;            /* +0x194 */
    void *user;                     /* +0x198 freed with the emitter */
};

#ifdef _M_IX86
typedef char part_layout_check[(sizeof(PARTICLE) == 0x74 && sizeof(EMITTER) == 0x19c &&
                                offsetof(EMITTER, alpha) == 0x8c && offsetof(EMITTER, drawCb) == 0xd4 &&
                                offsetof(EMITTER, update) == 0x13c && offsetof(EMITTER, timeLeft) == 0x174 &&
                                offsetof(EMITTER, pool) == 0x194 && offsetof(PARTICLE, sx) == 0x64) ? 1 : -1];
#endif

/* src\game\sfxmath.c: the leaves (harness\sfxtest.c) */
int partEmitCount(float rate, float dt, float *frac, float timeLeft);       /* 0x4776e0 (the count) */
void partEmitPoint(const float *prev, const float *pos, int i, int n, float *out);     /* 0x4776e0 (the place) */
typedef struct PARTSLICE {          /* the loop state of 0x478070 */
    float v[3];                     /* (prev - pos) / dt */
    float left;                     /* the time left */
    float slice;                    /* the next step: the time left, at most 0.02 */
} PARTSLICE;
void partSliceBegin(PARTSLICE *s, const float *prev, const float *pos, float dt);      /* 0x478070 */
int partSliceNext(PARTSLICE *s, float *pos);    /* 0: done; else pos moved, s->slice is the step to take */
void partSliceDone(PARTSLICE *s);
int partProject(const R3D_CAMERA *cam, PARTICLE *p, float *sortDepth);      /* 0x459ae0 (without the list) */
void partFade(PARTICLE *p);                                                 /* 0x459ae0 (the alpha) */
unsigned partColor(const PARTICLE *p, int additive);                        /* the colour of 0x459290 */

/* src\game\part.c */
int partRegisterClass(void);                                                /* 0x4771e0 (from 0x4a37a0) */
PARTMOD *partEmitModCreate(EMITTER *desc, int id, PARTEMITCB cb, unsigned flags, void *param);    /* 0x476ec0 */
int partEmitModAdd(EMITTER *desc, PARTMOD *m);                              /* 0x476f10 */
PARTMOD *partPartModCreate(EMITTER *desc, int id, PARTPARTCB cb, unsigned flags, void *param);    /* 0x476fb0 */
int partPartModAdd(EMITTER *desc, PARTMOD *m);                              /* 0x477010 */
int partPartModSet(EMITTER *e, int id, int msg, PARTICLE *p, void *arg);    /* 0x477120 */
PARTMOD *partScaleModule(EMITTER *desc, float x, float xDisp, float y, float yDisp);   /* 0x477900 (id 0xb) */
int partScaleSet(EMITTER *e, float x, float xDisp, float y, float yDisp);   /* 0x477940 */
PARTMOD *partLifeModule(EMITTER *desc, float life, float disp);             /* 0x477860 (id 5) */
int partLifeSet(EMITTER *e, float life, float disp);                        /* 0x477890 */
PARTMOD *partVelocityModule(EMITTER *desc, const float *dir, float span);   /* 0x4778c0 (id 0xa) */
/* 0x476ec0(desc, id, 0x477620, flags, object): the emitter follows the object's matrix; owner is what
 * partOwnerGone is called with when the object goes */
PARTMOD *partFollowModule(EMITTER *desc, int id, unsigned flags, void *owner, const float *matrix);
EMITTER *partCreate(const EMITTER *desc, float seconds, int extra);         /* 0x477250 */
void partDestroy(EMITTER *e);                                               /* 0x4772d0 */
int partSpawn(EMITTER *e, const PARTICLE *tmpl);                            /* 0x477f50 */
int partEmitDefault(EMITTER *e, float dt);                                  /* 0x4776e0 */
void partOwnerGone(void *owner);            /* the class's message 0x7d for an object that is destroyed */
void partKillAll(void);                     /* 0x477230: every emitter's particles (message 0x8d) */
double partRand(void);                      /* rand() * 3.051851e-05, 0 .. 1 (0x54826e) */
/* the renderer's side (0x459210 / 0x459230), called by rend.c's camera pass */
void partRendBegin(R3D_CAMERA *cam);
void partRendDraw(void);

#endif
