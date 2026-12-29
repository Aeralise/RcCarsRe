/* The cars' sounds (0x509ab0 - 0x50b960; research\reimpl\race_sounds.md):
 *  - the SNCH objects of the car channels found in the database (0x509ab0) and a car's channels made of them
 *    (0x509cc0): the player's car has six by its model (car data + 0x54: 0 `car_motor`, 1 `car_motor_b`, 2
 *    `car_motor_h`, with `_2` and `_ws`), any other car `carAI_motor` and `carAI_Surfaces`;
 *  - which cars sound (0x509ea0, once a frame): the player's always; the others by Sound/SoundQuality (0 none, 1
 *    the nearest within 10 m of the player, chosen again at most every 3 s, 2 all within 10 m); the ground noise
 *    plays while the player's car is not faster than 5 km/h (0x483230);
 *  - a sounding car's frame (0x50a160): the state block (car data + 0xe780, 0x50ae60: speed, keys, the contact
 *    summary, the wheels' surfaces, airborne, the engine's state machine, the wheel spin), then one callback per
 *    channel (0x50a380): engine 0x50a410, surfaces 0x50a940, collisions / brake / booster 0x50a790, jump / landing
 *    0x50a8c0, deceleration 0x50a650, wheel spin 0x50adf0; the AI's engine 0x50a720 and surfaces 0x50a940.
 * The engine has no pitch: its "revs" are where the acceleration recording is entered (0x573ad8 by the speed band
 * 0x573af8) and how long it has played.
 *
 * Interim:
 *  - the frame runs for every car from one call after the cars' steps (carSndFrame, from racersFrame), not from
 *    each car's GMP_TIMER, and the selection 0x509ea0 runs just before it; "running" (the controller's state 1,
 *    car data + 0x5d3c -> + 4) comes from the caller as a bit per car (racers.c: the car's controller state);
 *  - a car is always initialised (car data + 0x10) for the selection;
 *  - "the player's car" is a racer of kind 0 here; the original asks 0x4870c0(0) || 0x4870c0(1) (0x509cc0,
 *    0x509ea0, 0x50a160), i.e. the split screen's two cars (both racers of kind 0, players 1 and 2) both
 *    get the player's six 2D channels, always sound and are not positioned (the same zero position / front /
 *    velocity, 0x70c998); the AI's selection distance is player 1's car's (0x4870f0(0, car)). So the same here;
 *    the two players' engines are heard alike, unpanned, whichever view shows them (as in the original);
 *  - water: the wheels' / body's water records (0x531c80) come from carphys.c (carPhysWaterRec; filled for the
 *    player's car only, as in the original), with the water's height from water.c's stand-in ray;
 *  - the event of an object collision (+0xe7f4, set by 0x5344b0 walker, 0x534660 guard, 0x534b40 dog, 0x5349f0
 *    road car) is CARPHYS.hitObject (rebuilt 2026-11-16), the car - car event (+0xe7f0, 0x533b00) is
 *    CARPHYS.hitCar, the bullet hit's (+0xe7fc, 0x5086d0) CARPHYS.hitShot;
 *  - the `car_tunnel` volumes (rebuilt 2026-11-17, CUT_CONTENT B2): the player's car collects up to 16 (0x481c40,
 *    +0xe73c / +0xe740), the state says whether its position is in one (0x481cd0, +0xe810) and each channel with the
 *    FX flag asks for the reverb preset 0xe there, none elsewhere (0x50a380 -> 0x494190). No shipped car SNCH has
 *    the flag, so the original never sounds it; [Restored] TunnelReverb=1 makes the player's channels as if they had
 *    it (sndChannelCreateFx, src\sound\snd.c: kept on, faded) on a level with such volumes (only beach_3, `car_tunnel_1`, the underground passage; beach_2 has a
 *    `roadcar_tunnel_1` only, which the prefix search does not take).
 *    Rebuild only: "CARSND: car n enters / leaves car_tunnel ..." is logged;
 *  - the flag 0x149a710 & 0x200 (a new deceleration only 3 s after the last; cleared at the race's load, its setter
 *    is not traced) is taken as clear;
 *  - an AI car's contact log is empty while it follows its path (no physics step), so it has no hit sounds but the
 *    landing's; the wheel query 0x501990 is made anew for the sound (the original's per-frame cache car data + 300
 *    is not rebuilt);
 *  - the debug variable `BCar_Snd` (0x47b0a0) is not registered.
 * Rebuild only: the log lines "CARSND: ..." when a channel's sound changes (with whether the channel got a
 * DirectSound buffer, i.e. is heard). */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mod.h"
#include "snd.h"
#include "geom.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collide.h"
#include "carphys.h"
#include "carsnd.h"
#include "volume.h"
#include "modern.h"
#include "modcars.h"
#include "mem.h"
#include "engsnd.h"
#include "sndfx.h"
#include "sndmix.h"
#include "gamepad.h"

void soundGroundNoise(int on);      /* 0x483230 (src\sound\sound.c) */

#define MAX_CARS 6

typedef struct SURFROW {            /* 0x573978 / 0x573a28: a surface id's sounds (-1 none) */
    int rolling, hit, touch;
    int release;                    /* entering it lets the engine go (0x50ae60) */
} SURFROW;

/* 0x573978  the player's car_Surfaces channel, by surface id (0 default, 1 sand, 2 wet sand, 3 dune sand, 5
 * gravel, 6 asphalt, 7 wood, 8 stone, 9 metal, 10 water) */
static const SURFROW s_surfPlayer[11] = {
    {-1, -1, -1, 0}, {0, 5, -1, 0}, {1, 5, -1, 0}, {0, 5, -1, 1}, {-1, -1, -1, 0}, {4, 8, -1, 0},
    {15, 13, -1, 0}, {3, 7, 12, 0}, {9, 10, 11, 0}, {16, 14, 17, 0}, {2, 6, -1, 1}};
/* 0x573a28  the AI's carAI_Surfaces channel */
static const SURFROW s_surfAI[11] = {
    {-1, -1, -1, 0}, {-1, -1, -1, 0}, {-1, -1, -1, 0}, {-1, -1, -1, 1}, {-1, -1, -1, 0}, {-1, -1, -1, 0},
    {-1, -1, -1, 0}, {-1, -1, -1, 0}, {-1, 1, -1, 0}, {-1, 2, -1, 0}, {3, 0, -1, 1}};

