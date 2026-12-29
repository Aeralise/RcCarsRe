/* The pads' feedback made from the car's state (src\modern\padfx.c; modern, not in the original): the DualSense's
 * haptics as a synthesised stereo signal (left coil / right coil, 3000 Hz), its adaptive trigger effects, and the
 * continuous part of the two motors for the pads without coils. Pure code: no game state, no device, no allocation;
 * gamepad.c fills the car's state, padspk.c renders and sends, tools\padfxtest.c tests it without the game.
 * research\reimpl\pad_feedback.md has the event table; the tuning constants are at the top of padfx.c. */
#ifndef PADFX_H
#define PADFX_H

#define PFX_RATE 3000               /* the haptics' sample rate (padhid.c's report 0x32) */

/* the ground under a wheel, as it is felt */
enum {
    PFXS_NONE, PFXS_SAND, PFXS_WETSAND, PFXS_DUNE, PFXS_GRAVEL, PFXS_PEBBLES, PFXS_PAVING, PFXS_ROCK, PFXS_CONCRETE,
    PFXS_ASPHALT, PFXS_WOOD, PFXS_METAL, PFXS_GRASS, PFXS_MUD, PFXS_WATER, PFXS_SNOW, PFXS_ICE, PFXS_COUNT
};

/* the events (one-shots) */
enum {
    PFXE_CAR, PFXE_STONE, PFXE_PERSON, PFXE_CRAB, PFXE_DOG, PFXE_SPIDER, PFXE_GUARD, PFXE_ROADCAR, PFXE_WALL,
    PFXE_GROUND, PFXE_BULLET,       /* .. in the order of gamepad.h's PADHIT_* */
    PFXE_SHOT, PFXE_TOWERSHOT, PFXE_BLAST, PFXE_GREATHIT, PFXE_LAND, PFXE_BUMP, PFXE_SPLASH, PFXE_BOOST,
    PFXE_BOOSTEMPTY, PFXE_THUNDER, PFXE_CONE, PFXE_CAN, PFXE_BALL, PFXE_RUB, PFXE_TICK, PFXE_GO, PFXE_MENUMOVE, PFXE_MENUPRESS,
    PFXE_MENUBACK, PFXE_MENUSTOP, PFXE_MENUDENY, PFXE_SCRIPT, PFXE_COUNT
};

typedef struct PFXSIDE {            /* the wheels of one side */
    int surf;                       /* PFXS_* */
    float contact;                  /* 0 .. 1: the share of its wheels on the ground */
    float spin;                     /* 0 .. 1 the driven wheel spins */
    float lock;                     /* 0 .. 1 locked and sliding on */
    float drift;                    /* 0 .. 1 sliding sideways */
    float turn;                     /* m/s the rear wheel's tread by its own turning, 0 when it stands or hangs in the air */
} PFXSIDE;

typedef struct PFXCAR {             /* a player's car now */
    int run;                        /* 0: everything fades out (pause, menus, results, no focus) */
    float speed;                    /* m/s */
    PFXSIDE side[2];                /* left, right */
    float water;                    /* 0 .. 1 the water's drag (x RumbleWater already) */
    float revs, throttle;           /* 0 .. 1 */
    int engine;                     /* the engine runs */
    int boost;                      /* the booster fires */
    float rain, wind;               /* 0 .. 1 */
    int rearOnly;                   /* the front wheels are felt on the gas's trigger: side[] are the rear wheels alone */
    float frontV[2];                /* (the test sink's log) the front wheels' tread speed m/s, and the vibration .. */
    int frontLevel[2], frontHz[2];  /* .. they ask of the triggers; left, right */
} PFXCAR;

typedef struct PFXGAIN {            /* the player's settings, 1 = as tuned */
    float master;                   /* PadHapticsVolume */
    float hits;                     /* Rumble */
    float road;                     /* HapticsRoad */
    float engine;                   /* HapticsEngine */
} PFXGAIN;

#define PFX_VOICES 14
#define PFX_GRAINS 6
#define PFX_WAVES 4

typedef struct PFXVOICE {
    int used, ev, bus, delay, n;    /* bus: 0 under the hits, 1 a hit, 2 a menu's; delay / age in samples */
    float level, gl, gr;
    float phase, phase2, f, fEnd, fK;   /* the tone's frequency falls to fEnd */
    float ratio2, amp2, noise, nLp, nK;
    float env, envK, att;           /* the decay per sample, the attack's samples */
    int sus;                        /* samples at full level between the attack and the decay (the countdown) */
    int hold;                       /* (PFXE_SCRIPT) samples of a linear fade instead of the decay, 0 none */
} PFXVOICE;

