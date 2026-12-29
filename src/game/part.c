/* The particle system: class 'PART' "$$$Particles$$$" (0x476ec0 - 0x478370) and its part of the renderer (0x4591b0 -
 * 0x459ae0). research\reimpl\car_effects.md section 1; the functions below were ported from the disassembly.
 *
 * An emitter is a gmp object of the class (priority 0x51): its data is the 0x19c-byte record made from a
 * descriptor (0x477250), with a pool of particles (free list / used list by index) and two lists of modules: emit
 * modules (per step: they set the rate, the position ...) and particle modules (per new particle: life, scale ...).
 * Every frame (message 0x8a, not while the gmp is idle) the emitter steps (0x478050): with flag 4 in slices of at
 * most 0.02 s; a step runs the emit modules, the emit function, then the particles that existed before the step
 * (life left, the update function). An emitter whose time is over and that has no particle left destroys itself
 * unless it has flag 2. In a view's pass (message 0x68) the particles are projected and listed (0x4599c0 /
 * 0x459ae0, at most 10000); the camera pass's end sorts the list far to near and draws each as a screen quad with
 * the texture (0x459290): alpha blended, or additive with emitter flag 0x10.
 *
 * The stock modules 0x4778c0 (velocity, id 0xa) and 0x477620 (follow an object's matrix) are here; the second pool
 * 0x4783c0 / 0x478440 (the footprints 'FOOT') is src\game\burst.c's.
 * A particle's own texture index (+0x54, not -1) goes through the table 0x836d3c (0x459190), whose count 0x836e40
 * the original never writes (xref: only 0x459190 reads it): such a particle is drawn with `particle`.
 * Interim / not rebuilt: the debug callback 0x836e44; the per-view clip fields (emitter + 0x14c .. 0x158, not
 * read by this code); the frame's counters 0x147c3fc / 0x147c400. The class is registered at the first emitter
 * (the original: 0x4a37a0 at _GM_INIT_CLASSES_USER) and the `particle` texture is looked up then (class message
 * 0x69, 0x4591b0). The class's message 0x7d (an object is destroyed) is the call partOwnerGone. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "rend.h"
#include "spline.h"
#include "gmview.h"
#include "crtsort.h"
#include "part.h"
#include "night.h"
#include "d3d8emu.h"
#include "burst.h"
#ifdef RC_NATIVE_RENDER
#include "modern.h"
#include "carexh.h"
#include "nsmoke.h"
#endif

double x87_sin(double x);

#define PART_CLASS GMP_FOURCC('P', 'A', 'R', 'T')
#define PART_MAX_VISIBLE 10000      /* 0x2710 */
#define PART_EMITTERS 128           /* rebuild only: the list for partOwnerGone / partKillAll */

typedef struct PARTSORT {           /* 0x8234b0: 8 bytes each */
    PARTICLE *p;
    float depth;
} PARTSORT;

static int s_classDone;             /* 0x564880 != -1 */
static int s_prio = 0x51;           /* 0x564884 */
static TEXTURE *s_texParticle;      /* 0x836d38 */
static TEXTURE *s_texTable[0x41];   /* 0x836d3c the textures of a particle's own index (+0x54); 0x41 entries up to
                                     * 0x836e40 */
static int s_nTexTable;             /* 0x836e40 their count: no code of the original writes it, so it stays 0 */

/* @ 0x459190  the texture of a particle's index; NULL (the draw then takes `particle`) outside 0 .. count - 1, i.e.
 * always, as the original fills the table nowhere */
static TEXTURE *partTexByIndex(int i)
{
    if (i > -1 && i < s_nTexTable)
        return s_texTable[i];
    return NULL;
}
static R3D_CAMERA *s_cam;           /* 0x836d30 the camera of the pass */
static int s_nSort;                 /* 0x836d34 */
static PARTSORT s_sort[PART_MAX_VISIBLE];   /* 0x8234b0 */
static EMITTER *s_emitters[PART_EMITTERS];
static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};    /* 0x55e940 */

/* 0x54826e x 3.051851e-05 */
double partRand(void)
{
    return (double)rand() * 3.051851e-05f;
}

static PARTICLE *poolAt(const EMITTER *e, int i)
{
    return (PARTICLE *)(e->pool + (size_t)e->psize * (size_t)i);
}

/* ---- the modules ---- */

/* @ 0x476ec0  an emit module: its callback gets message 0 with the parameter */
PARTMOD *partEmitModCreate(EMITTER *desc, int id, PARTEMITCB cb, unsigned flags, void *param)
{
    PARTMOD *m = (PARTMOD *)memCalloc(1, sizeof(PARTMOD));
    if (!m)
        return NULL;
    m->flags = flags;
    m->id = id;
    m->cb = (void *)cb;
    if (!cb(0, m, desc, param)) {
        memFree(m);
        return NULL;
    }
    return m;
}

