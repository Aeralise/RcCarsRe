/* The People class ('PEOP' 0x50ff10): the walkers of the levels (Man, Woman, RepairMan of people.sb). A walker
 * with a path (the INST's script key Path / name -> <ProfilesPath>\<name>.dat, a recorded walk) strolls along it
 * with the Stand / Walk sequences, is shown while a racing car is within 50, and plays Hurt when a car faster than
 * 15 km/h runs into its sphere column (the car-people pair of the class-pair collisions). See
 * research\reimpl\npc_animation.md, section 5.
 *
 * Rebuilt: create 0x5102d0, init 0x510330 (the parts below), the path file 0x511a60, walking 0x511cc0 / 0x511f30,
 * the sequences 0x50f5d0 / 0x50f7e0 / 0x50f830 / 0x50f8f0 / 0x50f6e0 (npcAnimate: the same code as the Seagull's
 * 0x513740 and the Crab's 0x514b10), the tick 0x510570, the velocity 0x510490, the range tests 0x510910 / 0x510a10,
 * the draw 0x5101d0, the sphere getter 0x511fa0, the pre-filter 0x533ae0 and the response 0x5344b0 / 0x510ca0;
 * the clothes of 0x510330: with the script key Path / clother present and not 0 the textures named man_1* become
 * man1_1 and those named man_2* man2_2 (people.sb's Man: man_1new / man_2new), "NE MOGU ODET MUZHIKA!!!" when one
 * of the two textures is missing.
 *
 * Interim (not rebuilt):
 *  - the handler is not the original's dispatch table; the game's post procedure part is lvlObjPost (lvlobj.c);
 *  - the reaction to cars 0x511800 is rebuilt (2026-11-17, CUT_CONTENT A14): notice 0x5110b0, kick 0x5115e0
 *    "Pendal", turning to the car 0x510bb0, the car's side 0x4f3790 -> 0x4f35e0; grab / carry / throw 0x511360 /
 *    0x510d00 "Brosok" (1 time in 5 with the car within 0.8, when there is headroom 0x511010 and the car is not a
 *    network game's remote one), the car's side 0x4f37b0 / 0x4f3870 / 0x4f3800 (car + 0xe828 .. + 0xe834, read by
 *    the physics step and the camera). An AI car still on its path is carried by the hand and its path step places
 *    it too, as in the original (0x4f7460 runs 0x5039f0 for a racing AI on its path without asking + 0xe828; only
 *    the physics step 0x4f5fc0 and the camera 0x500bf0 read it). The other cars are looked at
 *    only when a view sees them within 50 and 100 degrees (0x4fd5b0, racerCarSeen); a network game's remote car is kicked by 0x4f34e0 (carKickRemote)
 *    (the kick's chat line 0x4a4dc0 / 0x4ad250, text 0x4e87, goes through src\game\chat.c);
 *  - a walker without a path (0x512250: the shared body controller 0x4738d0 with People / speedForw) stands where
 *    it was placed; the body parameters and state of 0x512060 (data + 0xc .. + 0x113) are not kept. Only a mod's
 *    level can have one: all nine walkers of the PC levels have a Path / name with its Profiles .dat file;
 *  - (rebuilt 2026-12-05: the footprints 0x50f960 / 0x50fe20 / 0x50faa0 / 0x50fd30 / 0x50fa70, "sole_footprint"
 *    decals through the 'FOOT' pool, src\game\burst.c; the network parts 0x4a0b90 / 0x4a0bc0 / 0x4ec0b0 through
 *    src\net\netobj.c; 0x510a60 / 0x510a90, the AI emulation's entry, src\game\aiemu.c);
 *  - (the car's side of the response is rebuilt, see carPeopleHit: the sound event of a hit above 10 km/h
 *    (0x50b810, car + 0xe7f4, read by src\game\carsnd.c) and the score part ("Great hit!": 0x4f3900, car + 0x5748 /
 *    + 0x56ec / + 0x56f8));
 *  - the script keys (Path / name, Path / clother) are read from the INST's SCRI text at GMP_CREATE (the original:
 *    at init through the instance's converted script, 0x449000 / 0x448f40, which falls back to the model's script;
 *    people.sb's models have no Path keys); the path's provisional table of 50000 records (0x5119d0) is not allocated;
 *  - with a Video / RenderQual outside 0 .. 2 the original's animation range is an uninitialised local: here the
 *    animation then always runs at the full rate and is never skipped by the views' distance;
 *  - the objects are listed for the collisions at GMP_INIT (collRegAddObject) instead of 0x533220's scene walk.
 *
 * Modern (RcCarsRe.ini [Display] FpsLimit other than "original"): the original takes the walker's velocity as 0
 * in a frame of 1 ms or less (0x510490), so above 1000 fps a walker would slide along its path in the Stand
 * sequence; with the modern frame timing the velocity is measured over the frames added up until they are longer
 * than 1 ms. With FpsLimit=original the code is the original's. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "rend.h"
#include "tex.h"
#include "tio.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "gmview.h"
#include "collreg.h"
#include "carphys.h"
#include "carcoll.h"
#include "racers.h"
#include "chat.h"
#include "aiemu.h"
#include "carset.h"
#include "modern.h"
#include "lvlobj.h"
#include "dog.h"
#include "roadcar.h"
#include "guard.h"
#include "spider.h"
#include "snd.h"
#include "lmtint.h"
#include "gamepad.h"
#include "netobj.h"
#include "gmnet.h"
#include "netcar.h"
#include "collide.h"
#include "rbody.h"
#include "geom.h"
#include "npcshadow.h"
#include "burst.h"
#include "settings.h"

void mtxGetPos(const float *m, float *out);                     /* 0x40cbb0 */
void mtxGetAxisZ(const float *m, float *out);                   /* 0x40cbf0 */
void mtxSetRotY(float *m, float deg);                           /* 0x40cc60 */
double vecYawAngle(const float *a, const float *b);             /* 0x410150 */
const char *pathGet(const char *kind, int index, int quality);  /* 0x489590 (cfg.c) */
void instSwapTex(R3DINST *inst, const char *prefix, TEXTURE *tex);  /* 0x535410 (carsetup.c) */

#define CLS_PEOPLE GMP_FOURCC('P', 'E', 'O', 'P')
#define CLS_CAR GMP_FOURCC('$', 'C', 'A', 'R')

typedef struct PEOPATHREC {         /* 0x20 bytes: a record of the path file */
    float time;                     /* +0x00 seconds */
    float pos[3];                   /* +0x04 */
    float dir[3];                   /* +0x10 unit, y = 0 */
    float code;                     /* +0x1c 1 / 2 / 5 ..: read by the footprints only */
} PEOPATHREC;

typedef struct PEOPATH {            /* data + 0x118; the file's 0x10-byte header is read over it */
    int index;                      /* +0x118 */
    float time;                     /* +0x11c */
    int count;                      /* +0x120 */
    PEOPATHREC *recs;               /* +0x124 */
} PEOPATH;

typedef struct PEOPFOOT {           /* 0xc bytes (0x50f960) */
    int side;                       /* +0x0 0 the right sole, else the left; flipped by each step */
    float timer;                    /* +0x4 the time to the next step */
    TEXTURE *tex;                   /* +0x8 "sole_footprint" */
} PEOPFOOT;

