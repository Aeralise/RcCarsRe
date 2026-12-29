/* The Dog class ('DOG$' 0x518a60, registered by 0x4a37a0 with priority 0x3c; its FourCC 0x444f4724 reads "$GOD"
 * in memory). A dog waits hidden at its INST's place. While a racing car is within 25 of that place (a cylinder 10
 * high from 5 below it) it is shown there, on the ground; it chases the car its watcher picks among the cars in the
 * INST's attackVolume (2 s on one car, then the next nearest): it runs ("run", AniSpeed) to a point beside the
 * car's predicted place (0x519cf0: within RadNear .. RadFar of the car, kept inside a ConeAngle-wide cone ahead of
 * it), and when it has reached that point, or a wall stopped it, it stands and barks ("attack", the channel's
 * sound 0) for TimeAttack seconds facing the car. A car outside attackVolume (but within 25) makes it stand
 * ("stand"); no car within 25 hides it again. A car faster than 15 km/h that touches one of its five spheres
 * (hands, feet, head: the car-dog pair of the class-pair collisions) makes it yelp (sound 1), gets a small kick
 * away (0.5 along, 0.12 up), "Great hit!" for the player's car (2 s apart), and the chat line 0x4e8d when the head
 * was hit (5 s apart). Read from the disassembly (0x519390 - 0x519c31, 0x519cf0 - 0x519f17, 0x534b40 - 0x534d4d)
 * and the decompiles 0x518cf0.c, 0x518f90.c, 0x519090.c, 0x519190.c, 0x519c40.c, 0x51a0a0.c .. 0x51a390.c.
 *
 * Rebuilt: the handler 0x518a60, create 0x518cf0, destroy 0x518f40, init 0x518f90, term 0x519070 (its two calls are
 * the network's and an empty one), tick 0x519090, move 0x519390, think 0x519570, ground ray 0x519c40, body setup
 * 0x519190, the target 0x519cf0 (lvlmath.c, bit-exact), settings 0x519f20 / 0x51a340, the sequences 0x51a080 /
 * 0x51a0a0 / 0x51a120 / 0x51a1e0 / 0x51a200 / 0x51a210 / 0x51a240 / 0x51a270 / 0x51a2d0 / 0x51a2f0 / 0x51a310, the
 * sphere getter 0x518990 and the response 0x534b40; the move 0x473130 is in npcmove.c.
 *
 * Interim (not rebuilt):
 *  - the handler is not the original's dispatch table; the game's post procedure part is lvlObjPost (lvlobj.c);
 *  - (rebuilt 2026-11-15, the network game: a client's copy 0x4a0b90 - no watcher, shown from the host's flag -,
 *    the host's + 0x1a0 (0x4a0bc0), the component in src\net\netobj.c's table instead of + 0x198; 0x51a390 /
 *    0x510a90 are the AI emulation's entry, src\game\aiemu.c);
 *  - the class's 0x47b0a0("dog", 0, 0) (a debug variable) at message 0x69;
 *  - the object is listed for the collisions at GMP_INIT (collRegAddObject) instead of 0x533220's scene walk; the
 *    watcher keeps the cars' collision objects instead of instances (npcwatch.c);
 *  - the script key Path / clother is read from the INST's SCRI text at GMP_CREATE (the original: 0x448f40 at
 *    init through the converted script, falling back to the prototype's script; AIChars.sb's Dog has none);
 *  - "dog provalilsya" (0x401220 every frame the ray misses) is logged for the first 8 misses only.
 * The original has no projected shadow and no light map tint for the dog (0x44c640 is called by 0x507460 and
 * 0x5170c0 only, 0x532e60 / 0x532ef0 by the Stone, the People, the RoadCar 0x516dd0 / 0x5170c0 and 0x51a940);
 * with [Lighting] Shadows=realtime it is a caster of the shadow map (src\modern\rtshadow.c). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "rend.h"
#include "tex.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collreg.h"
#include "carphys.h"
#include "carcoll.h"
#include "carwater.h"
#include "racers.h"
#include "chat.h"
#include "aiemu.h"
#include "settings.h"
#include "volume.h"
#include "npcbody.h"
#include "lvlobj.h"
#include "snd.h"
#include "dog.h"
#include "gamepad.h"
#include "netobj.h"
#include "npcshadow.h"
#include "luamod.h"                 /* (modern Lua: onDogAttack) */
#include "vanim.h"                  /* (modern: a mod model's vertex clips) */
#include "modern.h"                 /* (modern: CrocoCatch) */
#include "rbody.h"
#include "collide.h"
#include <stdio.h>

void mtxGetPos(const float *m, float *out);                         /* 0x40cbb0 */
void mtxGetAxisZ(const float *m, float *out);                       /* 0x40cbf0 */
void instSwapTex(R3DINST *inst, const char *prefix, TEXTURE *tex);  /* 0x535410 (carsetup.c) */
float raceClock(void);                                              /* 0x4a0e90 (racelogic.c) */

#define CLS_DOG GMP_FOURCC('D', 'O', 'G', '$')          /* 0x444f4724 */
#define CLS_CAR GMP_FOURCC('$', 'C', 'A', 'R')

#define DOG_STAND   1               /* the states (data + 8) */
#define DOG_RUN     2
#define DOG_ATTACK  0x20

typedef struct DOG {                /* 0x3f4 bytes in the original (0x518cf0); its offsets */
    int ready;                      /* +0x000 set by the init */
    int active;                     /* +0x004 a racing car is near the home: drawn, animated, colliding */
    int state;                      /* +0x008 DOG_* */
    int yelp;                       /* +0x00c set by the car-dog response: the channel plays sound 1 */
    int unk010, unk014;
    float fwdIn;                    /* +0x018 the body's forward input (0 / 1) */
    float turnIn;                   /* +0x01c the body's turn input (rate-limited, 6 per second) */
    float attackTimer;              /* +0x020 */
    float approach;                 /* +0x024 0 .. 1: picks the far radius of 0x519cf0 */
    NPCPARAMS P;                    /* +0x028 */
    NPCSTATE S;                     /* +0x0a8 +0xb0 position, +0xc0 direction, +0xcc velocity, +0xd8 extra vy */
    NPCGROUND G;                    /* +0x0f4 +0x10c the ground's distance, +0x110 its flags */
    NPCMOVEREC move;                /* +0x130 {10, -0.25, 0, 0.25}: a 0.25 sphere 0.25 above the feet */
    int blocked;                    /* +0x170 the last move fell short by 0.01 or more in x or z */
    NPCWATCH *watch;                /* +0x174 */
    R3DOBJ *lfoot, *rfoot;          /* +0x178 / +0x17c "LFOOT2" / "RFOOT2" */
    R3DOBJ *lhand, *rhand;          /* +0x180 / +0x184 "LHAND1" / "RHAND1" */
    R3DOBJ *head;                   /* +0x188 "HEAD" */
    float home[3];                  /* +0x18c the instance's place at the create */
    /* + 0x198 .. : the network component (kept in src\net\netobj.c's table) */
    /* rebuild only */
    R3DINST *inst;
    COLLOBJ coll;                   /* the dog as the class-pair collisions see it */
    int listed;
    int clother;                    /* the script's Path / clother: -1 no key, else its value */
    float over;                     /* (0x14ef41c is the class's: kept per dog, never read) */
    int logState, logSeq, logActive, logHits, logMiss, logSound;
    /* (modern CrocoAI, see crocoThink) */
    int croco;                      /* the model is a crocodile (its prototype's name begins with "Croco") */
    float mouth[3];                 /* the jaws' place in the model's own frame */
    float body[2][3];               /* the model's box in its own frame (the hit spheres along it, dogSpheres) */
    COLLOBJ *caught;                /* the car held in the jaws, NULL */
    /* (modern CrocoAI: the PS2 crocodile's state, croc::OBJ_CROCO; see crocoThink) */
    int cst;                        /* + 0x1dc the state CR_* */
    float cdir[3];                  /* + 0x230 the logical facing (S.dir is the drawn one, + 0x240) */
    float homeDir[3], homeRad, homeAngle, walkRad, enemyWalkRad, enemyRunRad;   /* CROCO_DATA + 0x10 .. + 0x30 */
    float tIdle, tKick, tCool, tRelease, speedK, tHidden, tHold, tClip;
    int armed, hitArmed, respawnWait;   /* + 0x1e4, + 0x1e5, + 0x214 */
    COLLOBJ *target;                /* + 0x1ec */
    int remoteHeld;                 /* (network) the host: the held car is a remote one (its owner holds it) */
    int netSeen;                    /* (network) a client: the host's held car number + 1 already taken / let go */
    float savedDir[3];              /* + 0x1f0 */
    /* (modern KnightAI: the PS2 knight, kng::OBJ_KNIGHT; see knightThink) */
    int knight;                     /* the script's section "Knight" was read and the mesh's anchors found */
    int kst;                        /* the state KN_* (+ 0x2e0 / + 0x2e8 / + 0x2f4 / + 0x310 the PS2's) */
    int kWait;                      /* + 0x1c0 standing until the race's 60 s or a hit */
    int kSide, kAvoid, kRandTurn;   /* + 0x9, + 0x8, + 0x10 of the walk's state */
    int kKickSnd;                   /* + 0x1d4 the blow's sound */
    float kSpeed, kTurn, kT;        /* the speed (m/s), the turn (degrees a second), the state's time */
    float kStraight, kTurnT, kTurnRate;     /* + 0xc the time walked straight; the random turn's time and rate */
    float kAxis[3], kAngle, kWalkRad;       /* KNIGHT_DATA + 0x10, + 0x20, + 0x28 */
    float kKixLen;                  /* the Kix clip's length (s) */
    COLLOBJ *kTarget;               /* + 0x318 */
    R3DOBJ *kMesh;                  /* the model's mesh (its vertices are the clips' frames) */
    int kAnc[6][4];                 /* the places' vertices and weights (KN_A_*) */
    float kW[6][4];
    char kChat[96];                 /* the kicked car's chat line (the PS2's text 212, "%s" the car's name) */
} DOG;

typedef char dog_check[offsetof(DOG, P) == 0x28 && offsetof(DOG, S) == 0xa8 && offsetof(DOG, G) == 0xf4 ? 1 : -1];

static DOGSET s_set;                /* 0x14ef224 .. 0x14ef238, 0x14ef418 */
static const char *const s_names[3] = {"run", "stand", "attack"};      /* 0x574e38 */
static NPCSEQTAB s_seq = {3};       /* 0x14ef27c seqIndex, 0x14ef288 logical, 0x14ef240 play, 0x14ef270 trans */

/* @ 0x519f20  the sliders of Settings\dog.ini (a missing key leaves its value) */
static void dogSettings(void)
{
    int v;
    if (setGetInt("Dog", "ConeAngle", &v))
        s_set.coneAngle = (float)v;
    if (setGetInt("Dog", "RadNear", &v))
        s_set.radNear = (float)v * 0.01f;
    if (setGetInt("Dog", "RadFar_Far", &v))
        s_set.radFarFar = (float)v * 0.01f;
    if (setGetInt("Dog", "RadFar_Near", &v))
        s_set.radFarNear = (float)v * 0.01f;
    if (setGetInt("Dog", "RadReach", &v))
        s_set.radReach = (float)v * 0.01f;
    if (setGetInt("Dog", "TimeAttack", &v))
        s_set.timeAttack = (float)v * 0.01f;
}

/* @ 0x51a080 (the class's 0x69): AniSpeed (0x51a340) and the transition table (0x51a210: every change allowed but
 * the one to itself) */
static int dogClassInit(void)
{
    int v, i, k;
    if (setGetInt("Dog", "AniSpeed", &v))
        s_set.aniSpeed = (float)v * 0.01f;
    for (i = 0; i < 3; i++)
        for (k = 0; k < 3; k++)
            s_seq.trans[i * 3 + k] = (signed char)(i == k ? -1 : 0);
    logLevel(5, "DOG: class: AniSpeed %.2f\n", s_set.aniSpeed);
    return 1;
}

static int dogLogical(const R3DINST *inst)          /* 0x51a200 (the rebuild's guard: outside the table 0) */
{
    return inst->seqCur >= 0 && inst->seqCur < NPC_MAXSEQ ? s_seq.logical[inst->seqCur] : 0;
}

/* @ 0x51a2f0 (with 0x51afa0, which returns its argument)  the wanted logical sequence of a state */
static int dogWanted(int state)
{
    if (state == DOG_RUN)
        return 0;
    if (state != DOG_ATTACK)
        return 1;
    return 2;
}