/* @ 0x476f10  into the emitter's list (at most 10, one per id), then message 1 */
int partEmitModAdd(EMITTER *e, PARTMOD *m)
{
    int i;
    for (i = 0; i < e->nEmitMod; i++)
        if (e->emitMod[i]->id == m->id)
            return 0;
    if (e->nEmitMod >= 10)
        return 0;
    e->emitMod[e->nEmitMod++] = m;
    return ((PARTEMITCB)m->cb)(1, m, e, NULL);
}

/* @ 0x476f70 */
static int emitModFree(EMITTER *e, PARTMOD *m)
{
    int r;
    if (!m)
        return 0;
    r = ((PARTEMITCB)m->cb)(4, m, e, NULL);
    memFree(m);
    return r != 0;
}

/* @ 0x476fb0 */
PARTMOD *partPartModCreate(EMITTER *desc, int id, PARTPARTCB cb, unsigned flags, void *param)
{
    PARTMOD *m = (PARTMOD *)memCalloc(1, sizeof(PARTMOD));
    if (!m)
        return NULL;
    m->flags = flags;
    m->id = id;
    m->cb = (void *)cb;
    if (!cb(0, m, desc, NULL, param)) {
        memFree(m);
        return NULL;
    }
    return m;
}

/* @ 0x477010 */
int partPartModAdd(EMITTER *e, PARTMOD *m)
{
    int i;
    for (i = 0; i < e->nPartMod; i++)
        if (e->partMod[i]->id == m->id)
            return 0;
    if (e->nPartMod >= 10)
        return 0;
    e->partMod[e->nPartMod++] = m;
    return ((PARTPARTCB)m->cb)(1, m, e, NULL, NULL);
}

/* @ 0x477080 */
static int partModFree(EMITTER *e, PARTMOD *m)
{
    int r;
    if (!m)
        return 0;
    r = ((PARTPARTCB)m->cb)(4, m, e, NULL, NULL);
    memFree(m);
    return r != 0;
}

/* @ 0x4770c0  a message to every emit module: 0 when one of them returned 0 */
static int emitModsCall(EMITTER *e, int msg, void *arg)
{
    int r = 1, i;
    for (i = 0; i < e->nEmitMod; i++)
        if (!((PARTEMITCB)e->emitMod[i]->cb)(msg, e->emitMod[i], e, arg))
            r = 0;
    return r;
}

/* @ 0x477120  a message to the particle module with the id */
int partPartModSet(EMITTER *e, int id, int msg, PARTICLE *p, void *arg)
{
    int i;
    for (i = 0; i < e->nPartMod; i++)
        if (e->partMod[i]->id == id) {
            ((PARTPARTCB)e->partMod[i]->cb)(msg, e->partMod[i], e, p, arg);
            return 1;
        }
    return 0;
}

/* @ 0x477180  a message to every particle module */
static int partModsCall(EMITTER *e, PARTICLE *p, int msg, void *arg)
{
    int i;
    for (i = 0; i < e->nPartMod; i++)
        ((PARTPARTCB)e->partMod[i]->cb)(msg, e->partMod[i], e, p, arg);
    return 1;
}

/* @ 0x477b30  the scale module (id 0xb): data {x, x spread, y, y spread}; a new particle's scale = base + (2 rand
 * - 1) spread, each axis with its own random number; message 6 sets the four values */
static int scaleModCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)
{
    float *d;
    (void)e;
    switch (msg) {
    case 0:
        d = (float *)memCalloc(1, 0x10);
        m->data = d;
        if (!d)
            return 0;
        memcpy(d, arg, 0x10);
        m->flags |= 0x1000000;
        return 1;
    case 4:
        if (m->data) {
            memFree(m->data);
            m->data = NULL;
        }
        return 1;
    case 5:
        d = (float *)m->data;
        p->scaleX = (float)((partRand() * 2.0 - 1.0f) * d[1] + d[0]);
        p->scaleY = (float)((partRand() * 2.0 - 1.0f) * d[3] + d[2]);
        return 1;
    case 6:
        memcpy(m->data, arg, 0x10);
        return 1;
    }
    return 1;
}

/* @ 0x477900 */
PARTMOD *partScaleModule(EMITTER *desc, float x, float xDisp, float y, float yDisp)
{
    float v[4];
    v[0] = x, v[1] = xDisp, v[2] = y, v[3] = yDisp;
    return partPartModCreate(desc, 0xb, scaleModCb, 0, v);
}

/* @ 0x477940 */
int partScaleSet(EMITTER *e, float x, float xDisp, float y, float yDisp)
{
    float v[4];
    v[0] = x, v[1] = xDisp, v[2] = y, v[3] = yDisp;
    return partPartModSet(e, 0xb, 6, NULL, v);
}