typedef struct PEOPLE {             /* 0x45c bytes in the original; the fields rebuilt so far (original offsets) */
    int ready;                      /* +0x000 set by the init */
    int shown;                      /* +0x004 a racing car is within 50 (with a path), else always */
    int frame;                      /* +0x008 counts the shown ticks (half animation rate when far) */
    int hasPath;                    /* +0x114 */
    PEOPATH path;                   /* +0x118 */
    float prevPos[3];               /* +0x128 */
    float vel[3];                   /* +0x134 */
    unsigned state;                 /* +0x140 2 moving, 0x10 hurt, 0x20 kick, 0x100 grab and throw */
    float over;                     /* +0x144 the last advance's overshoot */
    R3DOBJ *lhand, *rhand;          /* +0x150 / +0x154 the nodes "LHANDeff" / "RHANDeff" */
    float handVel[3];               /* +0x158 the left hand's velocity while carrying (0x510d00; no reader traced) */
    float handPrev[3];              /* +0x164 the left hand's last place */
    COLLOBJ *car;                   /* +0x170 the car being handled */
    int carInHand;                  /* +0x174 */
    float grabTimer;                /* +0x17c the grab's wait (0x511360) */
    float kickTimer;                /* +0x180 */
    float carLocal[3][3];           /* +0x1b0 the carried car's place, Y and Z axes in the left hand's frame */
    int code;                       /* +0x1d4 the current path record's code */
    int lastLogical;                /* +0x1d8 the sequence last told to the sound channel (-1) */
    struct PEOPFOOT *foot;          /* +0x1dc the footprints' 0xc-byte record (0x50f960), NULL none */
    LMTINT tint;                    /* +0x1e0 the light map tint's record (0x532e60) */
    /* rebuild only */
    R3DINST *inst;
    char pathName[0x100];           /* the script's Path / name ("" none), read at GMP_CREATE */
    int clother;                    /* the script's Path / clother: -1 no key, else its value (GMP_CREATE) */
    COLLOBJ coll;                  /* the walker as the class-pair collisions see it */
    int listed;
    float velTime;                  /* modern: the frames' time since the velocity was last measured */
    int logSeq;                     /* the sequence last logged */
    int logShown;
    int logState, logStateN;
} PEOPLE;

/* ---- the sequences: play and transition tables (the classes' common code) ---- */

/* @ 0x50f6e0 = 0x513740 = 0x514b10 (with 0x50f870 = 0x5138b0 = 0x514c60 inlined)  one animation step of an NPC:
 * a change to the wanted logical sequence when the transition table allows it (blend of at most 0.1 s), the
 * advance by dt (backwards for a play direction 2; the classes' speed factor 0x50f940 / 0x513990 / 0x514cf0 is the
 * constant 1.0), and at the end of a once-played sequence the change to its follower (blend of at most 0.2 s). */
void npcAnimate(R3DINST *inst, const NPCSEQTAB *t, int want, float dt, float *over)
{
    int cur, blending, ended;
    if (inst->seqCur < 0 || inst->seqCur >= NPC_MAXSEQ)     /* (rebuild only: the original indexes unchecked) */
        return;
    cur = t->logical[inst->seqCur];
    if (want != cur && t->trans[cur * t->n + want] >= 0 && t->seqIndex[want] >= 0)
        instBlendTo(inst, t->seqIndex[want], t->play[want].nextStart, -1.0f);
    blending = inst->blending;
    cur = t->logical[inst->seqCur];
    if (!blending && t->play[cur].dir == 2)
        dt = -dt;
    ended = instAdvance(inst, 1.0f * dt, t->play[cur].mode, over);
    if (ended && !blending && t->play[cur].mode == 1 && t->play[cur].next != -1) {
        int n = t->play[cur].next;
        if (t->seqIndex[n] >= 0)
            instBlendTo(inst, t->seqIndex[n], t->play[n].nextStart, 0.2f);
    }
}

/* the lookup part of 0x50f5d0 / 0x5136c0 / 0x514a90: the instance's sequences of the class's logical names */
void npcSeqLookup(R3DINST *inst, NPCSEQTAB *t, const char *const *names)
{
    int i, k;
    for (i = 0; i < t->n; i++) {
        k = instFindSeq(inst, names[i]);
        if (k < 0 || k >= inst->nSeq || k >= NPC_MAXSEQ) {
            t->seqIndex[i] = -1;
        } else {
            t->seqIndex[i] = k;
            t->logical[k] = i;
        }
    }
}

/* the common start of 0x50f830 / 0x513860 / 0x514c20: every entry loops forward without a follower; and of
 * 0x50f7e0 / 0x513830 / 0x514c00: every change allowed but the one to itself */
void npcSeqDefaults(NPCSEQTAB *t)
{
    int i, k;
    for (i = 0; i < t->n; i++) {
        t->play[i].mode = 0;
        t->play[i].dir = 1;
        t->play[i].next = -1;
        t->play[i].nextStart = 0.0f;
        for (k = 0; k < t->n; k++)
            t->trans[i * t->n + k] = (signed char)(i == k ? -1 : 0);
    }
}

static const char *const s_names[5] = {"Stand", "Walk", "Brosok", "Pendal", "Hurt"};     /* 0x573fc0 */
static NPCSEQTAB s_seq = {5};       /* 0x14ee788 seqIndex, 0x14ee7f0 logical, 0x14ee7a0 play, 0x14ee980 trans */

static R3DOBJ *s_found;
static const char *s_findName;      /* 0x7228ec */

static int findName(R3DOBJ *o, void *param)     /* 0x451640 */
{
    (void)param;
    if (!strcmp(o->name, s_findName)) {
        s_found = o;
        return 0;
    }
    return objForAll(o, findName, NULL);
}

/* @ 0x451600  the object of a tree by its name (case sensitive) */
static R3DOBJ *objFindName(R3DOBJ *root, const char *name)
{
    if (!root)
        return NULL;
    s_found = NULL;
    s_findName = name;
    findName(root, NULL);
    return s_found;
}

/* @ 0x50f5d0  the hand nodes (both required), the sequences by name, the tables (0x50f7e0: Stand / Walk may change
 * to anything, Brosok and Pendal only to Hurt, Hurt to nothing; 0x50f830: Brosok, Pendal, Hurt play once, then
 * Stand), and Stand from 0 */
static int peopleSeqInit(R3DINST *inst, PEOPLE *d)
{
    int i, k;
    d->lhand = objFindName(inst->root, "LHANDeff");
    d->rhand = objFindName(inst->root, "RHANDeff");
    if (!d->lhand || !d->rhand)
        return 0;
    npcSeqLookup(inst, &s_seq, s_names);
    npcSeqDefaults(&s_seq);
    for (i = 2; i < 5; i++) {
        for (k = 0; k < 4; k++)
            s_seq.trans[i * 5 + k] = -1;
        s_seq.play[i].mode = 1;
        s_seq.play[i].next = 0;
    }
    s_seq.trans[2 * 5 + 4] = 0;
    s_seq.trans[3 * 5 + 4] = 0;
    instSetSeq(inst, s_seq.seqIndex[0], 0.0f);
    return 1;
}

/* @ 0x50f8f0  the wanted logical sequence by the state bits */
static int peopleWanted(const PEOPLE *d, unsigned state)
{
    if (state & 0x100)
        return 2;
    if (state & 0x20)
        return 3;
    if (!d->carInHand && (state & 0x10))
        return 4;
    return (state & 3) ? 1 : 0;
}

static int peopleLogical(const R3DINST *inst)
{
    return inst->seqCur >= 0 && inst->seqCur < NPC_MAXSEQ ? s_seq.logical[inst->seqCur] : 0;
}

/* ---- the path ---- */

/* the INST's script text (its SCRI child); interim for the converted script of 0x437910 */
static const char *instScript(MODOBJ *inst)
{
    MODOBJ *c, *first;
    if (!inst || !(first = c = inst->child))
        return NULL;
    do {
        if (c->cls == MOD_SCRI)
            return ((MODSCRI *)c)->text;
        c = c->next;
    } while (c && c != first);
    return NULL;
}

/* interim for 0x449000(inst, section, key, size, out): a string key of a "Section Keys" block; 0 when missing */
static int scriptString(const char *p, const char *section, const char *key, char *out, int size)
{
    size_t klen = strlen(key), slen = strlen(section);
    int in = 0;
    while (p && *p) {
        const char *e = p + strcspn(p, "\r\n"), *q = p;
        while (q < e && (*q == ' ' || *q == '\t'))
            q++;
        if (!_strnicmp(q, "Section", 7)) {
            const char *n = memchr(q, '"', (size_t)(e - q));
            in = n && (size_t)(e - n) > slen + 1 && !_strnicmp(n + 1, section, slen) && n[1 + slen] == '"';
        } else if (!_strnicmp(q, "End", 3)) {
            in = 0;
        } else if (in && (size_t)(e - q) > klen && !_strnicmp(q, key, klen) &&
                   (q[klen] == '(' || q[klen] == ' ' || q[klen] == '\t' || q[klen] == '=')) {
            const char *v = memchr(q, '=', (size_t)(e - q));
            int n = 0;
            if (v) {
                v++;
                while (v < e && (*v == ' ' || *v == '\t' || *v == '"'))
                    v++;
                while (v < e && n < size - 1 && *v != '"')
                    out[n++] = *v++;
                out[n] = 0;
                return 1;
            }
        }
        p = e + strspn(e, "\r\n");
    }
    return 0;
}

