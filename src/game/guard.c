/* The Guard class ('GUAM' 0x51a540, registered by 0x4a37a0 with priority 0x3e; its FourCC 0x4755414d reads "MAUG"
 * in memory): the soldier of beach_4 (1), country_4 (2), urban_1 (2) and urban_2 (1). He stands at his INST's place
 * and is shown only while a racing car is inside the INST's EVOL visibilityVolume. His watcher (0x535890: volume A
 * visibilityVolume, volume B guardVolume, watch times 0.15 / 1.25 s, twice, 45 degrees) picks a car in
 * guardVolume: a car within 0.8 (x / z) and 0.6 (y) is kicked (the People's 0x5110b0 / 0x5115e0, their 'GUAM'
 * branches: "kick" between 0.65 and 1.0 s of the sequence, 4 along / 7 up, the chat line 0x4e87); else he turns
 * to the car at 360 degrees per second ("stand"), and when a watch time is up he shoots ("shoot" once, then
 * "stand"). His two spheres (0.2 at his feet and 0.2 higher) take the cars: a car faster than 10 km/h gets
 * "Great hit!" (player's car, 2 s apart) and every car is answered like a level contact; the guard does not move.
 * Read from the disassembly 0x51a4c0 - 0x51affc, 0x5110b0 - 0x511355, 0x5115e0 - 0x5117fc, 0x534660 - 0x5347dd and
 * the decompiles of the same functions.
 *
 * Rebuilt: the handler 0x51a540, the spheres 0x51a4c0, the class's init 0x51a7a0 (0x51ac10 settings, 0x51ad00 the
 * transition table 0x51ae90), create 0x51a7e0, destroy 0x51a900, init 0x51a940 (0x51ad20 the sequences, 0x51aec0
 * the play table), term 0x51aa30, the tick 0x51aa50 / 0x51aac0, the animation 0x51ada0 / 0x51af00 / 0x51af60 /
 * 0x51af80 / 0x51afa0 / 0x51afb0 / 0x51ae60 / 0x51ae80, the 'GUAM' branches of 0x5110b0 / 0x5115e0 and the
 * response 0x534660; the turn 0x510bb0 is people.c's.
 *
 * Interim (not rebuilt):
 *  - the handler is not the original's dispatch table; the game's post procedure part is lvlObjPost (lvlobj.c);
 * The shot (watch result 3, state 0x20) is the message 0x261 to the burst manager 'BRMN' (src\game\burst.c) with
 * the guard's place 1.5 higher and the car; the create calls the manager's 0x52d6e0. The original sends it at once,
 * whatever "shoot" shows (it cannot restart while it plays: a burst 1.25 s after the last comes while the gun goes
 * down); modern [Fixes] GuardShotSync=1 (guardAimReady / guardAimStep) fires only in "shoot"'s aiming pose.
 * Interim (not rebuilt), further:
 *  - (rebuilt 2026-11-15, the network game: a client's copy 0x4a0b90, the host's + 0x1c, the kick of a remote car
 *    0x4f34e0; the component in src\net\netobj.c's table instead of + 0x14)
 *  - 0x47b0a0("Guard", 0, 0) (a debug variable). (The AI emulation's entry 0x51afd0 / 0x510a90 is rebuilt:
 *    src\game\aiemu.c);
 *  - the object is listed for the collisions at GMP_INIT (collRegAddObject) instead of 0x533220's scene walk;
 *  - the script key Path / clother is read from the INST's SCRI text at GMP_CREATE (the original: 0x448f40 at init).
 * Settings\guard.ini's TimeFollow, TimeAttack, TimeFollowEx and ExVolumeDelta are read (0x51ac10, into 0x14ef420 ..
 * 0x14ef42c) but no reader of them was found. The light map tint is taken once at the init (0x51a940: a record of
 * its own, mode 2, at once). No projected shadow in the original; with [Lighting] Shadows=realtime the guard is a
 * caster of the shadow map (src\modern\rtshadow.c). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "rend.h"
#include "geom.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collreg.h"
#include "carphys.h"
#include "carcoll.h"
#include "carwater.h"
#include "racers.h"
#include "chat.h"
#include "settings.h"
#include "volume.h"
#include "lmtint.h"
#include "lvlobj.h"
#include "mod.h"
#include "guard.h"
#include "burst.h"
#include "modern.h"
#include "aiemu.h"
#include "racelogic.h"
#include "gamepad.h"
#include "netobj.h"
#include "muzzle.h"
#include "npcshadow.h"

void instSwapTex(R3DINST *inst, const char *prefix, TEXTURE *tex);  /* 0x535410 (carsetup.c) */

