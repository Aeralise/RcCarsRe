/* Modern (not in the original game): a mod's own placing of a car's upgrade parts and antenna.
 *
 * The car parts editor (tools\rccars_carparts) saves what goes where in <mod>\carparts.json and as a Lua table,
 * scripts\lib\carparts.lua; the mod's script hands it over with rc.carPart (luamod.c). Coordinates are the car
 * model's own space (metres, x side, y up, z forward; row vectors as the game's: v' = v M):
 *   - an upgrade slot (engine = booster_<n>, booster = compressor_<n>; carsetup.c): its parts go to
 *     (v - pivot) scale rotate(x, y, z degrees) + pivot + move, the pivot being the slot node's own place;
 *   - the antenna (the ANTENNA / Antennaa mesh, antenna.c): moved by move.
 * Done on the slot node's local matrix after carSetup (each time it runs: the original local is kept, so a
 * second setup does not move it twice). Not done: a part taken from another slot or car (the editor's `from`).
 * (2026-12-04, the user: the exhaust smoke must follow the exhaust's end) an engine slot booster_<n> carries its
 * end node booster_<n>_end (where carSetupExhaust puts the smoke and the boost flame) by the same change when the
 * end is not under the slot node in the model's tree (then it follows by itself). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "rbody.h"
#include "carparts.h"

#define CP_MAX 64                   /* cars x slots */

typedef struct CPSLOT {
    char car[0x40];                 /* the car instance's name or its model root's (case ignored) */
    char node[0x20];                /* booster_<n>, compressor_<n>, ANTENNA */
    float move[3], rot[3], scale;
} CPSLOT;

typedef struct CPKEEP {
    R3DOBJ *o;
    float orig[16], applied[16];
} CPKEEP;

static CPSLOT s_slot[CP_MAX];
static int s_nSlot;
/* the nodes whose original local is kept: grows as needed (2026-12-04: a fixed 128 filled up with the garage's
 * previews and the races' cars, after which the last record was shared, a node lost its original and every new
 * setup - a paint or skin change - moved its part once more, the user's "the upgrades slide on the skins") */
static CPKEEP *s_keep;
static int s_nKeep, s_capKeep;

static void mul(const float *a, const float *b, float *out)     /* out = a b (row vectors) */
{
    float t[16];
    int i, j, k;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            float s = 0.0f;
            for (k = 0; k < 4; k++)
                s += a[i * 4 + k] * b[k * 4 + j];
            t[i * 4 + j] = s;
        }
    memcpy(out, t, sizeof(t));
}

