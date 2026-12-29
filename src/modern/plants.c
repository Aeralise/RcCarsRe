/* Modern (not in the original game): swaying, trampled plants of a converted level.
 *
 * The PC game has no grass class; the PS2 game (Smash Cars) has one (herb::SYS_HERB_CLASS): camera-facing quads
 * that sway with the time and bend away under the cars. A converted level (research\ps2\ps2level2sb.py) writes
 * every plant as two crossed quads of an ordinary blended mesh and adds two of the rebuild's own mesh chunks
 * (mod.c): 0x74f1 the plants {foot x, y, z, height, trample radius, largest bend, sway, phase} and 0x74f2 the
 * plant and the weight (the part of the height) of every vertex. This module moves those vertices:
 *  - sway: the top leans by sway x sin(2 pi (t / PERIOD + phase)) along a fixed wind direction;
 *  - trample: a car within the plant's radius (x 1 .. 2.5 for a speed of 5 .. 15 m/s, the PS2 common data's
 *    values, herb _RecalculateDynamicTypeData 0x252bf0) and within 1 m of its height bends the plant away from the
 *    car, up to its largest bend; the plant rises again slowly.
 * From the PS2 data: the radius, the largest bend (typeData__4herb + 0x30 / + 0x28) and the speed scale.
 * Interim (the PS2's own motion is VU0 microcode, not traced): the period, the wind direction, the sway angle the
 * converter writes, the rates of bending down and rising. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "r3dobj.h"
#include "rend.h"
#include "plants.h"

#define PERIOD 2.6f
#define RATE_DOWN 14.0f
#define RATE_UP 0.6f
#define MAXCARS 16

typedef struct {
    float foot[3], h, radius, maxBend, sway, phase;
    float bend[2];                  /* the trample: the lean along x and z (radians) */
} PLANT;

typedef struct PLANTSET {
    struct PLANTSET *next;
    R3DOBJ *o;
    int nPlants, nVerts;
    PLANT *p;
    float (*rest)[3];
    int *plant;
    float *weight;
    float box[4];                   /* x and z bounds of the feet */
} PLANTSET;

/* the bushes' drag spots of a mesh (chunk 0x74f4): {x, lowest y, z, radius, highest y, k} each */
typedef struct SPOTSET {
    struct SPOTSET *next;
    R3DOBJ *o;
    int n;
    float (*s)[6];
} SPOTSET;

static PLANTSET *s_sets;
static SPOTSET *s_spots;
static float s_time;
static float s_car[MAXCARS][4];     /* x, y, z, speed */
static int s_nCars;

void plantsDrop(R3DOBJ *o)
{
    PLANTSET **pp = &s_sets, *s;
    SPOTSET **sp, *b;
    for (sp = &s_spots; (b = *sp) != NULL; sp = &b->next)
        if (b->o == o) {
            *sp = b->next;
            memFree(b->s);
            memFree(b);
            break;
        }
    if (!s_sets)
        return;
    for (; (s = *pp) != NULL; pp = &s->next)
        if (s->o == o) {
            *pp = s->next;
            memFree(s->p);
            memFree(s->rest);
            memFree(s->plant);
            memFree(s->weight);
            memFree(s);
            return;
        }
}

int plantsIs(const R3DOBJ *o)
{
    const PLANTSET *s;
    for (s = s_sets; s; s = s->next)
        if (s->o == o)
            return 1;
    return 0;
}

