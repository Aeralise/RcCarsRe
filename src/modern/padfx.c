/* Modern ([Controls] PadHaptics / AdaptiveTriggers, not in the original): the pads' feedback made from the car's state.
 * See include\padfx.h; research\reimpl\pad_feedback.md is the event table.
 *
 * The haptics are synthesised at 3000 Hz for the left and the right voice coil:
 *   ground     per side by the surface and the speed: a band of noise, grains (single knocks), joints (a rhythm)
 *   slide      per side: a spinning wheel growls, a locked one chatters, a drifting one scrapes
 *   car        the engine's pulse, the booster, the water's drag, the wind, the rain's ticks
 *   events     one-shots (hits, landings, shots, the countdown ...), panned to the side they come from
 * The mixer: the hits hold everything else down while they sound (the duck), the steady part has a ceiling of its own
 * and is felt less the longer the ground stays the same (so a long drive does not tire the hands), a soft limiter ends
 * it. Every value is eased and every one-shot starts at phase 0 with an attack, so nothing clicks.
 * The time is the samples', so the frame rate does not matter. */
#include <math.h>
#include <string.h>
#include "padfx.h"
#include "gamepad.h"

/* ==== tuning: everything that decides how strong and how long, in one place ==================================== */

#define T_AMBIENT_CEIL  0.70f       /* the ceiling of ground + slide + engine .. together */
#define T_LIMIT         0.78f       /* the limiter's knee */
#define T_DUCK          0.85f       /* how far a full hit holds the rest down (1: silent) */
#define T_DUCK_MS       220.0f      /* ... and how long the rest takes to come back after a loud peak */
#define T_DUCK_BACK_MS  150.0f      /* .. after the hit's own length, all of which it holds the rest down */
#define T_HABIT         0.85f       /* the same ground is felt this much after a while */
#define T_HABIT_S       12.0f        /* ... the time constant (s) */
#define T_FADE_IN_MS    40.0f       /* the master after a pause */
#define T_FADE_OUT_MS   8.0f        /* (a time constant: silent after about 45 ms) */
#define T_SPK_SOFT_DB   (-14.0f)    /* PadSpeaker: the lightest hit against the hardest (0 dB) */
#define T_SPK_CEIL      0.95f       /* ... the limiter's ceiling and how fast it lets go */
#define T_SPK_LIMIT_MS  90.0f
#define T_SPK_IN_MS     0.5f        /* ... a sound's edges */
#define T_SPK_OUT_MS    4.0f
#define T_SPK_STOP_MS   15.0f       /* ... all of it stopped (pause, the focus lost) */
#define T_JOINT_MAX     11.0f       /* planks / joints a second at most: above it every second one, .. */
#define T_WHEELBASE     0.35f       /* m, the rear axle's tap after the front one's */

#define T_GROUND        1.0f        /* the whole ground table below times this */
#define T_TREAD         0.200f      /* a rear wheel's own turning (peak): single pulses rolling slowly, a hum when fast .. */
#define T_TREAD_SLIP    0.170f      /* .. added by a full wheelspin or drift */
#define T_TREAD_PERM    14.0f       /* .. pulses a metre of its tread */
#define T_TREAD_BEND    60.0f       /* .. Hz: from here on the rate climbs slower and slower .. */
#define T_TREAD_TOP     100.0f      /* .. and never reaches this (it ran to 165 Hz, then fell to 82: a tone that rose with the
                                     * speed and could be heard, 2026-12-29) */
#define T_TREAD_FAST    0.60f       /* .. and the hum is this much of it up there: 1 at 52 Hz, this from 95 Hz on */
#define T_TREAD_WANDER  1.2f        /* .. the rate wanders by about +-18 %, no steady note */
#define T_SPIN          0.300f      /* a spinning wheel (rms) */
#define T_LOCK          0.60f       /* a locked wheel's chatter (peak) */
#define T_DRIFT         0.240f      /* sideways (rms) */
#define T_SLIDE_LONG    0.70f       /* the share left of these three when they go on for long (a car stuck at a wall) */
#define T_SLIDE_S       2.5f        /* ... the time constant (s) */
#define T_ENGINE_IDLE   0.100f      /* the engine's pulse standing (peak) */
#define T_ENGINE_GAS    0.080f      /* ... added at full throttle */
#define T_BOOST         0.220f      /* the booster's steady roar */
#define T_BOOST_START   0.180f      /* ... added at its start, gone after 0.5 s */
#define T_BOOST_LONG    0.70f       /* ... the share left of it when it goes on for long (3 s) */
#define T_WATER         0.200f      /* the water's drag at full (rms) */
#define T_RAIN          0.150f      /* a raindrop (peak) */
#define T_RAIN_RATE     7.0f        /* ... drops a second */
#define T_WIND          0.030f      /* (rms) */

/* the ground: noise (rms), its middle frequency slow / fast, its Q, a slow swell (depth, Hz); grains: peak, per metre,
 * a second at most, frequency, spread, length ms; joints: peak, spacing m, frequency, length ms; hard 0 loose .. 1 */
typedef struct PFXROAD {
    const char *name;
    float noise, fLow, fHigh, q, swell, swellHz;
    float grain, perM, perSec, gF, gSpread, gMs;
    float joint, spacing, jF, jMs;
    float hard;
} PFXROAD;

/* The coils are strong and the hands feel most at about 50 .. 200 Hz (from memory: neither measured by us nor a cited
 * measurement), so every surface lies there and differs by its rhythm and grain more than by its pitch. */
static const PFXROAD s_road[PFXS_COUNT] = {
    {"none", 0},
    {"sand",     0.200f, 95, 140, 0.8f, 0.35f, 5.0f,   0, 0, 0, 0, 0, 0,                        0, 0, 0, 0,                0.0f},
    {"wet sand", 0.210f, 55, 75, 1.0f, 0.25f, 3.0f,    0, 0, 0, 0, 0, 0,                        0, 0, 0, 0,                0.15f},
    {"dune sand", 0.260f, 70, 105, 0.7f, 0.50f, 3.5f,  0, 0, 0, 0, 0, 0,                        0, 0, 0, 0,                0.0f},
    {"gravel",   0.090f, 90, 120, 0.8f, 0, 0,          0.50f, 9.0f, 60, 150, 0.40f, 22,         0, 0, 0, 0,                0.3f},
    {"pebbles",  0.080f, 60, 80, 0.8f, 0, 0,           0.62f, 4.0f, 28, 100, 0.40f, 36,         0, 0, 0, 0,                0.4f},
    {"paving",   0.050f, 110, 140, 0.8f, 0, 0,         0, 0, 0, 0, 0, 0,                        0.55f, 0.35f, 120, 32,     1.0f},
    {"rock",     0.090f, 70, 90, 0.8f, 0.3f, 2.0f,     0.50f, 2.2f, 18, 80, 0.40f, 44,          0, 0, 0, 0,                0.8f},
    {"concrete", 0.060f, 100, 130, 0.8f, 0, 0,         0, 0, 0, 0, 0, 0,                        0.30f, 2.4f, 95, 40,       1.0f},
    {"asphalt",  0.050f, 110, 150, 0.9f, 0, 0,         0, 0, 0, 0, 0, 0,                        0, 0, 0, 0,                1.0f},
    {"wood",     0.060f, 80, 100, 1.0f, 0, 0,          0, 0, 0, 0, 0, 0,                        0.60f, 0.30f, 90, 46,      0.9f},
    {"metal",    0.080f, 140, 175, 3.0f, 0.2f, 6.0f,   0, 0, 0, 0, 0, 0,                        0.35f, 1.2f, 160, 60,      1.0f},
    {"grass",    0.180f, 85, 115, 0.9f, 0.55f, 7.0f,   0, 0, 0, 0, 0, 0,                        0, 0, 0, 0,                0.1f},
    {"mud",      0.260f, 42, 58, 0.9f, 0.60f, 3.0f,    0.35f, 1.5f, 9, 50, 0.20f, 75,           0, 0, 0, 0,                0.0f},
    {"water",    0.090f, 60, 85, 0.8f, 0.50f, 4.0f,    0, 0, 0, 0, 0, 0,                        0, 0, 0, 0,                0.1f},
    {"snow",     0.120f, 105, 135, 1.2f, 0.50f, 11.0f, 0.44f, 20.0f, 60, 165, 0.25f, 15,        0, 0, 0, 0,                0.15f},
    {"ice",      0.085f, 150, 185, 3.0f, 0.30f, 1.5f,  0, 0, 0, 0, 0, 0,                        0, 0, 0, 0,                0.3f},
};

/* the events: the tone's start / end frequency and the fall's time constant ms, a second partial (ratio, share), the
 * noise's share and corner Hz, attack ms, decay ms (to 5 %), the level at strength 0 / 1, hit: holds the rest down,
 * repeats (more, gap ms, each x) */