/* @ 0x51a120  one animation step: 0x51a270 (a change to the wanted sequence, blend at most 0.1 s), the advance by
 * dt (backwards for a play direction 2) times the speed 0x51a310 (AniSpeed for "run", else 1.0), the follower of a
 * once-played sequence (none has one) */
static void dogAnimate(R3DINST *inst, int state, float dt)
{
    DOG *d = (DOG *)inst->data;
    int cur, want, blending, ended, n;
    float t;
    if (inst->seqCur < 0 || inst->seqCur >= NPC_MAXSEQ)     /* (rebuild only: the original indexes unchecked) */
        return;
    cur = dogLogical(inst);
    want = dogWanted(state);
    if (want != cur && s_seq.trans[want + cur * 3] >= 0 && s_seq.seqIndex[want] >= 0)
        instBlendTo(inst, s_seq.seqIndex[want], s_seq.play[want].nextStart, 0.1f);
    blending = inst->blending;
    cur = dogLogical(inst);
    t = dt;
    if (!blending && s_seq.play[cur].dir == 2)
        t = -dt;
    ended = instAdvance(inst, (float)((cur == 0 ? (double)s_set.aniSpeed : 1.0) * t), s_seq.play[cur].mode, &d->over);
    if (ended && !blending && s_seq.play[cur].mode == 1 && (n = s_seq.play[cur].next) != -1 && s_seq.seqIndex[n] >= 0)
        instBlendTo(inst, s_seq.seqIndex[n], s_seq.play[n].nextStart, -1.0f);
}

/* @ 0x51a0a0  the three sequences by name (any missing: the init fails), the play table 0x51a240 (every entry
 * loops forward without a follower) and "run" from 0 */
static int dogSeqInit(R3DINST *inst)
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
    instSetSeq(inst, s_seq.seqIndex[0], 0.0f);
    return 1;
}

/* @ 0x519c40  the ground under the dog: the ray down from 0.25 above its feet (the move record's y offset); on a
 * hit the record with the distance from the feet, else "dog provalilsya" and, when the record was valid, 10 */
static void dogGround(DOG *d)
{
    NPCGROUND g;
    float q[3];
    q[0] = d->S.pos[0];
    q[1] = d->S.pos[1] - d->move.shape[0];
    q[2] = d->S.pos[2];
    if (npcGroundRay(q, 2000000.0f, &g)) {
        d->G = g;
        d->G.dist = d->move.shape[0] + d->G.dist;
        return;
    }
    if (d->logMiss < 8) {           /* (rebuild only: the first ones) */
        logErr("dog provalilsya");
        d->logMiss++;
    }
    if (d->G.flags & 4)
        d->G.dist = 10.0f;
}

/* @ 0x519190  the body's parameters, its state from the instance (the place, the z axis flattened: (1, 0, 0)
 * 0x55e990 when shorter than 1e-6; pitch -10), the move record, then the ground */
static void dogBodySetup(R3DINST *inst, DOG *d)
{
    NPCPARAMS *P = &d->P;
    float pos[3], dir[3], len;
    mtxGetPos(inst->matrix, pos);
    mtxGetAxisZ(inst->matrix, dir);
    dir[1] = 0.0f;
    len = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
    if (len < 1e-06f) {
        dir[0] = 1.0f, dir[1] = 0.0f, dir[2] = 0.0f;
    } else if (1e-06f <= fabsf(len - 1.0f)) {
        dir[1] = 0.0f;
        dir[0] = dir[0] * (1.0f / len);
        dir[2] = dir[2] * (1.0f / len);
    }
    memset(&d->S, 0, sizeof(d->S));
    memset(P, 0, sizeof(*P));
    memset(&d->move, 0, sizeof(d->move));
    P->standHeight = 0.0f;
    P->maxFollow = 10.0f;
    P->gravity = 10.0f;
    P->strafeSpeed = 1.0f;
    P->jumpGravity = 1.0f;
    P->fwdSpeed = 1.7f;
    P->backSpeed = -1.7f;
    P->fwdDecel = -10000.0f;
    P->fwdAccel = 10000.0f;
    P->strafeDecel = -70.0f;
    P->strafeAccel = 70.0f;
    P->turnRate = 160.0f;
    P->pitchRate = 125.0f;
    P->pitchUp = 88.0f;
    P->pitchDown = -88.0f;
    P->jumpSpeed = 5.0f;
    d->S.dir[0] = dir[0], d->S.dir[1] = dir[1], d->S.dir[2] = dir[2];
    d->S.pitch = -10.0f;
    d->S.flags = 0;
    d->S.pos[0] = pos[0], d->S.pos[1] = pos[1], d->S.pos[2] = pos[2];
    d->move.flags = 10;
    d->move.shape[2] = 0.25f;
    d->move.shape[0] = -0.25f;
    dogGround(d);
}

/* the turn input's step of 0x519570 (0x5199b0 .. 0x519bcd): towards a target given by side / fwd (0x410200) */
static void dogSteer(DOG *d, float side, float fwd, float dt)
{
    float a = fabsf(side);
    double sign, val, delta;
    if (0.05f < a) {
        if (fwd < 0.0f)
            goto back;
        sign = side < 0.0f ? -1.0 : 1.0;
        if (a < 0.05f)
            val = 0.1f;
        else if (1.0f < a)
            val = 3.0f;
        else
            val = ((double)a - 0.05f) * 3.0526316f + 0.1f;
    } else {
        if (!(fwd < 0.0f)) {
            d->turnIn = 0.0f;
            return;
        }
back:   /* behind: turn hardest when straight behind */
        sign = side < 0.0f ? -1.0 : 1.0;
        if (a < 0.0f)
            val = 5.0f;
        else if (1.0f < a)
            val = 3.0f;
        else
            val = 5.0f - ((double)a + a);
    }
    delta = sign * val - d->turnIn;
    if ((double)dt * 6.0f < fabs(delta))
        delta = (delta < 0.0 ? -1.0 : 1.0) * dt * 6.0f;
    d->turnIn = (float)(delta + d->turnIn);
}

/* @ 0x519570  the dog's decisions and its inputs for the body; 0: no body step in this frame */
static int dogThink(R3DINST *inst, DOG *d, float dt, float *in)
{
    COLLOBJ *car;
    float cp[3], cv[3], cd[3], p[3], z[3], t[3], v[3], speed, len, side, fwd, f;
    int seen, walking = 0;
    memset(in, 0, 6 * sizeof(float));
    seen = npcWatchStep(d->watch, 0, dt);
    car = npcWatchCar(d->watch);
    if (netObjServer(inst))         /* 0x4a0bc0: the host's component on (+ 0x1a0 = 0) */
        netObjSetOff(inst, 0);
    if (!seen) {
        if (d->active)
            d->active = 0;
    } else if (!d->active) {        /* appear at home, on the ground; facing the car when there is one */
        double j;
        d->fwdIn = 0.0f;
        d->turnIn = 0.0f;
        d->state = DOG_STAND;
        d->S.pos[0] = d->home[0], d->S.pos[1] = d->home[1], d->S.pos[2] = d->home[2];
        d->approach = 1.0f;
        d->S.pos[1] = d->S.pos[1] + 0.5f;
        dogGround(d);
        j = ((double)d->G.dist - d->P.standHeight) - 0.01f;
        d->S.pos[1] = (float)(d->S.pos[1] - j);
        d->G.dist = (float)(d->G.dist - j);
        if (seen != 1 && car) {
            mtxGetPos(car->matrix, cp);
            d->S.dir[0] = cp[0] - d->S.pos[0];
            d->S.dir[1] = cp[1] - d->S.pos[1];
            d->S.dir[2] = cp[2] - d->S.pos[2];
            d->S.dir[1] = 0.0f;
            len = sqrtf(d->S.dir[2] * d->S.dir[2] + d->S.dir[1] * d->S.dir[1] + d->S.dir[0] * d->S.dir[0]);
            if (len < 1e-06f) {
                d->S.dir[0] = 0.0f, d->S.dir[1] = 0.0f, d->S.dir[2] = 1.0f;     /* 0x55e9b0 */
            } else if (1e-06f <= fabsf(len - 1.0f)) {
                double k = 1.0 / len;
                d->S.dir[0] = (float)(k * d->S.dir[0]);
                d->S.dir[1] = (float)(k * d->S.dir[1]);
                d->S.dir[2] = (float)(k * d->S.dir[2]);
            }
        }
        d->active = 1;
        return 1;
    }
    if (!d->active) {
        if (netObjServer(inst))     /* hidden: the host's component off (+ 0x1a0 = 1) */
            netObjSetOff(inst, 1);
        return 0;
    }
    if (seen == 1) {                /* no car to chase: stand */
        d->state = DOG_STAND;
        return 1;
    }
    if (!car)
        return 1;
    mtxGetPos(car->matrix, cp);     /* the car's place a frame ahead, its speed (0x50b810) and flat direction */
    memcpy(cv, racerPhys(car)->rb.vel, 12);
    speed = (float)sfxSpeedKmh(cv);
    cp[0] = cv[0] * dt + cp[0];
    cp[1] = cv[1] * dt + cp[1];
    cp[2] = cv[2] * dt + cp[2];
    mtxGetAxisZ(car->matrix, cd);
    cd[1] = 0.0f;
    len = sqrtf(cd[2] * cd[2] + cd[0] * cd[0]);
    if (len < 1e-06f)
        return 1;
    if (1e-06f <= fabsf(len - 1.0f)) {
        double k = 1.0 / len;
        cd[1] = 0.0f;
        cd[0] = (float)(cd[0] * k);
        cd[2] = (float)(cd[2] * k);
    }
    mtxGetPos(inst->matrix, p);
    mtxGetAxisZ(inst->matrix, z);
    if (!d->blocked) {
        if (d->state == DOG_ATTACK && speed < 6.0f) {       /* a slow car: come closer */
            f = d->approach - dt * 0.33f;
            if (f < 0.0f)
                f = 0.0f;
        } else {
            f = dt * 0.33f + d->approach;
            if (1.0f < f)
                f = 1.0f;
        }
        d->approach = f;
        if (d->state == DOG_ATTACK && d->attackTimer < s_set.timeAttack) {
            d->attackTimer = dt + d->attackTimer;
            goto attack;
        }
        if (!dogTarget(&s_set, p, cp, cd, d->approach, t)) {
            walking = 1;
            d->state = DOG_RUN;
            goto steer;
        }
    }
attack:                             /* reached or blocked: stand facing the car and bark */
    t[0] = cp[0], t[1] = cp[1], t[2] = cp[2];
    if (d->state != DOG_ATTACK) {
        d->attackTimer = 0.0f;
        d->state = DOG_ATTACK;
        luaEvDogAttack(car);        /* (modern Lua: onDogAttack, the bark at this car begins) */
    }
steer:
    v[0] = t[0] - p[0];
    v[1] = t[1] - p[1];
    v[2] = t[2] - p[2];
    vec2SideFwd(z, v, &side, &fwd);
    dogSteer(d, side, fwd, dt);
    in[1] = d->turnIn;
    if (walking) {
        d->fwdIn = 1.0f;
        in[0] = d->fwdIn;
        return 1;
    }
    d->fwdIn = 0.0f;
    d->S.vel[0] = d->S.vel[1] = d->S.vel[2] = 0.0f;         /* 0x70c998 */
    in[0] = 0.0f;
    return 1;
}

/* @ 0x519390  think, the body's step, the move to the wanted place through the level (0x473130), the blocked
 * flag, the ground */
static void dogMove(R3DINST *inst, DOG *d, float dt)
{
    float in[6], out[4], t[3], k, b, c, y, z;
    double x;
    if (!dogThink(inst, d, dt, in))
        return;
    npcBodyStep(&d->S, &d->P, in, &d->G, out, dt, NULL, NULL);
    k = dt * d->S.extraVy;
    x = 0.0f * k + (double)dt * d->S.vel[0];                 /* up (0, 1, 0) 0x55e9a0 */
    b = dt * d->S.vel[1];
    c = dt * d->S.vel[2];
    y = 1.0f * k + b;
    z = 0.0f * k + c;
    t[0] = (float)(d->S.pos[0] + x);
    t[1] = d->S.pos[1] + y;
    t[2] = d->S.pos[2] + z;
    npcMove(g_scene, d->S.pos, t, &d->move, NULL, NULL);
    if (fabsf(d->S.vel[0] - 0.0f) < 1e-06f && fabsf(d->S.vel[2] - 0.0f) < 1e-06f) {
        d->blocked = 0;
        dogGround(d);
        return;
    }
    d->blocked = !(fabsf(d->S.pos[0] - t[0]) < 0.01f && fabsf(d->S.pos[2] - t[2]) < 0.01f);
    dogGround(d);
}

