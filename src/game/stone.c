/* The Stone class ('STON' 0x50c5b0, registered by 0x4a37a0 with priority 0x33): the pushable props of the levels.
 * An object is a scene instance (gmCreateInstance 0x486ef0); its data (0x4f4 bytes, instance + 0xe8) holds a rigid
 * body (+0xf0, src\phys\rbody.c).
 *  - init 0x50c920 (GMP_INIT, and 0x27e with the start matrix put back): the type and the wind flag from the model's
 *    script (Geom / type, ExtForces / fWindBlow), 0x50d240: the per-type defaults and the script's
 *    shiftCenterMassOY, mass, coeffHookNorm, coeffFrict; the radius from the tree's box; the mass spread over a
 *    sphere / cylinder / cone of the box's size (0x50ce80); the body at the instance's matrix; then the settle
 *    0x50d010: a ray 20 down (0x455890) from 0.01 above each collision sphere (0x50ddc0) lifts the body so that
 *    every sphere rests on the ground under it (not on a slope steeper than 80 degrees: then nothing is moved);
 *    a stone standing upright (less than 10 degrees) starts asleep.
 *  - tick 0x50cc70 -> 0x50f300 (GMP_TIMER, once the classes' shared counter 0x14ee780 has reached 5 s): only when a
 *    view's camera is within 50 and looks towards it (0x50ed80); the rest timers and the sleep (0x50f110 /
 *    0x50f4c0); then up to 4 passes: momenta limited (0x50eee0), a time step that moves no sphere through a face
 *    (0x50eac0, midpoint integration 0x50dd10 of 0x50dbf0: gravity 10, a drag, the spin braked on the ground
 *    0x50d7e0), the level contacts of the spheres (0x50e4f0), the time of the contact bracketed (0x50e7e0) and the
 *    contacts answered (0x50e980: each closing contact through 0x475c80(contact, 0.05, coeffFrict, coeffHookNorm,
 *    dt), the response with friction of src\phys\rbfrict.c).
 *  - the shared counter 0x14ee780 has only two references in the exe (0x50c695 / 0x50c69b, the tick's add and
 *    store): the original never resets it, so the stones start to move 5 s of summed stone ticks after the program's
 *    start, once. The rebuild does the same.
 *  - an INST whose direction is vertical (beach_1 `TonicX`, angles 90 / -138.6 / 0) gets a singular matrix from
 *    0x408460(pos, 0, up, dir). The original goes on with it: the instance's inverse matrix (+0x138, 0x448f20 ->
 *    0x40b1f0) stays as it was (zeros in a new instance, 0x452200), so the tree's box (0x450050) is empty: radius
 *    0, mass 0 (0x50ce80: the density falls back to the radius), 1 / mass infinite, the inertia's inverse left at
 *    zeros; the body's orientation comes from the singular matrix (0x407f10; not a unit quaternion), the settle
 *    0x50d010 runs as for any stone. The rebuild does the same (see stoneSetup).
 *  - collisions: the class's sphere getter and the stone-stone response 0x5343b0 in the class-pair registry
 *    (collreg.c); the car-stone response 0x534050 is in racers.c.
 *
 * Interim:
 *  - a stone whose body is no longer finite (the massless stone of a singular start matrix after a hit: its
 *    velocity is infinity x 0) is switched off: it stays where it is, without a tick or collision spheres. What
 *    the original's code makes of such a body was not traced (rebuild-only guard in the tick).
 *  - the script values are read straight from the model's SCRI text ("Section Keys" blocks) instead of the
 *    converted script (0x448f40 / 0x448fa0 -> 0x43ca90); a script of the INST itself (instance + 0x7c) is not
 *    looked at; names are compared without case.
 *  - (rebuilt 2026-11-17) the wind of a stone with fWindBlow (0x50d560, src\game\windmath.c, with the noise
 *    generator 0x49db40 / 0x49d970 / 0x49d990, src\math\noise.c, made at GMP_CREATE): as in the original it blows
 *    only for a network object (0x4a0bf0, modes 7 / 8); outside a network game such a stone only skips the sleep
 *    test while a view is near.
 *  - the light map tint (0x532e60 / 0x532ec0 at the init, 0x532ef0 at the end of the tick with the last level
 *    contact 0x50f590; src\game\lmtint.c) is rebuilt; the contact is kept as the rebuild's COLLHIT.
 *  - the `_RECOLOR` texture swap of 0x50c920 (0x535410) is rebuilt (stoneRecolor, 2026-11-17): bucket VEDRO ->
 *    VEDRO_R, kettle kotelok -> kotelok_2 (rusty), ballon BALON -> BALON_2. (The network parts are rebuilt,
 *    2026-11-15: see the end of the file.)
 *  - the tick's block of data + 0x28 / + 4 (0x475030 -> 0x49b100 with the colour 0xffff0000: a shape by its type
 *    0 .. 4 at the body's matrix, by the look of it a debug drawing) is not rebuilt.
 *
 * The sound (rebuilt): the tick 0x50cc70 plays sound 0 of the instance's first sound channel (instance + 0x84,
 * made by the sound layer's object hook 0x483b00) at the instance's place (0x483860 -> 0x4947b0, 0x4944e0(channel,
 * 0)) when a response (0x534050 car-stone, 0x5343b0 stone-stone; 0x534a40, the pair Stone / road car 'RDCR'
 * registered at 0x53504a, is not rebuilt with its class) set data + 0x274, and moves a playing channel with the
 * stone (0x494750). That one sound per model (stone.sb: ball, ball2, pepsi, whiskey, conus, klubok, vedro; played
 * once, not restarted while it plays, fade-out 100 ms, full up to 8, heard within 30) is all a prop has: no
 * function sets + 0x274 for a level contact, and there is no rolling sound.
 *
 * Interim (continued):
 *  - the game's post procedure 0x4a4680 is not installed: its game object part is done here (see lvlobj.c).
 *  - the shape tables are loaded at the first init instead of by the settings loader 0x4f78d0. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "geom.h"
#include "rend.h"
#include "tex.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collide.h"
#include "carphys.h"
#include "carcoll.h"
#include "carset.h"
#include "settings.h"
#include "players.h"
#include "gmview.h"
#include "lvlobj.h"
#include "rbfrict.h"
#include "snd.h"
#include "stone.h"
#include "net.h"
#include "gmnet.h"
#include "netobj.h"
#include "noise.h"

typedef char stone_hitrec_check[sizeof(COLLHIT) <= 0x3c ? 1 : -1];     /* STONE.hitRec holds a COLLHIT */

void quatMul(const float *a, const float *b, float *out);       /* 0x4079f0 */
void quatScale(float *q, float s);                              /* 0x407990 */
void quatNormalize(float *q);                                   /* 0x4078d0 */
float quatLength(const float *q);                               /* 0x407890 */
void quatSlerp(const float *a, const float *b, float t, float *out);   /* 0x407aa0 */
void instSwapTex(R3DINST *inst, const char *prefix, TEXTURE *tex);     /* 0x535410 (carsetup.c) */

#include "periscope.h"

#define CLS_STONE GMP_FOURCC('S', 'T', 'O', 'N')
#define CLS_CARNET GMP_FOURCC('$', 'C', 'A', 'R')

typedef struct STONEOBJ {           /* instance + 0xe8: the original's data, then what the rebuild adds */
    STONE st;
    COLLOBJ coll;                   /* the stone in the class-pair collisions (collreg.h) */
    R3DINST *inst;
    int listed;
    float inverse[16];              /* the instance's + 0x138: the inverse of its matrix as 0x448f20 last made it */
} STONEOBJ;

static const float s_up[3] = {0.0f, 1.0f, 0.0f};        /* 0x55e9a0 */
static const float s_down[3] = {0.0f, -1.0f, 0.0f};     /* 0x55e9d0 */
static float s_counter;             /* 0x14ee780 */
static int s_shapesLoaded;

/* ---- the model's script (interim for 0x448f40 / 0x448fa0, see the file header) ---- */

