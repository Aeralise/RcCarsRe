/* The Spider class ('SPDR' 0x514eb0, registered by 0x4a37a0 with priority 0x3a): the spiders of country_1 (3),
 * country_3 (2) and urban_1 (1). A spider waits hidden; when a racing car enters its INST's visibilityVolume (an
 * EVOL prism) it comes out of one of its holes (the INST's MARKs hole1, hole2 .., 2 .. 32 of them, chosen at random)
 * and walks ("run", 0.25 forward) to another one, where it disappears. A car within 1.8 (x / z) makes it flee
 * sideways from the car's way ("runQuick" at 3 x speed, 1.65 forward); a car touching its sphere (CdtRad, CdtShiftY
 * above its feet) squashes it ("hide", flat on the ground by HeightFloorDead) until it appears anew. It shares the
 * Dog's body controller 0x4738d0, the move 0x473130 (a 0.05 sphere 0.05 above its feet, record flags 10 as the
 * Dog's: none of the move's capsule / second shape / filter / callback paths) and the ground ray 0x5124a0.
 * Read from the disassembly 0x514e20 - 0x5160ff, 0x5348e0 - 0x5349e8 and the decompiles of the same functions.
 *
 * Rebuilt: the handler 0x514eb0, the sphere 0x514e20, the class's init 0x515140 (0x515d90 the transition table
 * 0x51a210, 0x515c90 the settings), create 0x515170, destroy 0x5152b0, init 0x5152e0 (0x515390 the body, 0x515db0
 * the sequences, 0x515f10 the play table), term 0x515320, the tick 0x515330, the move 0x5155a0, the decisions
 * 0x5156e0 (0x5159b0 the volume, 0x515af0 a hole, 0x515bd0 the nearest car, 0x515a50 the way out), the ground
 * 0x515b20, the animation 0x515e30 / 0x515f40 / 0x515fa0 / 0x515fc0 / 0x515fe0 / 0x515ef0 and the response
 * 0x5348e0 / 0x514e90.
 *
 * Interim (not rebuilt):
 *  - the handler is not the original's dispatch table; the game's post procedure part is lvlObjPost (lvlobj.c);
 *  - 0x47b0a0("spider", 0, 0) (a debug variable); 0x5098d0 / 0x4fce40 at the map's init / term return at once;
 *  - the nearest car (0x515bd0) is looked for among the race's cars (racerCar) instead of the scene's '$CAR'
 *    instances;
 *  - the object is listed for the collisions at GMP_INIT (collRegAddObject) instead of 0x533220's scene walk;
 *  - "KOLYA, SPIDER PROVALILSYA !!!" (0x401220 every frame the ground ray misses) is logged for the first 8 misses.
 * No projected shadow and no light map tint in the original; with [Lighting] Shadows=realtime the spider is a caster
 * of the shadow map (src\modern\rtshadow.c). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "rend.h"
#include "geom.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collreg.h"
#include "carphys.h"
#include "carcoll.h"
#include "racers.h"
#include "settings.h"
#include "volume.h"
#include "npcbody.h"
#include "lvlobj.h"
#include "netobj.h"
#include "netsync.h"
#include "mod.h"
#include "dog.h"
#include "spider.h"
#include "gamepad.h"
#include "npcshadow.h"
#include "snd.h"
#include "vanim.h"                  /* (modern: a mod model's vertex clips) */
#include "modern.h"                 /* (modern: SolidAnimals) */

#define CLS_SPIDER GMP_FOURCC('S', 'P', 'D', 'R')       /* 0x53504452 */
#define CLS_CAR GMP_FOURCC('$', 'C', 'A', 'R')

#define SPIDER_WALK  2              /* the state flags (data + 0x390) */
#define SPIDER_DEAD  8
#define SPIDER_FLEE  0x10
#define SPIDER_HOLES 32
#define SPIDER_SOLID_MAX 6          /* (modern SolidAnimals) at most this many spheres along a body */
#define SPIDER_SOLID_MIN 0.4f       /* a model at least this long (x or z) is solid: the PS2 hens 0.52, pigs 0.71;
                                     * the bugs 0.25 and the frogs stay squashable */