/* @ 0x477980  the life module (id 5): data {life, spread}; a new particle's life = life + (2 rand - 1) spread */
static int lifeModCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)
{
    float *d;
    (void)e;
    switch (msg) {
    case 0:
        d = (float *)memCalloc(1, 8);
        m->data = d;
        if (!d)
            return 0;
        memcpy(d, arg, 8);
        m->flags |= 0x1000000;
        return 1;
    case 4:
        if (m->data) {
            memFree(m->data);
            m->data = NULL;
        }
        return 1;
    case 5:
        d = (float *)m->data;
        p->life = (float)((partRand() * 2.0 - 1.0f) * d[1] + d[0]);
        return 1;
    case 6:
        memcpy(m->data, arg, 8);
        return 1;
    }
    return 1;
}

/* @ 0x477860 */
PARTMOD *partLifeModule(EMITTER *desc, float life, float disp)
{
    float v[2];
    v[0] = life, v[1] = disp;
    return partPartModCreate(desc, 5, lifeModCb, 0, v);
}

/* @ 0x477890  the life module's values set (message 6 to the module with id 5) */
int partLifeSet(EMITTER *e, float life, float disp)
{
    float v[2];
    v[0] = life, v[1] = disp;
    return partPartModSet(e, 5, 6, NULL, v);
}

/* @ 0x477a60  the velocity module (id 0xa): data {direction, span}; a new particle's velocity gains a random
 * direction within span degrees of the direction (0x4106d0) */
static int velModCb(int msg, PARTMOD *m, EMITTER *e, PARTICLE *p, void *arg)
{
    float *d, v[3];
    (void)e;
    switch (msg) {
    case 0:
        d = (float *)memCalloc(1, 0x10);
        m->data = d;
        if (!d)
            return 0;
        memcpy(d, arg, 0x10);
        m->flags |= 0x1000000;
        return 1;
    case 4:
        if (m->data) {
            memFree(m->data);
            m->data = NULL;
        }
        return 1;
    case 5:
        d = (float *)m->data;
        vecRandomCone(d, d[3], v, rand);
        p->vel[0] = v[0] + p->vel[0];
        p->vel[1] = v[1] + p->vel[1];
        p->vel[2] = v[2] + p->vel[2];
        return 1;
    }
    return 1;
}

/* @ 0x4778c0 */
PARTMOD *partVelocityModule(EMITTER *desc, const float *dir, float span)
{
    float v[4];
    v[0] = dir[0], v[1] = dir[1], v[2] = dir[2], v[3] = span;
    return partPartModCreate(desc, 0xa, velModCb, 0, v);
}

typedef struct PARTFOLLOW {         /* rebuild only: the original's data is the object itself (matrix + 0xf8) */
    void *owner;
    const float *matrix;
} PARTFOLLOW;

/* @ 0x477620  the follow module (an emit module): a step puts the emitter at the object's place and gives it the
 * object's matrix; message 5 for the object (it is destroyed): the identity matrix, with module flag 1 the
 * emitter's time over, and 0 (the emitter ends). Interim: the object is given as the owner (what partOwnerGone is
 * called with) and its matrix. */
static int followModCb(int msg, PARTMOD *m, EMITTER *e, void *arg)
{
    PARTFOLLOW *f = (PARTFOLLOW *)m->data;
    switch (msg) {
    case 0:
        m->data = arg;
        return arg != NULL;
    case 2:
        if (f && f->matrix) {
            e->pos[0] = f->matrix[12], e->pos[1] = f->matrix[13], e->pos[2] = f->matrix[14];   /* 0x40cbb0 */
            memcpy(e->matrix, f->matrix, sizeof(e->matrix));
        }
        return 1;
    case 4:
        if (f) {
            memFree(f);             /* (rebuild only: the record of the owner and its matrix) */
            m->data = NULL;
        }
        return 1;
    case 5:
        if (!f || f->owner != arg)
            return 1;
        memcpy(e->matrix, s_ident, sizeof(s_ident));
        if (m->flags & 1)
            e->timeLeft = -1.0f;
        return 0;
    }
    return 1;
}

/* the follow module of an emitter descriptor (0x476ec0 with 0x477620 and the object as the parameter) */
PARTMOD *partFollowModule(EMITTER *desc, int id, unsigned flags, void *owner, const float *matrix)
{
    PARTFOLLOW *f = (PARTFOLLOW *)memCalloc(1, sizeof(PARTFOLLOW));
    PARTMOD *m;
    if (!f)
        return NULL;
    f->owner = owner;
    f->matrix = matrix;
    if (!(m = partEmitModCreate(desc, id, followModCb, flags, f)))
        memFree(f);
    return m;
}

/* ---- the pool ---- */