static const char *protoScript(R3DINST *inst)
{
    MODOBJ *m = inst->proto ? inst->proto->model : NULL, *c, *first;
    if (!m || !(first = c = m->child))
        return NULL;
    do {
        if (c->cls == MOD_SCRI)
            return ((MODSCRI *)c)->text;
        c = c->next;
    } while (c && c != first);
    return NULL;
}

static int scriptValue(R3DINST *inst, const char *section, const char *key, char *out, int size)
{
    const char *p = protoScript(inst);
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
                while (v < e && (*v == ' ' || *v == '\t'))
                    v++;
                while (v < e && n < size - 1 && !(v[0] == '/' && v[1] == '/'))
                    out[n++] = *v++;
                out[n] = 0;
                return 1;
            }
        }
        p = e + strspn(e, "\r\n");
    }
    return 0;
}

static int scriptInt(R3DINST *inst, const char *section, const char *key, int *out)      /* 0x448f40 */
{
    char buf[64];
    if (!scriptValue(inst, section, key, buf, sizeof(buf)))
        return 0;
    *out = atoi(buf);
    return 1;
}

static int scriptFloat(R3DINST *inst, const char *section, const char *key, float *out)  /* 0x448fa0 */
{
    char buf[64];
    if (!scriptValue(inst, section, key, buf, sizeof(buf)))
        return 0;
    *out = (float)atof(buf);
    return 1;
}

/* ---- the shape tables (settings sliders 1 .. 100) ---- */

static float slider(const char *section, const char *key, float lo, float k, float hi)
{
    int v = 0;
    float f;
    setGetInt(section, key, &v);
    f = (float)(unsigned)v;
    if (!(1.0f <= f))
        return lo;
    if (!(f <= 100.0f))
        return hi;
    return (float)(((double)f - 1.0) * k + lo);
}

/* @ 0x4fa8d0 (CYLINDER) / 0x4fab30 (BALLON) / 0x4fa450 (BOTTLE) / 0x4fb1c0 (SHELL): three spheres of one radius
 * (0.01 .. 0.1) at the shifts along Y */
static void loadAxisShape(STONESHAPE *t, const char *section, int shift0, float lo, float k, float hi)
{
    static const char *const keys[3] = {"shift0", "shift1", "shift2"};
    int i;
    memset(t, 0, sizeof(*t));
    t->r[0] = t->r[1] = t->r[2] = slider(section, "radius", 0.01f, 0.0009090909f, 0.1f);
    for (i = shift0 ? 0 : 1; i < 3; i++)
        t->pos[i][1] = slider(section, keys[i], lo, k, hi);
}

static void loadShapes(void)
{
    STONESHAPE *t;
    float x, y, z;
    int i;
    loadAxisShape(&g_stoneShape[SHAPE_CYLINDER], "CYLINDER", 0, -0.1f, 0.002020202f, 0.1f);
    loadAxisShape(&g_stoneShape[SHAPE_BALLON], "BALLON", 1, -0.2f, 0.004040404f, 0.2f);
    loadAxisShape(&g_stoneShape[SHAPE_BOTTLE], "BOTTLE", 1, -0.2f, 0.0060606063f, 0.4f);
    loadAxisShape(&g_stoneShape[SHAPE_SHELL], "SHELL", 1, -0.3f, 0.0060606063f, 0.3f);
    t = &g_stoneShape[SHAPE_KETTLE];    /* 0x4fae20: four spheres at (+-x, y1 / y2, z) */
    memset(t, 0, sizeof(*t));
    t->r[0] = t->r[1] = t->r[2] = t->r[3] = slider("KETTLE", "radius", 0.01f, 0.0009090909f, 0.1f);
    y = slider("KETTLE", "shiftY1", -0.3f, 0.0060606063f, 0.3f);
    t->pos[0][1] = t->pos[1][1] = y;
    y = slider("KETTLE", "shiftY2", -0.3f, 0.0060606063f, 0.3f);
    t->pos[2][1] = t->pos[3][1] = y;
    x = slider("KETTLE", "shiftX1", -0.3f, 0.0060606063f, 0.3f);
    t->pos[0][0] = t->pos[2][0] = x;
    t->pos[1][0] = t->pos[3][0] = -x;
    z = slider("KETTLE", "shiftZ1", -0.3f, 0.0060606063f, 0.3f);
    for (i = 0; i < 4; i++)
        t->pos[i][2] = z;
    t = &g_stoneShape[SHAPE_BUCKET];    /* 0x4fa760: four small spheres around the bottom, one in the middle, one
                                         * at the top */
    memset(t, 0, sizeof(*t));
    x = y = z = 0.0f;
    setGetFloat("BUCKET", "radiusSmall", &t->r[0]);
    setGetFloat("BUCKET", "dySmall", &y);
    setGetFloat("BUCKET", "dxSmall", &x);
    setGetFloat("BUCKET", "dzSmall", &z);
    for (i = 0; i < 4; i++) {
        t->r[i] = t->r[0];
        t->pos[i][1] = y;
    }
    t->pos[0][0] = x, t->pos[0][2] = z;
    t->pos[1][0] = x, t->pos[1][2] = -z;
    t->pos[2][0] = -x, t->pos[2][2] = z;
    t->pos[3][0] = -x, t->pos[3][2] = -z;
    setGetFloat("BUCKET", "radiusMiddle", &t->r[4]);
    setGetFloat("BUCKET", "dyMiddle", &t->pos[4][1]);
    setGetFloat("BUCKET", "radiusUp", &t->r[5]);
    setGetFloat("BUCKET", "dyUp", &t->pos[5][1]);
    logLevel(5, "STONE: shapes: cylinder r %.3f y %.3f %.3f %.3f, ballon r %.3f, bucket r %.3f %.3f %.3f\n",
             g_stoneShape[SHAPE_CYLINDER].r[0], g_stoneShape[SHAPE_CYLINDER].pos[0][1],
             g_stoneShape[SHAPE_CYLINDER].pos[1][1], g_stoneShape[SHAPE_CYLINDER].pos[2][1],
             g_stoneShape[SHAPE_BALLON].r[0], t->r[0], t->r[4], t->r[5]);
}

/* ---- the body ---- */

static STONE *stoneOf(R3DINST *inst)
{
    return (STONE *)inst->data;
}

/* @ 0x50ddc0 */
static void spheresOf(R3DINST *inst, int *n, float (*s)[4])
{
    STONE *st = stoneOf(inst);
    *n = 0;
    stoneSpheres(st->type, st->radius, inst->matrix, n, s);
}

/* @ 0x50d200  the instance's matrix from the body */
static void bodyToInst(R3DINST *inst)
{
    STONE *st = stoneOf(inst);
    float m[16];
    rbGetMatrix(&st->rb, m, st->cmOffset);
    instSetMatrix(inst, m, 0);
}

/* @ 0x50da70  the state: position, orientation, momenta */
static void getState(R3DINST *inst, float *s)
{
    const RBODY *b = &stoneOf(inst)->rb;
    memcpy(s, b->pos, 12);
    memcpy(s + 3, b->quat, 16);
    memcpy(s + 7, b->P, 12);
    memcpy(s + 10, b->L, 12);
}

/* @ 0x50db00  the state into the body (the orientation normalised, the velocities from the momenta) and the
 * instance */
static void setState(R3DINST *inst, const float *s)
{
    RBODY *b = &stoneOf(inst)->rb;
    float k;
    memcpy(b->pos, s, 12);
    memcpy(b->quat, s + 3, 16);
    quatNormalize(b->quat);
    memcpy(b->P, s + 7, 12);
    k = b->invMass;
    memcpy(b->L, s + 10, 12);
    b->vel[0] = k * b->P[0];
    b->vel[1] = k * b->P[1];
    b->vel[2] = k * b->P[2];
    rbUpdateInvInertia(b);
    mat3MulVec(b->invInertiaW, b->L, b->omega);
    bodyToInst(inst);
}

