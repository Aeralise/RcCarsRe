/* The cars' antenna (research\reimpl\wheels_antenna.md section 8, FINDINGS F-A01 / F-A02).
 *  - 0x4ff440 (from 0x4fd150, after the physics reset): the block at car data + 0x5d28, the settings of
 *    Settings\Antenna_Car<n>.ini (0x5003a0), an instance of the prototype Car<n>Antenna (joints jnt3_1 .. 3, the
 *    weighted mesh Antennaa) that is hidden (flag 2) and drawn only by 0x4ff160, the car's own ANTENNA mesh hidden
 *    (flag 4), the chain's start state and the height -> angle table CacheData\car_antenna_Car<n>_H2F.data;
 *  - 0x4fe760 once a frame per car before its sub-steps: the room above a player's antenna (a ray up from its foot)
 *    gives the tip force's angle 0x14c5900 through the table; the sliders are read again;
 *  - 0x4feb40 after every sub-step of the car: points 0 / 1 follow the car (interpolated between the last and the
 *    new car matrix), the chain is stepped in pieces of at most 0.003 s (src\phys\masspts.c, 0x44cc10) with the tip
 *    force 0x4ff3d0; the chain's space has x and z halved; a player's car banks steps under 0.0001 s (+0xdcc);
 *  - 0x4ff160 in the car's draw (0x68, 0x507640) and the instance's bounds callback 0x4ff230: the joints' world
 *    matrices from the chain's frames; the mesh is skinned by 0x44bbe0 (src\r3d\r3dobj.c).
 * The antenna lives only on cars whose LOD is below 0x572c08 (Video / RenderQual 0: none, 1: the main model,
 * 2: also LOD1).
 *
 * Differences from the original (see research\reimpl\compatibility_notes.md, "Antenna"):
 *  - the H2F table is never written: a missing or broken file is replaced by a table made in memory (0x4fffa0), which
 *    the original would save with 0x500240 into CacheData. The game folders are not written by the rebuild.
 * Interim:
 *  - the table made in memory measures the height at the chain's highest point; the original takes the antenna
 *    instance's world box (root + 0x220, through 0x448d50(inst, 2) -> 0x452860, not rebuilt);
 *  - without an instance the original draws white line segments (0x45b050): nothing is drawn here.
 * The LOD passed in is car data + 0x80 (the step) or the view's (the draw), set by racers.c's 0x501d20. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tio.h"
#include "rend.h"
#include "settings.h"
#include "collide.h"
#include "snd.h"
#include "antenna.h"

void mtxMul(const float *a, const float *b, float *out);                /* 0x40c7f0 */
void mtxTranslate(float *m, float x, float y, float z, int mode);       /* 0x40c880 */
void mtxRotY(float *m, float deg, int mode);                            /* 0x40cab0 */
void mtxRotZ(float *m, float deg, int mode);                            /* 0x40cb30 */
int mtxInverse(const float *m, float *out);                             /* 0x40b1f0 */
void mtxInterp(const float *a, const float *b, float t, float *out);    /* 0x4080f0 */
void mtxToEuler(const float *m, float *x, float *y, float *z);          /* 0x4074c0 */

int g_antLod = 1;                   /* 0x572c08 */
static int s_antInit;               /* 0x14c5904: inside 0x4ff440 (no banking, no ray) */
static float s_antAngle;            /* 0x14c5900: the tip force's angle, set per car before its sub-steps */
static float s_antAxis[3];          /* 0x14c58b0: the stepping car's z axis */

static const float s_ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};     /* 0x55e940 */
static const float s_up[3] = {0.0f, 1.0f, 0.0f};        /* 0x55e9a0 */
static const float s_down[3] = {0.0f, -1.0f, 0.0f};     /* 0x55e9d0 */
static const char *const s_carNames[3] = {"Car1", "Car2", "Car3"};      /* 0x56b728 / 0x56b730 / 0x56b738 */

/* ---- helpers ---- */

