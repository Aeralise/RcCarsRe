/* The light map tint of the dynamic objects (research\graphics\shadows.md section 6; lmtint.h): the records of the
 * level objects (0x532e60 / 0x532ec0 / 0x532ef0: Stone 0x50c920 / 0x50cc70, People 0x510330 / 0x510570) and the
 * cars' value (0x532510 / 0x532160, from the car's message 0x27b: 0x531b90). The arithmetic is in
 * src\render\lmtintmath.c, the light map pixel under a contact in rend.c (0x4572c0).
 * Interim:
 *  - `Video/VIDEO_CharLight`, `VIDEO_Light` and `VIDEO_EnvMap` are set by 0x4acec0 from `Video/RenderQual` (2 /
 *    >= 1 / >= 1; menuoptvideo.c gmrVideoQuality, run at the start); should one still be missing it is taken from
 *    RenderQual here (the original's default 2 without it). In the original a missing VIDEO_CharLight counts as on, a missing VIDEO_Light / VIDEO_EnvMap as
 *    off;
 *  - the cars' wheel query 0x501990 (-> 0x501a60 -> 0x501730) is made as src\game\carsnd.c makes it: the wheel's
 *    sphere of 0x4efb50 grown by the margin (0 -> 0.006) against the environment; the per-frame cache of the
 *    wheel records (car data + 0x12c / + 0x144) is not rebuilt;
 *  - the Road car (0x516dd0 / 0x5170c0, roadcar.c) and the guard (0x51a940, guard.c) use the same record.
 * Rebuild's guards: a light map texture without a picture in memory, and a pixel outside the picture, count as
 * "no light map" (rend.c). */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "geom.h"
#include "settings.h"
#include "splfile.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collide.h"
#include "carphys.h"
#include "gmview.h"
#include "rend.h"
#include "modern.h"
#include "lmtint.h"

static float s_carSpeed;            /* 0x165cbd0 car_lmshd / alphavel / 100: per second */
static float s_carThreshold;        /* 0x165cbcc car_lmshd / deltaalpha / 100 */
static float s_carMaxDist;          /* 0x165cbd4 car_lmshd / maxdist */
static SPLENTRY *s_carCurve;        /* 0x165cbd8 `light_car` */

static const float s_down[3] = {0.0f, -1.0f, 0.0f};    /* 0x55e9d0 */
static int s_logged;

/* a Video option that 0x4acec0 derives from Video/RenderQual (see the file's comment) */
static int videoOption(const char *name, int minQual)
{
    int v = 0, q;
    if (cfgGetInt("Video", name, &v))
        return v != 0;
    return cfgGetInt("Video", "RenderQual", &q) ? q >= minQual : 1;
}

/* (modern, not in the original: 2026-12-10, the user: the props of the PS2 tracks are too bright) a converted
 * level's face has no light map; its light is baked into its vertex colours (objVertexLit, 0xff = 1.0, as the light
 * map's pixel). The brightness under p: the face's corners' mean of r, g, b weighted by p's barycentric place in x / z
 * (the environment's meshes are in world coordinates). 0: not such a face. */
static int vertexLightAt(const R3DOBJ *o, int face, const float *p, float *out)
{
    const R3DFACE *f;
    float l[3], w[3], d;
    int k;
    if (!o || !o->vcolor || !o->verts || !o->faces || face < 0 || face >= o->nFaces || !objVertexLit(o))
        return 0;
    f = &o->faces[face];
    if (f->n < 3)
        return 0;
    for (k = 0; k < 3; k++) {
        unsigned c = (unsigned)o->vcolor[f->idx[k]];
        l[k] = (float)((c >> 16 & 0xff) + (c >> 8 & 0xff) + (c & 0xff)) / (3.0f * 255.0f);
    }
    {
        const float *a = o->verts[f->idx[0]], *b = o->verts[f->idx[1]], *c = o->verts[f->idx[2]];
        d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
        if (fabsf(d) < 1e-8f) {
            w[0] = w[1] = w[2] = 1.0f / 3.0f;
        } else {
            w[0] = ((b[2] - c[2]) * (p[0] - c[0]) + (c[0] - b[0]) * (p[2] - c[2])) / d;
            w[1] = ((c[2] - a[2]) * (p[0] - c[0]) + (a[0] - c[0]) * (p[2] - c[2])) / d;
            for (k = 0; k < 2; k++)
                w[k] = w[k] < 0.0f ? 0.0f : w[k] > 1.0f ? 1.0f : w[k];
            w[2] = 1.0f - w[0] - w[1];
            if (w[2] < 0.0f)
                w[2] = 0.0f;
        }
    }
    d = w[0] + w[1] + w[2];
    *out = (l[0] * w[0] + l[1] * w[1] + l[2] * w[2]) / (d > 0.0f ? d : 1.0f);
    return 1;
}