typedef struct PFXGRAIN {
    float phase, dphase, env, envK;
} PFXGRAIN;

typedef struct PFXSIDEST {          /* a side's synthesis state */
    float contact, spin, lock, drift;
    float slideOn;                  /* 1 .. T_SLIDE_LONG: a slide that goes on is felt less */
    float nAmp, nF, nQ, amp, amHz, grain, grainRate, joint, jointRate;  /* the ground's values, eased */
    float s1, s2, d1, d2, g1, g2;   /* the filters (ground, slide, spin) */
    float amPhase, jointPhase, lockPhase;
    float turn, treadPhase;         /* the rear wheel's tread */
    float treadJit;                 /* .. its rate wanders, so that the coils do not sing a note */
    int jointAxle;
    float jointWait;
    PFXGRAIN g[PFX_GRAINS];
    int gNext;
} PFXSIDEST;

typedef struct PADFX {
    PFXCAR car;
    PFXGAIN gain;
    unsigned rnd;
    float run;                      /* the master's fade 0 .. 1 */
    float speed, revs, throttle, engine, boost, boostAge, water, rain, wind;
    float ePhase, eFreq, bPhase, bFlut, w1, w2, wa1, wa2, waPhase, wi1, wi2, bn1;
    float road;                     /* the long steady ground felt less and less (habituation) */
    int roadSurf;
    float duck;                     /* the hits' envelope that holds the rest down */
    int duckN;                      /* samples a hit still holds the rest down for its whole length .. */
    float duckG;                    /* .. and by how much now, 0 .. 1 */
    PFXSIDEST side[2];
    PFXVOICE v[PFX_VOICES];
    struct {                        /* recorded sounds at PFX_RATE (rc.padHaptics) */
        const float *s;
        int n, pos;
        float gain;
    } wave[PFX_WAVES];
    int quiet;                      /* samples of silence rendered in a row */
    int keep, keepMenu;             /* samples the stream still runs on in silence (keep: only while car.run) */
    int stream;                     /* samples the stream has been running, 0 asleep (pfxRender) */
    float peak;                     /* (tests) the highest sample since it was cleared */
} PADFX;

void pfxInit(PADFX *p, unsigned seed);
void pfxSetCar(PADFX *p, const PFXCAR *c, const PFXGAIN *g);
/* an event: strength 0 .. 1, side -1 left .. 1 right, front -1 behind .. 1 in front, seconds (PFXE_SCRIPT only) */
void pfxEvent(PADFX *p, int ev, float strength, float side, float front, float seconds);
void pfxWave(PADFX *p, const float *s, int n, float gain);
void pfxStop(PADFX *p);             /* every event and wave dropped, everything fades out within 25 ms */
void pfxCut(PADFX *p);              /* silent at once (the exit) */
void pfxRender(PADFX *p, float *out, int frames);   /* interleaved left / right, -1 .. 1 */
int pfxSilent(const PADFX *p);      /* nothing sounds */
/* the stream to the pad runs, in silence too, for this long: a pad whose stream sleeps may swallow the start of a short
 * pulse. menu: also while the car's feedback is off (the menus, the paused race). An event that finds it asleep waits
 * PFX_LEAD samples of silence */
#define PFX_LEAD (PFX_RATE * 120 / 1000)
void pfxAwake(PADFX *p, int menu, float seconds);
int pfxStreaming(const PADFX *p);   /* the stream is to run now: something sounds, or it is kept awake */
int pfxAmbientEvent(int ev);        /* the event does not hold the rest down */
int pfxMenuEvent(int ev);           /* a menu's: felt while the car's feedback is off too (the paused race) */
const char *pfxEventName(int ev);
float pfxEventLevel(int ev, float strength, const PFXGAIN *g);  /* (the log) its peak in the mixer */
const char *pfxSurfName(int surf);

/* the surface felt: the kind a mod's materials.ini gives the texture (NULL none), else the physics' id (surface.c
 * surfFromTexBits: 0 .. 10) with the names of the base game's textures */
int pfxSurface(int id, const char *tex, const char *kind);

