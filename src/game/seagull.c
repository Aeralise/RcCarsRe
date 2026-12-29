/* The Seagull class ('GULL' 0x5124d0, registered by 0x4a37a0 with priority 0x38). A bird lives in its INST's
 * inhabitVolume: while a racing car is inside its visibilityVolume it is shown at a random place there, looks
 * around, walks to random points, and when a walker or a car comes within 4.0 it is alarmed and flies off towards
 * its flightDir mark until every racing car has left the visibility volume. See research\reimpl\npc_animation.md,
 * section 3 (the pseudocode there was read again in decomp\functions\0x512ca0.c, 0x513370.c, 0x5129a0.c).
 *
 * Rebuilt: create 0x512760, init 0x512880, settings 0x513540, body setup 0x5129a0, tick 0x5128d0, move 0x512b80,
 * think 0x512ca0, car in the volume 0x5131b0, ground ray 0x5131f0, danger near 0x513270, random point 0x513370,
 * the sequences 0x5136c0 / 0x513830 / 0x513860 / 0x513930 / 0x513740 (npcAnimate, people.c), the draw rule (0x68
 * only while active), 0x85 and 0x27e.
 *
 * Interim (not rebuilt):
 *  - the handler is not the original's dispatch table; the game's post procedure part is lvlObjPost (lvlobj.c);
 *    destroy / term (0x5152b0 / 0x515320) free the data only;
 *  - the class's 0x47b0a0("seagull", 0, 0) at message 0x69;
 *  - 0x513270 looks for 'PEOP' and 'DOG$' instances and '$CAR's: the cars are reached through racerCar;
 *  - the per-sequence bounds (0x44ab80 / 0x44b030) are not rebuilt: the bird is culled by its model-pose bounds. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "rend.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "racers.h"
#include "settings.h"
#include "volume.h"
#include "npcbody.h"
#include "lvlobj.h"
#include "netobj.h"
#include "snd.h"
#include "npcshadow.h"

void mtxGetPos(const float *m, float *out);                         /* 0x40cbb0 */
void mtxGetAxisZ(const float *m, float *out);                       /* 0x40cbf0 */

#define CLS_PEOPLE GMP_FOURCC('P', 'E', 'O', 'P')
#define CLS_DOG GMP_FOURCC('D', 'O', 'G', '$')          /* 0x444f4724 */

#define GULL_LOOK   1               /* the states (data + 0x29c) */
#define GULL_WALK   2
#define GULL_FLY    4
#define GULL_ALARM  0x10

typedef struct SEAGULL {            /* 0x2a0 bytes (0x512760) */
    int ready;                      /* +0x000 set by the init */
    int active;                     /* +0x004 a racing car is in the visibility volume: drawn and animated */
    NPCPARAMS P;                    /* +0x008 */
    NPCSTATE S;                     /* +0x088 */
    NPCGROUND G;                    /* +0x0d4 */
    float lookTimer;                /* +0x110 */
    float walkTarget[3];            /* +0x114 (y unused) */
    float reach;                    /* +0x120 0.25 */
    float takeOffTimer;             /* +0x124 */
    float flightTarget[3];          /* +0x128 */
    float f134;                     /* +0x134 -1 at take-off (not read) */
    PRISM visibility;               /* +0x138 */
    PRISM inhabit;                  /* +0x1e4 (+0x28c: its top y) */
    float flightDir[3];             /* +0x290 the MARK's position */
    int state;                      /* +0x29c GULL_* */
} SEAGULL;

typedef char seagull_check[sizeof(SEAGULL) == 0x2a0 && offsetof(SEAGULL, G) == 0xd4 &&
                           offsetof(SEAGULL, visibility) == 0x138 && offsetof(SEAGULL, flightDir) == 0x290 ? 1 : -1];

typedef struct GULLOBJ {            /* (rebuild only: the log's memory behind the original's block) */
    SEAGULL d;
    int logState, logSeq, logActive, logSound;
} GULLOBJ;

static float s_speedRun;            /* 0x14ee9b0 */
static float s_speedFlight;         /* 0x14ee9b4 */
static float s_flightHeight;        /* 0x14ee9ac */
static float s_vertAngleMax;        /* 0x14ee9b8 */
static float s_timeIdle;            /* 0x14ee9bc */
static float s_timeTurn;            /* 0x14ee9c0 */

