/* The game modes of the mods' scripts (modern, not in the original game: the user's wish 2026-11-16; Lua API 1.4,
 * docs\modding\LUA_SCRIPTING.en.md "Game modes"). src\modern\luamode.c keeps the registry and the one mode state
 * of a race, src\modern\modeai.c drives the AI cars by the mode's orders, src\modern\modecar.c draws a racer as
 * another model. The Lua side (rc.registerMode, rc.mode.*, rc.ai, rc.setCarModel, ...) is src\modern\luamod.c.
 *
 * Host authority (phase 2, the network): every decision of a mode (the timer, the countdown, the messages, the
 * teams, the infections, the frozen cars, the model swaps, the AI orders, the results) is a call of one of the
 * mode* setters below, made by the script of the machine that runs the mode. In a network race only the host runs
 * the deciding script; a client would apply the host's messages through the same setters (research\reimpl\
 * compatibility_notes.md "Game modes" lists the messages). With no mode active every hook returns at once and the
 * game behaves as without it. */
#ifndef LUAMODE_H
#define LUAMODE_H

struct CARPHYS;
struct R3DINST;

#define MODE_MAX 16                 /* registered modes */
#define MODE_CARS 6                 /* racers (s_racers[6]) */
#define MODE_TEXT 128

enum { MODEAI_PATH, MODEAI_CHASE, MODEAI_FLEE, MODEAI_STOP };

/* ---- the registry (rc.registerMode from a mod's onLoad) ---- */
typedef struct MODEDEF {
    char id[32];
    char name[4][64];               /* UTF-8 by language (en, hu, ru, pl); "" missing */
    char desc[4][256];
    int minCars, maxCars;           /* 1 .. 6 */
    int checkpoints;                /* 0: no checkpoints, GPS arrow, laps or finish line */
    int laps;                       /* the lap counter shows */
    int aiScript;                   /* ai = "script": the script orders the AI cars (rc.ai) */
    int respawn;                    /* 0: the game puts no car back (water, bounds, flip, the Reset key ...) */
    unsigned hudHide;               /* HUDP_* the mode hides (registerMode's hud = {..}) */
    int hidden;                     /* hidden = true (API 1.12): not in the Quick race's Mode row or the network
                                     * admin's list; only rc.startRace{mode =} starts it (a mod's own menu entry) */
    float aiPace;                   /* aiPace = x (API 1.23): the AI cars' speed coefficient in this mode instead of
                                     * the track's CoeffCommonOpponents (0: the track's) */
    int aiCatchUp;                  /* aiCatchUp = false (API 1.23): the AI's catch-up off (default on) */
    char objPrefix[32];             /* objects = "prefix" (API 1.23): the level's instances whose names begin with it
                                     * are loaded only in this mode's race, never in a normal race or another mode */
    char tracks[8][32];             /* tracks = {"ps2_croco", ...} (API 1.24): the tracks the mode is offered on
                                     * (the game's ten by name, beach_1 .., or an added track's id); none: every one */
    int nTracks;
    int airTricks;                  /* airTricks = true (API 1.25): Jump held in the air spins a local player's car
                                     * (src\modern\airtrick.c) */
    int reverseCheckpoints;         /* API 1.32: cp_1, cp_N, ... cp_2, then cp_1 again */
    char carProfileDir[64];         /* API 1.32: private CarProfiles overlay relative to this mod */
    char owner[260];                /* the mod (modfs's name) and whether it is a zip */
    int ownerZip;
} MODEDEF;

int modeRegister(const MODEDEF *d);                 /* 1 ok (a mode of the same id is replaced) */
void modeUnregisterOwner(const char *owner, int zip);   /* the mod's state closed (reload, Apply) */
int modeCount(void);
const MODEDEF *modeDef(int i);
/* the Quick race's Mode chooser (menuracesum.c): -1 Race, else a registered mode */
int modeSelected(void);
void modeSelect(int i);
int modeFindId(const char *id);
/* API 1.24: 1 = the mode may run on this track (gsGetTrack's index: 0 .. 9, an added track from 10) */
int modeOnTrack(const MODEDEF *d, int track);
void modeNameForGame(const MODEDEF *d, char *out, int size);    /* in the current language, the game's code page */