typedef struct NAMEFIND {
    const char *name;
    R3DOBJ *found;
} NAMEFIND;

static int findName(R3DOBJ *o, void *param)
{
    NAMEFIND *f = (NAMEFIND *)param;
    if (!strcmp(o->name, f->name)) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, findName, param);
}

/* @ 0x4513e0  an object of the tree by its name */
static R3DOBJ *objFindName(R3DOBJ *root, const char *name)
{
    NAMEFIND f;
    f.name = name;
    f.found = NULL;
    if (!root)
        return NULL;
    findName(root, &f);
    return f.found;
}

/* @ 0x500330  the antenna mesh of a tree: "ANTENNA", else "Antennaa" */
static R3DOBJ *antFindMesh(R3DOBJ *root, const char *instName)
{
    R3DOBJ *a = objFindName(root, "ANTENNA"), *b = objFindName(root, "Antennaa");
    if (a) {
        if (b)
            logLevel(5, "antenna: warning: instance \"%s\" has both \"ANTENNA\" and \"Antennaa\" objects\n", instName);
        return a;
    }
    if (!b)
        logLevel(5, "antenna: can't find neither \"Antennaa\" nor \"ANTENNA\" objects in instance \"%s\"\n", instName);
    return b;
}

/* @ 0x44ffc0  the box of an object's vertices (those of its index list + 0x204 when it has one) */
static void objVertBox(const R3DOBJ *o, float *box)
{
    int i, j;
    box[0] = box[1] = box[2] = 3.4028235e38f;           /* 0x411580 */
    box[3] = box[4] = box[5] = -3.4028235e38f;
    if (!o->unk204) {
        for (i = 0; i < o->nVerts; i++)
            for (j = 0; j < 3; j++) {                   /* 0x4115a0 */
                if (o->verts[i][j] < box[j])
                    box[j] = o->verts[i][j];
                if (box[3 + j] < o->verts[i][j])
                    box[3 + j] = o->verts[i][j];
            }
    } else {
        const unsigned short *idx = (const unsigned short *)o->unk204;
        for (i = 0; i < (int)o->unk200; i++)
            for (j = 0; j < 3; j++) {
                if (o->verts[idx[i]][j] < box[j])
                    box[j] = o->verts[idx[i]][j];
                if (box[3 + j] < o->verts[idx[i]][j])
                    box[3 + j] = o->verts[idx[i]][j];
            }
    }
}

/* a point through a matrix (row vector: p * m) */
static void xform(const float *p, const float *m, float *out)
{
    int j;
    for (j = 0; j < 3; j++)
        out[j] = m[j] * p[0] + m[4 + j] * p[1] + m[8 + j] * p[2] + m[12 + j];
}

/* a vector through a matrix's rotation */
static void rotate(const float *v, const float *m, float *out)
{
    int j;
    for (j = 0; j < 3; j++)
        out[j] = v[0] * m[j] + v[1] * m[4 + j] + v[2] * m[8 + j];
}

/* ---- the settings ---- */

/* @ 0x5003a0  the sliders of the antenna's section into the point records (every point gets the same values); run
 * at the creation and every frame from 0x4fe760 */
int antReadSliders(ANTENNA *a)
{
    int v = 0, i;
    float len, mass, stiff, damp, wind, vol, n1;
    if (!setGetInt(a->section, "nPoints", &v)) {        /* (0x404b90(3, section): the section's existence) */
        logLevel(7, "Antenna: Can't find sliders section \"%s\"\n", a->section);
        return 0;
    }
    if (v < 2)                      /* (rebuild: the block has room for ANT_POINTS; the original does not check) */
        v = 2;
    if (v > ANT_POINTS)
        v = ANT_POINTS;
    if (a->nPoints != v)
        a->nPoints = v;
    v = 0;
    setGetInt(a->section, "chainLength", &v);
    len = antSlider(v, 1.0f);
    n1 = (float)(a->nPoints - 1);
    if (n1 * a->segment != len)
        a->segment = len / n1;
    v = 0;
    setGetInt(a->section, "mass", &v);
    mass = antSlider(v, 10.0f);
    v = 0;
    setGetInt(a->section, "stiffness", &v);
    stiff = antSlider(v, 10.0f);
    v = 0;
    setGetInt(a->section, "damping", &v);
    damp = antSlider(v, 10.0f);
    v = 0;
    setGetInt(a->section, "windFriction", &v);
    wind = antSlider(v, 10.0f);
    v = 0;
    setGetInt(a->section, "volume", &v);
    vol = antSlider(v, 10.0f);
    for (i = 0; i < a->nPoints; i++) {
        a->pts[i].mass = mass;
        a->pts[i].stiffness = stiff;
        a->pts[i].damping = damp;
        a->pts[i].windFriction = wind;
        a->pts[i].volume = vol;
    }
    return 1;
}

