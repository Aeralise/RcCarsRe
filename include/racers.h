/* The racers of a race and their '$CAR' game objects (src\game\racers.c). */
#ifndef RACERS_H
#define RACERS_H

int racersSetup(void);              /* 0x4a5430 (the racers' part) */

/* what the championship's pre-race screen shows of an AI racer (fields of the 0x150-byte racer record) */
struct csiPICTURE;
typedef struct RACERAI {
    char name[0x10];                /* +0x08 the name 0x9e34 .. 0x9e3a by AI<n>Ref */
    int tires, booster, reson;      /* +0x1c / +0x20 / +0x24 AI<n>Tires / Boost / Reson */
    int paint, car;                 /* +0x28 / +0x2c AIPlayer<ref> Skin / Car */
    const struct csiPICTURE *face;  /* +0x40 AIPlayer<ref> Face */
} RACERAI;
int racersAiInRace(int track, int n, int mode);             /* 0x4a9880 */
int racersAiInfo(int track, int n, RACERAI *out);           /* 0x4a93a0 / 0x4a9df0 (without the path's load) */
void racersFree(void);              /* 0x4e99a0 / 0x4a51c0 */
void racersStart(void);             /* the race screen is on: the cars' frames run, the controllers wait */
void racersFrame(float dt);         /* 0x4f6fa0 / 0x4f7010 */
void racersCast(void *cam);         /* not in the original: the cars' 0x68 draw for the shadow map's casters' pass */
struct RACECAR;
void racersCastExcept(void *cam, const struct RACECAR *skip);  /* the same without one car (reflections) */

struct COLLOBJ;
struct CARPHYS;
int racerCar(int i, const float **matrix, int *mode, const float **vel, struct COLLOBJ **obj);
struct CARPHYS *racerPhys(struct COLLOBJ *car);
int racerCarSeen(struct COLLOBJ *car, float far_, float angle);     /* 0x4fd5b0 */
void racerOffPath(struct COLLOBJ *car);     /* 0x4fdb40 */
int racerIsOffPath(struct COLLOBJ *car);    /* car data + 0x4398 */
const char *racerName(struct COLLOBJ *car); /* the car object's name (obj + 0x14) */
int racerNumber(struct COLLOBJ *car);       /* its '$CAR' game object's address number, -1 none */
struct COLLOBJ *racerByNumber(int nmb);    /* 0x43e730('$CAR', nmb)'s car */
struct R3DINST;
struct R3DINST *racerInst(struct COLLOBJ *car);    /* the car's scene instance */
struct COLLOBJ *racerOfInst(struct R3DINST *inst);  /* the car of an instance (its own, LODs, antenna) */
/* the common tail of the hit setters (0x4f6738, 0x534201, 0x53457f, 0x5346d0, 0x534bdb): the booster's bonus
 * 0x4f3900(car, 5.0), the hit counter (car data + 0x5748) and "Hit!" (+ 0x56e8) or "Great hit!" (+ 0x56ec) */
void racerHitAward(struct COLLOBJ *car, int great);
/* 1 when the car is the active car of player 0 or 1 (0x4870c0(0) / 0x4870c0(1)) */
int racerIsActive(struct COLLOBJ *car);

struct RACECAR;
int racersCarCount(void);
struct RACECAR *racersCar(int i);
struct RACECAR *racersPlayerCar(int player);                /* 0x4870c0 */
int racersPlayerResetByHand(int player);                    /* 0x4f6c60 on 0x4870c0(player) */
struct CARPHYS *racersPlayerPhys(int player);               /* rebuild only (devmode.c): 0x4870c0's car physics */
void racersDrawGhosts(void *cam);                           /* modern GhostAlpha: the see-through ghosts */
int racersGhostReset(int player);                          /* 0x4f6b50 on 0x4870c0(player) (the ghost race) */
struct R3DINST *racersInstOf(const struct GMPADDR *a);      /* a car address's instance (rebuild helper) */
void racersBoostAdd(struct RACECAR *car, float v);          /* 0x4f3900 */
/* the car's hit messages of this frame (car data + 0x56e8 "Hit!", + 0x56ec "Great hit!"), read by 0x4afed0 */
void racersHitFlags(const struct RACECAR *car, int *hit, int *great);
int racersHitCount(const struct RACECAR *car);              /* 0x4f38d0: car data + 0x5748 */
/* the gauges' values of a car (0x4eb370): 0x50b570, 0x50b8b0, car data + 0x5740, 0x50b960 */
/* rebuild only (modern Lua rc.car): kind (0 player, 1 AI, 2 ghost), player (-1 none), gear, speed km/h */
int racersScriptInfo(int i, int *kind, int *player, int *gear, float *kmh);
int racersScriptSpin(int i, float *w, const float *add);    /* rebuild only (Lua API 1.9) */
void racersScriptAir(int i, float *airTime, float *vy);     /* rebuild only (Lua API 1.8) */
/* rebuild only (Lua API 1.25, rc.car().trick): racer i's air tricks' turns (pitch, roll, yaw) and 1 while in the
 * air; 0 for a car whose turns are not followed (not a local player's) */
int racersScriptTrick(int i, float *turns, int *active);
/* rebuild only (modern game modes, src\modern\modeai.c): racer i's recorded path p (0 .. 2), its frames (stride
 * floats each, the position at + 1); the count, 0 none */
int racersPathFrames(int i, int p, const float **frames, int *stride);
/* rebuild only: path k of the track's own AI paths, loaded for a race without AI cars (the network's), 0 none */
int racersSparePathFrames(int k, const float **frames, int *stride);
void racersGauges(const struct RACECAR *car, float *speed, float *mark, float *charge, float *chargeMax);

/* API 1.32: script-driven recorder of every live racer. Start clears the previous take; stop keeps it for saving. */
int racersScriptRecordStart(void);
void racersScriptRecordStop(void);
void racersScriptRecordStatus(int *active, float *seconds, int *cars, int *frames, int *full);
int racersScriptRecordCount(void);
int racersScriptRecordInfo(int take, int *racerIndex, int *car, int *frames, float *seconds,
                           char *name, int size, char *vehicle, int vehicleSize);
int racersScriptRecordWrite(int take); /* writes one CARPROFILES/GhostRecords-compatible file to current TIO handle */

#ifdef RC_NATIVE_RENDER
/* rebuild only (native renderer, nrain.c): the model of racer i a view draws (its own or a LOD's), NULL none */
struct R3DINST *racersDrawnInst(int i, int view);
/* rebuild only (native renderer: the 3D menu's background race, src\modern\menu3d.c): a demo car's (source 0, Demo<n>) or an
 * AI racer's (source 1, AI<n>) look and recorded path, replayed by time without a race (racers.c) */
struct RACERSREPLAY;
struct RACERSREPLAY *racersReplayLoad(int track, int source, int n);
void racersReplayInfo(const struct RACERSREPLAY *r, int *car, int *paint, char *name, int size);
void racersReplayRestart(struct RACERSREPLAY *r);
int racersReplayStep(struct RACERSREPLAY *r, float dt, float *m, float *dist, float *speed);
void racersReplayPeek(const struct RACERSREPLAY *r, float ahead, float *pos);
void racersReplayFree(struct RACERSREPLAY *r);
#endif

#endif