/* the level contacts of one sphere set (0x50e4f0): see contacts() */
static int contacts(R3DINST *inst, RBODY *body, int exact, float extra, int *n, CARCONTACT *ct);

/* @ 0x49d8d0  cur moved towards target by at most rate * dt */
static float approach(float cur, float target, float rate, float dt)
{
    double d = (double)rate * dt;
    if (fabs((double)cur - target) < d)
        return target;
    if (cur < target)
        return (float)(d + cur);
    return (float)(cur - d);
}

/* @ 0x50d7e0  the forces of a derivative: first, for a stone with fWindBlow that is a network object (0x4a0bf0:
 * modes 7 / 8 only - the wind never blows outside a network game), the wind's two (0x50d560, windmath.c); gravity
 * (mass x 10 down), a drag along the velocity above 0.01 (dt x 0.1 + 0.003 x speed squared), all at the centre of
 * mass (0x475100); with a level contact within 0.01 the torque brakes the angular momentum towards 0 at 100 per
 * second (0x49d910). */
static void forces(R3DINST *inst, float dt)
{
    STONE *st = stoneOf(inst);
    RBODY *b = &st->rb;
    CARCONTACT ct[0x32];
    float pts[4][3], f[4][3], v[3], sp, k;
    int n = 0, nc = 0, i;
    if (netObjNet(inst) && st->windBlow && st->noise)
        stoneWind((const NOISE *)st->noise, &st->windTime, dt, b->mass, b->pos, st->startPos, inst->matrix, &n,
                  pts, f);
    memcpy(pts[n], b->pos, 12);
    k = b->mass * -10.0f;
    f[n][0] = s_up[0] * k, f[n][1] = s_up[1] * k, f[n][2] = s_up[2] * k;
    n++;
    memcpy(v, b->vel, 12);
    sp = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (sp > 0.01f) {
        if (sp >= 1e-06f && fabsf(sp - 1.0f) >= 1e-06f) {
            k = 1.0f / sp;
            v[0] = k * v[0], v[1] = v[1] * k, v[2] = v[2] * k;
        }
        memcpy(pts[n], b->pos, 12);
        k = dt * -0.1f - sp * sp * 0.003f;
        f[n][0] = k * v[0], f[n][1] = v[1] * k, f[n][2] = v[2] * k;
        n++;
    }
    rbSumForces(b, &pts[0][0], n, &f[0][0]);
    if (contacts(inst, b, 0, 0.01f, &nc, ct))
        for (i = 0; i < 3; i++)
            b->torque[i] = approach(b->L[i], 0.0f, 100.0f, dt) - b->L[i];
}

/* @ 0x50dbf0  the state's derivative: velocity, half the spin times the orientation, force, torque */
static void derivative(R3DINST *inst, float dt, float *d)
{
    RBODY *b = &stoneOf(inst)->rb;
    float w[4], q[4];
    memset(d, 0, 13 * sizeof(float));
    forces(inst, dt);
    memcpy(d, b->vel, 12);
    w[0] = 0.0f;
    memcpy(w + 1, b->omega, 12);
    quatMul(w, b->quat, q);
    quatScale(q, 0.5f);
    memcpy(d + 3, q, 16);
    memcpy(d + 7, b->force, 12);
    memcpy(d + 10, b->torque, 12);
}

/* @ 0x50dd10  a midpoint step from state s over dt into out by the derivative fn (the body is left at the half
 * step) */
static void integrateBy(R3DINST *inst, const float *s, float dt, float *out, void (*fn)(R3DINST *, float, float *))
{
    float d[13], half[13];
    int i;
    fn(inst, dt, d);
    for (i = 0; i < 13; i++)
        half[i] = dt * d[i] * 0.5f + s[i];
    setState(inst, half);
    fn(inst, dt, d);
    for (i = 0; i < 13; i++)
        out[i] = dt * d[i] + s[i];
}

/* 0x50dd10 with the forces' derivative 0x50dbf0 (the stone's own step) */
static void integrate(R3DINST *inst, const float *s, float dt, float *out)
{
    integrateBy(inst, s, dt, out, derivative);
}

/* @ 0x50e4f0  the level contacts of the stone's spheres into ct (0x98-byte records; *n counts them); 1 when a
 * sphere touched. Not exact (0x50e4c0): each sphere grown by `extra`, the nearest face only (query flags 4).
 * Exact (0x50e950): every face within `extra` of the sphere (flags 0x404, at most 5 more, points nearer than 0.2 r
 * to a stored one left out). The normal runs from the hit point to the sphere's centre (up when they coincide),
 * the body's point is the centre less the query radius along it. The first record of a touching sphere is kept
 * in the data (+0x234 / +0x238). */
static int contacts(R3DINST *inst, RBODY *body, int exact, float extra, int *n, CARCONTACT *ct)
{
    STONE *st = stoneOf(inst);
    float s[COLLREG_SPHERES][4];
    COLLHIT hits[6];
    int ns = 0, any = 0, i, j, k, cnt;
    *n = 0;
    spheresOf(inst, &ns, s);
    for (i = 0; i < ns; i++) {
        float r = s[i][3];
        if (!exact) {
            r = r + extra;
            cnt = collSphere(g_scene, s[i], r, 4, 0.0f, 0.0f, 5, hits);
        } else {
            cnt = collSphere(g_scene, s[i], r, 0x404, extra, r * 0.2f, 5, hits);
        }
        if (!cnt)
            continue;
        any = 1;
        st->hit = 1;                /* +0x234 / +0x238: the record (the rebuild's COLLHIT), read by the tint */
        memcpy(st->hitRec, &hits[0], sizeof(COLLHIT));
        for (j = 0; j < cnt && *n < 0x32; j++) {    /* (the bound is the rebuild's) */
            CARCONTACT *c = &ct[*n];
            float d[3], l;
            memset(c, 0, sizeof(*c));
            c->hitObj = hits[j].obj;
            c->hitFace = hits[j].face;
            c->bodyA = body;
            c->bodyB = NULL;
            c->valid = 1;
            memcpy(c->hit, hits[j].point, 12);
            for (k = 0; k < 3; k++)
                d[k] = s[i][k] - hits[j].point[k];
            l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (l < 1e-06f) {
                memcpy(d, s_up, 12);
            } else if (fabsf(l - 1.0f) >= 1e-06f) {
                l = 1.0f / l;
                d[0] = l * d[0], d[1] = d[1] * l, d[2] = d[2] * l;
            }
            memcpy(c->normal, d, 12);
            for (k = 0; k < 3; k++)
                c->point[k] = d[k] * -r + s[i][k];
            (*n)++;
        }
    }
    return any;
}

/* @ 0x50ed20  1 when a sphere's centre crossed a face on its way (0x4557e0, flags 4) */
static int crossed(int n, float (*a)[4], float (*b)[4])
{
    int i;
    for (i = 0; i < n; i++)
        if (collSegment(g_scene, a[i], b[i], 4, NULL))
            return 1;
    return 0;
}

/* @ 0x50eac0  the time the body may be stepped (at most dt) without a sphere's centre passing a face: the whole
 * step when nothing is crossed; else the time in which the fastest sphere moves 0.9 of its radius, halved up to 10
 * times until no sphere moves more than 0.99 of its radius; 0 (the body back at its state) when that fails. The
 * body is left at the stepped state. */