#define CLS_GUARD GMP_FOURCC('G', 'U', 'A', 'M')        /* 0x4755414d */
#define CLS_CAR GMP_FOURCC('$', 'C', 'A', 'R')

#define GUARD_FOLLOW 1              /* the states (data + 0x10): turned to the car */
#define GUARD_KICK   0x10
#define GUARD_SHOOT  0x20

typedef struct GUARD {              /* 0x270 bytes in the original (0x51a7e0); its offsets */
    int ready;                      /* +0x000 set by the init */
    int visible;                    /* +0x004 a racing car is in visibilityVolume: drawn, colliding */
    NPCWATCH *watch;                /* +0x008 */
    float kickTimer;                /* +0x00c (0x5115e0's 'GUAM' branch) */
    int state;                      /* +0x010 GUARD_* */
    /* + 0x14 .. : the network component (kept in src\net\netobj.c's table) */
    /* rebuild only */
    R3DINST *inst;
    COLLOBJ coll;
    int listed;
    int clother;                    /* the script's Path / clother: -1 no key */
    int logVisible, logState, logSeq, logShot;
    COLLOBJ *aimCar;                /* (modern GuardShotSync) the burst waits for the aiming pose: its car */
    float aimWait;                  /* (modern) the time it has waited */
} GUARD;

/* modern GuardShotSync: the "shoot" sequence's aiming pose. Measured (RCCARSRE_GUARDPOSE, beach_4): the gun points at
 * the car (muzzleReach 0.45 .. 0.48 of 0.48) from 0.16 s (the blend's end) to 1.17 s of its 1.5 s; before it
 * the gun comes up, after it it goes down. A burst (NShoots 6 x TimeShoot 0.1 = 0.5 s) begins at GUARD_AIM_FROM
 * and must end by GUARD_AIM_TO. */
#define GUARD_AIM_FROM 0.17f
#define GUARD_AIM_TO   1.15f
#define GUARD_AIM_WAIT 0.6f             /* (at most this long a burst waits for the pose) */

static float s_timeFollow;          /* 0x14ef420 TimeFollow x 0.01 (no reader found) */
static float s_timeFollowEx;        /* 0x14ef424 */
static float s_exVolumeDelta;       /* 0x14ef428 */
static float s_timeAttack;          /* 0x14ef42c */
static float s_over;                /* 0x14ef608 */
static const char *const s_names[3] = {"kick", "shoot", "stand"};       /* 0x574f44 */
static NPCSEQTAB s_seq = {3};       /* 0x14ef5fc seqIndex, 0x14ef430 logical, 0x14ef5c0 play, 0x14ef5f0 trans */

/* @ 0x51ac10 */
static void guardSettings(void)
{
    int v;
    if (setGetInt("Guard", "TimeFollow", &v))
        s_timeFollow = (float)(unsigned)v * 0.01f;
    if (setGetInt("Guard", "TimeAttack", &v))
        s_timeAttack = (float)(unsigned)v * 0.01f;
    if (setGetInt("Guard", "TimeFollowEx", &v))
        s_timeFollowEx = (float)(unsigned)v * 0.01f;
    if (setGetInt("Guard", "ExVolumeDelta", &v))
        s_exVolumeDelta = (float)(unsigned)v * 0.01f;
}