/* @ 0x477dd0  every particle free: the used ones lose their life, then the whole pool is chained */
static void poolReset(EMITTER *e)
{
    int n = e->count - 1, i = e->first;
    while (i >= 0) {
        PARTICLE *p;
        int t = n--;
        if (t < 0)
            break;
        p = poolAt(e, i);
        p->lifeLeft = -1.0f;
        i = p->next;
    }
    if (n < 0)                      /* (as the original: also said when every particle of the pool was used) */
        logLevel(5, "Inconsistent emitter found\n");
    for (i = 0; i < e->count; i++) {
        PARTICLE *p = poolAt(e, i);
        p->lifeLeft = -1.0f;
        p->prev = i - 1;
        p->next = i + 1;
    }
    poolAt(e, 0)->prev = -1;
    poolAt(e, e->count - 1)->next = -1;
    e->freeHead = 0;
    e->first = -1;
    e->last = -1;
}

/* @ 0x477c70  the emitter's start: its time, the pool of rate x seconds x 1.01 + 1 particles (at least 3) of
 * 0x74 bytes + the extra ones, the previous position, the identity matrix, the default emit function, the size
 * line of flags2 0x80 (size = K depth + D through (distMin, sizeMin) and (distMax, sizeMax)), the default
 * texture */
static int emitterInit(EMITTER *e, float seconds, int extra)
{
    double dd;
    e->timeLeft = e->life;
    e->count = (int)(e->rate * seconds * 1.01f + 1.0f);
    e->psize = (int)sizeof(PARTICLE) + (extra > 0 ? extra - 1 : 0);
    if (e->count < 3)
        e->count = 3;
    e->pool = (unsigned char *)memCalloc((size_t)e->count, (size_t)e->psize);
    if (!e->pool)
        return 0;
    poolReset(e);
    memcpy(e->prev, e->pos, 12);
    memcpy(e->matrix, s_ident, sizeof(s_ident));
    e->frac = 0.0f;
    if (!e->emitFn)
        e->emitFn = partEmitDefault;
    dd = e->distMax - e->distMin;
    e->sizeXK = (float)((e->sizeXMax - e->sizeXMin) / dd);
    e->sizeXD = (float)(e->sizeXMin - e->distMin * (double)e->sizeXK);
    e->sizeYK = (float)((e->sizeYMax - e->sizeYMin) / dd);
    e->sizeYD = (float)(e->sizeYMin - e->distMin * (double)e->sizeYK);
    if (!e->tex)
        e->tex = s_texParticle;
    return 1;
}

/* @ 0x477ea0  the emitter's memory: the modules (message 4), the user data, the pool */
static void emitterFree(EMITTER *e)
{
    int i;
    if (e->pool)
        poolReset(e);
    for (i = 0; i < e->nEmitMod; i++) {
        emitModFree(e, e->emitMod[i]);
        e->emitMod[i] = NULL;
    }
    for (i = 0; i < e->nPartMod; i++) {
        partModFree(e, e->partMod[i]);
        e->partMod[i] = NULL;
    }
    if (e->user) {
        memFree(e->user);
        e->user = NULL;
    }
    memFree(e->pool);
    e->pool = NULL;
}

/* @ 0x477f50  a new particle from the template (0x74 bytes): the first free one goes to the used list's end; the
 * emitter's colour, scale 1, the particle modules' message 5 and life left = life (not for a template with flag
 * 8); 0 when the pool is full */
int partSpawn(EMITTER *e, const PARTICLE *tmpl)
{
    PARTICLE *p;
    int idx = e->freeHead, next;
    if (idx < 0)
        return 0;
    p = poolAt(e, idx);
    next = p->next;
    memset(p, 0, (size_t)e->psize);
    *p = *tmpl;
    p->emitter = e;
    e->freeHead = next;
    p->prev = e->last;
    p->next = -1;
    if (e->last >= 0)
        poolAt(e, e->last)->next = idx;
    e->last = idx;
    if (e->first < 0)
        e->first = idx;
    p->r = e->r;
    p->g = e->g;
    p->b = e->b;
    if (!(p->flags & PF_PRESET)) {
        p->scaleX = 1.0f;
        p->scaleY = 1.0f;
    }
    if (e->flags2 & EMF2_NO_DEPTH)
        p->flags |= PF_NO_DEPTH;
    p->tex = -1;
    if (!(p->flags & PF_PRESET)) {
        partModsCall(e, p, 5, NULL);
        if (!(p->flags & PF_PRESET))
            p->lifeLeft = p->life;
    }
    return 1;
}

/* @ 0x4776e0  the default emit function: the step's particles (partEmitCount) spread from the last position to
 * the present one */