static void ident(float *m)
{
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* the editor's rot(axis, deg) (carparts.py), for row vectors */
static void rotAxis(int axis, float deg, float *m)
{
    double r = deg * 3.14159265358979 / 180.0;
    float c = (float)cos(r), s = (float)sin(r);
    ident(m);
    if (axis == 0)
        m[5] = c, m[6] = s, m[9] = -s, m[10] = c;
    else if (axis == 1)
        m[0] = c, m[2] = -s, m[8] = s, m[10] = c;
    else
        m[0] = c, m[1] = s, m[4] = -s, m[5] = c;
}

static R3DOBJ *findNode(R3DOBJ *first, const char *name)        /* (the siblings are a ring: r3dobj.c) */
{
    R3DOBJ *o = first, *r;
    if (!o)
        return NULL;
    do {
        if (!_stricmp(o->name, name))
            return o;
        if (o->child && (r = findNode(o->child, name)) != NULL)
            return r;
        o = o->next;
    } while (o && o != first);
    return NULL;
}

/* the node's matrix in the model's space: its local and its parents' (row vectors: local parent ... top). Without the
 * root: its local is the instance's place and turn in the world (instUpdate copies inst->matrix there), so with it the
 * move went along the world's axes - in the menus, where the car turns, a part slid off to a side (the user 2026-12-29:
 * the Beatle's scoop) */
static void modelMatrix(const R3DOBJ *o, float *m)
{
    ident(m);
    for (; o && o->parent; o = o->parent)
        mul(m, o->local, m);
}

int carPartSet(const char *car, const char *node, const float move[3], const float rot[3], float scale)
{
    CPSLOT *s = NULL;
    int i;
    if (!car || !car[0] || !node || !node[0] || strlen(node) >= sizeof(s_slot[0].node) || !(scale > 0.0f))
        return 0;
    for (i = 0; i < s_nSlot && !s; i++)
        if (!_stricmp(s_slot[i].car, car) && !_stricmp(s_slot[i].node, node))
            s = &s_slot[i];
    if (!s) {
        if (s_nSlot >= CP_MAX)
            return 0;
        s = &s_slot[s_nSlot++];
        memset(s, 0, sizeof(*s));
        strncpy(s->car, car, sizeof(s->car) - 1);
        strcpy(s->node, node);
    }
    for (i = 0; i < 3; i++) {
        s->move[i] = move ? move[i] : 0.0f;
        s->rot[i] = rot ? rot[i] : 0.0f;
    }
    s->scale = scale;
    logLevel(5, "CARPARTS: %s %s: move %.3f %.3f %.3f, rotate %.1f %.1f %.1f, scale %.3f\n", car, node, s->move[0],
             s->move[1], s->move[2], s->rot[0], s->rot[1], s->rot[2], scale);
    return 1;
}

/* the node's original local (a node already placed starts from its kept original; a node at that address that
 * has another local is a new one); its keep record */
static CPKEEP *keepOf(R3DOBJ *o, float *base)
{
    CPKEEP *k = NULL;
    int i;
    for (i = 0; i < s_nKeep && !k; i++)
        if (s_keep[i].o == o)
            k = &s_keep[i];
    memcpy(base, k && !memcmp(o->local, k->applied, 16 * sizeof(float)) ? k->orig : o->local, 16 * sizeof(float));
    if (!k) {
        if (s_nKeep >= s_capKeep) {
            int cap = s_capKeep ? s_capKeep * 2 : 256;
            CPKEEP *n = (CPKEEP *)realloc(s_keep, (size_t)cap * sizeof(CPKEEP));
            if (!n)
                return NULL;
            s_keep = n;
            s_capKeep = cap;
            logLevel(5, "CARPARTS: room for %i kept nodes\n", cap);
        }
        k = &s_keep[s_nKeep++];
        k->o = o;
    }
    memcpy(k->orig, base, 16 * sizeof(float));
    return k;
}

static int under(const R3DOBJ *o, const R3DOBJ *top)
{
    for (; o; o = o->parent)
        if (o == top)
            return 1;
    return 0;
}

/* the slot's end node (booster_<n>_end): its model matrix M (from its original local) goes to M W^-1 W' */
static void carryEnd(R3DINST *inst, const R3DOBJ *slot, const char *name, const float *W, const float *W3)
{
    R3DOBJ *e = findNode(inst->root, name);
    CPKEEP *k;
    float base[16], P[16], Pi[16], Wi[16], M[16], L[16];
    static int logged;
    if (!e || under(e, slot)) {
        if (e && logged < 8)
            logged++, logLevel(5, "CARPARTS: %s %s is under %s: it follows\n", inst->root->name, name, slot->name);
        return;
    }
    if (logged < 8)
        logged++, logLevel(5, "CARPARTS: %s %s carried with %s\n", inst->root->name, name, slot->name);
    k = keepOf(e, base);
    if (!k)
        return;
    if (e->parent)
        modelMatrix(e->parent, P);
    else
        ident(P);
    if (!mtxInverse(P, Pi) || !mtxInverse(W, Wi))
        return;
    mul(base, P, M);
    mul(M, Wi, M);
    mul(M, W3, M);
    mul(M, Pi, L);
    memcpy(e->local, L, sizeof(L));
    memcpy(k->applied, L, sizeof(L));
}

static void place(R3DINST *inst, const CPSLOT *s)
{
    R3DOBJ *o = findNode(inst->root, s->node);
    CPKEEP *k;
    float W[16], P[16], Pi[16], A[16], R[16], L[16], base[16];
    int i;
    if (!o) {
        if (!_stricmp(s->node, "ANTENNA"))
            o = findNode(inst->root, "Antennaa");
        if (!o)
            return;
    }
    k = keepOf(o, base);
    if (!k)
        return;
    /* W: the node in the model's space with the original local; W' = {W's 3 x 3 A, W's place + move}; L' = W' P^-1 */
    if (o->parent)
        modelMatrix(o->parent, P);
    else
        ident(P);
    mul(base, P, W);
    ident(A);
    for (i = 0; i < 3; i++) {
        rotAxis(i, s->rot[i], R);
        mul(A, R, A);
    }
    for (i = 0; i < 12; i++)
        if (i % 4 != 3)
            A[i] *= s->scale;
    {
        float W3[16];
        memcpy(W3, W, sizeof(W3));
        W3[12] = W3[13] = W3[14] = 0.0f;
        mul(W3, A, W3);
        for (i = 0; i < 3; i++)
            W3[12 + i] = W[12 + i] + s->move[i];
        if (!mtxInverse(P, Pi))
            return;
        mul(W3, Pi, L);
        if (!_strnicmp(s->node, "booster_", 8) && strlen(s->node) < 16) {
            char end[0x20];
            sprintf(end, "%s_end", s->node);
            carryEnd(inst, o, end, W, W3);
        }
    }
    memcpy(o->local, L, sizeof(L));
    memcpy(k->applied, L, sizeof(L));
    instMark(inst, 4);
}

void carPartsApply(R3DINST *inst)
{
    int i;
    if (!s_nSlot || !inst || !inst->root)
        return;
    for (i = 0; i < s_nSlot; i++)
        if (!_stricmp(s_slot[i].car, inst->name) || !_stricmp(s_slot[i].car, inst->root->name))
            place(inst, &s_slot[i]);
}