/* @ 0x532e60 */
void lmTintInit(LMTINT *t, int mode)
{
    memset(t, 0, sizeof(*t));
    t->cur = 1.0f;
    t->target = 1.0f;
    t->timer = 0.0f;
    t->speed = 1.0f;
    t->threshold = 0.1f;
    t->period = -1.0f;
    t->curve = splFind("light_feat");
    t->mode = mode >= 0 && mode < 3 ? mode : 0;
}

/* @ 0x532ec0 */
void lmTintSet(LMTINT *t, float speed, float threshold, float period, SPLENTRY *curve)
{
    t->threshold = threshold;
    t->period = period;
    t->speed = speed;
    if (curve)
        t->curve = curve;
}

/* @ 0x532ef0  when the record's timer has run out (dt <= 0: always): a contact under the instance (mode 1: the
 * nearest face within 2 of the point 0.1 above it, 0x454970; mode 2: a ray 2 down from there, 0x455890; mode 0:
 * the caller's, none: nothing is done), on a level face (hit flag 4); the light map under it (1.0 without one)
 * through the curve is the new target. Then every call: the current value towards the target, and the tree's
 * colour = that grey with alpha 0xff (0x451390), the root marked 0x20 (0x457190). */
void lmTintUpdate(LMTINT *t, R3DINST *inst, const COLLHIT *contact, float dt)
{
    COLLHIT own;
    unsigned g;
    int look = 1;
    if (!g_modern.lmTint)           /* (not in the original: RcCarsRe.ini LmTint=0 leaves the tint out) */
        return;
    if (!videoOption("VIDEO_CharLight", 2))
        return;
    if (!t || !inst)
        return;
    if (!(dt > 0.0f)) {
        t->timer = 0.0f;
    } else {
        t->timer = t->timer - dt;
        if (t->timer > 0.0f)
            look = 0;
        else
            t->timer = t->period;
    }
    if (look) {
        float lm;
        if (t->mode == 0) {
            if (!contact)
                return;
        } else {
            float p[3];
            int ok;
            mtxGetPos(inst->matrix, p);
            p[1] = p[1] + 0.1f;
            if (t->mode == 2)
                ok = collRay(g_scene, p, s_down, 2.0f, COLLQ_NO_INST, &own);
            else
                ok = collSphere(g_scene, p, 2.0f, COLLQ_NO_INST, 0.0f, 0.0f, 1, &own);
            if (!ok) {
                logLevel(5, "can't execute collision for dynamic lightning %s\n", inst->name);
                return;
            }
            contact = &own;
        }
        if (!(contact->flags & 4))
            return;
        if (!contact->obj)          /* 0x455730 */
            return;
        if (!rendObjLightmapAt(contact->obj, contact->face, contact->point, &lm) &&
            !(g_modern.lmTintVertex && vertexLightAt(contact->obj, contact->face, contact->point, &lm)))
            lm = 1.0f;
        lmTintTarget(t, lm, t->curve ? t->curve->spline : NULL);
        if (s_logged < 16) {        /* (rebuild only: the first looks in the log) */
            s_logged++;
            logLevel(5, "LMTINT: %s: light map %.3f -> target %.3f (mode %i)\n", inst->name, lm, t->target, t->mode);
        }
    }
    g = lmTintEase(t, dt);
    objSetColor(inst->root, 0xff000000u | g << 16 | g << 8 | g);
    rendObjMark(inst->root, 0x20);
}