/* (rebuild only) the log of the changes */
static void dogLog(R3DINST *inst, DOG *d)
{
    if (d->active != d->logActive) {
        logLevel(5, "DOG: %s %s at %.2f %.2f %.2f, facing %.2f %.2f (ground %.2f below)\n", inst->name,
                 d->active ? "appears" : "hidden", d->S.pos[0], d->S.pos[1], d->S.pos[2], d->S.dir[0], d->S.dir[2],
                 d->G.dist);
        d->logActive = d->active;
    }
    if (d->active && d->state != d->logState) {
        logLevel(5, "DOG: %s state %s at %.2f %.2f %.2f%s\n", inst->name,
                 d->state == DOG_ATTACK ? "attack" : d->state == DOG_RUN ? "run" : "stand", d->S.pos[0],
                 d->S.pos[1], d->S.pos[2], d->blocked ? " (blocked)" : "");
        d->logState = d->state;
    }
    if (d->active && inst->seqCur != d->logSeq) {
        logLevel(5, "DOG: %s sequence %i \"%s\"%s\n", inst->name, inst->seqCur,
                 inst->seqCur >= 0 && inst->seqCur < inst->nSeq ? inst->seq[inst->seqCur].name : "",
                 inst->blending ? " (blend)" : "");
        d->logSeq = inst->seqCur;
    }
}

/* ---- (modern) CrocoAI: the PS2 crocodile ----
 * (2026-12-10 / 12-11, the user: "the crocodile does not catch the player", then "can't the crocodile AI be brought
 * over to the PC?") With RcCarsRe.ini [Gameplay] CrocoCatch=1 (default) a Dog whose prototype's name begins with
 * "Croco" (the extension mod's PS2 crocodiles) runs the PS2 game's croc::OBJ_CROCO instead of the dog's AI: its
 * state machine _AIProcess 0x27f6f0 (SLES_518.00; the notes: research\ps2\ps2_format.md "The PS2 crocodile's AI"),
 * the record's ranges from the instance's script (section "Croco": homeDir, homeRad, homeAngle, walkRad,
 * enemyWalkRad, enemyRunRad; ps2level2sb.py writes them; without them the race crocodiles' 2 / 180 / 8 / 8 / 3).
 *   0 dormant (hidden) - 1 idle (Rest) - 2 tail kick (Kix x 0.66) - 3 snap (Catch 0 .. 0.5 s) - 4 / 5 a second's
 *   rest after a miss / a kick - 6 hold (Catch 0.5 .. 3.75 s: the car in the jaws) - 7 the throw's 2 s - 8 chase
 *   (Walk; 0.1745 .. 2.792 m/s, turning 15 degrees a second).
 * Idle: a car within 1.2093 m of it in its front half is snapped at at once; one behind it arms the tail kick (a hit
 * then kicks it 0.35 s later: 4 m/s away and 4 m/s up); a car seen for over 3 s in a 35 degree cone within
 * enemyWalkRad, within walkRad of the home (x / z), within 1 m of its height and with a clear line is chased.
 * Every car but a ghost is a target (the PS2: player and AI cars alike), the first
 * one in the racers' order; a held car is nobody's (several crocodiles may go for one free car). (2026-12-11, the user:
 * "the crocodiles should react to the network players too") A network game's remote cars are targets as well: the
 * host's crocodile decides, a tail kick goes to the car's owner (carKickRemote), a bite puts the car's number + 1 in
 * the crocodile's network flags (netObjSetExtra) and the owner's copy of the crocodile holds and throws its own car
 * (crocoClient). The bite holds the
 * car for 3.25 s, then throws it at 6 m/s, 70 degrees off the crocodile's facing, and 3 m/s up.
 * The PC's differences (interim): the PS2 model's bones are baked into vertex clips (build_ps2_animals.py), so the
 * jaw point is the model's front (crocoMouth; the bite needs the car within CR_CATCH of it in x / z, the PS2 0.5 m of
 * the animated jaw), the tail point its back; the car is held across the jaws (crocoHold); the Walk clip does not
 * follow the speed; the crocodile stays level (no pitch); it shows while the dog's watcher sees a car (a 25 m
 * cylinder round the home; the PS2: a camera within 20 m that sees it). The network host runs it; the clients
 * show the host's place and its sequence (run / stand / attack). */
#define CR_DORMANT 0
#define CR_IDLE 1
#define CR_KICK 2
#define CR_SNAP 3
#define CR_MISS 4
#define CR_KICKCOOL 5
#define CR_HOLD 6
#define CR_RELEASE 7
#define CR_CHASE 8
#define CR_RADIUS 1.15169f          /* + 0x1b0 the bounding sphere's radius */
#define CR_CATCH 0.7f               /* (PC: the jaw point's reach, x / z; the PS2's 0.5 m of the animated jaw) */
#define CR_TAIL 0.6f                /* (PC: the tail point's reach, x / z; the PS2's 0.4 m of Tail_02) */
#define CR_PI 3.14159265f

typedef struct CROCOBOX {
    float lo[3], hi[3];
    int any;
} CROCOBOX;

static int crocoMeasure(R3DOBJ *o, void *param)
{
    CROCOBOX *b = (CROCOBOX *)param;
    int i, k;
    if (o->nFaces > 0 && o->verts)
        for (i = 0; i < o->nVerts; i++) {
            for (k = 0; k < 3; k++) {
                if (!b->any || o->verts[i][k] < b->lo[k])
                    b->lo[k] = o->verts[i][k];
                if (!b->any || o->verts[i][k] > b->hi[k])
                    b->hi[k] = o->verts[i][k];
            }
            b->any = 1;
        }
    objForAllChild(o, crocoMeasure, param);     /* (the children are a ring) */
    return 1;
}

static float crocoKey(MODOBJ *src, const char *key, float def)
{
    char val[64];
    return src && npcScriptString(src, "Croco", key, val, sizeof(val)) ? (float)atof(val) : def;
}

/* the PS2 record's ranges (CROCO_DATA + 0x10 .. + 0x30) from the instance's script */
static void crocoParams(DOG *d, MODOBJ *src)
{
    char val[64];
    float len;
    d->homeDir[0] = 1.0f, d->homeDir[1] = 0.0f, d->homeDir[2] = 0.0f;
    if (src && npcScriptString(src, "Croco", "homeDir", val, sizeof(val)))
        sscanf(val, "%f %f %f", &d->homeDir[0], &d->homeDir[1], &d->homeDir[2]);
    d->homeDir[1] = 0.0f;
    len = sqrtf(d->homeDir[0] * d->homeDir[0] + d->homeDir[2] * d->homeDir[2]);
    if (len < 1e-6f)
        d->homeDir[0] = 1.0f, d->homeDir[2] = 0.0f, len = 1.0f;
    d->homeDir[0] /= len, d->homeDir[2] /= len;
    d->homeRad = crocoKey(src, "homeRad", 2.0f);
    d->homeAngle = crocoKey(src, "homeAngle", 180.0f);
    d->walkRad = crocoKey(src, "walkRad", 8.0f);
    d->enemyWalkRad = crocoKey(src, "enemyWalkRad", 8.0f);
    d->enemyRunRad = crocoKey(src, "enemyRunRad", 3.0f);
}

static float crocoRand(void)        /* -1 .. 1 (2 * rand() / 2^31 - 1) */
{
    return 2.0f * (float)rand() / (float)RAND_MAX - 1.0f;
}

/* a flat vector turned about +y by deg (r3dTurnVectorVect: x' = x cos + z sin, z' = z cos - x sin) */
static void crocoTurnY(const float *v, float deg, float *out)
{
    float a = deg * (CR_PI / 180.0f), c = cosf(a), s = sinf(a), x = v[0], z = v[2];
    out[0] = x * c + z * s;
    out[1] = v[1];
    out[2] = z * c - x * s;
}

static int crocoFlatUnit(float *v)
{
    float len = sqrtf(v[0] * v[0] + v[2] * v[2]);
    v[1] = 0.0f;
    if (len < 1e-6f)
        return 0;
    v[0] /= len, v[2] /= len;
    return 1;
}

/* the x / z angle between two vectors, 0 .. 180 degrees (r3xzAngleVector) */
static float crocoAngle(const float *a, const float *b)
{
    float la = sqrtf(a[0] * a[0] + a[2] * a[2]), lb = sqrtf(b[0] * b[0] + b[2] * b[2]), c;
    if (la < 1e-6f || lb < 1e-6f)
        return 0.0f;
    c = (a[0] * b[0] + a[2] * b[2]) / (la * lb);
    if (c > 1.0f)
        c = 1.0f;
    if (c < -1.0f)
        c = -1.0f;
    return acosf(c) * (180.0f / CR_PI);
}

/* the flat unit vector v turned towards to by at most maxDeg (r3dClampVector_A) */
static void crocoTurnTowards(float *v, const float *to, float maxDeg)
{
    float a = crocoAngle(v, to), side;
    if (a <= maxDeg || a < 0.1f) {
        v[0] = to[0], v[2] = to[2];
        return;
    }
    side = v[2] * to[0] - v[0] * to[2];                 /* (the sign of the turn about +y) */
    crocoTurnY(v, side >= 0.0f ? maxDeg : -maxDeg, v);
    crocoFlatUnit(v);
}

static void crocoLocal(const R3DINST *inst, const float *l, float *out)
{
    const float *m = inst->matrix;
    int j;
    for (j = 0; j < 3; j++)
        out[j] = l[0] * m[j] + l[1] * m[4 + j] + l[2] * m[8 + j] + m[12 + j];
}

static void crocoMouth(const R3DINST *inst, const DOG *d, float *out)
{
    crocoLocal(inst, d->mouth, out);
}

static void crocoTail(const R3DINST *inst, const DOG *d, float *out)
{
    float l[3];
    l[0] = 0.5f * (d->body[0][0] + d->body[1][0]);
    l[1] = d->mouth[1];
    l[2] = d->body[0][2] + 0.2f;
    crocoLocal(inst, l, out);
}

/* at the init: is it a crocodile, and where are its jaws (the model's front, a quarter of its height up); its
 * start (OnBeforeStartRace 0x281000: a random home place and facing, dormant) */
static void crocoSetup(R3DINST *inst, DOG *d);
static void crocoRespawn(DOG *d);

static void crocoSetup(R3DINST *inst, DOG *d)
{
    CROCOBOX b;
    d->croco = 0;
    d->caught = NULL;
    if (!g_modern.crocoCatch || !inst->proto || _strnicmp(inst->proto->name, "Croco", 5) || !inst->root)
        return;
    memset(&b, 0, sizeof(b));
    crocoMeasure(inst->root, &b);
    if (!b.any)
        return;
    d->mouth[0] = 0.5f * (b.lo[0] + b.hi[0]);
    d->mouth[1] = b.lo[1] + 0.25f * (b.hi[1] - b.lo[1]);
    d->mouth[2] = b.hi[2] - 0.2f;
    memcpy(d->body[0], b.lo, sizeof(b.lo));
    memcpy(d->body[1], b.hi, sizeof(b.hi));
    d->croco = 1;
    d->cst = CR_DORMANT;
    d->target = NULL;
    d->armed = d->hitArmed = d->respawnWait = 0;
    d->tIdle = d->tKick = d->tCool = d->tRelease = d->tHold = d->tClip = 0.0f;
    d->speedK = 1.0f;
    crocoRespawn(d);
    d->respawnWait = 0;
    d->tHidden = -1.0f;             /* (no respawn before it was once seen) */
    logLevel(5, "DOG: %s: a crocodile (CrocoAI): jaws at %.2f %.2f %.2f of its %.2f x %.2f x %.2f body; homeRad %.2f "
                "homeAngle %.0f walkRad %.2f enemyWalkRad %.2f enemyRunRad %.2f\n", inst->name, d->mouth[0],
             d->mouth[1], d->mouth[2], b.hi[0] - b.lo[0], b.hi[1] - b.lo[1], b.hi[2] - b.lo[2], d->homeRad,
             d->homeAngle, d->walkRad, d->enemyWalkRad, d->enemyRunRad);
}

