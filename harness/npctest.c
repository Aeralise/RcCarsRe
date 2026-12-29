/* Animation / NPC leaf tests against the mapped original:
 *  - the spline evaluation 0x40f120 for the step keys (0x111 -> 0x40f710) and the Hermite keys (0x311 -> 0x40f830):
 *    random splines of 1 .. 8 keys (now and then two keys at the same time, linear-flagged segments), every end
 *    rule (a = 0 hold, 1 extend, 2 / 3 wrap), times before, inside, at and after the keys; the value (ST0, compared
 *    at double width) and the flag result;
 *  - the matrix interpolation 0x408240 used by the sequences' transitions (random TRS matrices, t inside and
 *    outside 0 .. 1);
 *  - the upright matrix from a position and a direction 0x408690 (random, unit, vertical and zero directions). */
#include <windows.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "spline.h"
#include "npcbody.h"
#include "collmath.h"
#include "volume.h"
#include "dog.h"
#include "roadcar.h"

void mtxBlend(const float *a, const float *b, float t, float *out);             /* 0x408240 */
void mtxFromPosDirXZ(const float *pos, const float *dir, float *out);           /* 0x408690 */
int mtxFromTRS(float tx, float ty, float tz, float rx, float ry, float rz, float sx, float sy, float sz,
               float *out);                                                     /* 0x4089b0 */

typedef double (__cdecl *fn_eval)(const SPLINE *, float, int *);
typedef void (__cdecl *fn_blend)(const float *, const float *, float, float *);
typedef void (__cdecl *fn_posdir)(const float *, const float *, float *);