typedef struct PFXEVT {
    const char *name;
    float f, fEnd, fMs, ratio2, amp2, noise, nHz, attMs, decMs, lo, hi;
    int hit, reps;                  /* hit: PFXVOICE.bus */
    float gapMs, repGain, repF;     /* repF: a repeat's frequency x this (0: the same) */
    float susMs;                    /* at full level between the attack and the decay */
} PFXEVT;

static const PFXEVT s_evt[PFXE_COUNT] = {
    /*                  f    end  ms   part 2       noise         att  dec   level          hit reps gap  x    f x  sustain */
    {"car",          82,  52, 40, 2.7f, 0.30f,  0.30f, 260,   1,  170, 1.00f, 1.30f,  1, 1, 120, 0.45f, 0, 110},   /* a crunch */
    {"stone",        150,  95, 18, 2.3f, 0.25f,  0.05f, 500,   1,   48, 1.02f, 1.25f,  1, 0,   0, 0, 0, 68},       /* a knock */
    {"person",        64,  48, 60, 0, 0,         0.12f, 110,   6,  150, 0.80f, 1.10f,  1, 0,   0, 0, 0, 85},        /* a soft thud */
    {"crab",         195, 150, 14, 1.9f, 0.30f,  0.12f, 700,   0.8f, 40, 1.05f, 1.30f, 1, 0,  0, 0, 0, 72},        /* a crack */
    {"dog",          74,  56, 40, 0, 0,         0.05f, 150,   3,   48, 0.95f, 1.20f,  1, 1, 108, 0.8f, 0, 58},    /* .. and a second knock */
    {"spider",       150, 120, 10, 0, 0,         0.08f, 400,   1,   24, 1.10f, 1.30f,  1, 2,  42, 0.95f, 0, 26},   /* a triple tap */
    {"guard",        62,  48, 40, 5.2f, 0.12f,  0.10f, 300,   4,  130, 0.95f, 1.15f,  1, 0,   0, 0, 0, 90},
    {"road car",     46,  32, 90, 2.1f, 0.35f,  0.25f, 160,   2,  380, 1.10f, 1.30f,  1, 1,  90, 0.6f, 0, 130},    /* run over */
    {"wall",         64,  44, 40, 3.1f, 0.22f,  0.15f, 200,   1,  150, 1.00f, 1.30f,  1, 0,   0, 0, 0, 90},        /* heavy, dull */
    {"ground",        84,  66, 20, 0, 0,         0.15f, 200,   2,   70, 0.20f, 0.65f,  0, 0,   0, 0},
    {"bullet",       310, 230,  8, 1.6f, 0.5f,   0.60f, 900,   0.6f, 26, 0.90f, 1.10f, 1, 0,   0, 0, 0, 18},       /* a sharp sting */
    {"shot",         240, 170, 10, 0, 0,         0.50f, 800,   1,   20, 0.06f, 0.55f,  0, 0,   0, 0},
    {"tower shot",    96,  62, 20, 2.4f, 0.4f,   0.40f, 300,   1,   75, 0.10f, 0.70f,  0, 1,  45, 0.5f},
    {"blast",         40,  27, 120, 1.7f, 0.4f,  0.70f, 130,   2,  620, 0.45f, 1.00f,  1, 1, 130, 0.5f},
    {"great hit",     50,  36, 60, 2.0f, 0.4f,   0.35f, 180,   1,  400, 0.90f, 1.00f,  1, 1, 110, 0.6f},
    {"landing",       58,  38, 45, 2.6f, 0.25f,  0.15f, 180,   2,  230, 0.16f, 0.95f,  1, 2, 105, 0.35f},   /* + the springs */
    {"bump",          64,  52, 25, 0, 0,         0.05f, 150,   3,   80, 0.16f, 0.60f,  0, 1,  95, 0.30f},
    {"splash",        70,  50, 60, 0, 0,         0.80f, 150,   8,  320, 0.20f, 0.75f,  1, 0,   0, 0},
    {"booster",       50,  74, 90, 2.0f, 0.3f,   0.30f, 200,   3,  260, 0.68f, 0.78f,  1, 0,   0, 0},       /* the kick */
    {"booster empty", 72,  60, 20, 0, 0,         0.20f, 200,   2,   45, 0.40f, 0.42f,  0, 2,  85, 0.6f},
    {"thunder",       34,  28, 400, 0, 0,        0.90f,  55, 260, 2300, 0.18f, 0.42f,  0, 1, 700, 0.6f},
    /* what a thing sounds like tells what it is: a traffic cone hollow, a can / bucket short and metallic, a ball round;
     * something pushed along rubs lightly */
    {"cone",         105,  80, 25, 3.0f, 0.22f,  0, 0,         1,   50, 1.02f, 1.25f,  1, 0,   0, 0, 0, 68},
    {"can",          185, 150,  8, 1.6f, 0.45f,  0.08f, 900,   0.6f, 30, 1.12f, 1.35f, 1, 1, 58, 0.9f, 0, 36},
    {"ball",         95,  62, 30, 0, 0,         0, 0,         2,   55, 0.98f, 1.20f,  1, 0,   0, 0, 0, 66},
    {"rub",           90,  80, 20, 0, 0,         0.60f, 250,   8,   90, 0.14f, 0.30f,  0, 0,   0, 0, 0, 0},
    /* 3, 2, 1 (strength 1/3, 2/3, 1): a crisp 165 Hz front into an 80 Hz body; GO swells, stands and falls */
    {"countdown",    165,  80, 14, 2.0f, 0.20f,  0, 0,         1,   70, 0.74f, 1.05f,  1, 0,   0, 0, 0, 145},
    {"go",            78,  58, 160, 2.0f, 0.30f, 0, 0,        70,  300, 1.25f, 1.25f,  1, 0,   0, 0, 0, 260},
    /* the menus: a crisp click; a rising double step ("to-tock"); a soft falling pulse; a dull knock; two dull pulses */
    {"menu move",    165, 130, 12, 0, 0,         0, 0,         0.7f, 30, 0, 0.42f,     2, 0,   0, 0},
    {"menu press",    95,  90, 20, 0, 0,         0, 0,         1,   42, 0, 0.47f,      2, 1,  52, 1.45f, 1.65f},
    {"menu back",     92,  46, 45, 0, 0,         0, 0,         7,  120, 0, 0.46f,      2, 0,   0, 0},
    {"menu stop",     60,  48, 20, 0, 0,         0, 0,         2,   45, 0, 0.34f,      2, 0,   0, 0},
    {"menu refused",  58,  52, 30, 0, 0,         0, 0,         4,   60, 0, 0.42f,      2, 1, 115, 1.0f},
    {"script",        66,  66,  1, 2.5f, 0.35f,  0, 0,         3,    0, 0.00f, 0.90f,  1, 0,   0, 0},
};

/* the motors of a pad without coils: ground (heavy, light) by the surface, at full speed */
static const float s_motorRoad[PFXS_COUNT][2] = {
    {0, 0}, {0, 0.04f}, {0.04f, 0.02f}, {0.06f, 0.04f}, {0.02f, 0.12f}, {0.08f, 0.13f}, {0, 0.10f}, {0.06f, 0.06f},
    {0, 0.02f}, {0, 0}, {0.03f, 0.09f}, {0, 0.05f}, {0, 0.05f}, {0.12f, 0.02f}, {0, 0}, {0, 0.07f}, {0, 0}};
#define T_MOTOR_SPIN    0.22f       /* light */
#define T_MOTOR_LOCK    0.24f       /* heavy (the light one half) */
#define T_MOTOR_DRIFT   0.14f       /* light */

/* the triggers' forces (0 .. 8 of the pad's ten zones along the travel) */
#define T_TRIG_GAS      2.0f        /* R2 on firm ground */
#define T_TRIG_LOOSE    0.5f        /* the wheels spin free or are in the air */
#define T_TRIG_CLIMB    2.5f        /* added at 45 degrees uphill */
#define T_TRIG_STEP     6.5f        /* the booster's step at the end of the throttle, a booster's / a jump's own point */
#define T_TRIG_BRAKE0   2.0f        /* L2 at the start of its travel .. */
#define T_TRIG_BRAKE1   6.0f        /* .. at the end */
#define T_TRIG_LOCK     1.0f        /* added while the wheels are locked */
static const float s_trigGround[PFXS_COUNT] = {     /* added to the throttle's force by the ground */
    0, 0.5f, 0.5f, 1.5f, 0.5f, 0.5f, 0, 0, 0, 0, 0, 0, 0.5f, 2.5f, 2.0f, 0.5f, -1.0f};

/* the front wheels on the triggers: the vibration's level (of 8) at full speed and normal load, the ground's features a
 * metre (the rate = the tread's speed x this, 8 .. 45 Hz). Under 0.65 nothing is sent: asphalt, concrete, ice */