/* @ 0x51a7a0 (the class's 0x69): the settings and the transition table 0x51ae90: no change to the same sequence
 * and none away from "shoot" (it ends by its follower) */
static int guardClassInit(void)
{
    int i, k;
    guardSettings();
    for (i = 0; i < 3; i++)
        for (k = 0; k < 3; k++)
            s_seq.trans[i * 3 + k] = (signed char)(i == k || i == 1 ? -1 : 0);
    logLevel(5, "GUARD: class: TimeFollow %.2f TimeAttack %.2f TimeFollowEx %.2f ExVolumeDelta %.2f (no readers)\n",
             s_timeFollow, s_timeAttack, s_timeFollowEx, s_exVolumeDelta);
    return 1;
}

static int guardLogical(const R3DINST *inst)        /* 0x51ae80 (the rebuild's guard: outside the table 0) */
{
    return inst->seqCur >= 0 && inst->seqCur < NPC_MAXSEQ ? s_seq.logical[inst->seqCur] : 0;
}

/* @ 0x51af60 / 0x51af80 / 0x51afa0  the wanted logical sequence of a state */
static int guardWanted(int state)
{
    if (state == GUARD_KICK)
        return 0;
    return (state != GUARD_SHOOT) + 1;
}

/* @ 0x51ada0  one animation step: 0x51af00 (a change to the wanted sequence, blend 0.2 s), the advance by dt
 * (backwards for a play direction 2) times 0x51afb0's 1.0, the follower of a once-played sequence */
static void guardAnimate(R3DINST *inst, int state, float dt)
{
    int cur, want, blending, ended, n;
    float t;
    if (inst->seqCur < 0 || inst->seqCur >= NPC_MAXSEQ)     /* (rebuild only: the original indexes unchecked) */
        return;
    cur = guardLogical(inst);
    want = guardWanted(state);
    if (want != cur && s_seq.trans[want + cur * 3] >= 0 && s_seq.seqIndex[want] >= 0)
        instBlendTo(inst, s_seq.seqIndex[want], s_seq.play[want].nextStart, 0.2f);
    blending = inst->blending;
    cur = guardLogical(inst);
    t = dt;
    if (!blending && s_seq.play[cur].dir == 2)
        t = -dt;
    ended = instAdvance(inst, (float)(1.0 * t), s_seq.play[cur].mode, &s_over);
    if (ended && !blending && s_seq.play[cur].mode == 1 && (n = s_seq.play[cur].next) != -1 && s_seq.seqIndex[n] >= 0)
        instBlendTo(inst, s_seq.seqIndex[n], s_seq.play[n].nextStart, -1.0f);
}

/* @ 0x51ad20  the three sequences by name (any missing: the init fails), the play table 0x51aec0 (every entry
 * loops forward without a follower; "shoot" is played once and followed by "stand") and "stand" from 0 */
static int guardSeqInit(R3DINST *inst)
{
    int i, k;
    for (i = 0; i < 3; i++) {
        k = instFindSeq(inst, s_names[i]);
        if (k < 0 || k >= inst->nSeq || k >= NPC_MAXSEQ) {
            s_seq.seqIndex[i] = -1;
            return 0;
        }
        s_seq.seqIndex[i] = k;
        s_seq.logical[k] = i;
    }
    for (i = 0; i < 3; i++) {
        s_seq.play[i].dir = 1;
        s_seq.play[i].mode = 0;
        s_seq.play[i].next = -1;
        s_seq.play[i].nextStart = 0.0f;
    }
    s_seq.play[1].mode = 1;
    s_seq.play[1].next = 2;
    instSetSeq(inst, s_seq.seqIndex[2], 0.0f);
    return 1;
}

/* @ 0x5110b0 (its 'GUAM' branch)  a car not more than 0.6 above or below and within 0.8 (x / z) is kicked: state
 * 0x10, 1. (The People's other rules, the throw and the fast car, are not the guard's.) */