static const char *const s_names[5] = {"start_flight", "flight_idle", "look_around", "walk", "flight"};   /* 0x5741dc */
static NPCSEQTAB s_seq = {5};       /* 0x14eeb74 seqIndex, 0x14ee9c8 logical, 0x14eeb88 play, 0x14eeb58 trans */
static float s_over;                /* 0x14eebd8 */

/* @ 0x513540  the sliders of Settings\seagull.ini (a missing key leaves its value) */
static void seagullSettings(void)
{
    int v;
    if (setGetInt("Seagull", "SpeedRun", &v))
        s_speedRun = (float)v * 0.01f;
    if (setGetInt("Seagull", "SpeedFlight", &v))
        s_speedFlight = (float)v * 0.01f;
    if (setGetInt("Seagull", "FlightHeight", &v))
        s_flightHeight = (float)v * 0.01f;
    if (setGetInt("Seagull", "VertAngleMax", &v))
        s_vertAngleMax = (float)v;
    if (setGetInt("Seagull", "TimeIdle", &v))
        s_timeIdle = (float)v * 0.01f;
    if (setGetInt("Seagull", "TimeTurn", &v))
        s_timeTurn = (float)v * 0.01f;
}

/* @ 0x5129a0  the body's parameters (the table of npc_animation.md, section 2) and its state from the instance:
 * the place, the z axis flattened as the direction ((1, 0, 0) 0x55e990 when shorter than 1e-6), pitch -10 */
static void seagullBodySetup(R3DINST *inst, SEAGULL *d)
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
        dir[0] = dir[0] * (1.0f / len);
        dir[2] = dir[2] * (1.0f / len);
    }
    P->fwdSpeed = 1.0f;
    P->strafeSpeed = 1.0f;
    P->runSpeed = 2.0f;
    P->strafeRunSpeed = 2.0f;
    P->runAccel = 2.0f;
    P->strafeRunAccel = 2.0f;
    P->jumpGravity = 1.0f;
    P->maxFollow = 10.0f;
    P->gravity = 10.0f;
    P->backSpeed = -1.0f;
    P->fwdDecel = -20.0f;
    P->fwdAccel = 20.0f;
    P->strafeDecel = -70.0f;
    P->strafeAccel = 70.0f;
    P->standHeight = 0.15f;
    P->unk38 = 0.0f;
    P->unk40 = 0.0f;
    P->unk50 = 0.0f;
    P->unk64 = 0.0f;
    P->unk68 = 0.0f;
    P->turnRate = 160.0f;
    P->pitchRate = 125.0f;
    P->pitchUp = 88.0f;
    P->pitchDown = -88.0f;
    P->unk7c = 0.0f;
    P->flying = 0;
    P->jumpSpeed = 5.0f;
    d->S.dir[0] = dir[0], d->S.dir[1] = dir[1], d->S.dir[2] = dir[2];
    d->S.flags = 0;
    d->S.pitch = -10.0f;
    d->S.pos[0] = pos[0], d->S.pos[1] = pos[1], d->S.pos[2] = pos[2];
    d->S.vel[0] = d->S.vel[1] = d->S.vel[2] = 0.0f;                 /* 0x70c998 */
    d->S.flightVel[0] = d->S.flightVel[1] = d->S.flightVel[2] = 0.0f;
}

/* @ 0x5131b0  a racing car is inside the visibility volume (0x5359b0 with {2, the prism}) */
static int seagullCarInVolume(const SEAGULL *d)
{
    VOLUME v;
    v.type = VOL_PRISM;
    v.u.prism = d->visibility;
    return npcCarInVolume(&v);
}

/* @ 0x5131f0  the ground under the body; a miss leaves the old record, with the distance 10 when it was valid */
static void seagullGround(SEAGULL *d)
{
    if (npcGroundRay(d->S.pos, 2000000.0f, &d->G))
        return;
    if (d->G.flags & 4)
        d->G.dist = 10.0f;
}

/* @ 0x513270  1 when a walker ('PEOP'), a dog ('DOG$') or a car whose mode is not 2 is within range (x / z) */
static int seagullDangerNear(const float *p, float range)
{
    R3DINST *i;
    const float *m;
    float q[3];
    int k, mode;
    for (i = g_scene ? g_scene->list : NULL; i; i = i->older) {
        if (i->clsId != CLS_PEOPLE && i->clsId != CLS_DOG)
            continue;
        mtxGetPos(i->matrix, q);
        if (sqrt((double)(q[0] - p[0]) * (q[0] - p[0]) + (double)(q[2] - p[2]) * (q[2] - p[2])) < range)
            return 1;
    }
    for (k = 0; racerCar(k, &m, &mode, NULL, NULL); k++) {
        if (mode == 2)
            continue;
        mtxGetPos(m, q);
        if (sqrt((double)(q[0] - p[0]) * (q[0] - p[0]) + (double)(q[2] - p[2]) * (q[2] - p[2])) < range)
            return 1;
    }
    return 0;
}

