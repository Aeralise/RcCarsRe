/* The periscopes (not in the PC original; added 2026-12-04 for the extension mod's converted PS2 SIBERIA): the PS2
 * Smash Cars' per::OBJ_PERISCOPE (SLES_518.00, ported from the disassembly: _AIProcess 0x2bc310,
 * AnimItemProcess_ExeBefore 0x2bc7d0, OnImpact 0x2bc5c0, GetBoundSphere 0x2bc5f0; research\ps2\ps2_format.md "The
 * periscope"). The converted model is a Stone (the PC can made heavy, research\ps2\build_ps2_props.py) named
 * Periscope_ps2_<n>, whose vertex frames (vanim.c) hold two clips: 0 the PS2 sequence 'default' (it rises 1.36 m
 * out of its pit and opens), 1 the same backwards. Each one (the PS2's states 1 / 2):
 *   WAIT (down): its 8 s rest runs out, then a car nearer than 8 m (and not within 0.8 m), measured level -> UP.
 *   UP: the clip 0 once, held; while the nearest car is 0.8 .. 10 m away it turns to it by at most 20 degrees a
 *       second (r3dClampVector_A; under 0.1 degrees at once); else -> WAIT with the 8 s rest, the clip 1 once.
 *   A car's hit while UP -> WAIT with the 8 s rest (OnImpact).
 * It collides only while it is out of the ground (the PS2: only while its anim item is the 'default' one - rising,
 * up or sinking): stone.c asks periscopeHidden for its spheres. The distances are the SIBERIA records' own (all
 * five hold 8 / 10 / 0.8) and the PS2 class's constants.
 * Its collision: the PS2's two 0.3 m spheres on the head's node (periscopeSpheres, 2026-12-04; before: the Stone's
 * of the model's box). Not ported: the PS2's state 0 (no AI while no camera is within 30 m - a saving) and the 0.5
 * at its second anim item + 0x44 (meaning not known).
 * A network game: with the added sync (src\modern\netsync.c) the host's decide - it sends each one's state and
 * direction when the state changes (guaranteed) and 5 times a second while it turns; a client runs no AI, plays
 * what arrives and tells the host when its own car hits one. Without it each machine drives its own. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "collreg.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "racers.h"
#include "stone.h"
#include "vanim.h"
#include "periscope.h"
#include "netsync.h"

#define PERI_MAX    16
#define PERI_NAME   "Periscope_ps2"
#define PERI_NEAR   8.0f            /* the record's + 0x20: it rises under this */
#define PERI_FAR    10.0f           /* + 0x24: it sinks over this */
#define PERI_MIN    0.8f            /* + 0x28: and under this */
#define PERI_REST   8.0f            /* s down before it may rise again */
#define PERI_TURN   20.0f           /* degrees a second */
#define CLS_STONE   GMP_FOURCC('S', 'T', 'O', 'N')

enum { PERI_WAIT = 1, PERI_UP = 2 };

typedef struct PERI {
    R3DINST *inst;
    int state;
    float rest;                     /* WAIT: what is left of the 8 s */
    float sink;                     /* WAIT: what is left of the sinking (it still collides) */
    float dir[2];                   /* where it looks (x, z) */
    float len;                      /* the clips' length in seconds */
    int clip;                       /* the clip playing: 0 the rise, 1 the sinking (its last frame held after) */
    float clipT;                    /* the time in it */
    int sentState;                  /* the host: what the clients were told last */
    float sentDir[2], sendIn;
} PERI;

static PERI s_peri[PERI_MAX];
static int s_count, s_scanned;

void periscopeMapStart(void)
{
    s_count = 0, s_scanned = 0;
}

void periscopeMapEnd(void)
{
    s_count = 0, s_scanned = 0;
}

static PERI *periOf(const R3DINST *inst)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (s_peri[i].inst == inst)
            return &s_peri[i];
    return NULL;
}

int periscopeHidden(const R3DINST *inst)
{
    const PERI *p = s_count ? periOf(inst) : NULL;
    return p && p->state == PERI_WAIT && p->sink <= 0.0f;
}

/* the head's two collision spheres (the PS2's GetSpheresInfo 0x2bc6a0: 0.3 m at the node periscop_base_SCL$'s origin
 * and 0.4 m up its Y axis, while the periscope is out): the node's height in the instance's space follows the clip -
 * the PS2 'default' lifts it from -1.165 to +0.159 m in its first 0.33 s and holds it (research\ps2 ps2skin, the
 * SIBERIA model), the instance's model is 0.099 m lower (the converter's rest bottom, ps2prop2sb.py ORIGIN); the
 * sinking clip is the same backwards. 1 when inst is a periscope (n spheres given, 0 while it is down). */
