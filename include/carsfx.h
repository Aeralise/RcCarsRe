/* The cars' effects (0x531430 - 0x531d90 the hub, car data + 0x5d40; src\game\carsfx.c) and the tyre traces
 * (0x52f1c0 - 0x530250; src\game\cartrace.c). research\reimpl\car_effects.md has the map. */
#ifndef CARSFX_H
#define CARSFX_H

#include "tex.h"

struct CARPHYS;
struct R3D_CAMERA;

/* ---- the tyre traces ---- */

typedef struct TRACEVERT {          /* a 0x50-byte world vertex of the original (the parts used) */
    float pos[3];                   /* +0x00 */
    unsigned color;                 /* +0x0c */
    float u, v;                     /* +0x10 / +0x14 */
} TRACEVERT;

typedef struct TRACESEG {           /* 0xe0 bytes in the original */
    float time;                     /* +0x00 the time left (timeLife at the start) */
    float strength;                 /* +0x04 by the surface */
    float point[3];                 /* +0x08 the contact point raised by 0.01 along the normal */
    float normal[3];                /* +0x14 */
    float side[3];                  /* +0x20 normal x the velocity's direction */
    int end;                        /* +0x2c 1 the strip's last point so far (cleared when a point follows) */
    int flip;                       /* +0x30 1 the direction changed here (forward / reverse) */
    int fwd;                        /* +0x34 the car moved forwards */
    float length;                   /* +0x38 the strip's length up to the point */
    TEXTURE *tex;                   /* +0x3c */
    TRACEVERT left, right;          /* +0x40 / +0x90 */
#ifdef RC_NATIVE_RENDER
    float deform;                   /* (native renderer, DepthTracks) the surface's rut depth (m, material.c), 0 none */
    int kind;                       /* ... 0 dry sand, 1 wet sand, 2 mud, 3 straw */
    int only3d;                     /* ... a surface the original has no tracks on (mud, straw): no flat strip */
    float half, shift;              /* ... half the tyre's tread width on the ground (m), the tyre's middle beside the
                                     * contact point (m along side) (nrtread.c) */
    float turn;                     /* ... the tread's turns per metre of the way, signed: + the strip's x along side */
    float slip;                     /* ... 0 rolling .. 1 spinning, locked or sliding: the tread smears */
    int slice;                      /* ... the tyre's tread strip, -1 none */
    float dirt, dirtRgb[3];         /* (TrackDirt) the sand or mud the wheel still carried here 0 .. 1, its colour */
    int hay;                        /* ... straw: its 3D blades lie in the track (Grass) */
#endif
} TRACESEG;

#define TRACE_SEGS 0x30             /* the largest capacity (the original's buffer has room for 0x100) */

typedef struct TRACEHDR {           /* the head of a ring buffer (0xe018 bytes with its segments) */
    int active;                     /* +0x00 the strip goes on */
    int hitMesh, hitFace;           /* +0x04 / +0x08 the last point's mesh id and face (the hit record's +4, +8) */
    int cap;                        /* +0x0c 0x20 wheels 0, 1; 0x30 the others; halved for an AI's car */
    int oldest;                     /* +0x10 */
    int newest;                     /* +0x14 -1: empty */
} TRACEHDR;

typedef struct TRACEBUF {
    TRACEHDR h;
    TRACESEG seg[TRACE_SEGS];       /* +0x18 */
#ifdef RC_NATIVE_RENDER
    struct { float half, mid, radius; int slice, ok, tyres, age; } tread;   /* (native renderer) the wheel's tyre measured */
    struct { float p[3], side[3], depth, half, turn, slip, strength, way, push, dir[3]; int kind, ok; } last;
    struct { float load, len, rgb[3], fromRgb[3]; const TEXTURE *from; } carry;
                                    /* (TrackDirt) on the tyre: how much, the way it lasts (m), its colour; the mean colour of
                                     * the ground it is from */
                                    /* ... the last print; push: the way (m) the locked wheel has pushed the snow along dir */
#endif
} TRACEBUF;

typedef struct TRACEBLOCK {         /* 0x540a0 bytes in the original */
    TEXTURE *tex[4];                /* +0x00 t_halfdry_tire2_1 .. 4, by the tyre upgrade */
    TRACEBUF buf[6];                /* +0x10 one per wheel (only 0 .. 3 are fed) */
} TRACEBLOCK;

/* src\game\sfxmath.c: the leaf functions (harness\sfxtest.c) */
int traceRingNext(int i, int cap);                                  /* 0x5301b0 */
int traceRingPrev(int i, int cap);                                  /* 0x530240 */
int traceNext(const TRACEHDR *h, int i);                            /* 0x5301c0 */
int tracePrev(const TRACEHDR *h, int i);                            /* 0x530200 */
int traceClassify(const float *prev, const float *cur, const float *pt, float maxLen, float maxHeight); /* 0x52fcd0 */
unsigned traceColor(double f);                                      /* the colour part of 0x52fe70 */
double traceFade(float time, float strength, float timeLife);      /* the strength part of 0x52fe70 */