static unsigned s_seed = 4242;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (s_seed >> 8) & 0xffffff;
}
static float fr(float lo, float hi)
{
    return lo + (hi - lo) * (float)rnd() / 16777216.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

static int sameD(double a, double b)
{
    return !memcmp(&a, &b, sizeof(a));
}

/* ---- the body controller 0x4738d0 .. 0x4746e0, the steering helper 0x410200 and the volumes 0x411f40 / 0x4133a0 /
 * 0x412fc0: random states, parameters, inputs and ground records; the whole state compared after each call ---- */

typedef void (__cdecl *fn_bstep)(NPCSTATE *, NPCPARAMS *, const float *, NPCGROUND *, float *, float, void *, void *);
typedef void (__cdecl *fn_bmove)(NPCSTATE *, const NPCPARAMS *, const float *, const NPCGROUND *, float *, float);
typedef void (__cdecl *fn_bturn)(NPCSTATE *, const NPCPARAMS *, const float *, float *, float);
typedef void (__cdecl *fn_bbasis)(const NPCSTATE *, float *);
typedef void (__cdecl *fn_btarget)(const NPCSTATE *, const NPCPARAMS *, const float *, float *, float *, float *);
typedef void (__cdecl *fn_sidefwd)(const float *, const float *, float *, float *);
typedef int (__cdecl *fn_prismpt)(const float *, const PRISM *);
typedef int (__cdecl *fn_volpt)(const float *, const VOLUME *);
typedef void (__cdecl *fn_volbox)(const VOLUME *, float *);
typedef void (__cdecl *fn_prismfaces)(const PRISM *, CPOLY *);

static void rndBody(NPCSTATE *s, NPCPARAMS *p, float *in, NPCGROUND *g, float *dt)
{
    static const unsigned flagSets[8] = {0, 0, 2, 2 | 8, 0x10, 4, 2 | 4, 0x10 | 4};
    float len;
    int k;
    memset(s, 0, sizeof(*s));
    memset(p, 0, sizeof(*p));
    memset(g, 0, sizeof(*g));
    s->flags = flagSets[rnd() % 8];
    s->events = rnd() % 4 == 0 ? 0x105 : 0;
    for (k = 0; k < 3; k++) {
        s->pos[k] = fr(-100, 100);
        s->dir[k] = fr(-1, 1);
        s->vel[k] = rnd() % 5 ? fr(-3, 3) : 0.0f;
        s->flightVel[k] = fr(-3, 3);
    }
    if (rnd() % 3)
        s->dir[1] = 0.0f;
    len = (float)sqrt(s->dir[0] * s->dir[0] + s->dir[1] * s->dir[1] + s->dir[2] * s->dir[2]);
    if (rnd() % 6 && len > 0.01f)
        s->dir[0] /= len, s->dir[1] /= len, s->dir[2] /= len;
    if (fabs(s->dir[0]) + fabs(s->dir[2]) < 0.05f)      /* no vertical direction: its frame is singular */
        s->dir[0] = 0.7f;
    s->pitch = fr(-90, 90);
    s->extraVy = fr(-1, 1);
    s->turnSpeed = fr(-100, 100);
    s->airTimer = fr(0, 0.6f);
    s->windUpTimer = fr(0, 0.3f);
    p->flying = (int)(rnd() % 3 == 0);
    p->fwdDecel = -fr(1, 300);
    p->fwdAccel = fr(1, 300);
    p->fwdSpeed = fr(0.5f, 12);
    p->backSpeed = -fr(0.5f, 12);
    p->runAccel = fr(1, 3);
    p->runSpeed = fr(1, 3);
    p->strafeDecel = -fr(1, 800);
    p->strafeAccel = fr(1, 800);
    p->strafeSpeed = fr(0.5f, 12);
    p->strafeRunAccel = fr(1, 3);
    p->strafeRunSpeed = fr(1, 3);
    p->standHeight = fr(0.02f, 1.2f);
    p->maxFollow = fr(1, 12);
    p->gravity = rnd() % 4 ? fr(1, 12) : 0.0f;
    p->jumpGravity = fr(0.5f, 1.5f);
    p->jumpSpeed = fr(1, 6);
    p->airSpeed = rnd() % 2 ? fr(0, 4) : 0.0f;
    p->airRun = fr(1, 2);
    p->airAccel = fr(0, 3);
    p->windUp = rnd() % 2 ? fr(0, 0.3f) : 0.0f;
    p->turnRate = fr(10, 200);
    p->pitchRate = fr(10, 200);
    p->pitchUp = 88.0f;
    p->pitchDown = -88.0f;
    for (k = 0; k < 6; k++)
        in[k] = 0.0f;
    switch (rnd() % 5) {
    case 0: break;
    case 1: in[0] = fr(-1, 1); break;
    case 2: in[0] = fr(-1, 1) * 1e-6f; break;
    case 3: in[0] = fr(-0.02f, 0.02f); break;
    default: in[0] = fr(0, 1); break;
    }
    if (rnd() % 2)
        in[1] = rnd() % 4 ? fr(-1, 1) : fr(-1, 1) * 2e-6f;
    if (rnd() % 3 == 0)
        in[2] = rnd() % 4 ? fr(-1, 1) : fr(-1, 1) * 2e-6f;
    if (rnd() % 3 == 0)
        in[3] = fr(-1, 1);
    if (rnd() % 3 == 0)
        in[4] = 1.0f;
    if (rnd() % 3 == 0)
        in[5] = 1.0f;
    g->flags = rnd() % 5 ? 4 : 0;
    switch (rnd() % 4) {
    case 0: g->dist = p->standHeight; break;
    case 1: g->dist = p->standHeight * fr(0.9f, 1.2f); break;
    case 2: g->dist = fr(0, 3); break;
    default: g->dist = p->standHeight + fr(-0.01f, 0.01f); break;
    }
    *dt = rnd() % 8 ? fr(0.001f, 0.05f) : fr(0.0001f, 0.3f);
}

static int test_npcbody(int iters)
{
    long nStep = 0, badStep = 0, nMove = 0, badMove = 0, nGround = 0, badGround = 0, nTurn = 0, badTurn = 0;
    long nBasis = 0, badBasis = 0, nTgt = 0, badTgt = 0, nSf = 0, badSf = 0, nPr = 0, badPr = 0, nVol = 0, badVol = 0;
    long nBox = 0, badBox = 0, nFaces = 0, badFaces = 0;
    int i, k, fails = 0;
    for (i = 0; i < iters; i++) {
        NPCSTATE s0, s1, s2;
        NPCPARAMS p0, p1, p2;
        NPCGROUND g0, g1, g2;
        float in[6], dt, m1[16], m2[16], o1[4], o2[4];
        rndBody(&s0, &p0, in, &g0, &dt);

        memset(m1, 0, sizeof(m1));
        memset(m2, 0, sizeof(m2));
        ORIG_FN(fn_bbasis, 0x4743d0)(&s0, m1);
        npcBodyBasis(&s0, m2);
        nBasis++;
        if (memcmp(m1, m2, sizeof(m1)))
            badBasis++;

        {
            float t1[3] = {7, 7, 7}, t2[3] = {7, 7, 7};
            ORIG_FN(fn_btarget, 0x474620)(&s0, &p0, in, &t1[0], &t1[1], &t1[2]);
            npcBodyStrafeTarget(&s0, &p0, in, &t2[0], &t2[1], &t2[2]);
            nTgt++;
            if (memcmp(t1, t2, sizeof(t1)))
                badTgt++;
            ORIG_FN(fn_btarget, 0x474680)(&s0, &p0, in, &t1[0], &t1[1], &t1[2]);
            npcBodyFwdTarget(&s0, &p0, in, &t2[0], &t2[1], &t2[2]);
            nTgt++;
            if (memcmp(t1, t2, sizeof(t1)))
                badTgt++;
        }

        s1 = s2 = s0, p1 = p2 = p0, g1 = g2 = g0;
        memset(o1, 0, sizeof(o1));
        memset(o2, 0, sizeof(o2));
        ORIG_FN(fn_bmove, 0x4739a0)(&s1, &p1, in, &g1, o1, dt);
        npcBodyMove(&s2, &p2, in, &g2, o2, dt);
        nMove++;
        if (memcmp(&s1, &s2, sizeof(s1)) || memcmp(o1, o2, sizeof(o1)))
            badMove++;

        s1 = s2 = s0, p1 = p2 = p0, g1 = g2 = g0;
        ORIG_FN(fn_bstep, 0x473e70)(&s1, &p1, in, &g1, o1, dt, NULL, NULL);
        npcBodyGround(&s2, &p2, in, &g2, o2, dt, NULL, NULL);
        nGround++;
        if (memcmp(&s1, &s2, sizeof(s1)) || memcmp(&p1, &p2, sizeof(p1)) || memcmp(&g1, &g2, sizeof(g1)))
            badGround++;

        s1 = s2 = s0;
        ORIG_FN(fn_bturn, 0x474240)(&s1, &p0, in, o1, dt);
        npcBodyTurn(&s2, &p0, in, o2, dt);
        nTurn++;
        if (memcmp(&s1, &s2, sizeof(s1)))
            badTurn++;

        /* the whole step, a few frames in a row with the same input */
        s1 = s2 = s0, p1 = p2 = p0, g1 = g2 = g0;
        for (k = 0; k < 4; k++) {
            ORIG_FN(fn_bstep, 0x4738d0)(&s1, &p1, in, &g1, NULL, dt, NULL, NULL);
            npcBodyStep(&s2, &p2, in, &g2, NULL, dt, NULL, NULL);
            nStep++;
            if (memcmp(&s1, &s2, sizeof(s1)) || memcmp(&p1, &p2, sizeof(p1)) || memcmp(&g1, &g2, sizeof(g1))) {
                badStep++;
                break;
            }
            g1.dist = g2.dist = g1.dist + fr(-0.02f, 0.02f);
        }

        {
            float a[3], b[3], r1[2] = {9, 9}, r2[2] = {9, 9};
            for (k = 0; k < 3; k++) {
                a[k] = fr(-1, 1);
                b[k] = fr(-5, 5);
            }
            switch (rnd() % 6) {
            case 0: a[0] = a[2] = 0.0f; break;
            case 1: b[0] *= 1e-7f; b[2] *= 1e-7f; break;
            case 2: {
                float l = (float)sqrt(a[0] * a[0] + a[2] * a[2]);
                if (l > 0.001f)
                    a[0] /= l, a[2] /= l;
                break;
            }
            }
            ORIG_FN(fn_sidefwd, 0x410200)(a, b, &r1[0], &r1[1]);
            vec2SideFwd(a, b, &r2[0], &r2[1]);
            nSf++;
            if (memcmp(r1, r2, sizeof(r1)))
                badSf++;
        }

        {
            VOLUME v;
            float pt[3], b1[6], b2[6], cx = fr(-50, 50), cz = fr(-50, 50), w = fr(0.5f, 20), d = fr(0.5f, 20);
            float ang = fr(0, 6.28f), cs = (float)cos(ang), sn = (float)sin(ang);
            int r1, r2;
            memset(&v, 0, sizeof(v));
            v.type = (int)(rnd() % 8);
            switch (v.type) {
            case VOL_BOX:
                v.u.box[0] = cx - w, v.u.box[1] = fr(-5, 0), v.u.box[2] = cz - d;
                v.u.box[3] = cx + w, v.u.box[4] = fr(0, 5), v.u.box[5] = cz + d;
                break;
            case VOL_CYLINDER:
                v.u.cyl[0] = cx, v.u.cyl[1] = fr(-5, 0), v.u.cyl[2] = cz, v.u.cyl[3] = w, v.u.cyl[4] = d;
                break;
            case VOL_SPHERE:
                v.u.sphere[0] = cx, v.u.sphere[1] = fr(-5, 5), v.u.sphere[2] = cz, v.u.sphere[3] = w;
                break;
            default: {                  /* a turned rectangle, either winding (also for the unknown types) */
                static const float q[4][2] = {{-1, -1}, {-1, 1}, {1, 1}, {1, -1}};
                int rev = (int)(rnd() % 2);
                v.u.prism.base.count = 4;
                for (k = 0; k < 4; k++) {
                    const float *c = q[rev ? 3 - k : k];
                    v.u.prism.base.pt[k][0] = cx + c[0] * w * cs - c[1] * d * sn;
                    v.u.prism.base.pt[k][1] = cz + c[0] * w * sn + c[1] * d * cs;
                }
                v.u.prism.y0 = fr(-5, 0);
                v.u.prism.y1 = fr(0, 5);
                break;
            }
            }
            if (v.type != VOL_BOX && v.type != VOL_CYLINDER && v.type != VOL_SPHERE) {
                static CPOLY f1[6], f2[6];      /* 0x412000: the prism's faces */
                memset(f1, 0, sizeof(f1));
                memset(f2, 0, sizeof(f2));
                ORIG_FN(fn_prismfaces, 0x412000)(&v.u.prism, f1);
                prismFaces(&v.u.prism, f2);
                nFaces++;
                if (memcmp(f1, f2, sizeof(f1)))
                    badFaces++;
            }
            for (k = 0; k < 6; k++)
                b1[k] = b2[k] = (float)k;
            ORIG_FN(fn_volbox, 0x412fc0)(&v, b1);
            volBounds(&v, b2);
            nBox++;
            if (memcmp(b1, b2, sizeof(b1)))
                badBox++;
            for (k = 0; k < 6; k++) {
                pt[0] = cx + fr(-1.3f, 1.3f) * w;
                pt[1] = rnd() % 4 ? fr(-6, 6) : (rnd() % 2 ? v.u.prism.y0 : v.u.prism.y1) + fr(-0.002f, 0.002f);
                pt[2] = cz + fr(-1.3f, 1.3f) * d;
                if (v.type == VOL_CYLINDER && rnd() % 3 == 0)
                    pt[1] = v.u.cyl[1] + (rnd() % 2 ? 0.0f : v.u.cyl[4]) + fr(-2e-6f, 2e-6f);
                r1 = ORIG_FN(fn_volpt, 0x4133a0)(pt, &v);
                r2 = volHasPoint(pt, &v);
                nVol++;
                if (r1 != r2)
                    badVol++;
                r1 = ORIG_FN(fn_prismpt, 0x411f40)(pt, &v.u.prism);
                r2 = prismHasPoint(pt, &v.u.prism);
                nPr++;
                if (r1 != r2)
                    badPr++;
            }
        }
    }
    fails += line("npcBodyBasis", nBasis, badBasis);
    fails += line("npcBody targets", nTgt, badTgt);
    fails += line("npcBodyMove", nMove, badMove);
    fails += line("npcBodyGround", nGround, badGround);
    fails += line("npcBodyTurn", nTurn, badTurn);
    fails += line("npcBodyStep", nStep, badStep);
    fails += line("vec2SideFwd", nSf, badSf);
    fails += line("prismHasPoint", nPr, badPr);
    fails += line("volHasPoint", nVol, badVol);
    fails += line("volBounds", nBox, badBox);
    fails += line("prismFaces", nFaces, badFaces);
    return fails;
}

/* ---- the Dog's run target 0x519cf0: random places, directions, factors (inside, below 0, above 1) and slider sets
 * (written into the original's globals 0x14ef224 .. 0x14ef234); the target and the answer compared ---- */
typedef int (__cdecl *fn_dogtarget)(const float *, const float *, const float *, float, float *);

static int test_dogtarget(int iters)
{
    float *g = (float *)(uintptr_t)0x14ef224;       /* ConeAngle, RadNear, RadFar_Far, RadFar_Near, RadReach */
    long n = 0, bad = 0, reached = 0;
    int i, k;
    DOGSET s;
    for (i = 0; i < iters * 4; i++) {
        float dogp[3], carp[3], dir[3], o1[3], o2[3], f, len;
        int r1, r2;
        memset(&s, 0, sizeof(s));
        if (i % 3 == 0) {           /* the shipped sliders */
            s.coneAngle = 45.0f, s.radNear = 0.35f, s.radFarNear = 0.5f, s.radFarFar = 3.0f, s.radReach = 0.3f;
        } else {
            s.coneAngle = (float)(1 + rnd() % 89);
            s.radNear = (float)(1 + rnd() % 400) * 0.01f;
            s.radFarNear = (float)(1 + rnd() % 400) * 0.01f;
            s.radFarFar = (float)(rnd() % 401) * 0.01f;
            s.radReach = (float)(rnd() % 101) * 0.01f;
        }
        g[0] = s.coneAngle, g[1] = s.radNear, g[2] = s.radFarFar, g[3] = s.radFarNear, g[4] = s.radReach;
        for (k = 0; k < 3; k++) {
            carp[k] = fr(-50, 50);
            dogp[k] = carp[k] + (rnd() % 4 ? fr(-6, 6) : fr(-0.3f, 0.3f));
            dir[k] = fr(-1, 1);
        }
        dir[1] = 0.0f;
        len = (float)sqrt(dir[0] * dir[0] + dir[2] * dir[2]);
        if (len > 0.01f)
            dir[0] /= len, dir[2] /= len;
        else
            dir[0] = 1.0f, dir[2] = 0.0f;
        switch (rnd() % 6) {
        case 0: f = fr(-1, -0.01f); break;
        case 1: f = fr(1.01f, 2); break;
        case 2: f = rnd() % 2 ? 0.0f : 1.0f; break;
        default: f = fr(0, 1); break;
        }
        if (rnd() % 10 == 0)        /* the dog on the car's place */
            dogp[0] = carp[0], dogp[1] = carp[1], dogp[2] = carp[2];
        memset(o1, 0, sizeof(o1));
        memset(o2, 0, sizeof(o2));
        r1 = ORIG_FN(fn_dogtarget, 0x519cf0)(dogp, carp, dir, f, o1);
        r2 = dogTarget(&s, dogp, carp, dir, f, o2);
        n++;
        reached += r2 != 0;
        if (r1 != r2 || memcmp(o1, o2, sizeof(o1))) {
            if (bad < 6)
                printf("DBG r %d %d o %.9g %.9g %.9g / %.9g %.9g %.9g f %g cone %g near %g fn %g ff %g dog-car %g %g\n",
                       r1, r2, o1[0], o1[1], o1[2], o2[0], o2[1], o2[2], f, s.coneAngle, s.radNear, s.radFarNear,
                       s.radFarFar, dogp[0] - carp[0], dogp[2] - carp[2]);
            bad++;
        }
    }
    if (reached == 0 || reached == n)   /* both answers must occur */
        bad++;
    return line("dogTarget", n, bad);
}

/* ---- the recorded paths 0x472d70 / 0x472d40 / 0x472db0: random paths (2 .. 12 keys, now and then equal or falling
 * times, 1 .. 9 channels), the time set before, inside and past the keys, stopped paths, a wrong channel count;
 * the result, the record (bit for bit) and the path's cursor and time compared ---- */
typedef int (__cdecl *fn_gpfset)(GPF *, float);
typedef int (__cdecl *fn_gpfrun)(GPF *, int);
typedef int (__cdecl *fn_gpfeval)(GPF *, int, float *, float);

static int test_gpf(int iters)
{
    long n = 0, bad = 0, nMix = 0;
    int i, k, q;
    for (i = 0; i < iters * 2; i++) {
        GPFKEY keys[12];
        float data[12 * 9], o1[9], o2[9], t = 0.0f, dt;
        GPF p1, p2;
        int nk = 2 + (int)(rnd() % 11), ch = 1 + (int)(rnd() % 9), r1, r2, c;
        for (k = 0; k < nk * ch; k++)
            data[k] = fr(-100.0f, 100.0f);
        for (k = 0; k < nk; k++) {
            keys[k].time = t;
            keys[k].index = k * ch;
            switch (rnd() % 10) {
            case 0: break;                              /* the same time */
            case 1: t -= fr(0.0f, 0.4f); break;         /* falling (beach_3's first keys) */
            case 2: t += 5e-7f; break;
            default: t += fr(0.01f, 1.0f); break;
            }
        }
        memset(&p1, 0, sizeof(p1));
        p1.channels = ch;
        p1.nKeys = nk;
        p1.keys = keys;
        p1.nFloats = nk * ch;
        p1.data = data;
        p1.end = keys[nk - 1].time;
        p1.stopped = rnd() % 25 == 0;
        p1.cursor = rnd() % 4 ? 0 : (int)(rnd() % (unsigned)(nk - 1));
        p1.time = fr(-1.0f, 1.0f);
        p2 = p1;
        for (q = 0; q < 8; q++) {
            float tt;
            switch (rnd() % 5) {
            case 0: tt = keys[rnd() % (unsigned)nk].time; break;
            case 1: tt = p1.end + fr(0.0f, 2.0f); break;
            case 2: tt = fr(-1.0f, 0.5f); break;
            default: tt = fr(0.0f, p1.end); break;
            }
            r1 = ORIG_FN(fn_gpfset, 0x472d70)(&p1, tt);
            r2 = gpfSetTime(&p2, tt);
            n++;
            if (r1 != r2 || memcmp(&p1, &p2, sizeof(p1)))
                bad++;
            c = rnd() % 3 == 0;
            r1 = ORIG_FN(fn_gpfrun, 0x472d40)(&p1, c);
            r2 = gpfRunning(&p2, c);
            n++;
            if (r1 != r2 || memcmp(&p1, &p2, sizeof(p1)))
                bad++;
            dt = rnd() % 3 ? 0.0f : fr(-0.2f, 0.6f);
            c = rnd() % 20 ? ch : ch + 1;
            memset(o1, 0x55, sizeof(o1));
            memset(o2, 0x55, sizeof(o2));
            r1 = ORIG_FN(fn_gpfeval, 0x472db0)(&p1, c, o1, dt);
            r2 = gpfEval(&p2, c, o2, dt);
            n++;
            nMix += r2 != 0;
            if (r1 != r2 || memcmp(o1, o2, sizeof(o1)) || memcmp(&p1, &p2, sizeof(p1))) {
                if (bad < 6)
                    printf("DBG gpfEval r %d %d o %.9g / %.9g cursor %d %d time %.9g %.9g\n", r1, r2, o1[0], o2[0],
                           p1.cursor, p2.cursor, p1.time, p2.time);
                bad++;
            }
        }
    }
    if (nMix == 0)
        bad++;
    return line("gpfSetTime / gpfRunning / gpfEval", n, bad);
}

int test_npc(int iters)
{
    long nStep = 0, badStep = 0, nHerm = 0, badHerm = 0, nBlend = 0, badBlend = 0, nPd = 0, badPd = 0;
    int i, k, fails = 0;
    for (i = 0; i < iters; i++) {
        float keys1[8 * 5], keys2[8 * 5], t, time;
        SPLINE s1, s2;
        int herm = (int)(rnd() % 2), n = 1 + (int)(rnd() % 8), size = herm ? 20 : 12, q;
        memset(&s1, 0, sizeof(s1));
        s1.type = herm ? 0x311 : 0x111;
        s1.a = (int)(rnd() % 4);
        s1.b = (int)(rnd() % 3);
        s1.count = n;
        s1.keySize = size;
        time = fr(-2.0f, 2.0f);
        for (k = 0; k < n; k++) {
            float *key = (float *)((char *)keys1 + k * size);
            *(int *)key = (int)(rnd() % 3 == 0);
            key[1] = time;
            key[2] = fr(-90.0f, 90.0f);
            if (herm) {
                key[3] = fr(-50.0f, 50.0f);
                key[4] = fr(-50.0f, 50.0f);
            }
            if (rnd() % 12)
                time += fr(0.001f, 1.5f);
            else if (rnd() % 2)
                time += 5e-7f;
        }
        memcpy(keys2, keys1, sizeof(keys1));
        s2 = s1;
        s1.keys = keys1;
        s2.keys = keys2;
        for (q = 0; q < 6; q++) {
            float first = keys1[1], last = *(float *)((char *)keys1 + (n - 1) * size + 4);
            double d1, d2;
            int f1 = -7, f2 = -7;
            switch (rnd() % 6) {
            case 0: t = first - fr(0.0f, 3.0f); break;
            case 1: t = last + fr(0.0f, 3.0f); break;
            case 2: t = *(float *)((char *)keys1 + (int)(rnd() % (unsigned)n) * size + 4); break;
            default: t = fr(first, last); break;
            }
            d1 = ORIG_FN(fn_eval, 0x40f120)(&s1, t, &f1);
            d2 = splEvalD(&s2, t, &f2);
            if (herm) {
                nHerm++;
                if (!sameD(d1, d2) || f1 != f2 || s1.unk18 != s2.unk18)
                    badHerm++;
            } else {
                nStep++;
                if (!sameD(d1, d2) || f1 != f2 || s1.unk18 != s2.unk18)
                    badStep++;
            }
        }
        {
            float a[16], b[16], o1[16], o2[16], tt = rnd() % 5 ? fr(0.0f, 1.0f) : fr(-0.5f, 1.5f);
            mtxFromTRS(fr(-5, 5), fr(-5, 5), fr(-5, 5), fr(-180, 180), fr(-180, 180), fr(-180, 180), fr(0.2f, 3),
                       fr(0.2f, 3), fr(0.2f, 3), a);
            mtxFromTRS(fr(-5, 5), fr(-5, 5), fr(-5, 5), fr(-180, 180), fr(-180, 180), fr(-180, 180), fr(0.2f, 3),
                       fr(0.2f, 3), fr(0.2f, 3), b);
            if (rnd() % 16 == 0)
                memcpy(b, a, sizeof(b));
            if (rnd() % 16 == 0)
                tt = (float)(rnd() % 2);
            memset(o1, 0, sizeof(o1));
            memset(o2, 0, sizeof(o2));
            ORIG_FN(fn_blend, 0x408240)(a, b, tt, o1);
            mtxBlend(a, b, tt, o2);
            nBlend++;
            if (memcmp(o1, o2, sizeof(o1)))
                badBlend++;
        }
        {
            float pos[3], dir[3], o1[16], o2[16];
            for (k = 0; k < 3; k++) {
                pos[k] = fr(-100, 100);
                dir[k] = fr(-1, 1);
            }
            switch (rnd() % 8) {
            case 0: dir[0] = dir[2] = 0.0f; break;
            case 1: dir[0] *= 1e-7f; dir[2] *= 1e-7f; break;
            case 2: {
                float l = (float)sqrt(dir[0] * dir[0] + dir[2] * dir[2]);
                if (l > 0.001f)
                    dir[0] /= l, dir[2] /= l;
                break;
            }
            case 3: dir[0] *= 30.0f; dir[2] *= 30.0f; break;
            }
            memset(o1, 0, sizeof(o1));
            memset(o2, 0, sizeof(o2));
            ORIG_FN(fn_posdir, 0x408690)(pos, dir, o1);
            mtxFromPosDirXZ(pos, dir, o2);
            nPd++;
            if (memcmp(o1, o2, sizeof(o1)))
                badPd++;
        }
    }
    fails += line("splEval 0x111 step", nStep, badStep);
    fails += line("splEval 0x311 Herm", nHerm, badHerm);
    fails += line("mtxBlend", nBlend, badBlend);
    fails += line("mtxFromPosDirXZ", nPd, badPd);
    fails += test_npcbody(iters);
    fails += test_dogtarget(iters);
    fails += test_gpf(iters);
    return fails;
}