/* the ground under it: the height follows at most 0.5 m a second (_UpdateCurPhysPos 0x27f380; instant: snap) */
static void crocoGround(DOG *d, float dt, int snap)
{
    float want, dy;
    dogGround(d);
    if (d->G.dist >= 9.0f)
        return;
    want = d->S.pos[1] - (d->G.dist - d->P.standHeight);
    dy = want - d->S.pos[1];
    if (!snap && fabsf(dy) > 0.5f * dt)
        dy = dy < 0.0f ? -0.5f * dt : 0.5f * dt;
    d->S.pos[1] += dy;
    d->G.dist -= dy;
}

/* GenerateRandomHomePosXZ 0x27ca50 / GenerateRandomHomeDirXZ 0x27c9b0, then the ground (snap) */
static void crocoRespawn(DOG *d)
{
    int i;
    float u, v;
    d->S.pos[0] = d->home[0], d->S.pos[1] = d->home[1] + 0.5f, d->S.pos[2] = d->home[2];
    if (d->homeRad > 1e-6f)
        for (i = 0; i < 17; i++) {
            u = crocoRand(), v = crocoRand();
            if (u * u + v * v < 1.0f) {
                d->S.pos[0] = d->home[0] + d->homeRad * u;
                d->S.pos[2] = d->home[2] + d->homeRad * v;
                break;
            }
        }
    crocoTurnY(d->homeDir, d->homeAngle * crocoRand(), d->cdir);
    crocoFlatUnit(d->cdir);
    memcpy(d->S.dir, d->cdir, sizeof(d->cdir));
    crocoGround(d, 0.0f, 1);
    d->respawnWait = 1;
    d->tHidden = -1.0f;
}

/* (network) the remote cars a crocodile holds: their owners hold them, the host's copies are not marked grabbed */
#define CR_MAXHELD 16
static COLLOBJ *s_held[CR_MAXHELD];

static int crocoHeld(COLLOBJ *car)
{
    int i;
    if (racerPhys(car)->grabbed)
        return 1;
    for (i = 0; i < CR_MAXHELD; i++)
        if (s_held[i] == car)
            return 1;
    return 0;
}

static void crocoHeldSet(COLLOBJ *car, int on)
{
    int i;
    for (i = 0; i < CR_MAXHELD; i++)
        if (on ? !s_held[i] : s_held[i] == car) {
            s_held[i] = on ? car : NULL;
            return;
        }
}

/* a car the crocodile may go for: not a ghost, not held (GetCurrentCatchPos); a network game's remote car too (the
 * host decides, its owner is held / kicked by message) */
static int crocoCatchPos(COLLOBJ *car, float *p)
{
    int i, mode;
    const float *cm;
    COLLOBJ *c;
    if (!car || crocoHeld(car))
        return 0;
    for (i = 0; racerCar(i, &cm, &mode, NULL, &c); i++)
        if (c == car) {
            if (mode == 2)
                return 0;
            mtxGetPos(cm, p);
            return 1;
        }
    return 0;
}

/* CheckEnemyNear 0x2850a0: the first car (the racers' order) whose place is within r of the crocodile (3 D);
 * side: 0 in front (the x / z angle from its facing under half), 1 behind (over 180 - half), 2 between (the PS2
 * leaves that byte unwritten; here such a car is neither) */
static COLLOBJ *crocoNear(const DOG *d, float r, float half, int *side, float *p)
{
    int i, mode;
    const float *cm;
    COLLOBJ *car;
    float q[3], to[3], a;
    for (i = 0; racerCar(i, &cm, &mode, NULL, &car); i++) {
        if (!car || mode == 2 || crocoHeld(car))
            continue;
        mtxGetPos(cm, q);
        to[0] = q[0] - d->S.pos[0], to[1] = q[1] - d->S.pos[1], to[2] = q[2] - d->S.pos[2];
        if (to[0] * to[0] + to[1] * to[1] + to[2] * to[2] > r * r)
            continue;
        a = crocoAngle(d->cdir, to);
        *side = a < half ? 0 : a > 180.0f - half ? 1 : 2;
        memcpy(p, q, sizeof(q));
        return car;
    }
    return NULL;
}

static int crocoSees(const DOG *d, const float *p)     /* visShootRay_D: from 0.25 over it to 0.1 over the car */
{
    float a[3], b[3];
    COLLHIT hit;
    a[0] = d->S.pos[0], a[1] = d->S.pos[1] + 0.25f, a[2] = d->S.pos[2];
    b[0] = p[0], b[1] = p[1] + 0.1f, b[2] = p[2];
    return collSegmentClear(g_scene, a, b, COLLQ_NO_INST, &hit);
}

static float crocoHomeDist2(const DOG *d, const float *p)
{
    float dx = p[0] - d->home[0], dz = p[2] - d->home[2];
    return dx * dx + dz * dz;
}

/* the car across the jaws: its forward along the crocodile's side, upright, a little over the jaws */
static void crocoHold(const R3DINST *inst, const DOG *d, COLLOBJ *car)
{
    CARPHYS *c = racerPhys(car);
    const float *im = inst->matrix;
    float m[16], off[3], len;
    memset(m, 0, sizeof(m));
    m[8] = im[0], m[9] = 0.0f, m[10] = im[2];           /* the car's z: the crocodile's x, flat */
    len = sqrtf(m[8] * m[8] + m[10] * m[10]);
    if (len < 1e-6f)
        m[8] = 1.0f, len = 1.0f;
    m[8] /= len, m[10] /= len;
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;              /* y up */
    m[0] = m[5] * m[10] - m[6] * m[9];                  /* x = y cross z */
    m[1] = m[6] * m[8] - m[4] * m[10];
    m[2] = m[4] * m[9] - m[5] * m[8];
    crocoMouth(inst, d, &m[12]);
    m[13] += 0.1f;
    m[15] = 1.0f;
    c->carried = 0;
    if (c->inst)
        instSetMatrix(c->inst, m, 0);
    off[0] = 0.0f, off[1] = c->cm, off[2] = 0.0f;
    rbSetFromMatrix(&c->rb, c->inst ? c->inst->matrix : m, off);
    c->rb.P[0] = c->rb.P[1] = c->rb.P[2] = 0.0f;
    c->rb.L[0] = c->rb.L[1] = c->rb.L[2] = 0.0f;
    rbIntegrateMomentum(&c->rb, 0.0f);
}

static void crocoSet(R3DINST *inst, DOG *d, int st)
{
    if (st != d->cst)
        logLevel(5, "DOG: %s croco state %i -> %i%s%s\n", inst->name, d->cst, st, d->target ? " car " : "",
                 d->target ? racerName(d->target) : "");
    d->cst = st;
    d->tClip = 0.0f;
}

/* OnCatchBegin: the car is held (as a walker's grab, people.c 0x4f37b0; an AI car leaves its path) */
static void crocoBite(R3DINST *inst, DOG *d, COLLOBJ *car, const float *p)
{
    CARPHYS *c = racerPhys(car);
    if (c->mode == 4) {             /* (network) a remote car: its owner holds it while the flags say so */
        d->caught = car;
        d->remoteHeld = 1;
        d->tHold = 0.0f;
        crocoHeldSet(car, 1);
        netObjSetExtra(inst, racerNumber(car) + 1);
        logLevel(5, "DOG: %s catches the remote car %s (number %i) at %.2f %.2f %.2f (CrocoAI)\n", inst->name,
                 racerName(car), racerNumber(car), p[0], p[1], p[2]);
        crocoSet(inst, d, CR_HOLD);
        return;
    }
    d->remoteHeld = 0;
    racerOffPath(car);
    c->grabbed = 1;
    c->grabTime = 0.0f;
    c->throwTime = -1.0f;
    c->carried = 1;
    c->hitObject = 1;                           /* (the car's hit sound) */
    d->caught = car;
    d->tHold = 0.0f;
    if (chatGate(c->mode, 1, 1))
        chatLine(1, 0x4e8d, racerName(car));
    logLevel(5, "DOG: %s catches %s at %.2f %.2f %.2f (CrocoAI)\n", inst->name, racerName(car), p[0], p[1], p[2]);
    crocoHold(inst, d, car);
    crocoSet(inst, d, CR_HOLD);
}

/* OnCatchEnd(v): the car let go with the velocity v, no spin (v NULL: as it is) */
static void crocoLetGo(DOG *d, const float *v)
{
    CARPHYS *c;
    if (!d->caught)
        return;
    c = racerPhys(d->caught);
    c->throwTime = 0.0f;
    c->grabbed = 0;
    if (v) {
        float m = c->rb.mass;
        c->rb.P[0] = m * v[0], c->rb.P[1] = m * v[1], c->rb.P[2] = m * v[2];
        c->rb.L[0] = c->rb.L[1] = c->rb.L[2] = 0.0f;
    }
    d->caught = NULL;
}

/* @ croc::OBJ_CROCO::_AIProcess 0x27f6f0 (with OnAllCameraChanged 0x280c60's showing / hiding and OnTimer 0x280eb0's
 * drawn facing) */