static float rnd01(void)            /* rand() (0x54826e) * 3.051851e-05 */
{
    return (float)rand() * 3.051851e-05f;
}

/* @ 0x513370  a random point (x, z; y untouched) of the prism spanned by its first three corners; with an
 * instance the point lies in the quadrant opposite to the instance's place. rand() order: s1, s2, ka, kb. */
static void seagullRandomPoint(const PRISM *pr, float *out, const R3DINST *inst)
{
    const float (*pt)[2] = pr->base.pt;
    float ax = (pt[0][0] - pt[1][0]) * 0.5f, az = (pt[0][1] - pt[1][1]) * 0.5f;
    float bx = (pt[2][0] - pt[1][0]) * 0.5f, bz = (pt[2][1] - pt[1][1]) * 0.5f;
    float cx = ax + bx + pt[1][0], cz = az + bz + pt[1][1];
    float s1, s2, ka, kb;
    if (!inst) {
        float r = rnd01();
        s1 = (r + r) - 1.0f;
        r = rnd01();
        s2 = (r + r) - 1.0f;
    } else {
        float q[3];
        mtxGetPos(inst->matrix, q);
        q[0] = q[0] - cx;
        q[2] = q[2] - cz;
        s1 = -(bz * q[0] - bx * q[2]);
        s2 = -(az * q[0] - ax * q[2]);
    }
    ka = rnd01() * (s2 < 0.0f ? -1.0f : 1.0f);
    kb = rnd01() * (s1 < 0.0f ? -1.0f : 1.0f);
    out[0] = cx + ka * bx + kb * ax;
    out[2] = ka * bz + kb * az + cz;
}