void plantsAttach(R3DOBJ *o, const float *plants, int nPlants, const float *map, int nVerts)
{
    PLANTSET *s;
    int i;
    if (!o || !o->verts || nPlants < 1 || nVerts != o->nVerts)
        return;
    plantsDrop(o);
    if (!(s = (PLANTSET *)memCalloc(1, sizeof(*s))))
        return;
    s->p = (PLANT *)memCalloc((size_t)nPlants, sizeof(PLANT));
    s->rest = (float (*)[3])memCalloc((size_t)nVerts + 1, 12);
    s->plant = (int *)memCalloc((size_t)nVerts + 1, sizeof(int));
    s->weight = (float *)memCalloc((size_t)nVerts + 1, sizeof(float));
    if (!s->p || !s->rest || !s->plant || !s->weight) {
        memFree(s->p), memFree(s->rest), memFree(s->plant), memFree(s->weight), memFree(s);
        return;
    }
    s->o = o, s->nPlants = nPlants, s->nVerts = nVerts;
    s->box[0] = s->box[1] = 1e30f, s->box[2] = s->box[3] = -1e30f;
    for (i = 0; i < nPlants; i++) {
        PLANT *p = &s->p[i];
        memcpy(p, plants + i * 8, 8 * sizeof(float));
        if (p->foot[0] < s->box[0]) s->box[0] = p->foot[0];
        if (p->foot[2] < s->box[1]) s->box[1] = p->foot[2];
        if (p->foot[0] > s->box[2]) s->box[2] = p->foot[0];
        if (p->foot[2] > s->box[3]) s->box[3] = p->foot[2];
    }
    memcpy(s->rest, o->verts, (size_t)nVerts * 12);
    for (i = 0; i < nVerts; i++) {
        int k = (int)map[i * 2];
        s->plant[i] = k >= 0 && k < nPlants ? k : -1;
        s->weight[i] = map[i * 2 + 1];
    }
    s->next = s_sets;
    s_sets = s;
}

void plantsAttachSpots(R3DOBJ *o, const float *spots, int n)
{
    SPOTSET *b;
    if (!o || n < 1)
        return;
    if (!(b = (SPOTSET *)memCalloc(1, sizeof(*b))))
        return;
    if (!(b->s = (float (*)[6])memCalloc((size_t)n, 6 * sizeof(float)))) {
        memFree(b);
        return;
    }
    memcpy(b->s, spots, (size_t)n * 6 * sizeof(float));
    b->o = o, b->n = n;
    b->next = s_spots;
    s_spots = b;
    logLevel(5, "plants: %d bush drag spots\n", n);
}

/* The drag of the PS2's grass on a car (Smash Cars, the tyre forces of its two plant classes; both are
 * -k |v|^2 against the direction of the velocity, the form of the PC's deep sand, carphys.c deepSand):
 *  - the grass (herb::SYS_HERB_CLASS::GetForceTire_HERB 0x258670): one force at the centre of mass with k = the
 *    herb common data's + 0x230 (0.09 on every PS2 level) while the car is in the grass;
 *  - the bushes and tussocks (grass::SYS_GRASS::GetForceTire_GRASS 0x208350): a force for every bush the car
 *    touches, k = 0.2 x the Grass record's + 0xd0 (1.0 on every level; the converter writes it to the spot).
 * Interim (the PS2 decides "in the grass" / "touches" in VU0 code not traced): in the grass = the centre within a
 * plant's trample radius and 1 m of its foot's height; a bush is touched with the centre within its radius and
 * 0.5 m of its height range; the bush's force acts at the centre of mass (the PS2: at the touched point).
 * Returns the number of forces written (at most max). */
#define HERB_K 0.09f
int plantsDrag(const float *pos, const float *vel, int max, float (*pts)[3], float (*f)[3])
{
    const PLANTSET *s;
    const SPOTSET *b;
    float v2 = vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2], k = 0.0f, d, sc;
    int i, n = 0, herb = 0;
    if ((!s_sets && !s_spots) || max < 1 || v2 < 1e-6f)
        return 0;
    for (s = s_sets; s && !herb; s = s->next) {
        if (pos[0] < s->box[0] - 1.0f || pos[0] > s->box[2] + 1.0f || pos[2] < s->box[1] - 1.0f ||
            pos[2] > s->box[3] + 1.0f)
            continue;
        for (i = 0; i < s->nPlants; i++) {
            const PLANT *p = &s->p[i];
            float dx = p->foot[0] - pos[0], dz = p->foot[2] - pos[2];
            if (dx * dx + dz * dz < p->radius * p->radius && fabsf(pos[1] - p->foot[1]) <= 1.0f) {
                herb = 1;
                break;
            }
        }
    }
    if (herb)
        k += HERB_K;
    for (b = s_spots; b; b = b->next)
        for (i = 0; i < b->n; i++) {
            const float *q = b->s[i];
            float dx = q[0] - pos[0], dz = q[2] - pos[2];
            if (dx * dx + dz * dz < q[3] * q[3] && pos[1] >= q[1] - 0.5f && pos[1] <= q[4] + 0.5f)
                k += q[5];
        }
    if (k <= 0.0f)
        return 0;
    d = sqrtf(v2);
    sc = -k * v2 / d;
    memcpy(pts[n], pos, 12);
    f[n][0] = vel[0] * sc, f[n][1] = vel[1] * sc, f[n][2] = vel[2] * sc;
    return ++n;
}