/* gmload.c LOAD_INST (API 1.23): 1 = the instance of this name belongs to a mode that does not run this race (a
 * registered mode's objects prefix), so it is not loaded */
int modeHidesInstance(const char *name);
/* racers.c aiSpeedCoeff (API 1.23): the running mode's AI pace (0: none) and whether the catch-up stays */
float modeAiPace(int *catchUp);

/* ---- the race (menuquick.c startRace / the race's end) ---- */
void modeRaceBegin(void);           /* the selected mode becomes the race's (Quick race only) */
void modeRaceLeave(void);           /* the race screen went: no mode */
void modeRaceAgain(void);           /* "Race again" (0x27e): the state reset, the models back */
int modeTakeLoad(void);             /* 1 once when onModeLoad is due (the race came up / "Race again") */
int modeActive(void);               /* a mode runs this race */
const MODEDEF *modeActiveDef(void);
int modeNoCheckpoints(void);        /* active with checkpoints = false */
int modeReverseCheckpoints(void);   /* API 1.32: checkpoints progress in reverse physical order */
int modeNoLaps(void);
int modeAirTricks(void);            /* API 1.25: active with airTricks = true (racers.c sets the cars' trick.car) */
int modeMaxCars(void);              /* racers.c: the cars of the race (6 without a mode) */
int modeStarted(void);              /* onModeStart was called (after GO) */
void modeStart(void);               /* GO: the state cleared, the clock runs */
void modeFrame(float dt);           /* racing, not paused: timers; returns through modeTimerFired */
int modeTimerFired(void);           /* the timer just reached 0 (once) */
float modeClock(void);              /* seconds since the mode's start (racing time) */

/* ---- the state's setters (host-side decisions) ---- */
void modeSetCountdown(float seconds, const char *text);    /* text: the game's code page */
void modeSetMessage(const char *text, float seconds, unsigned color);
void modeSetTimer(float seconds);   /* <= 0: off */
float modeTimeLeft(void);           /* -1: no timer */
void modeSetFreeze(int car, int on);
int modeFrozen(int car);
void modeSetTeam(int car, int team);
int modeTeam(int car);
void modeSetListText(int car, const char *text, unsigned color, int on);
void modeSetAi(int car, int mode, int target, unsigned from, float speed, float caution);
int modeAiMode(int car);
int modeAiOrder(int car, int *target, unsigned *from, float *speed, float *caution);   /* MODEAI_* with its values */
typedef struct MODERESULT {
    int car;                        /* racer index */
    int place;                      /* 1 .. */
    char text[64];                  /* the game's code page */
} MODERESULT;
void modeSetResults(const MODERESULT *r, int n, const char *title);
int modeFinished(void);
void modeHoldResults(float seconds);    /* rc.mode.finish{resultsDelay}: the results page that long later */
void modeHoldEnd(float seconds, int skippable); /* rc.mode.holdEnd: the same; not skippable: the input captured */
void modeReleaseResults(void);      /* rc.mode.showResults: now */
int modeResultsHeld(void);          /* raceresults.c resultsShow: 1 = not yet (it comes by itself later) */
int modeResults(const MODERESULT **r, const char **title);  /* the count, 0 none */

/* the respawn rule (carphys.c's carReset): 1 when the mode blocks this reset (why: its cause), queued for
 * onRespawnBlocked; a reset of "race" (Race again) and "mode" (rc.mode.respawnCar) is never blocked */
int modeRespawnBlocked(int car, const char *why);
int modeNoRespawn(void);            /* active and blocking */
void modeSetRespawn(int on);        /* rc.mode.respawn */
int modeTakeBlocked(int *car, char *why, int size);    /* the next queued blocked reset, 0 none */
int modeRespawnCar(int car);        /* rc.mode.respawnCar: the car put on the nearest road graph point */