int partEmitDefault(EMITTER *e, float dt)
{
    int n = partEmitCount(e->rate, dt, &e->frac, e->timeLeft), i;
    float base[3];
    memcpy(base, e->prev, 12);
    e->emitted = n;
    for (i = 0; i < n; i++) {
        PARTICLE t;
        memset(&t, 0, sizeof(t));
        partEmitPoint(base, e->pos, i, n, t.pos);
        if (!partSpawn(e, &t))
            return 0;
    }
    return 1;
}

/* ---- the step ---- */

/* @ 0x478370  a particle's step: the life left; then the emitter's update function (0: the particle ends) */
static int particleStep(PARTICLE *p, float dt)
{
    p->lifeLeft = p->lifeLeft - dt;
    if (p->lifeLeft < 0.0f)
        return 0;
    if (!p->emitter->update(p->emitter, p, &dt)) {
        p->lifeLeft = -2000000.0f;
        return 0;
    }
    return 1;
}

/* @ 0x478270  the particles from the first one to the last that existed when the step began (all of them when
 * there was none): the ended ones go back to the free list; 1 when a particle is left */
static int particlesStep(EMITTER *e, float dt)
{
    int none = 1, end = e->lastAtStart, i = e->first;
    if (end >= 0)
        end = poolAt(e, end)->next;
    while (i != end) {
        PARTICLE *p = poolAt(e, i);
        if (particleStep(p, dt)) {
            e->alive++;
            none = 0;
            i = p->next;
        } else {
            int next = p->next;
            if (next >= 0)
                poolAt(e, next)->prev = p->prev;
            else
                e->last = p->prev;
            if (p->prev >= 0)
                poolAt(e, p->prev)->next = next;
            else
                e->first = next;
            p->prev = -1;
            p->next = e->freeHead;
            e->freeHead = i;
            i = next;
        }
    }
    return !none;
}

/* @ 0x4781a0  one step: the emitter's time, the emit modules (message 2 with &dt), the emit function, the
 * position kept as the previous one, the particles; 0 when the time is over and no particle is left */
static int emitterStep(EMITTER *e, float dt)
{
    int i, left;
    e->timeLeft = e->timeLeft - dt;
    e->alive = 0;
    for (i = 0; i < e->nEmitMod; i++)
        ((PARTEMITCB)e->emitMod[i]->cb)(2, e->emitMod[i], e, &dt);
    e->lastAtStart = e->last;
    if (e->emitFn)
        e->emitFn(e, dt);
    memcpy(e->prev, e->pos, 12);
    left = particlesStep(e, dt);
    if (e->timeLeft < 0.0f && !left)
        return 0;
    return 1;
}

/* @ 0x478050 / 0x478070  the frame's step: the hidden flag is cleared; with flag 4 slices of at most 0.02 s
 * (partSliceBegin ..) */
static int emitterFrame(EMITTER *e, float dt)
{
    PARTSLICE s;
    int r = 1;
    e->flags &= ~EMF_HIDDEN;
    if (!(e->flags & EMF_SUBSTEP))
        return emitterStep(e, dt);
    partSliceBegin(&s, e->prev, e->pos, dt);
    while (partSliceNext(&s, e->pos)) {
        r &= emitterStep(e, s.slice);
        partSliceDone(&s);
    }
    return r;
}

/* ---- the gmp object ---- */

static void listAdd(EMITTER *e)
{
    int i;
    for (i = 0; i < PART_EMITTERS; i++)
        if (!s_emitters[i]) {
            s_emitters[i] = e;
            return;
        }
}

static void listRemove(EMITTER *e)
{
    int i;
    for (i = 0; i < PART_EMITTERS; i++)
        if (s_emitters[i] == e)
            s_emitters[i] = NULL;
}

/* @ 0x4599c0  the emitter's particles into the pass's list: the viewport's scale against 640 x 480, then each
 * used particle projected (0x459ae0): listed with its depth + the emitter's bias (at most 10000), its alpha by
 * the life left, its colour from the three splines over life left / life when the emitter has them (0 .. 255) */
static void emitterCollect(R3D_CAMERA *cam, EMITTER *e)
{
    int i;
    s_cam = cam;                    /* (the original projects with the pass's camera 0x836d30: the same) */
    e->vpScaleX = cam->vpW * 0.0015625f;
    e->vpScaleY = cam->vpH * 0.0020833334f;
    for (i = e->first; i >= 0;) {
        PARTICLE *p = poolAt(e, i);
        float depth;
        i = p->next;
        if (!partProject(cam, p, &depth))
            continue;
        if (s_nSort >= PART_MAX_VISIBLE)
            continue;
        s_sort[s_nSort].p = p;
        s_sort[s_nSort].depth = depth;
        s_nSort++;
        partFade(p);
        if (e->splR && e->splG && e->splB) {
            float t = (1.0f / p->life) * p->lifeLeft;
            double v = splEvalD(e->splR, t, NULL);
            p->r = (float)(v < 0.0 ? 0.0 : v > 255.0 ? 255.0 : v);
            v = splEvalD(e->splG, t, NULL);
            p->g = (float)(v < 0.0 ? 0.0 : v > 255.0 ? 255.0 : v);
            v = splEvalD(e->splB, t, NULL);
            p->b = (float)(v < 0.0 ? 0.0 : v > 255.0 ? 255.0 : v);
        }
    }
}

