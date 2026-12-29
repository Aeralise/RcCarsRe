/* The Crab class ('CRAB' 0x5139f0, registered by 0x4a37a0 with priority 0x39). A crab waits hidden; when a racing
 * car is inside its INST's visibilityVolume it appears near its landhole1 mark (up to 30 % of the way to
 * seahole1), standing side-on to the car its watcher picked, plays HIT once, then walks (forward or backward,
 * whichever faces the hole) to seahole1 and vanishes there; it appears again while a car is still in the volume.
 * For a car it is an immovable sphere of radius 0.2 (the car-crab pair of the class-pair collisions).
 * See research\reimpl\npc_animation.md, section 4 (read again in decomp\functions\0x514270.c, 0x5148d0.c,
 * 0x513cb0.c, 0x513f60.c and the disassembly of 0x5347e0).
 *
 * Rebuilt: create 0x513cb0, init 0x513e90, body setup 0x513f60, tick 0x513f00, move 0x514150, think 0x514270,
 * view prism 0x5148d0, ground ray 0x514840, the sequences 0x514a90 / 0x514c00 / 0x514c20 / 0x514ce0 / 0x514b10
 * (npcAnimate, people.c), the draw rule (0x68 only while active), 0x27e, 0x6e (0x513ee0), destroy 0x513e50, the
 * sphere getter 0x5139b0 and the response 0x5347e0.
 *
 * Interim (not rebuilt):
 *  - the handler is not the original's dispatch table; the game's post procedure part is lvlObjPost (lvlobj.c);
 *  - (rebuilt 2026-11-15, the network game: the GSRV object 0x514d10, the host's appearance 0x514d30, a client's
 *    0x25b 0x514d90; a client's watcher never runs) the class's 0x47b0a0 at message 0x69;
 *  - the object is listed for the collisions at GMP_INIT (collRegAddObject) instead of 0x533220's scene walk;
 *  - the watcher keeps the cars' collision objects instead of instances (npcwatch.c). */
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
#include "collreg.h"
#include "carphys.h"
#include "carcoll.h"
#include "racers.h"
#include "players.h"
#include "volume.h"
#include "npcbody.h"
#include "lvlobj.h"
#include "gamepad.h"
#include "gmnet.h"
#include "npcshadow.h"

void mtxGetPos(const float *m, float *out);                         /* 0x40cbb0 */
void mtxGetAxisZ(const float *m, float *out);                       /* 0x40cbf0 */
void mtxSetRotY(float *m, float deg);                               /* 0x40cc60 */

#define CLS_CRAB GMP_FOURCC('C', 'R', 'A', 'B')
#define CLS_CAR GMP_FOURCC('$', 'C', 'A', 'R')

#define CRAB_FORWARD    2           /* the states (data + 0x1fc) */
#define CRAB_HIT        0x20
#define CRAB_BACKWARD   0x200

typedef struct CRAB {               /* 0x200 bytes in the original (0x513cb0); its offsets */
    int ready;                      /* +0x000 */
    int active;                     /* +0x004 drawn and animated */
    NPCPARAMS P;                    /* +0x008 */
    NPCSTATE S;                     /* +0x088 */
    NPCGROUND G;                    /* +0x0d4 */
    float unk110;
    float reach;                    /* +0x114 0.1: the hole is reached within this distance */
    NPCWATCH *watch;                /* +0x118 */
    VOLUME volume;                  /* +0x11c the visibility volume */
    float bounds[6];                /* +0x1cc its box (0x412fc0) */
    float seahole[3];               /* +0x1e4 the MARK seahole1 */
    float landhole[3];              /* +0x1f0 the MARK landhole1 */
    int state;                      /* +0x1fc CRAB_* */
    /* rebuild only */
    R3DINST *inst;
    COLLOBJ coll;                   /* the crab as the class-pair collisions see it */
    int listed;
    int logState, logSeq, logActive, logHits;
} CRAB;

typedef char crab_check[offsetof(CRAB, G) == 0xd4 && offsetof(CRAB, reach) == 0x114 ? 1 : -1];

static const char *const s_names[2] = {"WALK", "HIT"};  /* 0x5742c8 */
static NPCSEQTAB s_seq = {2};       /* 0x14eed90 seqIndex, 0x14eebe0 logical, 0x14eed70 play, 0x14eed98 trans */
static float s_over;                /* 0x14eed9c */

/* out = the vector times the rotation's 3 x 3 part (the loops of 0x514270 / 0x5148d0) */
static void rotVec(const float *m, const float *v, float *out)
{
    int i;
    for (i = 0; i < 3; i++)
        out[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2];
}

