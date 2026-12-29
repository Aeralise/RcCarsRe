/* Modern ([Controls] Gamepad, not in the original): gamepads as joystick devices of the input layer
 * (src\core\gminput.c). Xbox controllers through XInput (XInput 1.4, built into Windows), the DualShock 4 and the
 * DualSense through raw HID (SetupAPI + hid.dll, the reports in src\modern\padhid.c). Four slots in connection
 * order: slot 0 is player 1's pad (a pad that goes leaves its slot to the next one). Hot-plug: XInput's users are
 * polled (the free ones once a second), HID is enumerated again at WM_DEVICECHANGE (and every 5 s in the menus).
 * The pads' state becomes the DIJOYSTATE the original's joystick reads (padToJoyState: the dead zone as
 * DirectInput's, then joyFrame = 0x49ba40), so the menus and the race take them through the original's bindings.
 *
 * Output (player 1's pad, slot 0; in the split screen also player 2's, slot 1, each by its own car - state per
 * slot in PADFB): rumble (XInput's motors, the Sony pads' motors) on car-car hits, the "Hit!" / "Great
 * hit!" messages, bullet hits, landing after a jump, big bumps and while the booster fires, scaled by Rumble; the
 * DualSense's adaptive triggers in a race (AdaptiveTriggers: a light resistance on R2, the throttle, a stronger one
 * on L2, the brake); the light bar (LightBar, DualSense and DualShock 4): LightBar=gps (the default) the colour of
 * the player's direction arrow while the car races (gpsStep), else / LightBar=place by the player's place: 1st green,
 * 2nd yellow, 3rd orange, 4th and after red, yellow (255 170 0, like the menus' background) in the menus. A mod's Lua script may set the light bar, a rumble
 * pulse and the trigger effects (padScript*: never past the player's Rumble / LightBar / AdaptiveTriggers).
 *
 * Since 2026-12-29 the DualSense's feedback comes from the car's state (telemetry below -> src\modern\padfx.c, the
 * synthesised haptics and the trigger effects; src\modern\padspk.c sends the haptics): while its voice coils take them
 * (padHapticsLive) its motors stay at 0 and every event goes to the coils. The other pads (and PadHaptics=0) keep the
 * motors, with the ground's and the slides' share added. The numbers are all at the top of padfx.c; the map is
 * research\reimpl\pad_feedback.md.
 * The motors and the trigger effects act only while
 * player 1's car races (padRaceFeedback called within the last 150 ms for a car not finished): once the race is
 * finished, paused, on the results, unloaded or in the menus everything is dropped and the motors go to 0. */
#include <windows.h>
#ifdef RCRE_PLAT_SDL
/* (SDL3 build) the pads through SDL_Gamepad (Xbox, DualShock 4, DualSense, the Steam Deck's own controls ...): the
 * state, the motors (SDL_RumbleGamepad), the light bar (SDL_SetGamepadLED), the player LEDs (the player index) and
 * the DualSense's trigger effects (SDL_SendGamepadEffect with SDL's DS5EffectsState_t: enable bits 0x04 / 0x08, the
 * effects at bytes 10 / 21, as padhid.c's own report). Not here: the HID paths (PadSpeaker / PadHaptics, padspk.c) */
#include <SDL3/SDL.h>
#else
#include <xinput.h>
#include <setupapi.h>
#include <hidsdi.h>
#endif
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "font.h"
#include "gmrwidget.h"
#include "gamepad.h"
#include "padfx.h"
#include "modern.h"
#include "carphys.h"
#include "carset.h"
#include "racelogic.h"
#include "race.h"
#include "racers.h"
#include "players.h"
#include "plat.h"
#include "collide.h"
#include "r3dobj.h"
#include "tex.h"
#include "mem.h"
#include "modfs.h"
#include "snow.h"
#include "weather.h"
#include "carsnd.h"

enum { CTL_NONE, CTL_XINPUT, CTL_HID, CTL_SDL, CTL_SINK };

typedef struct PADCTL {             /* one controller */
    int kind;                       /* CTL_* */
    int hidKind;                    /* PADHID_* */
    int bt;                         /* HID over Bluetooth */
    DWORD xuser;                    /* XInput's user index */
    HANDLE h;
#ifdef RCRE_PLAT_SDL
    SDL_Gamepad *gp;                /* (CTL_SDL) */
    SDL_JoystickID id;
#else
    OVERLAPPED ovr, ovw;
#endif
    int reading, writing;
    unsigned char in[1024], out[1024];
    int inLen, outLen;
    char path[512];
    PADSTATE st;
    PADOUT sent;
    int sentOk;
    unsigned seq;
    DWORD lastWrite;
    char name[64];
    int logged;                     /* input reports logged (the first few) */
    float motorLog[2];              /* the motors last logged (heavy, light) */
} PADCTL;

#define MAXCTL 8

/* the springs' speed (m/s) from which a bump is felt, and where it is full */
#define PAD_BUMP_MIN 0.45f
#define PAD_BUMP_FULL 2.5f

static PADCTL s_ctl[MAXCTL];
static PADCTL *s_slot[PAD_SLOTS];
static INPDEV *s_dev[PAD_SLOTS];
static int s_on, s_race, s_rescan;
static int s_pausedRace;            /* the menus' input mode under a race screen: its pause menu */
static int s_kindOk;                /* the mods' materials.ini kinds are read (kindsLoad) */
static DWORD s_resumeTick;          /* (outTicks) the race's input mode came back from it */
static int s_final;                 /* padResetAll sent the pads' reset: the frames write nothing more */
static unsigned s_swallow[PAD_SLOTS];   /* buttons hidden from the input layer until let go (padIntroSkip) */
static void *s_cs;                  /* (platMutex) the HID writes (the -dev console's close calls padResetAll on its
                                     * thread) */
static int s_csOk;
static float s_deadZone = 0.125f;
static DWORD s_xFree;               /* the last poll of the free XInput users */
static DWORD s_hidScan;             /* the last HID enumeration */

/* the rumble: short pulses, linear decay, real time (they fade also while the game is paused) */
typedef struct PULSE {
    float low, high;
    DWORD start, ms;
} PULSE;

#define FB_SLOTS PAD_SLOTS          /* a player's pad can be in any slot (the one used last: padActiveSlot) */
#define PAD_WHEELS 6

typedef struct PADFB {              /* one player's feedback (padRaceFeedback with the player's slot) */
    PULSE pulse[8];
    float boostLow, boostHigh;
    DWORD boostTime;
    float waterLow, waterHigh;
    DWORD waterTime, splashLast;
    int place;
    const CARPHYS *car;             /* the player's car (padRaceFeedback), the one whose contacts rumble */
    DWORD fedTick;                  /* the last padRaceFeedback of a racing car (GetTickCount) */
    int fedOk;                      /* ... within the last 150 ms: the motors and triggers may act */
    DWORD hitLast[PADHIT_KINDS], touchLast[PADHIT_KINDS];   /* felt last; touched last */
    float hitK[PADHIT_KINDS], hitKmh[PADHIT_KINDS];         /* how hard the contact that goes on began */
    const CARPHYS *last;            /* padRaceFeedback's own state: the car of the last call */
    float air, vy;
    int onGround, wasWet;
    /* LightBar=gps: the colour of the player's direction arrow (racelogic.c 0x4e9650 / hudmath.c arrowColor) */
    int gpsOk;                      /* a colour was taken in this race */
    DWORD gpsTick;                  /* the last 10 Hz step */
    float gpsCur[3];                /* the light bar's colour now, eased towards the arrow's */
    unsigned char gpsLed[3];
    int gpsLogged[3];               /* the last colour logged */
    /* the car's state for the haptics and the triggers (telemetry) */
    PFXCAR tel;
    int telOk;
    float pend[PADHIT_KINDS];       /* the contacts answered since the last flush: their strength */
    int prop;                       /* .. and the PADHIT_STONE's event */
    float rub, rubT;                /* a contact that goes on: its strength, s until it is felt again */
    int pendAny;
    float velPrev[3], posPrev[3];   /* the body at the last call */
    int resets;
    float gndT;                     /* until the ground is asked for again */
    int wSurf[PAD_WHEELS];
    float wOff[PAD_WHEELS];         /* s since the wheel's last contact */
    float sPrev[PAD_WHEELS], sT;    /* the springs' extensions at the start of the measuring window */
    float bumpWait[2], landWait, hitWait;   /* s until the next bump (left, right); since a landing / a hit: no second one */
    float fallV, idleT;
    int wasBoost, boostKey, grabbed;
    float climb, spinMax;
    PFXWHEEL fw[2];                 /* the front wheels on the triggers: left, right */
    float spinPrev[PAD_WHEELS], kick[2];    /* the wheels' angles at the last call; a bump under the front ones since then */
    double tokT;                    /* the trigger reports' budget (trigStep) */
    float tok;
    float load, loadUsed;           /* the throttle trigger's load, eased, and the step of it that is set */
    float airT;                     /* s since a wheel touched */
    int slipState;                  /* 0 grip, 1 at the limit, 2 spinning; the time it may fall back at */
    double slipUntil;
    unsigned char trigR[11], trigL[11];
    double trigT;                   /* the last change of the trigger effects (feelTime) */
    float ambLow, ambHigh;          /* the motors' ground and slides */
    double ambT;
} PADFB;

static PADFB s_fb[FB_SLOTS] = {{{{0}}, 0, 0, 0, 0, 0, 0, 0, -1}, {{{0}}, 0, 0, 0, 0, 0, 0, 0, -1},
                               {{{0}}, 0, 0, 0, 0, 0, 0, 0, -1}, {{{0}}, 0, 0, 0, 0, 0, 0, 0, -1}};

static int slotPlayer(int slot);
static void hitsFlush(int slot, PADFB *f);

/* ---- the test sink (rebuild only, default off) ----
 * RCCARSRE_PADSINK=<folder>[|<ds-bt|ds-usb|ds4|xbox>[|live]]: no real pad is touched - neither XInput, HID, SDL,
 * DirectInput nor an audio endpoint is opened; a made-up pad of that kind stands in slot 0, and what a real one would get
 * is written into the folder: haptics.wav (the coils, 3000 Hz stereo, by the game's clock; `live`: by the worker thread
 * in real time), output.csv (motors, light bar, player LEDs, trigger effects, at the reports' rate), events.csv, car.csv.
 * RCCARSRE_PADSINK_NOFOCUS=<from>-<to>: the game counts as in the background between these seconds.
 * RCCARSRE_PADSINK_INPUT="<s>:<what>=<v>[,..][;..]": the made-up pad's input from second s on (what: rt lt lx ly rx ry
 * -1 .. 1, b the PADB_* mask in hex; the rest stays as it was; auto=1: it drives by the race's direction arrow - gas,
 * steering, backwards when stuck, the reset key when that does not help). */
static struct {
    int init, on, hid, bt, live;
    double from, to;
    char dir[MAX_PATH];
    FILE *out;
} s_snk;
static double s_snkTime;

int padSinkOn(void)
{
    char v[MAX_PATH + 32], *k, *l;
    if (s_snk.init)
        return s_snk.on;
    s_snk.init = 1;
    if (!platGetEnv("RCCARSRE_PADSINK", v, sizeof(v)) || !v[0])
        return 0;
    if ((k = strchr(v, '|')) != NULL) {
        *k++ = 0;
        if ((l = strchr(k, '|')) != NULL) {
            *l++ = 0;
            s_snk.live = !_stricmp(l, "live");
        }
    }
    s_snk.hid = k && !_stricmp(k, "xbox") ? 0 : k && !_stricmp(k, "ds4") ? PADHID_DS4 : PADHID_DUALSENSE;
    s_snk.bt = !k || _stricmp(k, "ds-usb") != 0;
    lstrcpynA(s_snk.dir, v, sizeof(s_snk.dir));
    if (platGetEnv("RCCARSRE_PADSINK_NOFOCUS", v, sizeof(v)))
        sscanf(v, "%lf-%lf", &s_snk.from, &s_snk.to);
    s_snk.on = 1;
    return 1;
}

int padSinkLive(void)
{
    return s_snk.live;
}

double padSinkTime(void)
{
    return s_snkTime;
}

const char *padSinkDir(void)
{
    return s_snk.dir;
}

int padSinkFront(void)
{
    return s_snk.on && !(s_snkTime >= s_snk.from && s_snkTime < s_snk.to);
}

static int s_snkAuto;

/* (the test sink's driver: only so that a test run rolls on the track instead of standing at the first wall) */
static void sinkDrive(PADSTATE *st)
{
    static double stuck, back, t0;
    float angle, zero, value, scale, v, dt = (float)(s_snkTime - t0);
    int show, i;
    const CARPHYS *c = NULL;
    t0 = s_snkTime;
    for (i = 0; i < FB_SLOTS && !c; i++)
        c = s_fb[i].car;
    st->buttons &= ~(unsigned)PADB_Y;
    if (!c || !raceArrowGet(0, &angle, &zero, &value, &scale, &show))
        return;
    v = sqrtf(c->rb.vel[0] * c->rb.vel[0] + c->rb.vel[2] * c->rb.vel[2]);
    stuck = v > 1.0f ? 0.0 : stuck + dt;
    if (stuck > 1.5 && back <= 0.0)
        back = 1.2;
    if (stuck > 6.0) {
        st->buttons |= PADB_Y;
        stuck = 0.0;
    }
    back -= dt;
    v = angle / 35.0f * (float)s_snkAuto;
    v = v < -1.0f ? -1.0f : v > 1.0f ? 1.0f : v;
    st->lx = back > 0.0 ? v : -v;
    st->rt = back > 0.0 ? 0.0f : 0.85f;
    st->lt = back > 0.0 ? 1.0f : 0.0f;
}

static void sinkInput(PADSTATE *st)
{
    static char script[1024];
    static int read;
    static char *at;
    if (!read) {
        read = 1;
        at = platGetEnv("RCCARSRE_PADSINK_INPUT", script, sizeof(script)) ? script : NULL;
    }
    while (at && *at) {
        char *c = strchr(at, ':'), *end = strchr(at, ';');
        if (!c || atof(at) > s_snkTime)
            break;
        for (c++; *c && c != end;) {
            float v = (float)atof(c + 3);
            if (!strncmp(c, "rt=", 3)) st->rt = v;
            else if (!strncmp(c, "lt=", 3)) st->lt = v;
            else if (!strncmp(c, "lx=", 3)) st->lx = v;
            else if (!strncmp(c, "ly=", 3)) st->ly = v;
            else if (!strncmp(c, "rx=", 3)) st->rx = v;
            else if (!strncmp(c, "ry=", 3)) st->ry = v;
            else if (!strncmp(c, "auto=", 5)) s_snkAuto = atoi(c + 5);
            else if (!strncmp(c, "b=", 2)) st->buttons = (unsigned)strtoul(c + 2, NULL, 16);
            while (*c && c != end && *c != ',')
                c++;
            if (*c == ',')
                c++;
        }
        at = end ? end + 1 : NULL;
    }
    if (s_snkAuto)
        sinkDrive(st);
}

static int gameFront(void)          /* the game's window is in front (or the test sink says so) */
{
    return s_snk.on ? padSinkFront() : platIsForeground();
}

/* the clock of the output's rate limits, ms (the test sink: the game's) */
static DWORD outTicks(void)
{
    return s_snk.on ? (DWORD)(s_snkTime * 1000.0) + 10000u : platTickCount();
}

static void gpsStep(int slot, PADFB *f, const RACECAR *rc);

/* the mods' Lua scripts (src\modern\luamod.c rc.lightBar / rc.triggers), per player 0 / 1: the light bar's colour
 * while set (LightBar=0 still wins), the DualSense trigger effects while the player's car races (AdaptiveTriggers=0
 * still wins) */
static struct {
    int light;
    unsigned char rgb[3];
    int trig;
    unsigned char trigR[11], trigL[11];
} s_script[2];

/* the contacts the game reacts to: the speed from which it is felt and where it is full (km/h; for the level the
 * contact's speed change), the motors, the pulse's length, the pause before the next one of the kind */