static int guardNotice(R3DINST *inst, GUARD *d, COLLOBJ *car)
{
    float p[3], c[3], dist;
    mtxGetPos(inst->matrix, p);
    mtxGetPos(car->matrix, c);
    if (p[1] + 0.6f < c[1] || c[1] < p[1] - 0.6f)
        return 0;
    dist = sqrtf((p[0] - c[0]) * (p[0] - c[0]) + (p[2] - c[2]) * (p[2] - c[2]));
    if (!(dist < 0.8f))
        return 0;
    d->state = GUARD_KICK;
    return 1;
}

/* @ 0x5115e0 (its 'GUAM' branch)  the guard turns to the car (360 degrees / s); after 0.5 s, with the car within
 * 1.1 (x / z; else the timer starts again) and "kick" between 0.65 and 1.0 s, the car is kicked away from his
 * place with 4.0 along and 7.0 up and gets the chat line 0x4e87 */
static void guardKick(R3DINST *inst, GUARD *d, COLLOBJ *car, float dt)
{
    float p[3], c[3];
    mtxGetPos(inst->matrix, p);
    mtxGetPos(car->matrix, c);
    peopleTurnTo(inst, car, 360.0f, dt);
    d->kickTimer = dt + d->kickTimer;
    if (d->kickTimer < 0.5f)
        return;
    if (!(sqrtf((p[0] - c[0]) * (p[0] - c[0]) + (p[2] - c[2]) * (p[2] - c[2])) <= 1.1f)) {
        d->kickTimer = 0.0f;
        return;
    }
    if (guardLogical(inst) == 0 && 0.65f < inst->seqTime && inst->seqTime < 1.0f) {
        if (netObjNet(inst) && racerPhys(car)->mode == 4)   /* a network game's remote car: 0x4f34e0 */
            carKickRemote(car, p, 4.0f, 7.0f);
        else
            carKick(car, p, 4.0f, 7.0f);
        logLevel(5, "GUARD: %s kicks %s at %.2f s of kick (0x5115e0)\n", inst->name, racerName(car), inst->seqTime);
        if (chatGate(racerPhys(car)->mode, 1, 1))
            chatLine(1, 0x4e87, racerName(car));
        d->kickTimer = 0.0f;
    }
}

static void guardFire(R3DINST *inst, GUARD *d, COLLOBJ *car);

/* modern GuardShotSync (not in the original, whose 0x51aac0 sends the burst at once and whose transition table
 * 0x51ae90 lets nothing interrupt "shoot": a burst due while "shoot" is lowering the gun, or after it, is fired from
 * that pose): 1 when "shoot" is in its aiming pose with the whole burst left in it (fire now); else "shoot" is
 * started again from 0 (blend 0.2 s, as 0x51af00's) and the burst waits for GUARD_AIM_FROM (guardAimStep) */
static int guardAimReady(R3DINST *inst, GUARD *d, COLLOBJ *car)
{
    int shoot = s_seq.seqIndex[1];
    if (shoot < 0)
        return 1;
    if (inst->seqCur == shoot && !inst->blending && inst->seqTime >= GUARD_AIM_FROM &&
        inst->seqTime + burstLength() <= GUARD_AIM_TO)
        return 1;
    if (!d->aimCar && !(inst->seqCur == shoot && inst->seqTime < GUARD_AIM_FROM))
        instBlendTo(inst, shoot, 0.0f, 0.2f);
    d->aimCar = car;
    d->aimWait = 0.0f;
    return 0;
}

/* modern GuardShotSync: a waiting burst is fired when "shoot" reaches its aiming pose (at most GUARD_AIM_WAIT
 * later; dropped when the guard is hidden or the car left his watch) */
static void guardAimStep(R3DINST *inst, GUARD *d, float dt)
{
    if (!d->aimCar)
        return;
    if (!d->visible || !d->watch || npcWatchCar(d->watch) != d->aimCar) {
        d->aimCar = NULL;
        return;
    }
    d->aimWait += dt;
    if ((inst->seqCur == s_seq.seqIndex[1] && !inst->blending && inst->seqTime >= GUARD_AIM_FROM) ||
        d->aimWait >= GUARD_AIM_WAIT)
        guardFire(inst, d, d->aimCar);
}

