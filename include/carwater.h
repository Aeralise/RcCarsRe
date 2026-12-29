/* The car's water effects (config VIDEO / VIDEO_WaterTrace; src\game\carwater.c, leaves in src\game\sfxmath.c):
 *  - the spray of a wheel that cuts the water's surface: a particle emitter per water record (0x527f90 - 0x528b60);
 *  - the wake: a quad on the water behind the rear wheels and the body (0x528e50 - 0x529b90);
 *  - the waterline: a quad where a wheel / the body's lower half cuts the surface (0x526190 - 0x526c40).
 * research\reimpl\car_effects.md section 5. The records have the original's layout (no pointers), so the leaves
 * are compared on the original's memory (harness\sfx3test.c). */
#ifndef CARWATER_H
#define CARWATER_H

#include "part.h"

struct CARPHYS;
struct R3D_CAMERA;

/* ---- the spray ---- */

typedef struct SPRAYUSER {          /* the emitter's user data, 0x38 bytes */
    int player;                     /* +0x00 the car is a player's active one */
    struct CARPHYS *car;            /* +0x04 */
    int rec;                        /* +0x08 the water record (a wheel; 4 / 5 of a four-wheeled car: the body's) */
    float dir[3];                   /* +0x0c the car's z axis in the water's plane, normalised */
    float normal[3];                /* +0x18 the water's normal: the constant (0, 1, 0) */
    float side[3];                  /* +0x24 dir x normal, turned over for the even records */
    float depth;                    /* +0x30 the record's depth (centre over the water) */
    float chord;                    /* +0x34 half of the wheel's chord at the surface: sqrt(r^2 - depth^2) */
} SPRAYUSER;

typedef struct SPRAYSET {           /* the sliders WATER_SPRAY (0x528b60) that the particles read */
    float shiftX;                   /* 0x165b6e0 ShiftX / 1000 - 0.5 */
    float angInc;                   /* 0x165b6e4 AngleIncidence, degrees */
    float angIncDisp;               /* 0x165b6e8 AngleIncidenceDisp */
    float angSpan;                  /* 0x165b6ec AngleSpan, degrees */
    float velLen;                   /* 0x165b6f0 VelLen / 100 */
    float velLenDisp;               /* 0x165b6f4 VelLenDisp / 100 */
    float oscLen;                   /* 0x165b6f8 OscillationLen / 100 */
    float speedDecay;               /* 0x165b6fc SpeedDecay / 100 */
    float scale;                    /* 0x575dcc Scale / 10 */
    float timeScale;                /* 0x575dd0 TimeScale / 100 */
} SPRAYSET;

/* a spray particle's extra bytes (particle + 0x70, 0x18 bytes): [0 .. 2] the base point, [3 .. 5] the axis the
 * particle shakes along */
#define SPRAY_EXTRA 0x18

/* src\game\sfxmath.c */
double sfxSpeedKmh(const float *v);                                                 /* 0x50b810 (the arithmetic) */
double sprayChord(float depth, float r);                                            /* 0x528b30 */
int sprayGate(SPRAYUSER *u, float radius, double speed);                            /* 0x5280e0 (0x528155 ..) */
float sprayRate(double spline, float chord, float radius);                          /* 0x5280e0 (0x5281e0 ..) */
void sprayFrame(SPRAYUSER *u, const float *z);                                      /* 0x5280e0 (0x528229 ..) */
void sprayParticle(PARTICLE *p, float *ext, const SPRAYUSER *u, const float *epos, const SPRAYSET *s,
                   int (*rnd)(void));                                                /* 0x528390 (message 5) */
int sprayUpdate(PARTICLE *p, float *ext, const float *dir, const float *carVel, float dt, const SPRAYSET *s,
                int (*rnd)(void), int mode);                                                 /* 0x5288f0 */

/* ---- the wake and the waterline ---- */

typedef struct WATERVERT {          /* a 0x50-byte world vertex of 0x45b300 (the parts used) */
    float pos[3];                   /* +0x00 */
    unsigned color;                 /* +0x0c */
    float u0, v0;                   /* +0x10 */
    float u1, v1;                   /* +0x18 the second layer's: the unit quad (set at the draw) */
    float pad[12];
} WATERVERT;