static void crocoThink(R3DINST *inst, DOG *d, float dt)
{
    COLLOBJ *car;
    float p[3], to[3], a, d2, k;
    int side, seen;
    seen = npcWatchStep(d->watch, 0, dt) != 0;
    if (netObjServer(inst))
        netObjSetOff(inst, d->cst == CR_DORMANT);
    d->tClip += dt;
    /* showing / hiding (the PS2's camera test; here the dog's watcher) */
    if (d->cst == CR_DORMANT) {
        d->active = 0;
        if (!seen)
            d->respawnWait = 0;
        else if (!d->respawnWait) {
            d->active = 1;
            crocoSet(inst, d, CR_IDLE);
        }
        if (d->cst == CR_DORMANT) {             /* the respawn: 5 s after it went out of sight, unseen */
            if (d->homeRad > 1e-6f && d->tHidden > -1e-6f) {
                d->tHidden += dt;
                if (d->tHidden > 5.0f && !seen) {
                    crocoRespawn(d);
                    logLevel(5, "DOG: %s respawns at %.2f %.2f %.2f (CrocoAI)\n", inst->name, d->S.pos[0],
                             d->S.pos[1], d->S.pos[2]);
                }
            }
            return;
        }
    } else if (d->cst == CR_IDLE && !seen) {
        crocoSet(inst, d, CR_DORMANT);
        d->active = 0;
        d->respawnWait = 0;
        d->tHidden = 0.0f;
        return;
    }
    if (d->cst == CR_IDLE)
        d->tIdle += dt;
    else
        d->hitArmed = 0, d->tIdle = 0.0f;
    switch (d->cst) {
    case CR_IDLE: {
        int reset = 1;
        if (d->hitArmed) {
            d->tKick += dt;
            if (d->tKick > 0.35f) {
                d->tKick = 0.0f;
                crocoSet(inst, d, CR_KICK);
                break;
            }
        }
        d->armed = 0;
        if ((car = crocoNear(d, 1.05f * CR_RADIUS, 90.0f, &side, p)) != NULL) {
            if (side == 0) {
                d->target = car;
                memcpy(d->savedDir, d->cdir, sizeof(d->cdir));
                crocoSet(inst, d, CR_SNAP);
            } else if (side == 1) {
                d->armed = 1;
                d->target = car;
                memcpy(d->savedDir, d->cdir, sizeof(d->cdir));
            }
            break;
        }
        if (d->homeRad > 1e-6f && d->walkRad > 1e-6f && d->enemyWalkRad > 1e-6f &&
            (car = crocoNear(d, d->enemyWalkRad, 35.0f, &side, p)) != NULL && side == 0 &&
            crocoHomeDist2(d, p) < d->walkRad * d->walkRad) {
            reset = 0;
            if (d->tIdle > 3.0f) {
                if (fabsf(p[1] - d->S.pos[1]) <= 1.0f && crocoSees(d, p)) {
                    d->target = car;
                    d->speedK = 1.0f;
                    crocoSet(inst, d, CR_CHASE);
                    break;
                }
                reset = 1;
            }
        }
        if (reset)
            d->tIdle = 0.0f;
        break;
    }
    case CR_KICK: {                             /* Kix x 0.66: 1.95 s */
        float tail[3];
        if (d->tClip > 1.29f / 0.66f || !crocoCatchPos(d->target, p)) {
            d->tCool = 1.0f;
            crocoSet(inst, d, CR_KICKCOOL);
            break;
        }
        to[0] = p[0] - d->S.pos[0], to[1] = 0.0f, to[2] = p[2] - d->S.pos[2];
        a = crocoAngle(d->savedDir, to);
        crocoTail(inst, d, tail);
        if ((p[0] - tail[0]) * (p[0] - tail[0]) + (p[2] - tail[2]) * (p[2] - tail[2]) < CR_TAIL * CR_TAIL &&
            fabsf(p[1] - tail[1]) < 1.0f) {
            logLevel(5, "DOG: %s kicks %s with its tail (CrocoAI)\n", inst->name, racerName(d->target));
            if (racerPhys(d->target)->mode == 4)     /* (network: to its owner, as a walker's kick 0x4f34e0) */
                carKickRemote(d->target, tail, 4.0f, 4.0f);
            else
                carKick(d->target, tail, 4.0f, 4.0f);   /* OnTailKick -> _carGotKick 0x187350: 4 away, 4 up */
            d->tCool = 1.0f;
            crocoSet(inst, d, CR_KICKCOOL);
            break;
        }
        if (a < 170.0f) {                       /* the tail towards the car */
            to[0] = -to[0], to[2] = -to[2];
            if (crocoFlatUnit(to))
                memcpy(d->cdir, to, sizeof(to));
        }
        break;
    }
    case CR_SNAP: {                             /* Catch 0 .. 0.5 s (with its 0.7 s mix) */
        float jaw[3];
        if (d->tClip > 0.7f || !crocoCatchPos(d->target, p)) {
            d->tCool = 1.0f;
            crocoSet(inst, d, CR_MISS);
            break;
        }
        to[0] = p[0] - d->S.pos[0], to[1] = 0.0f, to[2] = p[2] - d->S.pos[2];
        a = crocoAngle(d->savedDir, to);
        if (a > 90.0f) {
            d->tCool = 1.0f;
            crocoSet(inst, d, CR_MISS);
            break;
        }
        crocoMouth(inst, d, jaw);
        if ((p[0] - jaw[0]) * (p[0] - jaw[0]) + (p[2] - jaw[2]) * (p[2] - jaw[2]) < CR_CATCH * CR_CATCH &&
            fabsf(p[1] - jaw[1]) < 1.0f) {
            crocoBite(inst, d, d->target, p);
            break;
        }
        if (a > 15.0f && crocoFlatUnit(to))     /* re-aimed at once */
            memcpy(d->cdir, to, sizeof(to));
        break;
    }
    case CR_MISS:
    case CR_KICKCOOL:
        d->tCool -= dt;
        if (d->tCool < 0.0f)
            crocoSet(inst, d, CR_IDLE);
        break;
    case CR_HOLD: {                             /* Catch 0.5 .. 3.75 s */
        float t[3], v[3];
        if (d->caught && d->remoteHeld) {       /* (network) the owner holds it; at the end it throws it */
            d->tHold += dt;
            if (d->tHold < 3.25f)
                break;
            logLevel(5, "DOG: %s: lets the remote car %s go (its owner throws it) (CrocoAI)\n", inst->name,
                     racerName(d->caught));
            crocoHeldSet(d->caught, 0);
            netObjSetExtra(inst, 0);
            d->caught = NULL;
            d->remoteHeld = 0;
            d->tRelease = 2.0f;
            crocoSet(inst, d, CR_RELEASE);
            break;
        }
        if (!d->caught || !racerPhys(d->caught)->grabbed) {     /* let go by a reset (ResetReleasesGrab) */
            if (d->caught)
                logLevel(5, "DOG: %s: the caught %s got away (reset)\n", inst->name, racerName(d->caught));
            d->caught = NULL;
            d->tRelease = 2.0f;
            crocoSet(inst, d, CR_RELEASE);
            break;
        }
        d->tHold += dt;
        if (d->tHold < 3.25f) {
            crocoHold(inst, d, d->caught);
            break;
        }
        crocoTurnY(d->cdir, -70.0f, t);         /* the throw: 6 x (the facing turned -70 degrees) + 3 up */
        v[0] = 6.0f * t[0], v[1] = 3.0f, v[2] = 6.0f * t[2];
        logLevel(5, "DOG: %s: throws %s away (CrocoAI)\n", inst->name, racerName(d->caught));
        crocoLetGo(d, v);
        d->tRelease = 2.0f;
        crocoSet(inst, d, CR_RELEASE);
        break;
    }
    case CR_RELEASE:
        d->tRelease -= dt;
        if (d->tRelease < 0.0f)
            crocoSet(inst, d, CR_IDLE);
        break;
    case CR_CHASE:
        if (crocoNear(d, 0.9f * CR_RADIUS, 90.0f, &side, p)) {     /* touched: idle (which snaps / arms) */
            crocoSet(inst, d, CR_IDLE);
            break;
        }
        car = crocoNear(d, d->enemyWalkRad, 42.0f, &side, p);
        if (!car || side != 0 || crocoHomeDist2(d, p) >= d->walkRad * d->walkRad ||
            fabsf(p[1] - d->S.pos[1]) > 1.0f || !crocoSees(d, p)) {
            crocoSet(inst, d, CR_IDLE);
            break;
        }
        d->target = car;
        to[0] = p[0] - d->S.pos[0], to[1] = p[1] - d->S.pos[1], to[2] = p[2] - d->S.pos[2];
        d2 = to[0] * to[0] + to[1] * to[1] + to[2] * to[2];
        k = 7.0f * dt;
        if (d2 < d->enemyRunRad * d->enemyRunRad)
            d->speedK = d->speedK + k > 8.0f ? 8.0f : d->speedK + k;
        else if (d2 > 1.21f * d->enemyRunRad * d->enemyRunRad)
            d->speedK = d->speedK - k < 1.0f ? 1.0f : d->speedK - k;
        if (crocoFlatUnit(to))
            crocoTurnTowards(d->cdir, to, 15.0f * dt);
        k = 0.1745f * (1.0f + 15.0f * (d->speedK - 1.0f) / 7.0f) * dt;
        d->S.pos[0] += d->cdir[0] * k;
        d->S.pos[2] += d->cdir[2] * k;
        break;
    }
    if (d->cst != CR_DORMANT)
        crocoGround(d, dt, 0);
    /* the drawn facing follows at 180 .. 360 degrees a second (Phys2RendByParams 0x275fd0) */
    a = crocoAngle(d->S.dir, d->cdir);
    if (a > 0.1f)
        crocoTurnTowards(d->S.dir, d->cdir, (180.0f + 180.0f * a / 180.0f) * dt);
    d->S.dir[1] = 0.0f;
    /* the dog's state for its sequence (the network's clients and the sound): chase run, bite / kick attack */
    d->state = d->cst == CR_CHASE ? DOG_RUN : d->cst == CR_SNAP || d->cst == CR_HOLD || d->cst == CR_RELEASE ||
               d->cst == CR_KICK || d->cst == CR_KICKCOOL ? DOG_ATTACK : DOG_STAND;
}

/* (network) a client's copy: while the host's flags name this machine's own car (its number + 1), the car is held
 * across the copy's jaws; when they stop naming it, it is thrown as the host's crocoThink throws (6 m/s 70 degrees
 * off the facing, 3 up). A reset lets it go (the same number is not taken again). */
static void crocoClient(R3DINST *inst, DOG *d)
{
    int held = d->active ? netObjRemoteExtra(inst) : 0, i, mode;
    const float *cm;
    COLLOBJ *car;
    if (d->caught) {
        CARPHYS *c = racerPhys(d->caught);
        if (!c->grabbed) {                  /* let go by a reset */
            logLevel(5, "DOG: %s: the caught %s got away (reset, client)\n", inst->name, racerName(d->caught));
            d->caught = NULL;
        } else if (held == racerNumber(d->caught) + 1) {
            crocoHold(inst, d, d->caught);
            return;
        } else {
            float f[3], t[3], v[3];
            f[0] = inst->matrix[8], f[1] = 0.0f, f[2] = inst->matrix[10];
            crocoFlatUnit(f);
            crocoTurnY(f, -70.0f, t);
            v[0] = 6.0f * t[0], v[1] = 3.0f, v[2] = 6.0f * t[2];
            logLevel(5, "DOG: %s: throws %s away (CrocoAI, client)\n", inst->name, racerName(d->caught));
            crocoLetGo(d, v);
        }
    }
    if (!held) {
        d->netSeen = 0;
        return;
    }
    if (held == d->netSeen)
        return;
    d->netSeen = held;
    for (i = 0; racerCar(i, &cm, &mode, NULL, &car); i++)
        if (car && mode == 0 && racerNumber(car) + 1 == held) {
            CARPHYS *c = racerPhys(car);
            if (c->grabbed)
                return;
            racerOffPath(car);
            c->grabbed = 1;
            c->grabTime = 0.0f;
            c->throwTime = -1.0f;
            c->carried = 1;
            c->hitObject = 1;
            d->caught = car;
            if (chatGate(c->mode, 1, 1))
                chatLine(1, 0x4e8d, racerName(car));
            logLevel(5, "DOG: %s catches %s (the host's crocodile, client)\n", inst->name, racerName(car));
            crocoHold(inst, d, car);
            return;
        }
}

/* AnimItemProcess_ExeBefore 0x280930: the model's clips (vanim: 0 Walk, 1 Rest, 2 Catch, 3 Kix) */
static void crocoClip(R3DINST *inst, const DOG *d)
{
    switch (d->cst) {
    case CR_CHASE:
        vanimInstClip(inst, 0);
        break;
    case CR_SNAP:
    case CR_HOLD:
    case CR_RELEASE:
        vanimInstClipOnce(inst, 2, 0);
        break;
    case CR_KICK:
    case CR_KICKCOOL:
        vanimInstClipOnce(inst, 3, 0);
        break;
    default:
        vanimInstClip(inst, 1);
        break;
    }
}

/* ---- (modern) KnightAI: the PS2 knight ----
 * (2026-12-12, the user: "use their original logic") With RcCarsRe.ini [Gameplay] KnightAI=1 (default) a Dog whose
 * prototype's name begins with "Knight" and whose instance script has the section "Knight" (the extension mod's
 * RUINS knights; research\ps2\ps2level2sb.py knight_script) runs the PS2 game's kng::OBJ_KNIGHT (SLES_518.00; the
 * notes: research\ps2\ps2_format.md "The PS2 knight's logic") instead of the dog's AI:
 *   hidden (+ 0x2e0) - stand (+ 0x2e8, ST_STAND 0x2d7ad0: Kix's first pose) - walk (+ 0x2f4, ST_WALK 0x2d75e0: Walk,
 *   0.624 m/s) - kick (+ 0x310, ST_KICK 0x2d7300: Kix once, 3.33 s).
 * The start (_InitAllByData 0x2d8930): at the home, facing the record's vector turned by its angle, waiting: it stands
 * until the race clock passes 60 s (ST_STAND: HDL_STAT_CLASS + 0x78) or something hits it (OnImpact 0x2d8a10). Unwaiting,
 * it stands 1 s and walks. The walk: two probes 0.28 m left and right of it, 0.15 m up, look 2 m ahead (2.6 while
 * avoiding) for the level (visShootRay) and for the edge of its walking sphere (home, walkRad: chc::GetShootInfo
 * 0x27c800); a probe that finds one slows it (nothing within 0.1 m: a stop, 1 m and more: full speed) and turns it
 * 60 degrees a second away from the nearer side, kept until both are free; after 3 s walking straight a random turn
 * of 20 .. 40 degrees a second for 1.5 .. 2.5 s. A car (not a ghost) within 0.8 m of its feet (GetNearestEnemyFromPos
 * 0x2d9e70) is kicked: it turns to it at 240 degrees a second (more than 10 degrees off), and while the clip is in
 * 1/3 .. 2/3 s or 1.25 .. 1.5 s the nearest car within 0.65 m of the mace's head is hit (car::OBJ_CAR::OnKnightKick
 * 0x279570: once in 0.5 s a car; the chat line "%s: was smacked", the kick of _carGotKick 0x187350 - 4 m/s away from
 * the mace, 4 m/s up). The physics (_PhysProcess 0x2d8660): turned by turn x dt about +y, moved speed x dt along
 * the facing, the floor from 0.5 m over it down 1 m (a miss: 0.5 m down). The spheres (GetSpheresInfo 0x2d8a30):
 * two of 0.35 m at Spine_1 (- 0.05 and + 0.45 m in y), four of 0.2 m along the knees' x axes, kicking also 0.25 m at
 * the mace; a car meets them as an immovable body (car _OnImpact_Knight 0x2789d0) - no dog's kick, yelp, chat line.
 * The sound (OnSoundUpdate 0x2d93c0): 1 (the blow) when it hits, 0 (the armour) while walking, 0 stopped otherwise.
 * The PC's differences (interim): the places on the model (Spine_1, the knees, the mace) are mixes of four of the
 * baked mesh's vertices each (build_ps2_animals.py / ps2prop2sb.py anchors: exact on every frame); it shows while a
 * player's car (here or remote) is within 30 m of its bounding sphere (the PS2: a camera within 30 m, hidden again
 * beyond 30 and 16 m); the clips change without the PS2's 0.2 s blend; no replay path. The network host runs it, the
 * clients show the host's place and sequence. */