typedef struct CARSND {
    int used;
    int player;                     /* the active car of player 1 (0x4870c0(0)) */
    CARPHYS *phys;
    SNDCHAN *chan[6];               /* car data + 0xe724 */
    CARSNDSTATE s;                  /* car data + 0xe780 */
    int logged[6];                  /* rebuild only: each channel's sound when last logged */
    ENGSET *live;                   /* rebuild only ([Sound] EngineSound): its recordings, analysed (engsnd.c) */
    ENGINE *eng;                    /* .. the live engine, once they are ready */
    SNDLIVE *voice;                 /* .. its voice in the mixer */
    int boostWas;                   /* .. the booster fired last frame */
    float airWas;                   /* rebuild only (SoundVariety): the last time in the air, s */
    float liveLog;
    int nTunnel;                    /* car data + 0xe73c the car_tunnel volumes (player cars) */
    MODOBJ *tunnel[16];             /* car data + 0xe740 */
} CARSND;

static CARSND s_car[MAX_CARS];
static MODOBJ *s_snch[12];          /* 0x14ee74c the player's channels' SNCH objects */
static MODOBJ *s_snchAI[2];         /* 0x14ee744 */
static int s_found;
static float s_pickTimer;           /* 0x14ee77c */

/* @ 0x509ab0  the car channels' SNCH objects in the database */
static void findChannels(void)
{
    static const char *const names[12] = {
        "car_motor", "car_motor_b", "car_motor_h", "car_motor_2", "car_motor_b_2", "car_motor_h_2",
        "car_suspension", "car_CDT&Boost", "car_Surfaces", "car_motor_ws", "car_motor_b_ws", "car_motor_h_ws"};
    MODOBJ *db = modGetDBRoot();
    int i, n = 0;
    for (i = 0; i < 12; i++)
        if ((s_snch[i] = modFindName(db, names[i], MOD_SNCH, 0)) != NULL)
            n++;
    if ((s_snchAI[0] = modFindName(db, "carAI_motor", MOD_SNCH, 0)) != NULL)
        n++;
    if ((s_snchAI[1] = modFindName(db, "carAI_Surfaces", MOD_SNCH, 0)) != NULL)
        n++;
    s_found = 1;
    logLevel(5, "CARSND: %i of 14 car sound channels found in the database\n", n);
}

/* @ 0x509cc0  a car's channels: the player's six by the car's model, any other car's two */
static const char *lookSound(const char *name, void *ctx)
{
    return modCarSoundName(*(const int *)ctx, name);
}

/* ---- rebuild only ([Sound] EngineSound, src\sound\engsnd.c): the live engine ----
 * The car's own recordings (whatever files its channels play: a mod's replacements and an added car's own sounds too)
 * in place of the state machine's motor, deceleration, wheel spin and booster sounds; the motor's end (`motor_off`), the
 * booster's end, the brake, hits, surfaces and jumps stay the channels'. Until the recordings are analysed (about 0.3 s
 * after the car is made, long before the start) and when they have no engine's pitch, the original's channels play. */
static void liveFree(CARSND *cs)
{
    sndLiveFree(cs->voice);
    cs->voice = NULL;
    engFree(cs->eng);
    cs->eng = NULL;
    engSetFree(cs->live);
    cs->live = NULL;
}

static void liveCreate(CARSND *cs, int racer)
{
    static const struct { signed char chan, idx, layer; } own[] = {
        {0, 0, EL_ON}, {0, 1, EL_ON}, {0, 2, EL_IDLE}, {0, 6, EL_REV}, {0, 4, EL_AIR}, {1, 0, EL_OFF}, {1, 1, EL_OFF},
        {1, 2, EL_OFF}, {5, 1, EL_SPIN}, {3, 4, EL_BOOST}}, ai[] = {{0, 0, EL_ON}};
    int n = cs->player ? (int)(sizeof(own) / sizeof(own[0])) : 1, i, k = 0;
    ENGSRC src[16];
    char key[512] = "";
    if (!g_modern.engineSound || !sfxOn())
        return;
    memset(src, 0, sizeof(src));
    for (i = 0; i < n; i++) {
        int c = cs->player ? own[i].chan : ai[i].chan, j = cs->player ? own[i].idx : ai[i].idx;
        const char *name = NULL;
        unsigned sig = 0;
        float dB = 0.0f;
        sndChannelFile(cs->chan[c], j, NULL, &sig, &dB, &name);
        if (!name)
            continue;
        src[k].layer = cs->player ? own[i].layer : ai[i].layer;
        src[k].name = name;
        src[k].size = (unsigned)(c << 8 | j);
        src[k++].dB = dB;
        _snprintf(key + strlen(key), sizeof(key) - strlen(key) - 1, "%s%s:%x", k > 1 ? "," : "", name, sig & 0xffffff);
    }
    if (!(cs->live = engSetFind(key))) {
        for (i = 0; i < k; i++) {
            int c = (int)(src[i].size >> 8), j = (int)(src[i].size & 0xff);
            src[i].size = 0;
            src[i].wave = sndChannelFile(cs->chan[c], j, &src[i].size, NULL, NULL, NULL);
        }
        cs->live = engSetMake(key, src, k);
        for (i = 0; i < k; i++)
            memFree((void *)src[i].wave);
    }
    if (sndCapOn())
        engSetWait(cs->live);       /* (a captured run is the same every time) */
    logLevel(5, "CARSND: car %i: the live engine from %i recording(s)%s\n", racer, k, cs->live ? "" : ": no room");
}

