/* The car's physics (src\phys\carphys.c): the rigid body (car data + 0x57f4), the wheels (+0x5934, 0x68 each) with
 * the kinematic suspension, the forces (springs, air, tyres) and the step with its collision handling. */
#ifndef CARPHYS_H
#define CARPHYS_H

#include "rbody.h"
#include "carboost.h"

struct R3DINST;
struct GMPADDR;
struct RACECAR;

typedef struct CARWHEEL {           /* car data + 0x5934 + i * 0x68 (the parts used) */
    float radius;                   /* +0x00 */
    float spin;                     /* +0x04 the wheel's turn angle in radians, -2 pi .. 2 pi (0x4ef3f0) */
    float roll;                     /* +0x08 the rolling rate, rad/s */
    float rollTarget;               /* +0x0c its target: the ground speed under the wheel / radius */
    float slip;                     /* +0x10 the spin-out ("burnout") rate, rad/s */
    float attach[3];                /* +0x14 in the car frame */
    float k;                        /* +0x20 the spring: m * 10 / (n * kPos) */
    float kSpeed;                   /* +0x24 */
    float s;                        /* +0x28 the extension (state [13 + i]) */
    float length, lenMin, lenMax;   /* +0x2c .. +0x34 */
    float kPos;                     /* +0x38 */
    float ds;                       /* +0x3c the last change of s (state [19 + i]) */
    float s2;                       /* +0x40 (state [26 + i]): radius * 0.02 after a step (0x4fbfd0) */
    float drive[3];                 /* +0x54 the drive force of the last step (0x4ee750) */
} CARWHEEL;

/* the 0x98-byte contact record of 0x4eff70 (the parts used) */
typedef struct CARCONTACT {
    void *hitObj;                   /* +0x04 the level hit's mesh (an R3DOBJ; 0x455730 finds it from +0 / +4) */
    int hitFace;                    /* +0x08 its face */
    RBODY *bodyA;                   /* +0x3c the body the contact belongs to */
    RBODY *bodyB;                   /* +0x40 the second body (a car against a car), NULL against the level */
    int valid;                      /* +0x4c */
    float point[3];                 /* +0x58 the body's point: the centre less the radius along the normal */
    float hit[3];                   /* +0x64 the level's point (also the hit record's +0x0c) */
    float normal[3];                /* +0x70 from the level towards the sphere's centre */
    int wheel;                      /* +0x94 a wheel's sphere */
} CARCONTACT;

typedef struct CARCTRL {            /* car data + 0x574c + 8 * action (NOTES: 1 Boost, 2 Left, 3 Right, 4 Forw, ..) */
    unsigned flags;                 /* bit 0 held; 2 digital, 4 an analogue joystick key, 8 a key of flag 1 (the
                                     * map's bits 3 / 1 / 2, 0x4fc823) */
    float value;
} CARCTRL;

enum { CTRL_BOOST = 1, CTRL_LEFT, CTRL_RIGHT, CTRL_FORW, CTRL_BACK, CTRL_JUMP, CTRL_BRAKE, CTRL_RESET };

typedef struct CARSTATE {          /* the saved state (0x4f52f0 / 0x4f5400: 32 floats in the original) */
    RBODY rb;                       /* [0..12]: pos, quat, P, L (the rest follows from them) */
    float s[6], ds[6], s2[6];       /* [13..18], [19..24], [26..31] */
    float steer;                    /* [25] */
} CARSTATE;

/* The contact log of a frame (car data + 0x4554, 0x465 dwords; 0x4f68a0), read by the car's sounds
 * (src\game\carsnd.c): the parts used of a 0x70-byte record and of the block. */
typedef struct CARHITREC {
    const void *obj;                /* +0x18 the level hit record: its mesh */
    int face;                       /*       and face (0x535130 gives the surface id) */
    int hit;                        /* +0x54 1 a hit: the point's velocity is more than 145 degrees from the normal */
    float speed;                    /* +0x5c the impact speed |v . n| * 3.6, km/h */
} CARHITREC;

