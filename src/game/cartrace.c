/* The tyre traces behind the cars (0x52f1c0 - 0x530250; config VIDEO / VIDEO_WheelTrace, sliders `car_trace`;
 * research\reimpl\car_effects.md section 3). Per car a block (car data + 0x5d40 -> + 0) with the four tyre textures
 * t_halfdry_tire2_1 .. 4 and a ring buffer of strip points per wheel. Every frame (0x52f310, from the hub's
 * 0x531b90) each fed wheel ages its points and, while it rolls on a marking surface, lays a new one; every view
 * draws the strips as quads through the sorted polygon queue (0x52f3c0 from the hub's 0x531c20).
 *
 * The sliders (0x530250, values through 0x532580 with the default 1 for a missing key): timeLife 60 / 1 s,
 * scaleCoeff 328 / 100 (the texture's v per metre), maxLen / 100 and maxHeight / 1000. Settings\car_trace.ini has
 * the key "maxLen" twice (100, then 90) and no "maxHeight": the variables are made by name in the file's order
 * (0x487960 -> 0x4043a0 -> 0x404be0 finds or creates), so the second value stays: maxLen = 0.9; maxHeight is
 * created by 0x532580 itself with its default 1 (0x4043a0 + 0x404700(var, 1)): 1 / 1000 = 0.001. So a point that
 * keeps the strip's last point within 1 mm of the straight line moves that point (up to 0.9 m long pieces); a
 * bend adds a point.
 *
 * Interim: the hit mesh's `CONSTR` test and the face normal are read from the rebuild's hit record (0x455730 /
 * 0x455480); "a player's car" is the rebuild's racers' (no second player). The original's unused copies of the
 * material (0x165c918 ..) are not kept. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "snow.h"
#include "weather.h"
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "rend.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "collide.h"
#include "carphys.h"
#include "carsfx.h"
#include "r3d_camera.h"
#ifdef RC_NATIVE_RENDER
#include "modern.h"
#include "material.h"
#include "d3d8emu.h"
#include "nveg.h"
#include "nrtread.h"
#include "ngndblend.h"
#endif

void mtxGetPos(const float *m, float *out);                         /* 0x40cbb0 */
void mtxGetAxisZ(const float *m, float *out);                       /* 0x40cbf0 */

static float s_timeLife = 1.0f;     /* 0x5764e4 */
static float s_maxLen = 1.0f;       /* 0x5764e8 */
static float s_maxHeight = 1.0f;    /* 0x5764ec */
static float s_scaleCoeff = 1.0f;   /* 0x5764f0 */
static float s_bias;                /* 0x165ca84 the quads' rising y offset, from 0 for every car and view */
static int s_logged;
#ifdef RC_NATIVE_RENDER
static const TRACEBLOCK *s_clockOf; /* (native renderer DepthTracks) the car whose frames drive the prints' clock */
#endif
static const float s_tyreWidth[4] = {0.95f, 1.07f, 1.25f, 1.35f};  /* 0x573c20 (0x50bf50; as carpose.c) */

/* @ 0x530250 */
void traceLoadSettings(int reload)
{
    s_timeLife = sfxSlider(reload, "car_trace", "timeLife", 1, 1.0f);
    s_maxLen = sfxSlider(reload, "car_trace", "maxLen", 1, 100.0f);
    s_scaleCoeff = sfxSlider(reload, "car_trace", "scaleCoeff", 1, 100.0f);
    s_maxHeight = sfxSlider(reload, "car_trace", "maxHeight", 1, 1000.0f);
}

/* @ 0x52f1c0  the block of a car: nothing with VIDEO / VIDEO_WheelTrace 0; the buffers' capacities 0x20 (wheels
 * 0, 1) / 0x30, halved for a car that is not a player's; the four textures (one missing: the original returns 0
 * and keeps the block; here the block is dropped) */
TRACEBLOCK *traceCreate(const CARPHYS *c, int player)
{
    TRACEBLOCK *b;
    int v = 0, i;
    (void)c;
    if (cfgGetInt("VIDEO", "VIDEO_WheelTrace", &v) && v == 0)
        return NULL;
    b = (TRACEBLOCK *)memCalloc(1, sizeof(TRACEBLOCK));
    if (!b)
        return NULL;
    for (i = 0; i < 6; i++) {
        TRACEHDR *h = &b->buf[i].h;
        h->cap = i == 0 || i == 1 ? 0x20 : 0x30;
        if (!player)
            h->cap = h->cap / 2;
        h->oldest = 0;
        h->newest = -1;
        h->active = 0;
    }
    for (i = 0; i < 4; i++) {
        char name[0x40];
        sprintf(name, "t_halfdry_tire2_%d", i + 1);
        b->tex[i] = texFind(name);
        if (!b->tex[i]) {
            logLevel(5, "TRACE: texture %s not found, no tyre traces\n", name);
            memFree(b);
            return NULL;
        }
    }
#ifdef RC_NATIVE_RENDER
    if (player) {
        matStrawScan();
        matScanLevel();             /* (a test aid, off unless RCCARSRE_MATSCAN is set) */
    }
#endif
    traceLoadSettings(1);
    if (!s_logged) {                /* rebuild only */
        s_logged = 1;
        logLevel(5, "TRACE: timeLife %.1f s, maxLen %.3f, maxHeight %.4f, scaleCoeff %.2f (car_trace)\n", s_timeLife,
                 s_maxLen, s_maxHeight, s_scaleCoeff);
    }
    return b;
}