/* one frame of it: 1 while it stands in for the motor's channels */
static int liveFrame(CARSND *cs, int racer, float dt)
{
    CARSNDSTATE *s = &cs->s;
    CARPHYS *c = cs->phys;
    ENGIN in;
    float pos[3], roll = 0.0f, dB;
    int i;
    if (!cs->live)
        return 0;
    if (!cs->eng) {
        if (engSetReady(cs->live) != 1)
            return 0;
        if (!(cs->eng = engCreate(cs->live, (unsigned)racer + 1)) ||
            !(cs->voice = sndLiveCreate(engRender, cs->eng, cs->chan[0], !cs->player))) {
            liveFree(cs);
            return 0;
        }
        sndLiveSrc(cs->voice)->role = SFXR_ENGINE;
        sndChannelPlay(cs->chan[0], -1);        /* (the original's sounds fade out by their own rules) */
        if (cs->player) {
            sndChannelPlay(cs->chan[1], -1);
            sndChannelPlay(cs->chan[5], -1);
        }
    }
    memset(&in, 0, sizeof(in));
    in.speed = s->speed;
    for (i = 2; i < 4 && i < c->nWheels; i++) {     /* the driven wheels' own speed */
        float v = (float)fabs(c->w[i].roll + c->w[i].slip) * c->w[i].radius * 3.6f;
        if (v > roll)
            roll = v;
    }
    in.wheel = c->mode == 0 ? roll : s->speed;
    in.air = s->airborne;
    in.brake = s->braking;
    if (cs->player) {
        in.on = s->engineOn;
        if (s->running) {
            if (s->forw)
                in.throttle = c->ctrl[CTRL_FORW].value;
            if (s->back && !s->forw)
                in.throttle = c->ctrl[CTRL_BACK].value;
            in.throttle = (s->forw || s->back) && in.throttle < 0.05f ? 1.0f : in.throttle;    /* (a key has no value) */
        }
        in.reverse = s->back && !s->forw && c->gear < 0;
        in.boost = s->boosting;
        in.spin = s->spin ? 1.0f : 0.0f;
        dB = 0.0f;                  /* (the channel's volume, -5 dB in water, comes with the voice) */
        sndLiveSet(cs->voice, 1, dB, NULL);
        if (s->engineChanged && !s->engineOn)
            sndChannelPlay(cs->chan[0], 3);     /* `motor_off` */
        else if (s->engineOn && sndChannelPlaying(cs->chan[0]))
            sndChannelStopNow(cs->chan[0]);
    } else {
        /* an AI car's throttle is not known (it follows a recorded path): from its change of speed */
        float a = dt > 1e-5f ? (s->speed - s->prevSpeed) / dt : 0.0f;
        in.on = s->running && s->speed >= 2.0f;     /* (0x50a720) */
        in.throttle = a > 4.0f ? 1.0f : a < -8.0f ? 0.0f : 0.35f + 0.65f * (a + 8.0f) / 12.0f;
        mtxGetPos(c->inst->matrix, pos);
        sndLiveSet(cs->voice, 1, -4.0f, pos);     /* (four of them at the start line drown the own engine at 0 dB) */
    }
    engControl(cs->eng, &in, dt);
    {   /* rebuild only, the test aid RCCARSRE_ENGLOG=<file.csv>: what the engine does, every frame */
        static FILE *f;
        static int tried;
        if (!tried) {
            const char *e = getenv("RCCARSRE_ENGLOG");
            tried = 1;
            if (e && *e && (f = fopen(e, "w")) != NULL)
                fprintf(f, "t,car,speed,wheel,throttle,air,boost,rev,spin,brake,gear,freq,load,idle,on,off,reverse,wspin,wboost,wair\n");
        }
        if (f) {
            ENGINFO n;
            engInfo(cs->eng, &n);
            fprintf(f, "%.3f,%i,%.2f,%.2f,%.2f,%i,%i,%i,%.0f,%i,%i,%.2f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n",
                    (double)sndCapClock() * 0.001, racer, in.speed, in.wheel, in.throttle, in.air, in.boost, in.reverse, in.spin,
                    in.brake, n.gear, n.freq, n.load, n.gain[EL_IDLE], n.gain[EL_ON], n.gain[EL_OFF], n.gain[EL_REV],
                    n.gain[EL_SPIN], n.gain[EL_BOOST], n.gain[EL_AIR]);
        }
    }
    return 1;
}

void carSndCreate(int racer, int player, CARPHYS *phys, int look)
{
    CARSND *cs;
    int idx[6], n, i, sm;
    MODOBJ **tab;
    if (racer < 0 || racer >= MAX_CARS || !phys)
        return;
    if (!s_found)
        findChannels();
    cs = &s_car[racer];
    liveFree(cs);
    for (i = 0; i < 6; i++)
        sndChannelDestroy(cs->chan[i]);
    memset(cs, 0, sizeof(*cs));
    cs->used = 1;
    cs->player = player;
    cs->phys = phys;
    for (i = 0; i < 6; i++)
        cs->logged[i] = -1;
    if (player) {
        if (phys->model < 0 || phys->model > 2)
            return;
        sm = modCarSoundModel(look, phys->model);   /* (modern added cars: sound = another game car's set) */
        if (sm != phys->model)
            logLevel(5, "CARSND: car %i sounds as car %i (its mod's sound setting)\n", racer, sm + 1);
        idx[0] = sm;
        idx[1] = 3 + sm;
        idx[2] = 6;
        idx[3] = 7;
        idx[4] = 8;
        idx[5] = 9 + sm;
        n = 6;
        tab = s_snch;
    } else {
        idx[0] = 0;
        idx[1] = 1;
        n = 2;
        tab = s_snchAI;
    }
    if (player) {                               /* 0x509e2c: the player's car_tunnel volumes (0x481c40, at most 16;
                                                 * the original collects them after the channels, here first, for
                                                 * the switch below) */
        cs->nTunnel = volFindByPrefix("car_tunnel", 16, cs->tunnel);
        logLevel(5, "CARSND: car %i: %i car_tunnel volume(s)%s\n", racer, cs->nTunnel,
                 cs->nTunnel && g_modern.tunnelReverb ? " ([Restored] TunnelReverb: its channels take the reverb)" : "");
    }
    sndChannelNameMap(lookSound, &look);        /* (modern added cars: sounds = {..} of the car's mod) */
    for (i = 0; i < n; i++) {
        if (tab[idx[i]] && player && cs->nTunnel > 0 && g_modern.tunnelReverb)
            cs->chan[i] = sndChannelCreateFx(tab[idx[i]], CARSND_TUNNEL_FX);    /* (rebuild only, see the header) */
        else if (tab[idx[i]])
            cs->chan[i] = sndChannelCreate(tab[idx[i]]);
        if (!cs->chan[i])
            logErr("some car sound can't be load to memory");
        else
            logLevel(5, "CARSND: car %i channel %i %s, %i sound(s)\n", racer, i, sndChannelName(cs->chan[i]),
                     sndChannelCount(cs->chan[i]));
    }
    sndChannelNameMap(NULL, NULL);
    liveCreate(cs, racer);
}