static const struct {
    float minKmh, fullKmh, low, high, sec;
    DWORD cooldown;
} s_hitKind[PADHIT_KINDS] = {
    {3.0f, 40.0f, 1.0f, 0.8f, 0.38f, 200},          /* PADHIT_CAR the other racers (0x533b00) */
    {2.0f, 30.0f, 0.7f, 0.8f, 0.24f, 150},          /* PADHIT_STONE stones and props (0x534050) */
    {2.0f, 30.0f, 0.9f, 0.5f, 0.32f, 250},          /* PADHIT_PERSON walkers (0x5344b0) */
    {1.0f, 20.0f, 0.4f, 0.8f, 0.20f, 200},         /* PADHIT_CRAB (0x5347e0) */
    {2.0f, 30.0f, 0.9f, 0.6f, 0.32f, 250},          /* PADHIT_DOG (0x534b40) */
    {1.0f, 20.0f, 0.5f, 0.7f, 0.20f, 200},          /* PADHIT_SPIDER (0x5348e0) */
    {2.0f, 30.0f, 1.0f, 0.5f, 0.34f, 250},          /* PADHIT_GUARD (0x534660) */
    {0.0f, 30.0f, 1.0f, 0.9f, 0.55f, 300},          /* PADHIT_ROADCAR a road car's wheel (0x5349f0 / 0x516710) */
    {3.0f, 30.0f, 1.0f, 0.7f, 0.32f, 150},          /* PADHIT_WALL the level against the body (0x4f08a0) */
    {6.0f, 30.0f, 0.6f, 0.3f, 0.15f, 150},          /* PADHIT_GROUND the level against a wheel (0x4f08a0) */
    {0.0f, 1.0f, 0.4f, 1.0f, 0.18f, 100},           /* PADHIT_BULLET (0x5086d0) */
};

/* the rumble's time in ms: the modern effects' clock (modern.c), which stands while the race is paused, so the
 * pulses wait and go on afterwards (10 s added: the zero "never" stamps lie far enough back at the start) */
static DWORD rumbleMs(void)
{
    return (DWORD)(modernClock() * 1000.0) + 10000u;
}

/* a contact of a car that the game answered: a pulse on its player's pad (player 1's, or in the split screen player
 * 2's) by the impact's speed (kmh < 0: the car's own speed), at most one per kind and cooldown */
static void contact(const CARPHYS *c, int kind, float kmh, int ev)
{
    static const char *const nm[PADHIT_KINDS] = {"car", "object", "person", "crab", "dog", "spider", "guard", "road car", "wall",
                                                 "ground", "bullet"};
    DWORD now = rumbleMs(), quiet;
    float k, km;
    int slot;
    if (!s_on || !s_race || !c || kind < 0 || kind >= PADHIT_KINDS)
        return;
    for (slot = 0; slot < FB_SLOTS && s_fb[slot].car != c; slot++)
        ;
    if (slot >= FB_SLOTS)
        return;
    if (kmh < 0.0f)
        kmh = sqrtf(c->rb.vel[0] * c->rb.vel[0] + c->rb.vel[1] * c->rb.vel[1] + c->rb.vel[2] * c->rb.vel[2]) * 3.6f;
    if (kind == PADHIT_BULLET)
        k = 1.0f;
    else {
        quiet = now - s_fb[slot].touchLast[kind];
        s_fb[slot].touchLast[kind] = now;
        if (kmh < s_hitKind[kind].minKmh) {
            if (quiet > 250 && kind != PADHIT_GROUND)   /* (once, not on every frame of a touch) */
                logLevel(5, "PAD: hit %s at %.1f km/h: not felt (under %.0f km/h)\n", nm[kind], kmh, s_hitKind[kind].minKmh);
            return;
        }
        k = (kmh - s_hitKind[kind].minKmh) / (s_hitKind[kind].fullKmh - s_hitKind[kind].minKmh);
        k = k < 0.25f ? 0.25f : k > 1.0f ? 1.0f : k;
        /* something pushed along, or a wall scraped, answers in every step: the first contact is the hit, what follows
         * without a pause of 120 ms rubs, and so does a light one that bounces back within 0.4 s, unless it is much harder
         * (user, 2026-12-29: a hit, not a buzz) */
        if (kind != PADHIT_GROUND && (quiet < 120 || (k < 0.5f && now - s_fb[slot].hitLast[kind] < 400)) &&
            k < s_fb[slot].hitK[kind] * 1.5f + 0.1f) {
            s_fb[slot].rub = k > s_fb[slot].rub ? k : s_fb[slot].rub;
            return;
        }
        s_fb[slot].hitK[kind] = k;
    }
    if (now - s_fb[slot].hitLast[kind] < s_hitKind[kind].cooldown)
        return;
    s_fb[slot].hitLast[kind] = now;
    if (k > s_fb[slot].pend[kind])      /* (the coils: with its side, once the response has changed the velocity) */
        s_fb[slot].pend[kind] = k;
    s_fb[slot].hitKmh[kind] = kmh;
    if (kind == PADHIT_STONE)
        s_fb[slot].prop = ev;
    s_fb[slot].pendAny = 1;
    km = kind == PADHIT_GROUND ? k : 0.65f + 0.35f * k;   /* (the motors: a light one too is over the ground's) */
    padRumble(slot, s_hitKind[kind].low * km, s_hitKind[kind].high * km, s_hitKind[kind].sec * (0.7f + 0.3f * k));
}

/* (PadSpeaker) how hard a contact of the kind is, 0 .. 1 */
float padHitStrength(int kind, float kmh)
{
    float k;
    if (kind < 0 || kind >= PADHIT_KINDS)
        return 0.0f;
    if (kind == PADHIT_ROADCAR || kind == PADHIT_BULLET)    /* (its wheel throws the car, however slow that was) */
        return 1.0f;
    k = (kmh - s_hitKind[kind].minKmh) / (s_hitKind[kind].fullKmh - s_hitKind[kind].minKmh);
    return k > 0.0f ? k < 1.0f ? k : 1.0f : 0.0f;
}

void padContact(const CARPHYS *c, int kind, float kmh)
{
    if (kind != PADHIT_WALL)            /* (carphys.c tells the walls by the contacts' normals) */
        padSpeakerNote(c, kind, kmh);
    contact(c, kind, kmh, PFXE_STONE);
}

/* a loose object: its hit sound tells what it is made of (the game's own sounds: conus, pepsi, vedro, ball2) */
void padContactProp(const CARPHYS *c, const char *sound, float kmh)
{
    static const struct { const char *has; int ev; } mat[] = {
        {"con", PFXE_CONE}, {"pepsi", PFXE_CAN}, {"cola", PFXE_CAN}, {"vedro", PFXE_CAN}, {"can", PFXE_CAN},
        {"metal", PFXE_CAN}, {"ball", PFXE_BALL}};
    char s[32];
    int i, ev = PFXE_STONE;
    lstrcpynA(s, sound ? sound : "", sizeof(s));
    for (i = 0; s[i]; i++)
        if (s[i] >= 'A' && s[i] <= 'Z')
            s[i] += 32;
    for (i = 0; i < (int)(sizeof(mat) / sizeof(mat[0])) && ev == PFXE_STONE; i++)
        if (strstr(s, mat[i].has))
            ev = mat[i].ev;
    contact(c, PADHIT_STONE, kmh, ev);
}

static const char *ctlKind(const PADCTL *c)
{
    if (c->kind == CTL_SINK)
        return c->hidKind == PADHID_DS4 ? "test sink (DualShock 4)" : c->hidKind == PADHID_DUALSENSE ?
               "test sink (DualSense)" : "test sink (Xbox)";
    if (c->kind == CTL_XINPUT)
        return "XInput";
    if (c->kind == CTL_SDL)
        return c->hidKind == PADHID_DS4 ? "SDL (DualShock 4)" : c->hidKind == PADHID_DUALSENSE ? "SDL (DualSense)"
                                                                                              : "SDL";
    return c->hidKind == PADHID_DS4 ? (c->bt ? "DualShock 4 (Bluetooth)" : "DualShock 4 (USB)")
                                    : (c->bt ? "DualSense (Bluetooth)" : "DualSense (USB)");
}

INPDEV *padDevice(int slot)
{
    return slot >= 0 && slot < PAD_SLOTS ? s_dev[slot] : NULL;
}

/* (the mods' Lua rc.input.pad, luafx.c) a pad's state now; 0 without a pad. kind: 0 XInput, PADHID_* */
int padState(int slot, PADSTATE *out, int *kind)
{
    const PADCTL *c = slot >= 0 && slot < PAD_SLOTS ? s_slot[slot] : NULL;
    memset(out, 0, sizeof(*out));
    out->dpad = -1;
    if (!s_on || !c)
        return 0;
    *out = c->st;
    *kind = c->kind != CTL_XINPUT ? c->hidKind : 0;
    return 1;
}

/* (modern PadSpeaker, padspk.c) the HID device path of a Sony pad in the slot, NULL for none / XInput */
const char *padHidPath(int slot, int *kind, int *bt)
{
    const PADCTL *c = slot >= 0 && slot < PAD_SLOTS ? s_slot[slot] : NULL;
    if (!c || (c->kind != CTL_HID && !(c->kind == CTL_SINK && c->hidKind)))
        return NULL;
    *kind = c->hidKind;
    *bt = c->bt;
    return c->path;
}

int padConnected(int slot)
{
    return slot >= 0 && slot < PAD_SLOTS && s_slot[slot] != NULL;
}

/* the buttons a pad holds now (PADB_*; 0 without a pad) - VR's recentre (src\modern\vr.c) */
unsigned padButtonsHeld(int slot)
{
    return slot >= 0 && slot < PAD_SLOTS && s_slot[slot] ? s_slot[slot]->st.buttons : 0u;
}

/* the right stick of a pad with the pads' dead zone taken radially (the rest of the travel stretched to 0 .. 1, so
 * a diagonal turns smoothly): x positive right, y positive down (PADSTATE's); 0 and both 0 without a pad - PadCamera
 * (src\modern\padcam.c) */
int padRightStick(int slot, float *x, float *y)
{
    float rx, ry, m, k;
    *x = *y = 0.0f;
    if (!s_on || slot < 0 || slot >= PAD_SLOTS || !s_slot[slot])
        return 0;
    rx = s_slot[slot]->st.rx;
    ry = s_slot[slot]->st.ry;
    m = sqrtf(rx * rx + ry * ry);
    if (m <= s_deadZone || m < 1e-6f)
        return 1;
    k = (m - s_deadZone) / (1.0f - s_deadZone);
    k = k > 1.0f ? 1.0f : k;
    *x = rx / m * k;
    *y = ry / m * k;
    return 1;
}

void padSetDeadZone(float dz)
{
    s_deadZone = dz < 0.0f ? 0.0f : dz > 0.9f ? 0.9f : dz;
}

void padRumble(int slot, float low, float high, float seconds)
{
    int i, k = 0;
    DWORD now = rumbleMs();
    PULSE *s_pulse;
    if (slot < 0 || slot >= FB_SLOTS || !s_on || g_modern.rumble <= 0.0f)
        return;
    s_pulse = s_fb[slot].pulse;
    for (i = 0; i < 8; i++) {                       /* a free one, else the one that ends first */
        DWORD left = s_pulse[i].start + s_pulse[i].ms - now;
        if (!s_pulse[i].ms || (int)left <= 0) {
            k = i;
            break;
        }
        if ((int)left < (int)(s_pulse[k].start + s_pulse[k].ms - now))
            k = i;
    }
    s_pulse[k].low = low;
    s_pulse[k].high = high;
    s_pulse[k].start = now;
    s_pulse[k].ms = (DWORD)(seconds * 1000.0f);
}

static PULSE s_count[FB_SLOTS];     /* the countdown's pulse: the cars do not race yet, so the rule below (fedOk) and
                                     * rumbleQuiet would drop it - 3, 2, 1 were never felt on the motors until 2026-12-29 */

/* a menu's pulse on the motors (a pad without coils, PadHaptics=0): in real time, the game's clock stands in the paused race */
static DWORD s_startT;              /* outTicks() when a race came up, 0 after its GO: the coils' stream is kept awake */
static struct { float low, high; DWORD start; int ms, reps, gap; } s_menuPulse[FB_SLOTS];

static int menuPulse(int slot, float *low, float *high)
{
    DWORD t = outTicks() - s_menuPulse[slot].start;
    int every = s_menuPulse[slot].ms + s_menuPulse[slot].gap;
    if (!s_menuPulse[slot].ms || t >= (DWORD)(every * s_menuPulse[slot].reps)) {
        s_menuPulse[slot].ms = 0;
        return 0;
    }
    if ((int)(t % (DWORD)every) >= s_menuPulse[slot].ms)
        return 0;
    *low = s_menuPulse[slot].low;
    *high = s_menuPulse[slot].high;
    return 1;
}

static void rumbleNow(int slot, float *low, float *high)
{
    DWORD now = rumbleMs();
    PADFB *f = &s_fb[slot];
    int i;
    *low = *high = 0.0f;
    if (menuPulse(slot, low, high))
        return;
    if (!gmpIsGMPIdle() && s_race && s_count[slot].ms && now - s_count[slot].start < s_count[slot].ms) {
        float t = (float)(now - s_count[slot].start) / (float)s_count[slot].ms, v = g_modern.rumble / 0.7f;
        float k = t < 0.6f ? 1.0f : 1.0f - (t - 0.6f) * 2.0f;       /* (full, then down to a fifth) */
        *low = s_count[slot].low * k * v > 1.0f ? 1.0f : s_count[slot].low * k * v;
        *high = s_count[slot].high * k * v > 1.0f ? 1.0f : s_count[slot].high * k * v;
        return;
    }
    if (gmpIsGMPIdle() || !f->fedOk)                /* the race paused (or loading), no racing car: the motors stop */
        return;
    if (s_race && padHapticsLive(slotPlayer(slot))) /* (the DualSense's coils do all of it) */
        return;
    if (f->telOk && fabs(modernClock() - f->ambT) >= 0.05) {   /* the ground and the slides: in steps, 20 a second */
        PFXGAIN g = {1.0f, 1.0f, g_modern.hapticsRoad / 0.6f, 1.0f};
        f->ambT = modernClock();
        if (f->tel.rearOnly)
            pfxMotorsSides(&f->tel, &g, &f->ambLow, &f->ambHigh);
        else
            pfxMotors(&f->tel, &g, &f->ambLow, &f->ambHigh);
        if (s_slot[slot] && s_slot[slot]->hidKind == PADHID_DS4)    /* (outSend raises its low levels) */
            f->ambLow *= f->ambLow, f->ambHigh *= f->ambHigh;
        else {
            f->ambLow = (float)(int)(f->ambLow * 25.0f + 0.5f) / 25.0f;
            f->ambHigh = (float)(int)(f->ambHigh * 25.0f + 0.5f) / 25.0f;
        }
    }
    *low = f->ambLow, *high = f->ambHigh;
    for (i = 0; i < 8; i++) {
        PULSE *p = &f->pulse[i];
        float t, k;
        if (!p->ms)
            continue;
        t = (float)(now - p->start) / (float)p->ms;
        if (t >= 1.0f) {
            p->ms = 0;
            continue;
        }
        k = t < 0.35f ? 1.0f : (1.0f - t) / 0.65f;  /* (the motors need a moment to turn: full first, then down) */
        if (p->low * k > *low)
            *low = p->low * k;
        if (p->high * k > *high)
            *high = p->high * k;
    }
    if (now - f->boostTime < 150) {
        if (f->boostLow > *low)
            *low = f->boostLow;
        if (f->boostHigh > *high)
            *high = f->boostHigh;
    }
    if (now - f->waterTime < 150) {                 /* the water's drag, continuous */
        if (f->waterLow > *low)
            *low = f->waterLow;
        if (f->waterHigh > *high)
            *high = f->waterHigh;
    }
    *low *= g_modern.rumble;
    *high *= g_modern.rumble;
    if (*low > 1.0f)
        *low = 1.0f;
    if (*high > 1.0f)
        *high = 1.0f;
}

/* ---- the slots ---- */

static void slotsCompact(void)
{
    int i, k = 0;
    PADCTL *keep[PAD_SLOTS];
    for (i = 0; i < PAD_SLOTS; i++)
        if (s_slot[i])
            keep[k++] = s_slot[i];
    for (i = 0; i < PAD_SLOTS; i++) {
        s_slot[i] = i < k ? keep[i] : NULL;
        s_dev[i]->connected = s_slot[i] != NULL;
        lstrcpynA(s_dev[i]->name, s_slot[i] ? s_slot[i]->name : "Gamepad", sizeof(s_dev[i]->name));
        s_dev[i]->backend = s_slot[i] && s_slot[i]->kind != CTL_XINPUT && s_slot[i]->hidKind ? INPB_HID : INPB_XINPUT;
    }
}

static int slotAdd(PADCTL *c)
{
    int i;
    for (i = 0; i < PAD_SLOTS; i++)
        if (!s_slot[i]) {
            s_slot[i] = c;
            slotsCompact();
            for (i = 0; i < PAD_SLOTS; i++)
                if (s_slot[i] == c)
                    break;
            logMsg("PAD: %s '%s' connected: slot %i (player %i's pad: %s)", ctlKind(c), c->name, i, i + 1,
                   i == 0 ? "yes" : "no");
            return 1;
        }
    logMsg("PAD: %s '%s' connected, but all %i slots are taken", ctlKind(c), c->name, PAD_SLOTS);
    return 0;
}