#ifdef RC_NATIVE_RENDER
/* (native renderer DepthTracks, not in the original) "Race again" (0x27e) does not unload the level, and the original's flat
 * tracks (60 s) stay over it; the deep ones, minutes long in the snow, would be the last race's: all are taken away */
void traceRaceReset(TRACEBLOCK *b)
{
    int i;
    if (!b || !g_modern.depthTracks || !g_modern.materials)
        return;
    for (i = 0; i < 6; i++) {
        b->buf[i].h.oldest = 0;
        b->buf[i].h.newest = -1;
        b->buf[i].h.active = 0;
        b->buf[i].last.ok = 0;
        b->buf[i].last.push = 0.0f;
        b->buf[i].carry.load = 0.0f;
    }
    d8RutReset();
}
#endif

/* @ 0x52f440 */
void traceDestroy(TRACEBLOCK *b)
{
#ifdef RC_NATIVE_RENDER
    if (b && b == s_clockOf) {
        s_clockOf = NULL;
        d8RutReset();
    }
#endif
    if (b)
        memFree(b);
}

/* @ 0x52fb00  the newest segment's values; prev (-1 none): the segment the strip's length is counted from */
static void segSet(TRACEBUF *buf, const float *point, const float *normal, const float *side, float strength,
                   int fwd, TEXTURE *tex, int prev, float width)
{
    TRACESEG *s = &buf->seg[buf->h.newest];
    float half;
    s->end = 1;
    s->flip = 0;
    memcpy(s->point, point, 12);
    s->strength = strength;
    memcpy(s->normal, normal, 12);
    memcpy(s->side, side, 12);
    s->time = s_timeLife;
    if (prev >= 0) {
        const TRACESEG *p = &buf->seg[prev];
        float dx = point[0] - p->point[0], dy = point[1] - p->point[1], dz = point[2] - p->point[2];
        s->length = (float)(sqrt((double)dz * dz + (double)dy * dy + (double)dx * dx) + p->length);
    } else
        s->length = 0.0f;
    s->left.u = 0.0f;
    s->fwd = fwd;
    s->tex = tex;
    s->left.v = s_scaleCoeff * s->length;
    s->right.u = 1.0f;
    s->right.v = s_scaleCoeff * s->length;
    if (s->left.v > 1000.0f)
        s->left.v = s->left.v - 1000.0f;
    if (s->right.v > 1000.0f)
        s->right.v = s->right.v - 1000.0f;
    half = width * 0.05f;
    s->left.pos[0] = half * s->side[0] + s->point[0];
    s->left.pos[1] = half * s->side[1] + s->point[1];
    s->left.pos[2] = half * s->side[2] + s->point[2];
    half = width * -0.05f;
    s->right.pos[0] = half * s->side[0] + s->point[0];
    s->right.pos[1] = half * s->side[1] + s->point[1];
    s->right.pos[2] = half * s->side[2] + s->point[2];
}

#ifdef RC_NATIVE_RENDER
/* (native renderer Grass) the middle of the visible tyre's band at a strip point; returns the band's half width */
static float strawBand(const TRACESEG *s, float width, float *mid)
{
    int k;
    for (k = 0; k < 3; k++)
        mid[k] = s->point[k] + s->side[k] * s->shift;
    return s->half > 0.0f ? s->half : width * 0.05f;
}
#endif

/* @ 0x52fa70  a new segment after the newest (the oldest is dropped when the ring is full); linked: it goes on
 * from the newest (that one is no longer the strip's end, and the length counts on from it) */
static void segPush(TRACEBUF *buf, const float *point, const float *normal, const float *side, float strength,
                    int fwd, TEXTURE *tex, int linked, float width)
{
    TRACEHDR *h = &buf->h;
    int old = h->newest;
    if (linked)
        buf->seg[old].end = 0;
    h->newest = traceRingNext(h->newest, h->cap);
#ifdef RC_NATIVE_RENDER
    if (h->oldest == h->newest && buf->seg[h->oldest].hay && !buf->seg[h->oldest].end) {
        const TRACESEG *a = &buf->seg[h->oldest], *b = &buf->seg[traceRingNext(h->oldest, h->cap)];
        float pa[3], pb[3];
        strawBand(b, width, pb);
        nvegTrackEnd(pa, pb, strawBand(a, width, pa), a->time);     /* (native renderer Grass: the straw there rises) */
    }
#endif
    if (h->oldest == h->newest)
        h->oldest = traceRingNext(h->oldest, h->cap);
    segSet(buf, point, normal, side, strength, fwd, tex, linked ? old : -1, width);
}