static const struct {
    float amp, perM;
} s_trigWheel[PFXS_COUNT] = {
    {0, 0}, /* sand */ {1.0f, 3.0f}, /* wet */ {0.9f, 2.0f}, /* dune */ {1.7f, 2.0f}, /* gravel */ {3.2f, 5.0f},
    /* pebbles */ {3.6f, 3.0f}, /* paving */ {2.2f, 2.86f}, /* rock */ {2.6f, 2.2f}, /* concrete */ {0.5f, 2.0f},
    /* asphalt */ {0.3f, 4.0f}, /* wood */ {3.2f, 3.33f}, /* metal */ {1.4f, 4.0f}, /* grass */ {1.2f, 3.0f},
    /* mud */ {2.0f, 1.5f}, /* water */ {1.0f, 1.5f}, /* snow */ {1.4f, 5.0f}, /* ice */ {0.2f, 5.0f}};
#define T_WHEEL_ON      0.6f        /* m/s of the tread: it turns from here .. */
#define T_WHEEL_OFF     0.3f        /* .. and stands below this */
#define T_WHEEL_SLIP    1.3f        /* levels added by a full slip */
#define T_WHEEL_MAX     4           /* the ground's highest level */
#define T_KICK_MAX      5           /* a bump's highest level */
#define T_KICK_MIN      0.25f       /* the weakest bump felt */
#define T_KICK_S        0.11f       /* its length */
#define T_KICK_GAP      0.50f       /* between two of a wheel */
#define T_KICK_HZ       30
/* TriggerWheels 1, single pulses: the trigger's motor clicks once a period, so 15 Hz (67 ms) for 60 ms is one click, two
 * when the report that ends it comes late (up to 100 ms) */
#define T_PULSE_HZ      15
#define T_PULSE_S       0.06f
#define T_PULSE_MAX     3           /* a bump's highest level (of 8), 2 the lightest */
#define T_PULSE_SLIP    1.5f        /* the pulse of the wheels breaking loose: a level of 2 */
#define T_SLIP_ON       0.55f       /* it slips from here .. */
#define T_SLIP_OFF      0.25f       /* .. and has grip again below this for T_SLIP_GRIP s */
#define T_SLIP_GRIP     0.6f

/* ==== end of the tuning ======================================================================================== */

#define TWO_PI 6.2831853f

const char *pfxEventName(int ev)
{
    return ev >= 0 && ev < PFXE_COUNT ? s_evt[ev].name : "?";
}

const char *pfxSurfName(int s)
{
    return s >= 0 && s < PFXS_COUNT ? s_road[s].name : "?";
}

float pfxEventLevel(int ev, float strength, const PFXGAIN *g)
{
    const PFXEVT *e;
    if (ev < 0 || ev >= PFXE_COUNT)
        return 0.0f;
    e = &s_evt[ev];
    return (e->lo + (e->hi - e->lo) * strength) * (e->hit == 2 || ev == PFXE_TICK || ev == PFXE_GO ? 1.0f : g->hits) * g->master;
}

int pfxAmbientEvent(int ev)
{
    return ev >= 0 && ev < PFXE_COUNT && !s_evt[ev].hit;
}

int pfxMenuEvent(int ev)
{
    return ev >= 0 && ev < PFXE_COUNT && s_evt[ev].hit == 2;
}

static float clean01(float v)
{
    return v >= 0.0f ? (v > 1.0f ? 1.0f : v) : 0.0f;    /* (NaN: 0) */
}

/* white noise -1 .. 1 (xorshift) */
static float rnd(PADFX *p)
{
    unsigned x = p->rnd;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    p->rnd = x;
    return (float)(int)x * (1.0f / 2147483648.0f);
}

static float rnd01(PADFX *p)
{
    return rnd(p) * 0.5f + 0.5f;
}

/* the share of the way in n samples for a time constant in ms */
static float ease(float ms, int n)
{
    return 1.0f - expf(-(float)n * 1000.0f / (ms * PFX_RATE));
}

void pfxInit(PADFX *p, unsigned seed)
{
    memset(p, 0, sizeof(*p));
    p->rnd = seed ? seed : 0x1234567u;
    p->road = p->side[0].slideOn = p->side[1].slideOn = 1.0f;
    p->quiet = PFX_RATE;
}

void pfxSetCar(PADFX *p, const PFXCAR *c, const PFXGAIN *g)
{
    int s;
    p->car = *c;
    p->gain = *g;
    p->car.speed = c->speed >= 0.0f && c->speed < 200.0f ? c->speed : 0.0f;
    p->car.water = clean01(c->water), p->car.revs = clean01(c->revs), p->car.throttle = clean01(c->throttle);
    p->car.rain = clean01(c->rain), p->car.wind = clean01(c->wind);
    for (s = 0; s < 2; s++) {
        PFXSIDE *d = &p->car.side[s];
        if (d->surf < 0 || d->surf >= PFXS_COUNT)
            d->surf = PFXS_NONE;
        d->turn = d->turn >= 0.0f && d->turn < 200.0f ? d->turn : 0.0f;
        d->contact = clean01(d->contact), d->spin = clean01(d->spin), d->lock = clean01(d->lock);
        d->drift = clean01(d->drift);
    }
}

/* ---- the events ---- */

static float decayK(float ms)       /* per sample, to 5 % after ms */
{
    return ms > 0.0f ? expf(-3.0f / (ms * 0.001f * PFX_RATE)) : 0.0f;
}

static PFXVOICE *voiceFree(PADFX *p, float level)
{
    int i, best = -1;
    float low = level;
    for (i = 0; i < PFX_VOICES; i++) {
        float l;
        if (!p->v[i].used)
            return &p->v[i];
        l = p->v[i].env * p->v[i].level;
        if (l < low)
            low = l, best = i;      /* (the weakest one makes room, never a stronger one) */
    }
    return best < 0 ? NULL : &p->v[best];
}

void pfxEvent(PADFX *p, int ev, float strength, float side, float front, float seconds)
{
    const PFXEVT *e;
    float k, level, tone;
    int r, lead;
    if (ev < 0 || ev >= PFXE_COUNT)
        return;
    e = &s_evt[ev];
    k = clean01(strength);
    if (k <= 0.0f)
        return;
    side = side > 1.0f ? 1.0f : side >= -1.0f ? side : side < -1.0f ? -1.0f : 0.0f;
    front = front > 1.0f ? 1.0f : front >= -1.0f ? front : front < -1.0f ? -1.0f : 0.0f;
    level = e->lo + (e->hi - e->lo) * k;
    lead = p->stream < PFX_LEAD ? PFX_LEAD - p->stream : 0;     /* (asleep, or only just awake) */
    pfxAwake(p, e->hit == 2, 1.0f);
    if (e->hit != 2 && ev != PFXE_TICK && ev != PFXE_GO)
        level *= p->gain.hits;
    if (e->hit == 2)                    /* (fast stepping: the new one takes over within 3 ms, nothing adds up) */
        for (r = 0; r < PFX_VOICES; r++)
            if (p->v[r].used && p->v[r].bus == 2) {
                if (p->v[r].delay > 0)
                    p->v[r].used = 0;
                p->v[r].envK = decayK(3.0f);
            }
    if (e->hit) {                       /* (the ground, the wheels and the engine make room for all of it) */
        float ms = (ev == PFXE_SCRIPT ? seconds * 1000.0f : e->attMs + e->susMs + e->decMs * 0.6f) + e->gapMs * (float)e->reps;
        r = lead + (int)((ms < 3000.0f ? ms > 0.0f ? ms : 0.0f : 3000.0f) * 0.001f * PFX_RATE);
        p->duckN = r > p->duckN ? r : p->duckN;
    }
    tone = front >= 0.0f ? 1.0f + 0.15f * front : 1.0f + 0.22f * front; /* (from behind: lower and softer) */
    for (r = 0; r <= e->reps; r++) {
        PFXVOICE *v = voiceFree(p, level);
        if (!v)
            return;
        memset(v, 0, sizeof(*v));
        v->used = 1;
        v->ev = ev;
        v->bus = e->hit;
        v->delay = lead + (int)(e->gapMs * (float)r * 0.001f * PFX_RATE);
        v->sus = (int)(e->susMs * (e->hit == 1 && ev != PFXE_TICK && ev != PFXE_GO ? 0.85f + 0.6f * k : 1.0f) * 0.001f *
                       PFX_RATE);       /* (near the ceiling a harder hit is a longer one) */
        v->level = level;
        v->gl = side > 0.0f ? 1.0f - 0.8f * side : 1.0f;    /* (the far coil keeps a fifth) */
        v->gr = side < 0.0f ? 1.0f + 0.8f * side : 1.0f;
        v->f = e->f * tone;
        v->fEnd = e->fEnd * tone;
        v->fK = expf(-1000.0f / (e->fMs * PFX_RATE));
        v->ratio2 = e->ratio2;
        v->amp2 = e->amp2 * (front >= 0.0f ? 1.0f : 1.0f + 0.6f * front);
        v->noise = e->noise;
        v->nK = e->nHz > 0.0f ? 1.0f - expf(-TWO_PI * e->nHz / PFX_RATE) : 0.0f;
        v->att = 1.0f + e->attMs * (front < 0.0f ? 1.0f - 2.0f * front : 1.0f) * 0.001f * PFX_RATE;
        v->env = 1.0f;
        v->envK = decayK(e->hit == 2 ? e->decMs : e->decMs * (0.7f + 0.4f * k) * (r ? 0.8f : 1.0f));
        if (r && e->repF > 0.0f)
            v->f *= e->repF, v->fEnd *= e->repF;
        if (ev == PFXE_SCRIPT) {
            seconds = seconds >= 0.0f ? (seconds > 3.0f ? 3.0f : seconds) : 0.0f;
            v->hold = (int)(seconds * PFX_RATE);
            if (v->hold < 30)
                v->hold = 30;
        }
        level *= e->repGain;
    }
}