static void ctlClose(PADCTL *c, const char *why)
{
    int i;
    for (i = 0; i < PAD_SLOTS; i++)
        if (s_slot[i] == c) {
            s_slot[i] = NULL;
            logMsg("PAD: %s '%s' disconnected (%s), slot %i free", ctlKind(c), c->name, why, i);
        }
#ifdef RCRE_PLAT_SDL
    if (c->kind == CTL_SDL && c->gp)
        SDL_CloseGamepad(c->gp);
#else
    if (c->kind == CTL_HID) {
        if (c->h != INVALID_HANDLE_VALUE && c->h) {
            DWORD n;
            CancelIo(c->h);                         /* the pending read / write end before their buffers go */
            if (c->reading)
                GetOverlappedResult(c->h, &c->ovr, &n, TRUE);
            if (c->writing)
                GetOverlappedResult(c->h, &c->ovw, &n, TRUE);
            CloseHandle(c->h);
        }
        if (c->ovr.hEvent)
            CloseHandle(c->ovr.hEvent);
        if (c->ovw.hEvent)
            CloseHandle(c->ovw.hEvent);
    }
#endif
    memset(c, 0, sizeof(*c));
    slotsCompact();
}

static PADCTL *ctlNew(void)
{
    int i;
    for (i = 0; i < MAXCTL; i++)
        if (s_ctl[i].kind == CTL_NONE) {
            memset(&s_ctl[i], 0, sizeof(s_ctl[i]));
            return &s_ctl[i];
        }
    return NULL;
}

#ifdef RCRE_PLAT_SDL
/* ---- SDL_Gamepad (the SDL3 build) ---- */

static float sAxis(SDL_Gamepad *g, SDL_GamepadAxis a)
{
    float f = (float)SDL_GetGamepadAxis(g, a) / 32767.0f;
    return f < -1.0f ? -1.0f : f > 1.0f ? 1.0f : f;
}

static void sdlState(PADCTL *c)
{
    static const struct { SDL_GamepadButton s; unsigned b; } map[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, PADB_A}, {SDL_GAMEPAD_BUTTON_EAST, PADB_B}, {SDL_GAMEPAD_BUTTON_WEST, PADB_X},
        {SDL_GAMEPAD_BUTTON_NORTH, PADB_Y}, {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PADB_LB},
        {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PADB_RB}, {SDL_GAMEPAD_BUTTON_BACK, PADB_BACK},
        {SDL_GAMEPAD_BUTTON_START, PADB_START}, {SDL_GAMEPAD_BUTTON_LEFT_STICK, PADB_LS},
        {SDL_GAMEPAD_BUTTON_RIGHT_STICK, PADB_RS}, {SDL_GAMEPAD_BUTTON_GUIDE, PADB_GUIDE},
        {SDL_GAMEPAD_BUTTON_TOUCHPAD, PADB_PAD}, {SDL_GAMEPAD_BUTTON_MISC1, PADB_MUTE}};
    static const int hat[16] = {-1, 0, 4, -1, 6, 7, 5, -1, 2, 1, 3, -1, -1, -1, -1, -1};   /* up 1 down 2 left 4 right 8 */
    PADSTATE *st = &c->st;
    int i, h;
    memset(st, 0, sizeof(*st));
    st->lx = sAxis(c->gp, SDL_GAMEPAD_AXIS_LEFTX);
    st->ly = sAxis(c->gp, SDL_GAMEPAD_AXIS_LEFTY);  /* (SDL's y is positive down already, as DirectInput's) */
    st->rx = sAxis(c->gp, SDL_GAMEPAD_AXIS_RIGHTX);
    st->ry = sAxis(c->gp, SDL_GAMEPAD_AXIS_RIGHTY);
    st->lt = sAxis(c->gp, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    st->rt = sAxis(c->gp, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    st->lt = st->lt < 0.0f ? 0.0f : st->lt;
    st->rt = st->rt < 0.0f ? 0.0f : st->rt;
    for (i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++)
        if (SDL_GetGamepadButton(c->gp, map[i].s))
            st->buttons |= map[i].b;
    h = (SDL_GetGamepadButton(c->gp, SDL_GAMEPAD_BUTTON_DPAD_UP) ? 1 : 0) |
        (SDL_GetGamepadButton(c->gp, SDL_GAMEPAD_BUTTON_DPAD_DOWN) ? 2 : 0) |
        (SDL_GetGamepadButton(c->gp, SDL_GAMEPAD_BUTTON_DPAD_LEFT) ? 4 : 0) |
        (SDL_GetGamepadButton(c->gp, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) ? 8 : 0);
    st->dpad = hat[h];
}

/* the pads SDL knows: new ones into a slot, gone ones out (SDL_UpdateGamepads: the pump may not have run yet) */
static void sdlPoll(void)
{
    int n = 0, i, k;
    SDL_JoystickID *ids;
    SDL_UpdateGamepads();
    for (k = 0; k < MAXCTL; k++)
        if (s_ctl[k].kind == CTL_SDL && (!s_ctl[k].gp || !SDL_GamepadConnected(s_ctl[k].gp)))
            ctlClose(&s_ctl[k], "SDL: disconnected");
    ids = SDL_GetGamepads(&n);
    for (i = 0; ids && i < n; i++) {
        PADCTL *c = NULL;
        for (k = 0; k < MAXCTL && !c; k++)
            if (s_ctl[k].kind == CTL_SDL && s_ctl[k].id == ids[i])
                c = &s_ctl[k];
        if (!c) {
            SDL_Gamepad *g = SDL_OpenGamepad(ids[i]);
            SDL_GamepadType t;
            if (!g || !(c = ctlNew())) {
                if (g)
                    SDL_CloseGamepad(g);
                continue;
            }
            c->kind = CTL_SDL;
            c->gp = g;
            c->id = ids[i];
            t = SDL_GetGamepadType(g);
            c->hidKind = t == SDL_GAMEPAD_TYPE_PS4 ? PADHID_DS4 : t == SDL_GAMEPAD_TYPE_PS5 ? PADHID_DUALSENSE : 0;
            c->bt = SDL_GetGamepadConnectionState(g) == SDL_JOYSTICK_CONNECTION_WIRELESS;
            lstrcpynA(c->name, SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "Gamepad", sizeof(c->name));
            if (!slotAdd(c)) {
                SDL_CloseGamepad(g);
                memset(c, 0, sizeof(*c));
                continue;
            }
        }
        sdlState(c);
    }
    SDL_free(ids);
}

/* the DualSense's trigger effects through SDL's DS5 effect block */
static void sdlTriggers(PADCTL *c, const unsigned char *r, const unsigned char *l)
{
    unsigned char e[47];
    memset(e, 0, sizeof(e));
    e[0] = 0x04 | 0x08;             /* the right / left trigger effect valid */
    memcpy(e + 10, r, 11);
    memcpy(e + 21, l, 11);
    SDL_SendGamepadEffect(c->gp, e, sizeof(e));
}
#else
/* ---- XInput ---- */

static PADCTL *xFind(DWORD user)
{
    int i;
    for (i = 0; i < MAXCTL; i++)
        if (s_ctl[i].kind == CTL_XINPUT && s_ctl[i].xuser == user)
            return &s_ctl[i];
    return NULL;
}

static float xStick(SHORT v)
{
    float f = (float)v / 32767.0f;
    return f < -1.0f ? -1.0f : f > 1.0f ? 1.0f : f;
}

static void xState(PADCTL *c, const XINPUT_GAMEPAD *g)
{
    static const struct { WORD x; unsigned b; } map[] = {
        {XINPUT_GAMEPAD_A, PADB_A}, {XINPUT_GAMEPAD_B, PADB_B}, {XINPUT_GAMEPAD_X, PADB_X}, {XINPUT_GAMEPAD_Y, PADB_Y},
        {XINPUT_GAMEPAD_LEFT_SHOULDER, PADB_LB}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, PADB_RB},
        {XINPUT_GAMEPAD_BACK, PADB_BACK}, {XINPUT_GAMEPAD_START, PADB_START}, {XINPUT_GAMEPAD_LEFT_THUMB, PADB_LS},
        {XINPUT_GAMEPAD_RIGHT_THUMB, PADB_RS}};
    static const int hat[16] = {-1, 0, 4, -1, 6, 7, 5, -1, 2, 1, 3, -1, -1, -1, -1, -1};   /* up 1 down 2 left 4 right 8 */
    int i;
    PADSTATE *s = &c->st;
    memset(s, 0, sizeof(*s));
    s->lx = xStick(g->sThumbLX);
    s->ly = -xStick(g->sThumbLY);                   /* XInput's up is positive, DirectInput's down */
    s->rx = xStick(g->sThumbRX);
    s->ry = -xStick(g->sThumbRY);
    s->lt = (float)g->bLeftTrigger / 255.0f;
    s->rt = (float)g->bRightTrigger / 255.0f;
    for (i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++)
        if (g->wButtons & map[i].x)
            s->buttons |= map[i].b;
    s->dpad = hat[g->wButtons & 0x0f];
}

static void xPoll(void)
{
    DWORD now = platTickCount(), u;
    int scanFree = now - s_xFree >= 1000;
    if (scanFree)
        s_xFree = now;
    for (u = 0; u < XUSER_MAX_COUNT; u++) {
        PADCTL *c = xFind(u);
        XINPUT_STATE xs;
        if (!c && !scanFree)
            continue;
        memset(&xs, 0, sizeof(xs));
        if (XInputGetState(u, &xs) != ERROR_SUCCESS) {
            if (c)
                ctlClose(c, "XInputGetState");
            continue;
        }
        if (!c) {
            if (!(c = ctlNew()))
                continue;
            c->kind = CTL_XINPUT;
            c->xuser = u;
            wsprintfA(c->name, "Xbox controller (XInput user %u)", (unsigned)u);
            if (!slotAdd(c)) {
                memset(c, 0, sizeof(*c));
                continue;
            }
        }
        xState(c, &xs.Gamepad);
    }
}

/* ---- HID (the Sony pads) ---- */

static PADCTL *hidFind(const char *path)
{
    int i;
    for (i = 0; i < MAXCTL; i++)
        if (s_ctl[i].kind == CTL_HID && !lstrcmpiA(s_ctl[i].path, path))
            return &s_ctl[i];
    return NULL;
}

static void hidStartRead(PADCTL *c)
{
    DWORD n;
    ResetEvent(c->ovr.hEvent);
    if (ReadFile(c->h, c->in, (DWORD)c->inLen, &n, &c->ovr) || GetLastError() == ERROR_IO_PENDING)
        c->reading = 1;
    else
        c->reading = 0;
}

static void hidOpen(const char *path)
{
    HANDLE h;
    HIDD_ATTRIBUTES at;
    PHIDP_PREPARSED_DATA pp = NULL;
    HIDP_CAPS caps;
    PADCTL *c;
    int kind;
    h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                    FILE_FLAG_OVERLAPPED, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return;
    memset(&at, 0, sizeof(at));
    at.Size = sizeof(at);
    if (!HidD_GetAttributes(h, &at) || !(kind = padHidKind(at.VendorID, at.ProductID))) {
        CloseHandle(h);
        return;
    }
    memset(&caps, 0, sizeof(caps));
    if (!HidD_GetPreparsedData(h, &pp) || HidP_GetCaps(pp, &caps) != HIDP_STATUS_SUCCESS || caps.UsagePage != 1 ||
        (caps.Usage != 5 && caps.Usage != 4)) {
        if (pp)
            HidD_FreePreparsedData(pp);
        CloseHandle(h);
        return;
    }
    HidD_FreePreparsedData(pp);
    if (!(c = ctlNew())) {
        CloseHandle(h);
        return;
    }
    c->kind = CTL_HID;
    c->hidKind = kind;
    c->h = h;
    c->inLen = caps.InputReportByteLength > sizeof(c->in) ? (int)sizeof(c->in) : caps.InputReportByteLength;
    c->outLen = caps.OutputReportByteLength > sizeof(c->out) ? (int)sizeof(c->out) : caps.OutputReportByteLength;
    c->bt = caps.InputReportByteLength > 64;        /* DS4 547 / DualSense 78 over Bluetooth, 64 over USB */
    lstrcpynA(c->path, path, sizeof(c->path));
    lstrcpyA(c->name, kind == PADHID_DS4 ? "Wireless Controller (DualShock 4)" : "DualSense Wireless Controller");
    c->ovr.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    c->ovw.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (c->bt) {                                    /* the full reports: the calibration feature report */
        unsigned char f[128];
        int n = caps.FeatureReportByteLength > sizeof(f) ? (int)sizeof(f) : caps.FeatureReportByteLength;
        memset(f, 0, sizeof(f));
        f[0] = kind == PADHID_DS4 ? 0x02 : 0x05;
        if (n > 0)
            HidD_GetFeature(h, f, (ULONG)n);
    }
    logLevel(5, "PAD: HID %04x:%04x %s, reports in %u / out %u bytes: %s\n", at.VendorID, at.ProductID,
             c->bt ? "Bluetooth" : "USB", caps.InputReportByteLength, caps.OutputReportByteLength, path);
    if (!slotAdd(c)) {
        ctlClose(c, "no slot");
        return;
    }
    hidStartRead(c);
}

static void hidScan(void)
{
    GUID g;
    HDEVINFO set;
    SP_DEVICE_INTERFACE_DATA ifd;
    DWORD i;
    s_hidScan = platTickCount();
    HidD_GetHidGuid(&g);
    set = SetupDiGetClassDevsA(&g, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE)
        return;
    for (i = 0;; i++) {
        union {
            SP_DEVICE_INTERFACE_DETAIL_DATA_A d;
            char buf[sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A) + 600];
        } det;
        memset(&ifd, 0, sizeof(ifd));
        ifd.cbSize = sizeof(ifd);
        if (!SetupDiEnumDeviceInterfaces(set, NULL, &g, i, &ifd))
            break;
        memset(&det, 0, sizeof(det));
        det.d.cbSize = sizeof(det.d);
        if (!SetupDiGetDeviceInterfaceDetailA(set, &ifd, &det.d, sizeof(det), NULL, NULL))
            continue;
        /* only the Sony pads (their path carries the vendor id); the rest is left alone */
        if (!strstr(det.d.DevicePath, "054c") && !strstr(det.d.DevicePath, "054C"))
            continue;
        if (!hidFind(det.d.DevicePath))
            hidOpen(det.d.DevicePath);
    }
    SetupDiDestroyDeviceInfoList(set);
}

#endif

#ifndef RCRE_PLAT_SDL
static void hidPoll(PADCTL *c)
{
    int n;
    for (n = 0; n < 32 && c->kind == CTL_HID; n++) {
        DWORD got = 0;
        if (!c->reading) {
            hidStartRead(c);
            if (!c->reading) {
                ctlClose(c, "ReadFile");
                return;
            }
        }
        if (!GetOverlappedResult(c->h, &c->ovr, &got, FALSE)) {
            DWORD e = GetLastError();
            if (e == ERROR_IO_INCOMPLETE)
                return;
            ctlClose(c, "the read failed");
            return;
        }
        c->reading = 0;
        if (got > 0) {
            PADSTATE st;
            int ok = padHidParse(c->hidKind, c->bt, c->in, (int)got, &st);
            if (ok)
                c->st = st;
            if (c->logged < 3 || (c->logged < 6 && ok && (fabsf(st.lx) > 0.5f || st.rt > 0.3f || st.lt > 0.3f))) {
                /* (the log: the first raw reports of a pad, and the first ones with a stick / trigger moved) */
                c->logged++;
                logLevel(5, "PAD: %s input report %u bytes: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x "
                         "%02x -> %s lx %.2f ly %.2f rx %.2f ry %.2f lt %.2f rt %.2f buttons %04x dpad %i\n", ctlKind(c),
                         (unsigned)got, c->in[0], c->in[1], c->in[2], c->in[3], c->in[4], c->in[5], c->in[6], c->in[7],
                         c->in[8], c->in[9], c->in[10], c->in[11], ok ? "parsed" : "not an input report", st.lx, st.ly,
                         st.rx, st.ry, st.lt, st.rt, st.buttons, st.dpad);
            }
        }
    }
}

#endif

/* ---- the output ---- */

/* the local player (0 / 1) whose pad is in the slot, -1 none */
static int s_testOn;                /* (the test aid padTestState, below) */
static PADSTATE s_testSt;

static int slotPlayer(int slot)
{
    return modernPadSlot(0) == slot ? 0 : modernPadSlot(1) == slot ? 1 : -1;
}

/* what a trigger (the race map's key 0x2a the right one, 0x29 the left one) does for the player: his own bindings */
static int trigRole(int player, int slot, int key, int *back)
{
    const INPUTMAP *m = inpRaceMap(player);
    unsigned does = 0;
    int a, i;
    for (a = 1; m && a < 9 && a < m->count; a++)
        for (i = 0; i < 4; i++) {
            const INPBIND *b = &m->act[a].bind[i];
            if (b->count == 1 && b->type == INPDEV_JOYSTICK && b->key[0] == key && (!b->dev || b->dev == s_dev[slot]))
                does |= 1u << a;
        }
    if (does & 1u << CTRL_BACK)
        *back = 1;
    if (does & 1u << CTRL_FORW)
        return does & 1u << CTRL_BOOST ? PFXT_THROTTLEBOOST : PFXT_THROTTLE;
    return does & (1u << CTRL_BACK | 1u << CTRL_BRAKE) ? PFXT_BRAKE : does & 1u << CTRL_BOOST ? PFXT_BOOST :
           does & 1u << CTRL_JUMP ? PFXT_JUMP : PFXT_NONE;
}