/* @ 0x509e60 (every car) / 0x509ca0 */
void carSndFreeAll(void)
{
    int r, i;
    for (r = 0; r < MAX_CARS; r++) {
        liveFree(&s_car[r]);
        for (i = 0; i < 6; i++)
            sndChannelDestroy(s_car[r].chan[i]);
        memset(&s_car[r], 0, sizeof(s_car[r]));
    }
    memset(s_snch, 0, sizeof(s_snch));
    memset(s_snchAI, 0, sizeof(s_snchAI));
    s_found = 0;
}

/* @ 0x50b810  the car's speed in km/h */
static float speedKmh(const CARPHYS *c)
{
    const float *v = c->rb.vel;
    return (float)(sqrt((double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2]) * 3.6);
}

/* ---- the state (0x50ae60) ---- */

/* (modern EngineFollowsThrottle, added 2026-12-10 at the user's report: "at about 5 km/h on a lightly pressed
 * controller it sounds as if I raced at full throttle") the original's engine has no pitch: a throttle key enters
 * the acceleration recording at its speed band's point and lets it run on to the full-revs loop, which fits a
 * keyboard's full throttle; a partly pressed analogue throttle (under 0.9) accelerates the car much slower than the
 * recording. Then the recording is kept to the car's speed: entered anew at the speed's point (between the bands'
 * entries, linear) when it ran SND_AHEAD_MS past it, or when the full-revs loop plays below the last band. */
#define SND_PART_THROTTLE 0.9f
#define SND_AHEAD_MS 900

static int partThrottle(const CARPHYS *c)
{
    if (c->ctrl[CTRL_FORW].flags & 1)
        return c->ctrl[CTRL_FORW].value < SND_PART_THROTTLE;
    if (c->ctrl[CTRL_BACK].flags & 1)
        return c->ctrl[CTRL_BACK].value < SND_PART_THROTTLE;
    return 0;
}

static int accelPosAt(float kmh)
{
    int i;
    if (kmh <= g_carSndSpeedBands[0])
        return g_carSndAccelEntry[0];
    for (i = 1; i < 4; i++)
        if (kmh < g_carSndSpeedBands[i]) {
            float f = (kmh - g_carSndSpeedBands[i - 1]) / (g_carSndSpeedBands[i] - g_carSndSpeedBands[i - 1]);
            return g_carSndAccelEntry[i - 1] + (int)(f * (float)(g_carSndAccelEntry[i] - g_carSndAccelEntry[i - 1]));
        }
    return g_carSndAccelEntry[3];
}