/* @ 0x52f870  a point for the wheel's strip. isNew: the strip starts here; sameFace: the point is on the face of
 * the last one. A change of the direction (forward / reverse) marks both sides of the change. On the same face
 * and while the side vector does not turn over, 0x52fcd0 decides: skip the point, move the newest segment, or add
 * one; otherwise one is added. */
static void tracePoint(TRACEBUF *buf, const float *point, const float *normal, const float *side, float strength,
                       int fwd, TEXTURE *tex, int isNew, int sameFace, float width)
{
    TRACEHDR *h = &buf->h;
    TRACESEG *s;
    int prev;
    if (h->newest == -1) {
        h->oldest = 0;
        h->newest = 0;
        segSet(buf, point, normal, side, strength, fwd, tex, -1, width);
        return;
    }
    if (isNew) {
        segPush(buf, point, normal, side, strength, fwd, tex, 0, width);
        return;
    }
    s = &buf->seg[h->newest];
    if (s->fwd != fwd) {
        s->flip = 1;
        segPush(buf, point, normal, side, strength, fwd, tex, 1, width);
        buf->seg[h->newest].flip = 1;
    }
    prev = tracePrev(h, h->newest);
    if (prev != -1 && !buf->seg[prev].end && sameFace) {
        const TRACESEG *p = &buf->seg[prev];
        if (!(p->side[2] * side[2] + p->side[1] * side[1] + side[0] * p->side[0] < 0.0f)) {
            int r = traceClassify(p->point, buf->seg[h->newest].point, point, s_maxLen, s_maxHeight);
            if (r == 5)
                return;
            if (r == 0) {
                segSet(buf, point, normal, side, strength, fwd, tex, prev, width);
                return;
            }
        }
    }
    segPush(buf, point, normal, side, strength, fwd, tex, 1, width);
}

#ifdef RC_NATIVE_RENDER
/* (native renderer DepthTracks) the tyre behind the strip: measured again at a strip's start and every 64th point (the
 * upgrade, the pose's width); then the point's half width, place, tread and slipping */
static void rutPoint(TRACEBUF *buf, const CARPHYS *c, int wheel, TRACESEG *s, int begun, double speed)
{
    const CARWHEEL *w = &c->w[wheel];
    TREAD t;
    float rate, off = 0.0f, dot;
    int j, ok = treadMeasure(c, wheel, &t);
    (void)begun;
    if (ok) {
        buf->tread.half = t.half, buf->tread.radius = t.radius, buf->tread.slice = t.slice;
        buf->tread.ok = 1;
    }
    /* (a three-wheeler, the PS2 CCCP: the model has one tyre for two of the physics' wheels, so the other one leaves
     * neither a rut nor the flat track beside it) */
    if (!ok && !buf->tread.ok && treadMeasure(c, wheel ^ 1, &t)) {
        s->deform = 0.0f;
        s->only3d = 1;
    }
    if (!buf->tread.ok) {           /* (no tyre found in the model: the wheel's own radius, a usual width) */
        buf->tread.half = w->radius * 0.45f, buf->tread.radius = w->radius, buf->tread.slice = -1;
    }
    dot = ok ? t.axis[0] * s->side[0] + t.axis[1] * s->side[1] + t.axis[2] * s->side[2] : 1.0f;
    if (ok) {                       /* (the tyre's middle from the contact, along the strip's side) */
        for (j = 0; j < 3; j++)
            off += (t.centre[j] - s->point[j]) * s->side[j];
        off = fabsf(off) < 0.1f ? off : 0.0f;
    }
    s->half = buf->tread.half;
    s->shift = off;
    s->slice = buf->tread.slice;
    s->turn = (dot < 0.0f ? -1.0f : 1.0f) / (6.2831853f * (buf->tread.radius > 0.01f ? buf->tread.radius : 0.01f));
    /* the wheel's own turning over the ground's speed (the spin-out rate, which the original only shows; `speed` is
     * in km/h), and the tyre going sideways */
    rate = (float)(fabs(w->roll - w->rollTarget) + fabs(w->slip)) * w->radius / (float)(speed > 1.0 ? speed / 3.6 : 1.0 / 3.6);
    rate = (rate - 0.15f) * 1.5f + (1.0f - fabsf(dot)) * 1.5f;
    s->slip = rate < 0.0f ? 0.0f : rate > 1.0f ? 1.0f : rate;
}
#endif

#ifdef RC_NATIVE_RENDER
/* (native renderer DepthTracks, the weather Snow) a print's greatest depth (m); the time until the falling snow has filled it (s;
 * a weather's own: snow = {trackFill = ..}) */
#define SNOW_PRINT 0.022f
#define SNOW_FILL (weatherDef() && weatherDef()->snow ? weatherDef()->snowTrackFill : 180.0f)

/* (the deep prints outlast the original's flat tracks, 60 s) */
#define RUT_LIFE 600.0f
/* (native renderer DepthTracks) the wheel's way since its last print goes into the shared deformation map, in steps of 2 cm at
 * least (a print's turned ends would lie on each other) */