typedef struct SPIDER {             /* 0x394 bytes in the original (0x515170); its offsets */
    int ready;                      /* +0x000 set by the init */
    int visible;                    /* +0x004 a racing car is in the volume: drawn, moving, colliding */
    NPCPARAMS P;                    /* +0x008 (+ 0x3c standHeight: HeightFloor, or HeightFloorDead) */
    NPCSTATE S;                     /* +0x088 +0x90 position, +0xa0 direction */
    NPCGROUND G;                    /* +0x0d4 +0xec the ground's distance, +0xf0 its flags */
    NPCMOVEREC move;                /* +0x110 {10, -0.05, 0, 0.05}: a 0.05 sphere 0.05 above the feet */
    float reach;                    /* +0x150 0.05: the target hole is reached within this (x / z) */
    float target[3];                /* +0x154 the hole it walks to */
    PRISM vol;                      /* +0x160 visibilityVolume (an EVOL of type 2) */
    int nHoles;                     /* +0x20c */
    float hole[SPIDER_HOLES][3];    /* +0x210 */
    unsigned state;                 /* +0x390 SPIDER_* */
    /* rebuild only */
    R3DINST *inst;
    COLLOBJ coll;
    int listed;
    float over;                     /* (0x14eef8c is the class's: kept per spider) */
    int logVisible, logState, logSeq, logMiss, logHits;
    float sndClock;                 /* (modern: the PS2 animals' sound timer, spiderSound) */
    unsigned sndState;              /* (modern: the state the last sound was chosen in) */
    int logSound;
    int solidN;                     /* (modern SolidAnimals: the body's spheres, spiderSolidMeasure; 0: the original) */
    float solidR;
    float solidC[SPIDER_SOLID_MAX][3];  /* their centres in the model's own frame */
} SPIDER;

typedef char spider_check[offsetof(SPIDER, P) == 8 && offsetof(SPIDER, S) == 0x88 && offsetof(SPIDER, G) == 0xd4 &&
                          offsetof(SPIDER, move) == 0x110 ? 1 : -1];

static float s_cdtRad;              /* 0x14eeda0 CdtRad x 0.01 */
static float s_cdtShiftY;           /* 0x14eeda4 CdtShiftY x 0.01 - 1 */
static float s_heightFloor;         /* 0x14eeda8 HeightFloor x 0.001 */
static float s_heightFloorDead;     /* 0x14eedac HeightFloorDead x 0.001 */
static const char *const s_names[3] = {"run", "runQuick", "hide"};     /* 0x5743c4 */
static NPCSEQTAB s_seq = {3};       /* 0x14eedb0 seqIndex, 0x14eedfc logical, 0x14eedc0 play, 0x14eedf0 trans */

/* @ 0x515c90 */
static void spiderSettings(void)
{
    int v;
    if (setGetInt("Spider", "CdtRad", &v))
        s_cdtRad = (float)(unsigned)v * 0.01f;
    if (setGetInt("Spider", "CdtShiftY", &v))
        s_cdtShiftY = (float)(unsigned)v * 0.01f - 1.0f;
    if (setGetInt("Spider", "HeightFloor", &v))
        s_heightFloor = (float)(unsigned)v * 0.001f;
    if (setGetInt("Spider", "HeightFloorDead", &v))
        s_heightFloorDead = (float)(unsigned)v * 0.001f;
}

/* @ 0x515140 (the class's 0x69): the transition table (0x515d90 -> 0x51a210: every change but the one to itself),
 * the settings */
static int spiderClassInit(void)
{
    int i, k;
    for (i = 0; i < 3; i++)
        for (k = 0; k < 3; k++)
            s_seq.trans[i * 3 + k] = (signed char)(i == k ? -1 : 0);
    spiderSettings();
    logLevel(5, "SPIDER: class: CdtRad %.2f CdtShiftY %.2f HeightFloor %.3f HeightFloorDead %.3f\n", s_cdtRad,
             s_cdtShiftY, s_heightFloor, s_heightFloorDead);
    return 1;
}

static int spiderLogical(const R3DINST *inst)       /* (the rebuild's guard: outside the table 0) */
{
    return inst->seqCur >= 0 && inst->seqCur < NPC_MAXSEQ ? s_seq.logical[inst->seqCur] : 0;
}

/* @ 0x515fa0 / 0x515fc0  the wanted logical sequence: squashed "hide", fleeing "runQuick", else "run" */
static int spiderWanted(unsigned state)
{
    if (state & SPIDER_DEAD)
        return 2;
    return (int)((state & SPIDER_FLEE) >> 4);
}

/* @ 0x515e30  one animation step: 0x515f40 (a change to the wanted sequence, at once: blend -1), the advance by dt
 * (backwards for a play direction 2) times 0x515fe0 (3.0 for "runQuick", else 1.0), the follower of a once-played
 * sequence (blend 0.2; "hide" has none) */