/* interim for 0x449000 / 0x448f40 on an INST's own script (the Dog's Path / clother): 0 when there is none */
int npcScriptString(MODOBJ *inst, const char *section, const char *key, char *out, int size)
{
    return scriptString(instScript(inst), section, key, out, size);
}

/* @ 0x511a60  the walker's path: no Path / name key: no path (1); else <ProfilesPath>\<name>.dat through the file
 * layer (a pack's file on Steam): a 0x10-byte header (cursor index, time, record count, a stale pointer) and the
 * records; every second record is dropped, the cursor starts at 0. 0: the file is missing. */
static int peoplePathLoad(PEOPLE *d)
{
    const char *dir = pathGet("ProfilesPath", 0, 0);
    char path[0x208];
    unsigned char *file;
    unsigned size = 0;
    int count, i;
    if (!d->pathName[0]) {
        d->hasPath = 0;
        return 1;
    }
    d->hasPath = 1;
    _snprintf(path, sizeof(path), "%s\\%s.dat", dir ? dir : ".\\Profiles", d->pathName);   /* 0x4893d0 */
    path[sizeof(path) - 1] = 0;
    if (!(file = (unsigned char *)tioLoadFile(path, &size)) || size < 0x10) {
        memFree(file);
        logMsg("People path not found %s", path);
        return 0;
    }
    memcpy(&count, file + 8, 4);
    if (count < 0 || (unsigned)count > (size - 0x10) / 0x20)   /* (rebuild only: a cut file) */
        count = (int)((size - 0x10) / 0x20);
    memFree(d->path.recs);
    if (!(d->path.recs = (PEOPATHREC *)memCalloc((size_t)(count > 0 ? count : 1), sizeof(PEOPATHREC)))) {
        memFree(file);
        return 0;
    }
    memcpy(d->path.recs, file + 0x10, (size_t)count * sizeof(PEOPATHREC));
    memFree(file);
    for (i = 1; i < count / 2; i++)
        d->path.recs[i] = d->path.recs[i * 2];
    d->path.count = count / 2;
    d->path.index = 0;
    d->path.time = 0.0f;
    logLevel(5, "PEOPLE: %s: path %s, %i records, %.2f s\n", d->inst->name, path, d->path.count,
             d->path.count > 0 ? d->path.recs[d->path.count - 1].time : 0.0f);
    return 1;
}

/* @ 0x511f30  the walker placed by a record's position and direction ({pos, dir, code}) */
static void peoplePlace(R3DINST *inst, const float *v)
{
    PEOPLE *d = (PEOPLE *)inst->data;
    float pos[3], dir[3];
    if (!v)
        return;
    pos[0] = v[0], pos[1] = v[1], pos[2] = v[2];
    dir[0] = v[3], dir[1] = v[4], dir[2] = v[5];
    if (d)
        d->code = (int)v[6];
    instSetPosDir(inst, pos, dir);
}

/* @ 0x511cc0  the path's clock moved by dt and the walker put between the two records around it: the place at
 * once, the heading turned towards the path's by at most 180 degrees / s; after the last record the path starts
 * again */
static void peopleWalk(R3DINST *inst, PEOPATH *p, float dt)
{
    PEOPATHREC *recs = p->recs, *a, *b;
    float t, v[7], old[16], oldDir[3], newPos[3], newDir[3], m[16], step, sign;
    const float *fa, *fb;
    double ang;
    int n = 0, i, k;
    if (!recs || p->count < 1)      /* (rebuild only) */
        return;
    t = dt + p->time;
    p->time = t;
    while (recs[p->index].time < t && ++n < 0x33 && p->index < p->count - 1)
        p->index++;
    i = p->index;
    if (i == 0) {
        peoplePlace(inst, recs[0].pos);
        return;
    }
    if (recs[i].time < t) {
        peoplePlace(inst, recs[i].pos);
        p->index = 0;
        p->time = 0.0f;
        return;
    }
    a = &recs[i - 1];
    b = &recs[i];
    fa = a->pos;
    fb = b->pos;
    for (k = 0; k < 7; k++) {
        float x = fa[k];
        if (a->time <= t) {
            x = fb[k];
            if (t <= b->time) {
                float h = b->time - a->time;
                if (1e-06f <= (float)fabs(h))
                    x = (float)(((double)(t - a->time) * (double)(fb[k] - fa[k])) / h + fa[k]);
                else
                    x = 0.0f;
            }
        }
        v[k] = x;
    }
    memcpy(old, inst->matrix, sizeof(old));
    mtxGetAxisZ(inst->matrix, oldDir);
    peoplePlace(inst, v);
    mtxGetPos(inst->matrix, newPos);
    mtxGetAxisZ(inst->matrix, newDir);
    instSetMatrix(inst, old, 0);
    instTranslate(inst, newPos[0], newPos[1], newPos[2], 0);
    ang = vecYawAngle(oldDir, newDir);
    sign = ang < 0.0 ? -1.0f : 1.0f;
    step = dt * 180.0f;
    if ((float)fabs((float)ang) <= dt * 180.0f)
        step = (float)fabs((float)ang);
    mtxSetRotY(m, step * sign);
    instSetMatrix(inst, m, 1);
}

/* ---- the tick ---- */

/* @ 0x510910  1: a racing car (a '$CAR' whose mode, car + 0x50, is neither 1 nor 2) is within range of the
 * walker; *nearest: the distance of the closest such car (sqrt(2e6) without one) */
static int peopleCarNear(const R3DINST *inst, float range, float *nearest)
{
    float p[3], c[3], best = 2e+06f, d;
    const float *m;
    int i, mode, res = 0;
    mtxGetPos(inst->matrix, p);
    for (i = 0; racerCar(i, &m, &mode, NULL, NULL); i++) {
        if (mode == 2 || mode == 1)
            continue;
        mtxGetPos(m, c);
        d = (c[0] - p[0]) * (c[0] - p[0]) + (c[1] - p[1]) * (c[1] - p[1]) + (c[2] - p[2]) * (c[2] - p[2]);
        if (d < range * range)
            res = 1;
        if (d < best)
            best = d;
    }
    if (nearest)
        *nearest = sqrtf(best);
    return res;
}

/* @ 0x510a10  1: the walker is farther than range (x / z) from every view's camera */
static int peopleOutOfViews(const R3DINST *inst, float range)
{
    int i;
    for (i = 0; i < viewCount(); i++)
        if (!instXZBeyond(inst->matrix, viewGet(i)->world, range))
            return 0;
    return 1;
}

/* @ 0x510490  the walker's velocity from its last place (0 for a step of 1 ms or less). Modern: see the file
 * header. */
static void peopleVelocity(R3DINST *inst, PEOPLE *d, float dt)
{
    float p[3];
    if (g_modern.fpsLimit != FPS_ORIGINAL) {
        d->velTime += dt;
        if (d->velTime <= 0.001f)
            return;
        dt = d->velTime;
        d->velTime = 0.0f;
    }
    mtxGetPos(inst->matrix, p);
    d->vel[0] = p[0] - d->prevPos[0];
    d->vel[1] = p[1] - d->prevPos[1];
    d->vel[2] = p[2] - d->prevPos[2];
    if (dt <= 0.001f) {
        d->vel[0] = d->vel[1] = d->vel[2] = 0.0f;       /* 0x70c998 */
    } else {
        dt = 1.0f / dt;
        d->vel[0] = dt * d->vel[0];
        d->vel[1] = dt * d->vel[1];
        d->vel[2] = dt * d->vel[2];
    }
    d->prevPos[0] = p[0], d->prevPos[1] = p[1], d->prevPos[2] = p[2];
}