static float timeStep(R3DINST *inst, float dt)
{
    RBODY *b = &stoneOf(inst)->rb;
    float s0[COLLREG_SPHERES][4], s1[COLLREG_SPHERES][4], st0[13], st1[13], t = 2e6f, v[3], sp, f;
    int n = 0, n1 = 0, i, it;
    spheresOf(inst, &n, s0);
    getState(inst, st0);
    integrate(inst, st0, dt, st1);
    setState(inst, st1);
    spheresOf(inst, &n1, s1);
    if (!crossed(n, s0, s1))
        return dt;
    setState(inst, st0);
    for (i = 0; i < n; i++) {
        rbPointVelocity(b, s0[i], v);
        sp = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        f = sp <= 0.001f ? 1.0f : s0[i][3] * 0.9f / sp;
        if (f < t)
            t = f;
    }
    if (dt < t)
        t = dt;
    for (it = 0;;) {
        setState(inst, st0);
        integrate(inst, st0, t, st1);
        setState(inst, st1);
        spheresOf(inst, &n1, s1);
        for (i = 0; i < n; i++) {
            float x = s0[i][0] - s1[i][0], y = s0[i][1] - s1[i][1], z = s0[i][2] - s1[i][2];
            if (!(sqrtf(x * x + y * y + z * z) <= s0[i][3] * 0.99f))
                break;
        }
        if (i >= n)
            break;
        t = t * 0.5f;
        if (++it > 9)
            break;
    }
    if (it == 10) {
        setState(inst, st0);
        t = 0.0f;
    }
    return t;
}

/* @ 0x50e7e0  the time of the contact between 0 and `step` from state s0: five tries, the time moved towards the
 * free side (weights 0.8 / 0.5); a time at which nothing touches but a face is within 0.001 ends the search with
 * those contacts; else the body is put at the last free time and the faces within 0.01 are taken. *t: that time. */
static void findContact(R3DINST *inst, const float *s0, float step, int *n, CARCONTACT *ct, float *t)
{
    RBODY *b = &stoneOf(inst)->rb;
    float k = 0.8f, lo = 0.0f, cur, tmp[13];
    int i, open = 1;
    for (i = 0; i < 5; i++) {
        cur = lo * k + (1.0f - k) * step;
        setState(inst, s0);
        integrate(inst, s0, cur, tmp);
        setState(inst, tmp);
        if (!contacts(inst, b, 0, 0.0f, n, ct)) {
            lo = cur;
            if (contacts(inst, b, 1, 0.001f, n, ct)) {
                open = 0;
                break;
            }
            k = 0.5f;
        } else {
            k = 0.8f;
            step = cur;
        }
    }
    setState(inst, s0);
    integrate(inst, s0, lo, tmp);
    setState(inst, tmp);
    if (open)
        contacts(inst, b, 1, 0.01f, n, ct);
    *t = lo;
}

/* @ 0x50e980  up to 5 rounds over the contacts while one of them has a normal speed of 0.02 or less: such a
 * contact is answered by 0x475c80(contact, 0.05, coeffFrict (data + 0xf8), coeffHookNorm (data + 0xfc), dt) */
static int respond(R3DINST *inst, int n, CARCONTACT *ct, float dt)
{
    STONE *st = stoneOf(inst);
    int again = 1, round = 0, i;
    if (n < 1)
        return 1;
    while (again) {
        again = 0;
        for (i = 0; i < n; i++) {
            float v[3];
            double vn;
            rbPointVelocity(ct[i].bodyA, ct[i].point, v);
            vn = (double)v[1] * ct[i].normal[1] + (double)v[2] * ct[i].normal[2] + (double)v[0] * ct[i].normal[0];
            if (vn <= 0.02f) {
                again = 1;
                contactRespond(&ct[i], 0.05f, st->rb.unk008[0], st->rb.unk008[1], dt);
            }
        }
        if (++round > 4)
            return 0;
    }
    return 1;
}

/* @ 0x50ed80  1 when the stone is within 50 of the view's camera, not more than 20 below it, and the signed x / z
 * angle from the direction towards it to the camera's z axis is not above 90 */
static int nearView(const R3D_CAMERA *cam, R3DINST *inst)
{
    float p[3], c[3], dir[3], d[3], l;
    mtxGetPos(inst->matrix, p);
    if (!cam)
        return 0;
    mtxGetPos(cam->world, c);
    mtxGetAxisZ(cam->world, dir);       /* 0x406660 */
    if (p[1] < c[1] - 20.0f)
        return 0;
    d[0] = p[0] - c[0], d[1] = p[1] - c[1], d[2] = p[2] - c[2];
    l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l >= 1e-06f && fabsf(l - 1.0f) >= 1e-06f) {
        float k = 1.0f / l;
        d[0] = d[0] * k, d[1] = d[1] * k, d[2] = d[2] * k;
    }
    return vecYawAngle(d, dir) <= 90.0 && l <= 50.0f;
}

/* @ 0x50f300  the body's frame (see the file header) */
static void stoneStep(R3DINST *inst, float dt)
{
    STONE *st = stoneOf(inst);
    CARCONTACT ct[0x32];
    float s0[13], step, t;
    int n = 0, nc = 0, i, mode = gsGetMode(), skipSleep = 0;
    if (mode != 7 && mode != 8) {
        for (i = 0; i < viewCount(); i++)
            if (nearView(viewGet(i), inst))
                break;
        if (i >= viewCount())
            return;
        skipSleep = st->windBlow != 0;  /* a stone with fWindBlow never falls asleep here (its wind needs a
                                         * network game, see forces) */
    }
    if (!skipSleep) {
        stoneRestTimers(st, dt);
        if (stoneAsleep(st)) {
            st->contactTime = 0.0f;     /* 0x50f0f0 */
            st->asleep = 1;
            return;
        }
    }
    while (dt > 0.0001f && ++n < 5) {
        stoneLimitMomentum(st, g_maxImpLinear, g_maxImpAng);
        getState(inst, s0);
        t = timeStep(inst, dt);
        if (t >= 0.0f)
            step = dt < t ? dt : t;
        else
            step = 0.0f;
        if (contacts(inst, &st->rb, 0, 0.0f, &nc, ct)) {
            st->contactTime = 0.0f;     /* 0x50f0f0 */
            findContact(inst, s0, step, &nc, ct, &step);
            respond(inst, nc, ct, step);
        }
        dt = dt - step;
    }
}

/* ---- the init ---- */