static void rutStamp(TRACEBUF *buf, const TRACESEG *s)
{
    D8RUTSTAMP q;
    float p[3], d = 0.0f, turned = 0.0f;
    int k;
    for (k = 0; k < 3; k++) {
        p[k] = s->point[k] - s->normal[k] * 0.01f + s->side[k] * s->shift;
        d += (p[k] - buf->last.p[k]) * (p[k] - buf->last.p[k]);
        turned += s->side[k] * buf->last.side[k];
    }
    d = sqrtf(d);
    if (buf->last.ok && d < 0.02f)
        return;
    if (buf->last.ok && d < 1.5f && turned > 0.0f) {
        memset(&q, 0, sizeof(q));
        memcpy(q.a.p, buf->last.p, 12);
        memcpy(q.a.side, buf->last.side, 12);
        memcpy(q.b.p, p, 12);
        memcpy(q.b.side, s->side, 12);
        q.a.strength = buf->last.strength, q.b.strength = s->strength;
        q.a.way = buf->last.way, q.b.way = buf->last.way + d;
        q.a.half = buf->last.half, q.b.half = s->half;
        q.a.turn = q.b.turn = s->turn;
        q.a.slip = buf->last.slip, q.b.slip = s->slip;
        q.depth[0] = buf->last.depth, q.depth[1] = s->deform;
        q.kind[0] = buf->last.kind, q.kind[1] = s->kind;
        q.slice = s->slice;
        if (s->kind == 6 || buf->last.kind == 6) {      /* (TrackDirt: onto or off the hard ground) */
            if (s->kind != buf->last.kind)
                q.a.strength = s->kind == 6 ? s->dirt : s->strength, q.depth[0] = q.depth[1], q.kind[0] = q.kind[1];
            if (s->kind == 6)
                q.b.strength = s->dirt, memcpy(q.rgb, s->dirtRgb, 12);
        }
        q.left = s->kind == 4 ? SNOW_FILL : RUT_LIFE;
        if (s->kind == 4)           /* (a sliding wheel scrapes a wider way) */
            q.a.half *= 1.0f + 0.5f * q.a.slip, q.b.half *= 1.0f + 0.5f * q.b.slip;
        d8RutStamp(&q);
        buf->last.way = q.b.way;
        buf->last.strength = s->kind == 6 ? s->dirt : s->strength;
    } else {
        buf->last.way = buf->last.way + 0.37f;
        buf->last.strength = 0.0f;          /* (a track begins: it fades in) */
    }
    memcpy(buf->last.p, p, 12);
    memcpy(buf->last.side, s->side, 12);
    buf->last.depth = s->deform, buf->last.half = s->half, buf->last.turn = s->turn, buf->last.slip = s->slip;
    buf->last.kind = s->kind;
    buf->last.ok = 1;
}
#endif

#ifdef RC_NATIVE_RENDER
/* (TrackDirt) on a foot under loose ground both are printed: the rut, which fades with the ground's cover, and the dirt */
static void dirtUnder(const TRACEBUF *buf, const TRACESEG *s)
{
    D8RUTSTAMP q;
    float d = 0.0f;
    int k;
    memset(&q, 0, sizeof(q));
    for (k = 0; k < 3; k++) {
        q.a.p[k] = buf->last.p[k], q.a.side[k] = buf->last.side[k];
        q.b.p[k] = s->point[k] - s->normal[k] * 0.01f + s->side[k] * s->shift, q.b.side[k] = s->side[k];
        d += (q.b.p[k] - q.a.p[k]) * (q.b.p[k] - q.a.p[k]);
    }
    d = sqrtf(d);
    if (d < 0.02f || d > 1.5f)      /* (as rutStamp, which goes on from here) */
        return;
    q.a.strength = q.b.strength = s->dirt;
    q.a.way = buf->last.way, q.b.way = buf->last.way + d;
    q.a.half = buf->last.half, q.b.half = s->half;
    q.a.turn = q.b.turn = s->turn;
    q.kind[0] = q.kind[1] = 6;
    q.slice = s->slice;
    q.left = RUT_LIFE;
    memcpy(q.rgb, s->dirtRgb, 12);
    d8RutStamp(&q);
}
#endif

