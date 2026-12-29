/* Modern (not in the original game): vertex frames of a mod's model.
 *
 * A MESH may carry two of the rebuild's own chunks (mod.c): 0x34f4 {frame count, frames per second x 1000} and
 * 0x74f3 the vertices' places of every frame (frames x vertices x 3 floats). The object made from such a mesh is
 * the model's template; every copy of it in an instance (r3dobj.c cloneObj) plays the frames in a loop, mixed
 * between two neighbouring frames, by rewriting its vertices. The converted PS2 tutorial's kid on the tricycle
 * pedals so: his poses are baked from the PS2 skeleton and keys (research\ps2\ps2skin.py), since the road car
 * class has no bones.
 * A header with more than two values names clips: {first frame, frame count} each; a copy plays clip 0 in a loop
 * until its class picks another (vanimInstClip: the Dog class's run / stand / attack = clips 0 / 1 / 2, the PS2
 * bull's Walk / Rest / Kix and the crocodile's Walk / Rest / Catch); each copy keeps its own clock then.
 * The face normals stay the first frame's; every player sees its own clock (nothing is sent in a network game). */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "rend.h"
#include "vanim.h"
#include "netsync.h"

float raceClock(void);              /* 0x4a0e90 (racelogic.c) */

#define VANIM_CLIPS 8

typedef struct VDATA {
    float *f;                       /* frames x verts x 3 */
    int nFrames, nVerts, refs;
    float fps;
    int nClips;                     /* 0: one loop over all frames */
    int clip[VANIM_CLIPS][2];       /* first frame, frame count */
} VDATA;

typedef struct VANIM {
    struct VANIM *next;
    R3DOBJ *o;
    VDATA *d;
    int plays;                      /* 0: the template (the prototype's object) */
    int clip;                       /* the clip it plays (a model with clips) */
    float t;                        /* its clock in the clip */
    int once;                       /* the clip plays once and holds its last frame (vanimInstClipOnce) */
} VANIM;

static VANIM *s_list;
static float s_time;

static VANIM *find(const R3DOBJ *o)
{
    VANIM *a;
    for (a = s_list; a; a = a->next)
        if (a->o == o)
            return a;
    return NULL;
}

static void add(R3DOBJ *o, VDATA *d, int plays)
{
    VANIM *a = (VANIM *)memCalloc(1, sizeof(*a));
    if (!a)
        return;
    a->o = o, a->d = d, a->plays = plays;
    d->refs++;
    a->next = s_list;
    s_list = a;
}

void vanimAttach(R3DOBJ *o, const float *frames, int nFrames, float fps, const unsigned *clips, int nClips)
{
    VDATA *d;
    size_t n;
    int i;
    if (!o || !frames || nFrames < 2 || o->nVerts < 1 || fps <= 0.0f)
        return;
    vanimDrop(o);
    if (!(d = (VDATA *)memCalloc(1, sizeof(*d))))
        return;
    n = (size_t)nFrames * (size_t)o->nVerts * 3;
    if (!(d->f = (float *)memCalloc(n + 1, sizeof(float)))) {
        memFree(d);
        return;
    }
    memcpy(d->f, frames, n * sizeof(float));
    d->nFrames = nFrames, d->nVerts = o->nVerts, d->fps = fps;
    for (i = 0; clips && i < nClips && i < VANIM_CLIPS; i++) {
        unsigned a = clips[i * 2], c = clips[i * 2 + 1];
        if (c < 1 || a >= (unsigned)nFrames || c > (unsigned)nFrames - a)
            break;
        d->clip[i][0] = (int)a, d->clip[i][1] = (int)c;
        d->nClips = i + 1;
    }
    add(o, d, 0);
}

void vanimClone(const R3DOBJ *src, R3DOBJ *o)
{
    VANIM *a;
    if (!s_list || !(a = find(src)) || !o || o->nVerts != a->d->nVerts || !o->verts || o->verts == src->verts)
        return;
    add(o, a->d, 1);
}