/* the front wheels are felt on this pad's gas trigger (and then no longer in the coils / motors): a DualSense with
 * AdaptiveTriggers and a TriggerStrength, the gas on one of its triggers, no script holding them */
static int frontOnTriggers(int slot)
{
    const PADCTL *c = s_slot[slot];
    int pl = slotPlayer(slot), back = 0, r, l;
    if (pl < 0)
        return 0;
    r = trigRole(pl, slot, 0x2a, &back), l = trigRole(pl, slot, 0x29, &back);
    return (r == PFXT_THROTTLE || r == PFXT_THROTTLEBOOST || l == PFXT_THROTTLE || l == PFXT_THROTTLEBOOST) &&
           c && c->hidKind == PADHID_DUALSENSE && g_modern.adaptiveTriggers && g_modern.triggerStrength > 0.0f &&
           !s_script[pl].trig;
}

/* The trigger effects by the car's state. Each change is a report beside the haptics' 94 a second, so: a change waits
 * 0.1 s after the last one and takes from a budget of TRIG_RATE a second (TRIG_BURST in a row). A bump's start may go
 * after 40 ms, but leaves one in the budget for its end; only a vibration's end always goes, after 40 ms. */
#define TRIG_RATE 4.0f
#define TRIG_BURST 3.0f
static void trigStep(int slot, PADFB *f, int player)
{
    PFXTRIG t;
    unsigned char r[11], l[11];
    const PADCTL *c = s_slot[slot];
    const CARPHYS *car = f->car;
    int back = 0, urgent;
    double now = modernClock();
    if (!f->telOk || !car || player < 0) {
        padTrigOff(f->trigR);
        padTrigOff(f->trigL);
        return;
    }
    if (f->trigR[0] && fabs(now - f->trigT) < 0.04)
        return;
    memset(&t, 0, sizeof(t));
    pfxWheelsBoth(&f->fw[0], &f->fw[1], &t.level, &t.hz);
    t.role[0] = trigRole(player, slot, 0x2a, &back);
    t.role[1] = trigRole(player, slot, 0x29, &back);
    t.pull[0] = s_testOn && slot == 0 ? s_testSt.rt : c ? c->st.rt : 0.0f;
    t.pull[1] = s_testOn && slot == 0 ? s_testSt.lt : c ? c->st.lt : 0.0f;
    t.strength = g_modern.triggerStrength / 0.6f;
    t.air = f->airT > 0.12f;
    t.reverse = back && car->gear < 0;
    t.speed = f->tel.speed;
    back = f->spinMax > 0.75f ? 2 : f->spinMax > 0.25f ? 1 : 0;     /* (up at once, down after 0.3 s: no flicker) */
    if (back >= f->slipState || now >= f->slipUntil || now < f->slipUntil - 1.0) {
        f->slipState = back;
        f->slipUntil = now + 0.3;
    }
    t.spin = f->slipState == 2 ? 1.0f : f->slipState ? 0.5f : 0.0f;
    t.lock = f->tel.side[0].lock > f->tel.side[1].lock ? f->tel.side[0].lock : f->tel.side[1].lock;
    f->spinMax = 0.0f;                              /* (the highest since the last look) */
    t.surf = f->tel.side[0].contact > 0.0f ? f->tel.side[0].surf : f->tel.side[1].surf;
    if (fabsf(f->load - f->loadUsed) > 0.65f)
        f->loadUsed = floorf(f->load * 2.0f + 0.5f) * 0.5f;
    t.load = f->loadUsed;
    t.boostFiring = car->boost.firing;
    t.boostReady = !car->boost.lock && car->boost.level > 1.0f;
    pfxTriggers(&t, r, l);
    if (memcmp(r, f->trigR, 11) || memcmp(l, f->trigL, 11)) {
        urgent = (f->trigR[0] == 0x26 && r[0] != 0x26) || (f->trigL[0] == 0x26 && l[0] != 0x26) ? 2 :
                 f->fw[0].kickT > 0.0f || f->fw[1].kickT > 0.0f;
        f->tok += (float)(now - f->tokT) * TRIG_RATE;
        f->tok = f->tok >= 0.0f && f->tok < TRIG_BURST ? f->tok : TRIG_BURST;
        f->tokT = now;
        if (f->trigR[0] && urgent < 2 && (f->tok < 1.0f + (float)urgent || (!urgent && fabs(now - f->trigT) < 0.1)))
            return;
        f->tok = f->tok > 1.0f ? f->tok - 1.0f : 0.0f;
        memcpy(f->trigR, r, 11);
        memcpy(f->trigL, l, 11);
        f->trigT = now;
    }
}

static void outWanted(int slot, PADOUT *o)
{
    static const unsigned char place[4][3] = {{0, 255, 0}, {255, 200, 0}, {255, 90, 0}, {255, 0, 0}};
    int pl = slotPlayer(slot), front;
    memset(o, 0, sizeof(*o));
    if (g_modern.padSpeaker && s_slot[slot] && s_slot[slot]->hidKind == PADHID_DUALSENSE && !s_slot[slot]->bt)
        o->speaker = 1;
    if (slot < FB_SLOTS)                            /* (player 1's pad; in the split screen player 2's too) */
        rumbleNow(slot, &o->low, &o->high);
    front = gameFront();
    if (!front)                                     /* (the game in the background: no rumble, the triggers free; the
                                                     * light bar stays while it runs) */
        o->low = o->high = 0.0f;
    if (g_modern.lightBar) {
        o->light = 1;
        if (pl >= 0 && s_script[pl].light) {        /* (a mod's Lua rc.lightBar wins while it is set) */
            o->r = s_script[pl].rgb[0], o->g = s_script[pl].rgb[1], o->b = s_script[pl].rgb[2];
        } else if (pl >= 0 && g_modern.lightBar == LIGHTBAR_GPS && slot < FB_SLOTS &&
                   (s_race || (s_pausedRace && s_fb[slot].car && gmRaceScreen())) &&
                   (s_fb[slot].fedOk || gmpIsGMPIdle() || s_pausedRace || outTicks() - s_resumeTick < 300) && s_fb[slot].gpsOk) {
            /* LightBar=gps: the arrow's colour while the car races, kept while the race is paused */
            o->r = s_fb[slot].gpsLed[0], o->g = s_fb[slot].gpsLed[1], o->b = s_fb[slot].gpsLed[2];
        } else if (pl >= 0 && s_race && slot < FB_SLOTS && s_fb[slot].place >= 0) {
            int p = s_fb[slot].place > 3 ? 3 : s_fb[slot].place;
            o->r = place[p][0], o->g = place[p][1], o->b = place[p][2];
        } else                                      /* the menus (and a race before its first place): yellow like
                                                     * the menus' yellow / orange background (the user's wish
                                                     * 2026-11-15; it was blue 0 0 96). 255 170 0: the LEDs' green
                                                     * is the brighter, so less green than the picture's yellow */
            o->r = 255, o->g = 170, o->b = 0;
    }
    o->playerLeds = slot == 0 ? 0x04 : slot == 1 ? 0x0a : slot == 2 ? 0x15 : 0x1b;
    o->triggers = 1;
    if (!g_modern.adaptiveTriggers || !s_race || !front || slot >= FB_SLOTS || !s_fb[slot].fedOk || gmpIsGMPIdle()) {
        padTrigOff(o->trigR);
        padTrigOff(o->trigL);
    } else if (pl >= 0 && s_script[pl].trig) {
        memcpy(o->trigR, s_script[pl].trigR, 11);  /* (a mod's Lua rc.triggers while it is set) */
        memcpy(o->trigL, s_script[pl].trigL, 11);
    } else {
        trigStep(slot, &s_fb[slot], pl);            /* (by the car's state and the player's bindings) */
        memcpy(o->trigR, s_fb[slot].trigR, 11);
        memcpy(o->trigL, s_fb[slot].trigL, 11);
    }
}

static int outSame(const PADOUT *a, const PADOUT *b)
{
    return fabsf(a->low - b->low) < 0.02f && fabsf(a->high - b->high) < 0.02f && a->r == b->r && a->g == b->g &&
           a->b == b->b && a->light == b->light && !memcmp(a->trigR, b->trigR, 11) && !memcmp(a->trigL, b->trigL, 11) &&
           a->playerLeds == b->playerLeds && a->speaker == b->speaker;
}

static void outSend(PADCTL *c, int slot)
{
    PADOUT o;
    DWORD now = outTicks();
    if (s_final)                                    /* (the pads were handed back: padResetAll) */
        return;
    outWanted(slot, &o);
    if (s_race && slotPlayer(slot) >= 0) {          /* (the log, once a second: what the motors get, after every setting) */
        static struct { double l, h; int n; DWORD t; } m[PAD_SLOTS];
        m[slot].l += o.low, m[slot].h += o.high, m[slot].n++;
        if (now - m[slot].t >= 1000) {
            if (m[slot].l + m[slot].h > 0.0 && m[slot].t)
                logLevel(5, "PAD: slot %i motors, the last second's mean: heavy / left %.2f light / right %.2f\n", slot,
                         m[slot].l / m[slot].n, m[slot].h / m[slot].n);
            m[slot].l = m[slot].h = 0.0, m[slot].n = 0, m[slot].t = now ? now : 1;
        }
    }
    if (c->sentOk && outSame(&o, &c->sent) && now - c->lastWrite < 2000)
        return;
    if (c->kind == CTL_SINK) {      /* (the test sink: the same rate limits, a line instead of a report) */
        int i;
        unsigned char rep[78];
        if (now - c->lastWrite < 10 && c->sentOk)
            return;
        o.first = !c->sentOk;
        o.noVib = c->hidKind == PADHID_DUALSENSE && g_modern.padHaptics && c->sentOk && o.low < 0.004f &&
                  o.high < 0.004f && c->sent.low < 0.004f && c->sent.high < 0.004f;
        if (!s_snk.out) {
            char path[MAX_PATH + 16];
            snprintf(path, sizeof(path), "%s/output.csv", s_snk.dir);
            if ((s_snk.out = fopen(path, "w")) != NULL)
                fprintf(s_snk.out, "t,low,high,r,g,b,leds,trigR,trigL,flags0,report\n");
        }
        if (s_snk.out) {
            int len = c->hidKind ? padHidOutput(c->hidKind, c->bt, &o, c->seq++, rep, sizeof(rep)) : 0;
            fprintf(s_snk.out, "%.4f,%.3f,%.3f,%u,%u,%u,%i,", s_snkTime, o.low, o.high, o.r, o.g, o.b, o.playerLeds);
            for (i = 0; i < 11; i++)
                fprintf(s_snk.out, "%02x", o.trigR[i]);
            fputc(',', s_snk.out);
            for (i = 0; i < 11; i++)
                fprintf(s_snk.out, "%02x", o.trigL[i]);
            fprintf(s_snk.out, ",%02x,%i\n", len ? rep[c->bt ? 3 : 1] : 0, len);
        }
        c->sent = o;
        c->sentOk = 1;
        c->lastWrite = now;
        return;
    }
#ifdef RCRE_PLAT_SDL
    if (c->kind == CTL_SDL) {       /* (the rumble lasts 2.5 s unless renewed: sent again at least every 2 s) */
        if (now - c->lastWrite < 10 && c->sentOk)
            return;
        SDL_RumbleGamepad(c->gp, (Uint16)(o.low * 65535.0f), (Uint16)(o.high * 65535.0f), 2500);
        if (o.light)
            SDL_SetGamepadLED(c->gp, o.r, o.g, o.b);
        if (!c->sentOk)
            SDL_SetGamepadPlayerIndex(c->gp, slot);
        if (c->hidKind == PADHID_DUALSENSE && o.triggers &&
            (!c->sentOk || memcmp(o.trigR, c->sent.trigR, 11) || memcmp(o.trigL, c->sent.trigL, 11)))
            sdlTriggers(c, o.trigR, o.trigL);
        if (o.light && (!c->sentOk || abs(o.r - c->sent.r) + abs(o.g - c->sent.g) + abs(o.b - c->sent.b) >= 48))
            logLevel(5, "PAD: slot %i light bar %u %u %u sent (%s)\n", slot, o.r, o.g, o.b, ctlKind(c));
        c->sent = o;
        c->sentOk = 1;
        c->lastWrite = now;
        return;
    }
#endif
    if (c->kind == CTL_XINPUT) {
#ifndef RCRE_PLAT_SDL
        XINPUT_VIBRATION v;
        v.wLeftMotorSpeed = (WORD)(o.low * 65535.0f);
        v.wRightMotorSpeed = (WORD)(o.high * 65535.0f);
        XInputSetState(c->xuser, &v);
#endif
    } else {
#ifndef RCRE_PLAT_SDL
        int len;
        DWORD n;
        if (c->writing) {
            if (!GetOverlappedResult(c->h, &c->ovw, &n, FALSE) && GetLastError() == ERROR_IO_INCOMPLETE)
                return;
            c->writing = 0;
        }
        if (now - c->lastWrite < (c->bt && c->hidKind == PADHID_DUALSENSE && g_modern.padHaptics ? 20u : 10u) && c->sentOk)
            return;                                 /* at most a report per 10 ms (20 beside the haptics' reports) */
        o.first = !c->sentOk;
        /* PadHaptics (padspk.c): with the motors at 0 now and in the last report, the DualSense's vibration flags are
         * left out, so the rumble emulation does not hold the voice coils and the haptics report 0x32 reaches them
         * (the report that brings the motors to 0 still carries the flags) */
        o.noVib = c->hidKind == PADHID_DUALSENSE && g_modern.padHaptics && c->sentOk && o.low < 0.004f &&
                  o.high < 0.004f && c->sent.low < 0.004f && c->sent.high < 0.004f;
        {   /* the DualShock 4's motors (user report 2026-11-15: its rumble felt weak next to an Xbox pad for the same
             * events): they barely turn at low duty, so the level goes through 0.2 + 0.8 sqrt(v) (0 stays 0, 1 stays
             * 1, a quarter becomes 0.6); the game's values (c->sent) stay linear */
            PADOUT hw = o;
            if (c->hidKind == PADHID_DS4) {
                hw.low = o.low > 0.004f ? 0.2f + 0.8f * sqrtf(o.low > 1.0f ? 1.0f : o.low) : 0.0f;
                hw.high = o.high > 0.004f ? 0.2f + 0.8f * sqrtf(o.high > 1.0f ? 1.0f : o.high) : 0.0f;
            }
            len = c->outLen > 0 ? padHidOutput(c->hidKind, c->bt, &hw, c->seq++, c->out, c->outLen) : 0;
        }
        if (len <= 0)
            return;
        ResetEvent(c->ovw.hEvent);
        if (WriteFile(c->h, c->out, (DWORD)len, &n, &c->ovw))
            c->writing = 0;
        else if (GetLastError() == ERROR_IO_PENDING)
            c->writing = 1;
        else
            return;
        if (o.light && (!c->sentOk || abs(o.r - c->sent.r) + abs(o.g - c->sent.g) + abs(o.b - c->sent.b) >= 48 ||
                        !c->sent.light))  /* (the log: the light bar's colour sent, on bigger changes) */
            logLevel(5, "PAD: slot %i light bar %u %u %u sent (%s report 0x%02x, %i bytes)\n", slot, o.r, o.g, o.b,
                     ctlKind(c), c->out[0], len);
        if (fabsf(o.low - c->motorLog[0]) >= 0.25f || fabsf(o.high - c->motorLog[1]) >= 0.25f ||
            ((o.low < 0.004f && o.high < 0.004f) != (c->motorLog[0] < 0.004f && c->motorLog[1] < 0.004f))) {
            /* (the log: the motor bytes sent, on bigger changes) */
            int hi = c->hidKind == PADHID_DS4 ? (c->bt ? 6 : 4) : (c->bt ? 3 : 1) + 2;
            c->motorLog[0] = o.low, c->motorLog[1] = o.high;
            logLevel(5, "PAD: slot %i motors heavy %.2f light %.2f -> bytes %u / %u (%s report 0x%02x)\n", slot,
                     o.low, o.high, c->out[hi + 1], c->out[hi], ctlKind(c), c->out[0]);
        }
#endif
    }
    c->sent = o;
    c->sentOk = 1;
    c->lastWrite = now;
}

/* ---- the module ---- */

