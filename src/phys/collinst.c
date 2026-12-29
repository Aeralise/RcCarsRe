/* The ray query's instance pass (RCCARS.exe 0x455950, with 0x452a40 the instances along the segment and 0x44a760
 * the ray against one of their volumes; 0x455480 / 0x44a910 the hit's normal), read from the decompiles.
 * In the original every caller of the ray query 0x455890 (and of 0x4557e0 / 0x456260 above it) passes query flag 4,
 * so this pass is never reached: the shots, the cameras and the ground rays all ignore the instances. The rebuild
 * uses it only for the guards' and the Btr's shots with the modern switch [Fixes] ShotsHitObjects=1 (src\game\
 * burst.c). Interim: the instances' volumes are the prototypes' default one (src\r3d\scene.c: a box around the
 * tree; the constraints' volumes are not converted), so only type 1 (0x4112e0) and type 4 (0x408f50) are tested;
 * types 2 (0x412700), 3 and 5 (0x44eae0) find nothing. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "r3dscene.h"
#include "collide.h"
#include "collmath.h"

#define GATHER_MAX 0x96

typedef struct INSTVOL {            /* 0x452a40's output: {instance, volume index} */
    R3DINST *inst;
    int vol;
} INSTVOL;

/* @ 0x44a910's normals of a box's sides (0x55ea58), by rayBox's side */
static const float s_boxNormal[6][3] = {{0.0f, 0.0f, -1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f},
                                        {-1.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};

/* @ 0x452a40  the instances' volumes whose bounding sphere (grown by r) the segment a -> b reaches (a point
 * segment: the sphere holds a), at most max; instances with flags 0x71 or a hidden tree and hidden volume objects
 * are left out. The instances' world volumes are brought up to date first (0x448d50(inst, 0x80)). */
static int gather(R3DSCENE *s, const float *a, const float *b, float r, INSTVOL *out, int max, unsigned flags)
{
    float d[3], len = 0.0f, dist;
    int point, n = 0, k;
    R3DINST *i;
    d[0] = b[0] - a[0];
    d[1] = b[1] - a[1];
    d[2] = b[2] - a[2];
    point = !(1e-06f <= fabsf(d[0]) || 1e-06f <= fabsf(d[1]) || 1e-06f <= fabsf(d[2]));
    if (!point)
        len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (i = s->list; i; i = i->older) {                /* 0x452520 */
        /* (flag 0x40, "no constraints": the rebuild sets it on every prototype since the constraints are not
         * converted; a model that has them - hasConstr - is taken as the original's prototype without 0x40) */
        if ((i->flags & 0x31) || (i->root && (i->root->flags & 1)))
            continue;
        if (!(flags & COLLQ_MODERN_ALL)) {
            if ((i->flags & 0x40) && !(i->proto && i->proto->hasConstr))
                continue;
            instUpdate(i, 0x80);
        } else
            instVolsUpdate(i);          /* (modern: every instance, its volumes moved to its place now) */
        for (k = 0; k < i->nVol; k++) {
            R3DVOL *v = &i->vol[k];
            int hit;
            if (v->obj && (v->obj->flags & 1))
                continue;
            if (point) {
                float x = a[0] - v->centre[0], y = a[1] - v->centre[1], z = a[2] - v->centre[2], rr = v->size + r;
                hit = x * x + y * y + z * z < rr * rr;
            } else {
                int res = raySphere(a, d, v->centre, v->size + r, NULL, &dist);     /* 0x408f50 (d not unit:
                                                                                     * as the original) */
                hit = res == 2 || (res == 1 && dist < len);
            }
            if (!hit)
                continue;
            if (n >= max)
                return n;
            out[n].inst = i;
            out[n].vol = k;
            n++;
        }
    }
    return n;
}

/* @ 0x44a760  the ray o + t dir (t up to len) against the instance's volume: 0 none, 1 entering (point, dist,
 * side), 2 o is inside; the bounding sphere first (0x44a8c0) */
static int rayVolume(const float *o, const float *dir, R3DINST *inst, int k, float len, float *point, float *dist,
                     int *side)
{
    R3DVOL *v;
    instUpdate(inst, (inst->flags & 0x40000) ? 0x22 : 0x20);
    v = &inst->vol[k];
    (void)v;
    if (volOutside(o, len, v->centre, v->size))
        return 0;
    switch (v->type) {
    case 1:
        return rayBox(o, dir, v->box, len, point, dist, side);
    case 4:
        *side = -1;
        return raySphere(o, dir, v->box, v->box[3], point, dist);
    }
    return 0;                           /* (interim: types 2, 3, 5) */
}

/* @ 0x455950  the nearest instance volume the ray o + t dir (t below len) enters (not one it starts in); the hit
 * record: instance, volume, side, point, dist. (Query flag 0x20 - leave out instances with flag 4 and volumes
 * whose object has flag 0x400000 - is kept.) */
int collRayInstances(R3DSCENE *s, const float *o, const float *dir, float len, unsigned flags, COLLHIT *hit)
{
    static INSTVOL list[GATHER_MAX];
    float b[3], best = len, p[3], d;
    int n, k, found = 0, side;
    b[0] = len * dir[0] + o[0];
    b[1] = len * dir[1] + o[1];
    b[2] = len * dir[2] + o[2];
    n = gather(s, o, b, 0.0f, list, GATHER_MAX, flags);
    if (getenv("RCCARSRE_SHOTDEBUG")) {     /* (rebuild only, a test aid: what the pass sees) */
        R3DINST *i;
        int cnt = 0;
        for (i = s->list; i; i = i->older)
            cnt++;
        logMsg("SHOTDEBUG: %d instances, %d gathered along %.2f %.2f %.2f -> %.2f %.2f %.2f", cnt, n, o[0], o[1], o[2],
               b[0], b[1], b[2]);
        {
            static int dumped;
            if (!dumped++)
                for (i = s->list; i; i = i->older)
                    logMsg("SHOTDEBUG:   inst %s constr %d flags %x root %p rootflags %x nVol %d type %d centre %.2f %.2f %.2f r %.2f",
                           i->name, i->proto ? (int)i->proto->hasConstr : -1, i->flags, (void *)i->root, i->root ? i->root->flags : 0, i->nVol,
                           i->nVol ? i->vol->type : -1, i->nVol ? i->vol->centre[0] : 0.0f,
                           i->nVol ? i->vol->centre[1] : 0.0f, i->nVol ? i->vol->centre[2] : 0.0f,
                           i->nVol ? i->vol->size : 0.0f);
        }
        for (k = 0; k < n && k < 6; k++) {
            R3DVOL *v = &list[k].inst->vol[list[k].vol];
            logMsg("SHOTDEBUG:   %s vol %d type %d centre %.2f %.2f %.2f r %.2f box %.2f %.2f %.2f .. %.2f %.2f %.2f",
                   list[k].inst->name, list[k].vol, v->type, v->centre[0], v->centre[1], v->centre[2], v->size,
                   v->box[0], v->box[1], v->box[2], v->box[3], v->box[4], v->box[5]);
        }
    }
    for (k = 0; k < n; k++) {
        R3DINST *i = list[k].inst;
        int r;
        if ((flags & 0x20) && ((i->flags & 4) || (i->vol[list[k].vol].obj &&
                                                  (i->vol[list[k].vol].obj->flags & 0x400000))))
            continue;
        r = rayVolume(o, dir, i, list[k].vol, best, p, &d, &side);
        if (!r || r == 2 || !(d < best))
            continue;
        if (hit) {
            hit->inst = i;
            hit->meshId = list[k].vol;
            hit->face = side;
            hit->dist = d;
            memcpy(hit->point, p, 12);
            hit->obj = NULL;
        }
        found = 1;
        best = d;
    }
    return found;
}

/* @ 0x455480 (its instance branch) -> 0x44a910  the normal of an instance hit: a box's side (0x55ea58), a sphere's
 * from its centre to the point; 0 when the record is not an instance's */
int collInstHitNormal(const COLLHIT *hit, float *n)
{
    R3DVOL *v;
    if (!hit || !hit->inst || hit->meshId < 0 || hit->meshId >= hit->inst->nVol)
        return 0;
    v = &hit->inst->vol[hit->meshId];
    if (v->type == 4) {
        float l;
        n[0] = hit->point[0] - v->box[0];
        n[1] = hit->point[1] - v->box[1];
        n[2] = hit->point[2] - v->box[2];
        l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (1e-06f <= l && 1e-06f <= fabsf(l - 1.0f)) {
            l = 1.0f / l;
            n[0] = l * n[0], n[1] = l * n[1], n[2] = l * n[2];
        }
        return 1;
    }
    if (v->type == 1 && hit->face >= 0 && hit->face < 6) {
        memcpy(n, s_boxNormal[hit->face], 12);
        return 1;
    }
    return 0;
}