/* @ 0x51aac0  the watcher's step: shown while it has a racing car in visibilityVolume; with a chosen car: the kick
 * (0x5110b0 / 0x5115e0), else turned to the car (state 1), or, when the watch time is up, the shot (state 0x20) */
static int guardThink(R3DINST *inst, GUARD *d, float dt)
{
    COLLOBJ *car;
    int res;
    if (netObjServer(inst))         /* 0x4a0bc0: the host's component on (+ 0x1c = 0) */
        netObjSetOff(inst, 0);
    res = npcWatchStep(d->watch, 0, dt);
    d->visible = res != 0;
    if (!d->visible) {
        if (netObjServer(inst))     /* hidden: off (+ 0x1c = 1) */
            netObjSetOff(inst, 1);
        return 0;
    }
    if (!(car = npcWatchCar(d->watch)))
        return 1;
    if (guardNotice(inst, d, car)) {
        guardKick(inst, d, car, dt);
        return 1;
    }
    if (res != 3) {
        d->state = GUARD_FOLLOW;
        peopleTurnTo(inst, car, 360.0f, dt);
        return 1;
    }
    d->state = GUARD_SHOOT;
    if (g_modern.guardShotSync && !guardAimReady(inst, d, car))
        return 1;                   /* (modern: the burst waits for the aiming pose, guardAimStep) */
    guardFire(inst, d, car);
    return 1;
}

/* the shot of 0x51aac0: 0x440390('BRMN', 0, 0x261, {his place 1.5 higher, the car}) */
static void guardFire(R3DINST *inst, GUARD *d, COLLOBJ *car)
{
    {
        float p[3];
        mtxGetPos(inst->matrix, p);
        p[1] = p[1] + 1.5f;
        if (d->logShot < 40) {      /* (rebuild only) */
            logLevel(5, "GUARD: t %.3f %s shoots at %s from %.2f %.2f %.2f (sequence \"%s\" at %.3f%s)\n", raceClock(),
                     inst->name, racerName(car), p[0], p[1], p[2],
                     inst->seqCur >= 0 && inst->seqCur < inst->nSeq ? inst->seq[inst->seqCur].name : "",
                     inst->seqTime, inst->blending ? ", blending" : "");
            d->logShot++;
        }
        burstShootFrom(p, car, inst);   /* (burstShoot with the shooter for the modern MuzzleFlash) */
    }
    d->aimCar = NULL;
}

/* (rebuild only) the log of the changes; test aid RCCARSRE_GUARDPOSE=1: every frame of a shown guard with a car,
 * his sequence, its time and how far his gun reaches towards the car (src\modern\muzzle.c muzzleReach; about 0.48
 * when it points at the car) */
static void guardLog(R3DINST *inst, GUARD *d)
{
    static int poseLines = -1;
    if (poseLines < 0)
        poseLines = getenv("RCCARSRE_GUARDPOSE") ? 0 : 1 << 30;
    if (d->visible && d->watch && npcWatchCar(d->watch) && poseLines < 4000) {
        float c[3];
        mtxGetPos(npcWatchCar(d->watch)->matrix, c);
        logLevel(5, "GUARDPOSE: t %.3f %s state %i \"%s\" at %.3f%s reach %.3f\n", raceClock(), inst->name, d->state,
                 inst->seqCur >= 0 && inst->seqCur < inst->nSeq ? inst->seq[inst->seqCur].name : "", inst->seqTime,
                 inst->blending ? " (blend)" : "", muzzleReach(inst, c));
        poseLines++;
    }
    if (d->visible != d->logVisible) {
        logLevel(5, "GUARD: %s %s\n", inst->name, d->visible ? "shown" : "hidden");
        d->logVisible = d->visible;
    }
    if (d->visible && d->state != d->logState) {
        logLevel(5, "GUARD: t %.3f %s state %s\n", raceClock(), inst->name,
                 d->state == GUARD_KICK ? "kick" : d->state == GUARD_SHOOT ? "shoot" : d->state ? "follow" : "-");
        d->logState = d->state;
    }
    if (d->visible && inst->seqCur != d->logSeq) {
        logLevel(5, "GUARD: t %.3f %s sequence %i \"%s\" at %.3f%s\n", raceClock(), inst->name, inst->seqCur,
                 inst->seqCur >= 0 && inst->seqCur < inst->nSeq ? inst->seq[inst->seqCur].name : "", inst->seqTime,
                 inst->blending ? " (blend)" : "");
        d->logSeq = inst->seqCur;
    }
}