/* @ 0x477300  the class's handler */
static int partProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    EMITTER *e = (EMITTER *)user;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:                /* 0x477550: the record */
        if (!self)
            return 0;
        self->user = memCalloc(1, sizeof(EMITTER));
        return self->user != NULL;
    case GMP_DESTROY:               /* 0x477580 */
        if (self && e) {
            listRemove(e);
            emitterFree(e);
            memFree(e);
            self->user = NULL;
        }
        return 1;
    case 0x68:                      /* 0x477419: a view's pass (param: the view) */
        if (!e || !e->pool || !param)
            return 1;
        if (e->view != -1 && ((GMVIEW *)param)->index != e->view)
            return 1;
        if (!(e->flags & EMF_HIDDEN))               /* 0x459240 */
            emitterCollect((R3D_CAMERA *)param, e);
        return 1;
    case 0x6e:                      /* 0x4773bf */
        gmpDestroyAddressPtr(self);
        return 1;
    case 0x8a:                      /* 0x4773d2 -> 0x4775b0: the frame */
        if (!e || !e->pool || gmpIsGMPIdle())
            return 1;
        if (!emitterFrame(e, g_gmp.dt) && !(e->flags & EMF_KEEP))
            gmpSendMsg(self, 0x6e, NULL, self);
        return 1;
    case 0x8d:                      /* 0x477455: every particle goes */
        if (e && e->pool)
            poolReset(e);
        return 1;
    }
    return msg >= GMP_INIT_APP && msg <= GMP_TERM ? 1 : 0;
}

/* @ 0x4771e0 (called by 0x4a37a0 with the id 'PART' and the priority 0x51); interim place: the first emitter */
int partRegisterClass(void)
{
    if (s_classDone)
        return 1;
    if (!gmpRegisterClass(PART_CLASS, "$$$Particles$$$", partProc, s_prio))
        return 0;
    s_classDone = 1;
    return 1;
}

/* @ 0x477250  an emitter from a descriptor: a gmp object of the class whose record takes the descriptor (with
 * its modules and user data), then the pool (0x477c70). NULL on failure. */
EMITTER *partCreate(const EMITTER *desc, float seconds, int extra)
{
    GMPADDR *a;
    EMITTER *e;
    if (!partRegisterClass())
        return NULL;
    if (!s_texParticle) {           /* 0x4591b0 (class message 0x69) */
        s_texParticle = texFind("particle");
        if (s_texParticle)
            logMsg("partRendInit: _PART_MAX_VISIBLE = %d\n", PART_MAX_VISIBLE);
    }
    a = gmpCreateAddressParam(PART_CLASS, gmpGetFreeNmb(PART_CLASS), 0, NULL, NULL, (void *)desc, s_prio);
    if (!a || !a->user)
        return NULL;
    e = (EMITTER *)a->user;
    *e = *desc;
#ifdef _M_IX86
    e->addrId = a->id;
    e->addrNmb = a->nmb;
#else
    e->addr = a;
#endif
    if (!emitterInit(e, seconds, extra))
        return NULL;
    listAdd(e);
    return e;
}

/* @ 0x4772d0  the emitter's object is destroyed (message 0x6e) */
void partDestroy(EMITTER *e)
{
#ifdef _M_IX86
    GMPADDR *a = gmpFindAddress(e->addrId, e->addrNmb);
#else
    GMPADDR *a = e->addr;
#endif
    if (a)
        gmpSendMsg(a, 0x6e, NULL, a);
}

/* @ 0x4775f0 for every emitter (the class's message 0x7d: a game object is destroyed): the emit modules' message
 * 5 with the object; an emitter one of whose modules answers 0 is destroyed */
void partOwnerGone(void *owner)
{
    int i;
    for (i = 0; i < PART_EMITTERS; i++) {
        EMITTER *e = s_emitters[i];
        if (e && !emitModsCall(e, 5, owner))
            partDestroy(e);
    }
}

/* @ 0x477230  the class's message 0x8d to every emitter */
void partKillAll(void)
{
    int i;
    for (i = 0; i < PART_EMITTERS; i++)
        if (s_emitters[i] && s_emitters[i]->pool)
            poolReset(s_emitters[i]);
}

/* ---- the renderer's part ---- */