static void xform(const float *m, const float *p, float *out)
{
    out[0] = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
    out[1] = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
    out[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
}

/* the box of the tree's vertices in the instance's frame (0x450050 with the instance's inverse matrix + 0x138;
 * the original collects at most 5000 vertices, 0x4502a0) */
static void treeBox(R3DOBJ *o, const float *inv, float *box, int *any)
{
    R3DOBJ *ch;
    int i, k;
    if (!o)
        return;
    for (i = 0; i < o->nVerts && o->verts; i++) {
        float wp[3], p[3];
        xform(o->world, o->verts[i], wp);
        xform(inv, wp, p);
        for (k = 0; k < 3; k++) {
            if (!*any || p[k] < box[k])
                box[k] = p[k];
            if (!*any || p[k] > box[3 + k])
                box[3 + k] = p[k];
        }
        *any = 1;
    }
    if ((ch = o->child) != NULL) {
        R3DOBJ *first = ch;
        do {
            treeBox(ch, inv, box, any);
            ch = ch->next;
        } while (ch && ch != first);
    }
}

/* @ 0x50ce80  the mass spread over a shape of the box's size: radius = half the x / z diagonal / sqrt(2), height
 * = the y extent; a sphere (type 1), a cone (3), else a cylinder; density = mass / volume (the radius itself when
 * the volume is under 1e-6) */
static void stoneInertia(STONE *st, const float *box)
{
    float dx = box[3] - box[0], dz = box[5] - box[2];
    float r = sqrtf(dx * dx + dz * dz) * 0.5f / 1.4142135f, h = fabsf(box[4] - box[1]), dens = r;
    double vol;
    switch (st->type) {
    case 1:
        vol = sphereVolume(r);
        if (vol > 1e-06f)
            dens = (float)(st->rb.mass / vol);
        sphereMass(r, dens, &st->rb.mass, st->rb.inertia);
        break;
    case 3:
        vol = coneVolume(r, h);
        if (vol > 1e-06f)
            dens = (float)(st->rb.mass / vol);
        coneMass(r, h, dens, &st->rb.mass, st->rb.inertia);
        break;
    case 2: case 4: case 5: case 6: case 7: case 8:
        vol = cylinderVolume(r, h);
        if (vol > 1e-06f)
            dens = (float)(st->rb.mass / vol);
        cylinderMass(r, h, dens, &st->rb.mass, st->rb.inertia);
        break;
    }
}

/* @ 0x50d010  the settle (see the file header); 0 when a sphere has no ground within 20 under it or stands on a
 * face steeper than 80 degrees (nothing is changed then) */
static int stoneSettle(R3DINST *inst)
{
    STONE *st = stoneOf(inst);
    float s[COLLREG_SPHERES][4], best = -2e6f, up[3];
    int n = 0, i;
    mtxGetAxisY(inst->matrix, up);
    spheresOf(inst, &n, s);
    for (i = 0; i < n; i++) {
        COLLHIT h;
        float o[3];
        const float *nrm;
        double a, v;
        o[0] = s[i][0], o[1] = s[i][1] + 0.01f, o[2] = s[i][2];
        if (!collRay(g_scene, o, s_down, 20.0f, 4, &h) || !h.obj || !h.obj->normals)
            return 0;
        nrm = h.obj->normals[h.face];   /* 0x455480: the hit face's normal */
        a = vecAngle(nrm, s_up);
        if (a > 80.0)
            return 0;
        v = (0.01f - (double)h.dist) + ((double)s[i][3] + 0.001f) / cos(a * 0.017453292f);
        if (best < v)
            best = (float)v;
    }
    st->rb.pos[1] = best + st->rb.pos[1];
    memset(st->rb.P, 0, 12);
    memset(st->rb.L, 0, 12);
    bodyToInst(inst);
    if (vecAngle(s_up, up) < 10.0) {    /* 0x50f2a0: upright: asleep from the start */
        st->slowTime = 2e6f;
        st->slowSpinTime = 2e6f;
        st->restTime = 2e6f;
    }
    return 1;
}

/* @ 0x50d240  the type's defaults, the script's values, the radius, the mass and inertia, the body, the settle */
static int stoneSetup(R3DINST *inst)
{
    STONE *st = stoneOf(inst);
    STONEOBJ *so = (STONEOBJ *)inst->data;
    float box[6] = {0}, inv[16], f, dx, dy, dz;
    int any = 0, singular;
    st->active = 1;
    switch (st->type) {
    case 1:
        st->rb.mass = 0.5f, st->rb.unk008[0] = 1.0f, st->rb.unk008[1] = 0.7f;
        break;
    case 2: case 8:
        st->rb.mass = 0.1f, st->rb.unk008[0] = 1.0f, st->rb.unk008[1] = 0.3f;
        break;
    case 3:
        st->cmOffset[1] = 0.03f;
        st->rb.mass = 1.0f, st->rb.unk008[0] = 1.0f, st->rb.unk008[1] = 0.3f;
        break;
    case 4: case 6: case 7:
        st->cmOffset[1] = 0.02f;
        st->rb.mass = 0.4f, st->rb.unk008[0] = 1.0f, st->rb.unk008[1] = 0.3f;
        break;
    case 5:
        st->cmOffset[1] = 0.1f;
        st->rb.mass = 0.3f, st->rb.unk008[0] = 1.0f, st->rb.unk008[1] = 0.3f;
        break;
    }
    if (scriptFloat(inst, "Geom", "shiftCenterMassOY", &f))
        st->cmOffset[1] = f;
    if (scriptFloat(inst, "Params", "mass", &f))
        st->rb.mass = f;
    if (scriptFloat(inst, "Params", "coeffHookNorm", &f))
        st->rb.unk008[1] = f;
    if (scriptFloat(inst, "Params", "coeffFrict", &f))
        st->rb.unk008[0] = f;
    instUpdate(inst, 4);
    instUpdate(inst, 0x40);
    /* 0x448d50(inst, 0x40) -> 0x448f20: the inverse at instance + 0x138; a singular matrix leaves it as it was
     * (0x40b1f0 returns before writing), zeros in a new instance: then every vertex lands on (0, 0, 0) */
    singular = !mtxInverse(inst->matrix, inv);
    if (!singular)
        memcpy(so->inverse, inv, sizeof(inv));
    treeBox(inst->root, so->inverse, box, &any);
    dx = box[3] - box[0], dy = box[4] - box[1], dz = box[5] - box[2];
    st->radius = sqrtf(dx * dx + dy * dy + dz * dz);
    st->radius = st->radius * 0.5f;
    st->radius = st->radius / 1.7320508f;
    st->radius = st->radius * 0.9f;
    stoneInertia(st, box);
    st->rb.invMass = 1.0f / st->rb.mass;
    mtxInverse(st->rb.inertia, st->rb.invInertia);
    rbSetFromMatrix(&st->rb, inst->matrix, st->cmOffset);
    stoneSettle(inst);
    st->settled = 1;
    return singular ? 2 : 1;            /* (the original returns 1; 2 is for the rebuild's log) */
}

static int recolorNormals(R3DOBJ *o, void *param)       /* 0x50ce30 */
{
    if (o->flags & 0x40000000) {
        o->unk304 = (int)(INT_PTR)param;
        rendObjMark(o, 0x20);
    }
    objForAllChild(o, recolorNormals, param);
    return 1;
}

/* @ 0x50c920 (0x50c9df .. 0x50cb6f)  the `_RECOLOR` stones: an instance whose name holds "_RECOLOR" (0x573f5c,
 * case-sensitive strstr) gets another base texture by its type: the faces whose BAS1 texture name starts with the
 * prefix (0x535410 -> 0x535440, compared without case) get the texture. Runs on the init and the reset alike. */
static void stoneRecolor(R3DINST *inst, int type)
{
    const char *prefix, *name;
    TEXTURE *tex;
    if (!strstr(inst->name, "_RECOLOR"))
        return;
    switch (type) {
    case 5:                                 /* the bucket (stone.sb Vedro: VEDRO_B -> red) */
        prefix = "VEDRO", name = "VEDRO_R";             /* 0x573f08 / 0x573f00 */
        break;
    case 7:                                 /* the kettle (stone.sb Kettle: kotelok -> rusty) */
        prefix = "kotelok", name = "kotelok_2";         /* 0x573f1c / 0x573f10 */
        break;
    case 8:                                 /* the ballon (stone.sb Ballon: BALON -> yellow) */
        prefix = "BALON", name = "BALON_2";             /* 0x573f2c / 0x573f24 */
        break;
    default:                                /* both strings "" (0x584e4c): nothing is swapped */
        logErr("this stone (%s) is not for recoloring", inst->name);  /* 0x573f34 */
        return;
    }
    if (!(tex = texFind(name)))
        logErr("can't find texture %s for object %s", name, "(null)");  /* 0x573edc: the object passed as 0 */
    else
        instSwapTex(inst, prefix, tex);
}

/* @ 0x50c920  (reset: the 0x27e call). Interim: see the file header (network) */
static int stoneInit(R3DINST *inst, int reset)
{
    STONE *st = stoneOf(inst);
    int type = 1, wind = 0, r;
    if (!s_shapesLoaded) {
        s_shapesLoaded = 1;
        loadShapes();
    }
    if (scriptInt(inst, "Geom", "type", &type) != 1)
        type = 1;
    scriptInt(inst, "ExtForces", "fWindBlow", &wind);
    st->windBlow = wind;
    if (type < 1 || type > 8)
        type = 1;
    st->type = type;
    r = stoneSetup(inst);
    if (r == 2 && !reset)               /* (rebuild only: the log; see the file header) */
        logLevel(5, "STONE: %s: singular start matrix: radius %g, mass %g, 1 / mass %g, as in the original\n",
                 inst->name, st->radius, st->rb.mass, st->rb.invMass);
    stoneRecolor(inst, st->type);
    mtxGetPos(inst->matrix, st->startPos);
    lmTintInit(&st->tint, 0);               /* 0x50cb93: the caller's contact; */
    lmTintSet(&st->tint, 2.0f, 0.1f, -1.0f, NULL);  /* 0x50cbb6: 2 per second, threshold 0.1, every frame */
    if (!reset && st->type == 6 && inst->root) {
        objAllocVertNormals(inst->root, NULL);
        instUpdate(inst, 5);
        objCalcVertNormals(inst->root, NULL);
        if (inst->root->flags & 0x40000000) {
            inst->root->unk304 = 0x7fffffff;
            rendObjMark(inst->root, 0x20);
        }
        objForAllChild(inst->root, recolorNormals, (void *)(INT_PTR)0x7fffffff);
        objSetDirty(inst->root, 0xffffffffu);
    }
    st->active = 1;
    if (!reset)
        logLevel(5, "STONE: %s type %i mass %.2f r %.3f at %.2f %.2f %.2f%s\n", inst->name, st->type, st->rb.mass,
                 st->radius, inst->matrix[12], inst->matrix[13], inst->matrix[14],
                 st->slowTime > 1e6f ? " (asleep)" : "");
    return 1;
}

/* ---- the class ---- */

/* @ 0x50cdd0  how far a stone is drawn: 20 (x 1.5 with Video / RenderQual 2), and 120 */
static void stoneDrawRange(float *range, float *farRange)
{
    float dummy;
    int qual = 0;
    if (!range)
        range = &dummy;
    if (!farRange)
        farRange = &dummy;
    cfgGetInt("Video", "RenderQual", &qual);
    *range = 20.0f;
    *farRange = 120.0f;
    if (qual == 2)
        *range = *range * 1.5f;
}

/* @ 0x50cd80  the stone in a view's camera pass, when within its range of the camera in the x / z plane */
static int stoneDraw(R3D_CAMERA *cam, R3DINST *inst)
{
    float range, farRange;
    stoneDrawRange(&range, &farRange);
    if (instXZBeyond(inst->matrix, cam->world, range))
        return 0;
    rendInstDraw(inst, NULL);
    return 1;
}

/* the game objects' part of the game's post procedure 0x4a4680 (see lvlobj.c) */
static int stonePost(int msg, GMPADDR *self, R3DINST *inst, int result)
{
    if (!self || self->magic != GMP_MAGIC || !(self->flags & 8) || !inst)
        return result;
    switch (msg) {
    case GMP_DESTROY:
        if (g_scene && inst->magic && inst->addr == self) {
            inst->addr = NULL;
            instDestroy(g_scene, inst);
        }
        break;
    case GMP_INIT:
        if (result)
            inst->unk00c |= 1;
        break;
    case GMP_TERM:
        gmpDestroyAddressPtr(self);
        break;
    }
    return result;
}

/* Interim, rebuild only: 0 when the body's place, orientation or momenta are infinite or not numbers */
static int bodyFinite(const RBODY *b)
{
    int i;
    for (i = 0; i < 3; i++)
        if (!isfinite(b->pos[i]) || !isfinite(b->P[i]) || !isfinite(b->L[i]) || !isfinite(b->vel[i]) ||
            !isfinite(b->omega[i]))
            return 0;
    for (i = 0; i < 4; i++)
        if (!isfinite(b->quat[i]))
            return 0;
    return 1;
}

/* @ 0x50c5b0  'STON' (the dispatch: jump tables 0x50c7c8 / 0x50c7e0 and 0x50c848) */
static void stoneTimer(R3DINST *inst, STONEOBJ *so);
static void stoneNetHitIn(R3DINST *inst, const GMNETMSG *m);

int stoneProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    R3DINST *inst = (R3DINST *)user;
    STONEOBJ *so;
    int res = 0, r;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case 5:
    case 6:
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:              /* 0x5098d0 */
    case GMP_TERM_APP:              /* 0x4fce40 */
    case GMP_INIT_MAP:              /* 0x5098d0(param) */
    case GMP_TERM_MAP:              /* 0x4fce40 */
        return 1;
    }
    if (!self)
        return 0;
    so = g_scene ? (STONEOBJ *)inst->data : NULL;    /* (rebuild only) not after the scene went */
    switch (msg) {
    case 0x68:
        stoneDraw((R3D_CAMERA *)param, inst);
        return 1;
    case GMP_CREATE:                /* 0x50c870: the data (0x50ce70: the stone's class-pair object here), the wind's
                                     * noise 0x49db40(0, 0x100) with 0x49d970(.., 0) (both reseed rand()) */
        if (!(so = (STONEOBJ *)memCalloc(1, sizeof(STONEOBJ))))
            return 0;
        inst->data = so;
        so->st.noise = noiseCreate(0, 0x100);
        if (!so->st.noise)
            return 0;
        noiseInit((NOISE *)so->st.noise, 0);
        so->inst = inst;
        so->coll.cls = CLS_STONE;
        so->coll.data = so;
        so->coll.matrix = inst->matrix;
        return 1;
    case GMP_DESTROY:               /* 0x50c8d0: the noise (0x49dc00), the data */
        if (g_scene && inst->magic && inst->data) {
            noiseFree((NOISE *)((STONEOBJ *)inst->data)->st.noise);
            memFree(inst->data);
            inst->data = NULL;
        }
        return stonePost(msg, self, inst, 1);
    case GMP_TIMER:                 /* 0x50c682 */
        stoneTimer(inst, so);
        netObjPost(msg, param, inst);   /* (0x4a4680's network part: the host sends, a client plays out) */
        return 1;
    case 0x25b:                     /* a client: the host's state in the GSRV bundle (0x4a4680 -> 0x4ec100) */
        netObjPost(msg, param, inst);
        return 1;
    case 9:
    case 10:
    case 0x8c:
        return 1;
    case GMP_INIT:                  /* the start matrix, then 0x50c920(inst, self, 0) */
        if (!so)
            return 0;
        memcpy(so->st.start, inst->matrix, sizeof(inst->matrix));
        if (netObjNet(inst))        /* 0x50c920: the hits from the other machines (net id 0xe) */
            gmNetRegister(0xe, 0x3fe, self);
        r = stoneInit(inst, 0);
        if (r && !so->listed) {     /* interim place of 0x533220 (the registry's walk over the instances) */
            collRegAddObject(&so->coll);
            so->listed = 1;
        }
        netObjPost(msg, param, inst);
        return stonePost(msg, self, inst, r);
    case GMP_TERM:                  /* 0x50cc30 */
        if (netObjNet(inst))
            gmNetUnregister(self);
        if (so)
            so->st.active = 0;
        netObjPost(msg, param, inst);
        return stonePost(msg, self, inst, 1);
    case 0x27e:                     /* back to the start: 0x50cc30(inst, 0), the start matrix, 0x50c920(inst, 0, 1) */
        if (so) {
            so->st.active = 0;
            instSetMatrix(inst, so->st.start, 0);
            stoneInit(inst, 1);
        }
        return 1;
    case 0x3fe:                     /* the host: a client's hit (net id 0xe, 0x4ed3a0) */
        if (netObjServer(inst) && param)
            stoneNetHitIn(inst, (const GMNETMSG *)param);
        return 1;
    }
    return 0;
}