static void soundState(CARSND *cs, int running, float dt)
{
    CARSNDSTATE *s = &cs->s;
    CARPHYS *c = cs->phys;
    float sph[15][4], minDist = 2e6f, slip, slip3;
    int surf[6] = {0, 0, 0, 0, 0, 0}, nWheel = 0, nBody = 0, i, prevSurf, wasAir;
    s->prevSpeed = s->speed;
    s->speed = speedKmh(c);
    s->running = running;
    s->forw = (int)(c->ctrl[CTRL_FORW].flags & 1);
    s->back = (int)(c->ctrl[CTRL_BACK].flags & 1);
    s->jump = (int)(c->ctrl[CTRL_JUMP].flags & 1);
    if (s->prevSpeed <= s->speed)
        s->fallTime = 0.0f;
    else
        s->fallTime = dt + s->fallTime;
    s->prevState = s->state;
    s->braking = c->brake && s->speed > 1.0f;
    s->boosting = c->boost.firing && s->speed > 0.5f && (s->prevState == 2 || s->prevState == 1);
    if (c->hitCar) {                            /* 0x533b00 sets +0xe7f0 on both cars */
        s->evCar = 1;
        c->hitCar = 0;
    }
    if (c->hitObject) {                         /* 0x5344b0 / 0x534660 / 0x534b40 / 0x5349f0 set +0xe7f4 */
        s->evObject = 1;
        c->hitObject = 0;
    }
    if (c->hitShot) {                           /* 0x5086d0 sets +0xe7fc (a bullet hit, src\game\burst.c) */
        s->evBullet = 1;
        c->hitShot = 0;
    }

    /* the contacts */
    s->hitSurf = 0;
    if (s->hitCool < 1e-6f) {
        int summary[3];
        summary[0] = c->hitLog.surface;         /* 0x501700: the log's copy */
        summary[1] = c->hitLog.hit;
        memcpy(&summary[2], &c->hitLog.speed, 4);
        nWheel = c->hitLog.nWheel;
        nBody = c->hitLog.nBody;
        carSndTakeHit(s, summary);
    } else
        s->hitCool = s->hitCool - dt;
    carPhysHitLogClear(c);                      /* (0x4f7010 empties it before the next frame's steps) */

    /* the wheels: the ground under each (0x501990 with the radius as the margin) and its surface */
    carPhysSpheres(c, sph);
    for (i = 0; i < c->nWheels && i < 6; i++) {
        float r = c->w[i].radius, extra = r < 0.006f ? 0.006f : r;
        COLLHIT h;
        if (collSphere(g_scene, sph[i], sph[i][3] + extra, COLLQ_NO_INST, 0.0f, 0.0f, 1, &h) > 0) {
            if (h.dist <= minDist)
                minDist = h.dist;
            if (h.dist < r + 0.006f)
                surf[i] = carPhysSurfaceAt(h.obj, h.face);
        } else if (r + r <= minDist)
            minDist = r + r;
    }
    /* 0x50b09c: 0x531c80 per wheel: in water -> the distance 0, the surface at least 10 */
    for (i = 0; i < c->nWheels && i < 6; i++)
        if (carPhysWaterRec(c, i, NULL)) {
            minDist = 0.0f;
            if (surf[i] <= 10)
                surf[i] = 10;
        }
    prevSurf = s->surface;
    s->surface = 0;
    for (i = 0; i < c->nWheels && i < 6; i++)
        if (s->surface <= surf[i])
            s->surface = surf[i];
    s->surfChanged = prevSurf != s->surface;
    wasAir = s->airborne;
    if (wasAir && s->surface && !s->hitSurf && s->hitCool < 1e-6f && nBody == 0 && nWheel == 0) {
        s->hitSurf = s->surface;                /* the landing's thump */
        s->hitKind = 1;
        s->hitSpeed = 17.5f;
    }
    if (s->hitSurf)
        s->hitCool = 1.0f;
    s->airborne = !((minDist <= 0.09f && !wasAir) || s->surface != 0);
    s->landed = 0;
    s->tookOff = 0;
    if (wasAir != s->airborne) {
        if (!s->airborne) {
            if (s->surface != 10)
                s->landed = 1;
        } else
            s->tookOff = 1;
    }
    s->evSurface = s->hitSurf && s->hitKind && s->hitSpeed > 20.0f;
    s->bodyInWater = carPhysWaterRec(c, c->nWheels, NULL);      /* 0x50b20d: the body's record */

    /* the engine's state machine */
    s->tAccel = dt + s->tAccel;
    s->tDecel = dt + s->tDecel;
    s->tIdle = dt + s->tIdle;
    if (s->speed >= 1.0f) {
        if ((!s->forw && !s->back) || s->braking || s->evCar || s->evObject || s->hitSurf ||
            (s->surfChanged && s->surface >= 0 && s->surface < 11 && s_surfPlayer[s->surface].release)) {
            if (s->speed >= 2.0f) {
                if (s->prevState == 2 || s->prevState == 1) {
                    /* (0x149a710 & 0x200) == 0 || tDecel > 3: interim, the flag is taken as clear */
                    s->state = 3;
                    s->tDecel = 0.0f;
                } else
                    s->state = 4;
            } else {
                s->state = 0;
                s->tIdle = 0.0f;
            }
        } else if (s->prevState == 2 || s->prevState == 1)
            s->state = 2;
        else if (s->tAccel > 0.33f) {
            s->state = 1;
            s->tAccel = 0.0f;
        }
    } else if ((!s->forw && !s->back) || s->tIdle > 0.3f) {
        s->state = 0;
        s->tIdle = 0.0f;
    }
    s->engineChanged = 0;
    if (!s->engineOn) {
        s->idleTime = 0.0f;
        if (s->state != 0 && s->state != 4) {
            s->engineOn = 1;
            s->engineChanged = 1;
        }
    } else if (s->state == 0) {
        s->idleTime = dt + s->idleTime;
        if (s->idleTime > 4.0f) {
            s->engineOn = 0;
            s->engineChanged = 1;
        }
    } else
        s->idleTime = 0.0f;

    /* the wheel spin: the rear wheels slipping at low speed */
    slip = (float)carSndWheelSlip(c->w[2].roll, c->w[2].rollTarget, c->w[2].slip);
    slip3 = (float)carSndWheelSlip(c->w[3].roll, c->w[3].rollTarget, c->w[3].slip);
    if (slip3 > slip)
        slip = slip3;
    s->spin = 0;
    if (c->brake || s->speed > 5.0f || slip <= 0.45f)
        s->spinTime = 0.0f;
    else {
        s->spinTime = dt + s->spinTime;
        if (s->spinTime > 0.3f)
            s->spin = s->forw || s->back;
        /* (modern EngineFollowsThrottle, see sndEngine) a partly pressed analogue throttle is no wheel-spin howl:
         * the physics shows the wheels spinning from 0.3 throttle on (carphys.c), the sound wants nearly full */
        if (s->spin && g_modern.engineFollowsThrottle && partThrottle(c))
            s->spin = 0;
    }
    if (cs->player) {                           /* 0x50ae60 end: the car's position in one of its car_tunnel
                                                 * volumes (0x40cbb0, 0x481cd0) */
        float pos[3];
        int was = s->tunnel, at;
        mtxGetPos(c->inst->matrix, pos);
        s->tunnel = 0;
        at = volIndexAtPoint(pos, cs->nTunnel, cs->tunnel);
        if (at != -1)
            s->tunnel = 1;
        if (s->tunnel != was)                   /* (rebuild only: the log) */
            logLevel(5, "CARSND: car %i %s car_tunnel volume %s at %.1f %.1f %.1f\n", (int)(cs - s_car),
                     s->tunnel ? "enters" : "leaves", s->tunnel ? cs->tunnel[at]->name : "", pos[0], pos[1], pos[2]);
    }
}

/* ---- the channels' callbacks ---- */

static void waterVolume(const CARSNDSTATE *s, SNDCHAN *ch)
{
    sndChannelSetVolume(ch, s->bodyInWater ? -5.0f : 0.0f);
}

/* @ 0x50a410  the engine (the player's channel 0, 7 sounds: 0 accel, 1 engine, 2 idle, 3 off, 4 flying, 5 flying
 * end, 6 reverse) */