void padInit(void)
{
    int i;
    char name[32];
    if (s_on)
        return;
    if (!s_csOk) {
        s_cs = platMutexCreate();
        s_csOk = 1;
    }
    s_final = 0;
    for (i = 0; i < PAD_SLOTS; i++) {
        wsprintfA(name, "Gamepad %i", i + 1);
        s_dev[i] = inpDevAdd(INPDEV_JOYSTICK, INPB_XINPUT, name);
        if (!s_dev[i]) {
            logErr("PAD: no device slot for the gamepads");
            return;
        }
        s_dev[i]->slot = i;
    }
    s_on = 1;
    if (padSinkOn()) {
        PADCTL *c = ctlNew();
        c->kind = CTL_SINK;
        c->hidKind = s_snk.hid;
        c->bt = s_snk.bt;
        c->st.dpad = -1;
        lstrcpyA(c->path, "test sink");
        lstrcpyA(c->name, "Test sink");
        slotAdd(c);
        logMsg("PAD: test aid RCCARSRE_PADSINK: no real pad is opened; what the made-up one (%s%s) gets goes to %s", ctlKind(c),
               s_snk.hid ? s_snk.bt ? ", Bluetooth" : ", USB" : "", s_snk.dir);
    } else {
#ifdef RCRE_PLAT_SDL
    if (!SDL_WasInit(SDL_INIT_GAMEPAD) && !SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        logErr("PAD: SDL's gamepads can't start: %s", SDL_GetError());
    sdlPoll();
#else
    s_xFree = platTickCount() - 1000;
    xPoll();
    hidScan();
#endif
    }
    {   /* test aid (rebuild only, default off): RCCARSRE_PADREPORT="<ds4|ds>:<usb|bt>:<hex bytes>" - a recorded input
         * report through the parser, the result logged */
        char v[600], *p;
        if (platGetEnv("RCCARSRE_PADREPORT", v, sizeof(v)) && (p = strchr(v, ':')) && strchr(p + 1, ':')) {
            unsigned char r[256];
            PADSTATE st;
            int kind = !_strnicmp(v, "ds4", 3) ? PADHID_DS4 : PADHID_DUALSENSE, bt = !_strnicmp(p + 1, "bt", 2), n = 0;
            for (p = strchr(p + 1, ':') + 1; *p && n < 256;) {
                unsigned x;
                while (*p == ' ')
                    p++;
                if (sscanf(p, "%2x", &x) != 1)
                    break;
                r[n++] = (unsigned char)x;
                p += 2;
            }
            while (n < 78)
                r[n++] = 0;
            logMsg("PAD: test aid RCCARSRE_PADREPORT (%s %s): %s lx %.2f ly %.2f rx %.2f ry %.2f lt %.2f rt %.2f "
                   "buttons %04x dpad %i", kind == PADHID_DS4 ? "DualShock 4" : "DualSense", bt ? "Bluetooth" : "USB",
                   padHidParse(kind, bt, r, bt ? 78 : 64, &st) ? "parsed" : "not an input report", st.lx, st.ly, st.rx,
                   st.ry, st.lt, st.rt, st.buttons, st.dpad);
        }
    }
#ifdef RCRE_PLAT_SDL
    logMsg("PAD: gamepads on (SDL_Gamepad, SDL %d.%d.%d): %i connected", SDL_VERSIONNUM_MAJOR(SDL_GetVersion()),
           SDL_VERSIONNUM_MINOR(SDL_GetVersion()), SDL_VERSIONNUM_MICRO(SDL_GetVersion()), padConnected(0) +
           padConnected(1) + padConnected(2) + padConnected(3));
#else
    logMsg("PAD: gamepads on (XInput 1.4, DualShock 4 / DualSense HID): %i connected", padConnected(0) +
           padConnected(1) + padConnected(2) + padConnected(3));
#endif
}

#ifndef RCRE_PLAT_SDL
/* a HID write that is finished when it returns: a pending write waited for (50 ms), then this one (50 ms); 1 when
 * the pad took it */
static int hidWriteSync(PADCTL *c, int len)
{
    DWORD n = 0;
    if (c->writing) {
        WaitForSingleObject(c->ovw.hEvent, 50);
        if (!GetOverlappedResult(c->h, &c->ovw, &n, FALSE) && GetLastError() == ERROR_IO_INCOMPLETE) {
            CancelIo(c->h);
            GetOverlappedResult(c->h, &c->ovw, &n, TRUE);
        }
        c->writing = 0;
    }
    ResetEvent(c->ovw.hEvent);
    if (!WriteFile(c->h, c->out, (DWORD)len, &n, &c->ovw)) {
        if (GetLastError() != ERROR_IO_PENDING)
            return 0;
        if (WaitForSingleObject(c->ovw.hEvent, 50) != WAIT_OBJECT_0) {
            CancelIo(c->h);
            GetOverlappedResult(c->h, &c->ovw, &n, TRUE);
            return 0;
        }
        if (!GetOverlappedResult(c->h, &c->ovw, &n, FALSE))
            return 0;
    }
    return 1;
}
#endif

/* every connected pad handed back (user report 2026-11-15: after the quit the triggers stayed stiff and the light
 * bar kept the game's colour - the old padTerm sent its last state through outSend, which skipped the report while
 * the previous overlapped write was still pending): the Sony pads get padHidResetOutput's report written and waited
 * for, the XInput pads motors 0. From then on (s_final) the frames send nothing more. Called by padTerm, the
 * window's close (gmwin.c), the crash filter (gminit.c) and the -dev console's close (devmode.c); a second call
 * sends the reset again, harmless. */
void padResetAll(const char *why)
{
    int i;
    if (!s_on || !s_csOk)
        return;
    platMutexLock(s_cs);
    s_final = 1;
    padHapticsSilence();                            /* (PadHaptics: the queued coil sound dropped, silence follows) */
    for (i = 0; i < MAXCTL; i++) {
        PADCTL *c = &s_ctl[i];
        int slot, len, ok;
        for (slot = 0; slot < PAD_SLOTS && s_slot[slot] != c; slot++)
            ;
#ifdef RCRE_PLAT_SDL
        if (c->kind == CTL_SDL && c->gp) {          /* (motors 0, the default light bar, the triggers free) */
            static const unsigned char off[11] = {0x05};
            SDL_RumbleGamepad(c->gp, 0, 0, 0);
            if (c->hidKind == PADHID_DS4)
                SDL_SetGamepadLED(c->gp, 0, 0, 64);
            else if (c->hidKind == PADHID_DUALSENSE) {
                SDL_SetGamepadLED(c->gp, 0, 0, 128);
                sdlTriggers(c, off, off);
            }
            logMsg("PAD: slot %i reset sent (%s; %s)", slot, ctlKind(c), why);
        }
        (void)len, (void)ok;
#else
        if (c->kind == CTL_SINK) {
            if (s_snk.out) {
                fprintf(s_snk.out, "%.4f,0,0,0,0,0,0,reset,reset,00,0\n", s_snkTime);
                fflush(s_snk.out);
            }
            logMsg("PAD: slot %i reset sent (%s; %s)", slot, ctlKind(c), why);
        } else if (c->kind == CTL_XINPUT) {
            XINPUT_VIBRATION v;
            v.wLeftMotorSpeed = v.wRightMotorSpeed = 0;
            XInputSetState(c->xuser, &v);
            logMsg("PAD: slot %i reset sent (XInput motors 0; %s)", slot, why);
        } else if (c->kind == CTL_HID && c->h && c->h != INVALID_HANDLE_VALUE && c->outLen > 0) {
            len = padHidResetOutput(c->hidKind, c->bt, c->seq++, c->out, c->outLen);
            if (len <= 0)
                continue;
            if (c->sentOk && c->sent.speaker)
                c->out[1] |= 0x80;                  /* (PadSpeaker: the audio's path back to its default, 0) */
            ok = hidWriteSync(c, len);
            logMsg("PAD: slot %i reset sent (report 0x%02x, %i bytes, %s%s; %s): %02x %02x %02x %02x %02x %02x %02x %02x "
                   "%02x %02x %02x %02x .. light bar %u %u %u", slot, c->out[0], len, ctlKind(c),
                   ok ? "" : ", the write failed", why, c->out[0], c->out[1], c->out[2], c->out[3], c->out[4],
                   c->out[5], c->out[6], c->out[7], c->out[8], c->out[9], c->out[10], c->out[11],
                   c->hidKind == PADHID_DS4 ? c->out[c->bt ? 8 : 6] : c->out[(c->bt ? 3 : 1) + 44],
                   c->hidKind == PADHID_DS4 ? c->out[c->bt ? 9 : 7] : c->out[(c->bt ? 3 : 1) + 45],
                   c->hidKind == PADHID_DS4 ? c->out[c->bt ? 10 : 8] : c->out[(c->bt ? 3 : 1) + 46]);
        }
#endif
    }
    platMutexUnlock(s_cs);
}

void padTerm(void)
{
    int i;
    if (!s_on)
        return;
    s_race = 0;
    for (i = 0; i < FB_SLOTS; i++) {
        memset(s_fb[i].pulse, 0, sizeof(s_fb[i].pulse));
        s_fb[i].boostTime = 0;
        s_fb[i].waterTime = 0;
    }
    padResetAll("the game ends");                   /* the motors off, the triggers free, the default light bar */
    padSpeakerTerm();                               /* (PadSpeaker: the endpoints' streams closed) */
    platMutexLock(s_cs);
    for (i = 0; i < MAXCTL; i++)
        if (s_ctl[i].kind != CTL_NONE)
            ctlClose(&s_ctl[i], "the game ends");
    s_on = 0;
    platMutexUnlock(s_cs);
}

void padRescan(void)
{
    s_rescan = 1;
}

/* every rumble source of a player's pad dropped (the pulses, the booster's and the water's continuous parts) */
static void rumbleQuiet(int slot)
{
    memset(s_fb[slot].pulse, 0, sizeof(s_fb[slot].pulse));
    s_fb[slot].boostTime = 0;
    s_fb[slot].waterTime = 0;
}

void padSetMode(int race)
{
    int i, resume = race && s_pausedRace && gmRaceScreen() != NULL;
    if (!s_on)
        return;
    if (resume)
        s_resumeTick = outTicks();
    else
        s_kindOk = 0;                               /* (the mods may have changed) */
    if (race && !s_race && !resume)
        s_startT = outTicks();
    s_race = race;
    s_pausedRace = !race && gmRaceScreen() != NULL;
    for (i = 0; i < FB_SLOTS; i++) {
        if (s_pausedRace && s_fb[i].car) {          /* (the pause menu: the light bar keeps the race's colour) */
            s_fb[i].fedOk = 0;
            s_fb[i].telOk = 0;
            rumbleQuiet(i);
            continue;
        }
        if (!resume) {                              /* (back from the pause menu: the light bar goes on) */
            s_fb[i].place = -1;
            s_fb[i].gpsOk = 0;
        }
        s_fb[i].fedOk = 0;
        s_fb[i].telOk = 0;
        s_fb[i].pendAny = 0;
        s_fb[i].last = NULL;
        if (!race)
            rumbleQuiet(i);
    }
}

/* ---- the intro videos skipped with a pad (user report 2026-11-15: only the keyboard skipped them) ----
 * The original skips the playing part on Esc (0x4a3000: one part per key press, states 2 .. 3); a pad's A / Cross,
 * B / Circle or Start / Options does the same, on the press's edge (a held button skips one part), only while this
 * game is in front (its main window or the full-screen video's window). The button stays hidden from the input layer
 * until it is let go (s_swallow), so the main menu does not take the same press.
 * Test aid (rebuild only, default off): RCCARSRE_PADFAKE="<s>:<A|B|START|->[,...]" sets slot 0's buttons at <s>
 * seconds after the pads started ("-" none; "<s>:quit" closes the window), at the gamepad layer (no OS input); the
 * focus rule is not applied to it. */
static unsigned s_skipPrev[PAD_SLOTS];
static int s_skipInit;
static struct { double t; unsigned buttons; int quit; } s_fake[16];
static int s_nFake = -1;
static double s_fakeT0;

static double nowSecPad(void)
{
    return (double)platCounter() / (double)platCounterFreq();   /* (QueryPerformanceCounter) */
}

/* the test aid's buttons now: 1 when it is set (mask in *b) */
static int fakeButtons(unsigned *b)
{
    double t;
    int i, have = 0;
    if (s_nFake < 0) {
        char v[256], *p;
        s_nFake = 0;
        if (!platGetEnv("RCCARSRE_PADFAKE", v, sizeof(v)) || !v[0])
            return 0;
        for (p = strtok(v, ","); p && s_nFake < 16; p = strtok(NULL, ",")) {
            char *c = strchr(p, ':');
            if (!c)
                continue;
            s_fake[s_nFake].t = atof(p);
            s_fake[s_nFake].quit = !_stricmp(c + 1, "quit");
            s_fake[s_nFake].buttons = !_stricmp(c + 1, "A") ? PADB_A : !_stricmp(c + 1, "B") ? PADB_B :
                                      !_stricmp(c + 1, "START") ? PADB_START : 0;
            s_nFake++;
        }
        s_fakeT0 = nowSecPad();
        logMsg("PAD: test aid RCCARSRE_PADFAKE: %i step(s)", s_nFake);
    }
    if (!s_nFake)
        return 0;
    t = nowSecPad() - s_fakeT0;
    *b = 0;
    for (i = 0; i < s_nFake; i++)
        if (s_fake[i].t <= t) {
            have = 1;
            if (s_fake[i].quit) {
                s_fake[i].quit = 0;
                logMsg("PAD: test aid RCCARSRE_PADFAKE: quit at %.1f s", t);
                platPostClose();            /* (PostMessageA(g_hWnd, WM_CLOSE)) */
            }
            *b = s_fake[i].buttons;
        }
    return have;
}

/* this process owns the foreground window (the main window, or DirectShow's full-screen video window) */
static int gameInFront(void)
{
    return platAppInForeground();   /* (GetForegroundWindow's process is ours, plat_win32.c) */
}

/* intro.c (while a part plays): 1 when a pad's skip button was just pressed */
int padIntroSkip(void)
{
    static const unsigned skipMask = PADB_A | PADB_B | PADB_START;
    unsigned b, fb = 0;
    int i, hit = 0, fake;
    if (!s_on)
        return 0;
#ifdef RCRE_PLAT_SDL
    if (!s_snk.on)
        sdlPoll();                                  /* (the pads read here too: the intro may run before the input
                                                     * layer's frames) */
#else
    if (!s_snk.on)
        xPoll();                                    /* (the pads read here too: the intro may run before the input
                                                     * layer's frames) */
    for (i = 0; i < MAXCTL; i++)
        if (s_ctl[i].kind == CTL_HID)
            hidPoll(&s_ctl[i]);
#endif
    fake = fakeButtons(&fb);
    for (i = 0; i < PAD_SLOTS; i++) {
        b = fake && i == 0 ? fb : s_slot[i] ? s_slot[i]->st.buttons : 0u;
        if (s_skipInit && (b & ~s_skipPrev[i] & skipMask) && (fake && i == 0 ? 1 : gameInFront())) {
            hit = 1;
            s_swallow[i] |= b & skipMask;
            logMsg("PAD: slot %i: %s pressed: the intro part is skipped%s", i, b & PADB_A ? "A / Cross" :
                   b & PADB_B ? "B / Circle" : "Start / Options", fake && i == 0 ? " (test aid)" : "");
        }
        s_skipPrev[i] = b;
    }
    s_skipInit = 1;
    return hit;
}

/* outside the split screen: the pad used last (a button pressed, a stick or trigger moved well past its rest) is
 * player 1's pad for the feedback (rumble, light bar, triggers, PadSpeaker / PadHaptics); while it is not
 * connected, the first connected slot (user report 2026-11-15: a DualShock 4 in slot 1 next to a DualSense in
 * slot 0 never got the race's light bar). Every pad steers player 1 anyway (gminput.c). */
static int s_active = -1;

int padActiveSlot(void)
{
    int i;
    if (s_active >= 0 && s_active < PAD_SLOTS && s_slot[s_active])
        return s_active;
    for (i = 0; i < PAD_SLOTS; i++)
        if (s_slot[i])
            return i;
    return 0;
}

static void activeTrack(void)
{
    static unsigned prevButtons[PAD_SLOTS];
    int i;
    for (i = 0; i < PAD_SLOTS; i++) {
        const PADSTATE *s;
        int used;
        if (!s_slot[i]) {
            prevButtons[i] = 0;
            continue;
        }
        s = &s_slot[i]->st;
        used = (s->buttons & ~prevButtons[i]) != 0 || fabsf(s->lx) > 0.5f || fabsf(s->ly) > 0.5f ||
               fabsf(s->rx) > 0.5f || fabsf(s->ry) > 0.5f || s->lt > 0.3f || s->rt > 0.3f || s->dpad >= 0;
        prevButtons[i] = s->buttons;
        if (used && s_active != i) {
            s_active = i;
            logMsg("PAD: slot %i (%s) is player 1's pad now (used last; outside the split screen)", i,
                   s_slot[i]->name);
        }
    }
}

/* (user-approved fix 2026-11-15: the pads drove the agents' background test windows - a championship race started,
 * menus moved) the pads act only while this process owns the foreground window (snd.c's pid test, so a second
 * instance's window counts as another program's), as the keyboard (inpKeyHeld). Otherwise every pad reads neutral
 * for the game (controls, menus, intro skip, rc.input); the feedback (light bar, triggers, rumble rules) is not
 * touched. On the return a button still held stays hidden until it is let go, and the sticks / triggers / D-pad read
 * neutral until they are back at rest, so nothing fires as a new press. The test aids (padTestState, PADFAKE) work
 * in the background. Logged once per change. Also used by inpdi.c for the DirectInput joysticks. */
int padInputOn(void)
{
    static int last = -1;
    int on = platAppInForeground();     /* (GetForegroundWindow's process is ours) */
    if (on != last) {
        if (last >= 0)
            logMsg(on ? "PAD: input on" : "PAD: input ignored (window not in front)");
        last = on;
    }
    return on;
}

static int s_axisHold[PAD_SLOTS];   /* after the focus came back: sticks / triggers / D-pad neutral until at rest */

/* a pad's state for the game: neutral in the background; after the return the held parts hidden until released */
static void gameState(int i, int front, int returned, PADSTATE *st)
{
    if (!front) {
        memset(st, 0, sizeof(*st));
        st->dpad = -1;
        return;
    }
    if (returned) {
        s_swallow[i] |= st->buttons;
        s_axisHold[i] = 1;
    }
    if (s_axisHold[i]) {
        if (fabsf(st->lx) < 0.25f && fabsf(st->ly) < 0.25f && fabsf(st->rx) < 0.25f && fabsf(st->ry) < 0.25f &&
            st->lt < 0.1f && st->rt < 0.1f && st->dpad < 0)
            s_axisHold[i] = 0;
        else {
            st->lx = st->ly = st->rx = st->ry = st->lt = st->rt = 0.0f;
            st->dpad = -1;
        }
    }
}

/* rebuild only, a test aid (the developer console's `pad`, src\game\menutest.c): slot 0's input replaced by st
 * (NULL: the real pad again), at this layer (no OS input), so menus and races can be driven by "pad" input */
void padTestState(const PADSTATE *st)
{
    s_testOn = st != NULL;
    if (st)
        s_testSt = *st;
}

static int s_frontLast = 1;
static DWORD s_padUsed[PAD_SLOTS];  /* outTicks() when the pad's state was last not at rest */
static void padUsed(int slot, const PADSTATE *st);

void padFrame(void)
{
    int i, front;
    unsigned fb;
    if (!s_on)
        return;
    s_snkTime += g_gmp.dt > 0.0f && g_gmp.dt < 1.0f ? g_gmp.dt : 0.0f;
    front = s_snk.on ? padSinkFront() : padInputOn();
    if (s_snk.on && s_slot[0])
        sinkInput(&s_slot[0]->st);
    fakeButtons(&fb);                               /* (the test aid's quit step also outside the intro) */
#ifdef RCRE_PLAT_SDL
    s_rescan = 0;
    if (!s_snk.on)
        sdlPoll();                                      /* (SDL tracks the hot plug itself) */
#else
    if (!s_snk.on)
        xPoll();
    if (!s_snk.on && (s_rescan || (!s_race && platTickCount() - s_hidScan > 5000))) {
        s_rescan = 0;
        hidScan();
    }
    for (i = 0; i < MAXCTL; i++)
        if (s_ctl[i].kind == CTL_HID)
            hidPoll(&s_ctl[i]);
#endif
    if (front)
        activeTrack();                              /* (the background: no pad becomes player 1's) */
    /* the race's feedback (padRaceFeedback, while player 1's car races) not called for 150 ms: the race finished,
     * paused, the results, a level unload, the menus - the motors and the trigger effects stop (user report: the
     * rumble went on through the results page) */
    for (i = 0; i < FB_SLOTS; i++)
        if (s_fb[i].fedOk && platTickCount() - s_fb[i].fedTick > 150) {
            s_fb[i].fedOk = 0;
            s_fb[i].telOk = 0;
            rumbleQuiet(i);
        }
    for (i = 0; i < FB_SLOTS; i++) {                /* the haptics: contacts not yet felt, the car's state */
        int pl = slotPlayer(i);
        if (pl < 0 || !s_slot[i])
            continue;
        if (front)
            padHapticsLive(pl);                     /* (the way to the coils opened now, not by the first pulse) */
        if (s_fb[i].pendAny)
            hitsFlush(i, &s_fb[i]);
        if (g_modern.countdownRumble && s_race && s_startT && outTicks() - s_startT < 20000)
            padHapticsAwake(pl, 0, 0.5f);           /* (until GO; a race without one: 20 s at most) */
        if (g_modern.hapticsMenu > 0.0f && gmpGetTopScreen() != gmRaceScreen() && s_padUsed[i] &&
            outTicks() - s_padUsed[i] < 100)
            padHapticsAwake(pl, 1, 3.0f);           /* (the menus: until 3 s after the last input) */
        if (s_race)
            padHapticsCar(pl, s_fb[i].fedOk && s_fb[i].telOk ? &s_fb[i].tel : NULL);
    }
    for (i = 0; i < PAD_SLOTS; i++) {
        INPDEV *d = s_dev[i];
        INPJOYSTATE js;
        if (i == 0 && s_testOn && d) {              /* (test aid padTestState: slot 0's state replaced) */
            padUsed(i, &s_testSt);
            padToJoyState(&s_testSt, s_deadZone, &js);
            joyFrame(d, &js, JOYREAD_OK);
            if (s_snk.on && s_slot[i])
                outSend(s_slot[i], i);
            continue;
        }
        if (!s_slot[i] || s_testOn) {               /* (the test aid: the real pads give nothing meanwhile) */
            joyFrame(d, NULL, JOYREAD_POLL_FAILED);     /* no values */
            continue;
        }
        {   /* (a button that skipped an intro video, or was held when the focus came back, is hidden until it is let
             * go: the menu does not get it too) */
            PADSTATE st = s_slot[i]->st;
            gameState(i, front, front && !s_frontLast, &st);    /* (the background: neutral) */
            s_swallow[i] &= st.buttons;
            st.buttons &= ~s_swallow[i];
            padUsed(i, &st);
            padToJoyState(&st, s_deadZone, &js);
        }
        joyFrame(d, &js, JOYREAD_OK);
        platMutexLock(s_cs);                /* (padResetAll may run on the console's thread) */
        outSend(s_slot[i], i);
        platMutexUnlock(s_cs);
    }
    s_frontLast = front;
    padSpeakerFrame();                              /* (PadSpeaker, padspk.c: the pads' audio endpoints fed) */
}

/* ---- the car's state for the haptics and the triggers ---- */

static float s_rain, s_wind;
static double s_weatherT = -10.0;

void padWeather(float rain, float wind)
{
    s_rain = rain;
    s_wind = wind;
    s_weatherT = modernClock();
}

void padThunder(void)
{
    int p;
    for (p = 0; s_on && s_race && p < 2; p++)
        if (modernPadSlot(p) >= 0 && (p == 0 || gsGetMode() == 9 || gsGetMode() == 10))
            padHapticsEvent(p, PFXE_THUNDER, 1.0f, 0.0f, 0.0f, 0.0f);
}

/* ---- the menus (HapticsMenu) ----
 * gminput.c calls padMenuBegin / padMenuEnd around the frame's actions to the top screen. The state before and after
 * tells what a key did: another widget has the focus (move), a choice / slider / row changed (move, on the side of the
 * direction), it did not although asked to (the end stop), the screen closes, changes or is busy with the press (accept;
 * back by Esc / B, by a back button or a box's "no"). Nothing happened: nothing is felt. Not on the race screen itself.
 * A refusal is the box the game answers with (gmrPlaySound 7: an error with one button), shortly after the pad's key. */
static struct {
    GMPGROUP *g;
    GMPADDR *focus;
    int on, value, tail, back, sound, act, told;
    unsigned anim;
} s_mn;

static void padUsed(int slot, const PADSTATE *st)
{
    if (st->buttons || st->dpad >= 0 || fabsf(st->lx) > s_deadZone || fabsf(st->ly) > s_deadZone ||
        fabsf(st->rx) > s_deadZone || fabsf(st->ry) > s_deadZone || st->lt > 0.1f || st->rt > 0.1f)
        s_padUsed[slot] = outTicks();
}

static void menuFeel(int ev, float side, DWORD within)
{
    static const struct { float low, high; int ms, reps, gap; } mot[5] = {      /* move, accept, back, stop, refused */
        {0, 0.14f, 25, 1, 0}, {0.18f, 0.40f, 60, 1, 0}, {0.32f, 0, 80, 1, 0}, {0, 0, 0, 1, 0}, {0.30f, 0, 50, 2, 80}};
    int i;
    for (i = 0; i < PAD_SLOTS; i++) {
        int pl = slotPlayer(i), k = ev - PFXE_MENUMOVE, hapt;
        if (pl < 0 || !s_slot[i] || !s_padUsed[i] || outTicks() - s_padUsed[i] > within)
            continue;
        hapt = padHapticsEvent(pl, ev, g_modern.hapticsMenu, side, 0.0f, 0.0f);
        if (!hapt && mot[k].ms && g_modern.rumble > 0.0f) {
            float v = g_modern.hapticsMenu * g_modern.rumble / 0.7f;
            s_menuPulse[i].low = mot[k].low * v > 1.0f ? 1.0f : mot[k].low * v;
            s_menuPulse[i].high = mot[k].high * v > 1.0f ? 1.0f : mot[k].high * v;
            s_menuPulse[i].ms = mot[k].ms;
            s_menuPulse[i].reps = mot[k].reps;
            s_menuPulse[i].gap = mot[k].gap;
            s_menuPulse[i].start = outTicks();
        }
        logLevel(6, "PAD: %s, side %.0f: slot %i, %s\n", pfxEventName(ev), side, i, hapt ? "haptics" : mot[k].ms ?
                 "motors" : "nothing");
    }
}

static int menuValue(GMPADDR *a)
{
    return !a ? 0 : a->id == GMR_ENM ? gmrEnumGetIndex(a) : a->id == GMR_SLD ? gmrSliderGet(a) :
           a->id == GMR_TBL ? gmrTableGetSelected(a) : a->id == GMR_HKY ? gmrHotKeyColumn(a) : 0;
}

void padMenuBegin(GMPADDR *top)
{
    GMPGROUP *g = gmpGetTopScreen();
    s_mn.on = 0;
    if (!s_on || g_modern.hapticsMenu <= 0.0f || !g || g->addr != top || g == gmRaceScreen() || gmpGroupIsBusy(g))
        return;
    s_mn.g = g;
    s_mn.focus = gmpGroupGetFocus(g, NULL, NULL);
    s_mn.value = menuValue(s_mn.focus);
    s_mn.back = s_mn.focus && s_mn.focus->id == GMR_BTN && gmrButtonIsBack(s_mn.focus);
    s_mn.tail = g_gmp.queueTail;
    s_mn.anim = top->anim;
    s_mn.sound = s_mn.act = s_mn.told = 0;
    s_mn.on = 1;
}

void padMenuSound(int sound)
{
    if (sound >= 0 && sound <= 5)
        s_mn.sound = 1;
    if (sound == 7 && s_on && g_modern.hapticsMenu > 0.0f) {
        s_mn.told = 1;
        menuFeel(PFXE_MENUDENY, 0.0f, 1500);
    }
}

void padMenuAct(int act)
{
    s_mn.act = act;
}

void padMenuEnd(void)
{
    const INPUTMAP *m = g_inpMap;
    GMPGROUP *g = s_mn.g;
    GMPADDR *a = NULL;
    int same, ev = -1, dir, esc, enter;
    float side = 0.0f;
    if (!s_mn.on)
        return;
    s_mn.on = 0;
    if (s_mn.told)                              /* (the refusal is felt already) */
        return;
    esc = inpFired(m, INP_ESC) || inpFired(m, INP_BACKSPACE);
    enter = inpFired(m, INP_ENTER) || inpFired(m, INP_SPACE);
    dir = inpFired(m, INP_LEFT) || inpFired(m, INP_HOME) ? -1 : inpFired(m, INP_RIGHT) || inpFired(m, INP_END) ? 1 : 0;
    same = gmpGetTopScreen() == g;              /* (else g may be gone) */
    if (same)
        a = gmpGroupGetFocus(g, NULL, NULL);
    if (esc || enter) {
        int done = !same || s_mn.act || gmpGroupIsBusy(g) || g_gmp.queueTail != s_mn.tail || g->addr->anim != s_mn.anim;
        if (enter && !esc)
            done |= s_mn.sound;
        if (done)
            ev = esc || s_mn.act == 2 || (same && a ? a->id == GMR_BTN && gmrButtonIsBack(a) : s_mn.back) ?
                 PFXE_MENUBACK : PFXE_MENUPRESS;
    } else if (same && (dir || inpFired(m, INP_UP) || inpFired(m, INP_DOWN) || inpFired(m, INP_TAB) ||
                        inpFired(m, INP_SHIFT_TAB) || inpFired(m, INP_PGUP) || inpFired(m, INP_PGDN))) {
        if (a != s_mn.focus)
            ev = PFXE_MENUMOVE;
        else if (a && (a->id == GMR_ENM || a->id == GMR_SLD || a->id == GMR_HKY) && dir) {
            ev = menuValue(a) != s_mn.value ? PFXE_MENUMOVE : PFXE_MENUSTOP;
            side = (float)dir;
        } else if (s_mn.sound || menuValue(a) != s_mn.value)
            ev = PFXE_MENUMOVE;
        else if (a && a->id == GMR_TBL && (inpFired(m, INP_UP) || inpFired(m, INP_DOWN)))
            ev = PFXE_MENUSTOP;
    }
    if (ev >= 0)
        menuFeel(ev, side, 50);
}

/* the contacts of the frame to the coils: from the side the car was pushed away from (its velocity's change since the
 * last frame, in the car's frame) */
static void hitsFlush(int slot, PADFB *f)
{
    const CARPHYS *c = f->car;
    float m[16], dv[3], l, side = 0.0f, front = 0.0f;
    int k, pl = slotPlayer(slot);
    if (c && f->telOk) {
        carPhysMatrix(c, m);
        for (k = 0; k < 3; k++)
            dv[k] = c->rb.vel[k] - f->velPrev[k];
        l = sqrtf(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
        if (l > 0.3f) {
            side = -(dv[0] * m[0] + dv[1] * m[1] + dv[2] * m[2]) / l * PAD_RIGHT_SIGN;
            front = -(dv[0] * m[8] + dv[1] * m[9] + dv[2] * m[10]) / l;
        }
    }
    for (k = 0; k < PADHIT_KINDS; k++) {
        float s = f->pend[k];
        f->pend[k] = 0.0f;
        if (s <= 0.0f || k == PADHIT_BULLET)        /* (a bullet: padSpeakerShot knows where it came from) */
            continue;
        if (k == PADHIT_GROUND && f->landWait > 0.0f)
            continue;                               /* (the landing's own thump) */
        {
            int ev = k == PADHIT_STONE ? f->prop : PFXE_CAR + k;
            int felt = padHapticsEvent(pl, ev, s, side, front, 0.0f);
            if (k != PADHIT_GROUND) {
                logLevel(5, "PAD: hit %s at %.1f km/h: strength %.2f, side %.2f front %.2f, level %.2f, %s\n", pfxEventName(ev),
                         f->hitKmh[k], s, side, front, pfxEventLevel(ev, s, &(PFXGAIN){g_modern.padHapticsVolume / 0.8f,
                         g_modern.rumble / 0.7f, 1.0f, 1.0f}), felt ? "coils" : padHapticsLive(pl) ? "coils refused" : "motors");
                if (front > 0.5f)                   /* (into it with the nose: the gas's trigger kicks once) */
                    f->kick[0] = f->kick[1] = 0.5f + 0.5f * s;
            }
        }
        f->hitWait = 0.15f;
        f->rub = 0.0f;
        f->rubT = 0.18f;
    }
    f->pendAny = 0;
}

/* The kind= a mod's materials.ini gives a texture (docs\modding\MATERIALS.en.md), read only for the feel of the ground: in
 * both exes and also with Materials=0 (the material system itself, material.c, is the native renderer's). The first section that
 * fits counts, the highest priority mod first, as there. Read again at every race's start (padSetMode). */
typedef struct FEELKIND {
    char pat[64], kind[16];
} FEELKIND;
static FEELKIND *s_kind;
static int s_nKind;
static struct { const TEXTURE *t; char name[64]; int id, surf; } s_felt[64];   /* the answers of this race */

static int kindGlob(const char *p, const char *s)   /* (case-insensitive; '*' any run, '?' one character) */
{
    for (; *p; p++, s++) {
        if (*p == '*') {
            while (*p == '*')
                p++;
            for (; *p && *s && !kindGlob(p, s); s++)
                ;
            return !*p || *s;
        }
        if (!*s || (*p != '?' && tolower((unsigned char)*p) != tolower((unsigned char)*s)))
            return 0;
    }
    return !*s;
}

static void kindsLoad(void)
{
    int i, cap = 0;
    s_kindOk = 1;
    s_nKind = 0;
    memset(s_felt, 0, sizeof(s_felt));
    for (i = (modsOn() ? modsOwnCount() : 0) - 1; i >= 0; i--) {
        unsigned size;
        char *text = (char *)modsOwnRead(i, "materials.ini", &size), *p, *e, *next;
        int open = 0;
        for (p = text; p && *p; p = next) {
            next = p + strcspn(p, "\n");
            if (*next)
                *next++ = 0;
            p += strspn(p, " \t");
            for (e = p + strlen(p); e > p && strchr(" \t\r", e[-1]);)
                *--e = 0;
            if (*p == '[' && (e = strchr(p, ']')) != NULL) {
                *e = 0;
                if (s_nKind == cap || !s_kind) {
                    FEELKIND *q = (FEELKIND *)realloc(s_kind, (size_t)(cap + 256) * sizeof(FEELKIND));
                    if (!q)
                        break;
                    s_kind = q, cap += 256;
                }
                memset(&s_kind[s_nKind], 0, sizeof(s_kind[0]));
                snprintf(s_kind[s_nKind++].pat, sizeof(s_kind[0].pat), "%s", p + 1);
                open = 1;
            } else if (open && !_strnicmp(p, "kind", 4) && p[4 + strspn(p + 4, " \t")] == '=') {
                p = strchr(p, '=') + 1;
                snprintf(s_kind[s_nKind - 1].kind, sizeof(s_kind[0].kind), "%s", p + strspn(p, " \t"));
            }
        }
        if (text)
            memFree(text);
    }
    logLevel(5, "PAD: the ground's feel: %i kind(s) from the mods' materials.ini\n", s_nKind);
}

static const char *kindOf(const char *tex)
{
    int i;
    for (i = 0; i < s_nKind; i++)
        if (kindGlob(s_kind[i].pat, tex))
            return s_kind[i].kind;
    return NULL;
}

static int textureFelt(const TEXTURE *t, int id)
{
    unsigned h = (unsigned)(((size_t)t >> 4) ^ (size_t)id) % (sizeof(s_felt) / sizeof(s_felt[0]));
    if (!t)
        return pfxSurface(id, NULL, NULL);
    if (!s_kindOk)
        kindsLoad();
    if (s_felt[h].t != t || s_felt[h].id != id || strncmp(s_felt[h].name, t->name, sizeof(s_felt[h].name) - 1)) {
        s_felt[h].t = t, s_felt[h].id = id;
        snprintf(s_felt[h].name, sizeof(s_felt[h].name), "%s", t->name);
        s_felt[h].surf = pfxSurface(id, t->name, kindOf(t->name));
    }
    return s_felt[h].surf;
}

/* what a wheel stands on (the dust's query 0x501990): PFXS_* */
static int wheelSurface(const CARPHYS *c, int i)
{
    COLLHIT h;
    const R3DFACE *fc;
    const TEXTURE *tex = NULL;
    int l;
    const WEATHERDEF *w;
    if (carPhysWaterRec(c, i, NULL))
        return PFXS_WATER;
    memset(&h, 0, sizeof(h));
    if (!carPhysWheelGround(c, i, &h))
        return PFXS_NONE;
    if (!h.obj)                                     /* (snow.c's ice layer has no mesh) */
        return snowFrozen() ? PFXS_ICE : PFXS_ASPHALT;
    if (snowActive() && (w = weatherDef()) != NULL && w->snow)
        return PFXS_SNOW;
    if (h.obj->faces && h.face >= 0 && h.face < h.obj->nFaces) {
        fc = &h.obj->faces[h.face];
        for (l = 0; fc->tex && l < fc->nLayers && !tex; l++)
            if (fc->tex[l] && !(fc->tex[l]->state & 0x10))      /* (not the light map) */
                tex = fc->tex[l];
    }
    return textureFelt(tex, carPhysSurfaceAt(h.obj, h.face));
}

static float unit(float v)
{
    return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f;
}

static void telemetry(int slot, PADFB *f, const CARPHYS *c, float water, float dt)
{
    PFXCAR *t = &f->tel;
    float m[16], vf, vl, speed, pedal, gas, jump[3], dv, share[2] = {0, 0}, touch[2] = {0, 0}, spin[2] = {0, 0}, lock, drift,
          revs = 0.0f;
    int i, k, pl = slotPlayer(slot), n = c->nWheels < PAD_WHEELS ? c->nWheels : PAD_WHEELS, fresh,
        front = g_modern.triggerWheels > 0 && frontOnTriggers(slot),    /* the front wheels are felt on the gas's trigger */
        split = front && g_modern.triggerWheels == 2;   /* .. all the time (it can be heard): wheels 0 / 1, the first axle,
                                                     * there, the rest (the Hummer's middle pair too) in the grips;
                                                     * else all of them in the grips, the trigger has single pulses */
    PFXWHEELIN one;
    carPhysMatrix(c, m);
    for (k = 0, dv = 0.0f; k < 3; k++) {
        jump[k] = c->rb.pos[k] - f->posPrev[k];
        dv += jump[k] * jump[k];
    }
    fresh = !f->telOk || c->resets != f->resets || dv > 9.0f;
    speed = sqrtf(c->rb.vel[0] * c->rb.vel[0] + c->rb.vel[1] * c->rb.vel[1] + c->rb.vel[2] * c->rb.vel[2]);
    vl = c->rb.vel[0] * m[0] + c->rb.vel[1] * m[1] + c->rb.vel[2] * m[2];      /* to the left */
    vf = c->rb.vel[0] * m[8] + c->rb.vel[1] * m[9] + c->rb.vel[2] * m[10];
    if (fresh) {                                    /* a new race, a car put back: nothing is measured across it */
        f->resets = c->resets;
        f->gndT = 0.0f;
        f->sT = 0.0f;
        f->pendAny = 0;
        memset(f->pend, 0, sizeof(f->pend));
        f->hitWait = f->landWait = 0.3f;
        f->bumpWait[0] = f->bumpWait[1] = 0.3f;
        f->idleT = f->airT = 0.0f;
        f->load = f->loadUsed = 0.0f;
        f->wasBoost = c->boost.firing;
        memset(f->fw, 0, sizeof(f->fw));
        f->kick[0] = f->kick[1] = 0.0f;
        for (i = 0; i < PAD_WHEELS; i++) {
            f->spinPrev[i] = i < n ? c->w[i].spin : 0.0f;
            f->wOff[i] = 1.0f;
            f->sPrev[i] = i < n ? c->w[i].s : 0.0f;
        }
    }
    memset(t, 0, sizeof(*t));
    t->run = 1;
    t->speed = speed;
    /* the ground, 100 times a second at most */
    if ((f->gndT -= dt) <= 0.0f) {
        f->gndT = 0.0099f;
        for (i = 0; i < n; i++) {
            int s = c->grabbed ? PFXS_NONE : wheelSurface(c, i);
            f->wOff[i] = s ? 0.0f : f->wOff[i] + 0.01f + (dt > 0.01f ? dt - 0.01f : 0.0f);
            if (s)
                f->wSurf[i] = s;
        }
    }
    gas = c->ctrl[CTRL_FORW].flags & 1 ? c->ctrl[CTRL_FORW].value : 0.0f;
    pedal = c->ctrl[CTRL_BACK].flags & 1 ? c->ctrl[CTRL_BACK].value : 0.0f;
    if (c->gear < 0) {                              /* backwards Back is the gas and Forw the brake */
        float x = gas;
        gas = pedal, pedal = x;
    }
    if (c->ctrl[CTRL_BRAKE].flags & 1)
        pedal = 1.0f;
    for (i = 0; i < n; i++) {
        const CARWHEEL *w = &c->w[i];
        int sd = w->attach[0] > 0.0f ? 0 : 1;       /* (+ x is the car's left) */
        float s = (float)carSndWheelSlip(w->roll, w->rollTarget, w->slip), r = fabsf(w->slip + w->roll) * w->radius;
        revs = i >= 2 && r > revs ? r : revs;
        if (i >= 2) {                               /* (the rear wheels' own turning, by the angle that is drawn) */
            if (f->wOff[i] < 0.03f && w->spin != f->spinPrev[i] && r > t->side[sd].turn)
                t->side[sd].turn = r;
            f->spinPrev[i] = w->spin;
        }
        if (split && i < 2)
            continue;
        share[sd] += 1.0f;
        if (f->wOff[i] < 0.03f) {
            touch[sd] += 1.0f;
            t->side[sd].surf = f->wSurf[i];
            if (i >= 2 && gas > 0.3f && !c->brake && unit((s - 0.2f) / 0.6f) > spin[sd])
                spin[sd] = unit((s - 0.2f) / 0.6f);
        }
    }
    if (split) {                                    /* (the rear axle's own sideways speed) */
        t->rearOnly = 1;
        vl += ((c->rb.omega[1] * m[10] - c->rb.omega[2] * m[9]) * m[0] + (c->rb.omega[2] * m[8] - c->rb.omega[0] * m[10]) * m[1] +
               (c->rb.omega[0] * m[9] - c->rb.omega[1] * m[8]) * m[2]) * c->w[2].attach[2];
    }
    lock = c->brake ? unit((speed - 1.2f) / 5.0f) * unit((pedal - 0.45f) / 0.35f) : 0.0f;
    drift = unit((fabsf(vl) - 0.9f) / 3.5f) * unit(speed / 3.0f);
    for (i = 0; i < 2; i++) {
        t->side[i].contact = share[i] > 0.0f ? touch[i] / share[i] : 0.0f;
        t->side[i].spin = spin[i];
        t->side[i].lock = lock;
        t->side[i].drift = drift * ((vl > 0.0f) == (i == 0) ? 1.0f : 0.6f);     /* (the outer wheels carry the car) */
    }
    if (spin[0] > f->spinMax || spin[1] > f->spinMax)
        f->spinMax = spin[0] > spin[1] ? spin[0] : spin[1];
    f->climb = m[9] * (vf < -0.5f ? -1.0f : 1.0f) / 0.707f;
    if (touch[0] + touch[1] > 0.0f || (split && (f->wOff[0] < 0.03f || f->wOff[1] < 0.03f))) {
        f->airT = 0.0f;
        f->load += (pfxTrigLoad(f->wSurf[f->wOff[0] < 0.03f ? 0 : f->wOff[1] < 0.03f ? 1 : f->wOff[2] < 0.03f ? 2 : 3], f->climb) - f->load) * (1.0f - expf(-dt / 0.35f));
    } else
        f->airT += dt;
    t->revs = unit(revs / 10.0f);                   /* (the cars run 7 .. 14 m/s) */
    t->throttle = unit(gas);
    f->idleT = gas > 0.05f || speed > 1.0f ? 0.0f : f->idleT + dt;
    t->engine = f->idleT < 4.0f;                    /* (off after 4 s standing, as the game's engine sound) */
    t->boost = c->boost.firing;
    t->water = unit(water > 0.0f ? water : 0.0f);
    if (t->side[0].surf == PFXS_WATER || t->side[1].surf == PFXS_WATER) {
        float shallow = 0.3f * unit(speed / 6.0f);
        t->water = t->water > shallow ? t->water : shallow;
    }
    t->water *= g_modern.rumbleWater;
    if (fabs(modernClock() - s_weatherT) < 0.5)
        t->rain = s_rain, t->wind = s_wind;
    /* the booster's start, its end by an empty charge, the key on an empty one */
    k = (c->ctrl[CTRL_BOOST].flags & 1) != 0;
    if (c->boost.firing && !f->wasBoost)
        padHapticsEvent(pl, PFXE_BOOST, 1.0f, 0.0f, -0.5f, 0.0f);
    else if (!c->boost.firing && ((f->wasBoost && c->boost.lock) || (k && !f->boostKey && (c->boost.lock || c->boost.level < 1.0f))))
        padHapticsEvent(pl, PFXE_BOOSTEMPTY, 1.0f, 0.0f, 0.0f, 0.0f);
    f->wasBoost = c->boost.firing;
    f->boostKey = k;
    if (c->grabbed && !f->grabbed && !fresh)        /* a walker takes the car */
        padHapticsEvent(pl, PFXE_PERSON, 0.4f, 0.0f, 0.0f, 0.0f);
    f->grabbed = c->grabbed;
    /* the springs: how fast a side's wheel is pushed in, over at least 12 ms (the steps' own length does not matter) */
    f->sT += dt;
    if (f->sT >= 0.012f) {
        for (k = 0; k < 2; k++) {
            float best = 0.0f, fr = 0.0f;
            for (i = split ? 2 : 0; i < n; i++)
                if ((c->w[i].attach[0] > 0.0f ? 0 : 1) == k && (f->sPrev[i] - c->w[i].s) / f->sT > best && f->wOff[i] < 0.03f)
                    best = (f->sPrev[i] - c->w[i].s) / f->sT, fr = c->w[i].attach[2] > 0.0f ? 0.5f : -0.5f;
            if (best > PAD_BUMP_MIN && f->bumpWait[k] <= 0.0f && f->landWait <= 0.0f && f->hitWait <= 0.0f && !f->pendAny) {
                padHapticsEvent(pl, PFXE_BUMP, unit((best - PAD_BUMP_MIN) / (PAD_BUMP_FULL - PAD_BUMP_MIN)) + 0.02f,
                                k ? 0.9f : -0.9f, fr, 0.0f);
                if (split && !padHapticsLive(pl)) {     /* (the motors: the left one the left wheel's, the right one the other) */
                    float a = 0.25f + 0.55f * unit((best - PAD_BUMP_MIN) / (PAD_BUMP_FULL - PAD_BUMP_MIN));
                    padRumble(slot, k ? 0.0f : a, k ? a : 0.0f, 0.09f);
                }
                f->bumpWait[k] = 0.09f;
            }
        }
        for (i = 0; front && i < 2; i++) {          /* (a bump under a front wheel: its trigger's kick) */
            float in = (f->sPrev[i] - c->w[i].s) / f->sT;
            if (in > PAD_BUMP_MIN && f->wOff[i] < 0.03f && f->landWait <= 0.0f && f->hitWait <= 0.0f)
                f->kick[c->w[i].attach[0] > 0.0f ? 0 : 1] = unit((in - PAD_BUMP_MIN) / (PAD_BUMP_FULL - PAD_BUMP_MIN));
        }
        for (i = 0; i < n; i++)
            f->sPrev[i] = c->w[i].s;
        f->sT = 0.0f;
    }
    memset(&one, 0, sizeof(one));
    for (i = 0; i < 2 && i < n; i++) {              /* the front wheels: their own turning, by the angle that is drawn */
        const CARWHEEL *w = &c->w[i];
        int sd = w->attach[0] > 0.0f ? 0 : 1;
        PFXWHEELIN in;
        in.surf = front && !c->grabbed && f->wOff[i] < 0.06f ? f->wSurf[i] : PFXS_NONE;
        in.v = w->spin != f->spinPrev[i] ? fabsf(w->slip + w->roll) * w->radius : 0.0f;
        in.slip = unit(((float)carSndWheelSlip(w->roll, w->rollTarget, w->slip) - 0.1f) / 0.6f);
        in.load = w->lenMax > w->lenMin ? unit((w->lenMax - w->s) / (w->lenMax - w->lenMin)) : 0.5f;
        in.kick = f->kick[sd];
        f->kick[sd] = 0.0f;
        f->spinPrev[i] = w->spin;
        t->frontV[sd] = in.v;
        if (!split) {                               /* (both wheels as one, so that their pulses do not add up to a rattle) */
            one.surf = in.surf != PFXS_NONE ? in.surf : one.surf;
            if (in.surf != PFXS_NONE) {
                one.v = in.v > one.v ? in.v : one.v;
                one.slip = in.slip > one.slip ? in.slip : one.slip;
                one.kick = in.kick > one.kick ? in.kick : one.kick;
            }
            continue;
        }
        in.single = 0;
        pfxWheelStep(&f->fw[sd], &in, dt);
        t->frontLevel[sd] = f->fw[sd].level, t->frontHz[sd] = f->fw[sd].hz;
    }
    if (!split) {
        one.single = 1;
        pfxWheelStep(&f->fw[0], &one, dt);
        t->frontLevel[0] = f->fw[0].level, t->frontHz[0] = f->fw[0].hz;
    }
    if (f->pendAny)
        hitsFlush(slot, f);
    f->rubT = f->rubT > 0.0f ? f->rubT - dt : 0.0f;
    if (f->rub > 0.0f && f->rubT <= 0.0f) {         /* (pushed along, scraped: light, uneven) */
        padHapticsEvent(pl, PFXE_RUB, f->rub, 0.0f, 0.0f, 0.0f);
        f->rub = 0.0f;
        f->rubT = 0.09f + 0.05f * (float)(rumbleMs() % 7) / 6.0f;
    }
    else if (!fresh && f->hitWait <= 0.0f && f->landWait <= 0.0f && c->jumpTime > 0.25f && !c->grabbed && c->throwTime > 0.3f) {
        /* the velocity jumps without a contact: something pushed the car - an explosion, a mod's weapon (rc.push ..) */
        float a = c->rb.vel[0] - f->velPrev[0], b = c->rb.vel[2] - f->velPrev[2], h = sqrtf(a * a + b * b),
              up = c->rb.vel[1] - f->velPrev[1];
        if (h > 3.5f + 40.0f * dt || up > 4.5f + 10.0f * dt) {
            float l = sqrtf(h * h + up * up);
            padHapticsEvent(pl, PFXE_BLAST, unit(l / 14.0f), -(a * m[0] + b * m[2]) / l * PAD_RIGHT_SIGN,
                            -(a * m[8] + b * m[10]) / l, 0.0f);
            padRumble(slot, 0.4f + 0.6f * unit(l / 14.0f), 0.8f * unit(l / 14.0f), 0.4f);
            f->hitWait = 0.3f;
        }
    }
    for (k = 0; k < 2; k++)
        f->bumpWait[k] = f->bumpWait[k] > 0.0f ? f->bumpWait[k] - dt : 0.0f;
    f->landWait = f->landWait > 0.0f ? f->landWait - dt : 0.0f;
    f->hitWait = f->hitWait > 0.0f ? f->hitWait - dt : 0.0f;
    memcpy(f->velPrev, c->rb.vel, sizeof(f->velPrev));
    memcpy(f->posPrev, c->rb.pos, sizeof(f->posPrev));
    f->telOk = 1;
    padHapticsCar(pl, t);                           /* (at once: the latency is the frame's rest and a report) */
}

/* a player's car after its steps (racers.c; slot 0 player 1's pad, 1 player 2's in the split screen): the rumble's
 * events and the place for the light bar */
void padRaceFeedback(int slot, const CARPHYS *c, const RACECAR *rc, float dt)
{
    const CARTYRES *t;
    PADFB *f;
    float v, speed, wet = 0.0f, depth, waterNow = 0.0f;
    int place = -1, i, wheelsIn = 0, bodyIn;
    if (slot < 0 || slot >= FB_SLOTS)
        return;
    f = &s_fb[slot];
    f->car = c;                                     /* the contacts of this car rumble (padContact) */
    if (s_on && g_modern.lightBar == LIGHTBAR_GPS && rc && rc->state == 1)
        gpsStep(slot, f, rc);                       /* (also without a pad: the colour is ready when one comes) */
    if (!s_on || !s_slot[slot])
        return;
    if (rc && rc->state == 2) {                     /* finished (the car drives on by itself): no rumble, the
                                                     * triggers free; padFrame quiets the motors */
        f->car = NULL;
        if (raceGetRacer(rc, &place, NULL, NULL, NULL, NULL))
            f->place = place;
        return;
    }
    f->fedTick = platTickCount();
    f->fedOk = 1;
    if (c != f->last) {                             /* another car or race: no events from the old values */
        f->last = c;
        f->onGround = c->onGround;
        f->air = 0.0f;
        f->vy = c->rb.vel[1];
        f->wasWet = 0;
    }
    /* the contacts (the other racers, stones, people, animals, guards, road cars, the level, bullets) come from
     * the responses through padContact; "Great hit!" adds a strong pulse */
    if (c->msgGreatHit) {
        padRumble(slot, 1.0f, 1.0f, 0.45f);
        padHapticsEvent(slotPlayer(slot), PFXE_GREATHIT, 1.0f, 0.0f, 0.0f, 0.0f);
    }
    /* the water (0x4ef010's drag: per wheel in water coeffWater, 0 below 0.3 of the radius under the surface,
     * full at 0.9, times |v|^2; the records of 0x531c80): a light continuous rumble by that drag, normalised at
     * 12 m/s with every wheel deep in; a splash pulse when the car comes into the water */
    speed = sqrtf(c->rb.vel[0] * c->rb.vel[0] + c->rb.vel[1] * c->rb.vel[1] + c->rb.vel[2] * c->rb.vel[2]);
    t = carTyresC(carPhysProfile(c));
    for (i = 0; i < c->nWheels && i < 6; i++) {
        float r = c->w[i].radius, d, lo, hi;
        if (!carPhysWaterRec(c, i, &depth) || r <= depth)
            continue;
        wheelsIn++;
        d = r - depth, lo = r * 0.3f, hi = r * 0.9f;
        wet += d < lo ? 0.0f : d >= hi || hi - lo < 1e-6f ? 1.0f : (d - lo) / (hi - lo);
    }
    bodyIn = c->nWheels >= 0 && c->nWheels < 8 && carPhysWaterRec(c, c->nWheels, &depth);
    if (c->nWheels > 0 && t && t->coeffWater > 0.0f) {
        float level = wet / (float)c->nWheels * (speed * speed) / 144.0f;
        if (bodyIn) {
            float b = speed / 10.0f;
            level = level > 0.25f * (b > 1.0f ? 1.0f : b) ? level : 0.25f * (b > 1.0f ? 1.0f : b);
        }
        level = level > 1.0f ? 1.0f : level;
        waterNow = level;
        if (level > 0.02f && g_modern.rumbleWater > 0.0f) {
            f->waterLow = 0.45f * level * g_modern.rumbleWater;
            f->waterHigh = 0.2f * level * g_modern.rumbleWater;
            f->waterTime = rumbleMs();
        }
    }
    if ((wheelsIn || bodyIn) && !f->wasWet && speed * 3.6f > 5.0f && g_modern.rumbleWater > 0.0f &&
        rumbleMs() - f->splashLast > 1000) {
        float k = speed * 3.6f / 50.0f;             /* the splash: by the speed coming in */
        f->splashLast = rumbleMs();
        k = k > 1.0f ? 1.0f : k;
        padRumble(slot, (0.4f + 0.6f * k) * g_modern.rumbleWater, 0.5f * k * g_modern.rumbleWater, 0.3f);
        padHapticsEvent(slotPlayer(slot), PFXE_SPLASH, k * g_modern.rumbleWater, 0.0f, 0.4f, 0.0f);
    }
    f->wasWet = wheelsIn || bodyIn;
    if (!c->onGround) {
        f->air += dt;
        f->fallV = c->rb.vel[1] < 0.0f ? -c->rb.vel[1] : 0.0f;
    }
    else {
        if (!f->onGround && f->air > 0.25f) {       /* landing after a jump: by the time in the air */
            float k = (f->air - 0.15f) / 1.2f;
            k = k > 1.0f ? 1.0f : k;
            padRumble(slot, 0.35f + 0.65f * k, 0.15f + 0.5f * k, 0.12f + 0.2f * k);
            {                                       /* (the coils: by the falling speed too) */
                float h = (f->fallV - 1.0f) / 8.0f;
                padHapticsEvent(slotPlayer(slot), PFXE_LAND, h > k ? h : k, 0.0f, 0.0f, 0.0f);
                f->landWait = 0.25f;
            }
        }
        f->air = 0.0f;
        f->fallV = 0.0f;
    }
    f->onGround = c->onGround;
    v = fabsf(c->rb.vel[1] - f->vy);                /* a big bump: the vertical speed's jump in a frame */
    f->vy = c->rb.vel[1];
    if (v > 2.5f) {
        float k = (v - 2.5f) / 5.0f;
        k = k > 1.0f ? 1.0f : k;
        padRumble(slot, 0.3f + 0.6f * k, 0.3f * k, 0.15f);
        if (f->landWait <= 0.0f && f->hitWait <= 0.0f && !f->pendAny) {
            padHapticsEvent(slotPlayer(slot), PFXE_BUMP, 0.6f + 0.4f * k, 0.0f, 0.0f, 0.0f);
            f->landWait = 0.12f;
        }
    }
    if (c->boost.firing) {                          /* the booster fires */
        f->boostLow = 0.12f;
        f->boostHigh = 0.3f;
        f->boostTime = rumbleMs();
    }
    telemetry(slot, f, c, waterNow, dt);
    if (rc && raceGetRacer(rc, &place, NULL, NULL, NULL, NULL))
        f->place = place;
}

/* LightBar=gps (2026-11-15, the user's wish): the light bar takes the colour of the player's direction arrow, the
 * HUD's middle pointer (cockpit.c 0x4b10b0: arrowColor of the view's arrow value, racelogic.c 0x4e9650; computed
 * for both views of the split screen, view = the player, though only the single view draws the 3D arrow). Its blink
 * (hidden near a checkpoint and on the wrong way) is left out: the bar keeps the colour. At 10 Hz the colour eases
 * half way to the arrow's (the arrow's value itself moves at most 1 a second, 10 after a checkpoint), so the bar
 * changes smoothly without flicker. For the LEDs the green is scaled by 0.8 (the arrow's green 235 is close to
 * full; the bar's green LED looks brighter than its red, so the arrow's yellow 255 / 235 would look greenish). */
static void gpsStep(int slot, PADFB *f, const RACECAR *rc)
{
    float angle, zero, value = 1.0f, scale, t[3];
    unsigned col;
    int show = 0, player = rc == racersPlayerCar(1) ? 1 : 0, mode = gsGetMode(), view, k;
    DWORD now = platTickCount();
    view = (mode == 9 || mode == 10) ? player : 0;
    if (!raceArrowGet(view, &angle, &zero, &value, &scale, &show))
        return;
    col = arrowColor(value);
    t[0] = (float)(col >> 16 & 0xff);
    t[1] = (float)(col >> 8 & 0xff) * 0.8f;
    t[2] = (float)(col & 0xff);
    if (!f->gpsOk) {
        memcpy(f->gpsCur, t, sizeof(t));
        f->gpsTick = now;
        f->gpsLogged[0] = -1000;
    } else if (now - f->gpsTick >= 100) {
        f->gpsTick = now;
        for (k = 0; k < 3; k++)
            f->gpsCur[k] += (t[k] - f->gpsCur[k]) * 0.5f;
    } else
        return;
    f->gpsOk = 1;
    for (k = 0; k < 3; k++)
        f->gpsLed[k] = (unsigned char)(f->gpsCur[k] < 0.0f ? 0 : f->gpsCur[k] > 255.0f ? 255 : (int)(f->gpsCur[k] + 0.5f));
    if (abs(f->gpsLed[0] - f->gpsLogged[0]) >= 24 || abs(f->gpsLed[1] - f->gpsLogged[1]) >= 24 ||
        abs(f->gpsLed[2] - f->gpsLogged[2]) >= 24) {
        for (k = 0; k < 3; k++)
            f->gpsLogged[k] = f->gpsLed[k];
        logLevel(5, "PAD: slot %i (player %i) light bar gps: arrow value %.2f colour %06x -> LED %u %u %u%s\n", slot,
                 player + 1, value, col & 0xffffffu, f->gpsLed[0], f->gpsLed[1], f->gpsLed[2],
                 s_slot[slot] ? "" : " (no pad in the slot)");
    }
}

/* ---- the mods' Lua scripts (src\modern\luamod.c): local feedback, inside the player's own settings ---- */

/* rc.rumble: a pulse on player 0 / 1's pad (Rumble scales it, Rumble=0 drops it; felt while the player's car
 * races, as every other pulse); 0 when nothing can be felt */
int padScriptRumble(int player, float strength, float seconds)
{
    int slot;
    if (player < 0 || player > 1 || !s_on || g_modern.rumble <= 0.0f)
        return 0;
    slot = modernPadSlot(player);
    if (slot < 0 || slot >= FB_SLOTS)
        return 0;
    strength = strength < 0.0f ? 0.0f : strength > 1.0f ? 1.0f : strength;
    seconds = seconds < 0.0f ? 0.0f : seconds > 3.0f ? 3.0f : seconds;
    padRumble(slot, strength, strength, seconds);
    if (s_fb[slot].fedOk)
        padHapticsEvent(player, PFXE_SCRIPT, strength, 0.0f, 0.0f, seconds);
    return s_slot[slot] != NULL;
}

/* rc.lightBar: on (r, g, b) or off (the game's colour again); 0 when LightBar=0 or no Sony pad can show it */
int padScriptLightBar(int player, int on, int r, int g, int b)
{
    int slot;
    if (player < 0 || player > 1)
        return 0;
    s_script[player].light = on;
    s_script[player].rgb[0] = (unsigned char)(r < 0 ? 0 : r > 255 ? 255 : r);
    s_script[player].rgb[1] = (unsigned char)(g < 0 ? 0 : g > 255 ? 255 : g);
    s_script[player].rgb[2] = (unsigned char)(b < 0 ? 0 : b > 255 ? 255 : b);
    slot = modernPadSlot(player);
    return g_modern.lightBar != LIGHTBAR_OFF && s_on && slot >= 0 && slot < PAD_SLOTS && s_slot[slot] &&
           (s_slot[slot]->kind == CTL_HID || (s_slot[slot]->kind == CTL_SINK && s_slot[slot]->hidKind));
}

/* rc.triggers: the DualSense's right / left trigger effects (11 bytes each: the mode and its parameters), NULL
 * both: the game's again; 0 when AdaptiveTriggers=0 or no DualSense is the player's pad */
int padScriptTriggers(int player, const unsigned char *right, const unsigned char *left)
{
    int slot;
    if (player < 0 || player > 1)
        return 0;
    s_script[player].trig = right || left;
    memset(s_script[player].trigR, 0, 11);
    memset(s_script[player].trigL, 0, 11);
    s_script[player].trigR[0] = s_script[player].trigL[0] = 0x05;  /* (off) */
    if (right)
        memcpy(s_script[player].trigR, right, 11);
    if (left)
        memcpy(s_script[player].trigL, left, 11);
    slot = modernPadSlot(player);
    return g_modern.adaptiveTriggers && s_on && slot >= 0 && slot < PAD_SLOTS && s_slot[slot] &&
           s_slot[slot]->kind != CTL_XINPUT && s_slot[slot]->hidKind == PADHID_DUALSENSE;
}

/* [Controls] CountdownRumble (the user's wish 2026-11-15): the race script's countdown (glex.c Show3 / Show2 / Show1
 * and StartRace, the same steps that show the numbers and start the beep) gives each local player's pad a short
 * pulse on 3, 2, 1 and a longer, stronger one at GO: a DualSense through its voice coils when PadHaptics can play
 * (a tick, a thump), else - and on a DualShock 4 or an Xbox pad - through the motors. Rumble=0 drops it; in the
 * background the motors stay still (outWanted's focus rule) and the haptics are not played. */
void padCountdown(int n)
{
    int p, players = gsGetMode() == 9 || gsGetMode() == 10 ? 2 : 1;
    s_startT = n ? outTicks() : 0;
    if (!s_on || !g_modern.countdownRumble || g_modern.rumble <= 0.0f)
        return;
    for (p = 0; p < players; p++) {
        int slot = modernPadSlot(p), kind = 0, bt = 0, hapt = 0;
        if (slot < 0 || slot >= PAD_SLOTS || !s_slot[slot])
            continue;
        if (padHidPath(slot, &kind, &bt) && kind == PADHID_DUALSENSE && g_modern.padHaptics)
            hapt = padHapticsEvent(p, n == 0 ? PFXE_GO : PFXE_TICK, n == 3 ? 0.34f : n == 2 ? 0.67f : 1.0f, 0.0f,
                                   0.0f, 0.0f);
        if (hapt)
            padHapticsAwake(p, 0, n ? 2.0f : 1.6f);
        if (!hapt && slot < FB_SLOTS) {
            s_count[slot].low = s_count[slot].high = n == 3 ? 0.80f : n == 2 ? 0.90f : 1.0f;
            s_count[slot].start = rumbleMs();
            s_count[slot].ms = n ? 260 : 650;
        }
        logLevel(5, "PAD: countdown %s at %lu ms: player %i, slot %i (%s): %s\n", n ? (n == 3 ? "3" : n == 2 ? "2" : "1")
                 : "GO", (unsigned long)platTickCount(), p + 1, slot, s_slot[slot]->name, hapt ? "haptics" :
                 slot < FB_SLOTS ? "motors" : "none (slot 2 / 3)");
    }
}

/* every script override dropped (a mod reload, the exit) */
void padScriptReset(void)
{
    int i;
    memset(s_script, 0, sizeof(s_script));
    for (i = 0; i < FB_SLOTS; i++)                  /* (a script's rumble pulses end with it) */
        rumbleQuiet(i);
}