/* @ 0x50c5b0 msg 3 / 0x50cc70  the frame: the shared counter; the host's component on (+ 0x2a0 = 0, the step sets 1
 * when the stone sleeps); a client's copy has no step of its own (0x4a0b90), only the sound */
static void stoneTimer(R3DINST *inst, STONEOBJ *so)
{
    int remote = netObjRemote(inst);
    if (gmpIsGMPIdle())
        return;
    s_counter = g_gmp.dt + s_counter;
    if (s_counter < 5.0f)
        return;
    if (netObjServer(inst) && so)
        so->st.asleep = 0;
    if (so && so->st.active) {  /* 0x50cc70 */
        SNDCHAN *ch;
        if (!remote && !bodyFinite(&so->st.rb)) {   /* Interim, rebuild only: see the file header */
            so->st.active = 0;
            logLevel(5, "STONE: %s: the body is not finite, switched off\n", inst->name);
            return;
        }
        if (!remote)
            stoneStep(inst, g_gmp.dt);
        ch = inst->snd[0];                  /* 0x50ccea: the hit sound */
        if (ch) {
            if (!so->st.hitSound) {
                if (sndChannelPlaying(ch))
                    soundObjMove(inst);
            } else {
                soundObjMove(inst);
                sndChannelPlay(ch, 0);
                so->st.hitSound = 0;
                logLevel(5, "STONE: %s hit sound %s / %s%s\n", inst->name, sndChannelName(ch),
                         sndChannelSoundName(ch, 0), sndChannelHeard(ch) ? "" : " (out of hearing)");
            }
        }
        if (!remote && so->st.hit) {        /* 0x50cd49: 0x50f590 (the last level contact) -> 0x532ef0 */
            COLLHIT h;
            memcpy(&h, so->st.hitRec, sizeof(h));
            lmTintUpdate(&so->st.tint, inst, &h, g_gmp.dt);
        }
    }
    if (netObjServer(inst) && so)       /* (the step's + 0x2a0 into the component) */
        netObjSetOff(inst, so->st.asleep);
}