/* ---- the step ---- */

/* @ 0x4ff3d0 as the solver's callback (0x713e28) */
static int antForceCB(int i, int n, MPOINT *pts, float *out)
{
    (void)pts;
    antTipForce(s_antAngle, s_antAxis, i, n, out);
    return 1;
}

/* @ 0x4feb40  the chain's step for dt of the car's time (after each of the car's sub-steps): 0 when the car has no
 * antenna at its LOD, else 1 */
int antStep(ANTENNA *a, R3DINST *car, int lod, int player, float dt)
{
    float P[3], D[3], M[16], Mt[16], Pt[3], T, h, f, r[3], up[3];
    MSTATE X[ANT_POINTS];
    int n, last;
    if (g_antLod <= lod)
        return 0;
    if (!a)
        return 0;
    if (!s_antInit && player) {
        float t = dt + a->bank;
        if (t < 0.0001f) {
            a->bank = t;
            return 1;
        }
    }
    mtxGetPos(car->matrix, P);
    P[0] = P[0] * 0.5f;
    P[2] = P[2] * 0.5f;
    D[0] = P[0] - a->lastPos[0];
    D[1] = P[1] - a->lastPos[1];
    D[2] = P[2] - a->lastPos[2];
    T = dt + a->bank;
    a->bank = 0.0f;
    memcpy(M, car->matrix, sizeof(M));
    mtxTranslate(M, P[0], P[1], P[2], 0);
    for (;;) {
        h = T < 0.003f ? T : 0.003f;
        T = T - h;
        if (T >= 0.0001f && !(T < 0.003f)) {
            f = (dt - T) / dt;
            Pt[0] = D[0] * f + a->lastPos[0];
            Pt[1] = D[1] * f + a->lastPos[1];
            Pt[2] = D[2] * f + a->lastPos[2];
            mtxInterp(a->lastM, M, f, Mt);
            mtxTranslate(Mt, Pt[0], Pt[1], Pt[2], 0);
        } else {                    /* the last piece, and the one before it: the car's new place */
            if (!(T >= 0.0001f)) {
                h = h + T;
                T = 0.0f;
            }
            Pt[0] = P[0], Pt[1] = P[1], Pt[2] = P[2];
            memcpy(Mt, M, sizeof(Mt));
        }
        n = a->nPoints;
        last = n - 1;
        memcpy(X, a->b, (size_t)n * sizeof(MSTATE));
        X[0].pos[0] = Pt[0], X[0].pos[1] = Pt[1], X[0].pos[2] = Pt[2];
        rotate(a->base, Mt, r);                         /* the foot in the car frame, x and z halved */
        r[0] = r[0] * 0.5f;
        r[2] = r[2] * 0.5f;
        X[0].pos[0] = r[0] + Pt[0];
        X[0].pos[1] = Pt[1] + r[1];
        X[0].pos[2] = Pt[2] + r[2];
        rotate(s_up, Mt, up);                           /* the car's up axis: point 1 a segment along it */
        X[1].pos[0] = up[0] * a->segment + r[0] + Pt[0];
        X[1].pos[1] = up[1] * a->segment + Pt[1] + r[1];
        X[1].pos[2] = up[2] * a->segment + Pt[2] + r[2];
        memcpy(X[0].m, Mt, sizeof(Mt));
        mtxTranslate(Mt, r[0], r[1], r[2], 0);
        mtxRotZ(X[0].m, 90.0f, 1);                      /* its x axis = the car's up */
        /* the last point's force slot of the three states: (0, -100, 0); the solver writes the force anew */
        a->b[last].force[0] = s_down[0] * 100.0f + 0.0f;
        a->b[last].force[1] = s_down[1] * 100.0f + 0.0f;
        a->b[last].force[2] = s_down[2] * 100.0f + 0.0f;
        memcpy(X[last].force, a->b[last].force, sizeof(X[last].force));
        memcpy(a->a[last].force, X[last].force, sizeof(X[last].force));
        g_mpForceCB = antForceCB;
        mtxGetAxisZ(car->matrix, s_antAxis);
        if (!mpStep(a->solver, n, a->pts, a->a, a->b, X, 0, h, 0, h))
            return 0;
        g_mpForceCB = NULL;
        memcpy(a->a, a->b, (size_t)n * sizeof(MSTATE));
        memcpy(a->b, X, (size_t)n * sizeof(MSTATE));
        if (T <= 1e-06f)
            break;
    }
    a->lastPos[0] = P[0], a->lastPos[1] = P[1], a->lastPos[2] = P[2];
    memcpy(a->lastM, M, sizeof(M));
    if (a->inst) {
        float p[3];
        instSetMatrix(a->inst, a->b[0].m, 0);
        mtxGetPos(a->b[0].m, p);
        p[0] = p[0] + p[0];
        p[2] = p[2] + p[2];
        instTranslate(a->inst, p[0], p[1], p[2], 0);
        instMark(a->inst, 8);
    }
    return 1;
}