/* @ 0x51a7e0  the data, the INST's EVOLs visibilityVolume and guardVolume (both required) and the watcher */
static int guardCreate(R3DINST *inst, const INSTSTART *st)
{
    GUARD *d = (GUARD *)memCalloc(1, sizeof(GUARD));
    MODOBJ *src = st ? st->inst : NULL, *o;
    VOLUME a, b;
    char val[32];
    burstEnable();                  /* 0x52d6e0: the burst manager works on this map */
    if (!d)
        return 0;
    inst->data = d;
    d->inst = inst;
    d->coll.cls = CLS_GUARD;
    d->coll.data = d;
    d->coll.matrix = inst->matrix;
    d->logVisible = d->logState = -1;
    d->logSeq = -2;
    d->clother = -1;
    if (src && npcScriptString(src, "Path", "clother", val, sizeof(val)))
        d->clother = atoi(val);
    if (!(o = src ? modFindName(src, "visibilityVolume", MOD_EVOL, 0) : NULL)) {
        logErr("Guard Man: visibility volume not found");
        return 0;
    }
    memset(&a, 0, sizeof(a));
    modVolGet(o, &a);
    if (!(o = modFindName(src, "guardVolume", MOD_EVOL, 0))) {
        logErr("Guard Man: guard volume not found");
        return 0;
    }
    memset(&b, 0, sizeof(b));
    modVolGet(o, &b);
    if (!netObjRemote(inst) &&      /* 0x4a0b90: a client's guard has no watcher (it follows the host's) */
        !(d->watch = npcWatchCreate(inst, &a, 0.15f, 1.25f, &b, 2, 45.0f)))
        return 0;
    logLevel(5, "GUARD: %s: visibilityVolume type %i, guardVolume type %i, clother %i\n", inst->name, a.type, b.type,
             d->clother);
    return 1;
}

/* ---- the AI emulation's entry (0x51afd0: 0x517970 / 0x51b000 / 0x51b090, period 1.2 s) ---- */

/* @ 0x517970  the entry works while the guard is hidden (data + 4) */
static int guardAiActive(void *owner)
{
    GUARD *d = (GUARD *)((R3DINST *)owner)->data;
    return d && !d->visible;
}

/* @ 0x51b000  40 s after the car's last guard event (car data + 0x44c8), the car in the watcher's volume B
 * (0x535a30), a ProbCheck draw (0x4a1290 / 0x40c4c0) */
static int guardAiPred(void *owner, COLLOBJ *car)
{
    GUARD *d = (GUARD *)((R3DINST *)owner)->data;
    CARPHYS *c = racerPhys(car);
    if (raceClock() - c->aiEmuGuard < 40.0f)
        return 0;
    if (!d || !npcWatchInB(d->watch, car))
        return 0;
    if (!((double)rand() * 3.051851e-05f * 100.0f < aiEmuProbCheck(car)))
        return 0;
    c->aiEmuGuard = raceClock();
    return 1;
}

/* @ 0x51b090  the car put back (not 30 s behind) and the chat line 0x4e86 */
static int guardAiReset(void *owner, COLLOBJ *car)
{
    (void)owner;
    return aiEmuResetCar(car, 0x4e86);
}