#define KN_HIDDEN 0
#define KN_STAND 1
#define KN_WALK 2
#define KN_KICK 3
#define KN_A_SPINE 0
#define KN_A_LKNEE1 1
#define KN_A_LKNEE2 2
#define KN_A_RKNEE1 3
#define KN_A_RKNEE2 4
#define KN_A_MACE 5
#define KN_NONE 2e6f                /* chc::GetShootInfo: nothing */
static const char *const s_knAnchor[6] = {"spine", "lknee1", "lknee2", "rknee1", "rknee2", "mace"};
static R3DOBJ *dogNode(R3DINST *inst, const char *name);
static const float s_knBound[4] = {0.0452f, 0.9859f, 0.0918f, 1.2835f};   /* the bounding sphere (model frame) */

#define KN_MAXCARS 16               /* car::OBJ_CAR + 0x458: the time since the car's last knight's kick */
static COLLOBJ *s_knCar[KN_MAXCARS];
static float s_knKickAt[KN_MAXCARS];

static float knightRand(void)       /* 0 .. 1 (rand() / 2^31) */
{
    return (float)rand() / ((float)RAND_MAX + 1.0f);
}

/* a place of the model: its four vertices' mix (the mesh's current frame) in the world */
static void knightPlace(const DOG *d, int a, float *out)
{
    const R3DOBJ *o = d->kMesh;
    const float *m = o->world;
    float l[3] = {0.0f, 0.0f, 0.0f};
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 3; j++)
            l[j] += d->kW[a][i] * o->verts[d->kAnc[a][i]][j];
    for (j = 0; j < 3; j++)
        out[j] = l[0] * m[j] + l[1] * m[4 + j] + l[2] * m[8 + j] + m[12 + j];
}

/* the instance's start (_InitAllByData 0x2d8930): the home, the facing, waiting, hidden */
static void knightStart(DOG *d)
{
    crocoTurnY(d->kAxis, d->kAngle, d->S.dir);
    if (!crocoFlatUnit(d->S.dir))
        d->S.dir[0] = 0.0f, d->S.dir[2] = 1.0f;
    memcpy(d->S.pos, d->home, sizeof(d->home));
    d->kst = KN_HIDDEN;
    d->kWait = 1;
    d->kSpeed = d->kTurn = d->kT = 0.0f;
    d->kSide = d->kAvoid = d->kRandTurn = d->kKickSnd = 0;
    d->kStraight = d->kTurnT = d->kTurnRate = 0.0f;
    d->kTarget = NULL;
    d->active = 0;
    d->state = DOG_STAND;
}

/* at the init: the section "Knight" (its record and the model's anchors) and the mesh */
static void knightSetup(R3DINST *inst, DOG *d, MODOBJ *src)
{
    char val[128];
    int a, i, n;
    d->knight = 0;
    if (!g_modern.knightAI || !src || !inst->proto || _strnicmp(inst->proto->name, "Knight", 6) || !inst->root ||
        !npcScriptString(src, "Knight", "mesh", val, sizeof(val)))
        return;
    if (!(d->kMesh = dogNode(inst, val)) || !d->kMesh->verts) {
        logLevel(5, "DOG: %s: the knight's mesh %s is missing (KnightAI off)\n", inst->name, val);
        return;
    }
    for (a = 0; a < 6; a++) {
        if (!npcScriptString(src, "Knight", s_knAnchor[a], val, sizeof(val)) ||
            sscanf(val, "%d %f %d %f %d %f %d %f", &d->kAnc[a][0], &d->kW[a][0], &d->kAnc[a][1], &d->kW[a][1],
                   &d->kAnc[a][2], &d->kW[a][2], &d->kAnc[a][3], &d->kW[a][3]) != 8) {
            logLevel(5, "DOG: %s: the knight's place %s is missing (KnightAI off)\n", inst->name, s_knAnchor[a]);
            return;
        }
        for (i = 0; i < 4; i++)
            if (d->kAnc[a][i] < 0 || d->kAnc[a][i] >= d->kMesh->nVerts) {
                logLevel(5, "DOG: %s: the knight's place %s names vertex %i of %i (KnightAI off)\n", inst->name,
                         s_knAnchor[a], d->kAnc[a][i], d->kMesh->nVerts);
                return;
            }
    }
    d->kAxis[0] = 1.0f, d->kAxis[1] = 0.0f, d->kAxis[2] = 0.0f;
    if (npcScriptString(src, "Knight", "axis", val, sizeof(val)))
        sscanf(val, "%f %f %f", &d->kAxis[0], &d->kAxis[1], &d->kAxis[2]);
    d->kAngle = npcScriptString(src, "Knight", "angle", val, sizeof(val)) ? (float)atof(val) : 0.0f;
    d->kWalkRad = npcScriptString(src, "Knight", "walkRad", val, sizeof(val)) ? (float)atof(val) : 20.0f;
    /* the chat line: the mod's text with one "%s" (the car's name) and no other format */
    d->kChat[0] = 0;
    if (npcScriptString(src, "Knight", "chat", val, sizeof(val))) {
        const char *p = strstr(val, "%s");
        for (n = 0, i = 0; val[i]; i++)
            n += val[i] == '%';
        if (p && n == 1)
            _snprintf(d->kChat, sizeof(d->kChat) - 1, "%s", val);
    }
    if (!d->kChat[0])
        strcpy(d->kChat, "%s: was smacked");
    d->kKixLen = 0.0f;
    d->knight = 1;
    knightStart(d);
    logLevel(5, "DOG: %s: a knight (KnightAI): mesh %s (%i vertices), facing %.3f %.3f, walkRad %.1f, chat \"%s\"\n",
             inst->name, d->kMesh->name, d->kMesh->nVerts, d->S.dir[0], d->S.dir[2], d->kWalkRad, d->kChat);
}

/* GetShootInfo 0x27c800 for one probe: the distance along dir to the level (visShootRay) or to where the probe's
 * ray leaves the walking sphere, whichever is nearer and within len; KN_NONE: neither */
static float knightShoot(const DOG *d, const float *p, const float *dir, float len)
{
    float best = KN_NONE, q[3], oc[3], b, c, disc, t, r = d->kWalkRad;
    COLLHIT hit;
    int j;
    /* the sphere from outside: from q = p + 2R along dir back along -dir; the first hit t, the exit 2R - t */
    for (j = 0; j < 3; j++) {
        q[j] = p[j] + dir[j] * 2.0f * r;
        oc[j] = q[j] - d->home[j];
    }
    b = -(oc[0] * dir[0] + oc[1] * dir[1] + oc[2] * dir[2]);   /* (the ray's direction is -dir) */
    c = oc[0] * oc[0] + oc[1] * oc[1] + oc[2] * oc[2] - r * r;
    disc = b * b - c;
    if (r > 1e-6f && disc >= 0.0f) {
        t = -b - sqrtf(disc);
        if (t < 0.0f)
            t = -b + sqrtf(disc);
        if (t >= 0.0f && 2.0f * r - t <= len)
            best = 2.0f * r - t;
    }
    memset(&hit, 0, sizeof(hit));
    if (collRay(g_scene, p, dir, len, COLLQ_NO_INST, &hit) && hit.dist < best)
        best = hit.dist;
    return best;
}

/* the nearest car (not a ghost) to p within r (3 D); NULL none */
static COLLOBJ *knightNearest(const float *p, float r, float *at)
{
    int i, mode;
    const float *cm;
    COLLOBJ *car, *best = NULL;
    float q[3], d2, bd = r * r;
    for (i = 0; racerCar(i, &cm, &mode, NULL, &car); i++) {
        if (!car || mode == 2)
            continue;
        mtxGetPos(cm, q);
        d2 = (q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]);
        if (d2 < bd) {
            bd = d2, best = car;
            if (at)
                memcpy(at, q, sizeof(q));
        }
    }
    return best;
}

/* OnAllCameraChanged 0x2d9110's test, here by the cars: a player's car (this machine's or a remote one) within 30 m
 * of the bounding sphere */
static int knightSeen(const R3DINST *inst)
{
    int i, mode;
    const float *cm;
    COLLOBJ *car;
    float c[3], q[3], d2, r = 30.0f + s_knBound[3];
    crocoLocal(inst, s_knBound, c);
    for (i = 0; racerCar(i, &cm, &mode, NULL, &car); i++) {
        if (!car || (mode != 0 && mode != 4))
            continue;
        mtxGetPos(cm, q);
        d2 = (q[0] - c[0]) * (q[0] - c[0]) + (q[1] - c[1]) * (q[1] - c[1]) + (q[2] - c[2]) * (q[2] - c[2]);
        if (d2 < r * r)
            return 1;
    }
    return 0;
}

/* car::OBJ_CAR::OnKnightKick 0x279570: once in 0.5 s a car - the chat line (AddMessageFromInst 0xd4), the kick
 * (carGotKick(point, 4, 4)) */
static void knightKick(R3DINST *inst, DOG *d, COLLOBJ *car, const float *point)
{
    CARPHYS *c = racerPhys(car);
    float now = raceClock();
    int i, slot = -1, free_ = -1;
    for (i = 0; i < KN_MAXCARS; i++) {
        if (s_knCar[i] == car)
            slot = i;
        else if (!s_knCar[i] && free_ < 0)
            free_ = i;
    }
    if (slot >= 0 && now >= s_knKickAt[slot] && now - s_knKickAt[slot] <= 0.5f)
        return;
    if (slot < 0)
        slot = free_ >= 0 ? free_ : 0;
    s_knCar[slot] = car;
    s_knKickAt[slot] = now;
    logLevel(5, "DOG: %s kicks %s at %.2f %.2f %.2f (KnightAI)\n", inst->name, racerName(car), point[0], point[1],
             point[2]);
    if (chatGate(c->mode, 1, 1))
        chatSend(1, 0, -1, d->kChat, racerName(car));
    if (c->mode == 4)               /* (network: to its owner, as the crocodile's tail kick) */
        carKickRemote(car, point, 4.0f, 4.0f);
    else
        carKick(car, point, 4.0f, 4.0f);
}

static void knightSet(R3DINST *inst, DOG *d, int st)
{
    if (st != d->kst)
        logLevel(5, "DOG: %s knight state %i -> %i%s%s\n", inst->name, d->kst, st, d->kTarget ? " car " : "",
                 d->kTarget ? racerName(d->kTarget) : "");
    d->kst = st;
    d->kT = 0.0f;
    if (st == KN_WALK)              /* (OnStateIn 0x2d7be0) */
        d->kSide = d->kAvoid = d->kRandTurn = 0, d->kStraight = 0.0f;
    if (st == KN_KICK) {            /* (the KICK item: Kix played once) */
        d->kKixLen = vanimInstClipOnce(inst, 2, 0);
        if (d->kKixLen <= 0.0f)
            d->kKixLen = 3.33f;
    }
}

/* @ kng::OBJ_KNIGHT::OnTimer 0x2d92d0: the showing / hiding (OnAllCameraChanged 0x2d9110), the state's step, the
 * physics (_PhysProcess 0x2d8660) */