/* ---- the height -> angle table ---- */

/* @ 0x5000e0  the table's file: "ARAC   1   0ARAC", the count (1 .. 199), per row the angle, the angle again and the
 * height, then "ARAC". Read through the file layer (the Steam release keeps CacheData in RCCars.pack). */
static int antLoadH2F(ANTENNA *a, const char *path)
{
    static const char magic[] = "ARAC   1   0ARAC";     /* 0x572c2c */
    unsigned size = 0;
    unsigned char *buf = (unsigned char *)tioLoadFile(path, &size);
    int n, i;
    if (!buf)
        return 0;
    if (size < 0x14 || memcmp(buf, magic, 0x10)) {
        logErr("\"car_antenna\" has invalid format");
        memFree(buf);
        return 0;
    }
    memcpy(&n, buf + 0x10, 4);
    a->nH2F = n;
    if (n < 1 || n > 199 || size < 0x14 + (unsigned)n * 12 + 4) {
        logErr("\"car_antenna\" file is broken (records number)");
        a->nH2F = 0;
        memFree(buf);
        return 0;
    }
    for (i = 0; i < n; i++) {
        memcpy(&a->h2f[i].angle, buf + 0x14 + i * 12, 4);
        memcpy(&a->h2f[i].angle2, buf + 0x14 + i * 12 + 4, 4);
        memcpy(&a->h2f[i].height, buf + 0x14 + i * 12 + 8, 4);
    }
    if (memcmp(buf + 0x14 + n * 12, "ARAC", 4)) {
        logErr("\"car_antenna\" file is broken (end mark)");
        a->nH2F = 0;
        memFree(buf);
        return 0;
    }
    memFree(buf);
    return 1;
}

/* @ 0x4fffa0  the table made from the chain itself: the antenna settles for 10 s under the full push (pi / 2), then
 * the angle grows by 0.031415924 and the chain is given 10 s each time; a row per angle until the height stops
 * growing. Interim: the height is the chain's highest point above its foot (the original: the instance's world box,
 * see the file header). The original then writes the file (0x500240); the rebuild never does. */