static void sndEngine(CARSND *cs, SNDCHAN *ch, const SURFROW *tab)
{
    CARSNDSTATE *s = &cs->s;
    SNDENTRY *a, *r, *e, *fe;
    int band;
    (void)tab;
    waterVolume(s, ch);
    if (!s->engineChanged) {
        if (!s->engineOn)
            return;
    } else if (!s->engineOn) {
        sndChannelPlay(ch, 3);
        return;
    }
    if (s->running) {
        a = sndChannelSound(ch, 0);
        r = sndChannelSound(ch, 6);
        e = sndChannelSound(ch, 1);
        if (!a || !e || !r)
            return;
        if (!s->airborne) {
            if (sndChannelIsPlaying(ch, 4)) {   /* back on the ground */
                fe = sndChannelSound(ch, 5);
                if (s->state == 2) {
                    a->fadeOut = 0;
                    band = carSndSpeedBand(s->speed);
                    a->start = g_carSndAccelEntry[band];
                    r->fadeOut = 0;
                    band = carSndSpeedBand(s->speed);
                    r->start = g_carSndReverseEntry[band];
                    e->fadeOut = 0;
                }
                if (fe)
                    fe->next = 0;
                sndChannelPlay(ch, 5);
                return;
            }
            if (sndChannelIsPlaying(ch, 5))
                return;
        } else if (sndChannelIsPlaying(ch, 4))
            return;
        s->accelPos = sndChannelIsPlaying(ch, 0) ? (int)sndChannelElapsed(ch) : 0;
        if (s->state == 2 && !s->back && !s->airborne && g_modern.engineFollowsThrottle && partThrottle(cs->phys)) {
            int want = accelPosAt(s->speed);    /* (modern EngineFollowsThrottle, see partThrottle) */
            if ((sndChannelIsPlaying(ch, 0) && s->accelPos > want + SND_AHEAD_MS) ||
                (sndChannelIsPlaying(ch, 1) && want < g_carSndAccelEntry[3] - SND_AHEAD_MS)) {
                a->fadeOut = 0;
                a->start = want;
                e->fadeOut = 0;
                sndChannelStopNow(ch);
                sndChannelPlay(ch, 0);
                return;
            }
        }
        if (s->state == 1) {
            a->fadeOut = 0;
            band = carSndSpeedBand(s->speed);
            a->start = g_carSndAccelEntry[band];
            r->fadeOut = 0;
            band = carSndSpeedBand(s->speed);
            r->start = g_carSndReverseEntry[band];
            e->fadeOut = 0;
            sndChannelPlay(ch, s->back ? 6 : 0);
            return;
        }
        if (s->state == 2) {
            if (s->airborne && 20.0f < s->speed)
                sndChannelPlay(ch, 4);
            else
                sndChannelPlay(ch, 1);
            return;
        }
        if (s->state == 3) {
            a->fadeOut = 1000;
            r->fadeOut = 1000;
            e->fadeOut = 1000;
        }
    }
    sndChannelPlay(ch, 2);
}

/* @ 0x50a650  the deceleration (the player's channel 1, 3 sounds) */
static void sndDecel(CARSND *cs, SNDCHAN *ch, const SURFROW *tab)
{
    CARSNDSTATE *s = &cs->s;
    int band;
    (void)tab;
    waterVolume(s, ch);
    if (!s->running) {
        sndChannelPlay(ch, -1);
        return;
    }
    if (s->speed < 3.0f)
        sndChannelPlay(ch, -1);
    if (s->state == 3) {
        if (s->speed < 5.0f) {
            sndChannelPlay(ch, 2);
            return;
        }
        band = carSndAccelBand(s->accelPos);
        if (band == 0)
            sndChannelPlay(ch, 0);
        else if (band > 0 && band < 4)
            sndChannelPlay(ch, 1);
    } else if (s->state != 4)
        sndChannelPlay(ch, -1);
}

/* @ 0x50a720  an AI car's engine (channel 0, 1 sound) */
static void sndEngineAI(CARSND *cs, SNDCHAN *ch, const SURFROW *tab)
{
    CARSNDSTATE *s = &cs->s;
    (void)tab;
    waterVolume(s, ch);
    if (!s->running || s->speed < 2.0f) {
        sndChannelPlay(ch, -1);
        return;
    }
    sndChannelPlay(ch, 0);
}

/* @ 0x50a790  collisions, the brake and the booster (the player's channel 3, 7 sounds: 0 car, 1 object, 2
 * surface, 3 brake, 4 boost, 5 boost end, 6 bullet) */
static void sndCollideBoost(CARSND *cs, SNDCHAN *ch, const SURFROW *tab)
{
    CARSNDSTATE *s = &cs->s;
    SNDENTRY *b;
    (void)tab;
    if (!s->running) {
        sndChannelPlay(ch, -1);
        return;
    }
    if (s->evBullet) {
        sndChannelPlay(ch, 6);
        s->evBullet = 0;
        return;
    }
    if (s->evCar) {
        padHitCarSound(cs->phys, ch, 0, PADHS_CAR);     /* (modern) PadSpeaker, also below */
        sndChannelPlay(ch, 0);
        s->evCar = 0;
        return;
    }
    if (s->evObject) {
        padHitCarSound(cs->phys, ch, 1, PADHS_OBJECT);
        sndChannelPlay(ch, 1);
        s->evObject = 0;
        return;
    }
    if (s->evSurface) {
        padHitCarSound(cs->phys, ch, 2, PADHS_LEVEL);
        sndChannelPlay(ch, 2);
        s->evSurface = 0;
        return;
    }
    if (cs->eng) {                              /* (rebuild only: the live engine plays the booster itself, its end here) */
        if (cs->boostWas && !s->boosting && !sndChannelPlaying(ch)) {
            cs->boostWas = 0;
            sndChannelPlay(ch, 5);
            return;
        }
        cs->boostWas = s->boosting;
    } else if (!s->boosting) {
        if (sndChannelIsPlaying(ch, 4)) {
            sndChannelPlay(ch, 5);
            return;
        }
    } else if (!sndChannelPlaying(ch) || sndChannelIsPlaying(ch, 5)) {
        b = sndChannelSound(ch, 4);
        if (b)
            b->start = s->accelPos;             /* the boost recording runs in step with the acceleration */
        sndChannelPlay(ch, 4);
        return;
    }
    if (s->braking)
        sndChannelPlay(ch, 3);
    else if (sndChannelIsPlaying(ch, 3))
        sndChannelPlay(ch, -1);
}

/* @ 0x50a8c0  the jump and the landing (the player's channel 2, 3 sounds: 0 flying, 1 landing, 2 flying2) */
static void sndSuspension(CARSND *cs, SNDCHAN *ch, const SURFROW *tab)
{
    CARSNDSTATE *s = &cs->s;
    (void)tab;
    if (!s->running) {
        sndChannelPlay(ch, -1);
        return;
    }
    if (!s->airborne && cs->airWas > 0.0f)      /* (rebuild only: SoundVariety, a longer flight lands harder) */
        sndChannelStrength(ch, 0.25f + cs->airWas * 1.1f);
    cs->airWas = s->airborne ? cs->phys->noWheelTime : 0.0f;
    if (s->tookOff)
        sndChannelPlay(ch, s->jump ? 0 : 2);
    else if (s->landed)
        sndChannelPlay(ch, 1);
}