/* ---- the reaction to cars (the kick) ---- */

/* @ 0x4f3790 -> 0x4f35e0  a car kicked away from a place: an impulse of mass x (the x / z direction from the
 * place to the car x along + up (0, 1, 0) x up) at the car instance's place, and the car leaves its path
 * (0x4fdb40). Also the Dog's response 0x534b40 (0.5 along, 0.12 up). */
static int s_kickNoPath;            /* (0x4f34e0 kicks with 0x4f35e0 alone) */

void carKick(COLLOBJ *car, const float *from, float along, float up)
{
    CARPHYS *c = racerPhys(car);
    CARCONTACT ct;
    float p[3], dx, dz, len, J[3], m;
    mtxGetPos(car->matrix, p);
    dx = p[0] - from[0];
    dz = p[2] - from[2];
    len = sqrtf(dx * dx + dz * dz);
    if (1e-06f <= len && 1e-06f <= fabsf(len - 1.0f)) {
        dx = dx * (1.0f / len);
        dz = dz * (1.0f / len);
    }
    memset(&ct, 0, sizeof(ct));
    ct.bodyA = &c->rb;
    ct.point[0] = p[0], ct.point[1] = p[1], ct.point[2] = p[2];
    ct.hit[0] = p[0], ct.hit[1] = p[1], ct.hit[2] = p[2];
    m = c->rb.mass;
    J[0] = (dx * along + 0.0f * up) * m;
    J[1] = (along * 0.0f + 1.0f * up) * m;
    J[2] = (dz * along + 0.0f * up) * m;
    contactApply(&ct, J);
    if (!s_kickNoPath)
        racerOffPath(car);
}

/* @ 0x4f34e0  a network game's remote car (mode 4) kicked: the kick (0x4f35e0, without leaving the path) on the
 * car's state, the change of its momenta to its owner (0x4f5180 from no object, net id 1), the state put back
 * (0x4f52f0 / 0x4f5400; the rebuild keeps and puts back the rigid body) */
void carKickRemote(COLLOBJ *car, const float *from, float along, float up)
{
    CARPHYS *c = racerPhys(car);
    RBODY save = c->rb;
    float dP[3], dL[3];
    int k;
    s_kickNoPath = 1;
    carKick(car, from, along, up);
    s_kickNoPath = 0;
    for (k = 0; k < 3; k++) {
        dP[k] = c->rb.P[k] - save.P[k];
        dL[k] = c->rb.L[k] - save.L[k];
    }
    c->rb = save;
    netCarKickOut(racerNumber(car), dP, dL);
}

/* @ 0x510bb0  the walker turned about Y towards the car by rate * dt degrees, when the angle is at least that */
void peopleTurnTo(R3DINST *inst, const COLLOBJ *car, float rate, float dt)
{
    float c[3], p[3], z[3], v[3], m[16];
    double ang;
    mtxGetPos(car->matrix, c);
    mtxGetPos(inst->matrix, p);
    mtxGetAxisZ(inst->matrix, z);
    v[0] = c[0] - p[0], v[1] = c[1] - p[1], v[2] = c[2] - p[2];
    ang = vecYawAngle(z, v);
    if ((double)rate * dt <= fabs(ang)) {
        mtxSetRotY(m, (ang < 0.0 ? -1.0f : 1.0f) * rate * dt);
        instSetMatrix(inst, m, 1);
    }
}

/* ---- the grab and throw ---- */

/* @ 0x511010  room for the throw: nothing of the level within 1.5 of the point 2.2 above the walker (0x454970 with
 * the query flags 4) */
static int peopleHeadroom(R3DINST *inst)
{
    float p[3];
    COLLHIT hit;
    mtxGetPos(inst->matrix, p);
    p[1] = (float)((double)p[1] + 2.2f);        /* 0x554b04 */
    return collSphere(g_scene, p, 1.5f, 4, 0.0f, 0.0f, 0, &hit) == 0;
}

/* @ 0x4f37b0  the car is taken by a walker: held (+0xe828), carried (+0xe82c), the grab's time 0 (+0xe830), the
 * throw's -1 (+0xe834); the step 0x4f5fc0 then does no physics */
static void carGrabbed(COLLOBJ *car)
{
    CARPHYS *c = racerPhys(car);
    c->grabbed = 1;
    c->grabTime = 0.0f;
    c->throwTime = -1.0f;
    c->carried = 1;
}

/* @ 0x4f3870  the walker's hand places the car: the instance takes the matrix (0x44c8e0) and the rigid body follows
 * it with the centre of mass offset (0x4f12c0, 0x474f70) */
static void carCarried(COLLOBJ *car, const float *m)
{
    CARPHYS *c = racerPhys(car);
    float off[3];
    c->carried = 0;
    if (c->inst)
        instSetMatrix(c->inst, m, 0);
    off[0] = 0.0f, off[1] = c->cm, off[2] = 0.0f;
    rbSetFromMatrix(&c->rb, c->inst ? c->inst->matrix : m, off);
    rbIntegrateMomentum(&c->rb, 0.0f);          /* (the rebuild keeps the world inertia with the state, as
                                                 * carphys.c's other 0x474f70 calls) */
}

/* @ 0x4f3800  the car is let go: not held, the throw's time 0; with a velocity v: the momentum mass x v, no angular
 * momentum */
static void carThrown(COLLOBJ *car, const float *v)
{
    CARPHYS *c = racerPhys(car);
    c->throwTime = 0.0f;
    c->grabbed = 0;
    if (v) {
        float m = c->rb.mass;               /* car data + 0x57f4 */
        c->rb.P[0] = m * v[0];
        c->rb.P[1] = m * v[1];
        c->rb.P[2] = m * v[2];
        c->rb.L[0] = c->rb.L[1] = c->rb.L[2] = 0.0f;   /* 0x70c998 */
    }
}

/* @ 0x510d00  the carried car: the left hand's velocity (+0x158) from its place (0x44e610) and the last one; the car's
 * place and axes the kept hand-frame ones through the hand's world matrix (0x408460, 0x4f3870); past 2 s of Brosok
 * the throw: 4 up + 7 along the walker's z (0x4f3800), and the chat line 0x4e87 with the car's name */
static void peopleCarry(R3DINST *inst, PEOPLE *d, COLLOBJ *car, float dt)
{
    const float *W;
    float hp[3], pos[3], y[3], z[3], m[16];
    int j;
    if (!d->carInHand || !d->lhand)
        return;
    W = d->lhand->world;
    mtxGetPos(W, hp);
    d->handVel[0] = hp[0] - d->handPrev[0];
    d->handVel[1] = hp[1] - d->handPrev[1];
    d->handVel[2] = hp[2] - d->handPrev[2];
    if (0.0001f < dt) {
        float k = 1.0f / dt;
        d->handVel[0] = k * d->handVel[0];
        d->handVel[1] = k * d->handVel[1];
        d->handVel[2] = k * d->handVel[2];
    }
    d->handPrev[0] = hp[0], d->handPrev[1] = hp[1], d->handPrev[2] = hp[2];
    for (j = 0; j < 3; j++) {
        pos[j] = W[j] * d->carLocal[0][0];
        pos[j] = W[4 + j] * d->carLocal[0][1] + pos[j];
        pos[j] = W[8 + j] * d->carLocal[0][2] + pos[j];
        pos[j] = W[12 + j] + pos[j];
        y[j] = W[j] * d->carLocal[1][0];
        y[j] = W[4 + j] * d->carLocal[1][1] + y[j];
        y[j] = W[8 + j] * d->carLocal[1][2] + y[j];
        z[j] = W[j] * d->carLocal[2][0];
        z[j] = W[4 + j] * d->carLocal[2][1] + z[j];
        z[j] = W[8 + j] * d->carLocal[2][2] + z[j];
    }
    mtxFromAxes(pos, NULL, y, z, m);            /* 0x408460 */
    carCarried(car, m);
    if (2.0f < inst->seqTime) {
        float v[3];
        mtxGetAxisZ(inst->matrix, z);
        v[0] = 0.0f * 4.0f + z[0] * 7.0f;       /* 0x55e9a0 (0, 1, 0) x 4 + z x 7 */
        v[1] = 1.0f * 4.0f + z[1] * 7.0f;
        v[2] = 0.0f * 4.0f + z[2] * 7.0f;
        d->carInHand = 0;
        carThrown(car, v);
        d->grabTimer = 0.0f;
        logLevel(5, "PEOPLE: %s throws the car at %.2f s of Brosok: v %.2f %.2f %.2f (0x510d00)\n", inst->name,
                 inst->seqTime, v[0], v[1], v[2]);
        if (chatGate(racerPhys(car)->mode, 1, 1))   /* 0x4a4dc0 / 0x4ad250: the line 0x4e87 with the car's name */
            chatLine(1, 0x4e87, racerName(car));
    }
}