static void spiderAnimate(R3DINST *inst, SPIDER *d, unsigned state, float dt)
{
    int cur, want, blending, ended, n;
    float t;
    if (inst->seqCur < 0 || inst->seqCur >= NPC_MAXSEQ)     /* (rebuild only: the original indexes unchecked) */
        return;
    cur = spiderLogical(inst);
    want = spiderWanted(state);
    if (want != cur && s_seq.trans[want + cur * 3] >= 0 && s_seq.seqIndex[want] >= 0)
        instBlendTo(inst, s_seq.seqIndex[want], s_seq.play[want].nextStart, -1.0f);
    blending = inst->blending;
    cur = spiderLogical(inst);
    t = dt;
    if (!blending && s_seq.play[cur].dir == 2)
        t = -dt;
    ended = instAdvance(inst, (float)((cur == 1 ? 3.0 : 1.0) * t), s_seq.play[cur].mode, &d->over);
    if (ended && !blending && s_seq.play[cur].mode == 1 && (n = s_seq.play[cur].next) != -1 && s_seq.seqIndex[n] >= 0)
        instBlendTo(inst, s_seq.seqIndex[n], s_seq.play[n].nextStart, 0.2f);
}

/* @ 0x515db0  the three sequences by name (a missing one stays -1), the play table 0x515f10 (every entry loops
 * forward without a follower; "hide" is played once) and "run" from 0 */
static int spiderSeqInit(R3DINST *inst)
{
    int i, k;
    for (i = 0; i < 3; i++) {
        k = instFindSeq(inst, s_names[i]);
        if (k < 0 || k >= inst->nSeq || k >= NPC_MAXSEQ) {
            s_seq.seqIndex[i] = -1;
        } else {
            s_seq.seqIndex[i] = k;
            s_seq.logical[k] = i;
        }
    }
    for (i = 0; i < 3; i++) {
        s_seq.play[i].dir = 1;
        s_seq.play[i].mode = 0;
        s_seq.play[i].next = -1;
        s_seq.play[i].nextStart = 0.0f;
    }
    s_seq.play[2].mode = 1;
    if (s_seq.seqIndex[0] >= 0)     /* (rebuild only: the original sets -1) */
        instSetSeq(inst, s_seq.seqIndex[0], 0.0f);
    return 1;
}

/* @ 0x515b20  the ground under the spider: the ray down from 0.05 above its feet; on a hit the record with the
 * distance from the feet, else the error and, when the record was valid, 10 */
static void spiderGround(SPIDER *d)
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
        logErr("KOLYA, SPIDER PROVALILSYA !!!");
        d->logMiss++;
    }
    if (d->G.flags & 4)
        d->G.dist = 10.0f;
}

/* @ 0x515390  the body's parameters, its state from the instance (the place, the z axis flattened: (1, 0, 0) when
 * shorter than 1e-6; pitch -10), the move record, then the ground */
static void spiderBodySetup(R3DINST *inst, SPIDER *d)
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
    P->runSpeed = 2.0f;
    P->strafeRunSpeed = 2.0f;
    P->runAccel = 2.0f;
    P->strafeRunAccel = 2.0f;
    P->fwdSpeed = 1.0f;
    P->strafeSpeed = 1.0f;
    P->jumpGravity = 1.0f;
    P->backSpeed = -1.0f;
    P->fwdDecel = -20.0f;
    P->fwdAccel = 20.0f;
    P->strafeDecel = -70.0f;
    P->strafeAccel = 70.0f;
    P->standHeight = 0.01f;
    P->maxFollow = 10.0f;
    P->gravity = 10.0f;
    P->turnRate = 160.0f;
    P->pitchRate = 125.0f;
    P->pitchUp = 88.0f;
    P->pitchDown = -88.0f;
    P->flying = 0;
    P->jumpSpeed = 5.0f;
    d->S.flags = 0;
    d->S.pitch = -10.0f;
    d->S.dir[0] = dir[0], d->S.dir[1] = dir[1], d->S.dir[2] = dir[2];
    d->S.pos[0] = pos[0], d->S.pos[1] = pos[1], d->S.pos[2] = pos[2];
    d->move.flags = 10;
    d->move.shape[2] = 0.05f;
    d->move.shape[0] = -0.05f;
    spiderGround(d);
}

/* @ 0x5159b0  1 when a racing car is in the volume (0x5359b0); *outside: the spider itself is not in it */
static int spiderSeen(R3DINST *inst, SPIDER *d, int *outside)
{
    VOLUME v;
    float p[3];
    *outside = 0;
    memset(&v, 0, sizeof(v));
    v.type = VOL_PRISM;
    v.u.prism = d->vol;
    if (!npcCarInVolume(&v))
        return 0;
    mtxGetPos(inst->matrix, p);
    if (!prismHasPoint(p, &d->vol))
        *outside = 1;
    return 1;
}