void pfxWave(PADFX *p, const float *s, int n, float gain)
{
    int i, best = 0;
    if (!s || n <= 0 || !(gain > 0.0f))
        return;
    for (i = 0; i < PFX_WAVES; i++) {
        if (!p->wave[i].s) {
            best = i;
            break;
        }
        if (p->wave[i].n - p->wave[i].pos < p->wave[best].n - p->wave[best].pos)
            best = i;
    }
    p->wave[best].s = s;
    p->wave[best].n = n;
    p->wave[best].pos = 0;
    p->wave[best].gain = gain > 1.0f ? 1.0f : gain;
}

/* the run flag down: the master fades out; the one-shots go when it is silent (pfxRender) */
void pfxStop(PADFX *p)
{
    p->car.run = 0;
    p->keepMenu = 0;
}

void pfxAwake(PADFX *p, int menu, float seconds)
{
    int n = (int)(seconds * PFX_RATE), *k = menu ? &p->keepMenu : &p->keep;
    *k = n > *k ? n : *k;
}

int pfxStreaming(const PADFX *p)
{
    return !pfxSilent(p) || p->keepMenu > 0 || (p->car.run && p->keep > 0);
}

void pfxCut(PADFX *p)
{
    PFXGAIN g = p->gain;
    unsigned r = p->rnd;
    pfxInit(p, r);
    p->gain = g;
}

int pfxSilent(const PADFX *p)
{
    return p->quiet >= 96;          /* three reports of 32 frames */
}

/* ---- the synthesis ---- */

static void grainStart(PFXSIDEST *s, float f, float ms, float level)
{
    PFXGRAIN *g = &s->g[s->gNext];
    int i;
    for (i = 0; i < PFX_GRAINS; i++)    /* (the next one that is free or weaker) */
        if (s->g[i].env < g->env)
            g = &s->g[i];
    if (g->env > level)
        return;
    s->gNext = (int)(g - s->g + 1) % PFX_GRAINS;
    g->phase = 0.0f;
    g->dphase = TWO_PI * f / PFX_RATE;
    g->env = level;
    g->envK = decayK(ms);
}

/* a two-pole band filter (the trapezoidal state variable form, stable for every frequency under half the rate) */
typedef struct BAND {
    float a1, a2, a3, k, norm;
} BAND;

static BAND bandOf(float f, float q)
{
    BAND b;
    float g;
    f = f < 15.0f ? 15.0f : f > 1200.0f ? 1200.0f : f;
    q = q < 0.3f ? 0.3f : q;
    g = tanf(3.1415927f * f / PFX_RATE);
    b.k = 1.0f / q;
    b.a1 = 1.0f / (1.0f + g * (g + b.k));
    b.a2 = g * b.a1;
    b.a3 = g * b.a2;
    /* the noise's rms after the band is 0.577 sqrt(pi / 2 f / Q / (rate / 2)): scaled to 1 */
    b.norm = b.k / (0.577f * sqrtf(1.5708f * f / q / (PFX_RATE * 0.5f)));
    return b;
}

static float bandRun(const BAND *b, float *s1, float *s2, float x)
{
    float v3 = x - *s2, v1 = b->a1 * *s1 + b->a2 * v3, v2 = *s2 + b->a2 * *s1 + b->a3 * v3;
    *s1 = 2.0f * v1 - *s1;
    *s2 = 2.0f * v2 - *s2;
    return v1 * b->norm;
}

static float softLimit(float x, float knee)
{
    float a = fabsf(x), r = 1.0f - knee;
    if (a <= knee)
        return x;
    a = knee + r * tanhf((a - knee) / r);
    return x < 0.0f ? -a : a;
}

static void voicesRun(PADFX *p, float *hl, float *hr, float *sl, float *sr, float *ml, float *mr)
{
    int i;
    for (i = 0; i < PFX_VOICES; i++) {
        PFXVOICE *v = &p->v[i];
        float x, a;
        if (!v->used)
            continue;
        if (v->delay > 0) {
            v->delay--;
            continue;
        }
        v->phase += TWO_PI * v->f / PFX_RATE;
        if (v->phase > TWO_PI)
            v->phase -= TWO_PI;
        x = sinf(v->phase);
        if (v->amp2 > 0.0f) {
            v->phase2 += TWO_PI * v->f * v->ratio2 / PFX_RATE;
            if (v->phase2 > TWO_PI)
                v->phase2 -= TWO_PI;
            x = (x + v->amp2 * sinf(v->phase2)) / (1.0f + 0.6f * v->amp2);
        }
        v->f = v->fEnd + (v->f - v->fEnd) * v->fK;
        if (v->noise > 0.0f) {
            v->nLp += (rnd(p) - v->nLp) * v->nK;
            x = x * (1.0f - 0.6f * v->noise) + v->noise * v->nLp / (1.4f * sqrtf(v->nK / (2.0f - v->nK)));
        }
        a = (float)v->n < v->att ? (float)v->n / v->att : 1.0f;
        if (v->hold)
            v->env = 1.0f - (float)v->n / (float)v->hold;
        else if ((float)v->n >= v->att + (float)v->sus)
            v->env *= v->envK;
        v->n++;
        x *= a * v->env * v->level;
        if (v->bus == 2)
            *ml += x * v->gl, *mr += x * v->gr;
        else if (v->bus)
            *hl += x * v->gl, *hr += x * v->gr;
        else
            *sl += x * v->gl, *sr += x * v->gr;
        if (v->env < 0.004f)
            v->used = 0;
    }
}

/* a side's eased values for the next n samples */
static void sideEase(PADFX *p, int i, int n, float vk)
{
    PFXSIDEST *s = &p->side[i];
    const PFXSIDE *c = &p->car.side[i];
    const PFXROAD *r = &s_road[c->contact > 0.0f ? c->surf : PFXS_NONE];
    float k = ease(35.0f, n), rate;
    s->contact += (c->contact - s->contact) * ease(c->contact > s->contact ? 12.0f : 18.0f, n);
    s->spin += (c->spin - s->spin) * ease(c->spin > s->spin ? 25.0f : 60.0f, n);
    s->lock += (c->lock - s->lock) * ease(c->lock > s->lock ? 20.0f : 50.0f, n);
    s->turn += (c->turn - s->turn) * ease(30.0f, n);
    s->drift += (c->drift - s->drift) * ease(c->drift > s->drift ? 35.0f : 70.0f, n);
    rate = s->spin > 0.3f || s->lock > 0.3f || s->drift > 0.3f ? T_SLIDE_LONG : 1.0f;
    s->slideOn += (rate - s->slideOn) * ease(rate < 1.0f ? T_SLIDE_S * 1000.0f : 700.0f, n);
    if (r->noise <= 0.0f)
        return;                             /* (in the air the last ground's values stay: `contact` silences it) */
    s->nAmp += (r->noise - s->nAmp) * k;
    s->nF += (r->fLow + (r->fHigh - r->fLow) * vk - s->nF) * k;
    s->nQ += (r->q - s->nQ) * k;
    s->amp += (r->swell - s->amp) * k;
    s->amHz += (r->swellHz - s->amHz) * k;
    s->grain += (r->grain - s->grain) * k;
    rate = p->speed * r->perM;
    rate = rate > r->perSec ? r->perSec : rate;
    s->grainRate += (rate - s->grainRate) * k;
    s->joint += (r->joint - s->joint) * k;
    rate = r->spacing > 0.0f ? p->speed / r->spacing : 0.0f;
    while (rate > T_JOINT_MAX)
        rate *= 0.5f;
    s->jointRate = rate;
}

#define SUB 16