/* @ 0x511360  while Brosok plays: after 0.5 s (+0x17c) with the car within 1.4 (x / z; else the wait starts again)
 * the walker turns to it (360 degrees / s); between 0.6 and 1.0 s of Brosok it takes the car: the car's place is the
 * left hand's (+0x1b0 = 0), its Y and Z axes are kept in the hand's frame (0x40b1f0, the hand's inverse), then the
 * first carry step (0x510d00) and the car's side (0x4f37b0) */
static void peopleGrab(R3DINST *inst, PEOPLE *d, COLLOBJ *car, float dt)
{
    float p[3], c[3], y[3], z[3], inv[16];
    int j;
    if (d->carInHand)
        return;
    d->grabTimer = dt + d->grabTimer;
    if (!(0.5f <= d->grabTimer))
        return;
    mtxGetPos(inst->matrix, p);
    mtxGetPos(car->matrix, c);
    if (1.4f < sqrtf((p[0] - c[0]) * (p[0] - c[0]) + (p[2] - c[2]) * (p[2] - c[2]))) {
        d->grabTimer = 0.0f;
        return;
    }
    peopleTurnTo(inst, car, 360.0f, dt);
    if (!(peopleLogical(inst) == 2 && 0.6f < inst->seqTime && inst->seqTime < 1.0f) || !d->lhand)
        return;
    d->carInHand = 1;
    mtxGetAxisY(car->matrix, y);
    mtxGetAxisZ(car->matrix, z);
    mtxInverse(d->lhand->world, inv);
    d->carLocal[0][0] = d->carLocal[0][1] = d->carLocal[0][2] = 0.0f;  /* 0x70c998 */
    for (j = 0; j < 3; j++) {
        d->carLocal[1][j] = inv[j] * y[0];
        d->carLocal[1][j] = y[1] * inv[4 + j] + d->carLocal[1][j];
        d->carLocal[1][j] = y[2] * inv[8 + j] + d->carLocal[1][j];
    }
    for (j = 0; j < 3; j++) {
        d->carLocal[2][j] = inv[j] * z[0];
        d->carLocal[2][j] = inv[4 + j] * z[1] + d->carLocal[2][j];
        d->carLocal[2][j] = inv[8 + j] * z[2] + d->carLocal[2][j];
    }
    logLevel(5, "PEOPLE: %s picks a car up at %.2f s of Brosok (0x511360)\n", inst->name, inst->seqTime);
    peopleCarry(inst, d, car, dt);
    carGrabbed(car);
    /* (+ 0x184 = 0: a field of the walker with no reader traced) */
}

/* @ 0x5110b0  does the walker react to this car: not when the car is more than 0.6 above or below; a car within
 * 0.8 (x / z) is kicked (4 times in 5) or picked up and thrown (state 0x100, Brosok: when mayGrab - not a network
 * game's remote car - and there is headroom, 0x511010); a car within 4 that comes at more than 4.166667 m/s
 * (15 km/h) inside 25 degrees of the walker's heading is kicked early. The Guard's branch ('GUAM') is guard.c's
 * guardNotice (and 0x5115e0's is guardKick). */
static int peopleNotice(R3DINST *inst, PEOPLE *d, COLLOBJ *car, int mayGrab)
{
    const float *cv = racerPhys(car)->rb.vel;      /* car + 0x58e0 */
    float p[3], c[3], z[3], v[3], len, dist;
    double ang;
    mtxGetPos(inst->matrix, p);
    mtxGetPos(car->matrix, c);
    if (p[1] + 0.6f < c[1] || c[1] < p[1] - 0.6f)
        return 0;
    mtxGetAxisZ(inst->matrix, z);
    v[0] = c[0] - p[0], v[1] = c[1] - p[1], v[2] = c[2] - p[2];
    len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (1e-06f <= len && 1e-06f <= fabsf(len - 1.0f)) {
        len = 1.0f / len;
        v[0] = v[0] * len, v[1] = v[1] * len, v[2] = v[2] * len;
    }
    ang = vecYawAngle(v, z);
    dist = sqrtf((p[0] - c[0]) * (p[0] - c[0]) + (p[2] - c[2]) * (p[2] - c[2]));
    if (dist < 0.8f) {
        int grab = !(0.2f < (float)rand() * 3.051851e-05f), room = 0;
        static int s_aid = -1;      /* (rebuild only, a test aid: RCCARSRE_PEOPLEGRAB=1 takes the 1-in-5 draw as won) */
        if (s_aid < 0)
            s_aid = getenv("RCCARSRE_PEOPLEGRAB") && atoi(getenv("RCCARSRE_PEOPLEGRAB")) ? 1 : 0;
        if (s_aid)
            grab = 1;
        if (grab && mayGrab)
            room = peopleHeadroom(inst);
        d->state = grab && room ? 0x100 : 0x20;
        logLevel(5, "PEOPLE: %s notices a car %.2f away: %s (0x5110b0%s)\n", inst->name, dist,
                 d->state == 0x100 ? "grab and throw" : "kick",
                 grab && d->state != 0x100 ? (mayGrab ? ", no headroom for the throw" : ", a remote car") : "");
        return 1;
    }
    if (fabsf((float)ang) < 25.0f && dist < 4.0f &&
        4.166667f < sqrtf(cv[0] * cv[0] + cv[1] * cv[1] + cv[2] * cv[2])) {
        logLevel(5, "PEOPLE: %s notices a fast car %.2f away, %.0f degrees off: kick (0x5110b0)\n", inst->name, dist,
                 ang);
        d->state = 0x20;
        return 1;
    }
    return 0;
}

/* @ 0x5115e0  while Pendal plays: the walker turns to the car (360 degrees / s); after 0.5 s, with the car
 * within 1.1 (x / z; else the timer starts again) and the sequence between 0.65 and 1.0 s, the car is kicked
 * away from the walker's place with 4.0 along and 7.0 up */
static void peopleKick(R3DINST *inst, PEOPLE *d, COLLOBJ *car, float dt)
{
    float p[3], c[3];
    if (d->carInHand)
        return;
    mtxGetPos(inst->matrix, p);
    mtxGetPos(car->matrix, c);
    peopleTurnTo(inst, car, 360.0f, dt);
    d->kickTimer = dt + d->kickTimer;
    if (!(0.5f <= d->kickTimer))
        return;
    if (1.1f < sqrtf((p[0] - c[0]) * (p[0] - c[0]) + (p[2] - c[2]) * (p[2] - c[2]))) {
        d->kickTimer = 0.0f;
        return;
    }
    if (peopleLogical(inst) == 3 && 0.65f < inst->seqTime && inst->seqTime < 1.0f) {
        if (netObjNet(inst) && racerPhys(car)->mode == 4)   /* a network game's remote car: 0x4f34e0 */
            carKickRemote(car, p, 4.0f, 7.0f);
        else
            carKick(car, p, 4.0f, 7.0f);
        logLevel(5, "PEOPLE: %s kicks a car at %.2f s of Pendal (0x5115e0)\n", inst->name, inst->seqTime);
        if (chatGate(racerPhys(car)->mode, 1, 1))   /* 0x5117a4: the chat line 0x4e87 with the car's name */
            chatLine(1, 0x4e87, racerName(car));
        d->kickTimer = 0.0f;        /* (+ 0x184 = 0) */
    }
}