/* @ 0x515af0  a random hole other than `not` (0 with fewer than two) */
static int spiderHole(int n, int not_)
{
    int r;
    if (n <= 1)
        return 0;
    do
        r = rand();
    while (r % n == not_);
    return r % n;
}

/* @ 0x515bd0  the nearest car (x / z) within `range`, NULL none (interim: the race's cars, see the header) */
static COLLOBJ *spiderNearestCar(const float *p, float range, const float **vel)
{
    COLLOBJ *best = NULL, *obj;
    const float *m, *v;
    float c[3], d, bestD = 2e+06f;
    int i;
    for (i = 0; racerCar(i, &m, NULL, &v, &obj); i++) {
        mtxGetPos(m, c);
        d = sqrtf((c[0] - p[0]) * (c[0] - p[0]) + (c[2] - p[2]) * (c[2] - p[2]));
        if (best && bestD <= d)
            continue;
        best = obj;
        bestD = d;
        *vel = v;
    }
    if (range < bestD)
        return NULL;
    return best;
}

/* @ 0x515a50  the way out of a car's way: across its velocity (up x v), on the spider's side */
static void spiderAway(const float *carPos, const float *carVel, const float *pos, float *out)
{
    float vx = carVel[0], vz = carVel[2], z;
    out[0] = 1.0f * vz;
    out[1] = 0.0f * vx - 0.0f * vz;
    z = -(1.0f * vx);
    out[2] = z;
    if ((pos[0] - carPos[0]) * out[0] + z * (pos[2] - carPos[2]) < 0.0f) {
        out[0] = -out[0];
        out[1] = -out[1];
        out[2] = -out[2];
    }
}

/* @ 0x5156e0  the decisions and the inputs for the body; 0: no body step. A car newly in the volume (or the spider
 * outside it): out of a random hole, on the ground, towards another hole; squashed: flat; a car within 1.8: away
 * from its way, fast; else on to the hole (reached: hidden) */
static int spiderThink(R3DINST *inst, SPIDER *d, float *in)
{
    COLLOBJ *car;
    const float *cv = NULL;
    float p[3], z[3], v[3], side, fwd;
    int seen, outside;
    memset(in, 0, 6 * sizeof(float));
    d->P.standHeight = s_heightFloor;
    seen = spiderSeen(inst, d, &outside);
    if ((seen != d->visible || outside) && (d->visible = seen) != 0) {
        int a = spiderHole(d->nHoles, -1), b = spiderHole(d->nHoles, a);
        float f;
        d->S.pos[0] = d->hole[a][0];
        d->S.pos[1] = d->hole[a][1];
        d->S.pos[2] = d->hole[a][2];
        d->S.pos[1] = d->S.pos[1] + 1.0f;
        spiderGround(d);
        f = (d->G.dist - d->P.standHeight) - 0.01f;
        d->S.pos[1] = d->S.pos[1] - f;
        d->G.dist = d->G.dist - f;
        d->target[0] = d->hole[b][0];
        d->target[1] = d->hole[b][1];
        d->reach = 0.05f;
        d->state = SPIDER_WALK;
        d->target[2] = d->hole[b][2];
        return 1;
    }
    if (!d->visible)
        return 0;
    if (d->state & SPIDER_DEAD) {
        d->P.standHeight = s_heightFloorDead;
        return 1;
    }
    mtxGetPos(inst->matrix, p);
    mtxGetAxisZ(inst->matrix, z);
    if (!(car = spiderNearestCar(p, 1.8f, &cv))) {
        v[0] = d->target[0] - p[0];
        v[1] = d->target[1] - p[1];
        v[2] = d->target[2] - p[2];
        if (sqrtf(v[0] * v[0] + v[2] * v[2]) < d->reach) {
            d->visible = 0;
            return 0;
        }
        in[0] = 0.25f;
        d->state = SPIDER_WALK;
    } else {
        float c[3];
        mtxGetPos(car->matrix, c);
        spiderAway(c, cv, p, v);
        in[0] = 1.65f;
        d->state = SPIDER_FLEE;
    }
    vec2SideFwd(z, v, &side, &fwd);
    if (0.05f < fabsf(side) || fwd < 0.0f)
        in[1] = (side < 0.0f ? -1.0f : 1.0f) * 0.67f;
    return 1;
}