#ifdef RC_NATIVE_RENDER
/* (native renderer DepthParticles) the particles drawn as puffs (src\native\nsmoke.c): the blended ones with the dust and smoke
 * textures; -1: not one of them, else SMOKE_* */
static int partPuffKind(const EMITTER *e)
{
    const char *s = e->tex ? e->tex->name : "";
    if (e->flags & EMF_ADDITIVE)
        return -1;
    for (; *s; s++)
        if (!_strnicmp(s, "dust", 4) || !_strnicmp(s, "smoke", 5) || !_strnicmp(s, "dym", 3))
            return exhaustOwns(e) || burstSmokeOwns(e) ? SMOKE_EXHAUST : hatchOwns(e) ? SMOKE_STEAM : SMOKE_DUST;
    return -1;
}

/* the pass's list has such a particle: its scene's depth is copied, the puffs' pass begins */
static int partPuffs(const R3D_CAMERA *cam, int n)
{
    int i;
    if (!g_modern.depthParticles)
        return 0;
    if (nsmokeBeamsOn()) {          /* (Volumetrics too: the lamps' beams, with or without a particle in view) */
        d8DepthCopy();
        if (nsmokeBegin(cam->vpX, cam->vpY, cam->vpW, cam->vpH)) {
            nsmokeBeams();
            return 1;
        }
        return 0;
    }
    for (i = 0; i < n; i++)
        if (s_sort[i].p->tex == -1 && partPuffKind(s_sort[i].p->emitter) >= 0) {
            d8DepthCopy();
            return nsmokeBegin(cam->vpX, cam->vpY, cam->vpW, cam->vpH);
        }
    return 0;
}
#endif

/* @ 0x459210  a camera pass begins: its camera, an empty list */
void partRendBegin(R3D_CAMERA *cam)
{
    s_cam = cam;
    s_nSort = 0;
}

/* @ 0x459960  far first */
static int sortCmp(const void *a, const void *b)
{
    float da = ((const PARTSORT *)a)->depth, db = ((const PARTSORT *)b)->depth;
    if (da > db)
        return -1;
    if (da < db)
        return 1;
    return 0;
}

/* @ 0x4570d0  the driver's blend mode for the flags, the current material's bits 2 / 4 changed with them */
static void blendFlags(unsigned f)
{
    if (g_rendDrv.blendFlags && g_rendMat.flags != f) {
        g_rendDrv.blendFlags(f);
        g_rendMat.flags = (g_rendMat.flags & ~6u) | f;
    }
}

/* @ 0x459230 / 0x459260 / 0x459290  the pass's particles, at the camera pass's end: sorted far to near, each a
 * quad about its place on the screen. Half sizes: the emitter's size / depth (or, flags2 0x80, the size line by
 * the depth clamped to size min .. max) x the particle's scale x the viewport's width / 640 (both axes), then the
 * emitter's draw callback; z = depth + bias, not nearer than the near plane; turned by the particle's angle
 * (cos = sqrt(1 - sin^2), so never negative, as the original); the texture changes on demand; a particle with
 * flag 2 is drawn with material flag 0x200000. */