/* @ 0x514840  the ground under the body; a miss logs and leaves the old record, with the distance 10 when it
 * was valid */
static void crabGround(CRAB *d)
{
    if (npcGroundRay(d->S.pos, 2000000.0f, &d->G))
        return;
    logLevel(5, "crab provalilsya... \n");
    if (d->G.flags & 4)
        d->G.dist = 10.0f;
}

/* @ 0x513f60  the body's parameters (the table of npc_animation.md, section 2: standing height 0.02) and its
 * state from the instance, as the Seagull's 0x5129a0; then the ground */
static void crabBodySetup(R3DINST *inst, CRAB *d)
{
    NPCPARAMS *P = &d->P;
    float pos[3], dir[3], len;
    mtxGetPos(inst->matrix, pos);
    mtxGetAxisZ(inst->matrix, dir);
    dir[1] = 0.0f;
    len = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
    if (len < 1e-06f) {
        dir[0] = 1.0f, dir[1] = 0.0f, dir[2] = 0.0f;                /* 0x55e990 */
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
    P->standHeight = 0.02f;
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
    crabGround(d);
}

/* @ 0x5148d0  what the crab sees: a prism of four corners in front of it along its x axis turned 45 degrees
 * to either side, from 0.5 to 7 away, 2 below to 2 above its place */
static void crabViewPrism(const R3DINST *inst, VOLUME *out)
{
    float p[3], x[3], L[3], R[3], m[16];
    PRISM *pr = &out->u.prism;
    mtxGetPos(inst->matrix, p);
    x[0] = inst->matrix[0], x[1] = inst->matrix[1], x[2] = inst->matrix[2];    /* 0x406640 */
    out->type = VOL_PRISM;
    pr->base.count = 4;
    mtxSetRotY(m, 45.0f);
    rotVec(m, x, L);
    mtxSetRotY(m, -45.0f);
    rotVec(m, x, R);
    pr->base.pt[0][0] = L[0] * 0.5f + p[0];
    pr->base.pt[0][1] = L[2] * 0.5f + p[2];
    pr->base.pt[1][0] = L[0] * 7.0f + p[0];
    pr->base.pt[1][1] = L[2] * 7.0f + p[2];
    pr->base.pt[2][0] = R[0] * 7.0f + p[0];
    pr->base.pt[2][1] = R[2] * 7.0f + p[2];
    pr->base.pt[3][0] = R[0] * 0.5f + p[0];
    pr->base.pt[3][1] = R[2] * 0.5f + p[2];
    pr->y1 = p[1] + 2.0f;
    pr->y0 = p[1] - 2.0f;
}

static int crabLogical(const R3DINST *inst)     /* 0x514bf0 */
{
    return inst->seqCur >= 0 && inst->seqCur < NPC_MAXSEQ ? s_seq.logical[inst->seqCur] : 0;
}

/* @ 0x514270  the crab's decisions and its inputs for the body; 0: no body step in this frame */
static int crabThink(R3DINST *inst, CRAB *d, float dt, float *in)
{
    float p[3], z[3], v[3], c[3], m[16], side, fwd;
    COLLOBJ *car;
    memset(in, 0, 6 * sizeof(float));
    if (gsGetMode() != 8) {         /* not a network client */
        VOLUME view;
        memset(&view, 0, sizeof(view));
        crabViewPrism(inst, &view);
        npcWatchSetVolumes(d->watch, &d->volume, &view);
        if (!npcWatchStep(d->watch, 0, dt)) {
            if (d->active)
                d->active = 0;
        } else if (!d->active) {    /* appear near the land hole, on the ground, side-on to the car */
            float k, j;
            d->active = 1;
            d->reach = 0.1f;
            d->state = CRAB_HIT;
            k = (float)rand() * 3.051851e-05f * 0.3f;
            j = 1.0f - k;
            d->S.pos[0] = k * d->seahole[0] + j * d->landhole[0];
            d->S.pos[1] = k * d->seahole[1] + j * d->landhole[1];
            d->S.pos[2] = k * d->seahole[2] + j * d->landhole[2];
            d->S.pos[1] = d->S.pos[1] + 1.0f;
            crabGround(d);
            j = (d->G.dist - d->P.standHeight) - 0.05f;
            d->S.pos[1] = d->S.pos[1] - j;
            d->G.dist = d->G.dist - j;
            car = npcWatchCar(d->watch);
            if (car) {
                float len, t[3];
                mtxGetPos(car->matrix, c);
                d->S.dir[0] = c[0] - d->S.pos[0];
                d->S.dir[1] = c[1] - d->S.pos[1];
                d->S.dir[2] = c[2] - d->S.pos[2];
                d->S.dir[1] = 0.0f;
                len = sqrtf(d->S.dir[0] * d->S.dir[0] + d->S.dir[1] * d->S.dir[1] + d->S.dir[2] * d->S.dir[2]);
                if (len < 1e-06f) {
                    d->S.dir[0] = 0.0f, d->S.dir[1] = 0.0f, d->S.dir[2] = 1.0f;     /* 0x55e9b0 */
                } else if (1e-06f <= fabsf(len - 1.0f)) {
                    float q = 1.0f / len;
                    d->S.dir[0] = q * d->S.dir[0];
                    d->S.dir[1] = q * d->S.dir[1];
                    d->S.dir[2] = q * d->S.dir[2];
                }
                mtxSetRotY(m, 90.0f);
                rotVec(m, d->S.dir, t);
                d->S.dir[0] = t[0], d->S.dir[1] = t[1], d->S.dir[2] = t[2];
            }
            if (gsGetMode() == 7) {     /* @ 0x514d30  the host: the place and the direction to the clients (its
                                         * GSRV part, guaranteed) */
                float v6[6];
                memcpy(v6, d->S.pos, 12);
                memcpy(v6 + 3, d->S.dir, 12);
                gsrvQueue(inst->addr, 0x18, v6, 1);
            }
            return 1;
        }
    }
    if (!d->active)
        return 0;
    mtxGetPos(inst->matrix, p);
    mtxGetAxisZ(inst->matrix, z);
    if (crabLogical(inst) == 1) {   /* HIT plays: keep turning side-on to the car, no walking */
        car = npcWatchCar(d->watch);    /* (0x4a0b90 before it is 0 for a crab: 0x4a0b00 has no 'CRAB'; a client's
                                         * watcher is never stepped, so it has no car) */
        if (!car)
            return 0;
        mtxGetPos(car->matrix, c);
        c[0] = c[0] - p[0];
        c[1] = c[1] - p[1];
        c[2] = c[2] - p[2];
        mtxSetRotY(m, 90.0f);
        rotVec(m, c, v);
    } else {                        /* WALK: to the sea hole, forward or backward */
        v[0] = d->seahole[0] - p[0];
        v[1] = d->seahole[1] - p[1];
        v[2] = d->seahole[2] - p[2];
        d->state = 0.0f <= z[0] * v[0] + z[1] * v[1] + z[2] * v[2] ? CRAB_FORWARD : CRAB_BACKWARD;
        in[0] = 0.6f;
        if (d->state & CRAB_BACKWARD) {
            z[0] = -z[0], z[1] = -z[1], z[2] = -z[2];
            in[0] = -0.6f;
        }
        if (sqrtf(v[0] * v[0] + v[2] * v[2]) < d->reach) {         /* into the hole */
            d->active = 0;
            return 0;
        }
    }
    vec2SideFwd(z, v, &side, &fwd);
    if (0.05f < fabsf(side) || fwd < 0.0f)
        in[1] = (side < 0.0f ? -1.0f : 1.0f) * 0.5f;
    return 1;
}

/* @ 0x514150  think, the body's step, the place moved (as the Seagull's 0x512b80), the ground */
static void crabMove(R3DINST *inst, CRAB *d, float dt)
{
    float in[6], out[4], k;
    if (!crabThink(inst, d, dt, in))
        return;
    npcBodyStep(&d->S, &d->P, in, &d->G, out, dt, NULL, NULL);
    k = dt * d->S.extraVy;
    d->S.pos[0] = d->S.pos[0] + 0.0f * k + dt * d->S.vel[0];
    d->S.pos[1] = d->S.pos[1] + 1.0f * k + dt * d->S.vel[1];
    d->S.pos[2] = d->S.pos[2] + 0.0f * k + dt * d->S.vel[2];
    crabGround(d);
}

/* @ 0x514a90  the sequences by name, the tables (0x514c00: every change allowed; 0x514c20: HIT once, then WALK)
 * and WALK from 0 */
static int crabSeqInit(R3DINST *inst)
{
    npcSeqLookup(inst, &s_seq, s_names);
    npcSeqDefaults(&s_seq);
    s_seq.play[1].mode = 1;
    s_seq.play[1].next = 0;
    instSetSeq(inst, s_seq.seqIndex[0], 0.0f);
    return 1;
}

/* (rebuild only) the log of the changes */
static void crabLog(R3DINST *inst, CRAB *d)
{
    if (d->active != d->logActive) {
        logLevel(5, "CRAB: %s %s at %.2f %.2f %.2f, facing %.2f %.2f (ground %.2f below)\n", inst->name,
                 d->active ? "appears" : "hidden", d->S.pos[0], d->S.pos[1], d->S.pos[2], d->S.dir[0], d->S.dir[2],
                 d->G.dist);
        d->logActive = d->active;
    }
    if (d->active && d->state != d->logState) {
        logLevel(5, "CRAB: %s state %s at %.2f %.2f %.2f\n", inst->name,
                 d->state == CRAB_HIT ? "HIT" : d->state == CRAB_FORWARD ? "walk forward" : "walk backward",
                 d->S.pos[0], d->S.pos[1], d->S.pos[2]);
        d->logState = d->state;
    }
    if (d->active && inst->seqCur != d->logSeq) {
        logLevel(5, "CRAB: %s sequence %i \"%s\"%s\n", inst->name, inst->seqCur,
                 inst->seqCur >= 0 && inst->seqCur < inst->nSeq ? inst->seq[inst->seqCur].name : "",
                 inst->blending ? " (blend)" : "");
        d->logSeq = inst->seqCur;
    }
}

/* @ 0x513f00 */
static void crabTick(R3DINST *inst, float dt)
{
    CRAB *d = (CRAB *)inst->data;
    if (!d->ready)
        return;
    crabMove(inst, d, dt);
    instSetPosDir(inst, d->S.pos, d->S.dir);
    if (d->active)
        npcAnimate(inst, &s_seq, (d->state & 0x20) >> 5, dt, &s_over);     /* 0x514b10 / 0x514ce0 */
    crabLog(inst, d);
}

/* @ 0x513cb0  the data and the INST's children: the EVOL visibilityVolume as a generic volume (0x42f7d0), the
 * places of the MARKs seahole1 and landhole1; the watcher (watch time 1.0 / 0, once, 45 degrees) with the view
 * prism; the volume's box */
static int crabCreate(R3DINST *inst, const INSTSTART *st)
{
    CRAB *d = (CRAB *)memCalloc(1, sizeof(CRAB));
    MODOBJ *obj, *src = st ? st->inst : NULL;
    VOLUME view;
    if (!d)
        return 0;
    inst->data = d;
    d->inst = inst;
    d->coll.cls = CLS_CRAB;
    d->coll.data = d;
    d->coll.matrix = inst->matrix;
    d->logState = d->logActive = -1;
    d->logSeq = -2;
    obj = src ? modFindName(src, "visibilityVolume", MOD_EVOL, 0) : NULL;
    if (!obj) {
        logErr("crab: visibility volume not found");
        return 0;
    }
    modVolGet(obj, &d->volume);
    obj = modFindName(src, "seahole1", MOD_MARK, 0);
    if (!obj) {
        logErr("crab: can' find seahole1 marker");
        return 0;
    }
    memcpy(d->seahole, modMarkPos(obj), sizeof(d->seahole));
    obj = modFindName(src, "landhole1", MOD_MARK, 0);
    if (!obj) {
        logErr("crab: can' find landhole1 marker");
        return 0;
    }
    memcpy(d->landhole, modMarkPos(obj), sizeof(d->landhole));
    memset(&view, 0, sizeof(view));
    crabViewPrism(inst, &view);
    d->watch = npcWatchCreate(inst, &d->volume, 1.0f, 0.0f, &view, 1, 45.0f);
    if (!d->watch)
        return 0;
    volBounds(&d->volume, d->bounds);
    logLevel(5, "CRAB: %s: visibility volume type %i, box %.1f %.1f %.1f .. %.1f %.1f %.1f; seahole1 %.2f %.2f %.2f, "
                "landhole1 %.2f %.2f %.2f\n",
             inst->name, d->volume.type, d->bounds[0], d->bounds[1], d->bounds[2], d->bounds[3], d->bounds[4],
             d->bounds[5], d->seahole[0], d->seahole[1], d->seahole[2], d->landhole[0], d->landhole[1],
             d->landhole[2]);
    return 1;
}

/* @ 0x513e90  (with 0x514d10: the crab's GSRV object, a part every frame it has one) */
static int crabInit(R3DINST *inst, CRAB *d)
{
    d->ready = 1;
    d->active = 0;
    crabBodySetup(inst, d);
    if (!crabSeqInit(inst))
        return 0;
    gsrvRegister(inst->addr, -1);   /* 0x514d10 (in every mode, as the original) */
    logLevel(5, "CRAB: %s: sequences WALK %i HIT %i\n", inst->name, s_seq.seqIndex[0], s_seq.seqIndex[1]);
    return 1;
}

/* @ 0x5139f0 'CRAB' */
int crabProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    CRAB *d;
    int res = 0, r;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    if (!self)                      /* the class level (0x69: 0x513c90 -> 0x47b0a0, 0x514a70 -> 0x514c00) */
        return (msg >= GMP_INIT_APP && msg <= GMP_TERM) || msg == GMP_TIMER_CLASS ? 1 : 0;
    d = g_scene ? (CRAB *)inst->data : NULL;         /* (rebuild only) not after the scene went */
    switch (msg) {
    case GMP_CREATE:
        return crabCreate(inst, (const INSTSTART *)param);
    case GMP_DESTROY:               /* 0x513e50 */
        if (g_scene && inst->magic && d) {
            npcWatchFree(d->watch);
            memFree(d);
            inst->data = NULL;
        }
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TIMER:                 /* when the game is not idle */
        if (d && !gmpIsGMPIdle()) {
            crabTick(inst, g_gmp.dt);
            if (d->active)
                npcShadowAdd(inst);     /* (modern CreatureShadows, src\modern\npcshadow.c) */
        }
        return 1;
    case 0x68:                      /* drawn only while active */
        if (d && d->active)
            rendInstDraw(inst, NULL);
        return 1;
    case 0x259:
        return 1;
    case 0x25b:                     /* @ 0x514d90  a client: the host's crab appears {place, direction}: HIT */
        if (d && param) {
            const GSRVPART *p = (const GSRVPART *)param;
            float v6[6];
            if (p->data && p->len >= 0x18) {
                memcpy(v6, p->data, sizeof(v6));
                memcpy(d->S.pos, v6, 12);
                memcpy(d->S.dir, v6 + 3, 12);
                d->active = 1;
                d->reach = 0.1f;
                d->state = CRAB_HIT;
                instSetPosDir(inst, d->S.pos, d->S.dir);
                npcAnimate(inst, &s_seq, (d->state & 0x20) >> 5, g_gmp.dt, &s_over);    /* 0x514b10 */
            }
        }
        return 1;
    case 0x27e:                     /* the race's reset */
        if (d)
            d->active = 0;
        return 1;
    case GMP_INIT:
        r = d ? crabInit(inst, d) : 0;
        if (r && !d->listed) {      /* interim place of 0x533220 */
            collRegAddObject(&d->coll);
            d->listed = 1;
        }
        return lvlObjPost(msg, self, inst, r);
    case GMP_TERM:                  /* 0x513ee0 */
        if (d)
            d->ready = 0;
        return lvlObjPost(msg, self, inst, 1);
    }
    return msg >= GMP_INIT_APP && msg <= GMP_TERM_MAP ? 1 : 0;
}