/* @ 0x51a940  ready, hidden, the sequences, Path / clother (the textures military_man_1 / _2 become
 * military_man2_1 / _2), the light map tint once (a record of its own: mode 2, at once) */
static int guardInit(R3DINST *inst, GUARD *d)
{
    LMTINT t;
    d->ready = 1;
    d->visible = 0;
    if (!guardSeqInit(inst)) {
        logLevel(5, "GUARD: %s: a sequence (kick / shoot / stand) is missing\n", inst->name);
        return 0;
    }
    if (d->clother != -1 && d->clother != 0) {
        TEXTURE *t1 = texFind("military_man2_1"), *t2 = texFind("military_man2_2");
        if (!t1 || !t2) {
            logErr("NE MOGU ODET AVTOMATCHIKA !!!");
        } else {
            instSwapTex(inst, "military_man_1", t1);
            instSwapTex(inst, "military_man_2", t2);
        }
    }
    lmTintInit(&t, 2);
    lmTintSet(&t, 0.0f, 0.0f, -1.0f, NULL);
    lmTintUpdate(&t, inst, NULL, -1.0f);
    aiEmuRegister(inst, guardAiActive, guardAiPred, guardAiReset, 1.2f);   /* 0x51afd0 */
    logLevel(5, "GUARD: %s: sequences kick %i shoot %i stand %i\n", inst->name, s_seq.seqIndex[0], s_seq.seqIndex[1],
             s_seq.seqIndex[2]);
    {   /* (rebuild only: the sequences' lengths, for the shot's timing) */
        int i;
        for (i = 0; i < 3; i++) {
            const R3DSEQ *q = &inst->seq[s_seq.seqIndex[i]];
            logLevel(5, "GUARD: %s: \"%s\" length %.3f s speed %.3f type %i range %.3f .. %.3f\n", inst->name, q->name,
                     q->length, q->speed, q->type, q->rangeStart, q->rangeEnd);
        }
    }
    return 1;
}

/* @ 0x51a540 'GUAM' */
int guardProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    GUARD *d;
    int res = 0, r;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case 5:
    case 6:
    case GMP_TIMER_CLASS:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
        return 1;
    case GMP_INIT_APP:              /* (its 0x47b0a0("Guard", 0, 0) is not rebuilt) */
        return guardClassInit();
    case GMP_TERM_APP:              /* 0x51a7d0: empty */
        return 1;
    }
    if (!self)
        return 0;
    d = g_scene ? (GUARD *)inst->data : NULL;        /* (rebuild only) not after the scene went */
    switch (msg) {
    case GMP_CREATE:
        return guardCreate(inst, (const INSTSTART *)param);
    case GMP_DESTROY:               /* 0x51a900 */
        muzzleRemoveShooter(inst);
        if (g_scene && inst->magic && d) {
            npcWatchFree(d->watch);
            memFree(d);
            inst->data = NULL;
        }
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TIMER:                 /* 0x51aa50 (a client's copy, 0x4a0b90: shown unless the host's newest part says
                                     * off, no think or animation of its own) */
        if (d && d->ready && !gmpIsGMPIdle()) {
            if (netObjRemote(inst))
                d->visible = !netObjRemoteOff(inst);
            else {
                guardThink(inst, d, g_gmp.dt);
                if (d->visible)
                    guardAnimate(inst, d->state, g_gmp.dt);
                guardAimStep(inst, d, g_gmp.dt);    /* (modern GuardShotSync; nothing waits with 0) */
            }
            guardLog(inst, d);
            if (d->visible)
                npcShadowAdd(inst);     /* (modern CreatureShadows, src\modern\npcshadow.c) */
        }
        netObjPost(msg, param, inst);   /* (0x4a4680's network part, src/net/netobj.c) */
        return 1;
    case 0x25b:                     /* a client: the host's guard in the GSRV bundle (0x4a4680 -> 0x4ec100) */
        netObjPost(msg, param, inst);
        return 1;
    case 0x68:
        if (d && d->visible)
            rendInstDraw(inst, NULL);
        return 1;
    case GMP_INIT:
        r = d ? guardInit(inst, d) : 0;
        if (r && !d->listed) {      /* interim place of 0x533220 */
            collRegAddObject(&d->coll);
            d->listed = 1;
        }
        if (r)                      /* (modern MuzzleFlash: his gun, the mesh `gun` in the right hand) */
            muzzleAddShooter(inst, muzzleFindPart(inst->root, "gun"));
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, r);
    case GMP_TERM:                  /* 0x51aa30: 0x510a90 (the AI emulation's) and 0x507450 (empty) */
        aiEmuUnregister(inst);
        muzzleRemoveShooter(inst);
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, 1);
    case 0x85:
        guardSettings();
        return 1;
    case 0x27e:
        if (d)
            d->visible = 0;
        return 1;
    }
    return 0;
}