/* src\game\cartrace.c */
void traceLoadSettings(int reload);                                 /* 0x530250 */
TRACEBLOCK *traceCreate(const struct CARPHYS *c, int player);       /* 0x52f1c0 */
void traceDestroy(TRACEBLOCK *b);                                   /* 0x52f440 */
void traceRaceReset(TRACEBLOCK *b);     /* (native renderer DepthTracks, not in the original) */
int traceFrame(TRACEBLOCK *b, const struct CARPHYS *c, int player, float dt);   /* 0x52f310 */
void traceDraw(TRACEBLOCK *b, struct R3D_CAMERA *cam, int own);     /* 0x52f3c0 */

/* ---- the hub ---- */

struct R3DOBJ;

typedef struct CARDIRT {            /* the dirt pass's state in the car's data (+ 0x5ca8 ..; set by 0x507f30) */
    int changed;                    /* +0x5cc0 the textures or the factor changed (read by the dead software path) */
    TEXTURE *baseA;                 /* +0x5cc8 the body's skin car_askin<car><paint> (set with the paint) */
    TEXTURE *a0, *a1;               /* +0x5ccc / +0x5cd0 the two dirt textures blended over it */
    TEXTURE *baseB;                 /* +0x5cd4 car_bskin<car><paint> (the 2nd and 3rd models) */
    TEXTURE *b0, *b1;               /* +0x5cd8 / +0x5cdc */
    float factor;                   /* +0x5ce0 255 - the blend's byte (the pass's TEXTUREFACTOR) */
    struct R3DOBJ *body;            /* +0x5d08 ENVIR_CAR_BODY_body, else ENVIR_CAR_BODY, of the main model */
    struct R3DOBJ *lodBody[3];      /* +0x5d0c the same of LOD1 .. LOD3 (0x5072a0) */
    TEXTURE *own[4];                /* (modern: an added car's own dirt textures, cardirt.c carDirtSetup) */
    int ownCount;                   /* (0: the PC model's set) */
} CARDIRT;

typedef struct CARSFX {             /* car data + 0x5d40 -> 0x18 bytes */
    TRACEBLOCK *trace;              /* +0x00 */
    void *wake;                     /* +0x04 (0x528e50; src\game\carwater.c) */
    void *waterline;                /* +0x08 (0x526190; src\game\carwater.c) */
                                    /* +0x0c the water records: CARPHYS.water (carphys.c) */
    float dirt;                     /* +0x10 the dirt level, 0 .. 3000 */
    void *burst;                    /* +0x14 the burst smoke's EMITTER (0x52d100, src\game\burst.c) */
    CARDIRT dirtPass;               /* (rebuild only: kept here; the original has it in the car's data) */
    int dustMade;                   /* (rebuild only: the dust particles made so far, for RCCARSRE_PARKTEST's log) */
} CARSFX;

/* src\game\sfxmath.c */
int dirtIndex(float level, int count, int forced, int forcedIdx, float *blend);    /* 0x531d90 (the arithmetic) */
float dirtFactor(float blend);                                      /* 0x507f30 (the factor) */

/* src\game\cardirt.c: the dirt on the body */
int carDirtInitAll(void);                                           /* 0x531500 (the textures' part) */
void carDirtForce(const char *cmd);                                 /* 0x532600 the console's dt0 .. dt5 / dtx */
#ifdef RC_NATIVE_RENDER
float carDirtLevel(const struct CARPHYS *c);                         /* (native renderer DepthDirt) the level, 0 .. 3000 */
void carDirtSkins(struct CARPHYS *c, TEXTURE **skin, TEXTURE **art);    /* ... two skins and their dirt pictures */
#endif
/* (0x5072a0 / 0x50c100: the bodies of the main model and of the LOD models (lodRoots NULL: none), the skins) */
void carDirtSetup(struct CARPHYS *c, int paint, struct R3DOBJ *const *lodRoots);
void carDirtUpdate(struct CARPHYS *c, int player);                  /* 0x531d90 */
int carDirtDraw(struct R3D_CAMERA *view, struct CARPHYS *c, int lod);   /* 0x508060 (lod: the view's, -1 .. 2) */

float sfxSlider(int reload, const char *section, const char *key, int def, float div);     /* 0x532580 */
CARSFX *carSfxCreate(struct CARPHYS *c, int player);                /* 0x5317c0 (after the water records) */
void carSfxDestroy(struct CARPHYS *c);                              /* 0x531ad0 */
void carSfxFrame(struct CARPHYS *c, int player, float dt);          /* 0x531b90 (after the records and the light) */
void carSfxDraw(struct CARPHYS *c, struct R3D_CAMERA *cam, int own, int player);   /* 0x531c20 */
void carSfxRaceReset(struct CARPHYS *c);                            /* 0x4fcbd0 (the hub's part) */

#endif