static void knightThink(R3DINST *inst, DOG *d, float dt)
{
    float p[3], to[3], a, side;
    int seen = knightSeen(inst);
    if (netObjServer(inst))
        netObjSetOff(inst, d->kst == KN_HIDDEN);
    if (d->kst == KN_HIDDEN) {
        if (!seen) {
            d->active = 0;
            return;
        }
        d->active = 1;
        knightSet(inst, d, d->kWait ? KN_STAND : KN_WALK);
    } else if (!seen) {
        knightSet(inst, d, KN_HIDDEN);
        d->active = 0;
        if (inst->snd[0])
            sndChannelPlay(inst->snd[0], -1);
        return;
    }
    d->kT += dt;
    switch (d->kst) {
    case KN_STAND:                  /* ST_STAND 0x2d7ad0 */
        d->kSpeed = d->kTurn = 0.0f;
        if (d->kWait) {
            if (raceClock() > 60.0f) {
                d->kWait = 0;
                knightSet(inst, d, KN_WALK);
            }
        } else if (d->kT > 1.0f) {
            knightSet(inst, d, KN_WALK);
        }
        break;
    case KN_WALK: {                 /* ST_WALK 0x2d75e0 */
        float lx[3], pl[3], pr[3], len = d->kAvoid ? 2.6f : 2.0f, dl, dr, dmin;
        int j;
        d->kSpeed = 0.624f;
        d->kTurn = 0.0f;
        lx[0] = d->S.dir[2], lx[1] = 0.0f, lx[2] = -d->S.dir[0];   /* the facing's local x (up x dir) */
        for (j = 0; j < 3; j++) {
            pl[j] = d->S.pos[j] - 0.28f * lx[j];
            pr[j] = d->S.pos[j] + 0.28f * lx[j];
        }
        pl[1] += 0.15f, pr[1] += 0.15f;
        dl = knightShoot(d, pl, d->S.dir, len);
        dr = knightShoot(d, pr, d->S.dir, len);
        if (dl < KN_NONE || dr < KN_NONE) {
            dmin = dl < dr ? dl : dr;
            d->kAvoid = 1;
            d->kRandTurn = 0;
            d->kSpeed *= dmin < 0.1f ? 0.0f : dmin <= 1.0f ? (dmin - 0.1f) / 0.9f : 1.0f;
            if (!d->kSide)
                d->kSide = dl < dr ? 1 : 2;
            d->kTurn = d->kSide == 2 ? -60.0f : 60.0f;
        } else {
            d->kSide = d->kAvoid = 0;
            if (d->kStraight > 3.0f) {
                d->kRandTurn = 1;
                d->kTurnT = 1.5f + knightRand();
                d->kTurnRate = 20.0f + 20.0f * knightRand();
                if (2.0f * knightRand() - 1.0f <= 0.0f)
                    d->kTurnRate = -d->kTurnRate;
            }
            if (d->kRandTurn) {
                d->kTurnT -= dt;
                if (d->kTurnT < 0.0f)
                    d->kRandTurn = 0;
                else
                    d->kTurn = d->kTurnRate;
            }
        }
        if (fabsf(d->kTurn) <= 1e-6f)
            d->kStraight += dt;
        else
            d->kStraight = 0.0f;
        if ((d->kTarget = knightNearest(d->S.pos, 0.8f, NULL)) != NULL)
            knightSet(inst, d, KN_KICK);
        break;
    }
    case KN_KICK: {                 /* ST_KICK 0x2d7300 */
        COLLOBJ *car;
        d->kSpeed = d->kTurn = 0.0f;
        if (d->kT >= d->kKixLen) {
            knightSet(inst, d, KN_STAND);
            break;
        }
        if (d->kTarget && crocoCatchPos(d->kTarget, p)) {   /* turned to the target (r3xzAngleVector, signed) */
            to[0] = p[0] - d->S.pos[0], to[1] = 0.0f, to[2] = p[2] - d->S.pos[2];
            a = crocoAngle(to, d->S.dir);
            side = to[2] * d->S.dir[0] - to[0] * d->S.dir[2];
            if (side < 0.0f)
                a = -a;
            if (fabsf(a) > 10.0f)
                d->kTurn = a > 0.0f ? -240.0f : 240.0f;
        }
        if ((d->kT > 1.0f / 3.0f && d->kT < 2.0f / 3.0f) || (d->kT > 1.25f && d->kT < 1.5f)) {
            float mace[3];
            knightPlace(d, KN_A_MACE, mace);
            if ((car = knightNearest(mace, 0.4f + 0.25f, NULL)) != NULL) {
                knightKick(inst, d, car, mace);
                d->kKickSnd = 1;
            }
        }
        break;
    }
    }
    /* the physics: turned, moved along the facing, on the floor (_UpdatePhysPosDirByFloor 0x2d8730) */
    if (d->kTurn != 0.0f) {
        crocoTurnY(d->S.dir, d->kTurn * dt, d->S.dir);
        crocoFlatUnit(d->S.dir);
    }
    d->S.pos[0] += d->S.dir[0] * d->kSpeed * dt;
    d->S.pos[2] += d->S.dir[2] * d->kSpeed * dt;
    {
        float o[3], down[3] = {0.0f, -1.0f, 0.0f};
        COLLHIT hit;
        o[0] = d->S.pos[0], o[1] = d->S.pos[1] + 0.5f, o[2] = d->S.pos[2];
        memset(&hit, 0, sizeof(hit));
        if (collRay(g_scene, o, down, 1.0f, COLLQ_NO_INST, &hit))
            d->S.pos[1] = hit.point[1];
        else
            d->S.pos[1] -= 0.5f;
    }
    /* the dog's state for its sequence (the network's clients and their clips): walk run, kick attack */
    d->state = d->kst == KN_WALK ? DOG_RUN : d->kst == KN_KICK ? DOG_ATTACK : DOG_STAND;
}

/* AnimItemProcess 0x2d8f20: the items' clips (vanim: 0 Walk, 1 Kix's first pose, 2 Kix once - set at the state's
 * change) */
static void knightClip(R3DINST *inst, const DOG *d)
{
    if (d->kst == KN_WALK)
        vanimInstClip(inst, 0);
    else if (d->kst != KN_KICK)
        vanimInstClip(inst, 1);
}

/* OnSoundUpdate 0x2d93c0: the blow (1) once, the armour (0) while walking, else the armour stopped */
static void knightSound(DOG *d, SNDCHAN *ch)
{
    if (d->kKickSnd) {
        d->kKickSnd = 0;
        if (sndChannelCurrent(ch) != 1)
            sndChannelPlay(ch, 1);
    } else if (d->kst == KN_WALK) {
        if (sndChannelCurrent(ch) != 1)
            sndChannelPlay(ch, 0);
    } else if (sndChannelCurrent(ch) == 0) {
        sndChannelPlay(ch, -1);
    }
}

/* @ 0x519090  (a client's copy, 0x4a0b90: shown unless the host's newest part says off; no move or animation of
 * its own) */
static void dogTick(R3DINST *inst, float dt)
{
    DOG *d = (DOG *)inst->data;
    SNDCHAN *ch;
    if (!d->ready)
        return;
    if (!netObjRemote(inst)) {
        if (d->croco)
            crocoThink(inst, d, dt);    /* (modern CrocoAI: the PS2 crocodile in place of the dog's AI) */
        else if (d->knight)
            knightThink(inst, d, dt);   /* (modern KnightAI: the PS2 knight in place of the dog's AI) */
        else
            dogMove(inst, d, dt);
        instSetPosDir(inst, d->S.pos, d->S.dir);
        if (d->active)
            dogAnimate(inst, d->state, dt);
    } else {
        d->active = !netObjRemoteOff(inst);
        if (d->croco)
            crocoClient(inst, d);   /* (modern CrocoAI: the host's catch of this machine's car) */
    }
    if (d->active && d->croco && !netObjRemote(inst))
        crocoClip(inst, d);         /* (modern CrocoAI: Walk / Rest / Catch / Kix by the PS2 state) */
    else if (d->active && d->knight && !netObjRemote(inst))
        knightClip(inst, d);        /* (modern KnightAI: Walk / Kix's first pose / Kix by the PS2 state) */
    else if (d->active)             /* (modern: a mod model's vertex clips follow the state, src\modern\vanim.c) */
        vanimInstClip(inst, netObjRemote(inst) ? dogLogical(inst) : dogWanted(d->state));  /* (a client's
                                                         * copy has no state: the host's sequence says it) */
    ch = inst->snd[0];
    if (d->active && ch) {          /* the yelp of a hit (1), the bark while "attack" plays (0), else silence */
        int logical = dogLogical(inst);
        soundObjMove(inst);
        if (d->knight) {            /* (KnightAI: the PS2's sounds; a client's copy: the armour while it walks) */
            d->yelp = 0;
            if (!netObjRemote(inst))
                knightSound(d, ch);
            else if (sndChannelCurrent(ch) != 1)
                sndChannelPlay(ch, logical == 0 ? 0 : -1);
        } else if (d->yelp) {
            d->yelp = 0;
            sndChannelPlay(ch, 1);
        } else if (d->croco && !netObjRemote(inst)) {
            sndChannelPlay(ch, d->cst == CR_HOLD ? 0 : -1);     /* (CrocoAI: the jaws' sound while holding, as the
                                                                 * PS2's OnSoundUpdate 0x280d60 plays 0 then) */
        } else {
            sndChannelPlay(ch, logical == 2 ? 0 : -1);
        }
        if (sndChannelCurrent(ch) != d->logSound) {     /* (rebuild only: the log) */
            d->logSound = sndChannelCurrent(ch);
            logLevel(5, "DOG: %s sound %s%s\n", inst->name,
                     d->logSound >= 0 ? sndChannelSoundName(ch, d->logSound) : "off",
                     d->logSound >= 0 && !sndChannelHeard(ch) ? " (out of hearing)" : "");
        }
    }
    dogLog(inst, d);
}

typedef struct NODEFIND {
    const char *name;
    R3DOBJ *found;
} NODEFIND;

static int findNode(R3DOBJ *o, void *param)
{
    NODEFIND *f = (NODEFIND *)param;
    if (!strcmp(o->name, f->name)) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, findNode, param);
}

/* @ 0x4513e0  an object of the instance's tree by its name */
static R3DOBJ *dogNode(R3DINST *inst, const char *name)
{
    NODEFIND f;
    f.name = name;
    f.found = NULL;
    if (inst->root)
        findNode(inst->root, &f);
    return f.found;
}

/* @ 0x518cf0  the data, the INST's EVOL attackVolume (required), the home (the instance's place), the watcher
 * (volume A: a cylinder of radius 25, 10 high, from 5 below the home; volume B: attackVolume; watch times 2.0 / 0,
 * once, 30 degrees) and the five nodes of the spheres (each required) */
static int dogCreate(R3DINST *inst, const INSTSTART *st)
{
    DOG *d = (DOG *)memCalloc(1, sizeof(DOG));
    MODOBJ *obj, *src = st ? st->inst : NULL;
    VOLUME a, b;
    char val[32];
    if (!d)
        return 0;
    inst->data = d;
    d->inst = inst;
    d->coll.cls = CLS_DOG;
    d->coll.data = d;
    d->coll.matrix = inst->matrix;
    d->logState = d->logActive = d->logSound = -1;
    d->logSeq = -2;
    d->clother = -1;
    if (src && npcScriptString(src, "Path", "clother", val, sizeof(val)))
        d->clother = atoi(val);
    crocoParams(d, src);            /* (modern CrocoAI: the PS2 record's ranges, the script's section "Croco") */
    obj = src ? modFindName(src, "attackVolume", MOD_EVOL, 0) : NULL;
    if (!obj) {
        logErr("dog: attack volume not found");
        return 0;
    }
    mtxGetPos(inst->matrix, d->home);
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    a.type = VOL_CYLINDER;
    a.u.cyl[0] = d->home[0];
    a.u.cyl[1] = d->home[1] - 5.0f;
    a.u.cyl[2] = d->home[2];
    a.u.cyl[3] = 25.0f;
    a.u.cyl[4] = 10.0f;
    modVolGet(obj, &b);
    if (!netObjRemote(inst)) {      /* 0x4a0b90: a client's dog has no watcher (it follows the host's) */
        d->watch = npcWatchCreate(inst, &a, 2.0f, 0.0f, &b, 1, 30.0f);
        if (!d->watch)
            return 0;
    }
    if (!(d->lhand = dogNode(inst, "LHAND1")) || !(d->rhand = dogNode(inst, "RHAND1")) ||
        !(d->lfoot = dogNode(inst, "LFOOT2")) || !(d->rfoot = dogNode(inst, "RFOOT2")) ||
        !(d->head = dogNode(inst, "HEAD"))) {
        logLevel(5, "DOG: %s: a sphere node (LHAND1 / RHAND1 / LFOOT2 / RFOOT2 / HEAD) is missing\n", inst->name);
        return 0;
    }
    knightSetup(inst, d, src);      /* (modern KnightAI: the script's section "Knight") */
    logLevel(5, "DOG: %s: home %.2f %.2f %.2f, attackVolume type %i, clother %i\n", inst->name, d->home[0],
             d->home[1], d->home[2], b.type, d->clother);
    return 1;
}

/* @ 0x517970  the AI emulation's entry works while the dog is hidden (data + 4) */
static int dogAiActive(void *owner)
{
    DOG *d = (DOG *)((R3DINST *)owner)->data;
    return d && !d->active && !d->knight;  /* (KnightAI: the PS2 knight has no such emulation, nor the dog's line) */
}