/* @ 0x511800  the walker's reaction to the cars: a carried car is carried on (0x510d00); a running Brosok goes on
 * with the grab (0x511360), a running Pendal with the kick (0x5115e0); in Stand / Walk the player's car, then the
 * other cars (seen by a view: 0x4fd5b0; mode not 2) are looked at (0x5110b0). */
static void peopleReact(R3DINST *inst, PEOPLE *d, float dt)
{
    COLLOBJ *player = collActiveCar(0), *obj;
    int logical, i, mode;
    if (!player)
        return;
    if (d->carInHand) {             /* 0x510d00: the carried car */
        if (d->car && !racerPhys(d->car)->grabbed) {
            /* (modern ResetReleasesGrab: the car was reset out of the hand, carphys.c carReset - only the throw
             * clears grabbed otherwise, and it clears carInHand with it) */
            d->carInHand = 0;
            d->grabTimer = 0.0f;
            logLevel(5, "PEOPLE: %s loses the car: it was reset out of the hand\n", inst->name);
            return;
        }
        if (d->car)
            peopleCarry(inst, d, d->car, dt);
        return;
    }
    logical = peopleLogical(inst);
    if (d->state == 0x10 || logical == 4)
        return;
    if (logical == 2) {             /* 0x511360: Brosok, the grab */
        if (d->car)
            peopleGrab(inst, d, d->car, dt);
        return;
    }
    if (logical == 3) {
        if (d->car)
            peopleKick(inst, d, d->car, dt);
        return;
    }
    d->car = NULL;
    if (peopleNotice(inst, d, player, 1)) {
        d->car = player;
        return;
    }
    for (i = 0; racerCar(i, NULL, &mode, NULL, &obj); i++) {
        if (obj == player || !racerCarSeen(obj, 50.0f, 100.0f) || mode == 2)    /* 0x4fd5b0(car, 50, 100) */
            continue;
        if (peopleNotice(inst, d, obj, mode != 4)) {
            d->car = obj;
            return;
        }
    }
}

/* ---- the footprints (0x50f960 / 0x50fe20 / 0x50faa0 / 0x50fd30) ---- */

/* 0x14ee99c .. 0x14ee9a8: zero until 0x50fe20 reads the settings' peop_sole (the game's file: 68, 12, 3, 18) */
static float s_soleDelay, s_soleShiftX, s_soleShiftY, s_soleSize;

/* @ 0x50fe20  group 3 "peop_sole": TimeDelay, ShiftX, ShiftY, Size, each x 0.01 (read as unsigned) */
static void peopleSoleSettings(void)
{
    int v;
    if (setGetInt("peop_sole", "TimeDelay", &v))
        s_soleDelay = (float)(unsigned)v * 0.01f;
    if (setGetInt("peop_sole", "ShiftX", &v))
        s_soleShiftX = (float)(unsigned)v * 0.01f;
    if (setGetInt("peop_sole", "ShiftY", &v))
        s_soleShiftY = (float)(unsigned)v * 0.01f;
    if (setGetInt("peop_sole", "Size", &v))     /* 0x574030 */
        s_soleSize = (float)(unsigned)v * 0.01f;
}

/* @ 0x50f960  with VIDEO / VIDEO_PeopSole missing or not 0, and the prototype not "RepairMan" (exact compare): the
 * record with "sole_footprint"; 0 (the init fails) when the texture is missing */
static int peopleFootInit(R3DINST *inst, PEOPLE *d)
{
    int v;
    d->foot = NULL;
    if (cfgGetInt("VIDEO", "VIDEO_PeopSole", &v) && !v)
        return 1;
    if (inst->proto && !strcmp(inst->proto->name, "RepairMan"))     /* 0x574024 */
        return 1;
    if (!(d->foot = (PEOPFOOT *)memCalloc(1, sizeof(PEOPFOOT))))
        return 0;
    d->foot->timer = 0.0f;
    if (!(d->foot->tex = texFind("sole_footprint"))) {                 /* 0x574014 */
        memFree(d->foot);
        d->foot = NULL;
        return 0;
    }
    peopleSoleSettings();
    return 1;
}

/* @ 0x50fa70  (GMP_TERM) */
static void peopleFootFree(PEOPLE *d)
{
    if (d->foot) {
        memFree(d->foot);
        d->foot = NULL;
    }
}

/* @ 0x50fd30  the decal's callback before its draw: the colour grey (1 - alpha / 255) x 128 with the alpha kept, the
 * texture's u mirrored for the left sole; the material's flag 2 off, 0x20 on */
static void peopleFootCb(void *arg, DECALVERT *v, struct RENDMAT *m)
{
    int i;
    for (i = 0; i < 4; i++) {
        unsigned a = v[i].color >> 24;
        float f = (float)a * (1.0f / 255.0f);
        unsigned g = (unsigned)(int)((1.0f - f) * 128.0f) & 0xff;
        unsigned aa = (unsigned)(int)(f * 255.0f);
        v[i].color = (((aa << 8 | g) << 8 | g) << 8) | g;
    }
    if (arg) {                      /* the left sole */
        v[0].u = 1.0f, v[0].v = 1.0f;
        v[1].u = 1.0f, v[1].v = 0.0f;
        v[2].u = 0.0f, v[2].v = 0.0f;
        v[3].u = 0.0f, v[3].v = 1.0f;
    } else {
        v[0].u = 0.0f, v[0].v = 1.0f;
        v[1].u = 0.0f, v[1].v = 0.0f;
        v[2].u = 1.0f, v[2].v = 0.0f;
        v[3].u = 1.0f, v[3].v = 1.0f;
    }
    m->flags = (m->flags & ~2u) | 0x20;
}

/* @ 0x50faa0  the timer runs down with the tick's time; at 0 while moving (state 2) on a path record of code 1 .. 3
 * or 5 a sole's decal beside the walker (ShiftX to its side, ShiftY up), facing backwards along its z on the
 * ground plane, 30 s with 0.2 s in and 10 s out */
static void peopleFoot(R3DINST *inst, PEOPLE *d, float dt)
{
    static const float up[3] = { 0.0f, 1.0f, 0.0f };   /* 0x55e9a0 */
    PEOPFOOT *f = d->foot;
    float p[3], x[3], z[3], dir[3], s, dot, len;
    int k;
    if (!f)
        return;
    f->timer -= dt;
    if (!(f->timer <= 0.0f) || d->state != 2 || !(d->code > 0 && (d->code < 4 || d->code == 5)))
        return;
    mtxGetPos(inst->matrix, p);
    x[0] = inst->matrix[0], x[1] = inst->matrix[1], x[2] = inst->matrix[2];    /* 0x406640 */
    mtxGetAxisZ(inst->matrix, z);
    s = (f->side == 0 ? 1.0f : -1.0f) * s_soleShiftX;
    for (k = 0; k < 3; k++)
        p[k] = s_soleShiftY * up[k] + x[k] * s + p[k];
    dot = z[0] * up[0] + z[1] * up[1] + z[2] * up[2];
    for (k = 0; k < 3; k++)
        dir[k] = z[k] - dot * up[k];
    len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (len < 1e-6f) {
        dir[0] = 1.0f, dir[1] = 0.0f, dir[2] = 0.0f;                    /* 0x55e990 */
    } else if (fabsf(len - 1.0f) >= 1e-6f) {
        len = 1.0f / len;
        dir[0] *= len, dir[1] *= len, dir[2] *= len;
    }
    dir[0] = -dir[0], dir[1] = -dir[1], dir[2] = -dir[2];
    decalAdd(p, up, s_soleSize, dir, 0xff, f->tex, peopleFootCb, 30.0f, 0.2f, 10.0f, (void *)(intptr_t)f->side);
    f->timer = s_soleDelay;
    f->side = f->side == 0;
}