/* the continuous motors of a pad without coils (0 .. 1 each, before Rumble) */
void pfxMotors(const PFXCAR *c, const PFXGAIN *g, float *low, float *high);
/* ... of a DualSense whose front wheels are on the trigger but whose coils are not used: the left motor the rear left wheel,
 * the right one the rear right wheel */
void pfxMotorsSides(const PFXCAR *c, const PFXGAIN *g, float *left, float *right);

/* the adaptive triggers */
enum { PFXT_NONE, PFXT_THROTTLE, PFXT_THROTTLEBOOST, PFXT_BRAKE, PFXT_BOOST, PFXT_JUMP };    /* what a trigger does */
typedef struct PFXTRIG {
    int role[2];                    /* right, left: PFXT_* */
    int level, hz;                  /* the front wheels' vibration (pfxWheelsBoth), 0 none: on the gas's trigger */
    float pull[2];                  /* the triggers' travel 0 .. 1 */
    float strength;                 /* TriggerStrength, 1 = as tuned */
    int air, reverse;               /* no wheel on the ground; driving backwards (the brake's trigger is the gas) */
    float speed, spin, lock;        /* m/s; 0 .. 1 */
    float load;                     /* the ground and the slope: pfxTrigLoad, eased by the caller */
    int surf;                       /* the ground under the wheels */
    int boostReady, boostFiring;
} PFXTRIG;
/* A front wheel as the gas's trigger feels it (both together, pfxWheelsBoth). It vibrates only while the wheel itself
 * turns on the ground: v is the tread's own speed (the wheel's angular speed x its radius), not the car's. */
typedef struct PFXWHEELIN {
    int surf;                       /* PFXS_*, PFXS_NONE in the air */
    float v;                        /* m/s, 0 when its angle did not change */
    float slip, load;               /* 0 .. 1; the spring's compression 0 .. 1 */
    float kick;                     /* 0 .. 1 a bump under it now */
    int single;                     /* (TriggerWheels 1) only single pulses - a bump, the start of a slip - no steady rate */
} PFXWHEELIN;
typedef struct PFXWHEEL {
    int turns;                      /* with a hysteresis */
    float amp, kickAmp, kickT, kickWait;
    int level, hz;                  /* out: 0 none .. 8 of the pad's scale; the rate */
    int base, step;                 /* the ground's level and the rate's step on the ladder */
    int slips;                      /* (single) it slips: its pulse has been given .. */
    float gripT;                    /* .. s since it last did */
} PFXWHEEL;
void pfxWheelStep(PFXWHEEL *w, const PFXWHEELIN *in, float dt);
void pfxWheelsBoth(const PFXWHEEL *a, const PFXWHEEL *b, int *level, int *hz);     /* the stronger one leads */

float pfxTrigLoad(int surf, float climb);   /* climb: the slope along the car, 0 flat .. 1 (45 degrees) */
void pfxTriggers(const PFXTRIG *t, unsigned char *right, unsigned char *left);     /* 11 bytes each */

/* ---- the pads' speaker (PadSpeaker): recordings mixed at the device's rate, mono ---- */
#define PSPK_VOICES 8
typedef struct PSPKVOICE {
    const float *s;                 /* the recording (kept by the caller until pspkCut), NULL: free */
    int n;
    double pos, step;
    float gain;
    float lp, lpK;                  /* a one-pole low-pass (lpK 1: none) */
    int age, stop;                  /* output samples played; since the stop, 0 not stopped */
} PSPKVOICE;
typedef struct PSPKMIX {
    PSPKVOICE v[PSPK_VOICES];
    float limit;                    /* the limiter's gain now, 0: not begun (1) */
    float left;                     /* a voice cut for a new one: its last value dies away */
} PSPKMIX;
void pspkPlay(PSPKMIX *m, const float *s, int n, int rate, int outRate, float pitch, float gain, float cutHz);
int pspkRender(PSPKMIX *m, int outRate, float *out, int n);     /* overwrites out; 1: something sounded */
void pspkStop(PSPKMIX *m);          /* faded out within PSPK_STOP_MS */
void pspkCut(PSPKMIX *m);           /* nothing sounds, no recording is used any more */
int pspkBusy(const PSPKMIX *m);
float pspkHitGain(float k);         /* how loud a hit of strength 0 .. 1 is */

#endif