void vanimDrop(R3DOBJ *o)
{
    VANIM **pp = &s_list, *a;
    for (; (a = *pp) != NULL; pp = &a->next)
        if (a->o == o) {
            *pp = a->next;
            if (--a->d->refs <= 0) {
                memFree(a->d->f);
                memFree(a->d);
            }
            memFree(a);
            return;
        }
}

/* once: 0 a loop; 1 played once from its start, then its last frame held; 2 its last frame held at once.
 * *len (when given): the clip's length in seconds, of the first object that has it */
static void pickClip(R3DOBJ *first, int clip, int once, float *len)     /* (the siblings are a ring: r3dobj.c) */
{
    R3DOBJ *o = first;
    do {
        VANIM *a = find(o);
        if (a && a->plays && a->d->nClips && clip >= 0 && clip < a->d->nClips) {
            if (len && *len <= 0.0f)
                *len = (float)(a->d->clip[clip][1] - 1) / a->d->fps;
            if (clip != a->clip || (once != 0) != (a->once != 0) || once == 2) {
                a->clip = clip, a->once = once != 0;
                a->t = once == 2 ? (float)a->d->clip[clip][1] / a->d->fps : 0.0f;
            }
        }
        if (o->child)
            pickClip(o->child, clip, once, len);
        o = o->next;
    } while (o && o != first);
}

void vanimInstClip(R3DINST *inst, int clip)
{
    if (s_list && inst && inst->root)
        pickClip(inst->root, clip, 0, NULL);
}

/* the clip played once (atEnd: its last frame at once), then held (periscope.c); returns its length in seconds,
 * 0 when the instance has no such clip */
float vanimInstClipOnce(R3DINST *inst, int clip, int atEnd)
{
    float len = 0.0f;
    if (s_list && inst && inst->root)
        pickClip(inst->root, clip, atEnd ? 2 : 1, &len);
    return len;
}

void vanimFrame(float dt)
{
    VANIM *a;
    if (!s_list)
        return;
    if (dt > 0.1f)
        dt = 0.1f;
    s_time += dt;
    if (s_time > 36000.0f)
        s_time -= 36000.0f;
    if (netSyncOn()) {              /* (the added sync: every machine's loops - an oil pump, a windmill, the digger -
                                     * at the same frame: the shared race clock once it runs) */
        float rc = raceClock();
        if (rc > 0.5f && rc < 36000.0f)
            s_time = rc;
    }
    for (a = s_list; a; a = a->next) {
        const VDATA *d = a->d;
        R3DOBJ *o = a->o;
        float pos, k;
        const float *f0, *f1;
        int i0, i1, i, n, first = 0, count = d->nFrames;
        double clock = s_time;
        if (!a->plays || !o->verts || o->nVerts != d->nVerts || (o->flags & R3DF_HIDDEN))
            continue;
        if (d->nClips) {            /* a model with clips: this copy's clip on its own clock */
            first = d->clip[a->clip][0], count = d->clip[a->clip][1];
            a->t += dt;
            if (a->t > 36000.0f)
                a->t -= a->once ? 0.0f : 36000.0f;
            clock = a->t;
        }
        pos = (float)fmod(clock * d->fps, (double)count);
        if (a->once && d->nClips && clock * d->fps >= (double)(count - 1))
            pos = (float)(count - 1);       /* (played once: the last frame stays) */
        i0 = (int)pos;
        if (i0 >= count)
            i0 = count - 1;
        i1 = (i0 + 1) % count;
        k = pos - (float)i0;
        f0 = d->f + (size_t)(first + i0) * d->nVerts * 3;
        f1 = d->f + (size_t)(first + i1) * d->nVerts * 3;
        n = d->nVerts * 3;
        for (i = 0; i < n; i++)
            ((float *)o->verts)[i] = f0[i] + (f1[i] - f0[i]) * k;
        rendObjMark(o, 4);
    }
}