#ifdef RC_NATIVE_RENDER
/* (native renderer DepthTracks in Snow) a locked wheel pushes the snow ahead of it: when the slide ends, a small heap stays there */
static void rutHeap(TRACEBUF *buf)
{
    D8RUTSTAMP q;
    float len = 0.045f, at = 0.05f;
    int k;
    if (buf->last.ok && buf->last.kind == 4 && buf->last.push > 0.12f) {
        memset(&q, 0, sizeof(q));
        memcpy(q.a.side, buf->last.side, 12);
        memcpy(q.b.side, buf->last.side, 12);
        for (k = 0; k < 3; k++) {
            q.a.p[k] = buf->last.p[k] + buf->last.dir[k] * (at - len);
            q.b.p[k] = buf->last.p[k] + buf->last.dir[k] * at;
        }
        q.b.strength = 1.0f;
        q.a.half = q.b.half = buf->last.half * 1.15f;
        q.b.way = len;
        q.depth[0] = q.depth[1] = buf->last.push > 0.5f ? 0.016f : buf->last.push * 0.032f;
        q.kind[0] = q.kind[1] = 5;
        q.slice = -1;
        q.left = SNOW_FILL;
        d8RutStamp(&q);
        q.a = q.b;
        for (k = 0; k < 3; k++)
            q.b.p[k] = buf->last.p[k] + buf->last.dir[k] * (at + len);
        q.b.strength = 0.0f;
        q.b.way = 2.0f * len;
        d8RutStamp(&q);
        logLevel(5, "DepthTracks: a heap of snow at %.2f %.2f %.2f, pushed %.2f m\n", (double)q.a.p[0], (double)q.a.p[1],
                 (double)q.a.p[2], (double)buf->last.push);
    }
    buf->last.push = 0.0f;
}
#endif

#ifdef RC_NATIVE_RENDER
/* ([Surfaces] TrackDirt, 2026-12-29, the user: "tell the surfaces apart as clean and dirt: the tyre carries the dirt on over a
 * clean one, wood, until it has worn off its tread") not in the original. Dirt: the loose grounds (sand, gravel, mud) put their
 * colour on the tyre within a metre. Clean: everything hard; there the tyre prints it and has less with every metre: dry sand
 * and gravel fall off within some 3 m, wet sand within 5, mud within 9, in pieces (nrdepthfx.h dirtPrint). Water washes it off. 1: the surface under the wheel is clean and
 * something is left to print. */
static int dirtCarry(TRACEBUF *buf, const COLLHIT *hit, const TEXTURE *over, float way)
{
    static const float grey[3] = {0.5f, 0.5f, 0.5f};    /* (a picture whose mean is not known) */
    const R3DFACE *f;
    const TEXTURE *t = over;
    MATDEF d;
    float want = 0.0f, len = 1.5f, rgb[3], k;
    int l;
    if (!g_modern.trackDirt || !g_modern.depthTracks || !g_modern.materials || snowTracks())
        return 0;
    if (!hit->obj || !hit->obj->faces || hit->face < 0 || hit->face >= hit->obj->nFaces)
        return 0;
    f = &hit->obj->faces[hit->face];
    for (l = 0; !t && l < f->nLayers; l++)          /* (of a two-layer ground the loose one) */
        if (f->tex[l] && !(f->tex[l]->state & 0x10) && matOfTexture(f->tex[l], &d) && d.deform > 0.0f)
            t = f->tex[l];
    for (l = 0; !t && l < f->nLayers; l++)
        if (f->tex[l] && !(f->tex[l]->state & 0x10))
            t = f->tex[l];
    if (t && matOfTexture(t, &d)) {
        switch (d.detailKind) {
        case MATD_SAND: want = 1.0f, len = 1.5f; break;
        case MATD_WETSAND: want = 1.0f, len = 2.3f; break;
        case MATD_MUD: want = 1.0f, len = 4.0f; break;
        case MATD_GRAVEL: want = 0.45f, len = 1.0f; break;
        case MATD_STRAW: return 0;
        default:
            if (d.grass > 0.0f)
                return 0;
        }
    }
    if (want > 0.0f) {
        k = 1.0f - expf(-way / 0.4f);
        if (buf->carry.from != t)
            if (!nsmokeTexMean(buf->carry.from = t, buf->carry.fromRgb))
                memcpy(buf->carry.fromRgb, grey, 12);
        memcpy(rgb, buf->carry.fromRgb, 12);
        for (l = 0; l < 3; l++)
            buf->carry.rgb[l] += (rgb[l] - buf->carry.rgb[l]) * (buf->carry.load < 0.02f ? 1.0f : k);
        buf->carry.len += (len - buf->carry.len) * (buf->carry.load < 0.02f ? 1.0f : k);
        buf->carry.load += (want - buf->carry.load) * k;
        return 0;
    }
    if (buf->carry.load < 0.03f) {
        buf->carry.load = 0.0f;
        return 0;
    }
    buf->carry.load *= expf(-way / (buf->carry.len > 0.5f ? buf->carry.len : 0.5f));
    return 1;
}
#endif

/* @ 0x52f480  a wheel's frame: the segments age (an expired one that has a predecessor drops the oldest); then a
 * point is laid when the car is faster than 1 km/h, the wheel is not in water (0x531c80), has the ground under it
 * (0x501990) on a mesh without flag 2, the tyres are 0 .. 3 and the surface marks: sand 0.7, wet sand 1.0, dune
 * sand 0.3, gravel 0.6, wood (7) 0.6, the front wheels half of it (jump table 0x52f84c). Else the strip ends. */