void pfxRender(PADFX *p, float *out, int frames)
{
    while (frames > 0) {
        int n = frames < SUB ? frames : SUB, f, i, any = 0, sounding;
        const PFXCAR *c = &p->car;
        BAND road[2], slide[2], spin[2], water, wind;
        float vk, fast, hard[2], spinHz[2], treadHz[2], treadLv[2], vol, engAmp, boostAmp, habit, run0 = p->run, dt = (float)n / PFX_RATE, still;
        p->stream = pfxStreaming(p) ? (p->stream < PFX_LEAD ? p->stream + n : p->stream) : 0;
        p->keepMenu = p->keepMenu > n ? p->keepMenu - n : 0;
        p->keep = p->keep > n && c->run ? p->keep - n : 0;
        /* ---- the control values, eased, once per block ---- */
        if (c->run)
            p->run += (1.0f - p->run) * ease(T_FADE_IN_MS, n);
        else {
            p->run += (0.0f - p->run) * ease(T_FADE_OUT_MS, n);
            if (p->run < 0.002f) {
                p->run = 0.0f;
            }
        }
        for (i = 0; i < PFX_VOICES; i++)
            any |= p->v[i].used;
        for (i = 0; i < PFX_WAVES; i++)
            any |= p->wave[i].s != NULL;
        if (p->run <= 0.0f && run0 <= 0.0f && !any) {       /* idle */
            memset(out, 0, sizeof(float) * 2 * (size_t)n);
            out += 2 * n;
            frames -= n;
            p->quiet = p->quiet < PFX_RATE ? p->quiet + n : p->quiet;
            continue;
        }
        p->speed += (c->speed - p->speed) * ease(40.0f, n);
        vk = p->speed / (p->speed + 5.0f) * 1.35f;          /* 1 at 14 m/s; the slowest car runs 7 */
        vk = vk > 1.0f ? 1.0f : vk;
        p->revs += (c->revs - p->revs) * ease(60.0f, n);
        p->throttle += (c->throttle - p->throttle) * ease(50.0f, n);
        p->engine += ((c->engine ? 1.0f : 0.0f) - p->engine) * ease(c->engine ? 80.0f : 300.0f, n);
        p->boost += ((c->boost ? 1.0f : 0.0f) - p->boost) * ease(c->boost ? 15.0f : 70.0f, n);
        p->boostAge = c->boost ? p->boostAge + dt : 0.0f;
        p->water += (c->water - p->water) * ease(60.0f, n);
        p->rain += (c->rain - p->rain) * ease(300.0f, n);
        p->wind += (c->wind - p->wind) * ease(800.0f, n);
        /* the long steady ground: felt less with the time, again in full on another one or after a stop */
        i = c->side[0].contact > 0.0f ? c->side[0].surf : c->side[1].contact > 0.0f ? c->side[1].surf : p->roadSurf;
        if (i != p->roadSurf) {
            p->roadSurf = i;
            p->road += (1.0f - p->road) * 0.7f;
        }
        habit = p->speed > 1.0f ? T_HABIT : 1.0f;
        p->road += (habit - p->road) * (1.0f - expf(-dt / (habit < 1.0f ? T_HABIT_S : 1.5f)));
        still = 1.0f - p->speed / 6.0f;
        still = still < 0.0f ? 0.0f : still;
        p->eFreq = 26.0f + 58.0f * p->revs;
        engAmp = p->engine * p->gain.engine * (T_ENGINE_IDLE * (0.25f + 0.75f * still) +
                 T_ENGINE_GAS * p->throttle * (0.4f + 0.6f * still));
        engAmp *= 0.5f + 0.25f * (p->side[0].contact + p->side[1].contact);     /* (softer in the air) */
        boostAmp = p->boost * p->gain.engine * (T_BOOST * (T_BOOST_LONG + (1.0f - T_BOOST_LONG) * expf(-p->boostAge / 3.0f)) +
                   T_BOOST_START * expf(-p->boostAge / 0.5f));
        for (i = 0; i < 2; i++) {
            PFXSIDEST *s = &p->side[i];
            sideEase(p, i, n, vk);
            hard[i] = s_road[c->side[i].surf].hard;
            road[i] = bandOf(s->nF, s->nQ);
            slide[i] = bandOf(hard[i] > 0.5f ? 110.0f + 60.0f * s->drift : 85.0f + 45.0f * s->drift,
                              hard[i] > 0.5f ? 5.0f : 1.2f);
            spin[i] = bandOf(70.0f + 35.0f * hard[i], 1.2f);
            spinHz[i] = 21.0f + 19.0f * s->spin;
            /* the rear wheel itself: from single pulses to a hum by its own turning, clearest when it slips */
            treadHz[i] = s->turn * T_TREAD_PERM;
            if (treadHz[i] > T_TREAD_BEND)
                treadHz[i] = T_TREAD_BEND + (T_TREAD_TOP - T_TREAD_BEND) *
                             (1.0f - expf((T_TREAD_BEND - treadHz[i]) / (T_TREAD_TOP - T_TREAD_BEND)));
            fast = clean01((treadHz[i] - 52.0f) / 43.0f);
            s->treadJit += (T_TREAD_WANDER * rnd(p) - s->treadJit) * ease(40.0f, n);
            treadLv[i] = s->turn > 0.15f ? p->gain.road * s->contact * p->road * (T_TREAD * (s->turn < 1.0f ? s->turn : 1.0f) +
                         T_TREAD_SLIP * s->slideOn * (s->spin > s->drift ? s->spin : s->drift)) *
                         (1.0f - (1.0f - T_TREAD_FAST) * fast) : 0.0f;
            fast = treadHz[i] < 52.0f ? clean01((treadHz[i] - 32.0f) / 20.0f) : 1.0f;   /* (single pulses stay even) */
            treadHz[i] *= 1.0f + fast * (s->treadJit < -0.35f ? -0.35f : s->treadJit > 0.35f ? 0.35f : s->treadJit);
        }
        water = bandOf(70.0f, 0.8f);
        wind = bandOf(48.0f, 1.0f);
        vol = p->gain.master;
        /* ---- the samples ---- */
        for (f = 0; f < n; f++) {
            float hl = 0.0f, hr = 0.0f, ml = 0.0f, mr = 0.0f, sl = 0.0f, sr = 0.0f, x[2], m, d, mono, sw;
            /* the car: engine, booster, water, wind (both coils) */
            p->ePhase += TWO_PI * p->eFreq / PFX_RATE;
            if (p->ePhase > TWO_PI)
                p->ePhase -= TWO_PI;
            mono = engAmp > 0.0002f ? engAmp * (sinf(p->ePhase) + 0.45f * sinf(2.0f * p->ePhase)) * 0.75f : 0.0f;
            if (boostAmp > 0.0005f) {
                p->bPhase += TWO_PI * 54.0f / PFX_RATE;
                p->bFlut += TWO_PI * 13.0f / PFX_RATE;
                if (p->bPhase > TWO_PI)
                    p->bPhase -= TWO_PI;
                if (p->bFlut > TWO_PI)
                    p->bFlut -= TWO_PI;
                p->bn1 += (rnd(p) - p->bn1) * 0.22f;        /* (about 120 Hz) */
                mono += boostAmp * (0.65f * sinf(p->bPhase) * (1.0f + 0.25f * sinf(p->bFlut)) + 1.1f * p->bn1);
            }
            if (p->water > 0.002f) {
                p->waPhase += TWO_PI * 3.7f / PFX_RATE;
                if (p->waPhase > TWO_PI)
                    p->waPhase -= TWO_PI;
                sw = 0.75f + 0.25f * sinf(p->waPhase);
                sl += T_WATER * p->water * sw * bandRun(&water, &p->w1, &p->w2, rnd(p));
                sr += T_WATER * p->water * (1.5f - sw) * bandRun(&water, &p->wa1, &p->wa2, rnd(p));
            }
            if (p->wind > 0.01f)
                mono += T_WIND * p->wind * bandRun(&wind, &p->wi1, &p->wi2, rnd(p));
            if (p->rain > 0.01f && rnd01(p) < T_RAIN_RATE * p->rain / PFX_RATE)
                grainStart(&p->side[rnd(p) > 0.0f], 175.0f + 30.0f * rnd(p), 12.0f, T_RAIN * (0.6f + 0.4f * rnd01(p)));
            /* the ground and the slides, per side */
            for (i = 0; i < 2; i++) {
                PFXSIDEST *s = &p->side[i];
                float on = s->contact, y = 0.0f,
                      lv = on * p->road * p->gain.road * T_GROUND;
                int j;
                if (on > 0.002f) {
                    float am = 1.0f;
                    if (s->amp > 0.01f) {
                        s->amPhase += TWO_PI * s->amHz * (i ? 1.13f : 1.0f) / PFX_RATE;
                        if (s->amPhase > TWO_PI)
                            s->amPhase -= TWO_PI;
                        am = 1.0f - s->amp * (0.5f + 0.5f * sinf(s->amPhase));
                    }
                    y += lv * vk * s->nAmp * am * bandRun(&road[i], &s->s1, &s->s2, rnd(p));
                    if (s->grain > 0.005f && p->speed > 0.3f && rnd01(p) < s->grainRate / PFX_RATE) {
                        const PFXROAD *r = &s_road[c->side[i].surf];
                        if (r->gMs > 0.0f)
                            grainStart(s, r->gF * (1.0f + r->gSpread * rnd(p)), r->gMs,
                                       lv * s->grain * (0.45f + 0.55f * vk) * (0.45f + 0.55f * rnd01(p)));
                    }
                    if (s->joint > 0.005f && p->speed > 0.3f) {
                        const PFXROAD *r = &s_road[c->side[i].surf];
                        s->jointPhase += s->jointRate / PFX_RATE;
                        if (s->jointPhase >= 1.0f) {
                            s->jointPhase -= 1.0f;
                            s->jointWait = c->rearOnly ? 0.0f : T_WHEELBASE / (p->speed > 1.0f ? p->speed : 1.0f) * PFX_RATE;
                            if (!c->rearOnly && s->jointWait < 0.03f * PFX_RATE)
                                s->jointWait = 0.03f * PFX_RATE;
                            if (r->jMs > 0.0f)
                                grainStart(s, r->jF, r->jMs, lv * s->joint * (0.5f + 0.5f * vk));
                        } else if (s->jointWait > 0.0f && (s->jointWait -= 1.0f) <= 0.0f && r->jMs > 0.0f)
                            grainStart(s, r->jF * 1.12f, r->jMs, lv * s->joint * 0.6f * (0.5f + 0.5f * vk));
                    }
                    if (treadLv[i] > 0.001f) {
                        float hum = (treadHz[i] - 32.0f) / 20.0f;   /* (0 under 32 Hz: pulses, 1 over 52 Hz: a tone) */
                        hum = hum < 0.0f ? 0.0f : hum > 1.0f ? 1.0f : hum;
                        s->treadPhase += treadHz[i] / PFX_RATE;
                        if (s->treadPhase >= 1.0f) {
                            s->treadPhase -= 1.0f;
                            if (hum < 1.0f)
                                grainStart(s, 78.0f, 26.0f, 1.7f * treadLv[i] * (1.0f - hum));
                        }
                        y += treadLv[i] * hum * sinf(TWO_PI * s->treadPhase);
                    }
                    if (s->spin > 0.01f) {
                        s->lockPhase += spinHz[i] / PFX_RATE;
                        if (s->lockPhase >= 1.0f)
                            s->lockPhase -= 1.0f;
                        sw = 0.5f + 0.5f * sinf(TWO_PI * s->lockPhase);
                        y += T_SPIN * (0.65f + 0.35f * hard[i]) * p->gain.road * on * s->slideOn * s->spin * sw * 1.3f *
                             bandRun(&spin[i], &s->g1, &s->g2, rnd(p));
                    } else if (s->lock > 0.01f) {
                        s->lockPhase += (13.0f + (p->speed > 12.0f ? 9.0f : p->speed * 0.75f)) / PFX_RATE;
                        if (s->lockPhase >= 1.0f) {
                            s->lockPhase -= 1.0f;
                            grainStart(s, 52.0f + 30.0f * hard[i], 34.0f, T_LOCK * (0.6f + 0.4f * hard[i]) *
                                       p->gain.road * on * s->slideOn * s->lock * (0.8f + 0.2f * rnd01(p)));
                        }
                    }
                    if (s->drift > 0.01f)
                        y += T_DRIFT * p->gain.road * on * s->slideOn * s->drift * bandRun(&slide[i], &s->d1, &s->d2, rnd(p));
                }
                for (j = 0; j < PFX_GRAINS; j++) {
                    PFXGRAIN *g = &s->g[j];
                    if (g->env <= 0.0f)
                        continue;
                    g->phase += g->dphase;
                    if (g->phase > TWO_PI)
                        g->phase -= TWO_PI;
                    y += g->env * sinf(g->phase);
                    g->env *= g->envK;
                    if (g->env < 0.0008f)
                        g->env = 0.0f;
                }
                x[i] = y;
            }
            voicesRun(p, &hl, &hr, &sl, &sr, &ml, &mr);
            sl += x[0] + mono;
            sr += x[1] + mono;
            for (i = 0; i < PFX_WAVES; i++)
                if (p->wave[i].s) {
                    m = p->wave[i].s[p->wave[i].pos] * p->wave[i].gain;
                    hl += m, hr += m;
                    if (++p->wave[i].pos >= p->wave[i].n)
                        p->wave[i].s = NULL;
                }
            /* the mixer: the hits hold the rest down; the ceiling; the volume; the limiter */
            m = fabsf(hl) > fabsf(hr) ? fabsf(hl) : fabsf(hr);
            d = fabsf(ml) > fabsf(mr) ? fabsf(ml) : fabsf(mr);
            m = d > m ? d : m;
            if (m > p->duck)
                p->duck += (m - p->duck) * 0.25f;
            else
                p->duck -= p->duck * (1000.0f / (T_DUCK_MS * 0.45f * PFX_RATE));
            d = p->duck * 1.7f;
            d = 1.0f - T_DUCK * (d > 1.0f ? 1.0f : d);
            if (p->duckN > 0)
                p->duckN--, p->duckG += (1.0f - p->duckG) * 0.18f;     /* (within 5 ms) */
            else
                p->duckG -= p->duckG * (1000.0f / (T_DUCK_BACK_MS * 0.4f * PFX_RATE));
            d = d < 1.0f - T_DUCK * p->duckG ? d : 1.0f - T_DUCK * p->duckG;
            sl = softLimit(sl * d / T_AMBIENT_CEIL, 0.6f) * T_AMBIENT_CEIL;
            sr = softLimit(sr * d / T_AMBIENT_CEIL, 0.6f) * T_AMBIENT_CEIL;
            m = vol * (run0 + (p->run - run0) * (float)(f + 1) / (float)n);
            x[0] = softLimit((sl + hl) * m + ml * vol, T_LIMIT);     /* (the menus': not under the run flag) */
            x[1] = softLimit((sr + hr) * m + mr * vol, T_LIMIT);
            for (i = 0; i < 2; i++) {
                float a = fabsf(x[i]);
                if (!(a <= 1.0f))                       /* (never a NaN to the coils) */
                    x[i] = 0.0f;
                else if (a > p->peak)
                    p->peak = a;
            }
            sounding = fabsf(x[0]) > 0.003f || fabsf(x[1]) > 0.003f;
            p->quiet = sounding ? 0 : p->quiet < PFX_RATE ? p->quiet + 1 : p->quiet;
            if (sounding && c->run)
                p->keep = PFX_RATE;                     /* (a second of silence after the last sound) */
            out[0] = x[0];
            out[1] = x[1];
            out += 2;
        }
        if (!c->run && p->run <= 0.0f) {        /* faded out: what is left of the one-shots goes */
            for (i = 0; i < PFX_VOICES; i++)
                if (p->v[i].bus != 2)
                    p->v[i].used = 0;
            memset(p->wave, 0, sizeof(p->wave));
            for (i = 0; i < 2; i++) {
                memset(p->side[i].g, 0, sizeof(p->side[i].g));
                p->side[i].contact = p->side[i].spin = p->side[i].lock = p->side[i].drift = 0.0f;
            }
            p->duck = p->duckG = 0.0f;
            p->duckN = 0;
            p->boost = p->water = 0.0f;
        }
        frames -= n;
    }
}