/* @ 0x532580 (without its reload part)  a slider of group 3 divided by div; 0 when it is missing */
static float sliderDiv(const char *section, const char *key, float div)
{
    int v = 0;
    if (!setGetInt(section, key, &v))
        return 0.0f;
    return (float)((double)(unsigned)v / (double)div);
}

/* @ 0x532510  Settings\car_lmshd.ini: alphavel 127 -> 1.27 per second, deltaalpha 5 -> 0.05, maxdist 25 */
void carLmLoadSettings(void)
{
    s_carSpeed = sliderDiv("car_lmshd", "alphavel", 100.0f);
    s_carThreshold = sliderDiv("car_lmshd", "deltaalpha", 100.0f);
    s_carMaxDist = sliderDiv("car_lmshd", "maxdist", 1.0f);
    s_carCurve = splFind("light_car");
    logLevel(5, "carlm: speed %.2f / s, threshold %.2f, within %.0f of a view, curve light_car %s (car_lmshd)\n",
             s_carSpeed, s_carThreshold, s_carMaxDist, s_carCurve && s_carCurve->spline ? "found" : "missing");
}

/* @ 0x532160  the car's light value (car data + 0xe824; + 0xe820: it is valid). With VIDEO_Light or VIDEO_EnvMap
 * and a view's camera within maxdist of the car: the mean light map value under the first four wheels (0x501990,
 * 0x455730, 0x4572c0); when no wheel has one, for a player's active car only, the nearest face within 1.5 of the
 * point 0.01 above the car; through the curve `light_car` (x 255 in, / 255 out, not clamped). The first value is
 * taken at once, later ones are approached at alphavel per second when they differ by more than deltaalpha.
 * Otherwise the value is 1.0 and not valid. */
void carLmUpdate(R3DINST *car, const CARPHYS *phys, int player, int *state, float *value, float dt)
{
    float sph[15][4], p[3], c[3], sum = 0.0f, lm;
    COLLHIT h;
    int i, k, n = 0, first;
    if (g_modern.lmTint && (videoOption("VIDEO_Light", 1) || videoOption("VIDEO_EnvMap", 1))) {
        for (i = 0; i < viewCount(); i++) {
            R3D_CAMERA *cam = viewGet(i);
            double dx, dy, dz;
            if (!cam)               /* (the rebuild's guard) */
                continue;
            mtxGetPos(cam->world, c);
            mtxGetPos(car->matrix, p);
            dx = (double)c[0] - p[0], dy = (double)c[1] - p[1], dz = (double)c[2] - p[2];
            if (!(sqrt((dx * dx + dy * dy) + dz * dz) < (double)s_carMaxDist))
                continue;
            first = *state == 0;
            if (first) {
                *value = 1.0f;
                *state = 1;
            }
            if (phys && phys->inst) {
                int ns = carPhysSpheres(phys, sph);
                for (k = 0; k < 4 && k < phys->nWheels && k < ns; k++)
                    if (collSphere(g_scene, sph[k], sph[k][3] + 0.006f, COLLQ_NO_INST, 0.0f, 0.0f, 1, &h) > 0 &&
                        h.obj && rendObjLightmapAt(h.obj, h.face, h.point, &lm)) {
                        sum = lm + sum;
                        n++;
                    }
            }
            if (!n) {
                if (!player)
                    return;
                mtxGetPos(car->matrix, p);
                p[1] = p[1] + 0.01f;
                if (!collSphere(g_scene, p, 1.5f, COLLQ_NO_INST, 0.0f, 0.0f, 1, &h))
                    return;
                if (!h.obj)
                    return;
                if (!rendObjLightmapAt(h.obj, h.face, h.point, &sum))
                    return;
            } else {
                sum = (float)((double)sum / (double)n);
            }
            if (s_carCurve && s_carCurve->spline)   /* (the original does not test the entry's spline) */
                sum = carLmCurve(sum, s_carCurve->spline);
            if (first) {
                *value = sum;
                logLevel(5, "CARLM: %s: first light map value %.3f (%i wheel(s))\n", car->name, sum, n);
                return;
            }
            carLmEase(value, sum, s_carThreshold, s_carSpeed, dt);
            return;
        }
    }
    *value = 1.0f;
    *state = 0;
}