static void wheelTrace(TRACEBLOCK *b, const CARPHYS *c, int wheel, TRACEBUF *buf, float dt)
{
    TRACEHDR *h = &buf->h;
    COLLHIT hit;
    float v[3], len, strength, point[3], side[3], z[3], width;
    const float *n;
    double speed;
    int i = h->oldest, fwd;
#ifdef RC_NATIVE_RENDER
    MATDEF md;
    int snow = 0;
    int hop = 0;                    /* (the wheel is just over the ground) */
    int dirty = 0;                  /* (TrackDirt: the wheel prints on a hard surface what it carries) */
    const TEXTURE *over = NULL;
    int cover = 0;                  /* (GroundBlend: loose ground lies over the foot of a ramp, a stone) */
    int mud = 0, only3d = 0, begun;        /* (native renderer DepthTracks: the material takes ruts; a strip without the flat track) */
#endif
    while (i != -1 && h->newest != -1) {
        TRACESEG *s = &buf->seg[i];
        if (s->time > 0.0f)
            s->time = s->time - dt;
        if (s->time < 0.0f && tracePrev(h, i) != -1) {
            if (h->oldest != h->newest)
                h->oldest = traceRingNext(h->oldest, h->cap);
            else
                h->newest = -1;
        }
        i = traceNext(h, i);
    }
    memcpy(v, c->rb.vel, 12);       /* 0x50b810 */
    speed = sqrt((double)v[0] * v[0] + (double)v[1] * v[1] + (double)v[2] * v[2]) * 3.6;
    if (speed < 1.0f)
        goto close;
    len = (float)sqrt((double)v[2] * v[2] + (double)v[1] * v[1] + (double)v[0] * v[0]);
    if (!(len < 1e-06f) && !(fabs(len - 1.0f) < 1e-06f)) {
        float k = 1.0f / len;
        v[0] = v[0] * k;
        v[1] = v[1] * k;
        v[2] = v[2] * k;
    }
#ifdef RC_NATIVE_RENDER
    if (carPhysWaterRec(c, wheel, NULL))
        buf->carry.load *= expf(-(float)speed / 3.6f * dt / 0.5f);      /* (TrackDirt: washed off) */
#endif
    if (carPhysWaterRec(c, wheel, NULL))
        goto close;
#ifdef RC_NATIVE_RENDER
    if (!carPhysWheelGround(c, wheel, &hit)) {
        /* (DepthTracks: a wheel that hops by less than the print's depth still touches loose ground: its track does not break) */
        if (!g_modern.depthTracks || !g_modern.materials || snowTracks() || !carPhysWheelNear(c, wheel, &hit, 0.03f))
            goto close;
        hop = 1;
    }
#else
    if (!carPhysWheelGround(c, wheel, &hit))
        goto close;
#endif
#ifdef RC_NATIVE_RENDER
    if (!hit.obj || ((hit.obj->flags & 2) &&        /* (DepthTracks in Snow: a white deck is marked too) */
                     !(g_modern.depthTracks && g_modern.materials && snowTracks())))
#else
    if (!hit.obj || (hit.obj->flags & 2))           /* 0x455730 */
#endif
        goto close;
    if (c->tyres < 0 || c->tyres >= 4)
        goto close;
#ifdef RC_NATIVE_RENDER
    mud = g_modern.depthTracks && g_modern.materials && (matOfFaceRuts(hit.obj, hit.face, &md) || matStrawOver(hit.point, &md) ||
                                                             (cover = ngbRuts(hit.obj, hit.face, hit.point, &md, &over)) != 0);
    if (g_modern.depthTracks && g_modern.materials && snowTracks()) {
        /* (snow: every ground takes the print, as deep as snow can lie; the shader scales it by the snow that lies
         * there. The ice is only scraped: the original's flat strip, faint) */
        snow = snowSurfaceKind(hit.obj) == 2 ? 2 : 1;
        mud = snow == 1;
        md.deform = SNOW_PRINT;
    }
#endif
#ifdef RC_NATIVE_RENDER
    dirty = dirtCarry(buf, &hit, over, (float)speed / 3.6f * dt) && !mud;
#endif
#ifdef RC_NATIVE_RENDER
    if (hop && !mud)
        goto close;
#endif
    switch (carPhysSurfaceAt(hit.obj, hit.face)) {  /* 0x535130 */
    case 1: strength = 0.7f; break;
    case 2: strength = 1.0f; break;
    case 3: strength = 0.3f; break;
    case 5:
    case 7: strength = 0.6f; break;
    default:
#ifdef RC_NATIVE_RENDER
        if (mud) {                      /* (native renderer DepthTracks: a surface without the original's tracks whose
                                         * material takes ruts - mud, straw: only the rut is drawn) */
            strength = 1.0f;
            only3d = 1;
            break;
        }
#endif
#ifdef RC_NATIVE_RENDER
        if (dirty) {                    /* (no track of the original here: the dirt alone) */
            strength = 1.0f;
            only3d = 1;
            break;
        }
#endif
        if (!snowTracks())              /* (modern Snow: the snow takes the tracks everywhere, snow.c) */
            goto close;
        strength = 0.85f;
        break;
    }
#ifdef RC_NATIVE_RENDER
    if (cover && !snow)             /* (as on the ground beside it) */
        strength = 0.7f, only3d = 1;
#endif
#ifdef RC_NATIVE_RENDER
    if (hop)
        strength *= 0.6f, only3d = 1;
#endif
    if (snowTracks() && strength < 0.85f)
        strength = 0.85f;
#ifdef RC_NATIVE_RENDER
    if (snow == 2)
        strength = 0.5f;
#endif
    if (wheel < 2)
        strength = strength * 0.5f;
    if (!hit.obj->normals || hit.face < 0 || hit.face >= hit.obj->nFaces)      /* 0x455480 */
        goto close;
    n = hit.obj->normals[hit.face];
    point[0] = n[0] * 0.01f + hit.point[0];
    point[1] = n[1] * 0.01f + hit.point[1];
    point[2] = n[2] * 0.01f + hit.point[2];
    side[0] = n[1] * v[2] - n[2] * v[1];
    side[1] = n[2] * v[0] - v[2] * n[0];
    side[2] = n[0] * v[1] - n[1] * v[0];
    mtxGetAxisZ(c->inst->matrix, z);
    fwd = z[2] * v[2] + z[1] * v[1] + z[0] * v[0] > 0.0f;
    width = s_tyreWidth[c->tyres];                  /* 0x50bca0 */
#ifdef RC_NATIVE_RENDER
    begun = !h->active;
#endif
    if (!h->active) {
        h->active = 1;
        tracePoint(buf, point, n, side, strength, fwd, b->tex[c->tyres], 1, 0, width);
    } else {
        int same = h->hitMesh == hit.meshId && h->hitFace == hit.face;
        tracePoint(buf, point, n, side, strength, fwd, b->tex[c->tyres], 0, same, width);
    }
    h->hitFace = hit.face;
    h->hitMesh = hit.meshId;
#ifdef RC_NATIVE_RENDER
    if (h->newest >= 0) {           /* (native renderer DepthTracks: the material's ruts of the surface under the wheel) */
        TRACESEG *s = &buf->seg[h->newest];
        s->deform = mud ? md.deform : 0.0f;
        s->kind = !mud ? 0 : snow ? 4 : (md.flags & MATF_HAY) ? 3 : md.detailKind == MATD_MUD ? 2 : (md.flags & MATF_WET) != 0;
        s->only3d = only3d;
        s->dirt = dirty || cover ? buf->carry.load : 0.0f;
        memcpy(s->dirtRgb, buf->carry.rgb, 12);
        if (mud || dirty) {
            int was = s->only3d;
            rutPoint(buf, c, wheel, s, begun, speed);
            if (s->only3d && !was && dirty)     /* (rutPoint: a wheel without a tyre of its own) */
                s->dirt = 0.0f, s->only3d = was;
        }
        if (mud && s->deform > 0.0f) {
            if (cover && s->dirt > 0.0f && buf->last.ok)
                dirtUnder(buf, s);      /* (where the ground lies thin on the foot, the dirt shows) */
            rutStamp(buf, s);
            if (s->kind == 4 && speed > 1.5 && c->brake) {     /* (the brake locks every wheel) */
                buf->last.push += (float)speed / 3.6f * dt;
                memcpy(buf->last.dir, v, 12);
            } else
                rutHeap(buf);
        } else if (s->dirt > 0.0f) {
            s->kind = 6;
            rutStamp(buf, s);
            s->kind = 0;
        } else
            buf->last.ok = 0;
        if (begun && (s->kind == 2 || s->kind == 3))  /* (the first point of a strip on mud or straw: where to look, for the log) */
            logLevel(5, "DepthTracks: a %s rut begins at %.2f %.2f %.2f (wheel %i)\n", s->kind == 2 ? "mud" : "straw",
                     (double)point[0], (double)point[1], (double)point[2], wheel);
        s->hay = mud && !snow && (md.flags & MATF_HAY);
        if (s->hay) {               /* (... Grass: the straw lies flat in the band, along it) */
            int prev = tracePrev(h, h->newest);
            float pa[3], pb[3], half = strawBand(s, width, pb);
            strawBand(prev >= 0 && !buf->seg[prev].end ? &buf->seg[prev] : s, width, pa);
            nvegTrack(pa, pb, half, s_timeLife);
        }
    }
#endif
    return;
close:
    h->active = 0;
#ifdef RC_NATIVE_RENDER
    rutHeap(buf);
    buf->last.ok = 0;
#endif
}