void plantsCar(const float *pos, const float *vel)
{
    if (s_nCars < MAXCARS) {
        float *c = s_car[s_nCars++];
        c[0] = pos[0], c[1] = pos[1], c[2] = pos[2];
        c[3] = (float)sqrt(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
    }
}

void plantsFrame(float dt)
{
    static const float wind[2] = {0.94f, 0.34f};
    PLANTSET *s;
    int i, c;
    if (!s_sets) {
        s_nCars = 0;
        return;
    }
    if (dt > 0.1f)
        dt = 0.1f;
    s_time += dt;
    for (s = s_sets; s; s = s->next) {
        R3DOBJ *o = s->o;
        if (!o->verts || o->nVerts != s->nVerts)
            continue;
        for (i = 0; i < s->nPlants; i++) {
            PLANT *p = &s->p[i];
            float tx = 0.0f, tz = 0.0f, k;
            for (c = 0; c < s_nCars; c++) {
                const float *car = s_car[c];
                float scale = car[3] <= 5.0f ? 1.0f : car[3] >= 15.0f ? 2.5f : 1.0f + 1.5f * (car[3] - 5.0f) / 10.0f;
                float r = p->radius * scale, dx, dz, d2, d, a;
                if (car[0] < s->box[0] - 2.5f || car[0] > s->box[2] + 2.5f || car[2] < s->box[1] - 2.5f ||
                    car[2] > s->box[3] + 2.5f)
                    continue;
                if (fabs(car[1] - p->foot[1]) > 1.0f)
                    continue;
                dx = p->foot[0] - car[0], dz = p->foot[2] - car[2];
                d2 = dx * dx + dz * dz;
                if (d2 >= r * r)
                    continue;
                d = (float)sqrt(d2);
                a = p->maxBend * (1.0f - d / r);
                if (d < 1e-4f)
                    dx = 1.0f, dz = 0.0f, d = 1.0f;
                if (a * a > tx * tx + tz * tz)
                    tx = a * dx / d, tz = a * dz / d;
            }
            /* down fast towards a larger lean, up slowly */
            k = (tx * tx + tz * tz > p->bend[0] * p->bend[0] + p->bend[1] * p->bend[1] ? RATE_DOWN : RATE_UP) * dt;
            if (k > 1.0f)
                k = 1.0f;
            p->bend[0] += (tx - p->bend[0]) * k;
            p->bend[1] += (tz - p->bend[1]) * k;
        }
        for (i = 0; i < s->nVerts; i++) {
            const PLANT *p;
            float lx, lz, a, w, hor, len;
            if (s->plant[i] < 0 || s->weight[i] <= 0.0f)
                continue;
            p = &s->p[s->plant[i]];
            w = s->weight[i];
            a = p->sway * (float)sin(6.2831853f * (s_time / PERIOD + p->phase));
            lx = p->bend[0] + a * wind[0];
            lz = p->bend[1] + a * wind[1];
            a = (float)sqrt(lx * lx + lz * lz);
            if (a < 1e-5f) {
                memcpy(o->verts[i], s->rest[i], 12);
                continue;
            }
            len = p->h * w;
            hor = (float)sin(a) * len / a;
            o->verts[i][0] = s->rest[i][0] + lx * hor;
            o->verts[i][2] = s->rest[i][2] + lz * hor;
            o->verts[i][1] = s->rest[i][1] - (1.0f - (float)cos(a)) * len;
        }
        rendObjMark(o, 4);
    }
    s_nCars = 0;
}