/* ---- the surfaces ---- */

static int has(const char *name, const char *list)      /* one of the words (space separated) is in the name */
{
    char w[24];
    while (*list) {
        int n = 0;
        while (*list == ' ')
            list++;
        while (*list && *list != ' ' && n < 23)
            w[n++] = *list++;
        w[n] = 0;
        if (n && strstr(name, w))
            return 1;
    }
    return 0;
}

static int same(const char *a, const char *lower)     /* (a in any case) */
{
    for (; *a && (*a >= 'A' && *a <= 'Z' ? *a + 32 : *a) == *lower; a++, lower++)
        ;
    return !*a && !*lower;
}

/* The kinds of materials.ini (material.c s_kindNames) as they are felt. Left out: none, foliage, flat, cutout, tyre -
 * they say nothing about a ground. */
static const struct {
    const char *kind;
    int surf;
} s_kindFelt[] = {
    {"sand", PFXS_SAND}, {"wetsand", PFXS_WETSAND}, {"dunesand", PFXS_DUNE}, {"gravel", PFXS_GRAVEL}, {"pebbles", PFXS_PEBBLES},
    {"stonewall", PFXS_PAVING}, {"flagstone", PFXS_PAVING}, {"rock", PFXS_ROCK}, {"hill", PFXS_ROCK}, {"planks", PFXS_WOOD},
    {"shingles", PFXS_WOOD}, {"posts", PFXS_WOOD}, {"rust", PFXS_METAL}, {"metal", PFXS_METAL}, {"asphalt", PFXS_ASPHALT},
    {"concrete", PFXS_CONCRETE}, {"mud", PFXS_MUD}, {"grass", PFXS_GRASS}, {"hay", PFXS_GRASS}};