/* @ 0x512ca0  the bird's decisions and its inputs for the body; 0: no body step in this frame */
static int seagullThink(R3DINST *inst, SEAGULL *d, float dt, float *in)
{
    NPCPARAMS *P = &d->P;
    float p[3], v[3], z[3], side, fwd;
    memset(in, 0, 6 * sizeof(float));
    P->flying = 0;
    P->fwdSpeed = 1.0f;
    P->backSpeed = -1.0f;
    P->fwdDecel = -20.0f;
    P->fwdAccel = 20.0f;
    P->strafeSpeed = 1.0f;
    P->strafeDecel = -70.0f;
    P->strafeAccel = 70.0f;
    P->gravity = 10.0f;
    if (!seagullCarInVolume(d)) {
        if (d->active)
            d->active = 0;
    } else if (!d->active) {        /* the bird appears at a random place of its volume, standing on the ground */
        float k;
        d->state = GULL_LOOK;
        d->lookTimer = s_timeTurn;
        seagullRandomPoint(&d->inhabit, d->S.pos, NULL);
        d->S.pos[1] = d->inhabit.y1;
        seagullGround(d);
        d->active = 1;
        k = (d->G.dist - P->standHeight) - 0.01f;
        d->S.pos[1] = d->S.pos[1] - k;
        d->G.dist = d->G.dist - k;
        return 1;
    }
    if (!d->active)
        return 0;
    if (d->state == GULL_LOOK || d->state == GULL_WALK) {
        mtxGetPos(inst->matrix, p);
        if (seagullDangerNear(p, 4.0f)) {
            d->state = GULL_ALARM;
            d->takeOffTimer = s_timeIdle;
            return 1;
        }
    } else {                        /* alarmed or flying: the flight's values */
        P->fwdSpeed = 10.0f;
        P->backSpeed = -10.0f;
        P->fwdDecel = -200.0f;
        P->fwdAccel = 200.0f;
        P->strafeSpeed = 10.0f;
        P->strafeDecel = -700.0f;
        P->strafeAccel = 700.0f;
        if (d->state == GULL_FLY)
            P->gravity = 0.0f;
    }
    switch (d->state) {
    case GULL_LOOK:
        d->lookTimer = d->lookTimer - dt;
        if (d->lookTimer < 0.0f) {
            d->state = GULL_WALK;
            seagullRandomPoint(&d->inhabit, d->walkTarget, inst);
            d->reach = 0.25f;
        }
        return 1;
    case GULL_WALK:
        mtxGetPos(inst->matrix, p);
        v[0] = d->walkTarget[0] - p[0];
        v[1] = d->walkTarget[1] - p[1];
        v[2] = d->walkTarget[2] - p[2];
        if (sqrtf(v[0] * v[0] + v[2] * v[2]) < d->reach) {
            d->state = GULL_LOOK;
            d->lookTimer = s_timeTurn;
            return 1;
        }
        mtxGetAxisZ(inst->matrix, z);
        vec2SideFwd(z, v, &side, &fwd);
        if (0.05f < fabsf(side) || fwd < 0.0f)
            in[1] = (side < 0.0f ? -1.0f : 1.0f) * 0.5f;
        in[0] = s_speedRun;
        return 1;
    case GULL_FLY: {
        float h, pitch;
        P->flying = 1;
        d->S.flightVel[0] = d->S.vel[0];
        d->S.flightVel[1] = d->S.vel[1];
        d->S.flightVel[2] = d->S.vel[2];
        mtxGetPos(inst->matrix, p);
        h = d->G.dist;
        pitch = s_vertAngleMax;
        if (0.0f <= h) {            /* the climb angle falls to 0 at the flight height */
            if (h <= s_flightHeight) {
                if (1e-06f <= fabsf(s_flightHeight))
                    pitch = (-s_vertAngleMax * h) / s_flightHeight + s_vertAngleMax;
                else
                    pitch = 0.0f;
            } else {
                pitch = 0.0f;
            }
        }
        d->S.pitch = pitch;
        v[0] = d->flightTarget[0] - p[0];
        v[1] = d->flightTarget[1] - p[1];
        v[2] = d->flightTarget[2] - p[2];
        mtxGetAxisZ(inst->matrix, z);
        vec2SideFwd(z, v, &side, &fwd);
        if (0.1f <= fabsf(side) || fwd <= 0.0f)
            in[1] = (side < 0.0f ? -1.0f : 1.0f) * 0.33f;
        in[0] = s_speedFlight;
        return 1;
    }
    case GULL_ALARM:
        d->takeOffTimer = d->takeOffTimer - dt;
        if (d->takeOffTimer < 0.0f) {
            d->state = GULL_FLY;
            d->f134 = -1.0f;
            d->flightTarget[0] = d->flightDir[0];
            d->flightTarget[1] = d->flightDir[1];
            d->flightTarget[2] = d->flightDir[2];
        }
        return 1;
    }
    return 0;
}

/* @ 0x512b80  think, the body's step, the place moved by the velocity and the ground-following speed along the
 * up axis ((0, 1, 0) 0x55e9a0), the ground under the new place */
static void seagullMove(R3DINST *inst, SEAGULL *d, float dt)
{
    float in[6], out[4], k;
    if (!seagullThink(inst, d, dt, in))
        return;
    npcBodyStep(&d->S, &d->P, in, &d->G, out, dt, NULL, NULL);
    k = dt * d->S.extraVy;
    d->S.pos[0] = d->S.pos[0] + 0.0f * k + dt * d->S.vel[0];
    d->S.pos[1] = d->S.pos[1] + 1.0f * k + dt * d->S.vel[1];
    d->S.pos[2] = d->S.pos[2] + 0.0f * k + dt * d->S.vel[2];
    seagullGround(d);
}

/* @ 0x513930  the logical sequence wanted by the state */
static int seagullWanted(int state)
{
    switch (state) {
    case GULL_LOOK: return 2;       /* look_around */
    case GULL_WALK: return 3;       /* walk */
    case GULL_FLY: return 4;        /* flight */
    }
    return 0;                       /* start_flight */
}

/* @ 0x5136c0  the sequences by name, the tables (0x513830: every change allowed; 0x513860: start_flight once,
 * then flight; look_around once, then walk) and walk from 0 */
static int seagullSeqInit(R3DINST *inst)
{
    npcSeqLookup(inst, &s_seq, s_names);
    npcSeqDefaults(&s_seq);
    s_seq.play[0].mode = 1;
    s_seq.play[0].next = 4;
    s_seq.play[2].mode = 1;
    s_seq.play[2].next = 3;
    instSetSeq(inst, s_seq.seqIndex[3], 0.0f);
    return 1;
}

static const char *stateName(int state)
{
    switch (state) {
    case GULL_LOOK: return "look around";
    case GULL_WALK: return "walk";
    case GULL_FLY: return "fly";
    case GULL_ALARM: return "alarmed";
    }
    return "-";
}