/* @ 0x5155a0  think, the body's step, the move through the level (0x473130), the ground */
static void spiderMove(R3DINST *inst, SPIDER *d, float dt)
{
    float in[6], out[4], t[3], k;
    if (!spiderThink(inst, d, in))
        return;
    npcBodyStep(&d->S, &d->P, in, &d->G, out, dt, NULL, NULL);
    k = dt * d->S.extraVy;
    t[0] = d->S.pos[0] + (0.0f * k + dt * d->S.vel[0]);         /* up (0, 1, 0) 0x55e9a0 */
    t[1] = d->S.pos[1] + (1.0f * k + dt * d->S.vel[1]);
    t[2] = d->S.pos[2] + (0.0f * k + dt * d->S.vel[2]);
    npcMove(g_scene, d->S.pos, t, &d->move, NULL, NULL);
    spiderGround(d);
}

/* (rebuild only) the log of the changes */
static void spiderLog(R3DINST *inst, SPIDER *d)
{
    if (d->visible != d->logVisible) {
        logLevel(5, "SPIDER: %s %s at %.2f %.2f %.2f%s\n", inst->name, d->visible ? "appears" : "hidden",
                 d->S.pos[0], d->S.pos[1], d->S.pos[2],
                 d->visible ? "" : d->logVisible == 1 ? " (hole reached or no car in the volume)" : "");
        d->logVisible = d->visible;
    }
    if (d->visible && (int)d->state != d->logState) {
        logLevel(5, "SPIDER: %s state %s\n", inst->name,
                 d->state & SPIDER_DEAD ? "squashed" : d->state & SPIDER_FLEE ? "flees" : "walks");
        d->logState = (int)d->state;
    }
    if (d->visible && inst->seqCur != d->logSeq) {
        logLevel(5, "SPIDER: %s sequence %i \"%s\"\n", inst->name, inst->seqCur,
                 inst->seqCur >= 0 && inst->seqCur < inst->nSeq ? inst->seq[inst->seqCur].name : "");
        d->logSeq = inst->seqCur;
    }
}

/* (modern) the chance of the PS2's r3dIsProbability(p) (0x12d3d0: p % a call, called once a frame by the sound
 * updates, 50 frames a second on the PAL PS2) over dt seconds */
static int spiderChance(float pct, float dt)
{
    double p = 1.0 - pow(1.0 - pct * 0.01, dt * 50.0);
    return rand() < p * RAND_MAX;
}

/* (modern) the converted PS2 animals' voices. The Spider class has no sound; a mod model may carry a sound channel
 * (research\ps2\build_ps2_animals.py: its name says whose rules, sound 0 the calm one, 1 the alarm) played by the
 * PS2 classes' OnSoundUpdate rules, the Spider's walk / flee standing for the PS2's walk / run:
 *  - ps2_pig (pig::OBJ_PIG::OnSoundUpdate 0x28e640, mode 0): walking the grunt (0), running the squeal (1);
 *  - ps2_hen (the same, mode 1): only running, when the channel is free and in the first second of every three,
 *    one of the two at 50 %;
 *  - ps2_frog (frog::OBJ_FROG::OnSoundUpdate 0x274370): sitting the croak (0) when free, 1 % a frame; the jump (1)
 *    as it starts - here as it starts to flee and whenever free while it flees;
 * hidden or squashed, silence (the PS2 stops the channel when the animal is not there). */
static void spiderSound(R3DINST *inst, SPIDER *d, float dt)
{
    SNDCHAN *ch = inst->snd[0];
    const char *kind;
    int flee, want = -2;
    if (!ch)
        return;
    kind = sndChannelName(ch);
    flee = (d->state & SPIDER_FLEE) != 0;
    if (!d->visible || (d->state & SPIDER_DEAD)) {
        if (sndChannelCurrent(ch) >= 0)
            sndChannelPlay(ch, -1);
    } else {
        soundObjMove(inst);
        d->sndClock += dt;
        if (d->sndClock > 3000.0f)
            d->sndClock -= 3000.0f;
        if (kind && strstr(kind, "frog")) {
            if (flee && (!(d->sndState & SPIDER_FLEE) || !sndChannelPlaying(ch)))
                want = 1;
            else if (!flee && !sndChannelPlaying(ch) && spiderChance(1.0f, dt))
                want = 0;
        } else if (kind && strstr(kind, "hen")) {
            if (flee && !sndChannelPlaying(ch) && fmodf(d->sndClock, 3.0f) < 1.0f)
                want = rand() < RAND_MAX / 2 ? 0 : 1;
        } else if (kind && strstr(kind, "pig"))
            want = flee ? 1 : 0;
        if (want >= 0)
            sndChannelPlay(ch, want);
    }
    d->sndState = d->state;
    if (sndChannelCurrent(ch) != d->logSound) {     /* (the log) */
        d->logSound = sndChannelCurrent(ch);
        logLevel(5, "SPIDER: %s sound %s\n", inst->name, d->logSound >= 0 ? sndChannelSoundName(ch, d->logSound) :
                 "off");
    }
}