/* ---- the class-pair collisions ---- */

static void stoneCollSpheres(COLLOBJ *obj, int *n, float (*spheres)[4])     /* 0x50ddc0 */
{
    STONEOBJ *so = (STONEOBJ *)obj->data;
    *n = 0;
    if (so->st.active && !periscopeSpheres(so->inst, obj->matrix, n, spheres))    /* (modern: a PS2 periscope's
                                                                                     * head, periscope.c) */
        stoneSpheres(so->st.type, so->st.radius, obj->matrix, n, spheres);
}

RBODY *stoneBody(COLLOBJ *obj)
{
    return &((STONEOBJ *)obj->data)->st.rb;
}

/* what the responses 0x534050 / 0x5343b0 set on a stone: the hit sound's flag, + 0x2c and + 0x30 cleared */
int stoneHitMark(COLLOBJ *obj)
{
    STONE *st = &((STONEOBJ *)obj->data)->st;
    int fresh = !st->hitSound;      /* (rebuild only, Lua onObjectHit: 1 when the stone was not marked yet) */
    if (!st->hitSound)              /* (rebuild only: the log) */
        logLevel(5, "STONE: %s hit by a car (0x534050)\n", ((STONEOBJ *)obj->data)->inst->name);
    st->hitSound = 1;
    st->settled = 0;
    st->unk030 = 0;
    periscopeHit(((STONEOBJ *)obj->data)->inst);    /* (modern: a PS2 periscope sinks when hit, periscope.c) */
    return fresh;
}

/* rebuild only (src\modern\periscope.c): a standing stone turned about the vertical, its Z axis to (x, 0, z) (a
 * unit vector); the body and the instance */
void stoneFace(R3DINST *inst, float x, float z)
{
    STONE *st = stoneOf(inst);
    float m[16];
    memcpy(m, inst->matrix, sizeof(m));
    m[0] = z, m[1] = 0.0f, m[2] = -x;
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
    m[8] = x, m[9] = 0.0f, m[10] = z;
    rbSetFromMatrix(&st->rb, m, st->cmOffset);
    bodyToInst(inst);
}

/* rebuild only (Lua onObjectHit): the stone instance's name */
const char *stoneName(COLLOBJ *obj)
{
    return ((STONEOBJ *)obj->data)->inst->name;
}

/* rebuild only (the pad's feedback): the name of its hit sound, "" without one - what it is made of */
const char *stoneHitSoundName(COLLOBJ *obj)
{
    SNDCHAN *ch = ((STONEOBJ *)obj->data)->inst->snd[0];
    return ch ? sndChannelSoundName(ch, 0) : "";
}

/* rebuild only (PadSpeaker): the channel of its hit sound (sound 0, the tick 0x50cc70), NULL without one */
SNDCHAN *stoneHitChannel(COLLOBJ *obj)
{
    return ((STONEOBJ *)obj->data)->inst->snd[0];
}

/* @ 0x5343b0  stone against stone: one contact between the two centres of mass (0x534d50), answered by impulses
 * on both bodies (0x4f08a0(1, contact, 1)) */
static int stoneStoneHit(COLLOBJ *oa, COLLOBJ *ob, int ia, int ib, const float *sa, const float *sb,
                         const float *point, const float *normal)
{
    CARCONTACT ct;
    (void)ia, (void)ib, (void)sa, (void)sb, (void)point, (void)normal;
    ((STONEOBJ *)oa->data)->st.hitSound = 1;
    ((STONEOBJ *)ob->data)->st.hitSound = 1;
    memset(&ct, 0, sizeof(ct));
    ct.bodyA = stoneBody(oa);
    ((STONEOBJ *)oa->data)->st.settled = 0;
    ((STONEOBJ *)oa->data)->st.unk030 = 0;
    ct.bodyB = stoneBody(ob);
    ((STONEOBJ *)ob->data)->st.settled = 0;
    ((STONEOBJ *)ob->data)->st.unk030 = 0;
    ct.valid = 1;
    contactFromCentres(ct.bodyA->pos, ct.bodyB->pos, &ct);
    contactSolve(1, &ct, 1, NULL);
    return 1;
}

/* ================= the network (modes 7 / 8): the stone's component (src\net\netobj.c) and its hits ================= */

double moveTowards(float cur, float target, float rate, float dt);     /* 0x49d8d0 (src\game\follow.c) */

/* @ 0x4ed690  the state (0x50da70) packed (0x4ed770): 36 bytes */
int stoneNetPack(R3DINST *inst, unsigned char *out, unsigned cap, unsigned *len)
{
    float s[13];
    if (cap < 0x34)
        return 0;
    *len = 0x24;
    getState(inst, s);
    netAnimStonePack(s, out);
    return 1;
}

void stoneNetUnpack(const unsigned char *in, unsigned char *out)       /* @ 0x4ed5f0 */
{
    float s[13];
    netAnimStoneUnpack(in, s);
    memcpy(out, s, sizeof(s));
}

static const float *itemState(NETRING *r, int i, float *tmp)
{
    memcpy(tmp, netRingAt(r, i) + 5, 13 * sizeof(float));
    return tmp;
}

/* @ 0x4ecd30 (0x4eccd0 copies it)  the host's state between items i and i + 1 at t: the newest item's for an i
 * past the last but one; the position and momenta linear, the orientation slerped (0x407aa0) */
static int stateAt(NETRING *r, int i, float t, float *out)
{
    float a[13], b[13], f, g;
    if (r->count < 1)
        return 0;
    if (r->count - 2 < i) {
        itemState(r, r->count - 1, out);
        return 1;
    }
    itemState(r, i, a);
    itemState(r, i + 1, b);
    f = netRingFrac(r, i, t);
    g = 1.0f - f;
    memcpy(out, a, sizeof(a));
    out[0] = f * b[0] + g * a[0];
    out[1] = f * b[1] + g * a[1];
    out[2] = f * b[2] + g * a[2];
    quatSlerp(a + 3, b + 3, f, out + 3);
    out[7] = g * a[7] + f * b[7];
    out[8] = f * b[8] + g * a[8];
    out[9] = f * b[9] + g * a[9];
    out[10] = f * b[10] + g * a[10];
    out[11] = f * b[11] + g * a[11];
    out[12] = f * b[12] + g * a[12];
    return 1;
}

/* @ 0x4ed060  the derivative of a free flight: the velocity and the spin only */
static void derivFree(R3DINST *inst, float dt, float *d)
{
    RBODY *b = &stoneOf(inst)->rb;
    float w[4], q[4];
    (void)dt;
    memset(d, 0, 13 * sizeof(float));
    memcpy(d, b->vel, 12);
    w[0] = 0.0f;
    memcpy(w + 1, b->omega, 12);
    quatMul(w, b->quat, q);
    quatScale(q, 0.5f);
    memcpy(d + 3, q, 16);
}