/* (rebuild only) the log of the changes */
static void seagullLog(R3DINST *inst, GULLOBJ *o)
{
    SEAGULL *d = &o->d;
    if (d->active != o->logActive) {
        logLevel(5, "SEAGULL: %s %s at %.2f %.2f %.2f (ground %.2f below)\n", inst->name,
                 d->active ? "appears" : "hidden", d->S.pos[0], d->S.pos[1], d->S.pos[2], d->G.dist);
        o->logActive = d->active;
    }
    if (d->active && d->state != o->logState) {
        logLevel(5, "SEAGULL: %s state %s at %.2f %.2f %.2f\n", inst->name, stateName(d->state), d->S.pos[0],
                 d->S.pos[1], d->S.pos[2]);
        o->logState = d->state;
    }
    if (d->active && inst->seqCur != o->logSeq) {
        logLevel(5, "SEAGULL: %s sequence %i \"%s\"%s\n", inst->name, inst->seqCur,
                 inst->seqCur >= 0 && inst->seqCur < inst->nSeq ? inst->seq[inst->seqCur].name : "",
                 inst->blending ? " (blend)" : "");
        o->logSeq = inst->seqCur;
    }
}

/* @ 0x5128d0  the move, the instance's place, the animation; then the bird's sound channel (instance + 0x84):
 * while the bird is active the channel follows it (0x483860) and plays sound 0 (`seagull_vzliot`, the take-off)
 * while the current sequence is the logical one 0 (start_flight, 0x513820), else sound 1 (`seagull`, the loop; its
 * "no restart" flag keeps it running); a hidden bird's channel is stopped. */
static void seagullTick(R3DINST *inst, float dt)
{
    GULLOBJ *o = (GULLOBJ *)inst->data;
    SEAGULL *d = &o->d;
    SNDCHAN *ch;
    if (!d->ready)
        return;
    if (netObjRemote(inst))         /* (modern, the added sync: a client's bird follows the host's, netsync.c) */
        d->active = !netObjRemoteOff(inst);
    else {
        seagullMove(inst, d, dt);
        instSetPosDir(inst, d->S.pos, d->S.dir);
        if (d->active)
            npcAnimate(inst, &s_seq, seagullWanted(d->state), dt, &s_over);    /* 0x513740 */
        if (netObjServer(inst))
            netObjSetOff(inst, !d->active);
    }
    ch = inst->snd[0];
    if (ch) {
        int want = -1;
        if (d->active) {
            soundObjMove(inst);
            /* 0x513820: 0x14ee9c8[sequence] (the rebuild's guard: a sequence outside the table counts as the loop) */
            want = inst->seqCur >= 0 && inst->seqCur < NPC_MAXSEQ && s_seq.logical[inst->seqCur] == 0 ? 0 : 1;
        }
        sndChannelPlay(ch, want);
        if (sndChannelCurrent(ch) != o->logSound) {     /* (rebuild only: the log) */
            o->logSound = sndChannelCurrent(ch);
            logLevel(5, "SEAGULL: %s sound %s%s\n", inst->name,
                     o->logSound >= 0 ? sndChannelSoundName(ch, o->logSound) : "off",
                     o->logSound >= 0 && !sndChannelHeard(ch) ? " (out of hearing)" : "");
        }
    }
    seagullLog(inst, o);
}

/* @ 0x512760  the data and the INST's children: the prisms of the EVOLs visibilityVolume and inhabitVolume
 * (both of type 2) and the place of the MARK flightDir */