/* ---- the class-pair collisions ---- */

/* @ 0x51a4c0  while shown: two spheres of 0.2, at his place and 0.2 above it */
static void guardSpheres(COLLOBJ *obj, int *n, float (*s)[4])
{
    GUARD *d = (GUARD *)obj->data;
    *n = 0;
    if (!d->visible)
        return;
    mtxGetPos(obj->matrix, s[0]);
    s[0][3] = 0.2f;
    s[1][0] = 0.0f * 0.2f + s[0][0];
    s[1][1] = 1.0f * 0.2f + s[0][1];
    s[1][2] = 0.0f * 0.2f + s[0][2];
    s[1][3] = 0.2f;
    *n = 2;
}

/* @ 0x534660  a car against a guard: a car faster than 10 km/h (0x50b810): for the active car of player 0 or 1 with
 * + 0x56f8 over 2 s "Great hit!" (0x4f3900(car, 5.0), + 0x5748 counted, + 0x56ec = 1), + 0x56f8 = 0. Always:
 * + 0x4430 = 0, the car leaves its path (0x4fdb40) and is answered like a level contact made between its centre of
 * mass and the spheres' contact point (0x534d50; 0x4f08a0(1, contact, 0)). The guard does not move. Above 10 km/h
 * also the car's sound event (+ 0xe7f4 = 1, 0x534693). */
static int carGuardHit(COLLOBJ *car, COLLOBJ *guard, int ia, int ib, const float *sa, const float *sb,
                       const float *point, const float *normal)
{
    CARPHYS *c = racerPhys(car);
    GUARD *d = (GUARD *)guard->data;
    CARCONTACT ct;
    double kmh = sfxSpeedKmh(c->rb.vel);
    (void)ia, (void)ib, (void)sa, (void)sb, (void)normal;
    padContact(c, PADHIT_GUARD, (float)kmh);    /* (modern) the pad's rumble */
    if (10.0f < kmh) {
        c->hitObject = 1;           /* 0x534693: the car's sound event + 0xe7f4 */
        logLevel(5, "GUARD: %s hit by %s at %.1f km/h (0x534660)\n", d->inst->name, racerName(car), kmh);
        if (racerIsActive(car) && 2.0f < c->objTime) {
            racerHitAward(car, 1);
            c->objTime = 0.0f;
        }
    }
    c->airTime = 0.0f;
    racerOffPath(car);
    memset(&ct, 0, sizeof(ct));
    ct.bodyA = &c->rb;
    ct.bodyB = NULL;
    ct.valid = 1;
    contactFromCentres(c->rb.pos, point, &ct);
    contactSolve(1, &ct, 0, NULL);
    return 1;
}

/* the Guard's part of 0x534e70: the class's sphere getter and the car-GUAM pair (no pre-filter) */
int guardCollRegister(void)
{
    return collRegClass(CLS_GUARD, guardSpheres) && collRegPair(CLS_CAR, CLS_GUARD, NULL, carGuardHit);
}