/* @ 0x4ed020  the body moved on by dt in free flight (0x50dd10 with 0x4ed060) */
static void freeMove(R3DINST *inst, float dt)
{
    float s[13], out[13];
    getState(inst, s);
    integrateBy(inst, s, dt, out, derivFree);
    setState(inst, out);
}

/* @ 0x4ecca0  the state shown now kept with the ring's clock (mark 0x89) */
static void markShown(R3DINST *inst, NETRING *r)
{
    r->mark = 0x89;
    r->markTime = r->clock;
    getState(inst, r->markState);
}

/* @ 0x4ed120  the correction: shown - host for the place and the orientation, 0 for the momenta */
static void corrFrom(NETRING *r, const float *shown, const float *host)
{
    int k;
    for (k = 0; k < 13; k++)
        r->corr[k] = k < 7 ? shown[k] - host[k] : 0.0f;
}

/* @ 0x4ed160  the correction fades: while its place part is within 0.8 every part moves towards 0 at twice its size
 * per second (the place's parts at 0.1 .. 2e6), else it is dropped */
static void corrDecay(NETRING *r, float dt)
{
    float x = r->corr[0], y = r->corr[1], z = r->corr[2], rate;
    int k;
    for (k = 0; k < 13; k++) {
        if (x * x + y * y + z * z <= 0.64000005f) {
            rate = fabsf(r->corr[k]);
            rate = rate + rate;
            if (k < 3) {
                if (0.1f <= rate) {
                    if (2e+06f < rate)
                        rate = 2e+06f;
                } else
                    rate = 0.1f;
            }
            r->corr[k] = (float)moveTowards(r->corr[k], 0.0f, rate, dt);
        } else
            r->corr[k] = 0.0f;
    }
}

/* @ 0x4ed2e0 (sign 1) / 0x4ed220 (sign -1)  the correction added to / taken from the body's state; an orientation
 * shorter than 0.01 becomes the unit matrix's (0x408040) */
static void corrApply(R3DINST *inst, NETRING *r, float sign)
{
    static const float unit[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};     /* 0x55e940 */
    float s[13];
    int k;
    getState(inst, s);
    for (k = 0; k < 13; k++)
        s[k] = sign > 0.0f ? r->corr[k] + s[k] : s[k] - r->corr[k];
    if (quatLength(s + 3) < 0.01f)
        quatFromMatrix(unit, s + 3);
    setState(inst, s);
}

/* @ 0x4ecba0  a client: the host's state at the ring's clock; the jump since the last frame's shown state (at its
 * time, against the host's then) is kept as a correction that fades */
void stoneNetApply(R3DINST *inst, NETRING *r, int i, float dt)
{
    float s[13], h[13];
    int j;
    if (!(1e-06f <= dt) || !stateAt(r, i, r->clock, s))
        return;
    setState(inst, s);
    j = netRingFind(r, r->markTime);
    if (j < 0) {
        markShown(inst, r);
        memset(r->corr, 0, sizeof(r->corr));
        return;
    }
    if (!stateAt(r, j, r->markTime, h))
        return;
    if (r->mark == 0x89)
        corrFrom(r, r->markState, h);
    else
        memset(r->corr, 0, sizeof(r->corr));
    corrDecay(r, dt);
    corrApply(inst, r, 1.0f);
    markShown(inst, r);
}

/* @ 0x4ecef0  a client without an item after the clock: the newest one before it, moved on in free flight to the
 * clock; nothing new: the stone flies on by itself */
void stoneNetLast(R3DINST *inst, NETRING *r, float dt)
{
    float shown[13], host[13], it[13], t;
    int j;
    if (!(1e-06f <= dt))
        return;
    if (r->count < 1 || !r->active || (j = netRingFind(r, r->clock)) < 0) {
        corrApply(inst, r, -1.0f);
        freeMove(inst, dt);
    } else {
        freeMove(inst, dt);
        getState(inst, shown);
        setState(inst, itemState(r, j, it));
        memcpy(&t, netRingAt(r, j), 4);
        if (0.0f < r->clock - t)
            freeMove(inst, r->clock - t);
        getState(inst, host);
        corrFrom(r, shown, host);
    }
    corrDecay(r, dt);
    corrApply(inst, r, 1.0f);
    markShown(inst, r);
}

/* @ 0x4ed4e0  a client's hit on the host's stone: {other class, number (-1, -1 none), 'STON', its number, -1, dP,
 * dL} to everybody (net id 0xe), unless the pair is in the stone's recent hits (under 0.2 s) */
static void stoneNetHitOut(unsigned fromCls, int fromNmb, R3DINST *stone, const float *dP, const float *dL)
{
    unsigned char b[0x2c];
    int v[4];
    float m1 = -1.0f;
    if (fromCls && netObjHitRecent(stone, fromCls, fromNmb))
        return;
    v[0] = fromCls ? (int)fromCls : -1;
    v[1] = fromCls ? fromNmb : -1;
    v[2] = (int)CLS_STONE;
    v[3] = stone->nmb;
    memcpy(b, v, 16);
    memcpy(b + 0x10, &m1, 4);
    memcpy(b + 0x14, dP, 12);
    memcpy(b + 0x20, dL, 12);
    gmNetSend0(NET_TO_ALL, 0xe, b, 0x2c, 0);
}

/* @ 0x4ed3a0  the host: a client's hit {class, number, 'STON', number, -1, dP, dL} on this stone - unless the pair
 * hit it within 0.2 s - wakes it (0x50f2d0) and goes on its body (0x475840); the pair is remembered (0x4ed470) */
static void stoneNetHitIn(R3DINST *inst, const GMNETMSG *m)
{
    STONE *st = stoneOf(inst);
    int v[4];
    float dP[3], dL[3];
    if (!m || !m->data || m->size < 0x2c)
        return;
    memcpy(v, m->data, 16);
    if ((unsigned)v[2] != CLS_STONE || v[3] != inst->nmb)
        return;
    if (netObjHitRecent(inst, (unsigned)v[0], v[1]))
        return;
    st->slowTime = 0.0f;            /* 0x50f2d0 */
    st->slowSpinTime = 0.0f;
    st->restTime = 0.0f;
    memcpy(dP, (const char *)m->data + 0x14, 12);
    memcpy(dL, (const char *)m->data + 0x20, 12);
    rbAddImpulse(&st->rb, dP, dL);
    netObjHitRemember(inst, (unsigned)v[0], v[1]);
    logLevel(5, "STONE: %s hit by a client's car %d: dP %.3f %.3f %.3f\n", inst->name, v[1], dP[0], dP[1], dP[2]);
}

/* the network part of the car-stone response 0x534050 (after the impulses; P0 / L0 the stone's momenta before):
 * the host remembers the pair, a client sends the stone's change to the host */
void stoneNetCarHit(COLLOBJ *stone, int carNmb, const float *P0, const float *L0)
{
    STONEOBJ *so = (STONEOBJ *)stone->data;
    float dP[3], dL[3];
    int k;
    if (gsGetMode() != 7 && gsGetMode() != 8)
        return;
    if (netObjServer(so->inst))
        netObjHitRemember(so->inst, CLS_CARNET, carNmb);
    if (netObjRemote(so->inst)) {
        for (k = 0; k < 3; k++) {
            dP[k] = so->st.rb.P[k] - P0[k];
            dL[k] = so->st.rb.L[k] - L0[k];
        }
        stoneNetHitOut(CLS_CARNET, carNmb, so->inst, dP, dL);
    }
}

/* the Stone's part of 0x534e70: the class's sphere getter and the stone-stone pair (the car-stone pair, pre-filter
 * 0x50ce70 / response 0x534050, is registered by racers.c) */
int stoneCollRegister(void)
{
    return collRegClass(CLS_STONE, stoneCollSpheres) && collRegPair(CLS_STONE, CLS_STONE, NULL, stoneStoneHit);
}