/* @ 0x52f310  the car's wheels: 0 .. 3 of a player's car, 2 and 3 of the others; not while the gmp is idle */
int traceFrame(TRACEBLOCK *b, const CARPHYS *c, int player, float dt)
{
    int i;
    if (!b)
        return 1;
    if (gmpIsGMPIdle())
        return 0;
#ifdef RC_NATIVE_RENDER
    if (!s_clockOf)
        s_clockOf = b;
    if (b == s_clockOf)             /* (once a tick) */
        d8RutClock(dt);
#endif
    for (i = player || snowTracks() ? 0 : 2; i < 4; i++)  /* (modern Snow: every car's four wheels mark the snow) */
        wheelTrace(b, c, i, &b->buf[i], dt);
    return 1;
}

/* @ 0x530090  the quad between two strip points: the earlier point's left and right, the later one's right and
 * left; y raised by the running offset (2e-5 more for the later pair); blended with mode 5 through the sorted
 * queue (0x45b300), the earlier point's texture */
static void traceQuad(R3D_CAMERA *cam, TEXTURE *tex, const TRACESEG *a, const TRACESEG *b)
{
    const TRACEVERT *src[4];
    RENDVERTEX v[4];
    RENDMAT m;
    int i;
    src[0] = &a->left, src[1] = &a->right, src[2] = &b->right, src[3] = &b->left;
    memset(v, 0, sizeof(v));
    for (i = 0; i < 4; i++) {
        v[i].x = src[i]->pos[0];
        v[i].y = src[i]->pos[1];
        v[i].z = src[i]->pos[2];
        v[i].color = src[i]->color;
        v[i].u0 = src[i]->u;
        v[i].v0 = src[i]->v;
    }
    v[0].y = s_bias + v[0].y;
    v[1].y = s_bias + v[1].y;
    s_bias = s_bias + 2e-05f;
    v[2].y = s_bias + v[2].y;
    v[3].y = s_bias + v[3].y;
    memset(&m, 0, sizeof(m));
    m.flags = 0x80000021u;
    m.nLayers = 1;
    m.layer[0] = tex;
    m.slot[0] = 0;
#ifdef RC_NATIVE_RENDER
    /* (a strip drawn as a rut: not the flat track, whose fixed tread and width are not the tyre's) */
    if (!(g_modern.depthTracks && a->deform > 0.0f && b->deform > 0.0f) && !a->only3d)
#endif
    rendPolyWorld(cam, 4, v, 0, &m);
#ifdef RC_NATIVE_RENDER
    if (g_modern.depthTracks && a->deform > 0.0f && b->deform > 0.0f)  /* (native renderer: the rut's 3D mesh) */
    {
        const TRACESEG *q[2];
        D8RUTEND e[2];
        int k;
        q[0] = a, q[1] = b;
        for (i = 0; i < 2; i++) {
            for (k = 0; k < 3; k++) {   /* (the strip lies 1 cm over the contact) */
                e[i].p[k] = q[i]->point[k] - q[i]->normal[k] * 0.01f + q[i]->side[k] * q[i]->shift;
                e[i].side[k] = q[i]->side[k];
            }
            e[i].strength = (float)(q[i]->left.color >> 24) / 255.0f;
            e[i].way = q[i]->length;
            e[i].half = q[i]->half, e[i].turn = q[i]->turn, e[i].slip = q[i]->slip;
        }
        if (e[0].turn * e[1].turn < 0.0f)   /* (the direction changed between them) */
            e[0].turn = e[1].turn;
        d8RutQuad(&e[0], &e[1], a->normal, 0.5f * (a->deform + b->deform), a->kind, a->slice, a->time);
    }
#endif
}