/* @ 0x510570  (see the file header for the parts left out) */
static void peopleTick(R3DINST *inst, float dt)
{
    PEOPLE *d = (PEOPLE *)inst->data;
    float nearest = 0.0f, adt = dt, animRange = -1.0f, farRange;
    int logical, qual = 0;
    if (!d || !d->ready)
        return;
    if (netObjRemote(inst)) {       /* 0x4a0b90: a client's walker follows the host's (netobj.c): shown unless the
                                     * newest part says off; no walking, reaction or animation of its own */
        d->shown = !netObjRemoteOff(inst);
        goto tail;
    }
    dt = dt * g_coeffPeople;        /* 0x572088 (MAX_IMPULSE / coeffPeople) */
    adt = dt;
    if (netObjServer(inst))         /* 0x4a0bc0: the host's component on (+ 0x208 = 0) */
        netObjSetOff(inst, 0);
    if (!d->hasPath) {
        d->shown = 1;               /* interim: 0x512250 (the body step) is not rebuilt, the walker stands */
    } else {
        logical = peopleLogical(inst);
        if (logical == 0 || logical == 1)
            peopleWalk(inst, &d->path, dt);
        d->shown = peopleCarNear(inst, 50.0f, &nearest);        /* 0x510230(2): 50 */
        if (netObjServer(inst)) {   /* the host: a car within 2 sends more often (bpsLevel 3: 15, 4: 25); off when
                                     * not shown (+ 0x208 = 1) */
            int rate = netObjRate(inst), bps = gmRaceNetGetBps();
            if (!(2.0f <= nearest)) {
                if (bps == 3)
                    rate = 0xf;
                else if (bps == 4)
                    rate = 0x19;
            }
            netObjSetRate(inst, rate);
            if (!d->shown)
                netObjSetOff(inst, 1);
        }
    }
    if (d->shown)
        peopleReact(inst, d, dt);   /* 0x511800 */
    if (d->shown) {
        int skip = 0;
        d->frame++;
        cfgGetInt("Video", "RenderQual", &qual);                /* 0x510230(-1) */
        peopleRanges(qual, NULL, NULL, &animRange, &farRange);
        if (animRange >= 0.0f) {
            if (animRange * 0.3f <= nearest) {                  /* far: every second frame with twice the time */
                if (d->frame % 2 == 0)
                    skip = 1;
                adt = dt + dt;
            }
            if (!skip && peopleOutOfViews(inst, animRange))
                skip = 1;
        }
        if (!skip)
            npcAnimate(inst, &s_seq, peopleWanted(d, d->state), adt, &d->over);
    }
    peopleVelocity(inst, d, dt);
    d->state = 0;
    if (sqrt((double)d->vel[0] * d->vel[0] + (double)d->vel[1] * d->vel[1] + (double)d->vel[2] * d->vel[2]) > 0.01f)
        d->state = 2;
tail:                               /* 0x510884 (also a client's copy) */
    if (d->shown && inst->snd[0]) { /* 0x510884: the voice (`man_voice` / `woman_voice`) when the Hurt sequence
                                     * (logical 4) begins; the channel follows the walker */
        logical = peopleLogical(inst);
        soundObjMove(inst);
        if (logical != d->lastLogical) {
            if (logical == 4) {
                sndChannelPlay(inst->snd[0], 0);
                logLevel(5, "PEOPLE: %s voice %s / %s%s\n", inst->name, sndChannelName(inst->snd[0]),
                         sndChannelSoundName(inst->snd[0], 0),
                         sndChannelHeard(inst->snd[0]) ? "" : " (out of hearing)");
            }
            d->lastLogical = logical;
        }
    }
    if (d->shown)                   /* 0x5108dc: the light map tint, its own contact (mode 1) */
        lmTintUpdate(&d->tint, inst, NULL, dt);
    /* (rebuild only: the log of the changes) */
    if (d->shown != d->logShown) {
        float p[3];
        mtxGetPos(inst->matrix, p);
        logLevel(5, "PEOPLE: %s %s at %.2f %.2f %.2f (path %i / %i, %.2f s; nearest racing car %.1f)\n", inst->name,
                 d->shown ? "shown" : "hidden", p[0], p[1], p[2], d->path.index, d->path.count, d->path.time,
                 nearest);
        d->logShown = d->shown;
    }
    if ((int)d->state != d->logState && d->logStateN < 12) {     /* (the first changes only) */
        float p[3];
        mtxGetPos(inst->matrix, p);
        logLevel(5, "PEOPLE: %s state %x at %.2f %.2f %.2f (path %.2f s, %s)\n", inst->name, d->state, p[0], p[1],
                 p[2], d->path.time, d->shown ? "shown" : "hidden");
        d->logState = (int)d->state;
        d->logStateN++;
    }
    if (inst->seqCur != d->logSeq) {
        logLevel(5, "PEOPLE: %s sequence %i \"%s\"%s\n", inst->name, inst->seqCur,
                 inst->seqCur >= 0 ? inst->seq[inst->seqCur].name : "", inst->blending ? " (blend)" : "");
        d->logSeq = inst->seqCur;
    }
    peopleFoot(inst, d, dt);        /* 0x51087b .. : the tick's last call (a client's copy: the frame's own time) */
}

/* @ 0x5101d0  a walker in a view's camera pass: when shown and within its range (0x510230) in the x / z plane.
 * Interim: with a Video / RenderQual outside 0 .. 2 the original's range is an uninitialised local; here such a
 * setting draws without the distance rule. */
static void peopleDraw(R3D_CAMERA *cam, R3DINST *inst)
{
    PEOPLE *p = (PEOPLE *)inst->data;
    float range = -1.0f, farRange;
    int qual = 0;
    if (!p || !p->shown)
        return;
    cfgGetInt("Video", "RenderQual", &qual);    /* 0x510230 with quality -1 */
    peopleRanges(qual, &range, &farRange, NULL, NULL);
    if (range < 0.0f || !instXZBeyond(inst->matrix, cam->world, range))
        rendInstDraw(inst, NULL);
}

/* @ 0x517970  the AI emulation's entry works while the walker is not shown (data + 4) */
static int peopleAiActive(void *owner)
{
    PEOPLE *d = (PEOPLE *)((R3DINST *)owner)->data;
    return d && !d->shown;
}

/* @ 0x510ab0  20 s after the car's last walker event (car data + 0x44bc), within 3.5, a ProbCheck draw */
static int peopleAiPred(void *owner, COLLOBJ *car)
{
    return aiEmuNearCheck((R3DINST *)owner, car, &racerPhys(car)->aiEmuPeople, 20.0f);
}

/* @ 0x510b90  the chat line 0x4e87 only */
static int peopleAiReset(void *owner, COLLOBJ *car)
{
    (void)owner;
    chatLine(1, 0x4e87, racerName(car));
    return 1;
}

/* @ 0x510330  (see the file header for the parts left out) */
static int peopleInit(R3DINST *inst, PEOPLE *d)
{
    d->ready = 1;
    d->lastLogical = -1;
    d->logSeq = -2;
    d->logShown = -1;
    if (!peoplePathLoad(d))
        return 0;
    if (!peopleSeqInit(inst, d)) {
        logLevel(5, "PEOPLE: %s: no LHANDeff / RHANDeff node\n", inst->name);
        return 0;
    }
    /* 0x5103a0: the footprints (the original after the first walk 0x511cc0, which here is at the end) */
    if (!peopleFootInit(inst, d)) {
        logLevel(5, "PEOPLE: %s: no sole_footprint texture\n", inst->name);
        return 0;
    }
    /* 0x5103ab: Path / clother (0x448f40) present and not 0: the textures named man_1* become "man1_1" and those
     * named man_2* "man2_2" (0x535410, the prefix compared without case); both textures must exist */
    if (d->clother != -1 && d->clother != 0) {
        TEXTURE *t1 = texFind("man1_1"), *t2 = texFind("man2_2");     /* 0x574090 / 0x574088 */
        if (!t1 || !t2) {
            logErr("NE MOGU ODET MUZHIKA!!!");                         /* 0x574060 */
        } else {
            instSwapTex(inst, "man_1", t1);                             /* 0x574080 */
            instSwapTex(inst, "man_2", t2);                             /* 0x574078 */
            logLevel(5, "PEOPLE: %s: clother %i: man_1* -> man1_1, man_2* -> man2_2\n", inst->name,
                     d->clother);                               /* (rebuild only: the log) */
        }
    }
    aiEmuRegister(inst, peopleAiActive, peopleAiPred, peopleAiReset, 0.7f);     /* 0x51040e -> 0x510a60 */
    lmTintInit(&d->tint, 1);                    /* 0x510422: the nearest face within 2 of the walker; */
    lmTintSet(&d->tint, 2.0f, 0.1f, 1.0f, NULL);    /* 0x510444: 2 per second, threshold 0.1, a look a second */
    if (d->hasPath)
        peopleWalk(inst, &d->path, 0.01f);      /* the first placement */
    mtxGetPos(inst->matrix, d->prevPos);        /* (rebuild only: no velocity spike in the first tick) */
    return 1;
}