/* ---- the network (src\modern\netmode.c; Lua API 1.5): the host's script decides, see that file ---- */
int netModeRole(void);              /* 0 no network race, 1 the host, 2 a client */
int modeHost(void);                 /* this machine's script decides (always outside the network) */
void netModeHostBegin(void);        /* the host, before the level loads: the mode and its option values */
const char *netModeOption(const char *modeId, const char *key, char *out, int size);  /* a client: the host's value */
int netModeSendEvent(const void *blob, int size);   /* rc.mode.send to the clients */
void netModeReportContact(int a, int b, float kmh); /* a client's own car's contact to the host */
void netModeReportBlocked(int car, const char *why);
void netModeSendRespawn(int car);
void netModeReportMissing(const char *id);
void modeNetBlocked(int car, const char *why);      /* the host: a client's blocked reset queued */
/* luamod.c */
int luaModeOptionsPack(const char *modeId, char *out, int size);   /* "key=value\n" of the mod's shared options */
void luaNetModeEvent(const unsigned char *blob, int size);          /* a client: the host's rc.mode.send */

/* the HUD's parts a script / the mode hides (rc.hudParts; cockpit.c, maprace.c); released with the race, at Race
 * again and at a reload */
enum { HUDP_LIST = 1, HUDP_PLACE = 2, HUDP_LAP = 4, HUDP_GPS = 8, HUDP_MAP = 16, HUDP_TIMER = 32, HUDP_SPEEDO = 64,
       HUDP_BOOST = 128, HUDP_WRONGWAY = 256 };
int hudPartHidden(unsigned part);
void hudPartsSet(unsigned hide, unsigned mask);    /* the bits of mask set to those of hide */
unsigned hudPartsScript(void);
void hudPartsRelease(void);

/* contacts (luamod.c luaEvCollision, every car-car contact of the frame) */
void modeContact(int a, int b);
unsigned modeContacts(int car);     /* bit i: in contact with racer i this frame */
void modeContactsClear(void);

/* ---- the hooks of the game code ---- */
int modeHudTime(float *t);          /* cockpit.c: the top timer shows the mode's remaining time */
const char *modeListText(int car, unsigned *color);     /* cockpit.c: the racer list's text instead of the gap */
void modeHudDraw(void);             /* cockpit.c: the countdown and the message */
int modeRespawnPoint(const float *from, float *pos, float *dir);    /* carphys.c: a respawn on the AI paths */

/* src\modern\modeai.c */
void modeAiBegin(void);             /* GO: the road graph from the AI paths */
void modeAiEnd(void);
void modeAiFrame(float dt);         /* luamod.c, racing: the fields and the ways every 0.2 s, the log */
/* racers.c carInputFrame: the mode drives the car (1), or 0 (the original's own driving); *reset = 1 asks for a
 * respawn (stuck) */
int modeAiDrive(int car, struct CARPHYS *c, const float *matrix, float dt, int *reset);
int modeRoadNearest(const float *p, float *pos, float *dir);   /* the nearest point of the road graph */

/* src\modern\modecar.c: a racer as another RC car (model 0 .. 2, paint 0 .. 3; model -1: its own car again) */
int modeCarModelIndex(const char *name);    /* "Overkill" / "Buggy" / "Warhammer" ("Hummer", "Car1" .. "Car3") */
int modeCarSet(int car, int model, int paint, int physics);
const char *modeCarModel(int car);  /* "" own */
int modeCarPaint(int car);          /* -1 own */
int modeCarDraw(int car, struct R3DINST *carInst, int casting); /* racers.c '$CAR' 0x68: 1 drawn instead */
void modeCarFrame(float dt);
void modeCarResetAll(void);         /* every car its own model and physics profile again */

#endif