typedef struct CARHITLOG {
    int surface;                    /* +0x4554 the summary (0x4f6a10): the surface id, 0 none */
    int hit;                        /* +0x4558 1 hit, 0 touch */
    float speed;                    /* +0x455c km/h */
    int nWheel;                     /* +0x4560 the wheels' contacts (at most 20) */
    CARHITREC wheel[20];            /* +0x4564 */
    int nBody;                      /* +0x4e24 the body's contacts */
    CARHITREC body[20];             /* +0x4e28 */
} CARHITLOG;

/* The car's water records (car data + 0x5d40 -> + 0xc, 0x150 bytes; made by 0x5317c0, filled by 0x531f60, read
 * by 0x531c80): the body box's centre relative to the car and its height, then 0x28 bytes per wheel, one for the
 * body (index nWheels) and one for the body's lower half (index nWheels + 1). */
typedef struct CARWATERREC {
    int in;                         /* +0x10 in water: the centre is less than `radius` over the surface */
    float depth;                    /* +0x14 the centre's height over the water (negative: under it) */
    float y;                        /* +0x18 the water's height */
    float pos[3];                   /* +0x1c the centre tested */
    float normal[3];                /* +0x28 the water face's normal (interim: the stand-in ray's triangle) */
    float radius;                   /* +0x34 the wheel's radius / half the body's height */
} CARWATERREC;

typedef struct CARWATER {
    int made;                       /* car data + 0x5d40 != 0 */
    float body[3];                  /* +0x00 the centre of the body object's box less the car's position */
    float bodyH;                    /* +0x0c the box's height */
    CARWATERREC rec[8];             /* +0x10 */
} CARWATER;

/* rebuild only (modern air tricks, Lua API 1.25; src\modern\airtrick.c, not in the original): the turns of a local
 * player's car in its current / last airtime and the spin of a mode with airTricks */
typedef struct CARTRICK {
    int car;                        /* set by racers.c every frame: 0 not followed, 1 a local player's car, 2 the
                                     * same racing in a mode with airTricks (Jump held in the air spins the car) */
    int inAir;                      /* no wheel touched at the last pass of the step */
    float turns[3];                 /* pitch (+ nose down), roll (+ to the right), yaw (+ to the right) in full
                                     * turns since the take-off; frozen at the touchdown until the next take-off */
    float air;                      /* seconds since the take-off */
    int landed;                     /* a touchdown not yet taken by racers.c (luaEvLanding) */
    float landAir, landUp;          /* its airtime and the dot product of the car's up axis with the world's up */
} CARTRICK;