static void antMakeH2F(ANTENNA *a, R3DINST *car)
{
    float t = 10.0f, prev = 0.0f, hgt;
    int i, grows;
    s_antAngle = 1.5707964f;
    do {
        antStep(a, car, -0x7fffffff, 0, 0.01f);
        t = t - 0.01f;
    } while (0.0f < t);
    a->nH2F = 0;
    s_antAngle = 1.5707964f;
    do {
        float foot[3], top;
        antStep(a, car, -0x7fffffff, 0, 10.0f);
        mtxGetPos(a->b[0].m, foot);
        top = a->b[0].pos[1];
        for (i = 1; i < a->nPoints; i++)
            if (top < a->b[i].pos[1])
                top = a->b[i].pos[1];
        hgt = top - foot[1];
        if (a->nH2F < ANT_H2F) {
            a->h2f[a->nH2F].angle = s_antAngle;
            a->h2f[a->nH2F].angle2 = s_antAngle;
            a->h2f[a->nH2F].height = hgt;
            a->nH2F++;
        }
        s_antAngle = s_antAngle + 0.031415924f;
        grows = prev < hgt;
        prev = hgt;
    } while (grows);
}

/* ---- the pre-step ---- */

/* @ 0x4fe760  once a frame per car, before its sub-steps: for a player's car the room above the antenna's foot (a
 * ray up, as long as the table's last height + 0.1) picks the tip force's angle from the table; any other car
 * leaves the angle as the last player's car set it. The same ray drives the scratch sound of a player's antenna
 * (speedKmh: the car's speed 0x50b810). Then the sliders are read again. */
int antPreStep(ANTENNA *a, R3DINST *car, int lod, int player, float speedKmh, float light)
{
    int v = 0;
    if (g_antLod <= lod || !a)
        return 0;
    if (s_antInit || !player) {
        a->clearance = 2000000.0f;
    } else {
        float o[3], h;
        COLLHIT hit;
        mtxGetPos(a->b[0].m, o);
        o[0] = o[0] + o[0];
        o[2] = o[2] + o[2];
        memset(&hit, 0, sizeof(hit));
        SNDCHAN *ch = a->inst ? a->inst->snd[0] : NULL;     /* the antenna instance's channel `AntennaSnd` */
        int was = sndChannelCurrent(ch);
        if (a->nH2F > 0 &&
            collRay(g_scene, o, s_up, a->h2f[a->nH2F - 1].height + 0.1f, COLLQ_NO_INST, &hit)) {
            a->clearance = hit.dist;
            /* the scratch: while the ray hits and the car is faster than 1 km/h (0x50b810) the loop
             * `Antenna_scratch` plays at (speed - 1) * 0.44117647 - 15 dB, 0 dB above 35 km/h; else it is
             * stopped (through its fade-out of 350 ms) */
            if (ch) {
                if (speedKmh <= 1.0f) {
                    sndChannelPlay(ch, -1);
                } else {
                    SNDENTRY *e = sndChannelSound(ch, 0);
                    if (e)
                        e->volume = speedKmh < 1.0f ? -15.0f
                                    : speedKmh <= 35.0f ? (speedKmh - 1.0f) * 0.44117647f - 15.0f : 0.0f;
                    sndChannelPlay(ch, 0);
                }
            }
        } else {
            a->clearance = 2000000.0f;
            if (ch)
                sndChannelPlay(ch, -1);
        }
        if (ch && (sndChannelCurrent(ch) >= 0) != (was >= 0))      /* (rebuild only: the log) */
            logLevel(5, "ANTENNA: %s scratch %s (%.1f km/h, room above %.3f)\n", car->name,
                     sndChannelCurrent(ch) >= 0 ? "on" : "off", speedKmh, a->clearance);
        h = a->clearance - a->segment;
        a->clearance = h;
        if (h < 0.0f)
            h = 0.0f;
        else if (h > 0.46666667f)
            h = 0.46666667f;
        h = h + a->segment;
        a->clearance = h;
        if (a->nH2F > 0)
            s_antAngle = antH2FAngle(a->h2f, a->nH2F, h);
    }
    /* with Video / VIDEO_Light the antenna's objects take the car's light value as a grey (0x4fea81: car data
     * + 0xe824 x 255 truncated, at most 0xff; 0x451390 and the colour buffers 0x457190(.., 0x20)) */
    if (cfgGetInt("Video", "VIDEO_Light", &v) && v && a->inst && a->inst->root) {
        unsigned g = (unsigned)(int)((double)light * 255.0);
        if ((int)g > 0xff)
            g = 0xff;
        g &= 0xff;
        objSetColor(a->inst->root, ((g | 0xffffff00u) << 8 | g) << 8 | g);
        rendObjMark(a->inst->root, 0x20);
    }
    if (!antReadSliders(a)) {
        logErr("Aantenna: can't read sliders");
        return 0;
    }
    return 1;
}