/* @ 0x515170  the data, the INST's visibilityVolume (a prism EVOL, required) and its MARKs hole1, hole2 .. (at
 * least 2, at most 32) */
static int spiderCreate(R3DINST *inst, const INSTSTART *st)
{
    SPIDER *d = (SPIDER *)memCalloc(1, sizeof(SPIDER));
    MODOBJ *src = st ? st->inst : NULL, *o;
    VOLUME v;
    char name[0x20];
    if (!d)
        return 0;
    inst->data = d;
    d->inst = inst;
    d->coll.cls = CLS_SPIDER;
    d->coll.data = d;
    d->coll.matrix = inst->matrix;
    d->logVisible = d->logState = -1;
    d->logSeq = -2;
    o = src ? modFindName(src, "visibilityVolume", MOD_EVOL, 0) : NULL;
    memset(&v, 0, sizeof(v));
    if (o)
        modVolGet(o, &v);
    if (!o || v.type != VOL_PRISM) {
        logErr("spider: visibility volume not found or it is not prism");
        return 0;
    }
    d->vol = v.u.prism;
    for (d->nHoles = 0;;) {
        _snprintf(name, sizeof(name), "hole%d", d->nHoles + 1);
        name[sizeof(name) - 1] = 0;
        if (!(o = modFindName(src, name, MOD_MARK, 0))) {
            if (d->nHoles < 2) {
                logErr("spider: too few holes. Please specify at least two holes!");
                return 0;
            }
            break;
        }
        if (d->nHoles > SPIDER_HOLES - 1) {
            logErr("spider: too many holes");
            return 0;
        }
        memcpy(d->hole[d->nHoles], modMarkPos(o), sizeof(d->hole[0]));
        d->nHoles++;
    }
    logLevel(5, "SPIDER: %s: %i holes, the first at %.2f %.2f %.2f\n", inst->name, d->nHoles, d->hole[0][0],
             d->hole[0][1], d->hole[0][2]);
    return 1;
}

/* @ 0x5152e0  ready, hidden, the body, the sequences */
static int spiderInit(R3DINST *inst, SPIDER *d)
{
    d->ready = 1;
    d->visible = 0;
    spiderBodySetup(inst, d);
    if (!spiderSeqInit(inst))
        return 0;
    logLevel(5, "SPIDER: %s: sequences run %i runQuick %i hide %i\n", inst->name, s_seq.seqIndex[0],
             s_seq.seqIndex[1], s_seq.seqIndex[2]);
    return 1;
}

/* ---- (modern) SolidAnimals ----
 * (2026-12-10, a player: "pigs and chicken are untouchable, you can drive through them") the Spider class was made
 * for the bugs: one CdtRad (0.23) sphere CdtShiftY (0.24) under its place, squashed by a touching car. The PS2 pigs
 * and hens of the extension mod are spiders too (their PS2 class flees from the cars the same way) but much bigger;
 * a car drove through them. With RcCarsRe.ini [Gameplay] SolidAnimals=1 (default) a spider whose model is at least
 * SPIDER_SOLID_MIN long gets a row of spheres filling its body (as wide as the body, along its longer side, resting
 * on its feet) and is never squashed: the car is answered as by the original's contact, so it stops against the
 * animal, which then flees as before. The model's vertices are read in its own frame (the converted animals are one
 * mesh at the template's identity place; a child object's own place is not applied). */
typedef struct SOLIDBOX {
    float lo[3], hi[3];
    int any;
} SOLIDBOX;

static int measureVerts(R3DOBJ *o, void *param)
{
    SOLIDBOX *b = (SOLIDBOX *)param;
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
    objForAllChild(o, measureVerts, param);     /* (the children are a ring) */
    return 1;
}