/* @ 0x50ff10 'PEOP' */
int peopleProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    PEOPLE *d;
    int res = 0, r;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    if (!self)                      /* the class level */
        return (msg >= GMP_INIT_APP && msg <= GMP_TERM) || msg == GMP_TIMER_CLASS ? 1 : 0;
    d = g_scene ? (PEOPLE *)inst->data : NULL;       /* (rebuild only) not after the scene went */
    switch (msg) {
    case GMP_CREATE: {              /* 0x5102d0 */
        const INSTSTART *st = (const INSTSTART *)param;
        if (!(d = (PEOPLE *)memCalloc(1, sizeof(PEOPLE))))
            return 0;
        inst->data = d;
        d->inst = inst;
        d->coll.cls = CLS_PEOPLE;
        d->coll.data = d;
        d->coll.matrix = inst->matrix;
        d->clother = -1;
        if (st && st->inst) {
            char val[32];
            scriptString(instScript(st->inst), "Path", "name", d->pathName, sizeof(d->pathName));
            if (scriptString(instScript(st->inst), "Path", "clother", val, sizeof(val)))
                d->clother = atoi(val);     /* (0x43ca90: an integer key, or a float truncated by __ftol) */
        }
        return 1;
    }
    case GMP_DESTROY:
        if (g_scene && inst->magic && d) {
            memFree(d->path.recs);
            memFree(d->foot);       /* (rebuild only: when no GMP_TERM came) */
            memFree(d);
            inst->data = NULL;
        }
        return lvlObjPost(msg, self, inst, 1);
    case GMP_TIMER:                 /* 0x50ff10 msg 3: when the game is not idle */
        if (!gmpIsGMPIdle()) {
            peopleTick(inst, g_gmp.dt);
            if (d && d->shown)
                npcShadowAdd(inst);     /* (modern CreatureShadows, src\modern\npcshadow.c) */
        }
        netObjPost(msg, param, inst);   /* (0x4a4680's network part, src/net/netobj.c) */
        return 1;
    case 0x25b:                     /* a client: the host's walker in the GSRV bundle (0x4a4680 -> 0x4ec100) */
        netObjPost(msg, param, inst);
        return 1;
    case 0x68:
        peopleDraw((R3D_CAMERA *)param, inst);
        return 1;
    case GMP_INIT:
        if (!d)
            return 0;
        r = peopleInit(inst, d);
        if (r && !d->listed) {      /* interim place of 0x533220 */
            collRegAddObject(&d->coll);
            d->listed = 1;
        }
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, r);
    case GMP_TERM:                  /* 0x510460: the AI emulation's entry removed (0x510a90), the footprints'
                                     * record freed (0x50fa70) */
        aiEmuUnregister(inst);
        if (d)
            peopleFootFree(d);
        netObjPost(msg, param, inst);
        return lvlObjPost(msg, self, inst, 1);
    case 0x27e:                     /* the race's reset: the path from its start (0x511ca0), the handled car
                                     * (+ 0x170) dropped, Stand from 0 (0x50f6c0) */
        if (d) {
            d->path.time = 0.0f;
            d->path.index = 0;
            d->car = NULL;
            instSetSeq(inst, s_seq.seqIndex[0], 0.0f);
        }
        return 1;
    }
    return msg >= GMP_INIT_APP && msg <= GMP_TERM_MAP ? 1 : 0;
}

/* ---- the class-pair collisions ---- */

/* @ 0x511fa0  three spheres of radius 0.2: at the walker's place and 0.2 / 0.4 above it */
static void peopleSpheres(COLLOBJ *obj, int *n, float (*s)[4])
{
    int k;
    *n = 3;
    mtxGetPos(obj->matrix, s[0]);
    s[0][3] = 0.2f;
    for (k = 1; k < 3; k++) {
        s[k][0] = s[k - 1][0] + 0.0f * 0.2f;
        s[k][1] = s[k - 1][1] + 1.0f * 0.2f;
        s[k][2] = s[k - 1][2] + 0.0f * 0.2f;
        s[k][3] = 0.2f;
    }
}

/* @ 0x533ae0  the car-people pre-filter: the car's + 0x4c is 0 */
static int carPeoplePre(COLLOBJ *car, COLLOBJ *people)
{
    (void)people;
    return racerPhys(car)->noHit == 0;
}

/* @ 0x5344b0  a car against a walker: the car leaves its path (0x4fdb40) and car + 0x4430 is cleared; a car
 * faster than 15 km/h makes the walker hurt (0x510ca0: state 0x10); the car is answered like a level contact made
 * between its centre of mass and the spheres' contact point (0x534d50; the response's 7th argument), by impulses
 * on the car alone (0x4f08a0(1, contact, 0)). The walker does not move. Above 10 km/h the car's sound event of a
 * hit (car data + 0xe7f4 = 1, 0x5344c7). */
static int carPeopleHit(COLLOBJ *car, COLLOBJ *people, int ia, int ib, const float *sa, const float *sb,
                        const float *point, const float *normal)
{
    CARPHYS *c = racerPhys(car);
    PEOPLE *d = (PEOPLE *)people->data;
    const float *v = c->rb.vel;     /* car + 0x58e0 */
    CARCONTACT ct;
    (void)ia, (void)ib, (void)sa, (void)sb, (void)normal;
    padContact(c, PADHIT_PERSON, -1.0f);    /* (modern) the pad's rumble */
    c->airTime = 0.0f;
    racerOffPath(car);
    if (10.0f < sqrt((double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2]) * 3.6f)
        c->hitObject = 1;           /* 0x5344c7: above 10 km/h (0x50b810) the car's sound event + 0xe7f4 */
    if (15.0f < sqrt((double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2]) * 3.6f) {
        if (!(d->state & 0x10))     /* (rebuild only: the log) */
            logLevel(5, "PEOPLE: %s hit by a car at %.1f km/h: Hurt (0x5344b0)\n", d->inst->name,
                     sqrt((double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2]) * 3.6f);
        d->state = 0x10;
        padHitSound(c, d->inst->snd[0], 0, PADHIT_PERSON, -1.0f, 1000);   /* (modern) PadSpeaker */
        /* 0x53454a: the walker was hurt by a player's active car whose + 0x56f8 is over 2 s: "Great hit!"
         * (0x4f3900(car, 5.0), + 0x5748 counted, + 0x56ec = 1), + 0x56f8 = 0 */
        if (racerIsActive(car) && c->objTime > 2.0f) {
            racerHitAward(car, 1);
            c->objTime = 0.0f;
        }
    }
    memset(&ct, 0, sizeof(ct));
    ct.bodyA = &c->rb;
    ct.bodyB = NULL;
    ct.valid = 1;
    contactFromCentres(c->rb.pos, point, &ct);
    contactSolve(1, &ct, 0, NULL);
    return 1;
}

/* the People's part of 0x534e70: the class's sphere getter and the car-people pair; then (interim place, so that
 * the caller in racers.c stays as it is) the Guard's, the Crab's, the Spider's, the RoadCar's and the Dog's parts,
 * whose pairs
 * follow it in this order in the original's tables */
int peopleCollRegister(void)
{
    return collRegClass(CLS_PEOPLE, peopleSpheres) && collRegPair(CLS_CAR, CLS_PEOPLE, carPeoplePre, carPeopleHit) &&
           guardCollRegister() && crabCollRegister() && spiderCollRegister() && roadcarCollRegister() &&
           dogCollRegister();
}