void partRendDraw(void)
{
    R3D_CAMERA *cam = s_cam;
    RENDVERTEX v[4];
    RENDMAT m;
    int n = s_nSort, i, k;
#ifdef RC_NATIVE_RENDER
    int puffs;
#endif
    s_cam = NULL;
    s_nSort = 0;
#ifdef RC_NATIVE_RENDER
    puffs = -1;
    if (n <= 0 && cam && nsmokeBeamsOn())
        partPuffs(cam, 0);
#endif
    if (n <= 0 || !cam || !g_rendDrv.drawPoly)
        return;
    if (s_sort[0].p->emitter->flags2 & EMF2_UNSUPP) {
        logErr("UNSUPPORTED");
        return;
    }
    crtQsort(s_sort, (size_t)n, sizeof(PARTSORT), sortCmp);
    memset(v, 0, sizeof(v));
    memset(&m, 0, sizeof(m));
    v[1].v0 = 1.0f;
    v[2].u0 = 1.0f;
    v[2].v0 = 1.0f;
    v[3].u0 = 1.0f;
    m.flags = 5;
    m.nLayers = 1;
    m.layer[0] = s_texParticle;
    m.slot[0] = 0;
    rendSetState(&m);
#ifdef RC_NATIVE_RENDER
    if (puffs < 0)
        puffs = partPuffs(cam, n);  /* (native renderer DepthParticles) */
#endif
    for (i = 0; i < n; i++) {
        PARTICLE *p = s_sort[i].p;
        EMITTER *e = p->emitter;
        TEXTURE *tex;
        float cx, cy, hx, hy;
        double d, rhw;
        float lit[3];
        unsigned color;
        if (e->preDrawCb)
            e->preDrawCb(cam, p);
        tex = p->tex == -1 ? e->tex : partTexByIndex(p->tex);
        if (m.layer[0] != tex) {
            if (!tex)
                tex = s_texParticle;
            if (m.layer[0] != tex) {
                m.layer[0] = tex;
                rendSetState(&m);
            }
        }
        if (p->flags & PF_NO_DEPTH) {
            if (!(m.flags & 0x200000)) {
                m.flags |= 0x200000;
                rendSetState(&m);
            }
        } else if (m.flags & 0x200000) {
            m.flags &= ~0x200000u;
            rendSetState(&m);
        }
        cx = (p->sx - cam->winX) * cam->scaleX + cam->vpX;
        cy = (cam->winH + cam->winY - p->sy) * cam->scaleY + cam->vpY;
        if (!(e->flags2 & EMF2_SIZE_DIST)) {
            double inv = 1.0f / p->depth;
            hx = (float)(e->sizeXMin * inv);
            hy = (float)(e->sizeYMin * inv);
        } else {
            float s = e->sizeXK * p->depth + e->sizeXD;
            hx = s < e->sizeXMin ? e->sizeXMin : s > e->sizeXMax ? e->sizeXMax : s;
            s = e->sizeYK * p->depth + e->sizeYD;
            hy = s < e->sizeYMin ? e->sizeYMin : s > e->sizeYMax ? e->sizeYMax : s;
        }
        if (fabs(hx) < 1e-06f || fabs(hy) < 1e-06f)
            continue;
        hx = p->scaleX * e->vpScaleX * hx;
        hy = p->scaleY * e->vpScaleX * hy;
        d = e->bias + p->depth;
        if (d < cam->zn)
            d = cam->zn;
        rhw = cam->zn / d;
        for (k = 0; k < 4; k++) {
            v[k].rhw = (float)rhw;
            v[k].z = (float)d;
        }
        color = partColor(p, (e->flags & EMF_ADDITIVE) != 0);
        if (e->drawCb)
            e->drawCb(e, p, &hx, &hy, &color);
        for (k = 0; k < 4; k++)
            v[k].color = color;
        v[0].x = cx - hx, v[0].y = cy - hy;
        v[1].x = cx - hx, v[1].y = cy + hy;
        v[2].x = cx + hx, v[2].y = cy + hy;
        v[3].x = cx + hx, v[3].y = cy - hy;
        if (!(fabs(p->angle) < 1e-06f)) {
            double s = x87_sin(p->angle * 0.017453292f), c = sqrt(1.0f - s * s);
            for (k = 0; k < 4; k++) {
                double dx = v[k].x - cx, dy = v[k].y - cy;
                v[k].x = (float)(dx * c + cx - dy * s);
                v[k].y = (float)(dy * c + dx * s + cy);
            }
        }
#ifdef RC_NATIVE_RENDER
        if (puffs) {                /* (native renderer DepthParticles: a puff with a thickness instead of the quad; the puffs so
                                     * far before any other particle, so the order stays) */
            int kind = p->tex == -1 ? partPuffKind(e) : -1;
            if (kind >= 0) {
                unsigned h;
                memcpy(&h, &p->life, sizeof(h));
                h += (unsigned)(((unsigned char *)p - e->pool) / e->psize) * 2654435761u;
                nsmokeAdd(p->pos, 0.5f * (float)(fabs(hx) + fabs(hy)), p->depth, color, 1.0f - p->lifeLeft / p->life, h, kind,
                          p->vel);
                continue;
            }
            nsmokeFlush();
        }
#endif
        if (e->flags & EMF_ADDITIVE) {
            blendFlags(5);
            m.flags = (m.flags & ~2u) | 5;
        } else {
            blendFlags(3);
            m.flags = (m.flags & ~4u) | 3;
        }
        /* (modern Night: a blended particle - the dust, the smoke - takes the lamps' light at its place, nightLightAt,
         * worked out here and drawn unlit: the screen-space quad has no world place for the shaders' lights) */
        if (!(e->flags & EMF_ADDITIVE) && nightLightAt(p->pos, lit)) {
            unsigned c = color, out = c & 0xff000000u;
            for (k = 0; k < 3; k++) {
                float x = (float)((c >> (16 - 8 * k)) & 0xff) * lit[k];
                out |= (unsigned)(x > 255.0f ? 255.0f : x) << (16 - 8 * k);
            }
            for (k = 0; k < 4; k++)
                v[k].color = out;
            d8NightUnlit(1);
            g_rendDrv.drawPoly(4, v, &m);
            d8NightUnlit(0);
            continue;
        }
        g_rendDrv.drawPoly(4, v, &m);
    }
#ifdef RC_NATIVE_RENDER
    if (puffs)
        nsmokeFlush();
#endif
}