/* the volume ramps of 0x50a940, dB */
static float hitVolume(float speed)             /* -5 .. 0 over 1 .. 35 km/h */
{
    if (speed < 1.0f)
        return -5.0f;
    if (35.0f < speed)
        return 0.0f;
    return (speed - 1.0f) * 0.14705883f - 5.0f;
}

static float rollVolume(float speed)            /* -20 .. 0 over 0.5 .. 35 km/h */
{
    if (speed < 0.5f)
        return -20.0f;
    if (35.0f < speed)
        return 0.0f;
    return (speed - 0.5f) * 0.5797101f - 20.0f;
}

static float waterVolumeRamp(float speed)       /* -10 .. 0 over 0.5 .. 15 km/h */
{
    if (speed < 0.5f)
        return -10.0f;
    if (15.0f < speed)
        return 0.0f;
    return (speed - 0.5f) * 0.6896552f - 10.0f;
}

/* @ 0x50a940  the surfaces: a hit or a touch of the contact's surface, else (when none of those plays) the
 * rolling loop of the wheels' surface (the player's channel 4 with 0x573978, 18 sounds; the AI's channel 1 with
 * 0x573a28, 4 sounds) */
static void sndSurface(CARSND *cs, SNDCHAN *ch, const SURFROW *tab)
{
    CARSNDSTATE *s = &cs->s;
    SNDENTRY *e;
    int i, idx;
    if (!s->running) {
        sndChannelPlay(ch, -1);
        return;
    }
    if (s->hitSurf < 0 || s->hitSurf > 10 || s->surface < 0 || s->surface > 10)   /* (the rebuild's guard) */
        return;
    if (s->hitKind && s->hitSurf && 1.0f < s->hitSpeed && 1.0f < s->speed && (idx = tab[s->hitSurf].hit) != -1) {
        if ((e = sndChannelSound(ch, idx)) != NULL)
            e->volume = hitVolume(s->hitSpeed);
        padHitCarSound(cs->phys, ch, idx, PADHS_LEVEL);
        sndChannelPlay(ch, idx);
        return;
    }
    if (!s->hitKind && s->hitSurf && 1e-6f < s->hitSpeed && 1.0f < s->speed &&
        (idx = tab[s->hitSurf].touch) != -1) {
        if ((e = sndChannelSound(ch, idx)) != NULL)
            e->volume = hitVolume(s->hitSpeed);
        padHitCarSound(cs->phys, ch, idx, PADHS_LEVEL);
        sndChannelPlay(ch, idx);
        return;
    }
    for (i = 0; i < 11; i++) {                  /* a hit / touch sound plays on */
        if (tab[i].hit != -1 && sndChannelIsPlaying(ch, tab[i].hit))
            return;
        if (tab[i].touch != -1 && sndChannelIsPlaying(ch, tab[i].touch))
            return;
    }
    if (!s->surface || s->speed < 2.0f || (idx = tab[s->surface].rolling) == -1) {
        sndChannelPlay(ch, -1);
        return;
    }
    if ((e = sndChannelSound(ch, idx)) != NULL)
        e->volume = s->surface != 10 ? rollVolume(s->speed) : waterVolumeRamp(s->speed);
    sndChannelPlay(ch, idx);
}

/* @ 0x50adf0  the wheel spin (the player's channel 5, 3 sounds: 0 accel, 1 engine (queued), 2 decel) */
static void sndWheelSpin(CARSND *cs, SNDCHAN *ch, const SURFROW *tab)
{
    int p0 = sndChannelIsPlaying(ch, 0), p1 = sndChannelIsPlaying(ch, 1);
    (void)tab;
    if (!cs->s.spin) {
        if (p0 || p1)
            sndChannelPlay(ch, 2);
    } else if (!p0 && !p1) {
        sndChannelPlay(ch, 0);
        sndChannelPlay(ch, 1);
    }
}

/* @ 0x50a380  a channel of the car, when it exists and has the expected count of sounds: a 3D one is moved
 * (0x4947b0), a channel with the FX flag asks for the reverb preset 0xe inside a car_tunnel volume, else none
 * (0x494190), then its callback */
static void channel(CARSND *cs, int slot, int nSounds, int is3D, const float *pos, const float *front,
                    const float *vel, void (*cb)(CARSND *, SNDCHAN *, const SURFROW *), const SURFROW *tab)
{
    SNDCHAN *ch = cs->chan[slot];
    if (!ch || sndChannelCount(ch) != nSounds)
        return;
    if (is3D)
        sndChannelSetPos(ch, pos, vel, front);
    if (sndChannelHasFx(ch))
        sndChannelSetFx(ch, cs->s.tunnel ? CARSND_TUNNEL_FX : -1);
    if (cb)
        cb(cs, ch, tab);
}

/* rebuild only: a log line when a channel's sound changed */
static void logChanges(CARSND *cs, int racer)
{
    static const char *const states[5] = {"idle", "accelerate", "driving", "decelerate", "coast"};
    int i, cur;
    for (i = 0; i < 6; i++) {
        if (!cs->chan[i])
            continue;
        cur = sndChannelCurrent(cs->chan[i]);
        if (cur == cs->logged[i])
            continue;
        cs->logged[i] = cur;
        logLevel(5, "CARSND: car %i %s: %s (engine %s, %.1f km/h, surface %i%s)%s\n", racer,
                 sndChannelName(cs->chan[i]), cur < 0 ? "stops" : sndChannelSoundName(cs->chan[i], cur),
                 states[cs->s.state >= 0 && cs->s.state < 5 ? cs->s.state : 0], cs->s.speed, cs->s.surface,
                 cs->s.airborne ? ", in the air" : "",
                 cur < 0 ? "" : sndChannelHeard(cs->chan[i]) ? ", heard (a buffer)" : ", NOT heard (no buffer)");
    }
}