/* ---- drawing ---- */

/* @ 0x4ff230  the antenna instance's bounds callback (+0xd0): the joints' world matrices are the frames of the
 * chain's points 1 .. n - 1, placed at the points 0 .. n - 2 (the foot un-halved, the rest as far from it as in
 * the chain's space); their local matrices follow, turned by the rest matrix's y angle; then the instance's
 * weighted mesh is skinned (0x44bbb0) and the world matrices are kept (update bit 4 cleared) */
static int antPoseJoints(R3DINST *inst, void *data)
{
    ANTENNA *a = (ANTENNA *)inst->drawData;             /* instance + 0xdc */
    int k;
    (void)data;
    if (!a)
        return 1;
    objUpdateWorld(inst->root, NULL);
    for (k = 0; k < a->nPoints - 1 && k < 3; k++) {     /* (the block holds three joints, 0x4ff7bf) */
        R3DOBJ *j = a->joint[k];
        float x, y, z, inv[16], ex, ey, ez;
        memcpy(j->world, a->b[k + 1].m, sizeof(j->world));
        x = a->b[k].pos[0];
        y = a->b[k].pos[1];
        z = a->b[k].pos[2];
        if (k > 0) {
            x = (a->b[k].pos[0] - a->b[0].pos[0]) + (a->b[0].pos[0] + a->b[0].pos[0]);
            z = (a->b[k].pos[2] - a->b[0].pos[2]) + (a->b[0].pos[2] + a->b[0].pos[2]);
        } else {
            x = x + x;
            z = z + z;
        }
        mtxTranslate(j->world, x, y, z, 0);
        if (j->parent) {
            mtxInverse(j->parent->world, inv);
            mtxMul(j->world, inv, j->local);
        }
        mtxToEuler(a->jointRest[k], &ex, &ey, &ez);
        mtxRotY(j->local, ey, 1);
    }
    instBounds(inst);
    inst->update &= ~4u;
    return 1;
}

/* @ 0x4ff160  the antenna in a view: the instance un-hidden, drawn (0x459cd0) and hidden again */
int antDraw(ANTENNA *a)
{
    if (!a)
        return 1;
    if (!a->inst)                   /* Interim: the original's white line segments (0x45b050) */
        return 1;
    a->inst->flags &= ~2u;
    rendInstDraw(a->inst, NULL);
    a->inst->flags |= 2;
    return 1;
}

/* ---- creation ---- */

/* @ 0x4fff20  (the antenna's instance stays with the scene) */
void antFree(ANTENNA *a)
{
    if (!a)
        return;
    memFree(a->joint);
    memFree(a->jointRest);
    if (a->inst) {
        a->inst->drawData = NULL;
        a->inst->drawCB = NULL;
        a->inst->boundsCB = NULL;   /* (rebuild: the callback reads the freed block otherwise) */
    }
    mpFree(a->solver);
    memFree(a);
}