/* The physics' id comes first: sand, wet sand, dune sand, gravel, asphalt, wood, stone, metal (the textures' surface
 * bits). Where it does not know the surface (0) or is too coarse (5 gravel or pebbles, 8 the kinds of stone), a mod's
 * own word for its texture decides (materials.ini kind=), else the names of the base game's textures. Mud has no id of its
 * own: a kind=mud always counts. Unknown: asphalt, the quietest one. */
int pfxSurface(int id, const char *tex, const char *kind)
{
    char n[64];
    int i, k = PFXS_NONE;
    for (i = 0; kind && i < (int)(sizeof(s_kindFelt) / sizeof(s_kindFelt[0])); i++)
        if (same(kind, s_kindFelt[i].kind))
            k = s_kindFelt[i].surf;
    if (k == PFXS_MUD)
        return k;
    for (i = 0; tex && tex[i] && i < 63; i++)
        n[i] = tex[i] >= 'A' && tex[i] <= 'Z' ? (char)(tex[i] + 32) : tex[i];
    n[i] = 0;
    switch (id) {
    case 1: return PFXS_SAND;
    case 2: return PFXS_WETSAND;
    case 3: return PFXS_DUNE;
    case 4: return PFXS_GRASS;              /* ("unused4": `grass` and `seno`, hay) */
    case 5: return k == PFXS_PEBBLES || (!k && has(n, "broken_stone")) ? PFXS_PEBBLES : PFXS_GRAVEL;
    case 6: return PFXS_ASPHALT;
    case 7: return PFXS_WOOD;
    case 8:
        if (k)
            return k == PFXS_CONCRETE || k == PFXS_PAVING ? k : PFXS_ROCK;
        if (has(n, "beton concrete column wall_ basa baza bunker"))
            return PFXS_CONCRETE;
        return has(n, "floor_2 stone") ? PFXS_PAVING : PFXS_ROCK;
    case 9: return PFXS_METAL;
    case 10: return PFXS_WATER;
    default: break;
    }
    if (k)
        return k;
    return has(n, "beton_cleen") ? PFXS_CONCRETE : has(n, "wt_wetsand") ? PFXS_WETSAND : has(n, "tile") ? PFXS_PAVING :
           PFXS_ASPHALT;
}

/* ---- the motors (an Xbox pad, a DualShock 4, a DualSense without the haptics) ---- */

void pfxMotors(const PFXCAR *c, const PFXGAIN *g, float *low, float *high)
{
    float vk = c->speed / (c->speed + 5.0f) * 1.35f, l = 0.0f, h = 0.0f, spin = 0.0f, lock = 0.0f, drift = 0.0f;
    int i;
    vk = clean01(vk);
    for (i = 0; i < 2; i++) {
        const PFXSIDE *s = &c->side[i];
        float on = clean01(s->contact);
        if (s->surf > 0 && s->surf < PFXS_COUNT) {
            l += 0.5f * on * vk * s_motorRoad[s->surf][0];
            h += 0.5f * on * vk * s_motorRoad[s->surf][1];
        }
        spin = on * s->spin > spin ? on * s->spin : spin;
        lock = on * s->lock > lock ? on * s->lock : lock;
        drift = on * s->drift > drift ? on * s->drift : drift;
    }
    h = spin * T_MOTOR_SPIN > h ? spin * T_MOTOR_SPIN : h;
    h = drift * T_MOTOR_DRIFT > h ? drift * T_MOTOR_DRIFT : h;
    h = lock * T_MOTOR_LOCK * 0.5f > h ? lock * T_MOTOR_LOCK * 0.5f : h;
    l = lock * T_MOTOR_LOCK > l ? lock * T_MOTOR_LOCK : l;
    *low = c->run ? clean01(l * g->road) : 0.0f;
    *high = c->run ? clean01(h * g->road) : 0.0f;
}

static const float s_motorSide[PFXS_COUNT] = {      /* a rear wheel's ground at full speed (before Rumble) */
    0, 0.38f, 0.40f, 0.50f, 0.56f, 0.62f, 0.52f, 0.55f, 0.32f, 0.22f, 0.56f, 0.40f, 0.38f, 0.58f, 0.32f, 0.46f, 0.24f};
#define T_MOTOR_SLIP    0.85f       /* a full wheelspin, drift or locked wheel */
#define T_MOTOR_ROLL    0.16f       /* the least while the wheel turns: under it a motor is hardly felt */

void pfxMotorsSides(const PFXCAR *c, const PFXGAIN *g, float *left, float *right)
{
    int i;
    for (i = 0; i < 2; i++) {
        const PFXSIDE *s = &c->side[i];
        float v = s->surf > 0 && s->surf < PFXS_COUNT ? s_motorSide[s->surf] * clean01(c->speed / (c->speed + 5.0f) * 1.35f) : 0.0f, k;
        v = v < T_MOTOR_ROLL && s->turn > 0.6f ? T_MOTOR_ROLL : v;
        k = clean01(s->spin) > clean01(s->lock) ? clean01(s->spin) : clean01(s->lock);
        k = clean01(s->drift) > k ? clean01(s->drift) : k;
        v = T_MOTOR_SLIP * k > v ? T_MOTOR_SLIP * k : v;
        *(i ? right : left) = c->run ? clean01(v * clean01(s->contact) * g->road) : 0.0f;
    }
}

/* ---- the adaptive triggers ---- */

static int force(float v, float strength)
{
    int f = (int)(v * strength + 0.5f);
    return f < 0 ? 0 : f > 8 ? 8 : f;
}

float pfxTrigLoad(int surf, float climb)
{
    return s_trigGround[surf >= 0 && surf < PFXS_COUNT ? surf : 0] + T_TRIG_CLIMB * clean01(climb);
}

/* a front wheel's vibration for its trigger: the level by the ground's roughness, the speed, the load and the slip,
 * the rate by how fast the tread runs over the ground's features. Both are quantised with a hysteresis, so that a
 * steady drive sends nothing. */
void pfxWheelStep(PFXWHEEL *w, const PFXWHEELIN *in, float dt)
{
    static const int ladder[] = {8, 11, 15, 20, 27, 36, 45};
    const int top = (int)(sizeof(ladder) / sizeof(ladder[0])) - 1;
    int s = in->surf > 0 && in->surf < PFXS_COUNT ? in->surf : PFXS_NONE;
    float v = in->v >= 0.0f && in->v < 200.0f ? in->v : 0.0f, vk, amp = 0.0f, hz;
    dt = dt > 0.0f ? (dt < 0.1f ? dt : 0.1f) : 0.0f;
    w->turns = v > (w->turns ? T_WHEEL_OFF : T_WHEEL_ON);
    w->kickWait = w->kickWait > dt ? w->kickWait - dt : 0.0f;
    w->kickT = w->kickT > dt ? w->kickT - dt : 0.0f;
    if (!w->turns || s == PFXS_NONE) {              /* it stands, is locked or in the air: nothing, at once */
        w->amp = w->kickT = 0.0f;
        w->level = w->base = w->hz = w->step = 0;
        w->gripT += dt;
        if (w->gripT > T_SLIP_GRIP)
            w->slips = 0;
        return;
    }
    if (in->single) {
        float slip = clean01(in->slip), a = in->kick > T_KICK_MIN ? 1.0f + 2.0f * clean01(in->kick) : 0.0f;
        w->amp = 0.0f;
        w->base = w->step = 0;
        w->gripT = slip < T_SLIP_OFF ? w->gripT + dt : 0.0f;
        if (w->slips && w->gripT > T_SLIP_GRIP)
            w->slips = 0;
        if (!w->slips && slip > T_SLIP_ON) {
            w->slips = 1;
            a = a > T_PULSE_SLIP ? a : T_PULSE_SLIP;
        }
        if (a > 0.0f && w->kickWait <= 0.0f) {
            w->kickAmp = a;
            w->kickT = T_PULSE_S;
            w->kickWait = T_KICK_GAP;
        }
        w->level = w->kickT > 0.0f ? (int)(w->kickAmp + 0.5f) : 0;
        w->level = w->level > T_PULSE_MAX ? T_PULSE_MAX : w->level;
        w->hz = w->level ? T_PULSE_HZ : 0;
        return;
    }
    vk = clean01(v / (v + 5.0f) * 1.35f);
    amp = s_trigWheel[s].amp * (0.45f + 0.55f * vk) * (0.8f + 0.4f * clean01(in->load)) + T_WHEEL_SLIP * clean01(in->slip);
    w->amp += (amp - w->amp) * (1.0f - expf(-dt / (amp > w->amp ? 0.07f : 0.05f)));
    if (w->amp > (float)w->base + 0.65f || w->amp < (float)w->base - 0.65f)
        w->base = (int)(w->amp + 0.5f);
    w->base = w->base > T_WHEEL_MAX ? T_WHEEL_MAX : w->base;
    hz = v * s_trigWheel[s].perM;
    while (w->step < top && hz > (float)ladder[w->step + 1] * 1.05f)
        w->step++;
    while (w->step > 0 && hz < (float)ladder[w->step] * 0.88f)
        w->step--;
    if (in->kick > T_KICK_MIN && w->kickWait <= 0.0f) {
        w->kickAmp = 1.0f + 2.0f * clean01(in->kick);
        w->kickT = T_KICK_S;
        w->kickWait = T_KICK_GAP;
    }
    w->level = w->base;
    w->hz = w->base ? ladder[w->step] : 0;
    if (w->kickT > 0.0f) {
        w->level = w->base + (int)(w->kickAmp + 0.5f);
        w->level = w->level > T_KICK_MAX ? T_KICK_MAX : w->level;
        w->hz = T_KICK_HZ;
    }
}