/* @ 0x52fe70  a wheel's strips for a view, from the oldest point: each point's colour (0 strength at a strip's
 * first point and at an ended strip's last one, else by the time left), and a quad from the point before it when
 * its left vertex is nearer than 20 to the camera */
static void bufDraw(TRACEBUF *buf, R3D_CAMERA *cam)
{
    TRACEHDR *h = &buf->h;
    const TRACESEG *prev = NULL;
    TEXTURE *prevTex = NULL;
    float eye[3];
    int i = h->oldest, first = 1;
    mtxGetPos((const float *)cam, eye);
    if (i == -1)
        return;
    while (h->newest != -1) {
        TRACESEG *s = &buf->seg[i];
        double f;
        if (first && !s->flip)
            f = 0.0;
        else if (s->end && i != h->newest && !s->flip)
            f = 0.0;
        else
            f = traceFade(s->time, s->strength, s_timeLife);
        s->left.color = s->right.color = traceColor(f);
        if (!first) {
            float dx = eye[0] - s->left.pos[0], dy = eye[1] - s->left.pos[1], dz = eye[2] - s->left.pos[2];
            if (sqrt((double)dz * dz + (double)dy * dy + (double)dx * dx) < 20.0f)
                traceQuad(cam, prevTex, prev, s);
        }
        if (!s->end && !s->flip) {
            prev = s;
            prevTex = s->tex;
            first = 0;
        } else
            first = 1;
        i = traceNext(h, i);
        if (i == -1)
            return;
    }
}

/* @ 0x52f3c0  the car's strips in a view: all four wheels for the view's own car (0x4870c0(view + 0x23c)), the
 * rear wheels for the others */
void traceDraw(TRACEBLOCK *b, R3D_CAMERA *cam, int own)
{
    int i;
    if (!b)
        return;
    s_bias = 0.0f;
    for (i = own ? 0 : 2; i < 4; i++)
        bufDraw(&b->buf[i], cam);
}