typedef struct WAKEREC {            /* 0x15c bytes */
    int fwd;                        /* +0x00 the car moves forwards (its velocity at the point . its z axis) */
    int active;                     /* +0x04 */
    float scroll;                   /* +0x08 the texture's v offset, 1 .. 100 */
    float a;                        /* +0x0c the v length of the quad's first side (AnimDUVMin .. Max) */
    int aSign;                      /* +0x10 its direction of change */
    float b;                        /* +0x14 the second side's */
    int bSign;                      /* +0x18 */
    WATERVERT v[4];                 /* +0x1c */
} WAKEREC;

typedef struct WAKESET {            /* the sliders wtr_trace (0x529b90) */
    float forwZ, backZ;             /* 0x165b704 / 0x165b708  / 100 */
    float forwX, backX;             /* 0x575e2c / 0x575e30 */
    float forwZBody, backZBody;     /* 0x165b70c / 0x165b710 */
    float forwXBody, backXBody;     /* 0x575e34 / 0x575e38 */
    unsigned char forwA, backA;     /* 0x165b714 / 0x165b715 */
    float duvSpeed;                 /* 0x165b718 AnimDUVSpeed / 100 */
    float duvMin, duvMax;           /* 0x575e3c / 0x575e40 */
} WAKESET;

typedef struct WLINEREC {           /* 0x14c bytes */
    int active;                     /* +0x00 */
    float voff;                     /* +0x04 the texture's v offset, 0 .. 100 */
    float timer;                    /* +0x08 since the last step of the offset */
    WATERVERT v[4];                 /* +0x0c */
} WLINEREC;

typedef struct WLINESET {           /* the sliders whr_horse (0x526c40) */
    float forwZ, forwX;             /* 0x165b514 / 0x575bd4  / 100 */
    float forwZBody, forwXBody;     /* 0x165b518 / 0x575bd8 */
    unsigned char forwA;            /* 0x165b51c */
    float normalOffset;             /* 0x165b524 NormalOffset / 1000 */
    float animDelay;                /* 0x165b520 AnimDelay / 100 */
} WLINESET;

typedef char carwater_layout_check[(sizeof(WATERVERT) == 0x50 && sizeof(WAKEREC) == 0x15c &&
                                    sizeof(WLINEREC) == 0x14c) ? 1 : -1];

/* src\game\sfxmath.c */
int wakeGate(WAKEREC *rec, int in, float *depth, float radius, double speed, const float *vel,
             const float *zAxis);                                                   /* 0x529040 (.. 0x529168) */
void wakeStart(WAKEREC *rec, const WAKESET *s, const int *rnd);                     /* 0x529040 (0x529170 ..) */
void wakeQuad(WAKEREC *rec, int recIdx, float d, float radius, float speed, const float *pos,
              const float *normal, float waterY, const float *xAxis, const float *zAxis, int hasSpline,
              double spline, float dt, const WAKESET *s);                           /* 0x529040 (0x529209 ..) */
void wakeBounce(float *x, int *sign, const WAKESET *s);                             /* 0x529ab0 */
double wlineChord(float hi, float lo, float x0, float x1, float x);                 /* 0x526be0 */
int wlineUpdate(WLINEREC *rec, int body, int in, float depth, float radius, const float *pos,
                const float *normal, float waterY, const float *dir, const float *aux, float width, float dt,
                const WLINESET *s);                                                 /* 0x526450 */

/* src\game\carwater.c */
int sprayCreateEmitter(struct CARPHYS *c, int player, int rec);                     /* 0x527f90 */
void *wakeCreate(struct CARPHYS *c);                                                /* 0x528e50 */
void wakeDestroy(void *block);                                                      /* 0x529000 */
int wakeFrame(void *block, struct CARPHYS *c, float dt);                            /* 0x528f10 */
void wakeDraw(void *block, const struct CARPHYS *c, struct R3D_CAMERA *cam);        /* 0x528fa0 */
void *wlineCreate(struct CARPHYS *c);                                               /* 0x526190 */
void wlineDestroy(void *block);                                                     /* 0x526410 */
int wlineFrame(void *block, struct CARPHYS *c, float dt);                           /* 0x5262b0 */
void wlineDraw(void *block, const struct CARPHYS *c, struct R3D_CAMERA *cam);       /* 0x526350 */

#endif