/* @ 0x4ff440 */
ANTENNA *antInit(R3DINST *car, R3DINST *const *lods, int model, int mode, int player)
{
    ANTENNA *a;
    R3DPROTO *proto;
    R3DOBJ *mesh = NULL, *own;
    char name[100], file[64], path[MAX_PATH];
    int qual = 1, chain = 0, i, k;
    float len;
    (void)player;
    logLevel(5, "Init Antenna...\n");
    if (cfgGetInt("Video", "RenderQual", &qual)) {
        if (qual == 0)
            g_antLod = -1;
        else if (qual == 1)
            g_antLod = 0;
        else if (qual == 2)
            g_antLod = 1;
    }
    s_antInit = 1;
    if (model < 0 || model > 2) {
        logLevel(5, "Antenna: Can't associate animation with instance \"%s\"\n", car->name);
        return NULL;
    }
    if (!(a = (ANTENNA *)memCalloc(1, sizeof(ANTENNA))))
        return NULL;
    strcpy(a->section, "Antenna_");
    strcat(a->section, s_carNames[model]);
    if (!antReadSliders(a))
        goto fail;
    mtxGetPos(car->matrix, a->lastPos);
    a->lastPos[0] = a->lastPos[0] * 0.5f;
    a->lastPos[2] = a->lastPos[2] * 0.5f;
    memcpy(a->lastM, car->matrix, sizeof(a->lastM));
    mtxTranslate(a->lastM, a->lastPos[0], a->lastPos[1], a->lastPos[2], 0);
    setGetInt(a->section, "chainLength", &chain);
    strcpy(name, s_carNames[model]);
    strcat(name, "Antenna");
    if (!(proto = gmLoadProto(NULL, g_scene, name))) {
        logLevel(5, "Antenna: Can't find antenna prototype for instance \"%s\"\n", car->name);
        goto fail;
    }
    a->inst = instCreate(g_scene, proto, NULL);
    if (!a->inst) {
        logLevel(5, "Can't create antenna instance for \"%s\"\n", car->name);
        logLevel(5, "Using default white line strip instead\n");
    } else {
        logLevel(5, "Antenna for instance \"%s\" has been created\n", car->name);
        a->inst->flags |= 2;
        sndChannelSetAmbient(a->inst->snd[0], 0);   /* (modern Lua rc.levelAmbient: the car's own sound) */
        a->joint = (R3DOBJ **)memCalloc((size_t)(a->nPoints - 1 > 3 ? a->nPoints - 1 : 3), sizeof(R3DOBJ *));
        a->jointRest = (float (*)[16])memCalloc((size_t)(a->nPoints - 1 > 3 ? a->nPoints - 1 : 3), 0x40);
        if (!a->joint || !a->jointRest) {
            logLevel(1, "Antenna: Not enought memory for skeleton\n");
            goto fail;
        }
        for (k = 0; k < 3; k++) {
            char jn[16];
            _snprintf(jn, sizeof(jn), "jnt3_%d", k + 1);
            jn[sizeof(jn) - 1] = 0;
            if (!(a->joint[k] = objFindName(a->inst->root, jn))) {
                logLevel(1, "Antenna: Can't find chain \"%s\" for instance \"%s\"\n", jn, a->inst->name);
                goto fail;
            }
            memcpy(a->jointRest[k], a->joint[k]->local, 0x40);
        }
        /* the car's own antenna mesh is hidden while antennas are on, and that of each LOD instance below 0x572c08
         * (0x4ff7e2 .. 0x4ff84a: car data + 0xe718 + i * 4, i < 0x572c08) */
        mesh = antFindMesh(car->root, car->name);
        if (mesh && g_antLod >= 0 && mode != 4)
            mesh->flags |= 4;
        for (i = 0; lods && i < g_antLod && i < 3; i++) {
            R3DOBJ *lm = lods[i] ? antFindMesh(lods[i]->root, lods[i]->name) : NULL;
            if (lm && mode != 4)
                lm->flags |= 4;
        }
        own = antFindMesh(a->inst->root, a->inst->name);
        if (own) {
            own->flags |= 0x800;
            rendObjMark(own, 0xffffffffu);
        }
        instSetBoundsCB(a->inst, antPoseJoints, NULL);
        a->inst->drawData = a;
    }
    len = antSlider(chain, 1.0f);
    a->segment = len / (float)(a->nPoints - 1);
    if (!mesh) {                    /* the foot without a mesh to take it from */
        a->base[0] = -0.03f;
        a->base[1] = 0.204f;
        a->base[2] = -0.195f;
    } else {                        /* a corner of the mesh's box (max x, min y, max z) in the car's frame */
        float box[6], p[3], w[3], inv[16];
        objUpdateWorld(car->root, NULL);
        objVertBox(mesh, box);
        p[0] = box[3], p[1] = box[1], p[2] = box[5];
        xform(p, mesh->world, w);
        mtxInverse(car->root->world, inv);
        xform(w, inv, a->base);
    }
    for (i = 0; i < a->nPoints; i++) {
        MSTATE *b = &a->b[i];
        memcpy(a->pts[i].rest, s_ident, sizeof(s_ident));
        if (i == 0)
            mtxRotZ(a->pts[0].rest, 90.0f, 2);
        if (i < 2)
            a->pts[i].flags |= MPF_KINEMATIC;
        b->acc[0] = b->acc[1] = b->acc[2] = 0.0f;
        b->force[0] = b->force[1] = b->force[2] = 0.0f;
        b->vel[0] = b->vel[1] = b->vel[2] = 0.0f;
        if (i == 0) {
            float r[3];
            mtxGetPos(car->matrix, b->pos);
            b->pos[0] = b->pos[0] * 0.5f;
            b->pos[2] = b->pos[2] * 0.5f;
            rotate(a->base, car->root->world, r);
            r[2] = r[2] * 0.5f;
            b->pos[0] = r[0] * 0.5f + b->pos[0];
            b->pos[1] = r[1] + b->pos[1];
            b->pos[2] = r[2] + b->pos[2];
        } else {
            b->pos[0] = a->b[i - 1].pos[0];
            b->pos[1] = a->b[i - 1].pos[1];
            b->pos[2] = a->b[i - 1].pos[2];
            b->pos[1] = b->pos[1] + a->segment;
        }
        memcpy(b->m, s_ident, sizeof(s_ident));
        memcpy(&a->a[i], b, sizeof(MSTATE));
    }
    mpFrames(a->b[0].m, a->nPoints, a->pts, a->b);
    mpFrames(a->a[0].m, a->nPoints, a->pts, a->a);
    if (!(a->solver = mpCreate(a->nPoints)))
        goto fail;
    if (a->inst) {
        _snprintf(file, sizeof(file), "car_antenna_%s_H2F.data", s_carNames[model]);
        file[sizeof(file) - 1] = 0;
        pathMake("CacheData", file, path);
        if (!antLoadH2F(a, path)) {
            /* the original makes the table and writes it to the file (0x500240); here it is made in memory only */
            logErr("Antenna: unable to find/load file \"%s\": the table is made in memory (not written)", path);
            antMakeH2F(a, car);
            logLevel(5, "Antenna: H2F table of %i rows made in memory\n", a->nH2F);
        }
    }
    s_antInit = 0;
    if (a->inst) {
        instMark(a->inst, 8);
        instUpdate(a->inst, 8);
    }
    if (a->nH2F > 0)
        s_antAngle = a->h2f[a->nH2F - 1].angle;
    /* the step tests car data + 0x80, still 0 here (the car data is zeroed by 0x4fce50's 0x402ab0 and 0x501d20 runs
     * only from the first frame's 0x67): with RenderQual 1 (0x572c08 = 0) the original skips this step */
    antStep(a, car, 0, 0, 0.01f);
    if (a->inst)
        instUpdate(a->inst, 8);
    return a;
fail:
    s_antInit = 0;                  /* (rebuild: the original leaves the flag set on its error returns) */
    if (a->inst)
        instDestroy(g_scene, a->inst);
    a->inst = NULL;
    antFree(a);
    return NULL;
}