#define PERI_HEAD_DOWN  (-1.165f - 0.099f)
#define PERI_HEAD_UP    (0.159f - 0.099f)
#define PERI_HEAD_RISE  0.333f
int periscopeSpheres(const R3DINST *inst, const float *m, int *n, float (*s)[4])
{
    const PERI *p = s_count ? periOf(inst) : NULL;
    float t, y;
    int k;
    if (!p)
        return 0;
    *n = 0;
    if (p->state == PERI_WAIT && p->sink <= 0.0f)
        return 1;
    t = p->clip ? p->len - p->clipT : p->clipT;     /* (the sinking: the rise backwards) */
    t = t < 0.0f ? 0.0f : t > PERI_HEAD_RISE ? 1.0f : t / PERI_HEAD_RISE;
    y = PERI_HEAD_DOWN + (PERI_HEAD_UP - PERI_HEAD_DOWN) * t;
    for (k = 0; k < 2; k++, y += 0.4f) {
        s[k][0] = m[12] + y * m[4];
        s[k][1] = m[13] + y * m[5];
        s[k][2] = m[14] + y * m[6];
        s[k][3] = 0.3f;
    }
    *n = 2;
    return 1;
}

static void sinkNow(PERI *p)
{
    p->state = PERI_WAIT, p->rest = PERI_REST, p->sink = p->len;
    p->clip = 1, p->clipT = 0.0f;
    vanimInstClipOnce(p->inst, 1, 0);
}

void periscopeHit(const R3DINST *inst)
{
    PERI *p = s_count ? periOf(inst) : NULL;
    if (p && p->state == PERI_UP) {
        if (netSyncClient()) {      /* (the host's decides: told of the hit) */
            netSyncHit(NS_CLS_PERI, inst->nmb);
            return;
        }
        logLevel(5, "PERISCOPE: %s hit by a car, it sinks\n", inst->name);
        sinkNow(p);
    }
}

static PERI *periByNmb(int nmb)
{
    int i;
    for (i = 0; i < s_count; i++)
        if ((unsigned short)s_peri[i].inst->nmb == (unsigned short)nmb)
            return &s_peri[i];
    return NULL;
}

/* the host (netsync.c): a client's own car hit the periscope */
void periscopeNetHit(int nmb)
{
    PERI *p = s_count ? periByNmb(nmb) : NULL;
    if (p)
        periscopeHit(p->inst);
}

/* a client (netsync.c): the host's state of a periscope {u8 state, float dir x, float dir z} */
void periscopeNet(int nmb, const unsigned char *data, int len)
{
    PERI *p = s_count ? periByNmb(nmb) : NULL;
    float d[2];
    if (!p || len < 9 || !netSyncClient())
        return;
    memcpy(d, data + 1, 8);
    if (data[0] == PERI_UP && p->state != PERI_UP) {
        p->state = PERI_UP;
        p->clip = 0, p->clipT = 0.0f;
        vanimInstClipOnce(p->inst, 0, 0);
        logLevel(5, "PERISCOPE: %s rises (the host's)\n", p->inst->name);
    } else if (data[0] == PERI_WAIT && p->state == PERI_UP) {
        logLevel(5, "PERISCOPE: %s sinks (the host's)\n", p->inst->name);
        sinkNow(p);
    }
    if (d[0] * d[0] + d[1] * d[1] > 0.9f && d[0] * d[0] + d[1] * d[1] < 1.1f &&
        (fabsf(d[0] - p->dir[0]) > 1e-4f || fabsf(d[1] - p->dir[1]) > 1e-4f)) {
        p->dir[0] = d[0], p->dir[1] = d[1];
        stoneFace(p->inst, d[0], d[1]);
    }
}

/* the host: a periscope's state to the clients - a change at once, guaranteed; its turning 5 times a second */
static void tell(PERI *p, float dt)
{
    unsigned char b[9];
    int moved = fabsf(p->dir[0] - p->sentDir[0]) > 1e-4f || fabsf(p->dir[1] - p->sentDir[1]) > 1e-4f;
    p->sendIn -= dt;
    if (p->state == p->sentState && (!moved || p->sendIn > 0.0f))
        return;
    b[0] = (unsigned char)p->state;
    memcpy(b + 1, p->dir, 8);
    if (p->state != p->sentState)
        netSyncEvent(NS_CLS_PERI, p->inst->nmb, b, 9);
    else
        netSyncState(NS_CLS_PERI, p->inst->nmb, b, 9);
    p->sentState = p->state;
    p->sentDir[0] = p->dir[0], p->sentDir[1] = p->dir[1];
    p->sendIn = 0.2f;
}