typedef struct CARPHYS {
    int mode;                    /* car data + 0x50: 0 the player's car, 1 an AI's (it follows its path) */
    int model;                      /* car data + 0x54 */
    int profile;                    /* rebuild only (modern added cars): the settings' profile 3 .. of a mod's car
                                     * (carset.h), 0: the model's own */
    int tyres, reson;               /* the upgrades: car data + 0xe45c / 0xe454 + model * 0xb0 */
    int booster;                    /* car data + 0xe458 + model * 0xb0 */
    float exhPos[3], exhDir[3];     /* car data + 0xe454 + model * 0xb0: + 0x10 / + 0x40 [engine], the resonator
                                     * end's place and direction in the car's frame (0x50c250) */
    int exhOk;                      /* rebuild only: the two above are set */
    struct GMPADDR *owner;          /* the car's game object (0x4873c0 finds the view it owns) */
    struct RACECAR *race;           /* rebuild only: the car as the race logic knows it (0x4eaf50's key) */
    struct R3DINST *inst;           /* the car's instance (its matrix +0xf8) */
    RBODY rb;                       /* +0x57f4 */
    int nWheels;                    /* +0x5928 */
    CARWHEEL w[6];
    CARCTRL ctrl[10];               /* +0x574c */
    float steer;                    /* +0x5c6c the front wheels' angle in degrees (in the state) */
    float steerIn;                  /* +0x00 the steering input's position */
    int flipping;                   /* +0x04 the roll-over recovery (0x5091f0) moved the car in this step */
    float steerAngle;               /* +0x5c70 the angle from the steering curve */
    float cm;                       /* the centre of mass height (0x4f12c0) */
    float time;                     /* +0x08 since the reset */
    int above;                      /* +0x0c something over a wheel (0x4fbee0) */
    int onGround;                   /* +0x48 */
    int frozen;                     /* +0xa4 */
    int brake;                      /* +0x57ec the tyres brake (they hold against the sliding) */
    int gear;                       /* +0x57f0 -1 reverse */
    float airTime;                  /* +0x4430 */
    float noWheelTime;              /* rebuild only (Lua rc.car().airTime): seconds since a wheel last touched */
    int stuck;                      /* +0x5ca4 steps that could not move the car */
    float slow, still;              /* +0x5c74 / +0x5c78 under 1.3 km/h, turning under 1 rad/s */
    float sinceContact, nearGround; /* +0x5c7c since a wheel contact, +0x5c80 with a contact in the last 0.1 s */
    CARBOOST boost;                 /* +0x5728 .. +0x5740 the booster (0x4f3970) */
    float jumpTime;                 /* +0x6d4 seconds since the last jump (0x4f3cf0) */
    int jumpLatch;                  /* +0x123a0 the Jump press has been taken */
    float resetTime;                /* +0x44d0 seconds since the last reset by the Reset key (0x4f6c90) */
    CARSTATE start;                 /* +0xa8 the state after the reset's settling (0x4f2910; 0x508d50 reloads it) */
    float hitTime;                  /* +0x56f4 seconds since the last car-car hit that counted as new (0x533b00) */
    int hitCar;                     /* +0xe7f0 set by every car-car response (its reader is not traced) */
    int noHit;                      /* +0x4c not 0: the car-car response leaves the car alone (set by the reset
                                     * 0x4f2910 for the ghost cars, mode 3 and the network's mode 2; 0 here) */
    int lodMin;                     /* +0x80 the finest model drawn this frame (-1 the main model, 0 .. 2 LOD1 .. 3;
                                     * 2 from view 0's 0x67, then the minimum over the views: 0x501d20) */
    CARHITLOG hitLog;               /* +0x4554 the frame's contact log (0x4f68a0), for the sounds */
    CARWATER water;                 /* +0x5d40 the water records */
    struct CARSFX *sfx;             /* +0x5d40 the effects' record (src\game\carsfx.c; its + 0xc is `water`) */
    float waterTime;                /* +0x44cc seconds in water (0x508b80) */
    float shotHalf[3];              /* +0x5708 the body box's half sizes along z, x, y (0x4fd150; the bullets'
                                     * car test 0x508400) */
    float shotOff[3];               /* +0x5714 the body box's centre less the car's place (0x4fd150) */
    float timedReset;               /* +0x5720 the timed reset's seconds (0x508c50) */
    int timedResetOn;               /* +0x5724 the bullet hits (0x5086d0): the timed reset is armed */
    int hitShot;                    /* +0xe7fc the sound event of a bullet hit (0x5086d0; read by 0x50a790) */
    int hitObject;                  /* +0xe7f4 the sound event of an object hit (0x5344b0 walker, 0x534660 guard,
                                     * 0x534b40 dog, 0x5349f0 road car; read by 0x50a790: channel 3's sound 1) */
    int aiRank;                     /* +0x4390 the AI cars sorted by their path's lap time (0x4f2290), 0 fastest */
    float aiEmuPeople;              /* +0x44bc the race clock of the AI emulation's last People event (0x510ab0) */
    float aiEmuDog;                 /* +0x44c0 .. Dog (0x51a3c0) */
    float aiEmuRoadcar;             /* +0x44c4 .. RoadCar (0x5179b0) */
    float aiEmuGuard;               /* +0x44c8 .. Guard (0x51b000) */
    /* the hit messages and the crash measure (0x533620, 0x4f5fc0, 0x4f7010, 0x534050, 0x5344b0) */
    int msgHit;                     /* +0x56e8 "Hit!" this frame (cleared per frame by 0x4f7010, read by 0x4afed0) */
    int msgGreatHit;                /* +0x56ec "Great hit!" this frame */
    float stoneTime;                /* +0x56f0 seconds since the last counted stone hit (0x534050) */
    float objTime;                  /* +0x56f8 seconds since the last counted walker / Guard ('GUAM', bytes "MAUG") hit
                                     * (0x5344b0, 0x534660) */
    float godTime;                  /* +0x56fc seconds since the last counted Dog ('DOG$', bytes "$GOD") hit (0x534b40) */
    float dogChatTime;              /* +0x5700 seconds since the Dog's last chat line 0x4e8d (0x534b40) */
    float roadcarChatTime;          /* +0x5704 seconds since the road car's last chat line 0x4e88 (0x516710) */
    float boostBonus;               /* +0x5744 the sum of the booster bonuses (0x4f3900; no reader traced) */
    int hitCount;                   /* +0x5748 the counted hits of the race (0x4f38d0 reads it for the results) */
    float crashLeft;                /* +0x5c84 the crash measure's time left (0.5 s from 0x533620; <= 0: off) */
    float crashTotal;               /* +0x5c88 its length */
    float crashW[3];                /* +0x5c8c the sum of the car-local angular velocity x dt */
    float crashV[3];                /* +0x5c98 the sum of the car-local velocity x dt (summed, never read) */
    /* picked up and thrown by a walker (people.c: 0x4f37b0 / 0x4f3870 / 0x4f3800; read by the step 0x4f5fc0 and the
     * camera 0x500bf0) */
    int grabbed;                    /* +0xe828 held by a walker: the step does no physics */
    int carried;                    /* +0xe82c 1 from the grab until the hand first places the car */
    float grabTime;                 /* +0xe830 seconds since the grab (2e6 after the reset 0x4f2910) */
    float throwTime;                /* +0xe834 seconds since the throw (-1 at the grab) */
    int carHits;                    /* rebuild only: the car-car responses this car took (the PHYSLOG's column) */
    int resets;                     /* rebuild only: how often the stuck reset 0x508ca0 ran */
    int logged;                     /* rebuild only: this car's passes go to the RCCARSRE_PHYSLOG file */
    int joySens;                    /* rebuild only: Input/Joy1Sens / Joy2Sens of the player who drives the car, which
                                     * 0x4f3220 reads itself (50 for the other cars: set by racers.c playerKeys) */
    CARTRICK trick;                 /* rebuild only (modern air tricks, API 1.25) */
} CARPHYS;