/* rebuild only ([Sound] EngineSound): the motor's channel only carries the volume (quieter with the body in water) */
static void liveChannel(CARSND *cs, SNDCHAN *ch, const SURFROW *tab)
{
    (void)tab;
    waterVolume(&cs->s, ch);
}

/* @ 0x50a160  a car's sound frame */
static void carFrame(CARSND *cs, int racer, int running, float dt)
{
    static const float zero[3] = {0.0f, 0.0f, 0.0f};    /* 0x70c998 */
    int live;
    if (!cs->s.audible) {
        memset(&cs->s, 0, sizeof(cs->s));
        if (cs->voice)
            sndLiveSet(cs->voice, 0, 0.0f, NULL);
        return;
    }
    soundState(cs, running, dt);
    live = liveFrame(cs, racer, dt);            /* (rebuild only: [Sound] EngineSound) */
    if (cs->player) {
        float at[3];
        mtxGetPos(cs->phys->inst->matrix, at);
        sfxCar(racer, at);                      /* (rebuild only: [Sound] SoundSpaces) */
        if (racer == 0)
            sfxTunnel(cs->s.tunnel);
    }
    if (!cs->player) {
        float pos[3], front[3];
        mtxGetPos(cs->phys->inst->matrix, pos);
        mtxGetAxisZ(cs->phys->inst->matrix, front);
        channel(cs, 0, 1, 1, pos, front, cs->phys->rb.vel, live ? liveChannel : sndEngineAI, NULL);
        channel(cs, 1, 4, 1, pos, front, cs->phys->rb.vel, sndSurface, s_surfAI);
    } else {
        channel(cs, 0, 7, 0, zero, zero, zero, live ? liveChannel : sndEngine, NULL);
        channel(cs, 4, 18, 0, zero, zero, zero, sndSurface, s_surfPlayer);
        channel(cs, 3, 7, 0, zero, zero, zero, sndCollideBoost, NULL);
        channel(cs, 2, 3, 0, zero, zero, zero, sndSuspension, NULL);
        channel(cs, 1, 3, 0, zero, zero, zero, live ? NULL : sndDecel, NULL);
        channel(cs, 5, 3, 0, zero, zero, zero, live ? NULL : sndWheelSpin, NULL);
    }
    logChanges(cs, racer);
}

static void silence(CARSND *cs)
{
    cs->s.audible = 0;
    if (cs->chan[0])
        sndChannelPlay(cs->chan[0], -1);
    if (cs->chan[1])
        sndChannelPlay(cs->chan[1], -1);
}

/* @ 0x4870f0  the distance of player 1's car and a car (2e6 without one) */
static float playerDistance(const CARSND *cs)
{
    float a[3], b[3], x, y, z;
    int i;
    for (i = 0; i < MAX_CARS; i++)
        if (s_car[i].used && s_car[i].player && s_car[i].phys->inst)
            break;
    if (i == MAX_CARS)
        return 2e6f;
    mtxGetPos(cs->phys->inst->matrix, a);
    mtxGetPos(s_car[i].phys->inst->matrix, b);
    x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return (float)sqrt(x * x + y * y + z * z);
}

/* @ 0x509ea0  which cars sound this frame, and the ground noise (on while the player is not faster than 5 km/h) */
static void selectAudible(float dt)
{
    CARSND *chosen = NULL;
    float best = 10.0f, d;
    int quality = 0, noise = 1, r, all = g_modern.engineSound;
    cfgGetInt("Sound", "SoundQuality", &quality);
    /* rebuild only ([Sound] EngineSound=1; 2026-12-29, the user: "the demo cars have no sound"): the original chooses by the
     * distance to the player's car, so the demo race, which has none, is silent. Here all its cars sound; each channel's own
     * maximum distance to the camera cuts them */
    for (r = 0; r < MAX_CARS; r++)
        if (s_car[r].used && s_car[r].player)
            all = 0;
    for (r = 0; r < MAX_CARS; r++) {
        CARSND *cs = &s_car[r];
        if (!cs->used || !cs->phys->inst)
            continue;
        cs->s.quality = quality;
        if (cs->player) {
            cs->s.audible = 1;
            if (5.0f < speedKmh(cs->phys))
                noise = 0;
        } else if (quality == 0)
            cs->s.audible = 0;
        else if (all)
            cs->s.audible = 1;
        else if (quality == 1) {
            if (s_pickTimer <= 0.0f) {
                d = playerDistance(cs);
                if (best <= d)
                    silence(cs);
                else {
                    if (chosen)
                        silence(chosen);
                    best = d;
                    chosen = cs;
                    if (!cs->s.audible) {
                        cs->s.audible = 1;
                        s_pickTimer = 3.0f;
                    }
                }
            } else
                s_pickTimer = s_pickTimer - dt;
        } else if (quality == 2) {
            if (best <= playerDistance(cs))
                silence(cs);
            else
                cs->s.audible = 1;
        }
    }
    soundGroundNoise(noise);
}

/* the frame of the cars' sounds: the selection, then every car (see the header's first interim note); running:
 * bit r set = racer r's controller is in state 1 */
void carSndFrame(int running, float dt)
{
    int r;
    LARGE_INTEGER t0, t1;
    if (sndDiag())
        t0.QuadPart = platCounter();
    selectAudible(dt);
    for (r = 0; r < MAX_CARS; r++)
        if (s_car[r].used && s_car[r].phys->inst)
            carFrame(&s_car[r], r, (running >> r) & 1, dt);
    if (sndDiag()) {                            /* rebuild only (RCCARSRE_SNDDIAG): this call's time, once a second */
        static LARGE_INTEGER freq;
        static double sum;
        static int frames;
        if (!freq.QuadPart)
            freq.QuadPart = platCounterFreq();
        t1.QuadPart = platCounter();
        sum += (double)(t1.QuadPart - t0.QuadPart) * 1e6 / (double)freq.QuadPart;
        if (++frames >= 200) {
            logLevel(5, "SNDDIAG: cars' sound frame %.1f us a frame\n", sum / frames);
            sum = 0.0;
            frames = 0;
        }
    }
}