static void spiderSolidMeasure(R3DINST *inst, SPIDER *d)
{
    SOLIDBOX b;
    float *lo = b.lo, *hi = b.hi, len, wid, r, a0, a1;
    int la, n, i;
    d->solidN = 0;
    if (!g_modern.solidAnimals || !inst->root)
        return;
    memset(&b, 0, sizeof(b));
    measureVerts(inst->root, &b);
    if (!b.any)
        return;
    la = hi[0] - lo[0] >= hi[2] - lo[2] ? 0 : 2;        /* the longer side */
    len = hi[la] - lo[la];
    wid = hi[2 - la] - lo[2 - la];
    if (len < SPIDER_SOLID_MIN)
        return;
    r = 0.5f * wid;
    if (r < 0.12f)
        r = 0.12f;
    if (r > 0.5f * len)
        r = 0.5f * len;
    a0 = lo[la] + r;
    a1 = hi[la] - r;
    n = (int)ceilf((a1 - a0) / r) + 1;                  /* (r apart: no gap a car's sphere slips through) */
    if (n < 1)
        n = 1;
    if (n > SPIDER_SOLID_MAX)
        n = SPIDER_SOLID_MAX;
    for (i = 0; i < n; i++) {
        float *c = d->solidC[i];
        c[la] = n > 1 ? a0 + (a1 - a0) * (float)i / (float)(n - 1) : 0.5f * (a0 + a1);
        c[2 - la] = 0.5f * (lo[2 - la] + hi[2 - la]);
        c[1] = lo[1] + r;
    }
    d->solidN = n;
    d->solidR = r;
    logLevel(5, "SPIDER: %s: solid (SolidAnimals): %i sphere(s) of %.2f along its %.2f x %.2f body\n", inst->name,
             n, r, len, wid);
}

/* @ 0x514eb0 'SPDR' */
int spiderProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    SPIDER *d;
    int res = 0, r;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case 5:
    case 6:
    case GMP_TIMER_CLASS:
    case GMP_INIT_MAP:              /* 0x5098d0: returns 1 */
    case GMP_TERM_MAP:              /* 0x4fce40: empty */
        return 1;
    case GMP_INIT_APP:              /* 0x515140 (its 0x47b0a0("spider", 0, 0) is not rebuilt) */
        return spiderClassInit();
    case GMP_TERM_APP:              /* 0x507450: empty */
        return 1;
    }
    if (!self)
        return 0;
    d = g_scene ? (SPIDER *)inst->data : NULL;       /* (rebuild only) not after the scene went */
    switch (msg) {
    case GMP_CREATE:
        return spiderCreate(inst, (const INSTSTART *)param);
    case GMP_DESTROY:               /* 0x5152b0 */
        if (g_scene && inst->magic && d) {
            memFree(d);
            inst->data = NULL;
        }
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TIMER:                 /* 0x515330 */
        netObjPost(msg, param, inst);   /* (modern: the added sync, src\modern\netsync.c) */
        if (d && d->ready && !gmpIsGMPIdle()) {
            if (netObjRemote(inst)) {   /* (modern) a client's copy follows the host's: no AI of its own */
                d->visible = !netObjRemoteOff(inst);
                d->state = spiderLogical(inst) == 2 ? SPIDER_DEAD : SPIDER_WALK;
            } else {
                spiderMove(inst, d, g_gmp.dt);
                instSetPosDir(inst, d->S.pos, d->S.dir);    /* 0x44c930 */
                if (d->visible)
                    spiderAnimate(inst, d, d->state, g_gmp.dt);
                if (netObjServer(inst))
                    netObjSetOff(inst, !d->visible);
            }
            spiderLog(inst, d);
            if (d->visible) {
                npcShadowAdd(inst);     /* (modern CreatureShadows, src\modern\npcshadow.c) */
                /* (modern) a mod model's vertex clips follow the state (src\modern\vanim.c: the PS2 pigs' / hens'
                 * Walk and Run, the frog's jump): walk 0, flee 1; squashed, the clip's last frame held */
                if (d->state & SPIDER_DEAD)
                    vanimInstClipOnce(inst, 0, 1);
                else
                    vanimInstClip(inst, spiderWanted(d->state));
            }
            spiderSound(inst, d, g_gmp.dt);     /* (modern: the PS2 animals' voices) */
        }
        return 1;
    case 0x68:
        if (d && d->visible)
            rendInstDraw(inst, NULL);
        return 1;
    case GMP_INIT:
        r = d ? spiderInit(inst, d) : 0;
        if (r)
            spiderSolidMeasure(inst, d);    /* (modern SolidAnimals) */
        if (r && !d->listed) {      /* interim place of 0x533220 */
            collRegAddObject(&d->coll);
            d->listed = 1;
        }
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, r);
    case GMP_TERM:                  /* 0x515320: 0x507450 (empty) */
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, 1);
    case 0x25b:                     /* (modern) a client: the host's part (netsync.c) */
        netObjPost(msg, param, inst);
        return 1;
    case NS_MSG_HIT:                /* (modern) the host: a client's own car squashed it */
        if (d && d->visible && !(d->state & SPIDER_DEAD)) {
            logLevel(5, "SPIDER: %s squashed by a client's car (netsync)\n", inst->name);
            d->state = SPIDER_DEAD;
        }
        return 1;
    case 0x85:
        spiderSettings();
        return 1;
    case 0x259:
        return 1;
    case 0x27e:
        if (d)
            d->visible = 0;
        return 1;
    }
    return 0;
}