/* 0x4f2910 (parts); start: the 32-float state of the car's path start (car data + 0x3fb8 -> +0x18, + 4), or NULL */
int carPhysInit(CARPHYS *c, struct R3DINST *inst, int model, int tyres, int reson, int booster,
                const float *start);
/* the reset without the settling (interim, for the AI cars): the wheels, the mass and the body at the instance */
int carPhysSetup(CARPHYS *c, struct R3DINST *inst, int model, int tyres, int reson, int booster);
int carPhysChangeModel(CARPHYS *c, struct R3DINST *inst, int model);    /* rebuild only (modern game modes, rc.setCar) */
void carPhysResetReason(const char *why);  /* rebuild only (modern game modes): the next reset's cause */
void carPhysLoadState(CARPHYS *c, const float *state);          /* 0x4f5400: the 32 floats of a path frame */
void carPhysStep(CARPHYS *c, float dt);                         /* 0x4f5fc0 */
void carPhysWheelSpin(CARPHYS *c, float dt);                    /* 0x4ef3f0 */
/* 0x4ef7f0: the wheel's centre in the world (through the instance's matrix), withS2 as 0x4efb20 */
void carPhysWheelCentre(const CARPHYS *c, int i, int withS2, float *out);
void carPhysMatrix(const CARPHYS *c, float *m);                 /* 0x4f6850 */
int carPhysSpheres(const CARPHYS *c, float (*p)[4]);            /* 0x4efb50: at most 15 spheres {x, y, z, r} */
int carPhysBodyTouch(const CARPHYS *c, float extra);            /* 0x4eff30 with the body spheres */
void carPhysRemass(CARPHYS *c, float mass);                     /* 0x4f23e0 */
void carPhysPutBack(CARPHYS *c);                                /* 0x508770 */
void carPhysResetToCheckpoint(CARPHYS *c);                      /* 0x508ca0 (car, -1) */
void carPhysSaveStart(CARPHYS *c);                              /* rebuild only (an AI car's start state) */
void carPhysSteer(CARPHYS *c, float dt);                        /* 0x4f2ed0 */
int carPhysResetKey(CARPHYS *c, float dt);                      /* 0x4f6c90 (the Reset action's part); 1: 0x4f6b50 */
void carPhysSaveState(const CARPHYS *c, float *state);          /* 0x4f52f0: the 32 floats of a path frame */
void carPhysBackToStart(CARPHYS *c);                            /* 0x4f6b50 (the car's part: + 0xa8 loaded) */
void carPhysResetByHand(CARPHYS *c);                            /* 0x4f6c60 */
/* rebuild only (the developer mode, src\modern\devmode.c): the car put at pos facing yaw / pitch (degrees), at rest */
int carPhysAtRest(const CARPHYS *c);               /* the condition of 0x4f6780 */
void carPhysDevPlace(CARPHYS *c, const float *pos, float yaw, float pitch);
void carPhysDevHeading(const CARPHYS *c, float *yaw, float *pitch);
void carPhysDevPush(CARPHYS *c, float kmh);        /* rebuild only (dev command push) */
void carPhysJump(CARPHYS *c, float dt);                         /* 0x4f3cf0 */
void carPhysBoost(CARPHYS *c, float dt);                        /* 0x4f7010 (the booster's part) -> 0x4f3970 */
void carPhysWaterCreate(CARPHYS *c);                            /* 0x5317c0 (the records) */
void carPhysWaterUpdate(CARPHYS *c, int player);                /* 0x531b90 -> 0x531f60 */
int carPhysWaterRec(const CARPHYS *c, int i, float *depth);     /* 0x531c80 (the flag and the depth) */
/* 0x531c80 with every output: (car, record, &radius, &pos, &normal, &water y, &depth) */
int carPhysWaterRecFull(const CARPHYS *c, int i, float *radius, float *pos, float *normal, float *y, float *depth);
/* 0x4efb20's two vectors: a wheel's rolling direction and its axle, in the world */
void carPhysWheelDirAxis(const CARPHYS *c, int i, float *dir, float *axis);
/* the sounds' interface (src\game\carsnd.c) */
void carPhysHitLogClear(CARPHYS *c);                            /* 0x4f7010: the contact log emptied for a frame */
int carPhysSurfaceAt(const void *hitObj, int hitFace);          /* 0x535130: the surface id of a level hit */
struct COLLHIT;
/* 0x501990(car, wheel, 0, NULL, out): the level's nearest face within the wheel's sphere + 0.006; the hit record
 * (the original's out + 0x48). 0: none */
int carPhysWheelNear(const CARPHYS *c, int wheel, struct COLLHIT *hit, float reach);     /* (native renderer) */
int carPhysWheelGround(const CARPHYS *c, int wheel, struct COLLHIT *hit);
/* 0x4f5fc0 (0x4f66a4 .. 0x4f6736): the crash measure's verdict from the mean car-local angular velocity:
 * 2 "Great hit!", 1 "Hit!", 0 nothing */
int carPhysCrashGrade(const float *mean);

/* rebuild only, a diagnostic: with the environment variable RCCARSRE_PHYSLOG naming a file, every pass of
 * carPhysStep of a car with `logged` set writes one CSV line there (columns: the header line of the file) */
void carPhysLogOpen(void);
void carPhysLogClose(void);

/* rebuild only (modern added cars): the profile the next carPhysSetup / carPhysInit takes (0: the model's)
 * and the profile a car's physics reads its settings by */
void carPhysUseProfile(int profile);
int carPhysProfile(const CARPHYS *c);

#endif