/* the scene's periscopes (once a map, at the first frame: the level's instances stand by then) */
static void scan(void)
{
    R3DINST *i;
    s_count = 0;
    for (i = g_scene->list; i && s_count < PERI_MAX; i = i->older) {
        PERI *p = &s_peri[s_count];
        float l;
        if (i->clsId != CLS_STONE || !i->data || _strnicmp(i->name, PERI_NAME, sizeof(PERI_NAME) - 1))
            continue;
        memset(p, 0, sizeof(*p));
        p->inst = i;
        if ((p->len = vanimInstClipOnce(i, 1, 1)) <= 0.0f) {    /* (down at once; an older mod's model has no clips) */
            logMsg("PERISCOPE: %s has no rise / sink clips (an older extension mod): it is left as it is", i->name);
            continue;
        }
        p->state = PERI_WAIT;
        p->clip = 1, p->clipT = p->len;
        p->dir[0] = i->matrix[8], p->dir[1] = i->matrix[10];
        l = sqrtf(p->dir[0] * p->dir[0] + p->dir[1] * p->dir[1]);
        if (l < 1e-4f)
            p->dir[0] = 0.0f, p->dir[1] = 1.0f;
        else
            p->dir[0] /= l, p->dir[1] /= l;
        s_count++;
    }
    if (s_count)
        logMsg("PERISCOPE: %i on the level (they rise for a car within %.0f m, sink beyond %.0f m)", s_count,
               (double)PERI_NEAR, (double)PERI_FAR);
}

/* the instances still in the scene (a map's end without its message would leave dead pointers) */
static int alive(void)
{
    R3DINST *i;
    int n = 0;
    for (i = g_scene->list; i; i = i->older)
        if (i->clsId == CLS_STONE && periOf(i))
            n++;
    return n == s_count;
}

static void step(PERI *p, float dt)
{
    const float *pos = p->inst->matrix + 12, *m;
    float d2 = 0.0f, to[2] = {0.0f, 0.0f};
    int i, found = 0;
    for (i = 0; i < 32; i++) {      /* the nearest car, measured level (GetNearestEnemyFromPos 0x2bdc10) */
        float dx, dz, d;
        if (!racerCar(i, &m, NULL, NULL, NULL) || !m)
            continue;
        dx = m[12] - pos[0], dz = m[14] - pos[2];
        d = dx * dx + dz * dz;
        if (!found || d < d2)
            d2 = d, to[0] = dx, to[1] = dz, found = 1;
    }
    if (p->state == PERI_WAIT) {
        if (p->sink > 0.0f)
            p->sink -= dt;
        p->rest -= dt;
        if (p->rest < 1e-6f && found && d2 < PERI_NEAR * PERI_NEAR && !(d2 <= PERI_MIN * PERI_MIN)) {
            p->state = PERI_UP;
            p->clip = 0, p->clipT = 0.0f;
            vanimInstClipOnce(p->inst, 0, 0);
            logLevel(5, "PERISCOPE: %s rises (a car at %.1f m)\n", p->inst->name, sqrt((double)d2));
        }
        return;
    }
    if (found && !(d2 < PERI_MIN * PERI_MIN) && d2 <= PERI_FAR * PERI_FAR) {
        /* it turns to the car: by at most PERI_TURN degrees a second, the last 0.1 degrees at once */
        float l = sqrtf(d2), c, s, ang, lim = PERI_TURN * dt * 0.01745329f, cr;
        if (l < 1e-4f)
            return;
        to[0] /= l, to[1] /= l;
        c = p->dir[0] * to[0] + p->dir[1] * to[1];
        c = c > 1.0f ? 1.0f : c < -1.0f ? -1.0f : c;
        ang = acosf(c);
        if (ang < 0.1f * 0.01745329f)
            return;
        if (ang <= lim)
            p->dir[0] = to[0], p->dir[1] = to[1];
        else {
            cr = p->dir[1] * to[0] - p->dir[0] * to[1];     /* which way round */
            ang = cr >= 0.0f ? lim : -lim;
            c = cosf(ang), s = sinf(ang);
            to[0] = p->dir[0] * c + p->dir[1] * s;
            to[1] = p->dir[1] * c - p->dir[0] * s;
            l = sqrtf(to[0] * to[0] + to[1] * to[1]);
            p->dir[0] = to[0] / l, p->dir[1] = to[1] / l;
        }
        stoneFace(p->inst, p->dir[0], p->dir[1]);
    } else {
        logLevel(5, "PERISCOPE: %s sinks (the car at %.1f m)\n", p->inst->name, found ? sqrt((double)d2) : -1.0);
        sinkNow(p);
    }
}

void periscopeFrame(float dt)
{
    int i;
    if (!g_scene) {
        s_count = 0;
        return;
    }
    if (!s_scanned) {
        s_scanned = 1;
        scan();
    }
    if (!s_count)
        return;
    if (!alive()) {
        s_count = 0;
        return;
    }
    if (dt > 0.1f)
        dt = 0.1f;
    if (!(dt > 0.0f))
        return;
    for (i = 0; i < s_count; i++)   /* (the clips' clock, for the head's spheres) */
        if (s_peri[i].clipT < s_peri[i].len)
            s_peri[i].clipT += dt;
    if (netSyncClient()) {          /* (the host's decide, periscopeNet: only the sinking's time runs here) */
        for (i = 0; i < s_count; i++)
            if (s_peri[i].state == PERI_WAIT && s_peri[i].sink > 0.0f)
                s_peri[i].sink -= dt;
        return;
    }
    for (i = 0; i < s_count; i++) {
        step(&s_peri[i], dt);
        if (netSyncHost())
            tell(&s_peri[i], dt);
    }
}