/* @ 0x51a3c0  20 s after the car's last dog event (car data + 0x44c0), within 3.5, a ProbCheck draw */
static int dogAiPred(void *owner, COLLOBJ *car)
{
    return aiEmuNearCheck((R3DINST *)owner, car, &racerPhys(car)->aiEmuDog, 20.0f);
}

/* @ 0x51a4a0  the chat line 0x4e8d only */
static int dogAiReset(void *owner, COLLOBJ *car)
{
    (void)owner;
    chatLine(1, 0x4e8d, racerName(car));
    return 1;
}

/* @ 0x518f90  (its end: 0x51a390, the AI emulation's entry, src\game\aiemu.c) */
static int dogInit(R3DINST *inst, DOG *d)
{
    d->ready = 1;
    d->active = 0;
    d->attackTimer = 0.0f;
    d->approach = 0.0f;
    dogBodySetup(inst, d);
    if (!dogSeqInit(inst)) {
        logLevel(5, "DOG: %s: a sequence (run / stand / attack) is missing\n", inst->name);
        return 0;
    }
    dogSettings();
    if (d->clother != -1) {         /* Path / clother: the textures named dog* become "dog_1" (1) or "dog" (0) */
        TEXTURE *tex = texFind(d->clother ? "dog_1" : "dog");
        if (tex)
            instSwapTex(inst, "dog", tex);
        else
            logErr("NE MOGU ODET SOBAKU");
    }
    logLevel(5, "DOG: %s: sequences run %i stand %i attack %i; ConeAngle %.0f RadNear %.2f RadFar_Near %.2f "
                "RadFar_Far %.2f RadReach %.2f TimeAttack %.2f\n",
             inst->name, s_seq.seqIndex[0], s_seq.seqIndex[1], s_seq.seqIndex[2], s_set.coneAngle, s_set.radNear,
             s_set.radFarNear, s_set.radFarFar, s_set.radReach, s_set.timeAttack);
    aiEmuRegister(inst, dogAiActive, dogAiPred, dogAiReset, 1.1f);     /* 0x51a390 */
    crocoSetup(inst, d);            /* (modern CrocoCatch) */
    if (d->knight)
        knightStart(d);             /* (modern KnightAI: its start, after the body's) */
    return 1;
}

/* @ 0x518a60 'DOG$' */
int dogProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    DOG *d;
    int res = 0, r;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {                  /* the messages of every level */
    case 5:
    case 6:
    case GMP_TIMER_CLASS:
        return 1;
    case GMP_INIT_MAP:
        return 1;
    case GMP_TERM_MAP:
        memset(s_held, 0, sizeof(s_held));     /* (modern CrocoAI: the held remote cars) */
        memset(s_knCar, 0, sizeof(s_knCar));   /* (modern KnightAI: the cars' last kicks) */
        return 1;
    case GMP_INIT_APP:              /* 0x518cd0 (its 0x47b0a0("dog", 0, 0) is not rebuilt) */
        return dogClassInit();
    case GMP_TERM_APP:              /* 0x507450: empty */
        return 1;
    }
    if (!self)
        return 0;
    d = g_scene ? (DOG *)inst->data : NULL;          /* (rebuild only) not after the scene went */
    switch (msg) {
    case GMP_CREATE:
        return dogCreate(inst, (const INSTSTART *)param);
    case GMP_DESTROY:               /* 0x518f40 */
        if (g_scene && inst->magic && d) {
            npcWatchFree(d->watch);
            memFree(d);
            inst->data = NULL;
        }
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TIMER:                 /* when the game is not idle */
        if (d && !gmpIsGMPIdle()) {
            dogTick(inst, g_gmp.dt);
            if (d->active)
                npcShadowAdd(inst);     /* (modern CreatureShadows, src\modern\npcshadow.c) */
        }
        netObjPost(msg, param, inst);   /* (0x4a4680's network part, src/net/netobj.c) */
        return 1;
    case 0x25b:                     /* a client: the host's dog in the GSRV bundle (0x4a4680 -> 0x4ec100) */
        netObjPost(msg, param, inst);
        return 1;
    case 0x68:                      /* drawn only while active */
        if (d && d->active)
            rendInstDraw(inst, NULL);
        return 1;
    case GMP_INIT:
        r = d ? dogInit(inst, d) : 0;
        if (r && !d->listed) {      /* interim place of 0x533220 */
            collRegAddObject(&d->coll);
            d->listed = 1;
        }
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, r);
    case GMP_TERM:                  /* 0x519070: 0x510a90 (the AI emulation's entry removed), 0x507450 (empty) */
        aiEmuUnregister(inst);
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, 1);
    case 0x85:
        dogSettings();
        return 1;
    case 0x259:
        return 1;
    case 0x27e:                     /* the race's reset: hidden until a car is near again */
        if (d)
            d->active = 0;
        if (d && d->knight && !netObjRemote(inst)) {
            knightStart(d);         /* (KnightAI: OnBeforeStartRace -> _InitAllByData 0x2d8930) */
            memset(s_knCar, 0, sizeof(s_knCar));
        }
        return 1;
    }
    return 0;
}

/* ---- the class-pair collisions ---- */

/* @ 0x518990  while active: five spheres of radius 0.2 at the world places of LHAND1, RHAND1, LFOOT2, RFOOT2 and
 * HEAD (0x44e610); none while hidden */
static void dogSpheres(COLLOBJ *obj, int *n, float (*s)[4])
{
    DOG *d = (DOG *)obj->data;
    R3DOBJ *nodes[5];
    int i;
    *n = 0;
    if (!d->active)
        return;
    if (d->croco) {     /* (modern CrocoCatch) the PC dog's nodes lie far from the long body: five spheres along it,
                         * tail to jaws (sphere 4, the "head", at the front), so a car can hit the crocodile
                         * (2026-12-10, the user: it could not be hit) */
        const float *m = d->inst->matrix;
        float w = d->body[1][0] - d->body[0][0], h = d->body[1][1] - d->body[0][1], r = 0.5f * (w < h ? w : h);
        float l[3];
        int j;
        if (r < 0.2f)
            r = 0.2f;
        if (r > 0.6f)
            r = 0.6f;
        for (i = 0; i < 5; i++) {
            l[0] = 0.5f * (d->body[0][0] + d->body[1][0]);
            l[1] = d->body[0][1] + r;
            l[2] = d->body[0][2] + r + (d->body[1][2] - d->body[0][2] - 2.0f * r) * (float)i * 0.25f;
            for (j = 0; j < 3; j++)
                s[i][j] = l[0] * m[j] + l[1] * m[4 + j] + l[2] * m[8 + j] + m[12 + j];
            s[i][3] = r;
        }
        *n = 5;
        return;
    }
    if (d->knight) {    /* (KnightAI: GetSpheresInfo 0x2d8a30 - the body at Spine_1, the
                         * legs along the knees' x axes, the mace's head while kicking; a client's copy: kicking while
                         * the host's sequence is the attack) */
        static const int anc[4] = {KN_A_LKNEE1, KN_A_LKNEE2, KN_A_RKNEE1, KN_A_RKNEE2};
        knightPlace(d, KN_A_SPINE, s[0]);
        memcpy(s[1], s[0], 3 * sizeof(float));
        s[0][1] -= 0.05f, s[0][3] = 0.35f;
        s[1][1] += 0.45f, s[1][3] = 0.35f;
        for (i = 0; i < 4; i++) {
            knightPlace(d, anc[i], s[2 + i]);
            s[2 + i][3] = 0.2f;
        }
        *n = 6;
        if (netObjRemote(d->inst) ? dogLogical(d->inst) == 2 : d->kst == KN_KICK) {
            knightPlace(d, KN_A_MACE, s[6]);
            s[6][3] = 0.25f;
            *n = 7;
        }
        return;
    }
    nodes[0] = d->lhand, nodes[1] = d->rhand, nodes[2] = d->lfoot, nodes[3] = d->rfoot, nodes[4] = d->head;
    for (i = 0; i < 5; i++) {
        mtxGetPos(nodes[i]->world, s[i]);
        s[i][3] = 0.2f;
        *n = *n + 1;
    }
}

/* @ 0x534b40  a car against a dog: nothing for a car whose + 0x4c is set. A car faster than 15 km/h (0x50b810)
 * makes the dog yelp (dog + 0xc); for the active car of player 0 or 1 with + 0x56fc over 2 s: "Great hit!"
 * (0x4f3900(car, 5.0), + 0x5748 counted, + 0x56ec = 1), + 0x56fc = 0. Always: car + 0x4430 = 0, the car leaves its
 * path (0x4fdb40), it is kicked away from the dog's sphere with 0.5 along and 0.12 up (0x4f3790); when the head
 * (sphere 4) was hit and + 0x5700 is over 5 s: the chat line 0x4e8d with the car's name (0x4a4dc0(car, 1, 1); the
 * network's remote dog does not say it), + 0x5700 = 0. Then the car is answered like a level contact made between
 * its centre of mass and the spheres' contact point (0x534d50, the response's 7th argument; 0x4f08a0(1, contact,
 * 0)). Above 15 km/h also the car's sound event (+ 0xe7f4 = 1, 0x534b9a). */
static int carDogHit(COLLOBJ *car, COLLOBJ *dog, int ia, int ib, const float *sa, const float *sb,
                     const float *point, const float *normal)
{
    CARPHYS *c = racerPhys(car);
    DOG *d = (DOG *)dog->data;
    CARCONTACT ct;
    double kmh;
    (void)ia, (void)sa, (void)normal;
    if (c->noHit)
        return 1;
    kmh = sfxSpeedKmh(c->rb.vel);
    padContact(c, PADHIT_DOG, (float)kmh);  /* (modern) the pad's rumble */
    if (d->knight) {                /* (KnightAI: car _OnImpact_Knight 0x2789d0 - the knight an immovable body, no dog's
                                     * yelp, award, kick or chat line; its OnImpact 0x2d8a10 ends the start's wait) */
        if (15.0f < kmh)
            c->hitObject = 1;
        if (d->kst != KN_HIDDEN && d->kWait) {
            d->kWait = 0;
            logLevel(5, "DOG: %s hit by %s at %.1f km/h: it stops waiting (KnightAI)\n", d->inst->name,
                     racerName(car), kmh);
        }
        racerOffPath(car);
        memset(&ct, 0, sizeof(ct));
        ct.bodyA = &c->rb;
        ct.bodyB = NULL;
        ct.valid = 1;
        contactFromCentres(c->rb.pos, point, &ct);
        contactSolve(1, &ct, 0, NULL);
        return 1;
    }
    if (15.0f < kmh) {
        c->hitObject = 1;           /* 0x534b9a: the car's sound event + 0xe7f4 */
        d->yelp = 1;
        padHitSound(c, d->inst->snd[0], 1, PADHIT_DOG, (float)kmh, 500);    /* (modern) PadSpeaker */
        if (d->logHits < 8) {       /* (rebuild only: the log) */
            logLevel(5, "DOG: %s hit by a car at %.1f km/h on sphere %i (0x534b40)\n", d->inst->name, kmh, ib);
            d->logHits++;
        }
        if (racerIsActive(car) && 2.0f < c->godTime) {
            racerHitAward(car, 1);
            c->godTime = 0.0f;
        }
    }
    if (d->croco && d->cst == CR_IDLE && d->armed && !d->hitArmed) {   /* (CrocoAI: croc OnImpact 0x280670 - a hit
                                                         * while a car is behind it: the tail kick in 0.35 s) */
        d->tKick = 0.0f;
        d->hitArmed = 1;
    }
    c->airTime = 0.0f;
    racerOffPath(car);
    carKick(car, sb, 0.5f, 0.12f);
    if (ib == 4 && 5.0f < c->dogChatTime) {
        if (chatGate(c->mode, 1, 1))
            chatLine(1, 0x4e8d, racerName(car));
        c->dogChatTime = 0.0f;
    }
    memset(&ct, 0, sizeof(ct));
    ct.bodyA = &c->rb;
    ct.bodyB = NULL;
    ct.valid = 1;
    contactFromCentres(c->rb.pos, point, &ct);
    contactSolve(1, &ct, 0, NULL);
    return 1;
}

/* the Dog's part of 0x534e70: the class's sphere getter and the car-dog pair (no pre-filter) */
int dogCollRegister(void)
{
    return collRegClass(CLS_DOG, dogSpheres) && collRegPair(CLS_CAR, CLS_DOG, NULL, carDogHit);
}