/* ---- the class-pair collisions ---- */

/* @ 0x514e20  while shown and not squashed: one sphere of CdtRad, CdtShiftY above its place */
static void spiderSpheres(COLLOBJ *obj, int *n, float (*s)[4])
{
    SPIDER *d = (SPIDER *)obj->data;
    *n = 0;
    if (!d->visible || (d->state & SPIDER_DEAD))
        return;
    if (d->solidN) {                /* (modern SolidAnimals) the body's spheres, turned with it */
        const float *m = obj->matrix;
        int i;
        for (i = 0; i < d->solidN; i++) {
            const float *c = d->solidC[i];
            s[i][0] = c[0] * m[0] + c[1] * m[4] + c[2] * m[8] + m[12];
            s[i][1] = c[0] * m[1] + c[1] * m[5] + c[2] * m[9] + m[13];
            s[i][2] = c[0] * m[2] + c[1] * m[6] + c[2] * m[10] + m[14];
            s[i][3] = d->solidR;
        }
        *n = d->solidN;
        return;
    }
    *n = 1;
    s[0][3] = s_cdtRad;
    mtxGetPos(obj->matrix, s[0]);
    s[0][1] = s_cdtShiftY + s[0][1];
}

/* @ 0x5348e0  a car against a spider: nothing for a car whose + 0x4c is set; + 0x4430 = 0; the player's car (mode 0)
 * or an AI car still on its path leaves it (0x4fdb40); the spider is squashed (0x514e90: + 0x390 = 8); the car is
 * answered like a level contact made between its centre of mass and the spheres' contact point (0x534d50,
 * 0x4f08a0(1, contact, 0)) */
static int carSpiderHit(COLLOBJ *car, COLLOBJ *spider, int ia, int ib, const float *sa, const float *sb,
                        const float *point, const float *normal)
{
    CARPHYS *c = racerPhys(car);
    SPIDER *d = (SPIDER *)spider->data;
    CARCONTACT ct;
    (void)ia, (void)ib, (void)sa, (void)sb, (void)normal;
    if (c->noHit)
        return 1;
    padContact(c, PADHIT_SPIDER, -1.0f);    /* (modern) the pad's rumble */
    c->airTime = 0.0f;
    if (d->solidN) {                /* (modern SolidAnimals) a solid body: the car stops against it, no squash */
        if (d->logHits < 8) {
            logLevel(5, "SPIDER: %s (solid) hit by %s\n", d->inst->name, racerName(car));
            d->logHits++;
        }
        memset(&ct, 0, sizeof(ct));
        ct.bodyA = &c->rb;
        ct.bodyB = NULL;
        ct.valid = 1;
        contactFromCentres(c->rb.pos, point, &ct);
        contactSolve(1, &ct, 0, NULL);
        return 1;
    }
    if (c->mode == 0 || !racerIsOffPath(car))
        racerOffPath(car);
    if (d->logHits < 8) {           /* (rebuild only: the log) */
        logLevel(5, "SPIDER: %s squashed by %s (0x5348e0)\n", d->inst->name, racerName(car));
        d->logHits++;
    }
    if (netObjRemote(d->inst)) {    /* (modern) a client: the host squashes it; told of the own car's hit */
        if (c->mode != 4)
            netSyncHit(CLS_SPIDER, d->inst->nmb);
    } else
        d->state = SPIDER_DEAD;
    memset(&ct, 0, sizeof(ct));
    ct.bodyA = &c->rb;
    ct.bodyB = NULL;
    ct.valid = 1;
    contactFromCentres(c->rb.pos, point, &ct);
    contactSolve(1, &ct, 0, NULL);
    return 1;
}

/* the Spider's part of 0x534e70: the class's sphere getter and the car-SPDR pair (no pre-filter) */
int spiderCollRegister(void)
{
    return collRegClass(CLS_SPIDER, spiderSpheres) && collRegPair(CLS_CAR, CLS_SPIDER, NULL, carSpiderHit);
}