/* both front wheels on one trigger: the stronger one leads (a bump of either kicks), at the same level the faster one */
void pfxWheelsBoth(const PFXWHEEL *a, const PFXWHEEL *b, int *level, int *hz)
{
    if (b->level > a->level || (b->level == a->level && b->hz > a->hz))
        a = b;
    *level = a->level;
    *hz = a->hz;
}

/* One effect at a time: the vibration mode 0x26 has no resistance of its own. So the front wheels' vibration takes the gas's
 * trigger while there is one, except where the finger needs the booster's step on the same trigger. Every other trigger
 * (the brake, a booster, a jump) has its resistance only and never vibrates. */
static void trigOne(const PFXTRIG *t, int side, unsigned char *o)
{
    int role = t->role[side], z[10], i, v, level;
    float k = t->strength, base;
    padTrigOff(o);
    if (k <= 0.0f)
        return;
    level = (role == PFXT_THROTTLE || role == PFXT_THROTTLEBOOST) && t->hz > 0 ? force((float)t->level, k) : 0;
    if (role == PFXT_BRAKE && t->reverse)
        role = PFXT_THROTTLE;                   /* (driving backwards it is the gas: its resistance, no vibration) */
    if (level > 0 && !(role == PFXT_THROTTLEBOOST && t->boostReady && !t->boostFiring && t->pull[side] > 0.6f)) {
        for (i = 0; i < 10; i++)
            z[i] = level;
        padTrigVibration(o, z, t->hz);
        return;
    }
    switch (role) {
    case PFXT_THROTTLE:
    case PFXT_THROTTLEBOOST:
        base = T_TRIG_GAS + t->load;
        if (t->air || t->spin > 0.75f)
            base = T_TRIG_LOOSE;
        for (i = 0; i < 10; i++) {              /* a little firmer towards the end */
            v = force(base * (0.8f + 0.05f * (float)i), k);
            z[i] = i < 1 ? 0 : v;
        }
        if (role == PFXT_THROTTLEBOOST && t->boostReady && !t->boostFiring)
            z[8] = force(T_TRIG_STEP, k);       /* the step to press through; behind it the booster */
        padTrigFeedback(o, z);
        return;
    case PFXT_BRAKE:                            /* (locked wheels stand still: stiffer, no vibration) */
        base = t->air ? 0.3f : t->surf == PFXS_ICE ? 0.4f : t->surf == PFXS_SNOW ? 0.75f : 1.0f;
        for (i = 0; i < 10; i++)
            z[i] = force(base * (T_TRIG_BRAKE0 + (T_TRIG_BRAKE1 - T_TRIG_BRAKE0) * (float)i / 9.0f +
                                 (t->lock > 0.25f && !t->air ? T_TRIG_LOCK : 0.0f)), k);
        padTrigFeedback(o, z);
        return;
    case PFXT_BOOST:
        if (t->boostReady && !t->boostFiring)
            padTrigWeapon(o, 3, 5, force(T_TRIG_STEP, k));
        else {                                  /* it fires (felt in the grips) or is empty: no point, hardly a force */
            for (i = 0; i < 10; i++)
                z[i] = i < 1 ? 0 : force(0.9f, k);
            padTrigFeedback(o, z);
        }
        return;
    case PFXT_JUMP:
        if (!t->air)
            padTrigWeapon(o, 2, 4, force(T_TRIG_STEP * 0.75f, k));
        return;
    default:
        return;
    }
}

void pfxTriggers(const PFXTRIG *t, unsigned char *right, unsigned char *left)
{
    trigOne(t, 0, right);
    trigOne(t, 1, left);
}

/* ---- the pads' speaker (PadSpeaker) ----
 * The recordings of the hits, at the device's own rate. Every sound has short edges, a voice taken away for a new one
 * dies away within a ms or two, and the limiter turns down at once and lets go slowly: no clicks, no clipping. */

float pspkHitGain(float k)
{
    k = k > 0.0f ? k < 1.0f ? k : 1.0f : 0.0f;      /* (a NaN: 0) */
    return powf(10.0f, T_SPK_SOFT_DB * (1.0f - k) / 20.0f);
}

void pspkPlay(PSPKMIX *m, const float *s, int n, int rate, int outRate, float pitch, float gain, float cutHz)
{
    PSPKVOICE *v = NULL;
    int i;
    if (!s || n < 2 || rate <= 0 || outRate <= 0 || !(gain > 0.0f) || !(pitch > 0.01f))
        return;
    for (i = 0; i < PSPK_VOICES && !v; i++)
        if (!m->v[i].s)
            v = &m->v[i];
    if (!v) {                                   /* all busy: the one nearest its end */
        for (v = m->v, i = 1; i < PSPK_VOICES; i++)
            if (m->v[i].pos / m->v[i].n > v->pos / v->n)
                v = &m->v[i];
        m->left += v->lp * v->gain;
    }
    memset(v, 0, sizeof(*v));
    v->s = s;
    v->n = n;
    v->step = (double)rate * pitch / outRate;
    v->gain = gain;
    v->lpK = cutHz > 0.0f && cutHz < 0.4f * outRate ? 1.0f - expf(-6.2831853f * cutHz / (float)outRate) : 1.0f;
}

int pspkRender(PSPKMIX *m, int outRate, float *out, int n)
{
    float in = T_SPK_IN_MS * 0.001f * (float)outRate, end = T_SPK_OUT_MS * 0.001f * (float)outRate,
          stop = T_SPK_STOP_MS * 0.001f * (float)outRate, let = expf(-1000.0f / (T_SPK_LIMIT_MS * (float)outRate)),
          die = expf(-1000.0f / (float)outRate);
    int i, k, on = 0;
    if (!(m->limit > 0.0f))
        m->limit = 1.0f;
    for (i = 0; i < n; i++) {
        float x = m->left, a;
        m->left = fabsf(m->left) < 1e-5f ? 0.0f : m->left * die;
        on |= x != 0.0f;
        for (k = 0; k < PSPK_VOICES; k++) {
            PSPKVOICE *v = &m->v[k];
            int j = (int)v->pos;
            float left, e = 1.0f;
            if (!v->s)
                continue;
            if (j + 1 >= v->n || (v->stop && (float)v->stop >= stop)) {
                v->s = NULL;
                continue;
            }
            on = 1;
            left = (float)((v->n - 1 - v->pos) / v->step);          /* (output samples to its end) */
            if ((float)v->age < in)
                e = (float)v->age / in;
            if (left < end)
                e *= left / end;
            if (v->stop)
                e *= 1.0f - (float)v->stop++ / stop;
            v->lp += (e * (v->s[j] + (v->s[j + 1] - v->s[j]) * (float)(v->pos - j)) - v->lp) * v->lpK;
            x += v->lp * v->gain;
            v->pos += v->step;
            v->age++;
        }
        a = fabsf(x);
        m->limit = 1.0f - (1.0f - m->limit) * let;
        if (a * m->limit > T_SPK_CEIL)
            m->limit = T_SPK_CEIL / a;
        out[i] = x * m->limit;
    }
    return on;
}

void pspkStop(PSPKMIX *m)
{
    int i;
    for (i = 0; i < PSPK_VOICES; i++)
        if (m->v[i].s && !m->v[i].stop)
            m->v[i].stop = 1;
}

void pspkCut(PSPKMIX *m)
{
    memset(m, 0, sizeof(*m));
}

int pspkBusy(const PSPKMIX *m)
{
    int i;
    for (i = 0; i < PSPK_VOICES; i++)
        if (m->v[i].s)
            return 1;
    return m->left != 0.0f;
}