static int seagullCreate(R3DINST *inst, const INSTSTART *st)
{
    GULLOBJ *o = (GULLOBJ *)memCalloc(1, sizeof(GULLOBJ));
    SEAGULL *d;
    MODOBJ *obj, *src = st ? st->inst : NULL;
    if (!o)
        return 0;
    d = &o->d;
    inst->data = o;
    o->logState = o->logActive = -1;
    o->logSeq = -2;
    o->logSound = -2;
    obj = src ? modFindName(src, "visibilityVolume", MOD_EVOL, 0) : NULL;
    if (!obj || ((MODEVOL *)obj)->type != 2) {
        logErr("sea gull: visibility volume not found");
        return 0;
    }
    memcpy(&d->visibility, ((MODEVOL *)obj)->shape, sizeof(PRISM));
    obj = modFindName(src, "inhabitVolume", MOD_EVOL, 0);
    if (!obj || ((MODEVOL *)obj)->type != 2) {
        logErr("sea gull: inhabit volume not found");
        return 0;
    }
    memcpy(&d->inhabit, ((MODEVOL *)obj)->shape, sizeof(PRISM));
    obj = modFindName(src, "flightDir", MOD_MARK, 0);
    if (!obj)
        return 0;
    memcpy(d->flightDir, modMarkPos(obj), sizeof(d->flightDir));
    logLevel(5, "SEAGULL: %s: visibility %.1f %.1f / %.1f %.1f / %.1f %.1f / %.1f %.1f y %.1f .. %.1f, inhabit "
                "%.1f %.1f / %.1f %.1f / %.1f %.1f / %.1f %.1f y %.1f .. %.1f, flightDir %.1f %.1f %.1f\n",
             inst->name, d->visibility.base.pt[0][0], d->visibility.base.pt[0][1], d->visibility.base.pt[1][0],
             d->visibility.base.pt[1][1], d->visibility.base.pt[2][0], d->visibility.base.pt[2][1],
             d->visibility.base.pt[3][0], d->visibility.base.pt[3][1], d->visibility.y0, d->visibility.y1,
             d->inhabit.base.pt[0][0], d->inhabit.base.pt[0][1], d->inhabit.base.pt[1][0], d->inhabit.base.pt[1][1],
             d->inhabit.base.pt[2][0], d->inhabit.base.pt[2][1], d->inhabit.base.pt[3][0], d->inhabit.base.pt[3][1],
             d->inhabit.y0, d->inhabit.y1, d->flightDir[0], d->flightDir[1], d->flightDir[2]);
    return 1;
}

/* @ 0x512880 */
static int seagullInit(R3DINST *inst, SEAGULL *d)
{
    d->ready = 1;
    d->active = 0;
    seagullSettings();
    seagullBodySetup(inst, d);
    if (!seagullSeqInit(inst))
        return 0;
    logLevel(5, "SEAGULL: %s: SpeedRun %.2f SpeedFlight %.2f FlightHeight %.2f VertAngleMax %.0f TimeIdle %.2f "
                "TimeTurn %.2f; sequences %i %i %i %i %i\n",
             inst->name, s_speedRun, s_speedFlight, s_flightHeight, s_vertAngleMax, s_timeIdle, s_timeTurn,
             s_seq.seqIndex[0], s_seq.seqIndex[1], s_seq.seqIndex[2], s_seq.seqIndex[3], s_seq.seqIndex[4]);
    return 1;
}

/* @ 0x5124d0 'GULL' */
int seagullProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    GULLOBJ *o;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    if (!self)                      /* the class level (0x69: 0x512740 -> 0x47b0a0, 0x5136a0 -> 0x513830) */
        return (msg >= GMP_INIT_APP && msg <= GMP_TERM) || msg == GMP_TIMER_CLASS ? 1 : 0;
    o = g_scene ? (GULLOBJ *)inst->data : NULL;      /* (rebuild only) not after the scene went */
    switch (msg) {
    case GMP_CREATE:
        return seagullCreate(inst, (const INSTSTART *)param);
    case GMP_DESTROY:               /* 0x5152b0 */
        if (g_scene && inst->magic && o) {
            memFree(o);
            inst->data = NULL;
        }
        return lvlObjPost(msg, self, inst, 1);
    case 0x25b:                     /* (modern) a client: the host's part (netsync.c) */
        netObjPost(msg, param, inst);
        return 1;
    case GMP_TIMER:                 /* when the game is not idle */
        netObjPost(msg, param, inst);   /* (modern: the added sync) */
        if (o && !gmpIsGMPIdle()) {
            seagullTick(inst, g_gmp.dt);
            if (o->d.active)
                npcShadowAdd(inst);     /* (modern CreatureShadows: none while it flies high, npcshadow.c) */
        }
        return 1;
    case 0x68:                      /* drawn only while active */
        if (o && o->d.active)
            rendInstDraw(inst, NULL);
        return 1;
    case 0x85:
        seagullSettings();
        return 1;
    case 0x27e:                     /* the race's reset: hidden until a car is in the volume again */
        if (o)
            o->d.active = 0;
        return 1;
    case GMP_INIT: {
        int r = o ? seagullInit(inst, &o->d) : 0;
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, r);
    }
    case GMP_TERM:                  /* 0x515320 */
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, 1);
    }
    return msg >= GMP_INIT_APP && msg <= GMP_TERM_MAP ? 1 : 0;
}