/* ---- the class-pair collisions ---- */

/* @ 0x5139b0  one sphere of radius 0.2, 0.18 (0x554b14) below the crab's place */
static void crabSpheres(COLLOBJ *obj, int *n, float (*s)[4])
{
    *n = 1;
    s[0][3] = 0.2f;
    mtxGetPos(obj->matrix, s[0]);
    s[0][1] = s[0][1] - 0.18f;
}

/* @ 0x5347e0  a car against a crab: nothing for a car whose + 0x4c is set; else car + 0x4430 is cleared, the
 * car leaves its path (0x4fdb40) and is answered like a level contact made between its centre of mass and the
 * spheres' contact point (0x534d50; the response's 7th argument, [esp + 0xd8] at 0x534883), by impulses on the
 * car alone (0x4f08a0(1, contact, 0)). The crab is not changed (0x507450 is empty). */
static int carCrabHit(COLLOBJ *car, COLLOBJ *crab, int ia, int ib, const float *sa, const float *sb,
                      const float *point, const float *normal)
{
    CARPHYS *c = racerPhys(car);
    CRAB *d = (CRAB *)crab->data;
    CARCONTACT ct;
    (void)ia, (void)ib, (void)sa, (void)sb, (void)normal;
    if (c->noHit)
        return 1;
    padContact(c, PADHIT_CRAB, -1.0f);  /* (modern) the pad's rumble */
    c->airTime = 0.0f;
    racerOffPath(car);
    if (d->logHits < 8) {           /* (rebuild only: the log) */
        logLevel(5, "CRAB: %s touched by a car at %.2f %.2f %.2f%s (0x5347e0)\n", d->inst->name, point[0], point[1],
                 point[2], d->active ? "" : " (hidden)");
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

/* the Crab's part of 0x534e70: the class's sphere getter and the car-crab pair (no pre-filter) */
int crabCollRegister(void)
{
    return collRegClass(CLS_CRAB, crabSpheres) && collRegPair(CLS_CAR, CLS_CRAB, NULL, carCrabHit);
}
